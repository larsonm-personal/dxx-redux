// Exercise the same save catalog as the launcher in an isolated native fixture
#include "save_catalog.hpp"
#include <unistd.h>

extern "C" {
#include "android_save_format.h"
#include "android_save_meta.h"
#include "android_save_set.h"
#include "coop/coop_recovery.h"
#include "coop/coop_save_history.h"
#include "gameseq.h"
#include "mission.h"
#include "multi.h"
}

namespace catalog_fixture
{

using nlohmann::json;

enum class Header { Normal,
	                Swapped,
	                Truncated };

static void write_header(PHYSFS_File *file, uint32_t version, const char *mission, Header layout = Header::Normal)
{
	// Both engines store an RGB thumbnail and a between-levels flag before the mission
	std::string bytes("DGSS");
	const auto append = [&](uint32_t value) {
		if (layout == Header::Swapped)
			value = __builtin_bswap32(value);
		bytes.append(reinterpret_cast<const char *>(&value), sizeof(value));
	};
	append(version);
	bytes.append("Save");
	constexpr size_t mission_offset = 8 + 20 + 100 * 50 * 3 + 4;
	bytes.resize(mission_offset, '\0');
	bytes.append(mission);
	bytes.resize(mission_offset + 9, '\0');
	if (layout != Header::Truncated)
		append(3);
	require(file && PHYSFS_writeBytes(file, bytes.data(), bytes.size()) == static_cast<PHYSFS_sint64>(bytes.size()),
	        "write test save header");
}

static std::string write_save(const std::string &root, uint8_t game, const char *mission,
                              int slot, uint8_t kind, uint64_t timestamp, int level = 1,
                              bool coop = false, const char *pilot = "Pilot", uint32_t version = 0)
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
	if (!version)
		version = game == ANDROID_SAVE_META_GAME_D1 ? ANDROID_D1_SAVE_VERSION : ANDROID_D2_SAVE_VERSION;
	write_header(file, version, mission);
	require(android_save_meta_write_physfs(file, &params) && PHYSFS_close(file), "write test save metadata");
	return path;
}

static void test_last_save_set()
{
	char path[128], text[128];
	GameArg.SysUsePlayersDir = 1;
	std::strcpy(Players[Player_num].callsign, "Pilot");
	require(!state_android_capture_last_save_set(path, sizeof(path), text, 5),
	        "a truncated save set pointer cannot be published");
	require(state_android_capture_last_save_set(path, sizeof(path), text, sizeof(text)) &&
	            std::string(path) == "Players/save_sets/last_single.txt" && std::string(text) == "Pilot\ndefault\n",
	        "a checkpoint with no mission filename uses the default save set");
	GameArg.SysUsePlayersDir = 0;
	Game_mode = GM_MULTI_COOP;
	require(state_android_capture_last_save_set(path, sizeof(path), text, sizeof(text)) &&
	            std::string(path) == "save_sets/last_coop.txt" && std::string(text) == "Pilot\ndefault\n",
	        "checkpoint uses the active scope and save root");
	Game_mode = 0;
}

static void start_coop(const json &choice)
{
	coop_disarm_auto_restore();
	const auto text = choice.dump();
	const char *path = "coop_restore_slot.txt";
	auto file = PHYSFS_openWrite(path);
	require(file && PHYSFS_writeBytes(file, text.data(), text.size()) == static_cast<PHYSFS_sint64>(text.size()) &&
	            PHYSFS_close(file),
	        "write the launcher restore choice");
	coop_arm_auto_restore();
	require(!PHYSFS_exists(path), "consume each launcher choice once");
}

static void test_coop_history()
{
	const char *name = "coop_autosave_history.json";
	const auto old = R"([{"mission":"Earlier","slot":5},{"mission":"Mine","slot":6},
	                      {"mission":"mine","slot":6},{"slot":5,"mission":"Mine"},{"slot":7}])";
	auto *file = PHYSFS_openWrite(name);
	require(file && PHYSFS_writeBytes(file, old, strlen(old)) == static_cast<PHYSFS_sint64>(strlen(old)) &&
	            PHYSFS_close(file),
	        "prepare recent games in a different field order");
	coop_autosave_history history{};
	require(coop_capture_autosave_history(5, &history), "capture a rotating save");
	require(state_checkpoint_publish_attachments(history.files, COOP_AUTOSAVE_FILE_COUNT), "publish the captured history");
	char text[4096]{};
	file = PHYSFS_openRead(name);
	require(file && PHYSFS_readBytes(file, text, sizeof(text) - 1) > 0 && PHYSFS_close(file), "read merged game history");
	const auto games = json::parse(text);
	require(games.size() == 3 && games[0].at("slot") == 5 && games[0].at("mission") == "Mine" &&
	            games[1].at("mission") == "Earlier" && games[2].at("slot") == 6,
	        "slot reuse replaces only the same mission in the recent list");
	require(games[0].at("num_players") == 2 && games[0].at("total_score") == 8800 &&
	            games[0].at("callsigns") == json::array({ "Pilot", "Wing" }),
	        "autosave history matches the playing roster");
	file = PHYSFS_openRead("coop_autosave_info.json");
	memset(text, 0, sizeof(text));
	require(file && PHYSFS_readBytes(file, text, sizeof(text) - 1) > 0 && PHYSFS_close(file) &&
	            json::parse(text).at("num_players") == 2,
	        "summary and history agree on the playing roster");
}

static void test_coop_progress()
{
	Mission mission{};
	char name[] = "Mine";
	mission.filename = name;
	Current_mission = &mission;
	Current_level_num = 3;
	Player_num = Multi_master_playernum = 0;
	N_players = 3;
	Game_mode = GM_MULTI_COOP; // Exercise the host side without a live transport
	auto &host = Players[0];
	host.connected = CONNECT_PLAYING;
	std::strcpy(host.callsign, "Pilot");
	host.score = 7200;
	host.energy = 130 * F1_0;
	host.shields = 125 * F1_0;
	Players[1].connected = CONNECT_PLAYING;
	std::strcpy(Players[1].callsign, "Wing");
	Players[1].score = 1600;
	Players[2].connected = CONNECT_DISCONNECTED;
	test_coop_history();
	coop_save_level_progress(0);
	coop_save_level_progress(-1);
	coop_save_level_progress(1);
	require(!PHYSFS_exists("coop_progress_inventory.bin"), "skip fresh starts, secret returns and non-adjacent levels");
	coop_save_level_progress(2);
	require(PHYSFS_exists("coop_progress_inventory.bin"), "save the host's completed level inventory");
	host.score = host.energy = host.shields = 0;
	N_players = 1;
	Players[1].connected = CONNECT_DISCONNECTED;
	auto read_progress = [](const char *path) {
		auto file = PHYSFS_openRead(path);
		char text[2048]{};
		require(file && PHYSFS_readBytes(file, text, sizeof(text) - 1) > 0 && PHYSFS_close(file), "read saved progress");
		return json::parse(text);
	};
	const auto progress = read_progress("coop_progress.json");
	require(progress.at("last_completed_level") == 2 && progress.at("num_players") == 2 &&
	            progress.at("players") == json::array({ "Pilot", "Wing" }),
	        "the level-three roster carries progress from level two");

	// A failed inventory write must leave both the mission and recent copies at level two
	char scoped[PATH_MAX], inventory[PATH_MAX];
	require(state_android_build_coop_sidecar_filename(scoped, sizeof(scoped), "coop_progress.json") &&
	            state_android_build_coop_sidecar_filename(inventory, sizeof(inventory), "coop_progress_inventory.bin"),
	        "find the mission checkpoint");
	const auto stage = std::string(inventory) + ".checkpoint.stage";
	require(PHYSFS_mkdir(stage.c_str()), "block the inventory staging path");
	Current_level_num = 4;
	coop_save_level_progress(3);
	require(PHYSFS_delete(stage.c_str()), "unblock the inventory staging path");
	require(read_progress(scoped) == progress && read_progress("coop_progress.json") == progress,
	        "do not advance progress without the inventory");
	Current_level_num = 2;
	json choice = { { "kind", "progress" }, { "mission", name }, { "last_completed_level", 2 }, { "timestamp", progress.at("timestamp") } };

	// An unrelated pending restore must survive rejection of this level's inventory
	coop_recovery_item item{};
	item.id = 42;
	item.world_level = 2;
	item.state = COOP_RECOVERY_CREDIT;
	std::strcpy(item.callsign, "Wing");
	require(coop_recovery_set_pending(&item, 1), "stage another restore's gear");
	start_coop(choice);
	require(!host.score, "progress cannot resume on the completed level");
	require(coop_recovery_apply_pending() && coop_recovery_count() == 1 && coop_recovery_data()[0].id == 42,
	        "rejected progress leaves pending gear alone");

	Current_level_num = 3;
	const auto hidden = std::string(inventory) + ".hidden";
	require(!std::rename(inventory, hidden.c_str()), "temporarily hide this mission's inventory");
	start_coop(choice);
	require(!host.score, "never pair mission progress with an unrelated root inventory");
	const auto hidden_progress = std::string(scoped) + ".hidden";
	require(!std::rename(scoped, hidden_progress.c_str()), "hide the mission progress as well");
	start_coop(choice);
	require(host.score == 7200, "a complete recent pair remains usable when the mission copy is missing");
	coop_clear_absent_players();
	host.score = host.energy = host.shields = 0;
	require(!std::rename(hidden_progress.c_str(), scoped) && !std::rename(hidden.c_str(), inventory),
	        "restore both mission files");
	start_coop({ { "kind", "fresh" } });
	require(!host.score, "fresh starts must skip the matching inventory");
	auto stale = choice;
	stale["timestamp"] = 1;
	start_coop(stale);
	require(!host.score, "a newer checkpoint cannot silently replace the chosen one");
	auto other = choice;
	other["mission"] = "Other";
	start_coop(other);
	require(!host.score, "only restore the selected mission");
	std::strcpy(host.callsign, "Other");
	require(coop_recovery_set_pending(&item, 1), "stage pending items before host validation");
	start_coop(choice);
	require(coop_recovery_apply_pending() && coop_recovery_data()[0].id == 42,
	        "rejected host leaves pending gear alone");
	require(!host.score && coop_recovery_count() == 1, "only restore the selected host");
	std::strcpy(host.callsign, "Pilot");
	start_coop(choice);
	require(host.score == 7200 && host.last_score == 7200, "preserve the next level's score baseline");
	require(host.energy == 130 * F1_0 && host.shields == 125 * F1_0 && !coop_auto_restore_pending(),
	        "apply the live host's inventory at the next level");
	const auto *wing = coop_find_absent_player("Wing", "");
	require(wing && wing->score == 1600, "retain the other player's progress for rejoin");
	coop_clear_absent_players();
	host.score++;
	coop_arm_auto_restore();
	require(host.score == 7201, "progress cannot replace later gameplay");
	Game_mode = 0;
	Current_mission = nullptr;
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
	require(save_catalog::resume_options(root).empty(), "coop, sentinel and mismatched metadata cannot resume");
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

static void test_game_data()
{
	const char *root = "available";
	const auto d1 = write_save(root, ANDROID_SAVE_META_GAME_D1, "", 8, ANDROID_SAVE_META_KIND_AUTO_EXIT, 10);
	const auto d2 = write_save(root, ANDROID_SAVE_META_GAME_D2, "d2", 8, ANDROID_SAVE_META_KIND_AUTO_EXIT, 20);
	const auto imported = write_save(root, ANDROID_SAVE_META_GAME_D2, "descent", 8, ANDROID_SAVE_META_KIND_AUTO_EXIT,
	                                 30, 1, false, "Pilot", ANDROID_D1_IN_D2_SAVE_VERSION);
	const auto check = [&](save_catalog::GameData games, const std::string &expected) {
		const auto options = save_catalog::resume_options(root, games);
		require(options.is_object(), "even an unavailable save can be managed in Save Explorer");
		if (expected.empty())
			require(options.empty(), "no launch choices without matching game data");
		else
			require(options.at("latest_overall").at("path") == expected && options.at("last_exit").at("path") == expected,
			        "pick the newest available save in each category");
		const auto slots = save_catalog::list_slots(root, games).at("slots");
		require(slots.size() == 3, "show all saves regardless of the active file set");
		for (const auto &slot : slots)
			require(!slot.at("orphan").get<bool>() && slot.at("loadable") == (slot.at("path") == expected),
			        "an unavailable game disables loading without orphaning its saves");
	};
	check({ true, false, false }, d1);
	check({ false, true, false }, d2);
	check({ false, false, true }, imported);
	check({ false, false, false }, "");
}

static void test_headers()
{
	const char *root = "headers";
	const auto old = write_save(root, ANDROID_SAVE_META_GAME_D1, "Old", 0, ANDROID_SAVE_META_KIND_MANUAL, 900,
	                            1, false, "Pilot", ANDROID_D1_SAVE_VERSION - 1);
	require(save_catalog::resume_options(root).empty(), "an obsolete save cannot resume even with current metadata");
	const auto slot = save_catalog::list_slots(root).at("slots").at(0);
	require(slot.at("path") == old && slot.at("metadata_backed") && !slot.at("loadable").get<bool>() &&
	            slot.at("orphan_reason") == "incompatible_save_version",
	        "explain an obsolete save with metadata");

	require(PHYSFS_mkdir("preview/d1x-redux") && PHYSFS_mkdir("preview/d2x-redux"), "create save directories");
	const auto check = [](const char *path, uint32_t version, const char *mission, bool expected,
	                      Header layout = Header::Normal) {
		const char *root = "preview";
		auto file = PHYSFS_openWrite(path);
		write_header(file, version, mission, layout);
		require(PHYSFS_close(file), "close test save");
		const auto slots = save_catalog::list_slots(root).at("slots");
		require(slots.size() == 1 && save_catalog::resume_options(root).empty(), "saves without metadata are explorer-only");
		const auto &slot = slots.at(0);
		require(slot.at("loadable") == expected && !slot.at("metadata_backed").get<bool>(), path);
		if (expected)
			require(slot.at("level_num") == 3 && slot.at("description") == "Save" && slot.at("mission_name") == mission,
			        "read a complete save header");
		else
			require(!slot.at("orphan_reason").get<std::string>().empty(), "unavailable slots have a reason");
		require(PHYSFS_delete(path), "remove test save");
	};
	check("preview/d1x-redux/pilot.sg0", ANDROID_D1_SAVE_VERSION, "", true);
	check("preview/d1x-redux/pilot.sg1", ANDROID_D1_SAVE_VERSION, "descent", false, Header::Truncated);
	check("preview/d1x-redux/pilot.mg2", ANDROID_D1_SAVE_VERSION, "descent", false);
	check("preview/d1x-redux/pilot.sg3", 8, "descent", false);
	check("preview/d2x-redux/pilot.sg0", ANDROID_D2_SAVE_VERSION, "d2", true, Header::Swapped);
	check("preview/d2x-redux/pilot.sg1", ANDROID_D1_IN_D2_SAVE_VERSION, "descent", true);
	check("preview/d2x-redux/pilot.sg2", ANDROID_D1_SAVE_VERSION, "descent", false);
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
	catalog_fixture::test_last_save_set();
	catalog_fixture::test_choices();
	catalog_fixture::test_headers();
	catalog_fixture::test_game_data();
	catalog_fixture::test_repair(false);
	catalog_fixture::test_repair(true);
	char path[PATH_MAX];
	require(getcwd(path, sizeof(path)) && PHYSFS_setWriteDir(path), "use the absolute checkpoint root");
	catalog_fixture::test_coop_progress();
	require(PHYSFS_setWriteDir("."), "restore the fixture write directory");
}
