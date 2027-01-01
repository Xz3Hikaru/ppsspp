#pragma once

// ZetaPSP: penerap patch xdelta (VCDIFF, RFC 3284) dan PPF 1/2/3. Hanya memakai FILE *, aman di thread lain.
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "Common/File/FileUtil.h"

extern "C" {
#include "UI/zxz/xz.h"
}

namespace zpatch {

inline uint32_t Adler32(const uint8_t *d, size_t n) {
	uint32_t a = 1, b = 0;
	while (n) {
		size_t chunk = std::min<size_t>(n, 5552);
		n -= chunk;
		while (chunk--) { a += *d++; b += a; }
		a %= 65521; b %= 65521;
	}
	return (b << 16) | a;
}

struct Buf {
	const uint8_t *p = nullptr, *end = nullptr;
	bool ok = true;
	uint8_t Byte() { if (p >= end) { ok = false; return 0; } return *p++; }
	uint64_t Int() {
		uint64_t v = 0;
		for (int i = 0; i < 10; i++) { const uint8_t b = Byte(); v = (v << 7) | (b & 0x7F); if (!(b & 0x80)) return v; }
		ok = false;
		return 0;
	}
};

inline bool FileInt(FILE *f, uint64_t &v) {
	v = 0;
	for (int i = 0; i < 10; i++) {
		const int c = fgetc(f);
		if (c == EOF) return false;
		v = (v << 7) | (c & 0x7F);
		if (!(c & 0x80)) return true;
	}
	return false;
}

inline bool ReadAt(FILE *f, uint64_t at, void *to, size_t n) {
	return File::Fseek(f, (int64_t)at, SEEK_SET) == 0 && fread(to, 1, n, f) == n;
}

// Kosong = berhasil. out harus bisa ditulis (tidak perlu bisa dibaca).
inline std::string Vcdiff(FILE *src, FILE *patch, FILE *out, uint64_t patchSize, std::atomic<int> &percent) {
	uint8_t head[5];
	if (fread(head, 1, 5, patch) != 5 || memcmp(head, "\xD6\xC3\xC4", 3)) return "Bukan patch xdelta.";
	if (head[4] & 2) return "Patch memakai tabel kode khusus yang belum didukung.";
	const bool packed = (head[4] & 1) != 0;
	// xdelta3: 2 = LZMA. DJW (1) dan FGK (16) jarang dipakai dan belum didukung.
	if (packed && fgetc(patch) != 2) return "Patch memakai kompresi DJW/FGK yang belum didukung (yang didukung: LZMA).";
	// Satu aliran XZ per bagian (data, instruksi, alamat), berlanjut antar jendela.
	struct Streams {
		xz_dec *s[3] = {};
		~Streams() { for (auto *d : s) if (d) xz_dec_end(d); }
	} streams;
	if (packed) {
		xz_crc32_init();
		for (auto &d : streams.s)
			if (!(d = xz_dec_init(XZ_DYNALLOC, 1u << 26))) return "Memori tidak cukup.";
	}
	std::vector<uint8_t> plain[3];
	if (head[4] & 4) {
		uint64_t n;
		if (!FileInt(patch, n) || File::Fseek(patch, (int64_t)n, SEEK_CUR)) return "Patch rusak.";
	}
	constexpr uint64_t LIMIT = 64 * 1024 * 1024;
	struct Inst { uint8_t type, size, mode; };  // 0 kosong, 1 ADD, 2 RUN, 3 COPY
	Inst table[256][2] = {};
	int n = 0;
	table[n++][0] = {2, 0, 0};
	for (int s = 0; s <= 17; s++) table[n++][0] = {1, (uint8_t)s, 0};
	for (int m = 0; m < 9; m++) {
		table[n++][0] = {3, 0, (uint8_t)m};
		for (int s = 4; s <= 18; s++) table[n++][0] = {3, (uint8_t)s, (uint8_t)m};
	}
	for (int m = 0; m < 9; m++)
		for (int a = 1; a <= 4; a++)
			for (int c = 4; c <= (m < 6 ? 6 : 4); c++) { table[n][0] = {1, (uint8_t)a, 0}; table[n++][1] = {3, (uint8_t)c, (uint8_t)m}; }
	for (int m = 0; m < 9; m++) { table[n][0] = {3, 4, (uint8_t)m}; table[n++][1] = {1, 1, 0}; }

	std::vector<uint8_t> delta, target;
	for (;;) {
		const int win = fgetc(patch);
		if (win == EOF) break;
		if (win & 2) return "Jenis patch xdelta ini belum didukung.";
		uint64_t srcLen = 0, srcPos = 0, deltaLen = 0;
		if ((win & 1) && (!FileInt(patch, srcLen) || !FileInt(patch, srcPos))) return "Patch rusak.";
		if (!FileInt(patch, deltaLen) || deltaLen > LIMIT) return "Patch rusak atau terlalu besar.";
		delta.resize((size_t)deltaLen);
		if (fread(delta.data(), 1, delta.size(), patch) != delta.size()) return "Patch terpotong.";
		Buf b{delta.data(), delta.data() + delta.size()};
		const uint64_t targetLen = b.Int();
		const int packedParts = b.Byte();
		if (packedParts && !packed) return "Patch rusak.";
		const uint64_t dataLen = b.Int(), instLen = b.Int(), addrLen = b.Int();
		uint32_t sum = 0;
		if (win & 4) for (int i = 0; i < 4; i++) sum = (sum << 8) | b.Byte();
		if (!b.ok || targetLen > LIMIT || dataLen > LIMIT || instLen > LIMIT || addrLen > LIMIT || (uint64_t)(b.end - b.p) != dataLen + instLen + addrLen) return "Patch rusak.";
		Buf data{b.p, b.p + dataLen}, inst{data.end, data.end + instLen}, addr{inst.end, b.end};
		Buf *parts[3] = {&data, &inst, &addr};
		for (int i = 0; i < 3; i++) {
			if (!(packedParts & (1 << i))) continue;
			Buf &part = *parts[i];
			const uint64_t size = part.Int();
			if (!part.ok || size > LIMIT) return "Patch rusak.";
			plain[i].resize((size_t)size);
			xz_buf io = {part.p, 0, (size_t)(part.end - part.p), plain[i].data(), 0, plain[i].size()};
			while (io.in_pos < io.in_size || io.out_pos < io.out_size) {
				const xz_ret r = xz_dec_run(streams.s[i], &io);
				if (r == XZ_STREAM_END) break;
				if (r != XZ_OK && r != XZ_UNSUPPORTED_CHECK) return "Gagal membuka kompresi patch.";
			}
			if (io.out_pos != io.out_size) return "Gagal membuka kompresi patch.";
			part = Buf{plain[i].data(), plain[i].data() + plain[i].size()};
		}
		target.assign((size_t)targetLen, 0);
		size_t pos = 0;
		uint64_t near[4] = {}, same[768] = {};
		int nextNear = 0;
		while (inst.p < inst.end) {
			const int code = inst.Byte();
			for (int k = 0; k < 2; k++) {
				const Inst in = table[code][k];
				if (!in.type) continue;
				const uint64_t size = in.size ? in.size : inst.Int();
				if (!inst.ok || size > target.size() - pos) return "Patch rusak.";
				if (in.type == 1) {
					if ((uint64_t)(data.end - data.p) < size) return "Patch rusak.";
					memcpy(target.data() + pos, data.p, (size_t)size);
					data.p += size;
				} else if (in.type == 2) {
					memset(target.data() + pos, data.Byte(), (size_t)size);
				} else {
					const uint64_t here = srcLen + pos;
					uint64_t a;
					if (in.mode == 0) a = addr.Int();
					else if (in.mode == 1) a = here - addr.Int();
					else if (in.mode < 6) a = near[in.mode - 2] + addr.Int();
					else a = same[(in.mode - 6) * 256 + addr.Byte()];
					if (!addr.ok || a >= here) return "Patch rusak.";
					near[nextNear] = a; nextNear = (nextNear + 1) % 4; same[a % 768] = a;
					uint64_t done = 0;
					if (a < srcLen) {
						done = std::min(size, srcLen - a);
						if (!ReadAt(src, srcPos + a, target.data() + pos, (size_t)done)) return "ISO tidak cocok dengan patch ini.";
					}
					for (; done < size; done++) target[pos + done] = target[(size_t)(a + done - srcLen)];
				}
				pos += (size_t)size;
			}
		}
		if (pos != target.size()) return "Patch rusak.";
		if ((win & 4) && Adler32(target.data(), target.size()) != sum) return "ISO tidak cocok dengan patch ini (versi atau wilayahnya beda).";
		if (fwrite(target.data(), 1, target.size(), out) != target.size()) return "Gagal menulis. Cek ruang penyimpanan.";
		percent = (int)(File::Ftell(patch) * 100 / std::max<uint64_t>(1, patchSize));
	}
	return fflush(out) ? "Gagal menulis. Cek ruang penyimpanan." : "";
}

inline std::string Ppf(FILE *src, FILE *patch, FILE *out, uint64_t srcSize, uint64_t patchSize, std::atomic<int> &percent) {
	uint8_t head[60] = {};
	const size_t got = fread(head, 1, sizeof(head), patch);
	if (got < 56 || memcmp(head, "PPF", 3)) return "Bukan patch PPF.";
	const int version = head[3] - '0';
	if (version < 1 || version > 3) return "Versi PPF belum didukung.";
	uint64_t at = 56;
	bool undo = false, check = false;
	uint32_t checkAt = 0x9320;
	if (version == 2) { at = 60; check = true; }
	if (version == 3) { at = 60; check = head[57] != 0; undo = head[58] != 0; if (head[56]) checkAt = 0x80A0; }
	if (check) {
		uint8_t want[1024], have[1024];
		if (!ReadAt(patch, at, want, 1024) || !ReadAt(src, checkAt, have, 1024) || memcmp(want, have, 1024))
			return "ISO tidak cocok dengan patch ini.";
		at += 1024;
	}
	// Salin dulu ISO asli, lalu tambal salinannya.
	std::vector<uint8_t> chunk(1 << 20);
	File::Fseek(src, 0, SEEK_SET);
	for (uint64_t done = 0; done < srcSize;) {
		const size_t n = fread(chunk.data(), 1, chunk.size(), src);
		if (!n || fwrite(chunk.data(), 1, n, out) != n) return "Gagal menyalin ISO. Cek ruang penyimpanan.";
		done += n;
		percent = (int)(done * 90 / std::max<uint64_t>(1, srcSize));
	}
	const int width = version == 3 ? 8 : 4;
	while (at + width + 1 <= patchSize) {
		uint8_t rec[9], bytes[255];
		if (!ReadAt(patch, at, rec, width + 1)) return "Patch terpotong.";
		if (!memcmp(rec, "@BEG", 4)) break;
		uint64_t offset = 0;
		for (int i = width - 1; i >= 0; i--) offset = (offset << 8) | rec[i];
		const size_t len = rec[width];
		if (fread(bytes, 1, len, patch) != len) return "Patch terpotong.";
		if (File::Fseek(out, (int64_t)offset, SEEK_SET) || fwrite(bytes, 1, len, out) != len) return "Gagal menulis.";
		at += width + 1 + len * (undo ? 2 : 1);
	}
	percent = 100;
	return fflush(out) ? "Gagal menulis. Cek ruang penyimpanan." : "";
}

// Membuat patch PPF 3.0 dari ISO asli dan ISO hasil ubahan. Hasil tidak boleh lebih kecil dari asli.
inline std::string PpfCreate(FILE *orig, FILE *mod, FILE *out, uint64_t origSize, uint64_t modSize, std::atomic<int> &percent) {
	if (modSize < origSize) return "ISO ubahan lebih kecil dari aslinya. Format PPF tidak bisa memotong file.";
	uint8_t head[60] = {};
	memcpy(head, "PPF30", 5);
	head[5] = 2;
	memset(head + 6, ' ', 50);
	memcpy(head + 6, "ZetaPSP patch", 13);
	// Blok 1024 byte dipakai untuk menolak ISO yang salah.
	uint8_t block[1024];
	const bool check = origSize >= 0x9320 + sizeof(block) && ReadAt(orig, 0x9320, block, sizeof(block));
	head[57] = check ? 1 : 0;
	if (fwrite(head, 1, 60, out) != 60 || (check && fwrite(block, 1, 1024, out) != 1024)) return "Gagal menulis.";
	File::Fseek(orig, 0, SEEK_SET);
	File::Fseek(mod, 0, SEEK_SET);
	std::vector<uint8_t> a(1 << 20), b(1 << 20);
	for (uint64_t base = 0; base < modSize;) {
		const size_t n = (size_t)std::min<uint64_t>(b.size(), modSize - base);
		const size_t m = base < origSize ? (size_t)std::min<uint64_t>(n, origSize - base) : 0;
		if (fread(b.data(), 1, n, mod) != n || (m && fread(a.data(), 1, m, orig) != m)) return "Gagal membaca ISO.";
		for (size_t i = 0; i < n;) {
			if (i < m && a[i] == b[i]) { i++; continue; }
			size_t len = 1;
			while (len < 255 && i + len < n && (i + len >= m || a[i + len] != b[i + len])) len++;
			uint8_t rec[9];
			const uint64_t at = base + i;
			for (int k = 0; k < 8; k++) rec[k] = (uint8_t)(at >> (8 * k));
			rec[8] = (uint8_t)len;
			if (fwrite(rec, 1, 9, out) != 9 || fwrite(b.data() + i, 1, len, out) != len) return "Gagal menulis.";
			i += len;
		}
		base += n;
		percent = (int)(base * 100 / modSize);
	}
	return fflush(out) ? "Gagal menulis." : "";
}

}  // namespace zpatch
