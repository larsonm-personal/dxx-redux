// The host consumes the choice written by CoopSaveHistory.kt once per session
#include <nlohmann/json.hpp>
#include <strings.h>
#include <cstdio>
#include <string>
#include "checkpoint_file.h"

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

bool matches_level(const json &value, const char *mission, int level)
{
	return !strcasecmp(value.at("mission").get_ref<const std::string &>().c_str(), mission) &&
	       value.at("last_completed_level").is_number_integer() && value.at("last_completed_level") == level - 1 &&
	       value.at("timestamp").is_number_integer() && value.at("timestamp") > 0;
}

bool matches_progress(const json &choice, const char *mission, int level, char *inventory, size_t size)
{
	if (level < 2 || !matches_level(choice, mission, level)) return false;

	// Keep the inventory beside the progress we validated, even when a recent copy exists
	const char *root = PHYSFS_getWriteDir();
	char scoped[PATH_MAX];
	if (!root || !state_android_build_coop_sidecar_filename(scoped, sizeof(scoped), ANDROID_SAVE_SET_COOP_PROGRESS))
		return false;
	const std::string prefix = std::string(root) + "/";
	if (!checkpoint_file_recover_save((prefix + scoped).c_str())) return false;
	const bool recent = !PHYSFS_exists(scoped);
	if (recent && !checkpoint_file_recover_save((prefix + ANDROID_SAVE_SET_COOP_PROGRESS).c_str())) return false;
	const auto saved = read_json(recent ? ANDROID_SAVE_SET_COOP_PROGRESS : scoped);
	if (!matches_level(saved, mission, level) || saved.at("timestamp") != choice.at("timestamp"))
		return false;
	if (!recent)
		return state_android_build_coop_sidecar_filename(inventory, size, ANDROID_SAVE_SET_COOP_INVENTORY);
	const int length = std::snprintf(inventory, size, "%s", ANDROID_SAVE_SET_COOP_INVENTORY);
	return length > 0 && static_cast<size_t>(length) < size;
}
} // namespace

extern "C" int coop_read_restore_choice(const char *mission, int level, char *inventory, size_t inventory_size)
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
		if (kind == "progress" && matches_progress(choice, mission, level, inventory, inventory_size))
			return COOP_RESTORE_PROGRESS;
	} catch (const json::exception &) {
		return COOP_RESTORE_INVALID;
	}
	return COOP_RESTORE_INVALID;
}
