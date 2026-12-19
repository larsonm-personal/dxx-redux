#include "route_transport.h"

#include "blocked.h"
#include "boss_profile.h"
#include "guided_missile_route.h"
#include "object_trigger.h"
#include "trigger_state.h"
#include "route_planner_c.h"
#include "preview.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <new>
#include <utility>
#include <set>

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

// Loading a save restores its own canonical metadata, which can end at
// a key. Keep the completed plan computed for this level load separately.
static std::unique_ptr<level_metadata_state> timed_transport;
static int transport_key;

extern "C" int xl_route_has_timed_transport(void)
{
	return timed_transport != nullptr;
}

extern "C" void xl_route_remember_timed_transport(const level_metadata_state *plan)
{
	timed_transport.reset();
	if (!plan || !xl_level_extensions_active() || (Game_mode & GM_MULTI) || plan->route_status != LEVEL_METADATA_ROUTE_OK ||
	    plan->route_step_count < 6 || plan->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS ||
	    plan->route_steps[plan->route_step_count - 1].kind != LEVEL_METADATA_ROUTE_EXIT ||
	    plan->route_steps[plan->route_step_count - 2].activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT)
		return;
	transport_key = -1;
	bool clock = false;
	for (int i = 1; i < plan->route_step_count - 2; ++i) {
		const auto &step = plan->route_steps[i];
		if (step.kind == LEVEL_METADATA_ROUTE_KEY) {
			transport_key = i;
			clock = false;
		}
		if (step.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING &&
		    plan->route_steps[i - 1].activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
		    plan->route_steps[i - 1].trigger_num == step.trigger_num &&
		    xl_route_timed_contact_opening_child(step.trigger_num, nullptr) >= 0)
			clock = true;
	}
	if (clock && transport_key > 0)
		timed_transport.reset(new (std::nothrow) level_metadata_state(*plan));
}

static bool same_transport_links(const level_metadata_route_step &a, const level_metadata_route_step &b)
{
	if (a.opened_link_count <= 0 || a.opened_link_count > LEVEL_METADATA_MAX_ROUTE_LINKS ||
	    a.opened_link_count != b.opened_link_count)
		return false;
	for (int i = 0; i < a.opened_link_count; ++i)
		if (a.opened_link_wall[i] != b.opened_link_wall[i] || a.opened_link_seg[i] != b.opened_link_seg[i] ||
		    a.opened_link_side[i] != b.opened_link_side[i])
			return false;
	return true;
}

// A historical firing pose can overlap the very wall its switch opens.
// Only a completed shot may use that pose, never an upcoming instruction.
static bool completed_transport_shot(const level_metadata_scan_view &view, const level_metadata_route_step &saved,
                                     const level_metadata_route_step &current)
{
	if (current.kind != LEVEL_METADATA_ROUTE_TRIGGER || current.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ||
	    saved.trigger_type != TT_OPEN_WALL || current.trigger_type != TT_OPEN_WALL ||
	    current.switch_guidance_candidate_count > LEVEL_METADATA_MAX_SWITCH_GUIDANCE_CANDIDATES ||
	    !saved.activation_pos_valid || !saved.aim_pos_valid || !current.aim_pos_valid ||
	    !std::equal(saved.aim_pos, saved.aim_pos + 3, current.aim_pos) || !same_transport_links(saved, current) ||
	    !view.trigger_was_activated || !view.side_is_flyable || current.trigger_num < 0 || current.trigger_num >= view.num_triggers ||
	    !view.trigger_was_activated(view.user, current.trigger_num))
		return false;
	bool at_opening = false;
	for (int i = 0; i < current.opened_link_count; ++i) {
		if (!view.side_is_flyable(view.user, current.opened_link_seg[i], current.opened_link_side[i]))
			return false;
		at_opening |= saved.seg == current.opened_link_seg[i];
	}
	if (at_opening)
		for (int i = 0; i < current.switch_guidance_candidate_count; ++i)
			if (current.switch_guidance_candidate_seg[i] == saved.seg &&
			    std::equal(saved.activation_pos, saved.activation_pos + 3, current.switch_guidance_candidate_pos[i]))
				return true;
	return false;
}

// Older partial saves could repeat a door immediately after its opening
// switch. Match both faces against the freshly compiled switch and require
// the passage to be open now. An unlock or a visited room is insufficient.
static bool redundant_saved_door(const level_metadata_scan_view &view, const level_metadata_route_step &opener,
                                 const level_metadata_route_step &saved_opener, const level_metadata_route_step &door)
{
	if (opener.kind != LEVEL_METADATA_ROUTE_TRIGGER || opener.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ||
	    opener.trigger_type != TT_OPEN_DOOR || saved_opener.trigger_type != TT_OPEN_DOOR ||
	    door.kind != LEVEL_METADATA_ROUTE_HIDDEN_DOOR || door.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR ||
	    door.requires_guided_missile || door.requires_phoenix || door.requires_vulcan || door.trigger_num >= 0 ||
	    opener.opened_link_count != 2 || !same_transport_links(opener, saved_opener) || !same_transport_links(opener, door) ||
	    door.wall_num != opener.opened_link_wall[0] || opener.opened_link_wall[0] == opener.opened_link_wall[1] ||
	    !view.side_is_flyable || !view.wall_type)
		return false;
	for (int i = 0; i < 2; ++i) {
		const int wall = opener.opened_link_wall[i], seg = opener.opened_link_seg[i], side = opener.opened_link_side[i];
		if (wall < 0 || wall >= view.num_walls || seg < 0 || seg >= view.num_segments || side < 0 || side >= LEVEL_METADATA_MAX_SIDES ||
		    view.wall_type(view.user, wall) != WALL_DOOR || !view.side_is_flyable(view.user, seg, side))
			return false;
	}
	return true;
}

extern "C" const level_metadata_state *xl_route_timed_transport_after_key(const level_metadata_state *saved,
                                                                          const level_metadata_scan_view *view,
                                                                          int hidden, int wall)
{
	if (!timed_transport || !saved || !view || !view->initial_key_mask || hidden <= 0 || hidden >= transport_key ||
	    !xl_level_extensions_active() || (Game_mode & GM_MULTI) ||
	    timed_transport->route_steps[hidden].wall_num != wall)
		return nullptr;
	const bool partial = saved->route_status == LEVEL_METADATA_ROUTE_PARTIAL;
	const int expected = partial ? transport_key + 1 : timed_transport->route_step_count;
	const bool extra = partial && saved->route_step_count == expected + 1;
	if ((!partial && saved->route_status != LEVEL_METADATA_ROUTE_OK) || (!extra && saved->route_step_count != expected))
		return nullptr;
	int index = 1;
	for (int i = 1; i < expected; ++i) {
		// Keep the selected hidden door and every remaining action aligned.
		if (extra && index == i && i > hidden &&
		    redundant_saved_door(*view, timed_transport->route_steps[i - 1], saved->route_steps[i - 1], saved->route_steps[i]))
			++index;
		const auto &a = saved->route_steps[index++], &b = timed_transport->route_steps[i];
		if (a.kind != b.kind || a.activation_kind != b.activation_kind || a.side != b.side ||
		    a.wall_num != b.wall_num || a.trigger_num != b.trigger_num || a.key_index != b.key_index)
			return nullptr;
		if (a.seg != b.seg && !(partial && i < transport_key && completed_transport_shot(*view, a, b)))
			return nullptr;
		if (i <= transport_key && a.kind != LEVEL_METADATA_ROUTE_HIDDEN_DOOR && level_metadata_route_step_required_by_world_state(view, &a))
			return nullptr;
	}
	return index == saved->route_step_count ? timed_transport.get() : nullptr;
}

static route_snapshot project_authored_gates(const route_snapshot &snapshot)
{
	// This copy identifies prerequisites. Executable approaches use the live search.
	auto topology_only = snapshot;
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
	return topology_only;
}

route_search_result xl_route_search_authored_gates(const route_snapshot &snapshot,
                                                   const route_query &query, bool assume_reactor_destroyed)
{
	auto topology_only = project_authored_gates(snapshot);
	if (assume_reactor_destroyed)
		topology_only.state.control_center_destroyed = true;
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

int xl_route_reachable_objective(const route_snapshot &snapshot, const route_search_result &search)
{
	int best = -1;
	for (const int slot : snapshot.state.required_objectives) {
		if (slot < 0 || slot > Highest_object_index)
			continue;
		const auto &object = Objects[slot];
		if ((object.flags & (OF_SHOULD_BE_DEAD | OF_EXPLODING)) || object.shields < 0 ||
		    (object.type != OBJ_CNTRLCEN && (object.type != OBJ_ROBOT || object.id >= N_robot_types || !Robot_info[object.id].boss_flag)) ||
		    object.segnum < 0 || object.segnum >= Num_segments || !search.nodes[object.segnum].reachable)
			continue;
		if (best < 0 || search.nodes[object.segnum].distance < search.nodes[Objects[best].segnum].distance)
			best = slot;
	}
	return best;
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
	std::vector<bool> goal_reachable;
	std::vector<std::size_t> reachable_sources;
};

xl_route_transport_source find_transport_chain(const route_snapshot &snapshot, const route_query &query,
                                               std::vector<xl_route_transport_source> &sources,
                                               const std::vector<int> &goals)
{
	if (sources.empty())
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
			landing.goal_reachable.reserve(goals.size());
			for (const int goal : goals)
				landing.goal_reachable.push_back(goal >= 0 && walk.nodes[goal].reachable);
			for (std::size_t next = 0; next < sources.size(); ++next)
				if (walk.nodes[sources[next].segment].reachable)
					landing.reachable_sources.push_back(next);
		}
	}

	// Assign a distance only when every possible landing can finish or take a
	// shorter continuation. A cycle with no way out never acquires a distance.
	std::vector<std::vector<int>> hops(sources.size(), std::vector<int>(goals.size()));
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
			if (hops[i][goal] >= (goal < 2 ? 2 : 1) && node.reachable &&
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
	if (!xl_level_extensions_active() || (Game_mode & GM_MULTI) ||
	    (!Num_triggers && !(reactor_countdown_is_active() && Countdown_timer > 0 && xl_object_trigger_count())))
		return 0;

	// Every continuation needs an exit action or a switch for a keyed wall.
	// Avoid building a mine-wide snapshot for arenas with only effects.
	for (int i = 0; i < Num_triggers; ++i)
		if (Triggers[i].type == TT_EXIT || Triggers[i].type == TT_SECRET_EXIT)
			return 1;
	for (int i = 0; i < Num_walls; ++i)
		if (Walls[i].keys == KEY_BLUE || Walls[i].keys == KEY_RED || Walls[i].keys == KEY_GOLD)
			return 1;
	return 0;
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

	// The gate projection is common to every possible landing. Keep the
	// real walls for direct routes and change only the search origin.
	const auto projected = project_authored_gates(snapshot);
	auto potential = query;
	potential.navigator.radius = 0;
	if (countdown_segment >= segment_count ||
	    (countdown_segment >= 0 && search_routes(projected, potential, false).nodes[countdown_segment].reachable))
		countdown_segment = -1;
	auto landing_query = query;
	landing_query.start = {};
	potential.start = {};
	auto direct = initial_route_progress_state(snapshot, landing_query);
	auto future = initial_route_progress_state(projected, potential);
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
					direct.current_segment = future.current_segment = landing.segment;
					direct.current_position = future.current_position = snapshot.topology.segments[landing.segment].center;
					continuation.exit = search_routes(snapshot, landing_query, direct, false).nodes[exit_segment].reachable;
					future.control_center_destroyed = true;
					continuation.future_exit = continuation.exit ||
					                           search_routes(projected, potential, future, false).nodes[exit_segment].reachable;
					future.control_center_destroyed = projected.state.control_center_destroyed;
					continuation.countdown = countdown_segment >= 0 &&
					                         search_routes(projected, potential, future, false).nodes[countdown_segment].reachable;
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
		// Direct exit and countdown continuations were checked above. For
		// other required objectives a single transport can already be useful.
		std::vector<int> goals{ exit_segment, countdown_segment };
		const auto add_unreachable = [&](int room) {
			if (room >= 0 && room < segment_count && !search.nodes[room].reachable &&
			    std::find(goals.begin(), goals.end(), room) == goals.end())
				goals.push_back(room);
		};
		for (const int owner : snapshot.state.required_objectives)
			if (owner >= 0 && static_cast<std::size_t>(owner) < snapshot.state.objects.size() &&
			    !snapshot.state.objects[owner].should_be_dead)
				add_unreachable(snapshot.state.objects[owner].segment);
		const auto targets = discover_route_targets(snapshot);
		const int missing = targets.required_key_mask & ~query.progression.key_mask;
		for (std::size_t k = 0; k < targets.keys.size(); ++k)
			if (missing & (1 << k))
				for (const auto &key : targets.keys[k])
					if (!key.contained)
						add_unreachable(key.segment);
		result.transport = find_transport_chain(snapshot, query, chain_sources, goals);
	} else {
		auto &source = result.transport;
		const auto path = build_route_path(search, source.segment);
		source.approach_side = path.sides.empty() ? source.side : path.sides.front();
	}
	return result;
}

namespace
{
bool is_guided_supply(const route_state_object &item)
{
	return item.kind == route_object_kind::powerup && !item.should_be_dead && item.position.valid &&
	       (item.id == POW_GUIDED_MISSILE_1 || item.id == POW_GUIDED_MISSILE_4);
}

int guided_supply_for_shot(const route_snapshot &snapshot, const route_query &query,
                           const route_search_result &search, int launch_room)
{
	if (launch_room < 0 || static_cast<size_t>(launch_room) >= search.nodes.size())
		return -1;
	int pickup = -1;
	double distance = 0;
	for (size_t slot = 0; slot < snapshot.state.objects.size(); ++slot) {
		const auto &item = snapshot.state.objects[slot];
		if (!is_guided_supply(item) ||
		    item.segment < 0 || static_cast<size_t>(item.segment) >= search.nodes.size() ||
		    !search.nodes[item.segment].reachable)
			continue;
		auto collected = initial_route_progress_state(snapshot, query);
		collected.current_segment = item.segment;
		collected.current_position = item.position;
		const auto follow_on = search_routes(snapshot, query, collected, false);
		if (!follow_on.nodes[launch_room].reachable)
			continue;
		const double travel = search.nodes[item.segment].distance + follow_on.nodes[launch_room].distance;
		if (pickup < 0 || travel < distance) {
			pickup = static_cast<int>(slot);
			distance = travel;
		}
	}
	return pickup;
}

void guide_to_ammunition(int pickup, level_metadata_route_step &step)
{
	const auto &item = Objects[pickup];
	step = {};
	step.kind = LEVEL_METADATA_ROUTE_POWERUP;
	step.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP;
	step.seg = step.path_terminal_segment = item.segnum;
	step.side = step.wall_num = step.trigger_num = step.trigger_type = step.key_index = -1;
	step.key_carrier_objnum = pickup;
	step.label_pos_valid = 1;
	step.label_pos[0] = item.pos.x;
	step.label_pos[1] = item.pos.y;
	step.label_pos[2] = item.pos.z;
	std::snprintf(step.label, sizeof(step.label), "Collect guided missiles");
}

bool find_guided_switch(const route_snapshot &snapshot, route_query query, level_metadata_route_step &step)
{
	const bool loaded = Players[Player_num].secondary_ammo[GUIDED_INDEX] > 0;
	if (!loaded && std::none_of(snapshot.state.objects.begin(), snapshot.state.objects.end(), is_guided_supply))
		return false;
	// A contact teleporter carries the player away before the next walking edge.
	// Require ordinary walking routes to the pickup and the firing position.
	for (size_t i = 0; i < snapshot.topology.walls.size(); ++i) {
		const auto &wall = snapshot.topology.walls[i];
		if (snapshot.state.walls[i].contact_destination != -1 && wall.segment >= 0 &&
		    static_cast<size_t>(wall.segment) < query.navigator.blocked_entry_sides.size() &&
		    wall.side >= 0 && wall.side < LEVEL_METADATA_MAX_SIDES)
			query.navigator.blocked_entry_sides[wall.segment] |= 1u << wall.side;
	}
	const auto search = search_routes(snapshot, query, false);
	if (!loaded && std::none_of(snapshot.state.objects.begin(), snapshot.state.objects.end(), [&](const auto &item) {
		    return is_guided_supply(item) && item.segment >= 0 &&
		           static_cast<size_t>(item.segment) < search.nodes.size() && search.nodes[item.segment].reachable;
	    }))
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
					if (!loaded) {
						const int pickup = guided_supply_for_shot(snapshot, query, search, shot.launch.segment);
						if (pickup < 0)
							continue;
						guide_to_ammunition(pickup, step);
						return true;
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

extern "C" int xl_route_transport_has_arrived(const level_metadata_scan_view *view, int segment, int side, int trigger)
{
	if (!view || !ConsoleObject)
		return 0;
	xl_trigger_state root{};
	const int pilot = Players[Player_num].objnum;
	if (!xl_wall_trigger_state(trigger, &root) || !root.operated || root.object != pilot ||
	    root.signature != ConsoleObject->signature)
		return 0;
	const auto action = xl_route_action_at(segment, side);
	xl_trigger_state travel{};
	if (action.kind != xl_route_action_kind::teleport || action.trigger != trigger ||
	    !xl_wall_trigger_state(action.transport_trigger, &travel) || !travel.operated ||
	    travel.object != pilot || travel.signature != ConsoleObject->signature ||
	    route_planner_segment_physically_reachable_view(view, segment))
		return 0;
	for (const auto &landing : action.landings)
		if (route_planner_segment_physically_reachable_view(view, landing.segment))
			return 1;
	return 0;
}

static route_query transport_query(const route_snapshot &snapshot, const level_metadata_scan_view &view)
{
	route_query query;
	query.progression.key_mask = snapshot.state.key_mask;
	const int pilot = Players[Player_num].objnum;
	query.navigator.radius = pilot >= 0 && pilot <= Highest_object_index ? Objects[pilot].size : view.navigator_radius;
	query.navigator.opens_hidden_doors_by_contact = true;
	query.navigator.traverses_open_locked_doors = true;
	auto &blocked_sides = query.navigator.blocked_entry_sides;
	blocked_sides.resize(snapshot.topology.segments.size());
	for (int segment = 0; segment < static_cast<int>(blocked_sides.size()); ++segment)
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side)
			if (xl_blocked_entry(pilot, segment, side))
				blocked_sides[segment] |= 1u << side;

	return query;
}

static void current_objective_step(int owner, level_metadata_route_step &step)
{
	const auto &object = Objects[owner];
	const bool boss = object.type == OBJ_ROBOT;
	step = {};
	step.kind = boss ? LEVEL_METADATA_ROUTE_BOSS : LEVEL_METADATA_ROUTE_REACTOR;
	step.activation_kind = boss ? LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS : LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR;
	step.seg = step.path_terminal_segment = object.segnum;
	step.side = step.wall_num = step.trigger_num = step.trigger_type = step.key_index = -1;
	step.key_carrier_objnum = owner;
	std::snprintf(step.label, sizeof(step.label), "%s", boss ? "Boss robot" : "Reactor");
}

extern "C" int xl_route_current_sector_objective(const level_metadata_scan_view *view, level_metadata_route_step *step)
{
	if (!view || !step || !ConsoleObject || !view->recurring_firing_windows || !view->recurring_door_shot)
		return 0;
	const int pilot = Players[Player_num].objnum;
	std::vector<int> windows(Num_walls);
	bool running = false;
	for (int root = 0; root < Num_triggers; ++root) {
		xl_trigger_state operated{};
		if (Triggers[root].type == 31 && xl_wall_trigger_state(root, &operated) && operated.operated &&
		    operated.object == pilot && operated.signature == ConsoleObject->signature &&
		    view->recurring_firing_windows(view->user, root, windows.data(), Num_walls))
			running = true;
	}
	if (!running)
		return 0;
	route_snapshot snapshot;
	if (!build_route_snapshot(*view, snapshot))
		return 0;
	auto query = transport_query(snapshot, *view);
	// Reach the firing station without counting a temporarily open door as
	// a safe crossing, or traversing an entrance that transports the pilot.
	for (const auto &wall : snapshot.topology.walls) {
		if (wall.segment < 0 || wall.segment >= Num_segments || wall.side < 0 || wall.side >= MAX_SIDES_PER_SEGMENT)
			continue;
		const int number = Segments[wall.segment].sides[wall.side].wall_num;
		if (number >= 0 && number < Num_walls &&
		    (windows[number] || snapshot.state.walls[number].contact_destination != -1))
			query.navigator.blocked_entry_sides[wall.segment] |= 1u << wall.side;
	}
	const auto search = search_routes(snapshot, query, false);
	for (const auto &opening : snapshot.state.object_removal_openings) {
		if (opening.action != route_trigger_kind::unlock_door || opening.countdown_seconds ||
		    opening.owner < 0 || opening.owner > Highest_object_index || opening.wall < 0 || opening.wall >= Num_walls)
			continue;
		const auto &robot = snapshot.state.objects[opening.owner];
		const auto &gate = snapshot.topology.walls[opening.wall];
		if (robot.kind != route_object_kind::robot || robot.boss || robot.companion || robot.should_be_dead ||
		    robot.segment < 0 || robot.segment >= Num_segments || !robot.position.valid ||
		    gate.segment < 0 || gate.segment >= Num_segments || gate.side < 0 || gate.side >= MAX_SIDES_PER_SEGMENT)
			continue;
		const int next = Segments[gate.segment].children[gate.side];
		if (next < 0 || next >= Num_segments || search.nodes[gate.segment].reachable == search.nodes[next].reachable)
			continue;
		for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
			const auto &door = snapshot.topology.segments[robot.segment].sides[side];
			if (door.wall < 0 || door.wall >= Num_walls || !windows[door.wall] || door.child < 0 ||
			    door.child >= Num_segments || !search.nodes[door.child].reachable ||
			    !view->recurring_door_shot(view->user, door.child, door.reverse_side, robot.segment,
			                               robot.position.value.data(), windows[door.wall]))
				continue;
			// Remove the sector's mandatory objective before chasing its
			// gate guards when its defeat cannot start the exit countdown.
			const int primary = xl_route_reachable_objective(snapshot, search);
			if (primary >= 0 && Objects[primary].type == OBJ_ROBOT && snapshot.state.required_objectives.size() > 1 &&
			    view->robot_removal_countdown_seconds && view->robot_removal_countdown_seconds(view->user, primary) <= 0) {
				current_objective_step(primary, *step);
				return 1;
			}
			*step = {};
			step->kind = LEVEL_METADATA_ROUTE_TRIGGER;
			step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_CHECK_ROBOT_FIRING_LANE;
			step->seg = robot.segment;
			step->side = side;
			step->wall_num = door.wall;
			step->trigger_num = step->key_index = -1;
			step->trigger_type = view->trigger_type_unlock_door;
			step->key_carrier_objnum = opening.owner;
			step->path_terminal_segment = door.child;
			step->opened_link_count = 1;
			step->opened_link_seg[0] = gate.segment;
			step->opened_link_side[0] = gate.side;
			step->opened_link_wall[0] = opening.wall;
			step->aim_pos_valid = step->label_pos_valid = 1;
			std::copy(robot.position.value.begin(), robot.position.value.end(), step->aim_pos);
			std::copy(robot.position.value.begin(), robot.position.value.end(), step->label_pos);
			std::snprintf(step->label, sizeof(step->label), "Fire on the marked robot when the doorway opens");
			return 1;
		}
	}
	return 0;
}

extern "C" int xl_route_open_passage_exit(const level_metadata_scan_view *view, level_metadata_route_step *step)
{
	if (!view || !step || !view->passage_crossing || !ConsoleObject || !xl_level_extensions_active() || (Game_mode & GM_MULTI))
		return 0;
	const int player = Players[Player_num].objnum;
	bool opened = false;
	for (int t = 0; t < Num_triggers && !opened; ++t) {
		const auto &action = Triggers[t];
		xl_trigger_state event{};
		if (action.type != TT_OPEN_WALL || !xl_wall_trigger_state(t, &event) || !event.operated ||
		    event.object != player || event.signature != ConsoleObject->signature)
			continue;
		for (int i = 0; i < action.num_links && i < MAX_WALLS_PER_LINK; ++i) {
			const int room = action.seg[i], side = action.side[i];
			if (room >= 0 && room < Num_segments && side >= 0 && side < MAX_SIDES_PER_SEGMENT &&
			    (WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG)) {
				opened = true;
				break;
			}
		}
	}
	if (!opened)
		return 0;
	route_snapshot snapshot;
	if (!build_route_snapshot(*view, snapshot) || snapshot.state.start_segment != ConsoleObject->segnum)
		return 0;
	route_query query;
	query.progression.key_mask = snapshot.state.key_mask;
	query.progression.can_activate_triggers = false;
	query.progression.can_destroy_blastable_walls = false;
	query.navigator.radius = ConsoleObject->size;
	query.navigator.opens_hidden_doors_by_contact = true;
	query.navigator.traverses_open_locked_doors = true;
	auto &blocked = query.navigator.blocked_entry_sides;
	blocked.resize(snapshot.topology.segments.size());
	for (int room = 0; room < Num_segments; ++room)
		for (int s = 0; s < MAX_SIDES_PER_SEGMENT; ++s) {
			const int w = Segments[room].sides[s].wall_num;
			if (xl_blocked_entry(player, room, s) ||
			    (w >= 0 && w < Num_walls && snapshot.state.walls[w].contact_destination != -1))
				blocked[room] |= 1u << s;
		}
	for (const auto &exit : discover_route_targets(snapshot).exits) {
		const int seg = exit.segment, side = exit.side;
		if (side < 0 || side >= MAX_SIDES_PER_SEGMENT || Segments[seg].children[side] < 0 ||
		    (blocked[seg] & (1u << side)) || !(WALL_IS_DOORWAY(&Segments[seg], side) & WID_FLY_FLAG))
			continue;
		const auto action = xl_route_action_at(seg, side);
		if (action.kind != xl_route_action_kind::exit)
			continue;
		int first_side = -1;
		route_position departure, landing;
		if (!find_live_passage_step(snapshot, query, *view, seg, first_side, departure, landing))
			continue;
		int before[3], after[3];
		const auto &center = snapshot.topology.segments[seg].center;
		if (!center.valid || !view->passage_crossing(seg, side, view->passage_radius, center.value.data(),
		                                             nullptr, before, after, 0))
			continue;
		*step = {};
		step->kind = LEVEL_METADATA_ROUTE_EXIT;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT;
		step->seg = step->path_terminal_segment = seg;
		step->side = side;
		step->wall_num = Segments[seg].sides[side].wall_num;
		step->trigger_num = action.trigger;
		step->trigger_type = TT_EXIT;
		step->key_carrier_objnum = step->key_index = -1;
		std::snprintf(step->label, sizeof(step->label), "Exit");
		return 1;
	}
	return 0;
}

extern "C" int xl_route_continuation_step_current(const level_metadata_scan_view *view,
                                                  int failed_start, int counted_prefix_finished,
                                                  level_metadata_route_step *step)
{
	if (!view || !step)
		return 0;
	route_snapshot snapshot;
	if (!build_route_snapshot(*view, snapshot))
		return 0;
	auto query = transport_query(snapshot, *view);
	const auto &blocked_sides = query.navigator.blocked_entry_sides;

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
	    !search.nodes[failed_start].reachable && find_guided_switch(snapshot, query, *step))
		return 1;
	if (landing_reachable && failed_start >= 0 && failed_start < Num_segments && !search.nodes[failed_start].reachable) {
		const int owner = xl_route_reachable_objective(snapshot, search);
		if (owner >= 0) {
			current_objective_step(owner, *step);
			return 1;
		}
	}
	return find_switch_for_required_key(snapshot, query, search, countdown_segment, targets, *step);
}

namespace {
std::vector<int> transport_approach;

bool active_transport_guard(const object &enemy)
{
	return enemy.type == OBJ_ROBOT && enemy.id < N_robot_types && enemy.segnum >= 0 &&
	       enemy.segnum < Num_segments && !Robot_info[enemy.id].companion &&
	       Robot_info[enemy.id].weapon_type >= 0 && enemy.shields > 0 &&
	       !(enemy.flags & (OF_SHOULD_BE_DEAD | OF_EXPLODING | OF_DESTROYED));
}
}

extern "C" void xl_route_prepare_transport_approach(const level_metadata_scan_view *view, int destination)
{
	transport_approach.clear();
	route_snapshot snapshot;
	if (!view || !ConsoleObject || destination < 0 || destination >= Num_segments ||
	    !build_route_snapshot(*view, snapshot) || snapshot.state.start_segment != ConsoleObject->segnum)
		return;
	route_query query;
	query.progression.key_mask = snapshot.state.key_mask;
	query.progression.can_activate_triggers = false;
	query.progression.can_destroy_blastable_walls = false;
	query.navigator.radius = ConsoleObject->size;
	query.navigator.traverses_open_locked_doors = true;
	const auto reach = search_routes(snapshot, query, false);
	const auto direct = build_route_path(reach, destination);
	if (!direct.reached || direct.segments.size() < 3)
		return;

	std::vector<int> guards;
	for (int slot = 0; slot <= Highest_object_index; ++slot)
		if (active_transport_guard(Objects[slot]))
			guards.push_back(slot);
	if (guards.empty())
		return;
	std::vector<std::vector<int>> visible(Num_segments);
	auto &cost = query.navigator.segment_entry_penalties;
	cost.resize(Num_segments);
	const int range = 120;
	for (int room : reach.visit_order) {
		vms_vector center;
		compute_segment_center(&center, &Segments[room]);
		int origin[] = {center.x, center.y, center.z};
		for (int slot : guards) {
			const object &enemy = Objects[slot];
			const fix distance = vm_vec_dist_quick(&center, &enemy.pos);
			if (distance > i2f(range))
				continue;
			int target[] = {enemy.pos.x, enemy.pos.y, enemy.pos.z};
			if (level_metadata_target_visible_from_position(room, origin, enemy.segnum, target)) {
				visible[room].push_back(slot);
				cost[room] += 4.0 * (range + 1 - f2fl(distance));
			}
		}
	}
	const auto alternate = build_route_path(search_routes(snapshot, query, false), destination);
	if (!alternate.reached || alternate.segments.size() > direct.segments.size() * 2)
		return;
	const auto exposure = [&](const std::vector<int> &rooms) {
		std::set<int> opponents;
		double total = 0;
		for (int room : rooms) {
			opponents.insert(visible[room].begin(), visible[room].end());
			total += cost[room];
		}
		return std::make_pair(opponents.size(), total);
	};
	const auto a = exposure(alternate.segments), d = exposure(direct.segments);
	if (a.first < d.first && a.second < d.second)
		transport_approach = alternate.segments;
}

extern "C" int xl_route_player_operated_trigger(int index, int require_shot)
{
	xl_trigger_state event{};
	return ConsoleObject && index >= 0 && index < Num_triggers &&
	       xl_wall_trigger_state(index, &event) && event.operated && !event.attached &&
	       event.object == Players[Player_num].objnum && event.signature == ConsoleObject->signature &&
	       (!require_shot || event.shot);
}

extern "C" int xl_route_next_transport_waypoint(int room)
{
	const auto here = std::find(transport_approach.begin(), transport_approach.end(), room);
	if (here == transport_approach.end() || here + 1 == transport_approach.end())
		return -1;
	return *(here + 1);
}
