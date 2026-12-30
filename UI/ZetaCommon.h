#pragma once

// ZetaPSP: keadaan bersama untuk fitur 2C/2D (tidak disimpan).
#include <algorithm>
#include <cmath>
#include <string>
#include "Common/Input/InputState.h"
#include "Common/TimeUtil.h"
#include "Common/Input/KeyCodes.h"
#include "Core/Config.h"

inline double g_zetaSleepAt = 0.0;      // 0 = sleep timer mati
inline int g_zetaSleepMinutes = 0;
inline bool g_zetaPauseRequest = false;
inline int g_zetaShotFrames = 0;
inline bool g_zetaPadSeen = false;      // gamepad fisik sudah pernah ditekan

// Indonesia/Melayu atau Inggris, mengikuti bahasa aplikasi.
inline const char *ZL(const char *id, const char *en) {
	const std::string &lang = g_Config.sLanguageIni;
	return (lang.rfind("id", 0) == 0 || lang.rfind("ms", 0) == 0) ? id : en;
}

// Masukan mentah gamepad fisik: PSP tidak punya L2/R2/L3/R3 dan stik kanan.
struct ZetaPadState {
	bool l2Key = false, r2Key = false, l3 = false, r3 = false;
	int lastKey = 0;
	double l2At = -10.0, r2At = -10.0;  // terakhir kali aktif
	bool l2Custom = false, r2Custom = false;
	int learn = 0;  // 1 = sedang merekam L2, 2 = R2
	float lt = 0.0f, rt = 0.0f, z = 0.0f, rz = 0.0f, rx = 0.0f, ry = 0.0f;
};
inline ZetaPadState g_zetaPad;

static inline bool ZetaIsPad(InputDeviceID id) {
	return (id >= DEVICE_ID_PAD_0 && id <= DEVICE_ID_PAD_9) || (id >= DEVICE_ID_XINPUT_0 && id < DEVICE_ID_XINPUT_0 + 4);
}

static inline void ZetaPadStamp() {
	if (g_zetaPad.l2Key || g_zetaPad.l2Custom || g_zetaPad.lt > 0.1f) g_zetaPad.l2At = time_now_d();
	if (g_zetaPad.r2Key || g_zetaPad.r2Custom || g_zetaPad.rt > 0.1f) g_zetaPad.r2At = time_now_d();
}

static inline void ZetaPadKey(const KeyInput &key) {
	if (!ZetaIsPad(key.deviceId))
		return;
	const bool down = (key.flags & KeyInputFlags::DOWN) ? true : false;
	if (!down && !(key.flags & KeyInputFlags::UP))
		return;
	if (down) {
		g_zetaPadSeen = true;
		g_zetaPad.lastKey = (int)key.keyCode;
	}
	ZetaPadStamp();  // sebelum tombol dilepas
	// Rekam tombol: tombol pad berikutnya yang ditekan menjadi L2 atau R2.
	if (g_zetaPad.learn && down) {
		(g_zetaPad.learn == 1 ? g_Config.iZetaL2Key : g_Config.iZetaR2Key) = (int)key.keyCode;
		g_zetaPad.learn = 0;
	}
	if (g_Config.iZetaL2Key && (int)key.keyCode == g_Config.iZetaL2Key)
		g_zetaPad.l2Custom = down;
	if (g_Config.iZetaR2Key && (int)key.keyCode == g_Config.iZetaR2Key)
		g_zetaPad.r2Custom = down;
	switch ((int)key.keyCode) {
	case NKCODE_BUTTON_L2: g_zetaPad.l2Key = down; break;
	case NKCODE_BUTTON_R2: g_zetaPad.r2Key = down; break;
	case NKCODE_BUTTON_THUMBL: g_zetaPad.l3 = down; break;
	case NKCODE_BUTTON_THUMBR: g_zetaPad.r3 = down; break;
	}
	ZetaPadStamp();
}

static inline void ZetaPadAxis(const AxisInput *axes, size_t count) {
	for (size_t i = 0; i < count; i++) {
		if (!ZetaIsPad(axes[i].deviceId))
			continue;
		const float v = axes[i].value;
		if (std::fabs(v) > 0.5f)
			g_zetaPadSeen = true;
		// Sumbu disimpan sebagai angka negatif. Stik (X, Y, Z, RZ) tidak direkam supaya tidak salah tangkap.
		const int id = (int)axes[i].axisId;
		if (g_zetaPad.learn && v > 0.7f && id != JOYSTICK_AXIS_X && id != JOYSTICK_AXIS_Y && id != JOYSTICK_AXIS_Z && id != JOYSTICK_AXIS_RZ) {
			(g_zetaPad.learn == 1 ? g_Config.iZetaL2Key : g_Config.iZetaR2Key) = -(id + 1);
			g_zetaPad.learn = 0;
		}
		if (g_Config.iZetaL2Key == -(id + 1))
			g_zetaPad.l2Custom = v > 0.3f;
		if (g_Config.iZetaR2Key == -(id + 1))
			g_zetaPad.r2Custom = v > 0.3f;
		switch ((int)axes[i].axisId) {
		case JOYSTICK_AXIS_LTRIGGER: case JOYSTICK_AXIS_BRAKE: g_zetaPad.lt = v; break;
		case JOYSTICK_AXIS_RTRIGGER: case JOYSTICK_AXIS_GAS: g_zetaPad.rt = v; break;
		case JOYSTICK_AXIS_Z: g_zetaPad.z = v; break;
		case JOYSTICK_AXIS_RZ: g_zetaPad.rz = v; break;
		case JOYSTICK_AXIS_RX: g_zetaPad.rx = v; break;
		case JOYSTICK_AXIS_RY: g_zetaPad.ry = v; break;
		}
		ZetaPadStamp();
	}
}
