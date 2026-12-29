#pragma once

// ZetaPSP: keadaan bersama untuk fitur 2C/2D (tidak disimpan).
#include <string>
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
