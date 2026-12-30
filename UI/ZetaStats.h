#pragma once

// Zeta Plugin: statistik game, hitung tertutup mendadak. Disimpan di PSP/SYSTEM/zeta_stats.txt.
// Baris: ID|dibuka|detik|mendadak|judul
#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#include "Common/File/FileUtil.h"
#include "Core/Util/PathUtil.h"

struct ZetaStat { std::string id, title; long long opens = 0, seconds = 0, crashes = 0; };

static inline std::vector<ZetaStat> ZetaLoadStats() {
	std::string text;
	File::ReadBinaryFileToString(GetSysDirectory(DIRECTORY_SYSTEM) / "zeta_stats.txt", &text);
	std::vector<ZetaStat> out;
	for (size_t pos = 0; pos < text.size();) {
		size_t end = text.find('\n', pos);
		if (end == std::string::npos)
			end = text.size();
		std::string part[5];
		size_t from = pos;
		for (int i = 0; i < 5 && from <= end; i++) {
			size_t bar = i < 4 ? text.find('|', from) : end;
			if (bar > end)
				bar = end;
			part[i] = text.substr(from, bar - from);
			from = bar + 1;
		}
		if (!part[0].empty())
			out.push_back({ part[0], part[4], atoll(part[1].c_str()), atoll(part[2].c_str()), atoll(part[3].c_str()) });
		pos = end + 1;
	}
	return out;
}

static inline void ZetaAddStat(const std::string &id, const std::string &title, int opens, int seconds, int crashes) {
	if (id.empty())
		return;
	std::vector<ZetaStat> all = ZetaLoadStats();
	auto it = std::find_if(all.begin(), all.end(), [&](const ZetaStat &s) { return s.id == id; });
	if (it == all.end())
		it = all.insert(all.end(), ZetaStat{ id });
	if (!title.empty()) {
		it->title = title;
		std::replace(it->title.begin(), it->title.end(), '\n', ' ');
	}
	it->opens += opens;
	it->seconds += seconds;
	it->crashes += crashes;
	std::string text;
	for (const auto &s : all)
		text += s.id + "|" + std::to_string(s.opens) + "|" + std::to_string(s.seconds) + "|" + std::to_string(s.crashes) + "|" + s.title + "\n";
	File::WriteStringToFile(true, text, GetSysDirectory(DIRECTORY_SYSTEM) / "zeta_stats.txt");
}

// Penanda sesi: kalau masih ada saat game berikutnya dibuka, sesi sebelumnya tertutup mendadak.
static inline void ZetaSessionStart(const std::string &id, const std::string &title) {
	const Path mark = GetSysDirectory(DIRECTORY_SYSTEM) / "zeta_session.txt";
	std::string old;
	if (File::ReadBinaryFileToString(mark, &old) && !old.empty())
		ZetaAddStat(old, "", 0, 0, 1);
	File::WriteStringToFile(true, id, mark);
	ZetaAddStat(id, title, 1, 0, 0);
}

static inline void ZetaSessionEnd() {
	File::Delete(GetSysDirectory(DIRECTORY_SYSTEM) / "zeta_session.txt");
}

static inline Path ZetaPluginDir() {
	const Path dir = GetSysDirectory(DIRECTORY_PSP) / "ZetaPlugins";
	if (!File::Exists(dir))
		File::CreateFullPath(dir);
	const Path rules = dir / "zetabug.txt";
	if (!File::Exists(rules))
		File::WriteStringToFile(true, "# Aturan ZetaBug buatanmu. Satu baris: kata dalam error|penjelasan dan solusi\n# Contoh: memory|Tutup aplikasi lain lalu coba lagi.\n", rules);
	return dir;
}
