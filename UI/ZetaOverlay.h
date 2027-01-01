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
#include "Core/ZetaGameText.h"
#include "Common/Net/URL.h"
#include "Common/System/System.h"
#include "Core/System.h"
#include "UI/Background.h"
#include "UI/ZetaSkins.h"
#include "UI/ZetaCommon.h"

// L2/R2 gamepad dipakai ZetaPSP (tampilan atau waktu), jadi bawaan L2 = Pause dan R2 = percepat diabaikan.
static inline bool ZetaL2Held() { return g_zetaPad.l2Custom || g_zetaPad.l2Key || g_zetaPad.lt > 0.15f; }
static inline bool ZetaR2Held() { return g_zetaPad.r2Custom || g_zetaPad.r2Key || g_zetaPad.rt > 0.15f; }

// Preset L2/R2 memakai dua slot tombol kustom terakhir; gamepad menjalankan isi slot yang sama.
static inline bool ZetaPresetActive() {
	return g_Config.touchControlsLandscape.touchCustom[TouchControlConfig::CUSTOM_BUTTON_COUNT - 2].show;
}
static inline bool ZetaOwnsTriggers() {
	return g_Config.bZetaTime || ZetaPresetActive() || (g_Config.bZetaPadUI && g_Config.bZetaPadTrig);
}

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
	static double hitchMs = 0.0, hitchAt = 0.0;
	// Jeda panjang saat bermain dicatat. Lebih dari 3 detik dianggap dari menu, bukan macet.
	if (last > 0.0 && now - last > 0.15 && now - last < 3.0) {
		hitchMs = (now - last) * 1000.0;
		hitchAt = now;
	}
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
		// Membaca /proc cukup tiap 5 detik.
		static int used = 0, freeMB = 0;
		static double ramAt = 0.0;
		if (now - ramAt >= 5.0) {
			ramAt = now;
			used = ZetaProcKB("/proc/self/status", "VmRSS:") / 1024;
			freeMB = ZetaProcKB("/proc/meminfo", "MemAvailable:") / 1024;
		}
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
		snprintf(buf, sizeof(buf), "Frameskip: %s  |  %s: %s", g_Config.iFrameSkip > 0 ? (g_Config.bAutoFrameSkip ? "AUTO" : "ON") : "OFF",
			ZL("Putar Balik", "Rewind"), g_Config.iRewindSnapshotInterval > 0 ? "ON" : "OFF");
		lines.push_back(buf);
		if (hitchAt > 0.0 && now - hitchAt < 120.0) {
			snprintf(buf, sizeof(buf), "%s: %.0f ms, %.0f s %s", ZL("Macet terakhir", "Last freeze"), hitchMs, now - hitchAt, ZL("lalu", "ago"));
			lines.push_back(buf);
		}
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
	const float w = 440.0f, row = 24.0f, x = bounds.centerX() - w * 0.5f, y = bounds.y + bounds.h * 0.17f;
	ZetaBox(dc, x, y, w, row * lines.size() + 12.0f, 0xB0181010);
	ZetaBox(dc, x, y, 5.0f, row * lines.size() + 12.0f, color);
	dc.Flush();
	for (size_t i = 0; i < lines.size(); i++)
		dc.DrawText(font, lines[i], x + 14.0f, y + 6.0f + row * i, i + 1 == lines.size() ? color : 0xFFFFFFFF, ALIGN_LEFT);
	dc.Flush();
}

// Gamepad UI: digambar sendiri. Ukuran dasar 260 x 120.
inline Bounds g_zetaPadRect;

// Data mentah dari stik, untuk dilaporkan kalau ada yang salah.
static inline void ZetaPadInfo(UIContext &dc, const Bounds &pad) {
	if (!g_Config.bZetaPadInfo)
		return;
	char info[160];
	snprintf(info, sizeof(info), "key %d  LT %.1f RT %.1f  Z %.1f RZ %.1f  RX %.1f RY %.1f", g_zetaPad.lastKey,
		g_zetaPad.lt, g_zetaPad.rt, g_zetaPad.z, g_zetaPad.rz, g_zetaPad.rx, g_zetaPad.ry);
	dc.Flush();
	dc.DrawText(dc.GetTheme().uiFontTiny, info, pad.centerX(), pad.y2() + 2.0f, 0xFFFFFFFF, ALIGN_HCENTER);
}

// Warna atau gambar pilihan untuk badan controller.
static inline uint32_t ZetaPadTint(uint32_t shade, uint32_t rgb, uint32_t alpha) {
	const uint32_t r = (rgb & 255) * shade / 255, g = ((rgb >> 8) & 255) * shade / 255, b = ((rgb >> 16) & 255) * shade / 255;
	return (alpha << 24) | (b << 16) | (g << 8) | r;
}

// spans kosong (gaya Kotak) = seluruh panel. false = pakai warna bawaan.
static inline bool ZetaPadPaint(UIContext &dc, const Bounds &pad, const ZetaSpan *spans, int count, float scale) {
	Draw::Texture *tex = g_Config.bZetaPadBg ? ZetaPadBgTexture(dc) : nullptr;
	if (tex && (tex->Width() <= 0 || tex->Height() <= 0))
		tex = nullptr;
	static const uint32_t presets[6] = { 0xE05A28, 0x50B030, 0xE0408C, 0xF0F0F0, 0x303030, 0xA060FF };  // BGR
	const int color = std::clamp(g_Config.iZetaPadColor, 0, 7);
	if (!tex && color == 0)
		return false;
	const uint32_t rgb = tex ? 0xFFFFFF : color == 7 ?
		(uint32_t)((g_Config.iZetaPadColorB & 255) << 16 | (g_Config.iZetaPadColorG & 255) << 8 | (g_Config.iZetaPadColorR & 255)) : presets[color - 1];
	const uint32_t alpha = tex ? std::clamp(g_Config.iZetaPadBgAlpha, 10, 100) * 255 / 100 : 255;
	float u0 = 0.0f, v0 = 0.0f, du = 1.0f, dv = 1.0f;
	if (tex) {
		const float boxRatio = pad.w / pad.h, texRatio = (float)tex->Width() / tex->Height();
		const float zoom = std::clamp(g_Config.iZetaPadBgZoom, 100, 300) / 100.0f;
		du = (texRatio > boxRatio ? boxRatio / texRatio : 1.0f) / zoom;
		dv = (texRatio > boxRatio ? 1.0f : texRatio / boxRatio) / zoom;
		u0 = (1.0f - du) * std::clamp(g_Config.iZetaPadBgX, 0, 100) / 100.0f;
		v0 = (1.0f - dv) * std::clamp(g_Config.iZetaPadBgY, 0, 100) / 100.0f;
		dc.Flush();
		dc.GetDrawContext()->BindTexture(0, tex);
	}
	auto piece = [&](float x, float y, float w, float h, uint32_t shade) {
		const uint32_t c = ZetaPadTint(shade, rgb, alpha);
		if (tex) {
			dc.Draw()->DrawTexRect(x, y, x + w, y + h, u0 + du * (x - pad.x) / pad.w, v0 + dv * (y - pad.y) / pad.h,
				u0 + du * (x + w - pad.x) / pad.w, v0 + dv * (y + h - pad.y) / pad.h, c);
		} else {
			dc.FillRect(UI::Drawable(c), Bounds(x, y, w, h));
		}
	};
	if (!spans) {
		piece(pad.x, pad.y, pad.w, pad.h, 255);
	} else {
		const int top = g_Config.bZetaPadTrig ? 0 : (g_Config.iZetaPadStyle >= 1 && g_Config.iZetaPadStyle <= 3 ? zetaSkins[g_Config.iZetaPadStyle - 1].cut : 0);
		for (int i = 0; i < count; i++) {
			const ZetaSpan &p = spans[i];
			if (p.y < top)
				continue;
			piece(pad.x + p.x * scale, pad.y + p.y * scale, p.w * scale, 2 * scale, p.shade);
		}
	}
	dc.Flush();
	if (tex)
		dc.RebindTexture();
	return true;
}

// Tampilan bergambar (PS3, PS4, Xbox). Kanvas 600 x 450.
static inline void DrawZetaPadSkin(UIContext &dc, const Bounds &bounds, int index) {
	const ZetaSkin &k = zetaSkins[index];
	const float s = std::clamp(g_Config.iZetaPadSize, 50, 200) / 100.0f * 0.45f;
	const float w = 600.0f * s, h = 450.0f * s;
	const float x = bounds.x + (bounds.w - w) * std::clamp(g_Config.iZetaPadX, 0, 100) / 100.0f;
	const float y = bounds.y + (bounds.h - h) * std::clamp(g_Config.iZetaPadY, 0, 100) / 100.0f;
	g_zetaPadRect = Bounds(x, y, w, h);
	// part: 0 diam, 1 ditekan, 2 stik
	auto image = [&](int part, float ix, float iy, float iw, float ih, float u0, float v0, float u1, float v1) {
		Draw::Texture *tex = ZetaPadTexture(dc, index * 3 + part);
		if (!tex)
			return;
		dc.Flush();
		dc.GetDrawContext()->BindTexture(0, tex);
		dc.Draw()->DrawTexRect(x + ix * s, y + iy * s, x + (ix + iw) * s, y + (iy + ih) * s, u0, v0, u1, v1, 0xFFFFFFFF);
		dc.Flush();
		dc.RebindTexture();
	};
	// L2/R2 dimatikan: bagian atas gambar tidak digambar.
	const float top = g_Config.bZetaPadTrig ? 0.0f : (float)k.cut;
	image(0, 0, top, 600, 450 - top, 0.0f, top / 450.0f, 1.0f, 1.0f);
	ZetaPadPaint(dc, g_zetaPadRect, zetaBody[index], zetaBodyCount[index], s);
	const u32 down = __CtrlPeekButtons();
	auto press = [&](int i, bool pressed) {
		const ZetaSkinRect &r = k.key[i];
		if (pressed)
			image(1, r.x, r.y, r.w, r.h, r.x / 600.0f, r.y / 450.0f, (r.x + r.w) / 600.0f, (r.y + r.h) / 450.0f);
	};
	static const u32 bits[12] = { CTRL_UP, CTRL_DOWN, CTRL_LEFT, CTRL_RIGHT, CTRL_TRIANGLE, CTRL_CROSS, CTRL_SQUARE, CTRL_CIRCLE,
		CTRL_LTRIGGER, CTRL_RTRIGGER, CTRL_SELECT, CTRL_START };
	for (int i = 0; i < 12; i++)
		press(i, (down & bits[i]) != 0);
	if (g_Config.bZetaPadTrig) {
		press(12, ZetaL2Held());
		press(13, ZetaR2Held());
	}
	float ax = 0.0f, ay = 0.0f;
	__CtrlPeekAnalog(0, &ax, &ay);
	const bool useZ = std::fabs(g_zetaPad.z) + std::fabs(g_zetaPad.rz) >= std::fabs(g_zetaPad.rx) + std::fabs(g_zetaPad.ry);
	const float rx = useZ ? g_zetaPad.z : g_zetaPad.rx, ry = useZ ? g_zetaPad.rz : g_zetaPad.ry;
	auto stick = [&](float cx, float cy, float sx, float sy, bool pressed) {
		const float size = k.knob, move = size * 0.18f;
		image(2, cx - size * 0.5f + sx * move, cy - size * 0.5f + sy * move, size, size, pressed ? 0.5f : 0.0f, 0.0f, pressed ? 1.0f : 0.5f, 1.0f);
	};
	stick(k.lsx, k.lsy, ax, -ay, g_zetaPad.l3);
	stick(k.rsx, k.rsy, rx, ry, g_zetaPad.r3);
	dc.Flush();
}

static inline void DrawZetaPad(UIContext &dc, const Bounds &bounds) {
	const int style = std::clamp(g_Config.iZetaPadStyle, 0, 3);
	if (style > 0) {
		DrawZetaPadSkin(dc, bounds, style - 1);
		ZetaPadInfo(dc, g_zetaPadRect);
		return;
	}
	const float s = std::clamp(g_Config.iZetaPadSize, 50, 200) / 100.0f;
	const float w = 260.0f * s, h = 136.0f * s;
	const float x = bounds.x + (bounds.w - w) * std::clamp(g_Config.iZetaPadX, 0, 100) / 100.0f;
	const float y = bounds.y + (bounds.h - h) * std::clamp(g_Config.iZetaPadY, 0, 100) / 100.0f;
	g_zetaPadRect = Bounds(x, y, w, h);
	const u32 down = __CtrlPeekButtons();
	if (!ZetaPadPaint(dc, g_zetaPadRect, nullptr, 0, 1.0f))
		ZetaBox(dc, x, y, w, h, 0x90201820);
	auto key = [&](u32 bit, float kx, float ky, float kw, float kh) {
		ZetaBox(dc, x + kx * s, y + (ky + 16) * s, kw * s, kh * s, (down & bit) ? 0xFFFFC850 : 0x80FFFFFF);
	};
	if (g_Config.bZetaPadTrig) {
		const bool l2 = ZetaL2Held(), r2 = ZetaR2Held();
		ZetaBox(dc, x + 14 * s, y + 4 * s, 60 * s, 14 * s, l2 ? 0xFFFFC850 : 0x80FFFFFF);
		ZetaBox(dc, x + 186 * s, y + 4 * s, 60 * s, 14 * s, r2 ? 0xFFFFC850 : 0x80FFFFFF);
	}
	key(CTRL_LTRIGGER, 14, 6, 60, 14); key(CTRL_RTRIGGER, 186, 6, 60, 14);
	key(CTRL_UP, 36, 28, 18, 18); key(CTRL_DOWN, 36, 64, 18, 18); key(CTRL_LEFT, 18, 46, 18, 18); key(CTRL_RIGHT, 54, 46, 18, 18);
	key(CTRL_TRIANGLE, 206, 28, 18, 18); key(CTRL_CROSS, 206, 64, 18, 18); key(CTRL_SQUARE, 188, 46, 18, 18); key(CTRL_CIRCLE, 224, 46, 18, 18);
	key(CTRL_SELECT, 100, 40, 24, 12); key(CTRL_START, 136, 40, 24, 12);
	float ax = 0.0f, ay = 0.0f;
	__CtrlPeekAnalog(0, &ax, &ay);
	// Stik kanan: Z/RZ (umum di Android), kalau diam pakai RX/RY.
	const bool useZ = std::fabs(g_zetaPad.z) + std::fabs(g_zetaPad.rz) >= std::fabs(g_zetaPad.rx) + std::fabs(g_zetaPad.ry);
	const float rx = useZ ? g_zetaPad.z : g_zetaPad.rx, ry = useZ ? g_zetaPad.rz : g_zetaPad.ry;
	auto stick = [&](float left, float sx, float sy, bool pressed) {
		ZetaBox(dc, x + left * s, y + 86 * s, 44 * s, 44 * s, pressed ? 0xC0FFC850 : 0x60000000);
		ZetaBox(dc, x + (left + 15 + sx * 15) * s, y + (101 + sy * 15) * s, 14 * s, 14 * s, 0xFFFFFFFF);
	};
	stick(78, ax, -ay, g_zetaPad.l3);
	stick(138, rx, ry, g_zetaPad.r3);
	ZetaPadInfo(dc, g_zetaPadRect);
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

// Kendali Waktu: tahan L2 = gerak lambat (50%), tahan R2 = percepat. Khusus offline.
static inline void ZetaTimeControl(bool offline) {
	static bool slow = false, fast = false;
	const bool on = g_Config.bZetaTime && offline && !Core_IsStepping();
	const bool wantSlow = on && ZetaL2Held(), wantFast = on && !wantSlow && ZetaR2Held();
	if (wantSlow != slow) {
		slow = wantSlow;
		PSP_CoreParameter().analogFpsLimit = 30;
		PSP_CoreParameter().fpsLimit = slow ? FPSLimit::ANALOG : FPSLimit::NORMAL;
	}
	if (wantFast != fast) {
		fast = wantFast;
		PSP_CoreParameter().fastForward = fast;
	}
}

// Tombol "Putar balik" di sisi kanan layar.
inline Bounds g_zetaRewindRect;

static inline void DrawZetaRewindButton(UIContext &dc, const Bounds &bounds) {
	g_zetaRewindRect = Bounds(bounds.x2() - 92.0f, bounds.y + bounds.h * 0.30f, 80.0f, 50.0f);
	dc.FillRect(UI::Drawable(0x90402818), g_zetaRewindRect);
	dc.Flush();
	dc.DrawTextRect(dc.GetTheme().uiFont, "<< L3", g_zetaRewindRect, 0xFFFFFFFF, ALIGN_CENTER);
	dc.Flush();
}

// Pembaca Teks: kalimat dari game di bagian bawah, dengan tombol Terjemahkan.
inline Bounds g_zetaTranslateRect;

// Bahasa tujuan selalu mengikuti bahasa aplikasi.
static inline std::string ZetaTargetLang() {
	if (!g_Config.iZetaTranslate)
		return "";
	return g_Config.sLanguageIni.substr(0, 2);
}

static inline void DrawZetaReader(UIContext &dc, const Bounds &bounds) {
	std::deque<std::string> lines = g_zetaGameText.Lines();
	const std::string lang = ZetaTargetLang();
	if (!lang.empty()) {
		// Terjemahan otomatis: minta yang belum ada, tampilkan yang sudah ada.
		std::string next = g_zetaGameText.Next(lang);
		if (!next.empty()) {
			// Layanan membatasi 500 byte per permintaan. Potong di batas huruf.
			while (next.size() > 450 || (!next.empty() && ((unsigned char)next.back() & 0xC0) == 0x80 && next.size() > 447))
				next.pop_back();
			const std::string url = "zetatr://" + lang + "/" + UriEncode(next);
			System_LaunchUrl(LaunchUrlType::BROWSER_URL, url.c_str());
		}
		for (auto &line : lines)
			line = g_zetaGameText.Show(lang, line);
		if (g_zetaGameText.failures >= 3)
			lines.push_back(ZL("Terjemahan gagal: pasang Offline Translator dan unduh bahasanya.", "Translation failed: install Offline Translator and download the languages."));
	}
	g_zetaTranslateRect = Bounds();
	if (lines.empty())
		return;
	const float w = std::min(560.0f, bounds.w - 40.0f), h = 30.0f * lines.size() + 14.0f;
	const float x = bounds.centerX() - w * 0.5f, y = bounds.y2() - h - 8.0f;
	ZetaBox(dc, x, y, w, h, 0xD038230C);
	g_zetaTranslateRect = Bounds(x + w - 150.0f, y - 42.0f, 150.0f, 38.0f);
	dc.FillRect(UI::Drawable(0xF0F4C638), g_zetaTranslateRect);
	dc.Flush();
	dc.PushScissor(Bounds(x, y, w, h));
	for (size_t i = 0; i < lines.size(); i++)
		dc.DrawText(dc.GetTheme().uiFontSmall, lines[i], x + 10.0f, y + 8.0f + 30.0f * i, 0xFFFFFFFF, ALIGN_LEFT);
	dc.Flush();
	dc.PopScissor();
	dc.DrawTextRect(dc.GetTheme().uiFontSmall, ZL("Terjemahkan", "Translate"), g_zetaTranslateRect, 0xFF1F1203, ALIGN_CENTER);
	dc.Flush();
}

// Translate Picture: tombol kecil di kiri atas.
inline Bounds g_zetaPictureRect;

static inline void DrawZetaPictureButton(UIContext &dc, const Bounds &bounds) {
	g_zetaPictureRect = Bounds(bounds.x + 12.0f, bounds.y + 70.0f, 150.0f, 40.0f);
	dc.FillRect(UI::Drawable(0xC0F4C638), g_zetaPictureRect);
	dc.Flush();
	dc.DrawTextRect(dc.GetTheme().uiFontSmall, "Translate Picture", g_zetaPictureRect, 0xFF1F1203, ALIGN_CENTER);
	dc.Flush();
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
