#pragma once

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include <physfs.h>

extern "C" {
#include "mission.h"
#include "physfsx.h"
#include "strutil.h"
}

namespace xl
{
// Acquire the descriptor's companion as a pair in the staged package
// The mission loader must own this HOG until free_mission()
inline std::string staged_companion_descriptor(const nlohmann::ordered_json &request,
                                               const std::string &content_game, const std::string &hog_path)
{
	const auto stage = request.value("extra_data_dir", "");
	const auto mission = request.value("mission_name", "");
	// Vertigo has a separate required-HAM check
	if (stage.empty() || mission.empty() || !d_stricmp(mission.c_str(), "d2x") || content_game != "d2")
		return {};
	const auto requested = request.value("mission_filename", "");
	if (mission.find_first_of("/\\:") != std::string::npos || mission == "." || mission == "..")
		return {};
	std::vector<std::string> stems;
	if (requested.find_first_of("/\\") != std::string::npos) {
		// This path is relative to the selected package, including any mission subdirectory
		const std::filesystem::path path(requested);
		if (requested.front() == '/' || requested.find_first_of("\\:") != std::string::npos ||
		    path.lexically_normal().generic_string() != requested ||
		    d_stricmp(path.filename().string().c_str(), (mission + ".mn2").c_str()))
			return {};
		for (const auto &component : path)
			if (component == "..")
				return {};
		stems.emplace_back(requested.substr(0, requested.size() - 4));
	} else {
		stems = { mission, MISSION_DIR + mission };
	}
	for (const auto &stem : stems) {
		char descriptor[PATH_MAX], companion[PATH_MAX], real_hog[PATH_MAX];
		if (stem.size() + 5 > sizeof(descriptor))
			continue;
		snprintf(descriptor, sizeof(descriptor), "%s.mn2", stem.c_str());
		snprintf(companion, sizeof(companion), "%s.hog", stem.c_str());
		PHYSFSEXT_locateCorrectCase(descriptor);
		PHYSFSEXT_locateCorrectCase(companion);
		const char *descriptor_root = PHYSFS_getRealDir(descriptor);
		const char *archive_root = PHYSFS_getRealDir(companion);
		std::error_code error;
		if (descriptor_root && archive_root && stage == descriptor_root && stage == archive_root &&
		    PHYSFSX_getRealPath(companion, real_hog) &&
		    std::filesystem::equivalent(real_hog, hog_path, error))
			return descriptor;
	}
	return {};
}
} // namespace xl
