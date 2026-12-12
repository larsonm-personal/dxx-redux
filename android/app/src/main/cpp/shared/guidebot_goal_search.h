#ifndef DXX_GUIDEBOT_GOAL_SEARCH_H
#define DXX_GUIDEBOT_GOAL_SEARCH_H

#include "guidebot_route_certifier.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef _MSC_VER
#pragma pack(push, 8)
#endif

/* The destination survives a detour. Only the first outstanding action is
 * published, since the world may change before the player performs it. */
typedef struct guidebot_requested_route {
	int destination;
	int destination_object;
	int has_prerequisite;
	level_metadata_route_step prerequisite;
} guidebot_requested_route;

typedef struct guidebot_room_visit {
	unsigned short room;
	short first_action;
	unsigned char exits;
} guidebot_room_visit;

typedef struct guidebot_deferred_door {
	int from;
	int to;
	int key;
	int wall;
	int first_action;
	unsigned int exits;
} guidebot_deferred_door;

/* A switch may be reached after its linked gate, or the other way
 * around. Link the waiting gate to the source room or contact face. */
typedef struct guidebot_trigger_gate {
	int from, to;
	int side, reverse;
	int first_action;
	unsigned int exits;
	int resolved;
} guidebot_trigger_gate;

typedef struct guidebot_gate_link {
	unsigned short gate;
	/* LEVEL_METADATA_MAX_WALLS denotes the gate's robot unlock */
	unsigned short source;
	int next;
} guidebot_gate_link;

/* A bounded reverse neighborhood is only a source of firing positions.
 * It never adds to the set of accessible rooms. */
enum {
	GUIDEBOT_SWITCH_NEIGHBORS = 48,
	GUIDEBOT_SWITCH_LINKS = 64,
	GUIDEBOT_SWITCH_SOURCES = 8,
	GUIDEBOT_SWITCH_TRIALS = 32,
	GUIDEBOT_SWITCH_DEPTH = 5
};

typedef struct guidebot_switch_candidate {
	unsigned short gate, source;
} guidebot_switch_candidate;

typedef struct guidebot_waiting_approach {
	unsigned short room, source, next;
} guidebot_waiting_approach;

typedef struct guidebot_switch_entry {
	unsigned short room, source;
} guidebot_switch_entry;

typedef struct guidebot_switch_stance {
	int source, position[3];
} guidebot_switch_stance;

/* Validate a switch inside an already approved hidden door. */
enum guidebot_alcove_check {
	GUIDEBOT_ALCOVE_BLOCKER,
	GUIDEBOT_ALCOVE_DOOR,
	GUIDEBOT_ALCOVE_CENTER,
	GUIDEBOT_ALCOVE_EMITTER,
	GUIDEBOT_ALCOVE_ENTRY
};

typedef struct guidebot_switch_search {
	guidebot_switch_candidate candidates[GUIDEBOT_SWITCH_LINKS];
	unsigned short paired_door[GUIDEBOT_SWITCH_SOURCES], paired_trigger[GUIDEBOT_SWITCH_SOURCES];
	int next_alcove, alcove_trials, alcove_check, alcove_pose[3];
	int next_pair;
	int count, next, head, tail;
	unsigned short room[GUIDEBOT_SWITCH_NEIGHBORS];
	unsigned char depth[GUIDEBOT_SWITCH_NEIGHBORS];
	/* Sparse, one-based lists of skipped positions, grouped by room. */
	unsigned short waiting[GUIDEBOT_SWITCH_LINKS], ready, saved;
	guidebot_waiting_approach approaches[GUIDEBOT_SWITCH_SOURCES * GUIDEBOT_SWITCH_NEIGHBORS];
	/* One deferred entrance per missed center. Only accepted offsets need coordinates. */
	guidebot_switch_entry entries[GUIDEBOT_SWITCH_TRIALS];
	guidebot_switch_stance stances[GUIDEBOT_SWITCH_SOURCES];
	unsigned int entry_count, next_entry, stance_count;
	int next_prepared, prepared_room, opening;
	unsigned int prepared_count;
	unsigned short prepared_sources[GUIDEBOT_SWITCH_SOURCES], prepared_steps[GUIDEBOT_SWITCH_SOURCES];
	unsigned int sources, trials, work;
	int closer_cursor;
	unsigned int closer_links;
} guidebot_switch_search;

/* Optional, owned by the live request controller. Clear num_segments on
 * level or wall changes. Inventory and moving objects do not affect the
 * ship hull sweep through an entrance. */
typedef struct guidebot_transit_cache {
	int num_segments, radius;
	unsigned char exits[LEVEL_METADATA_MAX_SEGMENTS][LEVEL_METADATA_MAX_SIDES];
} guidebot_transit_cache;

/* Distinguish exact door misses from exhausted switch neighborhoods. */
enum { GUIDEBOT_MISSED_REMOTE_DOOR = -2,
	   GUIDEBOT_RESTORE_CONTACT_BASE = -3 };

typedef struct guidebot_goal_search {
	/* Optional live proof of an ordinary shot on the back of a locked door */
	const level_metadata_route_step *(*door_approach)(int wall, unsigned char *observed, int *missed, int *laser);
	const level_metadata_route_step *(*unlock_door)(int back, int source, unsigned char *observed);
	int (*alcove_shot)(int room, int source, int door, int check, const int *entry, unsigned char *observed);
	/* At most one fully prepared short guided opening per level. */
	const level_metadata_route_step *(*guided_approach)(int source, int gate, unsigned char *observed, int *room, int *supply);
	int guided_gate, guided_supply;
	int (*switch_door)(int room, int source, const int *pose, unsigned char *observed);
	int (*recess_shot)(int wall, unsigned char *observed);
	unsigned int recess_trials;
	unsigned int door_trials;
	/* Zero when unused, -1 unavailable, positive for a specific laser level. */
	int door_laser;
	/* Borrowed for this request. Only current, verified positions may be used. */
	const level_metadata_state *prepared;
	int (*prepared_reachable)(const level_metadata_route_step *step, unsigned char *observed);
	int (*after_open)(int room, const int position[3], int source, int wall, unsigned char *observed);
	guidebot_transit_cache *transits;
	int phase;
	int start;
	int keys;
	int target_special;
	int num_segments;
	int head, tail, side;
	/* Each arrival must add at least one previously unseen exit */
	guidebot_room_visit queue[LEVEL_METADATA_MAX_SEGMENTS * LEVEL_METADATA_MAX_SIDES];
	unsigned char seen_exits[LEVEL_METADATA_MAX_SEGMENTS];
	int distance[LEVEL_METADATA_MAX_SEGMENTS];
	int first_action[LEVEL_METADATA_MAX_SEGMENTS];
	unsigned char observed_wall[LEVEL_METADATA_MAX_WALLS];
	unsigned char observed_robot[(LEVEL_METADATA_MAX_OBJECTS + 7) / 8];
	unsigned char observed_exploration[LEVEL_METADATA_MAX_SEGMENTS];
	int observed_reactor, observed_keys;
	int waiting_for_opening;
	/* Either face of a passage can own the only wall. */
	guidebot_deferred_door doors[2 * LEVEL_METADATA_MAX_WALLS];
	int door_count, next_door;
	guidebot_trigger_gate gates[2 * LEVEL_METADATA_MAX_WALLS];
	int gate_count, next_gate, face, opener;
	int contact_action[LEVEL_METADATA_MAX_WALLS];
	unsigned char observed_trigger[LEVEL_METADATA_MAX_TRIGGERS];
	unsigned char shot_checked[LEVEL_METADATA_MAX_WALLS];
	/* 0 untried, -1 exhausted, -2 missed door, positive room + 1, or -(contact + 3) */
	short remote_approach[LEVEL_METADATA_MAX_WALLS];
	guidebot_switch_search remote;
	int waiting[LEVEL_METADATA_MAX_SEGMENTS + LEVEL_METADATA_MAX_WALLS];
	int ready, link_count;
	/* Two faces per wall link and one approached face per robot unlock */
	guidebot_gate_link links[(2 * LEVEL_METADATA_MAX_WALLS + LEVEL_METADATA_MAX_TRIGGERS) * LEVEL_METADATA_MAX_ROUTE_LINKS];
	unsigned int examined_openers;
	int object_count, next_object;
	int key_object[3];
	int key_sources[LEVEL_METADATA_MAX_OBJECTS];
	int key_source_count;
	int indexed_keys;
	unsigned int evaluated_edges, examined_objects, examined_doors;
} guidebot_goal_search;

#ifdef _MSC_VER
#pragma pack(pop)
#endif

/* Zero-initialize the workspace. Cancel the job on a relevant world change.
 * Each slice consumes at most the specified number of sides, objects and doors. */
int guidebot_find_facility(
    const level_metadata_scan_view *view, int target_special,
    guidebot_goal_search *search, guidebot_requested_route *route,
    const guidebot_route_certifier_budget *budget);
/* The stable room table stores one-based loose object numbers. Only
 * when no loose goal is reachable, consult eligible moving carriers in
 * their current rooms using the completed graph. */
typedef struct guidebot_object_index {
	const unsigned short *by_room;
	int carrier_count;
	int (*carrier_object)(void *user, int index);
} guidebot_object_index;

int guidebot_find_indexed_object(
    const level_metadata_scan_view *view, const guidebot_object_index *objects,
    guidebot_goal_search *search, guidebot_requested_route *route,
    const guidebot_route_certifier_budget *budget);
void guidebot_cancel_goal_search(guidebot_goal_search *search);
/* True when this search tested the face and could not hit it. */
int guidebot_goal_missed_face(const guidebot_goal_search *search, int wall);
/* Alternate switch position, valid until cancellation or the next search. */
const int *guidebot_goal_switch_position(const guidebot_goal_search *search, int source, int room);

#ifdef __cplusplus
}
#endif
#endif
