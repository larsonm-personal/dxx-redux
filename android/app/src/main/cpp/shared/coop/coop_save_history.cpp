// Shared co-op save history for periodic and explicit saves
#include <cstring>
#include <ctime>
#include <nlohmann/json.hpp>

extern "C" {
#include "coop_save_history.h"
#include "coop_save.h"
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
		json entry = { { "mission", Current_mission_filename }, { "level", Current_level_num }, { "timestamp", std::time(nullptr) }, { "num_players", players.size() } };
		if (!write_json(out->info, entry)) return 0;

		entry["slot"] = slot;
		entry["type"] = "full_save";
		entry["level_time_seconds"] = f2i(ThisLevelTime);
		entry["difficulty_changed"] = Difficulty_level_changed ? 1 : 0;
		entry["difficulty_min"] = Difficulty_level_min_seen;
		entry["difficulty_max"] = Difficulty_level_max_seen;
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
