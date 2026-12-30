#pragma once

// ZetaPSP 2E: Auto-Patcher, Zeta Scanner, Project 60 FPS.
#include <cinttypes>
#include <cstdlib>
#include <memory>
#include <thread>

#include "Core/ELF/ParamSFO.h"
#include "Core/MemMap.h"
#include "Core/System.h"
#include "UI/ZetaPatch.h"
#include "UI/ZetaScreens.h"

struct ZetaPatchJob {
	std::atomic<bool> running{false}, done{false};
	std::atomic<int> percent{0};
	std::string message;  // ditulis thread sebelum done, dibaca sesudahnya
};
inline ZetaPatchJob g_zetaPatch;

class ZetaPatchScreen : public ZetaListScreen {
public:
	const char *tag() const override { return "ZetaPatch"; }

	void CreateViews() override {
		using namespace UI;
		LinearLayout *page = Page("Auto-Patcher");
		page->Add(new TextView(ZL("Patch .xdelta atau .ppf. ISO asli tidak diubah, hasilnya file baru di PSP/ZetaPatched. Pakai untuk backup game milikmu.",
			"Apply .xdelta or .ppf patches. The original ISO is not changed; the result is a new file in PSP/ZetaPatched. Use it on backups of games you own.")));
		auto pick = [this](std::string *target, const char *title) {
			System_BrowseForFile(GetRequesterToken(), title, BrowseFileType::ANY, [this, target](std::string_view value, int) {
				*target = std::string(value);
				RecreateViews();
			});
		};
		page->Add(new Choice(std::string("1. ISO: ") + (iso_.empty() ? "-" : Path(iso_).GetFilename())))->OnClick.Add([this, pick](EventParams &) {
			pick(&iso_, ZL("Pilih ISO asli", "Choose the original ISO"));
		});
		page->Add(new Choice(std::string("2. Patch: ") + (patch_.empty() ? "-" : Path(patch_).GetFilename())))->OnClick.Add([this, pick](EventParams &) {
			pick(&patch_, ZL("Pilih file patch", "Choose the patch file"));
		});
		page->Add(new Choice(ZL("3. Terapkan patch", "3. Apply patch")))->OnClick.Add([this](EventParams &) { Start(); });
		status_ = page->Add(new TextView(Status()));
		AddBack(page);
	}

	void update() override {
		ZetaListScreen::update();
		if (status_)
			status_->SetText(Status());
	}

private:
	static std::string Status() {
		if (g_zetaPatch.running)
			return std::string(ZL("Memproses: ", "Working: ")) + std::to_string(g_zetaPatch.percent.load()) + "%";
		return g_zetaPatch.done ? g_zetaPatch.message : "";
	}

	void Fail(const char *id, const char *en) {
		g_OSD.Show(OSDType::MESSAGE_ERROR, ZL(id, en), 6.0f);
	}

	void Start() {
		if (g_zetaPatch.running)
			return;
		if (iso_.empty() || patch_.empty())
			return Fail("Pilih ISO dan patch dulu.", "Choose the ISO and the patch first.");
		// Semua file dibuka di sini (thread utama), thread kerja hanya membaca dan menulis.
		FILE *src = File::OpenCFile(Path(iso_), "rb");
		FILE *patch = File::OpenCFile(Path(patch_), "rb");
		unsigned char magic[4] = {};
		if (!src || !patch || fread(magic, 1, 4, src) != 4) {
			if (src) fclose(src);
			if (patch) fclose(patch);
			return Fail("File tidak bisa dibuka.", "Could not open the file.");
		}
		if (!memcmp(magic, "CISO", 4)) {
			fclose(src);
			fclose(patch);
			return Fail("Ini CSO. Patcher butuh file ISO.", "This is a CSO. The patcher needs an ISO.");
		}
		const uint64_t srcSize = File::GetFileSize(src), patchSize = File::GetFileSize(patch);
		File::Fseek(src, 0, SEEK_SET);
		File::Fseek(patch, 0, SEEK_SET);
		std::string name = Path(iso_).GetFilename();
		const size_t dot = name.rfind('.');
		if (dot != std::string::npos)
			name.resize(dot);
		const Path dir = GetSysDirectory(DIRECTORY_PSP) / "ZetaPatched";
		File::CreateFullPath(dir);
		const Path result = dir / (name + " [patched " + std::to_string((long long)time(nullptr)) + "].iso");
		FILE *out = File::OpenCFile(result, "wb");
		if (!out) {
			fclose(src);
			fclose(patch);
			return Fail("Tidak bisa membuat file hasil.", "Could not create the output file.");
		}
		std::string lower = Path(patch_).GetFilename();
		std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)tolower(c); });
		const bool ppf = lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".ppf") == 0;
		const std::string ok = std::string(ZL("Selesai: PSP/ZetaPatched/", "Done: PSP/ZetaPatched/")) + result.GetFilename();
		const std::string bad = ZL("Gagal. ", "Failed. ");
		g_zetaPatch.done = false;
		g_zetaPatch.percent = 0;
		g_zetaPatch.running = true;
		std::thread([=]() {
			const std::string error = ppf ? zpatch::Ppf(src, patch, out, srcSize, patchSize, g_zetaPatch.percent)
				: zpatch::Vcdiff(src, patch, out, patchSize, g_zetaPatch.percent);
			fclose(src);
			fclose(patch);
			fclose(out);
			// Hasil yang gagal dikosongkan tidak dihapus di sini (butuh thread utama); pesan menyebutnya.
			g_zetaPatch.message = error.empty() ? ok : bad + error + " (" + result.GetFilename() + ZL(" tidak lengkap, hapus saja)", " is incomplete, delete it)");
			g_zetaPatch.done = true;
			g_zetaPatch.running = false;
		}).detach();
	}

	std::string iso_, patch_;
	UI::TextView *status_ = nullptr;
};

// Zeta Scanner: mencari alamat memori. Hasil bertahan selama aplikasi hidup.
struct ZetaScan {
	std::string game, input;
	int width = 4;
	std::vector<uint8_t> last;
	std::vector<uint32_t> hits;  // offset dari 0x08800000
	bool started = false;
};
inline ZetaScan g_zetaScan;

class ZetaScanScreen : public ZetaListScreen {
public:
	static constexpr uint32_t BASE = 0x08800000, SIZE = 0x01800000;
	const char *tag() const override { return "ZetaScan"; }

	void CreateViews() override {
		using namespace UI;
		LinearLayout *page = Page("Zeta Scanner");
		ZetaScan &s = g_zetaScan;
		const std::string game = g_paramSFO.GetDiscID();
		if (s.game != game)
			s = ZetaScan{ game };
		const u8 *mem = PSP_IsInited() ? Memory::GetTypedPointerRange<u8>(BASE, SIZE) : nullptr;
		if (!mem || g_Config.bEnableWlan) {
			page->Add(new TextView(ZL("Hanya saat bermain offline.", "Only while playing offline.")));
			AddBack(page);
			return;
		}
		page->Add(new TextView(ZL("Cari angka (misalnya HP atau nilai FPS), ubah di game, lalu saring lagi.", "Search for a number (HP, an FPS value), change it in game, then filter again.")));
		page->Add(new PopupTextInputChoice(GetRequesterToken(), &s.input, ZL("Nilai", "Value"), "", 12, screenManager()));
		page->Add(new Choice(std::string(ZL("Ukuran: ", "Size: ")) + std::to_string(s.width * 8) + " bit"))->OnClick.Add([this](EventParams &) {
			g_zetaScan.width = g_zetaScan.width == 4 ? 1 : g_zetaScan.width * 2;
			g_zetaScan.started = false;
			g_zetaScan.hits.clear();
			RecreateViews();
		});
		auto add = [this, page](const char *label, int mode) {
			page->Add(new Choice(label))->OnClick.Add([this, mode](EventParams &) { Scan(mode); });
		};
		add(ZL("Scan baru: nilai sama dengan di atas", "New scan: equals the value above"), 0);
		add(ZL("Scan baru: nilai belum diketahui", "New scan: unknown value"), 1);
		if (s.started) {
			add(ZL("Saring: sama dengan nilai", "Filter: equals value"), 2);
			add(ZL("Saring: berubah", "Filter: changed"), 3);
			add(ZL("Saring: tidak berubah", "Filter: unchanged"), 4);
			add(ZL("Saring: naik", "Filter: increased"), 5);
			add(ZL("Saring: turun", "Filter: decreased"), 6);
			page->Add(new TextView(std::to_string(s.hits.size()) + ZL(" alamat. Ketuk untuk menulis nilai.", " addresses. Tap one to write the value.")));
			for (size_t i = 0; i < s.hits.size() && i < 20; i++) {
				const uint32_t off = s.hits[i];
				char line[64];
				snprintf(line, sizeof(line), "0x%08" PRIX32 "  =  %" PRIu32, BASE + off, Value(mem + off));
				page->Add(new Choice(line))->OnClick.Add([this, off](EventParams &) {
					u8 *to = Memory::GetTypedPointerWriteRange<u8>(BASE + off, 4);
					if (!to || g_zetaScan.input.empty())
						return;
					const uint32_t v = (uint32_t)strtoul(g_zetaScan.input.c_str(), nullptr, 0);
					memcpy(to, &v, g_zetaScan.width);
					RecreateViews();
				});
			}
		}
		AddBack(page);
	}

	void dialogFinished(const Screen *dialog, DialogResult result) override { RecreateViews(); }

private:
	static uint32_t Value(const uint8_t *p) {
		uint32_t v = 0;
		memcpy(&v, p, g_zetaScan.width);
		return v;
	}

	void Scan(int mode) {
		ZetaScan &s = g_zetaScan;
		const u8 *mem = PSP_IsInited() ? Memory::GetTypedPointerRange<u8>(BASE, SIZE) : nullptr;
		if (!mem)
			return;
		if ((mode == 0 || mode == 2) && s.input.empty()) {
			g_OSD.Show(OSDType::MESSAGE_INFO, ZL("Isi nilai dulu.", "Enter a value first."));
			return;
		}
		const uint32_t want = (uint32_t)strtoul(s.input.c_str(), nullptr, 0);
		std::vector<uint32_t> keep;
		if (mode <= 1) {
			for (uint32_t off = 0; off < SIZE; off += s.width) {
				if (mode == 1 || Value(mem + off) == want)
					keep.push_back(off);
			}
		} else {
			for (uint32_t off : s.hits) {
				const uint32_t now = Value(mem + off), before = Value(s.last.data() + off);
				const bool ok = mode == 2 ? now == want : mode == 3 ? now != before : mode == 4 ? now == before : mode == 5 ? now > before : now < before;
				if (ok)
					keep.push_back(off);
			}
		}
		keep.shrink_to_fit();
		s.hits.swap(keep);
		s.last.assign(mem, mem + SIZE);
		s.started = true;
		RecreateViews();
	}
};

// Project 60 FPS: catatan status tiap game, di PSP/SYSTEM/zeta_60fps.txt ("ID|nomor").
class Zeta60Screen : public ZetaListScreen {
public:
	const char *tag() const override { return "Zeta60"; }

	void CreateViews() override {
		using namespace UI;
		LinearLayout *page = Page("Project 60 FPS");
		const Path file = GetSysDirectory(DIRECTORY_SYSTEM) / "zeta_60fps.txt";
		std::string text;
		File::ReadBinaryFileToString(file, &text);
		const char *names[4] = { ZL("Belum dicek", "Not checked"), ZL("Lancar", "Works"), ZL("Ada bug", "Has bugs"), ZL("Belum bisa", "Not possible yet") };
		auto statusOf = [&](const std::string &id) {
			const size_t at = text.find(id + "|");
			return at == std::string::npos ? 0 : std::clamp(atoi(text.c_str() + at + id.size() + 1), 0, 3);
		};
		const std::string id = g_paramSFO.GetDiscID();
		if (!id.empty()) {
			const int now = statusOf(id);
			page->Add(new Choice(id + ": " + names[now]))->OnClick.Add([this, file, text, id, now](EventParams &) {
				std::string next = text;
				const size_t at = next.find(id + "|");
				if (at != std::string::npos)
					next.erase(at, next.find('\n', at) - at + 1);
				next += id + "|" + std::to_string((now + 1) % 4) + "\n";
				File::WriteStringToFile(true, next, file);
				RecreateViews();
			});
		}
		page->Add(new TextView(ZL("Ketuk untuk ganti status sesudah dites. Cek: FPS, kecepatan game, cutscene, dan save. Kode diambil lewat tombol 60 FPS.",
			"Tap to change the status after testing. Check FPS, game speed, cutscenes and saves. Codes come from the 60 FPS button.")));
		for (size_t pos = 0; pos < text.size();) {
			size_t end = text.find('\n', pos);
			if (end == std::string::npos)
				end = text.size();
			const size_t bar = text.find('|', pos);
			if (bar < end) {
				const std::string other = text.substr(pos, bar - pos);
				page->Add(new TextView(other + "  -  " + names[statusOf(other)]));
			}
			pos = end + 1;
		}
		AddBack(page);
	}
};
