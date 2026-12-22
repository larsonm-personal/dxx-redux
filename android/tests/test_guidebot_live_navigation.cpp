#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <nlohmann/json.hpp>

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
			Walls[front].flags |= WALL_DOOR_AUTO | WALL_DOOR_OPENED;
			Walls[back].flags |= WALL_DOOR_AUTO | WALL_DOOR_OPENED;
			Walls[front].state = Walls[back].state = WALL_DOOR_CLOSING;
			Escort_route_goal.active = 1;
			Escort_route_goal.objective_wall = back;
			const auto open = escort_get_route_wall_generation();
			do_door_close(0);
			verify("still_flyable", (Walls[front].flags & Walls[back].flags & WALL_DOOR_OPENED) &&
			                            escort_get_route_wall_generation() == open);
			do_door_close(0);
			verify("both_faces_closed", !((Walls[front].flags | Walls[back].flags) & WALL_DOOR_OPENED) &&
			                                escort_get_route_wall_generation() == open + 2 * delta &&
			                                !!escort_get_route_pending_event_mask() == delta);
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

int test_guidebot_live_navigation(const char *output, const char *return_target)
{
	const bool public_demo = !std::strcmp(Current_mission_filename, "d2demo");
	if (Current_level_num == 1) stock_door_firing_pose();
	Results["scope"] = public_demo ? "controlled_public_objective_arrival" : "controlled_live_navigation";
	if (public_demo) {
		check("public_authored_guidebot_exists", Buddy_objnum == 28 && Objects[28].type == OBJ_ROBOT && Objects[28].id == 33 && Objects[28].segnum == 224);
		check("public_authored_reactor_exists", Objects[19].type == OBJ_CNTRLCEN && Objects[19].segnum == 159);
	}
	FrameTime = F1_0 / 60;
	GameTime64 = 20 * F1_0;
	Buddy_messages_suppressed = 1;
	escort_spawn_at_player();
	if (Buddy_objnum < 0 || Buddy_objnum > Highest_object_index) return 1;
	const int saved_buddy = Buddy_objnum;
	escort_route_reset_navigation();
	const auto rescans = escort_get_route_event_coalesced_rescan_count();
	const auto certificates = escort_get_route_certificate_check_count();
	Buddy_objnum = -1;
	escort_route_monitor_completion();
	check("missing_companion_defers_route_work", escort_get_route_event_coalesced_rescan_count() == rescans &&
	                                                 escort_get_route_certificate_check_count() == certificates);
	Buddy_objnum = saved_buddy;
	escort_route_monitor_completion();
	check("restored_companion_resumes_route_work", escort_get_route_event_coalesced_rescan_count() > rescans);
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
	Results["passed"] = Passed;
	std::ofstream file(output);
	file << Results.dump(2) << '\n';
	return file.good() && Passed ? 0 : 1;
}
