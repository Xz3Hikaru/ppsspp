#pragma once

// ZetaPSP: layar Multiplayer dan Video.
#include <string>
#include <vector>

#include "Common/File/DirListing.h"
#include "Common/File/FileUtil.h"
#include "Common/Net/Resolve.h"
#include "Common/Net/URL.h"
#include "Common/System/OSD.h"
#include "Common/System/Request.h"
#include "Common/System/System.h"
#include "Common/UI/PopupScreens.h"
#include "Common/UI/ScreenManager.h"
#include "Common/UI/ScrollView.h"
#include "Common/UI/View.h"
#include "Common/UI/ViewGroup.h"
#include "Core/Config.h"
#include "Core/Util/PathUtil.h"
#include "UI/AdhocServerScreen.h"
#include "UI/BaseScreens.h"
#include "UI/ZetaCommon.h"

class ZetaListScreen : public UIBaseDialogScreen {
protected:
	UI::LinearLayout *Page(const char *title) {
		using namespace UI;
		ScrollView *scroll = new ScrollView(ORIENT_VERTICAL);
		root_ = scroll;
		LinearLayout *page = scroll->Add(new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT, Margins(24))));
		page->SetSpacing(10.0f);
		page->Add(new TextView(title))->SetBig(true);
		return page;
	}
	void AddBack(UI::LinearLayout *page) {
		page->Add(new UI::Choice(ZL("Kembali", "Back")))->OnClick.Handle<UIScreen>(this, &UIScreen::OnBack);
	}
};

class ZetaMultiScreen : public ZetaListScreen {
public:
	const char *tag() const override { return "ZetaMulti"; }

	void CreateViews() override {
		using namespace UI;
		LinearLayout *page = Page("Zeta Multiplayer");
		std::vector<std::string> ips;
		net::GetLocalIP4List(ips);
		std::string ip;
		for (const auto &one : ips) {
			if (one.rfind("127.", 0) != 0)
				ip += (ip.empty() ? "" : ", ") + one;
		}
		std::string status = !g_Config.bEnableWlan ? ZL("Jaringan: MATI", "Network: OFF") :
			g_Config.bEnableAdhocServer ? ZL("Kamu pembuat room", "You are hosting") : std::string(ZL("Terhubung ke ", "Connecting to ")) + g_Config.sProAdhocServer;
		page->Add(new TextView(status + "\nIP: " + (ip.empty() ? "-" : ip)));
		page->Add(new TextView(ZL("Atur dulu, baru buka game. Semua pemain harus memakai game yang sama, lalu buka menu multiplayer di dalam game.",
			"Set this up before opening the game. Everyone needs the same game, then open the multiplayer menu inside it.")));

		page->Add(new Choice(ZL("1. Buat room (Wi-Fi atau hotspot yang sama)", "1. Host a room (same Wi-Fi or hotspot)")))->OnClick.Add([this](EventParams &) {
			Apply(true, "localhost");
		});
		page->Add(new PopupTextInputChoice(GetRequesterToken(), &g_Config.sZetaHostIP, ZL("IP pembuat room", "Host IP"), "192.168.43.1", 64, screenManager()));
		page->Add(new Choice(ZL("2. Gabung room teman", "2. Join a friend's room")))->OnClick.Add([this](EventParams &) {
			if (g_Config.sZetaHostIP.empty()) {
				g_OSD.Show(OSDType::MESSAGE_INFO, ZL("Isi IP pembuat room dulu.", "Enter the host IP first."));
				return;
			}
			Apply(false, g_Config.sZetaHostIP);
		});
		page->Add(new Choice(ZL("3. Online lewat server relay (tanpa ZeroTier)", "3. Online via relay server (no ZeroTier)")))->OnClick.Add([this](EventParams &) {
			g_Config.iAdhocServerRelayMode = 0;  // Auto
			Apply(false, "socom.cc");
		});
		page->Add(new Choice(ZL("Pilih server online lain", "Choose another online server")))->OnClick.Add([this](EventParams &) {
			g_Config.bEnableWlan = true;
			g_Config.bEnableAdhocServer = false;
			screenManager()->push(new AdhocServerScreen(&g_Config.sProAdhocServer, ZL("Server", "Server")));
		});
		page->Add(new Choice(ZL("Matikan multiplayer", "Turn multiplayer off")))->OnClick.Add([this](EventParams &) {
			g_Config.bEnableWlan = false;
			g_Config.bEnableAdhocServer = false;
			RecreateViews();
		});
		page->Add(new TextView(ZL("Server relay milik komunitas (socom.cc dan lainnya), bukan milik ZetaPSP.", "Relay servers are run by the community (socom.cc and others), not by ZetaPSP.")));
		AddBack(page);
	}

	void dialogFinished(const Screen *dialog, DialogResult result) override {
		RecreateViews();
	}

private:
	void Apply(bool host, const std::string &server) {
		if (System_GetPermissionStatus(SYSTEM_PERMISSION_LOCAL_NETWORK) != PERMISSION_STATUS_GRANTED)
			System_AskForPermission(SYSTEM_PERMISSION_LOCAL_NETWORK);
		g_Config.bEnableWlan = true;
		g_Config.bEnableAdhocServer = host;
		g_Config.sProAdhocServer = server;
		g_OSD.Show(OSDType::MESSAGE_SUCCESS, ZL("Siap. Sekarang buka game.", "Ready. Now open the game."));
		RecreateViews();
	}
};

static inline Path ZetaVideoDir() {
	const Path dir = GetSysDirectory(DIRECTORY_PSP) / "Video";
	if (!File::Exists(dir))
		File::CreateFullPath(dir);
	return dir;
}

class ZetaVideoScreen : public ZetaListScreen {
public:
	const char *tag() const override { return "ZetaVideo"; }

	void CreateViews() override {
		using namespace UI;
		LinearLayout *page = Page("Video");
		page->Add(new TextView(ZL("Taruh video (MP4, MKV, WEBM) di folder PSP/Video.", "Put videos (MP4, MKV, WEBM) in the PSP/Video folder.")));
		std::vector<File::FileInfo> files;
		File::GetFilesInDir(ZetaVideoDir(), &files, "mp4:mkv:webm:3gp:m4v:");
		int count = 0;
		for (const auto &f : files) {
			if (f.isDirectory)
				continue;
			count++;
			const std::string full = f.fullName.ToString();
			page->Add(new Choice(f.name))->OnClick.Add([full](EventParams &) {
				const std::string url = "zetavideo://" + UriEncode(full);
				System_LaunchUrl(LaunchUrlType::BROWSER_URL, url.c_str());
			});
		}
		if (count == 0)
			page->Add(new TextView(ZL("Belum ada video.", "No videos yet.")));
		AddBack(page);
	}
};
