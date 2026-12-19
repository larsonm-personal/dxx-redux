#ifndef DXX_XL_COMPAT_INVENTORY_H
#define DXX_XL_COMPAT_INVENTORY_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#ifdef _MSC_VER
#pragma pack(push, 8)
#endif

namespace xl_compat
{

using Bytes = std::vector<std::uint8_t>;

struct Issue {
	std::string feature;
	int record;
	std::string detail;
};

// Pinned XL sideVertIndex, also the classic Redux side order
inline constexpr std::array<std::array<int, 4>, 6> classic_side_corners{ { { 7, 6, 2, 3 }, { 0, 4, 7, 3 }, { 0, 1, 5, 4 }, { 2, 6, 5, 1 }, { 4, 5, 6, 7 }, { 3, 2, 1, 0 } } };

struct Side {
	int wall = -1;
	int texture = -1;
	int overlay = -1;
	// CSide::Read wraps the authored base index after decoding the overlay flag.
	// Keep the authored value for inspection and the -1 sentinel for open portals.
	int base_texture() const
	{
		return texture % 910;
	}
	std::array<int, 12> uvl{};
	// Serialized local vertex slots for v25+, with trailing 255 for absent corners
	std::array<int, 4> corners{};
};

struct Segment {
	int owner, group;
	std::array<int, 6> children;
	std::array<int, 8> vertices;
	std::array<Side, 6> sides;
	int function, producer, value, flags, light;
	int properties = 0;
	std::array<int, 2> damage{};
	// DLE 1.13.4 stores intensity and RGB after static light in format 30
	std::array<int, 4> ambient_light{ 0, 255, 255, 255 };
};

enum SegmentProperty {
	segment_water = 1,
	segment_lava = 2,
	segment_blocked = 4,
	segment_no_damage = 8,
	segment_outdoors = 16,
	segment_light_fog = 32,
	segment_dense_fog = 64
};

// XL v21 separates properties from function; legacy combined IDs must not leak
// into modern team functions. This decodes semantics, not runtime admission
inline int segment_property_bits(int level_version, const Segment &segment)
{
	if (level_version >= 21) return segment.properties;
	switch (segment.function) {
		case 7: return segment_water;
		case 8: return segment_lava;
		case 12:
		case 14: return segment_blocked;
		case 13: return segment_no_damage;
		case 16: return segment_outdoors;
		default: return 0;
	}
}

struct Color {
	int index;
	std::array<double, 3> rgb;
};

struct Trigger {
	int type, flags, value, time;
	std::vector<std::array<int, 2>> targets;
};

struct ObjectTrigger {
	Trigger action;
	int object = -1;
	// Retained legacy fields; XL rebuilds owner groups instead of following links
	int previous = -1, next = -1;
};

constexpr unsigned wall_render_additive = 4;
constexpr int colored_wall_type = 8;
struct Wall {
	int segment, side, hitpoints, linked_wall;
	int type, flags, state, trigger, clip, keys, controlling_trigger, cloak;
};

struct Section {
	std::string name;
	int offset, count, declared_size;
};

struct Object {
	int type, id, control, movement, render, flags, segment;
	int reader_id = -1, reader_render = -1;
	int reader_type = -1;
	int multiplayer = 0;
	// Sound mode and the two interval fields following the enabled byte
	std::array<int, 3> sound_interval{ 0, 150, 50 };
	std::size_t source_offset = 0, source_end = 0;
	std::array<int, 3> position, last_position;
	std::array<int, 9> orientation;
	int size, shields, contains_type, contains_id, contains_count;
	std::vector<int> movement_data, control_data, render_data;
};

struct Inventory {
	int level_version = 0, game_version = 0;
	int mine_offset = 0, game_offset = 0;
	int flicker_offset = 0;
	int object_triggers = 0;
	std::vector<int> object_trigger_heads;
	std::vector<ObjectTrigger> object_trigger_records;
	std::vector<std::array<int, 2>> object_trigger_sparse_heads;
	std::string palette, level_name;
	std::vector<std::string> model_names;
	int countdown = 0, reactor_strength = 0, secret_return_segment = 0;
	std::array<int, 9> secret_return_orientation{};
	std::vector<std::array<int, 5>> flicker_lights;
	int reactor_authored_count = 0;
	std::vector<std::array<int, 2>> reactor_targets;
	std::vector<std::array<int, 6>> matcens;
	std::vector<std::array<int, 6>> equipment;
	std::vector<std::array<int, 4>> light_indices;
	std::vector<std::array<int, 7>> delta_lights;
	// v27 stores four RGB byte triples and a distance byte in units of 20
	std::vector<std::array<int, 4>> fog_settings;
	std::vector<std::array<int, 3>> vertices;
	std::vector<Segment> segments;
	std::vector<Color> vertex_colors, side_colors, texture_colors;
	std::vector<Wall> walls;
	std::vector<Object> objects;
	std::vector<Trigger> triggers;
	std::vector<Section> sections;
	std::vector<Issue> unsupported, unknown;
	// Audited preserved data which is neither an unknown feature nor an admission grant
	std::vector<Issue> observations;
};

// Audited modern record layouts; individual geometry, feature and asset gates remain
inline bool modern_level_version(int version)
{
	return (version >= 21 && version <= 23) || (version >= 25 && version <= 27) || version == 30 || version == 31;
}
inline bool recognized_extended_level_version(int version)
{
	return version == 10 || version == 11 || version == 15 || (version >= 17 && version <= 19) || modern_level_version(version);
}
inline bool modern_runtime_layout(const Inventory &level)
{
	return level.game_version == 40 && modern_level_version(level.level_version);
}

inline bool legacy_level10_layout(const Inventory &level)
{
	return level.level_version == 10 && level.game_version == 31;
}

inline bool legacy_team_room_layout(const Inventory &level)
{
	return legacy_level10_layout(level) || (level.level_version == 17 && level.game_version == 36);
}

inline bool legacy_game35_layout(const Inventory &level)
{
	return level.level_version == 17 && level.game_version == 35;
}

inline bool qualified_team_ownership(const Inventory &level, const Segment &segment)
{
	// The pinned geometry reader uses the same signed owner/group bytes in
	// modern layouts. Consumers of ownership run only in Entropy multiplayer.
	const bool layout = legacy_team_room_layout(level) || modern_runtime_layout(level);
	return layout && (segment.owner == 1 || segment.owner == 2) && segment.group >= -1;
}

inline bool segment_is_skybox(const Inventory &level, const Segment &segment)
{
	return (level.level_version >= 21 && segment.function == 10) || (legacy_game35_layout(level) && segment.function == 14);
}

inline bool early_colored_wall_layout(const Inventory &level)
{
	return level.level_version == 11 && level.game_version == 31;
}

inline bool supported_xl_layout(const Inventory &level)
{
	return legacy_level10_layout(level) || early_colored_wall_layout(level) || legacy_game35_layout(level) || (level.level_version == 15 && (level.game_version == 33 || level.game_version == 34)) ||
	       ((level.level_version == 17 || level.level_version == 18) && level.game_version == 36) ||
	       (level.level_version == 19 && level.game_version == 40) || modern_runtime_layout(level);
}

// Pinned CLightDelta::Read validity; raw serialized fields remain unchanged
inline bool valid_light_delta(const Inventory &level, const std::array<int, 7> &row)
{
	return row[0] >= 0 && static_cast<std::size_t>(row[0]) < level.segments.size() && row[1] >= 0 && row[1] < 6;
}

// Inspection is not admission: even a decoded file is not approved for gameplay
// Unsupported version combinations and malformed data throw std::runtime_error
Inventory inspect_level(const Bytes &bytes);
// Resource admission also inspects native D2 members advertised by XL missions
Inventory inspect_mission_level(const Bytes &bytes);
// ReadColor registration predicate used by method-0 ambient reconstruction
bool has_registered_colors(const Inventory &inventory);
std::string inventory_json(const Inventory &inventory);
std::string json_string(const std::string &value);

struct Member {
	std::string name;
	Bytes bytes;
};
std::vector<Member> read_hog(const Bytes &bytes);

} // namespace xl_compat
#ifdef _MSC_VER
#pragma pack(pop)
#endif
#endif
