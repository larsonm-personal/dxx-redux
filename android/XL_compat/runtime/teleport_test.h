#include "geometry.h"
#include "route_wall_action.h"
#include "route_transport.h"

static void check_continuation_inputs()
{
	require(Num_walls > 0 && Num_triggers > 0, "Continuation fixture needs a wall and trigger");
	const int wall_count = Num_walls, trigger_count = Num_triggers;
	const auto type = Triggers[0].type;
	const auto key = Walls[0].keys;
	Num_triggers = Num_walls = 1;
	Triggers[0].type = 14;
	Walls[0].keys = KEY_NONE;
	const bool isolated = xl_route_continuation_available();
	Walls[0].keys = KEY_RED;
	const bool keyed = xl_route_continuation_available();
	Walls[0].keys = KEY_NONE;
	Triggers[0].type = TT_EXIT;
	const bool ordinary = xl_route_continuation_available();
	Triggers[0].type = TT_SECRET_EXIT;
	const bool secret = xl_route_continuation_available();
	Triggers[0].type = type;
	Walls[0].keys = key;
	Num_walls = wall_count;
	Num_triggers = trigger_count;
	require(!isolated && keyed && ordinary && secret, "XL continuation prerequisite mismatch");
}

static void check_compound_transport_source(int wall)
{
	const int root = Num_triggers;
	require(root + 3 < MAX_TRIGGERS && root + 3 < 255 && Num_walls >= 3, "compound transport fixture lacks three free triggers or walls");
	const int first = wall == 0 ? 1 : 0;
	const int second = wall <= 1 ? 2 : 1;
	const int walls[] = { wall, first, second };
	const auto saved_root = Walls[wall].trigger;
	const auto saved_travel = Walls[first].trigger;
	const auto saved_spawn = Walls[second].trigger;
	const auto restore = [&] {
		Walls[wall].trigger = saved_root;
		Walls[first].trigger = saved_travel;
		Walls[second].trigger = saved_spawn;
		Num_triggers = root;
	};
	Num_triggers += 3;
	for (int i = 0; i < 3; ++i) {
		Triggers[root + i] = {};
		Triggers[root + i].time = -1;
		Walls[walls[i]].trigger = root + i;
	}
	auto &master = Triggers[root], &travel = Triggers[root + 1], &spawn = Triggers[root + 2];
	master.type = 31;
	master.num_links = 2;
	for (int i = 0; i < 2; ++i) {
		master.seg[i] = Walls[walls[i + 1]].segnum;
		master.side[i] = Walls[walls[i + 1]].sidenum;
	}
	travel.type = 14;
	spawn.type = 28;
	travel.num_links = spawn.num_links = 1;
	travel.seg[0] = spawn.seg[0] = 1;
	travel.side[0] = spawn.side[0] = 0;
	int opening = -1, disabled = -1;
	require(xl_route_contact_master_transport_trigger(wall, &opening, &disabled, nullptr, 0) == root + 1 &&
	            opening == -1 && disabled == -1,
	        "compound source lost its native teleport child");
	require(xl_route_scan_contact_destination(wall) == 1, "compound source lost its repeatable fixed arrival");
	unsigned char observed[MAX_TRIGGERS]{};
	require(xl_route_live_contact_destination(wall, observed) == 1 &&
	            observed[root] && observed[root + 1] && observed[root + 2],
	        "live crossing lost a compound trigger dependency");
	travel.flags = TF_DISABLED;
	require(xl_route_live_contact_destination(wall, observed) == -2, "disabled child still gave a landing");
	travel.flags = 0;
	require(xl_route_live_contact_destination(wall, observed) == 1, "restored child did not restore the landing");
	spawn.side[0] = 6;
	require(xl_route_contact_master_transport_trigger(wall, &opening, &disabled, nullptr, 0) < 0,
	        "invalid native spawn marker was accepted");
	spawn.side[0] = 0;
	travel.time = 1000;
	require(xl_route_live_contact_destination(wall, observed) == -2, "live crossing trusted a delayed arrival");
	require(xl_route_contact_master_transport_trigger(wall, &opening, &disabled, nullptr, 0) < 0,
	        "delayed teleport was projected as an immediate arrival");
	restore();
}

static void teleport_route_controls(trigger &action, int source, int side)
{
	using namespace dxx_route;
	const auto original = action;
	int rooms[5];
	for (int room = 0, found = 0; found < 5; ++room)
		if (room != source)
			rooms[found++] = room;
	const int child = rooms[0], first = rooms[1], second = rooms[2], exit = rooms[3], countdown = rooms[4];

	route_snapshot snapshot;
	snapshot.state.start_segment = source;
	snapshot.topology.segments.resize(Num_segments);
	snapshot.state.segments.resize(Num_segments);
	for (int room : { source, child, first, second, exit, countdown })
		snapshot.topology.segments[room].center = { { room << 16, 0, 0 }, true };
	snapshot.state.start_position = snapshot.topology.segments[source].center;
	const auto connect = [&](int from, int out, int to, int in) {
		auto &edge = snapshot.topology.segments[from].sides[out];
		edge.child = to;
		edge.reverse_side = in;
		edge.center = snapshot.topology.segments[from].center;
		snapshot.state.segments[from].sides[out].flyable = true;
	};
	connect(source, side, child, 0);
	connect(child, 0, source, side);
	connect(first, 0, exit, 0);
	connect(exit, 0, first, 0);
	connect(second, 0, exit, 1);
	connect(exit, 1, second, 0);

	action.seg[0] = first;
	action.seg[1] = second;
	route_query query;
	const auto search = search_routes(snapshot, query, false);
	unsigned int before, after;
	d_rand_get_state(&before);
	const auto open = xl_route_find_transport(snapshot, query, search, exit, -1);
	require(open.transport.segment == source && open.transport.side == side &&
	            open.transport.action.landings.size() == 2 && !open.transport.toward_countdown,
	        "a passable source with two useful native landings must be planned");
	d_rand_get_state(&after);
	require(before == after, "route planning consumed simulation RNG before native contact");

	query.navigator.blocked_entry_sides.resize(Num_segments);
	query.navigator.blocked_entry_sides[source] = 1u << side;
	require(xl_route_find_transport(snapshot, query, search, exit, -1).transport.segment < 0,
	        "route planned a transport through a blocked source face");
	query.navigator.blocked_entry_sides[source] = 0;
	snapshot.topology.segments[second].sides[0] = {};
	require(xl_route_find_transport(snapshot, query, search, exit, -1).transport.segment < 0,
	        "route ignored a native landing without an onward path");

	snapshot.topology.segments[first].sides[0] = {};
	// A countdown reachable from only one landing is no safer than an
	// exit reachable from only one. Keep the two search origins distinct
	connect(first, 1, countdown, 0);
	connect(countdown, 0, first, 1);
	require(xl_route_find_transport(snapshot, query, search, exit, countdown).transport.segment < 0,
	        "route reused the first landing's countdown at the second");
	connect(second, 1, countdown, 1);
	connect(countdown, 1, second, 1);
	const auto toward = xl_route_find_transport(snapshot, query, search, exit, countdown);
	require(toward.transport.segment == source && toward.transport.toward_countdown &&
	            snapshot.state.start_segment == source && !snapshot.state.control_center_destroyed,
	        "countdown approach changed the live start or reactor");
	action = original;
}

static void teleport_chain_controls(trigger &first_action, int first_source, int first_side)
{
	using namespace dxx_route;
	int second_wall = -1;
	for (int wall = 1; wall < Num_walls; ++wall) {
		const auto &candidate = Walls[wall];
		if (candidate.segnum >= 0 && candidate.segnum < Num_segments && candidate.segnum != first_source &&
		    candidate.sidenum >= 0 && candidate.sidenum < 6 && Segments[candidate.segnum].sides[candidate.sidenum].wall_num == wall) {
			second_wall = wall;
			break;
		}
	}
	require(second_wall >= 0 && Num_triggers < MAX_TRIGGERS && Num_triggers < 255 && Num_segments >= 8,
	        "chained teleport fixture needs another source face and trigger slot");
	const int second_trigger = Num_triggers++;
	const auto original_first = first_action;
	const auto original_second = Triggers[second_trigger];
	const auto saved_wall_trigger = Walls[second_wall].trigger;
	const int second_source = Walls[second_wall].segnum, second_side = Walls[second_wall].sidenum;
	Walls[second_wall].trigger = static_cast<sbyte>(second_trigger);
	int rooms[6];
	for (int room = 0, count = 0; count < 6; ++room)
		if (room != first_source && room != second_source)
			rooms[count++] = room;
	const int start = rooms[0], first_child = rooms[1], other_landing = rooms[2];
	const int second_child = rooms[3], exit = rooms[4], stranded = rooms[5];
	first_action.num_links = 2;
	first_action.seg[0] = second_source;
	first_action.seg[1] = other_landing;
	Triggers[second_trigger] = first_action;
	Triggers[second_trigger].num_links = 1;
	Triggers[second_trigger].seg[0] = exit;

	route_snapshot snapshot;
	snapshot.state.start_segment = start;
	snapshot.topology.segments.resize(Num_segments);
	snapshot.state.segments.resize(Num_segments);
	for (int room : { start, first_source, first_child, second_source, other_landing, second_child, exit, stranded })
		snapshot.topology.segments[room].center = { { room << 16, 0, 0 }, true };
	snapshot.state.start_position = snapshot.topology.segments[start].center;
	const auto connect = [&](int from, int out, int to, int in) {
		auto &edge = snapshot.topology.segments[from].sides[out];
		edge.child = to;
		edge.reverse_side = in;
		edge.center = snapshot.topology.segments[from].center;
		snapshot.state.segments[from].sides[out].flyable = true;
	};
	connect(start, 2, first_source, (first_side + 1) % 6);
	connect(first_source, (first_side + 1) % 6, start, 2);
	connect(first_source, first_side, first_child, 0);
	connect(first_child, 0, first_source, first_side);
	connect(other_landing, 0, second_source, (second_side + 1) % 6);
	connect(second_source, (second_side + 1) % 6, other_landing, 0);
	connect(second_source, second_side, second_child, 0);
	connect(second_child, 0, second_source, second_side);
	route_query query;
	const auto search = search_routes(snapshot, query, false);
	const auto select = [&] { return xl_route_find_transport(snapshot, query, search, exit, -1).transport; };
	unsigned before, after;
	d_rand_get_state(&before);
	const auto chain = select();
	d_rand_get_state(&after);
	require(chain.segment == first_source && chain.side == first_side && chain.approach_side == 2 &&
	            chain.action.landings.size() == 2 && !chain.toward_countdown,
	        "both native landings must support the second transport and the first physical approach");
	require(before == after, "transport chain planning consumed simulation RNG");
	first_action.seg[1] = stranded;
	require(select().segment < 0, "a chained transport ignored its stranded landing");
	first_action.seg[1] = other_landing;
	Triggers[second_trigger].seg[0] = start;
	require(select().segment < 0, "a transport cycle was treated as an exit route");
	Triggers[second_trigger].seg[0] = exit;
	query.navigator.blocked_entry_sides.resize(Num_segments);
	query.navigator.blocked_entry_sides[second_source] = 1u << second_side;
	require(select().segment < 0, "a chained transport used a blocked second source");
	require(xl_wall_trigger(0, ConsoleObject - Objects, 0) == 0 &&
	            (ConsoleObject->segnum == second_source || ConsoleObject->segnum == other_landing),
	        "chained transport planning disagreed with native first dispatch");
	require(xl_wall_trigger(second_trigger, ConsoleObject - Objects, 0) == 0 && ConsoleObject->segnum == exit,
	        "chained transport planning disagreed with native second dispatch");
	d_rand_set_state(before);
	first_action = original_first;
	Triggers[second_trigger] = original_second;
	--Num_triggers;
	Walls[second_wall].trigger = saved_wall_trigger;
	xl_wall_trigger_reset();
	std::cout << "XL chained transport and stranded or cyclic arrival controls passed\n";
}

// Dispatch controls on original geometry; source admission is tested separately
static int teleport_test(int argc, char **argv)
{
	try {
		char error[256] = {};
		require(init_headless_metadata_runtime(argc, argv, error, sizeof(error)), error);
		require(mount_extra_dir(find_arg_value(argc, argv, "-extra-dir"), error, sizeof(error)), error);
		require(load_base_mission("neptunxl", error, sizeof(error)), error);
		std::strcpy(Players[Player_num].callsign, "XLTest");
		input_demo_set_skip_level_intro(1);
		StartNewGame(1);
		require(xl_preview_pilot_active() && Num_triggers > 0 && Num_walls > 0, "teleport controls need loaded XL geometry");
		const int player = ConsoleObject - Objects;
		const auto original = *ConsoleObject;
		const auto old_trigger = Triggers[0];
		Triggers[0] = {};
		auto &trigger = Triggers[0];
		trigger.type = 14;
		trigger.time = -1;
		trigger.num_links = 1;
		trigger.seg[0] = 1;
		trigger.side[0] = 0;
		vms_vector center;
		float x = 0, y = 0, z = 0;
		for (int i = 0; i < 8; ++i) {
			const auto &vertex = Vertices[Segments[1].verts[i]];
			x += vertex.x / 65536.0f;
			y += vertex.y / 65536.0f;
			z += vertex.z / 65536.0f;
		}
		center = { static_cast<fix>(x / 8 * 65536), static_cast<fix>(y / 8 * 65536), static_cast<fix>(z / 8 * 65536) };
		ConsoleObject->mtype.phys_info.velocity = {};
		require(xl_wall_trigger(0, player, 0) == 0 && ConsoleObject->segnum == 1 && !std::memcmp(&ConsoleObject->pos, &center, sizeof(center)), "teleport did not relink at destination center");
		require(vm_vec_mag(&ConsoleObject->mtype.phys_info.velocity) == 0, "stationary teleport acquired velocity");
		trigger.flags = TF_ONE_SHOT;
		require(xl_wall_trigger(0, player, 0) == 0 && (trigger.flags & TF_DISABLED), "one-shot teleport did not disable");
		trigger.seg[0] = 2;
		require(xl_wall_trigger(0, player, 0) == 1 && ConsoleObject->segnum == 1, "disabled teleport moved player");
		trigger.flags = 0;
		xl_wall_trigger_reset();
		trigger.time = 100;
		require(xl_wall_trigger(0, player, 0) == 1 && ConsoleObject->segnum == 1, "delayed action ran immediately");
		trigger.time = -1;
		trigger.side[0] = 6;
		require(xl_wall_trigger(0, player, 0) == 1, "malformed destination accepted at dispatch");
		trigger.side[0] = 0;
		for (const int time : { 0, 99, 900001 }) {
			trigger.time = time;
			const auto frame = FrameTime;
			FrameTime = F1_0;
			triggers_frame_process();
			FrameTime = frame;
			require(trigger.time == time && xl_wall_trigger(0, player, 0) == 0, "stock countdown changed immediate XL teleport scheduling");
		}
		trigger.time = -1;
		const int old_dead = Player_is_dead;
		const int dead_segment = ConsoleObject->segnum;
		Player_is_dead = 1;
		require(xl_wall_trigger(0, player, 0) == 0 && ConsoleObject->segnum == dead_segment, "dead-player teleport dispatch or motion differs");
		Player_is_dead = old_dead;
		// Hit the actual wall entry point, rather than only the new dispatcher
		const auto wall = Walls[0];
		Walls[0].trigger = 0;
		const int segment = wall.segnum, side = wall.sidenum;
		require(Segments[segment].sides[side].wall_num == 0, "fixture wall link differs");
		check_trigger(&Segments[segment], side, player, 0);
		require(ConsoleObject->segnum == 2, "wall activation missed teleport dispatch");
		unsigned saved_rng;
		d_rand_get_state(&saved_rng);
		trigger.num_links = 2;
		trigger.seg[0] = 1;
		trigger.seg[1] = 2;
		trigger.side[1] = 1;
		const auto multiple = xl_route_action_at(segment, side);
		require(multiple.kind == xl_route_action_kind::teleport && multiple.trigger == 0 &&
		            multiple.destination == -1 && multiple.target_side == -1 && multiple.landings.size() == 2 &&
		            multiple.landings[0].segment == 1 && multiple.landings[0].side == 0 &&
		            multiple.landings[1].segment == 2 && multiple.landings[1].side == 1,
		        "route must expose the entire native landing set in authored order");
		trigger.side[1] = 6;
		require(xl_route_action_at(segment, side).kind == xl_route_action_kind::none &&
		            xl_wall_trigger(0, player, 0) == 1,
		        "a malformed landing must invalidate the entire route and native action");
		trigger.side[1] = 1;
		trigger.flags = TF_DISABLED;
		require(xl_route_action_at(segment, side).kind == xl_route_action_kind::none, "disabled teleport surfaced in route");
		trigger.flags = 0;
		trigger.time = 100;
		require(xl_route_action_at(segment, side).kind == xl_route_action_kind::none, "delayed teleport surfaced as immediate");
		trigger.time = -1;
		check_continuation_inputs();
		teleport_route_controls(trigger, segment, side);
		teleport_chain_controls(trigger, segment, side);
		int destinations = 0;
		for (int i = 0; i < 64; ++i) {
			require(xl_wall_trigger(0, player, 0) == 0, "repeat teleport was debounced");
			require(ConsoleObject->segnum == 1 || ConsoleObject->segnum == 2, "random destination escaped links");
			destinations |= 1 << ConsoleObject->segnum;
		}
		require(destinations == 6, "multiple teleport destinations were not exercised");
		d_rand_set_state(saved_rng);
		trigger.num_links = 1;
		const auto single = xl_route_action_at(segment, side);
		require(single.kind == xl_route_action_kind::teleport && single.destination == 1 && single.target_side == 0 &&
		            single.landings.size() == 1,
		        "single teleport lost its authored landing");
		{
			const auto saved_type = Walls[0].type;
			const auto saved_child = Segments[segment].children[side];
			Walls[0].type = WALL_OPEN;
			Segments[segment].children[side] = 1;
			unsigned char observed[MAX_TRIGGERS]{};
			require(xl_route_live_contact_destination(0, observed) == single.destination, "live crossing lost the fixed arrival");
			require(xl_route_contact_transport_destination(0) == single.destination, "compiled teleport disagreed with native landing");
			trigger.flags = 32;
			require(xl_route_contact_transport_destination(0) == single.destination, "orientation flag changed the compiled teleport landing");
			check_trigger(&Segments[segment], side, player, 0);
			require(ConsoleObject->segnum == single.destination, "compiled source did not transport the ordinary player");
			trigger.flags = 0;
			Walls[0].type = WALL_ILLUSION;
			require(xl_route_contact_transport_destination(0) == single.destination, "flyable illusion lost its fixed teleport landing");
			obj_relink(player, segment);
			compute_segment_center(&ConsoleObject->pos, &Segments[segment]);
			check_trigger(&Segments[segment], side, player, 0);
			require(ConsoleObject->segnum == single.destination, "illusion source did not transport the ordinary player");
			trigger.num_links = 2;
			require(xl_route_contact_transport_destination(0) == -2, "random arrival reported a single landing");
			require(xl_route_live_contact_destination(0, observed) == -2, "live crossing trusted a random landing");
			require(xl_route_scan_contact_destination(0) == LEVEL_METADATA_ROUTE_MULTIPLE_LANDINGS, "scan lost the authored landing set");
			trigger.num_links = 1;
			check_compound_transport_source(0);
			trigger.flags = TF_DISABLED;
			require(xl_route_contact_transport_destination(0) == -1, "disabled native source reported an arrival");
			require(xl_route_live_contact_destination(0, observed) == -1, "disabled source replaced a live crossing");
			trigger.flags = TF_ONE_SHOT;
			require(xl_route_contact_transport_destination(0) == -2, "consumable source reported a repeatable crossing");
			require(xl_route_live_contact_destination(0, observed) == -2, "live crossing trusted a consumable source");
			trigger.flags = 0;
			Walls[0].type = WALL_CLOSED;
			require(xl_route_contact_transport_destination(0) == -2, "closed source reported a contact crossing");
			Walls[0].type = saved_type;
			Segments[segment].children[side] = saved_child;
		}
		trigger.type = 28;
		require(xl_route_action_at(segment, side).kind == xl_route_action_kind::none, "spawn-point trigger surfaced as a teleport");
		trigger.type = 14;
		// Test actor restrictions without conflating them with AI navigation
		const int old_type = ConsoleObject->type;
		for (const int type : { OBJ_ROBOT, OBJ_DEBRIS, OBJ_CNTRLCEN, OBJ_HOSTAGE, OBJ_POWERUP, OBJ_WEAPON, OBJ_CLUTTER }) {
			ConsoleObject->type = type;
			const int expected = type == OBJ_WEAPON || type == OBJ_CLUTTER ? 1 : 0;
			require(xl_wall_trigger(0, player, 0) == expected, "teleport actor dispatch differs from reference");
		}
		ConsoleObject->type = old_type;
		std::ofstream samples(std::filesystem::path(find_arg_value(argc, argv, "-extra-dir")) / "teleport-transforms.txt");
		for (int target_segment : { 0, 1, 2, 30, 60, 92 })
			for (int target_side = 0; target_side < 6; ++target_side)
				for (const vms_vector velocity : { vms_vector{ 0, 0, 0 }, vms_vector{ F1_0, 0, 0 }, vms_vector{ 0, F1_0, 0 }, vms_vector{ 0, -F1_0, 0 }, vms_vector{ 0, 0, -F1_0 }, vms_vector{ 12345, -67890, 123456 }, vms_vector{ -765432, 12345, -67890 } }) {
					trigger.seg[0] = target_segment;
					trigger.side[0] = target_side;
					const auto geometry = xl_compat::compile_classic_lighting_side(target_segment, target_side);
					for (int axis = 0; axis < 3; ++axis) samples << (std::int64_t(geometry.fixed_normals[0][axis]) + geometry.fixed_normals[1][axis]) / 2 << ' ';
					samples << velocity.x << ' ' << velocity.y << ' ' << velocity.z << ' ';
					ConsoleObject->mtype.phys_info.velocity = velocity;
					require(xl_wall_trigger(0, player, 0) == 0, "reference sample teleport refused");
					for (const auto *vector : { &ConsoleObject->orient.rvec, &ConsoleObject->orient.uvec, &ConsoleObject->orient.fvec, &ConsoleObject->mtype.phys_info.velocity }) samples << vector->x << ' ' << vector->y << ' ' << vector->z << ' ';
					samples << '\n';
				}
		samples.close();
		require(bool(samples), "teleport transform samples not written");
		int crossing_from = -1, crossing_side = -1, crossing_to = -1;
		for (int s = 0; s <= Highest_segment_index && crossing_from < 0; ++s)
			for (int side_index = 0; side_index < 6; ++side_index) {
				const int child = Segments[s].children[side_index];
				if (child >= 0 && Segments[s].sides[side_index].wall_num == -1) {
					crossing_from = s;
					crossing_side = side_index;
					crossing_to = child;
					break;
				}
			}
		require(crossing_from >= 0, "missing physical crossing fixture");
		const auto actor_before = *ConsoleObject;
		const auto frame_before = FrameTime;
		Segments[crossing_from].sides[crossing_side].wall_num = 0;
		Walls[0] = {};
		Walls[0].segnum = crossing_from;
		Walls[0].sidenum = crossing_side;
		Walls[0].type = WALL_OPEN;
		Walls[0].trigger = 0;
		trigger.seg[0] = Highest_segment_index;
		require(trigger.seg[0] != crossing_from && trigger.seg[0] != crossing_to, "crossing target overlaps portal");
		vms_vector portal, inside, outside;
		compute_center_point_on_side(&portal, &Segments[crossing_from], crossing_side);
		compute_segment_center(&inside, &Segments[crossing_from]);
		compute_segment_center(&outside, &Segments[crossing_to]);
		for (auto *point : { &inside, &outside }) {
			vm_vec_sub(point, point, &portal);
			vm_vec_scale(point, F1_0 / 4);
			vm_vec_add2(point, &portal);
		}
		obj_relink(player, crossing_from);
		ConsoleObject->pos = inside;
		ConsoleObject->type = OBJ_POWERUP;
		ConsoleObject->control_type = CT_NONE;
		ConsoleObject->movement_type = MT_PHYSICS;
		ConsoleObject->mtype.phys_info = {};
		ConsoleObject->mtype.phys_info.mass = F1_0;
		vm_vec_sub(&ConsoleObject->mtype.phys_info.velocity, &outside, &inside);
		vm_vec_scale(&ConsoleObject->mtype.phys_info.velocity, i2f(4));
		FrameTime = F1_0 / 4;
		object_move_one(ConsoleObject);
		require(ConsoleObject->segnum == Highest_segment_index, "nonplayer physical crossing did not activate teleport");
		std::cout << "XL nonplayer physics crossing activated derived destination\n";
		Segments[crossing_from].sides[crossing_side].wall_num = -1;
		obj_relink(player, actor_before.segnum);
		const int linked_next = ConsoleObject->next, linked_prev = ConsoleObject->prev;
		*ConsoleObject = actor_before;
		ConsoleObject->next = linked_next;
		ConsoleObject->prev = linked_prev;
		FrameTime = frame_before;
		Walls[0] = wall;
		Triggers[0] = old_trigger;
		obj_relink(player, original.segnum);
		require(load_base_mission("d2", error, sizeof(error)) && load_level("d2leva-1.rl2") == 0, "teleport stock recovery failed");
		const auto stock_trigger = Triggers[0];
		const auto stock_frame = FrameTime;
		Triggers[0].time = F1_0;
		FrameTime = F1_0 / 4;
		triggers_frame_process();
		require(Triggers[0].time == F1_0 * 3 / 4, "XL scheduling changed stock trigger countdown");
		FrameTime = stock_frame;
		Triggers[0].type = 14;
		require(xl_wall_trigger(0, ConsoleObject - Objects, 0) == -1, "XL dispatch contaminated stock gameplay");
		Triggers[0] = stock_trigger;
		const auto root = std::filesystem::path(find_arg_value(argc, argv, "-extra-dir")) / "missions";
		std::ifstream hog_file(root / "neptunxl.hog", std::ios::binary);
		xl_compat::Bytes hog_bytes{ std::istreambuf_iterator<char>(hog_file), std::istreambuf_iterator<char>() };
		xl_compat::Bytes derived{ 'D', 'H', 'F' };
		bool replaced = false;
		for (auto member : xl_compat::read_hog(hog_bytes)) {
			if (member.name == "neptunxl.rl2") {
				const auto inventory = xl_compat::inspect_level(member.bytes);
				const auto section = std::find_if(inventory.sections.begin(), inventory.sections.end(), [](const xl_compat::Section &s) { return s.name == "triggers"; });
				require(section != inventory.sections.end() && section->count == 1, "unexpected source trigger layout");
				const auto offset = section->offset;
				std::fill(member.bytes.begin() + offset, member.bytes.begin() + offset + 52, 0);
				member.bytes[offset] = 14;
				member.bytes[offset + 1] = TF_ONE_SHOT;
				member.bytes[offset + 2] = 2;
				for (int i = 8; i < 12; ++i) member.bytes[offset + i] = 255;
				member.bytes[offset + 12] = 1;
				member.bytes[offset + 14] = 2;
				replaced = true;
			}
			char name[13] = {};
			require(member.name.size() < sizeof(name), "derived teleport HOG name exceeds bound");
			std::strcpy(name, member.name.c_str());
			derived.insert(derived.end(), name, name + sizeof(name));
			for (unsigned shift = 0; shift < 32; shift += 8) derived.push_back(static_cast<unsigned char>(member.bytes.size() >> shift));
			derived.insert(derived.end(), member.bytes.begin(), member.bytes.end());
		}
		require(replaced, "missing source level for serialized teleport");
		write_bytes((root / "teleport.hog").string().c_str(), derived);
		std::ofstream descriptor(root / "teleport.mn2");
		descriptor << "d2x-name = Derived teleport controls\nnum_levels = 1\nneptunxl.rl2\n";
		descriptor.close();
		require(load_base_mission("teleport", error, sizeof(error)), error);
		require(xl_level_supported("neptunxl.rl2", 0), xl_level_rejection());
		require(!xl_level_supported("neptunxl.rl2", 1), "teleport admitted multiplayer");
		StartNewGame(1);
		require(Triggers[0].type == 14 && Triggers[0].num_links == 2 && Triggers[0].flags == TF_ONE_SHOT, "serialized teleport lost at source admission");
		int source_wall = -1;
		for (int i = 0; i < Num_walls; ++i)
			if (wall_trigger_index(Walls[i].trigger) == 0) {
				source_wall = i;
				break;
			}
		require(source_wall >= 0, "source teleport lacks an activating wall");
		check_trigger(&Segments[Walls[source_wall].segnum], Walls[source_wall].sidenum, ConsoleObject - Objects, 0);
		require(Triggers[0].flags & TF_DISABLED, "source wall did not activate one-shot teleport");
		const int destination_segment = ConsoleObject->segnum;
		const auto destination_position = ConsoleObject->pos;
		const auto destination_orientation = ConsoleObject->orient;
		require(destination_segment == 1 || destination_segment == 2, "source destination differs");
		int solid_side = -1;
		for (int i = 0; i < 6; ++i)
			if (Segments[destination_segment].children[i] == -1 && Segments[destination_segment].sides[i].wall_num == -1) {
				solid_side = i;
				break;
			}
		require(solid_side >= 0, "arrival fixture lacks a solid collision face");
		const auto arrival_physics = ConsoleObject->mtype.phys_info;
		const auto arrival_time = FrameTime;
		vms_vector wall_center, unimpeded;
		compute_center_point_on_side(&wall_center, &Segments[destination_segment], solid_side);
		vm_vec_sub(&ConsoleObject->mtype.phys_info.velocity, &wall_center, &ConsoleObject->pos);
		vm_vec_scale(&ConsoleObject->mtype.phys_info.velocity, i2f(8));
		ConsoleObject->mtype.phys_info.thrust = {};
		ConsoleObject->mtype.phys_info.drag = 0;
		ConsoleObject->mtype.phys_info.flags = 0;
		FrameTime = F1_0 / 4;
		vm_vec_scale_add(&unimpeded, &ConsoleObject->pos, &ConsoleObject->mtype.phys_info.velocity, FrameTime);
		do_physics_sim(ConsoleObject);
		require(ConsoleObject->segnum == destination_segment && get_seg_masks(&ConsoleObject->pos, ConsoleObject->segnum, ConsoleObject->size, __FILE__, __LINE__).centermask == 0, "teleported actor escaped solid arrival geometry");
		require(std::memcmp(&ConsoleObject->pos, &destination_position, sizeof(destination_position)) && std::memcmp(&ConsoleObject->pos, &unimpeded, sizeof(unimpeded)), "arrival movement did not reach and collide with wall");
		ConsoleObject->pos = destination_position;
		ConsoleObject->mtype.phys_info = arrival_physics;
		FrameTime = arrival_time;
		std::cout << "XL post-arrival movement and solid-wall collision passed\n";
		char save[] = "xl-teleport.sav", description[] = "Teleport source restoration";
		stop_time();
		require(state_save_all_sub(save, description) != 0, "teleport save failed");
		require(load_base_mission("d2", error, sizeof(error)) && load_level("d2leva-1.rl2") == 0, "teleport source stock recovery failed");
		require(state_restore_all_sub(save, 0) != 0 && !std::strcmp(Current_mission_filename, "teleport"), "teleport source restore failed");
		require(Triggers[0].type == 14 && (Triggers[0].flags & TF_DISABLED), "restore lost one-shot teleport state");
		require(ConsoleObject->segnum == destination_segment && !std::memcmp(&ConsoleObject->pos, &destination_position, sizeof(destination_position)) && !std::memcmp(&ConsoleObject->orient, &destination_orientation, sizeof(destination_orientation)), "restore lost teleported pose");
		require(xl_wall_trigger(0, ConsoleObject - Objects, 0) == 1, "restored one-shot teleport fired again");
		std::cout << "XL serialized teleport admission and save restoration passed\n";
		std::cout << "XL wall teleport dispatch controls passed\n";
		return 0;
	} catch (const std::exception &error) {
		std::cerr << error.what() << '\n';
		return 1;
	}
}
