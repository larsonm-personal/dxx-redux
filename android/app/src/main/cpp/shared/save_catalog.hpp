#pragma once

#include <cstdint>
#include <nlohmann/json.hpp>

namespace save_catalog
{

// Availability in the active file set. The D2 engine can load either game's content
struct GameData {
	bool d1 = true;
	bool d2 = true;
	bool d1_in_d2 = true;
};

// Null means there are no files. An empty object still allows browsing the catalog
nlohmann::json resume_options(const char *files_dir, GameData games = {});
nlohmann::json list_slots(const char *files_dir, GameData games = {});
nlohmann::json delete_slot(const char *files_dir, const char *path,
                           int64_t expected_timestamp, int expected_slot);

} // namespace save_catalog
