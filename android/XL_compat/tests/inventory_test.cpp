#include "inventory.h"
#include "probe.h"
#include "compatibility.h"
#include "admission.h"
#include "hog.h"
#include "capacity.h"
#include "camera_admission.h"
#include "camera_bindings.h"
#include "lightning_admission.h"
#include "classic_segment_function.h"
#include "wide_wall_fixture.h"
#include "trigger_capacity_fixture.h"
#include "object_capacity_fixture.h"
#include "changing_light_fixture.h"
#include "flicker_fixture.h"
#include "hog_fixture.h"

#include <functional>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <cstring>
#include <iostream>
#include <stdexcept>

namespace
{
using xl_compat::Bytes;
void check(bool condition, const char *why)
{
	if (!condition) throw std::runtime_error(why);
}
void put(Bytes &b, std::uint32_t value, int width)
{
	for (int i = 0; i < width; ++i) b.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
}
void patch(Bytes &b, std::size_t offset, std::uint32_t value, int width = 4)
{
	for (int i = 0; i < width; ++i) b.at(offset + i) = static_cast<std::uint8_t>(value >> (i * 8));
}
void rejects(const std::function<void()> &action)
{
	bool rejected = false;
	try {
		action();
	} catch (const std::runtime_error &) {
		rejected = true;
	}
	check(rejected, "malformed input accepted");
}
Bytes fixture(int version = 15, int segment_flags = 0, int segment_count = 1, int segment_function = 0, bool connect_pair = false)
{
	const bool classic = version == 7;
	Bytes b;
	put(b, 0x504c564c, 4);
	put(b, version, 4);
	put(b, 16, 4);
	put(b, 0, 4);
	if (!classic) b.resize(23);
	put(b, 0, 1);
	put(b, 30, 4);
	put(b, 0xffffffff, 4);
	put(b, 0, 4);
	for (int i = 0; i < 10; ++i) put(b, 0, 4);
	patch(b, 8, static_cast<std::uint32_t>(b.size()));
	put(b, 0, 1);
	put(b, 8, 2);
	put(b, segment_count, 2);
	for (int i = 0; i < 24; ++i) put(b, i * 65536, 4);
	for (int segment = 0; segment < segment_count; ++segment) {
		if (!classic) {
			put(b, 255, 1);
			put(b, 255, 1);
		}
		const int portal = connect_pair ? segment : -1;
		put(b, connect_pair ? 1 << portal : 0, 1);
		if (connect_pair) put(b, 1 - segment, 2);
		for (int i = 0; i < 8; ++i) put(b, i, 2);
		put(b, 0, 1);
		for (int side = 0; side < 6; ++side) {
			if (version >= 25)
				for (const int corner : xl_compat::classic_side_corners[side]) put(b, corner, 1);
			if (side == portal) continue;
			put(b, side + 1, 2);
			for (int i = 0; i < 12; ++i) put(b, i, 2);
		}
	}
	for (int segment = 0; segment < segment_count; ++segment) {
		put(b, segment_function, 1);
		put(b, version >= 25 ? 65535 : 255, version >= 25 ? 2 : 1);
		put(b, version >= 25 ? 65535 : 255, version >= 25 ? 2 : 1);
		put(b, segment_flags, 1);
		if (version >= 21) b.resize(b.size() + 5);
		put(b, 65536, 4);
	}
	for (int i = 0; !classic && i < 8 + segment_count * 6; ++i) {
		put(b, 1, 1);
		if (version == 10 || version == 11) {
			for (const auto high : { 0x3ff00000, 0x3fe00000, 0 }) {
				put(b, 0, 4);
				put(b, high, 4);
			}
		} else {
			put(b, 2147483647, 4);
			put(b, 1073741824, 4);
			put(b, 0, 4);
		}
	}
	// Texture colors switch from double to integer components after level 15
	for (int i = 0; !classic && version != 10 && i < 910; ++i) {
		put(b, 1, 1);
		if (version <= 15) {
			put(b, 0, 4);
			put(b, 0x3ff00000, 4);
			for (int j = 0; j < 4; ++j) put(b, 0, 4);
		} else {
			put(b, 2147483647, 4);
			put(b, 0, 4);
			put(b, 0, 4);
		}
	}
	const auto game = b.size();
	patch(b, 12, static_cast<std::uint32_t>(game));
	put(b, 0x6705, 2);
	put(b, version <= 11 ? 31 : version == 15 ? 33
	                        : version >= 19   ? 40
	                                          : 36,
	    2);
	b.resize(b.size() + 31);
	for (int i = 0; i < (version <= 15 ? 9 : 10); ++i) {
		put(b, 0xffffffff, 4);
		put(b, 0, 4);
		put(b, 0, 4);
	}
	if (version >= 27) b.resize(b.size() + 16);
	put(b, 0, 1);
	put(b, 0, 2);
	if (!classic) {
		patch(b, game + 71, static_cast<std::uint32_t>(b.size()));
		if (version >= 15) put(b, 0, 4);
	}
	if (version == 17 || version == 18) put(b, 0, 2);
	return b;
}

void legacy_blocked_contract()
{
	for (int version : { 15, 17, 18, 19 }) {
		const auto bytes = fixture(version, 0, 1, 12);
		const auto probe = xl_compat::prepare_gameplay_probe(bytes);
		check(probe.source.segments.at(0).function == 12 && xl_compat::segment_property_bits(version, probe.source.segments[0]) == xl_compat::segment_blocked, "Legacy blocked source identity lost");
		const auto game = unsigned(probe.stock_level.at(12)) | (unsigned(probe.stock_level.at(13)) << 8);
		check(probe.stock_level.at(game - 8) == 0, "Legacy blocked room leaked its old type to the native station table");
		rejects([&] { xl_compat::prepare_gameplay_probe(fixture(version, 0, 1, 14)); });
	}
}

void reactor_count_contract()
{
	for (int version : { 15, 17, 21, 23, 25, 27 }) {
		for (int count : { -32768, -1, 0, 1, 9, 10, 11, 26, 32767 }) {
			auto bytes = fixture(version);
			const auto source = xl_compat::inspect_level(bytes);
			const auto offset = bytes.size();
			patch(bytes, source.game_offset + 95, offset);
			patch(bytes, source.game_offset + 99, 1);
			patch(bytes, source.game_offset + 103, 42);
			put(bytes, count, 2);
			for (int i = 0; i < 10; ++i) put(bytes, 0, 2);
			for (int i = 0; i < 10; ++i) put(bytes, i % 6, 2);
			if (version < 21 && (count < 0 || count > 10)) {
				rejects([&] { xl_compat::inspect_level(bytes); });
				continue;
			}
			const auto decoded = xl_compat::inspect_level(bytes);
			check(decoded.reactor_authored_count == count && decoded.reactor_targets.size() == std::size_t(std::clamp(count, 0, 10)), "Reactor raw/effective count differs");
			const auto probe = xl_compat::prepare_gameplay_probe(bytes);
			const auto read32 = [&](std::size_t at) { unsigned n=0; for(int i=0;i<4;++i)n|=unsigned(probe.stock_level.at(at+i))<<(8*i); return n; };
			const auto stock_at = read32(read32(12) + 95);
			check(probe.stock_level.at(stock_at) == std::clamp(count, 0, 10) && probe.stock_level.at(stock_at + 1) == 0, "Unsafe reactor count reached classic shadow");
			check(std::equal(bytes.begin() + offset + 2, bytes.end(), probe.stock_level.begin() + stock_at + 2), "Reactor slot order or duplicates changed");
			check(bytes[offset] == (count & 255), "Original reactor input mutated");
			check(xl_compat::inventory_json(decoded).find("\"reactor_authored_count\": " + std::to_string(count)) != std::string::npos, "Authored reactor count hidden");
			auto bad = bytes;
			if (count > 0)
				for (int slot : { 0, std::min(count, 10) - 1 }) {
					for (int invalid : { 1, 6, 65535 }) {
						bad = bytes;
						patch(bad, offset + (invalid == 1 ? 2 : 22) + slot * 2, invalid, 2);
						if (version < 21) {
							rejects([&] { xl_compat::inspect_level(bad); });
							continue;
						}
						const auto filtered = xl_compat::inspect_level(bad);
						check(filtered.reactor_authored_count == count && filtered.reactor_targets.size() + 1 == decoded.reactor_targets.size(), "Invalid reactor link not filtered");
						check(filtered.observations.size() == 1 && filtered.observations[0].feature == "ignored_invalid_reactor_target" && filtered.observations[0].record == slot, "Invalid reactor link observation lost");
						const auto filtered_probe = xl_compat::prepare_gameplay_probe(bad);
						const auto filtered_read32 = [&](std::size_t at) { unsigned n=0; for(int i=0;i<4;++i)n|=unsigned(filtered_probe.stock_level.at(at+i))<<(8*i); return n; };
						const auto filtered_at = filtered_read32(filtered_read32(12) + 95);
						check(filtered_probe.stock_level.at(filtered_at) == filtered.reactor_targets.size(), "Filtered reactor count not translated");
						for (std::size_t i = 0; i < filtered.reactor_targets.size(); ++i) {
							const auto read16 = [&](std::size_t at) { return int(filtered_probe.stock_level.at(at)) | (int(filtered_probe.stock_level.at(at + 1)) << 8); };
							check(read16(filtered_at + 2 + i * 2) == filtered.reactor_targets[i][0] && read16(filtered_at + 22 + i * 2) == filtered.reactor_targets[i][1], "Filtered reactor links not compacted in stock shadow");
						}
					}
				}
			for (std::size_t end = offset; end < bytes.size(); ++end) {
				bad = bytes;
				bad.resize(end);
				rejects([&] { xl_compat::inspect_level(bad); });
			}
			bad = bytes;
			patch(bad, source.game_offset + 99, 2);
			rejects([&] { xl_compat::inspect_level(bad); });
		}
	}
}

std::string feature_row(const std::string &json, const char *id);

void object_capacity_contract()
{
	for (int version : { 15, 17, 23 }) {
		const auto original = fixture(version);
		for (unsigned count : { 999u, 1000u, 1001u, 16383u, 16384u }) {
			const auto bytes = xl_test::expand_objects(original, count);
			const auto probe = xl_compat::prepare_gameplay_probe(bytes);
			check(probe.source.objects.size() == count, "High object source count lost");
			check(probe.source.objects.back().type == 13, "High object record lost");
		}
		const auto excessive = xl_test::expand_objects(original, 16385);
		check(xl_compat::blocker_message(xl_compat::runtime_blockers(xl_compat::inspect_level(excessive))).find("supported signed-index pool is 32768") != std::string::npos, "Object capacity rejection lacks exact limit");
		rejects([&] { xl_compat::prepare_gameplay_probe(excessive); });
		auto truncated = xl_test::expand_objects(original, 20000);
		truncated.resize(xl_compat::inspect_level(truncated).objects.back().source_end - 1);
		rejects([&] { xl_compat::inspect_level(truncated); });
	}
	std::cout << "Three-layout XL object boundaries, truncation and useful rejection passed\n";
}

Bytes single_wall_fixture(int version)
{
	auto original = fixture(version);
	const auto empty = xl_compat::inspect_level(original);
	const auto mask = empty.mine_offset + 5 + 8 * 12 + 2 + 1 + 16;
	const int wall_reference_width = version == 11 ? 1 : 2;
	original.at(mask) = 1;
	original.insert(original.begin() + mask + 1, wall_reference_width, 0);
	const auto game = empty.game_offset + wall_reference_width;
	patch(original, 12, game);
	const auto row = empty.sections[3].offset + wall_reference_width;
	const bool modern = empty.game_version >= 37;
	const int stride = modern ? 25 : 24;
	patch(original, game + 71, row + stride);
	patch(original, game + 47, row);
	patch(original, game + 51, 1);
	patch(original, game + 55, stride);
	original.insert(original.begin() + row, stride, 0);
	patch(original, row + 12, unsigned(-1));
	for (int field : { 19, 20, 22 }) original.at(row + field + int(modern)) = 255;
	original.at(row + 21 + int(modern)) = 1;
	return original;
}
void early_colored_wall_contract()
{
	auto bytes = single_wall_fixture(11);
	const auto source = xl_compat::inspect_level(bytes);
	patch(bytes, source.sections[1].offset + 16, xl_compat::colored_wall_type, 1);
	const auto probe = xl_compat::prepare_gameplay_probe(bytes);
	check(probe.source.segments[0].sides[0].wall == 0 && probe.source.walls[0].type == xl_compat::colored_wall_type,
	      "Early XL colored wall lost its byte-sized side reference");
	const std::array<double, 3> ambient{ 1, 0.5, 0 };
	check(probe.source.vertex_colors[0].rgb == ambient && probe.source.side_colors[0].rgb == ambient &&
	          probe.source.texture_colors[0].rgb == std::array<double, 3>{ 1, 0, 0 },
	      "Early XL color tables did not preserve their double components");
	patch(bytes, source.game_offset + 2, 32, 2);
	rejects([&] { xl_compat::inspect_level(bytes); });
}

void legacy_color_boundary_contract()
{
	auto bytes = fixture(10, 0, 1, 10);
	const auto mine = xl_compat::inspect_level(bytes).mine_offset;
	const auto first_segment = mine + 5 + 8 * 12;
	bytes.at(first_segment) = 2;
	const auto probe = xl_compat::prepare_source_runtime_probe(bytes, false, true);
	const auto &level = probe.source;
	const std::array<double, 3> ambient{ 1, 0.5, 0 };
	check(level.vertex_colors.size() == 8 && level.side_colors.size() == 6 && level.texture_colors.empty() &&
	          level.vertex_colors[0].rgb == ambient && level.side_colors[5].rgb == ambient,
	      "The legacy mine did not preserve both complete double color tables");
	check(level.segments[0].owner == 2 && level.segments[0].function == 10 &&
	          !xl_compat::segment_is_skybox(level, level.segments[0]),
	      "The legacy team room lost its authored ownership or identity");
	std::uint32_t stock_game = 0;
	for (unsigned byte = 0; byte < 4; ++byte) stock_game |= std::uint32_t(probe.stock_level.at(12 + byte)) << (8 * byte);
	check(probe.stock_level.at(stock_game - 8) == 0, "An early team room created a native station");
	rejects([&] { xl_compat::prepare_gameplay_probe(fixture(10, 0, 1, 2)); });
	auto wrong_version = bytes;
	patch(wrong_version, 4, 11);
	rejects([&] { xl_compat::inspect_level(wrong_version); });
	for (const int size_change : { -1, 1 }) {
		auto wrong_extent = bytes;
		const auto boundary = level.game_offset;
		if (size_change < 0) wrong_extent.erase(wrong_extent.begin() + boundary - 1);
		else wrong_extent.insert(wrong_extent.begin() + boundary, 0);
		patch(wrong_extent, 12, boundary + size_change);
		patch(wrong_extent, boundary + size_change + 71, wrong_extent.size());
		rejects([&] { xl_compat::inspect_level(wrong_extent); });
	}
}

void legacy_game35_contract()
{
	const auto game36 = fixture(17, 0xfc, 1, 14);
	const auto inspected = xl_compat::inspect_level(game36);
	rejects([&] { xl_compat::prepare_gameplay_probe(game36); });
	auto game35 = game36;
	patch(game35, inspected.game_offset + 2, 35, 2);
	game35.resize(game35.size() - 2); // Game 35 has no empty sparse object-reference count
	const auto probe = xl_compat::prepare_gameplay_probe(game35);
	const auto &segment = probe.source.segments.at(0);
	check(xl_compat::segment_is_skybox(probe.source, segment) && segment.function == 14 && segment.flags == 0xfc,
	      "Legacy skybox function or reserved flags were lost");
	std::uint32_t shadow_game = 0;
	for (unsigned byte = 0; byte < 4; ++byte) shadow_game |= std::uint32_t(probe.stock_level.at(12 + byte)) << (8 * byte);
	check(probe.stock_level.at(shadow_game - 8) == 0, "Legacy skybox created a classic station");
}

void wall_key_contract()
{
	unsigned count = 0;
	for (int version : { 15, 17, 21, 23, 25, 27 }) {
		auto bytes = single_wall_fixture(version);
		const auto base = xl_compat::inspect_level(bytes);
		const auto key = base.sections[1].offset + (base.game_version >= 37 ? 22 : 21);
		for (unsigned raw = 0; raw < 256; ++raw) {
			bytes.at(key) = static_cast<std::uint8_t>(raw);
			const auto probe = xl_compat::prepare_gameplay_probe(bytes);
			check(probe.source.walls[0].keys == int(raw), "Authored wall-key byte narrowed or normalized");
			const auto &native = probe.stock_level;
			const auto read = [&](std::size_t at) {
				unsigned value = 0;
				for (unsigned i = 0; i < 4; ++i) value |= unsigned(native.at(at + i)) << (8 * i);
				return value;
			};
			check(native.at(read(read(12) + 47) + 21) == raw, "Native translation changed raw wall keys");
			++count;
		}
		if (base.game_version >= 37) {
			for (unsigned flags : { 256u, 512u, 32768u, 65040u, 65296u, 65432u }) {
				patch(bytes, base.sections[1].offset + 17, flags, 2);
				const auto probe = xl_compat::prepare_gameplay_probe(bytes);
				check(probe.source.walls[0].flags == int(flags), "Wide authored wall flags lost");
				const auto &native = probe.stock_level;
				const auto read = [&](std::size_t at) {
					unsigned value = 0;
					for (unsigned i = 0; i < 4; ++i) value |= unsigned(native.at(at + i)) << (8 * i);
					return value;
				};
				check(native.at(read(read(12) + 47) + 17) == (flags & 255), "Wide flags corrupted the native low byte");
			}
			patch(bytes, base.sections[1].offset + 17, 260, 2);
			rejects([&] { xl_compat::prepare_gameplay_probe(bytes); }); // Additive rendering is independent
		}
	}
	check(count == 1536, "Incomplete wall-key format matrix");
	std::cout << count << " six-layout raw wall-key translations and modern wide-flag ownership passed\n";
}
void wide_wall_contract()
{
	auto original = single_wall_fixture(15);
	const auto empty = xl_compat::inspect_level(fixture());
	const auto mask = empty.mine_offset + 5 + 8 * 12 + 2 + 1 + 16;
	for (unsigned count : { 1u, 254u, 255u, 256u, 257u, 2047u }) {
		const auto source = xl_test::remap_walls(original, count);
		const auto probe = xl_compat::prepare_gameplay_probe(source);
		const bool wide = count > DXX_CLASSIC_MAX_WALLS;
		check(probe.source.walls.size() == count && probe.source.segments[0].sides[0].wall == int(count - 1), "Wide fixture lost source wall identity");
		check(probe.stock_level.at(empty.mine_offset) == (wide ? DXX_XL_WIDE_WALL_MINE : 0), "Wrong native wall encoding");
		const auto reference = mask - 2 + 1; // Native geometry omits owner/group
		const unsigned low = probe.stock_level.at(reference);
		const unsigned high = wide ? unsigned(probe.stock_level.at(reference + 1)) << 8 : 0;
		check((low | high) == count - 1, "Native wall translation narrowed identity");
	}
	rejects([&] { xl_compat::prepare_gameplay_probe(xl_test::remap_walls(original, 2048)); });
	auto invalid = xl_test::remap_walls(original, 256);
	patch(invalid, mask + 1, 256, 2);
	rejects([&] { xl_compat::inspect_level(invalid); });
}

void trigger_capacity_contract()
{
	for (int version : { 15, 17, 23 }) {
		for (unsigned count : { 0u, 1u, 99u, 100u, 101u, 127u, 128u, 254u }) {
			const auto bytes = xl_test::expand_triggers(fixture(version), count);
			const auto prepared = xl_compat::prepare_gameplay_probe(bytes);
			check(prepared.source.triggers.size() == count, "Trigger capacity changed source count");
			const auto &native = prepared.stock_level;
			const auto read = [&](std::size_t at) {
				unsigned value = 0;
				for (unsigned i = 0; i < 4; ++i) value |= unsigned(native.at(at + i)) << (8 * i);
				return value;
			};
			const auto game = read(12), table = read(game + 71);
			check(read(game + 75) == count, "Native trigger count narrowed");
			for (unsigned id = 0; id < count; ++id)
				check(native.at(table + id * 52) == 13 && read(table + id * 52 + 8) == unsigned(-1), "Native trigger row corrupted");
		}
		const auto overflow = xl_test::expand_triggers(fixture(version), 255);
		const auto blockers = xl_compat::runtime_blockers(xl_compat::inspect_level(overflow));
		check(xl_compat::blocker_message(blockers).find("more than 254 triggers") != std::string::npos, "Trigger overflow lacks actionable error");
		rejects([&] { xl_compat::prepare_gameplay_probe(overflow); });
	}
	// Native wall records retain a byte identity, including the missing sentinel
	auto bytes = fixture(23);
	const auto base = xl_compat::inspect_level(bytes);
	const auto wall = base.sections[3].offset;
	bytes.insert(bytes.begin() + wall, 25, 0);
	patch(bytes, base.game_offset + 47, wall);
	patch(bytes, base.game_offset + 51, 1);
	patch(bytes, base.game_offset + 55, 25);
	patch(bytes, base.game_offset + 71, wall + 25);
	patch(bytes, wall + 12, unsigned(-1));
	bytes.at(wall + 20) = bytes.at(wall + 21) = bytes.at(wall + 23) = 255;
	bytes.at(wall + 22) = 1;
	bytes = xl_test::expand_triggers(bytes, 254);
	for (unsigned id : { 99u, 100u, 127u, 128u, 253u, 255u }) {
		bytes.at(wall + 20) = uint8_t(id);
		bytes.at(wall + 23) = uint8_t(id);
		const auto probe = xl_compat::prepare_gameplay_probe(bytes);
		const auto &native = probe.stock_level;
		const auto read = [&](std::size_t at) {
			unsigned value = 0;
			for (unsigned i = 0; i < 4; ++i) value |= unsigned(native.at(at + i)) << (8 * i);
			return value;
		};
		const auto row = read(read(12) + 47);
		check(probe.source.walls[0].trigger == int(id) && native.at(row + 19) == id && native.at(row + 22) == id, "Wall trigger byte identity changed");
	}
	bytes.at(wall + 20) = 254;
	rejects([&] { xl_compat::inspect_level(bytes); });
	std::cout << "Trigger count boundaries in three layouts, native rows, byte IDs and useful overflow rejection passed\n";
}

void generator_assignment_contract(const char *directory = nullptr)
{
	for (int version : { 15, 17, 18, 19, 21, 23 }) {
		auto bytes = fixture(version, 0, 5);
		const auto base = xl_compat::inspect_level(bytes);
		const auto properties = base.mine_offset + 5 + 8 * 12 + 5 * 176;
		const int stride = version >= 21 ? 13 : 8;
		for (const auto &entry : std::array<std::array<int, 3>, 4>{ { { 0, 4, 2 }, { 1, 1, -1 }, { 2, 4, 0 }, { 3, 4, 1 } } }) {
			patch(bytes, properties + entry[0] * stride, entry[1], 1);
			patch(bytes, properties + entry[0] * stride + 1, entry[2], 1);
		}
		patch(bytes, base.game_offset + 35 + 6 * 12, static_cast<unsigned>(bytes.size()));
		patch(bytes, base.game_offset + 39 + 6 * 12, 3);
		patch(bytes, base.game_offset + 43 + 6 * 12, version == 21 ? 16 : 20);
		for (int row = 0; row < 3; ++row) {
			put(bytes, 1u << row, 4);
			put(bytes, 0x80000000u >> row, 4);
			put(bytes, (row + 1) * 65536, 4);
			put(bytes, (row + 4) * 65536, 4);
			put(bytes, 0xffff, 2);
			put(bytes, 32767, 2);
		}
		const auto parsed = xl_compat::inspect_level(bytes);
		check(parsed.matcens.size() == 3 && parsed.matcens[0][4] == -1 && parsed.matcens[0][5] == 32767, "authored generator fields normalized during inspection");
		if (version == 23) {
			auto oversized = parsed;
			oversized.matcens.resize(DXX_XL_MAX_ROBOT_CENTERS + 1);
			check(xl_compat::blocker_message(xl_compat::runtime_blockers(oversized)).find("generator capacity") != std::string::npos,
			      "XL robot center table exceeded the saved readiness mask");
		}
		check(feature_row(xl_compat::compatibility_json("generators.rl2", bytes), "generators").find("\"status\": \"partial\"") != std::string::npos, "bounded matcens incorrectly claim complete generator support");
		const auto translated = xl_compat::prepare_gameplay_probe(bytes).stock_level;
		const auto read = [&](std::size_t offset, unsigned width = 4) {
			std::uint32_t value = 0;
			for (unsigned i = 0; i < width; ++i) value |= std::uint32_t(translated.at(offset + i)) << (i * 8);
			return value;
		};
		const auto records = read(read(12) + 35 + 6 * 12);
		for (int native = 0; native < 3; ++native) {
			const int source = native;
			for (int field = 0; field < 4; ++field)
				check(read(records + native * 20 + field * 4) == std::uint32_t(parsed.matcens[source][field]), "XL source-to-native generator contents swapped");
			check(read(records + native * 20 + 16, 2) == unsigned(native ? native + 1 : 0), "translated generator segment differs");
			check(read(records + native * 20 + 18, 2) == unsigned(native ? native + 1 : 0), "translated generator station differs");
		}
		if (directory) {
			std::filesystem::create_directories(directory);
			std::ofstream output(std::filesystem::path(directory) / ("generators-" + std::to_string(version) + ".rl2"), std::ios::binary);
			output.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
		}
		for (int malformed = 0; malformed < 4; ++malformed) {
			auto invalid = bytes;
			const auto offset = properties + (malformed == 3 ? 4 : 3) * stride;
			if (malformed == 0) patch(invalid, offset + 1, 0, 1);
			if (malformed == 1) patch(invalid, offset + 1, 255, 1);
			if (malformed == 2) patch(invalid, offset + 1, 3, 1);
			if (malformed == 3) {
				patch(invalid, offset, 4, 1);
				patch(invalid, offset + 1, 1, 1);
			}
			if (malformed < 3) {
				check(xl_compat::prepare_gameplay_probe(invalid).stock_level == translated, "Inert authored producer field changed initialized row selection");
				continue;
			}
			const auto blockers = xl_compat::runtime_blockers(xl_compat::inspect_level(invalid));
			check(xl_compat::blocker_message(blockers).find("generator assignment") != std::string::npos, "invalid generator assignment lacks useful rejection");
			check(feature_row(xl_compat::compatibility_json("generators.rl2", invalid), "generators").find("\"status\": \"blocked\"") != std::string::npos, "generator browser category hides assignment blocker");
			rejects([&] { xl_compat::prepare_gameplay_probe(invalid); });
		}
	}
	std::cout << "XL generator assignment: six layouts, source permutation, ignored authored links, station mapping and malformed controls passed\n";
}

std::string feature_row(const std::string &json, const char *id)
{
	const auto begin = json.find(std::string("\"id\": \"") + id + "\"");
	check(begin != std::string::npos, "feature row missing");
	return json.substr(begin, json.find('}', begin) - begin);
}
void teleport_inventory_contract()
{
	for (const int version : { 15, 17, 23 }) {
		auto bytes = fixture(version);
		const auto inventory = xl_compat::inspect_level(bytes);
		const auto section = std::find_if(inventory.sections.begin(), inventory.sections.end(), [](const xl_compat::Section &s) { return s.name == "triggers"; });
		check(section != inventory.sections.end(), "missing fixture trigger section");
		const auto offset = static_cast<std::size_t>(section->offset);
		bytes.insert(bytes.begin() + offset, 52, 0);
		// Only the trigger section has a payload in this fixture
		const auto game = inventory.game_offset;
		patch(bytes, game + 75, 1);
		patch(bytes, offset, 14, 1);
		patch(bytes, offset + 2, 1, 1);
		patch(bytes, offset + 8, 0xffffffff);
		check(xl_compat::inspect_level(bytes).triggers.size() == 1, "teleport record lost");
		check(xl_compat::runtime_blockers(xl_compat::inspect_level(bytes)).empty(), "immediate teleport blocked by feature admission");
		auto boost = bytes;
		patch(boost, offset, 15, 1);
		check(xl_compat::runtime_blockers(xl_compat::inspect_level(boost)).empty(), "audited speed boost rejected");
		patch(boost, offset + 8, 1000);
		patch(boost, offset + 1, 8, 1);
		const auto supported_timing = xl_compat::compatibility_json("boost.rl2", boost);
		check(feature_row(supported_timing, "delayed_wall_actions").find("\"status\": \"supported\"") != std::string::npos && feature_row(supported_timing, "stateful_trigger_flags").find("\"status\": \"supported\"") != std::string::npos, "scheduler browser rows reject implemented boost requirements");
		auto countdown = boost;
		patch(countdown, offset, 25, 1);
		patch(countdown, offset + 32, 0xffff, 2);
		const auto countdown_report = xl_compat::compatibility_json("countdown.rl2", countdown);
		check(xl_compat::runtime_blockers(xl_compat::inspect_level(countdown)).empty(), "Countdown seconds or inert target rejected");
		check(feature_row(countdown_report, "countdown_actions").find("\"count\": 1") != std::string::npos && feature_row(countdown_report, "countdown_actions").find("\"status\": \"partial\"") != std::string::npos, "Countdown browser lost its action or unchecked sound resources");
		check(feature_row(countdown_report, "stateful_trigger_flags").find("\"status\": \"supported\"") != std::string::npos && feature_row(countdown_report, "delayed_wall_actions").find("\"status\": \"not_required\"") != std::string::npos, "Countdown seconds entered the browser's delayed scheduling requirements");
		patch(countdown, offset + 8, 32768);
		check(feature_row(xl_compat::compatibility_json("overflow.rl2", countdown), "countdown_actions").find("\"status\": \"blocked\"") != std::string::npos && !xl_compat::runtime_blockers(xl_compat::inspect_level(countdown)).empty(), "Overflow countdown browser disagrees with admission");
		auto texture = boost;
		auto disarm = boost;
		patch(disarm, offset, 34, 1);
		patch(disarm, offset + 12, 32767, 2);
		patch(disarm, offset + 32, 42, 2);
		const auto disarm_report = xl_compat::compatibility_json("disarm.rl2", disarm);
		check(xl_compat::runtime_blockers(xl_compat::inspect_level(disarm)).empty() && feature_row(disarm_report, "robot_disarming").find("\"count\": 1") != std::string::npos, "Disarm inert positive target was rejected or omitted");
		check(feature_row(disarm_report, "stateful_trigger_flags").find("\"status\": \"supported\"") != std::string::npos && feature_row(disarm_report, "delayed_wall_actions").find("\"status\": \"supported\"") != std::string::npos, "Disarm browser rejected supported flags or delayed scheduling");
		patch(disarm, offset + 32, 0xffff, 2);
		check(xl_compat::runtime_blockers(xl_compat::inspect_level(disarm)).empty(), "Missing runtime disarm slot was treated as invalid authored geometry");
		patch(disarm, offset + 12, 0xffff, 2);
		check(xl_compat::runtime_blockers(xl_compat::inspect_level(disarm)).empty(), "Source null object target was rejected");
		patch(texture, offset, 19, 1);
		const auto texture_report = xl_compat::compatibility_json("texture.rl2", texture);
		check(feature_row(texture_report, "stateful_trigger_flags").find("\"status\": \"supported\"") != std::string::npos && feature_row(texture_report, "delayed_wall_actions").find("\"status\": \"supported\"") != std::string::npos, "Browser still rejects implemented texture scheduling or flags");
		auto message = boost;
		patch(message, offset, 29, 1);
		patch(message, offset + 4, 65536);
		patch(message, offset + 32, 0xffff, 2);
		const auto message_report = xl_compat::compatibility_json("message.rl2", message);
		check(xl_compat::runtime_blockers(xl_compat::inspect_level(message)).empty(), "Message action or inert target rejected before resource checks");
		check(feature_row(message_report, "level_messages").find("\"count\": 1") != std::string::npos && feature_row(message_report, "level_messages").find("\"status\": \"partial\"") != std::string::npos, "Message row hides the action or claims unchecked resource support");
		check(feature_row(message_report, "stateful_trigger_flags").find("\"status\": \"supported\"") != std::string::npos && feature_row(message_report, "delayed_wall_actions").find("\"status\": \"not_required\"") != std::string::npos, "Message duration was mistaken for an unsupported scheduler delay");
		patch(message, offset, 30, 1);
		const auto sound_report = xl_compat::compatibility_json("sound.rl2", message);
		check(xl_compat::runtime_blockers(xl_compat::inspect_level(message)).empty(), "Sound action or inert target rejected before resource checks");
		check(feature_row(sound_report, "named_sounds").find("\"count\": 1") != std::string::npos && feature_row(sound_report, "named_sounds").find("\"status\": \"partial\"") != std::string::npos, "Sound row hides the action or claims unchecked resource support");
		check(feature_row(sound_report, "stateful_trigger_flags").find("\"status\": \"supported\"") != std::string::npos && feature_row(sound_report, "delayed_wall_actions").find("\"status\": \"not_required\"") != std::string::npos, "Sound repeats were mistaken for an unsupported scheduler delay");
		auto spawns = boost;
		patch(spawns, offset, 28, 1);
		check(xl_compat::runtime_blockers(xl_compat::inspect_level(spawns)).empty(), "authored spawn action rejected");
		const auto spawn_report = xl_compat::compatibility_json("spawns.rl2", spawns);
		for (const auto id : { "spawn_points", "delayed_wall_actions", "stateful_trigger_flags" })
			check(feature_row(spawn_report, id).find("\"status\": \"supported\"") != std::string::npos, "spawn browser row rejects supported action");
		patch(spawns, offset + 2, 0, 1);
		rejects([&] { xl_compat::inspect_level(spawns); });
		for (const int type : { 14, 15, 28 })
			for (const auto field : { offset + 12, offset + 32 }) {
				auto invalid = bytes;
				patch(invalid, offset, type, 1);
				patch(invalid, field, 0xffff, 2);
				rejects([&] { xl_compat::inspect_level(invalid); });
				patch(invalid, field, field == offset + 12 ? 1 : 6, 2);
				rejects([&] { xl_compat::inspect_level(invalid); });
			}
		for (const int time : { -900001, -900000, -100, -99, 0, 99, 100, 900000, 900001, (-2147483647 - 1) }) {
			auto delayed = bytes;
			patch(delayed, offset + 8, static_cast<std::uint32_t>(time));
			const auto parsed = xl_compat::inspect_level(delayed);
			const bool found = std::any_of(parsed.unsupported.begin(), parsed.unsupported.end(), [](const xl_compat::Issue &issue) { return issue.feature == "teleport_delay"; });
			const auto magnitude = time < 0 ? -std::int64_t(time) : std::int64_t(time);
			check(!found, "implemented teleport scheduling remains blocked");
			const auto row = feature_row(xl_compat::compatibility_json("delay.rl2", delayed), "delayed_wall_actions");
			check(row.find(magnitude >= 100 && magnitude <= 900000 ? "\"count\": 1" : "\"count\": 0") != std::string::npos, "delay requirement count differs from reference boundaries");
			check(xl_compat::runtime_blockers(parsed).empty() == !found, "runtime admission ignored teleport scheduler requirement");
		}
	}
}

void open_wall_invalid_target_contract()
{
	for (const int version : { 15, 17, 23 }) {
		auto bytes = fixture(version);
		const auto inventory = xl_compat::inspect_level(bytes);
		const auto section = std::find_if(inventory.sections.begin(), inventory.sections.end(), [](const xl_compat::Section &s) { return s.name == "triggers"; });
		check(section != inventory.sections.end(), "missing fixture trigger section");
		const auto offset = static_cast<std::size_t>(section->offset);
		bytes.insert(bytes.begin() + offset, 52, 0);
		patch(bytes, inventory.game_offset + 75, 1);
		patch(bytes, offset, 9, 1);
		patch(bytes, offset + 2, 2, 1);
		patch(bytes, offset + 12, 0xffff, 2);
		patch(bytes, offset + 32, 2, 2);
		const auto decoded = xl_compat::inspect_level(bytes);
		check(decoded.triggers.size() == 1 && decoded.triggers[0].targets == std::vector<std::array<int, 2>>{ { 0, 0 } },
		      "Open-wall trigger did not retain its valid target after the invalid link");
		check(std::any_of(decoded.observations.begin(), decoded.observations.end(), [](const xl_compat::Issue &issue) {
			      return issue.feature == "ignored_invalid_open_wall_target" && issue.detail == "link 0 -1/2";
		      }),
		      "Dropped open-wall link lost its source observation");
	}
}

void object_trigger_inventory_contract(const char *directory = nullptr)
{
	for (const int profile : { 15, 17, 23, 34 }) {
		const int version = profile == 34 ? 15 : profile;
		auto bytes = fixture(version);
		const auto base = xl_compat::inspect_level(bytes);
		const auto game = base.game_offset;
		if (profile == 34) patch(bytes, game + 2, 34, 2);
		const auto old_trigger = std::find_if(base.sections.begin(), base.sections.end(), [](const xl_compat::Section &s) { return s.name == "triggers"; })->offset;
		bytes.resize(old_trigger);
		patch(bytes, game + 35, static_cast<std::uint32_t>(bytes.size()));
		patch(bytes, game + 39, 2);
		for (int i = 0; i < 2; ++i) {
			const auto start = bytes.size();
			bytes.resize(start + (version == 23 ? 80 : 79));
			patch(bytes, start, 2, 1);
		}
		const auto trigger = bytes.size();
		patch(bytes, game + 71, static_cast<std::uint32_t>(trigger));
		put(bytes, 3, 4);
		for (const int type : { 14, 0, 31 }) {
			put(bytes, type, 1);
			put(bytes, type == 14 ? 1024 | 8 : 16, 2);
			put(bytes, 1, 1);
			put(bytes, 0, 1);
			put(bytes, 5 * 65536, 4);
			put(bytes, 1000, 4);
			for (int i = 0; i < 10; ++i) put(bytes, 0, 2);
			put(bytes, type == 14 ? 0xffff : 0, 2);
			for (int i = 1; i < 10; ++i) put(bytes, 0, 2);
		}
		const auto owners = bytes.size();
		for (const int owner : { 1, 0, -1 }) {
			if (version != 23) {
				put(bytes, 32767, 2);
				put(bytes, 0xfffe, 2);
			}
			put(bytes, static_cast<std::uint32_t>(owner), 2);
		}
		const auto tail = bytes.size();
		if (version == 15) {
			put(bytes, 1, 2);
			for (int i = 1; i < 700; ++i) put(bytes, 0xffff, 2);
		} else if (version == 17) {
			put(bytes, 2, 2);
			for (const int value : { 0, 1, 1, 0 }) put(bytes, value, 2);
		}
		const auto decoded = xl_compat::inspect_level(bytes);
		check(decoded.object_triggers == 3 && decoded.object_trigger_records.size() == 3, "object trigger count/records lost");
		check(decoded.object_trigger_records[0].object == 1 && decoded.object_trigger_records[1].object == 0 && decoded.object_trigger_records[2].object == -1, "object owner order changed");
		check(decoded.object_trigger_records[0].action.flags == 1032 && decoded.object_trigger_records[0].action.targets[0][1] == -1, "wide flags or inert object teleport side lost");
		check(decoded.object_trigger_records[2].action.type == 31 && decoded.object_trigger_records[2].action.value == 5 * 65536 && decoded.object_trigger_records[2].action.time == 1000, "inspection normalized authored object fields");
		check(decoded.object_trigger_records[1].previous == (version == 23 ? -1 : 32767) && decoded.object_trigger_records[1].next == (version == 23 ? -1 : -2), "legacy inert links changed");
		check(decoded.object_trigger_heads.size() == (version == 15 ? 700u : 0u) && decoded.object_trigger_sparse_heads.size() == (version == 17 ? 2u : 0u), "reference layout changed");
		auto invalid_open = bytes;
		patch(invalid_open, trigger + 4 + 53, 9, 1);
		patch(invalid_open, trigger + 4 + 53 + 13, 0xffff, 2);
		patch(invalid_open, trigger + 4 + 53 + 33, 2, 2);
		const auto normalized_open = xl_compat::inspect_level(invalid_open);
		check(normalized_open.object_trigger_records[1].action.targets.empty(), "object open-wall retained an invalid target");
		check(std::any_of(normalized_open.observations.begin(), normalized_open.observations.end(), [](const xl_compat::Issue &issue) {
			      return issue.feature == "ignored_invalid_open_wall_target" && issue.record == 1 && issue.detail == "link 0 -1/2";
		      }),
		      "object open-wall lost its dropped target observation");
		const auto report = xl_compat::compatibility_json("objects.rl2", bytes);
		check(feature_row(report, "attached_trigger_count").find("\"count\": 3") != std::string::npos, "decoded object count remains unknown");
		check(feature_row(report, "object_triggers").find("\"status\": \"blocked\"") != std::string::npos && !xl_compat::runtime_blockers(decoded).empty(), "parsing enabled unverified object events");
		check(xl_compat::inventory_json(decoded).find("\"object_trigger_records\"") != std::string::npos, "decoded object action evidence missing");
		auto eligible = bytes;
		for (int i = 0; i < 3; ++i) {
			patch(eligible, trigger + 4 + i * 53, 14, 1);
			patch(eligible, trigger + 5 + i * 53, 8, 2);
		}
		const auto admitted = xl_compat::prepare_gameplay_probe(eligible);
		check(admitted.source.object_trigger_records.size() == 3, "probe discarded admitted object source records");
		for (int type : { 17, 18 }) {
			auto unsupported_resource = eligible;
			patch(unsupported_resource, trigger + 4, type, 1);
			rejects([&] { xl_compat::prepare_gameplay_probe(unsupported_resource); });
		}
		const auto admitted_report = xl_compat::compatibility_json("objects.rl2", eligible);
		check(feature_row(admitted_report, "attached_trigger_count").find("\"status\": \"partial\"") != std::string::npos, "native checkpoint claimed complete object qualification");
		auto chain = admitted.source;
		{
			auto empty = admitted.source;
			empty.object_trigger_records.resize(1);
			empty.object_triggers = 1;
			auto &action = empty.object_trigger_records[0].action;
			action.type = 0;
			action.targets = { { 0, 0 } };
			empty.segments[0].sides[0].wall = -1;
			for (int type : { 0, 9, 10, 11 }) {
				action.type = type;
				check(xl_compat::runtime_blockers(empty).empty(), "source wall no-op rejected an absent wall");
			}
			for (int type : { 1, 5, 6, 7, 8 }) {
				action.type = type;
				check(!xl_compat::runtime_blockers(empty).empty(), "unaudited wall action admitted an absent wall");
			}
			for (int type : { 0, 9, 10, 11 }) {
				action.type = type;
				action.targets = { { 0, 0 } };
				for (int wall : { -2, static_cast<int>(empty.walls.size()) }) {
					empty.segments[0].sides[0].wall = wall;
					check(!xl_compat::runtime_blockers(empty).empty(), "open-door admitted a malformed wall index");
				}
				empty.segments[0].sides[0].wall = -1;
				for (const auto target : { std::array<int, 2>{ -1, 0 }, std::array<int, 2>{ 0, -1 }, std::array<int, 2>{ 0, 6 }, std::array<int, 2>{ static_cast<int>(empty.segments.size()), 0 } }) {
					action.targets = { target };
					check(!xl_compat::runtime_blockers(empty).empty(), "open-door admitted invalid geometric coordinates");
				}
			}
		}
		chain.object_trigger_records.resize(1);
		chain.object_triggers = 1;
		chain.object_trigger_records[0].action.type = 31;
		chain.object_trigger_records[0].action.targets = { { 0, 0 } };
		chain.walls.resize(2);
		chain.walls[0].trigger = 0;
		chain.walls[1].trigger = 1;
		chain.segments[0].sides[0].wall = 0;
		chain.segments[0].sides[1].wall = 1;
		chain.triggers = { { 31, 0, 0, -1, { { 0, 1 } } }, { 14, 0, 0, -1, { { 0, 0 } } } };
		check(xl_compat::runtime_blockers(chain).empty(), "immediate nested object master blocked");
		chain.triggers[1].time = 1000;
		check(xl_compat::runtime_blockers(chain).empty(), "delayed object descendant was blocked");
		chain.triggers[1].time = -1;
		chain.triggers[1].targets.push_back({ 0, 1 });
		check(!xl_compat::runtime_blockers(chain).empty(), "object chain admitted duplicate-segment retry deadlock");
		chain.triggers[0].targets = { { 0, 0 } };
		check(xl_compat::runtime_blockers(chain).empty(), "bounded immediate cyclic object chain rejected");
		auto boost = eligible;
		patch(boost, trigger + 4, 15, 1);
		patch(boost, trigger + 37, 0, 2);
		check(xl_compat::prepare_gameplay_probe(boost).source.object_trigger_records[0].action.type == 15, "supported object speed boost rejected");
		auto spawns = boost;
		patch(spawns, trigger + 4, 28, 1);
		check(xl_compat::prepare_gameplay_probe(spawns).source.object_trigger_records[0].action.type == 28, "supported object spawn points rejected");
		patch(spawns, trigger + 7, 0, 1);
		rejects([&] { xl_compat::inspect_level(spawns); });
		for (const auto field : { trigger + 17, trigger + 37 }) {
			auto invalid = boost;
			patch(invalid, field, 0xffff, 2);
			rejects([&] { xl_compat::prepare_gameplay_probe(invalid); });
			patch(invalid, field, field == trigger + 17 ? 1 : 6, 2);
			rejects([&] { xl_compat::prepare_gameplay_probe(invalid); });
		}
		auto message = eligible;
		patch(message, trigger + 4, 29, 1);
		const auto prepared_message = xl_compat::prepare_gameplay_probe(message);
		const auto &message_action = prepared_message.source.object_trigger_records[0].action;
		check(message_action.type == 29 && message_action.time == admitted.source.object_trigger_records[0].action.time && message_action.value == admitted.source.object_trigger_records[0].action.value, "Message layout discarded authored ID or display duration");
		check(feature_row(xl_compat::compatibility_json("message.rl2", message), "level_messages").find("\"count\": 1") != std::string::npos, "Message browser omitted the object action");
		patch(message, trigger + 4, 30, 1);
		const auto prepared_sound = xl_compat::prepare_gameplay_probe(message);
		const auto &sound_action = prepared_sound.source.object_trigger_records[0].action;
		check(sound_action.type == 30 && sound_action.time == message_action.time && sound_action.value == message_action.value, "Sound layout discarded authored ID or repetitions");
		check(feature_row(xl_compat::compatibility_json("sound.rl2", message), "named_sounds").find("\"count\": 1") != std::string::npos, "Sound browser omitted the object action");
		patch(message, trigger + 4, 25, 1);
		check(xl_compat::prepare_gameplay_probe(message).source.object_trigger_records[0].action.type == 25 && feature_row(xl_compat::compatibility_json("countdown.rl2", message), "countdown_actions").find("\"count\": 1") != std::string::npos, "Countdown browser omitted the object action");
		patch(message, trigger + 4, 36, 1);
		for (int seconds : { -2147483647 - 1, -100, -1, 0, 99, 1000, 32767 }) {
			patch(message, trigger + 13, seconds);
			check(xl_compat::prepare_gameplay_probe(message).source.object_trigger_records[0].action.time == seconds && feature_row(xl_compat::compatibility_json("quake.rl2", message), "seismic_actions").find("\"count\": 1") != std::string::npos, "Mine-shake browser or object duration lost authored seconds");
		}
		patch(message, trigger + 13, 32768);
		rejects([&] { xl_compat::prepare_gameplay_probe(message); });
		check(feature_row(xl_compat::compatibility_json("quake.rl2", message), "seismic_actions").find("\"status\": \"blocked\"") != std::string::npos, "Overflow mine-shake duration passed the browser");
		patch(message, trigger + 13, -1);
		patch(message, trigger + 4, 34, 1);
		patch(message, trigger + 17, 0, 2);
		patch(message, trigger + 37, 0xffff, 2);
		check(xl_compat::prepare_gameplay_probe(message).source.object_trigger_records[0].action.type == 34 && feature_row(xl_compat::compatibility_json("disarm.rl2", message), "robot_disarming").find("\"count\": 1") != std::string::npos, "Disarm browser omitted object actions or rejected a bounded nonrobot target");
		patch(message, trigger + 17, 32767, 2);
		check(xl_compat::prepare_gameplay_probe(message).source.object_trigger_records[0].action.targets[0][0] == 32767, "Disarm slot was bounded by the authored object table instead of runtime lookup");
		patch(message, trigger + 5, 256, 2);
		rejects([&] { xl_compat::prepare_gameplay_probe(message); });
		check(feature_row(xl_compat::compatibility_json("invalid.rl2", message), "robot_disarming").find("\"status\": \"blocked\"") != std::string::npos, "Unsupported object disarm flags passed the browser");
		// Reprogramming remains distinct from disarming
		for (const int type : { 16, 26, 35 }) {
			auto bad = eligible;
			patch(bad, trigger + 4, type, 1);
			rejects([&] { xl_compat::prepare_gameplay_probe(bad); });
		}
		for (const int target : { -1, -32768 }) {
			auto spawn = eligible;
			patch(spawn, trigger + 4, 26, 1);
			patch(spawn, trigger + 17, static_cast<std::uint32_t>(target), 2);
			const auto prepared = xl_compat::prepare_gameplay_probe(spawn);
			check(prepared.source.object_trigger_records[0].action.targets[0][0] == target, "arbitrary spawn selection sentinel lost");
			patch(spawn, trigger + 7, 2, 1);
			patch(spawn, trigger + 19, 32767, 2);
			check(xl_compat::prepare_gameplay_probe(spawn).source.object_trigger_records[0].action.targets[1][0] == 32767, "inert extra spawn link was interpreted as geometry");
			auto owner = prepared.source;
			owner.objects[1].type = 7;
			check(xl_compat::runtime_blockers(owner).empty(), "damage-only powerup spawn was rejected despite having no damage event");
			owner.object_trigger_records[0].action.flags |= 128;
			check(xl_compat::blocker_message(xl_compat::runtime_blockers(owner)).find("robot boss owner") != std::string::npos, "autoplay powerup spawn was admitted");
			owner.object_trigger_records[0].action.flags &= ~128;
			owner.objects[1].type = 3;
			check(xl_compat::blocker_message(xl_compat::runtime_blockers(owner)).find("robot boss owner") != std::string::npos, "other nonrobot spawn owner was admitted");
		}
		for (const int flags : { 32, 64, 96, 255 }) {
			auto supported = eligible;
			patch(supported, trigger + 5, flags, 2);
			check(xl_compat::prepare_gameplay_probe(supported).source.object_trigger_records[0].action.flags == flags, "implemented object flag bits were rejected or lost");
		}
		for (const int flags : { 256, 32768 }) {
			auto bad = eligible;
			patch(bad, trigger + 5, flags, 2);
			rejects([&] { xl_compat::prepare_gameplay_probe(bad); });
		}
		auto retry_deadlock = eligible;
		patch(retry_deadlock, trigger + 7, 2, 1);
		rejects([&] { xl_compat::prepare_gameplay_probe(retry_deadlock); });
		auto capacity = admitted.source;
		capacity.object_trigger_records.resize(DXX_XL_MAX_TRIGGERS, capacity.object_trigger_records[0]);
		capacity.object_triggers = DXX_XL_MAX_TRIGGERS;
		check(xl_compat::runtime_blockers(capacity).empty(), "bounded object index endpoint was rejected");
		capacity.object_trigger_records.resize(DXX_XL_MAX_TRIGGERS + 1, capacity.object_trigger_records[0]);
		capacity.object_triggers = DXX_XL_MAX_TRIGGERS + 1;
		check(!xl_compat::runtime_blockers(capacity).empty(), "object trigger capacity silently exceeded reference index width");
		auto player_owner = admitted.source;
		player_owner.objects[1].type = 4;
		check(!xl_compat::runtime_blockers(player_owner).empty(), "unqualified player object ownership admitted");
		if (directory) {
			std::filesystem::create_directories(directory);
			std::ofstream file(std::filesystem::path(directory) / (std::to_string(profile) + ".rl2"), std::ios::binary);
			file.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
			file.close();
			check(bool(file), "cannot export object reference fixture");
		}
		rejects([&] { xl_compat::prepare_gameplay_probe(bytes); });
		for (const auto value : { 0x7fffffffU, 0xffffffffU }) {
			auto bad = bytes;
			patch(bad, trigger, value);
			rejects([&] { xl_compat::inspect_level(bad); });
		}
		for (const auto value : { 2, -2 }) {
			auto bad = bytes;
			patch(bad, owners + (version == 23 ? 0 : 4), static_cast<std::uint32_t>(value), 2);
			rejects([&] { xl_compat::inspect_level(bad); });
		}
		for (const auto field : { trigger + 4 + 13, trigger + 4 + 53 + 33 }) {
			auto bad = bytes;
			patch(bad, field, 0xffff, 2);
			rejects([&] { xl_compat::inspect_level(bad); });
		}
		for (const auto size : { trigger + 4, owners - 1, tail - 1, bytes.size() - 1 }) {
			auto bad = bytes;
			bad.resize(size);
			rejects([&] { xl_compat::inspect_level(bad); });
		}
		auto crossing_section = bytes;
		patch(crossing_section, game + 83, static_cast<std::uint32_t>(owners + 1));
		patch(crossing_section, game + 87, 1);
		rejects([&] { xl_compat::inspect_level(crossing_section); });
		if (version == 17) {
			for (const auto value : { 0xffffU, 32767U }) {
				auto bad = bytes;
				patch(bad, tail, value, 2);
				rejects([&] { xl_compat::inspect_level(bad); });
			}
		}
		bytes.push_back(0);
		rejects([&] { xl_compat::inspect_level(bytes); });
	}
}

void feature_contract()
{
	auto bytes = fixture();
	auto declared = bytes;
	patch(declared, declared.size() - 4, 1);
	const auto declaration_report = xl_compat::compatibility_json("declaration.rl2", declared);
	check(feature_row(declaration_report, "attached_trigger_count").find("\"count\": null") != std::string::npos, "unvalidated object declaration became inspected count");
	check(declaration_report.find("object trigger count exceeds section extent") != std::string::npos, "truncated object declaration was not rejected");
	auto nonempty_head = bytes;
	nonempty_head.resize(bytes.size() + 1400, 255);
	patch(nonempty_head, bytes.size(), 0, 2);
	const auto head_report = xl_compat::compatibility_json("head.rl2", nonempty_head);
	check(feature_row(head_report, "attached_trigger_count").find("\"count\": null") != std::string::npos, "nonempty object head reported absent");
	check(feature_row(head_report, "object_triggers").find("\"status\": \"unknown\"") != std::string::npos, "broad object row reported false absence");
	const auto inventory = xl_compat::inspect_level(bytes);
	const auto game = inventory.game_offset;
	// Append three wall teleports plus one boost and one camera, with neutral targets
	bytes.resize(bytes.size() - 4);
	for (const int type : { 14, 14, 14, 15, 16 }) {
		put(bytes, type, 1);
		bytes.resize(bytes.size() + 51);
	}
	put(bytes, 0, 4);
	patch(bytes, game + 75, 5);
	auto json = xl_compat::compatibility_json("features.rl2", bytes);
	auto row = feature_row(json, "wall_teleports");
	check(row.find("\"count\": 3") != std::string::npos && row.find("\"status\": \"supported\"") != std::string::npos, "immediate wall teleport feature count or support differs");
	check(feature_row(json, "cameras").find("\"status\": \"supported\"") != std::string::npos, "wall-camera support was not reported");
	check(json.find("Wall speed boosts") != std::string::npos && json.find("Wall camera triggers") != std::string::npos && json.find("Wall master triggers") != std::string::npos, "action counts lost wall-only scope");
	check(feature_row(json, "speed_boosts").find("\"count\": 1") != std::string::npos, "boost count");
	check(feature_row(json, "master_triggers").find("\"status\": \"not_required\"") != std::string::npos, "absent feature not distinct");
	bytes.at(inventory.mine_offset + 277) = 7;
	row = feature_row(xl_compat::compatibility_json("water.rl2", bytes), "water_segments");
	check(row.find("\"count\": 1") != std::string::npos && row.find("\"status\": \"partial\"") != std::string::npos, "water pilot generalized or missing");
	check(row.find("75%") != std::string::npos && row.find("fluid physics enabled") != std::string::npos && row.find("whole segment") != std::string::npos, "water explanation lost its conditional volume semantics");
	check(row.find("native save/replay") != std::string::npos && row.find("audible playback and full visual parity remain unqualified") != std::string::npos, "water explanation overclaims qualification");
	check(feature_row(json, "wall_teleports").find("excludes object-attached actions") != std::string::npos, "teleport explanation lost count scope");
	check(feature_row(json, "serialization").find("binary layout") != std::string::npos, "broad category has no explanation");
	check(json.find("\"explanation\": \"\"") == std::string::npos, "catalog emitted an empty feature explanation");
	for (const char *id : { "package_identity", "scoped_textures", "scoped_sounds", "scoped_music", "scoped_models", "companion_lighting", "package_options", "distribution_archive" }) {
		const auto package_row = feature_row(json, id);
		check(package_row.find("\"status\": \"unknown\"") != std::string::npos, "level-only report inferred package resource support or absence");
		check(package_row.find("Unknown - not inspected") != std::string::npos, "package evidence missing its inspection boundary");
	}
	bytes.pop_back();
	row = feature_row(xl_compat::compatibility_json("broken.rl2", bytes), "wall_teleports");
	check(row.find("\"count\": null") != std::string::npos, "failed parse leaked partial counts");
	patch(bytes, 4, 23);
	row = feature_row(xl_compat::compatibility_json("newer.rl2", bytes), "wall_teleports");
	check(row.find("\"count\": null") != std::string::npos, "unsupported version reported false zero");
}

void trigger_chain_inventory_contract()
{
	for (int version : { 15, 17, 23 }) {
		const auto original = fixture(version);
		const auto inventory = xl_compat::inspect_level(original);
		const auto &section = *std::find_if(inventory.sections.begin(), inventory.sections.end(), [](const auto &s) { return s.name == "triggers"; });
		for (int type : { 17, 18 })
			for (int value : { INT32_MIN, -65536, 0, 1, 196608, 327680, 13172736, INT32_MAX }) {
				auto bytes = original;
				bytes.insert(bytes.begin() + section.offset, 52, 0);
				patch(bytes, inventory.game_offset + 75, 1);
				patch(bytes, section.offset, type, 1);
				patch(bytes, section.offset + 1, 112, 1);
				patch(bytes, section.offset + 2, 1, 1);
				patch(bytes, section.offset + 4, value);
				patch(bytes, section.offset + 8, 500);
				patch(bytes, section.offset + 12, -32768, 2);
				patch(bytes, section.offset + 32, -32768, 2);
				const auto probe = xl_compat::prepare_gameplay_probe(bytes);
				check(probe.source.triggers[0].value == value && probe.source.triggers[0].targets[0] == std::array<int, 2>{ -32768, -32768 }, "resource action lost raw value or inert links");
				check(feature_row(xl_compat::compatibility_json("resource.rl2", bytes), "player_resource_actions").find("\"status\": \"supported\"") != std::string::npos, "browser blocks implemented resource action");
			}
		for (int type : { 31, 32, 33 }) {
			auto bytes = original;
			bytes.insert(bytes.begin() + section.offset, 52, 0);
			patch(bytes, inventory.game_offset + 75, 1);
			patch(bytes, section.offset, type, 1);
			patch(bytes, section.offset + 2, 1, 1);
			patch(bytes, section.offset + 8, 0xffffffff);
			const auto decoded = xl_compat::inspect_level(bytes);
			check(xl_compat::runtime_blockers(decoded).empty(), "immediate chain action rejected");
			if (type == 31)
				for (int value : { -65536, 0, 1, 65535, 65536, 131072 })
					for (int flags : { 0, 8, 128, 136 }) {
						auto authored = bytes;
						patch(authored, section.offset + 4, value);
						patch(authored, section.offset + 1, flags, 1);
						const auto translated = xl_compat::prepare_gameplay_probe(authored).stock_level;
						const auto read = [&](std::size_t offset) {
							std::uint32_t result = 0;
							for (unsigned i = 0; i < 4; ++i) result |= std::uint32_t(translated.at(offset + i)) << (i * 8);
							return static_cast<std::int32_t>(result);
						};
						const auto game = read(12), trigger = read(game + 71);
						const int expected = version < 23 ? 0 : value > 0 ? value / 65536
						                                                  : value;
						const int expected_flags = version == 23 && value > 0 ? (flags | 4) & (flags & 128 ? ~8 : ~0) : flags;
						check(read(trigger + 4) == expected && translated.at(trigger + 1) == expected_flags, "versioned master source counter normalization differs");
					}
			const auto row = feature_row(xl_compat::compatibility_json("chain.rl2", bytes), type == 31 ? "master_triggers" : "trigger_switches");
			check(row.find("\"status\": \"supported\"") != std::string::npos && row.find("\"count\": 1") != std::string::npos, "browser does not expose supported chain action");
			for (int flags : { 32, 64 }) {
				auto supported = bytes;
				patch(supported, section.offset + 1, flags, 1);
				check(xl_compat::runtime_blockers(xl_compat::inspect_level(supported)).empty(), "inert chain flag rejected");
			}
			for (int flags : { 8, 16, 32, 64, 96, 128, 24, 136, 152, 159, 255 }) {
				auto supported = bytes;
				patch(supported, section.offset + 1, flags, 1);
				check(xl_compat::runtime_blockers(xl_compat::inspect_level(supported)).empty(), "implemented stateful flags rejected");
			}
			for (int time : { -900001, -900000, -100, -99, 0, 99, 100, 900000, 900001, (-2147483647 - 1) }) {
				auto timed = bytes;
				patch(timed, section.offset + 8, static_cast<std::uint32_t>(time));
				check(xl_compat::runtime_blockers(xl_compat::inspect_level(timed)).empty(), "supported chain scheduling rejected");
			}
			for (auto field : { section.offset + 12, section.offset + 32 }) {
				auto bad = bytes;
				patch(bad, field, field == section.offset + 12 ? 1 : 6, 2);
				rejects([&] { xl_compat::inspect_level(bad); });
				patch(bad, field, 0xffff, 2);
				if (field == section.offset + 32 && type != 31) {
					const auto decoded = xl_compat::inspect_level(bad);
					check(xl_compat::runtime_blockers(decoded).empty(), "implemented effect-target early stop was rejected");
					const auto translated = xl_compat::prepare_source_runtime_probe(bad);
					check(translated.source.triggers[0].targets == decoded.triggers[0].targets && decoded.triggers[0].targets[0][1] == -1,
					      "source-owned effect target was discarded or changed to a wall target");
				} else rejects([&] { xl_compat::inspect_level(bad); });
			}
		}
	}
}

void version_17_contract()
{
	const auto bytes = fixture(17);
	const auto inventory = xl_compat::inspect_level(bytes);
	check(inventory.level_version == 17 && inventory.game_version == 36 && inventory.sections.size() == 10, "17/36 header layout");
	check(inventory.sections.back().name == "equipment" && inventory.sections.back().count == 0, "equipment section header lost");
	check(inventory.texture_colors.at(909).rgb[0] == 1 && inventory.texture_colors.at(909).rgb[1] == 0, "17 integer texture colors");
	check(inventory.object_trigger_heads.empty(), "empty sparse references changed inventory");
	auto no_tail = bytes;
	no_tail.resize(no_tail.size() - 2);
	check(xl_compat::inspect_level(no_tail).object_trigger_heads.empty(), "omitted neutral sparse-reference tail rejected");
	check(!xl_compat::prepare_gameplay_probe(bytes).stock_level.empty(), "audited 17/36 layout rejected");
	const auto compatibility = xl_compat::compatibility_json("fixture.rl2", bytes);
	check(compatibility.find("\"status\": \"eligible\"") != std::string::npos && compatibility.find("\"playable\": false") != std::string::npos, "17 inspection failed to distinguish eligibility from playability");
	auto bad = bytes;
	patch(bad, inventory.game_offset + 2, 33, 2);
	rejects([&] { xl_compat::inspect_level(bad); });
	bad = bytes;
	bad.pop_back();
	rejects([&] { xl_compat::inspect_level(bad); });
	bad = bytes;
	patch(bad, bad.size() - 2, 1, 2);
	rejects([&] { xl_compat::inspect_level(bad); });
	bad = bytes;
	bad.push_back(0);
	rejects([&] { xl_compat::inspect_level(bad); });
	bad = bytes;
	patch(bad, inventory.game_offset + 35 + 9 * 12, inventory.game_offset);
	patch(bad, inventory.game_offset + 39 + 9 * 12, 1);
	rejects([&] { xl_compat::inspect_level(bad); });
	auto equipment = bytes;
	patch(equipment, inventory.game_offset + 35 + 9 * 12, static_cast<std::uint32_t>(equipment.size()));
	patch(equipment, inventory.game_offset + 39 + 9 * 12, 1);
	equipment.resize(equipment.size() + 20);
	const auto with_equipment = xl_compat::inspect_level(equipment);
	rejects([&] { xl_compat::prepare_serialization_probe_17_36(equipment); });
	check(with_equipment.equipment.size() == 1 && with_equipment.equipment[0] == std::array<int, 6>{}, "legacy equipment payload silently dropped");
	equipment.pop_back();
	rejects([&] { xl_compat::inspect_level(equipment); });

	auto lights = bytes;
	const auto index_offset = lights.size();
	patch(lights, inventory.game_offset + 35 + 7 * 12, static_cast<std::uint32_t>(index_offset));
	patch(lights, inventory.game_offset + 39 + 7 * 12, 1);
	put(lights, 0, 2);
	put(lights, (300 << 3) | 5, 2);
	put(lights, 0, 2);
	patch(lights, inventory.game_offset + 35 + 8 * 12, static_cast<std::uint32_t>(lights.size()));
	patch(lights, inventory.game_offset + 39 + 8 * 12, 300);
	for (int i = 0; i < 300; ++i) {
		put(lights, 0, 2);
		put(lights, 4, 1);
		put(lights, 0, 1);
		for (int corner = 0; corner < 4; ++corner) put(lights, corner + 1, 1);
	}
	const auto decoded = xl_compat::inspect_level(lights);
	check(decoded.light_indices.at(0) == std::array<int, 4>{ 0, 5, 300, 0 } && decoded.delta_lights.size() == 300, "packed light count narrowed or side misdecoded");
	bad = lights;
	patch(bad, index_offset + 2, (300 << 3) | 7, 2);
	rejects([&] { xl_compat::inspect_level(bad); });
	bad = lights;
	patch(bad, index_offset + 2, (8191 << 3) | 5, 2);
	rejects([&] { xl_compat::inspect_level(bad); });
	lights.pop_back();
	rejects([&] { xl_compat::inspect_level(lights); });
}

void version_34_contract()
{
	auto bytes = fixture(15);
	auto inventory = xl_compat::inspect_level(bytes);
	patch(bytes, inventory.game_offset + 2, 34, 2);
	inventory = xl_compat::inspect_level(bytes);
	check(inventory.game_version == 34 && inventory.sections.size() == 9, "15/34 header added an equipment section");
	check(inventory.texture_colors.at(909).rgb[0] == 1, "15/34 double texture colors lost");
	check(!xl_compat::prepare_gameplay_probe(bytes).stock_level.empty(), "15/34 admission failed");
	auto bad = bytes;
	patch(bad, inventory.game_offset + 2, 35, 2);
	rejects([&] { xl_compat::inspect_level(bad); });
	auto lights = bytes;
	const auto index_offset = lights.size();
	patch(lights, inventory.game_offset + 35 + 7 * 12, static_cast<std::uint32_t>(index_offset));
	patch(lights, inventory.game_offset + 39 + 7 * 12, 1);
	put(lights, 0, 2);
	put(lights, (300 << 3) | 5, 2);
	put(lights, 0, 2);
	patch(lights, inventory.game_offset + 35 + 8 * 12, static_cast<std::uint32_t>(lights.size()));
	patch(lights, inventory.game_offset + 39 + 8 * 12, 300);
	for (int i = 0; i < 300; ++i) {
		put(lights, 0, 2);
		put(lights, 4, 1);
		put(lights, 0, 1);
		for (int corner = 0; corner < 4; ++corner) put(lights, corner + 1, 1);
	}
	const auto decoded = xl_compat::inspect_level(lights);
	check(decoded.light_indices.at(0) == std::array<int, 4>{ 0, 5, 300, 0 } && decoded.delta_lights.size() == 300, "packed light count narrowed or side misdecoded");
	bad = lights;
	patch(bad, index_offset + 2, (300 << 3) | 7, 2);
	rejects([&] { xl_compat::inspect_level(bad); });
	bad = lights;
	patch(bad, index_offset + 2, (8191 << 3) | 5, 2);
	rejects([&] { xl_compat::inspect_level(bad); });
	lights.pop_back();
	rejects([&] { xl_compat::inspect_level(lights); });
	auto byte_count = bytes;
	patch(byte_count, inventory.game_offset + 35 + 7 * 12, static_cast<std::uint32_t>(byte_count.size()));
	patch(byte_count, inventory.game_offset + 39 + 7 * 12, 1);
	put(byte_count, 0, 2);
	put(byte_count, 2, 1);
	put(byte_count, 3, 1);
	put(byte_count, 0, 2);
	patch(byte_count, inventory.game_offset + 35 + 8 * 12, static_cast<std::uint32_t>(byte_count.size()));
	patch(byte_count, inventory.game_offset + 39 + 8 * 12, 3);
	for (int i = 0; i < 3; ++i) {
		put(byte_count, 0, 2);
		put(byte_count, 4, 1);
		put(byte_count, 0, 1);
		for (int corner = 0; corner < 4; ++corner) put(byte_count, corner + 1, 1);
	}
	const auto qualified = xl_compat::inspect_level(byte_count);
	check(qualified.light_indices.at(0) == std::array<int, 4>{ 0, 2, 3, 0 } &&
	          std::any_of(qualified.observations.begin(), qualified.observations.end(), [](const auto &item) { return item.feature == "byte_count_light_indices"; }),
	      "Complete 15/34 byte-count table was not qualified");
	bad = byte_count;
	patch(bad, index_offset + 3, 2, 1);
	rejects([&] { xl_compat::inspect_level(bad); });
	unsigned light_cases = 0;
	for (int version : { 33, 34 })
		for (int count : { 0, 1, 31, 32, 127, 128, 255, 256, 300, 8191 })
			for (int side = 0; side < 8; ++side) {
				if (version == 33 && count > 255) continue;
				auto sample = fixture(15);
				const auto game = xl_compat::inspect_level(sample).game_offset;
				patch(sample, game + 2, version, 2);
				patch(sample, game + 35 + 7 * 12, static_cast<std::uint32_t>(sample.size()));
				patch(sample, game + 39 + 7 * 12, 1);
				put(sample, 0, 2);
				put(sample, (count << (version == 34 ? 3 : 8)) | side, 2);
				put(sample, 0, 2);
				patch(sample, game + 35 + 8 * 12, static_cast<std::uint32_t>(sample.size()));
				patch(sample, game + 39 + 8 * 12, count);
				for (int delta = 0; delta < count; ++delta) {
					put(sample, 0, 2);
					put(sample, 4, 1);
					put(sample, 0, 1);
					for (int c = 0; c < 4; ++c) put(sample, c + 1, 1);
				}
				if (side >= 6) rejects([&] { xl_compat::inspect_level(sample); });
				else check(xl_compat::inspect_level(sample).light_indices.at(0) == std::array<int, 4>{ 0, side, count, 0 }, "Old/packed light boundary decoded incorrectly");
				++light_cases;
			}
	check(light_cases == 136, "Incomplete old/packed light boundary matrix");
	for (int flags = 0; flags < 256; ++flags) {
		auto flagged = fixture(15, flags);
		patch(flagged, xl_compat::inspect_level(flagged).game_offset + 2, 34, 2);
		const auto decoded = xl_compat::inspect_level(flagged);
		check(decoded.segments[0].flags == flags && decoded.observations.size() == (flags & 0xfc ? 1u : 0u), "15/34 reserved flags changed");
		check(xl_compat::runtime_blockers(decoded).empty(), "15/34 reserved flags treated as gameplay");
	}
}

void version_21_contract()
{
	const auto with_objects = [](std::vector<std::pair<unsigned, unsigned>> objects) {
		auto bytes = fixture(21);
		const auto game = xl_compat::inspect_level(bytes).game_offset;
		const auto start = bytes.size() - 4; // The trigger section follows the objects
		bytes.insert(bytes.begin() + start, objects.size() * 80, 0);
		patch(bytes, game + 35, start);
		patch(bytes, game + 39, objects.size());
		patch(bytes, game + 71, start + objects.size() * 80);
		for (std::size_t i = 0; i < objects.size(); ++i) {
			bytes[start + i * 80] = 7;
			bytes[start + i * 80 + 1] = objects[i].first;
			bytes[start + i * 80 + 6] = objects[i].second;
		}
		return bytes;
	};
	const auto marked = with_objects({ { 1, 1 }, { 2, 0 }, { 3, 255 }, { 4, 0 }, { 5, 1 } });
	const auto selected = xl_compat::prepare_source_runtime_probe(marked, false, true);
	const auto control = xl_compat::prepare_source_runtime_probe(with_objects({ { 2, 0 }, { 4, 0 } }));
	check(selected.stock_level == control.stock_level && selected.source.objects.size() == 2 &&
	          selected.source.objects[0].id == 2 && selected.source.objects[1].id == 4,
	      "singleplayer object slots differ from original compact order");
	check(xl_compat::inspect_level(marked).objects.size() == 5, "inspection lost multiplayer-only object records");
	rejects([&] { xl_compat::prepare_source_runtime_probe(marked, false, false); });
	for (int flags = 0; flags < 256; ++flags) {
		const auto prepared = xl_compat::prepare_gameplay_probe(fixture(21, flags));
		check(prepared.source.game_version == 40 && prepared.source.segments.at(0).flags == flags, "21/40 translation lost the authored flags");
		check(prepared.source.observations.size() == (flags & 0xfc ? 1u : 0u), "21/40 reserved segment flag observation count");
	}
	auto bytes = single_wall_fixture(21);
	const auto base = xl_compat::inspect_level(bytes);
	// Actual game40 widths override legacy declared sizes, as in original Dinter
	patch(bytes, base.game_offset + 55, 24);
	const auto table = bytes.size();
	patch(bytes, base.game_offset + 107, static_cast<unsigned>(table));
	patch(bytes, base.game_offset + 111, 1);
	patch(bytes, base.game_offset + 115, 16);
	const auto extras = base.game_offset - (8 + 6 + 910) * 13 - 13;
	patch(bytes, extras, 4, 1);
	patch(bytes, extras + 1, 0, 1);
	for (unsigned value : { 1u, 0u, 65536u, 327680u }) put(bytes, value, 4);
	put(bytes, 0xffff, 2);
	put(bytes, 0x7fff, 2);
	const auto probe = xl_compat::prepare_source_runtime_probe(bytes);
	check(probe.source.matcens.size() == 1 && probe.source.matcens[0] == std::array<int, 6>{ 1, 0, 65536, 327680, -1, 32767 }, "21/40 producer width or signed fields differ");
	check(probe.source.walls.size() == 1 && probe.source.sections[1].declared_size == 24, "21/40 declared wall width was used as stride");
	const auto &stock = probe.stock_level;
	const auto read = [&](std::size_t at, int width = 4) {
		unsigned value = 0;
		for (int i = 0; i < width; ++i) value |= unsigned(stock.at(at + i)) << (i * 8);
		return value;
	};
	const auto game = read(12), wall = read(game + 47), producer = read(game + 107);
	check(read(game + 2, 2) == 32 && read(game + 4) == 143 && stock.at(game + 143) == 0, "21/40 equipment header removal displaced the native name");
	check(read(game + 55) == 24 && wall + 24 <= stock.size() && stock.at(wall + 19) == 255 && stock.at(wall + 21) == 1, "21/40 wall flags shifted following native fields");
	check(read(game + 115) == 20 && producer + 20 <= stock.size() && read(producer) == 1 && read(producer + 8) == 65536 && read(producer + 12) == 327680 && read(producer + 16, 2) == 0 && read(producer + 18, 2) == 0, "21/40 producer offset or native station assignment differs");
	for (std::size_t cut = table; cut < bytes.size(); ++cut) {
		auto truncated = bytes;
		truncated.resize(cut);
		rejects([&] { xl_compat::inspect_level(truncated); });
	}
	for (int version : { 20, 24 }) {
		auto adjacent = bytes;
		patch(adjacent, 4, version);
		rejects([&] { xl_compat::inspect_level(adjacent); });
	}
	for (int game_version : { 33, 34, 36, 39, 41 }) {
		auto wrong_pair = bytes;
		patch(wrong_pair, base.game_offset + 2, game_version, 2);
		rejects([&] { xl_compat::inspect_level(wrong_pair); });
	}
	// Invalid target rows retain their bytes and require the owned runtime
	for (int side : { 6, 34, 255 }) {
		auto invalid = bytes;
		patch(invalid, base.game_offset + 131, static_cast<unsigned>(invalid.size()));
		patch(invalid, base.game_offset + 135, 1);
		patch(invalid, base.game_offset + 139, 8);
		put(invalid, 0, 2);
		put(invalid, side, 1);
		for (int i = 0; i < 5; ++i) put(invalid, 0, 1);
		const auto decoded = xl_compat::prepare_source_runtime_probe(invalid).source;
		check(decoded.delta_lights.size() == 1 && decoded.delta_lights[0][1] == side && !xl_compat::valid_light_delta(decoded, decoded.delta_lights[0]), "Invalid target row was normalized or declared valid");
		rejects([&] { xl_compat::prepare_gameplay_probe(invalid); });
	}
	std::cout << "21/40 legacy declared widths, native offsets, producer assignment and rejection controls passed\n";
}

void version_23_contract()
{
	const auto bytes = fixture(23);
	const auto inventory = xl_compat::inspect_level(bytes);
	check(inventory.level_version == 23 && inventory.game_version == 40, "23/40 versions");
	check(inventory.segments.at(0).properties == 0 && inventory.segments.at(0).damage == std::array<int, 2>{ 0, 0 }, "split properties lost");
	check(inventory.segments.at(0).light == 65536, "split properties shifted ambient light");
	check(!xl_compat::prepare_gameplay_probe(bytes).stock_level.empty(), "23/40 normal translation failed");
	check(!xl_compat::prepare_serialization_probe_23_40(bytes).stock_level.empty(), "23/40 qualification failed");
	rejects([&] { xl_compat::prepare_serialization_probe_23_40(fixture(17)); });
	const auto segment = inventory.mine_offset + 277;
	{
		auto repair = bytes;
		patch(repair, segment, 2, 1);
		const auto translated = xl_compat::prepare_gameplay_probe(repair);
		check(!translated.stock_level.empty(), "Modern repair translation rejected");
		const auto row = feature_row(xl_compat::compatibility_json("repair.rl2", repair), "repair_centers");
		check(row.find("\"count\": 1") != std::string::npos && row.find("\"status\": \"supported\"") != std::string::npos, "Repair browser contract missing");
		auto legacy = fixture(17);
		patch(legacy, xl_compat::inspect_level(legacy).mine_offset + 277, 2, 1);
		check(!xl_compat::prepare_gameplay_probe(legacy).stock_level.empty(), "17/36 repair translation rejected");
		check(feature_row(xl_compat::compatibility_json("oldrepair.rl2", legacy), "repair_centers").find("\"status\": \"supported\"") != std::string::npos, "17/36 repair browser contract missing");
		legacy = fixture(15);
		patch(legacy, xl_compat::inspect_level(legacy).mine_offset + 277, 2, 1);
		rejects([&] { xl_compat::prepare_gameplay_probe(legacy); });
	}
	for (const int function : { 7, 8, 13 }) {
		auto bad = bytes;
		patch(bad, segment, function, 1);
		const auto decoded = xl_compat::inspect_level(bad);
		check(std::any_of(decoded.unsupported.begin(), decoded.unsupported.end(), [](const auto &issue) { return issue.feature == "segment_function_v21"; }), "modern function confused with old water/no-damage");
		const auto report = xl_compat::compatibility_json("modern-function.rl2", bad);
		check(feature_row(report, "water_segments").find("\"count\": 0") != std::string::npos && feature_row(report, "no_damage_segments").find("\"count\": 0") != std::string::npos, "browser confuses modern functions with old properties");
		if (function == 13) rejects([&] { xl_compat::prepare_serialization_probe_23_40(bad); });
		else {
			const auto team = xl_compat::prepare_gameplay_probe(bad);
			check(team.source.segments.at(0).function == function && team.stock_level == xl_compat::prepare_gameplay_probe(bytes).stock_level,
			      "Team room lost its XL function or changed classic singleplayer behavior");
		}
	}
	for (const int property : { 1, 2, 4, 8, 16, 32, 64, 128 }) {
		auto bad = bytes;
		patch(bad, segment + 4, property, 1);
		check(xl_compat::inspect_level(bad).segments.at(0).properties == property, "property bit lost");
		if (property == 16) {
			const auto outdoors = xl_compat::prepare_source_runtime_probe(bad);
			check(outdoors.source.segments.at(0).properties == 16 && outdoors.stock_level == xl_compat::prepare_source_runtime_probe(bytes).stock_level, "Outdoors property lost its source owner or changed the classic shadow");
			continue;
		}
		if (property == 32 || property == 64) {
			check(!xl_compat::prepare_gameplay_probe(bad).stock_level.empty(), "Modern fog geometry was not translated");
			continue;
		}
		if (property == 1 || property == 2 || property == 4 || property == 8) {
			const auto row = feature_row(xl_compat::compatibility_json("modern-property.rl2", bad), property == 1 ? "water_segments" : property == 2 ? "lava_segments"
			                                                                                                                       : property == 4   ? "blocked_segments"
			                                                                                                                                         : "no_damage_segments");
			check(row.find("\"count\": 1") != std::string::npos && row.find("\"status\": \"supported\"") != std::string::npos, "browser lost split no-damage support");
			check(!xl_compat::prepare_gameplay_probe(bad).stock_level.empty(), "modern no-damage was not translated");
			continue;
		}
		rejects([&] { xl_compat::prepare_serialization_probe_23_40(bad); });
	}
	for (const int damage : { -32768, -1, 1, 32767 }) {
		auto bad = bytes;
		patch(bad, segment + 5, damage, 2);
		patch(bad, segment + 7, damage, 2);
		check(xl_compat::inspect_level(bad).segments.at(0).damage == std::array<int, 2>{ damage, damage }, "signed damage changed");
		check(xl_compat::runtime_blockers(xl_compat::inspect_level(bad)).empty(), "Signed segment rates remain blocked");
		check(!xl_compat::prepare_source_runtime_probe(bad).stock_level.empty(), "Signed segment rates failed translation");
	}
	for (int bits = 0; bits < 256; ++bits) {
		auto combined = bytes;
		patch(combined, segment + 4, bits, 1);
		const auto decoded = xl_compat::inspect_level(combined);
		check(xl_compat::runtime_blockers(decoded).empty() == !(bits & ~(15 | 16 | 32 | 64)), "normal modern admission accepted unsupported property combination");
		check(xl_compat::runtime_blockers(decoded, true).empty() == !(bits & ~(15 | 16 | 32 | 64)), "experimental water profile accepted unrelated property bits");
		if (bits == 1 || bits == 9) {
			check(!xl_compat::prepare_gameplay_probe(combined).stock_level.empty(), "normal modern water combination translation failed");
			for (int actor = 0; actor < 3; ++actor) {
				auto water_actor = decoded;
				if (actor == 2) water_actor.segments.at(0).function = 4;
				else {
					xl_compat::Object object{};
					if (actor == 0) object.type = 2;
					else {
						object.contains_type = 2;
						object.contains_count = 1;
					}
					water_actor.objects.push_back(object);
				}
				const auto blockers = xl_compat::runtime_blockers(water_actor);
				check(actor == 2 ? xl_compat::blocker_message(blockers).find("generator assignment") != std::string::npos : blockers.empty(), "modern water actor admission lost its independent generator assignment gate");
			}
		}
	}
	auto bad = bytes;
	patch(bad, inventory.game_offset + 2, 36, 2);
	rejects([&] { xl_compat::inspect_level(bad); });
	bad = bytes;
	bad.pop_back();
	rejects([&] { xl_compat::inspect_level(bad); });
}

void invalid_light_row_contract()
{
	const std::vector<std::array<int, 7>> delta{ { 1, 2, 0, 1, 2, 3, 4 } };
	const auto tables = [&](const Bytes &base) {
		return xl_test::changing_light_tables(base, { { -32768, 0, 0, 35 }, { 0, 0, 4, 0 }, { 0, 2, 1, 0 } }, delta);
	};
	for (const int version : { 22, 23, 27 }) {
		const auto rooms = fixture(version, 0, 2, 0, true);
		const auto filtered = xl_compat::prepare_source_runtime_probe(tables(rooms)).source;
		check(filtered.light_indices == std::vector<std::array<int, 4>>{ { 0, 2, 1, 0 } } && filtered.delta_lights == delta,
		      "Inert portal sources reached playback or changed the valid source");
		check(std::count_if(filtered.observations.begin(), filtered.observations.end(), [](const auto &row) { return row.feature == "inert_light_index"; }) == 2,
		      "Missing inert light source diagnostics");
		rejects([&] { xl_compat::prepare_gameplay_probe(tables(rooms)); });
		rejects([&] { xl_compat::inspect_level(tables(fixture(version))); });
		for (const auto &target : { std::array<int, 5>{ 0, 0, 1, 0, 32 }, { 1, 1, 1, 0, 32 } })
			rejects([&] { xl_compat::inspect_level(tables(xl_test::flicker_table(rooms, { target }))); });
	}
	const std::vector<std::array<int, 4>> indices{ { 0, 0, 4, 0 }, { 0, 0, 4, 1 } };
	const std::vector<std::array<int, 7>> deltas{ { -1, 0, 219, 1, 2, 3, 4 }, { 0, 0, 9, 0, 127, 128, 255 }, { 0, 6, 0, 5, 6, 7, 8 }, { 0, 5, 128, 10, 20, 30, 40 }, { 1, 255, 255, 11, 12, 13, 14 } };
	for (int version : { 15, 17, 21, 23, 25, 27 }) {
		const auto bytes = xl_test::changing_light_tables(fixture(version), indices, deltas);
		const auto probe = xl_compat::prepare_source_runtime_probe(bytes);
		check(probe.source.light_indices == indices && probe.source.delta_lights == deltas, "Invalid raw rows, padding or overlapping ranges were rewritten");
		for (int i = 0; i < 5; ++i) check(xl_compat::valid_light_delta(probe.source, probe.source.delta_lights[i]) == (i == 1 || i == 3), "Delta target validity differs");
		check(std::count_if(probe.source.observations.begin(), probe.source.observations.end(), [](const auto &row) { return row.feature == "invalid_light_delta"; }) == 3, "Invalid target diagnostic rows missing");
		rejects([&] { xl_compat::prepare_gameplay_probe(bytes); });
		for (std::size_t cut = bytes.size() - 8; cut < bytes.size(); ++cut) {
			auto truncated = bytes;
			truncated.resize(cut);
			rejects([&] { xl_compat::inspect_level(truncated); });
		}
		for (const auto range : { std::array<int, 4>{ -1, 0, 1, 0 }, { 0, 0, 6, 0 }, { 0, 0, 1, 5 } }) {
			const auto invalid = xl_test::changing_light_tables(fixture(version), { range }, deltas);
			if (range[0] == -1 && (version == 23 || version == 27)) {
				const auto source = xl_compat::prepare_source_runtime_probe(invalid).source;
				check(source.light_indices.empty() && source.delta_lights == deltas, "Impossible source entered the runtime light index");
			} else {
				rejects([&] { xl_compat::inspect_level(invalid); });
			}
		}
	}
	std::cout << "Six-layout invalid delta validity, exact raw-row retention and structural bounds passed\n";
}

void owned_light_contract()
{
	for (int version : { 15, 17, 23 }) {
		const int maximum = version == 15 ? 255 : 8191;
		for (const auto range : { std::array<int, 2>{ 0, 0 }, { 0, 127 }, { 0, 128 }, { 0, 255 }, { 32767, 2 }, { 32768, 255 }, { 65535, 1 }, { 65535, maximum } }) {
			const int first = range[0], count = range[1];
			std::vector<std::array<int, 4>> indices(501, { 0, 5, count, first });
			std::vector<std::array<int, 7>> deltas(first + count, { 0, 4, 0, 1, 2, 3, 4 });
			const auto bytes = xl_test::changing_light_tables(fixture(version), indices, deltas);
			const auto inventory = xl_compat::inspect_level(bytes);
			check(xl_compat::runtime_blockers(inventory).empty(), "Full-width XL light tables retained a stock capacity gate");
			const auto probe = xl_compat::prepare_source_runtime_probe(bytes);
			check(probe.source.light_indices == indices && probe.source.delta_lights == deltas, "Owned runtime changed full-width authored light records");
			const auto read32 = [&](std::size_t at) {
				std::uint32_t value = 0;
				for (int b = 0; b < 4; ++b) value |= std::uint32_t(probe.stock_level.at(at + b)) << (b * 8);
				return value;
			};
			const auto game = read32(12);
			for (int section : { 7, 8 })
				check(read32(game + 35 + section * 12) == UINT32_MAX && !read32(game + 39 + section * 12), "Owned runtime retained an active narrowed stock light shadow");
			rejects([&] { xl_compat::prepare_gameplay_probe(bytes); });
			if (!deltas.empty()) {
				auto truncated = bytes;
				truncated.pop_back();
				rejects([&] { xl_compat::prepare_source_runtime_probe(truncated); });
			}
		}
	}
	std::cout << "24 source-owned light table contracts passed across source layouts, 501 rows and full first/count widths\n";
}

void owned_flicker_contract()
{
	for (int version : { 15, 17, 23 })
		for (int count : { 0, 1, 100, 101, 257 }) {
			std::vector<std::array<int, 5>> rows(count, { 0, 0, INT32_MIN, 123, 16384 });
			const auto bytes = xl_test::flicker_table(fixture(version), rows);
			const auto parsed = xl_compat::inspect_level(bytes);
			check(parsed.flicker_lights == rows && xl_compat::runtime_blockers(parsed).empty(), "Owned flicker layout/capacity rejected");
			const auto runtime = xl_compat::prepare_source_runtime_probe(bytes);
			check(runtime.source.flicker_lights == rows, "Owned flicker source lost phase or identity");
			const auto at = static_cast<std::size_t>(parsed.flicker_offset);
			check(!runtime.stock_level[at] && !runtime.stock_level[at + 1] && !runtime.stock_level[at + 2] && !runtime.stock_level[at + 3], "Private runtime retained a stock flicker shadow");
			if (count > 100) rejects([&] { xl_compat::prepare_gameplay_probe(bytes); });
			if (count) {
				rows.back()[4] = -1;
				const auto negative = xl_test::flicker_table(fixture(version), rows);
				check(xl_compat::prepare_source_runtime_probe(negative).source.flicker_lights == rows, "Signed flicker delay was lost in translation");
				rows.back()[4] = 0;
				check(xl_compat::runtime_blockers(xl_compat::inspect_level(xl_test::flicker_table(fixture(version), rows))).empty(), "Source-disabled zero-delay flicker rejected");
				rows.back()[1] = 6;
				rejects([&] { xl_compat::inspect_level(xl_test::flicker_table(fixture(version), rows)); });
			}
		}
}

void light_count_contract()
{
	for (const int count : { 0, 1, 127, 128, 255 }) {
		auto bytes = fixture();
		const auto game = xl_compat::inspect_level(bytes).game_offset;
		patch(bytes, game + 35 + 7 * 12, static_cast<std::uint32_t>(bytes.size()));
		patch(bytes, game + 39 + 7 * 12, 1);
		patch(bytes, game + 43 + 7 * 12, 6);
		put(bytes, 0, 2);
		put(bytes, 5, 1);
		put(bytes, count, 1);
		put(bytes, 0, 2);
		patch(bytes, game + 35 + 8 * 12, static_cast<std::uint32_t>(bytes.size()));
		patch(bytes, game + 39 + 8 * 12, count);
		patch(bytes, game + 43 + 8 * 12, 8);
		for (int i = 0; i < count; ++i) {
			put(bytes, 0, 2);
			put(bytes, 4, 1);
			put(bytes, 0, 1);
			for (int corner = 0; corner < 4; ++corner) put(bytes, corner + 1, 1);
		}
		const auto inventory = xl_compat::inspect_level(bytes);
		check(inventory.light_indices.at(0)[2] == count, "source light count was narrowed");
		check(xl_compat::runtime_blockers(inventory).empty(), "losslessly representable light count rejected");
		const auto translated = xl_compat::prepare_gameplay_probe(bytes).stock_level;
		const auto read = [&](std::size_t offset, int width) {
			unsigned value = 0;
			for (int i = 0; i < width; ++i) value |= unsigned(translated.at(offset + i)) << (8 * i);
			return value;
		};
		const auto translated_game = read(12, 4);
		const auto table = read(translated_game + 35 + 7 * 12, 4);
		const auto records = read(translated_game + 39 + 7 * 12, 4);
		check(records == unsigned(count ? (count + 126) / 127 : 1), "translated light table size differs");
		int covered = 0;
		for (unsigned i = 0; i < records; ++i) {
			const auto record = table + i * 6;
			check(read(record, 2) == 0 && read(record + 2, 1) == 5 && read(record + 4, 2) == unsigned(covered), "split light source or target order changed");
			const auto chunk = read(record + 3, 1);
			check(chunk <= 127 && (chunk || !count), "split light count is not representable");
			covered += chunk;
		}
		check(covered == count, "split light targets lost");
		if (count == 128) {
			for (const int copies : { 250, 251 }) {
				auto crowded = bytes;
				const auto index_offset = inventory.sections.at(7).offset;
				const Bytes record(bytes.begin() + index_offset, bytes.begin() + index_offset + 6);
				for (int i = 1; i < copies; ++i)
					crowded.insert(crowded.begin() + index_offset, record.begin(), record.end());
				patch(crowded, game + 39 + 7 * 12, copies);
				patch(crowded, game + 35 + 8 * 12, inventory.sections.at(8).offset + (copies - 1) * 6);
				if (copies == 250) xl_compat::prepare_gameplay_probe(crowded);
				else {
					check(xl_compat::runtime_blockers(xl_compat::inspect_level(crowded)).empty(), "Owned XL light tables retained the stock split capacity gate");
					rejects([&] { xl_compat::prepare_gameplay_probe(crowded); });
					check(xl_compat::prepare_source_runtime_probe(crowded).source.light_indices.size() == 251, "Owned runtime lost full source light records");
				}
			}
		}
	}
}

void serialization_17_contract()
{
	for (const int count : { 0, 1, 31, 32, 127, 128, 255, 300, 8191 }) {
		auto bytes = fixture(17, 0xfc);
		const auto game = xl_compat::inspect_level(bytes).game_offset;
		const auto read = [](const Bytes &data, std::size_t offset, int width = 4) {
			unsigned value = 0;
			for (int i = 0; i < width; ++i) value |= unsigned(data.at(offset + i)) << (i * 8);
			return value;
		};
		// An actual name must follow the retained nine-section header
		bytes.insert(bytes.begin() + game + 155, { 'L', '1', '7' });
		patch(bytes, game + 71, read(bytes, game + 71) + 3);
		patch(bytes, game + 27, read(bytes, game + 71));
		patch(bytes, game + 35 + 7 * 12, static_cast<unsigned>(bytes.size()));
		patch(bytes, game + 39 + 7 * 12, 1);
		put(bytes, 0, 2);
		put(bytes, (count << 3) | 5, 2);
		put(bytes, 0, 2);
		patch(bytes, game + 35 + 8 * 12, static_cast<unsigned>(bytes.size()));
		patch(bytes, game + 39 + 8 * 12, count);
		for (int i = 0; i < count; ++i) {
			put(bytes, 0, 2);
			put(bytes, 4, 1);
			put(bytes, 0, 1);
			for (int corner = 0; corner < 4; ++corner) put(bytes, corner + 1, 1);
		}
		const auto source = xl_compat::inspect_level(bytes);
		const auto converted = xl_compat::prepare_serialization_probe_17_36(bytes);
		const auto &out = converted.stock_level;
		const auto output_game = read(out, 12);
		check(read(out, 4) == 8 && read(out, output_game + 2, 2) == 32 && read(out, output_game + 4) == 143, "17/36 output header differs");
		check(std::string(out.begin() + output_game + 143, out.begin() + output_game + 146) == "L17", "equipment descriptor displaced level name");
		check(converted.source.segments[0].flags == 0xfc, "layout qualification masked reserved source bits");
		for (const auto field : { 27, 71, 35 + 8 * 12 })
			check(read(out, output_game + field) == read(bytes, game + field) - game + output_game - 12, "retained section offset not rebased");
		const auto delta = read(out, output_game + 35 + 8 * 12);
		check(std::equal(bytes.begin() + source.sections[8].offset, bytes.end(), out.begin() + delta), "delta payload changed");
		const auto table = read(out, output_game + 35 + 7 * 12), records = read(out, output_game + 39 + 7 * 12);
		check(records == unsigned(count ? (count + 126) / 127 : 1), "17/36 light split count differs");
		unsigned covered = 0;
		for (unsigned i = 0; i < records; ++i) {
			check(read(out, table + i * 6, 2) == 0 && read(out, table + i * 6 + 2, 1) == 5 &&
			          read(out, table + i * 6 + 4, 2) == covered,
			      "17/36 light side or target order changed");
			const auto chunk = read(out, table + i * 6 + 3, 1);
			check(chunk <= 127 && (chunk || !count), "17/36 light count unrepresentable");
			covered += chunk;
		}
		check(covered == unsigned(count), "17/36 light targets lost");
		check(xl_compat::prepare_gameplay_probe(bytes).stock_level == out, "normal admission differs from qualified 17/36 translation");
		bytes.at(source.mine_offset + 277) = 14;
		rejects([&] { xl_compat::prepare_gameplay_probe(bytes); });
		rejects([&] { xl_compat::prepare_serialization_probe_17_36(bytes); });
	}
	rejects([&] { xl_compat::prepare_serialization_probe_17_36(fixture()); });
	std::cout << "17/36 layout qualification: normal admission, header removal, retained offsets, packed counts 0..8191; legacy skybox remains rejected\n";
}

void segment_flags_contract()
{
	for (const int version : { 17, 18, 19 })
		for (int flags = 0; flags < 256; ++flags) {
			const auto bytes = fixture(version, flags);
			const auto v = xl_compat::inspect_level(bytes);
			check(v.segments.at(0).flags == flags, "Raw segment flags changed in a qualified legacy layout");
			check(v.observations.size() == (flags & 0xfc ? 1u : 0u), "reserved-bit observation count");
			if (flags & 0xfc) {
				check(v.observations[0].feature == "reserved_segment_flags" && v.observations[0].detail == std::to_string(flags), "reserved flags lost source value");
				check(xl_compat::inventory_json(v).find("reserved_segment_flags") != std::string::npos, "reserved flags omitted from report");
			}
			const auto blockers = xl_compat::runtime_blockers(v);
			check(blockers.empty(), "Reserved flags blocked a qualified legacy layout");
			check(xl_compat::prepare_gameplay_probe(bytes).source.segments.at(0).flags == flags, "normal translation lost reserved flags");
		}
	const auto legacy_bytes = fixture(15, 255);
	const auto legacy = xl_compat::inspect_level(legacy_bytes);
	check(legacy.observations.empty() && std::any_of(legacy.unknown.begin(), legacy.unknown.end(), [](const auto &i) { return i.feature == "segment_flags"; }), "Reserved flag qualification widened another profile");
	rejects([&] { xl_compat::prepare_gameplay_probe(legacy_bytes); });
}

void legacy_camera_attachment_contract()
{
	auto level = xl_compat::inspect_level(fixture(18, 205));
	level.objects.resize(1);
	auto &owner = level.objects[0];
	owner.type = 16;
	owner.control = 1;
	owner.render = 1;
	owner.control_data.resize(16);
	owner.control_data[0] = 129;
	owner.render_data.resize(33);
	level.object_triggers = 1;
	level.object_trigger_records.push_back({ { 16, 0, 327680, -1, { { 0, 2 } } }, 0 });
	level.unsupported.push_back({ "object_type", 0, "16" });
	level.unsupported.push_back({ "object_trigger_type", 0, "16" });
	check(xl_compat::runtime_blockers(level).empty(), "Qualified 18/36 camera bot and monitor were rejected");
	const auto bindings = xl_compat::camera_bindings(level);
	check(bindings.cameras.size() == 1 && bindings.cameras[0].object == 0 && bindings.faces[2] == 0,
	      "Old camera bot lost its authored monitor face");
	owner.control_data[0] = 0;
	check(!xl_compat::runtime_blockers(level).empty(), "An unsupported old camera-bot controller was admitted");
	owner.type = 2;
	check(!xl_compat::qualified_camera_binding(level, level.object_trigger_records[0]), "An unrelated legacy camera owner was admitted");
}

void original_neptune(const char *path)
{
	std::ifstream input(path, std::ios::binary);
	check(bool(input), "Neptune HOG open failed");
	const Bytes bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
	const auto members = xl_compat::read_hog(bytes);
	check(members.size() == 4, "Neptune resource inventory changed");
	const auto level = std::find_if(members.begin(), members.end(), [](const auto &member) { return member.name == "neptunxl.rl2"; });
	check(level != members.end() && level->bytes.size() == 48977, "original Neptune level missing");
	const auto probe = xl_compat::prepare_serialization_probe_23_40(level->bytes);
	const auto &v = probe.source;
	check(v.segments.size() == 93 && v.objects.size() == 49 && v.walls.size() == 30 && v.triggers.size() == 1, "Neptune inventory changed");
	check(v.object_triggers == 0 && v.object_trigger_heads.empty(), "Neptune object trigger tail changed");
	check(xl_compat::prepare_gameplay_probe(level->bytes).stock_level == probe.stock_level, "normal Neptune translation differs from qualification");
	const auto read32 = [&](std::size_t offset) {
		std::uint32_t n = 0;
		for (int i = 0; i < 4; ++i) n |= std::uint32_t(probe.stock_level.at(offset + i)) << (8 * i);
		return n;
	};
	const auto game = read32(12);
	std::size_t cursor = read32(game + 35);
	for (const auto &object : v.objects) {
		for (auto source = object.source_offset; source < object.source_end; ++source) {
			if (source == object.source_offset + 6) continue;
			check(probe.stock_level.at(cursor++) == level->bytes.at(source), "translated object payload differs");
		}
	}
	check(cursor == read32(game + 47), "object record boundary differs");
	for (std::size_t i = 0; i < v.walls.size(); ++i) {
		for (std::size_t field = 0; field < 25; ++field) {
			if (field == 18) continue;
			check(probe.stock_level.at(cursor++) == level->bytes.at(v.sections.at(1).offset + i * 25 + field), "translated wall payload differs");
		}
	}
	for (const auto &object : v.objects) {
		auto bad = level->bytes;
		patch(bad, object.source_offset + 6, 1, 1);
		rejects([&] { xl_compat::prepare_serialization_probe_23_40(bad); });
	}
	for (std::size_t i = 0; i < v.walls.size(); ++i) {
		auto bad = level->bytes;
		patch(bad, v.sections.at(1).offset + i * 25 + 18, 1, 1);
		const auto wide = xl_compat::prepare_serialization_probe_23_40(bad);
		check(wide.source.walls[i].flags == (v.walls[i].flags | 256) && wide.stock_level.size() == probe.stock_level.size() &&
		          std::equal(probe.stock_level.begin() + read32(game + 47), probe.stock_level.begin() + read32(game + 47) + v.walls.size() * 24,
		                     wide.stock_level.begin() + read32(game + 47)),
		      "Neptune high wall flags were lost or leaked into mutable stock flags");
	}
	std::cout << "Original Neptune 23/40 inspection and record translation passed; gameplay and resources remain unqualified\n";
}

void original_observatory(const char *path)
{
	std::ifstream input(path, std::ios::binary | std::ios::ate);
	check(input && input.tellg() == 82014, "original Observatory HOG size differs");
	input.seekg(0);
	Bytes bytes(82014);
	input.read(reinterpret_cast<char *>(bytes.data()), bytes.size());
	check(input && input.peek() == std::char_traits<char>::eof() && !input.bad(), "original Observatory HOG read failed");
	const auto members = xl_compat::read_hog(bytes);
	const auto level = std::find_if(members.begin(), members.end(), [](const auto &member) { return member.name == "obsrv-xl.rl2"; });
	check(level != members.end() && level->bytes.size() == 52176, "original Observatory level missing");
	const auto v = xl_compat::inspect_level(level->bytes);
	const auto report = xl_compat::compatibility_json("obsrv-xl.rl2", level->bytes);
	check(!xl_compat::has_registered_colors(v), "original zero tables incorrectly register baked ambient");
	check(report.find("method-0 ambient reconstruction required and implemented") != std::string::npos, "original ambient requirement missing from browser evidence");
	auto colored = v;
	colored.texture_colors[0].rgb = { 0.5, 0.5, 0.5 };
	check(!xl_compat::has_registered_colors(colored), "texture colors incorrectly suppress ambient rebuilding");
	colored.vertex_colors[0].rgb = { 1, 0, 1 };
	check(!xl_compat::has_registered_colors(colored), "endpoint colors incorrectly register ambient");
	colored.side_colors[0].rgb[0] = 0.5;
	check(xl_compat::has_registered_colors(colored), "fractional side color did not register ambient");
	colored.side_colors[0].rgb[0] = 0;
	colored.vertex_colors[0].rgb[0] = 0.5;
	check(xl_compat::has_registered_colors(colored), "fractional vertex color did not register ambient");
	check(feature_row(report, "no_damage_segments").find("\"count\": 26") != std::string::npos, "original no-damage UI count");
	check(feature_row(report, "no_damage_segments").find("\"status\": \"supported\"") != std::string::npos, "original no-damage UI support status");
	check(feature_row(report, "wall_teleports").find("\"count\": 0") != std::string::npos, "original teleport UI count");
	check(feature_row(report, "opacity_walls").find("\"count\": 41") != std::string::npos, "original opacity UI count");
	check(v.vertices.size() == 328 && v.segments.size() == 110 && v.walls.size() == 54 && v.objects.size() == 44, "original Observatory counts differ");
	check(v.mine_offset == 86 && v.game_offset == 43377 && v.sections.at(0).offset == 45741 && v.sections.at(1).offset == 50832, "original Observatory section boundaries differ");
	check(v.triggers.empty() && v.object_triggers == 0 && v.object_trigger_heads.empty() && v.light_indices.empty() && v.delta_lights.empty(), "original Observatory neutral sections differ");
	check(std::count_if(v.segments.begin(), v.segments.end(), [](const auto &segment) { return segment.function == 13; }) == 26, "no-damage properties were dropped");
	check(v.unsupported.size() == 27 && v.unknown.size() == 3 && v.observations.size() == 37, "unexpected original Observatory structural findings");
	for (const auto &issue : v.unsupported)
		check(issue.feature == "embedded_lighting" || (issue.feature == "segment_function" && issue.detail == "13"), "unexpected original Observatory unsupported feature");
	for (const auto &issue : v.unknown)
		check(issue.feature == "object_dependencies" || issue.feature == "runtime_semantics" || issue.feature == "assets", "unconsumed original Observatory section data");
	check(std::count_if(v.observations.begin(), v.observations.end(), [](const auto &issue) { return issue.feature == "reserved_segment_flags"; }) == 37 &&
	          v.segments.at(0).flags == 65 && v.segments.at(4).flags == 202 && v.segments.at(106).flags == 255,
	      "audited reserved segment flags were discarded");
	check(xl_compat::runtime_blockers(v).empty(), "supported original no-damage inventory was blocked");
	check(xl_compat::prepare_gameplay_probe(level->bytes).source.segments.size() == 110, "original no-damage translation failed");
	std::cout << "Original Observatory 17/36 inventory passed; 26 no-damage segments retained; normal feature translation eligible; runtime assets checked separately\n";
}
#include "effect_layout_contract.h"
} // namespace

int main(int argc, char **argv)
{
	try {
		legacy_blocked_contract();
		reactor_count_contract();
		if (argc == 3 && std::string(argv[1]) == "--fire-qualification") {
			original_fire_translation(argv[2]);
			return 0;
		}
		if (argc == 2 && std::string(argv[1]) == "--effects") {
			effect_layout_contract();
			return 0;
		}
		if (argc == 3 && std::string(argv[1]) == "--effect-fixtures") {
			effect_layout_contract(argv[2]);
			return 0;
		}
		if (argc == 3 && std::string(argv[1]) == "--generator-fixtures") {
			generator_assignment_contract(argv[2]);
			return 0;
		}
		{
			auto camera = xl_compat::inspect_level(fixture(23));
			xl_compat::Object object{};
			object.type = 16;
			object.control = 1;
			object.render = 1;
			object.control_data.resize(16);
			object.control_data[0] = 128;
			object.render_data.resize(33);
			camera.objects = { object };
			camera.object_triggers = 1;
			camera.object_trigger_records = { { { 16, 0, 327680, -1, { { 0, 0 } } }, 0 } };
			camera.unsupported = { { "object_type", 0, "16" }, { "object_trigger_type", 0, "16" } };
			check(xl_compat::runtime_blockers(camera).empty(), "Qualified object-bound camera remained blocked");
			for (int behavior : { 128, 129, 135 }) {
				auto qualified = camera;
				qualified.objects[0].control_data[0] = behavior;
				check(xl_compat::runtime_blockers(qualified).empty(), "Qualified still, rotating or static camera remained blocked");
			}
			for (int mode = 0; mode < 10; ++mode) {
				auto bad = camera;
				if (mode == 0) bad.objects[0].control_data[0] = 136;
				if (mode == 1) bad.objects[0].movement = 1;
				if (mode == 2) bad.objects[0].render = 0;
				if (mode == 3) bad.objects[0].flags = 1;
				if (mode == 4) bad.objects[0].multiplayer = 1;
				if (mode == 5) bad.objects[0].contains_count = 1;
				if (mode == 6) bad.object_trigger_records[0].action.flags = 128;
				if (mode == 7) bad.object_trigger_records[0].action.time = 100;
				if (mode == 8) bad.object_trigger_records[0].action.targets[0][1] = 6;
				if (mode == 9) bad.object_trigger_records[0].object = -1;
				check(!xl_compat::runtime_blockers(bad).empty(), "Camera admission accepted an unsupported actor or binding");
			}
		}
		generator_assignment_contract();
		object_capacity_contract();
		wide_wall_contract();
		early_colored_wall_contract();
		legacy_color_boundary_contract();
		legacy_game35_contract();
		wall_key_contract();
		trigger_capacity_contract();
		if (argc == 3 && std::string(argv[1]) == "--object-fixtures") {
			object_trigger_inventory_contract(argv[2]);
			return 0;
		}
		// Independent encoding controls: modern functions never imply old properties
		xl_compat::Segment property_segment{};
		const int legacy_properties[] = { 0, 0, 0, 0, 0, 0, 0, 1, 2, 0, 0, 0, 4, 8, 4, 0, 16 };
		for (int function = 0; function < 17; ++function) {
			const int solo_function = function == 9 || function == 10 ? 0 : function;
			check(xl_classic_native_segment_function(7, function, false) == solo_function &&
			          xl_classic_native_segment_function(7, function, true) == function &&
			          xl_classic_native_segment_function(8, function, false) == function,
			      "Classic solo team rooms changed an unrelated segment function");
			xl_compat::Inventory classic;
			classic.level_version = 7;
			classic.game_version = 31;
			classic.segments.resize(1);
			classic.segments[0].function = function;
			classic.unsupported = { { "segment_function", 0, std::to_string(function) }, { "other", 0, "9" } };
			const auto blockers = xl_compat::classic_native_blockers(classic, false);
			check(blockers.size() == ((function == 9 || function == 10) ? 1u : 2u) && blockers.back().feature == "other" &&
			          classic.unsupported.size() == 2 && classic.segments[0].function == function &&
			          xl_compat::classic_native_blockers(classic, true).size() == 2,
			      "Classic solo team room admission changed other blockers or the inspection");
			classic.game_version = 32;
			check(xl_compat::classic_native_blockers(classic, false).size() == 2, "Classic team room escaped its game version");
			classic.level_version = 8;
			classic.game_version = 31;
			check(xl_compat::classic_native_blockers(classic, false).size() == 2, "Classic team room escaped its level version");
			property_segment.function = function;
			for (int bits = 0; bits < 256; ++bits) {
				property_segment.properties = bits;
				check(xl_compat::segment_property_bits(23, property_segment) == bits, "modern property/function independence lost");
				check(xl_compat::segment_property_bits(17, property_segment) == legacy_properties[function], "modern property field leaked into legacy interpretation");
			}
		}
		check(argc == 1 || argc == 2 || (argc == 3 && std::string(argv[1]) == "--neptune"), "expected optional original HOG path");
		if (argc == 2) original_observatory(argv[1]);
		if (argc == 3) original_neptune(argv[2]);
		version_17_contract();
		version_21_contract();
		version_23_contract();
		serialization_17_contract();
		teleport_inventory_contract();
		open_wall_invalid_target_contract();
		trigger_chain_inventory_contract();
		object_trigger_inventory_contract();
		feature_contract();
		version_34_contract();
		segment_flags_contract();
		legacy_camera_attachment_contract();
		light_count_contract();
		invalid_light_row_contract();
		owned_light_contract();
		owned_flicker_contract();
		const auto bytes = fixture();
		const auto out = xl_compat::inspect_level(bytes);
		const std::size_t mine = bytes[8];
		auto legacy = bytes;
		legacy.at(mine + 103) = 64;
		check(xl_compat::inventory_json(xl_compat::inspect_level(legacy)) == xl_compat::inventory_json(out), "ignored legacy child marker changed inventory");
		legacy.at(mine + 103) = 128;
		rejects([&] { xl_compat::inspect_level(legacy); });
		auto water = bytes;
		water.at(mine + 277) = 7;
		rejects([&] { xl_compat::prepare_gameplay_probe(water); });
		const auto water_probe = xl_compat::prepare_gameplay_probe(water, true);
		check(water_probe.source.segments.at(0).function == 7, "water source property lost");
		check(water_probe.stock_level == xl_compat::prepare_gameplay_probe(bytes).stock_level, "water leaked into stock segment enum");
		water.at(mine + 277) = 8;
		rejects([&] { xl_compat::prepare_gameplay_probe(water, true); });
		rejects([&] { xl_compat::prepare_gameplay_probe(water); });
		water.at(mine + 277) = 13;
		const auto protected_probe = xl_compat::prepare_gameplay_probe(water);
		check(protected_probe.source.segments.at(0).function == 13, "no-damage qualification lost owned source property");
		check(protected_probe.stock_level == xl_compat::prepare_gameplay_probe(bytes).stock_level, "no-damage qualification leaked into stock enum");

		const auto compatibility = xl_compat::compatibility_json("pilot.rl2", bytes);
		const std::string hash(64, 'a');
		const auto package = xl_compat::package_compatibility_json("owner", "missions/pilot.msn", { { "missions/pilot.msn", hash }, { "mods/pilot/sounds/BOSS01.WAV", hash }, { "mods/pilot/pilot.s22", hash }, { "mods/pilot/textures/rock.tga", hash }, { "missions/pilot.hog", hash } });
		check(package.find("\"blocks_analysis\": false") != std::string::npos && package.find("\"playable\": false") != std::string::npos,
		      "package evidence must not block analysis or imply playability");
		const auto sound_row = feature_row(package, "scoped_sounds");
		check(sound_row.find("2 catalogued candidate files") != std::string::npos && sound_row.find("BOSS01.WAV") != std::string::npos &&
		          sound_row.find("pilot.s22") != std::string::npos && sound_row.find(hash) != std::string::npos,
		      "owned WAV and bank candidates must preserve source evidence without selecting a winner");
		check(feature_row(package, "companion_lighting").find("\"status\": \"unknown\"") != std::string::npos,
		      "uninspected HOG companions must not be reported absent");
		check(package.find("\"status\": \"eligible\"") == std::string::npos, "catalog candidates gained eligibility");
		check(compatibility.find("\"status\": \"eligible\"") != std::string::npos, "supported features should be eligible for runtime validation");
		check(compatibility.find("\"playable\": false") != std::string::npos, "compatibility must remain nonplayable");
		check(compatibility.find("Object-attached triggers") != std::string::npos, "catalog missing category");
		check(feature_row(compatibility, "generators").find("\"status\": \"not_required\"") != std::string::npos, "fully decoded absence of generators remains unknown");
		for (const auto id : { "navigation", "wall_materials", "effect_objects", "resource_scope" }) {
			const auto begin = compatibility.find(std::string("\"id\": \"") + id + "\"");
			check(begin != std::string::npos, "survey category missing");
			const auto row = compatibility.substr(begin, compatibility.find('}', begin) - begin);
			check(row.find("\"status\": \"unknown\"") != std::string::npos, "unverified survey category gained support or false absence");
		}
		check(xl_compat::compatibility_json("base.hog", { 'D', '2', 'X' }).find("\"detected\": true") != std::string::npos, "extended HOG not detected");
		Bytes extended_hog{ 'D', '2', 'X' };
		xl_test::hog_member(extended_hog, "A long member name.rl2", { 1, 2, 3 }, true);
		const auto container = xl_compat::compatibility_json("mission.hog", extended_hog);
		check(container.find("\"blocks_analysis\": false") != std::string::npos && container.find("\"playable\": false") != std::string::npos &&
		          feature_row(container, "container").find("\"status\": \"supported\"") != std::string::npos &&
		          feature_row(container, "serialization").find("\"status\": \"unknown\"") != std::string::npos,
		      "container inspection must allow analysis without promoting uninspected payloads");
		extended_hog.pop_back();
		const auto malformed_container = xl_compat::compatibility_json("mission.hog", extended_hog);
		check(malformed_container.find("\"blocks_analysis\": true") != std::string::npos &&
		          feature_row(malformed_container, "container").find("\"status\": \"blocked\"") != std::string::npos,
		      "container signature must not conceal malformed payload bounds");
		check(xl_compat::compatibility_json("D2X-XL stock.rl2", {}).find("\"detected\": false") != std::string::npos, "filename used as format evidence");
		const std::string descriptor = " d2x-name = mission\n";
		check(xl_compat::compatibility_json("mission.mn2", Bytes(descriptor.begin(), descriptor.end())).find("\"detected\": true") != std::string::npos, "XL descriptor not detected");
		const auto descriptor_report = xl_compat::compatibility_json("mission.mn2", Bytes(descriptor.begin(), descriptor.end()));
		check(descriptor_report.find("Native title and level-list discovery supported") != std::string::npos &&
		          descriptor_report.find("\"playable\": false") != std::string::npos,
		      "descriptor discovery must not imply gameplay admission");
		const std::string invalid_key = "d2x -name = mission\n";
		check(xl_compat::compatibility_json("mission.mn2", Bytes(invalid_key.begin(), invalid_key.end())).find("\"detected\": false") != std::string::npos,
		      "descriptor detection must use the native exact-key rules");
		check(out.vertices.size() == 8 && out.segments.size() == 1, "geometry counts");
		check(out.segments[0].sides[5].texture == 6 && out.segments[0].sides[5].uvl[11] == 11, "side layout");
		check(out.vertex_colors[0].rgb[0] == 1 && out.vertex_colors[0].rgb[2] == 0, "integer colors");
		check(out.texture_colors[909].rgb[0] == 1 && out.texture_colors[909].rgb[2] == 0, "double colors");
		check(!out.unknown.empty() && !out.unsupported.empty(), "inspection must not imply admission");
		check(xl_compat::inventory_json(out).find("\"playable\": false") != std::string::npos, "explicit non-playable report");
		const auto probe = xl_compat::prepare_gameplay_probe(bytes);
		check(probe.stock_level[4] == 8 && probe.stock_level.size() < bytes.size(), "probe stock envelope");
		check(probe.source.vertex_colors.size() == 8 && probe.source.texture_colors.size() == 910, "probe must retain lighting evidence");
		check(xl_compat::runtime_blockers(probe.source).empty(), "implemented XL features rejected");
		{
			auto additive = probe.source;
			additive.walls.push_back({ 0, 0, 0, -1, 5, 20, 0, 255, -1, 1, 0, 6 });
			const int index = int(additive.walls.size()) - 1;
			additive.unsupported.push_back({ "additive_wall_rendering", index, "20" });
			check(xl_compat::runtime_blockers(additive).empty(), "Qualified Pumo closed additive wall rejected");
			additive.walls.back().flags = 28;
			check(xl_compat::runtime_blockers(additive).empty(), "Locked Pumo closed additive wall rejected");
			for (int type : { 0, 1, 2, 3, 4, 6, 7, 8 }) {
				additive.walls.back().type = type;
				check(!xl_compat::runtime_blockers(additive).empty(), "Unqualified additive wall type admitted");
			}
			additive.walls.back().type = 5;
			additive.unsupported.push_back({ "unknown_wall_dependency", index, "independent" });
			check(!xl_compat::runtime_blockers(additive).empty(), "Additive wall admission erased an independent blocker");
		}
		{
			auto lightning = probe.source;
			xl_compat::Object owner{};
			owner.type = 20;
			owner.reader_id = 1;
			owner.render = owner.reader_render = 12;
			owner.segment = 0;
			owner.orientation = { 65536, 0, 0, 0, 65536, 0, 0, 0, 65536 };
			// Original tulev4 object 307, with only its segment relocated into this fixture
			owner.render_data = { 300, 50, 18, 5, 1, -1, 3, 0, 0, 8, 0, 2, 20, 0, 0, 0, 0, 1, 1, 1, 0, 0, 52, 149, 128, 1 };
			lightning.objects.push_back(owner);
			lightning.unsupported.push_back({ "effect_lightning", -1, "decoded payload" });
			lightning.unsupported.push_back({ "effect_object_types", -1, "20" });
			check(xl_compat::runtime_blockers(lightning).empty(), "Implemented original random lightning profile rejected");
			{
				auto retyped = xl_compat::inspect_level(fixture(23));
				owner.reader_id = 0;
				owner.reader_render = 11;
				owner.render_data = { 1, 3, 0, 1, 3, -1, 3, 0, 3, 0, 0, 0, 3, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
				retyped.objects.push_back(owner);
				check(xl_compat::runtime_blockers(retyped).empty() && !xl_compat::authored_lightning_emits(owner), "Source-disabled retyped particle was treated as active lightning");
				retyped.objects.back().render_data[11] = 1;
				check(!xl_compat::runtime_blockers(retyped).empty(), "Enabled retyped particle bypassed runtime admission");
				retyped.objects.back().render_data[11] = 0;
				retyped.triggers.emplace_back();
				check(!xl_compat::runtime_blockers(retyped).empty(), "Trigger-bearing level admitted a retyped particle without binding qualified behavior");
			}
			auto nonglow = lightning;
			// Original pmlev3 object 318, with only its segment relocated into this fixture
			nonglow.objects.back().render_data = { 300, 50, 15, 5, 1, -1, 3, 0, 0, 6, 0, 2, 20, 0, 0, 0, 0, 0, 0, 1, 0, 160, 160, 0, 128, 1 };
			check(xl_compat::runtime_blockers(nonglow).empty(), "Implemented original non-glowing lightning profile rejected");
			for (const auto &change : std::vector<std::pair<unsigned, int>>{ { 2, 0 }, { 5, 0 }, { 9, 4 }, { 9, 640 }, { 11, 0 }, { 14, 3 }, { 20, 1 }, { 21, 256 } }) {
				auto invalid = lightning;
				invalid.objects.back().render_data[change.first] = change.second;
				check(xl_compat::blocker_message(xl_compat::runtime_blockers(invalid)).find("effect_lightning at record") != std::string::npos,
				      "Unsupported lightning profile lost its per-object rejection");
			}
			auto anchor = lightning;
			anchor.objects.back().render_data[6] = 0;
			anchor.objects.back().render_data[2] = 0;
			check(xl_compat::runtime_blockers(anchor).empty(), "Target-only lightning required an emitter population");
			// Original Prophecy auora1 object 186, relocated to the test segment
			const std::vector<int> dormant{ 0, 0, 2, 3, 0, -1, 5, 0, 1, 3, 5, 7, 3, 0, 1, 0, 0, 1, 0, 0, 1, 255, 0, 0, 0, 1 };
			anchor.objects.back().render_data = dormant;
			check(xl_compat::runtime_blockers(anchor).empty() && anchor.objects.back().render_data == dormant, "Zero-lifetime lightning lost its authored anchor");
			anchor.objects.back().render_data[0] = 300;
			anchor.objects.back().render_data[9] = 30;
			check(!xl_compat::runtime_blockers(anchor).empty(), "Live in-plane lightning bypassed the qualified profile");
			auto fallback = lightning;
			fallback.objects.back().render_data[19] = 0;
			check(xl_compat::runtime_blockers(fallback).empty(), "Target-zero lightning rejected its orientation endpoint");
			for (const auto &payload : std::vector<std::vector<int>>{
			         { 2000, 0, 30, 5, 1, -1, 50, 0, 0, 50, 5, 3, 3, 0, 1, 1, 1, 0, 0, 1, 0, 32, 64, 255, 100, 1 },
			         { 300, 50, 15, 5, 1, -1, 3, 4, 4, 6, 1, 2, 20, 0, 0, 0, 0, 0, 0, 1, 0, 129, 0, 215, 128, 1 } }) {
				auto original = lightning;
				original.objects.back().render_data = payload;
				check(xl_compat::runtime_blockers(original).empty() && original.objects.back().render_data == payload,
				      "Original PMC lightning was changed or rejected under the source presentation profile");
			}
			{
				auto invalid = lightning;
				invalid.objects.back().render_data[3] = 0;
				invalid.objects.back().render_data[16] = 1;
				check(!xl_compat::runtime_blockers(invalid).empty(), "Zero-amplitude clamp reached source division by zero");
			}
			for (int mutation = 0; mutation < 8; ++mutation) {
				auto invalid = lightning;
				auto &object = invalid.objects.back();
				if (mutation == 0) object.control = 1;
				if (mutation == 1) object.movement = 1;
				if (mutation == 2) object.multiplayer = 1;
				if (mutation == 3) object.reader_id = 0;
				if (mutation == 4) object.reader_render = 11;
				if (mutation == 5) object.segment = -1;
				if (mutation == 6) object.render_data.pop_back();
				if (mutation == 7) object.render_data[17] = 255;
				check(!xl_compat::runtime_blockers(invalid).empty(), "Malformed lightning owner admitted");
			}
			{
				auto cone = lightning;
				cone.objects.back().position = { 22686019, 6375183, 43982521 };
				cone.objects.back().render_data = { 300, 30, 20, 6, 2, -1, 3, 2, 1, 30, 5, 4, 3, 4, 1, 1, 1, 0, 1, 1, 0, 115, 25, 25, 200, 1 };
				auto target = cone.objects.back();
				target.position = { 22449866, 7653026, 43981970 };
				target.render_data = { 300, 30, 20, 6, 2, -1, 3, 1, 2, 30, 5, 4, 3, 4, 1, 1, 1, 0, 1, 1, 0, 175, 100, 50, 200, 1 };
				cone.objects.push_back(target);
				check(xl_compat::runtime_blockers(cone).empty(), "Original Sphere reciprocal directed owners rejected");
				for (int variant = 0; variant < 7; ++variant) {
					auto invalid = cone;
					auto &bad = invalid.objects.back();
					if (variant == 0) bad.position = invalid.objects[invalid.objects.size() - 2].position;
					if (variant == 1) {
						bad.render_data[8] = 999;
						bad.render_data[2] = 0;
					}
					if (variant == 2) bad.render_data[13] = 255;
					if (variant == 3) bad.render_data[20] = 1;
					if (variant == 4) bad.render_data[5] = 0;
					if (variant == 5) bad.movement = 1;
					if (variant == 6) bad.segment = -1;
					check(!xl_compat::runtime_blockers(invalid).empty(), "Directed admission lost target/profile safety checks");
				}
			}
			lightning.unsupported.push_back({ "unimplemented_lightning_dependency", 0, "independent feature" });
			check(!xl_compat::runtime_blockers(lightning).empty(), "Lightning admission erased an independent blocker");
		}
		{
			const auto translated_team = xl_compat::prepare_source_runtime_probe(fixture(17, 0, 1, 10), false, true);
			auto team_rooms = translated_team.source;
			check(team_rooms.segments[0].function == 10 && !xl_compat::segment_is_skybox(team_rooms, team_rooms.segments[0]), "Legacy red room was mistaken for a skybox");
			std::uint32_t shadow_team_game = 0;
			for (unsigned byte = 0; byte < 4; ++byte) shadow_team_game |= std::uint32_t(translated_team.stock_level.at(12 + byte)) << (byte * 8);
			check(translated_team.stock_level.at(shadow_team_game - 8) == 0, "Legacy team room created a native station");
			team_rooms.segments[0].owner = 1;
			team_rooms.segments[0].group = 54;
			team_rooms.unknown.push_back({ "segment_owner_group", 0, "1/54" });
			check(xl_compat::runtime_blockers(team_rooms).empty(), "Valid legacy team owner and group were rejected");
			team_rooms.segments[0].owner = 3;
			check(!xl_compat::runtime_blockers(team_rooms).empty(), "Undefined legacy team owner was admitted");
			for (int version : { 21, 22, 23, 25, 26, 27 }) {
				auto modern_team = xl_compat::inspect_level(fixture(23, 0, 1, 8));
				modern_team.level_version = version;
				modern_team.fog_settings.resize(version == 27 ? 4 : 0);
				modern_team.segments[0].owner = 2;
				modern_team.segments[0].group = 54;
				modern_team.unknown.push_back({ "segment_owner_group", 0, "2/54" });
				check(xl_compat::runtime_blockers(modern_team).empty(), "Valid modern team ownership was rejected");
				modern_team.segments[0].group = -2;
				check(!xl_compat::runtime_blockers(modern_team).empty(), "Undefined team group was admitted");
			}
			auto legacy_maker = xl_compat::inspect_level(fixture(23, 0, 1, 0));
			legacy_maker.level_version = 19;
			legacy_maker.segments[0].function = 15;
			legacy_maker.unsupported.push_back({ "segment_function", 0, "15" });
			legacy_maker.equipment.push_back({ 1 << 2, 0, 0, 0, 0, 0 });
			check(xl_compat::runtime_blockers(legacy_maker).empty(), "Legacy game-40 equipment maker was rejected");
			legacy_maker.equipment.clear();
			check(xl_compat::blocker_message(xl_compat::runtime_blockers(legacy_maker)).find("equipment assignment") != std::string::npos, "Legacy maker without an authored row was admitted");
		}
		{
			const auto translated_skybox = xl_compat::prepare_gameplay_probe(fixture(23, 0, 1, 10));
			auto skybox = translated_skybox.source;
			check(skybox.segments[0].function == 10 && xl_compat::runtime_blockers(skybox).empty(), "Textured skybox metadata lost during normal translation");
			std::uint32_t shadow_game = 0;
			for (unsigned byte = 0; byte < 4; ++byte) shadow_game |= std::uint32_t(translated_skybox.stock_level.at(12 + byte)) << (byte * 8);
			check(translated_skybox.stock_level.at(shadow_game - skybox.segments.size() * 8) == 0, "Skybox function leaked into the classic fuel-center shadow");
			skybox.segments.push_back(skybox.segments[0]);
			skybox.segments[1].function = 0;
			skybox.segments[0].children[0] = 1;
			skybox.segments[0].sides[0].wall = -1;
			skybox.segments[0].properties = xl_compat::segment_light_fog;
			check(xl_compat::blocker_message(xl_compat::runtime_blockers(skybox)).find("skybox colored boundary") != std::string::npos, "Unqualified colored-only skybox boundary admitted");
			skybox.segments[0].children[0] = -1;
			check(xl_compat::runtime_blockers(skybox).empty(), "External textured fog boundary incorrectly rejected as colored-only");
			skybox.unsupported.push_back({ "segment_properties", 0, "128" });
			check(xl_compat::blocker_message(xl_compat::runtime_blockers(skybox)).find("segment_properties") != std::string::npos, "Skybox admission erased an unknown segment property");
		}
		for (int version : { 15, 17, 23 }) {
			const int function = version == 23 ? 9 : 11;
			const auto translated = xl_compat::prepare_gameplay_probe(fixture(version, 0, 1, function));
			check(translated.source.segments[0].function == function && !translated.stock_level.empty(), "serialized boost area was rejected or lost its source function");
			auto boost = translated.source;
			boost.unsupported.push_back({ "trigger_type", 0, "15" });
			boost.unsupported.push_back({ version == 23 ? "segment_function_v21" : "segment_function", 0, version == 23 ? "9" : "11" });
			boost.triggers.resize(1);
			boost.triggers[0].type = 15;
			boost.segments[0].function = version == 23 ? 9 : 11;
			check(xl_compat::runtime_blockers(boost).empty(), "audited boost/action encoding rejected");
			for (int type = 20; type <= 24; ++type)
				for (const char *kind : { "trigger_type", "object_trigger_type" })
					boost.unsupported.push_back({ kind, 1, std::to_string(type) });
			check(xl_compat::runtime_blockers(boost).empty(), "source-inert legacy smoke actions rejected");
			boost.unsupported.push_back({ "trigger_type", 1, "27" });
			check(!xl_compat::runtime_blockers(boost).empty(), "unqualified smoke brightness admitted");
		}
		auto unsupported = probe.source;
		unsupported.unsupported.push_back({ "trigger_type", 2, "teleport action is not implemented" });
		check(xl_compat::blocker_message(xl_compat::runtime_blockers(unsupported)).find("teleport") != std::string::npos, "missing actionable trigger rejection");
		unsupported = probe.source;
		unsupported.unknown.push_back({ "unrecognized_feature", 5, "unknown serialized semantics" });
		check(!xl_compat::runtime_blockers(unsupported).empty(), "unknown feature silently admitted");
		unsupported = probe.source;
		unsupported.triggers.resize(DXX_XL_MAX_TRIGGERS + 1);
		check(!xl_compat::runtime_blockers(unsupported).empty(), "runtime trigger capacity ignored");
		for (const auto n : { std::size_t(0), std::size_t(15), std::size_t(20), bytes.size() - 1 }) {
			rejects([&] { xl_compat::inspect_level(Bytes(bytes.begin(), bytes.begin() + n)); });
		}
		auto bad = bytes;
		patch(bad, 4, 16);
		rejects([&] { xl_compat::inspect_level(bad); });
		bad = bytes;
		patch(bad, 12, 8);
		rejects([&] { xl_compat::inspect_level(bad); });
		bad = bytes;
		patch(bad, out.game_offset + 2, 35, 2);
		rejects([&] { xl_compat::inspect_level(bad); });
		bad = bytes;
		patch(bad, out.mine_offset + 5 + 96 + 3, 8, 2);
		rejects([&] { xl_compat::inspect_level(bad); });
		bad = bytes;
		patch(bad, out.game_offset + 75, 1000000);
		rejects([&] { xl_compat::inspect_level(bad); });
		bad = bytes;
		patch(bad, out.mine_offset + 5 + 96, 1, 1);
		const auto ownership = xl_compat::inspect_level(bad);
		check(ownership.unknown[0].feature == "segment_owner_group", "ownership silently ignored");
		rejects([&] { xl_compat::prepare_gameplay_probe(bad); });
		for (int version : { 15, 17, 23 })
			for (int group = 0; group < 256; ++group) {
				auto grouped = fixture(version);
				const auto start = xl_compat::inspect_level(grouped).mine_offset + 5 + 96;
				patch(grouped, start + 1, group, 1);
				const auto decoded = xl_compat::inspect_level(grouped);
				const int expected = group < 128 ? group : group - 256;
				check(decoded.segments[0].group == expected && decoded.segments[0].owner == -1, "group byte changed identity or ownership");
				const auto probe = xl_compat::prepare_gameplay_probe(grouped);
				check(probe.source.segments[0].group == expected, "neutral group was rejected or lost in admission");
				const auto row = feature_row(xl_compat::compatibility_json("groups.rl2", grouped), "segment_groups");
				check(row.find(group == 255 ? "\"status\": \"not_required\"" : "\"status\": \"supported\"") != std::string::npos, "browser does not expose supported groups");
				patch(grouped, start, 0, 1);
				const auto neutral = xl_compat::prepare_gameplay_probe(grouped);
				check(neutral.source.segments[0].owner == 0 && neutral.source.segments[0].group == expected, "neutral ownership changed source identity");
				const auto owned_neutral = xl_compat::prepare_source_runtime_probe(grouped);
				check(owned_neutral.source.segments[0].owner == 0 && owned_neutral.source.segments[0].group == expected, "source runtime lost neutral ownership");
				for (int owner : { -128, -2, 1, 2, 127 }) {
					patch(grouped, start, owner, 1);
					rejects([&] { xl_compat::prepare_gameplay_probe(grouped); });
				}
			}
		Bytes hog{ 'D', 'H', 'F' };
		const std::string name = "level.rl2";
		hog.insert(hog.end(), name.begin(), name.end());
		hog.resize(16);
		put(hog, static_cast<std::uint32_t>(bytes.size()), 4);
		hog.insert(hog.end(), bytes.begin(), bytes.end());
		const auto members = xl_compat::read_hog(hog);
		check(members.size() == 1 && members[0].bytes == bytes, "HOG round trip");
		hog.pop_back();
		rejects([&] { xl_compat::read_hog(hog); });
		hog[2] = 'X';
		rejects([&] { xl_compat::read_hog(hog); });
		{
			auto equipment = fixture(23, 0, 2);
			const auto source = xl_compat::inspect_level(equipment);
			const auto properties = source.game_offset - (source.vertices.size() + source.segments.size() * 6 + 910 + source.segments.size()) * 13;
			for (int segment = 0; segment < 2; ++segment) {
				patch(equipment, properties + segment * 13, 11, 1);
				patch(equipment, properties + segment * 13 + 1, 1 - segment, 1);
			}
			const auto table = equipment.size();
			patch(equipment, source.game_offset + 35 + 9 * 12, static_cast<unsigned>(table));
			patch(equipment, source.game_offset + 39 + 9 * 12, 2);
			patch(equipment, source.game_offset + 43 + 9 * 12, 20);
			for (int row = 0; row < 2; ++row) {
				for (unsigned value : { 1u << (row + 1), 0u, 65536u, 327680u }) put(equipment, value, 4);
				put(equipment, 65535u, 2);
				put(equipment, 32767u, 2);
			}
			const auto admitted = xl_compat::prepare_gameplay_probe(equipment);
			check(admitted.source.equipment.size() == 2 && admitted.source.equipment[0][4] == -1 && admitted.source.segments[0].producer == 1, "equipment source assignment or raw records lost");
			check(xl_compat::inventory_json(admitted.source).find("\"equipment\"") != std::string::npos, "equipment records absent from inspection");
			auto bad_equipment = equipment;
			bad_equipment.pop_back();
			rejects([&] { xl_compat::inspect_level(bad_equipment); });
			bad_equipment = equipment;
			patch(bad_equipment, properties + 1, 0, 1);
			check(xl_compat::prepare_gameplay_probe(bad_equipment).source.equipment == admitted.source.equipment, "Duplicate stale producer field changed equipment rows");
			for (unsigned id : { 7u, 8u, 9u, 24u, 26u, 27u, 46u, 47u, 48u, 49u }) {
				bad_equipment = equipment;
				patch(bad_equipment, table, id < 32 ? 1u << id : 0u);
				patch(bad_equipment, table + 4, id >= 32 ? 1u << (id - 32) : 0u);
				const auto selected = xl_compat::prepare_gameplay_probe(bad_equipment).source.equipment[0];
				check(selected[0] == std::int32_t(id < 32 ? 1u << id : 0u) && selected[1] == std::int32_t(id >= 32 ? 1u << (id - 32) : 0u),
				      "Qualified equipment selection was rejected, filtered or substituted");
			}
			bad_equipment = equipment;
			patch(bad_equipment, table + 4, 0x80000000u);
			check(xl_compat::prepare_gameplay_probe(bad_equipment).source.equipment[0][1] == INT32_MIN, "inert equipment bits were interpreted or erased");
		}
		std::cout << "XL inventory contracts passed\n";
		return 0;
	} catch (const std::exception &e) {
		std::cerr << e.what() << '\n';
		return 1;
	}
}
