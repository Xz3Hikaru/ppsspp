#pragma once

// ZetaPSP: menampung huruf yang digambar game lewat sistem font PSP (sceFont).
// Game yang memakai huruf berupa gambar sendiri tidak akan terbaca.
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>

#include "Common/TimeUtil.h"

struct ZetaGameText {
	std::mutex lock;
	std::u16string burst;
	double last = 0.0;
	std::deque<std::string> lines;  // UTF-8, terbaru di belakang

	// Game yang menggambar ulang tiap frame mengirim kalimat yang sama berulang-ulang: ambil satu putaran saja.
	static size_t Period(const std::u16string &s) {
		for (size_t p = 1; p * 2 <= s.size(); p++) {
			size_t i = p;
			while (i < s.size() && s[i] == s[i - p])
				i++;
			if (i == s.size())
				return p;
		}
		return s.size();
	}
	static std::string Utf8(const std::u16string &s) {
		std::string out;
		for (char16_t c : s) {
			if (c < 0x80) out += (char)c;
			else if (c < 0x800) { out += (char)(0xC0 | (c >> 6)); out += (char)(0x80 | (c & 0x3F)); }
			else { out += (char)(0xE0 | (c >> 12)); out += (char)(0x80 | ((c >> 6) & 0x3F)); out += (char)(0x80 | (c & 0x3F)); }
		}
		return out;
	}
	void Finish() {
		if (burst.size() >= 2) {
			const std::string text = Utf8(burst.substr(0, Period(burst)));
			bool seen = false;
			for (const auto &line : lines)
				seen = seen || line == text;
			if (!seen) {
				lines.push_back(text);
				if (lines.size() > 3)
					lines.pop_front();
			}
		}
		burst.clear();
	}
	void Add(uint32_t code) {
		if (code < 0x20 || (code >= 0xD800 && code <= 0xDFFF))
			return;
		std::lock_guard<std::mutex> guard(lock);
		const double now = time_now_d();
		if (now - last > 0.3 || burst.size() >= 160)
			Finish();
		last = now;
		burst.push_back((char16_t)code);
	}
	std::deque<std::string> Lines() {
		std::lock_guard<std::mutex> guard(lock);
		if (time_now_d() - last > 0.3)
			Finish();
		return lines;
	}
	void Clear() {
		std::lock_guard<std::mutex> guard(lock);
		burst.clear();
		lines.clear();
	}
};
inline ZetaGameText g_zetaGameText;
