#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <nlohmann/json.hpp>

#include "guidebot_route_certifier.h"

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

static void check_prepared_transits()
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
	check("prepared_transits_match_live_hull", same);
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
	set_escort_special_goal(KEY_0);
	check("cancel_releases_station_path", !approach.path_length && !approach.cur_path_index);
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
	obj_delete(carrier);
	update();
	check("carrier_removal_ends_wait", Escort_special_goal != ESCORT_GOAL_ENERGY && !Escort_route_goal.active);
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
extern "C" int xl_navigation_contact_fixture(int destination);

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
	const bool capacity = Num_triggers + 2 <= MAX_TRIGGERS && Num_triggers + 2 <= 127 && Num_walls + 2 <= MAX_WALLS;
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
}
#endif

int test_guidebot_live_navigation(const char *output, const char *return_target)
{
	const bool public_demo = !std::strcmp(Current_mission_filename, "d2demo");
	if (public_demo && Current_level_num == 1) check_prepared_transits();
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
