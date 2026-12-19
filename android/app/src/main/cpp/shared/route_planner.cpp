#include <map>
#include "route_planner.h"
#include "route_planner_c.h"
#include "guidebot_route_decision.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <limits>
#include <memory>
#include <map>
#include <queue>
#include <set>
#include <unordered_map>

namespace dxx_route
{
namespace
{

route_planner_work_summary Work_summary;
bool Work_tracking_enabled = false;
constexpr double ROUTE_SWITCH_SHOT_DISTANCE_WEIGHT = 4.0;
constexpr double ROUTE_SWITCH_STEEP_COSINE = 0.25881904510252074;
constexpr double ROUTE_SWITCH_MIN_COSINE = 0.01;
constexpr int ROUTE_ENTRY_STATE_COUNT = LEVEL_METADATA_MAX_SIDES + 1;
constexpr int ROUTE_CANONICAL_ENTRY_STATE = LEVEL_METADATA_MAX_SIDES;

bool valid_segment(const route_snapshot &snapshot, int segment);
bool valid_wall(const route_snapshot &snapshot, int wall);

guidebot_route_objective_identity target_identity(const route_target &target)
{
	guidebot_route_objective_identity identity = {};

	switch (target.kind) {
		case route_target_kind::key:
			identity.kind = LEVEL_METADATA_ROUTE_KEY;
			break;
		case route_target_kind::reactor:
			identity.kind = LEVEL_METADATA_ROUTE_REACTOR;
			break;
		case route_target_kind::boss:
			identity.kind = LEVEL_METADATA_ROUTE_BOSS;
			break;
		case route_target_kind::exit:
			identity.kind = LEVEL_METADATA_ROUTE_EXIT;
			break;
	}
	identity.trigger = -1;
	identity.wall = -1;
	identity.object = target.object;
	identity.segment = target.segment;
	identity.side = target.side;
	return identity;
}

guidebot_route_objective_identity trigger_identity(
    const route_trigger_source &source)
{
	guidebot_route_objective_identity identity = {};

	identity.kind = LEVEL_METADATA_ROUTE_TRIGGER;
	identity.trigger = source.trigger;
	identity.wall = source.source_wall;
	identity.object = -1;
	identity.segment = source.source_segment;
	identity.side = source.source_side;
	return identity;
}

bool stable_identity_less(
    const guidebot_route_objective_identity &left,
    const guidebot_route_objective_identity &right)
{
	return guidebot_route_objective_identity_compare(&left, &right) < 0;
}

bool position_identity_less(
    int left_segment,
    const route_position &left,
    int right_segment,
    const route_position &right)
{
	if (left_segment != right_segment)
		return left_segment < right_segment;
	return left.value < right.value;
}

double point_distance(const route_position &left, const route_position &right)
{
	const double dx = (static_cast<double>(left.value[0]) - right.value[0]) /
	                  LEVEL_METADATA_FIX_SCALE;
	const double dy = (static_cast<double>(left.value[1]) - right.value[1]) /
	                  LEVEL_METADATA_FIX_SCALE;
	const double dz = (static_cast<double>(left.value[2]) - right.value[2]) /
	                  LEVEL_METADATA_FIX_SCALE;
	return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool positions_differ(
    const route_position &left,
    const route_position &right)
{
	return left.valid && right.valid && left.value != right.value;
}

bool side_normal(
    const route_snapshot &snapshot,
    int segment_number,
    int side_number,
    std::int64_t normal[3])
{
	static constexpr int side_vertices[LEVEL_METADATA_MAX_SIDES][4] = {
		{ 7, 6, 2, 3 }, { 0, 4, 7, 3 }, { 0, 1, 5, 4 }, { 2, 6, 5, 1 }, { 4, 5, 6, 7 }, { 3, 2, 1, 0 }
	};
	if (!valid_segment(snapshot, segment_number) || side_number < 0 ||
	    side_number >= LEVEL_METADATA_MAX_SIDES)
		return false;
	const auto &segment = snapshot.topology.segments[segment_number];
	const auto &first = segment.vertices[side_vertices[side_number][0]];
	const auto &second = segment.vertices[side_vertices[side_number][1]];
	const auto &third = segment.vertices[side_vertices[side_number][2]];
	const auto &fourth = segment.vertices[side_vertices[side_number][3]];
	if (!first.valid || !second.valid || !third.valid || !fourth.valid)
		return false;
	const auto calculate = [normal](
	                           const route_position &origin,
	                           const route_position &left,
	                           const route_position &right) {
		const std::int64_t a[3] = {
			static_cast<std::int64_t>(left.value[0]) - origin.value[0],
			static_cast<std::int64_t>(left.value[1]) - origin.value[1],
			static_cast<std::int64_t>(left.value[2]) - origin.value[2]
		};
		const std::int64_t b[3] = {
			static_cast<std::int64_t>(right.value[0]) - origin.value[0],
			static_cast<std::int64_t>(right.value[1]) - origin.value[1],
			static_cast<std::int64_t>(right.value[2]) - origin.value[2]
		};
		normal[0] = a[1] * b[2] - a[2] * b[1];
		normal[1] = a[2] * b[0] - a[0] * b[2];
		normal[2] = a[0] * b[1] - a[1] * b[0];
		return normal[0] != 0 || normal[1] != 0 || normal[2] != 0;
	};
	return calculate(first, second, third) ||
	       calculate(first, third, fourth);
}

route_position exit_activation_position(
    const route_snapshot &snapshot,
    const route_target &target)
{
	const auto &face = target.position;
	const auto &segment_center = snapshot.topology.segments[target.segment].center;
	if (!face.valid || !segment_center.valid)
		return segment_center.valid ? segment_center : face;
	std::int64_t normal[3] = {};
	if (!side_normal(snapshot, target.segment, target.side, normal))
		return segment_center;
	long double inward_dot = 0.0;
	long double length_squared = 0.0;
	for (int axis = 0; axis < 3; ++axis) {
		inward_dot += static_cast<long double>(normal[axis]) *
		              (segment_center.value[axis] - face.value[axis]);
		length_squared +=
		    static_cast<long double>(normal[axis]) * normal[axis];
	}
	if (inward_dot < 0.0)
		for (auto &coordinate : normal)
			coordinate = -coordinate;
	const long double length = std::sqrt(length_squared);
	if (length <= 0.0)
		return segment_center;
	route_position result = face;
	for (int axis = 0; axis < 3; ++axis) {
		const auto coordinate = static_cast<std::int64_t>(std::llround(
		    face.value[axis] + static_cast<long double>(normal[axis]) *
		                           (4 * LEVEL_METADATA_FIX_SCALE) / length));
		result.value[axis] = static_cast<int>(std::max<std::int64_t>(
		    std::numeric_limits<int>::min(),
		    std::min<std::int64_t>(coordinate, std::numeric_limits<int>::max())));
	}
	return result;
}

route_position crossing_aim_position(
    const route_snapshot &snapshot,
    const route_trigger_source &source,
    const route_position &activation_position)
{
	route_position result;
	if (!activation_position.valid ||
	    !valid_segment(snapshot, source.source_segment) ||
	    source.source_side < 0 ||
	    source.source_side >= LEVEL_METADATA_MAX_SIDES)
		return result;
	const auto &segment = snapshot.topology.segments[source.source_segment];
	const auto &side = segment.sides[source.source_side];
	if (valid_segment(snapshot, side.child)) {
		result = snapshot.topology.segments[side.child].center;
		if (positions_differ(result, activation_position))
			return result;
	}
	if (valid_wall(snapshot, source.source_wall)) {
		result = snapshot.topology.walls[source.source_wall].target;
		if (positions_differ(result, activation_position))
			return result;
	}
	std::int64_t normal[3] = {};
	if (!side_normal(
	        snapshot, source.source_segment, source.source_side, normal))
		return {};
	std::int64_t maximum = 0;
	for (const auto coordinate : normal)
		maximum = std::max(maximum, coordinate < 0 ? -coordinate : coordinate);
	const std::int64_t divisor =
	    std::max<std::int64_t>(1, maximum / (LEVEL_METADATA_FIX_SCALE * 10));
	result = activation_position;
	for (int axis = 0; axis < 3; ++axis) {
		const std::int64_t coordinate =
		    static_cast<std::int64_t>(result.value[axis]) +
		    normal[axis] / divisor;
		result.value[axis] = static_cast<int>(std::max<std::int64_t>(
		    std::numeric_limits<int>::min(),
		    std::min<std::int64_t>(coordinate, std::numeric_limits<int>::max())));
	}
	return result;
}

class route_heap
{
  public:
	route_heap(std::vector<route_search_node> &nodes, bool progress_cost)
	    : nodes_(nodes), positions_(nodes.size(), 0), progress_cost_(progress_cost)
	{
		heap_.push_back(-1);
	}

	bool empty() const
	{
		return heap_.size() == 1;
	}

	void push(int segment)
	{
		heap_.push_back(segment);
		positions_[segment] = static_cast<int>(heap_.size()) - 1;
		sift_up(positions_[segment]);
	}

	int pop()
	{
		const int result = heap_[1];
		positions_[result] = 0;
		if (heap_.size() == 2) {
			heap_.pop_back();
			return result;
		}
		heap_[1] = heap_.back();
		positions_[heap_[1]] = 1;
		heap_.pop_back();
		sift_down(1);
		return result;
	}

	void decrease(int segment)
	{
		if (positions_[segment] > 0)
			sift_up(positions_[segment]);
	}

	bool contains(int segment) const
	{
		return positions_[segment] > 0;
	}

  private:
	bool less(int left, int right) const
	{
		if (progress_cost_ &&
		    nodes_[left].progress_weight != nodes_[right].progress_weight)
			return nodes_[left].progress_weight < nodes_[right].progress_weight;
		if (nodes_[left].distance != nodes_[right].distance)
			return nodes_[left].distance < nodes_[right].distance;
		return left < right;
	}

	void swap(int left, int right)
	{
		const int value = heap_[left];
		heap_[left] = heap_[right];
		heap_[right] = value;
		positions_[heap_[left]] = left;
		positions_[heap_[right]] = right;
	}

	void sift_up(int index)
	{
		while (index > 1) {
			const int parent = index / 2;
			if (!less(heap_[index], heap_[parent]))
				break;
			swap(parent, index);
			index = parent;
		}
	}

	void sift_down(int index)
	{
		for (;;) {
			const int left = index * 2;
			const int right = left + 1;
			int smallest = index;
			if (left < static_cast<int>(heap_.size()) &&
			    less(heap_[left], heap_[smallest]))
				smallest = left;
			if (right < static_cast<int>(heap_.size()) &&
			    less(heap_[right], heap_[smallest]))
				smallest = right;
			if (smallest == index)
				break;
			swap(index, smallest);
			index = smallest;
		}
	}

	std::vector<route_search_node> &nodes_;
	std::vector<int> heap_;
	std::vector<int> positions_;
	bool progress_cost_;
};

bool valid_segment(const route_snapshot &snapshot, int segment)
{
	return segment >= 0 &&
	       segment < static_cast<int>(snapshot.topology.segments.size());
}

bool valid_wall(const route_snapshot &snapshot, int wall)
{
	return wall >= 0 && wall < static_cast<int>(snapshot.state.walls.size()) &&
	       wall < static_cast<int>(snapshot.topology.walls.size());
}

bool valid_trigger(const route_snapshot &snapshot, int trigger)
{
	return trigger >= 0 &&
	       trigger < static_cast<int>(snapshot.topology.triggers.size()) &&
	       trigger < static_cast<int>(snapshot.state.triggers.size());
}

void report_progress(
    const route_visibility_query &visibility,
    const char *stage,
    int completed,
    int total)
{
	if (visibility.progress)
		visibility.progress(
		    visibility.progress_user, stage, completed, total);
}

bool consume_analysis_work(const route_visibility_query &visibility,
                           unsigned long long work = 1)
{
	auto *budget = visibility.analysis_budget;
	if (!budget)
		return true;
	if (budget->cancelled && budget->cancelled(budget->cancel_user)) {
		budget->was_cancelled = true;
		return false;
	}
	if (budget->exhausted ||
	    (budget->work_limit &&
	     (budget->work_used >= budget->work_limit ||
	      work > budget->work_limit - budget->work_used))) {
		budget->exhausted = true;
		return false;
	}
	budget->work_used += work;
	return true;
}

bool state_flag(const std::vector<unsigned char> &values, int index)
{
	return index >= 0 && index < static_cast<int>(values.size()) &&
	       values[index] != 0;
}

struct trigger_wall_effect {
	route_wall_kind kind;
	bool locked;
	bool opened;
	bool clears_shot = false;
	bool clears_key = false;
	trigger_wall_effect(route_wall_kind k, bool l, bool o) : kind(k), locked(l), opened(o) {}
};

trigger_wall_effect apply_trigger_wall_actions(
    const route_topology_trigger &trigger, trigger_wall_effect effect, bool paired)
{
	// Exits terminate route progression; their links are not intermediate openers
	if (trigger.ends_level()) return effect;
	for (const auto action : trigger.actions) {
		if (paired && (action == route_trigger_kind::unlock_door || action == route_trigger_kind::lock_door))
			continue;
		switch (action) {
			case route_trigger_kind::open_door: effect.opened = true; break;
			case route_trigger_kind::close_door:
				effect.opened = false;
				effect.clears_shot = true;
				break;
			case route_trigger_kind::toggle_door:
				// Native wall_toggle opens closed doors and destroys blastable walls
				if (effect.kind == route_wall_kind::door) effect.opened = true;
				else if (effect.kind == route_wall_kind::blastable) effect.kind = route_wall_kind::open;
				break;
			case route_trigger_kind::illusion_off:
			case route_trigger_kind::open_wall: effect.kind = route_wall_kind::open; break;
			case route_trigger_kind::illusion_on:
			case route_trigger_kind::illusory_wall: effect.kind = route_wall_kind::illusion; break;
			case route_trigger_kind::unlock_door:
				// Native do_unlock_doors clears keys only on the linked face.
				effect.locked = false;
				effect.clears_key = true;
				break;
			case route_trigger_kind::lock_door:
				effect.locked = true;
				effect.clears_shot = true;
				break;
			case route_trigger_kind::close_wall:
				effect.kind = route_wall_kind::closed;
				effect.clears_shot = true;
				break;
			default: break;
		}
	}
	return effect;
}

bool trigger_effect_needed(
    const route_snapshot &snapshot,
    const route_progress_state &progress,
    int trigger)
{
	if (!valid_trigger(snapshot, trigger)) return false;
	const auto &actions = snapshot.topology.triggers[trigger];
	auto wall_needs_effect = [&](int wall, bool paired) {
		if (!valid_wall(snapshot, wall)) return false;
		const trigger_wall_effect before(route_progress_wall_kind(snapshot, progress, wall),
		                                 route_progress_wall_locked(snapshot, progress, wall), route_progress_wall_opened(snapshot, progress, wall));
		const auto after = apply_trigger_wall_actions(actions, before, paired);
		return before.kind != after.kind || before.locked != after.locked || before.opened != after.opened ||
		       (after.clears_key && route_progress_wall_key(snapshot, progress, wall) != route_key_requirement::none);
	};
	for (const auto &link : actions.links) {
		if (!valid_segment(snapshot, link.segment) || link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES)
			continue;
		const auto &side = snapshot.topology.segments[link.segment].sides[link.side];
		if (wall_needs_effect(side.wall, false)) return true;
		if (valid_segment(snapshot, side.child) && side.reverse_side >= 0 && side.reverse_side < LEVEL_METADATA_MAX_SIDES &&
		    wall_needs_effect(snapshot.topology.segments[side.child].sides[side.reverse_side].wall, true)) return true;
	}
	return false;
}

bool trigger_source_wall_valid(
    const route_snapshot &snapshot,
    const route_progress_state &progress,
    int wall,
    bool require_path_opener = true,
    bool require_exposed = true)
{
	if (!valid_wall(snapshot, wall))
		return false;
	const auto &topology = snapshot.topology.walls[wall];
	if (!topology.shootable_trigger) {
		if (!valid_segment(snapshot, topology.segment) || topology.side < 0 ||
		    topology.side >= LEVEL_METADATA_MAX_SIDES)
			return false;
		const auto &side =
		    snapshot.topology.segments[topology.segment].sides[topology.side];
		if (!valid_segment(snapshot, side.child))
			return false;
	}
	const int trigger = snapshot.state.walls[wall].trigger;
	return valid_trigger(snapshot, trigger) &&
	       !snapshot.state.triggers[trigger].disabled &&
	       (!require_path_opener || route_trigger_changes_navigation(
	                                    snapshot.topology.triggers[trigger])) &&
	       (!snapshot.topology.has_switch_reveal_pattern ||
	        trigger_effect_needed(snapshot, progress, trigger)) &&
	       !state_flag(progress.consumed_one_shot_triggers, trigger) &&
	       !state_flag(progress.fired_triggers, trigger) &&
	       (!require_exposed || !topology.shootable_trigger ||
	        route_progress_wall_kind(snapshot, progress, wall) !=
	            route_wall_kind::open);
}

bool trigger_source_fits_navigator(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_trigger_source &source)
{
	if (!valid_wall(snapshot, source.source_wall) ||
	    snapshot.topology.walls[source.source_wall].shootable_trigger)
		return true;
	if (!valid_segment(snapshot, source.source_segment) || source.source_side < 0 ||
	    source.source_side >= LEVEL_METADATA_MAX_SIDES)
		return false;
	const int clearance = snapshot.topology.segments[source.source_segment]
	                          .sides[source.source_side]
	                          .clearance_radius;
	return query.navigator.radius <= 0 || clearance <= 0 ||
	       clearance >= query.navigator.radius;
}

route_position weighted_position(
    const route_position &first,
    const route_position &second,
    int second_weight)
{
	route_position result;
	if (!first.valid || !second.valid)
		return result;
	const int total = 1 + second_weight;
	for (int coordinate = 0; coordinate < 3; ++coordinate)
		result.value[coordinate] = static_cast<int>(
		    (static_cast<long long>(first.value[coordinate]) +
		     static_cast<long long>(second.value[coordinate]) * second_weight) /
		    total);
	result.valid = true;
	return result;
}

bool source_visible_from_position(
    const route_snapshot &snapshot,
    const route_trigger_source &source,
    const route_visibility_query &visibility,
    int segment,
    const route_position &position)
{
	if (valid_wall(snapshot, source.source_wall) && visibility.conditional_shots &&
	    visibility.wall_conditionally_shootable) {
		if (!consume_analysis_work(visibility))
			return false;
		const int flags =
		    (visibility.control_center_destroyed ? LEVEL_METADATA_CONDITIONAL_SHOT_COUNTDOWN : 0) |
		    (visibility.allow_linked_door_shots ? LEVEL_METADATA_CONDITIONAL_SHOT_LINKED_DOOR : 0);
		return visibility.wall_conditionally_shootable(
		    visibility.user, segment, position, source.source_wall,
		    flags);
	}
	if (valid_wall(snapshot, source.source_wall) && visibility.wall_shootable) {
		if (!consume_analysis_work(visibility))
			return false;
		return visibility.wall_shootable(
		    visibility.user, segment, position, source.source_wall);
	}
	if (!visibility.target_visible || !consume_analysis_work(visibility))
		return false;
	return visibility.target_visible(
	    visibility.user, segment, position, source.source_segment,
	    source.source_position);
}

struct visibility_sample_key {
	unsigned int cache_namespace;
	int sample_kind;
	int segment;
	int target_wall;
	int target_segment;
	std::array<int, 3> target_position;

	bool operator==(const visibility_sample_key &other) const
	{
		return cache_namespace == other.cache_namespace &&
		       sample_kind == other.sample_kind && segment == other.segment &&
		       target_wall == other.target_wall &&
		       target_segment == other.target_segment &&
		       target_position == other.target_position;
	}
};

struct visibility_sample_key_hash {
	std::size_t operator()(const visibility_sample_key &key) const
	{
		std::size_t hash = key.cache_namespace;
		auto mix = [&hash](int value) {
			hash ^= static_cast<unsigned int>(value) + 0x9e3779b9u +
			        (hash << 6) + (hash >> 2);
		};
		mix(key.sample_kind);
		mix(key.segment);
		mix(key.target_wall);
		mix(key.target_segment);
		for (const int coordinate : key.target_position)
			mix(coordinate);
		return hash;
	}
};

struct visibility_sample_result {
	bool found = false;
	route_position position;
	double extra_distance = 0.0;
};

using visibility_sample_cache = std::unordered_map<
    visibility_sample_key, visibility_sample_result,
    visibility_sample_key_hash>;

visibility_sample_key make_visibility_sample_key(
    const route_snapshot &snapshot,
    const route_trigger_source &source,
    const route_visibility_query &visibility,
    int segment,
    int sample_kind)
{
	visibility_sample_key key = {};
	key.cache_namespace = visibility.sample_cache_namespace;
	key.sample_kind = sample_kind;
	key.segment = segment;
	key.target_wall =
	    valid_wall(snapshot, source.source_wall) &&
	            (visibility.wall_shootable || (visibility.conditional_shots && visibility.wall_conditionally_shootable))
	        ? source.source_wall
	        : -1;
	key.target_segment = key.target_wall >= 0 ? -1 : source.source_segment;
	key.target_position = key.target_wall >= 0
	                          ? std::array<int, 3>{ { 0, 0, 0 } }
	                          : source.source_position.value;
	return key;
}

bool find_cached_visibility_sample(
    const route_snapshot &snapshot,
    const route_trigger_source &source,
    const route_visibility_query &visibility,
    int segment,
    int sample_kind,
    route_position &position,
    double &extra_distance,
    bool &found)
{
	if (!visibility.sample_cache)
		return false;
	auto &cache = *static_cast<visibility_sample_cache *>(
	    visibility.sample_cache);
	const auto item = cache.find(make_visibility_sample_key(
	    snapshot, source, visibility, segment, sample_kind));
	if (item == cache.end())
		return false;
	found = item->second.found;
	position = item->second.position;
	extra_distance = item->second.extra_distance;
	return true;
}

void store_cached_visibility_sample(
    const route_snapshot &snapshot,
    const route_trigger_source &source,
    const route_visibility_query &visibility,
    int segment,
    int sample_kind,
    const route_position &position,
    double extra_distance,
    bool found)
{
	if (!visibility.sample_cache)
		return;
	auto &cache = *static_cast<visibility_sample_cache *>(
	    visibility.sample_cache);
	if (visibility.analysis_budget &&
	    visibility.analysis_budget->cache_entry_limit &&
	    cache.size() >= visibility.analysis_budget->cache_entry_limit)
		return;
	visibility_sample_result result;
	result.found = found;
	result.position = position;
	result.extra_distance = extra_distance;
	cache[make_visibility_sample_key(
	    snapshot, source, visibility, segment, sample_kind)] = result;
}

bool visible_source_center_position(
    const route_snapshot &snapshot,
    const route_progress_state &progress,
    const route_trigger_source &source,
    const route_visibility_query &visibility,
    int segment,
    route_position &position,
    double &extra_distance)
{
	if (!valid_segment(snapshot, segment))
		return false;
	const auto &topology_segment = snapshot.topology.segments[segment];
	if (segment == progress.current_segment && progress.current_position.valid &&
	    source_visible_from_position(
	        snapshot, source, visibility, segment, progress.current_position)) {
		position = progress.current_position;
		extra_distance = 0.0;
		return true;
	}
	bool found = false;
	if (find_cached_visibility_sample(
	        snapshot, source, visibility, segment, 0, position,
	        extra_distance, found))
		return found;
	if (!topology_segment.center.valid)
		return false;
	found = source_visible_from_position(
	    snapshot, source, visibility, segment, topology_segment.center);
	if (found) {
		position = topology_segment.center;
		extra_distance = 0.0;
	}
	store_cached_visibility_sample(
	    snapshot, source, visibility, segment, 0, position, extra_distance,
	    found);
	return found;
}

bool visible_source_detailed_position(
    const route_snapshot &snapshot,
    const route_trigger_source &source,
    const route_visibility_query &visibility,
    int segment,
    route_position &position,
    double &extra_distance, bool near_faces = false)
{
	static constexpr int sample_weights[] = { 1 };
	static constexpr int face_sample_weights[] = { 1, 3, 7, 15 };
	/* Each physical segment edge appears on two faces. Sample it once. */
	static constexpr int segment_edges[12][2] = {
		{ 7, 6 },
		{ 6, 2 },
		{ 2, 3 },
		{ 3, 7 },
		{ 0, 4 },
		{ 4, 7 },
		{ 3, 0 },
		{ 0, 1 },
		{ 1, 5 },
		{ 5, 4 },
		{ 6, 5 },
		{ 1, 2 },
	};
	if (!valid_segment(snapshot, segment))
		return false;
	const auto &topology_segment = snapshot.topology.segments[segment];
	bool found = false;
	if (find_cached_visibility_sample(
	        snapshot, source, visibility, segment, near_faces ? 2 : 1, position,
	        extra_distance, found))
		return found;
	double best_distance = std::numeric_limits<double>::infinity();
	auto consider = [&](const route_position &candidate) {
		if (!source_visible_from_position(
		        snapshot, source, visibility, segment, candidate))
			return;
		const double distance = point_distance(
		    topology_segment.center, candidate);
		if (found && distance >= best_distance)
			return;
		position = candidate;
		extra_distance = distance;
		best_distance = distance;
		found = true;
	};
	if (!topology_segment.center.valid)
		return false;
	for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
		const auto &side_center = topology_segment.sides[side].center;
		if (!side_center.valid)
			continue;
		for (const int weight : face_sample_weights) {
			if (!near_faces && weight > 3)
				break;
			const auto candidate = weighted_position(
			    topology_segment.center, side_center, weight);
			consider(candidate);
		}
	}
	for (const auto &vertex : topology_segment.vertices) {
		if (!vertex.valid)
			continue;
		for (const int weight : sample_weights) {
			const auto candidate = weighted_position(
			    topology_segment.center, vertex, weight);
			consider(candidate);
		}
	}
	for (const auto &edge : segment_edges) {
		const auto &first = topology_segment.vertices[edge[0]];
		const auto &second = topology_segment.vertices[edge[1]];
		if (!first.valid || !second.valid)
			continue;
		route_position midpoint;
		midpoint.valid = true;
		for (int coordinate = 0; coordinate < 3; ++coordinate)
			midpoint.value[coordinate] =
			    (first.value[coordinate] + second.value[coordinate]) / 2;
		for (const int weight : sample_weights) {
			const auto candidate = weighted_position(
			    topology_segment.center, midpoint, weight);
			consider(candidate);
		}
	}
	store_cached_visibility_sample(
	    snapshot, source, visibility, segment, near_faces ? 2 : 1, position, extra_distance,
	    found);
	return found;
}

bool visible_source_position(
    const route_snapshot &snapshot,
    const route_progress_state &progress,
    const route_trigger_source &source,
    const route_visibility_query &visibility,
    int segment,
    route_position &position,
    double &extra_distance)
{
	return visible_source_center_position(
	           snapshot, progress, source, visibility, segment, position,
	           extra_distance) ||
	       visible_source_detailed_position(
	           snapshot, source, visibility, segment, position,
	           extra_distance);
}

std::vector<route_trigger_source> discover_trigger_sources_internal(
    const route_snapshot &snapshot,
    const route_progress_state &progress,
    int segment,
    int side,
    bool include_in_progress,
    bool include_unexposed = false)
{
	std::vector<route_trigger_source> result;
	if (!valid_segment(snapshot, segment) || side < 0 ||
	    side >= LEVEL_METADATA_MAX_SIDES)
		return result;
	const auto &requested_side = snapshot.topology.segments[segment].sides[side];
	const int child = requested_side.child;
	if (!valid_segment(snapshot, child))
		return result;
	int target_segment = segment;
	int target_side = side;
	auto side_has_candidate = [&](int candidate_segment, int candidate_side) {
		if (!valid_segment(snapshot, candidate_segment) || candidate_side < 0 ||
		    candidate_side >= LEVEL_METADATA_MAX_SIDES)
			return false;
		for (const int wall : snapshot.topology.segments[candidate_segment]
		                          .sides[candidate_side]
		                          .opener_walls)
			if (trigger_source_wall_valid(
			        snapshot, progress, wall, true, !include_unexposed))
				return true;
		return false;
	};
	if (!side_has_candidate(target_segment, target_side)) {
		target_segment = child;
		target_side = requested_side.reverse_side;
		if (!side_has_candidate(target_segment, target_side))
			return result;
	}
	const auto &target =
	    snapshot.topology.segments[target_segment].sides[target_side];
	for (const int source_wall : target.opener_walls) {
		if (!trigger_source_wall_valid(
		        snapshot, progress, source_wall, true, !include_unexposed))
			continue;
		const int trigger = snapshot.state.walls[source_wall].trigger;
		if (!include_in_progress &&
		    state_flag(progress.trigger_in_progress, trigger))
			continue;
		const auto &source_topology = snapshot.topology.walls[source_wall];
		route_position source_position = source_topology.target;
		if (!source_position.valid &&
		    valid_segment(snapshot, source_topology.segment))
			source_position =
			    snapshot.topology.segments[source_topology.segment].center;
		if (!source_position.valid)
			continue;
		route_trigger_source source;
		source.target_segment = target_segment;
		source.target_side = target_side;
		source.target_wall = target.wall;
		source.source_wall = source_wall;
		source.source_segment = source_topology.segment;
		source.source_side = source_topology.side;
		source.trigger = trigger;
		source.trigger_actions = snapshot.topology.triggers[trigger].actions;
		source.source_position = source_position;
		result.push_back(source);
	}
	return result;
}

std::vector<route_trigger_source> discover_sources_for_trigger(
    const route_snapshot &snapshot,
    const route_progress_state &progress,
    int trigger,
    bool include_unexposed)
{
	std::vector<route_trigger_source> result;
	if (!valid_trigger(snapshot, trigger))
		return result;
	for (int wall = 0; wall < static_cast<int>(snapshot.topology.walls.size());
	     ++wall) {
		if (snapshot.state.walls[wall].trigger != trigger ||
		    !trigger_source_wall_valid(
		        snapshot, progress, wall, false, !include_unexposed))
			continue;
		const auto &source_topology = snapshot.topology.walls[wall];
		route_position source_position = source_topology.target;
		if (!source_position.valid && valid_segment(snapshot, source_topology.segment))
			source_position = snapshot.topology.segments[source_topology.segment].center;
		if (!source_position.valid)
			continue;
		route_trigger_source source;
		source.source_wall = wall;
		source.source_segment = source_topology.segment;
		source.source_side = source_topology.side;
		source.trigger = trigger;
		source.trigger_actions = snapshot.topology.triggers[trigger].actions;
		source.source_position = source_position;
		if (!snapshot.topology.triggers[trigger].links.empty()) {
			const auto &link = snapshot.topology.triggers[trigger].links.front();
			source.target_segment = link.segment;
			source.target_side = link.side;
			if (valid_segment(snapshot, link.segment) && link.side >= 0 &&
			    link.side < LEVEL_METADATA_MAX_SIDES)
				source.target_wall = snapshot.topology.segments[link.segment]
				                         .sides[link.side]
				                         .wall;
		}
		result.push_back(source);
	}
	return result;
}

bool trigger_targets_wall(
    const route_snapshot &snapshot,
    int trigger,
    int target_wall)
{
	if (!valid_trigger(snapshot, trigger) || !valid_wall(snapshot, target_wall))
		return false;
	for (const auto &link : snapshot.topology.triggers[trigger].links) {
		if (!valid_segment(snapshot, link.segment) || link.side < 0 ||
		    link.side >= LEVEL_METADATA_MAX_SIDES)
			continue;
		const auto &side = snapshot.topology.segments[link.segment].sides[link.side];
		if (side.wall == target_wall)
			return true;
		const auto &actions = snapshot.topology.triggers[trigger].actions;
		if (actions.size() == 1 && (actions[0] == route_trigger_kind::unlock_door ||
		                            actions[0] == route_trigger_kind::lock_door))
			continue;
		if (valid_segment(snapshot, side.child) && side.reverse_side >= 0 &&
		    side.reverse_side < LEVEL_METADATA_MAX_SIDES &&
		    snapshot.topology.segments[side.child]
		            .sides[side.reverse_side]
		            .wall == target_wall)
			return true;
	}
	return false;
}

int key_index(route_key_requirement key)
{
	switch (key) {
		case route_key_requirement::blue: return 0;
		case route_key_requirement::red: return 1;
		case route_key_requirement::gold: return 2;
		default: return -1;
	}
}

} // namespace

void reset_route_planner_work_summary()
{
	Work_summary = route_planner_work_summary{};
}

route_planner_work_summary get_route_planner_work_summary()
{
	return Work_summary;
}

void set_route_planner_work_tracking(bool enabled)
{
	Work_tracking_enabled = enabled;
}

route_progress_state initial_route_progress_state(
    const route_snapshot &snapshot,
    const route_query &query)
{
	route_progress_state result;
	result.current_segment = snapshot.state.start_segment;
	result.current_position = query.start.valid
	                              ? query.start
	                              : snapshot.state.start_position;
	result.key_mask = query.progression.key_mask;
	result.control_center_destroyed = snapshot.state.control_center_destroyed;
	result.fired_triggers.resize(snapshot.state.triggers.size());
	result.consumed_one_shot_triggers.resize(snapshot.state.triggers.size());
	result.trigger_in_progress.resize(snapshot.state.triggers.size());
	result.avoided_triggers.resize(snapshot.state.triggers.size());
	for (const auto &wall : snapshot.state.walls) {
		result.wall_kinds.push_back(wall.kind);
		result.wall_locked.push_back(wall.locked ? 1 : 0);
		result.wall_opened.push_back(wall.opened ? 1 : 0);
	}
	result.opened_hidden_walls.resize(snapshot.state.walls.size());
	result.destroyed_blastable_walls.resize(snapshot.state.walls.size());
	return result;
}

bool route_progress_acquire_key(
    route_progress_state &progress,
    route_key_requirement key)
{
	const int index = key_index(key);
	if (index < 0)
		return false;
	progress.key_mask |= 1 << index;
	return true;
}

bool route_progress_fire_trigger(route_progress_state &progress, int trigger)
{
	if (trigger < 0 || trigger >= static_cast<int>(progress.fired_triggers.size()))
		return false;
	progress.fired_triggers[trigger] = 1;
	return true;
}

static void apply_navigation_wall_actions(
    const route_snapshot &snapshot, route_progress_state &progress,
    const route_topology_trigger &actions, int trigger)
{
	std::vector<int> changed_walls;
	auto apply_wall = [&](int wall, bool paired) {
		if (!valid_wall(snapshot, wall)) return;
		const trigger_wall_effect before(progress.wall_kinds[wall], progress.wall_locked[wall] != 0, progress.wall_opened[wall] != 0);
		const auto after = apply_trigger_wall_actions(actions, before, paired);
		progress.wall_kinds[wall] = after.kind;
		progress.wall_locked[wall] = after.locked;
		const bool cleared_key = after.clears_key && route_progress_wall_key(snapshot, progress, wall) != route_key_requirement::none;
		if (cleared_key) {
			progress.cleared_wall_keys.resize(snapshot.state.walls.size());
			progress.cleared_wall_keys[wall] = 1;
		}
		progress.wall_opened[wall] = after.opened;
		if (after.clears_shot && wall < static_cast<int>(progress.opened_hidden_walls.size()))
			progress.opened_hidden_walls[wall] = 0;
		if ((cleared_key || before.kind != after.kind || before.locked != after.locked || before.opened != after.opened) &&
		    std::find(changed_walls.begin(), changed_walls.end(), wall) == changed_walls.end())
			changed_walls.push_back(wall);
	};
	for (const auto &link : actions.links) {
		if (!valid_segment(snapshot, link.segment) || link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES)
			continue;
		const auto &side = snapshot.topology.segments[link.segment].sides[link.side];
		apply_wall(side.wall, false);
		if (!valid_segment(snapshot, side.child) || side.reverse_side < 0 || side.reverse_side >= LEVEL_METADATA_MAX_SIDES)
			continue;
		apply_wall(snapshot.topology.segments[side.child].sides[side.reverse_side].wall, true);
	}
	/* A contrary transition rearms only the previously fired actions whose
	 * linked effect is needed again. This permits useful open/close cycles
	 * without making a trigger recursively available while routing to it. */
	for (int candidate = 0;
	     candidate < static_cast<int>(snapshot.topology.triggers.size());
	     ++candidate) {
		if (candidate == trigger ||
		    !state_flag(progress.fired_triggers, candidate) ||
		    !trigger_effect_needed(snapshot, progress, candidate))
			continue;
		if (std::any_of(
		        changed_walls.begin(), changed_walls.end(), [&](int wall) {
			        return snapshot.topology.walls[wall].shootable_trigger &&
			               trigger_targets_wall(snapshot, candidate, wall);
		        }))
			progress.fired_triggers[candidate] = 0;
	}
}

bool route_progress_apply_trigger(
    const route_snapshot &snapshot,
    route_progress_state &progress,
    int trigger)
{
	if (progress.fired_triggers.size() != snapshot.state.triggers.size())
		progress.fired_triggers.resize(snapshot.state.triggers.size());
	if (progress.consumed_one_shot_triggers.size() !=
	    snapshot.state.triggers.size())
		progress.consumed_one_shot_triggers.resize(
		    snapshot.state.triggers.size());
	if (progress.wall_kinds.size() != snapshot.state.walls.size() ||
	    progress.wall_locked.size() != snapshot.state.walls.size() ||
	    progress.wall_opened.size() != snapshot.state.walls.size()) {
		progress.wall_kinds.clear();
		progress.cleared_wall_keys.clear();
		progress.wall_locked.clear();
		progress.wall_opened.clear();
		for (const auto &wall : snapshot.state.walls) {
			progress.wall_kinds.push_back(wall.kind);
			progress.wall_locked.push_back(wall.locked ? 1 : 0);
			progress.wall_opened.push_back(wall.opened ? 1 : 0);
		}
	}
	if (!valid_trigger(snapshot, trigger) ||
	    snapshot.state.triggers[trigger].disabled ||
	    state_flag(progress.consumed_one_shot_triggers, trigger))
		return false;
	const auto &actions = snapshot.topology.triggers[trigger];
	if (!route_trigger_changes_navigation(actions))
		return route_progress_fire_trigger(progress, trigger);
	if (actions.master_navigation_children.empty()) {
		apply_navigation_wall_actions(snapshot, progress, actions, trigger);
	} else {
		for (const int child : actions.master_navigation_children) {
			if (!valid_trigger(snapshot, child) || snapshot.state.triggers[child].disabled ||
			    state_flag(progress.consumed_one_shot_triggers, child))
				return false;
		}
		for (const int child : actions.master_navigation_children)
			apply_navigation_wall_actions(snapshot, progress, snapshot.topology.triggers[child], trigger);
	}
	progress.fired_triggers[trigger] = 1;
	if (snapshot.topology.triggers[trigger].one_shot)
		progress.consumed_one_shot_triggers[trigger] = 1;
	return true;
}

void route_progress_traverse_path(
    const route_snapshot &snapshot,
    route_progress_state &progress,
    const route_path_result &path,
    bool complete_trigger_effects)
{
	for (std::size_t index = 0;
	     index < path.sides.size() && index < path.segments.size(); ++index) {
		const int segment = path.segments[index];
		const int side = path.sides[index];
		if (!valid_segment(snapshot, segment) || side < 0 ||
		    side >= LEVEL_METADATA_MAX_SIDES)
			continue;
		const int wall = snapshot.topology.segments[segment].sides[side].wall;
		if (!valid_wall(snapshot, wall) ||
		    snapshot.topology.walls[wall].shootable_trigger)
			continue;
		const int trigger = snapshot.state.walls[wall].trigger;
		if (!valid_trigger(snapshot, trigger) ||
		    snapshot.state.triggers[trigger].disabled)
			continue;
		if (snapshot.topology.triggers[trigger].timed_contact_opening)
			continue;
		if (complete_trigger_effects)
			route_progress_apply_trigger(snapshot, progress, trigger);
		else if (route_trigger_opens_path(
		             snapshot.topology.triggers[trigger]))
			route_progress_fire_trigger(progress, trigger);
	}
}

static void route_progress_destroy_control_center(const route_snapshot &snapshot, route_progress_state &progress)
{
	progress.control_center_destroyed = true;
	/* Reactor destruction opens linked doors on both faces. Record the
	 * predicted wall state as well as passage access so fly-through trigger
	 * prerequisites see the same opening as ordinary path searches */
	auto open_wall = [&](int wall) {
		if (!valid_wall(snapshot, wall))
			return;
		const auto kind = route_progress_wall_kind(snapshot, progress, wall);
		if (kind == route_wall_kind::door)
			progress.wall_opened[wall] = 1;
		else if (kind == route_wall_kind::blastable)
			progress.destroyed_blastable_walls[wall] = 1;
	};
	for (int segment = 0; segment < static_cast<int>(snapshot.topology.segments.size()); ++segment)
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			if (!snapshot.state.segments[segment].sides[side].control_center_link)
				continue;
			const auto &link = snapshot.topology.segments[segment].sides[side];
			open_wall(link.wall);
			if (valid_segment(snapshot, link.child) && link.reverse_side >= 0 &&
			    link.reverse_side < LEVEL_METADATA_MAX_SIDES)
				open_wall(snapshot.topology.segments[link.child].sides[link.reverse_side].wall);
		}
}

bool route_progress_open_hidden_wall(
    const route_snapshot &snapshot,
    route_progress_state &progress,
    int wall)
{
	if (wall < 0 || wall >= static_cast<int>(snapshot.topology.walls.size()) ||
	    wall >= static_cast<int>(progress.opened_hidden_walls.size()))
		return false;
	progress.opened_hidden_walls[wall] = 1;
	const auto &source = snapshot.topology.walls[wall];
	if (!valid_segment(snapshot, source.segment) || source.side < 0 ||
	    source.side >= LEVEL_METADATA_MAX_SIDES)
		return true;
	const auto &side = snapshot.topology.segments[source.segment].sides[source.side];
	if (!valid_segment(snapshot, side.child) || side.reverse_side < 0 ||
	    side.reverse_side >= LEVEL_METADATA_MAX_SIDES)
		return true;
	const int reverse_wall =
	    snapshot.topology.segments[side.child].sides[side.reverse_side].wall;
	if (reverse_wall >= 0 &&
	    reverse_wall < static_cast<int>(progress.opened_hidden_walls.size()))
		progress.opened_hidden_walls[reverse_wall] = 1;
	return true;
}

bool route_progress_destroy_blastable_wall(
    const route_snapshot &snapshot,
    route_progress_state &progress,
    int wall)
{
	if (!valid_wall(snapshot, wall) ||
	    wall >= static_cast<int>(progress.destroyed_blastable_walls.size()))
		return false;
	progress.destroyed_blastable_walls[wall] = 1;
	const auto &source = snapshot.topology.walls[wall];
	if (!valid_segment(snapshot, source.segment) || source.side < 0 ||
	    source.side >= LEVEL_METADATA_MAX_SIDES)
		return true;
	const auto &side = snapshot.topology.segments[source.segment].sides[source.side];
	if (!valid_segment(snapshot, side.child) || side.reverse_side < 0 ||
	    side.reverse_side >= LEVEL_METADATA_MAX_SIDES)
		return true;
	const int reverse_wall =
	    snapshot.topology.segments[side.child].sides[side.reverse_side].wall;
	if (reverse_wall >= 0 &&
	    reverse_wall < static_cast<int>(progress.destroyed_blastable_walls.size()))
		progress.destroyed_blastable_walls[reverse_wall] = 1;
	return true;
}

route_search_result search_routes(
    const route_snapshot &snapshot,
    const route_query &query,
    bool optimistic)
{
	return search_routes(
	    snapshot, query, initial_route_progress_state(snapshot, query), optimistic);
}

route_search_result search_routes(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    bool optimistic)
{
	route_search_options options;
	options.optimistic = optimistic;
	return search_routes(snapshot, query, progress, options);
}

route_search_result search_routes(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    const route_search_options &options)
{
	if (Work_tracking_enabled)
		++Work_summary.search_calls;
	route_search_result result;
	result.start_segment = progress.current_segment;
	const int count = static_cast<int>(snapshot.topology.segments.size());
	result.nodes.resize(count);
	result.state_nodes.resize(count * ROUTE_ENTRY_STATE_COUNT);
	result.best_state_by_segment.resize(count, -1);
	if (!valid_segment(snapshot, result.start_segment)) {
		result.problem = "route start segment is invalid";
		return result;
	}
	const auto &start_center = snapshot.topology.segments[result.start_segment].center;
	const route_position &start = progress.current_position;
	if (!start.valid || !start_center.valid) {
		result.problem = "route start position is invalid";
		return result;
	}
	const double infinity = std::numeric_limits<double>::infinity();
	const int max_progress = std::numeric_limits<int>::max();
	for (auto &node : result.nodes) {
		node.distance = infinity;
		node.progress_weight = max_progress;
	}
	for (auto &node : result.state_nodes) {
		node.distance = infinity;
		node.progress_weight = max_progress;
	}
	std::vector<unsigned char> closed(result.state_nodes.size(), 0);
	const int start_state =
	    result.start_segment * ROUTE_ENTRY_STATE_COUNT +
	    ROUTE_CANONICAL_ENTRY_STATE;
	auto &start_node = result.nodes[result.start_segment];
	start_node.reachable = true;
	start_node.distance = point_distance(start, start_center);
	start_node.progress_weight = 0;
	result.state_nodes[start_state] = start_node;
	result.best_state_by_segment[result.start_segment] = start_state;
	route_heap heap(result.state_nodes, options.prioritize_progress);
	heap.push(start_state);
	while (!heap.empty()) {
		const int current_state = heap.pop();
		const int current = current_state / ROUTE_ENTRY_STATE_COUNT;
		const int entry_side = current_state % ROUTE_ENTRY_STATE_COUNT;
		if (Work_tracking_enabled)
			++Work_summary.visited_segments;
		result.visit_order.push_back(current);
		closed[current_state] = 1;
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			if (Work_tracking_enabled)
				++Work_summary.considered_edges;
			const auto &current_topology =
			    snapshot.topology.segments[current];
			if (!query.navigator.prefers_continuous_motion && entry_side < LEVEL_METADATA_MAX_SIDES &&
			    !(current_topology.transit_exit_masks[entry_side] &
			      (1u << side)))
				continue;
			const auto &topology_side = current_topology.sides[side];
			const int child = topology_side.child;
			if (!valid_segment(snapshot, child))
				continue;
			const int clearance = topology_side.clearance_radius;
			int child_entry = ROUTE_CANONICAL_ENTRY_STATE;
			if (query.navigator.prefers_continuous_motion && topology_side.reverse_side >= 0 &&
			    topology_side.reverse_side < LEVEL_METADATA_MAX_SIDES)
				child_entry = topology_side.reverse_side;
			else if (query.navigator.radius > 0 && clearance > 0 &&
			         clearance < query.navigator.radius) {
				child_entry = topology_side.reverse_side;
				if (child_entry < 0 ||
				    child_entry >= LEVEL_METADATA_MAX_SIDES ||
				    snapshot.topology.segments[child]
				            .transit_exit_masks[child_entry] == 0)
					continue;
			}
			const int child_state =
			    child * ROUTE_ENTRY_STATE_COUNT + child_entry;
			if (closed[child_state])
				continue;
			const auto edge = evaluate_route_edge(
			    snapshot, query, progress, options.forbidden_missing_key,
			    current, side);
			if (Work_tracking_enabled)
				++Work_summary.evaluated_edges;
			if (edge.progress_cost == LEVEL_METADATA_ROUTE_EDGE_BLOCKED ||
			    (!options.optimistic &&
			     edge.progress_cost == LEVEL_METADATA_ROUTE_EDGE_PROGRESS))
				continue;
			const auto &current_center = current_topology.center;
			const auto &child_center = snapshot.topology.segments[child].center;
			if (!current_center.valid || !child_center.valid)
				continue;
			const double outgoing = point_distance(current_center, child_center);
			double distance = result.state_nodes[current_state].distance + outgoing;
			if (static_cast<std::size_t>(child) < query.navigator.segment_entry_penalties.size())
				distance += query.navigator.segment_entry_penalties[child];
			if (query.navigator.prefers_continuous_motion && entry_side < LEVEL_METADATA_MAX_SIDES) {
				const int previous = current_topology.sides[entry_side].child;
				if (valid_segment(snapshot, previous)) {
					const auto &previous_center = snapshot.topology.segments[previous].center;
					const double incoming = point_distance(previous_center, current_center);
					if (incoming > 0 && outgoing > 0) {
						const double span = point_distance(previous_center, child_center);
						const double cosine = (span * span - incoming * incoming - outgoing * outgoing) / (2 * incoming * outgoing);
						distance += 35.0 * (1.0 - std::clamp(cosine, -1.0, 1.0));
					}
				}
			}
			const int progress =
			    result.state_nodes[current_state].progress_weight +
			    (edge.progress_cost == LEVEL_METADATA_ROUTE_EDGE_PROGRESS ? 1 : 0);
			auto &node = result.state_nodes[child_state];
			if (options.prioritize_progress &&
			    progress > node.progress_weight)
				continue;
			if ((!options.prioritize_progress ||
			     progress == node.progress_weight) &&
			    distance >= node.distance)
				continue;
			node.reachable = true;
			node.distance = distance;
			node.progress_weight = progress;
			node.parent_segment = current_state;
			node.parent_side = side;
			node.incoming_edge = edge;
			auto &best = result.nodes[child];
			if (!best.reachable ||
			    (options.prioritize_progress &&
			     progress < best.progress_weight) ||
			    ((!options.prioritize_progress ||
			      progress == best.progress_weight) &&
			     distance < best.distance)) {
				best = node;
				best.parent_segment = current;
				result.best_state_by_segment[child] = child_state;
			}
			if (heap.contains(child_state))
				heap.decrease(child_state);
			else
				heap.push(child_state);
		}
	}
	return result;
}

route_path_result build_route_path(
    const route_search_result &search,
    int target_segment)
{
	route_path_result result;
	if (target_segment < 0 || target_segment >= static_cast<int>(search.nodes.size()) ||
	    !search.nodes[target_segment].reachable)
		return result;
	result.reached = true;
	result.distance = search.nodes[target_segment].distance;
	result.progress_weight = search.nodes[target_segment].progress_weight;
	std::vector<int> reverse_segments;
	std::vector<int> reverse_sides;
	std::vector<route_edge_decision> reverse_edges;
	int current_state =
	    target_segment < static_cast<int>(search.best_state_by_segment.size())
	        ? search.best_state_by_segment[target_segment]
	        : -1;
	for (; current_state >= 0 &&
	       current_state < static_cast<int>(search.state_nodes.size());
	     current_state = search.state_nodes[current_state].parent_segment) {
		const int current = current_state / ROUTE_ENTRY_STATE_COUNT;
		reverse_segments.push_back(current);
		if (current == search.start_segment)
			break;
		reverse_sides.push_back(search.state_nodes[current_state].parent_side);
		reverse_edges.push_back(
		    search.state_nodes[current_state].incoming_edge);
	}
	if (reverse_segments.empty() || reverse_segments.back() != search.start_segment) {
		result = route_path_result{};
		return result;
	}
	result.segments.assign(reverse_segments.rbegin(), reverse_segments.rend());
	result.sides.assign(reverse_sides.rbegin(), reverse_sides.rend());
	std::reverse(reverse_edges.begin(), reverse_edges.end());
	for (std::size_t index = 1; index < result.segments.size(); ++index) {
		const auto &edge = reverse_edges[index - 1];
		if (edge.progress_cost == LEVEL_METADATA_ROUTE_EDGE_PROGRESS) {
			result.has_obstruction = true;
			result.first_obstruction_segment = result.segments[index - 1];
			result.first_obstruction_side = result.sides[index - 1];
			result.first_obstruction = edge;
			break;
		}
	}
	return result;
}

route_target_selection select_route_target(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    const std::vector<route_target> &targets)
{
	route_target_selection result;
	const auto search = search_routes(snapshot, query, progress, true);
	if (!search.problem.empty())
		return result;
	double best_distance = std::numeric_limits<double>::infinity();
	int best_progress = std::numeric_limits<int>::max();
	for (int index = 0; index < static_cast<int>(targets.size()); ++index) {
		const auto &target = targets[index];
		if (!valid_segment(snapshot, target.segment) || !target.position.valid ||
		    !search.nodes[target.segment].reachable)
			continue;
		const auto &center = snapshot.topology.segments[target.segment].center;
		if (!center.valid)
			continue;
		const auto &node = search.nodes[target.segment];
		const double distance = node.distance +
		                        point_distance(center, target.position);
		const bool equal_cost =
		    node.progress_weight == best_progress && distance == best_distance;
		if (node.progress_weight > best_progress ||
		    (node.progress_weight == best_progress && distance > best_distance) ||
		    (equal_cost && result.selected_index >= 0 &&
		     !stable_identity_less(
		         target_identity(target),
		         target_identity(targets[result.selected_index]))))
			continue;
		best_progress = node.progress_weight;
		best_distance = distance;
		result.selected_index = index;
	}
	if (result.selected_index < 0)
		return result;
	result.found = true;
	result.distance = best_distance;
	result.progress_weight = best_progress;
	result.path = build_route_path(
	    search, targets[result.selected_index].segment);
	result.path.distance = best_distance;
	return result;
}

route_target_selection select_key_target(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    route_key_requirement key,
    const std::vector<route_target> &targets)
{
	route_target_selection result;
	const int index = key_index(key);
	if (index < 0 ||
	    ((progress.key_mask | progress.key_in_progress) & (1 << index)) != 0)
		return result;
	route_search_options options;
	options.optimistic = true;
	options.prioritize_progress = false;
	options.forbidden_missing_key = key;
	const auto search = search_routes(snapshot, query, progress, options);
	if (!search.problem.empty())
		return result;
	double best_distance = std::numeric_limits<double>::infinity();
	for (int target_index = 0;
	     target_index < static_cast<int>(targets.size()); ++target_index) {
		const auto &target = targets[target_index];
		if (!valid_segment(snapshot, target.segment) || !target.position.valid ||
		    !search.nodes[target.segment].reachable)
			continue;
		const auto &center = snapshot.topology.segments[target.segment].center;
		if (!center.valid)
			continue;
		const double distance = search.nodes[target.segment].distance +
		                        point_distance(center, target.position);
		if (distance > best_distance ||
		    (distance == best_distance && result.selected_index >= 0 &&
		     !stable_identity_less(
		         target_identity(target),
		         target_identity(targets[result.selected_index]))))
			continue;
		best_distance = distance;
		result.selected_index = target_index;
	}
	if (result.selected_index < 0)
		return result;
	result.found = true;
	result.distance = best_distance;
	result.progress_weight =
	    search.nodes[targets[result.selected_index].segment].progress_weight;
	result.path = build_route_path(
	    search, targets[result.selected_index].segment);
	result.path.distance = best_distance;
	return result;
}

int path_traversed_key_mask(
    const route_snapshot &snapshot, const route_progress_state &progress,
    const route_path_result &path)
{
	int mask = 0;
	for (std::size_t index = 0;
	     index < path.sides.size() && index < path.segments.size(); ++index) {
		const int segment = path.segments[index];
		const int side = path.sides[index];
		if (!valid_segment(snapshot, segment) || side < 0 ||
		    side >= LEVEL_METADATA_MAX_SIDES)
			continue;
		const int wall = snapshot.topology.segments[segment].sides[side].wall;
		if (!valid_wall(snapshot, wall))
			continue;
		const int key = key_index(route_progress_wall_key(snapshot, progress, wall));
		if (key >= 0)
			mask |= 1 << key;
	}
	return mask;
}

std::vector<route_trigger_source> discover_trigger_sources(
    const route_snapshot &snapshot,
    const route_progress_state &progress,
    int segment,
    int side)
{
	return discover_trigger_sources_internal(
	    snapshot, progress, segment, side, false);
}

struct switch_guidance_graph {
	std::vector<int> component_ids;
	int component_count = 0;
	std::vector<std::vector<int>> optimistic_edges;
	// Narrow triggered openings are potential shot paths only.
	std::vector<int> aperture_switches;
};

switch_guidance_graph build_switch_guidance_graph(
    const route_snapshot &snapshot,
    const route_query &query)
{
	switch_guidance_graph result;
	bool narrow_door = false;
	const int segment_count =
	    static_cast<int>(snapshot.topology.segments.size());
	result.component_ids.assign(segment_count, -1);
	result.optimistic_edges.resize(segment_count);
	std::vector<std::vector<int>> passable_edges(segment_count);
	std::vector<std::vector<int>> reverse_edges(segment_count);
	const auto initial_progress = initial_route_progress_state(snapshot, query);
	for (int segment = 0; segment < segment_count; ++segment) {
		if (!snapshot.topology.segments[segment].center.valid)
			continue;
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			const auto &topology_side =
			    snapshot.topology.segments[segment].sides[side];
			const int child = topology_side.child;
			if (!valid_segment(snapshot, child) ||
			    !snapshot.topology.segments[child].center.valid)
				continue;
			if (query.navigator.radius > 0 &&
			    topology_side.clearance_radius > 0 &&
			    topology_side.clearance_radius < query.navigator.radius) {
				if (valid_wall(snapshot, topology_side.wall) && snapshot.state.walls[topology_side.wall].kind == route_wall_kind::door)
					narrow_door = true;
				continue;
			}
			const auto edge = evaluate_route_edge(
			    snapshot, query, initial_progress, segment, side);
			if (edge.progress_cost == LEVEL_METADATA_ROUTE_EDGE_BLOCKED)
				continue;
			result.optimistic_edges[segment].push_back(child);
			if (edge.progress_cost != LEVEL_METADATA_ROUTE_EDGE_PASSABLE)
				continue;
			passable_edges[segment].push_back(child);
			reverse_edges[child].push_back(segment);
		}
	}
	// A spent switch disappears from the actionable opener list. Its
	// original link still locates the firing room for an open aperture.
	if (narrow_door && !snapshot.state.independent_objectives) {
		for (int source = 0; source < static_cast<int>(snapshot.state.walls.size()); ++source) {
			const int index = snapshot.state.walls[source].trigger;
			if (!valid_trigger(snapshot, index) || !valid_wall(snapshot, source))
				continue;
			const auto &trigger = snapshot.topology.triggers[index];
			if (trigger.links.size() != 1 || trigger.actions.size() != 1 ||
			    !trigger.has_action(route_trigger_kind::open_door))
				continue;
			const auto &link = trigger.links.front();
			if (!valid_segment(snapshot, link.segment) || link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const auto &first = snapshot.topology.segments[link.segment].sides[link.side];
			if (valid_segment(snapshot, first.child) && valid_wall(snapshot, first.wall) &&
			    snapshot.state.walls[first.wall].kind == route_wall_kind::door &&
			    first.clearance_radius > 0 && first.clearance_radius < query.navigator.radius)
				result.aperture_switches.push_back(source);
		}
	}
	std::vector<unsigned char> visited(segment_count, 0);
	std::vector<int> finish_order;
	finish_order.reserve(segment_count);
	std::vector<std::pair<int, std::size_t>> depth_first;
	for (int segment = 0; segment < segment_count; ++segment) {
		if (!visited[segment] &&
		    snapshot.topology.segments[segment].center.valid) {
			visited[segment] = 1;
			depth_first.push_back({ segment, 0 });
			while (!depth_first.empty()) {
				auto &entry = depth_first.back();
				if (entry.second < passable_edges[entry.first].size()) {
					const int child =
					    passable_edges[entry.first][entry.second++];
					if (!visited[child]) {
						visited[child] = 1;
						depth_first.push_back({ child, 0 });
					}
					continue;
				}
				finish_order.push_back(entry.first);
				depth_first.pop_back();
			}
		}
	}
	std::vector<int> component_stack;
	for (auto current = finish_order.rbegin(); current != finish_order.rend();
	     ++current) {
		if (result.component_ids[*current] >= 0)
			continue;
		result.component_ids[*current] = result.component_count;
		component_stack.push_back(*current);
		while (!component_stack.empty()) {
			const int segment = component_stack.back();
			component_stack.pop_back();
			for (const int child : reverse_edges[segment]) {
				if (result.component_ids[child] >= 0)
					continue;
				result.component_ids[child] = result.component_count;
				component_stack.push_back(child);
			}
		}
		++result.component_count;
	}
	return result;
}

// Reachability depends on the navigation state, not on the visibility test used for a shot.
static route_search_result search_trigger_approaches(
    const route_snapshot &snapshot, const route_query &query, const route_progress_state &progress,
    const route_visibility_query &visibility, bool allow_progress)
{
	if (consume_analysis_work(visibility, snapshot.topology.segments.size()))
		return search_routes(snapshot, query, progress, allow_progress);
	route_search_result unavailable;
	unavailable.problem = "switch approach search budget exhausted";
	return unavailable;
}

static route_trigger_path_selection select_trigger_firing_path_internal(
    const route_snapshot &snapshot,
    const route_search_result &search,
    const route_progress_state &progress,
    const std::vector<route_trigger_source> &sources,
    const route_visibility_query &visibility,
    const switch_guidance_graph *guidance_graph,
    bool allow_progress = false,
    bool include_remote_prerequisite_poses = false)
{
	route_trigger_path_selection result;
	if (!consume_analysis_work(visibility, 0))
		return result;
	route_trigger_path_selection keyed_result;
	double result_score = std::numeric_limits<double>::infinity();
	double result_shot_distance = std::numeric_limits<double>::infinity();
	double keyed_shot_distance = std::numeric_limits<double>::infinity();
	if (!search.problem.empty())
		return result;
	const int segments = static_cast<int>(search.visit_order.size());
	const int total = static_cast<int>(sources.size()) * segments * 2;
	report_progress(visibility, "route_visibility", 0, total);
	for (std::size_t source_index = 0; source_index < sources.size();
	     ++source_index) {
		const auto &source = sources[source_index];
		// Prefer the normal source approach before expanding prerequisite poses
		if (allow_progress && !include_remote_prerequisite_poses &&
		    valid_segment(snapshot, source.source_segment) &&
		    search.nodes[source.source_segment].reachable) {
			route_position local_position;
			double local_distance = 0.0;
			// A graph-reachable recess is not necessarily large enough to fire from
			if (!valid_wall(snapshot, source.source_wall) ||
			    !snapshot.topology.walls[source.source_wall].shootable_trigger ||
			    visible_source_position(snapshot, progress, source, visibility,
			                            source.source_segment, local_position, local_distance))
				continue;
		}
		const int source_base = static_cast<int>(source_index) * segments * 2;
		if (!trigger_source_wall_valid(
		        snapshot, progress, source.source_wall) ||
		    !valid_trigger(snapshot, source.trigger) ||
		    state_flag(progress.trigger_in_progress, source.trigger) ||
		    !source.source_position.valid) {
			report_progress(
			    visibility, "route_visibility", source_base + segments * 2,
			    total);
			continue;
		}
		route_trigger_path_selection candidate;
		double candidate_score = std::numeric_limits<double>::infinity();
		candidate.source = source;
		const bool shootable = valid_wall(snapshot, source.source_wall) &&
		                       snapshot.topology.walls[source.source_wall]
		                           .shootable_trigger;
		if (shootable) {
			auto record_guidance_candidate = [&](
			                                     int segment,
			                                     const route_position &terminal,
			                                     int quality, int incidence,
			                                     double utility,
			                                     double initial_start_utility) {
				for (auto &existing : candidate.guidance_candidates) {
					if (existing.segment != segment)
						continue;
					if (utility < existing.utility) {
						existing.position = terminal;
						existing.quality = quality;
						existing.incidence_cosine = incidence;
						existing.utility = utility;
					}
					if (initial_start_utility >= 0.0 &&
					    (existing.initial_start_utility < 0.0 ||
					     initial_start_utility <
					         existing.initial_start_utility))
						existing.initial_start_utility =
						    initial_start_utility;
					return;
				}
				route_trigger_path_selection::guidance_candidate guidance;
				guidance.segment = segment;
				guidance.position = terminal;
				guidance.quality = quality;
				guidance.incidence_cosine = incidence;
				guidance.utility = utility;
				guidance.initial_start_utility = initial_start_utility;
				candidate.guidance_candidates.push_back(guidance);
			};
			auto accept_position = [&](int segment, const route_position &terminal,
			                           double extra_distance,
			                           double initial_start_utility = -1.0) {
				auto path = build_route_path(search, segment);
				path.distance += extra_distance;
				int incidence = LEVEL_METADATA_SHOT_COSINE_ONE;
				if (visibility.wall_shot_incidence_cosine)
					incidence = std::max(
					    0,
					    std::min(
					        LEVEL_METADATA_SHOT_COSINE_ONE,
					        visibility.wall_shot_incidence_cosine(
					            visibility.user, terminal,
					            source.source_wall)));
				const double incidence_ratio =
				    static_cast<double>(incidence) /
				    LEVEL_METADATA_SHOT_COSINE_ONE;
				const double angle_multiplier =
				    incidence_ratio < ROUTE_SWITCH_STEEP_COSINE
				        ? ROUTE_SWITCH_STEEP_COSINE /
				              std::max(incidence_ratio, ROUTE_SWITCH_MIN_COSINE)
				        : 1.0;
				/* A remote line of fire may be technically valid while providing no
				 * useful switch guidance.  Weight shot length strongly enough that
				 * Guide-Bot leads the player near the switch.  Steep confirmed shots
				 * remain valid but lose to similarly useful square-on positions. */
				const double score =
				    path.distance +
				    point_distance(terminal, source.source_position) *
				        ROUTE_SWITCH_SHOT_DISTANCE_WEIGHT * angle_multiplier;
				const int quality = visibility.approximate_shots
				                        ? LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE
				                    : incidence_ratio < ROUTE_SWITCH_STEEP_COSINE
				                        ? LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP
				                        : LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
				record_guidance_candidate(
				    segment, terminal, quality, incidence,
				    point_distance(terminal, source.source_position) *
				        angle_multiplier,
				    initial_start_utility);
				if (candidate.found &&
				    (score > candidate_score ||
				     (score == candidate_score &&
				      !position_identity_less(
				          segment, terminal, candidate.terminal_segment,
				          candidate.terminal_position))))
					return;
				path.progress_weight = 0;
				path.terminal_segment = segment;
				path.terminal_position = terminal;
				candidate.path = std::move(path);
				candidate.terminal_segment = segment;
				candidate.terminal_position = terminal;
				candidate.switch_shot_incidence_cosine = incidence;
				candidate.switch_shot_quality = quality;
				candidate.found = true;
				candidate_score = score;
			};
			/* Retain one conservative approach point per initially disconnected
			 * region.  The topology partition is compiled once for the whole plan;
			 * each switch only needs a graph traversal to rank its regions. */
			if (guidance_graph && valid_segment(snapshot, source.source_segment)) {
				const int segment_count = static_cast<int>(
				    guidance_graph->component_ids.size());
				const double infinity =
				    std::numeric_limits<double>::infinity();
				std::vector<double> strategic_distance(
				    segment_count, infinity);
				using distance_entry = std::pair<double, int>;
				std::priority_queue<
				    distance_entry, std::vector<distance_entry>,
				    std::greater<distance_entry>>
				    queue;
				strategic_distance[source.source_segment] = point_distance(
				    source.source_position,
				    snapshot.topology.segments[source.source_segment].center);
				queue.push({
				    strategic_distance[source.source_segment],
				    source.source_segment,
				});
				while (!queue.empty()) {
					const auto entry = queue.top();
					queue.pop();
					const int current = entry.second;
					if (entry.first != strategic_distance[current])
						continue;
					for (const int next :
					     guidance_graph->optimistic_edges[current]) {
						const double distance = entry.first + point_distance(
						                                          snapshot.topology.segments[current].center,
						                                          snapshot.topology.segments[next].center);
						if (distance >= strategic_distance[next])
							continue;
						strategic_distance[next] = distance;
						queue.push({ distance, next });
					}
				}
				for (int component = 0;
				     component < guidance_graph->component_count; ++component) {
					int best_segment = -1;
					int best_incidence = LEVEL_METADATA_SHOT_COSINE_ONE;
					double best_utility =
					    std::numeric_limits<double>::infinity();
					for (int segment = 0; segment < segment_count; ++segment) {
						if (guidance_graph->component_ids[segment] != component ||
						    strategic_distance[segment] == infinity)
							continue;
						const auto &center =
						    snapshot.topology.segments[segment].center;
						if (!center.valid)
							continue;
						int incidence = LEVEL_METADATA_SHOT_COSINE_ONE;
						if (visibility.wall_shot_incidence_cosine)
							incidence = std::max(
							    0,
							    std::min(
							        LEVEL_METADATA_SHOT_COSINE_ONE,
							        visibility.wall_shot_incidence_cosine(
							            visibility.user, center,
							            source.source_wall)));
						const double incidence_ratio =
						    static_cast<double>(incidence) /
						    LEVEL_METADATA_SHOT_COSINE_ONE;
						const double angle_multiplier =
						    incidence_ratio >= ROUTE_SWITCH_STEEP_COSINE
						        ? 1.0
						        : ROUTE_SWITCH_STEEP_COSINE /
						              std::max(incidence_ratio, 0.01);
						const double utility =
						    strategic_distance[segment] +
						    point_distance(center, source.source_position) *
						        angle_multiplier * 0.001;
						if (utility < best_utility ||
						    (utility == best_utility && segment < best_segment)) {
							best_segment = segment;
							best_incidence = incidence;
							best_utility = utility;
						}
					}
					if (best_segment >= 0)
						record_guidance_candidate(
						    best_segment,
						    snapshot.topology.segments[best_segment].center,
						    LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE,
						    best_incidence, best_utility, best_utility);
				}
			}
			/* A nearer route can still be a needlessly difficult long shot.  When
			 * the player already owns a key, separately test the switch's own
			 * segment if reaching it uses that keyed door. */
			if (progress.key_mask && valid_segment(snapshot, source.source_segment) &&
			    search.nodes[source.source_segment].reachable) {
				auto path = build_route_path(search, source.source_segment);
				if (path_traversed_key_mask(snapshot, progress, path) & progress.key_mask) {
					double extra_distance = 0.0;
					route_position terminal;
					if (visible_source_position(
					        snapshot, progress, source, visibility,
					        source.source_segment, terminal, extra_distance)) {
						path.distance += extra_distance;
						const double shot_distance = point_distance(
						    terminal, source.source_position);
						if (!keyed_result.found ||
						    shot_distance < keyed_shot_distance ||
						    (shot_distance == keyed_shot_distance &&
						     (path.distance < keyed_result.path.distance ||
						      (path.distance == keyed_result.path.distance &&
						       stable_identity_less(
						           trigger_identity(source),
						           trigger_identity(keyed_result.source)))))) {
							path.progress_weight = 0;
							path.terminal_segment = source.source_segment;
							path.terminal_position = terminal;
							keyed_result.source = source;
							keyed_result.path = std::move(path);
							keyed_result.terminal_segment = source.source_segment;
							keyed_result.terminal_position = terminal;
							keyed_result.switch_shot_quality =
							    LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
							keyed_result.switch_shot_incidence_cosine =
							    visibility.wall_shot_incidence_cosine
							        ? std::max(
							              0,
							              std::min(
							                  LEVEL_METADATA_SHOT_COSINE_ONE,
							                  visibility.wall_shot_incidence_cosine(
							                      visibility.user, terminal,
							                      source.source_wall)))
							        : LEVEL_METADATA_SHOT_COSINE_ONE;
							if (keyed_result.switch_shot_incidence_cosine <
							    LEVEL_METADATA_SHOT_COSINE_ONE *
							        ROUTE_SWITCH_STEEP_COSINE)
								keyed_result.switch_shot_quality =
								    LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP;
							route_trigger_path_selection::guidance_candidate guidance;
							guidance.segment = source.source_segment;
							guidance.position = terminal;
							guidance.quality = keyed_result.switch_shot_quality;
							guidance.incidence_cosine =
							    keyed_result.switch_shot_incidence_cosine;
							guidance.utility = shot_distance;
							keyed_result.guidance_candidates = { guidance };
							keyed_result.found = true;
							keyed_shot_distance = shot_distance;
						}
					}
				}
			}
			/* Find the route-optimal center-line candidate first.  Once the path
			 * lower bound cannot improve the route, exact center visibility farther
			 * away is unnecessary. */
			for (int index = 0; index < segments; ++index) {
				const int segment = search.visit_order[index];
				double extra_distance = 0.0;
				route_position terminal;
				if (candidate.found &&
				    search.nodes[segment].distance > candidate_score)
					break;
				if (visible_source_center_position(
				        snapshot, progress, source, visibility, segment,
				        terminal, extra_distance))
					accept_position(segment, terminal, extra_distance);
				if ((index & 63) == 63)
					report_progress(
					    visibility, "route_visibility",
					    source_base + index + 1, total);
			}
			report_progress(
			    visibility, "route_visibility", source_base + segments,
			    total);

			/* Switch guidance is a different question from finding the shortest
			 * mission route.  Preselect the geometrically best cells across the
			 * whole reachable mine, then do the expensive exact face/edge sampling
			 * for only that bounded set.  This compiles useful alternate firing
			 * poses ahead of time even when their route distance cannot beat the
			 * canonical mission step. */
			struct detailed_guidance_candidate {
				int segment;
				double utility;
			};
			std::vector<detailed_guidance_candidate> detailed_guidance;
			detailed_guidance.reserve(segments);
			for (int index = 0; index < segments; ++index) {
				const int segment = search.visit_order[index];
				const auto &center = snapshot.topology.segments[segment].center;
				if (!center.valid)
					continue;
				int incidence = LEVEL_METADATA_SHOT_COSINE_ONE;
				if (visibility.wall_shot_incidence_cosine)
					incidence = std::max(
					    0,
					    std::min(
					        LEVEL_METADATA_SHOT_COSINE_ONE,
					        visibility.wall_shot_incidence_cosine(
					            visibility.user, center, source.source_wall)));
				const double incidence_ratio =
				    static_cast<double>(incidence) /
				    LEVEL_METADATA_SHOT_COSINE_ONE;
				const double angle_multiplier =
				    incidence_ratio >= ROUTE_SWITCH_STEEP_COSINE
				        ? 1.0
				        : ROUTE_SWITCH_STEEP_COSINE /
				              std::max(incidence_ratio, 0.01);
				detailed_guidance.push_back({
				    segment,
				    point_distance(center, source.source_position) *
				        angle_multiplier,
				});
			}
			std::sort(
			    detailed_guidance.begin(), detailed_guidance.end(),
			    [](const auto &left, const auto &right) {
				    if (left.utility != right.utility)
					    return left.utility < right.utility;
				    return left.segment < right.segment;
			    });
			if (detailed_guidance.size() > 8)
				detailed_guidance.resize(8);
			if (allow_progress && !include_remote_prerequisite_poses)
				// Prefer stable center poses when their approach still needs prerequisites
				detailed_guidance.clear();
			for (const auto &guidance : detailed_guidance) {
				double extra_distance = 0.0;
				route_position terminal;
				if (visible_source_detailed_position(
				        snapshot, source, visibility, guidance.segment,
				        terminal, extra_distance))
					accept_position(
					    guidance.segment, terminal, extra_distance);
			}
			for (int index = 0; !allow_progress && index < segments; ++index) {
				const int segment = search.visit_order[index];
				double extra_distance = 0.0;
				route_position terminal;
				if (candidate.found &&
				    search.nodes[segment].distance > candidate_score)
					break;
				if (visible_source_detailed_position(
				        snapshot, source, visibility, segment, terminal,
				        extra_distance))
					accept_position(segment, terminal, extra_distance);
				if ((index & 63) == 63)
					report_progress(
					    visibility, "route_visibility",
					    source_base + segments + index + 1, total);
			}
			report_progress(
			    visibility, "route_visibility", source_base + segments * 2,
			    total);
		} else if (
		    valid_segment(snapshot, source.source_segment) &&
		    search.nodes[source.source_segment].reachable) {
			candidate.path = build_route_path(
			    search, source.source_segment);
			candidate.path.distance += point_distance(
			    snapshot.topology.segments[source.source_segment].center,
			    source.source_position);
			candidate.terminal_segment = source.source_segment;
			candidate.terminal_position = source.source_position;
			candidate.path.terminal_segment = source.source_segment;
			candidate.path.terminal_position = source.source_position;
			candidate.found = true;
			candidate_score = candidate.path.distance;
		}
		if (!candidate.found ||
		    (result.found &&
		     (candidate_score > result_score ||
		      (candidate_score == result_score &&
		       !stable_identity_less(
		           trigger_identity(candidate.source),
		           trigger_identity(result.source))))))
			continue;
		result = std::move(candidate);
		result_score = candidate_score;
		result_shot_distance = point_distance(
		    result.terminal_position, result.source.source_position);
	}
	report_progress(visibility, "route_visibility", total, total);
	if (keyed_result.found &&
	    (keyed_shot_distance < result_shot_distance ||
	     (keyed_shot_distance == result_shot_distance &&
	      (!result.found || stable_identity_less(
	                            trigger_identity(keyed_result.source),
	                            trigger_identity(result.source))))))
		result = std::move(keyed_result);
	if (result.found && visibility.wall_shootable_without_transparency &&
	    valid_wall(snapshot, result.source.source_wall) &&
	    consume_analysis_work(visibility))
		result.uses_transparent_surface =
		    !visibility.wall_shootable_without_transparency(
		        visibility.user, result.terminal_segment,
		        result.terminal_position, result.source.source_wall);
	return result;
}

route_trigger_path_selection select_trigger_firing_path(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    const std::vector<route_trigger_source> &sources,
    const route_visibility_query &visibility)
{
	const auto search = search_trigger_approaches(snapshot, query, progress, visibility, false);
	return select_trigger_firing_path_internal(
	    snapshot, search, progress, sources, visibility, nullptr);
}

route_target_inventory discover_route_targets(const route_snapshot &snapshot)
{
	route_target_inventory result;
	for (const auto &wall : snapshot.state.walls) {
		const int key = key_index(wall.key);
		if (key >= 0)
			result.required_key_mask |= 1 << key;
	}
	for (std::size_t object_index = 0;
	     object_index < snapshot.state.objects.size(); ++object_index) {
		const auto &object = snapshot.state.objects[object_index];
		if (object.should_be_dead || !object.position.valid ||
		    !valid_segment(snapshot, object.segment))
			continue;
		if (object.kind == route_object_kind::powerup &&
		    object.key != route_key_requirement::none) {
			const int key = key_index(object.key);
			if (key >= 0 && key < 3 &&
			    result.keys[key].size() < LEVEL_METADATA_MAX_TARGETS) {
				route_target target;
				target.kind = route_target_kind::key;
				target.key = object.key;
				target.segment = object.segment;
				target.object = static_cast<int>(object_index);
				target.position = object.position;
				result.keys[key].push_back(target);
			}
		}
		if (object.contains_count > 0 &&
		    object.contains_key != route_key_requirement::none) {
			const int key = key_index(object.contains_key);
			if (key >= 0 && key < 3 &&
			    result.keys[key].size() < LEVEL_METADATA_MAX_TARGETS) {
				route_target target;
				target.kind = route_target_kind::key;
				target.key = object.contains_key;
				target.segment = object.segment;
				target.object = static_cast<int>(object_index);
				target.contained = true;
				target.position = object.position;
				result.keys[key].push_back(target);
			}
		}
		if (!result.reactor_found &&
		    object.kind == route_object_kind::control_center) {
			result.reactor_found = true;
			result.reactor.kind = route_target_kind::reactor;
			result.reactor.segment = object.segment;
			result.reactor.object = static_cast<int>(object_index);
			result.reactor.position = object.position;
		}
		if (object.kind == route_object_kind::robot &&
		    object.boss) {
			route_target boss;
			boss.kind = route_target_kind::boss;
			boss.segment = object.segment;
			boss.object = static_cast<int>(object_index);
			boss.position = object.position;
			result.bosses.push_back(boss);
		}
	}
	if (!result.reactor_found) {
		for (int segment = 0;
		     segment < static_cast<int>(snapshot.topology.segments.size());
		     ++segment) {
			const auto &candidate = snapshot.topology.segments[segment];
			if (!candidate.control_center || !candidate.center.valid)
				continue;
			result.reactor_found = true;
			result.reactor.kind = route_target_kind::reactor;
			result.reactor.segment = segment;
			result.reactor.position = candidate.center;
			break;
		}
	}
	for (int segment = 0;
	     segment < static_cast<int>(snapshot.topology.segments.size());
	     ++segment) {
		const auto &topology_segment = snapshot.topology.segments[segment];
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			const auto &topology_side = topology_segment.sides[side];
			const auto &state_side = snapshot.state.segments[segment].sides[side];
			bool route_exit = topology_side.child == -2;
			if (!route_exit && state_side.exit_trigger) {
				route_exit = true;
				const int wall = topology_side.wall;
				if (wall >= 0 && wall < static_cast<int>(snapshot.state.walls.size())) {
					const int trigger = snapshot.state.walls[wall].trigger;
					if (trigger >= 0 &&
					    trigger < static_cast<int>(snapshot.topology.triggers.size()) &&
					    snapshot.topology.triggers[trigger].has_action(route_trigger_kind::secret_exit) &&
					    !snapshot.topology.triggers[trigger].has_action(route_trigger_kind::exit))
						route_exit = false;
				}
			}
			if (!route_exit || result.exits.size() >= LEVEL_METADATA_MAX_TARGETS)
				continue;
			route_target target;
			target.kind = route_target_kind::exit;
			target.segment = segment;
			target.side = side;
			target.position = topology_side.center.valid
			                      ? topology_side.center
			                      : topology_segment.center;
			result.exits.push_back(target);
		}
	}
	return result;
}

// Upper bound for firing positions and exit retries. Ignore clearance,
// one-way travel and trigger order. A linked wall can always change. Defer a fixed
// keyed pair until an allowed pickup or carrier is in a reachable room.
std::vector<unsigned char> possible_firing_rooms(
    const route_snapshot &snapshot, const route_progress_state &progress,
    const route_target_inventory &targets, const route_visibility_query &visibility,
    int allowed_key_mask)
{
	const auto &rooms = snapshot.topology.segments;
	const auto &state = snapshot.state;
	if (!valid_segment(snapshot, progress.current_segment) || state.segments.size() != rooms.size() ||
	    !state.object_removal_openings.empty() || !state.counted_gate_openings.empty() ||
	    std::any_of(state.walls.begin(), state.walls.end(), [](const auto &wall) { return wall.contact_destination != -1; }) ||
	    !consume_analysis_work(visibility, rooms.size()))
		return {};
	std::vector<unsigned char> linked(state.walls.size());
	for (const auto &trigger : snapshot.topology.triggers)
		for (const auto &link : trigger.links) {
			if (!valid_segment(snapshot, link.segment) || link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const int wall = rooms[link.segment].sides[link.side].wall;
			if (valid_wall(snapshot, wall))
				linked[wall] = 1;
		}
	const auto fixed = [&](int segment, int side) {
		const auto &edge = rooms[segment].sides[side];
		const auto &current = state.segments[segment].sides[side];
		const int wall = edge.wall;
		const auto *view = visibility.native_recovery_view;
		return valid_wall(snapshot, wall) && !linked[wall] && edge.opener_walls.empty() &&
		       snapshot.topology.walls[wall].segment == segment && snapshot.topology.walls[wall].side == side &&
		       !current.flyable && !current.control_center_link && current.entry_rule != LEVEL_METADATA_ENTRY_KEYED &&
		       !(view && view->wall_is_opening && view->wall_is_opening(view->user, wall)) &&
		       !state.walls[wall].opened && !route_progress_wall_opened(snapshot, progress, wall) &&
		       !state_flag(progress.opened_hidden_walls, wall) &&
		       route_progress_wall_kind(snapshot, progress, wall) == state.walls[wall].kind &&
		       route_progress_wall_key(snapshot, progress, wall) == state.walls[wall].key;
	};
	std::vector<unsigned char> supplies(rooms.size()), reached(rooms.size());
	// The trial restricts new acquisitions only. Keep previously held keys.
	for (int key = 0; key < 3; ++key) {
		if (!(allowed_key_mask & (1 << key)))
			continue;
		for (const auto &source : targets.keys[key])
			if (valid_segment(snapshot, source.segment))
				supplies[source.segment] |= 1 << key;
	}
	std::array<std::vector<int>, 3> waiting;
	std::vector<int> queue;
	queue.reserve(rooms.size());
	std::size_t evaluated = 0;
	auto enqueue = [&](int room) {
		if (!reached[room]) {
			reached[room] = 1;
			queue.push_back(room);
		}
	};
	int keys = progress.key_mask;
	enqueue(progress.current_segment);
	for (std::size_t i = 0; i < queue.size(); ++i) {
		const int room = queue[i];
		for (int key = 0; key < 3; ++key)
			if ((supplies[room] & ~keys) & (1 << key)) {
				keys |= 1 << key;
				for (int child : waiting[key])
					enqueue(child);
			}
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			const auto &edge = rooms[room].sides[side];
			const int child = edge.child, reverse = edge.reverse_side;
			if (!valid_segment(snapshot, child) || reached[child])
				continue;
			++evaluated;
			if (reverse >= 0 && reverse < LEVEL_METADATA_MAX_SIDES &&
			    rooms[child].sides[reverse].child == room && rooms[child].sides[reverse].reverse_side == side &&
			    fixed(room, side) && fixed(child, reverse)) {
				const int back = rooms[child].sides[reverse].wall;
				const auto &a = state.walls[edge.wall], &b = state.walls[back];
				if (a.kind == route_wall_kind::closed && b.kind == route_wall_kind::closed &&
				    a.key == route_key_requirement::none && b.key == route_key_requirement::none)
					continue;
				if (a.kind == route_wall_kind::door && b.kind == route_wall_kind::door) {
					// A key grants access only on an unlocked face. Either face can open a shared door.
					if (state.independent_objectives && a.locked && b.locked &&
					    route_progress_wall_locked(snapshot, progress, edge.wall) &&
					    route_progress_wall_locked(snapshot, progress, back))
						continue;
					const int key = key_index(a.key);
					if (a.key == b.key && key >= 0 && !(keys & (1 << key))) {
						waiting[key].push_back(child);
						continue;
					}
				}
			}
			enqueue(child);
		}
	}
	if (Work_tracking_enabled) {
		++Work_summary.search_calls;
		Work_summary.visited_segments += queue.size();
		Work_summary.considered_edges += queue.size() * LEVEL_METADATA_MAX_SIDES;
		Work_summary.evaluated_edges += evaluated;
	}
	return reached;
}

// A linked door shot or a narrower hull can change an approach, but both
// still require an exit room within the optimistic movement graph.
bool exit_rooms_outside_key_graph(
    const route_snapshot &snapshot, const route_query &query, const route_visibility_query &visibility)
{
	if (!snapshot.state.independent_objectives || query.endpoint != route_endpoint_kind::end_of_level)
		return false;
	const auto targets = discover_route_targets(snapshot);
	if (targets.exits.empty())
		return false;
	const int pending = targets.required_key_mask & ~query.progression.key_mask;
	bool missing_key = false;
	for (int key = 0; key < 3; ++key)
		if ((pending & (1 << key)) && targets.keys[key].empty())
			missing_key = true;
	if (!missing_key && std::none_of(snapshot.state.walls.begin(), snapshot.state.walls.end(), [](const auto &wall) {
		    return wall.kind == route_wall_kind::door && wall.locked && key_index(wall.key) >= 0;
	    }))
		return false;
	const auto *budget = visibility.analysis_budget;
	if (budget && (budget->exhausted || budget->was_cancelled ||
	               (budget->work_limit && (budget->work_used >= budget->work_limit ||
	                                       snapshot.topology.segments.size() > budget->work_limit - budget->work_used))))
		return false;
	const auto rooms = possible_firing_rooms(snapshot, initial_route_progress_state(snapshot, query), targets, visibility);
	return !rooms.empty() && std::all_of(targets.exits.begin(), targets.exits.end(), [&](const auto &exit) {
		return valid_segment(snapshot, exit.segment) && !rooms[exit.segment];
	});
}

namespace
{

const char *dependency_key_name(int index)
{
	return index == 0 ? "blue" : index == 1 ? "red"
	                         : index == 2   ? "gold"
	                                        : "unknown";
}

const char *dependency_trigger_type_name(route_trigger_kind kind)
{
	switch (kind) {
		case route_trigger_kind::open_door: return "open_door";
		case route_trigger_kind::close_door: return "close_door";
		case route_trigger_kind::toggle_door: return "toggle_door";
		case route_trigger_kind::exit: return "exit";
		case route_trigger_kind::secret_exit: return "secret_exit";
		case route_trigger_kind::illusion_off: return "illusion_off";
		case route_trigger_kind::illusion_on: return "illusion_on";
		case route_trigger_kind::unlock_door: return "unlock_door";
		case route_trigger_kind::lock_door: return "lock_door";
		case route_trigger_kind::open_wall: return "open_wall";
		case route_trigger_kind::close_wall: return "close_wall";
		case route_trigger_kind::illusory_wall: return "illusory_wall";
		default: return "unknown";
	}
}

std::string dependency_trigger_type_name(const route_topology_trigger &trigger)
{
	std::string result;
	for (const auto action : trigger.actions) {
		if (!result.empty()) result += "+";
		result += dependency_trigger_type_name(action);
	}
	return result.empty() ? "unknown" : result;
}

struct dependency_state {
	route_progress_state progress;
	std::vector<route_semantic_step> steps;
	std::string problem;
	int failed_trigger = -1;
	int failed_key = -1;
	double pending_distance = 0.0;
	route_path_result pending_path;
	int partial_frontier_segment = -1;
	std::vector<unsigned char> hidden_door_in_progress;
	std::string note;
	bool unresolved_action = false;
	std::string unresolved_action_problem;
	bool unresolved_obstruction_valid = false;
	int unresolved_obstruction_segment = -1;
	int unresolved_obstruction_side = -1;
	route_edge_decision unresolved_obstruction;
	int guided_rounds = -1;
	bool guided_frontier_recovery = false;
	bool key_gate_recovery = false;
	bool timed_key_recovery = false;
};

struct unexplored_candidate {
	int component = -1;
	int component_size = 0;
	int target_segment = -1;
	double distance = std::numeric_limits<double>::infinity();
	bool direct = false;
};

struct unexplored_inventory {
	int component_count = 0;
	std::vector<unexplored_candidate> candidates;
};

unexplored_inventory discover_unexplored_candidates(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress)
{
	unexplored_inventory result;
	const int segment_count = static_cast<int>(snapshot.topology.segments.size());
	std::vector<int> component_ids(segment_count, -1);
	std::vector<int> queue;
	queue.reserve(segment_count);
	auto optimistic_progress = progress;
	optimistic_progress.control_center_destroyed = true;
	for (int segment = 0; segment < segment_count; ++segment) {
		if (component_ids[segment] >= 0 ||
		    snapshot.state.segments[segment].explored)
			continue;
		unexplored_candidate candidate;
		candidate.component = result.component_count;
		queue.clear();
		queue.push_back(segment);
		component_ids[segment] = result.component_count;
		for (std::size_t head = 0; head < queue.size(); ++head) {
			const int current = queue[head];
			candidate.component_size++;
			for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
				const int child =
				    snapshot.topology.segments[current].sides[side].child;
				if (!valid_segment(snapshot, child) ||
				    component_ids[child] >= 0 ||
				    snapshot.state.segments[child].explored)
					continue;
				const auto edge = evaluate_route_edge(
				    snapshot, query, optimistic_progress, current, side);
				if (edge.progress_cost == LEVEL_METADATA_ROUTE_EDGE_BLOCKED)
					continue;
				component_ids[child] = result.component_count;
				queue.push_back(child);
			}
		}
		result.candidates.push_back(candidate);
		result.component_count++;
	}
	if (result.component_count == 0)
		return result;
	const auto update_candidate = [&](int segment, double distance, bool direct) {
		const int component = component_ids[segment];
		if (component < 0)
			return;
		auto &candidate = result.candidates[component];
		if (candidate.target_segment >= 0 &&
		    (distance > candidate.distance ||
		     (distance == candidate.distance &&
		      segment >= candidate.target_segment)))
			return;
		candidate.target_segment = segment;
		candidate.distance = distance;
		candidate.direct = direct;
	};
	const auto direct = search_routes(snapshot, query, progress, false);
	if (direct.problem.empty())
		for (int segment = 0; segment < segment_count; ++segment)
			if (direct.nodes[segment].reachable)
				update_candidate(segment, direct.nodes[segment].distance, true);
	const auto optimistic = search_routes(
	    snapshot, query, optimistic_progress, true);
	if (optimistic.problem.empty())
		for (int segment = 0; segment < segment_count; ++segment) {
			const int component = component_ids[segment];
			if (component >= 0 &&
			    result.candidates[component].target_segment < 0 &&
			    optimistic.nodes[segment].reachable)
				update_candidate(
				    segment, optimistic.nodes[segment].distance, false);
		}
	result.candidates.erase(
	    std::remove_if(
	        result.candidates.begin(), result.candidates.end(),
	        [](const unexplored_candidate &candidate) {
		        return candidate.target_segment < 0;
	        }),
	    result.candidates.end());
	std::sort(
	    result.candidates.begin(), result.candidates.end(),
	    [](const unexplored_candidate &left,
	       const unexplored_candidate &right) {
		    if (left.component_size != right.component_size)
			    return left.component_size > right.component_size;
		    if (left.direct != right.direct)
			    return left.direct > right.direct;
		    if (left.distance != right.distance)
			    return left.distance < right.distance;
		    return left.target_segment < right.target_segment;
	    });
	return result;
}

bool is_authored_blastable_exit(const route_snapshot &snapshot, const route_target &exit)
{
	if (!valid_segment(snapshot, exit.segment) || exit.side < 0 || exit.side >= LEVEL_METADATA_MAX_SIDES)
		return false;
	const auto &face = snapshot.topology.segments[exit.segment].sides[exit.side];
	const auto &state = snapshot.state.segments[exit.segment].sides[exit.side];
	if (!state.exit_trigger || !state.control_center_link || !valid_wall(snapshot, face.wall) ||
	    !valid_segment(snapshot, face.child) || face.reverse_side < 0 || face.reverse_side >= LEVEL_METADATA_MAX_SIDES ||
	    snapshot.state.walls[face.wall].kind != route_wall_kind::blastable)
		return false;
	const auto &other = snapshot.topology.segments[face.child].sides[face.reverse_side];
	const int trigger = snapshot.state.walls[face.wall].trigger;
	return valid_wall(snapshot, other.wall) && snapshot.state.walls[other.wall].kind == route_wall_kind::blastable &&
	       valid_trigger(snapshot, trigger) && !snapshot.state.triggers[trigger].disabled &&
	       snapshot.topology.triggers[trigger].has_action(route_trigger_kind::exit);
}

static bool all_boss_rooms_isolated(const route_snapshot &snapshot, const route_target_inventory &targets)
{
	for (const auto &boss : targets.bosses) {
		if (!valid_segment(snapshot, boss.segment))
			return false;
		for (const auto &face : snapshot.topology.segments[boss.segment].sides)
			if (valid_segment(snapshot, face.child))
				return false;
	}
	return true;
}

bool isolated_classic_boss(const route_snapshot &snapshot, const route_target_inventory &targets, bool boss_replaces_reactor)
{
	if (snapshot.state.independent_objectives || snapshot.state.control_center_destroyed)
		return false;
	// A classic isolated boss can coexist with an ordinary player-operated exit.
	if (targets.bosses.empty() || (targets.reactor_found && targets.reactor.object >= 0 &&
	                               (!boss_replaces_reactor || std::count_if(snapshot.state.objects.begin(), snapshot.state.objects.end(),
	                                                                        [](const auto &obj) { return obj.kind == route_object_kind::control_center && !obj.should_be_dead; }) != 1)))
		return false;
	return all_boss_rooms_isolated(snapshot, targets);
}

static bool ordinary_grate_after_independent_reactor(const route_snapshot &snapshot,
                                                     const route_target_inventory &targets, const route_plan_result &prefix)
{
	if (!snapshot.state.independent_objectives || snapshot.state.control_center_destroyed ||
	    prefix.progress.control_center_destroyed || snapshot.state.required_objectives.size() < 2 || !targets.reactor_found || targets.bosses.empty() ||
	    !all_boss_rooms_isolated(snapshot, targets) || prefix.steps.size() < 2)
		return false;
	const auto &last = prefix.steps.back();
	const int core = targets.reactor.object;
	if (core < 0 || last.activation != route_activation_kind::destroy_reactor || last.key_carrier_object != core ||
	    std::find(snapshot.state.required_objectives.begin(), snapshot.state.required_objectives.end(), core) ==
	        snapshot.state.required_objectives.end())
		return false;
	for (const auto &opening : snapshot.state.object_removal_openings)
		if (opening.owner == core)
			return false;
	for (const int owner : snapshot.state.required_objectives)
		if (owner != core && std::none_of(targets.bosses.begin(), targets.bosses.end(),
		                                  [owner](const auto &boss) { return boss.object == owner; }))
			return false;
	return true;
}

// A door and its opener can each recur with current and optimistic
// launch lists. Keep only exact misses from this snapshot and budget.
struct rejected_guided_approaches {
	struct attempt {
		int wall = -1;
		std::vector<int> rooms;
	};
	std::array<attempt, 4> recent;
	std::size_t next = 0;
};

class dependency_planner
{
  public:
	dependency_planner(
	    const route_snapshot &snapshot,
	    const route_query &query,
	    const route_progress_state &progress,
	    const route_visibility_query &visibility,
	    const switch_guidance_graph &guidance,
	    bool allow_unresolved_triggers = false,
	    int semantic_key_mask = -1,
	    std::array<int, 3> semantic_key_order = { { 0, 2, 1 } },
	    bool transition_aware_paths = true,
	    bool expand_firing_search = false,
	    bool allow_robot_gate_access = false,
	    bool allow_counted_gate_access = false)
	    : snapshot_(snapshot), query_(query), visibility_(visibility),
	      targets_(discover_route_targets(snapshot)),
	      switch_guidance_graph_(guidance),
	      allow_unresolved_triggers_(allow_unresolved_triggers),
	      semantic_key_mask_(semantic_key_mask),
	      semantic_key_order_(semantic_key_order),
	      transition_aware_paths_(transition_aware_paths),
	      expand_firing_search_(expand_firing_search),
	      allow_guided_shots_(expand_firing_search && !allow_counted_gate_access),
	      allow_robot_gate_access_(allow_robot_gate_access),
	      allow_counted_gate_access_(allow_counted_gate_access)
	{
		state_.progress = progress;
		state_.progress.remote_door_shots = visibility.wall_shootable != nullptr;
		state_.progress.guided_back_doors = allow_guided_shots_ && visibility.wall_shootable &&
		                                    visibility.guided_route_nearby_interior && query.navigator.radius > 0;
		state_.progress.avoided_remote_walls.resize(snapshot.state.walls.size());
		if (semantic_key_mask_ >= 0)
			state_.progress.wall_state_authoritative = true;
		state_.hidden_door_in_progress.resize(snapshot.state.walls.size());
	}

	route_dependency_result resolve_trigger(int segment, int side)
	{
		route_dependency_result result;
		result.progress = state_.progress;
		const auto sources = discover_trigger_sources_internal(
		    snapshot_, state_.progress, segment, side, true, true);
		if (sources.empty())
			return result;
		result.attempted = true;
		result.resolved = fire_trigger(segment, side, 0);
		result.progress = state_.progress;
		result.steps = std::move(state_.steps);
		result.problem = std::move(state_.problem);
		result.failed_trigger = state_.failed_trigger;
		result.failed_key = state_.failed_key;
		result.pending_distance = state_.pending_distance;
		result.pending_path = std::move(state_.pending_path);
		return result;
	}

	// A one-way crossing can strand a perfectly good launch on the far
	// side of the ammunition. Rank supplies once from the launch room.
	// Only actual paths from the original start can earn these pickups.
	route_plan_result plan_with_launch_supply(const guided_missile_route &shot)
	{
		if (!initialize_route() || guided_rounds_remaining() != 0 ||
		    !consume_analysis_work(visibility_, snapshot_.state.objects.size() + 2 * snapshot_.topology.segments.size()))
			return {};
		const auto &objects = snapshot_.state.objects;
		auto from = state_.progress;
		from.current_segment = shot.launch.segment;
		from.current_position = snapshot_.topology.segments[from.current_segment].center;
		const auto near_launch = search_routes(snapshot_, query_, from, true);
		const auto start = search_routes(snapshot_, query_, state_.progress, false);
		int nearby = -1, available = -1, reachable = 0;
		for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
			const auto &item = objects[i];
			if (!guided_pickup_count(item))
				continue;
			const auto &at_goal = near_launch.nodes[item.segment];
			if (at_goal.reachable && (nearby < 0 || at_goal.distance < near_launch.nodes[objects[nearby].segment].distance))
				nearby = i;
			const auto &here = start.nodes[item.segment];
			if (!here.reachable)
				continue;
			++reachable;
			if (available < 0 || here.distance < start.nodes[objects[available].segment].distance)
				available = i;
		}
		// Several independent panels can exhaust a pack before we can
		// backtrack. Take at most two available pickups on this first side.
		const int pickup = reachable > 1 || nearby < 0 ? available : nearby;
		if (pickup < 0)
			return {};
		const auto &item = objects[pickup];
		allow_guided_shots_ = false;
		if (!move_to_target(item.segment, item.position, 0) || state_.unresolved_action ||
		    !record_guided_pickup(pickup))
			return {};
		if (reachable > 1 && consume_analysis_work(visibility_, snapshot_.topology.segments.size())) {
			const auto still = search_routes(snapshot_, query_, state_.progress, false);
			auto first = state_;
			if (!collect_guided_pickup(still))
				state_ = std::move(first);
		}
		allow_guided_shots_ = true;
		launch_hint_ = &shot;
		return plan_end_level();
	}

	route_plan_result plan_end_level(rejected_guided_approaches *rejected = nullptr, guided_missile_route *missing_launch = nullptr)
	{
		rejected_guided_ = rejected;
		missing_launch_ = missing_launch;
		if (state_.steps.empty() && !initialize_route())
			return finish_partial("route incomplete");
		if (!targets_.reactor_found)
			state_.note = targets_.exits.empty()
			                  ? "missing reactor"
			                  : "no reactor, exit exists";
		if (targets_.exits.empty()) {
			set_problem("missing exit");
			return finish_partial("route incomplete");
		}
		for (const int key : semantic_key_order_) {
			const int bit = 1 << key;
			if (semantic_key_mask_ < 0 ||
			    !(semantic_key_mask_ & bit) ||
			    targets_.keys[key].empty() ||
			    (state_.progress.key_mask & bit) != 0)
				continue;
			const auto before_key = state_;
			const bool acquired = acquire_key(key, 0);
			if (!acquired) {
				state_ = before_key;
			}
		}
		bool progressed = false;
		if (!progress_primary_or_alternate_exit(progressed))
			return finish_partial("route incomplete");
		if (!state_.steps.empty() && state_.steps.back().kind == route_semantic_step_kind::exit)
			return make_plan_result(route_plan_status::ok);
		const auto before_exit = state_;
		auto remaining_exits = targets_.exits;
		route_plan_result first_partial;
		bool have_partial = false;
		while (!remaining_exits.empty()) {
			state_ = before_exit;
			const auto selected = select_route_target(
			    snapshot_, query_, state_.progress, remaining_exits);
			if (!selected.found)
				break;
			auto result = plan_exit_target(remaining_exits[selected.selected_index]);
			if (result.status == route_plan_status::ok)
				return result;
			if (!have_partial) {
				first_partial = std::move(result);
				have_partial = true;
			}
			/* A nearby exit portal can be permanently sealed. Try the remaining
			 * authored exits before discarding a usable primary-objective route */
			remaining_exits.erase(remaining_exits.begin() + selected.selected_index);
			if (visibility_.analysis_budget && visibility_.analysis_budget->exhausted)
				break;
		}
		state_ = before_exit;
		if (try_contact_exit())
			return make_plan_result(route_plan_status::ok);
		if (have_partial)
			return first_partial;
		state_ = before_exit;
		set_problem("exit unreachable");
		return finish_partial("route incomplete");
	}

	void continue_calculated_prefix(const route_plan_result &prefix)
	{
		state_.steps = prefix.steps;
		state_.progress = prefix.progress;
		state_.progress.current_segment = prefix.steps.back().segment;
		state_.progress.current_position = prefix.steps.back().activation_position;
		state_.progress.wall_state_authoritative = true;
		state_.progress.key_in_progress = 0;
		state_.progress.avoided_key_mask = 0;
		std::fill(state_.progress.trigger_in_progress.begin(), state_.progress.trigger_in_progress.end(), 0);
		std::fill(state_.progress.avoided_triggers.begin(), state_.progress.avoided_triggers.end(), 0);
		std::fill(state_.progress.avoided_remote_walls.begin(), state_.progress.avoided_remote_walls.end(), 0);
	}

	bool crosses_transport(const route_path_result &path) const
	{
		for (std::size_t i = 0; i < path.sides.size(); ++i) {
			const int wall = snapshot_.topology.segments[path.segments[i]].sides[path.sides[i]].wall;
			if (valid_wall(snapshot_, wall) && snapshot_.state.walls[wall].contact_destination != -1)
				return true;
		}
		return false;
	}

	bool try_timed_boss_exit_after_master_contact()
	{
		if (visibility_.normal_player_speed <= 0)
			return false;
		const auto landing = state_;
		for (int key = 0; key < 3; ++key) {
			const int bit = 1 << key;
			if (!(semantic_key_mask_ & bit) || (state_.progress.key_mask & bit))
				continue;
			const auto before = state_;
			const bool has_approach = std::any_of(targets_.keys[key].begin(), targets_.keys[key].end(), [&](const auto &target) {
				return path_to_position(target.segment, target.position, false, false).reached;
			});
			if (has_approach && !acquire_key(key, 0))
				state_ = before;
		}
		const auto keys = state_;
		for (const auto &opening : snapshot_.state.object_removal_openings) {
			if (opening.action != route_trigger_kind::open_door || opening.countdown_seconds <= 0 || opening.owner < 0 ||
			    static_cast<std::size_t>(opening.owner) >= snapshot_.state.objects.size())
				continue;
			const auto &actor = snapshot_.state.objects[opening.owner];
			if (actor.kind != route_object_kind::robot || !actor.boss || actor.should_be_dead || !actor.position.valid)
				continue;
			state_ = keys;
			if (!path_to_position(actor.segment, actor.position, false, false).reached ||
			    !move_to_target(actor.segment, actor.position, 0))
				continue;
			route_target boss;
			boss.kind = route_target_kind::boss;
			boss.segment = actor.segment;
			boss.position = actor.position;
			boss.object = opening.owner;
			if (!append_target_step(route_semantic_step_kind::boss, boss, "Boss robot"))
				continue;
			for (const auto &effect : snapshot_.state.object_removal_openings) {
				if (effect.owner != opening.owner || effect.action != route_trigger_kind::open_door || !valid_wall(snapshot_, effect.wall))
					continue;
				apply_object_opening(effect);
				const auto &wall = snapshot_.topology.walls[effect.wall];
				auto &links = state_.steps.back().opened_links;
				if (links.size() < LEVEL_METADATA_MAX_ROUTE_LINKS)
					links.push_back({ wall.segment, wall.side, effect.wall });
			}
			const auto opened = state_;
			// This is an initial feasibility check for the authored clock. An
			// actual run also needs time for acceleration, turns and controls.
			const double distance_budget = static_cast<double>(visibility_.normal_player_speed) * opening.countdown_seconds / 65536.0;
			for (const auto &exit : targets_.exits) {
				state_ = opened;
				const auto position = exit_activation_position(snapshot_, exit);
				const auto escape = path_to_position(exit.segment, position, false, false);
				if (escape.reached && escape.distance < distance_budget && prepare_exit_access(exit) &&
				    move_to_target(exit.segment, position, 0) && !state_.unresolved_action &&
				    append_target_step(route_semantic_step_kind::exit, exit, "Exit"))
					return true;
			}
		}
		state_ = landing;
		return false;
	}

	// Follow the entrance's first blocked edge to its controlling switches.
	// Reuse both reachability trees until an action changes the world.
	bool open_transport_gate(int entrance, const route_search_result &physical, const route_search_result &possible)
	{
		std::vector<int> goals{ entrance };
		auto enqueue = [&](int target) {
			if (std::find(goals.begin(), goals.end(), target) == goals.end())
				goals.push_back(target);
		};
		for (std::size_t index = 0; index < goals.size() && consume_analysis_work(visibility_); ++index) {
			const auto path = build_route_path(possible, goals[index]);
			if (!path.has_obstruction || path.first_obstruction.blocker != route_edge_blocker::trigger)
				continue;
			const int room = path.first_obstruction_segment, side = path.first_obstruction_side;
			if (open_reachable_gate(room, side, physical, false, &possible))
				return true;
			for (const auto &source : discover_trigger_sources(snapshot_, state_.progress, room, side)) {
				const int target = source.source_segment;
				if (!valid_segment(snapshot_, target) || physical.nodes[target].reachable)
					continue;
				if (possible.nodes[target].reachable) {
					enqueue(target);
					continue;
				}
				// A recessed switch can be shot through an opened shutter
				// even when the ship cannot fit into the recess.
				if (!valid_wall(snapshot_, source.source_wall) || !snapshot_.topology.walls[source.source_wall].shootable_trigger)
					continue;
				for (const auto &face : snapshot_.topology.segments[target].sides) {
					const int neighbor = face.child;
					if (!valid_segment(snapshot_, neighbor) || !possible.nodes[neighbor].reachable ||
					    !valid_wall(snapshot_, face.wall) || route_progress_wall_kind(snapshot_, state_.progress, face.wall) != route_wall_kind::closed)
						continue;
					if (!physical.nodes[neighbor].reachable)
						enqueue(neighbor);
					else if (face.reverse_side >= 0 && face.reverse_side < LEVEL_METADATA_MAX_SIDES &&
					         open_reachable_gate(neighbor, face.reverse_side, physical, false, &possible))
						return true;
				}
			}
		}
		return false;
	}

	bool prepare_transport_gates(int entrance, int destination)
	{
		auto landed = state_.progress;
		landed.current_segment = destination;
		landed.current_position = snapshot_.topology.segments[destination].center;
		const auto next = search_trigger_approaches(snapshot_, query_, landed, visibility_, false);
		if (!next.problem.empty() || std::none_of(targets_.exits.begin(), targets_.exits.end(), [&](const auto &exit) {
			    return valid_segment(snapshot_, exit.segment) && next.nodes[exit.segment].reachable;
		    }))
			return false;
		auto nav = query_;
		nav.navigator.opens_hidden_doors_by_contact = true;
		nav.navigator.traverses_open_locked_doors = true;
		for (std::size_t gate = 0; gate <= snapshot_.topology.triggers.size(); ++gate) {
			const auto physical = search_trigger_approaches(snapshot_, nav, state_.progress, visibility_, false);
			if (!physical.problem.empty())
				return false;
			if (physical.nodes[entrance].reachable)
				return true;
			const auto possible = search_trigger_approaches(snapshot_, nav, state_.progress, visibility_, true);
			if (!possible.problem.empty() || !open_transport_gate(entrance, physical, possible))
				return false;
		}
		return false;
	}

	bool try_contact_exit(bool include_primary = false, bool allow_entrance_gate = false, bool timed_entrance = false)
	{
		if (state_.unresolved_action || (visibility_.analysis_budget && visibility_.analysis_budget->exhausted) ||
		    std::none_of(snapshot_.state.walls.begin(), snapshot_.state.walls.end(),
		                 [](const route_state_wall &wall) { return wall.contact_destination >= 0; }) ||
		    std::any_of(state_.steps.begin(), state_.steps.end(), [&](const auto &step) { return crosses_transport(step.path); }))
			return false;
		const auto origin = state_;
		const auto crosses_transport_since = [&](std::size_t first_step) {
			return crosses_transport(state_.pending_path) ||
			       std::any_of(state_.steps.begin() + first_step, state_.steps.end(),
			                   [&](const auto &step) { return crosses_transport(step.path); });
		};
		for (std::size_t i = 0; i < snapshot_.state.walls.size(); ++i) {
			const auto &wall = snapshot_.state.walls[i];
			if (wall.contact_destination < 0 || wall.contact_destination >= static_cast<int>(snapshot_.topology.segments.size()))
				continue;
			const auto &source = snapshot_.topology.walls[i];
			state_ = origin;
			if (!valid_segment(snapshot_, source.segment) || source.side < 0 || source.side >= LEVEL_METADATA_MAX_SIDES ||
			    !valid_trigger(snapshot_, wall.trigger) || snapshot_.state.triggers[wall.trigger].disabled ||
			    (visibility_.analysis_budget && visibility_.analysis_budget->exhausted) ||
			    evaluate_route_edge(snapshot_, query_, state_.progress, source.segment, source.side).progress_cost != LEVEL_METADATA_ROUTE_EDGE_PASSABLE)
				continue;
			if (include_primary) {
				if (timed_entrance && !prepare_transport_gates(source.segment, wall.contact_destination))
					continue;
				bool reached = move_to_target(source.segment, source.target, 0);
				if (!reached && allow_entrance_gate && !timed_entrance) {
					state_ = origin;
					route_target entrance;
					entrance.kind = route_target_kind::exit;
					entrance.segment = source.segment;
					entrance.position = source.target;
					if (snapshot_.topology.triggers[wall.trigger].raw_type == 31)
						reached = try_robot_gate_access(entrance, true, false);
					if (!reached)
						reached = try_robot_gate_access(entrance, true);
				}
				if (!reached || state_.unresolved_action ||
				    crosses_transport_since(origin.steps.size()))
					continue;
			} else {
				const auto approach = path_to_position(source.segment, source.target, false, false);
				if (!approach.reached || crosses_transport(approach) || !accumulate_path(approach))
					continue;
			}
			state_.progress.current_segment = source.segment;
			state_.progress.current_position = source.target;
			route_semantic_step step;
			step.kind = route_semantic_step_kind::trigger;
			step.activation = route_activation_kind::enter_teleport;
			step.segment = source.segment;
			step.side = source.side;
			step.wall = static_cast<int>(i);
			step.trigger = wall.trigger;
			step.trigger_raw_type = snapshot_.topology.triggers[wall.trigger].raw_type;
			step.label = "Teleporter";
			if (!append_step(std::move(step)))
				continue;
			state_.progress.current_segment = wall.contact_destination;
			state_.progress.current_position = snapshot_.topology.segments[wall.contact_destination].center;
			const auto landing_step = state_.steps.size();
			if (include_primary && snapshot_.topology.triggers[wall.trigger].raw_type == 31) {
				if (try_timed_boss_exit_after_master_contact() && !crosses_transport_since(landing_step))
					return true;
				continue;
			}
			if (include_primary) {
				bool progressed = false;
				if (!progress_primary_or_alternate_exit(progressed, false) || state_.unresolved_action ||
				    crosses_transport_since(landing_step))
					continue;
				if (state_.steps.back().kind == route_semantic_step_kind::exit)
					return true;
			}
			const auto escape_start = state_;
			for (const auto &exit : targets_.exits) {
				state_ = escape_start;
				const auto activation = exit_activation_position(snapshot_, exit);
				const auto path = path_to_position(exit.segment, activation, false, false);
				if (!path.reached || crosses_transport(path) || !prepare_exit_access(exit) ||
				    !move_to_target(exit.segment, activation, 0))
					continue;
				if (append_target_step(route_semantic_step_kind::exit, exit, "Exit") &&
				    !state_.unresolved_action && !crosses_transport_since(landing_step))
					return true;
			}
		}
		state_ = origin;
		return false;
	}

	bool collect_vulcan_for_exit(int needed)
	{
		const auto &view = *visibility_.native_recovery_view;
		if (view.vulcan_ammo >= needed)
			return true;
		const auto initial = state_;
		const auto &objects = snapshot_.state.objects;
		for (int index = 0; index < static_cast<int>(objects.size()); ++index) {
			const auto &item = objects[index];
			if (item.kind != route_object_kind::powerup || item.should_be_dead || !item.position.valid ||
			    view.vulcan_pickup_ammo(view.user, index) < needed - view.vulcan_ammo)
				continue;
			state_ = initial;
			if (!move_to_target(item.segment, item.position, 0) || state_.unresolved_action)
				continue;
			route_semantic_step step;
			step.kind = route_semantic_step_kind::powerup;
			step.activation = route_activation_kind::pickup_powerup;
			step.label = "Collect the Vulcan cannon";
			step.segment = item.segment;
			step.key_carrier_object = index;
			step.aim_position = step.label_position = item.position;
			if (append_step(std::move(step)))
				return true;
		}
		state_ = initial;
		return false;
	}

	bool prepare_vulcan_exit_shot(const route_target &exit, int wall)
	{
		const auto &view = *visibility_.native_recovery_view;
		const auto &room = snapshot_.topology.segments[exit.segment];
		const auto &center = room.center;
		std::vector<route_position> stances{ center };
		const auto add_stances = [&](const route_position &edge) {
			if (!edge.valid)
				return;
			for (const int quarter : { 1, 2, 3 }) {
				auto point = center;
				for (int axis = 0; axis < 3; ++axis)
					point.value[axis] += static_cast<int>(
					    (static_cast<long long>(edge.value[axis]) - center.value[axis]) * quarter / 4);
				stances.push_back(point);
			}
		};
		for (const auto &side : room.sides)
			add_stances(side.center);
		for (const auto &vertex : room.vertices)
			add_stances(vertex);
		for (const auto &stance : stances) {
			route_position aim;
			if (!view.blastable_vulcan_aim(view.user, exit.segment, stance.value.data(), wall, aim.value.data()))
				continue;
			const auto approach = path_to_position(exit.segment, stance, false, false);
			if (!approach.reached || crosses_transport(approach) || !accumulate_path(approach))
				continue;
			state_.progress.current_segment = exit.segment;
			state_.progress.current_position = stance;
			if (!append_blastable_wall_step(exit.segment, exit.side, wall))
				return false;
			auto &step = state_.steps.back();
			step.requires_vulcan = true;
			step.label = "Shoot the blastable wall with Vulcan";
			aim.valid = true;
			step.aim_position = aim;
			return route_progress_destroy_blastable_wall(snapshot_, state_.progress, wall);
		}
		return false;
	}

	route_plan_result plan_player_operated_exit()
	{
		if (snapshot_.state.independent_objectives || state_.progress.control_center_destroyed || !initialize_route())
			return {};
		const auto initial = state_;
		for (const auto &exit : targets_.exits) {
			if (!valid_segment(snapshot_, exit.segment) || exit.side < 0 || exit.side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const auto &face = snapshot_.topology.segments[exit.segment].sides[exit.side];
			if (!valid_wall(snapshot_, face.wall) || !valid_segment(snapshot_, face.child) ||
			    face.reverse_side < 0 || face.reverse_side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const auto &back = snapshot_.topology.segments[face.child].sides[face.reverse_side];
			const auto &wall = snapshot_.state.walls[face.wall];
			const int trigger = wall.trigger;
			if (!valid_trigger(snapshot_, trigger) || snapshot_.state.triggers[trigger].disabled ||
			    !snapshot_.topology.triggers[trigger].has_action(route_trigger_kind::exit) ||
			    std::min(face.clearance_radius, back.clearance_radius) < query_.navigator.radius)
				continue;
			// A control-center link can also point to an ordinary player-operated door.
			// Test its authored entrance and the player's actual dependencies before granting passage.
			state_ = initial;
			const auto point = exit_activation_position(snapshot_, exit);
			if (!point.valid || !move_to_target(exit.segment, point, 0) || state_.unresolved_action ||
			    !prepare_exit_access(exit) || state_.unresolved_action)
				continue;
			const auto kind = route_progress_wall_kind(snapshot_, state_.progress, face.wall);
			const bool locked = route_progress_wall_locked(snapshot_, state_.progress, face.wall);
			const bool automatic = (wall.flags & visibility_.native_recovery_view->wall_flag_door_auto) != 0;
			const bool paid_open = route_progress_wall_opened(snapshot_, state_.progress, face.wall) &&
			                       (!locked || !automatic);
			const bool passable = paid_open || kind == route_wall_kind::open || kind == route_wall_kind::illusion;
			if (!passable) {
				const int key = key_index(wall.key);
				if (kind != route_wall_kind::door || route_progress_wall_locked(snapshot_, state_.progress, face.wall) ||
				    (key >= 0 && !(state_.progress.key_mask & (1 << key))) ||
				    !move_to_target(exit.segment, point, 0) || state_.unresolved_action ||
				    !append_hidden_door_step(exit.segment, exit.side, face.wall, exit.segment) ||
				    !route_progress_open_hidden_wall(snapshot_, state_.progress, face.wall))
					continue;
				state_.steps.back().label = "Open the exit door";
			}
			if (!move_to_target(exit.segment, point, 0) || state_.unresolved_action ||
			    std::any_of(state_.steps.begin(), state_.steps.end(), [](const auto &step) {
				    return step.activation == route_activation_kind::destroy_boss ||
				           step.activation == route_activation_kind::destroy_reactor;
			    }))
				continue;
			if (append_target_step(route_semantic_step_kind::exit, exit, "Exit"))
				return make_plan_result(route_plan_status::ok);
		}
		return {};
	}

	route_plan_result plan_grate_exit(const route_plan_result *after_reactor)
	{
		const auto *view = visibility_.native_recovery_view;
		if (!view || !view->phoenix_door_aim || !initialize_route())
			return {};
		if (after_reactor) {
			if (!view->reactor_shot_in_room || !ordinary_grate_after_independent_reactor(snapshot_, targets_, *after_reactor))
				return {};
			continue_calculated_prefix(*after_reactor);
			const auto &before = after_reactor->steps[after_reactor->steps.size() - 2];
			auto &core = state_.steps.back();
			if (!valid_segment(snapshot_, before.segment) || !before.activation_position.valid)
				return {};
			state_.progress.current_segment = before.segment;
			state_.progress.current_position = before.activation_position;
			auto approach = query_;
			approach.start = before.activation_position;
			const auto reach = search_routes(snapshot_, approach, state_.progress, false);
			if (!valid_segment(snapshot_, core.segment) || !reach.nodes[core.segment].reachable)
				return {};
			const auto path = build_route_path(reach, core.segment);
			if (!path.reached || path.segments.size() < 2 || crosses_transport(path))
				return {};
			const int station = path.segments[path.segments.size() - 2];
			route_position pose, aim;
			if (!view->reactor_shot_in_room(view->user, station, core.key_carrier_object,
			                                pose.value.data(), aim.value.data()))
				return {};
			pose.valid = aim.valid = true;
			core.path = build_route_path(reach, station);
			if (!core.path.reached || crosses_transport(core.path) || !snapshot_.topology.segments[station].center.valid)
				return {};
			core.path.distance += point_distance(snapshot_.topology.segments[station].center, pose);
			core.path.terminal_segment = station;
			core.path.terminal_position = pose;
			core.activation_position = pose;
			core.aim_position = core.label_position = aim;
			state_.progress.current_segment = station;
			state_.progress.current_position = pose;
		} else if (!isolated_classic_boss(snapshot_, targets_, view->boss_replaces_reactor)) {
			return {};
		}
		const auto origin = state_;
		const auto start_reach = search_routes(snapshot_, query_, origin.progress, false);
		int energy = -1;
		// After a nonfinal reactor, collect the gun before leaving its approach.
		// The firing leg will check and collect its own energy when necessary.
		if (!after_reactor && view->phoenix_needs_energy) {
			for (std::size_t i = 0; i < snapshot_.state.objects.size(); ++i) {
				const auto &item = snapshot_.state.objects[i];
				if (item.kind != route_object_kind::powerup || item.id != view->energy_powerup_id ||
				    item.should_be_dead || !item.position.valid || !valid_segment(snapshot_, item.segment) ||
				    !start_reach.nodes[item.segment].reachable)
					continue;
				if (energy < 0 || start_reach.nodes[item.segment].distance <
				                      start_reach.nodes[snapshot_.state.objects[energy].segment].distance)
					energy = static_cast<int>(i);
			}
			if (energy < 0)
				return {};
		}
		for (const auto &exit : targets_.exits) {
			if (!valid_segment(snapshot_, exit.segment) || exit.side < 0 || exit.side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const int terminal = snapshot_.topology.segments[exit.segment].sides[exit.side].wall;
			if (!valid_wall(snapshot_, terminal))
				continue;
			const auto &door = snapshot_.state.walls[terminal];
			if (after_reactor && (!snapshot_.state.segments[exit.segment].sides[exit.side].exit_trigger ||
			                      route_progress_wall_locked(snapshot_, origin.progress, terminal)))
				continue;
			if (door.kind != route_wall_kind::door || door.key != route_key_requirement::none || door.locked ||
			    !valid_trigger(snapshot_, door.trigger) || snapshot_.state.triggers[door.trigger].disabled ||
			    !snapshot_.topology.triggers[door.trigger].has_action(route_trigger_kind::exit))
				continue;
			for (int wall = 0; wall < static_cast<int>(snapshot_.state.walls.size()); ++wall) {
				const int reverse = reverse_wall(wall);
				if (!valid_wall(snapshot_, reverse) || snapshot_.state.walls[wall].kind != route_wall_kind::door ||
				    snapshot_.state.walls[wall].locked || snapshot_.state.walls[wall].key != route_key_requirement::none ||
				    !snapshot_.state.walls[reverse].locked || snapshot_.state.walls[reverse].kind != route_wall_kind::door)
					continue;
				const int inside = snapshot_.topology.walls[wall].segment, outside = snapshot_.topology.walls[reverse].segment;
				if (!valid_segment(snapshot_, inside) || !valid_segment(snapshot_, outside))
					continue;
				auto entered = origin.progress;
				entered.current_segment = inside;
				entered.current_position = snapshot_.topology.segments[inside].center;
				auto from_inside = query_;
				from_inside.start = entered.current_position;
				const auto suffix = build_route_path(search_routes(snapshot_, from_inside, entered, false), exit.segment);
				if (!suffix.reached || std::find(suffix.sides.begin(), suffix.sides.end(), -1) != suffix.sides.end() ||
				    crosses_transport(suffix) ||
				    std::find(suffix.segments.begin(), suffix.segments.end(), outside) != suffix.segments.end())
					continue;
				for (const auto &item : snapshot_.state.objects) {
					if (item.kind != route_object_kind::powerup || item.id != view->phoenix_powerup_id ||
					    item.should_be_dead || !item.position.valid || !valid_segment(snapshot_, item.segment))
						continue;
					state_ = origin;
					if (energy >= 0 && !collect_phoenix_supply(energy, "Collect energy for the Phoenix cannon", 0))
						continue;
					const int weapon = static_cast<int>(&item - snapshot_.state.objects.data());
					if (!collect_phoenix_supply(weapon, "Collect the Phoenix cannon", 0))
						continue;
					if (!move_to_target(outside, snapshot_.topology.segments[outside].center, 0) || state_.unresolved_action)
						continue;
					const auto search = search_routes(snapshot_, query_, state_.progress, false);
					if (!prepare_phoenix_door(wall, search, 0, energy >= 0) || state_.unresolved_action ||
					    !state_.steps.back().requires_phoenix || state_.steps.back().wall != wall)
						continue;
					const auto destination = exit_activation_position(snapshot_, exit);
					if (destination.valid && move_to_target(exit.segment, destination, 0) && !state_.unresolved_action &&
					    (!after_reactor || (!state_.progress.control_center_destroyed && prepare_exit_access(exit) && !state_.unresolved_action)) &&
					    append_target_step(route_semantic_step_kind::exit, exit, "Exit"))
						return make_plan_result(route_plan_status::ok);
				}
			}
		}
		return {};
	}

	route_plan_result plan_blastable_exit_after_key(const route_plan_result &prefix)
	{
		const auto *view = visibility_.native_recovery_view;
		if (!view || !view->blastable_vulcan_ammo || !view->blastable_vulcan_aim || !view->vulcan_pickup_ammo)
			return {};
		continue_calculated_prefix(prefix);
		const auto initial = state_;
		for (const auto &exit : targets_.exits) {
			if (!is_authored_blastable_exit(snapshot_, exit))
				continue;
			const auto &face = snapshot_.topology.segments[exit.segment].sides[exit.side];
			const auto &opposite = snapshot_.topology.segments[face.child].sides[face.reverse_side];
			if (std::min(face.clearance_radius, opposite.clearance_radius) < query_.navigator.radius)
				continue;
			state_ = initial;
			const auto origin = snapshot_.topology.segments[exit.segment].center;
			if (!origin.valid || !move_to_target(exit.segment, origin, 0) || state_.unresolved_action)
				continue;
			if (!route_progress_wall_opened(snapshot_, state_.progress, face.wall)) {
				const int needed = view->blastable_vulcan_ammo(view->user, face.wall);
				if (needed <= 0 || !collect_vulcan_for_exit(needed) ||
				    !move_to_target(exit.segment, origin, 0) || state_.unresolved_action ||
				    !prepare_vulcan_exit_shot(exit, face.wall))
					continue;
			}
			const auto target = exit_activation_position(snapshot_, exit);
			if (move_to_target(exit.segment, target, 0) && !state_.unresolved_action &&
			    append_target_step(route_semantic_step_kind::exit, exit, "Exit"))
				return make_plan_result(route_plan_status::ok);
		}
		return {};
	}

	route_plan_result plan_after_contact_transport(bool timed_entrance)
	{
		state_.timed_key_recovery = timed_entrance;
		const auto prior_steps = state_.steps.size();
		if (!try_contact_exit(true, true, timed_entrance))
			return finish_partial("contact transport continuation unresolved");
		// The transport search inherits the approach to the entrance.
		// Recheck its through-grate markers once, after finding the exit.
		const auto *view = visibility_.native_recovery_view;
		if (timed_entrance && view && view->adjust_panel_aim) {
			for (std::size_t i = 0; i < std::min(prior_steps, state_.steps.size()); ++i) {
				auto &step = state_.steps[i];
				if (!step.uses_transparent_surface || step.activation != route_activation_kind::shoot_switch ||
				    !step.activation_position.valid || !step.aim_position.valid || step.guided_shot.point_count)
					continue;
				if (!consume_analysis_work(visibility_, 0))
					break;
				auto aim = step.aim_position;
				if (view->adjust_panel_aim(view->user, step.segment, step.activation_position.value.data(), step.wall, aim.value.data()))
					step.aim_position = step.label_position = aim;
			}
		}
		return make_plan_result(route_plan_status::ok);
	}

	route_plan_result plan_after_key_gate_prefix(const route_plan_result &prefix)
	{
		continue_calculated_prefix(prefix);
		state_.progress.current_segment = prefix.progress.current_segment;
		state_.progress.current_position = prefix.progress.current_position;
		state_.key_gate_recovery = true;
		return plan_end_level();
	}

	void retain_crossed_return_doors(const route_path_result &path)
	{
		const auto *view = visibility_.native_recovery_view;
		if (!view || !view->wall_flag_door_auto)
			return;
		for (std::size_t i = 0; i < path.sides.size() && i + 1 < path.segments.size(); ++i) {
			const int room = path.segments[i], side = path.sides[i];
			if (!valid_segment(snapshot_, room) || side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const auto &face = snapshot_.topology.segments[room].sides[side];
			if (face.child != path.segments[i + 1] || !valid_segment(snapshot_, face.child) ||
			    face.reverse_side < 0 || face.reverse_side >= LEVEL_METADATA_MAX_SIDES || !valid_wall(snapshot_, face.wall))
				continue;
			const int back = snapshot_.topology.segments[face.child].sides[face.reverse_side].wall;
			if (!valid_wall(snapshot_, back) || state_.progress.wall_kinds[face.wall] != route_wall_kind::door ||
			    state_.progress.wall_kinds[back] != route_wall_kind::door || state_.progress.wall_locked[face.wall] ||
			    !state_.progress.wall_locked[back] || snapshot_.state.walls[face.wall].hidden ||
			    ((snapshot_.state.walls[face.wall].flags | snapshot_.state.walls[back].flags) & view->wall_flag_door_auto))
				continue;
			// Entering from the unlocked face opens both leaves until another trigger closes them.
			state_.progress.wall_opened[face.wall] = 1;
			state_.progress.wall_opened[back] = 1;
		}
	}

	bool cross_control_for_key(int key)
	{
		const auto &progress = state_.progress;
		auto opened = progress;
		for (int trigger = 0; trigger < static_cast<int>(snapshot_.topology.triggers.size()); ++trigger) {
			const auto &control = snapshot_.topology.triggers[trigger];
			if (control.timed_contact_opening || control.actions.size() != 1 ||
			    !(control.has_action(route_trigger_kind::open_door) || control.has_action(route_trigger_kind::toggle_door)))
				continue;
			const bool closed = std::any_of(control.links.begin(), control.links.end(), [&](const auto &link) {
				if (!valid_segment(snapshot_, link.segment) || link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES)
					return false;
				const int wall = snapshot_.topology.segments[link.segment].sides[link.side].wall;
				return valid_wall(snapshot_, wall) && progress.wall_kinds[wall] == route_wall_kind::door && !opened.wall_opened[wall];
			});
			if (closed)
				route_progress_apply_trigger(snapshot_, opened, trigger);
		}
		auto contact_query = query_;
		contact_query.navigator.opens_hidden_doors_by_contact = true;
		const auto corridor = search_routes(snapshot_, contact_query, opened, false);
		const auto current = search_routes(snapshot_, contact_query, progress, false);
		for (const auto &target : targets_.keys[key]) {
			if (target.contained || !valid_segment(snapshot_, target.segment) || !corridor.nodes[target.segment].reachable)
				continue;
			const auto route = build_route_path(corridor, target.segment);
			for (std::size_t i = 0; i < route.sides.size(); ++i) {
				const int room = route.segments[i], side = route.sides[i];
				if (side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
					break;
				const int wall = snapshot_.topology.segments[room].sides[side].wall;
				if (!valid_wall(snapshot_, wall) || !progress.wall_locked[wall] || progress.wall_opened[wall] || !opened.wall_opened[wall])
					continue;
				for (const auto &source : discover_trigger_sources(snapshot_, progress, room, side)) {
					if (!valid_wall(snapshot_, source.source_wall) || !valid_segment(snapshot_, source.source_segment) ||
					    source.source_side < 0 || source.source_side >= LEVEL_METADATA_MAX_SIDES ||
					    !current.nodes[source.source_segment].reachable ||
					    snapshot_.topology.walls[source.source_wall].shootable_trigger ||
					    progress.wall_kinds[source.source_wall] != route_wall_kind::open ||
					    !snapshot_.state.segments[source.source_segment].sides[source.source_side].flyable ||
					    snapshot_.state.walls[source.source_wall].contact_destination != -1)
						continue;
					const auto &trigger = snapshot_.topology.triggers[source.trigger];
					if (trigger.actions.size() != 1 || trigger.timed_contact_opening ||
					    !(trigger.has_action(route_trigger_kind::open_door) || trigger.has_action(route_trigger_kind::toggle_door)))
						continue;
					auto paid = progress;
					if (!route_progress_apply_trigger(snapshot_, paid, source.trigger) || !paid.wall_opened[wall])
						continue;
					route_position start, finish;
					const auto *view = visibility_.native_recovery_view;
					if (!view || !view->passage_crossing || view->passage_radius <= 0 ||
					    !view->passage_crossing(source.source_segment, source.source_side, view->passage_radius,
					                            nullptr, nullptr, start.value.data(), finish.value.data(), 0))
						continue;
					start.valid = finish.valid = true;
					const int child = snapshot_.topology.segments[source.source_segment].sides[source.source_side].child;
					const auto before = state_;
					if (valid_segment(snapshot_, child) && move_to_target(source.source_segment, start, 0) &&
					    !state_.unresolved_action && append_trigger_step(source)) {
						retain_crossed_return_doors(state_.steps.back().path);
						if (!route_progress_apply_trigger(snapshot_, state_.progress, source.trigger) || !state_.progress.wall_opened[wall]) {
							state_ = before;
							continue;
						}
						state_.steps.back().aim_position = finish;
						state_.progress.current_segment = child;
						state_.progress.current_position = finish;
						return true;
					}
					state_ = before;
				}
				break;
			}
		}
		return false;
	}

	route_plan_result plan_after_ordinary_key_crossings(const route_plan_result &prefix)
	{
		continue_calculated_prefix(prefix);
		state_.progress.current_segment = prefix.progress.current_segment;
		state_.progress.current_position = prefix.progress.current_position;
		for (const int key : semantic_key_order_) {
			const int bit = 1 << key;
			if (!(semantic_key_mask_ & bit) || (state_.progress.key_mask & bit) || targets_.keys[key].empty())
				continue;
			const auto before_key = state_;
			auto contact_query = query_;
			contact_query.navigator.opens_hidden_doors_by_contact = true;
			bool acquired = false;
			for (int doors = 0; doors <= 8; ++doors) {
				if (!consume_analysis_work(visibility_, snapshot_.topology.segments.size()))
					break;
				const auto reachable = search_routes(snapshot_, contact_query, state_.progress, false);
				if (std::any_of(targets_.keys[key].begin(), targets_.keys[key].end(), [&](const auto &target) {
					    return !target.contained && valid_segment(snapshot_, target.segment) && reachable.nodes[target.segment].reachable;
				    })) {
					acquired = acquire_key(key, 0) && !state_.unresolved_action;
					break;
				}
				if (doors == 8 || !cross_control_for_key(key))
					break;
			}
			if (!acquired)
				state_ = before_key;
		}
		if (!(state_.progress.key_mask & ~prefix.progress.key_mask))
			return prefix;
		auto paid = state_;
		auto complete = plan_end_level();
		if (complete.status == route_plan_status::ok && !state_.unresolved_action)
			return complete;
		state_ = std::move(paid);
		return make_plan_result(route_plan_status::partial);
	}

	route_plan_result plan_key_after_timed_gate(const route_plan_result &key_prefix)
	{
		if (!key_prefix.steps.empty()) {
			continue_calculated_prefix(key_prefix);
			state_.progress.current_segment = key_prefix.progress.current_segment;
			state_.progress.current_position = key_prefix.progress.current_position;
		} else if (!initialize_route())
			return key_prefix;
		state_.key_gate_recovery = true;
		state_.timed_key_recovery = true;
		resume_pending_timed_contact();
		for (int contact = 0; contact <= 3; ++contact) {
			if (try_unlock_group_for_key())
				return finish_partial("key acquired after timed gate");
			if (contact == 3 || !open_gate_toward_objective(false, true))
				break;
		}
		return key_prefix;
	}

	bool advance_counted_gate_for_key(int key)
	{
		const auto physical = search_routes(snapshot_, query_, state_.progress, false);
		for (const auto &gate : snapshot_.state.counted_gate_openings) {
			if (gate.timed_master >= 0 || gate.owners.size() != 1 ||
			    state_flag(state_.progress.trigger_in_progress, gate.master) ||
			    state_flag(state_.progress.consumed_one_shot_triggers, gate.master))
				continue;
			const auto &owner = snapshot_.state.objects[gate.owners.front()];
			if (!valid_segment(snapshot_, owner.segment) || !physical.nodes[owner.segment].reachable)
				continue;
			for (const auto &link : snapshot_.topology.triggers[gate.opening].links) {
				if (!valid_segment(snapshot_, link.segment) || link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES)
					continue;
				const auto &face = snapshot_.topology.segments[link.segment].sides[link.side];
				if (!valid_segment(snapshot_, face.child) ||
				    physical.nodes[link.segment].reachable == physical.nodes[face.child].reachable)
					continue;
				if (try_counted_gate_access(link.segment, link.side, 0))
					return true;
			}
		}
		return open_gate_toward_objective(false, true, key);
	}

	route_plan_result plan_keys_before_countdown(bool prepare_counted_doors)
	{
		const auto *view = visibility_.native_recovery_view;
		if (!view || view->control_center_countdown_seconds <= 0 || visibility_.normal_player_speed <= 0 ||
		    snapshot_.state.required_objectives.empty() || !initialize_route())
			return {};
		state_.key_gate_recovery = true;
		state_.timed_key_recovery = true;
		for (const int key : { 0, 1, 2 }) {
			const int bit = 1 << key;
			if (!(semantic_key_mask_ & bit) || (state_.progress.key_mask & bit))
				continue;
			const auto before = state_;
			if (acquire_key(key, 0))
				continue;
			state_ = before;
			bool acquired = false;
			if (prepare_counted_doors) {
				for (int opening = 0; opening < 8 && advance_counted_gate_for_key(key); ++opening) {
					const auto checkpoint = state_;
					if (acquire_key(key, 0)) {
						acquired = true;
						break;
					}
					state_ = checkpoint;
				}
			}
			if (!acquired) {
				state_ = before;
				break;
			}
		}
		auto prefix = make_plan_result(route_plan_status::partial);
		if ((prefix.progress.key_mask & semantic_key_mask_) != semantic_key_mask_)
			prefix = plan_key_after_timed_gate(prefix);
		if ((prefix.progress.key_mask & semantic_key_mask_) != semantic_key_mask_ || prefix.steps.empty())
			return {};
		continue_calculated_prefix(prefix);
		state_.progress.current_segment = prefix.progress.current_segment;
		state_.progress.current_position = prefix.progress.current_position;
		state_.problem.clear();
		return finish_countdown_after_keys(*view, view->control_center_countdown_seconds)
		           ? make_plan_result(route_plan_status::ok)
		           : route_plan_result{};
	}

	bool approach_transport_contact(std::size_t index, int travel_trigger)
	{
		const auto &wall = snapshot_.state.walls[index];
		const auto &source = snapshot_.topology.walls[index];
		if (!valid_trigger(snapshot_, wall.trigger) || !valid_trigger(snapshot_, travel_trigger) ||
		    !valid_segment(snapshot_, source.segment) || source.side < 0 || source.side >= LEVEL_METADATA_MAX_SIDES)
			return false;
		const auto &action = snapshot_.topology.triggers[wall.trigger];
		const auto &travel = snapshot_.topology.triggers[travel_trigger];
		if (travel.links.empty() || action.one_shot || snapshot_.state.triggers[wall.trigger].disabled ||
		    snapshot_.state.triggers[travel_trigger].disabled)
			return false;
		const auto approach = path_to_position(source.segment, source.target, false, false);
		if (!approach.reached || crosses_transport(approach) ||
		    evaluate_route_edge(snapshot_, query_, state_.progress, source.segment, source.side).progress_cost != LEVEL_METADATA_ROUTE_EDGE_PASSABLE ||
		    !accumulate_path(approach))
			return false;
		state_.progress.current_segment = source.segment;
		state_.progress.current_position = source.target;
		route_semantic_step contact;
		contact.kind = route_semantic_step_kind::trigger;
		contact.activation = route_activation_kind::enter_teleport;
		contact.segment = source.segment;
		contact.side = source.side;
		contact.wall = static_cast<int>(index);
		contact.trigger = wall.trigger;
		contact.trigger_raw_type = action.raw_type;
		contact.label = "Teleporter";
		if (!append_step(std::move(contact)))
			return false;

		return true;
	}

	bool enter_convergent_transport(std::size_t index, int travel_trigger)
	{
		if (!approach_transport_contact(index, travel_trigger))
			return false;
		const auto &travel = snapshot_.topology.triggers[travel_trigger];
		// A linear continuation needs a common stance reachable from every
		// authored arrival without operating another trigger en route.
		const int common = travel.links.front().segment;
		if (!valid_segment(snapshot_, common))
			return false;
		const auto center = snapshot_.topology.segments[common].center;
		const bool converges = std::all_of(travel.links.begin(), travel.links.end(), [&](const auto &landing) {
			if (!valid_segment(snapshot_, landing.segment) || landing.side < 0 || landing.side >= LEVEL_METADATA_MAX_SIDES ||
			    !consume_analysis_work(visibility_))
				return false;
			state_.progress.current_segment = landing.segment;
			state_.progress.current_position = snapshot_.topology.segments[landing.segment].center;
			const auto walk = path_to_position(common, center, false, false);
			if (!walk.reached)
				return false;
			for (std::size_t i = 0; i < walk.sides.size(); ++i) {
				const int w = snapshot_.topology.segments[walk.segments[i]].sides[walk.sides[i]].wall;
				if (valid_wall(snapshot_, w) && valid_trigger(snapshot_, snapshot_.state.walls[w].trigger))
					return false;
			}
			return true;
		});
		if (!converges)
			return false;
		state_.progress.current_segment = common;
		state_.progress.current_position = center;
		return true;
	}

	bool replay_transport_pickup(const route_semantic_step &step)
	{
		const int slot = step.key_carrier_object;
		if (slot < 0 || static_cast<std::size_t>(slot) >= snapshot_.state.objects.size())
			return false;
		const auto &item = snapshot_.state.objects[slot];
		if (item.kind != route_object_kind::powerup || item.should_be_dead || !item.position.valid ||
		    item.segment != step.segment || std::any_of(state_.steps.begin(), state_.steps.end(), [&](const auto &prior) {
			    return prior.activation == route_activation_kind::pickup_powerup && prior.key_carrier_object == slot;
		    }))
			return false;
		const int guided = guided_pickup_count(item);
		const auto *view = visibility_.native_recovery_view;
		if (!guided && (!view || !view->vulcan_pickup_ammo || view->vulcan_pickup_ammo(view->user, slot) <= 0))
			return false;
		const auto path = path_to_position(item.segment, item.position, false, false);
		if (!path.reached || crosses_transport(path) || !accumulate_path(path))
			return false;
		state_.progress.current_segment = item.segment;
		state_.progress.current_position = item.position;
		if (guided) {
			if (guided_rounds_remaining() != 0)
				return false;
			state_.guided_rounds = guided;
		}
		return append_step(step);
	}

	bool replay_transport_switch(const route_semantic_step &step)
	{
		if (!valid_trigger(snapshot_, step.trigger) || !valid_wall(snapshot_, step.wall) ||
		    snapshot_.state.walls[step.wall].trigger != step.trigger ||
		    snapshot_.state.walls[step.wall].contact_destination != -1)
			return false;
		const auto &trigger = snapshot_.topology.triggers[step.trigger];
		if (trigger.links.empty() || trigger.actions.empty() ||
		    !std::all_of(trigger.actions.begin(), trigger.actions.end(), [](route_trigger_kind effect) {
			    return effect == route_trigger_kind::open_door || effect == route_trigger_kind::unlock_door ||
			           effect == route_trigger_kind::open_wall;
		    }))
			return false;
		auto sources = discover_sources_for_trigger(snapshot_, state_.progress, step.trigger, true);
		sources.erase(std::remove_if(sources.begin(), sources.end(), [&](const auto &source) {
			              return source.source_wall != step.wall;
		              }),
		              sources.end());
		if (sources.size() != 1)
			return false;
		const auto &source = sources.front();
		if (step.activation == route_activation_kind::fly_through_trigger) {
			route_position start, finish;
			if (!visibility_.trigger_contact_poses || !visibility_.trigger_contact_poses(visibility_.user, source.source_segment, source.source_side, start, finish))
				return false;
			const auto path = path_to_position(source.source_segment, start, false, false);
			const auto &edge = snapshot_.topology.segments[source.source_segment].sides[source.source_side];
			if (!valid_segment(snapshot_, edge.child) || !path.reached || crosses_transport(path) || !accumulate_path(path))
				return false;
			state_.progress.current_segment = source.source_segment;
			state_.progress.current_position = start;
			if (!append_trigger_step(source) || !route_progress_apply_trigger(snapshot_, state_.progress, source.trigger))
				return false;
			state_.steps.back().aim_position = finish;
			state_.progress.current_segment = edge.child;
			state_.progress.current_position = finish;
			return true;
		}
		if (step.guided_shot.point_count)
			return open_guided_frontier(source.target_segment, source.target_side, source, search_routes(snapshot_, query_, state_.progress, false));
		if (!fire_trigger(source.target_segment, source.target_side, 0, &sources) || state_.steps.empty())
			return false;
		const auto quality = state_.steps.back().switch_shot_quality;
		return quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED || quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP;
	}

	// Re-earn the prefix against the original snapshot. A failed search may
	// have speculative progress or a remote switch whose label is not the
	// pilot's room. Neither supplies a safe starting pose for another portal.
	bool replay_transport_prefix(const route_plan_result &prefix)
	{
		for (std::size_t i = 1; i < prefix.steps.size(); ++i) {
			const auto &old = prefix.steps[i];
			switch (old.activation) {
				case route_activation_kind::pickup_key:
				case route_activation_kind::destroy_key_carrier: {
					const int key = key_index(old.key);
					if (key < 0 || !acquire_key(key, 0))
						return false;
					break;
				}
				case route_activation_kind::pickup_powerup:
					if (!replay_transport_pickup(old))
						return false;
					break;
				case route_activation_kind::fly_through_trigger:
				case route_activation_kind::shoot_switch:
					if (!replay_transport_switch(old))
						return false;
					break;
				default: return false;
			}
			if (state_.steps.size() != i + 1 || state_.unresolved_action)
				return false;
			const auto &actual = state_.steps.back();
			if (actual.activation != old.activation || actual.trigger != old.trigger || actual.wall != old.wall ||
			    actual.key_carrier_object != old.key_carrier_object || actual.key != old.key ||
			    crosses_transport(actual.path))
				return false;
		}
		return true;
	}

	route_plan_result plan_from_random_transport(const route_plan_result &prefix)
	{
		if (prefix.steps.empty() || !initialize_route())
			return {};
		if (!replay_transport_prefix(prefix))
			return {};
		route_plan_result best;
		const auto start = state_;
		for (std::size_t index = 0; index < snapshot_.state.walls.size(); ++index) {
			const auto &wall = snapshot_.state.walls[index];
			if (wall.contact_destination != LEVEL_METADATA_ROUTE_MULTIPLE_LANDINGS || !valid_trigger(snapshot_, wall.trigger))
				continue;
			const auto &source = snapshot_.topology.walls[index];
			const auto &action = snapshot_.topology.triggers[wall.trigger];
			if (action.links.empty() || action.one_shot || !valid_segment(snapshot_, source.segment))
				continue;
			state_ = start;
			if (!enter_convergent_transport(index, wall.trigger))
				continue;
			const auto arrival = state_;
			auto route = plan_after_guided_frontier();
			if (route.status != route_plan_status::ok) {
				state_ = arrival;
				route = plan_end_level();
			}
			if (route.status == route_plan_status::ok && !state_.unresolved_action && route.steps.size() >= arrival.steps.size() &&
			    std::none_of(route.steps.begin() + arrival.steps.size(), route.steps.end(), [&](const auto &step) {
				    return step.activation == route_activation_kind::enter_teleport || crosses_transport(step.path);
			    }))
				return route;
			// A fresh hub can also lead to a required objective through another
			// active master. Its spawn-point child does not change the ship's pose.
			const auto *view = visibility_.native_recovery_view;
			if (snapshot_.state.required_objectives.size() < 2 ||
			    !view || !view->contact_master_transport_trigger)
				continue;
			survey_hub_excursions(arrival, best);
			if (best.status == route_plan_status::ok && !best.steps.empty())
				return best;
		}
		return best;
	}

	struct door_station {
		std::size_t wall;
		int mode;
		std::vector<int> children;
	};

	std::vector<door_station> find_door_stations() const
	{
		std::vector<door_station> stations;
		const auto *view = visibility_.native_recovery_view;
		if (!view || !view->door_station_mode)
			return stations;
		for (std::size_t wall = 0; wall < snapshot_.state.walls.size(); ++wall) {
			const int root = snapshot_.state.walls[wall].trigger;
			if (!valid_trigger(snapshot_, root))
				continue;
			const int mode = view->door_station_mode(view->user, root);
			if (!mode)
				continue;
			door_station station{ wall, mode, {} };
			for (const auto &link : snapshot_.topology.triggers[root].links) {
				if (!valid_segment(snapshot_, link.segment) || link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES) {
					station.children.clear();
					break;
				}
				const int marker = snapshot_.topology.segments[link.segment].sides[link.side].wall;
				if (!valid_wall(snapshot_, marker) || !valid_trigger(snapshot_, snapshot_.state.walls[marker].trigger)) {
					station.children.clear();
					break;
				}
				const int child = snapshot_.state.walls[marker].trigger;
				if (snapshot_.topology.triggers[child].raw_type != 29)
					station.children.push_back(child);
			}
			if (!station.children.empty())
				stations.push_back(std::move(station));
		}
		return stations;
	}

	void apply_station(const door_station &station)
	{
		// An operating station can close a door opened by the previous one.
		// The wall states carry its result. Remembering a persistent fired
		// opener here would allow passage after the same door closes again.
		for (int child : station.children)
			apply_navigation_wall_actions(snapshot_, state_.progress, snapshot_.topology.triggers[child], child);
	}

	bool cross_door_station(const door_station &station)
	{
		const auto &source = snapshot_.topology.walls[station.wall];
		const auto &edge = snapshot_.topology.segments[source.segment].sides[source.side];
		if (!valid_segment(snapshot_, edge.child) || edge.clearance_radius < query_.navigator.radius)
			return false;
		auto crossing = query_;
		crossing.navigator.blocked_entry_sides[source.segment] &= ~(1u << source.side);
		if (evaluate_route_edge(snapshot_, crossing, state_.progress, source.segment, source.side).progress_cost != LEVEL_METADATA_ROUTE_EDGE_PASSABLE)
			return false;
		const auto approach = path_to_position(source.segment, source.target, false, false);
		if (!approach.reached || crosses_transport(approach) || !accumulate_path(approach))
			return false;
		route_semantic_step step;
		step.kind = route_semantic_step_kind::trigger;
		step.activation = route_activation_kind::fly_through_trigger;
		step.segment = source.segment;
		step.side = source.side;
		step.wall = static_cast<int>(station.wall);
		step.trigger = snapshot_.state.walls[station.wall].trigger;
		step.trigger_raw_type = snapshot_.topology.triggers[step.trigger].raw_type;
		step.label = "Cross door-control station after its doors settle";
		step.label_position = source.target;
		step.aim_position = snapshot_.topology.segments[edge.child].center;
		if (!append_step(std::move(step)))
			return false;
		apply_station(station);
		state_.progress.current_segment = edge.child;
		state_.progress.current_position = snapshot_.topology.segments[edge.child].center;
		return true;
	}

	bool approach_through_stations(const route_target &target, const std::vector<door_station> &stations)
	{
		if (stations.empty())
			return false;
		std::queue<dependency_state> pending;
		pending.push(state_);
		std::set<std::pair<int, std::vector<unsigned char>>> seen;
		while (!pending.empty() && seen.size() < 64 && consume_analysis_work(visibility_, snapshot_.topology.segments.size())) {
			auto start = std::move(pending.front());
			pending.pop();
			state_ = start;
			const auto reached = search_routes(snapshot_, query_, state_.progress, false);
			if (reached.nodes[target.segment].reachable) {
				const auto path = path_to_position(target.segment, target.position, false, false);
				if (path.reached && !crosses_transport(path) && accumulate_path(path)) {
					state_.progress.current_segment = target.segment;
					state_.progress.current_position = target.position;
					return true;
				}
			}
			for (const auto &station : stations) {
				const auto &surface = snapshot_.topology.walls[station.wall];
				if (station.mode != 1 || !reached.nodes[surface.segment].reachable)
					continue;
				state_ = start;
				if (cross_door_station(station) && seen.emplace(state_.progress.current_segment, state_.progress.wall_opened).second)
					pending.push(state_);
			}
		}
		return false;
	}

	// Each station is outside the cycling doorway. Visit every possible
	// placement, firing only if the named robot is present. Mark its removal
	// after the sweep, so no choice of the native RNG can bypass an owner.
	bool check_robot_firing_lane(int owner, int room, const route_position &target,
	                             const std::vector<int> &windows, int locked_wall)
	{
		const auto *view = visibility_.native_recovery_view;
		for (const auto &edge : snapshot_.topology.segments[room].sides) {
			if (!valid_wall(snapshot_, edge.wall) || windows[edge.wall] <= 0 ||
			    !valid_segment(snapshot_, edge.child) || edge.reverse_side < 0 || edge.reverse_side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const auto &stance = snapshot_.topology.segments[edge.child].center;
			const auto path = path_to_position(edge.child, stance, false, false);
			if (!path.reached || crosses_transport(path) || !consume_analysis_work(visibility_) ||
			    !view->recurring_door_shot(view->user, edge.child, edge.reverse_side, room, target.value.data(), windows[edge.wall]) ||
			    !accumulate_path(path))
				continue;
			state_.progress.current_segment = edge.child;
			state_.progress.current_position = stance;
			route_semantic_step step;
			step.kind = route_semantic_step_kind::trigger;
			step.activation = route_activation_kind::check_robot_firing_lane;
			step.segment = room;
			step.wall = edge.wall;
			step.side = snapshot_.topology.walls[edge.wall].side;
			step.key_carrier_object = owner;
			step.aim_position = step.label_position = target;
			step.label = "Fire on the marked robot if it appears in the open doorway";
			const auto &door = snapshot_.topology.walls[locked_wall];
			step.opened_links.push_back({ door.segment, door.side, locked_wall });
			return append_step(std::move(step));
		}
		return false;
	}

	bool clear_recurring_gate_owner(const std::vector<int> &windows)
	{
		const auto *view = visibility_.native_recovery_view;
		const auto initial = state_;
		const auto reached = search_routes(snapshot_, query_, state_.progress, false);
		std::set<int> attempted;
		for (const auto &opening : snapshot_.state.object_removal_openings) {
			if (opening.action != route_trigger_kind::unlock_door || opening.countdown_seconds ||
			    !valid_wall(snapshot_, opening.wall) || !route_progress_wall_locked(snapshot_, initial.progress, opening.wall))
				continue;
			const auto &gate = snapshot_.topology.walls[opening.wall];
			if (!valid_segment(snapshot_, gate.segment) || gate.side < 0 || gate.side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const int child = snapshot_.topology.segments[gate.segment].sides[gate.side].child;
			if (!valid_segment(snapshot_, child) || reached.nodes[gate.segment].reachable == reached.nodes[child].reachable)
				continue;
			const int owner = opening.owner;
			if (owner < 0 || static_cast<std::size_t>(owner) >= snapshot_.state.objects.size() || !attempted.insert(owner).second)
				continue;
			const auto &robot = snapshot_.state.objects[owner];
			if (robot.kind != route_object_kind::robot || robot.boss || robot.companion || robot.should_be_dead)
				continue;
			int rooms[LEVEL_METADATA_MAX_ROUTE_LINKS];
			const int count = view->robot_placements(view->user, owner, rooms, LEVEL_METADATA_MAX_ROUTE_LINKS);
			if (count < 1 || count > LEVEL_METADATA_MAX_ROUTE_LINKS)
				continue;
			state_ = initial;
			bool checked = true;
			for (int i = 0; i < count; ++i) {
				if (!valid_segment(snapshot_, rooms[i]) ||
				    !check_robot_firing_lane(owner, rooms[i], count == 1 && robot.segment == rooms[i] ? robot.position : snapshot_.topology.segments[rooms[i]].center, windows, opening.wall)) {
					checked = false;
					break;
				}
			}
			if (!checked)
				continue;
			route_semantic_step confirmed;
			confirmed.kind = route_semantic_step_kind::trigger;
			confirmed.activation = route_activation_kind::destroy_gate_robot;
			confirmed.segment = state_.progress.current_segment;
			confirmed.key_carrier_object = owner;
			confirmed.label_position = state_.progress.current_position;
			confirmed.label = "Confirm the marked gate robot was destroyed during the sweep";
			if (append_step(std::move(confirmed)))
				return true;
		}
		state_ = initial;
		return false;
	}

	bool return_through_recurring_gates(int root, std::size_t back, int travel, route_plan_result &best)
	{
		const auto *view = visibility_.native_recovery_view;
		if (!view || !view->recurring_firing_windows || !view->robot_placements || !view->recurring_door_shot)
			return false;
		std::vector<int> windows(snapshot_.state.walls.size());
		const bool recurring = view->recurring_firing_windows(view->user, root, windows.data(), static_cast<int>(windows.size()));
		if (!recurring)
			return false;
		while (consume_analysis_work(visibility_, snapshot_.topology.segments.size()) && clear_recurring_gate_owner(windows)) {
			const auto cleared = state_;
			if (state_.steps.size() > best.steps.size()) {
				state_.problem = "remaining transported gate owners unresolved";
				best = make_plan_result(route_plan_status::partial);
				state_ = cleared;
			}
			if (enter_convergent_transport(back, travel))
				return true;
			state_ = cleared;
		}
		return false;
	}

	struct transport_portal {
		std::size_t wall;
		int child, opening, disabled;
	};

	void survey_hub_excursions(dependency_state hub, route_plan_result &best)
	{
		const auto *view = visibility_.native_recovery_view;
		std::vector<transport_portal> outward, returns;
		std::vector<unsigned char> avoid(snapshot_.state.walls.size());
		for (std::size_t gate = 0; gate < snapshot_.state.walls.size(); ++gate) {
			if (snapshot_.state.walls[gate].contact_destination != -2)
				continue;
			int opening = -1, disabled = -1;
			const int child = view->contact_master_transport_trigger(view->user, static_cast<int>(gate), &opening, &disabled, avoid.data(), static_cast<int>(avoid.size()));
			if (child >= 0)
				(opening < 0 ? outward : returns).push_back({ gate, child, opening, disabled });
		}
		auto conservative = query_;
		auto &blocked = conservative.navigator.blocked_entry_sides;
		blocked.resize(snapshot_.topology.segments.size());
		for (std::size_t i = 0; i < avoid.size(); ++i) {
			if (!avoid[i])
				continue;
			const auto &wall = snapshot_.topology.walls[i];
			if (!valid_segment(snapshot_, wall.segment) || wall.side < 0 || wall.side >= LEVEL_METADATA_MAX_SIDES)
				return;
			blocked[wall.segment] |= 1u << wall.side;
		}
		const auto stations = find_door_stations();
		for (const auto &station : stations) {
			if (station.mode != 1)
				continue;
			const auto &surface = snapshot_.topology.walls[station.wall];
			blocked[surface.segment] |= 1u << surface.side;
		}
		dependency_planner excursions(snapshot_, conservative, hub.progress, visibility_, switch_guidance_graph_);
		excursions.trace_hub_excursions(std::move(hub), best, outward, returns, stations);
	}

	bool escape_landing_chamber(const route_target &boss, const route_topology_trigger &travel)
	{
		const auto *view = visibility_.native_recovery_view;
		if (!view || !view->chamber_departure || travel.links.empty() || travel.links.size() > LEVEL_METADATA_MAX_ROUTE_LINKS)
			return false;
		const auto at_source = state_;
		std::vector<level_metadata_landing_departure> alternatives;
		dependency_state representative;
		for (const auto &landing : travel.links) {
			if (!valid_segment(snapshot_, landing.segment) || landing.side < 0 || landing.side >= LEVEL_METADATA_MAX_SIDES)
				return false;
			const auto &contact = snapshot_.topology.segments[landing.segment].sides[landing.side];
			if (!valid_segment(snapshot_, contact.child) || !valid_wall(snapshot_, contact.wall))
				return false;
			bool escaped = false;
			for (int face = 0; face < LEVEL_METADATA_MAX_SIDES; ++face) {
				const auto &edge = snapshot_.topology.segments[contact.child].sides[face];
				if (!valid_segment(snapshot_, edge.child) || !consume_analysis_work(visibility_) ||
				    !view->chamber_departure(view->user, landing.segment, landing.side, face))
					continue;
				state_ = at_source;
				state_.progress.current_segment = edge.child;
				state_.progress.current_position = snapshot_.topology.segments[edge.child].center;
				// The native shutter is closed again in the snapshot. The
				// rest of this path must remain usable after the window ends.
				const auto path = path_to_position(boss.segment, boss.position, false, false);
				if (!path.reached || crosses_transport(path) || !accumulate_path(path))
					continue;
				state_.progress.current_segment = boss.segment;
				state_.progress.current_position = boss.position;
				if (alternatives.empty())
					representative = state_;
				alternatives.push_back({ landing.segment, landing.side, snapshot_.state.walls[contact.wall].trigger, contact.child, face, edge.child });
				escaped = true;
				break;
			}
			if (!escaped)
				return false;
		}
		state_ = std::move(representative);
		state_.steps.back().label = "Enter teleporter, then fly straight through the timed chamber";
		state_.steps.back().landing_departures = std::move(alternatives);
		return true;
	}

	bool finish_hub_route(const dependency_state &hub, route_plan_result &best)
	{
		const auto *view = visibility_.native_recovery_view;
		if (!view || view->control_center_countdown_seconds <= 0 || visibility_.normal_player_speed <= 0)
			return false;
		const route_target *last = nullptr;
		for (const int owner : snapshot_.state.required_objectives) {
			if (std::any_of(hub.steps.begin(), hub.steps.end(), [&](const auto &step) {
				    return step.activation == route_activation_kind::destroy_boss && step.key_carrier_object == owner;
			    }))
				continue;
			const auto found = std::find_if(targets_.bosses.begin(), targets_.bosses.end(), [&](const auto &target) { return target.object == owner; });
			if (last || found == targets_.bosses.end())
				return false;
			last = &*found;
		}
		if (!last)
			return false;
		for (std::size_t wall = 0; wall < snapshot_.state.walls.size(); ++wall) {
			const auto &gate = snapshot_.state.walls[wall];
			if (gate.contact_destination != LEVEL_METADATA_ROUTE_MULTIPLE_LANDINGS ||
			    !valid_trigger(snapshot_, gate.trigger) || snapshot_.topology.triggers[gate.trigger].raw_type != 14)
				continue;
			state_ = hub;
			if (!approach_transport_contact(wall, gate.trigger) ||
			    !escape_landing_chamber(*last, snapshot_.topology.triggers[gate.trigger]) ||
			    !append_target_step(route_semantic_step_kind::boss, *last, "Boss robot"))
				continue;
			const auto defeated = state_;
			destroy_control_center();
			const auto countdown = state_;
			const double allowance = view->control_center_countdown_seconds *
			                         static_cast<double>(visibility_.normal_player_speed) / (2 * LEVEL_METADATA_FIX_SCALE);
			for (const auto &exit : targets_.exits) {
				state_ = countdown;
				if (!prepare_exit_access(exit) || state_.unresolved_action || state_.steps.size() != countdown.steps.size())
					continue;
				const auto position = exit_activation_position(snapshot_, exit);
				const auto path = path_to_position(exit.segment, position, false, false);
				if (!path.reached || crosses_transport(path) || path.distance >= allowance ||
				    !accumulate_path(path) || state_.unresolved_action)
					continue;
				state_.progress.current_segment = exit.segment;
				state_.progress.current_position = position;
				if (append_target_step(route_semantic_step_kind::exit, exit, "Exit")) {
					best = make_plan_result(route_plan_status::ok);
					return true;
				}
			}
			state_ = defeated;
			state_.problem = "escape from final transported boss unresolved";
			if (state_.steps.size() > best.steps.size())
				best = make_plan_result(route_plan_status::partial);
		}
		return false;
	}

	// Transported sectors can overlap spatially while belonging to distinct mines.
	std::vector<bool> transport_sector(int start) const
	{
		std::vector<bool> in_world(snapshot_.topology.segments.size());
		std::vector<int> world{ start };
		in_world[world.front()] = true;
		for (std::size_t i = 0; i < world.size(); ++i) {
			for (const auto &side : snapshot_.topology.segments[world[i]].sides) {
				if (!valid_segment(snapshot_, side.child) || in_world[side.child] ||
				    (valid_wall(snapshot_, side.wall) && snapshot_.state.walls[side.wall].contact_destination != -1))
					continue;
				in_world[side.child] = true;
				world.push_back(side.child);
			}
		}
		return in_world;
	}

	bool approach_sector_counted_gate(const dependency_state &landed, const std::vector<bool> &in_world,
	                                  const route_target &target)
	{
		state_ = landed;
		bool approached = false;
		const bool previous_access = allow_counted_gate_access_;
		allow_counted_gate_access_ = true;
		approached = move_to_target(target.segment, target.position, 0);
		allow_counted_gate_access_ = previous_access;
		if (!approached) {
			for (const auto &counter : snapshot_.state.counted_gate_openings) {
				if (counter.timed_master >= 0 || counter.owners.empty() ||
				    !valid_trigger(snapshot_, counter.opening))
					continue;
				const int owner = counter.owners.front();
				if (owner < 0 || static_cast<std::size_t>(owner) >= snapshot_.state.objects.size())
					continue;
				const int sector = snapshot_.state.objects[owner].segment;
				if (!valid_segment(snapshot_, sector) || !in_world[sector])
					continue;
				for (const auto &link : snapshot_.topology.triggers[counter.opening].links) {
					state_ = landed;
					if (try_counted_gate_access(link.segment, link.side, 0) && !state_.unresolved_action &&
					    move_to_target(target.segment, target.position, 0)) {
						approached = true;
						break;
					}
				}
				if (approached)
					break;
			}
		}
		return approached;
	}

	bool approach_sector_keys(const dependency_state &landed, const std::vector<bool> &in_world, const route_target &target)
	{
		bool approached = false;
		const bool expanded = expand_firing_search_;
		expand_firing_search_ = true;
		auto keyed = landed;
		keyed.key_gate_recovery = true;
		for (int pass = 0; pass < 3 && !approached; ++pass) {
			const int initial_keys = keyed.progress.key_mask;
			for (int key = 0; key < 3 && !approached; ++key) {
				if (keyed.progress.key_mask & (1 << key))
					continue;
				for (const auto &item : targets_.keys[key]) {
					if (!valid_segment(snapshot_, item.segment) || !in_world[item.segment])
						continue;
					state_ = keyed;
					bool acquired = acquire_key(key, 0);
					if (!acquired) {
						state_ = keyed;
						acquired = try_robot_gate_access(item, true) && acquire_key(key, 0);
					}
					if (!acquired || state_.unresolved_action)
						continue;
					keyed = state_;
					approached = move_primary_with_key_recovery(target);
					break;
				}
			}
			if (keyed.progress.key_mask == initial_keys)
				break;
		}
		expand_firing_search_ = expanded;
		return approached;
	}

	bool approach_sector_boss(const dependency_state &landed, const std::vector<bool> &in_world,
	                          const route_target &target, const std::vector<door_station> &stations)
	{
		state_ = landed;
		const auto approach = path_to_position(target.segment, target.position, false, false);
		if (approach.reached && !crosses_transport(approach) && accumulate_path(approach)) {
			state_.progress.current_segment = target.segment;
			state_.progress.current_position = target.position;
		} else {
			state_ = landed;
			bool approached = move_primary_with_key_recovery(target);
			if (!approached) {
				state_ = landed;
				approached = try_robot_gate_access(target, true);
			}
			if (!approached && !snapshot_.state.counted_gate_openings.empty())
				approached = approach_sector_counted_gate(landed, in_world, target);
			if (!approached)
				approached = approach_sector_keys(landed, in_world, target);
			if (!approached) {
				state_ = landed;
				approached = approach_through_stations(target, stations);
			}
			if (!approached || state_.unresolved_action ||
			    crosses_transport(state_.pending_path) ||
			    std::any_of(state_.steps.begin() + landed.steps.size(), state_.steps.end(), [&](const auto &step) {
				    return crosses_transport(step.path) || step.activation == route_activation_kind::enter_teleport ||
				           (step.activation == route_activation_kind::shoot_switch &&
				            step.switch_shot_quality != LEVEL_METADATA_SWITCH_SHOT_CONFIRMED &&
				            step.switch_shot_quality != LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP);
			    }))
				return false;
		}
		return true;
	}

	void trace_hub_excursions(dependency_state hub, route_plan_result &best, const std::vector<transport_portal> &outward,
	                          const std::vector<transport_portal> &returns, const std::vector<door_station> &stations)
	{
		state_ = hub;
		for (const auto &station : stations)
			if (station.mode == 2)
				apply_station(station);
		hub = state_;
		std::vector<int> used;
		for (;;) {
			bool advanced = false;
			for (const auto &gate : outward) {
				const int root = snapshot_.state.walls[gate.wall].trigger;
				if (std::find(used.begin(), used.end(), root) != used.end())
					continue;
				state_ = hub;
				if (!enter_convergent_transport(gate.wall, gate.child))
					continue;
				const auto landed = state_;
				const auto in_world = transport_sector(landed.progress.current_segment);
				for (const auto &target : targets_.bosses) {
					if (std::find(snapshot_.state.required_objectives.begin(), snapshot_.state.required_objectives.end(), target.object) ==
					        snapshot_.state.required_objectives.end() ||
					    std::any_of(hub.steps.begin(), hub.steps.end(), [&](const auto &step) {
						    return step.activation == route_activation_kind::destroy_boss && step.key_carrier_object == target.object;
					    }))
						continue;
					if (!valid_segment(snapshot_, target.segment) || !in_world[target.segment])
						continue;
					if (!approach_sector_boss(landed, in_world, target, stations))
						continue;
					if (!append_target_step(route_semantic_step_kind::boss, target, "Boss robot"))
						continue;
					auto defeated = state_;
					state_.problem = "onward route from transported objective unresolved";
					if (state_.steps.size() > best.steps.size())
						best = make_plan_result(route_plan_status::partial);
					for (const auto &back : returns) {
						state_ = defeated;
						if (back.disabled != root)
							continue;
						if (!enter_convergent_transport(back.wall, back.child)) {
							state_ = defeated;
							if (!return_through_recurring_gates(root, back.wall, back.child, best))
								continue;
						}
						if (!route_progress_apply_trigger(snapshot_, state_.progress, back.opening))
							continue;
						used.push_back(root);
						hub = state_;
						state_.problem = "remaining hub objectives unresolved";
						if (state_.steps.size() > best.steps.size())
							best = make_plan_result(route_plan_status::partial);
						advanced = true;
						break;
					}
					if (advanced)
						break;
				}
				if (advanced)
					break;
			}
			if (!advanced || !consume_analysis_work(visibility_))
				break;
		}
		finish_hub_route(hub, best);
	}

	route_plan_result plan_after_shooting_guided_door()
	{
		if (!initialize_route()) return finish_partial("route start unavailable");
		shoot_door_before_guided_ = true;
		const bool opened = open_gate_toward_objective(true, true);
		shoot_door_before_guided_ = false;
		if (!opened) return finish_partial("guided launch door unavailable");
		return plan_end_level();
	}
	route_plan_result plan_after_guided_frontier()
	{
		if (state_.steps.empty() && !initialize_route())
			return finish_partial("route start unavailable");
		state_.guided_frontier_recovery = true;
		for (const auto &step : state_.steps)
			if (step.activation == route_activation_kind::destroy_boss ||
			    step.activation == route_activation_kind::destroy_key_carrier ||
			    step.activation == route_activation_kind::destroy_reactor)
				for (const auto &opening : snapshot_.state.object_removal_openings)
					if (opening.owner == step.key_carrier_object && opening.action == route_trigger_kind::illusory_wall &&
					    valid_wall(snapshot_, opening.wall))
						apply_object_opening(opening);
		int opened = 0;
		while (opened < 8 && !(visibility_.analysis_budget && visibility_.analysis_budget->exhausted) &&
		       open_gate_toward_objective(true, true))
			++opened;
		if (!opened)
			return finish_partial("no reachable guided switch on the objective frontier");
		return plan_end_level();
	}

	// Use only the finite loose packs on the reachable side of a reactor
	// grate. Each sortie consumes one original object, within its slot cap.
	route_plan_result plan_reactor_from_stock_packs()
	{
		const auto *view = visibility_.native_recovery_view;
		const auto &core = targets_.reactor;
		if (!view || !view->reactor_pack || !view->reactor_shot || !targets_.reactor_found ||
		    !targets_.bosses.empty() || targets_.required_key_mask || view->control_center_countdown_seconds <= 0 ||
		    visibility_.normal_player_speed <= 0 || snapshot_.state.control_center_destroyed ||
		    !valid_segment(snapshot_, core.segment) ||
		    std::any_of(snapshot_.state.required_objectives.begin(), snapshot_.state.required_objectives.end(),
		                [&](int id) { return id != core.object; }) ||
		    !initialize_route())
			return {};
		auto access_query = query_;
		access_query.navigator.opens_hidden_doors_by_contact = true;
		access_query.progression.can_destroy_blastable_walls = false;
		const auto access = search_routes(snapshot_, access_query, state_.progress, false);
		if (!access.problem.empty() || access.nodes[core.segment].reachable ||
		    std::none_of(targets_.exits.begin(), targets_.exits.end(), [&](const auto &exit) {
			    return valid_segment(snapshot_, exit.segment) && access.nodes[exit.segment].reachable &&
			           exit.side >= 0 && exit.side < LEVEL_METADATA_MAX_SIDES &&
			           snapshot_.state.segments[exit.segment].sides[exit.side].control_center_link;
		    }))
			return {};

		struct firing_position {
			int room = -1, retreat = -1;
			level_metadata_reactor_shot shot{};
		};
		struct supply {
			int object;
			level_metadata_reactor_pack pack;
		};
		std::vector<supply> supplies;
		std::map<int, firing_position> profiles;
		int64_t threshold = 0, total = 0;
		for (int id = 0; id < static_cast<int>(snapshot_.state.objects.size()); ++id) {
			const auto &item = snapshot_.state.objects[id];
			level_metadata_reactor_pack pack{};
			if (item.kind != route_object_kind::powerup || item.should_be_dead || !item.position.valid ||
			    !valid_segment(snapshot_, item.segment) || !access.nodes[item.segment].reachable ||
			    !view->reactor_pack(view->user, id, &pack) || !pack.name ||
			    pack.rounds <= 0 || pack.rounds > pack.capacity)
				continue;
			auto entry = profiles.emplace(pack.slot, firing_position{});
			auto &firing = entry.first->second;
			if (entry.second) {
				for (int room = 0; room < view->num_segments; ++room) {
					if (!access.nodes[room].reachable)
						continue;
					level_metadata_reactor_shot candidate{};
					if (view->reactor_shot(view->user, core.object, room, pack.slot, &candidate) &&
					    candidate.damage > firing.shot.damage) {
						firing.shot = candidate;
						firing.room = room;
					}
				}
				if (firing.room >= 0 && pack.blast_radius > 0) {
					const auto &from = snapshot_.topology.segments[firing.room].center;
					const double clearance = (pack.blast_radius + 2.0 * view->navigator_radius) / 65536.0 + 12.0;
					double nearest = std::numeric_limits<double>::max();
					for (int room = 0; room < view->num_segments; ++room) {
						const auto &center = snapshot_.topology.segments[room].center;
						if (!access.nodes[room].reachable || !center.valid ||
						    point_distance(core.position, center) <= 2 * clearance)
							continue;
						const double distance = point_distance(from, center);
						if (distance < nearest) {
							firing.retreat = room;
							nearest = distance;
						}
					}
					if (firing.retreat < 0)
						firing.room = -1;
				}
			}
			if (firing.room < 0)
				continue;
			threshold = firing.shot.core_shields;
			total += static_cast<int64_t>(pack.rounds) * firing.shot.damage;
			supplies.push_back({ id, pack });
		}
		if (threshold <= 0 || total <= threshold)
			return {};
		// Consume missiles before proximity bombs, which require a retreat
		// after every drop. Each pack is charged just once.
		std::stable_sort(supplies.begin(), supplies.end(), [&](const supply &a, const supply &b) {
			const bool drop_a = a.pack.blast_radius > 0, drop_b = b.pack.blast_radius > 0;
			if (drop_a != drop_b)
				return !drop_a;
			const auto &objects = snapshot_.state.objects;
			return access.nodes[objects[a.object].segment].distance < access.nodes[objects[b.object].segment].distance;
		});
		size_t countdown_start = 0;
		for (const auto &supply : supplies) {
			const auto &item = snapshot_.state.objects[supply.object];
			const auto &firing = profiles.at(supply.pack.slot);
			if (!move_to_target(item.segment, item.position, 0) || state_.unresolved_action)
				return {};
			route_semantic_step pickup;
			pickup.kind = route_semantic_step_kind::powerup;
			pickup.activation = route_activation_kind::pickup_powerup;
			pickup.key_carrier_object = supply.object;
			pickup.segment = item.segment;
			pickup.aim_position = pickup.label_position = item.position;
			pickup.label = std::string("Collect ") + supply.pack.name;
			if (!append_step(std::move(pickup)))
				return {};
			route_position stance, aim;
			std::copy_n(firing.shot.stance, 3, stance.value.begin());
			std::copy_n(firing.shot.aim, 3, aim.value.begin());
			stance.valid = aim.valid = true;
			int remaining = supply.pack.rounds;
			while (remaining && threshold >= 0) {
				if (!move_to_target(firing.room, stance, 0) || state_.unresolved_action)
					return {};
				const int shots = firing.retreat >= 0 ? 1 : static_cast<int>(std::min<int64_t>(remaining, threshold / firing.shot.damage + 1));
				route_semantic_step volley;
				volley.kind = route_semantic_step_kind::reactor;
				volley.activation = route_activation_kind::fire_reactor_missile;
				volley.key_carrier_object = core.object;
				volley.segment = core.segment;
				volley.aim_position = aim;
				volley.label_position = core.position;
				volley.label = firing.retreat >= 0 ? "Drop a proximity bomb at the grate and withdraw" : std::string("Fire ") + std::to_string(shots) + " " + supply.pack.name + " at the reactor grate";
				if (!append_step(std::move(volley)))
					return {};
				remaining -= shots;
				threshold -= static_cast<int64_t>(shots) * firing.shot.damage;
				if (threshold < 0) {
					// The countdown can start as soon as the last round lands.
					// An earlier manual opening may have closed by this point.
					countdown_start = state_.steps.size();
					auto &manual = state_.progress.opened_hidden_walls;
					std::fill(manual.begin(), manual.end(), 0);
				}
				if (firing.retreat >= 0) {
					const auto &safe = snapshot_.topology.segments[firing.retreat].center;
					if (!move_to_target(firing.retreat, safe, 0) || state_.unresolved_action)
						return {};
					route_semantic_step retreat;
					retreat.kind = route_semantic_step_kind::reactor;
					retreat.activation = route_activation_kind::fire_reactor_missile;
					retreat.segment = firing.retreat;
					retreat.key_carrier_object = core.object;
					retreat.label_position = retreat.aim_position = safe;
					retreat.label = "Withdraw beyond the blast and wait for the proximity bomb";
					if (!append_step(std::move(retreat)))
						return {};
				}
			}
			if (threshold < 0)
				break;
		}
		if (threshold >= 0)
			return {};
		destroy_control_center();
		const auto after_core = state_;
		const double allowance = static_cast<double>(visibility_.normal_player_speed) * view->control_center_countdown_seconds / (2 * 65536.0);
		for (const auto &exit : targets_.exits) {
			state_ = after_core;
			if (!valid_segment(snapshot_, exit.segment) || exit.side < 0 || exit.side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const auto &face = snapshot_.state.segments[exit.segment].sides[exit.side];
			if (!face.exit_trigger || !face.control_center_link || !prepare_exit_access(exit) ||
			    !move_to_target(exit.segment, exit_activation_position(snapshot_, exit), 0) || state_.unresolved_action ||
			    !append_target_step(route_semantic_step_kind::exit, exit, "Exit"))
				continue;
			double distance = 0;
			for (size_t i = countdown_start; i < state_.steps.size(); ++i) {
				if (crosses_transport(state_.steps[i].path)) {
					distance = allowance;
					break;
				}
				distance += state_.steps[i].distance_from_previous;
			}
			if (distance < allowance)
				return make_plan_result(route_plan_status::ok);
		}
		return {};
	}

	route_plan_result plan_reactor_from_return_side(const route_path_result &one_way_approach)
	{
		const auto *view = visibility_.native_recovery_view;
		const auto &reactor = targets_.reactor;
		if (!view || view->control_center_countdown_seconds <= 0 || visibility_.normal_player_speed <= 0 ||
		    one_way_approach.segments.size() < 2 || one_way_approach.sides.empty() ||
		    one_way_approach.terminal_segment != reactor.segment || !initialize_route())
			return {};
		const int stance = one_way_approach.segments[one_way_approach.segments.size() - 2];
		const int side = one_way_approach.sides.back();
		if (!valid_segment(snapshot_, stance) || side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
			return {};
		const auto &entry = snapshot_.topology.segments[stance].sides[side];
		if (entry.child != reactor.segment || entry.wall >= 0 || entry.reverse_side < 0 ||
		    entry.reverse_side >= LEVEL_METADATA_MAX_SIDES ||
		    evaluate_route_edge(snapshot_, query_, state_.progress, reactor.segment, entry.reverse_side).progress_cost !=
		        LEVEL_METADATA_ROUTE_EDGE_BLOCKED)
			return {};

		const auto firing = visible_path_to_target(reactor, stance);
		if (!firing.reached || crosses_transport(firing) || !accumulate_path(firing))
			return {};
		state_.progress.current_segment = stance;
		state_.progress.current_position = firing.terminal_position;
		if (!append_target_step(route_semantic_step_kind::reactor, reactor, "Reactor"))
			return {};
		destroy_control_center();
		return plan_countdown_escape(*view);
	}

	route_plan_result plan_countdown_escape(const level_metadata_scan_view &view)
	{
		const auto before_exit = state_;
		const double allowance = static_cast<double>(visibility_.normal_player_speed) *
		                         view.control_center_countdown_seconds / (2 * 65536.0);
		for (const auto &exit : targets_.exits) {
			if (!valid_segment(snapshot_, exit.segment) || exit.side < 0 || exit.side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const auto &face = snapshot_.state.segments[exit.segment].sides[exit.side];
			if (!face.exit_trigger || !face.control_center_link)
				continue;
			state_ = before_exit;
			const auto target = exit_activation_position(snapshot_, exit);
			const auto escape = path_to_position(exit.segment, target, false, false);
			if (escape.reached && !crosses_transport(escape) && escape.distance < allowance &&
			    prepare_exit_access(exit) && move_to_target(exit.segment, target, 0) &&
			    !state_.unresolved_action && state_.steps.size() == before_exit.steps.size() &&
			    append_target_step(route_semantic_step_kind::exit, exit, "Exit"))
				return make_plan_result(route_plan_status::ok);
		}
		return {};
	}

	route_plan_result plan_exposed_reactor()
	{
		const auto *view = visibility_.native_recovery_view;
		const auto &reactor = targets_.reactor;
		if (!view || !view->reactor_shot_in_room || !targets_.reactor_found || !reactor.position.valid ||
		    view->control_center_countdown_seconds <= 0 || visibility_.normal_player_speed <= 0 ||
		    !targets_.bosses.empty() || state_.unresolved_action || !valid_segment(snapshot_, reactor.segment) ||
		    std::any_of(snapshot_.state.required_objectives.begin(), snapshot_.state.required_objectives.end(),
		                [&](int owner) { return owner != reactor.object; })) return {};
		if (!initialize_route()) return {};
		const auto nav = search_routes(snapshot_, query_, state_.progress, false);
		if (nav.nodes[reactor.segment].reachable || std::none_of(targets_.exits.begin(), targets_.exits.end(),
		                                                         [&](const auto &e) { return valid_segment(snapshot_, e.segment) && nav.nodes[e.segment].reachable; })) return {};
		const auto initial = state_;
		auto rooms = nav.visit_order;
		const auto count = (std::min) (rooms.size(), std::size_t{ 32 });
		std::partial_sort(rooms.begin(), rooms.begin() + count, rooms.end(), [&](int a, int b) {
			const auto da = point_distance(snapshot_.topology.segments[a].center, reactor.position);
			const auto db = point_distance(snapshot_.topology.segments[b].center, reactor.position);
			return da == db ? a < b : da < db;
		});
		for (std::size_t i = 0; i < count; ++i) {
			state_ = initial;
			const int room = rooms[i];
			route_position pose{}, aim{};
			if (!consume_analysis_work(visibility_, 1) || !view->reactor_shot_in_room(view->user, room, reactor.object, pose.value.data(), aim.value.data())) continue;
			pose.valid = aim.valid = true;
			const auto path = path_to_position(room, pose, false, false);
			if (!path.reached || crosses_transport(path) || !accumulate_path(path) || state_.unresolved_action) continue;
			state_.progress.current_segment = room;
			state_.progress.current_position = pose;
			if (!append_target_step(route_semantic_step_kind::reactor, reactor, "Reactor")) continue;
			state_.steps.back().aim_position = aim;
			destroy_control_center();
			auto escape = plan_countdown_escape(*view);
			if (escape.status == route_plan_status::ok) return escape;
		}
		state_ = initial;
		return {};
	}

	// The ship can already reach a crossing whose only useful effect is to
	// expose a firing corridor. Check the exact wall before planning that detour.
	bool prepare_guided_key_switch(int key)
	{
		const auto *view = visibility_.native_recovery_view;
		if (!view || !view->guided_route_after_open_wall || !visibility_.guided_route_nearby_interior)
			return false;
		const auto initial = state_;
		const auto physical = search_routes(snapshot_, query_, initial.progress, false);
		const auto optimistic = search_routes(snapshot_, query_, initial.progress, true);
		for (const auto &target : targets_.keys[key]) {
			const auto path = build_route_path(optimistic, target.segment);
			if (!path.has_obstruction || path.first_obstruction.blocker != route_edge_blocker::trigger)
				continue;
			const int room = path.first_obstruction_segment, side = path.first_obstruction_side;
			for (const auto &panel : discover_trigger_sources(snapshot_, initial.progress, room, side)) {
				if (!valid_wall(snapshot_, panel.source_wall) || !snapshot_.topology.walls[panel.source_wall].shootable_trigger ||
				    !valid_segment(snapshot_, panel.source_segment) || physical.nodes[panel.source_segment].reachable)
					continue;
				for (const auto &boundary : snapshot_.topology.segments[panel.source_segment].sides) {
					if (!valid_segment(snapshot_, boundary.child) || !valid_wall(snapshot_, boundary.wall) ||
					    route_progress_wall_kind(snapshot_, initial.progress, boundary.wall) != route_wall_kind::closed)
						continue;
					for (int trigger = 0; trigger < static_cast<int>(snapshot_.topology.triggers.size()); ++trigger) {
						const auto &action = snapshot_.topology.triggers[trigger];
						if (action.links.empty() || action.actions.size() != 1 || !action.has_action(route_trigger_kind::open_wall) ||
						    !trigger_targets_wall(snapshot_, trigger, boundary.wall) || !trigger_effect_needed(snapshot_, initial.progress, trigger))
							continue;
						for (const auto &contact : discover_sources_for_trigger(snapshot_, initial.progress, trigger, false)) {
							if (!valid_segment(snapshot_, contact.source_segment) || !valid_wall(snapshot_, contact.source_wall) ||
							    !physical.nodes[contact.source_segment].reachable ||
							    snapshot_.topology.walls[contact.source_wall].shootable_trigger ||
							    !trigger_source_fits_navigator(snapshot_, query_, contact) ||
							    !snapshot_.state.segments[contact.source_segment].sides[contact.source_side].flyable)
								continue;
							const auto &link = action.links.front();
							const std::vector<route_trigger_source> forced{ contact };
							if (fire_trigger(link.segment, link.side, 0, &forced) && !state_.unresolved_action &&
							    state_.steps.size() > initial.steps.size() && (state_.steps.back().activation == route_activation_kind::fly_through_trigger || state_.steps.back().activation == route_activation_kind::pass_through_trigger) &&
							    route_progress_wall_kind(snapshot_, state_.progress, boundary.wall) == route_wall_kind::open) {
								const auto reachable = search_routes(snapshot_, query_, state_.progress, false);
								guided_missile_route shot{};
								if (view->guided_route_after_open_wall(view->user, panel.source_wall, reachable.visit_order.data(),
								                                       static_cast<int>(reachable.visit_order.size()), boundary.wall, &shot) &&
								    open_guided_frontier(room, side, panel, reachable, &shot) &&
								    acquire_key(key, 0) && !state_.unresolved_action)
									return true;
							}
							state_ = initial;
						}
					}
				}
			}
		}
		return false;
	}

	route_plan_result plan_after_scenery_frontier()
	{
		if (!initialize_route())
			return finish_partial("route start unavailable");
		int opened = 0;
		while (opened < 8 && !(visibility_.analysis_budget && visibility_.analysis_budget->exhausted) &&
		       open_gate_toward_objective(false, opened != 0))
			++opened;
		if (!opened)
			return finish_partial("no reachable scenery switch on the objective frontier");
		if (!snapshot_.state.object_removal_openings.empty()) {
			state_.key_gate_recovery = true;
			for (int key : semantic_key_order_) {
				if (!(semantic_key_mask_ & (1 << key)) || (state_.progress.key_mask & (1 << key))) continue;
				const auto before_key = state_;
				bool acquired = false;
				for (const auto &target : targets_.keys[key]) {
					if (!target.position.valid || !consume_analysis_work(visibility_, snapshot_.topology.segments.size())) continue;
					const auto path = build_route_path(search_routes(snapshot_, query_, state_.progress, true), target.segment);
					if (!path.has_obstruction || path.first_obstruction.blocker != route_edge_blocker::trigger) continue;
					const int room = path.first_obstruction_segment, side = path.first_obstruction_side;
					const auto sources = discover_trigger_sources(snapshot_, state_.progress, room, side);
					for (const auto &source : sources) {
						if (!valid_wall(snapshot_, source.source_wall) ||
						    !snapshot_.topology.walls[source.source_wall].shootable_trigger ||
						    !valid_segment(snapshot_, source.source_segment)) continue;
						state_ = before_key;
						route_target approach;
						approach.segment = source.source_segment;
						approach.position = snapshot_.topology.segments[approach.segment].center;
						const std::vector<route_trigger_source> forced{ source };
						if (try_robot_gate_access(approach, true) && !state_.unresolved_action &&
						    fire_trigger(room, side, 0, &forced) && !state_.unresolved_action && acquire_key(key, 0)) {
							acquired = true;
							break;
						}
					}
					if (acquired) break;
					state_ = before_key;
				}
				if (!acquired) state_ = before_key;
			}
		}
		for (int key = 0; key < 3; ++key) {
			const int bit = 1 << key;
			if (!(semantic_key_mask_ & bit) || (state_.progress.key_mask & bit))
				continue;
			for (const auto &target : targets_.keys[key])
				if (target.position.valid && !path_to_position(target.segment, target.position, false, false).reached &&
				    try_robot_gate_access(target, true))
					break;
		}
		const auto checked = state_;
		auto route = plan_end_level();
		if (route.status == route_plan_status::ok)
			return route;
		state_ = checked;
		if (!snapshot_.state.object_removal_openings.empty()) {
			state_.key_gate_recovery = true;
			bool gained_key = false;
			for (int key : semantic_key_order_) {
				if ((semantic_key_mask_ & (1 << key)) && !(state_.progress.key_mask & (1 << key)) &&
				    !targets_.keys[key].empty() && acquire_key(key, 0))
					gained_key = true;
			}
			if (gained_key && !state_.unresolved_action) {
				const auto with_key = state_;
				route = plan_end_level();
				if (route.status == route_plan_status::ok) return route;
				state_ = with_key;
				return finish_partial("remaining route after the linked key gate");
			}
		}
		state_ = checked;
		for (int key : semantic_key_order_) {
			if ((semantic_key_mask_ & (1 << key)) && !(state_.progress.key_mask & (1 << key)) &&
			    prepare_guided_key_switch(key)) {
				const auto earned = state_;
				auto continuation = plan_end_level();
				if (continuation.status == route_plan_status::ok)
					return continuation;
				state_ = earned;
				break;
			}
		}
		return finish_partial("scenery switches require a continuous continuation");
	}

	route_plan_result plan_to_offset_trigger_contact()
	{
		if (!initialize_route() || !append_offset_trigger_contact())
			return {};
		return make_plan_result(route_plan_status::partial);
	}

	route_plan_result plan_continuously_after(const route_plan_result &prefix)
	{
		continue_calculated_prefix(prefix);
		state_.progress.current_segment = prefix.progress.current_segment;
		state_.progress.current_position = prefix.progress.current_position;
		return plan_end_level();
	}

	bool append_offset_trigger_contact()
	{
		if (!visibility_.trigger_contact_poses)
			return false;
		const auto reached = search_routes(snapshot_, query_, state_.progress, false);
		const auto initial = state_;
		for (const int room : reached.visit_order) {
			for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
				const auto &edge = snapshot_.topology.segments[room].sides[side];
				if (!valid_segment(snapshot_, edge.child) || reached.nodes[edge.child].reachable ||
				    edge.clearance_radius >= query_.navigator.radius || !valid_wall(snapshot_, edge.wall) ||
				    !snapshot_.state.segments[room].sides[side].flyable ||
				    snapshot_.topology.walls[edge.wall].shootable_trigger)
					continue;
				const auto &wall = snapshot_.state.walls[edge.wall];
				if (wall.contact_destination != -1 || !valid_trigger(snapshot_, wall.trigger) ||
				    snapshot_.state.triggers[wall.trigger].disabled ||
				    !route_trigger_changes_navigation(snapshot_.topology.triggers[wall.trigger]))
					continue;
				route_position start, finish;
				if (!consume_analysis_work(visibility_) ||
				    !visibility_.trigger_contact_poses(visibility_.user, room, side, start, finish))
					continue;
				const auto approach = path_to_position(room, start, false, false);
				if (!approach.reached || crosses_transport(approach) || !accumulate_path(approach)) {
					state_ = initial;
					continue;
				}
				state_.progress.current_segment = room;
				state_.progress.current_position = start;
				route_trigger_source source;
				source.trigger = wall.trigger;
				source.source_wall = edge.wall;
				source.source_segment = room;
				source.source_side = side;
				source.source_position = start;
				if (!append_trigger_step(source)) {
					state_ = initial;
					continue;
				}
				auto &step = state_.steps.back();
				step.activation = route_activation_kind::fly_through_trigger;
				step.label = "Fly-through trigger " + std::to_string(wall.trigger);
				step.aim_position = finish;
				if (!route_progress_apply_trigger(snapshot_, state_.progress, wall.trigger)) {
					state_ = initial;
					continue;
				}
				state_.progress.current_segment = edge.child;
				state_.progress.current_position = finish;
				return true;
			}
		}
		return false;
	}

	route_plan_result plan_exit_target(const route_target &target)
	{
		const auto activation = exit_activation_position(snapshot_, target);
		const auto exit_prefix = state_;
		auto post_primary_key_steps = [&](const dependency_state &candidate) {
			return static_cast<int>(std::count_if(
			    candidate.steps.begin() + exit_prefix.steps.size(),
			    candidate.steps.end(), [](const route_semantic_step &step) {
				    return step.kind == route_semantic_step_kind::key;
			    }));
		};

		const bool conventional_ok =
		    prepare_exit_access(target) &&
		    move_to_target(target.segment, activation, 0) &&
		    append_target_step(
		        route_semantic_step_kind::exit, target, "Exit");
		const auto conventional = state_;
		bool uncollected_key_exists = false;
		for (int key = 0; key < 3; ++key)
			if (!targets_.keys[key].empty() &&
			    !(conventional.progress.key_mask & (1 << key))) {
				uncollected_key_exists = true;
				break;
			}
		if (conventional_ok && !uncollected_key_exists)
			return make_plan_result(route_plan_status::ok);

		/* Some exits hide their key dependency behind post-reactor doors, so
		 * the exit wall alone cannot identify the required key. Probe the exit
		 * from the post-reactor state to discover those dependencies. Keep the
		 * conventional route unless the probe finds additional required keys,
		 * which prevents ordinary routes from accumulating speculative travel. */
		state_ = exit_prefix;
		state_.problem.clear();
		const bool discovered_ok =
		    move_to_target(target.segment, activation, 0) &&
		    prepare_exit_access(target) &&
		    move_to_target(target.segment, activation, 0) &&
		    append_target_step(
		        route_semantic_step_kind::exit, target, "Exit");
		const auto discovered = state_;
		if (conventional_ok &&
		    (!discovered_ok ||
		     post_primary_key_steps(conventional) >=
		         post_primary_key_steps(discovered)))
			state_ = conventional;
		else if (discovered_ok)
			state_ = discovered;
		else
			return finish_partial("route incomplete");
		return make_plan_result(route_plan_status::ok);
	}

	route_plan_result plan_segment(int segment)
	{
		if (!initialize_route())
			return finish_partial("unexplored route incomplete");
		if (!valid_segment(snapshot_, segment) ||
		    !snapshot_.topology.segments[segment].center.valid) {
			set_problem("unexplored target missing center");
			return finish_partial("unexplored route incomplete");
		}
		// A queued opener is not a crossing. Keep the pilot on this side
		// while the adjacent target's actual wall is still solid.
		const auto *view = visibility_.native_recovery_view;
		const int from = state_.progress.current_segment;
		if (view && view->trigger_is_pending && view->side_is_flyable && valid_segment(snapshot_, from)) {
			for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
				const auto &face = snapshot_.topology.segments[from].sides[side];
				if (face.child != segment || !valid_wall(snapshot_, face.wall) ||
				    view->side_is_flyable(view->user, from, side))
					continue;
				for (const int source : face.opener_walls) {
					if (!valid_wall(snapshot_, source)) continue;
					const int root = snapshot_.state.walls[source].trigger;
					if (!valid_trigger(snapshot_, root) || snapshot_.state.triggers[root].disabled ||
					    level_metadata_trigger_effect_type(view, root) != view->trigger_type_open_wall)
						continue;
					if (!view->trigger_is_pending(view->user, root) &&
					    !(view->trigger_was_activated && view->trigger_was_activated(view->user, root) &&
					      view->wall_is_opening && view->wall_is_opening(view->user, face.wall)))
						continue;
					route_semantic_step wait;
					wait.kind = route_semantic_step_kind::trigger;
					wait.activation = route_activation_kind::wait_for_gate_opening;
					wait.segment = from;
					wait.trigger = root;
					wait.trigger_raw_type = snapshot_.topology.triggers[root].raw_type;
					wait.trigger_type_name = "open_wall";
					wait.label = "Wait for the marked passage to open";
					wait.label_position = state_.progress.current_position;
					wait.opened_links.push_back({ from, side, face.wall });
					if (append_step(std::move(wait)))
						return finish_partial("waiting for passage");
				}
			}
		}
		route_target target;
		target.segment = segment;
		target.position = snapshot_.topology.segments[segment].center;
		if (!move_to_endpoint(target) ||
		    !append_target_step(
		        route_semantic_step_kind::unexplored, target,
		        "Unexplored"))
			return finish_partial("unexplored route incomplete");
		return make_plan_result(route_plan_status::ok);
	}

	route_plan_result plan_unexplored()
	{
		if (!initialize_route())
			return finish_partial("unexplored route incomplete");
		const auto prefix = state_;
		const auto inventory = discover_unexplored_candidates(
		    snapshot_, query_, state_.progress);
		if (inventory.component_count <= 0) {
			set_problem("no unexplored area");
			return finish_partial("unexplored route incomplete");
		}
		for (const auto &candidate : inventory.candidates) {
			state_ = prefix;
			route_target target;
			target.segment = candidate.target_segment;
			target.position =
			    snapshot_.topology.segments[target.segment].center;
			if (!move_to_endpoint(target) ||
			    !append_target_step(
			        route_semantic_step_kind::unexplored, target,
			        "Unexplored"))
				continue;
			auto result = make_plan_result(route_plan_status::ok);
			result.unexplored_component_size = candidate.component_size;
			result.unexplored_target_segment = target.segment;
			result.unexplored_waypoint_segment =
			    result.steps.size() > 1 ? result.steps[1].segment
			                            : target.segment;
			result.unexplored_direct_reachable = candidate.direct;
			return result;
		}
		state_ = prefix;
		set_problem("no reachable unexplored area");
		return finish_partial("unexplored route incomplete");
	}

  private:
	void set_problem(const std::string &problem)
	{
		if (state_.problem.empty())
			state_.problem = problem;
	}

	route_plan_result make_plan_result(route_plan_status status)
	{
		route_plan_result result;
		result.status = status;
		result.progress = state_.progress;
		result.steps = std::move(state_.steps);
		result.problem = std::move(state_.problem);
		if (state_.unresolved_action) {
			if (status == route_plan_status::ok)
				result.problem.clear();
			else if (result.problem.empty())
				result.problem = state_.unresolved_action_problem.empty()
				                     ? "switch activation route unresolved"
				                     : state_.unresolved_action_problem;
		}
		result.note = std::move(state_.note);
		result.partial_frontier_segment = state_.partial_frontier_segment;
		for (const auto &step : result.steps)
			if (std::isfinite(step.distance_from_previous) &&
			    step.distance_from_previous > 0.0)
				result.travel_distance += step.distance_from_previous;
		return result;
	}

	bool initialize_route()
	{
		if (!valid_segment(snapshot_, state_.progress.current_segment) ||
		    !state_.progress.current_position.valid) {
			set_problem("missing player start");
			return false;
		}
		route_semantic_step step;
		step.kind = route_semantic_step_kind::start;
		step.segment = state_.progress.current_segment;
		step.label = "Start";
		return append_step(std::move(step));
	}

	void note_unresolved_obstruction(
	    int segment,
	    int side,
	    const route_edge_decision &obstruction)
	{
		if (state_.unresolved_obstruction_valid ||
		    (obstruction.blocker != route_edge_blocker::trigger &&
		     obstruction.blocker != route_edge_blocker::hidden_door))
			return;
		state_.unresolved_obstruction_valid = true;
		state_.unresolved_obstruction_segment = segment;
		state_.unresolved_obstruction_side = side;
		state_.unresolved_obstruction = obstruction;
	}

	route_plan_result finish_partial(const char *problem)
	{
		append_unresolved_obstruction();
		if (state_.problem.empty())
			set_problem(problem);
		return make_plan_result(
		    state_.steps.size() > 1 ? route_plan_status::partial
		                            : route_plan_status::failed);
	}

	route_path_result path_to_position(
	    int segment,
	    const route_position &position,
	    bool optimistic,
	    bool prefer_keyed_progress,
	    route_key_requirement forbidden_key = route_key_requirement::none)
	{
		route_search_options options;
		options.optimistic = optimistic;
		options.prioritize_progress =
		    forbidden_key == route_key_requirement::none;
		options.forbidden_missing_key = forbidden_key;
		auto find_path = [&](const route_progress_state &progress,
		                     const route_search_options &search_options) {
			const auto search = search_routes(
			    snapshot_, query_, progress, search_options);
			if (!search.problem.empty())
				return route_path_result{};
			auto result = build_route_path(search, segment);
			if (!result.reached || !position.valid ||
			    !valid_segment(snapshot_, segment) ||
			    !snapshot_.topology.segments[segment].center.valid)
				return route_path_result{};
			result.distance += point_distance(
			    snapshot_.topology.segments[segment].center, position);
			result.terminal_segment = segment;
			result.terminal_position = position;
			return result;
		};
		auto path = find_path(state_.progress, options);
		/* Prefer conventional keyed progression when excluding the selected
		 * trigger exposes an equally direct keyed-door dependency. Keep very
		 * large custom levels on the single-pass route to bound analysis cost */
		static constexpr std::size_t keyed_preference_segment_limit = 2048;
		if (snapshot_.topology.segments.size() <=
		        keyed_preference_segment_limit &&
		    prefer_keyed_progress && optimistic && options.prioritize_progress &&
		    path.reached &&
		    path.has_obstruction &&
		    path.first_obstruction.blocker == route_edge_blocker::trigger &&
		    valid_trigger(snapshot_, path.first_obstruction.trigger)) {
			auto preferred_progress = state_.progress;
			preferred_progress.avoided_triggers[path.first_obstruction.trigger] = 1;
			auto preferred = find_path(preferred_progress, options);
			if (preferred.reached &&
			    preferred.progress_weight <= path.progress_weight &&
			    preferred.has_obstruction &&
			    preferred.first_obstruction.blocker ==
			        route_edge_blocker::missing_key)
				path = std::move(preferred);
		}
		return path;
	}

	route_path_result visible_path_to_target(const route_target &target, int required_segment = -1)
	{
		const auto search = search_routes(
		    snapshot_, query_, state_.progress, false);
		if (!search.problem.empty())
			return {};
		route_trigger_source visibility_target;
		visibility_target.source_segment = target.segment;
		visibility_target.source_position = target.position;
		const int total = static_cast<int>(search.visit_order.size());
		route_path_result narrow_firing_path;
		report_progress(visibility_, "route_target_visibility", 0, total);
		for (int index = 0; index < total; ++index) {
			const int segment = search.visit_order[index];
			if (required_segment >= 0 && segment != required_segment)
				continue;
			double extra_distance = 0.0;
			route_position terminal;
			if (!visible_source_center_position(
			        snapshot_, state_.progress, visibility_target,
			        visibility_, segment, terminal, extra_distance)) {
				if ((index & 63) == 63)
					report_progress(
					    visibility_, "route_target_visibility", index + 1,
					    total);
				continue;
			}
			/* Guide-Bot path following stops within roughly its collision radius
			 * of a waypoint.  A single-pixel sight line from the exact segment
			 * center is therefore not a reproducible reactor or boss firing point.
			 * Require a radius-wide unobstructed firing neighborhood before using
			 * visibility as a substitute for entering the target segment. */
			bool robust_visibility = true;
			const int radius = query_.navigator.radius;
			for (int coordinate = 0;
			     robust_visibility && radius > 0 && coordinate < 3;
			     ++coordinate)
				for (int direction = -1; direction <= 1; direction += 2) {
					auto nearby = terminal;
					nearby.value[coordinate] += direction * radius;
					if (!source_visible_from_position(
					        snapshot_, visibility_target, visibility_, segment,
					        nearby)) {
						robust_visibility = false;
						break;
					}
				}
			if (!robust_visibility) {
				if (expand_firing_search_ && !narrow_firing_path.reached) {
					narrow_firing_path = build_route_path(search, segment);
					narrow_firing_path.distance += extra_distance;
					narrow_firing_path.terminal_segment = segment;
					narrow_firing_path.terminal_position = terminal;
				}
				continue;
			}
			auto path = build_route_path(search, segment);
			path.distance += extra_distance;
			path.progress_weight = 0;
			path.terminal_segment = segment;
			path.terminal_position = terminal;
			report_progress(
			    visibility_, "route_target_visibility", total, total);
			return path;
		}
		/* A narrow confirmed shot remains useful when no complete ordinary
		 * route exists. Prefer broad firing areas, but do not require the whole
		 * Guide-Bot radius to fit through a projectile's line of fire */
		if (narrow_firing_path.reached)
			return narrow_firing_path;
		const auto *view = visibility_.native_recovery_view;
		if (target.kind == route_target_kind::reactor && view && view->reflected_reactor_firing_position) {
			for (const int segment : search.visit_order) {
				route_position stance;
				if ((required_segment >= 0 && required_segment != segment) ||
				    !view->reflected_reactor_firing_position(view->user, segment, target.object, stance.value.data()))
					continue;
				stance.valid = true;
				auto path = build_route_path(search, segment);
				path.distance += point_distance(snapshot_.topology.segments[segment].center, stance);
				path.terminal_segment = segment;
				path.terminal_position = stance;
				return path;
			}
		}

		/* D2 bosses can engage or teleport from a room sealed by a
		 * buddy-proof wall.  Route the Guide-Bot to the player handoff point
		 * instead of treating the boss, and therefore the exit, as unreachable. */
		if (target.kind == route_target_kind::boss) {
			route_path_result best;
			for (const int segment : search.visit_order) {
				const auto &topology_segment =
				    snapshot_.topology.segments[segment];
				for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
					const auto &topology_side = topology_segment.sides[side];
					if (topology_side.child != target.segment)
						continue;
					const int reverse_side = topology_side.reverse_side;
					const int reverse_wall =
					    reverse_side >= 0 &&
					            reverse_side < LEVEL_METADATA_MAX_SIDES
					        ? snapshot_.topology.segments[target.segment]
					              .sides[reverse_side]
					              .wall
					        : -1;
					const bool buddy_proof =
					    (valid_wall(snapshot_, topology_side.wall) &&
					     snapshot_.state.walls[topology_side.wall].buddy_proof) ||
					    (valid_wall(snapshot_, reverse_wall) &&
					     snapshot_.state.walls[reverse_wall].buddy_proof);
					if (!buddy_proof || !topology_segment.center.valid)
						continue;
					auto candidate = build_route_path(search, segment);
					if (!candidate.reached ||
					    (best.reached && candidate.distance >= best.distance))
						continue;
					candidate.terminal_segment = segment;
					candidate.terminal_position = topology_segment.center;
					candidate.waits_for_player = true;
					best = std::move(candidate);
				}
			}
			if (best.reached) {
				report_progress(
				    visibility_, "route_target_visibility", total, total);
				return best;
			}
		}
		report_progress(
		    visibility_, "route_target_visibility", total, total);
		return {};
	}

	void append_pending_path(const route_path_result &path)
	{
		state_.pending_distance += path.distance;
		state_.pending_path.reached = true;
		state_.pending_path.distance += path.distance;
		state_.pending_path.progress_weight += path.progress_weight;
		if (path.terminal_position.valid) {
			state_.pending_path.terminal_segment = path.terminal_segment;
			state_.pending_path.terminal_position = path.terminal_position;
		}
		if (state_.pending_path.segments.empty()) {
			state_.pending_path.segments = path.segments;
			state_.pending_path.sides = path.sides;
			return;
		}
		std::size_t segment_start = 0;
		if (!path.segments.empty() &&
		    state_.pending_path.segments.back() == path.segments.front())
			segment_start = 1;
		state_.pending_path.segments.insert(
		    state_.pending_path.segments.end(),
		    path.segments.begin() + static_cast<std::ptrdiff_t>(segment_start),
		    path.segments.end());
		state_.pending_path.sides.insert(
		    state_.pending_path.sides.end(), path.sides.begin(), path.sides.end());
	}

	route_path_result path_prefix_through_edge(
	    const route_path_result &path,
	    std::size_t edge) const
	{
		route_path_result prefix;
		if (edge >= path.sides.size() || edge + 1 >= path.segments.size())
			return prefix;
		prefix.reached = true;
		prefix.segments.assign(
		    path.segments.begin(), path.segments.begin() + edge + 2);
		prefix.sides.assign(
		    path.sides.begin(), path.sides.begin() + edge + 1);
		prefix.terminal_segment = prefix.segments.back();
		prefix.terminal_position =
		    snapshot_.topology.segments[prefix.terminal_segment].center;
		prefix.distance = point_distance(
		    state_.progress.current_position,
		    snapshot_.topology.segments[prefix.segments.front()].center);
		for (std::size_t index = 0; index <= edge; ++index)
			prefix.distance += point_distance(
			    snapshot_.topology.segments[prefix.segments[index]].center,
			    snapshot_.topology.segments[prefix.segments[index + 1]].center);
		return prefix;
	}

	bool accumulate_path(const route_path_result &path)
	{
		if (!state_.progress.wall_state_authoritative || !transition_aware_paths_) {
			route_progress_traverse_path(snapshot_, state_.progress, path, false);
			append_pending_path(path);
			return true;
		}
		for (std::size_t index = 0;
		     index < path.sides.size() && index < path.segments.size(); ++index) {
			const int segment = path.segments[index];
			const int side = path.sides[index];
			if (!valid_segment(snapshot_, segment) || side < 0 ||
			    side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const int wall = snapshot_.topology.segments[segment].sides[side].wall;
			if (!valid_wall(snapshot_, wall) ||
			    snapshot_.topology.walls[wall].shootable_trigger)
				continue;
			const int trigger = snapshot_.state.walls[wall].trigger;
			if (!valid_trigger(snapshot_, trigger) ||
			    snapshot_.state.triggers[trigger].disabled)
				continue;
			if (snapshot_.topology.triggers[trigger].timed_contact_opening)
				continue;
			const bool navigation_transition = route_trigger_changes_navigation(
			    snapshot_.topology.triggers[trigger]);
			if (!route_progress_apply_trigger(
			        snapshot_, state_.progress, trigger) ||
			    !navigation_transition || index + 1 == path.sides.size())
				continue;
			const auto prefix = path_prefix_through_edge(path, index);
			if (!prefix.reached || !prefix.terminal_position.valid)
				return false;
			append_pending_path(prefix);
			state_.progress.current_segment = prefix.terminal_segment;
			state_.progress.current_position = prefix.terminal_position;
			return false;
		}
		append_pending_path(path);
		return true;
	}

	void finish_step(route_semantic_step &step)
	{
		step.activation_position = state_.progress.current_position;
		step.distance_from_previous = state_.pending_distance;
		step.path = std::move(state_.pending_path);
		state_.pending_distance = 0.0;
		state_.pending_path = {};
	}

	void apply_object_opening(const route_object_removal_opening &opening)
	{
		const auto &wall = snapshot_.topology.walls[opening.wall];
		route_topology_trigger removal;
		removal.links.push_back({ wall.segment, wall.side });
		removal.actions.push_back(opening.action);
		apply_navigation_wall_actions(snapshot_, state_.progress, removal, -1);
	}

	bool append_step(route_semantic_step step)
	{
		if (state_.steps.size() >= LEVEL_METADATA_MAX_ROUTE_STEPS) {
			set_problem("route step limit");
			return false;
		}
		finish_step(step);
		if (step.activation == route_activation_kind::unresolved_trigger)
			step.activation_position = {};
		if (step.activation == route_activation_kind::destroy_gate_robot || step.activation == route_activation_kind::rescue_gate_hostage ||
		    step.activation == route_activation_kind::pickup_powerup || step.activation == route_activation_kind::destroy_boss ||
		    step.activation == route_activation_kind::destroy_reactor || step.activation == route_activation_kind::destroy_key_carrier) {
			for (const auto &opening : snapshot_.state.object_removal_openings) {
				if (opening.owner != step.key_carrier_object || opening.countdown_seconds || !valid_wall(snapshot_, opening.wall) ||
				    (opening.action == route_trigger_kind::illusory_wall && !state_.guided_frontier_recovery))
					continue;
				const auto &wall = snapshot_.topology.walls[opening.wall];
				if (step.activation == route_activation_kind::destroy_gate_robot || step.activation == route_activation_kind::rescue_gate_hostage) {
					const bool recorded = std::any_of(step.opened_links.begin(), step.opened_links.end(),
					                                  [&](const auto &link) { return link.wall == opening.wall; });
					if (!recorded) {
						if (step.opened_links.size() >= LEVEL_METADATA_MAX_ROUTE_LINKS)
							return false;
						step.opened_links.push_back({ wall.segment, wall.side, opening.wall });
					}
				}
				apply_object_opening(opening);
			}
		}
		state_.steps.push_back(std::move(step));
		return true;
	}

	int reverse_wall(int wall) const
	{
		if (!valid_wall(snapshot_, wall))
			return -1;
		const auto &source = snapshot_.topology.walls[wall];
		if (!valid_segment(snapshot_, source.segment) || source.side < 0 ||
		    source.side >= LEVEL_METADATA_MAX_SIDES)
			return -1;
		const auto &side =
		    snapshot_.topology.segments[source.segment].sides[source.side];
		if (!valid_segment(snapshot_, side.child) || side.reverse_side < 0 ||
		    side.reverse_side >= LEVEL_METADATA_MAX_SIDES)
			return -1;
		return snapshot_.topology.segments[side.child]
		    .sides[side.reverse_side]
		    .wall;
	}

	void set_wall_pair(std::vector<unsigned char> &values, int wall, bool value)
	{
		if (wall >= 0 && wall < static_cast<int>(values.size()))
			values[wall] = value;
		const int reverse = reverse_wall(wall);
		if (reverse >= 0 && reverse < static_cast<int>(values.size()))
			values[reverse] = value;
	}

	bool append_hidden_door_step(
	    int segment, int side, int wall, int action_segment = -1)
	{
		route_semantic_step step;
		step.kind = route_semantic_step_kind::hidden_door;
		step.segment = valid_segment(snapshot_, action_segment)
		                   ? action_segment
		                   : segment;
		// A firing pose does not request a crossing, even in the door's own room
		step.side = valid_segment(snapshot_, action_segment) ? -1 : side;
		step.wall = wall;
		step.activation = route_activation_kind::open_hidden_door;
		step.label = "Open hidden door";
		if (valid_wall(snapshot_, wall)) {
			step.aim_position = snapshot_.topology.walls[wall].target;
			step.label_position = step.aim_position;
		}
		step.opened_links.push_back({ segment, side, wall });
		const int reverse = reverse_wall(wall);
		if (valid_wall(snapshot_, reverse) &&
		    step.opened_links.size() < LEVEL_METADATA_MAX_ROUTE_LINKS) {
			const auto &reverse_topology = snapshot_.topology.walls[reverse];
			step.opened_links.push_back({ reverse_topology.segment, reverse_topology.side, reverse });
		}
		return append_step(std::move(step));
	}

	bool append_blastable_wall_step(
	    int segment, int side, int wall, int action_segment = -1)
	{
		route_semantic_step step;
		step.kind = route_semantic_step_kind::blastable_wall;
		step.segment = valid_segment(snapshot_, action_segment)
		                   ? action_segment
		                   : segment;
		step.side = step.segment == segment ? side : -1;
		step.wall = wall;
		step.activation = route_activation_kind::destroy_blastable_wall;
		step.label = "Destroy blastable wall";
		if (valid_wall(snapshot_, wall)) {
			step.aim_position = snapshot_.topology.walls[wall].target;
			step.label_position = step.aim_position;
		}
		step.opened_links.push_back({ segment, side, wall });
		const int reverse = reverse_wall(wall);
		if (valid_wall(snapshot_, reverse) &&
		    step.opened_links.size() < LEVEL_METADATA_MAX_ROUTE_LINKS) {
			const auto &reverse_topology = snapshot_.topology.walls[reverse];
			step.opened_links.push_back(
			    { reverse_topology.segment, reverse_topology.side, reverse });
		}
		return append_step(std::move(step));
	}

	bool first_blastable_wall(
	    const route_path_result &path,
	    int &segment,
	    int &side,
	    int &wall) const
	{
		for (std::size_t index = 0;
		     index < path.sides.size() && index < path.segments.size(); ++index) {
			const auto edge = evaluate_route_edge(
			    snapshot_, query_, state_.progress, path.segments[index],
			    path.sides[index]);
			if (edge.action != route_required_action::destroy_blastable_wall)
				continue;
			segment = path.segments[index];
			side = path.sides[index];
			wall = edge.wall;
			return true;
		}
		return false;
	}

	int clear_first_path_blastable_wall(const route_path_result &path, int depth)
	{
		int segment = -1;
		int side = -1;
		int wall = -1;
		if (!first_blastable_wall(path, segment, side, wall))
			return 0;
		if (!move_to_target(
		        segment, snapshot_.topology.segments[segment].center, depth + 1) ||
		    !append_blastable_wall_step(segment, side, wall) ||
		    !route_progress_destroy_blastable_wall(snapshot_, state_.progress, wall))
			return -1;
		return 1;
	}

	bool side_is_route_exit(int segment, int side) const
	{
		if (!valid_segment(snapshot_, segment) || side < 0 ||
		    side >= LEVEL_METADATA_MAX_SIDES)
			return false;
		const auto &topology_side =
		    snapshot_.topology.segments[segment].sides[side];
		if (topology_side.child == -2)
			return true;
		if (!snapshot_.state.segments[segment].sides[side].exit_trigger)
			return false;
		const int wall = topology_side.wall;
		if (!valid_wall(snapshot_, wall))
			return true;
		const int trigger = snapshot_.state.walls[wall].trigger;
		return !valid_trigger(snapshot_, trigger) ||
		       !snapshot_.topology.triggers[trigger].has_action(route_trigger_kind::secret_exit) ||
		       snapshot_.topology.triggers[trigger].has_action(route_trigger_kind::exit);
	}

	bool append_target_step(
	    route_semantic_step_kind kind,
	    const route_target &target,
	    const char *label)
	{
		route_semantic_step step;
		step.kind = kind;
		step.segment = target.segment;
		step.label = label;
		step.aim_position = target.position;
		step.label_position = target.position;
		if (kind == route_semantic_step_kind::reactor || kind == route_semantic_step_kind::boss)
			step.key_carrier_object = target.object;
		if (kind == route_semantic_step_kind::reactor)
			step.activation = route_activation_kind::destroy_reactor;
		else if (kind == route_semantic_step_kind::boss)
			step.activation = route_activation_kind::destroy_boss;
		else if (kind == route_semantic_step_kind::exit) {
			step.activation = route_activation_kind::enter_exit;
			step.side = side_is_route_exit(target.segment, target.side)
			                ? target.side
			                : -1;
			for (int side = 0;
			     step.side < 0 && side < LEVEL_METADATA_MAX_SIDES;
			     ++side)
				if (side_is_route_exit(target.segment, side))
					step.side = side;
			if (step.side >= 0)
				step.wall = snapshot_.topology.segments[target.segment]
				                .sides[step.side]
				                .wall;
			if (valid_wall(snapshot_, step.wall)) {
				step.trigger = snapshot_.state.walls[step.wall].trigger;
				if (valid_trigger(snapshot_, step.trigger)) {
					const auto &trigger =
					    snapshot_.topology.triggers[step.trigger];
					step.trigger_raw_type = trigger.raw_type;
					step.trigger_type_name =
					    dependency_trigger_type_name(trigger);
				}
			}
		}
		return append_step(std::move(step));
	}

	void append_unresolved_obstruction()
	{
		if (!state_.unresolved_obstruction_valid)
			return;
		if (state_.unresolved_obstruction.blocker ==
		    route_edge_blocker::trigger) {
			const auto sources = discover_trigger_sources_internal(
			    snapshot_, state_.progress,
			    state_.unresolved_obstruction_segment,
			    state_.unresolved_obstruction_side, true);
			if (!sources.empty())
				append_trigger_step(sources.front(), false, true);
		} else if (state_.unresolved_obstruction.blocker ==
		           route_edge_blocker::hidden_door)
			append_hidden_door_step(
			    state_.unresolved_obstruction_segment,
			    state_.unresolved_obstruction_side,
			    state_.unresolved_obstruction.wall);
	}

	bool open_hidden_door(int segment, int side, int wall, int depth)
	{
		if (!valid_wall(snapshot_, wall)) {
			set_problem("unknown hidden door route dependency");
			return false;
		}
		if (state_flag(state_.progress.opened_hidden_walls, wall))
			return true;
		if (state_flag(state_.hidden_door_in_progress, wall) ||
		    state_flag(state_.hidden_door_in_progress, reverse_wall(wall))) {
			set_problem("hidden door route dependency loop");
			return false;
		}
		route_position position;
		if (valid_segment(snapshot_, segment))
			position = snapshot_.topology.segments[segment].center;
		if (!position.valid && valid_segment(snapshot_, segment) && side >= 0 &&
		    side < LEVEL_METADATA_MAX_SIDES)
			position = snapshot_.topology.segments[segment].sides[side].center;
		if (!position.valid) {
			set_problem("hidden door source missing");
			return false;
		}
		set_wall_pair(state_.hidden_door_in_progress, wall, true);
		if (!move_to_target(segment, position, depth + 1)) {
			set_wall_pair(state_.hidden_door_in_progress, wall, false);
			return false;
		}
		state_.progress.current_segment = segment;
		state_.progress.current_position = position;
		if (!append_hidden_door_step(segment, side, wall)) {
			set_wall_pair(state_.hidden_door_in_progress, wall, false);
			return false;
		}
		route_progress_open_hidden_wall(snapshot_, state_.progress, wall);
		set_wall_pair(state_.hidden_door_in_progress, wall, false);
		return true;
	}

	bool find_guided_shot(int wall, const route_search_result &search, guided_missile_route &result, bool needs_access = false)
	{
		if (!allow_guided_shots_ || !visibility_.guided_route || search.visit_order.empty() || !consume_analysis_work(visibility_)) return false;
		if (missing_launch_ && missing_launch_->point_count && !guided_rounds_remaining())
			return false;
		// The native query tests a fixed snapshot. Its selected launch
		// remains a candidate only if this search can still reach it.
		if (launch_hint_ && launch_hint_->wall == wall &&
		    search.nodes[launch_hint_->launch.segment].reachable) {
			result = *launch_hint_;
			return true;
		}
		if (rejected_guided_)
			for (const auto &attempt : rejected_guided_->recent)
				if (attempt.wall == wall && attempt.rooms == search.visit_order)
					return false;
		guided_missile_route trial{};
		if (!visibility_.guided_route(visibility_.user, wall, search.visit_order.data(), (int) search.visit_order.size(), &trial)) {
			// Cache only a completed geometry miss. Supply and access can
			// change as prerequisites are resolved during this request.
			if (!consume_analysis_work(visibility_, 0))
				return false;
			if (rejected_guided_) {
				auto &attempt = rejected_guided_->recent[rejected_guided_->next];
				attempt.wall = wall;
				attempt.rooms = search.visit_order;
				rejected_guided_->next = (rejected_guided_->next + 1) % rejected_guided_->recent.size();
			}
			return false;
		}
		if (trial.wall != wall || trial.point_count <= 0 || trial.point_count > GUIDED_MISSILE_ROUTE_MAX_POINTS ||
		    !valid_segment(snapshot_, trial.launch.segment) ||
		    !search.nodes[trial.launch.segment].reachable)
			return false;
		if (missing_launch_ && !guided_rounds_remaining()) {
			*missing_launch_ = trial;
			// A reachable launch may already have supplies on this side of
			// a one-way crossing. Try the closest actual pickup first. Only
			// backtrack for supply when access depends on another action or
			// this component cannot provide a working route.
			if (needs_access)
				return false;
		}
		result = trial;
		return true;
	}

	int guided_rounds_remaining() const
	{
		return state_.guided_rounds < 0 ? visibility_.guided_rounds : state_.guided_rounds;
	}

	void annotate_guided_shot(const guided_missile_route &shot)
	{
		state_.guided_rounds = guided_rounds_remaining() - 1;
		state_.steps.back().guided_shot = shot;
		state_.steps.back().label = "Shoot using guided missile";
	}

	bool collect_phoenix_supply(int source, const char *label, int depth)
	{
		const auto &item = snapshot_.state.objects[source];
		if (!move_to_target(item.segment, item.position, depth) || state_.unresolved_action)
			return false;
		route_semantic_step step;
		step.kind = route_semantic_step_kind::powerup;
		step.activation = route_activation_kind::pickup_powerup;
		step.label = label;
		step.segment = item.segment;
		step.key_carrier_object = source;
		step.aim_position = step.label_position = item.position;
		return append_step(std::move(step));
	}

	bool prepare_phoenix_door(int wall, const route_search_result &search, int depth, bool collected_shot_energy = false)
	{
		const auto *view = visibility_.native_recovery_view;
		const int opposite = reverse_wall(wall);
		if (!view || !view->phoenix_door_aim || !valid_wall(snapshot_, opposite) ||
		    !route_progress_wall_locked(snapshot_, state_.progress, opposite) ||
		    route_progress_wall_locked(snapshot_, state_.progress, wall))
			return false;
		return prepare_phoenix_shot(wall, snapshot_.topology.walls[opposite].segment, search, depth, collected_shot_energy);
	}

	bool prepare_phoenix_shot(int wall, int room, const route_search_result &search, int depth,
	                          bool collected_shot_energy, const route_trigger_source *panel = nullptr)
	{
		const auto *view = visibility_.native_recovery_view;
		if (!view || !view->phoenix_door_aim || !valid_segment(snapshot_, room) || !search.nodes[room].reachable)
			return false;
		const auto &objects = snapshot_.state.objects;
		int pickup = -1;
		bool armed = view->phoenix_equipped;
		for (int i = 0; !armed && i < static_cast<int>(objects.size()); ++i) {
			const auto &item = objects[i];
			if (item.kind != route_object_kind::powerup || item.id != view->phoenix_powerup_id ||
			    item.should_be_dead || !item.position.valid || !valid_segment(snapshot_, item.segment))
				continue;
			armed = std::any_of(state_.steps.begin(), state_.steps.end(), [i](const auto &step) {
				return step.activation == route_activation_kind::pickup_powerup && step.key_carrier_object == i;
			});
			if (search.nodes[item.segment].reachable &&
			    (pickup < 0 || search.nodes[item.segment].distance < search.nodes[objects[pickup].segment].distance))
				pickup = i;
		}
		route_position stance, aim;
		if ((!armed && pickup < 0) || !view->phoenix_door_aim(view->user, wall, room, stance.value.data(), aim.value.data()))
			return false;
		stance.valid = aim.valid = true;
		const auto before = state_;
		int energy = -1;
		if (view->phoenix_needs_energy && !collected_shot_energy) {
			for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
				const auto &item = objects[i];
				if (item.kind == route_object_kind::powerup && item.id == view->energy_powerup_id &&
				    !item.should_be_dead && item.position.valid && valid_segment(snapshot_, item.segment) &&
				    search.nodes[item.segment].reachable &&
				    (energy < 0 || search.nodes[item.segment].distance < search.nodes[objects[energy].segment].distance))
					energy = i;
			}
			if (energy < 0)
				return false;
		}
		for (int source : { energy, armed ? -1 : pickup }) {
			if (source < 0)
				continue;
			if (!collect_phoenix_supply(source, source == energy ? "Collect energy for the Phoenix cannon" : "Collect the Phoenix cannon", depth + 1)) {
				state_ = before;
				return false;
			}
		}
		if (panel) {
			if (!approach_guided_position(room, stance) || !trigger_source_wall_valid(snapshot_, state_.progress, wall) ||
			    !append_trigger_step(*panel, true) ||
			    !route_progress_apply_trigger(snapshot_, state_.progress, panel->trigger)) {
				state_ = before;
				return false;
			}
			state_.steps.back().switch_shot_quality = LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
		} else if (!resolve_shot_blocker(wall, room, stance, depth + 1, true) || state_.steps.empty() ||
		           state_.steps.back().wall != wall || state_.steps.back().activation != route_activation_kind::open_hidden_door) {
			state_ = before;
			return false;
		}
		auto &step = state_.steps.back();
		step.activation_position = stance;
		step.aim_position = step.label_position = aim;
		step.requires_phoenix = true;
		step.label = "Fire the Phoenix through the grate";
		return true;
	}

	bool open_firing_room_for_door(int wall, const route_search_result &before, int depth)
	{
		for (const auto &trigger : snapshot_.topology.triggers) {
			if (trigger.actions.size() != 1 ||
			    (!trigger.has_action(route_trigger_kind::open_door) && !trigger.has_action(route_trigger_kind::toggle_door)) ||
			    trigger.links.size() != 1)
				continue;
			const auto &link = trigger.links.front();
			if (!valid_segment(snapshot_, link.segment) || link.side < 0 ||
			    link.side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const auto &gate = snapshot_.topology.segments[link.segment].sides[link.side];
			if (!valid_segment(snapshot_, gate.child) || !valid_wall(snapshot_, gate.wall) ||
			    route_progress_wall_opened(snapshot_, state_.progress, gate.wall) ||
			    before.nodes[link.segment].reachable == before.nodes[gate.child].reachable)
				continue;
			const int index = static_cast<int>(&trigger - snapshot_.topology.triggers.data());
			if (state_flag(state_.progress.fired_triggers, index) ||
			    state_flag(state_.progress.trigger_in_progress, index) ||
			    state_flag(state_.progress.avoided_triggers, index))
				continue;
			auto sources = discover_trigger_sources_internal(snapshot_, state_.progress, link.segment, link.side, true, true);
			sources.erase(std::remove_if(sources.begin(), sources.end(), [&](const auto &source) {
				              return source.trigger != index || !valid_segment(snapshot_, source.source_segment) ||
				                     !before.nodes[source.source_segment].reachable ||
				                     !trigger_source_fits_navigator(snapshot_, query_, source);
			              }),
			              sources.end());
			if (sources.empty())
				continue;
			const auto saved = state_;
			if (fire_trigger(link.segment, link.side, depth + 1, &sources) &&
			    open_remote_door(wall, depth + 1, &before))
				return true;
			state_ = saved;
		}
		return false;
	}

	static constexpr int max_guided_frontier_waypoints = 4;

	bool open_guided_back_door(int wall, int front)
	{
		const auto &face = snapshot_.topology.walls[front];
		const auto &back = snapshot_.topology.walls[wall];
		const int room = face.segment;
		if (!allow_guided_shots_ || !visibility_.guided_route_nearby_interior ||
		    !valid_segment(snapshot_, room) || !valid_segment(snapshot_, back.segment) ||
		    face.side < 0 || face.side >= LEVEL_METADATA_MAX_SIDES ||
		    reverse_wall(front) != wall || !consume_analysis_work(visibility_, snapshot_.topology.segments.size()))
			return false;
		const auto &side = snapshot_.topology.segments[room].sides[face.side];
		if (side.clearance_radius < query_.navigator.radius || !snapshot_.topology.segments[back.segment].center.valid)
			return false;
		const auto physical = search_routes(snapshot_, query_, state_.progress, false);
		if (!physical.nodes[room].reachable || !ensure_guided_supply(physical))
			return false;
		// Launch at the actual entrance. A distant firing pose could leave the
		// player on the wrong side of an automatic door when it closes again.
		guided_missile_route guided{};
		if (!visibility_.guided_route_nearby_interior(visibility_.user, wall, &room, 1, &guided) ||
		    guided.launch.segment != room || guided.wall != wall || guided.point_count <= 0 ||
		    guided.point_count > max_guided_frontier_waypoints || guided.points[guided.point_count - 1].segment != back.segment)
			return false;
		route_position launch{ { guided.launch.position[0], guided.launch.position[1], guided.launch.position[2] }, true };
		if (!approach_guided_position(room, launch))
			return false;
		const auto edge = evaluate_route_edge(snapshot_, query_, state_.progress, room, face.side);
		if (edge.blocker != route_edge_blocker::remote_door || edge.wall != wall)
			return false;
		// Apply the animation to one immediate crossing only. Subsequent
		// searches must resolve the return door on its own terms.
		if (!consume_analysis_work(visibility_, snapshot_.topology.segments.size()))
			return false;
		auto crossing = state_.progress;
		crossing.wall_state_authoritative = true;
		crossing.wall_opened[front] = 1;
		auto path = build_route_path(search_routes(snapshot_, query_, crossing, false), back.segment);
		if (!path.reached || path.sides.size() != 1 || path.sides.front() != face.side ||
		    crosses_transport(path) || !append_hidden_door_step(back.segment, back.side, wall, room))
			return false;
		annotate_guided_shot(guided);
		path.terminal_segment = back.segment;
		path.terminal_position = snapshot_.topology.segments[back.segment].center;
		if (!accumulate_path(path))
			return false;
		state_.progress.current_segment = back.segment;
		state_.progress.current_position = path.terminal_position;
		return true;
	}

	// The entrance and an earlier trigger door may both overlap the hull.
	// Follow the precise entry states, stopping after a few adjacent rooms.
	bool doorway_approach(int wall, int grate, const route_search_result &search, route_position &position, route_position &aim)
	{
		const auto &screen = snapshot_.topology.walls[grate];
		const int room = screen.segment;
		const auto &node = search.nodes[room];
		if (!node.reachable || !valid_segment(snapshot_, node.parent_segment) ||
		    node.parent_side < 0 || node.parent_side >= LEVEL_METADATA_MAX_SIDES)
			return false;
		const auto &entry = snapshot_.topology.segments[node.parent_segment].sides[node.parent_side];
		const auto &barrier = snapshot_.topology.segments[room].sides[screen.side];
		const auto &target = snapshot_.topology.walls[wall].target;
		if (entry.child != room || !entry.center.valid || !valid_wall(snapshot_, entry.wall) ||
		    snapshot_.state.walls[entry.wall].kind != route_wall_kind::door ||
		    point_distance(barrier.center, target) >= point_distance(entry.center, target))
			return false;
		const double radius = double(query_.navigator.radius) / LEVEL_METADATA_FIX_SCALE;
		const double gap = point_distance(barrier.center, entry.center);
		if (gap <= radius || gap >= 2 * radius || !consume_analysis_work(visibility_))
			return false;

		int chain[LEVEL_METADATA_DOOR_APPROACH_ROOMS];
		int first = LEVEL_METADATA_DOOR_APPROACH_ROOMS, opened = -1;
		int state = search.best_state_by_segment[room];
		while (first > 0 && state >= 0) {
			const auto &link = search.state_nodes[state];
			const int current = state / ROUTE_ENTRY_STATE_COUNT;
			chain[--first] = current;
			if (!first || current == search.start_segment)
				break;
			state = link.parent_segment;
			if (state < 0 || link.parent_side < 0 || link.parent_side >= LEVEL_METADATA_MAX_SIDES)
				return false;
			const auto &parent = snapshot_.topology.segments[state / ROUTE_ENTRY_STATE_COUNT];
			const int prior = parent.sides[link.parent_side].wall;
			if (prior != entry.wall && opened < 0 && valid_wall(snapshot_, prior) &&
			    !snapshot_.state.walls[prior].opened && route_progress_wall_opened(snapshot_, state_.progress, prior))
				opened = prior;
		}
		const auto *view = visibility_.native_recovery_view;
		return view->doorway_aim(view->user, chain + first, LEVEL_METADATA_DOOR_APPROACH_ROOMS - first,
		                         opened, grate, wall, position.value.data(), aim.value.data());
	}

	// Some grilles are in a recess shallower than the ship's radius.
	// Test the adjoining room without making the grille traversable.
	bool find_recessed_door_shot(int wall, const route_search_result &search, const route_search_result *before, int &room, route_position &position, route_position &aim,
	                             bool *unreached, const route_search_result *exclude = nullptr)
	{
		const auto *view = visibility_.native_recovery_view;
		if (!view || ((!view->recessed_door_aim || before) && !view->doorway_aim) || query_.navigator.radius <= 0)
			return false;
		const auto &target = snapshot_.topology.walls[wall].target;
		const auto &walls = snapshot_.topology.walls;
		if (!target.valid || !consume_analysis_work(visibility_, walls.size()))
			return false;
		const double radius = double(query_.navigator.radius) / LEVEL_METADATA_FIX_SCALE;
		for (int grate = 0; grate < static_cast<int>(walls.size()); ++grate) {
			const auto &screen = walls[grate];
			if (!valid_segment(snapshot_, screen.segment) || screen.side < 0 || screen.side >= LEVEL_METADATA_MAX_SIDES ||
			    route_progress_wall_kind(snapshot_, state_.progress, grate) != route_wall_kind::closed)
				continue;
			const auto &recess = snapshot_.topology.segments[screen.segment];
			const auto &barrier = recess.sides[screen.side];
			if (!barrier.center.valid || barrier.wall != grate)
				continue;
			if (!exclude && view->doorway_aim && (!before || !before->nodes[screen.segment].reachable) &&
			    doorway_approach(wall, grate, search, position, aim)) {
				room = screen.segment;
				position.valid = aim.valid = true;
				return true;
			}
			if (before || !view->recessed_door_aim)
				continue;
			for (const auto &exit : recess.sides) {
				const int from = exit.child, side = exit.reverse_side;
				if (from == barrier.child || !valid_segment(snapshot_, from) || side < 0 || side >= LEVEL_METADATA_MAX_SIDES ||
				    (exclude && exclude->nodes[from].reachable) || !snapshot_.state.segments[from].sides[side].flyable)
					continue;
				const auto &face = snapshot_.topology.segments[from].sides[side];
				if (face.child != screen.segment || !face.center.valid ||
				    point_distance(barrier.center, face.center) >= radius ||
				    point_distance(barrier.center, target) >= point_distance(face.center, target))
					continue;
				if (!search.nodes[from].reachable) {
					if (unreached)
						*unreached = true;
					continue;
				}
				if (!consume_analysis_work(visibility_))
					return false;
				if (!view->recessed_door_aim(view->user, from, side, grate, wall, position.value.data(), aim.value.data()))
					continue;
				room = from;
				position.valid = aim.valid = true;
				return true;
			}
		}
		return false;
	}

	// A room across a narrow opening can provide a line of sight even
	// when the player must enter the door cell from the opposite side.
	bool firing_slot(const route_topology_side &side) const
	{
		const int room = side.child;
		if (side.wall >= 0 || side.clearance_radius <= 0 || side.clearance_radius >= query_.navigator.radius ||
		    !valid_segment(snapshot_, room) || side.reverse_side < 0 || side.reverse_side >= LEVEL_METADATA_MAX_SIDES)
			return false;
		const auto &other = snapshot_.topology.segments[room];
		return other.center.valid && other.sides[side.reverse_side].wall < 0 &&
		       snapshot_.state.segments[room].sides[side.reverse_side].flyable;
	}

	// Project ordinary hidden doors only to locate an alternate firing
	// branch. The actual path must open its own prerequisites in order.
	bool find_hidden_approach(int wall, const route_search_result &search, bool behind_grille, int &room,
	                          route_position &position, route_position &aim)
	{
		const auto *view = visibility_.native_recovery_view;
		const auto &target = snapshot_.topology.walls[wall];
		if (!view || query_.navigator.radius <= 0 || query_.navigator.opens_hidden_doors_by_contact ||
		    !snapshot_.state.walls[wall].hidden || !valid_segment(snapshot_, target.segment) || !target.target.valid)
			return false;
		const auto &sides = snapshot_.topology.segments[target.segment].sides;
		auto candidate = [&](const route_topology_side &side) {
			return view->slot_door_aim && firing_slot(side) && !search.nodes[side.child].reachable &&
			       snapshot_.topology.segments[side.child].sides[side.reverse_side].child == target.segment;
		};
		if ((!behind_grille && std::none_of(sides.begin(), sides.end(), candidate)) ||
		    !consume_analysis_work(visibility_, snapshot_.topology.segments.size()))
			return false;
		auto approach = query_;
		approach.navigator.opens_hidden_doors_by_contact = true;
		const auto widened = search_routes(snapshot_, approach, state_.progress, false);
		for (const auto &side : sides) {
			if (!candidate(side) || !widened.nodes[side.child].reachable)
				continue;
			const auto &center = snapshot_.topology.segments[side.child].center;
			if (!consume_analysis_work(visibility_) ||
			    !view->slot_door_aim(view->user, side.child, center.value.data(), wall, aim.value.data()))
				continue;
			room = side.child;
			position = center;
			aim.valid = true;
			return true;
		}
		return behind_grille && find_recessed_door_shot(wall, widened, nullptr, room, position, aim, nullptr, &search);
	}

	// A switch can expose a second door in a cell too small to enter.
	// Treat the pair as a firing aperture, never a new ship passage.
	bool open_door_through_aperture(int target, int depth, bool local_only = false)
	{
		const auto *view = visibility_.native_recovery_view;
		if (!view || !view->paired_door_aim || query_.navigator.radius <= 0 ||
		    !valid_wall(snapshot_, target) || !snapshot_.topology.walls[target].target.valid ||
		    snapshot_.state.walls[target].kind != route_wall_kind::door ||
		    state_flag(state_.progress.avoided_remote_walls, target) ||
		    route_progress_wall_locked(snapshot_, state_.progress, target) ||
		    route_progress_wall_key(snapshot_, state_.progress, target) != route_key_requirement::none ||
		    switch_guidance_graph_.aperture_switches.empty())
			return false;
		for (const int source : switch_guidance_graph_.aperture_switches) {
			const int index = snapshot_.state.walls[source].trigger;
			const auto &link = snapshot_.topology.triggers[index].links.front();
			const auto &cell = snapshot_.topology.segments[link.segment];
			const auto &first = cell.sides[link.side];
			if (!first.center.valid || state_flag(state_.progress.trigger_in_progress, index))
				continue;
			if (!route_progress_wall_opened(snapshot_, state_.progress, first.wall) &&
			    (first.opener_walls.size() != 1 || first.opener_walls.front() != source ||
			     !snapshot_.topology.walls[source].shootable_trigger || snapshot_.state.triggers[index].disabled ||
			     state_flag(state_.progress.fired_triggers, index) || state_flag(state_.progress.avoided_triggers, index)))
				continue;
			const int room = snapshot_.topology.walls[source].segment;
			if ((local_only && state_.progress.current_segment != room) ||
			    !valid_segment(snapshot_, room) || !snapshot_.topology.segments[room].center.valid)
				continue;
			for (const auto &second : cell.sides) {
				if (!valid_wall(snapshot_, second.wall) || second.wall == first.wall ||
				    !valid_segment(snapshot_, second.child) || !second.center.valid ||
				    second.clearance_radius <= 0 || second.clearance_radius >= query_.navigator.radius ||
				    snapshot_.state.walls[second.wall].kind != route_wall_kind::door ||
				    !snapshot_.topology.walls[second.wall].target.valid ||
				    !snapshot_.state.walls[second.wall].hidden ||
				    route_progress_wall_locked(snapshot_, state_.progress, second.wall) ||
				    route_progress_wall_key(snapshot_, state_.progress, second.wall) != route_key_requirement::none ||
				    point_distance(first.center, second.center) * LEVEL_METADATA_FIX_SCALE >= query_.navigator.radius)
					continue;
				const int faces[] = { first.wall, reverse_wall(first.wall), second.wall, reverse_wall(second.wall) };
				route_position stance;
				if (!valid_wall(snapshot_, faces[1]) || !valid_wall(snapshot_, faces[3]) ||
				    reverse_wall(faces[1]) != first.wall || reverse_wall(faces[3]) != second.wall ||
				    faces[1] == faces[3] || faces[1] == second.wall ||
				    std::find(std::begin(faces), std::end(faces), target) != std::end(faces))
					continue;
				if (!consume_analysis_work(visibility_, 6))
					return false;
				if (!view->paired_door_aim(view->user, room, faces, target, stance.value.data()))
					continue;
				stance.valid = true;
				const auto saved = state_;
				state_.progress.avoided_remote_walls[target] = 1;
				if (!route_progress_wall_opened(snapshot_, state_.progress, first.wall) &&
				    (!fire_trigger(link.segment, link.side, depth + 1) ||
				     !route_progress_wall_opened(snapshot_, state_.progress, first.wall))) {
					state_ = saved;
					continue;
				}
				const auto &door = snapshot_.topology.walls[second.wall];
				if (move_to_target(room, stance, depth + 1) && !state_.unresolved_action &&
				    route_progress_wall_opened(snapshot_, state_.progress, first.wall) &&
				    (route_progress_wall_opened(snapshot_, state_.progress, second.wall) ||
				     append_hidden_door_step(door.segment, door.side, second.wall, room)) &&
				    resolve_shot_blocker(target, room, stance, depth + 1, true) &&
				    state_.steps.size() > saved.steps.size() &&
				    (!local_only || std::all_of(state_.steps.begin() + saved.steps.size(), state_.steps.end(),
				                                [room](const auto &step) { return step.segment == room; }))) {
					state_.progress.avoided_remote_walls[target] = 0;
					return true;
				}
				state_ = saved;
			}
		}
		return false;
	}

	// An automatic shutter can close while the player opens hidden
	// doors along the key path. Finish nearby shots before leaving.
	bool use_local_aperture(const route_path_result &path, int depth)
	{
		const auto &switches = switch_guidance_graph_.aperture_switches;
		const auto *view = visibility_.native_recovery_view;
		if (!view || !view->paired_door_aim ||
		    std::none_of(switches.begin(), switches.end(), [&](int source) {
			    return snapshot_.topology.walls[source].segment == state_.progress.current_segment;
		    }))
			return false;
		if (!consume_analysis_work(visibility_, path.sides.size()))
			return false;
		for (std::size_t i = 0; i < path.sides.size() && i < path.segments.size(); ++i) {
			const auto edge = evaluate_route_edge(snapshot_, query_, state_.progress, path.segments[i], path.sides[i]);
			if (edge.progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE || edge.blocker == route_edge_blocker::hidden_door)
				continue;
			return edge.blocker == route_edge_blocker::remote_door &&
			       open_door_through_aperture(edge.wall, depth + 1, true);
		}
		return false;
	}

	bool open_remote_door(int wall, int depth, const route_search_result *before_opening = nullptr)
	{
		if (!valid_wall(snapshot_, wall) || !visibility_.wall_shootable) {
			set_problem("remote door shooting unavailable");
			return false;
		}
		const int front = reverse_wall(wall);
		if (valid_wall(snapshot_, front) && snapshot_.state.walls[front].kind == route_wall_kind::other)
			return !before_opening && open_guided_back_door(wall, front);
		const auto &topology = snapshot_.topology.walls[wall];
		route_trigger_source source;
		source.source_wall = wall;
		source.source_segment = topology.segment;
		source.source_side = topology.side;
		source.source_position = topology.target;
		// Only consider positions reachable before this door has opened
		auto search = search_routes(snapshot_, query_, state_.progress, false);
		if (before_opening) {
			auto &rooms = search.visit_order;
			rooms.erase(std::remove_if(rooms.begin(), rooms.end(), [&](int room) {
				            return before_opening->nodes[room].reachable;
			            }),
			            rooms.end());
		}
		int best_segment = -1;
		route_position best_position;
		route_position best_aim;
		double best_distance = std::numeric_limits<double>::infinity();
		for (const int segment : search.visit_order) {
			route_position position;
			double extra_distance = 0.0;
			if (!visible_source_position(snapshot_, state_.progress, source, visibility_,
			                             segment, position, extra_distance))
				continue;
			const double distance = search.nodes[segment].distance + extra_distance +
			                        point_distance(position, topology.target);
			if (distance < best_distance) {
				best_distance = distance;
				best_segment = segment;
				best_position = position;
			}
		}
		if (best_segment < 0 && !before_opening && open_door_through_aperture(wall, depth))
			return true;
		if (best_segment < 0 && expand_firing_search_ && visibility_.door_shot_aim) {
			auto base_visibility = visibility_;
			route_visibility_query alternative;
			alternative.user = &base_visibility;
			alternative.analysis_budget = visibility_.analysis_budget;
			alternative.sample_cache = visibility_.sample_cache;
			alternative.sample_cache_namespace = visibility_.sample_cache_namespace ^ 0x20000000u;
			alternative.wall_shootable = [](void *user, int segment, const route_position &from, int target_wall) {
				const auto &visibility = *static_cast<route_visibility_query *>(user);
				route_position aim;
				return visibility.door_shot_aim(visibility.user, segment, from, target_wall, aim);
			};
			for (const int segment : search.visit_order) {
				route_position position, aim;
				double extra_distance = 0;
				if (!visible_source_position(snapshot_, state_.progress, source, alternative, segment, position, extra_distance) &&
				    !visible_source_detailed_position(snapshot_, source, alternative, segment, position, extra_distance, true))
					continue;
				const double distance = search.nodes[segment].distance + extra_distance + point_distance(position, topology.target);
				if (distance >= best_distance || !visibility_.door_shot_aim(visibility_.user, segment, position, wall, aim))
					continue;
				best_distance = distance;
				best_segment = segment;
				best_position = position;
				best_aim = aim;
			}
		}
		bool behind_grille = false;
		if (best_segment < 0)
			find_recessed_door_shot(wall, search, before_opening, best_segment, best_position, best_aim, &behind_grille);
		const bool hidden_approach = best_segment < 0 && !before_opening &&
		                             find_hidden_approach(wall, search, behind_grille, best_segment, best_position, best_aim);
		guided_missile_route guided = {};
		if (!before_opening && best_segment < 0 && find_guided_shot(wall, search, guided)) {
			if (guided_rounds_remaining() > 0) {
				best_segment = guided.launch.segment;
				best_position.valid = true;
				std::copy(guided.launch.position, guided.launch.position + 3, best_position.value.begin());
			} else {
				// Crossing a gate on the way to the pack may change the best launch
				// room or make the ordinary shot possible. Search from the pickup.
				auto before = state_;
				if (ensure_guided_supply(search) && open_remote_door(wall, depth + 1))
					return true;
				state_ = std::move(before);
				guided = {};
			}
		}
		if (best_segment < 0) {
			if (!before_opening && prepare_phoenix_door(wall, search, depth))
				return true;
			if (!before_opening && expand_firing_search_ && open_firing_room_for_door(wall, search, depth))
				return true;
			set_problem("unlocked door face has no reachable firing position");
			return false;
		}
		// Reaching the firing room cannot depend on this very shot.
		const auto avoided = state_.progress.avoided_remote_walls[wall];
		if (hidden_approach)
			state_.progress.avoided_remote_walls[wall] = 1;
		const bool opened = resolve_shot_blocker(wall, best_segment, best_position, depth + 1, true);
		if (hidden_approach)
			state_.progress.avoided_remote_walls[wall] = avoided;
		if (!opened)
			return false;
		if (guided.point_count > 0 && guided_rounds_remaining() <= 0)
			return false;
		if (best_aim.valid) {
			state_.steps.back().aim_position = best_aim;
			if (hidden_approach)
				state_.steps.back().label_position = best_aim;
		}
		if (guided.point_count > 0) annotate_guided_shot(guided);
		return true;
	}

	bool resolve_shot_blocker(
	    int wall,
	    int firing_segment,
	    const route_position &firing_position,
	    int depth, bool remote_door = false)
	{
		if (!valid_wall(snapshot_, wall) ||
		    !valid_segment(snapshot_, firing_segment) ||
		    !firing_position.valid) {
			set_problem("conditional shot blocker missing");
			return false;
		}
		const auto &topology = snapshot_.topology.walls[wall];
		if (!valid_segment(snapshot_, topology.segment) || topology.side < 0 ||
		    topology.side >= LEVEL_METADATA_MAX_SIDES) {
			set_problem("conditional shot blocker topology invalid");
			return false;
		}
		const auto &wall_state = snapshot_.state.walls[wall];
		/* A predicted reactor opening can clear a shot before the native
		 * snapshot has played the door animation. No extra door action is needed */
		if (route_progress_wall_opened(snapshot_, state_.progress, wall))
			return move_to_target(firing_segment, firing_position, depth + 1);
		if (wall_state.kind == route_wall_kind::closed) {
			if (!fire_trigger(topology.segment, topology.side, depth + 1))
				return false;
			const auto kind = route_progress_wall_kind(snapshot_, state_.progress, wall);
			if (kind == route_wall_kind::open || kind == route_wall_kind::illusion)
				return move_to_target(firing_segment, firing_position, depth + 1);
			set_problem("conditional shot wall was not opened by its trigger");
			return false;
		}
		if (wall_state.kind == route_wall_kind::blastable) {
			if (!move_to_target(
			        firing_segment, firing_position, depth + 1) ||
			    !append_blastable_wall_step(
			        topology.segment, topology.side, wall, firing_segment) ||
			    !route_progress_destroy_blastable_wall(
			        snapshot_, state_.progress, wall))
				return false;
			return true;
		}
		if (wall_state.kind != route_wall_kind::door) {
			set_problem("conditional shot blocker is not shoot-open");
			return false;
		}
		const bool ordinary_door = !remote_door && !wall_state.hidden && route_progress_wall_key(snapshot_, state_.progress, wall) == route_key_requirement::none;
		if (ordinary_door &&
		    (!visibility_.allow_linked_door_shots || !route_progress_wall_locked(snapshot_, state_.progress, wall))) {
			set_problem("conditional shot blocker is not shoot-open");
			return false;
		}
		const int required_key = key_index(route_progress_wall_key(snapshot_, state_.progress, wall));
		if (required_key >= 0 && !acquire_key(required_key, depth + 1))
			return false;
		auto edge = evaluate_route_edge(
		    snapshot_, query_, state_.progress, topology.segment,
		    topology.side);
		if (edge.blocker == route_edge_blocker::trigger) {
			if (!fire_trigger(
			        topology.segment, topology.side, depth + 1))
				return false;
			// An opening trigger can leave the lock set. A second door
			// shot is redundant, but the approach can cross a close trigger.
			if (route_progress_wall_opened(snapshot_, state_.progress, wall)) {
				if (!move_to_target(firing_segment, firing_position, depth + 1))
					return false;
				if (route_progress_wall_opened(snapshot_, state_.progress, wall))
					return true;
				set_problem("conditional door closed on approach");
				return false;
			}
			edge = evaluate_route_edge(
			    snapshot_, query_, state_.progress, topology.segment,
			    topology.side);
		}
		if (ordinary_door) {
			set_problem("conditional shot blocker is not shoot-open");
			return false;
		}
		/* Buddy-proof passage restrictions do not prevent the player's shot
		 * from opening an unlocked door.  Its key was acquired above, and the
		 * firing position is verified independently of crossing the barrier */
		if (edge.progress_cost == LEVEL_METADATA_ROUTE_EDGE_BLOCKED &&
		    !(edge.blocker == route_edge_blocker::hard_blocked &&
		      !route_progress_wall_locked(snapshot_, state_.progress, wall))) {
			set_problem("conditional hidden door cannot be unlocked");
			return false;
		}
		if (!move_to_target(
		        firing_segment, firing_position, depth + 1) ||
		    !append_hidden_door_step(
		        topology.segment, topology.side, wall, firing_segment) ||
		    !route_progress_open_hidden_wall(
		        snapshot_, state_.progress, wall))
			return false;
		if (!wall_state.hidden)
			state_.steps.back().label = "Open door";
		return true;
	}

	bool append_key_step(const route_target &target, int key)
	{
		route_semantic_step step;
		const bool robot_carrier = is_robot_carrier(target);
		step.kind = route_semantic_step_kind::key;
		step.segment = target.segment;
		step.key = target.key;
		if (robot_carrier) {
			step.key_carrier_object = target.object;
			step.activation = route_activation_kind::destroy_key_carrier;
			step.label =
			    std::string("Destroy robot carrying ") +
			    dependency_key_name(key) + " key";
		} else {
			step.activation = route_activation_kind::pickup_key;
			step.label = std::string(dependency_key_name(key)) + " key";
		}
		step.aim_position = target.position;
		step.label_position = target.position;
		return append_step(std::move(step));
	}

	bool is_robot_carrier(const route_target &target) const
	{
		return target.contained && target.object >= 0 &&
		       static_cast<std::size_t>(target.object) <
		           snapshot_.state.objects.size() &&
		       snapshot_.state.objects[target.object].kind ==
		           route_object_kind::robot;
	}

	int prepare_static_key_return_path(
	    const route_target &target,
	    int depth)
	{
		if (is_robot_carrier(target))
			return 0;
		const auto path = path_to_position(
		    target.segment, target.position, false, false);
		if (!path.reached)
			return 0;
		for (std::size_t index = 0;
		     index < path.sides.size() && index + 1 < path.segments.size();
		     ++index) {
			const int source_segment = path.segments[index];
			const int destination_segment = path.segments[index + 1];
			const int forward_side = path.sides[index];
			if (!valid_segment(snapshot_, source_segment) ||
			    !valid_segment(snapshot_, destination_segment) ||
			    forward_side < 0 ||
			    forward_side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const int reverse_side = snapshot_.topology
			                             .segments[source_segment]
			                             .sides[forward_side]
			                             .reverse_side;
			if (reverse_side < 0 ||
			    reverse_side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const auto reverse = evaluate_route_edge(
			    snapshot_, query_, state_.progress, destination_segment,
			    reverse_side);
			if (reverse.progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE)
				continue;
			/* A static key cannot follow the player back through a one-way
			 * portal.  Resolve a switch-controlled return face before crossing
			 * the portal, while its switch is still physically reachable. */
			if (reverse.blocker == route_edge_blocker::trigger &&
			    state_flag(
			        state_.progress.trigger_in_progress, reverse.trigger))
				continue;
			if (reverse.blocker == route_edge_blocker::trigger)
				return fire_trigger(
				           destination_segment, reverse_side, depth + 1)
				           ? 1
				           : -1;
		}
		return 0;
	}

	void preserve_carrier_continuation_anchor(const route_target &target)
	{
		/* A fleeing carrier can cross an opened asymmetric door toward the
		 * player, so continuation stays on the last safely reversible side */
		if (!is_robot_carrier(target) ||
		    !snapshot_.state.objects[target.object].fleeing ||
		    state_.steps.empty())
			return;
		const auto &path = state_.steps.back().path;
		for (std::size_t index = 0;
		     index < path.sides.size() && index + 1 < path.segments.size();
		     ++index) {
			const int anchor_segment = path.segments[index];
			const int carrier_side_segment = path.segments[index + 1];
			if (!valid_segment(snapshot_, anchor_segment) ||
			    !valid_segment(snapshot_, carrier_side_segment))
				continue;
			const int forward_side = path.sides[index];
			if (forward_side < 0 || forward_side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const int reverse_side = snapshot_.topology
			                             .segments[anchor_segment]
			                             .sides[forward_side]
			                             .reverse_side;
			if (reverse_side < 0 || reverse_side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const auto reverse = evaluate_route_edge(
			    snapshot_, query_, state_.progress, carrier_side_segment,
			    reverse_side);
			if (reverse.progress_cost != LEVEL_METADATA_ROUTE_EDGE_BLOCKED &&
			    reverse.blocker != route_edge_blocker::remote_door)
				continue;
			const auto &anchor =
			    snapshot_.topology.segments[anchor_segment].center;
			if (!anchor.valid)
				continue;
			state_.progress.current_segment = anchor_segment;
			state_.progress.current_position = anchor;
			return;
		}
	}

	bool find_adjacent_key_contact(int key, route_target &result) const
	{
		if (!visibility_.loose_key_contact)
			return false;
		std::vector<route_target> approaches;
		for (const auto &key_target : targets_.keys[key]) {
			if (key_target.contained || !valid_segment(snapshot_, key_target.segment) || key_target.object < 0 ||
			    static_cast<std::size_t>(key_target.object) >= snapshot_.state.objects.size())
				continue;
			for (const auto &side : snapshot_.topology.segments[key_target.segment].sides) {
				if (!valid_segment(snapshot_, side.child) || side.wall >= 0 ||
				    side.reverse_side < 0 || side.reverse_side >= LEVEL_METADATA_MAX_SIDES)
					continue;
				const auto &approach = snapshot_.topology.segments[side.child].sides[side.reverse_side];
				const auto &access = snapshot_.state.segments[side.child].sides[side.reverse_side];
				if (approach.child != key_target.segment || approach.wall >= 0 || access.hard_blocked ||
				    access.entry_rule == LEVEL_METADATA_ENTRY_BLOCKED || !access.flyable)
					continue;
				route_target contact = key_target;
				contact.segment = side.child;
				if (visibility_.loose_key_contact(visibility_.user, contact.object, contact.segment, contact.position))
					approaches.push_back(contact);
			}
		}
		if (approaches.empty())
			return false;
		const auto selected = select_key_target(snapshot_, query_, state_.progress, approaches.front().key, approaches);
		if (!selected.found)
			return false;
		result = approaches[selected.selected_index];
		return true;
	}

	bool acquire_key(int key, int depth)
	{
		if (key < 0 || key >= 3) {
			set_problem("unknown key route dependency");
			return false;
		}
		const int bit = 1 << key;
		if ((state_.progress.key_mask & bit) != 0)
			return true;
		if (semantic_key_mask_ >= 0 && !(semantic_key_mask_ & bit)) {
			set_problem(
			    std::string(dependency_key_name(key)) +
			    " key excluded from prerequisite trial");
			state_.failed_key = key;
			return false;
		}
		if ((state_.progress.key_in_progress & bit) != 0) {
			set_problem(
			    std::string(dependency_key_name(key)) +
			    " key route dependency loop");
			state_.failed_key = key;
			return false;
		}
		if (targets_.keys[key].empty()) {
			set_problem(std::string(dependency_key_name(key)) + " key missing");
			return false;
		}
		const route_key_requirement keys[3] = {
			route_key_requirement::blue,
			route_key_requirement::red,
			route_key_requirement::gold,
		};
		const auto selected = select_key_target(
		    snapshot_, query_, state_.progress, keys[key], targets_.keys[key]);
		const route_target *target = selected.found ? &targets_.keys[key][selected.selected_index] : nullptr;
		route_target contact;
		const bool contact_found = !target && find_adjacent_key_contact(key, contact);
		state_.progress.key_in_progress |= bit;
		if (!target && state_.key_gate_recovery) {
			for (const auto &candidate : targets_.keys[key]) {
				if (candidate.position.valid && try_robot_gate_access(candidate, true)) {
					target = &candidate;
					break;
				}
			}
		}
		const bool adjacent = !target && contact_found;
		if (adjacent)
			target = &contact;
		if (!target) {
			state_.progress.key_in_progress &= ~bit;
			set_problem(std::string(dependency_key_name(key)) + " key unreachable");
			state_.failed_key = key;
			return false;
		}
		if ((selected.found || adjacent) && !move_to_target(target->segment, target->position, depth + 1, target)) {
			state_.progress.key_in_progress &= ~bit;
			return false;
		}
		if (!append_key_step(*target, key)) {
			state_.progress.key_in_progress &= ~bit;
			return false;
		}
		state_.progress.key_mask |= bit;
		state_.progress.key_in_progress &= ~bit;
		if (adjacent) {
			auto &step = state_.steps.back();
			step.key_carrier_object = contact.object;
			step.activation_position = contact.position;
			step.aim_position = snapshot_.state.objects[contact.object].position;
			step.label = "Collect " + std::string(dependency_key_name(key)) + " key at the marked opening";
		}
		preserve_carrier_continuation_anchor(*target);
		return true;
	}

	bool open_gate_toward_objective(bool use_guided, bool seek_keys, int required_key = -1)
	{
		auto all_targets = targets_.exits;
		all_targets.insert(all_targets.end(), targets_.bosses.begin(), targets_.bosses.end());
		if (targets_.reactor_found)
			all_targets.push_back(targets_.reactor);
		for (const int owner : snapshot_.state.required_objectives) {
			if (owner < 0 || static_cast<std::size_t>(owner) >= snapshot_.state.objects.size())
				continue;
			const auto &object = snapshot_.state.objects[owner];
			if (object.kind != route_object_kind::control_center || !valid_segment(snapshot_, object.segment))
				continue;
			route_target reactor;
			reactor.kind = route_target_kind::reactor;
			reactor.segment = object.segment;
			reactor.object = owner;
			reactor.position = object.position;
			all_targets.push_back(reactor);
		}
		if (seek_keys)
			for (int key = 0; key < 3; ++key)
				if ((semantic_key_mask_ & (1 << key)) && !(state_.progress.key_mask & (1 << key)))
					all_targets.insert(all_targets.end(), targets_.keys[key].begin(), targets_.keys[key].end());
		if (required_key >= 0)
			all_targets = targets_.keys[required_key];
		const auto physical = search_routes(snapshot_, query_, state_.progress, false);
		const auto optimistic = search_routes(snapshot_, query_, state_.progress, true);
		// First use the normal dependency search's own blocked edge.
		for (auto target = all_targets.rbegin(); target != all_targets.rend(); ++target) {
			const auto path = build_route_path(optimistic, target->segment);
			if (path.has_obstruction && path.first_obstruction.blocker == route_edge_blocker::trigger &&
			    open_reachable_gate(path.first_obstruction_segment, path.first_obstruction_side, physical, use_guided))
				return true;
		}
		// If the optimistic route is also blocked, rank frontier faces by
		// directed distance to the remaining authored destinations.
		std::vector<std::vector<int>> incoming(snapshot_.topology.segments.size());
		for (std::size_t room = 0; room < snapshot_.topology.segments.size(); ++room)
			for (const auto &side : snapshot_.topology.segments[room].sides)
				if (valid_segment(snapshot_, side.child))
					incoming[side.child].push_back(static_cast<int>(room));
		std::vector<int> queue, hops(incoming.size(), -1);
		for (const auto &target : all_targets) {
			if (valid_segment(snapshot_, target.segment) && hops[target.segment] < 0) {
				hops[target.segment] = 0;
				queue.push_back(target.segment);
			}
		}
		for (std::size_t index = 0; index < queue.size(); ++index) {
			const int room = queue[index];
			for (const int from : incoming[room]) {
				if (hops[from] >= 0)
					continue;
				hops[from] = hops[room] + 1;
				queue.push_back(from);
			}
		}
		std::vector<std::tuple<int, int, int>> frontier;
		for (int room : physical.visit_order)
			for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
				const int child = snapshot_.topology.segments[room].sides[side].child;
				if (valid_segment(snapshot_, child) && hops[child] >= 0 && !physical.nodes[child].reachable &&
				    evaluate_route_edge(snapshot_, query_, state_.progress, room, side).blocker == route_edge_blocker::trigger)
					frontier.emplace_back(hops[child], room, side);
			}
		std::sort(frontier.begin(), frontier.end());
		for (const auto &[distance, room, side] : frontier) {
			(void) distance;
			if (open_reachable_gate(room, side, physical, use_guided))
				return true;
		}
		return false;
	}

	// Crossing an active contact can change the remaining path to the ammunition
	// or firing room. Search again from the far side before issuing the marker.
	bool approach_guided_position(int segment, const route_position &position)
	{
		for (int crossing = 0; crossing < LEVEL_METADATA_MAX_ROUTE_STEPS; ++crossing) {
			const auto path = path_to_position(segment, position, false, false);
			if (!path.reached || crosses_transport(path))
				return false;
			const int previous = state_.progress.current_segment;
			if (accumulate_path(path)) {
				state_.progress.current_segment = segment;
				state_.progress.current_position = position;
				return true;
			}
			if (state_.progress.current_segment == previous)
				return false;
		}
		return false;
	}

	int guided_pickup_count(const route_state_object &item) const
	{
		constexpr int guided_single = 40, guided_pack = 41;
		if (item.kind != route_object_kind::powerup || item.should_be_dead || !item.position.valid ||
		    !valid_segment(snapshot_, item.segment))
			return 0;
		return item.id == guided_pack ? 4 : item.id == guided_single ? 1
		                                                             : 0;
	}

	bool already_collected(int pickup) const
	{
		return std::any_of(state_.steps.begin(), state_.steps.end(), [pickup](const auto &step) {
			return step.activation == route_activation_kind::pickup_powerup && step.key_carrier_object == pickup;
		});
	}

	bool record_guided_pickup(int pickup)
	{
		const auto &item = snapshot_.state.objects[pickup];
		const int rounds = guided_pickup_count(item);
		if (!rounds || already_collected(pickup))
			return false;
		route_semantic_step step;
		step.kind = route_semantic_step_kind::powerup;
		step.activation = route_activation_kind::pickup_powerup;
		step.label = "Collect guided missiles";
		step.segment = item.segment;
		step.key_carrier_object = pickup;
		step.aim_position = step.label_position = item.position;
		if (!append_step(step))
			return false;
		state_.guided_rounds = guided_rounds_remaining() + rounds;
		return true;
	}

	bool collect_guided_pickup(const route_search_result &physical)
	{
		const auto &objects = snapshot_.state.objects;
		int pickup = -1;
		double distance = std::numeric_limits<double>::infinity();
		for (int index = 0; index < static_cast<int>(objects.size()); ++index) {
			const auto &item = objects[index];
			if (!guided_pickup_count(item) || !physical.nodes[item.segment].reachable ||
			    physical.nodes[item.segment].distance >= distance || already_collected(index))
				continue;
			pickup = index;
			distance = physical.nodes[item.segment].distance;
		}
		if (pickup < 0)
			return false;
		const auto &item = objects[pickup];
		return approach_guided_position(item.segment, item.position) && record_guided_pickup(pickup);
	}

	bool ensure_guided_supply(const route_search_result &physical)
	{
		return guided_rounds_remaining() > 0 || collect_guided_pickup(physical);
	}

	bool shoot_door_before_guided_ = false;
	bool open_guided_frontier(int room, int side, route_trigger_source source,
	                          const route_search_result &physical, const guided_missile_route *prepared_shot = nullptr)
	{
		if (!visibility_.guided_route_nearby_interior || physical.visit_order.empty() ||
		    !valid_trigger(snapshot_, source.trigger) || snapshot_.state.triggers[source.trigger].disabled)
			return false;
		if (shoot_door_before_guided_ && !snapshot_.topology.triggers[source.trigger].has_action(route_trigger_kind::open_wall)) return false;
		if (!ensure_guided_supply(physical))
			return false;
		guided_missile_route guided{};
		int door = -1, aim[3]{};
		const auto *view = visibility_.native_recovery_view;
		const int count = static_cast<int>(physical.visit_order.size());
		if (prepared_shot) {
			guided = *prepared_shot;
		} else if (shoot_door_before_guided_) {
			if (!view || !view->guided_route_after_door ||
			    !view->guided_route_after_door(view->user, source.source_wall, physical.visit_order.data(), count, &guided, &door, aim))
				return false;
		} else if (!visibility_.guided_route_nearby_interior(visibility_.user, source.source_wall, physical.visit_order.data(), count, &guided)) {
			return false;
		}
		// Long projectile detours need separate evidence before we treat a blocked opening as a guided switch.
		if (guided.point_count > max_guided_frontier_waypoints)
			return false;
		route_position launch{ { guided.launch.position[0], guided.launch.position[1], guided.launch.position[2] }, true };
		if (!approach_guided_position(guided.launch.segment, launch))
			return false;
		if (door >= 0) {
			if (!valid_wall(snapshot_, door)) return false;
			const auto &surface = snapshot_.topology.walls[door];
			if (!append_hidden_door_step(surface.segment, surface.side, door, guided.launch.segment)) return false;
			auto &step = state_.steps.back();
			step.activation_position = launch;
			step.aim_position = route_position{ { aim[0], aim[1], aim[2] }, true };
			step.label = "Open door for guided missile";
			// The temporary aperture is used by this projectile only.
		}
		if (!append_trigger_step(source, true))
			return false;
		annotate_guided_shot(guided);
		return route_progress_apply_trigger(snapshot_, state_.progress, source.trigger) &&
		       evaluate_route_edge(snapshot_, query_, state_.progress, room, side).progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE;
	}

	bool open_reachable_gate(int room, int side, const route_search_result &physical, bool use_guided,
	                         const route_search_result *possible = nullptr)
	{
		for (const auto &source : discover_trigger_sources(snapshot_, state_.progress, room, side)) {
			if (!valid_wall(snapshot_, source.source_wall) || !valid_segment(snapshot_, source.source_segment) ||
			    source.source_side < 0 || source.source_side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const bool shootable = snapshot_.topology.walls[source.source_wall].shootable_trigger;
			if (use_guided) {

				if (!shootable)
					continue;
				auto saved = state_;
				if (open_guided_frontier(room, side, source, physical))
					return true;
				state_ = std::move(saved);
				continue;
			}
			if (shootable && !visibility_.wall_shootable)
				continue;
			if (shootable && possible && !physical.nodes[source.source_segment].reachable) {
				// Pay an intervening gate first. Reserve remote firing work
				// for a recessed panel with a nearby physical approach.
				const auto nearby = [&](const auto &face) {
					if (!valid_segment(snapshot_, face.child))
						return false;
					if (physical.nodes[face.child].reachable)
						return !valid_wall(snapshot_, face.wall) || route_progress_wall_kind(snapshot_, state_.progress, face.wall) != route_wall_kind::closed;
					const auto &neighbors = snapshot_.topology.segments[face.child].sides;
					return std::any_of(neighbors.begin(), neighbors.end(), [&](const auto &next) {
						return valid_segment(snapshot_, next.child) && physical.nodes[next.child].reachable;
					});
				};
				const auto &sides = snapshot_.topology.segments[source.source_segment].sides;
				if (possible->nodes[source.source_segment].reachable || std::none_of(sides.begin(), sides.end(), nearby))
					continue;
			}
			if (!shootable) {
				const auto &surface = snapshot_.topology.segments[source.source_segment].sides[source.source_side];
				const bool already_open = snapshot_.state.segments[source.source_segment].sides[source.source_side].flyable;
				const bool previously_opened_door = snapshot_.topology.triggers[source.trigger].timed_contact_opening &&
				                                    route_progress_wall_opened(snapshot_, state_.progress, source.source_wall);
				if (!physical.nodes[source.source_segment].reachable ||
				    (!already_open && !previously_opened_door &&
				     !(possible && route_progress_wall_kind(snapshot_, state_.progress, source.source_wall) == route_wall_kind::open)) ||
				    surface.clearance_radius < query_.navigator.radius || !valid_segment(snapshot_, surface.child) ||
				    crosses_transport(build_route_path(physical, source.source_segment)) ||
				    snapshot_.state.walls[source.source_wall].contact_destination != -1)
					continue;
			}
			auto saved = state_;
			const auto opened = [&]() {
				if (evaluate_route_edge(snapshot_, query_, state_.progress, room, side).progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE)
					return true;
				const int wall = snapshot_.topology.segments[room].sides[side].wall;
				return possible && valid_wall(snapshot_, wall) &&
				       route_progress_wall_kind(snapshot_, saved.progress, wall) == route_wall_kind::closed &&
				       route_progress_wall_kind(snapshot_, state_.progress, wall) == route_wall_kind::open;
			};
			const std::vector<route_trigger_source> forced{ source };
			if (fire_trigger(room, side, 0, &forced) && !state_.unresolved_action &&
			    state_.steps.size() > saved.steps.size() && opened() &&
			    std::all_of(state_.steps.begin() + saved.steps.size(), state_.steps.end(), [&](auto &step) {
				    if (crosses_transport(step.path))
					    return false;
				    if (step.activation != route_activation_kind::shoot_switch)
					    return true;
				    int aperture = -1;
				    const bool confirmed = step.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED ||
				                           step.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP;
				    if (!confirmed && possible && step.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE &&
				        !saved.steps.empty() && saved.steps.back().activation == route_activation_kind::fly_through_trigger) {
					    // The switch may be recessed behind the shutter just opened.
					    // The native collision world still contains that shutter.
					    for (const auto &link : saved.steps.back().opened_links)
						    if (link.segment == source.source_segment && valid_wall(snapshot_, link.wall) &&
						        route_progress_wall_kind(snapshot_, saved.progress, link.wall) == route_wall_kind::open)
							    aperture = link.wall;
				    }
				    if (!confirmed && aperture < 0)
					    return false;
				    if (!state_.timed_key_recovery)
					    return confirmed;
				    const auto *view = visibility_.native_recovery_view;
				    if (!view || !view->opaque_switch_aim || !step.activation_position.valid ||
				        !view->opaque_switch_aim(view->user, step.segment, step.activation_position.value.data(),
				                                 step.wall, aperture, step.aim_position.value.data()))
					    return false;
				    if (!confirmed) {
					    step.switch_shot_quality = step.switch_shot_incidence_cosine < ROUTE_SWITCH_STEEP_COSINE * LEVEL_METADATA_SHOT_COSINE_ONE
					                                   ? LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP
					                                   : LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
					    if (!step.switch_guidance_candidates.empty())
						    step.switch_guidance_candidates.front().quality = step.switch_shot_quality;
				    }
				    step.aim_position.valid = true;
				    step.label_position = step.aim_position;
				    return true;
			    }))
				return true;
			state_ = std::move(saved);
			if (shootable && !state_.timed_key_recovery && !physical.nodes[source.source_segment].reachable &&
			    try_reflected_switch(source, physical, room, side))
				return true;
		}
		return false;
	}

	bool try_reflected_switch(const route_trigger_source &source, const route_search_result &physical,
	                          int room, int side)
	{
		const auto *view = visibility_.native_recovery_view;
		const int door = snapshot_.topology.segments[room].sides[side].wall;
		if (!view || !view->phoenix_door_aim || !valid_wall(snapshot_, door) ||
		    route_progress_wall_kind(snapshot_, state_.progress, door) != route_wall_kind::door ||
		    !route_progress_wall_locked(snapshot_, state_.progress, door) ||
		    !trigger_source_wall_valid(snapshot_, state_.progress, source.source_wall) ||
		    route_progress_wall_kind(snapshot_, state_.progress, source.source_wall) != route_wall_kind::overlay ||
		    !snapshot_.topology.triggers[source.trigger].has_action(route_trigger_kind::open_door) ||
		    std::any_of(state_.steps.begin(), state_.steps.end(), [](const auto &step) { return step.requires_phoenix; }))
			return false;
		// A grate next to the switch room bounds the search to two hops
		for (const auto &link : snapshot_.topology.segments[source.source_segment].sides) {
			if (!valid_segment(snapshot_, link.child))
				continue;
			for (const auto &grate : snapshot_.topology.segments[link.child].sides) {
				if (!valid_segment(snapshot_, grate.child) || !physical.nodes[grate.child].reachable ||
				    !valid_wall(snapshot_, grate.wall) ||
				    route_progress_wall_kind(snapshot_, state_.progress, grate.wall) != route_wall_kind::closed ||
				    !consume_analysis_work(visibility_))
					continue;
				auto before = state_;
				if (prepare_phoenix_shot(source.source_wall, grate.child, physical, 0, false, &source) &&
				    evaluate_route_edge(snapshot_, query_, state_.progress, room, side).progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE)
					return true;
				state_ = std::move(before);
			}
		}
		return false;
	}

	bool prepare_exit_access(const route_target &target)
	{
		if (!valid_segment(snapshot_, target.segment) || target.side < 0 ||
		    target.side >= LEVEL_METADATA_MAX_SIDES)
			return true;
		const int wall = snapshot_.topology.segments[target.segment]
		                     .sides[target.side]
		                     .wall;
		if (!valid_wall(snapshot_, wall))
			return true;
		/* Reaching the exit room does not cross its final wall
		 * A locked door also needs its remote opener, even without a key */
		auto needs_opener = [&]() {
			const auto kind = route_progress_wall_kind(snapshot_, state_.progress, wall);
			return kind == route_wall_kind::closed ||
			       (kind == route_wall_kind::door &&
			        route_progress_wall_locked(snapshot_, state_.progress, wall) &&
			        !route_progress_wall_opened(snapshot_, state_.progress, wall));
		};
		if (needs_opener()) {
			if (!fire_trigger(target.segment, target.side, 0))
				return false;
			if (needs_opener()) {
				set_problem("exit wall remains closed after its prerequisite");
				return false;
			}
		}
		const auto &exit_wall = snapshot_.state.walls[wall];
		if (exit_wall.opened || exit_wall.kind != route_wall_kind::door)
			return true;
		const auto &exit_side =
		    snapshot_.topology.segments[target.segment].sides[target.side];
		for (const int source_wall : exit_side.opener_walls) {
			if (!valid_wall(snapshot_, source_wall))
				continue;
			const int trigger = snapshot_.state.walls[source_wall].trigger;
			if (valid_trigger(snapshot_, trigger) &&
			    state_flag(state_.progress.fired_triggers, trigger))
				return true;
		}
		const int required_key = key_index(route_progress_wall_key(snapshot_, state_.progress, wall));
		return required_key < 0 || acquire_key(required_key, 0);
	}

	bool acquire_recovery_key(int depth)
	{
		static constexpr int recovery_order[] = { 0, 2, 1 };
		std::string last_problem;
		for (const int key : recovery_order) {
			const int bit = 1 << key;
			// Recovery may only try pickups allowed by this prerequisite trial.
			// An excluded pickup would mask the original obstacle on failure.
			if (semantic_key_mask_ >= 0 && !(semantic_key_mask_ & bit))
				continue;
			if (((state_.progress.key_mask | state_.progress.key_in_progress |
			      state_.progress.avoided_key_mask) &
			     bit) != 0 ||
			    targets_.keys[key].empty())
				continue;
			const auto saved = state_;
			state_.problem.clear();
			if (acquire_key(key, depth + 1))
				return true;
			if (last_problem.empty() && !state_.problem.empty())
				last_problem = state_.problem;
			state_ = saved;
		}
		if (!last_problem.empty())
			state_.problem = last_problem;
		return false;
	}

	bool move_to_target_or_visible(const route_target &target, int depth)
	{
		if (move_to_target(target.segment, target.position, depth))
			return true;
		const std::string saved_problem = state_.problem;
		state_.problem.clear();
		const auto visible = visible_path_to_target(target);
		if (!visible.reached) {
			set_problem(
			    !saved_problem.empty() ? saved_problem : "route target unreachable");
			return false;
		}
		if (!accumulate_path(visible))
			return move_to_target_or_visible(target, depth + 1);
		if (visible.waits_for_player)
			state_.note =
			    "Guide-Bot waits at the buddy-proof wall outside the boss";
		state_.progress.current_segment = visible.terminal_segment;
		state_.progress.current_position = visible.terminal_position;
		return true;
	}

	bool try_primary_pickup_access(const route_target &target)
	{
		std::vector<int> owners;
		for (const auto &opening : snapshot_.state.object_removal_openings) {
			if (opening.owner < 0 || static_cast<std::size_t>(opening.owner) >= snapshot_.state.objects.size() ||
			    !valid_wall(snapshot_, opening.wall)) continue;
			const auto &item = snapshot_.state.objects[opening.owner];
			const auto &wall = snapshot_.topology.walls[opening.wall];
			if (item.kind != route_object_kind::powerup || item.should_be_dead || !item.position.valid ||
			    !valid_segment(snapshot_, item.segment) || !valid_segment(snapshot_, wall.segment) ||
			    wall.side < 0 || wall.side >= LEVEL_METADATA_MAX_SIDES) continue;
			if (wall.segment != target.segment && snapshot_.topology.segments[wall.segment].sides[wall.side].child != target.segment)
				continue;
			if (std::find(owners.begin(), owners.end(), opening.owner) == owners.end()) owners.push_back(opening.owner);
		}
		if (owners.empty() || path_to_position(target.segment, target.position, false, false).reached) return false;
		const auto initial = state_;
		for (int owner : owners) {
			state_ = initial;
			const auto &item = snapshot_.state.objects[owner];
			if (!move_to_target(item.segment, item.position, 0) || state_.unresolved_action) continue;
			route_semantic_step step;
			step.kind = route_semantic_step_kind::powerup;
			step.activation = route_activation_kind::pickup_powerup;
			step.label = "Collect weapon";
			step.segment = item.segment;
			step.key_carrier_object = owner;
			step.aim_position = step.label_position = item.position;
			if (append_step(step) && move_primary_with_key_recovery_impl(target)) return true;
		}
		state_ = initial;
		return false;
	}

	bool move_primary_with_key_recovery(const route_target &target)
	{
		if (try_primary_pickup_access(target)) return true;
		if (!allow_guided_shots_)
			return move_primary_with_key_recovery_impl(target);
		/* A guided door shot must not preempt an ordinary firing pose outside
		 * the reactor or boss room. Try the complete primary approach first */
		const auto initial = state_;
		allow_guided_shots_ = false;
		const bool ordinary = move_primary_with_key_recovery_impl(target);
		allow_guided_shots_ = true;
		if (ordinary)
			return true;
		state_ = initial;
		return move_primary_with_key_recovery_impl(target);
	}

	bool try_robot_gate_access(const route_target &target, bool require_contact = false, bool allow_chain = true)
	{
		if (state_.steps.size() >= LEVEL_METADATA_MAX_ROUTE_STEPS ||
		    !consume_analysis_work(visibility_, snapshot_.topology.segments.size()))
			return false;
		const auto reached = search_routes(snapshot_, query_, state_.progress, false);
		const auto reachable = [&](int segment) {
			return segment >= 0 && static_cast<std::size_t>(segment) < reached.nodes.size() &&
			       reached.nodes[segment].reachable;
		};
		// Key gates can alternate between an authored switch and a robot owner.
		// Use the optimistic graph only to shortlist approaches that the normal
		// movement solver can then certify without an unresolved trigger.
		route_search_result possible;
		if (state_.key_gate_recovery && require_contact && target.kind == route_target_kind::key &&
		    consume_analysis_work(visibility_, snapshot_.topology.segments.size()))
			possible = search_routes(snapshot_, query_, state_.progress, true);
		const auto approachable = [&](int segment) {
			return reachable(segment) ||
			       (segment >= 0 && static_cast<std::size_t>(segment) < possible.nodes.size() &&
			        possible.nodes[segment].reachable);
		};
		std::vector<int> owners;
		for (const auto &opening : snapshot_.state.object_removal_openings) {
			if (opening.countdown_seconds || (opening.action != route_trigger_kind::open_wall && !(require_contact && opening.action == route_trigger_kind::open_door)) ||
			    opening.owner < 0 || static_cast<std::size_t>(opening.owner) >= snapshot_.state.objects.size() ||
			    !valid_wall(snapshot_, opening.wall))
				continue;
			const auto kind = route_progress_wall_kind(snapshot_, state_.progress, opening.wall);
			if (kind != route_wall_kind::closed &&
			    !(opening.action == route_trigger_kind::open_door && kind == route_wall_kind::door &&
			      !route_progress_wall_opened(snapshot_, state_.progress, opening.wall)))
				continue;
			const auto &robot = snapshot_.state.objects[opening.owner];
			const auto &wall = snapshot_.topology.walls[opening.wall];
			if (robot.kind != route_object_kind::robot || robot.boss || robot.companion ||
			    robot.should_be_dead || !robot.position.valid || !approachable(robot.segment) ||
			    !valid_segment(snapshot_, wall.segment) || wall.side < 0 || wall.side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const int child = snapshot_.topology.segments[wall.segment].sides[wall.side].child;
			/* A second owner can stand beyond a switch in the newly opened area.
			 * Use the optimistic side only to identify that boundary; move_to_target
			 * must still resolve every approach before recording the owner. */
			if (!valid_segment(snapshot_, child) ||
			    (reachable(wall.segment) == reachable(child) &&
			     (reachable(child) || approachable(wall.segment) == approachable(child))))
				continue;
			const bool already_removed = std::any_of(state_.steps.begin(), state_.steps.end(), [&](const auto &step) {
				return step.activation == route_activation_kind::destroy_gate_robot && step.key_carrier_object == opening.owner;
			});
			if (!already_removed && std::find(owners.begin(), owners.end(), opening.owner) == owners.end())
				owners.push_back(opening.owner);
		}
		const auto initial = state_;
		for (const int owner : owners) {
			if (!consume_analysis_work(visibility_, snapshot_.topology.segments.size()))
				break;
			state_ = initial;
			const auto &robot = snapshot_.state.objects[owner];
			if (!move_to_target(robot.segment, robot.position, 0) || state_.unresolved_action)
				continue;
			route_semantic_step step;
			step.kind = route_semantic_step_kind::trigger;
			step.activation = route_activation_kind::destroy_gate_robot;
			step.label = "Destroy robot to open passage";
			step.segment = robot.segment;
			step.key_carrier_object = owner;
			step.label_position = robot.position;
			if (!append_step(std::move(step)))
				continue;
			const auto after_opening = state_;
			if (require_contact ? move_to_target(target.segment, target.position, 0)
			                    : move_primary_with_key_recovery(target))
				return true;
			state_ = after_opening;
			if (allow_chain && try_robot_gate_access(target, require_contact))
				return true;
		}
		state_ = initial;
		return false;
	}

	bool try_reactor_shot_after_linked_openings(const route_target &target, bool prepare_only = false)
	{
		if (target.kind != route_target_kind::reactor || !target.position.valid ||
		    !visibility_.target_visible_with_open_walls)
			return false;
		const auto *budget = visibility_.analysis_budget;
		const auto can_probe = [&] {
			return !budget || !budget->work_limit ||
			       budget->work_used < budget->work_limit - budget->work_limit / 4;
		};
		if (!can_probe())
			return false;

		struct opening {
			int trigger;
			route_topology_trigger_link nearest_link;
			double distance;
			std::vector<int> walls;
			bool already_projected;
		};
		const auto initial = state_;
		std::vector<opening> openings;
		for (int index = 0; index < static_cast<int>(snapshot_.topology.triggers.size()); ++index) {
			const auto &trigger = snapshot_.topology.triggers[index];
			const bool already_projected = state_flag(initial.progress.fired_triggers, index);
			if (trigger.actions.size() != 1 || trigger.actions.front() != route_trigger_kind::open_wall ||
			    trigger.links.size() < 2 || (already_projected && (prepare_only || !state_.guided_frontier_recovery)))
				continue;
			opening candidate{ index, {}, std::numeric_limits<double>::infinity(), {}, already_projected };
			const auto add_closed_wall = [&](int wall) {
				if (!valid_wall(snapshot_, wall))
					return;
				const auto projected = route_progress_wall_kind(snapshot_, initial.progress, wall);
				const bool needs_witness = already_projected ? projected == route_wall_kind::open &&
				                                                   snapshot_.state.walls[wall].kind != route_wall_kind::open
				                                             : projected != route_wall_kind::open;
				if (needs_witness &&
				    std::find(candidate.walls.begin(), candidate.walls.end(), wall) == candidate.walls.end())
					candidate.walls.push_back(wall);
			};
			for (const auto &link : trigger.links) {
				if (!valid_segment(snapshot_, link.segment) || link.side < 0 ||
				    link.side >= LEVEL_METADATA_MAX_SIDES)
					continue;
				const auto &side = snapshot_.topology.segments[link.segment].sides[link.side];
				if (!valid_wall(snapshot_, side.wall) || !valid_segment(snapshot_, side.child))
					continue;
				add_closed_wall(side.wall);
				if (side.reverse_side >= 0 && side.reverse_side < LEVEL_METADATA_MAX_SIDES)
					add_closed_wall(snapshot_.topology.segments[side.child].sides[side.reverse_side].wall);
				if (side.center.valid) {
					const auto distance = point_distance(side.center, target.position);
					if (distance < candidate.distance) {
						candidate.distance = distance;
						candidate.nearest_link = link;
					}
				}
			}
			if (!candidate.walls.empty() && candidate.nearest_link.segment >= 0)
				openings.push_back(std::move(candidate));
		}
		// Keep this late recovery bounded and try the switch nearest the target first.
		const std::size_t opening_limit = (std::min) (openings.size(), std::size_t{ 6 });
		std::partial_sort(openings.begin(), openings.begin() + opening_limit, openings.end(),
		                  [](const auto &left, const auto &right) {
			                  if (left.distance != right.distance)
				                  return left.distance < right.distance;
			                  return left.trigger < right.trigger;
		                  });
		for (std::size_t i = 0; i < opening_limit; ++i) {
			const auto &candidate = openings[i];
			const auto &walls = candidate.walls;
			const auto work = snapshot_.topology.segments.size();
			if (!can_probe() || !consume_analysis_work(visibility_, work))
				break;
			auto predicted = initial.progress;
			if (!candidate.already_projected && !route_progress_apply_trigger(snapshot_, predicted, candidate.trigger))
				continue;
			const auto wall_is_open = [&](int wall) {
				return route_progress_wall_kind(snapshot_, state_.progress, wall) == route_wall_kind::open;
			};
			// Test the possible firing line before resolving the switch. The
			// predicted effects never become part of the route until it fires.
			auto rooms = search_routes(snapshot_, query_, predicted, false).visit_order;
			const auto room_limit = (std::min) (rooms.size(), std::size_t{ 32 });
			std::partial_sort(rooms.begin(), rooms.begin() + room_limit, rooms.end(), [&](int left, int right) {
				const auto first = point_distance(snapshot_.topology.segments[left].center, target.position);
				const auto second = point_distance(snapshot_.topology.segments[right].center, target.position);
				return first == second ? left < right : first < second;
			});
			bool activation_failed = false;
			std::unique_ptr<dependency_state> opened;
			if (candidate.already_projected)
				opened = std::make_unique<dependency_state>(initial);
			const auto try_room = [&](int segment) {
				if (activation_failed || !can_probe())
					return false;
				const auto &room = snapshot_.topology.segments[segment];
				const auto try_pose = [&](const route_position &position) {
					if (!position.valid || activation_failed || !can_probe() || !consume_analysis_work(visibility_) ||
					    !visibility_.target_visible_with_open_walls(
					        visibility_.user, segment, position, target.segment, target.position,
					        walls.data(), static_cast<int>(walls.size())))
						return false;
					if (visibility_.target_visible &&
					    (!consume_analysis_work(visibility_) ||
					     visibility_.target_visible(visibility_.user, segment, position, target.segment, target.position)))
						return false;
					if (!opened) {
						state_ = initial;
						state_.problem.clear();
						const auto sources = discover_sources_for_trigger(snapshot_, state_.progress, candidate.trigger, true);
						activation_failed = sources.empty() ||
						                    !fire_trigger(candidate.nearest_link.segment, candidate.nearest_link.side, 0, &sources) ||
						                    state_.unresolved_action || !state_flag(state_.progress.fired_triggers, candidate.trigger) ||
						                    !std::all_of(walls.begin(), walls.end(), wall_is_open);
						if (activation_failed)
							return false;
						opened = std::make_unique<dependency_state>(state_);
					}
					state_ = *opened;
					if (prepare_only)
						return true;
					return move_to_target(segment, position, 0) && !state_.unresolved_action &&
					       std::all_of(walls.begin(), walls.end(), wall_is_open);
				};
				if (try_pose(room.center))
					return true;
				for (const auto &side : room.sides)
					if (side.center.valid)
						for (int fraction : { 1, 3, 7, 15 })
							if (try_pose(weighted_position(room.center, side.center, fraction)))
								return true;
				return false;
			};
			for (std::size_t j = 0; j < room_limit && can_probe() && !activation_failed; ++j)
				if (try_room(rooms[j]))
					return true;
			if (activation_failed || !can_probe() || room_limit == rooms.size() ||
			    !consume_analysis_work(visibility_, rooms.size() - room_limit))
				continue;

			// A room beside an opened face can have a clear shot past terrain
			// that blocks rooms closer to the reactor.
			std::vector<std::pair<double, int>> beside_openings;
			for (auto room = rooms.begin() + room_limit; room != rooms.end(); ++room) {
				const auto &center = snapshot_.topology.segments[*room].center;
				double distance = std::numeric_limits<double>::infinity();
				for (int wall : walls) {
					const auto &face = snapshot_.topology.walls[wall].target;
					if (center.valid && face.valid)
						distance = (std::min) (distance, point_distance(center, face));
				}
				if (std::isfinite(distance))
					beside_openings.emplace_back(distance, *room);
			}
			const auto adjacent_limit = (std::min) (beside_openings.size(), std::size_t{ 16 });
			std::partial_sort(beside_openings.begin(), beside_openings.begin() + adjacent_limit, beside_openings.end());
			for (std::size_t j = 0; j < adjacent_limit && can_probe() && !activation_failed; ++j)
				if (try_room(beside_openings[j].second))
					return true;
		}
		state_ = initial;
		return false;
	}

	bool move_primary_with_key_recovery_impl(const route_target &target)
	{
		const auto initial = state_;
		std::string last_problem;
		if (move_to_target_or_visible(target, 0))
			return true;
		if (!state_.problem.empty())
			last_problem = state_.problem;
		state_ = initial;
		for (int attempt = 0; attempt < 3; ++attempt) {
			state_.problem.clear();
			if (!acquire_recovery_key(0))
				break;
			const auto key_state = state_;
			state_.problem.clear();
			if (move_to_target_or_visible(target, 0))
				return true;
			if (!state_.problem.empty())
				last_problem = state_.problem;
			state_ = key_state;
		}
		if (state_.guided_frontier_recovery && try_reactor_shot_after_linked_openings(target))
			return true;
		// A boss or reactor can be fought through grates after opening its room
		if (visibility_.target_visible_with_open_wall && valid_segment(snapshot_, target.segment)) {
			const auto preparation_start = state_;
			// Prefer accessible shots with room for positional error. A grate may
			// require precise aim without requiring a guided missile; the expanded
			// search must still resolve the opener and access to the firing pose
			for (int firing_pass = 0; firing_pass < (expand_firing_search_ ? 2 : 1); ++firing_pass) {
				const auto search = search_routes(snapshot_, query_, state_.progress, firing_pass != 0);
				for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
					const int wall = snapshot_.topology.segments[target.segment].sides[side].wall;
					if (!valid_wall(snapshot_, wall) ||
					    discover_trigger_sources_internal(snapshot_, preparation_start.progress,
					                                      target.segment, side, false, true)
					        .empty())
						continue;
					for (const int segment : search.visit_order) {
						const auto &position = snapshot_.topology.segments[segment].center;
						if (!position.valid)
							continue;
						auto visible = [&](const route_position &from) {
							return consume_analysis_work(visibility_) &&
							       visibility_.target_visible_with_open_wall(visibility_.user,
							                                                 segment, from, target.segment, target.position, wall);
						};
						bool robust = visible(position);
						for (int coordinate = 0; robust && firing_pass == 0 && query_.navigator.radius > 0 && coordinate < 3; ++coordinate)
							for (int direction : { -1, 1 }) {
								auto nearby = position;
								nearby.value[coordinate] += direction * query_.navigator.radius;
								if (!visible(nearby)) {
									robust = false;
									break;
								}
							}
						if (!robust)
							continue;
						state_ = preparation_start;
						state_.problem.clear();
						if (!fire_trigger(target.segment, side, 0)) {
							break;
						}
						const auto kind = route_progress_wall_kind(snapshot_, state_.progress, wall);
						if ((kind == route_wall_kind::open || kind == route_wall_kind::illusion ||
						     route_progress_wall_opened(snapshot_, state_.progress, wall)) &&
						    move_to_target(segment, position, 0))
							return true;
						break;
					}
					state_ = preparation_start;
				}
			}
		}
		/* An impassable grate can separate the target from its firing room.
		 * Resolve access to a verified ordinary firing pose, rather than
		 * requiring passage into the target segment itself */
		if (expand_firing_search_) {
			const auto preparation_start = state_;
			const auto search = search_routes(snapshot_, query_, state_.progress, true);
			std::vector<unsigned char> possible;
			if (snapshot_.state.independent_objectives) {
				const int missing = targets_.required_key_mask & ~state_.progress.key_mask;
				for (int key = 0; key < 3; ++key)
					if ((missing & (1 << key)) && (targets_.keys[key].empty() || !(semantic_key_mask_ & (1 << key)))) {
						possible = possible_firing_rooms(snapshot_, state_.progress, targets_, visibility_, semantic_key_mask_);
						break;
					}
			}
			route_trigger_source source;
			source.source_segment = target.segment;
			source.source_position = target.position;
			for (const int segment : search.visit_order) {
				if (segment == target.segment || (!possible.empty() && !possible[segment]))
					continue;
				route_position position;
				double extra_distance = 0;
				if (!visible_source_center_position(snapshot_, preparation_start.progress,
				                                    source, visibility_, segment, position, extra_distance) &&
				    !visible_source_detailed_position(snapshot_, source, visibility_,
				                                      segment, position, extra_distance))
					continue;
				state_ = preparation_start;
				state_.problem.clear();
				if (move_to_target(segment, position, 0))
					return true;
			}
			state_ = preparation_start;
			if (try_reactor_shot_after_linked_openings(target))
				return true;
		}
		if (state_.problem.empty() && !last_problem.empty())
			state_.problem = last_problem;
		return false;
	}

	bool finish_countdown_after_keys(const level_metadata_scan_view &view, int seconds)
	{
		std::vector<route_target> bosses;
		int authored_countdown_boss = -1;
		for (const int id : snapshot_.state.required_objectives) {
			if (id < 0 || static_cast<std::size_t>(id) >= snapshot_.state.objects.size())
				return false;
			const auto &actor = snapshot_.state.objects[id];
			if (!actor.boss || actor.should_be_dead || !actor.position.valid || !valid_segment(snapshot_, actor.segment))
				return false;
			const int authored_seconds = view.robot_removal_countdown_seconds
			                                 ? view.robot_removal_countdown_seconds(view.user, id)
			                                 : 0;
			if (authored_seconds > 0) {
				// A boss with its own countdown has to be the final objective.
				if (authored_countdown_boss >= 0)
					return false;
				authored_countdown_boss = id;
				seconds = std::min(seconds, authored_seconds);
			}
			route_target target;
			target.kind = route_target_kind::boss;
			target.segment = actor.segment;
			target.position = actor.position;
			target.object = id;
			bosses.push_back(target);
		}
		const auto key_prefix = state_;
		// Bound the calculated escape to half the terminal-speed distance to allow for turns and acceleration.
		const double allowance = static_cast<double>(visibility_.normal_player_speed) * seconds / (2 * 65536.0);
		using escape_choice = std::tuple<double, std::size_t, std::size_t>;
		std::vector<escape_choice> choices;
		for (std::size_t boss = 0; boss < bosses.size(); ++boss) {
			if (authored_countdown_boss >= 0 && bosses[boss].object != authored_countdown_boss)
				continue;
			state_ = key_prefix;
			state_.progress.current_segment = bosses[boss].segment;
			state_.progress.current_position = bosses[boss].position;
			destroy_control_center();
			for (std::size_t index = 0; index < targets_.exits.size(); ++index) {
				const auto &exit = targets_.exits[index];
				if (!valid_segment(snapshot_, exit.segment) || exit.side < 0 || exit.side >= LEVEL_METADATA_MAX_SIDES)
					continue;
				const auto &face = snapshot_.state.segments[exit.segment].sides[exit.side];
				if (!face.exit_trigger || !face.control_center_link)
					continue;
				const auto path = path_to_position(exit.segment, exit_activation_position(snapshot_, exit), false, false);
				if (path.reached && !crosses_transport(path) && path.distance < allowance)
					choices.emplace_back(path.distance, boss, index);
			}
		}
		std::sort(choices.begin(), choices.end());
		const auto guide_to_boss = [&](const route_target &boss) {
			return move_to_target(boss.segment, boss.position, 0) && !state_.unresolved_action &&
			       append_target_step(route_semantic_step_kind::boss, boss, "Boss robot");
		};
		for (const auto &[distance, last, exit_index] : choices) {
			(void) distance;
			state_ = key_prefix;
			bool reached = true;
			for (std::size_t boss = 0; boss < bosses.size(); ++boss)
				if (boss != last && !guide_to_boss(bosses[boss])) {
					reached = false;
					break;
				}
			if (!reached || !guide_to_boss(bosses[last]))
				continue;
			destroy_control_center();
			const auto &exit = targets_.exits[exit_index];
			const auto target = exit_activation_position(snapshot_, exit);
			const auto flight = path_to_position(exit.segment, target, false, false);
			const auto last_action = state_.steps.size();
			if (flight.reached && !crosses_transport(flight) && flight.distance < allowance &&
			    prepare_exit_access(exit) && move_to_target(exit.segment, target, 0) &&
			    !state_.unresolved_action && state_.steps.size() == last_action &&
			    append_target_step(route_semantic_step_kind::exit, exit, "Exit"))
				return true;
		}
		state_ = key_prefix;
		return false;
	}

	void destroy_control_center()
	{
		route_progress_destroy_control_center(snapshot_, state_.progress);
	}

	bool prepare_exit_before_countdown(const std::vector<route_target> &exits)
	{
		if (state_.unresolved_action) return false;
		const auto prefix = state_;
		dependency_state prepared_access;
		bool have_prepared_access = false;
		const auto used_transport = [&] {
			return crosses_transport(state_.pending_path) ||
			       std::any_of(state_.steps.begin() + prefix.steps.size(), state_.steps.end(),
			                   [&](const route_semantic_step &entry) { return crosses_transport(entry.path); });
		};
		for (const auto &exit : exits) {
			state_ = prefix;
			if (!side_is_route_exit(exit.segment, exit.side)) continue;
			const auto destination = exit_activation_position(snapshot_, exit);
			if (!move_to_target(exit.segment, destination, 0) || state_.unresolved_action || used_transport()) continue;
			const auto approach = state_;
			const bool access_prepared = std::any_of(approach.steps.begin() + prefix.steps.size(), approach.steps.end(),
			                                         [&](const route_semantic_step &entry) {
				                                         return entry.kind == route_semantic_step_kind::trigger && valid_trigger(snapshot_, entry.trigger) &&
				                                                snapshot_.topology.triggers[entry.trigger].has_action(route_trigger_kind::open_wall);
			                                         });
			const auto &side = snapshot_.topology.segments[exit.segment].sides[exit.side];
			bool open = prepare_exit_access(exit) && !state_.unresolved_action;
			if (open && valid_wall(snapshot_, side.wall)) {
				const auto kind = route_progress_wall_kind(snapshot_, state_.progress, side.wall);
				open = kind == route_wall_kind::open || kind == route_wall_kind::illusion ||
				       route_progress_wall_opened(snapshot_, state_.progress, side.wall);
			}
			if (!open) {
				if (access_prepared && !have_prepared_access) {
					prepared_access = approach;
					have_prepared_access = true;
				}
				continue;
			}
			if (!move_to_target(exit.segment, destination, 0) || state_.unresolved_action || used_transport()) continue;
			if (append_target_step(route_semantic_step_kind::exit, exit, "Exit") && !state_.unresolved_action)
				return true;
		}
		// Keep an earned opening on the escape path while the ship deals
		// with the remaining objectives. Only a physically usable exit ends the route.
		state_ = have_prepared_access ? std::move(prepared_access) : prefix;
		return false;
	}

	bool progress_independent_objectives(bool &progressed)
	{
		std::vector<route_target> remaining;
		for (int owner : snapshot_.state.required_objectives) {
			if (owner < 0 || static_cast<std::size_t>(owner) >= snapshot_.state.objects.size())
				return false;
			const auto &object = snapshot_.state.objects[owner];
			if (!valid_segment(snapshot_, object.segment) || !object.position.valid ||
			    (object.kind != route_object_kind::control_center && object.kind != route_object_kind::robot))
				return false;
			// Collecting a carried key can already account for a required boss.
			// A held key alone says nothing about which robot is still alive.
			if ((state_.guided_frontier_recovery || object.contains_key != route_key_requirement::none) &&
			    std::any_of(state_.steps.begin(), state_.steps.end(), [&](const auto &step) {
				    if (step.key_carrier_object != owner)
					    return false;
				    return step.activation == route_activation_kind::destroy_boss ||
				           step.activation == route_activation_kind::destroy_reactor ||
				           step.activation == route_activation_kind::destroy_gate_robot ||
				           step.activation == route_activation_kind::destroy_key_carrier;
			    })) {
				progressed = true;
				continue;
			}
			route_target target;
			target.object = owner;
			target.segment = object.segment;
			target.position = object.position;
			target.kind = object.kind == route_object_kind::robot ? route_target_kind::boss : route_target_kind::reactor;
			remaining.push_back(target);
		}
		// A defeated carrier earns the same check for a usable exit as any
		// other defeated boss, without activating the remaining reactor links.
		if (progressed && !remaining.empty() && !state_.guided_frontier_recovery && prepare_exit_before_countdown(targets_.exits))
			return true;
		bool prepared_reactor_shields = false;
		int last_reactor = -1;
		while (!remaining.empty()) {
			if (state_.guided_frontier_recovery && !prepared_reactor_shields && remaining.size() > 1 &&
			    std::all_of(remaining.begin(), remaining.end(), [](const auto &target) {
				    return target.kind == route_target_kind::reactor;
			    })) {
				for (const auto &target : remaining)
					try_reactor_shot_after_linked_openings(target, true);
				double shortest_escape = std::numeric_limits<double>::infinity();
				for (const auto &exit : targets_.exits) {
					const auto destination = exit_activation_position(snapshot_, exit);
					if (!destination.valid)
						continue;
					for (const auto &target : remaining) {
						if (!target.position.valid)
							continue;
						const double distance = point_distance(target.position, destination);
						if (distance < shortest_escape) {
							last_reactor = target.object;
							shortest_escape = distance;
						}
					}
				}
				prepared_reactor_shields = true;
			}
			const auto before = state_;
			auto choices = remaining;
			if (last_reactor >= 0 && choices.size() > 1)
				choices.erase(std::remove_if(choices.begin(), choices.end(), [&](const auto &entry) {
					              return entry.object == last_reactor;
				              }),
				              choices.end());
			bool reached = false;
			while (!choices.empty()) {
				state_ = before;
				// Keep authored order when every goal still needs preparation.
				// A directly approachable objective takes precedence over a detour.
				const auto direct = std::find_if(choices.begin(), choices.end(), [&](const route_target &entry) {
					return path_to_position(entry.segment, entry.position, false, false).reached;
				});
				const auto index = direct == choices.end() ? 0 : direct - choices.begin();
				const auto target = choices[index];
				bool approached = move_primary_with_key_recovery(target);
				if (!approached && allow_robot_gate_access_) {
					state_ = before;
					approached = try_robot_gate_access(target);
				}
				if (approached) {
					const bool boss = target.kind == route_target_kind::boss;
					if (!append_target_step(boss ? route_semantic_step_kind::boss : route_semantic_step_kind::reactor,
					                        target, boss ? "Boss robot" : "Reactor")) return false;
					remaining.erase(std::find_if(remaining.begin(), remaining.end(),
					                             [&](const route_target &entry) { return entry.object == target.object; }));
					progressed = true;
					reached = true;
					break;
				}
				choices.erase(choices.begin() + index);
			}
			if (!reached) return false;
			// A normal exit trigger can operate before the countdown. Certify only
			// an already traversable exit, without releasing any reactor links.
			if (!remaining.empty() && !state_.guided_frontier_recovery && prepare_exit_before_countdown(targets_.exits))
				return true;
		}
		if (progressed) destroy_control_center();
		return true;
	}

	// A normal fly-through exit can operate while a separately placed boss is
	// still alive. Prefer the primary route, then try only actual independent
	// exit triggers on initially traversable two-sided passages.
	bool progress_primary_or_alternate_exit(bool &progressed, bool allow_contact = true)
	{
		std::vector<route_target> alternatives;
		for (const auto &exit : targets_.exits) {
			const auto &side = snapshot_.topology.segments[exit.segment].sides[exit.side];
			const auto &state = snapshot_.state.segments[exit.segment].sides[exit.side];
			if (!state.exit_trigger || !state.flyable || state.control_center_link || !valid_wall(snapshot_, side.wall) ||
			    !valid_segment(snapshot_, side.child) || side.reverse_side < 0 || side.reverse_side >= LEVEL_METADATA_MAX_SIDES ||
			    snapshot_.state.segments[side.child].sides[side.reverse_side].control_center_link)
				continue;
			const int trigger = snapshot_.state.walls[side.wall].trigger;
			if (valid_trigger(snapshot_, trigger) && !snapshot_.state.triggers[trigger].disabled &&
			    snapshot_.topology.triggers[trigger].has_action(route_trigger_kind::exit))
				alternatives.push_back(exit);
		}
		const bool contact_available = allow_contact && std::any_of(snapshot_.state.walls.begin(), snapshot_.state.walls.end(),
		                                                            [](const route_state_wall &wall) { return wall.contact_destination >= 0; });
		if (alternatives.empty() && !contact_available) return progress_primary(progressed);
		auto prefix = state_;
		if (progress_primary(progressed)) return true;
		if (visibility_.analysis_budget && visibility_.analysis_budget->exhausted) return false;
		auto failed = std::move(state_);
		state_ = std::move(prefix);
		if (prepare_exit_before_countdown(alternatives)) return true;
		if (contact_available && try_contact_exit(true)) return true;
		state_ = std::move(failed);
		return false;
	}

	bool progress_primary(bool &progressed)
	{
		progressed = false;
		if (state_.progress.control_center_destroyed)
			return true;
		if (snapshot_.state.independent_objectives)
			return progress_independent_objectives(progressed);
		if (!targets_.bosses.empty()) {
			/* Any boss death opens the exit; an earlier sealed boss must not
			 * hide a reachable encounter. Never substitute the ghost reactor */
			const auto initial = state_;
			for (const auto &boss : targets_.bosses) {
				state_ = initial;
				if (!move_primary_with_key_recovery(boss))
					continue;
				if (!append_target_step(route_semantic_step_kind::boss, boss, "Boss robot"))
					return false;
				destroy_control_center();
				progressed = true;
				return true;
			}
			return false;
		} else if (targets_.reactor_found) {
			if (!move_primary_with_key_recovery(targets_.reactor) ||
			    !append_target_step(
			        route_semantic_step_kind::reactor, targets_.reactor,
			        "Reactor"))
				return false;
			destroy_control_center();
			progressed = true;
		}
		return true;
	}

	bool move_to_endpoint(const route_target &target)
	{
		const auto initial = state_;
		if (move_to_target(target.segment, target.position, 0))
			return true;
		const std::string direct_problem = state_.problem;
		const int direct_frontier = state_.partial_frontier_segment;
		state_ = initial;
		state_.problem.clear();
		bool progressed = false;
		if (progress_primary(progressed) && progressed &&
		    move_to_target(target.segment, target.position, 0))
			return true;
		if (!progressed) {
			state_ = initial;
			state_.partial_frontier_segment = direct_frontier;
			if (!direct_problem.empty())
				state_.problem = direct_problem;
		}
		return false;
	}

	bool append_trigger_step(
	    route_trigger_source source,
	    bool use_current_endpoint = false,
	    bool unresolved = false)
	{
		if (!valid_trigger(snapshot_, source.trigger))
			return false;
		route_semantic_step step;
		step.kind = route_semantic_step_kind::trigger;
		step.segment = unresolved && valid_segment(
		                                 snapshot_, state_.partial_frontier_segment)
		                   ? state_.partial_frontier_segment
		               : unresolved
		                   ? state_.progress.current_segment
		               : use_current_endpoint
		                   ? state_.progress.current_segment
		                   : source.source_segment;
		step.side = (unresolved || use_current_endpoint) &&
		                    step.segment != source.source_segment
		                ? -1
		                : source.source_side;
		step.wall = source.source_wall;
		step.trigger = source.trigger;
		const auto &trigger = snapshot_.topology.triggers[source.trigger];
		step.trigger_raw_type = trigger.raw_type;
		step.trigger_type_name = dependency_trigger_type_name(trigger);
		if (unresolved)
			step.activation = route_activation_kind::unresolved_trigger;
		else if (valid_wall(snapshot_, source.source_wall) &&
		         snapshot_.topology.walls[source.source_wall].shootable_trigger)
			step.activation = route_activation_kind::shoot_switch;
		else if (valid_wall(snapshot_, source.source_wall) &&
		         route_progress_wall_kind(
		             snapshot_, state_.progress, source.source_wall) ==
		             route_wall_kind::open)
			step.activation = route_activation_kind::fly_through_trigger;
		else
			step.activation = route_activation_kind::pass_through_trigger;
		const char *action =
		    step.activation == route_activation_kind::unresolved_trigger
		        ? "Locate and activate switch"
		    : step.activation == route_activation_kind::shoot_switch
		        ? "Shoot switch"
		    : step.activation == route_activation_kind::fly_through_trigger
		        ? "Fly-through"
		        : "Pass through";
		step.label = std::string(action) + " trigger " +
		             std::to_string(source.trigger);
		if (step.activation == route_activation_kind::fly_through_trigger &&
		    valid_segment(snapshot_, source.source_segment))
			step.aim_position = crossing_aim_position(
			    snapshot_, source, state_.progress.current_position);
		if (valid_wall(snapshot_, source.source_wall)) {
			if (!step.aim_position.valid)
				step.aim_position =
				    snapshot_.topology.walls[source.source_wall].target;
			step.label_position = step.aim_position;
		}
		for (const auto &link : trigger.links) {
			if (step.opened_links.size() >= LEVEL_METADATA_MAX_ROUTE_LINKS)
				break;
			int wall = -1;
			if (valid_segment(snapshot_, link.segment) && link.side >= 0 &&
			    link.side < LEVEL_METADATA_MAX_SIDES)
				wall = snapshot_.topology.segments[link.segment].sides[link.side].wall;
			step.opened_links.push_back({ link.segment, link.side, wall });
		}
		return append_step(std::move(step));
	}

	bool find_unresolved_trigger_source(
	    int segment,
	    int side,
	    int trigger,
	    route_trigger_source &source)
	{
		const auto sources = discover_trigger_sources_internal(
		    snapshot_, state_.progress, segment, side, true);
		for (const auto &candidate : sources) {
			if (candidate.trigger != trigger ||
			    !valid_wall(snapshot_, candidate.source_wall) ||
			    !snapshot_.topology.walls[candidate.source_wall]
			         .shootable_trigger)
				continue;
			source = candidate;
			return true;
		}
		return false;
	}

	bool append_unresolved_trigger(
	    int segment,
	    int side,
	    int trigger,
	    const std::string &problem)
	{
		route_trigger_source source;
		if (!find_unresolved_trigger_source(segment, side, trigger, source))
			return false;
		if (!append_trigger_step(source, false, true) ||
		    !route_progress_apply_trigger(snapshot_, state_.progress, trigger))
			return false;
		state_.unresolved_action = true;
		if (state_.unresolved_action_problem.empty())
			state_.unresolved_action_problem =
			    problem.empty() ? "switch activation route unresolved" : problem;
		if (state_.problem.empty())
			state_.problem = state_.unresolved_action_problem;
		return true;
	}

	bool expose_trigger_source(
	    const route_trigger_source &hidden_source,
	    int depth)
	{
		if (!valid_wall(snapshot_, hidden_source.source_wall))
			return false;
		const auto exposure_start = state_;
		std::string last_problem;
		for (int trigger = 0;
		     trigger < static_cast<int>(snapshot_.topology.triggers.size());
		     ++trigger) {
			const auto &actions = snapshot_.topology.triggers[trigger];
			if (!actions.has_action(route_trigger_kind::close_wall) &&
			    !actions.has_action(route_trigger_kind::illusion_on) &&
			    !actions.has_action(route_trigger_kind::close_door))
				continue;
			if (!trigger_targets_wall(
			        snapshot_, trigger, hidden_source.source_wall))
				continue;
			auto sources = discover_sources_for_trigger(
			    snapshot_, state_.progress, trigger, false);
			sources.erase(
			    std::remove_if(
			        sources.begin(), sources.end(), [&](const auto &source) {
				        return !trigger_source_fits_navigator(
				            snapshot_, query_, source);
			        }),
			    sources.end());
			if (sources.empty())
				continue;
			state_ = exposure_start;
			const auto &link = snapshot_.topology.triggers[trigger].links.front();
			if (!fire_trigger(
			        link.segment, link.side, depth + 1, &sources)) {
				if (!state_.problem.empty())
					last_problem = state_.problem;
				continue;
			}
			if (route_progress_wall_kind(
			        snapshot_, state_.progress, hidden_source.source_wall) !=
			    route_wall_kind::open)
				return true;
		}
		state_ = exposure_start;
		if (!last_problem.empty())
			state_.problem = last_problem;
		return false;
	}

	bool prepare_unreachable_trigger_source(
	    const route_trigger_source &source,
	    int depth)
	{
		if (!valid_wall(snapshot_, source.source_wall) ||
		    !valid_segment(snapshot_, source.source_segment) ||
		    state_flag(state_.progress.trigger_in_progress, source.trigger))
			return false;
		const auto preparation_start = state_;
		const auto initial_kind = route_progress_wall_kind(
		    snapshot_, state_.progress, source.source_wall);
		const bool initial_locked = route_progress_wall_locked(
		    snapshot_, state_.progress, source.source_wall);
		const bool initial_opened = route_progress_wall_opened(
		    snapshot_, state_.progress, source.source_wall);
		std::string last_problem;
		// Access can require opening the room boundary rather than the switch face
		auto source_boundary_target = [&](int trigger) {
			for (const auto &side : snapshot_.topology.segments[source.source_segment].sides)
				if (valid_wall(snapshot_, side.wall) &&
				    route_progress_wall_kind(snapshot_, preparation_start.progress, side.wall) == route_wall_kind::closed &&
				    trigger_targets_wall(snapshot_, trigger, side.wall))
					return side.wall;
			return -1;
		};
		// Preserve direct source preparation before trying room access alternatives
		for (int pass = 0; pass < 2; ++pass) {
			for (int trigger = 0;
			     trigger < static_cast<int>(snapshot_.topology.triggers.size());
			     ++trigger) {
				if (trigger == source.trigger ||
				    !route_trigger_opens_path(
				        snapshot_.topology.triggers[trigger]) ||
				    (trigger_targets_wall(snapshot_, trigger, source.source_wall) != (pass == 0)) ||
				    (pass == 1 && source_boundary_target(trigger) < 0) ||
				    !trigger_effect_needed(snapshot_, state_.progress, trigger))
					continue;
				auto sources = discover_sources_for_trigger(
				    snapshot_, state_.progress, trigger, false);
				sources.erase(
				    std::remove_if(
				        sources.begin(), sources.end(), [&](const auto &candidate) {
					        return !trigger_source_fits_navigator(
					            snapshot_, query_, candidate);
				        }),
				    sources.end());
				if (sources.empty() ||
				    snapshot_.topology.triggers[trigger].links.empty())
					continue;
				state_ = preparation_start;
				state_.problem.clear();
				// Preparation is a dependency too, including after activation rollback
				state_.progress.trigger_in_progress[source.trigger] = 1;
				const auto &link = snapshot_.topology.triggers[trigger].links.front();
				const bool prepared = fire_trigger(
				    link.segment, link.side, depth + 1, &sources);
				state_.progress.trigger_in_progress[source.trigger] = 0;
				if (!prepared) {
					if (!state_.problem.empty())
						last_problem = state_.problem;
					continue;
				}
				if (route_progress_wall_kind(
				        snapshot_, state_.progress, source.source_wall) != initial_kind ||
				    route_progress_wall_locked(snapshot_, state_.progress, source.source_wall) != initial_locked ||
				    route_progress_wall_opened(snapshot_, state_.progress, source.source_wall) != initial_opened)
					return true;
				const int boundary = source_boundary_target(trigger);
				if (boundary >= 0 && route_progress_wall_kind(snapshot_, state_.progress, boundary) != route_wall_kind::closed)
					return true;
			}
		}
		state_ = preparation_start;
		if (!last_problem.empty())
			state_.problem = last_problem;
		return false;
	}

	void resume_pending_timed_contact()
	{
		const auto *view = visibility_.native_recovery_view;
		if (!view || !view->timed_contact_opening_child)
			return;
		for (int root = 0; root < static_cast<int>(snapshot_.topology.triggers.size()); ++root) {
			const auto &action = snapshot_.topology.triggers[root];
			if (!action.timed_contact_opening)
				continue;
			int pending = 0;
			if (view->timed_contact_opening_child(view->user, root, &pending) < 0 || !pending)
				continue;
			route_semantic_step wait;
			wait.kind = route_semantic_step_kind::trigger;
			wait.activation = route_activation_kind::wait_for_gate_opening;
			wait.segment = state_.progress.current_segment;
			wait.trigger = root;
			wait.trigger_raw_type = action.raw_type;
			wait.trigger_type_name = "master";
			wait.label = "Wait for the marked passage to open";
			wait.label_position = state_.progress.current_position;
			for (const auto &link : action.links) {
				if (!valid_segment(snapshot_, link.segment) || link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES)
					continue;
				const auto &face = snapshot_.topology.segments[link.segment].sides[link.side];
				if (valid_wall(snapshot_, face.wall) && !snapshot_.state.segments[link.segment].sides[link.side].flyable)
					wait.opened_links.push_back({ link.segment, link.side, face.wall });
			}
			if (wait.opened_links.empty() || wait.opened_links.size() > LEVEL_METADATA_MAX_ROUTE_LINKS || !append_step(std::move(wait)))
				continue;
			if (action.master_navigation_children.empty())
				apply_navigation_wall_actions(snapshot_, state_.progress, action, root);
			else
				for (const int child : action.master_navigation_children)
					apply_navigation_wall_actions(snapshot_, state_.progress, snapshot_.topology.triggers[child], root);
			state_.progress.fired_triggers[root] = 1;
			state_.progress.consumed_one_shot_triggers[root] = 1;
		}
	}

	std::vector<route_topology_trigger_link> counted_unlock_links(const route_counted_gate_opening &gate) const
	{
		std::vector<route_topology_trigger_link> doors;
		for (const auto &link : snapshot_.topology.triggers[gate.timed_master].links) {
			if (!valid_segment(snapshot_, link.segment) || link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const int wall = snapshot_.topology.segments[link.segment].sides[link.side].wall;
			const int child = valid_wall(snapshot_, wall) ? snapshot_.state.walls[wall].trigger : -1;
			if (!valid_trigger(snapshot_, child))
				continue;
			const auto &leaf = snapshot_.topology.triggers[child];
			if (leaf.has_action(route_trigger_kind::unlock_door))
				for (const auto &door : leaf.links)
					if (valid_segment(snapshot_, door.segment) && door.side >= 0 && door.side < LEVEL_METADATA_MAX_SIDES)
						doors.push_back(door);
		}
		return doors;
	}

	bool try_unlock_group_for_key()
	{
		const auto initial = state_;
		for (const auto &gate : snapshot_.state.counted_gate_openings) {
			if (gate.opening != gate.timed_master || gate.timed_master < 0)
				continue;
			auto doors = counted_unlock_links(gate);
			for (int key = 0; key < 3; ++key) {
				if (!(semantic_key_mask_ & (1 << key)) || (initial.progress.key_mask & (1 << key)) ||
				    targets_.keys[key].empty())
					continue;
				const auto &destination = targets_.keys[key].front().position;
				std::stable_sort(doors.begin(), doors.end(), [&](const auto &a, const auto &b) {
					return point_distance(snapshot_.topology.segments[a.segment].sides[a.side].center, destination) <
					       point_distance(snapshot_.topology.segments[b.segment].sides[b.side].center, destination);
				});
				for (const auto &door : doors) {
					state_ = initial;
					if (try_counted_gate_access(door.segment, door.side, 0) && !state_.unresolved_action &&
					    acquire_key(key, 0))
						return true;
				}
			}
		}
		state_ = initial;
		return false;
	}

	bool try_counted_gate_access(int segment, int side, int depth)
	{
		if (!valid_segment(snapshot_, segment) || side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
			return false;
		const auto &face = snapshot_.topology.segments[segment].sides[side];
		if (!valid_wall(snapshot_, face.wall))
			return false;
		const int reverse = reverse_wall(face.wall);
		for (const auto &gate : snapshot_.state.counted_gate_openings) {
			const auto wall_kind = route_progress_wall_kind(snapshot_, state_.progress, face.wall);
			const bool unlock = gate.timed_master >= 0 && gate.opening == gate.timed_master;
			if (unlock && !state_.timed_key_recovery)
				continue;
			const auto &authored = snapshot_.topology.triggers[gate.opening];
			const bool direct_unlock = authored.has_action(route_trigger_kind::unlock_door);
			const bool locked_door = (unlock || direct_unlock || authored.has_action(route_trigger_kind::open_door)) &&
			                         wall_kind == route_wall_kind::door &&
			                         route_progress_wall_locked(snapshot_, state_.progress, face.wall);
			const bool pending_cloak = gate.owners.empty() && gate.timed_master >= 0 && wall_kind == route_wall_kind::other;
			if (state_flag(state_.progress.trigger_in_progress, gate.master) ||
			    state_flag(state_.progress.consumed_one_shot_triggers, gate.master) ||
			    (wall_kind != route_wall_kind::closed && !pending_cloak && !locked_door))
				continue;
			route_topology_trigger unlocking;
			if (unlock) {
				unlocking.actions.push_back(route_trigger_kind::unlock_door);
				unlocking.links = counted_unlock_links(gate);
			}
			const auto &opening = unlock ? unlocking : authored;
			const bool matches = std::any_of(opening.links.begin(), opening.links.end(), [&](const auto &link) {
				if (!valid_segment(snapshot_, link.segment) || link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES)
					return false;
				const int wall = snapshot_.topology.segments[link.segment].sides[link.side].wall;
				return wall >= 0 && (wall == face.wall || (!unlock && !direct_unlock && wall == reverse));
			});
			if (!matches)
				continue;
			const auto initial = state_;
			state_.progress.trigger_in_progress[gate.master] = 1;
			bool complete = true;
			for (const int owner : gate.owners) {
				const bool already_planned = std::any_of(state_.steps.begin(), state_.steps.end(), [&](const auto &step) {
					return step.key_carrier_object == owner &&
					       (step.activation == route_activation_kind::destroy_gate_robot ||
					        step.activation == route_activation_kind::rescue_gate_hostage);
				});
				if (already_planned)
					continue;
				const auto &object = snapshot_.state.objects[owner];
				if (!object.position.valid || object.should_be_dead ||
				    !move_to_target(object.segment, object.position, depth + 1) || state_.unresolved_action) {
					complete = false;
					break;
				}
				route_semantic_step step;
				step.kind = route_semantic_step_kind::trigger;
				step.trigger = gate.master;
				step.trigger_raw_type = snapshot_.topology.triggers[gate.master].raw_type;
				step.trigger_type_name = "master";
				step.segment = object.segment;
				step.key_carrier_object = owner;
				step.label_position = object.position;
				if (object.kind == route_object_kind::robot) {
					step.activation = route_activation_kind::destroy_gate_robot;
					step.label = "Destroy a robot required to open the passage";
				} else {
					step.activation = route_activation_kind::rescue_gate_hostage;
					step.label = "Rescue a hostage required to open the passage";
				}
				if (!append_step(std::move(step))) {
					complete = false;
					break;
				}
			}
			if (complete) {
				if (gate.timed_master >= 0) {
					if ((!unlock && !move_to_target(segment, snapshot_.topology.segments[segment].center, depth + 1)) ||
					    state_.unresolved_action) {
						state_ = initial;
						continue;
					}
					route_semantic_step wait;
					wait.kind = route_semantic_step_kind::trigger;
					wait.activation = route_activation_kind::wait_for_gate_opening;
					wait.segment = state_.progress.current_segment;
					wait.side = unlock ? -1 : side;
					wait.wall = face.wall;
					wait.trigger = gate.timed_master;
					wait.trigger_raw_type = snapshot_.topology.triggers[gate.timed_master].raw_type;
					wait.trigger_type_name = "master";
					wait.label = unlock ? "Wait for the marked door to unlock" : "Wait for the marked passage to open";
					wait.label_position = unlock ? state_.progress.current_position : face.center;
					if (!append_step(std::move(wait))) {
						state_ = initial;
						continue;
					}
				}
				const auto effect_step = std::find_if(state_.steps.rbegin(), state_.steps.rend(), [&](const auto &step) {
					if (gate.timed_master >= 0)
						return step.activation == route_activation_kind::wait_for_gate_opening && step.trigger == gate.timed_master;
					return (step.activation == route_activation_kind::destroy_gate_robot ||
					        step.activation == route_activation_kind::rescue_gate_hostage) &&
					       std::find(gate.owners.begin(), gate.owners.end(), step.key_carrier_object) != gate.owners.end();
				});
				if (effect_step == state_.steps.rend() ||
				    (!unlock && effect_step->opened_links.size() + opening.links.size() > LEVEL_METADATA_MAX_ROUTE_LINKS)) {
					state_ = initial;
					continue;
				}
				for (const auto &link : opening.links) {
					if (!valid_segment(snapshot_, link.segment) || link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES)
						continue;
					const int wall = snapshot_.topology.segments[link.segment].sides[link.side].wall;
					// Only the face at this wait (and its pair) is a live objective.
					if (!unlock || wall == face.wall || wall == reverse)
						effect_step->opened_links.push_back({ link.segment, link.side, wall });
				}
				state_.progress.trigger_in_progress[gate.master] = 0;
				state_.progress.consumed_one_shot_triggers[gate.master] = 1;
				apply_navigation_wall_actions(snapshot_, state_.progress, opening, gate.opening);
				route_progress_fire_trigger(state_.progress, gate.opening);
				return true;
			}
			state_ = initial;
		}
		return false;
	}

	bool fire_trigger(
	    int segment,
	    int side,
	    int depth,
	    const std::vector<route_trigger_source> *forced_sources = nullptr)
	{
		if (!consume_analysis_work(visibility_)) {
			set_problem("trigger dependency analysis incomplete");
			return false;
		}
		if (allow_counted_gate_access_ && !forced_sources && try_counted_gate_access(segment, side, depth))
			return true;
		auto raw_sources = forced_sources
		                       ? *forced_sources
		                       : discover_trigger_sources_internal(
		                             snapshot_, state_.progress, segment, side,
		                             true, true);
		raw_sources.erase(
		    std::remove_if(
		        raw_sources.begin(), raw_sources.end(), [&](const auto &source) {
			        return state_flag(state_.progress.avoided_triggers, source.trigger) ||
			               !trigger_source_fits_navigator(snapshot_, query_, source);
		        }),
		    raw_sources.end());
		if (raw_sources.empty()) {
			set_problem("trigger source missing");
			return false;
		}
		auto source = raw_sources.front();
		auto reject_dependency_loop = [&]() {
			set_problem(
			    "trigger route dependency loop: trigger " +
			    std::to_string(source.trigger) + " source " +
			    std::to_string(source.source_segment) + ":" +
			    std::to_string(source.source_side) + " wall " +
			    std::to_string(source.source_wall) + " target " +
			    std::to_string(source.target_segment) + ":" +
			    std::to_string(source.target_side));
			state_.failed_trigger = source.trigger;
			return false;
		};
		// Cyclic sources cannot yield a firing pose; avoid repeating graph searches
		if (std::all_of(raw_sources.begin(), raw_sources.end(), [&](const auto &candidate) {
			    return state_flag(state_.progress.trigger_in_progress, candidate.trigger);
		    }))
			return reject_dependency_loop();
		auto firing_sources = raw_sources;
		firing_sources.erase(
		    std::remove_if(
		        firing_sources.begin(), firing_sources.end(), [&](const auto &candidate) {
			        return !trigger_source_fits_navigator(
			                   snapshot_, query_, candidate) ||
			               !trigger_source_wall_valid(
			                   snapshot_, state_.progress,
			                   candidate.source_wall, false, true);
		        }),
		    firing_sources.end());
		if (firing_sources.empty() &&
		    valid_wall(snapshot_, source.source_wall) &&
		    snapshot_.topology.walls[source.source_wall].shootable_trigger &&
		    route_progress_wall_kind(
		        snapshot_, state_.progress, source.source_wall) ==
		        route_wall_kind::open) {
			if (state_flag(
			        state_.progress.trigger_in_progress, source.trigger)) {
				set_problem(
				    "trigger exposure dependency loop: trigger " +
				    std::to_string(source.trigger));
				state_.failed_trigger = source.trigger;
				return false;
			}
			state_.progress.trigger_in_progress[source.trigger] = 1;
			const bool exposed = expose_trigger_source(source, depth + 1);
			state_.progress.trigger_in_progress[source.trigger] = 0;
			if (!exposed) {
				set_problem(
				    "switch surface restoration unresolved: trigger " +
				    std::to_string(source.trigger) + " wall " +
				    std::to_string(source.source_wall));
				state_.failed_trigger = source.trigger;
				return false;
			}
			if (forced_sources) {
				auto exposed_sources = discover_sources_for_trigger(
				    snapshot_, state_.progress, source.trigger, false);
				return fire_trigger(
				    segment, side, depth + 1, &exposed_sources);
			}
			return fire_trigger(segment, side, depth + 1);
		}
		route_trigger_path_selection selected_firing;
		bool conditional_firing = false;
		{
			const auto search = search_trigger_approaches(snapshot_, query_, state_.progress, visibility_, false);
			selected_firing = select_trigger_firing_path_internal(
			    snapshot_, search, state_.progress, firing_sources, visibility_,
			    &switch_guidance_graph_);
			if (!selected_firing.found &&
			    visibility_.wall_potentially_shootable) {
				auto approximate_visibility = visibility_;
				approximate_visibility.wall_shootable =
				    visibility_.wall_potentially_shootable;
				approximate_visibility.approximate_shots = true;
				approximate_visibility.sample_cache_namespace ^= 0x80000000u;
				selected_firing = select_trigger_firing_path_internal(
				    snapshot_, search, state_.progress, firing_sources,
				    approximate_visibility, &switch_guidance_graph_);
			}
			if (!selected_firing.found &&
			    visibility_.wall_conditionally_shootable &&
			    visibility_.wall_first_shot_blocker) {
				auto conditional_visibility = visibility_;
				conditional_visibility.conditional_shots = true;
				conditional_visibility.control_center_destroyed = state_.progress.control_center_destroyed;
				/* Cache witnesses separately before and after predicted reactor destruction */
				conditional_visibility.sample_cache_namespace ^= state_.progress.control_center_destroyed ? 0x60000000u : 0x40000000u;
				selected_firing = select_trigger_firing_path_internal(
				    snapshot_, search, state_.progress, firing_sources,
				    conditional_visibility, &switch_guidance_graph_);
				conditional_firing = selected_firing.found;
			}
		}
		if (!selected_firing.found && visibility_.wall_conditionally_shootable &&
		    visibility_.wall_first_shot_blocker) {
			auto conditional_visibility = visibility_;
			conditional_visibility.conditional_shots = true;
			conditional_visibility.control_center_destroyed = state_.progress.control_center_destroyed;
			conditional_visibility.sample_cache_namespace ^= state_.progress.control_center_destroyed ? 0x60000000u : 0x40000000u;
			// A switch recess may be inaccessible while an outside firing pose
			// is reachable after another switch; never depend on this switch itself
			auto firing_progress = state_.progress;
			for (const auto &candidate : firing_sources)
				firing_progress.avoided_triggers[candidate.trigger] = 1;
			const auto search = search_trigger_approaches(snapshot_, query_, firing_progress, visibility_, true);
			selected_firing = select_trigger_firing_path_internal(
			    snapshot_, search, firing_progress, firing_sources,
			    conditional_visibility, nullptr, true);
			/* Optimistic switch-room access may depend on keys unlocked by this
			 * switch. If the normal search fails, retain remote poses and their
			 * bounded detailed samples before resolving the approach prerequisites */
			if (!selected_firing.found && expand_firing_search_)
				selected_firing = select_trigger_firing_path_internal(
				    snapshot_, search, firing_progress, firing_sources,
				    conditional_visibility, nullptr, true, true);
			conditional_firing = selected_firing.found;
		}
		guided_missile_route guided = {};
		bool guided_approach = false;
		if (!selected_firing.found && allow_guided_shots_ && visibility_.guided_route) {
			// A verified projectile path may start beyond another switch. Resolve
			// access to that launch pose without allowing the shot to unlock itself
			for (int pass = 0; pass < 2 && !selected_firing.found; ++pass) {
				auto launch_progress = state_.progress;
				for (const auto &candidate : firing_sources)
					launch_progress.avoided_triggers[candidate.trigger] = 1;
				const auto search = search_routes(snapshot_, query_, launch_progress, pass != 0);
				for (const auto &candidate : firing_sources) {
					if (!valid_wall(snapshot_, candidate.source_wall) || !snapshot_.topology.walls[candidate.source_wall].shootable_trigger) continue;
					if (!find_guided_shot(candidate.source_wall, search, guided, pass != 0)) continue;
					selected_firing.found = true;
					selected_firing.source = candidate;
					selected_firing.terminal_segment = guided.launch.segment;
					selected_firing.terminal_position.valid = true;
					std::copy(guided.launch.position, guided.launch.position + 3, selected_firing.terminal_position.value.begin());
					selected_firing.path = build_route_path(search, guided.launch.segment);
					guided_approach = pass != 0;
					break;
				}
			}
		}
		if (guided.point_count > 0 && guided_rounds_remaining() <= 0) {
			// A potential launch route is not evidence of supply. Only collect
			// an accessible item and recalculate from that side of the crossing.
			auto before = state_;
			auto approach = state_.progress;
			for (const auto &candidate : firing_sources)
				approach.avoided_triggers[candidate.trigger] = 1;
			const auto physical = search_routes(snapshot_, query_, approach, false);
			if (ensure_guided_supply(physical) && fire_trigger(segment, side, depth + 1, forced_sources))
				return true;
			state_ = std::move(before);
			guided = {};
			selected_firing = {};
			guided_approach = false;
		}
		if (selected_firing.found)
			source = selected_firing.source;
		const bool shootable = valid_wall(snapshot_, source.source_wall) &&
		                       snapshot_.topology.walls[source.source_wall]
		                           .shootable_trigger;
		if (state_flag(state_.progress.trigger_in_progress, source.trigger))
			return reject_dependency_loop();
		if (!shootable && valid_wall(snapshot_, source.source_wall) &&
		    (route_progress_wall_kind(
		         snapshot_, state_.progress, source.source_wall) ==
		         route_wall_kind::closed ||
		     (route_progress_wall_kind(snapshot_, state_.progress, source.source_wall) == route_wall_kind::door &&
		      route_progress_wall_locked(snapshot_, state_.progress, source.source_wall) &&
		      !route_progress_wall_opened(snapshot_, state_.progress, source.source_wall)))) {
			const auto blocked_source_start = state_;
			if (prepare_unreachable_trigger_source(source, depth + 1))
				return fire_trigger(segment, side, depth + 1, forced_sources);
			state_ = blocked_source_start;
			set_problem(
			    "non-shootable trigger source is behind a closed wall: trigger " +
			    std::to_string(source.trigger) + " source " +
			    std::to_string(source.source_segment) + ":" +
			    std::to_string(source.source_side) + " wall " +
			    std::to_string(source.source_wall));
			state_.failed_trigger = source.trigger;
			return false;
		}
		// Reaching the source room does not satisfy a keyed door crossing
		if (!shootable && valid_wall(snapshot_, source.source_wall) &&
		    route_progress_wall_kind(snapshot_, state_.progress, source.source_wall) == route_wall_kind::door &&
		    !route_progress_wall_opened(snapshot_, state_.progress, source.source_wall)) {
			const int key = key_index(route_progress_wall_key(snapshot_, state_.progress, source.source_wall));
			if (key >= 0 && !(state_.progress.key_mask & (1 << key))) {
				const auto keyed_source_start = state_;
				state_.progress.trigger_in_progress[source.trigger] = 1;
				if (!acquire_key(key, depth + 1)) {
					state_ = keyed_source_start;
					set_problem("non-shootable trigger source requires an unreachable key: trigger " +
					            std::to_string(source.trigger));
					state_.failed_trigger = source.trigger;
					return false;
				}
				state_.progress.trigger_in_progress[source.trigger] = 0;
				return fire_trigger(segment, side, depth + 1, forced_sources);
			}
		}
		/* A fired bit denotes an effect that is still active. Contrary wall
		 * transitions clear that bit when they restore a shootable surface, so
		 * only a genuinely rearmed trigger reaches the firing path again. */
		if (state_flag(state_.progress.fired_triggers, source.trigger))
			return true;
		if (!source.source_position.valid ||
		    !valid_segment(snapshot_, source.source_segment)) {
			set_problem("trigger source missing");
			state_.failed_trigger = source.trigger;
			return false;
		}
		/* Reaching a switch can require destroying a wall before activation */
		if (selected_firing.found) {
			const int cleared = clear_first_path_blastable_wall(selected_firing.path, depth);
			if (cleared < 0)
				return false;
			if (cleared > 0)
				return fire_trigger(segment, side, depth + 1, forced_sources);
		}
		const auto activation_start = state_;
		state_.progress.trigger_in_progress[source.trigger] = 1;
		const int selected_source_segment = source.source_segment;
		if (guided_approach && !move_to_target(selected_firing.terminal_segment,
		                                       selected_firing.terminal_position, depth + 1)) {
			state_.progress.trigger_in_progress[source.trigger] = 0;
			return false;
		}
		if (conditional_firing) {
			if (!consume_analysis_work(visibility_)) {
				state_.progress.trigger_in_progress[source.trigger] = 0;
				set_problem("conditional shot blocker analysis incomplete");
				return false;
			}
			const int blocker = visibility_.wall_first_shot_blocker(
			    visibility_.user, selected_firing.terminal_segment,
			    selected_firing.terminal_position, source.source_wall);
			// A remote shot cannot depend on the locked door that it opens.
			// Fall back to the ordinary source path only from a verified local
			// firing pose. The active trigger stays excluded from that path.
			route_position local;
			double distance = 0;
			if (shootable && visibility_.wall_shootable && raw_sources.size() == 1 &&
			    source.target_wall == blocker && valid_wall(snapshot_, blocker) &&
			    route_progress_wall_kind(snapshot_, state_.progress, blocker) == route_wall_kind::door &&
			    route_progress_wall_locked(snapshot_, state_.progress, blocker) &&
			    !route_progress_wall_opened(snapshot_, state_.progress, blocker) &&
			    trigger_targets_wall(snapshot_, source.trigger, blocker) &&
			    route_trigger_opens_path(snapshot_.topology.triggers[source.trigger]) &&
			    visible_source_position(snapshot_, state_.progress, source, visibility_, source.source_segment, local, distance)) {
				selected_firing = {};
				source.source_position = local;
			} else if (!(blocker < 0
			                 ? move_to_target(selected_firing.terminal_segment,
			                                  selected_firing.terminal_position, depth + 1)
			                 : resolve_shot_blocker(
			                       blocker, selected_firing.terminal_segment,
			                       selected_firing.terminal_position, depth + 1))) {
				state_.progress.trigger_in_progress[source.trigger] = 0;
				if (state_.problem.empty())
					set_problem("conditional shot blocker unresolved");
				return false;
			}
			// Other conditional poses can depend on walls this route did not open
			selected_firing.guidance_candidates.clear();
		}
		if (selected_firing.found) {
			if (!conditional_firing && !guided_approach &&
			    !accumulate_path(selected_firing.path)) {
				state_.progress.trigger_in_progress[source.trigger] = 0;
				return fire_trigger(
				    segment, side, depth + 1, forced_sources);
			}
			state_.progress.current_segment = selected_firing.terminal_segment;
			state_.progress.current_position = selected_firing.terminal_position;
			if (shootable) {
				source.source_segment = selected_firing.terminal_segment;
				source.source_position = selected_firing.terminal_position;
				if (source.source_segment != selected_source_segment)
					source.source_side = -1;
			} else if (
			    selected_firing.terminal_segment == source.source_segment &&
			    valid_wall(snapshot_, source.source_wall) &&
			    route_progress_wall_kind(
			        snapshot_, state_.progress, source.source_wall) ==
			        route_wall_kind::open &&
			    snapshot_.topology.segments[source.source_segment].center.valid)
				state_.progress.current_position =
				    snapshot_.topology.segments[source.source_segment].center;
		} else if (!move_to_target(
		               source.source_segment, source.source_position, depth + 1)) {
			// A completed prerequisite can expose a remote shot even when the
			// switch room itself remains inaccessible. Keep only verified progress
			if (shootable && state_.steps.size() > activation_start.steps.size()) {
				state_.progress.trigger_in_progress[source.trigger] = 0;
				const auto search = search_trigger_approaches(snapshot_, query_, state_.progress, visibility_, false);
				const auto retry_firing = select_trigger_firing_path_internal(
				    snapshot_, search, state_.progress, firing_sources, visibility_,
				    &switch_guidance_graph_);
				if (retry_firing.found) {
					state_.problem.clear();
					return fire_trigger(segment, side, depth + 1, forced_sources);
				}
			}
			const std::string activation_problem = state_.problem;
			state_ = activation_start;
			state_.problem.clear();
			if (prepare_unreachable_trigger_source(source, depth + 1))
				return fire_trigger(segment, side, depth + 1, forced_sources);
			state_ = activation_start;
			if (!activation_problem.empty())
				state_.problem = activation_problem;
			return false;
		} else {
			state_.progress.current_segment = source.source_segment;
			state_.progress.current_position = source.source_position;
		}
		// Reaching a switch can open its surface through a prerequisite trigger
		if (shootable && route_progress_wall_kind(
		                     snapshot_, state_.progress, source.source_wall) ==
		                     route_wall_kind::open) {
			state_.progress.trigger_in_progress[source.trigger] = 0;
			return fire_trigger(segment, side, depth + 1, forced_sources);
		}
		if (shootable && allow_counted_gate_access_ && !selected_firing.found) {
			state_.progress.trigger_in_progress[source.trigger] = 0;
			set_problem("counted gate route has no verified switch approach");
			return false;
		}
		if (guided.point_count > 0 && guided_rounds_remaining() <= 0) {
			state_ = activation_start;
			return false;
		}
		if (!append_trigger_step(
		        source, selected_firing.found && !shootable)) {
			state_.progress.trigger_in_progress[source.trigger] = 0;
			return false;
		}
		if (guided.point_count > 0) annotate_guided_shot(guided);
		if (selected_firing.found && selected_firing.uses_transparent_surface)
			state_.steps.back().uses_transparent_surface = true;
		if (selected_firing.found && shootable) {
			state_.steps.back().switch_shot_quality =
			    selected_firing.switch_shot_quality;
			state_.steps.back().switch_shot_incidence_cosine =
			    selected_firing.switch_shot_incidence_cosine;
			auto guidance = selected_firing.guidance_candidates;
			std::sort(
			    guidance.begin(), guidance.end(), [](const auto &left, const auto &right) {
				    const bool left_approximate =
				        left.quality == LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE;
				    const bool right_approximate =
				        right.quality == LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE;
				    if (left_approximate != right_approximate)
					    return !left_approximate;
				    if (left.utility != right.utility)
					    return left.utility < right.utility;
				    return left.segment < right.segment;
			    });
			auto &compiled = state_.steps.back().switch_guidance_candidates;
			route_trigger_path_selection::guidance_candidate canonical;
			canonical.segment = selected_firing.terminal_segment;
			canonical.position = selected_firing.terminal_position;
			canonical.quality = selected_firing.switch_shot_quality;
			canonical.incidence_cosine =
			    selected_firing.switch_shot_incidence_cosine;
			compiled.push_back(canonical);
			auto append_unique = [&](const auto &candidate) {
				if (std::any_of(
				        compiled.begin(), compiled.end(), [&](const auto &existing) {
					        return existing.segment == candidate.segment;
				        }))
					return;
				compiled.push_back(candidate);
			};
			auto initial_guidance = guidance;
			initial_guidance.erase(
			    std::remove_if(
			        initial_guidance.begin(), initial_guidance.end(),
			        [](const auto &candidate) {
				        return candidate.initial_start_utility < 0.0;
			        }),
			    initial_guidance.end());
			std::sort(
			    initial_guidance.begin(), initial_guidance.end(),
			    [](const auto &left, const auto &right) {
				    if (left.initial_start_utility !=
				        right.initial_start_utility)
					    return left.initial_start_utility <
					           right.initial_start_utility;
				    return left.segment < right.segment;
			    });
			for (const auto &candidate : initial_guidance) {
				if (compiled.size() >=
				    LEVEL_METADATA_MAX_SWITCH_GUIDANCE_CANDIDATES - 3)
					break;
				append_unique(candidate);
			}
			for (const auto &candidate : guidance) {
				if (compiled.size() >=
				    LEVEL_METADATA_MAX_SWITCH_GUIDANCE_CANDIDATES)
					break;
				append_unique(candidate);
			}
		}
		const auto &activated = snapshot_.topology.triggers[source.trigger];
		if (activated.timed_contact_opening) {
			route_semantic_step wait;
			wait.kind = route_semantic_step_kind::trigger;
			wait.activation = route_activation_kind::wait_for_gate_opening;
			wait.segment = state_.progress.current_segment;
			wait.trigger = source.trigger;
			wait.trigger_raw_type = activated.raw_type;
			wait.trigger_type_name = "master";
			wait.label = "Wait for the marked passage to open";
			wait.label_position = state_.progress.current_position;
			wait.opened_links = std::move(state_.steps.back().opened_links);
			if (!append_step(std::move(wait))) {
				state_.progress.trigger_in_progress[source.trigger] = 0;
				return false;
			}
		}
		if (!route_progress_apply_trigger(
		        snapshot_, state_.progress, source.trigger)) {
			state_.progress.trigger_in_progress[source.trigger] = 0;
			set_problem("trigger state transition failed");
			return false;
		}
		state_.progress.trigger_in_progress[source.trigger] = 0;
		return true;
	}

	bool move_to_target(
	    int goal_segment,
	    const route_position &goal_position,
	    int depth,
	    const route_target *static_key_target = nullptr)
	{
		if (depth > LEVEL_METADATA_MAX_ROUTE_STEPS) {
			set_problem("route dependency depth limit");
			return false;
		}
		const int saved_avoided_keys = state_.progress.avoided_key_mask;
		const auto saved_avoided_triggers = state_.progress.avoided_triggers;
		const auto saved_avoided_remote_walls = state_.progress.avoided_remote_walls;
		std::string last_dependency_problem;
		std::string unresolved_trigger_problem;
		int unresolved_trigger_segment = -1;
		int unresolved_trigger_side = -1;
		int unresolved_trigger = -1;
		for (int guard = 0; guard < LEVEL_METADATA_MAX_ROUTE_STEPS; ++guard) {
			const auto direct = path_to_position(
			    goal_segment, goal_position, false, false);
			if (direct.reached) {
				if (static_key_target) {
					const int prepared = prepare_static_key_return_path(
					    *static_key_target, depth + 1);
					if (prepared < 0)
						return false;
					if (prepared > 0)
						continue;
				}
				const int cleared = clear_first_path_blastable_wall(direct, depth);
				if (cleared < 0)
					return false;
				if (cleared > 0)
					continue;
				if (!accumulate_path(direct))
					continue;
				state_.progress.current_segment = goal_segment;
				state_.progress.current_position = goal_position;
				state_.progress.avoided_key_mask = saved_avoided_keys;
				state_.progress.avoided_triggers = saved_avoided_triggers;
				state_.progress.avoided_remote_walls = saved_avoided_remote_walls;
				state_.failed_key = -1;
				state_.failed_trigger = -1;
				return true;
			}
			const auto optimistic = path_to_position(
			    goal_segment, goal_position, true, depth == 0);
			if (!optimistic.reached || !optimistic.has_obstruction) {
				state_.problem.clear();
				if (acquire_recovery_key(depth + 1)) {
					state_.progress.avoided_key_mask = saved_avoided_keys;
					state_.progress.avoided_triggers = saved_avoided_triggers;
					state_.progress.avoided_remote_walls = saved_avoided_remote_walls;
					state_.failed_key = -1;
					state_.failed_trigger = -1;
					continue;
				}
				if (unresolved_trigger >= 0 &&
				    append_unresolved_trigger(
				        unresolved_trigger_segment, unresolved_trigger_side,
				        unresolved_trigger, unresolved_trigger_problem)) {
					if (unresolved_trigger < static_cast<int>(
					                             state_.progress.avoided_triggers.size()))
						state_.progress.avoided_triggers[unresolved_trigger] = 0;
					unresolved_trigger = -1;
					continue;
				}
				set_problem(
				    !last_dependency_problem.empty()
				        ? last_dependency_problem
				        : "route target unreachable");
				state_.progress.avoided_key_mask = saved_avoided_keys;
				state_.progress.avoided_triggers = saved_avoided_triggers;
				state_.progress.avoided_remote_walls = saved_avoided_remote_walls;
				return false;
			}
			const auto &block = optimistic.first_obstruction;
			if (valid_segment(snapshot_, optimistic.first_obstruction_segment))
				state_.partial_frontier_segment =
				    optimistic.first_obstruction_segment;
			if (block.blocker == route_edge_blocker::missing_key) {
				const auto saved = state_;
				state_.failed_key = -1;
				const int key = key_index(block.key);
				if (!acquire_key(key, depth + 1)) {
					const std::string key_problem = state_.problem;
					const int failed = state_.failed_key >= 0
					                       ? state_.failed_key
					                       : key;
					state_ = saved;
					state_.failed_key = failed;
					last_dependency_problem = key_problem;
					state_.problem.clear();
					if (failed >= 0 && failed < 3)
						state_.progress.avoided_key_mask |= 1 << failed;
				}
				continue;
			}
			if (block.blocker == route_edge_blocker::trigger) {
				const auto saved = state_;
				state_.failed_trigger = -1;
				if (!fire_trigger(
				        optimistic.first_obstruction_segment,
				        optimistic.first_obstruction_side, depth + 1)) {
					// An inaccessible shortcut must not hide a longer dependency route
					const bool avoidable =
					    state_.problem == "trigger source missing" ||
					    state_.problem == "route target unreachable" ||
					    state_.problem == "blue key unreachable" ||
					    state_.problem == "red key unreachable" ||
					    state_.problem == "gold key unreachable" ||
					    state_.problem.rfind(
					        "non-shootable trigger source is behind a closed wall", 0) == 0 ||
					    state_.problem.rfind(
					        "non-shootable trigger source requires an unreachable key", 0) == 0 ||
					    state_.problem.rfind(
					        "trigger route dependency loop", 0) == 0;
					if (avoidable && valid_trigger(snapshot_, block.trigger)) {
						const std::string trigger_problem = state_.problem;
						const int failed = state_.failed_trigger >= 0
						                       ? state_.failed_trigger
						                       : block.trigger;
						state_ = saved;
						state_.failed_trigger = failed;
						last_dependency_problem = trigger_problem;
						if (allow_unresolved_triggers_ && !state_flag(
						                                      saved.progress.trigger_in_progress, failed)) {
							route_trigger_source unresolved_source;
							if (find_unresolved_trigger_source(
							        optimistic.first_obstruction_segment,
							        optimistic.first_obstruction_side, failed,
							        unresolved_source)) {
								unresolved_trigger_segment =
								    optimistic.first_obstruction_segment;
								unresolved_trigger_side =
								    optimistic.first_obstruction_side;
								unresolved_trigger = failed;
								unresolved_trigger_problem = trigger_problem;
							}
						}
						if (failed >= 0 &&
						    failed < static_cast<int>(
						                 state_.progress.avoided_triggers.size()))
							state_.progress.avoided_triggers[failed] = 1;
						continue;
					}
					note_unresolved_obstruction(
					    optimistic.first_obstruction_segment,
					    optimistic.first_obstruction_side, block);
					state_.progress.avoided_key_mask = saved_avoided_keys;
					state_.progress.avoided_triggers = saved_avoided_triggers;
					state_.progress.avoided_remote_walls = saved_avoided_remote_walls;
					return false;
				}
				continue;
			}
			if (block.blocker == route_edge_blocker::hidden_door && use_local_aperture(optimistic, depth))
				continue;
			if (block.blocker == route_edge_blocker::hidden_door ||
			    block.blocker == route_edge_blocker::remote_door) {
				const auto saved = state_;
				const bool opened = block.blocker == route_edge_blocker::remote_door
				                        ? open_remote_door(block.wall, depth + 1)
				                        : open_hidden_door(
				                              optimistic.first_obstruction_segment,
				                              optimistic.first_obstruction_side, block.wall,
				                              depth + 1);
				if (!opened) {
					if (block.blocker == route_edge_blocker::remote_door) {
						last_dependency_problem = state_.problem;
						state_ = saved;
						state_.progress.avoided_remote_walls[block.wall] = 1;
						continue;
					}
					note_unresolved_obstruction(
					    optimistic.first_obstruction_segment,
					    optimistic.first_obstruction_side, block);
					state_.progress.avoided_key_mask = saved_avoided_keys;
					state_.progress.avoided_triggers = saved_avoided_triggers;
					state_.progress.avoided_remote_walls = saved_avoided_remote_walls;
					return false;
				}
				continue;
			}
			set_problem("unsupported route dependency");
			state_.progress.avoided_key_mask = saved_avoided_keys;
			state_.progress.avoided_triggers = saved_avoided_triggers;
			state_.progress.avoided_remote_walls = saved_avoided_remote_walls;
			return false;
		}
		set_problem(
		    !last_dependency_problem.empty()
		        ? last_dependency_problem
		        : "route dependency iteration limit");
		state_.progress.avoided_key_mask = saved_avoided_keys;
		state_.progress.avoided_triggers = saved_avoided_triggers;
		state_.progress.avoided_remote_walls = saved_avoided_remote_walls;
		return false;
	}

	const route_snapshot &snapshot_;
	const route_query &query_;
	const route_visibility_query &visibility_;
	route_target_inventory targets_;
	const switch_guidance_graph &switch_guidance_graph_;
	bool allow_unresolved_triggers_;
	int semantic_key_mask_;
	std::array<int, 3> semantic_key_order_;
	bool transition_aware_paths_;
	bool expand_firing_search_;
	bool allow_guided_shots_;
	guided_missile_route *missing_launch_ = nullptr;
	const guided_missile_route *launch_hint_ = nullptr;
	bool allow_robot_gate_access_;
	bool allow_counted_gate_access_;
	rejected_guided_approaches *rejected_guided_ = nullptr;
	dependency_state state_;
};

} // namespace

class route_native_recovery_budget
{
  public:
	explicit route_native_recovery_budget(const level_metadata_scan_view *view)
	    : view_(view), active_(view && view->route_recovery_collision_budget &&
	                           view->route_recovery_collision_budget(view->user, 1)) {}
	~route_native_recovery_budget()
	{
		finish();
	}
	bool active() const
	{
		return active_;
	}
	bool finish()
	{
		if (!active_)
			return true;
		active_ = false;
		return view_->route_recovery_collision_budget(view_->user, 0) != 0;
	}

  private:
	const level_metadata_scan_view *view_;
	bool active_;
};

route_dependency_result resolve_trigger_dependency(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_progress_state &progress,
    int segment,
    int side,
    const route_visibility_query &visibility)
{
	const auto guidance = build_switch_guidance_graph(snapshot, query);
	dependency_planner planner(snapshot, query, progress, visibility, guidance);
	return planner.resolve_trigger(segment, side);
}

route_plan_result plan_route(
    const route_snapshot &snapshot,
    const route_query &query,
    const route_visibility_query &visibility,
    bool allow_transition_compatibility)
{
	const auto guidance = build_switch_guidance_graph(snapshot, query);
	bool tried_launch_supply = false;
	bool expand_firing_search = false;
	rejected_guided_approaches rejected;
	auto plan_once = [&](bool allow_unresolved,
	                     int semantic_key_mask,
	                     const std::array<int, 3> &semantic_key_order,
	                     bool transition_aware_paths) {
		dependency_planner planner(
		    snapshot, query,
		    initial_route_progress_state(snapshot, query), visibility,
		    guidance, allow_unresolved, semantic_key_mask, semantic_key_order,
		    transition_aware_paths, expand_firing_search);
		if (query.endpoint == route_endpoint_kind::end_of_level) {
			if (tried_launch_supply || !expand_firing_search || allow_unresolved || visibility.guided_rounds > 0)
				return planner.plan_end_level(&rejected);
			guided_missile_route launch{};
			auto initial = planner.plan_end_level(&rejected, &launch);
			if (initial.status == route_plan_status::ok || !launch.point_count || !consume_analysis_work(visibility))
				return initial;
			tried_launch_supply = true;
			dependency_planner retry(snapshot, query, initial_route_progress_state(snapshot, query), visibility,
			                         guidance, false, semantic_key_mask, semantic_key_order, transition_aware_paths, true);
			auto revised = retry.plan_with_launch_supply(launch);
			if (revised.status == route_plan_status::ok && !revised.steps.empty())
				return revised;
			return initial;
		}
		if (query.endpoint == route_endpoint_kind::unexplored)
			return planner.plan_unexplored();
		return planner.plan_segment(query.target_segment);
	};
	auto plan_mode = [&](int semantic_key_mask,
	                     const std::array<int, 3> &semantic_key_order,
	                     bool allow_unresolved,
	                     bool transition_aware_paths = true) {
		auto result = plan_once(
		    false, semantic_key_mask, semantic_key_order,
		    transition_aware_paths);
		if (result.status == route_plan_status::ok ||
		    query.endpoint != route_endpoint_kind::end_of_level)
			return result;
		if (!allow_unresolved)
			return result;
		auto continued = plan_once(
		    true, semantic_key_mask, semantic_key_order,
		    transition_aware_paths);
		return continued.steps.size() > result.steps.size() ? continued : result;
	};
	const std::array<int, 3> default_key_order = { { 0, 2, 1 } };
	// A room request cannot enter a slot just because the target
	// fits a point. Keep the caller's hull and entry masks throughout.
	if (query.endpoint != route_endpoint_kind::end_of_level)
		return plan_mode(-1, default_key_order, true);
	const auto targets = discover_route_targets(snapshot);
	const int relevant_key_mask = targets.required_key_mask;
	std::vector<route_plan_result> completing_plans;
	route_plan_result best_partial;
	bool have_partial = false;
	auto key_step_mask = [](const route_plan_result &plan) {
		int mask = 0;
		for (const auto &step : plan.steps) {
			if (step.kind != route_semantic_step_kind::key)
				continue;
			const int key = key_index(step.key);
			if (key >= 0)
				mask |= 1 << key;
		}
		return mask;
	};
	auto has_unresolved_trigger = [](const route_plan_result &plan) {
		return std::any_of(
		    plan.steps.begin(), plan.steps.end(), [](const auto &step) {
			    return step.activation ==
			           route_activation_kind::unresolved_trigger;
		    });
	};
	// plan_end_level skips held keys and keys with no pickup or carrier.
	// A missing key still needs both allowed and excluded trials because
	// excluding it can steer an approach around its door.
	const int pending_keys = relevant_key_mask & ~query.progression.key_mask;
	int orderable_keys = pending_keys;
	for (int key = 0; key < 3; ++key)
		if (targets.keys[key].empty())
			orderable_keys &= ~(1 << key);
	auto collect_completing_plans = [&](bool transition_aware_paths) {
		// Find a usable route before spending the budget on key minimization
		for (int trial = -1; trial < 8; ++trial) {
			const int allowed_key_mask = trial < 0 ? pending_keys : trial;
			if ((allowed_key_mask & ~pending_keys) != 0)
				continue;
			const int ordered_mask = allowed_key_mask & orderable_keys;
			std::array<int, 3> selected_keys{};
			int selected_count = 0;
			for (int key = 0; key < 3; ++key)
				if (ordered_mask & (1 << key))
					selected_keys[selected_count++] = key;
			do {
				if (visibility.analysis_budget &&
				    (visibility.analysis_budget->exhausted ||
				     visibility.analysis_budget->was_cancelled))
					return;
				std::array<int, 3> key_order = default_key_order;
				if (trial >= 0) {
					int index = 0;
					for (int &key : key_order)
						if (ordered_mask & (1 << key))
							key = selected_keys[index++];
					if (allowed_key_mask == pending_keys && key_order == default_key_order)
						continue;
				}
				auto candidate = plan_mode(
				    allowed_key_mask, key_order, false,
				    transition_aware_paths);
				// An interrupted comparison cannot invalidate an earlier complete plan
				if (visibility.analysis_budget && visibility.analysis_budget->exhausted)
					candidate.status = route_plan_status::partial;
				if (candidate.status == route_plan_status::ok) {
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
					fprintf(
					    stderr,
					    "ROUTE-PLAN completing transition=%d keys=%d steps=%zu\n",
					    transition_aware_paths, allowed_key_mask,
					    candidate.steps.size());
					for (const auto &step : candidate.steps) {
						fprintf(stderr, "ROUTE-PLAN step kind=%d activation=%d",
						        static_cast<int>(step.kind),
						        static_cast<int>(step.activation));
						for (std::size_t edge = 0;
						     edge < step.path.sides.size() &&
						     edge < step.path.segments.size();
						     ++edge) {
							const int segment = step.path.segments[edge];
							const int side = step.path.sides[edge];
							const int wall =
							    valid_segment(snapshot, segment) && side >= 0 &&
							            side < LEVEL_METADATA_MAX_SIDES
							        ? snapshot.topology.segments[segment]
							              .sides[side]
							              .wall
							        : -1;
							const int trigger =
							    valid_wall(snapshot, wall)
							        ? snapshot.state.walls[wall].trigger
							        : -1;
							if (wall >= 0 || trigger >= 0)
								fprintf(stderr, " %d:%d:w%d:t%d", segment,
								        side, wall, trigger);
						}
						fprintf(stderr, "\n");
					}
#endif
					completing_plans.push_back(std::move(candidate));
				} else if (transition_aware_paths &&
				           (!have_partial ||
				            candidate.steps.size() > best_partial.steps.size())) {
					best_partial = std::move(candidate);
					have_partial = true;
				}
			} while (trial >= 0 && std::next_permutation(
			                           selected_keys.begin(), selected_keys.begin() + selected_count));
		}
	};
	collect_completing_plans(true);
	if (allow_transition_compatibility && completing_plans.empty())
		collect_completing_plans(false);
	/* Expand switch approaches only after the ordinary search has no complete
	 * route, preserving its successful choices and sharing the remaining budget */
	if (completing_plans.empty()) {
		expand_firing_search = true;
		collect_completing_plans(true);
		if (allow_transition_compatibility && completing_plans.empty())
			collect_completing_plans(false);
	}
	if (completing_plans.empty()) {
		auto diagnostic = plan_mode(
		    relevant_key_mask, default_key_order, true);
		if (visibility.analysis_budget && visibility.analysis_budget->exhausted)
			diagnostic.status = route_plan_status::partial;
		if (has_unresolved_trigger(diagnostic)) {
			diagnostic.status = route_plan_status::partial;
			if (diagnostic.problem.empty())
				diagnostic.problem = "switch activation route unresolved";
		}
		const bool has_removal_gate = snapshot.state.independent_objectives &&
		                              std::any_of(snapshot.state.object_removal_openings.begin(), snapshot.state.object_removal_openings.end(),
		                                          [&](const auto &opening) {
			                                          if (opening.action != route_trigger_kind::open_wall || opening.owner < 0 ||
			                                              static_cast<std::size_t>(opening.owner) >= snapshot.state.objects.size())
				                                          return false;
			                                          const auto &owner = snapshot.state.objects[opening.owner];
			                                          return owner.kind == route_object_kind::robot && !owner.boss && !owner.companion && !owner.should_be_dead;
		                                          });
		auto *budget = visibility.analysis_budget;
		const auto &prefix = !have_partial || diagnostic.steps.size() >= best_partial.steps.size()
		                         ? diagnostic
		                         : best_partial;
		if (budget && !budget->was_cancelled && visibility.native_recovery_view && !targets.exits.empty()) {
			const bool classic_grate = visibility.native_recovery_view->phoenix_door_aim &&
			                           (isolated_classic_boss(snapshot, targets, visibility.native_recovery_view->boss_replaces_reactor) ||
			                            ordinary_grate_after_independent_reactor(snapshot, targets, prefix));
			for (const bool grate : { true, false }) {
				if (grate ? !classic_grate : snapshot.state.independent_objectives)
					continue;
				route_native_recovery_budget native_budget(visibility.native_recovery_view);
				if (native_budget.active()) {
					auto recovery = *budget;
					recovery.work_used = 0;
					recovery.exhausted = false;
					auto recovery_visibility = visibility;
					recovery_visibility.analysis_budget = &recovery;
					dependency_planner planner(snapshot, query, initial_route_progress_state(snapshot, query),
					                           recovery_visibility, guidance, false, relevant_key_mask, default_key_order);
					auto complete = grate ? planner.plan_grate_exit(snapshot.state.independent_objectives ? &prefix : nullptr) : planner.plan_player_operated_exit();
					const bool confirmed = std::all_of(complete.steps.begin(), complete.steps.end(), [](const auto &step) {
						return step.activation != route_activation_kind::shoot_switch ||
						       step.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED ||
						       step.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP;
					});
					const bool native_complete = native_budget.finish();
					budget->was_cancelled = recovery.was_cancelled;
					if (confirmed && native_complete && !recovery.exhausted && !budget->was_cancelled &&
					    complete.status == route_plan_status::ok && !has_unresolved_trigger(complete)) {
						budget->exhausted = false;
						complete.required_key_mask = key_step_mask(complete);
						complete.completing_key_mask_set = 1 << complete.required_key_mask;
						return complete;
					}
				}
			}
		}
		const bool needs_contact_continuation =
		    snapshot.state.independent_objectives && prefix.steps.size() > 1 &&
		    prefix.steps.back().activation == route_activation_kind::pickup_key &&
		    prefix.steps.back().activation_position.valid && !has_unresolved_trigger(prefix) &&
		    std::any_of(snapshot.state.walls.begin(), snapshot.state.walls.end(), [&](const auto &wall) {
			    return valid_segment(snapshot, wall.contact_destination) && valid_trigger(snapshot, wall.trigger) &&
			           !snapshot.state.triggers[wall.trigger].disabled;
		    }) &&
		    (!budget || !budget->was_cancelled);
		const bool object_entrance = needs_contact_continuation &&
		                             std::any_of(snapshot.state.object_removal_openings.begin(), snapshot.state.object_removal_openings.end(),
		                                         [](const auto &opening) { return opening.action == route_trigger_kind::open_door; });
		route_snapshot transport_snapshot;
		bool timed_entrance = false;
		if (needs_contact_continuation && !object_entrance && visibility.native_recovery_view) {
			transport_snapshot = snapshot;
			timed_entrance = link_transport_openings(*visibility.native_recovery_view, transport_snapshot);
		}
		if (object_entrance || timed_entrance) {
			// Keep the calculated prefix unless the entrance and every landing objective resolve.
			route_native_recovery_budget native_budget(visibility.native_recovery_view);
			if (!visibility.native_recovery_view || native_budget.active()) {
				auto transport_budget = budget ? *budget : route_analysis_budget{};
				transport_budget.work_limit = budget ? budget->work_limit : 2000000;
				transport_budget.work_used = 0;
				transport_budget.exhausted = false;
				auto transport_visibility = visibility;
				transport_visibility.analysis_budget = &transport_budget;
				dependency_planner planner(timed_entrance ? transport_snapshot : snapshot, query, initial_route_progress_state(snapshot, query),
				                           transport_visibility, guidance, false, relevant_key_mask,
				                           default_key_order, true, false, true);
				planner.continue_calculated_prefix(prefix);
				auto continuation = planner.plan_after_contact_transport(timed_entrance);
				const bool native_complete = native_budget.finish();
				if (budget)
					budget->was_cancelled = transport_budget.was_cancelled;
				if (continuation.status == route_plan_status::ok && native_complete &&
				    !transport_budget.exhausted && !transport_budget.was_cancelled) {
					if (budget)
						budget->exhausted = false;
					continuation.required_key_mask = key_step_mask(continuation);
					continuation.completing_key_mask_set = 1 << continuation.required_key_mask;
					return continuation;
				}
			}
		}
		if (has_removal_gate && (!budget || (!budget->exhausted && !budget->was_cancelled))) {
			// An unsuccessful gate search leaves the already calculated partial route intact.
			auto gate_budget = budget ? *budget : route_analysis_budget{};
			if (!budget)
				gate_budget.work_limit = 2000000;
			auto gate_visibility = visibility;
			gate_visibility.analysis_budget = &gate_budget;
			dependency_planner planner(snapshot, query, initial_route_progress_state(snapshot, query), gate_visibility,
			                           guidance, false, relevant_key_mask, default_key_order, true, false, true);
			auto gate_route = planner.plan_end_level();
			if (budget) {
				budget->work_used = gate_budget.work_used;
				budget->was_cancelled = gate_budget.was_cancelled;
			}
			if (!gate_budget.exhausted && !gate_budget.was_cancelled && gate_route.status == route_plan_status::ok) {
				gate_route.required_key_mask = key_step_mask(gate_route);
				gate_route.completing_key_mask_set = 1 << gate_route.required_key_mask;
				return gate_route;
			}
		}
		const bool has_counted_opening =
		    std::any_of(snapshot.state.counted_gate_openings.begin(), snapshot.state.counted_gate_openings.end(),
		                [](const auto &gate) { return gate.opening != gate.timed_master; });
		if (has_counted_opening && (!budget || !budget->was_cancelled)) {
			// Reserve collision work for verifying new approaches beyond the calculated prefix.
			route_native_recovery_budget native_budget(visibility.native_recovery_view);
			auto counted_budget = budget ? *budget : route_analysis_budget{};
			counted_budget.work_limit = budget ? budget->work_limit : 2000000;
			counted_budget.work_used = 0;
			counted_budget.exhausted = false;
			auto counted_visibility = visibility;
			counted_visibility.analysis_budget = &counted_budget;
			counted_visibility.wall_potentially_shootable = nullptr;
			dependency_planner planner(snapshot, query, initial_route_progress_state(snapshot, query), counted_visibility,
			                           guidance, false, relevant_key_mask, default_key_order, true, true, has_removal_gate, true);
			const bool seeded = prefix.steps.size() > 1 && prefix.steps.back().activation == route_activation_kind::pickup_key &&
			                    prefix.steps.back().activation_position.valid && !has_unresolved_trigger(prefix) &&
			                    std::none_of(prefix.steps.begin(), prefix.steps.end(), [](const auto &step) {
				                    return step.activation == route_activation_kind::shoot_switch &&
				                           step.switch_shot_quality != LEVEL_METADATA_SWITCH_SHOT_CONFIRMED &&
				                           step.switch_shot_quality != LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP;
			                    });
			if (seeded)
				planner.continue_calculated_prefix(prefix);
			auto counted_route = planner.plan_end_level();
			const bool native_complete = native_budget.finish();
			if (budget)
				budget->was_cancelled = counted_budget.was_cancelled;
			if (native_complete && !counted_budget.exhausted && !counted_budget.was_cancelled) {
				if (counted_route.status == route_plan_status::ok) {
					if (budget)
						budget->exhausted = false;
					counted_route.required_key_mask = key_step_mask(counted_route);
					counted_route.completing_key_mask_set = 1 << counted_route.required_key_mask;
					return counted_route;
				}
				// Keep verified group progress after the original prefix even if a later step remains unresolved.
				if (seeded && counted_route.steps.size() > prefix.steps.size() &&
				    std::any_of(counted_route.steps.begin() + prefix.steps.size(), counted_route.steps.end(), [](const auto &step) {
					    return step.trigger >= 0 && (step.activation == route_activation_kind::destroy_gate_robot ||
					                                 step.activation == route_activation_kind::rescue_gate_hostage);
				    })) {
					if (budget)
						budget->exhausted = false;
					return counted_route;
				}
			}
		}
		if (prefix.steps.size() <= 1 && snapshot.state.independent_objectives &&
		    visibility.trigger_contact_poses && (!budget || (!budget->exhausted && !budget->was_cancelled)) &&
		    std::any_of(snapshot.state.object_removal_openings.begin(), snapshot.state.object_removal_openings.end(),
		                [&](const auto &opening) {
			                const auto &objectives = snapshot.state.required_objectives;
			                return opening.action == route_trigger_kind::unlock_door &&
			                       std::find(objectives.begin(), objectives.end(), opening.owner) != objectives.end();
		                })) {
			// Keep the verified contact pose as the start of the continuous continuation.
			dependency_planner approach(snapshot, query, initial_route_progress_state(snapshot, query),
			                            visibility, guidance, false, relevant_key_mask, default_key_order);
			auto contact = approach.plan_to_offset_trigger_contact();
			if (!contact.steps.empty() && (!budget || (!budget->exhausted && !budget->was_cancelled))) {
				auto crossing_query = query;
				crossing_query.navigator.prefers_continuous_motion = true;
				dependency_planner continuation(snapshot, crossing_query, contact.progress, visibility,
				                                guidance, false, relevant_key_mask, default_key_order);
				auto route = continuation.plan_continuously_after(contact);
				if (route.status == route_plan_status::ok && !has_unresolved_trigger(route) &&
				    (!budget || (!budget->exhausted && !budget->was_cancelled))) {
					route.required_key_mask = key_step_mask(route);
					route.completing_key_mask_set = 1 << route.required_key_mask;
					return route;
				}
			}
		}
		if (prefix.steps.size() <= 1 && visibility.trigger_contact_poses && visibility.wall_shootable &&
		    budget && !budget->was_cancelled && !targets.exits.empty() &&
		    std::any_of(snapshot.topology.triggers.begin(), snapshot.topology.triggers.end(), [](const auto &trigger) {
			    return trigger.has_action(route_trigger_kind::open_wall);
		    })) {
			route_native_recovery_budget native_budget(visibility.native_recovery_view);
			if (native_budget.active()) {
				auto scenery_budget = *budget;
				scenery_budget.work_used = 0;
				scenery_budget.exhausted = false;
				auto scenery_visibility = visibility;
				scenery_visibility.analysis_budget = &scenery_budget;
				dependency_planner opener(snapshot, query, initial_route_progress_state(snapshot, query), scenery_visibility,
				                          guidance, false, relevant_key_mask, default_key_order);
				auto route = opener.plan_after_scenery_frontier();
				const bool native_complete = native_budget.finish();
				budget->was_cancelled = scenery_budget.was_cancelled;
				if (native_complete && !scenery_budget.exhausted && !budget->was_cancelled && !has_unresolved_trigger(route) &&
				    route.steps.size() > prefix.steps.size()) {
					budget->exhausted = false;
					if (route.status == route_plan_status::ok) {
						route.required_key_mask = key_step_mask(route);
						route.completing_key_mask_set = 1 << route.required_key_mask;
						return route;
					}
					best_partial = std::move(route);
					have_partial = true;
				}
			}
		}
		// Give authored contact, door, and scenery continuations priority over a guided alternative.
		if (visibility.guided_route_nearby_interior && snapshot.state.independent_objectives &&
		    !has_unresolved_trigger(prefix) && budget && !budget->was_cancelled) {
			route_native_recovery_budget native_budget(visibility.native_recovery_view);
			if (native_budget.active()) {
				auto recovery_budget = *budget;
				recovery_budget.work_used = 0;
				recovery_budget.exhausted = false;
				auto recovery_visibility = visibility;
				recovery_visibility.analysis_budget = &recovery_budget;
				dependency_planner planner(snapshot, query, initial_route_progress_state(snapshot, query),
				                           recovery_visibility, guidance, false, relevant_key_mask, default_key_order);
				auto route = planner.plan_after_guided_frontier();
				if (route.status != route_plan_status::ok && !prefix.steps.empty() &&
				    std::any_of(snapshot.state.walls.begin(), snapshot.state.walls.end(),
				                [](const auto &wall) { return wall.contact_destination == LEVEL_METADATA_ROUTE_MULTIPLE_LANDINGS; })) {
					dependency_planner transfer(snapshot, query, initial_route_progress_state(snapshot, query),
					                            recovery_visibility, guidance, false, relevant_key_mask, default_key_order);
					route = transfer.plan_from_random_transport(prefix);
				}
				const bool native_complete = native_budget.finish();
				budget->was_cancelled = recovery_budget.was_cancelled;
				if (native_complete && !recovery_budget.exhausted && !budget->was_cancelled &&
				    route.status == route_plan_status::ok && route.steps.size() > prefix.steps.size()) {
					budget->exhausted = false;
					route.required_key_mask = key_step_mask(route);
					route.completing_key_mask_set = 1 << route.required_key_mask;
					return route;
				}
				// A guided search can suggest an unrelated supply on a partial
				// route. Publish the additional prefix only after a proved transport.
				if (native_complete && !recovery_budget.exhausted && !budget->was_cancelled &&
				    route.status == route_plan_status::partial && route.steps.size() > prefix.steps.size() &&
				    std::any_of(route.steps.begin() + prefix.steps.size(), route.steps.end(), [](const auto &step) {
					    return step.activation == route_activation_kind::enter_teleport;
				    })) {
					best_partial = std::move(route);
					have_partial = true;
				}
			}
		}
		// A search can run out of work before it writes the unresolved
		// switch step. A failed approach to a live opening switch is enough
		// to try the door check, never enough to publish an instruction.
		const bool blocked_switch = prefix.steps.size() > 1 && prefix.steps[1].activation == route_activation_kind::unresolved_trigger;
		const bool stalled = budget && budget->exhausted && prefix.steps.size() <= 1 &&
		                     std::any_of(rejected.recent.begin(), rejected.recent.end(), [&](const auto &miss) {
			                     if (!valid_wall(snapshot, miss.wall) || !snapshot.topology.walls[miss.wall].shootable_trigger)
				                     return false;
			                     const int trigger = snapshot.state.walls[miss.wall].trigger;
			                     return valid_trigger(snapshot, trigger) && !snapshot.state.triggers[trigger].disabled &&
			                            snapshot.topology.triggers[trigger].has_action(route_trigger_kind::open_wall);
		                     });
		if (budget && !budget->was_cancelled && visibility.native_recovery_view && visibility.native_recovery_view->guided_route_after_door &&
		    (blocked_switch || stalled)) {
			route_native_recovery_budget native_budget(visibility.native_recovery_view);
			if (native_budget.active()) {
				auto attempt = *budget;
				attempt.work_used = 0;
				attempt.exhausted = false;
				// An interrupted pass may have cached a failed collision query.
				visibility_sample_cache samples;
				auto checks = visibility;
				checks.sample_cache = &samples;
				// With no verified prefix, do not assume an intervening
				// shutter can be cleared for the next switch.
				if (stalled)
					checks.wall_conditionally_shootable = nullptr;
				checks.analysis_budget = &attempt;
				dependency_planner planner(snapshot, query, initial_route_progress_state(snapshot, query), checks, guidance, false, relevant_key_mask, default_key_order);
				auto route = planner.plan_after_shooting_guided_door();
				const bool finished = native_budget.finish();
				budget->was_cancelled = attempt.was_cancelled;
				if (finished && !attempt.exhausted && !attempt.was_cancelled && !has_unresolved_trigger(route) &&
				    (blocked_switch || route.status == route_plan_status::ok) &&
				    std::any_of(route.steps.begin(), route.steps.end(), [](const auto &step) { return step.guided_shot.point_count > 0; })) {
					budget->exhausted = false;
					if (route.status == route_plan_status::ok) {
						route.required_key_mask = key_step_mask(route);
						route.completing_key_mask_set = 1 << route.required_key_mask;
					}
					return route;
				}
			}
		}
		const auto &seed = !have_partial || diagnostic.steps.size() >= best_partial.steps.size()
		                       ? diagnostic
		                       : best_partial;
		if (seed.steps.size() <= 1 && !relevant_key_mask && visibility.native_recovery_view &&
		    visibility.native_recovery_view->reactor_pack && budget && !budget->was_cancelled) {
			route_native_recovery_budget native_budget(visibility.native_recovery_view);
			if (native_budget.active()) {
				auto supply_budget = *budget;
				supply_budget.work_used = 0;
				supply_budget.exhausted = false;
				auto supply_visibility = visibility;
				supply_visibility.analysis_budget = &supply_budget;
				dependency_planner planner(snapshot, query, initial_route_progress_state(snapshot, query), supply_visibility, guidance);
				auto route = planner.plan_reactor_from_stock_packs();
				const bool bounded = native_budget.finish();
				budget->was_cancelled = supply_budget.was_cancelled;
				if (bounded && !supply_budget.exhausted && !supply_budget.was_cancelled && route.status == route_plan_status::ok) {
					budget->exhausted = false;
					route.required_key_mask = 0;
					route.completing_key_mask_set = 1;
					return route;
				}
			}
		}
		if (seed.steps.size() == 2 && seed.steps.back().activation == route_activation_kind::destroy_reactor &&
		    seed.problem == "exit unreachable" && budget && !budget->was_cancelled) {
			// The entered reactor chamber can be one-way even when its mouth gives a clear firing stance.
			route_native_recovery_budget native_budget(visibility.native_recovery_view);
			if (native_budget.active()) {
				auto return_budget = *budget;
				return_budget.work_used = 0;
				return_budget.exhausted = false;
				auto return_visibility = visibility;
				return_visibility.analysis_budget = &return_budget;
				dependency_planner planner(snapshot, query, initial_route_progress_state(snapshot, query),
				                           return_visibility, guidance);
				auto alternate = planner.plan_reactor_from_return_side(seed.steps.back().path);
				const bool native_complete = native_budget.finish();
				budget->was_cancelled = return_budget.was_cancelled;
				if (native_complete && !return_budget.exhausted && !return_budget.was_cancelled &&
				    alternate.status == route_plan_status::ok) {
					budget->exhausted = false;
					alternate.required_key_mask = key_step_mask(alternate);
					alternate.completing_key_mask_set = 1 << alternate.required_key_mask;
					return alternate;
				}
			}
		}

		if (prefix.steps.size() <= 1 && targets.reactor_found && targets.bosses.empty() &&
		    targets.required_key_mask == 0 && !snapshot.state.control_center_destroyed &&
		    !targets.exits.empty() && visibility.native_recovery_view && budget && !budget->was_cancelled) {
			route_native_recovery_budget native_budget(visibility.native_recovery_view);
			if (native_budget.active()) {
				auto shot_budget = *budget;
				shot_budget.work_used = 0;
				shot_budget.exhausted = false;
				auto shot_visibility = visibility;
				shot_visibility.analysis_budget = &shot_budget;
				dependency_planner firing(snapshot, query, initial_route_progress_state(snapshot, query),
				                          shot_visibility, guidance, false, relevant_key_mask, default_key_order);
				auto route = firing.plan_exposed_reactor();
				const bool complete = native_budget.finish();
				budget->was_cancelled = shot_budget.was_cancelled;
				if (complete && !shot_budget.was_cancelled && !shot_budget.exhausted &&
				    route.status == route_plan_status::ok) {
					budget->exhausted = false;
					route.required_key_mask = 0;
					route.completing_key_mask_set = 1;
					return route;
				}
			}
		}
		const bool after_key = prefix.steps.size() > 1 &&
		                       prefix.steps.back().activation == route_activation_kind::pickup_key;
		if (snapshot.state.independent_objectives && budget && !budget->was_cancelled &&
		    (after_key || snapshot.state.key_mask) && !prefix.steps.empty() &&
		    prefix.progress.current_position.valid && !has_unresolved_trigger(prefix) &&
		    std::all_of(prefix.steps.begin(), prefix.steps.end(), [](const auto &step) {
			    return step.activation != route_activation_kind::shoot_switch ||
			           step.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED ||
			           step.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP;
		    }) &&
		    std::any_of(targets.exits.begin(), targets.exits.end(), [&](const auto &exit) {
			    return is_authored_blastable_exit(snapshot, exit);
		    })) {
			route_native_recovery_budget native_budget(visibility.native_recovery_view);
			if (native_budget.active()) {
				auto exit_budget = *budget;
				exit_budget.work_used = 0;
				exit_budget.exhausted = false;
				auto exit_visibility = visibility;
				exit_visibility.analysis_budget = &exit_budget;
				dependency_planner planner(snapshot, query, prefix.progress, exit_visibility, guidance, false,
				                           relevant_key_mask, default_key_order);
				auto route = planner.plan_blastable_exit_after_key(prefix);
				const bool native_complete = native_budget.finish();
				budget->was_cancelled = exit_budget.was_cancelled;
				if (native_complete && !exit_budget.exhausted && !exit_budget.was_cancelled &&
				    route.status == route_plan_status::ok && !has_unresolved_trigger(route)) {
					budget->exhausted = false;
					route.required_key_mask = key_step_mask(route);
					route.completing_key_mask_set = 1 << route.required_key_mask;
					return route;
				}
			}
		}
		const bool has_timed_unlock_group =
		    std::any_of(snapshot.state.counted_gate_openings.begin(), snapshot.state.counted_gate_openings.end(),
		                [](const auto &gate) { return gate.timed_master >= 0 && gate.opening == gate.timed_master; });
		const auto timed_key_route = [&](const route_plan_result &prefix, const route_progress_state &progress) {
			route_plan_result fallback;
			if (!has_timed_unlock_group || !progress.key_mask || !budget || budget->was_cancelled)
				return fallback;
			route_native_recovery_budget native_budget(visibility.native_recovery_view);
			if (!native_budget.active())
				return fallback;
			auto gate_budget = *budget;
			gate_budget.work_used = 0;
			gate_budget.exhausted = false;
			auto gate_visibility = visibility;
			gate_visibility.analysis_budget = &gate_budget;
			auto timed_snapshot = snapshot;
			link_timed_contact_openings(*visibility.native_recovery_view, timed_snapshot);
			dependency_planner timed_planner(timed_snapshot, query, progress, gate_visibility, guidance,
			                                 false, relevant_key_mask, default_key_order, true, false, true, true);
			auto route = timed_planner.plan_key_after_timed_gate(prefix);
			const bool native_complete = native_budget.finish();
			budget->was_cancelled = gate_budget.was_cancelled;
			if (native_complete && !gate_budget.exhausted && !budget->was_cancelled &&
			    !has_unresolved_trigger(route) && (route.progress.key_mask & ~progress.key_mask)) {
				budget->exhausted = false;
				return route;
			}
			return fallback;
		};
		const auto countdown_route = [&](bool prepare_counted_doors) -> route_plan_result {
			if (!snapshot.state.independent_objectives || snapshot.state.control_center_destroyed ||
			    !budget || budget->was_cancelled)
				return {};
			route_native_recovery_budget native_budget(visibility.native_recovery_view);
			if (!native_budget.active())
				return {};
			auto countdown_budget = *budget;
			countdown_budget.work_used = 0;
			countdown_budget.exhausted = false;
			auto countdown_visibility = visibility;
			countdown_visibility.analysis_budget = &countdown_budget;
			auto countdown_snapshot = snapshot;
			link_timed_contact_openings(*visibility.native_recovery_view, countdown_snapshot);
			dependency_planner planner(countdown_snapshot, query, initial_route_progress_state(snapshot, query),
			                           countdown_visibility, guidance, false, relevant_key_mask, default_key_order,
			                           true, false, true, true);
			auto complete = planner.plan_keys_before_countdown(prepare_counted_doors);
			const bool native_complete = native_budget.finish();
			budget->was_cancelled = countdown_budget.was_cancelled;
			const bool confirmed_shots = std::all_of(complete.steps.begin(), complete.steps.end(), [](const auto &step) {
				return step.activation != route_activation_kind::shoot_switch ||
				       step.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED ||
				       step.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP;
			});
			if (!native_complete || countdown_budget.exhausted || countdown_budget.was_cancelled ||
			    complete.status != route_plan_status::ok || !confirmed_shots)
				return {};
			budget->exhausted = false;
			complete.required_key_mask = key_step_mask(complete);
			complete.completing_key_mask_set = 1 << complete.required_key_mask;
			return complete;
		};
		if (has_timed_unlock_group &&
		    std::any_of(snapshot.state.counted_gate_openings.begin(), snapshot.state.counted_gate_openings.end(),
		                [&](const auto &gate) {
			                return snapshot.topology.triggers[gate.opening].has_action(route_trigger_kind::open_door);
		                })) {
			auto complete = countdown_route(true);
			if (complete.status == route_plan_status::ok)
				return complete;
		}
		if (has_timed_unlock_group && snapshot.state.key_mask) {
			auto live = timed_key_route({}, initial_route_progress_state(snapshot, query));
			if (!live.steps.empty())
				return live;
		}
		const bool ordinary_key_course = !snapshot.state.independent_objectives && !seed.steps.empty() &&
		                                 seed.steps.back().activation == route_activation_kind::pickup_key &&
		                                 (relevant_key_mask & ~seed.progress.key_mask);
		if ((has_removal_gate || ordinary_key_course) && budget && !budget->was_cancelled &&
		    seed.steps.size() > 1 && !has_unresolved_trigger(seed) &&
		    std::any_of(seed.steps.begin(), seed.steps.end(), [](const auto &step) {
			    return step.activation == route_activation_kind::pickup_key;
		    }) &&
		    std::none_of(seed.steps.begin(), seed.steps.end(), [](const auto &step) {
			    return step.activation == route_activation_kind::shoot_switch &&
			           step.switch_shot_quality != LEVEL_METADATA_SWITCH_SHOT_CONFIRMED &&
			           step.switch_shot_quality != LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP;
		    })) {
			// Leave all established complete routes and ordinary recovery attempts ahead of this trial.
			route_native_recovery_budget native_budget(visibility.native_recovery_view);
			if (native_budget.active()) {
				auto gate_budget = *budget;
				gate_budget.work_used = 0;
				gate_budget.exhausted = false;
				auto gate_visibility = visibility;
				gate_visibility.analysis_budget = &gate_budget;
				dependency_planner planner(snapshot, query, seed.progress, gate_visibility, guidance,
				                           false, relevant_key_mask, default_key_order, true, false, true);
				auto route = ordinary_key_course && !has_removal_gate ? planner.plan_after_ordinary_key_crossings(seed)
				                                                      : planner.plan_after_key_gate_prefix(seed);
				const bool native_complete = native_budget.finish();
				budget->was_cancelled = gate_budget.was_cancelled;
				if (native_complete && !gate_budget.exhausted && !budget->was_cancelled &&
				    route.steps.size() > seed.steps.size() && !has_unresolved_trigger(route) &&
				    std::any_of(route.steps.begin() + seed.steps.size(), route.steps.end(), [](const auto &step) {
					    return step.activation == route_activation_kind::pickup_key;
				    })) {
					budget->exhausted = false;
					if (route.status == route_plan_status::ok) {
						route.required_key_mask = key_step_mask(route);
						route.completing_key_mask_set = 1 << route.required_key_mask;
					} else if (has_timed_unlock_group) {
						auto upgraded = timed_key_route(route, route.progress);
						if (!upgraded.steps.empty()) {
							auto complete = countdown_route(false);
							if (complete.status == route_plan_status::ok)
								return complete;
							return upgraded;
						}
					}
					return route;
				}
			}
		}
		return seed;
	}
	auto bit_count = [](int mask) {
		int count = 0;
		for (; mask; mask >>= 1)
			count += mask & 1;
		return count;
	};
	auto best = std::min_element(
	    completing_plans.begin(), completing_plans.end(),
	    [&](const route_plan_result &left, const route_plan_result &right) {
		    const int left_keys = bit_count(key_step_mask(left));
		    const int right_keys = bit_count(key_step_mask(right));
		    if (left_keys != right_keys)
			    return left_keys < right_keys;
		    if (left.travel_distance != right.travel_distance)
			    return left.travel_distance < right.travel_distance;
		    return left.steps.size() < right.steps.size();
	    });
	int required_key_mask = relevant_key_mask;
	int completing_key_mask_set = 0;
	for (const auto &candidate : completing_plans) {
		const int acquired_key_mask = key_step_mask(candidate);
		required_key_mask &= acquired_key_mask;
		completing_key_mask_set |= 1 << acquired_key_mask;
	}
	best->required_key_mask = required_key_mask;
	best->completing_key_mask_set = completing_key_mask_set;
	if (visibility.analysis_budget && visibility.analysis_budget->exhausted) {
		if (!best->note.empty())
			best->note += "; ";
		best->note += "key-route optimization reached its work budget";
	}
	return std::move(*best);
}

// A relaxed path is a proposal. Join every newly admitted narrow run at the
// ship radius, including the return to ordinary navigation on its far side.
struct crossing_receipt {
	bool valid = false;
	std::array<int, 3> departure{}, landing{};
};
// Each request has one native geometry, ship radius and initial wall state.
// Wall-bearing portals are excluded from this wall-free passage cache.
using crossing_cache = std::map<std::array<int, 9>, crossing_receipt>;
static bool verify_passages(const route_snapshot &snapshot, const route_query &query,
                            const route_visibility_query &visibility, route_plan_result &plan,
                            int &failed_segment, int &failed_side, crossing_cache &cache, crossing_receipt *first_crossing = nullptr)
{
	const auto *view = visibility.native_recovery_view;
	bool found_passage = false;
	int previous_room = snapshot.state.start_segment;
	auto previous_pose = snapshot.state.start_position;
	failed_segment = failed_side = -1;
	bool leaving_pickup = false;
	for (auto &step : plan.steps) {
		auto &path = step.path;
		if (path.segments.empty()) continue;
		const int terminal_room = path.segments.back();
		if (!valid_segment(snapshot, terminal_room)) return false;
		auto terminal_pose = path.terminal_segment == terminal_room && path.terminal_position.valid
		                         ? path.terminal_position
		                         : (step.segment == terminal_room && step.activation_position.valid
		                                ? step.activation_position
		                                : snapshot.topology.segments[terminal_room].center);
		const bool pickup = step.activation == route_activation_kind::pickup_key &&
		                    step.segment == terminal_room && step.aim_position.valid;
		bool used_pickup_contact = false;
		if (leaving_pickup && path.segments.front() != previous_room) return false;
		for (size_t i = 0; i < path.sides.size() && i + 1 < path.segments.size();) {
			const size_t first = i;
			bool rejected = false;
			while (i < path.sides.size() && i + 1 < path.segments.size()) {
				const int seg = path.segments[i], side = path.sides[i];
				if (!valid_segment(snapshot, seg) || side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
					break;
				const auto &edge = snapshot.topology.segments[seg].sides[side];
				if (edge.child != path.segments[i + 1] || !valid_segment(snapshot, edge.child) ||
				    edge.clearance_radius <= 0 || edge.clearance_radius >= view->passage_radius)
					break;
				const int reverse = edge.reverse_side;
				if (reverse < 0 || reverse >= LEVEL_METADATA_MAX_SIDES)
					return false;
				const auto mask = snapshot.topology.segments[edge.child].transit_exit_masks[reverse];
				const int next = i + 1 < path.sides.size() ? path.sides[i + 1] : -1;
				rejected |= !mask || next < 0 || (next >= 0 && next < LEVEL_METADATA_MAX_SIDES && !(mask & (1u << next)));
				++i;
			}
			if (first == i && !(leaving_pickup && first == 0)) {
				++i;
				continue;
			}
			if (!rejected && !(leaving_pickup && first == 0)) continue;
			found_passage = true;
			const size_t end = i < path.sides.size() && i + 1 < path.segments.size() ? i + 1 : i;
			auto origin = snapshot.topology.segments[path.segments[first]].center;
			if (first == 0 && path.segments.front() == previous_room && previous_pose.valid)
				origin = previous_pose;
			for (size_t j = first; j < end; ++j) {
				const int seg = path.segments[j], side = path.sides[j], child = path.segments[j + 1];
				failed_segment = seg;
				failed_side = side;
				if (!valid_segment(snapshot, seg) || !valid_segment(snapshot, child) ||
				    side < 0 || side >= LEVEL_METADATA_MAX_SIDES || !origin.valid) return false;
				const auto &edge = snapshot.topology.segments[seg].sides[side];
				if (edge.child != child || edge.reverse_side < 0 || edge.reverse_side >= LEVEL_METADATA_MAX_SIDES ||
				    edge.wall >= 0 || snapshot.topology.segments[child].sides[edge.reverse_side].wall >= 0)
					return false;
				const bool contact = pickup && j + 1 == path.sides.size();
				const auto &target = contact ? step.aim_position : j + 1 == path.sides.size() ? terminal_pose
				                                                                              : snapshot.topology.segments[child].center;
				if (j + 1 == end && !target.valid) return false;
				std::array<int, 9> key{ { seg, side, contact ? 2 : int(j + 1 == end), origin.value[0], origin.value[1], origin.value[2] } };
				if (j + 1 == end) std::copy(target.value.begin(), target.value.end(), key.begin() + 6);
				auto inserted = cache.try_emplace(key);
				auto &receipt = inserted.first->second;
				if (inserted.second) {
					if (!consume_analysis_work(visibility)) return false;
					receipt.valid = view->passage_crossing(seg, side, view->passage_radius, origin.value.data(),
					                                       j + 1 == end ? target.value.data() : nullptr, receipt.departure.data(), receipt.landing.data(), contact);
					if (std::getenv("DXX_ROUTE_PASSAGE_TRACE")) std::fprintf(stderr, "GB-PASSAGE %d %d %d radius=%d walls=%d,%d ok=%d from %d %d %d via %d %d %d to %d %d %d\n",
						                                                     seg, side, child, view->passage_radius, edge.wall, snapshot.topology.segments[child].sides[edge.reverse_side].wall,
						                                                     int(receipt.valid), origin.value[0], origin.value[1], origin.value[2],
						                                                     receipt.departure[0], receipt.departure[1], receipt.departure[2], receipt.landing[0], receipt.landing[1], receipt.landing[2]);
				}
				if (!receipt.valid) {
					if (std::getenv("DXX_ROUTE_PASSAGE_TRACE")) std::fprintf(stderr, "GB-REJECT step=%s segment=%d side=%d end=%d terminal=%d target=%d,%d,%d\n",
						                                                     step.label.c_str(), seg, side, j + 1 == end, terminal_room, target.value[0], target.value[1], target.value[2]);
					return false;
				}
				if (first_crossing && j == 0) *first_crossing = receipt;
				origin.value = receipt.landing;
				if (contact) {
					used_pickup_contact = true;
					terminal_pose = origin;
					path.terminal_position = step.activation_position = origin;
					path.terminal_segment = terminal_room;
				}
			}
			i = end;
		}
		leaving_pickup = used_pickup_contact;
		previous_room = terminal_room;
		previous_pose = terminal_pose;
	}
	return found_passage;
}

bool find_live_passage_step(const route_snapshot &snapshot, route_query query,
                            const level_metadata_scan_view &view, int goal, int &side,
                            route_position &departure, route_position &landing)
{
	if (!view.passage_crossing || !valid_segment(snapshot, goal) || query.navigator.radius <= 0)
		return false;
	route_analysis_budget budget{};
	budget.work_limit = 2000000;
	route_visibility_query visibility{};
	visibility.native_recovery_view = &view;
	visibility.analysis_budget = &budget;
	query.navigator.prefers_continuous_motion = true;
	query.navigator.blocked_entry_sides.resize(snapshot.topology.segments.size());
	crossing_cache cache;
	for (int attempt = 0; attempt < 24; ++attempt) {
		auto path = build_route_path(search_routes(snapshot, query, false), goal);
		if (!path.reached || path.sides.empty()) return false;
		route_plan_result proposal;
		proposal.steps.emplace_back().path = std::move(path);
		int rejected_segment = -1, rejected_side = -1;
		crossing_receipt first;
		if (verify_passages(snapshot, query, visibility, proposal, rejected_segment, rejected_side, cache, &first)) {
			side = proposal.steps.front().path.sides.front();
			departure.value = first.departure;
			landing.value = first.landing;
			departure.valid = landing.valid = first.valid;
			return true;
		}
		if (!valid_segment(snapshot, rejected_segment) || rejected_side < 0 || rejected_side >= LEVEL_METADATA_MAX_SIDES ||
		    (query.navigator.blocked_entry_sides[rejected_segment] & (1u << rejected_side))) return false;
		query.navigator.blocked_entry_sides[rejected_segment] |= 1u << rejected_side;
	}
	return false;
}

static route_plan_result recover_full_radius_passage(const route_snapshot &snapshot, route_query query,
                                                     const route_visibility_query &visibility)
{
	query.navigator.prefers_continuous_motion = true;
	query.navigator.blocked_entry_sides.resize(snapshot.topology.segments.size());
	const int keys = discover_route_targets(snapshot).required_key_mask;
	crossing_cache cache;
	const std::array<int, 3> default_order{ { 0, 2, 1 } };
	for (int attempt = 0; attempt < 24 && consume_analysis_work(visibility); ++attempt) {
		const auto graph = build_switch_guidance_graph(snapshot, query);
		int rejected_segment = -1, rejected_side = -1;
		for (const bool expanded : { false, true }) {
			for (const bool transitions : { true, false }) {
				for (int trial = -1; trial < 8; ++trial) {
					const int mask = trial < 0 ? keys : trial;
					if ((mask & ~keys) || (trial >= 0 && mask == keys)) continue;
					if (!consume_analysis_work(visibility)) return {};
					dependency_planner planner(snapshot, query, initial_route_progress_state(snapshot, query),
					                           visibility, graph, false, mask, default_order, transitions, expanded);
					auto candidate = planner.plan_end_level();
					if (candidate.status != route_plan_status::ok || candidate.steps.empty() ||
					    candidate.steps.back().kind != route_semantic_step_kind::exit) continue;
					if (verify_passages(snapshot, query, visibility, candidate, rejected_segment, rejected_side, cache)) {
						candidate.required_key_mask = 0;
						for (const auto &step : candidate.steps)
							if (step.kind == route_semantic_step_kind::key)
								candidate.required_key_mask |= 1 << key_index(step.key);
						candidate.completing_key_mask_set = 1 << candidate.required_key_mask;
						return candidate;
					}
					if (rejected_segment >= 0) break;
				}
				if (rejected_segment >= 0) break;
			}
			if (rejected_segment >= 0) break;
		}
		if (!valid_segment(snapshot, rejected_segment) || rejected_side < 0 || rejected_side >= LEVEL_METADATA_MAX_SIDES ||
		    (query.navigator.blocked_entry_sides[rejected_segment] & (1u << rejected_side))) break;
		query.navigator.blocked_entry_sides[rejected_segment] |= 1u << rejected_side;
	}
	return {};
}

} // namespace dxx_route

namespace
{

void copy_problem(char *out, int capacity, const char *problem)
{
	if (out && capacity > 0)
		std::snprintf(out, static_cast<std::size_t>(capacity), "%s",
		              problem ? problem : "");
}

int semantic_key_index(dxx_route::route_key_requirement key)
{
	switch (key) {
		case dxx_route::route_key_requirement::blue: return 0;
		case dxx_route::route_key_requirement::red: return 1;
		case dxx_route::route_key_requirement::gold: return 2;
		default: return -1;
	}
}

const char *semantic_key_name(int key)
{
	switch (key) {
		case 0: return "blue";
		case 1: return "red";
		case 2: return "gold";
		default: return "unknown";
	}
}

struct view_visibility_context {
	const level_metadata_scan_view *view;
	// Key-order trials share the same native object poses for this plan.
	// A later plan or a live step certification must query the mine again.
	std::map<std::pair<int, int>, dxx_route::route_position> key_contacts = {};
};

bool view_target_visible(
    void *user,
    int segment,
    const dxx_route::route_position &from,
    int target_segment,
    const dxx_route::route_position &target)
{
	const auto *context = static_cast<view_visibility_context *>(user);
	return context->view->target_visible_from_segment(
	           context->view->user, segment, from.value.data(), target_segment,
	           target.value.data()) != 0;
}

bool view_target_visible_with_open_wall(void *user, int segment,
                                        const dxx_route::route_position &from, int target_segment,
                                        const dxx_route::route_position &target, int wall)
{
	const auto *context = static_cast<view_visibility_context *>(user);
	return context->view->target_visible_with_open_wall(context->view->user,
	                                                    segment, from.value.data(), target_segment, target.value.data(), wall) != 0;
}

bool view_target_visible_with_open_walls(
    void *user, int segment, const dxx_route::route_position &from, int target_segment,
    const dxx_route::route_position &target, const int *walls, int wall_count)
{
	const auto *context = static_cast<view_visibility_context *>(user);
	return context->view->target_visible_with_open_walls(
	           context->view->user, segment, from.value.data(), target_segment,
	           target.value.data(), walls, wall_count) != 0;
}

int view_wall_shootable(
    void *user,
    int segment,
    const dxx_route::route_position &from,
    int wall)
{
	const auto *context = static_cast<view_visibility_context *>(user);
	return context->view->wall_shootable_from_position(
	           context->view->user, segment, from.value.data(), wall) != 0;
}

int view_guided_route(void *user, int wall, const int *segments, int count, guided_missile_route *result)
{
	const auto *context = static_cast<view_visibility_context *>(user);
	return context->view->guided_route(context->view->user, wall, segments, count, result);
}

int view_guided_route_nearby_interior(void *user, int wall, const int *segments, int count, guided_missile_route *result)
{
	const auto *context = static_cast<view_visibility_context *>(user);
	return context->view->guided_route_nearby_interior(context->view->user, wall, segments, count, result);
}

bool view_loose_key_contact(void *user, int object, int room, dxx_route::route_position &point)
{
	auto *context = static_cast<view_visibility_context *>(user);
	const auto key = std::make_pair(object, room);
	const auto cached = context->key_contacts.find(key);
	if (cached != context->key_contacts.end()) {
		point = cached->second;
		return point.valid;
	}
	const int result = context->view->loose_key_contact(context->view->user, object, room, point.value.data());
	point.valid = result > 0;
	if (result >= 0)
		context->key_contacts.emplace(key, point);
	return point.valid;
}

bool view_trigger_contact_poses(
    void *user, int seg, int side, dxx_route::route_position &start, dxx_route::route_position &finish)
{
	const auto *context = static_cast<view_visibility_context *>(user);
	start.valid = finish.valid = !!context->view->trigger_contact_poses(
	    context->view->user, seg, side, start.value.data(), finish.value.data());
	return start.valid;
}

int view_door_shot_aim(void *user, int segment, const dxx_route::route_position &from, int wall, dxx_route::route_position &aim)
{
	const auto *context = static_cast<view_visibility_context *>(user);
	const int found = context->view->door_shot_aim_from_position(context->view->user, segment, from.value.data(), wall, aim.value.data());
	aim.valid = found != 0;
	return found;
}

int view_wall_potentially_shootable(
    void *user,
    int segment,
    const dxx_route::route_position &from,
    int wall)
{
	const auto *context = static_cast<view_visibility_context *>(user);
	return context->view->wall_potentially_shootable_from_position(
	           context->view->user, segment, from.value.data(), wall) != 0;
}

int view_wall_shootable_without_transparency(
    void *user,
    int segment,
    const dxx_route::route_position &from,
    int wall)
{
	const auto *context = static_cast<view_visibility_context *>(user);
	return context->view->wall_shootable_without_transparency_from_position(
	           context->view->user, segment, from.value.data(), wall) != 0;
}

int view_wall_conditionally_shootable(
    void *user,
    int segment,
    const dxx_route::route_position &from,
    int wall, int flags)
{
	const auto *context = static_cast<view_visibility_context *>(user);
	return context->view->wall_conditionally_shootable_from_position(
	           context->view->user, segment, from.value.data(), wall, flags) != 0;
}

int view_wall_first_shot_blocker(
    void *user,
    int segment,
    const dxx_route::route_position &from,
    int wall)
{
	const auto *context = static_cast<view_visibility_context *>(user);
	return context->view->wall_first_shot_blocker_from_position(
	    context->view->user, segment, from.value.data(), wall);
}

int view_wall_shot_incidence_cosine(
    void *user,
    const dxx_route::route_position &from,
    int wall)
{
	const auto *context = static_cast<view_visibility_context *>(user);
	return context->view->wall_shot_incidence_cosine(
	    context->view->user, from.value.data(), wall);
}

int plan_key_mask(const dxx_route::route_plan_result &plan)
{
	int mask = 0;
	for (const auto &step : plan.steps) {
		if (step.kind != dxx_route::route_semantic_step_kind::key)
			continue;
		const int key = semantic_key_index(step.key);
		if (key >= 0)
			mask |= 1 << key;
	}
	return mask;
}

int snapshot_present_key_mask(const dxx_route::route_snapshot &snapshot)
{
	int mask = 0;
	for (const auto &object : snapshot.state.objects) {
		if (object.should_be_dead)
			continue;
		const int direct_key = semantic_key_index(object.key);
		if (direct_key >= 0)
			mask |= 1 << direct_key;
		const int contained_key = semantic_key_index(object.contains_key);
		if (contained_key >= 0 && object.contains_count > 0)
			mask |= 1 << contained_key;
	}
	return mask;
}

int keys_before_transparent_shot(
    const dxx_route::route_plan_result &plan)
{
	int mask = 0;
	for (const auto &step : plan.steps) {
		if (step.uses_transparent_surface)
			return mask;
		if (step.kind != dxx_route::route_semantic_step_kind::key)
			continue;
		const int key = semantic_key_index(step.key);
		if (key >= 0)
			mask |= 1 << key;
	}
	return 0;
}

bool plan_uses_transparent_shot(const dxx_route::route_plan_result &plan)
{
	return std::any_of(
	    plan.steps.begin(), plan.steps.end(), [](const auto &step) {
		    return step.uses_transparent_surface;
	    });
}

int plan_unresolved_trigger_count(const dxx_route::route_plan_result &plan)
{
	return static_cast<int>(std::count_if(
	    plan.steps.begin(), plan.steps.end(), [](const auto &step) {
		    return step.activation ==
		           dxx_route::route_activation_kind::unresolved_trigger;
	    }));
}

bool plans_have_same_objective_sequence(
    const dxx_route::route_plan_result &left,
    const dxx_route::route_plan_result &right)
{
	return left.steps.size() == right.steps.size() &&
	       std::equal(
	           left.steps.begin(), left.steps.end(), right.steps.begin(),
	           [](const auto &left_step, const auto &right_step) {
		           return left_step.kind == right_step.kind &&
		                  left_step.trigger == right_step.trigger &&
		                  left_step.key == right_step.key;
	           });
}

void annotate_bypassable_keys(
    dxx_route::route_plan_result &plan,
    int key_mask)
{
	std::string keys;
	for (auto &step : plan.steps) {
		if (step.kind != dxx_route::route_semantic_step_kind::key)
			continue;
		const int key = semantic_key_index(step.key);
		if (key < 0 || (key_mask & (1 << key)) == 0)
			continue;
		step.can_be_bypassed = true;
		if (!keys.empty())
			keys += " and ";
		keys += semantic_key_name(key);
	}
	if (keys.empty())
		return;
	const std::string note =
	    keys + (key_mask & (key_mask - 1) ? " keys can be skipped" : " key can be skipped") +
	    " by shooting through a transparent wall";
	if (plan.note.empty())
		plan.note = note;
	else
		plan.note += "; " + note;
}

void project_position(
    const dxx_route::route_position &source,
    int &valid,
    int destination[3])
{
	valid = source.valid ? 1 : 0;
	for (int coordinate = 0; coordinate < 3; ++coordinate)
		destination[coordinate] = source.valid ? source.value[coordinate] : 0;
}

bool project_step(
    const dxx_route::route_semantic_step &source,
    level_metadata_route_step &destination)
{
	if (source.opened_links.size() > LEVEL_METADATA_MAX_ROUTE_LINKS)
		return false;
	std::memset(&destination, 0, sizeof(destination));
	destination.kind = static_cast<int>(source.kind);
	destination.seg = source.segment;
	destination.side = source.side;
	destination.wall_num = source.wall;
	destination.trigger_num = source.trigger;
	destination.trigger_type = source.trigger_raw_type;
	destination.key_index = semantic_key_index(source.key);
	destination.key_carrier_objnum = source.key_carrier_object;
	destination.can_be_bypassed = source.can_be_bypassed ? 1 : 0;
	destination.activation_kind = static_cast<int>(source.activation);
	destination.requires_guided_missile = source.guided_shot.point_count > 0;
	destination.requires_vulcan = source.requires_vulcan;
	destination.requires_phoenix = source.requires_phoenix;
	destination.wait_for_phoenix_reflector = source.wait_for_phoenix_reflector;
	destination.guided_missile_point_count = source.guided_shot.point_count;
	destination.switch_shot_quality = source.switch_shot_quality;
	destination.switch_shot_incidence_cosine =
	    source.switch_shot_incidence_cosine;
	destination.switch_guidance_candidate_count = static_cast<int>(
	    std::min(
	        source.switch_guidance_candidates.size(),
	        static_cast<std::size_t>(
	            LEVEL_METADATA_MAX_SWITCH_GUIDANCE_CANDIDATES)));
	for (int index = 0; index < destination.switch_guidance_candidate_count;
	     ++index) {
		const auto &candidate = source.switch_guidance_candidates[index];

		destination.switch_guidance_candidate_seg[index] = candidate.segment;
		for (int coordinate = 0; coordinate < 3; ++coordinate)
			destination.switch_guidance_candidate_pos[index][coordinate] =
			    candidate.position.valid ? candidate.position.value[coordinate] : 0;
		destination.switch_guidance_candidate_quality[index] = candidate.quality;
		destination.switch_guidance_candidate_incidence[index] =
		    candidate.incidence_cosine;
	}
	destination.path_segment_count =
	    static_cast<int>(source.path.segments.size());
	destination.path_terminal_segment = source.path.terminal_segment;
	project_position(
	    source.activation_position, destination.activation_pos_valid,
	    destination.activation_pos);
	project_position(
	    source.aim_position, destination.aim_pos_valid, destination.aim_pos);
	project_position(
	    source.label_position, destination.label_pos_valid,
	    destination.label_pos);
	destination.distance_from_previous = source.distance_from_previous;
	std::snprintf(
	    destination.label, sizeof(destination.label), "%s",
	    source.label.c_str());
	std::snprintf(
	    destination.trigger_type_name,
	    sizeof(destination.trigger_type_name), "%s",
	    source.trigger_type_name.c_str());
	destination.opened_link_count =
	    static_cast<int>(source.opened_links.size());
	for (int link = 0; link < destination.opened_link_count; ++link) {
		destination.opened_link_seg[link] = source.opened_links[link].segment;
		destination.opened_link_side[link] = source.opened_links[link].side;
		destination.opened_link_wall[link] = source.opened_links[link].wall;
	}
	return true;
}

bool project_plan(
    const dxx_route::route_plan_result &source,
    int endpoint_kind,
    level_metadata_state &destination,
    level_metadata_unexplored_route *unexplored,
    route_planner_plan_summary &summary,
    std::string &problem)
{
	if (source.steps.size() > LEVEL_METADATA_MAX_ROUTE_STEPS) {
		problem = "shared route exceeds route step capacity";
		return false;
	}
	level_metadata_state_clear(&destination);
	destination.route_status = static_cast<int>(source.status);
	std::snprintf(
	    destination.route_problem, sizeof(destination.route_problem), "%s",
	    source.problem.c_str());
	std::snprintf(
	    destination.route_note, sizeof(destination.route_note), "%s",
	    source.note.c_str());
	destination.route_required_key_mask = source.required_key_mask;
	destination.route_completing_key_mask_set =
	    source.completing_key_mask_set;
	destination.route_step_count = static_cast<int>(source.steps.size());
	destination.travel_distance = source.travel_distance;
	destination.travel_time_seconds = static_cast<int>(std::floor(
	    source.travel_distance / LEVEL_METADATA_SHIP_SPEED_UNITS_PER_SECOND +
	    0.5));
	for (int step = 0; step < destination.route_step_count; ++step) {
		const auto &semantic = source.steps[step];
		if (!project_step(semantic, destination.route_steps[step])) {
			problem = "shared route step exceeds opened-link capacity";
			return false;
		}
		const auto &shot = semantic.guided_shot;
		if (!destination.launch.step && step >= 2 && shot.point_count > 0 && shot.point_count <= LEVEL_METADATA_LAUNCH_POINTS &&
		    destination.route_steps[step - 1].kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR &&
		    destination.route_steps[step].kind == LEVEL_METADATA_ROUTE_TRIGGER &&
		    destination.route_steps[step].wall_num == shot.wall && destination.route_steps[step].seg == shot.launch.segment &&
		    !std::memcmp(destination.route_steps[step].activation_pos, shot.launch.position, sizeof(shot.launch.position))) {
			destination.launch.step = step;
			std::copy_n(shot.points, shot.point_count, destination.launch.points);
		}
		const auto available = LEVEL_METADATA_MAX_ROUTE_STEPS - destination.landing_departure_count;
		if (semantic.landing_departures.size() > static_cast<std::size_t>(available)) {
			problem = "shared route exceeds alternate landing capacity";
			return false;
		}
		for (const auto &departure : semantic.landing_departures) {
			const int slot = destination.landing_departure_count++;
			destination.landing_departure_step[slot] = step;
			destination.landing_departures[slot] = departure;
		}
	}

	std::memset(&summary, 0, sizeof(summary));
	summary.endpoint_kind = endpoint_kind;
	summary.route_step_count = destination.route_step_count;
	summary.first_pending_step = -1;
	summary.first_pending_path_terminal_segment = -1;
	summary.partial_frontier_segment = source.partial_frontier_segment;
	for (int step = 0; step < destination.route_step_count; ++step) {
		if (source.steps[step].kind ==
		    dxx_route::route_semantic_step_kind::start)
			continue;
		summary.first_pending_step = step;
		summary.first_pending_path_segment_count =
		    static_cast<int>(source.steps[step].path.segments.size());
		summary.first_pending_path_terminal_segment =
		    source.steps[step].path.terminal_segment;
		break;
	}
	if (unexplored) {
		unexplored->component_size = source.unexplored_component_size;
		unexplored->target_seg = source.unexplored_target_segment;
		unexplored->waypoint_seg = source.unexplored_waypoint_segment;
		unexplored->direct_reachable =
		    source.unexplored_direct_reachable ? 1 : 0;
	}
	return true;
}

} // namespace

extern "C" int route_planner_plan_view(
    const level_metadata_scan_view *view,
    int endpoint_kind,
    int target_segment,
    level_metadata_state *state,
    level_metadata_unexplored_route *unexplored,
    route_planner_plan_summary *summary,
    char *problem,
    int problem_capacity)
{
	copy_problem(problem, problem_capacity, "");
	if (!view || !state || !summary) {
		copy_problem(
		    problem, problem_capacity,
		    "shared route planning requires input and output");
		return 0;
	}
	try {
		dxx_route::route_snapshot snapshot;
		std::string detail;
		if (!dxx_route::build_route_snapshot(*view, snapshot, &detail)) {
			copy_problem(problem, problem_capacity, detail.c_str());
			return 0;
		}
		dxx_route::route_query query;
		query.start = snapshot.state.start_position;
		query.progression.key_mask = snapshot.state.key_mask;
		query.navigator.radius = view->navigator_radius;
		switch (endpoint_kind) {
			case ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL:
				query.endpoint =
				    dxx_route::route_endpoint_kind::end_of_level;
				break;
			case ROUTE_PLANNER_ENDPOINT_UNEXPLORED:
				query.endpoint = dxx_route::route_endpoint_kind::unexplored;
				break;
			case ROUTE_PLANNER_ENDPOINT_SEGMENT:
				query.endpoint = dxx_route::route_endpoint_kind::segment;
				query.target_segment = target_segment;
				break;
			default:
				copy_problem(
				    problem, problem_capacity,
				    "invalid shared route endpoint kind");
				return 0;
		}
		view_visibility_context visibility_context = { view };
		dxx_route::visibility_sample_cache sample_cache;
		dxx_route::route_analysis_budget analysis_budget;
		analysis_budget.work_limit = 2000000;
		analysis_budget.cache_entry_limit = 65536;
		analysis_budget.cancel_user = view->cancel_user;
		analysis_budget.cancelled = view->cancelled;
		dxx_route::route_visibility_query visibility;
		visibility.user = &visibility_context;
		if (view->target_visible_from_segment)
			visibility.target_visible = view_target_visible;
		if (view->target_visible_with_open_wall)
			visibility.target_visible_with_open_wall = view_target_visible_with_open_wall;
		if (view->target_visible_with_open_walls)
			visibility.target_visible_with_open_walls = view_target_visible_with_open_walls;
		if (view->wall_shootable_from_position)
			visibility.wall_shootable = view_wall_shootable;
		if (view->guided_route)
			visibility.guided_route = view_guided_route;
		if (view->guided_route_nearby_interior)
			visibility.guided_route_nearby_interior = view_guided_route_nearby_interior;
		visibility.guided_rounds = view->guided_rounds;
		visibility.normal_player_speed = view->normal_player_speed;
		if (view->loose_key_contact)
			visibility.loose_key_contact = view_loose_key_contact;
		if (view->trigger_contact_poses)
			visibility.trigger_contact_poses = view_trigger_contact_poses;
		if (view->door_shot_aim_from_position)
			visibility.door_shot_aim = view_door_shot_aim;
		if (view->wall_potentially_shootable_from_position)
			visibility.wall_potentially_shootable =
			    view_wall_potentially_shootable;
		if (view->wall_shootable_without_transparency_from_position)
			visibility.wall_shootable_without_transparency =
			    view_wall_shootable_without_transparency;
		if (view->wall_conditionally_shootable_from_position)
			visibility.wall_conditionally_shootable =
			    view_wall_conditionally_shootable;
		if (view->wall_first_shot_blocker_from_position)
			visibility.wall_first_shot_blocker =
			    view_wall_first_shot_blocker;
		if (view->wall_shot_incidence_cosine)
			visibility.wall_shot_incidence_cosine =
			    view_wall_shot_incidence_cosine;
		visibility.progress_user = view->progress_user;
		visibility.progress = view->progress;
		visibility.sample_cache = &sample_cache;
		visibility.analysis_budget = &analysis_budget;
		visibility.native_recovery_view = view;
		auto result = dxx_route::plan_route(snapshot, query, visibility);
		// These retries can replace a partial plan only with a complete exit.
		// Keep the already computed prefix when all exit rooms are out of reach.
		const bool skip_exit_retries = result.status != dxx_route::route_plan_status::ok &&
		                               !analysis_budget.exhausted && !analysis_budget.was_cancelled &&
		                               (view->passage_crossing || view->route_recovery_collision_budget) &&
		                               dxx_route::exit_rooms_outside_key_graph(snapshot, query, visibility);
		bool recovered_with_linked_door = false;
		if (!skip_exit_retries && endpoint_kind == ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL &&
		    result.status != dxx_route::route_plan_status::ok &&
		    !analysis_budget.was_cancelled && plan_unresolved_trigger_count(result) > 0 &&
		    view->route_recovery_collision_budget &&
		    visibility.wall_conditionally_shootable && visibility.wall_first_shot_blocker) {
			/* Preserve the ordinary result and its work limits. A failed recovery
			 * keeps the original prefix rather than the speculative alternate */
			dxx_route::route_native_recovery_budget native_budget(view);
			if (native_budget.active()) {
				dxx_route::visibility_sample_cache linked_samples;
				dxx_route::route_analysis_budget linked_budget;
				linked_budget.work_limit = analysis_budget.work_limit;
				linked_budget.cache_entry_limit = analysis_budget.cache_entry_limit;
				linked_budget.cancel_user = analysis_budget.cancel_user;
				linked_budget.cancelled = analysis_budget.cancelled;
				auto linked_visibility = visibility;
				linked_visibility.analysis_budget = &linked_budget;
				linked_visibility.sample_cache = &linked_samples;
				linked_visibility.native_recovery_view = nullptr;
				linked_visibility.allow_linked_door_shots = true;
				auto recovered = dxx_route::plan_route(snapshot, query, linked_visibility);
				const bool native_complete = native_budget.finish();
				analysis_budget.was_cancelled = linked_budget.was_cancelled;
				if (native_complete && !linked_budget.was_cancelled &&
				    recovered.status == dxx_route::route_plan_status::ok) {
					result = std::move(recovered);
					analysis_budget.exhausted = false;
					recovered_with_linked_door = true;
				}
			}
		}
		if (!recovered_with_linked_door &&
		    endpoint_kind == ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL &&
		    result.status == dxx_route::route_plan_status::ok &&
		    !analysis_budget.exhausted && !analysis_budget.was_cancelled &&
		    plan_uses_transparent_shot(result) &&
		    visibility.wall_shootable_without_transparency) {
			const int preceding_keys = keys_before_transparent_shot(result);
			if (preceding_keys) {
				// An optional opaque-shot alternative shares the remaining work limit
				// Exhausting that search does not invalidate the completed main route
				auto strict_budget = analysis_budget;
				auto strict_visibility = visibility;
				strict_visibility.native_recovery_view = nullptr;
				strict_visibility.analysis_budget = &strict_budget;
				strict_visibility.sample_cache_namespace++;
				strict_visibility.wall_shootable =
				    visibility.wall_shootable_without_transparency;
				strict_visibility.wall_potentially_shootable = nullptr;
				auto strict = dxx_route::plan_route(
				    snapshot, query, strict_visibility, false);
				analysis_budget.work_used = strict_budget.work_used;
				analysis_budget.was_cancelled = strict_budget.was_cancelled;
				const int result_keys = plan_key_mask(result);
				const int strict_keys = plan_key_mask(strict);
				const int bypassable_keys =
				    preceding_keys & strict_keys;
				if (!strict_budget.exhausted && !strict_budget.was_cancelled &&
				    strict.status == dxx_route::route_plan_status::ok &&
				    !plan_uses_transparent_shot(strict) && bypassable_keys &&
				    (strict_keys & result_keys) == result_keys &&
				    !plans_have_same_objective_sequence(strict, result) &&
				    plan_unresolved_trigger_count(strict) <=
				        plan_unresolved_trigger_count(result)) {
					annotate_bypassable_keys(strict, bypassable_keys);
					result = strict;
				}
			}
		}
		if (!skip_exit_retries && endpoint_kind == ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL && result.status != dxx_route::route_plan_status::ok &&
		    !analysis_budget.was_cancelled && !analysis_budget.exhausted && query.navigator.radius > 0 && view->passage_crossing) {
			auto remaining = analysis_budget;
			auto recovery = visibility;
			recovery.analysis_budget = &remaining;
			auto candidate = dxx_route::recover_full_radius_passage(snapshot, query, recovery);
			analysis_budget.work_used = remaining.work_used;
			analysis_budget.was_cancelled = remaining.was_cancelled;
			if (!remaining.exhausted && !remaining.was_cancelled && candidate.status == dxx_route::route_plan_status::ok)
				result = std::move(candidate);
		}
		if (analysis_budget.was_cancelled ||
		    (analysis_budget.exhausted &&
		     (endpoint_kind != ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL ||
		      result.status != dxx_route::route_plan_status::ok))) {
			if (!analysis_budget.was_cancelled && analysis_budget.exhausted && result.steps.size() > 1 &&
			    project_plan(
			        result, endpoint_kind, *state, unexplored, *summary,
			        detail)) {
				state->route_status = LEVEL_METADATA_ROUTE_PARTIAL;
				copy_problem(
				    state->route_problem,
				    static_cast<int>(sizeof(state->route_problem)),
				    "shared route planning reached its work budget");
				return 1;
			}
			copy_problem(
			    problem, problem_capacity,
			    analysis_budget.was_cancelled
			        ? "shared route planning cancelled"
			        : "shared route planning exceeded its work budget");
			return 0;
		}
		if (!project_plan(
		        result, endpoint_kind, *state, unexplored, *summary,
		        detail)) {
			copy_problem(problem, problem_capacity, detail.c_str());
			return 0;
		}
		if (endpoint_kind == ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL &&
		    result.status == dxx_route::route_plan_status::ok)
			state->unnecessary_key_mask =
			    snapshot_present_key_mask(snapshot) & ~plan_key_mask(result);
		return 1;
	} catch (const std::exception &error) {
		copy_problem(problem, problem_capacity, error.what());
	} catch (...) {
		copy_problem(
		    problem, problem_capacity, "shared route planning failed");
	}
	return 0;
}

extern "C" double route_planner_missile_return_distance(const level_metadata_scan_view *view, int pickup, int firing_room)
{
	using namespace dxx_route;
	if (!view || firing_room < 0 || firing_room >= view->num_segments || pickup < 0)
		return -1;
	try {
		route_snapshot snapshot;
		if (!build_route_snapshot(*view, snapshot) || pickup >= static_cast<int>(snapshot.state.objects.size()))
			return -1;
		const auto &item = snapshot.state.objects[pickup];
		if (item.kind != route_object_kind::powerup || item.should_be_dead || !item.position.valid ||
		    !valid_segment(snapshot, item.segment))
			return -1;
		route_query query;
		query.navigator.radius = view->navigator_radius;
		query.navigator.traverses_open_locked_doors = true;
		query.progression.key_mask = snapshot.state.key_mask;
		query.progression.can_destroy_blastable_walls = false;
		auto start = initial_route_progress_state(snapshot, query);
		start.current_segment = item.segment;
		start.current_position = item.position;
		const auto route = search_routes(snapshot, query, start, false);
		return route.problem.empty() && route.nodes[firing_room].reachable ? route.nodes[firing_room].distance : -1;
	} catch (...) {
		return -1;
	}
}

extern "C" int route_planner_reactor_supply_access(const level_metadata_scan_view *view, double *physical,
                                                   double *manual_doors, int capacity, int door_to_room)
{
	using namespace dxx_route;
	if (!view || !physical || !manual_doors || view->num_segments <= 0 || view->num_segments > capacity)
		return -1;
	try {
		route_snapshot snapshot;
		if (!build_route_snapshot(*view, snapshot))
			return -1;
		const auto targets = discover_route_targets(snapshot);
		if (!targets.reactor_found || targets.required_key_mask || !targets.bosses.empty() ||
		    targets.exits.empty() || !valid_segment(snapshot, targets.reactor.segment) ||
		    std::any_of(snapshot.state.required_objectives.begin(), snapshot.state.required_objectives.end(),
		                [&](int owner) { return owner != targets.reactor.object; }))
			return -1;
		route_query query;
		query.start = snapshot.state.start_position;
		query.progression.key_mask = snapshot.state.key_mask;
		query.navigator.radius = view->navigator_radius;
		query.navigator.traverses_open_locked_doors = true;
		query.progression.can_destroy_blastable_walls = false;
		const auto reachable = search_routes(snapshot, query, false);
		query.navigator.opens_hidden_doors_by_contact = true;
		const auto doors = search_routes(snapshot, query, false);
		if (!reachable.problem.empty() || !doors.problem.empty() || doors.nodes[targets.reactor.segment].reachable ||
		    std::none_of(targets.exits.begin(), targets.exits.end(), [&](const auto &exit) {
			    return valid_segment(snapshot, exit.segment) && doors.nodes[exit.segment].reachable;
		    }))
			return -1;
		if (door_to_room >= 0) {
			if (!valid_segment(snapshot, door_to_room) || reachable.nodes[door_to_room].reachable)
				return -1;
			const auto path = build_route_path(doors, door_to_room);
			for (std::size_t i = 0; path.reached && i < path.sides.size(); ++i) {
				const int from = path.segments[i], to = path.segments[i + 1], side = path.sides[i];
				if (reachable.nodes[to].reachable)
					continue;
				if (!reachable.nodes[from].reachable || side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
					return -1;
				return snapshot.topology.segments[from].sides[side].wall;
			}
			return -1;
		}
		for (int i = 0; i < view->num_segments; ++i) {
			physical[i] = reachable.nodes[i].reachable ? reachable.nodes[i].distance : -1;
			manual_doors[i] = doors.nodes[i].reachable ? doors.nodes[i].distance : -1;
		}
		return targets.reactor.object;
	} catch (...) {
		return -1;
	}
}

extern "C" int route_planner_countdown_exit(const level_metadata_scan_view *view, level_metadata_route_step *step)
{
	using namespace dxx_route;
	if (!view || !step || !view->initial_control_center_destroyed)
		return 0;
	try {
		route_snapshot snapshot;
		if (!build_route_snapshot(*view, snapshot))
			return 0;
		route_query query;
		query.start = snapshot.state.start_position;
		query.progression.key_mask = snapshot.state.key_mask;
		query.progression.can_destroy_blastable_walls = false;
		query.navigator.radius = view->navigator_radius;
		query.navigator.traverses_open_locked_doors = true;
		const auto physical = search_routes(snapshot, query, false);
		query.navigator.opens_hidden_doors_by_contact = true;
		const auto doors = search_routes(snapshot, query, false);
		if (!physical.problem.empty() || !doors.problem.empty())
			return 0;
		const auto targets = discover_route_targets(snapshot);
		const route_target *best = nullptr;
		double nearest = 0;
		for (const auto &exit : targets.exits) {
			const auto &face = snapshot.topology.segments[exit.segment].sides[exit.side];
			const auto &state = snapshot.state.segments[exit.segment].sides[exit.side];
			if (!state.exit_trigger || !state.control_center_link || !valid_wall(snapshot, face.wall) ||
			    !doors.nodes[exit.segment].reachable)
				continue;
			const auto &wall = snapshot.state.walls[face.wall];
			const int trigger = wall.trigger;
			if (trigger < 0 || trigger >= static_cast<int>(snapshot.topology.triggers.size()) ||
			    snapshot.state.triggers[trigger].disabled ||
			    !snapshot.topology.triggers[trigger].has_action(route_trigger_kind::exit))
				continue;
			if (!state.flyable && !wall.opened &&
			    (wall.kind != route_wall_kind::door || wall.locked || wall.key != route_key_requirement::none))
				continue;
			const double distance = doors.nodes[exit.segment].distance;
			if (!best || distance < nearest) {
				best = &exit;
				nearest = distance;
			}
		}
		if (!best)
			return 0;
		const bool direct = physical.nodes[best->segment].reachable;
		const auto path = build_route_path(direct ? physical : doors, best->segment);
		if (!path.reached)
			return 0;
		route_semantic_step next;
		if (!direct) {
			for (std::size_t i = 0; i < path.sides.size(); ++i) {
				const int from = path.segments[i], to = path.segments[i + 1], side = path.sides[i];
				if (physical.nodes[to].reachable)
					continue;
				const int wall = snapshot.topology.segments[from].sides[side].wall;
				if (!physical.nodes[from].reachable || !valid_wall(snapshot, wall))
					return 0;
				const auto &door = snapshot.state.walls[wall];
				if (door.kind != route_wall_kind::door || !door.hidden || door.locked ||
				    door.key != route_key_requirement::none)
					return 0;
				next.kind = route_semantic_step_kind::hidden_door;
				next.activation = route_activation_kind::open_hidden_door;
				next.label = "Open hidden door to the exit";
				next.segment = from;
				next.side = side;
				next.wall = wall;
				next.path = build_route_path(physical, from);
				next.aim_position = next.label_position = snapshot.topology.walls[wall].target;
				next.opened_links.push_back({ from, side, wall });
				return next.path.reached && project_step(next, *step);
			}
			return 0;
		}
		const auto &face = snapshot.topology.segments[best->segment].sides[best->side];
		next.kind = route_semantic_step_kind::exit;
		next.activation = route_activation_kind::enter_exit;
		next.segment = best->segment;
		next.side = best->side;
		next.wall = face.wall;
		next.trigger = snapshot.state.walls[face.wall].trigger;
		next.trigger_raw_type = snapshot.topology.triggers[next.trigger].raw_type;
		next.path = path;
		next.activation_position = exit_activation_position(snapshot, *best);
		next.aim_position = next.label_position = face.center;
		next.label = "Exit";
		return project_step(next, *step);
	} catch (...) {
		return 0;
	}
}

static bool select_phoenix_supply(const level_metadata_scan_view &view, const dxx_route::route_snapshot &snapshot,
                                  const dxx_route::route_search_result &physical, dxx_route::route_semantic_step &next)
{
	using namespace dxx_route;
	const int wanted = view.phoenix_needs_energy ? view.energy_powerup_id : view.phoenix_powerup_id;
	int pickup = -1;
	const auto &objects = snapshot.state.objects;
	for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
		const auto &item = objects[i];
		if (item.kind == route_object_kind::powerup && item.id == wanted &&
		    !item.should_be_dead && item.position.valid && valid_segment(snapshot, item.segment) &&
		    physical.nodes[item.segment].reachable &&
		    (pickup < 0 || physical.nodes[item.segment].distance < physical.nodes[objects[pickup].segment].distance))
			pickup = i;
	}
	if (pickup < 0)
		return false;
	const auto &item = objects[pickup];
	next = {};
	next.kind = route_semantic_step_kind::powerup;
	next.activation = route_activation_kind::pickup_powerup;
	next.label = view.phoenix_needs_energy ? "Collect energy for the Phoenix cannon" : "Collect the Phoenix cannon";
	next.segment = item.segment;
	next.key_carrier_object = pickup;
	next.activation_position = next.aim_position = next.label_position = item.position;
	return true;
}

extern "C" int route_planner_phoenix_exit_continuation(const level_metadata_scan_view *view, level_metadata_route_step *step)
{
	using namespace dxx_route;
	if (!view || !step || !view->phoenix_door_guidance)
		return 0;
	try {
		route_snapshot snapshot;
		if (!build_route_snapshot(*view, snapshot) || snapshot.state.independent_objectives ||
		    snapshot.state.control_center_destroyed)
			return 0;
		const auto targets = discover_route_targets(snapshot);
		if (!isolated_classic_boss(snapshot, targets, view->boss_replaces_reactor))
			return 0;
		route_query query;
		query.start = snapshot.state.start_position;
		query.progression.key_mask = snapshot.state.key_mask;
		query.navigator.radius = view->navigator_radius;
		query.navigator.traverses_open_locked_doors = true;
		query.navigator.opens_hidden_doors_by_contact = true;
		const auto progress = initial_route_progress_state(snapshot, query);
		const auto physical = search_routes(snapshot, query, progress, false);
		if (!physical.problem.empty())
			return 0;
		for (const auto &exit : targets.exits) {
			if (!valid_segment(snapshot, exit.segment) || exit.side < 0 || exit.side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const int terminal = snapshot.topology.segments[exit.segment].sides[exit.side].wall;
			if (!valid_wall(snapshot, terminal))
				continue;
			const auto &wall = snapshot.state.walls[terminal];
			if (wall.kind != route_wall_kind::door || wall.locked || wall.key != route_key_requirement::none ||
			    !valid_trigger(snapshot, wall.trigger) || snapshot.state.triggers[wall.trigger].disabled ||
			    !snapshot.topology.triggers[wall.trigger].has_action(route_trigger_kind::exit))
				continue;
			for (int near_wall = 0; near_wall < static_cast<int>(snapshot.state.walls.size()); ++near_wall) {
				const auto &locked = snapshot.state.walls[near_wall];
				if (!locked.locked || locked.kind != route_wall_kind::door)
					continue;
				const auto &gate = snapshot.topology.walls[near_wall];
				if (!valid_segment(snapshot, gate.segment) || gate.side < 0 || gate.side >= LEVEL_METADATA_MAX_SIDES)
					continue;
				const auto &face = snapshot.topology.segments[gate.segment].sides[gate.side];
				if (!valid_segment(snapshot, face.child) || face.reverse_side < 0 || face.reverse_side >= LEVEL_METADATA_MAX_SIDES)
					continue;
				const int far_wall = snapshot.topology.segments[face.child].sides[face.reverse_side].wall;
				if (!valid_wall(snapshot, far_wall) || snapshot.state.walls[far_wall].kind != route_wall_kind::door ||
				    snapshot.state.walls[far_wall].locked || snapshot.state.walls[far_wall].key != route_key_requirement::none)
					continue;
				const bool direct = physical.nodes[exit.segment].reachable;
				if (!physical.nodes[direct ? face.child : gate.segment].reachable)
					continue;
				// Prove the suffix from the inside of this particular door, without granting any switch or key.
				auto inside = progress;
				inside.current_segment = face.child;
				inside.current_position = snapshot.topology.segments[face.child].center;
				auto inner_query = query;
				inner_query.start = inside.current_position;
				const auto suffix = search_routes(snapshot, inner_query, inside, false);
				const auto escape = build_route_path(suffix, exit.segment);
				if (!escape.reached || std::find(escape.segments.begin(), escape.segments.end(), gate.segment) != escape.segments.end() ||
				    std::find(escape.sides.begin(), escape.sides.end(), -1) != escape.sides.end())
					continue;
				route_semantic_step next;
				if (direct) {
					next.kind = route_semantic_step_kind::exit;
					next.activation = route_activation_kind::enter_exit;
					next.label = "Exit";
					next.segment = exit.segment;
					next.side = exit.side;
					next.wall = terminal;
					next.trigger = wall.trigger;
					next.trigger_raw_type = snapshot.topology.triggers[wall.trigger].raw_type;
					next.aim_position = next.label_position = exit_activation_position(snapshot, exit);
				} else {
					route_position stance, aim;
					const int shot = view->phoenix_door_guidance(view->user, far_wall, gate.segment,
					                                             stance.value.data(), aim.value.data());
					if (!shot)
						continue;
					stance.valid = aim.valid = true;
					next.kind = route_semantic_step_kind::hidden_door;
					next.activation = route_activation_kind::open_hidden_door;
					next.segment = gate.segment;
					next.wall = far_wall;
					next.requires_phoenix = true;
					next.wait_for_phoenix_reflector = shot == 2;
					next.label = next.wait_for_phoenix_reflector ? "Wait for the reflecting door to close" : "Fire the Phoenix through the grate";
					next.activation_position = stance;
					next.aim_position = next.label_position = aim;
					next.opened_links = { { face.child, face.reverse_side, far_wall }, { gate.segment, gate.side, near_wall } };
					if ((!view->phoenix_equipped || view->phoenix_needs_energy) &&
					    !select_phoenix_supply(*view, snapshot, physical, next))
						continue;
				}
				next.path = build_route_path(physical, next.segment);
				if (next.path.reached && std::find(next.path.sides.begin(), next.path.sides.end(), -1) == next.path.sides.end())
					return project_step(next, *step);
			}
		}
	} catch (...) {
		return 0;
	}
	return 0;
}

extern "C" int route_planner_phoenix_key_continuation(const level_metadata_scan_view *view, level_metadata_route_step *step)
{
	using namespace dxx_route;
	if (!view || !step || !view->phoenix_door_aim || !view->initial_key_mask ||
	    view->initial_key_mask == 7 || view->initial_control_center_destroyed)
		return 0;
	try {
		route_snapshot snapshot;
		if (!build_route_snapshot(*view, snapshot))
			return 0;
		route_query query;
		query.start = snapshot.state.start_position;
		query.progression.key_mask = snapshot.state.key_mask;
		query.navigator.radius = view->navigator_radius;
		query.navigator.traverses_open_locked_doors = true;
		query.navigator.opens_hidden_doors_by_contact = true;
		const auto progress = initial_route_progress_state(snapshot, query);
		const auto inventory = discover_route_targets(snapshot);
		const auto physical = search_routes(snapshot, query, progress, false);
		if (!physical.problem.empty())
			return 0;
		for (unsigned key = 0; key < inventory.keys.size(); ++key) {
			if (progress.key_mask & (1 << key))
				continue;
			for (const auto &target : inventory.keys[key]) {
				if (target.contained || !target.position.valid || !valid_segment(snapshot, target.segment))
					continue;
				for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
					const auto &face = snapshot.topology.segments[target.segment].sides[side];
					if (!valid_wall(snapshot, face.wall) || !valid_segment(snapshot, face.child) ||
					    face.reverse_side < 0 || face.reverse_side >= LEVEL_METADATA_MAX_SIDES ||
					    !physical.nodes[face.child].reachable)
						continue;
					const int locked = snapshot.topology.segments[face.child].sides[face.reverse_side].wall;
					if (!valid_wall(snapshot, locked) || progress.wall_kinds[locked] != route_wall_kind::door ||
					    progress.wall_kinds[face.wall] != route_wall_kind::door || !progress.wall_locked[locked] ||
					    progress.wall_locked[face.wall] || snapshot.state.walls[face.wall].key != route_key_requirement::none)
						continue;
					route_semantic_step next;
					const bool opening = view->wall_is_opening && view->wall_is_opening(view->user, face.wall);
					if (opening || (physical.nodes[target.segment].reachable &&
					                snapshot.state.segments[face.child].sides[face.reverse_side].flyable)) {
						next.kind = route_semantic_step_kind::key;
						next.activation = route_activation_kind::pickup_key;
						next.key = target.key;
						next.label = std::string(dependency_key_name(key)) + " key";
						next.segment = target.segment;
						next.activation_position = next.label_position = next.aim_position = target.position;
						next.path = build_route_path(physical, target.segment);
						if (!next.path.reached) {
							if (!opening || snapshot.state.start_segment != face.child)
								continue;
							next.path.segments = { face.child, target.segment };
							next.path.terminal_segment = target.segment;
						}
						return project_step(next, *step);
					}
					if (physical.nodes[target.segment].reachable)
						continue;
					route_position stance, aim;
					if (!view->phoenix_door_aim(view->user, face.wall, face.child,
					                            stance.value.data(), aim.value.data()))
						continue;
					stance.valid = aim.valid = true;
					next.kind = route_semantic_step_kind::hidden_door;
					next.activation = route_activation_kind::open_hidden_door;
					next.segment = face.child;
					next.wall = face.wall;
					next.requires_phoenix = true;
					next.label = "Fire the Phoenix through the grate";
					next.activation_position = stance;
					next.aim_position = next.label_position = aim;
					next.opened_links = { { target.segment, side, face.wall }, { face.child, face.reverse_side, locked } };
					if ((!view->phoenix_equipped || view->phoenix_needs_energy) &&
					    !select_phoenix_supply(*view, snapshot, physical, next))
						continue;
					next.path = build_route_path(physical, next.segment);
					if (!next.path.reached)
						continue;
					for (size_t i = 0; i + 1 < next.path.segments.size(); ++i) {
						const int room = next.path.segments[i], door_side = next.path.sides[i];
						if (door_side < 0 || door_side >= LEVEL_METADATA_MAX_SIDES)
							break;
						const int door = snapshot.topology.segments[room].sides[door_side].wall;
						if (!valid_wall(snapshot, door) || !snapshot.state.walls[door].hidden ||
						    progress.wall_kinds[door] != route_wall_kind::door || progress.wall_locked[door] ||
						    snapshot.state.segments[room].sides[door_side].flyable ||
						    (view->wall_is_opening && view->wall_is_opening(view->user, door)))
							continue;
						next = {};
						next.kind = route_semantic_step_kind::hidden_door;
						next.activation = route_activation_kind::open_hidden_door;
						next.segment = room;
						next.side = door_side;
						next.wall = door;
						next.label = "Open the marked hidden door";
						next.aim_position = next.label_position = snapshot.topology.walls[door].target;
						next.path = build_route_path(physical, room);
						break;
					}
					return project_step(next, *step);
				}
			}
		}
	} catch (...) {
		return 0;
	}
	return 0;
}

extern "C" int route_planner_paid_reactor_continuation(const level_metadata_scan_view *view, level_metadata_route_step *step, int exit_segment, int exit_side)
{
	using namespace dxx_route;
	if (!view || !step || view->initial_key_mask != 7 || view->normal_player_speed <= 0)
		return 0;
	try {
		route_snapshot snapshot;
		if (!build_route_snapshot(*view, snapshot) || snapshot.state.independent_objectives)
			return 0;
		const auto targets = discover_route_targets(snapshot);
		const bool destroyed = view->initial_control_center_destroyed != 0;
		if (!targets.bosses.empty() || (!destroyed && !targets.reactor_found))
			return 0;
		route_query query;
		query.start = snapshot.state.start_position;
		query.progression.key_mask = snapshot.state.key_mask;
		query.navigator.radius = view->navigator_radius;
		query.navigator.traverses_open_locked_doors = true;
		query.navigator.opens_hidden_doors_by_contact = true;
		const auto initial = initial_route_progress_state(snapshot, query);
		const auto ship = search_routes(snapshot, query, initial, false);
		if (!ship.problem.empty() || (!destroyed && (!valid_segment(snapshot, targets.reactor.segment) ||
		                                             !ship.nodes[targets.reactor.segment].reachable)))
			return 0;
		auto after = initial;
		if (!destroyed) {
			route_progress_destroy_control_center(snapshot, after);
			after.current_segment = targets.reactor.segment;
			after.current_position = targets.reactor.position;
		}
		const auto escape = search_routes(snapshot, query, after, false);
		const double allowance = static_cast<double>(view->normal_player_speed) *
		                         view->control_center_countdown_seconds / 65536.0;
		for (const auto &exit : targets.exits) {
			if (exit_segment >= 0 && (exit.segment != exit_segment || exit.side != exit_side))
				continue;
			if (!valid_segment(snapshot, exit.segment) || exit.side < 0 || exit.side >= LEVEL_METADATA_MAX_SIDES)
				continue;
			const int door = snapshot.topology.segments[exit.segment].sides[exit.side].wall;
			if (!valid_wall(snapshot, door))
				continue;
			const int trigger = snapshot.state.walls[door].trigger;
			if (trigger < 0 || trigger >= static_cast<int>(snapshot.topology.triggers.size()) ||
			    !snapshot.topology.triggers[trigger].has_action(route_trigger_kind::exit))
				continue;
			if (!destroyed && ship.nodes[exit.segment].reachable &&
			    !snapshot.state.segments[exit.segment].sides[exit.side].control_center_link)
				continue;
			const auto flight = build_route_path(escape, exit.segment);
			if (!flight.reached || flight.distance >= allowance ||
			    std::find(flight.sides.begin(), flight.sides.end(), -1) != flight.sides.end())
				continue;
			route_semantic_step next;
			if (destroyed) {
				next.kind = route_semantic_step_kind::exit;
				next.activation = route_activation_kind::enter_exit;
				next.label = "Exit";
				next.segment = exit.segment;
				next.side = exit.side;
				next.wall = door;
				next.trigger = trigger;
				next.trigger_raw_type = snapshot.topology.triggers[trigger].raw_type;
				next.aim_position = next.label_position = exit_activation_position(snapshot, exit);
				next.path = flight;
			} else {
				next.kind = route_semantic_step_kind::reactor;
				next.activation = route_activation_kind::destroy_reactor;
				next.label = "Reactor";
				next.segment = targets.reactor.segment;
				next.key_carrier_object = targets.reactor.object;
				next.aim_position = next.label_position = targets.reactor.position;
				next.path = build_route_path(ship, next.segment);
			}
			if (std::find(next.path.sides.begin(), next.path.sides.end(), -1) != next.path.sides.end())
				continue;
			// Hidden doors still need an explicit local action before the ship can use the suffix.
			for (size_t i = 0; i + 1 < next.path.segments.size(); ++i) {
				const int room = next.path.segments[i], side = next.path.sides[i];
				if (side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
					return 0;
				const int wall = snapshot.topology.segments[room].sides[side].wall;
				if (!valid_wall(snapshot, wall) || initial.wall_kinds[wall] != route_wall_kind::door ||
				    !snapshot.state.walls[wall].hidden || initial.wall_locked[wall] ||
				    snapshot.state.segments[room].sides[side].flyable ||
				    (view->wall_is_opening && view->wall_is_opening(view->user, wall)))
					continue;
				next = {};
				next.kind = route_semantic_step_kind::hidden_door;
				next.activation = route_activation_kind::open_hidden_door;
				next.label = "Open the marked hidden door";
				next.segment = room;
				next.side = side;
				next.wall = wall;
				next.aim_position = next.label_position = snapshot.topology.walls[wall].target;
				next.path = build_route_path(ship, room);
				break;
			}
			next.activation_position = next.aim_position;
			return project_step(next, *step);
		}
	} catch (...) {
		return 0;
	}
	return 0;
}

extern "C" int route_planner_segment_physically_reachable_view(
    const level_metadata_scan_view *view, int target_segment)
{
	if (!view || target_segment < 0 || target_segment >= view->num_segments)
		return 0;
	try {
		dxx_route::route_snapshot snapshot;
		if (!dxx_route::build_route_snapshot(*view, snapshot))
			return 0;
		dxx_route::route_query query;
		query.start = snapshot.state.start_position;
		query.progression.key_mask = snapshot.state.key_mask;
		query.progression.can_destroy_blastable_walls = false;
		query.navigator.radius = view->navigator_radius;
		const auto reached = dxx_route::search_routes(snapshot, query, false);
		return reached.problem.empty() && reached.nodes[target_segment].reachable;
	} catch (...) {
		return 0;
	}
}

extern "C" int route_planner_segment_reachable_view(
    const level_metadata_scan_view *view,
    int target_segment)
{
	if (!view)
		return 0;
	try {
		dxx_route::route_snapshot snapshot;
		std::string detail;
		if (!dxx_route::build_route_snapshot(*view, snapshot, &detail))
			return 0;
		dxx_route::route_query query;
		query.start = snapshot.state.start_position;
		query.progression.key_mask = snapshot.state.key_mask;
		query.navigator.radius = view->navigator_radius;
		query.endpoint = dxx_route::route_endpoint_kind::segment;
		query.target_segment = target_segment;
		view_visibility_context visibility_context = { view };
		dxx_route::visibility_sample_cache sample_cache;
		dxx_route::route_analysis_budget analysis_budget;
		analysis_budget.work_limit = 2000000;
		analysis_budget.cache_entry_limit = 65536;
		analysis_budget.cancel_user = view->cancel_user;
		analysis_budget.cancelled = view->cancelled;
		dxx_route::route_visibility_query visibility;
		visibility.user = &visibility_context;
		if (view->target_visible_from_segment)
			visibility.target_visible = view_target_visible;
		if (view->wall_shootable_from_position)
			visibility.wall_shootable = view_wall_shootable;
		if (view->wall_potentially_shootable_from_position)
			visibility.wall_potentially_shootable =
			    view_wall_potentially_shootable;
		if (view->wall_shootable_without_transparency_from_position)
			visibility.wall_shootable_without_transparency =
			    view_wall_shootable_without_transparency;
		if (view->wall_conditionally_shootable_from_position)
			visibility.wall_conditionally_shootable =
			    view_wall_conditionally_shootable;
		if (view->wall_first_shot_blocker_from_position)
			visibility.wall_first_shot_blocker =
			    view_wall_first_shot_blocker;
		if (view->wall_shot_incidence_cosine)
			visibility.wall_shot_incidence_cosine =
			    view_wall_shot_incidence_cosine;
		visibility.progress_user = view->progress_user;
		visibility.progress = view->progress;
		visibility.sample_cache = &sample_cache;
		visibility.analysis_budget = &analysis_budget;
		const auto result = dxx_route::plan_route(snapshot, query, visibility);
		return !analysis_budget.exhausted && !analysis_budget.was_cancelled &&
		       result.status == dxx_route::route_plan_status::ok;
	} catch (...) {
		return 0;
	}
}
