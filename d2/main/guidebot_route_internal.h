#ifndef D2_GUIDEBOT_ROUTE_INTERNAL_H
#define D2_GUIDEBOT_ROUTE_INTERNAL_H

/* DXX_GUIDEBOT_LIVE_ESCORT enables the live routing loop on desktop and
 * headless replay/test targets without enabling Android UI dependencies */
enum escort_route_target_mode {
	ESCORT_ROUTE_TARGET_END_OF_LEVEL = 0,
	ESCORT_ROUTE_TARGET_UNEXPLORED = 1,
	ESCORT_ROUTE_TARGET_EXIT = 2
};

int escort_set_goal_object(void);
int escort_enhanced_goal_object(int key_flags);

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)

#include "level_metadata_scan.h"
#include "vecmat.h"

enum escort_route_guidance_mode {
	ESCORT_ROUTE_GUIDANCE_NONE = 0,
	ESCORT_ROUTE_GUIDANCE_REACH_OBJECTIVE = 1,
	ESCORT_ROUTE_GUIDANCE_REACH_HIDDEN_DOOR = 2,
	ESCORT_ROUTE_GUIDANCE_REACH_SWITCH_AREA = 3,
	ESCORT_ROUTE_GUIDANCE_NEAREST_PROGRESS_POINT = 4
};

#define ESCORT_ROUTE_OBJECTIVE_UNEXPLORED 1000
#define ESCORT_ROUTE_OBJECTIVE_HOSTAGE 1001
#define ESCORT_ROUTE_OBJECTIVE_ENERGY_CENTER 1002
#define ESCORT_ROUTE_OBJECTIVE_SHIELD        1003
#define ESCORT_ROUTE_OBJECTIVE_ENERGY_PICKUP 1004
#define ESCORT_ROUTE_OBJECTIVE_RESOURCE_CARRIER 1005
#define ESCORT_ROUTE_OBJECTIVE_REPAIR_CENTER    1006
#define ESCORT_ROUTE_OBJECTIVE_MARKER           1007
#define ESCORT_REPAIR_CENTER_REACHED (-5)
#define ESCORT_OBJECT_PENDING                (-3)

typedef struct escort_unexplored_route_target {
	int active;
	int component_size;
	int target_seg;
	int waypoint_seg;
	int direct_reachable;
} escort_unexplored_route_target;

typedef struct escort_route_goal {
	int active;
	int target_seg;
	int objective_kind;
	int activation_kind;
	int requires_guided_missile;
	int requires_vulcan;
	int requires_phoenix;
	int requires_smart_missile;
	int wait_for_phoenix_reflector;
	int switch_shot_unconfirmed;
	int beyond_remote_door;
	int switch_firing_position_available;
	int player_approach_available;
	int objective_seg;
	int objective_side;
	int objective_wall;
	int objective_trigger;
	int objective_object;
	int objective_key_index;
	int door_requires_shot;
	int guidance_mode;
	int guidance_seg;
	int frontier_player_openable_door;
	char label[LEVEL_METADATA_ROUTE_LABEL_LEN];
} escort_route_goal;

extern escort_route_goal Escort_route_goal;
extern escort_unexplored_route_target Escort_unexplored_route_target;
extern int Escort_route_target_mode;
extern int Escort_route_target_mode_restore_pending;
extern unsigned int Escort_route_ignored_nonowner_key_change_count;
extern unsigned int Escort_route_boss_move_invalidation_count;
extern unsigned int Escort_route_object_generation;
extern int Escort_route_avoid_from_seg;
extern int Escort_route_avoid_seg;
extern int Escort_route_avoid_from_seg2;
extern int Escort_route_avoid_seg2;
extern int Escort_route_avoid_trigger;
extern int Escort_route_avoid_wall;

int exists_in_mine(int start_seg, int objtype, int objid, int special);
void escort_route_init_level(void);
void escort_route_announce_exit_goal(void);
void escort_route_frame(object *objp, fix dist_to_player, int player_visibility);
int escort_route_path_recalc_begin(const char *reason);
void escort_route_reset_navigation(void);
void escort_create_path_to_goal(object *objp);
int escort_route_prepare_object(object *objp);
int escort_route_try_refill(void);
int escort_route_is_object_request(int goal);
int escort_route_is_marker_request(int goal);
/* A shaft crossing is usable only in the direction just checked.
 * Keep this evidence local to one breadth-first traversal. */
enum { GUIDEBOT_MAX_SHAFTS = 8 };
typedef struct guidebot_shaft_list {
	int count, attempts;
	short room[GUIDEBOT_MAX_SHAFTS];
	short exit[GUIDEBOT_MAX_SHAFTS];
} guidebot_shaft_list;
int guidebot_route_shaft_side(guidebot_shaft_list *passages, int room, int side);
int escort_route_direct_side_blocked(guidebot_shaft_list *passages, int room, int side);
void escort_decline_marker(void);
int escort_fixed_destination(void);
int escort_route_prepare_destination(void);
int escort_route_request_pending(void);
void escort_route_align_request_endpoint(object *objp, int allocated);
void escort_route_align_object_contact(object *objp, int index, int allocated);
unsigned int escort_route_energy_search_count(void);
void escort_route_invalidate_request(void);
int escort_route_follows_objective(const object *objp);
int escort_is_companion_object(int objnum);
void escort_unexplored_route_target_clear(escort_unexplored_route_target *target);
void escort_trace_path(const char *reason, object *objp, ai_local *ailp,
                       ai_static *aip, int goal_seg);
void escort_trace_navigation(object *objp, ai_local *ailp, ai_static *aip,
                             fix dist_to_player, int player_visibility);
void escort_update_navigation_liveness(object *objp, ai_local *ailp);
void escort_trace_navigation_reset(const char *reason, object *objp,
                                   ai_local *ailp, ai_static *aip);
void escort_route_set_target_mode(int target_mode);
void escort_route_note_replan(const char *reason);
void escort_route_record_event(unsigned int event_mask,
                               unsigned int *generation,
                               int matches_objective);
void escort_route_sync_target_mode(void);
void escort_route_release_object_path(void);
void escort_route_clear_goal(void);
void escort_route_restore_object_request(void);
const char *escort_route_goal_label(void);
int escort_valid_segment(int segnum);
int escort_route_key_flag(int key_index);
int escort_route_next_waypoint_pending(void);
int escort_route_next_goal(void);
int escort_route_select_next_goal(escort_route_goal *candidate,
                                  int *selected_index);
int escort_route_build_goal_for_step(const level_metadata_route_step *step,
                                     escort_route_goal *candidate);
int escort_route_adopt_exit_command(void);
int escort_route_publish_reachable_pickup(int goal_seg);
int escort_route_has_player_contact(void);
int escort_route_rejoining(void);
int escort_route_physical_target(object *objp, int goal_seg, int max_depth);
int escort_route_frontier_door(void);
int guidebot_route_adjust_waypoint(const object *objp, int segnum, vms_vector *point);
void guidebot_route_adjust_pickup(const object *objp, const object *target);
int guidebot_finish_station_path(const object *buddy, point_seg *path, int count);
int guidebot_route_legs_clear(const object *objp, point_seg *turn, int count);
int guidebot_route_waypoint_leg_clear(const object *objp, const vms_vector *from,
                                     int segnum, const vms_vector *to);
void escort_route_refresh_metadata(void);

#endif

#endif
