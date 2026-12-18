#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
#include "guidebot_route_certifier.h"
#include "object_trigger.h"
#endif
// Derived 23/40 controls; authored dispatch without level navigation
static void write_trigger_flags_fixture(const std::filesystem::path &root)
{
	write_object_event_fixture(root);
	std::ifstream input(root / "events.hog", std::ios::binary);
	xl_compat::Bytes bytes{ std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() }, output{ 'D', 'H', 'F' };
	int forcefield = -1;
	for (int i = 0; i < NumTextures; ++i)
		if (TmapInfo[i].flags & TMI_FORCE_FIELD) {
			forcefield = i;
			break;
		}
	require(forcefield >= 0, "retail forcefield material missing");
	for (auto member : xl_compat::read_hog(bytes)) {
		if (member.name == "neptunxl.rl2") {
			auto source = xl_compat::inspect_level(member.bytes);
			const auto patch = [&](std::size_t offset, std::uint32_t value, int width = 4) {
				for (int i = 0; i < width; ++i) member.bytes.at(offset + i) = static_cast<unsigned char>(value >> (8 * i));
			};
			const auto trigger_offset = source.sections[3].offset;
			member.bytes.insert(member.bytes.begin() + trigger_offset, 4 * 52, 0);
			for (std::size_t i = 0; i < source.sections.size(); ++i)
				if (source.sections[i].offset > trigger_offset) patch(source.game_offset + 35 + i * 12, source.sections[i].offset + 4 * 52);
			patch(source.game_offset + 75, 8);
			std::fill(member.bytes.begin() + trigger_offset, member.bytes.begin() + trigger_offset + 8 * 52, 0);
			const auto action = [&](int index, int type, int flags, int target, int time = -1) {
				const auto base = trigger_offset + index * 52;
				patch(base, type, 1);
				patch(base + 1, flags, 1);
				patch(base + 2, 1, 1);
				patch(base + 8, time);
				patch(base + 12, source.walls[target].segment, 2);
				patch(base + 32, source.walls[target].side, 2);
			};
			action(0, TT_CLOSE_WALL, 32, 0);
			action(1, TT_OPEN_WALL, 64, 0);
			action(2, TT_OPEN_WALL, 32, 0);
			action(3, TT_ILLUSION_OFF, 0, 2);
			action(4, TT_ILLUSION_OFF, 96 | TF_ONE_SHOT, 2);
			action(5, TT_ILLUSION_ON, 32, 2);
			action(6, TT_ILLUSION_OFF, 64 | 16, 2);
			action(7, TT_ILLUSION_OFF, 96, 2, 500);
			const auto wall_offset = source.sections[1].offset;
			for (std::size_t i = 0; i < source.walls.size(); ++i) {
				patch(wall_offset + i * 25 + 20, i < 8 ? static_cast<unsigned>(i) : 255, 1);
				if (i < 4) {
					patch(wall_offset + i * 25 + 16, i < 2 ? WALL_OPEN : WALL_ILLUSION, 1);
					patch(wall_offset + i * 25 + 17, 0, 2);
				}
			}
			// Existing fixture supplies ten owner bindings; only robot removal is enabled
			const auto object_offset = trigger_offset + 8 * 52 + 4;
			for (int i = 0; i < 10; ++i) {
				const auto base = object_offset + i * 53;
				patch(base, TT_ILLUSION_OFF, 1);
				patch(base + 1, i == 0 ? 98 : TF_DISABLED, 2);
				patch(base + 3, 1, 1);
				patch(base + 5, 0);
				patch(base + 9, -1);
				patch(base + 13, source.walls[2].segment, 2);
				patch(base + 33, source.walls[2].side, 2);
			}
			// Walk the known 23/40 mine encoding to patch just the existing textures
			std::size_t offset = source.mine_offset + 5 + source.vertices.size() * 12;
			const auto bits = [](unsigned value) { int n = 0; for (; value; value >>= 1) n += value & 1; return n; };
			for (std::size_t segment = 0; segment < source.segments.size(); ++segment) {
				offset += 2;
				const auto children = member.bytes.at(offset++);
				offset += bits(children & 63) * 2 + 16;
				const auto walls = member.bytes.at(offset++);
				offset += bits(walls & 63) * 2;
				for (int side = 0; side < 6; ++side) {
					const auto &face = source.segments[segment].sides[side];
					if (source.segments[segment].children[side] != -1 && face.wall == -1) continue;
					const bool overlay = (member.bytes.at(offset + 1) & 128) != 0;
					if (face.wall == 0 || face.wall == 1) patch(offset, forcefield | (overlay ? 0x8000 : 0), 2);
					offset += 26 + (overlay ? 2 : 0);
				}
			}
			source = xl_compat::inspect_level(member.bytes);
			require(xl_compat::runtime_blockers(source).empty(), "trigger flag fixture failed admission");
			for (int wall : { 0, 1 }) require(source.segments[source.walls[wall].segment].sides[source.walls[wall].side].texture == forcefield, "forcefield patch missed authored material");
		}
		char name[13] = {};
		std::strcpy(name, member.name.c_str());
		output.insert(output.end(), name, name + sizeof(name));
		for (int i = 0; i < 4; ++i) output.push_back(static_cast<unsigned char>(member.bytes.size() >> (8 * i)));
		output.insert(output.end(), member.bytes.begin(), member.bytes.end());
	}
	write_bytes((root / "trigflag.hog").string().c_str(), output);
	std::ofstream descriptor(root / "trigflag.mn2");
	descriptor << "d2x-name = Derived XL trigger flags\nnum_levels = 1\nneptunxl.rl2\n";
}

#include "camera_trigger_test.h"
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
static void test_timed_transport_save_prefix()
{
	// Use the paired fixture walls for a master with a delayed child.
	const auto master = Triggers[0], child = Triggers[1];
	Triggers[0].type = 31;
	Triggers[0].flags = Triggers[1].flags = 0;
	Triggers[0].seg[0] = Walls[1].segnum;
	Triggers[0].side[0] = Walls[1].sidenum;
	Triggers[1].time = 500;
	static level_metadata_state route, saved;
	route = {};
	route.route_status = LEVEL_METADATA_ROUTE_OK;
	route.route_step_count = 8;
	auto *steps = route.route_steps;
	steps[1].kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	steps[1].wall_num = 3;
	steps[2].kind = LEVEL_METADATA_ROUTE_TRIGGER;
	steps[2].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
	steps[2].trigger_type = TT_OPEN_DOOR;
	steps[2].opened_link_count = 2;
	steps[2].opened_link_wall[1] = steps[2].opened_link_seg[1] = 1;
	steps[3].kind = LEVEL_METADATA_ROUTE_KEY;
	steps[4].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
	steps[5].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING;
	steps[6].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT;
	steps[7].kind = LEVEL_METADATA_ROUTE_EXIT;
	xl_route_remember_timed_transport(&route);
	level_metadata_scan_view view{};
	view.initial_key_mask = view.num_triggers = 1;
	view.num_walls = 4;
	view.num_segments = 2;
	view.trigger_type_close_door = view.trigger_type_close_wall = view.trigger_type_illusion_on = -1;
	view.trigger_was_activated = [](void *, int) { return 1; };
	view.wall_type = [](void *, int) { return WALL_DOOR; };
	view.side_is_flyable = [](void *, int, int) { return 1; };
	const auto matches = [&] { return xl_route_timed_transport_after_key(&saved, &view, 1, 3) != nullptr; };
	saved = route;
	require(matches(), "current complete transport save rejected");
	saved.route_step_count = 4;
	saved.route_status = LEVEL_METADATA_ROUTE_PARTIAL;
	require(matches(), "current paid key prefix rejected");
	saved.route_step_count = 5;
	saved.route_steps[4] = steps[3];
	auto &door = saved.route_steps[3];
	door = steps[2];
	door.kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	door.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	door.trigger_num = -1;
	require(matches(), "older duplicate opening blocked the paid prefix");
	saved.route_steps[4].key_index = 1;
	require(!matches(), "ignoring the old opening lost the following key check");
	saved.route_steps[4] = steps[3];
	saved.route_steps[2].trigger_type = TT_UNLOCK_DOOR;
	require(!matches(), "an unlock is not an opening");
	saved.route_steps[2] = steps[2];
	door.opened_link_wall[1] = 2;
	require(!matches(), "mismatched reverse face accepted");
	door.opened_link_wall[1] = 1;
	view.side_is_flyable = [](void *, int, int) { return 0; };
	require(!matches(), "closed door accepted on past trigger alone");

	// A saved shot from an opened wall can have a different firing room.
	// Its recorded pose must still be a candidate for the same panel.
	steps[2].trigger_type = TT_OPEN_WALL;
	steps[2].seg = 1;
	steps[2].activation_pos_valid = steps[2].aim_pos_valid = 1;
	steps[2].switch_guidance_candidate_count = 1;
	xl_route_remember_timed_transport(&route);
	Triggers[0] = master;
	Triggers[1] = child;
	saved = route;
	saved.route_step_count = 4;
	saved.route_status = LEVEL_METADATA_ROUTE_PARTIAL;
	auto &shot = saved.route_steps[2];
	shot.seg = 0;
	require(!matches(), "a closed effect accepted an old firing position");
	view.side_is_flyable = [](void *, int, int) { return 1; };
	require(matches(), "completed shot lost its old firing position");
	shot.activation_pos[0]++;
	require(!matches(), "unknown firing position accepted");
	shot.activation_pos[0]--;
	shot.aim_pos[0]++;
	require(!matches(), "mismatched switch target accepted");
	shot.aim_pos[0]--;
	view.trigger_was_activated = [](void *, int) { return 0; };
	require(!matches(), "open passage alone accepted an unfired switch");
	xl_route_remember_timed_transport(nullptr);
}
#endif

static void arm_companion_switch()
{
	const int segment = Walls[7].segnum, side = Walls[7].sidenum;
	auto &room = Segments[segment];
	auto &panel = room.sides[side];
	const auto saved_panel = panel;
	const auto saved_texture = TmapInfo[1];
	panel.tmap_num = 0;
	panel.tmap_num2 = 1;
	TmapInfo[1].eclip_num = -1;
	TmapInfo[1].destroyed = 2;
	const int robot = 49;
	auto &actor = Objects[robot];
	const auto original = actor.id;
	require(actor.type == OBJ_ROBOT && !Robot_info[original].companion, "switch control requires an ordinary robot");
	vms_vector point;
	compute_center_point_on_side(&point, &room, side);
	const auto hit = [&](int signature) {
		const int index = obj_create(OBJ_WEAPON, LASER_ID, segment, &point, &actor.orient, F1_0, CT_WEAPON, MT_NONE, RT_NONE);
		require(index >= 0, "cannot create switch impact");
		auto &shot = Objects[index];
		shot.ctype.laser_info.parent_num = robot;
		shot.ctype.laser_info.parent_type = OBJ_ROBOT;
		shot.ctype.laser_info.parent_signature = signature;
		shot.mtype.phys_info.velocity = actor.orient.fvec;
		collide_object_with_wall(&shot, F1_0, segment, side, &point);
		obj_delete(index);
	};
	hit(actor.signature);
	require(panel.tmap_num2 == 1, "ordinary robot consumed the switch");
	const auto buddy = std::find_if(Robot_info, Robot_info + N_robot_types, [](const auto &info) { return info.companion; });
	require(buddy != Robot_info + N_robot_types, "companion data missing");
	actor.id = ubyte(buddy - Robot_info);
	hit(actor.signature ^ 1);
	check_trigger(&room, side, robot, 0);
	xl_trigger_state state{};
	require(panel.tmap_num2 == 1 && xl_wall_trigger_state(7, &state) && !state.operated, "stale hit or companion contact operated the switch");
	hit(actor.signature);
	require(panel.tmap_num2 == 2, "companion missed the switch panel");
	require(xl_wall_trigger_state(7, &state) && state.operated && state.shot && state.object == Players[Player_num].objnum && state.signature == ConsoleObject->signature, "companion consumed the switch without arming the player action");
	actor.id = original;
	panel = saved_panel;
	TmapInfo[1] = saved_texture;
}

static int trigger_flags_test(int argc, char **argv)
{
	try {
		char error[256] = {};
		require(init_headless_metadata_runtime(argc, argv, error, sizeof(error)), error);
		require(mount_extra_dir(find_arg_value(argc, argv, "-extra-dir"), error, sizeof(error)), error);
		const auto root = std::filesystem::path(find_arg_value(argc, argv, "-extra-dir")) / "missions";
		write_trigger_flags_fixture(root);
		require(load_base_mission("trigflag", error, sizeof(error)), error);
		std::strcpy(Players[Player_num].callsign, "XLTest");
		input_demo_set_skip_level_intro(1);
		StartNewGame(1);
		require(xl_level_extensions_active() && Num_triggers == 8 && xl_object_trigger_count() == 10, "flag source did not load");
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		test_timed_transport_save_prefix();
#endif
		const auto fire = [&](int index) { xl_wall_trigger_reset(); return check_trigger_sub(index, Player_num, 1); };
		const auto openers = [](int wall) {
			const auto *view = level_metadata_route_view_current(Players[Player_num].objnum);
			const int segment = Walls[wall].segnum, side = Walls[wall].sidenum;
			const int count = view->triggered_side_opener_count(view->user, segment, side);
			std::vector<int> sources;
			for (int i = 0; i < count; ++i)
				sources.push_back(view->triggered_side_opener_wall_num(view->user, segment, side, i));
			return sources;
		};
		// The source and target faces stay fixed as the action reverses
		Triggers[0].flags |= 16;
		require(openers(0) == std::vector<int>{ 1, 2 }, "closing forcefield counted as an opener");
		require(fire(0) == 0 && Triggers[0].type == TT_OPEN_WALL, "forcefield failed to alternate to open");
		require(openers(0) == std::vector<int>{ 0, 1, 2 }, "newly opening forcefield missing from route sources");
		require(fire(0) == 0 && Triggers[0].type == TT_CLOSE_WALL, "forcefield failed to alternate to close");
		require(openers(0) == std::vector<int>{ 1, 2 }, "reversed forcefield remained a route source");
		const auto hum = [] { return xl_segment_sound_count(Walls[0].segnum, Walls[0].sidenum, SOUND_FORCEFIELD_HUM, 0); };
		const auto illusion = [&](bool off) { require(bool(Walls[2].flags & WALL_ILLUSION_OFF) == off && bool(Walls[3].flags & WALL_ILLUSION_OFF) == off, "illusion connected-side pair differs"); };
		for (int flags : { 0, 32, 64, 96 }) {
			Triggers[0].flags = flags;
			require(fire(0) == 0 && Walls[0].type == WALL_CLOSED && Walls[1].type == WALL_CLOSED && hum() == 1, "forcefield close lost hum or paired walls");
			Triggers[1].flags = flags;
			const int enabled = (flags & 64) == 0;
			const auto prior = xl_trigger_cue_queries(SOUND_FORCEFIELD_OFF, enabled);
			require(fire(1) == 0 && Walls[0].type == WALL_OPEN && Walls[1].type == WALL_OPEN && hum() == 0, "forcefield open lost state or retained hum");
			require(xl_trigger_cue_queries(SOUND_FORCEFIELD_OFF, enabled) == prior + 1, "native forcefield cue decision differs");
			require(fire(1) == 0 && xl_trigger_cue_queries(SOUND_FORCEFIELD_OFF, enabled) == prior + 1, "unchanged forcefield emitted a cue");
			require(fire(5) == 0, "illusion reset failed");
			illusion(false);
			Triggers[3].flags = flags;
			const auto cue = xl_trigger_cue_queries(SOUND_WALL_REMOVED, !enabled);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			const int previous = guidebot_routing_mode();
			guidebot_routing_set_mode(GUIDEBOT_ROUTING_ENHANCED);
			const auto walls = escort_get_route_wall_generation();
#endif
			require(fire(3) == 0, "illusion toggle failed");
			illusion(true);
			require(xl_trigger_cue_queries(SOUND_WALL_REMOVED, !enabled) == cue + 1, "native illusion cue decision differs");
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			require(escort_get_route_wall_generation() == walls + 2, "each changed illusion face must notify GuideBot");
			require(fire(3) == 0 && escort_get_route_wall_generation() == walls + 2,
			        "unchanged illusion faces invalidated GuideBot again");
			require(xl_trigger_cue_queries(SOUND_WALL_REMOVED, !enabled) == cue + 2,
			        "repeated illusion effect lost its cue");
			guidebot_routing_set_mode(previous);
#endif
		}
		Triggers[0].flags = 32;
		Triggers[1].flags = 64;
		Triggers[3].flags = 0;
		// These bits do not change either teleport transform or consume extra RNG
		const auto leaf = Triggers[3];
		Triggers[3].type = 14;
		Triggers[3].seg[0] = 1;
		Triggers[3].side[0] = 0;
		vms_matrix expected_orientation{};
		vms_vector expected_velocity{};
		unsigned expected_rng = 0;
		for (int flags : { 0, 32, 64, 96 }) {
			Triggers[3].flags = flags;
			ConsoleObject->orient = vmd_identity_matrix;
			ConsoleObject->mtype.phys_info.velocity = { F1_0, 2 * F1_0, -F1_0 };
			d_srand(71);
			require(fire(3) == 0 && ConsoleObject->segnum == 1, "new flags blocked wall teleport");
			unsigned rng;
			require(d_rand_get_state(&rng), "flag teleport RNG unavailable");
			if (!flags) {
				expected_orientation = ConsoleObject->orient;
				expected_velocity = ConsoleObject->mtype.phys_info.velocity;
				expected_rng = rng;
			} else require(!std::memcmp(&expected_orientation, &ConsoleObject->orient, sizeof(expected_orientation)) && !std::memcmp(&expected_velocity, &ConsoleObject->mtype.phys_info.velocity, sizeof(expected_velocity)) && rng == expected_rng, "inert flags changed teleport transform or RNG");
		}
		Triggers[3] = leaf;
		require(openers(2) == std::vector<int>{ 3, 4, 6, 7 }, "initial illusion openers differ");
		require(fire(5) == 0 && fire(4) == 0 && Triggers[4].flags == 102, "new bits lost one-shot state");
		require(openers(2) == std::vector<int>{ 3, 6, 7 }, "disabled one-shot remained a route source");
		require(fire(5) == 0 && fire(4) == 1, "one-shot repeated");
		illusion(false);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		const auto *view = level_metadata_route_view_current(Players[Player_num].objnum);
		require(escort_route_trigger_was_activated(4) && guidebot_trigger_is_spent(view, 4),
		        "consumed one-shot must be unavailable");
		xl_set_linked_trigger_enabled(4, true);
		require(escort_route_trigger_was_activated(4) && !guidebot_trigger_is_spent(view, 4),
		        "explicit enable did not restore one-shot eligibility");
		require(fire(4) == 0 && guidebot_trigger_is_spent(view, 4), "re-enabled one-shot did not fire once");
		illusion(true);
		require(fire(5) == 0, "illusion reset after re-enabling one-shot failed");
		illusion(false);
#endif
		require(fire(6) == 0 && Triggers[6].type == TT_ILLUSION_ON && Triggers[6].flags == 80, "new bits lost alternate state");
		require(openers(2) == std::vector<int>{ 3, 7 }, "reversed illusion remained a route source");
		illusion(true);
		// Save a pending action and mutated byte flags, then restore through stock
		xl_wall_trigger_reset();
		arm_companion_switch();
		GameTime64 += F1_0 / 4;
		xl_trigger_state pending;
		require(xl_wall_trigger_state(7, &pending) && pending.delay_ms == 500, "new bits lost selected delay");
		char save[] = "xl-flags.sav", description[] = "XL cue flags";
		stop_time();
		require(state_save_all_sub(save, description), "flag save failed");
		require(load_base_mission("d2", error, sizeof(error)) && load_level("d2leva-1.rl2") == 0, "flag stock transition failed");
		const auto *stock_view = level_metadata_route_view_current(Players[Player_num].objnum);
		require(!stock_view->trigger_flag_alternate && !stock_view->one_shot_uses_disabled_flag,
		        "stock level retained XL trigger eligibility rules");
		trigger stock{};
		stock.type = TT_ILLUSION_OFF;
		stock.flags = 64;
		require(!xl_trigger_illusion_action(&stock) && xl_trigger_cue_enabled(&stock, SOUND_FORCEFIELD_OFF) && xl_wall_trigger(0, ConsoleObject - Objects, 0) == -1, "XL flag handling contaminated Redux alternate");
		require(state_restore_all_sub(save, 0), "flag restore failed");
		require(level_metadata_route_view_current(Players[Player_num].objnum)->trigger_flag_alternate == 16, "restored XL level lost the alternate mask");
		require(openers(2) == std::vector<int>{ 3, 7 }, "restore lost current opener eligibility");
		xl_trigger_state restored;
		require(xl_wall_trigger_state(7, &restored) && restored.elapsed == pending.elapsed && restored.delay_ms == 500 && Triggers[7].flags == 96 && Triggers[4].flags == 102 && Triggers[6].type == TT_ILLUSION_ON && Triggers[6].flags == 80, "disk lost flags, alternate or pending state");
		require(restored.shot && restored.object == Players[Player_num].objnum && restored.signature == ConsoleObject->signature, "disk lost companion switch attribution");
		require(check_trigger_sub(6, Player_num, 1) == 0 && Triggers[6].type == TT_ILLUSION_OFF, "restored alternate did not continue");
		require(openers(2) == std::vector<int>{ 3, 6, 7 }, "restored illusion opener missing after reversal");
		illusion(false);
		const auto cue = xl_trigger_cue_queries(SOUND_WALL_REMOVED, 1);
		GameTime64 += F1_0 / 4 - 1;
		triggers_frame_process();
		illusion(false);
		++GameTime64;
		triggers_frame_process();
		illusion(true);
		require(xl_trigger_cue_queries(SOUND_WALL_REMOVED, 1) == cue + 1, "restored delayed cue absent");
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		// Both sides can be listed even though the first link changes the pair
		{
			const auto saved = Triggers[0];
			const int previous = guidebot_routing_mode();
			guidebot_routing_set_mode(GUIDEBOT_ROUTING_ENHANCED);
			const auto generation = escort_get_route_wall_generation();
			Triggers[0].num_links = 2;
			Triggers[0].seg[1] = Walls[1].segnum;
			Triggers[0].side[1] = Walls[1].sidenum;
			require(fire(0) == 0 && Walls[0].type == WALL_CLOSED && Walls[1].type == WALL_CLOSED &&
			            escort_get_route_wall_generation() == generation + 2,
			        "restored forcefield closure must notify GuideBot once per face");
			require(fire(0) == 0 && escort_get_route_wall_generation() == generation + 2,
			        "unchanged forcefield invalidated GuideBot");
			Triggers[0].type = TT_ILLUSORY_WALL;
			require(fire(0) == 0 && Walls[0].type == WALL_ILLUSION && Walls[1].type == WALL_ILLUSION &&
			            escort_get_route_wall_generation() == generation + 4,
			        "instant illusion creation missed a changed face");
			Walls[0].type = WALL_OPEN;
			require(fire(1) == 0 && Walls[1].type == WALL_OPEN && escort_get_route_wall_generation() == generation + 5,
			        "forcefield reopening must notify only the changed back face");
			Triggers[0] = saved;
			guidebot_routing_set_mode(previous);
		}
#endif
		// Actual robot death/removal dispatch, with the new flags on its owned action
		require(fire(5) == 0, "object cue reset failed");
		const int robot = 49;
		if (GameTime64 < F1_0) GameTime64 = F1_0;
		require(Objects[robot].type == OBJ_ROBOT && apply_damage_to_robot(&Objects[robot], Objects[robot].shields + F1_0, ConsoleObject - Objects), "object cue combat did not kill authored owner");
		for (int frame = 0; frame < 180; ++frame) {
			for (int i = 0; i <= Highest_object_index; ++i)
				if (Objects[i].type != OBJ_NONE && Objects[i].control_type == CT_EXPLOSION) {
					Objects[i].lifeleft -= F1_0 / 30;
					do_explosion_sequence(&Objects[i]);
				}
			obj_delete_all_that_should_be_dead();
		}
		illusion(true);
		bool found = false;
		for (int i = 0; i < xl_object_trigger_count(); ++i) {
			xl_object_trigger_state state;
			require(xl_object_trigger_state_get(i, &state), "object flag state missing");
			if (state.operated) {
				require(state.owner == -1 && state.flags == 102, "object removal lost byte flags or one-shot");
				found = true;
			}
		}
		require(found, "authored object removal did not operate");
		require(xl_trigger_cue_queries(SOUND_WALL_REMOVED, 1) == cue + 2, "authored removal did not reach the enabled cue");
		// Missing back wall and exterior child must never touch an invalid wall
		auto &front = Segments[Walls[2].segnum];
		const int side = Walls[2].sidenum, child = front.children[side];
		const int back = find_connect_side(&front, &Segments[child]);
		require(back >= 0, "illusion boundary missing");
		const int back_wall = Segments[child].sides[back].wall_num;
		Segments[child].sides[back].wall_num = -1;
		require(fire(5) == 0 && fire(3) == 0, "missing-back XL toggle failed");
		Segments[child].sides[back].wall_num = back_wall;
		front.children[side] = -1;
		require(fire(5) == 0 && fire(3) == 0, "exterior XL toggle failed");
		front.children[side] = child;
		// Reference DoChangeWalls ignores absent targets without losing later valid links
		const int front_wall = front.sides[side].wall_num;
		front.sides[side].wall_num = -1;
		for (int type : { TT_OPEN_WALL, TT_CLOSE_WALL, TT_ILLUSORY_WALL }) {
			trigger action{};
			action.type = type;
			action.num_links = 1;
			action.seg[0] = Walls[2].segnum;
			action.side[0] = side;
			const int wanted = type == TT_OPEN_WALL ? WALL_OPEN : type == TT_CLOSE_WALL ? WALL_CLOSED
			                                                                            : WALL_ILLUSION;
			Walls[0].type = Walls[1].type = wanted == WALL_OPEN ? WALL_CLOSED : WALL_OPEN;
			const int unchanged = Walls[0].type;
			Triggers[0] = action;
			require(fire(0) == 0 && Walls[0].type == unchanged && Walls[1].type == unchanged,
			        "absent-only XL wall action changed state");
			action.num_links = 2;
			action.seg[1] = Walls[0].segnum;
			action.side[1] = Walls[0].sidenum;
			Triggers[0] = action;
			require(fire(0) == 0 && Walls[0].type == wanted && Walls[1].type == wanted,
			        "absent XL wall target lost a later valid link");
			if (type != TT_ILLUSORY_WALL) continue;
			// XL reports the shot even if the illusion already exists.
			for (int shot : { 0, 1 }) {
				for (int flags : { 0, TF_NO_MESSAGE }) {
					Triggers[0].flags = flags;
					xl_wall_trigger_reset();
					HUD_clear_messages();
					require(check_trigger_sub(0, Player_num, shot) == 0, "XL illusion creation failed");
					const bool shown = !HUD_init_message_literal(HM_DEFAULT, "Creating Illusion!");
					require(shown == (shot && !flags), "XL illusion creation message differs");
				}
			}
		}
		front.sides[side].wall_num = front_wall;
		camera_wall_trigger_controls(root);
		std::cout << "XL trigger flag controls passed\n";
		return 0;
	} catch (const std::exception &error) {
		std::cerr << error.what() << '\n';
		return 1;
	}
}
