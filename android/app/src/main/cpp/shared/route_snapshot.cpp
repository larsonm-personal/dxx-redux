#include "route_snapshot.h"
#include "route_edge.h"
#include "guidebot_route_certifier.h"
#include "route_snapshot_c.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <exception>
#include <sstream>
#include <utility>

namespace dxx_route
{
namespace
{

class stable_hasher
{
  public:
	void add_bool(bool value)
	{
		add_byte(value ? 1u : 0u);
	}

	void add_entry(bool hard_blocked, unsigned int rule)
	{
		// Preserve the original byte for views with ordinary movement rules.
		add_byte(static_cast<unsigned char>((rule << 1) | (hard_blocked ? 1 : 0)));
	}

	void add_int(int value)
	{
		const std::uint32_t bits = static_cast<std::uint32_t>(value);
		for (unsigned shift = 0; shift < 32; shift += 8)
			add_byte(static_cast<unsigned char>(bits >> shift));
	}

	std::uint64_t value() const
	{
		return m_value;
	}

  private:
	void add_byte(unsigned char value)
	{
		m_value ^= value;
		m_value *= 1099511628211ull;
	}

	std::uint64_t m_value = 14695981039346656037ull;
};

void hash_position(stable_hasher &hasher, const route_position &position)
{
	hasher.add_bool(position.valid);
	for (const int coordinate : position.value)
		hasher.add_int(coordinate);
}

route_position read_position(int (*callback)(void *, int, int[3]),
                             void *user, int index)
{
	route_position result;
	int value[3] = {};
	if (callback && callback(user, index, value)) {
		result.valid = true;
		result.value = { { value[0], value[1], value[2] } };
	}
	return result;
}

route_position read_segment_vertex(const level_metadata_scan_view &view,
                                   int segment, int vertex)
{
	route_position result;
	int value[3] = {};
	if (view.segment_vertex &&
	    view.segment_vertex(view.user, segment, vertex, value)) {
		result.valid = true;
		result.value = { { value[0], value[1], value[2] } };
	}
	return result;
}

route_position read_start_position(const level_metadata_scan_view &view)
{
	route_position result;
	int value[3] = {};
	if (view.start_position && view.start_position(view.user, value)) {
		result.valid = true;
		result.value = { { value[0], value[1], value[2] } };
	}
	return result;
}

route_trigger_kind normalize_trigger_kind(
    const level_metadata_scan_view &view, int raw_type)
{
	if (raw_type == view.trigger_type_open_door)
		return route_trigger_kind::open_door;
	if (raw_type == view.trigger_type_close_door)
		return route_trigger_kind::close_door;
	if (raw_type == view.trigger_type_toggle_door)
		return route_trigger_kind::toggle_door;
	if (raw_type == view.trigger_type_exit)
		return route_trigger_kind::exit;
	if (raw_type == view.trigger_type_secret_exit)
		return route_trigger_kind::secret_exit;
	if (raw_type == view.trigger_type_illusion_off)
		return route_trigger_kind::illusion_off;
	if (raw_type == view.trigger_type_illusion_on)
		return route_trigger_kind::illusion_on;
	if (raw_type == view.trigger_type_unlock_door)
		return route_trigger_kind::unlock_door;
	if (raw_type == view.trigger_type_lock_door)
		return route_trigger_kind::lock_door;
	if (raw_type == view.trigger_type_open_wall)
		return route_trigger_kind::open_wall;
	if (raw_type == view.trigger_type_close_wall)
		return route_trigger_kind::close_wall;
	if (raw_type == view.trigger_type_illusory_wall)
		return route_trigger_kind::illusory_wall;
	return route_trigger_kind::other;
}

template <typename Visitor>
void visit_removal_openings(const level_metadata_scan_view &view, Visitor visitor)
{
	if (!view.visit_object_removal_openings)
		return;
	auto receive = [&](int owner, int wall, int raw_type) {
		visitor(owner, wall, normalize_trigger_kind(view, raw_type));
	};
	view.visit_object_removal_openings(view.user, [](void *context, int owner, int wall, int raw_type) { (*static_cast<decltype(receive) *>(context))(owner, wall, raw_type); }, &receive);
}

template <typename Visitor>
void visit_counted_openings(const level_metadata_scan_view &view, Visitor visitor)
{
	if (!view.visit_counted_gate_openings)
		return;
	view.visit_counted_gate_openings(view.user, [](void *context, int master, int opening, int timed_master, const int *owners, int count) { (*static_cast<Visitor *>(context))(master, opening, timed_master, owners, count); }, &visitor);
}

void hash_counted_opening(stable_hasher &hasher, int master, int opening, int timed_master, const int *owners, int count)
{
	hasher.add_int(master);
	hasher.add_int(opening);
	hasher.add_int(timed_master);
	hasher.add_int(count);
	for (int i = 0; i < count; ++i)
		hasher.add_int(owners[i]);
}

route_wall_kind normalize_wall_kind(const level_metadata_scan_view &view,
                                    int raw_type)
{
	if (raw_type < 0)
		return route_wall_kind::none;
	if (raw_type == view.wall_type_blastable)
		return route_wall_kind::blastable;
	if (raw_type == view.wall_type_door)
		return route_wall_kind::door;
	if (raw_type == view.wall_type_illusion)
		return route_wall_kind::illusion;
	if (raw_type == view.wall_type_open)
		return route_wall_kind::open;
	if (raw_type == view.wall_type_closed)
		return route_wall_kind::closed;
	if (raw_type == view.wall_type_overlay)
		return route_wall_kind::overlay;
	return route_wall_kind::other;
}

route_key_requirement normalize_wall_key(const level_metadata_scan_view &view,
                                         int raw_key)
{
	if (raw_key == 0 || raw_key == view.wall_key_none)
		return route_key_requirement::none;
	if (raw_key == view.wall_key_blue)
		return route_key_requirement::blue;
	if (raw_key == view.wall_key_red)
		return route_key_requirement::red;
	if (raw_key == view.wall_key_gold)
		return route_key_requirement::gold;
	return route_key_requirement::unknown;
}

route_object_kind normalize_object_kind(const level_metadata_scan_view &view,
                                        int raw_type)
{
	if (raw_type == view.obj_type_robot)
		return route_object_kind::robot;
	if (raw_type == view.obj_type_powerup)
		return route_object_kind::powerup;
	if (raw_type == view.obj_type_control_center)
		return route_object_kind::control_center;
	return route_object_kind::other;
}

route_key_requirement normalize_powerup_key(const level_metadata_scan_view &view,
                                            int raw_id)
{
	if (raw_id == view.powerup_key_blue)
		return route_key_requirement::blue;
	if (raw_id == view.powerup_key_red)
		return route_key_requirement::red;
	if (raw_id == view.powerup_key_gold)
		return route_key_requirement::gold;
	return route_key_requirement::none;
}

std::uint64_t hash_topology(const route_topology &topology)
{
	stable_hasher hasher;
	hasher.add_int(1);
	hasher.add_int(static_cast<int>(topology.segments.size()));
	hasher.add_int(static_cast<int>(topology.walls.size()));
	hasher.add_int(static_cast<int>(topology.triggers.size()));
	for (const auto &segment : topology.segments) {
		hash_position(hasher, segment.center);
		hasher.add_bool(segment.control_center);
		for (const auto &vertex : segment.vertices)
			hash_position(hasher, vertex);
		for (const auto transit_exit_mask : segment.transit_exit_masks)
			hasher.add_int(transit_exit_mask);
		for (const auto &side : segment.sides) {
			hasher.add_int(side.child);
			hasher.add_int(side.reverse_side);
			hasher.add_int(side.wall);
			hasher.add_int(side.clearance_radius);
			hash_position(hasher, side.center);
			hasher.add_int(static_cast<int>(side.opener_walls.size()));
			for (const int opener_wall : side.opener_walls)
				hasher.add_int(opener_wall);
		}
	}
	for (const auto &wall : topology.walls) {
		hasher.add_int(wall.segment);
		hasher.add_int(wall.side);
		hash_position(hasher, wall.target);
		hasher.add_bool(wall.shootable_trigger);
	}
	for (const auto &trigger : topology.triggers) {
		if (!trigger.master_navigation_children.empty()) {
			hasher.add_int(-31);
			hasher.add_int(static_cast<int>(trigger.master_navigation_children.size()));
			for (int child : trigger.master_navigation_children) hasher.add_int(child);
		}
		hasher.add_int(trigger.raw_type);
		hasher.add_int(static_cast<int>(trigger.actions.size()));
		for (const auto action : trigger.actions)
			hasher.add_int(static_cast<int>(action));
		hasher.add_bool(trigger.one_shot);
		hasher.add_int(static_cast<int>(trigger.links.size()));
		for (const auto &link : trigger.links) {
			hasher.add_int(link.segment);
			hasher.add_int(link.side);
		}
	}
	hasher.add_bool(topology.has_switch_reveal_pattern);
	return hasher.value();
}

route_state_fingerprints fingerprint_state(const route_state &state)
{
	route_state_fingerprints result;
	stable_hasher start;
	start.add_int(state.start_segment);
	hash_position(start, state.start_position);
	result.start = start.value();

	stable_hasher progression;
	progression.add_int(state.key_mask);
	progression.add_bool(state.control_center_destroyed);
	result.progression = progression.value();

	stable_hasher navigation;
	navigation.add_int(static_cast<int>(state.segments.size()));
	navigation.add_int(static_cast<int>(state.walls.size()));
	for (const auto &segment : state.segments) {
		for (const auto &side : segment.sides) {
			navigation.add_bool(side.flyable);
			navigation.add_entry(side.hard_blocked, side.entry_rule);
			navigation.add_bool(side.control_center_link);
			navigation.add_bool(side.exit_trigger);
		}
	}
	for (const auto &wall : state.walls) {
		navigation.add_int(wall.type);
		navigation.add_int(static_cast<int>(wall.kind));
		navigation.add_int(wall.flags);
		navigation.add_int(wall.keys);
		navigation.add_int(static_cast<int>(wall.key));
		navigation.add_int(wall.clip_flags);
		navigation.add_int(wall.trigger);
		navigation.add_bool(wall.locked);
		navigation.add_bool(wall.opened);
		navigation.add_bool(wall.hidden);
		navigation.add_bool(wall.buddy_proof);
		if (wall.contact_destination != -1)
			navigation.add_int(wall.contact_destination);
	}
	result.navigation = navigation.value();

	stable_hasher triggers;
	triggers.add_int(static_cast<int>(state.triggers.size()));
	for (const auto &trigger : state.triggers) {
		triggers.add_int(trigger.flags);
		triggers.add_bool(trigger.disabled);
	}
	result.triggers = triggers.value();

	stable_hasher objects;
	objects.add_int(static_cast<int>(state.objects.size()));
	for (const auto &object : state.objects) {
		objects.add_int(object.segment);
		objects.add_int(object.type);
		objects.add_int(object.id);
		objects.add_int(object.flags);
		objects.add_int(object.contains_type);
		objects.add_int(object.contains_id);
		objects.add_int(object.contains_count);
		objects.add_int(static_cast<int>(object.kind));
		objects.add_int(static_cast<int>(object.key));
		objects.add_int(static_cast<int>(object.contains_key));
		hash_position(objects, object.position);
		objects.add_bool(object.should_be_dead);
		objects.add_bool(object.boss);
		objects.add_bool(object.companion);
		objects.add_bool(object.fleeing);
	}
	for (const auto &opening : state.object_removal_openings) {
		objects.add_int(opening.owner);
		objects.add_int(opening.wall);
		objects.add_int(static_cast<int>(opening.action));
		if (opening.countdown_seconds)
			objects.add_int(opening.countdown_seconds);
	}
	for (const auto &gate : state.counted_gate_openings)
		hash_counted_opening(objects, gate.master, gate.opening, gate.timed_master, gate.owners.data(), static_cast<int>(gate.owners.size()));
	if (state.independent_objectives) {
		objects.add_int(static_cast<int>(state.required_objectives.size()));
		for (int owner : state.required_objectives) objects.add_int(owner);
	}
	result.objects = objects.value();

	stable_hasher automap;
	automap.add_int(static_cast<int>(state.segments.size()));
	for (const auto &segment : state.segments)
		automap.add_bool(segment.explored);
	result.automap = automap.value();
	return result;
}

bool fingerprint_view_domain(
    const level_metadata_scan_view &view, int domain,
    std::uint64_t &result, unsigned int &work_units)
{
	stable_hasher hasher;
	const int object_count =
	    view.object_count ? view.object_count(view.user) : 0;

	work_units = 0;
	if (view.num_segments < 0 || view.num_segments > LEVEL_METADATA_MAX_SEGMENTS ||
	    view.num_walls < 0 || view.num_walls > LEVEL_METADATA_MAX_WALLS ||
	    view.num_triggers < 0 ||
	    view.num_triggers > LEVEL_METADATA_MAX_TRIGGERS ||
	    object_count < 0 || object_count > LEVEL_METADATA_MAX_OBJECTS)
		return false;
	switch (domain) {
		case ROUTE_SNAPSHOT_DOMAIN_START: {
			hasher.add_int(view.start_segment);
			hash_position(hasher, read_start_position(view));
			work_units = 1;
			break;
		}
		case ROUTE_SNAPSHOT_DOMAIN_PROGRESSION:
			hasher.add_int(view.initial_key_mask);
			hasher.add_bool(view.initial_control_center_destroyed != 0);
			work_units = 2;
			break;
		case ROUTE_SNAPSHOT_DOMAIN_NAVIGATION:
			hasher.add_int(view.num_segments);
			hasher.add_int(view.num_walls);
			for (int segment = 0; segment < view.num_segments; ++segment)
				for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
					hasher.add_bool(
					    view.side_is_flyable &&
					    view.side_is_flyable(view.user, segment, side));
					hasher.add_entry(
					    view.side_is_hard_blocked && view.side_is_hard_blocked(view.user, segment, side),
					    view.side_entry_rule ? view.side_entry_rule(view.user, segment, side) : static_cast<int>(LEVEL_METADATA_ENTRY_NORMAL));
					hasher.add_bool(
					    view.side_is_control_center_link &&
					    view.side_is_control_center_link(
					        view.user, segment, side));
					hasher.add_bool(
					    view.side_has_exit_trigger &&
					    view.side_has_exit_trigger(view.user, segment, side));
					work_units++;
				}
			for (int wall = 0; wall < view.num_walls; ++wall) {
				const int type = view.wall_type
				                     ? view.wall_type(view.user, wall)
				                     : -1;
				const int flags = view.wall_flags
				                      ? view.wall_flags(view.user, wall)
				                      : 0;
				const int keys = view.wall_keys
				                     ? view.wall_keys(view.user, wall)
				                     : 0;
				const int clip_flags = view.wall_clip_flags
				                           ? view.wall_clip_flags(view.user, wall)
				                           : 0;
				hasher.add_int(type);
				hasher.add_int(static_cast<int>(normalize_wall_kind(view, type)));
				hasher.add_int(flags);
				hasher.add_int(keys);
				hasher.add_int(static_cast<int>(normalize_wall_key(view, keys)));
				hasher.add_int(clip_flags);
				hasher.add_int(
				    view.wall_trigger ? view.wall_trigger(view.user, wall) : -1);
				hasher.add_bool(
				    view.wall_flag_door_locked != 0 &&
				    (flags & view.wall_flag_door_locked) != 0);
				hasher.add_bool(
				    (view.wall_flag_door_opened != 0 &&
				     (flags & view.wall_flag_door_opened) != 0) ||
				    (view.wall_is_opening &&
				     view.wall_is_opening(view.user, wall)));
				hasher.add_bool(
				    view.wall_clip_hidden != 0 &&
				    (clip_flags & view.wall_clip_hidden) != 0);
				hasher.add_bool(
				    view.wall_flag_buddy_proof != 0 &&
				    (flags & view.wall_flag_buddy_proof) != 0);
				const int destination = view.contact_transport_destination ? view.contact_transport_destination(view.user, wall) : -1;
				if (destination != -1)
					hasher.add_int(destination);
				work_units++;
			}
			break;
		case ROUTE_SNAPSHOT_DOMAIN_NAVIGATION_ACCESS:
			hasher.add_int(view.num_segments);
			for (int segment = 0; segment < view.num_segments; ++segment)
				for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
					hasher.add_bool(
					    guidebot_route_side_progress_reachable_current(
					        &view, segment, side));
					work_units++;
				}
			break;
		case ROUTE_SNAPSHOT_DOMAIN_ACTOR_PROFILE:
			hasher.add_int(view.navigator_radius);
			work_units = 1;
			break;
		case ROUTE_SNAPSHOT_DOMAIN_TRIGGERS:
			hasher.add_int(view.num_triggers);
			for (int trigger = 0; trigger < view.num_triggers; ++trigger) {
				const int flags = view.trigger_flags
				                      ? view.trigger_flags(view.user, trigger)
				                      : 0;
				hasher.add_int(flags);
				hasher.add_bool(
				    view.trigger_flag_disabled != 0 &&
				    (flags & view.trigger_flag_disabled) != 0);
				work_units++;
			}
			break;
		case ROUTE_SNAPSHOT_DOMAIN_OBJECTS:
			hasher.add_int(object_count);
			for (int object_index = 0; object_index < object_count;
			     ++object_index) {
				const int type = view.object_type
				                     ? view.object_type(view.user, object_index)
				                     : 0;
				const int id = view.object_id
				                   ? view.object_id(view.user, object_index)
				                   : 0;
				const int flags = view.object_flags
				                      ? view.object_flags(view.user, object_index)
				                      : 0;
				const int contains_type =
				    view.object_contains_type
				        ? view.object_contains_type(view.user, object_index)
				        : 0;
				const int contains_id =
				    view.object_contains_id
				        ? view.object_contains_id(view.user, object_index)
				        : 0;
				hasher.add_int(
				    view.object_segment
				        ? view.object_segment(view.user, object_index)
				        : -1);
				hasher.add_int(type);
				hasher.add_int(id);
				hasher.add_int(flags);
				hasher.add_int(contains_type);
				hasher.add_int(contains_id);
				hasher.add_int(
				    view.object_contains_count
				        ? view.object_contains_count(view.user, object_index)
				        : 0);
				hasher.add_int(
				    static_cast<int>(normalize_object_kind(view, type)));
				hasher.add_int(static_cast<int>(
				    type == view.obj_type_powerup
				        ? normalize_powerup_key(view, id)
				        : route_key_requirement::none));
				hasher.add_int(static_cast<int>(
				    contains_type == view.obj_type_powerup
				        ? normalize_powerup_key(view, contains_id)
				        : route_key_requirement::none));
				hash_position(
				    hasher,
				    read_position(
				        view.object_position, view.user, object_index));
				hasher.add_bool(
				    view.obj_flag_should_be_dead != 0 &&
				    (flags & view.obj_flag_should_be_dead) != 0);
				hasher.add_bool(
				    view.object_is_boss &&
				    view.object_is_boss(view.user, object_index));
				hasher.add_bool(
				    view.object_is_companion &&
				    view.object_is_companion(view.user, object_index));
				hasher.add_bool(
				    view.object_is_fleeing &&
				    view.object_is_fleeing(view.user, object_index));
				work_units++;
			}
			break;
		case ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS:
			for (int object_index = 0; object_index < object_count;
			     ++object_index) {
				const int type = view.object_type
				                     ? view.object_type(view.user, object_index)
				                     : 0;
				const int id = view.object_id
				                   ? view.object_id(view.user, object_index)
				                   : 0;
				const int flags = view.object_flags
				                      ? view.object_flags(view.user, object_index)
				                      : 0;
				const int contains_type =
				    view.object_contains_type
				        ? view.object_contains_type(view.user, object_index)
				        : 0;
				const int contains_id =
				    view.object_contains_id
				        ? view.object_contains_id(view.user, object_index)
				        : 0;
				const bool boss =
				    view.object_is_boss &&
				    view.object_is_boss(view.user, object_index);
				const bool progression_object =
				    type == view.obj_type_control_center ||
				    (type == view.obj_type_powerup &&
				     normalize_powerup_key(view, id) !=
				         route_key_requirement::none) ||
				    (contains_type == view.obj_type_powerup &&
				     normalize_powerup_key(view, contains_id) !=
				         route_key_requirement::none) ||
				    boss;
				if (!progression_object)
					continue;
				hasher.add_int(object_index);
				if (!boss)
					hasher.add_int(
					    view.object_segment
					        ? view.object_segment(view.user, object_index)
					        : -1);
				hasher.add_int(type);
				hasher.add_int(id);
				hasher.add_int(flags);
				hasher.add_int(contains_type);
				hasher.add_int(contains_id);
				hasher.add_int(
				    view.object_contains_count
				        ? view.object_contains_count(view.user, object_index)
				        : 0);
				if (!boss)
					hash_position(
					    hasher,
					    read_position(
					        view.object_position, view.user, object_index));
				hasher.add_bool(
				    view.obj_flag_should_be_dead != 0 &&
				    (flags & view.obj_flag_should_be_dead) != 0);
				work_units++;
			}
			break;
		case ROUTE_SNAPSHOT_DOMAIN_AUTOMAP:
			hasher.add_int(view.num_segments);
			for (int segment = 0; segment < view.num_segments; ++segment) {
				hasher.add_bool(
				    view.segment_is_explored &&
				    view.segment_is_explored(view.user, segment));
				work_units++;
			}
			break;
		default: return false;
	}
	if (domain == ROUTE_SNAPSHOT_DOMAIN_OBJECTS || domain == ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS) {
		visit_removal_openings(view, [&](int owner, int wall, route_trigger_kind action) {
			hasher.add_int(owner);
			hasher.add_int(wall);
			hasher.add_int(static_cast<int>(action));
			const int countdown = view.robot_removal_countdown_seconds
			                          ? view.robot_removal_countdown_seconds(view.user, owner)
			                          : 0;
			if (countdown)
				hasher.add_int(countdown);
		});
		visit_counted_openings(view, [&](int master, int opening, int timed_master, const int *owners, int count) {
			hash_counted_opening(hasher, master, opening, timed_master, owners, count);
			if (domain == ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS && view.object_segment)
				for (int i = 0; i < count; ++i)
					hasher.add_int(view.object_segment(view.user, owners[i]));
		});
	}
	if ((domain == ROUTE_SNAPSHOT_DOMAIN_OBJECTS || domain == ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS) &&
	    view.visit_level_objectives) {
		const int count = view.visit_level_objectives(view.user, [](void *context, int owner) { static_cast<stable_hasher *>(context)->add_int(owner); }, &hasher);
		if (count >= 0) hasher.add_int(count);
	}
	result = hasher.value();
	return true;
}

std::uint64_t hash_state(const route_state &state)
{
	stable_hasher hasher;
	hasher.add_int(1);
	hasher.add_int(state.start_segment);
	hash_position(hasher, state.start_position);
	hasher.add_int(state.key_mask);
	hasher.add_bool(state.control_center_destroyed);
	hasher.add_int(static_cast<int>(state.segments.size()));
	hasher.add_int(static_cast<int>(state.walls.size()));
	hasher.add_int(static_cast<int>(state.triggers.size()));
	hasher.add_int(static_cast<int>(state.objects.size()));
	for (const auto &segment : state.segments) {
		hasher.add_bool(segment.explored);
		for (const auto &side : segment.sides) {
			hasher.add_bool(side.flyable);
			hasher.add_entry(side.hard_blocked, side.entry_rule);
			hasher.add_bool(side.control_center_link);
			hasher.add_bool(side.exit_trigger);
		}
	}
	for (const auto &wall : state.walls) {
		hasher.add_int(wall.type);
		hasher.add_int(static_cast<int>(wall.kind));
		hasher.add_int(wall.flags);
		hasher.add_int(wall.keys);
		hasher.add_int(static_cast<int>(wall.key));
		hasher.add_int(wall.clip_flags);
		hasher.add_int(wall.trigger);
		if (wall.contact_destination != -1)
			hasher.add_int(wall.contact_destination);
		hasher.add_bool(wall.locked);
		hasher.add_bool(wall.opened);
		hasher.add_bool(wall.hidden);
	}
	for (const auto &trigger : state.triggers) {
		hasher.add_int(trigger.flags);
		hasher.add_bool(trigger.disabled);
	}
	for (const auto &object : state.objects) {
		hasher.add_int(object.segment);
		hasher.add_int(object.type);
		hasher.add_int(object.id);
		hasher.add_int(object.flags);
		hasher.add_int(object.contains_type);
		hasher.add_int(object.contains_id);
		hasher.add_int(object.contains_count);
		hasher.add_int(static_cast<int>(object.kind));
		hasher.add_int(static_cast<int>(object.key));
		hasher.add_int(static_cast<int>(object.contains_key));
		hash_position(hasher, object.position);
		hasher.add_bool(object.should_be_dead);
		hasher.add_bool(object.boss);
		hasher.add_bool(object.companion);
		hasher.add_bool(object.fleeing);
	}
	for (const auto &opening : state.object_removal_openings) {
		hasher.add_int(opening.owner);
		hasher.add_int(opening.wall);
		hasher.add_int(static_cast<int>(opening.action));
		if (opening.countdown_seconds)
			hasher.add_int(opening.countdown_seconds);
	}
	for (const auto &gate : state.counted_gate_openings)
		hash_counted_opening(hasher, gate.master, gate.opening, gate.timed_master, gate.owners.data(), static_cast<int>(gate.owners.size()));
	if (state.independent_objectives) {
		hasher.add_int(static_cast<int>(state.required_objectives.size()));
		for (int owner : state.required_objectives) hasher.add_int(owner);
	}
	return hasher.value();
}

bool link_master_openings(const level_metadata_scan_view &view, route_snapshot &snapshot, bool timed = false, bool transport = false)
{
	const auto immediate = transport ? view.transport_opening_child : view.master_opening_child;
	if (timed ? !view.timed_contact_opening_child : !immediate)
		return false;
	auto &topology = snapshot.topology;
	bool linked = false;
	for (int root = 0; root < view.num_triggers; ++root) {
		auto &master = topology.triggers[root];
		// Keep delayed shots out of ordinary contact recovery, and keep
		// contact-only clocks from qualifying a transport continuation.
		if (timed && master.one_shot == transport)
			continue;
		if (transport && (snapshot.state.triggers[root].disabled ||
		                  master.has_action(route_trigger_kind::open_wall) || master.has_action(route_trigger_kind::unlock_door)))
			continue;
		int pending = 0;
		const int child = timed ? view.timed_contact_opening_child(view.user, root, transport ? &pending : nullptr)
		                        : immediate(view.user, root);
		if (child < 0 || child >= view.num_triggers || child == root)
			continue;
		// A dispatched clock belongs to its existing wait. It cannot supply a new shot.
		if (transport && (pending || snapshot.state.triggers[child].disabled))
			continue;
		const auto &opening = topology.triggers[child];
		if (timed ? !opening.has_action(route_trigger_kind::open_wall)
		          : (!opening.has_action(route_trigger_kind::open_wall) && !opening.has_action(route_trigger_kind::unlock_door)))
			continue;
		master.timed_contact_opening = timed;
		linked |= !transport;
		// Keep the physical master as the activation source. Replay any lock
		// siblings in authored order on their own one-sided targets.
		std::vector<int> children;
		bool has_lock = false;
		for (const auto &link : master.links) {
			if (link.segment < 0 || link.segment >= view.num_segments || link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES) continue;
			const auto wall = topology.segments[link.segment].sides[link.side].wall;
			if (wall < 0 || wall >= view.num_walls) continue;
			const auto operation = snapshot.state.walls[wall].trigger;
			if (operation < 0 || operation >= view.num_triggers) continue;
			const bool lock = topology.triggers[operation].has_action(route_trigger_kind::lock_door);
			if (lock || operation == child) children.push_back(operation);
			has_lock |= lock;
		}
		if (has_lock) master.master_navigation_children = std::move(children);
		master.actions = opening.actions;
		master.links = opening.links;
		// A one-shot delayed master is registered through physical contact.
		// A synchronous master may instead be shot and schedule its child wall.
		for (int source = 0; source < view.num_walls; ++source) {
			if (snapshot.state.walls[source].trigger != root ||
			    (timed && snapshot.topology.walls[source].shootable_trigger != transport))
				continue;
			for (const auto &link : master.links) {
				if (link.segment < 0 || link.segment >= view.num_segments ||
				    link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES)
					continue;
				auto &side = topology.segments[link.segment].sides[link.side];
				if (side.wall < 0)
					continue;
				linked = true;
				auto add_source = [source](route_topology_side &target) {
					auto &sources = target.opener_walls;
					if (std::find(sources.begin(), sources.end(), source) == sources.end())
						sources.push_back(source);
				};
				add_source(side);
				if (opening.has_action(route_trigger_kind::open_wall) && side.child >= 0 && side.child < view.num_segments &&
				    side.reverse_side >= 0 && side.reverse_side < LEVEL_METADATA_MAX_SIDES)
					add_source(topology.segments[side.child].sides[side.reverse_side]);
			}
		}
	}
	return linked;
}

bool fail(std::string *problem, const char *message)
{
	if (problem)
		*problem = message;
	return false;
}

} // namespace

bool link_timed_contact_openings(const level_metadata_scan_view &view, route_snapshot &snapshot)
{
	return link_master_openings(view, snapshot, true);
}

bool link_transport_openings(const level_metadata_scan_view &view, route_snapshot &snapshot)
{
	// Require a shootable child clock and an additional master opening
	// before spending the separate entrance recovery budget.
	if (!view.transport_opening_child || !link_master_openings(view, snapshot, true, true))
		return false;
	return link_master_openings(view, snapshot, false, true);
}

bool build_route_snapshot(const level_metadata_scan_view &view,
                          route_snapshot &snapshot,
                          std::string *problem)
{
	if (problem)
		problem->clear();
	if (view.num_segments <= 0 ||
	    view.num_segments > LEVEL_METADATA_MAX_SEGMENTS)
		return fail(problem, "invalid route snapshot segment count");
	if (view.num_walls < 0 || view.num_walls > LEVEL_METADATA_MAX_WALLS)
		return fail(problem, "invalid route snapshot wall count");
	if (view.num_triggers < 0 ||
	    view.num_triggers > LEVEL_METADATA_MAX_TRIGGERS)
		return fail(problem, "invalid route snapshot trigger count");
	if (!view.segment_child)
		return fail(problem, "route snapshot requires segment adjacency");
	const int object_count = view.object_count ? view.object_count(view.user) : 0;
	if (object_count < 0 || object_count > LEVEL_METADATA_MAX_OBJECTS)
		return fail(problem, "invalid route snapshot object count");

	route_snapshot next;
	next.topology.segments.resize(static_cast<std::size_t>(view.num_segments));
	next.topology.walls.resize(static_cast<std::size_t>(view.num_walls));
	next.topology.triggers.resize(static_cast<std::size_t>(view.num_triggers));
	next.state.start_segment = view.start_segment;
	next.state.start_position = read_start_position(view);
	next.state.key_mask = view.initial_key_mask;
	next.state.control_center_destroyed =
	    view.initial_control_center_destroyed != 0;
	next.state.segments.resize(static_cast<std::size_t>(view.num_segments));
	next.state.walls.resize(static_cast<std::size_t>(view.num_walls));
	next.state.triggers.resize(static_cast<std::size_t>(view.num_triggers));
	next.state.objects.resize(static_cast<std::size_t>(object_count));
	if (view.visit_level_objectives) {
		const int count = view.visit_level_objectives(view.user, [](void *context, int owner) { static_cast<std::vector<int> *>(context)->push_back(owner); }, &next.state.required_objectives);
		next.state.independent_objectives = count >= 0;
	}
	visit_removal_openings(view, [&](int owner, int wall, route_trigger_kind action) {
		const int countdown = view.robot_removal_countdown_seconds ? view.robot_removal_countdown_seconds(view.user, owner) : 0;
		next.state.object_removal_openings.push_back({ owner, wall, action, countdown });
	});
	visit_counted_openings(view, [&](int master, int opening, int timed_master, const int *owners, int count) {
		if (master < 0 || master >= view.num_triggers || opening < 0 || opening >= view.num_triggers ||
		    timed_master < -1 || timed_master >= view.num_triggers || count < 0 || count > object_count)
			return;
		if (count == 0 && timed_master >= 0)
			next.state.counted_gate_openings.push_back({ master, opening, timed_master, {} });
		else if (owners && count > 0 &&
		         std::all_of(owners, owners + count, [&](int owner) { return owner >= 0 && owner < object_count; }))
			next.state.counted_gate_openings.push_back({ master, opening, timed_master, { owners, owners + count } });
	});

	for (int segment_index = 0; segment_index < view.num_segments;
	     ++segment_index) {
		auto &topology_segment = next.topology.segments[segment_index];
		auto &state_segment = next.state.segments[segment_index];
		topology_segment.center =
		    read_position(view.segment_center, view.user, segment_index);
		topology_segment.control_center =
		    view.segment_special &&
		    view.segment_special(view.user, segment_index) ==
		        view.segment_special_control_center;
		for (int vertex = 0; vertex < 8; ++vertex)
			topology_segment.vertices[vertex] =
			    read_segment_vertex(view, segment_index, vertex);
		if (view.segment_transit_mask)
			for (int entry_side = 0;
			     entry_side < LEVEL_METADATA_MAX_SIDES; ++entry_side)
				topology_segment.transit_exit_masks[entry_side] =
				    static_cast<unsigned char>(
				        view.segment_transit_mask(
				            view.user, segment_index, entry_side) &
				        ((1u << LEVEL_METADATA_MAX_SIDES) - 1));
		state_segment.explored = view.segment_is_explored &&
		                         view.segment_is_explored(
		                             view.user, segment_index) != 0;
		for (int side_index = 0; side_index < LEVEL_METADATA_MAX_SIDES;
		     ++side_index) {
			auto &topology_side = topology_segment.sides[side_index];
			auto &state_side = state_segment.sides[side_index];
			topology_side.child = view.segment_child(
			    view.user, segment_index, side_index);
			if (topology_side.child >= 0 &&
			    topology_side.child < view.num_segments && view.reverse_side)
				topology_side.reverse_side = view.reverse_side(
				    view.user, segment_index, topology_side.child);
			if (view.wall_num)
				topology_side.wall = view.wall_num(
				    view.user, segment_index, side_index);
			if (view.side_clearance_radius)
				topology_side.clearance_radius =
				    view.side_clearance_radius(
				        view.user, segment_index, side_index);
			if (view.side_center) {
				int center[3] = {};
				if (view.side_center(view.user, segment_index, side_index, center)) {
					topology_side.center.valid = true;
					topology_side.center.value = {
						{ center[0], center[1], center[2] }
					};
				}
			}
			if (view.triggered_side_opener_count &&
			    view.triggered_side_opener_wall_num) {
				const int opener_count = view.triggered_side_opener_count(
				    view.user, segment_index, side_index);
				if (opener_count < 0 || opener_count > view.num_walls)
					return fail(problem, "invalid route snapshot opener count");
				for (int opener = 0; opener < opener_count; ++opener)
					topology_side.opener_walls.push_back(
					    view.triggered_side_opener_wall_num(
					        view.user, segment_index, side_index, opener));
			}
			state_side.flyable = view.side_is_flyable &&
			                     view.side_is_flyable(
			                         view.user, segment_index, side_index) != 0;
			state_side.hard_blocked = view.side_is_hard_blocked &&
			                          view.side_is_hard_blocked(
			                              view.user, segment_index, side_index) != 0;
			if (view.side_entry_rule)
				state_side.entry_rule = static_cast<unsigned char>(view.side_entry_rule(view.user, segment_index, side_index));
			state_side.control_center_link =
			    view.side_is_control_center_link &&
			    view.side_is_control_center_link(
			        view.user, segment_index, side_index) != 0;
			state_side.exit_trigger = view.side_has_exit_trigger &&
			                          view.side_has_exit_trigger(
			                              view.user, segment_index, side_index) != 0;
		}
	}

	for (int trigger_index = 0; trigger_index < view.num_triggers;
	     ++trigger_index) {
		auto &topology_trigger = next.topology.triggers[trigger_index];
		auto &state_trigger = next.state.triggers[trigger_index];
		if (view.trigger_type)
			topology_trigger.raw_type = view.trigger_type(
			    view.user, trigger_index);
		int action_types[LEVEL_METADATA_MAX_TRIGGER_ACTIONS] = {};
		const int action_count = view.trigger_action_types
		                             ? view.trigger_action_types(view.user, trigger_index, action_types)
		                             : 1;
		if (action_count < 0 || action_count > LEVEL_METADATA_MAX_TRIGGER_ACTIONS)
			return fail(problem, "invalid route snapshot trigger action count");
		if (!view.trigger_action_types)
			action_types[0] = topology_trigger.raw_type;
		for (int action = 0; action < action_count; ++action)
			topology_trigger.actions.push_back(normalize_trigger_kind(view, action_types[action]));
		if (view.trigger_flags)
			state_trigger.flags = view.trigger_flags(view.user, trigger_index);
		topology_trigger.one_shot = view.trigger_flag_one_shot != 0 &&
		                            (state_trigger.flags &
		                             view.trigger_flag_one_shot) != 0;
		state_trigger.disabled = view.trigger_flag_disabled != 0 &&
		                         (state_trigger.flags &
		                          view.trigger_flag_disabled) != 0;
		const int link_count = view.trigger_link_count ? view.trigger_link_count(view.user, trigger_index) : 0;
		if (link_count < 0 || link_count > LEVEL_METADATA_MAX_ROUTE_LINKS)
			return fail(problem, "invalid route snapshot trigger link count");
		for (int link_index = 0; link_index < link_count; ++link_index) {
			route_topology_trigger_link link;
			if (view.trigger_link_segment)
				link.segment = view.trigger_link_segment(
				    view.user, trigger_index, link_index);
			if (view.trigger_link_side)
				link.side = view.trigger_link_side(
				    view.user, trigger_index, link_index);
			topology_trigger.links.push_back(link);
		}
	}

	for (int object_index = 0; object_index < object_count; ++object_index) {
		auto &object = next.state.objects[object_index];
		if (view.object_segment)
			object.segment = view.object_segment(view.user, object_index);
		if (view.object_type)
			object.type = view.object_type(view.user, object_index);
		if (view.object_id)
			object.id = view.object_id(view.user, object_index);
		if (view.object_flags)
			object.flags = view.object_flags(view.user, object_index);
		if (view.object_contains_type)
			object.contains_type = view.object_contains_type(view.user, object_index);
		if (view.object_contains_id)
			object.contains_id = view.object_contains_id(view.user, object_index);
		if (view.object_contains_count)
			object.contains_count = view.object_contains_count(view.user, object_index);
		object.kind = normalize_object_kind(view, object.type);
		if (object.kind == route_object_kind::powerup)
			object.key = normalize_powerup_key(view, object.id);
		if (object.contains_type == view.obj_type_powerup)
			object.contains_key = normalize_powerup_key(view, object.contains_id);
		object.position = read_position(view.object_position, view.user, object_index);
		object.should_be_dead = view.obj_flag_should_be_dead != 0 &&
		                        (object.flags & view.obj_flag_should_be_dead) != 0;
		object.boss = view.object_is_boss &&
		              view.object_is_boss(view.user, object_index) != 0;
		object.companion = view.object_is_companion &&
		                   view.object_is_companion(view.user, object_index) != 0;
		object.fleeing = view.object_is_fleeing &&
		                 view.object_is_fleeing(view.user, object_index) != 0;
	}

	for (int wall_index = 0; wall_index < view.num_walls; ++wall_index) {
		auto &topology_wall = next.topology.walls[wall_index];
		auto &state_wall = next.state.walls[wall_index];
		if (view.wall_segment)
			topology_wall.segment = view.wall_segment(view.user, wall_index);
		if (view.wall_side)
			topology_wall.side = view.wall_side(view.user, wall_index);
		if (topology_wall.segment >= 0 &&
		    topology_wall.segment < view.num_segments &&
		    topology_wall.side >= 0 &&
		    topology_wall.side < LEVEL_METADATA_MAX_SIDES)
			topology_wall.target = next.topology
			                           .segments[topology_wall.segment]
			                           .sides[topology_wall.side]
			                           .center;
		topology_wall.shootable_trigger =
		    view.wall_is_shootable_trigger &&
		    view.wall_is_shootable_trigger(view.user, wall_index) != 0;
		if (view.wall_type)
			state_wall.type = view.wall_type(view.user, wall_index);
		state_wall.kind = normalize_wall_kind(view, state_wall.type);
		if (view.contact_transport_destination)
			state_wall.contact_destination = view.contact_transport_destination(view.user, wall_index);
		if (view.wall_flags)
			state_wall.flags = view.wall_flags(view.user, wall_index);
		if (view.wall_keys)
			state_wall.keys = view.wall_keys(view.user, wall_index);
		state_wall.key = normalize_wall_key(view, state_wall.keys);
		if (view.wall_clip_flags)
			state_wall.clip_flags = view.wall_clip_flags(view.user, wall_index);
		if (view.wall_trigger)
			state_wall.trigger = view.wall_trigger(view.user, wall_index);
		state_wall.locked = view.wall_flag_door_locked != 0 &&
		                    (state_wall.flags & view.wall_flag_door_locked) != 0;
		state_wall.opened =
		    (view.wall_flag_door_opened != 0 &&
		     (state_wall.flags & view.wall_flag_door_opened) != 0) ||
		    (view.wall_is_opening &&
		     view.wall_is_opening(view.user, wall_index));
		state_wall.hidden = view.wall_clip_hidden != 0 &&
		                    (state_wall.clip_flags & view.wall_clip_hidden) != 0;
		state_wall.buddy_proof = view.wall_flag_buddy_proof != 0 &&
		                         (state_wall.flags &
		                          view.wall_flag_buddy_proof) != 0;
	}

	link_master_openings(view, next);
	for (int source_wall = 0;
	     source_wall < static_cast<int>(next.topology.walls.size()) &&
	     !next.topology.has_switch_reveal_pattern;
	     ++source_wall) {
		/* Enable the stateful reveal planner only when a switch surface is
		 * actually absent in this snapshot. A merely potential open/close pair
		 * is common in ordinary levels and should retain legacy route behavior. */
		if (!next.topology.walls[source_wall].shootable_trigger ||
		    next.state.walls[source_wall].kind != route_wall_kind::open)
			continue;
		const int source_trigger = next.state.walls[source_wall].trigger;
		if (source_trigger < 0 ||
		    source_trigger >= static_cast<int>(next.topology.triggers.size()))
			continue;
		const auto &source_trigger_actions = next.topology.triggers[source_trigger];
		if (!route_trigger_opens_path(source_trigger_actions))
			continue;
		for (const auto &trigger : next.topology.triggers) {
			if (!trigger.has_action(route_trigger_kind::close_wall))
				continue;
			for (const auto &link : trigger.links) {
				if (link.segment < 0 ||
				    link.segment >= static_cast<int>(next.topology.segments.size()) ||
				    link.side < 0 || link.side >= LEVEL_METADATA_MAX_SIDES)
					continue;
				const auto &side =
				    next.topology.segments[link.segment].sides[link.side];
				if (side.wall == source_wall) {
					next.topology.has_switch_reveal_pattern = true;
					break;
				}
				if (side.child >= 0 &&
				    side.child < static_cast<int>(next.topology.segments.size()) &&
				    side.reverse_side >= 0 &&
				    side.reverse_side < LEVEL_METADATA_MAX_SIDES &&
				    next.topology.segments[side.child]
				            .sides[side.reverse_side]
				            .wall == source_wall) {
					next.topology.has_switch_reveal_pattern = true;
					break;
				}
			}
			if (next.topology.has_switch_reveal_pattern)
				break;
		}
	}
	next.topology.hash = hash_topology(next.topology);
	next.state.fingerprints = fingerprint_state(next.state);
	next.state.hash = hash_state(next.state);
	snapshot = std::move(next);
	return true;
}

bool build_route_replay_fixture(const level_metadata_scan_view &view,
                                route_replay_fixture &fixture,
                                std::string *problem)
{
	route_snapshot snapshot;
	if (!build_route_snapshot(view, snapshot, problem))
		return false;
	route_replay_fixture next;
	next.topology_hash = snapshot.topology.hash;
	next.navigator_radius = view.navigator_radius;
	next.state = std::move(snapshot.state);
	fixture = std::move(next);
	return true;
}

bool apply_route_replay_fixture(const route_replay_fixture &fixture,
                                const route_topology &topology,
                                route_snapshot &snapshot,
                                std::string *problem)
{
	if (problem)
		problem->clear();
	if (fixture.version != 1)
		return fail(problem, "unsupported route replay fixture version");
	if (fixture.topology_hash != topology.hash)
		return fail(problem, "route replay fixture topology mismatch");
	if (fixture.state.segments.size() != topology.segments.size() ||
	    fixture.state.walls.size() != topology.walls.size() ||
	    fixture.state.triggers.size() != topology.triggers.size())
		return fail(problem, "route replay fixture size mismatch");
	route_snapshot next;
	next.topology = topology;
	next.state = fixture.state;
	snapshot = std::move(next);
	return true;
}

namespace
{

void write_position(std::ostringstream &out, const route_position &position)
{
	if (!position.valid) {
		out << "null";
		return;
	}
	out << '[' << position.value[0] << ", " << position.value[1] << ", "
	    << position.value[2] << ']';
}

bool replay_relevant_object(const route_state_object &object)
{
	return object.kind == route_object_kind::control_center ||
	       (object.kind == route_object_kind::powerup &&
	        object.key != route_key_requirement::none) ||
	       object.contains_key != route_key_requirement::none || object.boss;
}

} // namespace

std::string serialize_route_replay_fixture(
    const route_replay_fixture &fixture)
{
	std::ostringstream out;
	out << "{\n"
	    << "  \"version\": " << fixture.version << ",\n"
	    << "  \"topology_hash\": \"" << fixture.topology_hash << "\",\n"
	    << "  \"navigator_radius\": " << fixture.navigator_radius << ",\n"
	    << "  \"start\": {\n"
	    << "    \"segment\": " << fixture.state.start_segment << ",\n"
	    << "    \"position\": ";
	write_position(out, fixture.state.start_position);
	out << "\n  },\n"
	    << "  \"progression\": {\n"
	    << "    \"key_mask\": " << fixture.state.key_mask << ",\n"
	    << "    \"control_center_destroyed\": "
	    << (fixture.state.control_center_destroyed ? "true" : "false")
	    << "\n  },\n"
	    << "  \"segments\": [\n";
	for (std::size_t segment = 0; segment < fixture.state.segments.size();
	     ++segment) {
		const auto &state_segment = fixture.state.segments[segment];
		out << "    {\"explored\": "
		    << (state_segment.explored ? "true" : "false")
		    << ", \"sides\": [";
		for (std::size_t side = 0; side < state_segment.sides.size(); ++side) {
			const auto &state_side = state_segment.sides[side];
			if (side)
				out << ", ";
			out << '[' << (state_side.flyable ? 1 : 0) << ", "
			    << (state_side.hard_blocked ? 1 : 0) << ", "
			    << (state_side.control_center_link ? 1 : 0) << ", "
			    << (state_side.exit_trigger ? 1 : 0);
			if (state_side.entry_rule != LEVEL_METADATA_ENTRY_NORMAL)
				out << ", " << static_cast<int>(state_side.entry_rule);
			out << ']';
		}
		out << "]}";
		out << (segment + 1 == fixture.state.segments.size() ? "\n" : ",\n");
	}
	out << "  ],\n  \"walls\": [\n";
	for (std::size_t wall = 0; wall < fixture.state.walls.size(); ++wall) {
		const auto &state_wall = fixture.state.walls[wall];
		out << "    [" << static_cast<int>(state_wall.kind) << ", "
		    << static_cast<int>(state_wall.key) << ", "
		    << state_wall.trigger << ", " << (state_wall.locked ? 1 : 0)
		    << ", " << (state_wall.opened ? 1 : 0) << ", "
		    << (state_wall.hidden ? 1 : 0) << ", "
		    << (state_wall.buddy_proof ? 1 : 0) << ']';
		out << (wall + 1 == fixture.state.walls.size() ? "\n" : ",\n");
	}
	out << "  ],\n  \"triggers\": [";
	for (std::size_t trigger = 0; trigger < fixture.state.triggers.size();
	     ++trigger) {
		if (trigger)
			out << ", ";
		out << (fixture.state.triggers[trigger].disabled ? 1 : 0);
	}
	bool first_transport = true;
	for (std::size_t wall = 0; wall < fixture.state.walls.size(); ++wall) {
		const int destination = fixture.state.walls[wall].contact_destination;
		if (destination == -1)
			continue;
		out << (first_transport ? "],\n  \"contact_transports\": [" : ", ");
		first_transport = false;
		out << '[' << wall << ", " << destination << ']';
	}
	for (const bool pickup : { false, true }) {
		bool first = true;
		for (const auto &opening : fixture.state.object_removal_openings) {
			const bool weapon = opening.owner >= 0 && static_cast<std::size_t>(opening.owner) < fixture.state.objects.size() &&
			                    fixture.state.objects[opening.owner].kind == route_object_kind::powerup;
			if (weapon != pickup) continue;
			if (first) out << (pickup ? "],\n  \"pickup_removal_openings\": [" : "],\n  \"robot_removal_openings\": [");
			else out << ", ";
			out << '[' << opening.owner << ", " << opening.wall;
			if (pickup) out << ", " << static_cast<int>(opening.action);
			out << ']';
			first = false;
		}
	}
	if (fixture.state.independent_objectives) {
		out << "],\n  \"required_objectives\": [";
		bool first = true;
		for (int owner : fixture.state.required_objectives) {
			if (!first) out << ", ";
			out << owner;
			first = false;
		}
	}
	out << "],\n  \"object_slots\": " << fixture.state.objects.size()
	    << ",\n  \"progression_objects\": [\n";
	bool wrote_object = false;
	for (std::size_t object_index = 0;
	     object_index < fixture.state.objects.size(); ++object_index) {
		const auto &object = fixture.state.objects[object_index];
		if (!replay_relevant_object(object))
			continue;
		if (wrote_object)
			out << ",\n";
		wrote_object = true;
		out << "    {\"index\": " << object_index
		    << ", \"segment\": " << object.segment << ", \"kind\": "
		    << static_cast<int>(object.kind) << ", \"key\": "
		    << static_cast<int>(object.key) << ", \"contains_key\": "
		    << static_cast<int>(object.contains_key)
		    << ", \"contains_count\": " << object.contains_count
		    << ", \"position\": ";
		write_position(out, object.position);
		out << ", \"dead\": " << (object.should_be_dead ? "true" : "false")
		    << ", \"boss\": " << (object.boss ? "true" : "false")
		    << ", \"fleeing\": " << (object.fleeing ? "true" : "false")
		    << '}';
	}
	if (wrote_object)
		out << '\n';
	out << "  ],\n"
	    << "  \"fingerprints\": {\n"
	    << "    \"state\": \"" << fixture.state.hash << "\",\n"
	    << "    \"start\": \"" << fixture.state.fingerprints.start
	    << "\",\n"
	    << "    \"progression\": \""
	    << fixture.state.fingerprints.progression << "\",\n"
	    << "    \"navigation\": \""
	    << fixture.state.fingerprints.navigation << "\",\n"
	    << "    \"triggers\": \"" << fixture.state.fingerprints.triggers
	    << "\",\n"
	    << "    \"objects\": \"" << fixture.state.fingerprints.objects
	    << "\",\n"
	    << "    \"automap\": \"" << fixture.state.fingerprints.automap
	    << "\"\n  }\n}\n";
	return out.str();
}

} // namespace dxx_route

namespace
{

dxx_route::route_replay_fixture captured_replay_fixture;
std::string captured_replay_fixture_json;

void copy_problem(char *out, int capacity, const char *problem)
{
	if (!out || capacity <= 0)
		return;
	std::snprintf(out, static_cast<std::size_t>(capacity), "%s",
	              problem ? problem : "");
}

} // namespace

extern "C" int route_snapshot_build_summary(
    const level_metadata_scan_view *view,
    route_snapshot_summary *summary,
    char *problem,
    int problem_capacity)
{
	if (summary)
		std::memset(summary, 0, sizeof(*summary));
	copy_problem(problem, problem_capacity, "");
	if (!view || !summary) {
		copy_problem(problem, problem_capacity,
		             "route snapshot summary requires input and output");
		return 0;
	}
	try {
		dxx_route::route_snapshot snapshot;
		std::string detail;
		if (!dxx_route::build_route_snapshot(*view, snapshot, &detail)) {
			copy_problem(problem, problem_capacity, detail.c_str());
			return 0;
		}
		summary->topology_hash = snapshot.topology.hash;
		summary->state_hash = snapshot.state.hash;
		summary->start_hash = snapshot.state.fingerprints.start;
		summary->progression_hash = snapshot.state.fingerprints.progression;
		summary->navigation_hash = snapshot.state.fingerprints.navigation;
		summary->trigger_hash = snapshot.state.fingerprints.triggers;
		summary->object_hash = snapshot.state.fingerprints.objects;
		summary->automap_hash = snapshot.state.fingerprints.automap;
		std::uint64_t actor_hash = 0;
		unsigned int actor_work = 0;
		if (!dxx_route::fingerprint_view_domain(
		        *view, ROUTE_SNAPSHOT_DOMAIN_ACTOR_PROFILE, actor_hash,
		        actor_work)) {
			copy_problem(problem, problem_capacity,
			             "route actor profile fingerprint failed");
			return 0;
		}
		summary->actor_hash = actor_hash;
		summary->segment_count =
		    static_cast<int>(snapshot.topology.segments.size());
		summary->wall_count =
		    static_cast<int>(snapshot.topology.walls.size());
		summary->trigger_count =
		    static_cast<int>(snapshot.topology.triggers.size());
		summary->object_count =
		    static_cast<int>(snapshot.state.objects.size());
		summary->start_segment = snapshot.state.start_segment;
		summary->key_mask = snapshot.state.key_mask;
		summary->control_center_destroyed =
		    snapshot.state.control_center_destroyed ? 1 : 0;
		return 1;
	} catch (const std::exception &error) {
		copy_problem(problem, problem_capacity, error.what());
	} catch (...) {
		copy_problem(problem, problem_capacity,
		             "unknown route snapshot failure");
	}
	return 0;
}

extern "C" int route_snapshot_build_domain_hash(
    const level_metadata_scan_view *view, int domain,
    unsigned long long *hash, unsigned int *work_units)
{
	std::uint64_t result = 0;
	unsigned int work = 0;

	if (hash)
		*hash = 0;
	if (work_units)
		*work_units = 0;
	if (!view || !hash ||
	    !dxx_route::fingerprint_view_domain(*view, domain, result, work))
		return 0;
	*hash = result;
	if (work_units)
		*work_units = work;
	return 1;
}

extern "C" void route_snapshot_clear_replay_fixture(void)
{
	captured_replay_fixture = dxx_route::route_replay_fixture{};
	captured_replay_fixture_json.clear();
}

extern "C" int route_snapshot_capture_replay_fixture(
    const level_metadata_scan_view *view)
{
	if (!view)
		return 0;
	try {
		dxx_route::route_replay_fixture fixture;
		if (!dxx_route::build_route_replay_fixture(*view, fixture, nullptr))
			return 0;
		std::string normalized =
		    dxx_route::serialize_route_replay_fixture(fixture);
		captured_replay_fixture = std::move(fixture);
		captured_replay_fixture_json = std::move(normalized);
		return 1;
	} catch (...) {
		route_snapshot_clear_replay_fixture();
		return 0;
	}
}

extern "C" const char *route_snapshot_get_replay_fixture_json(void)
{
	return captured_replay_fixture_json.empty()
	           ? nullptr
	           : captured_replay_fixture_json.c_str();
}
