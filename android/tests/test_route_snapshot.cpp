#include "route_snapshot.h"
#include "route_metadata_json.hpp"
#include "route_snapshot_c.h"
#include "route_edge.h"
#include "guidebot_route_certifier.h"
#include "guidebot_route_decision.h"
#include "route_analysis_cache.h"
#include "route_planner.h"
#include "route_planner_c.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#ifdef NDEBUG
#undef assert
#define assert(condition)                                                 \
	do {                                                                  \
		if (!(condition)) {                                               \
			fprintf(stderr, "assertion failed: %s (%s:%d)\n", #condition, \
			        __FILE__, __LINE__);                                  \
			abort();                                                      \
		}                                                                 \
	} while (0)
#endif

namespace
{

struct test_level {
	int explored[2] = {};
	int flyable = 0;
	int wall_flags = 0;
	int wall_opening = 0;
	int wallless = 0;
	int key_mask = 0;
	int child = 1;
	int trigger_flags = 0;
	int object_segment = 1;
	int object_flags = 82;
	int object_contains_type = 83;
	int object_contains_id = 84;
	int object_contains_count = 2;
	int object_boss = 1;
	int navigator_radius = 7;
	int wall_key[2] = { 20, 21 };
	int side_clearance = 8 * 65536;
	int hard_blocked = 1;
	int control_center_link = 1;
	int exit_trigger = 1;
};

int segment_child(void *user, int segment, int side)
{
	const auto &level = *static_cast<test_level *>(user);
	if (side != 0)
		return -1;
	if (segment == 0)
		return level.child;
	if (segment == 1)
		return 0;
	return -1;
}

int segment_explored(void *user, int segment)
{
	return static_cast<test_level *>(user)->explored[segment];
}

int segment_special(void *, int segment)
{
	return segment == 0 ? 7 : 0;
}

int reverse_side(void *, int, int)
{
	return 0;
}

int side_flyable(void *user, int segment, int side)
{
	return segment == 0 && side == 0
	           ? static_cast<test_level *>(user)->flyable
	           : 0;
}

int side_clearance(void *user, int segment, int side)
{
	return side == 0 && (segment == 0 || segment == 1)
	           ? static_cast<test_level *>(user)->side_clearance
	           : 0;
}

int side_hard_blocked(void *user, int segment, int side)
{
	return segment == 1 && side == 0
	           ? static_cast<test_level *>(user)->hard_blocked
	           : 0;
}

int side_control_center_link(void *user, int segment, int side)
{
	return segment == 0 && side == 0
	           ? static_cast<test_level *>(user)->control_center_link
	           : 0;
}

int side_exit(void *user, int segment, int side)
{
	return segment == 1 && side == 0
	           ? static_cast<test_level *>(user)->exit_trigger
	           : 0;
}

int wall_num(void *user, int segment, int side)
{
	if (static_cast<test_level *>(user)->wallless)
		return -1;
	return side == 0 ? segment : -1;
}

int wall_segment(void *, int wall)
{
	return wall;
}

int wall_side(void *, int)
{
	return 0;
}

int wall_type(void *, int wall)
{
	return 10 + wall;
}

int wall_flags(void *user, int wall)
{
	return wall == 0 ? static_cast<test_level *>(user)->wall_flags : 0;
}

int wall_is_opening(void *user, int wall)
{
	return wall == 0 ? static_cast<test_level *>(user)->wall_opening : 0;
}

int wall_keys(void *user, int wall)
{
	return static_cast<test_level *>(user)->wall_key[wall];
}

int wall_clip_flags(void *, int wall)
{
	return 30 + wall;
}

int wall_trigger(void *, int wall)
{
	(void) wall;
	return 0;
}

int opener_count(void *, int segment, int side)
{
	return segment == 1 && side == 0 ? 1 : 0;
}

int opener_wall(void *, int, int, int)
{
	return 0;
}

int trigger_type(void *, int)
{
	return 70;
}

int trigger_flags(void *user, int)
{
	return static_cast<test_level *>(user)->trigger_flags;
}

int trigger_link_count(void *, int)
{
	return 1;
}

int trigger_link_segment(void *, int, int)
{
	return 1;
}

int trigger_link_side(void *, int, int)
{
	return 0;
}

int object_count(void *)
{
	return 1;
}

int object_segment(void *user, int)
{
	return static_cast<test_level *>(user)->object_segment;
}

int object_type(void *, int)
{
	return 80;
}

int object_id(void *, int)
{
	return 81;
}

int object_flags(void *user, int)
{
	return static_cast<test_level *>(user)->object_flags;
}

int object_contains_type(void *user, int)
{
	return static_cast<test_level *>(user)->object_contains_type;
}

int object_contains_id(void *user, int)
{
	return static_cast<test_level *>(user)->object_contains_id;
}

int object_contains_count(void *user, int)
{
	return static_cast<test_level *>(user)->object_contains_count;
}

int object_position(void *, int, int xyz[3])
{
	xyz[0] = 85;
	xyz[1] = 86;
	xyz[2] = 87;
	return 1;
}

int object_is_boss(void *user, int)
{
	return static_cast<test_level *>(user)->object_boss;
}

int object_is_companion(void *, int)
{
	return 0;
}

int object_is_fleeing(void *, int)
{
	return 1;
}

int segment_center(void *, int segment, int xyz[3])
{
	xyz[0] = segment * 100;
	xyz[1] = segment * 100 + 1;
	xyz[2] = segment * 100 + 2;
	return 1;
}

int segment_vertex(void *, int segment, int vertex, int xyz[3])
{
	xyz[0] = segment * 1000 + vertex * 10;
	xyz[1] = xyz[0] + 1;
	xyz[2] = xyz[0] + 2;
	return 1;
}

int side_center(void *, int segment, int side, int xyz[3])
{
	xyz[0] = segment * 200 + side * 10;
	xyz[1] = xyz[0] + 1;
	xyz[2] = xyz[0] + 2;
	return 1;
}

int start_position(void *, int xyz[3])
{
	xyz[0] = 7;
	xyz[1] = 8;
	xyz[2] = 9;
	return 1;
}

struct test_visibility {
	int segment = -1;
	int wall = -1;
	dxx_route::route_position position;
	int second_segment = -1;
	dxx_route::route_position second_position;
	int incidence_cosine = LEVEL_METADATA_SHOT_COSINE_ONE;
	int second_incidence_cosine = LEVEL_METADATA_SHOT_COSINE_ONE;
	int conditional_wall = -1;
	int conditional_segment = -1;
	int blocker_wall = -1;
	int calls = 0;
};

struct test_progress {
	int calls = 0;
	int completed = -1;
	int total = 0;
};

int cancel_analysis(void *user)
{
	return *static_cast<bool *>(user);
}

void progress_report(
    void *user, const char *stage, int completed, int total)
{
	auto &progress = *static_cast<test_progress *>(user);
	assert(stage && std::string(stage) == "route_visibility");
	assert(total >= 0);
	assert(completed >= 0 && completed <= total);
	progress.calls++;
	progress.completed = completed;
	progress.total = total;
}

int wall_shootable(
    void *user,
    int segment,
    const dxx_route::route_position &position,
    int wall)
{
	auto &visible = *static_cast<test_visibility *>(user);
	++visible.calls;
	return wall == visible.wall &&
	               ((segment == visible.segment &&
	                 position.value == visible.position.value) ||
	                (segment == visible.second_segment &&
	                 position.value == visible.second_position.value))
	           ? 1
	           : 0;
}

int wall_not_shootable(
    void *, int, const dxx_route::route_position &, int)
{
	return 0;
}

int wall_conditionally_shootable(
    void *user,
    int segment,
    const dxx_route::route_position &position,
    int wall, int)
{
	const auto &visible = *static_cast<test_visibility *>(user);
	return wall == visible.conditional_wall &&
	               segment == visible.conditional_segment &&
	               position.value == visible.second_position.value
	           ? 1
	           : 0;
}

int wall_first_shot_blocker(
    void *user,
    int,
    const dxx_route::route_position &,
    int wall)
{
	const auto &visible = *static_cast<test_visibility *>(user);
	return wall == visible.conditional_wall ? visible.blocker_wall : -1;
}

int wall_shot_incidence_cosine(
    void *user,
    const dxx_route::route_position &position,
    int wall)
{
	const auto &visible = *static_cast<test_visibility *>(user);
	if (wall != visible.wall)
		return LEVEL_METADATA_SHOT_COSINE_ONE;
	if (position.value == visible.second_position.value)
		return visible.second_incidence_cosine;
	return visible.incidence_cosine;
}

dxx_route::route_snapshot make_nested_trigger_snapshot()
{
	dxx_route::route_snapshot snapshot;
	snapshot.topology.segments.resize(4);
	snapshot.state.segments.resize(4);
	for (int segment = 0; segment < 4; ++segment) {
		auto &center = snapshot.topology.segments[segment].center;
		center.valid = true;
		center.value = { segment * 10 * 65536, 0, 0 };
	}
	auto connect = [&](int from, int side, int to, int reverse) {
		snapshot.topology.segments[from].sides[side].child = to;
		snapshot.topology.segments[from].sides[side].reverse_side = reverse;
		snapshot.topology.segments[from].sides[side].center =
		    snapshot.topology.segments[from].center;
	};
	connect(0, 0, 1, 0);
	connect(1, 0, 0, 0);
	connect(1, 1, 2, 0);
	connect(2, 0, 1, 1);
	connect(2, 1, 3, 0);
	connect(3, 0, 2, 1);
	snapshot.state.segments[0].sides[0].flyable = true;
	snapshot.state.segments[1].sides[0].flyable = true;
	snapshot.state.segments[1].sides[1].hard_blocked = true;
	snapshot.state.segments[2].sides[0].hard_blocked = true;
	snapshot.state.segments[2].sides[1].hard_blocked = true;
	snapshot.state.segments[3].sides[0].hard_blocked = true;

	snapshot.topology.walls.resize(4);
	snapshot.state.walls.resize(4);
	auto source_wall = [&](int wall, int segment, int side, int trigger) {
		auto &topology = snapshot.topology.walls[wall];
		topology.segment = segment;
		topology.side = side;
		topology.target = snapshot.topology.segments[segment].center;
		topology.shootable_trigger = true;
		snapshot.topology.segments[segment].sides[side].wall = wall;
		snapshot.state.walls[wall].kind = dxx_route::route_wall_kind::overlay;
		snapshot.state.walls[wall].trigger = trigger;
	};
	auto target_wall = [&](int wall, int segment, int side, int source) {
		auto &topology = snapshot.topology.walls[wall];
		topology.segment = segment;
		topology.side = side;
		topology.target = snapshot.topology.segments[segment].center;
		snapshot.topology.segments[segment].sides[side].wall = wall;
		snapshot.topology.segments[segment].sides[side].opener_walls = {
			source,
		};
		snapshot.state.walls[wall].kind = dxx_route::route_wall_kind::door;
	};
	source_wall(0, 0, 2, 1);
	target_wall(1, 1, 1, 0);
	source_wall(2, 2, 2, 0);
	target_wall(3, 2, 1, 2);

	snapshot.topology.triggers.resize(2);
	snapshot.state.triggers.resize(2);
	for (int trigger = 0; trigger < 2; ++trigger) {
		snapshot.topology.triggers[trigger].raw_type = 70;
		snapshot.topology.triggers[trigger].actions = { dxx_route::route_trigger_kind::open_door };
	}
	snapshot.topology.triggers[0].links.push_back({ 2, 1 });
	snapshot.topology.triggers[1].links.push_back({ 1, 1 });
	snapshot.state.start_segment = 0;
	snapshot.state.start_position = snapshot.topology.segments[0].center;
	return snapshot;
}

dxx_route::route_snapshot make_restored_switch_snapshot()
{
	auto snapshot = make_nested_trigger_snapshot();
	/* Trigger 0's shootable source has been removed by an earlier open-wall
	 * transition. Trigger 2 restores that surface so trigger 0 can be fired. */
	snapshot.state.walls[2].kind = dxx_route::route_wall_kind::open;
	snapshot.topology.walls.resize(5);
	snapshot.state.walls.resize(5);
	auto &restore_source = snapshot.topology.walls[4];
	restore_source.segment = 0;
	restore_source.side = 3;
	restore_source.target = snapshot.topology.segments[0].center;
	restore_source.shootable_trigger = true;
	snapshot.topology.segments[0].sides[3].wall = 4;
	snapshot.state.walls[4].kind = dxx_route::route_wall_kind::overlay;
	snapshot.state.walls[4].trigger = 2;
	snapshot.topology.triggers.resize(3);
	snapshot.state.triggers.resize(3);
	snapshot.topology.triggers[2].raw_type = 76;
	snapshot.topology.triggers[2].actions = { dxx_route::route_trigger_kind::close_wall };
	snapshot.topology.triggers[2].one_shot = true;
	snapshot.topology.triggers[2].links.push_back({ 2, 2 });
	return snapshot;
}

dxx_route::route_snapshot make_doubled_restored_switch_snapshot()
{
	auto snapshot = make_restored_switch_snapshot();
	snapshot.topology.segments.resize(5);
	snapshot.state.segments.resize(5);
	snapshot.topology.segments[4].center.valid = true;
	snapshot.topology.segments[4].center.value = { 40 * 65536, 0, 0 };
	auto connect = [&](int from, int side, int to, int reverse) {
		auto &topology = snapshot.topology.segments[from].sides[side];
		topology.child = to;
		topology.reverse_side = reverse;
		topology.center = snapshot.topology.segments[from].center;
	};
	connect(3, 1, 4, 0);
	connect(4, 0, 3, 1);
	snapshot.state.segments[3].sides[1].hard_blocked = true;
	snapshot.state.segments[4].sides[0].hard_blocked = true;
	snapshot.topology.walls.resize(9);
	snapshot.state.walls.resize(9);
	auto &hidden_source = snapshot.topology.walls[5];
	hidden_source.segment = 3;
	hidden_source.side = 2;
	hidden_source.target = snapshot.topology.segments[3].center;
	hidden_source.shootable_trigger = true;
	snapshot.topology.segments[3].sides[2].wall = 5;
	snapshot.state.walls[5].kind = dxx_route::route_wall_kind::open;
	snapshot.state.walls[5].trigger = 3;
	snapshot.topology.segments[3].sides[1].wall = 6;
	snapshot.topology.segments[3].sides[1].opener_walls = { 5 };
	snapshot.topology.walls[6].segment = 3;
	snapshot.topology.walls[6].side = 1;
	snapshot.state.walls[6].kind = dxx_route::route_wall_kind::door;
	snapshot.topology.segments[4].sides[0].wall = 7;
	snapshot.topology.walls[7].segment = 4;
	snapshot.topology.walls[7].side = 0;
	snapshot.state.walls[7].kind = dxx_route::route_wall_kind::door;
	auto &restore_source = snapshot.topology.walls[8];
	restore_source.segment = 0;
	restore_source.side = 4;
	restore_source.target = snapshot.topology.segments[0].center;
	restore_source.shootable_trigger = true;
	snapshot.topology.segments[0].sides[4].wall = 8;
	snapshot.state.walls[8].kind = dxx_route::route_wall_kind::overlay;
	snapshot.state.walls[8].trigger = 4;
	snapshot.topology.triggers.resize(5);
	snapshot.state.triggers.resize(5);
	snapshot.topology.triggers[3].raw_type = 70;
	snapshot.topology.triggers[3].actions = { dxx_route::route_trigger_kind::open_door };
	snapshot.topology.triggers[3].links.push_back({ 3, 1 });
	snapshot.topology.triggers[4].raw_type = 76;
	snapshot.topology.triggers[4].actions = { dxx_route::route_trigger_kind::close_wall };
	snapshot.topology.triggers[4].one_shot = true;
	snapshot.topology.triggers[4].links.push_back({ 3, 2 });
	return snapshot;
}

dxx_route::route_snapshot make_prepared_restored_switch_snapshot()
{
	dxx_route::route_snapshot snapshot;
	snapshot.topology.segments.resize(3);
	snapshot.state.segments.resize(3);
	for (int segment = 0; segment < 3; ++segment) {
		auto &center = snapshot.topology.segments[segment].center;
		center.valid = true;
		center.value = { segment * 10 * 65536, 0, 0 };
	}
	auto connect = [&](int from, int side, int to, int reverse) {
		auto &topology = snapshot.topology.segments[from].sides[side];
		topology.child = to;
		topology.reverse_side = reverse;
		topology.center = snapshot.topology.segments[from].center;
	};
	connect(0, 0, 1, 0);
	connect(1, 0, 0, 0);
	connect(1, 1, 2, 0);
	connect(2, 0, 1, 1);
	snapshot.state.segments[0].sides[0].hard_blocked = true;
	snapshot.state.segments[1].sides[0].hard_blocked = true;
	snapshot.state.segments[1].sides[1].hard_blocked = true;
	snapshot.state.segments[2].sides[0].hard_blocked = true;

	snapshot.topology.walls.resize(5);
	snapshot.state.walls.resize(5);
	auto source_wall = [&](int wall, int segment, int side, int trigger) {
		auto &topology = snapshot.topology.walls[wall];
		topology.segment = segment;
		topology.side = side;
		topology.target = snapshot.topology.segments[segment].center;
		topology.shootable_trigger = true;
		snapshot.topology.segments[segment].sides[side].wall = wall;
		snapshot.state.walls[wall].kind = dxx_route::route_wall_kind::overlay;
		snapshot.state.walls[wall].trigger = trigger;
	};
	source_wall(0, 1, 2, 0);
	source_wall(2, 0, 2, 2);
	source_wall(3, 0, 3, 1);
	auto target_wall = [&](int wall, int segment, int side) {
		snapshot.topology.walls[wall].segment = segment;
		snapshot.topology.walls[wall].side = side;
		snapshot.topology.segments[segment].sides[side].wall = wall;
		snapshot.state.walls[wall].kind = dxx_route::route_wall_kind::door;
	};
	target_wall(1, 0, 0);
	target_wall(4, 1, 1);
	/* Keep the preparation route represented by effective wall state even after
	 * the closer rearms trigger 2 by restoring wall 0. */
	snapshot.topology.walls[1].shootable_trigger = true;
	snapshot.topology.segments[0].sides[0].opener_walls = { 0, 2 };
	snapshot.topology.segments[1].sides[1].opener_walls = { 0 };

	snapshot.topology.triggers.resize(3);
	snapshot.state.triggers.resize(3);
	snapshot.topology.triggers[0].actions = { dxx_route::route_trigger_kind::open_door };
	snapshot.topology.triggers[0].links.push_back({ 1, 1 });
	snapshot.topology.triggers[1].actions = { dxx_route::route_trigger_kind::close_wall };
	snapshot.topology.triggers[1].links.push_back({ 1, 2 });
	snapshot.topology.triggers[2].actions = { dxx_route::route_trigger_kind::open_wall };
	snapshot.topology.triggers[2].links.push_back({ 1, 2 });
	snapshot.topology.triggers[2].links.push_back({ 0, 0 });
	snapshot.state.start_segment = 0;
	snapshot.state.start_position = snapshot.topology.segments[0].center;
	return snapshot;
}

dxx_route::route_snapshot make_passive_close_replan_snapshot()
{
	dxx_route::route_snapshot snapshot;
	snapshot.topology.segments.resize(4);
	snapshot.state.segments.resize(4);
	for (int segment = 0; segment < 4; ++segment) {
		auto &center = snapshot.topology.segments[segment].center;
		center.valid = true;
		center.value = { segment == 3 ? 10 * 65536 : segment * 10 * 65536,
			             segment == 3 ? 10 * 65536 : 0, 0 };
	}
	auto connect = [&](int from, int side, int to, int reverse, int wall) {
		auto &topology_side = snapshot.topology.segments[from].sides[side];
		topology_side.child = to;
		topology_side.reverse_side = reverse;
		topology_side.wall = wall;
		topology_side.center = snapshot.topology.segments[from].center;
	};
	connect(0, 0, 1, 0, 0);
	connect(1, 0, 0, 0, 1);
	connect(1, 1, 2, 0, 2);
	connect(2, 0, 1, 1, 3);
	connect(1, 2, 3, 0, -1);
	connect(3, 0, 1, 2, -1);
	for (int segment = 0; segment < 4; ++segment)
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side)
			if (snapshot.topology.segments[segment].sides[side].child >= 0)
				snapshot.state.segments[segment].sides[side].flyable = true;
	snapshot.topology.segments[2].sides[5].child = -2;
	snapshot.topology.segments[2].sides[5].center =
	    snapshot.topology.segments[2].center;

	snapshot.topology.walls.resize(5);
	snapshot.state.walls.resize(5);
	for (int wall = 0; wall < 4; ++wall) {
		auto &topology_wall = snapshot.topology.walls[wall];
		topology_wall.segment = wall == 0 ? 0 : wall == 1 ? 1
		                                    : wall == 2   ? 1
		                                                  : 2;
		topology_wall.side = wall < 2 ? 0 : wall == 2 ? 1
		                                              : 0;
		snapshot.state.walls[wall].kind = dxx_route::route_wall_kind::open;
	}
	snapshot.state.walls[0].trigger = 0;
	snapshot.topology.segments[1].sides[1].opener_walls = { 4 };
	snapshot.topology.segments[2].sides[0].opener_walls = { 4 };
	auto &switch_wall = snapshot.topology.walls[4];
	switch_wall.segment = 3;
	switch_wall.side = 2;
	switch_wall.target = snapshot.topology.segments[3].center;
	switch_wall.shootable_trigger = true;
	snapshot.topology.segments[3].sides[2].wall = 4;
	snapshot.state.walls[4].kind = dxx_route::route_wall_kind::overlay;
	snapshot.state.walls[4].trigger = 1;

	snapshot.topology.triggers.resize(2);
	snapshot.state.triggers.resize(2);
	snapshot.topology.triggers[0].actions = { dxx_route::route_trigger_kind::close_wall };
	snapshot.topology.triggers[0].one_shot = true;
	snapshot.topology.triggers[0].links.push_back({ 1, 1 });
	snapshot.topology.triggers[1].actions = { dxx_route::route_trigger_kind::open_wall };
	snapshot.topology.triggers[1].links.push_back({ 1, 1 });
	snapshot.state.start_segment = 0;
	snapshot.state.start_position = snapshot.topology.segments[0].center;
	return snapshot;
}

dxx_route::route_snapshot make_conditional_hidden_door_snapshot()
{
	dxx_route::route_snapshot snapshot;
	snapshot.topology.segments.resize(4);
	snapshot.state.segments.resize(4);
	for (int segment = 0; segment < 4; ++segment) {
		auto &center = snapshot.topology.segments[segment].center;
		center.valid = true;
		center.value = { segment * 10 * 65536, 0, 0 };
	}
	auto connect = [&](int from, int side, int to, int reverse) {
		auto &topology = snapshot.topology.segments[from].sides[side];
		topology.child = to;
		topology.reverse_side = reverse;
		topology.center = snapshot.topology.segments[from].center;
	};
	connect(0, 0, 1, 0);
	connect(1, 0, 0, 0);
	connect(1, 1, 2, 0);
	connect(2, 0, 1, 1);
	connect(2, 1, 3, 0);
	connect(3, 0, 2, 1);
	snapshot.state.segments[0].sides[0].flyable = true;
	snapshot.state.segments[1].sides[0].flyable = true;
	snapshot.state.segments[1].sides[1].hard_blocked = true;
	snapshot.state.segments[2].sides[0].hard_blocked = true;
	snapshot.state.segments[2].sides[1].hard_blocked = true;
	snapshot.state.segments[3].sides[0].hard_blocked = true;

	snapshot.topology.walls.resize(5);
	snapshot.state.walls.resize(5);
	auto source_wall = [&](int wall, int segment, int side, int trigger) {
		auto &topology = snapshot.topology.walls[wall];
		topology.segment = segment;
		topology.side = side;
		topology.target = snapshot.topology.segments[segment].center;
		topology.shootable_trigger = true;
		snapshot.state.walls[wall].kind = dxx_route::route_wall_kind::overlay;
		snapshot.state.walls[wall].trigger = trigger;
	};
	source_wall(0, 0, 2, 1);
	source_wall(1, 3, 2, 0);
	snapshot.topology.segments[1].sides[1].wall = 2;
	snapshot.topology.segments[1].sides[1].opener_walls = { 1 };
	snapshot.topology.walls[2].segment = 1;
	snapshot.topology.walls[2].side = 1;
	snapshot.state.walls[2].kind = dxx_route::route_wall_kind::other;
	snapshot.topology.segments[2].sides[1].wall = 3;
	snapshot.topology.segments[2].sides[1].opener_walls = { 0 };
	snapshot.topology.walls[3].segment = 2;
	snapshot.topology.walls[3].side = 1;
	snapshot.topology.walls[3].target =
	    snapshot.topology.segments[2].sides[1].center;
	snapshot.state.walls[3].kind = dxx_route::route_wall_kind::door;
	snapshot.state.walls[3].hidden = true;
	snapshot.state.walls[3].locked = true;
	snapshot.state.walls[3].key = dxx_route::route_key_requirement::none;
	snapshot.topology.segments[3].sides[0].wall = 4;
	snapshot.topology.walls[4].segment = 3;
	snapshot.topology.walls[4].side = 0;
	snapshot.state.walls[4] = snapshot.state.walls[3];

	snapshot.topology.triggers.resize(2);
	snapshot.state.triggers.resize(2);
	snapshot.topology.triggers[0].raw_type = 9;
	snapshot.topology.triggers[0].actions = { dxx_route::route_trigger_kind::open_wall };
	snapshot.topology.triggers[0].links.push_back({ 1, 1 });
	snapshot.topology.triggers[1].raw_type = 7;
	snapshot.topology.triggers[1].actions = { dxx_route::route_trigger_kind::unlock_door };
	snapshot.topology.triggers[1].links.push_back({ 2, 1 });
	snapshot.state.start_segment = 0;
	snapshot.state.start_position = snapshot.topology.segments[0].center;
	return snapshot;
}

dxx_route::route_snapshot make_guided_launch_prerequisite_snapshot()
{
	using namespace dxx_route;
	route_snapshot snapshot;
	snapshot.topology.segments.resize(3);
	snapshot.state.segments.resize(3);
	snapshot.topology.walls.resize(8);
	snapshot.state.walls.resize(8);
	snapshot.topology.triggers.resize(2);
	snapshot.state.triggers.resize(2);
	for (int segment = 0; segment < 3; ++segment) {
		auto &center = snapshot.topology.segments[segment].center;
		center.valid = true;
		center.value = { segment * 10 * 65536, 0, 0 };
	}
	auto side = [&](int from, int face, int to, int reverse, int wall, int opener) {
		auto &edge = snapshot.topology.segments[from].sides[face];
		edge.child = to;
		edge.reverse_side = reverse;
		edge.wall = wall;
		edge.center = snapshot.topology.segments[from].center;
		if (opener >= 0) edge.opener_walls = { opener };
		snapshot.topology.walls[wall].segment = from;
		snapshot.topology.walls[wall].side = face;
		snapshot.topology.walls[wall].target = edge.center;
		snapshot.state.walls[wall].kind = route_wall_kind::closed;
	};
	side(0, 0, 2, 0, 2, 1);
	side(2, 0, 0, 0, 3, 1);
	side(0, 1, 1, 0, 4, 0);
	side(1, 0, 0, 1, 5, 0);
	side(1, 1, 2, 1, 6, -1);
	side(2, 1, 1, 1, 7, -1);
	for (int trigger = 0; trigger < 2; ++trigger) {
		const int segment = trigger * 2;
		auto &wall = snapshot.topology.walls[trigger];
		wall.segment = segment;
		wall.side = 2;
		wall.target = snapshot.topology.segments[segment].center;
		wall.shootable_trigger = true;
		snapshot.topology.segments[segment].sides[2].wall = trigger;
		snapshot.state.walls[trigger].kind = route_wall_kind::overlay;
		snapshot.state.walls[trigger].trigger = trigger;
		snapshot.topology.triggers[trigger].actions = { route_trigger_kind::open_wall };
		snapshot.topology.triggers[trigger].links.push_back({ 0, 1 - trigger });
	}
	snapshot.topology.segments[0].sides[5].child = -2;
	snapshot.topology.segments[0].sides[5].center = snapshot.topology.segments[0].center;
	snapshot.state.start_segment = 0;
	snapshot.state.start_position = snapshot.topology.segments[0].center;
	route_state_object reactor;
	reactor.kind = route_object_kind::control_center;
	reactor.segment = 2;
	reactor.position = snapshot.topology.segments[2].center;
	snapshot.state.objects = { reactor };
	return snapshot;
}

dxx_route::route_snapshot make_fleeing_carrier_snapshot(bool fleeing)
{
	dxx_route::route_snapshot snapshot;
	snapshot.topology.segments.resize(3);
	snapshot.state.segments.resize(3);
	for (int segment = 0; segment < 3; ++segment) {
		auto &center = snapshot.topology.segments[segment].center;
		center.valid = true;
		center.value = { segment * 10 * 65536, 0, 0 };
	}
	auto connect = [&](int from, int side, int to, int reverse, int wall) {
		auto &topology_side = snapshot.topology.segments[from].sides[side];
		topology_side.child = to;
		topology_side.reverse_side = reverse;
		topology_side.wall = wall;
		topology_side.center = snapshot.topology.segments[from].center;
	};
	connect(0, 0, 1, 0, 0);
	connect(1, 0, 0, 0, 1);
	connect(0, 1, 2, 0, 2);
	connect(2, 0, 0, 1, 3);

	snapshot.topology.walls.resize(4);
	snapshot.state.walls.resize(4);
	auto configure_door = [&](int wall, int segment, int side) {
		snapshot.topology.walls[wall].segment = segment;
		snapshot.topology.walls[wall].side = side;
		snapshot.state.walls[wall].kind =
		    dxx_route::route_wall_kind::door;
		snapshot.state.walls[wall].key =
		    dxx_route::route_key_requirement::none;
	};
	configure_door(0, 0, 0);
	configure_door(1, 1, 0);
	configure_door(2, 0, 1);
	configure_door(3, 2, 0);
	snapshot.state.walls[1].locked = true;
	snapshot.state.walls[2].key =
	    dxx_route::route_key_requirement::blue;
	snapshot.state.walls[3].key =
	    dxx_route::route_key_requirement::blue;

	snapshot.state.objects.resize(1);
	auto &carrier = snapshot.state.objects[0];
	carrier.segment = 1;
	carrier.kind = dxx_route::route_object_kind::robot;
	carrier.contains_count = 1;
	carrier.contains_key = dxx_route::route_key_requirement::blue;
	carrier.position = snapshot.topology.segments[1].center;
	carrier.fleeing = fleeing;
	snapshot.state.start_segment = 0;
	snapshot.state.start_position = snapshot.topology.segments[0].center;
	snapshot.state.control_center_destroyed = true;
	return snapshot;
}

dxx_route::route_snapshot make_static_key_asymmetric_return_snapshot()
{
	auto snapshot = make_fleeing_carrier_snapshot(false);
	snapshot.state.objects[0].kind = dxx_route::route_object_kind::powerup;
	snapshot.state.objects[0].contains_count = 0;
	snapshot.state.objects[0].contains_key =
	    dxx_route::route_key_requirement::none;
	snapshot.state.objects[0].key = dxx_route::route_key_requirement::gold;
	snapshot.state.objects[0].segment = 1;
	snapshot.state.objects[0].position =
	    snapshot.topology.segments[1].center;
	snapshot.state.walls[1].locked = true;
	snapshot.state.segments[1].sides[0].flyable = true;
	snapshot.state.walls[2].key = dxx_route::route_key_requirement::gold;
	snapshot.state.walls[3].key = dxx_route::route_key_requirement::gold;
	snapshot.topology.walls.resize(5);
	snapshot.state.walls.resize(5);
	snapshot.topology.walls[4].segment = 0;
	snapshot.topology.walls[4].side = 2;
	snapshot.topology.walls[4].target =
	    snapshot.topology.segments[0].center;
	snapshot.topology.walls[4].target.value[0] += LEVEL_METADATA_FIX_SCALE;
	snapshot.topology.walls[4].shootable_trigger = true;
	snapshot.state.walls[4].kind = dxx_route::route_wall_kind::overlay;
	snapshot.state.walls[4].trigger = 0;
	snapshot.topology.segments[0].sides[2].wall = 4;
	snapshot.topology.segments[0].sides[2].child = -1;
	snapshot.topology.segments[0].sides[2].reverse_side = -1;
	snapshot.topology.segments[1].sides[0].opener_walls = { 4 };
	snapshot.topology.triggers.resize(1);
	snapshot.state.triggers.resize(1);
	snapshot.topology.triggers[0].raw_type = 7;
	snapshot.topology.triggers[0].actions = { dxx_route::route_trigger_kind::unlock_door };
	snapshot.topology.triggers[0].links.push_back({ 1, 0 });
	return snapshot;
}

level_metadata_scan_view make_view(test_level &level)
{
	level_metadata_scan_view view = {};
	view.user = &level;
	view.num_segments = 2;
	view.num_walls = 2;
	view.num_triggers = 1;
	view.start_segment = 0;
	view.navigator_radius = level.navigator_radius;
	view.initial_key_mask = level.key_mask;
	view.wall_type_blastable = 10;
	view.wall_type_door = 11;
	view.wall_type_illusion = 12;
	view.wall_type_open = 13;
	view.wall_type_closed = 14;
	view.wall_type_overlay = 15;
	view.wall_flag_door_locked = 1;
	view.wall_flag_door_opened = 4;
	view.wall_flag_buddy_proof = 8;
	view.wall_clip_hidden = 2;
	view.wall_key_none = 20;
	view.wall_key_blue = 21;
	view.wall_key_red = 22;
	view.wall_key_gold = 23;
	view.segment_special_control_center = 7;
	view.obj_type_robot = 80;
	view.obj_type_powerup = 90;
	view.obj_type_control_center = 91;
	view.obj_flag_should_be_dead = 1;
	view.powerup_key_blue = 100;
	view.powerup_key_red = 101;
	view.powerup_key_gold = 102;
	view.segment_child = segment_child;
	view.segment_is_explored = segment_explored;
	view.segment_special = segment_special;
	view.reverse_side = reverse_side;
	view.side_is_flyable = side_flyable;
	view.side_clearance_radius = side_clearance;
	view.side_is_hard_blocked = side_hard_blocked;
	view.side_is_control_center_link = side_control_center_link;
	view.side_has_exit_trigger = side_exit;
	view.wall_num = wall_num;
	view.wall_segment = wall_segment;
	view.wall_side = wall_side;
	view.wall_type = wall_type;
	view.wall_flags = wall_flags;
	view.wall_is_opening = wall_is_opening;
	view.wall_keys = wall_keys;
	view.wall_clip_flags = wall_clip_flags;
	view.wall_trigger = wall_trigger;
	view.trigger_type_open_door = 70;
	view.trigger_type_close_door = 71;
	view.trigger_type_toggle_door = 72;
	view.trigger_type_illusion_on = 73;
	view.trigger_type_lock_door = 74;
	view.trigger_type_open_wall = 75;
	view.trigger_type_close_wall = 76;
	view.trigger_type_illusory_wall = 77;
	view.trigger_flag_one_shot = 2;
	view.trigger_flag_disabled = 4;
	view.triggered_side_opener_count = opener_count;
	view.triggered_side_opener_wall_num = opener_wall;
	view.trigger_type = trigger_type;
	view.trigger_flags = trigger_flags;
	view.trigger_link_count = trigger_link_count;
	view.trigger_link_segment = trigger_link_segment;
	view.trigger_link_side = trigger_link_side;
	view.object_count = object_count;
	view.object_segment = object_segment;
	view.object_type = object_type;
	view.object_id = object_id;
	view.object_flags = object_flags;
	view.object_contains_type = object_contains_type;
	view.object_contains_id = object_contains_id;
	view.object_contains_count = object_contains_count;
	view.object_position = object_position;
	view.object_is_boss = object_is_boss;
	view.object_is_companion = object_is_companion;
	view.object_is_fleeing = object_is_fleeing;
	view.segment_center = segment_center;
	view.side_center = side_center;
	view.segment_vertex = segment_vertex;
	view.start_position = start_position;
	return view;
}

} // namespace

static void test_possible_firing_rooms()
{
	using namespace dxx_route;
	route_snapshot snapshot;
	snapshot.state.start_segment = 0;
	snapshot.state.segments.resize(4);
	snapshot.topology.segments.resize(4);
	auto face = [&](int room, int side, int child, route_key_requirement key) {
		auto &edge = snapshot.topology.segments[room].sides[side];
		edge.child = child;
		edge.reverse_side = 0;
		edge.wall = static_cast<int>(snapshot.state.walls.size());
		snapshot.topology.walls.emplace_back();
		snapshot.topology.walls.back().segment = room;
		snapshot.topology.walls.back().side = side;
		snapshot.state.walls.emplace_back();
		snapshot.state.walls.back().kind = route_wall_kind::door;
		snapshot.state.walls.back().key = key;
	};
	face(0, 0, 1, route_key_requirement::blue);
	face(1, 0, 0, route_key_requirement::blue);
	face(1, 1, 3, route_key_requirement::gold);
	face(3, 0, 1, route_key_requirement::gold);
	snapshot.topology.segments[3].sides[0].reverse_side = 1;
	snapshot.topology.segments[0].sides[1].child = 2;
	auto progress = initial_route_progress_state(snapshot, {});
	auto possible = [&] { return possible_firing_rooms(snapshot, progress, discover_route_targets(snapshot)); };
	assert(!possible()[1] && !possible()[3]);
	route_state_object carrier;
	carrier.kind = route_object_kind::robot;
	carrier.position.valid = true;
	carrier.segment = 1;
	carrier.contains_count = 1;
	carrier.contains_key = route_key_requirement::gold;
	snapshot.state.objects.push_back(carrier);
	route_query query;
	query.endpoint = route_endpoint_kind::end_of_level;
	snapshot.state.independent_objectives = true;
	snapshot.topology.segments[3].sides[1].child = -2;
	assert(exit_rooms_outside_key_graph(snapshot, query, {}));
	snapshot.topology.segments[2].sides[1].child = -2;
	assert(!exit_rooms_outside_key_graph(snapshot, query, {}));
	snapshot.topology.segments[2].sides[1].child = -1;
	query.progression.key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(!exit_rooms_outside_key_graph(snapshot, query, {}));
	query.progression.key_mask = 0;
	level_metadata_scan_view native{};
	native.wall_is_opening = [](void *, int wall) { return wall == 1 ? 1 : 0; };
	route_visibility_query live;
	live.native_recovery_view = &native;
	assert(!exit_rooms_outside_key_graph(snapshot, query, live));
	route_analysis_budget near_limit{};
	near_limit.work_limit = 3;
	route_visibility_query limited;
	limited.analysis_budget = &near_limit;
	assert(!exit_rooms_outside_key_graph(snapshot, query, limited));
	assert(!near_limit.work_used && !near_limit.exhausted);
	progress.key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(possible()[3]);
	progress.key_mask = 0;
	assert(!possible()[3]);
	// A side branch unlocks a door already visited, then a carrier unlocks the next.
	carrier.segment = 2;
	carrier.contains_key = route_key_requirement::blue;
	snapshot.state.objects.push_back(carrier);
	assert(possible()[3]);
	auto trial = [&](int allowed) { return possible_firing_rooms(snapshot, progress, discover_route_targets(snapshot), {}, allowed); };
	assert(!trial(LEVEL_METADATA_KEY_MASK_GOLD)[1]);
	assert(trial(LEVEL_METADATA_KEY_MASK_BLUE)[1] && !trial(LEVEL_METADATA_KEY_MASK_BLUE)[3]);
	progress.key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(trial(0)[1] && trial(LEVEL_METADATA_KEY_MASK_GOLD)[3]);
	progress.key_mask = 0;
	snapshot.state.objects.pop_back();
	progress.wall_opened[0] = 1;
	assert(possible()[3]);
	progress.wall_opened[0] = 0;
	snapshot.topology.triggers.resize(1);
	snapshot.topology.triggers[0].links.push_back({ 1, 0 });
	assert(possible()[3]);
	assert(trial(LEVEL_METADATA_KEY_MASK_GOLD)[3]);
	assert(!exit_rooms_outside_key_graph(snapshot, query, {}));
	snapshot.topology.triggers.clear();
	snapshot.state.segments[0].sides[0].control_center_link = true;
	assert(possible()[3]);
	snapshot.state.segments[0].sides[0].control_center_link = false;
	snapshot.state.walls[1].key = route_key_requirement::none;
	assert(possible()[3]);
	// A held key does not release a lock. An unlocked back face may still open the door.
	query.progression.key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	snapshot.state.walls[0].locked = true;
	assert(!exit_rooms_outside_key_graph(snapshot, query, {}));
	snapshot.state.walls[1].locked = true;
	assert(exit_rooms_outside_key_graph(snapshot, query, {}));
	assert(!exit_rooms_outside_key_graph(snapshot, query, live));
	auto unlocked = initial_route_progress_state(snapshot, query);
	unlocked.wall_locked[1] = 0;
	assert(possible_firing_rooms(snapshot, unlocked, discover_route_targets(snapshot))[3]);
	snapshot.topology.triggers.resize(1);
	snapshot.topology.triggers[0].links.push_back({ 1, 0 });
	assert(!exit_rooms_outside_key_graph(snapshot, query, {}));
	snapshot.topology.triggers.clear();
	snapshot.state.segments[1].sides[0].control_center_link = true;
	assert(!exit_rooms_outside_key_graph(snapshot, query, {}));
	snapshot.state.segments[1].sides[0].control_center_link = false;
	snapshot.state.walls[0].locked = snapshot.state.walls[1].locked = false;
	query.progression.key_mask = 0;
	snapshot.state.walls[0].key = route_key_requirement::none;
	snapshot.state.walls[0].kind = snapshot.state.walls[1].kind = route_wall_kind::closed;
	progress = initial_route_progress_state(snapshot, {});
	assert(!possible()[1]);
	snapshot.state.segments[1].sides[0].entry_rule = LEVEL_METADATA_ENTRY_KEYED;
	assert(possible()[1]);
	snapshot.state.segments[1].sides[0].entry_rule = LEVEL_METADATA_ENTRY_NORMAL;
	snapshot.state.segments[0].sides[0].flyable = true;
	assert(possible()[3]);
	snapshot.state.segments[0].sides[0].flyable = false;
	route_analysis_budget budget{};
	budget.work_limit = 4;
	route_visibility_query visibility;
	visibility.analysis_budget = &budget;
	const auto targets = discover_route_targets(snapshot);
	assert(!possible_firing_rooms(snapshot, progress, targets, visibility)[1]);
	assert(budget.work_used == 4 && !budget.exhausted);
	assert(possible_firing_rooms(snapshot, progress, targets, visibility).empty());
	assert(budget.exhausted);
	snapshot.state.walls[0].contact_destination = 3;
	assert(possible().empty());
	snapshot.state.walls[0].contact_destination = -1;
	snapshot.state.object_removal_openings.push_back({ 0, 0 });
	assert(possible().empty());
}

static void test_exit_through_contact_transport()
{
	using namespace dxx_route;
	route_snapshot snapshot;
	snapshot.topology.segments.resize(4);
	snapshot.state.segments.resize(4);
	for (int room = 0; room < 4; ++room)
		snapshot.topology.segments[room].center = { { room * 65536, 0, 0 }, true };
	const auto connect = [&](int from, int to) {
		auto &side = snapshot.topology.segments[from].sides[0];
		side.child = to;
		side.reverse_side = 0;
		side.center = snapshot.topology.segments[from].center;
		snapshot.state.segments[from].sides[0].flyable = true;
	};
	connect(0, 1);
	connect(1, 0);
	connect(2, 3);
	connect(3, 2);
	snapshot.state.start_segment = 0;
	snapshot.state.start_position = snapshot.topology.segments[0].center;
	snapshot.topology.segments[0].sides[0].wall = 0;
	snapshot.topology.walls.resize(1);
	snapshot.topology.walls[0].segment = snapshot.topology.walls[0].side = 0;
	snapshot.topology.walls[0].target = snapshot.state.start_position;
	snapshot.state.walls.resize(1);
	auto &source = snapshot.state.walls[0];
	source.kind = route_wall_kind::open;
	source.trigger = 0;
	snapshot.topology.triggers.resize(1);
	snapshot.topology.triggers[0].raw_type = 14;
	snapshot.state.triggers.resize(1);
	snapshot.state.segments[3].sides[1].exit_trigger = true;
	snapshot.topology.segments[3].sides[1].center = snapshot.topology.segments[3].center;
	route_query query;
	query.start = snapshot.state.start_position;
	query.endpoint = dxx_route::route_endpoint_kind::end_of_level;
	for (const int invalid : { -1, -2, 1, 4 }) {
		source.contact_destination = invalid;
		assert(plan_route(snapshot, query).status != route_plan_status::ok);
	}
	source.contact_destination = 2;
	const auto complete = plan_route(snapshot, query);
	assert(complete.status == route_plan_status::ok && complete.steps.size() == 3);
	assert(complete.steps[1].activation == route_activation_kind::enter_teleport);
	assert(complete.steps[1].segment == 0 && complete.steps[1].side == 0 && complete.steps[1].trigger == 0);
	assert(complete.steps[2].activation == route_activation_kind::enter_exit && complete.steps[2].segment == 3);
	// The native random choice must converge for every authored face.
	auto alternatives = snapshot;
	alternatives.state.independent_objectives = true;
	alternatives.state.walls[0].contact_destination = LEVEL_METADATA_ROUTE_MULTIPLE_LANDINGS;
	alternatives.topology.triggers[0].links = { { 2, 0 }, { 3, 0 } };
	route_analysis_budget budget{};
	budget.work_limit = 2000000;
	level_metadata_scan_view native{};
	native.route_recovery_collision_budget = [](void *, int) { return 1; };
	route_visibility_query visibility{};
	visibility.analysis_budget = &budget;
	visibility.native_recovery_view = &native;
	visibility.guided_route_nearby_interior = [](void *, int, const int *, int, guided_missile_route *) { return 0; };
	auto conditional = plan_route(alternatives, query, visibility);
	assert(conditional.status == route_plan_status::ok && conditional.steps.back().segment == 3);
	// A one-way trip must carry the ground key earned at the original start.
	auto keyed_transfer = alternatives;
	keyed_transfer.topology.walls.resize(2);
	keyed_transfer.state.walls.resize(2);
	keyed_transfer.topology.walls[1].segment = 3;
	keyed_transfer.topology.walls[1].side = 1;
	keyed_transfer.topology.segments[3].sides[1].wall = 1;
	keyed_transfer.state.walls[1].kind = route_wall_kind::door;
	keyed_transfer.state.walls[1].key = route_key_requirement::blue;
	route_state_object ground_key;
	ground_key.kind = route_object_kind::powerup;
	ground_key.key = route_key_requirement::blue;
	ground_key.segment = 0;
	ground_key.position = keyed_transfer.state.start_position;
	keyed_transfer.state.objects.push_back(ground_key);
	const auto earned = plan_route(keyed_transfer, query, visibility);
	assert(earned.status == route_plan_status::ok && earned.steps.size() == 4);
	assert(earned.steps[1].activation == route_activation_kind::pickup_key);
	assert(earned.steps[2].activation == route_activation_kind::enter_teleport);
	assert(earned.steps[3].activation == route_activation_kind::enter_exit);
	keyed_transfer.state.objects[0].should_be_dead = true;
	assert(plan_route(keyed_transfer, query, visibility).status != route_plan_status::ok);
	alternatives.topology.triggers[0].links[1].side = 6;
	assert(plan_route(alternatives, query, visibility).status != route_plan_status::ok);
	alternatives.topology.triggers[0].links[1].side = 0;
	alternatives.topology.segments[3].sides[0].child = -1;
	assert(plan_route(alternatives, query, visibility).status != route_plan_status::ok);
	snapshot.state.triggers[0].disabled = true;
	assert(plan_route(snapshot, query).status != route_plan_status::ok);
	snapshot.state.triggers[0].disabled = false;
	snapshot.topology.segments[0].sides[0].child = -1;
	assert(plan_route(snapshot, query).status != route_plan_status::ok);
}

static void test_locked_exit_prerequisites()
{
	auto snapshot = make_nested_trigger_snapshot();
	snapshot.state.control_center_destroyed = true;
	snapshot.state.segments[1].sides[1].exit_trigger = true;
	snapshot.state.walls[1].locked = true;
	dxx_route::route_query query;
	query.start = snapshot.state.start_position;
	query.endpoint = dxx_route::route_endpoint_kind::end_of_level;
	dxx_route::route_visibility_query visibility;
	visibility.wall_shootable = [](void *, int segment, const dxx_route::route_position &, int wall) -> int {
		return segment == 0 && wall == 0;
	};
	const auto opened = dxx_route::plan_route(snapshot, query, visibility);
	assert(opened.status == dxx_route::route_plan_status::ok);
	assert(opened.steps.size() == 3);
	assert(opened.steps[1].kind == dxx_route::route_semantic_step_kind::trigger);
	assert(opened.steps[1].trigger == 1);
	assert(opened.steps[2].kind == dxx_route::route_semantic_step_kind::exit);

	// An open passage can carry the remote opener, as in Countd2
	auto passage = snapshot;
	passage.topology.segments[0].sides[2].wall = -1;
	passage.topology.segments[0].sides[0].wall = 0;
	passage.topology.walls[0].side = 0;
	passage.topology.walls[0].shootable_trigger = false;
	passage.state.walls[0].kind = dxx_route::route_wall_kind::open;
	const auto crossed = dxx_route::plan_route(passage, query, visibility);
	assert(crossed.status == dxx_route::route_plan_status::ok);
	assert(crossed.steps.size() == 3);
	assert(crossed.steps[1].kind == dxx_route::route_semantic_step_kind::trigger);
	assert(crossed.steps[1].trigger == 1);
	assert(crossed.steps[2].kind == dxx_route::route_semantic_step_kind::exit);

	// The source room is reachable, but an inaccessible opener cannot certify exit
	auto isolated = snapshot;
	isolated.topology.segments[0].sides[0].child = -1;
	isolated.topology.segments[1].sides[0].child = -1;
	isolated.state.start_segment = 1;
	isolated.state.start_position = isolated.topology.segments[1].center;
	auto isolated_query = query;
	isolated_query.start = isolated.state.start_position;
	const auto inaccessible = dxx_route::plan_route(isolated, isolated_query, visibility);
	assert(inaccessible.status != dxx_route::route_plan_status::ok);

	// An ordinary keyed exit needs its key, not an unrelated opener
	snapshot.state.walls[1].locked = false;
	snapshot.state.walls[1].key = dxx_route::route_key_requirement::red;
	snapshot.topology.segments[1].sides[1].opener_walls.clear();
	dxx_route::route_state_object key;
	key.segment = 0;
	key.kind = dxx_route::route_object_kind::powerup;
	key.key = dxx_route::route_key_requirement::red;
	key.position = snapshot.state.start_position;
	snapshot.state.objects.push_back(key);
	const auto keyed = dxx_route::plan_route(snapshot, query, visibility);
	assert(keyed.status == dxx_route::route_plan_status::ok);
	assert(keyed.steps.size() == 3);
	assert(keyed.steps[1].kind == dxx_route::route_semantic_step_kind::key);
	assert(keyed.steps[1].key == dxx_route::route_key_requirement::red);
	assert(keyed.steps[2].kind == dxx_route::route_semantic_step_kind::exit);
}

static void test_finite_reactor_ammunition()
{
	using namespace dxx_route;
	route_snapshot snapshot;
	snapshot.topology.segments.resize(2);
	snapshot.state.segments.resize(2);
	for (int room = 0; room < 2; ++room)
		snapshot.topology.segments[room].center = { { room * 10 * 65536, 0, 0 }, true };
	snapshot.state.start_segment = 0;
	snapshot.state.start_position = snapshot.topology.segments[0].center;
	auto &exit = snapshot.state.segments[0].sides[0];
	exit.exit_trigger = exit.control_center_link = true;
	snapshot.topology.segments[0].sides[0].center = snapshot.state.start_position;
	snapshot.state.objects.resize(2);
	auto &core = snapshot.state.objects[0];
	core.kind = route_object_kind::control_center;
	core.segment = 1;
	core.position = snapshot.topology.segments[1].center;
	auto &pack = snapshot.state.objects[1];
	pack.kind = route_object_kind::powerup;
	pack.segment = 0;
	pack.position = snapshot.state.start_position;

	int rounds = 3;
	level_metadata_scan_view native{};
	native.user = &rounds;
	native.num_segments = 2;
	native.control_center_countdown_seconds = 30;
	native.route_recovery_collision_budget = [](void *, int) { return 1; };
	native.reactor_pack = [](void *user, int object, level_metadata_reactor_pack *out) {
		*out = { 1, *static_cast<int *>(user), 4, 0, "missiles" };
		return int(object == 1);
	};
	native.reactor_shot = [](void *, int owner, int room, int slot, level_metadata_reactor_shot *out) {
		*out = { 10, 30, {}, {} };
		return int(owner == 0 && room == 0 && slot == 1);
	};
	route_query query;
	query.start = snapshot.state.start_position;
	query.endpoint = route_endpoint_kind::end_of_level;
	auto plan = [&] {
		route_analysis_budget budget{};
		budget.work_limit = 2000000;
		route_visibility_query visibility{};
		visibility.analysis_budget = &budget;
		visibility.normal_player_speed = 50 * 65536;
		visibility.native_recovery_view = &native;
		return plan_route(snapshot, query, visibility);
	};

	// A reactor survives at zero shields
	assert(plan().status != route_plan_status::ok);
	rounds = 4;
	const auto result = plan();
	assert(result.status == route_plan_status::ok && result.steps.size() == 4);
	assert(result.steps[1].activation == route_activation_kind::pickup_powerup);
	assert(result.steps[2].activation == route_activation_kind::fire_reactor_missile);
	assert(result.steps[3].activation == route_activation_kind::enter_exit);
	pack.should_be_dead = true;
	assert(plan().status != route_plan_status::ok);
}

// A switch and two door shots can open a different entrance to the
// key room. The shot cell itself never admits the navigator.
static void test_paired_door_shots(dxx_route::route_snapshot snapshot, dxx_route::route_query query)
{
	using namespace dxx_route;
	constexpr int unit = LEVEL_METADATA_FIX_SCALE;
	query.navigator.radius = 2 * unit;
	snapshot.state.objects.resize(1);
	for (int wall : { 0, 1 })
		snapshot.state.walls[wall].key = route_key_requirement::none;
	snapshot.topology.segments.resize(5);
	snapshot.state.segments.resize(5);
	snapshot.topology.segments[3].center = { { 5 * unit, 0, 0 }, true };
	// An open door alone does not guarantee a full-radius transit.
	snapshot.topology.segments[3].transit_exit_masks.fill(0);
	// The second opening faces the back of a separate target door.
	// A zero-radius probe cannot bypass the lock.
	snapshot.topology.segments[4].center = { { 6 * unit, 0, 0 }, true };
	snapshot.topology.walls.resize(9);
	snapshot.state.walls.resize(9);
	auto face = [&](int id, int room, int side, int peer, int reverse, int x) {
		auto &s = snapshot.topology.segments[room].sides[side];
		s.wall = id;
		s.child = peer;
		s.reverse_side = reverse;
		s.center = { { x * unit, 0, 0 }, true };
		s.clearance_radius = 1;
		auto &w = snapshot.topology.walls[id];
		w.segment = room;
		w.side = side;
		w.target = s.center;
		snapshot.state.walls[id].kind = route_wall_kind::door;
	};
	face(4, 3, 0, 0, 2, 4);
	face(5, 0, 2, 3, 0, 4);
	face(6, 3, 2, 4, 1, 5);
	face(7, 4, 1, 3, 2, 5);
	face(8, 0, 3, -1, -1, -3);
	snapshot.state.walls[5].locked = true;
	snapshot.state.walls[6].hidden = true;
	snapshot.state.walls[8].kind = route_wall_kind::overlay;
	snapshot.state.walls[8].trigger = 0;
	snapshot.topology.walls[8].shootable_trigger = true;
	snapshot.topology.segments[3].sides[0].opener_walls = { 8 };
	snapshot.topology.triggers.resize(1);
	snapshot.state.triggers.resize(1);
	auto &trigger = snapshot.topology.triggers.front();
	trigger.actions = { route_trigger_kind::open_door };
	trigger.links.push_back({ 3, 0 });
	level_metadata_scan_view view{};
	view.paired_door_aim = [](void *, int room, const int *faces, int target, int *position) {
		if (room != 0 || target != 1 || faces[0] != 4 || faces[1] != 5 || faces[2] != 6 || faces[3] != 7)
			return 0;
		position[0] = LEVEL_METADATA_FIX_SCALE;
		return 1;
	};
	route_visibility_query visibility;
	visibility.native_recovery_view = &view;
	visibility.wall_shootable = [](void *, int room, const route_position &, int wall) { return int(room == 0 && wall == 8); };
	auto plan = [&]() { return plan_route(snapshot, query, visibility); };
	const auto result = plan();
	assert(result.status == route_plan_status::ok && result.steps.size() == 6);
	assert(result.steps[1].trigger == 0 && result.steps[2].wall == 6 && result.steps[3].wall == 1);
	for (int i : { 2, 3 }) {
		assert(result.steps[i].segment == 0 && result.steps[i].path.terminal_segment == 0);
		assert(result.steps[i].activation_position.valid && result.steps[i].activation_position.value[0] == unit);
	}
	assert(result.steps[4].key == route_key_requirement::gold);
	// A hidden door on the walk to the key can wait until the local
	// shot. Never leave an exposed target and then come back to it.
	{
		const auto saved = snapshot;
		snapshot.topology.segments.resize(6);
		snapshot.state.segments.resize(6);
		snapshot.topology.segments[5].center = { { 8 * unit, 0, 0 }, true };
		snapshot.topology.walls.resize(11);
		snapshot.state.walls.resize(11);
		face(0, 5, 0, 1, 0, 9);
		snapshot.topology.segments[1].sides[0].child = 5;
		face(9, 0, 0, 5, 1, 7);
		face(10, 5, 1, 0, 0, 7);
		for (int room : { 0, 5 })
			for (int side : { 0, 1 })
				snapshot.topology.segments[room].sides[side].clearance_radius = 4 * unit;
		snapshot.state.walls[9].hidden = snapshot.state.walls[10].hidden = true;
		const auto local = plan();
		assert(local.status == route_plan_status::ok && local.steps.size() == 7);
		assert(local.steps[1].trigger == 0 && local.steps[2].wall == 6 && local.steps[3].wall == 1);
		assert(local.steps[4].wall == 9 && local.steps[5].key == route_key_requirement::gold);
		snapshot = saved;
	}
	snapshot.state.walls[6].locked = true;
	assert(plan().status != route_plan_status::ok);
	snapshot.state.walls[6].locked = false;
	snapshot.state.triggers[0].disabled = true;
	assert(plan().status != route_plan_status::ok);
	// A one-shot trigger may be spent while its entrance stays open.
	snapshot.topology.segments[3].sides[0].opener_walls.clear();
	snapshot.topology.walls[8].shootable_trigger = false;
	assert(plan().status != route_plan_status::ok);
	for (int wall : { 4, 5 })
		snapshot.state.walls[wall].opened = true;
	const auto opened = plan();
	assert(opened.status == route_plan_status::ok && opened.steps.size() == 5);
	assert(opened.steps[1].wall == 6 && opened.steps[2].wall == 1);
	for (int wall : { 6, 7 })
		snapshot.state.walls[wall].opened = true;
	const auto exposed = plan();
	assert(exposed.status == route_plan_status::ok && exposed.steps.size() == 4);
	assert(exposed.steps[1].wall == 1 && exposed.steps[1].segment == 0);
	for (int wall : { 6, 7 })
		snapshot.state.walls[wall].opened = false;
	const auto closed = plan();
	assert(closed.status == route_plan_status::ok && closed.steps.size() == 5 && closed.steps[1].wall == 6);
	snapshot.topology.segments[4].sides[1].reverse_side = -1;
	assert(plan().status != route_plan_status::ok);
	snapshot.topology.segments[4].sides[1].reverse_side = 2;
	view.paired_door_aim = [](void *, int, const int *, int, int *) { return 0; };
	assert(plan().status != route_plan_status::ok);
}

static void test_blocked_destination()
{
	using namespace dxx_route;
	route_snapshot snapshot;
	snapshot.topology.segments.resize(2);
	snapshot.state.segments.resize(2);
	constexpr int unit = LEVEL_METADATA_FIX_SCALE;
	for (int i : { 0, 1 }) {
		auto &room = snapshot.topology.segments[i];
		room.center.valid = true;
		room.center.value[0] = i * 10 * unit;
		auto &opening = room.sides[0];
		opening.child = 1 - i;
		opening.reverse_side = 0;
		opening.clearance_radius = unit;
		room.transit_exit_masks[0] = 0;
		snapshot.state.segments[i].sides[0].flyable = true;
	}
	snapshot.state.start_segment = 0;
	snapshot.state.start_position = snapshot.topology.segments[0].center;
	snapshot.state.segments[0].explored = true;
	route_query query;
	query.start = snapshot.state.start_position;
	query.target_segment = 1;
	for (const auto goal : { route_endpoint_kind::segment, route_endpoint_kind::unexplored }) {
		query.endpoint = goal;
		query.navigator.radius = 2 * unit;
		assert(plan_route(snapshot, query).status != route_plan_status::ok);
		query.navigator.radius = unit;
		const auto small = plan_route(snapshot, query);
		assert(small.status == route_plan_status::ok && small.steps.back().segment == 1);
	}
}

static void test_door_firing_branch(dxx_route::route_snapshot snapshot, dxx_route::route_query query)
{
	using namespace dxx_route;
	constexpr int unit = LEVEL_METADATA_FIX_SCALE;
	query.navigator.radius = 2 * unit;
	snapshot.topology.segments.resize(4);
	snapshot.state.segments.resize(4);
	snapshot.topology.walls.resize(6);
	snapshot.state.walls.resize(6);
	auto &rooms = snapshot.topology.segments;
	query.endpoint = route_endpoint_kind::end_of_level;
	query.start = snapshot.state.start_position;
	snapshot.state.segments[2].sides[1].exit_trigger = true;
	rooms[2].sides[1].center = rooms[2].center;
	rooms[3].center = rooms[0].center;
	rooms[3].center.value[1] = 10 * unit;
	for (int w : { 0, 1 }) {
		snapshot.state.walls[w].hidden = true;
		snapshot.state.walls[w].key = route_key_requirement::none;
	}
	// A separate hidden door leads to a firing position. The opening
	// looking into the locked room is too narrow to enter either way.
	for (int w : { 4, 5 }) {
		const int room = w == 4 ? 0 : 3;
		auto &face = rooms[room].sides[2];
		face.child = 3 - room;
		face.reverse_side = 2;
		face.wall = w;
		face.center = rooms[room].center;
		snapshot.topology.walls[w].segment = room;
		snapshot.topology.walls[w].side = 2;
		snapshot.state.walls[w].kind = route_wall_kind::door;
		snapshot.state.walls[w].hidden = true;
		snapshot.state.walls[w].key = route_key_requirement::none;
	}
	for (int room : { 1, 3 }) {
		auto &face = rooms[room].sides[1];
		face.child = 4 - room;
		face.reverse_side = 1;
		face.clearance_radius = unit;
		rooms[room].transit_exit_masks[1] = 0;
		snapshot.state.segments[room].sides[1].flyable = true;
	}
	level_metadata_scan_view view{};
	route_visibility_query visibility;
	visibility.native_recovery_view = &view;
	visibility.wall_shootable = [](void *, int, const route_position &, int) { return 0; };
	auto plan = [&]() { return plan_route(snapshot, query, visibility); };
	assert(plan().status != route_plan_status::ok);
	view.slot_door_aim = [](void *, int room, const int *from, int door, int *aim) {
		assert(room == 3 && door == 1 && from[1] == 10 * LEVEL_METADATA_FIX_SCALE);
		aim[0] = 9 * LEVEL_METADATA_FIX_SCALE;
		return 1;
	};
	const auto route = plan();
	assert(route.status == route_plan_status::ok);
	const auto shot = std::find_if(route.steps.begin(), route.steps.end(), [](const auto &step) { return step.wall == 1; });
	assert(shot != route.steps.end() && shot != route.steps.begin() && (shot - 1)->wall == 4);
	assert(shot->path.terminal_segment == 3 && shot->aim_position.valid && shot->aim_position.value[0] == 9 * unit);
	assert(shot->label_position.valid && shot->label_position.value == shot->aim_position.value);
	snapshot.state.walls[4].locked = snapshot.state.walls[5].locked = true;
	assert(plan().status != route_plan_status::ok);
	snapshot.state.walls[4].locked = snapshot.state.walls[5].locked = false;
	snapshot.state.segments[3].sides[1].flyable = false;
	assert(plan().status != route_plan_status::ok);
	snapshot.state.segments[3].sides[1].flyable = true;
	view.slot_door_aim = [](void *, int, const int *, int, int *) { return 0; };
	assert(plan().status != route_plan_status::ok);
}

static void test_recessed_door(dxx_route::route_snapshot snapshot, dxx_route::route_query query)
{
	using namespace dxx_route;
	constexpr int unit = LEVEL_METADATA_FIX_SCALE;
	query.navigator.radius = 2 * unit;
	snapshot.topology.segments.resize(4);
	snapshot.state.segments.resize(4);
	auto &face = snapshot.topology.segments[0].sides[2];
	face.center = snapshot.state.start_position;
	face.center.value[0] = 3 * unit;
	face.child = 3;
	face.reverse_side = 0;
	snapshot.state.segments[0].sides[2].flyable = true;
	auto &recess = snapshot.topology.segments[3];
	recess.center = face.center;
	recess.sides[0].child = 0;
	recess.sides[0].reverse_side = 2;
	recess.sides[0].center = face.center;
	auto &screen = recess.sides[1];
	screen.center = face.center;
	screen.center.value[0] += unit;
	screen.wall = 4;
	snapshot.topology.walls.emplace_back();
	snapshot.topology.walls.back().segment = 3;
	snapshot.topology.walls.back().side = 1;
	snapshot.state.walls.emplace_back();
	snapshot.state.walls.back().kind = route_wall_kind::closed;

	int checks = 0;
	level_metadata_scan_view view{};
	view.user = &checks;
	view.recessed_door_aim = [](void *user, int room, int side, int grate, int wall, int *position, int *aim) {
		assert(room == 0 && side == 2 && grate == 4 && wall == 1);
		++*static_cast<int *>(user);
		position[0] = 2 * LEVEL_METADATA_FIX_SCALE;
		aim[0] = 10 * LEVEL_METADATA_FIX_SCALE;
		return 1;
	};
	route_visibility_query visibility;
	visibility.native_recovery_view = &view;
	visibility.wall_shootable = [](void *, int, const route_position &, int) { return 0; };
	auto plan = [&]() { return plan_route(snapshot, query, visibility); };
	const auto route = plan();
	assert(route.status == route_plan_status::ok && route.steps.size() == 5 && checks > 0);
	assert(route.steps[1].key == route_key_requirement::blue);
	const auto &step = route.steps[2];
	assert(step.wall == 1 && step.guided_shot.point_count == 0 && step.path.terminal_segment == 0);
	assert(step.path.terminal_position.valid && step.path.terminal_position.value[0] == 2 * unit);
	assert(step.aim_position.valid && step.aim_position.value[0] == 10 * unit);
	assert(route.steps[3].key == route_key_requirement::gold);

	checks = 0;
	screen.center.value[0] += unit;
	assert(plan().status != route_plan_status::ok && !checks);
	screen.center.value[0] -= unit;
	snapshot.state.segments[0].sides[2].flyable = false;
	assert(plan().status != route_plan_status::ok && !checks);
	snapshot.state.segments[0].sides[2].flyable = true;
	view.recessed_door_aim = [](void *, int, int, int, int, int *, int *) { return 0; };
	assert(plan().status != route_plan_status::ok);

	// A room deeper than one radius but shallower than the diameter
	// needs a tested approach through the entrance, not the outer pose.
	screen.center.value[0] += 2 * unit;
	snapshot.topology.walls.resize(7);
	snapshot.state.walls.resize(7);
	face.wall = 5;
	recess.sides[0].wall = 6;
	for (const int wall : { 5, 6 }) {
		snapshot.topology.walls[wall].segment = wall == 5 ? 0 : 3;
		snapshot.topology.walls[wall].side = wall == 5 ? 2 : 0;
		snapshot.state.walls[wall].kind = route_wall_kind::door;
	}
	snapshot.state.segments[0].sides[2].flyable = false;
	view.doorway_aim = [](void *user, const int *path, int count, int opened, int grate, int wall, int *position, int *aim) {
		assert(count == 2 && path[0] == 0 && path[1] == 3);
		assert(opened == -1 && grate == 4 && wall == 1);
		++*static_cast<int *>(user);
		position[0] = 4 * LEVEL_METADATA_FIX_SCALE - LEVEL_METADATA_FIX_SCALE / 32;
		aim[0] = 10 * LEVEL_METADATA_FIX_SCALE;
		return 1;
	};
	const auto through = plan();
	assert(through.status == route_plan_status::ok && through.steps.size() == 5 && checks > 0);
	assert(through.steps[2].wall == 1 && through.steps[2].path.terminal_segment == 3);
	assert(through.steps[2].path.terminal_position.value[0] == 4 * unit - unit / 32);
	assert(through.steps[2].aim_position.value[0] == 10 * unit);

	checks = 0;
	screen.center.value[0] += unit;
	assert(plan().status != route_plan_status::ok && !checks);
	screen.center.value[0] -= unit;
	snapshot.state.segments[0].sides[2].hard_blocked = true;
	assert(plan().status != route_plan_status::ok && !checks);
	snapshot.state.segments[0].sides[2].hard_blocked = false;
	view.doorway_aim = [](void *, const int *, int, int, int, int, int *, int *) { return 0; };
	assert(plan().status != route_plan_status::ok);
}

static void test_guided_back_door()
{
	using namespace dxx_route;
	auto snapshot = make_fleeing_carrier_snapshot(false);
	snapshot.state.segments[2].sides[1].exit_trigger = true;
	snapshot.topology.segments[2].sides[1].center = snapshot.topology.segments[2].center;
	auto &face = snapshot.state.walls[0];
	face.kind = route_wall_kind::other;
	face.type = 0;
	auto &door = snapshot.state.walls[1];
	door.locked = false;
	door.hidden = true;
	snapshot.topology.walls[1].target = snapshot.topology.segments[1].center;
	auto &entrance = snapshot.topology.segments[0].sides[0];
	entrance.clearance_radius = LEVEL_METADATA_FIX_SCALE;
	snapshot.state.objects.resize(2);
	auto &key = snapshot.state.objects[0];
	key.kind = route_object_kind::powerup;
	key.key = route_key_requirement::blue;
	key.contains_count = 0;
	key.contains_key = route_key_requirement::none;
	auto &pack = snapshot.state.objects[1];
	pack.kind = route_object_kind::powerup;
	pack.id = 40;
	pack.segment = 0;
	pack.position = snapshot.state.start_position;

	route_query query;
	query.start = snapshot.state.start_position;
	query.navigator.radius = LEVEL_METADATA_FIX_SCALE;
	route_visibility_query visibility;
	visibility.wall_shootable = [](void *, int, const route_position &, int) { return 0; };
	int launch = 0;
	visibility.user = &launch;
	visibility.guided_route_nearby_interior = [](void *user, int wall, const int *segments, int count, guided_missile_route *route) {
		assert(wall == 1 && count == 1 && segments[0] == 0);
		*route = {};
		route->wall = wall;
		route->launch.segment = *static_cast<int *>(user);
		route->point_count = 2;
		route->points[1].segment = 1;
		return 1;
	};
	auto plan = [&]() { return plan_route(snapshot, query, visibility); };
	const auto result = plan();
	assert(result.status == route_plan_status::ok);
	assert(result.steps.size() == 6);
	assert(result.steps[1].activation == route_activation_kind::pickup_powerup);
	assert(result.steps[2].wall == 1 && result.steps[2].guided_shot.point_count == 2);
	assert(result.steps[3].key == route_key_requirement::blue);
	assert(result.steps[3].path.segments == std::vector<int>({ 0, 1 }));
	// Returning after the pickup requires opening the hidden door again.
	assert(result.steps[4].wall == 1 && result.steps[4].guided_shot.point_count == 0);
	assert(result.steps[5].activation == route_activation_kind::enter_exit);

	pack.segment = 1;
	pack.position = snapshot.topology.segments[1].center;
	assert(plan().status != route_plan_status::ok);
	visibility.guided_rounds = 1;
	const auto held = plan();
	assert(held.status == route_plan_status::ok && held.steps.size() == 5);
	assert(held.steps[1].wall == 1 && held.steps[1].guided_shot.point_count == 2);
	launch = 1;
	assert(plan().status != route_plan_status::ok);
	launch = 0;
	door.locked = true;
	assert(plan().status != route_plan_status::ok);
	door.locked = false;
	face.type = 99;
	assert(plan().status != route_plan_status::ok);
	face.type = 0;
	--entrance.clearance_radius;
	assert(plan().status != route_plan_status::ok);
	++entrance.clearance_radius;
	query.navigator.blocked_entry_sides = { 1 };
	assert(plan().status != route_plan_status::ok);
	query.navigator.blocked_entry_sides.clear();
	query.navigator.companion = true;
	assert(plan().status != route_plan_status::ok);
}

static void test_route_metadata_json()
{
	using route_metadata::Format;
	using route_metadata::json;
	static level_metadata_state state{};
	assert(route_metadata::steps(nullptr, Format::Worker).empty());
	assert(route_metadata::notes(nullptr, json::array({ "texture" })) == json::array({ "texture" }));

	state.route_step_count = 7;
	auto &key = state.route_steps[0];
	key.kind = LEVEL_METADATA_ROUTE_KEY;
	key.key_index = 2;
	key.key_carrier_objnum = 7;
	key.label_pos_valid = 1;
	key.label_pos[0] = -32768;
	auto &pickup = state.route_steps[1];
	pickup.kind = LEVEL_METADATA_ROUTE_POWERUP;
	pickup.key_carrier_objnum = 8;
	auto &shot = state.route_steps[2];
	shot.kind = LEVEL_METADATA_ROUTE_TRIGGER;
	shot.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
	shot.requires_guided_missile = 1;
	shot.opened_link_count = 1;
	shot.opened_link_seg[0] = 4;
	shot.opened_link_wall[0] = -1;
	std::strcpy(shot.trigger_type_name, "close_door");
	state.landing_departure_count = 1;
	state.landing_departure_step[0] = 2;
	state.landing_departures[0] = { 5, 4, 3, 2, 1, 0 };
	auto &gate = state.route_steps[3];
	gate.kind = LEVEL_METADATA_ROUTE_TRIGGER;
	gate.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT;
	gate.key_carrier_objnum = 12;
	gate.trigger_num = 3;
	gate.requires_vulcan = 1;
	auto &reflect = state.route_steps[4];
	reflect.kind = LEVEL_METADATA_ROUTE_TRIGGER;
	reflect.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
	reflect.requires_phoenix = 1;
	auto &unresolved = state.route_steps[5];
	unresolved.kind = LEVEL_METADATA_ROUTE_TRIGGER;
	unresolved.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER;
	unresolved.key_carrier_objnum = 9;
	auto &reactor = state.route_steps[6];
	reactor.kind = LEVEL_METADATA_ROUTE_REACTOR;
	reactor.key_carrier_objnum = 70;

	const auto steps = route_metadata::steps(&state, Format::Worker);
	assert(steps.size() == 7);
	assert(steps[0]["key"] == "gold" && steps[0]["key_carrier_objnum"] == 7);
	assert(steps[0]["label_pos"]["x"] == -0.5);
	assert(steps[1]["pickup_objnum"] == 8 && !steps[1].contains("key_carrier_objnum"));
	assert(steps[2]["required_weapon"] == "guided_missile");
	assert(steps[2]["closes"][0]["seg"] == 4 && !steps[2]["closes"][0].contains("wall"));
	assert(!steps[2].contains("opens") && steps[2]["landing_departures"][0]["peer"] == 2);
	assert(steps[3]["required_weapon"] == "vulcan" && steps[3]["object"] == 12);
	assert(!steps[3].contains("key_carrier_objnum"));
	assert(steps[4]["required_weapon"] == "phoenix");
	assert(steps[5]["calculated"] == false && !steps[5].contains("key_carrier_objnum"));
	assert(!steps[6].contains("key_carrier_objnum"));

	const auto dump = route_metadata::steps(&state, Format::SecretAreaDump);
	assert(dump[1]["pickup_objnum"] == 8);
	assert(!dump[2].contains("required_weapon"));
	assert(dump[3]["key_carrier_objnum"] == 12 && !dump[3].contains("object"));
	assert(dump[6]["key_carrier_objnum"] == 70);

	std::strcpy(state.route_note, "route");
	std::strcpy(state.guidebot_placement_note, "placement");
	std::strcpy(state.guidebot_note, "placement");
	state.unnecessary_key_mask = LEVEL_METADATA_KEY_MASK_RED;
	assert(route_metadata::notes(&state, json::array({ "texture" })) ==
	       json::array({ "texture", "route", "red key not necessary", "placement" }));
}

int main()
{
	test_route_metadata_json();
	test_guided_back_door();
	test_possible_firing_rooms();
	test_finite_reactor_ammunition();
	test_locked_exit_prerequisites();
	test_exit_through_contact_transport();
	test_level level;
	auto view = make_view(level);
	dxx_route::route_snapshot first;
	dxx_route::route_snapshot repeated;
	std::string problem;

	if (!dxx_route::build_route_snapshot(view, first, &problem)) {
		fprintf(stderr, "initial route snapshot failed: %s\n", problem.c_str());
		return 1;
	}
	assert(problem.empty());
	assert(first.topology.segments.size() == 2);
	assert(first.topology.walls.size() == 2);
	assert(first.state.segments.size() == 2);
	assert(first.state.walls.size() == 2);
	assert(first.topology.triggers.size() == 1);
	assert(first.state.triggers.size() == 1);
	assert(first.state.objects.size() == 1);
	assert(first.topology.segments[0].sides[0].child == 1);
	assert(first.topology.segments[0].sides[0].reverse_side == 0);
	assert(first.topology.segments[0].sides[0].wall == 0);
	assert(first.topology.segments[0].sides[0].clearance_radius ==
	       level.side_clearance);
	assert(first.topology.segments[1].sides[0].center.value[2] == 202);
	assert(first.topology.walls[1].target.value[2] == 202);
	assert(first.topology.segments[1].center.value[0] == 100);
	assert(first.topology.segments[0].control_center);
	assert(first.topology.segments[1].vertices[7].value[2] == 1072);
	assert(first.state.start_position.value[2] == 9);
	assert(first.state.segments[0].sides[0].control_center_link);
	assert(first.state.segments[1].sides[0].hard_blocked);
	assert(first.state.segments[1].sides[0].exit_trigger);
	assert(first.state.walls[1].trigger == 0);
	assert(first.state.walls[0].kind ==
	       dxx_route::route_wall_kind::blastable);
	assert(first.state.walls[1].kind ==
	       dxx_route::route_wall_kind::door);
	assert(first.state.walls[1].key ==
	       dxx_route::route_key_requirement::blue);
	test_level zero_key_level = level;
	zero_key_level.wall_key[1] = 0;
	auto zero_key_view = make_view(zero_key_level);
	dxx_route::route_snapshot zero_key_snapshot;
	assert(dxx_route::build_route_snapshot(
	    zero_key_view, zero_key_snapshot, &problem));
	assert(zero_key_snapshot.state.walls[1].key ==
	       dxx_route::route_key_requirement::none);
	assert(first.state.walls[0].hidden);
	assert(!first.state.walls[0].locked);
	assert(first.topology.segments[1].sides[0].opener_walls[0] == 0);
	assert(first.topology.triggers[0].has_action(dxx_route::route_trigger_kind::open_door));
	assert(first.topology.triggers[0].links[0].segment == 1);
	// D1 runs illusion-on before illusion-off on the same linked surfaces
	// Qualified XL masters retain the physical trigger identity while their
	// opening is indexed on both faces of the child's target.
	auto master_view = view;
	master_view.num_triggers = 2;
	master_view.wall_trigger = [](void *, int wall) { return wall; };
	master_view.trigger_type = [](void *, int trigger) { return trigger == 0 ? 31 : 75; };
	master_view.trigger_flags = [](void *, int) { return 0; };
	master_view.trigger_link_count = [](void *, int trigger) { return trigger == 1 ? 1 : 0; };
	master_view.triggered_side_opener_count = [](void *, int, int) { return 0; };
	dxx_route::route_snapshot master_snapshot;
	assert(dxx_route::build_route_snapshot(master_view, master_snapshot, nullptr));
	const auto ordinary_hash = master_snapshot.topology.hash;
	assert(!master_snapshot.topology.triggers[0].has_action(dxx_route::route_trigger_kind::open_wall));
	master_view.master_opening_child = [](void *, int root) { return root == 0 ? 1 : -1; };
	assert(dxx_route::build_route_snapshot(master_view, master_snapshot, nullptr));
	assert(master_snapshot.topology.hash != ordinary_hash && master_snapshot.topology.triggers[0].raw_type == 31);
	assert(master_snapshot.topology.triggers[0].has_action(dxx_route::route_trigger_kind::open_wall));
	for (const auto &segment : master_snapshot.topology.segments)
		assert(segment.sides[0].opener_walls == std::vector<int>{ 0 });
	auto master_progress = dxx_route::initial_route_progress_state(master_snapshot, {});
	assert(dxx_route::route_progress_apply_trigger(master_snapshot, master_progress, 0));
	assert(dxx_route::route_progress_wall_kind(master_snapshot, master_progress, 0) == dxx_route::route_wall_kind::open);
	assert(dxx_route::route_progress_wall_kind(master_snapshot, master_progress, 1) == dxx_route::route_wall_kind::open);
	auto clock_view = master_view;
	clock_view.num_triggers = 3;
	clock_view.wall_trigger = [](void *, int wall) { return wall == 0 ? 0 : 2; };
	clock_view.trigger_type = [](void *, int trigger) { return trigger == 1 ? 75 : 31; };
	clock_view.wall_is_shootable_trigger = [](void *, int wall) { return wall == 0 ? 1 : 0; };
	clock_view.master_opening_child = nullptr;
	clock_view.timed_contact_opening_child = [](void *, int root, int *) { return root == 0 ? 1 : -1; };
	clock_view.transport_opening_child = [](void *, int root) { return root == 2 ? 1 : -1; };
	dxx_route::route_snapshot transport;
	assert(dxx_route::build_route_snapshot(clock_view, transport, nullptr));
	assert(!dxx_route::link_timed_contact_openings(clock_view, transport));
	auto without_panel = transport;
	without_panel.topology.walls[0].shootable_trigger = false;
	assert(!dxx_route::link_transport_openings(clock_view, without_panel));
	auto without_entrance = transport;
	without_entrance.state.walls[1].trigger = -1;
	assert(!dxx_route::link_transport_openings(clock_view, without_entrance));
	auto spent = transport;
	spent.state.triggers[1].disabled = true;
	assert(!dxx_route::link_transport_openings(clock_view, spent));
	auto running = clock_view;
	running.timed_contact_opening_child = [](void *, int root, int *pending) {
		if (pending) *pending = 1;
		return root == 0 ? 1 : -1;
	};
	auto waiting = transport;
	assert(!dxx_route::link_transport_openings(running, waiting));
	assert(dxx_route::link_transport_openings(clock_view, transport));
	assert(transport.topology.triggers[0].timed_contact_opening && !transport.topology.triggers[2].timed_contact_opening);
	for (const auto &segment : transport.topology.segments)
		assert((segment.sides[0].opener_walls == std::vector<int>{ 0, 1 }));
	auto interlock_view = master_view;
	interlock_view.num_triggers = interlock_view.num_walls = 3;
	interlock_view.wall_num = [](void *, int seg, int side) { return side == 0 ? seg : (seg == 0 && side == 1 ? 2 : -1); };
	interlock_view.wall_segment = [](void *, int wall) { return wall == 1 ? 1 : 0; };
	interlock_view.wall_side = [](void *, int wall) { return wall == 2 ? 1 : 0; };
	interlock_view.wall_keys = [](void *, int) { return 0; };
	interlock_view.wall_trigger = [](void *, int wall) { return 2 - wall; };
	interlock_view.trigger_type_unlock_door = 78;
	interlock_view.trigger_type = [](void *, int trigger) { return trigger == 0 ? 31 : (trigger == 1 ? 78 : 74); };
	interlock_view.trigger_link_count = [](void *, int trigger) { return trigger == 0 ? 2 : 1; };
	interlock_view.trigger_link_segment = [](void *, int trigger, int link) { return trigger == 0 ? link : (trigger == 1 ? 1 : 0); };
	dxx_route::route_snapshot interlock;
	assert(dxx_route::build_route_snapshot(interlock_view, interlock, nullptr));
	assert((interlock.topology.triggers[0].master_navigation_children == std::vector<int>{ 2, 1 }));
	assert(interlock.topology.segments[0].sides[0].opener_walls.empty());
	assert(interlock.topology.segments[1].sides[0].opener_walls == std::vector<int>{ 2 });
	auto interlock_progress = dxx_route::initial_route_progress_state(interlock, {});
	interlock_progress.wall_locked[0] = 0;
	interlock_progress.wall_locked[1] = 1;
	interlock.state.triggers[2].disabled = true;
	assert(!dxx_route::route_progress_apply_trigger(interlock, interlock_progress, 0));
	assert(!interlock_progress.wall_locked[0] && interlock_progress.wall_locked[1]);
	interlock.state.triggers[2].disabled = false;
	assert(dxx_route::route_progress_apply_trigger(interlock, interlock_progress, 0));
	assert(interlock_progress.wall_locked[0] && !interlock_progress.wall_locked[1]);
	auto compound_view = view;
	compound_view.trigger_action_types = [](void *, int, int types[16]) {
		types[0] = 77;
		types[1] = 76;
		return 2;
	};
	compound_view.trigger_type_illusion_on = 77;
	compound_view.trigger_type_illusion_off = 76;
	dxx_route::route_snapshot compound;
	assert(dxx_route::build_route_snapshot(compound_view, compound, &problem));
	auto compound_progress = dxx_route::initial_route_progress_state(compound, dxx_route::route_query{});
	assert(dxx_route::route_progress_apply_trigger(compound, compound_progress, 0));
	assert(dxx_route::route_progress_wall_kind(compound, compound_progress, 1) ==
	       dxx_route::route_wall_kind::open);
	assert(compound.topology.hash != first.topology.hash);
	assert(compound.topology.triggers[0].actions.size() == 2);
	assert(level_metadata_trigger_has_action(&compound_view, 0, 77));
	assert(level_metadata_trigger_has_action(&compound_view, 0, 76));
	assert(level_metadata_trigger_effect_type(&compound_view, 0) == 76);
	auto reversed_view = compound_view;
	reversed_view.trigger_action_types = [](void *, int, int types[16]) { types[0] = 76; types[1] = 77; return 2; };
	dxx_route::route_snapshot reversed;
	assert(dxx_route::build_route_snapshot(reversed_view, reversed, &problem));
	assert(reversed.topology.hash != compound.topology.hash);
	auto reversed_progress = dxx_route::initial_route_progress_state(reversed, dxx_route::route_query{});
	assert(dxx_route::route_progress_apply_trigger(reversed, reversed_progress, 0));
	assert(dxx_route::route_progress_wall_kind(reversed, reversed_progress, 1) == dxx_route::route_wall_kind::illusion);
	assert(!dxx_route::route_trigger_opens_path(reversed.topology.triggers[0]));
	assert(level_metadata_trigger_effect_type(&reversed_view, 0) == 77);
	auto terminal = compound;
	terminal.topology.triggers[0].actions = { dxx_route::route_trigger_kind::exit, dxx_route::route_trigger_kind::secret_exit, dxx_route::route_trigger_kind::illusion_off };
	assert(dxx_route::discover_route_targets(terminal).exits.size() == 1);
	assert(!dxx_route::route_trigger_opens_path(terminal.topology.triggers[0]));
	auto terminal_progress = dxx_route::initial_route_progress_state(terminal, dxx_route::route_query{});
	assert(dxx_route::route_progress_apply_trigger(terminal, terminal_progress, 0));
	assert(dxx_route::route_progress_wall_kind(terminal, terminal_progress, 1) == terminal.state.walls[1].kind);
	terminal.topology.triggers[0].actions = { dxx_route::route_trigger_kind::secret_exit };
	assert(dxx_route::discover_route_targets(terminal).exits.empty());
	auto toggle = first;
	toggle.topology.triggers[0].actions = { dxx_route::route_trigger_kind::toggle_door };
	auto toggle_progress = dxx_route::initial_route_progress_state(toggle, dxx_route::route_query{});
	for (int repeat = 0; repeat < 3; ++repeat) {
		assert(dxx_route::route_progress_apply_trigger(toggle, toggle_progress, 0));
		assert(dxx_route::route_progress_wall_opened(toggle, toggle_progress, 1));
		assert(dxx_route::route_progress_wall_kind(toggle, toggle_progress, 0) == dxx_route::route_wall_kind::open);
	}

	assert(first.state.objects[0].position.value[2] == 87);
	assert(first.state.objects[0].kind == dxx_route::route_object_kind::robot);
	assert(!first.state.objects[0].should_be_dead);
	assert(first.state.objects[0].boss);
	assert(first.state.objects[0].fleeing);
	dxx_route::route_query edge_query;
	edge_query.progression.key_mask = first.state.key_mask;
	auto blastable_edge = dxx_route::evaluate_route_edge(
	    first, edge_query, 0, 0);
	assert(blastable_edge.progress_cost ==
	       LEVEL_METADATA_ROUTE_EDGE_PASSABLE);
	assert(blastable_edge.action ==
	       dxx_route::route_required_action::destroy_blastable_wall);
	edge_query.navigator.radius = level.side_clearance + 1;
	auto narrow_edge = dxx_route::evaluate_route_edge(
	    first, edge_query, 0, 0);
	assert(narrow_edge.progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE);
	edge_query.navigator.radius = level.side_clearance;
	assert(dxx_route::evaluate_route_edge(first, edge_query, 0, 0)
	           .progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE);
	edge_query.navigator.companion = true;
	auto triggered_snapshot = first;
	triggered_snapshot.state.segments[1].sides[0].exit_trigger = false;
	triggered_snapshot.state.segments[0].sides[0].flyable = true;
	auto triggered_edge = dxx_route::evaluate_route_edge(
	    triggered_snapshot, edge_query, 1, 0);
	assert(triggered_edge.progress_cost ==
	       LEVEL_METADATA_ROUTE_EDGE_PROGRESS);
	assert(triggered_edge.blocker ==
	       dxx_route::route_edge_blocker::trigger);
	assert(triggered_edge.action ==
	       dxx_route::route_required_action::activate_trigger);
	auto edge_cases = first;
	edge_cases.state.segments[1].sides[0].exit_trigger = false;
	edge_cases.state.triggers[0].disabled = true;
	edge_cases.state.walls[1].hidden = true;
	edge_cases.state.walls[1].key = dxx_route::route_key_requirement::none;
	auto hidden_edge = dxx_route::evaluate_route_edge(
	    edge_cases, edge_query, 1, 0);
	assert(hidden_edge.progress_cost == LEVEL_METADATA_ROUTE_EDGE_PROGRESS);
	assert(hidden_edge.action ==
	       dxx_route::route_required_action::open_hidden_door);
	edge_cases.state.walls[1].hidden = false;
	edge_cases.state.segments[1].sides[0].hard_blocked = false;
	edge_cases.state.walls[1].key = dxx_route::route_key_requirement::blue;
	auto key_edge = dxx_route::evaluate_route_edge(
	    edge_cases, edge_query, 1, 0);
	assert(key_edge.progress_cost == LEVEL_METADATA_ROUTE_EDGE_PROGRESS);
	assert(key_edge.blocker == dxx_route::route_edge_blocker::missing_key);
	assert(key_edge.action == dxx_route::route_required_action::acquire_key);
	edge_cases.state.walls[1].kind =
	    dxx_route::route_wall_kind::illusion;
	edge_cases.state.walls[1].key =
	    dxx_route::route_key_requirement::none;
	assert(dxx_route::evaluate_route_edge(edge_cases, edge_query, 1, 0)
	           .progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE);
	edge_cases.state.segments[1].sides[0].flyable = true;
	assert(dxx_route::evaluate_route_edge(edge_cases, edge_query, 1, 0)
	           .progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE);
	edge_cases.state.segments[1].sides[0].flyable = false;
	edge_cases.state.walls[1].kind = dxx_route::route_wall_kind::door;
	edge_cases.state.walls[1].key = dxx_route::route_key_requirement::blue;
	edge_query.progression.key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(dxx_route::evaluate_route_edge(edge_cases, edge_query, 1, 0)
	           .progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE);
	edge_cases.state.walls[1].locked = true;
	assert(dxx_route::evaluate_route_edge(edge_cases, edge_query, 1, 0)
	           .blocker == dxx_route::route_edge_blocker::locked_door);
	edge_cases.state.walls[1].locked = false;
	edge_cases.state.segments[1].sides[0].hard_blocked = true;
	auto buddy_edge = dxx_route::evaluate_route_edge(
	    edge_cases, edge_query, 1, 0);
	assert(buddy_edge.blocker == dxx_route::route_edge_blocker::hard_blocked);
	assert(buddy_edge.action ==
	       dxx_route::route_required_action::wait_for_player);
	dxx_route::route_query planner_query;
	planner_query.start = first.state.start_position;
	planner_query.progression.key_mask = first.state.key_mask;
	auto destroyed_snapshot = first;
	destroyed_snapshot.state.control_center_destroyed = true;
	destroyed_snapshot.state.walls[1].key =
	    dxx_route::route_key_requirement::none;
	auto destroyed_query = planner_query;
	destroyed_query.endpoint = dxx_route::route_endpoint_kind::end_of_level;
	const auto destroyed_plan = dxx_route::plan_route(
	    destroyed_snapshot, destroyed_query);
	assert(destroyed_plan.status == dxx_route::route_plan_status::ok);
	assert(destroyed_plan.steps.size() == 2);
	assert(destroyed_plan.steps[1].kind ==
	       dxx_route::route_semantic_step_kind::exit);
	assert(destroyed_plan.steps[1].side == 0);
	assert(destroyed_plan.steps[1].activation_position.valid);
	assert(destroyed_plan.steps[1].aim_position.value ==
	       destroyed_snapshot.topology.segments[1].sides[0].center.value);
	assert(destroyed_plan.steps[1].activation_position.value !=
	       destroyed_plan.steps[1].aim_position.value);
	auto buddy_proof_boss_snapshot = first;
	buddy_proof_boss_snapshot.state.control_center_destroyed = false;
	buddy_proof_boss_snapshot.state.segments[0].sides[0].control_center_link =
	    false;
	buddy_proof_boss_snapshot.state.segments[1].sides[0].control_center_link =
	    false;
	buddy_proof_boss_snapshot.state.segments[1].sides[0].exit_trigger = false;
	buddy_proof_boss_snapshot.state.segments[0].sides[1].exit_trigger = true;
	buddy_proof_boss_snapshot.topology.segments[0].sides[1].center =
	    buddy_proof_boss_snapshot.topology.segments[0].center;
	for (auto &wall : buddy_proof_boss_snapshot.state.walls) {
		wall.kind = dxx_route::route_wall_kind::other;
		wall.buddy_proof = true;
		wall.trigger = -1;
	}
	const auto buddy_proof_boss_plan = dxx_route::plan_route(
	    buddy_proof_boss_snapshot, destroyed_query);
	assert(buddy_proof_boss_plan.status ==
	       dxx_route::route_plan_status::ok);
	assert(buddy_proof_boss_plan.steps.size() == 3);
	assert(buddy_proof_boss_plan.steps[1].kind ==
	       dxx_route::route_semantic_step_kind::boss);
	assert(buddy_proof_boss_plan.steps[1].path.terminal_segment == 0);
	assert(buddy_proof_boss_plan.note ==
	       "Guide-Bot waits at the buddy-proof wall outside the boss");
	auto trigger_opened_exit_snapshot = first;
	trigger_opened_exit_snapshot.state.segments[0].sides[0].flyable = true;
	trigger_opened_exit_snapshot.state.walls[1].key =
	    dxx_route::route_key_requirement::red;
	trigger_opened_exit_snapshot.state.objects[0].kind =
	    dxx_route::route_object_kind::control_center;
	trigger_opened_exit_snapshot.state.objects[0].boss = false;
	const auto trigger_opened_exit_plan = dxx_route::plan_route(
	    trigger_opened_exit_snapshot, destroyed_query);
	assert(trigger_opened_exit_plan.status ==
	       dxx_route::route_plan_status::ok);
	assert(trigger_opened_exit_plan.steps.size() == 3);
	assert(trigger_opened_exit_plan.steps[1].kind ==
	       dxx_route::route_semantic_step_kind::reactor);
	assert(trigger_opened_exit_plan.steps[2].kind ==
	       dxx_route::route_semantic_step_kind::exit);
	auto key_gated_exit_snapshot = trigger_opened_exit_snapshot;
	key_gated_exit_snapshot.topology.segments[1].sides[0].opener_walls.clear();
	dxx_route::route_state_object red_key;
	red_key.segment = 1;
	red_key.kind = dxx_route::route_object_kind::powerup;
	red_key.key = dxx_route::route_key_requirement::red;
	red_key.position = key_gated_exit_snapshot.topology.segments[1].center;
	key_gated_exit_snapshot.state.objects.push_back(red_key);

	// An isolated goal stays unreachable regardless of an unrelated pickup.
	{
		auto isolated = key_gated_exit_snapshot;
		for (auto &wall : isolated.state.walls)
			wall.key = dxx_route::route_key_requirement::none;
		for (auto &side : isolated.topology.segments[0].sides)
			side.child = -1;
		const auto with_pickup = dxx_route::plan_route(isolated, destroyed_query);
		isolated.state.objects.pop_back();
		const auto without_pickup = dxx_route::plan_route(isolated, destroyed_query);
		assert(with_pickup.status == dxx_route::route_plan_status::failed);
		assert(without_pickup.problem == "route target unreachable");
		assert(with_pickup.problem == without_pickup.problem);
	}
	const auto key_gated_exit_plan = dxx_route::plan_route(
	    key_gated_exit_snapshot, destroyed_query);
	assert(key_gated_exit_plan.status == dxx_route::route_plan_status::ok);
	assert(key_gated_exit_plan.required_key_mask ==
	       LEVEL_METADATA_KEY_MASK_RED);
	assert(key_gated_exit_plan.completing_key_mask_set ==
	       (1 << LEVEL_METADATA_KEY_MASK_RED));
	assert(key_gated_exit_plan.steps.size() == 4);
	assert(key_gated_exit_plan.steps[1].kind ==
	       dxx_route::route_semantic_step_kind::key);
	assert(key_gated_exit_plan.steps[1].key ==
	       dxx_route::route_key_requirement::red);
	assert(key_gated_exit_plan.steps[2].kind ==
	       dxx_route::route_semantic_step_kind::reactor);
	assert(key_gated_exit_plan.steps[3].kind ==
	       dxx_route::route_semantic_step_kind::exit);
	auto alternative_key_snapshot = destroyed_snapshot;
	alternative_key_snapshot.state.segments[1].sides[0].exit_trigger = false;
	alternative_key_snapshot.topology.segments[1].sides[2].child = -2;
	alternative_key_snapshot.topology.segments[1].sides[2].center =
	    alternative_key_snapshot.topology.segments[1].center;
	alternative_key_snapshot.state.walls[0].kind =
	    dxx_route::route_wall_kind::door;
	alternative_key_snapshot.state.walls[0].key =
	    dxx_route::route_key_requirement::blue;
	alternative_key_snapshot.state.walls[0].flags = 0;
	alternative_key_snapshot.state.walls[0].opened = false;
	alternative_key_snapshot.state.walls[0].hidden = false;
	alternative_key_snapshot.state.segments[0].sides[0].flyable = false;
	alternative_key_snapshot.state.segments[0].sides[0].control_center_link =
	    false;
	alternative_key_snapshot.state.segments[1].sides[0].control_center_link =
	    false;
	alternative_key_snapshot.topology.segments[1].sides[0].wall = 0;
	alternative_key_snapshot.topology.segments[0].sides[0].opener_walls.clear();
	alternative_key_snapshot.topology.segments[1].sides[0].opener_walls.clear();
	alternative_key_snapshot.topology.segments[0].sides[1] =
	    alternative_key_snapshot.topology.segments[0].sides[0];
	alternative_key_snapshot.topology.segments[0].sides[1].reverse_side = 1;
	alternative_key_snapshot.topology.segments[0].sides[1].wall = 2;
	alternative_key_snapshot.topology.segments[1].sides[1] =
	    alternative_key_snapshot.topology.segments[1].sides[0];
	alternative_key_snapshot.topology.segments[1].sides[1].reverse_side = 1;
	alternative_key_snapshot.topology.segments[1].sides[1].wall = 2;
	alternative_key_snapshot.topology.segments[0].sides[1].opener_walls.clear();
	alternative_key_snapshot.topology.segments[1].sides[1].opener_walls.clear();
	alternative_key_snapshot.state.segments[0].sides[1] =
	    alternative_key_snapshot.state.segments[0].sides[0];
	alternative_key_snapshot.state.segments[1].sides[1] =
	    alternative_key_snapshot.state.segments[1].sides[0];
	alternative_key_snapshot.topology.walls.push_back({});
	alternative_key_snapshot.topology.walls[2].segment = 0;
	alternative_key_snapshot.topology.walls[2].side = 1;
	alternative_key_snapshot.state.walls.push_back({});
	alternative_key_snapshot.state.walls[2].kind =
	    dxx_route::route_wall_kind::door;
	alternative_key_snapshot.state.walls[2].key =
	    dxx_route::route_key_requirement::red;
	dxx_route::route_state_object blue_key = red_key;
	blue_key.segment = 0;
	blue_key.key = dxx_route::route_key_requirement::blue;
	blue_key.position = alternative_key_snapshot.topology.segments[0].center;
	red_key.segment = 0;
	red_key.position = alternative_key_snapshot.topology.segments[0].center;
	alternative_key_snapshot.state.objects = { blue_key, red_key };
	const auto alternative_key_plan = dxx_route::plan_route(
	    alternative_key_snapshot, destroyed_query);
	assert(alternative_key_plan.status == dxx_route::route_plan_status::ok);
	assert(alternative_key_plan.required_key_mask == 0);
	assert(!(alternative_key_plan.completing_key_mask_set & 1));
	assert(alternative_key_plan.completing_key_mask_set &
	       (1 << LEVEL_METADATA_KEY_MASK_BLUE));
	assert(alternative_key_plan.completing_key_mask_set &
	       (1 << LEVEL_METADATA_KEY_MASK_RED));
	auto optional_key_snapshot = key_gated_exit_snapshot;
	optional_key_snapshot.state.walls.push_back({});
	optional_key_snapshot.state.walls.back().kind =
	    dxx_route::route_wall_kind::door;
	optional_key_snapshot.state.walls.back().key =
	    dxx_route::route_key_requirement::blue;
	blue_key.segment = 1;
	blue_key.position = optional_key_snapshot.topology.segments[1].center;
	optional_key_snapshot.state.objects.push_back(blue_key);
	const auto optional_key_plan = dxx_route::plan_route(
	    optional_key_snapshot, destroyed_query);
	assert(optional_key_plan.status == dxx_route::route_plan_status::ok);
	assert(optional_key_plan.required_key_mask ==
	       LEVEL_METADATA_KEY_MASK_RED);
	// A held key needs no ordering trial. With no source for the optional
	// key, keep the two door policies but skip equivalent pickup orders.
	auto check_key_trials = [&](const auto &snapshot, const auto &query) {
		dxx_route::reset_route_planner_work_summary();
		const auto plan = dxx_route::plan_route(snapshot, query);
		assert(plan.status == dxx_route::route_plan_status::ok);
		assert(plan.required_key_mask == LEVEL_METADATA_KEY_MASK_RED);
		assert(plan.completing_key_mask_set == (1 << LEVEL_METADATA_KEY_MASK_RED));
		assert(plan.steps.size() == key_gated_exit_plan.steps.size());
		assert(plan.steps[1].key == dxx_route::route_key_requirement::red);
		return dxx_route::get_route_planner_work_summary().search_calls;
	};
	dxx_route::set_route_planner_work_tracking(true);
	const auto red_trials = check_key_trials(key_gated_exit_snapshot, destroyed_query);
	assert(red_trials > 0);
	auto held_blue = destroyed_query;
	held_blue.progression.key_mask |= LEVEL_METADATA_KEY_MASK_BLUE;
	assert(check_key_trials(optional_key_snapshot, held_blue) == red_trials);
	auto missing_blue = optional_key_snapshot;
	missing_blue.state.objects.pop_back();
	assert(check_key_trials(missing_blue, destroyed_query) <= 2 * red_trials);
	dxx_route::set_route_planner_work_tracking(false);
	auto blast_query = planner_query;
	blast_query.endpoint = dxx_route::route_endpoint_kind::segment;
	blast_query.target_segment = 1;
	const auto blast_plan = dxx_route::plan_route(first, blast_query);
	assert(blast_plan.status == dxx_route::route_plan_status::ok);
	assert(blast_plan.steps.size() == 3);
	assert(blast_plan.steps[1].kind ==
	       dxx_route::route_semantic_step_kind::blastable_wall);
	assert(blast_plan.steps[1].activation ==
	       dxx_route::route_activation_kind::destroy_blastable_wall);
	assert(blast_plan.steps[1].segment == 0);
	assert(blast_plan.steps[1].side == 0);
	assert(blast_plan.steps[1].wall == 0);
	assert(blast_plan.steps[1].activation_position.value ==
	       first.topology.segments[0].center.value);
	assert(blast_plan.steps[1].aim_position.value ==
	       first.topology.walls[0].target.value);
	assert(blast_plan.steps[2].kind ==
	       dxx_route::route_semantic_step_kind::unexplored);
	auto blasted_progress = dxx_route::initial_route_progress_state(
	    first, blast_query);
	assert(dxx_route::route_progress_destroy_blastable_wall(
	    first, blasted_progress, 0));
	assert(blasted_progress.destroyed_blastable_walls[0]);
	assert(blasted_progress.destroyed_blastable_walls[1]);
	assert(dxx_route::evaluate_route_edge(
	           first, blast_query, blasted_progress, 0, 0)
	           .action == dxx_route::route_required_action::none);
	const auto pessimistic_search = dxx_route::search_routes(
	    first, planner_query, false);
	assert(pessimistic_search.problem.empty());
	const auto direct_path = dxx_route::build_route_path(
	    pessimistic_search, 1);
	assert(direct_path.reached);
	assert(direct_path.progress_weight == 0);
	assert(direct_path.segments.size() == 2);
	assert(direct_path.segments[0] == 0);
	assert(direct_path.segments[1] == 1);
	assert(direct_path.sides.size() == 1);
	assert(direct_path.sides[0] == 0);
	assert(!direct_path.has_obstruction);
	auto clearance_query = planner_query;
	clearance_query.navigator.radius = level.side_clearance + 1;
	auto uncertified_clearance_snapshot = first;
	uncertified_clearance_snapshot.topology.segments[1]
	    .transit_exit_masks[first.topology.segments[0].sides[0].reverse_side] = 0;
	const auto clearance_search = dxx_route::search_routes(
	    uncertified_clearance_snapshot, clearance_query, false);
	assert(!clearance_search.nodes[1].reachable);
	auto transit_snapshot = first;
	transit_snapshot.topology.segments.resize(4);
	transit_snapshot.state.segments.resize(4);
	for (int segment = 0; segment < 4; ++segment) {
		auto &topology_segment = transit_snapshot.topology.segments[segment];
		topology_segment.center.valid = true;
		topology_segment.center.value = { { segment * 100, 0, 0 } };
		topology_segment.transit_exit_masks.fill(0);
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			topology_segment.sides[side] = {};
			transit_snapshot.state.segments[segment].sides[side] = {};
		}
	}
	auto connect_transit = [&](int from, int side, int to, int reverse,
	                           int clearance) {
		auto &forward = transit_snapshot.topology.segments[from].sides[side];
		forward.child = to;
		forward.reverse_side = reverse;
		forward.clearance_radius = clearance;
		transit_snapshot.state.segments[from].sides[side].flyable = true;
	};
	connect_transit(0, 0, 1, 0, 1);
	connect_transit(1, 0, 0, 0, level.side_clearance);
	connect_transit(1, 1, 2, 0, level.side_clearance);
	connect_transit(2, 0, 1, 1, 1);
	connect_transit(1, 2, 3, 0, level.side_clearance);
	connect_transit(3, 0, 1, 2, 1);
	transit_snapshot.topology.segments[1].transit_exit_masks[0] = 1u << 1;
	auto transit_query = planner_query;
	transit_query.navigator.radius = level.navigator_radius;
	transit_query.start = transit_snapshot.topology.segments[0].center;
	const auto certified_transit = dxx_route::search_routes(
	    transit_snapshot, transit_query, false);
	assert(certified_transit.nodes[2].reachable);
	assert(!certified_transit.nodes[3].reachable);
	const auto certified_transit_path = dxx_route::build_route_path(
	    certified_transit, 2);
	assert((certified_transit_path.segments == std::vector<int>{ 0, 1, 2 }));
	transit_snapshot.topology.segments[1].transit_exit_masks[0] |= 1u << 2;
	const auto expanded_transit = dxx_route::search_routes(
	    transit_snapshot, transit_query, false);
	assert(expanded_transit.nodes[3].reachable);
	clearance_query.endpoint = dxx_route::route_endpoint_kind::segment;
	clearance_query.target_segment = 1;
	const auto clearance_fallback = dxx_route::plan_route(
	    first, clearance_query);
	assert(clearance_fallback.status == dxx_route::route_plan_status::ok);
	assert(clearance_fallback.steps.size() == 3);
	assert(clearance_fallback.steps[1].kind ==
	       dxx_route::route_semantic_step_kind::blastable_wall);
	auto obstructed_snapshot = first;
	obstructed_snapshot.state.walls[0].kind = dxx_route::route_wall_kind::door;
	obstructed_snapshot.state.walls[0].hidden = true;
	obstructed_snapshot.state.walls[0].key = dxx_route::route_key_requirement::none;
	obstructed_snapshot.topology.segments[0].sides[0].center.value[0] = 50;
	obstructed_snapshot.topology.walls[0].target =
	    obstructed_snapshot.topology.segments[0].sides[0].center;
	const auto optimistic_search = dxx_route::search_routes(
	    obstructed_snapshot, planner_query, true);
	const auto obstructed_path = dxx_route::build_route_path(
	    optimistic_search, 1);
	assert(obstructed_path.reached);
	assert(obstructed_path.progress_weight == 1);
	assert(obstructed_path.has_obstruction);
	assert(obstructed_path.first_obstruction.action ==
	       dxx_route::route_required_action::open_hidden_door);
	auto hidden_query = planner_query;
	hidden_query.endpoint = dxx_route::route_endpoint_kind::segment;
	hidden_query.target_segment = 1;
	const auto hidden_plan = dxx_route::plan_route(
	    obstructed_snapshot, hidden_query);
	assert(hidden_plan.status == dxx_route::route_plan_status::ok);
	assert(hidden_plan.steps.size() >= 2);
	const auto &hidden_step = hidden_plan.steps[1];
	assert(hidden_step.kind ==
	       dxx_route::route_semantic_step_kind::hidden_door);
	assert(hidden_step.activation_position.value ==
	       obstructed_snapshot.topology.segments[0].center.value);
	assert(hidden_step.aim_position.value ==
	       obstructed_snapshot.topology.walls[0].target.value);
	assert(hidden_step.activation_position.value !=
	       hidden_step.aim_position.value);
	auto progress = dxx_route::initial_route_progress_state(
	    obstructed_snapshot, planner_query);
	assert(dxx_route::route_progress_open_hidden_wall(
	    obstructed_snapshot, progress, 0));
	assert(progress.opened_hidden_walls[0]);
	assert(progress.opened_hidden_walls[1]);
	auto one_sided = obstructed_snapshot;
	const auto &front = one_sided.topology.walls[0];
	one_sided.topology.segments[front.segment].sides[front.side].reverse_side = -1;
	auto one_sided_progress = dxx_route::initial_route_progress_state(one_sided, planner_query);
	assert(!dxx_route::route_progress_open_hidden_wall(one_sided, one_sided_progress, -1));
	assert(!dxx_route::route_progress_destroy_blastable_wall(one_sided, one_sided_progress, -1));
	assert(dxx_route::route_progress_open_hidden_wall(one_sided, one_sided_progress, 0));
	assert(dxx_route::route_progress_destroy_blastable_wall(one_sided, one_sided_progress, 0));
	assert(one_sided_progress.opened_hidden_walls[0] && !one_sided_progress.opened_hidden_walls[1]);
	assert(one_sided_progress.destroyed_blastable_walls[0] && !one_sided_progress.destroyed_blastable_walls[1]);
	const auto opened_search = dxx_route::search_routes(
	    obstructed_snapshot, planner_query, progress, false);
	assert(opened_search.nodes[1].reachable);
	assert(dxx_route::route_progress_acquire_key(
	    progress, dxx_route::route_key_requirement::blue));
	assert((progress.key_mask & LEVEL_METADATA_KEY_MASK_BLUE) != 0);
	auto transition_snapshot = triggered_snapshot;
	transition_snapshot.topology.triggers[0].one_shot = false;
	auto transition_progress = dxx_route::initial_route_progress_state(
	    transition_snapshot, planner_query);
	transition_progress.wall_kinds[0] = dxx_route::route_wall_kind::open;
	transition_progress.wall_kinds[1] = dxx_route::route_wall_kind::open;
	transition_snapshot.topology.triggers[0].actions = { dxx_route::route_trigger_kind::close_wall };
	assert(dxx_route::route_progress_apply_trigger(
	    transition_snapshot, transition_progress, 0));
	assert(transition_progress.wall_kinds[0] ==
	       dxx_route::route_wall_kind::closed);
	assert(transition_progress.wall_kinds[1] ==
	       dxx_route::route_wall_kind::closed);
	transition_snapshot.topology.triggers[0].actions = { dxx_route::route_trigger_kind::open_wall };
	assert(dxx_route::route_progress_apply_trigger(
	    transition_snapshot, transition_progress, 0));
	assert(transition_progress.wall_kinds[0] ==
	       dxx_route::route_wall_kind::open);
	assert(transition_progress.wall_kinds[1] ==
	       dxx_route::route_wall_kind::open);
	transition_snapshot.topology.triggers[0].actions = { dxx_route::route_trigger_kind::illusion_on };
	assert(dxx_route::route_progress_apply_trigger(
	    transition_snapshot, transition_progress, 0));
	assert(transition_progress.wall_kinds[0] ==
	       dxx_route::route_wall_kind::illusion);
	assert(transition_progress.wall_kinds[1] ==
	       dxx_route::route_wall_kind::illusion);
	transition_snapshot.topology.triggers[0].actions = { dxx_route::route_trigger_kind::illusion_off };
	assert(dxx_route::route_progress_apply_trigger(
	    transition_snapshot, transition_progress, 0));
	assert(transition_progress.wall_kinds[0] ==
	       dxx_route::route_wall_kind::open);
	assert(transition_progress.wall_kinds[1] ==
	       dxx_route::route_wall_kind::open);
	transition_snapshot.topology.triggers[0].actions = { dxx_route::route_trigger_kind::lock_door };
	transition_progress.wall_locked[0] = 0;
	transition_progress.wall_locked[1] = 0;
	assert(dxx_route::route_progress_apply_trigger(
	    transition_snapshot, transition_progress, 0));
	assert(!transition_progress.wall_locked[0]);
	assert(transition_progress.wall_locked[1]);
	transition_progress.wall_locked[0] = 1;
	transition_snapshot.topology.triggers[0].actions = { dxx_route::route_trigger_kind::unlock_door };
	assert(dxx_route::route_progress_apply_trigger(
	    transition_snapshot, transition_progress, 0));
	assert(transition_progress.wall_locked[0]);
	assert(!transition_progress.wall_locked[1]);
	/* A one-sided unlock must not authorize travel back through the locked
	 * face, even though an opener for the shared portal has fired */
	auto directional_snapshot = transition_snapshot;
	for (int segment = 0; segment < 2; ++segment) {
		directional_snapshot.state.segments[segment].sides[0].flyable = false;
		directional_snapshot.state.segments[segment].sides[0].hard_blocked = false;
		directional_snapshot.state.segments[segment].sides[0].control_center_link = false;
		directional_snapshot.state.walls[segment].kind = dxx_route::route_wall_kind::door;
		directional_snapshot.state.walls[segment].key = dxx_route::route_key_requirement::none;
		directional_snapshot.state.walls[segment].hidden = false;
		directional_snapshot.state.walls[segment].locked = true;
		directional_snapshot.state.walls[segment].opened = false;
	}
	auto directional_progress = dxx_route::initial_route_progress_state(
	    directional_snapshot, planner_query);
	assert(dxx_route::route_progress_apply_trigger(
	    directional_snapshot, directional_progress, 0));
	for (const bool authoritative : { false, true }) {
		directional_progress.wall_state_authoritative = authoritative;
		assert(dxx_route::evaluate_route_edge(
		           directional_snapshot, planner_query, directional_progress, 1, 0)
		           .progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE);
		assert(dxx_route::evaluate_route_edge(
		           directional_snapshot, planner_query, directional_progress, 0, 0)
		           .blocker == dxx_route::route_edge_blocker::locked_door);
	}
	auto rearm_snapshot = transition_snapshot;
	rearm_snapshot.topology.triggers.resize(2);
	rearm_snapshot.state.triggers.resize(2);
	rearm_snapshot.topology.triggers[0].actions = { dxx_route::route_trigger_kind::open_wall };
	rearm_snapshot.topology.triggers[0].one_shot = false;
	rearm_snapshot.topology.triggers[1].actions = { dxx_route::route_trigger_kind::close_wall };
	rearm_snapshot.topology.triggers[1].links =
	    rearm_snapshot.topology.triggers[0].links;
	/* This is specifically the reveal cycle: the wall restored by the close
	 * transition is itself a shootable trigger surface. */
	rearm_snapshot.topology.walls[0].shootable_trigger = true;
	auto rearm_progress = dxx_route::initial_route_progress_state(
	    rearm_snapshot, planner_query);
	rearm_progress.wall_kinds[0] = dxx_route::route_wall_kind::closed;
	rearm_progress.wall_kinds[1] = dxx_route::route_wall_kind::closed;
	assert(dxx_route::route_progress_apply_trigger(
	    rearm_snapshot, rearm_progress, 0));
	assert(rearm_progress.fired_triggers[0]);
	assert(dxx_route::route_progress_apply_trigger(
	    rearm_snapshot, rearm_progress, 1));
	assert(!rearm_progress.fired_triggers[0]);
	assert(rearm_progress.fired_triggers[1]);
	assert(dxx_route::route_progress_apply_trigger(
	    rearm_snapshot, rearm_progress, 0));
	assert(rearm_progress.fired_triggers[0]);
	assert(!rearm_progress.fired_triggers[1]);
	auto one_shot_progress = dxx_route::initial_route_progress_state(
	    transition_snapshot, planner_query);
	transition_snapshot.topology.triggers[0].one_shot = true;
	assert(dxx_route::route_progress_apply_trigger(
	    transition_snapshot, one_shot_progress, 0));
	assert(!dxx_route::route_progress_apply_trigger(
	    transition_snapshot, one_shot_progress, 0));
	auto trigger_progress = dxx_route::initial_route_progress_state(
	    triggered_snapshot, planner_query);
	assert(dxx_route::route_progress_apply_trigger(
	    triggered_snapshot, trigger_progress, 0));
	assert(dxx_route::evaluate_route_edge(
	           triggered_snapshot, planner_query, trigger_progress, 1, 0)
	           .progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE);
	trigger_progress.fired_triggers[0] = 0;
	trigger_progress.wall_opened[1] = 0;
	trigger_progress.avoided_triggers[0] = 1;
	assert(dxx_route::evaluate_route_edge(
	           triggered_snapshot, planner_query, trigger_progress, 1, 0)
	           .progress_cost == LEVEL_METADATA_ROUTE_EDGE_BLOCKED);
	auto source_progress = dxx_route::initial_route_progress_state(
	    triggered_snapshot, planner_query);
	const auto trigger_sources = dxx_route::discover_trigger_sources(
	    triggered_snapshot, source_progress, 1, 0);
	assert(trigger_sources.size() == 1);
	assert(trigger_sources[0].target_segment == 1);
	assert(trigger_sources[0].target_side == 0);
	assert(trigger_sources[0].target_wall == 1);
	assert(trigger_sources[0].source_wall == 0);
	assert(trigger_sources[0].source_segment == 0);
	assert(trigger_sources[0].source_side == 0);
	assert(trigger_sources[0].trigger == 0);
	assert(trigger_sources[0].trigger_actions[0] ==
	       dxx_route::route_trigger_kind::open_door);
	assert(trigger_sources[0].source_position.valid);
	assert(trigger_sources[0].source_position.value[0] == 0);
	assert(trigger_sources[0].source_position.value[1] == 1);
	assert(trigger_sources[0].source_position.value[2] == 2);
	const auto direct_firing = dxx_route::select_trigger_firing_path(
	    triggered_snapshot, planner_query, source_progress, trigger_sources);
	assert(direct_firing.found);
	assert(direct_firing.source.source_wall == 0);
	assert(direct_firing.source.trigger == 0);
	assert(direct_firing.terminal_segment == 0);
	assert(direct_firing.terminal_position.value ==
	       trigger_sources[0].source_position.value);
	assert(direct_firing.path.reached);
	assert(direct_firing.path.segments.size() == 1);
	auto trigger_tie_snapshot = triggered_snapshot;
	trigger_tie_snapshot.topology.triggers.resize(2);
	trigger_tie_snapshot.state.triggers.resize(2);
	auto trigger_tie_progress = dxx_route::initial_route_progress_state(
	    trigger_tie_snapshot, planner_query);
	auto higher_trigger_source = trigger_sources[0];
	higher_trigger_source.trigger = 1;
	std::vector<dxx_route::route_trigger_source> trigger_tie_sources = {
		higher_trigger_source,
		trigger_sources[0],
	};
	const auto stable_trigger_firing =
	    dxx_route::select_trigger_firing_path(
	        trigger_tie_snapshot, planner_query, trigger_tie_progress,
	        trigger_tie_sources);
	assert(stable_trigger_firing.found);
	assert(stable_trigger_firing.source.trigger == 0);
	std::reverse(trigger_tie_sources.begin(), trigger_tie_sources.end());
	assert(dxx_route::select_trigger_firing_path(
	           trigger_tie_snapshot, planner_query, trigger_tie_progress,
	           trigger_tie_sources)
	           .source.trigger == 0);
	const auto direct_dependency = dxx_route::resolve_trigger_dependency(
	    triggered_snapshot, planner_query, source_progress, 1, 0);
	assert(direct_dependency.attempted);
	assert(direct_dependency.resolved);
	assert(direct_dependency.problem.empty());
	assert(direct_dependency.steps.size() == 1);
	assert(direct_dependency.progress.fired_triggers[0]);
	const auto &direct_trigger_step = direct_dependency.steps[0];
	assert(direct_trigger_step.kind ==
	       dxx_route::route_semantic_step_kind::trigger);
	assert(direct_trigger_step.trigger == 0);
	assert(direct_trigger_step.wall == 0);
	assert(direct_trigger_step.segment == 0);
	assert(direct_trigger_step.side == 0);
	assert(direct_trigger_step.activation ==
	       dxx_route::route_activation_kind::pass_through_trigger);
	assert(direct_trigger_step.activation_position.value ==
	       trigger_sources[0].source_position.value);
	assert(direct_trigger_step.aim_position.value ==
	       triggered_snapshot.topology.walls[0].target.value);
	assert(direct_trigger_step.opened_links.size() == 1);
	assert(direct_trigger_step.opened_links[0].segment == 1);
	assert(direct_trigger_step.opened_links[0].side == 0);
	assert(direct_trigger_step.opened_links[0].wall == 1);
	assert(direct_trigger_step.path.reached);
	assert(direct_trigger_step.path.segments.size() == 1);
	assert(direct_trigger_step.path.segments[0] == 0);
	auto fly_through_snapshot = triggered_snapshot;
	fly_through_snapshot.state.walls[0].kind =
	    dxx_route::route_wall_kind::open;
	fly_through_snapshot.topology.walls[0].shootable_trigger = false;
	fly_through_snapshot.topology.triggers[0].one_shot = true;
	fly_through_snapshot.topology.segments[1].center =
	    fly_through_snapshot.topology.segments[0].center;
	fly_through_snapshot.topology.walls[0].target =
	    fly_through_snapshot.topology.segments[0].center;
	fly_through_snapshot.topology.segments[0].vertices[7].value = { 0, 0, 0 };
	fly_through_snapshot.topology.segments[0].vertices[6].value = { 0, 100, 0 };
	fly_through_snapshot.topology.segments[0].vertices[2].value = { 0, 200, 0 };
	fly_through_snapshot.topology.segments[0].vertices[3].value = { 0, 0, 100 };
	const auto fly_through_progress = dxx_route::initial_route_progress_state(
	    fly_through_snapshot, planner_query);
	const auto fly_through_sources = dxx_route::discover_trigger_sources(
	    fly_through_snapshot, fly_through_progress, 1, 0);
	assert(fly_through_sources.size() == 1);
	assert(fly_through_sources[0].source_position.value ==
	       fly_through_snapshot.topology.segments[0].center.value);
	const auto fly_through_dependency = dxx_route::resolve_trigger_dependency(
	    fly_through_snapshot, planner_query, fly_through_progress, 1, 0);
	assert(fly_through_dependency.resolved);
	assert(fly_through_dependency.steps.size() == 1);
	const auto &fly_through_step = fly_through_dependency.steps[0];
	assert(fly_through_step.activation ==
	       dxx_route::route_activation_kind::fly_through_trigger);
	assert(fly_through_step.activation_position.value ==
	       fly_through_snapshot.topology.segments[0].center.value);
	assert(fly_through_step.activation_position.value !=
	       fly_through_step.aim_position.value);
	assert(fly_through_step.aim_position.value[0] >
	       fly_through_step.activation_position.value[0]);
	/* A fly-through trigger behind a blastable wall needs an explicit prerequisite */
	auto blast_trigger_snapshot = fly_through_snapshot;
	blast_trigger_snapshot.topology.segments.resize(3);
	blast_trigger_snapshot.state.segments.resize(3);
	blast_trigger_snapshot.topology.walls.resize(4);
	blast_trigger_snapshot.state.walls.resize(4);
	auto &approach = blast_trigger_snapshot.topology.segments[2];
	approach.center.valid = true;
	approach.center.value = { -1000, 0, 0 };
	approach.sides[0].child = 0;
	approach.sides[0].reverse_side = 1;
	approach.sides[0].wall = 2;
	auto &return_side = blast_trigger_snapshot.topology.segments[0].sides[1];
	return_side.child = 2;
	return_side.reverse_side = 0;
	return_side.wall = 3;
	for (int wall = 2; wall < 4; ++wall) {
		blast_trigger_snapshot.state.walls[wall].kind = dxx_route::route_wall_kind::blastable;
		blast_trigger_snapshot.topology.walls[wall].segment = wall == 2 ? 2 : 0;
		blast_trigger_snapshot.topology.walls[wall].side = wall == 2 ? 0 : 1;
		blast_trigger_snapshot.topology.walls[wall].target = approach.center;
	}
	blast_trigger_snapshot.state.start_segment = 2;
	blast_trigger_snapshot.state.start_position = approach.center;
	auto blast_trigger_query = planner_query;
	blast_trigger_query.start = approach.center;
	const auto blast_trigger_dependency = dxx_route::resolve_trigger_dependency(
	    blast_trigger_snapshot, blast_trigger_query,
	    dxx_route::initial_route_progress_state(blast_trigger_snapshot, blast_trigger_query), 1, 0);
	assert(blast_trigger_dependency.resolved);
	assert(blast_trigger_dependency.steps.size() == 2);
	assert(blast_trigger_dependency.steps[0].activation ==
	       dxx_route::route_activation_kind::destroy_blastable_wall);
	assert(blast_trigger_dependency.steps[0].wall == 2);
	assert(blast_trigger_dependency.steps[1].activation ==
	       dxx_route::route_activation_kind::fly_through_trigger);
	assert(blast_trigger_dependency.progress.destroyed_blastable_walls[2]);
	assert(blast_trigger_dependency.progress.destroyed_blastable_walls[3]);
	auto closed_source_snapshot = triggered_snapshot;
	closed_source_snapshot.state.segments[0].sides[0].flyable = false;
	closed_source_snapshot.state.walls[0].kind =
	    dxx_route::route_wall_kind::closed;
	closed_source_snapshot.topology.walls[0].shootable_trigger = false;
	closed_source_snapshot.topology.walls.resize(3);
	closed_source_snapshot.state.walls.resize(3);
	closed_source_snapshot.topology.triggers.resize(2);
	closed_source_snapshot.state.triggers.resize(2);
	closed_source_snapshot.topology.walls[2].segment = 0;
	closed_source_snapshot.topology.walls[2].side = 2;
	closed_source_snapshot.topology.walls[2].target =
	    closed_source_snapshot.topology.segments[0].center;
	closed_source_snapshot.topology.walls[2].shootable_trigger = true;
	closed_source_snapshot.topology.segments[0].sides[2].wall = 2;
	closed_source_snapshot.state.walls[2].kind =
	    dxx_route::route_wall_kind::overlay;
	closed_source_snapshot.state.walls[2].trigger = 1;
	closed_source_snapshot.topology.triggers[1].actions = { dxx_route::route_trigger_kind::open_wall };
	closed_source_snapshot.topology.triggers[1].links.push_back({ 0, 0 });
	const auto closed_source_dependency =
	    dxx_route::resolve_trigger_dependency(
	        closed_source_snapshot, planner_query,
	        dxx_route::initial_route_progress_state(
	            closed_source_snapshot, planner_query),
	        1, 0);
	assert(closed_source_dependency.resolved);
	assert(closed_source_dependency.steps.size() == 2);
	assert(closed_source_dependency.steps[0].trigger == 1);
	assert(closed_source_dependency.steps[0].activation ==
	       dxx_route::route_activation_kind::shoot_switch);
	assert(closed_source_dependency.steps[1].trigger == 0);
	assert(closed_source_dependency.steps[1].activation ==
	       dxx_route::route_activation_kind::fly_through_trigger);
	// A trigger on a locked door requires its unlock switch before crossing
	auto locked_source_snapshot = closed_source_snapshot;
	locked_source_snapshot.state.walls[0].kind = dxx_route::route_wall_kind::door;
	locked_source_snapshot.state.walls[0].locked = true;
	locked_source_snapshot.state.walls[0].opened = false;
	locked_source_snapshot.topology.triggers[1].actions = { dxx_route::route_trigger_kind::unlock_door };
	const auto locked_source_dependency = dxx_route::resolve_trigger_dependency(
	    locked_source_snapshot, planner_query,
	    dxx_route::initial_route_progress_state(locked_source_snapshot, planner_query), 1, 0);
	assert(locked_source_dependency.resolved);
	assert(locked_source_dependency.steps.size() == 2);
	assert(locked_source_dependency.steps[0].trigger == 1);
	assert(locked_source_dependency.steps[0].activation == dxx_route::route_activation_kind::shoot_switch);
	assert(locked_source_dependency.steps[1].trigger == 0);
	assert(locked_source_dependency.steps[1].activation == dxx_route::route_activation_kind::pass_through_trigger);
	assert(!locked_source_dependency.progress.wall_locked[0]);
	// A pass-through source on a keyed door needs the key, even from its source room
	auto keyed_source_snapshot = locked_source_snapshot;
	keyed_source_snapshot.state.walls[0].locked = false;
	keyed_source_snapshot.state.walls[0].key = dxx_route::route_key_requirement::gold;
	dxx_route::route_state_object source_key;
	source_key.segment = 0;
	source_key.kind = dxx_route::route_object_kind::powerup;
	source_key.key = dxx_route::route_key_requirement::gold;
	source_key.position = keyed_source_snapshot.topology.segments[0].center;
	keyed_source_snapshot.state.objects.push_back(source_key);
	const auto keyed_source_dependency = dxx_route::resolve_trigger_dependency(
	    keyed_source_snapshot, planner_query,
	    dxx_route::initial_route_progress_state(keyed_source_snapshot, planner_query), 1, 0);
	assert(keyed_source_dependency.resolved);
	assert(keyed_source_dependency.steps.size() == 2);
	assert(keyed_source_dependency.steps[0].kind == dxx_route::route_semantic_step_kind::key);
	assert(keyed_source_dependency.steps[1].trigger == 0);
	assert(keyed_source_dependency.progress.key_mask & LEVEL_METADATA_KEY_MASK_GOLD);
	keyed_source_snapshot.state.objects.pop_back();
	const auto missing_source_key = dxx_route::resolve_trigger_dependency(
	    keyed_source_snapshot, planner_query,
	    dxx_route::initial_route_progress_state(keyed_source_snapshot, planner_query), 1, 0);
	assert(!missing_source_key.resolved);
	// Opening a locked door also permits crossing without clearing its lock
	locked_source_snapshot.topology.triggers[1].actions = { dxx_route::route_trigger_kind::open_door };
	const auto opened_source_dependency = dxx_route::resolve_trigger_dependency(
	    locked_source_snapshot, planner_query,
	    dxx_route::initial_route_progress_state(locked_source_snapshot, planner_query), 1, 0);
	assert(opened_source_dependency.resolved);
	assert(opened_source_dependency.steps.size() == 2);
	assert(opened_source_dependency.steps[0].trigger == 1);
	assert(opened_source_dependency.steps[1].trigger == 0);
	assert(opened_source_dependency.progress.wall_locked[0]);
	assert(opened_source_dependency.progress.wall_opened[0]);
	// Graph searches count toward the work budget even without fresh visibility rays
	dxx_route::route_analysis_budget source_budget;
	source_budget.work_limit = locked_source_snapshot.topology.segments.size() - 1;
	dxx_route::route_visibility_query source_visibility;
	source_visibility.analysis_budget = &source_budget;
	const auto bounded_progress = dxx_route::initial_route_progress_state(locked_source_snapshot, planner_query);
	const auto bounded_source = dxx_route::select_trigger_firing_path(
	    locked_source_snapshot, planner_query, bounded_progress,
	    dxx_route::discover_trigger_sources(locked_source_snapshot, bounded_progress, 1, 0), source_visibility);
	assert(!bounded_source.found);
	assert(source_budget.exhausted);
	// Each fly-through switch requires the other switch to open its surface
	auto cyclic_preparation_snapshot = closed_source_snapshot;
	cyclic_preparation_snapshot.state.walls[2].kind =
	    dxx_route::route_wall_kind::closed;
	cyclic_preparation_snapshot.topology.walls[2].shootable_trigger = false;
	cyclic_preparation_snapshot.topology.triggers[0].links.push_back({ 0, 2 });
	const auto cyclic_preparation_dependency =
	    dxx_route::resolve_trigger_dependency(
	        cyclic_preparation_snapshot, planner_query,
	        dxx_route::initial_route_progress_state(
	            cyclic_preparation_snapshot, planner_query),
	        1, 0);
	assert(cyclic_preparation_dependency.attempted);
	assert(!cyclic_preparation_dependency.resolved);
	assert(cyclic_preparation_dependency.steps.empty());
	auto narrow_trigger_snapshot = fly_through_snapshot;
	narrow_trigger_snapshot.topology.segments[0].sides[0].clearance_radius = 1;
	auto narrow_trigger_query = planner_query;
	narrow_trigger_query.navigator.radius = 2;
	const auto narrow_trigger_dependency = dxx_route::resolve_trigger_dependency(
	    narrow_trigger_snapshot, narrow_trigger_query,
	    dxx_route::initial_route_progress_state(
	        narrow_trigger_snapshot, narrow_trigger_query),
	    1, 0);
	assert(narrow_trigger_dependency.attempted);
	assert(!narrow_trigger_dependency.resolved);
	assert(narrow_trigger_dependency.problem == "trigger source missing");
	auto traversed_progress = fly_through_progress;
	const auto traversed_search = dxx_route::search_routes(
	    fly_through_snapshot, planner_query, traversed_progress, false);
	const auto traversed_path = dxx_route::build_route_path(traversed_search, 1);
	assert(traversed_path.reached);
	dxx_route::route_progress_traverse_path(
	    fly_through_snapshot, traversed_progress, traversed_path);
	assert(traversed_progress.fired_triggers[0]);
	assert(dxx_route::discover_trigger_sources(
	           fly_through_snapshot, traversed_progress, 1, 0)
	           .empty());
	auto external_trigger_snapshot = fly_through_snapshot;
	external_trigger_snapshot.topology.walls[0].side = 2;
	external_trigger_snapshot.topology.segments[0].sides[2].wall = 0;
	external_trigger_snapshot.topology.segments[0].sides[2].child = -1;
	assert(dxx_route::discover_trigger_sources(
	           external_trigger_snapshot,
	           dxx_route::initial_route_progress_state(
	               external_trigger_snapshot, planner_query),
	           1, 0)
	           .empty());
	const auto nested_snapshot = make_nested_trigger_snapshot();
	auto compound_nested = nested_snapshot;
	compound_nested.topology.triggers[0].actions = { dxx_route::route_trigger_kind::toggle_door, dxx_route::route_trigger_kind::illusion_on, dxx_route::route_trigger_kind::illusion_off };
	dxx_route::route_query compound_query;
	compound_query.start = compound_nested.state.start_position;
	const auto compound_dependency = dxx_route::resolve_trigger_dependency(compound_nested, compound_query,
	                                                                       dxx_route::initial_route_progress_state(compound_nested, compound_query), 2, 1);
	assert(compound_dependency.resolved);
	assert(std::any_of(compound_dependency.steps.begin(), compound_dependency.steps.end(), [](const dxx_route::route_semantic_step &step) {
		return step.trigger == 0 && step.trigger_type_name == "toggle_door+illusion_on+illusion_off";
	}));

	dxx_route::route_query nested_query;
	nested_query.start = nested_snapshot.state.start_position;
	const auto nested_progress = dxx_route::initial_route_progress_state(
	    nested_snapshot, nested_query);
	const auto nested_dependency = dxx_route::resolve_trigger_dependency(
	    nested_snapshot, nested_query, nested_progress, 2, 1);
	assert(nested_dependency.attempted);
	assert(nested_dependency.resolved);
	assert(nested_dependency.problem.empty());
	assert(nested_dependency.steps.size() == 2);
	assert(nested_dependency.steps[0].trigger == 1);
	assert(nested_dependency.steps[1].trigger == 0);
	assert(nested_dependency.progress.fired_triggers[0]);
	assert(nested_dependency.progress.fired_triggers[1]);
	assert(nested_dependency.steps[0].path.segments.size() == 1);
	assert(nested_dependency.steps[0].path.segments[0] == 0);
	assert(nested_dependency.steps[1].path.segments.size() == 3);
	assert(nested_dependency.steps[1].path.segments[0] == 0);
	assert(nested_dependency.steps[1].path.segments[1] == 1);
	assert(nested_dependency.steps[1].path.segments[2] == 2);
	// Opening the approach exposes a remote shot without entering the switch room
	auto remote_after_open = nested_snapshot;
	remote_after_open.topology.segments[2].sides[2].wall = -1;
	remote_after_open.topology.segments[3].sides[2].wall = 2;
	remote_after_open.topology.walls[2].segment = 3;
	remote_after_open.topology.walls[2].target = remote_after_open.topology.segments[3].center;
	dxx_route::route_visibility_query remote_after_open_visibility;
	remote_after_open_visibility.wall_shootable = [](
	                                                  void *, int segment, const dxx_route::route_position &, int wall) -> int {
		return (wall == 0 && segment == 0) || (wall == 2 && segment == 2);
	};
	const auto remote_after_open_dependency = dxx_route::resolve_trigger_dependency(
	    remote_after_open, nested_query,
	    dxx_route::initial_route_progress_state(remote_after_open, nested_query),
	    2, 1, remote_after_open_visibility);
	assert(remote_after_open_dependency.resolved);
	assert(remote_after_open_dependency.problem.empty());
	assert(remote_after_open_dependency.steps.size() == 2);
	assert(remote_after_open_dependency.steps[0].trigger == 1);
	assert(remote_after_open_dependency.steps[1].trigger == 0);
	assert(remote_after_open_dependency.steps[1].segment == 2);
	remote_after_open_visibility.wall_shootable = [](
	                                                  void *, int segment, const dxx_route::route_position &, int wall) -> int {
		return wall == 0 && segment == 0;
	};
	assert(!dxx_route::resolve_trigger_dependency(
	            remote_after_open, nested_query,
	            dxx_route::initial_route_progress_state(remote_after_open, nested_query),
	            2, 1, remote_after_open_visibility)
	            .resolved);
	const auto restored_switch_snapshot = make_restored_switch_snapshot();
	dxx_route::route_query restored_switch_query;
	restored_switch_query.start = restored_switch_snapshot.state.start_position;
	const auto restored_switch_dependency =
	    dxx_route::resolve_trigger_dependency(
	        restored_switch_snapshot, restored_switch_query,
	        dxx_route::initial_route_progress_state(
	            restored_switch_snapshot, restored_switch_query),
	        2, 1);
	assert(restored_switch_dependency.attempted);
	assert(restored_switch_dependency.resolved);
	assert(restored_switch_dependency.problem.empty());
	assert(restored_switch_dependency.steps.size() == 3);
	assert(restored_switch_dependency.steps[0].trigger == 2);
	assert(restored_switch_dependency.steps[1].trigger == 1);
	assert(restored_switch_dependency.steps[2].trigger == 0);
	assert(restored_switch_dependency.progress.fired_triggers[0]);
	assert(restored_switch_dependency.progress.fired_triggers[1]);
	assert(restored_switch_dependency.progress.fired_triggers[2]);
	assert(restored_switch_dependency.progress.consumed_one_shot_triggers[2]);
	assert(dxx_route::route_progress_wall_kind(
	           restored_switch_snapshot, restored_switch_dependency.progress, 2) ==
	       dxx_route::route_wall_kind::closed);
	const auto doubled_switch_snapshot =
	    make_doubled_restored_switch_snapshot();
	dxx_route::route_query doubled_switch_query;
	doubled_switch_query.start = doubled_switch_snapshot.state.start_position;
	const auto doubled_switch_dependency =
	    dxx_route::resolve_trigger_dependency(
	        doubled_switch_snapshot, doubled_switch_query,
	        dxx_route::initial_route_progress_state(
	            doubled_switch_snapshot, doubled_switch_query),
	        3, 1);
	assert(doubled_switch_dependency.attempted);
	assert(doubled_switch_dependency.resolved);
	assert(doubled_switch_dependency.problem.empty());
	assert(doubled_switch_dependency.steps.size() == 5);
	auto doubled_trigger_index = [&](int trigger) {
		const auto found = std::find_if(
		    doubled_switch_dependency.steps.begin(),
		    doubled_switch_dependency.steps.end(), [&](const auto &step) {
			    return step.trigger == trigger;
		    });
		assert(found != doubled_switch_dependency.steps.end());
		return static_cast<int>(
		    found - doubled_switch_dependency.steps.begin());
	};
	assert(doubled_trigger_index(2) < doubled_trigger_index(0));
	assert(doubled_trigger_index(4) < doubled_trigger_index(3));
	const auto prepared_switch_snapshot =
	    make_prepared_restored_switch_snapshot();
	dxx_route::route_query prepared_switch_query;
	prepared_switch_query.start = prepared_switch_snapshot.state.start_position;
	const auto prepared_switch_dependency =
	    dxx_route::resolve_trigger_dependency(
	        prepared_switch_snapshot, prepared_switch_query,
	        dxx_route::initial_route_progress_state(
	            prepared_switch_snapshot, prepared_switch_query),
	        1, 1);
	assert(prepared_switch_dependency.attempted);
	assert(prepared_switch_dependency.resolved);
	assert(prepared_switch_dependency.problem.empty());
	assert(prepared_switch_dependency.steps.size() == 3);
	assert(prepared_switch_dependency.steps[0].trigger == 2);
	assert(prepared_switch_dependency.steps[1].trigger == 1);
	assert(prepared_switch_dependency.steps[2].trigger == 0);
	assert(dxx_route::route_progress_wall_kind(
	           prepared_switch_snapshot, prepared_switch_dependency.progress, 0) ==
	       dxx_route::route_wall_kind::closed);
	const auto passive_close_snapshot = make_passive_close_replan_snapshot();
	dxx_route::route_query passive_close_query;
	passive_close_query.start = passive_close_snapshot.state.start_position;
	passive_close_query.endpoint = dxx_route::route_endpoint_kind::end_of_level;
	const auto passive_close_plan = dxx_route::plan_route(
	    passive_close_snapshot, passive_close_query);
	assert(passive_close_plan.status == dxx_route::route_plan_status::ok);
	assert(passive_close_plan.problem.empty());
	assert(passive_close_plan.steps.size() == 3);
	assert(passive_close_plan.steps[1].kind ==
	       dxx_route::route_semantic_step_kind::trigger);
	assert(passive_close_plan.steps[1].trigger == 1);
	assert(passive_close_plan.steps[1].path.segments.size() == 3);
	assert(passive_close_plan.steps[1].path.segments[0] == 0);
	assert(passive_close_plan.steps[1].path.segments[1] == 1);
	assert(passive_close_plan.steps[1].path.segments[2] == 3);
	assert(passive_close_plan.steps[2].kind ==
	       dxx_route::route_semantic_step_kind::exit);
	assert(passive_close_plan.progress.fired_triggers[0]);
	assert(passive_close_plan.progress.fired_triggers[1]);
	const auto conditional_snapshot =
	    make_conditional_hidden_door_snapshot();
	dxx_route::route_query conditional_query;
	conditional_query.start = conditional_snapshot.state.start_position;
	const auto conditional_progress =
	    dxx_route::initial_route_progress_state(
	        conditional_snapshot, conditional_query);
	test_visibility conditional_visible;
	conditional_visible.wall = 0;
	conditional_visible.segment = 0;
	conditional_visible.position =
	    conditional_snapshot.topology.segments[0].center;
	conditional_visible.conditional_wall = 1;
	conditional_visible.conditional_segment = 1;
	conditional_visible.second_position =
	    conditional_snapshot.topology.segments[1].center;
	conditional_visible.blocker_wall = 3;
	dxx_route::route_visibility_query conditional_visibility;
	conditional_visibility.user = &conditional_visible;
	conditional_visibility.wall_shootable = wall_shootable;
	conditional_visibility.wall_conditionally_shootable =
	    wall_conditionally_shootable;
	conditional_visibility.wall_first_shot_blocker =
	    wall_first_shot_blocker;
	const auto conditional_dependency =
	    dxx_route::resolve_trigger_dependency(
	        conditional_snapshot, conditional_query, conditional_progress,
	        1, 1, conditional_visibility);
	assert(conditional_dependency.attempted);
	assert(conditional_dependency.resolved);
	assert(conditional_dependency.problem.empty());
	assert(conditional_dependency.steps.size() == 3);
	assert(conditional_dependency.steps[0].kind ==
	       dxx_route::route_semantic_step_kind::trigger);
	assert(conditional_dependency.steps[0].trigger == 1);
	assert(conditional_dependency.steps[1].kind ==
	       dxx_route::route_semantic_step_kind::hidden_door);
	assert(conditional_dependency.steps[1].wall == 3);
	assert(conditional_dependency.steps[1].segment == 1);
	assert(conditional_dependency.steps[1].side == -1);
	assert(conditional_dependency.steps[1].opened_links.size() == 2);
	assert(conditional_dependency.steps[1].opened_links[0].segment == 2);
	assert(conditional_dependency.steps[1].opened_links[0].side == 1);
	assert(conditional_dependency.steps[1].activation ==
	       dxx_route::route_activation_kind::open_hidden_door);
	assert(conditional_dependency.steps[2].kind ==
	       dxx_route::route_semantic_step_kind::trigger);
	assert(conditional_dependency.steps[2].trigger == 0);
	assert(conditional_dependency.steps[2].segment == 1);
	assert(conditional_dependency.steps[2].activation ==
	       dxx_route::route_activation_kind::shoot_switch);
	assert(conditional_dependency.steps[2].switch_guidance_candidates.size() == 1);
	assert(conditional_dependency.steps[2].switch_guidance_candidates[0].segment == 1);
	assert(conditional_dependency.progress.fired_triggers[0]);
	assert(conditional_dependency.progress.fired_triggers[1]);
	assert(conditional_dependency.progress.opened_hidden_walls[3]);
	// A shot made from the door's own segment still does not request a crossing
	auto local_shot_snapshot = conditional_snapshot;
	local_shot_snapshot.topology.segments[0].sides[3].child = 2;
	local_shot_snapshot.topology.segments[0].sides[3].reverse_side = 3;
	local_shot_snapshot.topology.segments[2].sides[3].child = 0;
	local_shot_snapshot.topology.segments[2].sides[3].reverse_side = 3;
	local_shot_snapshot.state.segments[0].sides[3].flyable = true;
	local_shot_snapshot.state.segments[2].sides[3].flyable = true;
	auto local_shot_visible = conditional_visible;
	local_shot_visible.conditional_segment = 2;
	local_shot_visible.second_position = local_shot_snapshot.topology.segments[2].center;
	auto local_shot_visibility = conditional_visibility;
	local_shot_visibility.user = &local_shot_visible;
	const auto local_shot_dependency = dxx_route::resolve_trigger_dependency(
	    local_shot_snapshot, conditional_query,
	    dxx_route::initial_route_progress_state(local_shot_snapshot, conditional_query),
	    1, 1, local_shot_visibility);
	assert(local_shot_dependency.resolved);
	assert(local_shot_dependency.steps.size() == 3);
	assert(local_shot_dependency.steps[1].kind == dxx_route::route_semantic_step_kind::hidden_door);
	assert(local_shot_dependency.steps[1].wall == 3);
	assert(local_shot_dependency.steps[1].segment == 2);
	assert(local_shot_dependency.steps[1].side == -1);
	assert(local_shot_dependency.steps[1].opened_links[0].segment == 2);
	assert(local_shot_dependency.steps[1].opened_links[0].side == 1);
	// Guided launch access can require a separate ordinary switch
	auto launch_snapshot = make_guided_launch_prerequisite_snapshot();
	dxx_route::route_query launch_query;
	launch_query.start = launch_snapshot.state.start_position;
	launch_query.navigator.radius = 65536;
	dxx_route::route_visibility_query launch_visibility;
	launch_visibility.wall_shootable = [](
	                                       void *, int segment, const dxx_route::route_position &, int wall) -> int {
		return wall == 0 && segment == 0;
	};
	struct launch_checks {
		bool available = false;
		std::vector<std::vector<int>> rejected;
	} checks;
	launch_visibility.user = &checks;
	launch_visibility.guided_route = [](
	                                     void *user, int wall, const int *segments, int count, guided_missile_route *route) {
		if (wall != 1) return 0;
		auto &state = *static_cast<launch_checks *>(user);
		if (!state.available) {
			state.rejected.emplace_back(segments, segments + count);
			return 0;
		}
		if (std::find(segments, segments + count, 1) == segments + count) return 0;
		*route = {};
		route->wall = wall;
		route->launch.segment = 1;
		route->launch.position[0] = 10 * 65536;
		route->point_count = 1;
		route->points[0].segment = 2;
		route->points[0].position[0] = 20 * 65536;
		return 1;
	};
	// The current and optimistic approaches need separate checks, once each in this request.
	assert(dxx_route::plan_route(launch_snapshot, launch_query, launch_visibility).status != dxx_route::route_plan_status::ok);
	assert(checks.rejected.size() == 2 && checks.rejected[0] != checks.rejected[1]);
	// A blocked opening switch can spend the ordinary work allowance
	// before the diagnostic pass records an unresolved first action.
	// Give the door its own check, but never accept an unverified launch.
	// Complete one failed approach, then interrupt the next one.
	// An interrupted first query by itself cannot justify a retry.
	const struct interruption {
		int query;
		bool cancel;
	} interruptions[] = { { 1, false }, { 2, false }, { 2, true } };
	for (const auto &stop : interruptions) {
		struct blocked_launch {
			dxx_route::route_analysis_budget budget{};
			int queries = 0;
			int door_checks = 0;
			int interrupt_at;
			bool cancel;
		} trial{};
		trial.interrupt_at = stop.query;
		trial.cancel = stop.cancel;
		trial.budget.work_limit = 2000000;
		level_metadata_scan_view native{};
		native.user = &trial;
		native.route_recovery_collision_budget = [](void *, int) { return 1; };
		native.guided_route_after_door = [](void *user, int, const int *, int, guided_missile_route *, int *, int *) {
			++static_cast<blocked_launch *>(user)->door_checks;
			return 0;
		};
		auto interrupted = launch_visibility;
		interrupted.native_recovery_view = &native;
		interrupted.user = &trial;
		interrupted.guided_rounds = 1;
		interrupted.analysis_budget = &trial.budget;
		interrupted.guided_route_nearby_interior = [](void *, int, const int *, int, guided_missile_route *) { return 0; };
		interrupted.guided_route = [](void *user, int, const int *, int, guided_missile_route *) {
			auto &state = *static_cast<blocked_launch *>(user);
			if (++state.queries == state.interrupt_at) {
				state.budget.exhausted = true;
				state.budget.was_cancelled = state.cancel;
			}
			return 0;
		};
		const auto failed = dxx_route::plan_route(launch_snapshot, launch_query, interrupted);
		assert(failed.status != dxx_route::route_plan_status::ok);
		assert(trial.queries >= trial.interrupt_at);
		assert((trial.door_checks > 0) == (trial.interrupt_at > 1 && !trial.cancel));
	}
	// A new request against the same graph must still see a newly available approach.
	checks.available = true;
	auto plan_launch = [&]() { return dxx_route::plan_route(launch_snapshot, launch_query, launch_visibility); };
	assert(plan_launch().status != dxx_route::route_plan_status::ok);
	auto &missile = launch_snapshot.state.objects.emplace_back();
	missile.kind = dxx_route::route_object_kind::powerup;
	missile.id = 40;
	missile.segment = 2;
	missile.position = launch_snapshot.topology.segments[2].center;
	// A pickup behind the switch being targeted cannot pay for its activation.
	assert(plan_launch().status != dxx_route::route_plan_status::ok);
	missile.segment = 0;
	missile.position = launch_snapshot.state.start_position;
	const auto supplied = plan_launch();
	assert(supplied.status == dxx_route::route_plan_status::ok && supplied.steps.size() == 6);
	assert(supplied.steps[1].activation == dxx_route::route_activation_kind::pickup_powerup);
	assert(supplied.steps[1].key_carrier_object == 1);
	assert(supplied.steps[2].trigger == 0 && supplied.steps[3].trigger == 1);
	assert(supplied.steps[3].guided_shot.point_count == 1);
	{
		// Once launch access is open, one local pickup is sufficient.
		// Do not backtrack to prefetch a second pack for the same panel.
		auto open = launch_snapshot;
		for (int index : { 4, 5 })
			open.state.walls[index].kind = dxx_route::route_wall_kind::open;
		auto &extra = open.state.objects.emplace_back(missile);
		extra.segment = 1;
		extra.position = open.topology.segments[1].center;
		const auto local = dxx_route::plan_route(open, launch_query, launch_visibility);
		assert(local.status == dxx_route::route_plan_status::ok && local.steps.size() == 5);
		assert(local.steps[1].activation == dxx_route::route_activation_kind::pickup_powerup);
		assert(local.steps[1].key_carrier_object == 1);
		assert(local.steps[2].trigger == 1 && local.steps[2].guided_shot.point_count == 1);
	}
	missile.should_be_dead = true;
	assert(plan_launch().status != dxx_route::route_plan_status::ok);
	launch_visibility.guided_rounds = 1;
	const auto launch_plan = plan_launch();
	assert(launch_plan.status == dxx_route::route_plan_status::ok);
	assert(launch_plan.steps.size() == 5);
	assert(launch_plan.steps[1].trigger == 0);
	assert(launch_plan.steps[1].guided_shot.point_count == 0);
	assert(launch_plan.steps[2].trigger == 1);
	assert(launch_plan.steps[2].guided_shot.launch.segment == 1);
	assert(launch_plan.steps[2].guided_shot.point_count == 1);
	// A launch area opened by the shot itself is not an actionable dependency
	launch_snapshot.topology.segments[0].sides[1].opener_walls = { 1 };
	launch_snapshot.topology.segments[1].sides[0].opener_walls = { 1 };
	launch_snapshot.topology.triggers[0].links.clear();
	launch_snapshot.topology.triggers[1].links.push_back({ 0, 1 });
	assert(dxx_route::plan_route(launch_snapshot, launch_query, launch_visibility).status != dxx_route::route_plan_status::ok);

	// A boss beyond an impassable grate needs its door opened before it is visible
	auto gated_boss_snapshot = conditional_snapshot;
	gated_boss_snapshot.topology.segments[1].sides[1].opener_walls.clear();
	gated_boss_snapshot.topology.triggers[0].actions = { dxx_route::route_trigger_kind::other };
	gated_boss_snapshot.topology.triggers[0].links.clear();
	gated_boss_snapshot.topology.triggers[1].actions = { dxx_route::route_trigger_kind::open_door };
	gated_boss_snapshot.topology.segments[0].sides[5].child = -2;
	gated_boss_snapshot.topology.segments[0].sides[5].center = gated_boss_snapshot.topology.segments[0].center;
	dxx_route::route_state_object gated_boss;
	gated_boss.kind = dxx_route::route_object_kind::robot;
	gated_boss.boss = true;
	gated_boss.segment = 3;
	gated_boss.position = gated_boss_snapshot.topology.segments[3].center;
	gated_boss_snapshot.state.objects = { gated_boss };
	auto gated_boss_query = conditional_query;
	gated_boss_query.endpoint = dxx_route::route_endpoint_kind::end_of_level;
	gated_boss_query.navigator.radius = 65536;
	auto gated_boss_visibility = conditional_visibility;
	gated_boss_visibility.target_visible_with_open_wall = [](
	                                                          void *, int segment, const dxx_route::route_position &, int target_segment,
	                                                          const dxx_route::route_position &, int wall) {
		return segment == 1 && target_segment == 3 && wall == 4;
	};
	const auto gated_boss_plan = dxx_route::plan_route(
	    gated_boss_snapshot, gated_boss_query, gated_boss_visibility);
	assert(gated_boss_plan.status == dxx_route::route_plan_status::ok);
	assert(gated_boss_plan.steps.size() == 4);
	assert(gated_boss_plan.steps[1].trigger == 1);
	assert(gated_boss_plan.steps[2].kind == dxx_route::route_semantic_step_kind::boss);
	assert(gated_boss_plan.steps[2].path.terminal_segment == 1);
	assert(gated_boss_plan.steps[3].kind == dxx_route::route_semantic_step_kind::exit);
	// The only passage from the boss to the exit opens on removal of its bound owner.
	auto removal_snapshot = make_fleeing_carrier_snapshot(false);
	auto &removal_boss = removal_snapshot.state.objects.front();
	removal_boss.boss = true;
	removal_boss.contains_count = 0;
	removal_boss.contains_key = dxx_route::route_key_requirement::none;
	removal_snapshot.state.control_center_destroyed = false;
	removal_snapshot.state.walls[1].locked = false;
	for (int wall : { 2, 3 }) {
		removal_snapshot.state.walls[wall].kind = dxx_route::route_wall_kind::closed;
		removal_snapshot.state.walls[wall].key = dxx_route::route_key_requirement::none;
	}
	removal_snapshot.topology.segments[2].sides[1].child = -2;
	removal_snapshot.topology.segments[2].sides[1].center = removal_snapshot.topology.segments[2].center;
	auto removal_query = gated_boss_query;
	removal_query.start = removal_snapshot.state.start_position;
	assert(dxx_route::plan_route(removal_snapshot, removal_query, {}).status != dxx_route::route_plan_status::ok);
	removal_snapshot.state.objects.push_back(removal_snapshot.state.objects.front());
	removal_snapshot.state.objects.back().boss = false;
	removal_snapshot.state.object_removal_openings = { { 1, 3 } };
	assert(dxx_route::plan_route(removal_snapshot, removal_query, {}).status != dxx_route::route_plan_status::ok);
	removal_snapshot.state.object_removal_openings = { { 0, 3 } };
	const auto removal_plan = dxx_route::plan_route(removal_snapshot, removal_query, {});
	assert(removal_plan.status == dxx_route::route_plan_status::ok && removal_plan.steps.size() == 3);
	assert(removal_plan.steps[1].activation == dxx_route::route_activation_kind::destroy_boss);
	assert(removal_plan.steps[2].activation == dxx_route::route_activation_kind::enter_exit);
	assert(removal_snapshot.state.walls[2].kind == dxx_route::route_wall_kind::closed);
	// An authored robot opens the approach to an independent boss. The opening
	// cannot authorize the unreachable robot that would have to cause it.
	auto robot_gate = removal_snapshot;
	robot_gate.state.independent_objectives = true;
	robot_gate.state.required_objectives = { 0 };
	robot_gate.state.objects[0].segment = 2;
	robot_gate.state.objects[0].position = robot_gate.topology.segments[2].center;
	robot_gate.state.objects[1].segment = robot_gate.state.start_segment;
	robot_gate.state.objects[1].position = robot_gate.state.start_position;
	robot_gate.state.object_removal_openings = { { 1, 3 } };
	const auto gate_plan = dxx_route::plan_route(robot_gate, removal_query, {});
	assert(gate_plan.status == dxx_route::route_plan_status::ok && gate_plan.steps.size() == 4);
	assert(gate_plan.steps[1].activation == dxx_route::route_activation_kind::destroy_gate_robot &&
	       gate_plan.steps[1].key_carrier_object == 1 && gate_plan.steps[1].opened_links.size() == 1);
	assert(gate_plan.steps[2].activation == dxx_route::route_activation_kind::destroy_boss);
	robot_gate.state.objects[1].segment = 2;
	robot_gate.state.objects[1].position = robot_gate.topology.segments[2].center;
	assert(dxx_route::plan_route(robot_gate, removal_query, {}).status != dxx_route::route_plan_status::ok);
	// The inaccessible reactor can only be reached after collecting its bound weapon.
	auto weapon = removal_snapshot;
	auto &item = weapon.state.objects[0];
	item.kind = dxx_route::route_object_kind::powerup;
	item.boss = false;
	item.segment = weapon.state.start_segment;
	item.position = weapon.state.start_position;
	auto &locked_reactor = weapon.state.objects[1];
	locked_reactor.kind = dxx_route::route_object_kind::control_center;
	locked_reactor.segment = 2;
	locked_reactor.position = weapon.topology.segments[2].center;
	for (int wall : { 2, 3 }) {
		weapon.state.walls[wall].kind = dxx_route::route_wall_kind::door;
		weapon.state.walls[wall].locked = true;
	}
	weapon.state.object_removal_openings = { { 0, 3, dxx_route::route_trigger_kind::open_door } };
	const auto pickup_plan = dxx_route::plan_route(weapon, removal_query, {});
	assert(pickup_plan.status == dxx_route::route_plan_status::ok && pickup_plan.steps.size() == 4);
	assert(pickup_plan.steps[1].activation == dxx_route::route_activation_kind::pickup_powerup && pickup_plan.steps[1].key_carrier_object == 0);
	assert(pickup_plan.steps[2].activation == dxx_route::route_activation_kind::destroy_reactor && pickup_plan.steps[3].activation == dxx_route::route_activation_kind::enter_exit);
	item.should_be_dead = true;
	assert(dxx_route::plan_route(weapon, removal_query, {}).status != dxx_route::route_plan_status::ok);
	// Boss removal opens the approach. An independent reactor controls the
	// physical exit door and must appear as its own combat objective.
	auto independent = removal_snapshot;
	independent.state.independent_objectives = true;
	independent.state.required_objectives = { 0, 1 };
	auto &reactor = independent.state.objects[1];
	reactor.kind = dxx_route::route_object_kind::control_center;
	reactor.segment = 2;
	reactor.position = independent.topology.segments[2].center;
	independent.topology.segments[2].sides[1].wall = 4;
	independent.topology.walls.resize(5);
	independent.topology.walls[4].segment = 2;
	independent.topology.walls[4].side = 1;
	independent.state.walls.resize(5);
	independent.state.walls[4].kind = dxx_route::route_wall_kind::door;
	independent.state.walls[4].locked = true;
	independent.state.segments[2].sides[1].control_center_link = true;
	const auto independent_plan = dxx_route::plan_route(independent, removal_query, {});
	assert(independent_plan.status == dxx_route::route_plan_status::ok && independent_plan.steps.size() == 4);
	assert(independent_plan.steps[1].kind == dxx_route::route_semantic_step_kind::boss &&
	       independent_plan.steps[2].kind == dxx_route::route_semantic_step_kind::reactor &&
	       independent_plan.steps.back().kind == dxx_route::route_semantic_step_kind::exit);
	independent.state.walls[4].kind = dxx_route::route_wall_kind::illusion;
	const auto physical_exit = dxx_route::plan_route(independent, removal_query, {});
	assert(physical_exit.status == dxx_route::route_plan_status::ok && physical_exit.steps.size() == 3 &&
	       physical_exit.steps[1].kind == dxx_route::route_semantic_step_kind::boss &&
	       physical_exit.steps.back().kind == dxx_route::route_semantic_step_kind::exit);
	// A required boss can also carry the key to another objective.
	auto keyed_boss = independent;
	keyed_boss.state.object_removal_openings.clear();
	keyed_boss.state.objects[0].contains_count = 1;
	keyed_boss.state.objects[0].contains_key = dxx_route::route_key_requirement::blue;
	for (int wall : { 2, 3 }) {
		keyed_boss.state.walls[wall].kind = dxx_route::route_wall_kind::door;
		keyed_boss.state.walls[wall].key = dxx_route::route_key_requirement::blue;
	}
	const auto early_exit = dxx_route::plan_route(keyed_boss, removal_query, {});
	assert(early_exit.status == dxx_route::route_plan_status::ok && early_exit.steps.size() == 3 &&
	       early_exit.steps[1].activation == dxx_route::route_activation_kind::destroy_key_carrier &&
	       !early_exit.progress.control_center_destroyed);
	keyed_boss.state.walls[4].kind = dxx_route::route_wall_kind::door;
	const auto both_required = dxx_route::plan_route(keyed_boss, removal_query, {});
	assert(both_required.status == dxx_route::route_plan_status::ok && both_required.steps.size() == 4 &&
	       both_required.steps[2].activation == dxx_route::route_activation_kind::destroy_reactor);
	keyed_boss.state.required_objectives = { 0 };
	const auto keyed_plan = dxx_route::plan_route(keyed_boss, removal_query, {});
	assert(keyed_plan.status == dxx_route::route_plan_status::ok && keyed_plan.steps.size() == 3);
	assert(keyed_plan.steps[1].activation == dxx_route::route_activation_kind::destroy_key_carrier &&
	       keyed_plan.steps[1].key_carrier_object == 0 && keyed_plan.progress.control_center_destroyed);
	assert(keyed_plan.steps[2].activation == dxx_route::route_activation_kind::enter_exit);
	auto held_query = removal_query;
	held_query.progression.key_mask = 1;
	const auto held_plan = dxx_route::plan_route(keyed_boss, held_query, {});
	assert(held_plan.status == dxx_route::route_plan_status::ok && held_plan.steps.size() == 3);
	assert(held_plan.steps[1].activation == dxx_route::route_activation_kind::destroy_boss);
	keyed_boss.state.walls[2].locked = true;
	assert(dxx_route::plan_route(keyed_boss, removal_query, {}).status != dxx_route::route_plan_status::ok);
	// A separate traversable normal exit is usable with a live, inaccessible
	// objective. A linked, closed or disabled passage cannot provide this route.
	auto alternate = make_fleeing_carrier_snapshot(false);
	alternate.state.control_center_destroyed = false;
	auto &unreachable = alternate.state.objects.front();
	unreachable.kind = dxx_route::route_object_kind::control_center;
	unreachable.segment = 2;
	unreachable.position = alternate.topology.segments[2].center;
	unreachable.contains_count = 0;
	alternate.topology.triggers.resize(1);
	alternate.state.triggers.resize(1);
	alternate.topology.triggers[0].actions = { dxx_route::route_trigger_kind::exit };
	alternate.state.walls[0].trigger = 0;
	alternate.state.walls[0].kind = alternate.state.walls[1].kind = dxx_route::route_wall_kind::illusion;
	alternate.state.walls[1].locked = false;
	auto &exit_face = alternate.state.segments[0].sides[0];
	exit_face.exit_trigger = exit_face.flyable = true;
	const auto alternate_plan = dxx_route::plan_route(alternate, removal_query, {});
	assert(alternate_plan.status == dxx_route::route_plan_status::ok &&
	       alternate_plan.steps.size() == 2 && alternate_plan.steps.back().activation == dxx_route::route_activation_kind::enter_exit);
	alternate.state.segments[1].sides[0].control_center_link = true;
	assert(dxx_route::plan_route(alternate, removal_query, {}).status != dxx_route::route_plan_status::ok);
	alternate.state.segments[1].sides[0].control_center_link = false;
	exit_face.flyable = false;
	assert(dxx_route::plan_route(alternate, removal_query, {}).status != dxx_route::route_plan_status::ok);
	exit_face.flyable = true;
	alternate.state.triggers[0].disabled = true;
	assert(dxx_route::plan_route(alternate, removal_query, {}).status != dxx_route::route_plan_status::ok);
	// A narrow ordinary firing line need not remain clear a ship radius away
	auto precise_boss_visibility = gated_boss_visibility;
	precise_boss_visibility.target_visible_with_open_wall = [](
	                                                            void *, int segment, const dxx_route::route_position &from, int target_segment,
	                                                            const dxx_route::route_position &, int wall) {
		return segment == 1 && target_segment == 3 && wall == 4 &&
		       from.value == std::array<int, 3>{ { 10 * 65536, 0, 0 } };
	};
	const auto precise_boss_plan = dxx_route::plan_route(
	    gated_boss_snapshot, gated_boss_query, precise_boss_visibility);
	assert(precise_boss_plan.status == dxx_route::route_plan_status::ok);
	assert(precise_boss_plan.steps.size() == 4);
	assert(precise_boss_plan.steps[1].trigger == 1);
	assert(precise_boss_plan.steps[2].path.terminal_segment == 1);
	precise_boss_visibility.target_visible_with_open_wall = [](
	                                                            void *, int, const dxx_route::route_position &, int,
	                                                            const dxx_route::route_position &, int) { return false; };
	assert(dxx_route::plan_route(gated_boss_snapshot, gated_boss_query,
	                             precise_boss_visibility)
	           .status != dxx_route::route_plan_status::ok);
	gated_boss_snapshot.topology.triggers[1].actions = { dxx_route::route_trigger_kind::unlock_door };
	assert(dxx_route::plan_route(gated_boss_snapshot, gated_boss_query,
	                             gated_boss_visibility)
	           .status != dxx_route::route_plan_status::ok);
	// A shot through a keyed door acquires its key before opening the barrier
	auto keyed_blocker_snapshot = conditional_snapshot;
	for (int wall : { 3, 4 }) {
		keyed_blocker_snapshot.state.walls[wall].hidden = false;
		keyed_blocker_snapshot.state.walls[wall].locked = false;
		keyed_blocker_snapshot.state.walls[wall].key = dxx_route::route_key_requirement::gold;
	}
	dxx_route::route_state_object firing_key;
	firing_key.kind = dxx_route::route_object_kind::powerup;
	firing_key.key = dxx_route::route_key_requirement::gold;
	firing_key.segment = 0;
	firing_key.position = keyed_blocker_snapshot.topology.segments[0].center;
	keyed_blocker_snapshot.state.objects.push_back(firing_key);
	const auto keyed_shot = dxx_route::resolve_trigger_dependency(
	    keyed_blocker_snapshot, conditional_query,
	    dxx_route::initial_route_progress_state(keyed_blocker_snapshot, conditional_query),
	    1, 1, conditional_visibility);
	assert(keyed_shot.resolved);
	assert(keyed_shot.steps.size() == 4);
	assert(keyed_shot.steps[0].kind == dxx_route::route_semantic_step_kind::key);
	assert(keyed_shot.steps[1].trigger == 1);
	assert(keyed_shot.steps[2].label == "Open door");
	assert(keyed_shot.steps[2].wall == 3);
	assert(keyed_shot.steps[3].trigger == 0);
	keyed_blocker_snapshot.state.objects.clear();
	assert(!dxx_route::resolve_trigger_dependency(
	            keyed_blocker_snapshot, conditional_query,
	            dxx_route::initial_route_progress_state(keyed_blocker_snapshot, conditional_query),
	            1, 1, conditional_visibility)
	            .resolved);
	// A shot through the door it opens is circular. Switch 0 provides an
	// independent entry to the back of the door and hence to switch 1.
	{
		using namespace dxx_route;
		auto loop = make_guided_launch_prerequisite_snapshot();
		for (int w : { 2, 3 }) {
			loop.state.walls[w].kind = route_wall_kind::door;
			loop.state.walls[w].hidden = true;
			loop.state.walls[w].locked = true;
		}
		loop.topology.triggers[1].actions = { route_trigger_kind::open_door };
		test_visibility shots;
		shots.conditional_wall = 1;
		shots.conditional_segment = 0;
		shots.second_position = loop.topology.segments[0].center;
		shots.blocker_wall = 2;
		auto sight = conditional_visibility;
		sight.user = &shots;
		sight.wall_shootable = [](void *, int room, const route_position &, int wall) -> int {
			return (room == 0 && wall == 0) || (room == 2 && wall == 1);
		};
		auto solve = [&]() {
			return resolve_trigger_dependency(loop, conditional_query, initial_route_progress_state(loop, conditional_query), 0, 0, sight);
		};
		assert(!solve().resolved);
		for (int w : { 6, 7 })
			loop.state.walls[w].kind = route_wall_kind::open;
		loop.state.segments[1].sides[1].flyable = true;
		loop.state.segments[2].sides[1].flyable = true;
		const auto detour = solve();
		assert(detour.resolved && detour.steps.size() == 2);
		assert(detour.steps[0].trigger == 0 && detour.steps[1].trigger == 1);
		assert(detour.steps[1].segment == 2 && detour.steps[1].wall == 1);
		sight.wall_shootable = [](void *, int room, const route_position &, int wall) -> int {
			return room == 0 && wall == 0;
		};
		assert(!solve().resolved);
	}

	// A remote switch behind a closed wall needs that wall's opening trigger
	auto trigger_blocker_snapshot = conditional_snapshot;
	trigger_blocker_snapshot.state.walls[3].kind = dxx_route::route_wall_kind::closed;
	trigger_blocker_snapshot.state.walls[4].kind = dxx_route::route_wall_kind::closed;
	trigger_blocker_snapshot.topology.triggers[1].actions = { dxx_route::route_trigger_kind::open_wall };
	const auto trigger_blocker_dependency = dxx_route::resolve_trigger_dependency(
	    trigger_blocker_snapshot, conditional_query,
	    dxx_route::initial_route_progress_state(trigger_blocker_snapshot, conditional_query),
	    1, 1, conditional_visibility);
	assert(trigger_blocker_dependency.resolved);
	assert(trigger_blocker_dependency.steps.size() == 2);
	assert(trigger_blocker_dependency.steps[0].trigger == 1);
	assert(trigger_blocker_dependency.steps[1].trigger == 0);
	assert(dxx_route::route_progress_wall_kind(
	           trigger_blocker_snapshot, trigger_blocker_dependency.progress, 3) ==
	       dxx_route::route_wall_kind::open);
	// Unlocking is not sufficient to remove a solid closed wall
	trigger_blocker_snapshot.topology.triggers[1].actions = { dxx_route::route_trigger_kind::unlock_door };
	const auto unopened_blocker_dependency = dxx_route::resolve_trigger_dependency(
	    trigger_blocker_snapshot, conditional_query,
	    dxx_route::initial_route_progress_state(trigger_blocker_snapshot, conditional_query),
	    1, 1, conditional_visibility);
	assert(!unopened_blocker_dependency.resolved);
	auto opaque_blocker_snapshot = conditional_snapshot;
	opaque_blocker_snapshot.state.walls[3].hidden = false;
	const auto opaque_dependency = dxx_route::resolve_trigger_dependency(
	    opaque_blocker_snapshot, conditional_query,
	    dxx_route::initial_route_progress_state(
	        opaque_blocker_snapshot, conditional_query),
	    1, 1, conditional_visibility);
	assert(opaque_dependency.attempted);
	assert(!opaque_dependency.resolved);
	assert(opaque_dependency.problem ==
	       "conditional shot blocker is not shoot-open");

	// An ordinary locked door can expose the shot if its trigger actually opens it
	opaque_blocker_snapshot.topology.triggers[1].actions = { dxx_route::route_trigger_kind::open_door };
	auto linked_door_visibility = conditional_visibility;
	linked_door_visibility.allow_linked_door_shots = true;
	const auto opened_door_dependency = dxx_route::resolve_trigger_dependency(
	    opaque_blocker_snapshot, conditional_query,
	    dxx_route::initial_route_progress_state(opaque_blocker_snapshot, conditional_query),
	    1, 1, linked_door_visibility);
	assert(opened_door_dependency.resolved);
	assert(opened_door_dependency.steps.size() == 2);
	assert(opened_door_dependency.steps[0].trigger == 1);
	assert(opened_door_dependency.steps[1].trigger == 0);
	// An opening switch removes a hidden door as a shot blocker even
	// when its lock remains set. An unlock alone still needs the door shot.
	auto open_hidden = conditional_snapshot;
	open_hidden.topology.triggers[1].actions = { dxx_route::route_trigger_kind::open_door };
	const auto through_hidden = dxx_route::resolve_trigger_dependency(
	    open_hidden, conditional_query, dxx_route::initial_route_progress_state(open_hidden, conditional_query), 1, 1, conditional_visibility);
	assert(through_hidden.resolved && through_hidden.steps.size() == 2);
	assert(through_hidden.steps[0].trigger == 1 && through_hidden.steps[1].trigger == 0);
	assert(dxx_route::route_progress_wall_opened(open_hidden, through_hidden.progress, 3));
	auto work_query = nested_query;
	work_query.endpoint = dxx_route::route_endpoint_kind::segment;
	work_query.target_segment = 3;
	dxx_route::set_route_planner_work_tracking(true);
	dxx_route::reset_route_planner_work_summary();
	const auto first_work_plan = dxx_route::plan_route(
	    nested_snapshot, work_query);
	const auto first_work = dxx_route::get_route_planner_work_summary();
	dxx_route::reset_route_planner_work_summary();
	const auto repeated_work_plan = dxx_route::plan_route(
	    nested_snapshot, work_query);
	const auto repeated_work = dxx_route::get_route_planner_work_summary();
	dxx_route::set_route_planner_work_tracking(false);
	assert(first_work_plan.status == repeated_work_plan.status);
	assert(first_work_plan.steps.size() == repeated_work_plan.steps.size());
	assert(first_work.search_calls == repeated_work.search_calls);
	assert(first_work.visited_segments == repeated_work.visited_segments);
	assert(first_work.considered_edges == repeated_work.considered_edges);
	assert(first_work.evaluated_edges == repeated_work.evaluated_edges);
	assert(first_work.search_calls <= 16);
	assert(first_work.visited_segments <= 64);
	assert(first_work.considered_edges <= 384);
	assert(first_work.evaluated_edges <= 128);
	auto loop_snapshot = nested_snapshot;
	loop_snapshot.topology.walls[0].segment = 2;
	loop_snapshot.topology.walls[0].side = 3;
	loop_snapshot.topology.walls[0].target =
	    loop_snapshot.topology.segments[2].center;
	loop_snapshot.topology.segments[0].sides[2].wall = -1;
	loop_snapshot.topology.segments[2].sides[3].wall = 0;
	const auto loop_progress = dxx_route::initial_route_progress_state(
	    loop_snapshot, nested_query);
	const auto loop_dependency = dxx_route::resolve_trigger_dependency(
	    loop_snapshot, nested_query, loop_progress, 2, 1);
	assert(loop_dependency.attempted);
	assert(!loop_dependency.resolved);
	assert(loop_dependency.problem.rfind(
	           "trigger route dependency loop", 0) == 0);
	assert(loop_dependency.steps.empty());
	auto frontier_query = nested_query;
	frontier_query.endpoint = dxx_route::route_endpoint_kind::segment;
	frontier_query.target_segment = 3;
	const auto frontier_plan = dxx_route::plan_route(
	    loop_snapshot, frontier_query);
	assert(frontier_plan.status != dxx_route::route_plan_status::ok);
	assert(frontier_plan.partial_frontier_segment >= 0);
	assert(frontier_plan.partial_frontier_segment != frontier_query.target_segment);
	auto visible_snapshot = triggered_snapshot;
	visible_snapshot.state.segments[0].sides[0].flyable = false;
	visible_snapshot.state.segments[0].sides[0].hard_blocked = true;
	visible_snapshot.topology.walls[0].segment = 1;
	visible_snapshot.topology.walls[0].side = 0;
	visible_snapshot.topology.walls[0].target =
	    visible_snapshot.topology.segments[1].center;
	visible_snapshot.topology.walls[0].shootable_trigger = true;
	const auto visible_sources = dxx_route::discover_trigger_sources(
	    visible_snapshot, source_progress, 1, 0);
	assert(visible_sources.size() == 1);
	test_visibility visible;
	visible.segment = 0;
	visible.wall = 0;
	visible.position = visible_snapshot.topology.segments[0].center;
	dxx_route::route_visibility_query visibility;
	visibility.user = &visible;
	visibility.wall_shootable = wall_shootable;
	test_progress firing_progress;
	visibility.progress_user = &firing_progress;
	visibility.progress = progress_report;
	auto reachable_visible_snapshot = triggered_snapshot;
	reachable_visible_snapshot.topology.walls[0].shootable_trigger = true;
	reachable_visible_snapshot.topology.walls[0].target.value[0] +=
	    LEVEL_METADATA_FIX_SCALE;
	visible.position =
	    reachable_visible_snapshot.topology.segments[0].center;
	const auto reachable_visible_sources = dxx_route::discover_trigger_sources(
	    reachable_visible_snapshot, source_progress, 1, 0);
	const auto reachable_visible_firing =
	    dxx_route::select_trigger_firing_path(
	        reachable_visible_snapshot, planner_query, source_progress,
	        reachable_visible_sources, visibility);
	assert(reachable_visible_firing.found);
	assert(reachable_visible_firing.terminal_segment == 0);
	assert(reachable_visible_firing.terminal_position.value ==
	       visible.position.value);
	assert(reachable_visible_firing.terminal_position.value !=
	       reachable_visible_sources[0].source_position.value);
	assert(reachable_visible_firing.switch_shot_quality ==
	       LEVEL_METADATA_SWITCH_SHOT_CONFIRMED);
	assert(visible.calls >= 2);
	assert(firing_progress.calls >= 2);
	assert(firing_progress.completed == firing_progress.total);
	assert(firing_progress.total > 0);
	test_visibility rejected_visible;
	rejected_visible.wall = 0;
	const auto rejected_visible_firing =
	    dxx_route::select_trigger_firing_path(
	        reachable_visible_snapshot, planner_query, source_progress,
	        reachable_visible_sources,
	        { &rejected_visible, nullptr, wall_shootable });
	assert(!rejected_visible_firing.found);
	dxx_route::route_analysis_budget limited_budget;
	limited_budget.work_limit = reachable_visible_snapshot.topology.segments.size() + 1;
	dxx_route::route_visibility_query limited_visibility;
	limited_visibility.user = &rejected_visible;
	limited_visibility.wall_shootable = wall_shootable;
	limited_visibility.analysis_budget = &limited_budget;
	rejected_visible.calls = 0;
	const auto limited_firing = dxx_route::select_trigger_firing_path(
	    reachable_visible_snapshot, planner_query, source_progress,
	    reachable_visible_sources, limited_visibility);
	assert(!limited_firing.found);
	assert(limited_budget.exhausted);
	assert(limited_budget.work_used == limited_budget.work_limit);
	assert(rejected_visible.calls == 1);
	bool cancel_requested = true;
	dxx_route::route_analysis_budget cancelled_budget;
	cancelled_budget.work_limit = 100;
	cancelled_budget.cancel_user = &cancel_requested;
	cancelled_budget.cancelled = cancel_analysis;
	limited_visibility.analysis_budget = &cancelled_budget;
	rejected_visible.calls = 0;
	const auto cancelled_firing = dxx_route::select_trigger_firing_path(
	    reachable_visible_snapshot, planner_query, source_progress,
	    reachable_visible_sources, limited_visibility);
	assert(!cancelled_firing.found);
	assert(cancelled_budget.was_cancelled);
	assert(cancelled_budget.work_used == 0);
	assert(rejected_visible.calls == 0);
	auto least_cost_snapshot = reachable_visible_snapshot;
	least_cost_snapshot.topology.segments[0].vertices[7].valid = true;
	least_cost_snapshot.topology.segments[0].vertices[7].value = {
		1000 * 65536,
		0,
		0,
	};
	test_visibility least_cost_visible;
	least_cost_visible.wall = 0;
	least_cost_visible.segment = 0;
	least_cost_visible.position.valid = true;
	for (int coordinate = 0; coordinate < 3; ++coordinate)
		least_cost_visible.position.value[coordinate] =
		    (least_cost_snapshot.topology.segments[0].center.value[coordinate] +
		     least_cost_snapshot.topology.segments[0].vertices[7].value[coordinate] *
		         3) /
		    4;
	least_cost_visible.second_segment = 1;
	least_cost_visible.second_position =
	    least_cost_snapshot.topology.segments[1].center;
	const auto least_cost_firing = dxx_route::select_trigger_firing_path(
	    least_cost_snapshot, planner_query, source_progress,
	    reachable_visible_sources,
	    { &least_cost_visible, nullptr, wall_shootable });
	assert(least_cost_firing.found);
	assert(least_cost_firing.terminal_segment == 1);
	assert(least_cost_firing.terminal_position.value ==
	       least_cost_visible.second_position.value);
	auto keyed_shot_snapshot = reachable_visible_snapshot;
	keyed_shot_snapshot.topology.walls.resize(2);
	keyed_shot_snapshot.state.walls.resize(2);
	keyed_shot_snapshot.state.segments[0].sides[0].flyable = false;
	keyed_shot_snapshot.topology.segments[0].sides[0].wall = 1;
	keyed_shot_snapshot.topology.walls[0].segment = 1;
	keyed_shot_snapshot.topology.walls[0].side = 0;
	keyed_shot_snapshot.topology.walls[0].target =
	    keyed_shot_snapshot.topology.segments[1].center;
	keyed_shot_snapshot.topology.walls[0].target.value[0] +=
	    LEVEL_METADATA_FIX_SCALE;
	keyed_shot_snapshot.topology.walls[1].segment = 0;
	keyed_shot_snapshot.topology.walls[1].side = 0;
	keyed_shot_snapshot.state.walls[1].kind =
	    dxx_route::route_wall_kind::door;
	keyed_shot_snapshot.state.walls[1].key =
	    dxx_route::route_key_requirement::blue;
	visible.segment = 0;
	visible.position = keyed_shot_snapshot.topology.segments[0].center;
	visible.second_segment = 1;
	visible.second_position = keyed_shot_snapshot.topology.segments[1].center;
	auto keyed_shot_progress = source_progress;
	keyed_shot_progress.key_mask = 1;
	const auto keyed_shot_search = dxx_route::search_routes(
	    keyed_shot_snapshot, planner_query, keyed_shot_progress, false);
	assert(keyed_shot_search.nodes[1].reachable);
	const auto keyed_shot_path = dxx_route::build_route_path(
	    keyed_shot_search, 1);
	assert(keyed_shot_path.reached);
	assert(keyed_shot_path.segments.size() == 2);
	assert(keyed_shot_path.sides.size() == 1);
	assert(keyed_shot_path.sides[0] == 0);
	const auto keyed_shot_sources = dxx_route::discover_trigger_sources(
	    keyed_shot_snapshot, keyed_shot_progress, 1, 0);
	assert(keyed_shot_sources.size() == 1);
	assert(keyed_shot_sources[0].source_segment == 1);
	const auto conventional_keyed_firing =
	    dxx_route::select_trigger_firing_path(
	        keyed_shot_snapshot, planner_query, keyed_shot_progress,
	        keyed_shot_sources, visibility);
	assert(conventional_keyed_firing.found);
	assert(conventional_keyed_firing.terminal_segment == 1);
	assert(conventional_keyed_firing.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED);
	// A steep shot loses the normal distance comparison. Preferring its keyed
	// room must preserve the visibility evidence for both the shot and its marker
	auto keyed_visible = visible;
	keyed_visible.second_incidence_cosine = -1;
	auto keyed_visibility = visibility;
	keyed_visibility.user = &keyed_visible;
	keyed_visibility.wall_shot_incidence_cosine = wall_shot_incidence_cosine;
	keyed_visibility.approximate_shots = true;
	const auto approximate_keyed_firing = dxx_route::select_trigger_firing_path(
	    keyed_shot_snapshot, planner_query, keyed_shot_progress,
	    keyed_shot_sources, keyed_visibility);
	assert(approximate_keyed_firing.found);
	assert(approximate_keyed_firing.terminal_segment == 1);
	assert(approximate_keyed_firing.switch_shot_incidence_cosine == 0);
	assert(approximate_keyed_firing.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE);
	assert(!approximate_keyed_firing.guidance_candidates.empty());
	assert(approximate_keyed_firing.guidance_candidates.front().quality == LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE);
	keyed_visibility.approximate_shots = false;
	const auto steep_keyed_firing = dxx_route::select_trigger_firing_path(
	    keyed_shot_snapshot, planner_query, keyed_shot_progress,
	    keyed_shot_sources, keyed_visibility);
	assert(steep_keyed_firing.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP);
	keyed_shot_progress.key_mask = 0;
	keyed_shot_snapshot.state.walls[1].key =
	    dxx_route::route_key_requirement::none;
	const auto ordinary_remote_firing =
	    dxx_route::select_trigger_firing_path(
	        keyed_shot_snapshot, planner_query, keyed_shot_progress,
	        keyed_shot_sources, visibility);
	assert(ordinary_remote_firing.found);
	assert(ordinary_remote_firing.terminal_segment == 0);
	auto angle_snapshot = reachable_visible_snapshot;
	angle_snapshot.topology.walls[0].target.value = {
		100 * 65536,
		0,
		0,
	};
	test_visibility angle_visible;
	angle_visible.wall = 0;
	angle_visible.segment = 0;
	angle_visible.position = angle_snapshot.topology.segments[0].center;
	angle_visible.second_segment = 1;
	angle_visible.second_position =
	    angle_snapshot.topology.segments[1].center;
	angle_visible.second_incidence_cosine = 1000;
	dxx_route::route_visibility_query angle_visibility;
	angle_visibility.user = &angle_visible;
	angle_visibility.wall_shootable = wall_shootable;
	angle_visibility.wall_shot_incidence_cosine =
	    wall_shot_incidence_cosine;
	const auto angle_sources = dxx_route::discover_trigger_sources(
	    angle_snapshot, source_progress, 1, 0);
	const auto angle_firing = dxx_route::select_trigger_firing_path(
	    angle_snapshot, planner_query, source_progress, angle_sources,
	    angle_visibility);
	assert(angle_firing.found);
	assert(angle_firing.terminal_segment == 0);
	assert(angle_firing.switch_shot_quality ==
	       LEVEL_METADATA_SWITCH_SHOT_CONFIRMED);
	const auto reachable_visible_dependency =
	    dxx_route::resolve_trigger_dependency(
	        reachable_visible_snapshot, planner_query, source_progress, 1, 0,
	        visibility);
	assert(reachable_visible_dependency.resolved);
	assert(reachable_visible_dependency.steps.size() == 1);
	const auto &reachable_visible_step =
	    reachable_visible_dependency.steps[0];
	assert(reachable_visible_step.activation ==
	       dxx_route::route_activation_kind::shoot_switch);
	assert(reachable_visible_step.segment == 1);
	assert(reachable_visible_step.activation_position.value ==
	       visible.second_position.value);
	assert(reachable_visible_step.aim_position.value ==
	       reachable_visible_snapshot.topology.walls[0].target.value);
	assert(reachable_visible_step.activation_position.value !=
	       reachable_visible_step.aim_position.value);
	assert(reachable_visible_step.switch_shot_quality ==
	       LEVEL_METADATA_SWITCH_SHOT_CONFIRMED);
	assert(!reachable_visible_step.switch_guidance_candidates.empty());
	dxx_route::route_visibility_query approximate_visibility = visibility;
	approximate_visibility.wall_shootable = wall_not_shootable;
	approximate_visibility.wall_potentially_shootable = wall_shootable;
	// Both visibility passes share the same two-segment approach. This budget
	// covers both shot tests and one search, but cannot fund a second search.
	dxx_route::route_analysis_budget approach_budget;
	approach_budget.work_limit = 266;
	approximate_visibility.analysis_budget = &approach_budget;
	const auto approximate_dependency = dxx_route::resolve_trigger_dependency(
	    reachable_visible_snapshot, planner_query, source_progress, 1, 0,
	    approximate_visibility);
	assert(approximate_dependency.resolved);
	assert(!approach_budget.exhausted);
	assert(approximate_dependency.steps.size() == 1);
	assert(approximate_dependency.steps[0].activation ==
	       dxx_route::route_activation_kind::shoot_switch);
	assert(approximate_dependency.steps[0].switch_shot_quality ==
	       LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE);
	assert(!approximate_dependency.steps[0]
	            .switch_guidance_candidates.empty());
	visible.position = visible_snapshot.topology.segments[0].center;
	const auto visible_firing = dxx_route::select_trigger_firing_path(
	    visible_snapshot, planner_query, source_progress, visible_sources,
	    visibility);
	assert(visible_firing.found);
	assert(visible_firing.terminal_segment == 0);
	assert(visible_firing.terminal_position.value == visible.position.value);
	assert(visible_firing.path.reached);
	assert(visible_firing.path.segments.size() == 1);
	auto visible_pass_through_snapshot = visible_snapshot;
	visible_pass_through_snapshot.topology.walls[0].shootable_trigger = false;
	const auto visible_pass_through_sources =
	    dxx_route::discover_trigger_sources(
	        visible_pass_through_snapshot, source_progress, 1, 0);
	const auto visible_pass_through = dxx_route::select_trigger_firing_path(
	    visible_pass_through_snapshot, planner_query, source_progress,
	    visible_pass_through_sources, visibility);
	assert(!visible_pass_through.found);
	auto active_source_progress = source_progress;
	assert(dxx_route::route_progress_apply_trigger(
	    triggered_snapshot, active_source_progress, 0));
	assert(dxx_route::discover_trigger_sources(
	           triggered_snapshot, active_source_progress, 1, 0)
	           .empty());
	source_progress.consumed_one_shot_triggers[0] = 1;
	assert(dxx_route::discover_trigger_sources(
	           triggered_snapshot, source_progress, 1, 0)
	           .empty());
	source_progress.consumed_one_shot_triggers[0] = 0;
	source_progress.fired_triggers[0] = 0;
	source_progress.trigger_in_progress[0] = 1;
	assert(dxx_route::discover_trigger_sources(
	           triggered_snapshot, source_progress, 1, 0)
	           .empty());
	auto disabled_trigger_snapshot = triggered_snapshot;
	disabled_trigger_snapshot.state.triggers[0].disabled = true;
	source_progress.trigger_in_progress[0] = 0;
	assert(dxx_route::discover_trigger_sources(
	           disabled_trigger_snapshot, source_progress, 1, 0)
	           .empty());
	level_metadata_state shared_plan = {};
	level_metadata_unexplored_route shared_unexplored = {};
	route_planner_plan_summary plan_summary = {};
	char plan_problem[96] = {};
	assert(route_planner_plan_view(
	    &view, ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL, -1, &shared_plan,
	    nullptr, &plan_summary, plan_problem, sizeof(plan_problem)));
	assert(plan_problem[0] == '\0');
	assert(plan_summary.endpoint_kind == ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL);
	assert(plan_summary.route_step_count == shared_plan.route_step_count);
	assert(shared_plan.travel_distance > 0.0);
	assert(plan_summary.first_pending_step == 1);
	assert(plan_summary.first_pending_path_segment_count > 0);
	assert(plan_summary.first_pending_path_terminal_segment >= 0);
	assert(route_planner_plan_view(
	    &view, ROUTE_PLANNER_ENDPOINT_SEGMENT, 1, &shared_plan, nullptr,
	    &plan_summary, plan_problem, sizeof(plan_problem)));
	assert(plan_summary.endpoint_kind == ROUTE_PLANNER_ENDPOINT_SEGMENT);
	assert(plan_summary.first_pending_step == 1);
	assert(shared_plan.route_steps[1].kind ==
	       LEVEL_METADATA_ROUTE_BLASTABLE_WALL);
	assert(plan_summary.first_pending_path_terminal_segment == 0);
	assert(route_planner_plan_view(
	    &view, ROUTE_PLANNER_ENDPOINT_UNEXPLORED, -1, &shared_plan,
	    &shared_unexplored, &plan_summary, plan_problem,
	    sizeof(plan_problem)));
	assert(shared_unexplored.component_size > 0);
	assert(shared_unexplored.target_seg >= 0);
	assert(shared_unexplored.waypoint_seg >= 0);
	assert(plan_summary.endpoint_kind == ROUTE_PLANNER_ENDPOINT_UNEXPLORED);
	assert(!route_planner_plan_view(
	    &view, -1, -1, &shared_plan, nullptr, &plan_summary, plan_problem,
	    sizeof(plan_problem)));
	assert(std::string(plan_problem) == "invalid shared route endpoint kind");
	const auto targets = dxx_route::discover_route_targets(first);
	assert(targets.reactor_found);
	assert(targets.reactor.segment == 0);
	assert(targets.bosses.size() == 1);
	assert(targets.bosses[0].segment == 1);
	assert(targets.exits.size() == 1);
	assert(targets.exits[0].segment == 1);
	assert(targets.exits[0].side == 0);
	auto selection_targets = targets.exits;
	auto nearer_exit = targets.exits[0];
	nearer_exit.position = first.topology.segments[1].center;
	selection_targets.push_back(nearer_exit);
	const auto selected_exit = dxx_route::select_route_target(
	    first, planner_query,
	    dxx_route::initial_route_progress_state(first, planner_query),
	    selection_targets);
	assert(selected_exit.found);
	assert(selected_exit.selected_index == 1);
	assert(selected_exit.path.reached);
	assert(selected_exit.path.segments.size() == 2);
	selection_targets[0] = nearer_exit;
	assert(dxx_route::select_route_target(
	           first, planner_query,
	           dxx_route::initial_route_progress_state(first, planner_query),
	           selection_targets)
	           .selected_index == 0);
	auto high_side_exit = nearer_exit;
	high_side_exit.side = 4;
	auto low_side_exit = nearer_exit;
	low_side_exit.side = 1;
	selection_targets = { high_side_exit, low_side_exit };
	assert(dxx_route::select_route_target(
	           first, planner_query,
	           dxx_route::initial_route_progress_state(first, planner_query),
	           selection_targets)
	           .selected_index == 1);
	std::reverse(selection_targets.begin(), selection_targets.end());
	assert(dxx_route::select_route_target(
	           first, planner_query,
	           dxx_route::initial_route_progress_state(first, planner_query),
	           selection_targets)
	           .selected_index == 0);
	auto key_snapshot = first;
	key_snapshot.state.objects[0].kind = dxx_route::route_object_kind::powerup;
	key_snapshot.state.objects[0].key = dxx_route::route_key_requirement::blue;
	key_snapshot.state.objects[0].boss = false;
	key_snapshot.state.objects[0].contains_count = 1;
	key_snapshot.state.objects[0].contains_key = dxx_route::route_key_requirement::gold;
	const auto key_targets = dxx_route::discover_route_targets(key_snapshot);
	assert(key_targets.keys[0].size() == 1);
	assert(!key_targets.keys[0][0].contained);
	assert(key_targets.keys[2].size() == 1);
	assert(key_targets.keys[2][0].contained);
	auto carrier_snapshot = first;
	carrier_snapshot.state.objects[0].boss = false;
	carrier_snapshot.state.objects[0].kind =
	    dxx_route::route_object_kind::robot;
	carrier_snapshot.state.objects[0].key =
	    dxx_route::route_key_requirement::none;
	carrier_snapshot.state.objects[0].contains_count = 1;
	carrier_snapshot.state.objects[0].contains_key =
	    dxx_route::route_key_requirement::blue;
	carrier_snapshot.state.objects[0].segment = 0;
	carrier_snapshot.state.objects[0].position =
	    carrier_snapshot.topology.segments[0].center;
	carrier_snapshot.state.control_center_destroyed = true;
	carrier_snapshot.state.segments[0].sides[0].flyable = false;
	carrier_snapshot.state.segments[0].sides[0].control_center_link = false;
	carrier_snapshot.state.walls[0].kind =
	    dxx_route::route_wall_kind::door;
	carrier_snapshot.state.walls[0].hidden = false;
	carrier_snapshot.state.walls[0].key =
	    dxx_route::route_key_requirement::blue;
	carrier_snapshot.state.walls[0].trigger = -1;
	carrier_snapshot.topology.segments[0].sides[0].opener_walls.clear();
	carrier_snapshot.topology.walls[0].shootable_trigger = false;
	auto carrier_query = planner_query;
	carrier_query.endpoint = dxx_route::route_endpoint_kind::segment;
	carrier_query.target_segment = 1;
	const auto carrier_plan = dxx_route::plan_route(
	    carrier_snapshot, carrier_query);
	assert(carrier_plan.status == dxx_route::route_plan_status::ok);
	const auto carrier_step = std::find_if(
	    carrier_plan.steps.begin(), carrier_plan.steps.end(),
	    [](const dxx_route::route_semantic_step &step) {
		    return step.kind == dxx_route::route_semantic_step_kind::key;
	    });
	assert(carrier_step != carrier_plan.steps.end());
	assert(carrier_step->activation ==
	       dxx_route::route_activation_kind::destroy_key_carrier);
	assert(carrier_step->key_carrier_object == 0);
	assert(carrier_step->label == "Destroy robot carrying blue key");
	const auto fleeing_carrier_snapshot =
	    make_fleeing_carrier_snapshot(true);
	auto fleeing_carrier_query = planner_query;
	fleeing_carrier_query.endpoint =
	    dxx_route::route_endpoint_kind::segment;
	fleeing_carrier_query.target_segment = 2;
	const auto fleeing_carrier_plan = dxx_route::plan_route(
	    fleeing_carrier_snapshot, fleeing_carrier_query);
	assert(fleeing_carrier_plan.status ==
	       dxx_route::route_plan_status::ok);
	assert(fleeing_carrier_plan.steps.size() == 3);
	assert(fleeing_carrier_plan.steps[1].activation ==
	       dxx_route::route_activation_kind::destroy_key_carrier);
	assert(fleeing_carrier_plan.steps[1].path.terminal_segment == 1);
	assert(fleeing_carrier_plan.steps[2].kind ==
	       dxx_route::route_semantic_step_kind::unexplored);
	assert(fleeing_carrier_plan.steps[2].path.segments.front() == 0);
	dxx_route::route_visibility_query opaque_carrier_visibility;
	opaque_carrier_visibility.wall_shootable = wall_not_shootable;
	const auto opaque_carrier_plan = dxx_route::plan_route(
	    fleeing_carrier_snapshot, fleeing_carrier_query, opaque_carrier_visibility);
	assert(opaque_carrier_plan.status == dxx_route::route_plan_status::ok);
	assert(opaque_carrier_plan.steps[2].path.segments.front() == 0);
	auto stationary_carrier_snapshot = fleeing_carrier_snapshot;
	stationary_carrier_snapshot.state.objects[0].fleeing = false;
	const auto stationary_carrier_plan = dxx_route::plan_route(
	    stationary_carrier_snapshot, fleeing_carrier_query);
	assert(stationary_carrier_plan.status !=
	       dxx_route::route_plan_status::ok);
	const auto asymmetric_key_snapshot =
	    make_static_key_asymmetric_return_snapshot();
	auto asymmetric_key_query = planner_query;
	asymmetric_key_query.endpoint = dxx_route::route_endpoint_kind::segment;
	asymmetric_key_query.target_segment = 2;
	test_visibility asymmetric_key_visible;
	asymmetric_key_visible.segment = 0;
	asymmetric_key_visible.wall = 4;
	asymmetric_key_visible.position =
	    asymmetric_key_snapshot.topology.segments[0].center;
	dxx_route::route_visibility_query asymmetric_key_visibility;
	asymmetric_key_visibility.user = &asymmetric_key_visible;
	asymmetric_key_visibility.wall_shootable = wall_shootable;
	const auto asymmetric_key_plan = dxx_route::plan_route(
	    asymmetric_key_snapshot, asymmetric_key_query,
	    asymmetric_key_visibility);
	assert(asymmetric_key_plan.status == dxx_route::route_plan_status::ok);
	assert(asymmetric_key_plan.steps.size() == 4);
	assert(asymmetric_key_plan.steps[1].kind ==
	       dxx_route::route_semantic_step_kind::trigger);
	assert(asymmetric_key_plan.steps[1].trigger == 0);
	assert(asymmetric_key_plan.steps[2].kind ==
	       dxx_route::route_semantic_step_kind::key);
	assert(asymmetric_key_plan.steps[2].key ==
	       dxx_route::route_key_requirement::gold);
	// A keyed door can have a locked approach and a shootable unlocked reverse face
	auto remote_door_snapshot = make_fleeing_carrier_snapshot(false);
	remote_door_snapshot.state.walls[0].locked = true;
	remote_door_snapshot.state.walls[1].locked = false;
	for (int wall : { 0, 1 })
		remote_door_snapshot.state.walls[wall].key = dxx_route::route_key_requirement::blue;
	for (int wall : { 2, 3 })
		remote_door_snapshot.state.walls[wall].key = dxx_route::route_key_requirement::gold;
	auto &gold = remote_door_snapshot.state.objects[0];
	gold.kind = dxx_route::route_object_kind::powerup;
	gold.contains_count = 0;
	gold.contains_key = dxx_route::route_key_requirement::none;
	gold.key = dxx_route::route_key_requirement::gold;
	auto blue = gold;
	blue.segment = 0;
	blue.position = remote_door_snapshot.state.start_position;
	blue.key = dxx_route::route_key_requirement::blue;
	remote_door_snapshot.state.objects.push_back(blue);
	remote_door_snapshot.topology.walls[1].target = remote_door_snapshot.state.objects[0].position;
	auto &firing_vertex = remote_door_snapshot.topology.segments[0].vertices[0];
	firing_vertex = remote_door_snapshot.state.start_position;
	firing_vertex.value[1] += 2 * LEVEL_METADATA_FIX_SCALE;
	test_visibility door_visible;
	door_visible.wall = 1;
	door_visible.segment = 0;
	door_visible.position = remote_door_snapshot.state.start_position;
	door_visible.position.value[1] += LEVEL_METADATA_FIX_SCALE;
	dxx_route::route_visibility_query door_visibility;
	door_visibility.user = &door_visible;
	door_visibility.wall_shootable = wall_shootable;
	const auto remote_door_plan = dxx_route::plan_route(
	    remote_door_snapshot, asymmetric_key_query, door_visibility);
	assert(remote_door_plan.status == dxx_route::route_plan_status::ok);
	assert(remote_door_plan.steps.size() == 5);
	assert(remote_door_plan.steps[1].key == dxx_route::route_key_requirement::blue);
	assert(remote_door_plan.steps[2].wall == 1);
	assert(remote_door_plan.steps[2].activation == dxx_route::route_activation_kind::open_hidden_door);
	assert(remote_door_plan.steps[2].path.terminal_segment == 0);
	assert(remote_door_plan.steps[2].path.terminal_position.value == door_visible.position.value);
	assert(remote_door_plan.steps[3].key == dxx_route::route_key_requirement::gold);
	test_blocked_destination();
	test_door_firing_branch(remote_door_snapshot, asymmetric_key_query);
	test_recessed_door(remote_door_snapshot, asymmetric_key_query);
	test_paired_door_shots(remote_door_snapshot, asymmetric_key_query);
	{
		auto launch = door_visibility;
		launch.wall_shootable = [](void *, int, const dxx_route::route_position &, int) { return 0; };
		launch.guided_route = [](void *, int wall, const int *rooms, int count, guided_missile_route *shot) {
			if (wall != 1 || std::find(rooms, rooms + count, 0) == rooms + count)
				return 0;
			*shot = {};
			shot->wall = wall;
			shot->launch.segment = 0;
			shot->point_count = 1;
			shot->points[0].segment = 1;
			return 1;
		};
		auto locked = remote_door_snapshot;
		locked.state.segments[2].sides[1].exit_trigger = true;
		locked.topology.segments[2].sides[1].center = locked.topology.segments[2].center;
		dxx_route::route_query exit;
		exit.start = locked.state.start_position;
		exit.navigator.radius = LEVEL_METADATA_FIX_SCALE;
		auto plan = [&]() { return dxx_route::plan_route(locked, exit, launch); };
		assert(plan().status != dxx_route::route_plan_status::ok);
		launch.guided_rounds = 1;
		const auto armed = plan();
		assert(armed.status == dxx_route::route_plan_status::ok && armed.steps[2].guided_shot.point_count == 1);
	}
	// A shot from inside the locked room cannot justify entry into that room
	door_visible.segment = 1;
	door_visible.position = remote_door_snapshot.topology.segments[1].center;
	assert(dxx_route::plan_route(remote_door_snapshot, asymmetric_key_query, door_visibility).status !=
	       dxx_route::route_plan_status::ok);
	door_visible.segment = 0;
	door_visible.position = remote_door_plan.steps[2].path.terminal_position;
	remote_door_snapshot.state.walls[1].locked = true;
	assert(dxx_route::plan_route(remote_door_snapshot, asymmetric_key_query, door_visibility).status !=
	       dxx_route::route_plan_status::ok);
	remote_door_snapshot.state.walls[1].locked = false;
	remote_door_snapshot.state.objects[1].segment = 1;
	remote_door_snapshot.state.objects[1].position = remote_door_snapshot.topology.segments[1].center;
	assert(dxx_route::plan_route(remote_door_snapshot, asymmetric_key_query, door_visibility).status !=
	       dxx_route::route_plan_status::ok);
	const auto selected_key = dxx_route::select_key_target(
	    key_snapshot, planner_query,
	    dxx_route::initial_route_progress_state(key_snapshot, planner_query),
	    dxx_route::route_key_requirement::blue, key_targets.keys[0]);
	assert(selected_key.found);
	assert(selected_key.selected_index == 0);
	auto high_object_key = key_targets.keys[0][0];
	high_object_key.object = 9;
	auto low_object_key = high_object_key;
	low_object_key.object = 2;
	std::vector<dxx_route::route_target> key_ties = {
		high_object_key,
		low_object_key,
	};
	assert(dxx_route::select_key_target(
	           key_snapshot, planner_query,
	           dxx_route::initial_route_progress_state(
	               key_snapshot, planner_query),
	           dxx_route::route_key_requirement::blue, key_ties)
	           .selected_index == 1);
	std::reverse(key_ties.begin(), key_ties.end());
	assert(dxx_route::select_key_target(
	           key_snapshot, planner_query,
	           dxx_route::initial_route_progress_state(
	               key_snapshot, planner_query),
	           dxx_route::route_key_requirement::blue, key_ties)
	           .selected_index == 0);
	auto forbidden_key_snapshot = key_snapshot;
	forbidden_key_snapshot.state.walls[0].kind =
	    dxx_route::route_wall_kind::door;
	forbidden_key_snapshot.state.walls[0].hidden = false;
	forbidden_key_snapshot.state.walls[0].key =
	    dxx_route::route_key_requirement::blue;
	forbidden_key_snapshot.state.triggers[0].disabled = true;
	assert(!dxx_route::select_key_target(
	            forbidden_key_snapshot, planner_query,
	            dxx_route::initial_route_progress_state(
	                forbidden_key_snapshot, planner_query),
	            dxx_route::route_key_requirement::blue,
	            key_targets.keys[0])
	            .found);
	assert(first.topology.hash != 0);
	assert(first.state.hash != 0);
	route_snapshot_summary summary = {};
	char summary_problem[96] = {};
	assert(route_snapshot_build_summary(
	    &view, &summary, summary_problem, sizeof(summary_problem)));
	assert(summary_problem[0] == '\0');
	assert(summary.topology_hash == first.topology.hash);
	assert(summary.state_hash == first.state.hash);
	assert(summary.start_hash == first.state.fingerprints.start);
	assert(summary.progression_hash == first.state.fingerprints.progression);
	assert(summary.navigation_hash == first.state.fingerprints.navigation);
	assert(summary.trigger_hash == first.state.fingerprints.triggers);
	assert(summary.object_hash == first.state.fingerprints.objects);
	assert(summary.automap_hash == first.state.fingerprints.automap);
	assert(summary.actor_hash != 0);
	assert(summary.segment_count == 2);
	assert(summary.wall_count == 2);
	assert(summary.trigger_count == 1);
	assert(summary.object_count == 1);
	assert(summary.start_segment == 0);
	const unsigned long long expected_domain_hashes[ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS] = {
		summary.start_hash,
		summary.progression_hash,
		summary.navigation_hash,
		summary.trigger_hash,
		summary.object_hash,
		summary.automap_hash,
	};
	for (int domain = 0; domain < ROUTE_SNAPSHOT_DOMAIN_COUNT; ++domain) {
		unsigned long long domain_hash = 0;
		unsigned int work_units = 0;
		assert(route_snapshot_build_domain_hash(
		    &view, domain, &domain_hash, &work_units));
		if (domain < ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS)
			assert(domain_hash == expected_domain_hashes[domain]);
		assert(work_units > 0);
	}
	// A partial scan view must give the cache the same values as a full snapshot
	auto partial = view;
	partial.wall_keys = nullptr;
	partial.object_type = nullptr;
	partial.object_id = nullptr;
	partial.object_contains_type = nullptr;
	partial.object_contains_id = nullptr;
	dxx_route::route_snapshot partial_snapshot;
	assert(dxx_route::build_route_snapshot(partial, partial_snapshot));
	const auto &partial_object = partial_snapshot.state.objects.front();
	assert(partial_object.type == -1 && partial_object.id == -1);
	assert(partial_object.contains_type == -1 && partial_object.contains_id == -1);
	unsigned long long partial_hash = 0;
	assert(route_snapshot_build_domain_hash(&partial, ROUTE_SNAPSHOT_DOMAIN_OBJECTS, &partial_hash, nullptr));
	assert(partial_hash == partial_snapshot.state.fingerprints.objects);

	assert(route_snapshot_build_domain_hash(&partial, ROUTE_SNAPSHOT_DOMAIN_NAVIGATION, &partial_hash, nullptr));
	assert(partial_hash == partial_snapshot.state.fingerprints.navigation);

	// An incomplete gate with no owners or timer is ignored when building the snapshot
	auto incomplete_view = view;
	incomplete_view.visit_counted_gate_openings = [](void *, void (*visit)(void *, int, int, int, const int *, int), void *context) {
		visit(context, 0, 0, -1, nullptr, 0);
	};
	dxx_route::route_snapshot incomplete_snapshot;
	assert(dxx_route::build_route_snapshot(incomplete_view, incomplete_snapshot));
	assert(incomplete_snapshot.state.counted_gate_openings.empty());
	unsigned long long incomplete_hash = 0;
	assert(route_snapshot_build_domain_hash(&incomplete_view, ROUTE_SNAPSHOT_DOMAIN_OBJECTS, &incomplete_hash, nullptr));
	assert(incomplete_hash == incomplete_snapshot.state.fingerprints.objects);

	auto timed_view = view;
	timed_view.visit_counted_gate_openings = [](void *, void (*visit)(void *, int, int, int, const int *, int), void *context) {
		visit(context, 0, 0, 0, nullptr, 0);
		const int owner = 0;
		visit(context, 0, 0, -1, &owner, 1);
	};
	dxx_route::route_snapshot timed_snapshot;
	assert(dxx_route::build_route_snapshot(timed_view, timed_snapshot));
	assert(timed_snapshot.state.counted_gate_openings.size() == 2);
	assert(timed_snapshot.state.counted_gate_openings.front().owners.empty());
	assert(timed_snapshot.state.counted_gate_openings.back().owners == std::vector<int>{ 0 });
	unsigned long long timed_hash = 0;
	assert(route_snapshot_build_domain_hash(&timed_view, ROUTE_SNAPSHOT_DOMAIN_OBJECTS, &timed_hash, nullptr));
	assert(timed_hash == timed_snapshot.state.fingerprints.objects);

	auto transport_view = view;
	transport_view.contact_transport_destination = [](void *, int wall) { return wall == 0 ? 1 : -1; };
	dxx_route::route_snapshot transport_snapshot;
	assert(dxx_route::build_route_snapshot(transport_view, transport_snapshot));
	unsigned long long contact_hash = 0;
	assert(route_snapshot_build_domain_hash(&transport_view, ROUTE_SNAPSHOT_DOMAIN_NAVIGATION, &contact_hash, nullptr));
	assert(contact_hash == transport_snapshot.state.fingerprints.navigation);
	unsigned long long ordinary_navigation_hash = 0;
	assert(route_snapshot_build_domain_hash(&view, ROUTE_SNAPSHOT_DOMAIN_NAVIGATION, &ordinary_navigation_hash, nullptr));
	assert(contact_hash != ordinary_navigation_hash);
	transport_view.contact_transport_destination = [](void *, int wall) { return wall == 0 ? -2 : -1; };
	unsigned long long uncertain_hash = 0;
	assert(route_snapshot_build_domain_hash(&transport_view, ROUTE_SNAPSHOT_DOMAIN_NAVIGATION, &uncertain_hash, nullptr));
	assert(uncertain_hash != contact_hash);
	auto objective_view = view;
	objective_view.visit_level_objectives = [](void *, void (*visit)(void *, int), void *context) {
		visit(context, 0);
		return 1;
	};
	dxx_route::route_snapshot objective_snapshot;
	assert(dxx_route::build_route_snapshot(objective_view, objective_snapshot, nullptr));
	assert(objective_snapshot.state.independent_objectives && objective_snapshot.state.required_objectives == std::vector<int>{ 0 });
	assert(objective_snapshot.state.fingerprints.objects != first.state.fingerprints.objects);
	for (int domain : { ROUTE_SNAPSHOT_DOMAIN_OBJECTS, ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS }) {
		unsigned long long old_hash = 0, objective_hash = 0;
		assert(route_snapshot_build_domain_hash(&view, domain, &old_hash, nullptr));
		assert(route_snapshot_build_domain_hash(&objective_view, domain, &objective_hash, nullptr) && old_hash != objective_hash);
		if (domain == ROUTE_SNAPSHOT_DOMAIN_OBJECTS)
			assert(objective_hash == objective_snapshot.state.fingerprints.objects);
	}
	auto bound_view = view;
	bound_view.visit_object_removal_openings = [](void *, void (*visit)(void *, int, int, int), void *context) {
		visit(context, 0, 1, 9);
	};
	dxx_route::route_snapshot bound_snapshot;
	assert(dxx_route::build_route_snapshot(bound_view, bound_snapshot, nullptr));
	assert(bound_snapshot.topology.hash == first.topology.hash && bound_snapshot.state.hash != first.state.hash);
	assert(bound_snapshot.state.fingerprints.objects != first.state.fingerprints.objects);
	for (int domain : { ROUTE_SNAPSHOT_DOMAIN_OBJECTS, ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS }) {
		unsigned long long bound_hash = 0, unbound_hash = 0;
		assert(route_snapshot_build_domain_hash(&bound_view, domain, &bound_hash, nullptr));
		assert(route_snapshot_build_domain_hash(&view, domain, &unbound_hash, nullptr));
		assert(bound_hash != unbound_hash);
		if (domain == ROUTE_SNAPSHOT_DOMAIN_OBJECTS)
			assert(bound_hash == bound_snapshot.state.fingerprints.objects);
	}
	unsigned long long stationary_boss_hash = 0;
	unsigned long long moved_boss_hash = 0;
	unsigned long long dead_boss_hash = 0;
	assert(route_snapshot_build_domain_hash(
	    &view, ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS,
	    &stationary_boss_hash, nullptr));
	level.object_segment = 0;
	view = make_view(level);
	assert(route_snapshot_build_domain_hash(
	    &view, ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS,
	    &moved_boss_hash, nullptr));
	assert(moved_boss_hash == stationary_boss_hash);
	for (int audit = 0; audit < 100; ++audit) {
		level.object_segment = audit & 1;
		view = make_view(level);
		assert(route_snapshot_build_domain_hash(
		    &view, ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS,
		    &moved_boss_hash, nullptr));
		assert(moved_boss_hash == stationary_boss_hash);
	}
	level.object_flags |= view.obj_flag_should_be_dead;
	view = make_view(level);
	assert(route_snapshot_build_domain_hash(
	    &view, ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS,
	    &dead_boss_hash, nullptr));
	assert(dead_boss_hash != stationary_boss_hash);
	level.object_segment = 1;
	level.object_flags = 82;
	view = make_view(level);
	test_level wider_navigator = level;
	wider_navigator.navigator_radius++;
	auto wider_navigator_view = make_view(wider_navigator);
	route_snapshot_summary wider_navigator_summary = {};
	assert(route_snapshot_build_summary(
	    &wider_navigator_view, &wider_navigator_summary, summary_problem,
	    sizeof(summary_problem)));
	assert(wider_navigator_summary.state_hash == summary.state_hash);
	assert(wider_navigator_summary.navigation_hash == summary.navigation_hash);
	assert(wider_navigator_summary.actor_hash != summary.actor_hash);
	unsigned long long wallless_access_hash = 0;
	unsigned long long flyable_access_hash = 0;
	level.wallless = 1;
	level.hard_blocked = 0;
	level.control_center_link = 0;
	level.exit_trigger = 0;
	view = make_view(level);
	assert(route_snapshot_build_domain_hash(
	    &view,
	    ROUTE_SNAPSHOT_DOMAIN_NAVIGATION_ACCESS,
	    &wallless_access_hash,
	    nullptr));
	level.flyable = 1;
	view = make_view(level);
	assert(route_snapshot_build_domain_hash(
	    &view,
	    ROUTE_SNAPSHOT_DOMAIN_NAVIGATION_ACCESS,
	    &flyable_access_hash,
	    nullptr));
	assert(wallless_access_hash == flyable_access_hash);
	level.flyable = 0;
	level.wallless = 0;
	level.hard_blocked = 1;
	level.control_center_link = 1;
	level.exit_trigger = 1;
	view = make_view(level);

	assert(dxx_route::build_route_snapshot(view, repeated, nullptr));
	assert(repeated.topology.hash == first.topology.hash);
	assert(repeated.state.hash == first.state.hash);
	assert(repeated.state.fingerprints.automap ==
	       first.state.fingerprints.automap);
	level.wall_opening = 1;
	view = make_view(level);
	dxx_route::route_snapshot opening_state;
	assert(dxx_route::build_route_snapshot(view, opening_state, nullptr));
	assert(opening_state.state.walls[0].opened);
	assert(opening_state.state.fingerprints.navigation !=
	       first.state.fingerprints.navigation);
	level.wall_opening = 0;

	level.explored[1] = 1;
	view = make_view(level);
	dxx_route::route_snapshot automap_changed;
	assert(dxx_route::build_route_snapshot(view, automap_changed, nullptr));
	assert(automap_changed.state.fingerprints.automap !=
	       first.state.fingerprints.automap);
	assert(automap_changed.state.fingerprints.navigation ==
	       first.state.fingerprints.navigation);
	assert(automap_changed.state.fingerprints.progression ==
	       first.state.fingerprints.progression);
	assert(automap_changed.state.fingerprints.triggers ==
	       first.state.fingerprints.triggers);
	assert(automap_changed.state.fingerprints.objects ==
	       first.state.fingerprints.objects);
	assert(automap_changed.state.fingerprints.start ==
	       first.state.fingerprints.start);
	level.flyable = 1;
	level.wall_flags = 5;
	level.trigger_flags = 4;
	level.object_segment = 0;
	level.key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	view = make_view(level);
	dxx_route::route_snapshot changed_state;
	assert(dxx_route::build_route_snapshot(view, changed_state, nullptr));
	assert(changed_state.topology.hash == first.topology.hash);
	assert(changed_state.state.hash != first.state.hash);
	assert(changed_state.state.triggers[0].disabled);
	assert(changed_state.state.walls[0].locked);
	assert(changed_state.state.walls[0].opened);

	/* A shadow mismatch fixture carries mutable normalized state and refers to
	 * immutable level geometry only by its stable topology hash. */
	dxx_route::route_replay_fixture replay_fixture;
	assert(dxx_route::build_route_replay_fixture(
	    view, replay_fixture, &problem));
	assert(replay_fixture.topology_hash == changed_state.topology.hash);
	dxx_route::route_snapshot replayed_state;
	assert(dxx_route::apply_route_replay_fixture(
	    replay_fixture, first.topology, replayed_state, &problem));
	assert(problem.empty());
	assert(replayed_state.state.hash == changed_state.state.hash);
	assert(replayed_state.state.fingerprints.navigation ==
	       changed_state.state.fingerprints.navigation);
	dxx_route::route_query replay_query;
	replay_query.endpoint = dxx_route::route_endpoint_kind::end_of_level;
	replay_query.start = changed_state.state.start_position;
	replay_query.progression.key_mask = changed_state.state.key_mask;
	replay_query.navigator.radius = replay_fixture.navigator_radius;
	const auto changed_plan =
	    dxx_route::plan_route(changed_state, replay_query);
	const auto replayed_plan =
	    dxx_route::plan_route(replayed_state, replay_query);
	assert(changed_plan.status == replayed_plan.status);
	assert(changed_plan.steps.size() == replayed_plan.steps.size());
	for (std::size_t step = 0; step < changed_plan.steps.size(); ++step) {
		assert(changed_plan.steps[step].kind == replayed_plan.steps[step].kind);
		assert(changed_plan.steps[step].segment ==
		       replayed_plan.steps[step].segment);
		assert(changed_plan.steps[step].side == replayed_plan.steps[step].side);
		assert(changed_plan.steps[step].wall == replayed_plan.steps[step].wall);
		assert(changed_plan.steps[step].trigger ==
		       replayed_plan.steps[step].trigger);
	}
	const std::string replay_json =
	    dxx_route::serialize_route_replay_fixture(replay_fixture);
	assert(replay_json.find("\n  \"segments\": [\n") !=
	       std::string::npos);
	assert(replay_json.find("\"progression_objects\"") !=
	       std::string::npos);
	route_snapshot_clear_replay_fixture();
	assert(route_snapshot_get_replay_fixture_json() == nullptr);
	assert(route_snapshot_capture_replay_fixture(&view));
	assert(std::string(route_snapshot_get_replay_fixture_json()) ==
	       replay_json);
	route_snapshot_clear_replay_fixture();
	auto wrong_topology_fixture = replay_fixture;
	wrong_topology_fixture.topology_hash++;
	assert(!dxx_route::apply_route_replay_fixture(
	    wrong_topology_fixture, first.topology, replayed_state, &problem));
	assert(problem == "route replay fixture topology mismatch");

	auto project_current_state = [](
	                                 test_level &candidate,
	                                 route_snapshot_summary &projected_summary,
	                                 guidebot_route_decision &projected_decision) {
		auto candidate_view = make_view(candidate);
		level_metadata_state projected_plan = {};
		route_planner_plan_summary projected_plan_summary = {};
		char projected_problem[96] = {};
		assert(route_snapshot_build_summary(
		    &candidate_view, &projected_summary, projected_problem,
		    sizeof(projected_problem)));
		assert(route_planner_plan_view(
		    &candidate_view, ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL, -1,
		    &projected_plan, nullptr, &projected_plan_summary,
		    projected_problem, sizeof(projected_problem)));
		assert(guidebot_route_decision_project(
		    &projected_plan, &projected_plan_summary, &projected_summary, 2, -1,
		    &projected_decision));
	};

	/* Activating an objective before it is selected and selecting it before
	 * activation must converge once the live door, trigger, key, and carrier
	 * states agree. Repeated activation and a door open-close cycle are inert. */
	test_level activate_before_selection;
	activate_before_selection.explored[1] = 1;
	activate_before_selection.flyable = 1;
	activate_before_selection.wall_flags = 5;
	activate_before_selection.key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	activate_before_selection.trigger_flags = 4;
	activate_before_selection.object_segment = 0;
	activate_before_selection.object_flags = 83;
	activate_before_selection.object_contains_type = 90;
	activate_before_selection.object_contains_id = 100;
	activate_before_selection.object_contains_count = 1;
	activate_before_selection.object_boss = 0;
	route_snapshot_summary activate_first_summary = {};
	guidebot_route_decision activate_first_decision = {};
	project_current_state(
	    activate_before_selection, activate_first_summary,
	    activate_first_decision);

	test_level select_before_activation;
	select_before_activation.object_contains_type = 90;
	select_before_activation.object_contains_id = 100;
	select_before_activation.object_contains_count = 1;
	select_before_activation.object_boss = 0;
	route_snapshot_summary selected_summary = {};
	guidebot_route_decision selected_decision = {};
	project_current_state(
	    select_before_activation, selected_summary, selected_decision);
	select_before_activation.trigger_flags = 4;
	select_before_activation.trigger_flags = 4;
	select_before_activation.wall_opening = 1;
	select_before_activation.wall_opening = 0;
	select_before_activation.explored[1] = 1;
	select_before_activation.flyable = 1;
	select_before_activation.wall_flags = 5;
	select_before_activation.key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	select_before_activation.object_segment = 0;
	select_before_activation.object_flags = 83;
	route_snapshot_summary select_first_summary = {};
	guidebot_route_decision select_first_decision = {};
	project_current_state(
	    select_before_activation, select_first_summary,
	    select_first_decision);

	assert(selected_summary.state_hash != select_first_summary.state_hash);
	assert(activate_first_summary.state_hash == select_first_summary.state_hash);
	assert(activate_first_summary.start_hash == select_first_summary.start_hash);
	assert(activate_first_summary.progression_hash ==
	       select_first_summary.progression_hash);
	assert(activate_first_summary.navigation_hash ==
	       select_first_summary.navigation_hash);
	assert(activate_first_summary.trigger_hash ==
	       select_first_summary.trigger_hash);
	assert(activate_first_summary.object_hash ==
	       select_first_summary.object_hash);
	assert(activate_first_summary.automap_hash ==
	       select_first_summary.automap_hash);
	assert(activate_first_summary.actor_hash == select_first_summary.actor_hash);
	assert(guidebot_route_decision_semantic_equal(
	    &activate_first_decision, &select_first_decision));
	assert(guidebot_route_decision_guidance_equal(
	    &activate_first_decision, &select_first_decision));
	assert(activate_first_decision.input_hash ==
	       select_first_decision.input_hash);
	assert(activate_first_decision.decision_hash ==
	       select_first_decision.decision_hash);

	guidebot_route_decision reference_decision = {};
	route_snapshot_summary reference_summary = {};
	std::mt19937 mutation_random(0x20d2u);
	std::vector<int> mutation_order = { 0, 1, 2, 3, 4, 5, 6, 7, 8 };
	for (int permutation = 0; permutation < 32; ++permutation) {
		test_level permuted_level;
		permuted_level.wall_opening = 1;
		permuted_level.object_contains_type = 90;
		permuted_level.object_contains_id = 100;
		permuted_level.object_contains_count = 1;
		permuted_level.object_boss = 0;
		std::shuffle(
		    mutation_order.begin(), mutation_order.end(), mutation_random);
		for (const int mutation : mutation_order) {
			switch (mutation) {
				case 0: permuted_level.explored[1] = 1; break;
				case 1: permuted_level.flyable = 1; break;
				case 2: permuted_level.wall_flags = 5; break;
				case 3: permuted_level.wall_opening = 0; break;
				case 4:
					permuted_level.key_mask =
					    LEVEL_METADATA_KEY_MASK_BLUE;
					break;
				case 5: permuted_level.trigger_flags = 4; break;
				case 6: permuted_level.object_segment = 0; break;
				case 7: permuted_level.trigger_flags = 4; break;
				case 8: permuted_level.object_flags = 83; break;
			}
		}
		auto permuted_view = make_view(permuted_level);
		level_metadata_state permuted_plan = {};
		route_planner_plan_summary permuted_plan_summary = {};
		route_snapshot_summary permuted_summary = {};
		guidebot_route_decision permuted_decision = {};
		char permuted_problem[96] = {};

		assert(route_snapshot_build_summary(
		    &permuted_view, &permuted_summary, permuted_problem,
		    sizeof(permuted_problem)));
		assert(route_planner_plan_view(
		    &permuted_view, ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL, -1,
		    &permuted_plan, nullptr, &permuted_plan_summary,
		    permuted_problem, sizeof(permuted_problem)));
		assert(guidebot_route_decision_project(
		    &permuted_plan, &permuted_plan_summary, &permuted_summary, 2,
		    -1, &permuted_decision));
		if (permutation == 0) {
			reference_summary = permuted_summary;
			reference_decision = permuted_decision;
		} else {
			assert(permuted_summary.state_hash ==
			       reference_summary.state_hash);
			assert(permuted_summary.start_hash ==
			       reference_summary.start_hash);
			assert(permuted_summary.progression_hash ==
			       reference_summary.progression_hash);
			assert(permuted_summary.navigation_hash ==
			       reference_summary.navigation_hash);
			assert(permuted_summary.trigger_hash ==
			       reference_summary.trigger_hash);
			assert(permuted_summary.object_hash ==
			       reference_summary.object_hash);
			assert(permuted_summary.automap_hash ==
			       reference_summary.automap_hash);
			assert(permuted_summary.actor_hash ==
			       reference_summary.actor_hash);
			assert(guidebot_route_decision_semantic_equal(
			    &permuted_decision, &reference_decision));
			assert(guidebot_route_decision_guidance_equal(
			    &permuted_decision, &reference_decision));
			assert(permuted_decision.input_hash ==
			       reference_decision.input_hash);
			assert(permuted_decision.decision_hash ==
			       reference_decision.decision_hash);
		}
	}

	/* One current state must produce the same guidance through cold planning,
	 * prepared-plan certification, a decoded cache record, and an explicit
	 * full-planner fallback. */
	test_level convergence_level;
	auto convergence_view = make_view(convergence_level);
	level_metadata_state cold_plan = {};
	route_planner_plan_summary cold_plan_summary = {};
	route_snapshot_summary convergence_summary = {};
	guidebot_route_decision cold_decision = {};
	char convergence_problem[96] = {};
	assert(route_snapshot_build_summary(
	    &convergence_view, &convergence_summary, convergence_problem,
	    sizeof(convergence_problem)));
	assert(route_planner_plan_view(
	    &convergence_view, ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL, -1,
	    &cold_plan, nullptr, &cold_plan_summary, convergence_problem,
	    sizeof(convergence_problem)));
	assert(guidebot_route_decision_project(
	    &cold_plan, &cold_plan_summary, &convergence_summary, 2, -1,
	    &cold_decision));

	static guidebot_route_certifier_workspace certifier_workspace = {};
	level_metadata_state certified_plan = {};
	route_planner_plan_summary certified_plan_summary = {};
	guidebot_route_validity_certificate certificate = {};
	guidebot_route_certifier_summary certifier_summary = {};
	guidebot_route_decision certified_decision = {};
	assert(guidebot_route_certify_current_state(
	    &convergence_view, &cold_plan, &cold_plan_summary,
	    &certifier_workspace, &certified_plan, &certified_plan_summary,
	    &certificate, &certifier_summary));
	assert(guidebot_route_decision_project(
	    &certified_plan, &certified_plan_summary, &convergence_summary, 2, -1,
	    &certified_decision));
	assert(guidebot_route_decision_semantic_equal(
	    &cold_decision, &certified_decision));
	assert(guidebot_route_decision_guidance_equal(
	    &cold_decision, &certified_decision));

	route_analysis_cache_key convergence_key = {};
	assert(route_analysis_cache_make_key(
	    ROUTE_ANALYSIS_CACHE_GENERATION, ROUTE_ANALYSIS_CACHE_GAME_D2,
	    0x20d2, &convergence_summary, &convergence_key));
	std::vector<unsigned char> convergence_record(
	    route_analysis_cache_record_size());
	assert(route_analysis_cache_encode(
	    &convergence_key, &cold_plan, &cold_plan_summary,
	    convergence_record.data(), convergence_record.size()));
	level_metadata_state cached_plan = {};
	route_planner_plan_summary cached_plan_summary = {};
	assert(route_analysis_cache_decode(
	    &convergence_key, convergence_record.data(),
	    convergence_record.size(), &cached_plan, &cached_plan_summary));
	level_metadata_state cached_certified_plan = {};
	route_planner_plan_summary cached_certified_summary = {};
	guidebot_route_decision cached_decision = {};
	assert(guidebot_route_certify_current_state(
	    &convergence_view, &cached_plan, &cached_plan_summary,
	    &certifier_workspace, &cached_certified_plan,
	    &cached_certified_summary, &certificate, &certifier_summary));
	assert(guidebot_route_decision_project(
	    &cached_certified_plan, &cached_certified_summary,
	    &convergence_summary, 2, -1, &cached_decision));
	assert(guidebot_route_decision_semantic_equal(
	    &cold_decision, &cached_decision));
	assert(guidebot_route_decision_guidance_equal(
	    &cold_decision, &cached_decision));

	level_metadata_state fallback_plan = {};
	route_planner_plan_summary fallback_plan_summary = {};
	guidebot_route_decision fallback_decision = {};
	assert(route_planner_plan_view(
	    &convergence_view, ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL, -1,
	    &fallback_plan, nullptr, &fallback_plan_summary,
	    convergence_problem, sizeof(convergence_problem)));
	assert(guidebot_route_decision_project(
	    &fallback_plan, &fallback_plan_summary, &convergence_summary, 2, -1,
	    &fallback_decision));
	assert(guidebot_route_decision_semantic_equal(
	    &cold_decision, &fallback_decision));
	assert(guidebot_route_decision_guidance_equal(
	    &cold_decision, &fallback_decision));

	dxx_route::route_query query;
	query.endpoint = dxx_route::route_endpoint_kind::unexplored;
	query.start = changed_state.state.start_position;
	query.progression.key_mask = changed_state.state.key_mask;
	query.navigator.companion = true;
	query.navigator.respects_buddy_proof_walls = true;
	assert(query.endpoint == dxx_route::route_endpoint_kind::unexplored);
	assert(query.progression.key_mask == LEVEL_METADATA_KEY_MASK_BLUE);
	assert(query.navigator.companion);

	level.child = -1;
	view = make_view(level);
	dxx_route::route_snapshot changed_topology;
	assert(dxx_route::build_route_snapshot(view, changed_topology, nullptr));
	assert(changed_topology.topology.hash != first.topology.hash);

	view.num_segments = 0;
	assert(!dxx_route::build_route_snapshot(view, changed_topology, &problem));
	assert(problem == "invalid route snapshot segment count");

	view = make_view(level);
	view.segment_child = nullptr;
	assert(!dxx_route::build_route_snapshot(view, changed_topology, &problem));
	assert(problem == "route snapshot requires segment adjacency");
	assert(!route_snapshot_build_summary(
	    &view, &summary, summary_problem, sizeof(summary_problem)));
	assert(std::string(summary_problem) ==
	       "route snapshot requires segment adjacency");

	puts("route snapshot tests passed");
	return 0;
}
