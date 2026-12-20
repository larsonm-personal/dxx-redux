#include "guidebot_goal_search.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* First actions are keys, trigger sources, teleports, local walls or robot-controlled passages. */
enum {
	FIRST_SWITCH = 3,
	FIRST_TRANSPORT = FIRST_SWITCH + LEVEL_METADATA_MAX_WALLS,
	FIRST_WALL = FIRST_TRANSPORT + LEVEL_METADATA_MAX_WALLS,
	FIRST_ROBOT = FIRST_WALL + LEVEL_METADATA_MAX_WALLS,
	FIRST_REMOTE_DOOR = FIRST_ROBOT + LEVEL_METADATA_MAX_WALLS,
	FIRST_GUIDED = FIRST_REMOTE_DOOR + LEVEL_METADATA_MAX_WALLS,
	FIRST_GUIDED_DOOR = FIRST_GUIDED + LEVEL_METADATA_MAX_WALLS,
	FIRST_SWITCH_DOOR = FIRST_GUIDED_DOOR + GUIDEBOT_GUIDED_DOORS,
	FIRST_PHOENIX = FIRST_SWITCH_DOOR + GUIDEBOT_SWITCH_SOURCES,
	FIRST_REACTOR,
	FIRST_GUIDED_PAIR,
	ALL_EXITS = (1u << LEVEL_METADATA_MAX_SIDES) - 1,
	NEEDS_SWEEP = ALL_EXITS + 1
};

/* The waiting lists have one-based indices, including the last link.
 * Keep the full capacities even when a mine uses every available trigger. */
typedef char guidebot_link_indices_fit[sizeof(((guidebot_goal_search *) 0)->links) / sizeof(guidebot_gate_link) <= USHRT_MAX ? 1 : -1];
typedef char guidebot_gate_fields_fit[2 * LEVEL_METADATA_MAX_WALLS <= USHRT_MAX && LEVEL_METADATA_MAX_SEGMENTS <= SHRT_MAX &&
                                              FIRST_GUIDED_PAIR <= SHRT_MAX && ALL_EXITS <= UCHAR_MAX
                                          ? 1
                                          : -1];

enum search_phase {
	SEARCH_IDLE,
	SEARCH_ROOMS,
	SEARCH_OPENERS,
	SEARCH_KEYS,
	SEARCH_DOORS,
	SEARCH_REMOTE,
	SEARCH_CARRIERS,
	SEARCH_DIRECT_CARRIERS,
	SEARCH_DEFERRED_CARRIERS,
	SEARCH_PICKUP_CARRIERS
};

void guidebot_cancel_goal_search(guidebot_goal_search *search)
{
	search->phase = SEARCH_IDLE;
	search->fallback_room = -1;
	search->remote.flare_switch = 0;
	search->remote.pair_laser = 0;
	search->remote.grille_check = search->remote.grille_laser = search->remote.laser_switch = 0;
	search->phoenix_index = search->phoenix_supply = search->phoenix_goal = 0;
	search->remote.outside_check = 0;
	search->remote.alcove_check = 0;
	search->remote.opening = 0;
	search->remote.prepared_room = 0;
	search->remote.stance_count = 0;
}

const int *guidebot_goal_switch_position(const guidebot_goal_search *search, int source, int room)
{
	if (!search || search->phase != SEARCH_IDLE || source < 0 || source >= LEVEL_METADATA_MAX_WALLS ||
	    room < 0 || room >= search->num_segments || search->remote_approach[source] != room + 1 ||
	    search->distance[room] < 0 || search->first_action[room] >= 0)
		return NULL;
	for (unsigned int i = 0; i < search->remote.stance_count; ++i)
		if (search->remote.stances[i].source == source)
			return search->remote.stances[i].position;
	return NULL;
}

static void begin_search(const level_metadata_scan_view *view, int special, guidebot_goal_search *search)
{
	search->phase = SEARCH_ROOMS;
	search->start = view->start_segment;
	search->keys = view->initial_key_mask;
	search->target_special = special;
	search->fallback_room = -1;
	search->rescue_room = -1;
	search->rescue_trials = 0;
	search->num_segments = view->num_segments;
	search->head = search->side = search->door_count = 0;
	search->tail = 1;
	search->key_source_count = search->indexed_keys = 0;
	search->next_gate = search->gate_count = search->face = search->opener = 0;
	search->opening_panel = search->master_cursor = 0;
	memset(search->master_effect, 0, sizeof(search->master_effect));
	search->link_count = search->ready = 0;
	search->guided_door_count = 0;
	search->stock_probe.source = -1;
	search->next_stock_gate = search->stock_door_supply = 0;
	search->next_guided_return_gate = 0;
	search->phoenix_door_trials = 0;
	search->next_phoenix_gate = 0;
	search->phoenix_door_priority = -1;
	search->guided_supply = 0;
	search->guided_gate = -1;
	search->guided_next = search->guided_next_gate = -1;
	search->guided_selected = 0;
	search->phoenix_index = search->phoenix_supply = search->phoenix_goal = 0;
	search->recess_trials = 0;
	search->door_trials = 0;
	search->door_laser = 0;
	search->examined_openers = 0;
	memset(search->waiting, 0, sizeof(search->waiting));
	memset(search->contact_action, 0, sizeof(search->contact_action));
	memset(search->shot_checked, 0, sizeof(search->shot_checked));
	memset(search->remote_approach, 0, sizeof(search->remote_approach));
	memset(&search->remote, 0, sizeof(search->remote));
	memset(search->observed_trigger, 0, sizeof(search->observed_trigger));
	search->queue[0].room = (unsigned short) search->start;
	search->queue[0].exits = ALL_EXITS;
	search->queue[0].first_action = -1;
	memset(search->seen_exits, 0, view->num_segments);
	search->seen_exits[search->start] = ALL_EXITS;
	memset(search->observed_wall, 0, sizeof(search->observed_wall));
	memset(search->observed_robot, 0, sizeof(search->observed_robot));
	memset(search->observed_exploration, 0, view->num_segments);
	search->observed_reactor = search->observed_keys = 0;
	search->next_reactor_gate = 0;
	search->waiting_for_opening = 0;
	search->evaluated_edges = search->examined_objects = search->examined_doors = 0;
	for (int i = 0; i < view->num_segments; ++i)
		search->distance[i] = -1;
	search->distance[search->start] = 0;
	search->first_action[search->start] = -1;
	for (int i = 0; i < 3; ++i)
		search->key_object[i] = -1;
}

/* Each nonempty circular list stores its one-based tail index. Whole
 * lists can be spliced without walking the associated gates. */
static void join_links(guidebot_goal_search *search, unsigned short *list, unsigned short other)
{
	if (!other)
		return;
	if (*list) {
		const unsigned short next = search->links[*list - 1].next;
		search->links[*list - 1].next = search->links[other - 1].next;
		search->links[other - 1].next = next;
	}
	*list = other;
}

static void wake_links(guidebot_goal_search *search, int index)
{
	join_links(search, &search->ready, search->waiting[index]);
	search->waiting[index] = 0;
}

/* A later switch can admit a room that was out of reach during an
 * earlier switch's neighborhood scan. Wake only the matching positions,
 * keeping the cost independent of the mine size. */
static void wake_approaches(guidebot_switch_search *scan, int room)
{
	unsigned short *link = &scan->waiting[room % GUIDEBOT_SWITCH_LINKS];
	while (*link) {
		const unsigned short current = *link;
		guidebot_waiting_approach *entry = &scan->approaches[current - 1];
		if (entry->room != room) {
			link = &entry->next;
			continue;
		}
		*link = entry->next;
		entry->next = scan->ready;
		scan->ready = current;
	}
}

static void reach(guidebot_goal_search *search, int from, int to, int first_action, unsigned int exits)
{
	exits &= ~search->seen_exits[to];
	if (!exits)
		return;
	if (search->distance[to] < 0) {
		wake_links(search, to);
		search->distance[to] = search->distance[from] + 1;
		search->first_action[to] = first_action;
	}
	search->seen_exits[to] |= exits;
	if (search->remote.saved && search->seen_exits[to] == ALL_EXITS)
		wake_approaches(&search->remote, to);
	guidebot_room_visit *visit = &search->queue[search->tail++];
	visit->room = (unsigned short) to;
	visit->first_action = (short) first_action;
	visit->exits = (unsigned char) exits;
}

/* Match the planner's entry-dependent geometry. Failing the room-center
 * clearance test does not rule out traversing a bend between two faces.
 * Only the certified exits for this entrance are safe to expand. */
static unsigned int available_exits(const level_metadata_scan_view *view, int from, int side, int to, int reverse, guidebot_transit_cache *cache, int cached_only)
{
	if (view->side_clearance_radius) {
		const int clearance = view->side_clearance_radius(view->user, from, side);
		const int radius = view->passage_radius > 0 ? view->passage_radius : view->navigator_radius;
		if (clearance > 0 && clearance < radius) {
			/* A turn beyond the portal cannot help if the gate policy
			 * rejects the entrance itself, even with a key or switch */
			if (!view->segment_transit_mask || reverse < 0 || reverse >= LEVEL_METADATA_MAX_SIDES ||
			    (view->side_is_narrow_portal && view->side_is_narrow_portal(view->user, from, side)))
				return 0;
			if (cached_only && (!cache || cache->num_segments != view->num_segments || cache->radius != radius || !cache->exits[to][reverse]))
				return NEEDS_SWEEP;
			if (!cache)
				return view->segment_transit_mask(view->user, to, reverse) & ALL_EXITS;
			/* One byte per entrance, with zero reserved for an unknown
			 * result. Keep dead ends distinct from untested passages. */
			if (cache->num_segments != view->num_segments || cache->radius != radius) {
				memset(cache->exits, 0, view->num_segments * sizeof(cache->exits[0]));
				cache->num_segments = view->num_segments;
				cache->radius = radius;
			}
			unsigned char *entry = &cache->exits[to][reverse];
			if (!*entry)
				*entry = (unsigned char) (1 + (view->segment_transit_mask(view->user, to, reverse) & ALL_EXITS));
			return *entry - 1;
		}
	}
	return ALL_EXITS;
}

static int required_wall_key(const level_metadata_scan_view *view, int wall)
{
	const int color = view->wall_keys(view->user, wall);
	if (color == view->wall_key_none)
		return -1;
	if (color == view->wall_key_blue)
		return 0;
	if (color == view->wall_key_red)
		return 1;
	return color == view->wall_key_gold ? 2 : -1;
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
		const int key = required_wall_key(view, walls[i]);
		if (key < 0 || (tested & (1 << key)))
			continue;
		tested |= 1 << key;
		level_metadata_scan_view with_key = *view;
		with_key.initial_key_mask |= 1 << key;
		if (guidebot_route_gate_player_accessible(&with_key, from, side))
			return key;
	}
	return -1;
}

static int unkeyed_hidden_door(const level_metadata_scan_view *view, int wall)
{
	const int key = view->wall_keys ? view->wall_keys(view->user, wall) : view->wall_key_none;
	return view->wall_type && view->wall_type(view->user, wall) == view->wall_type_door &&
	       (!key || key == view->wall_key_none) &&
	       view->wall_clip_flags && (view->wall_clip_flags(view->user, wall) & view->wall_clip_hidden);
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
	if (unkeyed_hidden_door(view, wall)) {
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
	if (prior < 0 || (search->first_action[room] < 0 && (search->first_action[prior] >= 0 ||
	                                                     search->distance[room] < search->distance[prior])))
		search->key_object[key] = object;
}

/* Zero means a contact face is still blocked. One means the player
 * can already cross it. Larger values carry the first required action. */
static void open_contact(guidebot_goal_search *search, int wall, int action)
{
	if (wall < 0 || wall >= LEVEL_METADATA_MAX_WALLS || search->contact_action[wall])
		return;
	search->contact_action[wall] = action + 2;
	wake_links(search, LEVEL_METADATA_MAX_SEGMENTS + wall);
}

static int admit_door(const level_metadata_scan_view *view, guidebot_goal_search *search, const guidebot_deferred_door *door)
{
	const int room = live_key_room(view, search->key_object[door->key], door->key);
	if (room < 0 || search->distance[room] < 0)
		return 0;
	/* Both the door and the source of its key must be attainable. Follow
	 * the reason for reaching each, so a key behind its own door cannot
	 * bootstrap a route and an unrelated reachable key cannot win. */
	int first = door->first_action;
	if (first < 0)
		first = search->first_action[room];
	if (first < 0)
		first = door->key;
	open_contact(search, door->wall, first);
	reach(search, door->from, door->to, first, door->exits);
	return 1;
}

static void defer_gate(const level_metadata_scan_view *view, guidebot_goal_search *search,
                       int from, int side, int to, int reverse, int first, unsigned int exits)
{
	if ((!view->next_linked_trigger_wall && !view->wall_can_be_damaged && !view->robot_unlock_owners && !view->wall_clip_flags) || !view->wall_num ||
	    !view->wall_type || !view->wall_segment || !view->wall_side ||
	    !view->segment_center || !view->side_center ||
	    reverse < 0 || reverse >= LEVEL_METADATA_MAX_SIDES || view->segment_child(view->user, to, reverse) != from ||
	    (view->side_is_narrow_portal && view->side_is_narrow_portal(view->user, from, side)) ||
	    (view->side_has_exit_trigger && view->side_has_exit_trigger(view->user, from, side)) ||
	    guidebot_route_entry_rule(view, from, side, 1) == LEVEL_METADATA_ENTRY_BLOCKED)
		return;
	const int front = view->wall_num(view->user, from, side);
	const int back = view->wall_num(view->user, to, reverse);
	if ((front < 0 && back < 0) || search->gate_count >= 2 * LEVEL_METADATA_MAX_WALLS)
		return;
	if (view->wall_is_restoring &&
	    ((front >= 0 && front < view->num_walls && view->wall_is_restoring(view->user, front)) ||
	     (back >= 0 && back < view->num_walls && view->wall_is_restoring(view->user, back))))
		return;
	const guidebot_trigger_gate gate = {
		(short) from, (short) to, (signed char) side, (signed char) reverse, (short) first, (unsigned char) exits, 0
	};
	search->gates[search->gate_count++] = gate;
}

static void wait_for(guidebot_goal_search *search, int index, int gate, int source, int link)
{
	if (!link) {
		if (search->link_count >= (int) (sizeof(search->links) / sizeof(search->links[0])))
			return;
		link = ++search->link_count;
	}
	guidebot_gate_link *entry = &search->links[link - 1];
	entry->gate = (unsigned short) gate;
	entry->source = (unsigned short) source;
	entry->next = (unsigned short) link;
	join_links(search, &search->waiting[index], entry->next);
}

static int opener_matches_gate(const level_metadata_scan_view *view, int trigger, int wall, int front)
{
	if (wall < 0 || wall >= view->num_walls || guidebot_trigger_is_spent(view, trigger))
		return 0;
	const int type = level_metadata_trigger_effect_type(view, trigger);
	const int barrier = view->wall_type(view->user, wall);
	if (type == view->trigger_type_unlock_door) {
		/* Unlock edits only the linked face and also clears its key */
		const int key = view->wall_keys ? view->wall_keys(view->user, wall) : view->wall_key_none;
		return wall == front && barrier == view->wall_type_door &&
		       ((view->wall_flags && (view->wall_flags(view->user, wall) & view->wall_flag_door_locked)) ||
		        (key && key != view->wall_key_none));
	}
	if (type == view->trigger_type_open_door || type == view->trigger_type_toggle_door)
		return barrier == view->wall_type_door || barrier == view->wall_type_blastable;
	if (type == view->trigger_type_illusion_off)
		return barrier == view->wall_type_illusion;
	return type == view->trigger_type_open_wall ||
	       (view->trigger_type_illusory_wall > 0 && type == view->trigger_type_illusory_wall && barrier == view->wall_type_closed);
}

int guidebot_goal_missed_face(const guidebot_goal_search *search, int wall)
{
	return search && wall >= 0 && wall < LEVEL_METADATA_MAX_WALLS &&
	       search->observed_wall[wall] && search->shot_checked[wall] == 2;
}

static int clear_from_room_center(const level_metadata_scan_view *view, guidebot_goal_search *search, int room, int source)
{
	/* Several gates can share a source. Check its live position only once. */
	if (!search->shot_checked[source]) {
		int position[3];
		const int clear = view->wall_shootable_from_live_pose &&
		                  view->segment_center(view->user, room, position) &&
		                  view->wall_shootable_from_live_pose(view->user, room, position, source);
		search->shot_checked[source] = clear ? 1 : 2;
	}
	return search->shot_checked[source] == 1;
}

/* An unexplored hidden door is a player action, never a free passage
 * for the companion. Check the approached face, including asymmetric
 * locks. The ordinary physical search keeps its exploration rule. */
static int local_wall_action(const level_metadata_scan_view *view, int wall)
{
	if (view->wall_type(view->user, wall) == view->wall_type_blastable)
		return view->wall_can_be_damaged && view->wall_can_be_damaged(view->user, wall)
		           ? LEVEL_METADATA_ROUTE_BLASTABLE_WALL
		           : -1;
	if (view->wall_keys && view->wall_flags && unkeyed_hidden_door(view, wall) &&
	    !(view->wall_flags(view->user, wall) & (view->wall_flag_door_locked | view->wall_flag_door_opened)) &&
	    (!view->wall_is_opening || !view->wall_is_opening(view->user, wall)))
		return LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	return -1;
}

/* A recessed action can have a passage on the far side. The
 * other side must be the only entrance, with a reciprocal cover. */
static int recess_cover(const level_metadata_scan_view *view, guidebot_goal_search *search, int source, int passage)
{
	const int target = view->wall_segment(view->user, source);
	int room = -1, inside = -1;
	for (int i = 0; i < LEVEL_METADATA_MAX_SIDES; ++i) {
		if (i == passage) continue;
		const int next = view->segment_child(view->user, target, i);
		if (next < 0)
			continue;
		if (room >= 0 || next >= view->num_segments || view->wall_num(view->user, target, i) == source)
			return -1;
		room = next;
		inside = view->wall_num(view->user, target, i);
	}
	if (room < 0 || inside < 0 || inside >= view->num_walls)
		return -1;
	const int side = view->reverse_side(view->user, target, room);
	if (side < 0 || side >= LEVEL_METADATA_MAX_SIDES || view->segment_child(view->user, room, side) != target)
		return -1;
	const int wall = view->wall_num(view->user, room, side);
	if (wall < 0 || wall >= view->num_walls || wall == source || (passage >= 0 && wall == inside) ||
	    view->wall_segment(view->user, wall) != room || view->wall_side(view->user, wall) != side)
		return -1;
	search->observed_wall[wall] = search->observed_wall[inside] = 1;
	if (view->wall_is_opening && (view->wall_is_opening(view->user, wall) || view->wall_is_opening(view->user, inside))) {
		search->waiting_for_opening = 1;
		return -1;
	}
	if (view->wall_type(view->user, wall) != view->wall_type_closed ||
	    view->wall_type(view->user, inside) != view->wall_type_closed)
		return -1;
	return wall;
}

enum { SHOT_FROM_ENTRANCE = 3,
	   SHOT_BEHIND_COVER = 4,
	   SHOT_BEFORE_LINKS_CLOSE = 5 };

static int shot_from_entrance(int status)
{
	return status == SHOT_FROM_ENTRANCE || status == SHOT_BEFORE_LINKS_CLOSE;
}

int guidebot_goal_has_recess_closure(const guidebot_goal_search *search, int wall)
{
	return search && search->phase == SEARCH_IDLE && wall >= 0 && wall < LEVEL_METADATA_MAX_WALLS &&
	       search->shot_checked[wall] == SHOT_BEFORE_LINKS_CLOSE;
}

/* The blast leaves a separate contact trigger in the passage. Verify that
 * its only effect is to close reciprocal faces away from the crossing. */
static int recess_closes_links(const level_metadata_scan_view *view, guidebot_goal_search *search,
                               const guidebot_trigger_gate *gate, int trigger)
{
	if (gate->first_action >= 0 || !view->trigger_type || !view->trigger_link_count || !view->trigger_link_segment ||
	    !view->trigger_link_side || !view->reverse_side ||
	    view->trigger_type(view->user, trigger) != view->trigger_type_close_wall)
		return 0;
	if (view->trigger_action_types) {
		int types[LEVEL_METADATA_MAX_TRIGGER_ACTIONS];
		if (view->trigger_action_types(view->user, trigger, types) != 1 || types[0] != view->trigger_type_close_wall)
			return 0;
	}
	const int count = view->trigger_link_count(view->user, trigger);
	if (count < 1 || count > LEVEL_METADATA_MAX_ROUTE_LINKS)
		return 0;
	for (int i = 0; i < count; ++i) {
		const int room = view->trigger_link_segment(view->user, trigger, i);
		const int side = view->trigger_link_side(view->user, trigger, i);
		if (room < 0 || room >= view->num_segments || side < 0 || side >= LEVEL_METADATA_MAX_SIDES ||
		    room == gate->from || room == gate->to)
			return 0;
		const int child = view->segment_child(view->user, room, side);
		if (child < 0 || child >= view->num_segments || child == gate->from || child == gate->to)
			return 0;
		const int back = view->reverse_side(view->user, room, child);
		if (back < 0 || back >= LEVEL_METADATA_MAX_SIDES || view->segment_child(view->user, child, back) != room)
			return 0;
		const int front_wall = view->wall_num(view->user, room, side);
		const int back_wall = view->wall_num(view->user, child, back);
		if (front_wall < 0 || front_wall >= view->num_walls || back_wall >= view->num_walls)
			return 0;
		search->observed_wall[front_wall] = 1;
		if (back_wall >= 0)
			search->observed_wall[back_wall] = 1;
	}
	search->observed_trigger[trigger] = 1;
	return 1;
}

static int closes_after_first_wall(const level_metadata_scan_view *view, const guidebot_goal_search *search,
                                   int first, int from, int side, int to)
{
	if (first < FIRST_WALL || first >= FIRST_ROBOT || search->shot_checked[first - FIRST_WALL] != SHOT_BEFORE_LINKS_CLOSE)
		return 0;
	const int trigger = view->wall_trigger(view->user, first - FIRST_WALL);
	const int count = view->trigger_link_count(view->user, trigger);
	for (int i = 0; i < count; ++i) {
		const int room = view->trigger_link_segment(view->user, trigger, i);
		const int face = view->trigger_link_side(view->user, trigger, i);
		if ((room == from && face == side) ||
		    (room == to && view->segment_child(view->user, room, face) == from))
			return 1;
	}
	return 0;
}

/* Cache an alternate shot only after the ordinary room center fails.
 * It must be reachable through the same chain of prerequisites. */
static int can_shoot_local_wall(const level_metadata_scan_view *view, guidebot_goal_search *search,
                                const guidebot_trigger_gate *gate, int wall)
{
	if (clear_from_room_center(view, search, gate->from, wall))
		return 1;
	if (shot_from_entrance(search->shot_checked[wall])) {
		const int room = search->remote_approach[wall] - 1;
		return room >= 0 && room < view->num_segments && search->first_action[room] == gate->first_action;
	}
	if (!search->recess_shot || !view->wall_trigger ||
	    search->recess_trials >= GUIDEBOT_SWITCH_SOURCES || search->remote_approach[wall] ||
	    (gate->first_action < 0 && search->remote.stance_count >= GUIDEBOT_SWITCH_SOURCES))
		return 0;
	/* Opening a hidden door and crossing its contact trigger are
	 * separate actions. Leave shootable switches to their own search. */
	const int trigger = view->wall_trigger(view->user, wall);
	int closes_links = 0;
	if (trigger >= 0) {
		if (trigger >= view->num_triggers || trigger >= LEVEL_METADATA_MAX_TRIGGERS ||
		    !view->wall_is_shootable_trigger || view->wall_is_shootable_trigger(view->user, wall))
			return 0;
		if (view->wall_type(view->user, wall) == view->wall_type_blastable) {
			/* A materialization center leaves the passage intact. A
			 * remote closure must be reflected in the projected route. */
			closes_links = recess_closes_links(view, search, gate, trigger);
			if (!closes_links && (view->trigger_type_matcen <= 0 || !view->trigger_type ||
			                      view->trigger_type(view->user, trigger) != view->trigger_type_matcen))
				return 0;
		} else {
			const int effect = level_metadata_trigger_effect_type(view, trigger);
			if (view->wall_type(view->user, wall) != view->wall_type_door ||
			    (effect != view->trigger_type_toggle_door && effect != view->trigger_type_open_door))
				return 0;
		}
	}
	++search->recess_trials;
	search->remote_approach[wall] = -1;
	int aim[3] = { 0 };
	/* A previous action can already account for the closed entrance.
	 * Verify the live shot through it, but return that earlier action.
	 * Once the cover opens the ordinary approach is checked again. */
	int cover = -1;
	if (gate->first_action >= 0 && view->reverse_side && view->wall_type(view->user, wall) == view->wall_type_blastable) {
		cover = recess_cover(view, search, wall, gate->side);
		if (cover >= 0 && search->contact_action[cover] != gate->first_action + 2)
			return 0;
	}
	int position[3] = { 0 };
	const int room = search->recess_shot(wall, cover, search->observed_wall, position, aim);
	if (room < 0 || room >= view->num_segments || search->distance[room] < 0 ||
	    search->distance[room] + 1 != search->distance[gate->from] || search->seen_exits[room] != ALL_EXITS ||
	    (cover >= 0 ? view->wall_segment(view->user, cover) != room : search->first_action[room] != gate->first_action))
		return 0;
	if (cover >= 0) {
		/* Never publish this as an immediately available stance. */
		search->shot_checked[wall] = SHOT_BEHIND_COVER;
		return 1;
	}
	if (gate->first_action < 0) {
		guidebot_switch_stance *stance = &search->remote.stances[search->remote.stance_count];
		memcpy(stance->position, position, sizeof(position));
		memcpy(stance->aim, aim, sizeof(aim));
		search->remote.aimed_stances |= 1u << search->remote.stance_count;
		stance->source = wall;
		++search->remote.stance_count;
	}
	search->remote_approach[wall] = (short) (room + 1);
	search->shot_checked[wall] = closes_links ? SHOT_BEFORE_LINKS_CLOSE : SHOT_FROM_ENTRANCE;
	return 1;
}

/* Prefer a ready linked opener before checking the local approach. */
static void try_local_wall(const level_metadata_scan_view *view, guidebot_goal_search *search,
                           const guidebot_trigger_gate *gate)
{
	const int wall = view->wall_num(view->user, gate->from, gate->side);
	if (wall < 0 || wall >= view->num_walls ||
	    local_wall_action(view, wall) < 0 ||
	    view->wall_segment(view->user, wall) != gate->from || view->wall_side(view->user, wall) != gate->side ||
	    guidebot_route_entry_rule(view, gate->from, gate->side, 1) != LEVEL_METADATA_ENTRY_NORMAL ||
	    !can_shoot_local_wall(view, search, gate, wall))
		return;
	const int first = gate->first_action >= 0 ? gate->first_action : FIRST_WALL + wall;
	open_contact(search, wall, first);
	reach(search, gate->from, gate->to, first, gate->exits);
}

static int robot_unlock_owners(const level_metadata_scan_view *view, int wall, int *owners)
{
	if (!view->robot_unlock_owners || wall < 0 || wall >= view->num_walls ||
	    !view->wall_flags ||
	    !view->wall_keys || !view->object_count || !view->object_type || !view->object_segment)
		return 0;
	const int type = view->wall_type(view->user, wall);
	if (type != view->wall_type_closed &&
	    (type != view->wall_type_door || !(view->wall_flags(view->user, wall) & view->wall_flag_door_locked)))
		return 0;
	const int key = view->wall_keys(view->user, wall);
	if (key && key != view->wall_key_none)
		return 0;
	const int count = view->robot_unlock_owners(view->user, wall, owners, LEVEL_METADATA_MAX_ROUTE_LINKS);
	if (count == -1)
		return -1;
	if (count < 1 || count > LEVEL_METADATA_MAX_ROUTE_LINKS)
		return 0;
	for (int i = 0; i < count; ++i) {
		const int owner = owners[i];
		if (owner < 0 || owner >= LEVEL_METADATA_MAX_OBJECTS || owner >= view->object_count(view->user) ||
		    view->object_type(view->user, owner) != view->obj_type_robot ||
		    (view->object_is_companion && view->object_is_companion(view->user, owner)) ||
		    (view->object_flags && (view->object_flags(view->user, owner) & view->obj_flag_should_be_dead)))
			return 0;
	}
	return count;
}

static void try_robot_unlock(const level_metadata_scan_view *view, guidebot_goal_search *search, int index, int link)
{
	guidebot_trigger_gate *gate = &search->gates[index];
	if (gate->resolved || !view->robot_unlock_owners)
		return;
	const int wall = view->wall_num(view->user, gate->from, gate->side);
	int owners[LEVEL_METADATA_MAX_ROUTE_LINKS];
	const int count = robot_unlock_owners(view, wall, owners);
	if (count < 0)
		search->waiting_for_opening = 1;
	if (count <= 0)
		return;
	/* Every remaining owner must be reachable without using this gate.
	 * Wake on the first missing room and recheck the entire set. */
	int first = gate->first_action;
	for (int i = 0; i < count; ++i) {
		const int owner = owners[i];
		search->observed_robot[owner / 8] |= 1u << (owner % 8);
		const int room = view->object_segment(view->user, owner);
		if (room < 0 || room >= view->num_segments)
			return;
		if (search->distance[room] < 0) {
			wait_for(search, room, index, LEVEL_METADATA_MAX_WALLS, link);
			return;
		}
		if (!i && first < 0)
			first = search->first_action[room];
	}
	if (first < 0)
		first = FIRST_ROBOT + wall;
	gate->resolved = 1;
	open_contact(search, wall, first);
	reach(search, gate->from, gate->to, first, gate->exits);
}

static void try_opener(const level_metadata_scan_view *view, guidebot_goal_search *search,
                       int index, int source, int link)
{
	guidebot_trigger_gate *gate = &search->gates[index];
	if (gate->resolved)
		return;
	const int room = view->wall_segment(view->user, source);
	const int side = view->wall_side(view->user, source);
	if (room < 0 || room >= view->num_segments || side < 0 || side >= LEVEL_METADATA_MAX_SIDES ||
	    view->wall_num(view->user, room, side) != source)
		return;
	const int approach = search->remote_approach[source] > 0 ? search->remote_approach[source] - 1 : room;
	const int shootable = view->wall_is_shootable_trigger(view->user, source);
	if (shootable && view->restored_switch_hit &&
	    ((view->wall_is_restoring && view->wall_is_restoring(view->user, source)) ||
	     (view->wall_is_opening && view->wall_is_opening(view->user, source)))) {
		search->waiting_for_opening = 1;
		return;
	}
	if ((shootable && view->restored_switch_hit && view->wall_type(view->user, source) == view->wall_type_open) ||
	    search->distance[approach] < 0 ||
	    (shootable && search->remote_approach[source] <= 0 && !clear_from_room_center(view, search, room, source))) {
		/* Keep only rejected shootable sources for the deferred pass. A
		 * source might still become reachable by ordinary progression. */
		if (!link && shootable && view->live_switch_center_hit && search->remote.count < GUIDEBOT_SWITCH_LINKS) {
			/* Consecutive reciprocal links should consume one of the
			 * bounded trials, regardless of which face was indexed. */
			guidebot_switch_candidate *candidate = &search->remote.candidates[search->remote.count];
			if (!search->remote.count || candidate[-1].gate != index || candidate[-1].source != source) {
				candidate->gate = (unsigned short) index;
				candidate->source = (unsigned short) source;
				++search->remote.count;
			}
		}
		if (search->distance[approach] < 0)
			wait_for(search, room, index, source, link);
		return;
	}
	/* If the firing room needs another action, publish that one first.
	 * Its completion will invalidate the request and recheck the hit. */
	int first = search->first_action[approach];
	if (!shootable) {
		/* Standing in front of a locked contact is not an activation.
		 * Its own opener must be available before it can open another gate. */
		if (!search->contact_action[source]) {
			wait_for(search, LEVEL_METADATA_MAX_SEGMENTS + source, index, source, link);
			return;
		}
		first = search->contact_action[source] - 2;
	}
	if (first < 0)
		first = (search->guided_gate >= 0 && search->guided_source == source && search->remote_approach[source] > 0 ? FIRST_GUIDED : FIRST_SWITCH) + source;
	if (gate->first_action >= 0)
		first = gate->first_action;
	gate->resolved = 1;
	open_contact(search, view->wall_num(view->user, gate->from, gate->side), first);
	reach(search, gate->from, gate->to, first, gate->exits);
}

static const level_metadata_route_step *remote_door_pose(guidebot_goal_search *search, int wall)
{
	int missed = 0;
	const level_metadata_route_step *step = search->door_approach(wall, search->observed_wall, &missed, &search->door_laser);
	/* A closing door can block travel before its face blocks the shot */
	if (!step && missed && !search->shot_checked[wall]) {
		search->shot_checked[wall] = 2;
		search->remote_approach[wall] = GUIDEBOT_MISSED_REMOTE_DOOR;
	}
	return step;
}

/* The launch and any missile pack must be reachable before this door opens. */
static const level_metadata_route_step *guided_door_step(const level_metadata_scan_view *view, guidebot_goal_search *search,
                                                         int source, int gate, int *supply)
{
	int launch_room = -1;
	const level_metadata_route_step *step = search->guided_approach(source, gate, search->observed_wall, &launch_room, supply);
	if (!step || *supply <= 0 || launch_room < 0 || launch_room >= view->num_segments ||
	    search->distance[launch_room] < 0 || search->first_action[launch_room] >= 0 || step->seg < 0 || step->seg >= view->num_segments ||
	    search->distance[step->seg] < 0 || search->first_action[step->seg] >= 0 || !step->activation_pos_valid)
		return NULL;
	if (step->kind == LEVEL_METADATA_ROUTE_POWERUP)
		return step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP ? step : NULL;
	return step->kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR && step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR &&
	               step->wall_num == source && step->seg == launch_room && step->requires_guided_missile && step->aim_pos_valid
	           ? step
	           : NULL;
}

enum remote_door_action { DOOR_ORDINARY,
	                      DOOR_PHOENIX,
	                      DOOR_GUIDED_RETURN };

static void try_guided_door(const level_metadata_scan_view *view, guidebot_goal_search *search, guidebot_trigger_gate *gate,
                            int front, int back, enum remote_door_action action)
{
	if ((action == DOOR_GUIDED_RETURN ? !search->allow_guided_return : !search->reach_hostage) ||
	    search->guided_door_count >= GUIDEBOT_GUIDED_DOORS ||
	    guidebot_route_entry_rule(view, gate->from, gate->side, 0) != LEVEL_METADATA_ENTRY_NORMAL)
		return;
	int supply = 0;
	int phoenix = 0;
	level_metadata_route_step source;
	if (action == DOOR_PHOENIX) {
		phoenix = search->phoenix_stock(gate->first_action, &source);
		if (!phoenix)
			return;
		level_metadata_route_step shot;
		++search->phoenix_door_trials;
		if (!search->phoenix_reverse_door(back, gate->from, &shot, search->observed_wall))
			return;
	} else if (gate->first_action >= 0 || !search->guided_approach || !guided_door_step(view, search, back, front, &supply))
		return;
	const unsigned int slot = search->guided_door_count++;
	search->guided_doors[slot].source = (short) back;
	search->guided_doors[slot].gate = (short) front;
	search->guided_doors[slot].phoenix_stock = (short) phoenix;
	search->guided_doors[slot].supply = supply;
	search->guided_doors[slot].stock_missile = 0;
	gate->resolved = 1;
	/* Collect a directly reachable weapon before heading to its launch
	 * room. An earlier gate still takes precedence if it enables both. */
	const int direct_stock = phoenix > 1 && source.seg >= 0 && source.seg < view->num_segments && search->first_action[source.seg] < 0;
	const int first = gate->first_action >= 0 && !direct_stock ? gate->first_action : FIRST_GUIDED_DOOR + (int) slot;
	reach(search, gate->from, gate->to, first, gate->exits);
	if (phoenix) {
		search->next_reactor_gate = 0;
		if (direct_stock || (phoenix == 1 && gate->first_action < 0 && gate->from == view->start_segment))
			search->phoenix_door_priority = FIRST_GUIDED_DOOR + (int) slot;
	}
}

static int try_stock_door(const level_metadata_scan_view *view, guidebot_goal_search *search, int index)
{
	guidebot_trigger_gate *gate = &search->gates[index];
	if (gate->resolved || gate->reverse < 0 || !view->wall_flags || !view->wall_keys || !view->wall_trigger ||
	    search->guided_door_count >= GUIDEBOT_GUIDED_DOORS ||
	    guidebot_route_entry_rule(view, gate->from, gate->side, 0) != LEVEL_METADATA_ENTRY_NORMAL ||
	    guidebot_route_entry_rule(view, gate->from, gate->side, 1) != LEVEL_METADATA_ENTRY_NORMAL)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	const int front = view->wall_num(view->user, gate->from, gate->side);
	const int back = view->wall_num(view->user, gate->to, gate->reverse);
	if (front < 0 || front >= view->num_walls || back < 0 || back >= view->num_walls ||
	    back >= LEVEL_METADATA_MAX_WALLS || view->wall_segment(view->user, front) != gate->from ||
	    view->wall_side(view->user, front) != gate->side || view->wall_segment(view->user, back) != gate->to ||
	    view->wall_side(view->user, back) != gate->reverse || view->wall_type(view->user, front) != view->wall_type_door ||
	    view->wall_type(view->user, back) != view->wall_type_door ||
	    !(view->wall_flags(view->user, front) & view->wall_flag_door_locked) ||
	    (view->wall_flags(view->user, back) & view->wall_flag_door_locked) ||
	    view->wall_keys(view->user, front) != view->wall_key_none || view->wall_keys(view->user, back) != view->wall_key_none ||
	    view->wall_trigger(view->user, back) >= 0)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	/* The opening shot does not activate a trigger on the other face. A later
	 * crossing may open more doors, but must not invalidate this approach. */
	const int crossing = view->wall_trigger(view->user, front);
	if (crossing >= 0) {
		int actions[LEVEL_METADATA_MAX_TRIGGER_ACTIONS];
		if (crossing >= view->num_triggers || !view->trigger_type ||
		    (view->trigger_action_types && view->trigger_action_types(view->user, crossing, actions) != 1))
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		const int effect = level_metadata_trigger_effect_type(view, crossing);
		/* The classic toggle opens closed doors and destroys blastable walls.
		 * It leaves doors that are already open in their current state. */
		if (effect == -1 || (effect != view->trigger_type_open_door && effect != view->trigger_type_toggle_door))
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	}
	const int supply = search->stock_missile_supply(gate->first_action, NULL);
	if (!supply)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	const int result = search->stock_door_probe(&search->stock_probe, back, gate->first_action,
	                                            search->distance, search->first_action, search->observed_wall);
	if (result != GUIDEBOT_ROUTE_CERTIFIER_VALID)
		return result;
	const int launch = search->stock_probe.launch_room;
	if (launch < 0 || launch >= view->num_segments || search->distance[launch] < 0 ||
	    (search->first_action[launch] >= 0 && search->first_action[launch] != gate->first_action))
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	const unsigned int slot = search->guided_door_count++;
	search->guided_doors[slot].source = (short) back;
	search->guided_doors[slot].gate = (short) front;
	search->guided_doors[slot].phoenix_stock = 0;
	search->guided_doors[slot].supply = 0;
	search->guided_doors[slot].stock_missile = supply;
	search->stock_door_supply = supply;
	search->observed_wall[front] = search->observed_wall[back] = 1;
	gate->resolved = 1;
	const int first = gate->first_action >= 0 ? gate->first_action : FIRST_GUIDED_DOOR + (int) slot;
	open_contact(search, front, first);
	reach(search, gate->from, gate->to, first, gate->exits);
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

/* A locked face may share a door with an unlocked reverse face. Use an
 * existing firing pose only if both approaches are reachable without
 * this opening, possibly after collecting a missing key. */
static void try_remote_door(const level_metadata_scan_view *view, guidebot_goal_search *search, int index, int unlock,
                            enum remote_door_action action)
{
	guidebot_trigger_gate *gate = &search->gates[index];
	if (gate->resolved || gate->reverse < 0 || search->remote.stance_count >= GUIDEBOT_SWITCH_SOURCES ||
	    !view->wall_flags || !view->wall_keys || !view->wall_trigger)
		return;
	if (action == DOOR_ORDINARY && (!search->door_approach || gate->first_action >= FIRST_SWITCH ||
	                                (unlock >= 0 && gate->first_action >= 0) || search->door_trials >= GUIDEBOT_SWITCH_SOURCES))
		return;
	const int front = view->wall_num(view->user, gate->from, gate->side);
	const int back = view->wall_num(view->user, gate->to, gate->reverse);
	if (front < 0 || front >= view->num_walls || back < 0 || back >= view->num_walls || back >= LEVEL_METADATA_MAX_WALLS ||
	    view->wall_segment(view->user, front) != gate->from || view->wall_side(view->user, front) != gate->side ||
	    view->wall_segment(view->user, back) != gate->to || view->wall_side(view->user, back) != gate->reverse ||
	    view->wall_type(view->user, front) != view->wall_type_door || view->wall_type(view->user, back) != view->wall_type_door ||
	    !(view->wall_flags(view->user, front) & view->wall_flag_door_locked) ||
	    !!(view->wall_flags(view->user, back) & view->wall_flag_door_locked) != (unlock >= 0) ||
	    view->wall_keys(view->user, front) != view->wall_key_none || view->wall_keys(view->user, back) != view->wall_key_none ||
	    view->wall_trigger(view->user, front) >= 0 || view->wall_trigger(view->user, back) >= 0 ||
	    guidebot_route_entry_rule(view, gate->from, gate->side, 1) != LEVEL_METADATA_ENTRY_NORMAL)
		return;
	if (action != DOOR_ORDINARY) {
		try_guided_door(view, search, gate, front, back, action);
		return;
	}
	/* An unlock edits just its listed face. If it targets the reverse,
	 * prove the follow-up from this side before offering its switch. */
	if (unlock >= 0) {
		const int room = view->wall_segment(view->user, unlock);
		const int side = view->wall_side(view->user, unlock);
		const int trigger = view->wall_trigger(view->user, unlock);
		if (!search->unlock_door || !view->live_switch_center_hit || room < 0 || room >= view->num_segments ||
		    side < 0 || side >= LEVEL_METADATA_MAX_SIDES || view->wall_num(view->user, room, side) != unlock ||
		    !view->wall_is_shootable_trigger(view->user, unlock) || search->distance[room] < 0 || search->first_action[room] >= 0 ||
		    guidebot_trigger_is_spent(view, trigger) || (view->trigger_is_pending && view->trigger_is_pending(view->user, trigger)) ||
		    view->trigger_link_count(view->user, trigger) != 1 || view->trigger_link_segment(view->user, trigger, 0) != gate->to ||
		    view->trigger_link_side(view->user, trigger, 0) != gate->reverse)
			return;
	}
	++search->door_trials;
	const level_metadata_route_step *step = unlock < 0 ? remote_door_pose(search, back) : search->unlock_door(back, unlock, search->observed_wall);
	if (!step && unlock < 0) {
		try_guided_door(view, search, gate, front, back, DOOR_ORDINARY);
		return;
	}
	if (!step || step->wall_num != back || step->seg < 0 || step->seg >= view->num_segments ||
	    search->distance[step->seg] < 0 ||
	    (search->first_action[step->seg] >= 0 && search->first_action[step->seg] != gate->first_action))
		return;
	if (unlock >= 0) {
		const int room = view->wall_segment(view->user, unlock);
		int center[3];
		if (view->segment_center(view->user, room, center) &&
		    view->live_switch_center_hit(view->user, room, center, unlock, search->observed_wall) &&
		    clear_from_room_center(view, search, room, unlock))
			try_opener(view, search, index, unlock, 0);
		return;
	}
	/* The same missing key can guard both approaches. Offer only
	 * the key and let the inventory change trigger a fresh pose check. */
	if (gate->first_action >= 0) {
		gate->resolved = 1;
		reach(search, gate->from, gate->to, gate->first_action, gate->exits);
		return;
	}
	guidebot_switch_stance *stance = &search->remote.stances[search->remote.stance_count++];
	stance->source = (unsigned short) back;
	memcpy(stance->position, step->activation_pos, sizeof(stance->position));
	search->remote_approach[back] = (short) (step->seg + 1);
	gate->resolved = 1;
	reach(search, gate->from, gate->to, FIRST_REMOTE_DOOR + back, gate->exits);
}

static int current_switch_link(const level_metadata_scan_view *view, int source, int barrier);

/* Approaching the pickup from the opposite side changes flood order.
 * Keep authored source order across searches without renumbering any
 * paired door actions. Each call consumes one of at most 64 links. */
static guidebot_switch_candidate next_guided_candidate(guidebot_switch_search *scan)
{
	int best = scan->next_guided - 1;
	for (int i = best + 1; i < scan->count; ++i)
		if (!(scan->guided_tried[i / 8] & (1u << (i % 8))) && scan->candidates[i].source < scan->candidates[best].source)
			best = i;
	scan->guided_tried[best / 8] |= 1u << (best % 8);
	for (int i = scan->next_guided - 1; i < scan->count && (scan->guided_tried[i / 8] & (1u << (i % 8))); ++i)
		++scan->next_guided;
	return scan->candidates[best];
}

/* A linked face may be on the far side. Only use the reciprocal
 * closed wall named by the live open-wall effect. */
static int guided_face(const level_metadata_scan_view *view, const guidebot_trigger_gate *gate, int source)
{
	const int wall = view->wall_num(view->user, gate->from, gate->side);
	if (wall < 0 || wall >= view->num_walls || gate->reverse < 0 ||
	    view->wall_type(view->user, wall) != view->wall_type_closed)
		return wall;
	const int trigger = current_switch_link(view, source, wall);
	if (trigger < 0)
		return -1;
	const int count = view->trigger_link_count(view->user, trigger);
	if (count <= 0 || count > LEVEL_METADATA_MAX_ROUTE_LINKS)
		return -1;
	int candidate = -1;
	for (int i = 0; i < count; ++i) {
		const int room = view->trigger_link_segment(view->user, trigger, i);
		const int side = view->trigger_link_side(view->user, trigger, i);
		if (room == gate->from && side == gate->side)
			return wall;
		if (room == gate->to && side == gate->reverse)
			candidate = view->wall_num(view->user, room, side);
	}
	return candidate >= 0 && candidate < view->num_walls && view->wall_type(view->user, candidate) == view->wall_type_closed ? candidate : -1;
}

/* Only issue the earlier action. A fresh search must retrace the
 * launch after the actual contact and after any supply collection. */
static void try_guided_contact(const level_metadata_scan_view *view, guidebot_goal_search *search,
                               guidebot_trigger_gate *gate, int wall, int room, int source,
                               const level_metadata_route_step *contact)
{
	const int w = contact->wall_num;
	if (w < 0 || w >= view->num_walls || w == source || !search->contact_action[w] ||
	    !view->wall_side || !view->wall_segment ||
	    view->wall_is_shootable_trigger(view->user, w) || view->wall_segment(view->user, w) != contact->seg ||
	    view->wall_side(view->user, w) != contact->side || !search->prepared)
		return;
	const int t = view->wall_trigger(view->user, w);
	if (t < 0 || t >= view->num_triggers || t >= LEVEL_METADATA_MAX_TRIGGERS || t != contact->trigger_num || guidebot_trigger_is_spent(view, t) ||
	    (view->trigger_is_pending && view->trigger_is_pending(view->user, t)) ||
	    level_metadata_trigger_effect_type(view, t) != view->trigger_type_open_wall ||
	    contact->opened_link_count != 1 || view->trigger_link_count(view->user, t) != 1 ||
	    view->trigger_link_segment(view->user, t, 0) != contact->opened_link_seg[0] ||
	    view->trigger_link_side(view->user, t, 0) != contact->opened_link_side[0])
		return;
	const level_metadata_state *state = search->prepared;
	if (state->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS)
		return;
	const int first = search->contact_action[w] - 2;
	if (first >= FIRST_TRANSPORT &&
	    (first < FIRST_WALL || first >= FIRST_ROBOT || first - FIRST_WALL >= view->num_walls ||
	     view->wall_type(view->user, first - FIRST_WALL) != view->wall_type_blastable))
		return;
	if ((gate->first_action >= 0 && gate->first_action != first) || first != search->first_action[room] ||
	    first != search->first_action[contact->seg] || first == FIRST_SWITCH + source || first == FIRST_SWITCH + w)
		return;
	for (int i = 1; i + 2 < state->route_step_count; ++i) {
		if (&state->route_steps[i] != contact)
			continue;
		const int pickup = contact[1].seg;
		if (contact[1].kind != LEVEL_METADATA_ROUTE_POWERUP || !contact[2].requires_guided_missile || contact[2].wall_num != source || contact[2].seg != room ||
		    pickup < 0 || pickup >= view->num_segments || search->distance[pickup] < 0 ||
		    search->first_action[pickup] != first)
			return;
		search->observed_wall[w] = search->observed_trigger[t] = 1;
		const int action = first < 0 ? FIRST_SWITCH + w : first;
		gate->resolved = 1;
		open_contact(search, wall, action);
		reach(search, gate->from, gate->to, action, gate->exits);
		return;
	}
}

/* A second shot is a dependency, never an instruction to
 * proceed through a closed door. Both doors must stay open, and
 * neither launch may rely on reaching the far side first. */
static int persistent_guided_door(const level_metadata_scan_view *view, int source, int wall)
{
	if (source < 0 || source >= view->num_walls || wall < 0 || wall >= view->num_walls ||
	    !view->wall_flags || view->wall_type(view->user, wall) != view->wall_type_door ||
	    !view->wall_is_shootable_trigger(view->user, source))
		return 0;
	const int t = view->wall_trigger(view->user, source);
	return t >= 0 && t < view->num_triggers && !guidebot_trigger_is_spent(view, t) &&
	       (!view->trigger_is_pending || !view->trigger_is_pending(view->user, t)) &&
	       level_metadata_trigger_effect_type(view, t) == view->trigger_type_open_door &&
	       (view->wall_flags(view->user, wall) & (view->wall_flag_door_auto | view->wall_flag_door_locked | view->wall_flag_door_opened)) == view->wall_flag_door_locked;
}

static int guided_followup(const level_metadata_scan_view *view, guidebot_goal_search *search, int source, int index)
{
	if (!search->guided_pair || !search->guided_approach || index < 0 || index >= search->gate_count ||
	    search->guided_gate < 0 || search->guided_gate >= view->num_walls)
		return 0;
	const guidebot_trigger_gate *gate = &search->gates[index];
	const int wall = view->wall_num(view->user, gate->from, gate->side);
	const int partition = view->wall_type(view->user, search->guided_gate) == view->wall_type_closed;
	if (partition) {
		if (current_switch_link(view, search->guided_source, search->guided_gate) < 0 ||
		    source < 0 || source >= view->num_walls || !view->wall_is_shootable_trigger(view->user, source))
			return 0;
		const int t = view->wall_trigger(view->user, source);
		if (t < 0 || t >= view->num_triggers || guidebot_trigger_is_spent(view, t) ||
		    (view->trigger_is_pending && view->trigger_is_pending(view->user, t)) ||
		    level_metadata_trigger_effect_type(view, t) != view->trigger_type_unlock_door ||
		    !opener_matches_gate(view, t, wall, wall)) return 0;
		/* An unlock only edits the named face. The reverse side
		 * alone is insufficient even if it shares a wall index. */
		const int links = view->trigger_link_count(view->user, t);
		if (links < 1 || links > LEVEL_METADATA_MAX_ROUTE_LINKS) return 0;
		int link = 0;
		while (link < links && (view->trigger_link_segment(view->user, t, link) != gate->from ||
		                        view->trigger_link_side(view->user, t, link) != gate->side)) ++link;
		if (link == links) return 0;
	} else if (!persistent_guided_door(view, search->guided_source, search->guided_gate) ||
	           !persistent_guided_door(view, source, wall)) return 0;
	if (wall == search->guided_gate ||
	    guidebot_route_entry_rule(view, gate->from, gate->side, 0) != LEVEL_METADATA_ENTRY_NORMAL ||
	    guidebot_route_entry_rule(view, gate->from, gate->side, 1) != LEVEL_METADATA_ENTRY_NORMAL ||
	    !search->guided_pair(search->guided_source, source))
		return 0;
	int room = -1, supply = 0;
	const level_metadata_route_step *step = search->guided_approach(source, wall, search->observed_wall, &room, &supply);
	return step && room >= 0 && room < view->num_segments && search->distance[room] >= 0 &&
	       search->first_action[room] == search->guided_first && (step->seg == room || (partition && step->kind == LEVEL_METADATA_ROUTE_POWERUP)) && supply == search->guided_supply &&
	       (step->kind == LEVEL_METADATA_ROUTE_POWERUP || (step->kind == LEVEL_METADATA_ROUTE_TRIGGER &&
	                                                       step->requires_guided_missile && step->wall_num == source));
}

/* Either already accessible, or behind an unkeyed hidden door
 * the command can actually identify from this side. */
static int guided_pack_access(const level_metadata_scan_view *view, int first)
{
	return first < 0 || (first >= FIRST_WALL && first < FIRST_ROBOT && first - FIRST_WALL < view->num_walls &&
	                     local_wall_action(view, first - FIRST_WALL) == LEVEL_METADATA_ROUTE_HIDDEN_DOOR);
}

/* A supply may already be accessible while the player still needs
 * an earlier action to get to a timed door. The launch must be on
 * that exact approach, never across the door or behind a different
 * prerequisite. */
static int guided_supply_ready(const level_metadata_scan_view *view, const guidebot_goal_search *search,
                               int source, int wall, int first, int room, const level_metadata_route_step *step)
{
	if (first < 0 || step->kind != LEVEL_METADATA_ROUTE_POWERUP || step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP ||
	    search->first_action[step->seg] >= 0 || wall < 0 || wall >= view->num_walls || !view->wall_flags ||
	    view->wall_type(view->user, wall) != view->wall_type_door || view->wall_segment(view->user, wall) != room ||
	    !(view->wall_flags(view->user, wall) & view->wall_flag_door_auto))
		return 0;
	const int trigger = view->wall_trigger(view->user, source);
	return trigger >= 0 && trigger < view->num_triggers && !guidebot_trigger_is_spent(view, trigger) &&
	       level_metadata_trigger_effect_type(view, trigger) == view->trigger_type_open_door;
}

/* A prepared opening grants only the linked edge. Its launch point and
 * any required supply must be accessible before crossing that edge. */
static void try_guided_opener(const level_metadata_scan_view *view, guidebot_goal_search *search, int index, int source)
{
	guidebot_trigger_gate *gate = &search->gates[index];
	const int first = gate->first_action;
	if (!gate->resolved && search->guided_pair && search->guided_gate >= 0 && search->guided_next < 0 &&
	    first == FIRST_GUIDED + search->guided_source && source != search->guided_source) {
		const int wall = view->wall_num(view->user, gate->from, gate->side);
		if (guided_followup(view, search, source, index)) {
			search->guided_next = (short) source;
			search->guided_next_gate = (short) index;
			gate->resolved = 1;
			open_contact(search, wall, FIRST_GUIDED_PAIR);
			reach(search, gate->from, gate->to, FIRST_GUIDED_PAIR, gate->exits);
		}
		return;
	}
	const int rebound = first == FIRST_PHOENIX && search->phoenix_goal > 0;
	if (!search->guided_approach || gate->resolved || (!rebound && first >= FIRST_TRANSPORT && (first < FIRST_WALL || first >= FIRST_ROBOT)) || search->guided_supply ||
	    first == FIRST_SWITCH + source || (first < 0 && search->remote.stance_count >= GUIDEBOT_SWITCH_SOURCES) ||
	    !view->wall_is_shootable_trigger(view->user, source))
		return;
	const int wall = guided_face(view, gate, source);
	if (wall < 0 || wall >= view->num_walls)
		return;
	const int closed = view->wall_type(view->user, wall) == view->wall_type_closed;
	const int prior = first >= FIRST_WALL && first < FIRST_ROBOT && first - FIRST_WALL < view->num_walls
	                      ? local_wall_action(view, first - FIRST_WALL)
	                      : -1;
	const int hidden = prior == LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	const int timed = !closed && view->wall_flags && (view->wall_flags(view->user, wall) & view->wall_flag_door_auto);
	const int earlier = timed && (rebound || prior == LEVEL_METADATA_ROUTE_BLASTABLE_WALL);
	if (first >= 0 && !closed) {
		/* Publish only a common prerequisite for the door, the
		 * pickup and the launch. Recheck all three after it. */
		if ((!hidden && !earlier && first >= FIRST_TRANSPORT) ||
		    view->wall_type(view->user, wall) != view->wall_type_door)
			return;
		const int trigger = view->wall_trigger(view->user, source);
		const int type = level_metadata_trigger_effect_type(view, trigger);
		if ((type != view->trigger_type_unlock_door && type != view->trigger_type_open_door) ||
		    ((first < FIRST_SWITCH || earlier) && type != view->trigger_type_open_door) ||
		    !opener_matches_gate(view, trigger, wall, wall))
			return;
	}
	for (int actor = 0; actor <= 1; ++actor) {
		const int rule = guidebot_route_entry_rule(view, gate->from, gate->side, actor);
		if (rule != LEVEL_METADATA_ENTRY_NORMAL &&
		    !(rule == LEVEL_METADATA_ENTRY_CLOSED && closed && current_switch_link(view, source, wall) >= 0))
			return;
	}
	int room = -1;
	search->guided_source = source;
	const level_metadata_route_step *step = search->guided_approach(source, wall, search->observed_wall, &room, &search->guided_supply);
	if (!step || room < 0 || room >= view->num_segments || search->distance[room] < 0 ||
	    step->seg < 0 || step->seg >= view->num_segments || search->distance[step->seg] < 0)
		return;
	if (closed && step->kind == LEVEL_METADATA_ROUTE_TRIGGER &&
	    step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER) {
		try_guided_contact(view, search, gate, wall, room, source, step);
		return;
	}
	/* A destructible barrier can obstruct a launch through a grate.
	 * Only publish a shared earlier wall action. Never assume the
	 * barrier is down when issuing the launch itself. */
	const int covered = closed && step->kind == LEVEL_METADATA_ROUTE_BLASTABLE_WALL &&
	                    step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL &&
	                    step->activation_pos_valid && step->aim_pos_valid;
	/* The pack and launch can have different entrances. Do not
	 * issue that detour unless the second switch is proved too. */
	const int staged = closed && search->guided_pair && room == gate->from && (hidden || first < 0) &&
	                   ((step->kind == LEVEL_METADATA_ROUTE_POWERUP && step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP &&
	                     guided_pack_access(view, search->first_action[step->seg])) ||
	                    (step->kind == LEVEL_METADATA_ROUTE_TRIGGER && step->requires_guided_missile && step->wall_num == source));
	if ((earlier && room != gate->from) || (first >= FIRST_TRANSPORT && !(closed ? staged || (covered && (hidden || prior == LEVEL_METADATA_ROUTE_BLASTABLE_WALL)) : (hidden || earlier))) ||
	    search->first_action[room] != first || (!staged && search->first_action[step->seg] != first && !guided_supply_ready(view, search, source, wall, first, room, step)))
		return;
	if (step->kind != LEVEL_METADATA_ROUTE_POWERUP && (step->wall_num < 0 || step->wall_num >= view->num_walls || step->seg != room))
		return;
	if (first < 0 && step->kind != LEVEL_METADATA_ROUTE_POWERUP) {
		guidebot_switch_stance *stance = &search->remote.stances[search->remote.stance_count++];
		stance->source = (unsigned short) step->wall_num;
		memcpy(stance->position, step->activation_pos, sizeof(stance->position));
		search->remote_approach[step->wall_num] = (short) (room + 1);
	}
	search->guided_first = first;
	search->guided_gate = wall;
	gate->resolved = 1;
	open_contact(search, wall, FIRST_GUIDED + source);
	reach(search, gate->from, gate->to, FIRST_GUIDED + source, gate->exits);
}

/* Enumerate one live reverse link, or resume one newly unlocked link.
 * A link waits at most once for its room and once for a contact face. */
static void visit_opener(const level_metadata_scan_view *view, guidebot_goal_search *search)
{
	++search->examined_openers;
	if (search->ready) {
		guidebot_gate_link *last = &search->links[search->ready - 1];
		const int link = last->next;
		const guidebot_gate_link entry = search->links[link - 1];
		if (link == search->ready)
			search->ready = 0;
		else
			last->next = entry.next;
		if (entry.source == LEVEL_METADATA_MAX_WALLS)
			try_robot_unlock(view, search, entry.gate, link);
		else
			try_opener(view, search, entry.gate, entry.source, link);
		return;
	}
	const int index = search->next_gate;
	const guidebot_trigger_gate *gate = &search->gates[index];
	/* A transport has no reverse face at its landing. Defer it until
	 * ordinary rooms have drained, just like a door with a known action. */
	if (gate->reverse < 0) {
		++search->next_gate;
		reach(search, gate->from, gate->to, gate->first_action, gate->exits);
		return;
	}
	/* A control panel with no contact crossing and no direct activation
	 * may be linked by a reachable master. Inspect one indexed parent per
	 * work unit. Do not walk arbitrary trigger chains or cycles. */
	if (search->opening_panel) {
		const int panel = search->opening_panel - 1;
		const int source = gate->resolved ? -1 : view->next_linked_trigger_wall(view->user, view->wall_segment(view->user, panel), view->wall_side(view->user, panel), &search->master_cursor);
		if (source < 0 || source >= view->num_walls) {
			search->opening_panel = 0;
			return;
		}
		const int root = view->wall_trigger(view->user, source);
		if (root < 0 || root >= view->num_triggers || root >= LEVEL_METADATA_MAX_TRIGGERS)
			return;
		search->observed_trigger[root] = 1;
		search->observed_wall[source] = 1;
		if (guidebot_trigger_is_spent(view, root))
			return;
		const int child = view->live_master_opening_child(view->user, root, search->observed_trigger);
		if (child < 0 || child == root || child != view->wall_trigger(view->user, panel))
			return;
		search->master_effect[root] = (unsigned short) (child + 1);
		try_opener(view, search, index, source, 0);
		return;
	}
	const int room = search->face ? gate->to : gate->from;
	const int side = search->face ? gate->reverse : gate->side;
	const int indexed = view->next_linked_trigger_wall && view->wall_trigger && view->wall_is_shootable_trigger &&
	                    view->trigger_type && view->trigger_link_count && view->trigger_link_segment && view->trigger_link_side;
	const int source = gate->resolved || !indexed ? -1 : view->next_linked_trigger_wall(view->user, room, side, &search->opener);
	if (source < 0 || source >= view->num_walls) {
		search->opener = 0;
		if (gate->resolved || search->face || !indexed) {
			if (!gate->resolved)
				try_local_wall(view, search, gate);
			try_robot_unlock(view, search, index, 0);
			try_remote_door(view, search, index, -1, DOOR_ORDINARY);
			++search->next_gate;
			search->face = 0;
		} else
			search->face = 1;
		return;
	}
	const int trigger = view->wall_trigger(view->user, source);
	if (trigger < 0 || trigger >= view->num_triggers || trigger >= LEVEL_METADATA_MAX_TRIGGERS)
		return;
	search->observed_wall[source] = 1;
	search->observed_trigger[trigger] = 1;
	const int wall = view->wall_num(view->user, room, side);
	if (!opener_matches_gate(view, trigger, wall, view->wall_num(view->user, gate->from, gate->side))) {
		if (search->face && level_metadata_trigger_effect_type(view, trigger) == view->trigger_type_unlock_door)
			try_remote_door(view, search, index, source, DOOR_ORDINARY);
		return;
	}
	/* A delayed switch is already armed. Its eventual action or a change
	 * to its eligibility will wake this search. Keep other openers live. */
	if (view->trigger_is_pending && view->trigger_is_pending(view->user, trigger)) {
		search->waiting_for_opening = 1;
		return;
	}
	if (view->live_master_opening_child && view->wall_type(view->user, source) == view->wall_type_overlay &&
	    !view->wall_is_shootable_trigger(view->user, source)) {
		const int panel_room = view->wall_segment(view->user, source);
		const int panel_side = view->wall_side(view->user, source);
		if (panel_room >= 0 && panel_room < view->num_segments && panel_side >= 0 && panel_side < LEVEL_METADATA_MAX_SIDES &&
		    view->segment_child(view->user, panel_room, panel_side) < 0) {
			search->opening_panel = source + 1;
			search->master_cursor = 0;
			return;
		}
	}
	const int before = search->remote.count;
	try_opener(view, search, index, source, 0);
	/* Give ordinary remote activation priority over fetching a powerup
	 * for a solid barrier. Reuse the bounded rejected-source list. */
	if (search->guided_approach && view->wall_type(view->user, wall) == view->wall_type_closed && view->live_switch_center_hit) {
		if (search->remote.count > before && !search->remote.next_guided)
			search->remote.next_guided = before + 1;
		return;
	}
	try_guided_opener(view, search, index, source);
}

static int current_switch_link(const level_metadata_scan_view *view, int source, int barrier)
{
	if (source < 0 || source >= view->num_walls || barrier < 0 || barrier >= view->num_walls ||
	    !view->wall_is_shootable_trigger(view->user, source))
		return -1;
	const int trigger = view->wall_trigger(view->user, source);
	if (trigger < 0 || trigger >= view->num_triggers || guidebot_trigger_is_spent(view, trigger) ||
	    (view->trigger_is_pending && view->trigger_is_pending(view->user, trigger)))
		return -1;
	const int type = level_metadata_trigger_effect_type(view, trigger);
	if (type == view->trigger_type_open_wall && view->wall_type(view->user, barrier) == view->wall_type_closed)
		return trigger;
	if (type != view->trigger_type_unlock_door || !opener_matches_gate(view, trigger, barrier, barrier) ||
	    view->trigger_link_count(view->user, trigger) != 1 ||
	    view->trigger_link_segment(view->user, trigger, 0) != view->wall_segment(view->user, barrier) ||
	    view->trigger_link_side(view->user, trigger, 0) != view->wall_side(view->user, barrier))
		return -1;
	return trigger;
}

/* Keep only poses already swept in the prepared pass. A keyed shot
 * before an unlock must match the planned pair, the real door hit and
 * the real projected switch hit from the very same position. */
static int paired_shot(const level_metadata_scan_view *view, guidebot_goal_search *search, int source,
                       int trigger, int *room, const int **position)
{
	*position = NULL;
	if (level_metadata_trigger_effect_type(view, trigger) != view->trigger_type_unlock_door)
		return search->switch_door(*room, source, NULL, search->observed_wall);
	const guidebot_switch_search *scan = &search->remote;
	if (!search->prepared || search->prepared->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS)
		return -1;
	for (unsigned int i = 0; i < scan->prepared_count; ++i) {
		const int index = scan->prepared_steps[i];
		if (scan->prepared_sources[i] != source || index < 2 || index >= search->prepared->route_step_count)
			continue;
		const level_metadata_route_step *step = &search->prepared->route_steps[index];
		const level_metadata_route_step *door = step - 1;
		if (step->trigger_num != trigger || step->wall_num != source || !step->activation_pos_valid ||
		    door->kind != LEVEL_METADATA_ROUTE_HIDDEN_DOOR || door->trigger_num >= 0 ||
		    door->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR ||
		    door->requires_guided_missile || door->requires_phoenix || door->requires_vulcan || !door->activation_pos_valid ||
		    door->seg != step->seg || memcmp(door->activation_pos, step->activation_pos, sizeof(step->activation_pos)) ||
		    step->seg < 0 || step->seg >= view->num_segments || search->distance[step->seg] < 0 ||
		    search->first_action[step->seg] >= 0 || search->seen_exits[step->seg] != ALL_EXITS)
			return -1;
		*room = step->seg;
		*position = step->activation_pos;
		const int hit = search->switch_door(*room, source, *position, search->observed_wall);
		return hit == door->wall_num ? hit : -1;
	}
	return -1;
}

/* Check both shots from a single independent approach. Even when
 * the shutter is open, the grille still separates the pilot from
 * the switch. A shot never grants passage through either face. */
static int check_grille_pair(const level_metadata_scan_view *view, guidebot_goal_search *search,
                             int barrier, int source, int *room, int *door, guidebot_switch_stance *stance, int *laser)
{
	if (!search->grille_flare || !view->wall_flags || !view->wall_keys) return 0;
	int blocker = 0;
	int stage = search->grille_flare(barrier, source, door, room, stance->position, stance->aim, search->observed_wall, &blocker);
	if (!stage && !blocker && search->screened_pair)
		stage = search->screened_pair(barrier, source, door, room, stance->position, stance->aim, search->observed_wall, laser);
	if (*room < 0 || *room >= view->num_segments || search->distance[*room] < 0 || search->seen_exits[*room] != ALL_EXITS ||
	    search->first_action[*room] >= 0 || *door < 0 || *door >= view->num_walls || *door == barrier ||
	    view->wall_type(view->user, *door) != view->wall_type_door || view->wall_keys(view->user, *door) != view->wall_key_none ||
	    (view->wall_flags(view->user, *door) & view->wall_flag_door_locked)) return 0;
	if (stage == GUIDEBOT_LINK_OPENING) search->waiting_for_opening = 1;
	if (!stage && blocker > 0) search->remote.return_blocker = blocker;
	return stage;
}

/* A failed switch shot can have a door in front of it. The
 * virtual edge still enters the switch's gate, never the firing ray.
 * Reuse the ordinary key queue to prevent a key behind its own gate. */
static void try_switch_door(const level_metadata_scan_view *view, guidebot_goal_search *search)
{
	guidebot_switch_search *scan = &search->remote;
	const int index = scan->next_pair++;
	const guidebot_switch_candidate entry = scan->candidates[index];
	guidebot_trigger_gate *gate = &search->gates[entry.gate];
	const int source = entry.source;
	++scan->work;
	if (gate->resolved || !view->wall_keys || search->seen_exits[gate->from] != ALL_EXITS)
		return;
	for (int i = 0; i < index; ++i)
		if (scan->candidates[i].gate == entry.gate && scan->candidates[i].source == entry.source)
			return;
	const int barrier = view->wall_num(view->user, gate->from, gate->side);
	const int trigger = current_switch_link(view, source, barrier);
	if (trigger < 0)
		return;
	int room = gate->from;
	const int *pose;
	if (search->grille_flare && gate->first_action < 0 && scan->stance_count < GUIDEBOT_SWITCH_SOURCES &&
	    view->wall_flags && (view->wall_flags(view->user, barrier) & view->wall_flag_door_locked) &&
	    level_metadata_trigger_effect_type(view, trigger) == view->trigger_type_unlock_door) {
		int shutter = -1, from = -1, laser = 0;
		guidebot_switch_stance *st = scan->stances + scan->stance_count;
		const int stage = check_grille_pair(view, search, barrier, source, &from, &shutter, st, &laser);
		if (stage == GUIDEBOT_SHUTTER_OPEN) {
			st->source = source;
			if (laser > 0) {
				scan->grille_laser = laser;
				scan->laser_stances |= 1u << scan->stance_count;
			} else
				scan->flare_stances |= 1u << scan->stance_count;
			scan->aimed_stances |= 1u << scan->stance_count++;
			search->remote_approach[source] = (short) (from + 1);
			try_opener(view, search, entry.gate, source, 0);
			return;
		}
		if (stage == GUIDEBOT_SHUTTER_CLOSED) {
			scan->paired_door[index] = (unsigned short) shutter;
			scan->paired_trigger[index] = (unsigned short) trigger;
			gate->resolved = 1;
			open_contact(search, barrier, FIRST_SWITCH_DOOR + index);
			reach(search, gate->from, gate->to, FIRST_SWITCH_DOOR + index, gate->exits);
			return;
		}
		if (stage == GUIDEBOT_LINK_OPENING) return;
	}
	const int door = paired_shot(view, search, source, trigger, &room, &pose);
	if (door < 0 || door >= view->num_walls)
		return;
	const int key = required_wall_key(view, door);
	if (key < 0)
		return;
	search->observed_keys |= 1 << key;
	gate->resolved = 1;
	if (!(search->keys & (1 << key))) {
		const guidebot_deferred_door deferred = { gate->from, gate->to, barrier, gate->first_action, (signed char) key, gate->exits };
		if (!admit_door(view, search, &deferred) && search->door_count < 2 * LEVEL_METADATA_MAX_WALLS) {
			search->doors[search->door_count++] = deferred;
			search->phase = SEARCH_OPENERS;
		}
		return;
	}
	scan->paired_door[index] = (unsigned short) door;
	scan->paired_trigger[index] = (unsigned short) trigger;
	const int first = gate->first_action < 0 ? FIRST_SWITCH_DOOR + index : gate->first_action;
	open_contact(search, barrier, first);
	reach(search, gate->from, gate->to, first, gate->exits);
}

/* Look back through the single entrance of a switch alcove. The
 * graph must already have accepted the local door shot, including
 * any earlier prerequisite needed to reach that firing position. */
static int alcove_door(const level_metadata_scan_view *view, const guidebot_goal_search *search, int source)
{
	if (!view->reverse_side || source < 0 || source >= view->num_walls || search->shot_checked[source] != 2 ||
	    search->remote_approach[source] > 0 || !view->wall_is_shootable_trigger(view->user, source))
		return -1;
	const int trigger = view->wall_trigger(view->user, source);
	if (guidebot_trigger_is_spent(view, trigger) ||
	    (view->trigger_is_pending && view->trigger_is_pending(view->user, trigger)))
		return -1;
	const int target = view->wall_segment(view->user, source);
	if (target < 0 || target >= view->num_segments || search->distance[target] < 0 || search->seen_exits[target] != ALL_EXITS)
		return -1;
	int entry = -1;
	for (int i = 0; i < LEVEL_METADATA_MAX_SIDES; ++i) {
		const int child = view->segment_child(view->user, target, i);
		if (child < 0)
			continue;
		if (entry >= 0 || child >= view->num_segments)
			return -1;
		entry = child;
	}
	if (entry < 0 || search->distance[entry] < 0 || search->distance[entry] + 1 != search->distance[target] ||
	    search->seen_exits[entry] != ALL_EXITS)
		return -1;
	const int side = view->reverse_side(view->user, target, entry);
	if (side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
		return -1;
	const int door = view->wall_num(view->user, entry, side);
	if (door < 0 || door >= view->num_walls || view->wall_trigger(view->user, door) >= 0 ||
	    local_wall_action(view, door) != LEVEL_METADATA_ROUTE_HIDDEN_DOOR ||
	    (search->shot_checked[door] != 1 && search->shot_checked[door] != SHOT_FROM_ENTRANCE))
		return -1;
	const int first = search->first_action[entry] < 0 ? FIRST_WALL + door : search->first_action[entry];
	if (first == FIRST_SWITCH + source || search->first_action[target] != first || search->contact_action[door] != first + 2)
		return -1;
	return door;
}

/* A switch behind a grille can open that same grille. A separate
 * switch must first unlock the hidden door in the line of sight.
 * Require the exact ordered links and independent access to both
 * positions, then re-evaluate on each real wall change. */
static int try_shutter(const level_metadata_scan_view *view, guidebot_goal_search *search,
                       guidebot_trigger_gate *gate, int index, int source)
{
	guidebot_switch_search *scan = &search->remote;
	if (!search->shutter || !view->side_center || !search->prepared || index < 3 || index >= search->prepared->route_step_count ||
	    index >= LEVEL_METADATA_MAX_ROUTE_STEPS || !view->wall_flags || !view->wall_keys || gate->resolved ||
	    gate->first_action >= 0 || scan->stance_count >= GUIDEBOT_SWITCH_SOURCES ||
	    scan->alcove_trials >= GUIDEBOT_SWITCH_SOURCES)
		return 0;
	const level_metadata_route_step *shot = search->prepared->route_steps + index;
	const level_metadata_route_step *step = shot - 1, *prior = shot - 2;
	const int room = gate->from, door = step->wall_num, unlock = prior->wall_num;
	if (shot->seg != room || shot->wall_num != source || step->seg != room ||
	    search->first_action[room] >= 0 || search->seen_exits[room] != ALL_EXITS ||
	    step->kind != LEVEL_METADATA_ROUTE_HIDDEN_DOOR || step->trigger_num >= 0 ||
	    step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR ||
	    step->requires_guided_missile || step->requires_phoenix || step->requires_vulcan ||
	    door < 0 || door >= view->num_walls || view->wall_segment(view->user, door) != gate->to ||
	    !unkeyed_hidden_door(view, door) || prior->kind != LEVEL_METADATA_ROUTE_TRIGGER ||
	    prior->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ||
	    prior->requires_guided_missile || prior->requires_phoenix || prior->requires_vulcan ||
	    unlock < 0 || unlock >= view->num_walls || unlock == source || prior->seg != view->wall_segment(view->user, unlock))
		return 0;
	const int barrier = view->wall_num(view->user, room, gate->side);
	if (barrier < 0 || barrier >= view->num_walls || view->wall_type(view->user, barrier) != view->wall_type_closed ||
	    shot->trigger_num < 0 || current_switch_link(view, source, barrier) != shot->trigger_num ||
	    !opener_matches_gate(view, shot->trigger_num, barrier, barrier))
		return 0;
	const int locked = view->wall_flags(view->user, door) & view->wall_flag_door_locked;
	if (locked) {
		const int u = prior->seg;
		int center[3];
		if (u < 0 || u >= view->num_segments || search->distance[u] < 0 || search->seen_exits[u] != ALL_EXITS ||
		    search->first_action[u] >= 0 || prior->trigger_num < 0 || prior->trigger_num >= LEVEL_METADATA_MAX_TRIGGERS ||
		    current_switch_link(view, unlock, door) != prior->trigger_num ||
		    !view->segment_center(view->user, u, center) ||
		    !view->live_switch_center_hit(view->user, u, center, unlock, search->observed_wall) ||
		    !clear_from_room_center(view, search, u, unlock))
			return 0;
		search->observed_trigger[prior->trigger_num] = 1;
		search->observed_wall[unlock] = 1;
	}
	++scan->alcove_trials;
	guidebot_switch_stance *stance = &scan->stances[scan->stance_count];
	const int stage = search->shutter(room, door, source, locked ? unlock : -1, search->observed_wall, stance->position);
	if (stage == GUIDEBOT_SHUTTER_OPEN && !locked) {
		stance->source = source;
		scan->flare_stances |= 1u << scan->stance_count;
		++scan->stance_count;
		search->remote_approach[source] = (short) (room + 1);
		scan->next = 0;
		return 1;
	}
	if (stage != GUIDEBOT_SHUTTER_CLOSED)
		return 0;
	if (!locked) {
		if (local_wall_action(view, door) < 0 ||
		    !view->side_center(view->user, gate->to, view->wall_side(view->user, door), stance->aim))
			return 0;
		stance->source = door;
		scan->aimed_stances |= 1u << scan->stance_count;
		++scan->stance_count;
		search->shot_checked[door] = SHOT_FROM_ENTRANCE;
		search->remote_approach[door] = (short) (room + 1);
	}
	if (locked)
		scan->flare_switch = unlock + 1;
	const int first = locked ? FIRST_SWITCH + unlock : FIRST_WALL + door;
	gate->resolved = 1;
	open_contact(search, barrier, first);
	reach(search, room, gate->to, first, gate->exits);
	return 1;
}
static void try_alcove_switch(const level_metadata_scan_view *view, guidebot_goal_search *search)
{
	guidebot_switch_search *scan = &search->remote;
	const int index = scan->next_alcove++;
	const guidebot_switch_candidate entry = scan->candidates[index];
	guidebot_trigger_gate *gate = &search->gates[entry.gate];
	const int stage = scan->alcove_check;
	const int offset = stage > GUIDEBOT_ALCOVE_ENTRY;
	const int check = offset ? stage - GUIDEBOT_ALCOVE_ENTRY - 1 : stage;
	scan->alcove_check = GUIDEBOT_ALCOVE_BLOCKER;
	++scan->work;
	if (gate->resolved || gate->first_action == FIRST_SWITCH + entry.source || search->seen_exits[gate->from] != ALL_EXITS)
		return;
	for (int i = 0; i < index; ++i)
		if (scan->candidates[i].gate == entry.gate && scan->candidates[i].source == entry.source)
			return;
	const int door = alcove_door(view, search, entry.source);
	if (door < 0)
		return;
	const int room = search->remote_approach[door] > 0 ? search->remote_approach[door] - 1 : view->wall_segment(view->user, door);
	if (room < 0 || room >= view->num_segments || search->distance[room] < 0 || search->seen_exits[room] != ALL_EXITS)
		return;
	const int front = view->wall_segment(view->user, door);
	/* The door can be opened from the preceding room while its
	 * switch is visible only just inside the narrow approach.
	 * Retry each stage at most once after proving the hull sweep. */
	if (check == GUIDEBOT_ALCOVE_ENTRY) {
		if (!view->live_switch_entry_pose || front < 0 || front >= view->num_segments ||
		    search->distance[room] + 1 != search->distance[front] || search->first_action[room] != search->first_action[front])
			return;
		const int side = view->reverse_side(view->user, room, front);
		if (side < 0 || side >= LEVEL_METADATA_MAX_SIDES ||
		    !view->live_switch_entry_pose(view->user, front, side, scan->alcove_pose, search->observed_wall))
			return;
		scan->alcove_check = stage + 1;
		scan->next_alcove = index;
		return;
	}
	if (check == GUIDEBOT_ALCOVE_BLOCKER && !offset)
		++scan->alcove_trials;
	if (!search->alcove_shot(room, entry.source, door, check, offset ? scan->alcove_pose : NULL, search->observed_wall)) {
		if (!offset && room != front && check != GUIDEBOT_ALCOVE_DOOR) {
			scan->alcove_check = GUIDEBOT_ALCOVE_ENTRY;
			scan->next_alcove = index;
		}
		return;
	}
	if (check != GUIDEBOT_ALCOVE_EMITTER) {
		/* Check each launch or contact in a separate billed work item. */
		scan->alcove_check = stage + 1;
		scan->next_alcove = index;
		return;
	}
	/* Only publish actions already proved on this side of the door.
	 * Passage changes must reprove the switch from the live pose. */
	const int first = gate->first_action >= 0 ? gate->first_action : search->contact_action[door] - 2;
	gate->resolved = 1;
	open_contact(search, view->wall_num(view->user, gate->from, gate->side), first);
	reach(search, gate->from, gate->to, first, gate->exits);
}

static int try_remote_position(const level_metadata_scan_view *view, guidebot_goal_search *search, int source, int room)
{
	guidebot_switch_search *scan = &search->remote;
	if (search->distance[room] < 0 || search->seen_exits[room] != ALL_EXITS) {
		/* Each source visits a room at most once. Woken entries have
		 * full access, so no saved position can be enqueued twice. */
		if (scan->saved >= sizeof(scan->approaches) / sizeof(scan->approaches[0]))
			return 0;
		unsigned short *list = &scan->waiting[room % GUIDEBOT_SWITCH_LINKS];
		guidebot_waiting_approach *entry = &scan->approaches[scan->saved++];
		entry->room = (unsigned short) room;
		entry->source = (unsigned short) source;
		entry->next = *list;
		*list = scan->saved;
		return 0;
	}
	int position[3];
	if (search->first_action[room] == FIRST_SWITCH + source || scan->trials >= GUIDEBOT_SWITCH_TRIALS ||
	    !view->segment_center(view->user, room, position))
		return 0;
	++scan->trials;
	if (!view->live_switch_center_hit(view->user, room, position, source, search->observed_wall)) {
		const int grille = search->grille_shot && search->first_action[room] < 0 &&
		                   level_metadata_trigger_effect_type(view, view->wall_trigger(view->user, source)) == view->trigger_type_unlock_door;
		if (grille)
			scan->grille_candidate = 1;
		if (view->live_switch_entry_pose && (search->distance[room] > 0 || grille) && scan->entry_count < GUIDEBOT_SWITCH_TRIALS) {
			guidebot_switch_entry *entry = &scan->entries[scan->entry_count++];
			entry->room = (unsigned short) room;
			entry->source = (unsigned short) source;
		}
		return 0;
	}
	search->remote_approach[source] = (short) (room + 1);
	return 1;
}

/* Prefer all ordinary center hits. Use at most one full-ship sweep per
 * missed center along an already reachable path, with the same first
 * action on both sides. Never infer access from visibility alone. */
static void visit_switch_entry(const level_metadata_scan_view *view, guidebot_goal_search *search, int outside)
{
	guidebot_switch_search *scan = &search->remote;
	const int check = scan->outside_check;
	scan->outside_check = 0;
	const guidebot_switch_entry entry = scan->entries[outside ? scan->outside_entry++ : scan->next_entry++];
	const int source = entry.source, room = entry.room;
	if (!view->live_switch_entry_pose || source >= view->num_walls || search->remote_approach[source] >= 0 ||
	    search->shot_checked[source] == 1 || scan->trials >= GUIDEBOT_SWITCH_TRIALS || scan->stance_count >= GUIDEBOT_SWITCH_SOURCES ||
	    !view->wall_is_shootable_trigger(view->user, source) || guidebot_trigger_is_spent(view, view->wall_trigger(view->user, source)))
		return;
	for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
		const int other = view->segment_child(view->user, room, side);
		if (other < 0 || other >= view->num_segments || search->distance[other] < 0 ||
		    search->distance[other] + 1 != search->distance[room] || search->seen_exits[other] != ALL_EXITS ||
		    search->first_action[other] != search->first_action[room])
			continue;
		guidebot_switch_stance *stance = &scan->stances[scan->stance_count];
		if (outside) {
			if (view->trigger_is_pending && view->trigger_is_pending(view->user, view->wall_trigger(view->user, source)))
				return;
			/* An entrance can be too short even for a straddling pose.
			 * Keep the ship back in the known predecessor and charge
			 * its sweep, center ray and emitter to separate work items. */
			if (!check)
				++scan->outside_trials;
			const int ok = check == 1
			                   ? view->live_switch_center_hit(view->user, other, stance->position, source, search->observed_wall)
			                   : search->outside_shot(room, side, source, stance->position, check == 2, search->observed_wall);
			if (!ok)
				return;
			if (check < 2) {
				scan->outside_check = check + 1;
				--scan->outside_entry;
				return;
			}
			++scan->trials;
			scan->flare_stances |= 1u << scan->stance_count;
			stance->source = source;
			++scan->stance_count;
			search->remote_approach[source] = (short) (other + 1);
			scan->next = 0;
			return;
		}
		if (!view->live_switch_entry_pose(view->user, room, side, stance->position, search->observed_wall))
			return;
		++scan->trials;
		if (view->live_switch_center_hit(view->user, room, stance->position, source, search->observed_wall)) {
			stance->source = source;
			++scan->stance_count;
			search->remote_approach[source] = (short) (room + 1);
			scan->next = 0;
		}
		return;
	}
}

/* A shutter can close on the return trip, leaving an unlock panel
 * visible only through a grate. Try the near half of a free adjoining
 * room. Each sweep, opaque hit and emitter check is separately charged. */
static void visit_grille(const level_metadata_scan_view *view, guidebot_goal_search *search)
{
	guidebot_switch_search *scan = &search->remote;
	const guidebot_switch_entry entry = scan->entries[scan->grille_entry];
	const int room = entry.room, source = entry.source;
	const int check = scan->grille_check;
	const int cover = scan->grille_source == source + 1 ? scan->grille_wall : -1;
	scan->grille_check = 0;
	if (source >= view->num_walls || search->remote_approach[source] >= 0 ||
	    search->shot_checked[source] == 1 || search->first_action[room] >= 0 ||
	    !view->wall_is_shootable_trigger(view->user, source))
		goto next_entry;
	const int trigger = view->wall_trigger(view->user, source);
	if (trigger < 0 || trigger >= view->num_triggers || guidebot_trigger_is_spent(view, trigger) ||
	    level_metadata_trigger_effect_type(view, trigger) != view->trigger_type_unlock_door ||
	    (view->trigger_is_pending && view->trigger_is_pending(view->user, trigger)))
		goto next_entry;
	int grate = 0;
	for (int i = 0; i < LEVEL_METADATA_MAX_SIDES; ++i) {
		const int wall = view->wall_num(view->user, room, i);
		const int child = view->segment_child(view->user, room, i);
		if (wall >= 0 && wall < view->num_walls && child >= 0 && child < view->num_segments &&
		    search->distance[child] < 0 && view->wall_type(view->user, wall) == view->wall_type_closed)
			grate = 1;
	}
	if (!grate)
		goto next_entry;
	for (; scan->grille_side < LEVEL_METADATA_MAX_SIDES; ++scan->grille_side) {
		const int side = scan->grille_side;
		const int other = view->segment_child(view->user, room, side);
		if (other < 0 || other >= view->num_segments || search->distance[other] < 0 ||
		    search->first_action[other] >= 0 || search->seen_exits[other] != ALL_EXITS ||
		    !view->side_is_flyable(view->user, room, side)) {
			if (check)
				goto next_entry;
			continue;
		}
		if (!check)
			++scan->grille_trials;
		guidebot_switch_stance *stance = &scan->stances[scan->stance_count];
		const int ok = check == 1
		                   ? view->live_switch_center_hit(view->user, other, stance->position, source, search->observed_wall)
		                   : search->grille_shot(room, side, source, cover, stance->position, check ? &scan->grille_laser : NULL, search->observed_wall);
		if (!ok) {
			++scan->grille_side;
			return;
		}
		if (check < 2) {
			scan->grille_check = cover >= 0 ? 2 : check + 1;
			return;
		}
		++scan->trials;
		if (cover >= 0) {
			guidebot_trigger_gate *gate = &search->gates[scan->grille_gate];
			const int contact = scan->grille_first - FIRST_SWITCH;
			if (contact < 0 || contact >= view->num_walls)
				goto next_entry;
			const int trigger_num = view->wall_trigger(view->user, contact);
			if (!gate->resolved && trigger_num >= 0 && trigger_num < view->num_triggers &&
			    !guidebot_trigger_is_spent(view, trigger_num) &&
			    (!view->trigger_is_pending || !view->trigger_is_pending(view->user, trigger_num))) {
				gate->resolved = 1;
				open_contact(search, view->wall_num(view->user, gate->from, gate->side), scan->grille_first);
				reach(search, gate->from, gate->to, scan->grille_first, gate->exits);
			}
			scan->grille_candidate = 0;
			break;
		}
		scan->laser_stances |= 1u << scan->stance_count;
		stance->source = source;
		++scan->stance_count;
		search->remote_approach[source] = (short) (other + 1);
		scan->next = 0;
		break;
	}
next_entry:
	scan->grille_side = 0;
	++scan->grille_entry;
}

/* A recessed panel can be visible through a passage too small to fly.
 * Only consider the closed pair at the sole entrance to that recess. */
static int switch_cover(const level_metadata_scan_view *view, guidebot_goal_search *search, int source)
{
	const int target = view->wall_segment(view->user, source);
	if (!search->after_open || !view->reverse_side || !view->side_is_flyable ||
	    !view->wall_is_shootable_trigger(view->user, source) ||
	    view->wall_type(view->user, source) != view->wall_type_overlay ||
	    target < 0 || target >= view->num_segments || search->distance[target] >= 0)
		return -1;
	return recess_cover(view, search, source, -1);
}

/* When the sole entrance to a recessed switch blocks the adjacent
 * shot, check its first indexed opener before trying distant positions.
 * Both shots must be possible without flying into the recess. */
static int try_partition_switch(const level_metadata_scan_view *view, guidebot_goal_search *search, int source, int room)
{
	guidebot_switch_search *scan = &search->remote;
	if (!view->wall_type || !view->next_linked_trigger_wall || !view->trigger_link_count ||
	    !view->trigger_link_segment || !view->trigger_link_side || scan->closer_links >= GUIDEBOT_SWITCH_LINKS ||
	    scan->trials + 2 > GUIDEBOT_SWITCH_TRIALS || search->distance[room] < 0 ||
	    search->seen_exits[room] != ALL_EXITS)
		return 0;
	if (!search->after_open || !view->reverse_side || !view->side_is_flyable ||
	    view->wall_type(view->user, source) != view->wall_type_overlay) return 0;
	const int target = view->wall_segment(view->user, source);
	if (target < 0 || target >= view->num_segments) return 0;
	const int staged = search->distance[target] >= 0;
	if (staged ? (!search->linked_shot || search->first_action[target] < 0) : search->first_action[room] >= 0) return 0;
	const int cover = recess_cover(view, search, source, -1);
	if (cover < 0 || view->wall_segment(view->user, cover) != room)
		return 0;
	const int side = view->wall_side(view->user, cover);
	int cursor = 0;
	const int panel = view->next_linked_trigger_wall(view->user, room, side, &cursor);
	if (panel < 0 || panel >= view->num_walls || panel == source ||
	    view->wall_type(view->user, panel) != view->wall_type_overlay)
		return 0;
	++scan->closer_links;
	const int trigger = view->wall_trigger(view->user, panel);
	if (trigger < 0 || trigger >= view->num_triggers || trigger >= LEVEL_METADATA_MAX_TRIGGERS)
		return 0;
	search->observed_wall[panel] = search->observed_trigger[trigger] = 1;
	const int effect = level_metadata_trigger_effect_type(view, trigger);
	if ((effect != view->trigger_type_open_wall &&
	     (view->trigger_type_illusory_wall <= 0 || effect != view->trigger_type_illusory_wall)) ||
	    guidebot_trigger_is_spent(view, trigger) || !view->wall_is_shootable_trigger(view->user, panel))
		return 0;
	/* An author can list either the outside face alone or both faces.
	 * Do not project unrelated changes at the firing position. */
	const int count = view->trigger_link_count(view->user, trigger);
	if (count < 1 || count > LEVEL_METADATA_MAX_ROUTE_LINKS || (!staged && count > 2))
		return 0;
	const int recess = view->wall_segment(view->user, source);
	int faces = 0;
	for (int i = 0; i < count; ++i) {
		const int seg = view->trigger_link_segment(view->user, trigger, i);
		const int face = view->trigger_link_side(view->user, trigger, i);
		if (seg == room && face == side)
			faces |= 1;
		else if (seg == recess && face >= 0 && face < LEVEL_METADATA_MAX_SIDES &&
		         view->segment_child(view->user, seg, face) == room)
			faces |= 2;
	}
	const int remote = staged ? search->remote_approach[panel] : 0;
	if (staged) {
		if (remote <= 0 || !(faces & 1) || effect != view->trigger_type_open_wall ||
		    (search->first_action[target] != FIRST_SWITCH + panel && search->first_action[target] != search->first_action[room])) return 0;
	} else if (faces != (count == 1 ? 1 : 3)) return 0;
	const int from = remote > 0 ? remote - 1 : view->wall_segment(view->user, panel);
	int position[3];
	if (from < 0 || from >= view->num_segments ||
	    search->distance[from] < 0 || (search->first_action[from] != search->first_action[room] && !(search->first_action[from] < 0 && search->first_action[room] == FIRST_SWITCH + panel)) || search->first_action[from] == FIRST_SWITCH + source || !view->segment_center(view->user, room, position))
		return 0;
	if (view->trigger_is_pending && view->trigger_is_pending(view->user, trigger)) {
		search->waiting_for_opening = 1;
		return 0;
	}
	if (!staged && !search->shot_checked[panel])
		++scan->trials;
	if (remote <= 0 && !clear_from_room_center(view, search, from, panel))
		return 0;
	++scan->trials;
	/* A confirmed remote shot can open both this shutter and
	 * the passage leading to it. The near center may clip the
	 * shutter. Test only the sole preceding room and only when
	 * the same action admits it. Recheck against live walls later. */
	if (staged) {
		int adjacent = -1;
		for (int h = 0; h < LEVEL_METADATA_MAX_SIDES; ++h) {
			if (h == side) continue;
			const int next = view->segment_child(view->user, room, h);
			if (next < 0) continue;
			if (adjacent >= 0 || next >= view->num_segments || search->distance[next] < 0 ||
			    search->first_action[next] != search->first_action[room] || search->seen_exits[next] != ALL_EXITS ||
			    !view->side_is_flyable || !view->side_is_flyable(view->user, room, h)) return 0;
			adjacent = next;
		}
		if (adjacent < 0 || !view->segment_center(view->user, adjacent, position)) return 0;
		room = adjacent;
	}
	if (!search->after_open(room, position, source, cover, search->observed_wall))
		return 0;
	search->remote_approach[source] = (short) (GUIDEBOT_RESTORE_CONTACT_BASE - panel);
	return 1;
}

/* A reachable crossing may restore a removed switch or uncover a recessed
 * one. Enumerate one indexed link per slice unit. Recheck the actual shot
 * after the contact fires and its wall finishes changing. */
static void visit_switch_contact(const level_metadata_scan_view *view, guidebot_goal_search *search,
                                 guidebot_switch_candidate entry, int partition)
{
	guidebot_switch_search *scan = &search->remote;
	const int source = entry.source;
	const int reveal = partition != source;
	const int room = view->wall_segment(view->user, partition);
	const int side = view->wall_side(view->user, partition);
	const int contact = scan->closer_links < GUIDEBOT_SWITCH_LINKS
	                        ? view->next_linked_trigger_wall(view->user, room, side, &scan->closer_cursor)
	                        : -1;
	if (contact < 0 || contact >= view->num_walls) {
		scan->closer_cursor = 0;
		scan->tail = 0;
		search->remote_approach[source] = -1;
		++scan->next;
		return;
	}
	++scan->closer_links;
	const int trigger = view->wall_trigger(view->user, contact);
	if (trigger < 0 || trigger >= view->num_triggers || trigger >= LEVEL_METADATA_MAX_TRIGGERS)
		return;
	search->observed_wall[contact] = 1;
	search->observed_trigger[trigger] = 1;
	if (level_metadata_trigger_effect_type(view, trigger) != (reveal ? view->trigger_type_open_wall : view->trigger_type_close_wall))
		return;
	if (view->trigger_is_pending && view->trigger_is_pending(view->user, trigger)) {
		search->waiting_for_opening = 1;
		return;
	}
	const int first = search->contact_action[contact] - 2;
	/* Accept a prior action only if it also leads to the blocked gate.
	 * Never use a switch as its own prerequisite. */
	if (first < -1 || first == FIRST_SWITCH + source ||
	    (first >= 0 && (!reveal || first != search->gates[entry.gate].first_action)) ||
	    view->wall_is_shootable_trigger(view->user, contact) ||
	    guidebot_trigger_is_spent(view, trigger))
		return;
	const int from = view->wall_segment(view->user, contact), exit = view->wall_side(view->user, contact);
	if (from < 0 || from >= view->num_segments || exit < 0 || exit >= LEVEL_METADATA_MAX_SIDES ||
	    view->wall_num(view->user, from, exit) != contact || !view->side_is_flyable(view->user, from, exit))
		return;
	const int stance = view->segment_child(view->user, from, exit);
	if (stance < 0 || stance >= view->num_segments || search->seen_exits[stance] != ALL_EXITS ||
	    search->first_action[stance] != first)
		return;
	/* Refuse to project through a second face that this same trigger
	 * closes at the firing position or between it and the switch. */
	const int count = view->trigger_link_count(view->user, trigger);
	if (count <= 0 || count > LEVEL_METADATA_MAX_ROUTE_LINKS || (reveal && count != 1))
		return;
	int linked = 0;
	for (int i = 0; i < count; ++i) {
		const int seg = view->trigger_link_segment(view->user, trigger, i);
		const int face = view->trigger_link_side(view->user, trigger, i);
		if (seg == room && face == side) {
			linked = 1;
			continue;
		}
		if (seg < 0 || seg >= view->num_segments || face < 0 || face >= LEVEL_METADATA_MAX_SIDES ||
		    seg == stance || seg == room || view->segment_child(view->user, seg, face) == stance ||
		    view->segment_child(view->user, seg, face) == room)
			return;
	}
	int position[3];
	if (!linked || !view->segment_center(view->user, stance, position))
		return;
	++scan->trials;
	const int hit = reveal ? search->after_open(stance, position, source, partition, search->observed_wall)
	                       : view->restored_switch_hit(view->user, stance, position, source, search->observed_wall);
	if (!hit)
		return;
	scan->closer_cursor = 0;
	scan->tail = 0;
	search->remote_approach[source] = (short) (GUIDEBOT_RESTORE_CONTACT_BASE - contact);
	++scan->next;
	try_opener(view, search, entry.gate, contact, 0);
}

/* A verified switch may remove the one partition in front of a second
 * switch. Require a live, unique OPEN_WALL link for this exact face. */
static int switch_partition(const level_metadata_scan_view *view, const guidebot_goal_search *search, int room, int source)
{
	if (!search->after_open || room < 0 || room >= view->num_segments || search->first_action[room] >= 0 ||
	    source < 0 || source >= view->num_walls || !view->wall_is_shootable_trigger(view->user, source) ||
	    guidebot_trigger_is_spent(view, view->wall_trigger(view->user, source)))
		return -1;
	const int target = view->wall_segment(view->user, source);
	if (target < 0 || target >= view->num_segments ||
	    search->distance[target] < 0 || search->seen_exits[target] != ALL_EXITS)
		return -1;
	const int first = search->first_action[target];
	const int opener = first - FIRST_SWITCH;
	if (opener < 0 || opener >= view->num_walls || opener == source ||
	    !view->wall_is_shootable_trigger(view->user, opener))
		return -1;
	const int approach = search->remote_approach[opener] > 0 ? search->remote_approach[opener] - 1 : view->wall_segment(view->user, opener);
	if (approach < 0 || approach >= view->num_segments || search->distance[approach] < 0 ||
	    search->first_action[approach] >= 0 || (search->remote_approach[opener] <= 0 && search->shot_checked[opener] != 1))
		return -1;
	const int trigger = view->wall_trigger(view->user, opener);
	if (trigger < 0 || trigger >= view->num_triggers || guidebot_trigger_is_spent(view, trigger) ||
	    level_metadata_trigger_effect_type(view, trigger) != view->trigger_type_open_wall ||
	    view->trigger_link_count(view->user, trigger) != 1 || view->trigger_link_segment(view->user, trigger, 0) != room)
		return -1;
	const int side = view->trigger_link_side(view->user, trigger, 0);
	if (side < 0 || side >= LEVEL_METADATA_MAX_SIDES || view->segment_child(view->user, room, side) != target)
		return -1;
	const int wall = view->wall_num(view->user, room, side);
	if (wall < 0 || wall >= view->num_walls || view->wall_type(view->user, wall) != view->wall_type_closed ||
	    search->contact_action[wall] != first + 2)
		return -1;
	return wall;
}

static int linked_partition(const level_metadata_scan_view *view, guidebot_goal_search *search,
                            const guidebot_trigger_gate *gate, int room, int source, int index, int *first);

/* A transit-only room does not prove a route to the planned pose.
 * Spend the same single hull sweep on one confirmed alternative in a
 * fully reached room. Never expand or relax the original entry mask. */
static int alternate_switch_pose(const level_metadata_route_step *step, const guidebot_goal_search *search)
{
	if (step->switch_guidance_candidate_count > LEVEL_METADATA_MAX_SWITCH_GUIDANCE_CANDIDATES)
		return -1;
	int best = -1;
	for (int i = 0; i < step->switch_guidance_candidate_count; ++i) {
		const int room = step->switch_guidance_candidate_seg[i];
		const int quality = step->switch_guidance_candidate_quality[i];
		if (room >= 0 && room < search->num_segments && search->distance[room] >= 0 &&
		    search->seen_exits[room] == ALL_EXITS && search->first_action[room] < 0 &&
		    (quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED || quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP) &&
		    (best < 0 || search->distance[room] < search->distance[step->switch_guidance_candidate_seg[best]]))
			best = i;
	}
	return best;
}

/* After exhausting ordinary switch positions, try a prepared
 * position for this particular switch. The room must have been reached
 * independently. Its prerequisite, if any, still takes precedence. */
/* A prepared stance can fit the pilot yet fail the live approach.
 * Sample the interior of that same room. Each offset consumes one
 * remote trial, with approach and live hit on separate work items. */
static void visit_switch_offset(const level_metadata_scan_view *view, guidebot_goal_search *search, int room,
                                guidebot_switch_stance *stance)
{
	guidebot_switch_search *scan = &search->remote;
	const int source = stance->source;
	if (!scan->offset_ready && scan->trials >= GUIDEBOT_SWITCH_TRIALS) {
		scan->prepared_room = 0;
		return;
	}
	if (scan->offset_ready) {
		scan->offset_ready = 0;
		if (view->live_switch_center_hit(view->user, room, stance->position, source, search->observed_wall)) {
			search->remote_approach[source] = (short) (room + 1);
			++scan->stance_count;
			scan->next = 0;
			scan->prepared_room = 0;
			return;
		}
	} else {
		level_metadata_route_step pose = { 0 };
		int center[3], side[3];
		++scan->trials;
		pose.seg = room;
		pose.activation_pos_valid = 1;
		/* Test the two end faces first, then the lateral faces. */
		const int face = (scan->offset_side + LEVEL_METADATA_MAX_SIDES - 3) % LEVEL_METADATA_MAX_SIDES;
		if (view->segment_center(view->user, room, center) &&
		    view->side_center(view->user, room, face, side)) {
			for (int j = 0; j < 3; ++j)
				pose.activation_pos[j] = center[j] + (int) (((int64_t) side[j] - center[j]) / 4);
			if (search->prepared_reachable(&pose, search->observed_wall)) {
				memcpy(stance->position, pose.activation_pos, sizeof(stance->position));
				scan->offset_ready = 1;
				return;
			}
		}
	}
	if (++scan->offset_side > LEVEL_METADATA_MAX_SIDES || scan->trials >= GUIDEBOT_SWITCH_TRIALS)
		scan->prepared_room = 0;
}

static void visit_prepared_switch(const level_metadata_scan_view *view, guidebot_goal_search *search)
{
	guidebot_switch_search *scan = &search->remote;
	const guidebot_switch_candidate candidate = scan->candidates[scan->next_prepared++];
	const int source = candidate.source;
	if (search->gates[candidate.gate].resolved || source >= view->num_walls || search->remote_approach[source] > 0 ||
	    search->shot_checked[source] == 1 || scan->prepared_count >= GUIDEBOT_SWITCH_SOURCES ||
	    scan->stance_count >= GUIDEBOT_SWITCH_SOURCES ||
	    !view->wall_is_shootable_trigger(view->user, source))
		return;
	for (unsigned int i = 0; i < scan->prepared_count; ++i)
		if (scan->prepared_sources[i] == source)
			return;
	const int trigger = view->wall_trigger(view->user, source);
	const level_metadata_state *prepared = search->prepared;
	if (trigger < 0 || trigger >= view->num_triggers || guidebot_trigger_is_spent(view, trigger) ||
	    prepared->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS)
		return;
	for (int i = 1; i < prepared->route_step_count; ++i) {
		const level_metadata_route_step *step = &prepared->route_steps[i];
		const int room = step->seg;
		if (step->kind != LEVEL_METADATA_ROUTE_TRIGGER || step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ||
		    step->wall_num != source || step->trigger_num != trigger || !step->activation_pos_valid ||
		    step->requires_guided_missile || step->requires_vulcan ||
		    (step->requires_phoenix && (!search->phoenix_approach || search->phoenix_index)) ||
		    room < 0 || room >= view->num_segments)
			continue;
		if (search->distance[room] < 0) {
			/* A contact can reveal a panel after the return door
			 * has closed. The old firing position is not usable. */
			if (!step->requires_phoenix && search->grille_shot && !scan->grille_source &&
			    level_metadata_trigger_effect_type(view, trigger) == view->trigger_type_unlock_door) {
				const guidebot_trigger_gate *gate = &search->gates[candidate.gate];
				const int cover = linked_partition(view, search, gate, room, source, i, &scan->grille_first);
				if (cover >= 0 && gate->first_action < 0) {
					scan->grille_source = source + 1;
					scan->grille_gate = candidate.gate;
					scan->grille_wall = cover;
				}
			}
			continue;
		}
		if (search->first_action[room] == FIRST_SWITCH + source)
			continue;
		int index = i;
		level_metadata_route_step alternate;
		if (search->seen_exits[room] != ALL_EXITS) {
			if (step->requires_phoenix || !search->panel_hit || scan->trials >= GUIDEBOT_SWITCH_TRIALS)
				continue;
			const int pose = alternate_switch_pose(step, search);
			if (pose < 0)
				continue;
			alternate = *step;
			alternate.seg = step->switch_guidance_candidate_seg[pose];
			memcpy(alternate.activation_pos, step->switch_guidance_candidate_pos[pose], sizeof(alternate.activation_pos));
			step = &alternate;
			/* Door and partition recovery depend on the original launch. */
			index = 0;
		}
		scan->prepared_sources[scan->prepared_count++] = (unsigned short) source;
		/* Charge the full-hull approach and the exact switch hit to
		 * separate work items. Preserve the ordinary center trials. */
		scan->offset_side = scan->offset_ready = 0;
		if (!search->prepared_reachable(step, search->observed_wall)) {
			if (index && !step->requires_phoenix && search->target_special < 0 && view->side_center &&
			    view->segment_center && view->live_switch_center_hit && scan->trials < GUIDEBOT_SWITCH_TRIALS) {
				scan->stances[scan->stance_count].source = (unsigned short) source;
				scan->prepared_trigger = trigger;
				scan->prepared_room = room + 1;
				scan->offset_side = 1;
			}
			return;
		}
		scan->prepared_steps[scan->prepared_count - 1] = (unsigned short) index;
		guidebot_switch_stance *stance = &scan->stances[scan->stance_count];
		stance->source = (unsigned short) source;
		memcpy(stance->position, step->activation_pos, sizeof(stance->position));
		scan->prepared_trigger = trigger;
		scan->panel_trial = index ? -2 : 0;
		if (index && !step->requires_phoenix && search->panel_hit && step->aim_pos_valid && step->switch_guidance_candidate_count > 0 &&
		    (step->switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED ||
		     step->switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP) &&
		    memcmp(step->activation_pos, step->aim_pos, sizeof(stance->aim)) &&
		    view->side_center(view->user, view->wall_segment(view->user, source), view->wall_side(view->user, source), stance->aim) &&
		    memcmp(stance->aim, step->aim_pos, sizeof(stance->aim))) {
			memcpy(stance->aim, step->aim_pos, sizeof(stance->aim));
			scan->panel_trial = -1;
		}
		scan->prepared_room = step->seg + 1;
		return;
	}
}

/* A reachable crossing may remove the partition beyond a grate.
 * Require its live opening links to name both reciprocal faces,
 * never a visibility-only approach to the contact itself. */
static int linked_partition(const level_metadata_scan_view *view, guidebot_goal_search *search,
                            const guidebot_trigger_gate *gate, int room, int source, int index, int *first)
{
	if (!search->after_open || !search->prepared || index < 2 || index >= search->prepared->route_step_count ||
	    index >= LEVEL_METADATA_MAX_ROUTE_STEPS)
		return -1;
	const level_metadata_route_step *step = &search->prepared->route_steps[index];
	const level_metadata_route_step *prior = step - 1;
	const int wall = prior->wall_num, trigger = prior->trigger_num;
	if (step->wall_num != source || step->seg != room || step->trigger_num < 0 || step->trigger_num >= view->num_triggers ||
	    step->trigger_num != view->wall_trigger(view->user, source) ||
	    guidebot_trigger_is_spent(view, step->trigger_num) || !view->wall_is_shootable_trigger(view->user, source) ||
	    prior->kind != LEVEL_METADATA_ROUTE_TRIGGER || prior->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER ||
	    prior->seg < 0 || prior->seg >= view->num_segments || prior->side < 0 || prior->side >= LEVEL_METADATA_MAX_SIDES ||
	    view->wall_num(view->user, prior->seg, prior->side) != wall ||
	    wall < 0 || wall >= view->num_walls || trigger < 0 || trigger >= view->num_triggers ||
	    trigger >= LEVEL_METADATA_MAX_TRIGGERS || !search->contact_action[wall] ||
	    view->wall_segment(view->user, wall) != prior->seg || view->wall_side(view->user, wall) != prior->side ||
	    view->wall_trigger(view->user, wall) != trigger || view->wall_is_shootable_trigger(view->user, wall) ||
	    view->trigger_link_count(view->user, trigger) != 2 || guidebot_trigger_is_spent(view, trigger) ||
	    (view->trigger_is_pending && (view->trigger_is_pending(view->user, trigger) ||
	                                  view->trigger_is_pending(view->user, step->trigger_num))))
		return -1;
	const int contact = search->contact_action[wall] - 2;
	const int effect = level_metadata_trigger_effect_type(view, trigger);
	const int door = effect == view->trigger_type_open_door;
	if (contact != gate->first_action || contact == FIRST_SWITCH + source)
		return -1;
	/* A shutter at the firing room can be operated from the other
	 * side of the mine. If the old room is inaccessible, the caller
	 * still needs to prove a separate, reachable position. */
	if (door) {
		/* A shared local door can close behind the player. If it
		 * blocks the contact, gate and firing room alike, reopen it
		 * first and recheck the rest when passage is restored. */
		if (search->distance[room] >= 0 && search->first_action[room] >= 0 &&
		    (search->first_action[room] != contact || contact < FIRST_WALL || contact >= FIRST_ROBOT))
			return -1;
	} else if (effect != view->trigger_type_open_wall || search->distance[room] < 0 ||
	           (contact != search->first_action[room] && !(search->first_action[room] < 0 && contact >= FIRST_SWITCH && contact < FIRST_TRANSPORT)))
		return -1;
	const int target = view->wall_segment(view->user, source);
	if (target < 0 || target >= view->num_segments)
		return -1;
	for (int i = 0; i < 2; ++i) {
		const int from = view->trigger_link_segment(view->user, trigger, i);
		const int side = view->trigger_link_side(view->user, trigger, i);
		/* A removable partition may border the firing room itself.
		 * The live ray still has to pass through that exact pair. */
		if (from < 0 || from >= view->num_segments || (door && from != room) || side < 0 || side >= LEVEL_METADATA_MAX_SIDES ||
		    view->segment_child(view->user, from, side) != target ||
		    view->trigger_link_segment(view->user, trigger, 1 - i) != target)
			continue;
		const int reverse = view->reverse_side(view->user, from, target);
		if (reverse < 0 || reverse >= LEVEL_METADATA_MAX_SIDES || view->trigger_link_side(view->user, trigger, 1 - i) != reverse)
			continue;
		const int front = view->wall_num(view->user, from, side);
		const int back = view->wall_num(view->user, target, reverse);
		const int type = door ? view->wall_type_door : view->wall_type_closed;
		if (door && (!view->side_is_flyable || view->side_is_flyable(view->user, from, side) ||
		             view->side_is_flyable(view->user, target, reverse)))
			return -1;
		if (front < 0 || front >= view->num_walls || back < 0 || back >= view->num_walls || front == back ||
		    view->wall_type(view->user, front) != type || view->wall_type(view->user, back) != type)
			return -1;
		search->observed_wall[wall] = search->observed_wall[front] = search->observed_wall[back] = 1;
		search->observed_trigger[trigger] = 1;
		*first = contact < 0 ? FIRST_SWITCH + wall : contact;
		return front;
	}
	return -1;
}

/* Prove at most one prepared rebound per request. An earlier action
 * granting access to the firing room still takes precedence. */
static void try_phoenix_switch(const level_metadata_scan_view *view, guidebot_goal_search *search,
                               guidebot_trigger_gate *gate, int index, int room, int source)
{
	if (gate->resolved || !search->phoenix_approach || search->phoenix_index ||
	    source < 0 || source >= view->num_walls || !view->wall_is_shootable_trigger(view->user, source))
		return;
	const int trigger = view->wall_trigger(view->user, source);
	if (trigger < 0 || trigger >= view->num_triggers || guidebot_trigger_is_spent(view, trigger) ||
	    (view->trigger_is_pending && view->trigger_is_pending(view->user, trigger)))
		return;
	const int face = view->wall_num(view->user, gate->from, gate->side);
	search->phoenix_index = index;
	const level_metadata_route_step *shot = &search->prepared->route_steps[index];
	const level_metadata_route_step *next = search->phoenix_approach(index, source, face, search->observed_wall,
	                                                                 &search->phoenix_supply);
	if (!next || search->phoenix_supply <= 0 || (next != shot && (index == 1 || next != shot - 1)) ||
	    next->seg < 0 || next->seg >= view->num_segments || search->distance[next->seg] < 0 ||
	    (next != shot && (next->kind != LEVEL_METADATA_ROUTE_POWERUP ||
	                      (search->first_action[next->seg] >= 0 && search->first_action[next->seg] != search->first_action[room]))))
		return;
	int first = gate->first_action >= 0 ? gate->first_action : search->first_action[room];
	if (first < 0) {
		search->phoenix_goal = index - (next != shot);
		first = FIRST_PHOENIX;
	}
	gate->resolved = 1;
	open_contact(search, face, first);
	reach(search, gate->from, gate->to, first, gate->exits);
}

/* Only after ordinary gates and keys stall, look through the nearby
 * geometry for a reachable room with a confirmed switch hit.
 * The expansion crosses walls for visibility candidates, never for access.
 * Limit each unit to one collision query and one room's six neighbors. */
/* A shutter directly behind a fixed grate is two edges from
 * the first potential firing room. Only the prepared pair can
 * match. Both poses must be reachable independently of either
 * shot. Recompute the second shot after the shutter opens. */
static int try_linked_shot(const level_metadata_scan_view *view, guidebot_goal_search *search, guidebot_switch_candidate entry)
{
	guidebot_switch_search *scan = &search->remote;
	const int source = entry.source;
	if (search->linked_shot && scan->stance_count < GUIDEBOT_SWITCH_SOURCES &&
	    scan->trials + 2 <= GUIDEBOT_SWITCH_TRIALS) {
		guidebot_switch_stance *stance = scan->stances + scan->stance_count;
		int first = -1, rooms[2] = { -1, -1 };
		const int result = search->linked_shot(source, &first, rooms, stance->position, stance->aim, search->observed_wall);
		if (result == GUIDEBOT_LINK_OPENING) {
			search->waiting_for_opening = 1;
			return 0;
		}
		const int contact = result == GUIDEBOT_LINK_CONTACT;
		if ((result > 0 || result == GUIDEBOT_LINK_FLARE || contact) && first >= 0 && first < view->num_walls) {
			scan->trials += 2;
			int valid = 1;
			for (int i = 0; i < 2; ++i) {
				int r = rooms[i];
				if (r < 0 || r >= view->num_segments || search->distance[r] < 0 || search->seen_exits[r] != ALL_EXITS ||
				    search->first_action[r] == FIRST_SWITCH + first || search->first_action[r] == FIRST_SWITCH + source ||
				    (search->first_action[r] >= 0 && search->first_action[r] != search->gates[entry.gate].first_action)) valid = 0;
			}
			const int t = view->wall_trigger(view->user, first);
			if (valid && t >= 0 && t < view->num_triggers && !guidebot_trigger_is_spent(view, t) &&
			    (!view->trigger_is_pending || !view->trigger_is_pending(view->user, t)) &&
			    level_metadata_trigger_effect_type(view, t) == (contact ? view->trigger_type_open_door : view->trigger_type_open_wall) &&
			    !!view->wall_is_shootable_trigger(view->user, first) != contact) {
				if (contact && (first == source || !search->contact_action[first] ||
				                (search->contact_action[first] != 1 && search->contact_action[first] != search->gates[entry.gate].first_action + 2))) return 0;
				search->observed_trigger[t] = search->observed_wall[first] = 1;
				if (!contact) {
					stance->source = first;
					if (result == GUIDEBOT_LINK_FLARE)
						scan->flare_stances |= 1u << scan->stance_count;
					else
						scan->laser_stances |= 1u << scan->stance_count;
					scan->aimed_stances |= 1u << scan->stance_count++;
					if (result > 0) scan->grille_laser = result;
					search->remote_approach[first] = rooms[0] + 1;
				}
				if (first != source) search->remote_approach[source] = GUIDEBOT_RESTORE_CONTACT_BASE - first;
				return 1;
			}
		}
	}
	return 0;
}

static void visit_remote_switch(const level_metadata_scan_view *view, guidebot_goal_search *search)
{
	guidebot_switch_search *scan = &search->remote;
	++scan->work;
	if (scan->ready) {
		const guidebot_waiting_approach ready = scan->approaches[scan->ready - 1];
		scan->ready = ready.next;
		/* A confirmed approach is shared across every linked gate.
		 * Revisit the short gate list without repeating geometric trials. */
		if (ready.source < view->num_walls && search->remote_approach[ready.source] < 0 &&
		    search->shot_checked[ready.source] != 1 && view->wall_is_shootable_trigger(view->user, ready.source) &&
		    try_remote_position(view, search, ready.source, ready.room))
			scan->next = 0;
		return;
	}
	if (scan->prepared_room) {
		const int room = scan->prepared_room - 1;
		guidebot_switch_stance *stance = &scan->stances[scan->stance_count];
		const int source = stance->source;
		guidebot_trigger_gate *gate = &search->gates[scan->candidates[scan->next_prepared - 1].gate];
		if (scan->offset_side) {
			if (gate->resolved || source >= view->num_walls || !view->wall_is_shootable_trigger(view->user, source) ||
			    view->wall_trigger(view->user, source) != scan->prepared_trigger || guidebot_trigger_is_spent(view, scan->prepared_trigger))
				scan->prepared_room = 0;
			else
				visit_switch_offset(view, search, room, stance);
			return;
		}
		const int index = scan->prepared_steps[scan->prepared_count - 1];
		if (search->prepared && index > 0 && index < search->prepared->route_step_count &&
		    index < LEVEL_METADATA_MAX_ROUTE_STEPS && search->prepared->route_steps[index].requires_phoenix) {
			scan->prepared_room = 0;
			try_phoenix_switch(view, search, gate, index, room, source);
			return;
		}
		if (!scan->opening && scan->panel_trial < 0 && try_shutter(view, search, gate, index, source)) {
			scan->prepared_room = 0;
			return;
		}
		if (scan->opening) {
			const int wall = scan->opening - 1;
			scan->opening = 0;
			scan->prepared_room = 0;
			/* Only admit the dependency. The second shot must be proven
			 * again against real walls after the first switch operates. */
			int first = search->contact_action[wall] - 2;
			const int ok = (gate->first_action < 0 && switch_partition(view, search, room, source) == wall) ||
			               linked_partition(view, search, gate, room, source, index, &first) == wall;
			if (!gate->resolved && ok && search->after_open(room, stance->position, source, wall, search->observed_wall)) {
				if (search->return_shot && search->prepared && index >= 2 && index < search->prepared->route_step_count &&
				    index < LEVEL_METADATA_MAX_ROUTE_STEPS && search->prepared->route_steps[index - 1].activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER) {
					int lane = -1, laser = 0, blocker = 0;
					const int contact = search->prepared->route_steps[index - 1].wall_num;
					if (search->return_shot(contact, source, wall, &lane, &laser, &blocker, search->observed_wall) < 0)
						return;
				}
				gate->resolved = 1;
				open_contact(search, view->wall_num(view->user, gate->from, gate->side), first);
				reach(search, gate->from, gate->to, first, gate->exits);
			}
			return;
		}
		const int edge = scan->panel_trial >= GUIDEBOT_SWITCH_EDGE_FIRST;
		if (source < 0 || source >= view->num_walls || !view->wall_is_shootable_trigger(view->user, source) ||
		    view->wall_trigger(view->user, source) != scan->prepared_trigger ||
		    guidebot_trigger_is_spent(view, scan->prepared_trigger) ||
		    (scan->panel_trial >= 0 && (!(edge ? search->edge_hit : search->panel_hit) || scan->trials >= GUIDEBOT_SWITCH_TRIALS))) {
			scan->prepared_room = 0;
			return;
		}
		/* A corrected marker must clear the firing ports. For a replacement
		 * stance, charge each new aim to the existing remote trial budget. */
		int hit = -1;
		if (edge || (scan->panel_trial >= -1 && search->panel_hit)) {
			const int trial = scan->panel_trial;
			const int last = edge ? GUIDEBOT_SWITCH_EDGE_LAST : 4;
			if (trial >= 0)
				++scan->trials;
			hit = (edge ? search->edge_hit : search->panel_hit)(room, stance->position, source, trial, stance->aim, search->observed_wall);
			if (hit > 0)
				scan->aimed_stances |= 1u << scan->stance_count;
			else if (trial >= 0) {
				if (!hit && trial < last && scan->trials < GUIDEBOT_SWITCH_TRIALS)
					++scan->panel_trial;
				else
					scan->prepared_room = 0;
				return;
			}
		}
		if (hit > 0 || (hit < 0 && view->live_switch_center_hit(view->user, room, stance->position, source, search->observed_wall))) {
			search->remote_approach[source] = (short) (room + 1);
			++scan->stance_count;
			scan->next = 0;
		} else if (!gate->resolved) {
			int first;
			if (gate->first_action < 0)
				scan->opening = switch_partition(view, search, room, source) + 1;
			if (!scan->opening)
				scan->opening = linked_partition(view, search, gate, room, source, index, &first) + 1;
		}
		/* A narrow grille may hide the panel center while leaving
		 * an opaque patch visible. Keep the proven stance and charge
		 * one live, offset hit to each subsequent work item. */
		if (!scan->opening && scan->panel_trial == -2 && search->edge_hit && index > 0 &&
		    search->prepared && index < search->prepared->route_step_count && index < LEVEL_METADATA_MAX_ROUTE_STEPS &&
		    search->prepared->route_steps[index].switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED &&
		    !gate->resolved && search->remote_approach[source] < 0 && scan->trials < GUIDEBOT_SWITCH_TRIALS) {
			scan->panel_trial = GUIDEBOT_SWITCH_EDGE_FIRST;
			return;
		}
		if (!scan->opening)
			scan->prepared_room = 0;
		return;
	}
	if (scan->next >= scan->count) {
		if (scan->next_entry < scan->entry_count)
			visit_switch_entry(view, search, 0);
		else
			visit_prepared_switch(view, search);
		return;
	}
	const guidebot_switch_candidate entry = scan->candidates[scan->next];
	const int source = entry.source;
	if (!scan->tail) {
		if (search->gates[entry.gate].resolved || source >= view->num_walls || (search->remote_approach[source] < 0 && search->remote_approach[source] > GUIDEBOT_RESTORE_CONTACT_BASE) ||
		    !view->wall_is_shootable_trigger(view->user, source) ||
		    guidebot_trigger_is_spent(view, view->wall_trigger(view->user, source))) {
			scan->closer_cursor = 0;
			++scan->next;
			return;
		}
		if (search->remote_approach[source] <= GUIDEBOT_RESTORE_CONTACT_BASE) {
			++scan->next;
			try_opener(view, search, entry.gate, GUIDEBOT_RESTORE_CONTACT_BASE - search->remote_approach[source], 0);
			return;
		}
		if (search->remote_approach[source] > 0) {
			++scan->next;
			try_opener(view, search, entry.gate, source, 0);
			return;
		}
		const int start = view->wall_segment(view->user, source);
		if (start < 0 || start >= view->num_segments || (!scan->closer_cursor && scan->sources >= GUIDEBOT_SWITCH_SOURCES) ||
		    scan->trials >= GUIDEBOT_SWITCH_TRIALS) {
			scan->closer_cursor = 0;
			++scan->next;
			return;
		}
		if (!scan->closer_cursor)
			++scan->sources;
		if (view->restored_switch_hit && view->side_is_flyable && view->wall_type(view->user, source) == view->wall_type_open) {
			visit_switch_contact(view, search, entry, source);
			return;
		}
		scan->room[0] = (unsigned short) start;
		scan->depth[0] = 0;
		scan->head = 0;
		scan->tail = 1;
	}
	/* A drained neighborhood with no live hit can still have one
	 * removable partition. Charge its query to a separate work item. */
	if (scan->head == scan->tail) {
		const int cover = switch_cover(view, search, source);
		if (cover >= 0 && !search->gates[entry.gate].resolved && scan->trials < GUIDEBOT_SWITCH_TRIALS &&
		    !guidebot_trigger_is_spent(view, view->wall_trigger(view->user, source))) {
			visit_switch_contact(view, search, entry, cover);
			return;
		}
		scan->closer_cursor = scan->tail = 0;
		search->remote_approach[source] = -1;
		++scan->next;
		return;
	}
	const int index = scan->head++;
	const int room = scan->room[index];
	/* Object orders can involve several panels guarding one another.
	 * Leave a few center trials for newly reached rooms. */
	const int reserve = search->target_special < 0 && scan->count > 1 && scan->saved && search->prepared ? GUIDEBOT_SWITCH_SOURCES : 0;
	/* Deferring a room tests no ray. Record even late sources while
	 * the reserved trials are still available for newly opened rooms. */
	if (index && reserve && scan->trials < GUIDEBOT_SWITCH_TRIALS &&
	    scan->trials + reserve >= GUIDEBOT_SWITCH_TRIALS && search->distance[room] >= 0 &&
	    search->seen_exits[room] == ALL_EXITS) {
		/* Keep reachable candidates in traversal order. A reserved
		 * ray that no new room needs can still open an ordinary gate. */
		if (scan->saved < sizeof(scan->approaches) / sizeof(scan->approaches[0]) &&
		    search->first_action[room] != FIRST_SWITCH + source) {
			guidebot_waiting_approach *late = &scan->approaches[scan->saved++];
			late->source = (unsigned short) source;
			late->room = (unsigned short) room;
			late->next = 0;
			if (scan->deferred_tail)
				scan->approaches[scan->deferred_tail - 1].next = scan->saved;
			else
				scan->deferred = scan->saved;
			scan->deferred_tail = scan->saved;
		}
	} else if (index && try_remote_position(view, search, source, room)) {
		scan->tail = 0;
		++scan->next;
		try_opener(view, search, entry.gate, source, 0);
		return;
	}
	if (index == 2 && try_linked_shot(view, search, entry)) {
		scan->tail = 0;
		return;
	}
	if (index == 1 && try_partition_switch(view, search, source, room)) {
		scan->tail = 0;
		return;
	}
	/* Past the normal branching radius, a corridor can still lead to
	 * the first usable approach. Follow a single onward passage there.
	 * Count each side once and retain the same room and shot limits. */
	int neighbors[LEVEL_METADATA_MAX_SIDES], count = 0;
	for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
		const int next = view->segment_child(view->user, room, side);
		if (next >= 0 && next < view->num_segments)
			neighbors[count++] = next;
	}
	const int corridor = scan->depth[index] >= GUIDEBOT_SWITCH_DEPTH;
	if (!corridor || count == 2) {
		const int begin = scan->tail;
		for (int i = 0; i < count; ++i) {
			const int next = neighbors[i];
			int seen = 0;
			while (seen < scan->tail && scan->room[seen] != next)
				++seen;
			if (seen != scan->tail)
				continue;
			if (corridor && scan->tail != begin) {
				/* Two forward children with no return edge are a fork. */
				scan->tail = begin;
				break;
			}
			if (scan->tail == GUIDEBOT_SWITCH_NEIGHBORS)
				break;
			scan->room[scan->tail] = (unsigned short) next;
			scan->depth[scan->tail++] = (unsigned char) (scan->depth[index] + 1);
		}
	}
	if (scan->head == scan->tail || scan->trials >= GUIDEBOT_SWITCH_TRIALS) {
		if (scan->trials < GUIDEBOT_SWITCH_TRIALS && search->after_open && view->wall_type &&
		    view->wall_type(view->user, source) == view->wall_type_overlay)
			return;
		search->remote_approach[source] = -1;
		++scan->next;
		scan->tail = 0;
	}
}

/* Leave the cursor on an uncached entrance for the next ordinary slice. */
static int visit_side(const level_metadata_scan_view *view, guidebot_goal_search *search,
                      guidebot_transit_cache *cache, int side, int cached_only, const guidebot_object_index *objects)
{
	const guidebot_room_visit *visit = &search->queue[search->head];
	const int from = visit->room;
	const int to = view->segment_child(view->user, from, side);
	if (to < 0 || to >= view->num_segments)
		return 1;
	if (closes_after_first_wall(view, search, visit->first_action, from, side, to))
		return 1;
	const int wall = view->wall_num ? view->wall_num(view->user, from, side) : -1;
	const int contact = wall >= 0 && wall < view->num_walls && view->wall_trigger && view->wall_is_shootable_trigger &&
	                    view->wall_trigger(view->user, wall) >= 0 && !view->wall_is_shootable_trigger(view->user, wall);
	/* Reaching both rooms by another route does not operate a trigger
	 * that requires crossing this particular face. */
	if (!contact && search->seen_exits[to] == ALL_EXITS)
		return 1;
	const int reverse = view->reverse_side ? view->reverse_side(view->user, from, to) : -1;
	const unsigned int exits = available_exits(view, from, side, to, reverse, cache, cached_only);
	if (exits == NEEDS_SWEEP)
		return 0;
	/* The player may touch a hostage just inside a shallow dead end.
	 * Keep the approach separate from the traversal and prefer a full
	 * route if one emerges. Only test open, untriggered faces. */
	if (!exits && objects && search->reach_hostage && search->rescue_room < 0 &&
	    search->rescue_trials < 4 && wall < 0 && visit->exits == ALL_EXITS && objects->by_room[to] &&
	    reverse >= 0 && reverse < LEVEL_METADATA_MAX_SIDES && view->wall_num &&
	    view->wall_num(view->user, to, reverse) < 0 && view->side_is_flyable &&
	    view->side_is_flyable(view->user, from, side) && view->side_is_flyable(view->user, to, reverse)) {
		++search->rescue_trials;
		if (search->reach_hostage(from, side, objects->by_room[to] - 1)) {
			search->rescue_room = to;
			search->rescue_from = from;
		}
	}
	if (!exits || (!contact && !(exits & ~search->seen_exits[to])))
		return 1;
	watch_wall(view, search, from, side);
	watch_wall(view, search, to, reverse);
	/* An activated fading wall can still report closed, then transparent,
	 * before becoming flyable. Wait for the watched face to finish, while
	 * leaving other routes and ordinary opening doors available. */
	if (wall >= 0 && wall < view->num_walls && view->wall_is_opening && view->wall_type && view->side_is_flyable &&
	    view->wall_is_opening(view->user, wall) && view->wall_type(view->user, wall) != view->wall_type_door &&
	    !view->side_is_flyable(view->user, from, side)) {
		search->waiting_for_opening = 1;
		return 1;
	}
	if (contact && view->live_contact_destination) {
		const int trigger = view->wall_trigger(view->user, wall);
		if (trigger >= view->num_triggers || trigger >= LEVEL_METADATA_MAX_TRIGGERS)
			return 1;
		const int landing = view->live_contact_destination(view->user, wall, search->observed_trigger);
		if (landing != -1) {
			/* A transport replaces the crossing. Neither an immediate
			 * passage nor a later unlock can assume the ordinary child. */
			if (landing >= 0 && landing < view->num_segments && exits == ALL_EXITS &&
			    search->gate_count < 2 * LEVEL_METADATA_MAX_WALLS && !guidebot_trigger_is_spent(view, trigger) &&
			    guidebot_route_gate_player_accessible(view, from, side)) {
				const int first = visit->first_action < 0 ? FIRST_TRANSPORT + wall : visit->first_action;
				const guidebot_trigger_gate gate = {
					(short) from, (short) landing, (signed char) side, -1, (short) first, ALL_EXITS, 0
				};
				search->gates[search->gate_count++] = gate;
			}
			return 1;
		}
	}
	if (guidebot_route_gate_player_accessible(view, from, side)) {
		if (contact)
			open_contact(search, wall, visit->first_action);
		reach(search, from, to, visit->first_action, exits);
		return 1;
	}
	defer_gate(view, search, from, side, to, reverse, visit->first_action, exits);
	const int key = required_key(view, from, side, to, reverse);
	if (key < 0)
		return 1;
	search->observed_keys |= 1 << key;
	/* Once a color is available, use it throughout this component. A
	 * corridor of same-color doors must never add one pass per door. */
	const guidebot_deferred_door door = { (short) from, (short) to, wall, visit->first_action, (signed char) key, (unsigned char) exits };
	if (!admit_door(view, search, &door) && search->door_count < 2 * LEVEL_METADATA_MAX_WALLS)
		search->doors[search->door_count++] = door;
	return 1;
}

/* A nearby panel can be visible at its center while both projectiles
 * land on transparent pixels. Refine only the selected local action,
 * one emitter trial per work item. The room must already be reachable. */
static int refine_local_switch(const level_metadata_scan_view *view, guidebot_goal_search *search, int destination)
{
	guidebot_switch_search *scan = &search->remote;
	const int action = search->first_action[destination];
	if (!search->panel_hit || action < FIRST_SWITCH || action >= FIRST_TRANSPORT ||
	    scan->trials >= GUIDEBOT_SWITCH_TRIALS || !view->wall_type || !view->wall_trigger ||
	    !view->wall_segment || !view->segment_center)
		return 0;
	const int source = action - FIRST_SWITCH;
	if (source >= view->num_walls || search->remote_approach[source] > 0 || search->shot_checked[source] != 1 ||
	    view->wall_type(view->user, source) != view->wall_type_overlay)
		return 0;
	const int room = view->wall_segment(view->user, source);
	int position[3];
	if (room < 0 || room >= view->num_segments || search->distance[room] < 0 || search->first_action[room] >= 0 ||
	    search->seen_exits[room] != ALL_EXITS || !view->segment_center(view->user, room, position))
		return 0;
	const int trigger = view->wall_trigger(view->user, source);
	if (trigger < 0 || trigger >= view->num_triggers || guidebot_trigger_is_spent(view, trigger) ||
	    (scan->local_trials && scan->prepared_trigger != trigger))
		return -1;
	scan->prepared_trigger = trigger;
	const int trial = scan->local_trials ? 4 + scan->local_trials : 0;
	++scan->trials;
	++scan->local_trials;
	const int hit = search->panel_hit(room, position, source, trial, scan->local_aim, search->observed_wall);
	scan->local_aim_valid = hit > 0;
	return !hit && scan->local_trials < 3 && scan->trials < GUIDEBOT_SWITCH_TRIALS;
}

static int phoenix_door_action(const guidebot_goal_search *search, int action)
{
	const int slot = action - FIRST_GUIDED_DOOR;
	return slot >= 0 && (unsigned int) slot < search->guided_door_count && search->guided_doors[slot].phoenix_stock;
}

static const level_metadata_route_step *station_reactor(const level_metadata_scan_view *view, const guidebot_goal_search *search)
{
	const level_metadata_state *state = search->prepared;
	if (!search->station_reactor || !search->observed_reactor || view->initial_control_center_destroyed ||
	    !state || state->route_status != LEVEL_METADATA_ROUTE_OK || state->route_step_count < 3 ||
	    state->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS || !view->side_is_control_center_link)
		return NULL;
	const level_metadata_route_step *step = search->reactor_step ? search->reactor_step : &state->route_steps[1];
	const int room = step->path_terminal_segment;
	const int owner = step->key_carrier_objnum;
	const int boss = step->kind == LEVEL_METADATA_ROUTE_BOSS;
	if ((!boss && (step->kind != LEVEL_METADATA_ROUTE_REACTOR ||
	               step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR)) ||
	    (boss && (!search->reach_hostage || step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS ||
	              room != step->seg || !view->object_is_boss)) ||
	    step->seg < 0 || step->seg >= view->num_segments || room < 0 || room >= view->num_segments ||
	    search->distance[room] < 0 ||
	    !view->object_count || !view->object_type || !view->object_segment || !view->object_flags ||
	    owner < 0 || owner >= view->object_count(view->user) || owner >= LEVEL_METADATA_MAX_OBJECTS ||
	    view->object_type(view->user, owner) != (boss ? view->obj_type_robot : view->obj_type_control_center) ||
	    (boss && !view->object_is_boss(view->user, owner)) ||
	    view->object_segment(view->user, owner) != step->seg ||
	    (view->object_flags(view->user, owner) & view->obj_flag_should_be_dead))
		return NULL;

	const int prior = search->first_action[room];
	if (prior >= 0 && (!search->reactor_step ||
	                   (prior >= FIRST_TRANSPORT && (prior < FIRST_WALL || prior >= FIRST_ROBOT) &&
	                    !(boss && phoenix_door_action(search, prior)))))
		return NULL;
	return step;
}

/* Only project an authored closed door once ordinary station routes have
 * failed. Keep the reactor as the first action until its real event. */
static void visit_reactor_gate(const level_metadata_scan_view *view, guidebot_goal_search *search,
                               const level_metadata_route_step *reactor)
{
	guidebot_trigger_gate *gate = &search->gates[search->next_reactor_gate++];
	const int boss_first = search->first_action[reactor->path_terminal_segment];
	const int gate_first = gate->first_action;
	/* A rescue can need a key or switch to reach the countdown door
	 * even when the boss is reached by a different approach. */
	const int independent = reactor->kind == LEVEL_METADATA_ROUTE_BOSS && gate_first >= 0 && gate_first != boss_first &&
	                        (gate_first < FIRST_TRANSPORT || phoenix_door_action(search, gate_first));
	if (gate->resolved || gate->reverse < 0 || !view->wall_flags ||
	    (gate_first >= 0 && gate_first != FIRST_REACTOR && gate_first != boss_first && !independent) ||
	    guidebot_route_entry_rule(view, gate->from, gate->side, 1) != LEVEL_METADATA_ENTRY_NORMAL)
		return;
	for (int back = 0; back < 2; ++back) {
		const int room = back ? gate->to : gate->from;
		const int side = back ? gate->reverse : gate->side;
		const int wall = view->wall_num(view->user, room, side);
		if (wall < 0 || wall >= view->num_walls || !view->side_is_control_center_link(view->user, room, side) ||
		    view->wall_type(view->user, wall) != view->wall_type_door ||
		    (view->wall_flags(view->user, wall) & (view->wall_flag_door_locked | view->wall_flag_door_opened)) != view->wall_flag_door_locked)
			continue;
		gate->resolved = 1;
		reach(search, gate->from, gate->to, FIRST_REACTOR, gate->exits);
		return;
	}
}

static int describe_key(const level_metadata_scan_view *view, guidebot_goal_search *search, int key, guidebot_requested_route *route)
{
	static const char *const names[] = { "blue key", "red key", "gold key" };
	const int object = search->key_object[key];
	const int room = live_key_room(view, object, key);
	if (room < 0 || search->distance[room] < 0 || search->first_action[room] >= 0)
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

static int describe_switch_action(const level_metadata_scan_view *view, guidebot_goal_search *search,
                                  int action, guidebot_requested_route *route)
{
	const int transport = action >= FIRST_TRANSPORT;
	int source = action - (transport ? FIRST_TRANSPORT : FIRST_SWITCH);
	if (!view->wall_segment || !view->wall_side || !view->segment_center || !view->side_center ||
	    !view->trigger_type || !view->trigger_link_count || !view->trigger_link_segment || !view->trigger_link_side)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	int room = search->remote_approach[source] > 0
	               ? search->remote_approach[source] - 1
	               : view->wall_segment(view->user, source);
	if (room < 0 || room >= view->num_segments || search->distance[room] < 0 || search->first_action[room] >= 0)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	level_metadata_route_step *step = &route->prerequisite;

	if (!transport && search->return_shot && search->prepared && view->wall_is_shootable_trigger(view->user, source)) {
		const level_metadata_state *state = search->prepared;
		for (int i = 2; i < state->route_step_count && i < LEVEL_METADATA_MAX_ROUTE_STEPS; ++i) {
			const level_metadata_route_step *prior = state->route_steps + i - 1;
			if (prior[1].wall_num != source || prior->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER ||
			    prior->trigger_type != view->trigger_type_open_wall)
				continue;
			int pose = -1, laser = 0;
			const int result = search->return_shot(prior->wall_num, source, -1, &pose, &laser, &search->remote.return_blocker, search->observed_wall);
			if (!result)
				break;
			if (result < 0 || result > view->num_walls || pose < 0 || pose >= view->num_segments ||
			    search->distance[pose] < 0 || search->first_action[pose] >= 0 || laser <= 0)
				return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
			search->remote.grille_laser = laser;
			if (result != source + 1) {
				source = result - 1;
				room = view->wall_segment(view->user, source);
				const int side = view->wall_side(view->user, source);
				const int trigger = view->wall_trigger(view->user, source);
				if (room < 0 || room >= view->num_segments || side < 0 || side >= LEVEL_METADATA_MAX_SIDES ||
				    view->segment_child(view->user, room, side) != pose || view->wall_num(view->user, room, side) != source ||
				    search->distance[room] < 0 || search->contact_action[source] != 1 || search->first_action[room] >= 0 ||
				    trigger < 0 || trigger >= view->num_triggers || guidebot_trigger_is_spent(view, trigger) ||
				    level_metadata_trigger_effect_type(view, trigger) != view->trigger_type_unlock_door ||
				    view->wall_is_shootable_trigger(view->user, source))
					return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
				search->observed_trigger[trigger] = 1;
			} else {
				room = pose;
				guidebot_switch_search *scan = &search->remote;
				unsigned int slot = 0;
				while (slot < scan->stance_count && scan->stances[slot].source != source)
					++slot;
				if (slot >= GUIDEBOT_SWITCH_SOURCES || !view->segment_center(view->user, room, scan->stances[slot].position) ||
				    !view->side_center(view->user, view->wall_segment(view->user, source), view->wall_side(view->user, source), scan->stances[slot].aim))
					return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
				scan->stances[slot].source = source;
				if (slot == scan->stance_count)
					++scan->stance_count;
				scan->aimed_stances |= 1u << slot;
				scan->laser_stances |= 1u << slot;
				search->remote_approach[source] = room + 1;
			}
			break;
		}
	}
	const int root = view->wall_trigger(view->user, source);
	if (root < 0 || root >= view->num_triggers || root >= LEVEL_METADATA_MAX_TRIGGERS)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	guidebot_route_describe_access_trigger(view, source, room, search->master_effect[root] - 1, search->distance, step);
	const int *position = guidebot_goal_switch_position(search, source, room);
	if (!position && search->remote.local_aim_valid) {
		memcpy(step->aim_pos, search->remote.local_aim, sizeof(step->aim_pos));
		memcpy(step->label_pos, step->aim_pos, sizeof(step->aim_pos));
		step->aim_pos_valid = step->label_pos_valid = 1;
	}
	if (position) {
		for (unsigned int i = 0; i < search->remote.stance_count; ++i) {
			if (search->remote.stances[i].source != source)
				continue;
			if (search->remote.flare_stances & (1u << i))
				search->remote.flare_switch = source + 1;
			if (search->remote.laser_stances & (1u << i))
				search->remote.laser_switch = source + 1;
		}
		memcpy(step->activation_pos, position, sizeof(step->activation_pos));
		step->activation_pos_valid = 1;
		for (unsigned int i = 0; i < search->remote.stance_count; ++i)
			if ((search->remote.aimed_stances & (1u << i)) && search->remote.stances[i].source == source) {
				memcpy(step->aim_pos, search->remote.stances[i].aim, sizeof(step->aim_pos));
				memcpy(step->label_pos, step->aim_pos, sizeof(step->aim_pos));
				step->aim_pos_valid = step->label_pos_valid = 1;
				break;
			}
	}
	if (step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER) {
		step->switch_shot_quality = LEVEL_METADATA_SWITCH_SHOT_NONE;
		step->switch_shot_incidence_cosine = 0;
		if (transport) {
			step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT;
			step->trigger_type = view->trigger_type(view->user, step->trigger_num);
			step->opened_link_count = 0;
			snprintf(step->label, sizeof(step->label), "Enter teleporter %d", step->trigger_num);
		} else if (view->wall_type(view->user, source) == view->wall_type_door) {
			step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER;
			snprintf(step->label, sizeof(step->label), "Pass through trigger %d", step->trigger_num);
		}
	}
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

static int describe_local_wall(const level_metadata_scan_view *view, guidebot_goal_search *search,
                               int action, guidebot_requested_route *route)
{
	const int wall = action - FIRST_WALL;
	const int kind = local_wall_action(view, wall);
	const int face = view->wall_segment(view->user, wall);
	const int room = shot_from_entrance(search->shot_checked[wall]) ? search->remote_approach[wall] - 1 : face;
	const int side = view->wall_side(view->user, wall);
	if (room < 0 || room >= view->num_segments || search->distance[room] < 0 || search->first_action[room] >= 0 ||
	    kind < 0)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	level_metadata_route_step *step = &route->prerequisite;
	memset(step, 0, sizeof(*step));
	step->kind = kind;
	step->activation_kind = kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR
	                            ? LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR
	                            : LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL;
	step->trigger_num = step->key_index = step->key_carrier_objnum = -1;
	step->seg = step->path_terminal_segment = room;
	step->path_segment_count = search->distance[room] + 1;
	step->side = face == room ? side : -1;
	step->wall_num = wall;
	step->activation_pos_valid = view->segment_center(view->user, room, step->activation_pos);
	step->aim_pos_valid = view->side_center(view->user, face, side, step->aim_pos);
	if (room != face)
		for (int i = 0; i < search->remote.stance_count; ++i)
			if (search->remote.stances[i].source == wall && (search->remote.aimed_stances & (1u << i))) {
				memcpy(step->activation_pos, search->remote.stances[i].position, sizeof(step->activation_pos));
				step->activation_pos_valid = 1;
				memcpy(step->aim_pos, search->remote.stances[i].aim, sizeof(step->aim_pos));
				step->aim_pos_valid = 1;
				break;
			}
	step->label_pos_valid = step->aim_pos_valid;
	memcpy(step->label_pos, step->aim_pos, sizeof(step->label_pos));
	snprintf(step->label, sizeof(step->label), "%s",
	         kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR ? "Open the marked hidden door" : "Destroy blastable wall");
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

static int describe_phoenix(const level_metadata_scan_view *view, guidebot_goal_search *search, guidebot_requested_route *route)
{
	const int index = search->phoenix_goal;
	if (!search->prepared || index < 1 || index >= search->prepared->route_step_count ||
	    index >= LEVEL_METADATA_MAX_ROUTE_STEPS || search->remote.stance_count >= GUIDEBOT_SWITCH_SOURCES)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	const level_metadata_route_step *step = &search->prepared->route_steps[index];
	const int room = step->seg;
	if (room < 0 || room >= view->num_segments || search->distance[room] < 0 || search->first_action[room] >= 0)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	if (step->kind != LEVEL_METADATA_ROUTE_POWERUP) {
		const int source = step->wall_num;
		if (source < 0 || source >= view->num_walls || !step->requires_phoenix)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		guidebot_switch_stance *stance = &search->remote.stances[search->remote.stance_count++];
		stance->source = (unsigned short) source;
		memcpy(stance->position, step->activation_pos, sizeof(stance->position));
		search->remote_approach[source] = (short) (room + 1);
	}
	route->prerequisite = *step;
	route->prerequisite.path_terminal_segment = room;
	route->prerequisite.path_segment_count = search->distance[room] + 1;
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

static int describe_guided_door(const level_metadata_scan_view *view, guidebot_goal_search *search,
                                int action, guidebot_requested_route *route)
{
	const unsigned int slot = action - FIRST_GUIDED_DOOR;
	if (slot >= search->guided_door_count)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	const int source = search->guided_doors[slot].source;
	const int gate = search->guided_doors[slot].gate;
	const int phoenix = search->guided_doors[slot].phoenix_stock;
	const int stock = search->guided_doors[slot].stock_missile;
	int supply = 0;
	level_metadata_route_step rebound;
	const level_metadata_route_step *step = NULL;
	if (stock > 1) {
		if (search->stock_missile_supply && search->stock_missile_supply(-1, &rebound) == stock)
			step = &rebound;
	} else if (stock == 1) {
		const int room = search->stock_probe.launch_room;
		if (room >= 0 && room < view->num_segments && search->distance[room] >= 0 && search->first_action[room] < 0 &&
		    search->stock_missile_supply && search->stock_missile_supply(-1, NULL) == 1) {
			memset(&rebound, 0, sizeof(rebound));
			rebound.kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
			rebound.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
			rebound.wall_num = source;
			rebound.side = rebound.trigger_num = rebound.key_index = rebound.key_carrier_objnum = -1;
			rebound.seg = room;
			rebound.activation_pos_valid = rebound.aim_pos_valid = rebound.label_pos_valid = 1;
			memcpy(rebound.activation_pos, search->stock_probe.position, sizeof(rebound.activation_pos));
			memcpy(rebound.aim_pos, search->stock_probe.aim_position, sizeof(rebound.aim_pos));
			memcpy(rebound.label_pos, rebound.aim_pos, sizeof(rebound.label_pos));
			snprintf(rebound.label, sizeof(rebound.label), "Fire a Smart missile through the grate");
			step = &rebound;
		}
	} else if (phoenix > 1) {
		if (search->phoenix_stock && search->phoenix_stock(-1, &rebound) == phoenix)
			step = &rebound;
	} else if (phoenix == 1) {
		const int room = view->wall_segment(view->user, gate);
		if (search->phoenix_stock && search->phoenix_stock(-1, NULL) == 1 && search->phoenix_reverse_door &&
		    room >= 0 && room < view->num_segments && search->distance[room] >= 0 && search->first_action[room] < 0 &&
		    search->phoenix_reverse_door(source, room, &rebound, search->observed_wall))
			step = &rebound;
	} else if (search->guided_approach)
		step = guided_door_step(view, search, source, gate, &supply);
	if (!step || supply != search->guided_doors[slot].supply)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	if (step->kind != LEVEL_METADATA_ROUTE_POWERUP) {
		if (search->remote.stance_count >= GUIDEBOT_SWITCH_SOURCES)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		guidebot_switch_stance *stance = &search->remote.stances[search->remote.stance_count++];
		stance->source = (unsigned short) source;
		memcpy(stance->position, step->activation_pos, sizeof(stance->position));
		search->remote_approach[source] = (short) (step->seg + 1);
	}
	if (!phoenix && !stock) {
		search->guided_source = source;
		search->guided_gate = gate;
		search->guided_first = -1;
		search->guided_supply = supply;
		search->guided_selected = 1;
	}
	route->requires_smart_missile = stock == 1;
	route->prerequisite = *step;
	route->prerequisite.path_terminal_segment = step->seg;
	route->prerequisite.path_segment_count = search->distance[step->seg] + 1;
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

static int describe_route(const level_metadata_scan_view *view, guidebot_goal_search *search,
                          int destination, guidebot_requested_route *route)
{
	int action = search->first_action[destination];
	if (action == FIRST_GUIDED_PAIR) {
		if (!guided_followup(view, search, search->guided_next, search->guided_next_gate))
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		action = FIRST_GUIDED + search->guided_source;
	} else search->guided_next = -1;
	route->destination = destination;
	route->has_prerequisite = action >= 0;
	/* Retain the inventory watch only for a revalidated first action. */
	search->door_laser = 0;
	if (action < 0)
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	if (search->phoenix_door_priority >= 0)
		return describe_guided_door(view, search, search->phoenix_door_priority, route);
	if (action == FIRST_REACTOR) {
		const level_metadata_route_step *step = station_reactor(view, search);
		if (!step)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;

		const int room = step->path_terminal_segment;
		const int prior = search->first_action[room];
		if (phoenix_door_action(search, prior))
			return describe_guided_door(view, search, prior, route);
		if (prior >= FIRST_WALL)
			return describe_local_wall(view, search, prior, route);
		if (prior >= FIRST_SWITCH)
			return describe_switch_action(view, search, prior, route);
		if (prior >= 0)
			return describe_key(view, search, prior, route);
		route->prerequisite = *step;
		if (room != step->seg && (!search->reactor_hit || !search->reactor_hit(step, search->observed_wall)))
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		route->prerequisite.path_segment_count = search->distance[room] + 1;
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	}
	if (action == FIRST_PHOENIX)
		return describe_phoenix(view, search, route);
	if (action >= FIRST_SWITCH_DOOR) {
		const int index = action - FIRST_SWITCH_DOOR;
		if (index >= GUIDEBOT_SWITCH_SOURCES || index >= search->remote.next_pair || !search->switch_door)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		const guidebot_switch_candidate entry = search->remote.candidates[index];
		const guidebot_trigger_gate *gate = &search->gates[entry.gate];
		int room = gate->from;
		const int door = search->remote.paired_door[index];
		const int barrier = view->wall_num(view->user, room, gate->side);
		if (door >= view->num_walls || search->remote.stance_count >= GUIDEBOT_SWITCH_SOURCES ||
		    current_switch_link(view, entry.source, barrier) != search->remote.paired_trigger[index])
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		const int key = required_wall_key(view, door);
		const int *pose;
		if (key < 0) {
			int shutter = -1, laser = 0;
			guidebot_switch_stance *st = search->remote.stances + search->remote.stance_count;
			if (check_grille_pair(view, search, barrier, entry.source, &room, &shutter, st, &laser) != GUIDEBOT_SHUTTER_CLOSED || shutter != door)
				return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
			pose = st->position;
			if (laser > 0) {
				search->remote.pair_laser = laser;
				search->remote.laser_switch = door + 1;
			} else
				search->remote.flare_switch = door + 1;
		} else if (!(view->initial_key_mask & (1 << key)) || search->first_action[room] >= 0 ||
		           paired_shot(view, search, entry.source, search->remote.paired_trigger[index], &room, &pose) != door)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		level_metadata_route_step *step = &route->prerequisite;
		memset(step, 0, sizeof(*step));
		step->kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
		step->trigger_num = step->key_index = step->key_carrier_objnum = step->side = -1;
		step->seg = step->path_terminal_segment = room;
		step->path_segment_count = search->distance[room] + 1;
		step->wall_num = door;
		step->activation_pos_valid = view->segment_center(view->user, room, step->activation_pos);
		if (pose)
			memcpy(step->activation_pos, pose, sizeof(step->activation_pos));
		step->aim_pos_valid = view->side_center(view->user, view->wall_segment(view->user, door),
		                                        view->wall_side(view->user, door), step->aim_pos);
		if (key < 0 && search->remote.laser_switch == door + 1) {
			memcpy(step->aim_pos, search->remote.stances[search->remote.stance_count].aim, sizeof(step->aim_pos));
			step->aim_pos_valid = 1;
		}
		if (!step->activation_pos_valid || !step->aim_pos_valid)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		guidebot_switch_stance *stance = &search->remote.stances[search->remote.stance_count++];
		stance->source = door;
		memcpy(stance->position, step->activation_pos, sizeof(stance->position));
		search->remote_approach[door] = (short) (room + 1);
		step->label_pos_valid = 1;
		memcpy(step->label_pos, step->aim_pos, sizeof(step->label_pos));
		snprintf(step->label, sizeof(step->label), "Open door");
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	}
	if (action >= FIRST_GUIDED_DOOR)
		return describe_guided_door(view, search, action, route);
	if (action >= FIRST_GUIDED) {
		const int source = action - FIRST_GUIDED;
		int room = -1, supply = 0;
		const level_metadata_route_step *step = search->guided_approach(source, search->guided_gate, search->observed_wall, &room, &supply);
		if (!step || supply != search->guided_supply || step->seg < 0 || step->seg >= view->num_segments ||
		    search->distance[step->seg] < 0 ||
		    room < 0 || room >= view->num_segments || search->distance[room] < 0 || search->first_action[room] != search->guided_first)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		const int pickup = search->first_action[step->seg];
		const int partition = search->guided_gate >= 0 && search->guided_gate < view->num_walls &&
		                      view->wall_type(view->user, search->guided_gate) == view->wall_type_closed;
		if (partition && search->guided_next >= 0 && step->kind == LEVEL_METADATA_ROUTE_POWERUP) {
			if (!guided_pack_access(view, pickup) || step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP)
				return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
			if (pickup >= 0) return describe_local_wall(view, search, pickup, route);
		} else {
			if ((partition && search->guided_next < 0 && search->guided_first >= FIRST_WALL &&
			     (step->kind == LEVEL_METADATA_ROUTE_POWERUP || step->requires_guided_missile)) ||
			    (pickup != search->guided_first && !guided_supply_ready(view, search, source, search->guided_gate, search->guided_first, room, step)))
				return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
			if (search->guided_first == FIRST_PHOENIX)
				return describe_phoenix(view, search, route);
			if (search->guided_first >= FIRST_WALL)
				return describe_local_wall(view, search, search->guided_first, route);
			if (search->guided_first >= FIRST_SWITCH) {
				/* Only the earlier activation can be issued now. Resolve
				 * it from the original reachable side of the unlock. */
				return describe_switch_action(view, search, search->guided_first, route);
			}
			if (search->guided_first >= 0) {
				/* Publish just the key. A new search after collection must
				 * validate the inventory and both positions again. */
				search->guided_selected = 1;
				return describe_key(view, search, search->guided_first, route);
			}
		}
		if (step->kind != LEVEL_METADATA_ROUTE_POWERUP) {
			const int *pose = guidebot_goal_switch_position(search, step->wall_num, step->seg);
			if (!pose || memcmp(pose, step->activation_pos, sizeof(step->activation_pos)))
				return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		}
		search->guided_selected = 1;
		route->prerequisite = *step;
		route->prerequisite.path_terminal_segment = step->seg;
		route->prerequisite.path_segment_count = search->distance[step->seg] + 1;
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	}
	if (action >= FIRST_REMOTE_DOOR) {
		const int wall = action - FIRST_REMOTE_DOOR;
		const level_metadata_route_step *step = remote_door_pose(search, wall);
		const int *pose = step ? guidebot_goal_switch_position(search, wall, step->seg) : NULL;
		if (!pose || step->wall_num != wall || memcmp(pose, step->activation_pos, sizeof(step->activation_pos)))
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		route->prerequisite = *step;
		route->prerequisite.path_segment_count = search->distance[step->seg] + 1;
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	}
	if (action >= FIRST_ROBOT) {
		const int wall = action - FIRST_ROBOT;
		int owners[LEVEL_METADATA_MAX_ROUTE_LINKS];
		const int count = robot_unlock_owners(view, wall, owners);
		if (count <= 0)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		for (int i = 0; i < count; ++i) {
			const int robot = owners[i];
			const int segment = view->object_segment(view->user, robot);
			if (!(search->observed_robot[robot / 8] & (1u << (robot % 8))) ||
			    segment < 0 || segment >= view->num_segments || search->distance[segment] < 0)
				return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		}
		const int owner = owners[0];
		const int room = view->object_segment(view->user, owner);
		if (search->first_action[room] >= 0)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		level_metadata_route_step *step = &route->prerequisite;
		memset(step, 0, sizeof(*step));
		step->kind = LEVEL_METADATA_ROUTE_TRIGGER;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT;
		step->trigger_num = step->side = step->wall_num = step->key_index = -1;
		const int opens = view->wall_type(view->user, wall) == view->wall_type_closed;
		step->trigger_type = opens ? view->trigger_type_open_wall : view->trigger_type_unlock_door;
		step->opened_link_count = 1;
		step->opened_link_wall[0] = wall;
		step->opened_link_seg[0] = view->wall_segment(view->user, wall);
		step->opened_link_side[0] = view->wall_side(view->user, wall);
		step->key_carrier_objnum = owner;
		step->seg = step->path_terminal_segment = room;
		step->path_segment_count = search->distance[room] + 1;
		step->activation_pos_valid = view->object_position && view->object_position(view->user, owner, step->activation_pos);
		step->label_pos_valid = step->activation_pos_valid;
		memcpy(step->label_pos, step->activation_pos, sizeof(step->label_pos));
		snprintf(step->label, sizeof(step->label), "%s", opens ? "Destroy robot to open passage" : "Destroy robot to unlock door");
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	}
	if (action >= FIRST_WALL)
		return describe_local_wall(view, search, action, route);
	if (action >= FIRST_SWITCH)
		return describe_switch_action(view, search, action, route);
	return describe_key(view, search, action, route);
}

static int advance_goal_search(
    const level_metadata_scan_view *view, int target_special, const guidebot_object_index *objects,
    guidebot_goal_search *search, guidebot_requested_route *route,
    const guidebot_route_certifier_budget *budget, guidebot_transit_cache *cache, int cached_only)
{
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
		if (cached_only && (search->phase != SEARCH_ROOMS || search->head >= search->tail))
			return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
		if (search->phase == SEARCH_ROOMS) {
			if (search->head < search->tail) {
				const int room = search->queue[search->head].room;
				const int item = objects ? objects->by_room[room] : 0;
				/* Routes to different pickups can alternate between
				 * self-closing doors. Prefer the original pickup over
				 * another detour, but remember the first alternative
				 * and take a direct pickup immediately. */
				if (!search->side && item && objects->preferred && item != objects->preferred &&
				    !objects->carrier_count && !objects->fallback && search->first_action[room] >= 0) {
					if (search->fallback_room < 0)
						search->fallback_room = room;
				} else if (!search->side && (objects ? item != 0 : view->segment_special(view->user, room) == target_special)) {
					if (cached_only && search->first_action[room] >= 0)
						return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
					const int pending = refine_local_switch(view, search, room);
					if (pending > 0) {
						++work;
						continue;
					}
					search->phase = SEARCH_IDLE;
					if (pending < 0)
						return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
					/* Before committing to a detour, check the already
					 * expanded direct component for eligible carriers. Keep
					 * the loose destination at the head of the queue. */
					if (objects && objects->prefer_direct_carrier && objects->carrier_count && search->first_action[room] >= 0) {
						search->phase = SEARCH_PICKUP_CARRIERS;
						search->next_object = 0;
						continue;
					}
					route->destination_object = objects ? objects->by_room[room] - 1 : -1;
					return describe_route(view, search, room, route);
				}
				/* Reuse the existing traversal. The first reachable facility
				 * is only a fallback after all ordinary options fail. */
				if (objects && objects->fallback && !search->side && search->fallback_room < 0 && objects->fallback(room))
					search->fallback_room = room;
				const unsigned int exits = search->queue[search->head].exits;
				while (!(exits & (1u << search->side)))
					++search->side;
				if (!visit_side(view, search, cache, search->side, cached_only, objects))
					return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
				++search->evaluated_edges;
				if (!(exits >> ++search->side)) {
					++search->head;
					search->side = 0;
				}
				++work;
				continue;
			}
			search->phase = SEARCH_OPENERS;
		}
		if (search->phase == SEARCH_CARRIERS || search->phase == SEARCH_DIRECT_CARRIERS ||
		    search->phase == SEARCH_DEFERRED_CARRIERS || search->phase == SEARCH_PICKUP_CARRIERS) {
			if (!objects || search->next_object >= objects->carrier_count) {
				if (objects && search->phase == SEARCH_PICKUP_CARRIERS) {
					const int room = search->queue[search->head].room;
					search->phase = SEARCH_IDLE;
					route->destination_object = objects->by_room[room] - 1;
					return describe_route(view, search, room, route);
				}
				if (objects && search->phase == SEARCH_DIRECT_CARRIERS) {
					/* No direct carrier remains. Recheck moving owners under
					 * the same budget before choosing a prerequisite. */
					search->phase = SEARCH_DEFERRED_CARRIERS;
					search->next_object = 0;
					continue;
				}
				/* Leave a reachable carrier ahead of the reactor action. */
				const level_metadata_route_step *reactor;
				if (objects && (objects->allow_supply_reactor & GUIDEBOT_REACTOR_SUPPLY_CARRIER) &&
				    !search->waiting_for_opening && search->next_reactor_gate < search->gate_count &&
				    (reactor = station_reactor(view, search))) {
					visit_reactor_gate(view, search, reactor);
					++work;
					if (search->head < search->tail) {
						search->next_object = 0;
						search->phase = SEARCH_ROOMS;
					}
					continue;
				}
				break;
			}
			const int object = objects->carrier_object(view->user, search->next_object++);
			++work;
			if (object < 0 || object >= LEVEL_METADATA_MAX_OBJECTS || object >= view->object_count(view->user))
				continue;
			const int room = view->object_segment(view->user, object);
			if (room < 0 || room >= view->num_segments || search->distance[room] < 0)
				continue;
			if (search->phase != SEARCH_DEFERRED_CARRIERS && search->first_action[room] >= 0) {
				if (search->phase != SEARCH_PICKUP_CARRIERS)
					search->phase = SEARCH_DIRECT_CARRIERS;
				continue;
			}
			search->phase = SEARCH_IDLE;
			route->destination_object = object;
			return describe_route(view, search, room, route);
		}
		if (search->phase == SEARCH_REMOTE) {
			if (!view->live_switch_center_hit || !view->wall_shootable_from_live_pose ||
			    (!search->remote.ready && !search->remote.prepared_room && search->remote.next >= search->remote.count &&
			     search->remote.next_entry >= search->remote.entry_count &&
			     (!search->prepared || !search->prepared_reachable || search->remote.next_prepared >= search->remote.count))) {
				if (search->switch_door && search->remote.next_pair < search->remote.count &&
				    search->remote.next_pair < GUIDEBOT_SWITCH_SOURCES) {
					try_switch_door(view, search);
					++work;
					if (search->head < search->tail || search->ready)
						search->phase = SEARCH_ROOMS;
					continue;
				}
				if (search->alcove_shot && search->remote.next_alcove < search->remote.count &&
				    (search->remote.alcove_check || search->remote.alcove_trials < GUIDEBOT_SWITCH_SOURCES)) {
					try_alcove_switch(view, search);
					++work;
					if (search->head < search->tail || search->ready)
						search->phase = SEARCH_ROOMS;
					continue;
				}
				if (search->outside_shot && view->live_switch_center_hit && view->wall_shootable_from_live_pose &&
				    search->remote.outside_entry < search->remote.entry_count && search->remote.trials < GUIDEBOT_SWITCH_TRIALS &&
				    search->remote.stance_count < GUIDEBOT_SWITCH_SOURCES &&
				    (search->remote.outside_check || search->remote.outside_trials < GUIDEBOT_SWITCH_SOURCES)) {
					visit_switch_entry(view, search, 1);
					++search->remote.work;
					++work;
					continue;
				}
				if (search->remote.grille_candidate && search->grille_shot && view->side_is_flyable && view->wall_type &&
				    view->wall_num && view->live_switch_center_hit && search->remote.grille_entry < search->remote.entry_count &&
				    search->remote.trials < GUIDEBOT_SWITCH_TRIALS && search->remote.stance_count < GUIDEBOT_SWITCH_SOURCES &&
				    (search->remote.grille_check || search->remote.grille_trials < GUIDEBOT_SWITCH_SOURCES)) {
					visit_grille(view, search);
					if (search->head < search->tail || search->ready)
						search->phase = SEARCH_ROOMS;
					++search->remote.work;
					++work;
					continue;
				}
				if (search->remote.deferred && search->remote.trials < GUIDEBOT_SWITCH_TRIALS) {
					search->remote.ready = search->remote.deferred;
					search->remote.deferred = search->remote.deferred_tail = 0;
					continue;
				}
				if (search->remote.next_guided && search->remote.next_guided <= search->remote.count && !search->guided_supply) {
					const guidebot_switch_candidate candidate = next_guided_candidate(&search->remote);
					const guidebot_trigger_gate *gate = &search->gates[candidate.gate];
					const int wall = view->wall_num(view->user, gate->from, gate->side);
					if (!gate->resolved && current_switch_link(view, candidate.source, wall) >= 0 &&
					    view->wall_type(view->user, wall) == view->wall_type_closed)
						try_guided_opener(view, search, candidate.gate, candidate.source);
					++work;
					if (search->head < search->tail || search->ready)
						search->phase = SEARCH_ROOMS;
					continue;
				}
				/* The request owner can enable the same secret reactor
				 * fallback for a loose supply as for a rescue. Preserve
				 * adjacent contact and ordinary carrier opportunities. */
				const int allow_reactor = objects ? search->rescue_room < 0 &&
				                                        (search->reach_hostage || ((objects->allow_supply_reactor & GUIDEBOT_REACTOR_SUPPLY_LOOSE) && !objects->carrier_count))
				                                  : target_special == view->segment_special_fuelcen;
				const level_metadata_route_step *reactor;
				if (!search->waiting_for_opening && allow_reactor &&
				    search->next_reactor_gate < search->gate_count &&
				    (reactor = station_reactor(view, search))) {
					visit_reactor_gate(view, search, reactor);
					++work;
					if (search->head < search->tail)
						search->phase = SEARCH_ROOMS;
					continue;
				}
				/* Try the reflected doors only after ordinary solutions have
				 * failed. Every gate examined consumes a unit of work. */
				if (allow_reactor && search->reach_hostage && !search->waiting_for_opening &&
				    search->phoenix_stock && search->phoenix_reverse_door &&
				    search->next_phoenix_gate < search->gate_count && search->phoenix_door_trials < GUIDEBOT_SWITCH_SOURCES) {
					try_remote_door(view, search, search->next_phoenix_gate++, -1, DOOR_PHOENIX);
					++work;
					if (search->head < search->tail)
						search->phase = SEARCH_ROOMS;
					continue;
				}
				if (objects && search->allow_guided_return && search->guided_approach && !search->waiting_for_opening &&
				    search->guided_door_count < GUIDEBOT_GUIDED_DOORS && search->next_guided_return_gate < search->gate_count) {
					try_remote_door(view, search, search->next_guided_return_gate++, -1, DOOR_GUIDED_RETURN);
					++work;
					if (search->head < search->tail)
						search->phase = SEARCH_ROOMS;
					continue;
				}
				if (objects && search->reach_hostage && !search->waiting_for_opening && search->stock_door_probe &&
				    search->stock_missile_supply && !search->stock_door_supply && search->next_stock_gate < search->gate_count) {
					const int result = try_stock_door(view, search, search->next_stock_gate);
					if (result == GUIDEBOT_ROUTE_CERTIFIER_PENDING)
						return result;
					++search->next_stock_gate;
					++work;
					if (search->head < search->tail || search->ready)
						search->phase = SEARCH_ROOMS;
					continue;
				}
				if (!objects || !objects->carrier_count)
					break;
				search->phase = SEARCH_CARRIERS;
				search->next_object = 0;
				continue;
			}
			visit_remote_switch(view, search);
			++work;
			if (search->head < search->tail || search->ready)
				search->phase = SEARCH_ROOMS;
			continue;
		}
		if (search->phase == SEARCH_OPENERS) {
			if (search->ready || search->next_gate < search->gate_count) {
				visit_opener(view, search);
				++work;
				continue;
			}
			if (search->head < search->tail) {
				search->phase = SEARCH_ROOMS;
				continue;
			}
			if (!search->door_count || !view->object_count || !view->object_type || !view->object_id || !view->object_segment) {
				search->phase = SEARCH_REMOTE;
				continue;
			}
			search->object_count = search->indexed_keys ? search->key_source_count : view->object_count(view->user);
			if (search->object_count <= 0 || search->object_count > LEVEL_METADATA_MAX_OBJECTS) {
				search->phase = SEARCH_REMOTE;
				continue;
			}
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
		search->phase = search->head == search->tail && !search->ready ? SEARCH_REMOTE : SEARCH_ROOMS;
	}
	search->phase = SEARCH_IDLE;
	if (objects && search->rescue_room >= 0 && search->reach_hostage) {
		const int result = describe_route(view, search, search->rescue_from, route);
		route->destination = search->rescue_room;
		route->destination_object = objects->by_room[route->destination] - 1;
		return result;
	}
	if (objects && objects->preferred && !objects->fallback && !objects->carrier_count &&
	    search->fallback_room >= 0 && objects->by_room[search->fallback_room]) {
		const int room = search->fallback_room;
		route->destination_object = objects->by_room[room] - 1;
		return describe_route(view, search, room, route);
	}
	if (objects && objects->fallback && search->fallback_room >= 0 && objects->fallback(search->fallback_room)) {
		route->destination_object = -1;
		return describe_route(view, search, search->fallback_room, route);
	}
	return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
}

static int find_requested_goal(
    const level_metadata_scan_view *view, int target_special, const guidebot_object_index *objects,
    guidebot_goal_search *search, guidebot_requested_route *route,
    const guidebot_route_certifier_budget *budget, const guidebot_route_certifier_budget *rooms)
{
	if (!view || !search || !route || !view->segment_child || (!objects && !view->segment_special) ||
	    view->num_segments <= 0 || view->num_segments > LEVEL_METADATA_MAX_SEGMENTS ||
	    view->num_walls < 0 || view->num_walls > LEVEL_METADATA_MAX_WALLS ||
	    view->start_segment < 0 || view->start_segment >= view->num_segments)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	route->requires_smart_missile = 0;
	/* The load-time planner may have spent its entire collision allowance.
	 * Give each live slice an independent pass and restore the analysis
	 * counters even on pending or failed searches. Explicit diagnostic
	 * limits still apply when the native view declines a separate pass. */
	const int separate = view->route_recovery_collision_budget &&
	                     view->route_recovery_collision_budget(view->user, 1);
	/* Explicit analysis limits must still run real sweeps. A cancelled
	 * collision pass cannot certify a restricted or blocked entrance. */
	guidebot_transit_cache *cache = separate ? search->transits : NULL;
	int result = advance_goal_search(view, target_special, objects, search, route, budget, cache, 0);
	if (result == GUIDEBOT_ROUTE_CERTIFIER_PENDING && rooms && separate)
		result = advance_goal_search(view, target_special, NULL, search, route, rooms, cache, 1);
	if (separate && !view->route_recovery_collision_budget(view->user, 0)) {
		if (cache)
			cache->num_segments = 0;
		guidebot_cancel_goal_search(search);
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	}
	return result;
}

int guidebot_find_facility(
    const level_metadata_scan_view *view, int target_special,
    guidebot_goal_search *search, guidebot_requested_route *route,
    const guidebot_route_certifier_budget *budget)
{
	return find_requested_goal(view, target_special, NULL, search, route, budget, NULL);
}

int guidebot_find_live_station(const level_metadata_scan_view *view,
                               guidebot_goal_search *search, guidebot_requested_route *route,
                               guidebot_route_certifier_clock clock_us, void *clock_user)
{
	if (!view)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	/* Yield at 750 us to leave room for the caller and the last edge.
	 * Both passes share a clock origin and retain finite work caps. Only
	 * cached room edges can use the remaining fraction of a millisecond. */
	const unsigned long long start = clock_us ? clock_us(clock_user) : 0;
	const guidebot_route_certifier_budget normal = { clock_us, clock_user, start + 750, 512 };
	const guidebot_route_certifier_budget rooms = { clock_us, clock_user, start + 250, 1536 };
	return find_requested_goal(view, view->segment_special_fuelcen, NULL, search, route, &normal, &rooms);
}

int guidebot_find_indexed_object(
    const level_metadata_scan_view *view, const guidebot_object_index *objects,
    guidebot_goal_search *search, guidebot_requested_route *route,
    const guidebot_route_certifier_budget *budget)
{
	if (!view || !objects || !objects->by_room || objects->carrier_count < 0 || objects->carrier_count > LEVEL_METADATA_MAX_OBJECTS ||
	    (objects->carrier_count && (!objects->carrier_object || !view->object_count || !view->object_segment)))
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	return find_requested_goal(view, -1, objects, search, route, budget, NULL);
}
