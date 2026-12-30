#ifndef DXX_LEVEL_REPORT_HPP
#define DXX_LEVEL_REPORT_HPP

#include <string>
#include <nlohmann/json.hpp>

extern "C" {
#include "gamesave.h"
#include "object.h"
}

namespace level_report
{

struct LevelObjectCounts {
	int player_starts = 0;
	int coop_starts = 0;
	int robots = 0;
	int hostages = 0;
	int powerups = 0;
	int reactors = 0;
};

inline LevelObjectCounts count_level_objects()
{
	LevelObjectCounts counts;

	for (int objnum = 0; objnum <= Highest_object_index; ++objnum) {
		const object *obj = &Objects[objnum];
		if (obj->flags & OF_SHOULD_BE_DEAD)
			continue;
		switch (obj->type) {
			case OBJ_PLAYER:
			case OBJ_GHOST: ++counts.player_starts; break;
			case OBJ_COOP: ++counts.coop_starts; break;
			case OBJ_ROBOT: ++counts.robots; break;
			case OBJ_HOSTAGE: ++counts.hostages; break;
			case OBJ_POWERUP: ++counts.powerups; break;
			case OBJ_CNTRLCEN: ++counts.reactors; break;
		}
	}
	return counts;
}

// Co-op uses the first player-like object and every subsequent co-op start.
// The spawn diagnostic mirrors gameseq_init_network_players, including objects
// pending removal. The live worker omits those objects from its report
inline int count_coop_starts(int ignored_flags)
{
	int starts = 0;
	for (int objnum = 0; objnum <= Highest_object_index; ++objnum) {
		const object &obj = Objects[objnum];
		if (obj.flags & ignored_flags)
			continue;
		if (obj.type == OBJ_COOP || (starts == 0 && (obj.type == OBJ_PLAYER || obj.type == OBJ_GHOST)))
			++starts;
	}
	return starts;
}

struct CoopStartRange {
	int min = 0;
	int max = 0;

	void add(int value)
	{
		if (value <= 0)
			return;
		if (!min || value < min)
			min = value;
		if (value > max)
			max = value;
	}

	std::string text() const
	{
		if (!min)
			return {};
		if (min == max)
			return std::to_string(min);
		return std::to_string(min) + "-" + std::to_string(max);
	}
};

inline nlohmann::ordered_json data_warnings()
{
	auto warnings = nlohmann::ordered_json::array();
	char warning[128];
	for (int index = 0; index < gamesave_level_data_warning_count(); ++index)
		if (gamesave_level_data_warning_text(index, warning, sizeof(warning)))
			warnings.push_back(warning);
	return warnings;
}

} // namespace level_report

#endif
