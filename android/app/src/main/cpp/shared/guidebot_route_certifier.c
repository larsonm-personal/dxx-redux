#include "guidebot_route_certifier.h"

#include <stdio.h>
#include <string.h>

static long double guidebot_position_distance_squared(
    const int left[3],
    const int right[3]);

static int guidebot_certifier_budget_exhausted(
    const guidebot_route_certifier_budget *budget,
    unsigned int work)
{
	return budget &&
	       ((budget->work_limit && work >= budget->work_limit) ||
	        (budget->clock_us &&
	         budget->clock_us(budget->clock_user) >= budget->deadline_us));
}

void guidebot_route_certifier_reset_job(
    guidebot_route_certifier_workspace *workspace)
{
	if (!workspace)
		return;
	workspace->job_active = 0;
	workspace->reach_complete = 0;
	workspace->firing_search_active = 0;
	workspace->unexplored_active = 0;
}

static int guidebot_valid_segment(
    const level_metadata_scan_view *view,
    int segment)
{
	return view && segment >= 0 && segment < view->num_segments &&
	       segment < LEVEL_METADATA_MAX_SEGMENTS;
}

static int guidebot_key_allowed(
    const level_metadata_scan_view *view,
    int key)
{
	if (key == view->wall_key_none)
		return 1;
	if (key == view->wall_key_blue)
		return (view->initial_key_mask & LEVEL_METADATA_KEY_MASK_BLUE) != 0;
	if (key == view->wall_key_red)
		return (view->initial_key_mask & LEVEL_METADATA_KEY_MASK_RED) != 0;
	if (key == view->wall_key_gold)
		return (view->initial_key_mask & LEVEL_METADATA_KEY_MASK_GOLD) != 0;
	return 0;
}

/* Door collisions use the face being approached. A keyless door may
 * allow both actors through one side and bar Buddy from the other.
 * Require two ordinary, visible door faces. A missing or keyed face
 * must still honor the reverse side's access requirements. */
static int guidebot_plain_door_face(
    const level_metadata_scan_view *view, int segment, int side, int reverse)
{
	const int wall = view->wall_num ? view->wall_num(view->user, segment, side) : -1;
	const int mask = view->wall_flag_buddy_proof | (reverse ? 0 : view->wall_flag_door_locked);
	return wall >= 0 && wall < view->num_walls && view->wall_type && view->wall_flags &&
	       view->wall_segment && view->wall_segment(view->user, wall) == segment &&
	       view->wall_side && view->wall_side(view->user, wall) == side &&
	       view->wall_type(view->user, wall) == view->wall_type_door &&
	       (view->wall_flags(view->user, wall) & mask) == (reverse ? view->wall_flag_buddy_proof : 0) &&
	       view->wall_keys && view->wall_keys(view->user, wall) == view->wall_key_none &&
	       view->wall_trigger && view->wall_trigger(view->user, wall) < 0 &&
	       view->wall_clip_flags && !(view->wall_clip_flags(view->user, wall) & view->wall_clip_hidden);
}

/* A reactor operates a linked door once. A timer or switch can close
 * it again. Keep the authored link for planning and use ordinary door
 * access after the live opening ends and the passage becomes solid. */
static int guidebot_countdown_passage(const level_metadata_scan_view *view, int room, int side)
{
	if (!view->side_is_control_center_link(view->user, room, side))
		return 0;
	if (!view->initial_control_center_destroyed || !view->wall_num || !view->wall_type || !view->wall_is_opening)
		return 1;
	const int wall = view->wall_num(view->user, room, side);
	return wall < 0 || wall >= view->num_walls || view->wall_type(view->user, wall) != view->wall_type_door ||
	       view->wall_is_opening(view->user, wall) ||
	       (view->wall_flags && (view->wall_flags(view->user, wall) & view->wall_flag_door_opened));
}

static int guidebot_route_side_passable(
    const level_metadata_scan_view *view,
    int segment,
    int side,
    int allow_player_assisted_door,
    int allow_control_center_link,
    int allow_triggered_link,
    int check_clearance)
{
	int child;
	int clearance;
	int hard_blocked;
	int local_hard_blocked;
	int key;
	int wall;
	int reverse_hard_blocked;
	int reverse_wall;
	int type;
	int flags;
	int reverse;

	child = view->segment_child(view->user, segment, side);
	if (!guidebot_valid_segment(view, child))
		return 0;
	if (view->side_is_narrow_portal &&
	    view->side_is_narrow_portal(view->user, segment, side))
		return 0;
	if (view->reverse_side) {
		reverse = view->reverse_side(view->user, segment, child);
		if (reverse < 0 || reverse >= LEVEL_METADATA_MAX_SIDES ||
		    view->segment_child(view->user, child, reverse) != segment)
			return 0;
	} else
		reverse = -1;
	if (check_clearance && view->side_clearance_radius) {
		clearance = view->side_clearance_radius(view->user, segment, side);
		if (view->navigator_radius > 0 && clearance > 0 &&
		    clearance < view->navigator_radius)
			return 0;
	}
	if (view->side_has_exit_trigger &&
	    view->side_has_exit_trigger(view->user, segment, side))
		return 0;
	/* A restoring wall can still be flyable during its closing animation
	 * Do not build a new route through a passage that is disappearing */
	if (view->wall_is_restoring && view->wall_num) {
		wall = view->wall_num(view->user, segment, side);
		reverse_wall = reverse >= 0 ? view->wall_num(view->user, child, reverse) : -1;
		if ((wall >= 0 && wall < view->num_walls &&
		     view->wall_is_restoring(view->user, wall)) ||
		    (reverse_wall >= 0 && reverse_wall < view->num_walls &&
		     view->wall_is_restoring(view->user, reverse_wall)))
			return 0;
	}
	const int rule = guidebot_route_entry_rule(view, segment, side, allow_player_assisted_door);
	if (rule == LEVEL_METADATA_ENTRY_BLOCKED || rule == LEVEL_METADATA_ENTRY_CLOSED)
		return 0;
	if (rule == LEVEL_METADATA_ENTRY_KEYED) {
		wall = view->wall_num ? view->wall_num(view->user, segment, side) : -1;
		return allow_player_assisted_door && wall >= 0 && wall < view->num_walls &&
		       view->wall_keys && guidebot_key_allowed(view, view->wall_keys(view->user, wall));
	}
	if (view->side_is_flyable &&
	    view->side_is_flyable(view->user, segment, side))
		return 1;
	if ((view->initial_control_center_destroyed || allow_control_center_link) && view->side_is_control_center_link &&
	    (guidebot_countdown_passage(view, segment, side) ||
	     (reverse >= 0 && guidebot_countdown_passage(view, child, reverse))))
		return 1;
	/* A countdown link is an additional way to open a portal. Before the
	 * countdown, still honor ordinary door access from the approached face */
	local_hard_blocked =
	    view->side_is_hard_blocked &&
	    view->side_is_hard_blocked(view->user, segment, side);
	reverse_hard_blocked =
	    view->side_is_hard_blocked && reverse >= 0 &&
	    view->side_is_hard_blocked(view->user, child, reverse);
	if (reverse_hard_blocked && !local_hard_blocked && view->wall_flag_buddy_proof && view->wall_flag_door_locked &&
	    guidebot_plain_door_face(view, segment, side, 0) &&
	    guidebot_plain_door_face(view, child, reverse, 1))
		reverse_hard_blocked = 0;
	hard_blocked = local_hard_blocked || reverse_hard_blocked;
	if (hard_blocked && !allow_player_assisted_door)
		return 0;
	wall = view->wall_num ? view->wall_num(view->user, segment, side) : -1;
	reverse_wall = view->wall_num && reverse >= 0 ? view->wall_num(view->user, child, reverse) : -1;
	/* Reverse-face Buddy-proof properties cannot unlock a closed approached
	 * face; an opening animation already initiated from either face may finish */
	if (wall >= 0 && wall < view->num_walls && view->wall_type && view->wall_flags &&
	    view->wall_type(view->user, wall) == view->wall_type_door &&
	    (view->wall_flags(view->user, wall) & view->wall_flag_door_locked) &&
	    !(view->wall_flags(view->user, wall) & view->wall_flag_door_opened) &&
	    (!view->wall_is_opening || !view->wall_is_opening(view->user, wall)))
		return 0;
	/* A portal may carry the Buddy-proof keyed door only on its reverse side.
	 * Once that side supplied the hard block, use the same side for the key and
	 * door properties instead of incorrectly inspecting an unrelated forward
	 * wall. */
	if (reverse_hard_blocked && !local_hard_blocked)
		wall = reverse_wall;
	else if ((wall < 0 || wall >= view->num_walls) &&
	         reverse_wall >= 0 && reverse_wall < view->num_walls)
		wall = reverse_wall;
	if (wall < 0 || wall >= view->num_walls)
		return !hard_blocked;
	type = view->wall_type ? view->wall_type(view->user, wall) : -1;
	flags = view->wall_flags ? view->wall_flags(view->user, wall) : 0;
	/* A trigger can open a locked Buddy-proof door. Its old access flags
	 * must not hide that pending passage from the strategic search */
	if (type == view->wall_type_door &&
	    ((flags & view->wall_flag_door_opened) ||
	     (view->wall_is_opening && view->wall_is_opening(view->user, wall))))
		return 1;
	if (hard_blocked && !view->wall_keys)
		return 0;
	key = view->wall_keys ? view->wall_keys(view->user, wall)
	                      : view->wall_key_none;
	/* wall_hit_process checks only explicit colors. Some levels encode no
	 * key as zero, but companion collisions still require the KEY_NONE bit
	 * to open a door. Keep this passage on the player side of the frontier. */
	if (type == view->wall_type_door && key == 0 && key != view->wall_key_none) {
		if (!allow_player_assisted_door)
			return 0;
		key = view->wall_key_none;
	}
	if (hard_blocked && !guidebot_key_allowed(view, key))
		return 0;
	/* Buddy-proof blocks companion access, but an unlocked door can still
	 * supply a player-assisted frontier even when it needs no key */
	if (hard_blocked && key == view->wall_key_none &&
	    (type != view->wall_type_door ||
	     !(flags & view->wall_flag_buddy_proof) ||
	     (flags & view->wall_flag_door_locked)))
		return 0;
	if (type == view->wall_type_open ||
	    (flags & view->wall_flag_door_opened) != 0 ||
	    (view->wall_is_opening && view->wall_is_opening(view->user, wall)))
		return 1;
	if (type != view->wall_type_door)
		return 0;
	if ((flags & view->wall_flag_door_locked) != 0)
		return 0;
	/* Keyed doors require player assistance even when their animation uses
	 * the primary texture (the hidden flag) */
	if (key == view->wall_key_none && view->wall_clip_flags &&
	    (view->wall_clip_flags(view->user, wall) & view->wall_clip_hidden) != 0 &&
	    (!view->segment_is_explored ||
	     !view->segment_is_explored(view->user, segment) ||
	     !view->segment_is_explored(view->user, child)))
		return 0;
	/* While pursuing an objective, classic Guide-Bot can plan through keyed
	 * doors but does not open them on collision.  Keep those doors out of the
	 * physical route; the strategic route may still cross them when the player
	 * owns the key. */
	if (key != view->wall_key_none && !allow_player_assisted_door)
		return 0;
	if (!allow_triggered_link && key == view->wall_key_none && view->triggered_side_opener_count &&
	    (view->triggered_side_opener_count(view->user, segment, side) > 0 ||
	     (reverse >= 0 && view->triggered_side_opener_count(view->user, child, reverse) > 0)))
		return 0;
	return guidebot_key_allowed(view, key);
}

int guidebot_route_side_passable_current(
    const level_metadata_scan_view *view,
    int segment,
    int side)
{
	/* Match the classic companion's physical door handling: a visible,
	 * unlocked door remains usable even when a trigger also controls it.
	 * Hidden and locked trigger doors are still rejected below.  The engine
	 * pathfinder does not apply the metadata clearance estimate, so the live
	 * physical frontier must not split an otherwise pathable component on it */
	return guidebot_route_side_passable(view, segment, side, 0, 0, 1, 0);
}

int guidebot_route_side_progress_reachable_current(
    const level_metadata_scan_view *view,
    int segment,
    int side)
{
	return guidebot_route_side_passable(view, segment, side, 1, 0, 0, 1);
}

int guidebot_route_gate_player_accessible(
    const level_metadata_scan_view *view, int segment, int side)
{
	/* The goal search checks clearance using the permitted entry/exit pairs */
	return guidebot_route_side_passable(view, segment, side, 1, 0, 1, 0);
}

static int guidebot_wall_is_player_openable_door(
    const level_metadata_scan_view *view,
    int wall)
{
	int flags;
	int key;

	if (!view || wall < 0 || wall >= view->num_walls || !view->wall_keys ||
	    !view->wall_type)
		return 0;
	key = view->wall_keys(view->user, wall);
	if ((key != 0 && !guidebot_key_allowed(view, key)) ||
	    view->wall_type(view->user, wall) != view->wall_type_door)
		return 0;
	flags = view->wall_flags ? view->wall_flags(view->user, wall) : 0;
	if (key == view->wall_key_none && !(flags & view->wall_flag_buddy_proof))
		return 0;
	if ((flags & (view->wall_flag_door_opened |
	              view->wall_flag_door_locked)) != 0 ||
	    (view->wall_is_opening && view->wall_is_opening(view->user, wall)))
		return 0;
	return 1;
}

int guidebot_route_segment_has_player_openable_door(
    const level_metadata_scan_view *view,
    int segment)
{
	int side;

	if (!guidebot_valid_segment(view, segment) || !view->segment_child ||
	    !view->wall_num)
		return 0;
	for (side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
		const int child = view->segment_child(view->user, segment, side);
		const int wall = view->wall_num(view->user, segment, side);

		if (wall >= 0 && wall < view->num_walls && view->wall_type && view->wall_flags &&
		    view->wall_type(view->user, wall) == view->wall_type_door &&
		    (view->wall_flags(view->user, wall) & view->wall_flag_door_locked))
			continue;
		if (guidebot_wall_is_player_openable_door(view, wall))
			return 1;
		if (guidebot_valid_segment(view, child) && view->reverse_side) {
			const int reverse =
			    view->reverse_side(view->user, segment, child);
			const int reverse_wall =
			    reverse >= 0 && reverse < LEVEL_METADATA_MAX_SIDES ? view->wall_num(view->user, child, reverse) : -1;

			if (guidebot_wall_is_player_openable_door(
			        view, reverse_wall))
				return 1;
		}
	}
	return 0;
}

int guidebot_route_frontier_has_player_openable_door(
    const level_metadata_scan_view *view,
    int frontier,
    int destination,
    const guidebot_route_certifier_workspace *workspace)
{
	if (!workspace || !guidebot_valid_segment(view, frontier) ||
	    !guidebot_valid_segment(view, destination) || !view->segment_child ||
	    !view->wall_num || view->num_segments > LEVEL_METADATA_MAX_SEGMENTS ||
	    workspace->strategic_distance[destination] != 0 ||
	    workspace->strategic_distance[frontier] <= 0)
		return 0;

	const int remaining = workspace->strategic_distance[frontier];
	for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
		const int child = view->segment_child(view->user, frontier, side);
		if (guidebot_valid_segment(view, child) && workspace->strategic_distance[child] == remaining - 1 &&
		    !guidebot_route_side_passable_current(view, frontier, side) &&
		    guidebot_wall_is_player_openable_door(view, view->wall_num(view->user, frontier, side)))
			return 1;
	}
	return 0;
}

static int guidebot_route_best_physical_frontier_internal(
    const level_metadata_scan_view *view,
    int start_segment,
    int goal_segment,
    int max_depth,
    int avoid_from,
    int avoid_to,
    int avoid_from2,
    int avoid_to2,
    int allow_control_center_link,
    guidebot_route_certifier_workspace *workspace)
{
	int best_remaining;
	int best_segment;
	long double best_distance_squared = 0.0;
	int goal_center[3];
	int goal_center_valid;
	int head;
	int has_strategic_route;
	int segment;
	int side;
	int tail;

	if (!workspace || !view || view->num_segments > LEVEL_METADATA_MAX_SEGMENTS ||
	    !view->segment_child || !view->reverse_side ||
	    !guidebot_valid_segment(view, start_segment) ||
	    !guidebot_valid_segment(view, goal_segment))
		return -1;
	for (segment = 0; segment < view->num_segments; ++segment) {
		workspace->strategic_distance[segment] = -1;
		workspace->physical_distance[segment] = -1;
	}
	head = 0;
	tail = 0;
	workspace->strategic_distance[goal_segment] = 0;
	workspace->queue[tail++] = goal_segment;
	/* Once the reverse search reaches the start, every strictly
	 * closer room already has a distance. Ties cannot improve the
	 * start or supply a downhill edge at the chosen frontier. */
	while (head < tail && workspace->strategic_distance[start_segment] < 0) {
		int child;
		int reverse;

		segment = workspace->queue[head++];
		for (side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			child = view->segment_child(view->user, segment, side);
			if (!guidebot_valid_segment(view, child) ||
			    workspace->strategic_distance[child] >= 0)
				continue;
			reverse = view->reverse_side(view->user, segment, child);
			/* Rank frontiers on the same geometry as the physical search.
			 * A poor segment-center clearance estimate must not disconnect a
			 * usable approach to a player-openable door; explicit narrow-portal
			 * constraints still apply in both searches */
			if (reverse < 0 || reverse >= LEVEL_METADATA_MAX_SIDES ||
			    !guidebot_route_side_passable(
			        view, child, reverse, 1,
			        allow_control_center_link, 1, 0))
				continue;
			workspace->strategic_distance[child] =
			    workspace->strategic_distance[segment] + 1;
			workspace->queue[tail++] = child;
		}
	}
	has_strategic_route =
	    workspace->strategic_distance[start_segment] >= 0;
	/* A missing strategic chain can be temporary while the player works a
	 * switch or door.  Still use the physical component to approach the goal */
	goal_center_valid =
	    view->segment_center &&
	    view->segment_center(view->user, goal_segment, goal_center);
	head = 0;
	tail = 0;
	best_segment = start_segment;
	best_remaining = has_strategic_route
	                     ? workspace->strategic_distance[start_segment]
	                     : -1;
	if (!has_strategic_route && goal_center_valid) {
		int start_center[3];

		if (view->segment_center(
		        view->user, start_segment, start_center))
			best_distance_squared = guidebot_position_distance_squared(
			    start_center, goal_center);
		else
			goal_center_valid = 0;
	}
	workspace->physical_distance[start_segment] = 0;
	workspace->queue[tail++] = start_segment;
	while (head < tail) {
		int child;

		segment = workspace->queue[head++];
		if (has_strategic_route &&
		    workspace->strategic_distance[segment] >= 0 &&
		    workspace->strategic_distance[segment] < best_remaining) {
			best_segment = segment;
			best_remaining = workspace->strategic_distance[segment];
		} else if (!has_strategic_route && goal_center_valid) {
			int center[3];
			long double distance_squared;

			if (view->segment_center(view->user, segment, center)) {
				distance_squared = guidebot_position_distance_squared(
				    center, goal_center);
				if (distance_squared < best_distance_squared ||
				    (distance_squared == best_distance_squared &&
				     (workspace->physical_distance[segment] <
				          workspace->physical_distance[best_segment] ||
				      (workspace->physical_distance[segment] ==
				           workspace->physical_distance[best_segment] &&
				       segment < best_segment)))) {
					best_segment = segment;
					best_distance_squared = distance_squared;
				}
			}
		}
		if (has_strategic_route && best_remaining == 0)
			break;
		if (max_depth > 0 &&
		    workspace->physical_distance[segment] + 1 >= max_depth)
			continue;
		for (side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			child = view->segment_child(view->user, segment, side);
			if (!guidebot_valid_segment(view, child) ||
			    workspace->physical_distance[child] >= 0 ||
			    ((segment == avoid_from && child == avoid_to) ||
			     (segment == avoid_to && child == avoid_from) ||
			     (segment == avoid_from2 && child == avoid_to2) ||
			     (segment == avoid_to2 && child == avoid_from2)) ||
			    !guidebot_route_side_passable_current(view, segment, side))
				continue;
			workspace->physical_distance[child] =
			    workspace->physical_distance[segment] + 1;
			workspace->queue[tail++] = child;
		}
	}
	return has_strategic_route || goal_center_valid ? best_segment : -1;
}

int guidebot_route_best_physical_frontier(
    const level_metadata_scan_view *view,
    int start_segment,
    int goal_segment,
    int max_depth,
    int avoid_from,
    int avoid_to,
    int avoid_from2,
    int avoid_to2,
    guidebot_route_certifier_workspace *workspace)
{
	return guidebot_route_best_physical_frontier_internal(
	    view, start_segment, goal_segment, max_depth, avoid_from, avoid_to,
	    avoid_from2, avoid_to2, 0, workspace);
}

int guidebot_route_best_deferred_countdown_frontier(
    const level_metadata_scan_view *view,
    int start_segment,
    int goal_segment,
    int max_depth,
    int avoid_from,
    int avoid_to,
    int avoid_from2,
    int avoid_to2,
    guidebot_route_certifier_workspace *workspace)
{
	return guidebot_route_best_physical_frontier_internal(
	    view, start_segment, goal_segment, max_depth, avoid_from, avoid_to,
	    avoid_from2, avoid_to2, 1, workspace);
}

static int guidebot_build_reachability(
    const level_metadata_scan_view *view,
    guidebot_route_certifier_workspace *workspace,
    guidebot_route_certifier_summary *summary,
    const guidebot_route_certifier_budget *budget,
    unsigned int *tick_work,
    int target_segment,
    int blocked_wall)
{
	if (!guidebot_valid_segment(view, view->start_segment) ||
	    !view->segment_child)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	int blocked_segment = -1, blocked_side = -1, blocked_child = -1, blocked_reverse = -1;
	if (blocked_wall >= 0 && blocked_wall < view->num_walls && view->wall_segment && view->wall_side) {
		blocked_segment = view->wall_segment(view->user, blocked_wall);
		blocked_side = view->wall_side(view->user, blocked_wall);
		if (guidebot_valid_segment(view, blocked_segment) && blocked_side >= 0 && blocked_side < LEVEL_METADATA_MAX_SIDES) {
			blocked_child = view->segment_child(view->user, blocked_segment, blocked_side);
			if (view->reverse_side && guidebot_valid_segment(view, blocked_child))
				blocked_reverse = view->reverse_side(view->user, blocked_segment, blocked_child);
		}
	}
	const int stop_on_target = guidebot_valid_segment(view, target_segment);
	if (!workspace->job_active ||
	    workspace->job_num_segments != view->num_segments) {
		int segment;

		workspace->job_active = 1;
		workspace->job_start_segment = view->start_segment;
		workspace->job_num_segments = view->num_segments;
		workspace->reach_head = 0;
		workspace->reach_tail = 1;
		workspace->reach_side = 0;
		workspace->reach_complete = 0;
		workspace->job_visited_segments = 0;
		workspace->job_evaluated_edges = 0;
		workspace->job_evaluated_firing_positions = 0;
		workspace->firing_search_active = 0;
		memset(workspace->reachable, 0, sizeof(workspace->reachable));
		for (segment = 0; segment < view->num_segments; ++segment)
			workspace->physical_distance[segment] = -1;
		workspace->reachable[view->start_segment] = 1;
		workspace->physical_distance[view->start_segment] = 0;
		workspace->queue[0] = view->start_segment;
	}
	while (!workspace->reach_complete && (!stop_on_target || !workspace->reachable[target_segment])) {
		int segment;

		if (workspace->reach_head >= workspace->reach_tail) {
			workspace->reach_complete = 1;
			break;
		}
		if (guidebot_certifier_budget_exhausted(budget, *tick_work))
			return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
		segment = workspace->queue[workspace->reach_head];
		while (workspace->reach_side < LEVEL_METADATA_MAX_SIDES) {
			int child;
			int side;

			if (guidebot_certifier_budget_exhausted(
			        budget, *tick_work))
				return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
			side = workspace->reach_side++;

			workspace->job_evaluated_edges++;
			(*tick_work)++;
			if ((segment == blocked_segment && side == blocked_side) ||
			    (segment == blocked_child && side == blocked_reverse))
				continue;
			child = view->segment_child(view->user, segment, side);
			if (!guidebot_valid_segment(view, child) ||
			    workspace->reachable[child] ||
			    !guidebot_route_side_progress_reachable_current(
			        view, segment, side))
				continue;
			workspace->reachable[child] = 1;
			workspace->physical_distance[child] =
			    workspace->physical_distance[segment] + 1;
			workspace->queue[workspace->reach_tail++] = child;
			if (stop_on_target && child == target_segment)
				break;
			if (guidebot_certifier_budget_exhausted(
			        budget, *tick_work))
				return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
		}
		workspace->reach_side = 0;
		workspace->reach_head++;
		workspace->job_visited_segments++;
	}
	summary->visited_segments = workspace->job_visited_segments;
	summary->evaluated_edges = workspace->job_evaluated_edges;
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

int guidebot_route_find_unexplored_budgeted(
    const level_metadata_scan_view *view,
    guidebot_route_certifier_workspace *workspace,
    level_metadata_unexplored_route *result,
    const guidebot_route_certifier_budget *budget)
{
	guidebot_route_certifier_summary summary;
	unsigned int tick_work = 0;
	int reachability;

	if (!view || !workspace || !result || !view->segment_is_explored ||
	    !view->segment_child)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	reachability = guidebot_build_reachability(
	    view, workspace, &summary, budget, &tick_work, -1, -1);
	if (reachability != GUIDEBOT_ROUTE_CERTIFIER_VALID)
		return reachability;
	if (!workspace->unexplored_active) {
		workspace->unexplored_active = 1;
		workspace->unexplored_init_segment = 0;
		workspace->unexplored_scan_segment = 0;
		workspace->unexplored_component_head = 0;
		workspace->unexplored_component_tail = 0;
		workspace->unexplored_component_side = 0;
		workspace->unexplored_component_size = 0;
		workspace->unexplored_component_target = -1;
		workspace->unexplored_component_distance = -1;
		workspace->unexplored_best_size = 0;
		workspace->unexplored_best_target = -1;
		workspace->unexplored_best_distance = -1;
	}
	while (workspace->unexplored_init_segment < view->num_segments) {
		if (guidebot_certifier_budget_exhausted(budget, tick_work))
			return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
		workspace->strategic_distance
		    [workspace->unexplored_init_segment++] = -1;
		tick_work++;
	}
	for (;;) {
		if (workspace->unexplored_component_head >=
		    workspace->unexplored_component_tail) {
			if (workspace->unexplored_component_size > 0 &&
			    (workspace->unexplored_component_size >
			         workspace->unexplored_best_size ||
			     (workspace->unexplored_component_size ==
			          workspace->unexplored_best_size &&
			      ((workspace->unexplored_component_distance >= 0) >
			           (workspace->unexplored_best_distance >= 0) ||
			       ((workspace->unexplored_component_distance >= 0) ==
			            (workspace->unexplored_best_distance >= 0) &&
			        ((workspace->unexplored_component_distance >= 0 &&
			          (workspace->unexplored_component_distance <
			               workspace->unexplored_best_distance ||
			           (workspace->unexplored_component_distance ==
			                workspace->unexplored_best_distance &&
			            workspace->unexplored_component_target <
			                workspace->unexplored_best_target))) ||
			         (workspace->unexplored_component_distance < 0 &&
			          workspace->unexplored_component_target <
			              workspace->unexplored_best_target))))))) {
				workspace->unexplored_best_size =
				    workspace->unexplored_component_size;
				workspace->unexplored_best_target =
				    workspace->unexplored_component_target;
				workspace->unexplored_best_distance =
				    workspace->unexplored_component_distance;
			}
			while (workspace->unexplored_scan_segment < view->num_segments &&
			       (workspace->strategic_distance
			                [workspace->unexplored_scan_segment] >= 0 ||
			        view->segment_is_explored(
			            view->user,
			            workspace->unexplored_scan_segment))) {
				if (guidebot_certifier_budget_exhausted(
				        budget, tick_work))
					return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
				workspace->unexplored_scan_segment++;
				tick_work++;
			}
			if (workspace->unexplored_scan_segment >= view->num_segments)
				break;
			workspace->unexplored_component_head = 0;
			workspace->unexplored_component_tail = 1;
			workspace->unexplored_component_side = 0;
			workspace->unexplored_component_size = 1;
			workspace->unexplored_component_target =
			    workspace->unexplored_scan_segment;
			workspace->unexplored_component_distance = -1;
			workspace->queue[0] = workspace->unexplored_scan_segment;
			workspace->strategic_distance
			    [workspace->unexplored_scan_segment] =
			    workspace->unexplored_scan_segment;
			workspace->unexplored_scan_segment++;
		}
		while (workspace->unexplored_component_head <
		       workspace->unexplored_component_tail) {
			const int segment = workspace->queue
			                        [workspace->unexplored_component_head];

			if (workspace->unexplored_component_side == 0) {
				if (workspace->reachable[segment] &&
				    (workspace->unexplored_component_distance < 0 ||
				     workspace->physical_distance[segment] <
				         workspace->unexplored_component_distance ||
				     (workspace->physical_distance[segment] ==
				          workspace->unexplored_component_distance &&
				      segment <
				          workspace->unexplored_component_target))) {
					workspace->unexplored_component_target = segment;
					workspace->unexplored_component_distance =
					    workspace->physical_distance[segment];
				}
			}
			while (workspace->unexplored_component_side <
			       LEVEL_METADATA_MAX_SIDES) {
				int child;
				int side;

				if (guidebot_certifier_budget_exhausted(
				        budget, tick_work))
					return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
				side = workspace->unexplored_component_side++;
				child = view->segment_child(view->user, segment, side);
				tick_work++;
				if (!guidebot_valid_segment(view, child) ||
				    workspace->strategic_distance[child] >= 0 ||
				    view->segment_is_explored(view->user, child))
					continue;
				workspace->strategic_distance[child] = child;
				workspace->queue
				    [workspace->unexplored_component_tail++] = child;
				workspace->unexplored_component_size++;
			}
			workspace->unexplored_component_side = 0;
			workspace->unexplored_component_head++;
		}
	}
	if (workspace->unexplored_best_target < 0) {
		guidebot_route_certifier_reset_job(workspace);
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	}
	result->component_size = workspace->unexplored_best_size;
	result->target_seg = workspace->unexplored_best_target;
	result->waypoint_seg = workspace->unexplored_best_target;
	result->direct_reachable =
	    workspace->unexplored_best_distance >= 0;
	guidebot_route_certifier_reset_job(workspace);
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

static int guidebot_object_alive(
    const level_metadata_scan_view *view,
    int object)
{
	return object >= 0 && view->object_count &&
	       object < view->object_count(view->user) && view->object_flags &&
	       (view->object_flags(view->user, object) &
	        view->obj_flag_should_be_dead) == 0;
}

int guidebot_key_powerup(const level_metadata_scan_view *view, int key)
{
	switch (key) {
		case 0: return view->powerup_key_blue;
		case 1: return view->powerup_key_red;
		case 2: return view->powerup_key_gold;
		default: return -1;
	}
}

static int guidebot_resolve_key_object(
    const level_metadata_scan_view *view,
    level_metadata_route_step *step)
{
	int object;
	int carrier = -1;
	int direct = -1;
	int count;
	int powerup;

	if (!view->object_count || !view->object_type || !view->object_id ||
	    !view->object_segment)
		return 0;
	powerup = guidebot_key_powerup(view, step->key_index);
	if (powerup < 0)
		return 0;
	/* Keep the reachable contact room when the loose key is assigned to
	 * the neighboring pocket. Recheck the real object and geometry before
	 * publishing its waypoint. */
	object = step->key_carrier_objnum;
	if (step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY &&
	    step->activation_pos_valid && view->loose_key_contact &&
	    guidebot_object_alive(view, object) &&
	    view->object_type(view->user, object) == view->obj_type_powerup &&
	    view->object_id(view->user, object) == powerup &&
	    view->object_segment(view->user, object) != step->seg &&
	    view->loose_key_contact(view->user, object, step->seg, step->activation_pos) > 0) {
		memcpy(step->label_pos, step->activation_pos, sizeof(step->label_pos));
		step->label_pos_valid = 1;
		return 1;
	}
	count = view->object_count(view->user);
	for (object = 0; object < count; ++object) {
		if (!guidebot_object_alive(view, object))
			continue;
		if (view->object_type(view->user, object) == view->obj_type_powerup &&
		    view->object_id(view->user, object) == powerup) {
			direct = object;
			break;
		}
		if (carrier < 0 && view->object_contains_count &&
		    view->object_contains_type && view->object_contains_id &&
		    view->object_contains_count(view->user, object) > 0 &&
		    view->object_contains_type(view->user, object) ==
		        view->obj_type_powerup &&
		    view->object_contains_id(view->user, object) == powerup)
			carrier = object;
	}
	object = direct >= 0 ? direct : carrier;
	if (object < 0)
		return 0;
	const int previous = step->key_carrier_objnum;
	const int segment = view->object_segment(view->user, object);
	if (!guidebot_valid_segment(view, segment))
		return 0;
	const int released = direct >= 0 && step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER &&
	                     (!guidebot_object_alive(view, previous) || view->object_type(view->user, previous) != view->obj_type_robot);
	const int moved = direct >= 0 && step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY &&
	                  previous == direct && step->seg != segment;
	step->key_carrier_objnum = object;
	step->seg = segment;
	if (released || moved) {
		/* A dropped key can leave the room where its carrier died. Publish
		 * the actual pickup and let the live reachability test check its room. */
		static const char *const key_labels[] = { "blue key", "red key", "gold key" };
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY;
		snprintf(step->label, sizeof(step->label), "%s", key_labels[step->key_index]);
		step->path_terminal_segment = segment;
		step->activation_pos_valid = view->object_position && view->object_position(view->user, object, step->activation_pos);
		step->aim_pos_valid = step->activation_pos_valid;
		if (step->aim_pos_valid)
			memcpy(step->aim_pos, step->activation_pos, sizeof(step->aim_pos));
	}
	if (view->object_position)
		step->label_pos_valid = view->object_position(
		    view->user, object, step->label_pos);
	return guidebot_valid_segment(view, step->seg);
}

static int guidebot_resolve_primary_object(
    const level_metadata_scan_view *view,
    level_metadata_route_step *step)
{
	int object;
	int count;

	if (!view->object_count || !view->object_type || !view->object_segment)
		return 0;
	count = view->object_count(view->user);
	/* Primary steps carry their selected object in the live object slot too */
	for (int candidate = -1; candidate < count; ++candidate) {
		int matches;
		object = candidate < 0 ? step->key_carrier_objnum : candidate;
		if (object < 0 || object >= count ||
		    (candidate >= 0 && view->object_segment(view->user, object) != step->seg))
			continue;

		if (!guidebot_object_alive(view, object))
			continue;
		matches = step->kind == LEVEL_METADATA_ROUTE_REACTOR
		              ? view->object_type(view->user, object) ==
		                    view->obj_type_control_center
		              : step->kind == LEVEL_METADATA_ROUTE_BOSS &&
		                    view->object_is_boss &&
		                    view->object_is_boss(view->user, object);
		if (!matches)
			continue;
		step->key_carrier_objnum = object;
		step->seg = view->object_segment(view->user, object);
		if (view->object_position)
			step->label_pos_valid = view->object_position(
			    view->user, object, step->label_pos);
		return guidebot_valid_segment(view, step->seg);
	}
	return 0;
}

static int guidebot_step_target_segment(
    const level_metadata_scan_view *view,
    level_metadata_route_step *step)
{
	if (step->kind == LEVEL_METADATA_ROUTE_KEY)
		guidebot_resolve_key_object(view, step);
	if ((step->kind == LEVEL_METADATA_ROUTE_REACTOR ||
	     step->kind == LEVEL_METADATA_ROUTE_BOSS))
		guidebot_resolve_primary_object(view, step);
	if (step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT ||
	    step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_RESCUE_GATE_HOSTAGE) {
		const int owner = step->key_carrier_objnum;
		if (!view->object_segment || !view->object_count || owner < 0 ||
		    owner >= view->object_count(view->user))
			return -1;
		step->seg = step->path_terminal_segment = view->object_segment(view->user, owner);
		step->activation_pos_valid = view->object_position &&
		                             view->object_position(view->user, owner, step->activation_pos);
		step->label_pos_valid = step->activation_pos_valid;
		memcpy(step->label_pos, step->activation_pos, sizeof(step->label_pos));
		return guidebot_valid_segment(view, step->seg) ? step->seg : -1;
	}
	if (guidebot_valid_segment(view, step->path_terminal_segment))
		return step->path_terminal_segment;
	return guidebot_valid_segment(view, step->seg) ? step->seg : -1;
}

typedef struct guidebot_removal_gate {
	const level_metadata_scan_view *view;
	const level_metadata_route_step *step;
	int owner;
	int closed;
} guidebot_removal_gate;

static void guidebot_find_removal_gate(void *context, int owner, int wall, int type)
{
	guidebot_removal_gate *gate = (guidebot_removal_gate *) context;
	const level_metadata_scan_view *view = gate->view;
	if (owner != gate->owner || wall < 0 || wall >= view->num_walls)
		return;
	const int wall_type = view->wall_type(view->user, wall);
	const int closed_wall = (type == view->trigger_type_open_wall ||
	                         (view->trigger_type_illusory_wall > 0 && type == view->trigger_type_illusory_wall)) &&
	                        wall_type == view->wall_type_closed;
	const int flags = view->wall_flags ? view->wall_flags(view->user, wall) : 0;
	const int unlock = view->trigger_type_unlock_door > 0 && type == view->trigger_type_unlock_door;
	const int locked_door = gate->step && (type == view->trigger_type_open_door || unlock) &&
	                        wall_type == view->wall_type_door &&
	                        (flags & view->wall_flag_door_locked) &&
	                        (unlock || (!(flags & view->wall_flag_door_opened) &&
	                                    (!view->wall_is_opening || !view->wall_is_opening(view->user, wall))));
	if (!closed_wall && !locked_door)
		return;
	if (!gate->step) {
		gate->closed = 1;
		return;
	}
	for (int link = 0; link < gate->step->opened_link_count && link < LEVEL_METADATA_MAX_ROUTE_LINKS; ++link)
		if (wall == gate->step->opened_link_wall[link])
			gate->closed = 1;
}

static int guidebot_has_closed_removal_gate(
    const level_metadata_scan_view *view,
    int owner,
    const level_metadata_route_step *step)
{
	guidebot_removal_gate gate = { view, step, owner, 0 };
	if (owner >= 0 && view->visit_object_removal_openings && view->wall_type)
		view->visit_object_removal_openings(view->user, guidebot_find_removal_gate, &gate);
	return gate.closed;
}

int guidebot_route_gate_robot_available(
    const level_metadata_scan_view *view,
    const level_metadata_route_step *step)
{
	if (view && step && step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_CHECK_ROBOT_FIRING_LANE) {
		const int owner = step->key_carrier_objnum;
		return level_metadata_route_step_required_by_world_state(view, step) &&
		       guidebot_has_closed_removal_gate(view, owner, step);
	}
	if (view && step && step->trigger_num >= 0)
		return level_metadata_counted_gate_step_pending(view, step);
	return view && step &&
	       guidebot_has_closed_removal_gate(view, step->key_carrier_objnum, step);
}

/* A remote door shot and a guided launch can share one firing position.
 * Once the missile has operated its switch and opened the linked passages,
 * the launch door closing behind the missile does not undo that action. */
static int guidebot_planned_step_required(const level_metadata_scan_view *view,
                                          const level_metadata_state *state, int index)
{
	const level_metadata_route_step *step = &state->route_steps[index];
	if (!level_metadata_route_step_required_by_world_state(view, step))
		return 0;
	if (step->kind != LEVEL_METADATA_ROUTE_HIDDEN_DOOR ||
	    step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR ||
	    !step->activation_pos_valid || !step->aim_pos_valid || step->requires_guided_missile ||
	    index + 1 >= state->route_step_count || !view->wall_segment || !view->side_is_flyable ||
	    !view->trigger_was_activated || step->wall_num < 0 || step->wall_num >= view->num_walls ||
	    step->seg == view->wall_segment(view->user, step->wall_num))
		return 1;
	const level_metadata_route_step *shot = &state->route_steps[index + 1];
	if (shot->kind != LEVEL_METADATA_ROUTE_TRIGGER || shot->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ||
	    !shot->requires_guided_missile || !shot->activation_pos_valid || shot->seg != step->seg ||
	    memcmp(shot->activation_pos, step->activation_pos, sizeof(step->activation_pos)) ||
	    shot->trigger_type != view->trigger_type_open_wall || shot->trigger_num < 0 || shot->trigger_num >= view->num_triggers ||
	    !view->trigger_was_activated(view->user, shot->trigger_num) ||
	    shot->opened_link_count < 1 || shot->opened_link_count > LEVEL_METADATA_MAX_ROUTE_LINKS)
		return 1;
	for (int i = 0; i < shot->opened_link_count; ++i) {
		const int room = shot->opened_link_seg[i], side = shot->opened_link_side[i];
		if (!guidebot_valid_segment(view, room) || side < 0 || side >= LEVEL_METADATA_MAX_SIDES ||
		    !view->side_is_flyable(view->user, room, side))
			return 1;
	}
	return 0;
}

int guidebot_route_phoenix_ready(
    const level_metadata_scan_view *view,
    const level_metadata_route_step *step)
{
	return view && step && view->phoenix_equipped && !view->phoenix_needs_energy &&
	       step->activation_pos_valid && step->aim_pos_valid &&
	       memcmp(step->activation_pos, step->aim_pos, sizeof(step->aim_pos)) != 0;
}

static int guidebot_step_usable(
    const level_metadata_scan_view *view,
    const level_metadata_route_step *step)
{
	if (step->requires_phoenix && !guidebot_route_phoenix_ready(view, step))
		return 0;
	if (step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT ||
	    step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_CHECK_ROBOT_FIRING_LANE)
		return guidebot_route_gate_robot_available(view, step);
	if (step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_RESCUE_GATE_HOSTAGE)
		return level_metadata_counted_gate_step_pending(view, step);
	if (step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING)
		return level_metadata_route_step_required_by_world_state(view, step);
	if (step->kind == LEVEL_METADATA_ROUTE_TRIGGER &&
	    (step->trigger_num < 0 || step->trigger_num >= view->num_triggers ||
	     (view->trigger_flags &&
	      (view->trigger_flags(view->user, step->trigger_num) &
	       view->trigger_flag_disabled) != 0)))
		return 0;
	if (step->kind == LEVEL_METADATA_ROUTE_TRIGGER && step->opened_link_count > 0 &&
	    view->trigger_flag_alternate && view->trigger_flags &&
	    (view->trigger_flags(view->user, step->trigger_num) & view->trigger_flag_alternate) &&
	    level_metadata_trigger_effect_type(view, step->trigger_num) != step->trigger_type)
		return 0;
	if (step->kind == LEVEL_METADATA_ROUTE_TRIGGER &&
	    step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH) {
		if (step->wall_num < 0 || step->wall_num >= view->num_walls ||
		    !view->wall_type ||
		    view->wall_type(view->user, step->wall_num) == view->wall_type_open ||
		    (view->wall_is_shootable_trigger &&
		     !view->wall_is_shootable_trigger(view->user, step->wall_num)) ||
		    (view->wall_trigger && step->trigger_num >= 0 &&
		     view->wall_trigger(view->user, step->wall_num) != step->trigger_num))
			return 0;
	}
	return 1;
}

int guidebot_trigger_is_spent(
    const level_metadata_scan_view *view,
    int trigger)
{
	int flags;

	if (trigger < 0 || trigger >= view->num_triggers)
		return 1;
	flags = view->trigger_flags
	            ? view->trigger_flags(view->user, trigger)
	            : 0;
	/* XL consumption sets the disabled bit. A later enable action clears
	 * that bit without erasing the history of the original operation. */
	if (view->trigger_flag_disabled && (flags & view->trigger_flag_disabled))
		return 1;
	return !view->one_shot_uses_disabled_flag && view->trigger_flag_one_shot &&
	       (flags & view->trigger_flag_one_shot) && view->trigger_was_activated &&
	       view->trigger_was_activated(view->user, trigger);
}

static int guidebot_prepare_switch_restorer(
    const level_metadata_scan_view *view,
    level_metadata_route_step *step,
    guidebot_route_certifier_summary *summary)
{
	int source_wall;
	int trigger;

	if (!view || !step || !summary ||
	    step->kind != LEVEL_METADATA_ROUTE_TRIGGER ||
	    step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ||
	    step->wall_num < 0 || step->wall_num >= view->num_walls ||
	    !view->trigger_type || !view->trigger_link_count ||
	    !view->trigger_link_segment || !view->trigger_link_side ||
	    !view->wall_num || !view->wall_trigger || !view->wall_segment ||
	    !view->wall_side)
		return 0;
	for (trigger = 0; trigger < view->num_triggers; ++trigger) {
		const int type = level_metadata_trigger_effect_type(view, trigger);
		int restores_target = 0;
		int link;

		if ((type != view->trigger_type_close_wall &&
		     type != view->trigger_type_close_door &&
		     type != view->trigger_type_illusion_on) ||
		    guidebot_trigger_is_spent(view, trigger))
			continue;
		for (link = 0;
		     link < view->trigger_link_count(view->user, trigger) &&
		     link < LEVEL_METADATA_MAX_ROUTE_LINKS;
		     ++link) {
			const int segment = view->trigger_link_segment(
			    view->user, trigger, link);
			const int side = view->trigger_link_side(
			    view->user, trigger, link);

			if (guidebot_valid_segment(view, segment) && side >= 0 &&
			    side < LEVEL_METADATA_MAX_SIDES &&
			    view->wall_num(view->user, segment, side) == step->wall_num) {
				restores_target = 1;
				break;
			}
		}
		if (!restores_target)
			continue;
		for (source_wall = 0; source_wall < view->num_walls; ++source_wall) {
			level_metadata_route_step recovery;
			const int segment = view->wall_segment(view->user, source_wall);
			const int side = view->wall_side(view->user, source_wall);
			int position[3];

			if (view->wall_trigger(view->user, source_wall) != trigger ||
			    !guidebot_valid_segment(view, segment) || side < 0 ||
			    side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			memset(&recovery, 0, sizeof(recovery));
			recovery.kind = LEVEL_METADATA_ROUTE_TRIGGER;
			recovery.is_switch_restorer = 1;
			recovery.restored_wall_num = step->wall_num;
			recovery.seg = segment;
			recovery.side = side;
			recovery.wall_num = source_wall;
			recovery.trigger_num = trigger;
			recovery.trigger_type = type;
			recovery.key_index = -1;
			recovery.key_carrier_objnum = -1;
			recovery.path_segment_count = 1;
			recovery.path_terminal_segment = segment;
			if (view->wall_is_shootable_trigger &&
			    view->wall_is_shootable_trigger(view->user, source_wall))
				recovery.activation_kind =
				    LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
			else if ((view->wall_type &&
			          view->wall_type(view->user, source_wall) ==
			              view->wall_type_open) ||
			         (view->side_is_flyable &&
			          view->side_is_flyable(view->user, segment, side)))
				recovery.activation_kind =
				    LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER;
			else
				recovery.activation_kind =
				    LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER;
			if (view->segment_center &&
			    view->segment_center(view->user, segment, position)) {
				recovery.activation_pos_valid = 1;
				memcpy(recovery.activation_pos, position, sizeof(position));
			}
			if (view->side_center &&
			    view->side_center(view->user, segment, side, position)) {
				recovery.aim_pos_valid = 1;
				recovery.label_pos_valid = 1;
				memcpy(recovery.aim_pos, position, sizeof(position));
				memcpy(recovery.label_pos, position, sizeof(position));
			}
			for (link = 0;
			     link < view->trigger_link_count(view->user, trigger) &&
			     link < LEVEL_METADATA_MAX_ROUTE_LINKS;
			     ++link) {
				const int target_segment = view->trigger_link_segment(
				    view->user, trigger, link);
				const int target_side = view->trigger_link_side(
				    view->user, trigger, link);

				recovery.opened_link_seg[link] = target_segment;
				recovery.opened_link_side[link] = target_side;
				recovery.opened_link_wall[link] =
				    guidebot_valid_segment(view, target_segment) &&
				            target_side >= 0 &&
				            target_side < LEVEL_METADATA_MAX_SIDES
				        ? view->wall_num(
				              view->user, target_segment, target_side)
				        : -1;
				recovery.opened_link_count++;
			}
			if (recovery.activation_kind ==
			    LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH)
				snprintf(
				    recovery.label, sizeof(recovery.label),
				    "Shoot switch trigger %d", trigger);
			else if (recovery.activation_kind ==
			         LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER)
				snprintf(
				    recovery.label, sizeof(recovery.label),
				    "Fly-through trigger %d", trigger);
			else
				snprintf(
				    recovery.label, sizeof(recovery.label),
				    "Pass through trigger %d", trigger);
			*step = recovery;
			summary->used_prepared_fallback = 1;
			return 1;
		}
	}
	return 0;
}

static int guidebot_compiled_switch_fallback(
    const level_metadata_scan_view *view,
    level_metadata_route_step *step,
    guidebot_route_certifier_summary *summary)
{
	int position[3];

	if (step->activation_pos_valid &&
	    (!step->aim_pos_valid ||
	     memcmp(step->activation_pos, step->aim_pos, sizeof(step->activation_pos)) != 0) &&
	    (!view->wall_shootable_from_live_pose ||
	     view->wall_shootable_from_live_pose(view->user, step->seg, step->activation_pos, step->wall_num)))
		return 1;
	if (!view->segment_center || !guidebot_valid_segment(view, step->seg) ||
	    !view->segment_center(view->user, step->seg, position) ||
	    (step->aim_pos_valid &&
	     memcmp(position, step->aim_pos, sizeof(position)) == 0) ||
	    (view->wall_shootable_from_live_pose &&
	     !view->wall_shootable_from_live_pose(view->user, step->seg, position, step->wall_num)))
		return 0;
	step->activation_pos_valid = 1;
	memcpy(step->activation_pos, position, sizeof(step->activation_pos));
	step->path_terminal_segment = step->seg;
	if (step->path_segment_count <= 0)
		step->path_segment_count = 1;
	step->switch_shot_quality = view->wall_shootable_from_live_pose
	                                ? LEVEL_METADATA_SWITCH_SHOT_CONFIRMED
	                                : LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE;
	step->switch_shot_incidence_cosine = LEVEL_METADATA_SHOT_COSINE_ONE;
	summary->approximate_firing_position = !view->wall_shootable_from_live_pose;
	return 1;
}

/* A recovery must open a blocked edge out of the current physical region
 * This reuses the reachability scan and performs no collision queries */
static int guidebot_access_trigger_opens_frontier(
    const level_metadata_scan_view *view, int trigger, const int *distance)
{
	int link;
	const int type = level_metadata_trigger_effect_type(view, trigger);
	for (link = 0; link < view->trigger_link_count(view->user, trigger) &&
	               link < LEVEL_METADATA_MAX_ROUTE_LINKS;
	     ++link) {
		int segment = view->trigger_link_segment(view->user, trigger, link);
		int side = view->trigger_link_side(view->user, trigger, link);
		int child, reverse, wall;
		if (!guidebot_valid_segment(view, segment) || side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
			continue;
		wall = view->wall_num(view->user, segment, side);
		if (wall < 0 || wall >= view->num_walls)
			continue;
		if ((type == view->trigger_type_open_door || type == view->trigger_type_toggle_door) &&
		    view->wall_type(view->user, wall) != view->wall_type_door &&
		    view->wall_type(view->user, wall) != view->wall_type_blastable)
			continue;
		if (type == view->trigger_type_unlock_door &&
		    (view->wall_type(view->user, wall) != view->wall_type_door ||
		     !view->wall_flags || !(view->wall_flags(view->user, wall) & view->wall_flag_door_locked) ||
		     (view->wall_keys && !guidebot_key_allowed(view, view->wall_keys(view->user, wall)))))
			continue;
		child = view->segment_child(view->user, segment, side);
		if (!guidebot_valid_segment(view, child))
			continue;
		reverse = view->reverse_side(view->user, segment, child);
		if (reverse < 0 || reverse >= LEVEL_METADATA_MAX_SIDES ||
		    view->segment_child(view->user, child, reverse) != segment)
			continue;
		if (distance[segment] < 0) {
			segment = child;
			side = reverse;
			child = view->segment_child(view->user, segment, side);
		}
		if (distance[segment] < 0 || distance[child] >= 0 ||
		    guidebot_route_side_passable(view, segment, side, 1, 0, 1, 1) ||
		    (view->side_is_narrow_portal && view->side_is_narrow_portal(view->user, segment, side)) ||
		    (view->side_has_exit_trigger && view->side_has_exit_trigger(view->user, segment, side)))
			continue;
		if (view->side_clearance_radius && view->navigator_radius > 0) {
			const int clearance = view->side_clearance_radius(view->user, segment, side);
			if (clearance > 0 && clearance < view->navigator_radius)
				continue;
		}
		return 1;
	}
	return 0;
}

static int guidebot_exit_destination_type(const level_metadata_scan_view *view, int trigger)
{
	if (level_metadata_trigger_has_action(view, trigger, view->trigger_type_exit)) return view->trigger_type_exit;
	if (level_metadata_trigger_has_action(view, trigger, view->trigger_type_secret_exit)) return view->trigger_type_secret_exit;
	return -1;
}

/* Preserve the exit destination type when a different live exit is reachable */
static int guidebot_prepare_alternative_exit(
    const level_metadata_scan_view *view, level_metadata_route_step *step,
    const int *distance)
{
	int best = -1, best_distance = 0;
	const int destination_type = step->trigger_type == view->trigger_type_exit || step->trigger_type == view->trigger_type_secret_exit
	                                 ? step->trigger_type
	                                 : guidebot_exit_destination_type(view, step->trigger_num);
	if (step->kind != LEVEL_METADATA_ROUTE_EXIT ||
	    step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT ||
	    !view->wall_segment || !view->wall_side || !view->wall_trigger ||
	    !view->trigger_type || !view->side_is_flyable || !view->segment_center || !view->side_center ||
	    (destination_type != view->trigger_type_exit && destination_type != view->trigger_type_secret_exit))
		return 0;
	for (int wall = 0; wall < view->num_walls; ++wall) {
		const int seg = view->wall_segment(view->user, wall);
		const int side = view->wall_side(view->user, wall);
		const int trigger = view->wall_trigger(view->user, wall);
		if (!guidebot_valid_segment(view, seg) || distance[seg] < 0 || side < 0 || side >= LEVEL_METADATA_MAX_SIDES ||
		    guidebot_trigger_is_spent(view, trigger) || !level_metadata_trigger_has_action(view, trigger, destination_type) ||
		    !view->side_is_flyable(view->user, seg, side))
			continue;
		if (best < 0 || distance[seg] < best_distance) {
			best = wall;
			best_distance = distance[seg];
		}
	}
	if (best < 0)
		return 0;
	step->wall_num = best;
	step->seg = view->wall_segment(view->user, best);
	step->side = view->wall_side(view->user, best);
	step->trigger_num = view->wall_trigger(view->user, best);
	step->path_terminal_segment = step->seg;
	step->path_segment_count = best_distance + 1;
	step->activation_pos_valid = view->segment_center(view->user, step->seg, step->activation_pos);
	step->label_pos_valid = view->side_center(view->user, step->seg, step->side, step->label_pos);
	return 1;
}

void guidebot_route_describe_access_trigger(
    const level_metadata_scan_view *view, int best, int best_approach, int effect,
    const int *distance, level_metadata_route_step *step)
{
	level_metadata_route_step recovery;
	memset(&recovery, 0, sizeof(recovery));
	recovery.kind = LEVEL_METADATA_ROUTE_TRIGGER;
	recovery.activation_kind = view->wall_is_shootable_trigger && view->wall_is_shootable_trigger(view->user, best)
	                               ? LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH
	                               : LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER;
	recovery.seg = best_approach;
	recovery.side = view->wall_side(view->user, best);
	recovery.wall_num = best;
	recovery.trigger_num = view->wall_trigger(view->user, best);
	/* A master remains the activation target. Its opening child owns the
	 * actual passage links. */
	if (effect < 0)
		effect = recovery.trigger_num;
	recovery.trigger_type = level_metadata_trigger_effect_type(view, effect);
	recovery.key_index = recovery.key_carrier_objnum = -1;
	recovery.path_terminal_segment = recovery.seg;
	recovery.path_segment_count = distance[recovery.seg] + 1;
	recovery.activation_pos_valid = view->segment_center(view->user, recovery.seg, recovery.activation_pos);
	recovery.aim_pos_valid = view->side_center(view->user, view->wall_segment(view->user, best), recovery.side, recovery.aim_pos);
	recovery.label_pos_valid = recovery.aim_pos_valid;
	memcpy(recovery.label_pos, recovery.aim_pos, sizeof(recovery.label_pos));
	recovery.switch_shot_quality = view->wall_shootable_from_live_pose
	                                   ? LEVEL_METADATA_SWITCH_SHOT_CONFIRMED
	                                   : LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE;
	recovery.switch_shot_incidence_cosine = LEVEL_METADATA_SHOT_COSINE_ONE;
	for (int link = 0; link < view->trigger_link_count(view->user, effect) &&
	                   link < LEVEL_METADATA_MAX_ROUTE_LINKS;
	     ++link) {
		const int segment = view->trigger_link_segment(view->user, effect, link);
		const int side = view->trigger_link_side(view->user, effect, link);
		if (!guidebot_valid_segment(view, segment) || side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
			continue;
		const int index = recovery.opened_link_count++;
		recovery.opened_link_seg[index] = segment;
		recovery.opened_link_side[index] = side;
		recovery.opened_link_wall[index] = view->wall_num(view->user, segment, side);
	}
	snprintf(recovery.label, sizeof(recovery.label), "%s trigger %d",
	         recovery.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ? "Shoot switch" : "Fly-through", recovery.trigger_num);
	*step = recovery;
}

static int guidebot_prepare_access_action(
    const level_metadata_scan_view *view, level_metadata_route_step *step,
    guidebot_route_certifier_summary *summary, const int *distance)
{
	int wall, best = -1, best_approach = -1, best_cost = 0;
	if (!view->wall_segment || !view->wall_side || !view->wall_trigger || !view->wall_type ||
	    !view->trigger_type || !view->trigger_link_count || !view->trigger_link_segment ||
	    !view->trigger_link_side || !view->wall_num || !view->reverse_side ||
	    !view->segment_center || !view->side_center ||
	    !guidebot_valid_segment(view, step->path_terminal_segment))
		return 0;
	for (wall = 0; wall < view->num_walls; ++wall) {
		const int segment = view->wall_segment(view->user, wall);
		const int side = view->wall_side(view->user, wall);
		const int trigger = view->wall_trigger(view->user, wall);
		const int shootable = view->wall_is_shootable_trigger && view->wall_is_shootable_trigger(view->user, wall);
		int approach = segment, cost;
		if (!guidebot_valid_segment(view, segment) ||
		    side < 0 || side >= LEVEL_METADATA_MAX_SIDES ||
		    guidebot_trigger_is_spent(view, trigger) ||
		    (level_metadata_trigger_effect_type(view, trigger) != view->trigger_type_open_wall &&
		     level_metadata_trigger_effect_type(view, trigger) != view->trigger_type_open_door &&
		     level_metadata_trigger_effect_type(view, trigger) != view->trigger_type_toggle_door &&
		     level_metadata_trigger_effect_type(view, trigger) != view->trigger_type_illusion_off &&
		     level_metadata_trigger_effect_type(view, trigger) != view->trigger_type_unlock_door) ||
		    (!shootable && (distance[segment] < 0 || !guidebot_route_side_passable_current(view, segment, side))) ||
		    !guidebot_access_trigger_opens_frontier(view, trigger, distance))
			continue;
		if (shootable && view->wall_shootable_from_live_pose) {
			int position[3];
			if (distance[segment] < 0 ||
			    !view->segment_center(view->user, segment, position) ||
			    !view->wall_shootable_from_live_pose(view->user, segment, position, wall))
				continue;
		}
		/* Views without a live collision query retain the tentative approach */
		if (distance[segment] < 0) {
			int target[3], position[3], candidate;
			long double closest = 0;
			approach = -1;
			if (!view->side_center(view->user, segment, side, target))
				continue;
			for (candidate = 0; candidate < view->num_segments && candidate < LEVEL_METADATA_MAX_SEGMENTS; ++candidate) {
				long double separation;
				if (distance[candidate] < 0 || !view->segment_center(view->user, candidate, position))
					continue;
				separation = guidebot_position_distance_squared(position, target);
				if (approach < 0 || separation < closest) {
					approach = candidate;
					closest = separation;
				}
			}
			if (approach < 0)
				continue;
		}
		cost = distance[approach] + (approach != segment ? LEVEL_METADATA_MAX_SEGMENTS : 0);
		if (best < 0 || cost < best_cost) {
			best = wall;
			best_approach = approach;
			best_cost = cost;
		}
	}
	if (best < 0)
		return 0;
	level_metadata_route_step recovery;
	guidebot_route_describe_access_trigger(view, best, best_approach, -1, distance, &recovery);
	recovery.is_switch_restorer = LEVEL_METADATA_ROUTE_RECOVERY_ACCESS;
	recovery.restored_wall_num = step->wall_num;
	/* Rebinding the requested switch's firing pose is the original action */
	if (step->kind == LEVEL_METADATA_ROUTE_TRIGGER &&
	    recovery.trigger_num == step->trigger_num && recovery.activation_kind == step->activation_kind) {
		recovery.is_switch_restorer = step->is_switch_restorer;
		recovery.restored_wall_num = step->restored_wall_num;
	}
	*step = recovery;
	summary->used_prepared_fallback = 1;
	return 1;
}

int guidebot_route_switch_gate(const level_metadata_scan_view *view, const level_metadata_route_step *step)
{
	if (!view || !step || step->kind != LEVEL_METADATA_ROUTE_TRIGGER ||
	    step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER ||
	    step->requires_guided_missile || step->requires_phoenix || step->requires_vulcan ||
	    !view->wall_trigger || !view->wall_is_shootable_trigger || !view->trigger_type ||
	    !view->trigger_link_count || !view->trigger_link_segment || !view->trigger_link_side ||
	    !view->wall_num || !view->wall_type || !view->wall_flags ||
	    !view->wall_segment || !view->wall_side)
		return -1;
	const int source = step->wall_num, trigger = step->trigger_num;
	if (source < 0 || source >= view->num_walls || guidebot_trigger_is_spent(view, trigger) ||
	    view->wall_trigger(view->user, source) != trigger ||
	    !view->wall_is_shootable_trigger(view->user, source) ||
	    view->trigger_type(view->user, trigger) != view->trigger_type_unlock_door ||
	    view->trigger_link_count(view->user, trigger) != 1)
		return -1;
	const int room = view->trigger_link_segment(view->user, trigger, 0);
	const int side = view->trigger_link_side(view->user, trigger, 0);
	if (!guidebot_valid_segment(view, room) || side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
		return -1;
	const int gate = view->wall_num(view->user, room, side);
	if (gate < 0 || gate >= view->num_walls || gate == source ||
	    view->wall_segment(view->user, gate) != room || view->wall_side(view->user, gate) != side ||
	    view->wall_type(view->user, gate) != view->wall_type_door ||
	    !(view->wall_flags(view->user, gate) & view->wall_flag_door_locked))
		return -1;
	return gate;
}

int guidebot_route_prepare_compiled_step_current(
    const level_metadata_scan_view *view,
    level_metadata_route_step *step,
    guidebot_route_certifier_summary *summary)
{
	int distance[LEVEL_METADATA_MAX_SEGMENTS];
	int player_distance[LEVEL_METADATA_MAX_SEGMENTS];
	int queue[LEVEL_METADATA_MAX_SEGMENTS];
	long long best_score = 0;
	int best = -1;
	int head = 0;
	int tail = 0;
	int segment;
	int prefer_keyed_frontier = 0;
	int shooting;
	const int validate_live_pose = view && view->wall_shootable_from_live_pose;
	if (!view || !step || !summary || view->num_segments < 0 ||
	    view->num_segments > LEVEL_METADATA_MAX_SEGMENTS)
		return 0;
	if (step->requires_phoenix && !guidebot_route_phoenix_ready(view, step))
		return 0;
	/* Direct shots can be reranked. A reflected shot needs its prepared origin and aim */
	shooting = !step->requires_guided_missile && !step->requires_phoenix &&
	           step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;

	if (!view->segment_child ||
	    !guidebot_valid_segment(view, view->start_segment))
		return shooting ? guidebot_compiled_switch_fallback(view, step, summary) : 1;
	/* A fixed objective only needs a reachability witness. Switch poses
	 * compete on path length and still need the full distance map */
	const int target = shooting ? -1 : guidebot_step_target_segment(view, step);
	if (!shooting && (!guidebot_valid_segment(view, target) || target == view->start_segment))
		return 1;
	for (segment = 0; segment < view->num_segments; ++segment)
		distance[segment] = -1;
	distance[view->start_segment] = 0;
	queue[tail++] = view->start_segment;
	while (head < tail) {
		int side;

		segment = queue[head++];
		summary->visited_segments++;
		for (side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			const int child =
			    view->segment_child(view->user, segment, side);

			summary->evaluated_edges++;
			if (!guidebot_valid_segment(view, child) ||
			    distance[child] >= 0 ||
			    !guidebot_route_side_passable_current(view, segment, side))
				continue;
			if (child == target)
				return 1;
			distance[child] = distance[segment] + 1;
			queue[tail++] = child;
		}
	}
	if (!shooting && guidebot_prepare_alternative_exit(view, step, distance))
		return 1;
	const int check_player_path = guidebot_valid_segment(view, step->path_terminal_segment) &&
	                              distance[step->path_terminal_segment] < 0;
	if (check_player_path) {
		/* Keep the planned firing pose when the player can reach it through
		 * player-assisted doors, including keyless doors already opening.
		 * An unrelated approach waypoint is not a firing pose */
		for (segment = 0; segment < view->num_segments; ++segment)
			player_distance[segment] = -1;
		head = tail = 0;
		queue[tail++] = view->start_segment;
		player_distance[view->start_segment] = 0;
		while (head < tail) {
			const int current = queue[head++];
			for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
				const int child = view->segment_child(view->user, current, side);
				if (!guidebot_valid_segment(view, child) || player_distance[child] >= 0 ||
				    !guidebot_route_side_passable(view, current, side, 1, 0, 1, 1))
					continue;
				if (child == target)
					return 1;
				player_distance[child] = player_distance[current] + 1;
				queue[tail++] = child;
			}
		}
		prefer_keyed_frontier = player_distance[step->path_terminal_segment] >= 0;
	}
	if (!shooting) {
		if (!prefer_keyed_frontier && !guidebot_prepare_access_action(view, step, summary, distance) &&
		    check_player_path)
			guidebot_prepare_access_action(view, step, summary, player_distance);
		return 1;
	}
	for (segment = 0;
	     segment < step->switch_guidance_candidate_count &&
	     segment < LEVEL_METADATA_MAX_SWITCH_GUIDANCE_CANDIDATES;
	     ++segment) {
		const int candidate_segment =
		    step->switch_guidance_candidate_seg[segment];
		const int quality =
		    step->switch_guidance_candidate_quality[segment];
		const int incidence =
		    step->switch_guidance_candidate_incidence[segment];
		long long score;
		/* A stale scan miss cannot rule out a shot after a door opens.
		 * The live check below runs only for reachable, competitive poses. */
		if (!validate_live_pose && prefer_keyed_frontier && quality == LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE &&
		    (!view->wall_shootable_from_position ||
		     !view->wall_shootable_from_position(view->user, candidate_segment,
		                                         step->switch_guidance_candidate_pos[segment], step->wall_num)))
			continue;

		if (!guidebot_valid_segment(view, candidate_segment) ||
		    distance[candidate_segment] < 0 ||
		    (step->aim_pos_valid &&
		     memcmp(
		         step->switch_guidance_candidate_pos[segment], step->aim_pos,
		         sizeof(step->aim_pos)) == 0))
			continue;
		score = (long long) distance[candidate_segment] *
		            LEVEL_METADATA_SHOT_COSINE_ONE +
		        4LL * (LEVEL_METADATA_SHOT_COSINE_ONE - incidence);
		if (quality == LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE)
			score += 1LL << 40;
		if (best >= 0 && score >= best_score)
			continue;
		/* A center ray may graze a corner that blocks both gun ports.
		 * Keep a verified head-on stance over a longer, oblique shot
		 * that would save only one segment on the approach. */
		if (best == 0 && validate_live_pose && step->aim_pos_valid &&
		    step->switch_guidance_candidate_quality[0] == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED &&
		    step->switch_guidance_candidate_incidence[0] == LEVEL_METADATA_SHOT_COSINE_ONE &&
		    incidence < LEVEL_METADATA_SHOT_COSINE_ONE &&
		    distance[candidate_segment] + 1 == distance[step->switch_guidance_candidate_seg[0]] &&
		    guidebot_position_distance_squared(step->switch_guidance_candidate_pos[segment], step->aim_pos) >
		        guidebot_position_distance_squared(step->switch_guidance_candidate_pos[0], step->aim_pos))
			continue;
		if (validate_live_pose &&
		    !view->wall_shootable_from_live_pose(view->user, candidate_segment,
		                                         step->switch_guidance_candidate_pos[segment], step->wall_num))
			continue;
		best = segment;
		best_score = score;
	}
	if (best < 0) {
		/* An authored pose can remain reachable without any cached alternatives */
		if (guidebot_valid_segment(view, step->path_terminal_segment) &&
		    (distance[step->path_terminal_segment] >= 0 ||
		     (validate_live_pose && prefer_keyed_frontier)) &&
		    guidebot_compiled_switch_fallback(view, step, summary))
			return 1;
		if ((!prefer_keyed_frontier || validate_live_pose) && guidebot_prepare_access_action(view, step, summary, distance))
			return 1;
		/* The player can open an owned-key door on the way to an access trigger */
		if ((!prefer_keyed_frontier || validate_live_pose) && check_player_path &&
		    guidebot_prepare_access_action(view, step, summary, player_distance))
			return 1;
		if (validate_live_pose) {
			/* Keep the switch pending and avoid leading the player to an unusable shot */
			step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER;
			step->seg = view->start_segment;
			step->side = -1;
			step->path_terminal_segment = view->start_segment;
			step->path_segment_count = 1;
			step->activation_pos_valid = 0;
			step->switch_shot_quality = LEVEL_METADATA_SWITCH_SHOT_NONE;
			snprintf(step->label, sizeof(step->label), "No clear approach to switch trigger %d", step->trigger_num);
			return 1;
		}
		return guidebot_compiled_switch_fallback(view, step, summary);
	}
	step->seg = step->switch_guidance_candidate_seg[best];
	step->path_terminal_segment = step->seg;
	step->path_segment_count = distance[step->seg] + 1;
	step->activation_pos_valid = 1;
	memcpy(
	    step->activation_pos, step->switch_guidance_candidate_pos[best],
	    sizeof(step->activation_pos));
	step->switch_shot_quality =
	    step->switch_guidance_candidate_quality[best];
	step->switch_shot_incidence_cosine =
	    step->switch_guidance_candidate_incidence[best];
	summary->reranked_firing_position = best != 0;
	return 1;
}

int guidebot_route_select_compiled_current_state(
    const level_metadata_scan_view *view,
    const level_metadata_state *compiled_state,
    const route_planner_plan_summary *compiled_plan,
    level_metadata_state *live_state,
    route_planner_plan_summary *live_plan,
    guidebot_route_validity_certificate *certificate,
    guidebot_route_certifier_summary *summary)
{
	guidebot_route_certifier_summary local_summary;
	int selected = -1;
	int selected_segment = -1;
	int step;

	if (!view || !compiled_state || !compiled_plan || !live_state ||
	    !live_plan || !certificate || compiled_state->route_step_count < 0 ||
	    compiled_state->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	memset(&local_summary, 0, sizeof(local_summary));
	local_summary.selected_step = -1;
	local_summary.selected_segment = -1;
	local_summary.blocking_step = -1;
	local_summary.blocking_segment = -1;
	*live_state = *compiled_state;
	*live_plan = *compiled_plan;
	live_plan->first_pending_step = -1;
	live_plan->first_pending_path_segment_count = 0;
	live_plan->first_pending_path_terminal_segment = -1;
	live_plan->partial_frontier_segment = -1;
	memset(certificate, 0, sizeof(*certificate));
	certificate->status = GUIDEBOT_ROUTE_CERTIFICATE_INVALID;
	certificate->source_trigger = -1;
	certificate->source_wall = -1;
	certificate->source_object = -1;
	certificate->frontier_segment = -1;

	for (step = 0; step < live_state->route_step_count; ++step) {
		level_metadata_route_step *candidate = &live_state->route_steps[step];

		if (candidate->kind == LEVEL_METADATA_ROUTE_START ||
		    !guidebot_planned_step_required(view, live_state, step))
			continue;
		/* Match current exit selection after a verified player transfer.
		 * A room change alone does not establish arrival. */
		if (candidate->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT &&
		    view->transport_has_arrived &&
		    view->transport_has_arrived(view, candidate->seg, candidate->side, candidate->trigger_num))
			continue;
		if (step < 64)
			local_summary.required_steps_low |= 1ULL << step;
		local_summary.evaluated_actions++;
		/* A close-wall trigger restores its switch surface over engine frames
		 * rather than immediately. Keep this objective pending until it settles */
		if (candidate->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
		    view->wall_is_restoring &&
		    view->wall_is_restoring(view->user, candidate->wall_num)) {
			local_summary.blocking_step = step;
			if (summary)
				*summary = local_summary;
			return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
		}
		if (!guidebot_step_usable(view, candidate)) {
			if (!guidebot_prepare_switch_restorer(
			        view, candidate, &local_summary)) {
				local_summary.rejected_actions++;
				local_summary.blocking_step = step;
				local_summary.blocking_reason =
				    GUIDEBOT_ROUTE_CERTIFIER_REJECTION_INVALID_TARGET;
				break;
			}
		}
		if (!guidebot_route_prepare_compiled_step_current(
		        view, candidate, &local_summary)) {
			local_summary.rejected_actions++;
			local_summary.blocking_step = step;
			local_summary.blocking_reason =
			    GUIDEBOT_ROUTE_CERTIFIER_REJECTION_INVALID_TARGET;
			break;
		}
		selected_segment = guidebot_step_target_segment(view, candidate);
		if (candidate->kind == LEVEL_METADATA_ROUTE_KEY &&
		    guidebot_valid_segment(view, candidate->seg))
			selected_segment = candidate->seg;
		if (!guidebot_valid_segment(view, selected_segment)) {
			local_summary.rejected_actions++;
			local_summary.blocking_step = step;
			local_summary.blocking_reason =
			    GUIDEBOT_ROUTE_CERTIFIER_REJECTION_INVALID_TARGET;
			break;
		}
		selected = step;
		break;
	}
	if (selected < 0 && local_summary.blocking_step >= 0) {
		if (summary)
			*summary = local_summary;
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	}
	if (selected >= 0) {
		const level_metadata_route_step *pending =
		    &live_state->route_steps[selected];

		live_plan->first_pending_step = selected;
		live_plan->first_pending_path_segment_count =
		    pending->path_segment_count > 0 ? pending->path_segment_count : 1;
		live_plan->first_pending_path_terminal_segment = selected_segment;
		certificate->source_trigger = pending->trigger_num;
		certificate->source_wall = pending->wall_num;
		certificate->source_object = pending->key_carrier_objnum;
		certificate->frontier_segment = selected_segment;
	}
	/* No remaining action does not prove a failed or partial plan complete. */
	certificate->status = GUIDEBOT_ROUTE_CERTIFICATE_VALID;
	local_summary.selected_step = selected;
	local_summary.selected_segment = selected_segment;
	if (summary)
		*summary = local_summary;
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

static long double guidebot_position_distance_squared(
    const int left[3],
    const int right[3])
{
	long double result = 0.0;
	int coordinate;

	for (coordinate = 0; coordinate < 3; ++coordinate) {
		const long double delta =
		    (long double) left[coordinate] - right[coordinate];
		result += delta * delta;
	}
	return result;
}

#define GUIDEBOT_STEEP_SHOT_COSINE 16962
#define GUIDEBOT_MIN_SHOT_COSINE   655

static int guidebot_shot_incidence_cosine(
    const level_metadata_scan_view *view,
    const int firing_pos[3],
    int wall_num)
{
	int incidence = LEVEL_METADATA_SHOT_COSINE_ONE;

	if (view->wall_shot_incidence_cosine)
		incidence = view->wall_shot_incidence_cosine(
		    view->user, firing_pos, wall_num);
	if (incidence < 0)
		return 0;
	return incidence > LEVEL_METADATA_SHOT_COSINE_ONE
	           ? LEVEL_METADATA_SHOT_COSINE_ONE
	           : incidence;
}

static long double guidebot_shot_score(
    long double distance_squared, int incidence)
{
	long double multiplier;

	if (incidence >= GUIDEBOT_STEEP_SHOT_COSINE)
		return distance_squared;
	if (incidence < GUIDEBOT_MIN_SHOT_COSINE)
		incidence = GUIDEBOT_MIN_SHOT_COSINE;
	multiplier =
	    (long double) GUIDEBOT_STEEP_SHOT_COSINE / incidence;
	return distance_squared * multiplier * multiplier;
}

static void guidebot_weighted_position(
    const int first[3], const int second[3], int second_weight, int result[3])
{
	const int total = 1 + second_weight;
	int coordinate;

	for (coordinate = 0; coordinate < 3; ++coordinate)
		result[coordinate] = (int) (((long long) first[coordinate] +
		                             (long long) second[coordinate] *
		                                 second_weight) /
		                            total);
}

static int guidebot_detailed_firing_sample(
    const level_metadata_scan_view *view,
    int segment,
    int sample,
    int result[3])
{
	static const unsigned char edges[12][2] = {
		{ 7, 6 }, { 6, 2 }, { 2, 3 }, { 3, 7 }, { 0, 4 }, { 4, 7 }, { 3, 0 }, { 0, 1 }, { 1, 5 }, { 5, 4 }, { 6, 5 }, { 1, 2 }
	};
	int center[3];
	int point[3];

	if (!view->segment_center ||
	    !view->segment_center(view->user, segment, center))
		return 0;
	if (sample == 0) {
		if (!view->side_center ||
		    !view->side_center(view->user, segment, 0, point))
			return 0;
		memcpy(result, center, sizeof(center));
		return 1;
	}
	sample--;
	if (sample < 12) {
		if (!view->side_center ||
		    !view->side_center(view->user, segment, sample / 2, point))
			return 0;
		guidebot_weighted_position(
		    center, point, sample & 1 ? 3 : 1, result);
		return 1;
	}
	if (sample < 20) {
		if (!view->segment_vertex ||
		    !view->segment_vertex(view->user, segment, sample - 12, point))
			return 0;
		guidebot_weighted_position(center, point, 1, result);
		return 1;
	}
	if (sample < 32) {
		int first[3];
		int second[3];
		int coordinate;
		const int edge = sample - 20;

		if (!view->segment_vertex ||
		    !view->segment_vertex(
		        view->user, segment, edges[edge][0], first) ||
		    !view->segment_vertex(
		        view->user, segment, edges[edge][1], second))
			return 0;
		for (coordinate = 0; coordinate < 3; ++coordinate)
			point[coordinate] = (first[coordinate] + second[coordinate]) / 2;
		guidebot_weighted_position(center, point, 1, result);
		return 1;
	}
	return 0;
}

#define GUIDEBOT_DETAILED_FIRING_SEGMENTS 8

static int guidebot_select_detailed_firing_segments_budgeted(
    const level_metadata_scan_view *view,
    const level_metadata_route_step *step,
    guidebot_route_certifier_workspace *workspace,
    const guidebot_route_certifier_budget *budget,
    unsigned int *tick_work)
{
	const int *target = step->aim_pos_valid ? step->aim_pos : step->activation_pos;

	while (workspace->firing_search_selection_segment < view->num_segments) {
		long double score;
		int center[3];
		int incidence;
		int insert;
		int segment;

		if (guidebot_certifier_budget_exhausted(budget, *tick_work))
			return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
		segment = workspace->firing_search_selection_segment++;
		(*tick_work)++;
		if (!workspace->reachable[segment] || !view->segment_center ||
		    !view->segment_center(view->user, segment, center))
			continue;
		incidence = guidebot_shot_incidence_cosine(
		    view, center, step->wall_num);
		score = guidebot_shot_score(
		    guidebot_position_distance_squared(center, target), incidence);
		for (insert = 0; insert < workspace->firing_search_detailed_count;
		     ++insert)
			if (score < workspace->firing_search_detailed_scores[insert] ||
			    (score == workspace->firing_search_detailed_scores[insert] &&
			     segment < workspace->firing_search_detailed_segments[insert]))
				break;
		if (insert >= GUIDEBOT_DETAILED_FIRING_SEGMENTS)
			continue;
		if (workspace->firing_search_detailed_count <
		    GUIDEBOT_DETAILED_FIRING_SEGMENTS)
			workspace->firing_search_detailed_count++;
		{
			int move;

			for (move = workspace->firing_search_detailed_count - 1;
			     move > insert; --move) {
				workspace->firing_search_detailed_segments[move] =
				    workspace->firing_search_detailed_segments[move - 1];
				workspace->firing_search_detailed_scores[move] =
				    workspace->firing_search_detailed_scores[move - 1];
			}
		}
		workspace->firing_search_detailed_segments[insert] = segment;
		workspace->firing_search_detailed_scores[insert] = score;
	}
	workspace->firing_search_selection_complete = 1;
	workspace->firing_search_detailed_index = 0;
	workspace->firing_search_detailed_sample = 0;
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

#define GUIDEBOT_FIRING_FRONTIER_INITIALIZE 0
#define GUIDEBOT_FIRING_FRONTIER_STRATEGIC  1
#define GUIDEBOT_FIRING_FRONTIER_PROGRESS   2
#define GUIDEBOT_FIRING_FRONTIER_ANGLE      3
#define GUIDEBOT_FIRING_FRONTIER_COMPLETE   4

static int guidebot_firing_frontier_budgeted(
    const level_metadata_scan_view *view,
    int goal_segment,
    int wall_num,
    guidebot_route_certifier_workspace *workspace,
    const guidebot_route_certifier_budget *budget,
    unsigned int *tick_work)
{
	if (!view || !workspace || !tick_work || !view->segment_child ||
	    !view->reverse_side ||
	    !guidebot_valid_segment(view, workspace->job_start_segment) ||
	    !guidebot_valid_segment(view, goal_segment))
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	if (!workspace->firing_frontier_active ||
	    workspace->firing_frontier_goal_segment != goal_segment) {
		workspace->firing_frontier_active = 1;
		workspace->firing_frontier_phase =
		    GUIDEBOT_FIRING_FRONTIER_INITIALIZE;
		workspace->firing_frontier_goal_segment = goal_segment;
		workspace->firing_frontier_init_segment = 0;
		workspace->firing_frontier_best_segment = -1;
	}
	while (workspace->firing_frontier_phase !=
	       GUIDEBOT_FIRING_FRONTIER_COMPLETE) {
		if (workspace->firing_frontier_phase ==
		    GUIDEBOT_FIRING_FRONTIER_INITIALIZE) {
			while (workspace->firing_frontier_init_segment <
			       view->num_segments) {
				if (guidebot_certifier_budget_exhausted(
				        budget, *tick_work))
					return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
				workspace->strategic_distance
				    [workspace->firing_frontier_init_segment++] = -1;
				(*tick_work)++;
			}
			workspace->strategic_distance[goal_segment] = 0;
			workspace->queue[0] = goal_segment;
			workspace->firing_frontier_head = 0;
			workspace->firing_frontier_tail = 1;
			workspace->firing_frontier_side = 0;
			workspace->firing_frontier_phase =
			    GUIDEBOT_FIRING_FRONTIER_STRATEGIC;
		}
		if (workspace->firing_frontier_phase ==
		    GUIDEBOT_FIRING_FRONTIER_STRATEGIC) {
			while (workspace->firing_frontier_head <
			       workspace->firing_frontier_tail) {
				const int segment = workspace->queue
				                        [workspace->firing_frontier_head];

				while (workspace->firing_frontier_side <
				       LEVEL_METADATA_MAX_SIDES) {
					int child;
					int reverse;
					int side;

					if (guidebot_certifier_budget_exhausted(
					        budget, *tick_work))
						return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
					side = workspace->firing_frontier_side++;
					(*tick_work)++;
					child = view->segment_child(
					    view->user, segment, side);
					if (!guidebot_valid_segment(view, child) ||
					    workspace->strategic_distance[child] >= 0)
						continue;
					reverse = view->reverse_side(
					    view->user, segment, child);
					if (reverse < 0 ||
					    reverse >= LEVEL_METADATA_MAX_SIDES ||
					    !guidebot_route_side_passable(
					        view, child, reverse, 1, 0, 1, 1))
						continue;
					workspace->strategic_distance[child] =
					    workspace->strategic_distance[segment] + 1;
					workspace->queue
					    [workspace->firing_frontier_tail++] = child;
				}
				workspace->firing_frontier_side = 0;
				workspace->firing_frontier_head++;
			}
			if (workspace->strategic_distance
			        [workspace->job_start_segment] < 0) {
				workspace->firing_frontier_phase =
				    GUIDEBOT_FIRING_FRONTIER_COMPLETE;
				continue;
			}
			workspace->firing_frontier_scan_segment = 0;
			workspace->firing_frontier_best_remaining =
			    view->num_segments + 1;
			workspace->firing_frontier_phase =
			    GUIDEBOT_FIRING_FRONTIER_PROGRESS;
		}
		if (workspace->firing_frontier_phase ==
		    GUIDEBOT_FIRING_FRONTIER_PROGRESS) {
			while (workspace->firing_frontier_scan_segment <
			       view->num_segments) {
				int segment;

				if (guidebot_certifier_budget_exhausted(
				        budget, *tick_work))
					return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
				segment = workspace->firing_frontier_scan_segment++;
				(*tick_work)++;
				if (workspace->physical_distance[segment] < 0 ||
				    workspace->strategic_distance[segment] < 0 ||
				    workspace->strategic_distance[segment] >=
				        workspace->firing_frontier_best_remaining)
					continue;
				workspace->firing_frontier_best_segment = segment;
				workspace->firing_frontier_best_remaining =
				    workspace->strategic_distance[segment];
			}
			workspace->firing_frontier_scan_segment = 0;
			workspace->firing_frontier_best_incidence = -1;
			workspace->firing_frontier_phase =
			    GUIDEBOT_FIRING_FRONTIER_ANGLE;
		}
		if (workspace->firing_frontier_phase ==
		    GUIDEBOT_FIRING_FRONTIER_ANGLE) {
			while (workspace->firing_frontier_scan_segment <
			       view->num_segments) {
				int candidate_pos[3];
				int incidence;
				int segment;

				if (guidebot_certifier_budget_exhausted(
				        budget, *tick_work))
					return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
				segment = workspace->firing_frontier_scan_segment++;
				(*tick_work)++;
				if (workspace->physical_distance[segment] < 0 ||
				    workspace->strategic_distance[segment] <
				        workspace->firing_frontier_best_remaining ||
				    workspace->strategic_distance[segment] >
				        workspace->firing_frontier_best_remaining + 2 ||
				    !view->segment_center ||
				    !view->segment_center(
				        view->user, segment, candidate_pos))
					continue;
				incidence = guidebot_shot_incidence_cosine(
				    view, candidate_pos, wall_num);
				if (workspace->firing_frontier_best_incidence >= 0 &&
				    (incidence <
				         workspace->firing_frontier_best_incidence ||
				     (incidence ==
				          workspace->firing_frontier_best_incidence &&
				      (workspace->strategic_distance[segment] >
				           workspace->strategic_distance
				               [workspace->firing_frontier_best_segment] ||
				       (workspace->strategic_distance[segment] ==
				            workspace->strategic_distance
				                [workspace->firing_frontier_best_segment] &&
				        workspace->physical_distance[segment] >=
				            workspace->physical_distance
				                [workspace->firing_frontier_best_segment])))))
					continue;
				workspace->firing_frontier_best_segment = segment;
				workspace->firing_frontier_best_incidence = incidence;
			}
			workspace->firing_frontier_phase =
			    GUIDEBOT_FIRING_FRONTIER_COMPLETE;
		}
	}
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

static int guidebot_firing_cache_matches(
    const level_metadata_scan_view *view,
    const level_metadata_route_step *step,
    const guidebot_route_certifier_workspace *workspace)
{
	return workspace->firing_cache_valid && step->aim_pos_valid &&
	       memcmp(
	           workspace->firing_cache_position, step->aim_pos,
	           sizeof(workspace->firing_cache_position)) != 0 &&
	       workspace->firing_cache_num_segments == view->num_segments &&
	       workspace->firing_cache_num_walls == view->num_walls &&
	       workspace->firing_cache_trigger == step->trigger_num &&
	       workspace->firing_cache_wall == step->wall_num &&
	       memcmp(
	           workspace->firing_cache_aim, step->aim_pos,
	           sizeof(workspace->firing_cache_aim)) == 0;
}

static int guidebot_prepare_shoot_switch_position(
    const level_metadata_scan_view *view,
    level_metadata_route_step *step,
    guidebot_route_certifier_workspace *workspace,
    guidebot_route_certifier_summary *summary,
    const guidebot_route_certifier_budget *budget,
    unsigned int *tick_work)
{
	int firing_pos[3];
	int original_segment;

	if (step->requires_guided_missile)
		return step->activation_pos_valid && step->guided_missile_point_count > 0 ? GUIDEBOT_ROUTE_CERTIFIER_VALID : GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	if (step->activation_kind !=
	    LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH)
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	if (step->requires_phoenix)
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	if (!step->activation_pos_valid || step->wall_num < 0 ||
	    !view->wall_shootable_from_position)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	memcpy(firing_pos, step->activation_pos, sizeof(firing_pos));
	if (step->aim_pos_valid &&
	    memcmp(firing_pos, step->aim_pos, sizeof(firing_pos)) == 0) {
		if (!view->segment_center ||
		    !view->segment_center(view->user, step->seg, firing_pos))
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	}
	original_segment = step->seg;
	if (guidebot_firing_cache_matches(view, step, workspace) &&
	    guidebot_valid_segment(view, workspace->firing_cache_segment) &&
	    workspace->reachable[workspace->firing_cache_segment] &&
	    ((workspace->firing_cache_shot_quality !=
	          LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE &&
	      view->wall_shootable_from_position(
	          view->user, workspace->firing_cache_segment,
	          workspace->firing_cache_position, step->wall_num)) ||
	     (workspace->firing_cache_shot_quality ==
	          LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE &&
	      view->wall_potentially_shootable_from_position &&
	      view->wall_potentially_shootable_from_position(
	          view->user, workspace->firing_cache_segment,
	          workspace->firing_cache_position, step->wall_num)))) {
		step->seg = workspace->firing_cache_segment;
		step->path_terminal_segment = workspace->firing_cache_segment;
		step->path_segment_count =
		    workspace->firing_cache_path_segment_count;
		memcpy(
		    step->activation_pos, workspace->firing_cache_position,
		    sizeof(step->activation_pos));
		step->switch_shot_quality = workspace->firing_cache_shot_quality;
		step->switch_shot_incidence_cosine =
		    workspace->firing_cache_incidence_cosine;
		summary->firing_cache_hit = 1;
		summary->approximate_firing_position =
		    step->switch_shot_quality ==
		    LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE;
		summary->steep_firing_position =
		    step->switch_shot_quality ==
		    LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP;
		workspace->firing_search_active = 0;
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	}
	if (!workspace->firing_search_active) {
		workspace->firing_search_active = 1;
		workspace->firing_search_pass = 0;
		workspace->firing_search_segment = -1;
		workspace->firing_search_detailed_count = 0;
		workspace->firing_search_selection_segment = 0;
		workspace->firing_search_selection_complete = 0;
		workspace->firing_frontier_active = 0;
		workspace->firing_search_original_segment = original_segment;
		memcpy(
		    workspace->firing_search_original_position, firing_pos,
		    sizeof(workspace->firing_search_original_position));
		workspace->firing_search_best_segment = -1;
		workspace->firing_search_best_path_distance = -1;
		workspace->firing_search_best_quality =
		    LEVEL_METADATA_SWITCH_SHOT_NONE;
		workspace->firing_search_best_incidence =
		    LEVEL_METADATA_SHOT_COSINE_ONE;
		workspace->firing_search_best_score = 0.0;
	}
	if (!workspace->firing_search_selection_complete) {
		const int selection =
		    guidebot_select_detailed_firing_segments_budgeted(
		        view, step, workspace, budget, tick_work);

		if (selection == GUIDEBOT_ROUTE_CERTIFIER_PENDING)
			return selection;
	}
	while (workspace->firing_search_pass < 4) {
		const int pass = workspace->firing_search_pass;
		int (*shootable)(void *, int, const int[3], int) =
		    !(pass & 1) ? view->wall_shootable_from_position
		                : view->wall_potentially_shootable_from_position;
		const int quality = !(pass & 1)
		                        ? LEVEL_METADATA_SWITCH_SHOT_CONFIRMED
		                        : LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE;
		const int detailed_pass = pass < 2;

		/* Cached metadata can call a shot confirmed even after a live geometry
		 * check rejects it.  In that case still run the conservative potential
		 * visibility pass and publish it as approximate guidance. */
		if (!shootable) {
			if (detailed_pass)
				workspace->firing_search_detailed_index =
				    workspace->firing_search_detailed_count;
			else
				workspace->firing_search_segment = view->num_segments;
		}
		/* Search detailed poses in the nearest reachable cells before asking the
		 * collision system about every cell center in the mine.  A square-enough
		 * nearby shot is already useful guidance and avoids the broad scan. */
		while (detailed_pass &&
		       workspace->firing_search_detailed_index <
		           workspace->firing_search_detailed_count) {
			long double distance_squared;
			long double score;
			int candidate_pos[3];
			int incidence;
			const int candidate_segment =
			    workspace->firing_search_detailed_segments
			        [workspace->firing_search_detailed_index];
			int sample;

			if (workspace->firing_search_detailed_sample >= 33) {
				workspace->firing_search_detailed_index++;
				workspace->firing_search_detailed_sample = 0;
				continue;
			}
			if (guidebot_certifier_budget_exhausted(budget, *tick_work))
				return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
			sample = workspace->firing_search_detailed_sample++;
			(*tick_work)++;
			if (!guidebot_detailed_firing_sample(
			        view, candidate_segment, sample, candidate_pos))
				continue;
			if (step->aim_pos_valid &&
			    memcmp(candidate_pos, step->aim_pos, sizeof(candidate_pos)) == 0)
				continue;
			workspace->job_evaluated_firing_positions++;
			if (!shootable(
			        view->user, candidate_segment, candidate_pos,
			        step->wall_num))
				continue;
			incidence = guidebot_shot_incidence_cosine(
			    view, candidate_pos, step->wall_num);
			distance_squared = step->aim_pos_valid
			                       ? guidebot_position_distance_squared(
			                             candidate_pos, step->aim_pos)
			                       : 0.0;
			score = guidebot_shot_score(distance_squared, incidence);
			if (workspace->firing_search_best_segment >= 0 &&
			    score >= workspace->firing_search_best_score)
				continue;
			workspace->firing_search_best_segment = candidate_segment;
			workspace->firing_search_best_path_distance =
			    workspace->physical_distance[candidate_segment];
			workspace->firing_search_best_score = score;
			workspace->firing_search_best_incidence = incidence;
			workspace->firing_search_best_quality =
			    quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED &&
			            incidence < GUIDEBOT_STEEP_SHOT_COSINE
			        ? LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP
			        : quality;
			memcpy(
			    workspace->firing_search_best_position, candidate_pos,
			    sizeof(workspace->firing_search_best_position));
			if (incidence >= GUIDEBOT_STEEP_SHOT_COSINE) {
				workspace->firing_search_detailed_index =
				    workspace->firing_search_detailed_count;
				break;
			}
		}
		if (detailed_pass &&
		    workspace->firing_search_best_segment >= 0)
			break;
		while (!detailed_pass &&
		       workspace->firing_search_segment < view->num_segments) {
			long double distance_squared;
			long double score;
			int candidate_pos[3];
			int candidate_segment;
			int incidence;
			int segment;

			if (guidebot_certifier_budget_exhausted(budget, *tick_work))
				return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
			segment = workspace->firing_search_segment++;

			if (segment < 0) {
				candidate_segment = original_segment;
				memcpy(candidate_pos, firing_pos, sizeof(candidate_pos));
			} else {
				candidate_segment = segment;
				if (!view->segment_center ||
				    !view->segment_center(
				        view->user, candidate_segment, candidate_pos))
					continue;
			}
			if (!guidebot_valid_segment(view, candidate_segment) ||
			    !workspace->reachable[candidate_segment])
				continue;
			if (step->aim_pos_valid &&
			    memcmp(candidate_pos, step->aim_pos, sizeof(candidate_pos)) == 0)
				continue;
			workspace->job_evaluated_firing_positions++;
			(*tick_work)++;
			if (!shootable(
			        view->user, candidate_segment, candidate_pos,
			        step->wall_num))
				continue;
			incidence = guidebot_shot_incidence_cosine(
			    view, candidate_pos, step->wall_num);
			distance_squared = step->aim_pos_valid
			                       ? guidebot_position_distance_squared(
			                             candidate_pos, step->aim_pos)
			                       : 0.0;
			score = guidebot_shot_score(distance_squared, incidence);
			if (workspace->firing_search_best_segment >= 0 &&
			    (score > workspace->firing_search_best_score ||
			     (score == workspace->firing_search_best_score &&
			      (workspace->physical_distance[candidate_segment] >
			           workspace->firing_search_best_path_distance ||
			       (workspace->physical_distance[candidate_segment] ==
			            workspace->firing_search_best_path_distance &&
			        candidate_segment >=
			            workspace->firing_search_best_segment)))))
				continue;
			workspace->firing_search_best_segment = candidate_segment;
			workspace->firing_search_best_path_distance =
			    workspace->physical_distance[candidate_segment];
			workspace->firing_search_best_score = score;
			workspace->firing_search_best_incidence = incidence;
			workspace->firing_search_best_quality =
			    quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED &&
			            incidence < GUIDEBOT_STEEP_SHOT_COSINE
			        ? LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP
			        : quality;
			memcpy(
			    workspace->firing_search_best_position, candidate_pos,
			    sizeof(workspace->firing_search_best_position));
		}
		if (workspace->firing_search_best_segment >= 0)
			break;
		workspace->firing_search_pass++;
		workspace->firing_search_segment = -1;
		workspace->firing_search_detailed_index = 0;
		workspace->firing_search_detailed_sample = 0;
	}
	if (workspace->firing_search_best_segment < 0) {
		int (*shootable)(void *, int, const int[3], int) =
		    view->wall_shootable_from_position;
		int frontier_result;
		int frontier;

		frontier_result = guidebot_firing_frontier_budgeted(
		    view, original_segment, step->wall_num, workspace, budget,
		    tick_work);
		if (frontier_result == GUIDEBOT_ROUTE_CERTIFIER_PENDING)
			return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
		frontier = frontier_result == GUIDEBOT_ROUTE_CERTIFIER_VALID
		               ? workspace->firing_frontier_best_segment
		               : -1;

		if (guidebot_valid_segment(view, frontier) &&
		    view->segment_center &&
		    view->segment_center(
		        view->user, frontier,
		        workspace->firing_search_best_position) &&
		    (!step->aim_pos_valid ||
		     memcmp(
		         workspace->firing_search_best_position, step->aim_pos,
		         sizeof(workspace->firing_search_best_position)) != 0)) {
			workspace->firing_search_best_segment = frontier;
			workspace->firing_search_best_path_distance =
			    workspace->physical_distance[frontier];
			workspace->firing_search_best_quality =
			    LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE;
			workspace->firing_search_best_incidence =
			    LEVEL_METADATA_SHOT_COSINE_ONE;
		}

		if (workspace->firing_search_best_segment < 0) {
			workspace->firing_search_best_quality =
			    LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
		}
		if (workspace->firing_search_best_segment < 0 &&
		    step->aim_pos_valid &&
		    memcmp(firing_pos, step->aim_pos, sizeof(firing_pos)) == 0)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		if (workspace->firing_search_best_segment < 0 &&
		    !shootable(
		        view->user, original_segment, firing_pos, step->wall_num)) {
			if (step->switch_shot_quality !=
			        LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE ||
			    !view->wall_potentially_shootable_from_position)
				return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
			shootable = view->wall_potentially_shootable_from_position;
			if (!shootable(
			        view->user, original_segment, firing_pos,
			        step->wall_num))
				return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
			workspace->firing_search_best_quality =
			    LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE;
		}
		if (workspace->firing_search_best_segment < 0) {
			workspace->firing_search_best_segment = original_segment;
			workspace->firing_search_best_incidence =
			    guidebot_shot_incidence_cosine(
			        view, firing_pos, step->wall_num);
			if (workspace->firing_search_best_quality ==
			        LEVEL_METADATA_SWITCH_SHOT_CONFIRMED &&
			    workspace->firing_search_best_incidence <
			        GUIDEBOT_STEEP_SHOT_COSINE)
				workspace->firing_search_best_quality =
				    LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP;
			memcpy(
			    workspace->firing_search_best_position, firing_pos,
			    sizeof(workspace->firing_search_best_position));
		}
	}
	step->seg = workspace->firing_search_best_segment;
	step->path_terminal_segment = workspace->firing_search_best_segment;
	step->path_segment_count = workspace->firing_search_best_path_distance >= 0
	                               ? workspace->firing_search_best_path_distance + 1
	                               : step->path_segment_count;
	memcpy(
	    step->activation_pos, workspace->firing_search_best_position,
	    sizeof(step->activation_pos));
	step->switch_shot_quality = workspace->firing_search_best_quality;
	step->switch_shot_incidence_cosine =
	    workspace->firing_search_best_incidence;
	workspace->firing_cache_valid = 1;
	workspace->firing_cache_num_segments = view->num_segments;
	workspace->firing_cache_num_walls = view->num_walls;
	workspace->firing_cache_trigger = step->trigger_num;
	workspace->firing_cache_wall = step->wall_num;
	memcpy(
	    workspace->firing_cache_aim, step->aim_pos,
	    sizeof(workspace->firing_cache_aim));
	workspace->firing_cache_segment = workspace->firing_search_best_segment;
	workspace->firing_cache_path_segment_count = step->path_segment_count;
	memcpy(
	    workspace->firing_cache_position,
	    workspace->firing_search_best_position,
	    sizeof(workspace->firing_cache_position));
	workspace->firing_cache_shot_quality =
	    workspace->firing_search_best_quality;
	workspace->firing_cache_incidence_cosine =
	    workspace->firing_search_best_incidence;
	summary->reranked_firing_position =
	    workspace->firing_search_best_segment != original_segment ||
	    memcmp(
	        workspace->firing_search_best_position, firing_pos,
	        sizeof(workspace->firing_search_best_position)) != 0;
	summary->approximate_firing_position =
	    workspace->firing_search_best_quality ==
	    LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE;
	summary->steep_firing_position =
	    workspace->firing_search_best_quality ==
	    LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP;
	summary->evaluated_firing_positions =
	    workspace->job_evaluated_firing_positions;
	workspace->firing_search_active = 0;
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

static int guidebot_step_starts_countdown(
    const level_metadata_route_step *step)
{
	return step &&
	       (step->kind == LEVEL_METADATA_ROUTE_REACTOR ||
	        step->kind == LEVEL_METADATA_ROUTE_BOSS ||
	        step->activation_kind ==
	            LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR ||
	        step->activation_kind ==
	            LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS);
}

typedef struct guidebot_countdown_objective {
	int owner;
	int required;
} guidebot_countdown_objective;

static void guidebot_find_countdown_objective(void *context, int owner)
{
	guidebot_countdown_objective *objective = (guidebot_countdown_objective *) context;
	if (objective->owner == owner)
		objective->required = 1;
}

static void guidebot_confirm_escape_switch_shot(
    const level_metadata_scan_view *view,
    level_metadata_route_step *step)
{
	if (step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ||
	    step->switch_shot_quality != LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE ||
	    !step->activation_pos_valid || !guidebot_valid_segment(view, step->seg) ||
	    step->wall_num < 0 || step->wall_num >= view->num_walls ||
	    !view->wall_shootable_from_position ||
	    !view->wall_shootable_from_position(view->user, step->seg, step->activation_pos, step->wall_num))
		return;
	step->switch_shot_incidence_cosine = guidebot_shot_incidence_cosine(
	    view, step->activation_pos, step->wall_num);
	step->switch_shot_quality = step->switch_shot_incidence_cosine < GUIDEBOT_STEEP_SHOT_COSINE
	                                ? LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP
	                                : LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
}

/* A countdown door may seal the corridor several rooms before the exit.
 * Ignore every other obstacle when checking for a way around it. */
static int guidebot_locked_countdown_door(const level_metadata_scan_view *view, int room, int side, int next)
{
	const int wall = view->wall_num(view->user, room, side);
	if (wall < 0 || wall >= view->num_walls ||
	    view->wall_type(view->user, wall) != view->wall_type_door ||
	    !(view->wall_flags(view->user, wall) & view->wall_flag_door_locked) ||
	    view->side_is_flyable(view->user, room, side) ||
	    (view->wall_is_opening && view->wall_is_opening(view->user, wall)))
		return 0;
	const int back = view->reverse_side(view->user, room, next);
	if (back < 0 || back >= LEVEL_METADATA_MAX_SIDES ||
	    (view->triggered_side_opener_count &&
	     (view->triggered_side_opener_count(view->user, room, side) ||
	      view->triggered_side_opener_count(view->user, next, back))))
		return 0;
	return view->side_is_control_center_link(view->user, room, side) ||
	       view->side_is_control_center_link(view->user, next, back);
}

enum guidebot_countdown_path { GUIDEBOT_CHECK_BYPASS,
	                           GUIDEBOT_APPROACH_OBJECTIVE,
	                           GUIDEBOT_LEAVE_OBJECTIVE };

static int guidebot_countdown_path_exists(
    const level_metadata_scan_view *view, int start, int target, enum guidebot_countdown_path mode)
{
	int queue[LEVEL_METADATA_MAX_SEGMENTS], head = 0, tail = 0;
	unsigned char seen[LEVEL_METADATA_MAX_SEGMENTS];
	memset(seen, 0, view->num_segments);
	queue[tail++] = start;
	seen[start] = 1;
	while (head < tail) {
		const int room = queue[head++];
		if (room == target)
			return 1;
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			const int next = view->segment_child(view->user, room, side);
			if (mode == GUIDEBOT_CHECK_BYPASS && view->side_has_exit_trigger &&
			    view->side_has_exit_trigger(view->user, room, side))
				return 1;
			if (!guidebot_valid_segment(view, next) || seen[next])
				continue;
			if (mode == GUIDEBOT_CHECK_BYPASS) {
				if (guidebot_locked_countdown_door(view, room, side, next))
					continue;
			} else if (!guidebot_route_side_passable(view, room, side, 1, mode == GUIDEBOT_LEAVE_OBJECTIVE, 1, 1))
				continue;
			seen[next] = 1;
			queue[tail++] = next;
		}
	}
	return 0;
}

static int guidebot_exit_behind_countdown_door(
    const level_metadata_scan_view *view, int objective, int destination)
{
	/* A transport can cross disconnected components. A graph cut alone
	 * cannot establish a prerequisite in that case. */
	return !view->side_entry_rule && view->segment_child && view->reverse_side &&
	       view->wall_type && view->wall_num && view->wall_flags && view->side_is_flyable &&
	       view->side_is_control_center_link && view->num_segments <= LEVEL_METADATA_MAX_SEGMENTS &&
	       guidebot_valid_segment(view, view->start_segment) &&
	       guidebot_valid_segment(view, objective) && guidebot_valid_segment(view, destination) &&
	       !guidebot_countdown_path_exists(view, view->start_segment, destination, GUIDEBOT_CHECK_BYPASS) &&
	       guidebot_countdown_path_exists(view, view->start_segment, objective, GUIDEBOT_APPROACH_OBJECTIVE) &&
	       guidebot_countdown_path_exists(view, objective, destination, GUIDEBOT_LEAVE_OBJECTIVE);
}

/* Opening a self-closing hidden door now does not clear it for
 * the escape. Only defer it when it is the last approach to a
 * locked exit operated by the reactor, and no other action intervenes. */
static int guidebot_reactor_before_escape_door(const level_metadata_scan_view *view,
                                               const level_metadata_state *state,
                                               int index, const level_metadata_route_step *door,
                                               int room, level_metadata_route_step *reactor)
{
	if (door->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR ||
	    index + 2 != state->route_step_count || view->side_entry_rule ||
	    !view->wall_num || !view->wall_type || !view->wall_flags || !view->wall_keys ||
	    !view->wall_trigger || !view->wall_clip_flags || !view->segment_child || !view->reverse_side ||
	    !view->side_is_control_center_link || !view->side_is_flyable)
		return 0;
	const int wall = door->wall_num;
	if (!guidebot_valid_segment(view, door->seg) || door->side < 0 || door->side >= LEVEL_METADATA_MAX_SIDES ||
	    wall < 0 || wall >= view->num_walls || view->wall_num(view->user, door->seg, door->side) != wall ||
	    view->wall_type(view->user, wall) != view->wall_type_door ||
	    view->wall_keys(view->user, wall) != view->wall_key_none || view->wall_trigger(view->user, wall) >= 0 ||
	    !(view->wall_clip_flags(view->user, wall) & view->wall_clip_hidden))
		return 0;
	const int flags = view->wall_flags(view->user, wall);
	if (!(flags & view->wall_flag_door_auto) ||
	    (flags & (view->wall_flag_door_locked | view->wall_flag_door_opened | view->wall_flag_buddy_proof)))
		return 0;
	const level_metadata_route_step *exit = &state->route_steps[index + 1];
	if (exit->kind != LEVEL_METADATA_ROUTE_EXIT || exit->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT ||
	    !guidebot_valid_segment(view, exit->seg) || exit->side < 0 || exit->side >= LEVEL_METADATA_MAX_SIDES)
		return 0;
	const int next = view->segment_child(view->user, exit->seg, exit->side);
	if (!guidebot_valid_segment(view, next) || !guidebot_locked_countdown_door(view, exit->seg, exit->side, next))
		return 0;

	/* Revalidate the firing position and both legs with the current
	 * inventory. Keep the prepared route immutable. */
	*reactor = state->route_steps[index - 1];
	if (reactor->kind != LEVEL_METADATA_ROUTE_REACTOR ||
	    reactor->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR ||
	    room != reactor->path_terminal_segment || !reactor->activation_pos_valid || !reactor->aim_pos_valid ||
	    !view->reactor_shot_in_room || !guidebot_resolve_primary_object(view, reactor) ||
	    reactor->seg != state->route_steps[index - 1].seg || view->num_segments > LEVEL_METADATA_MAX_SEGMENTS ||
	    !guidebot_valid_segment(view, view->start_segment))
		return 0;
	return guidebot_countdown_path_exists(view, view->start_segment, room, GUIDEBOT_APPROACH_OBJECTIVE) &&
	       guidebot_countdown_path_exists(view, room, door->seg, GUIDEBOT_LEAVE_OBJECTIVE) &&
	       view->reactor_shot_in_room(view->user, room, reactor->key_carrier_objnum,
	                                  reactor->activation_pos, reactor->aim_pos);
}

static int guidebot_countdown_prerequisite_for_escape(
    const level_metadata_scan_view *view,
    const level_metadata_state *state,
    const route_planner_plan_summary *live_plan,
    int escape_index,
    const level_metadata_route_step *escape_step,
    level_metadata_route_step *prerequisite)
{
	if (!live_plan || state->route_status != LEVEL_METADATA_ROUTE_OK ||
	    live_plan->first_pending_step < 0 || live_plan->first_pending_step >= escape_index ||
	    live_plan->first_pending_path_segment_count <= 0 ||
	    !guidebot_valid_segment(view, live_plan->first_pending_path_terminal_segment) ||
	    view->initial_control_center_destroyed)
		return 0;
	if (escape_step->kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR && escape_index == live_plan->first_pending_step + 1)
		return guidebot_reactor_before_escape_door(view, state, escape_index, escape_step,
		                                           live_plan->first_pending_path_terminal_segment, prerequisite);
	const int unconfirmed_switch = escape_step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	                               escape_step->switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE &&
	                               !escape_step->requires_guided_missile;
	const int gate_robot = escape_step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT;
	const int exit = escape_step->kind == LEVEL_METADATA_ROUTE_EXIT;
	const int blocked_exit = exit &&
	                         guidebot_valid_segment(view, escape_step->seg) && escape_step->side >= 0 &&
	                         escape_step->side < LEVEL_METADATA_MAX_SIDES && view->side_is_control_center_link &&
	                         view->side_is_flyable &&
	                         view->side_is_control_center_link(view->user, escape_step->seg, escape_step->side) &&
	                         !view->side_is_flyable(view->user, escape_step->seg, escape_step->side);
	/* A key along the escape path can itself be behind the countdown door. */
	const int pickup = escape_step->kind == LEVEL_METADATA_ROUTE_KEY &&
	                   escape_step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY &&
	                   escape_index == live_plan->first_pending_step + 1;
	if (!unconfirmed_switch && !exit && !gate_robot && !pickup)
		return 0;
	*prerequisite = state->route_steps[live_plan->first_pending_step];
	if (!guidebot_step_starts_countdown(prerequisite) ||
	    !guidebot_resolve_primary_object(view, prerequisite) ||
	    prerequisite->seg != state->route_steps[live_plan->first_pending_step].seg)
		return 0;

	int remaining = 0;
	if (prerequisite->kind == LEVEL_METADATA_ROUTE_BOSS) {
		if (!view->visit_level_objectives)
			return 0;
		guidebot_countdown_objective boss = { prerequisite->key_carrier_objnum, 0 };
		remaining = view->visit_level_objectives(view->user, guidebot_find_countdown_objective, &boss);
		if (!boss.required)
			return 0;
		if (exit && guidebot_has_closed_removal_gate(view, prerequisite->key_carrier_objnum, NULL))
			return 1;
	}
	/* This boss cannot start the countdown while another authored objective remains. */
	if (blocked_exit || ((unconfirmed_switch || gate_robot) && remaining > 1))
		return 1;
	if ((!exit && !pickup) || prerequisite->kind != LEVEL_METADATA_ROUTE_REACTOR)
		return 0;
	if (guidebot_exit_behind_countdown_door(view, prerequisite->seg, escape_step->seg))
		return 1;

	/* A grate may keep the reactor room sealed even during the countdown.
	 * Check both paths from the planned firing room. A live shot must
	 * still hit this reactor with the pilot's available laser energy. */
	const int room = live_plan->first_pending_path_terminal_segment;
	if (!exit || room == prerequisite->seg || room != prerequisite->path_terminal_segment ||
	    prerequisite->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR ||
	    !prerequisite->activation_pos_valid || !prerequisite->aim_pos_valid ||
	    !view->reactor_shot_in_room || !guidebot_exit_behind_countdown_door(view, room, escape_step->seg))
		return 0;
	return view->reactor_shot_in_room(view->user, room, prerequisite->key_carrier_objnum,
	                                  prerequisite->activation_pos, prerequisite->aim_pos);
}

int guidebot_route_select_exit_step_current_state(
    const level_metadata_scan_view *view,
    const level_metadata_state *state,
    const route_planner_plan_summary *live_plan,
    level_metadata_route_step *selected_step,
    int *selected_index,
    int *selected_segment)
{
	int step;

	if (selected_index)
		*selected_index = -1;
	if (selected_segment)
		*selected_segment = -1;
	if (!view || !state || !selected_step || state->route_step_count < 0 ||
	    state->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS)
		return 0;
	for (step = 0; step < state->route_step_count; ++step) {
		level_metadata_route_step candidate = state->route_steps[step];
		int index = step;
		int target_segment;

		if (candidate.kind == LEVEL_METADATA_ROUTE_START ||
		    !guidebot_planned_step_required(view, state, step))
			continue;
		if (candidate.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT &&
		    view->transport_has_arrived && view->transport_has_arrived(view, candidate.seg, candidate.side, candidate.trigger_num))
			continue;
		if (guidebot_step_starts_countdown(&candidate))
			continue;
		if (!guidebot_step_usable(view, &candidate))
			return 0;
		target_segment = guidebot_step_target_segment(view, &candidate);
		if (!guidebot_valid_segment(view, target_segment))
			return 0;
		/* A required boss may appear as a key carrier. After resolving any
		 * dropped key, apply the same countdown check as for a partial boss. */
		if (state->route_status == LEVEL_METADATA_ROUTE_PARTIAL && !view->initial_control_center_destroyed &&
		    candidate.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER &&
		    candidate.key_carrier_objnum >= 0 && view->visit_level_objectives) {
			guidebot_countdown_objective carrier = { candidate.key_carrier_objnum, 0 };
			const int remaining = view->visit_level_objectives(view->user, guidebot_find_countdown_objective, &carrier);
			if (carrier.required && (remaining <= 1 || !view->robot_removal_countdown_seconds ||
			                         view->robot_removal_countdown_seconds(view->user, carrier.owner) > 0))
				return 0;
		}
		guidebot_confirm_escape_switch_shot(view, &candidate);
		/* A confirmed escape action still takes precedence. */
		if (guidebot_countdown_prerequisite_for_escape(
		        view, state, live_plan, step, &candidate, selected_step)) {
			candidate = *selected_step;
			index = live_plan->first_pending_step;
			target_segment = live_plan->first_pending_path_terminal_segment;
		}
		*selected_step = candidate;
		if (selected_index)
			*selected_index = index;
		if (selected_segment)
			*selected_segment = target_segment;
		return 1;
	}

	/* A partial exit plan can end with several required bosses and no escape
	 * step to select. The native objective count establishes whether defeating
	 * the reachable pending boss can start the final countdown. */
	if (live_plan && state->route_status == LEVEL_METADATA_ROUTE_PARTIAL &&
	    !view->initial_control_center_destroyed && view->visit_level_objectives && view->robot_removal_countdown_seconds &&
	    live_plan->first_pending_step >= 0 && live_plan->first_pending_step < state->route_step_count &&
	    live_plan->first_pending_path_segment_count > 0 &&
	    guidebot_valid_segment(view, live_plan->first_pending_path_terminal_segment)) {
		const int pending = live_plan->first_pending_step;
		level_metadata_route_step boss = state->route_steps[pending];
		guidebot_countdown_objective owner = { boss.key_carrier_objnum, 0 };
		if (boss.kind == LEVEL_METADATA_ROUTE_BOSS && guidebot_resolve_primary_object(view, &boss) &&
		    boss.key_carrier_objnum == owner.owner && boss.seg == state->route_steps[pending].seg &&
		    boss.seg == live_plan->first_pending_path_terminal_segment &&
		    view->robot_removal_countdown_seconds(view->user, owner.owner) <= 0 &&
		    view->visit_level_objectives(view->user, guidebot_find_countdown_objective, &owner) > 1 && owner.required) {
			*selected_step = boss;
			if (selected_index)
				*selected_index = pending;
			if (selected_segment)
				*selected_segment = boss.seg;
			return 1;
		}
	}

	return 0;
}

static int guidebot_build_hidden_door_reachability(
    const level_metadata_scan_view *view,
    guidebot_route_certifier_workspace *workspace,
    int target,
    int blocked_wall)
{
	guidebot_route_certifier_summary summary = { 0 };
	unsigned int work = 0;
	if (!guidebot_valid_segment(view, target))
		return 0;
	guidebot_route_certifier_reset_job(workspace);
	const int result = guidebot_build_reachability(view, workspace, &summary, NULL, &work, target, blocked_wall);
	guidebot_route_certifier_reset_job(workspace);
	return result == GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

static int guidebot_reaches_past_hidden_door(
    const level_metadata_scan_view *view,
    guidebot_route_certifier_workspace *workspace,
    int target,
    int blocked_wall)
{
	return guidebot_build_hidden_door_reachability(view, workspace, target, blocked_wall) && workspace->reachable[target]
	           ? workspace->physical_distance[target] + 1
	           : 0;
}

static int guidebot_exit_face_valid(
    const level_metadata_scan_view *view,
    const level_metadata_route_step *step)
{
	return guidebot_valid_segment(view, step->seg) && step->side >= 0 &&
	       step->side < LEVEL_METADATA_MAX_SIDES && view->side_is_flyable;
}

static int guidebot_exit_face_reactor_linked(
    const level_metadata_scan_view *view,
    const level_metadata_route_step *step)
{
	return view->side_is_control_center_link && view->side_is_control_center_link(view->user, step->seg, step->side);
}

static int guidebot_reactor_approach_preserves_exit(
    const level_metadata_scan_view *view,
    const level_metadata_state *state,
    guidebot_route_certifier_workspace *workspace,
    const level_metadata_route_step *reactor,
    int reactor_index,
    int blocked_wall)
{
	guidebot_countdown_objective owner = { reactor->key_carrier_objnum, 0 };
	if (!view->visit_level_objectives ||
	    view->visit_level_objectives(view->user, guidebot_find_countdown_objective, &owner) != 1 || !owner.required)
		return 0;
	for (int index = reactor_index + 1; index < state->route_step_count; ++index) {
		const level_metadata_route_step *exit = &state->route_steps[index];
		if (!level_metadata_route_step_required_by_world_state(view, exit))
			continue;
		if (exit->kind != LEVEL_METADATA_ROUTE_EXIT || !guidebot_exit_face_valid(view, exit) ||
		    !guidebot_exit_face_reactor_linked(view, exit))
			return 0;
		level_metadata_scan_view from_reactor = *view;
		from_reactor.start_segment = reactor->seg;
		return guidebot_reaches_past_hidden_door(&from_reactor, workspace, exit->seg, blocked_wall) > 0;
	}
	return 0;
}

static int guidebot_vulcan_exit_suffix_start(
    const level_metadata_scan_view *view,
    const level_metadata_state *state,
    int hidden_index)
{
	for (int index = hidden_index + 1; index + 1 < state->route_step_count; ++index) {
		const level_metadata_route_step *shot = &state->route_steps[index];
		const level_metadata_route_step *exit = &state->route_steps[index + 1];
		if (shot->kind != LEVEL_METADATA_ROUTE_BLASTABLE_WALL || !shot->requires_vulcan ||
		    exit->kind != LEVEL_METADATA_ROUTE_EXIT || shot->wall_num != exit->wall_num ||
		    shot->seg != exit->seg || shot->side != exit->side ||
		    !guidebot_exit_face_valid(view, exit) || !guidebot_exit_face_reactor_linked(view, exit))
			continue;
		if (view->vulcan_ammo > 0)
			return index;
		for (int checkpoint = index - 1; checkpoint > hidden_index; --checkpoint) {
			const level_metadata_route_step *previous = &state->route_steps[checkpoint];
			if (previous->kind == LEVEL_METADATA_ROUTE_KEY &&
			    !level_metadata_route_step_required_by_world_state(view, previous))
				return checkpoint + 1;
		}
	}
	return -1;
}

static int guidebot_single_use_wall_switch_complete(
    const level_metadata_scan_view *view, const level_metadata_route_step *step)
{
	const int trigger = step->trigger_num;
	if (trigger < 0 || trigger >= view->num_triggers || !view->trigger_flags ||
	    !view->trigger_type || !view->trigger_link_count || !view->trigger_link_segment ||
	    !view->trigger_link_side || !view->wall_num || !view->wall_type ||
	    !(view->trigger_flags(view->user, trigger) & view->trigger_flag_disabled) ||
	    level_metadata_trigger_effect_type(view, trigger) != view->trigger_type_open_wall)
		return 0;
	const int count = view->trigger_link_count(view->user, trigger);
	if (count <= 0 || count > LEVEL_METADATA_MAX_ROUTE_LINKS)
		return 0;
	for (int link = 0; link < count; ++link) {
		const int segment = view->trigger_link_segment(view->user, trigger, link);
		const int side = view->trigger_link_side(view->user, trigger, link);
		if (!guidebot_valid_segment(view, segment) || side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
			return 0;
		const int wall = view->wall_num(view->user, segment, side);
		if (wall < 0 || wall >= view->num_walls || view->wall_type(view->user, wall) != view->wall_type_open)
			return 0;
	}
	return 1;
}

int guidebot_route_progress_beyond_remote_door(
    const level_metadata_scan_view *view, const level_metadata_state *state, int index,
    guidebot_route_certifier_workspace *workspace, level_metadata_route_step *step)
{
	if (!view || !state || !workspace || !step || index < 0 ||
	    index + 1 >= state->route_step_count || state->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS ||
	    view->num_segments > LEVEL_METADATA_MAX_SEGMENTS || !view->wall_segment ||
	    step->kind != LEVEL_METADATA_ROUTE_HIDDEN_DOOR || !step->activation_pos_valid ||
	    !step->aim_pos_valid || step->wall_num < 0 || step->wall_num >= view->num_walls ||
	    !guidebot_valid_segment(view, step->seg) ||
	    view->wall_segment(view->user, step->wall_num) == step->seg)
		return 0;
	const level_metadata_route_step *key = &state->route_steps[index + 1];
	if (key->kind != LEVEL_METADATA_ROUTE_KEY || key->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY)
		return 0;
	int offset = 1;
	level_metadata_route_step next = *key;
	if (!level_metadata_route_step_required_by_world_state(view, key)) {
		if (index + 2 >= state->route_step_count)
			return 0;
		next = state->route_steps[index + 2];
		if (next.kind != LEVEL_METADATA_ROUTE_TRIGGER ||
		    next.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ||
		    !next.activation_pos_valid || !next.aim_pos_valid || next.requires_guided_missile)
			return 0;
		offset = 2;
		if (guidebot_single_use_wall_switch_complete(view, &next)) {
			if (index + 3 >= state->route_step_count)
				return 0;
			next = state->route_steps[index + 3];
			if (next.kind != LEVEL_METADATA_ROUTE_KEY ||
			    next.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY)
				return 0;
			offset = 3;
		}
		if (!level_metadata_route_step_required_by_world_state(view, &next))
			return 0;
	}
	if (!guidebot_step_usable(view, &next))
		return 0;
	/* A remote door may close behind the ship. Keep its original firing
	 * order if that stance is still accessible with the door blocked. */
	if (!guidebot_build_hidden_door_reachability(view, workspace, step->seg, step->wall_num) ||
	    workspace->reachable[step->seg])
		return 0;
	/* A valid search that missed the stance exhausted the reachable
	 * component. Its distances already cover every possible next step. */
	const int target = guidebot_step_target_segment(view, &next);
	if (!guidebot_valid_segment(view, target) || !workspace->reachable[target])
		return 0;
	next.path_terminal_segment = target;
	next.path_segment_count = workspace->physical_distance[target] + 1;
	*step = next;
	return offset;
}

int guidebot_route_find_progress_past_hidden_door(
    const level_metadata_scan_view *view,
    const level_metadata_state *state,
    int hidden_index,
    int require_key_checkpoint,
    guidebot_route_certifier_workspace *workspace,
    level_metadata_route_step *selected_step,
    int *selected_index,
    int *selected_segment)
{
	if (!view || !state || !workspace || !selected_step ||
	    view->num_segments > LEVEL_METADATA_MAX_SEGMENTS ||
	    state->route_status != LEVEL_METADATA_ROUTE_OK ||
	    state->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS ||
	    hidden_index < 0 || hidden_index >= state->route_step_count)
		return 0;

	const level_metadata_route_step *hidden = &state->route_steps[hidden_index];
	if (hidden->kind != LEVEL_METADATA_ROUTE_HIDDEN_DOOR ||
	    hidden->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR ||
	    hidden->requires_guided_missile || hidden->wall_num < 0 ||
	    hidden->wall_num >= view->num_walls || !view->wall_segment)
		return 0;
	int start = hidden_index + 1;
	if (require_key_checkpoint) {
		for (int checkpoint = state->route_step_count - 1; checkpoint > hidden_index; --checkpoint) {
			const level_metadata_route_step *step = &state->route_steps[checkpoint];
			if (step->kind == LEVEL_METADATA_ROUTE_KEY &&
			    !level_metadata_route_step_required_by_world_state(view, step)) {
				start = checkpoint + 1;
				break;
			}
		}
		if (start == hidden_index + 1)
			return 0;
	}
	const int vulcan_start = require_key_checkpoint ? -1 : guidebot_vulcan_exit_suffix_start(view, state, hidden_index);
	const int door_segment = view->wall_segment(view->user, hidden->wall_num);
	if (!guidebot_valid_segment(view, door_segment) || (vulcan_start < 0 && hidden->seg != door_segment))
		return 0;

	for (int index = vulcan_start >= 0 ? vulcan_start : start; index < state->route_step_count; ++index) {
		level_metadata_route_step candidate = state->route_steps[index];
		const int choice = require_key_checkpoint || vulcan_start >= 0 || (view->initial_control_center_destroyed ? candidate.kind == LEVEL_METADATA_ROUTE_EXIT : candidate.kind == LEVEL_METADATA_ROUTE_KEY || candidate.kind == LEVEL_METADATA_ROUTE_REACTOR);
		if (!choice || !guidebot_planned_step_required(view, state, index))
			continue;
		if (!guidebot_step_usable(view, &candidate)) {
			if (require_key_checkpoint)
				return 0;
			continue;
		}
		if (vulcan_start >= 0 && candidate.requires_vulcan) {
			const int needed = view->blastable_vulcan_ammo ? view->blastable_vulcan_ammo(view->user, candidate.wall_num) : 0;
			if (needed <= 0 || view->vulcan_ammo < needed)
				return 0;
		}
		guidebot_step_target_segment(view, &candidate);
		if (!guidebot_valid_segment(view, candidate.seg))
			return 0;
		if (candidate.kind == LEVEL_METADATA_ROUTE_EXIT) {
			if (!guidebot_exit_face_valid(view, &candidate))
				return 0;
			const int opening = guidebot_exit_face_reactor_linked(view, &candidate) &&
			                    candidate.wall_num >= 0 && candidate.wall_num < view->num_walls &&
			                    view->wall_is_opening && view->wall_is_opening(view->user, candidate.wall_num);
			if (!opening && !view->side_is_flyable(view->user, candidate.seg, candidate.side))
				return 0;
		}
		if (candidate.kind == LEVEL_METADATA_ROUTE_REACTOR &&
		    !guidebot_reactor_approach_preserves_exit(view, state, workspace, &candidate, index, hidden->wall_num))
			return 0;
		const int distance = guidebot_reaches_past_hidden_door(view, workspace, candidate.seg, hidden->wall_num);
		if (!distance)
			return 0;
		candidate.path_terminal_segment = candidate.seg;
		candidate.path_segment_count = distance;
		*selected_step = candidate;
		if (selected_index)
			*selected_index = index;
		if (selected_segment)
			*selected_segment = candidate.seg;
		return 1;
	}
	return 0;
}

static int guidebot_later_required_target_reachable(
    const level_metadata_scan_view *view,
    level_metadata_state *state,
    const guidebot_route_certifier_workspace *workspace,
    int current_step)
{
	int step;

	for (step = current_step + 1; step < state->route_step_count; ++step) {
		level_metadata_route_step *candidate = &state->route_steps[step];
		int target_segment;

		if (candidate->kind == LEVEL_METADATA_ROUTE_START ||
		    !guidebot_planned_step_required(view, state, step) ||
		    !guidebot_step_usable(view, candidate))
			continue;
		target_segment = guidebot_step_target_segment(view, candidate);
		if (guidebot_valid_segment(view, target_segment) &&
		    workspace->reachable[target_segment])
			return 1;
	}
	return 0;
}

int guidebot_route_certify_current_state_budgeted(
    const level_metadata_scan_view *view,
    const level_metadata_state *prepared_state,
    const route_planner_plan_summary *prepared_plan,
    guidebot_route_certifier_workspace *workspace,
    level_metadata_state *live_state,
    route_planner_plan_summary *live_plan,
    guidebot_route_validity_certificate *certificate,
    guidebot_route_certifier_summary *certifier_summary,
    const guidebot_route_certifier_budget *budget)
{
	guidebot_route_certifier_summary local_summary;
	unsigned int tick_work = 0;
	int selected = -1;
	int selected_segment = -1;
	int requires_control_center = 0;
	int step;

	if (!view || !prepared_state || !prepared_plan || !workspace ||
	    !live_state || !live_plan || !certificate)
		return 0;
	memset(&local_summary, 0, sizeof(local_summary));
	local_summary.selected_step = -1;
	local_summary.selected_segment = -1;
	local_summary.blocking_step = -1;
	local_summary.blocking_segment = -1;
	memset(certificate, 0, sizeof(*certificate));
	certificate->status = GUIDEBOT_ROUTE_CERTIFICATE_INVALID;
	certificate->source_trigger = -1;
	certificate->source_wall = -1;
	certificate->source_object = -1;
	certificate->frontier_segment = -1;
	if (prepared_state->route_step_count < 0 ||
	    prepared_state->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS) {
		guidebot_route_certifier_reset_job(workspace);
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	}
	{
		const int reachability = guidebot_build_reachability(
		    view, workspace, &local_summary, budget, &tick_work, -1, -1);

		if (reachability == GUIDEBOT_ROUTE_CERTIFIER_PENDING) {
			local_summary.visited_segments =
			    workspace->job_visited_segments;
			local_summary.evaluated_edges =
			    workspace->job_evaluated_edges;
			if (certifier_summary)
				*certifier_summary = local_summary;
			return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
		}
		if (reachability != GUIDEBOT_ROUTE_CERTIFIER_VALID) {
			guidebot_route_certifier_reset_job(workspace);
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		}
	}
	*live_state = *prepared_state;
	*live_plan = *prepared_plan;
	live_plan->first_pending_step = -1;
	live_plan->first_pending_path_segment_count = 0;
	live_plan->first_pending_path_terminal_segment = -1;
	live_plan->partial_frontier_segment = -1;
	for (step = 0; step < live_state->route_step_count; ++step) {
		if (live_state->route_steps[step].kind == LEVEL_METADATA_ROUTE_REACTOR ||
		    live_state->route_steps[step].kind == LEVEL_METADATA_ROUTE_BOSS)
			requires_control_center = 1;
		if (step < 64 &&
		    guidebot_planned_step_required(view, live_state, step))
			local_summary.required_steps_low |= 1ULL << step;
	}
	for (step = 0; step < live_state->route_step_count; ++step) {
		level_metadata_route_step *candidate = &live_state->route_steps[step];
		int target_segment;

		if (candidate->kind == LEVEL_METADATA_ROUTE_START)
			continue;
		if (!guidebot_planned_step_required(view, live_state, step))
			continue;
		local_summary.evaluated_actions++;
		/* An auto-closing hidden door behind the current start must not pull the
		 * route backward when a later required objective is already reachable. */
		if (candidate->kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR &&
		    guidebot_later_required_target_reachable(
		        view, live_state, workspace, step))
			continue;
		if (candidate->kind == LEVEL_METADATA_ROUTE_EXIT &&
		    requires_control_center &&
		    !view->initial_control_center_destroyed) {
			local_summary.rejected_actions++;
			continue;
		}
		if (!guidebot_step_usable(view, candidate)) {
			if (!guidebot_prepare_switch_restorer(
			        view, candidate, &local_summary)) {
				local_summary.rejected_actions++;
				local_summary.blocking_step = step;
				local_summary.blocking_reason =
				    GUIDEBOT_ROUTE_CERTIFIER_REJECTION_INVALID_TARGET;
				break;
			}
		}
		/* A usable, still-required action is an ordering barrier.  If its
		 * prepared target cannot be certified, require a live replan instead
		 * of silently advancing to a later objective. */
		target_segment = guidebot_step_target_segment(view, candidate);
		if (!guidebot_valid_segment(view, target_segment)) {
			local_summary.rejected_actions++;
			local_summary.blocking_step = step;
			local_summary.blocking_reason =
			    GUIDEBOT_ROUTE_CERTIFIER_REJECTION_INVALID_TARGET;
			break;
		}
		{
			const int firing = guidebot_prepare_shoot_switch_position(
			    view, candidate, workspace, &local_summary, budget,
			    &tick_work);

			if (firing == GUIDEBOT_ROUTE_CERTIFIER_PENDING) {
				local_summary.visited_segments =
				    workspace->job_visited_segments;
				local_summary.evaluated_edges =
				    workspace->job_evaluated_edges;
				local_summary.evaluated_firing_positions =
				    workspace->job_evaluated_firing_positions;
				if (certifier_summary)
					*certifier_summary = local_summary;
				return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
			}
			if (firing != GUIDEBOT_ROUTE_CERTIFIER_VALID) {
				local_summary.rejected_actions++;
				local_summary.blocking_step = step;
				local_summary.blocking_segment = target_segment;
				local_summary.blocking_reason =
				    GUIDEBOT_ROUTE_CERTIFIER_REJECTION_INVALID_TARGET;
				break;
			}
		}
		/* A trigger can complete while a firing-position search is yielding.
		 * Do not publish the now-obsolete action and force another job cycle */
		if (!guidebot_planned_step_required(view, live_state, step))
			continue;
		target_segment = guidebot_step_target_segment(view, candidate);
		if (!guidebot_valid_segment(view, target_segment) ||
		    !workspace->reachable[target_segment]) {
			local_summary.rejected_actions++;
			local_summary.blocking_step = step;
			local_summary.blocking_segment = target_segment;
			local_summary.blocking_reason =
			    GUIDEBOT_ROUTE_CERTIFIER_REJECTION_UNREACHABLE_TARGET;
			break;
		}
		selected = step;
		selected_segment = target_segment;
		break;
	}
	if (selected < 0) {
		int incomplete = 0;

		for (step = 0; step < live_state->route_step_count; ++step)
			if (live_state->route_steps[step].kind !=
			        LEVEL_METADATA_ROUTE_START &&
			    guidebot_planned_step_required(view, live_state, step)) {
				incomplete = 1;
				break;
			}
		if (incomplete) {
			if (certifier_summary)
				*certifier_summary = local_summary;
			guidebot_route_certifier_reset_job(workspace);
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		}
		/* Preserve the prepared route status when its prefix is exhausted. */
	} else {
		const level_metadata_route_step *pending =
		    &live_state->route_steps[selected];

		live_plan->first_pending_step = selected;
		live_plan->first_pending_path_segment_count =
		    pending->path_segment_count > 0 ? pending->path_segment_count : 1;
		live_plan->first_pending_path_terminal_segment = selected_segment;
		certificate->source_trigger = pending->trigger_num;
		certificate->source_wall = pending->wall_num;
		certificate->source_object = pending->key_carrier_objnum;
		certificate->frontier_segment = selected_segment;
	}
	certificate->status = GUIDEBOT_ROUTE_CERTIFICATE_VALID;
	local_summary.selected_step = selected;
	local_summary.selected_segment = selected_segment;
	if (certifier_summary)
		*certifier_summary = local_summary;
	guidebot_route_certifier_reset_job(workspace);
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

int guidebot_route_certify_current_state(
    const level_metadata_scan_view *view,
    const level_metadata_state *prepared_state,
    const route_planner_plan_summary *prepared_plan,
    guidebot_route_certifier_workspace *workspace,
    level_metadata_state *live_state,
    route_planner_plan_summary *live_plan,
    guidebot_route_validity_certificate *certificate,
    guidebot_route_certifier_summary *certifier_summary)
{
	guidebot_route_certifier_reset_job(workspace);
	return guidebot_route_certify_current_state_budgeted(
	    view, prepared_state, prepared_plan, workspace, live_state, live_plan,
	    certificate, certifier_summary, NULL);
}
