#pragma once

// ZetaPSP: overlay saat bermain (monitor, gamepad, tombol jeda, timer).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "Common/File/FileUtil.h"
#include "Common/File/Path.h"
#include "Common/Input/InputState.h"
#include "Common/System/OSD.h"
#include "Common/TimeUtil.h"
#include "Common/UI/Context.h"
#include "Common/UI/View.h"
#include "Core/Core.h"
#include "Core/HLE/sceCtrl.h"
#include "Core/HW/Display.h"
#include "UI/ZetaCommon.h"

static inline void ZetaBox(UIContext &dc, float x, float y, float w, float h, uint32_t color) {
	dc.FillRect(UI::Drawable(color), Bounds(x, y, w, h));
}

static inline int ZetaProcKB(const char *file, const char *key) {
	std::string text;
	if (!File::ReadSysTextFileToString(Path(file), &text))
		return 0;
	const size_t at = text.find(key);
	return at == std::string::npos ? 0 : atoi(text.c_str() + at + strlen(key));
}

// Monitor performa: mode ringkas (1 baris) atau lengkap (dengan penjelasan).
static inline void DrawZetaMonitor(UIContext &dc, const Bounds &bounds) {
	static double last = 0.0, start = 0.0, sum = 0.0, worst = 0.0;
	static int frames = 0;
	static std::vector<std::string> lines;
	static std::string shortLine;
	static uint32_t level = 0;
	static bool wasFull = false;
	const double now = time_now_d();
	if (last > 0.0 && now - last < 0.5) {
		sum += now - last;
		worst = std::max(worst, now - last);
		frames++;
	}
	last = now;
	if ((now - start >= 1.0 || wasFull != g_Config.bZetaMonitorFull) && frames > 0) {
		wasFull = g_Config.bZetaMonitorFull;
		float vps, fps, actual;
		__DisplayGetFPS(&vps, &fps, &actual);
		const int speed = (int)(vps / 59.94f * 100.0f + 0.5f);
		const double avg = sum * 1000.0 / frames;
		const float temp = g_Config.iZetaBatteryTemp / 10.0f;
		const int batt = g_Config.iZetaBatteryLevel;
		const int used = ZetaProcKB("/proc/self/status", "VmRSS:") / 1024;
		const int freeMB = ZetaProcKB("/proc/meminfo", "MemAvailable:") / 1024;
		const bool slow = speed < 90, hot = temp >= 43.0f, warm = temp >= 39.0f;
		const bool lowRam = freeMB > 0 && freeMB < 300, choppy = worst * 1000.0 > 60.0;
		level = (hot || speed < 70) ? 2 : (slow || warm || lowRam || choppy) ? 1 : 0;
		char buf[200];
		lines.clear();
		snprintf(buf, sizeof(buf), "%s %.0f FPS, %s %d%%: %s", ZL("Gambar", "Picture"), actual, ZL("kecepatan", "speed"), speed,
			slow ? ZL("game melambat", "game is slowed down") : ZL("lancar", "smooth"));
		lines.push_back(buf);
		snprintf(buf, sizeof(buf), "Frame %.1f ms (max %.0f): %s", avg, worst * 1000.0, choppy ? ZL("kadang tersendat", "some stutter") : ZL("stabil", "stable"));
		lines.push_back(buf);
		if (temp > 0) {
			snprintf(buf, sizeof(buf), "%s %.1f C: %s", ZL("Suhu baterai", "Battery temp"), temp,
				hot ? ZL("panas, istirahatkan HP", "hot, let the phone rest") : warm ? ZL("hangat", "warm") : ZL("normal", "normal"));
			lines.push_back(buf);
		}
		if (batt >= 0) {
			snprintf(buf, sizeof(buf), "%s %d%%, %s", ZL("Baterai", "Battery"), batt,
				g_Config.bZetaCharging ? ZL("sedang diisi (bisa bikin tambah panas)", "charging (can add heat)") : batt <= 15 ? ZL("hampir habis, simpan game", "almost empty, save your game") : ZL("tidak diisi", "not charging"));
			lines.push_back(buf);
		}
		snprintf(buf, sizeof(buf), "RAM %s %d MB, %s %d MB: %s", ZL("aplikasi", "app"), used, ZL("sisa HP", "phone free"), freeMB,
			lowRam ? ZL("menipis", "running low") : ZL("cukup", "enough"));
		lines.push_back(buf);
		lines.push_back(std::string("Tips: ") + (hot ? ZL("jeda main dan lepas charger.", "pause and unplug the charger.") :
			slow ? ZL("nyalakan Anti Lag di XYZ.", "turn on Anti Lag in XYZ.") :
			lowRam ? ZL("tutup aplikasi lain.", "close other apps.") : ZL("semua aman.", "all good.")));
		snprintf(buf, sizeof(buf), "%.0f FPS  %d%%  %.1f C  %d%%", actual, speed, temp, std::max(batt, 0));
		shortLine = buf;
		sum = worst = 0.0;
		frames = 0;
		start = now;
	}
	if (lines.empty())
		return;
	const uint32_t color = level == 2 ? 0xFF5060FF : level == 1 ? 0xFF30D0FF : 0xFF80FF80;
	const FontStyle &font = dc.GetTheme().uiFontTiny;
	if (!g_Config.bZetaMonitorFull) {
		dc.DrawText(font, shortLine, bounds.centerX() + 1.0f, bounds.y + 5.0f, 0xE0000000, ALIGN_HCENTER);
		dc.DrawText(font, shortLine, bounds.centerX(), bounds.y + 4.0f, color, ALIGN_HCENTER);
		dc.Flush();
		return;
	}
	const float w = 440.0f, row = 24.0f, x = bounds.centerX() - w * 0.5f, y = bounds.y + 6.0f;
	ZetaBox(dc, x, y, w, row * lines.size() + 12.0f, 0xB0181010);
	ZetaBox(dc, x, y, 5.0f, row * lines.size() + 12.0f, color);
	dc.Flush();
	for (size_t i = 0; i < lines.size(); i++)
		dc.DrawText(font, lines[i], x + 14.0f, y + 6.0f + row * i, i + 1 == lines.size() ? color : 0xFFFFFFFF, ALIGN_LEFT);
	dc.Flush();
}

// Gamepad UI: digambar sendiri. Ukuran dasar 260 x 120.
inline Bounds g_zetaPadRect;

static inline void DrawZetaPad(UIContext &dc, const Bounds &bounds) {
	const float s = std::clamp(g_Config.iZetaPadSize, 50, 200) / 100.0f;
	const float w = 260.0f * s, h = 120.0f * s;
	const float x = bounds.x + (bounds.w - w) * std::clamp(g_Config.iZetaPadX, 0, 100) / 100.0f;
	const float y = bounds.y + (bounds.h - h) * std::clamp(g_Config.iZetaPadY, 0, 100) / 100.0f;
	g_zetaPadRect = Bounds(x, y, w, h);
	const u32 down = __CtrlPeekButtons();
	ZetaBox(dc, x, y, w, h, 0x90201820);
	auto key = [&](u32 bit, float kx, float ky, float kw, float kh) {
		ZetaBox(dc, x + kx * s, y + ky * s, kw * s, kh * s, (down & bit) ? 0xFFFFC850 : 0x80FFFFFF);
	};
	key(CTRL_LTRIGGER, 14, 6, 60, 14); key(CTRL_RTRIGGER, 186, 6, 60, 14);
	key(CTRL_UP, 36, 28, 18, 18); key(CTRL_DOWN, 36, 64, 18, 18); key(CTRL_LEFT, 18, 46, 18, 18); key(CTRL_RIGHT, 54, 46, 18, 18);
	key(CTRL_TRIANGLE, 206, 28, 18, 18); key(CTRL_CROSS, 206, 64, 18, 18); key(CTRL_SQUARE, 188, 46, 18, 18); key(CTRL_CIRCLE, 224, 46, 18, 18);
	key(CTRL_SELECT, 100, 40, 24, 12); key(CTRL_START, 136, 40, 24, 12);
	float ax = 0.0f, ay = 0.0f;
	__CtrlPeekAnalog(0, &ax, &ay);
	ZetaBox(dc, x + 108 * s, y + 66 * s, 44 * s, 44 * s, 0x60000000);
	ZetaBox(dc, x + (123 + ax * 15) * s, y + (81 - ay * 15) * s, 14 * s, 14 * s, 0xFFFFFFFF);
	dc.Flush();
}

// Geser gamepad dengan jari kalau tidak dikunci. true = sentuhan dipakai.
static inline bool ZetaPadTouch(const TouchInput &touch, const Bounds &bounds) {
	static int finger = -1;
	static float dx = 0.0f, dy = 0.0f;
	if ((touch.flags & TouchInputFlags::DOWN) && !g_Config.bZetaPadLock && g_zetaPadRect.Contains(touch.x, touch.y)) {
		finger = touch.id;
		dx = touch.x - g_zetaPadRect.x;
		dy = touch.y - g_zetaPadRect.y;
		return true;
	}
	if (finger != touch.id)
		return false;
	if (touch.flags & TouchInputFlags::MOVE) {
		g_Config.iZetaPadX = std::clamp((int)((touch.x - dx - bounds.x) * 100.0f / std::max(1.0f, bounds.w - g_zetaPadRect.w)), 0, 100);
		g_Config.iZetaPadY = std::clamp((int)((touch.y - dy - bounds.y) * 100.0f / std::max(1.0f, bounds.h - g_zetaPadRect.h)), 0, 100);
	}
	if (touch.flags & TouchInputFlags::UP)
		finger = -1;
	return true;
}

// Tombol saat jeda.
inline Bounds g_zetaResumeRect, g_zetaStepRect;

static inline void DrawZetaPauseBar(UIContext &dc, const Bounds &bounds) {
	const float y = bounds.y2() - 70.0f;
	g_zetaResumeRect = Bounds(bounds.centerX() - 190.0f, y, 180.0f, 54.0f);
	g_zetaStepRect = Bounds(bounds.centerX() + 10.0f, y, 180.0f, 54.0f);
	dc.FillRect(UI::Drawable(0xD0402818), g_zetaResumeRect);
	dc.FillRect(UI::Drawable(0xD0402818), g_zetaStepRect);
	dc.Flush();
	dc.DrawTextRect(dc.GetTheme().uiFont, ZL("Lanjut", "Resume"), g_zetaResumeRect, 0xFFFFFFFF, ALIGN_CENTER);
	dc.DrawTextRect(dc.GetTheme().uiFont, "+1 frame", g_zetaStepRect, 0xFFFFFFFF, ALIGN_CENTER);
	dc.Flush();
}

// Dipanggil tiap frame: sleep timer dan permintaan jeda.
static inline void ZetaTick(bool offline) {
	if (g_zetaSleepAt > 0.0 && time_now_d() >= g_zetaSleepAt) {
		g_zetaSleepAt = 0.0;
		g_zetaSleepMinutes = 0;
		g_zetaPauseRequest = true;
		g_OSD.Show(OSDType::MESSAGE_WARNING, ZL("Waktu sleep timer habis. Game dijeda.", "Sleep timer ended. Game paused."), 10.0f);
	}
	if (g_zetaPauseRequest && offline && !Core_IsStepping())
		Core_Break(BreakReason::FrameAdvance);
}
