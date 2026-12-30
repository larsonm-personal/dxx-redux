// Exercise the same save catalog as the launcher in an isolated native fixture
#include "save_catalog.hpp"

extern "C" {
#include "android_save_meta.h"
#include "android_save_set.h"
}

namespace catalog_fixture
{

using nlohmann::json;

static std::string write_save(const std::string &root, uint8_t game, const char *mission,
                              int slot, uint8_t kind, uint64_t timestamp, int level = 1,
                              bool coop = false, const char *pilot = "Pilot")
{
	char relative[ANDROID_SAVE_META_PATH_LEN];
	require(android_save_set_build_slot_path(relative, sizeof(relative), 1, coop ? "coop" : "single",
	                                         coop ? ANDROID_SAVE_SET_COOP_CALLSIGN : pilot, mission, slot, coop),
	        "build test save path");
	const std::string path = root + (game == ANDROID_SAVE_META_GAME_D1 ? "/d1x-redux/" : "/d2x-redux/") + relative;
	require(PHYSFS_mkdir(path.substr(0, path.rfind('/')).c_str()), "create test save set");
	android_save_meta_write_params params{};
	params.game_id = game;
	params.save_kind = kind;
	params.music_type = 2;
	params.wall_clock_unix_seconds = timestamp;
	params.callsign = pilot;
	params.mission_name = mission;
	params.description = "Saved game";
	params.level_num = level;
	params.level_seconds = 12;
	params.total_seconds = 30;
	auto file = PHYSFS_openWrite(path.c_str());
	require(file && android_save_meta_write_physfs(file, &params) && PHYSFS_close(file), "write test save metadata");
	return path;
}

static void test_choices()
{
	constexpr auto d1 = ANDROID_SAVE_META_GAME_D1;
	constexpr auto d2 = ANDROID_SAVE_META_GAME_D2;
	const char *root = "catalog";
	require(save_catalog::resume_options(root).is_null(), "no options for empty catalog");
	const auto coop = write_save(root, d2, "Coop", 0, ANDROID_SAVE_META_KIND_MANUAL, 501, 1, true);
	write_save(root, d2, "Sentinel", 0, ANDROID_SAVE_META_KIND_MANUAL, 500, 1, false, ANDROID_SAVE_SET_COOP_CALLSIGN);
	const auto mismatch = write_save(root, d1, "Other", 1, ANDROID_SAVE_META_KIND_AUTO_EXIT, 499);
	require(save_catalog::resume_options(root).is_null(), "coop, sentinel and mismatched metadata cannot resume");
	// A mission directory can itself end in a slot extension
	const auto high = write_save(root, d2, "Map.sg2", 7, ANDROID_SAVE_META_KIND_AUTO_PROGRESS, 10, 5);
	write_save(root, d1, "Recent", 7, ANDROID_SAVE_META_KIND_AUTO_PROGRESS, 50, 2);
	const auto minimize = write_save(root, d2, "Last", 9, ANDROID_SAVE_META_KIND_AUTO_MINIMIZE, 100);
	const auto exit = write_save(root, d1, "Last", 8, ANDROID_SAVE_META_KIND_AUTO_EXIT, 100);
	write_save(root, d2, "Last", 6, ANDROID_SAVE_META_KIND_AUTO_ABORT, 100);
	const auto abort = write_save(root, d1, "Last", 6, ANDROID_SAVE_META_KIND_AUTO_ABORT, 100);
	const auto options = save_catalog::resume_options(root);
	require(options.at("latest_overall").at("path") == abort && options.at("last_abort") == options.at("latest_overall"),
	        "equal timestamps use kind then path");
	require(options.at("last_minimize").at("path") == minimize && options.at("last_exit").at("path") == exit,
	        "save types select independently");
	require(options.at("highest_progress").at("path") == high, "level outranks recency for highest progress");

	const auto slots = save_catalog::list_slots(root).at("slots");
	require(slots.size() == 9 && slots[0].at("path") == coop && !slots[0].at("loadable").get<bool>(),
	        "explorer shows coop as unavailable");
	require(slots[2].at("path") == mismatch && slots[2].at("orphan_reason") == "metadata_save_kind_slot_mismatch",
	        "explorer explains slot mismatch");
	require(slots[3].at("save_kind_priority") > slots[4].at("save_kind_priority"),
	        "explorer uses the native priority of tied save kinds");
	require(slots[3].at("path") == abort,
	        "explorer breaks timestamp ties by relative path");
	require(slots[3].at("loadable") && slots[3].at("metadata_backed") && !slots[3].at("has_thumbnail").get<bool>(),
	        "metadata without a thumbnail remains loadable");
}

static void test_legacy_header()
{
	// D1 v8 header with a 100 x 50 RGB preview, between-levels flag and 9-byte mission
	const char *root = "legacy";
	require(PHYSFS_mkdir("legacy/d1x-redux"), "create legacy save directory");
	const auto write_header = [](const char *path, bool include_level) {
		std::string bytes("DGSS");
		bytes.append("\x08\0\0\0", 4);
		bytes.append("Legacy");
		bytes.resize(8 + 20 + 100 * 50 * 3 + 4, '\0');
		bytes.append("descent\0\0", 9);
		if (include_level)
			bytes.append("\x03\0\0\0", 4);
		auto file = PHYSFS_openWrite(path);
		require(file && PHYSFS_writeBytes(file, bytes.data(), bytes.size()) == static_cast<PHYSFS_sint64>(bytes.size()) &&
		            PHYSFS_close(file),
		        "write legacy save header");
	};
	write_header("legacy/d1x-redux/pilot.sg0", true);
	write_header("legacy/d1x-redux/pilot.sg1", false);
	write_header("legacy/d1x-redux/pilot.mg2", true);
	const auto slots = save_catalog::list_slots(root).at("slots");
	require(slots.size() == 3 && save_catalog::resume_options(root).is_null(), "legacy saves are explorer-only");
	for (const auto &slot : slots) {
		if (slot.at("slot") == 0)
			require(slot.at("loadable") && slot.at("level_num") == 3 && slot.at("description") == "Legacy" &&
			            slot.at("mission_name") == "descent" && !slot.at("metadata_backed").get<bool>(),
			        "read a complete legacy header");
		else if (slot.at("slot") == 1)
			require(!slot.at("loadable").get<bool>() && slot.at("orphan_reason") == "legacy_save_header_invalid",
			        "incomplete legacy header is unavailable");
		else
			require(!slot.at("loadable").get<bool>(), "legacy multiplayer save is unavailable");
	}
}

static void test_repair(bool coop)
{
	const char *root = coop ? "repair-coop" : "repair-single";
	const std::string last = std::string(root) + "/d2x-redux/Players/save_sets/" + (coop ? "last_coop.txt" : "last_single.txt");
	const auto save = [&](const char *mission, int time, bool multiplayer) {
		return write_save(root, ANDROID_SAVE_META_GAME_D2, mission, 0, ANDROID_SAVE_META_KIND_MANUAL, time, 1, multiplayer);
	};
	const auto first = save("First", 100, coop);
	const auto other = save("Second", 50, coop);
	save("Ignore", 200, !coop);
	// D2 leaves pair locks behind and co-op keeps history alongside the slots
	const auto sidecar = coop ? first.substr(0, first.rfind('/')) + "/coop_autosave_history.json" : first + ".pair.lock";
	auto file = PHYSFS_openWrite(sidecar.c_str());
	require(file && PHYSFS_close(file), "create save set sidecar");
	file = PHYSFS_openWrite(last.c_str());
	const char value[] = "Pilot\nFirst\n";
	require(file && PHYSFS_writeBytes(file, value, sizeof(value) - 1) == sizeof(value) - 1 && PHYSFS_close(file),
	        "write original save set pointer");
	require(save_catalog::delete_slot(root, first.c_str(), 99, 0).at("reason") == "timestamp_changed" &&
	            save_catalog::delete_slot(root, first.c_str(), 100, 1).at("reason") == "slot_changed" &&
	            PHYSFS_exists(first.c_str()),
	        "stale selections leave the file intact");
	const auto result = save_catalog::delete_slot(root, first.c_str(), 100, 0);
	require(result.at("deleted") && result.at("reason") == "" && !PHYSFS_exists(first.c_str()), "delete selected file");
	require(PHYSFS_exists(sidecar.c_str()), "leave unrelated save set files in place");
	file = PHYSFS_openRead(last.c_str());
	char pointer[128]{};
	require(file && PHYSFS_readBytes(file, pointer, sizeof(pointer) - 1) > 0 && PHYSFS_close(file) &&
	            std::string(pointer) == "Pilot\nSecond\n",
	        coop ? "repair pointer after last cooperative slot" : "repair pointer after last mixed-case single slot");
	require(save_catalog::delete_slot(root, other.c_str(), 50, 0).at("deleted") && !PHYSFS_exists(last.c_str()),
	        "remove pointer after final set of this scope");
}

} // namespace catalog_fixture

static void test_save_catalog()
{
	catalog_fixture::test_choices();
	catalog_fixture::test_legacy_header();
	catalog_fixture::test_repair(false);
	catalog_fixture::test_repair(true);
}
