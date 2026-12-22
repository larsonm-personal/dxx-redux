#include "guidebot_goal_search.h"

#include <stdio.h>
#include <string.h>

/* A first action identifies a key, trigger source, breakable face or robot's linked door. */
enum {
	FIRST_SWITCH = 3,
	FIRST_BREAKABLE = FIRST_SWITCH + LEVEL_METADATA_MAX_WALLS,
	FIRST_ROBOT = FIRST_BREAKABLE + LEVEL_METADATA_MAX_WALLS,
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
	const int key = view->wall_keys ? view->wall_keys(view->user, wall) : view->wall_key_none;
	if (view->wall_type && view->wall_type(view->user, wall) == view->wall_type_door &&
	    (!key || key == view->wall_key_none) &&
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
	if ((!view->next_linked_trigger_wall && !view->wall_can_be_damaged && !view->robot_unlock_owner) || !view->wall_num ||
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

/* A wall can also have a linked opener. Prefer that route when ready,
 * then try direct damage from the approached face. Never treat a
 * breakable back face as permission to cross a different front face. */
static void try_breakable_wall(const level_metadata_scan_view *view, guidebot_goal_search *search,
                               const guidebot_trigger_gate *gate)
{
	const int wall = view->wall_num(view->user, gate->from, gate->side);
	if (wall < 0 || wall >= view->num_walls ||
	    view->wall_type(view->user, wall) != view->wall_type_blastable ||
	    !view->wall_can_be_damaged || !view->wall_can_be_damaged(view->user, wall) ||
	    view->wall_segment(view->user, wall) != gate->from || view->wall_side(view->user, wall) != gate->side ||
	    guidebot_route_entry_rule(view, gate->from, gate->side, 1) != LEVEL_METADATA_ENTRY_NORMAL ||
	    !clear_from_room_center(view, search, gate->from, wall))
		return;
	const int first = gate->first_action >= 0 ? gate->first_action : FIRST_BREAKABLE + wall;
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
	if (search->distance[approach] < 0 ||
	    (shootable && approach == room && !clear_from_room_center(view, search, room, source))) {
		/* Keep only rejected shootable sources for the deferred pass. A
		 * source might still become reachable by ordinary progression. */
		if (!link && shootable && view->live_switch_center_hit && search->remote.count < GUIDEBOT_SWITCH_LINKS) {
			guidebot_switch_candidate *candidate = &search->remote.candidates[search->remote.count++];
			candidate->gate = (unsigned short) index;
			candidate->source = (unsigned short) source;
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
				try_breakable_wall(view, search, gate);
			try_robot_unlock(view, search, index, 0);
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
	if (!opener_matches_gate(view, trigger, wall, view->wall_num(view->user, gate->from, gate->side)))
		return;
	/* A delayed switch is already armed. Its eventual action or a change
	 * to its eligibility will wake this search. Keep other openers live. */
	if (view->trigger_is_pending && view->trigger_is_pending(view->user, trigger)) {
		search->waiting_for_opening = 1;
		return;
	}
	try_opener(view, search, index, source, 0);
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
	if (scan->next >= scan->count) {
		visit_switch_entry(view, search);
		return;
	}
	const guidebot_switch_candidate entry = scan->candidates[scan->next];
	const int source = entry.source;
	if (!scan->tail) {
		if (search->gates[entry.gate].resolved || source >= view->num_walls || search->remote_approach[source] < 0 ||
		    !view->wall_is_shootable_trigger(view->user, source) ||
		    guidebot_trigger_is_spent(view, view->wall_trigger(view->user, source))) {
			++scan->next;
			return;
		}
		if (search->remote_approach[source] > 0) {
			++scan->next;
			try_opener(view, search, entry.gate, source, 0);
			return;
		}
		const int start = view->wall_segment(view->user, source);
		if (start < 0 || start >= view->num_segments || scan->sources >= GUIDEBOT_SWITCH_SOURCES || scan->trials >= GUIDEBOT_SWITCH_TRIALS) {
			++scan->next;
			return;
		}
		++scan->sources;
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
	if (scan->depth[index] < GUIDEBOT_SWITCH_DEPTH) {
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES && scan->tail < GUIDEBOT_SWITCH_NEIGHBORS; ++side) {
			const int next = view->segment_child(view->user, room, side);
			if (next < 0 || next >= view->num_segments)
				continue;
			int seen = 0;
			while (seen < scan->tail && scan->room[seen] != next)
				++seen;
			if (seen == scan->tail) {
				scan->room[scan->tail] = (unsigned short) next;
				scan->depth[scan->tail++] = (unsigned char) (scan->depth[index] + 1);
			}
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

static int describe_route(const level_metadata_scan_view *view, const guidebot_goal_search *search,
                          int destination, guidebot_requested_route *route)
{
	static const char *const names[] = { "blue key", "red key", "gold key" };
	const int action = search->first_action[destination];
	route->destination = destination;
	route->has_prerequisite = action >= 0;
	if (action < 0)
		return GUIDEBOT_ROUTE_CERTIFIER_VALID;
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
	if (action >= FIRST_BREAKABLE) {
		const int wall = action - FIRST_BREAKABLE;
		const int room = view->wall_segment(view->user, wall);
		const int side = view->wall_side(view->user, wall);
		if (room < 0 || room >= view->num_segments || search->distance[room] < 0 || search->first_action[room] >= 0 ||
		    !view->wall_can_be_damaged(view->user, wall))
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		level_metadata_route_step *step = &route->prerequisite;
		memset(step, 0, sizeof(*step));
		step->kind = LEVEL_METADATA_ROUTE_BLASTABLE_WALL;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL;
		step->trigger_num = step->key_index = step->key_carrier_objnum = -1;
		step->seg = step->path_terminal_segment = room;
		step->path_segment_count = search->distance[room] + 1;
		step->side = side;
		step->wall_num = wall;
		step->activation_pos_valid = view->segment_center(view->user, room, step->activation_pos);
		step->aim_pos_valid = view->side_center(view->user, room, side, step->aim_pos);
		step->label_pos_valid = step->aim_pos_valid;
		memcpy(step->label_pos, step->aim_pos, sizeof(step->label_pos));
		snprintf(step->label, sizeof(step->label), "Destroy blastable wall");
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
			    (!search->remote.ready && search->remote.next >= search->remote.count &&
			     search->remote.next_entry >= search->remote.entry_count)) {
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
