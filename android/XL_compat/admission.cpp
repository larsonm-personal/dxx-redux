#include "admission.h"
#include "classic_segment_function.h"
#include "capacity.h"
#include "producer_layout.h"
#include "fog.h"
#include "texture_change.h"
#include "countdown.h"
#include "ambient_sound.h"
#include "static_explosion.h"
#include "named_sound.h"
#include "particle_admission.h"
#include "lightning_admission.h"
#include "skybox_render.h"
#include "camera_admission.h"
#include "camera_bindings.h"
#include "sentinel_powerup.h"
#include <algorithm>
#include <cstdint>
#include <sstream>

namespace xl_compat
{
static bool classic_effect_shape(const Object &object)
{
	return authored_lightning_shape(object) || (authored_particle_shape(object) && object.render_data[11] == 0);
}

bool classic_effect_layout(const Inventory &level)
{
	return level.level_version == 7 && level.game_version == 31 &&
	       std::any_of(level.objects.begin(), level.objects.end(), classic_effect_shape);
}

std::vector<Issue> classic_native_blockers(const Inventory &level, bool multiplayer)
{
	std::vector<Issue> blockers;
	for (const auto &issue : level.unsupported) {
		if (level.level_version == 7 && level.game_version == 31 && issue.feature == "segment_function" &&
		    issue.record >= 0 && std::size_t(issue.record) < level.segments.size()) {
			// Match the native fuel-center pass. A solo team room has no station.
			const int function = level.segments[issue.record].function;
			if (function && issue.detail == std::to_string(function) &&
			    !xl_classic_native_segment_function(level.level_version, function, multiplayer)) continue;
		}
		blockers.push_back(issue);
	}
	return blockers;
}

bool legacy_water_has_actors(const Inventory &level)
{
	return !level.matcens.empty() || std::any_of(level.objects.begin(), level.objects.end(), [](const Object &object) {
		return object.type == 2 || (object.contains_count > 0 && object.contains_type == 2);
	});
}

// A mission-wide custom robot declaration can be unused by an individual arena.
// The selected level must still pass the normal object and resource checks
bool triggerless_robot_free_arena(const Inventory &level)
{
	if (level.level_version != 23 || level.game_version != 40 || !level.triggers.empty() || !level.object_trigger_records.empty() ||
	    !level.matcens.empty() || !level.equipment.empty()) return false;
	// Only normal and fuel segments, player/co-op starts, pickups and authored lightning
	return std::all_of(level.segments.begin(), level.segments.end(), [](const auto &segment) { return segment.function == 0 || segment.function == 1; }) &&
	       std::all_of(level.objects.begin(), level.objects.end(), [](const auto &object) {
		       return !object.contains_count && (object.type == 4 || object.type == 14 || object.type == 7 || authored_lightning_shape(object));
	       });
}

bool default_legacy_water_profile(const Inventory &level)
{
	return (level.level_version == 19 && level.game_version == 40) ||
	       (level.level_version == 15 && level.game_version == 33 && !legacy_water_has_actors(level));
}

std::vector<int> object_chain_targets(const Inventory &level, const Trigger &master)
{
	std::vector<int> result;
	std::vector<bool> seen(level.triggers.size());
	std::vector<const Trigger *> pending{ &master };
	while (!pending.empty()) {
		const auto *action = pending.back();
		pending.pop_back();
		for (const auto &target : action->targets) {
			if (target[0] < 0 || static_cast<std::size_t>(target[0]) >= level.segments.size() || target[1] < 0 || target[1] >= 6) continue;
			const int wall = level.segments[target[0]].sides[target[1]].wall;
			if (wall < 0 || static_cast<std::size_t>(wall) >= level.walls.size()) continue;
			const int index = level.walls[wall].trigger;
			if (index < 0 || static_cast<std::size_t>(index) >= level.triggers.size() || seen[index]) continue;
			seen[index] = true;
			result.push_back(index);
			if (level.triggers[index].type == 31) pending.push_back(&level.triggers[index]);
		}
	}
	return result;
}

static bool geometry_issue(const Issue &issue)
{
	return issue.feature == "side_geometry" || issue.feature == "segment_geometry";
}

bool has_explicit_geometry(const Inventory &level)
{
	return std::any_of(level.unsupported.begin(), level.unsupported.end(), geometry_issue);
}

static bool qualified_explicit_geometry(const Inventory &level)
{
	if (level.level_version < 25 || !modern_runtime_layout(level)) return false;
	const auto corners = [](const Segment &room, int side, std::array<int, 4> &vertices) {
		int count = 0;
		for (const int slot : room.sides[side].corners) {
			if (slot == 255) break;
			vertices[count++] = room.vertices[slot];
		}
		return count;
	};
	for (std::size_t index = 0; index < level.segments.size(); ++index) {
		const auto &room = level.segments[index];
		bool explicit_room = std::any_of(room.vertices.begin(), room.vertices.end(), [](int vertex) { return vertex >= 0xfff8; });
		for (int side = 0; side < 6; ++side) explicit_room |= room.sides[side].corners != classic_side_corners[side];
		if (!explicit_room) continue;
		int faces = 0;
		std::array<std::array<int, 2>, 24> edges{};
		int edge_count = 0;
		for (int side = 0; side < 6; ++side) {
			std::array<int, 4> vertices{};
			const int count = corners(room, side, vertices);
			const int child = room.children[side];
			if (count < 3) {
				if (child != -1 || room.sides[side].wall >= 0) return false;
				continue;
			}
			++faces;
			for (int j = 0; j < count; ++j) edges[edge_count++] = { vertices[j], vertices[(j + 1) % count] };
			for (auto vertex = vertices.begin(); vertex != vertices.begin() + count; ++vertex)
				if (std::find(vertices.begin(), vertex, *vertex) != vertex) return false;
			if (child < 0) continue;
			const auto &neighbor = level.segments[child];
			const auto back = std::find(neighbor.children.begin(), neighbor.children.end(), int(index));
			std::array<int, 4> opposite{};
			if (back == neighbor.children.end() || corners(neighbor, int(back - neighbor.children.begin()), opposite) != count) return false;
			const auto start = std::find(opposite.begin(), opposite.begin() + count, vertices[0]);
			if (start == opposite.begin() + count) return false;
			for (int j = 1; j < count; ++j)
				if (vertices[j] != opposite[(int(start - opposite.begin()) + count - j) % count]) return false;
		}
		if (faces < 4) return false;
		const auto end = edges.begin() + edge_count;
		for (auto edge = edges.begin(); edge != end; ++edge) {
			const std::array<int, 2> reverse{ (*edge)[1], (*edge)[0] };
			if (std::count(edges.begin(), end, *edge) != 1 || std::count(edges.begin(), end, reverse) != 1) return false;
		}
	}
	return true;
}

// Format 30 retains the ordinary AI record after the wider geometry tables.
static bool format_30_object(const Object &object)
{
	if (object.multiplayer) return false;
	if (object.type == 4 || object.type == 3) return object.contains_count == 0;
	// OBJ_ROBOT with CT_AI, MT_PHYSICS, RT_POLYOBJ and AIB_NORMAL.
	if (object.type != 2 || object.control != 1 || object.movement != 1 || object.render != 1 || object.flags) return false;
	if (object.control_data.size() != 16 || object.control_data.front() != 129 ||
	    std::any_of(object.control_data.begin() + 1, object.control_data.end(), [](int field) { return field != 0; })) return false;
	// The asset dependency graph validates the actual parent and child definitions.
	return object.contains_count == 0 || (object.contains_count == 1 && object.contains_type == 2);
}

static bool door_targets(const Inventory &level, const Trigger &action)
{
	if (action.targets.empty()) return false;
	for (const auto &target : action.targets) {
		if (target[0] < 0 || std::size_t(target[0]) >= level.segments.size() || target[1] < 0 || target[1] >= 6) return false;
		const int wall = level.segments[target[0]].sides[target[1]].wall;
		if (wall < 0 || std::size_t(wall) >= level.walls.size() || level.walls[wall].type != 2) return false;
	}
	return true;
}

// Zero-ambient arenas use the existing modern repair centers, particle emitters,
// looping sounds and ordinary door actions. Other effect and action families
// need their own qualification.
static bool format_30_arena(const Inventory &level)
{
	if (!level.object_trigger_records.empty() || !level.matcens.empty() || !level.equipment.empty() || !level.reactor_targets.empty()) return false;
	for (const auto &room : level.segments)
		if (room.ambient_light[0] || room.function < 0 || room.function > 2 || (room.properties & ~4) || room.damage[0] || room.damage[1]) return false;
	for (const auto &object : level.objects) {
		if (object.flags || object.multiplayer || object.contains_count) return false;
		if (object.type == 4 && object.control == 5 && object.movement == 1 && object.render == 1) continue;
		if (object.type == 7 && object.control == 13 && !object.movement && object.render == 5) continue;
		if (authored_particle_shape(object) && !object.render_data[11]) continue;
		if (ambient_sound_shape(object) && !object.sound_interval[0]) continue;
		return false;
	}
	for (const auto &trigger : level.triggers)
		if (trigger.type || trigger.flags || trigger.time != -1 || !door_targets(level, trigger)) return false;
	return true;
}

static bool format_30_hub(const Inventory &level)
{
	if (!level.object_trigger_records.empty() || !level.matcens.empty() || !level.equipment.empty() || level.reactor_targets.empty()) return false;
	for (const auto &room : level.segments) {
		if (room.ambient_light[0] || room.damage[0] || room.damage[1]) return false;
		if (room.function == 10 && (room.properties == 0 || room.properties == (segment_blocked | segment_no_damage | segment_outdoors | segment_light_fog))) continue;
		if (room.function == 9 && !room.properties) continue;
		if (room.function || (room.properties && room.properties != segment_blocked && room.properties != segment_light_fog)) return false;
	}
	for (const auto &object : level.objects) {
		if (object.flags || object.multiplayer || object.contains_count) return false;
		if (object.type == 4 && object.control == 5 && object.movement == 1 && object.render == 1) continue;
		if (authored_particle_shape(object) && !object.render_data[11]) continue;
		if (ambient_sound_shape(object) && !object.sound_interval[0]) continue;
		return false;
	}
	auto wall_type = [&](const std::array<int, 2> &target) {
		if (target[0] < 0 || std::size_t(target[0]) >= level.segments.size() || target[1] < 0 || target[1] >= 6) return -1;
		const int wall = level.segments[target[0]].sides[target[1]].wall;
		return wall < 0 || std::size_t(wall) >= level.walls.size() ? -1 : level.walls[wall].type;
	};
	for (const auto &target : level.reactor_targets)
		if (wall_type(target) != 3) return false;
	for (const auto &trigger : level.triggers) {
		if (trigger.flags || trigger.time != -1) return false;
		if (trigger.type == 3 && trigger.targets.empty()) continue;
		if (trigger.type == 15 && trigger.value == 10 && trigger.targets.size() == 1 && wall_type(trigger.targets.front()) == 3) continue;
		if (trigger.type != 10 || trigger.targets.empty()) return false;
		for (const auto &target : trigger.targets) {
			const int type = wall_type(target);
			if (type != 4 && type != 5) return false;
		}
	}
	return true;
}

// Scripted wide mines use the modern object-action runtime. Keep its
// owner, producer, geometry, effect and asset checks below this profile.
static bool wide_scripted_mine(const Inventory &level)
{
	if (level.object_trigger_records.empty()) return false;
	bool lit = false;
	for (const auto &room : level.segments) {
		if (room.damage[0] || room.damage[1]) return false;
		if (room.ambient_light[0]) {
			// Only ordinary or blocked surfaces in the mixed white profile.
			if (level.level_version != 30 || room.function || (room.properties && room.properties != segment_blocked) ||
			    room.ambient_light != std::array<int, 4>{ 25, 255, 255, 255 }) return false;
			lit = true;
		}
		if (!room.function) {
			if (!room.properties || room.properties == segment_water || room.properties == segment_lava ||
			    room.properties == segment_blocked || room.properties == segment_no_damage || room.properties == segment_outdoors || room.properties == segment_light_fog) continue;
		} else if (room.function == 10) {
			if (!room.properties || room.properties == segment_blocked) continue;
		} else if (!room.properties && ((room.function >= 1 && room.function <= 6) || room.function == 11)) continue;
		return false;
	}
	for (const auto &object : level.objects) {
		// Only player starts may originate in lit rooms. Keep effects and
		// model overrides out of the mixed-light qualification.
		if (lit && (object.segment < 0 || std::size_t(object.segment) >= level.segments.size() ||
		            (object.type != 4 && level.segments[object.segment].ambient_light[0]) ||
		            (object.type == 2 && (object.render_data.size() != 33 || object.render_data.back() != -1)))) return false;
		if (object.multiplayer || object.flags) return false;
		const auto shape = [&](int control, int movement, int render) {
			return object.control == control && object.movement == movement && object.render == render;
		};
		if (object.type == 2 && shape(1, 1, 1)) {
			if (!object.contains_count || (object.contains_count > 0 && object.contains_count <= 3 &&
			                               (object.contains_type == 2 || object.contains_type == 7))) continue;
			return false;
		}
		if (object.contains_count) return false;
		if ((object.type == 4 && (shape(0, 1, 1) || shape(5, 1, 1))) || (object.type == 14 && shape(0, 1, 1)) ||
		    (object.type == 7 && shape(13, 0, 5)) || (object.type == 3 && shape(13, 0, 4)) ||
		    (object.type == 5 && shape(9, 1, 1)) || (object.type == 9 && shape(16, 0, 1)) ||
		    (object.type == 16 && shape(1, 0, 1))) continue;
		if (authored_particle_shape(object) || authored_lightning_shape(object) || ambient_sound_shape(object)) continue;
		return false;
	}
	for (const auto &record : level.object_trigger_records) {
		if (record.object < 0 || std::size_t(record.object) >= level.objects.size()) return false;
		const int owner = level.objects[record.object].type;
		const auto &action = record.action;
		if (action.flags || action.time != -1 || action.targets.empty()) return false;
		if (owner == 9 && !action.type && door_targets(level, action)) continue;
		if (owner == 16 && action.type == 16) continue;
		if (owner == 2 && (action.type == 7 || action.type == 9 || action.type == 11 || action.type == 19 || action.type == 21)) continue;
		return false;
	}
	for (const auto &action : level.triggers) {
		if (action.time != -1) return false;
		// Set-orientation applies to speed boosts and has no effect on an exit.
		if (action.type == 3 && action.flags == 32 && action.targets.empty()) continue;
		if (action.type == 1 && !action.flags && door_targets(level, action)) continue;
		if (action.type == 15 && (!action.flags || action.flags == 32) && action.targets.size() <= 1) continue;
		if ((action.type == 0 || action.type == 7) && (!action.flags || action.flags == 24) && !action.targets.empty()) continue;
		if (action.flags) return false;
		if ((action.type == 3 || action.type == 4) && action.targets.empty()) continue;
		if (action.targets.empty()) return false;
		if (action.type != 2 && action.type != 9 && action.type != 10 && action.type != 14 && action.type != 22 && action.type != 28) return false;
	}
	return true;
}

// Player starts, unlit pickup sprites and stationary sound emitters
// need no model lighting. Named sound actions still resolve through
// the mission's own sound table and audio resource checks.
static bool sound_arena(const Inventory &level)
{
	if ((level.level_version != 28 && level.level_version != 30) || level.segments.empty() || level.triggers.empty() || !level.object_trigger_records.empty() ||
	    !level.matcens.empty() || !level.equipment.empty() || !level.reactor_targets.empty()) return false;
	bool white = false;
	for (const auto &room : level.segments) {
		if (room.damage[0] || room.damage[1] || room.function < 0 || room.function > 2) return false;
		if (room.properties && (room.function || (room.properties != segment_water && room.properties != segment_light_fog))) return false;
		const auto &ambient = room.ambient_light;
		if (level.level_version == 28) {
			if (ambient[0]) return false;
			continue;
		}
		if (!ambient[0] || ambient[0] > 100) return false;
		if (ambient[1] == 255 && ambient[2] == 255 && ambient[3] == 255) {
			white = true;
			continue;
		}
		// Ordinary, fuel and repair surfaces share the per-face floor.
		// Water and fog have separate blending, qualified with white only.
		if (room.properties || (!ambient[1] && !ambient[2] && !ambient[3])) return false;
	}
	if (level.level_version == 30 && !white) return false;
	for (const auto &object : level.objects) {
		if (object.flags || object.multiplayer || object.contains_count) return false;
		if (object.type == 4 && !object.control && object.movement == 1 && object.render == 1) continue;
		if (object.type == 7 && object.control == 13 && !object.movement && object.render == 5) continue;
		if (ambient_sound_shape(object) && !object.sound_interval[0]) continue;
		return false;
	}
	for (const auto &action : level.triggers)
		if (action.type != 30 || action.flags || action.time != 1 || action.value <= 0 || action.value % 65536 || !action.targets.empty()) return false;
	return true;
}

// Only ordinary polygon robots in uniformly white rooms have a
// qualified model floor. Effects, overrides and mixed rooms stay gated.
static bool uniform_robot_lighting(const Inventory &level)
{
	if (level.level_version != 30 || !std::all_of(level.segments.begin(), level.segments.end(), [](const auto &room) {
		    return room.ambient_light == std::array<int, 4>{ 100, 255, 255, 255 };
	    })) return false;
	return std::all_of(level.objects.begin(), level.objects.end(), [](const auto &object) {
		if (object.type == 4) return format_30_object(object);
		return object.type == 2 && format_30_object(object) && object.render_data.size() == 33 && object.render_data.back() == -1;
	});
}

std::vector<Issue> runtime_blockers(const Inventory &level, bool experimental_water, bool explicit_geometry)
{
	std::vector<Issue> result;
	if (level.level_version == 28 && !sound_arena(level))
		result.push_back({ "format_28_gameplay", -1, "only named-sound arenas are qualified for format 28" });
	if (level.level_version >= 30) {
		// The wall renderer consumes room ambient. Models and effects have separate consumers.
		const bool audio_arena = sound_arena(level);
		const bool scripted = wide_scripted_mine(level);
		const bool surface_lighting_only = scripted || audio_arena || std::all_of(level.objects.begin(), level.objects.end(), [](const auto &object) { return object.type == 4 || object.type == 3; });
		if (!uniform_robot_lighting(level) && std::any_of(level.segments.begin(), level.segments.end(), [surface_lighting_only](const auto &room) {
			    return room.ambient_light[0] && (!surface_lighting_only || room.ambient_light[0] > 100);
		    }))
			result.push_back({ "segment_ambient_light", -1, "wide room ambient requires qualified surface and object lighting" });
		if (std::any_of(level.objects.begin(), level.objects.end(), [](const auto &object) { return object.render == 13 && object.sound_interval[0] != 0; }))
			result.push_back({ "random_sound_interval", -1, "wide layout random sound scheduling is not qualified" });
		if (!audio_arena && !format_30_arena(level) && !format_30_hub(level) && !scripted && (!level.triggers.empty() || !level.object_trigger_records.empty() || !level.matcens.empty() || !level.equipment.empty() || !level.reactor_targets.empty() || std::any_of(level.segments.begin(), level.segments.end(), [](const auto &segment) {
			    return segment.function || segment.properties || segment.damage[0] || segment.damage[1];
		    }) || std::any_of(level.objects.begin(), level.objects.end(), [](const auto &object) {
			    return !format_30_object(object);
		    })))
			result.push_back({ level.level_version == 31 ? "format_31_gameplay" : "format_30_gameplay", -1, "room, object, producer or trigger requirements exceed the qualified wide profiles" });
	}
	const bool classic_effect = classic_effect_layout(level);
	const bool colored_walls = early_colored_wall_layout(level) || modern_runtime_layout(level) || (level.level_version == 18 && level.game_version == 36);
	const bool legacy_repair_centers = (level.level_version == 17 && level.game_version == 36) || (level.level_version == 19 && level.game_version == 40);
	const bool source_geometry = explicit_geometry && has_explicit_geometry(level) && qualified_explicit_geometry(level);
	bool waypoints_admitted = false;
	try {
		(void) prepare_lightning_waypoints(level);
		waypoints_admitted = true;
	} catch (const std::exception &error) {
		result.push_back({ "waypoint controllers", -1, error.what() });
	}
	for (const auto &issue : level.unsupported) {
		if (source_geometry && geometry_issue(issue)) continue;
		if (waypoints_admitted && issue.feature == "waypoint_controllers") continue;
		if (classic_effect && issue.feature != "effect_lightning" && issue.feature != "effect_particles" &&
		    issue.feature != "effect_object_types" && issue.feature != "additive_wall_rendering") {
			result.push_back(issue);
			continue;
		}
		if (issue.feature == "powerup_sentinel_controller" && issue.record >= 0 &&
		    std::size_t(issue.record) < level.objects.size() && sentinel_fusion_shape(level.objects[issue.record])) continue;
		if (qualified_camera_layout(level) && issue.feature == "object_type" && issue.record >= 0 && std::size_t(issue.record) < level.objects.size() && qualified_camera_object(level.objects[issue.record])) continue;
		if (issue.feature == "object_trigger_type" && issue.record >= 0 && std::size_t(issue.record) < level.object_trigger_records.size() && qualified_camera_binding(level, level.object_trigger_records[issue.record])) continue;
		if (modern_runtime_layout(level) && issue.feature == "segment_damage") continue;
		// Wide flags stay source-owned; modern doors consume bit 8, higher bits are reserved
		if (level.game_version == 40 && issue.feature == "wall_flags") continue;
		if (colored_walls && issue.feature == "wall_type" && issue.record >= 0 &&
		    std::size_t(issue.record) < level.walls.size() && level.walls[issue.record].type == colored_wall_type) continue;
		if (issue.feature == "effect_particles") continue;
		if (issue.feature == "effect_lightning") continue;
		if (issue.feature == "additive_wall_rendering" && issue.record >= 0 && std::size_t(issue.record) < level.walls.size() &&
		    level.walls[issue.record].type == 5) continue;
		if (issue.feature == "effect_object_types" || issue.feature == "effect_sounds" ||
		    issue.feature == "effect_trigger_target" || issue.feature == "object_effect_trigger_target") continue;
		if (legacy_repair_centers && issue.feature == "segment_function" && issue.detail == "2") continue;
		if (legacy_team_room_layout(level) && issue.feature == "segment_function" && (issue.detail == "9" || issue.detail == "10")) continue;
		if (modern_runtime_layout(level) && issue.feature == "segment_function_v21" && issue.detail == "2") continue;
		if (modern_runtime_layout(level) && issue.feature == "segment_function_v21" && (issue.detail == "7" || issue.detail == "8")) continue;
		if (modern_runtime_layout(level) && issue.feature == "segment_function_v21" && issue.detail == "11") continue;
		if (issue.feature == "segment_function" && issue.record >= 0 && std::size_t(issue.record) < level.segments.size() && segment_is_skybox(level, level.segments[issue.record])) continue;
		if (equipment_layout(level) && issue.feature == "segment_function" && issue.detail == "15") continue;
		if (issue.feature == "segment_function" && (issue.detail == "11" || issue.detail == "12")) continue;
		if (issue.feature == "segment_function_v21" && issue.detail == "9") continue;
		if (modern_runtime_layout(level) && issue.feature == "segment_function_v21" && issue.detail == "10") continue;
		if ((issue.feature == "trigger_type" || issue.feature == "object_trigger_type") && issue.detail == "15") continue;
		if (issue.feature == "trigger_type" && issue.detail == "16") continue;
		if ((issue.feature == "trigger_type" || issue.feature == "object_trigger_type") && issue.detail == "19") continue;
		if ((issue.feature == "trigger_type" || issue.feature == "object_trigger_type") &&
		    (issue.detail == "20" || issue.detail == "21" || issue.detail == "22" || issue.detail == "23" || issue.detail == "24")) continue;
		if ((issue.feature == "trigger_type" || issue.feature == "object_trigger_type") && issue.detail == "25") continue;
		if ((issue.feature == "trigger_type" || issue.feature == "object_trigger_type") && issue.detail == "28") continue;
		if ((issue.feature == "trigger_type" || issue.feature == "object_trigger_type") && issue.detail == "29") continue;
		if ((issue.feature == "trigger_type" || issue.feature == "object_trigger_type") && issue.detail == "30") continue;
		if ((issue.feature == "trigger_type" || issue.feature == "object_trigger_type") && issue.detail == "34") continue;
		if ((issue.feature == "trigger_type" || issue.feature == "object_trigger_type") && issue.detail == "36") continue;
		if (issue.feature == "object_triggers") continue;
		if (issue.feature == "object_trigger_type" && (issue.detail == "14" || issue.detail == "26" || issue.detail == "31" || issue.detail == "32" || issue.detail == "33")) continue;
		if (issue.feature == "trigger_type" && (issue.detail == "14" || issue.detail == "31" || issue.detail == "32" || issue.detail == "33")) continue;
		if (issue.feature == "trigger_type" && (issue.detail == "17" || issue.detail == "18")) continue;
		if (experimental_water) {
			if (level.level_version < 21 && issue.feature == "segment_function" && issue.detail == "7") continue;
		}
		if (issue.feature != "embedded_lighting" &&
		    !(issue.feature == "segment_function" && issue.detail == "13")) result.push_back(issue);
	}
	for (const auto &issue : level.unknown) {
		if (issue.feature == "segment_owner_group" && issue.record >= 0 && std::size_t(issue.record) < level.segments.size() &&
		    qualified_team_ownership(level, level.segments[issue.record])) continue;
		// These describe validation stages, not serialized unknown features
		if (issue.feature != "object_dependencies" && issue.feature != "assets" && issue.feature != "runtime_semantics")
			result.push_back(issue);
	}
	for (std::size_t segment = 0; segment < level.segments.size(); ++segment)
		if (segment_is_skybox(level, level.segments[segment]))
			for (int side = 0; side < 6; ++side)
				if (skybox_colored_only_boundary(level, int(segment), side))
					result.push_back({ "skybox colored boundary", int(segment), "untextured fog boundary on side " + std::to_string(side) + " requires source draw-state qualification" });
	for (unsigned index = 0; index < level.objects.size(); ++index) {
		const auto &object = level.objects[index];
		if (waypoints_admitted && authored_waypoint_shape(object)) continue;
		if (disabled_retyped_particle(level, object)) continue;
		if (classic_effect && (object.type == 18 || object.type == 19 || object.type == 20) && !classic_effect_shape(object)) {
			result.push_back({ "effect_object_types", int(index), "classic 7/31 requires source-owned lightning or smoke" });
			continue;
		}
		if (object.render == 11) {
			try {
				(void) prepare_authored_particle(level, object);
			} catch (const std::exception &error) {
				result.push_back({ "effect_particles", int(index), error.what() });
			}
		}
		if (object.render == 12) {
			try {
				(void) prepare_authored_lightning(level, object);
			} catch (const std::exception &error) {
				result.push_back({ "effect_lightning", int(index), error.what() });
			}
		}
		if (object.render == 13) {
			try {
				if (!ambient_sound_shape(object)) throw std::runtime_error("requires a stationary, uncontrolled sound effect object");
				const auto sound = decode_ambient_sound(object);
				if (sound.volume < 0) throw std::runtime_error("requires a nonnegative playback volume");
				// SetSoundSources appends .wav even to an empty authored stem
				(void) named_sound_filename(sound.filename + ".wav");
			} catch (const std::exception &error) {
				result.push_back({ "effect_sounds", int(index), error.what() });
			}
		}
		if (object.type == 19 && !static_explosion_shape(object))
			result.push_back({ "static_explosion", int(index), "requires a stationary single-player object with powerup control and vclip rendering (control 13, movement 0, render 5)" });
		if ((object.type == 18 || object.type == 20) && !ambient_sound_shape(object) && !authored_particle_shape(object) && !authored_lightning_shape(object))
			result.push_back({ "effect_object_types", int(index), "object type " + std::to_string(object.type) + " requires unsupported effect behavior" });
	}
	if (std::any_of(level.objects.begin(), level.objects.end(), [](const Object &object) { return object.type == 16; })) {
		try {
			(void) camera_bindings(level);
		} catch (const std::exception &error) {
			result.push_back({ "camera bindings", -1, error.what() });
		}
	}
	auto limit = [&](bool exceeded, const char *feature, const char *detail) {
		if (exceeded) result.push_back({ feature, -1, detail });
	};
	limit(!supported_xl_layout(level) && !classic_effect, "serialization", "requires an audited XL level/game-data version pair");
	limit(level.level_version >= 27 && volumetric_fog_required(level) && level.fog_settings.size() != 4, "authored fog", "requires four complete authored color/distance records and a capable OpenGL renderer");
	limit(level.walls.size() > DXX_XL_MAX_WALLS, "wall capacity", "more than 2047 walls");
	for (std::size_t i = 0; i < level.walls.size(); ++i) {
		const auto &wall = level.walls[i];
		if (wall.type != 2) continue;
		if (wall.clip < 0) result.push_back({ "door animation", static_cast<int>(i), "door has no wall animation" });
		if (wall.segment < 0 || static_cast<std::size_t>(wall.segment) >= level.segments.size() || wall.side < 0 || wall.side >= 6) continue;
		const int child = level.segments[wall.segment].children[wall.side];
		if (child < 0 || static_cast<std::size_t>(child) >= level.segments.size()) continue;
		const auto &back = level.segments[child];
		for (int side = 0; side < 6; ++side) {
			if (back.children[side] != wall.segment) continue;
			const int other = back.sides[side].wall;
			if (other >= 0 && static_cast<std::size_t>(other) < level.walls.size() && level.walls[other].clip < 0)
				result.push_back({ "door animation", static_cast<int>(i), "opposite wall " + std::to_string(other) + " has no animation for paired door closing" });
			break;
		}
	}
	limit(xl_object_capacity_for_count(level.objects.size()) > DXX_XL_MAX_OBJECTS, "object capacity", ("authored objects require " + std::to_string(xl_object_capacity_for_count(level.objects.size())) + " runtime slots; supported signed-index pool is 32768").c_str());
	limit(level.segments.size() > DXX_XL_MAX_SEGMENTS || level.vertices.size() > DXX_D2_MAX_VERTICES, "geometry capacity", "more than 24576 segments or 36000 vertices");
	limit(level.triggers.size() > DXX_XL_MAX_TRIGGERS, "trigger capacity", "more than 254 triggers");
	limit(countdown_total(0, level.countdown, 0) < 0, "reactor countdown", "difficulty-adjusted duration must fit 0..32767 whole seconds");
	const auto countdown_action = [&](const Trigger &action, int index, const char *kind) {
		if (action.type == 25 && countdown_total(action.time, level.countdown, 0) < 0)
			result.push_back({ kind, index, "countdown duration must fit 0..32767 whole seconds; action time is seconds, not delay milliseconds" });
	};
	for (std::size_t i = 0; i < level.triggers.size(); ++i) countdown_action(level.triggers[i], int(i), "trigger countdown");
	for (std::size_t i = 0; i < level.object_trigger_records.size(); ++i) countdown_action(level.object_trigger_records[i].action, int(i), "object trigger countdown");
	const auto seismic_action = [&](const Trigger &action, int index, const char *kind) {
		if (action.type == 36 && action.time > 32767)
			result.push_back({ kind, index, "positive mine-shake time exceeds the 32767-second admission limit" });
	};
	for (std::size_t i = 0; i < level.triggers.size(); ++i) seismic_action(level.triggers[i], int(i), "trigger seismic");
	for (std::size_t i = 0; i < level.object_trigger_records.size(); ++i) seismic_action(level.object_trigger_records[i].action, int(i), "object trigger seismic");
	const auto texture_action = [&](const Trigger &action, int index, const char *kind) {
		if (action.type != 19 || action.targets.empty()) return;
		const auto change = texture_change(action.value);
		if (change.base >= 910 || change.overlay >= 910)
			result.push_back({ kind, index, "texture change references an unsupported base/overlay ID " + std::to_string(change.base) + "/" + std::to_string(change.overlay) });
	};
	for (std::size_t i = 0; i < level.triggers.size(); ++i) texture_action(level.triggers[i], int(i), "trigger texture");
	for (std::size_t i = 0; i < level.object_trigger_records.size(); ++i) texture_action(level.object_trigger_records[i].action, int(i), "object trigger texture");
	limit(level.matcens.size() > DXX_XL_MAX_ROBOT_CENTERS, "generator capacity", "robot center count exceeds the 32-bit XL readiness mask");
	limit(level.equipment.size() > 128, "equipment capacity", "more than 128 equipment makers");
	limit(!level.equipment.empty() && !equipment_layout(level), "equipment layout", "equipment makers require an audited profile");
	const auto producers = producer_layout(level);
	limit(producers.robots.size() > level.matcens.size(), "generator assignment", "robotmaker segment has no disk row after source initialization");
	limit(producers.equipment.size() != level.equipment.size(), "equipment assignment", "equipment segments and disk rows differ after source initialization");
	int stations = 0;
	for (std::size_t i = 0; i < level.segments.size(); ++i) {
		const int function = producer_function(level.segments[i]);
		// Equipment stays in the XL inventory. Only native stations occupy
		// a slot here, including reactors. Robot creator tags keep seven bits.
		if (function == 4 && stations >= DXX_MATCEN_STATION_LIMIT)
			result.push_back({ "generator assignment", static_cast<int>(i), "robot station exceeds the creator tag range" });
		if (function >= 1 && function <= 4) ++stations;
	}
	limit(stations > DXX_XL_MAX_STATIONS, "generator assignment", "too many native stations");
	limit(level.object_triggers < 0 || static_cast<std::size_t>(level.object_triggers) != level.object_trigger_records.size(), "object triggers", "declared records and inspected owners differ");
	limit(level.object_trigger_records.size() > DXX_XL_MAX_TRIGGERS, "object trigger capacity", "more than 254 object-attached actions");
	for (std::size_t i = 0; i < level.object_trigger_records.size(); ++i) {
		const auto &record = level.object_trigger_records[i];
		const auto &action = record.action;
		const auto block = [&](bool condition, const char *detail) { if (condition) result.push_back({ "object triggers", static_cast<int>(i), detail }); };
		if (action.type == 26) {
			// Damage-only spawn actions on powerups cannot fire: pickup/removal is
			// not a damage event, and the pinned source only gates from boss objects.
			const bool inert_powerup = record.object >= 0 && static_cast<std::size_t>(record.object) < level.objects.size() &&
			                           level.objects[record.object].type == 7 && !(action.flags & 128);
			block(record.object >= 0 && (static_cast<std::size_t>(record.object) >= level.objects.size() ||
			                             (level.objects[record.object].type != 2 && !inert_powerup)),
			      "spawn-bot action requires a robot boss owner");
			if (!action.targets.empty()) {
				const int segment = action.targets[0][0];
				block(segment >= 0 && (static_cast<std::size_t>(segment) >= level.segments.size() || level.segments[segment].function != 4), "spawn-bot selection target must be a robotmaker segment or negative for arbitrary selection");
			}
		}
		if (action.type == 31)
			for (int target : object_chain_targets(level, action)) {
				const auto &child = level.triggers[target];
				if (child.type == 14 && child.targets.size() > 1)
					block(std::all_of(child.targets.begin(), child.targets.end(), [&](const auto &link) { return link[0] == child.targets[0][0]; }), "object master teleport child requires distinct destination segments");
			}
		if (record.object >= 0 && static_cast<std::size_t>(record.object) < level.objects.size()) {
			const int type = level.objects[record.object].type;
			block(type != 2 && type != 3 && type != 7 && type != 8 && type != 9 && !qualified_camera_binding(level, record), "owner type has no qualified singleplayer event lifecycle");
		}
		if (action.type == 14 && action.targets.size() > 1) {
			block(std::all_of(action.targets.begin(), action.targets.end(), [&](const auto &target) { return target[0] == action.targets[0][0]; }), "multiple teleport links require distinct destination segments to avoid reference retry deadlock");
		}
		if (action.type == 0 || action.type == 1 || (action.type >= 5 && action.type <= 11)) {
			for (const auto &target : action.targets) {
				if (target[0] < 0 || static_cast<std::size_t>(target[0]) >= level.segments.size() || target[1] < 0 || target[1] >= 6) {
					block(true, "invalid geometric action target");
					break;
				}
				const auto wall = level.segments[target[0]].sides[target[1]].wall;
				// Source DoLink and DoChangeWalls skip an absent wall, preserving later links
				if ((action.type == 0 || (action.type >= 9 && action.type <= 11)) && wall == -1) continue;
				if (wall < 0 || static_cast<std::size_t>(wall) >= level.walls.size()) {
					block(true, "wall action target lacks a wall");
					break;
				}
			}
		}
	}
	return result;
}

std::string blocker_message(const std::vector<Issue> &blockers)
{
	std::ostringstream message;
	for (std::size_t i = 0; i < blockers.size() && i < 4; ++i) {
		if (i) message << '\n';
		message << blockers[i].feature;
		if (blockers[i].record >= 0) message << " at record " << blockers[i].record;
		message << ": " << blockers[i].detail;
	}
	if (blockers.size() > 4) message << "\n"
		                             << blockers.size() - 4 << " additional unsupported requirements";
	return message.str();
}
} // namespace xl_compat
