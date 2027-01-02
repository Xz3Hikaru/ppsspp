#pragma once

// ZetaPSP History Record: catatan sesi di PSP/ZetaHistory Emulator. Hanya berjalan kalau dinyalakan.
// Ditampung di memori dan ditulis saat keluar game, supaya tidak menambah macet.
#include <ctime>
#include <string>

#include "Common/File/FileUtil.h"
#include "Common/TimeUtil.h"
#include "Core/Config.h"
#include "Core/HW/Display.h"
#include "Core/Util/PathUtil.h"

static inline std::string ZetaStamp(const char *format) {
	char out[40];
	const time_t now = time(nullptr);
	strftime(out, sizeof(out), format, localtime(&now));
	return out;
}

static inline Path ZetaHistoryDir() {
	const Path dir = GetSysDirectory(DIRECTORY_PSP) / "ZetaHistory Emulator";
	if (!File::Exists(dir))
		File::CreateFullPath(dir);
	return dir;
}

struct ZetaHistory {
	std::string text, name, settings;
	double lastFrame = 0.0, lastSample = 0.0, start = 0.0;

	std::string Settings() const {
		return "resolusi=" + std::to_string(g_Config.iInternalResolution) + "x frameskip=" + std::to_string(g_Config.iFrameSkip) +
			" auto=" + std::to_string(g_Config.bAutoFrameSkip) + " putarbalik=" + std::to_string(g_Config.iRewindSnapshotInterval) +
			" cheat=" + std::to_string(g_Config.bEnableCheats) + " backend=" + std::to_string(g_Config.iGPUBackend);
	}
	void Line(const std::string &what) {
		if (text.size() < 2000000)  // batas sekitar 2 MB per sesi
			text += std::to_string((int)(time_now_d() - start)) + "s  " + what + "\n";
	}
	// Dipanggil tiap frame.
	void Frame(const std::string &id, const std::string &title) {
		if (!g_Config.bZetaHistory) {
			Finish();
			return;
		}
		const double now = time_now_d();
		if (name.empty()) {
			name = ZetaStamp("%Y%m%d-%H%M%S") + "_" + (id.empty() ? "game" : id) + ".txt";
			start = lastFrame = lastSample = now;
			settings = Settings();
			text = "ZetaPSP History Record\n" + ZetaStamp("%Y-%m-%d %H:%M") + "  " + id + "  " + title + "\n" + settings + "\n";
			text += "kecepatan = laju emulasi (100% normal), game = frame yang dibuat game, tampil = frame yang digambar\n";
		}
		const double gap = now - lastFrame;
		lastFrame = now;
		if (gap > 2.0)
			Line("(keluar ke menu " + std::to_string((int)gap) + " detik)");
		else if (gap > 0.15)
			Line("MACET " + std::to_string((int)(gap * 1000)) + " ms");
		if (now - lastSample >= 1.0) {
			lastSample = now;
			const std::string current = Settings();
			if (current != settings) {
				settings = current;
				Line("setelan berubah: " + current);
			}
			float vps, fps, actual;
			__DisplayGetFPS(&vps, &fps, &actual);
			char line[120];
			snprintf(line, sizeof(line), "kecepatan %.0f%%  game %.0f  tampil %.0f  suhu %.1f", vps / 59.94f * 100.0f, fps, actual, g_Config.iZetaBatteryTemp / 10.0f);
			Line(line);
		}
	}
	void Finish() {
		if (name.empty())
			return;
		File::WriteStringToFile(true, text, ZetaHistoryDir() / name);
		name.clear();
		text.clear();
	}
};
inline ZetaHistory g_zetaHistory;

// Emulator lain tidak bisa dilihat isinya: hanya game yang dibuka dan jamnya yang dicatat.
static inline void ZetaHistoryLaunch(const std::string &console, const std::string &file) {
	if (!g_Config.bZetaHistory)
		return;
	const Path log = ZetaHistoryDir() / "emulator.txt";
	std::string text;
	File::ReadBinaryFileToString(log, &text);
	text += ZetaStamp("%Y-%m-%d %H:%M") + "  " + console + "  " + Path(file).GetFilename() + "\n";
	File::WriteStringToFile(true, text, log);
}
