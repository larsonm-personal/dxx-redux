#ifndef DXX_XL_ROUTE_TRANSPORT_H
#define DXX_XL_ROUTE_TRANSPORT_H

struct level_metadata_scan_view;
struct level_metadata_route_step;

#ifdef __cplusplus
#include <optional>
#include "route_planner.h"
#include "route_wall_action.h"

struct xl_route_transport_source {
	int segment = -1;
	int side = -1;
	xl_route_wall_action action;
	bool toward_countdown = false;
	int approach_side = -1;
};

struct xl_route_transport_frontier {
	xl_route_transport_source transport;
	std::vector<int> approaches;
	std::vector<int> approaches_needing_progress;
	bool landing_reachable = false;
};

dxx_route::route_search_result xl_route_search_authored_gates(
    const dxx_route::route_snapshot &snapshot,
    const dxx_route::route_query &query, bool assume_reactor_destroyed = false);
int xl_route_countdown_target(const dxx_route::route_snapshot &snapshot);
xl_route_transport_frontier xl_route_find_transport(
    const dxx_route::route_snapshot &snapshot,
    const dxx_route::route_query &query,
    const dxx_route::route_search_result &search, int exit_segment, int countdown_segment);
std::optional<xl_route_gate> xl_route_find_pending_access(
    const dxx_route::route_snapshot &snapshot, const dxx_route::route_query &query,
    const dxx_route::route_search_result &search, int exit_segment);

extern "C" {
#endif
int xl_route_master_opening_child(int root);
int xl_route_timed_contact_opening_child(int root, int *pending);
int xl_route_contact_transport_destination(int wall);
int xl_route_continuation_available(void);
int xl_route_continuation_step_current(const struct level_metadata_scan_view *view,
                                       int failed_start, int counted_prefix_finished,
                                       struct level_metadata_route_step *step);
#ifdef __cplusplus
}
#endif

#endif
