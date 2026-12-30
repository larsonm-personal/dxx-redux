// Fresh public level starts: only ordinary controls may alter the world
#include "input_demo_assets.h"
extern "C" {
void do_weapon_n_item_stuff(void);
void calc_game_time(void);
void GameProcessFrame(void);
void newdemo_write_end(void);
extern PHYSFS_file *outfile;
int input_demo_configure_startup_fp_environment(char *, size_t);
}

// Ordinary control helpers never write pose, velocity or simulation state
static void public_capture_hold(const vms_vector &point, fix braking = 2)
{
	vms_vector delta;
	vm_vec_sub(&delta, &point, &ConsoleObject->pos);
	const auto thrust = [&](const vms_vector &axis) {
		const fix error = vm_vec_dot(&delta, &axis) - vm_vec_dot(&ConsoleObject->mtype.phys_info.velocity, &axis) / braking;
		return error > F1_0 / 4 ? FrameTime : error < -F1_0 / 4 ? -FrameTime
		                                                        : 0;
	};
	Controls.forward_thrust_time = thrust(ConsoleObject->orient.fvec);
	Controls.sideways_thrust_time = thrust(ConsoleObject->orient.rvec);
	Controls.vertical_thrust_time = thrust(ConsoleObject->orient.uvec);
}

static void public_capture_aim(vms_vector point)
{
	vms_vector direction;
	vm_vec_normalized_dir(&direction, &point, &ConsoleObject->pos);
	const auto turn = [&](fix error) { return error > F1_0 / 64 ? FrameTime : error < -F1_0 / 64 ? -FrameTime
		                                                                                         : 0; };
	Controls.heading_time = turn(vm_vec_dot(&direction, &ConsoleObject->orient.rvec) - ConsoleObject->mtype.phys_info.rotvel.y * 2);
	Controls.pitch_time = turn(-vm_vec_dot(&direction, &ConsoleObject->orient.uvec) - ConsoleObject->mtype.phys_info.rotvel.x * 2);
}

static std::vector<vms_vector> public_capture_route_to(int goal)
{
	std::vector<int> parent(Highest_segment_index + 1, -1), queue{ ConsoleObject->segnum };
	const int origin = ConsoleObject->segnum;
	parent[origin] = origin;
	for (size_t q = 0; q < queue.size() && parent[goal] < 0; ++q)
		for (int side = 0; side < 6; ++side) {
			const int seg = queue[q], child = Segments[seg].children[side], wall = Segments[seg].sides[side].wall_num;
			if (child < 0 || parent[child] >= 0) continue;
			if (wall >= 0 && !(Walls[wall].type == WALL_OPEN || Walls[wall].type == WALL_ILLUSION || (Walls[wall].type == WALL_DOOR && !(Walls[wall].flags & WALL_DOOR_LOCKED) && Walls[wall].keys == KEY_NONE))) continue;
			parent[child] = seg;
			queue.push_back(child);
		}
	require(parent[goal] >= 0, "unlocked passage reachable with ordinary controls");
	std::vector<int> path;
	for (int seg = goal; seg != origin; seg = parent[seg]) path.push_back(seg);
	std::reverse(path.begin(), path.end());
	std::vector<vms_vector> waypoints;
	int previous = origin;
	for (int seg : path) {
		vms_vector point;
		for (int side = 0; side < 6; ++side)
			if (Segments[previous].children[side] == seg) {
				compute_center_point_on_side(&point, &Segments[previous], side);
				waypoints.push_back(point);
			}
		compute_segment_center(&point, &Segments[seg]);
		waypoints.push_back(point);
		previous = seg;
	}
	return waypoints;
}

#include "public_loot_replay_fixture.hpp"

#include "public_secondary_replay_fixture.hpp"

#include "public_missile_view_fixture.hpp"

#include "public_modal_replay_fixture.hpp"

#include "public_missile_fault_fixture.hpp"

#include "public_effect_phase_fixture.hpp"

#include "public_fan_fault_fixture.hpp"

#include "public_all_weapons_fixture.hpp"

#include "quick_recording_exit_fixture.hpp"

// Several fixtures keep playing after capture. Release their level and renderer
// only after the final save or replay observation has been recorded
static void close_public_level_replay()
{
	show_menus();
	while (window *wind = window_get_front()) {
		// Closing a game returns to the event loop after unlinking its window
		if (setjmp(LeaveEvents))
			continue;
		if (!window_close(wind))
			break;
	}
	songs_uninit();
	close_game();
	texmerge_close();
	gamedata_close();
	gamefont_close();
	free_text();
	newmenu_free_background();
	free_mission();
	PHYSFSX_removeArchiveContent();
	mouse_close();
	key_close();
	gr_close();
	SDL_Quit();
	PHYSFS_deinit();
}

static void capture_public_level_replay(const char *directory, const char *scenario, bool imported_d1 = false, const char *extra = nullptr, const char *authored_mission = nullptr, int authored_level = 1)
{
	using nlohmann::json;
	require(!imported_d1 || std::strcmp(scenario, "gameplay-view-lifecycle") == 0 || std::strcmp(scenario, "effect-phase") == 0 || std::strcmp(scenario, "fan-observe") == 0 || std::strcmp(scenario, "all-weapons") == 0 || std::strcmp(scenario, "asset-fingerprints") == 0,
	        "imported public startup is scoped to explicit diagnostic fixtures");
#ifdef DXX_BUILD_DESCENT_II
	const char *game_name = "d2";
	const bool d1_shareware = imported_d1;
	const char *archive = imported_d1 ? "/descent.hog" : "/d2demo.hog";
	char mission[8] = "d2demo";
	if (imported_d1) std::strcpy(mission, "descent");
#else
	require(!imported_d1, "imported public startup requires the D2 engine");
	const char *game_name = "d1";
	const bool d1_shareware = true;
	const char *archive = "/descent.hog";
	char mission[] = "";
#endif
	if (authored_mission) {
#ifdef DXX_BUILD_DESCENT_II
		archive = "/descent2.hog";
#endif
		require(extra && std::strcmp(scenario, "authored-save") == 0 && !imported_d1, "explicit authored save startup");
	}
	const std::string hog = std::string(directory) + archive;
	require(PHYSFS_mount(directory, nullptr, 1) && PHYSFS_mount(hog.c_str(), nullptr, 1), "mount pinned public resources");
	if (extra) require(PHYSFS_mount(extra, nullptr, 0), "mount pinned authored mission resources");
	input_demo_assets_note_archive(std::strcmp(game_name, "d1") == 0 || imported_d1 ? "d1_hog" : "d2_hog", hog.c_str());
	const bool screenshots = std::getenv("DXX_PUBLIC_CAPTURE_SCREENSHOTS") != nullptr;
	char error[256] = "";
	char trace_source[] = __FILE__;
	require(input_demo_configure_startup_fp_environment(error, sizeof(error)), error);
#ifndef NDEBUG
	GameArg.DbgShowMemInfo = 1;
#endif
	Game_mode = 0;
	GameArg.SndNoSound = GameArg.SndNoMusic = 1;
	GameArg.SysWindow = GameCfg.WindowMode = 1;
	const bool modal = std::strncmp(scenario, "ordered-modal", 13) == 0;
	const bool secondary = std::strncmp(scenario, "secondary-", 10) == 0;
	const bool all_weapons = std::strncmp(scenario, "all-weapons", 11) == 0;
	const bool fault_probe = all_weapons || std::strcmp(scenario, "fan-transparency") == 0 || std::strcmp(scenario, "fan-observe") == 0 || std::strcmp(scenario, "effect-phase") == 0 || std::strcmp(scenario, "missile-self-splash") == 0 ||
	                         std::strcmp(scenario, "missile-robot") == 0 || std::strcmp(scenario, "mine-blast") == 0;
	GameCfg.AspectX = modal || secondary || fault_probe ? 3 : 4;
	GameCfg.AspectY = modal || secondary || fault_probe ? 4 : 3;
	Game_screen_mode = SM(640, 480);
	digi_select_system(SDLAUDIO_SYSTEM);
#ifdef DXX_BUILD_DESCENT_II
	if (imported_d1) require(d1_in_d2_init_base_resources(1), "select public imported-D1 lifecycle resources");
#endif
	load_text();
	const int sdl_status = SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER);
	if (sdl_status) std::fprintf(stderr, "SDL initialization: %s\n", SDL_GetError());
	require(sdl_status == 0 && gr_init(Game_screen_mode) == 0, "initialize capture window");
	if (screenshots) GameArg.DbgGlReadPixelsOk = 1;
	key_init();
	mouse_init();
	char palette[] = "palette.256";
	gr_use_palette_table(palette);
	gamefont_init();
	gamedata_init();
	texmerge_init(10);
#ifdef DXX_BUILD_DESCENT_II
	// Match desktop startup: level ambience depends on bitmap transparency flags
	d1_in_d2_init_startup_bitmaps();
#endif
	init_game();
	require(std::atexit(close_public_level_replay) == 0, "register public level cleanup");
	new_player_config();
#ifdef DXX_BUILD_DESCENT_II
	guidebot_routing_set_default(GUIDEBOT_ROUTING_ORIGINAL);
	guidebot_routing_set_mode(GUIDEBOT_ROUTING_ORIGINAL);
#endif
	std::string selected_mission = authored_mission ? authored_mission : mission;
	char *const selected_mission_name = authored_mission ? &selected_mission[0] : mission;
	require(load_mission_by_name(selected_mission_name), "select requested fixture mission");
	if (authored_mission) require(authored_level != 0 && authored_level >= Last_secret_level && authored_level <= Last_level, "authored level belongs to descriptor");
	Player_num = 0;
	N_players = 1;
	std::strcpy(Players[0].callsign, "public");
#ifdef DXX_BUILD_DESCENT_II
	if (imported_d1 && (std::strcmp(scenario, "effect-phase") == 0 || std::strcmp(scenario, "fan-observe") == 0)) {
		// Use the same native-written comparison pilot as imported replay
		write_public_d1_comparison_profile();
		require(PlayerCfg.MissileViewEnabled == 0 && std::strcmp(Players[0].callsign, "d1match") == 0,
		        "imported monitor uses the native-read matched D1 presentation profile");
		guidebot_routing_set_default(GUIDEBOT_ROUTING_ORIGINAL);
		guidebot_routing_set_mode(GUIDEBOT_ROUTING_ORIGINAL);
	}
#endif
	Difficulty_level = std::strcmp(scenario, "mine-blast") == 0 || std::strcmp(scenario, "fan-transparency") == 0 ? 0 : 2;
	input_demo_set_skip_level_intro(1);
	const bool door_lifecycle = std::strcmp(scenario, "door-lifecycle") == 0;
	const bool guidebot = std::strcmp(scenario, "guidebot-release") == 0;
	const bool combat = std::strcmp(scenario, "combat") == 0;
	const bool shoot_switch = std::strcmp(scenario, "shoot-switch") == 0;
#ifdef DXX_BUILD_DESCENT_II
	const int level = shoot_switch ? 2 : 1;
#else
	require(!shoot_switch, "shoot-switch capture requires D2");
	const char *mine_level = std::getenv("DXX_PUBLIC_MINE_LEVEL");
	const int level = std::strcmp(scenario, "mine-blast") == 0 ? (mine_level ? std::atoi(mine_level) : 3) : door_lifecycle ? 3
	                                                                                                                       : 1;
	require(level >= 1 && level <= 3, "ordinary authored public D1 level");
#endif
	StartNewGame(authored_mission ? authored_level : level);
	if (!Game_wind) ::game();
	if (authored_mission) {
		require(Current_level_num == authored_level, "loaded requested authored level");
		return;
	}
	if (level == 1) {
		const int initial_player_signature = d1_shareware ? 1 : 0;
		require(ConsoleObject == &Objects[0] && ConsoleObject->signature == initial_player_signature,
		        "shareware level one uses the source game's player signature");
		if (d1_shareware) {
			for (int i = 0; i < Num_effects; ++i)
				require(Effects[i].time_left == Effects[i].vc.frame_time, "D1 effects start with a full frame remaining");
		}
	}
	if (std::strcmp(scenario, "fan-observe") == 0) {
		observe_public_fan_resources(game_name);
		return;
	}
	if (std::strcmp(scenario, "gameplay-view-lifecycle") == 0) {
		test_gameplay_view_lifecycle();
		return;
	}
	if (std::strcmp(scenario, "asset-fingerprints") == 0) {
		test_recording_asset_fingerprints(imported_d1);
		return;
	}
	GameArg.SysInputDemoNoRender = 1;
#ifndef DXX_BUILD_DESCENT_II
	if (std::strcmp(scenario, "exit-boundary") == 0) {
		test_quick_recording_exit_boundary();
		return;
	}
#endif
	newdemo_start_recording(0);
	require(Newdemo_state == ND_STATE_RECORDING && input_demo_recorder_is_active(), "initialize production record callbacks");
	input_demo_recorder_cancel();
	input_demo_recorder_settings settings;
	input_demo_recorder_settings_clear(&settings);
#ifdef DXX_BUILD_DESCENT_II
	settings.game = INPUT_DEMO_GAME_D2;
	settings.player_cfg.guidebot_routing_mode = GUIDEBOT_ROUTING_ORIGINAL;
	settings.mission = imported_d1 ? "descent" : "d2demo";
	settings.player_cfg.has_headlight_active_default = 1;
	settings.player_cfg.headlight_active_default = PlayerCfg.HeadlightActiveDefault;
#else
	settings.game = INPUT_DEMO_GAME_D1;
	settings.mission = "d1";
#endif
	settings.level = level;
	settings.difficulty = Difficulty_level;
	settings.rng_mode = "lcg_state";
	settings.record_per_frame_state = 1;
	settings.has_player_cfg = 1;
	settings.player_cfg.auto_leveling = PlayerCfg.AutoLeveling;
	settings.player_cfg.persistent_debris = PlayerCfg.PersistentDebris;
	settings.player_cfg.no_fire_autoselect = PlayerCfg.NoFireAutoselect;
	settings.player_cfg.cycle_autoselect_only = PlayerCfg.CycleAutoselectOnly;
	settings.player_cfg.select_after_fire = PlayerCfg.SelectAfterFire;
	settings.player_cfg.classic_autoselect_weapon = PlayerCfg.ClassicAutoselectWeapon;
	settings.player_cfg.autoselect_only_once = PlayerCfg.AutoselectOnlyOnce;
	settings.player_cfg.original_homing = PlayerCfg.OriginalHoming;
	settings.player_cfg.primary_order_count = sizeof(PlayerCfg.PrimaryOrder);
	settings.player_cfg.secondary_order_count = sizeof(PlayerCfg.SecondaryOrder);
	std::memcpy(settings.player_cfg.primary_order, PlayerCfg.PrimaryOrder, sizeof(PlayerCfg.PrimaryOrder));
	std::memcpy(settings.player_cfg.secondary_order, PlayerCfg.SecondaryOrder, sizeof(PlayerCfg.SecondaryOrder));
	d_srand(1234);
	d_rand_reset_call_count();
	if (modal || secondary || fault_probe) {
		settings.has_view_projection = 1;
		input_demo_capture_view_projection(&settings.view_projection);
		settings.has_rear_view_baseline = 1;
		input_demo_get_rear_view_state(&settings.rear_view_baseline.active, &settings.rear_view_baseline.leave_mode,
		                               &settings.rear_view_baseline.current_cockpit, &settings.rear_view_baseline.preferred_cockpit);
	}
	require(input_demo_recorder_start(&settings, error, sizeof(error)), error);
	if (all_weapons) {
		capture_public_all_weapons(game_name, settings.mission, std::strcmp(scenario, "all-weapons-bigred") == 0);
		return;
	}
	if (std::strcmp(scenario, "fan-transparency") == 0) {
		capture_public_fan_transparency(game_name, settings.mission);
		return;
	}
	if (std::strcmp(scenario, "effect-phase") == 0) {
		capture_public_effect_phase(game_name, settings.mission, level);
		return;
	}
	if (std::strcmp(scenario, "marker-delete-native") == 0) {
		test_native_modal_recording_off(game_name);
		return;
	}
	if (std::strcmp(scenario, "ordered-modal") == 0 || std::strcmp(scenario, "ordered-modal-tail") == 0) {
		capture_public_modal_frames(game_name, settings.mission, std::strcmp(scenario, "ordered-modal-tail") == 0);
		return;
	}
	if (std::strcmp(scenario, "ordered-dispatch") == 0) {
		capture_public_dispatch_frames(game_name, settings.mission);
		return;
	}
	if (std::strcmp(scenario, "secondary-release-first") == 0 || std::strcmp(scenario, "secondary-mouse-first") == 0) {
		capture_public_secondary_frames(game_name, settings.mission, std::strcmp(scenario, "secondary-mouse-first") == 0);
		return;
	}
	if (std::strcmp(scenario, "loot") == 0) {
		capture_public_loot_frames(game_name, settings.mission, level);
		return;
	}
	if (std::strcmp(scenario, "missile-self-splash") == 0 || std::strcmp(scenario, "missile-robot") == 0 || std::strcmp(scenario, "mine-blast") == 0) {
		capture_public_missile_fault(game_name, settings.mission, scenario);
		return;
	}
	const bool flight = std::strcmp(scenario, "flight") == 0;
	const bool pickup = std::strcmp(scenario, "pickup") == 0;
	require(flight || pickup || shoot_switch || combat || door_lifecycle || guidebot || std::strcmp(scenario, "door") == 0, "known public scenario");
	const int frame_count = flight ? 360 : door_lifecycle ? 900
	                                                      : 600;
	require(input_demo_state_trace_start("capture-observation.jsonl", "record", game_name, settings.mission, level, Difficulty_level, "new_level", frame_count, error, sizeof(error)), error);
	const auto position = [](const vms_vector &p) { return json::array({ p.x, p.y, p.z }); };
	const auto start = ConsoleObject->pos;
	json observations = json::array();
	json screenshot_frames = json::array();
	std::vector<vms_vector> waypoints;
	int target = -1;
	if (!flight) {
		std::vector<int> parent(Highest_segment_index + 1, -1), depth(parent.size(), -1), queue;
		const int origin = ConsoleObject->segnum;
		depth[origin] = 0;
		queue.push_back(origin);
		for (size_t q = 0; q < queue.size(); ++q) {
			const int seg = queue[q];
			for (int side = 0; side < 6; ++side) {
				const int child = Segments[seg].children[side], wall = Segments[seg].sides[side].wall_num;
				if (child < 0 || depth[child] >= 0) continue;
				if (wall >= 0 && !(Walls[wall].type == WALL_OPEN || Walls[wall].type == WALL_ILLUSION || (Walls[wall].type == WALL_DOOR && !(Walls[wall].flags & WALL_DOOR_LOCKED) && Walls[wall].keys == KEY_NONE))) continue;
				parent[child] = seg;
				depth[child] = depth[seg] + 1;
				queue.push_back(child);
			}
		}
		int goal = -1, best = INT_MAX;
		vms_vector destination = {};
		if (guidebot) {
#ifdef DXX_BUILD_DESCENT_II
			require(Buddy_objnum == 28 && Objects[28].id == 33 && Objects[28].segnum == 224 && !Buddy_allowed_to_talk, "authored caged guidebot exists");
			require(Walls[74].segnum == 222 && Walls[74].sidenum == 4 && Walls[74].type == WALL_BLASTABLE && !(Walls[74].flags & WALL_BLASTED), "authored intact cage barrier");
			target = 74;
			goal = 221;
			compute_segment_center(&destination, &Segments[goal]);
#else
			require(false, "guidebot requires D2");
#endif
		} else if (shoot_switch) {
#ifdef DXX_BUILD_DESCENT_II
			require(Num_walls > 154 && Num_triggers > 17 && ConsoleObject->segnum == 217, "expected normal public level-two spawn and authored switch");
			require(Walls[154].segnum == 84 && Walls[154].sidenum == 2 && Walls[154].trigger == 17, "expected authored shoot-switch wall");
			require((Walls[116].flags & WALL_DOOR_LOCKED) && !(Walls[117].flags & WALL_DOOR_LOCKED) && Walls[116].state == WALL_DOOR_CLOSED && Walls[117].state == WALL_DOOR_CLOSED, "authored forward passage locked and both sides closed");
			target = 154;
			goal = 84;
			require(Segments[85].children[4] == 235 && Segments[235].children[5] == 85, "authored doors are the two sides of one passage");
			require(depth[goal] >= 0, "shoot switch reachable without locked doors");
			require(Segment2s[217].s2_flags & S2F_AMBIENT_LAVA, "ordinary level startup propagated authored lava ambience");
			compute_segment_center(&destination, &Segments[goal]);
#endif
		} else if (combat) {
			for (int i = 0; i <= Highest_object_index; ++i)
				if (Objects[i].type == OBJ_ROBOT && depth[Objects[i].segnum] >= 0 && depth[Objects[i].segnum] < best) {
					target = i;
					goal = Objects[i].segnum;
					best = depth[goal];
					destination = Objects[i].pos;
				}
			require(target >= 0, "reachable authentic public combat robot");
			std::printf("COMBAT target=%d id=%d segment=%d depth=%d shields=%d score=%d contains=%d/%d/%d definition=%d/%d/%d/%d\n", target, Objects[target].id, goal, best, Objects[target].shields, Robot_info[Objects[target].id].score_value, Objects[target].contains_type, Objects[target].contains_id, Objects[target].contains_count, Robot_info[Objects[target].id].contains_type, Robot_info[Objects[target].id].contains_id, Robot_info[Objects[target].id].contains_count, Robot_info[Objects[target].id].contains_prob);
		} else if (pickup) {
			for (int i = 0; i <= Highest_object_index; ++i)
				if (Objects[i].type == OBJ_POWERUP && depth[Objects[i].segnum] >= 0 && depth[Objects[i].segnum] < best) {
					target = i;
					goal = Objects[i].segnum;
					best = depth[goal];
					destination = Objects[i].pos;
				}
		} else {
			for (int i = 0; i < Num_walls; ++i)
				if (Walls[i].type == WALL_DOOR && Walls[i].state == WALL_DOOR_CLOSED && !(Walls[i].flags & WALL_DOOR_LOCKED) && Walls[i].keys == KEY_NONE && depth[Walls[i].segnum] >= 0 && depth[Walls[i].segnum] < best) {
					target = i;
					goal = Walls[i].segnum;
					best = depth[goal];
					compute_center_point_on_side(&destination, &Segments[goal], Walls[i].sidenum);
				}
		}
		require(target >= 0, "reachable existing public action target");
		std::vector<int> path;
		for (int seg = goal; seg != origin; seg = parent[seg]) path.push_back(seg);
		std::reverse(path.begin(), path.end());
		int previous = origin;
		for (int seg : path) {
			for (int side = 0; side < 6; ++side)
				if (Segments[previous].children[side] == seg) {
					vms_vector point;
					compute_center_point_on_side(&point, &Segments[previous], side);
					waypoints.push_back(point);
				}
			vms_vector point;
			compute_segment_center(&point, &Segments[seg]);
			waypoints.push_back(point);
			previous = seg;
		}
		waypoints.push_back(destination);
		if (!pickup && !shoot_switch && !combat && !door_lifecycle && !guidebot) {
			const int child = Segments[goal].children[Walls[target].sidenum];
			require(child >= 0, "door has a real neighboring segment");
			compute_segment_center(&destination, &Segments[child]);
			waypoints.push_back(destination);
		}
	}
	size_t waypoint = 0;
	const int target_signature = (pickup || combat) ? Objects[target].signature : -1;
	const int target_id = (pickup || combat) ? Objects[target].id : -1;
	const int target_shields = combat ? Objects[target].shields : 0;
	const int target_score = combat ? Robot_info[target_id].score_value : 0;
	int damage_frame = -1;
	int blast_frame = -1;
	int retirement_frame = -1;
	int action_frame = -1;
	int contact_frames = 0;
	int passage_frame = -1;
	vms_vector switch_center = {};
	if (shoot_switch) compute_center_point_on_side(&switch_center, &Segments[84], 2);
	if (guidebot) compute_center_point_on_side(&switch_center, &Segments[222], 4);
	const auto append_route = [&](int goal) {
		waypoints = public_capture_route_to(goal);
		waypoint = 0;
	};
	int door_stage = 0, blocked_frames = 0, first_wait_frame = -1, door_stage_frame = 0;
	int door_back = -1, door_threat = -1;
	vms_vector door_center = {}, door_clear = {}, door_destination = {};
	json door_events = json::array();
	if (door_lifecycle) {
		auto &wall = Walls[target];
		require(wall.flags & WALL_DOOR_AUTO, "selected authored door closes automatically");
		auto &front = Segments[wall.segnum];
		auto &back = Segments[front.children[wall.sidenum]];
		door_back = back.sides[find_connect_side(&front, &back)].wall_num;
		require(door_back >= 0, "authored automatic door has both wall faces");
		compute_center_point_on_side(&door_center, &front, wall.sidenum);
		compute_segment_center(&door_clear, &front);
		vms_vector normal;
		vm_vec_normalized_dir(&normal, &door_clear, &door_center);
		vm_vec_scale_add(&door_clear, &door_center, &normal, 12 * F1_0);
		compute_segment_center(&door_destination, &back);
		std::printf("DOOR front=%d/%d/%d back=%d/%d/%d size=%d animation=%d frames=%d\n", target, wall.segnum, wall.sidenum, door_back, Walls[door_back].segnum, Walls[door_back].sidenum, ConsoleObject->size, WallAnims[wall.clip_num].play_time, WallAnims[wall.clip_num].num_frames);
	}
	if (door_lifecycle) require(input_demo_door_trace_write(0, "restored", error, sizeof(error)), error);
	for (int frame = 0; frame < frame_count; ++frame) {
		// The shared recorder emits the pre-simulation door probe once per frame
		FrameTime = F1_0 / (flight ? 60 : door_lifecycle ? 20
		                                                 : 30);
		Controls = {};
		if (flight) {
			if (frame < 300) Controls.forward_thrust_time = -FrameTime;
		} else {
			while (waypoint < waypoints.size() && !(guidebot && waypoint + 1 == waypoints.size()) && vm_vec_dist(&ConsoleObject->pos, &waypoints[waypoint]) < (shoot_switch && action_frame >= 0 && waypoint + 1 == waypoints.size() ? F1_0 : 8 * F1_0)) ++waypoint;
			if (waypoint < waypoints.size()) {
				vms_vector delta;
				vm_vec_sub(&delta, &waypoints[waypoint], &ConsoleObject->pos);
				const auto thrust = [&](const vms_vector &axis) {
					const fix error = vm_vec_dot(&delta, &axis) - vm_vec_dot(&ConsoleObject->mtype.phys_info.velocity, &axis) / (waypoint + 1 == waypoints.size() ? 2 : 8);
					return error > F1_0 ? FrameTime : error < -F1_0 ? -FrameTime
					                                                : 0;
				};
				Controls.forward_thrust_time = thrust(ConsoleObject->orient.fvec);
				Controls.sideways_thrust_time = thrust(ConsoleObject->orient.rvec);
				Controls.vertical_thrust_time = thrust(ConsoleObject->orient.uvec);
			}
		}
		if (!pickup && !shoot_switch && !combat && !guidebot && !door_lifecycle && frame < 180) Controls.fire_primary_state = 1;
		if ((shoot_switch || guidebot) && action_frame < 0 && (guidebot ? vm_vec_dist(&ConsoleObject->pos, &switch_center) < 60 * F1_0 : ConsoleObject->segnum == 84)) {
			vms_vector direction;
			vm_vec_normalized_dir(&direction, &switch_center, &ConsoleObject->pos);
			const fix horizontal = vm_vec_dot(&direction, &ConsoleObject->orient.rvec);
			const fix vertical = vm_vec_dot(&direction, &ConsoleObject->orient.uvec);
			const auto turn = [&](fix error) { return error > F1_0 / 64 ? FrameTime : error < -F1_0 / 64 ? -FrameTime
				                                                                                         : 0; };
			Controls.heading_time = turn(horizontal - ConsoleObject->mtype.phys_info.rotvel.y * 2);
			Controls.pitch_time = turn(-vertical - ConsoleObject->mtype.phys_info.rotvel.x * 2);
			if ((!guidebot || Walls[74].hps > 0) && vm_vec_dot(&direction, &ConsoleObject->orient.fvec) > F1_0 * 99 / 100) Controls.fire_primary_state = 1;
		}

		if (combat && action_frame < 0) {
			auto &robot = Objects[target];
			if (vm_vec_dist(&robot.pos, &ConsoleObject->pos) < 120 * F1_0 && object_to_object_visibility(ConsoleObject, &robot, 0)) {
				vms_vector direction;
				vm_vec_normalized_dir(&direction, &robot.pos, &ConsoleObject->pos);
				vms_vector delta;
				vm_vec_sub(&delta, &robot.pos, &ConsoleObject->pos);
				vm_vec_scale_add2(&delta, &direction, -50 * F1_0);
				const auto hold = [&](const vms_vector &axis) {
					const fix error = vm_vec_dot(&delta, &axis) - vm_vec_dot(&ConsoleObject->mtype.phys_info.velocity, &axis) / 2;
					return error > F1_0 ? FrameTime : error < -F1_0 ? -FrameTime
					                                                : 0;
				};
				Controls.forward_thrust_time = hold(ConsoleObject->orient.fvec);
				Controls.sideways_thrust_time = hold(ConsoleObject->orient.rvec);
				Controls.vertical_thrust_time = hold(ConsoleObject->orient.uvec);
				const fix horizontal = vm_vec_dot(&direction, &ConsoleObject->orient.rvec);
				const fix vertical = vm_vec_dot(&direction, &ConsoleObject->orient.uvec);
				const auto turn = [&](fix error) { return error > F1_0 / 64 ? FrameTime : error < -F1_0 / 64 ? -FrameTime
					                                                                                         : 0; };
				Controls.heading_time = turn(horizontal - ConsoleObject->mtype.phys_info.rotvel.y * 2);
				Controls.pitch_time = turn(-vertical - ConsoleObject->mtype.phys_info.rotvel.x * 2);
				if (vm_vec_dot(&direction, &ConsoleObject->orient.fvec) > F1_0 * 98 / 100) Controls.fire_primary_state = 1;
			}
		}
		if (door_lifecycle) {
			if (door_stage || waypoint + 1 >= waypoints.size())
				public_capture_hold(door_stage == 2 || door_stage == 4 ? door_clear : door_stage == 6 ? door_destination
				                                                                                      : door_center);
			public_capture_aim(door_stage == 2 || door_stage == 4 ? door_center : door_destination);
			if (door_stage <= 1) {
				int threat = door_threat;
				if (threat >= 0 && (Objects[threat].type != OBJ_ROBOT || Objects[threat].shields < 0 || !object_to_object_visibility(ConsoleObject, &Objects[threat], 0))) threat = -1;
				fix distance = 160 * F1_0;
				for (int i = 0; threat < 0 && i <= Highest_object_index; ++i)
					if (Objects[i].type == OBJ_ROBOT && Objects[i].shields >= 0 && !(Objects[i].flags & OF_EXPLODING) && vm_vec_dist(&Objects[i].pos, &ConsoleObject->pos) < distance && object_to_object_visibility(ConsoleObject, &Objects[i], 0)) {
						threat = i;
						distance = vm_vec_dist(&Objects[i].pos, &ConsoleObject->pos);
					}
				if (door_threat != threat) std::printf("DOOR threat=%d frame=%d\n", threat, frame);
				door_threat = threat;
				if (threat >= 0) {
					public_capture_aim(Objects[threat].pos);
					vms_vector direction;
					vm_vec_normalized_dir(&direction, &Objects[threat].pos, &ConsoleObject->pos);
					if (vm_vec_dot(&direction, &ConsoleObject->orient.fvec) > F1_0 * 98 / 100) {
						Controls.fire_primary_state = 1;
					}
				}
			}
		}
		if (combat && action_frame >= 0) Controls = {};
		const auto previous_position = ConsoleObject->pos;
		do_weapon_n_item_stuff();
		calc_game_time();
		GameProcessFrame();
		require(render_update_main_view_objects(), "capture gameplay view state");
		if (flight && frame > 30 && frame < 300 && vm_vec_dist(&previous_position, &ConsoleObject->pos) < F1_0 / 100) ++contact_frames;
		if (!flight && !shoot_switch && !combat && !guidebot && action_frame < 0 && (pickup ? Objects[target].type != OBJ_POWERUP || Objects[target].signature != target_signature : Walls[target].state == WALL_DOOR_OPENING || Walls[target].state == WALL_DOOR_WAITING)) action_frame = frame;
		if (shoot_switch && action_frame < 0 && !(Walls[116].flags & WALL_DOOR_LOCKED) && !(Walls[117].flags & WALL_DOOR_LOCKED)) {
			action_frame = frame;
			append_route(Walls[116].segnum);
			vms_vector point;
			compute_center_point_on_side(&point, &Segments[Walls[116].segnum], Walls[116].sidenum);
			waypoints.push_back(point);
			compute_segment_center(&point, &Segments[Walls[117].segnum]);
			waypoints.push_back(point);
		}
		if (shoot_switch && action_frame >= 0 && ConsoleObject->segnum == Walls[117].segnum && passage_frame < 0) passage_frame = frame;

#ifdef DXX_BUILD_DESCENT_II
		if (guidebot) {
			const json observation = { { "type", "guidebot_observation" }, { "version", 1 }, { "f", frame }, { "Buddy_objnum", Buddy_objnum }, { "Buddy_allowed_to_talk", Buddy_allowed_to_talk }, { "Escort_goal_object", Escort_goal_object }, { "Escort_special_goal", Escort_special_goal }, { "Escort_goal_index", Escort_goal_index } };
			require(input_demo_state_trace_write_json(observation.dump().c_str(), error, sizeof(error)), error);
			if (damage_frame < 0 && Walls[74].hps < 100 * F1_0) damage_frame = frame;
			if (blast_frame < 0 && (Walls[74].flags & WALL_BLASTED) && (Walls[75].flags & WALL_BLASTED)) blast_frame = frame;
			if (action_frame < 0 && Buddy_allowed_to_talk && (Walls[74].flags & WALL_BLASTED) && (Walls[75].flags & WALL_BLASTED)) action_frame = frame;
			if (blast_frame >= 0 && passage_frame < 0 && Objects[28].segnum != 224) passage_frame = frame;
			if (frame % 30 == 0) std::printf("GUIDEBOT frame=%d seg=%d waypoints=%zu/%zu barrier=%d/%d talk=%d bot_seg=%d\n", frame, ConsoleObject->segnum, waypoint, waypoints.size(), Walls[74].hps, Walls[74].flags, Buddy_allowed_to_talk, Objects[28].segnum);
			if (screenshots && (frame % 30 == 0 || frame == damage_frame || frame == blast_frame || frame == action_frame || frame == passage_frame || (action_frame >= 0 && passage_frame >= 0 && frame == (std::max) (passage_frame, action_frame) + 30))) {
				GameArg.SysInputDemoNoRender = 0;
				game_render_frame_mono(1);
				screenshot_frames.push_back(frame);
				save_screen_shot(1);
				GameArg.SysInputDemoNoRender = 1;
			}
		}
#endif
		if (combat) {
			if (frame % 30 == 0) std::printf("COMBAT frame=%d segment=%d target_segment=%d waypoints=%zu/%zu shields=%d score=%d fire=%d\n", frame, ConsoleObject->segnum, Objects[target].segnum, waypoint, waypoints.size(), Objects[target].shields, Players[0].score, Controls.fire_primary_state);
			if (damage_frame < 0 && Objects[target].shields < target_shields) damage_frame = frame;
			if (action_frame < 0 && Objects[target].shields < 0 && Players[0].score >= target_score) action_frame = frame;
			if (retirement_frame < 0 && (Objects[target].type != OBJ_ROBOT || Objects[target].signature != target_signature)) retirement_frame = frame;
			if (screenshots) {
				GameArg.SysInputDemoNoRender = 0;
				game_render_frame_mono(1);
				if (frame % 30 == 0 || frame == damage_frame || frame == action_frame) {
					screenshot_frames.push_back(frame);
					save_screen_shot(1);
				}
				GameArg.SysInputDemoNoRender = 1;
			}
		}
		if (door_lifecycle) {
			const auto &wall = Walls[target];
			require(Players[Player_num].shields >= 0, "door capture player survived ordinary combat");
			if (frame % 40 == 0) {
				std::printf("DOOR tick=%d state=%d/%d stage=%d position=%d/%d/%d segment=%d shields=%d\n", frame, wall.state, Walls[door_back].state, door_stage, ConsoleObject->pos.x, ConsoleObject->pos.y, ConsoleObject->pos.z, ConsoleObject->segnum, Players[0].shields);
			}
			const bool poke = (ConsoleObject->segnum == wall.segnum && (get_seg_masks(&ConsoleObject->pos, wall.segnum, ConsoleObject->size, trace_source, __LINE__).sidemask & (1 << wall.sidenum))) || (ConsoleObject->segnum == Walls[door_back].segnum && (get_seg_masks(&ConsoleObject->pos, Walls[door_back].segnum, ConsoleObject->size, trace_source, __LINE__).sidemask & (1 << Walls[door_back].sidenum)));
			if (first_wait_frame < 0 && wall.state == WALL_DOOR_WAITING) first_wait_frame = frame;
			if (door_stage == 0 && poke && wall.flags & WALL_DOOR_OPENED) door_stage = 1;
			if (door_stage == 1) {
				if (poke && first_wait_frame >= 0 && frame > first_wait_frame + 100) ++blocked_frames;
				if (blocked_frames >= 20) door_stage = 2;
			} else if (door_stage == 2 && !poke && wall.state == WALL_DOOR_CLOSING) {
#ifdef DXX_BUILD_DESCENT_II
				door_stage = 3;
#else
				door_stage = 4;
#endif
			} else if (door_stage == 3 && poke && wall.state == WALL_DOOR_OPENING) door_stage = 4;
			else if (door_stage == 4 && wall.state == WALL_DOOR_CLOSED) door_stage = 5;
			else if (door_stage == 5 && wall.state == WALL_DOOR_OPENING) door_stage = 6;
			else if (door_stage == 6 && ConsoleObject->segnum == Walls[door_back].segnum && !poke) door_stage = 7;
			if (door_events.empty() || door_events.back()["stage"] != door_stage) {
				door_events.push_back({ { "f", frame }, { "stage", door_stage } });
				door_stage_frame = frame;
				std::printf("DOOR stage=%d frame=%d state=%d/%d poke=%d distance=%d shields=%d\n", door_stage, frame, wall.state, Walls[door_back].state, poke, vm_vec_dist(&ConsoleObject->pos, &door_center), Players[0].shields);
			}
			require(frame - door_stage_frame < 450, "bounded door lifecycle step made no progress");
			if (screenshots) {
				GameArg.SysInputDemoNoRender = 0;
				game_render_frame_mono(1);
				if (frame % 20 == 0 || frame == door_stage_frame) {
					screenshot_frames.push_back(frame);
					save_screen_shot(1);
				}
				GameArg.SysInputDemoNoRender = 1;
			}
		}
		json doors = json::array();
		for (int i = 0; i < Num_walls; ++i)
			if (Walls[i].type == WALL_DOOR) doors.push_back({ i, Walls[i].state });
		observations.push_back({ { "f", frame }, { "position", position(ConsoleObject->pos) }, { "segment", int(ConsoleObject->segnum) }, { "energy", int(Players[0].energy) }, { "shields", int(Players[0].shields) }, { "doors", doors }, { "target_shields", combat ? int(Objects[target].shields) : 0 }, { "score", int(Players[0].score) } });
		if (guidebot ? passage_frame >= 0 && action_frame >= 0 && frame >= (std::max) (passage_frame, action_frame) + 30 : door_lifecycle ? door_stage == 7
		                                                                                                               : shoot_switch     ? passage_frame >= 0
		                                                                                                               : combat           ? retirement_frame >= 0
		                                                                                                                                  : action_frame >= 0 && frame >= action_frame + (pickup ? 30 : 60)) break;
	}
	require(!door_lifecycle || door_stage == 7, "ordinary controls completed obstruction, clearance, close, reopen and traversal");
	require(!shoot_switch || ((Walls[116].flags & WALL_DOOR_OPENED) && (Walls[117].flags & WALL_DOOR_OPENED)), "both passage doors are open at the traversal boundary");
	require(!shoot_switch || passage_frame >= 0, "ordinary controls traversed unlocked target passage");
	require(flight || action_frame >= 0, "ordinary controls reached a real pickup or opened the selected door");
	if (door_lifecycle) require(input_demo_door_trace_write(observations.size(), "terminal", error, sizeof(error)), error);
	input_demo_result result;
	input_demo_capture_current_result(&result);
	require(input_demo_record_finish_input_tail(error, sizeof(error)), "finalize ordered input tail");
	require(input_demo_recorder_flush_with_result("capture.dximdemo", &result, error, sizeof(error)), error);
	input_demo_state_trace_stop();
	newdemo_write_end();
	require(PHYSFS_close(outfile), "close classic callback sink");
	outfile = nullptr;
	Newdemo_state = ND_STATE_NORMAL;
	json report = { { "game", game_name }, { "scenario", scenario }, { "start", position(start) }, { "target", target }, { "target_id", target_id }, { "target_signature", target_signature }, { "action_frame", action_frame }, { "damage_frame", damage_frame }, { "blast_frame", blast_frame }, { "retirement_frame", retirement_frame }, { "target_shields", target_shields }, { "target_score", target_score }, { "passage_frame", passage_frame }, { "wall_contact_frames", contact_frames }, { "waypoints_reached", waypoint }, { "waypoints_total", waypoints.size() }, { "observations", observations }, { "screenshot_frames", screenshot_frames }, { "door_back", door_back }, { "door_events", door_events } };
	const auto text = report.dump(2) + "\n";
	write_fixture("capture.json", bytes(text.begin(), text.end()));
	std::puts("PASS: public level-start capture");
}
