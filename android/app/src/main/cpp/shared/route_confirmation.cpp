#include "route_confirmation.h"
#include "route_confirmation_player_flight.h"
#ifdef DXX_XL_RUNTIME
#include "preview.h"
#endif

#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include "ai.h"
#include "automap.h"
#include "collide.h"
#include "cntrlcen.h"
#include "controls.h"
#include "endlevel.h"
#include "escort.h"
#include "fireball.h"
#include "fvi.h"
#include "game.h"
#include "render_gameplay_view.h"
#include "gameseg.h"
#include "guidebot_extensions.h"
#include "guidebot_route_internal.h"
#include "inferno.h"
#include "laser.h"
#include "maths.h"
#include "mission.h"
#include "object.h"
#include "player.h"
#include "powerup.h"
#include "robot.h"
#include "secretarea.h"
#include "segment.h"
#include "switch.h"
#include "textures.h"
#include "wall.h"
}

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)

extern "C" int Max_escort_length;

namespace
{
int Configured_speed_percent = 160;
enum controller_phase {
	PHASE_IDLE = 0,
	PHASE_NAVIGATE = 1,
	PHASE_WAIT_FOR_REPLAN = 2
};

struct controller_state {
	route_confirmation_summary summary;
	controller_phase phase;
	escort_route_goal goal;
	level_metadata_route_step step;
	int actor_objnum;
	int target_objnum;
	int target_seg;
	int semantic_target_seg;
	int frontier_wall_num;
	vms_vector target_pos;
	int target_pos_valid;
	vms_vector pickup_source_pos;
	int pickup_carrier_drop;
	int previous_actor_seg;
	vms_vector previous_actor_pos;
	int action_applied;
	unsigned int no_progress_frames;
	unsigned int wait_frames;
	unsigned int replan_wait_frames;
	int pending_restorer_trigger;
	int pending_restorer_wall;
	int crossed_path_closure;
	unsigned int frontier_extension_count;
	unsigned int duplicate_objective_count;
	unsigned int frame_time_remainder;
	int64_t carrier_armed_ticks;
	int64_t next_flare_ticks;
	int flare_fallback_wall_num;
	int64_t flare_fallback_ticks;
	fix best_distance;
	int player_objnum;
	int player_control_type;
	int player_movement_type;
	int player_was_invulnerable;
	fix64 player_invulnerable_time;
	physics_info player_physics;
	int player_sandbox_active;
	unsigned int time_limit_seconds;
};

controller_state State = {};
int Configured_key_goal = -1;
int Configured_segment_goal = -1;
int Configured_exit_goal = -1;
int Configured_prefix_actions = 0;
enum class player_prefix_event { none,
	                             boost_release,
	                             reactor_hits,
	                             timed_door_crossing,
	                             portal_crossing };
player_prefix_event Configured_prefix_event = player_prefix_event::none;
unsigned int Configured_prefix_projectile_hits = 1;
int Configured_prefix_portal_from = -1;
int Configured_prefix_portal_side = -1;
unsigned int Configured_time_limit_seconds =
    ROUTE_CONFIRMATION_DEFAULT_TIME_LIMIT_SECONDS;

int set_visible_flare_target(const object *actor, int segnum, int sidenum,
                             vms_vector *direction);

void capture_rng_boundary(route_confirmation_rng_boundary *boundary)
{
	if (!boundary)
		return;
	d_rand_get_stream_state(D_RNG_SIM, &boundary->simulation.state);
	boundary->simulation.call_count =
	    d_rand_get_stream_call_count(D_RNG_SIM);
	d_rand_get_stream_state(D_RNG_FX, &boundary->effects.state);
	boundary->effects.call_count = d_rand_get_stream_call_count(D_RNG_FX);
}

int valid_object(int objnum)
{
	return objnum >= 0 && objnum <= Highest_object_index &&
	       Objects[objnum].type != OBJ_NONE &&
	       !(Objects[objnum].flags & OF_SHOULD_BE_DEAD);
}

int key_powerup_id(int key_index)
{
	return key_index == 0 ? POW_KEY_BLUE : key_index == 2 ? POW_KEY_GOLD
	                                                      : POW_KEY_RED;
}

int key_player_flag(int key_index)
{
	return key_index == 0 ? PLAYER_FLAGS_BLUE_KEY : key_index == 2 ? PLAYER_FLAGS_GOLD_KEY
	                                                               : PLAYER_FLAGS_RED_KEY;
}

int find_key_object(int key_index)
{
	const int powerup_id = key_powerup_id(key_index);
	for (int objnum = 0; objnum <= Highest_object_index; ++objnum)
		if (valid_object(objnum) && Objects[objnum].type == OBJ_POWERUP &&
		    Objects[objnum].id == powerup_id)
			return objnum;
	return -1;
}

int find_object_in_segment(int type, int segnum)
{
	for (int objnum = 0; objnum <= Highest_object_index; ++objnum)
		if (valid_object(objnum) && Objects[objnum].type == type &&
		    (segnum < 0 || Objects[objnum].segnum == segnum))
			return objnum;
	return -1;
}

void set_key_target_position(const object *actor, int key_objnum,
                             int carrier_drop)
{
	vms_vector segment_center;
	vms_vector contact_offset;
	const object *key = &Objects[key_objnum];
	State.pickup_source_pos = key->pos;
	State.pickup_carrier_drop = carrier_drop;
	State.target_objnum = key_objnum;
	State.target_seg = key->segnum;
	State.target_pos = key->pos;
	/* Static keys may be wall-adjacent, so approach their contact shell from the
	 * segment center.  Carrier drops spawn in navigable space and need the target
	 * one actor radius farther inward: the path follower may stop that far from
	 * its final point. */
	if (actor) {
		compute_segment_center(&segment_center, &Segments[State.target_seg]);
		vm_vec_sub(&contact_offset, &segment_center, &key->pos);
		if (vm_vec_normalize_quick(&contact_offset)) {
			vm_vec_scale(&contact_offset,
			             key->size + (carrier_drop ? 0 : actor->size) -
			                 F1_0 / 8);
			vm_vec_add(&State.target_pos, &key->pos, &contact_offset);
		}
	}
	State.target_pos_valid = 1;
}

int robot_carries_key(const object *objp)
{
	return objp && objp->type == OBJ_ROBOT && objp->contains_count > 0 &&
	       objp->contains_type == OBJ_POWERUP &&
	       objp->contains_id >= POW_KEY_BLUE &&
	       objp->contains_id <= POW_KEY_GOLD;
}

int find_requested_key_source(int key)
{
	const int powerup = find_key_object(key);
	if (powerup >= 0)
		return powerup;
	for (int objnum = 0; objnum <= Highest_object_index; ++objnum)
		if (valid_object(objnum) && robot_carries_key(&Objects[objnum]) &&
		    Objects[objnum].contains_id == key_powerup_id(key))
			return objnum;
	return -1;
}

int requested_exit_wall(void)
{
	const int trigger = State.summary.requested_exit_trigger;
	if (!trigger_exit_flags(trigger))
		return -1;
	for (int wall = 0; wall < Num_walls; ++wall)
		if (wall_trigger_index(Walls[wall].trigger) == trigger)
			return wall;
	return -1;
}

void remove_ordinary_robots(void)
{
	for (int objnum = 0; objnum <= Highest_object_index; ++objnum) {
		object *objp = &Objects[objnum];
		if (objp->type != OBJ_ROBOT || objnum == State.actor_objnum ||
		    Robot_info[objp->id].boss_flag || robot_carries_key(objp)) {
			if (objp->type == OBJ_ROBOT && objnum != State.actor_objnum &&
			    objp->shields >= 0 && !(objp->flags & OF_EXPLODING)) {
				objp->control_type = CT_NONE;
				objp->movement_type = MT_NONE;
				vm_vec_zero(&objp->mtype.phys_info.velocity);
				vm_vec_zero(&objp->mtype.phys_info.thrust);
				vm_vec_zero(&objp->mtype.phys_info.rotvel);
				vm_vec_zero(&objp->mtype.phys_info.rotthrust);
			} else if (objp->type == OBJ_ROBOT && objnum != State.actor_objnum &&
			           objp->control_type == CT_NONE &&
			           (objp->ctype.ai_info.dying_start_time ||
			            (Robot_info[objp->id].boss_flag && Boss_dying))) {
				/* Death rolls advance through AI dispatch before the normal
				 * explosion releases contents. Only living robots stay frozen */
				objp->control_type = CT_AI;
			}
			continue;
		}
		obj_delete(objnum);
	}
}

void restore_player_sandbox(void)
{
	if (!State.player_sandbox_active)
		return;
	if (valid_object(State.player_objnum) &&
	    Objects[State.player_objnum].type == OBJ_PLAYER) {
		object *player = &Objects[State.player_objnum];
		player->control_type = State.player_control_type;
		player->movement_type = State.player_movement_type;
		player->mtype.phys_info = State.player_physics;
	}
	if (State.player_was_invulnerable)
		Players[Player_num].flags |= PLAYER_FLAGS_INVULNERABLE;
	else
		Players[Player_num].flags &= ~PLAYER_FLAGS_INVULNERABLE;
	Players[Player_num].invulnerable_time = State.player_invulnerable_time;
	State.player_sandbox_active = 0;
}

void sandbox_player(object *player)
{
	if (!player)
		return;
	State.player_objnum = (int) (player - Objects);
	State.player_control_type = player->control_type;
	State.player_movement_type = player->movement_type;
	State.player_physics = player->mtype.phys_info;
	State.player_was_invulnerable =
	    (Players[Player_num].flags & PLAYER_FLAGS_INVULNERABLE) != 0;
	State.player_invulnerable_time = Players[Player_num].invulnerable_time;
	State.player_sandbox_active = 1;
	player->control_type = CT_NONE;
	player->movement_type = MT_NONE;
	vm_vec_zero(&player->mtype.phys_info.velocity);
	vm_vec_zero(&player->mtype.phys_info.thrust);
	vm_vec_zero(&player->mtype.phys_info.rotvel);
	vm_vec_zero(&player->mtype.phys_info.rotthrust);
	Players[Player_num].flags |= PLAYER_FLAGS_INVULNERABLE;
	Players[Player_num].invulnerable_time = GameTime64;
}

void fail(int status, const char *problem)
{
	capture_rng_boundary(&State.summary.rng_end);
	State.summary.status = status;
	snprintf(State.summary.problem, sizeof(State.summary.problem), "%s",
	         problem ? problem : "route confirmation failed");
	State.phase = PHASE_IDLE;
	restore_player_sandbox();
}

void set_target_position(const level_metadata_route_step &step)
{
	State.target_pos_valid = 0;
	State.target_objnum = -1;
	State.target_seg = State.goal.target_seg;
	State.frontier_wall_num = -1;
	State.flare_fallback_wall_num = -1;

	if (step.activation_kind ==
	    LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER) {
		State.target_objnum = step.key_carrier_objnum;
		if (!valid_object(State.target_objnum) ||
		    !robot_carries_key(&Objects[State.target_objnum]))
			State.target_objnum = -1;
		if (valid_object(State.target_objnum)) {
			State.target_seg = Objects[State.target_objnum].segnum;
			State.target_pos = Objects[State.target_objnum].pos;
			State.target_pos_valid = 1;
		}
	} else if (step.kind == LEVEL_METADATA_ROUTE_KEY) {
		State.target_objnum = find_key_object(step.key_index);
		if (valid_object(State.target_objnum))
			set_key_target_position(
			    valid_object(State.actor_objnum) ? &Objects[State.actor_objnum]
			                                     : NULL,
			    State.target_objnum, 0);
	} else if (step.kind == LEVEL_METADATA_ROUTE_REACTOR) {
		State.target_objnum = find_object_in_segment(OBJ_CNTRLCEN, step.seg);
		if (valid_object(State.target_objnum)) {
			if (step.activation_pos_valid && State.goal.target_seg >= 0 &&
			    State.goal.target_seg < Num_segments) {
				State.target_seg = State.goal.target_seg;
				State.target_pos.x = step.activation_pos[0];
				State.target_pos.y = step.activation_pos[1];
				State.target_pos.z = step.activation_pos[2];
			} else {
				State.target_seg = Objects[State.target_objnum].segnum;
				State.target_pos = Objects[State.target_objnum].pos;
			}
			State.target_pos_valid = 1;
		}
	} else if (step.kind == LEVEL_METADATA_ROUTE_BOSS) {
		for (int objnum = 0; objnum <= Highest_object_index; ++objnum)
			if (valid_object(objnum) && Objects[objnum].type == OBJ_ROBOT &&
			    Robot_info[Objects[objnum].id].boss_flag &&
			    (step.seg < 0 || Objects[objnum].segnum == step.seg)) {
				State.target_objnum = objnum;
				if (step.activation_pos_valid && State.goal.target_seg >= 0 &&
				    State.goal.target_seg < Num_segments) {
					State.target_seg = State.goal.target_seg;
					State.target_pos.x = step.activation_pos[0];
					State.target_pos.y = step.activation_pos[1];
					State.target_pos.z = step.activation_pos[2];
				} else {
					State.target_seg = Objects[objnum].segnum;
					State.target_pos = Objects[objnum].pos;
				}
				State.target_pos_valid = 1;
				break;
			}
	} else if ((step.activation_kind ==
	                LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER ||
	            step.activation_kind ==
	                LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER) &&
	           step.seg >= 0 && step.seg < Num_segments && step.side >= 0 &&
	           step.side < MAX_SIDES_PER_SEGMENT) {
		State.target_seg = step.seg;
		compute_center_point_on_side(&State.target_pos, &Segments[step.seg],
		                             step.side);
		State.target_pos_valid = 1;
	} else if (step.activation_kind ==
	               LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT &&
	           step.seg >= 0 && step.seg < Num_segments && step.side >= 0 &&
	           step.side < MAX_SIDES_PER_SEGMENT) {
		const int child = Segments[step.seg].children[step.side];
		if (child >= 0 && child < Num_segments) {
			State.target_seg = child;
			compute_segment_center(&State.target_pos, &Segments[child]);
			State.target_pos_valid = 1;
		} else {
			State.target_seg = step.seg;
			compute_center_point_on_side(&State.target_pos,
			                             &Segments[step.seg], step.side);
			State.target_pos_valid = 1;
		}
	} else if (step.activation_pos_valid) {
		State.target_pos.x = step.activation_pos[0];
		State.target_pos.y = step.activation_pos[1];
		State.target_pos.z = step.activation_pos[2];
		State.target_pos_valid = 1;
	} else if (step.switch_guidance_candidate_count > 0) {
		State.target_seg = step.switch_guidance_candidate_seg[0];
		State.target_pos.x = step.switch_guidance_candidate_pos[0][0];
		State.target_pos.y = step.switch_guidance_candidate_pos[0][1];
		State.target_pos.z = step.switch_guidance_candidate_pos[0][2];
		State.target_pos_valid = 1;
	} else if (step.seg >= 0 && step.seg < Num_segments) {
		State.target_seg = step.seg;
		compute_segment_center(&State.target_pos, &Segments[step.seg]);
		State.target_pos_valid = 1;
	}

	if (!State.target_pos_valid && step.wall_num >= 0 &&
	    step.wall_num < Num_walls) {
		const wall *wallp = &Walls[step.wall_num];
		State.target_seg = wallp->segnum;
		compute_center_point_on_side(&State.target_pos,
		                             &Segments[wallp->segnum],
		                             wallp->sidenum);
		State.target_pos_valid = 1;
	}
}

int record_implicitly_completed_steps(const level_metadata_state *metadata,
                                      int first_index, int selected_index)
{
	for (int step_index = first_index; step_index < selected_index;
	     ++step_index) {
		const level_metadata_route_step *step;
		route_confirmation_objective_result *result;
		int already_recorded = 0;
		if (step_index < 0 || step_index >= metadata->route_step_count)
			continue;
		step = &metadata->route_steps[step_index];
		if (step->kind == LEVEL_METADATA_ROUTE_START)
			continue;
		for (int result_index = 0;
		     result_index < State.summary.objective_count; ++result_index)
			if (State.summary.objectives[result_index].route_step_index ==
			        step_index &&
			    State.summary.objectives[result_index].is_switch_restorer ==
			        step->is_switch_restorer &&
			    (step->kind != LEVEL_METADATA_ROUTE_TRIGGER ||
			     State.summary.objectives[result_index].trigger_num == step->trigger_num)) {
				already_recorded = 1;
				break;
			}
		if (already_recorded)
			continue;
		if (State.summary.objective_count >=
		    ROUTE_CONFIRMATION_MAX_OBJECTIVES) {
			fail(ROUTE_CONFIRMATION_FAILED,
			     "route objective result capacity exceeded");
			return 0;
		}
		result = &State.summary.objectives[State.summary.objective_count++];
		memset(result, 0, sizeof(*result));
		result->route_step_index = step_index;
		result->kind = step->kind;
		result->activation_kind = step->activation_kind;
		result->is_switch_restorer = step->is_switch_restorer;
		result->restored_wall_num = step->restored_wall_num;
		result->trigger_num = step->trigger_num;
		result->completed_ticks = State.summary.elapsed_ticks;
		result->completed_frame = State.summary.frame_count;
		snprintf(result->label, sizeof(result->label), "%s", step->label);
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		fprintf(stderr,
		        "ROUTE-CONFIRM implicit step=%d frame=%u ticks=%lld label=%s\n",
		        result->route_step_index, result->completed_frame,
		        (long long) result->completed_ticks, result->label);
#endif
	}
	return 1;
}

bool target_leg_clear(object *actor, const vms_vector *from, int segnum)
{
	vms_vector start = *from;
	fvi_query query = {};
	fvi_info hit = {};
	query.p0 = &start;
	query.p1 = &State.target_pos;
	query.startseg = segnum;
	query.rad = actor->size;
	if (ConsoleObject && ConsoleObject->size > query.rad)
		query.rad = ConsoleObject->size;
	query.thisobjnum = actor - Objects;
	/* Hidden-door approach requires the authored segment before firing at its
	 * face. A coordinate shortcut can instead end in an overlapping segment.
	 * Pickup and switch guidance can legitimately finish across a boundary */
	return find_vector_intersection(&query, &hit) == HIT_NONE &&
	       (State.step.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR ||
	        State.target_seg != State.semantic_target_seg ||
	        hit.hit_seg == State.target_seg);
}

void refine_last_path_point(object *actor)
{
	ai_static *aip;
	point_seg *last;
	if (!actor || !State.target_pos_valid)
		return;
	aip = &actor->ctype.ai_info;
	if (aip->hide_index < 0 || aip->path_length <= 0)
		return;
	last = &Point_segs[aip->hide_index + aip->path_length - 1];
	if (last->segnum == State.target_seg) {
		vms_vector target = State.target_pos;
		if (guidebot_route_adjust_waypoint(actor, State.target_seg, &target)) {
			State.target_pos = target;
			const point_seg *previous = aip->path_length > 1 ? last - 1 : last;
			/* Overlapping coordinates do not prove a segment crossing. Retain
			 * the interior waypoint unless this leg really enters the goal */
			if (target_leg_clear(actor, &previous->point, previous->segnum))
				last->point = target;
		}
	}
}

int objective_was_recorded(const level_metadata_route_step *step, int step_index)
{
	if (!step)
		return 0;
	for (int index = 0; index < State.summary.objective_count; ++index) {
		const route_confirmation_objective_result *completed =
		    &State.summary.objectives[index];
		if (completed->route_step_index == step_index &&
		    completed->kind == step->kind &&
		    completed->activation_kind == step->activation_kind &&
		    completed->is_switch_restorer == step->is_switch_restorer &&
		    (step->kind != LEVEL_METADATA_ROUTE_TRIGGER || completed->trigger_num == step->trigger_num))
			return 1;
	}
	return 0;
}

int prepare_next_goal(int restorer_trigger, int restorer_wall = -1)
{
	const level_metadata_state *metadata;
	int selected_index = -1;
	int route_goal;
	int reopen_unfired_trigger;
	object *actor;

	if (!valid_object(State.actor_objnum)) {
		fail(ROUTE_CONFIRMATION_FAILED, "Guide-Bot object is no longer valid");
		return 0;
	}
	actor = &Objects[State.actor_objnum];
	if (State.summary.requested_segment >= 0) {
		if (State.summary.requested_segment >= Num_segments) {
			fail(ROUTE_CONFIRMATION_FAILED, "requested segment is outside the loaded level");
			return 0;
		}
		level_metadata_rescan_route_to_segment_from_object(State.actor_objnum, State.summary.requested_segment);
	} else if (State.summary.requested_key >= 0) {
		if (Players[Player_num].flags & key_player_flag(State.summary.requested_key)) {
			capture_rng_boundary(&State.summary.rng_end);
			State.summary.status = ROUTE_CONFIRMATION_CONFIRMED;
			State.phase = PHASE_IDLE;
			restore_player_sandbox();
			return 1;
		}
		const int source = find_requested_key_source(State.summary.requested_key);
		if (source < 0) {
			fail(ROUTE_CONFIRMATION_FAILED, "requested key is not present in this world");
			return 0;
		}
		level_metadata_rescan_route_to_segment_from_object(State.actor_objnum, Objects[source].segnum);
	} else if (State.summary.requested_exit_trigger >= 0) {
		const int wall = requested_exit_wall();
		if (wall < 0) {
			fail(ROUTE_CONFIRMATION_FAILED, "requested exit trigger has no valid source");
			return 0;
		}
		level_metadata_rescan_route_to_segment_from_object(State.actor_objnum, Walls[wall].segnum);
	} else
		level_metadata_rescan_route_from_object(State.actor_objnum);
	if (level_metadata_live_route_work_pending()) {
		State.phase = PHASE_WAIT_FOR_REPLAN;
		State.pending_restorer_trigger = restorer_trigger;
		State.pending_restorer_wall = restorer_wall;
		return 1;
	}
	State.replan_wait_frames = 0;
	if (!level_metadata_prepare_guidebot_path_view(State.actor_objnum)) {
		fail(ROUTE_CONFIRMATION_FAILED, "could not prepare live Guide-Bot route view");
		return 0;
	}
	Escort_route_target_mode = ESCORT_ROUTE_TARGET_END_OF_LEVEL;
	route_goal = escort_route_select_next_goal(&State.goal, &selected_index);
	metadata = level_metadata_get_live_route_state();
	if (route_goal == ESCORT_GOAL_UNSPECIFIED || !State.goal.active ||
	    !metadata || selected_index < 0 ||
	    selected_index >= metadata->route_step_count) {
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		route_planner_plan_summary diagnostic_summary = {};
		const int have_summary =
		    level_metadata_get_live_route_plan_summary(&diagnostic_summary);
		fprintf(stderr,
		        "ROUTE-CONFIRM no_goal route_goal=%d active=%d selected=%d "
		        "metadata=%d steps=%d route_status=%d problem=%s "
		        "summary=%d pending=%d terminal=%d frontier=%d readiness=%s\n",
		        route_goal, State.goal.active, selected_index, metadata != NULL,
		        metadata ? metadata->route_step_count : -1,
		        metadata ? metadata->route_status : -1,
		        metadata ? metadata->route_problem : "",
		        have_summary, diagnostic_summary.first_pending_step,
		        diagnostic_summary.first_pending_path_terminal_segment,
		        diagnostic_summary.partial_frontier_segment,
		        level_metadata_route_readiness_name(
		            level_metadata_get_route_readiness()));
#endif
		fail(ROUTE_CONFIRMATION_FAILED, "live Guide-Bot route has no actionable goal");
		return 0;
	}
	if (restorer_trigger >= 0 || restorer_wall >= 0) {
		for (int candidate_index = 0;
		     candidate_index < metadata->route_step_count; ++candidate_index) {
			const level_metadata_route_step *candidate =
			    &metadata->route_steps[candidate_index];
			if (restorer_wall >= 0) {
				if (candidate->kind != LEVEL_METADATA_ROUTE_HIDDEN_DOOR || candidate->wall_num != restorer_wall) continue;
			} else if (candidate->trigger_num != restorer_trigger) continue;
			route_goal =
			    escort_route_build_goal_for_step(candidate, &State.goal);
			if (route_goal != ESCORT_GOAL_UNSPECIFIED) {
				selected_index = candidate_index;
				break;
			}
		}
	}
	/* A live rescan can report an old automatic-door trigger as the first
	 * pending world-state prerequisite even after the actor has crossed that
	 * gate.  Continue with the first uncompleted route objective; if its path
	 * actually reaches a reclosed controlled door, recover_path_door requests
	 * an explicit restorer replan. */
	/* An implicit completion only described the old open wall state. If that
	 * state reverses before the switch was ever fired, its action is needed */
	reopen_unfired_trigger = metadata->route_steps[selected_index].kind == LEVEL_METADATA_ROUTE_TRIGGER &&
	                         objective_was_recorded(&metadata->route_steps[selected_index], selected_index) &&
	                         !escort_route_trigger_was_activated(metadata->route_steps[selected_index].trigger_num);
	if (restorer_trigger < 0 && restorer_wall < 0 && !reopen_unfired_trigger &&
	    metadata->route_steps[selected_index].is_switch_restorer != LEVEL_METADATA_ROUTE_RECOVERY_ACCESS &&
	    objective_was_recorded(&metadata->route_steps[selected_index],
	                           selected_index)) {
		for (int candidate_index = selected_index + 1;
		     candidate_index < metadata->route_step_count; ++candidate_index) {
			const level_metadata_route_step *candidate =
			    &metadata->route_steps[candidate_index];
			if (objective_was_recorded(candidate, candidate_index))
				continue;
			route_goal =
			    escort_route_build_goal_for_step(candidate, &State.goal);
			if (route_goal != ESCORT_GOAL_UNSPECIFIED) {
				selected_index = candidate_index;
				break;
			}
		}
	}
	if (!record_implicitly_completed_steps(
	        metadata, State.summary.current_route_step_index + 1,
	        selected_index))
		return 0;
	State.step = metadata->route_steps[selected_index];
	if (State.summary.requested_exit_trigger >= 0 && State.step.kind == LEVEL_METADATA_ROUTE_UNEXPLORED) {
		const int wall = requested_exit_wall();
		if (wall < 0) {
			fail(ROUTE_CONFIRMATION_FAILED, "requested exit source disappeared");
			return 0;
		}
		State.step.kind = LEVEL_METADATA_ROUTE_EXIT;
		State.step.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT;
		State.step.seg = Walls[wall].segnum;
		State.step.side = Walls[wall].sidenum;
		State.step.wall_num = wall;
		State.step.trigger_num = State.summary.requested_exit_trigger;
		State.step.trigger_type = Triggers[State.step.trigger_num].type;
		snprintf(State.step.label, sizeof(State.step.label), "%s", "Exit trigger");
		route_goal = escort_route_build_goal_for_step(&State.step, &State.goal);
	}
	if (State.summary.requested_key >= 0 && State.step.kind == LEVEL_METADATA_ROUTE_UNEXPLORED) {
		const int source = find_requested_key_source(State.summary.requested_key);
		if (source < 0) {
			fail(ROUTE_CONFIRMATION_FAILED, "requested key source disappeared");
			return 0;
		}
		State.step.kind = LEVEL_METADATA_ROUTE_KEY;
		State.step.key_index = State.summary.requested_key;
		State.step.activation_kind = robot_carries_key(&Objects[source])
		                                 ? LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER
		                                 : LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY;
		const char *color = State.step.key_index == 0 ? "blue" : State.step.key_index == 1 ? "red"
		                                                                                   : "gold";
		snprintf(State.step.label, sizeof(State.step.label), "%s%s key",
		         robot_carries_key(&Objects[source]) ? "Destroy robot carrying " : "", color);
		route_goal = escort_route_build_goal_for_step(&State.step, &State.goal);
	}

	if (reopen_unfired_trigger)
		State.step.is_switch_restorer = LEVEL_METADATA_ROUTE_RECOVERY_ACCESS;
	/* Explicit door recovery can revisit a completed switch, so its cached
	 * firing pose must be ranked from the actor's current side of the door */
	if (restorer_trigger >= 0) {
		if (!level_metadata_prepare_route_step_current(State.actor_objnum, &State.step) ||
		    escort_route_build_goal_for_step(&State.step, &State.goal) == ESCORT_GOAL_UNSPECIFIED) {
			fail(ROUTE_CONFIRMATION_FAILED, "could not prepare current trigger-door recovery guidance");
			return 0;
		}
	}
	/* Publish exactly the selected live goal before asking the same physical
	 * frontier logic used by the in-game Guide-Bot to choose this leg's
	 * reachable navigation endpoint. */
	Escort_route_goal = State.goal;
	if (State.step.requires_guided_missile) {
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		fprintf(stderr, "ROUTE-CONFIRM guided wall=%d trigger=%d launch=%d points=%d instruction=%s\n", State.step.wall_num, State.step.trigger_num, State.step.seg, State.step.guided_missile_point_count, escort_get_route_goal_instruction());
#endif
		fail(ROUTE_CONFIRMATION_UNSUPPORTED, "guided missile objective requires equipment and flight verification");
		return 0;
	}
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	fprintf(stderr,
	        "ROUTE-CONFIRM goal step=%d kind=%d activation=%d actor_seg=%d "
	        "goal_seg=%d step_seg=%d path_terminal=%d activation_pos=%d "
	        "wall=%d trigger=%d label=%s\n",
	        selected_index, State.step.kind, State.step.activation_kind,
	        actor->segnum, State.goal.target_seg, State.step.seg,
	        State.step.path_terminal_segment, State.step.activation_pos_valid,
	        State.step.wall_num, State.step.trigger_num, State.step.label);
#endif
	State.summary.current_route_step_index = selected_index;
	State.summary.current_kind = State.step.kind;
	State.summary.current_activation_kind = State.step.activation_kind;
	State.action_applied = 0;
	set_target_position(State.step);
	{
		const int semantic_target_seg = State.target_seg;
		State.semantic_target_seg = semantic_target_seg;
		const int crossing_exit =
		    State.step.activation_kind ==
		        LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT &&
		    State.step.seg >= 0 && State.step.seg < Num_segments &&
		    State.step.side >= 0 &&
		    State.step.side < MAX_SIDES_PER_SEGMENT &&
		    Segments[State.step.seg].children[State.step.side] ==
		        semantic_target_seg;
		/* Route to the authored exit side first.  Asking ordinary AI path
		 * generation for the segment beyond an exit can produce a very long
		 * alternate path because the exit wall is not ordinarily traversable.
		 * The final adjacent crossing is installed only after reaching the
		 * source segment. */
		const int physical_target_seg = crossing_exit
		                                    ? escort_route_physical_target(
		                                          actor, State.step.seg,
		                                          Max_escort_length)
		                                    : escort_route_physical_target(
		                                          actor, semantic_target_seg,
		                                          Max_escort_length);
		if (physical_target_seg >= 0 && physical_target_seg < Num_segments &&
		    physical_target_seg != semantic_target_seg) {
			State.target_seg = physical_target_seg;
			compute_segment_center(&State.target_pos,
			                       &Segments[physical_target_seg]);
			State.target_pos_valid = 1;
		}
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		fprintf(stderr,
		        "ROUTE-CONFIRM physical_target semantic=%d navigation=%d "
		        "player_key_flags=%d frontier_keyed=%d\n",
		        semantic_target_seg, State.target_seg,
		        Players[Player_num].flags &
		            (PLAYER_FLAGS_BLUE_KEY | PLAYER_FLAGS_RED_KEY |
		             PLAYER_FLAGS_GOLD_KEY),
		        Escort_route_goal.frontier_player_openable_door);
		if (State.target_seg == actor->segnum &&
		    State.target_seg != semantic_target_seg) {
			for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
				const int child = Segments[actor->segnum].children[side];
				const int wall_num = Segments[actor->segnum].sides[side].wall_num;
				fprintf(stderr,
				        "ROUTE-CONFIRM frontier_side seg=%d side=%d child=%d "
				        "passable=%d wall=%d type=%d state=%d flags=%d keys=%d\n",
				        actor->segnum, side, child,
				        level_metadata_guidebot_side_passable_current(
				            actor->segnum, side),
				        wall_num, wall_num >= 0 ? Walls[wall_num].type : -1,
				        wall_num >= 0 ? Walls[wall_num].state : -1,
				        wall_num >= 0 ? Walls[wall_num].flags : 0,
				        wall_num >= 0 ? Walls[wall_num].keys : 0);
			}
		}
#endif
	}
	if (State.target_seg < 0 || State.target_seg >= Num_segments) {
		fail(ROUTE_CONFIRMATION_FAILED, "route goal has no valid physical target segment");
		return 0;
	}
	if (State.step.activation_kind ==
	        LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT &&
	    State.target_seg == State.semantic_target_seg)
		create_path_to_segment(actor, State.target_seg, Max_escort_length, 1);
	else
		create_guidebot_route_path_to_segment(actor, State.target_seg,
		                                      Max_escort_length, 1);
	actor->ctype.ai_info.SKIP_AI_COUNT = 0;
	Ai_local_info[State.actor_objnum].mode = AIM_GOTO_OBJECT;
	refine_last_path_point(actor);

	if (actor->segnum != State.target_seg &&
	    actor->ctype.ai_info.path_length <= 0) {
		fail(ROUTE_CONFIRMATION_FAILED, "Guide-Bot path generation returned no path");
		return 0;
	}
	State.previous_actor_seg = actor->segnum;
	State.previous_actor_pos = actor->pos;
	State.action_applied = 0;
	State.no_progress_frames = 0;
	State.wait_frames = 0;
	State.frontier_extension_count = 0;
	State.carrier_armed_ticks =
	    State.step.activation_kind ==
	            LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER
	        ? State.summary.elapsed_ticks
	        : -1;
	State.best_distance = State.target_pos_valid
	                          ? vm_vec_dist_quick(&actor->pos, &State.target_pos)
	                          : 0x7fffffff;
	State.phase = PHASE_NAVIGATE;
	return 1;
}

int extend_current_goal_from_frontier(void)
{
	object *actor;
	int physical_target_seg;
	const int previous_target_seg = State.target_seg;
	if (!valid_object(State.actor_objnum)) {
		fail(ROUTE_CONFIRMATION_FAILED, "Guide-Bot object is no longer valid");
		return 0;
	}
	++State.frontier_extension_count;
	actor = &Objects[State.actor_objnum];
	if (State.step.activation_kind ==
	        LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT &&
	    State.step.seg >= 0 && State.step.seg < Num_segments &&
	    State.step.side >= 0 && State.step.side < MAX_SIDES_PER_SEGMENT &&
	    actor->segnum == State.step.seg &&
	    Segments[State.step.seg].children[State.step.side] ==
	        State.semantic_target_seg) {
		State.target_seg = State.semantic_target_seg;
		compute_segment_center(&State.target_pos,
		                       &Segments[State.target_seg]);
		State.target_pos_valid = 1;
		create_path_to_segment(actor, State.target_seg, 4, 1);
		actor->ctype.ai_info.SKIP_AI_COUNT = 0;
		Ai_local_info[State.actor_objnum].mode = AIM_GOTO_OBJECT;
		refine_last_path_point(actor);
		State.previous_actor_seg = actor->segnum;
		State.previous_actor_pos = actor->pos;
		State.no_progress_frames = 0;
		State.wait_frames = 0;
		State.best_distance =
		    vm_vec_dist_quick(&actor->pos, &State.target_pos);
		return 1;
	}
	/* Door and trigger animation gets a chance to settle every frame.  A full
	 * live metadata refresh is only needed periodically while the same physical
	 * frontier remains closed; rebuilding it every simulated second can exhaust
	 * the legacy Guide-Bot planner's shared path workspace. */
	if (State.frontier_extension_count > 1 &&
	    State.frontier_extension_count != 4 &&
	    State.frontier_extension_count != 8) {
		vm_vec_zero(&actor->mtype.phys_info.velocity);
		vm_vec_zero(&actor->mtype.phys_info.thrust);
		State.no_progress_frames = 0;
		State.wait_frames = 0;
		return 1;
	}
	if (!level_metadata_prepare_guidebot_path_view(State.actor_objnum)) {
		fail(ROUTE_CONFIRMATION_FAILED,
		     "could not refresh the Guide-Bot frontier path view");
		return 0;
	}
	Escort_route_goal = State.goal;
	set_target_position(State.step);
	State.semantic_target_seg = State.target_seg;
	physical_target_seg = escort_route_physical_target(
	    actor,
	    State.step.activation_kind ==
	            LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT
	        ? State.step.seg
	        : State.semantic_target_seg,
	    Max_escort_length);
	if (physical_target_seg >= 0 && physical_target_seg < Num_segments &&
	    physical_target_seg != State.semantic_target_seg) {
		State.target_seg = physical_target_seg;
		compute_segment_center(&State.target_pos,
		                       &Segments[physical_target_seg]);
		State.target_pos_valid = 1;
	}
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	fprintf(stderr,
	        "ROUTE-CONFIRM extend_frontier attempt=%u actor_seg=%d "
	        "semantic=%d navigation=%d keyed=%d\n",
	        State.frontier_extension_count, actor->segnum,
	        State.semantic_target_seg, State.target_seg,
	        Escort_route_goal.frontier_player_openable_door);
#endif
	if (State.target_seg < 0 || State.target_seg >= Num_segments) {
		fail(ROUTE_CONFIRMATION_FAILED,
		     "frontier extension has no valid physical target segment");
		return 0;
	}
	// Reaching one frontier and extending beyond it is progress, not a failed retry
	if (State.target_seg != previous_target_seg)
		State.frontier_extension_count = 0;
	else if (State.frontier_extension_count >= 8) {
		fail(ROUTE_CONFIRMATION_TIMEOUT,
		     "physical route frontier did not open after 8 interaction attempts");
		return 0;
	}
	/* A closed one-sided frontier can legitimately leave the actor in the same
	 * physical target segment for several interaction retries.  Rebuilding a
	 * zero-length Guide-Bot path each second needlessly consumes the shared path
	 * pool and eventually corrupts it. */
	if (actor->segnum != State.target_seg) {
		create_guidebot_route_path_to_segment(actor, State.target_seg,
		                                      Max_escort_length, 1);
		refine_last_path_point(actor);
	}
	actor->ctype.ai_info.SKIP_AI_COUNT = 0;
	Ai_local_info[State.actor_objnum].mode = AIM_GOTO_OBJECT;
	if (actor->segnum != State.target_seg &&
	    actor->ctype.ai_info.path_length <= 0) {
		fail(ROUTE_CONFIRMATION_FAILED,
		     "Guide-Bot frontier extension returned no path");
		return 0;
	}
	State.previous_actor_seg = actor->segnum;
	State.previous_actor_pos = actor->pos;
	State.no_progress_frames = 0;
	State.wait_frames = 0;
	State.best_distance = State.target_pos_valid
	                          ? vm_vec_dist_quick(&actor->pos,
	                                              &State.target_pos)
	                          : 0x7fffffff;
	return 1;
}

int actor_reached_target(const object *actor)
{
	fix distance;
	fix tolerance;
	if (!actor)
		return 0;
	if (actor->segnum != State.target_seg) {
		if (State.target_seg == State.semantic_target_seg ||
		    !Escort_route_goal.frontier_player_openable_door ||
		    actor->segnum < 0 || actor->segnum >= Num_segments ||
		    State.target_seg < 0 || State.target_seg >= Num_segments ||
		    find_connect_side(&Segments[State.target_seg],
		                      &Segments[actor->segnum]) < 0 ||
		    !State.target_pos_valid ||
		    vm_vec_dist_quick(&actor->pos, &State.target_pos) >
		        actor->size + F1_0 / 16)
			return 0;
	}
	if (State.step.activation_kind ==
	        LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY &&
	    State.target_seg == State.semantic_target_seg &&
	    valid_object(State.target_objnum))
		return vm_vec_dist_quick(
		           &actor->pos, &Objects[State.target_objnum].pos) <=
		       actor->size + Objects[State.target_objnum].size;
	if (!State.target_pos_valid)
		return 1;
	distance = vm_vec_dist_quick(&actor->pos, &State.target_pos);
	tolerance = actor->size + i2f(4);
	return distance <= tolerance;
}

int actor_reached_switch_firing_position(const object *actor)
{
	if (actor_reached_target(actor))
		return 1;
	if (!actor || State.target_seg != State.semantic_target_seg ||
	    actor->segnum < 0 || actor->segnum >= Num_segments)
		return 0;
	// The selected firing waypoint is guidance, not a prerequisite for a shot
	// Take a verified opportunity before moving away or a timed door closes
	const int from[3] = { actor->pos.x, actor->pos.y, actor->pos.z };
	if (!level_metadata_wall_shootable_from_position(actor->segnum, from, State.step.wall_num))
		return 0;
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	fprintf(stderr, "ROUTE-CONFIRM verified switch shot actor_seg=%d target_seg=%d wall=%d\n",
	        actor->segnum, State.target_seg, State.step.wall_num);
#endif
	return 1;
}

int objective_source(int *segnum, int *sidenum)
{
	if (State.step.wall_num >= 0 && State.step.wall_num < Num_walls) {
		*segnum = Walls[State.step.wall_num].segnum;
		*sidenum = Walls[State.step.wall_num].sidenum;
		return 1;
	}
	if (State.step.seg >= 0 && State.step.seg < Num_segments &&
	    State.step.side >= 0 && State.step.side < MAX_SIDES_PER_SEGMENT) {
		*segnum = State.step.seg;
		*sidenum = State.step.side;
		return 1;
	}
	return 0;
}

int target_is_visible(const object *actor, const object *target)
{
	fvi_query query = {};
	fvi_info hit = {};
	vms_vector start;
	vms_vector end;
	int fate;
	if (!actor || !target)
		return 0;
	start = actor->pos;
	end = target->pos;
	query.p0 = &start;
	query.p1 = &end;
	query.startseg = actor->segnum;
	query.rad = 0;
	query.thisobjnum = (short) (actor - Objects);
	query.ignore_obj_list = NULL;
	// Match weapon rays through transparent openings in grates
	query.flags = FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS | FQ_TRANSPOINT;
	fate = find_vector_intersection(&query, &hit);
	return fate == HIT_NONE ||
	       (fate == HIT_OBJECT && hit.hit_object == target - Objects);
}

int actor_swept_contacted_object(const object *actor, const object *target)
{
	fvi_query query = {};
	fvi_info hit = {};
	vms_vector start;
	vms_vector end;
	if (!actor || !target)
		return 0;
	if (vm_vec_dist_quick(&actor->pos, &target->pos) <=
	    actor->size + target->size)
		return 1;
	start = State.previous_actor_pos;
	end = actor->pos;
	query.p0 = &start;
	query.p1 = &end;
	query.startseg = State.previous_actor_seg;
	query.rad = actor->size;
	query.thisobjnum = (short) (actor - Objects);
	query.ignore_obj_list = NULL;
	query.flags = FQ_CHECK_OBJS;
	return find_vector_intersection(&query, &hit) == HIT_OBJECT &&
	       hit.hit_object == target - Objects;
}

void record_objective_and_replan(void)
{
	route_confirmation_objective_result *result;
	for (int index = 0; index < State.summary.objective_count; ++index) {
		const route_confirmation_objective_result *completed =
		    &State.summary.objectives[index];
		if (completed->route_step_index ==
		        State.summary.current_route_step_index &&
		    completed->kind == State.step.kind &&
		    completed->activation_kind == State.step.activation_kind &&
		    completed->is_switch_restorer == State.step.is_switch_restorer &&
		    (State.step.kind != LEVEL_METADATA_ROUTE_TRIGGER || completed->trigger_num == State.step.trigger_num)) {
			/* Restorer triggers can reactivate an already completed semantic
			 * step while later prerequisites are being resolved.  Execute and
			 * replan it, but keep one timing entry per authored objective. */
			if (++State.duplicate_objective_count > 32)
				fail(ROUTE_CONFIRMATION_TIMEOUT,
				     "semantic objective repeated without route advancement");
			else
				prepare_next_goal(-1);
			return;
		}
	}
	State.duplicate_objective_count = 0;
	if (State.summary.objective_count >= ROUTE_CONFIRMATION_MAX_OBJECTIVES) {
		fail(ROUTE_CONFIRMATION_FAILED, "route objective result capacity exceeded");
		return;
	}
	result = &State.summary.objectives[State.summary.objective_count++];
	memset(result, 0, sizeof(*result));
	result->route_step_index = State.summary.current_route_step_index;
	result->kind = State.step.kind;
	result->activation_kind = State.summary.current_activation_kind;
	result->is_switch_restorer = State.step.is_switch_restorer;
	result->restored_wall_num = State.step.restored_wall_num;
	result->trigger_num = State.step.trigger_num;
	result->completed_ticks = State.summary.elapsed_ticks;
	result->completed_frame = State.summary.frame_count;
	snprintf(result->label, sizeof(result->label), "%s", State.step.label);
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	fprintf(stderr,
	        "ROUTE-CONFIRM complete step=%d frame=%u ticks=%lld label=%s\n",
	        result->route_step_index, result->completed_frame,
	        (long long) result->completed_ticks, result->label);
#endif
	if ((State.summary.requested_segment < 0 && State.step.kind == LEVEL_METADATA_ROUTE_EXIT) ||
	    (State.summary.requested_segment >= 0 && State.step.kind == LEVEL_METADATA_ROUTE_UNEXPLORED &&
	     valid_object(State.actor_objnum) && Objects[State.actor_objnum].segnum == State.summary.requested_segment)) {
		capture_rng_boundary(&State.summary.rng_end);
		State.summary.status = ROUTE_CONFIRMATION_CONFIRMED;
		State.phase = PHASE_IDLE;
		restore_player_sandbox();
		return;
	}
	prepare_next_goal(-1);
}

int closing_trigger_intersects_path(const object *actor, int trigger_num)
{
	const trigger *source = &Triggers[trigger_num];
	const ai_static *path = &actor->ctype.ai_info;
	if ((source->type != TT_CLOSE_WALL && source->type != TT_CLOSE_DOOR) ||
	    (source->flags & TF_DISABLED) ||
	    path->hide_index < 0 || path->path_length <= 0 ||
	    (path->PATH_DIR != 1 && path->PATH_DIR != -1) ||
	    path->hide_index + path->path_length > MAX_POINT_SEGS)
		return 0;
	int previous = actor->segnum;
	for (int index = path->cur_path_index;
	     index >= 0 && index < path->path_length; index += path->PATH_DIR) {
		const int next = Point_segs[path->hide_index + index].segnum;
		for (int link = 0; link < source->num_links && link < MAX_WALLS_PER_LINK; ++link) {
			const int segment = source->seg[link], side = source->side[link];
			if (segment < 0 || segment >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
				continue;
			const int child = Segments[segment].children[side];
			if ((previous == segment && next == child) || (previous == child && next == segment))
				return 1;
		}
		previous = next;
	}
	return 0;
}

int crossed_path_is_closing(void)
{
	const trigger *source = &Triggers[State.crossed_path_closure - 1];
	for (int link = 0; link < source->num_links && link < MAX_WALLS_PER_LINK; ++link) {
		const int segment = source->seg[link], side = source->side[link];
		if (segment < 0 || segment >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
			continue;
		const int wall_num = Segments[segment].sides[side].wall_num;
		if (wall_num >= 0 && wall_num < Num_walls &&
		    (Walls[wall_num].state == WALL_DOOR_DECLOAKING || Walls[wall_num].state == WALL_DOOR_CLOSING))
			return 1;
	}
	return 0;
}

void apply_incidental_crossed_trigger(object *actor)
{
	int side;
	int wall_num;
	int trigger_num;
	if (!actor || State.previous_actor_seg < 0 ||
	    State.previous_actor_seg >= Num_segments ||
	    actor->segnum == State.previous_actor_seg)
		return;
	side = find_connect_side(&Segments[actor->segnum],
	                         &Segments[State.previous_actor_seg]);
	if (side < 0)
		return;
	wall_num = Segments[State.previous_actor_seg].sides[side].wall_num;
	if (wall_num < 0 || wall_num >= Num_walls)
		return;
	trigger_num = wall_trigger_index(Walls[wall_num].trigger);
	if (trigger_num < 0 || trigger_num >= Num_triggers)
		return;
	/* The proxy represents the player following Guide-Bot through this portal
	 * Native player movement fires every crossed trigger, including door opens
	 * and closes; restricting this to OPEN_WALL loses real route state */
	/* Level transitions belong to the explicit exit objective, which verifies
	 * completion without loading a different level into the running proof */
	if (trigger_exit_flags(trigger_num))
		return;
	/* The named trigger objective below owns both activation and timing. */
	if ((State.step.activation_kind ==
	         LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER ||
	     State.step.activation_kind ==
	         LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER) &&
	    State.step.seg == State.previous_actor_seg &&
	    State.step.side == side)
		return;
	const int closes_path = closing_trigger_intersects_path(actor, trigger_num);
	check_trigger(&Segments[State.previous_actor_seg], (short) side,
	              (short) State.player_objnum, 0);
	if (closes_path) {
		State.crossed_path_closure = trigger_num + 1;
		State.replan_wait_frames = 0;
	}
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	fprintf(stderr,
	        "ROUTE-CONFIRM incidental trigger=%d seg=%d side=%d actor_seg=%d\n",
	        trigger_num, State.previous_actor_seg, side, actor->segnum);
#endif
}

int actor_is_close_to_side(const object *actor, int segnum, int sidenum)
{
	vms_vector center;
	fix radius = 0;
	int vertices[4];
	if (!actor || segnum < 0 || segnum >= Num_segments || sidenum < 0 ||
	    sidenum >= MAX_SIDES_PER_SEGMENT)
		return 0;
	compute_center_point_on_side(&center, &Segments[segnum], sidenum);
	get_side_verts(vertices, segnum, sidenum);
	for (int vertex = 0; vertex < 4; ++vertex) {
		const fix distance =
		    vm_vec_dist_quick(&center, &Vertices[vertices[vertex]]);
		if (distance > radius)
			radius = distance;
	}
	return vm_vec_dist_quick(&actor->pos, &center) <=
	       radius + actor->size + i2f(2);
}

int apply_flare_fallback(object *actor, int segnum, int sidenum, int wall_num)
{
	vms_vector direction;
	if (!actor || wall_num < 0 || wall_num >= Num_walls ||
	    wall_num != State.flare_fallback_wall_num ||
	    State.summary.elapsed_ticks < State.flare_fallback_ticks ||
	    (Walls[wall_num].type != WALL_DOOR &&
	     Walls[wall_num].type != WALL_BLASTABLE) ||
	    (Walls[wall_num].type == WALL_DOOR &&
	     Walls[wall_num].state != WALL_DOOR_CLOSED) ||
	    (Walls[wall_num].type == WALL_BLASTABLE &&
	     (Walls[wall_num].flags & WALL_BLASTED)) ||
	    !actor_is_close_to_side(actor, segnum, sidenum) ||
	    !set_visible_flare_target(actor, segnum, sidenum, &direction))
		return 0;
	if (Walls[wall_num].type == WALL_BLASTABLE)
		wall_damage(&Segments[segnum], sidenum, i2f(1000));
	else
		wall_hit_process(&Segments[segnum], sidenum, i2f(1000), Player_num,
		                 ConsoleObject);
	State.flare_fallback_wall_num = -1;
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	fprintf(stderr,
	        "ROUTE-CONFIRM close flare fallback wall=%d seg=%d side=%d "
	        "actor_seg=%d\n",
	        wall_num, segnum, sidenum, actor->segnum);
#endif
	return Walls[wall_num].type == WALL_BLASTABLE
	           ? (Walls[wall_num].flags & WALL_BLASTED) != 0
	           : Walls[wall_num].state != WALL_DOOR_CLOSED;
}

int next_actor_path_index(const object *actor)
{
	const ai_static *aip = &actor->ctype.ai_info;
	int closest = -1;
	for (int index = 0; aip->hide_index >= 0 && index < aip->path_length; ++index) {
		if (Point_segs[aip->hide_index + index].segnum == actor->segnum &&
		    (closest < 0 || abs(index - aip->cur_path_index) < abs(closest - aip->cur_path_index)))
			closest = index;
	}
	return closest >= 0 ? closest + aip->PATH_DIR : aip->cur_path_index;
}

void recover_path_door(object *actor)
{
	ai_static *aip;
	int next_index;
	int next_seg;
	int side = -1;
	int wall_num;
	int controlling_trigger;
	int opposite_wall = -1;
	if (!actor)
		return;
	aip = &actor->ctype.ai_info;
	if (aip->hide_index < 0 || aip->path_length <= 0)
		return;
	/* The AI advances cur_path_index as it commits to the point across a
	 * doorway, before the actor necessarily crosses that doorway.  Prefer the
	 * current point when it is already in the adjacent segment, and otherwise
	 * inspect the following point. */
	next_index = aip->cur_path_index;
	for (int attempt = 0; attempt < 2; ++attempt,
	         next_index += aip->PATH_DIR) {
		if (next_index < 0 || next_index >= aip->path_length)
			break;
		next_seg = Point_segs[aip->hide_index + next_index].segnum;
		if (next_seg == actor->segnum)
			continue;
		side = find_connect_side(&Segments[next_seg], &Segments[actor->segnum]);
		if (side >= 0)
			break;
	}
	if (side < 0)
		return;
	wall_num = Segments[actor->segnum].sides[side].wall_num;
	if (wall_num < 0 || wall_num >= Num_walls)
		return;
	controlling_trigger = wall_trigger_index(Walls[wall_num].controlling_trigger);
	const int opposite_side = find_connect_side(&Segments[actor->segnum], &Segments[next_seg]);
	if (opposite_side >= 0) opposite_wall = Segments[next_seg].sides[opposite_side].wall_num;
	if (controlling_trigger < 0 && opposite_wall >= 0 && opposite_wall < Num_walls)
		controlling_trigger = wall_trigger_index(Walls[opposite_wall].controlling_trigger);
	int remote_reopener = 0;
	const level_metadata_state *metadata = level_metadata_get_live_route_state();
	if (metadata && opposite_wall >= 0 && opposite_wall < Num_walls &&
	    Walls[opposite_wall].type == WALL_DOOR && !(Walls[opposite_wall].flags & WALL_DOOR_LOCKED)) {
		for (int index = 0; index < metadata->route_step_count; ++index) {
			const level_metadata_route_step *step = &metadata->route_steps[index];
			if (step->kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR && step->wall_num == opposite_wall) {
				remote_reopener = 1;
				break;
			}
		}
	}
	/* Authored open flags can make a door flyable despite a closed animation
	 * state; recovery must agree with native collision before replanning */
	if (Walls[wall_num].type == WALL_DOOR &&
	    Walls[wall_num].state == WALL_DOOR_CLOSED &&
	    (Walls[wall_num].flags & WALL_DOOR_LOCKED) &&
	    !(WALL_IS_DOORWAY(&Segments[actor->segnum], side) & WID_FLY_FLAG) &&
	    actor_is_close_to_side(actor, actor->segnum, side)) {
		if (controlling_trigger >= 0) {
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			fprintf(stderr,
			        "ROUTE-CONFIRM replan closed trigger door wall=%d trigger=%d "
			        "seg=%d side=%d actor_seg=%d\n",
			        wall_num, controlling_trigger, actor->segnum, side,
			        actor->segnum);
#endif
			prepare_next_goal(controlling_trigger);
		} else if (remote_reopener) {
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			fprintf(stderr, "ROUTE-CONFIRM replan closed remote door wall=%d remote=%d actor_seg=%d\n", wall_num, opposite_wall, actor->segnum);
#endif
			prepare_next_goal(-1, opposite_wall);
		} else {
			/* An incidental opening can expire after entering from the other
			 * face; rebuild from the actual world even without a planned opener */
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			fprintf(stderr, "ROUTE-CONFIRM replan closed path door wall=%d actor_seg=%d\n", wall_num, actor->segnum);
#endif
			prepare_next_goal(-1);
		}
		return;
	}
	if (Walls[wall_num].type == WALL_DOOR)
		apply_flare_fallback(actor, actor->segnum, side, wall_num);
}

int route_door_projectile(int wall_num)
{
	/* Native force fields bounce energy shots before door interaction
	 * Use a ballistic shot for the simulated player's door assistance */
	if (wall_num >= 0 && wall_num < Num_walls) {
		const wall *wallp = &Walls[wall_num];
		if (wallp->type == WALL_DOOR &&
		    (TmapInfo[Segments[wallp->segnum].sides[wallp->sidenum].tmap_num].flags & TMI_FORCE_FIELD))
			return VULCAN_ID;
	}
	return FLARE_ID;
}

int wall_accepts_route_flare(int wall_num)
{
	const wall *wallp;
	int child;
	if (wall_num < 0 || wall_num >= Num_walls)
		return 0;
	wallp = &Walls[wall_num];
	if (wallp->type == WALL_BLASTABLE)
		return !(wallp->flags & WALL_BLASTED);
	if (wallp->type != WALL_DOOR || wallp->state != WALL_DOOR_CLOSED ||
	    (wallp->flags & WALL_DOOR_LOCKED) ||
	    wallp->clip_num < 0 || wallp->clip_num >= Num_wall_anims)
		return 0;
	if (wallp->keys == KEY_NONE &&
	    (WallAnims[wallp->clip_num].flags & WCF_HIDDEN)) {
		child = Segments[wallp->segnum].children[wallp->sidenum];
		if (child < 0 || child >= Num_segments ||
		    !Automap_visited[wallp->segnum] || !Automap_visited[child])
			return 0;
	}
	return wallp->keys == KEY_NONE ||
	       (wallp->keys & Players[Player_num].flags);
}

int set_visible_flare_target(const object *actor, int segnum, int sidenum,
                             vms_vector *direction)
{
	fvi_query query = {};
	fvi_info hit = {};
	vms_vector start;
	vms_vector target;
	vms_vector end;
	if (!actor || !direction || segnum < 0 || segnum >= Num_segments ||
	    sidenum < 0 || sidenum >= MAX_SIDES_PER_SEGMENT)
		return 0;
	compute_center_point_on_side(&target, &Segments[segnum], sidenum);
	start = actor->pos;
	query.p0 = &start;
	query.p1 = &end;
	query.startseg = actor->segnum;
	query.thisobjnum = (short) (actor - Objects);
	// Match projectile physics: a transparent texel is not a wall impact
	query.rad = level_metadata_get_weapon_projectile_radius(route_door_projectile(Segments[segnum].sides[sidenum].wall_num));
	query.flags = FQ_IGNORE_POWERUPS | FQ_TRANSPOINT;
	auto hits_face = [&](const vms_vector &point) {
		vm_vec_sub(direction, &point, &actor->pos);
		if (!vm_vec_normalize_quick(direction))
			return false;
		end = point;
		vm_vec_scale_add2(&end, direction, F1_0);
		return find_vector_intersection(&query, &hit) == HIT_WALL &&
		       hit.hit_side_seg == segnum && hit.hit_side == sidenum;
	};
	const int wall = Segments[segnum].sides[sidenum].wall_num;
	if (wall >= 0 && wall < Num_walls && Walls[wall].type == WALL_DOOR &&
	    wall == State.step.wall_num &&
	    (State.step.seg != segnum ||
	     (State.step.aim_pos_valid &&
	      (State.step.aim_pos[0] != target.x || State.step.aim_pos[1] != target.y || State.step.aim_pos[2] != target.z)))) {
		/* Recheck remote shots from the actual firing position, even when the
		 * planned aim was the door center.  A single long cast can miss geometry
		 * that stops the real projectile; use the planner's segmented check and
		 * face sampling to find an ordinary clear shot from the current pose */
		const int from[3] = { actor->pos.x, actor->pos.y, actor->pos.z };
		int aim[3];
		if (!level_metadata_door_shot_aim_from_position(actor->segnum, from, wall, aim))
			return 0;
		target.x = aim[0];
		target.y = aim[1];
		target.z = aim[2];
		vm_vec_sub(direction, &target, &actor->pos);
		return vm_vec_normalize_quick(direction) != 0;
	}
	if (hits_face(target))
		return 1;
	// Aim at an opaque portion when the center of a blastable grate is a hole
	int vertices[4];
	get_side_verts(vertices, segnum, sidenum);
	for (int vertex = 0; vertex < 4; ++vertex) {
		vms_vector point;
		vm_vec_avg(&point, &target, &Vertices[vertices[vertex]]);
		if (hits_face(point))
			return 1;
		vms_vector edge;
		vm_vec_avg(&edge, &Vertices[vertices[vertex]], &Vertices[vertices[(vertex + 1) % 4]]);
		vm_vec_avg(&point, &target, &edge);
		if (hits_face(point))
			return 1;
	}
	return 0;
}

int find_route_flare_target(object *actor, int *segnum, int *sidenum,
                            int *wall_num, vms_vector *direction)
{
	ai_static *aip;
	int previous_seg;
	if (!actor || !segnum || !sidenum || !wall_num || !direction)
		return 0;
	aip = &actor->ctype.ai_info;
	if (State.step.activation_kind ==
	        LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL &&
	    objective_source(segnum, sidenum)) {
		const int objective_wall =
		    Segments[*segnum].sides[*sidenum].wall_num;
		if (wall_accepts_route_flare(objective_wall) &&
		    set_visible_flare_target(actor, *segnum, *sidenum, direction)) {
			*wall_num = objective_wall;
			return 1;
		}
	}
	if (!State.action_applied &&
	    (State.step.activation_kind ==
	         LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR ||
	     State.step.activation_kind ==
	         LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER) &&
	    objective_source(segnum, sidenum)) {
		const int objective_wall =
		    Segments[*segnum].sides[*sidenum].wall_num;
		if (objective_wall >= 0 && objective_wall < Num_walls &&
		    Walls[objective_wall].type == WALL_DOOR &&
		    Walls[objective_wall].state == WALL_DOOR_CLOSED &&
		    !(Walls[objective_wall].flags & WALL_DOOR_LOCKED) &&
		    Walls[objective_wall].clip_num >= 0 &&
		    Walls[objective_wall].clip_num < Num_wall_anims &&
		    (Walls[objective_wall].keys == KEY_NONE ||
		     (Walls[objective_wall].keys & Players[Player_num].flags)) &&
		    set_visible_flare_target(actor, *segnum, *sidenum, direction)) {
			*wall_num = objective_wall;
			return 1;
		}
	}
	for (int path_pass = 0; path_pass < 2; ++path_pass) {
		previous_seg = actor->segnum;
		const int first_path_offset = path_pass == 0 ? aip->cur_path_index + aip->PATH_DIR : next_actor_path_index(actor);
		for (int lookahead = 0; aip->hide_index >= 0 && lookahead < 3;
		     ++lookahead) {
			const int path_offset =
			    first_path_offset + lookahead * aip->PATH_DIR;
			const int path_index = aip->hide_index + path_offset;
			int side;
			if (path_offset < 0 || path_offset >= aip->path_length)
				break;
			const int next_seg = Point_segs[path_index].segnum;
			if (next_seg == previous_seg)
				continue;
			side = find_connect_side(&Segments[next_seg], &Segments[previous_seg]);
			if (side >= 0) {
				const int candidate_wall =
				    Segments[previous_seg].sides[side].wall_num;
				if (wall_accepts_route_flare(candidate_wall) &&
				    set_visible_flare_target(actor, previous_seg, side,
				                             direction)) {
					*segnum = previous_seg;
					*sidenum = side;
					*wall_num = candidate_wall;
					return 1;
				}
			}
			previous_seg = next_seg;
		}
	}
	if (State.target_seg != State.semantic_target_seg &&
	    actor_reached_target(actor)) {
		/* Prefer doors requiring player assistance, but a segment-wide hint
		 * must not hide another usable door on the route */
		for (int priority = 0; priority < (Escort_route_goal.frontier_player_openable_door ? 2 : 1); ++priority) {
			for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
				const int candidate_wall =
				    Segments[State.target_seg].sides[side].wall_num;
				const bool player_door = candidate_wall >= 0 && candidate_wall < Num_walls &&
				                         (Walls[candidate_wall].keys != KEY_NONE ||
				                          (Walls[candidate_wall].flags & WALL_BUDDY_PROOF));
				if (Escort_route_goal.frontier_player_openable_door &&
				    (priority == 0) != player_door)
					continue;
				if (wall_accepts_route_flare(candidate_wall) &&
				    set_visible_flare_target(actor, State.target_seg, side,
				                             direction)) {
					*segnum = State.target_seg;
					*sidenum = side;
					*wall_num = candidate_wall;
					State.frontier_wall_num = candidate_wall;
					return 1;
				}
			}
		}
	}
	return 0;
}

void fire_path_flare(object *actor)
{
	int segnum;
	int sidenum;
	int wall_num;
	int weapon_objnum;
	vms_vector direction;
	vms_vector target;
	if (State.flare_fallback_wall_num >= 0 &&
	    State.flare_fallback_wall_num < Num_walls &&
	    Walls[State.flare_fallback_wall_num].state != WALL_DOOR_CLOSED)
		State.flare_fallback_wall_num = -1;
	if (!actor || State.summary.elapsed_ticks < State.next_flare_ticks ||
	    !find_route_flare_target(actor, &segnum, &sidenum, &wall_num,
	                             &direction))
		return;
	weapon_objnum = Laser_create_new_easy(
	    &direction, &actor->pos, (int) (actor - Objects), route_door_projectile(wall_num), 1);
	if (weapon_objnum < 0)
		return;
	if (Walls[wall_num].type == WALL_BLASTABLE) {
		object *weapon = &Objects[weapon_objnum];
		/* The route actor stands in for the player, but D2 intentionally rejects
		 * robot-owned damage against blastable walls.  Preserve the real flare
		 * flight and collision while assigning this simulation-only shot to the
		 * stationary player. */
		weapon->ctype.laser_info.parent_type = OBJ_PLAYER;
		weapon->ctype.laser_info.parent_num = Players[Player_num].objnum;
		weapon->ctype.laser_info.parent_signature = ConsoleObject->signature;
		weapon->shields = i2f(1000);
	}
	if (State.flare_fallback_wall_num != wall_num) {
		const fix speed =
		    vm_vec_mag_quick(&Objects[weapon_objnum].mtype.phys_info.velocity);
		compute_center_point_on_side(&target, &Segments[segnum], sidenum);
		State.flare_fallback_wall_num = wall_num;
		State.flare_fallback_ticks =
		    State.summary.elapsed_ticks +
		    (speed > 0 ? fixdiv(vm_vec_dist_quick(&actor->pos, &target), speed)
		               : i2f(2)) +
		    F1_0 / 4;
	}
	State.next_flare_ticks = State.summary.elapsed_ticks + F1_0 / 2;
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	fprintf(stderr,
	        "ROUTE-CONFIRM flare wall=%d seg=%d side=%d actor_seg=%d weapon=%d\n",
	        wall_num, segnum, sidenum, actor->segnum, route_door_projectile(wall_num));
#endif
}

void shoot_frontier_door(object *actor)
{
	int frontier_seg;
	if (!actor || State.target_seg == State.semantic_target_seg ||
	    (State.step.activation_kind ==
	         LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT &&
	     actor->segnum == State.step.seg))
		return;
	frontier_seg = actor_reached_target(actor) ? State.target_seg : actor->segnum;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int wall_num = Segments[frontier_seg].sides[side].wall_num;
		if (wall_num < 0 || wall_num >= Num_walls ||
		    (Walls[wall_num].type != WALL_DOOR &&
		     Walls[wall_num].type != WALL_BLASTABLE))
			continue;
		/* Recover only after a real flare aimed at this door had enough time to
		 * arrive.  wall_hit_process remains authoritative for keys and locks. */
		apply_flare_fallback(actor, frontier_seg, side, wall_num);
	}
}

int frontier_door_is_opening(void)
{
	const wall *wallp;
	if (State.frontier_wall_num < 0 ||
	    State.frontier_wall_num >= Num_walls)
		return 0;
	wallp = &Walls[State.frontier_wall_num];
	return wallp->type == WALL_OPEN ||
	       (wallp->flags & (WALL_BLASTED | WALL_DOOR_OPENED)) ||
	       wallp->state == WALL_DOOR_OPENING ||
	       wallp->state == WALL_DOOR_CLOAKING;
}

void apply_objective_action(object *actor)
{
	int segnum;
	int sidenum;
	if (!actor ||
	    (State.action_applied &&
	     State.step.activation_kind !=
	         LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR &&
	     State.step.activation_kind !=
	         LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER &&
	     State.step.activation_kind !=
	         LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER &&
	     State.step.activation_kind !=
	         LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS &&
	     State.step.activation_kind !=
	         LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER))
		return;
	switch (State.step.activation_kind) {
		case LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY:
			if (valid_object(State.target_objnum) &&
			    actor_swept_contacted_object(
			        actor, &Objects[State.target_objnum])) {
				vms_vector contact = Objects[State.target_objnum].pos;
				collide_player_and_powerup(ConsoleObject,
				                           &Objects[State.target_objnum], &contact);
			}
			/* Native player contact can collect and remove the key before the
			 * verification actor is updated, especially at the authored start */
			if (Players[Player_num].flags &
			    key_player_flag(State.step.key_index))
				record_objective_and_replan();
			break;

		case LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH:
			if (actor_reached_switch_firing_position(actor) &&
			    State.target_seg == State.semantic_target_seg &&
			    objective_source(&segnum, &sidenum)) {
				State.action_applied = 1;
				check_trigger(&Segments[segnum], (short) sidenum,
				              (short) State.player_objnum, 1);
				record_objective_and_replan();
			}
			break;

		case LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR:
			if (objective_source(&segnum, &sidenum)) {
				const int child = Segments[segnum].children[sidenum];
				const int wall_num =
				    Segments[segnum].sides[sidenum].wall_num;
				if (!State.action_applied &&
				    ((wall_num >= 0 && wall_num < Num_walls &&
				      (Walls[wall_num].state == WALL_DOOR_OPENING ||
				       Walls[wall_num].state == WALL_DOOR_WAITING ||
				       Walls[wall_num].state == WALL_DOOR_OPEN)) ||
				     actor_reached_target(actor))) {
					// Firing-position steps open a line of fire without requesting a crossing
					if ((State.step.seg != segnum || State.step.side < 0) && wall_num >= 0 && wall_num < Num_walls &&
					    Walls[wall_num].state != WALL_DOOR_CLOSED) {
						record_objective_and_replan();
						break;
					}
					/* Preserve the approach to this doorway before routing across it
					 * A remote opening must not select an unrelated path to its far side */
					if (actor->segnum != segnum)
						break;
					if (wall_num >= 0 && wall_num < Num_walls &&
					    Walls[wall_num].state == WALL_DOOR_CLOSED &&
					    !apply_flare_fallback(actor, segnum, sidenum,
					                          wall_num))
						break;
					if (child < 0 || child >= Num_segments) {
						fail(ROUTE_CONFIRMATION_FAILED,
						     "hidden door has no traversable child segment");
						break;
					}
					State.action_applied = 1;
					State.target_seg = child;
					compute_segment_center(&State.target_pos,
					                       &Segments[child]);
					State.target_pos_valid = 1;
					create_guidebot_route_path_to_segment(
					    actor, child, Max_escort_length, 1);
					actor->ctype.ai_info.SKIP_AI_COUNT = 0;
					Ai_local_info[State.actor_objnum].mode =
					    AIM_GOTO_OBJECT;
					refine_last_path_point(actor);
					State.best_distance = vm_vec_dist_quick(
					    &actor->pos, &State.target_pos);
					State.no_progress_frames = 0;
				}
				if (State.action_applied &&
				    ((State.previous_actor_seg == segnum &&
				      actor->segnum == child) ||
				     (State.previous_actor_seg == child &&
				      actor->segnum == segnum)))
					record_objective_and_replan();
			}
			break;

		case LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL:
			if (actor_reached_target(actor) &&
			    State.target_seg == State.semantic_target_seg &&
			    objective_source(&segnum, &sidenum)) {
				const int wall_num =
				    Segments[segnum].sides[sidenum].wall_num;
				if (wall_num >= 0 && wall_num < Num_walls &&
				    !(Walls[wall_num].flags & WALL_BLASTED))
					apply_flare_fallback(actor, segnum, sidenum, wall_num);
				if (wall_num >= 0 && wall_num < Num_walls &&
				    (Walls[wall_num].flags & WALL_BLASTED)) {
					State.action_applied = 1;
					record_objective_and_replan();
				}
			}
			break;

		case LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER:
		case LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER:
			if (objective_source(&segnum, &sidenum)) {
				const int child = Segments[segnum].children[sidenum];
				const int crossed =
				    child >= 0 && child < Num_segments &&
				    ((State.previous_actor_seg == segnum &&
				      actor->segnum == child) ||
				     (State.previous_actor_seg == child &&
				      actor->segnum == segnum));
				if (crossed) {
					// The full-radius proxy proves the player's crossing; D1 triggers reject robots
					check_trigger(&Segments[segnum], (short) sidenum,
					              (short) State.player_objnum, 0);
					record_objective_and_replan();
					break;
				}
				if (!State.action_applied && actor->segnum == segnum &&
				    actor_reached_target(actor)) {
					if (child < 0 || child >= Num_segments) {
						fail(ROUTE_CONFIRMATION_FAILED,
						     "fly-through trigger has no traversable child segment");
						break;
					}
					// A crossing trigger can be mounted on a closed, openable door
					const int source_wall = Segments[segnum].sides[sidenum].wall_num;
					if (source_wall >= 0 && source_wall < Num_walls &&
					    Walls[source_wall].type == WALL_DOOR &&
					    Walls[source_wall].state == WALL_DOOR_CLOSED &&
					    !apply_flare_fallback(actor, segnum, sidenum, source_wall))
						break;
					State.action_applied = 1;
					State.target_seg = child;
					compute_segment_center(&State.target_pos,
					                       &Segments[child]);
					State.target_pos_valid = 1;
					create_path_to_segment(actor, child, 4, 1);
					actor->ctype.ai_info.SKIP_AI_COUNT = 0;
					Ai_local_info[State.actor_objnum].mode =
					    AIM_GOTO_OBJECT;
					refine_last_path_point(actor);
					State.best_distance = vm_vec_dist_quick(
					    &actor->pos, &State.target_pos);
					State.no_progress_frames = 0;
				}
			}
			break;

		case LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR:
			if (valid_object(State.target_objnum) &&
			    target_is_visible(actor, &Objects[State.target_objnum])) {
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
				fprintf(stderr, "ROUTE-CONFIRM verified primary shot actor_seg=%d target_seg=%d object=%d\n",
				        actor->segnum, Objects[State.target_objnum].segnum, State.target_objnum);
#endif
				State.action_applied = 1;
				apply_damage_to_controlcen(&Objects[State.target_objnum],
				                           Objects[State.target_objnum].shields + F1_0,
				                           (short) (ConsoleObject - Objects));
				record_objective_and_replan();
			}
			break;

		case LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS:
			if (!State.action_applied &&
			    valid_object(State.target_objnum) &&
			    target_is_visible(actor, &Objects[State.target_objnum])) {
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
				fprintf(stderr, "ROUTE-CONFIRM verified primary shot actor_seg=%d target_seg=%d object=%d\n",
				        actor->segnum, Objects[State.target_objnum].segnum, State.target_objnum);
#endif
				State.action_applied = 1;
				apply_damage_to_robot(&Objects[State.target_objnum],
				                      Objects[State.target_objnum].shields + F1_0,
				                      ConsoleObject - Objects);
			}
			/* A boss with negative shields remains the live primary objective
			 * throughout its death roll.  Wait for the normal engine transition
			 * that opens the exit before rescanning the route. */
			if (State.action_applied && Control_center_destroyed)
				record_objective_and_replan();
			break;

		case LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER:
			if (!State.action_applied && State.carrier_armed_ticks >= 0 &&
			    State.summary.elapsed_ticks - State.carrier_armed_ticks >=
			        i2f(3) &&
			    valid_object(State.target_objnum)) {
				State.action_applied = 1;
				apply_damage_to_robot(
				    &Objects[State.target_objnum],
				    Objects[State.target_objnum].shields + F1_0,
				    ConsoleObject - Objects);
			}
			if (State.action_applied) {
				const int key_objnum = find_key_object(State.step.key_index);
				if (!valid_object(key_objnum))
					break;
				State.step.activation_kind =
				    LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY;
				State.action_applied = 0;
				set_key_target_position(actor, key_objnum, 1);
				State.semantic_target_seg = State.target_seg;
				{
					const int physical_target_seg =
					    escort_route_physical_target(
					        actor, State.semantic_target_seg,
					        Max_escort_length);
					if (physical_target_seg >= 0 &&
					    physical_target_seg < Num_segments &&
					    physical_target_seg != State.semantic_target_seg) {
						State.target_seg = physical_target_seg;
						compute_segment_center(
						    &State.target_pos, &Segments[physical_target_seg]);
					}
				}
				create_guidebot_route_path_to_segment(
				    actor, State.target_seg, Max_escort_length, 1);
				actor->ctype.ai_info.SKIP_AI_COUNT = 0;
				Ai_local_info[State.actor_objnum].mode = AIM_GOTO_OBJECT;
				refine_last_path_point(actor);
				State.previous_actor_pos = actor->pos;
				State.no_progress_frames = 0;
				State.wait_frames = 0;
				State.best_distance = vm_vec_dist_quick(
				    &actor->pos, &State.target_pos);
				State.carrier_armed_ticks = -1;
			}
			break;

		case LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT:
			if (objective_source(&segnum, &sidenum)) {
				const int child = Segments[segnum].children[sidenum];
				const int crossed = child >= 0 && child < Num_segments &&
				                    ((State.previous_actor_seg == segnum &&
				                      actor->segnum == child) ||
				                     (State.previous_actor_seg == child &&
				                      actor->segnum == segnum));
				const int touched_one_sided =
				    (child < 0 || child >= Num_segments) &&
				    State.target_seg == State.semantic_target_seg &&
				    actor_reached_target(actor);
				if (!crossed && !touched_one_sided)
					break;
				State.action_applied = 1;
				check_trigger(&Segments[segnum], (short) sidenum,
				              (short) State.actor_objnum, 0);
				/* XL player-only exits reject the companion before the normal route
				 * callback. Reaching the side is not proof of accepted activation */
#ifdef DXX_XL_RUNTIME
				if (State.summary.status == ROUTE_CONFIRMATION_RUNNING && xl_level_extensions_active()) {
					fail(ROUTE_CONFIRMATION_UNSUPPORTED, "XL exit reached but companion activation was not accepted");
					break;
				}
#endif
				if (State.summary.status == ROUTE_CONFIRMATION_RUNNING)
					record_objective_and_replan();
			}
			break;

		default:
			if (State.summary.requested_segment >= 0 && State.step.kind == LEVEL_METADATA_ROUTE_UNEXPLORED &&
			    State.target_seg == State.summary.requested_segment && actor->segnum == State.summary.requested_segment &&
			    actor_reached_target(actor))
				record_objective_and_replan();
			else if (actor_reached_target(actor))
				fail(ROUTE_CONFIRMATION_UNSUPPORTED,
				     "route objective activation is not supported");
			break;
	}
}
} // namespace

static int start_confirmation(int from_current_state)
{
	const game_d_tick_state tick_state = { 0, 0, 0 };
	object *actor;
	memset(&State, 0, sizeof(State));
	State.summary.starts_from_current_state = from_current_state;
	State.summary.requested_key = Configured_key_goal;
	State.summary.requested_segment = Configured_segment_goal;
	State.summary.requested_exit_trigger = Configured_exit_goal;
	State.summary.status = ROUTE_CONFIRMATION_RUNNING;
	State.summary.seed = ROUTE_CONFIRMATION_CANONICAL_SEED;
	State.summary.fixed_hz = ROUTE_CONFIRMATION_FIXED_HZ;
	State.summary.current_route_step_index = -1;
	State.time_limit_seconds = Configured_time_limit_seconds;
	State.actor_objnum = -1;
	State.target_objnum = -1;
	State.flare_fallback_wall_num = -1;
	State.best_distance = 0x7fffffff;
	if (route_player_flight::configured()) {
		capture_rng_boundary(&State.summary.rng_start);
		State.summary.rng_end = State.summary.rng_start;
		return route_player_flight::start(State.summary, State.time_limit_seconds);
	}
	d_srand_stream(D_RNG_SIM, ROUTE_CONFIRMATION_CANONICAL_SEED);
	d_srand_stream(D_RNG_FX, ROUTE_CONFIRMATION_CANONICAL_SEED);
	d_rand_reset_stream_call_count(D_RNG_SIM);
	d_rand_reset_stream_call_count(D_RNG_FX);
	capture_rng_boundary(&State.summary.rng_start);
	State.summary.rng_end = State.summary.rng_start;
	game_set_d_tick_state(&tick_state);
	if (!from_current_state)
		Difficulty_level = 2;
	if (Game_mode != GM_NORMAL) {
		fail(ROUTE_CONFIRMATION_UNSUPPORTED,
		     "canonical route confirmation requires a local single-player game");
		return 0;
	}
	if (from_current_state && !ConsoleObject) {
		fail(ROUTE_CONFIRMATION_UNSUPPORTED, "saved-state confirmation requires a restored player");
		return 0;
	}
	escort_spawn_at_player();
	if (!escort_buddy_is_active() || Buddy_objnum < 0) {
		fail(ROUTE_CONFIRMATION_UNSUPPORTED,
		     "level has no active Guide-Bot verification actor");
		return 0;
	}
	State.actor_objnum = Buddy_objnum;
	actor = &Objects[State.actor_objnum];
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_DESKTOP)
	/* Manual headed confirmation watches from the simulated actor so the
	 * visible game follows the route instead of remaining at player start. */
	Viewer = actor;
#endif
	/* Authored-start runs ignore incidental presentation-frame movement.
	 * Explicit saved-state runs begin at the restored player's actual pose. */
	const vms_vector start_pos = from_current_state && ConsoleObject ? ConsoleObject->pos : Player_init[Player_num].pos;
	const vms_matrix start_orient = from_current_state && ConsoleObject ? ConsoleObject->orient : Player_init[Player_num].orient;
	const int start_seg = from_current_state && ConsoleObject ? ConsoleObject->segnum : Player_init[Player_num].segnum;
	State.summary.start_segment = start_seg;
	State.summary.start_key_flags = Players[Player_num].flags & (KEY_BLUE | KEY_RED | KEY_GOLD);
	State.summary.start_position[0] = start_pos.x;
	State.summary.start_position[1] = start_pos.y;
	State.summary.start_position[2] = start_pos.z;
	actor->pos = start_pos;
	actor->last_pos = actor->pos;
	actor->orient = start_orient;
	obj_relink(State.actor_objnum, start_seg);
	if (ConsoleObject) {
		render_reset_gameplay_view_objects();
		ConsoleObject->pos = start_pos;
		ConsoleObject->last_pos = ConsoleObject->pos;
		ConsoleObject->orient = start_orient;
		obj_relink((int) (ConsoleObject - Objects),
		           start_seg);
		sandbox_player(ConsoleObject);
	}
	vm_vec_zero(&actor->mtype.phys_info.velocity);
	vm_vec_zero(&actor->mtype.phys_info.thrust);
	vm_vec_zero(&actor->mtype.phys_info.rotvel);
	vm_vec_zero(&actor->mtype.phys_info.rotthrust);
	State.summary.player_radius = level_metadata_player_radius_current();
	State.summary.guidebot_radius = actor->size;
	if (State.summary.player_radius > actor->size)
		actor->size = State.summary.player_radius;
	State.summary.effective_radius = actor->size;
	/* Level loading already prepares the authored canonical plan. Creating the
	 * verification actor changes snapshot identity, so rescanning here would
	 * repeat the full visibility search before selecting any live objective.
	 * Restored worlds and missing metadata still need canonical preparation. A
	 * partial canonical plan is useful: the live certifier validates each goal */
	route_planner_plan_summary canonical_summary = {};
	const int canonical_available = level_metadata_get_canonical_route_plan_summary(&canonical_summary);
	if (from_current_state || !canonical_available)
		secret_area_rescan_current_level();
	/* Sandbox normalization is deliberately after the authored canonical scan.
	 * The live view below represents the world the actor actually traverses. */
	remove_ordinary_robots();
	memset(&Controls, 0, sizeof(Controls));
	return prepare_next_goal(-1);
}

extern "C" int route_confirmation_start(void)
{
	return start_confirmation(0);
}

extern "C" int route_confirmation_start_from_current_state(void)
{
	return start_confirmation(1);
}

extern "C" int route_confirmation_commit_player_position(void)
{
	if (State.summary.player_flight)
		return State.summary.status == ROUTE_CONFIRMATION_CONFIRMED && route_player_flight::player_matches(ConsoleObject);
	if (State.summary.status != ROUTE_CONFIRMATION_CONFIRMED ||
	    !valid_object(State.actor_objnum) || !ConsoleObject)
		return 0;
	const object *actor = &Objects[State.actor_objnum];
	render_reset_gameplay_view_objects();
	ConsoleObject->pos = actor->pos;
	ConsoleObject->last_pos = actor->pos;
	ConsoleObject->orient = actor->orient;
	obj_relink(static_cast<int>(ConsoleObject - Objects), actor->segnum);
	vm_vec_zero(&ConsoleObject->mtype.phys_info.velocity);
	vm_vec_zero(&ConsoleObject->mtype.phys_info.rotvel);
	return 1;
}

extern "C" int route_confirmation_run_exit_transition(void)
{
	const int wall = requested_exit_wall();
	if (wall < 0 || !route_confirmation_commit_player_position() ||
	    (Current_level_num >= 0 && !(trigger_exit_flags(State.summary.requested_exit_trigger) & TRIGGER_SECRET_EXIT)))
		return 0;
	const int previous_level = Current_level_num;
	check_trigger(&Segments[Walls[wall].segnum], static_cast<short>(Walls[wall].sidenum),
	              static_cast<short>(ConsoleObject - Objects), 0);
	if (Current_level_num == previous_level)
		return 0;
	State.summary.transitioned_level = Current_level_num;
	State.summary.transitioned_key_flags = Players[Player_num].flags & (KEY_BLUE | KEY_RED | KEY_GOLD);
	return 1;
}

extern "C" void route_confirmation_prepare_frame_time(void)
{
	if (State.summary.status != ROUTE_CONFIRMATION_RUNNING)
		return;
	State.frame_time_remainder += F1_0;
	FrameTime =
	    (fix) (State.frame_time_remainder / ROUTE_CONFIRMATION_FIXED_HZ);
	State.frame_time_remainder %= ROUTE_CONFIRMATION_FIXED_HZ;
}

extern "C" void route_confirmation_before_frame(void)
{
	if (State.summary.status != ROUTE_CONFIRMATION_RUNNING)
		return;
	memset(&Controls, 0, sizeof(Controls));
	if (State.summary.player_flight) {
		route_player_flight::before_frame();
		return;
	}
	if (State.player_sandbox_active) {
		Players[Player_num].flags |= PLAYER_FLAGS_INVULNERABLE;
		Players[Player_num].invulnerable_time = GameTime64;
	}
	remove_ordinary_robots();
	/* The route proof must be allowed to finish after demonstrating that the
	 * reactor can be destroyed.  Pause the normal escape countdown through its
	 * engine API so long verification paths do not involuntarily end the level. */
	if (Control_center_destroyed && !Endlevel_sequence && !Reactor_countdown_paused) {
		/* Built-in final levels skip the native countdown in single-player */
		if (!(!is_D2_OEM && !is_MAC_SHARE && !is_SHAREWARE &&
		      PLAYING_BUILTIN_MISSION && Current_level_num == Last_level)) {
			State.summary.reactor_countdown_observed = 1;
			State.summary.reactor_destroyed_ticks = State.summary.elapsed_ticks;
			State.summary.reactor_countdown_ticks = Countdown_timer;
		}
		/* The live pause API deliberately rejects expired countdowns.  Authored
		 * zero/negative timers must still be frozen in this route-only sandbox,
		 * before the native death sequence attempts a modal dialog or level load */
		if (!reactor_countdown_set_paused(1, Countdown_timer)) {
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			fprintf(stderr, "ROUTE-CONFIRM sandbox pause expired reactor countdown ticks=%d base_seconds=%d\n",
			        Countdown_timer, Base_control_center_explosion_time);
#endif
			Reactor_countdown_paused = 1;
		}
	}
	if ((State.phase == PHASE_WAIT_FOR_REPLAN || State.crossed_path_closure) && valid_object(State.actor_objnum)) {
		object *actor = &Objects[State.actor_objnum];
		vm_vec_zero(&actor->mtype.phys_info.velocity);
		vm_vec_zero(&actor->mtype.phys_info.thrust);
		actor->ctype.ai_info.SKIP_AI_COUNT = 2;
		return;
	}
	if (valid_object(State.actor_objnum))
		fire_path_flare(&Objects[State.actor_objnum]);
	if (valid_object(State.actor_objnum))
		recover_path_door(&Objects[State.actor_objnum]);
	if (valid_object(State.actor_objnum) && State.wait_frames == 0)
		shoot_frontier_door(&Objects[State.actor_objnum]);
}

extern "C" void route_confirmation_after_frame(void)
{
	char timeout_problem[128];
	object *actor;
	fix distance;
	if (State.summary.status != ROUTE_CONFIRMATION_RUNNING)
		return;
	State.summary.frame_count++;
	State.summary.elapsed_ticks += FrameTime;
	if (State.summary.player_flight) {
		route_player_flight::after_frame();
		if (State.summary.status != ROUTE_CONFIRMATION_RUNNING)
			capture_rng_boundary(&State.summary.rng_end);
		return;
	}
	if (State.summary.frame_count >
	    ROUTE_CONFIRMATION_FIXED_HZ * State.time_limit_seconds) {
		snprintf(timeout_problem, sizeof(timeout_problem),
		         "route confirmation exceeded %u-second simulation budget",
		         State.time_limit_seconds);
		fail(ROUTE_CONFIRMATION_TIMEOUT, timeout_problem);
		return;
	}
	if (!valid_object(State.actor_objnum)) {
		fail(ROUTE_CONFIRMATION_FAILED, "Guide-Bot verification actor was lost");
		return;
	}
	actor = &Objects[State.actor_objnum];
	if (actor->segnum >= 0 && actor->segnum < Num_segments)
		Automap_visited[actor->segnum] = 1;
	if (State.phase == PHASE_WAIT_FOR_REPLAN) {
		if (++State.replan_wait_frames > 5 * ROUTE_CONFIRMATION_FIXED_HZ)
			fail(ROUTE_CONFIRMATION_TIMEOUT, "pending route transition did not settle within 5 seconds");
		else
			prepare_next_goal(State.pending_restorer_trigger, State.pending_restorer_wall);
		return;
	}
	apply_incidental_crossed_trigger(actor);
	if (State.crossed_path_closure) {
		State.previous_actor_seg = actor->segnum;
		State.previous_actor_pos = actor->pos;
		if (crossed_path_is_closing()) {
			if (++State.replan_wait_frames > 5 * ROUTE_CONFIRMATION_FIXED_HZ)
				fail(ROUTE_CONFIRMATION_TIMEOUT, "crossed path closure did not settle within 5 seconds");
			return;
		}
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		fprintf(stderr, "ROUTE-CONFIRM replan crossed path closure trigger=%d actor_seg=%d\n",
		        State.crossed_path_closure - 1, actor->segnum);
#endif
		State.crossed_path_closure = 0;
		prepare_next_goal(-1);
		return;
	}
	if (State.target_pos_valid) {
		distance = vm_vec_dist_quick(&actor->pos, &State.target_pos);
		if (distance + F1_0 / 4 < State.best_distance) {
			State.best_distance = distance;
			State.no_progress_frames = 0;
		} else if (++State.no_progress_frames > 3600) {
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			for (int path_index = 0;
			     path_index < actor->ctype.ai_info.path_length; ++path_index) {
				const int point_index = actor->ctype.ai_info.hide_index + path_index;
				const int path_seg = Point_segs[point_index].segnum;
				int path_side = -1;
				int path_wall = -1;
				if (path_index + 1 < actor->ctype.ai_info.path_length) {
					const int next_seg = Point_segs[point_index + 1].segnum;
					path_side = find_connect_side(&Segments[next_seg],
					                              &Segments[path_seg]);
					if (path_side >= 0)
						path_wall = Segments[path_seg].sides[path_side].wall_num;
				}
				fprintf(stderr,
				        "ROUTE-CONFIRM path i=%d seg=%d side=%d wall=%d type=%d "
				        "state=%d flags=%d keys=%d point=(%d,%d,%d) "
				        "actor_dist=%d%s\n",
				        path_index, path_seg, path_side, path_wall,
				        path_wall >= 0 ? Walls[path_wall].type : -1,
				        path_wall >= 0 ? Walls[path_wall].state : -1,
				        path_wall >= 0 ? Walls[path_wall].flags : 0,
				        path_wall >= 0 ? Walls[path_wall].keys : 0,
				        Point_segs[point_index].point.x,
				        Point_segs[point_index].point.y,
				        Point_segs[point_index].point.z,
				        vm_vec_dist_quick(&actor->pos,
				                          &Point_segs[point_index].point),
				        path_index == actor->ctype.ai_info.cur_path_index ? " current" : "");
			}
			fprintf(stderr,
			        "ROUTE-CONFIRM stalled actor_seg=%d target_seg=%d dist=%d "
			        "best=%d actor_size=%d target_obj=%d target_size=%d "
			        "path_index=%d path_length=%d hide_index=%d "
			        "pos=(%d,%d,%d) target=(%d,%d,%d)\n",
			        actor->segnum, State.target_seg, distance,
			        State.best_distance, actor->size, State.target_objnum,
			        valid_object(State.target_objnum)
			            ? Objects[State.target_objnum].size
			            : -1,
			        actor->ctype.ai_info.cur_path_index,
			        actor->ctype.ai_info.path_length,
			        actor->ctype.ai_info.hide_index, actor->pos.x, actor->pos.y,
			        actor->pos.z, State.target_pos.x, State.target_pos.y,
			        State.target_pos.z);
#endif
			fail(ROUTE_CONFIRMATION_TIMEOUT,
			     "Guide-Bot made no route progress for 60 simulation seconds");
			return;
		}
	}
	if (State.no_progress_frames == 2 * ROUTE_CONFIRMATION_FIXED_HZ) {
		const ai_static *aip = &actor->ctype.ai_info;
		bool on_path = false;
		for (int index = 0; aip->hide_index >= 0 && index < aip->path_length; ++index)
			if (Point_segs[aip->hide_index + index].segnum == actor->segnum)
				on_path = true;
		if (!on_path && aip->path_length > 0) {
			// Momentum after a trigger crossing can carry the actor off the new path
			// Rebuild from its actual segment without changing the objective or timeout
			if (State.step.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT &&
			    State.target_seg == State.semantic_target_seg)
				create_path_to_segment(actor, State.target_seg, Max_escort_length, 1);
			else
				create_guidebot_route_path_to_segment(actor, State.target_seg, Max_escort_length, 1);
			actor->ctype.ai_info.SKIP_AI_COUNT = 0;
			Ai_local_info[State.actor_objnum].mode = AIM_GOTO_OBJECT;
			refine_last_path_point(actor);
		}
	}

	apply_objective_action(actor);
	/* A path rebuilt after leaving the route can stop before the requested
	 * target if a door closed meanwhile. Its reached endpoint is a frontier,
	 * not a reason to wait forever for the original target */
	const ai_static *path = &actor->ctype.ai_info;
	const point_seg *endpoint = path->hide_index >= 0 && path->path_length > 0
	                                ? &Point_segs[path->hide_index + path->path_length - 1]
	                                : nullptr;
	const bool reached_partial_path = endpoint &&
	                                  endpoint->segnum != State.target_seg && endpoint->segnum == actor->segnum &&
	                                  path->cur_path_index >= path->path_length - 1 &&
	                                  vm_vec_dist_quick(&actor->pos, &endpoint->point) <= actor->size + i2f(4);
	/* A physical frontier is deliberately not an objective completion.  Hold
	 * there briefly so door animations and trigger effects can settle, then ask
	 * the live planner to extend the same semantic objective from the actor's
	 * actual new position. */
	if (State.summary.status == ROUTE_CONFIRMATION_RUNNING &&
	    ((actor_reached_target(actor) && State.target_seg != State.semantic_target_seg) ||
	     reached_partial_path)) {
		const bool opening = frontier_door_is_opening();
		const wall *frontier = opening ? &Walls[State.frontier_wall_num] : nullptr;
		/* A player-assisted door can still reject the companion during its
		 * opening animation. Wait for real passage before choosing a new frontier */
		if (frontier && !level_metadata_guidebot_side_passable_current(frontier->segnum, frontier->sidenum)) {
			vm_vec_zero(&actor->mtype.phys_info.velocity);
			vm_vec_zero(&actor->mtype.phys_info.thrust);
			State.wait_frames = 0;
		} else if ((State.step.activation_kind ==
		                LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT &&
		            actor->segnum == State.step.seg) ||
		           (opening &&
		            State.frontier_extension_count == 0))
			extend_current_goal_from_frontier();
		else {
			vm_vec_zero(&actor->mtype.phys_info.velocity);
			vm_vec_zero(&actor->mtype.phys_info.thrust);
			if (++State.wait_frames >= ROUTE_CONFIRMATION_FIXED_HZ)
				extend_current_goal_from_frontier();
		}
	}
	if (State.summary.status == ROUTE_CONFIRMATION_RUNNING)
		State.previous_actor_seg = actor->segnum;
	if (State.summary.status == ROUTE_CONFIRMATION_RUNNING)
		State.previous_actor_pos = actor->pos;
}

extern "C" int route_confirmation_set_time_limit_seconds(
    unsigned int seconds)
{
	if (!seconds || seconds > 3600)
		return 0;
	Configured_time_limit_seconds = seconds;
	return 1;
}

extern "C" int route_confirmation_configure_key_goal(const char *key)
{
	if (State.summary.status == ROUTE_CONFIRMATION_RUNNING)
		return 0;
	if (!key) Configured_key_goal = -1;
	else if (!strcmp(key, "blue")) Configured_key_goal = 0;
	else if (!strcmp(key, "red")) Configured_key_goal = 1;
	else if (!strcmp(key, "gold")) Configured_key_goal = 2;
	else return 0;
	return 1;
}

extern "C" int route_confirmation_configure_segment_goal(const char *segment)
{
	char *end = NULL;
	const long value = segment ? strtol(segment, &end, 10) : -1;
	if (State.summary.status == ROUTE_CONFIRMATION_RUNNING ||
	    (segment && (!*segment || !end || *end || value < 0 || value >= MAX_SEGMENTS)))
		return 0;
	Configured_segment_goal = static_cast<int>(value);
	return 1;
}

extern "C" int route_confirmation_configure_exit_goal(const char *trigger)
{
	char *end = NULL;
	const long value = trigger ? strtol(trigger, &end, 10) : -1;
	if (State.summary.status == ROUTE_CONFIRMATION_RUNNING ||
	    (trigger && (!*trigger || !end || *end || value < 0 || value >= MAX_TRIGGERS)))
		return 0;
	Configured_exit_goal = static_cast<int>(value);
	return 1;
}

extern "C" int route_confirmation_configure_speed(const char *percent)
{
	char *end = NULL;
	const long value = percent ? strtol(percent, &end, 10) : 160;
	if (value < 100 || value > 200 ||
	    (percent && (!*percent || !end || *end)) ||
	    State.summary.status == ROUTE_CONFIRMATION_RUNNING)
		return 0;
	Configured_speed_percent = (int) value;
	return 1;
}

extern "C" int route_confirmation_speed_percent(void)
{
	return Configured_speed_percent;
}

extern "C" void route_confirmation_scale_path_velocity(const object *objp, vms_vector *velocity)
{
	/* Scale the steering target before velocity smoothing. Scaling the blended
	 * result also scales last frame's velocity again on Android */
	if (State.summary.status == ROUTE_CONFIRMATION_RUNNING &&
	    valid_object(State.actor_objnum) && objp == &Objects[State.actor_objnum])
		vm_vec_scale(velocity, Configured_speed_percent * F1_0 / 100);
}

extern "C" void route_confirmation_stop(void)
{
	if (State.summary.status == ROUTE_CONFIRMATION_RUNNING)
		fail(ROUTE_CONFIRMATION_FAILED, "route confirmation was stopped");
}

extern "C" int route_confirmation_is_terminal(void)
{
	return State.summary.status != ROUTE_CONFIRMATION_IDLE &&
	       State.summary.status != ROUTE_CONFIRMATION_RUNNING;
}

extern "C" int route_confirmation_configure_player_prefix(const char *count)
{
	Configured_prefix_event = player_prefix_event::none;
	if (count && !strcmp(count, "boost-release"))
		Configured_prefix_event = player_prefix_event::boost_release;
	else if (count && !strcmp(count, "reactor-first-hit")) {
		Configured_prefix_projectile_hits = 1;
		Configured_prefix_event = player_prefix_event::reactor_hits;
	} else if (count && !strncmp(count, "reactor-hit-count:", sizeof("reactor-hit-count:") - 1)) {
		const char *hits = count + sizeof("reactor-hit-count:") - 1;
		char *end = nullptr;
		const unsigned long value = strtoul(hits, &end, 10);
		if (*hits < '0' || *hits > '9' || *end || !value || value > 65535)
			return 0;
		Configured_prefix_projectile_hits = static_cast<unsigned int>(value);
		Configured_prefix_event = player_prefix_event::reactor_hits;
	} else if (count && !strcmp(count, "timed-door-crossing"))
		Configured_prefix_event = player_prefix_event::timed_door_crossing;
	else if (count && !strncmp(count, "portal-crossing:", sizeof("portal-crossing:") - 1)) {
		const char *room = count + sizeof("portal-crossing:") - 1;
		char *separator = nullptr;
		const long from = strtol(room, &separator, 10);
		if (*room < '0' || *room > '9' || from < 0 || from > 32767 || *separator != ':' ||
		    separator[1] < '0' || separator[1] > '5' || separator[2])
			return 0;
		Configured_prefix_portal_from = static_cast<int>(from);
		Configured_prefix_portal_side = separator[1] - '0';
		Configured_prefix_event = player_prefix_event::portal_crossing;
	}
	if (Configured_prefix_event != player_prefix_event::none) {
		Configured_prefix_actions = 0;
		return 1;
	}
	char *end = nullptr;
	const long value = count ? strtol(count, &end, 10) : 0;
	if (count && (!*count || *end || value < 1 || value > ROUTE_CONFIRMATION_MAX_FLIGHT_PREREQUISITES))
		return 0;
	Configured_prefix_actions = static_cast<int>(value);
	return 1;
}

extern "C" int route_confirmation_finish_player_prefix(void)
{
	const auto &summary = State.summary;
	if ((!Configured_prefix_actions && Configured_prefix_event == player_prefix_event::none) ||
	    !summary.player_flight || summary.flight_zero_thrust ||
	    (summary.status != ROUTE_CONFIRMATION_RUNNING && summary.status != ROUTE_CONFIRMATION_UNSUPPORTED) ||
	    !summary.flight_actor_controllable || !route_player_flight::player_matches(ConsoleObject))
		return 0;
	const bool prerequisite_earned = summary.flight_prerequisite_count > 0 &&
	                                 summary.flight_prerequisites[summary.flight_prerequisite_count - 1].effect_frame == summary.frame_count;
	const bool reactor_destroyed = summary.flight_reactor_destroyed_frame > 0 &&
	                               summary.flight_reactor_destroyed_frame == summary.frame_count;
	const bool teleported = summary.flight_teleport_count > 0 && summary.flight_teleport_frame == summary.frame_count;
	const int actions = summary.flight_prerequisite_count + (summary.flight_reactor_destroyed_frame > 0) + summary.flight_teleport_count;
	const bool boost_released = summary.flight_activation.frame > 0 &&
	                            summary.flight_activation.frame < summary.flight_release.frame && summary.flight_release.frame == summary.frame_count &&
	                            summary.flight_release.trigger >= 0 && summary.flight_release.boost_before && !summary.flight_release.boost_after;
	const char *reason = "stopped after an earned flight prerequisite for checkpointing";
	switch (Configured_prefix_event) {
		case player_prefix_event::boost_release:
			if (!boost_released)
				return 0;
			reason = "stopped after native boost release for checkpointing";
			break;
		case player_prefix_event::reactor_hits:
			if (summary.flight_reactor_projectile_damage.damage_hits < Configured_prefix_projectile_hits ||
			    summary.flight_reactor_projectile_damage.last_damage_frame != summary.frame_count ||
			    summary.flight_reactor_final_shields >= summary.flight_reactor_shields)
				return 0;
			reason = Configured_prefix_projectile_hits == 1 ? "stopped after the first reactor hit from a projectile launched in this flight"
			                                                : "stopped after the requested number of current-flight reactor damage events";
			break;
		case player_prefix_event::timed_door_crossing: {
			const auto *end = summary.flight_prerequisites + summary.flight_prerequisite_count;
			if (!summary.flight_timed_door_crossing_frame || summary.flight_timed_door_crossing_frame != summary.frame_count ||
			    !std::any_of(summary.flight_prerequisites, end, [&](const auto &door) {
				    return door.shot_frame > 0 && door.shot_frame <= door.effect_frame &&
				           door.effect_frame <= door.crossing_frame && door.crossing_frame == summary.frame_count;
			    }))
				return 0;
			reason = "stopped after the native timed door crossing for checkpointing";
			break;
		}
		case player_prefix_event::portal_crossing: {
			const auto &crossing = summary.flight_last_crossing;
			if (!crossing.frame || crossing.frame != summary.frame_count || crossing.from != Configured_prefix_portal_from ||
			    crossing.side != Configured_prefix_portal_side || crossing.to < 0 || crossing.to != summary.actor_segment)
				return 0;
			reason = "stopped after the requested native portal crossing for checkpointing";
			break;
		}
		case player_prefix_event::none:
			if (actions < Configured_prefix_actions || (!prerequisite_earned && !reactor_destroyed && !teleported))
				return 0;
			break;
	}
	if (summary.status == ROUTE_CONFIRMATION_UNSUPPORTED)
		State.summary.status = ROUTE_CONFIRMATION_PARTIAL;
	else
		fail(ROUTE_CONFIRMATION_PARTIAL, reason);
	return 1;
}

extern "C" int route_confirmation_controls_companion(const object *objp)
{
	return State.summary.status == ROUTE_CONFIRMATION_RUNNING &&
	       valid_object(State.actor_objnum) && objp == &Objects[State.actor_objnum];
}

extern "C" int route_confirmation_drive_companion(object *objp)
{
	if (State.summary.status != ROUTE_CONFIRMATION_RUNNING || !objp ||
	    objp - Objects != State.actor_objnum)
		return 0;
	/* Dropped keys retain normal physics. Follow their live position rather
	 * than the one captured when the carrier first released them. Leave door
	 * frontiers alone until the semantic pickup segment is reachable */
	if (State.step.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY &&
	    State.target_seg == State.semantic_target_seg &&
	    valid_object(State.target_objnum) &&
	    Objects[State.target_objnum].type == OBJ_POWERUP &&
	    Objects[State.target_objnum].id == key_powerup_id(State.step.key_index) &&
	    (Objects[State.target_objnum].segnum != State.target_seg ||
	     vm_vec_dist_quick(&State.pickup_source_pos,
	                       &Objects[State.target_objnum].pos) > F1_0 / 16)) {
		const int previous_segment = State.target_seg;
		set_key_target_position(objp, State.target_objnum, State.pickup_carrier_drop);
		State.semantic_target_seg = State.target_seg;
		if (previous_segment != State.target_seg)
			create_guidebot_route_path_to_segment(objp, State.target_seg, Max_escort_length, 1);
		refine_last_path_point(objp);
	}
	// Being near a firing waypoint is not enough if geometry still blocks the shot
	const bool needs_primary_shot = !State.action_applied && valid_object(State.target_objnum) &&
	                                (State.step.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR ||
	                                 State.step.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS);
	int door_segment = -1, door_side = -1;
	vms_vector flare_direction;
	const bool needs_door_shot = !State.action_applied &&
	                             State.step.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR &&
	                             State.step.wall_num >= 0 && State.step.wall_num < Num_walls &&
	                             objective_source(&door_segment, &door_side) &&
	                             Walls[State.step.wall_num].state == WALL_DOOR_CLOSED;
	if (actor_reached_target(objp) &&
	    (!needs_primary_shot || target_is_visible(objp, &Objects[State.target_objnum])) &&
	    (!needs_door_shot || set_visible_flare_target(objp, door_segment, door_side, &flare_direction))) {
		vm_vec_zero(&objp->mtype.phys_info.velocity);
		vm_vec_zero(&objp->mtype.phys_info.thrust);
		return 1;
	}
	if (State.target_pos_valid && objp->ctype.ai_info.PATH_DIR > 0 &&
	    State.step.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY &&
	    State.target_seg == State.semantic_target_seg && valid_object(State.target_objnum) &&
	    Objects[State.target_objnum].type == OBJ_POWERUP &&
	    vm_vec_dist_quick(&State.target_pos, &Objects[State.target_objnum].pos) >
	        objp->size + Objects[State.target_objnum].size &&
	    objp->segnum == Objects[State.target_objnum].segnum &&
	    objp->ctype.ai_info.path_length > 0 &&
	    objp->ctype.ai_info.cur_path_index >= objp->ctype.ai_info.path_length - 1) {
		/* A clearance-adjusted waypoint can lie outside pickup range.  Finish
		 * the interaction by steering toward the actual key; native full-radius
		 * physics still decides how far the actor can move */
		ai_path_set_orient_and_vel(objp, &Objects[State.target_objnum].pos, 2, NULL);
		return 1;
	}
	if (State.target_pos_valid && objp->ctype.ai_info.PATH_DIR > 0 &&
	    objp->ctype.ai_info.path_length > 0 &&
	    objp->ctype.ai_info.cur_path_index >=
	        objp->ctype.ai_info.path_length - 1 &&
	    target_leg_clear(objp, &objp->pos, objp->segnum)) {
		ai_path_set_orient_and_vel(objp, &State.target_pos, 2, NULL);
		return 1;
	}
	objp->ctype.ai_info.SKIP_AI_COUNT = 0;
	Ai_local_info[State.actor_objnum].mode = AIM_GOTO_OBJECT;
	ai_follow_path(objp, 2, 2, NULL);
	return 1;
}

extern "C" int route_confirmation_handle_exit_trigger(int objnum)
{
	if (State.summary.status != ROUTE_CONFIRMATION_RUNNING ||
	    objnum != State.actor_objnum ||
	    State.step.activation_kind !=
	        LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT)
		return 0;
	/* The exact authored side was physically crossed and dispatch reached the
	 * normal exit-trigger handler.  Record the proof, but suppress loading the
	 * next level so the harness can serialize this level's result. */
	record_objective_and_replan();
	return 1;
}

extern "C" int route_confirmation_handle_requested_exit_trigger(int objnum, int trigger)
{
	if (State.summary.requested_exit_trigger < 0 || objnum != State.actor_objnum ||
	    (State.summary.status != ROUTE_CONFIRMATION_RUNNING && State.summary.status != ROUTE_CONFIRMATION_CONFIRMED))
		return 0;
	if (State.summary.status == ROUTE_CONFIRMATION_RUNNING) {
		if (trigger != State.summary.requested_exit_trigger) {
			fail(ROUTE_CONFIRMATION_FAILED, "encountered a different exit during requested scenario");
			return 1;
		}
		State.step.kind = LEVEL_METADATA_ROUTE_EXIT;
		State.step.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT;
		State.step.trigger_num = trigger;
		snprintf(State.step.label, sizeof(State.step.label), "%s", "Exit trigger");
		State.summary.current_kind = State.step.kind;
		State.summary.current_activation_kind = State.step.activation_kind;
		record_objective_and_replan();
	}
	return 1;
}

extern "C" int route_confirmation_handle_final_boss_endlevel(void)
{
	if (State.summary.status != ROUTE_CONFIRMATION_RUNNING ||
	    State.step.kind != LEVEL_METADATA_ROUTE_EXIT ||
	    State.step.activation_kind !=
	        LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT)
		return 0;
	record_objective_and_replan();
	return 1;
}

extern "C" const route_confirmation_summary *route_confirmation_get_summary(void)
{
	if (State.summary.player_flight)
		return &State.summary;
	State.summary.actor_segment = -1;
	if (valid_object(State.actor_objnum)) {
		const object *actor = &Objects[State.actor_objnum];
		State.summary.actor_segment = actor->segnum;
		State.summary.actor_position[0] = actor->pos.x;
		State.summary.actor_position[1] = actor->pos.y;
		State.summary.actor_position[2] = actor->pos.z;
	}
	return &State.summary;
}

#else

extern "C" int route_confirmation_configure_exit_goal(const char *)
{
	return 0;
}
extern "C" int route_confirmation_handle_requested_exit_trigger(int, int)
{
	return 0;
}
extern "C" int route_confirmation_run_exit_transition(void)
{
	return 0;
}

extern "C" int route_confirmation_start(void)
{
	return 0;
}
extern "C" int route_confirmation_finish_player_prefix(void)
{
	return 0;
}
extern "C" int route_confirmation_start_from_current_state(void)
{
	return 0;
}
extern "C" int route_confirmation_configure_segment_goal(const char *)
{
	return 0;
}
extern "C" int route_confirmation_configure_key_goal(const char *)
{
	return 0;
}
extern "C" int route_confirmation_commit_player_position(void)
{
	return 0;
}
extern "C" int route_confirmation_set_time_limit_seconds(unsigned int)
{
	return 0;
}
extern "C" int route_confirmation_configure_speed(const char *)
{
	return 0;
}
extern "C" int route_confirmation_speed_percent(void)
{
	return 160;
}
extern "C" void route_confirmation_scale_path_velocity(const object *, vms_vector *) {}
extern "C" void route_confirmation_prepare_frame_time(void) {}
extern "C" void route_confirmation_before_frame(void) {}
extern "C" void route_confirmation_after_frame(void) {}
extern "C" void route_confirmation_stop(void) {}
extern "C" int route_confirmation_is_terminal(void)
{
	return 1;
}
extern "C" int route_confirmation_controls_companion(const object *)
{
	return 0;
}
extern "C" int route_confirmation_drive_companion(object *)
{
	return 0;
}
extern "C" int route_confirmation_handle_exit_trigger(int)
{
	return 0;
}
extern "C" int route_confirmation_handle_final_boss_endlevel(void)
{
	return 0;
}
extern "C" const route_confirmation_summary *route_confirmation_get_summary(void)
{
	static route_confirmation_summary summary = {};
	summary.status = ROUTE_CONFIRMATION_UNSUPPORTED;
	return &summary;
}

#endif

extern "C" const char *route_confirmation_status_name(int status)
{
	switch (status) {
		case ROUTE_CONFIRMATION_IDLE: return "idle";
		case ROUTE_CONFIRMATION_RUNNING: return "running";
		case ROUTE_CONFIRMATION_CONFIRMED: return "confirmed";
		case ROUTE_CONFIRMATION_PARTIAL: return "partial";
		case ROUTE_CONFIRMATION_FAILED: return "failed";
		case ROUTE_CONFIRMATION_TIMEOUT: return "timeout";
		case ROUTE_CONFIRMATION_UNSUPPORTED: return "unsupported";
		default: return "unknown";
	}
}
