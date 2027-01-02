#pragma once

// ZetaPSP: tab Emulator. Peluncur PS1 (DuckStation) dan PS2 (AetherSX2/NetherSX2); emulatornya tidak digabung ke APK.
#include <algorithm>
#include <string>
#include <vector>

#include "Common/Render/DrawBuffer.h"
#include "UI/ZetaScreens.h"
#include "UI/ZetaHistory.h"
#include "UI/Background.h"
#include "UI/GameInfoCache.h"

struct ZetaEmuGame {
	std::string console, disc, save;  // console: "ps1" atau "ps2"
};

static inline Path ZetaLibraryFile() {
	return GetSysDirectory(DIRECTORY_SYSTEM) / "zeta_library.txt";
}

// Satu game per baris: konsol<TAB>iso<TAB>save
static inline std::vector<ZetaEmuGame> ZetaLibrary() {
	std::string text;
	File::ReadBinaryFileToString(ZetaLibraryFile(), &text);
	std::vector<ZetaEmuGame> games;
	for (size_t pos = 0; pos < text.size();) {
		size_t end = text.find('\n', pos);
		if (end == std::string::npos)
			end = text.size();
		const size_t a = text.find('\t', pos);
		const size_t b = a == std::string::npos ? std::string::npos : text.find('\t', a + 1);
		if (a < end && b < end)
			games.push_back({ text.substr(pos, a - pos), text.substr(a + 1, b - a - 1), text.substr(b + 1, end - b - 1) });
		pos = end + 1;
	}
	return games;
}

static inline void ZetaSaveLibrary(const std::vector<ZetaEmuGame> &games) {
	std::string text;
	for (const auto &g : games)
		text += g.console + "\t" + g.disc + "\t" + g.save + "\n";
	File::WriteStringToFile(false, text, ZetaLibraryFile());
}

static inline void ZetaEmuLaunch(const ZetaEmuGame &game) {
	// Gambar dan ikon dilepas dulu supaya emulator dapat lebih banyak memori.
	UIBackgroundShutdown();
	if (g_gameInfoCache)
		g_gameInfoCache->Clear();
	ZetaHistoryLaunch(game.console, game.disc);
	g_Config.Save("zeta emulator");
	const std::string url = std::string("zetaemu://") + (g_Config.bZetaEmuClose ? "close-" : "") + game.console + "|" + UriEncode(game.disc);
	System_LaunchUrl(LaunchUrlType::BROWSER_URL, url.c_str());
}

class ZetaLibraryScreen : public ZetaListScreen {
public:
	const char *tag() const override { return "ZetaLibrary"; }

	void CreateViews() override {
		using namespace UI;
		LinearLayout *page = Page(ZL("Perpustakaan", "Library"));
		const std::vector<ZetaEmuGame> games = ZetaLibrary();
		if (games.empty())
			page->Add(new TextView(ZL("Perpustakaan Kosong", "Library is empty")))->SetBig(true);
		for (size_t i = 0; i < games.size(); i++) {
			const ZetaEmuGame game = games[i];
			const std::string name = std::string(game.console == "ps2" ? "PS2  " : "PS1  ") + Path(game.disc).GetFilename();
			page->Add(new Choice(name))->OnClick.Add([game](EventParams &) { ZetaEmuLaunch(game); });
			page->Add(new Choice(std::string(ZL("Hapus dari perpustakaan: ", "Remove from library: ")) + Path(game.disc).GetFilename()))->OnClick.Add([this, i](EventParams &) {
				std::vector<ZetaEmuGame> all = ZetaLibrary();
				if (i < all.size())
					all.erase(all.begin() + i);
				ZetaSaveLibrary(all);  // hanya daftar, file game tidak dihapus
				RecreateViews();
			});
		}
		AddBack(page);
	}
};

class ZetaEmuScreen : public ZetaListScreen {
public:
	const char *tag() const override { return "ZetaEmu"; }

	void CreateViews() override {
		using namespace UI;
		LinearLayout *page = Page("Emulator PS1 / PS2");
		page->Add(new Choice(ImageID("I_GEAR")))->OnClick.Add([this](EventParams &) {
			screenManager()->push(new ZetaLibraryScreen());
		});
		page->Add(new TextView(ZL("Tombol gerigi di atas: Perpustakaan.", "The gear button above opens the Library.")));
		page->Add(new Choice(game_.console == "ps2" ? ZL("Konsol: PS2", "Console: PS2") : ZL("Konsol: PS1", "Console: PS1")))->OnClick.Add([this](EventParams &) {
			game_.console = game_.console == "ps2" ? "ps1" : "ps2";
			RecreateViews();
		});
		auto pick = [this](std::string *target, const char *title) {
			System_BrowseForFile(GetRequesterToken(), title, BrowseFileType::ANY, [this, target](std::string_view value, int) {
				*target = std::string(value);
				RecreateViews();
			});
		};
		page->Add(new Choice(std::string(ZL("Masukkan ISO/BIN", "Choose ISO/BIN")) + (game_.disc.empty() ? "" : ": " + Path(game_.disc).GetFilename())))->OnClick.Add([this, pick](EventParams &) {
			pick(&game_.disc, "ISO / BIN");
		});
		page->Add(new Choice(std::string(ZL("Masukkan Save Data", "Choose Save Data")) + (game_.save.empty() ? "" : ": " + Path(game_.save).GetFilename())))->OnClick.Add([this, pick](EventParams &) {
			pick(&game_.save, "Save Data");
		});
		CheckBox *keep = page->Add(new CheckBox(&keep_, ZL("Simpan Save Data", "Keep a copy of the Save Data")));
		keep->SetEnabled(!game_.save.empty());
		page->Add(new CheckBox(&g_Config.bZetaEmuClose, ZL("Tutup ZetaPSP saat main (hemat RAM)", "Close ZetaPSP while playing (saves RAM)")));
		page->Add(new Choice(ZL("Masuk Game", "Start Game")))->OnClick.Add([this](EventParams &) {
			if (!Ready())
				return;
			KeepSave();
			ZetaEmuLaunch(game_);
		});
		page->Add(new Choice(ZL("Masukkan Ke Perpustakaan", "Add To Library")))->OnClick.Add([this](EventParams &) {
			if (!Ready())
				return;
			KeepSave();
			std::vector<ZetaEmuGame> all = ZetaLibrary();
			all.erase(std::remove_if(all.begin(), all.end(), [this](const ZetaEmuGame &g) { return g.disc == game_.disc; }), all.end());
			all.push_back(game_);
			ZetaSaveLibrary(all);
			g_OSD.Show(OSDType::MESSAGE_SUCCESS, ZL("Masuk perpustakaan.", "Added to the library."));
		});
		page->Add(new TextView(ZL("Format: PS1 .bin/.cue/.iso/.chd/.pbp, PS2 .iso/.bin/.chd/.cso. PS1 memakai DuckStation yang terpasang. PS2 bawaan (Play!) belum jadi. Save disalin ke PSP/ZetaEmu/Save; impor lewat menu memory card di emulatornya.",
			"Formats: PS1 .bin/.cue/.iso/.chd/.pbp, PS2 .iso/.bin/.chd/.cso. PS1 uses an installed DuckStation. Built-in PS2 (Play!) is not ready yet. Saves are copied to PSP/ZetaEmu/Save; import them from the emulator's memory card menu.")));
		AddBack(page);
	}

private:
	bool Ready() {
		if (!game_.disc.empty())
			return true;
		g_OSD.Show(OSDType::MESSAGE_INFO, ZL("Masukkan ISO/BIN dulu.", "Choose the ISO/BIN first."));
		return false;
	}

	void KeepSave() {
		if (game_.save.empty() || !keep_)
			return;
		const Path dir = GetSysDirectory(DIRECTORY_PSP) / "ZetaEmu" / "Save";
		File::CreateFullPath(dir);
		const Path to = dir / Path(game_.save).GetFilename();
		// Salinan lama tidak ditimpa tanpa sepengetahuan pengguna.
		if (File::Exists(to))
			g_OSD.Show(OSDType::MESSAGE_INFO, ZL("Save dengan nama itu sudah ada, tidak ditimpa.", "A save with that name already exists, not overwritten."));
		else if (File::Copy(Path(game_.save), to))
			g_OSD.Show(OSDType::MESSAGE_SUCCESS, ZL("Save disalin ke PSP/ZetaEmu/Save.", "Save copied to PSP/ZetaEmu/Save."));
	}

	ZetaEmuGame game_{ "ps1" };
	bool keep_ = true;
};
