#include "route_transport.h"

#include "blocked.h"
#include "boss_profile.h"
#include "guided_missile_route.h"
#include "object_trigger.h"
#include "preview.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <utility>

extern "C" {
#include "cntrlcen.h"
#include "game.h"
#include "gameseq.h"
#include "inferno.h"
#include "object.h"
#include "player.h"
#include "powerup.h"
#include "robot.h"
#include "secretarea.h"
#include "switch.h"
#include "vecmat.h"
#include "wall.h"
#include "weapon.h"
}

using namespace dxx_route;

route_search_result xl_route_search_authored_gates(const route_snapshot &snapshot,
                                                   const route_query &query, bool assume_reactor_destroyed)
{
	// This copy identifies prerequisites. Executable approaches use the live search.
	auto topology_only = snapshot;
	if (assume_reactor_destroyed)
		topology_only.state.control_center_destroyed = true;
	for (int wall = 0; wall < static_cast<int>(snapshot.topology.walls.size()); ++wall) {
		const auto &location = snapshot.topology.walls[wall];
		if (location.segment < 0 || location.side < 0 || xl_route_flight_gates(location.segment, location.side).empty())
			continue;
		auto &state = topology_only.state.walls[wall];
		state.kind = route_wall_kind::open;
		state.locked = false;
		state.opened = true;
		auto &side = topology_only.state.segments[location.segment].sides[location.side];
		side.flyable = true;
		side.hard_blocked = false;
	}
	return search_routes(topology_only, query, false);
}

int xl_route_countdown_target(const route_snapshot &snapshot)
{
	if (snapshot.state.control_center_destroyed)
		return -1;
	const auto targets = discover_route_targets(snapshot);
	const auto valid = [](int slot) {
		return slot >= 0 && slot <= Highest_object_index && Objects[slot].type != OBJ_NONE &&
		       !(Objects[slot].flags & OF_SHOULD_BE_DEAD) && Objects[slot].shields >= 0;
	};
	const int reactor = targets.reactor.object;
	if (valid(reactor) && Objects[reactor].type == OBJ_CNTRLCEN)
		return reactor;
	const auto boss = std::find_if(targets.bosses.begin(), targets.bosses.end(), [&](const route_target &target) {
		if (!valid(target.object))
			return false;
		const auto &robot = Objects[target.object];
		return robot.type == OBJ_ROBOT && robot.id < N_robot_types &&
		       xl_compat::boss_ends_level(Robot_info[robot.id].boss_flag);
	});
	return boss == targets.bosses.end() ? -1 : boss->object;
}

namespace
{
enum class continuation_goal { none,
	                           countdown,
	                           exit };

struct landing_continuation {
	bool measured = false;
	bool exit = false;
	bool future_exit = false;
	bool countdown = false;
};

struct chain_landing {
	bool measured = false;
	std::array<bool, 2> goal_reachable = {};
	std::vector<std::size_t> reachable_sources;
};

xl_route_transport_source find_transport_chain(const route_snapshot &snapshot, const route_query &query,
                                               std::vector<xl_route_transport_source> &sources,
                                               int exit_segment, int countdown_segment)
{
	if (sources.size() < 2 || std::none_of(sources.begin() + 1, sources.end(), [&](const auto &source) {
		    return source.action.trigger != sources.front().action.trigger;
	    }))
		return {};
	const auto segment_count = snapshot.topology.segments.size();
	auto walking_query = query;
	walking_query.navigator.blocked_entry_sides.resize(segment_count);
	for (const auto &source : sources)
		walking_query.navigator.blocked_entry_sides[source.segment] |= 1u << source.side;
	const auto approach = search_routes(snapshot, walking_query, false);
	if (std::none_of(sources.begin(), sources.end(), [&](const auto &source) { return approach.nodes[source.segment].reachable; }))
		return {};

	// An intermediate walk must reach its goal or the next source without
	// triggering another transport on the way.
	auto landing_snapshot = snapshot;
	walking_query.start = {};
	std::vector<chain_landing> landings(segment_count);
	for (const auto &source : sources) {
		for (const auto &arrival : source.action.landings) {
			auto &landing = landings[arrival.segment];
			if (landing.measured)
				continue;
			landing.measured = true;
			landing_snapshot.state.start_segment = arrival.segment;
			landing_snapshot.state.start_position = snapshot.topology.segments[arrival.segment].center;
			const auto walk = search_routes(landing_snapshot, walking_query, false);
			landing.goal_reachable = { walk.nodes[exit_segment].reachable, countdown_segment >= 0 && walk.nodes[countdown_segment].reachable };
			for (std::size_t next = 0; next < sources.size(); ++next)
				if (walk.nodes[sources[next].segment].reachable)
					landing.reachable_sources.push_back(next);
		}
	}

	// Assign a distance only when every possible landing can finish or take a
	// shorter continuation. A cycle with no way out never acquires a distance.
	std::vector<std::array<int, 2>> hops(sources.size());
	for (int depth = 1;; ++depth) {
		bool advanced = false;
		for (std::size_t i = 0; i < sources.size(); ++i) {
			for (std::size_t goal = 0; goal < hops[i].size(); ++goal) {
				if (hops[i][goal])
					continue;
				const auto &arrivals = sources[i].action.landings;
				if (std::all_of(arrivals.begin(), arrivals.end(), [&](const auto &arrival) {
					    const auto &landing = landings[arrival.segment];
					    return landing.goal_reachable[goal] || std::any_of(landing.reachable_sources.begin(), landing.reachable_sources.end(), [&](std::size_t next) {
						           return hops[next][goal] > 0 && hops[next][goal] < depth;
					           });
				    })) {
					hops[i][goal] = depth;
					advanced = true;
				}
			}
		}
		if (!advanced)
			break;
	}

	for (std::size_t goal = 0; goal < hops.front().size(); ++goal) {
		std::size_t best = sources.size();
		for (std::size_t i = 0; i < sources.size(); ++i) {
			const auto &node = approach.nodes[sources[i].segment];
			if (hops[i][goal] > 1 && node.reachable &&
			    (best == sources.size() || hops[i][goal] < hops[best][goal] ||
			     (hops[i][goal] == hops[best][goal] && node.distance < approach.nodes[sources[best].segment].distance)))
				best = i;
		}
		if (best != sources.size()) {
			auto &source = sources[best];
			const auto path = build_route_path(approach, source.segment);
			source.approach_side = path.sides.empty() ? source.side : path.sides.front();
			return std::move(source);
		}
	}
	return {};
}
} // namespace

static bool xl_route_transport_available()
{
	return xl_level_extensions_active() && !(Game_mode & GM_MULTI) &&
	       std::any_of(Triggers, Triggers + Num_triggers, [](const trigger &action) {
		       return !(action.flags & TF_DISABLED) && xl_wall_teleport_target_count(&action) > 0;
	       });
}

extern "C" int xl_route_continuation_available(void)
{
	return xl_level_extensions_active() && !(Game_mode & GM_MULTI) &&
	       (Num_triggers || (reactor_countdown_is_active() && Countdown_timer > 0 && xl_object_trigger_count()));
}

std::optional<xl_route_gate> xl_route_find_pending_access(
    const route_snapshot &snapshot, const route_query &query,
    const route_search_result &search, int exit_segment)
{
	if ((Game_mode & GM_MULTI) || !reactor_countdown_is_active() || Countdown_timer <= 0 || exit_segment < 0 ||
	    exit_segment >= static_cast<int>(search.nodes.size()) || search.nodes[exit_segment].reachable)
		return {};
	const auto gates = xl_route_pending_object_gates();
	if (gates.empty())
		return {};

	// Project only the access expected from the live removal. Approach on the real topology
	auto projected = snapshot;
	for (const auto &gate : gates) {
		const auto &edge = projected.topology.segments[gate.target_segment].sides[gate.target_side];
		auto &wall = projected.state.walls[edge.wall];
		wall.kind = route_wall_kind::open;
		wall.opened = true;
		wall.locked = false;
		auto &side = projected.state.segments[gate.target_segment].sides[gate.target_side];
		side.flyable = true;
		side.hard_blocked = false;
	}
	const auto path = build_route_path(search_routes(projected, query, false), exit_segment);
	for (std::size_t i = 0; i < path.sides.size(); ++i) {
		const int segment = path.segments[i], side = path.sides[i];
		const auto gate = std::find_if(gates.begin(), gates.end(), [&](const auto &candidate) {
			return candidate.source_segment == segment && candidate.source_side == side &&
			       search.nodes[segment].reachable;
		});
		if (gate != gates.end())
			return *gate;
	}
	return {};
}

xl_route_transport_frontier xl_route_find_transport(
    const route_snapshot &snapshot, const route_query &query,
    const route_search_result &search, int exit_segment, int countdown_segment)
{
	xl_route_transport_frontier result;
	const int segment_count = static_cast<int>(snapshot.topology.segments.size());
	if (exit_segment < 0 || exit_segment >= segment_count || !xl_route_transport_available())
		return result;

	auto potential = query;
	potential.navigator.radius = 0;
	if (countdown_segment >= segment_count ||
	    (countdown_segment >= 0 && xl_route_search_authored_gates(snapshot, potential).nodes[countdown_segment].reachable))
		countdown_segment = -1;
	auto landing_snapshot = snapshot;
	auto landing_query = query;
	landing_query.start = {};
	potential.start = {};
	auto best_goal = continuation_goal::none;
	double best_distance = 0;
	std::vector<landing_continuation> landings(segment_count);
	std::vector<xl_route_transport_source> chain_sources;
	for (int segment = 0; segment < segment_count; ++segment) {
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			const int child = snapshot.topology.segments[segment].sides[side].child;
			const auto &blocked = query.navigator.blocked_entry_sides;
			if (child < 0 || child >= segment_count ||
			    (segment < static_cast<int>(blocked.size()) && (blocked[segment] & (1u << side))))
				continue;
			auto action = xl_route_action_at(segment, side);
			if (action.kind != xl_route_action_kind::teleport ||
			    std::any_of(action.landings.begin(), action.landings.end(), [&](const auto &landing) {
				    return landing.segment >= segment_count;
			    }))
				continue;
			const bool passable = evaluate_route_edge(snapshot, query, segment, side).progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE;
			if (passable)
				chain_sources.push_back({ segment, side, action });
			bool reaches_exit = true, reaches_future_exit = true, reaches_countdown = countdown_segment >= 0;
			for (const auto &landing : action.landings) {
				result.landing_reachable |= search.nodes[landing.segment].reachable;
				auto &continuation = landings[landing.segment];
				if (!continuation.measured) {
					landing_snapshot.state.start_segment = landing.segment;
					landing_snapshot.state.start_position = snapshot.topology.segments[landing.segment].center;
					const auto direct = search_routes(landing_snapshot, landing_query, false);
					continuation.exit = direct.nodes[exit_segment].reachable;
					continuation.future_exit = continuation.exit ||
					                           xl_route_search_authored_gates(landing_snapshot, potential, true).nodes[exit_segment].reachable;
					continuation.countdown = countdown_segment >= 0 &&
					                         xl_route_search_authored_gates(landing_snapshot, potential).nodes[countdown_segment].reachable;
					continuation.measured = true;
				}
				reaches_exit &= continuation.exit;
				reaches_future_exit &= continuation.future_exit;
				reaches_countdown &= continuation.countdown;
			}
			if (reaches_future_exit && !reaches_exit)
				result.approaches_needing_progress.push_back(segment);
			const auto goal = reaches_exit        ? continuation_goal::exit
			                  : reaches_countdown ? continuation_goal::countdown
			                                      : continuation_goal::none;
			if (goal == continuation_goal::none)
				continue;
			result.approaches.push_back(segment);
			const auto &node = search.nodes[segment];
			if (node.reachable &&
			    (goal > best_goal || (goal == best_goal && node.distance < best_distance)) &&
			    passable) {
				result.transport = { segment, side, std::move(action), goal == continuation_goal::countdown };
				best_goal = goal;
				best_distance = node.distance;
			}
		}
	}
	if (result.transport.segment < 0) {
		result.transport = find_transport_chain(snapshot, query, chain_sources, exit_segment, countdown_segment);
	} else {
		auto &source = result.transport;
		const auto path = build_route_path(search, source.segment);
		source.approach_side = path.sides.empty() ? source.side : path.sides.front();
	}
	return result;
}

namespace
{
bool reachable_guided_ammo(const route_search_result &search)
{
	if (Players[Player_num].secondary_ammo[GUIDED_INDEX])
		return true;
	for (int slot = 0; slot <= Highest_object_index; ++slot) {
		const auto &item = Objects[slot];
		if (item.type == OBJ_POWERUP && !(item.flags & OF_SHOULD_BE_DEAD) &&
		    (item.id == POW_GUIDED_MISSILE_1 || item.id == POW_GUIDED_MISSILE_4) &&
		    item.segnum >= 0 && item.segnum < Num_segments && search.nodes[item.segnum].reachable)
			return true;
	}
	return false;
}

bool find_guided_switch(const route_snapshot &snapshot, const route_query &query,
                        const route_search_result &search, level_metadata_route_step &step)
{
	if (!reachable_guided_ammo(search))
		return false;
	const auto take_work = [](void *remaining) { return --*static_cast<int *>(remaining) >= 0 ? 1 : 0; };
	int remaining_work = 300000;
	// Prefer a lock release when one is available. Use the same collision budget across both passes
	for (const bool unlock_only : { true, false }) {
		std::vector<bool> tried(snapshot.topology.walls.size());
		for (const int segment : search.visit_order) {
			for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
				const auto &edge = snapshot.topology.segments[segment].sides[side];
				if (edge.wall < 0 || edge.child < 0 || edge.child >= Num_segments || search.nodes[edge.child].reachable ||
				    !snapshot.state.walls[edge.wall].locked)
					continue;
				for (const auto &gate : xl_route_wall_gates(segment, side)) {
					if (gate.kind != xl_route_gate_kind::shoot || gate.unlock_only != unlock_only)
						continue;
					const auto &source = snapshot.topology.segments[gate.source_segment].sides[gate.source_side];
					if (source.wall < 0 || tried[source.wall] || !snapshot.topology.walls[source.wall].shootable_trigger)
						continue;
					tried[source.wall] = true;
					guided_missile_route shot;
					if (!guided_missile_route_find_nearby(source.wall, search.visit_order.data(), static_cast<int>(search.visit_order.size()),
					                                      query.navigator.radius, take_work, &remaining_work, &shot)) {
						if (remaining_work < 0)
							return false;
						continue;
					}
					step = {};
					step.kind = LEVEL_METADATA_ROUTE_TRIGGER;
					step.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
					step.requires_guided_missile = 1;
					step.guided_missile_point_count = shot.point_count;
					step.seg = gate.source_segment;
					step.side = gate.source_side;
					step.wall_num = source.wall;
					step.trigger_num = gate.trigger;
					step.trigger_type = snapshot.topology.triggers[gate.trigger].raw_type;
					step.key_carrier_objnum = step.key_index = -1;
					step.path_terminal_segment = shot.launch.segment;
					step.activation_pos_valid = 1;
					std::copy_n(shot.launch.position, 3, step.activation_pos);
					step.opened_link_count = 1;
					step.opened_link_seg[0] = segment;
					step.opened_link_side[0] = side;
					step.opened_link_wall[0] = edge.wall;
					std::snprintf(step.label, sizeof(step.label), "Shoot using guided missile");
					return true;
				}
			}
		}
	}
	return false;
}

bool find_switch_for_required_key(const route_snapshot &snapshot, const route_query &query,
                                  const route_search_result &search, int goal, const route_target_inventory &targets,
                                  level_metadata_route_step &step)
{
	const int missing_keys = targets.required_key_mask & ~query.progression.key_mask;
	if (!missing_keys || goal < 0 || search.nodes[goal].reachable)
		return false;
	auto with_keys = query;
	with_keys.progression.key_mask |= missing_keys;
	if (!xl_route_search_authored_gates(snapshot, with_keys).nodes[goal].reachable)
		return false;
	const auto behind_switches = xl_route_search_authored_gates(snapshot, query);
	int rays_remaining = 128;
	for (std::size_t index = 0; index < targets.keys.size(); ++index) {
		const int key = 1 << index;
		if (!(missing_keys & key))
			continue;
		for (const auto &target : targets.keys[index]) {
			if (target.contained || search.nodes[target.segment].reachable)
				continue;
			const auto path = build_route_path(behind_switches, target.segment);
			route_effect_link boundary;
			for (std::size_t n = 0; n < path.sides.size(); ++n) {
				const int room = path.segments[n], side = path.sides[n];
				const auto edge = evaluate_route_edge(snapshot, query, room, side);
				if (edge.progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE)
					continue;
				if (boundary.segment >= 0 || edge.wall < 0) {
					boundary = {};
					break;
				}
				boundary = { room, side, edge.wall };
			}
			if (boundary.segment < 0)
				continue;
			// The native effect must release the only closed edge on the approach to the key
			for (const auto &gate : xl_route_wall_gates(boundary.segment, boundary.side)) {
				const int wall = snapshot.topology.segments[gate.source_segment].sides[gate.source_side].wall;
				if (gate.kind != xl_route_gate_kind::shoot || gate.unlock_only || wall < 0 ||
				    !snapshot.topology.walls[wall].shootable_trigger)
					continue;
				vms_vector panel;
				compute_center_point_on_side(&panel, &Segments[gate.source_segment], gate.source_side);
				for (const int room : search.visit_order) {
					const auto &center = snapshot.topology.segments[room].center;
					if (!center.valid)
						continue;
					const vms_vector from = { center.value[0], center.value[1], center.value[2] };
					if (vm_vec_dist_quick(&from, &panel) > i2f(256))
						continue;
					if (--rays_remaining < 0)
						return false;
					if (!level_metadata_wall_shootable_from_position(room, center.value.data(), wall))
						continue;
					step = {};
					step.kind = LEVEL_METADATA_ROUTE_TRIGGER;
					step.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
					step.seg = gate.source_segment;
					step.side = gate.source_side;
					step.wall_num = wall;
					step.trigger_num = gate.trigger;
					step.trigger_type = snapshot.topology.triggers[gate.trigger].raw_type;
					step.key_carrier_objnum = -1;
					step.key_index = static_cast<int>(index);
					step.path_terminal_segment = room;
					step.activation_pos_valid = 1;
					std::copy(center.value.begin(), center.value.end(), step.activation_pos);
					step.opened_link_count = 1;
					step.opened_link_seg[0] = boundary.segment;
					step.opened_link_side[0] = boundary.side;
					step.opened_link_wall[0] = boundary.wall;
					std::snprintf(step.label, sizeof(step.label), "Open the way to a key");
					return true;
				}
			}
		}
	}
	return false;
}

bool follow_counted_gate_prefix(const route_snapshot &snapshot, const route_query &query,
                                const route_target_inventory &targets, level_metadata_route_step &step)
{
	if (!snapshot.state.independent_objectives || snapshot.state.required_objectives.size() != 1 ||
	    !targets.reactor_found || targets.reactor.object != snapshot.state.required_objectives.front() ||
	    targets.reactor.segment < 0 || !targets.reactor.position.valid || snapshot.state.control_center_destroyed)
		return false;
	auto pilot = query;
	pilot.progression.can_destroy_blastable_walls = false;
	const auto can_escape = [&](const route_query &query_with_key) {
		auto progress = initial_route_progress_state(snapshot, query_with_key);
		progress.current_segment = targets.reactor.segment;
		progress.current_position = targets.reactor.position;
		progress.control_center_destroyed = true;
		const auto escape = search_routes(snapshot, query_with_key, progress, false);
		return std::any_of(targets.exits.begin(), targets.exits.end(), [&](const auto &exit) {
			return exit.side >= 0 && exit.side < LEVEL_METADATA_MAX_SIDES &&
			       escape.nodes[exit.segment].reachable &&
			       snapshot.state.segments[exit.segment].sides[exit.side].control_center_link &&
			       xl_route_action_at(exit.segment, exit.side).kind == xl_route_action_kind::exit;
		});
	};
	const auto assign = [&](const route_target &target, int kind, int activation, int key, const char *label) {
		step = {};
		step.kind = kind;
		step.activation_kind = activation;
		step.seg = step.path_terminal_segment = target.segment;
		step.side = step.wall_num = step.trigger_num = step.trigger_type = -1;
		step.key_carrier_objnum = target.object;
		step.key_index = key;
		step.activation_pos_valid = target.position.valid;
		std::copy(target.position.value.begin(), target.position.value.end(), step.activation_pos);
		step.label_pos_valid = step.activation_pos_valid;
		std::copy(target.position.value.begin(), target.position.value.end(), step.label_pos);
		std::snprintf(step.label, sizeof(step.label), "%s", label);
	};
	const auto reachable = search_routes(snapshot, pilot, false);
	if (reachable.nodes[targets.reactor.segment].reachable && can_escape(pilot)) {
		assign(targets.reactor, LEVEL_METADATA_ROUTE_REACTOR, LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR, -1, "Reactor");
		return true;
	}
	const int missing = targets.required_key_mask & ~pilot.progression.key_mask;
	static constexpr const char *key_names[] = { "blue key", "red key", "gold key" };
	for (std::size_t index = 0; index < targets.keys.size(); ++index) {
		if (!(missing & (1 << index)))
			continue;
		const auto selected = std::find_if(targets.keys[index].begin(), targets.keys[index].end(), [&](const auto &key) {
			return !key.contained && key.position.valid && reachable.nodes[key.segment].reachable;
		});
		if (selected == targets.keys[index].end())
			continue;
		auto with_key = pilot;
		with_key.progression.key_mask |= 1 << index;
		auto from_key = initial_route_progress_state(snapshot, with_key);
		from_key.current_segment = selected->segment;
		from_key.current_position = selected->position;
		if (!search_routes(snapshot, with_key, from_key, false).nodes[targets.reactor.segment].reachable || !can_escape(with_key))
			continue;
		assign(*selected, LEVEL_METADATA_ROUTE_KEY, LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY, static_cast<int>(index), key_names[index]);
		return true;
	}
	return false;
}
} // namespace

extern "C" int xl_route_continuation_step_current(const level_metadata_scan_view *view,
                                                  int failed_start, int counted_prefix_finished,
                                                  level_metadata_route_step *step)
{
	if (!view || !step)
		return 0;
	route_snapshot snapshot;
	if (!build_route_snapshot(*view, snapshot))
		return 0;
	route_query query;
	query.progression.key_mask = snapshot.state.key_mask;
	const int pilot = Players[Player_num].objnum;
	query.navigator.radius = pilot >= 0 && pilot <= Highest_object_index ? Objects[pilot].size : view->navigator_radius;
	query.navigator.opens_hidden_doors_by_contact = true;
	query.navigator.traverses_open_locked_doors = true;
	auto &blocked_sides = query.navigator.blocked_entry_sides;
	blocked_sides.resize(snapshot.topology.segments.size());
	for (int segment = 0; segment < static_cast<int>(blocked_sides.size()); ++segment)
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side)
			if (xl_blocked_entry(pilot, segment, side))
				blocked_sides[segment] |= 1u << side;

	const auto search = search_routes(snapshot, query, false);
	const int countdown = xl_route_countdown_target(snapshot);
	const int countdown_segment = countdown >= 0 ? Objects[countdown].segnum : -1;
	const auto targets = discover_route_targets(snapshot);
	if (counted_prefix_finished && follow_counted_gate_prefix(snapshot, query, targets, *step))
		return 1;
	bool landing_reachable = false;
	for (const auto &exit : targets.exits) {
		if (exit.side < 0)
			continue;
		const auto action = xl_route_action_at(exit.segment, exit.side);
		if (action.kind != xl_route_action_kind::exit)
			continue;
		if (search.nodes[exit.segment].reachable) {
			if (!reactor_countdown_is_active() || Countdown_timer <= 0 || Current_level_num <= 0 ||
			    action.destination != Current_level_num + 1 || Segments[exit.segment].children[exit.side] < 0 ||
			    (blocked_sides[exit.segment] & (1u << exit.side)))
				continue;
			*step = {};
			step->kind = LEVEL_METADATA_ROUTE_EXIT;
			step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT;
			step->seg = step->path_terminal_segment = exit.segment;
			step->side = exit.side;
			step->wall_num = snapshot.topology.segments[exit.segment].sides[exit.side].wall;
			step->trigger_num = action.trigger;
			step->trigger_type = snapshot.topology.triggers[action.trigger].raw_type;
			step->key_carrier_objnum = step->key_index = -1;
			std::snprintf(step->label, sizeof(step->label), "Exit");
			return 1;
		}
		if (const auto gate = xl_route_find_pending_access(snapshot, query, search, exit.segment)) {
			*step = {};
			step->kind = LEVEL_METADATA_ROUTE_TRIGGER;
			step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_OBJECT_REMOVAL;
			step->seg = step->path_terminal_segment = gate->source_segment;
			step->side = gate->source_side;
			step->wall_num = snapshot.topology.segments[gate->target_segment].sides[gate->target_side].wall;
			step->trigger_num = step->trigger_type = step->key_index = -1;
			step->key_carrier_objnum = gate->source_object;
			std::snprintf(step->label, sizeof(step->label), "Wait for the passage to open");
			return 1;
		}
		const auto frontier = xl_route_find_transport(snapshot, query, search, exit.segment, countdown_segment);
		landing_reachable |= frontier.landing_reachable;
		const auto &transport = frontier.transport;
		if (transport.segment < 0)
			continue;
		*step = {};
		step->kind = LEVEL_METADATA_ROUTE_TRIGGER;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT;
		step->seg = step->path_terminal_segment = transport.segment;
		step->side = transport.side;
		step->wall_num = snapshot.topology.segments[transport.segment].sides[transport.side].wall;
		step->trigger_num = transport.action.trigger;
		step->trigger_type = snapshot.topology.triggers[step->trigger_num].raw_type;
		step->key_carrier_objnum = step->key_index = -1;
		snprintf(step->label, sizeof(step->label), "Teleporter");
		return 1;
	}
	// A stranded compiled route can still have a useful live step in a different component
	if (landing_reachable && failed_start >= 0 && failed_start < Num_segments &&
	    !search.nodes[failed_start].reachable && find_guided_switch(snapshot, query, search, *step))
		return 1;
	return find_switch_for_required_key(snapshot, query, search, countdown_segment, targets, *step);
}
