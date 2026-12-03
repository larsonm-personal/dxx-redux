#include "route_confirmation_player_flight.h"

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include "pilot_controls.h"
#include "route_planner.h"
#ifdef DXX_XL_RUNTIME
#include "blocked.h"
#include "boss_spawn.h"
#include "guided_missile_route.h"
#include "mission_progress.h"
#include "preview.h"
#include "resource_validation.h"
#include "route_transport.h"
#include "spawn_points.h"
#include "speed_boost.h"
#include "texture_pixels.h"
#include "trigger_state.h"
#endif

extern "C" {
#include "ai.h"
#include "args.h"
#include "cntrlcen.h"
#include "controls.h"
#include "endlevel.h"
#include "event.h"
#include "fvi.h"
#include "game.h"
#include "gameseg.h"
#include "gameseq.h"
#include "guidebot_extensions.h"
#include "guidebot_route_internal.h"
#include "guidebot_routing.h"
#include "inferno.h"
#include "input_demo_start.h"
#include "kconfig.h"
#include "key.h"
#include "laser.h"
#include "maths.h"
#include "object.h"
#include "player.h"
#include "player_death_runtime.h"
#include "physfsx.h"
#include "powerup.h"
#include "robot.h"
#include "route_collision.h"
#include "secretarea.h"
#include "segment.h"
#include "state.h"
#include "switch.h"
#include "textures.h"
#include "wall.h"
#include "weapon.h"
void do_weapon_n_item_stuff(void);
int HandleDeathInput(d_event *event);
}

namespace
{
struct flight_weapon_launch {
	int signature;
	unsigned int frame;
	bool damaged_robot;
};

constexpr int PORTAL_BYPASS_STAGING = 3;

#ifdef DXX_XL_RUNTIME
struct flight_firing_pose {
	int segment;
	vms_vector position;
};
#endif

struct player_flight_state {
	route_confirmation_summary *summary;
	unsigned int time_limit_seconds;
	vms_vector target_pos;
	int flight_level;
	int flight_pending_crossing;
	int flight_pending_boost, flight_pending_release;
	int flight_fire;
	int flight_staging;
	int flight_reactor_aim;
	int flight_adjusted_approach;
	bool awaiting_respawn;
	bool flight_direct_approach;
	bool flight_portal_body_probed;
	int dodged_weapon_signature;
	unsigned int flight_still_frames;
	int unplanned_replans_since_action;
	int advice_effect_count, advice_countdown, advice_teleport_count, advice_executor_reactor;
	std::vector<flight_weapon_launch> weapon_launches;
	fix flight_best_distance;
	vms_vector flight_portal, flight_bypass_staging_point;
#ifdef DXX_XL_RUNTIME
	xl_route_gate gate;
	bool gate_active, gate_aim;
	bool gate_texture_aim;
	bool gate_uses_narrow_route;
	bool gate_uses_advised_pose;
	int pickup_approach_departures;
	std::vector<std::pair<int, int>> deferred_shields;
	bool pending_exit_contact;
	bool pending_teleport_contact;
	bool transport_reached_countdown_component;
	xl_route_transport_source planned_teleport;
	uint64_t exit_generation_at_contact;
	unsigned int gate_pickup_frame;
	unsigned int gate_contact_frame;
	unsigned int last_threat_repath_frame;
	fix afterburner_charge_before;
	unsigned int key_carrier_death_frame;
	route_confirmation_carried_key carried_key;
	int64_t gate_started_ticks;
	vms_vector gate_shot_target;
	vms_vector gate_shot_center;
	int gate_shot_sample, gate_sample_contact_base;
	int gate_transparent_contact_base;
	bool gate_overlay_sampled;
	unsigned int gate_sample_frame;
	unsigned int shield_search_frame;
	std::pair<int, int> key_detour_pickup{ -1, -1 };
	int timed_door_segment, timed_door_side;
	int blastable_wall;
	int last_missed_door_segment, last_missed_door_side, consecutive_door_misses;
	int timed_door_prerequisite_index;
	route_confirmation_prerequisite timed_door_receipt;
	std::array<vms_vector, 2> reactor_lateral_positions;
	unsigned int reactor_aim_started_frame, next_reactor_lateral_frame;
	unsigned int reactor_last_visible_frame, reactor_last_repath_frame;
	int guidebot_cage_wall = -1;
	bool guidebot_released_in_flight;
	int reactor_last_visible_segment, boss_repaths;
	int reactor_lateral_index;
	std::vector<unsigned char> stalled_portal_sides;
	int portal_stalls_since_action;
	int missed_portal_segment, missed_portal_side, portal_misses;
	unsigned int contact_evasion_frame;
	int contact_evasion_attempts;
	route_confirmation_crossing wall_contact_crossing;
	int gate_approach_segment;
	vms_vector gate_approach_position;
	std::vector<int> gate_path_sides;
	size_t gate_path_index;
	guided_missile_route guided_route;
	std::vector<xl_route_gate> guided_targets;
	vms_vector guided_final_aim;
	bool guided_final_aim_valid;
	int guided_waypoint, guided_projectile;
	bool guided_nearby;
#endif
};
player_flight_state Flight = {};
int Configured_player_flight = 0;
int Configured_zero_thrust = 0;
int Configured_observe_combat = 0;
int Configured_flight_destination = 0;
int Configured_flight_difficulty = 2;
int Configured_flight_boost = 0;
int Configured_flight_boost_control = 0;
int Configured_flight_respawns = 0;
int Configured_advice_observer = 0;
#ifdef DXX_XL_RUNTIME
constexpr int MAX_GATE_DEPENDENCY_DEPTH = 8;
constexpr unsigned int CONTACT_PORTAL_EVASION_FRAMES = 2 * ROUTE_CONFIRMATION_FIXED_HZ;
#endif

bool valid_object(int slot)
{
	return slot >= 0 && slot <= Highest_object_index && Objects[slot].type != OBJ_NONE &&
	       !(Objects[slot].flags & OF_SHOULD_BE_DEAD);
}

void fail(int status, const char *problem)
{
	Flight.summary->status = status;
	snprintf(Flight.summary->problem, sizeof(Flight.summary->problem), "%s", problem);
}

void finish_player_flight()
{
	if (Flight.summary->flight_zero_thrust)
		fail(ROUTE_CONFIRMATION_FAILED, "the passive pilot reached the selected action without ordinary control input");
	else
		Flight.summary->status = ROUTE_CONFIRMATION_CONFIRMED;
}

bool flight_player_matches(const object *player)
{
	return Flight.summary && player && player == ConsoleObject && player->type == OBJ_PLAYER &&
	       player->signature == Flight.summary->flight_actor_signature &&
	       player - Objects == Flight.summary->flight_actor_object;
}

flight_weapon_launch *flight_launch_for(const object *weapon)
{
	if (!weapon || weapon->type != OBJ_WEAPON)
		return nullptr;
	const auto slot = static_cast<size_t>(weapon - Objects);
	if (slot >= Flight.weapon_launches.size())
		return nullptr;
	auto &launch = Flight.weapon_launches[slot];
	return launch.frame && launch.signature == weapon->signature ? &launch : nullptr;
}

void capture_flight_player(const object &player)
{
	auto &summary = *Flight.summary;
	const auto &pilot = Players[Player_num];
	summary.actor_segment = player.segnum;
	summary.actor_position[0] = player.pos.x;
	summary.actor_position[1] = player.pos.y;
	summary.actor_position[2] = player.pos.z;
	summary.flight_actor_shields = pilot.shields;
	summary.flight_actor_energy = pilot.energy;
	summary.flight_actor_flags = pilot.flags;
	summary.flight_actor_lives = pilot.lives;
	summary.flight_actor_score = pilot.score;
	summary.flight_primary_weapon = pilot.primary_weapon;
	summary.flight_secondary_weapon = pilot.secondary_weapon;
	summary.flight_homing_ammo = pilot.secondary_ammo[HOMING_INDEX];
	summary.flight_actor_controllable = !Player_is_dead && pilot.shields >= 0 &&
	                                    player.control_type == CT_FLYING && player.movement_type == MT_PHYSICS;
}

bool choose_open_portal(object &player)
{
	const int from = player.segnum;
	if (from < 0 || from >= Num_segments)
		return false;
	Flight.summary->flight_from_segment = from;
	Flight.summary->flight_step_started_frame = Flight.summary->frame_count;
	fix best_distance = INT32_MAX;
	for (int side = 0; side < 6; ++side) {
		const int child = Segments[from].children[side];
		if (child < 0 || child >= Num_segments ||
		    find_connect_side(&Segments[child], &Segments[from]) != side)
			continue;
		vms_vector portal, center, direction, target;
		compute_center_point_on_side(&portal, &Segments[from], side);
		compute_segment_center(&center, &Segments[child]);
		vm_vec_sub(&direction, &center, &portal);
		const fix depth = vm_vec_normalize(&direction);
		if (!depth)
			continue;
		vm_vec_scale_add(&target, &portal, &direction, (std::min) (depth, 2 * player.size));
		const fix distance = vm_vec_dist(&player.pos, &target);
		if (distance >= best_distance)
			continue;
		fvi_query query = {};
		query.p0 = &player.pos;
		query.p1 = &target;
		query.startseg = from;
		query.thisobjnum = Flight.summary->flight_actor_object;
		query.rad = player.size;
		query.flags = FQ_GET_SEGLIST;
		fvi_info hit = {};
		if (find_vector_intersection(&query, &hit) != HIT_NONE || hit.hit_seg != child ||
		    hit.n_segs != 2 || hit.seglist[0] != from || hit.seglist[1] != child)
			continue;
		best_distance = distance;
		Flight.summary->flight_side = side;
		Flight.summary->flight_to_segment = child;
		Flight.target_pos = target;
		Flight.flight_portal = portal;
	}
	return Flight.summary->flight_side >= 0;
}

#ifdef DXX_XL_RUNTIME
vms_vector flight_side_normal(int segment, int side);

#ifdef DXX_XL_RUNTIME
bool recover_portal_approach(const object &player, int from, int side, int child)
{
	const auto &summary = *Flight.summary;
	const auto &entry = Flight.wall_contact_crossing;
	const auto &reverse = summary.flight_last_crossing;
	if (Configured_zero_thrust || !entry.frame || entry.frame + 1 != summary.frame_count ||
	    entry.from != from || entry.side != side || entry.to != child || reverse.frame != summary.frame_count ||
	    reverse.from != child || reverse.to != from || reverse.side != find_connect_side(&Segments[from], &Segments[child]) ||
	    !(WALL_IS_DOORWAY(&Segments[from], side) & WID_FLY_FLAG))
		return false;

	auto origin = player.pos;
	fvi_query query = {};
	query.p0 = &origin;
	query.startseg = from;
	query.thisobjnum = summary.flight_actor_object;
	query.flags = FQ_GET_SEGLIST;
	const auto clear_crossing = [&](vms_vector &target, fix radius) {
		query.p1 = &target;
		query.rad = radius;
		fvi_info hit = {};
		return find_vector_intersection(&query, &hit) == HIT_NONE && hit.hit_seg == child && hit.n_segs == 2 &&
		       hit.seglist[0] == from && hit.seglist[1] == child;
	};
	if (clear_crossing(Flight.target_pos, player.size + player.size / 4))
		return false;

	// A crossing next to a wall can leave the ship in range of the entry face
	// when it turns for the next step. Aim deeper into the room with wall clearance
	// along the entire path and require the same directional crossing.
	int vertices[4];
	const int count = get_side_verts(vertices, from, side);
	const auto normal = flight_side_normal(from, side);
	vms_vector center;
	compute_segment_center(&center, &Segments[child]);
	fix best = INT32_MAX;
	const auto consider = [&](const vms_vector &opening) {
		for (int depth : { 2, 3, 4 }) {
			vms_vector target;
			vm_vec_scale_add(&target, &opening, &normal, -depth * player.size);
			const fix score = vm_vec_dist_quick(&target, &center) + vm_vec_dist_quick(&target, &player.pos) / 8;
			if (score < best && clear_crossing(target, 2 * player.size)) {
				Flight.target_pos = target;
				best = score;
			}
		}
	};
	consider(Flight.flight_portal);
	for (int corner = 0; corner < count; ++corner) {
		vms_vector midpoint;
		vm_vec_avg(&midpoint, &Vertices[vertices[corner]], &Vertices[vertices[(corner + 1) % count]]);
		for (const auto &point : { midpoint, Vertices[vertices[corner]] }) {
			vms_vector offset;
			vm_vec_sub(&offset, &point, &Flight.flight_portal);
			for (fix inset : { F1_0 / 3, F1_0 / 2, F1_0 * 2 / 3 }) {
				vms_vector opening;
				vm_vec_scale_add(&opening, &Flight.flight_portal, &offset, inset);
				consider(opening);
			}
		}
	}
	if (best == INT32_MAX)
		return false;
	fprintf(stderr, "ROUTE-FLIGHT recovered portal approach from=%d:%d to=%d frame=%u\n", from, side, child, summary.frame_count);
	return true;
}
#endif

bool prepare_flight_step(object &player, int side)
{
	const int from = player.segnum;
	if (from < 0 || from >= Num_segments || side < 0 || side >= 6)
		return false;
	const int child = Segments[from].children[side];
	if (child < 0 || child >= Num_segments || find_connect_side(&Segments[child], &Segments[from]) != side)
		return false;
	Flight.summary->flight_from_segment = from;
	Flight.summary->flight_side = side;
	Flight.summary->flight_to_segment = child;
	Flight.summary->flight_entry_blocked = xl_blocked_entry(Flight.summary->flight_actor_object, from, side);
	Flight.summary->flight_step_started_frame = Flight.summary->frame_count;
	Flight.summary->flight_crossing_frame = 0;
	Flight.flight_staging = 0;
	Flight.flight_reactor_aim = 0;
	Flight.flight_adjusted_approach = 0;
	Flight.flight_portal_body_probed = false;
#ifdef DXX_XL_RUNTIME
	Flight.contact_evasion_frame = 0;
	Flight.contact_evasion_attempts = 0;
#endif
	Flight.flight_still_frames = 0;
	Flight.flight_best_distance = INT32_MAX;
	const int wall = Segments[from].sides[side].wall_num;
	const bool blocked = !(WALL_IS_DOORWAY(&Segments[from], side) & WID_FLY_FLAG);
	Flight.blastable_wall = blocked && wall >= 0 && wall < Num_walls && Walls[wall].type == WALL_BLASTABLE ? wall : -1;
	Flight.flight_fire = blocked && wall >= 0 && wall < Num_walls &&
	                     (Walls[wall].type == WALL_DOOR || Walls[wall].type == WALL_BLASTABLE);
	compute_center_point_on_side(&Flight.flight_portal, &Segments[from], side);
	vms_vector center, direction;
	compute_segment_center(&center, &Segments[child]);
	vm_vec_sub(&direction, &center, &Flight.flight_portal);
	const fix depth = vm_vec_normalize(&direction);
	if (!depth)
		return false;
	vm_vec_scale_add(&Flight.target_pos, &Flight.flight_portal, &direction, (std::min) (depth, 2 * player.size));
	if (get_seg_masks(&Flight.target_pos, child, 0, __FILE__, __LINE__).centermask) {
		const auto normal = flight_side_normal(from, side);
		vms_vector interior;
		vm_vec_scale_add(&interior, &Flight.flight_portal, &normal, -2 * player.size);
		if (!get_seg_masks(&interior, child, 0, __FILE__, __LINE__).centermask) {
			Flight.target_pos = interior;
			fprintf(stderr, "ROUTE-FLIGHT portal target moved into child source=%d:%d child=%d\n", from, side, child);
		}
	}
#ifdef DXX_XL_RUNTIME
	if (recover_portal_approach(player, from, side, child)) {
		Flight.flight_direct_approach = true;
		return true;
	}
#endif
	fvi_query query = {};
	query.p0 = &player.pos;
	query.p1 = &Flight.target_pos;
	query.startseg = from;
	query.thisobjnum = Flight.summary->flight_actor_object;
	query.rad = player.size;
	fvi_info hit = {};
	const int fate = find_vector_intersection(&query, &hit);
	Flight.flight_direct_approach = fate == HIT_NONE && hit.hit_seg == child;
	if (fate == HIT_WALL &&
	    (hit.hit_side_seg != from || hit.hit_side != side))
		Flight.flight_staging = 1;
	return true;
}

bool flight_target_visible(const vms_vector &from, int segment, const object &target, fix range);

const object *flight_key_carrier(const xl_route_gate &gate)
{
	if (!valid_object(gate.source_object))
		return nullptr;
	const auto &robot = Objects[gate.source_object];
	return robot.type == OBJ_ROBOT && robot.signature == gate.source_signature && robot.shields >= 0 &&
	               !(robot.flags & (OF_EXPLODING | OF_SHOULD_BE_DEAD))
	           ? &robot
	           : nullptr;
}

bool find_switch_overlay_aim(const object &player, const xl_route_gate &gate, vms_vector &aim, bool remote = false,
                             fix ray_radius = 0, int ray_owner = -1)
{
	auto &segment = Segments[gate.source_segment];
	const auto overlay = segment.sides[gate.source_side].tmap_num2;
	if (!(overlay & 0x3fff))
		return false;
	int corners[4];
	if (get_side_verts(corners, gate.source_segment, gate.source_side) != 4)
		return false;
	bool thin = false;
	for (int corner = 0; corner < 4; ++corner)
		thin |= vm_vec_dist(&Vertices[corners[corner]], &Vertices[corners[(corner + 1) % 4]]) < 2 * player.size;
	if (!thin && !remote)
		return false;
	const auto interpolate = [](const vms_vector &a, const vms_vector &b, fix fraction) {
		vms_vector direction, result;
		vm_vec_sub(&direction, &b, &a);
		vm_vec_scale_add(&result, &a, &direction, fraction);
		return result;
	};
	constexpr int divisions = 32;
	std::array<std::array<bool, divisions>, divisions> opaque = {};
	const auto surface_point = [&](int row, int column) {
		const auto first = interpolate(Vertices[corners[0]], Vertices[corners[1]], column * F1_0 / divisions);
		const auto last = interpolate(Vertices[corners[3]], Vertices[corners[2]], column * F1_0 / divisions);
		return interpolate(first, last, row * F1_0 / divisions);
	};
	for (int row = 1; row < divisions; ++row) {
		for (int column = 1; column < divisions; ++column) {
			auto point = surface_point(row, column);
			fix u, v;
			find_hitpoint_uv(&u, &v, nullptr, &point, &segment, gate.source_side, 0);
			opaque[row][column] = !xl_texture_pixel_transparency(overlay & 0x3fff, (overlay >> 14) & 3, u, v);
		}
	}
	int best = INT32_MAX;
	for (int row = 2; row < divisions - 1; ++row) {
		for (int column = 2; column < divisions - 1; ++column) {
			if (!opaque[row][column])
				continue;
			const bool opaque_margin = opaque[row - 1][column] && opaque[row + 1][column] && opaque[row][column - 1] && opaque[row][column + 1];
			const int x = column - divisions / 2, y = row - divisions / 2;
			int score = x * x + y * y + (opaque_margin ? 0 : divisions * divisions);
			auto point = surface_point(row, column);
			if (ray_radius) {
				vms_vector direction;
				vm_vec_normalized_dir(&direction, &point, &player.pos);
				const auto alignment = vm_vec_dot(&direction, &player.orient.fvec);
				if (alignment <= 0)
					continue;
				// Favor the opaque impact that needs the least turn from the live missile
				score = F1_0 - alignment + (opaque_margin ? 0 : F1_0 / (divisions * divisions));
			}
			if (score < best) {
				if (remote) {
					vms_vector from = player.pos, direction, end;
					vm_vec_sub(&direction, &point, &from);
					if (!vm_vec_normalize(&direction))
						continue;
					vm_vec_scale_add(&end, &point, &direction, F1_0);
					fvi_query query = {};
					query.p0 = &from;
					query.p1 = &end;
					query.startseg = player.segnum;
					query.thisobjnum = ray_owner < 0 ? Flight.summary->flight_actor_object : ray_owner;
					query.rad = ray_radius;
					query.flags = FQ_TRANSPOINT;
					fvi_info hit = {};
					if (find_vector_intersection(&query, &hit) != HIT_WALL || hit.hit_side_seg != gate.source_segment || hit.hit_side != gate.source_side)
						continue;
					if (ray_radius) {
						fix u, v;
						find_hitpoint_uv(&u, &v, nullptr, &hit.hit_pnt, &segment, gate.source_side, 0);
						if (xl_texture_pixel_transparency(overlay & 0x3fff, (overlay >> 14) & 3, u, v))
							continue;
					}
				}
				best = score;
				aim = point;
			}
		}
	}
	return best != INT32_MAX;
}

bool enter_flight_gate_source(object &player, const xl_route_gate &gate)
{
	if (player.segnum != Flight.gate_approach_segment)
		return false;
	if (gate.kind == xl_route_gate_kind::contact)
		return prepare_flight_step(player, gate.source_side);
	Flight.flight_reactor_aim = 0;
	Flight.flight_staging = 0;
	Flight.gate_texture_aim = false;
	Flight.flight_fire = gate.kind == xl_route_gate_kind::shoot || gate.kind == xl_route_gate_kind::open_door;
	if (gate.kind == xl_route_gate_kind::pickup) {
		if (!valid_object(gate.source_object) || Objects[gate.source_object].signature != gate.source_signature)
			return false;
		Flight.target_pos = Objects[gate.source_object].pos;
	} else if (gate.kind == xl_route_gate_kind::key_carrier) {
		if (!flight_key_carrier(gate))
			return false;
		Flight.target_pos = Flight.gate_approach_position;
	} else if (gate.kind == xl_route_gate_kind::wait_for_object_removal) {
		Flight.target_pos = player.pos;
	} else {
		compute_center_point_on_side(&Flight.gate_shot_center, &Segments[gate.source_segment], gate.source_side);
		Flight.gate_shot_target = Flight.gate_shot_center;
		Flight.gate_shot_sample = 0;
		Flight.gate_sample_contact_base = Flight.summary->flight_selected_wall_shot_contacts;
		Flight.gate_transparent_contact_base = Flight.summary->flight_transparent_switch_contacts;
		Flight.gate_overlay_sampled = false;
		Flight.gate_sample_frame = Flight.summary->frame_count;
		const auto normal = flight_side_normal(gate.source_segment, gate.source_side);
		if (Flight.guided_route.point_count) {
			const auto &first = Flight.guided_route.points[0];
			Flight.target_pos = Flight.gate_approach_position;
			Flight.gate_shot_target = { first.position[0], first.position[1], first.position[2] };
			Flight.gate_texture_aim = true;
		} else if (gate.kind == xl_route_gate_kind::open_door) {
			const auto &position = Flight.gate_approach_position;
			const int origin[] = { position.x, position.y, position.z };
			const int wall = Segments[gate.source_segment].sides[gate.source_side].wall_num;
			int aim[3];
			if (!level_metadata_door_shot_aim_from_position(player.segnum, origin, wall, aim))
				return false;
			Flight.target_pos = position;
			Flight.gate_shot_target = { aim[0], aim[1], aim[2] };
			const auto &pilot = Players[Player_num];
			fprintf(stderr, "ROUTE-FLIGHT door loadout weapon=%d ballistic_ammo=%d energy=%d room=%d side=%d\n",
			        pilot.primary_weapon, pilot.primary_ammo[VULCAN_INDEX], pilot.energy, gate.source_segment, gate.source_side);
		} else if (Flight.gate_approach_segment == gate.source_segment) {
			Flight.gate_texture_aim = find_switch_overlay_aim(player, gate, Flight.gate_shot_target);
			vm_vec_scale_add(&Flight.target_pos, &Flight.gate_shot_center, &normal, 2 * player.size);
			if (Flight.gate_texture_aim)
				fprintf(stderr, "ROUTE-FLIGHT thin switch opaque point fixed=(%d,%d,%d)\n",
				        Flight.gate_shot_target.x, Flight.gate_shot_target.y, Flight.gate_shot_target.z);
		} else
			Flight.target_pos = Flight.gate_approach_position;
		fprintf(stderr, "ROUTE-FLIGHT switch approach from %d to %d:%d overlay=%hu\n", player.segnum, gate.source_segment, gate.source_side,
		        Segments[gate.source_segment].sides[gate.source_side].tmap_num2);
	}
	Flight.gate_aim = Flight.flight_fire;
	Flight.summary->flight_from_segment = player.segnum;
	Flight.summary->flight_side = Flight.summary->flight_to_segment = -1;
	Flight.summary->flight_crossing_frame = 0;
	return true;
}

int find_remote_switch_approach(const object &player, const xl_route_gate &gate,
                                const dxx_route::route_search_result &search, vms_vector &position,
                                bool require_remote = false)
{
	if (gate.kind != xl_route_gate_kind::shoot && gate.kind != xl_route_gate_kind::open_door)
		return -1;
	const int wall = Segments[gate.source_segment].sides[gate.source_side].wall_num;
	const bool overlay_shot = gate.kind == xl_route_gate_kind::shoot &&
	                          (Segments[gate.source_segment].sides[gate.source_side].tmap_num2 & 0x3fff);
	const auto &weapon = Weapon_info[Primary_weapon_to_weapon_info[Players[Player_num].primary_weapon]];
	const fix shot_range = (std::min) (i2f(320), fixmul(weapon.speed[Difficulty_level], weapon.lifetime));
	vms_vector target;
	compute_center_point_on_side(&target, &Segments[gate.source_segment], gate.source_side);
	int selected = -1;
	double best = 0;
	for (int segment : search.visit_order) {
		if (require_remote && segment == gate.source_segment)
			continue;
		const double distance = search.nodes[segment].distance;
		if (selected >= 0 && distance >= best)
			continue;
		vms_vector candidate;
		compute_segment_center(&candidate, &Segments[segment]);
		const fix range = vm_vec_dist_quick(&candidate, &target);
		if (range > shot_range)
			continue;
		const double cost = distance + (overlay_shot ? 2.0 * (std::max) (0.0, f2fl(range) - 60.0) : 0.0);
		if (selected >= 0 && cost >= best)
			continue;
		for (int side = -1; side < MAX_SIDES_PER_SEGMENT; ++side) {
			if (side >= 0) {
				vms_vector center;
				compute_center_point_on_side(&center, &Segments[segment], side);
				const auto normal = flight_side_normal(segment, side);
				vm_vec_scale_add(&candidate, &center, &normal, player.size + F1_0 / 2);
			}
			const int from[] = { candidate.x, candidate.y, candidate.z };
			int aim[3];
			const bool shootable = gate.kind == xl_route_gate_kind::open_door
			                           ? level_metadata_door_shot_aim_from_position(segment, from, wall, aim)
			                           : level_metadata_wall_shootable_from_position(segment, from, wall);
			if (!shootable)
				continue;
			position = candidate;
			selected = segment;
			best = cost;
			break;
		}
	}
	return selected;
}

bool portal_has_narrow_opposite_edges(int segment, int side, fix diameter)
{
	int vertices[4];
	if (get_side_verts(vertices, segment, side) != 4)
		return false;
	fix edge[4];
	for (int index = 0; index < 4; ++index)
		edge[index] = vm_vec_dist(&Vertices[vertices[index]], &Vertices[vertices[(index + 1) % 4]]);
	return (edge[0] < diameter && edge[2] < diameter) || (edge[1] < diameter && edge[3] < diameter);
}

bool prepare_flight_gate(object &player, const xl_route_gate &gate,
                         const dxx_route::route_search_result &search,
                         int acquired_key_flag = 0, bool allow_remote = false, const flight_firing_pose *pose = nullptr)
{
	int approach = pose ? pose->segment : gate.source_segment;
	vms_vector position = pose ? pose->position : vms_vector{};
	const bool guided = Flight.guided_route.point_count && gate.kind == xl_route_gate_kind::shoot;
	if (gate.kind == xl_route_gate_kind::wait_for_object_removal)
		approach = player.segnum;
	if (guided) {
		const auto &launch = Flight.guided_route.launch;
		approach = launch.segment;
		position = { launch.position[0], launch.position[1], launch.position[2] };
	}
	if (gate.kind == xl_route_gate_kind::pickup && valid_object(gate.source_object)) {
		const auto &item = Objects[gate.source_object];
		if (item.signature == gate.source_signature && item.segnum >= 0 && item.segnum < Num_segments) {
			// A moving drop can keep its owner room after its center crossed a portal.
			const int physical_room = find_point_seg(&item.pos, item.segnum);
			if (physical_room >= 0)
				approach = physical_room;
		}
	}
	auto path = dxx_route::build_route_path(search, approach);
	if (gate.kind == xl_route_gate_kind::key_carrier) {
		const auto *robot = flight_key_carrier(gate);
		if (!robot)
			return false;
		double best = 0.0;
		int firing_room = -1;
		const auto consider = [&](int segment, const vms_vector &candidate) {
			const double cost = search.nodes[segment].distance + f2fl(vm_vec_dist_quick(&candidate, &robot->pos));
			if ((firing_room < 0 || cost < best) && flight_target_visible(candidate, segment, *robot, i2f(100))) {
				position = candidate;
				firing_room = segment;
				best = cost;
			}
		};
		consider(player.segnum, player.pos);
		for (int segment : search.visit_order) {
			vms_vector center;
			compute_segment_center(&center, &Segments[segment]);
			consider(segment, center);
		}
		if (firing_room >= 0) {
			approach = firing_room;
			path = dxx_route::build_route_path(search, approach);
		} else if (path.reached)
			compute_segment_center(&position, &Segments[approach]);
		const int key = robot->contains_id - POW_KEY_BLUE;
		if (robot->contains_type != OBJ_POWERUP || robot->contains_count < 1 || key < 0 || key >= 3)
			return false;
		acquired_key_flag = KEY_BLUE << key;
	} else if (!guided && !pose && (gate.kind == xl_route_gate_kind::open_door || (!path.reached && allow_remote))) {
		approach = find_remote_switch_approach(player, gate, search, position);
		path = dxx_route::build_route_path(search, approach);
	} else if (!guided && !pose && gate.kind == xl_route_gate_kind::shoot && !path.sides.empty()) {
		const int from = path.segments[path.segments.size() - 2], side = path.sides.back();
		if (portal_has_narrow_opposite_edges(from, side, 2 * player.size)) {
			const int remote = find_remote_switch_approach(player, gate, search, position, true);
			if (remote >= 0) {
				approach = remote;
				path = dxx_route::build_route_path(search, approach);
			}
		}
	}
	if (!path.reached)
		return false;
	Flight.gate_approach_segment = approach;
	Flight.gate_approach_position = position;
	Flight.gate_aim = false;
	if (!(path.sides.empty() ? enter_flight_gate_source(player, gate)
	                         : prepare_flight_step(player, path.sides.front())))
		return false;
	Flight.gate = gate;
	Flight.gate_active = true;
	if (!guided) {
		// A resupply detour replaces the active shot. Replan it after the pickup
		Flight.guided_route = {};
		Flight.guided_targets.clear();
	}
	Flight.gate_uses_narrow_route = false;
	Flight.gate_uses_advised_pose = pose != nullptr;
	Flight.pickup_approach_departures = 0;
	Flight.gate_path_sides = std::move(path.sides);
	Flight.gate_path_index = 0;
	Flight.gate_pickup_frame = 0;
	Flight.gate_contact_frame = 0;
	Flight.key_carrier_death_frame = 0;
	Flight.gate_started_ticks = Flight.summary->elapsed_ticks;
	const int target_wall = gate.target_segment >= 0 ? Segments[gate.target_segment].sides[gate.target_side].wall_num : -1;
	const int wall_flags = target_wall >= 0 && target_wall < Num_walls ? Walls[target_wall].flags : -1;
	int powerup = -1;
	if (gate.kind == xl_route_gate_kind::pickup && valid_object(gate.source_object))
		powerup = Objects[gate.source_object].id;
	else if (gate.kind == xl_route_gate_kind::key_carrier) {
		powerup = Objects[gate.source_object].contains_id;
		auto &carrier = Flight.carried_key;
		if (carrier.robot_object != gate.source_object || carrier.robot_signature != gate.source_signature || carrier.powerup != powerup) {
			carrier = {};
			carrier.robot_object = gate.source_object;
			carrier.robot_signature = gate.source_signature;
			carrier.robot_segment = gate.source_segment;
			carrier.powerup = powerup;
		}
	}
	auto &receipt = Flight.summary->flight_pending_prerequisite;
	receipt = {};
	receipt.kind = static_cast<int>(gate.kind);
	receipt.trigger = gate.trigger;
	receipt.source_segment = gate.source_segment;
	receipt.source_side = gate.source_side;
	receipt.object = gate.source_object;
	receipt.signature = gate.source_signature;
	receipt.target_segment = gate.target_segment;
	receipt.target_side = gate.target_side;
	receipt.unlock_only = gate.unlock_only;
	receipt.acquired_key_flag = acquired_key_flag;
	receipt.firing_segment = approach;
	receipt.target_wall_flags_before = wall_flags;
	receipt.target_wall_flags_after = -1;
	if (gate.kind == xl_route_gate_kind::wait_for_object_removal) {
		receipt.wait_wall_type_before = Walls[target_wall].type;
		receipt.wait_countdown_before = Countdown_timer;
	}
	receipt.crossing_destination = -1;
	receipt.pickup_powerup = powerup;
	fprintf(stderr, "ROUTE-FLIGHT prerequisite kind=%d source=%d:%d trigger=%d target=%d:%d frame=%u\n",
	        static_cast<int>(gate.kind), gate.source_segment, gate.source_side, gate.trigger, gate.target_segment,
	        gate.target_side, Flight.summary->frame_count);
	return true;
}

bool advance_flight_gate(object &player)
{
	if (Flight.gate_path_index >= Flight.gate_path_sides.size()) {
		fail(ROUTE_CONFIRMATION_FAILED, "the selected contact switch was crossed without its expected effect");
		return false;
	}
	++Flight.gate_path_index;
	if (Flight.gate_path_index == Flight.gate_path_sides.size())
		return enter_flight_gate_source(player, Flight.gate);
	return prepare_flight_step(player, Flight.gate_path_sides[Flight.gate_path_index]);
}

bool plan_flight_keys_toward(object &player, const dxx_route::route_snapshot &snapshot,
                             const dxx_route::route_query &query,
                             const dxx_route::route_search_result &search, const std::vector<int> &destinations,
                             bool search_key_gates = false, int pending_keys = 0);

bool plan_flight_gate(object &player, const xl_route_gate &gate,
                      const dxx_route::route_snapshot &snapshot,
                      const dxx_route::route_query &query,
                      const dxx_route::route_search_result &search,
                      const dxx_route::route_search_result &relaxed,
                      std::array<int, MAX_GATE_DEPENDENCY_DEPTH> &seen, int depth,
                      int pending_keys = 0, int alternate_attempts = 3)
{
	if (prepare_flight_gate(player, gate, search, 0, gate.kind == xl_route_gate_kind::shoot))
		return true;
	if (depth >= static_cast<int>(seen.size()))
		return false;
	auto path = dxx_route::build_route_path(relaxed, gate.source_segment);
	if (!path.reached) {
		vms_vector position;
		path = dxx_route::build_route_path(relaxed, find_remote_switch_approach(player, gate, relaxed, position));
	}
	if (!path.reached) {
		fprintf(stderr, "ROUTE-FLIGHT no prerequisite approach source=%d:%d trigger=%d\n",
		        gate.source_segment, gate.source_side, gate.trigger);
		return plan_flight_keys_toward(player, snapshot, query, search, { gate.source_segment }, true, pending_keys);
	}
	for (size_t index = 0; index < path.sides.size(); ++index) {
		const int from = path.segments[index], side = path.sides[index];
		const auto &edge = snapshot.topology.segments[from].sides[side];
		if (search.nodes[edge.child].reachable)
			continue;
		if (edge.wall < 0)
			return false;
		if (std::find(seen.begin(), seen.begin() + depth, edge.wall) != seen.begin() + depth) {
			fprintf(stderr, "ROUTE-FLIGHT prerequisite approach depends on its own gate at %d:%d wall=%d\n", from, side, edge.wall);
			if (alternate_attempts == 3 && gate.kind == xl_route_gate_kind::shoot && prepare_flight_gate(player, gate, search, 0, true))
				return true;
			if (!alternate_attempts)
				return false;
			auto alternative = query;
			alternative.navigator.blocked_entry_sides[from] |= 1u << side;
			const auto alternate_topology = xl_route_search_authored_gates(snapshot, alternative);
			return plan_flight_gate(player, gate, snapshot, alternative, search, alternate_topology, seen, depth, pending_keys, alternate_attempts - 1);
		}
		Flight.summary->flight_blocked_segment = from;
		Flight.summary->flight_blocked_side = side;
		Flight.summary->flight_blocked_wall = edge.wall;
		seen[depth] = edge.wall;
		const auto openers = xl_route_flight_gates(from, side);
		for (const auto &opener : openers) {
			fprintf(stderr, "ROUTE-FLIGHT evaluating opener source=%d:%d trigger=%d wall=%d reachable=%d\n",
			        opener.source_segment, opener.source_side, opener.trigger, edge.wall,
			        search.nodes[opener.source_segment].reachable);
			if (plan_flight_gate(player, opener, snapshot, query, search, relaxed, seen, depth + 1, pending_keys, alternate_attempts))
				return true;
		}
		return false;
	}
	return false;
}

bool plan_reactor_pickup_gate(object &player, int reactor_segment,
                              const dxx_route::route_snapshot &snapshot, const dxx_route::route_query &query,
                              const dxx_route::route_search_result &search)
{
	const auto candidates = xl_route_pickup_gates(reactor_segment);
	for (const auto &gate : candidates)
		if (prepare_flight_gate(player, gate, search))
			return true;
	if (candidates.empty())
		return false;
	const auto relaxed = xl_route_search_authored_gates(snapshot, query);
	std::array<int, MAX_GATE_DEPENDENCY_DEPTH> seen = {};
	for (const auto &gate : candidates) {
		if (plan_flight_gate(player, gate, snapshot, query, search, relaxed, seen, 0))
			return true;
	}
	return false;
}

bool plan_flight_shield_pickup(object &player, const dxx_route::route_search_result &search,
                               int reactor_slot = -1, int shield_threshold = 45, double max_approach = 260.0)
{
	const auto &summary = *Flight.summary;
	if (Players[Player_num].shields >= i2f(shield_threshold))
		return false;
	const auto *reactor = valid_object(reactor_slot) && Objects[reactor_slot].type == OBJ_CNTRLCEN ? &Objects[reactor_slot] : nullptr;
	int shield_detours = 0;
	for (int i = summary.flight_prerequisite_count - 1; i >= 0; --i) {
		const auto &step = summary.flight_prerequisites[i];
		if (step.kind != static_cast<int>(xl_route_gate_kind::pickup))
			continue;
		if (reactor && step.target_segment == reactor->segnum)
			break;
		if (step.target_segment < 0 && !step.acquired_key_flag && step.pickup_powerup == POW_SHIELD_BOOST)
			++shield_detours;
	}
	if (shield_detours >= 2)
		return false;
	int nearest = -1;
	double best_cost = max_approach;
	for (int slot = 0; slot <= Highest_object_index; ++slot) {
		const auto &item = Objects[slot];
		if (!valid_object(slot) || item.type != OBJ_POWERUP || item.id != POW_SHIELD_BOOST ||
		    item.segnum < 0 || item.segnum >= static_cast<int>(search.nodes.size()))
			continue;
		const std::pair<int, int> identity{ slot, item.signature };
		if (std::find(Flight.deferred_shields.begin(), Flight.deferred_shields.end(), identity) != Flight.deferred_shields.end())
			continue;
		const auto &node = search.nodes[item.segnum];
		if (!node.reachable || node.distance >= best_cost)
			continue;
		if (reactor) {
			const auto path = dxx_route::build_route_path(search, item.segnum);
			const bool crosses_reactor = std::any_of(path.segments.begin(), path.segments.end(), [&](int segment) {
				if (segment == player.segnum)
					return false;
				vms_vector center;
				compute_segment_center(&center, &Segments[segment]);
				return vm_vec_dist(&center, &reactor->pos) < reactor->size + player.size;
			});
			if (crosses_reactor)
				continue;
		}
		nearest = slot;
		best_cost = node.distance;
	}
	if (nearest < 0)
		return false;
	const auto &item = Objects[nearest];
	const xl_route_gate pickup = { xl_route_gate_kind::pickup, item.segnum, -1, nearest, item.signature, -1, -1, -1, false };
	return prepare_flight_gate(player, pickup, search);
}

enum class flight_supply { combat,
	                       single_homing,
	                       cloak,
	                       plasma };

bool plan_flight_combat_supplies(object &player, const dxx_route::route_search_result &search,
                                 flight_supply mode = flight_supply::combat, int cloak_shield_threshold = 60)
{
	const auto &pilot = Players[Player_num];
	const bool needs_homing = pilot.secondary_ammo[HOMING_INDEX] < 2;
	const bool needs_smart = pilot.secondary_ammo[SMART_INDEX] == 0;
	const bool needs_energy = pilot.primary_weapon == LASER_INDEX && pilot.energy < i2f(15);
	const bool can_top_up_energy = pilot.primary_weapon == LASER_INDEX && pilot.shields >= i2f(65) &&
	                               pilot.energy < i2f(80) && (pilot.flags & PLAYER_FLAGS_AFTERBURNER);
	const bool cloak_only = mode == flight_supply::cloak;
	const bool plasma_only = mode == flight_supply::plasma;
	const bool needs_primary_upgrade = pilot.primary_weapon == LASER_INDEX && pilot.laser_level <= MAX_LASER_LEVEL &&
	                                   !(pilot.primary_weapon_flags & (1 << PLASMA_INDEX)) &&
	                                   pilot.shields >= i2f(55) && pilot.energy >= i2f(50);
	const bool needs_protection = pilot.shields < i2f(cloak_only ? cloak_shield_threshold : 45) && !(pilot.flags & PLAYER_FLAGS_CLOAKED);
	const double protection_range = cloak_only ? (pilot.shields < i2f(20) ? 550.0 : 260.0) : 160.0;
	if ((mode == flight_supply::single_homing && !needs_homing) || (cloak_only && !needs_protection) ||
	    (plasma_only && !needs_primary_upgrade) ||
	    (mode == flight_supply::combat && (pilot.shields < i2f(30) ||
	                                       (!needs_homing && !needs_smart && !needs_energy && !can_top_up_energy && !needs_protection))))
		return false;
	int nearest = -1;
	double best_cost = cloak_only ? protection_range : plasma_only ? 700.0
	                                                               : 450.0;
	for (int slot = 0; slot <= Highest_object_index; ++slot) {
		const auto &item = Objects[slot];
		if (!valid_object(slot) || item.type != OBJ_POWERUP ||
		    item.segnum < 0 || item.segnum >= static_cast<int>(search.nodes.size()))
			continue;
		const bool useful_pack = item.id == POW_HOMING_AMMO_4 && needs_homing && needs_smart;
		const bool useful_smart = item.id == POW_SMARTBOMB_WEAPON && needs_smart && (needs_homing || item.segnum == player.segnum);
		const auto &node = search.nodes[item.segnum];
		const bool useful_homing = item.id == POW_HOMING_AMMO_1 && needs_homing && node.distance < 200.0;
		const bool useful_energy = item.id == POW_ENERGY &&
		                           ((needs_energy && node.distance < 260.0) ||
		                            (can_top_up_energy && node.distance < 150.0));
		const bool useful_protection = item.id == POW_CLOAK && needs_protection && node.distance < protection_range;
		bool useful = useful_pack || useful_smart || useful_energy || useful_protection;
		if (mode == flight_supply::single_homing)
			useful = useful_homing;
		else if (cloak_only)
			useful = useful_protection;
		else if (plasma_only)
			useful = item.id == POW_PLASMA_WEAPON;
		if (!useful)
			continue;
		if (node.reachable && node.distance < best_cost) {
			nearest = slot;
			best_cost = node.distance;
		}
	}
	if (nearest < 0)
		return false;
	const auto &item = Objects[nearest];
	fprintf(stderr, "ROUTE-FLIGHT combat supplies object=%d signature=%d room=%d approach=%.1f\n", nearest, item.signature, item.segnum, best_cost);
	const xl_route_gate pickup = { xl_route_gate_kind::pickup, item.segnum, -1, nearest, item.signature, -1, -1, -1, false };
	return prepare_flight_gate(player, pickup, search);
}

void add_robot_exposure_costs(const dxx_route::route_snapshot &snapshot, dxx_route::route_query &query, double weight = 1.5)
{
	auto &cost = query.navigator.segment_entry_penalties;
	cost.assign(snapshot.topology.segments.size(), 0);
	for (int slot = 0; slot <= Highest_object_index; ++slot) {
		const auto &robot = Objects[slot];
		if (robot.type != OBJ_ROBOT || robot.id >= N_robot_types || Robot_info[robot.id].companion ||
		    robot.shields < 0 || (robot.flags & (OF_EXPLODING | OF_SHOULD_BE_DEAD)))
			continue;
		for (int segment = 0; segment < Num_segments; ++segment) {
			const auto &center = snapshot.topology.segments[segment].center;
			if (!center.valid)
				continue;
			const vms_vector position = { center.value[0], center.value[1], center.value[2] };
			const fix distance = vm_vec_dist_quick(&position, &robot.pos);
			if (distance < i2f(100) && flight_target_visible(position, segment, robot, i2f(100)))
				cost[segment] += weight * f2fl(i2f(100) - distance);
		}
	}
}

bool capture_flight_route(const object &player, dxx_route::route_snapshot &snapshot,
                          dxx_route::route_query &query)
{
	const auto *view = level_metadata_route_view_current(Flight.summary->flight_actor_object);
	if (!view || !dxx_route::build_route_snapshot(*view, snapshot) || snapshot.state.start_segment != player.segnum)
		return false;
	// A tight passage may be traversable at speed even when its room center cannot hold the ship.
	query.navigator.radius = Flight.timed_door_segment >= 0 ? 0 : player.size;
	query.navigator.prefers_continuous_motion = Flight.timed_door_segment >= 0;
	if (Flight.timed_door_segment >= 0)
		snapshot.state.segments[Flight.timed_door_segment].sides[Flight.timed_door_side].flyable = true;
	query.navigator.opens_hidden_doors_by_contact = true;
	query.navigator.traverses_open_locked_doors = true;
	auto &blocked_sides = query.navigator.blocked_entry_sides;
	blocked_sides = Flight.stalled_portal_sides;
	const int actor = Flight.summary->flight_actor_object;
	for (int segment = 0; segment < Num_segments; ++segment) {
		for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
			if (xl_blocked_entry(actor, segment, side))
				blocked_sides[segment] |= 1u << side;
		}
	}
	query.progression.key_mask = snapshot.state.key_mask;
	const bool time_to_avoid_exposure = !Control_center_destroyed || (reactor_countdown_is_active() && Countdown_timer > i2f(30));
	const int exposure_shields = Control_center_destroyed ? 30 : 15;
	if (Flight.summary->flight_destination != 0 && !Configured_zero_thrust && time_to_avoid_exposure &&
	    Players[Player_num].shields < i2f(exposure_shields))
		add_robot_exposure_costs(snapshot, query);
	return true;
}

bool repath_flight_gate(object &player)
{
	if (!Flight.gate_active)
		return false;
	const auto gate = Flight.gate;
	const auto receipt = Flight.summary->flight_pending_prerequisite;
	const auto started_ticks = Flight.gate_started_ticks;
	const unsigned int contact_frame = Flight.gate_contact_frame;
	const bool remote = Flight.gate_approach_segment != gate.source_segment;
	const bool advised_pose = Flight.gate_uses_advised_pose;
	const flight_firing_pose pose = { Flight.gate_approach_segment, Flight.gate_approach_position };
	const bool narrow = Flight.gate_uses_narrow_route;
	const int pickup_departures = Flight.pickup_approach_departures;
	dxx_route::route_snapshot snapshot;
	dxx_route::route_query query;
	if (!capture_flight_route(player, snapshot, query))
		return false;
	if (narrow)
		query.navigator.radius = 0;
	if (advised_pose)
		add_robot_exposure_costs(snapshot, query, 1.0);
	if (!prepare_flight_gate(player, gate, dxx_route::search_routes(snapshot, query, false), receipt.acquired_key_flag,
	                         remote, advised_pose ? &pose : nullptr))
		return false;
	Flight.gate_uses_narrow_route = narrow;
	Flight.pickup_approach_departures = pickup_departures;
	Flight.summary->flight_pending_prerequisite = receipt;
	if (!receipt.shot_frame)
		Flight.summary->flight_pending_prerequisite.firing_segment = Flight.gate_approach_segment;
	Flight.gate_started_ticks = started_ticks;
	Flight.gate_contact_frame = contact_frame;
	return true;
}

bool may_extend_shield_search(const player &pilot)
{
	const int keys = pilot.flags & (KEY_BLUE | KEY_RED | KEY_GOLD);
	return (keys & (keys - 1)) && pilot.primary_weapon == PLASMA_INDEX && pilot.energy >= i2f(90) &&
	       pilot.shields >= i2f(80) && pilot.shields < i2f(100) && pilot.secondary_ammo[HOMING_INDEX] == 0;
}

bool divert_for_shields_during_prerequisite(object &player)
{
	const auto &summary = *Flight.summary;
	const auto &pending = summary.flight_pending_prerequisite;
	const auto &pilot = Players[Player_num];
	const bool approaching_boss = summary.flight_reactor_is_boss && summary.flight_reactor_firing_segment < 0;
	const int owned_keys = pilot.flags & (KEY_BLUE | KEY_RED | KEY_GOLD);
	const bool seeking_boss_gate = approaching_boss && (owned_keys & (owned_keys - 1)) &&
	                               pilot.secondary_ammo[HOMING_INDEX] >= 2;
	const bool reactor_switch = summary.flight_reactor_object >= 0 && !Control_center_destroyed &&
	                            (!approaching_boss || seeking_boss_gate) && !Flight.gate.unlock_only &&
	                            Flight.gate.kind == xl_route_gate_kind::shoot;
	const bool prepared_detour = pending.acquired_key_flag && summary.flight_reactor_object >= 0 &&
	                             !summary.flight_reactor_is_boss && !Control_center_destroyed && may_extend_shield_search(pilot);
	const int shield_threshold = prepared_detour ? 100 : reactor_switch ? (seeking_boss_gate ? 35 : 55)
	                                                                    : 45;
	const double max_approach = prepared_detour ? 525.0 : reactor_switch && seeking_boss_gate ? 200.0
	                                                                                          : 260.0;
	if ((!pending.acquired_key_flag && !Flight.gate.unlock_only && !reactor_switch) ||
	    pilot.shields >= i2f(shield_threshold) ||
	    summary.frame_count - Flight.shield_search_frame < 120)
		return false;
	Flight.shield_search_frame = summary.frame_count;
	// Keep the detour protected while the pilot seeks a key past newly opened access
	const int previous = summary.flight_prerequisite_count - 1;
	const bool key_beyond_new_access = pending.acquired_key_flag && previous >= 0 &&
	                                   summary.flight_prerequisites[previous].kind == static_cast<int>(xl_route_gate_kind::contact) &&
	                                   summary.flight_prerequisites[previous].target_segment >= 0;
	dxx_route::route_snapshot snapshot;
	dxx_route::route_query query;
	if (!capture_flight_route(player, snapshot, query) ||
	    !plan_flight_shield_pickup(player, dxx_route::search_routes(snapshot, query, false), -1, shield_threshold, max_approach))
		return false;
	if (key_beyond_new_access)
		Flight.key_detour_pickup = { Flight.gate.source_object, Flight.gate.source_signature };
	return true;
}

bool flight_target_visible(const vms_vector &from, int segment, const object &target, fix range)
{
	vms_vector start = from, end = target.pos;
	if (vm_vec_dist_quick(&start, &end) > range)
		return false;
	fvi_query query = {};
	query.p0 = &start;
	query.p1 = &end;
	query.startseg = segment;
	query.thisobjnum = Flight.summary->flight_actor_object;
	query.flags = FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS | FQ_TRANSPOINT;
	fvi_info hit = {};
	return find_vector_intersection(&query, &hit) == HIT_OBJECT && hit.hit_object == &target - Objects;
}

void steer_laterally_while_firing(const object &player)
{
	auto &summary = *Flight.summary;
	const auto &damage = summary.flight_last_player_damage;
	if (!Flight.flight_reactor_aim || Configured_zero_thrust || Players[Player_num].shields >= i2f(60) ||
	    !damage.frame || damage.frame < Flight.reactor_aim_started_frame || damage.segment != player.segnum ||
	    summary.frame_count < Flight.next_reactor_lateral_frame || Flight.reactor_lateral_index < 0)
		return;
	if (!Flight.next_reactor_lateral_frame) {
		if (!valid_object(summary.flight_reactor_object))
			return;
		const auto &reactor = Objects[summary.flight_reactor_object];
		if (reactor.signature != summary.flight_reactor_signature)
			return;
		auto center = Flight.target_pos;
		vms_vector sight, lateral;
		vm_vec_sub(&sight, &reactor.pos, &center);
		vm_vec_cross(&lateral, &sight, &player.orient.uvec);
		if (!vm_vec_normalize(&lateral)) {
			Flight.reactor_lateral_index = -1;
			return;
		}
		const auto prepare_lateral_positions = [&](fix distance) {
			for (int i = 0; i < 2; ++i) {
				auto &position = Flight.reactor_lateral_positions[i];
				vm_vec_scale_add(&position, &center, &lateral, i ? distance : -distance);
				fvi_query query = {};
				query.p0 = &center;
				query.p1 = &position;
				query.startseg = player.segnum;
				query.thisobjnum = summary.flight_actor_object;
				query.rad = player.size;
				fvi_info hit = {};
				if (find_vector_intersection(&query, &hit) != HIT_NONE || hit.hit_seg != player.segnum ||
				    !flight_target_visible(position, player.segnum, reactor, i2f(120)))
					return false;
			}
			return true;
		};
		const bool wide_boss_maneuver = summary.flight_reactor_is_boss && summary.flight_start_primary_weapon == LASER_INDEX &&
		                                summary.flight_reactor_projectile_damage.damage_hits > 0;
		if (!(wide_boss_maneuver && prepare_lateral_positions(2 * player.size)) && !prepare_lateral_positions(player.size)) {
			Flight.reactor_lateral_index = -1;
			return;
		}
	}
	Flight.target_pos = Flight.reactor_lateral_positions[Flight.reactor_lateral_index];
	Flight.reactor_lateral_index ^= 1;
	Flight.next_reactor_lateral_frame = summary.frame_count + 45;
	++summary.flight_reactor_lateral_targets;
}

bool plan_flight_dependency(object &player, const dxx_route::route_snapshot &snapshot,
                            const dxx_route::route_query &query,
                            const dxx_route::route_search_result &search, int destination, bool allow_reactor_links);

bool plan_flight_reactor(object &player, const dxx_route::route_snapshot &snapshot,
                         const dxx_route::route_query &query,
                         const dxx_route::route_search_result &search, int slot, bool require_firing_room = false)
{
	using namespace dxx_route;
	const auto &reactor = Objects[slot];
	auto &summary = *Flight.summary;
	if (summary.flight_reactor_object != slot || summary.flight_reactor_signature != reactor.signature) {
		summary.flight_reactor_object = slot;
		summary.flight_reactor_signature = reactor.signature;
		summary.flight_reactor_shields = reactor.shields;
		summary.flight_reactor_is_boss = reactor.type == OBJ_ROBOT;
	}
	const bool stationary_reactor = reactor.type == OBJ_CNTRLCEN;
	const int resupply_threshold = vm_vec_dist_quick(&player.pos, &reactor.pos) > i2f(300) ? 80 : 45;
	if (stationary_reactor && plan_flight_shield_pickup(player, search, slot, resupply_threshold))
		return true;
	const auto &pilot = Players[Player_num];
	const int key_mask = KEY_BLUE | KEY_RED | KEY_GOLD;
	if (stationary_reactor && pilot.lives == 1 && (pilot.flags & key_mask) == key_mask &&
	    plan_flight_combat_supplies(player, search, flight_supply::cloak))
		return true;
	int firing_segment = -1;
	vms_vector position;
	double best = 0;
	bool best_clearance = false;
	const fix wreck_clearance = stationary_reactor ? (std::max) (i2f(30), reactor.size + 3 * player.size) : 0;
	const fix current_range = vm_vec_dist(&player.pos, &reactor.pos);
	const bool exposed_long_shot = pilot.lives == 1 && pilot.shields < i2f(15) && !pilot.secondary_ammo[HOMING_INDEX] &&
	                               current_range > i2f(80);
	const bool hold_boss_stance = !stationary_reactor && pilot.shields < i2f(60) && !exposed_long_shot &&
	                              current_range >= (std::max) (i2f(30), reactor.size + player.size) &&
	                              flight_target_visible(player.pos, player.segnum, reactor, i2f(120));
	if (hold_boss_stance) {
		firing_segment = player.segnum;
		position = player.pos;
	} else {
		for (int seg : search.visit_order) {
			const auto &node = search.nodes[seg];
			if (firing_segment >= 0 && best_clearance && node.distance >= best)
				continue;
			vms_vector center;
			compute_segment_center(&center, &Segments[seg]);
			const double range = f2fl(vm_vec_dist_quick(&center, &reactor.pos));
			const bool clears_wreck = vm_vec_dist(&center, &reactor.pos) >= wreck_clearance;
			const double approach_cost = node.distance + 3.0 * (std::max) (0.0, range - 65.0) +
			                             3.0 * (std::max) (0.0, 30.0 - range);
			if (firing_segment >= 0 && ((!clears_wreck && best_clearance) ||
			                            (clears_wreck == best_clearance && approach_cost >= best)))
				continue;
			if (!flight_target_visible(center, seg, reactor, i2f(120)))
				continue;
			firing_segment = seg;
			position = center;
			best = approach_cost;
			best_clearance = clears_wreck;
		}
	}
	if (firing_segment < 0 && flight_target_visible(player.pos, player.segnum, reactor, i2f(120))) {
		firing_segment = player.segnum;
		position = player.pos;
	}
	if (require_firing_room && firing_segment < 0)
		return false;
	summary.flight_reactor_firing_segment = firing_segment;
	if (!stationary_reactor) {
		const int keys = pilot.flags & key_mask;
		const bool armed_prerequisite = firing_segment < 0 && (keys & (keys - 1)) &&
		                                pilot.secondary_ammo[HOMING_INDEX] >= 2;
		const bool gauss_protection = firing_segment < 0 && keys && pilot.primary_weapon == GAUSS_INDEX &&
		                              pilot.secondary_ammo[HOMING_INDEX] >= 2;
		const auto *death = summary.flight_death_count ? &summary.flight_deaths[summary.flight_death_count - 1] : nullptr;
		xl_spawn_point spawn = {};
		const bool leaving_authored_spawn = firing_segment < 0 && (keys & (keys - 1)) && pilot.shields >= i2f(80) &&
		                                    death && death->respawn_frame && summary.frame_count - death->respawn_frame <= 2 * ROUTE_CONFIRMATION_FIXED_HZ &&
		                                    xl_spawn_state_get(Player_num, &spawn) && spawn.segment == death->respawn_segment;
		const bool armed_boss_reserve = firing_segment >= 0 && pilot.lives == 1 &&
		                                pilot.shields >= i2f(15) && pilot.shields < i2f(35) &&
		                                pilot.secondary_ammo[HOMING_INDEX] >= 2 && !Configured_zero_thrust;
		if (firing_segment >= 0 && plan_flight_shield_pickup(player, search, slot))
			return true;
		if (armed_boss_reserve) {
			auto protected_query = query;
			add_robot_exposure_costs(snapshot, protected_query, 0.65);
			const auto protected_search = search_routes(snapshot, protected_query, false);
			if (plan_flight_shield_pickup(player, protected_search, slot, 45, 900.0))
				return true;
		}
		if ((firing_segment < 0 && keys && plan_flight_combat_supplies(player, search, flight_supply::plasma)) ||
		    (armed_prerequisite && plan_flight_shield_pickup(player, search, slot, 65, 500.0)) ||
		    (armed_prerequisite && pilot.shields >= i2f(65) && plan_flight_combat_supplies(player, search, flight_supply::cloak, 85)) ||
		    (gauss_protection && plan_flight_combat_supplies(player, search, flight_supply::cloak, 45)) ||
		    (!leaving_authored_spawn && plan_flight_combat_supplies(player, search)))
			return true;
	}
	if (firing_segment < 0) {
		if (stationary_reactor && pilot.primary_weapon == PLASMA_INDEX) {
			if ((may_extend_shield_search(pilot) && plan_flight_shield_pickup(player, search, slot, 100, 525.0)) ||
			    plan_flight_combat_supplies(player, search, flight_supply::single_homing))
				return true;
		}
		if (plan_reactor_pickup_gate(player, reactor.segnum, snapshot, query, search))
			return true;
		std::vector<int> firing_rooms;
		for (int segment = 0; segment < Num_segments; ++segment) {
			vms_vector center;
			compute_segment_center(&center, &Segments[segment]);
			if (flight_target_visible(center, segment, reactor, i2f(120)))
				firing_rooms.push_back(segment);
		}
		if (plan_flight_keys_toward(player, snapshot, query, search, firing_rooms) ||
		    plan_flight_dependency(player, snapshot, query, search, reactor.segnum, false))
			return true;
		fail(ROUTE_CONFIRMATION_UNSUPPORTED, "the exit needs the reactor, but no reachable room has a clear firing line");
		return false;
	}
	const auto path = build_route_path(search, firing_segment);
	if (!path.sides.empty()) {
		const bool cloak_running_low = (pilot.flags & PLAYER_FLAGS_CLOAKED) && GameTime64 - pilot.cloak_time >= CLOAK_TIME_MAX / 2;
		const bool protect_reactor_approach = stationary_reactor && pilot.lives == 1 && pilot.shields < i2f(30);
		const bool protect_cloaked_approach = !stationary_reactor && cloak_running_low;
		if ((protect_reactor_approach || protect_cloaked_approach) && !Configured_zero_thrust &&
		    Flight.timed_door_segment < 0) {
			const int from[] = { player.pos.x, player.pos.y, player.pos.z };
			const size_t ahead = (std::min) (path.sides.size(), size_t{ 4 });
			for (size_t index = protect_reactor_approach ? 0 : 1; index < ahead; ++index) {
				const int segment = path.segments[index], side = path.sides[index];
				const int wall = Segments[segment].sides[side].wall_num;
				if (wall < 0 || wall >= Num_walls || Walls[wall].type != WALL_DOOR || Walls[wall].state != WALL_DOOR_CLOSED ||
				    (Walls[wall].flags & WALL_DOOR_LOCKED))
					continue;
				const int keys = Walls[wall].keys;
				if (protect_reactor_approach ? !(pilot.flags & keys & key_mask) : keys != KEY_NONE)
					continue;
				int aim[3];
				if (index && !level_metadata_door_shot_aim_from_position(player.segnum, from, wall, aim))
					continue;
				const xl_route_gate opener = { xl_route_gate_kind::open_door, segment, side, -1, -1, -1, segment, side, false };
				if (prepare_flight_gate(player, opener, search))
					return true;
			}
		}
		if (prepare_flight_step(player, path.sides.front())) {
			Flight.advice_executor_reactor = slot;
			return true;
		}
		fail(ROUTE_CONFIRMATION_UNSUPPORTED, "the approach to a reactor firing position has no usable directional portal");
		return false;
	}
	Flight.flight_reactor_aim = 1;
	Flight.advice_executor_reactor = slot;
	fprintf(stderr, "ROUTE-FLIGHT reactor stance room=%d range=%.2f body=%.2f target=%d\n", firing_segment,
	        f2fl(vm_vec_dist(&position, &reactor.pos)), f2fl(reactor.size), slot);
	Flight.flight_fire = 1;
	Flight.flight_staging = 0;
	Flight.target_pos = position;
	Flight.reactor_aim_started_frame = summary.frame_count;
	Flight.reactor_last_visible_frame = summary.frame_count;
	Flight.reactor_last_visible_segment = reactor.segnum;
	Flight.next_reactor_lateral_frame = 0;
	Flight.reactor_lateral_index = 0;
	summary.flight_from_segment = player.segnum;
	summary.flight_side = summary.flight_to_segment = -1;
	summary.flight_crossing_frame = 0;
	return true;
}

bool replan_lost_boss_firing_line(object &player)
{
	const auto &summary = *Flight.summary;
	const unsigned int cooldown = ROUTE_CONFIRMATION_FIXED_HZ / 2;
	const int slot = summary.flight_reactor_object;
	if (Configured_zero_thrust || !Flight.flight_reactor_aim || !summary.flight_reactor_is_boss ||
	    summary.flight_start_primary_weapon != LASER_INDEX || !summary.flight_reactor_projectile_damage.damage_hits ||
	    Flight.boss_repaths >= 3 || player.segnum != summary.flight_from_segment || !valid_object(slot) ||
	    summary.frame_count - Flight.reactor_last_visible_frame < cooldown ||
	    summary.frame_count - Flight.reactor_last_repath_frame < cooldown)
		return false;
	const auto &boss = Objects[slot];
	if (boss.type != OBJ_ROBOT || boss.signature != summary.flight_reactor_signature || boss.shields < 0 ||
	    boss.segnum == Flight.reactor_last_visible_segment)
		return false;
	Flight.reactor_last_repath_frame = summary.frame_count;
	dxx_route::route_snapshot snapshot;
	dxx_route::route_query query;
	if (!capture_flight_route(player, snapshot, query) ||
	    !plan_flight_reactor(player, snapshot, query, dxx_route::search_routes(snapshot, query, false), slot, true))
		return false;
	++Flight.boss_repaths;
	fprintf(stderr, "ROUTE-FLIGHT moved boss=%d room=%d updated firing approach=%d frame=%u\n",
	        slot, boss.segnum, summary.flight_reactor_firing_segment, summary.frame_count);
	return true;
}

bool resupply_under_boss_fire(object &player)
{
	const auto &summary = *Flight.summary;
	const auto &pilot = Players[Player_num];
	const auto &damage = summary.flight_last_player_damage;
	if (Configured_zero_thrust || !Flight.flight_reactor_aim || !summary.flight_reactor_is_boss ||
	    !summary.flight_reactor_projectile_damage.damage_hits || pilot.primary_weapon != LASER_INDEX || pilot.lives != 1 ||
	    pilot.shields >= i2f(55) || damage.frame != summary.frame_count || damage.source_type != OBJ_ROBOT ||
	    (Flight.shield_search_frame && summary.frame_count - Flight.shield_search_frame < ROUTE_CONFIRMATION_FIXED_HZ))
		return false;
	Flight.shield_search_frame = summary.frame_count;
	dxx_route::route_snapshot snapshot;
	dxx_route::route_query query;
	return capture_flight_route(player, snapshot, query) &&
	       plan_flight_shield_pickup(player, dxx_route::search_routes(snapshot, query, false), -1, 55, 180.0);
}

bool plan_flight_key(object &player, const dxx_route::route_snapshot &snapshot,
                     const dxx_route::route_search_result &search, dxx_route::route_key_requirement key,
                     const dxx_route::route_query *search_key_gates = nullptr, int pending_keys = 0)
{
	using dxx_route::route_key_requirement;
	const int key_flags[] = { KEY_BLUE, KEY_RED, KEY_GOLD };
	const auto key_index = static_cast<int>(key) - static_cast<int>(route_key_requirement::blue);
	if (key_index < 0 || key_index >= 3 || (Players[Player_num].flags & key_flags[key_index]))
		return false;
	const auto targets = dxx_route::discover_route_targets(snapshot);
	const auto gate_for = [](const object &item, xl_route_gate_kind kind) {
		return xl_route_gate{ kind, item.segnum, -1,
			                  static_cast<int>(&item - Objects), item.signature, -1, -1, -1, false };
	};
	const object *nearest = nullptr;
	double distance = 0;
	std::vector<xl_route_gate> candidates;
	for (const auto &target : targets.keys[key_index]) {
		if (!valid_object(target.object) || target.segment < 0 || target.segment >= static_cast<int>(search.nodes.size()))
			continue;
		const auto &item = Objects[target.object];
		if (target.contained) {
			if (item.type == OBJ_ROBOT)
				candidates.push_back(gate_for(item, xl_route_gate_kind::key_carrier));
			continue;
		}
		if (item.type != OBJ_POWERUP)
			continue;
		const auto &node = search.nodes[target.segment];
		if (node.reachable && (!nearest || node.distance < distance)) {
			nearest = &item;
			distance = node.distance;
		}
		if (search_key_gates && !node.reachable)
			candidates.push_back(gate_for(item, xl_route_gate_kind::pickup));
	}
	if (nearest)
		return prepare_flight_gate(player, gate_for(*nearest, xl_route_gate_kind::pickup), search, key_flags[key_index]);
	if (!candidates.empty() && search_key_gates) {
		const auto relaxed = xl_route_search_authored_gates(snapshot, *search_key_gates);
		pending_keys |= 1 << key_index;
		for (const auto &gate : candidates) {
			std::array<int, MAX_GATE_DEPENDENCY_DEPTH> seen = {};
			if (plan_flight_gate(player, gate, snapshot, *search_key_gates, search, relaxed, seen, 0, pending_keys))
				return true;
		}
	} else {
		for (const auto &gate : candidates)
			if (prepare_flight_gate(player, gate, search))
				return true;
	}
	return false;
}

bool plan_flight_wall_gate(object &player, const dxx_route::route_snapshot &snapshot,
                           const dxx_route::route_query &query, const dxx_route::route_search_result &search,
                           int segment, int side, int wall)
{
	const auto gates = xl_route_flight_gates(segment, side);
	if (gates.empty())
		return false;
	const auto try_approaches = [&](const dxx_route::route_query &candidate_query, const dxx_route::route_search_result &candidate_search) {
		const auto relaxed = xl_route_search_authored_gates(snapshot, candidate_query);
		std::array<int, MAX_GATE_DEPENDENCY_DEPTH> seen = { wall };
		for (const auto &gate : gates)
			if (plan_flight_gate(player, gate, snapshot, candidate_query, candidate_search, relaxed, seen, 1))
				return true;
		for (const auto &gate : gates)
			if (plan_flight_keys_toward(player, snapshot, candidate_query, candidate_search, { gate.source_segment }, true))
				return true;
		return false;
	};
	if (try_approaches(query, search))
		return true;
	if (!query.navigator.radius)
		return false;
	auto narrow_query = query;
	// A geometry candidate below estimated clearance still has to pass native ship collision.
	narrow_query.navigator.radius = 0;
	if (!try_approaches(narrow_query, dxx_route::search_routes(snapshot, narrow_query, false)))
		return false;
	Flight.gate_uses_narrow_route = true;
	fprintf(stderr, "ROUTE-FLIGHT narrow approach candidate for gate at %d:%d\n", segment, side);
	return true;
}

bool plan_flight_keys_toward(object &player, const dxx_route::route_snapshot &snapshot,
                             const dxx_route::route_query &query,
                             const dxx_route::route_search_result &search, const std::vector<int> &destinations,
                             bool search_key_gates, int pending_keys)
{
	using namespace dxx_route;
	const auto required_keys = discover_route_targets(snapshot).required_key_mask;
	const auto active = initial_route_progress_state(snapshot, query);
	const int missing_keys = required_keys & ~(active.key_mask | pending_keys);
	const route_key_requirement keys[] = { route_key_requirement::blue, route_key_requirement::red, route_key_requirement::gold };
	const int blue = LEVEL_METADATA_KEY_MASK_BLUE, red = LEVEL_METADATA_KEY_MASK_RED, gold = LEVEL_METADATA_KEY_MASK_GOLD;
	const int key_trials[] = { blue, red, gold, blue | red, blue | gold, red | gold, blue | red | gold };
	unsigned int enabling_trials = 0;
	const auto reaches_destination = [&](const route_search_result &trial) {
		return std::any_of(destinations.begin(), destinations.end(), [&](int destination) {
			return trial.nodes[destination].reachable;
		});
	};
	for (int mask : key_trials) {
		if (mask & ~missing_keys)
			continue;
		auto test = active;
		test.key_mask |= mask;
		const auto unlocked = search_routes(snapshot, query, test, false);
		if (!reaches_destination(unlocked)) {
			if (search_key_gates) {
				auto key_query = query;
				key_query.progression.key_mask = test.key_mask;
				if (reaches_destination(xl_route_search_authored_gates(snapshot, key_query)))
					enabling_trials |= 1u << mask;
			}
			continue;
		}
		enabling_trials |= 1u << mask;
		// The key that opens the firing room might itself be behind a different key.
		for (int i = 0; i < 3; ++i)
			if ((mask & (1 << i)) && plan_flight_key(player, snapshot, search, keys[i]))
				return true;
	}
	if (search_key_gates) {
		int tested_keys = 0;
		for (int mask : key_trials) {
			if (!(enabling_trials & (1u << mask)))
				continue;
			for (int i = 0; i < 3; ++i)
				if ((mask & ~tested_keys & (1 << i)) && plan_flight_key(player, snapshot, search, keys[i], &query, pending_keys))
					return true;
			tested_keys |= mask;
		}
	}
	return false;
}

bool plan_flight_dependency(object &player, const dxx_route::route_snapshot &snapshot,
                            const dxx_route::route_query &query,
                            const dxx_route::route_search_result &search, int destination, bool allow_reactor_links)
{
	using namespace dxx_route;
	if (plan_flight_keys_toward(player, snapshot, query, search, { destination }))
		return true;

	const auto unlocked = xl_route_search_authored_gates(snapshot, query, allow_reactor_links);
	const auto gate_path = build_route_path(unlocked, destination);
	for (size_t i = 0; i < gate_path.sides.size(); ++i) {
		const int segment = gate_path.segments[i];
		const int side = gate_path.sides[i];
		const auto edge = evaluate_route_edge(snapshot, query, segment, side);
		if (edge.progress_cost == LEVEL_METADATA_ROUTE_EDGE_PASSABLE)
			continue;
		if (plan_flight_wall_gate(player, snapshot, query, search, segment, side, edge.wall))
			return true;
		break;
	}

	auto dependency_query = query;
	dependency_query.endpoint = route_endpoint_kind::segment;
	dependency_query.target_segment = destination;
	const auto dependency = plan_route(snapshot, dependency_query);
	for (const auto &step : dependency.steps) {
		if (step.activation == route_activation_kind::pickup_key) {
			if (plan_flight_key(player, snapshot, search, step.key, &query))
				return true;
			break;
		}
		if (step.kind != route_semantic_step_kind::trigger)
			continue;
		for (const auto &link : step.opened_links)
			for (const auto &gate : xl_route_wall_gates(link.segment, link.side))
				if (gate.trigger == step.trigger && prepare_flight_gate(player, gate, search))
					return true;
		break;
	}
	if (!dependency.problem.empty())
		fprintf(stderr, "ROUTE-FLIGHT prerequisite search for %d: %s\n", destination, dependency.problem.c_str());

	auto hypothetical = snapshot;
	for (auto &segment : hypothetical.state.segments)
		for (auto &side : segment.sides)
			side.flyable = true;
	for (auto &wall : hypothetical.state.walls)
		wall.locked = false;
	auto alternatives = query;
	int first_segment = -1, first_side = -1, first_wall = -1;
	for (int attempt = 0; attempt < 12; ++attempt) {
		const auto topology = search_routes(hypothetical, alternatives, false);
		const auto path = build_route_path(topology, destination);
		size_t i = 0;
		route_edge_decision edge;
		for (; i < path.sides.size(); ++i) {
			edge = evaluate_route_edge(snapshot, query, path.segments[i], path.sides[i]);
			if (edge.progress_cost != LEVEL_METADATA_ROUTE_EDGE_PASSABLE)
				break;
		}
		if (i == path.sides.size())
			break;
		const int segment = path.segments[i], side = path.sides[i];
		if (first_segment < 0) {
			first_segment = segment;
			first_side = side;
			first_wall = edge.wall;
		}
		fprintf(stderr, "ROUTE-FLIGHT first boundary on topology-only approach %d:%d wall=%d blocker=%d action=%d key=%d\n",
		        segment, side, edge.wall, static_cast<int>(edge.blocker),
		        static_cast<int>(edge.action), static_cast<int>(edge.key));
		if (edge.action == route_required_action::acquire_key && plan_flight_key(player, snapshot, search, edge.key, &alternatives))
			return true;
		if (plan_flight_wall_gate(player, snapshot, alternatives, search, segment, side, edge.wall))
			return true;
		alternatives.navigator.blocked_entry_sides[segment] |= 1u << side;
	}
	Flight.summary->flight_blocked_segment = first_segment;
	Flight.summary->flight_blocked_side = first_side;
	Flight.summary->flight_blocked_wall = first_wall;
	return false;
}

bool plan_flight_teleport(object &player, const dxx_route::route_snapshot &snapshot, const dxx_route::route_query &query,
                          const dxx_route::route_search_result &search, int exit_segment, int countdown_target)
{
	using namespace dxx_route;
	const int countdown_segment = countdown_target < 0 ? -1 : Objects[countdown_target].segnum;
	auto frontier = xl_route_find_transport(snapshot, query, search, exit_segment, countdown_segment);
	if (frontier.transport.segment >= 0) {
		if (plan_flight_shield_pickup(player, search, -1, 15, 450.0))
			return true;
		Flight.planned_teleport = std::move(frontier.transport);
		return prepare_flight_step(player, Flight.planned_teleport.approach_side);
	}
	for (int source : frontier.approaches)
		if (plan_flight_dependency(player, snapshot, query, search, source, false))
			return true;
	if (!frontier.approaches.empty() && plan_flight_keys_toward(player, snapshot, query, search, frontier.approaches, true))
		return true;
	if (frontier.approaches_needing_progress.empty())
		return false;
	if (plan_flight_keys_toward(player, snapshot, query, search, frontier.approaches_needing_progress, true))
		return true;
	const auto missing_keys = discover_route_targets(snapshot).required_key_mask & ~query.progression.key_mask;
	const route_key_requirement keys[] = { route_key_requirement::blue, route_key_requirement::red, route_key_requirement::gold };
	for (int index = 0; index < 3; ++index)
		if ((missing_keys & (1 << index)) && plan_flight_key(player, snapshot, search, keys[index], &query))
			return true;
	if (countdown_target >= 0) {
		fprintf(stderr, "ROUTE-FLIGHT teleport continuation needs native countdown target object=%d\n", countdown_target);
		return plan_flight_reactor(player, snapshot, query, search, countdown_target);
	}
	return false;
}

bool flight_exit_matches(const xl_route_wall_action &action, int destination)
{
	// Native restore owns the actual origin. Require its base save and verify the arrival after contact.
	return (action.kind == xl_route_action_kind::exit && action.destination == destination) ||
	       (action.kind == xl_route_action_kind::secret_return && destination > 0 && PHYSFSX_exists((SECRETB_FILENAME), 0));
}

bool plan_independent_flight_action(object &player)
{
	using namespace dxx_route;
	route_snapshot snapshot;
	route_query query;
	if (!capture_flight_route(player, snapshot, query)) {
		fail(ROUTE_CONFIRMATION_FAILED, "could not capture the live player routing view");
		return false;
	}
	const auto search = search_routes(snapshot, query, false);
	auto &summary = *Flight.summary;
	Flight.gate_active = Flight.gate_aim = false;
	Flight.planned_teleport = {};
	Flight.guided_route = {};
	Flight.guided_targets.clear();
	summary.flight_pending_prerequisite.source_segment = -1;
	summary.flight_blocked_segment = summary.flight_blocked_side = summary.flight_blocked_wall = -1;
	if (!xl_level_extensions_active()) {
		fail(ROUTE_CONFIRMATION_UNSUPPORTED, "the requested flight action needs an active XL level");
		return false;
	}
	int selected_segment = -1, selected_side = -1, selected_trigger = -1;
	int matching_exit_segment = -1, matching_exit_side = -1, matching_exit_trigger = -1;
	double best = 0;
	for (int seg = 0; seg < Num_segments; ++seg) {
		if (seg >= static_cast<int>(search.nodes.size()))
			continue;
		for (int side = 0; side < 6; ++side) {
			const int child = Segments[seg].children[side];
			if (child < 0 || child >= Num_segments || (query.navigator.blocked_entry_sides[seg] & (1u << side)))
				continue;
			const auto action = xl_route_action_at(seg, side);
			if (!(summary.flight_destination != 0
			          ? flight_exit_matches(action, summary.flight_destination)
			          : action.kind == xl_route_action_kind::boost))
				continue;
			if (summary.flight_destination != 0) {
				matching_exit_segment = seg;
				matching_exit_side = side;
				matching_exit_trigger = action.trigger;
			}
			if (!search.nodes[seg].reachable)
				continue;
			const route_edge_decision edge = evaluate_route_edge(snapshot, query, seg, side);
			if (action.kind == xl_route_action_kind::boost && edge.progress_cost != LEVEL_METADATA_ROUTE_EDGE_PASSABLE)
				continue;
			if (summary.flight_destination != 0 && !Control_center_destroyed &&
			    snapshot.state.segments[seg].sides[side].control_center_link &&
			    edge.progress_cost != LEVEL_METADATA_ROUTE_EDGE_PASSABLE)
				continue;
			const double distance = search.nodes[seg].distance;
			if (selected_segment >= 0 && distance >= best)
				continue;
			selected_segment = seg;
			selected_side = side;
			selected_trigger = action.trigger;
			best = distance;
		}
	}
	if (selected_segment < 0) {
		if (matching_exit_segment >= 0) {
			summary.flight_goal_segment = matching_exit_segment;
			summary.flight_goal_side = matching_exit_side;
			summary.flight_goal_trigger = matching_exit_trigger;
			const int countdown_target = xl_route_countdown_target(snapshot);
			if (countdown_target >= 0) {
				const auto &exit_state = snapshot.state.segments[matching_exit_segment].sides[matching_exit_side];
				if (exit_state.control_center_link || Flight.transport_reached_countdown_component)
					return plan_flight_reactor(player, snapshot, query, search, countdown_target);
				auto after_reactor = initial_route_progress_state(snapshot, query);
				after_reactor.control_center_destroyed = true;
				const auto escape = search_routes(snapshot, query, after_reactor, false);
				if (matching_exit_segment < static_cast<int>(escape.nodes.size()) && escape.nodes[matching_exit_segment].reachable)
					return plan_flight_reactor(player, snapshot, query, search, countdown_target);
			}
			if (const auto pending = xl_route_find_pending_access(snapshot, query, search, matching_exit_segment))
				if (prepare_flight_gate(player, *pending, search))
					return true;
			if (plan_flight_teleport(player, snapshot, query, search, matching_exit_segment, countdown_target))
				return true;
			if (plan_flight_dependency(player, snapshot, query, search, matching_exit_segment, Control_center_destroyed || countdown_target >= 0))
				return true;
		}
		fail(ROUTE_CONFIRMATION_UNSUPPORTED, summary.flight_destination != 0
		                                         ? "no reachable wall exit resolves to the requested destination"
		                                         : "no reachable authored boost activation with a passable approach");
		return false;
	}
	summary.flight_goal_segment = selected_segment;
	summary.flight_goal_side = selected_side;
	summary.flight_goal_trigger = selected_trigger;
	const auto path = build_route_path(search, selected_segment);
	int side = path.sides.empty() ? selected_side : path.sides.front();
	if (summary.flight_boost_control && selected_segment == player.segnum) {
		/* Hold the same approach and substitute a wall-free face at its end */
		side = -1;
		for (int candidate = 0; candidate < 6; ++candidate) {
			if (Segments[player.segnum].children[candidate] >= 0 &&
			    Segments[player.segnum].sides[candidate].wall_num == -1) {
				side = candidate;
				break;
			}
		}
	}
	if (!prepare_flight_step(player, side)) {
		fail(ROUTE_CONFIRMATION_UNSUPPORTED, "the selected flight action has no usable directional portal");
		return false;
	}
	return true;
}

bool guided_target_open(const xl_route_gate &gate)
{
	const int wall = Segments[gate.target_segment].sides[gate.target_side].wall_num;
	return gate.unlock_only ? wall >= 0 && wall < Num_walls && !(Walls[wall].flags & WALL_DOOR_LOCKED)
	                        : (WALL_IS_DOORWAY(&Segments[gate.target_segment], gate.target_side) & WID_FLY_FLAG) != 0;
}

#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
route_confirmation_flight_advice request_flight_advice(object &player)
{
	route_confirmation_flight_advice advice{};
	advice.frame = Flight.summary->frame_count;
	advice.progression = Configured_advice_observer == 2;
	advice.companion = escort_is_companion_object(Buddy_objnum);
	advice.actor = advice.companion ? Buddy_objnum : static_cast<int>(&player - Objects);
	advice.actor_segment = Objects[advice.actor].segnum;
	advice.pilot_segment = player.segnum;
	advice.kind = advice.activation = advice.segment = advice.side = advice.wall = advice.trigger =
	    advice.object = advice.approach = -1;
	escort_route_goal candidate{};
	if (!guidebot_routing_is_enhanced()) {
		advice.status = ROUTE_ADVICE_UNAVAILABLE;
		return advice;
	}
	if (advice.companion) {
#if defined(DXX_GUIDEBOT_LIVE_ESCORT)
		// Use the same command path as the GuideBot menu, including its command checks
		advice.companion_command = 1;
		input_demo_apply_recorded_guidebot_goal(advice.progression ? KEY_0 : KEY_9, 1);
		const auto mode = advice.progression ? ESCORT_ROUTE_TARGET_END_OF_LEVEL : ESCORT_ROUTE_TARGET_EXIT;
		if (Escort_route_target_mode == mode)
			candidate = Escort_route_goal;
#else
		// The standalone headless runner builds the planner without the live escort loop
		if (advice.progression) {
			escort_route_set_target_mode(ESCORT_ROUTE_TARGET_END_OF_LEVEL);
			level_metadata_rescan_route_from_object(advice.actor);
			escort_route_select_next_goal(&candidate, nullptr);
		} else if (escort_route_adopt_exit_command()) {
			candidate = Escort_route_goal;
		}
#endif
	} else {
		// Query the same exit selector from the live pilot when no companion exists
		level_metadata_rescan_route_from_object(advice.actor);
		level_metadata_route_step step{};
		int approach = -1;
		if (advice.progression) {
			escort_route_set_target_mode(ESCORT_ROUTE_TARGET_END_OF_LEVEL);
			escort_route_select_next_goal(&candidate, nullptr);
		} else if (level_metadata_get_exit_route_step_current(advice.actor, &step, nullptr, &approach)) {
			escort_route_build_goal_for_step(&step, &candidate);
			candidate.guidance_seg = approach;
		}
	}
	if (!candidate.active) {
		advice.status = level_metadata_live_route_work_pending() ? ROUTE_ADVICE_PENDING : ROUTE_ADVICE_NO_TARGET;
		return advice;
	}
	advice.status = ROUTE_ADVICE_READY;
	advice.kind = candidate.objective_kind;
	advice.activation = candidate.activation_kind;
	advice.segment = candidate.objective_seg;
	advice.side = candidate.objective_side;
	advice.wall = candidate.objective_wall;
	advice.trigger = candidate.objective_trigger;
	advice.object = candidate.objective_object;
	advice.key_flag = escort_route_key_flag(candidate.objective_key_index);
	advice.approach = candidate.guidance_seg;
	return advice;
}

bool prepare_guided_switch(object &player, const route_confirmation_flight_advice &advice,
                           const level_metadata_route_step &step, const dxx_route::route_snapshot &snapshot,
                           const dxx_route::route_query &query, const dxx_route::route_search_result &search, bool nearby)
{
	static_assert(ROUTE_CONFIRMATION_MAX_GUIDED_WALLS >= MAX_WALLS_PER_LINK);
	static_assert(ROUTE_CONFIRMATION_MAX_GUIDED_WALLS >= LEVEL_METADATA_MAX_ROUTE_LINKS);
	const int source = advice.segment, side = advice.side, trigger = advice.trigger;
	if (source < 0 || source >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT || trigger < 0 || trigger >= Num_triggers)
		return false;
	const int wall = Segments[source].sides[side].wall_num;
	if (wall < 0 || wall >= Num_walls || wall_trigger_index(Walls[wall].trigger) != trigger || (Triggers[trigger].flags & TF_DISABLED))
		return false;
	std::vector<xl_route_gate> targets;
	const auto add_target = [&](const xl_route_gate &gate) {
		if (!guided_target_open(gate) && std::none_of(targets.begin(), targets.end(), [&](const auto &target) {
			    return target.target_segment == gate.target_segment && target.target_side == gate.target_side;
		    }))
			targets.push_back(gate);
	};
	if (xl_level_extensions_active()) {
		for (int i = 0; i < step.opened_link_count; ++i) {
			for (const auto &gate : xl_route_wall_gates(step.opened_link_seg[i], step.opened_link_side[i])) {
				if (gate.kind == xl_route_gate_kind::shoot && gate.trigger == trigger &&
				    gate.source_segment == source && gate.source_side == side)
					add_target(gate);
			}
		}
	} else {
		const auto &action = Triggers[trigger];
		if (action.type != TT_OPEN_WALL || action.num_links <= 0 || action.num_links > MAX_WALLS_PER_LINK)
			return false;
		for (int i = 0; i < action.num_links; ++i) {
			const int room = action.seg[i], face = action.side[i];
			if (room < 0 || room >= Num_segments || face < 0 || face >= MAX_SIDES_PER_SEGMENT)
				return false;
			const int target_wall = Segments[room].sides[face].wall_num;
			if (target_wall < 0 || target_wall >= Num_walls)
				return false;
			add_target({ xl_route_gate_kind::shoot, source, side, -1, -1, trigger, room, face, false });
		}
	}
	if (targets.empty())
		return false;

	if (!Players[Player_num].secondary_ammo[GUIDED_INDEX]) {
		int nearest = -1;
		for (int slot = 0; slot <= Highest_object_index; ++slot) {
			const auto &item = Objects[slot];
			if (valid_object(slot) && item.type == OBJ_POWERUP && (item.id == POW_GUIDED_MISSILE_1 || item.id == POW_GUIDED_MISSILE_4) &&
			    item.segnum >= 0 && item.segnum < Num_segments && search.nodes[item.segnum].reachable &&
			    (nearest < 0 || search.nodes[item.segnum].distance < search.nodes[Objects[nearest].segnum].distance))
				nearest = slot;
		}
		if (nearest < 0)
			return false;
		const auto &item = Objects[nearest];
		const xl_route_gate pickup = { xl_route_gate_kind::pickup, item.segnum, -1, nearest, item.signature, -1, -1, -1, false };
		Flight.guided_route = {};
		Flight.guided_targets.clear();
		return prepare_flight_gate(player, pickup, search);
	}

	vms_vector goal;
	compute_center_point_on_side(&goal, &Segments[source], side);
	const auto &weapon = Weapon_info[GUIDEDMISS_ID];
	const fix range = fixmul(weapon.speed[Difficulty_level], weapon.lifetime);
	std::vector<int> launch_rooms;
	for (const int room : search.visit_order) {
		vms_vector center;
		compute_segment_center(&center, &Segments[room]);
		if (vm_vec_dist_quick(&center, &goal) < range)
			launch_rooms.push_back(room);
	}
	const auto charge = [](void *work) { return ++*static_cast<int *>(work) <= 1000000 ? 1 : 0; };
	int work = 0;
	guided_missile_route fallback = {};
	const auto find_route = nearby ? guided_missile_route_find_nearby : guided_missile_route_find;
	if (!find_route(wall, launch_rooms.data(), static_cast<int>(launch_rooms.size()), player.size,
	                charge, &work, &fallback))
		return false;
	const int marked_room = advice.approach;
	bool prepared = false;
	// The shortest projectile path can leave the pilot exposed during launch
	if (marked_room != fallback.launch.segment &&
	    std::find(launch_rooms.begin(), launch_rooms.end(), marked_room) != launch_rooms.end()) {
		work = 0;
		if (find_route(wall, &marked_room, 1, player.size, charge, &work, &Flight.guided_route)) {
			auto protected_query = query;
			add_robot_exposure_costs(snapshot, protected_query, 1.0);
			const auto &launch = Flight.guided_route.launch;
			const flight_firing_pose pose = { marked_room, { launch.position[0], launch.position[1], launch.position[2] } };
			prepared = prepare_flight_gate(player, targets.front(), search_routes(snapshot, protected_query, false), 0, false, &pose);
		}
	}
	if (!prepared) {
		Flight.guided_route = fallback;
		if (!prepare_flight_gate(player, targets.front(), search)) {
			Flight.guided_route = {};
			return false;
		}
	}
	Flight.guided_targets = std::move(targets);
	Flight.guided_waypoint = 0;
	Flight.guided_projectile = -1;
	Flight.guided_nearby = nearby;
	fprintf(stderr, "ROUTE-FLIGHT following guided trigger %d at %d:%d from %d through %d projectile waypoints\n",
	        trigger, source, side, Flight.guided_route.launch.segment, Flight.guided_route.point_count);
	return true;
}

bool prepare_advised_trigger(object &player, const route_confirmation_flight_advice &advice)
{
	using namespace dxx_route;
	if (advice.status != ROUTE_ADVICE_READY || advice.kind != LEVEL_METADATA_ROUTE_TRIGGER || advice.trigger < 0)
		return false;
	const bool shoot = advice.activation == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
	const bool contact = advice.activation == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER ||
	                     advice.activation == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER;
	if (!shoot && !contact)
		return false;
	level_metadata_route_step step{};
	int step_index;
	if (!level_metadata_get_exit_route_step_current(advice.actor, &step, &step_index, nullptr) ||
	    step.kind != advice.kind || step.activation_kind != advice.activation ||
	    step.opened_link_count <= 0 || step.opened_link_count > LEVEL_METADATA_MAX_ROUTE_LINKS)
		return false;
	// The live step can carry the firing position instead of the switch face
	escort_route_goal target{};
	escort_route_build_goal_for_step(&step, &target);
	if (!target.active || target.objective_seg != advice.segment || target.objective_side != advice.side ||
	    target.objective_trigger != advice.trigger)
		return false;
	// Let the native dependency search confirm the approach for this live key prerequisite
	if (step_index < 0 && step.key_index >= 0)
		return false;
	if (advice.repeated_after_effect && !step.requires_guided_missile)
		return false;

	route_snapshot snapshot;
	route_query query;
	if (!capture_flight_route(player, snapshot, query))
		return false;
	const auto search = search_routes(snapshot, query, false);
	if (shoot && step.requires_guided_missile)
		return prepare_guided_switch(player, advice, step, snapshot, query, search, step_index < 0);
	if (!xl_level_extensions_active())
		return false;
	const auto activation = shoot ? xl_route_gate_kind::shoot : xl_route_gate_kind::contact;
	for (int link = 0; link < step.opened_link_count; ++link) {
		for (const auto &gate : xl_route_wall_gates(step.opened_link_seg[link], step.opened_link_side[link])) {
			if (gate.kind != activation || gate.trigger != advice.trigger ||
			    gate.source_segment != advice.segment || gate.source_side != advice.side)
				continue;
			bool prepared = false;
			const auto &summary = *Flight.summary;
			if (shoot && Flight.guidebot_released_in_flight && summary.flight_prerequisite_count &&
			    summary.flight_prerequisites[summary.flight_prerequisite_count - 1].acquired_key_flag) {
				vms_vector position;
				const int remote = find_remote_switch_approach(player, gate, search, position, true);
				if (remote >= 0) {
					const flight_firing_pose pose = { remote, position };
					prepared = prepare_flight_gate(player, gate, search, 0, false, &pose);
					if (prepared)
						fprintf(stderr, "ROUTE-FLIGHT alternate firing room=%d for companion switch=%d at frame=%u\n", remote, gate.trigger, summary.frame_count);
				}
			}
			prepared = prepared || prepare_flight_gate(player, gate, search);
			if (!prepared && shoot && step.activation_pos_valid && advice.approach >= 0 && advice.approach < Num_segments &&
			    advice.approach != gate.source_segment && search.nodes[advice.approach].reachable) {
				const flight_firing_pose pose = { advice.approach, { step.activation_pos[0], step.activation_pos[1], step.activation_pos[2] } };
				auto tested = player;
				tested.segnum = pose.segment;
				tested.pos = pose.position;
				if (find_point_seg(&tested.pos, pose.segment) == pose.segment && !route_object_intersects_blocking_wall(&tested) &&
				    level_metadata_wall_shootable_from_position(pose.segment, step.activation_pos, advice.wall)) {
					auto exposed_route = query;
					add_robot_exposure_costs(snapshot, exposed_route, 1.0);
					prepared = prepare_flight_gate(player, gate, search_routes(snapshot, exposed_route, false), 0, false, &pose);
				}
			}
			if (prepared) {
				fprintf(stderr, "ROUTE-FLIGHT following advised trigger %d at %d:%d for %d:%d frame=%u\n",
				        gate.trigger, gate.source_segment, gate.source_side, gate.target_segment,
				        gate.target_side, Flight.summary->frame_count);
				return true;
			}
		}
	}
	return false;
}

bool prepare_advised_key(object &player, const route_confirmation_flight_advice &advice)
{
	if (advice.status != ROUTE_ADVICE_READY || advice.kind != LEVEL_METADATA_ROUTE_KEY ||
	    advice.activation != LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY || !valid_object(advice.object))
		return false;
	const auto &item = Objects[advice.object];
	if (item.type != OBJ_POWERUP || item.segnum != advice.segment || item.id < POW_KEY_BLUE || item.id > POW_KEY_GOLD ||
	    advice.key_flag != (KEY_BLUE << (item.id - POW_KEY_BLUE)) || (Players[Player_num].flags & advice.key_flag))
		return false;
	dxx_route::route_snapshot snapshot;
	dxx_route::route_query query;
	if (!capture_flight_route(player, snapshot, query))
		return false;
	const xl_route_gate pickup = { xl_route_gate_kind::pickup, item.segnum, -1, advice.object, item.signature, -1, -1, -1, false };
	return prepare_flight_gate(player, pickup, dxx_route::search_routes(snapshot, query, false), advice.key_flag);
}

void compare_advice_to_flight(route_confirmation_flight_advice &advice, bool planned)
{
	const auto &summary = *Flight.summary;
	advice.executor_planned = planned;
	advice.executor_segment = advice.executor_side = advice.executor_trigger = advice.executor_object = -1;
	if (!planned)
		return;
	if (Flight.gate_active) {
		const auto &gate = Flight.gate;
		advice.executor_segment = gate.source_segment;
		advice.executor_side = gate.source_side;
		advice.executor_trigger = gate.trigger;
		advice.executor_object = gate.source_object;
		advice.executor_key_flag = summary.flight_pending_prerequisite.acquired_key_flag;
		const bool same_source = advice.segment == gate.source_segment &&
		                         (advice.object < 0 || advice.object == gate.source_object);
		if (advice.status != ROUTE_ADVICE_READY || !same_source)
			return;
		if (advice.kind == LEVEL_METADATA_ROUTE_KEY && advice.key_flag &&
		    advice.key_flag == advice.executor_key_flag) {
			advice.executor_agrees =
			    (advice.activation == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY && gate.kind == xl_route_gate_kind::pickup) ||
			    (advice.activation == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER && gate.kind == xl_route_gate_kind::key_carrier);
		} else if (advice.activation == LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_OBJECT_REMOVAL) {
			advice.executor_agrees = gate.kind == xl_route_gate_kind::wait_for_object_removal &&
			                         advice.object == gate.source_object && advice.side == gate.source_side;
		} else if (advice.kind == LEVEL_METADATA_ROUTE_TRIGGER && advice.trigger >= 0 &&
		           advice.trigger == gate.trigger && advice.side == gate.source_side) {
			advice.executor_agrees =
			    (advice.activation == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH && gate.kind == xl_route_gate_kind::shoot) ||
			    ((advice.activation == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER ||
			      advice.activation == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER) &&
			     gate.kind == xl_route_gate_kind::contact);
		}
		return;
	}
	if (Flight.advice_executor_reactor >= 0) {
		advice.executor_object = Flight.advice_executor_reactor;
		advice.executor_segment = Objects[advice.executor_object].segnum;
		advice.executor_agrees = advice.status == ROUTE_ADVICE_READY && advice.object == advice.executor_object &&
		                         (advice.kind == LEVEL_METADATA_ROUTE_REACTOR || advice.kind == LEVEL_METADATA_ROUTE_BOSS);
		return;
	}
	if (Flight.planned_teleport.segment >= 0) {
		const auto &transport = Flight.planned_teleport;
		advice.executor_segment = transport.segment;
		advice.executor_side = transport.side;
		advice.executor_trigger = transport.action.trigger;
		advice.executor_agrees = advice.status == ROUTE_ADVICE_READY &&
		                         advice.activation == LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT &&
		                         advice.segment == transport.segment && advice.side == transport.side &&
		                         advice.trigger == transport.action.trigger;
		return;
	}
	advice.executor_segment = summary.flight_goal_segment;
	advice.executor_side = summary.flight_goal_side;
	advice.executor_trigger = summary.flight_goal_trigger;
	advice.executor_agrees = advice.status == ROUTE_ADVICE_READY && advice.kind == LEVEL_METADATA_ROUTE_EXIT &&
	                         advice.trigger >= 0 && advice.trigger == summary.flight_goal_trigger &&
	                         advice.segment == summary.flight_goal_segment && advice.side == summary.flight_goal_side;
}
#endif

#if defined(DXX_GUIDEBOT_ROUTE_PLANNER) && defined(DXX_GUIDEBOT_LIVE_ESCORT)
bool plan_flight_guidebot_release(object &player)
{
	using namespace dxx_route;
	if (Configured_zero_thrust || !xl_level_extensions_active() || Buddy_allowed_to_talk || !escort_is_companion_object(Buddy_objnum) ||
	    xl_level_objectives_remaining() < 2)
		return false;
	const int cage = Objects[Buddy_objnum].segnum;
	if (cage < 0 || cage >= Num_segments)
		return false;
	route_snapshot snapshot;
	route_query query;
	if (!capture_flight_route(player, snapshot, query))
		return false;
	const auto search = search_routes(snapshot, query, false);
	int approach = -1, approach_side = -1, approach_wall = -1;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const auto &face = Segments[cage].sides[side];
		const int room = Segments[cage].children[side];
		if (face.wall_num < 0 || face.wall_num >= Num_walls || Walls[face.wall_num].type != WALL_BLASTABLE ||
		    (Walls[face.wall_num].flags & WALL_BLASTED) || room < 0 || room >= Num_segments || !search.nodes[room].reachable)
			continue;
		const int counterpart = find_connect_side(&Segments[cage], &Segments[room]);
		if (counterpart < 0)
			continue;
		const int wall = Segments[room].sides[counterpart].wall_num;
		if (wall < 0 || wall >= Num_walls || Walls[wall].type != WALL_BLASTABLE || (Walls[wall].flags & WALL_BLASTED))
			continue;
		if (approach >= 0 && search.nodes[room].distance >= search.nodes[approach].distance)
			continue;
		approach = room;
		approach_side = counterpart;
		approach_wall = wall;
	}
	if (approach < 0)
		return false;
	const auto path = build_route_path(search, approach);
	if (!prepare_flight_step(player, path.sides.empty() ? approach_side : path.sides.front()))
		return false;
	Flight.guidebot_cage_wall = approach_wall;
	return true;
}
#endif

bool plan_flight_action(object &player)
{
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	auto &summary = *Flight.summary;
	Flight.advice_executor_reactor = -1;
	Flight.guided_route = {};
	Flight.guided_targets.clear();
	const bool released_cage = Flight.guidebot_cage_wall >= 0 && Flight.guidebot_cage_wall < Num_walls &&
	                           (Walls[Flight.guidebot_cage_wall].flags & WALL_BLASTED);
	if (released_cage) {
		Flight.guidebot_cage_wall = -1;
		Flight.guidebot_released_in_flight = true;
	}
	if (Configured_advice_observer && summary.flight_destination != 0 &&
	    (!summary.flight_advice_count || Flight.advice_effect_count != summary.flight_prerequisite_count ||
	     Flight.advice_teleport_count != summary.flight_teleport_count ||
	     Flight.advice_countdown != Control_center_destroyed || released_cage)) {
		const bool observed_effect = summary.flight_advice_count &&
		                             (Flight.advice_effect_count != summary.flight_prerequisite_count ||
		                              Flight.advice_teleport_count != summary.flight_teleport_count ||
		                              Flight.advice_countdown != Control_center_destroyed);
		Flight.advice_effect_count = summary.flight_prerequisite_count;
		Flight.advice_teleport_count = summary.flight_teleport_count;
		Flight.advice_countdown = Control_center_destroyed;
		auto advice = request_flight_advice(player);
		if (observed_effect && advice.status == ROUTE_ADVICE_READY) {
			const auto &previous = summary.flight_advice[summary.flight_advice_count - 1];
			advice.repeated_after_effect = previous.status == ROUTE_ADVICE_READY &&
			                               advice.kind == previous.kind && advice.activation == previous.activation &&
			                               advice.segment == previous.segment && advice.side == previous.side &&
			                               advice.trigger == previous.trigger && advice.object == previous.object &&
			                               advice.key_flag == previous.key_flag;
		}
		advice.executor_followed_advice = prepare_advised_trigger(player, advice);
		bool planned = advice.executor_followed_advice;
#if defined(DXX_GUIDEBOT_LIVE_ESCORT)
		if (!planned && advice.companion_command && advice.status == ROUTE_ADVICE_NO_TARGET &&
		    (!summary.frame_count || Flight.guidebot_cage_wall >= 0))
			planned = plan_flight_guidebot_release(player);
#endif
		planned = planned || plan_independent_flight_action(player);
		// A reachable advised key can advance the route even when the exit search stops
		if (!planned && summary.status == ROUTE_CONFIRMATION_UNSUPPORTED && prepare_advised_key(player, advice)) {
			summary.status = ROUTE_CONFIRMATION_RUNNING;
			summary.problem[0] = 0;
			advice.executor_followed_advice = true;
			planned = true;
		}
		compare_advice_to_flight(advice, planned);
		if (summary.flight_advice_count < ROUTE_CONFIRMATION_MAX_ADVICE)
			summary.flight_advice[summary.flight_advice_count++] = advice;
		else
			++summary.flight_advice_omitted;
		return planned;
	}
	if (Configured_advice_observer && summary.flight_advice_count &&
	    prepare_advised_trigger(player, summary.flight_advice[summary.flight_advice_count - 1]))
		return true;
#if defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (Flight.guidebot_cage_wall >= 0 && plan_flight_guidebot_release(player))
		return true;
#endif
#endif
	return plan_independent_flight_action(player);
}

bool update_flight_gate(object &player)
{
	if (!Flight.gate_active)
		return false;
	const auto &gate = Flight.gate;
	auto &summary = *Flight.summary;
	auto &receipt = summary.flight_pending_prerequisite;
	const bool waiting_for_removal = gate.kind == xl_route_gate_kind::wait_for_object_removal;
	if (waiting_for_removal && (summary.elapsed_ticks - Flight.gate_started_ticks >= i2f(4) || Countdown_timer <= 0)) {
		fail(ROUTE_CONFIRMATION_UNSUPPORTED, "the pending object removal did not make the selected passage flyable in time");
		return true;
	}
	if (Flight.guided_route.point_count && !receipt.shot_frame && !Players[Player_num].secondary_ammo[GUIDED_INDEX]) {
		const auto *missile = Guided_missile[Player_num];
		// Let the last shot finish before re-querying for another reachable supply
		if (!missile || missile->type != OBJ_WEAPON || missile->id != GUIDEDMISS_ID ||
		    missile->signature != Guided_missile_sig[Player_num] || missile->signature != Flight.guided_projectile ||
		    (missile->flags & OF_SHOULD_BE_DEAD)) {
			plan_flight_action(player);
			return true;
		}
	}
	if (gate.kind == xl_route_gate_kind::key_carrier) {
		if (const auto *robot = flight_key_carrier(gate)) {
			if (summary.flight_side < 0 && robot->segnum != gate.source_segment &&
			    summary.elapsed_ticks - Flight.gate_started_ticks >= i2f(2) &&
			    !flight_target_visible(player.pos, player.segnum, *robot, i2f(100))) {
				plan_flight_action(player);
				return true;
			}
			return false;
		}
		if (!Flight.key_carrier_death_frame) {
			Flight.key_carrier_death_frame = summary.frame_count;
			fprintf(stderr, "ROUTE-FLIGHT key carrier no longer live object=%d signature=%d frame=%u\n",
			        gate.source_object, gate.source_signature, summary.frame_count);
		}
		for (int i = 0; i <= Highest_object_index; ++i) {
			const auto &key = Objects[i];
			if (key.type == OBJ_POWERUP && key.id == receipt.pickup_powerup && !(key.flags & OF_SHOULD_BE_DEAD)) {
				plan_flight_action(player);
				return true;
			}
		}
		if (summary.frame_count - Flight.key_carrier_death_frame >= 5 * ROUTE_CONFIRMATION_FIXED_HZ)
			fail(ROUTE_CONFIRMATION_FAILED, "the selected key carrier died without an observed native key drop");
		return true;
	}
	if (!receipt.activation_frame) {
		if (waiting_for_removal) {
			if (xl_route_object_removal_gate_operated(gate))
				receipt.activation_frame = summary.frame_count;
		} else if (gate.kind == xl_route_gate_kind::pickup) {
			if (Flight.gate_pickup_frame && (gate.trigger < 0 || xl_route_pickup_gate_operated(gate)))
				receipt.activation_frame = Flight.gate_pickup_frame;
			else if (Flight.gate_pickup_frame)
				return true;
		} else if (gate.kind == xl_route_gate_kind::open_door ||
		           (Flight.guided_route.point_count && !xl_level_extensions_active())) {
			receipt.activation_frame = receipt.shot_frame;
		} else {
			xl_trigger_state native = {};
			const bool player_shot = gate.kind == xl_route_gate_kind::shoot;
			const unsigned int contact = player_shot ? receipt.shot_frame : Flight.gate_contact_frame;
			if (contact &&
			    xl_wall_trigger_state(gate.trigger, &native) && native.operated && !native.attached &&
			    native.object == summary.flight_actor_object && native.signature == summary.flight_actor_signature &&
			    bool(native.shot) == player_shot &&
			    native.elapsed <= summary.elapsed_ticks - Flight.gate_started_ticks)
				receipt.activation_frame = contact;
		}
	}
	if (!receipt.activation_frame)
		return false;
	if (gate.kind == xl_route_gate_kind::open_door) {
		const int wall = Segments[gate.target_segment].sides[gate.target_side].wall_num;
		if (wall < 0 || wall >= Num_walls || Walls[wall].state == WALL_DOOR_CLOSED)
			return true;
		Flight.timed_door_segment = gate.target_segment;
		Flight.timed_door_side = gate.target_side;
		Flight.timed_door_receipt = receipt;
		Flight.timed_door_prerequisite_index = -1;
		Flight.unplanned_replans_since_action = 0;
		plan_flight_action(player);
		return true;
	}
	bool effect = true;
	if (gate.target_segment >= 0) {
		const int wall = Segments[gate.target_segment].sides[gate.target_side].wall_num;
		effect = gate.unlock_only ? wall >= 0 && wall < Num_walls && !(Walls[wall].flags & WALL_DOOR_LOCKED)
		                          : bool(WALL_IS_DOORWAY(&Segments[gate.target_segment], gate.target_side) & WID_FLY_FLAG);
		if (effect && wall >= 0 && wall < Num_walls)
			receipt.target_wall_flags_after = Walls[wall].flags;
	}
	if (!effect)
		return !waiting_for_removal;
	if (waiting_for_removal) {
		const int wall = Segments[gate.target_segment].sides[gate.target_side].wall_num;
		receipt.wait_wall_type_after = wall >= 0 && wall < Num_walls ? Walls[wall].type : -1;
		receipt.wait_countdown_after = Countdown_timer;
	}
	if (Flight.guided_route.point_count) {
		if (!std::all_of(Flight.guided_targets.begin(), Flight.guided_targets.end(), guided_target_open))
			return true;
		for (const auto &target : Flight.guided_targets)
			receipt.guided_walls[receipt.guided_wall_count++] = { target.target_segment, target.target_side, target.unlock_only };
	}
	if (summary.flight_prerequisite_count >= ROUTE_CONFIRMATION_MAX_FLIGHT_PREREQUISITES) {
		fail(ROUTE_CONFIRMATION_PARTIAL, "flight prerequisite budget exhausted");
		return true;
	}
	receipt.effect_frame = summary.frame_count;
	summary.flight_prerequisites[summary.flight_prerequisite_count++] = receipt;
	Flight.unplanned_replans_since_action = 0;
	Flight.portal_stalls_since_action = 0;
	Flight.portal_misses = 0;
	std::fill(Flight.stalled_portal_sides.begin(), Flight.stalled_portal_sides.end(), 0);
	plan_flight_action(player);
	return true;
}

bool exclude_stalled_portal(int reactor_obstacle, int returned_to = -1)
{
	auto &summary = *Flight.summary;
	if (++Flight.portal_stalls_since_action > 8) {
		fail(ROUTE_CONFIRMATION_TIMEOUT, "bounded physical portal retries were exhausted");
		return false;
	}
	Flight.stalled_portal_sides[summary.flight_from_segment] |= 1u << summary.flight_side;
	++summary.flight_portal_stalls;
	summary.flight_portal_stall_frame = summary.frame_count;
	summary.flight_stalled_segment = summary.flight_from_segment;
	summary.flight_stalled_side = summary.flight_side;
	summary.flight_stalled_destination = summary.flight_to_segment;
	summary.flight_stalled_wall_segment = summary.flight_contact_segment;
	summary.flight_stalled_wall_side = summary.flight_contact_side;
	summary.flight_stalled_reactor_object = reactor_obstacle;
	summary.flight_stalled_reactor_alive = reactor_obstacle >= 0 && Objects[reactor_obstacle].shields >= 0;
	summary.flight_stalled_return_segment = returned_to;
	return true;
}

bool replan_after_stalled_portal(object &player)
{
	auto &summary = *Flight.summary;
	const int object_hit = summary.flight_contact_object;
	const bool reactor_obstacle = summary.flight_contact_kind == HIT_OBJECT && valid_object(object_hit) &&
	                              Objects[object_hit].type == OBJ_CNTRLCEN && Objects[object_hit].signature == summary.flight_contact_signature;
	const bool contact_evasion = Flight.contact_evasion_frame &&
	                             summary.frame_count < Flight.contact_evasion_frame + CONTACT_PORTAL_EVASION_FRAMES;
	const bool blocking_robot = Flight.gate_active && !contact_evasion && Players[Player_num].shields < i2f(15) &&
	                            summary.flight_contact_kind == HIT_OBJECT && valid_object(object_hit) &&
	                            Objects[object_hit].type == OBJ_ROBOT && Objects[object_hit].signature == summary.flight_contact_signature &&
	                            Objects[object_hit].shields > 0;
	const bool wall_hit = summary.flight_contact_kind == HIT_WALL &&
	                      (summary.flight_contact_segment == summary.flight_from_segment || summary.flight_contact_segment == summary.flight_to_segment);
	const bool staging_remains_blocked = wall_hit && Flight.flight_staging;
	const unsigned int blocked_frames = blocking_robot ? 3 * ROUTE_CONFIRMATION_FIXED_HZ / 2
	                                                   : (reactor_obstacle ? 2 : 10) * ROUTE_CONFIRMATION_FIXED_HZ;
	const unsigned int contact_age = blocking_robot ? 2 * ROUTE_CONFIRMATION_FIXED_HZ : ROUTE_CONFIRMATION_FIXED_HZ;
	if (summary.flight_destination == 0 || summary.flight_zero_thrust || Flight.timed_door_segment >= 0 ||
	    summary.flight_side < 0 || player.segnum != summary.flight_from_segment ||
	    summary.frame_count < summary.flight_step_started_frame + blocked_frames ||
	    (!wall_hit && !reactor_obstacle && !blocking_robot) || summary.flight_contact_frame < summary.flight_step_started_frame ||
	    (!staging_remains_blocked && summary.frame_count > summary.flight_contact_frame + contact_age))
		return false;
	if (exclude_stalled_portal(reactor_obstacle ? object_hit : -1) && !repath_flight_gate(player))
		plan_flight_action(player);
	return true;
}

void observe_timed_door_passability(unsigned int frame)
{
	if (Flight.timed_door_segment < 0 || Flight.timed_door_receipt.effect_frame ||
	    !(WALL_IS_DOORWAY(&Segments[Flight.timed_door_segment], Flight.timed_door_side) & WID_FLY_FLAG))
		return;
	auto &summary = *Flight.summary;
	if (summary.flight_prerequisite_count >= ROUTE_CONFIRMATION_MAX_FLIGHT_PREREQUISITES) {
		fail(ROUTE_CONFIRMATION_PARTIAL, "flight prerequisite budget exhausted");
		return;
	}
	auto &receipt = Flight.timed_door_receipt;
	const int wall = Segments[Flight.timed_door_segment].sides[Flight.timed_door_side].wall_num;
	receipt.target_wall_flags_after = Walls[wall].flags;
	receipt.effect_frame = frame;
	Flight.timed_door_prerequisite_index = summary.flight_prerequisite_count;
	summary.flight_prerequisites[summary.flight_prerequisite_count++] = receipt;
}

const object *flight_visible_robot(const object &player)
{
	const object *closest = nullptr;
	fix distance = i2f(80);
	for (int slot = 0; slot <= Highest_object_index; ++slot) {
		const auto &robot = Objects[slot];
		if (robot.type != OBJ_ROBOT || robot.shields < 0 || robot.id >= N_robot_types ||
		    Robot_info[robot.id].companion || (robot.flags & (OF_EXPLODING | OF_SHOULD_BE_DEAD)))
			continue;
		const fix candidate = vm_vec_dist_quick(&player.pos, &robot.pos);
		if (candidate < distance && flight_target_visible(player.pos, player.segnum, robot, distance)) {
			closest = &robot;
			distance = candidate;
		}
	}
	return closest;
}

void seek_clear_portal_aim(const object &player)
{
	const auto &summary = *Flight.summary;
	const int from = player.segnum, side = summary.flight_side, child = summary.flight_to_segment;
	const auto &pilot = Players[Player_num];
	const bool last_life_boss_approach = summary.flight_reactor_is_boss && summary.flight_reactor_firing_segment < 0 && pilot.lives == 1;
	const bool stopping_for_shields = Flight.gate.kind == xl_route_gate_kind::pickup &&
	                                  summary.flight_pending_prerequisite.pickup_powerup == POW_SHIELD_BOOST &&
	                                  summary.flight_reactor_is_boss && summary.flight_reactor_firing_segment < 0;
	const bool escaping_reactor = Control_center_destroyed && summary.flight_destination != 0;
	const bool avoiding_robot = Flight.gate_active && pilot.shields < i2f(35) &&
	                            (Flight.gate.kind == xl_route_gate_kind::shoot || stopping_for_shields);
	if (Flight.flight_portal_body_probed || Configured_zero_thrust || (!avoiding_robot && !escaping_reactor) ||
	    from < 0 || from >= Num_segments ||
	    side < 0 || child < 0 || child >= Num_segments ||
	    from != summary.flight_from_segment ||
	    !(WALL_IS_DOORWAY(&Segments[from], side) & WID_FLY_FLAG) ||
	    vm_vec_dist_quick(&player.pos, &Flight.flight_portal) > i2f(100))
		return;
	auto origin = player.pos;
	fvi_query query = {};
	query.p0 = &origin;
	query.p1 = &Flight.target_pos;
	query.startseg = from;
	query.thisobjnum = summary.flight_actor_object;
	query.rad = player.size;
	query.flags = FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS | FQ_GET_SEGLIST;
	fvi_info hit = {};
	if (find_vector_intersection(&query, &hit) != HIT_OBJECT || !valid_object(hit.hit_object) ||
	    !((avoiding_robot && Objects[hit.hit_object].type == OBJ_ROBOT) ||
	      (escaping_reactor && Objects[hit.hit_object].type == OBJ_CNTRLCEN)))
		return;
	Flight.flight_portal_body_probed = true;
	const int obstacle = hit.hit_object;
	int vertices[4];
	const int vertex_count = get_side_verts(vertices, from, side);
	const auto normal = flight_side_normal(from, side);
	fix best = INT32_MAX;
	for (int corner = 0; corner < vertex_count; ++corner) {
		vms_vector opening, candidate;
		vm_vec_avg(&opening, &Flight.flight_portal, &Vertices[vertices[corner]]);
		vm_vec_scale_add(&candidate, &opening, &normal, -2 * player.size);
		const fix distance = vm_vec_dist_quick(&player.pos, &candidate);
		if (distance >= best)
			continue;
		query.p1 = &candidate;
		if (find_vector_intersection(&query, &hit) != HIT_NONE || hit.hit_seg != child ||
		    hit.n_segs != 2 || hit.seglist[0] != from || hit.seglist[1] != child)
			continue;
		best = distance;
		Flight.target_pos = candidate;
	}
	if (best != INT32_MAX) {
		Flight.flight_staging = 0;
		Flight.flight_direct_approach = true;
	} else if (last_life_boss_approach || Objects[obstacle].type == OBJ_CNTRLCEN) {
		const auto clear = [&](vms_vector &start, vms_vector &end, int destination) {
			query.p0 = &start;
			query.p1 = &end;
			return find_vector_intersection(&query, &hit) == HIT_NONE && hit.hit_seg == destination &&
			       hit.n_segs == (destination == from ? 1 : 2) && hit.seglist[0] == from;
		};
		const auto consider_staging = [&](const vms_vector &opening) {
			vms_vector stage, destination;
			vm_vec_scale_add(&stage, &opening, &normal, 2 * player.size);
			vm_vec_scale_add(&destination, &opening, &normal, -2 * player.size);
			const fix distance = vm_vec_dist_quick(&player.pos, &stage);
			if (distance >= best || !clear(origin, stage, from) || !clear(stage, destination, child))
				return;
			best = distance;
			Flight.flight_staging = PORTAL_BYPASS_STAGING;
			Flight.flight_bypass_staging_point = stage;
			Flight.target_pos = destination;
			Flight.flight_direct_approach = true;
		};
		for (int corner = 0; corner < vertex_count; ++corner) {
			vms_vector edge;
			vm_vec_avg(&edge, &Vertices[vertices[corner]], &Vertices[vertices[(corner + 1) % vertex_count]]);
			for (const auto &side_point : { Vertices[vertices[corner]], edge }) {
				vms_vector opening;
				vm_vec_avg(&opening, &Flight.flight_portal, &side_point);
				consider_staging(opening);
			}
		}
		if (best == INT32_MAX && vertex_count == 4) {
			const fix inset = player.size + F1_0 / 4;
			for (int corner = 0; corner < vertex_count; ++corner) {
				const auto &point = Vertices[vertices[corner]];
				const fix width = (std::min) (vm_vec_dist(&point, &Vertices[vertices[(corner + 1) % vertex_count]]),
				                              vm_vec_dist(&point, &Vertices[vertices[(corner + vertex_count - 1) % vertex_count]]));
				if (width <= 4 * inset)
					continue;
				vms_vector direction, opening;
				vm_vec_sub(&direction, &point, &Flight.flight_portal);
				vm_vec_scale_add(&opening, &Flight.flight_portal, &direction, F1_0 - fixdiv(2 * inset, width));
				consider_staging(opening);
			}
		}
	}
	fprintf(stderr, "ROUTE-FLIGHT object in portal source=%d:%d object=%d clear_aim=%d staged=%d\n",
	        from, side, obstacle, best != INT32_MAX, Flight.flight_staging == PORTAL_BYPASS_STAGING);
}

void evade_contact_portal_robot(const object &player)
{
	const auto &summary = *Flight.summary;
	const int from = player.segnum, side = summary.flight_side, child = summary.flight_to_segment;
	if (Configured_zero_thrust || !Flight.gate_active || from != summary.flight_from_segment || side < 0 || child < 0 ||
	    !(WALL_IS_DOORWAY(&Segments[from], side) & WID_FLY_FLAG))
		return;
	const bool contact_gate = Flight.gate.kind == xl_route_gate_kind::contact;
	const auto frame = summary.frame_count;
	const int slot = summary.flight_contact_object;
	const auto &pending = summary.flight_pending_prerequisite;
	// Melee contact can pin a damaged ship even when the robot is off its steering line.
	const bool threatened_key = pending.acquired_key_flag && Players[Player_num].shields < i2f(30) &&
	                            valid_object(slot) && Objects[slot].type == OBJ_ROBOT &&
	                            Objects[slot].signature == summary.flight_contact_signature &&
	                            Objects[slot].id < N_robot_types && Robot_info[Objects[slot].id].attack_type;
	if (!contact_gate) {
		const bool seeks_shield = Flight.gate.kind == xl_route_gate_kind::pickup && pending.pickup_powerup == POW_SHIELD_BOOST;
		if (Flight.gate_aim || (!seeks_shield && !threatened_key))
			return;
		if (!Flight.contact_evasion_frame) {
			const auto &damage = summary.flight_last_player_damage;
			const bool key_detour = Flight.key_detour_pickup == std::make_pair(Flight.gate.source_object, Flight.gate.source_signature);
			// A shield detour during a reactor attack already has an approach to resume.
			if (seeks_shield && !key_detour && Flight.reactor_aim_started_frame && !Control_center_destroyed)
				return;
			if ((!key_detour && Players[Player_num].shields >= i2f(30)) || !damage.frame || damage.source_type != OBJ_ROBOT ||
			    damage.source_object != slot || damage.source_signature != summary.flight_contact_signature ||
			    summary.frame_count - damage.frame > ROUTE_CONFIRMATION_FIXED_HZ / 2)
				return;
		}
	}
	const bool recent_robot = summary.flight_contact_kind == HIT_OBJECT && valid_object(slot) &&
	                          Objects[slot].type == OBJ_ROBOT && Objects[slot].shields > 0 &&
	                          Objects[slot].signature == summary.flight_contact_signature &&
	                          summary.flight_contact_frame > summary.flight_step_started_frame &&
	                          summary.flight_contact_frame + ROUTE_CONFIRMATION_FIXED_HZ / 2 >= frame;
	if (!recent_robot && !Flight.contact_evasion_frame)
		return;
	auto origin = player.pos;
	const auto normal = flight_side_normal(from, side);
	fvi_query query = {};
	query.startseg = from;
	query.thisobjnum = summary.flight_actor_object;
	query.rad = player.size;
	if (!contact_gate && !threatened_key && !Flight.contact_evasion_frame) {
		// Contact at the back or side of the ship can leave the intended motion unobstructed.
		query.p0 = &origin;
		query.p1 = &Flight.target_pos;
		query.flags = FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS;
		fvi_info obstruction = {};
		if (find_vector_intersection(&query, &obstruction) != HIT_OBJECT || obstruction.hit_object != slot)
			return;
	}
	const auto clear = [&](vms_vector &start, vms_vector &end, int destination, int flags) {
		query.p0 = &start;
		query.p1 = &end;
		query.flags = flags | FQ_GET_SEGLIST;
		fvi_info hit = {};
		return find_vector_intersection(&query, &hit) == HIT_NONE && hit.hit_seg == destination &&
		       hit.n_segs == (destination == from ? 1 : 2) && hit.seglist[0] == from;
	};
	int vertices[4];
	const int count = get_side_verts(vertices, from, side);
	std::array<vms_vector, 9> openings;
	openings[0] = Flight.flight_portal;
	for (int i = 0; i < count; ++i) {
		vms_vector edge;
		vm_vec_avg(&edge, &Vertices[vertices[i]], &Vertices[vertices[(i + 1) % count]]);
		vm_vec_avg(&openings[1 + 2 * i], &Flight.flight_portal, &Vertices[vertices[i]]);
		vm_vec_avg(&openings[2 + 2 * i], &Flight.flight_portal, &edge);
	}
	for (int i = 0; i <= count * 2; ++i) {
		vms_vector destination;
		vm_vec_scale_add(&destination, &openings[i], &normal, -2 * player.size);
		if (clear(origin, destination, child, FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS)) {
			Flight.flight_staging = 0;
			Flight.flight_direct_approach = true;
			Flight.target_pos = destination;
			if (Flight.contact_evasion_frame)
				fprintf(stderr, "ROUTE-FLIGHT contact portal clear from=%d:%d frame=%u sample=%d\n", from, side, frame, i);
			Flight.contact_evasion_frame = 0;
			return;
		}
	}
	if (!recent_robot || Flight.contact_evasion_attempts >= 3 ||
	    (Flight.contact_evasion_frame && frame < Flight.contact_evasion_frame + CONTACT_PORTAL_EVASION_FRAMES))
		return;
	// The robot can move while the pilot repositions. Keep both legs clear of walls
	// at ship radius and give the pilot time to reach the selected side of the opening.
	fix best = INT32_MIN;
	vms_vector best_stage = {}, best_destination = {};
	const auto &obstacle = Objects[slot];
	for (int i = 0; i <= count * 2; ++i) {
		vms_vector destination;
		vm_vec_scale_add(&destination, &openings[i], &normal, -2 * player.size);
		for (int depth : { 2, 4, 6, 8 }) {
			vms_vector stage;
			vm_vec_scale_add(&stage, &openings[i], &normal, depth * player.size);
			if (vm_vec_dist_quick(&origin, &stage) < player.size ||
			    !clear(origin, stage, from, 0) || !clear(stage, destination, child, 0))
				continue;
			const fix score = vm_vec_dist_quick(&stage, &obstacle.pos) +
			                  2 * vm_vec_dist_quick(&openings[i], &obstacle.pos) -
			                  vm_vec_dist_quick(&origin, &stage) / 2;
			if (score > best) {
				best = score;
				best_stage = stage;
				best_destination = destination;
			}
		}
	}
	if (best == INT32_MIN)
		return;
	Flight.contact_evasion_frame = frame;
	++Flight.contact_evasion_attempts;
	Flight.flight_staging = PORTAL_BYPASS_STAGING;
	Flight.flight_bypass_staging_point = best_stage;
	Flight.target_pos = best_destination;
	Flight.flight_direct_approach = true;
	fprintf(stderr, "ROUTE-FLIGHT contact portal evade from=%d:%d robot=%d frame=%u stage=%d,%d,%d\n",
	        from, side, slot, frame, best_stage.x, best_stage.y, best_stage.z);
}

void evade_incoming_fire(const object &player)
{
	const auto &summary = *Flight.summary;
	const bool seeking_cloak = Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::pickup &&
	                           summary.flight_pending_prerequisite.pickup_powerup == POW_CLOAK;
	const bool seeking_shields = Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::pickup &&
	                             summary.flight_pending_prerequisite.pickup_powerup == POW_SHIELD_BOOST;
	const bool protecting_key_attempt = seeking_shields &&
	                                    Flight.key_detour_pickup == std::make_pair(Flight.gate.source_object, Flight.gate.source_signature);
	const bool started_cloaked = summary.flight_start_flags & PLAYER_FLAGS_CLOAKED;
	const int approach_limit = started_cloaked ? 25 : 40;
	const auto &incoming = summary.flight_first_player_damage;
	const bool taking_boss_approach_fire = (!Flight.gate_active || seeking_shields) &&
	                                       incoming.frame && incoming.source_type == OBJ_ROBOT;
	const bool exposed_boss_approach = summary.flight_reactor_is_boss && summary.flight_reactor_firing_segment >= 0 &&
	                                   summary.flight_start_lives == 1 && (started_cloaked || summary.flight_start_homing_ammo >= 2) &&
	                                   (taking_boss_approach_fire || summary.flight_start_shields < i2f(approach_limit));
	const bool defending_boss_stance = Flight.flight_reactor_aim && summary.flight_reactor_is_boss && summary.flight_reactor_damage_hits &&
	                                   summary.flight_start_lives == 1 && summary.flight_start_primary_weapon == LASER_INDEX;
	const bool seeking_shields_after_boss_hit = seeking_shields &&
	                                            summary.flight_reactor_is_boss && summary.flight_start_lives == 1 &&
	                                            summary.flight_reactor_projectile_damage.damage_hits > 0;
	const bool exposed_cloaked_reactor = summary.flight_reactor_object >= 0 && !summary.flight_reactor_is_boss && !Control_center_destroyed &&
	                                     started_cloaked && summary.flight_start_lives == 1 && summary.flight_start_primary_weapon == PLASMA_INDEX;
	const bool defending_guided_launch = Flight.guided_route.point_count && Flight.gate_aim;
	const bool defending_remote_approach = Flight.gate_active && Flight.gate_uses_advised_pose;
	const bool defending_boss_stance_after_reactor = summary.flight_prior_reactor_count && summary.flight_reactor_is_boss &&
	                                                 Flight.flight_reactor_aim && !Control_center_destroyed;
	const int transit_shield_limit = exposed_cloaked_reactor ? 40 : exposed_boss_approach ? approach_limit
	                                                            : protecting_key_attempt  ? 45
	                                                                                      : 15;
	const int shield_limit = defending_boss_stance_after_reactor ? 120 : defending_guided_launch || defending_remote_approach ? 90
	                                                                 : defending_boss_stance                                  ? 60
	                                                                                                                          : (seeking_cloak || seeking_shields_after_boss_hit ? 55 : transit_shield_limit);
	if (Configured_zero_thrust || summary.flight_destination == 0 || Players[Player_num].shields >= i2f(shield_limit) ||
	    player.segnum != summary.flight_from_segment)
		return;
	const int wall = summary.flight_side >= 0 ? Segments[player.segnum].sides[summary.flight_side].wall_num : -1;
	const bool aiming_at_door = Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::open_door && Flight.gate_aim;
	const bool escaping_without_homing = summary.flight_countdown_at_start > 0 && summary.flight_start_homing_ammo == 0;
	if (!defending_guided_launch && !defending_remote_approach && !seeking_cloak && !Flight.flight_reactor_aim &&
	    !aiming_at_door && Flight.timed_door_segment < 0 &&
	    !escaping_without_homing && !exposed_boss_approach && !exposed_cloaked_reactor && !seeking_shields_after_boss_hit &&
	    !protecting_key_attempt &&
	    (wall < 0 || wall >= Num_walls || Walls[wall].type != WALL_DOOR))
		return;

	const auto dot = [](const vms_vector &a, const vms_vector &b) {
		return f2fl(a.x) * f2fl(b.x) + f2fl(a.y) * f2fl(b.y) + f2fl(a.z) * f2fl(b.z);
	};
	const object *threat = nullptr;
	double soonest = 0.55;
	vms_vector closest = {}, motion = {};
	for (int slot = 0; slot <= Highest_object_index; ++slot) {
		const auto &weapon = Objects[slot];
		if (weapon.type != OBJ_WEAPON || weapon.movement_type != MT_PHYSICS ||
		    (weapon.ctype.laser_info.parent_type != OBJ_ROBOT && weapon.ctype.laser_info.parent_type != OBJ_CNTRLCEN) ||
		    !valid_object(slot) ||
		    vm_vec_dist_quick(&weapon.pos, &player.pos) > i2f(100))
			continue;
		vms_vector offset, velocity;
		vm_vec_sub(&offset, &weapon.pos, &player.pos);
		vm_vec_sub(&velocity, &weapon.mtype.phys_info.velocity, &player.mtype.phys_info.velocity);
		const double speed_sq = dot(velocity, velocity);
		if (speed_sq <= 0.0)
			continue;
		const double time = -dot(offset, velocity) / speed_sq;
		if (time <= 0.0 || time >= soonest)
			continue;
		vms_vector approach;
		vm_vec_scale_add(&approach, &offset, &velocity, static_cast<fix>(time * F1_0));
		if (vm_vec_mag(&approach) > weapon.size + player.size + F1_0)
			continue;
		threat = &weapon;
		soonest = time;
		closest = approach;
		motion = velocity;
	}
	if (!threat || !vm_vec_normalize(&motion))
		return;

	const vms_vector axes[] = { player.orient.rvec, player.orient.uvec };
	const fix shift_distance = player.size;
	auto origin = player.pos;
	fvi_query query = {};
	query.p0 = &origin;
	query.startseg = player.segnum;
	query.thisobjnum = summary.flight_actor_object;
	query.rad = player.size;
	double best = dot(closest, closest);
	int selected_axis = -1, selected_direction = 0;
	for (int axis = 0; axis < 2; ++axis) {
		for (int direction : { -1, 1 }) {
			vms_vector position, shift, separation;
			vm_vec_scale_add(&position, &origin, &axes[axis], direction * shift_distance);
			vm_vec_sub(&shift, &position, &origin);
			vm_vec_scale_add2(&shift, &motion, -vm_vec_dot(&shift, &motion));
			vm_vec_sub(&separation, &closest, &shift);
			const double clearance = dot(separation, separation);
			if (clearance <= best)
				continue;
			query.p1 = &position;
			fvi_info hit = {};
			if (find_vector_intersection(&query, &hit) != HIT_NONE || hit.hit_seg != player.segnum)
				continue;
			best = clearance;
			selected_axis = axis;
			selected_direction = direction;
		}
	}
	if (selected_axis < 0)
		return;
	if (selected_axis == 0)
		Controls.sideways_thrust_time = selected_direction * FrameTime;
	else
		Controls.vertical_thrust_time = selected_direction * FrameTime;
	if (Flight.dodged_weapon_signature != threat->signature) {
		Flight.dodged_weapon_signature = threat->signature;
		fprintf(stderr, "ROUTE-FLIGHT dodged incoming weapon=%d signature=%d room=%d frame=%u seconds=%.3f axis=%d direction=%d\n",
		        static_cast<int>(threat - Objects), threat->signature, player.segnum, summary.frame_count, soonest,
		        selected_axis, selected_direction);
	}
}

void adjust_switch_aim(const object &player)
{
	const auto &gate = Flight.gate;
	auto &summary = *Flight.summary;
	const int contacts = summary.flight_selected_wall_shot_contacts - Flight.gate_sample_contact_base;
	if (contacts < 3 && summary.frame_count - Flight.gate_sample_frame < 120)
		return;
	if (!Flight.gate_overlay_sampled && Flight.gate_approach_segment != gate.source_segment &&
	    summary.flight_transparent_switch_contacts > Flight.gate_transparent_contact_base) {
		Flight.gate_overlay_sampled = true;
		if (find_switch_overlay_aim(player, gate, Flight.gate_shot_target, true)) {
			Flight.gate_texture_aim = true;
			++summary.flight_switch_aim_samples;
			fprintf(stderr, "ROUTE-FLIGHT remote switch opaque point fixed=(%d,%d,%d)\n", Flight.gate_shot_target.x,
			        Flight.gate_shot_target.y, Flight.gate_shot_target.z);
			return;
		}
	}
	int vertices[4];
	const int count = get_side_verts(vertices, gate.source_segment, gate.source_side);
	if (count < 3 || count > 4 || Flight.gate_shot_sample >= 4 * count)
		return;
	const int sample = Flight.gate_shot_sample++;
	const int vertex = sample % count;
	vms_vector sample_point = Vertices[vertices[vertex]];
	if ((sample / count) % 2)
		vm_vec_avg(&sample_point, &sample_point, &Vertices[vertices[(vertex + 1) % count]]);
	vms_vector offset;
	vm_vec_sub(&offset, &sample_point, &Flight.gate_shot_center);
	vm_vec_scale_add(&Flight.gate_shot_target, &Flight.gate_shot_center, &offset,
	                 sample < 2 * count ? F1_0 / 4 : F1_0 / 2);
	Flight.gate_sample_contact_base = summary.flight_selected_wall_shot_contacts;
	Flight.gate_sample_frame = summary.frame_count;
	++summary.flight_switch_aim_samples;
}

#endif

vms_vector flight_side_normal(int segment, int side)
{
#ifdef COMPACT_SEGS
	vms_vector normal;
	get_side_normal(&Segments[segment], side, 0, &normal);
	return normal;
#else
	return Segments[segment].sides[side].normals[0];
#endif
}

#ifdef DXX_XL_RUNTIME
vms_vector guided_position(const guided_missile_route_point &point)
{
	return { point.position[0], point.position[1], point.position[2] };
}

bool drive_guided_projectile(const object &player)
{
	const auto &route = Flight.guided_route;
	const auto *weapon = Guided_missile[Player_num];
	if (!route.point_count || !weapon || weapon->type != OBJ_WEAPON || weapon->id != GUIDEDMISS_ID ||
	    weapon->signature != Guided_missile_sig[Player_num] || weapon->signature != Flight.guided_projectile)
		return false;
	int &next = Flight.guided_waypoint;
	const int last = route.point_count - 1;
	auto origin = weapon->pos;
	if (next < last) {
		auto end = guided_position(route.points[next + 1]);
		fvi_query query = {};
		query.p0 = &origin;
		query.p1 = &end;
		query.startseg = weapon->segnum;
		query.thisobjnum = static_cast<int>(weapon - Objects);
		query.rad = weapon->size;
		query.flags = FQ_TRANSPOINT;
		fvi_info hit = {};
		const int fate = find_vector_intersection(&query, &hit);
		if (next + 1 == last ? fate == HIT_WALL && hit.hit_side_seg == Flight.gate.source_segment && hit.hit_side == Flight.gate.source_side
		                     : fate == HIT_NONE) {
			++next;
			// Recheck the panel from the live missile, where steering can land outside the opaque area
			if (next == last && Flight.guided_nearby && !Flight.gate.unlock_only)
				Flight.guided_final_aim_valid = find_switch_overlay_aim(*weapon, Flight.gate, Flight.guided_final_aim, true,
				                                                        weapon->size, static_cast<int>(weapon - Objects));
		}
	}
	vms_vector aim = next == last && Flight.guided_final_aim_valid ? Flight.guided_final_aim : guided_position(route.points[next]);
	vms_vector direction;
	if (next < last) {
		const auto start = guided_position(next ? route.points[next - 1] : route.launch);
		vms_vector ray, offset;
		const fix length = vm_vec_normalized_dir(&ray, &aim, &start);
		vm_vec_sub(&offset, &origin, &start);
		// Track the certified line more closely in the narrow recovery approach
		const fix lookahead = std::clamp(vm_vec_dot(&offset, &ray) + i2f(Flight.guided_nearby ? 5 : 14), fix{ 0 }, length);
		vm_vec_scale_add(&aim, &start, &ray, lookahead);
	}
	vm_vec_normalized_dir(&direction, &aim, &origin);
	const auto &orient = weapon->orient;
	const double x = f2fl(vm_vec_dot(&direction, &orient.rvec)), y = f2fl(vm_vec_dot(&direction, &orient.uvec)),
	             z = f2fl(vm_vec_dot(&direction, &orient.fvec));
	const double angle_units = 65536.0 / std::acos(-1.0);
	Controls.heading_time = std::clamp(static_cast<fix>(angle_units * std::atan2(x, z)), -FrameTime, FrameTime);
	Controls.pitch_time = std::clamp(static_cast<fix>(-angle_units * std::atan2(y, std::hypot(x, z))), -FrameTime / 2, FrameTime / 2);
	evade_incoming_fire(player);
	return true;
}
#endif

void drive_player_flight(const object &player)
{
#ifdef DXX_XL_RUNTIME
	if (drive_guided_projectile(player))
		return;
#endif
	const auto &summary = *Flight.summary;
	bool aim_precisely = Flight.flight_reactor_aim;
#ifdef DXX_XL_RUNTIME
	const bool blasting = Flight.blastable_wall >= 0 && summary.flight_side >= 0 && player.segnum == summary.flight_from_segment &&
	                      !(WALL_IS_DOORWAY(&Segments[player.segnum], summary.flight_side) & WID_FLY_FLAG);
	seek_clear_portal_aim(player);
	evade_contact_portal_robot(player);
	steer_laterally_while_firing(player);
	if (Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::pickup && summary.flight_side < 0 &&
	    valid_object(Flight.gate.source_object)) {
		const auto &pickup = Objects[Flight.gate.source_object];
		if (pickup.signature == Flight.gate.source_signature && Flight.gate_approach_segment == player.segnum)
			Flight.target_pos = pickup.pos;
	}
	if (!blasting && summary.flight_destination != 0 && summary.flight_side >= 0 && player.segnum == summary.flight_from_segment &&
	    !Flight.flight_adjusted_approach && summary.flight_contact_kind == HIT_WALL &&
	    summary.flight_contact_frame + 1 >= summary.frame_count) {
		const fix distance = vm_vec_dist(&player.pos, &Flight.target_pos);
		if (distance < Flight.flight_best_distance - F1_0 / 8) {
			Flight.flight_best_distance = distance;
			Flight.flight_still_frames = 0;
		} else if (++Flight.flight_still_frames >= ROUTE_CONFIRMATION_FIXED_HZ) {
			const auto normal = flight_side_normal(player.segnum, summary.flight_side);
			vm_vec_scale_add(&Flight.target_pos, &Flight.flight_portal, &normal, -2 * player.size);
			Flight.flight_staging = 2;
			Flight.flight_adjusted_approach = 1;
		}
	}
#endif
	vms_vector target = Flight.target_pos;
#ifdef DXX_XL_RUNTIME
	if (blasting) {
		const auto normal = flight_side_normal(player.segnum, summary.flight_side);
		vm_vec_scale_add(&target, &Flight.flight_portal, &normal, player.size + 3 * F1_0 / 2);
	} else
#endif
	    if (Flight.flight_staging) {
		if (Flight.flight_staging == 2) {
			const auto normal = flight_side_normal(player.segnum, summary.flight_side);
			vm_vec_scale_add(&target, &Flight.flight_portal, &normal, player.size);
		} else if (Flight.flight_staging == PORTAL_BYPASS_STAGING) {
			target = Flight.flight_bypass_staging_point;
		} else {
			compute_segment_center(&target, &Segments[player.segnum]);
		}
		fix staging_distance = player.size / 2;
		if (Flight.flight_staging == 1 && summary.frame_count - summary.flight_step_started_frame >= 2 * ROUTE_CONFIRMATION_FIXED_HZ)
			staging_distance = player.size;
		if (vm_vec_dist(&target, &player.pos) < staging_distance) {
			Flight.flight_staging = 0;
			target = Flight.target_pos;
		}
	}
	Flight.summary->flight_last_steering_target[0] = target.x;
	Flight.summary->flight_last_steering_target[1] = target.y;
	Flight.summary->flight_last_steering_target[2] = target.z;
	Flight.summary->flight_last_steering_staging = Flight.flight_staging;
	vms_vector direction;
	vm_vec_sub(&direction, &target, &player.pos);
	const double distance = f2fl(vm_vec_normalize(&direction));
	const auto &orient = player.orient;
	const auto &physics = player.mtype.phys_info;
	const auto local_components = [&orient](const vms_vector &vector) -> dxx_pilot::local_axes {
		return { f2fl(vm_vec_dot(&vector, &orient.rvec)), f2fl(vm_vec_dot(&vector, &orient.uvec)),
			     f2fl(vm_vec_dot(&vector, &orient.fvec)) };
	};
	double speed = (std::min) (25.0, 2 * distance);
#ifdef DXX_XL_RUNTIME
	const bool timed_transit = Flight.timed_door_segment >= 0 && summary.flight_side >= 0 && !Flight.flight_staging;
	const auto &damage = summary.flight_last_player_damage;
	const auto &maneuvering_pilot = Players[Player_num];
	const fix shields = maneuvering_pilot.shields;
	const bool exposed_escape_start = summary.flight_countdown_at_start > 0 && shields < i2f(90) &&
	                                  maneuvering_pilot.primary_weapon == LASER_INDEX && !maneuvering_pilot.secondary_ammo[HOMING_INDEX] &&
	                                  damage.frame && damage.source_type == OBJ_ROBOT && summary.frame_count <= damage.frame + 90;
	const bool urgent_escape = !Configured_zero_thrust && !Flight.flight_staging && !Flight.gate_active &&
	                           summary.flight_destination != 0 && summary.flight_side >= 0 &&
	                           (shields < i2f(45) || exposed_escape_start) && reactor_countdown_is_active();
	const bool reactor_transit = !Configured_zero_thrust && !Flight.gate_active && !Flight.flight_staging &&
	                             Flight.flight_direct_approach && summary.flight_side >= 0 &&
	                             summary.flight_reactor_object >= 0 && !Control_center_destroyed &&
	                             Players[Player_num].shields < i2f(90) && distance > 16.0;
	const auto &first_damage = summary.flight_first_player_damage;
	const bool unlock_transit_under_fire = !Configured_zero_thrust && Flight.gate_active && Flight.gate.unlock_only &&
	                                       !Flight.flight_staging && summary.flight_side >= 0 &&
	                                       (damage.shields_before - damage.shields_after >= i2f(8) ||
	                                        first_damage.shields_before - first_damage.shields_after >= i2f(8));
	const bool cloaked_reactor_transit = !Flight.gate_active && summary.flight_side >= 0 && summary.flight_reactor_object >= 0 &&
	                                     (summary.flight_reactor_is_boss || maneuvering_pilot.lives == 1) &&
	                                     !Control_center_destroyed && (maneuvering_pilot.flags & PLAYER_FLAGS_CLOAKED);
	const auto &pickup = summary.flight_pending_prerequisite;
	const bool vulnerable_pickup = (pickup.acquired_key_flag && shields < i2f(45)) ||
	                               (pickup.pickup_powerup == POW_ENERGY && !pickup.acquired_key_flag && shields < i2f(55));
	const bool pickup_afterburner_transit = !Configured_zero_thrust && Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::pickup &&
	                                        vulnerable_pickup && summary.flight_side >= 0 && !Flight.flight_staging &&
	                                        Flight.flight_direct_approach && (maneuvering_pilot.flags & PLAYER_FLAGS_AFTERBURNER);
	const bool cloak_transit = !Configured_zero_thrust && Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::pickup &&
	                           pickup.pickup_powerup == POW_CLOAK && summary.flight_side >= 0 && !Flight.flight_staging && Flight.flight_direct_approach;
	const bool long_key_route = pickup.acquired_key_flag && Flight.gate_path_index + 8 < Flight.gate_path_sides.size();
	const bool armed_pickup_transit = !Configured_zero_thrust && Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::pickup &&
	                                  (long_key_route || pickup.pickup_powerup == POW_HOMING_AMMO_1) &&
	                                  summary.flight_side >= 0 && !Flight.flight_staging && Flight.flight_direct_approach && shields < i2f(60) &&
	                                  maneuvering_pilot.primary_weapon == PLASMA_INDEX && maneuvering_pilot.energy >= i2f(60);
	const bool long_gate_transit = !Configured_zero_thrust && Flight.gate_active && !Flight.flight_staging && summary.flight_side >= 0 &&
	                               Flight.gate_path_sides.size() >= 12 &&
	                               ((Flight.gate.kind == xl_route_gate_kind::contact && shields < i2f(55)) ||
	                                (Flight.gate.kind == xl_route_gate_kind::shoot && shields < i2f(20)));
	const bool exposed_boss_gate_transit = !Configured_zero_thrust && Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::shoot &&
	                                       summary.flight_reactor_is_boss && summary.flight_reactor_firing_segment < 0 &&
	                                       !Flight.flight_staging && summary.flight_side >= 0 &&
	                                       damage.source_type == OBJ_ROBOT && damage.frame &&
	                                       summary.frame_count <= damage.frame + 2 * ROUTE_CONFIRMATION_FIXED_HZ;
	const int all_keys = KEY_BLUE | KEY_RED | KEY_GOLD;
	const bool touching_robot = summary.flight_contact_object_type == OBJ_ROBOT &&
	                            summary.flight_contact_frame >= summary.flight_step_started_frame &&
	                            summary.frame_count <= summary.flight_contact_frame + ROUTE_CONFIRMATION_FIXED_HZ / 2;
	const bool direct_keyed_boss_gate = exposed_boss_gate_transit && Flight.flight_direct_approach &&
	                                    !touching_robot && Flight.gate_path_sides.size() >= 12 &&
	                                    (maneuvering_pilot.flags & all_keys) == all_keys;
	const bool teleport_transit = !Configured_zero_thrust && Flight.planned_teleport.segment >= 0 &&
	                              !Flight.flight_staging && summary.flight_side >= 0 && shields < i2f(15);
	const bool resupply_transit = !Configured_zero_thrust && summary.flight_terminal_goal && Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::pickup &&
	                              !Flight.flight_staging && summary.flight_side >= 0 && shields < i2f(15) &&
	                              summary.flight_pending_prerequisite.pickup_powerup == POW_SHIELD_BOOST;
	const bool distant_boss_shield = summary.flight_start_shields < i2f(35) && Flight.gate_path_sides.size() >= 8;
	const bool armed_shield_transit = !Configured_zero_thrust && Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::pickup &&
	                                  !Flight.flight_staging && Flight.flight_direct_approach && summary.flight_side >= 0 && shields < i2f(45) &&
	                                  summary.flight_reactor_is_boss && (summary.flight_reactor_firing_segment < 0 || distant_boss_shield) &&
	                                  maneuvering_pilot.lives == 1 &&
	                                  maneuvering_pilot.secondary_ammo[HOMING_INDEX] >= 2 && pickup.pickup_powerup == POW_SHIELD_BOOST;
	const int contact_texture = summary.flight_contact_kind == HIT_WALL && summary.flight_contact_segment == player.segnum &&
	                                    summary.flight_contact_side >= 0 && summary.flight_contact_side < MAX_SIDES_PER_SEGMENT
	                                ? Segments[player.segnum].sides[summary.flight_contact_side].tmap_num
	                                : -1;
	const bool lava_transit = !Configured_zero_thrust && summary.flight_side >= 0 && !Flight.flight_staging &&
	                          contact_texture >= 0 && contact_texture < NumTextures && TmapInfo[contact_texture].damage > 0 &&
	                          summary.flight_contact_frame >= summary.flight_step_started_frame &&
	                          damage.frame >= summary.flight_step_started_frame && damage.source_object == summary.flight_actor_object &&
	                          damage.source_signature == summary.flight_actor_signature;
	const bool settling_for_pickup = Flight.gate_active && Flight.pickup_approach_departures > 0 &&
	                                 (summary.flight_side < 0 || summary.flight_to_segment == Flight.gate_approach_segment);
	const bool depleted_key_transit = !Configured_zero_thrust && Flight.gate_active && pickup.acquired_key_flag &&
	                                  maneuvering_pilot.primary_weapon == LASER_INDEX && maneuvering_pilot.energy < i2f(15) &&
	                                  maneuvering_pilot.secondary_ammo[HOMING_INDEX] > 0;
	const bool armed_key_transit = !Configured_zero_thrust && Flight.gate_active && pickup.acquired_key_flag &&
	                               maneuvering_pilot.primary_weapon == GAUSS_INDEX && maneuvering_pilot.primary_ammo[VULCAN_INDEX] > 0;
	const object *blocking_robot = nullptr;
	const int contact = summary.flight_contact_object;
	if ((urgent_escape || depleted_key_transit || armed_key_transit) && summary.flight_side >= 0 && summary.flight_contact_object_type == OBJ_ROBOT &&
	    summary.flight_contact_frame >= summary.flight_step_started_frame &&
	    summary.frame_count <= summary.flight_contact_frame + 90 && valid_object(contact)) {
		const auto &robot = Objects[contact];
		if (robot.type == OBJ_ROBOT && robot.signature == summary.flight_contact_signature && robot.shields > 0 &&
		    flight_target_visible(player.pos, player.segnum, robot, i2f(35)))
			blocking_robot = &robot;
	}
	if (timed_transit)
		speed = 100.0;
	else if (urgent_escape) {
		speed = blocking_robot ? 0.0 : Flight.flight_direct_approach ? 100.0
		                                                             : (std::min) (55.0, 3 * distance);
		++Flight.summary->flight_escape_sprint_frames;
	} else if (reactor_transit) {
		speed = cloaked_reactor_transit ? 100.0 : (std::min) (55.0, 2 * distance);
		++Flight.summary->flight_reactor_transit_frames;
	} else if (blocking_robot)
		speed = armed_key_transit ? -12.0 : 0.0;
	else if (pickup_afterburner_transit || cloak_transit || armed_shield_transit)
		speed = (std::min) (55.0, 3 * distance);
	else if (unlock_transit_under_fire || long_gate_transit || armed_pickup_transit || exposed_boss_gate_transit || teleport_transit || resupply_transit || lava_transit)
		speed = 100.0;
	else if (Flight.contact_evasion_frame && Flight.flight_staging == PORTAL_BYPASS_STAGING)
		speed = (std::min) (55.0, 3 * distance);
	else if (Flight.gate_active && Flight.gate_uses_advised_pose && Flight.flight_direct_approach &&
	         !Flight.flight_staging && summary.flight_side >= 0)
		speed = (std::min) (75.0, 3 * distance);
	else if (settling_for_pickup)
		speed = (std::min) (14.0, 1.6 * distance);
	else if (Flight.gate_active && !Flight.gate.unlock_only && summary.flight_side >= 0 && !Flight.flight_staging)
		speed = (std::min) (32.0, 2 * distance);
#endif
	const auto movement = local_components(direction);
#ifdef DXX_XL_RUNTIME
	if ((urgent_escape || pickup_afterburner_transit) && !blocking_robot && Flight.flight_direct_approach && movement.forward > 0.98 && distance > 18.0 &&
	    (maneuvering_pilot.flags & PLAYER_FLAGS_AFTERBURNER) && maneuvering_pilot.afterburner_charge > F1_0 / 10) {
		Controls.afterburner_state = 1;
		Flight.afterburner_charge_before = maneuvering_pilot.afterburner_charge;
	}
#endif
	if (!Configured_zero_thrust) {
		const auto thrust = dxx_pilot::track_velocity(FrameTime, movement, speed, local_components(physics.velocity));
		Controls.forward_thrust_time = thrust.forward;
		Controls.sideways_thrust_time = thrust.sideways;
		Controls.vertical_thrust_time = thrust.vertical;
	}
#ifdef DXX_XL_RUNTIME
	evade_incoming_fire(player);
#endif
	auto look = movement;
	bool fire = Flight.flight_fire && !Flight.flight_staging;
#ifdef DXX_XL_RUNTIME
	const bool guiding = Flight.guided_route.point_count && Flight.gate_aim;
	if (guiding)
		fire = false;
	fire |= timed_transit;
	int secondary = -1;
	const object *aim = blocking_robot;
	const auto &pilot = Players[Player_num];
	const auto &pending = summary.flight_pending_prerequisite;
	if (guiding) {
		aim = flight_visible_robot(player);
		if (!aim && damage.frame && damage.source_type == OBJ_ROBOT && valid_object(damage.source_object) &&
		    summary.frame_count - damage.frame < 3 * ROUTE_CONFIRMATION_FIXED_HZ) {
			const auto &attacker = Objects[damage.source_object];
			if (attacker.type == OBJ_ROBOT && attacker.signature == damage.source_signature && attacker.shields >= 0 &&
			    flight_target_visible(player.pos, player.segnum, attacker, i2f(145)))
				aim = &attacker;
		}
		fire = aim != nullptr;
	}
	const bool defensive_missile_ready = urgent_escape && shields < i2f(30) && pilot.secondary_ammo[HOMING_INDEX] > 0;
	if (!aim && defensive_missile_ready && damage.frame && summary.frame_count <= damage.frame + 120 && valid_object(damage.source_object)) {
		const auto &attacker = Objects[damage.source_object];
		if (attacker.type == OBJ_ROBOT && attacker.signature == damage.source_signature && attacker.shields > 0 &&
		    flight_target_visible(player.pos, player.segnum, attacker, i2f(85)))
			aim = &attacker;
	}
	fire |= aim != nullptr;
	const bool preserve_switch_energy = Flight.gate_active && !Flight.flight_fire &&
	                                    pilot.primary_weapon == LASER_INDEX && pilot.energy < i2f(15);
	if (blasting) {
		vms_vector sight;
		vm_vec_sub(&sight, &Flight.flight_portal, &player.pos);
		vm_vec_normalize(&sight);
		look = local_components(sight);
		fire = distance < f2fl(player.size / 2);
		aim_precisely = true;
	} else if (Flight.flight_reactor_aim) {
		const int slot = summary.flight_reactor_object;
		const auto type = summary.flight_reactor_is_boss ? OBJ_ROBOT : OBJ_CNTRLCEN;
		fire = valid_object(slot) && Objects[slot].type == type && Objects[slot].shields >= 0 &&
		       Objects[slot].signature == summary.flight_reactor_signature &&
		       flight_target_visible(player.pos, player.segnum, Objects[slot], i2f(120));
		if (fire) {
			Flight.reactor_last_visible_frame = summary.frame_count;
			Flight.reactor_last_visible_segment = Objects[slot].segnum;
		}
		if (valid_object(slot))
			aim = &Objects[slot];
		if (summary.flight_reactor_is_boss && pilot.lives == 1 && pilot.primary_weapon == LASER_INDEX &&
		    pilot.shields < i2f(35) && pilot.secondary_ammo[HOMING_INDEX] >= 2 &&
		    damage.frame && summary.frame_count - damage.frame < ROUTE_CONFIRMATION_FIXED_HZ &&
		    damage.source_type == OBJ_ROBOT && damage.source_object != slot && valid_object(damage.source_object)) {
			const auto &attacker = Objects[damage.source_object];
			if (attacker.type == OBJ_ROBOT && attacker.signature == damage.source_signature && attacker.shields > 0 &&
			    flight_target_visible(player.pos, player.segnum, attacker, i2f(90))) {
				aim = &attacker;
				fire = true;
			}
		}
	} else if (Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::key_carrier && summary.flight_side < 0) {
		aim = flight_key_carrier(Flight.gate);
		fire = aim && flight_target_visible(player.pos, player.segnum, *aim, i2f(100));
		aim_precisely = true;
	} else if (!aim && !timed_transit && !urgent_escape && !settling_for_pickup && !preserve_switch_energy && !cloaked_reactor_transit &&
	           !direct_keyed_boss_gate &&
	           !Flight.gate_aim && summary.flight_destination != 0 &&
	           (Control_center_destroyed || Flight.gate_active || Flight.planned_teleport.segment >= 0 || summary.flight_reactor_object >= 0)) {
		aim = flight_visible_robot(player);
		fire |= aim != nullptr;
	}
	if (aim) {
		vms_vector sight;
		vm_vec_sub(&sight, &aim->pos, &player.pos);
		const fix aim_distance = vm_vec_mag(&sight);
		if (Flight.gate_active && (pending.acquired_key_flag || exposed_boss_gate_transit) && aim->type == OBJ_ROBOT && aim->movement_type == MT_PHYSICS &&
		    pilot.primary_weapon == LASER_INDEX && pilot.laser_level < 4 &&
		    (pilot.shields < i2f(65) || Flight.gate.kind == xl_route_gate_kind::key_carrier)) {
			const fix speed = Weapon_info[LASER_ID_L1 + pilot.laser_level].speed[Difficulty_level];
			if (speed > 0) {
				const fix travel_time = (std::min) (fixdiv(aim_distance, speed), F1_0 / 2);
				vm_vec_scale_add2(&sight, &aim->mtype.phys_info.velocity, travel_time);
			}
		}
		vm_vec_normalize(&sight);
		look = local_components(sight);
		if (!Configured_zero_thrust && Flight.flight_reactor_aim && fire && pilot.shields < i2f(45) &&
		    pilot.secondary_ammo[HOMING_INDEX] > 0 && aim_distance > i2f(32) && look.forward > 0.998)
			secondary = HOMING_INDEX;
		if (!Configured_zero_thrust && Flight.flight_reactor_aim && fire && summary.flight_reactor_is_boss &&
		    aim - Objects == summary.flight_reactor_object && pilot.lives == 1 && pilot.shields < i2f(20) &&
		    pilot.secondary_ammo[MEGA_INDEX] > 0 && aim_distance > i2f(80))
			secondary = MEGA_INDEX;
		if (defensive_missile_ready && aim_distance > i2f(32) && look.forward > 0.992)
			secondary = HOMING_INDEX;
		if (depleted_key_transit && blocking_robot == aim && aim_distance > player.size + aim->size && look.forward > 0.992)
			secondary = HOMING_INDEX;
		const bool seeking_shields = Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::pickup &&
		                             Flight.gate.trigger < 0 && !pending.acquired_key_flag;
		if (!Configured_zero_thrust && !Flight.flight_reactor_aim && !blocking_robot &&
		    !seeking_shields &&
		    ((Flight.gate_active && !Flight.gate.unlock_only) || (!Flight.gate_active && summary.flight_reactor_object >= 0)) &&
		    pilot.shields < i2f(60) && aim_distance > i2f(32) && look.forward > 0.992) {
			const bool pursuing_key = Flight.gate_active && (pending.acquired_key_flag || exposed_boss_gate_transit);
			const bool defending_required_pickup = Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::pickup &&
			                                       Flight.gate.trigger >= 0 && pilot.lives == 1 && Flight.gate_path_sides.size() >= 12;
			if ((pursuing_key || defending_required_pickup) && pilot.secondary_ammo[HOMING_INDEX] > 0)
				secondary = HOMING_INDEX;
			else if (pilot.secondary_ammo[SMART_INDEX] > 0)
				secondary = SMART_INDEX;
		}
	} else if (!blasting && Flight.gate_aim) {
		if (Flight.gate.kind == xl_route_gate_kind::shoot && !Flight.gate_texture_aim)
			adjust_switch_aim(player);
		vms_vector sight;
		auto muzzle = player.pos;
		if (!guiding && Flight.gate_texture_aim && (pilot.primary_weapon == LASER_INDEX || pilot.primary_weapon == PLASMA_INDEX)) {
			vms_matrix transposed;
			vm_copy_transpose_matrix(&transposed, &player.orient);
			for (int gun = 0; gun < 2; ++gun) {
				vms_vector local = Player_ship->gun_points[gun], offset, position;
				xl_model_gun_point(&player, gun, &local);
				vm_vec_rotate(&offset, &local, &transposed);
				vm_vec_add(&position, &player.pos, &offset);
				if (!get_seg_masks(&position, player.segnum, 0, __FILE__, __LINE__).centermask) {
					muzzle = position;
					break;
				}
			}
		}
		vm_vec_sub(&sight, &Flight.gate_shot_target, &muzzle);
		vm_vec_normalize(&sight);
		look = local_components(sight);
	}
#endif
	const auto turn = dxx_pilot::track_heading(FrameTime, look, f2fl(physics.rotvel.x), f2fl(physics.rotvel.y));
	Controls.heading_time = turn.heading;
	Controls.pitch_time = turn.pitch;
#ifdef DXX_XL_RUNTIME
	const double firing_alignment = guiding && aim ? 0.98 : Flight.gate_aim && Flight.gate_texture_aim ? 0.9998
	                                                    : aim_precisely                                ? 0.998
	                                                                                                   : 0.95;
#else
	const double firing_alignment = aim_precisely ? 0.998 : 0.95;
#endif
	Controls.fire_primary_state = !Configured_zero_thrust && fire && look.forward > firing_alignment;
#ifdef DXX_XL_RUNTIME
	if (guiding && !aim && (!damage.frame || summary.frame_count - damage.frame >= 3 * ROUTE_CONFIRMATION_FIXED_HZ / 2) &&
	    pilot.secondary_ammo[GUIDED_INDEX] && look.forward > 0.99995 && distance < 0.25 && vm_vec_mag(&physics.velocity) < F1_0) {
		if (pilot.secondary_weapon == GUIDED_INDEX)
			Controls.fire_secondary_state = 1;
		else
			Controls.select_weapon_count = HOMING_INDEX + 6;
		const int ammo = pilot.secondary_ammo[GUIDED_INDEX];
		do_weapon_n_item_stuff();
		Controls.fire_secondary_state = 0;
		if (pilot.secondary_ammo[GUIDED_INDEX] < ammo && Guided_missile[Player_num]) {
			Flight.guided_waypoint = 0;
			Flight.guided_projectile = Guided_missile[Player_num]->signature;
			Flight.guided_final_aim_valid = false;
			++Flight.summary->flight_secondary_shots;
		}
	}
	if (!Configured_zero_thrust && summary.flight_reactor_object >= 0 && Players[Player_num].primary_weapon == FUSION_INDEX) {
		// The pickup is a door prerequisite. Select the normal laser before sustained combat
		Controls.fire_primary_state = 0;
		Controls.select_weapon_count = LASER_INDEX + 1;
		do_weapon_n_item_stuff();
	} else if (!Configured_zero_thrust && Flight.gate_active && pending.acquired_key_flag && summary.flight_reactor_is_boss &&
	           pilot.primary_weapon == LASER_INDEX && pilot.laser_level < MAX_LASER_LEVEL && pilot.energy >= i2f(45) &&
	           (pilot.primary_weapon_flags & (1 << PLASMA_INDEX))) {
		Controls.fire_primary_state = 0;
		Controls.select_weapon_count = PLASMA_INDEX + 1;
		do_weapon_n_item_stuff();
		fprintf(stderr, "ROUTE-FLIGHT requested owned Plasma on key approach room=%d frame=%u\n", player.segnum, summary.frame_count);
	} else if (!Configured_zero_thrust && Flight.flight_reactor_aim && !summary.flight_reactor_is_boss &&
	           pilot.primary_weapon == GAUSS_INDEX && pilot.lives == 1 && pilot.shields < i2f(30) &&
	           pilot.energy >= i2f(45) && (pilot.primary_weapon_flags & (1 << PLASMA_INDEX))) {
		Controls.fire_primary_state = 0;
		Controls.select_weapon_count = PLASMA_INDEX + 1;
		do_weapon_n_item_stuff();
		fprintf(stderr, "ROUTE-FLIGHT requested Plasma at reactor firing position room=%d frame=%u\n",
		        player.segnum, summary.frame_count);
	}
	if (secondary >= 0) {
		const int ammo_before = Players[Player_num].secondary_ammo[secondary];
		if (Players[Player_num].secondary_weapon == secondary)
			Controls.fire_secondary_state = secondary != MEGA_INDEX || look.forward > 0.998;
		else
			Controls.select_weapon_count = secondary + 6;
		do_weapon_n_item_stuff();
		const int spent = (std::max) (0, ammo_before - Players[Player_num].secondary_ammo[secondary]);
		Flight.summary->flight_secondary_shots += spent;
		if (spent)
			fprintf(stderr, "ROUTE-FLIGHT secondary weapon=%d spent=%d room=%d target=%d signature=%d target_room=%d frame=%u\n",
			        secondary, spent, player.segnum, aim ? static_cast<int>(aim - Objects) : -1, aim ? aim->signature : -1,
			        aim ? aim->segnum : -1, summary.frame_count);
	}
#endif
	Flight.summary->flight_last_controls[0] = Controls.forward_thrust_time;
	Flight.summary->flight_last_controls[1] = Controls.sideways_thrust_time;
	Flight.summary->flight_last_controls[2] = Controls.vertical_thrust_time;
	Flight.summary->flight_last_controls[3] = Controls.heading_time;
	Flight.summary->flight_last_controls[4] = Controls.pitch_time;
	Flight.summary->flight_last_controls[5] = Controls.fire_primary_state;
}

} // namespace

namespace route_player_flight
{
bool configured()
{
	return Configured_player_flight;
}

bool start(route_confirmation_summary &summary, unsigned int time_limit_seconds)
{
	Flight = {};
#ifdef DXX_XL_RUNTIME
	Flight.timed_door_segment = -1;
	Flight.blastable_wall = -1;
#endif
	Flight.summary = &summary;
	Flight.time_limit_seconds = time_limit_seconds;
	summary.player_flight = 1;
	summary.flight_zero_thrust = Configured_zero_thrust;
	summary.flight_observe_combat = Configured_observe_combat;
	summary.flight_destination = Configured_flight_destination;
#ifdef DXX_XL_RUNTIME
	summary.flight_terminal_goal = xl_route_terminal_destination(summary.flight_destination);
#endif
	summary.flight_boost = Configured_flight_boost;
	summary.flight_boost_control = Configured_flight_boost_control;
	summary.flight_respawn_limit = Configured_flight_respawns;
	summary.flight_goal_segment = -1;
	summary.flight_goal_side = -1;
	summary.flight_goal_trigger = -1;
	summary.flight_reactor_object = -1;
	summary.flight_reactor_signature = -1;
	summary.flight_reactor_firing_segment = -1;
	summary.flight_blocked_segment = summary.flight_blocked_side = summary.flight_blocked_wall = -1;
	summary.flight_pending_prerequisite.source_segment = -1;
	summary.flight_countdown_at_start = reactor_countdown_is_active() ? Countdown_timer : 0;
	Flight.flight_pending_crossing = -1;
	summary.flight_from_segment = -1;
	summary.flight_side = -1;
	summary.flight_to_segment = -1;
	summary.flight_actor_object = -1;
	summary.flight_actor_signature = -1;

	if (Game_mode != GM_NORMAL || !ConsoleObject || ConsoleObject->type != OBJ_PLAYER ||
	    Player_is_dead || cheats.enabled || cheats.ghostphysics) {
		fail(ROUTE_CONFIRMATION_UNSUPPORTED, "player flight requires a living local player with ordinary physics");
		return 0;
	}
	Flight.flight_level = Current_level_num;
	summary.flight_actor_object = static_cast<int>(ConsoleObject - Objects);
	summary.flight_actor_signature = ConsoleObject->signature;
	capture_flight_player(*ConsoleObject);
	summary.start_segment = summary.actor_segment;
	std::copy_n(summary.actor_position, 3, summary.start_position);
	summary.start_key_flags = summary.flight_actor_flags & (KEY_BLUE | KEY_RED | KEY_GOLD);
	summary.flight_start_primary_weapon = summary.flight_primary_weapon;
	summary.flight_start_secondary_weapon = summary.flight_secondary_weapon;
	summary.flight_start_homing_ammo = summary.flight_homing_ammo;
	summary.flight_start_shields = summary.flight_actor_shields;
	summary.flight_start_energy = summary.flight_actor_energy;
	summary.flight_start_flags = summary.flight_actor_flags;
	summary.flight_start_lives = summary.flight_actor_lives;
	summary.flight_start_score = summary.flight_actor_score;
	summary.player_radius = summary.effective_radius = ConsoleObject->size;
	if (Configured_flight_destination != 0 || Configured_flight_boost) {
#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active() || (Configured_advice_observer && Configured_flight_destination != 0)) {
			Flight.stalled_portal_sides.assign(Num_segments, 0);
			return plan_flight_action(*ConsoleObject);
		}
#endif
		fail(ROUTE_CONFIRMATION_UNSUPPORTED, "the requested flight action needs an active XL level");
		return 0;
	}
	if (!choose_open_portal(*ConsoleObject)) {
		fail(ROUTE_CONFIRMATION_UNSUPPORTED, "no adjacent open portal with ship clearance from the initial pose");
		return 0;
	}
	return 1;
}

bool player_matches(const object *player)
{
	return flight_player_matches(player);
}

#ifdef DXX_XL_RUNTIME
bool awaiting_native_boss_countdown(const route_confirmation_summary &summary)
{
	return summary.flight_reactor_is_boss && summary.flight_reactor_lethal_damage_frame && !Control_center_destroyed;
}

bool continue_after_reactor_hit(object &player)
{
	auto &summary = *Flight.summary;
	const auto &damage = summary.flight_reactor_projectile_damage;
	if (summary.flight_zero_thrust || !Flight.flight_reactor_aim || summary.flight_reactor_is_boss || Control_center_destroyed ||
	    !damage.lethal_damage_frame || damage.lethal_damage_frame != summary.frame_count)
		return false;
	const int remaining = xl_level_objectives_remaining();
	if (!remaining)
		return false;

	if (summary.flight_prior_reactor_count < ROUTE_CONFIRMATION_MAX_PRIOR_REACTORS)
		summary.flight_prior_reactors[summary.flight_prior_reactor_count++] = { summary.flight_reactor_object, summary.flight_reactor_signature, remaining, damage };
	else
		++summary.flight_prior_reactors_omitted;
	// Attribution starts again for the next objective. A reactor hit cannot certify a later countdown.
	summary.flight_reactor_object = -1;
	summary.flight_reactor_lethal_damage_frame = 0;
	summary.flight_reactor_first_damage_frame = 0;
	summary.flight_reactor_damage_hits = 0;
	summary.flight_reactor_projectile_damage = {};
	summary.flight_reactor_final_shields = 0;
	summary.flight_pilot_shields_at_first_reactor_hit = 0;
	Flight.reactor_last_visible_frame = 0;
	Flight.reactor_last_visible_segment = -1;
	Flight.unplanned_replans_since_action = 0;
	plan_flight_action(player);
	return true;
}
#endif

void before_frame()
{
	Flight.flight_pending_crossing = -1;
#ifdef DXX_XL_RUNTIME
	Flight.pending_teleport_contact = false;
#endif
	if (Flight.summary->flight_destination != 0)
		input_demo_set_skip_level_intro(1);
	if (Configured_zero_thrust)
		return;
	if (Flight.awaiting_respawn) {
		player_death_runtime_state death = {};
		player_death_get_runtime_state(&death);
		if (death.active && death.exploded && !death.aborted && !Control_center_destroyed) {
			struct {
				event_type type;
				int keycode;
			} enter = { EVENT_KEY_COMMAND, KEY_ENTER };
			HandleDeathInput(reinterpret_cast<d_event *>(&enter));
		}
		return;
	}
	bool boosted = false;
#ifdef DXX_XL_RUNTIME
	boosted = xl_speed_boost_active(Flight.summary->flight_actor_object) > 0;
	if (awaiting_native_boss_countdown(*Flight.summary)) {
		if (Flight.summary->flight_prior_reactor_count && flight_player_matches(ConsoleObject) && !Player_is_dead)
			evade_incoming_fire(*ConsoleObject);
		return;
	}
	if (Flight.gate_active && (Flight.gate_pickup_frame || Flight.key_carrier_death_frame || Flight.summary->flight_pending_prerequisite.activation_frame))
		return;
#endif
	if (flight_player_matches(ConsoleObject) && !Player_is_dead && Current_level_num == Flight.flight_level &&
	    !Endlevel_sequence && !boosted && (!Flight.summary->flight_activation.frame || Flight.summary->flight_destination != 0 || Flight.summary->flight_release.frame))
		drive_player_flight(*ConsoleObject);
}

void after_frame()
{
	auto &summary = *Flight.summary;
#ifdef DXX_XL_RUNTIME
	const int spent = Flight.afterburner_charge_before - Players[Player_num].afterburner_charge;
	if (Flight.afterburner_charge_before && Current_level_num == Flight.flight_level && spent > 0) {
		summary.flight_afterburner_charge_spent += spent;
		++summary.flight_afterburner_frames;
	}
	Flight.afterburner_charge_before = 0;
#endif
	if (summary.flight_mission_completed_frame) {
		finish_player_flight();
		return;
	}
	const bool transitioned = Current_level_num != Flight.flight_level;
	if (Player_is_dead || Players[Player_num].shields < 0) {
		if (ConsoleObject && ConsoleObject->type == OBJ_PLAYER)
			capture_flight_player(*ConsoleObject);
		summary.flight_actor_controllable = false;
		if (!Flight.awaiting_respawn && summary.flight_death_count < ROUTE_CONFIRMATION_MAX_FLIGHT_DEATHS) {
			auto &death = summary.flight_deaths[summary.flight_death_count++];
			death.frame = summary.frame_count;
			death.segment = summary.actor_segment;
			death.lives = Players[Player_num].lives;
			death.key_flags = Players[Player_num].flags & (KEY_BLUE | KEY_RED | KEY_GOLD);
		}
		if (!transitioned && !Endlevel_sequence && !Control_center_destroyed && Players[Player_num].lives > 1 &&
		    summary.flight_death_count <= summary.flight_respawn_limit &&
		    summary.frame_count < ROUTE_CONFIRMATION_FIXED_HZ * Flight.time_limit_seconds) {
			Flight.awaiting_respawn = true;
			return;
		}
		fail(ROUTE_CONFIRMATION_FAILED, "player died during route flight");
		return;
	}
	if (Flight.awaiting_respawn) {
		auto &death = summary.flight_deaths[summary.flight_death_count - 1];
		if (transitioned || !flight_player_matches(ConsoleObject) || Players[Player_num].lives + 1 != death.lives) {
			fail(ROUTE_CONFIRMATION_FAILED, "death did not yield a same-level native respawn with one fewer life");
			return;
		}
		capture_flight_player(*ConsoleObject);
		death.respawn_frame = summary.frame_count;
		death.respawn_segment = summary.actor_segment;
		death.respawn_lives = summary.flight_actor_lives;
		death.respawn_key_flags = summary.flight_actor_flags & (KEY_BLUE | KEY_RED | KEY_GOLD);
		Flight.awaiting_respawn = false;
		Flight.unplanned_replans_since_action = 0;
#ifdef DXX_XL_RUNTIME
		Flight.timed_door_segment = -1;
		Flight.consecutive_door_misses = 0;
		Flight.portal_stalls_since_action = 0;
		Flight.portal_misses = 0;
		std::fill(Flight.stalled_portal_sides.begin(), Flight.stalled_portal_sides.end(), 0);
		if (!awaiting_native_boss_countdown(summary))
			plan_flight_action(*ConsoleObject);
#endif
		return;
	}
	if (!ConsoleObject || ConsoleObject->type != OBJ_PLAYER ||
	    (!transitioned && !flight_player_matches(ConsoleObject))) {
		fail(ROUTE_CONFIRMATION_FAILED, "player was lost during the portal flight");
		return;
	}
	capture_flight_player(*ConsoleObject);
#ifdef DXX_XL_RUNTIME
	if (!transitioned) {
		observe_timed_door_passability(summary.frame_count);
		auto &wall = summary.flight_blastable_wall;
		if (wall.player_hits && !wall.passable_frame && (WALL_IS_DOORWAY(&Segments[wall.segment], wall.side) & WID_FLY_FLAG))
			wall.passable_frame = summary.frame_count;
	}
#endif
	if (summary.status != ROUTE_CONFIRMATION_RUNNING)
		return;
	if (!transitioned && !summary.reactor_countdown_observed && reactor_countdown_is_active()) {
		summary.reactor_countdown_observed = 1;
		summary.reactor_destroyed_ticks = summary.elapsed_ticks;
		summary.reactor_countdown_ticks = Countdown_timer;
	}
	if (transitioned) {
		summary.transitioned_level = Current_level_num;
		summary.transitioned_key_flags = Players[Player_num].flags & (KEY_BLUE | KEY_RED | KEY_GOLD);
		if (summary.flight_destination != Current_level_num || !summary.flight_goal_crossing_frame ||
		    !summary.flight_actor_controllable) {
			fail(ROUTE_CONFIRMATION_FAILED, "native exit did not yield the requested controllable arrival from the selected side");
			return;
		}

		finish_player_flight();
		return;
	}
	const bool crossed = summary.flight_crossing_frame == summary.frame_count &&
	                     summary.actor_segment == summary.flight_to_segment;
	if (summary.flight_boost && !summary.flight_boost_control && summary.flight_release.frame && !Endlevel_sequence && summary.flight_actor_controllable) {
		if (summary.flight_release.frame == summary.frame_count) {
			Flight.target_pos = ConsoleObject->pos;
			Flight.flight_fire = Flight.flight_staging = 0;
		} else if (vm_vec_dist(&Flight.target_pos, &ConsoleObject->pos) > 0 &&
		           (summary.flight_last_controls[0] || summary.flight_last_controls[1] || summary.flight_last_controls[2])) {
			summary.flight_recovery_frame = summary.frame_count;
		}
	}
	if ((crossed && summary.flight_destination == 0 && !summary.flight_boost) ||
	    (crossed && summary.flight_boost_control && summary.flight_from_segment == summary.flight_goal_segment && !summary.flight_activation.frame) ||
	    summary.flight_recovery_frame) {

		finish_player_flight();
		return;
	}
	if (summary.frame_count >= ROUTE_CONFIRMATION_FIXED_HZ * Flight.time_limit_seconds) {
		const bool boost_activated = summary.flight_boost && summary.flight_activation.frame;
		if (summary.flight_entry_blocked && summary.flight_side >= 0 &&
		    summary.flight_contact_kind == HIT_WALL && summary.flight_contact_segment == summary.flight_from_segment &&
		    summary.flight_contact_side == summary.flight_side) {
			fail(ROUTE_CONFIRMATION_TIMEOUT, "native XL blocked-entry property prevented the planned crossing");
			return;
		}
		fail(boost_activated ? ROUTE_CONFIRMATION_PARTIAL : ROUTE_CONFIRMATION_TIMEOUT,
		     summary.flight_release.frame ? "boost released, but ordinary movement did not resume" : boost_activated ? "boost activated, but the native release was not observed"
		                                                                                                             : "player did not complete the planned action within the simulation budget");
	} else if (Endlevel_sequence) {
		if (summary.flight_destination == 0 || !summary.flight_goal_crossing_frame)
			fail(ROUTE_CONFIRMATION_FAILED, "unrequested native exit started during flight");
	} else if (summary.flight_boost && summary.flight_activation.frame) {
		if (summary.flight_boost_control)
			fail(ROUTE_CONFIRMATION_FAILED, "boost activated during the untriggered-face control");
#ifdef DXX_XL_RUNTIME
	} else if (awaiting_native_boss_countdown(summary)) {
		const unsigned int death_roll_frames = (f2i(BOSS_DEATH_DURATION) + 1) * ROUTE_CONFIRMATION_FIXED_HZ;
		if (summary.frame_count - summary.flight_reactor_lethal_damage_frame > death_roll_frames)
			fail(ROUTE_CONFIRMATION_TIMEOUT, "the attributed boss death did not start the native countdown");
	} else if (Flight.timed_door_segment >= 0 && Flight.timed_door_receipt.effect_frame &&
	           !(WALL_IS_DOORWAY(&Segments[Flight.timed_door_segment], Flight.timed_door_side) & WID_FLY_FLAG)) {
		if (!summary.flight_timed_door_crossing_frame) {
			summary.flight_timed_door_from = Flight.timed_door_segment;
			summary.flight_timed_door_side = Flight.timed_door_side;
		}
		if (Flight.last_missed_door_segment != Flight.timed_door_segment || Flight.last_missed_door_side != Flight.timed_door_side)
			Flight.consecutive_door_misses = 0;
		Flight.last_missed_door_segment = Flight.timed_door_segment;
		Flight.last_missed_door_side = Flight.timed_door_side;
		Flight.timed_door_segment = -1;
		++summary.flight_timed_door_misses;
		if (++Flight.consecutive_door_misses >= 2)
			fail(ROUTE_CONFIRMATION_PARTIAL, "the paired door closed before the player crossed it");
		else
			plan_flight_action(*ConsoleObject);
	} else if (summary.flight_timed_door_crossing_frame == summary.frame_count) {
		plan_flight_action(*ConsoleObject);
	} else if (summary.flight_teleport_frame == summary.frame_count) {
		Flight.unplanned_replans_since_action = 0;
		plan_flight_action(*ConsoleObject);
	} else if (update_flight_gate(*ConsoleObject)) {
		return;
	} else if (!crossed && Flight.gate_active && summary.flight_crossing_frame == summary.frame_count && Flight.timed_door_segment >= 0) {
		if (!repath_flight_gate(*ConsoleObject))
			plan_flight_action(*ConsoleObject);
	} else if (crossed && Flight.gate_active) {
		if (divert_for_shields_during_prerequisite(*ConsoleObject))
			return;
		if (!Configured_zero_thrust && !Control_center_destroyed && Players[Player_num].shields < i2f(15) &&
		    Flight.gate.kind == xl_route_gate_kind::shoot && Flight.gate_path_index + 8 < Flight.gate_path_sides.size() &&
		    summary.frame_count >= Flight.last_threat_repath_frame + 4 * ROUTE_CONFIRMATION_FIXED_HZ) {
			Flight.last_threat_repath_frame = summary.frame_count;
			if (repath_flight_gate(*ConsoleObject))
				return;
		}
		if (!advance_flight_gate(*ConsoleObject) && summary.status == ROUTE_CONFIRMATION_RUNNING)
			fail(ROUTE_CONFIRMATION_FAILED, "the route to the selected prerequisite lost its physical approach");
	} else if (summary.flight_reactor_object >= 0 && !summary.flight_reactor_destroyed_frame && Control_center_destroyed) {
		if (!summary.flight_reactor_projectile_damage.lethal_damage_frame) {
			fail(ROUTE_CONFIRMATION_FAILED, "countdown started without a lethal hit from a projectile launched in this flight");
			return;
		}
		summary.flight_reactor_destroyed_frame = summary.frame_count;
		Flight.unplanned_replans_since_action = 0;
		Flight.portal_stalls_since_action = 0;
		Flight.portal_misses = 0;
		std::fill(Flight.stalled_portal_sides.begin(), Flight.stalled_portal_sides.end(), 0);
		plan_flight_action(*ConsoleObject);
	} else if (continue_after_reactor_hit(*ConsoleObject)) {
		return;
	} else if (summary.flight_zero_thrust && summary.flight_destination != 0) {
		// Continue observing native contacts even if stored velocity left the planned route.
	} else if (summary.flight_destination != 0 && xl_speed_boost_active(summary.flight_actor_object) > 0) {
		// The XL motion owner supplies thrust until it releases the pilot
	} else if (summary.flight_destination != 0 && summary.flight_release.frame == summary.frame_count) {
		plan_flight_action(*ConsoleObject);
	} else if (!crossed && (resupply_under_boss_fire(*ConsoleObject) || replan_lost_boss_firing_line(*ConsoleObject) ||
	                        replan_after_stalled_portal(*ConsoleObject))) {
		return;
	} else if (crossed && (summary.flight_boost || summary.flight_destination != 0)) {
		if (summary.flight_from_segment == summary.flight_goal_segment && summary.flight_side == summary.flight_goal_side) {
			fail(ROUTE_CONFIRMATION_FAILED, "crossed the selected trigger side without its expected runtime effect");
		} else {
			plan_flight_action(*ConsoleObject);
		}
	} else if (summary.flight_destination != 0 && summary.actor_segment != summary.flight_from_segment &&
	           !summary.flight_zero_thrust && Flight.unplanned_replans_since_action < 8) {
		if (!summary.flight_first_unplanned_crossing_frame)
			summary.flight_first_unplanned_crossing_frame = summary.frame_count;
		++summary.flight_unplanned_replans;
		++Flight.unplanned_replans_since_action;
		const auto &crossing = summary.flight_last_crossing;
		const bool wrong_side = crossing.frame == summary.frame_count && crossing.from == summary.flight_from_segment && crossing.side != summary.flight_side;
		if (summary.flight_side >= 0 && (wrong_side || (!Flight.gate_active && reactor_countdown_is_active()))) {
			if (Flight.missed_portal_segment != summary.flight_from_segment || Flight.missed_portal_side != summary.flight_side) {
				Flight.missed_portal_segment = summary.flight_from_segment;
				Flight.missed_portal_side = summary.flight_side;
				Flight.portal_misses = 0;
			}
			if (++Flight.portal_misses == 3) {
				if (!exclude_stalled_portal(-1, summary.actor_segment))
					return;
				Flight.unplanned_replans_since_action = 0;
			}
		}
		if (Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::pickup &&
		    summary.flight_from_segment == Flight.gate_approach_segment && summary.flight_side < 0) {
			++Flight.pickup_approach_departures;
			if (Flight.pickup_approach_departures >= 3 &&
			    summary.flight_pending_prerequisite.pickup_powerup == POW_SHIELD_BOOST && Flight.gate.trigger < 0) {
				Flight.deferred_shields.emplace_back(Flight.gate.source_object, Flight.gate.source_signature);
				summary.flight_deferred_shield_frame = summary.frame_count;
				summary.flight_deferred_shield_segment = Flight.gate.source_segment;
				summary.flight_deferred_shield_object = Flight.gate.source_object;
				summary.flight_deferred_shield_signature = Flight.gate.source_signature;
				Flight.unplanned_replans_since_action = 0;
				plan_flight_action(*ConsoleObject);
				return;
			}
		}
		if (!repath_flight_gate(*ConsoleObject))
			plan_flight_action(*ConsoleObject);
#endif
	} else if (summary.actor_segment != summary.flight_from_segment) {
		fail(ROUTE_CONFIRMATION_FAILED, "player left the source segment without the requested crossing");
	}
	return;
}
} // namespace route_player_flight

extern "C" int route_confirmation_configure_advice_observer(int enabled)
{
#if !defined(DXX_GUIDEBOT_ROUTE_PLANNER) || !defined(DXX_XL_RUNTIME)
	if (enabled)
		return 0;
#endif
	Configured_advice_observer = enabled;
	return 1;
}

extern "C" int route_confirmation_configure_player_flight(int enabled, int zero_thrust,
                                                          const char *destination, const char *difficulty, int boost, int boost_control, const char *respawns, int observe_combat)
{
	if (!enabled && (zero_thrust || destination || difficulty || boost || boost_control || respawns || observe_combat))
		return 0;
	if ((destination && boost) || (boost_control && (!boost || zero_thrust)))
		return 0;
	char *end = nullptr;
	const long level = destination ? strtol(destination, &end, 10) : 0;
	if (destination && (end == destination || *end || !level || level < -127 || level > 32767))
		return 0;
	const long skill = difficulty ? strtol(difficulty, &end, 10) : 2;
	if (difficulty && (end == difficulty || *end || skill < 0 || skill >= NDL))
		return 0;
	const long restarts = respawns ? strtol(respawns, &end, 10) : 0;
	if (respawns && (!destination || zero_thrust || end == respawns || *end ||
	                 restarts < 0 || restarts >= ROUTE_CONFIRMATION_MAX_FLIGHT_DEATHS))
		return 0;
	Configured_player_flight = enabled;
	Configured_zero_thrust = zero_thrust;
	Configured_observe_combat = observe_combat;
	Configured_flight_destination = static_cast<int>(level);
	Configured_flight_difficulty = static_cast<int>(skill);
	Configured_flight_boost = boost;
	Configured_flight_boost_control = boost_control;
	Configured_flight_respawns = static_cast<int>(restarts);
	return 1;
}

extern "C" int route_confirmation_player_flight_difficulty(void)
{
	return Configured_flight_difficulty;
}

extern "C" int route_confirmation_native_mission_end(int destination)
{
#ifdef DXX_XL_RUNTIME
	if (!Flight.summary || !Flight.summary->player_flight || Flight.summary->flight_destination == 0 ||
	    Flight.summary->status != ROUTE_CONFIRMATION_RUNNING)
		return 0;
	auto &summary = *Flight.summary;
	if (!summary.flight_goal_crossing_frame && Flight.pending_exit_contact &&
	    xl_wall_trigger_generation() != Flight.exit_generation_at_contact)
		summary.flight_goal_crossing_frame = summary.flight_last_crossing.frame;
	if (!summary.flight_terminal_goal || summary.flight_destination != destination || !summary.flight_goal_crossing_frame ||
	    summary.flight_zero_thrust || Current_level_num != Flight.flight_level || !flight_player_matches(ConsoleObject) ||
	    Player_is_dead || Players[Player_num].shields < 0) {
		fail(ROUTE_CONFIRMATION_FAILED, "native mission ending lacked a live player contact at the requested exit");
		return 1;
	}
	capture_flight_player(*ConsoleObject);
	summary.flight_mission_completed_frame = summary.frame_count + 1;
	return 1;
#else
	(void) destination;
	return 0;
#endif
}

extern "C" int route_confirmation_secret_return_pending(void)
{
#ifdef DXX_XL_RUNTIME
	return Flight.summary && Flight.summary->status == ROUTE_CONFIRMATION_RUNNING &&
	       Flight.flight_level < 0 && Flight.pending_exit_contact;
#else
	return 0;
#endif
}

extern "C" void route_confirmation_note_player_crossing(const object *player, int from, int side, int to, int after_trigger)
{
	if (!Flight.summary)
		return;
	auto &summary = *Flight.summary;
	if (summary.status != ROUTE_CONFIRMATION_RUNNING || !summary.player_flight)
		return;
	auto &event = summary.flight_last_crossing;
	if (after_trigger) {
#ifdef DXX_XL_RUNTIME
		if (event.frame == summary.frame_count + 1 && event.from == from && event.side == side && event.to == to) {
			if (Flight.pending_exit_contact && xl_wall_trigger_generation() != Flight.exit_generation_at_contact)
				summary.flight_goal_crossing_frame = event.frame;
			if (Current_level_num != Flight.flight_level || !flight_player_matches(player))
				return;
			xl_trigger_state trigger = {};
			if (event.trigger >= 0 && xl_wall_trigger_state(event.trigger, &trigger) &&
			    trigger.object == summary.flight_actor_object && trigger.signature == summary.flight_actor_signature && !trigger.shot)
				event.trigger_operated_after = trigger.operated;
			event.boost_after = xl_speed_boost_active(summary.flight_actor_object);
			event.boost_speed = xl_speed_boost_last_speed();
			if (Flight.flight_pending_boost && event.boost_after > 0 && event.boost_before <= 0 && !summary.flight_activation.frame)
				summary.flight_activation = event;
			if (Flight.flight_pending_release && event.boost_before > 0 && event.boost_after <= 0)
				summary.flight_release = event;
			if (Flight.flight_pending_crossing >= 0)
				summary.flight_crossings[Flight.flight_pending_crossing] = event;
		}
#endif
		return;
	}
	if (Current_level_num != Flight.flight_level || !flight_player_matches(player))
		return;
	const bool matches_step = from == summary.flight_from_segment && side == summary.flight_side && to == summary.flight_to_segment;
	if (matches_step) {
#ifdef DXX_XL_RUNTIME
		if (summary.flight_contact_frame == summary.frame_count + 1 && summary.flight_contact_kind == HIT_WALL &&
		    summary.flight_contact_segment == to)
			Flight.wall_contact_crossing = { from, side, to, summary.frame_count + 1 };
#endif
		summary.flight_crossing_frame = summary.frame_count + 1;
		if (summary.flight_advice_count && !summary.flight_advice_omitted) {
			auto &advice = summary.flight_advice[summary.flight_advice_count - 1];
			if (advice.executor_agrees && !advice.crossing_frame) {
				advice.crossing_frame = summary.flight_crossing_frame;
				advice.crossing_from = from;
				advice.crossing_side = side;
				advice.crossing_to = to;
			}
		}
		auto &wall = summary.flight_blastable_wall;
		if (wall.player_hits && wall.segment == from && wall.side == side)
			wall.crossing_frame = summary.frame_count + 1;
	}
	Flight.flight_pending_crossing = -1;
#ifdef DXX_XL_RUNTIME
	const bool matches_goal = from == summary.flight_goal_segment && side == summary.flight_goal_side;
	if (Flight.gate_active && Flight.gate.kind == xl_route_gate_kind::contact &&
	    from == Flight.gate.source_segment && side == Flight.gate.source_side)
		Flight.gate_contact_frame = summary.frame_count + 1;
	if (from == Flight.timed_door_segment && side == Flight.timed_door_side) {
		observe_timed_door_passability(summary.frame_count + 1);
		if (Flight.timed_door_prerequisite_index >= 0) {
			auto &receipt = summary.flight_prerequisites[Flight.timed_door_prerequisite_index];
			receipt.crossing_frame = summary.frame_count + 1;
			receipt.crossing_destination = to;
		}
		summary.flight_timed_door_from = from;
		summary.flight_timed_door_side = side;
		summary.flight_timed_door_crossing_frame = summary.frame_count + 1;
		Flight.consecutive_door_misses = 0;
		Flight.timed_door_segment = -1;
	}
	const auto action = xl_route_action_at(from, side);
	Flight.pending_exit_contact = matches_goal && flight_exit_matches(action, summary.flight_destination);
	Flight.pending_teleport_contact = action.kind == xl_route_action_kind::teleport && from == Flight.planned_teleport.segment &&
	                                  side == Flight.planned_teleport.side && action.trigger == Flight.planned_teleport.action.trigger;
	if (Flight.pending_exit_contact)
		Flight.exit_generation_at_contact = xl_wall_trigger_generation();
	Flight.flight_pending_boost = action.kind == xl_route_action_kind::boost &&
	                              (matches_goal || summary.flight_boost_control || summary.flight_destination != 0);
	Flight.flight_pending_release = action.kind == xl_route_action_kind::release;
#endif
	event = { from, side, to, summary.frame_count + 1, -1, 0, 0, 0, 0, -1, -1, 0, 0 };
#ifdef DXX_XL_RUNTIME
	event.trigger = action.trigger;
	xl_trigger_state trigger = {};
	if (event.trigger >= 0 && xl_wall_trigger_state(event.trigger, &trigger))
		event.trigger_operated_before = trigger.operated;
	event.boost_before = xl_speed_boost_active(summary.flight_actor_object);
	event.action_value = action.value;
	if (action.kind == xl_route_action_kind::boost || action.kind == xl_route_action_kind::teleport) {
		event.target_segment = action.destination;
		event.target_side = action.target_side;
	}
#endif
	if (summary.flight_crossing_count < ROUTE_CONFIRMATION_MAX_FLIGHT_CROSSINGS) {
		Flight.flight_pending_crossing = summary.flight_crossing_count++;
		summary.flight_crossings[Flight.flight_pending_crossing] = event;
	} else {
		++summary.flight_crossings_omitted;
	}
}

#ifdef DXX_XL_RUNTIME
extern "C" void route_confirmation_note_player_teleport(const object *player, int trigger, int segment, int side)
{
	if (!Flight.pending_teleport_contact || !flight_player_matches(player) || Current_level_num != Flight.flight_level)
		return;
	auto &summary = *Flight.summary;
	auto &event = summary.flight_last_crossing;
	const auto &plan = Flight.planned_teleport;
	if (summary.status != ROUTE_CONFIRMATION_RUNNING || event.frame != summary.frame_count + 1 ||
	    event.from != plan.segment || event.side != plan.side || event.trigger != trigger || player->segnum != segment ||
	    std::none_of(plan.action.landings.begin(), plan.action.landings.end(), [&](const auto &landing) {
		    return landing.segment == segment && landing.side == side;
	    }))
		return;

	Flight.pending_teleport_contact = false;
	Flight.transport_reached_countdown_component |= plan.toward_countdown;
	event.trigger_operated_after = 1;
	event.target_segment = segment;
	event.target_side = side;
	++summary.flight_teleport_count;
	summary.flight_teleport_frame = event.frame;
	summary.flight_teleport_from_segment = event.from;
	summary.flight_teleport_from_side = event.side;
	summary.flight_teleport_trigger = trigger;
	summary.flight_teleport_arrival_segment = segment;
	summary.flight_teleport_arrival_side = side;
}
#endif

extern "C" void route_confirmation_note_player_collision(const object *player, int fate, int segment, int side, int objnum)
{
	if (!Flight.summary)
		return;
	auto &summary = *Flight.summary;
	if (summary.status != ROUTE_CONFIRMATION_RUNNING || !summary.player_flight ||
	    Current_level_num != Flight.flight_level || !flight_player_matches(player))
		return;
	summary.flight_contact_frame = summary.frame_count + 1;
	summary.flight_contact_kind = fate;
	summary.flight_contact_segment = fate == HIT_WALL ? segment : -1;
	summary.flight_contact_side = fate == HIT_WALL ? side : -1;
	summary.flight_contact_object = fate == HIT_OBJECT && valid_object(objnum) ? objnum : -1;
	summary.flight_contact_signature = summary.flight_contact_object >= 0 ? Objects[objnum].signature : -1;
	summary.flight_contact_object_type = summary.flight_contact_object >= 0 ? Objects[objnum].type : -1;
}

extern "C" void route_confirmation_note_player_damage(const object *player, const object *source, int before, int after)
{
	if (!Flight.summary || Flight.summary->status != ROUTE_CONFIRMATION_RUNNING || before <= after ||
	    Current_level_num != Flight.flight_level || !flight_player_matches(player))
		return;
	auto &summary = *Flight.summary;
	const route_confirmation_player_damage event = {
		summary.frame_count + 1, player->segnum, before, after,
		source ? static_cast<int>(source - Objects) : -1, source ? source->signature : -1,
		source ? source->type : -1, source ? source->id : -1, source ? source->segnum : -1
	};
	if (!summary.flight_player_damage_hits++)
		summary.flight_first_player_damage = event;
	summary.flight_last_player_damage = event;
}

extern "C" void route_confirmation_note_player_pickup(const object *player, const object *pickup, int shields_before, int energy_before,
                                                      int flags_before, int ammo_before, int primary_flags_before)
{
#ifdef DXX_XL_RUNTIME
	if (!Flight.summary || !Flight.gate_active || Flight.gate.kind != xl_route_gate_kind::pickup ||
	    Flight.summary->status != ROUTE_CONFIRMATION_RUNNING || Current_level_num != Flight.flight_level ||
	    !flight_player_matches(player) || pickup - Objects != Flight.gate.source_object ||
	    pickup->signature != Flight.gate.source_signature)
		return;
	const auto &pilot = Players[Player_num];
	auto &receipt = Flight.summary->flight_pending_prerequisite;
	const int key_flag = receipt.acquired_key_flag;
	const int new_flags = pilot.flags & ~flags_before;
	const bool guided = pickup->id == POW_GUIDED_MISSILE_1 || pickup->id == POW_GUIDED_MISSILE_4;
	const bool ammunition = guided || pickup->id == POW_HOMING_AMMO_1 || pickup->id == POW_HOMING_AMMO_4 || pickup->id == POW_SMARTBOMB_WEAPON;
	const int ammo_index = guided ? GUIDED_INDEX : pickup->id == POW_SMARTBOMB_WEAPON ? SMART_INDEX
	                                                                                  : HOMING_INDEX;
	const bool gained_ammo = ammunition && pilot.secondary_ammo[ammo_index] > ammo_before;
	const bool gained_energy = pickup->id == POW_ENERGY && pilot.energy > energy_before;
	const bool gained_cloak = pickup->id == POW_CLOAK && (new_flags & PLAYER_FLAGS_CLOAKED);
	const bool gained_plasma = pickup->id == POW_PLASMA_WEAPON &&
	                           ((pilot.primary_weapon_flags & ~primary_flags_before) & (1 << PLASMA_INDEX));
	const bool pickup_completed = key_flag ? (new_flags & key_flag) != 0
	                                       : Flight.gate.trigger >= 0 || gained_ammo || gained_energy || gained_cloak || gained_plasma ||
	                                             (pickup->id == POW_SHIELD_BOOST && pilot.shields > shields_before);
	if (pickup_completed) {
		Flight.gate_pickup_frame = Flight.summary->frame_count + 1;
		receipt.pickup_flags_before = flags_before;
		receipt.pickup_flags_after = pilot.flags;
		receipt.pickup_shields_before = shields_before;
		receipt.pickup_shields_after = pilot.shields;
		if (gained_ammo) {
			receipt.pickup_ammo_index = ammo_index;
			receipt.pickup_ammo_before = ammo_before;
			receipt.pickup_ammo_after = pilot.secondary_ammo[ammo_index];
		}
		if (gained_energy) {
			receipt.pickup_energy_before = energy_before;
			receipt.pickup_energy_after = pilot.energy;
		}
		if (gained_plasma) {
			receipt.pickup_primary_flags_before = primary_flags_before;
			receipt.pickup_primary_flags_after = pilot.primary_weapon_flags;
		}
		const auto &carrier = Flight.carried_key;
		if (key_flag && carrier.drop_frame && carrier.key_object == pickup - Objects && carrier.key_signature == pickup->signature)
			receipt.carried_key = carrier;
	}
#else
	(void) player;
	(void) pickup;
	(void) shields_before;
	(void) energy_before;
	(void) flags_before;
	(void) ammo_before;
	(void) primary_flags_before;
#endif
}

extern "C" void route_confirmation_note_robot_damage(const object *robot, int killer_object, const object *projectile, int shields_before)
{
#ifdef DXX_XL_RUNTIME
	auto &carrier = Flight.carried_key;
	if (!Flight.summary || Flight.summary->status != ROUTE_CONFIRMATION_RUNNING || Current_level_num != Flight.flight_level ||
	    !valid_object(killer_object) || !flight_player_matches(&Objects[killer_object]) || robot->shields >= shields_before)
		return;
	if (Flight.summary->flight_observe_combat) {
		if (auto *launch = flight_launch_for(projectile)) {
			auto &combat = Flight.summary->flight_combat;
			if (!launch->damaged_robot) {
				launch->damaged_robot = true;
				++combat.projectiles_damaging_robots;
			}
			if (!combat.first_hit_frame)
				combat.first_hit_frame = Flight.summary->frame_count + 1;
			combat.robot_damage_fixed += (std::max) (0, shields_before) - (std::max) (0, static_cast<int>(robot->shields));
			if (shields_before >= 0 && robot->shields < 0)
				++combat.robot_kills;
		}
	}
	if (Flight.summary->flight_reactor_is_boss)
		route_confirmation_note_reactor_damage(&Objects[killer_object], robot, projectile, shields_before);
	if (!carrier.powerup || robot - Objects != carrier.robot_object || robot->signature != carrier.robot_signature)
		return;
	if (carrier.player_hits++ == 0)
		carrier.first_shields = shields_before;
	carrier.last_shields = robot->shields;
	if (robot->shields < 0) {
		carrier.death_frame = Flight.summary->frame_count + 1;
		carrier.robot_segment = robot->segnum;
	}
#else
	(void) robot;
	(void) killer_object;
	(void) projectile;
	(void) shields_before;
#endif
}

extern "C" void route_confirmation_note_key_drop(const object *robot, const object *pickup)
{
#ifdef DXX_XL_RUNTIME
	auto &carrier = Flight.carried_key;
	if (!Flight.summary || Flight.summary->status != ROUTE_CONFIRMATION_RUNNING || Current_level_num != Flight.flight_level ||
	    robot->type != OBJ_ROBOT || robot - Objects != carrier.robot_object || robot->signature != carrier.robot_signature ||
	    pickup->type != OBJ_POWERUP || pickup->id != carrier.powerup || !carrier.powerup)
		return;
	carrier.key_object = static_cast<int>(pickup - Objects);
	carrier.key_signature = pickup->signature;
	carrier.key_segment = pickup->segnum;
	carrier.drop_frame = Flight.summary->frame_count + 1;
#else
	(void) robot;
	(void) pickup;
#endif
}

extern "C" void route_confirmation_note_player_wall_shot(const object *weapon, int segment, int side, int blew_up,
                                                         const vms_vector *impact)
{
#ifdef DXX_XL_RUNTIME
	if (!Flight.summary || Flight.summary->status != ROUTE_CONFIRMATION_RUNNING ||
	    Current_level_num != Flight.flight_level || weapon->ctype.laser_info.parent_type != OBJ_PLAYER ||
	    weapon->ctype.laser_info.parent_num != Flight.summary->flight_actor_object ||
	    weapon->ctype.laser_info.parent_signature != Flight.summary->flight_actor_signature)
		return;
	const bool selected_face = segment == Flight.gate.source_segment && side == Flight.gate.source_side;
	const bool during_approach = !Flight.gate_aim;
	// Transit fire can operate the selected panel before the pilot reaches its firing position
	if (during_approach && !(Flight.gate_active && selected_face && blew_up &&
	                         Flight.gate.kind == xl_route_gate_kind::shoot && !Flight.guided_route.point_count))
		return;
	auto &summary = *Flight.summary;
	++summary.flight_wall_shot_contacts;
	bool operating_contact = blew_up;
	if (selected_face) {
		++summary.flight_selected_wall_shot_contacts;
		const auto overlay = Segments[segment].sides[side].tmap_num2;
		if (Flight.gate.kind == xl_route_gate_kind::shoot && !blew_up && impact && (overlay & 0x3fff)) {
			auto point = *impact;
			fix u, v;
			find_hitpoint_uv(&u, &v, nullptr, &point, &Segments[segment], side, 0);
			if (xl_texture_pixel_transparency(overlay & 0x3fff, (overlay >> 14) & 3, u, v))
				++summary.flight_transparent_switch_contacts;
			else
				++summary.flight_opaque_switch_contacts;
		}
		auto &receipt = summary.flight_pending_prerequisite;
		const int wall = Segments[segment].sides[side].wall_num;
		const bool door_shot = Flight.gate.kind == xl_route_gate_kind::open_door && wall >= 0 && wall < Num_walls &&
		                       Walls[wall].state == WALL_DOOR_CLOSED && !(Walls[wall].flags & WALL_DOOR_LOCKED);
		operating_contact |= door_shot;
		const bool selected_projectile = !Flight.guided_route.point_count ||
		                                 (weapon->id == GUIDEDMISS_ID && weapon->signature == Flight.guided_projectile);
		if (operating_contact && !receipt.shot_frame && impact && selected_projectile) {
			receipt.shot_frame = summary.frame_count + 1;
			receipt.shot_weapon = weapon->id;
			receipt.shot_during_approach = during_approach;
			if (!during_approach) {
				receipt.shot_aim[0] = Flight.gate_shot_target.x;
				receipt.shot_aim[1] = Flight.gate_shot_target.y;
				receipt.shot_aim[2] = Flight.gate_shot_target.z;
			}
			receipt.shot_impact[0] = impact->x;
			receipt.shot_impact[1] = impact->y;
			receipt.shot_impact[2] = impact->z;
		}
	}
	summary.flight_last_shot_segment = segment;
	summary.flight_last_shot_side = side;
	summary.flight_last_shot_weapon = weapon->id;
	summary.flight_last_shot_operable = operating_contact;
#else
	(void) weapon;
	(void) segment;
	(void) side;
	(void) blew_up;
	(void) impact;
#endif
}

extern "C" void route_confirmation_note_weapon_created(const object *weapon, const object *immediate_parent)
{
	if (!Flight.summary || Flight.summary->status != ROUTE_CONFIRMATION_RUNNING || Flight.summary->flight_zero_thrust ||
	    Current_level_num != Flight.flight_level || weapon->type != OBJ_WEAPON ||
	    weapon->ctype.laser_info.parent_type != OBJ_PLAYER ||
	    weapon->ctype.laser_info.parent_num != Flight.summary->flight_actor_object ||
	    weapon->ctype.laser_info.parent_signature != Flight.summary->flight_actor_signature)
		return;
	const auto *parent_launch = flight_launch_for(immediate_parent);
	const auto launch_frame = flight_player_matches(immediate_parent) ? Flight.summary->frame_count + 1 : parent_launch ? parent_launch->frame
	                                                                                                                    : 0;
	if (!launch_frame)
		return;
	const auto slot = static_cast<size_t>(weapon - Objects);
	if (slot >= Flight.weapon_launches.size())
		Flight.weapon_launches.resize(slot + 1);
	Flight.weapon_launches[slot] = { weapon->signature, launch_frame, false };
	if (Flight.summary->flight_observe_combat)
		++Flight.summary->flight_combat.launches;
}

extern "C" void route_confirmation_note_reactor_damage(const object *player, const object *reactor, const object *projectile, int shields_before)
{
	if (!Flight.summary || Flight.summary->status != ROUTE_CONFIRMATION_RUNNING ||
	    Current_level_num != Flight.flight_level || !flight_player_matches(player) ||
	    reactor->shields >= shields_before)
		return;
	auto &summary = *Flight.summary;
	if (reactor - Objects != summary.flight_reactor_object || reactor->signature != summary.flight_reactor_signature)
		return;
	if (!summary.flight_reactor_damage_hits) {
		summary.flight_reactor_first_damage_frame = summary.frame_count + 1;
		summary.flight_pilot_shields_at_first_reactor_hit = Players[Player_num].shields;
	}
	++summary.flight_reactor_damage_hits;
	summary.flight_reactor_final_shields = reactor->shields;
	if (!summary.flight_reactor_lethal_damage_frame && reactor->shields < 0)
		summary.flight_reactor_lethal_damage_frame = summary.frame_count + 1;
	const auto *launch = flight_launch_for(projectile);
	if (!launch)
		return;
	auto &damage = summary.flight_reactor_projectile_damage;
	const auto impact_frame = summary.frame_count + 1;
	damage.last_damage_frame = impact_frame;
	if (!damage.damage_hits++) {
		damage.first_damage_frame = impact_frame;
		damage.launch_frame = launch->frame;
		damage.projectile_object = static_cast<int>(projectile - Objects);
		damage.projectile_signature = projectile->signature;
		damage.weapon_id = projectile->id;
	}
	auto &largest = damage.largest_impact;
	if (static_cast<int64_t>(shields_before) - reactor->shields >
	    static_cast<int64_t>(largest.shields_before) - largest.shields_after)
		largest = { impact_frame, launch->frame, static_cast<int>(projectile - Objects), projectile->signature,
			        projectile->id, shields_before, reactor->shields };
	if (!damage.lethal_damage_frame && reactor->shields < 0)
		damage.lethal_damage_frame = impact_frame;
}

extern "C" void route_confirmation_note_blastable_wall_damage(const object *weapon, int segment, int side, int wall, int before, int after)
{
#ifdef DXX_XL_RUNTIME
	if (!Flight.summary || Flight.summary->status != ROUTE_CONFIRMATION_RUNNING || wall != Flight.blastable_wall ||
	    segment != Flight.summary->flight_from_segment || side != Flight.summary->flight_side ||
	    Current_level_num != Flight.flight_level || weapon->ctype.laser_info.parent_type != OBJ_PLAYER ||
	    weapon->ctype.laser_info.parent_num != Flight.summary->flight_actor_object ||
	    weapon->ctype.laser_info.parent_signature != Flight.summary->flight_actor_signature)
		return;
	auto &summary = *Flight.summary;
	auto &receipt = summary.flight_blastable_wall;
	if (!receipt.player_hits || receipt.wall != wall)
		receipt = { wall, segment, side, before, after, summary.frame_count + 1, 0, 0, 0 };
	++receipt.player_hits;
	receipt.hitpoints_after = after;
#else
	(void) weapon;
	(void) segment;
	(void) side;
	(void) wall;
	(void) before;
	(void) after;
#endif
}

#else

extern "C" int route_confirmation_configure_advice_observer(int enabled)
{
	return !enabled;
}

extern "C" int route_confirmation_configure_player_flight(int enabled, int zero_thrust,
                                                          const char *destination, const char *difficulty, int boost, int boost_control, const char *respawns, int observe_combat)
{
	return !enabled && !zero_thrust && !destination && !difficulty && !boost && !boost_control && !respawns && !observe_combat;
}
extern "C" int route_confirmation_player_flight_difficulty(void)
{
	return 2;
}
#endif
