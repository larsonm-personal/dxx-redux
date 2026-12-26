#include "inventory.h"
#include "hog.h"
#include "capacity.h"
#include "trigger_flags.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <set>
#include <stdexcept>

namespace xl_compat
{
namespace
{

// Layout reference: D2X-XL 11038eb53dd86f3bcdc027dddd3f93c60f02536e
// gameio/loadgeometry.cpp, gameio/loadobjects.cpp, main/segment.cpp, main/side.cpp
// 17/36 checked against arbruijn/d2x-xl@2576a98b5de310e3ac7c9777df2677d1627b8bae
// and the hash-pinned original Observatory archive
// Bounded inspection pairs, not arbitrary XL or gameplay admission
class Reader
{
	const Bytes &data;
	std::size_t cursor, end;

  public:
	Reader(const Bytes &bytes, std::size_t start, std::size_t limit) : data(bytes), cursor(start), end(limit)
	{
		if (start > limit || limit > bytes.size()) fail("invalid section bounds");
	}
	[[noreturn]] void fail(const std::string &why) const
	{
		throw std::runtime_error("offset " + std::to_string(cursor) + ": " + why);
	}
	std::size_t position() const
	{
		return cursor;
	}
	void skip(std::size_t count)
	{
		if (count > end - cursor) fail("truncated section");
		cursor += count;
	}
	std::uint64_t unsigned_value(unsigned count)
	{
		const auto start = cursor;
		skip(count);
		std::uint64_t value = 0;
		for (unsigned i = 0; i < count; ++i) value |= std::uint64_t(data[start + i]) << (8 * i);
		return value;
	}
	int u8()
	{
		return static_cast<int>(unsigned_value(1));
	}
	int s8()
	{
		const int value = u8();
		return value < 128 ? value : value - 256;
	}
	int u16()
	{
		return static_cast<int>(unsigned_value(2));
	}
	int s16()
	{
		const int value = u16();
		return value < 32768 ? value : value - 65536;
	}
	int s32()
	{
		const auto value = unsigned_value(4);
		return static_cast<int>(value <= 0x7fffffff ? static_cast<std::int64_t>(value) : static_cast<std::int64_t>(value) - 0x100000000LL);
	}
	double f64()
	{
		const auto bits = unsigned_value(8);
		double value;
		static_assert(sizeof(value) == sizeof(bits), "64-bit double required");
		std::memcpy(&value, &bits, sizeof(value));
		if (!std::isfinite(value)) fail("non-finite color");
		return value;
	}
	std::string line(std::size_t maximum)
	{
		std::string value;
		for (std::size_t i = 0; i < maximum; ++i) {
			const auto c = u8();
			if (c == 0 || c == '\n') return value;
			value += static_cast<char>(c);
		}
		fail("unterminated string");
	}
	std::string fixed_string(std::size_t size)
	{
		std::string value;
		bool ended = false;
		for (std::size_t i = 0; i < size; ++i) {
			const auto c = u8();
			if (!c) ended = true;
			if (!ended) value += static_cast<char>(c);
		}
		return value;
	}
};

void require(bool condition, const std::string &message)
{
	if (!condition) throw std::runtime_error(message);
}

void issue(std::vector<Issue> &list, const std::string &feature, int record, const std::string &detail)
{
	list.push_back({ feature, record, detail });
}

using LightFaces = std::set<std::array<int, 2>>;

LightFaces authored_light_targets(const Inventory &level)
{
	LightFaces faces(level.reactor_targets.begin(), level.reactor_targets.end());
	for (const auto &flicker : level.flicker_lights) faces.insert({ flicker[0], flicker[1] });
	for (const auto &trigger : level.triggers) faces.insert(trigger.targets.begin(), trigger.targets.end());
	for (const auto &record : level.object_trigger_records)
		faces.insert(record.action.targets.begin(), record.action.targets.end());
	return faces;
}

bool inert_light_source(const Inventory &level, const LightFaces &targets, int segment, int side)
{
	// ChangeLight only visits rows matching the requested geometry face.
	if (segment < 0 || static_cast<std::size_t>(segment) >= level.segments.size() || side < 0 || side >= 6) return true;
	const auto &room = level.segments[segment];
	const int child = room.children[side];
	if (child < 0 || static_cast<std::size_t>(child) >= level.segments.size()) return false;
	auto open = [&](int n, int s) {
		const auto &face = level.segments[n].sides[s];
		return face.wall == -1 && face.texture == -1 && face.overlay == -1 && !targets.count({ n, s });
	};
	if (!open(segment, side)) return false;
	// A two-sided, untextured open portal has no destructible overlay or wall.
	const auto &other = level.segments[child];
	int connections = 0;
	for (int s = 0; s < 6; ++s)
		if (other.children[s] == segment) {
			if (!open(child, s)) return false;
			++connections;
		}
	return connections == 1;
}

void read_colors(Reader &r, std::vector<Color> &colors, std::size_t count, bool floating)
{
	colors.reserve(count);
	for (std::size_t i = 0; i < count; ++i) {
		Color c;
		c.index = r.u8();
		for (auto &component : c.rgb) component = floating ? r.f64() : double(r.s32()) / 2147483647.0;
		colors.push_back(c);
	}
}

const Section &section(const Inventory &out, const char *name)
{
	for (const auto &s : out.sections)
		if (s.name == name) return s;
	throw std::runtime_error(std::string("missing section ") + name);
}

std::size_t section_end(const Inventory &out, const Section &s, std::size_t file_size)
{
	auto end = file_size;
	for (const auto &next : out.sections)
		if (next.offset > s.offset) end = std::min(end, static_cast<std::size_t>(next.offset));
	return end;
}

Reader section_reader(const Bytes &bytes, const Inventory &out, const Section &s, std::size_t record_size)
{
	require(s.offset >= out.game_offset, s.name + ": missing or invalid offset");
	const auto end = section_end(out, s, bytes.size());
	require(static_cast<std::size_t>(s.offset) <= end, s.name + ": invalid section extent");
	require(static_cast<std::size_t>(s.count) <= (end - s.offset) / record_size, s.name + ": count exceeds section extent");
	return Reader(bytes, s.offset, end);
}

template <class T, std::size_t N>
void array_json(std::ostream &s, const std::array<T, N> &values)
{
	s << '[';
	for (std::size_t i = 0; i < N; ++i) {
		if (i) s << ", ";
		s << values[i];
	}
	s << ']';
}

template <std::size_t N>
void rows_json(std::ostream &s, const char *name, const std::vector<std::array<int, N>> &rows)
{
	s << ",\n  " << json_string(name) << ": [";
	for (std::size_t i = 0; i < rows.size(); ++i) {
		if (i) s << ',';
		s << "\n    ";
		array_json(s, rows[i]);
	}
	s << (rows.empty() ? "]" : "\n  ]");
}

void issues_json(std::ostream &s, const std::vector<Issue> &issues)
{
	s << '[';
	for (std::size_t i = 0; i < issues.size(); ++i) {
		if (i) s << ',';
		const auto &v = issues[i];
		s << "\n    {\"feature\": " << json_string(v.feature) << ", \"record\": " << v.record
		  << ", \"detail\": " << json_string(v.detail) << '}';
	}
	s << (issues.empty() ? "]" : "\n  ]");
}

// PLVL 31/40 stores 50 segment IDs followed by 50 side IDs. Native
// actions still have ten links. Never drop an active link to fit the table.
struct TargetTable {
	std::array<int, 10> segments{}, sides{};
	TargetTable(Reader &r, bool wide)
	{
		for (auto *column : { &segments, &sides }) {
			for (auto &v : *column) v = r.s16();
			if (wide) r.skip(40 * 2);
		}
	}
};

Trigger read_trigger(Reader &r, Inventory &out, int index, int segment_count, bool attached)
{
	Trigger t{};
	t.type = r.u8();
	t.flags = attached ? r.u16() : r.u8();
	const int count = r.u8();
	r.skip(1);
	require(count <= 10, "invalid trigger target count " + std::to_string(index));
	require(t.type != 28 || count > 0, "spawn-point action requires a destination at trigger " + std::to_string(index));
	t.value = r.s32();
	t.time = r.s32();
	const auto [segments, sides] = TargetTable(r, out.level_version == 31);
	const std::string prefix = attached ? "object_" : "";
	for (int j = 0; j < count; ++j) {
		// D2X-XL's target reader drops invalid wall links before an open-wall
		// action can run, including object-attached open-wall actions. Preserve
		// the source in the archive and keep the remaining targets in order.
		if (t.type == 9 && sides[j] >= 0 &&
		    (segments[j] < 0 || segments[j] >= segment_count || sides[j] >= 6)) {
			issue(out.observations, "ignored_invalid_open_wall_target", index,
			      "link " + std::to_string(j) + " " + std::to_string(segments[j]) + "/" + std::to_string(sides[j]));
			continue;
		}
		// Object teleports use only the segment; their serialized side is inert
		if (attached && t.type == 14) require(segments[j] >= 0 && segments[j] < segment_count, "invalid object action destination " + std::to_string(index));
		else if (attached && t.type == 26 && j == 0) require(segments[j] < segment_count, "invalid spawn-bot selection destination " + std::to_string(index));
		else if (t.type <= 15 || t.type == 19 || t.type == 28 || t.type == 31) require(segments[j] >= 0 && segments[j] < segment_count && sides[j] >= 0 && sides[j] < 6, "invalid trigger target " + std::to_string(index));
		if (t.type == 32 || t.type == 33) {
			if (sides[j] < 0) issue(out.unsupported, prefix + "effect_trigger_target", index, "enable/disable effect-object targets require effect runtime support");
			else require(segments[j] >= 0 && segments[j] < segment_count && sides[j] < 6, "invalid trigger target " + std::to_string(index));
		}
		t.targets.push_back({ segments[j], sides[j] });
	}
	if (t.type > 13) issue(out.unsupported, prefix + "trigger_type", index, std::to_string(t.type));
	if (t.flags & ~trigger_flags_mask) issue(out.unsupported, prefix + "trigger_flags", index, std::to_string(t.flags));
	return t;
}
} // namespace

static Inventory read_level_inventory(const Bytes &bytes, bool allow_classic)
{
	Inventory out;
	Reader header(bytes, 0, bytes.size());
	require(header.s32() == 0x504c564c, "not a PLVL level");
	out.level_version = header.s32();
	const bool classic = allow_classic && out.level_version >= 6 && out.level_version <= 8;
	require(classic || recognized_extended_level_version(out.level_version), "unsupported level version " + std::to_string(out.level_version));
	out.mine_offset = header.s32();
	out.game_offset = header.s32();
	require(out.mine_offset >= 16 && out.game_offset > out.mine_offset && static_cast<std::size_t>(out.game_offset) < bytes.size(), "invalid mine/game offsets");

	Reader game(bytes, out.game_offset, bytes.size());
	require(game.u16() == 0x6705, "invalid game data signature");
	out.game_version = game.u16();
	// The classic mine header and game tables have independent versions.
	// Version 32 keeps the serialized game records used by version 31.
	const bool native_tables = classic && (out.game_version == 32 || (out.level_version >= 7 && out.game_version == 31));
	require(native_tables || supported_xl_layout(out),
	        "unsupported level/game version pair " + std::to_string(out.level_version) + "/" + std::to_string(out.game_version));
	game.skip(31);
	const char *section_names[] = { "objects", "walls", "doors", "triggers", "links", "reactor", "matcens", "light_indices", "delta_lights", "equipment" };
	const unsigned section_count = out.level_version >= 17 ? 10 : 9;
	for (unsigned i = 0; i < section_count; ++i) {
		const auto *name = section_names[i];
		Section s{ name, game.s32(), game.s32(), game.s32() };
		require(s.count >= 0 && s.count <= 1000000, s.name + ": invalid count");
		require(s.offset >= -1 && (s.offset == -1 || static_cast<std::size_t>(s.offset) <= bytes.size()), s.name + ": invalid offset");
		require(!s.count || (s.offset >= out.game_offset && static_cast<std::size_t>(s.offset) < bytes.size()), s.name + ": missing data");
		out.sections.push_back(s);
	}
	if (out.level_version >= 27)
		for (int i = 0; i < 4; ++i) out.fog_settings.push_back({ game.u8(), game.u8(), game.u8(), game.u8() });
	out.level_name = game.line(256);
	const int model_count = game.u16();
	if (model_count == 0x614d || model_count == 0x5547 || model_count == 0x5053) {
		issue(out.unknown, "model_name_marker", -1, std::to_string(model_count));
	} else {
		require(model_count <= 1000, "model name count exceeds inspection limit");
		for (int i = 0; i < model_count; ++i) out.model_names.push_back(game.fixed_string(13));
	}
	for (const auto &s : out.sections) {
		if (s.count) require(static_cast<std::size_t>(s.offset) >= game.position(), s.name + ": overlaps game header");
	}

	Reader extra(bytes, 16, out.mine_offset);
	if (out.level_version >= 8) extra.skip(7);
	out.palette = extra.line(256);
	out.countdown = extra.s32();
	out.reactor_strength = extra.s32();
	// In version 6 the secret return follows the reactor strength directly.
	if (out.level_version >= 7) out.flicker_offset = static_cast<int>(extra.position());
	const int flickers = out.level_version >= 7 ? extra.s32() : 0;
	require(flickers >= 0 && flickers <= 100000, "invalid flicker count");
	for (int i = 0; i < flickers; ++i) out.flicker_lights.push_back({ extra.s16(), extra.s16(), extra.s32(), extra.s32(), extra.s32() });
	out.secret_return_segment = extra.s32();
	for (auto &v : out.secret_return_orientation) v = extra.s32();
	if (extra.position() != static_cast<std::size_t>(out.mine_offset)) issue(out.unknown, "header_trailing_bytes", -1, std::to_string(out.mine_offset - extra.position()));

	Reader mine(bytes, out.mine_offset, out.game_offset);
	const int compiled_version = mine.u8();
	// Both native readers treat this byte as advisory on classic mines.
	// The engine reserves one value for an internal wide-wall translation.
	if (compiled_version != 0) {
		const bool advisory = classic && compiled_version != DXX_XL_WIDE_WALL_MINE;
		issue(advisory ? out.observations : out.unknown, "compiled_mine_version", -1, std::to_string(compiled_version));
	}
	// Version 28 widened the vertex count and references. Per-room
	// ambient light and interval sound fields follow in version 30.
	const bool wide_vertices = out.level_version >= 28;
	const int vertex_count = wide_vertices ? mine.s32() : mine.s16();
	const int segment_count = wide_vertices ? mine.u16() : mine.s16();
	// The native mine and its translated vertex and child tables use signed shorts
	if (wide_vertices) require(vertex_count <= 32767 && segment_count <= 32767, "wide geometry exceeds native signed index capacity");
	require(vertex_count > 0 && segment_count > 0, "invalid geometry counts");
	require(out.secret_return_segment >= 0 && out.secret_return_segment < segment_count, "invalid secret return segment");
	for (const auto &f : out.flicker_lights) require(f[0] >= 0 && f[0] < segment_count && f[1] >= 0 && f[1] < 6, "invalid flicker target");
	for (int i = 0; i < vertex_count; ++i) out.vertices.push_back({ mine.s32(), mine.s32(), mine.s32() });
	const bool byte_wall_references = out.level_version < 13;
	for (int i = 0; i < segment_count; ++i) {
		Segment seg{};
		seg.owner = classic ? -1 : mine.s8();
		seg.group = classic ? -1 : mine.s8();
		const int flags = mine.u8();
		// Bit 6 is the legacy special-data marker, ignored for level versions > 5
		require((flags & 0x80) == 0, "unknown segment child flags at " + std::to_string(i));
		for (int side = 0; side < 6; ++side) {
			seg.children[side] = flags & (1 << side) ? mine.s16() : -1;
			require(seg.children[side] >= -2 && seg.children[side] < segment_count, "invalid child at segment " + std::to_string(i));
		}
		for (auto &v : seg.vertices) {
			if (wide_vertices) {
				const auto index = mine.unsigned_value(4);
				// Normalize only the eight reserved 32-bit deleted-slot encodings
				require(index < static_cast<unsigned>(vertex_count) || index >= 0xfffffff8u, "invalid wide vertex at segment " + std::to_string(i));
				v = int(index & 0xffffu);
			} else v = mine.u16();
			require(v < vertex_count || (out.level_version >= 25 && v >= 0xfff8), "invalid vertex at segment " + std::to_string(i));
		}
		if (std::any_of(seg.vertices.begin(), seg.vertices.end(), [](int vertex) { return vertex >= 0xfff8; }))
			issue(out.unsupported, "segment_geometry", i, "deleted vertex slots require XL non-hexahedral geometry");
		const int wall_flags = mine.u8();
		require((wall_flags & 0xc0) == 0, "unknown wall mask at segment " + std::to_string(i));
		for (int side = 0; side < 6; ++side) {
			auto &s = seg.sides[side];
			if (wall_flags & (1 << side)) {
				s.wall = byte_wall_references ? mine.u8() : mine.u16();
				if (s.wall == (byte_wall_references ? 255 : 65535)) s.wall = -1;
				require(s.wall < section(out, "walls").count, "invalid wall reference at segment " + std::to_string(i));
			}
		}
		for (int side = 0; side < 6; ++side) {
			auto &s = seg.sides[side];
			s.corners = classic_side_corners[side];
			if (out.level_version >= 25) {
				bool absent = false;
				for (auto &corner : s.corners) {
					corner = mine.u8();
					if (corner == 255) absent = true;
					else {
						require(!absent && corner < 8, "invalid side corner at segment " + std::to_string(i) + " side " + std::to_string(side));
						require(seg.vertices[corner] < vertex_count, "side references deleted vertex at segment " + std::to_string(i) + " side " + std::to_string(side));
					}
				}
				if (s.corners != classic_side_corners[side])
					issue(out.unsupported, "side_geometry", i * 6 + side, "explicit corner mapping requires XL geometry semantics");
			}
			if (seg.children[side] != -1 && s.wall == -1) continue;
			const int texture = mine.u16();
			s.texture = texture & 0x7fff;
			s.overlay = texture & 0x8000 ? mine.u16() : 0;
			if ((s.overlay & 0x3fff) >= 910) issue(out.unknown, "texture_id", i, std::to_string(s.texture) + "/" + std::to_string(s.overlay));
			for (int v = 0; v < 4; ++v) {
				s.uvl[v * 3] = mine.s16();
				s.uvl[v * 3 + 1] = mine.s16();
				s.uvl[v * 3 + 2] = mine.u16();
			}
		}
		// Accept both source neutral states for singleplayer without erasing their identity
		if (seg.owner != -1 && seg.owner != 0) issue(out.unknown, "segment_owner_group", i, std::to_string(seg.owner) + "/" + std::to_string(seg.group));
		if (seg.group != -1) issue(out.observations, "segment_group", i, std::to_string(seg.group));
		out.segments.push_back(seg);
	}
	const bool qualified_reserved_segment_flags = classic || early_colored_wall_layout(out) || legacy_game35_layout(out) || (out.level_version == 15 && out.game_version == 34) ||
	                                              ((out.level_version == 17 || out.level_version == 18) && out.game_version == 36) ||
	                                              ((out.level_version == 19 || out.level_version == 21) && out.game_version == 40);
	for (int i = 0; i < segment_count; ++i) {
		auto &seg = out.segments[i];
		seg.function = mine.u8();
		seg.producer = out.level_version >= 24 ? mine.s16() : mine.s8();
		seg.value = out.level_version >= 24 ? mine.s16() : mine.s8();
		seg.flags = mine.u8();
		if (out.level_version >= 21) {
			seg.properties = mine.u8();
			seg.damage = { mine.s16(), mine.s16() };
			if (seg.properties & ~(segment_water | segment_lava | segment_blocked | segment_no_damage | segment_outdoors | segment_light_fog | segment_dense_fog)) issue(out.unsupported, "segment_properties", i, std::to_string(seg.properties));
			if (seg.damage[0] || seg.damage[1]) issue(out.unsupported, "segment_damage", i, std::to_string(seg.damage[0]) + "/" + std::to_string(seg.damage[1]));
		}
		seg.light = mine.s32();
		if (out.level_version >= 30)
			for (auto &component : seg.ambient_light) component = mine.u8();
		if (seg.function == 2 || seg.function > 6) issue(out.unsupported, out.level_version >= 21 ? "segment_function_v21" : "segment_function", i, std::to_string(seg.function));
		if (seg.flags & ~3) {
			// Pinned source consumes only ambient bits 0/1 in these audited profiles
			if (qualified_reserved_segment_flags)
				issue(out.observations, "reserved_segment_flags", i, std::to_string(seg.flags));
			else issue(out.unknown, "segment_flags", i, std::to_string(seg.flags));
		}
	}
	if (!classic) {
		read_colors(mine, out.vertex_colors, vertex_count, out.level_version <= 14);
		read_colors(mine, out.side_colors, static_cast<std::size_t>(segment_count) * 6, out.level_version <= 13);
		// The original 10/31 release ends the mine after its complete side color table.
		if (legacy_level10_layout(out))
			require(mine.position() == static_cast<std::size_t>(out.game_offset), "legacy 10/31 side colors must end at the game data offset");
		else
			read_colors(mine, out.texture_colors, 910, out.level_version <= 15);
	}
	if (mine.position() != static_cast<std::size_t>(out.game_offset)) issue(out.unknown, "mine_trailing_bytes", -1, std::to_string(out.game_offset - mine.position()));

	const bool wide_targets = out.level_version == 31;
	const auto &walls = section(out, "walls");
	if (walls.count) {
		auto r = section_reader(bytes, out, walls, wide_targets ? 26 : out.game_version == 40 ? 25
		                                                                                      : 24);
		for (int i = 0; i < walls.count; ++i) {
			Wall w{ r.s32(), r.s32(), r.s32(), r.s32(), r.u8(), out.game_version == 40 ? r.u16() : r.u8(), r.u8(), wide_targets ? r.u16() : r.u8(), r.s8(), r.u8(), r.s8(), r.u8() };
			if (wide_targets) {
				if (w.trigger == 0xffff) w.trigger = 255;
				else require(w.trigger < DXX_XL_MAX_TRIGGERS, "wide wall trigger exceeds native capacity");
			}
			require(w.segment >= 0 && w.segment < segment_count && w.side >= 0 && w.side < 6, "invalid wall location " + std::to_string(i));
			require(w.linked_wall >= -1 && w.linked_wall < walls.count, "invalid linked wall " + std::to_string(i));
			require(w.trigger == 255 || w.trigger < section(out, "triggers").count, "invalid wall trigger " + std::to_string(i));
			if (w.flags > 255) issue(out.unsupported, "wall_flags", i, std::to_string(w.flags));
			if (w.type > 7) issue(out.unsupported, "wall_type", i, std::to_string(w.type));
			if (w.flags & wall_render_additive) issue(out.unsupported, "additive_wall_rendering", i, std::to_string(w.flags));
			if (w.state > 6) issue(out.unsupported, "wall_state", i, std::to_string(w.state));
			// XL keeps an unsigned byte; exact color checks and robot masks differ
			if (w.keys & ~15) issue(out.observations, "nonstandard_wall_keys", i, std::to_string(w.keys));
			out.walls.push_back(w);
		}
	}
	const auto &reactor = section(out, "reactor");
	const auto &triggers = section(out, "triggers");
	// XL ReadTriggerInfo clears object-trigger ownership before the offset test.
	// An absent section therefore has no wall or object triggers
	if (triggers.offset >= 0) {
		auto r = section_reader(bytes, out, triggers, wide_targets ? 212 : 52);
		for (int i = 0; i < triggers.count; ++i) out.triggers.push_back(read_trigger(r, out, i, segment_count, false));
		out.object_triggers = out.game_version >= 33 ? r.s32() : 0;
		require(out.object_triggers >= 0, "negative object trigger count");
		const auto end = section_end(out, triggers, bytes.size());
		const auto remaining = end - r.position();
		if (out.object_triggers) {
			const auto width = wide_targets ? 215u : out.game_version >= 40 ? 55u
			                                                                : 59u;
			require(static_cast<std::size_t>(out.object_triggers) <= remaining / width, "object trigger count exceeds section extent");
			issue(out.unsupported, "object_triggers", -1, std::to_string(out.object_triggers) + " decoded records; runtime admission checks action and owner requirements");
			for (int i = 0; i < out.object_triggers; ++i) out.object_trigger_records.push_back({ read_trigger(r, out, i, segment_count, true) });
			for (int i = 0; i < out.object_triggers; ++i) {
				auto &record = out.object_trigger_records[i];
				if (out.game_version < 40) {
					record.previous = r.s16();
					record.next = r.s16();
				}
				record.object = r.s16();
				require(record.object >= -1 && record.object < section(out, "objects").count, "invalid object trigger owner " + std::to_string(i));
			}
			if (out.game_version < 36) {
				for (int i = 0; i < 700; ++i) out.object_trigger_heads.push_back(r.s16());
			} else if (out.game_version < 40) {
				const int count = r.s16();
				require(count >= 0 && static_cast<std::size_t>(count) <= (end - r.position()) / 4, "invalid object trigger sparse reference count");
				for (int i = 0; i < count; ++i) out.object_trigger_sparse_heads.push_back({ r.s16(), r.s16() });
			}
			require(r.position() == end, "unexpected object trigger section tail");
		} else if (out.game_version == 36) {
			// Observed writers retain an empty sparse count; the reference permits omission
			if (remaining) require(r.u16() == 0, "nonempty game-36 object reference table without triggers");
			require(r.position() == end, "unexpected game-36 object reference tail");
		} else if (out.game_version == 40) {
			require(remaining == 0, "unexpected game-40 object reference tail");
		} else if (out.game_version >= 33 && remaining == 1400) {
			// Neutral legacy padding is accepted independently of the reference read path
			for (int i = 0; i < 700; ++i) {
				const auto head = r.s16();
				out.object_trigger_heads.push_back(head);
				if (head != -1) issue(out.unknown, "object_trigger_head", i, "nonempty head without object triggers");
			}
		} else if (remaining) {
			// A classic writer can give an empty trigger table the start of
			// the following reactor record. Its targets are validated below.
			const bool reactor_only = classic && !triggers.count && reactor.offset == triggers.offset &&
			                          reactor.count == 1 && reactor.declared_size == 42 && remaining == 42;
			if (!reactor_only) issue(out.unknown, "object_trigger_tail", -1, std::to_string(remaining) + " bytes require reference interpretation");
		}
	}
	const auto &objects = section(out, "objects");
	if (objects.count) {
		auto r = section_reader(bytes, out, objects, out.game_version == 40 ? 80 : 79);
		std::array<int, 21> effect_types{};
		std::array<int, 14> effect_renders{};
		int static_objects = 0, waypoints = 0;
		for (int i = 0; i < objects.count; ++i) {
			Object o{};
			o.source_offset = r.position();
			o.type = r.u8();
			o.reader_type = o.type;
			o.id = r.u8();
			o.control = r.u8();
			o.movement = r.u8();
			o.render = r.u8();
			o.reader_id = o.id;
			o.reader_render = o.render;
			o.flags = r.u8();
			if (out.game_version == 40) {
				o.multiplayer = r.u8();
				if (o.multiplayer) issue(out.unsupported, "multiplayer_only_object", i, std::to_string(o.multiplayer));
			}
			o.segment = r.s16();
			const bool inactive_wall = (o.segment < 0 || o.segment >= segment_count) && o.type == 0 && modern_runtime_layout(out);
			if (inactive_wall) {
				issue(out.observations, "inactive_invalid_wall_object", i, "segment " + std::to_string(o.segment));
				o.type = 255;
			} else require(o.segment >= 0 && o.segment < segment_count, "invalid object segment " + std::to_string(i));
			for (auto &v : o.position) v = r.s32();
			for (auto &v : o.orientation) v = r.s32();
			o.size = r.s32();
			o.shields = r.s32();
			for (auto &v : o.last_position) v = r.s32();
			o.contains_type = r.s8();
			o.contains_id = r.s8();
			o.contains_count = r.s8();
			if (o.type == 18 || o.type == 19 || o.type == 20) ++effect_types[o.type];
			else if (o.type > 15 && o.type != 255) issue(out.unsupported, "object_type", i, std::to_string(o.type));
			if (o.movement == 1) {
				for (int j = 0; j < 15; ++j) o.movement_data.push_back(r.s32());
				o.movement_data.push_back(r.s16());
				o.movement_data.push_back(r.u16());
			} else if (o.movement == 3) {
				for (int j = 0; j < 3; ++j) o.movement_data.push_back(r.s32());
			} else if (o.movement == 2) {
				// MT_STATIC is defined, but CObject::Read warns and consumes no payload
				++static_objects;
			} else if (o.movement == 255 && o.control == 255 && o.type == 7 && o.render == 5) {
				// Audited original powerup records: source warns and consumes no payload
				issue(out.unsupported, "powerup_sentinel_controller", i, "movement/control 255 require runtime lifecycle qualification");
			} else if (o.movement != 0 && !inactive_wall) r.fail("unsupported movement layout " + std::to_string(o.movement) + " at object " + std::to_string(i));
			switch (o.control) {
				case 1:
					for (int j = 0; j < 12; ++j) o.control_data.push_back(r.u8());
					for (int j = 0; j < 4; ++j) o.control_data.push_back(r.s16());
					break;
				case 2:
					o.control_data.push_back(r.s32());
					o.control_data.push_back(r.s32());
					o.control_data.push_back(r.s16());
					break;
				case 9:
					o.control_data.push_back(r.s16());
					o.control_data.push_back(r.s16());
					o.control_data.push_back(r.s32());
					break;
				case 13:
				case 14:
					o.control_data.push_back(r.s32());
					break;
				case 17:
					for (int j = 0; j < 3; ++j) o.control_data.push_back(r.s32());
					o.reader_id = 3; // CT_WAYPOINT normalizes identity before rendering data
					++waypoints;
					break;
				case 0:
				case 4:
				case 5:
				case 12:
				case 16: break;
				case 255:
					if (o.movement == 255 && o.type == 7 && o.render == 5) break;
					[[fallthrough]];
				default: r.fail("unsupported control layout " + std::to_string(o.control) + " at object " + std::to_string(i));
			}
			switch (o.render) {
				case 1:
				case 6:
					o.render_data.push_back(r.s32());
					for (int j = 0; j < 30; ++j) o.render_data.push_back(r.s16());
					o.render_data.push_back(r.s32());
					o.render_data.push_back(r.s32());
					break;
				case 2:
				case 4:
				case 5:
				case 7:
					o.render_data.push_back(r.s32());
					o.render_data.push_back(r.s32());
					o.render_data.push_back(r.u8());
					break;
				case 0:
				case 3: break;
				case 8:
					++effect_renders[o.render];
					break;
				case 11:
					for (int j = 0; j < 6; ++j) o.render_data.push_back(r.s32());
					for (int j = 0; j < 5; ++j) o.render_data.push_back(r.u8());
					o.render_data.push_back(out.level_version < 18 ? 0 : r.u8());
					o.render_data.push_back(out.level_version < 19 ? 1 : r.u8());
					o.reader_id = 0;
					++effect_renders[o.render];
					break;
				case 12:
					for (int j = 0; j < 5; ++j) o.render_data.push_back(r.s32());
					o.render_data.push_back(out.level_version <= 22 ? -1 : r.s32());
					for (int j = 0; j < 6; ++j) o.render_data.push_back(r.s16());
					o.render_data.push_back(out.level_version <= 21 ? 3 : r.u8());
					for (int j = 0; j < 12; ++j) o.render_data.push_back(r.u8());
					o.render_data.push_back(out.level_version < 19 ? 1 : r.u8());
					if (o.reader_id != 1) o.reader_render = o.reader_id == 2 ? 13 : 11;
					++effect_renders[o.render];
					break;
				case 13:
					for (int j = 0; j < 40; ++j) o.render_data.push_back(r.u8());
					o.render_data.push_back(r.s32()); // Serialized volume, before float scaling
					o.render_data.push_back(out.level_version < 19 ? 1 : r.u8());
					if (out.level_version >= 30) o.sound_interval = { r.s8(), r.s32(), r.s32() };
					o.reader_id = 2;
					++effect_renders[o.render];
					break;
				default: r.fail("unsupported render layout " + std::to_string(o.render) + " at object " + std::to_string(i));
			}
			o.source_end = r.position();
			out.objects.push_back(o);
		}
		if (r.position() != section_end(out, objects, bytes.size())) issue(out.unknown, "object_trailing_bytes", -1, std::to_string(section_end(out, objects, bytes.size()) - r.position()));
		for (int type : { 18, 19, 20 })
			if (effect_types[type]) issue(out.unsupported, "effect_object_types", -1, std::to_string(effect_types[type]) + " objects of type " + std::to_string(type) + "; runtime behavior unimplemented");
		for (const auto &entry : std::array<std::pair<int, const char *>, 4>{ { { 8, "effect_thrusters" }, { 11, "effect_particles" }, { 12, "effect_lightning" }, { 13, "effect_sounds" } } })
			if (effect_renders[entry.first]) issue(out.unsupported, entry.second, -1, std::to_string(effect_renders[entry.first]) + " decoded payloads; runtime behavior unimplemented");
		if (static_objects) issue(out.unsupported, "static_movement", -1, std::to_string(static_objects) + " static objects; reference reader warns, runtime behavior unimplemented");
		if (waypoints) issue(out.unsupported, "waypoint_controllers", -1, std::to_string(waypoints) + " decoded controllers require a qualified movement profile");
	}
	require(reactor.count <= 1, "multiple reactor trigger records");
	if (reactor.count) {
		auto r = section_reader(bytes, out, reactor, wide_targets ? 202 : 42);
		const auto authored_count = out.reactor_authored_count = r.s16();
		require((modern_runtime_layout(out) && !wide_targets) || (authored_count >= 0 && authored_count <= 10), "invalid reactor trigger count");
		// CTriggerTargets::Check visits up to ten slots and visits none for a negative count
		const auto count = std::clamp(authored_count, 0, 10);
		const auto [segments, sides] = TargetTable(r, wide_targets);
		for (int i = 0; i < count; ++i) {
			if (segments[i] < 0 || segments[i] >= segment_count || sides[i] < 0 || sides[i] >= 6) {
				require(modern_runtime_layout(out), "invalid reactor target");
				issue(out.observations, "ignored_invalid_reactor_target", i,
				      std::to_string(segments[i]) + "/" + std::to_string(sides[i]));
				continue;
			}
			out.reactor_targets.push_back({ segments[i], sides[i] });
		}
	}
	const auto &matcens = section(out, "matcens");
	if (matcens.count) {
		auto r = section_reader(bytes, out, matcens, 20);
		for (int i = 0; i < matcens.count; ++i) out.matcens.push_back({ r.s32(), r.s32(), r.s32(), r.s32(), r.s16(), r.s16() });
	}
	const auto &indices = section(out, "light_indices"), &deltas = section(out, "delta_lights");
	if (out.level_version >= 17) {
		const auto &equipment = section(out, "equipment");
		if (equipment.count) {
			auto r = section_reader(bytes, out, equipment, 20);
			for (int i = 0; i < equipment.count; ++i) out.equipment.push_back({ r.s32(), r.s32(), r.s32(), r.s32(), r.s16(), r.s16() });
		}
	}
	if (indices.count) {
		auto r = section_reader(bytes, out, indices, 6);
		std::vector<std::array<int, 4>> raw_indices;
		raw_indices.reserve(indices.count);
		for (int i = 0; i < indices.count; ++i) raw_indices.push_back({ r.s16(), r.u8(), r.u8(), r.u16() });
		bool byte_count_partition = out.level_version == 15 && out.game_version == 34 && deltas.count > 0;
		if (byte_count_partition) {
			std::vector<unsigned char> covered(static_cast<std::size_t>(deltas.count));
			for (const auto &row : raw_indices) {
				const int first = row[3], count = row[2];
				if (row[0] < 0 || row[0] >= segment_count || row[1] >= 6 || count == 0 ||
				    first > deltas.count || count > deltas.count - first) {
					byte_count_partition = false;
					break;
				}
				for (int j = first; j < first + count; ++j) {
					if (covered[static_cast<std::size_t>(j)]) byte_count_partition = false;
					covered[static_cast<std::size_t>(j)] = 1;
				}
			}
			if (byte_count_partition)
				byte_count_partition = std::all_of(covered.begin(), covered.end(), [](unsigned char count) { return count == 1; });
			if (byte_count_partition)
				byte_count_partition = std::any_of(raw_indices.begin(), raw_indices.end(), [&](const auto &row) {
					const int count = (row[2] << 5) | (row[1] >> 3);
					return (row[1] & 7) >= 6 || row[3] > deltas.count || count > deltas.count - row[3];
				});
		}
		const bool allows_inert_light_indices = out.game_version == 40 &&
		                                        (out.level_version == 22 || out.level_version == 23 || out.level_version == 27);
		const auto targets = allows_inert_light_indices ? authored_light_targets(out) : LightFaces{};
		for (int i = 0; i < indices.count; ++i) {
			std::array<int, 4> values = raw_indices[static_cast<std::size_t>(i)];
			if (out.game_version >= 34 && !byte_count_partition) {
				// Encoded side/count use 3/13 unsigned bits. The pinned reader's
				// signed-byte promotion anomaly is recorded in format-15-34.md
				values[2] = (values[2] << 5) | (values[1] >> 3);
				values[1] &= 7;
			}
			if (!(values[0] >= 0 && values[0] < segment_count && values[1] < 6 && values[3] <= deltas.count && values[2] <= deltas.count - values[3])) {
				const auto detail = "segment=" + std::to_string(values[0]) + " side=" + std::to_string(values[1]) + " count=" + std::to_string(values[2]) + " first=" + std::to_string(values[3]) + " available=" + std::to_string(deltas.count);
				if (allows_inert_light_indices && inert_light_source(out, targets, values[0], values[1])) {
					issue(out.observations, "inert_light_index", i, detail);
					continue;
				}
				throw std::runtime_error((out.game_version >= 34 ? "invalid packed light index " : "invalid light index ") + std::to_string(i) + " in " + std::to_string(out.level_version) + "/" + std::to_string(out.game_version) + ": " + detail);
			}
			out.light_indices.push_back(values);
		}
		if (byte_count_partition)
			issue(out.observations, "byte_count_light_indices", -1, "complete nonoverlapping 15/34 delta table");
	}
	if (deltas.count) {
		auto r = section_reader(bytes, out, deltas, 8);
		for (int i = 0; i < deltas.count; ++i) {
			std::array<int, 7> values{ r.s16(), r.u8(), r.u8(), r.u8(), r.u8(), r.u8(), r.u8() };
			if (!valid_light_delta(out, values)) issue(out.observations, "invalid_light_delta", i, "invalid target retained; source runtime skips this contribution");
			out.delta_lights.push_back(values);
		}
	}
	for (const auto *name : { "doors", "links" })
		if (section(out, name).count) issue(out.unknown, name, -1, "nonempty legacy section");
	// Do not let successful structural decoding masquerade as a complete audit
	if (!classic) {
		issue(out.unknown, "object_dependencies", -1, "robot, weapon, powerup and model IDs require asset-aware validation and behavior comparison");
		issue(out.unknown, "runtime_semantics", -1, "decoded records require reference comparison and runtime validation");
		issue(out.unknown, "assets", -1, "mission asset resolution and reference runtime not verified");
		issue(out.unsupported, "embedded_lighting", -1, "XL color tables decoded but no faithful rendering integration exists");
	}
	return out;
}

Inventory inspect_level(const Bytes &bytes)
{
	return read_level_inventory(bytes, false);
}

Inventory inspect_mission_level(const Bytes &bytes)
{
	return read_level_inventory(bytes, true);
}

std::string json_string(const std::string &value)
{
	std::ostringstream s;
	s << '"';
	for (const unsigned char c : value) {
		if (c == '"' || c == '\\') s << '\\' << c;
		else if (c < 32 || c >= 127) s << "\\u00" << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned>(c) << std::dec;
		else s << c;
	}
	s << '"';
	return s.str();
}

bool has_registered_colors(const Inventory &inventory)
{
	for (const auto *table : { &inventory.vertex_colors, &inventory.side_colors })
		for (const auto &color : *table)
			for (const auto channel : color.rgb) {
				const float loaded = static_cast<float>(channel);
				if (loaded > 0 && loaded < 1) return true;
			}
	return false;
}

std::string inventory_json(const Inventory &v)
{
	std::ostringstream s;
	s.imbue(std::locale::classic());
	s << std::setprecision(std::numeric_limits<double>::max_digits10);
	s << "{\n  \"schema\": 1,\n  \"status\": \"inspection_only\",\n  \"playable\": false,\n  \"level_version\": " << v.level_version
	  << ",\n  \"game_version\": " << v.game_version << ",\n  \"mine_offset\": " << v.mine_offset << ",\n  \"game_offset\": " << v.game_offset;
	s << ",\n  \"unsupported\": ";
	issues_json(s, v.unsupported);
	s << ",\n  \"unknown\": ";
	issues_json(s, v.unknown);
	if (!v.observations.empty()) {
		s << ",\n  \"observations\": ";
		issues_json(s, v.observations);
	}
	s << ",\n  \"sections\": [";
	for (std::size_t i = 0; i < v.sections.size(); ++i) {
		if (i) s << ',';
		const auto &x = v.sections[i];
		s << "\n    {\"name\": " << json_string(x.name) << ", \"offset\": " << x.offset << ", \"count\": " << x.count << ", \"declared_size\": " << x.declared_size << '}';
	}
	s << "\n  ],\n  \"vertices\": [";
	for (std::size_t i = 0; i < v.vertices.size(); ++i) {
		if (i) s << ',';
		s << "\n    ";
		array_json(s, v.vertices[i]);
	}
	s << "\n  ],\n  \"segments\": [";
	for (std::size_t i = 0; i < v.segments.size(); ++i) {
		if (i) s << ',';
		const auto &x = v.segments[i];
		s << "\n    {\"owner\": " << x.owner << ", \"group\": " << x.group << ", \"function\": " << x.function << ", \"producer\": " << x.producer
		  << ", \"value\": " << x.value << ", \"flags\": " << x.flags << ", \"light\": " << x.light;
		if (v.level_version >= 21) {
			s << ", \"properties\": " << x.properties << ", \"damage\": ";
			array_json(s, x.damage);
		}
		if (v.level_version >= 30) {
			s << ", \"ambient_light\": ";
			array_json(s, x.ambient_light);
		}
		s << ", \"children\": ";
		array_json(s, x.children);
		s << ", \"vertices\": ";
		array_json(s, x.vertices);
		s << ", \"sides\": [";
		for (std::size_t j = 0; j < x.sides.size(); ++j) {
			if (j) s << ", ";
			const auto &side = x.sides[j];
			s << "{\"wall\": " << side.wall << ", \"texture\": " << side.texture << ", \"overlay\": " << side.overlay;
			if (v.level_version >= 25) {
				s << ", \"corners\": ";
				array_json(s, side.corners);
			}
			s << ", \"uvl\": ";
			array_json(s, side.uvl);
			s << '}';
		}
		s << "]}";
	}
	s << "\n  ],\n  \"walls\": [";
	for (std::size_t i = 0; i < v.walls.size(); ++i) {
		if (i) s << ',';
		const auto &w = v.walls[i];
		s << "\n    {\"segment\": " << w.segment << ", \"side\": " << w.side << ", \"hitpoints\": " << w.hitpoints << ", \"linked_wall\": " << w.linked_wall
		  << ", \"type\": " << w.type << ", \"flags\": " << w.flags << ", \"state\": " << w.state << ", \"trigger\": " << w.trigger << ", \"clip\": " << w.clip
		  << ", \"keys\": " << w.keys << ", \"controlling_trigger\": " << w.controlling_trigger << ", \"cloak\": " << w.cloak << '}';
	}
	s << "\n  ],\n  \"triggers\": [";
	for (std::size_t i = 0; i < v.triggers.size(); ++i) {
		if (i) s << ',';
		const auto &t = v.triggers[i];
		s << "\n    {\"type\": " << t.type << ", \"flags\": " << t.flags << ", \"value\": " << t.value << ", \"time\": " << t.time << ", \"targets\": [";
		for (std::size_t j = 0; j < t.targets.size(); ++j) {
			if (j) s << ", ";
			array_json(s, t.targets[j]);
		}
		s << "]}";
	}
	s << "\n  ],\n  \"object_triggers\": " << v.object_triggers;
	s << ",\n  \"object_trigger_heads\": [";
	for (std::size_t i = 0; i < v.object_trigger_heads.size(); ++i) {
		if (i) s << ", ";
		s << v.object_trigger_heads[i];
	}
	s << ']';
	if (!v.object_trigger_records.empty()) {
		s << ",\n  \"object_trigger_records\": [";
		for (std::size_t i = 0; i < v.object_trigger_records.size(); ++i) {
			if (i) s << ',';
			const auto &record = v.object_trigger_records[i];
			const auto &t = record.action;
			s << "\n    {\"object\": " << record.object << ", \"previous\": " << record.previous << ", \"next\": " << record.next
			  << ", \"type\": " << t.type << ", \"flags\": " << t.flags << ", \"value\": " << t.value << ", \"time\": " << t.time << ", \"targets\": [";
			for (std::size_t j = 0; j < t.targets.size(); ++j) {
				if (j) s << ", ";
				array_json(s, t.targets[j]);
			}
			s << "]}";
		}
		s << "\n  ]";
	}
	if (!v.object_trigger_sparse_heads.empty()) rows_json(s, "object_trigger_sparse_heads", v.object_trigger_sparse_heads);
	s << ",\n  \"objects\": [";
	for (std::size_t i = 0; i < v.objects.size(); ++i) {
		if (i) s << ',';
		const auto &o = v.objects[i];
		s << "\n    {\"type\": " << o.type << ", \"id\": " << o.id << ", \"control\": " << o.control << ", \"movement\": " << o.movement
		  << ", \"render\": " << o.render << ", \"flags\": " << o.flags << ", \"segment\": " << o.segment << ", \"position\": ";
		array_json(s, o.position);
		s << ", \"orientation\": ";
		array_json(s, o.orientation);
		s << ", \"last_position\": ";
		array_json(s, o.last_position);
		s << ", \"size\": " << o.size << ", \"shields\": " << o.shields << ", \"contains_type\": " << o.contains_type << ", \"contains_id\": " << o.contains_id
		  << ", \"contains_count\": " << o.contains_count;
		if (o.reader_type >= 0 && o.reader_type != o.type) s << ", \"reader_type\": " << o.reader_type;
		if (v.game_version == 40) s << ", \"multiplayer\": " << o.multiplayer;
		if (o.render >= 8 || o.control == 17 || o.movement == 2 || (o.type >= 18 && o.type <= 20)) {
			s << ", \"source_offset\": " << o.source_offset << ", \"source_end\": " << o.source_end
			  << ", \"reference_read_id\": " << o.reader_id << ", \"reference_read_render\": " << o.reader_render;
			if (o.render == 11) s << ", \"particle_type\": " << o.render_data[11] << ", \"effect_enabled\": " << o.render_data[12];
			if (o.render == 12) s << ", \"lightning_waypoint\": " << o.render_data[5] << ", \"lightning_width\": " << o.render_data[12]
				                  << ", \"lightning_sound\": " << o.render_data[18] << ", \"effect_enabled\": " << o.render_data[25];
			if (o.render == 13) {
				std::string filename;
				bool ascii = true;
				for (int j = 0; j < 39 && o.render_data[j]; ++j) {
					const int byte = o.render_data[j];
					if (byte < 32 || byte > 126) {
						ascii = false;
						break;
					}
					filename += static_cast<char>(byte >= 'A' && byte <= 'Z' ? byte + ('a' - 'A') : byte);
				}
				if (ascii) s << ", \"sound_filename_ascii\": " << json_string(filename);
				s << ", \"sound_volume_raw\": " << o.render_data[40] << ", \"effect_enabled\": " << o.render_data[41];
				if (v.level_version >= 30) {
					s << ", \"sound_interval\": ";
					array_json(s, o.sound_interval);
				}
			}
		}
		const std::pair<const char *, const std::vector<int> *> payloads[] = { { "movement_data", &o.movement_data }, { "control_data", &o.control_data }, { "render_data", &o.render_data } };
		for (const auto &entry : payloads) {
			s << ", " << json_string(entry.first) << ": [";
			for (std::size_t j = 0; j < entry.second->size(); ++j) {
				if (j) s << ", ";
				s << (*entry.second)[j];
			}
			s << ']';
		}
		s << '}';
	}
	s << "\n  ]";
	s << ",\n  \"palette\": " << json_string(v.palette) << ",\n  \"level_name\": " << json_string(v.level_name)
	  << ",\n  \"countdown\": " << v.countdown << ",\n  \"reactor_strength\": " << v.reactor_strength << ",\n  \"secret_return_segment\": " << v.secret_return_segment
	  << ",\n  \"secret_return_orientation\": ";
	array_json(s, v.secret_return_orientation);
	s << ",\n  \"model_names\": [";
	for (std::size_t i = 0; i < v.model_names.size(); ++i) {
		if (i) s << ", ";
		s << json_string(v.model_names[i]);
	}
	s << ']';
	rows_json(s, "flicker_lights", v.flicker_lights);
	if (!v.fog_settings.empty()) rows_json(s, "fog_settings", v.fog_settings);
	s << ",\n  \"reactor_authored_count\": " << v.reactor_authored_count;
	rows_json(s, "reactor_targets", v.reactor_targets);
	rows_json(s, "matcens", v.matcens);
	if (!v.equipment.empty()) rows_json(s, "equipment", v.equipment);
	rows_json(s, "light_indices", v.light_indices);
	rows_json(s, "delta_lights", v.delta_lights);
	const std::pair<const char *, const std::vector<Color> *> colors[] = { { "vertex_colors", &v.vertex_colors }, { "side_colors", &v.side_colors }, { "texture_colors", &v.texture_colors } };
	for (const auto &entry : colors) {
		s << ",\n  " << json_string(entry.first) << ": [";
		for (std::size_t i = 0; i < entry.second->size(); ++i) {
			if (i) s << ',';
			const auto &c = (*entry.second)[i];
			s << "\n    {\"index\": " << c.index << ", \"rgb\": ";
			array_json(s, c.rgb);
			s << '}';
		}
		s << "\n  ]";
	}
	s << "\n}\n";
	return s.str();
}

std::vector<Member> read_hog(const Bytes &bytes)
{
	const auto entries = index_hog(bytes.size(), [&bytes](std::uint64_t offset, unsigned char *out, std::size_t count) {
		std::copy_n(bytes.data() + static_cast<std::size_t>(offset), count, out);
	});
	std::vector<Member> members;
	for (const auto &entry : entries)
		members.push_back({ entry.name, Bytes(bytes.begin() + static_cast<std::size_t>(entry.offset), bytes.begin() + static_cast<std::size_t>(entry.offset + entry.size)) });
	return members;
}
} // namespace xl_compat
