// The host consumes the choice written by CoopSaveHistory.kt once per session
#include <nlohmann/json.hpp>
#include <strings.h>

extern "C" {
#include "android_save_set.h"
#include "coop_save.h"
#include "state_android_shared.h"
}

namespace
{
using nlohmann::json;

json read_json(const char *filename)
{
	auto *file = PHYSFS_openRead(filename);
	if (!file)
		return {};
	char bytes[4096];
	const auto length = PHYSFS_fileLength(file);
	const bool complete = length > 0 && length <= static_cast<PHYSFS_sint64>(sizeof(bytes)) &&
	                      PHYSFS_readBytes(file, bytes, length) == length;
	if (!PHYSFS_close(file) || !complete)
		return {};
	return json::parse(bytes, bytes + length, nullptr, false);
}

bool matches_progress(const json &choice, const char *mission, int level)
{
	if (level < 2 || strcasecmp(choice.at("mission").get_ref<const std::string &>().c_str(), mission) ||
	    !choice.at("last_completed_level").is_number_integer() || choice.at("last_completed_level") != level - 1 ||
	    !choice.at("timestamp").is_number_integer() || choice.at("timestamp") <= 0)
		return false;
	char path[PATH_MAX];
	const char *name = "coop_progress.json";
	const bool scoped = state_android_build_coop_sidecar_filename(path, sizeof(path), name) && PHYSFS_exists(path);
	const auto saved = read_json(scoped ? path : name);
	return !strcasecmp(saved.at("mission").get_ref<const std::string &>().c_str(), mission) &&
	       saved.at("last_completed_level").is_number_integer() && saved.at("last_completed_level") == level - 1 &&
	       saved.at("timestamp").is_number_integer() && saved.at("timestamp") == choice.at("timestamp");
}
} // namespace

extern "C" int coop_read_restore_choice(const char *mission, int level)
{
	const char *name = "coop_restore_slot.txt";
	if (!PHYSFS_exists(name))
		return COOP_RESTORE_FRESH;
	try {
		const auto choice = read_json(name);
		if (!PHYSFS_delete(name))
			return COOP_RESTORE_INVALID;
		// The LAN automation helpers can also select a numbered slot directly
		if (choice.is_number_integer())
			return choice >= -1 && choice <= 9 ? choice.get<int>() : COOP_RESTORE_INVALID;
		const auto &kind = choice.at("kind");
		if (kind == "fresh")
			return COOP_RESTORE_FRESH;
		if (kind == "slot") {
			const auto &slot = choice.at("slot");
			if (slot.is_number_integer() && slot >= 0 && slot <= 9)
				return slot.get<int>();
		}
		if (kind == "level_start_highest" &&
		    !strcasecmp(choice.at("checkpoint_id").get_ref<const std::string &>().c_str(), android_save_set_mission_id(mission)))
			return COOP_RESTORE_LEVEL_START;
		if (kind == "progress" && matches_progress(choice, mission, level))
			return COOP_RESTORE_PROGRESS;
	} catch (const json::exception &) {
		return COOP_RESTORE_INVALID;
	}
	return COOP_RESTORE_INVALID;
}
