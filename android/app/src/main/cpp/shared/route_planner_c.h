#ifndef DXX_ROUTE_PLANNER_C_H
#define DXX_ROUTE_PLANNER_C_H

#include "level_metadata_scan.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef _MSC_VER
#pragma pack(push, 8)
#endif

enum route_planner_endpoint_kind {
	ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL = 0,
	ROUTE_PLANNER_ENDPOINT_UNEXPLORED = 1,
	ROUTE_PLANNER_ENDPOINT_SEGMENT = 2
};

typedef struct route_planner_plan_summary {
	int endpoint_kind;
	int route_step_count;
	int first_pending_step;
	int first_pending_path_segment_count;
	int first_pending_path_terminal_segment;
	int partial_frontier_segment;
} route_planner_plan_summary;

#ifdef _MSC_VER
#pragma pack(pop)
#endif

int route_planner_plan_view(
    const level_metadata_scan_view *view,
    int endpoint_kind,
    int target_segment,
    level_metadata_state *state,
    level_metadata_unexplored_route *unexplored,
    route_planner_plan_summary *summary,
    char *problem,
    int problem_capacity);

double route_planner_missile_return_distance(const level_metadata_scan_view *view, int pickup, int firing_room);

int route_planner_reactor_supply_access(const level_metadata_scan_view *view, double *physical,
                                       double *manual_doors, int capacity, int door_to_room);

int route_planner_countdown_exit(const level_metadata_scan_view *view, level_metadata_route_step *step);

int route_planner_phoenix_exit_continuation(const level_metadata_scan_view *view, level_metadata_route_step *step);
int route_planner_phoenix_key_continuation(const level_metadata_scan_view *view, level_metadata_route_step *step);

int route_planner_paid_reactor_continuation(const level_metadata_scan_view *view, level_metadata_route_step *step, int exit_segment, int exit_side);

int route_planner_segment_physically_reachable_view(
    const level_metadata_scan_view *view, int target_segment);

int route_planner_segment_reachable_view(
    const level_metadata_scan_view *view,
    int target_segment);

#ifdef __cplusplus
}
#endif

#endif
