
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

#include "ppsspp_config.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Common/Common.h"
#include "Common/Data/Text/I18n.h"
#include "Common/File/Path.h"
#include "Common/Log.h"
#include "Common/StringUtils.h"
#include "Common/System/Request.h"
#include "Common/System/System.h"
#include "Common/UI/PopupScreens.h"
#include "Common/UI/ScreenManager.h"
#include "Common/UI/ScrollView.h"
#include "Common/UI/View.h"
#include "Common/UI/ViewGroup.h"
#include "Core/Config.h"
#include "Core/ConfigValues.h"
#include "Core/Instance.h"
#include "Core/KeyMap.h"
#include "Core/Reporting.h"
#include "GPU/Common/PostShader.h"
#include "UI/SettingsPage.h"
#include "Common/File/FileUtil.h"
#include "UI/Background.h"
#include "UI/ZetaTools.h"
#include "UI/ZetaEmu.h"
#include "UI/AdhocServerScreen.h"
#include "UI/GameInfoCache.h"
#include "UI/GamepadEmu.h"
#include "UI/GameSettingsScreen.h"
#include "UI/MiscViews.h"
#include "UI/Settings/MainSettingsPages.h"
#include "UI/Theme.h"

#if PPSSPP_PLATFORM(MAC) || PPSSPP_PLATFORM(IOS)
#include "Core/Util/DarwinFileSystemServices.h"
#endif

#if PPSSPP_PLATFORM(MAC) || PPSSPP_PLATFORM(IOS)
void SetMemStickDirDarwin(int requesterToken) {
	auto initialPath = g_Config.memStickDirectory;
	INFO_LOG(Log::System, "Current path: %s", initialPath.c_str());
	System_BrowseForFolder(requesterToken, "", initialPath, [](std::string_view value, int) {
		INFO_LOG(Log::System, "Selected path: %.*s", STR_VIEW(value));
		DarwinFileSystemServices::setUserPreferredMemoryStickDirectory(Path(value));
	});
}
#endif

GameSettingsScreen::GameSettingsScreen(const Path &gamePath, std::string gameID, bool editThenRestore)
	: SettingsPagesDialogScreen(gamePath, &g_Config.iSettingsCurrentTab, TabDialogFlags::HorizontalOnlyIcons | TabDialogFlags::VerticalShowIcons), gameID_(gameID), editGameSpecificThenRestore_(editThenRestore) {
	if (editGameSpecificThenRestore_) {
		std::shared_ptr<GameInfo> info = g_gameInfoCache->GetInfo(nullptr, gamePath_, GameInfoFlags::PARAM_SFO);
		g_Config.LoadGameConfig(gameID_);
	}

	ReadSystemPageState(&systemState_);
}

GameSettingsScreen::~GameSettingsScreen() {
	Reporting::Enable(systemState_.enableReports, "report.ppsspp.org");
	Reporting::UpdateConfig();
	if (!g_Config.Save("GameSettingsScreen::onFinish")) {
		std::string message = "Failed to save settings!\n";
#ifdef MOBILE_DEVICE
		message += "Check permissions, or try to restart the device.";
#else
		message += "Make sure this folder isn't read-only:\n";
		message += g_Config.memStickDirectory.ToVisualString();
#endif
		System_Toast(message);
	}

	if (editGameSpecificThenRestore_) {
		// We already saved above. Just unload the game config.
		// Note that we are leaving the screen here in practice, we don't need to reset the bool.
		g_Config.UnloadGameConfig();
	}

	System_Notify(SystemNotification::UI);

	// Wipe some caches after potentially changing settings.
	// Let's not send resize messages here, handled elsewhere.
	System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
}

void GameSettingsScreen::OpenDeveloperTools() {
	OpenPage("GameSettingsTools", "Developer Tools");
}

void GameSettingsScreen::OpenNetworking() {
	OpenTab("GameSettingsNetworking");
}

void GameSettingsScreen::OpenVRSettings() {
	OpenTab("GameSettingsVR");
}

void GameSettingsScreen::PreCreateViews() {
	if (RecreatingForPageChange()) {
		return;
	}
	ReloadAllPostShaderInfo(screenManager()->getDrawContext());
	ReloadAllThemeInfo();
#if defined(_WIN32) && !PPSSPP_PLATFORM(UWP)
	CheckMemstickInstallState(&systemState_);
#endif
}

// One per tab.
struct PageDef {
	const char *tag;
	const char *title;  // In MAINSETTINGS.
	const char *icon;
	const char *helpTag;  // If null, there's no help button.
	I18NCat cat;
	// Null for the tabs that also take systemState_, given instead.
	void (*build)(SettingsPage *page);
	void (*buildWithState)(SettingsPage *page, SystemPageState *state);
	bool gap;
};

// ZetaPSP: fitur dari XYZ ditambahkan di bawah tab Settings yang sudah ada.
// part: 0 Grafis, 1 Kontrol, 2 Jaringan, 3 Alat.
static void BuildZetaSettings(SettingsPage *page, int part) {
	using namespace UI;
	SettingsPageHost *host = page->Host();
	auto block = [page, host](const char *name, std::function<View *(ViewGroup *, SettingsPageHost *)> make) {
		page->Custom(name, [make, host](ViewGroup *parent) { return make(parent, host); });
	};
	auto check = [&block](bool *value, const char *id, const char *en, std::function<void()> changed = nullptr) {
		block(en, [value, id, en, changed](ViewGroup *parent, SettingsPageHost *h) -> View * {
			CheckBox *box = parent->Add(new CheckBox(value, ZL(id, en)));
			box->OnClick.Add([h, changed](EventParams &) {
				if (changed) changed();
				h->RecreatePageViews();
			});
			return box;
		});
	};
	auto button = [&block](const char *id, const char *en, std::function<void(SettingsPageHost *)> click) {
		block(en, [id, en, click](ViewGroup *parent, SettingsPageHost *h) -> View * {
			Choice *c = parent->Add(new Choice(ZL(id, en)));
			c->OnClick.Add([h, click](EventParams &) { click(h); });
			return c;
		});
	};
	auto slider = [&block](int *value, int lo, int hi, int def, const char *id, const char *en) {
		block(en, [=](ViewGroup *parent, SettingsPageHost *h) -> View * {
			return parent->Add(new PopupSliderChoice(value, lo, hi, def, ZL(id, en), 5, h->PageScreenManager()));
		});
	};

	if (part == 0) {
	page->Header("XYZ");
	check(&g_Config.bZetaRGB, "RGB menu XYZ", "XYZ menu RGB");

	page->Header("Screen");
	check(&g_Config.bZetaMonitor, "Monitor performa", "Performance monitor");
	if (g_Config.bZetaMonitor)
		check(&g_Config.bZetaMonitorFull, "Monitor lengkap", "Full monitor");
	}

	if (part == 1) {
	page->Header("Gamepad UI");
	check(&g_Config.bZetaPadUI, "Tampilkan Gamepad UI", "Show Gamepad UI");
	if (g_Config.bZetaPadUI) {
		static const char *styles[4] = { "Box", "PS3", "PS4", "Xbox" };
		static const char *colors[8] = { "Default", "Blue", "Green", "Purple", "White", "Black", "Pink", "Custom" };
		block("Gamepad style", [](ViewGroup *parent, SettingsPageHost *h) -> View * {
			return parent->Add(new PopupMultiChoice(&g_Config.iZetaPadStyle, ZL("Gaya", "Style"), styles, 0, 4, I18NCat::NONE, h->PageScreenManager()));
		});
		block("Body color", [](ViewGroup *parent, SettingsPageHost *h) -> View * {
			PopupMultiChoice *c = parent->Add(new PopupMultiChoice(&g_Config.iZetaPadColor, ZL("Warna badan", "Body color"), colors, 0, 8, I18NCat::NONE, h->PageScreenManager()));
			c->OnChoice.Add([h](EventParams &) { h->RecreatePageViews(); });
			return c;
		});
		if (g_Config.iZetaPadColor == 7) {
			slider(&g_Config.iZetaPadColorR, 0, 255, 80, "Merah", "Red");
			slider(&g_Config.iZetaPadColorG, 0, 255, 160, "Hijau", "Green");
			slider(&g_Config.iZetaPadColorB, 0, 255, 255, "Biru", "Blue");
		}
		check(&g_Config.bZetaPadTrig, "L2 / R2", "L2 / R2");
		check(&g_Config.bZetaPadLock, "Kunci posisi", "Lock position");
		check(&g_Config.bZetaPadInfo, "Info stik", "Pad info");
		slider(&g_Config.iZetaPadSize, 50, 200, 100, "Ukuran", "Size");
		button("Gambar untuk badan controller", "Image for the controller body", [](SettingsPageHost *h) {
			const Path savePath = GetSysDirectory(DIRECTORY_SYSTEM) / "zeta_padbg.img";
			System_BrowseForImage(h->PageRequesterToken(), ZL("Gambar badan", "Body image"), savePath, [h, savePath](std::string_view value, int converted) {
				if (converted != 1 && (value.empty() || !File::Copy(Path(value), savePath)))
					return;
				ZetaPadBgReload();
				g_Config.bZetaPadBg = true;
				h->RecreatePageViews();
			});
		});
		if (g_Config.bZetaPadBg) {
			check(&g_Config.bZetaPadBg, "Pakai gambar", "Use the image");
			slider(&g_Config.iZetaPadBgAlpha, 10, 100, 80, "Ketebalan gambar", "Image opacity");
			slider(&g_Config.iZetaPadBgZoom, 100, 300, 100, "Perbesar gambar", "Image zoom");
			slider(&g_Config.iZetaPadBgX, 0, 100, 50, "Geser kiri-kanan", "Move left-right");
			slider(&g_Config.iZetaPadBgY, 0, 100, 50, "Geser atas-bawah", "Move up-down");
		}
		button("Rekam tombol L2", "Learn button L2", [](SettingsPageHost *) {
			g_zetaPad.learn = 1;
			g_OSD.Show(OSDType::MESSAGE_INFO, ZL("Tekan L2 di stik sekarang.", "Press L2 on the pad now."), 4.0f);
		});
		button("Rekam tombol R2", "Learn button R2", [](SettingsPageHost *) {
			g_zetaPad.learn = 2;
			g_OSD.Show(OSDType::MESSAGE_INFO, ZL("Tekan R2 di stik sekarang.", "Press R2 on the pad now."), 4.0f);
		});
	}

	block("Automatic Translate", [](ViewGroup *parent, SettingsPageHost *h) -> View * {
		static const char *names[4] = { "Off", "Indonesia", "English", "Melayu" };
		PopupMultiChoice *c = parent->Add(new PopupMultiChoice(&g_Config.iZetaTranslate, "Automatic Translate (Offline Translator)", names, 0, 4, I18NCat::NONE, h->PageScreenManager()));
		c->OnChoice.Add([](EventParams &) {
			if (g_Config.iZetaTranslate)
				g_Config.iZetaTranslateLang = g_Config.iZetaTranslate;
		});
		return c;
	});
	check(&g_Config.bZetaPictureTranslate, "Translate Picture", "Translate Picture");
	check(&g_Config.bZetaReader, "Pembaca Teks game (untuk terjemahan)", "Game text reader (for translation)");
	check(&g_Config.bZetaInputShow, "Input Show", "Input Show");

	page->Header("Gameplay");
	check(&g_Config.bZetaTime, "Kendali Waktu (L2 lambat, R2 cepat)", "Time Control (L2 slow, R2 fast)");
	check(&g_Config.bZetaRewind, "Putar Balik (L3)", "Rewind (L3)", []() {
		g_Config.iRewindSnapshotInterval = g_Config.bZetaRewind ? 30 : 0;
	});
	}

	if (part == 2) {
	page->Header("ZetaPSP");
	button("Multiplayer tanpa ZeroTier", "Multiplayer without ZeroTier", [](SettingsPageHost *h) { h->PageScreenManager()->push(new ZetaMultiScreen()); });
	}

	if (part == 3) {
	page->Header("ZetaPSP");
	button("Video Player", "Video Player", [](SettingsPageHost *h) { h->PageScreenManager()->push(new ZetaVideoScreen()); });
#if PPSSPP_PLATFORM(ANDROID)
	button("ZetaHD", "ZetaHD", [](SettingsPageHost *) {
		const std::string url = "zetahd://open?lang=" + g_Config.sLanguageIni;
		System_LaunchUrl(LaunchUrlType::BROWSER_URL, url.c_str());
	});
#endif
	button("Emulator PS1 / PS2", "Emulator PS1 / PS2", [](SettingsPageHost *h) { h->PageScreenManager()->push(new ZetaEmuScreen()); });
	button("Auto-Patcher ISO", "Auto-Patcher ISO", [](SettingsPageHost *h) { h->PageScreenManager()->push(new ZetaPatchScreen()); });
	button("Zeta Plugin", "Zeta Plugin", [](SettingsPageHost *h) { h->PageScreenManager()->push(new ZetaPluginScreen()); });
	button("Project 60 FPS", "Project 60 FPS", [](SettingsPageHost *h) { h->PageScreenManager()->push(new Zeta60Screen()); });
	}
}

static const PageDef pageDefs[] = {
	{ "GameSettingsGeneral", "General", "I_SLIDERS", nullptr, I18NCat::SYSTEM, nullptr, &BuildGeneralSettings },
	{ "GameSettingsSystem", "System", "I_PSP", "system", I18NCat::SYSTEM, nullptr, &BuildSystemSettings, true },
	{ "GameSettingsGraphics", "Graphics", "I_DISPLAY", "graphics", I18NCat::GRAPHICS, &BuildGraphicsSettings },
	{ "GameSettingsAudio", "Audio", "I_SPEAKER_MAX", "audio", I18NCat::AUDIO, &BuildAudioSettings },
	{ "GameSettingsControls", "Controls", "I_CONTROLLER", "controls", I18NCat::CONTROLS, &BuildControlsSettings, nullptr, true},
	{ "GameSettingsNetworking", "Networking", "I_WIFI", "network", I18NCat::NETWORKING, &BuildNetworkingSettings },
	{ "GameSettingsTools", "Tools", "I_TOOLS", "tools", I18NCat::MAINSETTINGS, &BuildToolsSettings, nullptr, true },
	{ "GameSettingsVR", "VR", "I_VR", nullptr, I18NCat::VR, &BuildVRSettings},
};

void GameSettingsScreen::CreateTabs() {
	using namespace UI;

	const SystemDeviceType deviceType = (SystemDeviceType)System_GetPropertyInt(SYSPROP_DEVICE_TYPE);
	const bool showVR = deviceType == DEVICE_TYPE_VR;

	for (const PageDef &def : pageDefs) {
		if (def.build == &BuildVRSettings && !showVR) {
			continue;
		}
		std::function<void(SettingsPage *)> build = def.build;
		if (!build) {
			build = [this, buildWithState = def.buildWithState](SettingsPage *page) {
				buildWithState(page, &systemState_);
			};
		}
		// ZetaPSP: tambahkan fitur kita di bawah isi tab yang sesuai.
		const std::string tag = def.tag;
		const int part = tag == "GameSettingsGraphics" ? 0 : tag == "GameSettingsControls" ? 1 : tag == "GameSettingsNetworking" ? 2 : tag == "GameSettingsTools" ? 3 : -1;
		if (part >= 0) {
			build = [original = build, part](SettingsPage *page) {
				original(page);
				BuildZetaSettings(page, part);
			};
		}
		AddSettingsTab(def.tag, T(I18NCat::MAINSETTINGS, def.title), def.icon ? ImageID(def.icon) : ImageID::invalid(), def.cat, build, def.helpTag);
		if (def.gap) {
			AddSettingsTabGap();
		}
	}
}

void GameSettingsScreen::dialogFinished(const Screen *dialog, DialogResult result) {
	if (equals(dialog->tag(), "NewLanguage") && result == DR_OK) {
		screenManager()->RecreateAllViews();
		return;
	}

	bool recreate = false;

	if (equals(dialog->tag(), "AdhocServer")) {
		const AdhocServerScreen *scr = dynamic_cast<const AdhocServerScreen *>(dialog);
		if (scr && scr->RecreateParent()) {
			recreate = true;
		}
	}

	if (result == DialogResult::DR_OK) {
		if (equals(dialog->tag(), "RestoreSettingsScreen")) {
			ReadSystemPageState(&systemState_);
		}
		recreate = true;
	}

	// The analog alternative speed is only shown when it's mapped.
	if (equals(dialog->tag(), "ControlMapping")) {
		recreate = true;
	}

	// Installing or removing a firmware changes which settings are available.
	if (equals(dialog->tag(), "Firmware")) {
		recreate = true;
	}

	if (recreate) {
		RecreateViews();
	}
}

void TriggerRestart(const char *why, bool editThenRestore, const Path &gamePath) {
	// Extra save here to make sure the choice really gets saved even if there are shutdown bugs in
	// the GPU backend code.
	g_Config.Save(why);
	std::string param = "--start-screen=gamesettings";
	if (editThenRestore) {
		// We won't pass the gameID, so don't resume back into settings.
		param.clear();
	} else if (!gamePath.empty()) {
		param += " \"" + ReplaceAll(ReplaceAll(gamePath.ToString(), "\\", "\\\\"), "\"", "\\\"") + "\"";
	}
	// Make sure the new instance is considered the first.
	ShutdownInstanceCounter();
	System_RestartApp(param);
}

// From PauseScreen
std::string GetConfirmExitMessage();

void GameSettingsScreen::RestartOrDo(std::function<void()> callback) {
	auto di = GetI18NCategory(I18NCat::DIALOG);

	std::string confirmExitMessage = GetConfirmExitMessage();
	if (!confirmExitMessage.empty()) {
		confirmExitMessage = "\n\n" + confirmExitMessage;
	}
	confirmExitMessage = std::string(di->T("Changing this setting requires PPSSPP to restart.")) + confirmExitMessage;

	screenManager()->push(new UI::MessagePopupScreen(di->T("Restart"), confirmExitMessage, di->T("Restart"), di->T("Cancel"), [=](bool yes) {
		if (yes) {
			TriggerRestart("GameSettingsScreen::RenderingBackendYes", editGameSpecificThenRestore_, gamePath_);
		} else {
			callback();
		}
	}));
}

void GestureMappingScreen::CreateTabs() {
	auto di = GetI18NCategory(I18NCat::DIALOG);
	AddTab("Gesture", di->T("Left side"), [this](UI::LinearLayout *parent) { CreateGestureTab(parent, 0, GetDeviceOrientation() == DeviceOrientation::Portrait); });
	AddTab("Gesture", di->T("Right side"), [this](UI::LinearLayout *parent) { CreateGestureTab(parent, 1, GetDeviceOrientation() == DeviceOrientation::Portrait); });
}

void GestureMappingScreen::CreateGestureTab(UI::LinearLayout *vert, int zoneIndex, bool portrait) {
	using namespace UI;
	auto di = GetI18NCategory(I18NCat::DIALOG);
	auto co = GetI18NCategory(I18NCat::CONTROLS);
	auto mc = GetI18NCategory(I18NCat::MAPPABLECONTROLS);

	static const char *gestureButton[ARRAY_SIZE(GestureKey::keyList) + 1];
	gestureButton[0] = "None";
	for (int i = 1; i < ARRAY_SIZE(gestureButton); ++i) {
		gestureButton[i] = KeyMap::GetPspButtonNameCharPointer(GestureKey::keyList[i - 1]);
	}

	GestureControlConfig &zone = g_Config.gestureControls[zoneIndex];

	TopBarFlags flags = TopBarFlags::NoBackButton;
	if (portrait) {
		flags |= TopBarFlags::Portrait;
	}
	vert->Add(new TopBar(*screenManager()->getUIContext(), flags, ApplySafeSubstitutions("%1: %2", co->T("Gesture"), di->T(zoneIndex == 0 ? "Left side" : "Right side")), new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(12, 0))));

	ChoiceGroupList *list = vert->Add(new ChoiceGroupList());

	list->Add(new CheckBox(&zone.bGestureControlEnabled, co->T("Enable gesture control")))->SetRoundCorners();

	ChoiceGroup *swipeGroup = list->Add(new ChoiceGroup(co->T("Swipe")));

	swipeGroup->Add(new PopupMultiChoice(&zone.iSwipeUp, mc->T("Swipe Up"), gestureButton, 0, ARRAY_SIZE(gestureButton), I18NCat::MAPPABLECONTROLS, screenManager()))->SetEnabledPtr(&zone.bGestureControlEnabled);
	swipeGroup->Add(new PopupMultiChoice(&zone.iSwipeDown, mc->T("Swipe Down"), gestureButton, 0, ARRAY_SIZE(gestureButton), I18NCat::MAPPABLECONTROLS, screenManager()))->SetEnabledPtr(&zone.bGestureControlEnabled);
	swipeGroup->Add(new PopupMultiChoice(&zone.iSwipeLeft, mc->T("Swipe Left"), gestureButton, 0, ARRAY_SIZE(gestureButton), I18NCat::MAPPABLECONTROLS, screenManager()))->SetEnabledPtr(&zone.bGestureControlEnabled);
	swipeGroup->Add(new PopupMultiChoice(&zone.iSwipeRight, mc->T("Swipe Right"), gestureButton, 0, ARRAY_SIZE(gestureButton), I18NCat::MAPPABLECONTROLS, screenManager()))->SetEnabledPtr(&zone.bGestureControlEnabled);
	swipeGroup->Add(new PopupSliderChoiceFloat(&zone.fSwipeSensitivity, 0.01f, 2.0f, 1.0f, co->T("Swipe sensitivity"), 0.01f, screenManager(), "x"))->SetEnabledPtr(&zone.bGestureControlEnabled);
	swipeGroup->Add(new PopupSliderChoiceFloat(&zone.fSwipeSmoothing, 0.0f, 0.95f, 0.3f, co->T("Swipe smoothing"), 0.05f, screenManager(), "x"))->SetEnabledPtr(&zone.bGestureControlEnabled);

	ChoiceGroup *doubleTapGroup = list->Add(new ChoiceGroup(co->T("Double tap")));
	doubleTapGroup->Add(new PopupMultiChoice(&zone.iDoubleTapGesture, mc->T("Double tap button"), gestureButton, 0, ARRAY_SIZE(gestureButton), I18NCat::MAPPABLECONTROLS, screenManager()));

	ChoiceGroup *analogGroup = list->Add(new ChoiceGroup(co->T("Analog Stick")));
	static const char *analogGestureSticks[] = { "Off", "Left stick", "Right stick" };
	analogGroup->Add(new PopupMultiChoice(&zone.iAnalogGesture, co->T("Analog stick gesture"), analogGestureSticks, 0, ARRAY_SIZE(analogGestureSticks), I18NCat::CONTROLS, screenManager()));
	analogGroup->Add(new PopupSliderChoiceFloat(&zone.fAnalogGestureSensitivity, 0.01f, 5.0f, 1.0f, co->T("Sensitivity"), 0.01f, screenManager(), "x"))->SetEnabledFunc([&zone]() {
		return zone.iAnalogGesture != (int)AnalogGestureStick::OFF;
	});
}

RestoreSettingsScreen::RestoreSettingsScreen(std::string_view title)
	: PopupScreen(title, T(I18NCat::DIALOG, "OK"), T(I18NCat::DIALOG, "Cancel")) {}

void RestoreSettingsScreen::CreatePopupContents(UI::ViewGroup *parent) {
	using namespace UI;
	// Carefully re-use various translations.
	auto ga = GetI18NCategory(I18NCat::GAME);
	auto ms = GetI18NCategory(I18NCat::MAINSETTINGS);
	auto mm = GetI18NCategory(I18NCat::MAINMENU);
	auto dev = GetI18NCategory(I18NCat::DEVELOPER);

	std::string_view text = dev->T(
		"RestoreDefaultSettings",
		"Restore these settings back to their defaults?\nYou can't undo this.\nPlease restart PPSSPP after restoring settings.");

	// Scrolls when the window is too short, so the buttons below stay on screen.
	ScrollView *scroll = parent->Add(new ScrollView(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, 1.0f)));
	PopupChoiceGroupList *content = scroll->Add(new PopupChoiceGroupList());

	content->Add(new TextView(text, FLAG_WRAP_TEXT, true));

	ChoiceGroup *boxes = content->Add(new ChoiceGroup());
	boxes->Add(new BitCheckBox(&restoreFlags_, (int)RestoreSettingsBits::SETTINGS, ga->T("Game Settings")));
	boxes->Add(new BitCheckBox(&restoreFlags_, (int)RestoreSettingsBits::CONTROLS, ms->T("Controls")));
	boxes->Add(new BitCheckBox(&restoreFlags_, (int)RestoreSettingsBits::RECENT, mm->T("Recent")));
}

void RestoreSettingsScreen::OnCompleted(DialogResult result) {
	if (result == DialogResult::DR_OK) {
		g_Config.RestoreDefaults((RestoreSettingsBits)restoreFlags_);
	}
}
