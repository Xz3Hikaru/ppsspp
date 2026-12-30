#pragma once

// ZetaBug: penjelasan error secara offline, dari aturan sederhana. Hasilnya dugaan, bukan kepastian.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <string>

#include "Common/File/FileUtil.h"
#include "Common/File/Path.h"
#include "UI/ZetaCommon.h"
#include "UI/ZetaStats.h"

static inline std::string ZetaBugFile(const Path &path) {
	FILE *f = File::OpenCFile(path, "rb");
	if (!f)
		return ZL("File tidak bisa dibuka. Mungkin dipindah, dihapus, atau izin folder dicabut.", "The file cannot be opened. It may have been moved or deleted, or folder permission was removed.");
	const uint64_t size = File::GetFileSize(f);
	unsigned char head[24] = {};
	const size_t got = fread(head, 1, sizeof(head), f);
	std::string result;
	auto le32 = [](const unsigned char *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); };
	if (size < 65536 || got < sizeof(head)) {
		result = ZL("File terlalu kecil. Kemungkinan salinan atau unduhan tidak selesai.", "The file is too small. The copy or download probably did not finish.");
	} else if (!memcmp(head, "CISO", 4)) {
		const uint64_t total = le32(head + 8) | ((uint64_t)le32(head + 12) << 32);
		const uint32_t block = le32(head + 16);
		const int align = head[21];
		unsigned char last[4];
		if (block == 0 || align > 16) {
			result = ZL("Header CSO rusak.", "The CSO header is damaged.");
		} else if (File::Fseek(f, 24 + (int64_t)(total / block) * 4, SEEK_SET) != 0 || fread(last, 1, 4, f) != 4 ||
			((uint64_t)(le32(last) & 0x7FFFFFFF) << align) > size) {
			result = ZL("CSO kemungkinan terpotong. Salin atau buat ulang file-nya.", "The CSO looks cut off. Copy or create the file again.");
		}
	} else if (!memcmp(head, "\0PBP", 4) || !memcmp(head, "\x7F" "ELF", 4) || !memcmp(head, "PK", 2) || !memcmp(head, "MComprHD", 8)) {
		// Format lain yang sah: tidak diperiksa lebih jauh.
	} else {
		unsigned char pvd[88] = {};
		if (File::Fseek(f, 32768, SEEK_SET) != 0 || fread(pvd, 1, sizeof(pvd), f) != sizeof(pvd) || memcmp(pvd + 1, "CD001", 5)) {
			result = ZL("Ini kemungkinan bukan ISO PSP yang utuh. Cek apakah masih berupa ZIP/RAR atau rusak.", "This is probably not a complete PSP ISO. Check whether it is still a ZIP/RAR or damaged.");
		} else if ((uint64_t)le32(pvd + 80) * 2048 > size) {
			result = ZL("ISO kemungkinan terpotong: ukurannya lebih kecil dari yang tercatat di dalamnya.", "The ISO looks cut off: it is smaller than the size recorded inside it.");
		}
	}
	fclose(f);
	return result;
}

static inline std::string ZetaBugExplain(const std::string &error, const Path &path) {
	std::string low = error;
	std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return (char)tolower(c); });
	std::string why = ZetaBugFile(path);
	// Aturan buatan pengguna di PSP/ZetaPlugins/zetabug.txt didahulukan.
	if (why.empty()) {
		std::string rules;
		File::ReadBinaryFileToString(ZetaPluginDir() / "zetabug.txt", &rules);
		for (size_t pos = 0; pos < rules.size() && why.empty();) {
			size_t end = rules.find('\n', pos);
			if (end == std::string::npos)
				end = rules.size();
			const size_t bar = rules.find('|', pos);
			if (rules[pos] != '#' && bar < end && bar > pos) {
				std::string word = rules.substr(pos, bar - pos);
				std::transform(word.begin(), word.end(), word.begin(), [](unsigned char c) { return (char)tolower(c); });
				if (low.find(word) != std::string::npos)
					why = rules.substr(bar + 1, end - bar - 1);
			}
			pos = end + 1;
		}
	}
	if (why.empty()) {
		auto has = [&](const char *word) { return low.find(word) != std::string::npos; };
		if (has("encrypt") || has("decrypt"))
			why = ZL("File boot game masih terenkripsi atau tidak didukung. Coba dump ulang dari game milikmu.", "The boot file is encrypted or unsupported. Try dumping your own game again.");
		else if (has("memory") || has("alloc"))
			why = ZL("Kemungkinan memori HP kurang. Tutup aplikasi lain lalu coba lagi.", "Probably not enough memory. Close other apps and try again.");
		else if (has("vulkan") || has("opengl") || has("shader") || has("graphic"))
			why = ZL("Kemungkinan masalah grafik. Ganti backend Vulkan/OpenGL di Settings, Graphics.", "Probably a graphics problem. Switch Vulkan/OpenGL in Settings, Graphics.");
		else
			why = ZL("Struktur file terlihat wajar. Coba matikan cheat, atau pakai salinan game yang lain.", "The file structure looks fine. Try turning cheats off, or use another copy of the game.");
	}
	return std::string("\n\nZetaBug (") + ZL("kemungkinan", "likely") + "): " + why;
}
