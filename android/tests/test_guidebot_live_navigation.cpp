#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <nlohmann/json.hpp>

#include "guidebot_route_certifier.h"
#ifdef DXX_XL_RUNTIME
#include "speed_boost.h"
#include "spawn_points.h"
extern "C" int xl_navigation_contact_fixture(int destination);
#endif

extern "C" {
#include "inferno.h"
#include "ai.h"
#include "escort.h"
#include "fuelcen.h"
#include "game.h"
#include "fvi.h"
#include "gameseg.h"
#include "gameseq.h"
#include "guidebot_extensions.h"
#include "guidebot_route_internal.h"
#include "guidebot_goal_message.h"
#include "guidebot_goal_search.h"
#include "key.h"
#include "maths.h"
#include "mission.h"
#include "physics.h"
#include "powerup.h"
#include "robot.h"
#include "route_collision.h"
#include "secretarea.h"
#include "switch.h"
#include "wall.h"
#include "cntrlcen.h"
#include "textures.h"
extern void escort_create_path_to_goal(object *objp);
extern fix64 Buddy_last_seen_player, Buddy_last_player_path_created;
extern int time_to_visit_player(object *objp, ai_local *ailp, ai_static *aip);
extern int Buddy_messages_suppressed;
extern void GameProcessFrame(void);
extern int is_door_free(segment *seg, int side);
}

static nlohmann::ordered_json Results;
static bool Passed = true;

static void check(const char *name, bool passed)
{
	Results[name] = passed;
	Passed = Passed && passed;
	std::fprintf(stderr, "ESCORT-TEST %s %s\n", passed ? "PASS" : "FAIL", name);
}

static int write_navigation_results(const char *output)
{
	Results["passed"] = Passed;
	std::ofstream file(output);
	file << Results.dump(2) << '\n';
	return file.good() && Passed ? 0 : 1;
}

static void place(object *objp, int segment)
{
	compute_segment_center(&objp->pos, &Segments[segment]);
	obj_relink(objp - Objects, segment);
	vm_vec_zero(&objp->mtype.phys_info.velocity);
	vm_vec_zero(&objp->mtype.phys_info.thrust);
	vm_vec_zero(&objp->mtype.phys_info.rotvel);
}

// Exercise actual path-end control flow with a retained strategic goal
static void endpoint_isolation(object *bot)
{
	const int id = bot->id;
	const object saved = *bot;
	const ai_local saved_local = Ai_local_info[bot - Objects];
	for (int companion = 0; companion <= 2; ++companion) {
		const int old_companion = Robot_info[id].companion;
		Robot_info[id].companion = companion != 0;
		object baseline = {};
		ai_local baseline_local = {};
		for (int active = 0; active <= 1; ++active) {
			*bot = saved;
			Ai_local_info[bot - Objects] = saved_local;
			auto &ai = bot->ctype.ai_info;
			auto &local = Ai_local_info[bot - Objects];
			local.mode = companion == 2 ? AIM_GOTO_OBJECT : AIM_GOTO_PLAYER;
			ai.behavior = AIB_NORMAL;
			ai.hide_index = 0;
			ai.path_length = 3;
			ai.cur_path_index = 2;
			ai.PATH_DIR = 1;
			for (int i = 0; i < 3; ++i) {
				Point_segs[i].segnum = bot->segnum;
				Point_segs[i].point = bot->pos;
				Point_segs[i].point.x += (i - 2) * 10 * F1_0;
			}
			Point_segs_free_ptr = Point_segs + 3;
			Escort_route_goal.active = active;
			d_srand(1);
			ai_follow_path(bot, 2, 2, nullptr);
			if (!active) {
				baseline = *bot;
				baseline_local = local;
			} else {
				check(companion == 2 ? "objective_endpoint_resumes_legacy_patrol" : companion ? "return_endpoint_matches_legacy"
				                                                                              : "other_robot_endpoint_matches_legacy",
				      !std::memcmp(&baseline.ctype.ai_info, &ai, sizeof(ai)) &&
				          (companion == 2 || !std::memcmp(&baseline.mtype.phys_info, &bot->mtype.phys_info, sizeof(bot->mtype.phys_info))) &&
				          baseline_local.mode == local.mode);
			}
		}
		Robot_info[id].companion = old_companion;
	}
	*bot = saved;
	Ai_local_info[bot - Objects] = saved_local;
	ai_reset_all_paths();
}

static bool moves_after_arrival(object *bot, int reactor, bool require_live_player)
{
	const vms_vector start = bot->pos;
	fix maximum_distance = 0;
	bool truthful = true;
	bool player_alive = true;
	int patrol_frame = -1;
	for (int frame = 0; frame < 12 * 60; ++frame) {
		GameTime64 += FrameTime;
		Believed_player_pos = ConsoleObject->pos;
		Believed_player_seg = ConsoleObject->segnum;
		GameProcessFrame();
		if (frame % 3 == 0) ++d_tick_count;
		truthful = truthful && Objects[reactor].type == OBJ_CNTRLCEN &&
		           Escort_route_goal.active && Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_REACTOR;
		player_alive = player_alive && !Player_is_dead && Players[Player_num].shields > 0;
		if (patrol_frame < 0 && bot->ctype.ai_info.path_length >= 3 && Ai_local_info[bot - Objects].mode == AIM_GOTO_OBJECT)
			patrol_frame = frame;
		const fix distance = vm_vec_dist(&start, &bot->pos);
		if (distance > maximum_distance) maximum_distance = distance;
	}
	if (require_live_player) check("reactor_player_survives_entire_patrol", player_alive);
	Results["reactor_local_patrol_frame"] = patrol_frame;
	check("reactor_arrival_starts_local_patrol", patrol_frame >= 0);
	check("reactor_objective_remains_pending_every_patrol_frame", truthful);
	return maximum_distance > 20 * F1_0;
}

static void energy_center_key_changes(object *bot)
{
	// Use the only passage out of a real cul-de-sac to control both faces
	int start = -1, side = -1, center = -1, key = -1, door = -1;
	for (int i = 0; i <= Highest_object_index; ++i)
		if (Objects[i].type == OBJ_POWERUP && !(Objects[i].flags & OF_SHOULD_BE_DEAD)) {
			key = i;
			break;
		}
	for (int w = 0; w < Num_walls; ++w)
		if (Walls[w].type == WALL_DOOR && Walls[w].state == WALL_DOOR_CLOSED && Walls[w].keys == KEY_NONE) {
			door = w;
			break;
		}
	for (int i = 0; i <= Highest_segment_index && start < 0; ++i) {
		int exits = 0;
		for (int j = 0; j < MAX_SIDES_PER_SEGMENT; ++j)
			if (Segments[i].children[j] >= 0) {
				++exits;
				side = j;
			}
		if (exits != 1 || Segments[i].sides[side].wall_num >= 0 || Segment2s[i].special == SEGMENT_IS_FUELCEN)
			continue;
		start = i;
		center = Segments[i].children[side];
	}
	check("center_key_fixture", start >= 0 && door >= 0 && key >= 0);
	if (start < 0 || door < 0 || key < 0) return;
	const auto saved_wall = Walls[door];
	const auto saved_special = Segment2s[center].special;
	const auto saved_flags = Players[Player_num].flags;
	const auto saved_id = Objects[key].id;
	const auto saved_room = Objects[key].segnum;
	const auto saved_position = Objects[key].pos;
	Segments[start].sides[side].wall_num = door;
	Walls[door].keys = KEY_BLUE;
	Walls[door].flags = 0;
	Segment2s[center].special = SEGMENT_IS_FUELCEN;
	Objects[key].id = POW_KEY_BLUE;
	Players[Player_num].flags &= ~PLAYER_FLAGS_BLUE_KEY;
	place(ConsoleObject, start);
	place(bot, start);
	place(&Objects[key], start);
	set_escort_special_goal(KEY_0);
	set_escort_special_goal(KEY_2);
	auto update = []() {
		GameTime64 += FrameTime;
		escort_route_monitor_completion();
	};
	update();
	check("center_points_to_reachable_key", Escort_special_goal == ESCORT_GOAL_ENERGYCEN &&
	                                            Escort_route_goal.active && Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_KEY &&
	                                            Escort_route_goal.objective_object == key && Escort_route_goal.objective_seg == start);
	const auto searches = escort_route_energy_search_count();
	for (int i = 0; i < 120; ++i) {
		obj_relink(key, start);
		escort_route_notify_automap_changed(start);
		escort_route_notify_object_changed(Buddy_objnum);
		update();
	}
	Results["center_idle_searches"] = escort_route_energy_search_count() - searches;
	check("center_stable_frames_reuse_route", escort_route_energy_search_count() == searches && Escort_route_goal.active);
	const int old_flags = Players[Player_num].flags;
	Players[Player_num].flags |= PLAYER_FLAGS_BLUE_KEY;
	escort_note_player_key_flags(old_flags, Players[Player_num].flags);
	update();
	check("center_after_key_pickup", Escort_route_goal.active && Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_ENERGY_CENTER &&
	                                     Escort_route_goal.target_seg == center);
	// Owning the key lets the player open the door. The companion
	// still needs an approach until the door starts opening.
	Objects[key].id = POW_ENERGY;
	place(&Objects[key], center);
	const auto order_pickup = [&]() {
		set_escort_special_goal(KEY_0);
		set_escort_special_goal(KEY_1);
		Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
		escort_create_path_to_goal(bot);
		for (int i = 0; i < 32; ++i)
			update();
	};
	order_pickup();
	check("keyed_pickup_stops_before_closed_door", Escort_route_goal.active &&
	                                                   Escort_route_goal.objective_object == key &&
	                                                   escort_get_route_goal_guidance_seg() == start);
	Walls[door].flags |= WALL_DOOR_OPENED;
	escort_route_notify_wall_changed(door);
	order_pickup();
	check("keyed_pickup_open_direct", !Escort_route_goal.active && Escort_goal_index == key && bot->ctype.ai_info.path_length > 0);
	set_escort_special_goal(KEY_0);
	Objects[key].id = POW_KEY_BLUE;
	place(&Objects[key], start);
	Walls[door].flags &= ~WALL_DOOR_OPENED;
	escort_route_notify_wall_changed(door);
	set_escort_special_goal(KEY_2);
	update();
	Players[Player_num].flags = old_flags;
	escort_note_player_key_flags(old_flags | PLAYER_FLAGS_BLUE_KEY, old_flags);
	update();
	check("center_replans_on_key_loss", Escort_route_goal.active && Escort_route_goal.objective_object == key);
	Walls[door].flags |= WALL_DOOR_OPENED;
	const auto before_open = escort_route_energy_search_count();
	for (int i = 0; i < 20; ++i)
		escort_route_notify_wall_changed(door);
	update();
	check("center_coalesces_door_events", escort_route_energy_search_count() == before_open + 1);
	check("center_after_door_opened", Escort_route_goal.active && Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_ENERGY_CENTER);
	Walls[door].flags &= ~WALL_DOOR_OPENED;
	escort_route_notify_wall_changed(door);
	update();
	check("center_after_door_closed", Escort_route_goal.active && Escort_route_goal.objective_object == key);
	Objects[key].flags |= OF_SHOULD_BE_DEAD;
	obj_relink(key, start);
	update();
	check("center_drops_invalid_key", !Escort_route_goal.active && Escort_special_goal == ESCORT_GOAL_ENERGYCEN);
	Objects[key].flags &= ~OF_SHOULD_BE_DEAD;
	escort_route_notify_object_changed(key);
	update();
	check("center_recovers_valid_key", Escort_route_goal.active && Escort_route_goal.objective_object == key);
	place(&Objects[key], center);
	update();
	check("center_does_not_use_key_beyond_own_door", !Escort_route_goal.active && Escort_special_goal == ESCORT_GOAL_ENERGYCEN);
	place(&Objects[key], start);
	update();
	check("center_rebinds_returned_key", Escort_route_goal.active && Escort_route_goal.objective_object == key);

	// A native fade changes access after the command has settled. A single
	// face also exercises the absent reverse wall on the closing transition.
	const int reverse = find_connect_side(&Segments[start], &Segments[center]);
	const bool isolated = reverse >= 0 && Segments[center].sides[reverse].wall_num < 0 && !Num_cloaking_walls;
	check("center_fade_fixture", isolated);
	if (isolated) {
		const auto saved_door = Walls[door];
		const auto frame = FrameTime;
		FrameTime = F1_0 / 60;
		Walls[door].type = WALL_CLOSED;
		Walls[door].keys = KEY_NONE;
		Walls[door].segnum = start;
		Walls[door].sidenum = side;
		Walls[door].linked_wall = -1;
		start_wall_cloak(&Segments[start], side);
		update();
		const auto pending = escort_route_energy_search_count();
		bool early = false;
		for (int i = 0; i < 70; ++i) {
			wall_frame_process();
			update();
			early |= Walls[door].type != WALL_OPEN && Escort_route_goal.active;
		}
		check("center_waits_for_fade", !early && !Num_cloaking_walls && Escort_route_goal.active &&
		                                   Escort_route_goal.objective_seg == center && Escort_special_goal == ESCORT_GOAL_ENERGYCEN);
		check("center_skips_lighting_ticks", escort_route_energy_search_count() == pending + 2);
		start_wall_decloak(&Segments[start], side);
		for (int i = 0; i < 70; ++i) {
			wall_frame_process();
			update();
		}
		check("center_single_face_closed", !Num_cloaking_walls && Walls[door].type == WALL_CLOSED &&
		                                       !Escort_route_goal.active && Escort_special_goal == ESCORT_GOAL_ENERGYCEN);

		// From the open face the search can enter the cul-de-sac. Once
		// inside, the closed return face strands the player without an event.
		Segment2s[center].special = SEGMENT_IS_NOTHING;
		place(ConsoleObject, center);
		for (int i = 0; i < 32; ++i)
			update();
		const auto before_crossing = escort_route_energy_search_count();
		place(ConsoleObject, start);
		update();
		check("center_replans_after_one_way_crossing", escort_route_energy_search_count() == before_crossing + 1 &&
		                                                   !Escort_route_goal.active && Escort_special_goal == ESCORT_GOAL_ENERGYCEN);
		Segment2s[center].special = SEGMENT_IS_FUELCEN;
		// A blocked marker uses the same search. Approach the open face,
		// then enter the dead end without changing either wall again.
		int destination = -1;
		for (int face = reverse + 1; face < MAX_SIDES_PER_SEGMENT; ++face)
			if (Segments[center].children[face] >= 0 && Segments[center].sides[face].wall_num < 0)
				destination = Segments[center].children[face];
		vms_vector position;
		if (destination >= 0) compute_segment_center(&position, &Segments[destination]);
		const int marker = destination < 0 ? -1 : drop_marker_object(&position, destination, &ConsoleObject->orient, 1);
		check("crossing_marker_placed", marker >= 0);
		if (marker >= 0) {
			set_escort_special_goal(KEY_0);
			set_escort_special_goal(KEY_2);
			set_escort_special_goal(KEY_2);
			Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
			escort_create_path_to_goal(bot);
			for (int i = 0; i < 32; ++i)
				update();
			check("crossing_marker_waits", Escort_special_goal == ESCORT_GOAL_MARKER2 && !Escort_route_goal.active);
			place(ConsoleObject, center);
			for (int i = 0; i < 32; ++i)
				update();
			check("crossing_marker_available", Escort_route_goal.active && Escort_route_goal.objective_object == marker);
			place(bot, center);
			Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
			escort_create_path_to_goal(bot);
			const auto ready = escort_route_energy_search_count();
			const auto &path = bot->ctype.ai_info;
			check("crossing_marker_path_ready", path.path_length > 0 && escort_get_route_goal_path_endpoint_seg() == destination);
			place(ConsoleObject, start);
			check("crossing_marker_stops_old_path", !path.path_length && !path.cur_path_index);
			place(bot, start);
			for (int i = 0; i < 32; ++i)
				update();
			check("crossing_marker_rechecks_return", escort_route_energy_search_count() == ready + 1 &&
			                                             Escort_special_goal == ESCORT_GOAL_MARKER2 && !Escort_route_goal.active);

			// A new order on the open side goes straight to the marker.
			// It still needs to stop if the player cannot come back.
			set_escort_special_goal(KEY_0);
			place(ConsoleObject, center);
			place(bot, center);
			const auto direct = escort_route_energy_search_count();
			set_escort_special_goal(KEY_2);
			set_escort_special_goal(KEY_2);
			Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
			escort_create_path_to_goal(bot);
			check("direct_crossing_no_search", Escort_goal_index == marker && path.path_length > 0 &&
			                                       !Escort_route_goal.active && escort_route_energy_search_count() == direct);
			place(ConsoleObject, start);
			check("direct_crossing_releases_path", !path.path_length && Escort_goal_index == -1);
			place(bot, start);
			for (int i = 0; i < 32; ++i)
				update();
			check("direct_crossing_keeps_marker", escort_route_energy_search_count() == direct + 1 &&
			                                          Escort_special_goal == ESCORT_GOAL_MARKER2 && !Escort_route_goal.active);
			obj_delete(marker);
			set_escort_special_goal(KEY_0);

			Objects[key].id = POW_ENERGY;
			place(&Objects[key], destination);
			place(ConsoleObject, center);
			place(bot, center);
			const auto supply = escort_route_energy_search_count();
			set_escort_special_goal(KEY_1);
			Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
			escort_create_path_to_goal(bot);
			check("direct_pickup_no_search", Escort_goal_index == key && path.path_length > 0 &&
			                                     escort_route_energy_search_count() == supply);
			place(ConsoleObject, start);
			check("direct_pickup_stops_at_crossing", !path.path_length && Escort_goal_index == -1);
			Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
			escort_create_path_to_goal(bot);
			place(bot, start);
			for (int i = 0; i < 32; ++i)
				update();
			// The ordinary pass and the wider prerequisite search each
			// run once before declining this unreachable pickup.
			check("direct_pickup_rechecks_access", escort_route_energy_search_count() == supply + 2 &&
			                                           Escort_special_goal == -1 && !Escort_route_goal.active);
			for (int i = 0; i < 64; ++i)
				update();
			check("direct_pickup_stays_idle", escort_route_energy_search_count() == supply + 2);
			set_escort_special_goal(KEY_0);
			Objects[key].id = POW_KEY_BLUE;
			place(&Objects[key], start);
		}
		FrameTime = frame;
		Walls[door] = saved_door;
		escort_route_notify_wall_changed(door);
		update();
	}
	set_escort_special_goal(KEY_1);
	check("energy_pickup_command_replaces_center", Escort_special_goal == ESCORT_GOAL_ENERGY && !Escort_route_goal.active);
	// Replace a pickup command before the companion builds the next path
	const int original_mode = guidebot_routing_mode();
	Objects[key].id = POW_ENERGY;
	for (const int mode : { GUIDEBOT_ROUTING_ORIGINAL, GUIDEBOT_ROUTING_ENHANCED }) {
		guidebot_routing_restore_mode(mode);
		set_escort_special_goal(KEY_0);
		set_escort_special_goal(KEY_1);
		escort_create_path_to_goal(bot);
		const int pickup = Escort_goal_index;
		check(mode == GUIDEBOT_ROUTING_ENHANCED ? "enhanced_selects_energy" : "original_selects_energy",
		      pickup >= 0 && pickup <= Highest_object_index && Objects[pickup].type == OBJ_POWERUP && Objects[pickup].id == POW_ENERGY);
		set_escort_special_goal(KEY_3);
		if (mode == GUIDEBOT_ROUTING_ENHANCED) {
			detect_escort_goal_accomplished(pickup);
			detect_escort_goal_accomplished(-4);
			check("shield_survives_prior_energy_and_center_events", Escort_special_goal == ESCORT_GOAL_SHIELD && Escort_goal_index == -1);
			Objects[key].id = POW_SHIELD_BOOST;
			detect_escort_goal_accomplished(key);
			check("shield_completes_before_first_path", Escort_special_goal == -1 && Escort_goal_index == -1);
			Objects[key].id = POW_ENERGY;
			set_escort_special_goal(KEY_1);
			detect_escort_goal_accomplished(key);
			check("energy_completes_before_first_path", Escort_special_goal == -1 && Escort_goal_index == -1);
		} else {
			check("original_retains_prior_index_until_path", Escort_goal_index == pickup);
		}
		set_escort_special_goal(KEY_0);
		set_escort_special_goal(KEY_1);
		escort_create_path_to_goal(bot);
		detect_escort_goal_accomplished(Escort_goal_index);
		check(mode == GUIDEBOT_ROUTING_ENHANCED ? "enhanced_current_energy_completes" : "original_current_energy_completes",
		      Escort_special_goal == -1 && Escort_goal_index == -1);
	}
	guidebot_routing_restore_mode(original_mode);
	set_escort_special_goal(KEY_0);
	Segments[start].sides[side].wall_num = -1;
	Walls[door] = saved_wall;
	Segment2s[center].special = saved_special;
	Players[Player_num].flags = saved_flags;
	Objects[key].id = saved_id;
	obj_relink(key, saved_room);
	Objects[key].pos = saved_position;
}

static void energy_center_arrival(object *bot)
{
	// Give a pickup the same numeric index as a room adjoining the center.
	// An object notification must never be interpreted as a room visit.
	int pickup = -1, center = -1;
	for (int i = 0; i <= Highest_object_index && i <= Highest_segment_index; ++i) {
		if (Objects[i].type != OBJ_POWERUP) continue;
		if (Segment2s[i].special == SEGMENT_IS_FUELCEN) continue;
		for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
			const int child = Segments[i].children[side];
			if (child < 0 || child > Highest_segment_index || Segments[i].sides[side].wall_num >= 0) continue;
			pickup = i;
			center = child;
			break;
		}
		if (center >= 0) break;
	}
	check("energy_center_pickup_fixture", center >= 0);
	if (center < 0) return;
	const auto special = Segment2s[center].special;
	Segment2s[center].special = SEGMENT_IS_FUELCEN;
	place(bot, center);
	place(ConsoleObject, pickup);
	set_escort_special_goal(KEY_0);
	set_escort_special_goal(KEY_2);
	escort_create_path_to_goal(bot);
	check("energy_center_requested", Escort_special_goal == ESCORT_GOAL_ENERGYCEN && Escort_goal_index == center);
	detect_escort_goal_accomplished(pickup);
	check("energy_center_survives_pickup", Escort_special_goal == ESCORT_GOAL_ENERGYCEN);
	place(ConsoleObject, center);
	fuelcen_give_fuel(&Segments[center], 0);
	check("full_energy_arrival_completes_request", Escort_special_goal == -1 && Escort_goal_index == -1 && !Escort_route_goal.active);
	Segment2s[center].special = special;
}

static void hostage_request(object *bot)
{
	int hostage = -1;
	for (int i = 0; i <= Highest_object_index; ++i)
		if (Objects[i].type == OBJ_HOSTAGE) {
			hostage = i;
			break;
		}
	check("hostage_fixture_exists", hostage >= 0);
	if (hostage < 0) return;
	Players[Player_num].flags |= PLAYER_FLAGS_BLUE_KEY | PLAYER_FLAGS_RED_KEY | PLAYER_FLAGS_GOLD_KEY;
	Ai_local_info[bot - Objects].mode = AIM_GOTO_OBJECT;
	check("hostages_fixture_unreachable_with_all_keys", exists_in_mine(bot->segnum, OBJ_HOSTAGE, -1, -1) == -2);
	escort_set_goal_message_persistent(1);
	auto request_after_key = [bot] {
		set_escort_special_goal(KEY_6);
		Escort_goal_object = ESCORT_GOAL_HOSTAGE;
		// Model a restored prerequisite after the red key was collected.
		Escort_route_goal.active = 1;
		Escort_route_goal.objective_kind = LEVEL_METADATA_ROUTE_KEY;
		Escort_route_goal.target_seg = bot->segnum;
		std::snprintf(Escort_route_goal.label, sizeof(Escort_route_goal.label), "red key");
		escort_create_path_to_goal(bot);
		for (int frame = 0; frame < 120 && escort_route_request_pending(); ++frame) {
			GameTime64 += FrameTime;
			escort_route_monitor_completion();
		}
	};
	level_metadata_live_work_summary before = {}, after = {};
	level_metadata_get_live_work_summary(&before);
	request_after_key();
	if (Escort_route_goal.active) escort_create_path_to_goal(bot);
	const auto &goal = Escort_route_goal;
	const auto &path = bot->ctype.ai_info;
	check("hostage_request_replaces_key_with_distant_switch", Escort_special_goal == ESCORT_GOAL_HOSTAGE &&
	                                                              goal.active && goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	                                                              goal.objective_trigger == 1 && goal.objective_wall == 21 &&
	                                                              goal.objective_seg == 39 && goal.target_seg == 38 &&
	                                                              path.path_length > 0 && path.hide_index >= 0 &&
	                                                              Point_segs[path.hide_index + path.path_length - 1].segnum == goal.target_seg);
	if (Num_triggers <= 1) return;
	// With the sole opener disabled the same request really is blocked.
	set_escort_special_goal(KEY_0);
	const auto original_flags = Triggers[1].flags;
	Triggers[1].flags |= TF_DISABLED;
	request_after_key();
	level_metadata_get_live_work_summary(&after);
	Triggers[1].flags = original_flags;
	check("unreachable_hostages_clears_request_and_stale_route", Escort_goal_index == -2 &&
	                                                                 Escort_special_goal == -1 && !Escort_route_goal.active);
	const char *message = escort_goal_message();
	check("unreachable_hostages_reports_failure", message && std::strstr(message, "Can't reach") &&
	                                                  !std::strstr(message, "red key"));
	check("unreachable_hostages_does_not_plan", before.full_plan_calls == after.full_plan_calls &&
	                                                before.blocked_full_plan_calls == after.blocked_full_plan_calls &&
	                                                before.deferred_refreshes == after.deferred_refreshes);
	// Directly reachable hostages still use ordinary escort navigation
	place(bot, Objects[hostage].segnum);
	place(ConsoleObject, bot->segnum);
	set_escort_special_goal(KEY_6);
	Escort_goal_object = ESCORT_GOAL_HOSTAGE;
	escort_create_path_to_goal(bot);
	check("reachable_hostages_use_ordinary_guidance", !Escort_route_goal.active &&
	                                                      Escort_special_goal == ESCORT_GOAL_HOSTAGE && Escort_goal_index >= 0 &&
	                                                      Objects[Escort_goal_index].type == OBJ_HOSTAGE && bot->ctype.ai_info.path_length > 0);
	const int target = Escort_goal_index;
	if (target >= 0 && target <= Highest_object_index && Objects[target].type == OBJ_HOSTAGE) {
		detect_escort_goal_accomplished(target);
		check("hostage_rescue_completes_request", Escort_special_goal == -1);
	}
	// With no remaining hostages the ordinary no-object response still applies
	for (int i = 0; i <= Highest_object_index; ++i)
		if (Objects[i].type == OBJ_HOSTAGE) Objects[i].type = OBJ_NONE;
	set_escort_special_goal(KEY_0);
	set_escort_special_goal(KEY_6);
	Escort_goal_object = ESCORT_GOAL_HOSTAGE;
	escort_create_path_to_goal(bot);
	check("no_hostages_clears_request", Escort_special_goal == -1 && !Escort_route_goal.active);
}

static void solid_wall_access(object *bot)
{
	for (int w = 0; w < Num_walls; ++w) {
		wall &barrier = Walls[w];
		if (barrier.segnum < 0 || barrier.sidenum < 0) continue;
		auto *room = &Segments[barrier.segnum];
		const int side = barrier.sidenum;
		if (room->children[side] < 0 || room->sides[side].wall_num != w) continue;
		const wall saved = barrier;
		barrier.flags = 0;
		barrier.keys = KEY_NONE;
		barrier.state = WALL_DOOR_CLOSED;
		const auto blocked = [&]() {
			return !(WALL_IS_DOORWAY(room, side) & WID_FLY_FLAG) &&
			       !ai_door_is_openable(nullptr, room, side) && !ai_door_is_openable(bot, room, side);
		};
		barrier.type = WALL_NORMAL;
		check("solid_wall_blocks_companion", blocked());
		barrier.type = WALL_CLOAKED;
		check("cloaked_wall_blocks_companion", blocked());
		barrier.type = WALL_OPEN;
		check("opened_wall_allows_companion", WALL_IS_DOORWAY(room, side) & WID_FLY_FLAG);
		barrier = saved;
		return;
	}
	check("solid_wall_fixture_exists", false);
}

static void triggered_grate(object *bot)
{
	for (int w = 0; w < Num_walls; ++w) {
		wall &barrier = Walls[w];
		if (barrier.type != WALL_CLOSED || barrier.segnum < 0 || barrier.sidenum < 0 ||
		    Segments[barrier.segnum].children[barrier.sidenum] < 0)
			continue;
		const wall saved = barrier;
		barrier.controlling_trigger = 0;
		barrier.clip_num = -1;
		barrier.keys = KEY_NONE;
		barrier.flags &= ~WALL_BUDDY_PROOF;
		Ai_local_info[bot - Objects].mode = AIM_GOTO_OBJECT;
		check("trigger_does_not_make_grate_openable", !ai_door_is_openable(bot, &Segments[barrier.segnum], barrier.sidenum));
		barrier = saved;
		return;
	}
	check("triggered_grate_fixture_exists", false);
}

static void grate_detour(object *bot, int moving_target)
{
	int start = -1, goal = -1;
	for (int w = 0; w < Num_walls; ++w) {
		const auto &wall = Walls[w];
		if (wall.type != WALL_CLOSED || wall.segnum < 0 || wall.sidenum < 0)
			continue;
		const int child = Segments[wall.segnum].children[wall.sidenum];
		if (child < 0 || !(WALL_IS_DOORWAY(&Segments[wall.segnum], wall.sidenum) & WID_RENDPAST_FLAG))
			continue;
		place(bot, wall.segnum);
		Ai_local_info[bot - Objects].mode = AIM_GOTO_PLAYER;
		ai_reset_all_paths();
		create_path_to_segment(bot, child, 100, 1);
		const auto &ai = bot->ctype.ai_info;
		if (ai.path_length > 3 && ai.path_length < 90 &&
		    Point_segs[ai.hide_index + ai.path_length - 1].segnum == child) {
			start = wall.segnum;
			goal = child;
			break;
		}
	}
	check("found_grate_with_detour", start >= 0);
	if (start < 0) return;
	Results["grate_start"] = start;
	Results["grate_destination"] = goal;
	place(ConsoleObject, goal);
	place(bot, start);
	Escort_route_goal.active = 1;
	Escort_route_goal.target_seg = goal;
	Escort_special_goal = -1;
	Escort_goal_object = ESCORT_GOAL_EXIT;
	Buddy_last_seen_player = GameTime64 - 5 * F1_0;
	Buddy_last_player_path_created = GameTime64 - 2 * F1_0;
	Ai_local_info[bot - Objects].mode = AIM_GOTO_PLAYER;
	bool moved_away = false;
	const fix initial_distance = vm_vec_dist(&bot->pos, &ConsoleObject->pos);
	auto rejoined = [&]() {
		return vm_vec_dist(&bot->pos, &ConsoleObject->pos) < MIN_ESCORT_DISTANCE &&
		       guidebot_route_waypoint_leg_clear(bot, &bot->pos, bot->segnum, &ConsoleObject->pos);
	};
	int frames = 0;
	for (; frames < 60 * 45 && !rejoined(); ++frames) {
		FrameTime = F1_0 / 60;
		GameTime64 += FrameTime;
		// The player remains independent; exercise the normal escort decision
		// and follower, then let native physics decide all segment crossings
		Believed_player_pos = ConsoleObject->pos;
		Believed_player_seg = ConsoleObject->segnum;
		const fix distance = vm_vec_dist(&bot->pos, &ConsoleObject->pos);
		moved_away = moved_away || distance > initial_distance + F1_0;
		GameProcessFrame();
		if (frames % 3 == 0) ++d_tick_count;
	}
	Results["grate_frames"] = frames;
	Results["grate_final_segment"] = +bot->segnum;
	Results["grate_final_distance"] = vm_vec_dist(&bot->pos, &ConsoleObject->pos) / F1_0;
	Results["grate_final_clear"] = guidebot_route_waypoint_leg_clear(bot, &bot->pos, bot->segnum, &ConsoleObject->pos);
	Results["grate_final_mode"] = Ai_local_info[bot - Objects].mode;
	check("return_routes_around_grate", rejoined());
	check("detour_can_move_away_from_player", moved_away);
	check("moving_player_target_valid", moving_target >= 0 && moving_target <= Highest_segment_index);
	if (moving_target < 0 || moving_target > Highest_segment_index) return;
	place(ConsoleObject, moving_target);
	for (frames = 0; frames < 60 * 120 && !rejoined(); ++frames) {
		GameTime64 += FrameTime;
		Believed_player_pos = ConsoleObject->pos;
		Believed_player_seg = ConsoleObject->segnum;
		GameProcessFrame();
		if (frames % 3 == 0) ++d_tick_count;
	}
	Results["moving_player_return_frames"] = frames;
	Results["moving_return_segment"] = +bot->segnum;
	Results["moving_return_mode"] = Ai_local_info[bot - Objects].mode;
	Results["moving_return_distance"] = vm_vec_dist(&bot->pos, &ConsoleObject->pos) / F1_0;
	Results["moving_return_clear"] = guidebot_route_waypoint_leg_clear(bot, &bot->pos, bot->segnum, &ConsoleObject->pos);
	Results["moving_return_path_index"] = +bot->ctype.ai_info.cur_path_index;
	Results["moving_return_path_length"] = +bot->ctype.ai_info.path_length;
	Results["moving_return_since_seen"] = (GameTime64 - Buddy_last_seen_player) / F1_0;
	check("return_repaths_to_moving_player", rejoined());
}

static void reactor_arrival(object *bot, bool public_demo)
{
	int reactor = -1;
	for (int i = 0; i <= Highest_object_index; ++i)
		if (Objects[i].type == OBJ_CNTRLCEN) {
			reactor = i;
			break;
		}
	check("reactor_fixture_exists", reactor >= 0);
	if (reactor < 0) return;
	// Public coverage starts in an adjacent authored segment and lets native
	// physics perform the arrival; retail retains its existing endpoint fixture.
	place(bot, public_demo ? 158 : Objects[reactor].segnum);
	place(ConsoleObject, bot->segnum);
	if (public_demo) {
		// Keep reactor fire from ending this explicitly controlled navigation test.
		Players[Player_num].shields = 1000 * F1_0;
		Results["controlled_player_shields"] = +Players[Player_num].shields;
	}
	Players[Player_num].flags |= PLAYER_FLAGS_BLUE_KEY | PLAYER_FLAGS_RED_KEY | PLAYER_FLAGS_GOLD_KEY;
	Believed_player_pos = ConsoleObject->pos;
	Believed_player_seg = ConsoleObject->segnum;
	set_escort_special_goal(KEY_0);
	GameTime64 += 6 * F1_0;
	Buddy_last_seen_player = GameTime64;
	create_n_segment_path(bot, 5, -1);
	Ai_local_info[bot - Objects].mode = AIM_GOTO_PLAYER;
	check("rejoin_before_return_path_midpoint", bot->ctype.ai_info.cur_path_index < bot->ctype.ai_info.path_length / 2);
	do_escort_frame(bot, 0, 0);
	check("unseen_player_does_not_end_return", Ai_local_info[bot - Objects].mode == AIM_GOTO_PLAYER);
	do_escort_frame(bot, 0, 2);
	check("meeting_player_ends_return_before_midpoint", Ai_local_info[bot - Objects].mode == AIM_GOTO_OBJECT);
	if (public_demo) {
		Results["reactor_approach_start_segment"] = +bot->segnum;
		check("reactor_approach_has_pending_objective", Escort_route_goal.active &&
		                                                    Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_REACTOR);
		bool truthful = true;
		bool player_alive = true;
		int frames = 0;
		for (; frames < 30 * 60 && bot->segnum != Objects[reactor].segnum; ++frames) {
			GameTime64 += FrameTime;
			Believed_player_pos = ConsoleObject->pos;
			Believed_player_seg = ConsoleObject->segnum;
			GameProcessFrame();
			if (frames % 3 == 0) ++d_tick_count;
			player_alive = player_alive && !Player_is_dead && Players[Player_num].shields > 0;
			truthful = truthful && Objects[reactor].type == OBJ_CNTRLCEN &&
			           Escort_route_goal.active && Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_REACTOR;
		}
		Results["reactor_approach_frames"] = frames;
		Results["reactor_approach_final_segment"] = +bot->segnum;
		check("reactor_approach_arrives_through_native_physics", frames > 0 && frames < 30 * 60 && bot->segnum == Objects[reactor].segnum);
		check("reactor_objective_remains_pending_every_approach_frame", truthful);
		check("reactor_player_survives_entire_approach", player_alive);
	}
	check("reactor_arrival_keeps_reactor_objective", Escort_route_goal.active &&
	                                                     Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_REACTOR);
	if (!public_demo) check("reactor_arrival_immediately_starts_local_patrol", bot->ctype.ai_info.path_length >= 3);
	check("reactor_arrival_keeps_moving", moves_after_arrival(bot, reactor, public_demo));
	check("reactor_still_requires_player_action", Objects[reactor].type == OBJ_CNTRLCEN &&
	                                                  Escort_route_goal.active && Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_REACTOR);

	level_metadata_route_step shot{};
	shot.kind = LEVEL_METADATA_ROUTE_REACTOR;
	shot.key_carrier_objnum = reactor;
	auto &core = Objects[reactor];
	const fix previous = core.shields;
	core.shields = F1_0;
	const int laser = level_metadata_station_reactor_laser(&shot);
	check("reactor_finishing_shot_fixture", laser > 0);
	core.shields = 0;
	check("zero_shield_reactor_still_needs_a_shot", laser > 0 && level_metadata_station_reactor_laser(&shot) == laser);
	core.shields = -F1_0;
	check("destroyed_reactor_withdraws_firing_action", level_metadata_station_reactor_laser(&shot) == 0);
	core.shields = previous;
}

static void stock_door_firing_pose()
{
	// An ordinary solid door separates connected rooms. A direct hit from
	// inside its slab cannot be used as a full-size ship's firing position
	const int radius = level_metadata_player_radius_current();
	for (int index = 0; index < Num_walls; ++index) {
		const wall &gate = Walls[index];
		if (gate.type != WALL_DOOR || gate.state != WALL_DOOR_CLOSED)
			continue;
		auto &room = Segments[gate.segnum];
		if (room.children[gate.sidenum] < 0 || (WALL_IS_DOORWAY(&room, gate.sidenum) & WID_FLY_FLAG))
			continue;
		vms_vector center, surface, inward;
		compute_segment_center(&center, &room);
		compute_center_point_on_side(&surface, &room, gate.sidenum);
		if (vm_vec_normalized_dir(&inward, &center, &surface) <= radius)
			continue;
		const int clear[3] = { center.x, center.y, center.z };
		if (!level_metadata_wall_shootable_from_position(gate.segnum, clear, index))
			continue;
		object ship = {};
		ship.segnum = gate.segnum;
		ship.size = radius;
		vm_vec_scale_add(&ship.pos, &surface, &inward, radius / 2);
		if (find_point_seg(&ship.pos, gate.segnum) != gate.segnum ||
		    object_intersects_wall(&ship) || !route_object_intersects_blocking_wall(&ship))
			continue;
		const int overlap[3] = { ship.pos.x, ship.pos.y, ship.pos.z };
		check("door_rejects_intersecting_ship", !level_metadata_wall_shootable_from_position(gate.segnum, overlap, index));
		check("door_retains_clear_pose", level_metadata_wall_shootable_from_position(gate.segnum, clear, index));

		// Keep the view and the firing positions fixed as the doorway changes.
		const auto *view = level_metadata_route_view_current(Players[Player_num].objnum);
		const auto live = [&](const int *pose) {
			return view && view->wall_shootable_from_live_pose &&
			       view->wall_shootable_from_live_pose(view->user, gate.segnum, pose, index);
		};
		vms_vector nearby;
		vm_vec_scale_add(&nearby, &center, &inward, F1_0 / 16);
		const int adjacent[3] = { nearby.x, nearby.y, nearby.z };
		check("live_closed_door_hit", live(clear));
		const auto flags = gate.flags;
		Walls[index].flags |= WALL_DOOR_OPENED;
		check("live_open_door_clear", !live(clear));
		check("live_open_door_adjacent", !live(adjacent));
		Walls[index].flags = flags;
		check("live_closed_door_again", live(adjacent));
		return;
	}
	check("stock_door_firing_fixture_exists", false);
}

static void stock_door_notifications()
{
	for (int front = 0; front < Num_walls && Num_triggers > 0; ++front) {
		const wall saved = Walls[front];
		if (saved.type != WALL_DOOR || saved.clip_num < 0 || saved.clip_num >= Num_wall_anims)
			continue;
		const auto &clip = WallAnims[saved.clip_num];
		auto &room = Segments[saved.segnum];
		const int child = room.children[saved.sidenum];
		if (child < 0 || clip.num_frames < 6 || clip.play_time < clip.num_frames)
			continue;
		const int reverse = find_connect_side(&room, &Segments[child]);
		if (reverse < 0 || !is_door_free(&room, saved.sidenum))
			continue;
		const int back = Segments[child].sides[reverse].wall_num;
		if (back < 0 || back >= Num_walls || front == back)
			continue;
		const wall saved_back = Walls[back];
		const auto face = room.sides[saved.sidenum], opposite = Segments[child].sides[reverse];
		const auto saved_trigger = Triggers[0];
		const auto first = ActiveDoors[0], second = ActiveDoors[1];
		const int count = Num_open_doors, original = guidebot_routing_mode();
		const fix frame = FrameTime;
		for (const int mode : { GUIDEBOT_ROUTING_ORIGINAL, GUIDEBOT_ROUTING_ENHANCED }) {
			guidebot_routing_restore_mode(mode);
			const unsigned int delta = mode == GUIDEBOT_ROUTING_ENHANCED;
			const auto verify = [&](const char *name, bool ok) {
				check((std::string(delta ? "enhanced_" : "original_") + name).c_str(), ok);
			};
			// A duplicated link and a repeated activation must each be harmless.
			auto &action = Triggers[0];
			action.flags = TF_NO_MESSAGE;
			action.num_links = 2;
			action.seg[0] = action.seg[1] = saved.segnum;
			action.side[0] = action.side[1] = saved.sidenum;
			const auto fire = [&](int type) {
				action.type = type;
				return check_trigger_sub(0, Player_num, 1) == 0;
			};
			Walls[front].flags &= ~WALL_DOOR_LOCKED;
			Walls[front].keys = KEY_BLUE;
			const auto before = escort_get_route_wall_generation();
			verify("unlock_clears_key_once", fire(TT_UNLOCK_DOOR) && fire(TT_UNLOCK_DOOR) &&
			                                     Walls[front].keys == KEY_NONE && escort_get_route_wall_generation() == before + delta);
			verify("lock_once", fire(TT_LOCK_DOOR) && fire(TT_LOCK_DOOR) &&
			                        (Walls[front].flags & WALL_DOOR_LOCKED) && escort_get_route_wall_generation() == before + 2 * delta);
			verify("unlock_once", fire(TT_UNLOCK_DOOR) && !(Walls[front].flags & WALL_DOOR_LOCKED) &&
			                          escort_get_route_wall_generation() == before + 3 * delta);

			// Step through the last flyable frame and the next two closing frames.
			Num_open_doors = 1;
			auto &door = ActiveDoors[0];
			door.n_parts = 1;
			door.front_wallnum[0] = front;
			door.back_wallnum[0] = back;
			FrameTime = clip.play_time / clip.num_frames;
			door.time = (clip.num_frames - clip.num_frames / 2 - 2) * FrameTime;
			Walls[front].flags |= WALL_DOOR_AUTO | WALL_DOOR_OPENED | WALL_BUDDY_PROOF;
			Walls[back].flags |= WALL_DOOR_AUTO | WALL_DOOR_OPENED;
			Walls[front].state = Walls[back].state = WALL_DOOR_CLOSING;
			const auto companion_blocked = [&] {
				const auto *view = level_metadata_route_view_current(Buddy_objnum);
				return view && view->side_is_hard_blocked && view->side_is_hard_blocked(view->user, saved.segnum, saved.sidenum);
			};
			Escort_route_goal.active = 1;
			Escort_route_goal.objective_wall = back;
			const auto open = escort_get_route_wall_generation();
			do_door_close(0);
			verify("still_flyable", (Walls[front].flags & Walls[back].flags & WALL_DOOR_OPENED) &&
			                            escort_get_route_wall_generation() == open);
			if (delta) verify("buddy_proof_still_flyable", !companion_blocked());
			do_door_close(0);
			verify("both_faces_closed", !((Walls[front].flags | Walls[back].flags) & WALL_DOOR_OPENED) &&
			                                escort_get_route_wall_generation() == open + 2 * delta &&
			                                !!escort_get_route_pending_event_mask() == delta);
			if (delta) verify("buddy_proof_needs_player_at_midpoint", companion_blocked());
			const auto closed = escort_get_route_wall_generation();
			do_door_close(0);
			verify("no_animation_churn", escort_get_route_wall_generation() == closed);
		}
		FrameTime = frame;
		Num_open_doors = count;
		ActiveDoors[0] = first;
		ActiveDoors[1] = second;
		Walls[front] = saved;
		Walls[back] = saved_back;
		room.sides[saved.sidenum] = face;
		Segments[child].sides[reverse] = opposite;
		Triggers[0] = saved_trigger;
		guidebot_routing_restore_mode(original);
		return;
	}
	check("stock_door_fixture_exists", false);
}

static void check_prepared_transits(const char *name = "prepared_transits_match_live_hull")
{
	const auto *view = level_metadata_route_view_current(Players[Player_num].objnum);
	const auto *cache = level_metadata_request_transits();
	bool same = view && view->num_segments > 0 && view->num_segments == cache->num_segments &&
	            view->passage_radius == cache->radius && view->segment_transit_mask &&
	            view->route_recovery_collision_budget && view->route_recovery_collision_budget(view->user, 1);
	if (same) {
		for (int seg = 0; seg < view->num_segments; ++seg)
			for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side)
				if (cache->exits[seg][side] != 1 + view->segment_transit_mask(view->user, seg, side))
					same = false;
		if (!view->route_recovery_collision_budget(view->user, 0))
			same = false;
	}
	check(name, same);
}

// Each fixture isolates three connected demo rooms in its own process.
// The alcove case narrows the first room and starts in the middle one.
static void countdown_station(object *bot, bool timed, bool alcove)
{
	const int start = ConsoleObject->segnum;
	int middle = -1, center = -1, enter = -1, leave = -1, panel = -1;
	for (int side = 0; side < 6 && middle < 0; ++side) {
		const int room = Segments[start].children[side];
		if (room < 0) continue;
		for (int s = 0; s < 6; ++s) {
			const int child = Segments[room].children[s];
			if (child >= 0 && child != start) {
				center = child;
				leave = s;
			}
			if (child == -1) panel = s;
		}
		if (center >= 0 && panel >= 0) {
			middle = room;
			enter = side;
		} else center = leave = panel = -1;
	}
	const bool setup = middle >= 0 && Num_walls + 5 < MAX_WALLS && Num_triggers < MAX_TRIGGERS && Num_triggers < 127;
	check("countdown_fixture", setup);
	if (!setup) return;
	const int back = find_connect_side(&Segments[start], &Segments[middle]);
	const int reverse = find_connect_side(&Segments[middle], &Segments[center]);
	check("countdown_reverse", back >= 0 && reverse >= 0);
	if (back < 0 || reverse < 0) return;
	for (int side = 0; side < 6; ++side) {
		if (side != enter) Segments[start].children[side] = -1;
		if (side != leave && side != back) Segments[middle].children[side] = -1;
		if (side != reverse) Segments[center].children[side] = -1;
	}
	auto add_wall = [](int seg, int side, int flags) {
		const int index = Num_walls++;
		auto &w = Walls[index];
		w = {};
		w.segnum = seg;
		w.sidenum = side;
		w.linked_wall = -1;
		w.type = WALL_DOOR;
		w.trigger = -1;
		w.keys = KEY_NONE;
		w.flags = flags;
		w.clip_num = 0;
		Segments[seg].sides[side].wall_num = index;
		return index;
	};
	Segment2s[center].special = SEGMENT_IS_FUELCEN;
	Num_fuelcenters = 1;
	Station[0].Type = SEGMENT_IS_FUELCEN;
	Station[0].segnum = center;

	if (timed) {
		// Use the second door so neither actor can pin it open at spawn.
		int clip = -1;
		for (int i = 0; i < Num_wall_anims; ++i)
			if (WallAnims[i].num_frames > 3 && !(WallAnims[i].flags & (WCF_HIDDEN | WCF_BLASTABLE))) {
				clip = i;
				break;
			}

		const bool usable = clip >= 0 && is_door_free(&Segments[middle], leave);
		check("countdown_unobstructed", usable);
		if (!usable) return;
		const int door = add_wall(middle, leave, WALL_DOOR_LOCKED | WALL_DOOR_AUTO);
		const int other = add_wall(center, reverse, WALL_DOOR_LOCKED | WALL_DOOR_AUTO);
		Walls[door].clip_num = Walls[other].clip_num = clip;
		ControlCenterTriggers.num_links = 1;
		ControlCenterTriggers.seg[0] = middle;
		ControlCenterTriggers.side[0] = leave;
		const auto step = [](int n) {
			for (int i = 0; i < n; ++i) {
				GameTime64 += FrameTime;
				escort_route_monitor_completion();
				wall_frame_process();
			}
		};
		const auto current = [&]() {
			const auto *view = level_metadata_route_view_current(Buddy_objnum);
			return view && guidebot_route_side_passable_current(view, middle, leave) &&
			       guidebot_route_gate_player_accessible(view, middle, leave);
		};
		const auto guided = [&]() {
			return Escort_special_goal == ESCORT_GOAL_ENERGYCEN && Escort_route_goal.active &&
			       Escort_route_goal.target_seg == center && current();
		};
		set_escort_special_goal(KEY_2);
		step(12);
		check("locked_before_countdown", !current() && !Escort_route_goal.active && Escort_special_goal == ESCORT_GOAL_ENERGYCEN);
		do_controlcen_destroyed_stuff(nullptr);
		step(1);
		check("opening_still_usable", Walls[door].state == WALL_DOOR_OPENING && !(Walls[door].flags & WALL_DOOR_OPENED) && guided());
		step(144);
		check("fully_open_still_usable", (Walls[door].flags & WALL_DOOR_OPENED) && guided());
		Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
		escort_create_path_to_goal(bot);
		check("open_has_physical_path", escort_get_route_goal_path_endpoint_seg() == center);
		step(580);
		check("door_timed_out", Walls[door].state == WALL_DOOR_CLOSED && !(Walls[door].flags & WALL_DOOR_OPENED));
		check("closed_rejects_passage", !current());
		check("closed_keeps_command", !Escort_route_goal.active && Escort_special_goal == ESCORT_GOAL_ENERGYCEN);
		const auto work = escort_route_energy_search_count();
		step(120);
		check("blocked_result_stable", escort_route_energy_search_count() == work);
		wall_open_door(&Segments[middle], leave);
		step(100);
		check("reopening_restores_guidance", guided());
		return;
	}

	// Permanent front, automatic reverse and a second gate controlled by
	// a switch. Exercise the XL completion notifications in isolation.
	const int front = add_wall(start, enter, WALL_DOOR_LOCKED | WALL_DOOR_OPENED);
	const int rear = add_wall(middle, back, WALL_DOOR_AUTO | WALL_DOOR_OPENED);
	const int gate = add_wall(middle, leave, WALL_DOOR_LOCKED);
	add_wall(center, reverse, WALL_DOOR_LOCKED);
	const int source = add_wall(middle, panel, 0);
	Walls[front].state = Walls[rear].state = WALL_DOOR_OPENING;
	ControlCenterTriggers.num_links = 1;
	ControlCenterTriggers.seg[0] = start;
	ControlCenterTriggers.side[0] = enter;
	Control_center_destroyed = 1;
	const int trigger = Num_triggers++;
	Triggers[trigger] = {};
	Triggers[trigger].type = TT_OPEN_DOOR;
	Triggers[trigger].num_links = 1;
	Triggers[trigger].seg[0] = middle;
	Triggers[trigger].side[0] = leave;
	Walls[source].type = WALL_OVERLAY;
	Walls[source].trigger = trigger;
	auto &texture = Segments[middle].sides[panel].tmap_num2;
	const auto *view = level_metadata_route_view_current(Buddy_objnum);
	int pose[3], found = 0;
	if (view && view->live_switch_center_hit && view->segment_center(view->user, middle, pose)) {
		for (int tm = 1; tm < NumTextures && !found; ++tm) {
			texture = tm;
			if (view->wall_is_shootable_trigger(view->user, source) &&
			    view->live_switch_center_hit(view->user, middle, pose, source, nullptr)) found = tm;
		}
	}
	check("countdown_live_switch", found != 0);
	Results["fixture"] = { start, middle, center, front, rear, gate, source, trigger, found };
	auto update = []() {
		for (int i = 0; i < 8; ++i) {
			GameTime64 += FrameTime;
			escort_route_monitor_completion();
		}
	};
	auto selected = [&]() {
		return Escort_route_goal.active && Escort_route_goal.objective_wall == source &&
		       Escort_route_goal.target_seg == middle && Escort_special_goal == ESCORT_GOAL_ENERGYCEN;
	};
	auto path = [&]() {
		Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
		escort_create_path_to_goal(bot);
	};
	if (alcove) {
		Control_center_destroyed = 0;
		ControlCenterTriggers.num_links = 0;
		int rescue = -1;
		for (int i = 0; i <= Highest_object_index; ++i) {
			if (Objects[i].type == OBJ_HOSTAGE)
				Objects[i].flags |= OF_SHOULD_BE_DEAD;
			if (Objects[i].type == OBJ_POWERUP && !(Objects[i].flags & OF_SHOULD_BE_DEAD))
				rescue = i;
		}
		check("alcove_rescue_fixture", rescue >= 0);
		if (rescue < 0) return;
		Objects[rescue].type = OBJ_HOSTAGE;
		place(&Objects[rescue], center);
		int hidden = -1;
		for (int i = 0; i < Num_wall_anims; ++i)
			if (WallAnims[i].flags & WCF_HIDDEN) {
				hidden = i;
				break;
			}
		check("alcove_fixture", hidden >= 0 && Num_open_doors < MAX_DOORS && found);
		if (hidden < 0 || Num_open_doors >= MAX_DOORS || !found) return;
		set_escort_special_goal(KEY_0);
		for (int w : { front, rear }) {
			Walls[w].clip_num = hidden;
			Walls[w].flags = WALL_DOOR_AUTO;
			Walls[w].state = WALL_DOOR_CLOSED;
			Walls[w].keys = KEY_NONE;
			escort_route_notify_wall_changed(w);
		}
		place(bot, middle);
		place(ConsoleObject, middle);
		const auto spawn = ConsoleObject->pos;
		// Recess the switch behind the only entrance to the starting room.
		const int far = Side_opposite[enter];
		vms_vector nearpt, farpt, delta;
		compute_center_point_on_side(&nearpt, &Segments[start], enter);
		compute_center_point_on_side(&farpt, &Segments[start], far);
		vm_vec_sub(&delta, &nearpt, &farpt);
		vm_vec_scale(&delta, F1_0 * 7 / 8);
		for (int i = 0; i < 4; ++i)
			vm_vec_add2(&Vertices[Segments[start].verts[Side_to_verts[far][i]]], &delta);
		validate_segment(&Segments[start]);
		Segments[middle].sides[panel].wall_num = -1;
		Segments[start].sides[far].wall_num = source;
		Walls[source].segnum = start;
		Walls[source].sidenum = far;
		Segments[start].sides[far].tmap_num2 = found;
		escort_route_notify_wall_changed(source);
		set_escort_special_goal(KEY_6);
		path();
		update();
		path();
		check("opening_hidden_first", Escort_special_goal == ESCORT_GOAL_HOSTAGE && Escort_route_goal.active && Escort_route_goal.objective_wall == rear);
		auto &opening = ActiveDoors[Num_open_doors++];
		opening = {};
		opening.n_parts = 1;
		opening.front_wallnum[0] = front;
		opening.back_wallnum[0] = rear;
		for (int w : { front, rear }) {
			Walls[w].state = WALL_DOOR_OPENING;
			escort_route_notify_wall_changed(w);
		}
		update();
		check("opening_hidden_waits", Escort_special_goal == ESCORT_GOAL_HOSTAGE && !Escort_route_goal.active);
		const auto waiting = escort_route_energy_search_count();
		update();
		check("opening_hidden_idle", escort_route_energy_search_count() == waiting);
		for (int w : { front, rear }) {
			Walls[w].flags |= WALL_DOOR_OPENED;
			escort_route_note_door_opened(w);
		}
		update();
		path();
		check("opening_hidden_to_switch", Escort_special_goal == ESCORT_GOAL_HOSTAGE && Escort_route_goal.active &&
		                                      Escort_route_goal.objective_wall == source && Escort_goal_index == rescue);
		check("opening_hidden_once", escort_route_energy_search_count() == waiting + 1);
		--Num_open_doors;
		check("alcove_player_fixed", spawn.x == ConsoleObject->pos.x && spawn.y == ConsoleObject->pos.y &&
		                                 spawn.z == ConsoleObject->pos.z && ConsoleObject->segnum == middle);
		return;
	}
	auto settle = [&]() {
		Walls[rear].state = WALL_DOOR_OPENING;
		Walls[front].state = WALL_DOOR_OPEN;
		escort_route_notify_door_finished_opening(front, rear);
		Walls[rear].state = WALL_DOOR_WAITING;
		escort_route_notify_door_finished_opening(rear, front);
		Walls[rear].state = WALL_DOOR_OPEN;
	};
	set_escort_special_goal(KEY_0);
	set_escort_special_goal(KEY_2);
	update();
	path();
	Results["selection"] = { Escort_route_goal.active, Escort_route_goal.objective_wall,
		                     Escort_route_goal.target_seg, escort_get_route_goal_path_endpoint_seg(),
		                     Escort_special_goal, Escort_route_goal.activation_kind };
	check("countdown_complete_switch_path", selected() && escort_get_route_goal_path_endpoint_seg() == middle);
	// Replacing an order can leave the next search pending or unsuccessful.
	// The old approach must stop before another path is requested.
	const auto &approach = bot->ctype.ai_info;
	check("station_has_path_before_replacement", approach.path_length > 0);
	set_escort_special_goal(KEY_1);
	check("replacement_releases_station_path", !approach.path_length && !approach.cur_path_index);
	set_escort_special_goal(KEY_2);
	update();
	path();
	check("station_rebuilds_after_replacement", selected() && approach.path_length > 0);
	const int return_length = approach.path_length;
	Ai_local_info[Buddy_objnum].mode = AIM_GOTO_PLAYER;
	set_escort_special_goal(KEY_1);
	check("replacement_preserves_return_path", approach.path_length == return_length);
	Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
	const int persistent = escort_goal_message_persistent();
	escort_set_goal_message_persistent(1);
	check("replacement_has_goal_message", escort_goal_message() != nullptr);
	set_escort_special_goal(KEY_0);
	check("cancel_releases_station_path", !approach.path_length && !approach.cur_path_index);
	escort_goal_message_frame();
	check("cancel_releases_goal_message", escort_goal_message() == nullptr);
	escort_set_goal_message_persistent(persistent);
	set_escort_special_goal(KEY_2);
	update();
	path();
	const auto jobs = escort_route_energy_search_count(), events = escort_get_route_wall_generation();
	settle();
	update();
	check("countdown_retains_live_switch", selected() && escort_route_energy_search_count() == jobs);
	check("countdown_keeps_notifications", escort_get_route_wall_generation() == events + 2);
	const auto dirty = escort_route_energy_search_count();
	escort_route_notify_wall_changed(front);
	update();
	check("countdown_real_change_requeries", selected() && escort_route_energy_search_count() == dirty + 1);
	path();
	const auto missing = escort_route_energy_search_count();
	texture = 0;
	settle();
	texture = found;
	update();
	check("countdown_rechecks_switch_line", selected() && escort_route_energy_search_count() == missing + 1);
	path();
	const auto short_path = escort_route_energy_search_count();
	bot->ctype.ai_info.path_length = 0;
	settle();
	update();
	check("countdown_rejects_partial_path", selected() && escort_route_energy_search_count() == short_path + 1);
	path();
	const auto multiple = escort_route_energy_search_count();
	const auto old_middle = Segment2s[middle].special;
	Segment2s[middle].special = SEGMENT_IS_FUELCEN;
	Num_fuelcenters = 2;
	Station[1].Type = SEGMENT_IS_FUELCEN;
	Station[1].segnum = middle;
	settle();
	update();
	check("countdown_prefers_nearer_center", escort_route_energy_search_count() == multiple + 1 &&
	                                             Escort_route_goal.active && Escort_route_goal.target_seg == middle &&
	                                             Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_ENERGY_CENTER);
	Segment2s[middle].special = old_middle;
	Num_fuelcenters = 1;
	escort_route_notify_wall_changed(front);
	update();
	path();
	check("countdown_restores_switch", selected() && escort_get_route_goal_path_endpoint_seg() == middle);

	// The closing midpoint blocks passage before the final texture is
	// available. A reversal must also wake the same station request.
	const auto old_front = Walls[front], old_rear = Walls[rear];
	int hidden = -1;
	for (int i = 0; i < Num_wall_anims; ++i)
		if (WallAnims[i].flags & WCF_HIDDEN) {
			hidden = i;
			break;
		}
	check("hidden_station_clip", hidden >= 0);
	if (hidden >= 0) {
		auto midpoint = [&]() {
			for (int w : { front, rear }) {
				Walls[w].flags = WALL_DOOR_AUTO;
				Walls[w].keys = KEY_NONE;
				Walls[w].state = WALL_DOOR_CLOSING;
				Walls[w].clip_num = hidden;
				escort_route_notify_wall_changed(w);
			}
			update();
		};
		const auto before_close = escort_route_energy_search_count();
		midpoint();
		// The completion monitor replaces the invalid approach with a
		// path back to the player, here in the same room as the bot.
		check("hidden_station_returns_to_player", approach.path_length == 1 && approach.hide_index >= 0 &&
		                                              approach.hide_index < MAX_POINT_SEGS &&
		                                              Point_segs[approach.hide_index].segnum == ConsoleObject->segnum &&
		                                              ConsoleObject->segnum != middle && !Escort_route_goal.active &&
		                                              Escort_special_goal == ESCORT_GOAL_ENERGYCEN &&
		                                              escort_route_energy_search_count() == before_close);
		Walls[front].state = Walls[rear].state = WALL_DOOR_CLOSED;
		escort_route_note_door_closed(front);
		escort_route_note_door_closed(rear);
		update();
		check("hidden_station_one_search_on_close", escort_route_energy_search_count() == before_close + 1);
		const auto restore = [&]() {
			Walls[front] = old_front;
			Walls[rear] = old_rear;
			escort_route_notify_wall_changed(front);
			escort_route_notify_wall_changed(rear);
			update();
			path();
		};
		restore();
		const auto before_reversal = escort_route_energy_search_count();
		midpoint();
		restore();
		check("hidden_station_reversal", selected() && escort_route_energy_search_count() == before_reversal + 1);
		midpoint();
		set_escort_special_goal(KEY_0);
		Walls[front] = old_front;
		Walls[rear] = old_rear;
		update();
		check("hidden_station_cancel", Escort_special_goal != ESCORT_GOAL_ENERGYCEN && !Escort_route_goal.active);
		set_escort_special_goal(KEY_2);
		update();
		path();
		check("hidden_station_reissue", selected());
	}
	const auto changed = escort_route_energy_search_count();
	Walls[gate].flags |= WALL_DOOR_OPENED;
	escort_route_notify_wall_changed(gate);
	settle();
	update();
	check("countdown_does_not_cancel_open_gate", escort_route_energy_search_count() == changed + 1 &&
	                                                 Escort_route_goal.active && Escort_route_goal.target_seg == center);

	// Reuse the three-room fixture with an ordinary blue entrance
	// and a hostage behind the switch. Only the last animation frame
	// can be ignored, and only while the same shot still works.
	set_escort_special_goal(KEY_0);
	Control_center_destroyed = 0;
	ControlCenterTriggers.num_links = 0;
	Walls[gate].flags &= ~WALL_DOOR_OPENED;
	for (int face : { front, rear }) {
		Walls[face].keys = KEY_BLUE;
		Walls[face].flags = WALL_DOOR_AUTO | WALL_DOOR_OPENED;
		Walls[face].state = WALL_DOOR_OPENING;
	}
	Players[Player_num].flags |= PLAYER_FLAGS_BLUE_KEY;
	int rescue = -1;
	for (int i = 0; i <= Highest_object_index; ++i) {
		if (Objects[i].type == OBJ_HOSTAGE)
			Objects[i].flags |= OF_SHOULD_BE_DEAD;
		if (Objects[i].type == OBJ_POWERUP && !(Objects[i].flags & OF_SHOULD_BE_DEAD))
			rescue = i;
	}
	check("keyed_rescue_fixture", rescue >= 0);
	if (rescue < 0) return;
	Objects[rescue].type = OBJ_HOSTAGE;
	place(&Objects[rescue], center);
	set_escort_special_goal(KEY_6);
	path();
	update();
	path();
	const auto rescue_selected = [&]() {
		return Escort_special_goal == ESCORT_GOAL_HOSTAGE && Escort_route_goal.active &&
		       Escort_route_goal.objective_wall == source && Escort_goal_index == rescue;
	};
	check("keyed_rescue_switch", rescue_selected());
	const auto before = escort_route_energy_search_count();
	const auto generation = escort_get_route_wall_generation();
	Walls[front].state = WALL_DOOR_WAITING;
	escort_route_notify_door_finished_opening(front, rear);
	Walls[rear].state = WALL_DOOR_WAITING;
	escort_route_notify_door_finished_opening(rear, front);
	update();
	check("keyed_rescue_retains_switch", rescue_selected() && escort_route_energy_search_count() == before);
	check("keyed_rescue_keeps_events", escort_get_route_wall_generation() == generation + 2);
	texture = 0;
	escort_route_notify_door_finished_opening(front, rear);
	texture = found;
	update();
	check("keyed_rescue_rechecks_obstructed_switch", escort_route_energy_search_count() > before);

	// A carrier behind the switch cannot promise a drop at the cap.
	set_escort_special_goal(KEY_0);
	int carrier = -1;
	for (int i = 0; i <= Highest_object_index; ++i) {
		const auto &item = Objects[i];
		if (item.type == OBJ_ROBOT && !Robot_info[item.id].boss_flag && !Robot_info[item.id].companion) {
			carrier = i;
			break;
		}
	}
	check("carrier_fixture", carrier >= 0);
	if (carrier < 0) return;
	auto &owner = Objects[carrier];
	place(&owner, center);
	owner.contains_type = OBJ_POWERUP;
	owner.contains_id = POW_ENERGY;
	owner.contains_count = 1;
	owner.matcen_creator = 0;
	Players[Player_num].energy = i2f(100);
	set_escort_special_goal(KEY_1);
	path();
	update();
	check("carrier_waits_at_cap", Escort_special_goal == ESCORT_GOAL_ENERGY && !Escort_route_goal.active && Escort_goal_index < 0);
	const auto paused = escort_route_energy_search_count();
	update();
	check("carrier_quiet_at_cap", paused == escort_route_energy_search_count());
	Players[Player_num].energy = i2f(99);
	update();
	path();
	check("carrier_resumes_below_cap", Escort_special_goal == ESCORT_GOAL_ENERGY && Escort_route_goal.active &&
	                                       Escort_goal_index == carrier && Escort_route_goal.objective_wall == source);
	Players[Player_num].energy = i2f(100);
	update();
	check("carrier_waits_again", Escort_special_goal == ESCORT_GOAL_ENERGY && !Escort_route_goal.active);
	set_escort_special_goal(KEY_0);
	Players[Player_num].energy = i2f(99);
	update();
	check("carrier_cancel_wins", Escort_special_goal != ESCORT_GOAL_ENERGY && !Escort_route_goal.active);
	Players[Player_num].energy = i2f(100);
	set_escort_special_goal(KEY_1);
	path();
	update();
	check("carrier_reissued_at_cap", Escort_special_goal == ESCORT_GOAL_ENERGY && !Escort_route_goal.active);
	// An authored carrier in the first room is still conditional.
	set_escort_special_goal(KEY_0);
	place(&owner, start);
	set_escort_special_goal(KEY_1);
	path();
	update();
	check("reachable_carrier_waits", Escort_special_goal == ESCORT_GOAL_ENERGY &&
	                                     Escort_goal_index < 0 && !Escort_route_goal.active);
	const auto before_drop = escort_route_energy_search_count();
	update();
	check("reachable_carrier_idle", escort_route_energy_search_count() == before_drop);
	Players[Player_num].energy = i2f(99);
	update();
	path();
	check("reachable_carrier_resumes", Escort_special_goal == ESCORT_GOAL_ENERGY &&
	                                       Escort_goal_index == carrier && escort_route_energy_search_count() == before_drop + 1);

	// A reachable loose pickup is preferable to a conditional drop.
	set_escort_special_goal(KEY_0);
	auto &loose = Objects[rescue];
	loose.type = OBJ_POWERUP;
	loose.id = POW_ENERGY;
	place(&loose, middle);
	set_escort_special_goal(KEY_1);
	path();
	check("loose_before_carrier", Escort_goal_index == rescue && !Escort_route_goal.active);
	set_escort_special_goal(KEY_0);
	// A loose item behind the switch is the only option at the cap.
	// When the nearby carrier becomes eligible it needs no switch.
	place(&loose, center);
	Players[Player_num].energy = i2f(100);
	set_escort_special_goal(KEY_1);
	path();
	update();
	path();
	check("capped_remote_pickup", Escort_goal_index == rescue && Escort_route_goal.active && Escort_route_goal.objective_wall == source);
	Players[Player_num].energy = i2f(99);
	update();
	path();
	check("prefer_local_carrier", Escort_goal_index == carrier && Escort_route_goal.active &&
	                                  Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_RESOURCE_CARRIER);
	const auto direct_jobs = escort_route_energy_search_count();
	update();
	check("local_carrier_stable", escort_route_energy_search_count() == direct_jobs && Escort_goal_index == carrier);
	Players[Player_num].energy = i2f(100);
	update();
	path();
	check("restore_remote_pickup", Escort_goal_index == rescue && Escort_route_goal.active && Escort_route_goal.objective_wall == source);
	place(&owner, center);
	Players[Player_num].energy = i2f(99);
	update();
	path();
	check("remote_carrier_keeps_pickup", Escort_goal_index == rescue);
	place(&owner, start);
	update();
	path();
	check("moved_carrier_avoids_switch", Escort_goal_index == carrier && Escort_route_goal.active &&
	                                         Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_RESOURCE_CARRIER);
	set_escort_special_goal(KEY_0);
	loose.flags |= OF_SHOULD_BE_DEAD;
	Players[Player_num].energy = i2f(100);
	set_escort_special_goal(KEY_1);
	path();
	update();
	check("retired_pickup_ignored", Escort_special_goal == ESCORT_GOAL_ENERGY && Escort_goal_index < 0);

	// Isolate the carrier. A loose pickup elsewhere in the mine can
	// legitimately require another pass for remote switches.
	set_escort_special_goal(KEY_0);
	for (int i = 0; i <= Highest_object_index; ++i)
		if (Objects[i].type == OBJ_POWERUP && Objects[i].id == POW_ENERGY)
			Objects[i].flags |= OF_SHOULD_BE_DEAD;
	const auto before_wait = escort_route_energy_search_count();
	set_escort_special_goal(KEY_1);
	path();
	update();
	check("reachable_carrier_single_pass", Escort_special_goal == ESCORT_GOAL_ENERGY && Escort_goal_index < 0 &&
	                                           !Escort_route_goal.active && escort_route_energy_search_count() == before_wait + 1);

	/* Give the isolated owner a distinct definition so no other robot
	 * can become eligible when its configured contents change. */
	set_escort_special_goal(KEY_0);
	const int new_id = N_robot_types;
	check("definition_carrier_fixture", new_id < MAX_ROBOT_TYPES);
	if (new_id >= MAX_ROBOT_TYPES) return;
	Robot_info[new_id] = Robot_info[owner.id];
	++N_robot_types;
	owner.id = static_cast<ubyte>(new_id);
	owner.contains_count = 0;
	auto &definition = Robot_info[new_id];
	definition.contains_type = OBJ_POWERUP;
	definition.contains_id = POW_ENERGY;
	definition.contains_count = 1;
	definition.contains_prob = 15;
	// Remove retired supplies from the legacy existence lookup too.
	for (int i = Highest_object_index; i >= 0; --i)
		if (Objects[i].type == OBJ_POWERUP && Objects[i].id == POW_ENERGY)
			obj_delete(i);
	Players[Player_num].energy = i2f(99);
	set_escort_special_goal(KEY_1);
	path();
	update();
	check("random_definition_is_unavailable", Escort_goal_index != carrier);

	set_escort_special_goal(KEY_0);
	definition.contains_prob = 16;
	Players[Player_num].energy = i2f(100);
	set_escort_special_goal(KEY_1);
	path();
	update();
	check("definition_carrier_waits_at_cap", Escort_special_goal == ESCORT_GOAL_ENERGY && !Escort_route_goal.active);
	const auto definition_wait = escort_route_energy_search_count();
	update();
	check("definition_carrier_wait_is_quiet", escort_route_energy_search_count() == definition_wait);
	Players[Player_num].energy = i2f(99);
	update();
	path();
	check("definition_energy_carrier_wakes", Escort_goal_index == carrier && Escort_route_goal.active &&
	                                             Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_RESOURCE_CARRIER &&
	                                             escort_route_energy_search_count() == definition_wait + 1);

	set_escort_special_goal(KEY_0);
	for (int i = Highest_object_index; i >= 0; --i)
		if (Objects[i].type == OBJ_POWERUP && Objects[i].id == POW_SHIELD_BOOST)
			obj_delete(i);
	definition.contains_id = POW_SHIELD_BOOST;
	Players[Player_num].shields = ConsoleObject->shields = i2f(99);
	set_escort_special_goal(KEY_3);
	path();
	update();
	path();
	check("definition_shield_carrier_is_selected", Escort_goal_index == carrier && Escort_route_goal.active &&
	                                                   Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_RESOURCE_CARRIER);

	set_escort_special_goal(KEY_0);
	definition.contains_id = POW_ENERGY;
	Players[Player_num].energy = i2f(100);
	set_escort_special_goal(KEY_1);
	path();
	update();
	obj_delete(carrier);
	--N_robot_types;
	update();
	check("carrier_removal_ends_wait", Escort_special_goal != ESCORT_GOAL_ENERGY && !Escort_route_goal.active);
}

// Build an isolated corridor with a reciprocal wall at the last portal.
static void add_fixture_wall(int room, int side, int wall_type)
{
	Segments[room].sides[side].wall_num = Num_walls;
	auto &door = Walls[Num_walls++];
	door = {};
	door.type = wall_type;
	door.keys = KEY_NONE;
	door.segnum = room;
	door.sidenum = side;
	door.linked_wall = -1;
	door.trigger = -1;
}

// Each section specifies right and left (x, z) coordinates.
static bool add_corridor(const int sections[][4], int count, int wall_type)
{
	const int start = Num_segments, goal = start + count - 2;
	const int first = Num_vertices;
	if (goal >= MAX_SEGMENTS || first + count * 4 > MAX_VERTICES || Num_walls + 2 > MAX_WALLS) {
		check("corridor_capacity", false);
		return false;
	}
	for (int section = 0; section < count; ++section) {
		const auto &edge = sections[section];
		for (int corner = 0; corner < 4; ++corner) {
			const int k = corner < 2 ? 0 : 2;
			Vertices[Num_vertices++] = { edge[k] * F1_0, (corner == 0 || corner == 3 ? 10 : -10) * F1_0, edge[k + 1] * F1_0 };
		}
	}
	Highest_vertex_index = Num_vertices - 1;
	Num_segments += count - 1;
	Highest_segment_index = goal;
	for (int room = start; room <= goal; ++room) {
		auto &seg = Segments[room];
		seg = {};
		Segment2s[room] = {};
		seg.objects = -1;
		for (int j = 0; j < 8; ++j)
			seg.verts[j] = first + 4 * (room - start) + j;
		for (int j = 0; j < 6; ++j) {
			seg.children[j] = -1;
			seg.sides[j].wall_num = -1;
		}
		if (room != goal) seg.children[4] = room + 1;
		if (room != start) seg.children[5] = room - 1;
	}
	for (int room : { goal - 1, goal }) {
		const int side = room != goal ? 4 : 5;
		add_fixture_wall(room, side, wall_type);
	}
	for (int room = start; room <= goal; ++room)
		validate_segment(&Segments[room]);
	return true;
}

// Four open cells meet at a longitudinal edge. The shaft has
// room for both ships along the seam, but no room at a cell center.
static bool add_split_shaft(int width, int mouth)
{
	const int start = Num_segments, first = Num_vertices;
	if (start + 12 > MAX_SEGMENTS || first + 36 > MAX_VERTICES) {
		check("shaft_capacity", false);
		return false;
	}
	const int z[] = { -40, 0, 20, 60 };
	for (int i = 0; i < 4; ++i) {
		const int r = (i == 1 || i == 2) ? width : mouth;
		for (int y = -1; y <= 1; ++y)
			for (int x = -1; x <= 1; ++x)
				Vertices[Num_vertices++] = { x * r * F1_0, y * r * F1_0, z[i] * F1_0 };
	}
	Highest_vertex_index = Num_vertices - 1;
	Num_segments += 12;
	Highest_segment_index = Num_segments - 1;
	for (int i = 0; i < 12; ++i) {
		const int room = start + i, layer = i / 4, x = i % 2, y = i / 2 % 2;
		auto &cell = Segments[room];
		cell = {};
		cell.objects = -1;
		const int corner[] = { 4, 1, 0, 3 };
		for (int j = 0; j < 8; ++j)
			cell.verts[j] = first + (layer + j / 4) * 9 + y * 3 + x + corner[j % 4];
		for (auto &side : cell.sides)
			side.wall_num = -1;
		cell.children[0] = x ? room - 1 : -1;
		cell.children[1] = y ? -1 : room + 2;
		cell.children[2] = x ? -1 : room + 1;
		cell.children[3] = y ? room - 2 : -1;
		cell.children[4] = layer == 2 ? -1 : room + 4;
		cell.children[5] = layer == 0 ? -1 : room - 4;
	}
	for (int i = start; i < Num_segments; ++i)
		validate_segment(&Segments[i]);
	return true;
}

static void split_shaft(object *bot, int width, int mouth)
{
	const int start = Num_segments;
	if (!add_split_shaft(width, mouth)) return;
	place(bot, start);
	place(ConsoleObject, start);
	int pickup = -1;
	for (int i = 0; i <= Highest_object_index; ++i)
		if (Objects[i].type == OBJ_POWERUP && !(Objects[i].flags & OF_SHOULD_BE_DEAD))
			pickup = i;
	check("shaft_item", pickup >= 0);
	if (pickup < 0) return;
	Objects[pickup].id = POW_SHIELD_BOOST;
	place(&Objects[pickup], start + 8);
	check("shaft_view", level_metadata_prepare_guidebot_path_view(Buddy_objnum) &&
	                        level_metadata_guidebot_side_excludes_hull(start, 4));
	set_escort_special_goal(KEY_0);
	set_escort_special_goal(KEY_3);
	Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
	escort_create_path_to_goal(bot);
	for (int i = 0; i < 64; ++i) {
		GameTime64 += FrameTime;
		escort_route_monitor_completion();
	}
	const auto &ai = bot->ctype.ai_info;
	if (width < 6) {
		check(width == 4 ? "shaft_too_small" : "shaft_taper_clips", Escort_goal_index != pickup && !Escort_route_goal.active);
		return;
	}
	const bool selected = Escort_special_goal == ESCORT_GOAL_SHIELD && Escort_goal_index == pickup &&
	                      ai.hide_index >= 0 && ai.path_length == 5 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("shaft_selected", selected);
	if (!selected) return;
	auto *p = Point_segs + ai.hide_index;
	check("shaft_rooms", p[0].segnum == start && p[1].segnum == start && p[2].segnum == start + 4 &&
	                         p[3].segnum == start + 8 && p[4].segnum == start + 8);
	for (const auto *actor : { bot, ConsoleObject }) {
		bool clear = true;
		for (int i = 1; i < 5; ++i) {
			fvi_query q{};
			fvi_info hit{};
			q.p0 = &p[i - 1].point;
			q.p1 = &p[i].point;
			q.startseg = p[i - 1].segnum;
			q.rad = actor->size;
			q.thisobjnum = actor - Objects;
			clear &= find_vector_intersection(&q, &hit) == HIT_NONE && hit.hit_seg == p[i].segnum;
		}
		check(actor == bot ? "shaft_companion" : "shaft_pilot", clear);
	}
}

// The marked door is five units past the entrance. The room center
// intersects the door, but both ships fit just inside the entrance.
static void hidden_door_stop(object *bot)
{
	const int start = Num_segments, room = start + 1;
	const int edges[][4] = {
		{ 14, -20, -14, -20 },
		{ 14, 0, -14, 0 },
		{ 14, 5, -14, 5 },
		{ 14, 25, -14, 25 }
	};
	if (!add_corridor(edges, 4, WALL_DOOR)) return;
	const int front = Num_walls - 2;
	int clip = -1;
	for (int i = 0; i < Num_wall_anims; ++i)
		if (WallAnims[i].flags & WCF_HIDDEN) {
			clip = i;
			break;
		}
	check("hidden_stop_clip", clip >= 0);
	if (clip < 0) return;
	for (int w : { front, front + 1 }) {
		Walls[w].clip_num = clip;
		Walls[w].flags = WALL_DOOR_AUTO;
	}
	place(bot, start);
	place(ConsoleObject, start);
	guidebot_routing_restore_mode(GUIDEBOT_ROUTING_ENHANCED);
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_EXIT);
	Escort_special_goal = ESCORT_GOAL_UNSPECIFIED;
	auto &goal = Escort_route_goal;
	goal = {};
	goal.active = 1;
	goal.target_seg = goal.guidance_seg = goal.objective_seg = room;
	goal.objective_kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	goal.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	goal.guidance_mode = ESCORT_ROUTE_GUIDANCE_REACH_HIDDEN_DOOR;
	goal.objective_wall = front;
	goal.objective_side = 4;
	goal.objective_trigger = -1;
	object ship = *ConsoleObject;
	ship.segnum = room;
	vms_vector center, mouth;
	compute_segment_center(&center, &Segments[room]);
	compute_center_point_on_side(&mouth, &Segments[room], 4);
	ship.pos = center;
	check("hidden_stop_overlap", route_object_intersects_blocking_wall(&ship));

	const auto path = [&]() -> point_seg * {
		if (!level_metadata_prepare_guidebot_path_view(Buddy_objnum)) return nullptr;
		create_guidebot_route_path_to_segment(bot, room, 16, 1);
		const auto &ai = bot->ctype.ai_info;
		if (ai.hide_index < 0 || ai.path_length != 2 || ai.hide_index + 2 > MAX_POINT_SEGS) return nullptr;
		auto *p = Point_segs + ai.hide_index;
		return p[0].segnum == start && p[1].segnum == room ? p : nullptr;
	};
	auto *p = path();
	check("hidden_stop_path", p != nullptr);
	if (!p) return;
	ship.pos = p[1].point;
	check("hidden_stop_inside", ship.pos.z > 0 && ship.pos.z < center.z && !route_object_intersects_blocking_wall(&ship));
	check("hidden_stop_both_hulls", guidebot_route_legs_clear(bot, p, 2));
	const auto stop = ship.pos;
	Walls[front].state = WALL_DOOR_CLOSING;
	auto *closing = path();
	check("hidden_stop_closing", closing && vm_vec_equal(&closing[1].point, &stop));
	Walls[front].state = WALL_DOOR_CLOSED;
	fvi_query query{};
	fvi_info hit{};
	query.p0 = &ship.pos;
	query.p1 = &mouth;
	query.startseg = room;
	query.rad = ship.size;
	query.thisobjnum = ConsoleObject - Objects;
	check("hidden_stop_contact", find_vector_intersection(&query, &hit) == HIT_WALL &&
	                                 hit.hit_side_seg == room && hit.hit_side == 4 && goal.objective_wall == front &&
	                                 Walls[front].state == WALL_DOOR_CLOSED && !(Walls[front].flags & WALL_DOOR_OPENED));
	const auto unchanged = [&]() {
		auto *points = path();
		return points && vm_vec_equal(&points[1].point, &center);
	};
	goal.guidance_mode = ESCORT_ROUTE_GUIDANCE_REACH_SWITCH_AREA;
	goal.door_requires_shot = 1;
	check("hidden_stop_shot", unchanged());
	goal.guidance_mode = ESCORT_ROUTE_GUIDANCE_REACH_HIDDEN_DOOR;
	goal.door_requires_shot = 0;
	Walls[front].flags |= WALL_DOOR_LOCKED;
	check("hidden_stop_locked", unchanged());
	Walls[front].flags &= ~WALL_DOOR_LOCKED;
	Walls[front].keys = KEY_BLUE;
	check("hidden_stop_key", unchanged());
	Walls[front].keys = KEY_NONE;
	check("hidden_stop_capacity", Num_triggers < MAX_TRIGGERS);
	if (Num_triggers < MAX_TRIGGERS) {
		Walls[front].trigger = Num_triggers++;
		Triggers[Num_triggers - 1] = {};
		Triggers[Num_triggers - 1].type = TT_OPEN_DOOR;
		check("hidden_stop_trigger", unchanged());
		Walls[front].trigger = -1;
	}
	Walls[front].flags |= WALL_DOOR_OPENED;
	check("hidden_stop_open", unchanged());
	Walls[front].flags &= ~WALL_DOOR_OPENED;
	goal.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_NONE;
	check("hidden_stop_other", unchanged());

	const auto saved = goal;
	const auto door = Walls[front];
	goal.objective_kind = LEVEL_METADATA_ROUTE_BLASTABLE_WALL;
	goal.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL;
	goal.guidance_mode = ESCORT_ROUTE_GUIDANCE_REACH_SWITCH_AREA;
	Walls[front].type = WALL_BLASTABLE;
	Walls[front].hps = WALL_HPS;
	auto *wall = path();
	check("blast_stop_fit", wall && guidebot_route_legs_clear(bot, wall, 2));
	if (wall) {
		const auto &point = wall[1].point;
		const int pose[3] = { point.x, point.y, point.z };
		const auto *view = level_metadata_route_view_current(Buddy_objnum);
		check("blast_stop_aim", view && view->wall_shootable_from_live_pose &&
		                            view->wall_shootable_from_live_pose(view->user, room, pose, front) &&
		                            goal.objective_wall == front && Walls[front].hps == WALL_HPS);
	}
	goal.switch_firing_position_available = 1;
	check("blast_stop_prepared", unchanged());
	goal.switch_firing_position_available = 0;
	goal.requires_phoenix = 1;
	check("blast_stop_special", unchanged());
	goal.requires_phoenix = 0;
	Walls[front].keys = KEY_RED;
	check("blast_stop_keyed", unchanged());
	Walls[front] = door;
	goal = saved;

	// An unkeyed door with a zero key field needs the player.
	// The actual objective is in a different room.
	const auto original = goal;
	goal.guidance_mode = ESCORT_ROUTE_GUIDANCE_NEAREST_PROGRESS_POINT;
	goal.frontier_player_openable_door = 1;
	goal.target_seg = goal.objective_seg = room + 1;
	goal.objective_kind = LEVEL_METADATA_ROUTE_REACTOR;
	goal.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR;
	goal.objective_wall = goal.objective_side = -1;
	Walls[front].keys = Walls[front + 1].keys = 0;
	check("frontier_stop_timed", unchanged());
	Walls[front].flags = Walls[front + 1].flags = 0;
	auto *frontier = path();
	check("frontier_stop_fit", frontier && vm_vec_equal(&frontier[1].point, &stop) &&
	                               guidebot_route_legs_clear(bot, frontier, 2));
	check("frontier_stop_goal", goal.target_seg == room + 1 && goal.guidance_seg == room &&
	                                goal.frontier_player_openable_door && Walls[front].state == WALL_DOOR_CLOSED);
	goal.frontier_player_openable_door = 0;
	check("frontier_stop_unconfirmed", unchanged());
	goal.frontier_player_openable_door = 1;
	Walls[front + 1].keys = KEY_BLUE;
	check("frontier_stop_reverse_key", unchanged());
	Walls[front + 1].keys = 0;
	Walls[front].flags |= WALL_DOOR_LOCKED;
	check("frontier_stop_locked", unchanged());
	Walls[front].flags &= ~WALL_DOOR_LOCKED;
	if (Num_triggers > 0) {
		Walls[front + 1].trigger = Num_triggers - 1;
		check("frontier_stop_trigger", unchanged());
		Walls[front + 1].trigger = -1;
	}
	// Once the player opens the door, the same order should
	// guide the player to the reactor without another request.
	const auto before = path();
	check("frontier_stop_before", before != nullptr);
	if (!before) return;
	auto &local = Ai_local_info[Buddy_objnum];
	local.mode = AIM_GOTO_OBJECT;
	Escort_goal_object = ESCORT_GOAL_CONTROLCEN;
	const auto tick = [&](int w) {
		escort_route_note_door_opened(w);
		escort_route_frame(bot, 0, 1);
		return goal.guidance_seg;
	};
	check("frontier_stop_closed", tick(front) == room);
	Walls[front + 1].state = WALL_DOOR_OPENING;
	Walls[front + 1].flags |= WALL_DOOR_OPENED;
	check("frontier_stop_opposite", tick(front + 1) == room);
	Walls[front].state = WALL_DOOR_OPENING;
	Walls[front].flags |= WALL_DOOR_OPENED;
	local.mode = AIM_GOTO_PLAYER;
	escort_route_note_door_opened(front);
	local.mode = AIM_GOTO_OBJECT;
	escort_route_frame(bot, 0, 1);
	check("frontier_stop_return", goal.guidance_seg == room);
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_END_OF_LEVEL);
	escort_route_note_door_opened(front);
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_EXIT);
	escort_route_frame(bot, 0, 1);
	check("frontier_stop_mode", goal.guidance_seg == room);
	check("frontier_stop_advanced", tick(front) == room + 1 && !goal.frontier_player_openable_door);
	const auto &next = bot->ctype.ai_info;
	check("frontier_stop_extended", next.hide_index >= 0 && next.path_length >= 3 &&
	                                    next.hide_index + next.path_length <= MAX_POINT_SEGS &&
	                                    Point_segs[next.hide_index + next.path_length - 1].segnum == room + 1 &&
	                                    guidebot_route_legs_clear(bot, Point_segs + next.hide_index, next.path_length));
	Walls[front].keys = Walls[front + 1].keys = KEY_NONE;
	goal = original;

	// Build the next order through the open door, then let the
	// same face stop admitting ships while that order is retained.
	auto &ai = bot->ctype.ai_info;
	auto &mode = Ai_local_info[Buddy_objnum].mode;
	mode = AIM_GOTO_OBJECT;
	goal.target_seg = goal.guidance_seg = goal.objective_seg = room + 1;
	goal.objective_wall = goal.objective_side = -1;
	goal.objective_kind = LEVEL_METADATA_ROUTE_EXIT;
	goal.guidance_mode = ESCORT_ROUTE_GUIDANCE_REACH_OBJECTIVE;
	for (int w : { front, front + 1 }) {
		Walls[w].state = WALL_DOOR_WAITING;
		Walls[w].flags = WALL_DOOR_AUTO | WALL_DOOR_OPENED;
	}
	check("hidden_reclose_view", level_metadata_prepare_guidebot_path_view(Buddy_objnum));
	create_guidebot_route_path_to_segment(bot, room + 1, 16, 1);
	const bool valid = ai.hide_index >= 0 && ai.path_length >= 3 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("hidden_reclose_path", valid && Point_segs[ai.hide_index + ai.path_length - 1].segnum == room + 1);
	if (!valid) return;
	const auto pending = [](int w) {
		escort_route_notify_wall_changed(w);
		return escort_get_route_pending_event_mask() != 0;
	};
	for (int w : { front, front + 1 }) Walls[w].state = WALL_DOOR_CLOSING;
	check("hidden_reclose_passable", !pending(front));
	for (int w : { front, front + 1 }) Walls[w].flags &= ~WALL_DOOR_OPENED;
	check("hidden_reclose_reverse", !pending(front + 1));
	mode = AIM_GOTO_PLAYER;
	check("hidden_reclose_return", !pending(front));
	mode = AIM_GOTO_OBJECT;
	const auto cursor = ai.cur_path_index;
	ai.cur_path_index = ai.path_length - 1;
	check("hidden_reclose_behind", !pending(front));
	ai.cur_path_index = cursor;
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_END_OF_LEVEL);
	check("hidden_reclose_other", !pending(front));
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_EXIT);
	Walls[front].keys = KEY_BLUE;
	check("hidden_reclose_key", !pending(front));
	Walls[front].keys = 0;
	check("hidden_reclose_ahead", pending(front));

	// The next hidden door may have a flyable illusion across its
	// entrance. Keep the stop clear on the far side of that opening.
	check("hidden_illusion_capacity", Num_walls + 2 <= MAX_WALLS);
	if (Num_walls + 2 > MAX_WALLS) return;
	add_fixture_wall(start, 4, WALL_ILLUSION);
	add_fixture_wall(room, 5, WALL_ILLUSION);
	for (int w : { front, front + 1 }) {
		Walls[w].state = WALL_DOOR_CLOSED;
		Walls[w].keys = KEY_NONE;
	}
	goal.target_seg = goal.objective_seg = goal.guidance_seg = room;
	goal.objective_wall = front;
	goal.objective_side = 4;
	goal.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	goal.objective_kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	goal.guidance_mode = ESCORT_ROUTE_GUIDANCE_REACH_HIDDEN_DOOR;
	auto *illusion = path();
	check("hidden_illusion_stop", illusion && vm_vec_equal(&illusion[1].point, &stop) && guidebot_route_legs_clear(bot, illusion, 2));
	Walls[Num_walls - 2].trigger = Num_triggers - 1;
	check("hidden_illusion_trigger", unchanged());
}

// The selected exit route crosses a bend that admits the companion
// but clips the ship before the approach is adjusted.
enum class ExitBend { Single,
	                  Closing,
	                  Paired,
	                  OneWay,
	                  Steep,
	                  Pair,
	                  Door,
	                  Chain,
	                  Touch,
	                  Return };

// A straight stretch can fit both ships at the room centers
// while a series of outward offsets leaves the ship in the wall.
static void narrow_passage(object *bot)
{
	constexpr int length = 29;
	const int start = Num_segments;
	int edges[length + 1][4];
	for (int i = 0; i <= length; ++i) {
		const int half = i == 0 || i >= length - 1 ? 10 : 6;
		edges[i][0] = half;
		edges[i][2] = -half;
		edges[i][1] = edges[i][3] = i * 24;
	}
	if (!add_corridor(edges, length + 1, WALL_OPEN)) return;
	place(bot, start);
	place(ConsoleObject, start);
	guidebot_routing_restore_mode(GUIDEBOT_ROUTING_ENHANCED);
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_EXIT);
	Escort_special_goal = ESCORT_GOAL_UNSPECIFIED;
	Escort_route_goal = {};
	Escort_route_goal.active = 1;
	Escort_route_goal.objective_kind = LEVEL_METADATA_ROUTE_POWERUP;
	const int target = start + length - 2;
	Escort_route_goal.target_seg = Escort_route_goal.guidance_seg = target;
	check("narrow_view", level_metadata_prepare_guidebot_path_view(Buddy_objnum));
	create_guidebot_route_path_to_segment(bot, target, 48, 1);
	const auto &ai = bot->ctype.ai_info;
	const bool ok = ai.hide_index >= 0 && ai.path_length >= length - 1 &&
	                ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("narrow_path", ok);
	if (!ok) return;
	auto *p = Point_segs + ai.hide_index;
	bool ordered = p[0].segnum == start && p[ai.path_length - 1].segnum == target;
	for (int j = 1; j < ai.path_length; ++j)
		ordered &= p[j].segnum == p[j - 1].segnum || p[j].segnum == p[j - 1].segnum + 1;
	check("narrow_rooms", ordered);
	check("narrow_clear", guidebot_route_legs_clear(bot, p, ai.path_length));
	vms_vector from, to;
	compute_segment_center(&from, &Segments[start]);
	compute_segment_center(&to, &Segments[target]);
	check("narrow_endpoints", vm_vec_equal(&p[0].point, &from) &&
	                              vm_vec_equal(&p[ai.path_length - 1].point, &to));
	auto stopped = *ConsoleObject;
	bool clear = true;
	for (int j = 1; j + 1 < ai.path_length; ++j) {
		stopped.segnum = p[j].segnum;
		stopped.pos = p[j].point;
		if (route_object_intersects_blocking_wall(&stopped))
			clear = false;
	}
	check("narrow_stops", clear);

	// A switch inside the same stretch protects its original crossing.
	if (Num_walls >= MAX_WALLS || Num_triggers >= MAX_TRIGGERS) {
		check("narrow_capacity", false);
		return;
	}
	const int edge = start + length / 2;
	add_fixture_wall(edge, 4, WALL_OPEN);
	const int trigger = Num_triggers++;
	Walls[Num_walls - 1].trigger = trigger;
	Triggers[trigger] = {};
	Triggers[trigger].type = TT_CLOSE_DOOR;
	Triggers[trigger].num_links = 1;
	Triggers[trigger].seg[0] = target;
	Triggers[trigger].side[0] = 4;
	check("narrow_trigger_view", level_metadata_prepare_guidebot_path_view(Buddy_objnum));
	create_guidebot_route_path_to_segment(bot, target, 48, 1);
	bool preserved = false;
	if (ai.hide_index >= 0 && ai.path_length >= length - 1 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS) {
		p = Point_segs + ai.hide_index;
		for (int j = 1; j < ai.path_length; ++j)
			if (p[j - 1].segnum == edge && p[j].segnum == edge + 1)
				preserved = p[j - 1].point.x > 0 && p[j].point.x > 0;
	}
	check("narrow_trigger", preserved);
}

// The outside offset can put consecutive points on the shared
// edge of two long parallel passages.
static void parallel_passages(object *bot)
{
	constexpr int length = 14;
	const int start = Num_segments;
	int a[length + 1][4], b[length + 1][4];
	for (int i = 0; i <= length; ++i) {
		const int z = i * 40;
		a[i][0] = b[i][2] = 10;
		a[i][2] = -10;
		b[i][0] = 30;
		a[i][1] = a[i][3] = b[i][1] = b[i][3] = z;
	}
	if (!add_corridor(a, length + 1, WALL_OPEN) || !add_corridor(b, length + 1, WALL_OPEN)) return;
	for (int i = start; i < start + length; ++i) {
		auto &left = Segments[i];
		auto &right = Segments[i + length];
		left.children[2] = i + length;
		right.children[0] = i;
		for (int j : { 0, 4 }) {
			right.verts[j + 3] = left.verts[j];
			right.verts[j + 2] = left.verts[j + 1];
		}
	}
	for (int i = start; i < start + 2 * length; ++i)
		validate_segment(&Segments[i]);
	place(bot, start);
	place(ConsoleObject, start);
	guidebot_routing_restore_mode(GUIDEBOT_ROUTING_ENHANCED);
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_EXIT);
	Escort_special_goal = ESCORT_GOAL_UNSPECIFIED;
	Escort_route_goal = {};
	Escort_route_goal.active = 1;
	const int target = start + length - 2;
	Escort_route_goal.target_seg = Escort_route_goal.guidance_seg = target;
	check("parallel_view", level_metadata_prepare_guidebot_path_view(Buddy_objnum));
	create_guidebot_route_path_to_segment(bot, target, 32, 1);
	const auto &ai = bot->ctype.ai_info;
	const bool ok = ai.hide_index >= 0 && ai.path_length >= length - 1 &&
	                ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("parallel_path", ok);
	if (!ok) return;
	auto *p = Point_segs + ai.hide_index;
	bool ordered = p[0].segnum == start && p[ai.path_length - 1].segnum == target;
	for (int j = 1; j < ai.path_length; ++j)
		ordered &= p[j].segnum == p[j - 1].segnum || p[j].segnum == p[j - 1].segnum + 1;
	check("parallel_rooms", ordered);
	check("parallel_clear", guidebot_route_legs_clear(bot, p, ai.path_length));
	vms_vector from, to;
	compute_segment_center(&from, &Segments[start]);
	compute_segment_center(&to, &Segments[target]);
	check("parallel_endpoints", vm_vec_equal(&p[0].point, &from) &&
	                                vm_vec_equal(&p[ai.path_length - 1].point, &to));

	// Keep every original room, including a fuel center that
	// the exit path only passes through.
	const int edge = start + 5;
	const auto recheck = [&]() -> bool {
		if (!level_metadata_prepare_guidebot_path_view(Buddy_objnum)) return false;
		create_guidebot_route_path_to_segment(bot, target, 32, 1);
		if (ai.hide_index < 0 || ai.path_length != length - 1 || ai.hide_index + ai.path_length > MAX_POINT_SEGS)
			return false;
		p = Point_segs + ai.hide_index;
		for (int j = 0; j < ai.path_length; ++j)
			if (p[j].segnum != start + j) return false;
		return guidebot_route_legs_clear(bot, p, ai.path_length);
	};
	Segment2s[edge].special = SEGMENT_IS_FUELCEN;
	check("parallel_fuel", recheck());
	Segment2s[edge].special = SEGMENT_IS_NOTHING;
	if (Num_walls >= MAX_WALLS || Num_triggers >= MAX_TRIGGERS) {
		check("parallel_capacity", false);
		return;
	}
	add_fixture_wall(edge, 4, WALL_ILLUSION);
	auto &face = Walls[Num_walls - 1];
	check("parallel_illusion", recheck());
	face.type = WALL_OPEN;
	check("parallel_open", recheck());
	face.keys = KEY_BLUE;
	check("parallel_key", !recheck());
	face.keys = KEY_NONE;
	face.flags = WALL_BUDDY_PROOF;
	check("parallel_flag", !recheck());
	face.flags = 0;

	// An intervening control must prevent a repair across the row.
	const int action = Num_triggers++;
	Walls[Num_walls - 1].trigger = action;
	Triggers[action] = {};
	Triggers[action].type = TT_CLOSE_DOOR;
	Triggers[action].num_links = 1;
	Triggers[action].seg[0] = target;
	Triggers[action].side[0] = 4;
	check("parallel_guard_view", level_metadata_prepare_guidebot_path_view(Buddy_objnum));
	create_guidebot_route_path_to_segment(bot, target, 32, 1);
	const bool valid = ai.hide_index >= 0 && ai.path_length >= length - 1 &&
	                   ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	bool protected_pair = false;
	if (valid) {
		p = Point_segs + ai.hide_index;
		for (int i = 1; i < ai.path_length; ++i)
			if (p[i - 1].segnum == edge && p[i].segnum == edge + 1)
				protected_pair = p[i - 1].point.x == 10 * F1_0 && p[i].point.x == 10 * F1_0;
	}
	check("parallel_trigger", protected_pair);
#ifdef DXX_XL_RUNTIME
	// Only a release on the outgoing face can be inset. The opposite
	// contact still belongs to the native speed boost handler.
	const int opposite = xl_navigation_contact_fixture(edge);
	const bool ready = opposite >= 0 && Num_walls < MAX_WALLS;
	check("release_fixture", ready);
	if (!ready) return;
	add_fixture_wall(edge + 1, 5, WALL_OPEN);
	auto &reverse = Walls[Num_walls - 1];
	reverse.trigger = opposite;
	const auto pair = [&]() {
		auto &release = Triggers[action];
		auto &boost = Triggers[opposite];
		release = {};
		boost = {};
		release.type = boost.type = 15;
		release.time = boost.time = -1;
		release.value = boost.value = 10;
		boost.num_links = 1;
		boost.seg[0] = edge;
		boost.side[0] = 4;
	};
	pair();
	const int player = Players[Player_num].objnum;
	check("release_clear", recheck());
	check("release_not_fired", !xl_speed_boost_active(player) && !xl_speed_boost_active(Buddy_objnum));
	Triggers[action].flags = TF_DISABLED;
	check("release_disabled", !recheck());
	Triggers[action].flags = 0;
	Triggers[action].time = 500;
	check("release_delayed", !recheck());
	pair();
	Triggers[opposite].flags = 32; // TF_SET_ORIENT
	check("release_rotating", !recheck());
	Triggers[opposite].flags = 0;
	Triggers[opposite].side[0] = 2;
	check("release_wrong_target", !recheck());
	pair();
	face.trigger = opposite;
	reverse.trigger = action;
	Triggers[opposite].seg[0] = edge + 1;
	Triggers[opposite].side[0] = 5;
	check("release_reverse", !recheck());
	face.trigger = action;
	reverse.trigger = opposite;
	pair();
	check("release_restored", recheck());
	check_trigger(&Segments[edge + 1], 5, player, 0);
	check("release_reverse_contact", xl_speed_boost_active(player) == -1 && !xl_speed_boost_player_locked());
	check_trigger(&Segments[edge], 4, player, 0);
	check("release_native", !xl_speed_boost_active(player) && !xl_speed_boost_player_locked());
#endif

	// The outbound side has no action. Only the return direction
	// opens the door at the fixed starting point.
	if (Num_walls + 3 > MAX_WALLS) {
		check("return_passage_capacity", false);
		return;
	}
	if (Segments[edge + 1].sides[5].wall_num < 0)
		add_fixture_wall(edge + 1, 5, WALL_OPEN);
	auto &inbound = Walls[Segments[edge + 1].sides[5].wall_num];
	face.trigger = -1;
	inbound.trigger = action;
	add_fixture_wall(start, 2, WALL_DOOR);
	add_fixture_wall(start + length, 0, WALL_DOOR);
	auto &opener = Triggers[action];
	opener = {};
	opener.type = TT_OPEN_DOOR;
	opener.num_links = 1;
	opener.seg[0] = start;
	opener.side[0] = 2;
	check("return_passage", recheck());
	check("return_still_closed", Walls[Num_walls - 1].state == WALL_DOOR_CLOSED &&
	                                 Walls[Num_walls - 2].state == WALL_DOOR_CLOSED);
	opener.type = TT_CLOSE_DOOR;
	check("return_closer", !recheck());
	opener.type = TT_OPEN_DOOR;
	opener.seg[0] = target;
	check("return_ahead", !recheck());
	opener.seg[0] = start;
	opener.flags = TF_DISABLED;
	check("return_disabled", !recheck());
	opener.flags = 0;
	Walls[Num_walls - 1].flags |= WALL_DOOR_LOCKED;
	check("return_locked", !recheck());
	Walls[Num_walls - 1].flags &= ~WALL_DOOR_LOCKED;
	const auto saved = Escort_route_goal;
	Escort_route_goal.objective_wall = Num_walls - 1;
	check("return_objective_wall", !recheck());
	Escort_route_goal = saved;
	Escort_route_goal.objective_trigger = action;
	check("return_objective_trigger", !recheck());
	Escort_route_goal = saved;
	opener.time = 500;
	check("return_delayed", !recheck());
	opener.time = -1;
	check("return_available", recheck());

	// Zero hit points can precede the clearance change by many ticks.
	const auto saved_face = face, saved_back = inbound;
	inbound.trigger = -1;
	face.type = inbound.type = WALL_BLASTABLE;
	face.hps = inbound.hps = -1;
	check("blast_pending", !recheck());
	face.flags = WALL_BLASTED;
	check("blast_reverse_pending", !recheck());
	inbound.flags = WALL_BLASTED;
	check("blast_open", recheck());
	face.flags |= WALL_DOOR_AUTO;
	check("blast_auto", recheck());
	inbound.flags |= WALL_DOOR_LOCKED;
	check("blast_locked", !recheck());
	inbound.flags = WALL_BLASTED;
	inbound.trigger = action;
	check("blast_trigger", !recheck());
	face = saved_face;
	inbound = saved_back;
#ifdef DXX_XL_RUNTIME
	// A native spawn contact changes the next respawn, never the
	// player's position or the requested destination.
	inbound.trigger = -1;
	face.trigger = action;
	opener.type = 28; // TT_SET_SPAWN
	opener.flags = TF_NO_MESSAGE;
	opener.num_links = 2;
	opener.seg[0] = start;
	opener.side[0] = 4;
	opener.seg[1] = target;
	opener.side[1] = 5;
	check("spawn_clear", recheck());
	opener.time = 500;
	check("spawn_delayed", !recheck());
	opener.time = -1;
	opener.flags |= TF_ONE_SHOT;
	check("spawn_once", !recheck());
	opener.flags = TF_DISABLED;
	check("spawn_disabled", !recheck());
	opener.flags = TF_NO_MESSAGE;
	face.keys = KEY_BLUE;
	check("spawn_locked", !recheck());
	face.keys = KEY_NONE;
	Escort_route_goal.objective_trigger = action;
	check("spawn_objective", !recheck());
	Escort_route_goal = saved;
	opener.type = 31; // TT_MASTER
	check("spawn_master", !recheck());
	opener.type = 28;
	opener.side[1] = MAX_SIDES_PER_SEGMENT;
	check("spawn_bad_link", !recheck());
	opener.side[1] = 5;
	inbound.trigger = opposite;
	check("spawn_opposing_boost", !recheck());
	inbound.trigger = -1;
	check("spawn_restored", recheck());
	check("spawn_not_fired", !xl_spawn_state_count());
	check_trigger(&Segments[edge], 4, player, 0);
	bool cycled = xl_spawn_state_count() == XL_SPAWN_SLOTS;
	for (int i = 0; i < XL_SPAWN_SLOTS; ++i) {
		xl_spawn_point point{};
		cycled &= xl_spawn_state_get(i, &point) && point.segment == opener.seg[i % 2] &&
		          point.side == opener.side[i % 2];
	}
	check("spawn_native", cycled);
#endif
}

#ifdef DXX_XL_RUNTIME
// Two turning boosts face down a narrowing passage. The leg into
// the bend can clip rock before the player reaches the second boost.
static void boost_bend(object *bot)
{
	const int start = Num_segments;
	const int sections[][4] = {
		{ 21, -35, -21, -35 },
		{ 21, -15, -21, -15 },
		{ 14, 0, -14, 0 },
		{ 13, 20, -29, 20 },
		{ 9, 46, -33, 46 },
		{ 9, 78, -33, 78 },
		{ 9, 116, -33, 116 }
	};
	const bool room = Num_walls + 4 <= MAX_WALLS && Num_triggers + 2 < 127 && Num_triggers + 2 <= MAX_TRIGGERS;
	check("boost_bend_capacity", room);
	if (!room || !add_corridor(sections, 7, WALL_OPEN)) return;
	const int first = Num_triggers;
	for (int i = 0; i < 2; ++i) {
		const int from = start + 1 + 2 * i;
		add_fixture_wall(from, 4, WALL_OPEN);
		Walls[Num_walls - 1].trigger = Num_triggers++;
		auto &boost = Triggers[first + i];
		boost = {};
		boost.type = 15;  // TT_SPEEDBOOST
		boost.flags = 32; // TF_SET_ORIENT
		boost.time = -1;
		boost.value = 3;
		boost.num_links = 1;
		boost.seg[0] = start + 3 + i;
		boost.side[0] = 4;
	}
	place(bot, start);
	place(ConsoleObject, start);
	Escort_route_goal = {};
	Escort_route_goal.active = 1;
	Escort_route_goal.target_seg = Escort_route_goal.guidance_seg = start + 5;
	Escort_route_goal.objective_wall = Escort_route_goal.objective_trigger = -1;
	int paths = 0;
	const auto clear = [&]() -> bool {
		if (!level_metadata_prepare_guidebot_path_view(Buddy_objnum)) return false;
		create_guidebot_route_path_to_segment(bot, start + 5, 16, 1);
		const auto &ai = bot->ctype.ai_info;
		if (ai.hide_index < 0 || ai.path_length != 6 || ai.hide_index + 6 > MAX_POINT_SEGS) return false;
		auto *path = Point_segs + ai.hide_index;
		for (int i = 0; i < 6; ++i)
			if (path[i].segnum != start + i) return false;
		++paths;
		return guidebot_route_legs_clear(bot, path, 6);
	};
	check("boost_bend_clear", clear());
	auto &enter = Triggers[first];
	auto &leave = Triggers[first + 1];
	enter.side[0] = 2;
	check("boost_bend_wrong_turn", !clear());
	enter.side[0] = 4;
	leave.flags |= TF_DISABLED;
	check("boost_bend_disabled", !clear());
	leave.flags = 32;
	enter.time = 500;
	check("boost_bend_delay", !clear());
	enter.time = -1;
	leave.num_links = 0;
	check("boost_bend_release", !clear());
	leave.num_links = 1;
	Escort_route_goal.objective_trigger = first;
	check("boost_bend_objective", !clear());
	Escort_route_goal.objective_trigger = -1;
	check("boost_bend_restored", clear());
	check("boost_bend_rooms", paths == 7);
	const int player = Players[Player_num].objnum;
	check("boost_bend_not_fired", !xl_speed_boost_active(player) && !xl_speed_boost_active(Buddy_objnum));
	check_trigger(&Segments[start + 1], 4, player, 0);
	check("boost_bend_contact", xl_speed_boost_active(player) == 1 && !xl_speed_boost_active(Buddy_objnum));
}
#endif

// Each timed door leads into a bend. Later doors must still fit
// when an earlier adjustment has already used the search budget.
static void generator_corridor(object *bot)
{
	constexpr int doors = 2;
	const int start = Num_segments;
	const int sections[][4] = {
		{ 14, 0, -14, 0 }, { 14, 20, -14, 20 }, { 9, 40, -9, 40 }, { 9, 60, -9, 60 }, { 14, 80, -14, 80 }, { 14, 100, -14, 100 }, { 9, 120, -9, 120 }, { 32, 140, 14, 140 }, { 14, 160, -14, 160 }, { 14, 180, -14, 180 }
	};
	const bool capacity = Num_walls + 2 * doors + 2 <= MAX_WALLS && Num_triggers < MAX_TRIGGERS && Num_triggers < 127;
	check("multi_generator_capacity", capacity);
	if (!capacity || !add_corridor(sections, 10, WALL_OPEN)) return;
	const int action = Num_triggers++;
	auto &maker = Triggers[action];
	maker = {};
	maker.type = TT_MATCEN;
	maker.time = -1;
	maker.num_links = 1;
	maker.seg[0] = start;
	Segment2s[start].special = SEGMENT_IS_ROBOTMAKER;
	const int first = Num_walls;
	for (int i = 0; i < doors; ++i) {
		const int room = start + 4 * i + 1;
		add_fixture_wall(room, 4, WALL_DOOR);
		add_fixture_wall(room + 1, 5, WALL_DOOR);
		auto &front = Walls[Num_walls - 2];
		auto &back = Walls[Num_walls - 1];
		front.flags = back.flags = WALL_DOOR_AUTO;
		front.controlling_trigger = back.controlling_trigger = -1;
		front.trigger = action;
	}
	place(bot, start);
	place(ConsoleObject, start);
	guidebot_routing_restore_mode(GUIDEBOT_ROUTING_ENHANCED);
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_EXIT);
	Escort_special_goal = ESCORT_GOAL_UNSPECIFIED;
	Escort_route_goal.active = 1;
	Escort_route_goal.target_seg = start + doors * 4;
	Escort_route_goal.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_NONE;
	Escort_route_goal.objective_wall = Escort_route_goal.objective_trigger = -1;
	check("multi_generator_view", level_metadata_prepare_guidebot_path_view(Buddy_objnum));
	create_guidebot_route_path_to_segment(bot, start + doors * 4, 64, 1);
	const auto &ai = bot->ctype.ai_info;
	const bool valid = ai.hide_index >= 0 && ai.path_length >= doors * 4 + 1 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS &&
	                   Point_segs[ai.hide_index + ai.path_length - 1].segnum == start + doors * 4;
	check("multi_generator_target", valid);
	if (!valid) return;
	auto *path = Point_segs + ai.hide_index;
	check("multi_generator_closed", !guidebot_route_legs_clear(bot, path, ai.path_length));
	for (int w = first; w < Num_walls; ++w) {
		Walls[w].state = WALL_DOOR_WAITING;
		Walls[w].flags |= WALL_DOOR_OPENED;
	}
	check("multi_generator_open", guidebot_route_legs_clear(bot, path, ai.path_length));
	Walls[first].flags = Walls[first + 1].flags = WALL_DOOR_AUTO;
	Walls[first].state = Walls[first + 1].state = WALL_DOOR_CLOSED;
	check("multi_generator_reclosed", !guidebot_route_legs_clear(bot, path, ai.path_length));
	check("multi_generator_attached", wall_trigger_index(Walls[first].trigger) == action &&
	                                      wall_trigger_index(Walls[first + 2].trigger) == action && !maker.flags);
}

static void exit_bend(object *bot, ExitBend kind, const std::string &prefix)
{
	const bool one_way = kind == ExitBend::OneWay;
	const bool paired = kind == ExitBend::Paired;
	const bool door = kind == ExitBend::Door || one_way || paired;
	const bool returning = kind == ExitBend::Return;
	const bool closing = kind == ExitBend::Closing;
	const bool touch = kind == ExitBend::Touch || returning || closing;
	// Moving the corner farther out obstructs several successive
	// waypoints. Individual and paired adjustments both fall short.
	// Use a shallow offset to put both switches on consecutive legs.
	// The steep bend enters a parallel passage. A midpoint
	// between a room center and its face still clips the corner.
	const int shift = closing ? 7 : kind == ExitBend::Steep ? 43
	                            : kind == ExitBend::Chain   ? 34
	                            : returning                 ? 4
	                                                        : 20;
	const int end = kind == ExitBend::Steep ? shift : 0;
	const int half = closing ? 9 : 12;
	const int start = Num_segments;
	const int sections[][4] = {
		{ 14, -35, -14, -35 },
		{ 14, -15, -14, -15 },
		{ half, 0, -half, 0 },
		{ shift + half, 20, shift - half, 20 },
		{ end + 14, 40, end - 14, 40 },
		{ end + 14, 60, end - 14, 60 }
	};
	// A longer offset needs both waypoints on a shared crossing
	// to shift together. Either one alone leaves a blocked approach.
	const int offset[][4] = {
		{ 14, -35, -14, -35 },
		{ 14, -15, -14, -15 },
		{ 9, 0, -9, 0 },
		{ 31, 20, 13, 20 },
		{ 36, 40, 8, 40 },
		{ 36, 60, 8, 60 }
	};
	if (!add_corridor(kind == ExitBend::Pair || kind == ExitBend::Touch ? offset : sections, 6, WALL_OPEN)) return;
	const auto verify = [&](const char *name, bool ok) { check((prefix + name).c_str(), ok); };
	if (returning) {
		for (int wall_num = Num_walls - 2; wall_num < Num_walls; ++wall_num) {
			Walls[wall_num].type = WALL_DOOR;
			Walls[wall_num].flags = WALL_DOOR_OPENED;
		}
	}
	const int remote = Num_segments;
	if (paired) {
		const int gates[][4] = { { 150, 0, 120, 0 }, { 150, 25, 120, 25 }, { 150, 50, 120, 50 } };
		if (!add_corridor(gates, 3, WALL_DOOR)) return;
	}
	const int crossing = start + 1;
	if (door || touch) {
		verify("capacity", Num_walls + 2 <= MAX_WALLS && Num_triggers < MAX_TRIGGERS);
		if (Num_walls + 2 > MAX_WALLS || Num_triggers >= MAX_TRIGGERS) return;
		add_fixture_wall(crossing, 4, door ? WALL_DOOR : WALL_OPEN);
		add_fixture_wall(crossing + 1, 5, door ? WALL_DOOR : WALL_OPEN);
		if (paired) {
			const bool capacity = Num_triggers + 2 < 127 && Num_triggers + 2 <= MAX_TRIGGERS;
			verify("pair_capacity", capacity);
			if (!capacity) return;
			Segment2s[start].special = SEGMENT_IS_ROBOTMAKER;
			for (int i = 0; i < 2; ++i) {
				auto &face = Walls[Num_walls - 2 + i];
				face.type = WALL_OPEN;
				face.controlling_trigger = -1;
				face.trigger = Num_triggers++;
				auto &t = Triggers[face.trigger];
				t = {};
				t.type = TT_MATCEN;
				t.num_links = 1;
				t.time = -1;
				t.seg[0] = start;
			}
			Escort_route_goal.objective_wall = Escort_route_goal.objective_trigger = -1;
		} else if (one_way) {
			auto &front = Walls[Num_walls - 2];
			auto &back = Walls[Num_walls - 1];
			front.type = WALL_OPEN;
			back.type = WALL_CLOAKED;
			front.controlling_trigger = back.controlling_trigger = -1;
			Escort_route_goal.objective_wall = Escort_route_goal.objective_trigger = -1;
		} else if (door) {
			Walls[Num_walls - 1].flags = Walls[Num_walls - 2].flags = WALL_DOOR_AUTO;
		} else {
			// Only the entering face carries a trigger.
			const int trigger = Num_triggers++;
			Walls[Num_walls - 2].trigger = trigger;
			Triggers[trigger] = {};
			Triggers[trigger].type = TT_OPEN_DOOR;
			Triggers[trigger].num_links = 1;
			Triggers[trigger].seg[0] = start + 3;
			Triggers[trigger].side[0] = 4;
		}
	}
	if (closing) {
		// The switch on the way out closes the previous opening.
		verify("closing_capacity", Num_walls + 2 <= MAX_WALLS);
		if (Num_walls + 2 > MAX_WALLS) return;
		Walls[Num_walls - 2].trigger = -1;
		add_fixture_wall(crossing + 1, 4, WALL_OPEN);
		add_fixture_wall(crossing + 2, 5, WALL_OPEN);
		Walls[Num_walls - 2].trigger = Num_triggers - 1;
		auto &action = Triggers[Num_triggers - 1];
		action.type = TT_CLOSE_WALL;
		action.time = -1;
		action.seg[0] = crossing;
		Escort_route_goal.objective_wall = Escort_route_goal.objective_trigger = -1;
	}
	if (returning) {
		verify("second_capacity", Num_walls < MAX_WALLS && Num_triggers < MAX_TRIGGERS);
		if (Num_walls >= MAX_WALLS || Num_triggers >= MAX_TRIGGERS) return;
		add_fixture_wall(crossing + 2, 5, WALL_OPEN);
		const int back = Num_triggers++;
		Walls[Num_walls - 1].trigger = back;
		Triggers[back] = Triggers[back - 1];
	}
	place(bot, start);
	place(ConsoleObject, start);
	guidebot_routing_restore_mode(GUIDEBOT_ROUTING_ENHANCED);
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_EXIT);
	Escort_special_goal = ESCORT_GOAL_UNSPECIFIED;
	Escort_route_goal.active = 1;
	Escort_route_goal.target_seg = start + 4;
	Escort_route_goal.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_NONE;
	verify("view", level_metadata_prepare_guidebot_path_view(Buddy_objnum));
	create_guidebot_route_path_to_segment(bot, start + 4, 16, 1);
	const auto &ai = bot->ctype.ai_info;
	const bool exit_valid = ai.hide_index >= 0 && ai.path_length >= 5 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	verify("path", exit_valid);
	if (!exit_valid) return;
	const auto *exit_path = Point_segs + ai.hide_index;
	bool in_order = exit_path[0].segnum == start && exit_path[ai.path_length - 1].segnum == start + 4;
	for (int j = 1; j < ai.path_length; ++j)
		in_order &= exit_path[j].segnum == exit_path[j - 1].segnum || exit_path[j].segnum == exit_path[j - 1].segnum + 1;
	verify("target", in_order && Escort_route_goal.active && Escort_route_goal.target_seg == start + 4);
	if (kind == ExitBend::Steep) {
		vms_vector target;
		compute_segment_center(&target, &Segments[start + 4]);
		verify("endpoints", vm_vec_equal(&exit_path[0].point, &bot->pos) &&
		                        vm_vec_equal(&exit_path[ai.path_length - 1].point, &target));
	}
	verify("both_hulls", guidebot_route_legs_clear(bot, Point_segs + ai.hide_index, ai.path_length));

	if (!door && !touch) return;
	auto &near_face = Walls[Num_walls - 2];
	auto &far_face = Walls[Num_walls - 1];
	const auto recheck = [&](bool clear) {
		if (!level_metadata_prepare_guidebot_path_view(Buddy_objnum)) return false;
		create_guidebot_route_path_to_segment(bot, start + 4, 16, 1);
		return ai.hide_index >= 0 && ai.path_length >= 5 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS &&
		       Point_segs[ai.hide_index + ai.path_length - 1].segnum == start + 4 &&
		       guidebot_route_legs_clear(bot, Point_segs + ai.hide_index, ai.path_length) == (clear ? 1 : 0);
	};
	if (closing) {
		auto &action = Triggers[Num_triggers - 1];
		auto &gate = Walls[Num_walls - 4];
		gate.type = WALL_CLOSED;
		verify("closed", !guidebot_route_legs_clear(bot, Point_segs + ai.hide_index, ai.path_length));
		gate.type = WALL_OPEN;
		action.side[0] = 5;
		verify("other_gate", recheck(false));
		action.side[0] = 4;
		Escort_route_goal.objective_trigger = Num_triggers - 1;
		verify("protected", recheck(false));
		Escort_route_goal.objective_trigger = -1;
		return;
	}
	if (returning) {
		// The second switch faces back toward the middle room.
		auto &action = Triggers[Num_triggers - 1];
		bool consecutive = false;
		for (int j = 2; j < ai.path_length; ++j)
			if (exit_path[j - 2].segnum == crossing && exit_path[j - 1].segnum == crossing + 1 &&
			    exit_path[j].segnum == crossing + 2) consecutive = true;
		verify("same_gate", consecutive && action.seg[0] == start + 3 && action.side[0] == 4);
		action.side[0] = 5;
		verify("different", recheck(false));
		action.side[0] = 4;
		action.type = TT_CLOSE_DOOR;
		verify("close", recheck(false));
		return;
	}
	if (touch) {
		int hits = 0;
		for (int j = 1; j < ai.path_length; ++j)
			if (exit_path[j - 1].segnum == crossing && exit_path[j].segnum == crossing + 1) ++hits;
		verify("crossing", hits == 1 && wall_trigger_index(Walls[Num_walls - 2].trigger) == Num_triggers - 1 &&
		                       wall_trigger_index(Walls[Num_walls - 1].trigger) < 0 && !Triggers[Num_triggers - 1].flags);
		auto &action = Triggers[Num_triggers - 1];
		action.type = TT_CLOSE_DOOR;
		verify("close", recheck(false));
		action.type = TT_OPEN_DOOR;
		action.flags = TF_DISABLED;
		verify("disabled", recheck(false));
		action.flags = 0;
		action.type = TT_MATCEN;
		far_face.trigger = near_face.trigger;
		verify("opposite", recheck(false));
		far_face.trigger = -1;
		verify("matcen", recheck(true));
		return;
	}
	if (paired) {
		auto &enter = Triggers[Num_triggers - 2];
		auto &leave = Triggers[Num_triggers - 1];
		leave.seg[0] = start + 1;
		verify("different", recheck(false));
		leave.seg[0] = start;
		leave.flags = TF_ONE_SHOT;
		verify("single_use", recheck(false));
		Segment2s[start].special = SEGMENT_IS_NOTHING;
		enter.type = TT_OPEN_WALL;
		enter.seg[0] = start + 3;
		enter.side[0] = 4;
		leave.type = TT_OPEN_DOOR;
		leave.flags = TF_NO_MESSAGE;
		leave.seg[0] = remote;
		leave.side[0] = 4;
		verify("return_door", recheck(true));
		Escort_route_goal.objective_trigger = Num_triggers - 1;
		verify("protected", recheck(false));
		Escort_route_goal.objective_trigger = -1;
		leave.type = TT_CLOSE_DOOR;
		verify("close", recheck(false));
		leave.type = TT_OPEN_DOOR;
		leave.side[0] = 0;
		verify("missing", recheck(false));
		verify("directions", wall_trigger_index(near_face.trigger) == Num_triggers - 2 &&
		                         wall_trigger_index(far_face.trigger) == Num_triggers - 1);
		return;
	}
	if (one_way) {
		// Steering through the open face must leave the return side solid.
		verify("direction", (WALL_IS_DOORWAY(&Segments[crossing], 4) & WID_FLY_FLAG) &&
		                        !(WALL_IS_DOORWAY(&Segments[crossing + 1], 5) & WID_FLY_FLAG));
		far_face.state = WALL_DOOR_CLOAKING;
		verify("fade", recheck(false));
		far_face.state = WALL_DOOR_CLOSED;
		near_face.keys = KEY_RED;
		verify("key", recheck(false));
		near_face.keys = KEY_NONE;
		Escort_route_goal.objective_wall = Num_walls - 1;
		verify("objective", recheck(false));
		Escort_route_goal.objective_wall = -1;
		far_face.trigger = Num_triggers - 1;
		verify("switch", recheck(false));
		far_face.trigger = -1;
		verify("restored", recheck(true));
		far_face.type = WALL_OPEN;
		verify("opened", recheck(true));
		return;
	}
	verify("closed", near_face.flags == WALL_DOOR_AUTO && far_face.flags == WALL_DOOR_AUTO);
	// Keep the passage flyable. Each restriction on the opposite face
	// must still exclude the door from bend adjustment.
	near_face.flags |= WALL_DOOR_OPENED;
	far_face.flags |= WALL_DOOR_OPENED;
	far_face.flags |= WALL_DOOR_LOCKED;
	verify("locked", recheck(false));
	far_face.flags &= ~WALL_DOOR_LOCKED;
	far_face.keys = KEY_BLUE;
	verify("key", recheck(false));
	far_face.keys = 0;
	verify("open_unset_key", recheck(true));
	far_face.flags &= ~WALL_DOOR_OPENED;
	verify("closed_unset_key", recheck(false));
	far_face.flags |= WALL_DOOR_OPENED;
	far_face.flags |= WALL_BUDDY_PROOF;
	verify("protected_unset_key", recheck(false));
	far_face.flags &= ~WALL_BUDDY_PROOF;
	far_face.flags |= WALL_DOOR_LOCKED;
	verify("locked_unset_key", recheck(false));
	far_face.flags &= ~WALL_DOOR_LOCKED;
	far_face.keys = KEY_NONE;
	far_face.trigger = Num_triggers++;
	Triggers[far_face.trigger] = {};
	verify("trigger", recheck(false));
	far_face.keys = 0;
	verify("trigger_unset_key", recheck(false));

	// The player can start a generator on the way through a
	// timed door. Its trigger must stay attached to that face.
	far_face.keys = KEY_NONE;
	near_face.trigger = far_face.trigger;
	far_face.trigger = -1;
	near_face.controlling_trigger = far_face.controlling_trigger = -1;
	auto &maker = Triggers[near_face.trigger];
	maker.type = TT_MATCEN;
	maker.time = -1;
	maker.num_links = 1;
	maker.seg[0] = start;
	const auto old_type = Segment2s[start].special;
	Segment2s[start].special = SEGMENT_IS_ROBOTMAKER;
	near_face.state = far_face.state = WALL_DOOR_WAITING;
	const auto saved = Escort_route_goal;
	Escort_route_goal.objective_trigger = Escort_route_goal.objective_wall = -1;
	verify("generator_open", recheck(true));
	verify("generator_attached", wall_trigger_index(near_face.trigger) == Num_triggers - 1 && !maker.flags);
	near_face.state = WALL_DOOR_CLOSING;
	verify("generator_closing", recheck(false));
	near_face.state = WALL_DOOR_WAITING;
	far_face.flags |= WALL_BUDDY_PROOF;
	verify("generator_protected", recheck(false));
	far_face.flags &= ~WALL_BUDDY_PROOF;
	far_face.trigger = near_face.trigger;
	verify("generator_opposite", recheck(false));
	far_face.trigger = -1;
	maker.time = 500;
	verify("generator_delayed", recheck(false));
	maker.time = -1;
	maker.seg[0] = start + 4;
	verify("generator_target", recheck(false));
	maker.seg[0] = start;
	Escort_route_goal.objective_trigger = Num_triggers - 1;
	verify("generator_objective", recheck(false));
	Escort_route_goal.objective_trigger = -1;
	maker.flags = TF_ONE_SHOT;
	verify("generator_once", recheck(true));
	maker.flags |= TF_DISABLED;
	verify("generator_spent", recheck(true));

	// A timed door with a generator only on the return face
	// can be opened on approach. Planning must leave it shut.
	near_face.state = far_face.state = WALL_DOOR_CLOSED;
	near_face.flags = far_face.flags = WALL_DOOR_AUTO;
	maker.flags = 0;
	far_face.trigger = near_face.trigger;
	near_face.trigger = -1;
	verify("return_generator", recheck(true));
	verify("return_shut", near_face.state == WALL_DOOR_CLOSED && far_face.state == WALL_DOOR_CLOSED &&
	                          !(WALL_IS_DOORWAY(&Segments[crossing], 4) & WID_FLY_FLAG));
	far_face.flags |= WALL_DOOR_LOCKED;
	verify("return_lock", recheck(false));
	far_face.flags &= ~WALL_DOOR_LOCKED;
	far_face.controlling_trigger = Num_triggers - 1;
	verify("return_controlled", recheck(false));
	far_face.controlling_trigger = -1;
	near_face.state = WALL_DOOR_CLOSING;
	verify("return_shutting", recheck(false));
	near_face.state = WALL_DOOR_CLOSED;
	verify("return_untouched", recheck(true) && wall_trigger_index(far_face.trigger) == Num_triggers - 1 && !maker.flags);
	near_face.trigger = far_face.trigger;
	far_face.trigger = -1;

	// A switch facing the player leaves the path blocked until
	// the door actually opens. Keep the original waypoints.
	const auto held = [&](bool clear) {
		if (!recheck(false) || near_face.state != WALL_DOOR_CLOSED || far_face.state != WALL_DOOR_CLOSED ||
		    (WALL_IS_DOORWAY(&Segments[crossing], 4) & WID_FLY_FLAG))
			return false;
		near_face.state = far_face.state = WALL_DOOR_WAITING;
		near_face.flags |= WALL_DOOR_OPENED;
		far_face.flags |= WALL_DOOR_OPENED;
		const bool fits = guidebot_route_legs_clear(bot, Point_segs + ai.hide_index, ai.path_length);
		near_face.flags &= ~WALL_DOOR_OPENED;
		far_face.flags &= ~WALL_DOOR_OPENED;
		near_face.state = far_face.state = WALL_DOOR_CLOSED;
		return fits == clear && !guidebot_route_legs_clear(bot, Point_segs + ai.hide_index, ai.path_length);
	};
	verify("held_generator", held(true));
	far_face.flags |= WALL_DOOR_LOCKED;
	verify("held_lock", held(false));
	far_face.flags &= ~WALL_DOOR_LOCKED;
	far_face.controlling_trigger = Num_triggers - 1;
	verify("held_control", held(false));
	far_face.controlling_trigger = -1;
	Escort_route_goal.objective_trigger = Num_triggers - 1;
	verify("held_objective", held(false));
	Escort_route_goal.objective_trigger = -1;
	maker.flags = TF_ONE_SHOT;
	verify("held_once", held(true));
	verify("held_attached", wall_trigger_index(near_face.trigger) == Num_triggers - 1 && maker.flags == TF_ONE_SHOT);

	// There is no door to wait for on an open passage. The
	// switch can also face back into the approach.
	near_face.state = far_face.state = WALL_DOOR_CLOSED;
	near_face.type = far_face.type = WALL_OPEN;
	near_face.flags = far_face.flags = 0;
	maker.flags = TF_ONE_SHOT;
	verify("passage_once", recheck(true));
	far_face.trigger = near_face.trigger;
	near_face.trigger = -1;
	verify("passage_reverse", recheck(true));
	near_face.type = far_face.type = WALL_ILLUSION;
	verify("passage_illusion", recheck(true));
	verify("passage_attached", maker.flags == TF_ONE_SHOT && wall_trigger_index(far_face.trigger) == Num_triggers - 1);
	near_face.keys = KEY_BLUE;
	verify("passage_key", recheck(false));
	near_face.keys = KEY_NONE;
	near_face.trigger = far_face.trigger;
	verify("passage_opposite", recheck(false));
	near_face.trigger = -1;
	Escort_route_goal.objective_wall = Num_walls - 1;
	verify("passage_objective", recheck(false));
	Escort_route_goal.objective_wall = -1;
	maker.type = TT_CLOSE_DOOR;
	verify("passage_close", recheck(false));
	maker.type = TT_MATCEN;
	maker.flags |= TF_DISABLED;
	verify("passage_spent", recheck(true));

	// Open passages can retain door flags. Keep the switch on
	// its original face, and never treat a real lock this way.
	near_face.type = far_face.type = WALL_OPEN;
	near_face.flags = far_face.flags = WALL_DOOR_LOCKED;
	near_face.trigger = far_face.trigger;
	far_face.trigger = -1;
	maker.flags = 0;
	verify("marked_passage", recheck(true));
	near_face.flags |= WALL_DOOR_AUTO;
	verify("marked_mismatch", recheck(false));
	far_face.flags |= WALL_DOOR_AUTO;
	verify("marked_auto", recheck(true));
	far_face.keys = KEY_RED;
	verify("marked_key", recheck(false));
	far_face.keys = KEY_NONE;
	Escort_route_goal.objective_trigger = Num_triggers - 1;
	verify("marked_objective", recheck(false));
	Escort_route_goal.objective_trigger = -1;
	far_face.type = WALL_DOOR;
	verify("marked_lock", recheck(false));
	far_face.type = WALL_OPEN;
	far_face.trigger = near_face.trigger;
	near_face.trigger = -1;
	verify("marked_return", recheck(false));
	const int trigger_index = far_face.trigger;
	far_face.trigger = -1;
	far_face.flags = WALL_DOOR_AUTO;
	auto &slot = Segments[crossing].sides[4].wall_num;
	const int wall_index = slot;
	slot = -1;
	verify("single_auto", recheck(true));
	far_face.flags |= WALL_DOOR_LOCKED;
	verify("single_lock", recheck(false));
	slot = wall_index;
	far_face.trigger = trigger_index;
	near_face.flags = far_face.flags = 0;

	// The same bend can lead past a remote wall switch. Test
	// an open target, malformed links and a protected switch.
	near_face.type = far_face.type = WALL_OPEN;
	auto &opener = Triggers[far_face.trigger];
	opener.type = TT_OPEN_WALL;
	opener.flags = 0;
	opener.seg[0] = start + 3;
	opener.side[0] = 4;
	verify("remote_reverse", recheck(true));
	near_face.trigger = far_face.trigger;
	far_face.trigger = -1;
	verify("remote_forward", recheck(true));
	opener.side[0] = MAX_SIDES_PER_SEGMENT;
	verify("remote_bad_side", recheck(false));
	opener.side[0] = 0;
	verify("remote_absent", recheck(false));
	opener.side[0] = 4;
	Escort_route_goal.objective_trigger = Num_triggers - 1;
	verify("remote_protected", recheck(false));
	Escort_route_goal.objective_trigger = -1;
	opener.type = TT_CLOSE_WALL;
	verify("remote_close", recheck(false));
	opener.type = TT_OPEN_WALL;
	opener.flags = TF_ONE_SHOT;
	verify("remote_once", recheck(true));
	verify("remote_untouched", opener.flags == TF_ONE_SHOT &&
	                               wall_trigger_index(near_face.trigger) == Num_triggers - 1);

	// A switch facing away from the path may operate a door
	// on the return trip. Leave the door state alone.
	far_face.trigger = near_face.trigger;
	near_face.trigger = -1;
	opener.type = TT_OPEN_DOOR;
	opener.flags = 0;
	verify("linked_wrong_wall", recheck(false));
	auto &front = Walls[Num_walls - 4];
	auto &back = Walls[Num_walls - 3];
	front.type = back.type = WALL_DOOR;
	front.flags = back.flags = WALL_DOOR_OPENED;
	front.state = back.state = WALL_DOOR_WAITING;
	verify("linked_reverse", recheck(true));
	front.flags |= WALL_BUDDY_PROOF;
	verify("linked_protected", recheck(false));
	front.flags &= ~WALL_BUDDY_PROOF;
	opener.num_links = 2;
	opener.seg[1] = start + 3;
	opener.side[1] = 0;
	verify("linked_missing", recheck(false));
	opener.seg[1] = start + 4;
	opener.side[1] = 5;
	verify("linked_faces", recheck(true));
	verify("linked_unchanged", front.state == WALL_DOOR_WAITING && back.state == WALL_DOOR_WAITING &&
	                               wall_trigger_index(far_face.trigger) == Num_triggers - 1 && !opener.flags);
	Escort_route_goal = saved;
	Segment2s[start].special = old_type;
}

// A short offset between two straight sections can put the player's
// hull too close to a corner on a direct pickup path.
static void pickup_bend(object *bot)
{
	const int start = Num_segments;
	const int sections[][4] = {
		{ 14, -35, -14, -35 },
		{ 14, -15, -14, -15 },
		{ 12, 0, -12, 0 },
		{ 28, 7, 4, 7 },
		{ 30, 27, 2, 27 },
		{ 30, 47, 2, 47 }
	};
	if (!add_corridor(sections, 6, WALL_OPEN)) return;
	place(bot, start);
	place(ConsoleObject, start);
	Escort_route_goal.active = 0;
	Escort_special_goal = ESCORT_GOAL_ENERGY;
	create_guidebot_direct_path(bot, start + 4, 16);
	const auto &ai = bot->ctype.ai_info;
	const bool ready = ai.path_length >= 5 && ai.hide_index >= 0 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("pickup_bend_path", ready);
	if (!ready) return;
	auto *path = Point_segs + ai.hide_index;
	bool ordered = path[0].segnum == start && path[ai.path_length - 1].segnum == start + 4;
	for (int j = 1; j < ai.path_length; ++j)
		ordered &= path[j].segnum == path[j - 1].segnum || path[j].segnum == path[j - 1].segnum + 1;
	check("pickup_bend_rooms", ordered);
	check("pickup_bend_clear", guidebot_route_legs_clear(bot, path, ai.path_length));

	// The ship grazes the inner corner after aligning a pickup in the
	// next room. The approach crosses two sides of an illusion wall.
	if (Num_walls + 2 > MAX_WALLS || Num_triggers >= MAX_TRIGGERS) {
		check("pickup_illusion_capacity", false);
		return;
	}
	const int wall = Num_walls;
	add_fixture_wall(start + 1, 4, WALL_ILLUSION);
	add_fixture_wall(start + 2, 5, WALL_ILLUSION);
	Walls[wall].clip_num = Walls[wall + 1].clip_num = -1;
	auto &state = bot->ctype.ai_info;
	state.path_length = 3;
	const auto contact = [&]() {
		for (int i = 0; i < 3; ++i) {
			const int room = start + 1 + i;
			path[i].segnum = room;
			compute_segment_center(&path[i].point, &Segments[room]);
			if (i) {
				vms_vector mouth, delta;
				compute_center_point_on_side(&mouth, &Segments[room], 5);
				vm_vec_sub(&delta, &mouth, &path[i].point);
				vm_vec_scale_add2(&path[i].point, &delta, 4 * F1_0 / 5);
			}
		}
		object item{};
		item.type = OBJ_POWERUP;
		item.id = POW_ENERGY;
		item.size = F1_0;
		item.segnum = path[2].segnum;
		item.pos = path[2].point;
		return item;
	};
	const int trigger = Num_triggers++;
	Triggers[trigger] = {};
	Triggers[trigger].type = TT_MATCEN;
	Walls[wall].trigger = trigger;
	check("pickup_touch_view", level_metadata_prepare_guidebot_path_view(Buddy_objnum));
	auto item = contact();
	const auto turn = path[1].point;
	guidebot_route_adjust_pickup(bot, &item);
	check("pickup_touch_kept", vm_vec_equal(&path[1].point, &turn));
	Walls[wall].trigger = -1;
	check("pickup_illusion_view", level_metadata_prepare_guidebot_path_view(Buddy_objnum));
	item = contact();
	check("pickup_illusion_clipped", guidebot_route_legs_clear(bot, path, 2) && !guidebot_route_legs_clear(bot, path, 3));
	const auto entry = path[0].point;
	guidebot_route_adjust_pickup(bot, &item);
	check("pickup_illusion_contact", guidebot_route_legs_clear(bot, path, 3) && !vm_vec_equal(&path[1].point, &turn) &&
	                                     vm_vec_equal(&path[0].point, &entry) && vm_vec_equal(&path[2].point, &item.pos));
}

// A taper leads to a thin room in front of a player-operated door.
static void station_taper_frontier(object *bot)
{
	const int entry = Num_segments, front = entry + 4, goal = front + 1;
	const int sections[][4] = {
		{ 20, -30, -20, -30 },
		{ 20, 0, -20, 0 },
		{ 10, 52, 0, 52 },
		{ 10, 72, 0, 72 },
		{ 15, 92, -5, 92 },
		{ 15, 99, -5, 99 },
		{ 15, 119, -5, 119 }
	};
	if (!add_corridor(sections, 7, WALL_DOOR)) return;
	const int wall = Segments[front].sides[4].wall_num;
	const int back = Segments[goal].sides[5].wall_num;
	for (int w : { wall, back }) Walls[w].flags |= WALL_BUDDY_PROOF | WALL_DOOR_AUTO;
	Segment2s[goal].special = SEGMENT_IS_FUELCEN;
	Num_fuelcenters = 1;
	Station[0].Type = SEGMENT_IS_FUELCEN;
	Station[0].segnum = goal;
	place(bot, entry);
	place(ConsoleObject, entry);
	set_escort_special_goal(KEY_0);
	GameTime64 += 2 * F1_0;
	set_escort_special_goal(KEY_2);
	for (int frame = 0; frame < 48; ++frame) {
		GameTime64 += FrameTime;
		escort_route_monitor_completion();
	}
	Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
	escort_create_path_to_goal(bot);
	const auto &ai = bot->ctype.ai_info;
	const bool valid = ai.hide_index >= 0 && ai.path_length > 2 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("taper_frontier_goal", valid && Escort_route_goal.active && Escort_route_goal.target_seg == goal &&
	                                 Escort_route_goal.frontier_player_openable_door && Escort_route_goal.guidance_seg == front);
	if (!valid) return;
	auto *path = Point_segs + ai.hide_index;
	auto *last = path + ai.path_length - 1;
	check("taper_frontier_crossing", guidebot_route_legs_clear(bot, path, ai.path_length - 1));
	check("taper_frontier_stop", last->segnum == front && guidebot_route_legs_clear(bot, last - 1, 2));
	vms_vector door{};
	compute_center_point_on_side(&door, &Segments[front], 4);
	fvi_query q{};
	fvi_info hit{};
	q.p0 = &last->point;
	q.p1 = &door;
	q.startseg = front;
	q.rad = ConsoleObject->size;
	q.thisobjnum = ConsoleObject - Objects;
	check("taper_frontier_reachable", find_vector_intersection(&q, &hit) == HIT_WALL && hit.hit_side_seg == front && hit.hit_side == 4 &&
	                                      !(Walls[wall].flags & WALL_DOOR_OPENED));
}

// A keyed door in a thin room can be reached by the player's
// hull before the companion gets to its own stopping point.
static void shallow_frontier(object *bot)
{
	const int start = Num_segments, front = start + 2, goal = front + 1;
	const int sections[][4] = {
		{ 10, -40, -10, -40 },
		{ 10, -20, -10, -20 },
		{ 10, 0, -10, 0 },
		{ 10, 4, -10, 4 },
		{ 10, 24, -10, 24 }
	};
	if (!add_corridor(sections, 5, WALL_DOOR)) return;
	place(bot, start);
	place(ConsoleObject, start);
	const int w = Segments[front].sides[4].wall_num;
	const int back = Segments[goal].sides[5].wall_num;
	for (int face : { w, back })
		Walls[face].keys = KEY_BLUE;
	int key = -1, pickup = -1;
	for (int i = 0; i <= Highest_object_index; ++i) {
		if (Objects[i].type != OBJ_POWERUP || (Objects[i].flags & OF_SHOULD_BE_DEAD)) continue;
		if (key < 0) key = i;
		else {
			pickup = i;
			break;
		}
	}
	check("frontier_items", pickup >= 0);
	if (pickup < 0) return;
	Objects[pickup].id = POW_SHIELD_BOOST;
	place(&Objects[pickup], goal);
	Objects[key].id = POW_KEY_BLUE;
	place(&Objects[key], start);
	const auto request = [&]() {
		set_escort_special_goal(KEY_0);
		set_escort_special_goal(KEY_3);
		for (int frame = 0; frame < 16; ++frame) {
			GameTime64 += FrameTime;
			escort_route_monitor_completion();
		}
		Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
		escort_create_path_to_goal(bot);
	};
	request();
	check("frontier_key_first", wall_hit_process(&Segments[front], 4, 0, Player_num, ConsoleObject) == WHP_NO_KEY && !(Players[Player_num].flags & PLAYER_FLAGS_BLUE_KEY) &&
	                                !Escort_route_goal.frontier_player_openable_door);
	check("frontier_key", do_powerup(&Objects[key]) && (Players[Player_num].flags & PLAYER_FLAGS_BLUE_KEY));
	Objects[key].flags |= OF_SHOULD_BE_DEAD;
	for (int face : { w, back }) {
		Walls[face].flags |= WALL_DOOR_LOCKED;
		escort_route_notify_wall_changed(face);
	}
	request();
	check("frontier_locked", !Escort_route_goal.frontier_player_openable_door && Escort_goal_index != pickup);
	for (int face : { w, back }) {
		Walls[face].flags &= ~WALL_DOOR_LOCKED;
		escort_route_notify_wall_changed(face);
	}
	request();
	const auto &ai = bot->ctype.ai_info;
	const bool valid = ai.hide_index >= 0 && ai.path_length > 1 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("frontier_selected", valid && Escort_special_goal == ESCORT_GOAL_SHIELD && Escort_goal_index == pickup &&
	                               Escort_route_goal.frontier_player_openable_door && Escort_route_goal.guidance_seg == front);
	if (!valid) return;
	auto *last = Point_segs + ai.hide_index + ai.path_length - 1;
	fvi_query q{};
	fvi_info h{};
	q.p0 = &last[-1].point;
	q.p1 = &last->point;
	q.startseg = last[-1].segnum;
	q.rad = bot->size;
	q.thisobjnum = bot - Objects;
	check("frontier_bot_stop", last->segnum == front && find_vector_intersection(&q, &h) == HIT_NONE && h.hit_seg == front);
	q.rad = ConsoleObject->size;
	q.thisobjnum = ConsoleObject - Objects;
	check("frontier_pilot_contact", find_vector_intersection(&q, &h) == HIT_WALL && h.hit_side_seg == front && h.hit_side == 4);
	check("frontier_still_closed", !(Walls[w].flags & WALL_DOOR_OPENED));
	check("frontier_open", wall_hit_process(&Segments[front], 4, 0, Player_num, ConsoleObject) == WHP_DOOR);
	const auto dt = FrameTime;
	FrameTime = F1_0 / 60;
	for (int frame = 0; frame < 180; ++frame) {
		GameTime64 += FrameTime;
		wall_frame_process();
		escort_route_monitor_completion();
	}
	FrameTime = dt;
	Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
	escort_create_path_to_goal(bot);
	check("frontier_resumes", (Walls[w].flags & WALL_DOOR_OPENED) && Escort_special_goal == ESCORT_GOAL_SHIELD &&
	                              Escort_goal_index == pickup && !Escort_route_goal.frontier_player_openable_door &&
	                              ai.hide_index >= 0 && ai.path_length > 1 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS &&
	                              Point_segs[ai.hide_index + ai.path_length - 1].segnum == goal);
}

// The first bend clips the hull. Rejoin at the first usable entry after
// the trigger, leaving the final room and the original contact in order.
static void firing_rejoin(object *bot)
{
	const int start = Num_segments;
	const int sections[][4] = {
		{ 10, 0, -10, 0 }, { 10, 20, -10, 20 }, { 10, 40, -10, 40 }, { 10, 60, -10, 60 }, { 10, 80, -10, 80 }
	};
	if (!add_corridor(sections, 5, WALL_OPEN)) return;
	if (Num_triggers >= MAX_TRIGGERS) {
		check("firing_trigger_capacity", false);
		return;
	}
	for (int i : { 0, 1 }) {
		const int side = i ? 5 : 4;
		const int wall = Segments[start + 2 + i].sides[side].wall_num;
		Segments[start + 2 + i].sides[side].wall_num = -1;
		Segments[start + i].sides[side].wall_num = wall;
		Walls[wall].segnum = start + i;
	}
	const int opening = Segments[start].sides[4].wall_num;
	Walls[opening].trigger = Num_triggers;
	Triggers[Num_triggers] = {};
	Triggers[Num_triggers++].type = TT_OPEN_WALL;
	place(bot, start);
	place(ConsoleObject, start);
	point_seg path[4]{}, result[16]{};
	for (int i = 0; i < 4; ++i) {
		path[i].segnum = start + i;
		compute_segment_center(&path[i].point, &Segments[start + i]);
	}
	path[1].point.x = 9 * F1_0;
	path[2].point.x = F1_0;
	auto solve = [&]() {
		if (!guidebot_recess_path_begin(bot, path, 4, -1)) return 0;
		int status = 0;
		for (int step = 0; !status && step < 1024; ++step)
			status = guidebot_recess_path_step(bot, 1);
		return status;
	};
	const int length = solve();
	check("firing_near_rejoin", length == 3 && guidebot_recess_path_copy(result, 16) == length &&
	                                result[1].segnum == start + 2 && result[1].point.x == F1_0 &&
	                                result[2].segnum == start + 3);
	Walls[opening].type = WALL_CLOSED;
	check("firing_closed_contact", solve() < 0 && !guidebot_recess_path_copy(result, 16));
	guidebot_recess_path_cancel();
}

// The shield is within reach through the opening, even though the
// player cannot fit at the center of its shallow room.
static void supply_recess(object *bot)
{
	const int start = Num_segments, approach = start + 1, recess = start + 2;
	const int sections[][4] = {
		{ 10, -40, -10, -40 },
		{ 10, -20, -10, -20 },
		{ 10, 0, -10, 0 },
		{ 10, 4, -10, 4 },
		{ 10, 24, -10, 24 }
	};
	if (!add_corridor(sections, 5, WALL_CLOSED)) return;
	place(bot, start);
	place(ConsoleObject, start);
	int pickup = -1;
	for (int i = 0; i <= Highest_object_index; ++i)
		if (Objects[i].type == OBJ_POWERUP && !(Objects[i].flags & OF_SHOULD_BE_DEAD))
			pickup = i;
	check("recess_pickup", pickup >= 0);
	if (pickup < 0) return;
	auto &item = Objects[pickup];
	item.id = POW_SHIELD_BOOST;
	item.size = 5 * F1_0 / 2;
	place(&item, recess);
	object probe{};
	probe.segnum = recess;
	probe.pos = item.pos;
	probe.size = ConsoleObject->size;
	check("recess_center_blocked", route_object_intersects_blocking_wall(&probe));
	const auto request = [&]() {
		set_escort_special_goal(KEY_0);
		set_escort_special_goal(KEY_3);
		for (int frame = 0; frame < 16; ++frame) {
			GameTime64 += FrameTime;
			escort_route_monitor_completion();
		}
		Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
		escort_create_path_to_goal(bot);
	};
	request();
	const auto &ai = bot->ctype.ai_info;
	const bool selected = Escort_special_goal == ESCORT_GOAL_SHIELD && Escort_route_goal.active &&
	                      Escort_route_goal.objective_object == pickup && Escort_route_goal.target_seg == approach &&
	                      ai.hide_index >= 0 && ai.path_length > 1 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("recess_selected", selected);
	if (!selected) return;
	auto *last = Point_segs + ai.hide_index + ai.path_length - 1;
	probe.segnum = last->segnum;
	probe.pos = last->point;
	check("recess_approach", last->segnum == approach && !route_object_intersects_blocking_wall(&probe) &&
	                             guidebot_route_waypoint_leg_clear(bot, &last[-1].point, last[-1].segnum, &last->point));
	vms_vector center{};
	compute_segment_center(&center, &Segments[approach]);
	fvi_query q{};
	fvi_info h{};
	q.p0 = &center;
	q.p1 = &last->point;
	q.startseg = approach;
	q.rad = ConsoleObject->size;
	q.thisobjnum = ConsoleObject - Objects;
	q.flags = FQ_CHECK_OBJS;
	check("recess_contact", vm_vec_dist(&item.pos, &last->point) < item.size + ConsoleObject->size &&
	                            find_vector_intersection(&q, &h) == HIT_OBJECT && h.hit_object == pickup && h.hit_seg == approach);
	detect_escort_goal_accomplished(pickup);
	check("recess_completes", Escort_special_goal == -1 && !Escort_route_goal.active);

	// Seal the only opening. The same overlap can no longer justify
	// guidance from the adjacent room.
	if (Num_walls + 2 > MAX_WALLS) {
		check("recess_wall_capacity", false);
		return;
	}
	for (int room : { approach, recess }) {
		const int side = room == approach ? 4 : 5;
		auto &wall = Walls[Num_walls];
		wall = Walls[Segments[recess].sides[4].wall_num];
		wall.segnum = room;
		wall.sidenum = side;
		Segments[room].sides[side].wall_num = Num_walls++;
		escort_route_notify_wall_changed(Num_walls - 1);
	}
	request();
	check("recess_sealed", !Escort_route_goal.active && Escort_goal_index != pickup);

	// The paired entrance is solid. A previously verified opening
	// can expose the far wall, without changing either wall here.
	const int cover = Segments[approach].sides[4].wall_num;
	const int inside = Segments[recess].sides[5].wall_num;
	const int target = Segments[recess].sides[4].wall_num;
	Walls[target].type = Walls[Segments[recess + 1].sides[5].wall_num].type = WALL_BLASTABLE;
	unsigned char observed[LEVEL_METADATA_MAX_WALLS]{};
	int pos[3]{}, aim[3]{};
	const auto check_entry = [&](int opening) {
		return level_metadata_current_recess_shot(target, opening, observed, pos, aim);
	};
	check("recess_closed", check_entry(-1) < 0 && check_entry(inside) < 0);
	check("recess_pair", check_entry(cover) == approach && observed[cover] && observed[inside] &&
	                         Walls[cover].type == WALL_CLOSED && Walls[inside].type == WALL_CLOSED);
	Walls[inside].type = WALL_DOOR;
	check("recess_unpaired", check_entry(cover) < 0);
	Walls[inside].type = WALL_CLOSED;
}

// Both room centers are clear, but the pilot cannot touch the
// supply from the second center. Keep the incoming leg usable.
static void offset_supply(object *bot)
{
	const int start = Num_segments, end = start + 1;
	const int sections[][4] = {
		{ 20, -20, -20, -20 }, { 20, 0, -20, 0 }, { 20, 20, -20, 20 }, { 20, 40, -20, 40 }
	};
	if (!add_corridor(sections, 4, WALL_DOOR)) return;
	place(bot, start);
	place(ConsoleObject, start);
	int pickup = -1;
	for (int i = 0; i <= Highest_object_index; ++i)
		if (Objects[i].type == OBJ_POWERUP && !(Objects[i].flags & OF_SHOULD_BE_DEAD)) {
			pickup = i;
			break;
		}
	check("offset_supply_fixture", pickup >= 0);
	if (pickup < 0) return;
	auto &item = Objects[pickup];
	item.id = POW_ENERGY;
	place(&item, end);
	const vms_vector center = item.pos;
	item.pos.x += 12 * F1_0;
	check("offset_supply_distance", vm_vec_dist(&center, &item.pos) >= item.size + ConsoleObject->size);
	set_escort_special_goal(KEY_0);
	set_escort_special_goal(KEY_1);
	Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
	escort_create_path_to_goal(bot);
	const auto &ai = bot->ctype.ai_info;
	const bool direct = Escort_special_goal == ESCORT_GOAL_ENERGY && Escort_goal_index == pickup &&
	                    ai.hide_index >= 0 && ai.path_length > 1 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("offset_supply_target", direct);
	if (!direct) return;
	auto *last = Point_segs + ai.hide_index + ai.path_length - 1;
	check("offset_supply_arrival", last->segnum == end && find_point_seg(&last->point, end) == end &&
	                                   guidebot_route_legs_clear(bot, last - 1, 2));
	check("offset_supply_contact", vm_vec_dist(&item.pos, &last->point) < item.size + ConsoleObject->size);
}

// A tall, oblique door leaves less room at the inside corner than
// the ship needs. Build an isolated elbow in the public demo.
static void door_bend(object *bot)
{
	const int start = Num_segments, bend = start + 1, goal = start + 2;
	const int sections[][4] = {
		{ -2, -60, -16, -60 },
		{ 14, -40, 0, -40 },
		{ 7, 40, 0, 0 },
		{ -7, 40, -14, 0 }
	};
	if (!add_corridor(sections, 4, WALL_DOOR)) return;
	place(bot, start);
	place(ConsoleObject, start);
	if (!level_metadata_prepare_guidebot_path_view(Buddy_objnum)) {
		check("door_bend_view", false);
		return;
	}
	create_guidebot_direct_path(bot, goal, 8);
	const auto &ai = bot->ctype.ai_info;
	const bool route = ai.hide_index >= 0 && ai.path_length == 5 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("door_bend_route", route);
	if (!route) return;
	auto *points = Point_segs + ai.hide_index;
	check("door_bend_rooms", points[0].segnum == start && points[1].segnum == bend &&
	                             points[2].segnum == bend && points[3].segnum == goal);
	vms_vector destination{};
	compute_segment_center(&destination, &Segments[goal]);
	check("door_bend_destination", points[4].segnum == goal && vm_vec_dist(&points[4].point, &destination) == 0);
	auto clear = [](object *actor, point_seg *p) {
		fvi_query q{};
		fvi_info h{};
		q.p0 = &p->point;
		q.p1 = &p[1].point;
		q.startseg = p->segnum;
		q.rad = actor->size;
		q.thisobjnum = actor - Objects;
		q.flags = FQ_PASSABLE_WALL_CALLBACK;
		q.wall_is_passable = [](void *, int room, int side) { return level_metadata_guidebot_side_passable_current(room, side); };
		return find_vector_intersection(&q, &h) == HIT_NONE && h.hit_seg == p[1].segnum;
	};
	point_seg original[] = { points[2], points[3] };
	compute_segment_center(&original[0].point, &Segments[bend]);
	check("door_bend_center_clips_ship", !clear(ConsoleObject, original) && clear(bot, original));
	for (auto *actor : { bot, ConsoleObject }) {
		bool passes = true;
		for (int i = 0; i < 4; ++i)
			passes &= clear(actor, points + i);
		check(actor == bot ? "door_bend_bot" : "door_bend_player", passes);
	}
}

// An isolated four-room bend with an ordinary exit around a closed side wall.
static void station_panel_detour_fixture(object *bot, bool narrow)
{
	const int depth = narrow ? 8 : 10;
	const int first = Num_segments, first_vertex = Num_vertices;
	const int blocked = first, start = first + 1, join = first + 2, detour = first + 3, goal = first + 4;
	const bool capacity = goal < MAX_SEGMENTS && first_vertex + 24 <= MAX_VERTICES && Num_walls + 5 <= MAX_WALLS;
	check("station_panel_capacity", capacity);
	if (!capacity) return;
	const int z[4][3] = { { 0, 0, -10 }, { 14, 14, 30 }, { 32, 32, 46 }, { 58, 58, 64 } };
	for (int row = 0; row < 4; ++row)
		for (int y : { -10, 10 })
			for (int x = 0; x < 3; ++x) {
				const int position = x ? 24 * x - 24 : -(row < 2 ? depth : 24);
				Vertices[Num_vertices++] = { position * F1_0, y * F1_0, z[row][x] * F1_0 };
			}
	Highest_vertex_index = Num_vertices - 1;
	Num_segments += 5;
	Highest_segment_index = goal;
	const int corners[] = { 4, 1, 0, 3 };
	for (int i = 0; i < 5; ++i) {
		auto &cell = Segments[first + i];
		cell = {};
		Segment2s[first + i] = {};
		cell.objects = -1;
		for (int vertex = 0; vertex < 8; ++vertex)
			cell.verts[vertex] = first_vertex + (i / 2 + vertex / 4) * 6 + i % 2 + corners[vertex % 4];
		for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
			cell.children[side] = -1;
			cell.sides[side].wall_num = -1;
		}
	}
	const auto connect = [](int a, int side, int b, int back) {
		Segments[a].children[side] = b;
		Segments[b].children[back] = a;
	};
	connect(start, 0, blocked, 2);
	connect(start, 4, detour, 5);
	connect(blocked, 4, join, 5);
	connect(detour, 0, join, 2);
	connect(join, 4, goal, 5);
	const auto wall = [](int room, int side, int type) {
		Segments[room].sides[side].wall_num = Num_walls;
		auto &door = Walls[Num_walls++];
		door = {};
		door.type = type;
		door.keys = KEY_NONE;
		door.segnum = room;
		door.sidenum = side;
		door.linked_wall = -1;
		door.trigger = -1;
	};
	wall(blocked, 0, WALL_CLOSED);
	const int detour_door = Num_walls;
	wall(detour, 0, WALL_DOOR);
	wall(join, 2, WALL_DOOR);
	for (int room = first; room <= goal; ++room)
		validate_segment(&Segments[room]);
	for (int room = 0; room < first; ++room)
		if (Segment2s[room].special == SEGMENT_IS_FUELCEN)
			Segment2s[room].special = SEGMENT_IS_NOTHING;
	Segment2s[goal].special = SEGMENT_IS_FUELCEN;
	Num_fuelcenters = 1;
	Station[0].Type = SEGMENT_IS_FUELCEN;
	Station[0].segnum = goal;
	place(bot, start);
	place(ConsoleObject, start);
	check("station_panel_view", level_metadata_prepare_guidebot_path_view(Buddy_objnum));
	set_escort_special_goal(KEY_0);
	set_escort_special_goal(KEY_2);
	for (int i = 0; i < 32; ++i) {
		GameTime64 += FrameTime;
		escort_route_monitor_completion();
	}
	Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
	d_srand(0);
	escort_create_path_to_goal(bot);
	const auto &ai = bot->ctype.ai_info;
	const bool selected = Escort_special_goal == ESCORT_GOAL_ENERGYCEN && Escort_route_goal.active &&
	                      Escort_route_goal.target_seg == goal && ai.hide_index >= 0 && ai.path_length > 1 &&
	                      ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("station_panel_target", selected);
	check("station_panel_door_stays_closed", !(Walls[detour_door].flags & WALL_DOOR_OPENED));
	if (!selected) return;
	auto *points = Point_segs + ai.hide_index;
	Results["station_panel_rooms"] = nlohmann::ordered_json::array();
	bool uses_detour = false, reaches_blocked = false;
	for (int i = 0; i < ai.path_length; ++i) {
		Results["station_panel_rooms"].push_back(points[i].segnum - first);
		uses_detour |= points[i].segnum == detour;
		reaches_blocked |= points[i].segnum == blocked;
	}
	check("station_panel_detour_selection", uses_detour == narrow && reaches_blocked != narrow);
	const auto clear = [](object *actor, point_seg *from) {
		fvi_query query{};
		fvi_info hit{};
		query.p0 = &from->point;
		query.p1 = &from[1].point;
		query.startseg = from->segnum;
		query.rad = actor->size;
		query.thisobjnum = actor - Objects;
		query.flags = FQ_PASSABLE_WALL_CALLBACK;
		query.wall_is_passable = [](void *, int room, int side) {
			return level_metadata_guidebot_side_passable_current(room, side);
		};
		return find_vector_intersection(&query, &hit) == HIT_NONE && hit.hit_seg == from[1].segnum;
	};
	for (auto *actor : { bot, ConsoleObject }) {
		bool all_clear = true;
		for (int i = 0; i + 1 < ai.path_length; ++i)
			all_clear &= clear(actor, points + i);
		check(actor == bot ? "station_panel_guidebot_clear" : "station_panel_pilot_clear", all_clear);
	}

	if (narrow) return;

	// The correct fuel center is already reachable, but an extra
	// interior point sends the player into the ceiling. Keep the
	// same entrance and verify the shorter approach for both actors.
	check("station_corner_capacity", ai.path_length >= 3);
	if (ai.path_length < 3) return;
	bot->ctype.ai_info.path_length = 3;
	points[0].segnum = join;
	compute_segment_center(&points[0].point, &Segments[join]);
	points[1].segnum = points[2].segnum = goal;
	compute_segment_center(&points[1].point, &Segments[goal]);
	compute_center_point_on_side(&points[2].point, &Segments[goal], 1);
	points[2].point.y -= F1_0;
	check("station_corner_entry", guidebot_route_legs_clear(bot, points, 2));
	check("station_corner_blocked", !guidebot_route_legs_clear(bot, points + 1, 2));
	escort_route_align_request_endpoint(bot, 3);
	check("station_corner_repaired", ai.path_length == 2 && points[1].segnum == goal &&
	                                     guidebot_route_legs_clear(bot, points, 2));
	check("station_corner_door_stays_closed", !(Walls[detour_door].flags & WALL_DOOR_OPENED));

	// End the order one room earlier, against a fixed panel across
	// the former exit. The approach through the opposite side is open.
	wall(join, 4, WALL_CLOSED);
	wall(goal, 5, WALL_CLOSED);
	Segment2s[goal].special = SEGMENT_IS_NOTHING;
	Segment2s[join].special = SEGMENT_IS_FUELCEN;
	Station[0].segnum = join;
	Escort_route_goal.target_seg = Escort_route_goal.guidance_seg = join;
	bot->ctype.ai_info.path_length = 2;
	points[0].segnum = join;
	compute_segment_center(&points[0].point, &Segments[join]);
	points[1].segnum = join;
	compute_center_point_on_side(&points[1].point, &Segments[join], 4);
	points[1].point.z -= F1_0;
	object probe{};
	probe.size = ConsoleObject->size;
	probe.segnum = join;
	probe.pos = points[1].point;
	check("station_panel_clips_endpoint", route_object_intersects_blocking_wall(&probe));
	escort_route_align_request_endpoint(bot, 2);
	check("station_panel_same_goal", ai.path_length == 2 && points[1].segnum == join &&
	                                     find_point_seg(&points[1].point, join) == join);
	probe.pos = points[1].point;
	check("station_panel_inset", !route_object_intersects_blocking_wall(&probe) &&
	                                 guidebot_route_legs_clear(bot, points, 2));
	const auto inset = points[1].point;
	escort_route_align_request_endpoint(bot, 2);
	check("station_panel_stable", vm_vec_equal(&points[1].point, &inset));

	// The ship can refill at a station only below the cap. Isolate
	// one loose pickup, then remove it and repeat the same order.
	int pickup = -1;
	for (int i = Highest_object_index; i >= 0; --i) {
		auto &item = Objects[i];
		if (item.type == OBJ_ROBOT && i != Buddy_objnum) {
			item.contains_count = 0;
			item.flags |= OF_DESTROYED;
		}
		if (item.type != OBJ_POWERUP) continue;
		if (item.id == POW_ENERGY)
			obj_delete(i);
		else if (pickup < 0 && !(item.flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED)))
			pickup = i;
	}
	check("refill_pickup_fixture", pickup >= 0);
	if (pickup < 0) return;
	const auto energy = [&]() {
		set_escort_special_goal(KEY_0);
		set_escort_special_goal(KEY_1);
		Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
		escort_create_path_to_goal(bot);
		for (int i = 0; i < 32; ++i) {
			GameTime64 += FrameTime;
			escort_route_monitor_completion();
		}
		if (Escort_route_goal.active)
			escort_create_path_to_goal(bot);
	};
	Players[Player_num].energy = INITIAL_ENERGY;
	energy();
	check("refill_at_cap_declines", Escort_special_goal == -1 && !Escort_route_goal.active);
	Players[Player_num].energy -= F1_0;
	Objects[pickup].id = POW_ENERGY;
	place(&Objects[pickup], start);
	energy();
	check("refill_pickup_first", Escort_special_goal == ESCORT_GOAL_ENERGY && Escort_goal_index == pickup);
	// A real pickup beyond a permanent barrier must get both
	// search passes before a station can take over.
	place(&Objects[pickup], goal);
	const auto blocked_jobs = escort_route_energy_search_count();
	energy();
	check("refill_after_closed_panel", Escort_special_goal == ESCORT_GOAL_ENERGYCEN &&
	                                       Escort_route_goal.active && Escort_route_goal.target_seg == join &&
	                                       escort_route_energy_search_count() == blocked_jobs + 3 &&
	                                       Objects[pickup].type == OBJ_POWERUP && Objects[pickup].segnum == goal);
	Players[Player_num].energy = INITIAL_ENERGY;
	energy();
	check("refill_closed_panel_at_cap", Escort_special_goal == -1 && !Escort_route_goal.active);
	Players[Player_num].energy -= F1_0;
	obj_delete(pickup);
	const auto jobs = escort_route_energy_search_count();
	const auto calls = d_rand_get_call_count();
	energy();
	check("refill_preserves_sim_rng", calls == d_rand_get_call_count());
	check("refill_station", Escort_special_goal == ESCORT_GOAL_ENERGYCEN && Escort_route_goal.active &&
	                            Escort_route_goal.target_seg == join && Escort_goal_index == join &&
	                            escort_route_energy_search_count() == jobs + 1);
	detect_escort_goal_accomplished(pickup);
	check("refill_survives_pickup_event", Escort_special_goal == ESCORT_GOAL_ENERGYCEN);
	place(ConsoleObject, join);
	const fix amount = fuelcen_give_fuel(&Segments[join], F1_0);
	check("refill_arrival", amount > 0 && Escort_special_goal == -1 && !Escort_route_goal.active);
	Segment2s[join].special = SEGMENT_IS_NOTHING;
	Num_fuelcenters = 0;
	energy();
	check("refill_missing_station_declines", Escort_special_goal == -1 && !Escort_route_goal.active);
}

// Use unmodified demo geometry for both the shallow destination and
// the curved corridor. Only the selected room's station role is new.
static void station_approach(object *bot, bool bend)
{
	const int entry = bend ? 0 : 41, end = bend ? 35 : 45;
	const bool connected = Highest_segment_index >= entry && Highest_segment_index >= end &&
	                       Segments[entry].children[bend ? 1 : 0] == end &&
	                       find_connect_side(&Segments[entry], &Segments[end]) >= 0;
	check("station_approach_tunnel", connected);
	if (!connected) return;
	Segment2s[end].special = SEGMENT_IS_FUELCEN;
	Num_fuelcenters = 1;
	Station[0].Type = SEGMENT_IS_FUELCEN;
	Station[0].segnum = end;
	place(bot, entry);
	place(ConsoleObject, entry);
	const vms_vector start = ConsoleObject->pos;
	object probe{};
	probe.segnum = end;
	compute_segment_center(&probe.pos, &Segments[end]);
	if (!bend) {
		probe.size = bot->size;
		check("shallow_station_center_fits_companion", !route_object_intersects_blocking_wall(&probe));
		probe.size = ConsoleObject->size;
		check("shallow_station_center_blocks_player", route_object_intersects_blocking_wall(&probe));
	}
	set_escort_special_goal(KEY_0);
	set_escort_special_goal(KEY_2);
	for (int frame = 0; frame < 16; ++frame) {
		GameTime64 += FrameTime;
		escort_route_monitor_completion();
	}
	Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
	escort_create_path_to_goal(bot);
	const auto &ai = bot->ctype.ai_info;
	const bool selected = Escort_special_goal == ESCORT_GOAL_ENERGYCEN && Escort_route_goal.active &&
	                      Escort_route_goal.target_seg == end && ai.hide_index >= 0 &&
	                      ai.path_length > 1 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("station_approach_selected", selected);
	if (!selected) return;
	const auto *last = Point_segs + ai.hide_index + ai.path_length - 1;
	if (bend) {
		// Room centers form a shallow angle at the opening. Dropping
		// the crossing here puts the player's hull through solid rock.
		object midpoint{};
		midpoint.segnum = entry;
		midpoint.size = ConsoleObject->size;
		vm_vec_avg(&midpoint.pos, &start, &probe.pos);
		check("station_chord_clips_inner_wall", route_object_intersects_blocking_wall(&midpoint));
		check("station_keeps_crossing", ai.path_length == 3);
		if (ai.path_length == 3) {
			const auto *crossing = last - 1;
			check("station_crossing_owned", crossing->segnum == end &&
			                                    find_point_seg(&crossing->point, end) == end);
			check("station_bend_incoming", guidebot_route_waypoint_leg_clear(bot, &start, entry, &crossing->point));
			check("station_bend_outgoing", guidebot_route_waypoint_leg_clear(bot, &crossing->point, end, &last->point));
		}
		// Keep the tunnel and endpoints fixed while changing the order.
		// The pilot needs the same clearance on a hostage approach.
		constexpr int depth = 8;
		if (Point_segs_free_ptr - Point_segs > MAX_POINT_SEGS - 2 * (depth + 1)) {
			check("hostage_bend_capacity", false);
			return;
		}
		const auto previous = Escort_special_goal;
		Escort_special_goal = ESCORT_GOAL_HOSTAGE;
		point_seg *points = Point_segs_free_ptr;
		short count = 0;
		const int result = create_guidebot_route_path_points(bot, entry, end, points, &count, depth, 0, 1);
		Escort_special_goal = previous;
		check("hostage_keeps_crossing", result == 0 && count == 3);
		if (count == 3) {
			check("hostage_bend_incoming", guidebot_route_waypoint_leg_clear(bot, &start, entry, &points[1].point));
			check("hostage_bend_outgoing", guidebot_route_waypoint_leg_clear(bot, &points[1].point, points[1].segnum, &points[2].point));
		}
	}
	probe.size = ConsoleObject->size;
	probe.pos = last->point;
	const int room = find_point_seg(&probe.pos, last[-1].segnum);
	check("shallow_station_owned_point", room == end && last->segnum == end);
	check("shallow_station_player_fits", !route_object_intersects_blocking_wall(&probe));
	probe.size = bot->size;
	check("shallow_station_companion_fits", !route_object_intersects_blocking_wall(&probe));
	check("shallow_station_incoming_leg",
	      guidebot_route_waypoint_leg_clear(bot, &last[-1].point, last[-1].segnum, &probe.pos));
	check("shallow_station_fixed_pose",
	      !vm_vec_dist(&start, &ConsoleObject->pos) && !vm_vec_dist(&start, &bot->pos));
	if (room == end) {
		fuelcen_give_fuel(&Segments[room], 0);
		check("shallow_station_reports_arrival",
		      Escort_special_goal == -1 && Escort_goal_index == -1 && !Escort_route_goal.active);
	}
	// Reuse a pickup for a direct order in each corridor.
	int rescue = -1;
	for (int i = 0; i <= Highest_object_index; ++i) {
		if (Objects[i].type == OBJ_HOSTAGE)
			Objects[i].flags |= OF_SHOULD_BE_DEAD;
		if (Objects[i].type == OBJ_POWERUP && !(Objects[i].flags & OF_SHOULD_BE_DEAD))
			rescue = i;
	}
	check(bend ? "direct_bend_fixture" : "direct_shallow_fixture", rescue >= 0);
	if (rescue < 0) return;
	if (!bend) {
		auto &item = Objects[rescue];
		item.id = POW_SHIELD_BOOST;
		place(&item, end);
		item.pos = probe.pos;
		const auto check_pickup = [&](bool offset) {
			set_escort_special_goal(KEY_0);
			set_escort_special_goal(KEY_3);
			Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
			escort_create_path_to_goal(bot);
			const bool direct = Escort_special_goal == ESCORT_GOAL_SHIELD && !Escort_route_goal.active &&
			                    Escort_goal_index == rescue && ai.hide_index >= 0 && ai.path_length > 1 &&
			                    ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
			check(offset ? "offset_direct_pickup" : "shallow_direct_pickup", direct);
			if (!direct) return;
			const auto *stop = Point_segs + ai.hide_index + ai.path_length - 1;
			probe.pos = stop->point;
			probe.size = ConsoleObject->size;
			check(offset ? "offset_direct_approach" : "shallow_direct_approach", stop->segnum == end && find_point_seg(&probe.pos, stop[-1].segnum) == end &&
			                                                                         !route_object_intersects_blocking_wall(&probe) &&
			                                                                         guidebot_route_waypoint_leg_clear(bot, &stop[-1].point, stop[-1].segnum, &stop->point));
			check(offset ? "offset_direct_overlap" : "shallow_direct_overlap", vm_vec_dist(&item.pos, &stop->point) < item.size + ConsoleObject->size);
		};
		check_pickup(false);
		// Move the same shield out of reach of the entrance center.
		vms_vector side;
		compute_center_point_on_side(&side, &Segments[end], 0);
		vm_vec_avg(&item.pos, &item.pos, &side);
		check_pickup(true);
		return;
	}
	Objects[rescue].type = OBJ_HOSTAGE;
	place(&Objects[rescue], end);
	const auto direct = [&](int key, int goal, int index, bool marker) {
		set_escort_special_goal(KEY_0);
		set_escort_special_goal(key);
		if (marker) set_escort_special_goal(key);
		Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
		escort_create_path_to_goal(bot);
		if (Escort_special_goal != goal || Escort_route_goal.active || Escort_goal_index != index ||
		    ai.hide_index < 0 || ai.path_length != 3 || ai.hide_index + ai.path_length > MAX_POINT_SEGS)
			return false;
		const auto *points = Point_segs + ai.hide_index;
		return points[2].segnum == end &&
		       guidebot_route_waypoint_leg_clear(bot, &start, entry, &points[1].point) &&
		       guidebot_route_waypoint_leg_clear(bot, &points[1].point, points[1].segnum, &points[2].point);
	};
	check("direct_bend_rescue", direct(KEY_6, ESCORT_GOAL_HOSTAGE, rescue, false));
	Objects[rescue].type = OBJ_POWERUP;
	Objects[rescue].id = POW_ENERGY;
	check("direct_bend_energy", direct(KEY_1, ESCORT_GOAL_ENERGY, rescue, false));
	Objects[rescue].id = POW_SHIELD_BOOST;
	check("direct_bend_shield", direct(KEY_3, ESCORT_GOAL_SHIELD, rescue, false));
	// A pickup can retain stale content fields. Collecting it
	// does not release those contents.
	int stale = -1;
	for (int i = 0; i <= Highest_object_index; ++i)
		if (i != rescue && Objects[i].type == OBJ_POWERUP && !(Objects[i].flags & OF_SHOULD_BE_DEAD)) {
			stale = i;
			break;
		}
	check("stale_contents_fixture", stale >= 0);
	if (stale < 0) return;
	auto &other = Objects[stale];
	other.id = POW_ENERGY;
	other.contains_type = OBJ_POWERUP;
	other.contains_count = 1;
	other.contains_id = POW_SHIELD_BOOST;
	place(&other, entry);
	check("ignore_stale_contents", direct(KEY_3, ESCORT_GOAL_SHIELD, rescue, false));
	const int marker = drop_marker_object(&probe.pos, end, &ConsoleObject->orient, 0);
	check("direct_bend_marker", marker >= 0 && direct(KEY_1, ESCORT_GOAL_MARKER1, marker, true));
}

// Retain the demo's shallow chamber and put the requested station behind a
// keyed door on the far side. Its center fits the companion but clips the pilot.
static void shallow_key(object *bot)
{
	constexpr int entry = 114, room = 195, station = 196;
	const bool connected = Highest_segment_index >= station &&
	                       Segments[entry].children[3] == room && Segments[room].children[5] == entry &&
	                       Segments[room].children[4] == station && Segments[station].children[5] == room;
	check("shallow_key_tunnel", connected);
	if (!connected) return;
	int key = -1, door = -1;
	for (int i = 0; i <= Highest_object_index; ++i)
		if (Objects[i].type == OBJ_POWERUP && Objects[i].id == POW_KEY_RED && !(Objects[i].flags & OF_SHOULD_BE_DEAD))
			key = i;
	for (int i = 0; i < Num_walls; ++i)
		if (Walls[i].type == WALL_DOOR && Walls[i].state == WALL_DOOR_CLOSED && Walls[i].keys == KEY_NONE)
			door = i;
	const int front = Segments[room].sides[4].wall_num, back = Segments[station].sides[5].wall_num;
	const bool fixture = key >= 0 && door >= 0 && front >= 0 && front < Num_walls && back >= 0 && back < Num_walls;
	check("shallow_key_fixture", fixture);
	if (!fixture) return;
	for (int w : { front, back }) {
		Walls[w].type = WALL_DOOR;
		Walls[w].clip_num = Walls[door].clip_num;
		Walls[w].keys = KEY_RED;
		Walls[w].flags = 0;
	}
	for (int s = 0; s <= Highest_segment_index; ++s)
		if (Segment2s[s].special == SEGMENT_IS_FUELCEN)
			Segment2s[s].special = SEGMENT_IS_NOTHING;
	Segment2s[station].special = SEGMENT_IS_FUELCEN;
	Num_fuelcenters = 1;
	Station[0].Type = SEGMENT_IS_FUELCEN;
	Station[0].segnum = station;
	Players[Player_num].flags &= ~PLAYER_FLAGS_RED_KEY;
	place(&Objects[key], room);
	place(bot, entry);
	place(ConsoleObject, entry);
	const vms_vector start = ConsoleObject->pos;
	object probe{};
	probe.segnum = room;
	probe.pos = Objects[key].pos;
	probe.size = bot->size;
	check("shallow_key_center_fits_companion", !route_object_intersects_blocking_wall(&probe));
	probe.size = ConsoleObject->size;
	check("shallow_key_center_blocks_player", route_object_intersects_blocking_wall(&probe));
	set_escort_special_goal(KEY_0);
	// Repeating the same digit selects a marker. A different digit
	// must issue its own command, even with the marker still present.
	const int marker = drop_marker_object(&ConsoleObject->pos, entry, &ConsoleObject->orient, 0);
	check("marker_placed", marker >= 0);
	input_demo_apply_recorded_guidebot_goal(KEY_1, 0);
	input_demo_apply_recorded_guidebot_goal(KEY_1, 0);
	check("marker_selected", escort_get_looking_for_marker() == 0 && Escort_special_goal == ESCORT_GOAL_MARKER1);
	input_demo_apply_recorded_guidebot_goal(KEY_2, 0);
	check("marker_replaced_by_station", escort_get_looking_for_marker() == -1 && Escort_special_goal == ESCORT_GOAL_ENERGYCEN);
	for (int frame = 0; frame < 16; ++frame) {
		GameTime64 += FrameTime;
		escort_route_monitor_completion();
	}
	Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
	escort_create_path_to_goal(bot);
	const auto &ai = bot->ctype.ai_info;
	const bool selected = Escort_special_goal == ESCORT_GOAL_ENERGYCEN && Escort_route_goal.active &&
	                      Escort_route_goal.objective_object == key && Escort_route_goal.target_seg == room &&
	                      ai.hide_index >= 0 && ai.path_length > 1 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("shallow_key_selected", selected);
	if (!selected) return;
	const auto *last = Point_segs + ai.hide_index + ai.path_length - 1;
	probe.pos = last->point;
	check("shallow_key_owned_point", last->segnum == room && find_point_seg(&probe.pos, last[-1].segnum) == room);
	check("shallow_key_player_fits", !route_object_intersects_blocking_wall(&probe));
	probe.size = bot->size;
	check("shallow_key_companion_fits", !route_object_intersects_blocking_wall(&probe));
	check("shallow_key_pickup_range", vm_vec_dist(&probe.pos, &Objects[key].pos) - ConsoleObject->size < Objects[key].size);
	check("shallow_key_incoming_leg",
	      guidebot_route_waypoint_leg_clear(bot, &last[-1].point, last[-1].segnum, &probe.pos));
	const auto old_flags = Players[Player_num].flags;
	Players[Player_num].flags |= PLAYER_FLAGS_RED_KEY;
	escort_note_player_key_flags(old_flags, Players[Player_num].flags);
	for (int frame = 0; frame < 16; ++frame) {
		GameTime64 += FrameTime;
		escort_route_monitor_completion();
	}
	check("shallow_key_resumes_station", Escort_special_goal == ESCORT_GOAL_ENERGYCEN && Escort_route_goal.active &&
	                                         Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_ENERGY_CENTER && Escort_route_goal.target_seg == station);

	// The same locked passage now separates the player from marker 2.
	// Keep marker 1 nearby to catch accidental completion by object type.
	const auto held = Players[Player_num].flags;
	Players[Player_num].flags &= ~PLAYER_FLAGS_RED_KEY;
	escort_note_player_key_flags(held, Players[Player_num].flags);
	vms_vector destination;
	compute_segment_center(&destination, &Segments[station]);
	const int remote = drop_marker_object(&destination, station, &ConsoleObject->orient, 1);
	check("marker_blocked", remote >= 0 && exists_in_mine(entry, OBJ_MARKER, 1, -1) == -2);
	if (remote < 0 || marker < 0) return;
	set_escort_special_goal(KEY_0);
	input_demo_apply_recorded_guidebot_goal(KEY_2, 0);
	input_demo_apply_recorded_guidebot_goal(KEY_2, 0);
	auto route_marker = [&] {
		Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
		escort_create_path_to_goal(bot);
		for (int frame = 0; frame < 32; ++frame) {
			GameTime64 += FrameTime;
			escort_route_monitor_completion();
		}
		escort_create_path_to_goal(bot);
	};
	const auto jobs = escort_route_energy_search_count();
	route_marker();
	check("marker_key", Escort_special_goal == ESCORT_GOAL_MARKER2 && Escort_route_goal.active &&
	                        Escort_route_goal.objective_object == key && Escort_route_goal.target_seg == room &&
	                        escort_route_energy_search_count() == jobs + 1);
	detect_escort_goal_accomplished(marker);
	detect_escort_goal_accomplished(key);
	check("marker_kept", Escort_special_goal == ESCORT_GOAL_MARKER2 && escort_get_looking_for_marker() == 1);
	const auto missing = Players[Player_num].flags;
	Players[Player_num].flags |= PLAYER_FLAGS_RED_KEY;
	escort_note_player_key_flags(missing, Players[Player_num].flags);
	route_marker();
	check("marker_resumed", Escort_special_goal == ESCORT_GOAL_MARKER2 && Escort_route_goal.active &&
	                            Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_MARKER && Escort_route_goal.target_seg == station &&
	                            Escort_route_goal.objective_object == remote && Escort_goal_index == remote &&
	                            escort_route_energy_search_count() == jobs + 2);
	detect_escort_goal_accomplished(remote);
	check("marker_complete", Escort_special_goal == -1 && escort_get_looking_for_marker() == -1 && !Escort_route_goal.active);

	// A door can lock after the ordinary lookup built a direct path.
	// The reverse face alone should not interrupt this direction.
	set_escort_special_goal(KEY_0);
	set_escort_special_goal(KEY_2);
	set_escort_special_goal(KEY_2);
	route_marker();
	check("marker_before_lock", Escort_goal_index == remote && !Escort_route_goal.active && ai.path_length > 0);
	Walls[back].flags |= WALL_DOOR_LOCKED;
	escort_route_notify_wall_changed(back);
	check("marker_reverse_lock", Escort_goal_index == remote && ai.path_length > 0);
	Walls[front].flags |= WALL_DOOR_LOCKED;
	escort_route_notify_wall_changed(front);
	check("marker_lock_stop", Escort_goal_index == -1 && ai.path_length == 0);
	route_marker();
	const auto blocked = escort_route_energy_search_count();
	route_marker();
	check("marker_lock_wait", Escort_special_goal == ESCORT_GOAL_MARKER2 && !Escort_route_goal.active &&
	                              escort_route_energy_search_count() == blocked);
	for (int w : { front, back }) {
		Walls[w].flags &= ~WALL_DOOR_LOCKED;
		escort_route_notify_wall_changed(w);
	}
	route_marker();
	check("marker_after_unlock", Escort_goal_index == remote && Escort_route_goal.active &&
	                                 escort_route_energy_search_count() == blocked + 1);

	// Direct markers do not need a graph job. Invalidate their path
	// before the map reuses the deleted object's slot.
	set_escort_special_goal(KEY_0);
	set_escort_special_goal(KEY_1);
	set_escort_special_goal(KEY_1);
	const auto direct = escort_route_energy_search_count();
	route_marker();
	check("marker_direct", Escort_goal_index == marker && !Escort_route_goal.active);
	obj_delete(remote);
	check("marker_other_removed", Escort_goal_index == marker && Escort_goal_object == ESCORT_GOAL_MARKER1);
	obj_delete(marker);
	check("marker_released", !ai.path_length && Escort_goal_index == -1 && Escort_goal_object == ESCORT_GOAL_UNSPECIFIED &&
	                             Escort_special_goal == ESCORT_GOAL_MARKER1);
	const int moved = drop_marker_object(&Objects[key].pos, room, &ConsoleObject->orient, 0);
	check("marker_moved", moved >= 0);
	if (moved < 0) return;
	route_marker();
	check("marker_new_path", Escort_goal_index == moved && !Escort_route_goal.active && ai.hide_index >= 0 && ai.path_length > 0 &&
	                             Point_segs[ai.hide_index + ai.path_length - 1].segnum == room);
	obj_delete(moved);
	escort_create_path_to_goal(bot);
	check("marker_gone", Escort_special_goal == -1 && escort_get_looking_for_marker() == -1 &&
	                         escort_route_energy_search_count() == direct);
	check("shallow_key_fixed_pose",
	      !vm_vec_dist(&start, &ConsoleObject->pos) && !vm_vec_dist(&start, &bot->pos));
}

#ifdef DXX_XL_RUNTIME
extern "C" int xl_navigation_reused_turns;

// Isolate the XL scan from movement and contact activation. Each live
// snapshot must replace the companion's mutable search rows, even when
// the same walls and hull let it reuse the level's checked turns.
static void transit_refresh()
{
	const int player = Players[Player_num].objnum;
	// Seal the side beside the shaft's entrance, where the player
	// overlaps the adjoining cell. The separate corridor is a control.
	const int start = Num_segments;
	if (!add_split_shaft(6, 16)) return;
	const int sections[][4] = {
		{ 10, 80, -10, 80 },
		{ 10, 100, -10, 100 },
		{ 10, 120, -10, 120 }
	};
	const int remote_wall = Num_walls;
	if (!add_corridor(sections, 3, WALL_CLOSED)) return;
	check("shaft_wall_capacity", Num_walls + 2 <= MAX_WALLS);
	if (Num_walls + 2 > MAX_WALLS) return;
	const int shaft_wall = Num_walls;
	for (int room : { start, start + 1 }) {
		const int side = room == start ? 2 : 0;
		add_fixture_wall(room, side, WALL_OPEN);
	}
	const int trigger = xl_navigation_contact_fixture(41);
	check("refresh_xl_fixture", trigger >= 0);
	if (trigger < 0) return;
	level_metadata_rescan_current_level_from_object(player);
	check_prepared_transits("refresh_initial");
	auto *cache = level_metadata_request_transits();
	std::memset(cache->exits, 0, sizeof(cache->exits));
	level_metadata_rescan_route_from_object(player);
	check("refresh_reuses_turns", xl_navigation_reused_turns);
	check_prepared_transits("refresh_restores_live_turns");
	const auto shaft_open = [&]() {
		const int row = cache->exits[start + 4][5];
		return cache->num_segments == Num_segments && row && ((row - 1) & (1 << 4));
	};
	check("shaft_initially_open", shaft_open());
	Walls[remote_wall].type = Walls[remote_wall + 1].type = WALL_OPEN;
	level_metadata_rescan_route_from_object(player);
	check("unrelated_wall_preserves_turns", xl_navigation_reused_turns && shaft_open());
	check_prepared_transits("refresh_after_unrelated_open");
	Walls[shaft_wall].type = Walls[shaft_wall + 1].type = WALL_CLOSED;
	level_metadata_rescan_route_from_object(player);
	check("closed_wall_blocks_shaft", !xl_navigation_reused_turns && !shaft_open());
	check_prepared_transits("refresh_closed_shaft");
	Walls[shaft_wall].type = Walls[shaft_wall + 1].type = WALL_OPEN;
	level_metadata_rescan_route_from_object(player);
	check("reopened_shaft_restores_turn", !xl_navigation_reused_turns && shaft_open());
	check_prepared_transits("refresh_reopened_shaft");

	level_metadata_set_analysis_fvi_limit(1);
	level_metadata_rescan_route_from_object(player);
	check("restricted_scan_drops_turns", cache->num_segments == 0);
	level_metadata_set_analysis_fvi_limit(0);
	level_metadata_rescan_route_from_object(player);
	check_prepared_transits("refresh_recovers_full_scan");
}

// Two isolated corridors use the demo's native portals and collision volumes.
// Only the player fires the contact. The robot must receive a crossing path.
static void station_transfer(object *bot)
{
	constexpr int source = 1, child = 2, landing = 41, next = 42, station = 43;
	const bool connected = Highest_segment_index >= station && Segments[source].children[5] == child &&
	                       Segments[child].children[4] == source && Segments[landing].children[3] == next && Segments[next].children[3] == station &&
	                       Num_walls + 2 < MAX_WALLS;
	check("transfer_demo_corridors", connected);
	if (!connected) return;
	const int trigger = xl_navigation_contact_fixture(landing);
	check("transfer_contact_available", trigger >= 0);
	if (trigger < 0) return;
	for (int room : { source, child, landing, next, station })
		for (int side = 0; side < 6; ++side) {
			auto &neighbor = Segments[room].children[side];
			if (neighbor < 0 || (room < landing ? neighbor == child || neighbor == source : neighbor >= landing && neighbor <= station)) continue;
			const int reverse = find_connect_side(&Segments[room], &Segments[neighbor]);
			if (reverse >= 0) Segments[neighbor].children[reverse] = -1;
			neighbor = -1;
		}
	for (int room : { source, child }) {
		const int side = room == source ? 5 : 4;
		const int index = Num_walls++;
		auto &wall = Walls[index];
		wall = {};
		wall.type = WALL_ILLUSION;
		wall.keys = KEY_NONE;
		wall.segnum = room;
		wall.sidenum = side;
		wall.clip_num = -1;
		wall.linked_wall = -1;
		wall.trigger = room == source ? trigger : -1;
		Segments[room].sides[side].wall_num = index;
	}
	Segment2s[station].special = SEGMENT_IS_FUELCEN;
	Num_fuelcenters = 1;
	Station[0].Type = SEGMENT_IS_FUELCEN;
	Station[0].segnum = station;
	place(ConsoleObject, source);
	place(bot, source);
	auto update = [&]() {
		for (int i = 0; i < 16; ++i) {
			GameTime64 += FrameTime;
			escort_route_monitor_completion();
		}
		Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
		escort_create_path_to_goal(bot);
	};
	auto endpoint = [&](int room) {
		const auto &ai = bot->ctype.ai_info;
		return Escort_special_goal == ESCORT_GOAL_ENERGYCEN && Escort_route_goal.active &&
		       Escort_route_goal.target_seg == station && escort_get_route_goal_guidance_seg() == station &&
		       ai.hide_index >= 0 && ai.path_length > 0 && Point_segs[ai.hide_index + ai.path_length - 1].segnum == room;
	};
	auto hint = []() { return std::strstr(escort_get_route_goal_instruction(), "Warp to Me") != nullptr; };
	set_escort_special_goal(KEY_2);
	update();
	check("transfer_marked_entrance", Escort_route_goal.active && Escort_route_goal.objective_trigger == trigger &&
	                                      Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT);
	const auto before = escort_route_energy_search_count();
	check_trigger(&Segments[source], 5, Players[Player_num].objnum, 0);
	update();
	check("transfer_player_only", ConsoleObject->segnum == landing && bot->segnum == source);
	check("transfer_routes_via_contact", endpoint(child) && !hint() && escort_route_energy_search_count() == before + 1);
	place(ConsoleObject, next);
	update();
	Buddy_last_seen_player = Buddy_last_player_path_created = 0;
	do_escort_frame(bot, vm_vec_dist_quick(&bot->pos, &ConsoleObject->pos), 0);
	check("transfer_keeps_approach", endpoint(child) && !hint() && escort_route_energy_search_count() == before + 1);
	Triggers[trigger].flags |= TF_DISABLED;
	escort_route_notify_trigger_eligibility_changed(trigger);
	update();
	check("transfer_disabled_offers_warp", endpoint(source) && hint());
	Triggers[trigger].flags &= ~TF_DISABLED;
	escort_route_notify_trigger_eligibility_changed(trigger);
	update();
	check("transfer_reopened", endpoint(child) && !hint());
	set_escort_special_goal(KEY_2);
	GameTime64 += 2 * F1_0;
	escort_route_monitor_completion();
	Ai_local_info[Buddy_objnum].mode = AIM_GOTO_PLAYER;
	do_escort_frame(bot, vm_vec_dist_quick(&bot->pos, &ConsoleObject->pos), 0);
	check("transfer_new_command_forgets_contact", endpoint(source) && hint());
	const auto stale = escort_route_energy_search_count();
	escort_warp_to_player();
	update();
	check("transfer_warp_resumes_command", endpoint(station) && !hint() && escort_route_energy_search_count() == stale);

	// A numbered marker beyond the same contact must retain its object
	// identity while the companion's path ends across the source face.
	place(ConsoleObject, source);
	place(bot, source);
	vms_vector pos;
	compute_segment_center(&pos, &Segments[station]);
	const int marker = drop_marker_object(&pos, station, &ConsoleObject->orient, 1);
	check("transfer_marker_placed", marker >= 0);
	if (marker < 0) return;
	set_escort_special_goal(KEY_0);
	set_escort_special_goal(KEY_2);
	set_escort_special_goal(KEY_2);
	Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
	escort_create_path_to_goal(bot);
	update();
	check("transfer_marker_entrance", Escort_special_goal == ESCORT_GOAL_MARKER2 && Escort_route_goal.active &&
	                                      Escort_route_goal.objective_trigger == trigger);
	const auto initial = escort_route_energy_search_count();
	check_trigger(&Segments[source], 5, Players[Player_num].objnum, 0);
	update();
	const auto &ai = bot->ctype.ai_info;
	check("transfer_marker_path", Escort_special_goal == ESCORT_GOAL_MARKER2 && Escort_route_goal.active &&
	                                  Escort_route_goal.objective_object == marker && Escort_route_goal.target_seg == station &&
	                                  escort_get_route_goal_guidance_seg() == station && ConsoleObject->segnum == landing && bot->segnum == source &&
	                                  ai.hide_index >= 0 && ai.path_length > 0 && Point_segs[ai.hide_index + ai.path_length - 1].segnum == child &&
	                                  !hint() && escort_route_energy_search_count() == initial + 1);
	escort_warp_to_player();
	update();
	check("transfer_marker_landing", Escort_goal_index == marker && Escort_route_goal.guidance_seg == station &&
	                                     bot->segnum == landing && escort_route_energy_search_count() == initial + 1);

	// A master contact can combine a teleport with a new respawn point.
	// Arriving through the child alone does not prove the master was used.
	const bool capacity = Num_triggers + 5 <= MAX_TRIGGERS && Num_triggers + 5 <= 127 && Num_walls + 2 <= MAX_WALLS;
	check("transfer_master_capacity", capacity);
	if (!capacity) return;
	const int root = Num_triggers++, spawn = Num_triggers++;
	auto &master = Triggers[root];
	master = {};
	master.type = 31;
	master.time = -1;
	master.num_links = 2;
	auto &respawn = Triggers[spawn];
	respawn = {};
	respawn.type = 28;
	respawn.time = -1;
	respawn.num_links = 1;
	respawn.seg[0] = landing;
	for (int link = 0; link < 2; ++link) {
		const int index = Num_walls++;
		auto &panel = Walls[index];
		panel = {};
		panel.type = WALL_OVERLAY;
		panel.segnum = child;
		panel.sidenum = link;
		panel.clip_num = panel.linked_wall = -1;
		panel.trigger = link ? spawn : trigger;
		Segments[child].sides[link].wall_num = index;
		master.seg[link] = child;
		master.side[link] = link;
	}
	Walls[Segments[source].sides[5].wall_num].trigger = root;
	auto request = [&]() {
		place(ConsoleObject, source);
		place(bot, source);
		set_escort_special_goal(KEY_0);
		set_escort_special_goal(KEY_2);
		update();
		check("transfer_master_entrance", Escort_route_goal.active && Escort_route_goal.objective_trigger == root);
	};
	request();
	check_trigger(&Segments[child], 0, Players[Player_num].objnum, 0);
	update();
	check("transfer_unrelated_child", ConsoleObject->segnum == landing && endpoint(source) && hint());
	request();
	const auto prior = escort_route_energy_search_count();
	check_trigger(&Segments[source], 5, Players[Player_num].objnum, 0);
	update();
	check("transfer_master_routes_via_contact", ConsoleObject->segnum == landing && bot->segnum == source &&
	                                                endpoint(child) && !hint() && escort_route_energy_search_count() == prior + 1);
	Triggers[trigger].flags |= TF_DISABLED;
	escort_route_notify_trigger_eligibility_changed(trigger);
	update();
	check("transfer_master_child_disabled", endpoint(source) && hint());

	// Keep only one destination beyond the master. Give each crossing
	// its own trigger so the prior 750 ms cooldown cannot mask it.
	int target = -1;
	for (int i = 0; i <= Highest_object_index; ++i) {
		auto &item = Objects[i];
		if (item.type == OBJ_HOSTAGE)
			item.flags |= OF_SHOULD_BE_DEAD;
		if (item.type == OBJ_POWERUP && !(item.flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED))) {
			if (target < 0)
				target = i;
			else if (item.id == POW_ENERGY || item.id == POW_SHIELD_BOOST)
				item.flags |= OF_SHOULD_BE_DEAD;
		}
	}
	check("transfer_object_fixture", target >= 0);
	if (target < 0) return;
	place(&Objects[target], station);
	const auto order = [&](int key, int goal, int id, const char *name) {
		set_escort_special_goal(KEY_0);
		place(ConsoleObject, source);
		place(bot, source);
		Objects[target].type = id < 0 ? OBJ_HOSTAGE : OBJ_POWERUP;
		Objects[target].id = id < 0 ? 0 : id;
		const int entrance = Num_triggers++;
		Triggers[entrance] = master;
		Walls[Segments[source].sides[5].wall_num].trigger = entrance;
		Triggers[trigger].flags &= ~TF_DISABLED;
		escort_route_notify_trigger_eligibility_changed(trigger);
		set_escort_special_goal(key);
		escort_create_path_to_goal(bot);
		update();
		const auto follows = [&](int room) {
			return Escort_special_goal == goal && Escort_route_goal.active &&
			       Escort_route_goal.objective_object == target && Escort_route_goal.target_seg == station &&
			       ai.hide_index >= 0 && ai.path_length > 0 && Point_segs[ai.hide_index + ai.path_length - 1].segnum == room;
		};
		const auto verify = [&](const char *stage, bool ok) { check((std::string(name) + stage).c_str(), ok); };
		verify("_entrance", Escort_special_goal == goal && Escort_route_goal.active && Escort_route_goal.objective_trigger == entrance);
		check_trigger(&Segments[source], 5, Players[Player_num].objnum, 0);
		update();
		verify("_follows", ConsoleObject->segnum == landing && bot->segnum == source && follows(child) && escort_route_rejoining() && !hint());
		Triggers[trigger].flags |= TF_DISABLED;
		escort_route_notify_trigger_eligibility_changed(trigger);
		update();
		verify("_disabled", follows(source) && hint());
		Triggers[trigger].flags &= ~TF_DISABLED;
		escort_route_notify_trigger_eligibility_changed(trigger);
		update();
		verify("_reopens", follows(child) && escort_route_rejoining() && !hint());
		escort_warp_to_player();
		update();
		verify("_rejoins", follows(station) && !escort_route_rejoining() && !hint());
	};
	order(KEY_6, ESCORT_GOAL_HOSTAGE, -1, "transfer_rescue");
	order(KEY_1, ESCORT_GOAL_ENERGY, POW_ENERGY, "transfer_energy");
	order(KEY_3, ESCORT_GOAL_SHIELD, POW_SHIELD_BOOST, "transfer_shield");
}
#endif

// Exercise the supplied original level at its authored spawn, without advancing physics
static void station_clearance(object *bot, int activation)
{
	const auto pilot = ConsoleObject->pos;
	const auto buddy = bot->pos;
	const int pilot_room = ConsoleObject->segnum, buddy_room = bot->segnum;
	const auto searches = escort_route_energy_search_count();
	set_escort_special_goal(KEY_2);
	Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
	escort_create_path_to_goal(bot);
	for (int i = 0; i < 256 && !Escort_route_goal.active && Escort_special_goal == ESCORT_GOAL_ENERGYCEN; ++i) {
		GameTime64 += F1_0 / 60;
		escort_route_monitor_completion();
		if (Escort_route_goal.active) {
			Ai_local_info[Buddy_objnum].mode = AIM_GOTO_OBJECT;
			escort_create_path_to_goal(bot);
		}
	}
	const auto &ai = bot->ctype.ai_info;
	const bool ready = Escort_special_goal == ESCORT_GOAL_ENERGYCEN && Escort_route_goal.active &&
	                   ai.hide_index >= 0 && ai.path_length > 1 && ai.hide_index + ai.path_length <= MAX_POINT_SEGS;
	check("station_path", ready);
	check("station_single_search", escort_route_energy_search_count() == searches + 1);
	if (!ready) return;
	auto *path = Point_segs + ai.hide_index;
	const int goal = path[ai.path_length - 1].segnum;
	check("station_destination", goal == Escort_route_goal.target_seg &&
	                                 Escort_route_goal.activation_kind == activation &&
	                                 (activation != LEVEL_METADATA_ROUTE_ACTIVATION_NONE || Segment2s[goal].special == SEGMENT_IS_FUELCEN));
	check("station_fixed_pose", pilot_room == ConsoleObject->segnum && buddy_room == bot->segnum &&
	                                vm_vec_equal(&pilot, &ConsoleObject->pos) && vm_vec_equal(&buddy, &bot->pos));
	point_seg entry[2] = { path[0], path[0] };
	entry[0].point = pilot;
	entry[0].segnum = pilot_room;
	check("station_initial_approach", pilot_room == buddy_room && vm_vec_equal(&pilot, &buddy) &&
	                                      (vm_vec_equal(&pilot, &path[0].point) || guidebot_route_legs_clear(bot, entry, 2)));
	for (int i = 1; i < ai.path_length; ++i) {
		// An interior chord may touch a neighboring wall before its endpoint.
		bool interior_clear = true;
		if (path[i - 1].segnum == path[i].segnum) {
			point_seg half[2] = { path[i - 1], path[i] };
			vm_vec_avg(&half[1].point, &path[i - 1].point, &path[i].point);
			interior_clear = guidebot_route_legs_clear(bot, half, 2);
		}
		if (!interior_clear || !guidebot_route_legs_clear(bot, path + i - 1, 2)) {
			Results["blocked_leg"] = { i, path[i - 1].segnum, path[i].segnum };
			break;
		}
	}
	check("station_both_hulls", !Results.contains("blocked_leg"));
}

int test_guidebot_live_navigation(const char *output, const char *return_target)
{
	const int activation = !return_target ? -1 : !std::strcmp(return_target, "station-clearance") ? LEVEL_METADATA_ROUTE_ACTIVATION_NONE
	                                         : !std::strcmp(return_target, "station-gate")        ? LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT
	                                         : !std::strcmp(return_target, "station-wall")        ? LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL
	                                         : !std::strcmp(return_target, "station-key")         ? LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY
	                                                                                              : -1;
	if (activation >= 0) {
		Results["scope"] = return_target;
		escort_spawn_at_player();
		if (!escort_is_companion_object(Buddy_objnum)) return 1;
		station_clearance(&Objects[Buddy_objnum], activation);
		return write_navigation_results(output);
	}
	const bool public_demo = !std::strcmp(Current_mission_filename, "d2demo");
	if (public_demo && Current_level_num == 1) check_prepared_transits();
	if (public_demo && return_target && !std::strcmp(return_target, "transit-refresh")) {
		Results["scope"] = return_target;
#ifdef DXX_XL_RUNTIME
		transit_refresh();
#else
		Results["skipped"] = "XL runtime is not compiled";
#endif
		return write_navigation_results(output);
	}
	if (Current_level_num == 1) stock_door_firing_pose();
	Results["scope"] = public_demo ? "controlled_public_objective_arrival" : "controlled_live_navigation";
	if (public_demo && Current_level_num == 1) {
		check("public_authored_guidebot_exists", Buddy_objnum == 28 && Objects[28].type == OBJ_ROBOT && Objects[28].id == 33 && Objects[28].segnum == 224);
		check("public_authored_reactor_exists", Objects[19].type == OBJ_CNTRLCEN && Objects[19].segnum == 159);
	}
	FrameTime = F1_0 / 60;
	GameTime64 = 20 * F1_0;
	Buddy_messages_suppressed = 1;
	escort_spawn_at_player();
	if (Buddy_objnum < 0 || Buddy_objnum > Highest_object_index) return 1;
	if (public_demo && return_target && !std::strcmp(return_target, "station-transfer")) {
		Results["scope"] = return_target;
#ifdef DXX_XL_RUNTIME
		station_transfer(&Objects[Buddy_objnum]);
#else
		Results["skipped"] = "XL runtime is not compiled";
#endif
		return write_navigation_results(output);
	}
	if (public_demo && return_target &&
	    (!std::strcmp(return_target, "split-shaft") || !std::strcmp(return_target, "small-shaft") ||
	     !std::strcmp(return_target, "tapered-shaft"))) {
		Results["scope"] = return_target;
		if (!std::strcmp(return_target, "tapered-shaft"))
			split_shaft(&Objects[Buddy_objnum], 5, 24);
		else
			split_shaft(&Objects[Buddy_objnum], !std::strcmp(return_target, "split-shaft") ? 6 : 4, 16);
		return write_navigation_results(output);
	}
	if (public_demo && return_target && !std::strcmp(return_target, "pickup-bend")) {
		Results["scope"] = return_target;
		pickup_bend(&Objects[Buddy_objnum]);
		exit_bend(&Objects[Buddy_objnum], ExitBend::Single, "exit_bend_");
		exit_bend(&Objects[Buddy_objnum], ExitBend::Pair, "exit_pair_");
		exit_bend(&Objects[Buddy_objnum], ExitBend::Door, "exit_door_");
		exit_bend(&Objects[Buddy_objnum], ExitBend::Paired, "exit_paired_");
		generator_corridor(&Objects[Buddy_objnum]);
		exit_bend(&Objects[Buddy_objnum], ExitBend::Chain, "exit_chain_");
		exit_bend(&Objects[Buddy_objnum], ExitBend::Steep, "exit_steep_");
		exit_bend(&Objects[Buddy_objnum], ExitBend::Touch, "exit_touch_");
		exit_bend(&Objects[Buddy_objnum], ExitBend::Return, "exit_return_");
		exit_bend(&Objects[Buddy_objnum], ExitBend::Closing, "exit_closing_");
		hidden_door_stop(&Objects[Buddy_objnum]);
		narrow_passage(&Objects[Buddy_objnum]);
		parallel_passages(&Objects[Buddy_objnum]);
#ifdef DXX_XL_RUNTIME
		exit_bend(&Objects[Buddy_objnum], ExitBend::OneWay, "exit_one_way_");
		boost_bend(&Objects[Buddy_objnum]);
#endif
		return write_navigation_results(output);
	}
	if (public_demo && return_target && !std::strcmp(return_target, "shallow-frontier")) {
		Results["scope"] = return_target;
		shallow_frontier(&Objects[Buddy_objnum]);
		station_taper_frontier(&Objects[Buddy_objnum]);
		return write_navigation_results(output);
	}
	if (public_demo && return_target && !std::strcmp(return_target, "supply-recess")) {
		Results["scope"] = return_target;
		supply_recess(&Objects[Buddy_objnum]);
		firing_rejoin(&Objects[Buddy_objnum]);
		return write_navigation_results(output);
	}
	if (public_demo && return_target && !std::strcmp(return_target, "offset-supply")) {
		Results["scope"] = return_target;
		offset_supply(&Objects[Buddy_objnum]);
		return write_navigation_results(output);
	}
	if (public_demo && return_target &&
	    (!std::strcmp(return_target, "station-panel-detour") || !std::strcmp(return_target, "station-panel-control"))) {
		Results["scope"] = return_target;
		station_panel_detour_fixture(&Objects[Buddy_objnum], !std::strcmp(return_target, "station-panel-detour"));
		return write_navigation_results(output);
	}
	if (public_demo && return_target && !std::strcmp(return_target, "door-bend")) {
		Results["scope"] = return_target;
		door_bend(&Objects[Buddy_objnum]);
		return write_navigation_results(output);
	}
	if (public_demo && return_target && !std::strcmp(return_target, "shallow-key")) {
		Results["scope"] = return_target;
		shallow_key(&Objects[Buddy_objnum]);
		return write_navigation_results(output);
	}
	if (public_demo && return_target &&
	    (!std::strcmp(return_target, "shallow-station") || !std::strcmp(return_target, "station-bend"))) {
		Results["scope"] = return_target;
		const bool bend = !std::strcmp(return_target, "station-bend");
		check("station_approach_level", Current_level_num == (bend ? 2 : 1));
		station_approach(&Objects[Buddy_objnum], bend);
		if (bend) solid_wall_access(&Objects[Buddy_objnum]);
		return write_navigation_results(output);
	}
	if (public_demo && return_target &&
	    (!std::strcmp(return_target, "countdown-timer") || !std::strcmp(return_target, "countdown-finish") || !std::strcmp(return_target, "opening-alcove"))) {
		Results["scope"] = return_target;
		const auto initial = ConsoleObject->pos;
		const bool alcove = !std::strcmp(return_target, "opening-alcove");
		countdown_station(&Objects[Buddy_objnum], !std::strcmp(return_target, "countdown-timer"), alcove);
		if (alcove) return write_navigation_results(output);
		check("countdown_player_fixed", initial.x == ConsoleObject->pos.x &&
		                                    initial.y == ConsoleObject->pos.y && initial.z == ConsoleObject->pos.z);
		return write_navigation_results(output);
	}
	const int saved_buddy = Buddy_objnum;
	escort_route_reset_navigation();
	if (public_demo && Current_level_num == 1)
		check("navigation_reset_discards_transits", !level_metadata_request_transits()->num_segments);
	const auto rescans = escort_get_route_event_coalesced_rescan_count();
	const auto certificates = escort_get_route_certificate_check_count();
	Buddy_objnum = -1;
	escort_route_monitor_completion();
	check("missing_companion_defers_route_work", escort_get_route_event_coalesced_rescan_count() == rescans &&
	                                                 escort_get_route_certificate_check_count() == certificates);
	Buddy_objnum = saved_buddy;
	escort_route_monitor_completion();
	check("restored_companion_resumes_route_work", escort_get_route_event_coalesced_rescan_count() > rescans);
	if (public_demo && Current_level_num == 1) {
		const auto refreshed = escort_get_route_metadata_rescan_count();
		escort_route_refresh_metadata();
		check("refresh_consumes_own_revision", escort_get_route_metadata_rescan_count() == refreshed);
		// An unrelated wall should stay quiet, but a notification
		// for the active objective still needs a fresh scan.
		escort_route_notify_wall_changed(0);
		escort_route_refresh_metadata();
		const auto idle = escort_get_route_metadata_rescan_count();
		check("refresh_ignores_unrelated_wall", idle == refreshed);
		const auto saved_goal = Escort_route_goal;
		Escort_route_goal.active = 1;
		Escort_route_goal.objective_wall = 0;
		escort_route_notify_wall_changed(0);
		escort_route_refresh_metadata();
		check("refresh_honors_objective_wall", escort_get_route_metadata_rescan_count() == idle + 1);
		Escort_route_goal = saved_goal;
	}
	object *bot = &Objects[Buddy_objnum];
	place(bot, ConsoleObject->segnum);
	// Isolate navigation from combat and stationary unprocessed robot bodies
	for (int i = 0; i <= Highest_object_index; ++i)
		if (i != Buddy_objnum && Objects[i].type == OBJ_ROBOT) obj_delete(i);
	Buddy_allowed_to_talk = 1;
	endpoint_isolation(bot);
	if (Current_level_num == 1) {
		energy_center_key_changes(bot);
		energy_center_arrival(bot);
	}
	if (Current_level_num != 1) triggered_grate(bot);
	if (Current_level_num == 11)
		grate_detour(bot, return_target ? std::atoi(return_target) : 35);
	else if (Current_level_num == 1)
		reactor_arrival(bot, public_demo);
	else
		hostage_request(bot);
	if (Current_level_num == 1)
		stock_door_notifications();
	return write_navigation_results(output);
}
