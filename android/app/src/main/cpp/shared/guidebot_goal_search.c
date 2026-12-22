#include "guidebot_goal_search.h"

#include <stdio.h>
#include <string.h>

/* A first action identifies a key, trigger source, local wall or robot's linked door. */
enum {
	FIRST_SWITCH = 3,
	FIRST_WALL = FIRST_SWITCH + LEVEL_METADATA_MAX_WALLS,
	FIRST_ROBOT = FIRST_WALL + LEVEL_METADATA_MAX_WALLS,
	FIRST_REMOTE_DOOR = FIRST_ROBOT + LEVEL_METADATA_MAX_WALLS,
	FIRST_GUIDED = FIRST_REMOTE_DOOR + LEVEL_METADATA_MAX_WALLS,
	FIRST_SWITCH_DOOR = FIRST_GUIDED + LEVEL_METADATA_MAX_WALLS,
	ALL_EXITS = (1u << LEVEL_METADATA_MAX_SIDES) - 1
};

enum search_phase {
	SEARCH_IDLE,
	SEARCH_ROOMS,
	SEARCH_OPENERS,
	SEARCH_KEYS,
	SEARCH_DOORS,
	SEARCH_REMOTE,
	SEARCH_CARRIERS
};

void guidebot_cancel_goal_search(guidebot_goal_search *search)
{
	search->phase = SEARCH_IDLE;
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
	search->num_segments = view->num_segments;
	search->head = search->side = search->door_count = 0;
	search->tail = 1;
	search->key_source_count = search->indexed_keys = 0;
	search->next_gate = search->gate_count = search->face = search->opener = 0;
	search->link_count = search->ready = 0;
	search->guided_supply = 0;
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
static void join_links(guidebot_goal_search *search, int *list, int other)
{
	if (!other)
		return;
	if (*list) {
		const int next = search->links[*list - 1].next;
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
static unsigned int available_exits(const level_metadata_scan_view *view, int from, int side, int to, int reverse, guidebot_transit_cache *cache)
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
	if ((!view->next_linked_trigger_wall && !view->wall_can_be_damaged && !view->robot_unlock_owner && !view->wall_clip_flags) || !view->wall_num ||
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
	const guidebot_trigger_gate gate = { from, to, side, reverse, first, exits, 0 };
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
	entry->next = link;
	join_links(search, &search->waiting[index], link);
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
	return type == view->trigger_type_open_wall;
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

enum { SHOT_FROM_ENTRANCE = 3 };

/* Cache an alternate shot only after the ordinary room center fails.
 * It must be reachable through the same chain of prerequisites. */
static int can_shoot_local_wall(const level_metadata_scan_view *view, guidebot_goal_search *search,
                                const guidebot_trigger_gate *gate, int wall)
{
	if (clear_from_room_center(view, search, gate->from, wall))
		return 1;
	if (search->shot_checked[wall] == SHOT_FROM_ENTRANCE) {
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
	if (trigger >= 0) {
		if (trigger >= view->num_triggers || trigger >= LEVEL_METADATA_MAX_TRIGGERS ||
		    view->wall_type(view->user, wall) != view->wall_type_door || !view->wall_is_shootable_trigger ||
		    view->wall_is_shootable_trigger(view->user, wall))
			return 0;
		const int effect = level_metadata_trigger_effect_type(view, trigger);
		if (effect != view->trigger_type_toggle_door && effect != view->trigger_type_open_door)
			return 0;
	}
	++search->recess_trials;
	search->remote_approach[wall] = -1;
	const int room = search->recess_shot(wall, search->observed_wall);
	if (room < 0 || room >= view->num_segments || search->distance[room] < 0 ||
	    search->distance[room] + 1 != search->distance[gate->from] || search->seen_exits[room] != ALL_EXITS ||
	    search->first_action[room] != gate->first_action)
		return 0;
	if (gate->first_action < 0) {
		guidebot_switch_stance *stance = &search->remote.stances[search->remote.stance_count];
		if (!view->segment_center(view->user, room, stance->position))
			return 0;
		stance->source = wall;
		++search->remote.stance_count;
	}
	search->remote_approach[wall] = (short) (room + 1);
	search->shot_checked[wall] = SHOT_FROM_ENTRANCE;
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

static int robot_unlock_owner(const level_metadata_scan_view *view, int wall)
{
	if (!view->robot_unlock_owner || wall < 0 || wall >= view->num_walls ||
	    view->wall_type(view->user, wall) != view->wall_type_door || !view->wall_flags ||
	    !(view->wall_flags(view->user, wall) & view->wall_flag_door_locked) ||
	    !view->wall_keys || !view->object_count || !view->object_type || !view->object_segment)
		return -1;
	const int key = view->wall_keys(view->user, wall);
	if (key && key != view->wall_key_none)
		return -1;
	const int owner = view->robot_unlock_owner(view->user, wall);
	if (owner < 0 || owner >= LEVEL_METADATA_MAX_OBJECTS || owner >= view->object_count(view->user) ||
	    view->object_type(view->user, owner) != view->obj_type_robot ||
	    (view->object_is_companion && view->object_is_companion(view->user, owner)) ||
	    (view->object_flags && (view->object_flags(view->user, owner) & view->obj_flag_should_be_dead)))
		return -1;
	return owner;
}

static void try_robot_unlock(const level_metadata_scan_view *view, guidebot_goal_search *search, int index, int link)
{
	guidebot_trigger_gate *gate = &search->gates[index];
	if (gate->resolved || !view->robot_unlock_owner)
		return;
	const int wall = view->wall_num(view->user, gate->from, gate->side);
	const int owner = robot_unlock_owner(view, wall);
	if (owner < 0)
		return;
	search->observed_robot[owner / 8] |= 1u << (owner % 8);
	const int room = view->object_segment(view->user, owner);
	if (room < 0 || room >= view->num_segments)
		return;
	if (search->distance[room] < 0) {
		wait_for(search, room, index, LEVEL_METADATA_MAX_WALLS, link);
		return;
	}
	int first = gate->first_action;
	if (first < 0)
		first = search->first_action[room];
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
		first = FIRST_SWITCH + source;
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

/* A locked face may share a door with an unlocked reverse face. Use an
 * existing firing pose only when the player can already reach both the
 * front of the door and the firing room without this opening */
static void try_remote_door(const level_metadata_scan_view *view, guidebot_goal_search *search, int index, int unlock)
{
	guidebot_trigger_gate *gate = &search->gates[index];
	if (!search->door_approach || gate->resolved || gate->first_action >= 0 ||
	    search->door_trials >= GUIDEBOT_SWITCH_SOURCES || search->remote.stance_count >= GUIDEBOT_SWITCH_SOURCES ||
	    !view->wall_flags || !view->wall_keys || !view->wall_trigger)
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
	if (!step || step->wall_num != back || step->seg < 0 || step->seg >= view->num_segments ||
	    search->distance[step->seg] < 0 || search->first_action[step->seg] >= 0)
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
	guidebot_switch_stance *stance = &search->remote.stances[search->remote.stance_count++];
	stance->source = (unsigned short) back;
	memcpy(stance->position, step->activation_pos, sizeof(stance->position));
	search->remote_approach[back] = (short) (step->seg + 1);
	gate->resolved = 1;
	reach(search, gate->from, gate->to, FIRST_REMOTE_DOOR + back, gate->exits);
}

/* A prepared opening grants only the linked edge. Its launch point and
 * any required supply must be accessible before crossing that edge. */
static void try_guided_opener(const level_metadata_scan_view *view, guidebot_goal_search *search, int index, int source)
{
	guidebot_trigger_gate *gate = &search->gates[index];
	if (!search->guided_approach || gate->resolved || gate->first_action >= 0 || search->guided_supply ||
	    search->remote.stance_count >= GUIDEBOT_SWITCH_SOURCES || !view->wall_is_shootable_trigger(view->user, source) ||
	    guidebot_route_entry_rule(view, gate->from, gate->side, 1) != LEVEL_METADATA_ENTRY_NORMAL)
		return;
	const int wall = view->wall_num(view->user, gate->from, gate->side);
	int room = -1;
	const level_metadata_route_step *step = search->guided_approach(source, wall, search->observed_wall, &room, &search->guided_supply);
	if (!step || room < 0 || room >= view->num_segments || search->distance[room] < 0 || search->first_action[room] >= 0 ||
	    step->seg < 0 || step->seg >= view->num_segments || search->distance[step->seg] < 0 || search->first_action[step->seg] >= 0)
		return;
	if (step->kind != LEVEL_METADATA_ROUTE_POWERUP) {
		if (step->wall_num < 0 || step->wall_num >= view->num_walls || step->seg != room)
			return;
		guidebot_switch_stance *stance = &search->remote.stances[search->remote.stance_count++];
		stance->source = (unsigned short) step->wall_num;
		memcpy(stance->position, step->activation_pos, sizeof(stance->position));
		search->remote_approach[step->wall_num] = (short) (room + 1);
	}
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
			try_remote_door(view, search, index, -1);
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
			try_remote_door(view, search, index, source);
		return;
	}
	/* A delayed switch is already armed. Its eventual action or a change
	 * to its eligibility will wake this search. Keep other openers live. */
	if (view->trigger_is_pending && view->trigger_is_pending(view->user, trigger)) {
		search->waiting_for_opening = 1;
		return;
	}
	try_opener(view, search, index, source, 0);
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

/* A failed switch shot can have one keyed door in front of it. The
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
	const int door = paired_shot(view, search, source, trigger, &room, &pose);
	if (door < 0 || door >= view->num_walls)
		return;
	const int key = required_wall_key(view, door);
	if (key < 0)
		return;
	search->observed_keys |= 1 << key;
	gate->resolved = 1;
	if (!(search->keys & (1 << key))) {
		const guidebot_deferred_door deferred = { gate->from, gate->to, key, barrier, gate->first_action, gate->exits };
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
		if (view->live_switch_entry_pose && search->distance[room] > 0 && scan->entry_count < GUIDEBOT_SWITCH_TRIALS) {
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
static void visit_switch_entry(const level_metadata_scan_view *view, guidebot_goal_search *search)
{
	guidebot_switch_search *scan = &search->remote;
	const guidebot_switch_entry entry = scan->entries[scan->next_entry++];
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

/* A switch on a removed wall cannot be hit. One reachable crossing
 * can put it back, leaving the player facing the restored switch.
 * Enumerate one indexed link per slice unit. Recheck the actual shot
 * after the contact fires and its wall finishes closing. */
static void visit_switch_closer(const level_metadata_scan_view *view, guidebot_goal_search *search,
                                guidebot_switch_candidate entry, int room)
{
	guidebot_switch_search *scan = &search->remote;
	const int source = entry.source;
	const int side = view->wall_side(view->user, source);
	const int contact = scan->closer_links < GUIDEBOT_SWITCH_LINKS
	                        ? view->next_linked_trigger_wall(view->user, room, side, &scan->closer_cursor)
	                        : -1;
	if (contact < 0 || contact >= view->num_walls) {
		scan->closer_cursor = 0;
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
	if (level_metadata_trigger_effect_type(view, trigger) != view->trigger_type_close_wall)
		return;
	if (view->trigger_is_pending && view->trigger_is_pending(view->user, trigger)) {
		search->waiting_for_opening = 1;
		return;
	}
	if (search->contact_action[contact] != 1 || view->wall_is_shootable_trigger(view->user, contact) ||
	    guidebot_trigger_is_spent(view, trigger))
		return;
	const int from = view->wall_segment(view->user, contact), exit = view->wall_side(view->user, contact);
	if (from < 0 || from >= view->num_segments || exit < 0 || exit >= LEVEL_METADATA_MAX_SIDES ||
	    view->wall_num(view->user, from, exit) != contact || !view->side_is_flyable(view->user, from, exit))
		return;
	const int stance = view->segment_child(view->user, from, exit);
	if (stance < 0 || stance >= view->num_segments || search->seen_exits[stance] != ALL_EXITS ||
	    search->first_action[stance] >= 0)
		return;
	/* Refuse to project through a second face that this same trigger
	 * closes at the firing position or between it and the switch. */
	const int count = view->trigger_link_count(view->user, trigger);
	if (count <= 0 || count > LEVEL_METADATA_MAX_ROUTE_LINKS)
		return;
	int restores = 0;
	for (int i = 0; i < count; ++i) {
		const int seg = view->trigger_link_segment(view->user, trigger, i);
		const int face = view->trigger_link_side(view->user, trigger, i);
		if (seg == room && face == side) {
			restores = 1;
			continue;
		}
		if (seg < 0 || seg >= view->num_segments || face < 0 || face >= LEVEL_METADATA_MAX_SIDES ||
		    seg == stance || seg == room || view->segment_child(view->user, seg, face) == stance ||
		    view->segment_child(view->user, seg, face) == room)
			return;
	}
	int position[3];
	if (!restores || !view->segment_center(view->user, stance, position))
		return;
	++scan->trials;
	if (!view->restored_switch_hit(view->user, stance, position, source, search->observed_wall))
		return;
	scan->closer_cursor = 0;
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

/* After exhausting ordinary switch positions, try a prepared
 * position for this particular switch. The room must have been reached
 * independently. Its prerequisite, if any, still takes precedence. */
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
		    step->requires_guided_missile || step->requires_phoenix || step->requires_vulcan ||
		    room < 0 || room >= view->num_segments || search->distance[room] < 0 ||
		    search->seen_exits[room] != ALL_EXITS || search->first_action[room] == FIRST_SWITCH + source)
			continue;
		scan->prepared_sources[scan->prepared_count++] = (unsigned short) source;
		/* Charge the full-hull approach and the exact switch hit to
		 * separate work items. Preserve the ordinary center trials. */
		if (!search->prepared_reachable(step, search->observed_wall))
			return;
		scan->prepared_steps[scan->prepared_count - 1] = (unsigned short) i;
		guidebot_switch_stance *stance = &scan->stances[scan->stance_count];
		stance->source = (unsigned short) source;
		memcpy(stance->position, step->activation_pos, sizeof(stance->position));
		scan->prepared_room = room + 1;
		return;
	}
}

/* A reachable crossing may remove the partition beyond a grate.
 * Require its live OPEN_WALL links to name both reciprocal faces,
 * never a visibility-only approach to the contact itself. */
static int passage_partition(const level_metadata_scan_view *view, guidebot_goal_search *search,
                             const guidebot_trigger_gate *gate, int room, int source, int *first)
{
	const guidebot_switch_search *scan = &search->remote;
	if (!search->after_open || !search->prepared || !scan->prepared_count)
		return -1;
	const int index = scan->prepared_steps[scan->prepared_count - 1];
	if (index < 2 || index >= search->prepared->route_step_count || index >= LEVEL_METADATA_MAX_ROUTE_STEPS)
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
	    level_metadata_trigger_effect_type(view, trigger) != view->trigger_type_open_wall ||
	    (view->trigger_is_pending && (view->trigger_is_pending(view->user, trigger) ||
	                                  view->trigger_is_pending(view->user, step->trigger_num))))
		return -1;
	const int contact = search->contact_action[wall] - 2;
	if (contact != gate->first_action || contact != search->first_action[room] || contact == FIRST_SWITCH + source)
		return -1;
	const int target = view->wall_segment(view->user, source);
	if (target < 0 || target >= view->num_segments)
		return -1;
	for (int i = 0; i < 2; ++i) {
		const int from = view->trigger_link_segment(view->user, trigger, i);
		const int side = view->trigger_link_side(view->user, trigger, i);
		if (from < 0 || from >= view->num_segments || from == room || side < 0 || side >= LEVEL_METADATA_MAX_SIDES ||
		    view->segment_child(view->user, from, side) != target ||
		    view->trigger_link_segment(view->user, trigger, 1 - i) != target)
			continue;
		const int reverse = view->reverse_side(view->user, from, target);
		if (reverse < 0 || reverse >= LEVEL_METADATA_MAX_SIDES || view->trigger_link_side(view->user, trigger, 1 - i) != reverse)
			continue;
		const int front = view->wall_num(view->user, from, side);
		const int back = view->wall_num(view->user, target, reverse);
		if (front < 0 || front >= view->num_walls || back < 0 || back >= view->num_walls || front == back ||
		    view->wall_type(view->user, front) != view->wall_type_closed || view->wall_type(view->user, back) != view->wall_type_closed)
			return -1;
		search->observed_wall[wall] = search->observed_wall[front] = search->observed_wall[back] = 1;
		search->observed_trigger[trigger] = 1;
		*first = contact < 0 ? FIRST_SWITCH + wall : contact;
		return front;
	}
	return -1;
}

/* Only after ordinary gates and keys stall, look through the nearby
 * geometry for a reachable room with a confirmed switch hit.
 * The expansion crosses walls for visibility candidates, never for access.
 * Limit each unit to one collision query and one room's six neighbors. */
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
		const guidebot_switch_stance *stance = &scan->stances[scan->stance_count];
		const int source = stance->source;
		guidebot_trigger_gate *gate = &search->gates[scan->candidates[scan->next_prepared - 1].gate];
		if (scan->opening) {
			const int wall = scan->opening - 1;
			scan->opening = 0;
			scan->prepared_room = 0;
			/* Only admit the dependency. The second shot must be proven
			 * again against real walls after the first switch operates. */
			int first = search->contact_action[wall] - 2;
			const int ok = (gate->first_action < 0 && switch_partition(view, search, room, source) == wall) ||
			               passage_partition(view, search, gate, room, source, &first) == wall;
			if (!gate->resolved && ok && search->after_open(room, stance->position, source, wall, search->observed_wall)) {
				gate->resolved = 1;
				open_contact(search, view->wall_num(view->user, gate->from, gate->side), first);
				reach(search, gate->from, gate->to, first, gate->exits);
			}
			return;
		}
		if (source >= 0 && source < view->num_walls && view->wall_is_shootable_trigger(view->user, source) &&
		    !guidebot_trigger_is_spent(view, view->wall_trigger(view->user, source)) &&
		    view->live_switch_center_hit(view->user, room, stance->position, source, search->observed_wall)) {
			search->remote_approach[source] = (short) (room + 1);
			++scan->stance_count;
			scan->next = 0;
		} else if (!gate->resolved) {
			int first;
			if (gate->first_action < 0)
				scan->opening = switch_partition(view, search, room, source) + 1;
			if (!scan->opening)
				scan->opening = passage_partition(view, search, gate, room, source, &first) + 1;
		}
		if (!scan->opening)
			scan->prepared_room = 0;
		return;
	}
	if (scan->next >= scan->count) {
		if (scan->next_entry < scan->entry_count)
			visit_switch_entry(view, search);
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
			visit_switch_closer(view, search, entry, start);
			return;
		}
		scan->room[0] = (unsigned short) start;
		scan->depth[0] = 0;
		scan->head = 0;
		scan->tail = 1;
	}
	const int index = scan->head++;
	const int room = scan->room[index];
	if (index && try_remote_position(view, search, source, room)) {
		scan->tail = 0;
		++scan->next;
		try_opener(view, search, entry.gate, source, 0);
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
		search->remote_approach[source] = -1;
		++scan->next;
		scan->tail = 0;
	}
}

static void visit_side(const level_metadata_scan_view *view, guidebot_goal_search *search, guidebot_transit_cache *cache)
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
	if (to < 0 || to >= view->num_segments)
		return;
	const int wall = view->wall_num ? view->wall_num(view->user, from, side) : -1;
	const int contact = wall >= 0 && wall < view->num_walls && view->wall_trigger && view->wall_is_shootable_trigger &&
	                    view->wall_trigger(view->user, wall) >= 0 && !view->wall_is_shootable_trigger(view->user, wall);
	/* Reaching both rooms by another route does not operate a trigger
	 * that requires crossing this particular face. */
	if (!contact && search->seen_exits[to] == ALL_EXITS)
		return;
	const int reverse = view->reverse_side ? view->reverse_side(view->user, from, to) : -1;
	const unsigned int exits = available_exits(view, from, side, to, reverse, cache);
	if (!exits || (!contact && !(exits & ~search->seen_exits[to])))
		return;
	watch_wall(view, search, from, side);
	watch_wall(view, search, to, reverse);
	/* An activated fading wall can still report closed, then transparent,
	 * before becoming flyable. Wait for the watched face to finish, while
	 * leaving other routes and ordinary opening doors available. */
	if (wall >= 0 && wall < view->num_walls && view->wall_is_opening && view->wall_type && view->side_is_flyable &&
	    view->wall_is_opening(view->user, wall) && view->wall_type(view->user, wall) != view->wall_type_door &&
	    !view->side_is_flyable(view->user, from, side)) {
		search->waiting_for_opening = 1;
		return;
	}
	if (guidebot_route_gate_player_accessible(view, from, side)) {
		if (contact)
			open_contact(search, wall, visit->first_action);
		reach(search, from, to, visit->first_action, exits);
		return;
	}
	defer_gate(view, search, from, side, to, reverse, visit->first_action, exits);
	const int key = required_key(view, from, side, to, reverse);
	if (key < 0)
		return;
	search->observed_keys |= 1 << key;
	/* Once a color is available, use it throughout this component. A
	 * corridor of same-color doors must never add one pass per door. */
	const guidebot_deferred_door door = { from, to, key, wall, visit->first_action, exits };
	if (!admit_door(view, search, &door) && search->door_count < 2 * LEVEL_METADATA_MAX_WALLS)
		search->doors[search->door_count++] = door;
}

static int describe_route(const level_metadata_scan_view *view, guidebot_goal_search *search,
                          int destination, guidebot_requested_route *route)
{
	static const char *const names[] = { "blue key", "red key", "gold key" };
	const int action = search->first_action[destination];
	route->destination = destination;
	route->has_prerequisite = action >= 0;
	/* Retain the inventory watch only for a revalidated first action. */
	search->door_laser = 0;
	if (action < 0)
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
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
		if (key < 0 || !(view->initial_key_mask & (1 << key)) || search->first_action[room] >= 0 ||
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
	if (action >= FIRST_GUIDED) {
		const int source = action - FIRST_GUIDED;
		int room = -1, supply = 0;
		const level_metadata_route_step *step = search->guided_approach(source, search->guided_gate, search->observed_wall, &room, &supply);
		if (!step || supply != search->guided_supply || step->seg < 0 || step->seg >= view->num_segments ||
		    search->distance[step->seg] < 0 || search->first_action[step->seg] >= 0)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		if (step->kind != LEVEL_METADATA_ROUTE_POWERUP) {
			const int *pose = guidebot_goal_switch_position(search, step->wall_num, step->seg);
			if (!pose || memcmp(pose, step->activation_pos, sizeof(step->activation_pos)))
				return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		}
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
		const int owner = robot_unlock_owner(view, wall);
		if (owner < 0)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		const int room = view->object_segment(view->user, owner);
		if (room < 0 || room >= view->num_segments || search->distance[room] < 0 || search->first_action[room] >= 0)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		level_metadata_route_step *step = &route->prerequisite;
		memset(step, 0, sizeof(*step));
		step->kind = LEVEL_METADATA_ROUTE_TRIGGER;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT;
		step->trigger_num = step->side = step->wall_num = step->key_index = -1;
		step->trigger_type = view->trigger_type_unlock_door;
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
		snprintf(step->label, sizeof(step->label), "Destroy robot to unlock door");
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	}
	if (action >= FIRST_WALL) {
		const int wall = action - FIRST_WALL;
		const int kind = local_wall_action(view, wall);
		const int face = view->wall_segment(view->user, wall);
		const int room = search->shot_checked[wall] == SHOT_FROM_ENTRANCE ? search->remote_approach[wall] - 1 : face;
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
		step->label_pos_valid = step->aim_pos_valid;
		memcpy(step->label_pos, step->aim_pos, sizeof(step->label_pos));
		snprintf(step->label, sizeof(step->label), "%s",
		         kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR ? "Open the marked hidden door" : "Destroy blastable wall");
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	}
	if (action >= FIRST_SWITCH) {
		const int source = action - FIRST_SWITCH;
		const int room = search->remote_approach[source] > 0
		                     ? search->remote_approach[source] - 1
		                     : view->wall_segment(view->user, source);
		if (room < 0 || room >= view->num_segments || search->distance[room] < 0 || search->first_action[room] >= 0)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		level_metadata_route_step *step = &route->prerequisite;
		guidebot_route_describe_access_trigger(view, source, room, search->distance, step);
		const int *position = guidebot_goal_switch_position(search, source, room);
		if (position) {
			memcpy(step->activation_pos, position, sizeof(step->activation_pos));
			step->activation_pos_valid = 1;
		}
		if (step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER) {
			step->switch_shot_quality = LEVEL_METADATA_SWITCH_SHOT_NONE;
			step->switch_shot_incidence_cosine = 0;
			if (view->wall_type(view->user, source) == view->wall_type_door) {
				step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER;
				snprintf(step->label, sizeof(step->label), "Pass through trigger %d", step->trigger_num);
			}
		}
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	}
	const int key = action;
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

static int advance_goal_search(
    const level_metadata_scan_view *view, int target_special, const guidebot_object_index *objects,
    guidebot_goal_search *search, guidebot_requested_route *route,
    const guidebot_route_certifier_budget *budget, guidebot_transit_cache *cache)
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
		if (search->phase == SEARCH_ROOMS) {
			if (search->head < search->tail) {
				const int room = search->queue[search->head].room;
				if (!search->side && (objects ? objects->by_room[room] != 0 : view->segment_special(view->user, room) == target_special)) {
					search->phase = SEARCH_IDLE;
					route->destination_object = objects ? objects->by_room[room] - 1 : -1;
					return describe_route(view, search, room, route);
				}
				visit_side(view, search, cache);
				++work;
				continue;
			}
			search->phase = SEARCH_OPENERS;
		}
		if (search->phase == SEARCH_CARRIERS) {
			if (!objects || search->next_object >= objects->carrier_count)
				break;
			const int object = objects->carrier_object(view->user, search->next_object++);
			++work;
			if (object < 0 || object >= LEVEL_METADATA_MAX_OBJECTS || object >= view->object_count(view->user))
				continue;
			const int room = view->object_segment(view->user, object);
			if (room < 0 || room >= view->num_segments || search->distance[room] < 0)
				continue;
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
	return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
}

static int find_requested_goal(
    const level_metadata_scan_view *view, int target_special, const guidebot_object_index *objects,
    guidebot_goal_search *search, guidebot_requested_route *route,
    const guidebot_route_certifier_budget *budget)
{
	if (!view || !search || !route || !view->segment_child || (!objects && !view->segment_special) ||
	    view->num_segments <= 0 || view->num_segments > LEVEL_METADATA_MAX_SEGMENTS ||
	    view->num_walls < 0 || view->num_walls > LEVEL_METADATA_MAX_WALLS ||
	    view->start_segment < 0 || view->start_segment >= view->num_segments)
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	/* The load-time planner may have spent its entire collision allowance.
	 * Give each live slice an independent pass and restore the analysis
	 * counters even on pending or failed searches. Explicit diagnostic
	 * limits still apply when the native view declines a separate pass. */
	const int separate = view->route_recovery_collision_budget &&
	                     view->route_recovery_collision_budget(view->user, 1);
	/* Explicit analysis limits must still run real sweeps. A cancelled
	 * collision pass cannot certify a restricted or blocked entrance. */
	guidebot_transit_cache *cache = separate ? search->transits : NULL;
	const int result = advance_goal_search(view, target_special, objects, search, route, budget, cache);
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
	return find_requested_goal(view, target_special, NULL, search, route, budget);
}

int guidebot_find_indexed_object(
    const level_metadata_scan_view *view, const guidebot_object_index *objects,
    guidebot_goal_search *search, guidebot_requested_route *route,
    const guidebot_route_certifier_budget *budget)
{
	if (!view || !objects || !objects->by_room || objects->carrier_count < 0 || objects->carrier_count > LEVEL_METADATA_MAX_OBJECTS ||
	    (objects->carrier_count && (!objects->carrier_object || !view->object_count || !view->object_segment)))
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	return find_requested_goal(view, -1, objects, search, route, budget);
}
