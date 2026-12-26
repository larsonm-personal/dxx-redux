#ifndef DXX_GUIDEBOT_GOAL_SEARCH_H
#define DXX_GUIDEBOT_GOAL_SEARCH_H

#include "guidebot_route_certifier.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { GUIDEBOT_GUIDED_DOORS = 4 };

/* Positive results identify the required laser level plus one. */
enum { GUIDEBOT_LINK_FLARE = -1,
	   GUIDEBOT_LINK_CONTACT = -2,
	   GUIDEBOT_LINK_OPENING = -3 };

#ifdef _MSC_VER
#pragma pack(push, 8)
#endif

/* The destination survives a detour. Only the first outstanding action is
 * published, since the world may change before the player performs it. */
typedef struct guidebot_requested_route {
	int destination;
	int destination_object;
	int has_prerequisite;
	int requires_smart_missile;
	level_metadata_route_step prerequisite;
} guidebot_requested_route;

typedef struct guidebot_room_visit {
	unsigned short room;
	short first_action;
	unsigned char exits;
} guidebot_room_visit;

typedef struct guidebot_deferred_door {
	short from, to;
	int wall;
	short first_action;
	signed char key;
	unsigned char exits;
} guidebot_deferred_door;

/* A switch may be reached after its linked gate, or the other way
 * around. Link the waiting gate to the source room or contact face. */
typedef struct guidebot_trigger_gate {
	short from, to;
	signed char side, reverse;
	short first_action;
	unsigned char exits, resolved;
} guidebot_trigger_gate;

typedef struct guidebot_gate_link {
	unsigned short gate;
	/* LEVEL_METADATA_MAX_WALLS denotes the gate's robot unlock */
	unsigned short source;
	unsigned short next;
} guidebot_gate_link;

/* A bounded reverse neighborhood is only a source of firing positions.
 * It never adds to the set of accessible rooms. */
enum {
	GUIDEBOT_SWITCH_NEIGHBORS = 48,
	GUIDEBOT_SWITCH_LINKS = 64,
	GUIDEBOT_SWITCH_SOURCES = 8,
	GUIDEBOT_SWITCH_TRIALS = 32,
	GUIDEBOT_SWITCH_DEPTH = 5,
	/* Continue after the two gun port trials. */
	GUIDEBOT_SWITCH_EDGE_FIRST = 7,
	GUIDEBOT_SWITCH_EDGE_LAST = GUIDEBOT_SWITCH_EDGE_FIRST + 3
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
	int source, position[3], aim[3];
} guidebot_switch_stance;

/* Only the first action of the chain is issued. Never project an
 * opening into the path used by either actor. */
enum guidebot_shutter_stage {
	GUIDEBOT_SHUTTER_BLOCKED,
	GUIDEBOT_SHUTTER_CLOSED,
	GUIDEBOT_SHUTTER_OPEN
};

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
	unsigned int outside_entry, outside_trials, outside_check, flare_stances;
	unsigned int grille_entry, grille_side, grille_check, grille_trials;
	int grille_laser, pair_laser, grille_candidate, return_blocker;
	int grille_wall, grille_gate, grille_first, grille_source;
	unsigned int laser_stances;
	int laser_switch;
	int flare_switch;
	int next_pair, next_guided;
	unsigned char guided_tried[(GUIDEBOT_SWITCH_LINKS + 7) / 8];
	int count, next, head, tail;
	unsigned short room[GUIDEBOT_SWITCH_NEIGHBORS];
	unsigned char depth[GUIDEBOT_SWITCH_NEIGHBORS];
	/* Sparse, one-based lists of skipped positions, grouped by room. */
	unsigned short waiting[GUIDEBOT_SWITCH_LINKS], ready, saved, deferred, deferred_tail;
	guidebot_waiting_approach approaches[GUIDEBOT_SWITCH_SOURCES * GUIDEBOT_SWITCH_NEIGHBORS];
	/* One deferred entrance per missed center. Only accepted offsets need coordinates. */
	guidebot_switch_entry entries[GUIDEBOT_SWITCH_TRIALS];
	guidebot_switch_stance stances[GUIDEBOT_SWITCH_SOURCES];
	unsigned int entry_count, next_entry, stance_count;
	int next_prepared, prepared_room, opening;
	int prepared_trigger, panel_trial;
	unsigned char offset_side, offset_ready;
	unsigned int aimed_stances;
	int local_trials, local_aim_valid, local_aim[3];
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

enum { GUIDEBOT_STOCK_DOOR_GRATES = 4 };

typedef struct guidebot_stock_door_probe {
	int source, grate_count, grate_index, sample, aim, depth;
	int work, shots, launch_room;
	short grates[GUIDEBOT_STOCK_DOOR_GRATES];
	int position[3], aim_position[3];
} guidebot_stock_door_probe;

typedef struct guidebot_goal_search {
	/* Optional live proof of an ordinary shot on the back of a locked door */
	const level_metadata_route_step *(*door_approach)(int wall, unsigned char *observed, int *missed, int *laser);
	int (*shutter)(int room, int door, int source, int unlock, unsigned char *observed, int position[3]);
	const level_metadata_route_step *(*unlock_door)(int back, int source, unsigned char *observed);
	int (*linked_shot)(int source, int *first, int rooms[2], int position[3], int aim[3], unsigned char *observed);
	int (*return_shot)(int contact, int source, int opening, int *room, int *laser, int *blocker, unsigned char *observed);
	int (*grille_shot)(int room, int side, int source, int opening, int position[3], int *laser, unsigned char *observed);
	int (*outside_shot)(int room, int side, int source, int position[3], int emitter, unsigned char *observed);
	int (*alcove_shot)(int room, int source, int door, int check, const int *entry, unsigned char *observed);
	/* Only one launch is ever published. A second linked door
	 * can depend on the same supply and launch room. */
	int (*guided_pair)(int first, int second);
	short guided_next, guided_next_gate;
	unsigned int guided_door_count;
	struct {
		short source, gate, phoenix_stock;
		int supply, stock_missile;
	} guided_doors[GUIDEBOT_GUIDED_DOORS];
	int (*stock_door_probe)(guidebot_stock_door_probe *probe, int source, int action,
	                        const int *distance, const int *first_action, unsigned char *observed);
	int (*stock_missile_supply)(int prior, level_metadata_route_step *step);
	guidebot_stock_door_probe stock_probe;
	int next_stock_gate, stock_door_supply;
	/* Zero means unavailable. One means equipped. Larger values identify
	 * a live authored source by object number plus two. */
	int (*phoenix_stock)(int prior, level_metadata_route_step *step);
	int (*phoenix_reverse_door)(int source, int room, level_metadata_route_step *step, unsigned char *observed);
	unsigned int phoenix_door_trials;
	int next_phoenix_gate, phoenix_door_priority;
	int next_guided_return_gate, allow_guided_return;

	const level_metadata_route_step *(*guided_approach)(int source, int gate, unsigned char *observed, int *room, int *supply);
	int guided_gate, guided_first, guided_supply, guided_source, guided_selected;
	const level_metadata_route_step *(*phoenix_approach)(int index, int source, int gate, unsigned char *observed, int *supply);
	int phoenix_index, phoenix_supply, phoenix_goal;
	int (*screened_pair)(int gate, int source, int *door, int *room, int position[3], int aim[3], unsigned char *observed, int *laser);
	int (*grille_flare)(int gate, int source, int *door, int *room, int position[3], int aim[3], unsigned char *observed, int *blocker);
	int (*switch_door)(int room, int source, const int *pose, unsigned char *observed);
	int (*recess_shot)(int wall, int cover, unsigned char *observed, int position[3], int aim[3]);
	unsigned int recess_trials;
	unsigned int door_trials;
	/* Zero when unused, -1 unavailable, positive for a specific laser level. */
	int door_laser;
	/* Borrowed for this request. Only current, verified positions may be used. */
	const level_metadata_state *prepared;
	int (*prepared_reachable)(const level_metadata_route_step *step, unsigned char *observed);
	/* Trial -1 checks a prepared aim. Trials 0..4 check the center
	 * and its offsets. Trials 5..6 compensate for the two gun ports. */
	int (*panel_hit)(int room, const int position[3], int source, int trial, int aim[3], unsigned char *observed);
	/* Try the four edge midpoints only after a prepared center miss. */
	int (*edge_hit)(int room, const int position[3], int source, int trial, int aim[3], unsigned char *observed);
	int (*after_open)(int room, const int position[3], int source, int wall, unsigned char *observed);
	guidebot_transit_cache *transits;
	int phase;
	int start;
	int keys;
	int target_special;
	int fallback_room;
	/* A reachable object need not make its room traversable. */
	int (*reach_hostage)(int from, int side, int object_num);
	int rescue_from, rescue_room, rescue_trials;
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
	int station_reactor, next_reactor_gate;
	const level_metadata_route_step *reactor_step;
	int (*reactor_hit)(const level_metadata_route_step *step, unsigned char *observed);
	int waiting_for_opening;
	/* Either face of a passage can own the only wall. */
	guidebot_deferred_door doors[2 * LEVEL_METADATA_MAX_WALLS];
	int door_count, next_door;
	guidebot_trigger_gate gates[2 * LEVEL_METADATA_MAX_WALLS];
	int gate_count, next_gate, face, opener;
	int opening_panel, master_cursor;
	/* One-based child trigger whose links the master opens. */
	unsigned short master_effect[LEVEL_METADATA_MAX_TRIGGERS];
	int contact_action[LEVEL_METADATA_MAX_WALLS];
	unsigned char observed_trigger[LEVEL_METADATA_MAX_TRIGGERS];
	unsigned char shot_checked[LEVEL_METADATA_MAX_WALLS];
	/* 0 untried, -1 exhausted, -2 missed door, positive room + 1, or -(contact + 3) */
	short remote_approach[LEVEL_METADATA_MAX_WALLS];
	guidebot_switch_search remote;
	unsigned short waiting[LEVEL_METADATA_MAX_SEGMENTS + LEVEL_METADATA_MAX_WALLS];
	unsigned short ready;
	int link_count;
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
/* Live station requests can use up to 1,536 additional cached room
 * edges in the first 250 us of the usual 512-item, 2 ms slice. */
int guidebot_find_live_station(const level_metadata_scan_view *view,
                               guidebot_goal_search *search, guidebot_requested_route *route,
                               guidebot_route_certifier_clock clock_us, void *clock_user);
/* The stable room table stores one-based loose object numbers. A direct
 * loose goal always wins. Callers may check live carriers in the direct
 * component before committing to a prerequisite for a loose goal. */
enum {
	GUIDEBOT_REACTOR_SUPPLY_LOOSE = 1,
	GUIDEBOT_REACTOR_SUPPLY_CARRIER = 2
};

typedef struct guidebot_object_index {
	const unsigned short *by_room;
	int carrier_count;
	int (*carrier_object)(void *user, int index);
	/* Keep the first facility without superseding a pickup or carrier */
	int (*fallback)(int room);
	int prefer_direct_carrier;
	/* Authored reactor links allowed after ordinary supply approaches. */
	int allow_supply_reactor;
	/* Previous loose pickup plus one, or zero for a fresh order. */
	int preferred;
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
int guidebot_goal_has_recess_closure(const guidebot_goal_search *search, int wall);

#ifdef __cplusplus
}
#endif
#endif
