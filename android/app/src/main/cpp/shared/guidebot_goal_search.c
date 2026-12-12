#include "guidebot_goal_search.h"

#include <stdio.h>
#include <string.h>

enum { ALL_EXITS = (1u << LEVEL_METADATA_MAX_SIDES) - 1 };

enum search_phase {
	SEARCH_IDLE,
	SEARCH_ROOMS,
	SEARCH_KEYS,
	SEARCH_DOORS
};

void guidebot_cancel_goal_search(guidebot_goal_search *search)
{
	search->phase = SEARCH_IDLE;
}

static void begin_search(const level_metadata_scan_view *view, int special, guidebot_goal_search *search)
{
	search->phase = SEARCH_ROOMS;
	search->start = view->start_segment;
	search->keys = view->initial_key_mask;
	search->target_special = special;
	search->num_segments = view->num_segments;
	search->head = search->side = search->door_count = 0;
	search->tail = 1;
	search->key_source_count = search->indexed_keys = 0;
	search->queue[0].room = (unsigned short) search->start;
	search->queue[0].exits = ALL_EXITS;
	search->queue[0].first_key = -1;
	memset(search->seen_exits, 0, view->num_segments);
	search->seen_exits[search->start] = ALL_EXITS;
	memset(search->observed_wall, 0, sizeof(search->observed_wall));
	memset(search->observed_exploration, 0, view->num_segments);
	search->observed_reactor = search->observed_keys = 0;
	search->evaluated_edges = search->examined_objects = search->examined_doors = 0;
	for (int i = 0; i < view->num_segments; ++i)
		search->distance[i] = -1;
	search->distance[search->start] = 0;
	search->first_key[search->start] = -1;
	for (int i = 0; i < 3; ++i)
		search->key_object[i] = -1;
}

static void reach(guidebot_goal_search *search, int from, int to, int first_key, unsigned int exits)
{
	exits &= ~search->seen_exits[to];
	if (!exits)
		return;
	if (search->distance[to] < 0) {
		search->distance[to] = search->distance[from] + 1;
		search->first_key[to] = first_key;
	}
	search->seen_exits[to] |= exits;
	guidebot_room_visit *visit = &search->queue[search->tail++];
	visit->room = (unsigned short) to;
	visit->first_key = (short) first_key;
	visit->exits = (unsigned char) exits;
}

/* Match the planner's entry-dependent geometry. Failing the room-center
 * clearance test does not rule out traversing a bend between two faces.
 * Only the certified exits for this entrance are safe to expand. */
static unsigned int available_exits(const level_metadata_scan_view *view, int from, int side, int to, int reverse)
{
	if (view->side_clearance_radius) {
		const int clearance = view->side_clearance_radius(view->user, from, side);
		const int radius = view->passage_radius > 0 ? view->passage_radius : view->navigator_radius;
		if (clearance > 0 && clearance < radius) {
			if (!view->segment_transit_mask || reverse < 0 || reverse >= LEVEL_METADATA_MAX_SIDES)
				return 0;
			return view->segment_transit_mask(view->user, to, reverse) & ALL_EXITS;
		}
	}
	return ALL_EXITS;
}

/* Ask the same live edge policy with just the missing key. In particular,
 * owning a key never makes a separately locked or restoring door usable. */
static int required_key(const level_metadata_scan_view *view, int from, int side, int to, int reverse)
{
	if (!view->wall_num || !view->wall_keys)
		return -1;
	const int walls[2] = {
		view->wall_num(view->user, from, side),
		reverse >= 0 && reverse < LEVEL_METADATA_MAX_SIDES ? view->wall_num(view->user, to, reverse) : -1
	};
	/* Either face can supply the key requirement. A reverse Buddy-proof
	 * wall can matter even if the approached face has its own wall. */
	int tested = view->initial_key_mask;
	for (int i = 0; i < 2; ++i) {
		if (walls[i] < 0 || walls[i] >= view->num_walls)
			continue;
		const int color = view->wall_keys(view->user, walls[i]);
		int key;
		if (color == view->wall_key_none)
			continue;
		if (color == view->wall_key_blue)
			key = 0;
		else if (color == view->wall_key_red)
			key = 1;
		else if (color == view->wall_key_gold)
			key = 2;
		else
			continue;
		if (tested & (1 << key))
			continue;
		tested |= 1 << key;
		level_metadata_scan_view with_key = *view;
		with_key.initial_key_mask |= 1 << key;
		if (guidebot_route_gate_player_accessible(&with_key, from, side))
			return key;
	}
	return -1;
}

static void watch_wall(const level_metadata_scan_view *view, guidebot_goal_search *search, int room, int side)
{
	if (!view->wall_num || side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
		return;
	const int wall = view->wall_num(view->user, room, side);
	if (wall < 0 || wall >= view->num_walls || wall >= LEVEL_METADATA_MAX_WALLS)
		return;
	search->observed_wall[wall] = 1;
	if (view->side_is_control_center_link && view->side_is_control_center_link(view->user, room, side))
		search->observed_reactor = 1;
	/* The exploration requirement applies only to unkeyed hidden doors */
	if (view->wall_type && view->wall_type(view->user, wall) == view->wall_type_door &&
	    (!view->wall_keys || view->wall_keys(view->user, wall) == view->wall_key_none) &&
	    view->wall_clip_flags && (view->wall_clip_flags(view->user, wall) & view->wall_clip_hidden)) {
		search->observed_exploration[room] = 1;
		const int child = view->segment_child(view->user, room, side);
		if (child >= 0 && child < view->num_segments)
			search->observed_exploration[child] = 1;
	}
}

static int key_source(const level_metadata_scan_view *view, int object)
{
	if (object < 0 || object >= view->object_count(view->user) ||
	    (view->object_flags && (view->object_flags(view->user, object) & view->obj_flag_should_be_dead)))
		return -1;
	const int type = view->object_type(view->user, object);
	int id;
	if (type == view->obj_type_powerup)
		id = view->object_id(view->user, object);
	else if (type == view->obj_type_robot && view->object_contains_count && view->object_contains_type &&
	         view->object_contains_id && view->object_contains_count(view->user, object) > 0 &&
	         view->object_contains_type(view->user, object) == view->obj_type_powerup)
		id = view->object_contains_id(view->user, object);
	else
		return -1;
	for (int key = 0; key < 3; ++key)
		if (id >= 0 && id == guidebot_key_powerup(view, key))
			return key;
	return -1;
}

static int live_key_room(const level_metadata_scan_view *view, int object, int key)
{
	if (key_source(view, object) != key)
		return -1;
	const int room = view->object_segment(view->user, object);
	return room >= 0 && room < view->num_segments ? room : -1;
}

static void consider_key(const level_metadata_scan_view *view, guidebot_goal_search *search)
{
	const int index = search->next_object++;
	const int object = search->indexed_keys ? search->key_sources[index] : index;
	++search->examined_objects;
	const int key = key_source(view, object);
	if (key < 0 || (search->keys & (1 << key)))
		return;
	if (!search->indexed_keys)
		search->key_sources[search->key_source_count++] = object;
	const int room = view->object_segment(view->user, object);
	if (room < 0 || room >= view->num_segments || search->distance[room] < 0)
		return;
	const int prior = live_key_room(view, search->key_object[key], key);
	/* A shorter path through a newly admitted door must not replace a
	 * playable source with one that itself needs an earlier action. */
	if (prior < 0 || (search->first_key[room] < 0 && (search->first_key[prior] >= 0 ||
	                                                  search->distance[room] < search->distance[prior])))
		search->key_object[key] = object;
}

static int admit_door(const level_metadata_scan_view *view, guidebot_goal_search *search, const guidebot_deferred_door *door)
{
	if (!(door->exits & ~search->seen_exits[door->to]))
		return 1;
	const int room = live_key_room(view, search->key_object[door->key], door->key);
	if (room < 0 || search->distance[room] < 0)
		return 0;
	/* Both the door and the source of its key must be attainable. Follow
	 * the reason for reaching each, so a key behind its own door cannot
	 * bootstrap a route and an unrelated reachable key cannot win. */
	int first = door->first_key;
	if (first < 0)
		first = search->first_key[room];
	reach(search, door->from, door->to, first < 0 ? door->key : first, door->exits);
	return 1;
}

static void visit_side(const level_metadata_scan_view *view, guidebot_goal_search *search)
{
	const guidebot_room_visit *visit = &search->queue[search->head];
	const int from = visit->room;
	while (!(visit->exits & (1u << search->side)))
		++search->side;
	const int side = search->side++;
	if (!(visit->exits >> search->side)) {
		++search->head;
		search->side = 0;
	}
	const int to = view->segment_child(view->user, from, side);
	++search->evaluated_edges;
	if (to < 0 || to >= view->num_segments || search->seen_exits[to] == ALL_EXITS)
		return;
	const int reverse = view->reverse_side ? view->reverse_side(view->user, from, to) : -1;
	const unsigned int exits = available_exits(view, from, side, to, reverse);
	if (!(exits & ~search->seen_exits[to]))
		return;
	watch_wall(view, search, from, side);
	watch_wall(view, search, to, reverse);
	if (guidebot_route_gate_player_accessible(view, from, side)) {
		reach(search, from, to, visit->first_key, exits);
		return;
	}
	const int key = required_key(view, from, side, to, reverse);
	if (key < 0)
		return;
	search->observed_keys |= 1 << key;
	/* Once a color is available, use it throughout this component. A
	 * corridor of same-color doors must never add one pass per door. */
	const guidebot_deferred_door door = { from, to, key, visit->first_key, exits };
	if (!admit_door(view, search, &door) && search->door_count < 2 * LEVEL_METADATA_MAX_WALLS)
		search->doors[search->door_count++] = door;
}

static int describe_route(const level_metadata_scan_view *view, const guidebot_goal_search *search,
                          int destination, guidebot_requested_route *route)
{
	static const char *const names[] = { "blue key", "red key", "gold key" };
	const int key = search->first_key[destination];
	route->destination = destination;
	route->has_prerequisite = key >= 0;
	if (key < 0)
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	const int object = search->key_object[key];
	const int room = live_key_room(view, object, key);
	if (room < 0 || search->distance[room] < 0 || search->first_key[room] >= 0)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	level_metadata_route_step *step = &route->prerequisite;
	memset(step, 0, sizeof(*step));
	step->kind = LEVEL_METADATA_ROUTE_KEY;
	const int carrier = view->object_type(view->user, object) == view->obj_type_robot;
	step->activation_kind = carrier ? LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER : LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY;
	step->wall_num = step->trigger_num = step->side = -1;
	step->seg = step->path_terminal_segment = room;
	step->path_segment_count = search->distance[room] + 1;
	step->key_index = key;
	step->key_carrier_objnum = object;
	step->activation_pos_valid = view->object_position && view->object_position(view->user, object, step->activation_pos);
	step->label_pos_valid = step->activation_pos_valid;
	memcpy(step->label_pos, step->activation_pos, sizeof(step->label_pos));
	snprintf(step->label, sizeof(step->label), "%s%s", carrier ? "destroy robot carrying " : "", names[key]);
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

int guidebot_find_facility(
    const level_metadata_scan_view *view, int target_special,
    guidebot_goal_search *search, guidebot_requested_route *route,
    const guidebot_route_certifier_budget *budget)
{
	if (!view || !search || !route || !view->segment_child || !view->segment_special ||
	    view->num_segments <= 0 || view->num_segments > LEVEL_METADATA_MAX_SEGMENTS ||
	    view->start_segment < 0 || view->start_segment >= view->num_segments)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	if (!search->phase || search->start != view->start_segment || search->keys != view->initial_key_mask ||
	    search->num_segments != view->num_segments || search->target_special != target_special)
		begin_search(view, target_special, search);

	/* Drain the directly reachable component before considering any
	 * deferred door. Each directed side is expanded at most once. */
	unsigned int work = 0;
	for (;;) {
		if (budget && ((budget->work_limit && work >= budget->work_limit) ||
		               (budget->clock_us && budget->clock_us(budget->clock_user) >= budget->deadline_us)))
			return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
		if (search->phase == SEARCH_ROOMS) {
			if (search->head < search->tail) {
				const int room = search->queue[search->head].room;
				if (!search->side && view->segment_special(view->user, room) == target_special) {
					search->phase = SEARCH_IDLE;
					return describe_route(view, search, room, route);
				}
				visit_side(view, search);
				++work;
				continue;
			}
			if (!search->door_count || !view->object_count || !view->object_type || !view->object_id || !view->object_segment)
				break;
			search->object_count = search->indexed_keys ? search->key_source_count : view->object_count(view->user);
			if (search->object_count <= 0 || search->object_count > LEVEL_METADATA_MAX_OBJECTS)
				break;
			search->next_object = 0;
			search->phase = SEARCH_KEYS;
		}
		if (search->phase == SEARCH_KEYS) {
			if (search->next_object < search->object_count) {
				consider_key(view, search);
				++work;
				continue;
			}
			search->indexed_keys = 1;
			search->next_door = 0;
			search->phase = SEARCH_DOORS;
		}
		if (search->next_door < search->door_count) {
			admit_door(view, search, &search->doors[search->next_door++]);
			++search->examined_doors;
			++work;
			continue;
		}
		if (search->head == search->tail)
			break;
		search->phase = SEARCH_ROOMS;
	}
	search->phase = SEARCH_IDLE;
	return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
}
