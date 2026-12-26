#include "layout_fixture.h"
#include "trigger_capacity_fixture.h"
#include "runtime_layout_fixture.h"
#include "../admission.h"
#include "../capacity.h"
#include "../compatibility.h"
#include "../probe.h"
#include "hog_fixture.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>

namespace
{
void check(bool ok, const char *why)
{
	if (!ok) throw std::runtime_error(why);
}
void rejects(const xl_compat::Bytes &bytes, const char *detail = nullptr)
{
	try {
		xl_compat::inspect_level(bytes);
	} catch (const std::runtime_error &e) {
		check(!detail || std::string(e.what()).find(detail) != std::string::npos, "Malformed layout has the wrong rejection reason");
		return;
	}
	throw std::runtime_error("Malformed layout accepted");
}
bool issue(const std::vector<xl_compat::Issue> &issues, const char *feature)
{
	return std::any_of(issues.begin(), issues.end(), [&](const auto &value) { return value.feature == feature; });
}
void classic_member_contract()
{
	using xl_test::layout_patch;
	for (int version : { 6, 7, 8 }) {
		for (int game : { 31, 32 }) {
			if (version == 6 && game == 31) continue;
			auto f = xl_test::layout_fixture(version);
			auto &bytes = f.bytes;
			layout_patch(bytes, f.game + 2, game, 2);
			if (version == 8) layout_patch(bytes, 16, 0x44332211);
			layout_patch(bytes, f.mine - 4, 65536);
			bytes[f.mine] = 0xf4;
			bytes[f.extras + 3] = 0x83;
			rejects(bytes, "unsupported level version");
			const auto source = xl_compat::inspect_mission_level(bytes);
			check(source.level_version == version && source.game_version == game && source.palette == "groupa.256" &&
			          source.secret_return_orientation.back() == 65536 && source.flicker_lights.empty() &&
			          source.sections.size() == 9 && source.walls.size() == 1 && source.walls.front().trigger == 255 &&
			          source.segments.size() == 1 && source.segments.front().flags == 0x83 && source.vertex_colors.empty(),
			      "Classic header or wall boundaries differ");
			check(issue(source.observations, "reserved_segment_flags") && issue(source.observations, "compiled_mine_version") &&
			          !issue(source.unknown, "segment_flags") && !issue(source.unknown, "compiled_mine_version"),
			      "Classic advisory fields lost their raw evidence");
			bytes[f.mine] = DXX_XL_WIDE_WALL_MINE;
			check(issue(xl_compat::inspect_mission_level(bytes).unknown, "compiled_mine_version"),
			      "Private wide-wall marker accepted from a classic member");
			layout_patch(bytes, 8, static_cast<std::uint32_t>(f.mine - 1));
			bool rejected = false;
			try {
				xl_compat::inspect_mission_level(bytes);
			} catch (const std::runtime_error &) {
				rejected = true;
			}
			check(rejected, "Truncated classic secret return accepted");
		}
	}
}

void classic_empty_trigger_table()
{
	using xl_test::layout_patch;
	auto f = xl_test::layout_fixture(7);
	const auto start = f.bytes.size();
	const auto reactor = f.game + 35 + 5 * 12;
	layout_patch(f.bytes, reactor, static_cast<std::uint32_t>(start));
	layout_patch(f.bytes, reactor + 4, 1);
	layout_patch(f.bytes, reactor + 8, 42);
	f.bytes.resize(start + 42);
	layout_patch(f.bytes, start, 1, 2);
	layout_patch(f.bytes, start + 22, 2, 2);
	const auto source = xl_compat::inspect_mission_level(f.bytes);
	check(source.triggers.empty() && source.object_trigger_records.empty() &&
	          !issue(source.unknown, "object_trigger_tail") && source.reactor_targets.size() == 1 &&
	          source.reactor_targets[0][0] == 0 && source.reactor_targets[0][1] == 2,
	      "Empty trigger table claimed the reactor record");
	f.bytes.push_back(0);
	check(issue(xl_compat::inspect_mission_level(f.bytes).unknown, "object_trigger_tail"),
	      "Reactor record hid an unowned trailing byte");
	f.bytes.pop_back();
	layout_patch(f.bytes, start + 22, 6, 2);
	try {
		xl_compat::inspect_mission_level(f.bytes);
	} catch (const std::runtime_error &error) {
		check(std::string(error.what()).find("invalid reactor target") != std::string::npos,
		      "Wrong error for reactor following empty trigger table");
		return;
	}
	throw std::runtime_error("Invalid classic reactor target accepted");
}

void wide_trigger_contract()
{
	using xl_test::layout_patch;
	auto fixture = xl_test::layout_fixture(31);
	auto &bytes = fixture.bytes;
	const auto game = fixture.game;
	const auto wall = fixture.walls;
	const auto original = xl_compat::inspect_level(bytes);
	check(original.walls.front().trigger == 255 && original.walls.front().clip == -1 &&
	          original.segments.front().ambient_light[0] == 37,
	      "Wide wall sentinel or room extension changed");
	check(issue(xl_compat::runtime_blockers(original), "format_31_gameplay"), "Unqualified wide room admitted");

	// Neutral room, an illusion wall with a boost action, an exit and a reactor link.
	bytes[fixture.extras] = 0;
	std::fill_n(bytes.begin() + fixture.extras + 6, 5, 0);
	bytes[fixture.colors - 4] = 0;
	bytes[wall + 16] = 3;
	layout_patch(bytes, wall + 20, 0, 2);
	const auto triggers = wall + 26;
	layout_patch(bytes, game + 75, 2);
	layout_patch(bytes, game + 79, 212);
	bytes.resize(triggers);
	auto put = [&](std::uint32_t value, int width) { xl_test::layout_put(bytes, value, width); };
	auto links = [&](int side) {
		// Poison unused slots so reading sides at the classic offset fails.
		for (int i = 0; i < 50; ++i) put(i ? 0xffff : 0, 2);
		for (int i = 0; i < 50; ++i) put(i ? 0xffff : side, 2);
	};
	for (int type : { 15, 3 }) {
		put(type, 1);
		put(0, 1);
		put(type == 15, 2);
		put(10, 4);
		put(0xffffffff, 4);
		links(0);
	}
	const auto attached = bytes.size();
	put(0, 4);
	const auto reactor = bytes.size();
	layout_patch(bytes, game + 95, static_cast<std::uint32_t>(reactor));
	layout_patch(bytes, game + 99, 1);
	layout_patch(bytes, game + 103, 202);
	put(1, 2);
	links(0);
	const auto probe = xl_compat::prepare_source_runtime_probe(bytes, false, true);
	const auto &native = probe.stock_level;
	auto word = [&](std::size_t at) {
		return unsigned(native.at(at)) | (unsigned(native.at(at + 1)) << 8);
	};
	auto offset = [&](std::size_t at) { return word(at) | (word(at + 2) << 16); };
	const auto header = offset(12);
	const auto walls = offset(header + 47);
	const auto actions = offset(header + 71);
	const auto end = offset(header + 95);
	check(offset(header + 55) == 24 && native.at(walls + 19) == 0 && native.at(walls + 20) == 255 && native.at(walls + 21) == 1,
	      "Wide wall translation shifted clip or keys");
	check(offset(header + 79) == 52 && native.at(actions) == 15 && native.at(actions + 2) == 1 && offset(actions + 4) == 10 &&
	          word(actions + 12) == 0 && word(actions + 32) == 0 && native.at(actions + 52) == 3,
	      "Native action stride or target columns changed");
	check(offset(header + 103) == 42 && word(end) == 1 && word(end + 22) == 0, "Wide reactor side was not translated");

	for (const int version : { 30, 31 }) {
		auto scripted = probe.source;
		scripted.level_version = version;
		scripted.objects.resize(1);
		auto &robot = scripted.objects.front();
		robot.type = 2;
		robot.control = robot.movement = robot.render = 1;
		scripted.object_triggers = 1;
		scripted.object_trigger_records.push_back({ { 9, 0, 0, -1, { { 0, 0 } } }, 0 });
		const auto feature = version == 31 ? "format_31_gameplay" : "format_30_gameplay";
		check(!issue(xl_compat::runtime_blockers(scripted), feature), "Wide robot action rejected");
		auto rejects_profile = [&](auto change) {
			auto altered = scripted;
			change(altered);
			check(issue(xl_compat::runtime_blockers(altered), feature), "Unsupported wide action profile admitted");
		};
		rejects_profile([](auto &v) { v.object_trigger_records.front().object = 1; });
		rejects_profile([](auto &v) { v.object_trigger_records.front().action.type = 16; });
		rejects_profile([](auto &v) { v.object_trigger_records.front().action.flags = 1; });
		rejects_profile([](auto &v) { v.triggers.front().time = 500; });
		rejects_profile([](auto &v) { v.triggers.front().flags = 1; });
		rejects_profile([](auto &v) { v.segments.front().ambient_light[0] = 1; });
		rejects_profile([](auto &v) { v.segments.front().damage[0] = 1; });
		rejects_profile([](auto &v) { v.objects.front().flags = 1; });
	}
	{
		auto mixed = probe.source;
		mixed.level_version = 30;
		mixed.segments.resize(3, mixed.segments.front());
		mixed.segments[0].ambient_light = { 25, 255, 255, 255 };
		mixed.segments[1].properties = xl_compat::segment_no_damage;
		mixed.segments[2].properties = xl_compat::segment_blocked;
		mixed.segments[2].ambient_light = mixed.segments[0].ambient_light;
		mixed.walls[0].type = 2;
		mixed.segments[1].sides[0].wall = 0;
		mixed.objects.assign(3, {});
		auto &start = mixed.objects[0];
		start.type = 4;
		start.control = 5;
		start.movement = start.render = 1;
		auto &core = mixed.objects[1];
		core.type = 9;
		core.control = 16;
		core.segment = core.render = 1;
		auto &robot = mixed.objects[2];
		robot.type = 2;
		robot.control = robot.segment = robot.movement = robot.render = 1;
		robot.render_data.resize(33);
		robot.render_data.back() = -1;
		mixed.object_triggers = 1;
		mixed.object_trigger_records = { { { 0, 0, 0, -1, { { 1, 0 } } }, 1 } };
		mixed.triggers = { { 1, 0, 0, -1, { { 1, 0 } } }, { 3, 32, 0, -1, {} } };
		const auto issues = xl_compat::runtime_blockers(mixed);
		check(!issue(issues, "segment_ambient_light") && !issue(issues, "format_30_gameplay"), "Mixed white scripted rooms rejected");
		auto reject = [&](auto change) {
			auto altered = mixed;
			change(altered);
			check(issue(xl_compat::runtime_blockers(altered), "format_30_gameplay"), "Unqualified mixed scripted profile admitted");
		};
		reject([](auto &v) { v.segments[0].ambient_light[2] = 254; });
		reject([](auto &v) { v.segments[0].ambient_light[0] = 101; });
		reject([](auto &v) { v.segments[0].properties = xl_compat::segment_water; });
		reject([](auto &v) { v.objects[2].segment = 0; });
		reject([](auto &v) { v.objects[1].segment = -1; });
		reject([](auto &v) { v.objects[2].render_data.back() = 2; });
		reject([](auto &v) { v.triggers[0].targets[0][1] = 6; });
		reject([](auto &v) { v.triggers[1].flags |= 1; });
		reject([](auto &v) { v.object_trigger_records[0].action.targets[0][0] = 3; });
		reject([](auto &v) { v.walls[0].type = 3; });
	}
	auto full = bytes;
	full[triggers + 2] = 10;
	for (unsigned i = 0; i < 10; ++i) {
		layout_patch(full, triggers + 12 + i * 2, 0, 2);
		layout_patch(full, triggers + 112 + i * 2, i % 6, 2);
	}
	const auto ten = xl_compat::inspect_level(full);
	check(ten.triggers.front().targets.size() == 10 && ten.triggers.front().targets.back()[1] == 3,
	      "Tenth wide trigger target did not survive");

	auto bad = [&](std::size_t at, unsigned value, int width, const char *reason) {
		auto changed = bytes;
		layout_patch(changed, at, value, width);
		rejects(changed, reason);
	};
	bad(4, 32, 4, "unsupported level version");
	bad(game + 2, 39, 2, "unsupported level/game");
	bad(wall + 20, 255, 2, "wide wall trigger");
	bad(wall + 20, 256, 2, "wide wall trigger");
	bad(wall + 20, 2, 2, "invalid wall trigger");
	bad(triggers + 2, 11, 1, "invalid trigger target count");
	bad(triggers + 112, 6, 2, "invalid trigger target");
	bad(reactor, 11, 2, "invalid reactor trigger count");
	bad(attached, 1, 4, "object trigger count exceeds");
	auto short_record = bytes;
	short_record.pop_back();
	rejects(short_record, "reactor: count exceeds");

	// The attached action has two flag bytes and its owner follows all targets.
	bytes.resize(attached);
	layout_patch(bytes, game + 95, 0xffffffff);
	layout_patch(bytes, game + 99, 0);
	put(1, 4);
	put(9, 1);
	put(0, 2);
	put(1, 2);
	put(0, 4);
	put(0xffffffff, 4);
	links(4);
	put(0xffff, 2);
	const auto parsed = xl_compat::inspect_level(bytes);
	check(parsed.object_trigger_records.size() == 1 && parsed.object_trigger_records.front().object == -1 &&
	          parsed.object_trigger_records.front().action.targets.at(0)[1] == 4,
	      "Wide attached trigger consumed the wrong column or owner");
	bytes.pop_back();
	rejects(bytes, "object trigger count exceeds");
}

void station_contract()
{
	xl_compat::Inventory level{};
	level.level_version = 23;
	level.game_version = 40;
	level.segments.resize(501);
	for (std::size_t i = 0; i < level.segments.size(); ++i) {
		auto &room = level.segments[i];
		room.function = i % 2 ? 1 : 2;
		room.producer = -1;
	}
	auto blocked = [&] { return issue(xl_compat::runtime_blockers(level), "generator assignment"); };
	check(blocked(), "Station capacity overflow accepted");
	level.segments.pop_back();
	check(!blocked(), "Full fuel and repair table rejected");
	level.matcens.resize(1);
	level.segments[127].function = 4;
	check(!blocked(), "Last representable robot creator rejected");
	level.segments[127].function = 3;
	level.segments[128].function = 4;
	check(blocked(), "Robot station would wrap its creator tag");
	level.segments.front().producer = 500;
	check(!blocked(), "Disabled repair center consumed a station");
}

void contract()
{
	{
		xl_compat::Inventory large{};
		large.level_version = 30;
		large.game_version = 40;
		large.segments.resize(24576);
		large.vertices.resize(36000);
		auto blocked = [&] { return issue(xl_compat::runtime_blockers(large), "geometry capacity"); };
		check(!blocked(), "XL geometry capacity rejected");
		large.segments.emplace_back();
		check(blocked(), "XL segment overflow accepted");
		large.segments.pop_back();
		large.vertices.emplace_back();
		check(blocked(), "Extra room capacity increased the vertex limit");
	}
	station_contract();
	classic_member_contract();
	classic_empty_trigger_table();
	wide_trigger_contract();
	{
		xl_compat::Inventory arena{};
		arena.level_version = 23;
		arena.game_version = 40;
		arena.segments.resize(2);
		arena.segments.back().function = 1;
		for (const auto type : { 4, 14, 7, 20 }) {
			xl_compat::Object object{};
			object.type = type;
			if (type == 20) {
				object.reader_id = 1;
				object.render = object.reader_render = 12;
			}
			arena.objects.push_back(object);
		}
		check(xl_compat::triggerless_robot_free_arena(arena), "Triggerless pickup arena unexpectedly requires robot assets");
		auto rejects_robot_exemption = [&](const auto &mutate) {
			auto changed = arena;
			mutate(changed);
			check(!xl_compat::triggerless_robot_free_arena(changed), "Unqualified level bypassed its robot declaration");
		};
		rejects_robot_exemption([](auto &v) { v.objects.back().type = 2; });
		rejects_robot_exemption([](auto &v) { v.objects.front().contains_type = 2; v.objects.front().contains_count = 1; });
		rejects_robot_exemption([](auto &v) { v.objects.back().reader_id = 3; });
		rejects_robot_exemption([](auto &v) { v.segments.back().function = 4; });
		rejects_robot_exemption([](auto &v) { v.matcens.resize(1); });
		rejects_robot_exemption([](auto &v) { v.equipment.resize(1); });
		rejects_robot_exemption([](auto &v) { v.triggers.resize(1); });
		rejects_robot_exemption([](auto &v) { v.object_trigger_records.resize(1); });
		rejects_robot_exemption([](auto &v) { v.level_version = 27; });
	}
	{
		const auto early_wide = xl_test::layout_fixture(28, 2);
		const auto early = xl_compat::inspect_level(early_wide.bytes);
		check(early.level_version == 28 && early.vertices.size() == 8 && early.segments.size() == 1 &&
		          early.segments[0].vertices[2] == 0xfff8 && !early.segments[0].ambient_light[0] &&
		          early.fog_settings.size() == 4 && early.level_name == "Layout control",
		      "Format 28 wide geometry displaced later records");
		check(issue(xl_compat::runtime_blockers(early), "format_28_gameplay"), "Format 28 unqualified behavior admitted");
		auto malformed = early_wide.bytes;
		xl_test::layout_patch(malformed, early_wide.mine + 1, 32768);
		rejects(malformed, "wide geometry exceeds native signed index capacity");
		malformed = early_wide.bytes;
		xl_test::layout_patch(malformed, 4, 30);
		rejects(malformed);
		malformed = early_wide.bytes;
		malformed.resize(early_wide.game - 1);
		rejects(malformed);
		auto wide = xl_test::layout_fixture(30, 2);
		const auto level = xl_compat::inspect_level(wide.bytes);
		check(level.level_version == 30 && level.vertices.size() == 8 && level.segments.size() == 1 &&
		          level.segments[0].vertices[2] == 0xfff8 && level.segments[0].ambient_light == std::array<int, 4>{ 37, 52, 105, 218 } &&
		          level.fog_settings.size() == 4 && level.level_name == "Layout control",
		      "Wide geometry, ambient light or following tables lost alignment");
		check(issue(xl_compat::runtime_blockers(level), "format_30_gameplay"), "Unqualified format 30 room behavior was admitted");
		auto neutral = level;
		neutral.segments.front().ambient_light[0] = 0;
		neutral.segments.front().function = neutral.segments.front().properties = 0;
		neutral.segments.front().damage = {};
		neutral.triggers.clear();
		neutral.reactor_targets.clear();
		neutral.objects = { {}, {} };
		neutral.objects.front().type = 4;
		neutral.objects.back().type = 3;
		const auto normal = xl_compat::runtime_blockers(neutral);
		check(!issue(normal, "segment_ambient_light") && !issue(normal, "format_30_gameplay"), "Neutral format 30 player and hostage profile was rejected");
		auto arena = neutral;
		auto &start = arena.objects.front();
		start.control = 5;
		start.movement = start.render = 1;
		auto &pickup = arena.objects.back();
		pickup.type = 7;
		pickup.control = 13;
		pickup.render = 5;
		auto &room = arena.segments.front();
		room.function = 2;
		room.sides[0].wall = 0;
		arena.walls.resize(1);
		arena.walls.front().type = 2;
		arena.triggers.push_back({ 0, 0, 5 * 65536, -1, { { 0, 0 } } });
		check(!issue(xl_compat::runtime_blockers(arena), "format_30_gameplay"), "Ordinary arena door and repair center rejected");
		arena.walls.front().type = 5;
		check(issue(xl_compat::runtime_blockers(arena), "format_30_gameplay"), "Non-door arena target admitted");
		arena.walls.front().type = 2;
		arena.triggers.front().flags = 2;
		check(issue(xl_compat::runtime_blockers(arena), "format_30_gameplay"), "Unqualified arena trigger flags admitted");
		auto sounds_only = arena;
		sounds_only.objects.front().control = 0;
		sounds_only.segments.front().ambient_light = { 20, 255, 255, 255 };
		sounds_only.triggers = { { 30, 0, 65536, 1, {} } };
		sounds_only.walls.front().type = 4;
		sounds_only.walls.front().trigger = 0;
		auto sound_blocked = [](const auto &level) {
			const auto issues = xl_compat::runtime_blockers(level);
			return issue(issues, "format_30_gameplay") || issue(issues, "segment_ambient_light");
		};
		check(!sound_blocked(sounds_only), "Uniformly lit sound arena rejected");
		auto early_sounds = sounds_only;
		early_sounds.level_version = 28;
		early_sounds.segments.front().ambient_light[0] = 0;
		check(!issue(xl_compat::runtime_blockers(early_sounds), "format_28_gameplay"), "Format 28 sound arena rejected");
		early_sounds.triggers.front().targets.push_back({ 0, 1 });
		check(issue(xl_compat::runtime_blockers(early_sounds), "format_28_gameplay"), "Format 28 accepted a targeted sound");
		auto reject_sound = [&](auto change) {
			auto changed = sounds_only;
			change(changed);
			check(sound_blocked(changed), "Unqualified sound arena admitted");
		};
		reject_sound([](auto &v) { v.triggers.front().time = -1; });
		reject_sound([](auto &v) { v.triggers.front().value = 1; });
		reject_sound([](auto &v) { v.triggers.front().targets.push_back({ 0, 1 }); });
		auto mixed = sounds_only;
		mixed.segments.front().function = 0;
		mixed.segments.front().ambient_light = { 50, 0, 255, 255 };
		mixed.segments.push_back(sounds_only.segments.front());
		check(!sound_blocked(mixed), "Ordinary mixed sound surface rejected");
		mixed.segments.front().function = 2;
		mixed.segments.emplace_back(mixed.segments.front());
		mixed.segments.back().function = 1;
		mixed.segments.back().ambient_light = { 50, 255, 224, 0 };
		check(!sound_blocked(mixed), "Mixed fuel and repair lights rejected");
		mixed.segments.front().function = 0;
		mixed.segments.front().properties = xl_compat::segment_water;
		check(sound_blocked(mixed), "Colored water sound surface admitted");
		reject_sound([](auto &v) { v.segments.front().ambient_light[3] = 0; });
		reject_sound([](auto &v) { v.segments.front().properties = xl_compat::segment_water; });
		reject_sound([](auto &v) { v.segments.emplace_back(); });
		reject_sound([](auto &v) { v.objects.back().type = 2; });
		auto hub = arena;
		hub.objects.resize(1);
		hub.segments.front().function = 10;
		hub.segments.front().properties = 60;
		hub.walls.front().type = 3;
		hub.segments.front().sides[1].wall = 1;
		hub.walls.resize(2);
		hub.walls.back().type = 4;
		hub.reactor_targets = { { 0, 0 } };
		hub.triggers = { { 15, 0, 10, -1, { { 0, 0 } } }, { 10, 0, 5 * 65536, -1, { { 0, 1 } } }, { 3, 0, 2 * 65536, -1, {} } };
		check(!issue(xl_compat::runtime_blockers(hub), "format_30_gameplay"), "Qualified hub actions and combined skybox properties rejected");
		hub.triggers.front().targets.front()[1] = 1;
		check(issue(xl_compat::runtime_blockers(hub), "format_30_gameplay"), "Hub speed boost accepted an open-wall target");
		hub.triggers.front().targets.front()[1] = 0;
		hub.reactor_targets.front()[0] = -1;
		check(issue(xl_compat::runtime_blockers(hub), "format_30_gameplay"), "Hub accepted an invalid reactor target");
		auto lit = neutral;
		lit.segments.front().ambient_light = { 70, 255, 255, 255 };
		check(!issue(xl_compat::runtime_blockers(lit), "segment_ambient_light"), "Room surface lighting rejected");
		lit.objects.back().type = 2;
		check(issue(xl_compat::runtime_blockers(lit), "segment_ambient_light"), "Unqualified robot room lighting admitted");
		neutral.objects.back().contains_count = 1;
		check(issue(xl_compat::runtime_blockers(neutral), "format_30_gameplay"), "Unqualified contained object passed format 30 admission");
		auto robot_level = neutral;
		auto &robot = robot_level.objects.back();
		robot.type = 2;
		robot.id = 17;
		robot.control = robot.movement = robot.render = 1;
		robot.flags = robot.multiplayer = 0;
		robot.control_data.assign(16, 0);
		robot.control_data.front() = 129;
		robot.contains_type = 2;
		robot.contains_id = 15;
		check(!issue(xl_compat::runtime_blockers(robot_level), "format_30_gameplay"), "Ordinary robot with a single robot drop was rejected");
		const auto rejects_robot = [&](auto alter) {
			auto changed = robot_level;
			alter(changed.objects.back());
			check(issue(xl_compat::runtime_blockers(changed), "format_30_gameplay"), "Unqualified format 30 robot passed admission");
		};
		rejects_robot([](auto &v) { v.contains_type = 7; });
		rejects_robot([](auto &v) { v.contains_count = 2; });
		rejects_robot([](auto &v) { v.control_data.front() = 128; });
		rejects_robot([](auto &v) { v.control_data.back() = 1; });
		rejects_robot([](auto &v) { v.control_data.clear(); });
		rejects_robot([](auto &v) { v.multiplayer = 1; });
		rejects_robot([](auto &v) { v.movement = 0; });
		rejects_robot([](auto &v) { v.render = 0; });
		rejects_robot([](auto &v) { v.control = 0; });
		rejects_robot([](auto &v) { v.flags = 1; });
		robot.contains_count = 0;
		check(!issue(xl_compat::runtime_blockers(robot_level), "format_30_gameplay"), "Ordinary robot without a drop was rejected");
		neutral.objects.back().contains_count = 0;
		auto white = robot_level;
		white.objects.back().render_data.assign(33, 0);
		white.objects.back().render_data.back() = -1;
		white.segments.front().ambient_light = { 100, 255, 255, 255 };
		const auto blocked = [](const auto &level) { return issue(xl_compat::runtime_blockers(level), "segment_ambient_light"); };
		check(!blocked(white), "Full white robot room rejected");
		auto altered = white;
		altered.objects.back().render_data.back() = 0;
		check(blocked(altered), "Robot texture override admitted");
		altered = white;
		altered.segments.emplace_back();
		check(blocked(altered), "Mixed robot room lighting admitted");
		altered = white;
		altered.segments.front().ambient_light[0] = 25;
		check(blocked(altered), "Partial robot ambient admitted");
		altered.segments.front().ambient_light = { 100, 0, 255, 0 };
		check(blocked(altered), "Colored robot ambient admitted");
		neutral.objects.back().type = 20;
		neutral.objects.back().render = 13;
		neutral.objects.back().sound_interval[0] = 1;
		const auto sounds = xl_compat::runtime_blockers(neutral);
		check(issue(sounds, "random_sound_interval") && issue(sounds, "format_30_gameplay"), "Random sound lost its format 30 blocker");
		xl_test::layout_patch(wide.bytes, wide.vertices + 8, 0x10007u);
		rejects(wide.bytes, "invalid wide vertex");
		xl_test::layout_patch(wide.bytes, wide.mine + 1, 65536);
		rejects(wide.bytes, "signed index capacity");
	}
	auto classic = xl_test::layout_fixture(7);
	rejects(classic.bytes, "unsupported level version");
	const auto native = xl_compat::inspect_mission_level(classic.bytes);
	check(native.game_version == 31 && native.sections.size() == 9 && native.vertex_colors.empty() &&
	          native.segments.front().owner == -1 && native.segments.front().group == -1 && native.segments.front().sides[0].wall == 0,
	      "Classic descriptor member lost its native geometry or section boundaries");
	classic.bytes.push_back(0);
	check(issue(xl_compat::inspect_mission_level(classic.bytes).unknown, "object_trigger_tail"), "Classic trigger section accepted an unowned byte");
	for (const int base : { 0, 909, 910, 911, 1820, 0x7fff }) {
		auto fixture = xl_test::layout_fixture(26);
		const auto index = fixture.corners[2] + 4;
		xl_test::layout_patch(fixture.bytes, index, 0x8000 | base, 2);
		const auto parsed = xl_compat::inspect_level(fixture.bytes);
		const auto &surface = parsed.segments.front().sides[2];
		check(surface.texture == base && surface.base_texture() == base % 910 && surface.overlay == 0xc005, "Base texture or oriented overlay differs");
		check(!issue(parsed.unknown, "texture_id"), "Wrapped base texture was rejected");
		xl_test::layout_patch(fixture.bytes, index + 2, 0xc000 | 910, 2);
		check(issue(xl_compat::inspect_level(fixture.bytes).unknown, "texture_id"), "Unqualified overlay bypassed admission");
	}
	for (int version : { 21, 22, 23, 25, 26, 27 }) {
		auto fixture = xl_test::layout_fixture(version);
		auto &bytes = fixture.bytes;
		bytes.resize(bytes.size() - 4);
		xl_test::layout_patch(bytes, fixture.game + 71, UINT32_MAX);
		const auto empty = xl_compat::inspect_level(bytes);
		check(empty.triggers.empty() && !empty.object_triggers && empty.object_trigger_records.empty() &&
		          empty.object_trigger_heads.empty() && !issue(empty.unknown, "object_triggers"),
		      "Absent trigger section must have no object-trigger ownership");
		xl_test::layout_patch(bytes, fixture.game + 75, 1);
		rejects(bytes, "triggers: missing data");
		xl_test::layout_patch(bytes, fixture.game + 75, 0);
		xl_test::layout_patch(bytes, fixture.game + 71, static_cast<unsigned>(bytes.size()));
		rejects(bytes);
	}
	for (int version : { 21, 22, 23, 25, 26, 27 }) {
		auto fixture = xl_test::layout_fixture(version);
		auto &bytes = fixture.bytes;
		xl_compat::Bytes records(89 * 2 + 93, 0);
		for (unsigned index = 0; index < 3; ++index) {
			const auto at = index * 89;
			records[at] = 7;
			records[at + 1] = 16;
			records[at + 2] = index < 2 ? 255 : 13;
			records[at + 3] = index < 2 ? 255 : 0;
			records[at + 4] = 5;
			records[at + (index < 2 ? 80 : 84)] = 40;
		}
		bytes.insert(bytes.begin() + fixture.walls, records.begin(), records.end());
		xl_test::layout_patch(bytes, fixture.game + 35, static_cast<unsigned>(fixture.walls));
		xl_test::layout_patch(bytes, fixture.game + 39, 3);
		xl_test::layout_patch(bytes, fixture.game + 47, static_cast<unsigned>(fixture.walls + records.size()));
		xl_test::layout_patch(bytes, fixture.game + 71, static_cast<unsigned>(bytes.size() - 4));
		const auto parsed = xl_compat::inspect_level(bytes);
		check(parsed.objects.size() == 3 && parsed.objects[0].source_end == fixture.walls + 89 &&
		          parsed.objects[1].source_end == fixture.walls + 178 && parsed.objects[2].source_end == fixture.walls + records.size(),
		      "Sentinel powerups displaced following object or wall boundaries");
		check(parsed.objects[0].control == 255 && parsed.objects[0].movement == 255 && parsed.objects[0].control_data.empty() && parsed.objects[0].movement_data.empty(),
		      "Sentinel source bytes were normalized or given a fabricated payload");
		check(!issue(xl_compat::runtime_blockers(parsed), "powerup_sentinel_controller"), "Qualified Fusion sentinel retained its runtime blocker");
		for (int mutation = 0; mutation < 7; ++mutation) {
			auto invalid = parsed;
			auto &object = invalid.objects[0];
			if (mutation == 0) object.id = 17;
			if (mutation == 1) object.flags = 1;
			if (mutation == 2) object.multiplayer = 1;
			if (mutation == 3) object.contains_count = 1;
			if (mutation == 4) object.control_data = { 0 };
			if (mutation == 5) object.movement_data = { 0 };
			if (mutation == 6) object.render_data[0] = 41;
			check(issue(xl_compat::runtime_blockers(invalid), "powerup_sentinel_controller"), "Unqualified sentinel shape bypassed admission");
		}
		for (const auto &change : std::array<std::pair<unsigned, unsigned>, 4>{ { { 0, 2 }, { 2, 254 }, { 3, 254 }, { 4, 1 } } }) {
			auto invalid = bytes;
			invalid[fixture.walls + change.first] = static_cast<unsigned char>(change.second);
			rejects(invalid, "unsupported movement layout");
		}
	}
	int cases = 0;
	for (int version : { 21, 22, 23, 25, 26, 27 }) {
		for (int producer : { -32768, -129, -128, -1, 0, 127, 128, 32767 }) {
			if (version < 25 && (producer < -128 || producer > 127)) continue;
			for (int shape = 0; shape < (version < 25 ? 1 : 3); ++shape) {
				const auto fixture = xl_test::layout_fixture(version, shape, producer, producer);
				const auto parsed = xl_compat::inspect_level(fixture.bytes);
				check(parsed.level_version == version && parsed.game_version == 40 && parsed.segments.size() == 1 && parsed.walls.size() == 1, "Modern layout header or section boundary changed");
				const auto &segment = parsed.segments[0];
				check(segment.producer == producer && segment.value == producer, "Signed producer/value was narrowed");
				check(segment.properties == 32 && segment.damage == std::array<int, 2>{ -1, 32767 } && segment.flags == 3 && segment.light == 65536, "Wide extras displaced properties, damage or light");
				check(segment.sides[5].texture == -1 && segment.sides[5].corners[0] != 255, "Open portal lost explicit corners");
				check(segment.sides[2].overlay == 0xc005 && segment.sides[2].uvl[0] == -32768 && segment.sides[2].uvl[2] == 65535, "Side overlay/UVL boundary changed");
				check(issue(parsed.unsupported, "side_geometry") == (shape != 0), "Nonstandard corner mapping was not diagnosed");
				check(issue(parsed.unsupported, "segment_geometry") == (shape == 2), "Deleted vertex slots were not diagnosed");
				check(parsed.level_name == "Layout control" && parsed.fog_settings.size() == (version == 27 ? 4u : 0u), "Fog displaced level name or model list");
				if (version == 27) check(parsed.fog_settings[3] == std::array<int, 4>{ 255, 0, 130, 255 }, "Fog byte values were changed");
				const auto json = xl_compat::inventory_json(parsed);
				check((json.find("\"fog_settings\"") != std::string::npos) == (version == 27), "Fog JSON presence differs from source layout");
				check((json.find("\"corners\"") != std::string::npos) == (version >= 25), "Explicit corner JSON presence differs from source layout");
				check(!issue(xl_compat::runtime_blockers(parsed), "serialization"), "Audited modern layout rejected by version alone");
				check(issue(xl_compat::runtime_blockers(parsed), "side_geometry") == (shape != 0), "Damage admission changed independent side geometry blockers");
				if (version == 27) {
					auto missing = parsed;
					missing.fog_settings.clear();
					check(issue(xl_compat::runtime_blockers(missing), "authored fog"), "Missing authored fog table bypassed admission");
				}
				const auto report = xl_compat::compatibility_json("layout.rl2", fixture.bytes);
				check(report.find("Level version " + std::to_string(version) + ", game data 40") != std::string::npos && report.find("detailed inspection rejected") == std::string::npos, "Browser lost decoded format evidence");
				check(report.find("Explicit side geometry") != std::string::npos && report.find("Fog volumes and settings") != std::string::npos && report.find("1 fog-bearing volumes") != std::string::npos, "Browser omitted geometry or fog requirements");
				if (version >= 25) check(report.find("independent geometry, fog and gameplay requirements still apply") != std::string::npos, "Browser omitted independent runtime requirements");
				++cases;
			}
		}
		for (int rate : { -32768, -1, 0, 1, 32767 }) {
			auto damage = xl_test::layout_fixture(version);
			const auto offset = damage.extras + (version >= 25 ? 7 : 5);
			xl_test::layout_patch(damage.bytes, offset, rate, 2);
			xl_test::layout_patch(damage.bytes, offset + 2, -1, 2);
			const auto parsed = xl_compat::inspect_level(damage.bytes);
			check(parsed.segments[0].damage == std::array<int, 2>{ rate, -1 }, "Signed segment damage pair lost");
			check(issue(parsed.unsupported, "segment_damage") && !issue(xl_compat::runtime_blockers(parsed), "segment_damage"), "Damage diagnosis/admission differs");
			auto blocked = parsed;
			blocked.unsupported.push_back({ "segment_properties", 0, "128" });
			check(issue(xl_compat::runtime_blockers(blocked), "segment_properties"), "Damage support cleared independent property blockers");
			const auto json = xl_compat::inventory_json(parsed);
			check(json.find("\"damage\": [" + std::to_string(rate) + ", -1]") != std::string::npos, "Damage JSON changed signed raw values");
			const auto report = xl_compat::compatibility_json("damage.rl2", damage.bytes);
			const auto pos = report.find("\"id\": \"segment_resource_damage\"");
			check(pos != std::string::npos, "Browser lost authored segment damage feature");
			const auto row = report.substr(pos, report.find('\n', pos) - pos);
			check(row.find("\"count\": 1") != std::string::npos && row.find("\"status\": \"supported\"") != std::string::npos && row.find("absolute units per second") != std::string::npos && row.find("Component support does not qualify") != std::string::npos, "Browser lost authored damage count, status or scope");
		}
		const auto fixture = xl_test::layout_fixture(version);
		for (std::size_t end = fixture.game; end < fixture.walls; ++end) {
			auto truncated = fixture.bytes;
			// Remove later section dependencies so the bounded game-header reader,
			// including every fog/name byte, is the path that rejects truncation
			for (int section = 0; section < 10; ++section) {
				xl_test::layout_patch(truncated, fixture.game + 35 + section * 12, 0xffffffff);
				xl_test::layout_patch(truncated, fixture.game + 39 + section * 12, 0);
			}
			truncated.resize(end);
			rejects(truncated);
		}
		std::vector<std::size_t> cuts;
		for (const auto corners : fixture.corners)
			for (int byte = 0; byte < (version >= 25 ? 4 : 2); ++byte) cuts.push_back(corners + byte);
		for (auto at = fixture.extras; at <= fixture.colors; ++at) cuts.push_back(at);
		for (const auto cut : cuts) {
			// Retain and rebase a valid game header after a shortened mine section
			// so a global EOF/section-offset check cannot mask missing mine fields
			xl_compat::Bytes truncated(fixture.bytes.begin(), fixture.bytes.begin() + cut);
			truncated.insert(truncated.end(), fixture.bytes.begin() + fixture.game, fixture.bytes.end());
			xl_test::layout_patch(truncated, 12, static_cast<std::uint32_t>(cut));
			xl_test::layout_patch(truncated, cut + 47, static_cast<std::uint32_t>(fixture.walls - fixture.game + cut));
			xl_test::layout_patch(truncated, cut + 71, static_cast<std::uint32_t>(fixture.walls + 25 - fixture.game + cut));
			rejects(truncated, "truncated section");
		}
		for (int invalid : { 20, 24, 29 }) {
			auto bytes = fixture.bytes;
			xl_test::layout_patch(bytes, 4, invalid);
			rejects(bytes, "unsupported level version");
		}
		if (version < 25) continue;
		for (const int corner : { 8, 128, 254 }) {
			auto bytes = fixture.bytes;
			bytes[fixture.corners[0]] = static_cast<unsigned char>(corner);
			rejects(bytes, "invalid side corner");
		}
		auto bytes = fixture.bytes;
		bytes[fixture.corners[0]] = 255;
		rejects(bytes, "invalid side corner");
		bytes = fixture.bytes;
		xl_test::layout_patch(bytes, fixture.vertices + 7 * 2, 0xffff, 2);
		rejects(bytes, "side references deleted vertex");
		bytes = fixture.bytes;
		xl_test::layout_patch(bytes, fixture.vertices, 0xfff7, 2);
		rejects(bytes, "invalid vertex");
		bytes = fixture.bytes;
		xl_test::layout_patch(bytes, fixture.game + 2, 36, 2);
		rejects(bytes, "unsupported level/game version pair");
		// Every shortened side still consumes four corner slots and four UVLs,
		// including source-degenerate zero-, one- and two-corner sides
		for (int active = 0; active < 4; ++active) {
			bytes = fixture.bytes;
			for (int n = active; n < 4; ++n) bytes[fixture.corners[0] + n] = 255;
			const auto decoded = xl_compat::inspect_level(bytes);
			check(issue(decoded.unsupported, "side_geometry") && decoded.segments[0].sides[1].texture == 2, "Degenerate side lost record alignment or admission gate");
		}
	}
	std::cout << cases << " modern layout profiles and malformed boundary controls passed\n";
}
void write_fixture(const std::filesystem::path &directory)
{
	std::filesystem::create_directories(directory);
	const auto fixture = xl_test::layout_fixture(27);
	const auto write = [](const std::filesystem::path &path, const xl_compat::Bytes &bytes) {
		std::ofstream out(path, std::ios::binary);
		out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		check(bool(out), "Cannot write layout CLI fixture");
	};
	write(directory / "layout.rl2", fixture.bytes);
	// A positive ordinal can be a secret detour encoded as an ordinary exit
	auto branch = xl_test::expand_triggers(fixture.bytes, 1);
	const auto table = xl_compat::inspect_level(branch).sections[3].offset;
	branch.at(fixture.walls + 20) = 0;
	branch.at(table) = 3;
	xl_test::layout_patch(branch, table + 4, 14 * 65536);
	write(directory / "branch.rl2", branch);
	constexpr std::uint32_t padding = 65 * 1024 * 1024;
	for (const bool oversized_level : { false, true }) {
		xl_compat::Bytes header{ 'D', '2', 'X' };
		xl_test::hog_member(header, oversized_level ? "large.rl2" : "large.bin", {}, false);
		xl_test::layout_patch(header, 16, padding);
		std::ofstream out(directory / (oversized_level ? "large-level.hog" : "stream.hog"), std::ios::binary);
		out.write(reinterpret_cast<const char *>(header.data()), static_cast<std::streamsize>(header.size()));
		out.seekp(padding - 1, std::ios::cur);
		out.put(0);
		xl_compat::Bytes tail;
		xl_test::hog_member(tail, "layout.rl2", fixture.bytes, true);
		out.write(reinterpret_cast<const char *>(tail.data()), static_cast<std::streamsize>(tail.size()));
		check(bool(out), "Cannot write streaming CLI fixture");
	}
	std::filesystem::copy_file(directory / "stream.hog", directory / "truncated.hog", std::filesystem::copy_options::overwrite_existing);
	std::ofstream invalid(directory / "truncated.hog", std::ios::binary | std::ios::app);
	invalid.put('x');
	invalid.close();
	std::filesystem::copy_file(directory / "stream.hog", directory / "duplicate.hog", std::filesystem::copy_options::overwrite_existing);
	xl_compat::Bytes duplicate;
	xl_test::hog_member(duplicate, "LAYOUT.RL2", fixture.bytes, false);
	std::ofstream duplicate_out(directory / "duplicate.hog", std::ios::binary | std::ios::app);
	duplicate_out.write(reinterpret_cast<const char *>(duplicate.data()), static_cast<std::streamsize>(duplicate.size()));
	std::ofstream raw(directory / "oversized.rl2", std::ios::binary);
	raw.close();
	std::filesystem::resize_file(directory / "oversized.rl2", padding);
}

void write_runtime_fixture(const std::filesystem::path &path, const std::filesystem::path &directory, const std::vector<int> &versions = { 23, 25, 27 }, bool damage = false)
{
	std::ifstream input(path, std::ios::binary);
	check(bool(input), "Cannot open runtime layout source");
	const xl_compat::Bytes archive{ std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
	const auto members = xl_compat::read_hog(archive);
	const auto found = std::find_if(members.begin(), members.end(), [](const auto &member) { return member.name == "neptunxl.rl2"; });
	check(found != members.end(), "Missing audited geometry source");
	auto base = found->bytes;
	const auto source = xl_compat::inspect_level(base);
	check(source.level_version == 23 && source.game_version == 40 && source.segments.size() == 93 && source.objects.size() == 49, "Unexpected runtime layout source");
	const auto extras = source.game_offset - (source.vertices.size() + source.segments.size() * 7 + 910) * 13;
	bool repair = false, protected_room = false;
	for (std::size_t i = 0; i < source.segments.size(); ++i) {
		if (!repair && source.segments[i].function == 1) {
			base.at(extras + i * 13) = 2;
			repair = true;
		} else if (!protected_room && !source.segments[i].function && !source.segments[i].properties) {
			base.at(extras + i * 13 + 4) = xl_compat::segment_no_damage;
			protected_room = true;
		}
	}
	check(repair && protected_room, "Source lacks repair/property control rooms");
	if (damage) {
		// Private derived controls only; keep the original Android fixture byte-identical
		for (int room = 60; room <= 66; ++room) {
			base.at(extras + room * 13) = room == 63 ? 1 : room == 64 ? 2
			                                                          : 0;
			base.at(extras + room * 13 + 4) = room == 60 ? xl_compat::segment_no_damage : 0;
			xl_test::layout_patch(base, extras + room * 13 + 5, room == 61 || room == 66 ? 0 : room == 62 ? -3
			                                                                                              : 3,
			                      2);
			xl_test::layout_patch(base, extras + room * 13 + 7, room == 61 || room == 65 ? 0 : room == 62 ? -5
			                                                                                              : 5,
			                      2);
		}
	}

	xl_compat::Bytes output{ 'D', 'H', 'F' }, reader{ 'D', 'H', 'F' };
	std::filesystem::create_directories(directory);
	std::ofstream descriptor(directory / "rtlayout.mn2", std::ios::binary);
	const auto level_count = versions.size() * (damage ? 5 : 1) + 5;
	descriptor << "d2x-name = Derived XL layouts\nnum_levels = " << level_count << '\n';
	for (int version : versions) descriptor << "rt" << version << ".rl2\n";
	descriptor << "fg27.rl2\nbadprop.rl2\nbadside.rl2\nbadcorn.rl2\n";
	if (damage)
		for (int version : versions) {
			for (const char *variant : { "dr", "ds", "dm", "dz" }) descriptor << variant << version << ".rl2\n";
		}
	descriptor << "rot27.rl2\n";
	for (int version : versions) {
		auto fixture = version <= 23 ? xl_test::RuntimeLayoutFixture{ base, {}, {}, {}, 0 } : xl_test::runtime_layout_fixture(base, version);
		if (version >= 25) {
			for (std::size_t i = 0; i < fixture.extras.size(); ++i) {
				// Inert serialized fields must not alias a native station or robot maker
				const int function = fixture.bytes.at(fixture.extras[i]);
				xl_test::layout_patch(fixture.bytes, fixture.extras[i] + 1, function == 1 || function == 2 ? 499 : i % 2 ? 32767
				                                                                                                         : 32768,
				                      2);
				xl_test::layout_patch(fixture.bytes, fixture.extras[i] + 3, i % 2 ? 32768 : 32767, 2);
			}
		}
		if (version == 21) {
			check(std::none_of(source.objects.begin(), source.objects.end(), [](const auto &object) { return object.render == 12; }), "v21 geometry source has version-dependent lightning payload");
			xl_test::layout_patch(fixture.bytes, 4, 21);
		}
		const auto decoded = xl_compat::inspect_level(fixture.bytes);
		check(xl_compat::runtime_blockers(decoded).empty(), "Derived canonical runtime fixture remains blocked");
		const auto name = "rt" + std::to_string(version);
		xl_test::hog_member(output, name + ".rl2", fixture.bytes, false);
		xl_test::hog_member(reader, name + ".rl2", fixture.bytes, false);
		if (damage) {
			const auto offset = [&](int room) { return version <= 23 ? extras + room * 13 + 5 : fixture.extras[room] + 7; };
			for (const std::string variant : { "dr", "ds", "dm", "dz" }) {
				auto changed = fixture.bytes;
				if (variant == "dz") {
					for (int room = 0; room < 93; ++room) {
						xl_test::layout_patch(changed, offset(room), 0, 2);
						xl_test::layout_patch(changed, offset(room) + 2, 0, 2);
					}
				} else if (variant == "dm") {
					for (int byte = 0; byte < 4; ++byte) std::swap(changed.at(offset(60) + byte), changed.at(offset(61) + byte));
				} else xl_test::layout_patch(changed, offset(60), variant == "ds" ? -3 : 4, 2);
				xl_test::hog_member(output, variant + std::to_string(version) + ".rl2", changed, false);
			}
		}

		for (const auto &member : members) {
			if (member.name.size() <= 8 || member.name.substr(0, 8) != "neptunxl") continue;
			const auto extension = member.name.substr(8);
			if (extension == ".rl2" || extension == ".mn2" || extension == ".lgt" || extension == ".clr") continue;
			xl_test::hog_member(output, name + extension, member.bytes, false);
			if (version == 27) xl_test::hog_member(output, "fg27" + extension, member.bytes, false);
		}
		xl_compat::Bytes lgt, clr;
		for (int texture = 0; texture < 910; ++texture) {
			xl_test::layout_put(lgt, texture == 302 ? (version == 21 ? 1 : version - 22) * 16384 : 0, 4);
			xl_test::layout_put(clr, 1, 1);
			for (int channel : { 0, 0, 2147483647 }) xl_test::layout_put(clr, channel, 4);
		}
		xl_test::hog_member(output, name + ".lgt", lgt, false);
		xl_test::hog_member(output, name + ".clr", clr, false);
		if (version == 27) {
			auto changed = fixture.bytes;
			changed.at(fixture.fog) ^= 255;
			xl_test::hog_member(output, "fg27.rl2", changed, false);
			xl_test::hog_member(reader, "fg27.rl2", changed, false);
			xl_test::hog_member(output, "fg27.lgt", lgt, false);
			xl_test::hog_member(output, "fg27.clr", clr, false);
			changed = fixture.bytes;
			changed.at(fixture.extras[0] + 6) |= 128;
			xl_test::hog_member(output, "badprop.rl2", changed, false);
			changed = fixture.bytes;
			const auto corners = fixture.corners[0][0];
			std::rotate(changed.begin() + corners, changed.begin() + corners + 1, changed.begin() + corners + 4);
			xl_test::hog_member(output, "rot27.rl2", changed, false);
			changed.at(corners) = changed.at(corners + 1);
			xl_test::hog_member(output, "badside.rl2", changed, false);
			changed.at(corners) = 8;
			xl_test::hog_member(output, "badcorn.rl2", changed, false);
		}
	}
	std::ofstream hog(directory / "rtlayout.hog", std::ios::binary);
	hog.write(reinterpret_cast<const char *>(output.data()), static_cast<std::streamsize>(output.size()));
	std::ofstream oracle(directory / "runtime-reader.hog", std::ios::binary);
	oracle.write(reinterpret_cast<const char *>(reader.data()), static_cast<std::streamsize>(reader.size()));
	check(bool(hog) && bool(descriptor) && bool(oracle), "Cannot write derived runtime layout package");
	std::cout << "Derived " << versions.size() << " versions in" << " canonical runtime package written; geometry unchanged, repair/property/light controls labeled\n";
}
} // namespace
int main(int argc, char **argv)
{
	try {
		if (argc == 4 && std::string(argv[1]) == "--runtime") write_runtime_fixture(argv[2], argv[3]);
		else if (argc == 4 && std::string(argv[1]) == "--runtime-damage") write_runtime_fixture(argv[2], argv[3], { 21, 23, 25, 27 }, true);
		else if (argc == 4 && std::string(argv[1]) == "--runtime-v21") write_runtime_fixture(argv[2], argv[3], { 21, 23, 25, 27 });
		else if (argc == 4 && std::string(argv[1]) == "--runtime-modern") write_runtime_fixture(argv[2], argv[3], { 21, 23, 25, 26, 27 });
		else if (argc == 4 && std::string(argv[1]) == "--runtime-android-v26") write_runtime_fixture(argv[2], argv[3], { 23, 26, 27 });
		else if (argc == 3 && std::string(argv[1]) == "--write") write_fixture(argv[2]);
		else if (argc == 3 && std::string(argv[1]) == "--age") std::filesystem::last_write_time(argv[2], std::filesystem::file_time_type::clock::now() - std::chrono::hours(24));
		else {
			check(argc == 1, "Unexpected modern layout arguments");
			contract();
		}
		return 0;
	} catch (const std::exception &e) {
		std::cerr << e.what() << '\n';
		return 1;
	}
}
