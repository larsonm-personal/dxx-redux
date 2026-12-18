#include "guided_missile_route.h"

#include <algorithm>
#include <vector>
#include <cstring>

#ifdef DXX_XL_RUNTIME
#include "resource_validation.h"
#endif

extern "C" {
#include "inferno.h"
#include "fvi.h"
#include "collide.h"
#include "route_collision.h"
#include "gameseg.h"
#include "object.h"
#include "player.h"
#include "segment.h"
#include "wall.h"
#include "weapon.h"
#include "laser.h"
#include "secretarea.h"
}

namespace
{
struct route_point {
	int segment;
	vms_vector position;
};
struct route_edge {
	int from, to;
	bool direct;
	vms_vector via;
	bool interior_bridge = false;
	vms_vector approach{}, depart{};
};
struct door_faces {
	int wall = -1, reverse = -1;
};
int pass_door_face(void *user, int room, int side)
{
	const auto &faces = *static_cast<const door_faces *>(user);
	const int wall = Segments[room].sides[side].wall_num;
	return wall >= 0 && (wall == faces.wall || wall == faces.reverse);
}
struct work_budget {
	int (*consume)(void *);
	void *user;
	bool exhausted = false;
	door_faces door;
	bool check_objects = false;
};
void set_projectile_query(fvi_query &query, work_budget &budget)
{
	query.flags = FQ_TRANSPOINT;
	if (budget.check_objects) {
		query.flags |= FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS;
		query.thisobjnum = Players[Player_num].objnum;
	}
	if (budget.door.wall >= 0) {
		query.flags |= FQ_PASSABLE_WALL_CALLBACK;
		query.wall_is_passable = pass_door_face;
		query.wall_is_passable_user = &budget.door;
	}
}

bool spend(work_budget &budget)
{
	if (budget.exhausted) return false;
	if (budget.consume && !budget.consume(budget.user)) budget.exhausted = true;
	return !budget.exhausted;
}

bool clear_leg(work_budget &budget, int segment, vms_vector from, vms_vector to, fix radius)
{
	fvi_query query = {};
	fvi_info hit = {};
	query.p0 = &from;
	query.p1 = &to;
	query.startseg = segment;
	query.thisobjnum = -1;
	query.rad = radius;
	set_projectile_query(query, budget);
	if (!spend(budget) || find_vector_intersection(&query, &hit) != HIT_NONE) return false;
	const vms_vector start = from;
	const int chunks = vm_vec_dist(&from, &to) / F1_0 + 1;
	for (int chunk = 1; chunk <= chunks; ++chunk) {
		vms_vector end;
		end.x = start.x + (fix) (((long long) to.x - start.x) * chunk / chunks);
		end.y = start.y + (fix) (((long long) to.y - start.y) * chunk / chunks);
		end.z = start.z + (fix) (((long long) to.z - start.z) * chunk / chunks);
		query.p0 = &from;
		query.p1 = &end;
		query.startseg = segment;
		if (!spend(budget) || find_vector_intersection(&query, &hit) != HIT_NONE) return false;
		segment = find_point_seg(&end, hit.hit_seg >= 0 ? hit.hit_seg : segment);
		if (segment < 0) return false;
		from = end;
	}
	return true;
}

bool impact_leg(work_budget &budget, int segment, vms_vector from, vms_vector to, fix radius, int wall, bool *opaque = nullptr)
{
	const vms_vector start = from;
	const int chunks = vm_vec_dist(&from, &to) / F1_0 + 1;
	for (int chunk = 1; chunk <= chunks; ++chunk) {
		vms_vector end = {
			start.x + (fix) (((long long) to.x - start.x) * chunk / chunks),
			start.y + (fix) (((long long) to.y - start.y) * chunk / chunks),
			start.z + (fix) (((long long) to.z - start.z) * chunk / chunks)
		};
		fvi_query query = {};
		fvi_info hit = {};
		query.p0 = &from;
		query.p1 = &end;
		query.startseg = segment;
		query.thisobjnum = -1;
		query.rad = radius;
		set_projectile_query(query, budget);
		if (!spend(budget)) return false;
		const int fate = find_vector_intersection(&query, &hit);
		if (fate == HIT_WALL) {
			if (hit.hit_side_seg != Walls[wall].segnum || hit.hit_side != Walls[wall].sidenum) return false;
			if (opaque) {
				auto *face = &Segments[hit.hit_side_seg];
				fix u, v;
				find_hitpoint_uv(&u, &v, nullptr, &hit.hit_pnt, face, hit.hit_side, 0);
				*opaque = collide_effect_pixel_opaque((unsigned short) face->sides[hit.hit_side].tmap_num2, u, v) != 0;
			}
			return true;
		}
		if (fate != HIT_NONE) return false;
		segment = find_point_seg(&end, hit.hit_seg >= 0 ? hit.hit_seg : segment);
		if (segment < 0) return false;
		from = end;
	}
	return false;
}

bool impact_panel(work_budget &budget, int segment, vms_vector from, fix radius, int wall)
{
	vms_vector target, direction;
	compute_center_point_on_side(&target, &Segments[Walls[wall].segnum], Walls[wall].sidenum);
	if (!vm_vec_normalized_dir(&direction, &target, &from))
		return false;
	vm_vec_scale_add2(&target, &direction, F1_0 * 2);
	return impact_leg(budget, segment, from, target, radius, wall);
}

vms_vector center(int segment)
{
	vms_vector result;
	compute_segment_center(&result, &Segments[segment]);
	return result;
}

guided_missile_route_point export_point(const route_point &point)
{
	return { point.segment, { point.position.x, point.position.y, point.position.z } };
}
} // namespace

static int find_route(int wall_num, const int *launch_segments, int launch_count, int player_radius,
                      int (*consume_work)(void *), void *work_user, guided_missile_route *result, bool nearby, bool interior_crossings, door_faces assumed_open = {}, bool check_objects = false, bool reverse_door = false)
{
	if (!result) return 0;
	memset(result, 0, sizeof(*result));
	if (wall_num < 0 || wall_num >= Num_walls || !launch_segments || launch_count <= 0 || player_radius <= 0) return 0;
	const int destination = Walls[wall_num].segnum;
	const int target_side = Walls[wall_num].sidenum;
	if (destination < 0 || destination >= Num_segments || target_side < 0 || target_side >= 6) return 0;
	if (GUIDEDMISS_ID >= N_weapon_types || Difficulty_level < 0 || Difficulty_level >= NDL) return 0;
	const fix radius = level_metadata_get_weapon_projectile_radius(GUIDEDMISS_ID);
	if (radius <= 0) return 0;
	const fix max_length = fixmul(Weapon_info[GUIDEDMISS_ID].speed[Difficulty_level], Weapon_info[GUIDEDMISS_ID].lifetime);
	std::vector<unsigned char> nearby_segments;
	if (nearby) {
		// A live fallback searches short routes and keeps the normal range check below
		const fix extent = (std::min) (max_length, i2f(256));
		nearby_segments.resize(Num_segments);
		auto target = center(destination);
		for (int segment = 0; segment < Num_segments; ++segment) {
			auto point = center(segment);
			nearby_segments[segment] = vm_vec_dist_quick(&point, &target) < extent;
		}
		if (std::none_of(launch_segments, launch_segments + launch_count, [&](int segment) {
			    return segment >= 0 && segment < Num_segments && nearby_segments[segment];
		    })) return 0;
	}
	work_budget budget = { consume_work, work_user, false, assumed_open };
	std::vector<route_edge> edges;
	std::vector<std::vector<int>> incoming(Num_segments);
	const auto try_edge = [&](int segment, int side, int child) {
		vms_vector from = center(segment), to = center(child), via;
		const bool direct = clear_leg(budget, segment, from, to, radius);
		bool clear = direct;
		compute_center_point_on_side(&via, &Segments[segment], side);
		int vertices[4];
		get_side_verts(vertices, segment, side);
		const int doorway_flags = interior_crossings ? WALL_IS_DOORWAY(&Segments[segment], side) : 0;
		const bool try_bridge = interior_crossings &&
		                        (child == destination ||
		                         ((doorway_flags & WID_RENDPAST_FLAG) && !(doorway_flags & WID_FLY_FLAG)));
		bool interior_bridge = false;
		vms_vector approach{}, depart{};
		for (int u = 1; u < 8 && !clear && !budget.exhausted; ++u) {
			for (int v = 1; v < 8 && !clear && !budget.exhausted; ++v) {
				const int weights[4] = { (8 - u) * (8 - v), u * (8 - v), u * v, (8 - u) * v };
				long long x = 0, y = 0, z = 0;
				for (int k = 0; k < 4; ++k) {
					x += (long long) Vertices[vertices[k]].x * weights[k];
					y += (long long) Vertices[vertices[k]].y * weights[k];
					z += (long long) Vertices[vertices[k]].z * weights[k];
				}
				via = { (fix) (x / 64), (fix) (y / 64), (fix) (z / 64) };
				clear = clear_leg(budget, segment, from, via, radius) && clear_leg(budget, segment, via, to, radius);
				if (clear || !try_bridge)
					continue;
				vms_vector delta;
				vm_vec_sub(&delta, &from, &via);
				vm_vec_scale_add(&approach, &via, &delta, F1_0 / 4);
				vm_vec_sub(&delta, &to, &via);
				vm_vec_scale_add(&depart, &via, &delta, F1_0 / 4);
				if (find_point_seg(&approach, segment) != segment || find_point_seg(&depart, child) != child)
					continue;
				interior_bridge = clear_leg(budget, segment, from, approach, radius) &&
				                  clear_leg(budget, segment, approach, depart, radius) &&
				                  (child == destination ? impact_panel(budget, child, depart, radius, wall_num)
				                                        : clear_leg(budget, child, depart, to, radius));
				clear = interior_bridge;
			}
		}
		if (clear)
			edges.push_back({ segment, child, direct, via, interior_bridge, approach, depart });
		return clear;
	};
	for (int segment = 0; segment < Num_segments && !budget.exhausted; ++segment) {
		if (nearby && !nearby_segments[segment]) continue;
		for (int side = 0; side < 6 && !budget.exhausted; ++side) {
			const int child = Segments[segment].children[side];
			if (child < 0 || child >= Num_segments || (nearby && !nearby_segments[child])) continue;
			if (reverse_door)
				incoming[child].push_back(6 * segment + side);
			else if (try_edge(segment, side, child))
				incoming[child].push_back((int) edges.size() - 1);
		}
	}
	if (budget.exhausted) return 0;
	std::vector<int> next(Num_segments, -1), queue;
	next[destination] = -2;
	queue.push_back(destination);
	for (size_t cursor = 0; cursor < queue.size() && !budget.exhausted; ++cursor) {
		const int child = queue[cursor];
		for (int index : incoming[child]) {
			const int segment = reverse_door ? index / 6 : edges[index].from;
			if (next[segment] != -1 || budget.exhausted) continue;
			if (reverse_door && !try_edge(segment, index % 6, child)) continue;
			next[segment] = reverse_door ? (int) edges.size() - 1 : index;
			queue.push_back(segment);
		}
	}
	if (budget.exhausted) return 0;
	std::vector<unsigned char> ship_reachable(Num_segments, 0);
	for (int index = 0; index < launch_count; ++index)
		if (launch_segments[index] >= 0 && launch_segments[index] < Num_segments) ship_reachable[launch_segments[index]] = 1;
	// Keep transient objects out of the topology but test actual legs against them
	budget.check_objects = check_objects;
	int best_count = GUIDED_MISSILE_ROUTE_MAX_POINTS + 1;
	for (int source_index = 0; source_index < launch_count && !budget.exhausted; ++source_index) {
		const int source = launch_segments[source_index];
		if (source < 0 || source >= Num_segments || next[source] == -1) continue;
		int frontier = source;
		for (int distance = 0; distance < 3 && next[frontier] >= 0 && ship_reachable[frontier]; ++distance) frontier = edges[next[frontier]].to;
		if (ship_reachable[frontier] && frontier != destination) continue;
		std::vector<route_point> raw;
		for (int segment = source; next[segment] >= 0; segment = edges[next[segment]].to) {
			const auto &edge = edges[next[segment]];
			if (edge.interior_bridge) {
				raw.push_back({ edge.from, edge.approach });
				raw.push_back({ edge.to, edge.depart });
				if (edge.to != destination)
					raw.push_back({ edge.to, center(edge.to) });
			} else {
				if (!edge.direct) raw.push_back({ edge.to, edge.via });
				raw.push_back({ edge.to, center(edge.to) });
			}
		}
		if (raw.empty()) raw.push_back({ destination, center(destination) });
		vms_vector low = Vertices[Segments[source].verts[0]], high = low;
		for (int k = 1; k < 8; ++k) {
			const auto &vertex = Vertices[Segments[source].verts[k]];
			low.x = (std::min) (low.x, vertex.x);
			low.y = (std::min) (low.y, vertex.y);
			low.z = (std::min) (low.z, vertex.z);
			high.x = (std::max) (high.x, vertex.x);
			high.y = (std::max) (high.y, vertex.y);
			high.z = (std::max) (high.z, vertex.z);
		}
		route_point launch = { source, center(source) };
		int first = -1;
		for (int target = (int) raw.size() - 1; target >= 0 && first < 0 && !budget.exhausted; --target) {
			for (int sample = 0; sample < 344 && first < 0 && !budget.exhausted; ++sample) {
				object probe = {};
				probe.segnum = source;
				probe.size = player_radius;
				probe.pos = center(source);
				if (sample > 0) {
					int index = sample - 1;
					const int x = index % 7 + 1;
					index /= 7;
					const int y = index % 7 + 1;
					index /= 7;
					const int z = index % 7 + 1;
					probe.pos = { low.x + (high.x - low.x) * x / 8, low.y + (high.y - low.y) * y / 8, low.z + (high.z - low.z) * z / 8 };
				}
				if (get_seg_masks(&probe.pos, source, 0, __FILE__, __LINE__).centermask || route_object_intersects_blocking_wall(&probe)) continue;
				if (clear_leg(budget, source, probe.pos, raw[target].position, radius)) {
					first = target;
					launch.position = probe.pos;
				}
			}
		}
		if (first < 0) continue;
		std::vector<route_point> path;
		route_point current = launch;
		while (first < (int) raw.size() && !budget.exhausted) {
			int farthest = (int) raw.size() - 1;
			while (farthest >= first && !clear_leg(budget, current.segment, current.position, raw[farthest].position, radius)) --farthest;
			if (farthest < first) {
				path.clear();
				break;
			}
			current = raw[farthest];
			current.segment = find_point_seg(&current.position, current.segment);
			if (current.segment < 0) {
				path.clear();
				break;
			}
			path.push_back(current);
			first = farthest + 1;
		}
		if (path.empty() || budget.exhausted || (reverse_door && path.size() != 1)) continue;
		vms_vector target, direction;
		compute_center_point_on_side(&target, &Segments[destination], target_side);
		vm_vec_normalized_dir(&direction, &target, &current.position);
		vm_vec_scale_add2(&target, &direction, F1_0 * 2);
		bool opaque = true;
		if (!impact_leg(budget, current.segment, current.position, target, radius, wall_num, check_objects && !reverse_door ? &opaque : nullptr)) continue;
		// A panel may have a transparent center. Keep the launch and every
		// bend. Recheck the final approach at most once toward each edge.
		if (!opaque) {
			int corners[4];
			if (get_side_verts(corners, destination, target_side) != 4) continue;
			vms_vector mark;
			compute_center_point_on_side(&mark, &Segments[destination], target_side);
			for (int i = 0; i < 4 && !opaque && !budget.exhausted; ++i) {
				vms_vector edge, offset;
				vm_vec_avg(&edge, &Vertices[corners[i]], &Vertices[corners[(i + 1) % 4]]);
				vm_vec_sub(&offset, &edge, &mark);
				vm_vec_scale_add(&target, &mark, &offset, F1_0 / 4);
				if (!vm_vec_normalized_dir(&direction, &target, &current.position)) continue;
				vm_vec_scale_add2(&target, &direction, F1_0 * 2);
				if (!impact_leg(budget, current.segment, current.position, target, radius, wall_num, &opaque)) continue;
			}
			if (!opaque) continue;
		}
		// A direct flare is an ordinary shot, even if the graph took a detour
		if (impact_leg(budget, launch.segment, launch.position, target, level_metadata_get_weapon_projectile_radius(FLARE_ID), wall_num)) continue;
		path.push_back({ destination, target });
		long long length = 0;
		vms_vector previous = launch.position;
		for (auto point : path) {
			length += vm_vec_dist(&previous, &point.position);
			previous = point.position;
		}
		if (length >= max_length) continue;
		if ((int) path.size() >= best_count) continue;
		vms_vector muzzle;
		vm_vec_normalized_dir(&direction, &path.front().position, &launch.position);
		vm_vec_scale_add(&muzzle, &launch.position, &direction, player_radius + radius + F1_0);
		if (!clear_leg(budget, launch.segment, launch.position, muzzle, radius)) continue;
		best_count = (int) path.size();
		result->wall = wall_num;
		result->launch = export_point(launch);
		result->point_count = best_count;
		for (int point = 0; point < best_count; ++point) result->points[point] = export_point(path[point]);
	}
	if (budget.exhausted) {
		memset(result, 0, sizeof(*result));
		return 0;
	}
	return result->point_count > 0;
}

extern "C" int guided_missile_route_find(int wall, const int *launch_segments, int launch_count,
                                         int player_radius, int (*consume_work)(void *), void *work_user, guided_missile_route *result)
{
	return find_route(wall, launch_segments, launch_count, player_radius, consume_work, work_user, result, false, false);
}

extern "C" int guided_missile_route_find_nearby(int wall, const int *launch_segments, int launch_count,
                                                int player_radius, int (*consume_work)(void *), void *work_user, guided_missile_route *result)
{
	return find_route(wall, launch_segments, launch_count, player_radius, consume_work, work_user, result, true, false);
}

extern "C" int guided_missile_route_find_nearby_interior(int wall, const int *launch_segments, int launch_count,
                                                         int player_radius, int (*consume_work)(void *), void *work_user,
                                                         guided_missile_route *result)
{
	return find_route(wall, launch_segments, launch_count, player_radius, consume_work, work_user, result, true, true);
}

extern "C" int guided_missile_route_find_optional(int wall, const int *launch_segments, int launch_count,
                                                  int player_radius, int (*consume_work)(void *), void *work_user,
                                                  guided_missile_route *result)
{
	return find_route(wall, launch_segments, launch_count, player_radius, consume_work, work_user, result, true, true, {}, true);
}

extern "C" int guided_missile_route_find_reverse_door(int wall, const int *rooms, int count, int radius,
                                                      int (*consume)(void *), void *user, guided_missile_route *result)
{
	if (wall < 0 || wall >= Num_walls || Walls[wall].type != WALL_DOOR) return 0;
	return find_route(wall, rooms, count, radius, consume, user, result, true, true, {}, true, true);
}

namespace
{
vms_vector route_position(const guided_missile_route_point &point)
{
	return { point.position[0], point.position[1], point.position[2] };
}

bool trace_projectile_leg(work_budget &budget, int room, vms_vector from, vms_vector to, fix radius, fvi_info &hit)
{
	const auto start = from;
	const int count = vm_vec_dist(&start, &to) / i2f(3) + 1;
	hit.n_segs = 1;
	hit.seglist[0] = room;
	for (int i = 1; i <= count; ++i) {
		const auto interpolate = [&](fix first, fix last) {
			return first + (fix) (((long long) last - first) * i / count);
		};
		vms_vector end{ interpolate(start.x, to.x), interpolate(start.y, to.y), interpolate(start.z, to.z) };
		fvi_query query{};
		fvi_info step{};
		query.p0 = &from;
		query.p1 = &end;
		query.rad = radius;
		query.startseg = room;
		query.thisobjnum = -1;
		set_projectile_query(query, budget);
		if (!spend(budget) || find_vector_intersection(&query, &step) != HIT_NONE || step.hit_seg < 0) return false;
		if (step.hit_seg != room) {
			if (hit.n_segs >= MAX_FVI_SEGS) return false;
			hit.seglist[hit.n_segs++] = step.hit_seg;
		}
		room = step.hit_seg;
		from = end;
	}
	hit.hit_seg = room;
	return true;
}

std::vector<vms_vector> inside_portal(int room, int side, bool dense = false)
{
	int vertices[4];
	if (get_side_verts(vertices, room, side) != 4) return {};
	const auto interior = center(room);
	vms_vector middle;
	compute_center_point_on_side(&middle, &Segments[room], side);
	std::vector<vms_vector> surface{ middle };
	for (int corner = 0; corner < 4; ++corner) {
		vms_vector half, edge;
		vm_vec_avg(&half, &middle, &Vertices[vertices[corner]]);
		surface.push_back(half);
		vm_vec_avg(&edge, &Vertices[vertices[corner]], &Vertices[vertices[(corner + 1) % 4]]);
		vm_vec_avg(&half, &middle, &edge);
		surface.push_back(half);
	}
	std::vector<vms_vector> points{ interior };
	const auto sample_depth = [&](const vms_vector &point, std::initializer_list<fix> depths) {
		vms_vector delta;
		vm_vec_sub(&delta, &interior, &point);
		for (const fix depth : depths) {
			vms_vector pose;
			vm_vec_scale_add(&pose, &point, &delta, depth);
			if (!get_seg_masks(&pose, room, 0, const_cast<char *>(__FILE__), __LINE__).centermask) points.push_back(pose);
		}
	};
	for (const auto &point : surface) sample_depth(point, { F1_0 / 8, F1_0 / 4, F1_0 / 2, 3 * F1_0 / 4 });
	if (!dense) return points;
	for (int x = 1; x < 8; ++x) {
		vms_vector corners[2], delta;
		vm_vec_sub(&delta, &Vertices[vertices[1]], &Vertices[vertices[0]]);
		vm_vec_scale_add(&corners[0], &Vertices[vertices[0]], &delta, x * F1_0 / 8);
		vm_vec_sub(&delta, &Vertices[vertices[2]], &Vertices[vertices[3]]);
		vm_vec_scale_add(&corners[1], &Vertices[vertices[3]], &delta, x * F1_0 / 8);
		vm_vec_sub(&delta, &corners[1], &corners[0]);
		for (int y = 1; y < 8; ++y) {
			vms_vector point;
			vm_vec_scale_add(&point, &corners[0], &delta, y * F1_0 / 8);
			sample_depth(point, { F1_0 / 16, 3 * F1_0 / 16, 3 * F1_0 / 8, 5 * F1_0 / 8 });
		}
	}
	return points;
}

bool clear_hull_leg(work_budget &budget, int from_room, vms_vector from, int to_room, vms_vector to, fix radius)
{
	const auto start = from;
	const int count = std::clamp(1 + vm_vec_dist(&start, &to) / (std::max) (1, radius / 2), 1, 160);
	int room = from_room;
	for (int i = 1; i <= count; ++i) {
		const auto mix = [&](fix first, fix last) { return first + (fix) (((long long) last - first) * i / count); };
		vms_vector end{ mix(start.x, to.x), mix(start.y, to.y), mix(start.z, to.z) };
		fvi_query query{};
		fvi_info hit{};
		query.p0 = &from;
		query.p1 = &end;
		query.rad = radius;
		query.startseg = room;
		query.thisobjnum = -1;
		query.flags = FQ_GET_SEGLIST;
		if (!spend(budget) || find_vector_intersection(&query, &hit) != HIT_NONE ||
		    (hit.hit_seg != from_room && hit.hit_seg != to_room)) return false;
		for (int j = 0; j < hit.n_segs; ++j)
			if (hit.seglist[j] != from_room && hit.seglist[j] != to_room) return false;
		room = hit.hit_seg;
		from = end;
	}
	return room == to_room;
}

bool add_return_turns(guided_missile_route &route, work_budget &budget, fix radius)
{
	const auto original = route;
	int added = 0;
	for (int i = 0; i + 1 < original.point_count; ++i) {
		const auto previous = route_position(i == 0 ? original.launch : original.points[i - 1]);
		const auto corner = route_position(original.points[i]);
		const auto next = route_position(original.points[i + 1]);
		vms_vector incoming, outgoing;
		if (!vm_vec_normalized_dir(&incoming, &corner, &previous) || !vm_vec_normalized_dir(&outgoing, &next, &corner)) return false;
		if (vm_vec_dot(&incoming, &outgoing) >= 0) continue;
		if (route.point_count >= GUIDED_MISSILE_ROUTE_MAX_POINTS) return false;
		const int from = original.points[i].segment, to = original.points[i + 1].segment;
		fvi_info hit{};
		if (!trace_projectile_leg(budget, from, corner, next, radius, hit) || hit.hit_seg != to || hit.n_segs < 3) return false;
		const int room = hit.seglist[1];
		const int side = find_connect_side(&Segments[from], &Segments[room]);
		if (side < 0 || room == to) return false;
		auto candidates = inside_portal(room, side);
		for (int other = 0; other < MAX_SIDES_PER_SEGMENT; ++other) {
			if (other == side || Segments[room].children[other] < 0) continue;
			const auto outgoing = inside_portal(room, other);
			if (outgoing.size() > 1) candidates.insert(candidates.end(), outgoing.begin() + 1, outgoing.end());
		}
		bool found = false;
		for (const auto &point : candidates) {
			object probe{};
			probe.segnum = room;
			probe.pos = point;
			probe.size = radius;
			if (route_object_intersects_blocking_wall(&probe) ||
			    !trace_projectile_leg(budget, from, corner, point, radius, hit) || hit.hit_seg != room ||
			    !trace_projectile_leg(budget, room, point, next, radius, hit) || hit.hit_seg != to) continue;
			const int index = i + added + 1;
			for (int j = route.point_count; j > index; --j) route.points[j] = route.points[j - 1];
			route.points[index] = export_point({ room, point });
			++route.point_count;
			++added;
			found = true;
			break;
		}
		if (!found) return false;
	}
	return added != 0;
}
} // namespace

extern "C" int guided_missile_route_find_return(int wall, int front_room, const unsigned short *reachable, int player_radius, int buddy_radius,
                                                int (*consume)(void *), void *user, guided_missile_route *result,
                                                int *projectile_room)
{
	if (!ConsoleObject || !Player_ship || !reachable || !result || !projectile_room) return 0;
	*projectile_room = -1;
	guided_missile_route route{};
	if (!guided_missile_route_find_optional(wall, &front_room, 1, player_radius, consume, user, &route) || route.point_count < 3)
		return 0;
	const auto first = route_position(route.points[0]);
	const fix radius = level_metadata_get_weapon_projectile_radius(GUIDEDMISS_ID);
	work_budget budget{ consume, user, false, {}, true };
	fvi_info chord{};
	if (!trace_projectile_leg(budget, front_room, route_position(route.launch), first, radius, chord)) return 0;

	for (int i = 1; i + 1 < chord.n_segs && !budget.exhausted; ++i) {
		const int room = chord.seglist[i];
		const int exit = find_connect_side(&Segments[chord.seglist[i + 1]], &Segments[room]);
		if (exit < 0 || (WALL_IS_DOORWAY(&Segments[room], exit) & WID_FLY_FLAG)) continue;
		const int approach = chord.seglist[i - 1];
		const int entrance = find_connect_side(&Segments[approach], &Segments[room]);
		if (entrance < 0 || !reachable[room] || !(WALL_IS_DOORWAY(&Segments[room], entrance) & WID_FLY_FLAG)) return 0;
		const int approach_side = find_connect_side(&Segments[room], &Segments[approach]);
		if (approach_side < 0) return 0;
		vms_vector exit_center;
		compute_center_point_on_side(&exit_center, &Segments[room], exit);
		auto poses = inside_portal(room, entrance, true);
		std::stable_sort(poses.begin(), poses.end(), [&](const vms_vector &left, const vms_vector &right) {
			return vm_vec_dist(&left, &exit_center) > vm_vec_dist(&right, &exit_center);
		});
		const auto approaches = inside_portal(approach, approach_side, true);
		const auto approach_center = center(approach);
		const int hull = (std::max) (player_radius, buddy_radius);
		const auto next = route_position(route.points[1]);
		for (auto pose : poses) {
			if (budget.exhausted) return 0;
			auto ship = *ConsoleObject;
			ship.segnum = room;
			ship.pos = pose;
			ship.size = hull;
			if (route_object_intersects_blocking_wall(&ship)) continue;
			/* The next barrel may change before the player arrives. A live
			 * request rechecks the actual barrel against the same muzzle. */
			vms_vector muzzle = pose;
			const auto local = Player_ship->gun_points[4];
			for (int iteration = 0; iteration < 4; ++iteration) {
				vms_vector direction, offset;
				vms_matrix orient, inverse;
				if (!vm_vec_normalized_dir(&direction, &first, &muzzle)) return 0;
				vm_vector_2_matrix(&orient, &direction, nullptr, nullptr);
				vm_copy_transpose_matrix(&inverse, &orient);
				vm_vec_rotate(&offset, &local, &inverse);
				vm_vec_add(&muzzle, &pose, &offset);
			}
			fvi_query query{};
			fvi_info hit{};
			query.p0 = &pose;
			query.p1 = &muzzle;
			query.startseg = room;
			query.thisobjnum = ConsoleObject - Objects;
			query.rad = 0x10;
			query.flags = FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS;
			if (vm_vec_dist_quick(&muzzle, &pose) > i2f(5) || !spend(budget) ||
			    find_vector_intersection(&query, &hit) == HIT_WALL || hit.hit_seg < 0) continue;
			const int muzzle_room = hit.hit_seg;
			if (!trace_projectile_leg(budget, muzzle_room, muzzle, first, radius, hit) || hit.hit_seg != route.points[0].segment ||
			    !trace_projectile_leg(budget, route.points[0].segment, first, next, radius, hit) || hit.hit_seg != route.points[1].segment) continue;
			bool reachable_pose = false;
			for (const auto &from : approaches) {
				if (budget.exhausted) return 0;
				if (!clear_hull_leg(budget, approach, from, room, pose, hull) ||
				    !clear_hull_leg(budget, approach, approach_center, approach, from, hull)) continue;
				reachable_pose = true;
				break;
			}
			if (!reachable_pose) continue;
			route.launch = export_point({ room, muzzle });
			if (!add_return_turns(route, budget, radius)) return 0;
			*result = route;
			*projectile_room = muzzle_room;
			return 1;
		}
		break;
	}
	return 0;
}

namespace
{
// A closed door must separate the launch rooms from the target even for transparent projectile traces.
std::vector<unsigned char> projectile_component(const int *rooms, int count)
{
	std::vector<unsigned char> seen(Num_segments);
	std::vector<int> queue;
	for (int i = 0; i < count; ++i) {
		const int room = rooms[i];
		if (room < 0 || room >= Num_segments || seen[room]) continue;
		seen[room] = 1;
		queue.push_back(room);
	}
	for (std::size_t i = 0; i < queue.size(); ++i) {
		const int room = queue[i];
		for (int side = 0; side < 6; ++side) {
			const int next = Segments[room].children[side];
			if (next < 0 || next >= Num_segments || seen[next] || !(WALL_IS_DOORWAY(&Segments[room], side) & (WID_FLY_FLAG | WID_RENDPAST_FLAG))) continue;
			seen[next] = 1;
			queue.push_back(next);
		}
	}
	return seen;
}

bool ordinary_closed_door(int wall_num)
{
	if (wall_num < 0 || wall_num >= Num_walls) return false;
	const auto &door = Walls[wall_num];
	return door.type == WALL_DOOR && door.state == WALL_DOOR_CLOSED && !(door.flags & WALL_DOOR_LOCKED) &&
	       (door.keys == 0 || door.keys == KEY_NONE) && door.trigger < 0;
}

bool laser_opens_door(work_budget &budget, int wall_num, const guided_missile_route_point &launch, int aim[3])
{
	const auto &door = Walls[wall_num];
	object ship = *ConsoleObject;
	ship.segnum = launch.segment;
	ship.pos = { launch.position[0], launch.position[1], launch.position[2] };
	const int level = Players[Player_num].laser_level;
	const int laser = level <= MAX_LASER_LEVEL ? LASER_ID_L1 + level : SUPER_LASER_ID + level - MAX_LASER_LEVEL - 1;
	if (level < 0 || level > MAX_SUPER_LASER_LEVEL || laser < 0 || laser >= N_weapon_types || Weapon_info[laser].speed[Difficulty_level] <= 0) return false;
	int vertices[4];
	if (get_side_verts(vertices, door.segnum, door.sidenum) != 4)
		return false;
	vms_vector center;
	compute_center_point_on_side(&center, &Segments[door.segnum], door.sidenum);
	for (int sample = -1; sample < 24 && !budget.exhausted; ++sample) {
		vms_vector target = center, dir;
		if (sample >= 0) {
			vms_vector edge = Vertices[vertices[sample % 4]], offset;
			if (sample >= 12) vm_vec_avg(&edge, &Vertices[vertices[sample % 4]], &Vertices[vertices[(sample + 1) % 4]]);
			vm_vec_sub(&offset, &edge, &center);
			vm_vec_scale_add2(&target, &offset, (sample % 12 / 4 + 1) * F1_0 / 4);
		}
		const fix distance = vm_vec_normalized_dir(&dir, &target, &ship.pos);
		if (distance <= 0 || fixdiv(distance, Weapon_info[laser].speed[Difficulty_level]) >= Weapon_info[laser].lifetime) continue;
		vm_vector_2_matrix(&ship.orient, &dir, nullptr, nullptr);
		vms_matrix rotation;
		vm_copy_transpose_matrix(&rotation, &ship.orient);
		bool both = true;
		for (int gun = 0; gun < 2 && both; ++gun) {
			vms_vector local = Player_ship->gun_points[gun], offset, muzzle, end;
#ifdef DXX_XL_RUNTIME
			xl_model_gun_point(&ship, gun, &local);
#endif
			vm_vec_rotate(&offset, &local, &rotation);
			vm_vec_add(&muzzle, &ship.pos, &offset);
			const int start = find_point_seg(&muzzle, ship.segnum);
			vm_vec_scale_add(&end, &muzzle, &dir, distance + i2f(6));
			both = start >= 0 && clear_leg(budget, ship.segnum, ship.pos, muzzle, 0) &&
			       impact_leg(budget, start, muzzle, end, level_metadata_get_weapon_projectile_radius(laser), wall_num);
		}
		if (both) {
			aim[0] = target.x;
			aim[1] = target.y;
			aim[2] = target.z;
			return true;
		}
	}
	return false;
}
} // namespace

extern "C" int guided_missile_route_after_door(int target, const int *rooms, int count, int radius,
                                               int (*consume)(void *), void *user, guided_missile_route *shot, int *door_wall, int aim[3])
{
	if (!ConsoleObject || !Player_ship || !rooms || count <= 0 || !shot || !door_wall || !aim || target < 0 || target >= Num_walls) return 0;
	const int destination = Walls[target].segnum;
	if (destination < 0 || destination >= Num_segments) return 0;
	const auto launch_side = projectile_component(rooms, count);
	if (launch_side[destination]) return 0;
	const auto target_side = projectile_component(&destination, 1);
	work_budget validation{ consume, user };
	for (int wall = 0; wall < Num_walls && !validation.exhausted; ++wall) {
		if (!ordinary_closed_door(wall)) continue;
		const auto &door = Walls[wall];
		if (door.segnum < 0 || door.segnum >= Num_segments || door.sidenum < 0 || door.sidenum >= 6 || !launch_side[door.segnum]) continue;
		const int child = Segments[door.segnum].children[door.sidenum];
		if (child < 0 || child >= Num_segments || !target_side[child]) continue;
		const int back = find_connect_side(&Segments[door.segnum], &Segments[child]);
		if (back < 0) continue;
		const int reverse = Segments[child].sides[back].wall_num;
		if (!ordinary_closed_door(reverse)) continue;
		guided_missile_route route{};
		if (!find_route(target, rooms, count, radius, consume, user, &route, false, false, { wall, reverse }) || route.point_count > 4) continue;
		// The first leg has to traverse this door before it closes. The player shoots from the launch pose.
		const vms_vector start = { route.launch.position[0], route.launch.position[1], route.launch.position[2] };
		const vms_vector first = { route.points[0].position[0], route.points[0].position[1], route.points[0].position[2] };
		if (!impact_leg(validation, route.launch.segment, start, first, level_metadata_get_weapon_projectile_radius(GUIDEDMISS_ID), wall)) continue;
		if ((door.flags & WALL_DOOR_AUTO) && vm_vec_dist(&start, &first) >= fixmul(DOOR_WAIT_TIME / 2, Weapon_info[GUIDEDMISS_ID].speed[Difficulty_level])) continue;
		if (!laser_opens_door(validation, wall, route.launch, aim)) continue;
		*shot = route;
		*door_wall = wall;
		return 1;
	}
	return 0;
}

extern "C" int guided_missile_route_after_open_wall(int target, const int *rooms, int count,
                                                    int radius, int opening, int (*consume)(void *),
                                                    void *user, guided_missile_route *result)
{
	if (opening < 0 || opening >= Num_walls || (Walls[opening].type != WALL_CLOSED && Walls[opening].type != WALL_BLASTABLE))
		return 0;
	const auto &wall = Walls[opening];
	if (wall.segnum < 0 || wall.segnum >= Num_segments || wall.sidenum < 0 || wall.sidenum >= MAX_SIDES_PER_SEGMENT)
		return 0;
	const int child = Segments[wall.segnum].children[wall.sidenum];
	if (child < 0 || child >= Num_segments)
		return 0;
	const int side = find_connect_side(&Segments[wall.segnum], &Segments[child]);
	if (side < 0)
		return 0;
	const int reverse = Segments[child].sides[side].wall_num;
	if (wall.type == WALL_BLASTABLE &&
	    (reverse < 0 || reverse >= Num_walls || reverse == opening || Walls[reverse].type != WALL_BLASTABLE ||
	     Walls[reverse].segnum != child || Walls[reverse].sidenum != side ||
	     Segments[wall.segnum].sides[wall.sidenum].wall_num != opening))
		return 0;
	return find_route(target, rooms, count, radius, consume, user, result, true, true,
	                  { opening, reverse });
}
