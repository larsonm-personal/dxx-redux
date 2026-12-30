// Shared co-op save history for periodic and explicit saves
#include <cstring>
#include <ctime>
#include <nlohmann/json.hpp>

extern "C" {
#include "coop_save_history.h"
#include "android_save_set.h"
#include "checkpoint_file.h"
#include "game.h"
#include "gameseq.h"
#include "mission.h"
#include "multi.h"
#include "state_android_shared.h"

extern fix ThisLevelTime;
}

namespace
{
using nlohmann::json;

json game_summary(unsigned playing)
{
	return { { "mission", Current_mission_filename }, { "timestamp", std::time(nullptr) }, { "num_players", playing } };
}

void add_difficulty(json &entry)
{
	entry["difficulty_changed"] = Difficulty_level_changed ? 1 : 0;
	entry["difficulty_min"] = Difficulty_level_min_seen;
	entry["difficulty_max"] = Difficulty_level_max_seen;
}

template <size_t N>
bool write_json(char (&buffer)[N], const json &value)
{
	const auto text = value.dump(2) + "\n";
	if (text.size() >= N) return false;
	std::memcpy(buffer, text.c_str(), text.size() + 1);
	return true;
}
} // namespace

extern "C" int coop_capture_autosave_history(int slot, coop_autosave_history *out)
{
	const char *history = "coop_autosave_history.json";
	const char *info = "coop_autosave_info.json";
	if (!Current_mission || !Current_mission_filename ||
	    !state_android_build_coop_sidecar_filename(out->history_path, sizeof(out->history_path), history) ||
	    !state_android_build_coop_sidecar_filename(out->info_path, sizeof(out->info_path), info))
		return 0;

	try {
		json players = json::array(), ids = json::array();
		int64_t score = 0;
		for (int i = 0; i < N_players; ++i) {
			if (Players[i].connected != CONNECT_PLAYING) continue;
			players.push_back(Players[i].callsign);
			ids.push_back(Netgame.players[i].client_id);
			score += Players[i].score;
		}
		auto entry = game_summary(players.size());
		entry["level"] = Current_level_num;
		if (!write_json(out->info, entry)) return 0;

		entry["slot"] = slot;
		entry["type"] = "full_save";
		entry["level_time_seconds"] = f2i(ThisLevelTime);
		add_difficulty(entry);
		entry["total_score"] = score;
		entry["callsigns"] = std::move(players);
		entry["client_ids"] = std::move(ids);
		if (!write_json(out->entry, entry)) return 0;
	} catch (const json::exception &) {
		return 0;
	}
	out->files[0] = { out->history_path, out->entry, slot };
	out->files[1] = { history, out->entry, slot };
	out->files[2] = { out->info_path, out->info, -1 };
	out->files[3] = { info, out->info, -1 };
	return 1;
}

extern "C" int coop_publish_progress(int completed_level, const coop_player_record *records, unsigned playing,
                                     const rewind_memory_buffer *inventory)
{
	const char *root = PHYSFS_getWriteDir();
	char scoped[PATH_MAX];
	if (!root || !state_android_build_coop_sidecar_filename(scoped, sizeof(scoped), ANDROID_SAVE_SET_COOP_PROGRESS))
		return 0;
	try {
		auto entry = game_summary(playing);
		entry["last_completed_level"] = completed_level;
		entry["difficulty"] = Difficulty_level;
		add_difficulty(entry);
		for (unsigned i = 0; i < playing; ++i) {
			entry["players"].push_back(records[i].callsign);
			entry["client_ids"].push_back(records[i].client_id);
		}
		const auto text = entry.dump(2) + "\n";
		const std::string prefix = std::string(root) + "/";
		const auto publish = [&](const std::string &path) {
			const auto gear = path.substr(0, path.rfind('/') + 1) + ANDROID_SAVE_SET_COOP_INVENTORY;
			return checkpoint_file_publish_pair(path.c_str(), text.data(), text.size(),
			                                    gear.c_str(), inventory->data, inventory->size);
		};
		// Only update the recent copy after the mission checkpoint is durable
		return publish(prefix + scoped) && publish(prefix + ANDROID_SAVE_SET_COOP_PROGRESS);
	} catch (const json::exception &) {
		return 0;
	}
}
