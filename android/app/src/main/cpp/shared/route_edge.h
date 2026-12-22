#ifndef DXX_ROUTE_EDGE_H
#define DXX_ROUTE_EDGE_H

#include "route_snapshot.h"

namespace dxx_route
{

enum class route_edge_blocker {
	none,
	invalid_topology,
	exit,
	hidden_door,
	hard_blocked,
	locked_door,
	remote_door,
	missing_key,
	trigger,
	closed_wall
};

enum class route_required_action {
	none,
	open_hidden_door,
	activate_trigger,
	acquire_key,
	destroy_blastable_wall,
	wait_for_player
};

struct route_edge_decision {
	int progress_cost = LEVEL_METADATA_ROUTE_EDGE_BLOCKED;
	route_edge_blocker blocker = route_edge_blocker::invalid_topology;
	route_required_action action = route_required_action::none;
	int wall = -1;
	int trigger = -1;
	route_key_requirement key = route_key_requirement::none;
};

struct route_progress_state {
	int current_segment = -1;
	route_position current_position;
	int key_mask = 0;
	int key_in_progress = 0;
	int avoided_key_mask = 0;
	bool control_center_destroyed = false;
	bool wall_state_authoritative = false;
	bool remote_door_shots = false;
	bool guided_back_doors = false;
	std::vector<unsigned char> fired_triggers;
	std::vector<unsigned char> consumed_one_shot_triggers;
	std::vector<unsigned char> trigger_in_progress;
	std::vector<unsigned char> avoided_triggers;
	std::vector<unsigned char> avoided_remote_walls;
	std::vector<route_wall_kind> wall_kinds;
	std::vector<unsigned char> wall_locked;
	std::vector<unsigned char> cleared_wall_keys;
	std::vector<unsigned char> wall_opened;
	std::vector<unsigned char> opened_hidden_walls;
	std::vector<unsigned char> destroyed_blastable_walls;
};

bool route_trigger_opens_path(const route_topology_trigger &trigger);
bool route_trigger_changes_navigation(const route_topology_trigger &trigger);
route_wall_kind route_progress_wall_kind(
    const route_snapshot &snapshot,
    const route_progress_state &progress,
    int wall);
route_key_requirement route_progress_wall_key(const route_snapshot &snapshot, const route_progress_state &progress, int wall);

bool route_progress_wall_locked(
    const route_snapshot &snapshot,
    const route_progress_state &progress,
    int wall);
bool route_progress_wall_opened(
    const route_snapshot &snapshot,
    const route_progress_state &progress,
    int wall);

route_edge_decision evaluate_route_edge(
    const route_snapshot &snapshot,
    const route_query &query,
    int segment,
    int side);

route_edge_decision evaluate_route_edge(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    int segment,
    int side);

route_edge_decision evaluate_route_edge(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    route_key_requirement forbidden_missing_key,
    int segment,
    int side);

} // namespace dxx_route

#endif
