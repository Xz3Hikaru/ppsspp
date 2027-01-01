// Copyright (c) 2013- PPSSPP Project.

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License 2.0 for more details.

// A copy of the GPL 2.0 should have been included with the program.
// If not, see http://www.gnu.org/licenses/

// Official git repository and contact information can be found at
// https://github.com/hrydgard/ppsspp and http://www.ppsspp.org/.

#include <algorithm>
#include <cmath>
#include <ctime>
#include <cstdint>
#include "Common/File/DiskFree.h"
#include "Common/TimeUtil.h"
#include "UI/GameButton.h"
#include "Common/File/DirListing.h"
#include "Common/File/FileUtil.h"
#include "Common/Render/ManagedTexture.h"
#include <sstream>

#include "ppsspp_config.h"

#include "Common/CPUDetect.h"
#include "Common/System/System.h"
#include "Common/System/OSD.h"
#include "Common/UI/Root.h"
#include "Common/UI/Context.h"
#include "UI/ZetaSaveBackup.h"
#include "UI/ZetaScreens.h"
#include "UI/ZetaTools.h"
#include "UI/ZetaEmu.h"
#include "Core/Core.h"
#include "Common/UI/PopupScreens.h"
#include "Common/UI/View.h"
#include "Common/UI/ViewGroup.h"

#include "Common/UI/ScreenManager.h"
#include "Common/File/FileUtil.h"
#include "Common/StringUtils.h"
#include "Core/System.h"
#include "Core/Util/RecentFiles.h"
#include "Core/ELF/ParamSFO.h"
#include "Core/Util/GameManager.h"

#include "UI/BackgroundAudio.h"
#include "UI/EmuScreen.h"
#include "UI/MainScreen.h"
#include "UI/GamePacker.h"
#include "UI/GameScreen.h"
#include "UI/GameInfoCache.h"
#include "Common/System/OSD.h"
#include "UI/GameSettingsScreen.h"
#include "UI/IAPScreen.h"
#include "UI/RemoteISOScreen.h"
#include "UI/DisplayLayoutScreen.h"
#include "UI/SavedataScreen.h"
#include "UI/InstallUpdateScreen.h"
#include "UI/InstallZipScreen.h"
#include "UI/InstallPkgScreen.h"
#include "UI/Background.h"
#include "UI/Theme.h"
#include "Common/File/VFS/VFS.h"
#include "Core/HLE/sceCtrl.h"
#include "GPU/GPUState.h"
#include "GPU/ge_constants.h"
#include "UI/CwCheatScreen.h"
#include "UI/ControlMappingScreen.h"
#include "Core/SaveState.h"
#include "Core/ELF/ParamSFO.h"
#include "UI/GameBrowser.h"
#include "Core/Config.h"
#include "Core/Loaders.h"
#include "Common/Data/Text/I18n.h"
#include "Core/Util/DarwinFileSystemServices.h" // For the browser

#include "Core/HLE/sceUmd.h"
#include "Core/Util/PSARUnpack.h"

bool MainScreen::showHomebrewTab = false;

#ifdef DARWIN_CLOUD_DOWNLOADS
// A file LaunchFile() is waiting for iCloud to download. MainScreen::update() launches it when it's done.
static Path g_cloudLaunchPath;
#endif

void DropCloudLaunch() {
#ifdef DARWIN_CLOUD_DOWNLOADS
	g_cloudLaunchPath.clear();
#endif
}

static void LaunchInEmuScreen(ScreenManager *screenManager, Screen *currentScreen, EmuScreen *emuScreen) {
	if (currentScreen) {
		screenManager->cancelScreensAbove(currentScreen);
	}
	screenManager->switchScreen(emuScreen);
}

static void LaunchFile(ScreenManager *screenManager, Screen *currentScreen, const Path &path) {
	if (GamePacker::IsPacking(path)) {
		// Can't play it while it's read (and maybe replaced), so show its progress instead.
		screenManager->push(new GameScreen(path, false));
		return;
	}

#ifdef DARWIN_CLOUD_DOWNLOADS
	{
		// Reading it below would block until it's downloaded.
		std::string error;
		switch (DarwinStartCloudDownload(path, &error)) {
		case CloudFileState::Downloading:
			g_cloudLaunchPath = path;
			return;
		case CloudFileState::Busy:
			g_OSD.Show(OSDType::MESSAGE_WARNING, error);
			return;
		default:
			DropCloudLaunch();
			break;
		}
	}
#endif

	std::string extension = path.GetFileExtension();
	if (extension == ".zip" || extension == ".7z") {
		// If is a zip file, we have a screen for that.
		screenManager->push(new InstallZipScreen(path));
	} else if (extension == ".pkg") {
		// A game update package - not something to boot, something to install.
		screenManager->push(new InstallPkgScreen(path));
	} else {
		// Check if we already know that this game isn't playable.
		// If coming from the main screen, the info will already be computed here since the icon is displayed etc.
		// Otherwise (launching from a file association, a shortcut, drag-and-drop...) we have to block until
		// it's available - we can't decide what to do below without it. HIGH, so we don't wait behind
		// whatever else is queued, like a search's loads for every game in a big list.
		// Only the file type at first: just a few of the cases below need the PARAM.SFO, and reading
		// it out of a disc image costs more disk access.
		std::shared_ptr<GameInfo> info = g_gameInfoCache->GetInfo(nullptr, path, GameInfoFlags::FILE_TYPE, nullptr, GameInfoFlags::EMPTY, TaskPriority::HIGH);
		info->WaitUntilReady(GameInfoFlags::FILE_TYPE);
		const auto waitForParamSFO = [&]() {
			g_gameInfoCache->GetInfo(nullptr, path, GameInfoFlags::PARAM_SFO, nullptr, GameInfoFlags::EMPTY, TaskPriority::HIGH);
			info->WaitUntilReady(GameInfoFlags::PARAM_SFO);
		};

		switch (info->fileType) {
		case IdentifiedFileType::PSP_UMD_VIDEO_ISO:
		{
			// The XMB plays it, if there's one to boot. Otherwise we show info about it.
			const Path vshPath = GetUmdVideoVSHPath();
			if (vshPath.empty()) {
				screenManager->push(new GameScreen(path, false));
			} else {
				LaunchInEmuScreen(screenManager, currentScreen, new EmuScreen(vshPath, path, true));
			}
			return;
		}
		case IdentifiedFileType::PSP_ISO:
		{
			// A disc with both a game and video on it. The XMB would start the game by itself, so for
			// the video, it comes up without auto-start and the disc waits in the Video column.
			const Path vshPath = GetUmdVideoVSHPath();
			if (vshPath.empty()) {
				break;
			}
			// Read with the PARAM.SFO, so the disc isn't opened again here.
			waitForParamSFO();
			if (!(info->umdDiscType & PSP_UMD_TYPE_VIDEO)) {
				break;
			}
			if (!info->umdHasBootableGame) {
				// The game is only a placeholder, so there's just the video.
				LaunchInEmuScreen(screenManager, currentScreen, new EmuScreen(vshPath, path, false));
				return;
			}
			auto ga = GetI18NCategory(I18NCat::GAME);
			const std::vector<std::string> choices = { std::string(ga->T("Play game")), std::string(ga->T("Watch video")) };
			UI::ListPopupScreen *popup = new UI::ListPopupScreen(ga->T("This disc has both a game and video"), choices, -1, [=](int choice) {
				if (choice == 0) {
					LaunchInEmuScreen(screenManager, currentScreen, new EmuScreen(path));
				} else if (choice == 1) {
					LaunchInEmuScreen(screenManager, currentScreen, new EmuScreen(vshPath, path, false));
				}
			});
			popup->SetChoiceIcons({ { 0, ImageID("I_PLAY") }, { 1, ImageID("I_UMD_VIDEO_ISO") } });
			screenManager->push(popup);
			return;
		}
		case IdentifiedFileType::PSP_SAVEDATA_DIRECTORY:
		{
			// Show the savedata popup, why not?
			waitForParamSFO();
			std::string title = SanitizeString(info->GetTitle(), StringRestriction::NoLineBreaksOrSpecials, 0, 200);
			screenManager->push(new SavedataPopupScreen(Path(), path, true, title));
			return;
		}
		case IdentifiedFileType::PSP_PBP:
		case IdentifiedFileType::PSP_PBP_DIRECTORY:
		{
			// A firmware updater can't be run (CPU_Init refuses it), only installed.
			waitForParamSFO();
			if (info->id == "MSTKUPDATE") {
				std::string title = info->GetTitle();  // includes the version.
				// The unpacker wants the PBP itself, not the folder it happens to sit in.
				const Path pbpPath = info->fileType == IdentifiedFileType::PSP_PBP ? path : path / "EBOOT.PBP";
				screenManager->push(new InstallUpdateScreen(pbpPath, title));
				return;
			}
			break;
		}
		default:
			break;
		}
		// Otherwise let the EmuScreen take care of it, including error handling.
		LaunchInEmuScreen(screenManager, currentScreen, new EmuScreen(path));
	}
}

static bool IsTempPath(const Path &str) {
	std::string item = str.ToString();

#ifdef _WIN32
	// Normalize slashes.
	item = ReplaceAll(item, "/", "\\");
#endif

	std::vector<std::string> tempPaths = System_GetPropertyStringVec(SYSPROP_TEMP_DIRS);
	for (auto temp : tempPaths) {
#ifdef _WIN32
		temp = ReplaceAll(temp, "/", "\\");
		if (!temp.empty() && temp[temp.size() - 1] != '\\')
			temp += "\\";
#else
		if (!temp.empty() && temp[temp.size() - 1] != '/')
			temp += "/";
#endif
		if (startsWith(item, temp))
			return true;
	}

	return false;
}

// Leaving a game creates a new MainScreen, which should come back on the tab the game was
// launched from. The default tab setting is only for the first one after startup.
static int g_lastMainScreenTab = -1;
// Tab indices shift when the Recent tab isn't shown, so the saved tab only applies if this matches.
static bool g_lastMainScreenHadRecent = false;

MainScreen::MainScreen() {
	g_BackgroundAudio.SetGame(Path());
	packGeneration_ = GamePacker::Generation();
}

MainScreen::~MainScreen() {
	// RemoteISOBrowseScreen derives from us, but with tabs of its own.
	if (tabHolder_ && createdMainTabs_) {
		g_lastMainScreenTab = tabHolder_->GetCurrentTab();
		g_lastMainScreenHadRecent = recentTabShown_;
	}
	g_BackgroundAudio.SetGame(Path());
}

bool MainScreen::WantsTextInput() const {
	// We don't want to pop a software keyboard on the main screen, just for type-to-search.
	return !System_GetPropertyBool(SYSPROP_KEYBOARD_IS_SOFT);
}


#if PPSSPP_PLATFORM(IOS)
constexpr std::string_view getGamesUri = "https://www.ppsspp.org/getgames_ios/";
constexpr std::string_view getHomebrewUri = "https://www.ppsspp.org/gethomebrew_ios/";
#else
constexpr std::string_view getGamesUri = "https://www.ppsspp.org/getgames/";
constexpr std::string_view getHomebrewUri = "https://www.ppsspp.org/gethomebrew/";
#endif
constexpr std::string_view remoteGamesUri = "https://www.ppsspp.org/docs/reference/disc-streaming/";

void MainScreen::CreateRecentTab() {
	using namespace UI;
	auto mm = GetI18NCategory(I18NCat::MAINMENU);

	LinearLayout *tabContainer = new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT));
	tabContainer->SetSpacing(0.0f);
	SearchBar *search = tabContainer->Add(new SearchBar(new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(8, 8, 8, 0))));

	ScrollView *scrollView = tabContainer->Add(new ScrollView(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, 1.0f)));
	scrollView->SetTag("MainScreenRecentGames");

	bool portrait = GetDeviceOrientation() == DeviceOrientation::Portrait;

	GameBrowser *tabRecentGames = new GameBrowser(GetRequesterToken(),
		Path("!RECENT"), BrowseFlags::NONE, portrait, &g_Config.iGameBrowserView1, screenManager(), "", "",
		new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT));
	tabRecentGames->SetSearchBar(search);

	scrollView->Add(tabRecentGames);
	gameBrowsers_.push_back(tabRecentGames);

	tabHolder_->AddTab(mm->T("Recent"), ImageID::invalid(), tabContainer);
	tabRecentGames->OnChoice.Handle(this, &MainScreen::OnGameSelectedInstant);
	tabRecentGames->OnHoldChoice.Handle(this, &MainScreen::OnGameSelected);
	tabRecentGames->OnHighlight.Handle(this, &MainScreen::OnGameHighlight);
}

GameBrowser *MainScreen::CreateBrowserTab(const Path &path, std::string_view title, std::string_view howToTitle, std::string_view howToUri, BrowseFlags browseFlags, int *viewMode, float *scrollPos, I18NCat titleCat) {
	using namespace UI;
	auto mm = GetI18NCategory(titleCat);

	const bool portrait = GetDeviceOrientation() == DeviceOrientation::Portrait;

	LinearLayout *tabContainer = new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT));
	tabContainer->SetSpacing(0.0f);
	SearchBar *search = tabContainer->Add(new SearchBar(new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));

	ScrollView *scrollView = tabContainer->Add(new ScrollView(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, 1.0f)));
	scrollView->SetTag(title);  // Re-use title as tag, should be fine.

	GameBrowser *gameBrowser = new GameBrowser(GetRequesterToken(), path, browseFlags, portrait, viewMode, screenManager(),
		mm->T(howToTitle), howToUri,
		new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT));

	gameBrowser->SetSearchBar(search);

	scrollView->Add(gameBrowser);
	gameBrowsers_.push_back(gameBrowser);

	tabHolder_->AddTab(mm->T(title), ImageID::invalid(), tabContainer);
	if (scrollPos) {
		scrollView->RememberPosition(scrollPos);
	}

	gameBrowser->OnChoice.Handle(this, &MainScreen::OnGameSelectedInstant);
	gameBrowser->OnHoldChoice.Handle(this, &MainScreen::OnGameSelected);
	gameBrowser->OnHighlight.Handle(this, &MainScreen::OnGameHighlight);

	return gameBrowser;
}

class LogoView : public UI::AnchorLayout {
public:
	LogoView(bool portrait, UI::LayoutParams *layoutParams) : UI::AnchorLayout(layoutParams), portrait_(portrait) {}
	void Draw(UIContext &dc) override {
		using namespace UI;
		UI::AnchorLayout::Draw(dc);

		const AtlasImage *iconImg = dc.Draw()->GetAtlas()->getImage(GetIconID());
		const AtlasImage *logoImg = dc.Draw()->GetAtlas()->getImage(ImageID("I_LOGO"));
		if (!iconImg) {
			return;
		}

		dc.Draw()->DrawImage(GetIconID(), bounds_.x, bounds_.y, 1.0f);

		if (!logoImg || bounds_.w < iconImg->w + logoImg->w + 36) {
			return;
		}

		dc.Draw()->DrawImage(ImageID("I_LOGO"), bounds_.x + iconImg->w + 8, bounds_.y + 4, 1.0f);

		std::string versionString = g_Config.sVersionOverride.empty() ? PPSSPP_GIT_VERSION : g_Config.sVersionOverride;
		// Strip the 'v' from the displayed version, and shorten the commit hash.
		if (versionString.size() > 2) {
			if (versionString[0] == 'v' && isdigit(versionString[1])) {
				versionString = versionString.substr(1);
			}
			if (CountChar(versionString, '-') == 2) {
				// Shorten the commit hash.
				size_t cutPos = versionString.find_last_of('-') + 8;
				versionString = versionString.substr(0, std::min(cutPos, versionString.size()));
			}
		}
		dc.Flush();

		const bool tiny = versionString.size() > 10;

		const FontStyle *style = GetTextStyle(dc, tiny ? TextSize::Tiny : TextSize::Small);
		dc.DrawText(*style, versionString,
			bounds_.x + iconImg->w + 8,
			bounds_.y + logoImg->h + (tiny ? 8 : 6),
			dc.GetTheme().infoStyle.fgColor);
	}

	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		const AtlasImage *iconImg = dc.Draw()->GetAtlas()->getImage(GetIconID());
		w = iconImg ? iconImg->w : 0.0f;
		h = iconImg ? iconImg->h : 0.0f;
	}

	bool Touch(const TouchInput &touch) override {
		bool retval = UI::AnchorLayout::Touch(touch);
		if (!portrait_ && (touch.flags & TouchInputFlags::DOWN) && bounds_.Contains(touch.x, touch.y) && touch.y >= bounds_.y2() - 20) {
			auto di = GetI18NCategory(I18NCat::DIALOG);
			System_CopyStringToClipboard(PPSSPP_GIT_VERSION);
			g_OSD.Show(OSDType::MESSAGE_INFO, ApplySafeSubstitutions(di->T("Copied to clipboard: %1"), PPSSPP_GIT_VERSION), 0.0f, "copyToClip");
			return true;
		}
		return retval;
	}

private:
	ImageID GetIconID() const {
		return System_GetPropertyBool(SYSPROP_APP_GOLD) ? ImageID("I_ICON_GOLD") : ImageID("I_ICON");
	}

	const bool portrait_;
};

void MainScreen::CreateMainButtons(UI::LinearLayout *parent, bool portrait) {
	using namespace UI;
	auto mm = GetI18NCategory(I18NCat::MAINMENU);
	auto di = GetI18NCategory(I18NCat::DIALOG);
	const bool showGold = System_GetPropertyInt(SYSPROP_DEVICE_TYPE) != DEVICE_TYPE_VR;
	// Previously we hid the gold button when you already had gold, by setting showGold to this:
	// !System_GetPropertyBool(SYSPROP_APP_GOLD) && (System_GetPropertyInt(SYSPROP_DEVICE_TYPE) != DEVICE_TYPE_VR);

	if (portrait) {
		// Icon buttons only, and no exit button - there's no space.
		parent->Add(new Spacer(1.0f, new LinearLayoutParams(1.0f)));
		if (System_GetPropertyBool(SYSPROP_HAS_FILE_BROWSER)) {
			parent->Add(new Choice(ImageID("I_FOLDER_OPEN"), new LinearLayoutParams()))->OnClick.Handle(this, &MainScreen::OnLoadFile);
		}
		parent->Add(new Choice(ImageID("I_GEAR"), new LinearLayoutParams()))->OnClick.Handle(this, &MainScreen::OnGameSettings);
		parent->Add(new Choice(ImageID("I_INFO"), new LinearLayoutParams()))->OnClick.Handle(this, &MainScreen::OnCredits);
		if (showGold) {
			Choice *gold = parent->Add(new Choice(ImageID("I_ICON_GOLD"), new LinearLayoutParams()));
			gold->OnClick.Add([this](UI::EventParams &) {
				LaunchBuyGold(this->screenManager());
			});
			gold->SetIconRight(ImageID("I_ICON_GOLD"), 0.5f);
			gold->SetImageScale(0.6f);  // for the left icon.
			gold->SetShine(true);
		}
		parent->SetRoundCorners();
		return;
	} else {
		ChoiceGroupList *buttons = parent->Add(new ChoiceGroupList());
		buttons->SetPadding(Margins(0));
		buttons->SetSpacing(12.0f);

		ChoiceGroup *mainButtons = buttons->Add(new ChoiceGroup());

		if (System_GetPropertyBool(SYSPROP_HAS_FILE_BROWSER)) {
			mainButtons->Add(new Choice(mm->T("Load", "Load...")))->OnClick.Handle(this, &MainScreen::OnLoadFile);
		}
		mainButtons->Add(new Choice(mm->T("Game Settings", "Settings")))->OnClick.Handle(this, &MainScreen::OnGameSettings);
		mainButtons->Add(new Choice(mm->T("About PPSSPP", "Credits")))->OnClick.Handle(this, &MainScreen::OnCredits);
		mainButtons->Add(new Choice(mm->T("www.ppsspp.org")))->OnClick.Handle(this, &MainScreen::OnPPSSPPOrg);

		if (showGold) {
			Choice *gold = mainButtons->Add(new Choice(System_GetPropertyBool(SYSPROP_APP_GOLD) ? std::string_view("PPSSPP Gold") : mm->T("Buy PPSSPP Gold")));
			gold->OnClick.Add([this](UI::EventParams &) {
				LaunchBuyGold(this->screenManager());
			});
			gold->SetIconRight(ImageID("I_ICON_GOLD"), 0.5f);
			gold->SetImageScale(0.6f);
			gold->SetShine(true);
		}

		// Exit button.

		// Officially, iOS apps should not have exit buttons. Remove it to maximize app store review chances.
		// (The exit button previously created problems on Android, but now we allow it in landscape mode.)
#if !PPSSPP_PLATFORM(IOS_APP_STORE)
		Choice *exitButton = buttons->Add(new Choice(di->T("Exit")));
		exitButton->OnClick.Add([](UI::EventParams &e) {
			// Let's make sure the config was saved, since it may not have been.
			if (!g_Config.Save("MainScreen::OnExit")) {
				System_Toast("Failed to save settings!\nCheck permissions, or try to restart the device.");
			}
			UpdateUIState(UISTATE_EXIT);
			// Request the framework to exit cleanly.
			System_ExitApp();
		});
		exitButton->SetRoundCorners(RoundCorners::All);
		if (g_Config.bHideExitButton) {
			exitButton->SetVisibility(V_GONE);
		}
#endif
	}
}

static int g_zetaView = 0;  // 0 = beranda, 1 = daftar
static int g_zetaTab = 0;

// Persegi bersudut bulat, polos atau bertekstur
static void ZetaRound(UIContext &dc, const Bounds &b, float radius, uint32_t color, Draw::Texture *tex = nullptr, float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f) {
	const float r = std::min(radius, std::min(b.w, b.h) * 0.5f);
	float px[36], py[36];
	int n = 0;
	const float cx[4] = { b.x2() - r, b.x + r, b.x + r, b.x2() - r };
	const float cy[4] = { b.y2() - r, b.y2() - r, b.y + r, b.y + r };
	for (int c = 0; c < 4; c++) {
		for (int i = 0; i <= 8; i++) {
			const float a = (c + i / 8.0f) * 1.5707963f;
			px[n] = cx[c] + cosf(a) * r;
			py[n] = cy[c] + sinf(a) * r;
			n++;
		}
	}
	dc.Flush();
	if (tex) {
		dc.GetDrawContext()->BindTexture(0, tex);
	} else {
		dc.BeginNoTex();
	}
	auto vert = [&](float x, float y) {
		dc.Draw()->V(x, y, color, u0 + (x - b.x) / b.w * (u1 - u0), v0 + (y - b.y) / b.h * (v1 - v0));
	};
	for (int i = 0; i < n; i++) {
		vert(b.centerX(), b.centerY());
		vert(px[i], py[i]);
		vert(px[(i + 1) % n], py[(i + 1) % n]);
	}
	dc.Flush();
	if (tex) {
		dc.RebindTexture();
	} else {
		dc.Begin();
	}
}

// Kotak game, homebrew, YouTube, atau tambah folder
static uint32_t ZetaRingColor();

class ZetaTile : public UI::Clickable {
public:
	ZetaTile(const Path &path, const char *label, Path *focus, float size, float bigSize)
		: UI::Clickable(new UI::LinearLayoutParams(UI::WRAP_CONTENT, UI::WRAP_CONTENT)),
		  path_(path), label_(label), focus_(focus), size_(size), big_(bigSize) {}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override {
		w = shown_ > 0.0f ? shown_ : (Selected() ? big_ : size_);
		h = big_;
	}
	void FocusChanged(UI::FocusFlags flags) override {
		UI::Clickable::FocusChanged(flags);
		if (focus_ && !path_.empty() && HasFocus()) {
			if (*focus_ != path_) UI::PlayUISound(UI::UISound::SELECT);
			*focus_ = path_;
		}
	}
	void Draw(UIContext &dc) override {
		// Ukuran bergerak halus menuju target, tidak loncat.
		const float target = Selected() ? big_ : size_;
		const double now = time_now_d();
		const float step = std::min(1.0f, (float)(now - drawnAt_) * 14.0f);
		shown_ = shown_ <= 0.0f ? target : shown_ + (target - shown_) * step;
		drawnAt_ = now;
		const float s = shown_;
		Bounds b(bounds_.x, bounds_.y, s, s);
		if (Selected() || HasFocus()) {
			// Cahaya lembut di sekeliling kartu terpilih, berdenyut pelan.
			const uint32_t pulse = (uint32_t)(38.0 + 22.0 * sin(now * 2.6));
			ZetaRound(dc, b.Expand(9.0f), s * 0.22f, ((pulse / 2) << 24) | 0xFFFFFF);
			ZetaRound(dc, b.Expand(4.0f), s * 0.20f, (pulse << 24) | 0xFFFFFF);
		}
		if (Selected() || HasFocus()) {
			ZetaRound(dc, b, s * 0.18f, ZetaRingColor());
			b = b.Expand(-4.0f);
			ZetaRound(dc, b, s * 0.16f, 0xFF301C10);
			b = b.Expand(-3.0f);
		}
		const float radius = b.w * 0.16f;
		const UI::Theme &theme = dc.GetTheme();
		if (!path_.empty()) {
			std::shared_ptr<GameInfo> info = g_gameInfoCache->GetInfo(dc.GetDrawContext(), path_, GameInfoFlags::PARAM_SFO | GameInfoFlags::ICON);
			if (info->Ready(GameInfoFlags::ICON) && info->icon.texture) {
				// Potong tengah ikon 144x80 supaya jadi persegi
				const float cut = std::max(0.0f, (1.0f - (float)info->icon.texture->Height() / info->icon.texture->Width()) * 0.5f);
				ZetaRound(dc, b, radius, 0xFFFFFFFF, info->icon.texture, cut, 0.0f, 1.0f - cut, 1.0f);
			} else {
				ZetaRound(dc, b, radius, 0xD0402818);
				if (info->Ready(GameInfoFlags::PARAM_SFO)) {
					dc.PushScissor(b);
					dc.DrawTextRect(theme.uiFontTiny, info->GetTitle(), b.Expand(-4.0f), 0xFFFFFFFF, ALIGN_CENTER | FLAG_WRAP_TEXT);
					dc.PopScissor();
				}
			}
		} else if (label_ == "YT") {
			Draw::Texture *logo = ZetaChannelLogo(dc);
			if (logo) {
				ZetaRound(dc, b, radius, 0xFFFFFFFF, logo);
			} else {
				ZetaRound(dc, b, radius, 0xFF2A20C0);
				dc.DrawTextRect(theme.uiFont, "\xE2\x96\xB6 YT", b, 0xFFFFFFFF, ALIGN_CENTER);
			}
		} else {
			ZetaRound(dc, b, radius, 0x90604830);
			dc.DrawTextRect(theme.uiFontBig, label_, b, 0xFFFFFFFF, ALIGN_CENTER);
		}
	}
	bool Selected() const { return focus_ && !path_.empty() && *focus_ == path_; }

private:
	Path path_;
	std::string label_;
	Path *focus_;
	float size_;
	float big_;
	float shown_ = 0.0f;
	double drawnAt_ = 0.0;
};

// Tab teks di bar atas, dan tombol pil
static uint32_t ZetaRGB(float offset) {
	const float h = fmodf((float)time_now_d() * 0.18f + offset, 1.0f) * 6.2831853f;
	auto part = [h](float shift) { return (uint32_t)(145.0f + 110.0f * sinf(h + shift)); };
	return 0xFF000000 | (part(4.19f) << 16) | (part(2.09f) << 8) | part(0.0f);
}

class ZetaText : public UI::Clickable {
public:
	void ClickInternal() override {
		UI::PlayUISound(UI::UISound::CONFIRM);
		UI::Clickable::ClickInternal();
	}
	ZetaText(std::string_view text, float w, float h, uint32_t fill, uint32_t color, bool underline = false)
		: UI::Clickable(new UI::LinearLayoutParams(w, h)), text_(text), fill_(fill), color_(color), underline_(underline) {}
	virtual void DrawBack(UIContext &dc) {
		if (HasFocus()) {
			ZetaRound(dc, bounds_, bounds_.h * 0.5f, 0x60FFFFFF);
		} else if (fill_) {
			ZetaRound(dc, bounds_, bounds_.h * 0.5f, fill_);
		}
	}
	void Draw(UIContext &dc) override {
		DrawBack(dc);
		auto font = dc.GetTheme().uiFont;
		float tw = 0.0f, th = 0.0f;
		dc.MeasureText(font, 1.0f, 1.0f, text_, &tw, &th);
		if (tw > bounds_.w - 16.0f) {
			font = dc.GetTheme().uiFontSmall;
			dc.MeasureText(font, 1.0f, 1.0f, text_, &tw, &th);
			if (tw > bounds_.w - 16.0f) font = dc.GetTheme().uiFontTiny;
		}
		dc.PushScissor(bounds_);
		dc.DrawTextRect(font, text_, bounds_, color_, ALIGN_CENTER);
		dc.PopScissor();
		if (underline_) {
			ZetaRound(dc, Bounds(bounds_.x + 12.0f, bounds_.y2() - 4.0f, bounds_.w - 24.0f, 4.0f), 2.0f, 0xFFFFFFFF);
		}
	}

protected:
	std::string text_;
	uint32_t fill_;
	uint32_t color_;
	bool underline_;
};

// Tombol XYZ: kartu biru laut bertepi, tepinya berwarna-warni kalau RGB menyala.
class ZetaCard : public ZetaText {
public:
	using ZetaText::ZetaText;
	void DrawBack(UIContext &dc) override {
		if (!fill_ && !HasFocus())
			return;
		const float round = std::min(14.0f, bounds_.h * 0.5f);
		const bool plain = fill_ == 0x40FFFFFF || !fill_;
		const uint32_t fill = fill_ == 0xFFFFFFFF ? 0xFFF4C638 : fill_;
		uint32_t edge = plain ? 0xFF63431B : fill;
		if (g_Config.bZetaRGB)
			edge = ZetaRGB(bounds_.y * 0.002f + bounds_.x * 0.0007f);
		if (HasFocus())
			edge = 0xFFFFFFFF;
		ZetaRound(dc, bounds_, round, edge);
		ZetaRound(dc, bounds_.Expand(-2.0f), round - 2.0f, plain ? 0xF038230C : fill);
	}
};

// ZetaPSP XYZ MENU
static std::string_view ZT(const char *en) {
	return GetI18NCategory(I18NCat::MAINMENU)->T(en);
}

static std::string ZetaNum(float v) {
	char b[32];
	snprintf(b, sizeof(b), "%.1f", v);
	return b;
}

static std::string ZetaCamText() {
	return std::string(ZT("Camera")) + ": " + ZetaNum(g_Config.fCameraSide) + " / " + ZetaNum(g_Config.fCameraHeight) + " / " + ZetaNum(g_Config.fCameraDistance);
}

static const uint32_t zetaAccents[9] = {  // ABGR
	0xFFFFFFFF, 0xFFFF8A2D, 0xFF6BC922, 0xFF1AD4FF, 0xFF1A8CFF, 0xFF3A3AE8, 0xFFD846D8, 0xFFE8D41F, 0xFF5A74FF,
};

static uint32_t ZetaAccent() {
	if (g_Config.iZetaAccent == 9) {
		return 0xFF000000 | ((g_Config.iZetaAccentB & 255) << 16) | ((g_Config.iZetaAccentG & 255) << 8) | (g_Config.iZetaAccentR & 255);
	}
	return zetaAccents[std::clamp(g_Config.iZetaAccent, 0, 8)];
}

static uint32_t ZetaRingColor() {
	return ZetaAccent();
}

class ZetaSwatch : public UI::Clickable {
public:
	ZetaSwatch(int index) : UI::Clickable(new UI::LinearLayoutParams(48.0f, 48.0f)), index_(index) {}
	void Draw(UIContext &dc) override {
		Bounds b = bounds_;
		if (g_Config.iZetaAccent == index_ || HasFocus()) {
			ZetaRound(dc, b, 24.0f, 0xFFFFFFFF);
			b = b.Expand(-4.0f);
		}
		ZetaRound(dc, b, 24.0f, zetaAccents[index_]);
	}
private:
	int index_;
};

class ZetaXyzScreen : public UIBaseDialogScreen {
public:
	ZetaXyzScreen(const Path &gamePath) : UIBaseDialogScreen(gamePath) {}
	const char *tag() const override { return "ZetaXyz"; }
	void DrawBackground(UIContext &dc) override {
		UIBaseDialogScreen::DrawBackground(dc);
		dc.Flush();
		dc.FillRect(UI::Drawable(0xD8211406), dc.GetBounds());
		const Bounds b = dc.GetBounds();
		dc.FillRect(UI::Drawable(g_Config.bZetaRGB ? ZetaRGB(0.0f) : 0xFFF4C638), Bounds(b.x, b.y, b.w, 3.0f));
		dc.Flush();
	}

protected:
	void CreateViews() override {
		using namespace UI;
		root_ = new LinearLayout(ORIENT_HORIZONTAL);
		LinearLayout *side = root_->Add(new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(220.0f, FILL_PARENT, Margins(16))));
		side->SetSpacing(8.0f);
		side->Add(new TextView("XYZ"))->SetBig(true);
		std::string_view names[5] = { ZT("Theme"), ZT("Tools"), ZT("Coming soon"), ZT("Controls"), ZT("Button style") };
		for (int i = 0; i < 5; i++) {
			const bool on = section_ == i;
			side->Add(new ZetaCard(names[i], 200.0f, 48.0f, on ? ZetaAccent() : 0, on ? 0xFF201810 : 0xFFFFFFFF))->OnClick.Add([this, i](EventParams &) {
				section_ = i;
				zetaGroup_ = 0;
				RecreateViews();
			});
		}
		side->Add(new ZetaCard(ZT("Back"), 200.0f, 48.0f, 0x40FFFFFF, 0xFFFFFFFF))->OnClick.Handle<UIScreen>(this, &UIScreen::OnBack);

		ScrollView *scroll = root_->Add(new ScrollView(ORIENT_VERTICAL, new LinearLayoutParams(1.0f)));
		LinearLayout *page = scroll->Add(new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(16))));
		page->SetSpacing(10.0f);
		if (section_ == 0) {
			page->Add(new TextView(ZT("Accent color")));
			LinearLayout *colors = page->Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
			colors->SetSpacing(10.0f);
			for (int i = 0; i < 9; i++) {
				colors->Add(new ZetaSwatch(i))->OnClick.Add([this, i](EventParams &) {
					g_Config.iZetaAccent = i;
					UpdateTheme();
					RecreateViews();
				});
			}
			page->Add(new TextView(ZT("Background")));
			LinearLayout *themes = page->Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
			themes->SetSpacing(8.0f);
			for (int i = 0; i <= 5; i++) {
				const bool on = g_Config.iZetaTheme == i;
				const std::string label = i == 0 ? std::string(ZT("Original")) : std::to_string(i);
				themes->Add(new ZetaCard(label, 72.0f, 48.0f, on ? ZetaAccent() : 0x40FFFFFF, on ? 0xFF201810 : 0xFFFFFFFF))->OnClick.Add([this, i](EventParams &) {
					g_Config.iZetaTheme = i;
					UIBackgroundShutdown();
					RecreateViews();
				});
			}
			// ZetaPSP: Custom Theme
			page->Add(new TextView("Custom Theme"));
			auto wide = [page](std::string_view text, bool on) {
				return page->Add(new ZetaCard(text, 480.0f, 44.0f, on ? ZetaAccent() : 0x40FFFFFF, on ? 0xFF201810 : 0xFFFFFFFF));
			};
			wide(ZT("Choose background image"), g_Config.iZetaTheme == 6)->OnClick.Add([this](EventParams &) {
				const Path savePath = GetSysDirectory(DIRECTORY_SYSTEM) / "zeta_custom.img";
				System_BrowseForImage(GetRequesterToken(), ZT("Choose background image"), savePath, [this, savePath](std::string_view value, int converted) {
					// converted == 1: the platform already saved it to savePath.
					if (converted != 1 && (value.empty() || !File::Copy(Path(value), savePath))) {
						g_OSD.Show(OSDType::MESSAGE_ERROR, ZT("Could not load the image"));
						return;
					}
					g_Config.iZetaTheme = 6;
					UIBackgroundShutdown();
					RecreateViews();
				});
			});
			page->Add(new PopupSliderChoice(&g_Config.iZetaDim, 0, 80, 40, ZT("Background darkness"), 5, screenManager(), "%"));
			int *rgb[3] = { &g_Config.iZetaAccentR, &g_Config.iZetaAccentG, &g_Config.iZetaAccentB };
			const int def[3] = { 90, 200, 255 };
			const std::string_view rgbNames[3] = { ZT("Red"), ZT("Green"), ZT("Blue") };
			for (int i = 0; i < 3; i++) {
				page->Add(new PopupSliderChoice(rgb[i], 0, 255, def[i], rgbNames[i], 5, screenManager()))->OnChange.Add([this](EventParams &) {
					g_Config.iZetaAccent = 9;
					UpdateTheme();
					RecreateViews();
				});
			}
			wide(ZT("Use my color"), g_Config.iZetaAccent == 9)->OnClick.Add([this](EventParams &) {
				g_Config.iZetaAccent = 9;
				UpdateTheme();
				RecreateViews();
			});
			wide(ZT("Restore default theme"), false)->OnClick.Add([this](EventParams &) {
				g_Config.iZetaTheme = 1;
				g_Config.iZetaAccent = 0;
				g_Config.iZetaDim = 40;
				UpdateTheme();
				UIBackgroundShutdown();
				RecreateViews();
			});
		} else if (section_ == 1) {
			// ZetaPSP: setiap zmark memulai kelompok; hanya kelompok yang dipilih yang ditampilkan.
			std::vector<std::pair<int, int>> marks;
			auto zmark = [&marks, page](int group) { marks.emplace_back((int)page->GetNumSubviews(), group); };
			zmark(1);
			auto button = [page](std::string_view text) {
				return page->Add(new ZetaCard(text, 480.0f, 44.0f, 0x40FFFFFF, 0xFFFFFFFF));
			};
			if (g_Config.bEnableWlan) {
				page->Add(new TextView(ZT("Offline only. Turn networking off first.")));
			} else if (!gamePath_.empty()) {
				const bool fast = PSP_CoreParameter().fastForward;
				button(fast ? ZT("Fast forward: ON") : ZT("Fast forward: OFF"))->OnClick.Add([this](EventParams &) {
					PSP_CoreParameter().fastForward = !PSP_CoreParameter().fastForward;
					RecreateViews();
				});
				button(ZT("Save state"))->OnClick.Add([](EventParams &) {
					SaveState::SaveSlot(SaveState::GetGamePrefix(g_paramSFO), g_Config.iCurrentStateSlot, nullptr);
					g_OSD.Show(OSDType::MESSAGE_INFO, ZT("Saving state..."));
				});
				button(ZT("Load state"))->OnClick.Add([](EventParams &) {
					SaveState::LoadSlot(SaveState::GetGamePrefix(g_paramSFO), g_Config.iCurrentStateSlot, nullptr);
					g_OSD.Show(OSDType::MESSAGE_INFO, ZT("Loading state..."));
				});
				std::string_view modes[4] = { ZT("60Fps Patch: Off"), ZT("60Fps Patch: Standard phone"), ZT("60Fps Patch: Low-end phone"), ZT("60Fps Patch: High-end phone") };
				zmark(2);
				button(modes[std::clamp(g_Config.iZetaFps60Mode, 0, 3)])->OnClick.Add([this](EventParams &) {
					g_Config.iZetaFps60Mode = (g_Config.iZetaFps60Mode + 1) % 4;
					System_PostUIMessage(UIMessage::GPU_RENDER_RESIZED);
					System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
					RecreateViews();
				});
				button(ZT("60 FPS cheat: ON/OFF"))->OnClick.Add([this](EventParams &) {
					const Path file = GetSysDirectory(DIRECTORY_CHEATS) / (g_paramSFO.GetDiscID() + ".ini");
					std::string text;
					File::ReadTextFileToString(file, &text);
					// Kalau ada yang aktif, matikan semua. Kalau tidak, nyalakan satu yang pertama.
					std::vector<size_t> codes;
					bool active = false;
					for (size_t pos = 0; pos < text.size();) {
						size_t end = text.find('\n', pos);
						if (end == std::string::npos) end = text.size();
						const std::string line = text.substr(pos, end - pos);
						if (line.size() > 3 && line.compare(0, 2, "_C") == 0 && (line.find("60 FPS") != std::string::npos || line.find("60FPS") != std::string::npos || line.find("60 fps") != std::string::npos)) {
							codes.push_back(pos + 2);
							active = active || line[2] != '0';
						}
						pos = end + 1;
					}
					if (codes.empty()) {
						g_OSD.Show(OSDType::MESSAGE_INFO, ZT("No code yet. Get 60 FPS codes first."));
						screenManager()->push(new CwCheatScreen(gamePath_));
						return;
					}
					if (active) {
						for (size_t at : codes) text[at] = '0';
					} else {
						text[codes[0]] = '1';
						g_Config.bEnableCheats = true;
					}
					File::WriteStringToFile(true, text, file);
					g_Config.bReloadCheats = true;
					g_OSD.Show(OSDType::MESSAGE_INFO, active ? ZT("60 FPS cheat off") : ZT("60 FPS cheat on"));
				});
				const bool slow = PSP_CoreParameter().fpsLimit == FPSLimit::CUSTOM1;
				zmark(1);
				button(slow ? ZT("Slow motion: ON") : ZT("Slow motion: OFF"))->OnClick.Add([this](EventParams &) {
					if (PSP_CoreParameter().fpsLimit == FPSLimit::CUSTOM1) {
						PSP_CoreParameter().fpsLimit = FPSLimit::NORMAL;
					} else {
						g_Config.iAltSpeedPercent1 = 50;
						PSP_CoreParameter().fpsLimit = FPSLimit::CUSTOM1;
					}
					RecreateViews();
				});
				zmark(2);
				button(g_Config.bZetaBot ? ZT("Zeta Bot: ON") : ZT("Zeta Bot: OFF"))->OnClick.Add([this](EventParams &) {
					g_Config.bZetaBot = !g_Config.bZetaBot;
					// Mulai dari setelan normal, dan kembalikan saat bot dimatikan
					g_Config.iZetaFps60Mode = 0;
					System_PostUIMessage(UIMessage::GPU_RENDER_RESIZED);
					System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
					RecreateViews();
				});
				// ZetaPSP: profil per game, Anti Lag, pulihkan save
				const std::string discID = g_paramSFO.GetDiscID();
				button(g_Config.IsGameSpecific() ? ZT("Game profile: ON") : ZT("Game profile: OFF"))->OnClick.Add([this, discID](EventParams &) {
					if (g_Config.IsGameSpecific()) {
						g_Config.UnloadGameConfig();
						g_Config.DeleteGameConfig(discID);
					} else {
						g_Config.CreateGameConfig(discID);
						g_Config.SaveGameConfig(discID, discID);
					}
					System_PostUIMessage(UIMessage::GPU_RENDER_RESIZED);
					System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
					RecreateViews();
				});
				button(g_Config.bZetaAntiLag ? ZT("Anti Lag: ON") : ZT("Anti Lag: OFF"))->OnClick.Add([this, discID](EventParams &) {
					if (!g_Config.IsGameSpecific()) {
						g_Config.CreateGameConfig(discID);
						g_Config.SaveGameConfig(discID, discID);
					}
					if (!g_Config.bZetaAntiLag) {
						g_Config.iZetaLagRes = g_Config.iInternalResolution;
						g_Config.iZetaLagSkip = g_Config.iFrameSkip;
						g_Config.bZetaLagAutoSkip = g_Config.bAutoFrameSkip;
						g_Config.iZetaLagTex = g_Config.iTexScalingLevel;
						g_Config.iInternalResolution = 1;
						g_Config.iFrameSkip = 1;
						g_Config.bAutoFrameSkip = true;
						g_Config.iTexScalingLevel = 1;
					} else {
						g_Config.iInternalResolution = g_Config.iZetaLagRes;
						g_Config.iFrameSkip = g_Config.iZetaLagSkip;
						g_Config.bAutoFrameSkip = g_Config.bZetaLagAutoSkip;
						g_Config.iTexScalingLevel = g_Config.iZetaLagTex;
					}
					g_Config.bZetaAntiLag = !g_Config.bZetaAntiLag;
					g_Config.SaveGameConfig(discID, discID);
					System_PostUIMessage(UIMessage::GPU_RENDER_RESIZED);
					System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
					RecreateViews();
				});
				zmark(1);
				button(ZT("Restore save backup"))->OnClick.Add([discID](EventParams &) {
					static double armed = 0.0;
					if (time_now_d() - armed > 5.0) {
						armed = time_now_d();
						g_OSD.Show(OSDType::MESSAGE_WARNING, ZT("Tap again to replace your save with the backup"));
						return;
					}
					armed = 0.0;
					if (ZetaRestoreSaves(discID)) {
						g_OSD.Show(OSDType::MESSAGE_SUCCESS, ZT("Save restored. Load it from the game menu."));
					} else {
						g_OSD.Show(OSDType::MESSAGE_INFO, ZT("No different backup found"));
					}
				});
				button(g_Config.bZetaAutoSave ? ZT("Autosave 5 min: ON") : ZT("Autosave 5 min: OFF"))->OnClick.Add([this](EventParams &) {
					g_Config.bZetaAutoSave = !g_Config.bZetaAutoSave;
					RecreateViews();
				});
				zmark(2);
				button(g_Config.bZetaBotMsg ? ZT("Zeta Bot messages: ON") : ZT("Zeta Bot messages: OFF"))->OnClick.Add([this](EventParams &) {
					g_Config.bZetaBotMsg = !g_Config.bZetaBotMsg;
					RecreateViews();
				});
				button(g_Config.displayLayoutLandscape.bDisplayStretch ? ZT("Screen: Stretch to fit") : ZT("Screen: Original ratio"))->OnClick.Add([this](EventParams &) {
					g_Config.displayLayoutLandscape.bDisplayStretch = !g_Config.displayLayoutLandscape.bDisplayStretch;
					System_PostUIMessage(UIMessage::GPU_RENDER_RESIZED);
					System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
					RecreateViews();
				});
				{
					int comboFrames = 0;
					const int comboState = __ZetaComboState(&comboFrames);
					const std::string comboInfo = std::string(comboState == 1 ? ZT("Combo: recording") : comboState == 2 ? ZT("Combo: playing") : ZT("Combo: idle")) +
						"  (" + std::to_string(comboFrames / 60) + " s)";
					zmark(1);
					page->Add(new TextView(comboInfo));
				}
				button(std::string(ZT("Combo: Record")) + " " + std::to_string(comboSec_) + " s")->OnClick.Add([this](EventParams &) {
					__ZetaComboRecord(comboSec_);
					g_OSD.Show(OSDType::MESSAGE_INFO, ZT("Close the menu and do your combo"));
				});
				button(ZT("Combo: Play"))->OnClick.Add([this](EventParams &) {
					__ZetaComboPlay();
					g_OSD.Show(OSDType::MESSAGE_INFO, ZT("Close the menu to play the combo"));
				});
				button(ZT("Combo: Stop"))->OnClick.Add([this](EventParams &) {
					__ZetaComboStop();
					RecreateViews();
				});
				button(std::string(ZT("Combo length")) + ": " + std::to_string(comboSec_) + " s")->OnClick.Add([this](EventParams &) {
					comboSec_ = comboSec_ >= 20 ? 3 : (comboSec_ == 3 ? 5 : (comboSec_ == 5 ? 10 : 20));
					RecreateViews();
				});
				zmark(5);
				button("Cheat")->OnClick.Add([this](EventParams &) {
					g_Config.bEnableCheats = true;
					screenManager()->push(new CwCheatScreen(gamePath_));
				});
			}
#if PPSSPP_PLATFORM(ANDROID)
			zmark(4);
			button(g_Config.bZetaHD ? ZT("ZetaHD: ON") : ZT("ZetaHD: OFF"))->OnClick.Add([this](EventParams &) {
				g_Config.bZetaHD = !g_Config.bZetaHD;
				RecreateViews();
			});
			if (g_Config.bZetaHD) {
				button(ZT("Open ZetaHD"))->OnClick.Add([](EventParams &) {
					const std::string url = "zetahd://open?lang=" + g_Config.sLanguageIni;
					System_LaunchUrl(LaunchUrlType::BROWSER_URL, url.c_str());
				});
			}
#endif
			zmark(2);
			const char *monitor = !g_Config.bZetaMonitor ? ZL("Monitor performa: MATI", "Performance monitor: OFF") :
				g_Config.bZetaMonitorFull ? ZL("Monitor performa: LENGKAP", "Performance monitor: FULL") : ZL("Monitor performa: RINGKAS", "Performance monitor: SHORT");
			button(monitor)->OnClick.Add([this](EventParams &) {
				if (!g_Config.bZetaMonitor) {
					g_Config.bZetaMonitor = true;
					g_Config.bZetaMonitorFull = true;
				} else if (g_Config.bZetaMonitorFull) {
					g_Config.bZetaMonitorFull = false;
				} else {
					g_Config.bZetaMonitor = false;
				}
				RecreateViews();
			});
			zmark(1);
			if (!gamePath_.empty() && !g_Config.bEnableWlan) {
				button(ZL("Screenshot (tekan lalu kembali ke game)", "Screenshot (tap, then return to game)"))->OnClick.Add([](EventParams &) {
					g_zetaShotFrames = 3;
					g_OSD.Show(OSDType::MESSAGE_INFO, ZL("Kembali ke game untuk mengambil gambar.", "Return to the game to take the picture."));
				});
				button(g_zetaPauseRequest ? ZL("Jeda frame: NYALA", "Frame pause: ON") : ZL("Jeda frame: MATI", "Frame pause: OFF"))->OnClick.Add([this](EventParams &) {
					g_zetaPauseRequest = !g_zetaPauseRequest;
					if (!g_zetaPauseRequest && Core_IsStepping())
						Core_Resume();
					RecreateViews();
				});
			}
			const std::string sleep = std::string("Sleep timer: ") + (g_zetaSleepMinutes ? std::to_string(g_zetaSleepMinutes) + ZL(" menit", " min") : ZL("MATI", "OFF"));
			button(sleep)->OnClick.Add([this](EventParams &) {
				g_zetaSleepMinutes = g_zetaSleepMinutes == 0 ? 15 : g_zetaSleepMinutes == 15 ? 30 : g_zetaSleepMinutes == 30 ? 60 : 0;
				g_zetaSleepAt = g_zetaSleepMinutes ? time_now_d() + g_zetaSleepMinutes * 60.0 : 0.0;
				RecreateViews();
			});
			zmark(3);
			button(g_Config.bZetaPadUI ? "Gamepad UI: ON" : "Gamepad UI: OFF")->OnClick.Add([this](EventParams &) {
				g_Config.bZetaPadUI = !g_Config.bZetaPadUI;
				RecreateViews();
			});
			if (g_Config.bZetaPadUI) {
				page->Add(new TextView(ZL("Muncul setelah tombol gamepad ditekan. Geser dengan jari kalau tidak dikunci.", "Appears after you press a gamepad button. Drag it with a finger when unlocked.")));
				button(g_Config.bZetaPadLock ? ZL("Posisi: DIKUNCI", "Position: LOCKED") : ZL("Posisi: BEBAS", "Position: FREE"))->OnClick.Add([this](EventParams &) {
					g_Config.bZetaPadLock = !g_Config.bZetaPadLock;
					RecreateViews();
				});
				const char *styles[4] = { ZL("Gaya: Kotak", "Style: Boxes"), "Style: PS3", "Style: PS4", "Style: Xbox" };
				button(styles[std::clamp(g_Config.iZetaPadStyle, 0, 3)])->OnClick.Add([this](EventParams &) {
					g_Config.iZetaPadStyle = (g_Config.iZetaPadStyle + 1) % 4;
					RecreateViews();
				});
				button(g_Config.bZetaPadTrig ? "L2 / R2: ON" : "L2 / R2: OFF")->OnClick.Add([this](EventParams &) {
					g_Config.bZetaPadTrig = !g_Config.bZetaPadTrig;
					RecreateViews();
				});
				button(g_Config.bZetaPadInfo ? ZL("Info stik: ON", "Pad info: ON") : ZL("Info stik: OFF", "Pad info: OFF"))->OnClick.Add([this](EventParams &) {
					g_Config.bZetaPadInfo = !g_Config.bZetaPadInfo;
					RecreateViews();
				});
				for (int side = 1; side <= 2; side++) {
					const int code = side == 1 ? g_Config.iZetaL2Key : g_Config.iZetaR2Key;
					const std::string label = std::string(ZL("Rekam tombol ", "Learn button ")) + (side == 1 ? "L2" : "R2") +
						(g_zetaPad.learn == side ? ZL(": tekan di stik...", ": press it on the pad...") : code ? " (OK)" : "");
					button(label)->OnClick.Add([this, side](EventParams &) {
						g_zetaPad.learn = side;
						g_OSD.Show(OSDType::MESSAGE_INFO, ZL("Tekan tombolnya di stik sekarang.", "Press that button on the pad now."), 4.0f);
						RecreateViews();
					});
				}
				const char *colorNames[8] = { ZL("Warna badan: Bawaan", "Body color: Default"), ZL("Warna badan: Biru", "Body color: Blue"), ZL("Warna badan: Hijau", "Body color: Green"),
					ZL("Warna badan: Ungu", "Body color: Purple"), ZL("Warna badan: Putih", "Body color: White"), ZL("Warna badan: Hitam", "Body color: Black"), ZL("Warna badan: Pink", "Body color: Pink"), ZL("Warna badan: Buatan sendiri", "Body color: Custom") };
				button(colorNames[std::clamp(g_Config.iZetaPadColor, 0, 7)])->OnClick.Add([this](EventParams &) {
					g_Config.iZetaPadColor = (g_Config.iZetaPadColor + 1) % 8;
					RecreateViews();
				});
				if (g_Config.iZetaPadColor == 7) {
					page->Add(new PopupSliderChoice(&g_Config.iZetaPadColorR, 0, 255, 80, ZT("Red"), 5, screenManager()));
					page->Add(new PopupSliderChoice(&g_Config.iZetaPadColorG, 0, 255, 160, ZT("Green"), 5, screenManager()));
					page->Add(new PopupSliderChoice(&g_Config.iZetaPadColorB, 0, 255, 255, ZT("Blue"), 5, screenManager()));
				}
				button(ZL("Gambar untuk badan controller", "Image for the controller body"))->OnClick.Add([this](EventParams &) {
					const Path savePath = GetSysDirectory(DIRECTORY_SYSTEM) / "zeta_padbg.img";
					System_BrowseForImage(GetRequesterToken(), ZL("Gambar untuk badan controller", "Image for the controller body"), savePath, [this, savePath](std::string_view value, int converted) {
						if (converted != 1 && (value.empty() || !File::Copy(Path(value), savePath))) {
							g_OSD.Show(OSDType::MESSAGE_ERROR, ZL("Gambar tidak bisa dimuat", "Could not load the image"));
							return;
						}
						ZetaPadBgReload();
						g_Config.bZetaPadBg = true;
						g_OSD.Show(OSDType::MESSAGE_SUCCESS, ZL("Gambar dipasang di badan", "Image applied to the body"));
						RecreateViews();
					});
				});
				if (g_Config.bZetaPadBg) {
					page->Add(new PopupSliderChoice(&g_Config.iZetaPadBgAlpha, 10, 100, 80, ZL("Ketebalan gambar", "Image opacity"), 5, screenManager(), "%"));
					page->Add(new PopupSliderChoice(&g_Config.iZetaPadBgZoom, 100, 300, 100, ZL("Perbesar gambar", "Image zoom"), 10, screenManager(), "%"));
					page->Add(new PopupSliderChoice(&g_Config.iZetaPadBgX, 0, 100, 50, ZL("Geser kiri-kanan", "Move left-right"), 5, screenManager(), "%"));
					page->Add(new PopupSliderChoice(&g_Config.iZetaPadBgY, 0, 100, 50, ZL("Geser atas-bawah", "Move up-down"), 5, screenManager(), "%"));
					button(ZL("Lepas gambar", "Remove image"))->OnClick.Add([this](EventParams &) {
						g_Config.bZetaPadBg = false;
						RecreateViews();
					});
				}
				page->Add(new PopupSliderChoice(&g_Config.iZetaPadSize, 50, 200, 100, ZL("Ukuran gamepad", "Gamepad size"), 10, screenManager(), "%"));
			}
			zmark(4);
			button(g_Config.iZetaTranslate ? "Automatic Translate: ON" : "Automatic Translate: OFF")->OnClick.Add([this](EventParams &) {
				g_Config.iZetaTranslate = g_Config.iZetaTranslate ? 0 : std::clamp(g_Config.iZetaTranslateLang, 1, 3);
				if (g_Config.iZetaTranslate)
					g_OSD.Show(OSDType::MESSAGE_INFO, ZL("Butuh aplikasi Offline Translator dengan bahasa yang sudah diunduh.", "Needs the Offline Translator app with the languages downloaded."), 6.0f);
				RecreateViews();
			});
			const char *trLang[3] = { ZL("Bahasa terjemahan: Indonesia", "Translate to: Indonesian"), ZL("Bahasa terjemahan: Inggris", "Translate to: English"), ZL("Bahasa terjemahan: Melayu", "Translate to: Malay") };
			button(trLang[std::clamp(g_Config.iZetaTranslateLang, 1, 3) - 1])->OnClick.Add([this](EventParams &) {
				g_Config.iZetaTranslateLang = std::clamp(g_Config.iZetaTranslateLang, 1, 3) % 3 + 1;
				if (g_Config.iZetaTranslate)
					g_Config.iZetaTranslate = g_Config.iZetaTranslateLang;
				RecreateViews();
			});
			button(g_Config.bZetaPictureTranslate ? "Translate Picture: ON" : "Translate Picture: OFF")->OnClick.Add([this](EventParams &) {
				g_Config.bZetaPictureTranslate = !g_Config.bZetaPictureTranslate;
				RecreateViews();
			});
			button("Emulator PS1 / PS2")->OnClick.Add([this](EventParams &) {
				screenManager()->push(new ZetaEmuScreen());
			});
			button("Multiplayer")->OnClick.Add([this](EventParams &) {
				screenManager()->push(new ZetaMultiScreen());
			});
			ZetaVideoDir();
			button("Video Player")->OnClick.Add([this](EventParams &) {
				screenManager()->push(new ZetaVideoScreen());
			});
			zmark(1);
			button(g_Config.bZetaTime ? ZL("Kendali Waktu (L2 lambat, R2 cepat): ON", "Time Control (L2 slow, R2 fast): ON") : ZL("Kendali Waktu (L2 lambat, R2 cepat): OFF", "Time Control (L2 slow, R2 fast): OFF"))->OnClick.Add([this](EventParams &) {
				g_Config.bZetaTime = !g_Config.bZetaTime;
				RecreateViews();
			});
			button(g_Config.bZetaRewind ? ZL("Putar Balik (L3): ON", "Rewind (L3): ON") : ZL("Putar Balik (L3): OFF", "Rewind (L3): OFF"))->OnClick.Add([this](EventParams &) {
				g_Config.bZetaRewind = !g_Config.bZetaRewind;
				// PPSSPP menyimpan titik balik tiap sekian detik; 0 = mati.
				g_Config.iRewindSnapshotInterval = g_Config.bZetaRewind ? 30 : 0;
				RecreateViews();
			});
			zmark(3);
			button(g_Config.bZetaInputShow ? ZT("Input Show: ON") : ZT("Input Show: OFF"))->OnClick.Add([this](EventParams &) {
				g_Config.bZetaInputShow = !g_Config.bZetaInputShow;
				RecreateViews();
			});
			zmark(2);
			const bool fpsOn = (g_Config.iShowStatusFlags & (int)ShowStatusFlags::FPS_COUNTER) != 0;
			button(fpsOn ? ZT("Show FPS: ON") : ZT("Show FPS: OFF"))->OnClick.Add([this](EventParams &) {
				g_Config.iShowStatusFlags ^= (int)ShowStatusFlags::FPS_COUNTER;
				RecreateViews();
			});
			const std::string cpu = g_Config.iLockedCPUSpeed == 0 ? std::string(ZT("CPU lock: Auto")) : std::string(ZT("CPU lock")) + ": " + std::to_string(g_Config.iLockedCPUSpeed) + " MHz";
			button(cpu.c_str())->OnClick.Add([this](EventParams &) {
				const int speeds[4] = { 0, 222, 266, 333 };
				int next = 0;
				for (int i = 0; i < 4; i++) {
					if (g_Config.iLockedCPUSpeed == speeds[i]) next = (i + 1) % 4;
				}
				g_Config.iLockedCPUSpeed = speeds[next];
				g_OSD.Show(OSDType::MESSAGE_INFO, ZT("Fully applies after restarting the game"));
				RecreateViews();
			});
			zmark(3);
			button(ZT("Control mapping"))->OnClick.Add([this](EventParams &) {
				screenManager()->push(new ControlMappingScreen(gamePath_));
			});
			zmark(2);
			button(ZT("Graphics and shaders"))->OnClick.Add([this](EventParams &) {
				screenManager()->push(new GameSettingsScreen(gamePath_));
			});
			zmark(5);
			if (!gamePath_.empty() && !g_Config.bEnableWlan) {
				button("Zeta Scanner")->OnClick.Add([this](EventParams &) {
					screenManager()->push(new ZetaScanScreen());
				});
			}
			button("Project 60 FPS")->OnClick.Add([this](EventParams &) {
				screenManager()->push(new Zeta60Screen());
			});
			button("Auto-Patcher ISO")->OnClick.Add([this](EventParams &) {
				screenManager()->push(new ZetaPatchScreen());
			});
			button("Zeta Plugin")->OnClick.Add([this](EventParams &) {
				screenManager()->push(new ZetaPluginScreen());
			});
			// Susun tampilan: daftar kategori, atau isi satu kategori.
			const char *groups[5] = { ZL("Bermain (save, jeda, waktu, kombo)", "Playing (saves, pause, time, combos)"), ZL("Performa dan layar", "Performance and screen"),
				ZL("Gamepad dan tombol", "Gamepad and buttons"), ZL("Media dan online", "Media and online"), ZL("Modding (patcher, scanner, cheat)", "Modding (patcher, scanner, cheats)") };
			const int total = (int)page->GetNumSubviews();
			int shown = 0;
			for (size_t m = 0; m < marks.size(); m++) {
				const int end = m + 1 < marks.size() ? marks[m + 1].first : total;
				for (int i = marks[m].first; i < end; i++) {
					const bool on = marks[m].second == zetaGroup_;
					page->GetViewByIndex(i)->SetVisibility(on ? V_VISIBLE : V_GONE);
					shown += on;
				}
			}
			if (zetaGroup_ == 0) {
				for (int g = 1; g <= 5; g++) {
					button(groups[g - 1])->OnClick.Add([this, g](EventParams &) {
						zetaGroup_ = g;
						RecreateViews();
					});
				}
			} else {
				if (shown == 0)
					page->Add(new TextView(ZL("Buka menu ini saat sedang bermain.", "Open this menu while playing.")));
				button(ZL("< Semua kategori", "< All categories"))->OnClick.Add([this](EventParams &) {
					zetaGroup_ = 0;
					RecreateViews();
				});
			}
		} else if (section_ == 4) {
			// Pilihan Button style: tulis file ke PSP/SYSTEM/buttons.svg, aplikasi membacanya saat dibuka
			size_t listSize = 0;
			uint8_t *listData = g_VFS.ReadFile("zeta_buttons/list.txt", &listSize);
			const std::string list = listData ? std::string((const char *)listData, listSize) : std::string();
			delete[] listData;
			if (list.empty()) {
				page->Add(new TextView(ZT("No button styles found in this build")));
			}
			page->Add(new ZetaCard(ZT("Restart now"), 360.0f, 44.0f, ZetaAccent(), 0xFF201810))->OnClick.Add([](EventParams &) {
				System_RestartApp("");
			});
			size_t pos = 0;
			while (pos < list.size()) {
				size_t end = list.find('\n', pos);
				if (end == std::string::npos) end = list.size();
				const std::string line = list.substr(pos, end - pos);
				pos = end + 1;
				const size_t bar = line.find('|');
				if (bar == std::string::npos) continue;
				const std::string id = line.substr(0, bar), name = line.substr(bar + 1);
				const bool on = g_Config.sZetaButtonStyle == id;
				page->Add(new ZetaCard(std::string(ZT("Button")) + " \"" + name + "\"", 460.0f, 44.0f, on ? ZetaAccent() : 0x40FFFFFF, on ? 0xFF201810 : 0xFFFFFFFF))->OnClick.Add([this, id](EventParams &) {
					const Path target = GetSysDirectory(DIRECTORY_SYSTEM) / "buttons.svg";
					if (id == "default") {
						File::Delete(target);
					} else {
						size_t sz = 0;
						uint8_t *data = g_VFS.ReadFile(("zeta_buttons/" + id + ".svg").c_str(), &sz);
						if (!data) {
							g_OSD.Show(OSDType::MESSAGE_ERROR, ZT("Could not read this style"));
							return;
						}
						File::WriteDataToFile(false, data, sz, target);
						delete[] data;
					}
					g_Config.sZetaButtonStyle = id;
					g_OSD.Show(OSDType::MESSAGE_SUCCESS, ZT("Restart ZetaPSP to apply the button style"));
					RecreateViews();
				});
			}
		} else if (section_ == 3) {
			auto button = [page](std::string_view text) {
				return page->Add(new ZetaCard(text, 480.0f, 44.0f, 0x40FFFFFF, 0xFFFFFFFF));
			};
			const std::string_view presets[6] = { ZT("L2/R2: Off"), ZT("L2/R2: Quick system (load, fast forward)"), ZT("L2/R2: Quick save (save, load)"),
				ZT("L2/R2: Macro fighting/sports (Square+Cross, Triangle+Circle)"), ZT("L2/R2: Shooter (aim, fire)"), ZT("L2/R2: Racing (brake, gas)") };
			button(presets[preset_])->OnClick.Add([this](EventParams &) {
				TouchControlConfig &touch = g_Config.touchControlsLandscape;
				if (touch.touchLKey.x < 0.0f) {
					g_OSD.Show(OSDType::MESSAGE_INFO, ZT("Open a game once so buttons can be placed"));
					return;
				}
				preset_ = (preset_ + 1) % 6;
				// Dua slot tombol kustom terakhir dipakai sebagai L2 dan R2, di atas L dan R
				const int l2 = TouchControlConfig::CUSTOM_BUTTON_COUNT - 2, r2 = l2 + 1;
				touch.touchCustom[l2].show = preset_ != 0;
				touch.touchCustom[r2].show = preset_ != 0;
				if (preset_ != 0) {
					// Nomor bit: 0 kotak, 1 segitiga, 2 lingkaran, 3 silang, 10 L, 11 R, 13 fast forward, 16 simpan state, 17 muat state
					static const uint64_t keys[6][2] = { { 0, 0 }, { 1ULL << 17, 1ULL << 13 }, { 1ULL << 16, 1ULL << 17 },
						{ (1ULL << 0) | (1ULL << 3), (1ULL << 1) | (1ULL << 2) }, { 1ULL << 10, 1ULL << 11 }, { 1ULL << 0, 1ULL << 3 } };
					g_Config.CustomButton[l2] = { keys[preset_][0], 16, 3, false, false };
					g_Config.CustomButton[r2] = { keys[preset_][1], 17, 4, false, false };
					touch.touchLKey.y = std::max(touch.touchLKey.y, 0.24f);
					touch.touchRKey.y = std::max(touch.touchRKey.y, 0.24f);
					touch.touchCustom[l2].x = touch.touchLKey.x;
					touch.touchCustom[r2].x = touch.touchRKey.x;
					touch.touchCustom[l2].y = touch.touchCustom[r2].y = 0.07f;
				}
				RecreateViews();
			});
			page->Add(new TextView(ZT("Free cam (beta, 3D games only)")));
			page->Add(new TextView(ZetaCamText()));
			button(g_zetaFreeCamOn ? ZT("Free cam joystick: ON") : ZT("Free cam joystick: OFF"))->OnClick.Add([this](EventParams &) {
				g_zetaFreeCamOn = !g_zetaFreeCamOn;
				g_Config.touchControlsLandscape.touchRightAnalogStick.show = false;
				g_OSD.Show(OSDType::MESSAGE_INFO, g_zetaFreeCamOn ? ZL("Free cam: stik kiri menggerakkan kamera", "Free cam: left stick moves the camera") : "Free cam off");
				RecreateViews();
			});
			button(std::string(ZT("Free cam speed")) + ": " + std::to_string((int)g_zetaCamSpeed))->OnClick.Add([this](EventParams &) {
				g_zetaCamSpeed = g_zetaCamSpeed >= 50.0f ? 2.0f : (g_zetaCamSpeed >= 20.0f ? 50.0f : (g_zetaCamSpeed >= 10.0f ? 20.0f : (g_zetaCamSpeed >= 5.0f ? 10.0f : 5.0f)));
				RecreateViews();
			});
			page->Add(new TextView(ZT("Tap a direction, close the menu, play 2 seconds, then reopen to read the status")));
			page->Add(new TextView(ZetaCamText()));
			auto move = [this](int axis, float dir) {
				if (g_Config.bEnableWlan) return;
				ZetaCamAdd(axis, dir * step_);
				g_OSD.Show(OSDType::MESSAGE_INFO, ZetaCamText());
				System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
			};
			const std::string_view dirs[6] = { ZT("Left"), ZT("Right"), ZT("Up"), ZT("Down"), ZT("Closer"), ZT("Farther") };
			for (int i = 0; i < 6; i++) {
				button(dirs[i])->OnClick.Add([move, i](EventParams &) {
					move(i / 2, (i == 1 || i == 2 || i == 5) ? 1.0f : -1.0f);
				});
			}
			button(std::string(ZT("Step")) + ": " + ZetaNum(step_))->OnClick.Add([this](EventParams &) {
				step_ = step_ >= 10.0f ? 0.5f : (step_ >= 5.0f ? 10.0f : (step_ >= 2.0f ? 5.0f : (step_ >= 1.0f ? 2.0f : 1.0f)));
				RecreateViews();
			});
			button(ZT("Reset camera"))->OnClick.Add([](EventParams &) {
				ZetaCamReset();
				g_OSD.Show(OSDType::MESSAGE_INFO, ZetaCamText());
				System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
			});
		} else {
			page->Add(new TextView(ZT("Not available yet:")));
			page->Add(new TextView(ZT("Button styles, combo recorder, video recording")));
			page->Add(new TextView(ZT("Hitbox, AI tracking, auto dodge (per game)")));
		}
	}

private:
	int section_ = 0;
	int zetaGroup_ = 0;
	static inline int preset_ = 0;
	static inline int comboSec_ = 5;
	static inline float step_ = 1.0f;  // tetap saat keluar-masuk menu
};

UIScreen *CreateZetaXyzScreen(const Path &gamePath) {
	return new ZetaXyzScreen(gamePath);
}

void MainScreen::CreateViews() {
	// Suara menu dinyalakan satu kali supaya semua pengguna mendengar suara baru
	if (!g_Config.bZetaSfxInit) {
		g_Config.bUISound = true;
		g_Config.bZetaSfxInit = true;
	}
	zetaClock_ = nullptr;
	zetaInfo_ = nullptr;
	zetaTitle_ = nullptr;
	g_Config.bZetaBgmGameRunning = false;
	System_Notify(SystemNotification::ZETA_BGM_UPDATE);
	// Information in the top left.
	// Back button to the bottom left.
	// Scrolling action menu to the right.
	using namespace UI;

	const bool vertical = GetDeviceOrientation() == DeviceOrientation::Portrait;

	auto mm = GetI18NCategory(I18NCat::MAINMENU);

	// Thie is the true root, leaves room for persistent notifications.
	root_ = new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, FILL_PARENT));

	tabHolder_ = new TabHolder(ORIENT_HORIZONTAL, 64, TabHolderFlags::Default, nullptr, nullptr, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, 1.0f, Margins(12, vertical ? 0 : 12, 0, 0)));
	ViewGroup *leftColumn = tabHolder_;
	tabHolder_->SetTag("MainScreenGames");
	gameBrowsers_.clear();

	tabHolder_->SetClip(true);

	bool showRecent = g_Config.iMaxRecent > 0;
	bool hasStorageAccess = !System_GetPropertyBool(SYSPROP_SUPPORTS_PERMISSIONS) ||
		System_GetPermissionStatus(SYSTEM_PERMISSION_STORAGE) == PERMISSION_STATUS_GRANTED;
	bool storageIsTemporary = IsTempPath(GetSysDirectory(DIRECTORY_SAVEDATA)) && !confirmedTemporary_;
	if (showRecent && !hasStorageAccess) {
		showRecent = g_recentFiles.HasAny();
	}

	if (showRecent) {
		CreateRecentTab();
	}
	recentTabShown_ = showRecent;
	createdMainTabs_ = true;

	Button *focusButton = nullptr;
	if (hasStorageAccess) {
		CreateBrowserTab(Path(g_Config.currentDirectory), "Games", "How to get games", getGamesUri, BrowseFlags::STANDARD, &g_Config.iGameBrowserView2, &g_Config.fGameListScrollPosition);
		CreateBrowserTab(GetSysDirectory(DIRECTORY_GAME), "Homebrew & Demos", "How to get homebrew & demos", getHomebrewUri, BrowseFlags::HOMEBREW_STORE, &g_Config.iGameBrowserView3, &g_Config.fHomebrewScrollPosition);

		if (g_Config.bRemoteTab && !g_Config.sLastRemoteISOServer.empty()) {
			Path remotePath(FormatRemoteISOUrl(g_Config.sLastRemoteISOServer.c_str(), g_Config.iLastRemoteISOPort, RemoteSubdir().c_str()));
			GameBrowser *remoteBrowser = CreateBrowserTab(remotePath, "Remote disc streaming", "Remote disc streaming", remoteGamesUri, BrowseFlags::NAVIGATE, &g_Config.iGameBrowserView4, &g_Config.fRemoteScrollPosition, I18NCat::REMOTEISO);
			remoteBrowser->SetHomePath(remotePath);
		}

		if (g_lastMainScreenTab >= 0 && g_lastMainScreenHadRecent == showRecent) {
			tabHolder_->SetCurrentTab(g_lastMainScreenTab, true);
		} else {
			// 0 is Recent, 1 is Games, 2 is Homebrew & Demos.
			int defaultTab = std::clamp(g_Config.iDefaultTab, 0, 2);
			if (defaultTab == 0 && (!showRecent || !g_recentFiles.HasAny())) {
				// Nothing to show in Recent.
				defaultTab = 1;
			}
			// Without the Recent tab, the others move down one.
			tabHolder_->SetCurrentTab(showRecent ? defaultTab : defaultTab - 1, true);
		}

		if (backFromStore_ || showHomebrewTab) {
			// After Games, which is first if there's no Recent tab.
			tabHolder_->SetCurrentTab(showRecent ? 2 : 1, true);
			backFromStore_ = false;
			showHomebrewTab = false;
		}

		if (storageIsTemporary) {
			LinearLayout *buttonHolder = new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(WRAP_CONTENT, WRAP_CONTENT));
			buttonHolder->Add(new Spacer(new LinearLayoutParams(1.0f)));
			focusButton = new Button(mm->T("SavesAreTemporaryIgnore", "Ignore warning"), new LinearLayoutParams(WRAP_CONTENT, WRAP_CONTENT));
			focusButton->SetPadding(32, 16);
			buttonHolder->Add(focusButton)->OnClick.Add([this](UI::EventParams &e) {
				confirmedTemporary_ = true;
				RecreateViews();
			});
			buttonHolder->Add(new Spacer(new LinearLayoutParams(1.0f)));

			leftColumn->Add(new Spacer(new LinearLayoutParams(0.1f)));
			leftColumn->Add(new TextView(mm->T("SavesAreTemporary", "PPSSPP saving in temporary storage"), ALIGN_HCENTER, false));
			leftColumn->Add(new TextView(mm->T("SavesAreTemporaryGuidance", "Extract PPSSPP somewhere to save permanently"), ALIGN_HCENTER, false));
			leftColumn->Add(new Spacer(10.0f));
			leftColumn->Add(buttonHolder);
			leftColumn->Add(new Spacer(new LinearLayoutParams(0.1f)));
		}
	} else {
		if (!showRecent) {
			leftColumn = new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, 1.0f));
			// Just so it's destroyed on recreate.
			leftColumn->Add(tabHolder_);
			tabHolder_->SetVisibility(V_GONE);
		}

		LinearLayout *buttonHolder = new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(WRAP_CONTENT, WRAP_CONTENT));
		buttonHolder->Add(new Spacer(new LinearLayoutParams(1.0f)));
		focusButton = new Button(mm->T("Give PPSSPP permission to access storage"), new LinearLayoutParams(WRAP_CONTENT, WRAP_CONTENT));
		focusButton->SetPadding(32, 16);
		buttonHolder->Add(focusButton)->OnClick.Handle(this, &MainScreen::OnAllowStorage);
		buttonHolder->Add(new Spacer(new LinearLayoutParams(1.0f)));

		leftColumn->Add(new Spacer(new LinearLayoutParams(0.1f)));
		leftColumn->Add(buttonHolder);
		leftColumn->Add(new Spacer(10.0f));
		leftColumn->Add(new TextView(mm->T("PPSSPP can't load games or save right now"), ALIGN_HCENTER, false));
		leftColumn->Add(new Spacer(new LinearLayoutParams(0.1f)));
	}

	if (vertical) {
		LinearLayout *header = new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(0, 24, 0, 24)));
		header->SetSpacing(4.0f);
		header->Add(new LogoView(true, new LinearLayoutParams(1.0f)));

		LinearLayout *buttonGroup = new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(WRAP_CONTENT, WRAP_CONTENT, 1.0f, UI::Gravity::G_VCENTER));

		// buttonGroup->SetPadding(Margins(0, 0, 0, 12));

		CreateMainButtons(buttonGroup, vertical);
		header->Add(buttonGroup);

		LinearLayout *rootLayout = new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(1.0f, Margins(12, 0, 12, 0)));
		rootLayout->SetSpacing(0.0f);

		leftColumn->ReplaceLayoutParams(new LinearLayoutParams(1.0f));
		rootLayout->Add(header);
		rootLayout->Add(leftColumn);
		root_->Add(rootLayout);

		// no space for a fullscreen button!
	} else {
		// ZetaPSP: beranda gaya konsol
		const uint32_t white = 0xFFFFFFFF, grey = 0xFFD0BCAE;
		LinearLayout *bar = new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(20, 10, 20, 0)));
		bar->SetSpacing(6.0f);
		auto view = [this](int v, int tab) {
			g_zetaView = v;
			g_zetaTab = tab;
			RecreateViews();
		};
		bar->Add(new ZetaText("Game", 66.0f, 48.0f, 0, g_zetaView == 0 ? white : grey, g_zetaView == 0))->OnClick.Add([view](UI::EventParams &) { view(0, 0); });
		bar->Add(new ZetaText(mm->T("Recent"), 90.0f, 48.0f, 0, grey, g_zetaView == 1 && g_zetaTab == 0))->OnClick.Add([view](UI::EventParams &) { view(1, 0); });
		bar->Add(new ZetaText(mm->T("Credits"), 90.0f, 48.0f, 0, grey))->OnClick.Handle(this, &MainScreen::OnCredits);
		if (System_GetPropertyBool(SYSPROP_HAS_FILE_BROWSER)) {
			bar->Add(new ZetaText(mm->T("Load", "Load..."), 84.0f, 48.0f, 0, grey))->OnClick.Handle(this, &MainScreen::OnLoadFile);
		}
		bar->Add(new ZetaText("Homebrew", 116.0f, 48.0f, 0, grey, g_zetaView == 1 && g_zetaTab == 2))->OnClick.Add([view](UI::EventParams &) { view(1, 2); });
		bar->Add(new ZetaText(mm->T("Connection"), 124.0f, 48.0f, 0, grey))->OnClick.Add([this](UI::EventParams &) {
			GameSettingsScreen *settings = new GameSettingsScreen(Path());
			settings->OpenNetworking();
			screenManager()->push(settings);
		});
		bar->Add(new ZetaText("XYZ", 60.0f, 48.0f, 0, grey))->OnClick.Add([this](UI::EventParams &) {
			screenManager()->push(CreateZetaXyzScreen(Path()));
		});
		bar->Add(new Spacer(0.0f, new LinearLayoutParams(1.0f)));
		bar->Add(new ZetaText("Emulator", 100.0f, 48.0f, 0x50FFFFFF, white))->OnClick.Add([this](UI::EventParams &) {
			screenManager()->push(new ZetaEmuScreen());
		});
		bar->Add(new Choice(ImageID("I_GEAR"), new LinearLayoutParams(56.0f, 48.0f)))->OnClick.Handle(this, &MainScreen::OnGameSettings);
		zetaClock_ = bar->Add(new TextView("", ALIGN_VCENTER, false, new LinearLayoutParams(130.0f, WRAP_CONTENT, 0.0f, UI::Gravity::G_VCENTER)));

		LinearLayout *rootLayout = new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(1.0f));
		rootLayout->Add(bar);
		leftColumn->ReplaceLayoutParams(new LinearLayoutParams(1.0f));
		rootLayout->Add(leftColumn);
		root_->Add(rootLayout);

		if (g_zetaView == 1) {
			tabHolder_->SetCurrentTab(g_zetaTab, true);
		} else {
			leftColumn->SetVisibility(V_GONE);

			auto scan = [](const Path &dir, const char *filter, std::vector<std::string> &out) {
				std::vector<File::FileInfo> found;
				File::GetFilesInDir(dir, &found, filter);
				for (const auto &info : found) {
					if (info.isDirectory && !File::Exists(info.fullName / "EBOOT.PBP")) continue;
					const std::string path = info.fullName.ToString();
					if (std::find(out.begin(), out.end(), path) == out.end()) out.push_back(path);
				}
			};
			// Memindai folder itu lambat di Android, jadi hasilnya dipakai ulang selama 60 detik.
			static std::vector<std::string> cachedGames, cachedBrew;
			static Path cachedDir;
			static double cachedAt = -1000.0;
			if (cachedDir != g_Config.currentDirectory || time_now_d() - cachedAt > 60.0) {
				cachedGames.clear();
				cachedBrew.clear();
				scan(g_Config.currentDirectory, "iso:cso:chd:pbp:", cachedGames);
				scan(GetSysDirectory(DIRECTORY_GAME), "pbp:", cachedBrew);
				cachedDir = g_Config.currentDirectory;
				cachedAt = time_now_d();
			}
			std::vector<std::string> games = g_recentFiles.GetRecentFiles();
			for (const std::string &path : cachedGames) {
				if (std::find(games.begin(), games.end(), path) == games.end()) games.push_back(path);
			}
			if (games.size() > 30) games.resize(30);
			std::vector<std::string> homebrew = cachedBrew;
			if (homebrew.size() > 20) homebrew.resize(20);

			auto makeRow = [](LinearLayout *parent, const Margins &margins) {
				ScrollView *scroll = parent->Add(new ScrollView(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, margins)));
				LinearLayout *row = scroll->Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(WRAP_CONTENT, WRAP_CONTENT)));
				row->SetSpacing(10.0f);
				return row;
			};
			auto addGame = [this](LinearLayout *row, const std::string &file, float size, float big) {
				row->Add(new ZetaTile(Path(file), "", &zetaFocusPath_, size, big))->OnClick.Add([this, file](UI::EventParams &) {
					// Ketuk pertama memilih, ketuk kedua memainkan
					if (zetaFocusPath_ == Path(file)) {
						UI::PlayUISound(UI::UISound::CONFIRM);
						LaunchFile(screenManager(), nullptr, Path(file));
					} else {
						UI::PlayUISound(UI::UISound::SELECT);
						zetaFocusPath_ = Path(file);
					}
				});
			};

			zetaFocusPath_ = games.empty() ? Path() : Path(games[0]);
			LinearLayout *row = makeRow(rootLayout, Margins(24, 16, 24, 0));
			const std::string channelUrl = "https://youtube.com/@zetamodder";
			row->Add(new ZetaTile(Path(), "YT", nullptr, 92.0f, 132.0f))->OnClick.Add([channelUrl](UI::EventParams &) {
				System_LaunchUrl(LaunchUrlType::BROWSER_URL, channelUrl.c_str());
			});
			for (const std::string &file : games) {
				addGame(row, file, 92.0f, 132.0f);
			}
			if (System_GetPropertyBool(SYSPROP_HAS_FOLDER_BROWSER)) {
				row->Add(new ZetaTile(Path(), "+", nullptr, 92.0f, 132.0f))->OnClick.Add([this](UI::EventParams &) {
					auto mm2 = GetI18NCategory(I18NCat::MAINMENU);
					System_BrowseForFolder(GetRequesterToken(), mm2->T("Choose folder"), g_Config.currentDirectory, [this](std::string_view folder, int) {
						g_Config.currentDirectory = Path(std::string(folder));
						RecreateViews();
					});
				});
			}

			static std::string cachedFree;
			static double freeAt = -1000.0;
			zetaFreeText_ = cachedFree;
			int64_t space = 0;
			if (time_now_d() - freeAt > 60.0 && free_disk_space(GetSysDirectory(DIRECTORY_PSP), space) && space >= 0) {
				char text[64];
				snprintf(text, sizeof(text), "%.1f GB", (double)space / (1024.0 * 1024.0 * 1024.0));
				zetaFreeText_ = std::string(mm->T("Free space")) + ": " + text;
				cachedFree = zetaFreeText_;
				freeAt = time_now_d();
			}
			zetaTitle_ = rootLayout->Add(new TextView("", ALIGN_LEFT, false, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(28, 12, 24, 2))));
			zetaTitle_->SetBig(true);
			zetaInfo_ = rootLayout->Add(new TextView(zetaFreeText_, ALIGN_LEFT, false, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(28, 0, 24, 8))));
			if (!games.empty()) {
				LinearLayout *actions = rootLayout->Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(24, 0, 24, 0))));
				actions->SetSpacing(10.0f);
				actions->Add(new ZetaText(mm->T("Play"), 190.0f, 48.0f, 0xFFFFFFFF, 0xFF301C10))->OnClick.Add([this](UI::EventParams &) {
					if (!zetaFocusPath_.empty()) LaunchFile(screenManager(), nullptr, zetaFocusPath_);
				});
				actions->Add(new ZetaText(mm->T("Random"), 130.0f, 48.0f, 0x50FFFFFF, white))->OnClick.Add([this, games](UI::EventParams &) {
					LaunchFile(screenManager(), nullptr, Path(games[(size_t)(time_now_d() * 1000.0) % games.size()]));
				});
			}
			if (!homebrew.empty()) {
				rootLayout->Add(new TextView("Homebrew Game", ALIGN_LEFT, false, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(28, 14, 24, 4))));
				LinearLayout *brew = makeRow(rootLayout, Margins(24, 0, 24, 8));
				for (const std::string &file : homebrew) {
					addGame(brew, file, 64.0f, 76.0f);
				}
			}
		}
	}

	if (focusButton) {
		root_->SetDefaultFocusView(focusButton);
	} else if (tabHolder_->GetVisibility() != V_GONE) {
		root_->SetDefaultFocusView(tabHolder_);
	}

	root_->SetTag("mainroot");

	const UI::Drawable dismissableBackground = screenManager()->getUIContext()->GetTheme().itemDownStyle.background;

	auto CreateDismissableBar = [this, dismissableBackground](std::string_view message, std::string_view action, std::function<void()> onDismiss) {
		Margins margins(12, 12);
		UI::LinearLayout *bar = new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, margins));
		bar->SetPadding(Margins(12, 8, 8, 8));

		UI::Margins textMargins(0, 0);
		UI::Margins buttonMargins(0, 0);
		UI::Drawable solid(dismissableBackground);
		bar->SetBG(solid);

		bar->Add(new TextView(message, FLAG_WRAP_TEXT, false, new LinearLayoutParams(1.0f, UI::Gravity::G_VCENTER, textMargins)));
		if (!action.empty()) {
			bar->Add(new Choice(action, new LinearLayoutParams(0.0f, UI::Gravity::G_VCENTER, buttonMargins)))->OnClick.Handle(this, &MainScreen::OnDownloadUpgrade);
		}

		Choice *dismiss = bar->Add(new Choice("", ImageID("I_CROSS"), new LinearLayoutParams(0.0f, UI::Gravity::G_VCENTER, buttonMargins)));
		dismiss->OnClick.Add([this, onDismiss](UI::EventParams &e) {
			onDismiss();
			RecreateViews();
		});

		bar->SetRoundCorners();
		return bar;
	};

	if (!g_Config.sUpgradeMessage.empty()) {
		auto di = GetI18NCategory(I18NCat::DIALOG);
		std::string upgradeMessage(di->T("New version of PPSSPP available"));
		// The version only really fits in the horizontal layout.
		upgradeMessage += ": " + g_Config.sUpgradeVersion;
		UI::LinearLayout *upgradeBar = CreateDismissableBar(upgradeMessage, di->T("Download"), []() {
			g_Config.DismissUpgrade();
			g_Config.Save("dismissupgrade");
		});

		// Slip in at the top.
		root_->Insert(0, upgradeBar);
	}

#if PPSSPP_PLATFORM(WINDOWS) && PPSSPP_ARCH(X86)
	if (cpu_info.OS64bit && !g_Config.bWow64WarningDismissed) {
		auto di = GetI18NCategory(I18NCat::DIALOG);
		std::string_view message = di->T("You're running the 32-bit version. Use PPSSPPWindows64.exe instead for best performance.");
		UI::LinearLayout *upgradeBar = CreateDismissableBar(message, "", [this]() {
			g_Config.bWow64WarningDismissed = true;
			g_Config.Save("dismisswow64");
		});
		root_->Insert(0, upgradeBar);
	}
#endif
}

bool MainScreen::key(const KeyInput &key) {
	if (key.flags & KeyInputFlags::DOWN) {
		if (key.keyCode == NKCODE_F && (key.flags & KEY_MOD_SHORTCUT) && System_GetPropertyBool(SYSPROP_HAS_TEXT_INPUT_DIALOG)) {
			auto se = GetI18NCategory(I18NCat::SEARCH);
			System_InputBoxGetString(GetRequesterToken(), se->T("Search term"), searchFilter_, false, [this](std::string_view value, int) {
				searchFilter_ = StripSpaces(value);
				searchChanged_ = true;
			});
		}
	}

	bool retval = UIBaseScreen::key(key);
	if (retval) {
		return true;
	}

	// This is not a DialogScreen so we have to implement behavior here too.
	// However we add a small safety hatch by checking for gamepad, and for now we only allow this behavior
	// on Android. Might reconsider for other platforms.
	#if PPSSPP_PLATFORM(ANDROID)
	if (key.flags & KeyInputFlags::DOWN) {
		if ((key.deviceId == DEVICE_ID_PAD_0 || key.deviceId == DEVICE_ID_XINPUT_0) && UI::IsEscapeKey(key)) {
			System_ExitApp();
		}
	}
	#endif
	return true;
}

void MainScreen::RefreshGamesTab() {
	// Games comes after Recent, when that's shown.
	const size_t gamesTab = recentTabShown_ ? 1 : 0;
	if (gamesTab < gameBrowsers_.size()) {
		gameBrowsers_[gamesTab]->RequestRefresh();
	}
}

void MainScreen::OnAllowStorage(UI::EventParams &e) {
	System_AskForPermission(SYSTEM_PERMISSION_STORAGE);
}

// See Config::SupportsUpgradeCheck() if you add more platforms.
void MainScreen::OnDownloadUpgrade(UI::EventParams &e) {
#if PPSSPP_PLATFORM(ANDROID)
	// Go to app store
	if (System_GetPropertyBool(SYSPROP_APP_GOLD)) {
		System_LaunchUrl(LaunchUrlType::BROWSER_URL, "market://details?id=org.ppsspp.ppssppgold");
	} else {
		System_LaunchUrl(LaunchUrlType::BROWSER_URL, "market://details?id=org.ppsspp.ppsspp");
	}
#elif PPSSPP_PLATFORM(WINDOWS)
	System_LaunchUrl(LaunchUrlType::BROWSER_URL, "https://www.ppsspp.org/download");
#elif PPSSPP_PLATFORM(IOS_APP_STORE)
	System_LaunchUrl(LaunchUrlType::BROWSER_URL, "itms-apps://itunes.apple.com/app/id6496972903");
#else
	// Go directly to ppsspp.org and let the user sort it out
	// (for details and in case downloads doesn't have their platform.)
	System_LaunchUrl(LaunchUrlType::BROWSER_URL, "https://www.ppsspp.org/");
#endif
}

void MainScreen::sendMessage(UIMessage message, const char *value) {
	// Always call the base class method first to handle the most common messages.
	UIBaseScreen::sendMessage(message, value);

	if (message == UIMessage::REQUEST_GAME_BOOT) {
		LaunchFile(screenManager(), this, Path(value));
	} else if (message == UIMessage::PERMISSION_GRANTED && !strcmp(value, "storage")) {
		RecreateViews();
	} else if (message == UIMessage::RECENT_FILES_CHANGED) {
		RecreateViews();
	}
}

void MainScreen::update() {
	UIScreen::update();
	UpdateUIState(UISTATE_MENU);

	if (zetaClock_) {
		static const char *const zoneNames[3] = { "WIB", "WITA", "WIT" };
		const int zone = std::clamp(g_Config.iZetaTimeZone, 0, 2);
		const time_t now = time(nullptr) + (7 + zone) * 3600;
		const struct tm *t = gmtime(&now);
		char text[24];
		snprintf(text, sizeof(text), "%02d:%02d %s", t->tm_hour, t->tm_min, zoneNames[zone]);
		zetaClock_->SetText(text);
	}

	if (zetaInfo_ && zetaTitle_ && !zetaFocusPath_.empty()) {
		std::shared_ptr<GameInfo> ginfo = g_gameInfoCache->GetInfo(nullptr, zetaFocusPath_, GameInfoFlags::PARAM_SFO);
		if (ginfo->Ready(GameInfoFlags::PARAM_SFO)) {
			zetaTitle_->SetText(ginfo->GetTitle());
			std::string line = ginfo->id;
			std::string played;
			if (g_Config.TimeTracker().GetPlayedTimeString(ginfo->id, &played)) {
				line += "  |  " + played;
			}
			if (!zetaFreeText_.empty()) {
				line += "  |  " + zetaFreeText_;
			}
			zetaInfo_->SetText(line);
		}
	}
#ifdef DARWIN_CLOUD_DOWNLOADS
	if (!g_cloudLaunchPath.empty()) {
		std::string error;
		switch (DarwinCloudDownloadState(g_cloudLaunchPath, &error)) {
		case CloudFileState::Downloading:
		case CloudFileState::Busy:
			break;
		case CloudFileState::Local:
		{
			const Path path = g_cloudLaunchPath;
			g_cloudLaunchPath.clear();
			g_gameInfoCache->Forget(path);
			LaunchFile(screenManager(), this, path);
			break;
		}
		case CloudFileState::Failed:
			g_OSD.Show(OSDType::MESSAGE_ERROR, g_cloudLaunchPath.GetFilename(), error);
			g_cloudLaunchPath.clear();
			break;
		case CloudFileState::Cancelled:
			g_cloudLaunchPath.clear();
			break;
		}
	}
#endif

	if (packGeneration_ != GamePacker::Generation()) {
		// A pack finished: a new file, and maybe the original gone.
		packGeneration_ = GamePacker::Generation();
		const GamePacker::Result result = GamePacker::LastResult();
		if (restoreFocusGamePath_ == result.oldPath) {
			restoreFocusGamePath_ = result.newPath;
		}
		for (auto browser : gameBrowsers_) {
			browser->RequestRefresh();
		}
	}

	if (searchChanged_) {
		for (auto browser : gameBrowsers_) {
			if (browser->GetVisibility() == UI::V_VISIBLE) {
				browser->SetSearchFilter(searchFilter_, false);
			}
		}
		searchChanged_ = false;
	}
}

void MainScreen::OnLoadFile(UI::EventParams &e) {
	if (System_GetPropertyBool(SYSPROP_HAS_FILE_BROWSER)) {
		auto mm = GetI18NCategory(I18NCat::MAINMENU);
		System_BrowseForFile(GetRequesterToken(), mm->T("Load"), BrowseFileType::BOOTABLE, [](std::string_view value, int) {
			System_PostUIMessage(UIMessage::REQUEST_GAME_BOOT, value);
		});
	}
}

void MainScreen::DrawBackground(UIContext &dc) {
	if (highlightedBackgrounds_.empty()) {
		return;
	}

	constexpr float fadeTime = 0.25f;

	double now = time_now_d();

	for (auto iter = highlightedBackgrounds_.begin(); iter != highlightedBackgrounds_.end(); ) {
		std::shared_ptr<GameInfo> ginfo;
		ginfo = g_gameInfoCache->GetInfo(dc.GetDrawContext(), iter->gamePath, GameInfoFlags::PIC1);
		float timeSinceStart = float(now - std::max(iter->startTime, ginfo->pic1.timeLoaded));
		float alpha = std::clamp(timeSinceStart / fadeTime, 0.0f, 1.0f);
		if (iter->endTime > 0.0) {
			// TODO: Consider only fading out if it's the last one in the list, to avoid background shine-through.
			float fadeOutAlpha = std::max(0.0f, float(now - iter->endTime) / fadeTime);
			if (fadeOutAlpha > 1.0f) {
				iter = highlightedBackgrounds_.erase(iter);
				continue;
			}
			alpha *= 1.0f - fadeOutAlpha;
		}
		iter++;

		if (!ginfo->pic1.texture) {
			continue;
		}

		DrawBackgroundTexture(dc, ginfo->pic1.texture, Lin::Vec3(0.0f, 0.0f, 0.0f), alpha);
	}
	// ZetaPSP: bayangan atas-bawah ala konsol.
	if (GetDeviceOrientation() != DeviceOrientation::Portrait && g_zetaView == 0) {
		const Bounds b = dc.GetBounds();
		dc.Flush();
		dc.BeginNoTex();
		dc.Draw()->RectVGradient(b.x, b.y, b.x2(), b.y + b.h * 0.24f, 0xB0000000, 0x00000000);
		dc.Draw()->RectVGradient(b.x, b.y + b.h * 0.40f, b.x2(), b.y2(), 0x00000000, 0xD8100804);
		dc.Flush();
		dc.Begin();
	}
}

void MainScreen::DrawBackgroundFor(UIContext &dc, const Path &gamePath, float alpha) {
	::DrawGameBackground(dc, gamePath, Lin::Vec3(0.f, 0.f, 0.f), alpha);
}

void MainScreen::OnGameSelected(UI::EventParams &e) {
	Path path(e.s);
	std::shared_ptr<GameInfo> ginfo = g_gameInfoCache->GetInfo(nullptr, path, GameInfoFlags::FILE_TYPE);
	if (ginfo->fileType == IdentifiedFileType::PSP_SAVEDATA_DIRECTORY) {
		return;
	}
	if (g_GameManager.GetState() == GameManagerState::INSTALLING)
		return;

	// Restore focus if it was highlighted (e.g. by gamepad.)
	restoreFocusGamePath_ = highlightedGamePath_;
	g_BackgroundAudio.SetGame(path);
	lockBackgroundAudio_ = true;
	screenManager()->push(new GameScreen(path, false));
}

void MainScreen::InstantHighlight(const Path &path) {
	// Clear the previous highlight immediately, so we don't have multiple at once.
	highlightedBackgrounds_.clear();
	highlightedBackgrounds_.push_back({path, 0.0f, -1.0});
}

void MainScreen::OnGameHighlight(UI::EventParams &e) {
	using namespace UI;

	Path path(e.s);

	const FocusFlags focusFlags = (FocusFlags)e.a;

	if (path == highlightedGamePath_ && (focusFlags & FocusFlags::GOT_FOCUS)) {
		// Already highlighted, nothing to do.
		return;
	}

	if (focusFlags & FocusFlags::LOST_FOCUS) {
		// Lost focus, so we want to fade out the background.

		// Trigger fadeouts on any active highlights.
		for (auto &iter : highlightedBackgrounds_) {
			if (iter.endTime < 0.0) {
				iter.endTime = time_now_d();
			}
		}
		highlightedGamePath_.clear();
		// Focus moved to another game or view, or the mouse or a touch took it (which focuses what was
		// clicked before it turns keyboard focus off, so that's CAUSE_OTHER): fade the music out with
		// the background. Not on a screen change, so it keeps playing on the game's details screen.
		if (focusFlags & (FocusFlags::CAUSE_FOCUS_MOVE | FocusFlags::CAUSE_KB_FOCUS_DISABLED | FocusFlags::CAUSE_OTHER)) {
			g_BackgroundAudio.SetGame(Path());
		}
		return;
	}

	highlightedGamePath_ = path;

	_dbg_assert_(!path.empty());

	if (path.empty()) {
		// Nothing highlighed? Exit.
		return;
	}

	// Add a new entry to the highlight list.
	highlightedBackgrounds_.push_back({path, time_now_d(), -1.0});
	if ((!highlightedGamePath_.empty() || (focusFlags & FocusFlags::LOST_FOCUS)) && !lockBackgroundAudio_) {
		g_BackgroundAudio.SetGame(highlightedGamePath_);
	}

	lockBackgroundAudio_ = false;
}

void MainScreen::OnGameSelectedInstant(UI::EventParams &e) {
	ScreenManager *screen = screenManager();
	LaunchFile(screen, nullptr, Path(e.s));
}

void MainScreen::OnGameSettings(UI::EventParams &e) {
	// Not passing a game ID, changing the global settings.
	screenManager()->push(new GameSettingsScreen(Path()));
}

void MainScreen::OnCredits(UI::EventParams &e) {
	screenManager()->push(new CreditsScreen());
}

void LaunchBuyGold(ScreenManager *screenManager) {
	screenManager->push(new IAPScreen(System_GetPropertyBool(SYSPROP_USE_IAP)));
}

void MainScreen::OnPPSSPPOrg(UI::EventParams &e) {
	System_LaunchUrl(LaunchUrlType::BROWSER_URL, "https://www.ppsspp.org");
}

void MainScreen::OnForums(UI::EventParams &e) {
	System_LaunchUrl(LaunchUrlType::BROWSER_URL, "https://forums.ppsspp.org");
}

void MainScreen::dialogFinished(const Screen *dialog, DialogResult result) {
	std::string tag = dialog->tag();
	if (tag == "Store") {
		backFromStore_ = true;
		RecreateViews();
	} else if (tag == "Game") {
		if (static_cast<const GameScreen *>(dialog)->GameRemoved()) {
			// Deleted or removed from recents. The recents tab recreates itself on RECENT_FILES_CHANGED.
			restoreFocusGamePath_.clear();
			g_BackgroundAudio.SetGame(Path());
			for (auto browser : gameBrowsers_) {
				browser->RequestRefresh();
			}
		} else if (!restoreFocusGamePath_.empty() && UI::IsFocusMovementEnabled()) {
			// Prevent the background from fading, since we just were displaying it.
			InstantHighlight(restoreFocusGamePath_);

			// Refocus the game button itself.
			int tab = tabHolder_->GetCurrentTab();
			if (tab >= 0 && tab < (int)gameBrowsers_.size()) {
				gameBrowsers_[tab]->FocusGame(restoreFocusGamePath_);
			}

			// Don't get confused next time.
			restoreFocusGamePath_.clear();
		} else {
			// Not refocusing, so we need to stop the audio.
			g_BackgroundAudio.SetGame(Path());
		}
	} else if (tag == "InstallZip") {
		INFO_LOG(Log::System, "InstallZip finished, refreshing");
		RefreshGamesTab();
	} else if (tag == "IAP") {
		// Gold status may have changed.
		RecreateViews();
	} else if (tag == "Upload") {
		// Files may have been uploaded.
		RecreateViews();
	} else if (tag == "SavedataPopup") {
		// We must have come from the file browser tab.
		RefreshGamesTab();
	}
}

std::string_view UmdReplaceScreen::GetTitle() const {
	auto pa = GetI18NCategory(I18NCat::PAUSE);
	return insert_ ? pa->T("Insert UMD") : pa->T("Switch UMD");
}

void UmdReplaceScreen::CreateContentViews(UI::ViewGroup *parent) {
	using namespace UI;
	auto mm = GetI18NCategory(I18NCat::MAINMENU);

	const bool portrait = GetDeviceOrientation() == DeviceOrientation::Portrait;

	TabHolder *tabs = new TabHolder(ORIENT_HORIZONTAL, 64, TabHolderFlags::Default, nullptr, nullptr, new LinearLayoutParams(FILL_PARENT, FILL_PARENT, 1.0f));
	tabs->SetTag("UmdReplace");
	tabs->SetClip(true);
	parent->Add(tabs);

	if (g_Config.iMaxRecent > 0) {
		ScrollView *scrollRecentGames = new ScrollView(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT));
		scrollRecentGames->SetTag("UmdReplaceRecentGames");
		GameBrowser *tabRecentGames = new GameBrowser(GetRequesterToken(),
			Path("!RECENT"), BrowseFlags::UMDS_ONLY, portrait, &g_Config.iGameBrowserView1, screenManager(), "", "",
			new LinearLayoutParams(FILL_PARENT, FILL_PARENT));
		scrollRecentGames->Add(tabRecentGames);
		tabs->AddTab(mm->T("Recent"), ImageID::invalid(), scrollRecentGames);
		tabRecentGames->OnChoice.Handle(this, &UmdReplaceScreen::OnGameSelected);
		tabRecentGames->OnHoldChoice.Handle(this, &UmdReplaceScreen::OnGameSelected);
	}
	ScrollView *scrollAllGames = new ScrollView(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT));
	scrollAllGames->SetTag("UmdReplaceAllGames");

	GameBrowser *tabAllGames = new GameBrowser(GetRequesterToken(), Path(g_Config.currentDirectory), BrowseFlags::STANDARD | BrowseFlags::UMDS_ONLY, portrait, &g_Config.iGameBrowserView2, screenManager(),
		"", "", new LinearLayoutParams(FILL_PARENT, FILL_PARENT));

	scrollAllGames->Add(tabAllGames);

	tabs->AddTab(mm->T("Games"), ImageID::invalid(), scrollAllGames);

	tabAllGames->OnChoice.Handle(this, &UmdReplaceScreen::OnGameSelected);

	tabAllGames->OnHoldChoice.Handle(this, &UmdReplaceScreen::OnGameSelected);

	if (g_recentFiles.HasAny()) {
		tabs->SetCurrentTab(0, true);
	} else if (g_Config.iMaxRecent > 0) {
		tabs->SetCurrentTab(1, true);
	}
}

void UmdReplaceScreen::CreateSettingsViews(UI::ViewGroup *parent, bool inPopup) {
	using namespace UI;
	auto mm = GetI18NCategory(I18NCat::MAINMENU);

	if (System_GetPropertyBool(SYSPROP_HAS_FILE_BROWSER)) {
		ChoiceGroupList *settings = parent->Add(new ChoiceGroupList());
		ChoiceGroup *choices = settings->Add(new ChoiceGroup());
		choices->Add(new Choice(mm->T("Load", "Load..."), ImageID("I_FOLDER_OPEN")))->OnClick.Add([this](UI::EventParams &e) {
			auto mm = GetI18NCategory(I18NCat::MAINMENU);
			System_BrowseForFile(GetRequesterToken(), mm->T("Load"), BrowseFileType::BOOTABLE, [this](std::string_view value, int) {
				UseDisc(Path(value));
				TriggerFinish(DR_OK);
			});
		});
	}
}

void UmdReplaceScreen::update() {
	UIBaseDialogScreen::update();
	UpdateUIState(UISTATE_PAUSEMENU);
}

void UmdReplaceScreen::OnGameSelected(UI::EventParams &e) {
	UseDisc(Path(e.s));
	TriggerFinish(DR_OK);
}

void UmdReplaceScreen::UseDisc(const Path &path) {
	if (!insert_) {
		__UmdReplace(path);
		return;
	}
	std::string error;
	if (!__UmdInsert(path, &error)) {
		g_OSD.Show(OSDType::MESSAGE_ERROR, error);
	}
}

void GridSettingsPopupScreen::CreatePopupContents(UI::ViewGroup *parent) {
	using namespace UI;

	auto di = GetI18NCategory(I18NCat::DIALOG);
	auto sy = GetI18NCategory(I18NCat::SYSTEM);
	auto mm = GetI18NCategory(I18NCat::MAINMENU);

	ScrollView *scroll = parent->Add(new ScrollView(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, 1.0f)));

	PopupChoiceGroupList *groupList = scroll->Add(new PopupChoiceGroupList());

	ChoiceGroup *group = groupList->Add(new ChoiceGroup());

	// Same order as GameBrowserViewMode.
	static const char *defaultTabs[] = { "Recent", "Games", "Homebrew & Demos" };
	group->Add(new PopupMultiChoice(&g_Config.iDefaultTab, sy->T("Default tab"), defaultTabs, 0, ARRAY_SIZE(defaultTabs), I18NCat::MAINMENU, screenManager()));

	ChoiceGroup *iconSizeGroup = groupList->Add(new ChoiceGroup(sy->T("Icon size")));
	iconSizeGroup->Add(new Choice(sy->T("Increase size")))->OnClick.Add([this](UI::EventParams &e) {
		StepGameBrowserIconScale(viewMode_, true);
		screenManager()->RecreateAllViews();
	});
	iconSizeGroup->Add(new Choice(sy->T("Decrease size")))->OnClick.Add([this](UI::EventParams &e) {
		StepGameBrowserIconScale(viewMode_, false);
		screenManager()->RecreateAllViews();
	});

	ChoiceGroup *extraInfoGroup = groupList->Add(new ChoiceGroup(sy->T("Display Extra Info")));
	extraInfoGroup->Add(new CheckBox(&g_Config.bShowIDOnGameIcon, sy->T("Show ID")));
	extraInfoGroup->Add(new CheckBox(&g_Config.bShowRegionOnGameIcon, sy->T("Show region flag")));

	if (g_Config.iMaxRecent > 0) {
		ChoiceGroup *recentGroup = groupList->Add(new ChoiceGroup(sy->T("Clear Recent")));
		recentGroup->Add(new Choice(sy->T("Clear Recent Games List")))->OnClick.Add([this](UI::EventParams &e) {
			auto di = GetI18NCategory(I18NCat::DIALOG);
			auto sy = GetI18NCategory(I18NCat::SYSTEM);
			// dialogFinished closes this popup once the prompt is gone.
			screenManager()->push(new MessagePopupScreen(sy->T("Clear Recent"), sy->T("ClearRecentConfirm", "Clear the \"Recent\" list? Your games won't be deleted."), di->T("Clear"), di->T("Cancel"), [this](bool yes) {
				if (yes) {
					g_recentFiles.Clear();
					recentCleared_ = true;
				}
			}));
		});
	}
}

void GridSettingsPopupScreen::dialogFinished(const Screen *dialog, DialogResult result) {
	if (!recentCleared_) {
		return;
	}
	recentCleared_ = false;
	UI::EventParams e{};
	OnRecentChanged.Trigger(e);
	TriggerFinish(DR_OK);
}
