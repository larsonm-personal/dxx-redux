#ifndef DXX_XL_ROUTE_TRANSPORT_H
#define DXX_XL_ROUTE_TRANSPORT_H

struct level_metadata_scan_view;
struct level_metadata_route_step;
struct level_metadata_state;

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
int xl_route_reachable_objective(const dxx_route::route_snapshot &snapshot, const dxx_route::route_search_result &search);
xl_route_transport_frontier xl_route_find_transport(
    const dxx_route::route_snapshot &snapshot,
    const dxx_route::route_query &query,
    const dxx_route::route_search_result &search, int exit_segment, int countdown_segment);
std::optional<xl_route_gate> xl_route_find_pending_access(
    const dxx_route::route_snapshot &snapshot, const dxx_route::route_query &query,
    const dxx_route::route_search_result &search, int exit_segment);

extern "C" {
#endif
int xl_route_trigger_pending(int index);
int xl_route_speed_release_pair(int room, int side, int child, int back);
int xl_route_speed_boost_pair(int first, int next);
int xl_route_spawn_contact(int wall);
int xl_route_master_opening_child(int root);
int xl_route_live_master_opening_child(void *user, int root, unsigned char *observed_trigger);
int xl_route_transport_opening_child(int root);
int xl_route_timed_contact_opening_child(int root, int *pending);
int xl_route_contact_transport_destination(int wall);
int xl_route_door_station_mode(int root);
int xl_route_temporary_wall_opening(int root, int *opening, int *duration);
int xl_route_recurring_firing_windows(int root, int *milliseconds, int count);
int xl_route_robot_placements(int owner, int *segments, int capacity);
int xl_route_scan_contact_destination(int wall);
int xl_route_live_contact_destination(int wall, unsigned char *observed_trigger);
int xl_route_contact_master_transport_trigger(int wall, int *opening, int *disabled, unsigned char *avoid, int count);
int xl_route_continuation_available(void);
void xl_route_remember_timed_transport(const struct level_metadata_state *plan);
int xl_route_has_timed_transport(void);
const struct level_metadata_state *xl_route_timed_transport_after_key(const struct level_metadata_state *saved,
                                                                      const struct level_metadata_scan_view *view,
                                                                      int hidden, int wall);
int xl_route_transport_has_arrived(const struct level_metadata_scan_view *view, int segment, int side, int trigger);
int xl_route_current_sector_objective(const struct level_metadata_scan_view *view, struct level_metadata_route_step *step);
int xl_route_open_passage_exit(const struct level_metadata_scan_view *view, struct level_metadata_route_step *step);
void xl_route_prepare_transport_approach(const struct level_metadata_scan_view *view, int destination);
int xl_route_player_operated_trigger(int index, int require_shot);
int xl_route_next_transport_waypoint(int room);
int xl_route_continuation_step_current(const struct level_metadata_scan_view *view,
                                       int failed_start, int counted_prefix_finished,
                                       struct level_metadata_route_step *step);
#ifdef __cplusplus
}
#endif

#endif
