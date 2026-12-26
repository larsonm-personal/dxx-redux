#ifndef DXX_LEVEL_METADATA_SCAN_H
#define DXX_LEVEL_METADATA_SCAN_H

#include "guided_missile_route.h"
#include "../../../../../XL_compat/capacity.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Repeatable contact with several validated authored landing faces. */
#define LEVEL_METADATA_ROUTE_MULTIPLE_LANDINGS (-3)

#define LEVEL_METADATA_DOOR_APPROACH_ROOMS                  5
#define LEVEL_METADATA_MAX_SEGMENTS                         DXX_XL_MAX_SEGMENTS
#define LEVEL_METADATA_MAX_WALLS                            DXX_XL_MAX_WALLS
#define LEVEL_METADATA_MAX_TRIGGERS                         DXX_XL_MAX_TRIGGERS
#define LEVEL_METADATA_MAX_TRIGGER_ACTIONS                  16
#define LEVEL_METADATA_MAX_OBJECTS                          DXX_XL_MAX_OBJECTS
#define LEVEL_METADATA_MAX_SIDES                            6
#define LEVEL_METADATA_MAX_TARGETS                          512
#define LEVEL_METADATA_MAX_ROUTE_STEPS                      96
#define LEVEL_METADATA_MAX_SWITCH_GUIDANCE_CANDIDATES       16
#define LEVEL_METADATA_MAX_ROUTE_LINKS                      10
#define LEVEL_METADATA_ROUTE_LABEL_LEN                      64
#define LEVEL_METADATA_ROUTE_TRIGGER_TYPE_LEN               96
#define LEVEL_METADATA_KEY_MASK_BLUE                        (1 << 0)
#define LEVEL_METADATA_KEY_MASK_RED                         (1 << 1)
#define LEVEL_METADATA_KEY_MASK_GOLD                        (1 << 2)
#define LEVEL_METADATA_DEFAULT_ENERGY_CENTER_GROUP_DISTANCE (40 * 65536)
#define LEVEL_METADATA_FIX_SCALE                            65536.0
#define LEVEL_METADATA_SHIP_SPEED_UNITS_PER_SECOND          50.0

enum level_metadata_route_status {
	LEVEL_METADATA_ROUTE_OK = 0,
	LEVEL_METADATA_ROUTE_PARTIAL = 1,
	LEVEL_METADATA_ROUTE_FAILED = 2
};

enum level_metadata_objective_mode {
	LEVEL_METADATA_OBJECTIVES_OFF = 0,
	LEVEL_METADATA_OBJECTIVES_ALL = 1,
	LEVEL_METADATA_OBJECTIVES_REMAINING = 2,
	LEVEL_METADATA_OBJECTIVES_NEXT = 3,
	LEVEL_METADATA_OBJECTIVES_MODE_COUNT = 4
};

/*
 * Baseline for normalized volume. This must be generated from Descent 1 level 1
 * with level_metadata_scan.c's segment-volume algorithm. It is intentionally
 * centralized so later tuning changes have one fixture-backed value to update.
 */
#define LEVEL_METADATA_D1_LEVEL1_VOLUME_BASELINE 4572902.81488615

enum level_metadata_route_step_kind {
	LEVEL_METADATA_ROUTE_START = 0,
	LEVEL_METADATA_ROUTE_KEY = 1,
	LEVEL_METADATA_ROUTE_TRIGGER = 2,
	LEVEL_METADATA_ROUTE_REACTOR = 3,
	LEVEL_METADATA_ROUTE_BOSS = 4,
	LEVEL_METADATA_ROUTE_EXIT = 5,
	LEVEL_METADATA_ROUTE_HIDDEN_DOOR = 6,
	LEVEL_METADATA_ROUTE_UNEXPLORED = 8,
	LEVEL_METADATA_ROUTE_BLASTABLE_WALL = 9,
	LEVEL_METADATA_ROUTE_POWERUP = 10
};

enum level_metadata_route_activation_kind {
	LEVEL_METADATA_ROUTE_ACTIVATION_NONE = 0,
	LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY = 1,
	LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH = 2,
	LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER = 3,
	LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER = 4,
	LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR = 5,
	LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR = 6,
	LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS = 7,
	LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT = 8,
	LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL = 9,
	LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER = 10,
	LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER = 11,
	LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT = 12,
	LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_OBJECT_REMOVAL = 13,
	LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP = 14,
	LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT = 15,
	LEVEL_METADATA_ROUTE_ACTIVATION_RESCUE_GATE_HOSTAGE = 16,
	LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING = 17,
	LEVEL_METADATA_ROUTE_ACTIVATION_CHECK_ROBOT_FIRING_LANE = 18,
	LEVEL_METADATA_ROUTE_ACTIVATION_FIRE_REACTOR_MISSILE = 19,
	LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_POWERUP_CARRIER = 20
};

enum level_metadata_switch_shot_quality {
	LEVEL_METADATA_SWITCH_SHOT_NONE = 0,
	LEVEL_METADATA_SWITCH_SHOT_CONFIRMED = 1,
	LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP = 2,
	LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE = 3
};

enum level_metadata_conditional_shot_flag {
	LEVEL_METADATA_CONDITIONAL_SHOT_COUNTDOWN = 1,
	LEVEL_METADATA_CONDITIONAL_SHOT_LINKED_DOOR = 2
};

#define LEVEL_METADATA_SHOT_COSINE_ONE 65536

enum level_metadata_route_recovery_kind {
	LEVEL_METADATA_ROUTE_RECOVERY_NONE = 0,
	LEVEL_METADATA_ROUTE_RECOVERY_SWITCH_SURFACE = 1,
	LEVEL_METADATA_ROUTE_RECOVERY_ACCESS = 2
};

enum level_metadata_route_edge_cost {
	LEVEL_METADATA_ROUTE_EDGE_BLOCKED = -1,
	LEVEL_METADATA_ROUTE_EDGE_PASSABLE = 0,
	LEVEL_METADATA_ROUTE_EDGE_PROGRESS = 1
};

typedef void (*level_metadata_progress_callback)(
    void *user, const char *stage, int completed, int total);
typedef int (*level_metadata_cancel_callback)(void *user);

#ifdef _MSC_VER
/* Engine headers can leave MSVC packing at 1 byte; this is a shared ABI. */
#pragma pack(push, 8)
#endif

typedef struct level_metadata_landing_departure {
	int landing, contact_side, trigger, peer, exit_side, outside;
} level_metadata_landing_departure;

typedef struct level_metadata_route_step {
	int kind;
	int seg;
	int side;
	int wall_num;
	int trigger_num;
	int trigger_type;
	int key_index;
	/* Live object identity for a key carrier, reactor, or selected boss */
	int key_carrier_objnum;
	int can_be_bypassed;
	int activation_kind;
	int requires_guided_missile;
	int requires_vulcan;
	int requires_phoenix;
	int wait_for_phoenix_reflector;
	int guided_missile_point_count;
	/* level_metadata_route_recovery_kind; recovery never completes its parent */
	int is_switch_restorer;
	int restored_wall_num;
	int switch_shot_quality;
	int switch_shot_incidence_cosine;
	int switch_guidance_candidate_count;
	int switch_guidance_candidate_seg[LEVEL_METADATA_MAX_SWITCH_GUIDANCE_CANDIDATES];
	int switch_guidance_candidate_pos[LEVEL_METADATA_MAX_SWITCH_GUIDANCE_CANDIDATES][3];
	int switch_guidance_candidate_quality[LEVEL_METADATA_MAX_SWITCH_GUIDANCE_CANDIDATES];
	int switch_guidance_candidate_incidence[LEVEL_METADATA_MAX_SWITCH_GUIDANCE_CANDIDATES];
	int path_segment_count;
	int path_terminal_segment;
	int activation_pos_valid;
	int activation_pos[3];
	int aim_pos_valid;
	int aim_pos[3];
	int label_pos_valid;
	int label_pos[3];
	double distance_from_previous;
	char label[LEVEL_METADATA_ROUTE_LABEL_LEN];
	char trigger_type_name[LEVEL_METADATA_ROUTE_TRIGGER_TYPE_LEN];
	int opened_link_count;
	int opened_link_seg[LEVEL_METADATA_MAX_ROUTE_LINKS];
	int opened_link_side[LEVEL_METADATA_MAX_ROUTE_LINKS];
	int opened_link_wall[LEVEL_METADATA_MAX_ROUTE_LINKS];
} level_metadata_route_step;

typedef struct level_metadata_reactor_pack {
	int slot, rounds, capacity, blast_radius;
	const char *name;
} level_metadata_reactor_pack;

typedef struct level_metadata_reactor_shot {
	int damage, core_shields;
	int stance[3], aim[3];
} level_metadata_reactor_shot;

/* Directional movement permissions are separate from actorless visibility.
 * BLOCKED applies even on a wall-free portal. CLOSED and KEYED override
 * stale door flags while a wall stays closed. Only KEYED can be crossed
 * with the matching key in the planner's current inventory. */
enum level_metadata_entry_rule {
	LEVEL_METADATA_ENTRY_NORMAL,
	LEVEL_METADATA_ENTRY_BLOCKED,
	LEVEL_METADATA_ENTRY_CLOSED,
	LEVEL_METADATA_ENTRY_KEYED
};

typedef struct level_metadata_scan_view {
	int num_segments;
	int num_walls;
	int num_triggers;
	int start_segment;
	int initial_key_mask;
	int initial_control_center_destroyed;
	int navigator_radius;
	int normal_player_speed;
	int control_center_countdown_seconds;
	int (*reactor_pack)(void *user, int object, level_metadata_reactor_pack *pack);
	int (*reactor_shot)(void *user, int owner, int room, int slot, level_metadata_reactor_shot *shot);
	int defer_guidebot_accessibility;
	int segment_special_fuelcen;
	int segment_special_robotmaker;
	int segment_special_control_center;
	int energy_center_group_distance;
	int wall_type_blastable;
	int wall_type_door;
	int wall_type_illusion;
	int wall_type_open;
	int wall_type_closed;
	int wall_type_overlay;
	int wall_flag_door_locked;
	int wall_flag_door_auto;
	int wall_flag_door_opened;
	int wall_flag_buddy_proof;
	int wall_clip_hidden;
	int wall_key_none;
	int wall_key_blue;
	int wall_key_red;
	int wall_key_gold;
	int obj_type_robot;
	int obj_type_powerup;
	int obj_type_control_center;
	int obj_flag_should_be_dead;
	int powerup_key_blue;
	int powerup_key_red;
	int powerup_key_gold;
	int trigger_type_open_door;
	int trigger_type_matcen;
	int trigger_type_close_door;
	int trigger_type_toggle_door;
	int trigger_type_exit;
	int trigger_type_secret_exit;
	int trigger_type_illusion_off;
	int trigger_type_illusion_on;
	int trigger_type_unlock_door;
	int trigger_type_lock_door;
	int trigger_type_open_wall;
	int trigger_type_close_wall;
	int trigger_type_illusory_wall;
	int trigger_flag_one_shot;
	int trigger_flag_disabled;
	/* Explicitly re-enabled one-shots may fire again despite past activation. */
	int one_shot_uses_disabled_flag;
	int trigger_flag_alternate;
	void *user;
	int (*segment_child)(void *user, int seg, int side);
	int (*segment_is_explored)(void *user, int seg);
	int (*reverse_side)(void *user, int seg, int child);
	int (*side_is_flyable)(void *user, int seg, int side);
	int (*side_clearance_radius)(void *user, int seg, int side);
	/* Whole-portal navigation constraint, distinct from an estimated bad center */
	int (*side_is_narrow_portal)(void *user, int seg, int side);
	/* Full-ship start and end poses for a crossing through an authored trigger face. */
	int passage_radius;
	int (*passage_crossing)(int seg, int side, int radius, const int origin[3], const int destination[3], int departure[3], int landing[3], int pickup_contact);
	int (*trigger_contact_poses)(void *user, int seg, int side, int start[3], int finish[3]);
	unsigned int (*segment_transit_mask)(void *user, int seg, int entry_side);
	int (*side_is_hard_blocked)(void *user, int seg, int side);
	int (*side_entry_rule)(void *user, int seg, int side);
	/* Strategic access can differ from the actor following the physical path */
	int (*player_side_entry_rule)(void *user, int seg, int side);
	int (*side_is_control_center_link)(void *user, int seg, int side);
	int (*wall_num)(void *user, int seg, int side);
	int (*wall_segment)(void *user, int wall_num);
	int (*wall_side)(void *user, int wall_num);
	int (*wall_type)(void *user, int wall_num);
	int (*wall_is_restoring)(void *user, int wall_num);
	int (*wall_flags)(void *user, int wall_num);
	int (*wall_is_opening)(void *user, int wall_num);
	int (*wall_can_be_damaged)(void *user, int wall_num);
	int (*wall_keys)(void *user, int wall_num);
	int (*wall_clip_flags)(void *user, int wall_num);
	int (*wall_trigger)(void *user, int wall_num);
	int (*segment_special)(void *user, int seg);
	int (*segment_center)(void *user, int seg, int xyz[3]);
	int (*side_center)(void *user, int seg, int side, int xyz[3]);
	int (*segment_vertex)(void *user, int seg, int index, int xyz[3]);
	int (*start_position)(void *user, int xyz[3]);
	int (*object_count)(void *user);
	int (*object_segment)(void *user, int objnum);
	int (*object_type)(void *user, int objnum);
	int (*object_id)(void *user, int objnum);
	int (*object_flags)(void *user, int objnum);
	int (*object_contains_type)(void *user, int objnum);
	int (*object_contains_id)(void *user, int objnum);
	int (*object_contains_count)(void *user, int objnum);
	int (*object_position)(void *user, int objnum, int xyz[3]);
	/* Positive for a pickup pose, zero for a miss, negative if the sweep was interrupted. */
	int (*loose_key_contact)(void *user, int object, int approach_room, int xyz[3]);
	/* Negative means the classic single-objective rules apply. */
	int (*visit_level_objectives)(void *user, void (*visit)(void *, int), void *context);
	void (*visit_object_removal_openings)(void *user, void (*visit)(void *, int owner, int wall, int action), void *context);
	/* All remaining robots required for this gate, zero if unproven,
	 * or -1 for an already queued opening. Never cross a pending wall. */
	int (*robot_unlock_owners)(void *user, int wall, int *owners, int capacity);
	int (*robot_removal_countdown_seconds)(void *user, int owner);
	void (*visit_counted_gate_openings)(void *user, void (*visit)(void *, int master, int opening, int timed_master, const int *owners, int count), void *context);
	int (*object_is_boss)(void *user, int objnum);
	int (*object_is_companion)(void *user, int objnum);
	int (*object_is_fleeing)(void *user, int objnum);
	int (*side_has_exit_trigger)(void *user, int seg, int side);
	int (*triggered_side_opener_count)(void *user, int seg, int side);
	int (*triggered_side_opener_wall_num)(void *user, int seg, int side, int index);
	/* One unfiltered source per call, including disabled and alternating
	 * triggers. Start with cursor zero. A negative result ends the list. */
	int (*next_linked_trigger_wall)(void *user, int seg, int side, int *cursor);
	int (*trigger_type)(void *user, int trigger_num);
	int (*contact_transport_destination)(void *user, int wall);
	/* Live crossing to a fixed landing. -1 for ordinary passage, other negative for an uncertain landing. */
	int (*live_contact_destination)(void *user, int wall, unsigned char *observed_trigger);
	/* Active master with one immediate teleport and one spawn-point action. */
	int (*transport_has_arrived)(const struct level_metadata_scan_view *, int segment, int side, int trigger);
	int (*door_station_mode)(void *user, int root);
	int (*recurring_firing_windows)(void *user, int root, int *milliseconds, int count);
	int (*chamber_departure)(void *user, int landing, int contact_side, int exit_side);
	int (*recurring_door_shot)(void *user, int from, int doorway, int target, const int target_pos[3], int milliseconds);
	int (*robot_placements)(void *user, int owner, int *segments, int capacity);
	int (*contact_master_transport_trigger)(void *user, int wall, int *opening, int *disabled, unsigned char *avoid, int count);
	int (*master_opening_child)(void *user, int trigger_num);
	int (*transport_opening_child)(void *user, int trigger_num);
	/* Bounded immediate opening for a live request watching all contributing triggers. */
	int (*live_master_opening_child)(void *user, int trigger_num, unsigned char *observed_trigger);
	int (*timed_contact_opening_child)(void *user, int trigger_num, int *pending);
	/* Optional ordered action list; single-action views use trigger_type */
	int (*trigger_action_types)(void *user, int trigger_num, int types[LEVEL_METADATA_MAX_TRIGGER_ACTIONS]);
	int (*trigger_flags)(void *user, int trigger_num);
	int (*trigger_was_activated)(void *user, int trigger_num);
	int (*trigger_is_pending)(void *user, int trigger_num);
	int (*trigger_link_count)(void *user, int trigger_num);
	int (*trigger_link_segment)(void *user, int trigger_num, int link_index);
	int (*trigger_link_side)(void *user, int trigger_num, int link_index);
	int (*reactor_shot_in_room)(void *user, int room, int reactor, int stance[3], int aim[3]);
	int (*reflected_reactor_firing_position)(void *user, int segment, int reactor, int position[3]);
	int (*target_visible_from_segment)(void *user, int seg, const int from_pos[3], int target_seg, const int target_pos[3]);
	int (*target_visible_with_open_wall)(void *user, int seg, const int from_pos[3], int target_seg, const int target_pos[3], int wall_num);
	int (*target_visible_with_open_walls)(void *user, int seg, const int from_pos[3], int target_seg, const int target_pos[3], const int *walls, int wall_count);
	int (*wall_shootable_from_position)(void *user, int seg, const int from_pos[3], int wall_num);
	/* Optional physical ship and shot check for a firing pose offered in the live mine */
	int (*wall_shootable_from_live_pose)(void *user, int seg, const int from_pos[3], int wall_num);
	int (*opaque_switch_aim)(void *user, int seg, const int from_pos[3], int wall_num, int aperture, int aim_pos[3]);
	int (*adjust_panel_aim)(void *user, int room, const int position[3], int wall_num, int aim[3]);
	/* Live hull and exact center hit. Mark intervening walls for event-driven invalidation. */
	int (*live_switch_center_hit)(void *user, int seg, const int from_pos[3], int wall_num, unsigned char *observed_wall);
	/* Project only a crossing that restores the currently absent switch face. */
	int (*restored_switch_hit)(void *user, int seg, const int from_pos[3], int wall_num, unsigned char *observed_wall);
	/* Full-size crossing from the adjacent room into a narrow switch approach. */
	int (*live_switch_entry_pose)(void *user, int seg, int side, int position[3], unsigned char *observed_wall);
	/* Last rooms of a reachable approach and one already opened trigger door. */
	int (*paired_door_aim)(void *user, int room, const int faces[4], int target, int position[3]);
	int (*doorway_aim)(void *user, const int *path, int count, int opened, int grate, int door, int position[3], int aim[3]);
	int (*slot_door_aim)(void *user, int room, const int position[3], int door, int aim[3]);
	int (*recessed_door_aim)(void *user, int room, int side, int grate, int door, int position[3], int aim[3]);
	int (*door_shot_aim_from_position)(void *user, int seg, const int from_pos[3], int wall_num, int aim_pos[3]);
	int (*guided_route)(void *user, int wall, const int *segments, int count, guided_missile_route *result);
	int (*guided_route_after_door)(void *user, int wall, const int *segments, int count, guided_missile_route *result, int *door, int aim[3]);
	int (*guided_route_after_open_wall)(void *user, int wall, const int *segments, int count,
	                                    int opening, guided_missile_route *result);
	int (*guided_route_nearby_interior)(void *user, int wall, const int *segments, int count, guided_missile_route *result);
	int guided_rounds;
	int phoenix_powerup_id;
	int energy_powerup_id;
	int phoenix_needs_energy;
	int phoenix_equipped;
	int boss_replaces_reactor;
	int (*phoenix_door_aim)(void *user, int wall, int room, int from[3], int aim[3]);
	int (*phoenix_door_guidance)(void *user, int wall, int room, int from[3], int aim[3]);
	int vulcan_ammo;
	int (*vulcan_pickup_ammo)(void *user, int object_num);
	int (*blastable_vulcan_ammo)(void *user, int wall_num);
	int (*blastable_vulcan_aim)(void *user, int seg, const int from_pos[3], int wall_num, int aim_pos[3]);
	int (*wall_potentially_shootable_from_position)(void *user, int seg, const int from_pos[3], int wall_num);
	int (*wall_shootable_without_transparency_from_position)(void *user, int seg, const int from_pos[3], int wall_num);
	int (*wall_conditionally_shootable_from_position)(void *user, int seg, const int from_pos[3], int wall_num, int flags);
	/* Enter or leave a separate bounded native collision pass for route recovery */
	int (*route_recovery_collision_budget)(void *user, int begin);
	int (*wall_first_shot_blocker_from_position)(void *user, int seg, const int from_pos[3], int wall_num);
	int (*wall_shot_incidence_cosine)(void *user, const int from_pos[3], int wall_num);
	int (*wall_is_shootable_trigger)(void *user, int wall_num);
	void *progress_user;
	level_metadata_progress_callback progress;
	void *cancel_user;
	level_metadata_cancel_callback cancelled;
} level_metadata_scan_view;

int level_metadata_trigger_has_action(const level_metadata_scan_view *view, int trigger_num, int type);
/* Last linked navigation effect; terminal exits have no intermediate effect */
int level_metadata_trigger_effect_type(const level_metadata_scan_view *view, int trigger_num);

typedef struct level_metadata_unexplored_route {
	int component_size;
	int target_seg;
	int waypoint_seg;
	int direct_reachable;
} level_metadata_unexplored_route;

typedef struct level_metadata_visibility_cache_summary {
	unsigned long long world_hash;
	unsigned long long hits;
	unsigned long long misses;
	int entries;
	int capacity;
	int resets;
	int bypasses;
	unsigned long long allocated_bytes;
	unsigned long long peak_allocated_bytes;
} level_metadata_visibility_cache_summary;

/* Keep one complete short launch path. A zero step means no prepared path. */
enum { LEVEL_METADATA_LAUNCH_POINTS = 4 };
typedef struct level_metadata_launch {
	int step;
	guided_missile_route_point points[LEVEL_METADATA_LAUNCH_POINTS];
} level_metadata_launch;

typedef struct level_metadata_state {
	int energy_center_segment_count;
	int energy_center_raw_count;
	int energy_center_count;
	int energy_center_group_distance;
	/* Euclidean distance, floored and saturated at INT_MAX */
	int energy_center_nearest_raw_distance;
	int matcen_segment_count;
	int matcen_raw_count;
	int matcen_count;
	double mine_volume;
	double mine_volume_normalized;
	double travel_distance;
	int travel_time_seconds;
	int guidebot_count;
	int guidebot_placed;
	int guidebot_accessible;
	char guidebot_placement_note[128];
	char guidebot_note[128];
	int route_status;
	char route_problem[128];
	char route_note[128];
	int route_required_key_mask;
	int route_completing_key_mask_set;
	int unnecessary_key_mask;
	int route_step_count;
	level_metadata_route_step route_steps[LEVEL_METADATA_MAX_ROUTE_STEPS];
	level_metadata_launch launch;
	/* Share alternate departures across the route. Most steps have none. */
	int landing_departure_count;
	int landing_departure_step[LEVEL_METADATA_MAX_ROUTE_STEPS];
	level_metadata_landing_departure landing_departures[LEVEL_METADATA_MAX_ROUTE_STEPS];
} level_metadata_state;

#ifdef _MSC_VER
#pragma pack(pop)
#endif

void level_metadata_state_clear(level_metadata_state *state);
int level_metadata_scan_level_summary(const level_metadata_scan_view *view, level_metadata_state *state);
int level_metadata_scan_level(const level_metadata_scan_view *view, level_metadata_state *state);
void level_metadata_set_progress_callback(
    level_metadata_progress_callback callback, void *user);
void level_metadata_set_cancel_callback(
    level_metadata_cancel_callback callback, void *user);
const char *level_metadata_route_status_name(int status);
const char *level_metadata_route_step_kind_name(int kind);
const char *level_metadata_route_activation_kind_name(int kind);
const char *level_metadata_switch_shot_quality_name(int quality);
int level_metadata_counted_gate_step_pending(
    const level_metadata_scan_view *view, const level_metadata_route_step *step);
int level_metadata_route_step_required_by_world_state(
    const level_metadata_scan_view *view,
    const level_metadata_route_step *step);

#ifdef __cplusplus
}
#endif

#endif
