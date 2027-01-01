#pragma once

// ZetaPSP: cadangan save. Disalin ke PSP/SYSTEM/zeta_backup/<ID game>/<waktu>, disimpan 3 terbaru.
#include <algorithm>
#include <ctime>
#include <string>
#include <vector>

#include "Common/File/DirListing.h"
#include "Common/File/FileUtil.h"
#include "Core/Util/PathUtil.h"

static inline std::vector<std::string> ZetaSaveDirs(const Path &root, const std::string &id) {
	std::vector<File::FileInfo> list;
	std::vector<std::string> dirs;
	File::GetFilesInDir(root, &list);
	for (const auto &f : list) {
		if (f.isDirectory && f.name.compare(0, id.size(), id) == 0)
			dirs.push_back(f.name);
	}
	std::sort(dirs.begin(), dirs.end());
	return dirs;
}

// Daftar "folder/berkas" beserta isinya, untuk membandingkan dua cadangan.
static inline std::string ZetaSaveSignature(const Path &root, const std::string &id) {
	std::string sig;
	for (const auto &dir : ZetaSaveDirs(root, id)) {
		std::vector<File::FileInfo> files;
		File::GetFilesInDir(root / dir, &files);
		std::sort(files.begin(), files.end(), [](const File::FileInfo &a, const File::FileInfo &b) { return a.name < b.name; });
		for (const auto &f : files) {
			std::string data;
			if (!f.isDirectory)
				File::ReadBinaryFileToString(f.fullName, &data);
			sig += dir + "/" + f.name + ":" + std::to_string(data.size()) + ":" + data;
		}
	}
	return sig;
}

static inline bool ZetaCopySaves(const Path &from, const Path &to, const std::string &id) {
	bool ok = true;
	for (const auto &dir : ZetaSaveDirs(from, id)) {
		File::CreateFullPath(to / dir);
		std::vector<File::FileInfo> files;
		File::GetFilesInDir(from / dir, &files);
		for (const auto &f : files) {
			if (!f.isDirectory)
				ok = File::Copy(f.fullName, to / dir / f.name) && ok;
		}
	}
	return ok;
}

// Nama folder cadangan, terbaru di depan.
static inline std::vector<std::string> ZetaBackups(const Path &base) {
	std::vector<File::FileInfo> list;
	std::vector<std::string> names;
	File::GetFilesInDir(base, &list);
	for (const auto &f : list) {
		if (f.isDirectory)
			names.push_back(f.name);
	}
	std::sort(names.rbegin(), names.rend());
	return names;
}

// Ringkasan tanpa membaca isi file, supaya membuka game tidak tertunda.
static inline std::string ZetaQuickSignature(const Path &root, const std::string &id) {
	std::string sig;
	for (const auto &dir : ZetaSaveDirs(root, id)) {
		std::vector<File::FileInfo> files;
		File::GetFilesInDir(root / dir, &files);
		std::sort(files.begin(), files.end(), [](const File::FileInfo &a, const File::FileInfo &b) { return a.name < b.name; });
		for (const auto &f : files)
			sig += dir + "/" + f.name + ":" + std::to_string(f.size) + ":" + std::to_string((long long)f.mtime) + ";";
	}
	return sig;
}

static inline void ZetaBackupSaves(const std::string &id) {
	if (id.size() < 9)
		return;
	const Path saves = GetSysDirectory(DIRECTORY_SAVEDATA);
	const Path base = GetSysDirectory(DIRECTORY_SYSTEM) / "zeta_backup" / id;
	const std::string current = ZetaQuickSignature(saves, id);
	if (current.empty())
		return;
	std::string previous;
	File::ReadBinaryFileToString(base / "last.sig", &previous);
	std::vector<std::string> old = ZetaBackups(base);
	if (!old.empty() && previous == current)
		return;
	char stamp[32];
	const time_t now = time(nullptr);
	strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", localtime(&now));
	if (!ZetaCopySaves(saves, base / stamp, id))
		return;
	File::WriteStringToFile(false, current, base / "last.sig");
	old = ZetaBackups(base);
	for (size_t i = 3; i < old.size(); i++)
		File::DeleteDirRecursively(base / old[i]);
}

// Kembalikan cadangan terbaru yang isinya berbeda dari save sekarang. Save sekarang dicadangkan dulu.
static inline bool ZetaRestoreSaves(const std::string &id) {
	const Path saves = GetSysDirectory(DIRECTORY_SAVEDATA);
	const Path base = GetSysDirectory(DIRECTORY_SYSTEM) / "zeta_backup" / id;
	const std::string current = ZetaSaveSignature(saves, id);
	for (const auto &name : ZetaBackups(base)) {
		if (ZetaSaveSignature(base / name, id) != current) {
			// Cari sasaran dulu, baru cadangkan, supaya rotasi tidak menghapusnya sebelum disalin.
			const Path temp = GetSysDirectory(DIRECTORY_SYSTEM) / "zeta_restore_tmp";
			File::DeleteDirRecursively(temp);
			if (!ZetaCopySaves(base / name, temp, id))
				return false;
			ZetaBackupSaves(id);
			const bool ok = ZetaCopySaves(temp, saves, id);
			File::DeleteDirRecursively(temp);
			return ok;
		}
	}
	return false;
}
