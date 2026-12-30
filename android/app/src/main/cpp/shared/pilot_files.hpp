#pragma once

#include <jni.h>
#include <algorithm>
#include <filesystem>
#include <string>
#include <strings.h>
#include <vector>

// Both game libraries can be loaded in one process, so ART needs distinct symbols
#ifdef DXX_BUILD_DESCENT_II
#define PILOT_JNI(owner, method) Java_com_dxxredux_app_##owner##_##method##D2
#else
#define PILOT_JNI(owner, method) Java_com_dxxredux_app_##owner##_##method##D1
#endif

namespace
{
#ifdef DXX_BUILD_DESCENT_II
constexpr char pilot_directory[] = "d2x-redux";
#else
constexpr char pilot_directory[] = "d1x-redux";
#endif

struct pilot_files {
	std::vector<std::string> plr, plx;
	bool complete = false;

	pilot_files(JNIEnv *env, jstring files_dir)
	{
		const char *path = files_dir ? env->GetStringUTFChars(files_dir, nullptr) : nullptr;
		if (!path)
			return;
		const auto root = std::filesystem::u8path(path) / pilot_directory;
		env->ReleaseStringUTFChars(files_dir, path);

		complete = scan(root) && scan(root / "Players");
	}

  private:
	bool scan(const std::filesystem::path &dir)
	{
		namespace fs = std::filesystem;
		std::error_code error;
		fs::directory_iterator entry(dir, error);
		if (error)
			return error == std::errc::no_such_file_or_directory;

		const auto nplr = plr.size(), nplx = plx.size();
		for (; !error && entry != fs::directory_iterator(); entry.increment(error)) {
			const auto ext = entry->path().extension().string();
			const bool binary = !strcasecmp(ext.c_str(), ".plr");
			if (!binary && strcasecmp(ext.c_str(), ".plx"))
				continue;
			if (entry->is_regular_file(error))
				(binary ? plr : plx).push_back(entry->path().string());
			if (error)
				return false;
		}
		// Retain root-before-Players precedence without relying on directory order
		std::sort(plr.begin() + nplr, plr.end());
		std::sort(plx.begin() + nplx, plx.end());
		return !error;
	}
};
} // namespace
