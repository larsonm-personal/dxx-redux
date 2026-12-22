#ifndef DXX_ROUTE_PLANNER_H
#define DXX_ROUTE_PLANNER_H

#include "route_edge.h"

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace dxx_route
{

struct route_search_node {
	bool reachable = false;
	double distance = 0.0;
	int progress_weight = 0;
	int parent_segment = -1;
	int parent_side = -1;
	route_edge_decision incoming_edge;
};

struct route_search_result {
	int start_segment = -1;
	std::vector<route_search_node> nodes;
	std::vector<route_search_node> state_nodes;
	std::vector<int> best_state_by_segment;
	std::vector<int> visit_order;
	std::string problem;
};

struct route_planner_work_summary {
	std::size_t search_calls = 0;
	std::size_t visited_segments = 0;
	std::size_t considered_edges = 0;
	std::size_t evaluated_edges = 0;
};

void reset_route_planner_work_summary();
route_planner_work_summary get_route_planner_work_summary();
void set_route_planner_work_tracking(bool enabled);

struct route_search_options {
	bool optimistic = false;
	bool prioritize_progress = true;
	route_key_requirement forbidden_missing_key =
	    route_key_requirement::none;
};

struct route_path_result {
	bool reached = false;
	double distance = 0.0;
	int progress_weight = 0;
	std::vector<int> segments;
	std::vector<int> sides;
	int terminal_segment = -1;
	route_position terminal_position;
	bool has_obstruction = false;
	bool waits_for_player = false;
	int first_obstruction_segment = -1;
	int first_obstruction_side = -1;
	route_edge_decision first_obstruction;
};

enum class route_target_kind {
	key,
	reactor,
	boss,
	exit
};

struct route_target {
	route_target_kind kind = route_target_kind::key;
	route_key_requirement key = route_key_requirement::none;
	int segment = -1;
	int side = -1;
	int object = -1;
	bool contained = false;
	route_position position;
};

struct route_target_inventory {
	std::array<std::vector<route_target>, 3> keys;
	int required_key_mask = 0;
	bool reactor_found = false;
	route_target reactor;
	std::vector<route_target> bosses;
	std::vector<route_target> exits;
};

struct route_target_selection {
	bool found = false;
	int selected_index = -1;
	double distance = 0.0;
	int progress_weight = 0;
	route_path_result path;
};

struct route_trigger_source {
	int target_segment = -1;
	int target_side = -1;
	int target_wall = -1;
	int source_wall = -1;
	int source_segment = -1;
	int source_side = -1;
	int trigger = -1;
	std::vector<route_trigger_kind> trigger_actions;
	route_position source_position;
};

struct route_visibility_query {
	void *user = nullptr;
	bool (*target_visible)(
	    void *user,
	    int segment,
	    const route_position &from,
	    int target_segment,
	    const route_position &target) = nullptr;
	int (*wall_shootable)(
	    void *user,
	    int segment,
	    const route_position &from,
	    int wall) = nullptr;
	int (*wall_potentially_shootable)(
	    void *user,
	    int segment,
	    const route_position &from,
	    int wall) = nullptr;
	int (*wall_shootable_without_transparency)(
	    void *user,
	    int segment,
	    const route_position &from,
	    int wall) = nullptr;
	int (*wall_conditionally_shootable)(
	    void *user,
	    int segment,
	    const route_position &from,
	    int wall, int flags) = nullptr;
	int (*wall_first_shot_blocker)(
	    void *user,
	    int segment,
	    const route_position &from,
	    int wall) = nullptr;
	int (*wall_shot_incidence_cosine)(
	    void *user,
	    const route_position &from,
	    int wall) = nullptr;
	bool approximate_shots = false;
	bool conditional_shots = false;
	bool control_center_destroyed = false;
	bool allow_linked_door_shots = false;
	void *progress_user = nullptr;
	level_metadata_progress_callback progress = nullptr;
	void *sample_cache = nullptr;
	unsigned int sample_cache_namespace = 0;
	struct route_analysis_budget *analysis_budget = nullptr;
	const level_metadata_scan_view *native_recovery_view = nullptr;
	bool (*target_visible_with_open_wall)(void *user, int segment,
	                                      const route_position &from, int target_segment,
	                                      const route_position &target, int wall) = nullptr;
	bool (*target_visible_with_open_walls)(void *user, int segment,
	                                       const route_position &from, int target_segment,
	                                       const route_position &target, const int *walls, int wall_count) = nullptr;
	int (*door_shot_aim)(void *user, int segment, const route_position &from, int wall, route_position &aim) = nullptr;
	int (*guided_route)(void *user, int wall, const int *segments, int count, guided_missile_route *result) = nullptr;
	int (*guided_route_nearby_interior)(void *user, int wall, const int *segments, int count, guided_missile_route *result) = nullptr;
	int guided_rounds = 0;
	int normal_player_speed = 0;
	bool (*loose_key_contact)(void *user, int object, int room, route_position &contact) = nullptr;
	bool (*trigger_contact_poses)(void *user, int seg, int side, route_position &start, route_position &finish) = nullptr;
};

struct route_analysis_budget {
	unsigned long long work_limit = 0;
	unsigned long long work_used = 0;
	std::size_t cache_entry_limit = 0;
	void *cancel_user = nullptr;
	int (*cancelled)(void *user) = nullptr;
	bool exhausted = false;
	bool was_cancelled = false;
};

struct route_trigger_path_selection {
	struct guidance_candidate {
		int segment = -1;
		route_position position;
		int quality = LEVEL_METADATA_SWITCH_SHOT_NONE;
		int incidence_cosine = LEVEL_METADATA_SHOT_COSINE_ONE;
		double utility = 0.0;
		double initial_start_utility = -1.0;
	};
	bool found = false;
	bool uses_transparent_surface = false;
	int switch_shot_quality = LEVEL_METADATA_SWITCH_SHOT_NONE;
	int switch_shot_incidence_cosine = LEVEL_METADATA_SHOT_COSINE_ONE;
	route_trigger_source source;
	route_path_result path;
	int terminal_segment = -1;
	route_position terminal_position;
	std::vector<guidance_candidate> guidance_candidates;
};

enum class route_semantic_step_kind {
	start = LEVEL_METADATA_ROUTE_START,
	key = LEVEL_METADATA_ROUTE_KEY,
	trigger = LEVEL_METADATA_ROUTE_TRIGGER,
	reactor = LEVEL_METADATA_ROUTE_REACTOR,
	boss = LEVEL_METADATA_ROUTE_BOSS,
	exit = LEVEL_METADATA_ROUTE_EXIT,
	hidden_door = LEVEL_METADATA_ROUTE_HIDDEN_DOOR,
	unexplored = LEVEL_METADATA_ROUTE_UNEXPLORED,
	powerup = LEVEL_METADATA_ROUTE_POWERUP,
	blastable_wall = LEVEL_METADATA_ROUTE_BLASTABLE_WALL
};

enum class route_activation_kind {
	check_robot_firing_lane = LEVEL_METADATA_ROUTE_ACTIVATION_CHECK_ROBOT_FIRING_LANE,
	none = LEVEL_METADATA_ROUTE_ACTIVATION_NONE,
	enter_teleport = LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT,
	pickup_powerup = LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP,
	pickup_key = LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY,
	shoot_switch = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH,
	fly_through_trigger = LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER,
	pass_through_trigger = LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER,
	open_hidden_door = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR,
	destroy_reactor = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR,
	fire_reactor_missile = LEVEL_METADATA_ROUTE_ACTIVATION_FIRE_REACTOR_MISSILE,
	destroy_boss = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS,
	enter_exit = LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT,
	destroy_blastable_wall =
	    LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL,
	destroy_key_carrier =
	    LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER,
	destroy_gate_robot = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT,
	rescue_gate_hostage = LEVEL_METADATA_ROUTE_ACTIVATION_RESCUE_GATE_HOSTAGE,
	wait_for_gate_opening = LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING,
	unresolved_trigger =
	    LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER
};

struct route_effect_link {
	int segment = -1;
	int side = -1;
	int wall = -1;
};

struct route_semantic_step {
	std::vector<level_metadata_landing_departure> landing_departures;
	route_semantic_step_kind kind = route_semantic_step_kind::start;
	int segment = -1;
	int side = -1;
	int wall = -1;
	int trigger = -1;
	int trigger_raw_type = -1;
	route_key_requirement key = route_key_requirement::none;
	int key_carrier_object = -1;
	bool can_be_bypassed = false;
	bool requires_vulcan = false;
	bool requires_phoenix = false;
	bool wait_for_phoenix_reflector = false;
	bool uses_transparent_surface = false;
	int switch_shot_quality = LEVEL_METADATA_SWITCH_SHOT_NONE;
	int switch_shot_incidence_cosine = LEVEL_METADATA_SHOT_COSINE_ONE;
	std::vector<route_trigger_path_selection::guidance_candidate>
	    switch_guidance_candidates;
	route_activation_kind activation = route_activation_kind::none;
	guided_missile_route guided_shot = {};
	route_position activation_position;
	route_position aim_position;
	route_position label_position;
	double distance_from_previous = 0.0;
	std::string label;
	std::string trigger_type_name;
	std::vector<route_effect_link> opened_links;
	route_path_result path;
};

struct route_dependency_result {
	bool attempted = false;
	bool resolved = false;
	route_progress_state progress;
	std::vector<route_semantic_step> steps;
	std::string problem;
	int failed_trigger = -1;
	int failed_key = -1;
	double pending_distance = 0.0;
	route_path_result pending_path;
};

enum class route_plan_status {
	ok = 0,
	partial = 1,
	failed = 2
};

struct route_plan_result {
	route_plan_status status = route_plan_status::failed;
	route_progress_state progress;
	std::vector<route_semantic_step> steps;
	int required_key_mask = 0;
	int completing_key_mask_set = 0;
	std::string problem;
	std::string note;
	double travel_distance = 0.0;
	int partial_frontier_segment = -1;
	int unexplored_component_size = 0;
	int unexplored_target_segment = -1;
	int unexplored_waypoint_segment = -1;
	bool unexplored_direct_reachable = false;
};

route_search_result search_routes(
    const route_snapshot &snapshot,
    const route_query &query,
    bool optimistic);

route_search_result search_routes(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    bool optimistic);

route_search_result search_routes(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    const route_search_options &options);

route_progress_state initial_route_progress_state(
    const route_snapshot &snapshot,
    const route_query &query);

bool route_progress_acquire_key(
    route_progress_state &progress,
    route_key_requirement key);
bool route_progress_fire_trigger(route_progress_state &progress, int trigger);
bool route_progress_apply_trigger(
    const route_snapshot &snapshot,
    route_progress_state &progress,
    int trigger);
void route_progress_traverse_path(
    const route_snapshot &snapshot,
    route_progress_state &progress,
    const route_path_result &path,
    bool complete_trigger_effects = false);
bool route_progress_open_hidden_wall(
    const route_snapshot &snapshot,
    route_progress_state &progress,
    int wall);

bool route_progress_destroy_blastable_wall(
    const route_snapshot &snapshot,
    route_progress_state &progress,
    int wall);

route_path_result build_route_path(
    const route_search_result &search,
    int target_segment);

route_target_inventory discover_route_targets(const route_snapshot &snapshot);

// An empty mask means that no firing position may be ruled out.
std::vector<unsigned char> possible_firing_rooms(
    const route_snapshot &snapshot, const route_progress_state &progress,
    const route_target_inventory &targets, const route_visibility_query &visibility = {},
    int allowed_key_mask = -1);

bool exit_rooms_outside_key_graph(
    const route_snapshot &snapshot, const route_query &query, const route_visibility_query &visibility);

std::vector<route_trigger_source> discover_trigger_sources(
    const route_snapshot &snapshot,
    const route_progress_state &progress,
    int segment,
    int side);

route_trigger_path_selection select_trigger_firing_path(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    const std::vector<route_trigger_source> &sources,
    const route_visibility_query &visibility = {});

route_dependency_result resolve_trigger_dependency(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    int segment,
    int side,
    const route_visibility_query &visibility = {});

bool find_live_passage_step(const route_snapshot &snapshot, route_query query,
                            const level_metadata_scan_view &view, int goal, int &side,
                            route_position &departure, route_position &landing);

route_plan_result plan_route(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_visibility_query &visibility = {},
    bool allow_transition_compatibility = false);

route_target_selection select_route_target(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    const std::vector<route_target> &targets);

route_target_selection select_key_target(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    route_key_requirement key,
    const std::vector<route_target> &targets);

} // namespace dxx_route

#endif
