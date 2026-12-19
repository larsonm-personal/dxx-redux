#include "guidebot_path_recovery.h"

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
#include <stdio.h>
#include <string.h>

#include "inferno.h"
#include "object.h"
#include "ai.h"
#include "game.h"
#include "gameseg.h"
#include "fvi.h"
#include "wall.h"
#include "switch.h"
#include "route_collision.h"
#include "maths.h"
#include "guidebot_route_internal.h"

static int precise_recovery;
static vms_vector precise_recovery_point;

/* Retain failed open approaches for one actor and destination, so retries
 * cannot cycle through the same blocked exits at neighboring junctions */
enum { MAX_FAILED_RECOVERY_EDGES = 16 };
static int recovery_edges[MAX_FAILED_RECOVERY_EDGES][2];
static int recovery_edge_count, recovery_edge_signature, recovery_edge_goal;
static fix64 recovery_edge_time;

void guidebot_route_reset_recovery_edges(void)
{
	recovery_edge_count = 0;
	recovery_edge_signature = recovery_edge_goal = -1;
	recovery_edge_time = 0;
}

int guidebot_route_recovery_edge_blocked(const object *objp, int goal, int from, int to)
{
	if (recovery_edge_signature != objp->signature || recovery_edge_goal != goal ||
	    GameTime64 < recovery_edge_time) {
		recovery_edge_count = 0;
		recovery_edge_signature = objp->signature;
		recovery_edge_goal = goal;
	}
	recovery_edge_time = GameTime64;
	for (int i = 0; i < recovery_edge_count; ++i)
		if ((recovery_edges[i][0] == from && recovery_edges[i][1] == to) ||
		    (recovery_edges[i][0] == to && recovery_edges[i][1] == from))
			return 1;
	return 0;
}

static int recovery_point_fits(const object *objp, int segnum, const vms_vector *point);

enum {
	RECESS_PATH_CAPACITY = 160,
	RECESS_ROOM_CAPACITY = 54,
	RECESS_POSES_PER_ROOM = 32,
	RECESS_NODE_CAPACITY = 2 + RECESS_ROOM_CAPACITY * RECESS_POSES_PER_ROOM,
	RECESS_WINDOW_POINTS = 16,
	RECESS_WINDOW_HOPS = 8,
	RECESS_EDGE_LIMIT = 6000
};

typedef struct {
	point_seg pose;
	short parent;
	unsigned short depth;
} recess_route_node;

typedef struct {
	int from, to;
} recess_route_contact;

enum recess_route_phase { RECESS_IDLE,
	                      RECESS_PATH,
	                      RECESS_ROOMS,
	                      RECESS_POSES,
	                      RECESS_NODES,
	                      RECESS_DONE,
	                      RECESS_FAILED };

static struct {
	enum recess_route_phase phase;
	point_seg path[RECESS_PATH_CAPACITY];
	int buddy_signature, start_room, count, index, start, target;
	int preferred_target, deferred_target;
	recess_route_contact contact;
	int closing_wall, closed_link_count;
	recess_route_contact closed_links[LEVEL_METADATA_MAX_ROUTE_LINKS];
	short rooms[RECESS_ROOM_CAPACITY];
	unsigned char room_depth[RECESS_ROOM_CAPACITY];
	signed char sampled[RECESS_ROOM_CAPACITY]; /* -1 until the first approach, then the number of fits */
	int room_count, next_room, pose_room, pose_side, pose_count, node_count;
	int pose_limit;
	point_seg poses[RECESS_POSES_PER_ROOM];
	fix64 pose_costs[RECESS_POSES_PER_ROOM];
	recess_route_node nodes[RECESS_NODE_CAPACITY];
	short queued[RECESS_NODE_CAPACITY];
	int queue_count, queue_head, edge, tested_edges;
} Recess_route;

void guidebot_recess_path_cancel(void)
{
	Recess_route.phase = RECESS_IDLE;
}

static int recess_contact_closes(int from, int to)
{
	for (int i = 0; i < Recess_route.closed_link_count; ++i) {
		const recess_route_contact link = Recess_route.closed_links[i];
		if ((link.from == from && link.to == to) || (link.from == to && link.to == from))
			return 1;
	}
	return 0;
}

static int recess_face_open(int from, int to, recess_route_contact contact)
{
	if (from < 0 || from > Highest_segment_index || to < 0 || to > Highest_segment_index)
		return 0;
	if (from == to)
		return 1;
	if (recess_contact_closes(from, to))
		return 0;
	const int side = find_connect_side(&Segments[to], &Segments[from]);
	const int back = find_connect_side(&Segments[from], &Segments[to]);
	if (side < 0 || back < 0 || !(WALL_IS_DOORWAY(&Segments[from], side) & WID_FLY_FLAG) ||
	    !(WALL_IS_DOORWAY(&Segments[to], back) & WID_FLY_FLAG))
		return 0;
	if (from == contact.from && to == contact.to)
		return 1;
	const int wall = Segments[from].sides[side].wall_num;
	const int reverse = Segments[to].sides[back].wall_num;
	return (wall < 0 || wall_trigger_index(Walls[wall].trigger) < 0) &&
	       (reverse < 0 || wall_trigger_index(Walls[reverse].trigger) < 0);
}

static int recess_retained_contact(int from, int to)
{
	const int side = find_connect_side(&Segments[to], &Segments[from]);
	const int back = find_connect_side(&Segments[from], &Segments[to]);
	const recess_route_contact contact = { from, to };
	if (side < 0 || back < 0 || !recess_face_open(from, to, contact))
		return 0;
	const int wall = Segments[from].sides[side].wall_num;
	const int reverse = Segments[to].sides[back].wall_num;
	if (wall < 0 || (reverse >= 0 && wall_trigger_index(Walls[reverse].trigger) >= 0))
		return 0;
	const int trigger = wall_trigger_index(Walls[wall].trigger);
	return trigger >= 0 && trigger < Num_triggers &&
	       (Triggers[trigger].type == TT_OPEN_WALL ||
	        (wall == Recess_route.closing_wall && Triggers[trigger].type == TT_CLOSE_WALL));
}

static int recess_route_intermediate(int from, int to)
{
	if (recess_face_open(from, to, Recess_route.contact))
		return -1;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int child = Segments[from].children[side];
		if (child >= 0 && recess_face_open(from, child, Recess_route.contact) &&
		    recess_face_open(child, to, Recess_route.contact))
			return child;
	}
	return -2;
}

static int recess_native_leg(const object *actor, point_seg from, point_seg to, int through, int restrict_rooms)
{
	const int divisor = max(1, actor->size / 2);
	const int distance = vm_vec_dist(&from.point, &to.point);
	if (!distance)
		return from.segnum == to.segnum && through < 0;
	const int parts = 1 + distance / divisor;
	if (parts > 64)
		return 0;
	vms_vector previous = from.point;
	fvi_query query = { 0 };
	query.startseg = from.segnum;
	query.thisobjnum = actor - Objects;
	query.rad = actor->size;
	query.flags = FQ_GET_SEGLIST;
#ifdef FQ_REUSE_HULL_MASKS
	query.flags |= FQ_REUSE_HULL_MASKS;
#endif
	int crossed = through < 0;
	for (int step = 1; step <= parts; ++step) {
		vms_vector point = {
			from.point.x + (fix) (((fix64) to.point.x - from.point.x) * step / parts),
			from.point.y + (fix) (((fix64) to.point.y - from.point.y) * step / parts),
			from.point.z + (fix) (((fix64) to.point.z - from.point.z) * step / parts)
		};
		fvi_info hit = { 0 };
		query.p0 = &previous;
		query.p1 = &point;
		if (find_vector_intersection(&query, &hit) != HIT_NONE || hit.hit_seg < 0 ||
		    hit.n_segs >= MAX_FVI_SEGS)
			return 0;
		if (restrict_rooms && hit.hit_seg != from.segnum && hit.hit_seg != to.segnum && hit.hit_seg != through)
			return 0;
		crossed |= hit.hit_seg == through;
		int traversed = query.startseg;
		for (int i = 0; (restrict_rooms || Recess_route.closed_link_count) && i < hit.n_segs; ++i) {
			const int room = hit.seglist[i];
			if ((restrict_rooms && room != from.segnum && room != to.segnum && room != through) ||
			    recess_contact_closes(traversed, room))
				return 0;
			crossed |= room == through;
			traversed = room;
		}
		if (recess_contact_closes(traversed, hit.hit_seg))
			return 0;
		query.startseg = hit.hit_seg;
		previous = point;
	}
	return crossed && query.startseg == to.segnum;
}

static int recess_path_leg(const object *buddy, point_seg from, point_seg to, int through, int restrict_rooms)
{
	return recess_native_leg(ConsoleObject, from, to, through, restrict_rooms) &&
	       recess_native_leg(buddy, from, to, through, restrict_rooms);
}

/* Match short collision sweeps and the occupancy check used by movement.
 * A clear sweep alone can still leave the ship intersecting a portal rim */
static int recovery_leg_clear(const object *objp, const vms_vector *from,
                              int segnum, const vms_vector *to)
{
	vms_vector current = *from;
	const int chunks = vm_vec_dist(from, to) / F1_0 + 1;
	if (!guidebot_route_waypoint_leg_clear(objp, from, segnum, to))
		return 0;
	for (int chunk = 1; chunk <= chunks; ++chunk) {
		vms_vector next;
		next.x = from->x + (fix) (((long long) to->x - from->x) * chunk / chunks);
		next.y = from->y + (fix) (((long long) to->y - from->y) * chunk / chunks);
		next.z = from->z + (fix) (((long long) to->z - from->z) * chunk / chunks);
		if (!guidebot_route_waypoint_leg_clear(objp, &current, segnum, &next))
			return 0;
		segnum = find_point_seg(&next, segnum);
		if (segnum < 0 || !recovery_point_fits(objp, segnum, &next))
			return 0;
		current = next;
	}
	return 1;
}

/* Find an occupiable interior waypoint with a verified incoming and outgoing leg */
static vms_vector recovery_sample(int segnum, const vms_vector *center, int sample)
{
	vms_vector point = *center;
	if (sample >= 43) {
		/* Refine toward each face when the coarse interior samples miss the
		 * connected corridor through a taper. Every candidate still needs
		 * full-radius occupancy and stepped collision checks on both legs */
		vms_vector surface;
		const int divisor = 8 << ((sample - 43) % 4);
		compute_center_point_on_side(&surface, &Segments[segnum], (sample - 43) / 4);
		point.x = surface.x + (center->x - surface.x) / divisor;
		point.y = surface.y + (center->y - surface.y) / divisor;
		point.z = surface.z + (center->z - surface.z) / divisor;
	} else if (sample) {
		vms_vector offset, surface;
		if (sample <= 18)
			compute_center_point_on_side(&surface, &Segments[segnum], (sample - 1) / 3);
		else
			surface = Vertices[Segments[segnum].verts[(sample - 19) / 3]];
		vm_vec_sub(&offset, &surface, center);
		vm_vec_scale_add(&point, center, &offset, ((sample - 1) % 3 + 1) * (F1_0 / 4));
	}
	return point;
}

static int recovery_point_fits(const object *objp, int segnum, const vms_vector *point)
{
	object probe = *objp;
	probe.pos = *point;
	probe.segnum = (short) segnum;
	if (ConsoleObject && ConsoleObject->size > probe.size)
		probe.size = ConsoleObject->size;
	return find_point_seg(point, segnum) == segnum && !object_intersects_wall(&probe);
}

static int recess_pose_fits(const object *buddy, point_seg pose)
{
	object probe = { 0 };
	probe.pos = pose.point;
	probe.segnum = pose.segnum;
	probe.size = max(ConsoleObject->size, buddy->size);
	/* Only this room owns the proposed anchor. A global point search
	 * would discard any other room it found after checking every cell. */
	return check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe);
}

static int recess_record_closing_links(int wall)
{
	Recess_route.closing_wall = wall;
	Recess_route.closed_link_count = 0;
	if (wall < 0)
		return 1;
	if (wall >= Num_walls || Walls[wall].type != WALL_BLASTABLE || !(Walls[wall].flags & WALL_BLASTED))
		return 0;
	const int trigger = wall_trigger_index(Walls[wall].trigger);
	if (trigger < 0 || trigger >= Num_triggers || Triggers[trigger].type != TT_CLOSE_WALL ||
	    Triggers[trigger].num_links < 1 || Triggers[trigger].num_links > LEVEL_METADATA_MAX_ROUTE_LINKS)
		return 0;
	for (int i = 0; i < Triggers[trigger].num_links; ++i) {
		const int room = Triggers[trigger].seg[i], side = Triggers[trigger].side[i];
		if (room < 0 || room > Highest_segment_index || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
			return 0;
		const int child = Segments[room].children[side];
		if (child < 0 || child > Highest_segment_index || find_connect_side(&Segments[room], &Segments[child]) < 0)
			return 0;
		Recess_route.closed_links[Recess_route.closed_link_count++] = (recess_route_contact) { room, child };
	}
	return 1;
}

int guidebot_recess_path_begin(const object *buddy, const point_seg *path, int count, int closing_wall)
{
	guidebot_recess_path_cancel();
	if (!buddy || !ConsoleObject || !path || count < 2 || count > RECESS_PATH_CAPACITY ||
	    buddy->segnum != ConsoleObject->segnum || path[0].segnum != buddy->segnum ||
	    !recess_record_closing_links(closing_wall))
		return 0;
	for (int i = 0; i < count; ++i)
		if (path[i].segnum < 0 || path[i].segnum > Highest_segment_index)
			return 0;
	memcpy(Recess_route.path, path, count * sizeof(*path));
	Recess_route.start_room = buddy->segnum;
	Recess_route.buddy_signature = buddy->signature;
	Recess_route.count = count;
	Recess_route.index = 0;
	/* For a firing approach, keep the four best fits per room.
	 * Testing every nearby pair can exhaust the shared edge budget
	 * on the first bend. Closing walls need the extra contact poses. */
	Recess_route.pose_limit = closing_wall < 0 ? 4 : RECESS_POSES_PER_ROOM;
	Recess_route.tested_edges = 0;
	Recess_route.phase = RECESS_PATH;
	return 1;
}

static void recess_route_find_target(const object *buddy)
{
	const point_seg *path = Recess_route.path;
	while (Recess_route.target > Recess_route.index) {
		const int i = Recess_route.target;
		/* The descending fallback already tried the preferred entry. */
		if (i == Recess_route.preferred_target && Recess_route.deferred_target < 0) {
			--Recess_route.target;
			continue;
		}
		if ((i + 1 == Recess_route.count || path[i].segnum != path[i - 1].segnum) &&
		    recess_pose_fits(buddy, path[i])) {
			Recess_route.rooms[0] = path[Recess_route.start].segnum;
			Recess_route.room_depth[0] = 0;
			Recess_route.room_count = 1;
			Recess_route.next_room = 0;
			Recess_route.phase = RECESS_ROOMS;
			return;
		}
		--Recess_route.target;
	}
	Recess_route.phase = RECESS_FAILED;
}

/* Try to rejoin after consecutive unusable centers without crossing a
 * different contact trigger. Preserve an authored opening in its original
 * direction when it is already flyable. */
static void recess_route_begin_window(const object *buddy)
{
	int crossing = -1;
	const point_seg *path = Recess_route.path;
	const int index = Recess_route.index;
	int start = index;
	while (start && index - start < 12 && !recess_pose_fits(buddy, path[start]))
		--start;
	Recess_route.start = start;
	Recess_route.contact = (recess_route_contact) { -1, -1 };
	int limit = start;
	const int lookahead = Recess_route.closing_wall < 0 ? RECESS_WINDOW_POINTS : 7;
	while (limit + 1 < Recess_route.count && limit < index + lookahead) {
		const int from = path[limit].segnum, to = path[limit + 1].segnum;
		if (!recess_face_open(from, to, Recess_route.contact)) {
			if (Recess_route.contact.from >= 0 || !recess_retained_contact(from, to))
				break;
			Recess_route.contact = (recess_route_contact) { from, to };
			crossing = limit;
		}
		++limit;
	}
	/* A firing approach must retain the upcoming opening. Try the first
	 * usable room entry beyond it before searching across another bend.
	 * Keep the original long rejoin as a fallback. */
	Recess_route.preferred_target = Recess_route.deferred_target = -1;
	if (Recess_route.closing_wall < 0 && crossing >= index) {
		for (int i = crossing + 2; i < limit; ++i) {
			if (path[i].segnum == path[i - 1].segnum || !recess_pose_fits(buddy, path[i]))
				continue;
			Recess_route.preferred_target = i;
			Recess_route.deferred_target = limit;
			limit = i;
			break;
		}
	}
	Recess_route.target = limit;
	recess_route_find_target(buddy);
}

static void recess_route_visit_room(void)
{
	const int index = Recess_route.next_room++;
	const int room = Recess_route.rooms[index];
	const int depth = Recess_route.room_depth[index];
	if (depth < RECESS_WINDOW_HOPS)
		for (int side = 0; side < MAX_SIDES_PER_SEGMENT && Recess_route.room_count < RECESS_ROOM_CAPACITY; ++side) {
			const int child = Segments[room].children[side];
			if (child < 0 || !recess_face_open(room, child, Recess_route.contact))
				continue;
			int n = 0;
			while (n < Recess_route.room_count && Recess_route.rooms[n] != child)
				++n;
			if (n == Recess_route.room_count) {
				Recess_route.rooms[n] = child;
				Recess_route.room_depth[n] = depth + 1;
				++Recess_route.room_count;
			}
		}
	if (Recess_route.next_room == Recess_route.room_count) {
		Recess_route.nodes[0] = (recess_route_node) { Recess_route.path[Recess_route.start], 0, 0 };
		Recess_route.nodes[1] = (recess_route_node) { Recess_route.path[Recess_route.target], -1, 0 };
		/* Reserve slots in discovery order. Fit a room's candidate poses
		 * only when an edge can reach it, preserving queue tie breaks. */
		Recess_route.node_count = 2 + Recess_route.room_count * Recess_route.pose_limit;
		memset(Recess_route.sampled, -1, sizeof(Recess_route.sampled));
		Recess_route.queued[0] = 0;
		Recess_route.queue_count = 1;
		Recess_route.queue_head = Recess_route.edge = 0;
		Recess_route.phase = RECESS_NODES;
	}
}

static void recess_rank_pose(const object *buddy, point_seg pose, point_seg best[], fix64 costs[], int *count)
{
	const int limit = Recess_route.pose_limit;
	const fix64 cost = (fix64) vm_vec_dist_quick(&Recess_route.nodes[0].pose.point, &pose.point) +
	                   vm_vec_dist_quick(&pose.point, &Recess_route.nodes[1].pose.point);
	if (*count == limit && cost >= costs[*count - 1])
		return;
	for (int i = 0; i < *count; ++i)
		if (costs[i] == cost && best[i].point.x == pose.point.x &&
		    best[i].point.y == pose.point.y && best[i].point.z == pose.point.z)
			return;
	if (!recess_pose_fits(buddy, pose))
		return;
	int index = min(*count, limit - 1);
	while (index > 0 && cost < costs[index - 1]) {
		best[index] = best[index - 1];
		costs[index] = costs[index - 1];
		--index;
	}
	best[index] = pose;
	costs[index] = cost;
	if (*count < limit)
		++*count;
}

static void recess_sample_shallow_face(const object *buddy, int room, int side, const vms_vector *center)
{
	const segment *cell = &Segments[room];
	const vms_vector *corner[4];
	for (int i = 0; i < 4; ++i)
		corner[i] = &Vertices[cell->verts[Side_to_verts[side][i]]];
	vms_vector near, far;
	vm_vec_sub(&near, corner[1], corner[0]);
	vm_vec_sub(&far, corner[2], corner[3]);
	const fix offsets[] = { F1_0 / 8, F1_0 / 4, F1_0 / 2, F1_0 * 3 / 4, F1_0 * 7 / 8 };
	const fix depths[] = { F1_0 / 16, F1_0 * 3 / 16, F1_0 * 3 / 8, F1_0 * 5 / 8 };
	for (int x = 0; x < 5; ++x) {
		vms_vector left, right, horizontal;
		vm_vec_scale_add(&left, corner[0], &near, offsets[x]);
		vm_vec_scale_add(&right, corner[3], &far, offsets[x]);
		vm_vec_sub(&horizontal, &right, &left);
		for (int y = 0; y < 5; ++y) {
			vms_vector surface, depth;
			vm_vec_scale_add(&surface, &left, &horizontal, offsets[y]);
			vm_vec_sub(&depth, center, &surface);
			for (int j = 0; j < 4; ++j) {
				point_seg pose = { room };
				vm_vec_scale_add(&pose.point, &surface, &depth, depths[j]);
				recess_rank_pose(buddy, pose, Recess_route.poses, Recess_route.pose_costs, &Recess_route.pose_count);
			}
		}
	}
}

static void recess_route_sample_face(const object *buddy)
{
	const int room = Recess_route.rooms[Recess_route.pose_room];
	point_seg *best = Recess_route.poses;
	fix64 *costs = Recess_route.pose_costs;
	int *count = &Recess_route.pose_count;
	vms_vector center;
	compute_segment_center(&center, &Segments[room]);
	if (Recess_route.pose_side == 0) {
		recess_rank_pose(buddy, (point_seg) { room, center }, best, costs, count);
		if (Recess_route.closing_wall >= 0) {
			for (int i = Recess_route.start; i <= Recess_route.target; ++i)
				if (Recess_route.path[i].segnum == room)
					recess_rank_pose(buddy, Recess_route.path[i], best, costs, count);
		}
	}
	while (Recess_route.pose_side < MAX_SIDES_PER_SEGMENT) {
		const int side = Recess_route.pose_side++;
		const int child = Segments[room].children[side];
		if (child < 0 || (!recess_face_open(room, child, Recess_route.contact) &&
		                  !recess_face_open(child, room, Recess_route.contact)))
			continue;
		vms_vector face, surface[9];
		compute_center_point_on_side(&face, &Segments[room], side);
		surface[0] = face;
		for (int i = 0; i < 4; ++i) {
			const vms_vector *corner = &Vertices[Segments[room].verts[Side_to_verts[side][i]]];
			const vms_vector *next = &Vertices[Segments[room].verts[Side_to_verts[side][(i + 1) % 4]]];
			vms_vector edge;
			vm_vec_avg(&edge, corner, next);
			vm_vec_avg(&surface[1 + 2 * i], &face, corner);
			vm_vec_avg(&surface[2 + 2 * i], &face, &edge);
		}
		const fix depths[] = { F1_0 / 8, F1_0 / 4, F1_0 / 2, F1_0 * 3 / 4 };
		for (int i = 0; i < 9; ++i) {
			vms_vector offset;
			vm_vec_sub(&offset, &center, &surface[i]);
			for (int j = 0; j < 4; ++j) {
				point_seg pose = { room };
				vm_vec_scale_add(&pose.point, &surface[i], &offset, depths[j]);
				recess_rank_pose(buddy, pose, best, costs, count);
			}
		}
		if (Recess_route.closing_wall >= 0 &&
		    (room == Recess_route.contact.from || room == Recess_route.contact.to ||
		     child == Recess_route.contact.from || child == Recess_route.contact.to))
			recess_sample_shallow_face(buddy, room, side, &center);
		return;
	}
	const int first = 2 + Recess_route.pose_room * Recess_route.pose_limit;
	for (int i = 0; i < *count; ++i)
		Recess_route.nodes[first + i] = (recess_route_node) { best[i], -1, 0 };
	Recess_route.sampled[Recess_route.pose_room] = *count;
	Recess_route.phase = RECESS_NODES;
}

static int recess_route_join(void)
{
	point_seg replacement[RECESS_PATH_CAPACITY];
	int count = 0;
	const recess_route_contact contact = Recess_route.contact;
	int includes_contact = contact.from < 0;
	for (int n = 1; n && count < RECESS_PATH_CAPACITY; n = Recess_route.nodes[n].parent) {
		const point_seg from = Recess_route.nodes[Recess_route.nodes[n].parent].pose;
		const point_seg to = Recess_route.nodes[n].pose;
		const int mid = recess_route_intermediate(from.segnum, to.segnum);
		includes_contact |= (from.segnum == contact.from && (to.segnum == contact.to || mid == contact.to)) ||
		                    (mid == contact.from && to.segnum == contact.to);
		replacement[count++] = to;
	}
	const int start = Recess_route.start, target = Recess_route.target;
	const int length = Recess_route.count + count - (target - start);
	if (!includes_contact || count == RECESS_PATH_CAPACITY || length > RECESS_PATH_CAPACITY)
		return 0;
	point_seg *path = Recess_route.path;
	memmove(path + start + count + 1, path + target + 1, (Recess_route.count - target - 1) * sizeof(*path));
	for (int i = 0; i < count; ++i)
		path[start + 1 + i] = replacement[count - i - 1];
	Recess_route.count = length;
	Recess_route.index = start + count;
	Recess_route.phase = RECESS_PATH;
	return 1;
}

static fix64 recess_route_priority(int index)
{
	const recess_route_node *node = &Recess_route.nodes[index];
	return (fix64) vm_vec_dist_quick(&node->pose.point, &Recess_route.nodes[1].pose.point) +
	       node->depth * i2f(2);
}

static void recess_next_target(const object *buddy)
{
	if (Recess_route.deferred_target >= 0) {
		Recess_route.target = Recess_route.deferred_target;
		Recess_route.deferred_target = -1;
	} else
		--Recess_route.target;
	recess_route_find_target(buddy);
}

static void recess_route_visit_edge(const object *buddy)
{
	const int head = Recess_route.queue_head;
	if (head >= Recess_route.queue_count) {
		recess_next_target(buddy);
		return;
	}
	if (Recess_route.edge == 0) {
		int best = head;
		for (int i = head + 1; i < Recess_route.queue_count; ++i)
			if (recess_route_priority(Recess_route.queued[i]) < recess_route_priority(Recess_route.queued[best]))
				best = i;
		const short index = Recess_route.queued[head];
		Recess_route.queued[head] = Recess_route.queued[best];
		Recess_route.queued[best] = index;
		Recess_route.edge = 1;
	}
	const int index = Recess_route.queued[head];
	const recess_route_node *from = &Recess_route.nodes[index];
	while (Recess_route.edge < Recess_route.node_count) {
		if (Recess_route.edge >= 2) {
			const int limit = Recess_route.pose_limit;
			const int room = (Recess_route.edge - 2) / limit;
			const int slot = (Recess_route.edge - 2) % limit;
			const int count = Recess_route.sampled[room];
			if (slot == 0 && count != 0 && recess_route_intermediate(from->pose.segnum, Recess_route.rooms[room]) < -1) {
				Recess_route.edge += limit;
				continue;
			}
			if (count < 0) {
				Recess_route.pose_room = room;
				Recess_route.pose_side = Recess_route.pose_count = 0;
				Recess_route.phase = RECESS_POSES;
				return;
			}
			if (slot >= count) {
				Recess_route.edge += limit - slot;
				continue;
			}
		}
		const int next = Recess_route.edge++;
		recess_route_node *to = &Recess_route.nodes[next];
		if (to->parent >= 0 || vm_vec_dist_quick(&from->pose.point, &to->pose.point) > i2f(100))
			continue;
		const int through = recess_route_intermediate(from->pose.segnum, to->pose.segnum);
		if (through < -1)
			continue;
		if (Recess_route.tested_edges++ >= RECESS_EDGE_LIMIT) {
			Recess_route.phase = RECESS_FAILED;
			return;
		}
		if (!recess_path_leg(buddy, from->pose, to->pose, through, 1))
			return;
		to->parent = index;
		to->depth = from->depth + 1;
		if (next == 1) {
			if (!recess_route_join())
				recess_next_target(buddy);
		} else
			Recess_route.queued[Recess_route.queue_count++] = next;
		return;
	}
	Recess_route.edge = 0;
	++Recess_route.queue_head;
}

int guidebot_recess_path_step(const object *buddy, unsigned int work)
{
	if (!buddy || !ConsoleObject || Recess_route.buddy_signature != buddy->signature ||
	    Recess_route.start_room != buddy->segnum || Recess_route.start_room != ConsoleObject->segnum)
		return -1;
	while (work--) {
		switch (Recess_route.phase) {
			case RECESS_PATH:
				if (Recess_route.index + 1 == Recess_route.count) {
					Recess_route.phase = RECESS_DONE;
					break;
				}
				if (recess_path_leg(buddy, Recess_route.path[Recess_route.index],
				                    Recess_route.path[Recess_route.index + 1], -1, 0))
					++Recess_route.index;
				else
					recess_route_begin_window(buddy);
				break;
			case RECESS_ROOMS:
				recess_route_visit_room();
				break;
			case RECESS_POSES:
				recess_route_sample_face(buddy);
				break;
			case RECESS_NODES:
				recess_route_visit_edge(buddy);
				break;
			case RECESS_DONE:
				if (!recess_native_leg(ConsoleObject, (point_seg) { ConsoleObject->segnum, ConsoleObject->pos },
				                       Recess_route.path[0], -1, 1) ||
				    !recess_native_leg(buddy, (point_seg) { buddy->segnum, buddy->pos }, Recess_route.path[0], -1, 1)) {
					Recess_route.phase = RECESS_FAILED;
					return -1;
				}
				return Recess_route.count;
			default:
				return -1;
		}
	}
	return 0;
}

int guidebot_recess_path_copy(point_seg *path, int capacity)
{
	if (!path || Recess_route.phase != RECESS_DONE || capacity < Recess_route.count)
		return 0;
	memcpy(path, Recess_route.path, Recess_route.count * sizeof(*path));
	return Recess_route.count;
}

int guidebot_recess_path_copy_current(const object *buddy, point_seg *path, int capacity)
{
	if (!buddy || !ConsoleObject || !path || Recess_route.phase != RECESS_DONE ||
	    buddy->signature != Recess_route.buddy_signature)
		return 0;
	const point_seg pilot = { ConsoleObject->segnum, ConsoleObject->pos };
	const point_seg companion = { buddy->segnum, buddy->pos };
	const recess_route_contact no_contact = { -1, -1 };
	int at_room = 0;
	for (int i = 0; i < Recess_route.count; ++i) {
		const point_seg join = Recess_route.path[i];
		const int count = Recess_route.count - i;
		/* Resume in the player's actual room. A shortcut can skip an
		 * authored contact that has not happened yet. */
		if (join.segnum != pilot.segnum) {
			if (at_room)
				break;
			continue;
		}
		at_room = 1;
		if (count > capacity ||
		    !recess_face_open(companion.segnum, join.segnum, no_contact))
			continue;
		if (recess_native_leg(ConsoleObject, pilot, join, -1, 1) &&
		    recess_native_leg(buddy, companion, join, -1, 1)) {
			memcpy(path, Recess_route.path + i, count * sizeof(*path));
			return count;
		}
	}
	return 0;
}

static int find_recovery_waypoint(const object *objp, int segnum,
                                  const vms_vector *to, vms_vector *result)
{
	vms_vector center;
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	int rejected_fit = 0, rejected_near = 0, rejected_incoming = 0, rejected_outgoing = 0;
	static fix64 last_diagnostic;
#endif
	if (segnum < 0 || segnum > Highest_segment_index)
		return 0;
	compute_segment_center(&center, &Segments[segnum]);
	for (int sample = 0; sample < 67; ++sample) {
		vms_vector point = recovery_sample(segnum, &center, sample);
		if (!recovery_point_fits(objp, segnum, &point)) {
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			++rejected_fit;
#endif
			continue;
		}
		if (vm_vec_dist(&objp->pos, &point) <= F1_0) {
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			++rejected_near;
#endif
			continue;
		}
		if (!recovery_leg_clear(objp, &objp->pos, objp->segnum, &point)) {
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			++rejected_incoming;
#endif
			continue;
		}
		if (!recovery_leg_clear(objp, &point, segnum, to)) {
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			++rejected_outgoing;
#endif
			continue;
		}
		*result = point;
		return 1;
	}
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	/* Host route diagnostics retain the original collision-query sequence */
	if (GameTime64 < last_diagnostic || GameTime64 - last_diagnostic >= F1_0) {
		last_diagnostic = GameTime64;
		fprintf(stderr, "ROUTE-CONFIRM recovery samples actor_seg=%d sample_seg=%d path_index=%d fit=%d near=%d incoming=%d outgoing=%d actor=(%d,%d,%d) goal=(%d,%d,%d)\n",
		        objp->segnum, segnum, objp->ctype.ai_info.cur_path_index,
		        rejected_fit, rejected_near, rejected_incoming, rejected_outgoing,
		        objp->pos.x, objp->pos.y, objp->pos.z, to->x, to->y, to->z);
	}
#endif
	return 0;
}

/* A thin tapered connector can have an unoccupiable center. Replace only an
 * invalid intermediate point, proving the approach and unchanged continuation */
static int repair_recovery_waypoint(object *objp, vms_vector *goal_point,
                                    vms_vector *approach)
{
	ai_static *aip = &objp->ctype.ai_info;
	const int next = aip->cur_path_index + aip->PATH_DIR;
	if (next < 0 || next >= aip->path_length)
		return 0;
	point_seg *waypoint = &Point_segs[aip->hide_index + aip->cur_path_index];
	const int segnum = waypoint->segnum;
	if (segnum < 0 || segnum > Highest_segment_index ||
	    recovery_point_fits(objp, segnum, &waypoint->point))
		return 0;
	vms_vector center;
	compute_segment_center(&center, &Segments[segnum]);
	for (int sample = 0; sample < 67; ++sample) {
		vms_vector point = recovery_sample(segnum, &center, sample);
		if (!recovery_point_fits(objp, segnum, &point) ||
		    !recovery_leg_clear(objp, &point, segnum, &Point_segs[aip->hide_index + next].point) ||
		    !find_recovery_waypoint(objp, objp->segnum, &point, approach))
			continue;
		waypoint->point = *goal_point = point;
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		fprintf(stderr, "ROUTE-CONFIRM repair tapered waypoint actor_seg=%d waypoint_seg=%d path_index=%d\n",
		        objp->segnum, segnum, aip->cur_path_index);
#endif
		return 1;
	}
	return 0;
}

/* A failed approach is not proof that the objective is unreachable. Try a
 * different topological route, preserving the goal and trigger exclusions */
static int recover_alternate_path(object *objp, vms_vector *goal_point)
{
	ai_static *aip = &objp->ctype.ai_info;
	ai_local *ailp = &Ai_local_info[objp - Objects];
	const int used = (int) (Point_segs_free_ptr - Point_segs);
	const int depth = Max_escort_length;
	int next_seg = -1;
	unsigned int rng, rng_calls;
	if (aip->PATH_DIR != 1 || aip->hide_index < 0 || aip->path_length <= 1 ||
	    aip->cur_path_index < 0 || aip->cur_path_index >= aip->path_length ||
	    aip->hide_index + aip->path_length > used || depth <= 0 ||
	    depth > MAX_SEGMENTS || used + 2 * (depth + 2) + 2 * MAX_PATH_LENGTH > MAX_POINT_SEGS / 2)
		return 0;
	for (int i = aip->cur_path_index; i < aip->path_length; ++i) {
		next_seg = Point_segs[aip->hide_index + i].segnum;
		if (next_seg != objp->segnum)
			break;
	}
	if (next_seg < 0 || next_seg > Highest_segment_index || next_seg == objp->segnum)
		return 0;
	const int side = find_connect_side(&Segments[next_seg], &Segments[objp->segnum]);
	/* Only reconsider a presently open portal, never bypass a closed door */
	if (side < 0 || !(WALL_IS_DOORWAY(&Segments[objp->segnum], side) & WID_FLY_FLAG))
		return 0;
	const int goal = Point_segs[aip->hide_index + aip->path_length - 1].segnum;
	if (goal < 0 || goal > Highest_segment_index || goal == objp->segnum || !d_rand_get_state(&rng))
		return 0;
	const ai_static saved_ai = *aip;
	const ai_local saved_local = *ailp;
	const int already_blocked = guidebot_route_recovery_edge_blocked(objp, goal, objp->segnum, next_seg);
	const int saved_edges = recovery_edge_count;
	if (recovery_edge_count < MAX_FAILED_RECOVERY_EDGES && !already_blocked) {
		recovery_edges[recovery_edge_count][0] = objp->segnum;
		recovery_edges[recovery_edge_count++][1] = next_seg;
	}
	rng_calls = d_rand_get_call_count();
	/* Leave enough room for all safety points below the GC threshold. This
	 * keeps the original path intact until the replacement is accepted */
	int accepted = create_path_to_segment_avoiding_edges(objp, goal, depth, 1,
	                                                     objp->segnum, next_seg, -1, -1);
	for (int i = 1; accepted && i < aip->path_length; ++i) {
		const int from = Point_segs[aip->hide_index + i - 1].segnum;
		const int to = Point_segs[aip->hide_index + i].segnum;
		const int avoid_from[2] = { Escort_route_avoid_from_seg, Escort_route_avoid_from_seg2 };
		const int avoid_to[2] = { Escort_route_avoid_seg, Escort_route_avoid_seg2 };
		for (int edge = 0; edge < 2; ++edge)
			if ((from == avoid_from[edge] && to == avoid_to[edge]) ||
			    (to == avoid_from[edge] && from == avoid_to[edge]))
				accepted = 0;
	}
	if (!accepted) {
		recovery_edge_count = saved_edges;
		*aip = saved_ai;
		*ailp = saved_local;
		Point_segs_free_ptr = Point_segs + used;
		d_rand_set_state(rng);
		d_rand_set_call_count(rng_calls);
		return 0;
	}
	*goal_point = Point_segs[aip->hide_index].point;
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	fprintf(stderr, "ROUTE-CONFIRM recover alternate actor_seg=%d avoided_seg=%d goal=%d points=%d\n",
	        objp->segnum, next_seg, goal, aip->path_length);
#endif
	return 1;
}

/* Finish a skipped clear approach after a sustained stall at a portal rim
 * Keep the cursor and full collision radius; do not switch back mid-approach */
void guidebot_route_recover_approach(object *objp, vms_vector *goal_point)
{
	ai_static *aip = &objp->ctype.ai_info;
	static int recovery_signature, recovery_path, recovery_index;
	static fix64 recovery_time;
	static vms_vector recovery_last_pos, recovery_point;
	static fix still_time, progress_time, best_distance;
	static vms_vector progress_goal;
	static int recovering;
	const fix64 elapsed = GameTime64 - recovery_time;
	const fix distance = vm_vec_dist(&objp->pos, goal_point);
	if (recovery_signature != objp->signature || recovery_path != aip->hide_index ||
	    recovery_index != aip->cur_path_index || elapsed <= 0 || elapsed > F1_0 / 4) {
		still_time = 0;
		recovering = 0;
		precise_recovery = 0;
		progress_time = 0;
		best_distance = distance;
	} else if (vm_vec_dist(&objp->pos, &recovery_last_pos) <= F1_0 / 64)
		still_time = min(F1_0, still_time + (fix) elapsed);
	else
		still_time = 0;
	if (progress_goal.x != goal_point->x || progress_goal.y != goal_point->y ||
	    progress_goal.z != goal_point->z || distance < best_distance - F1_0 / 64) {
		progress_time = 0;
		best_distance = distance;
	} else if (elapsed > 0 && elapsed <= F1_0 / 4)
		progress_time = min(F1_0, progress_time + (fix) elapsed);
	progress_goal = *goal_point;
	recovery_signature = objp->signature;
	recovery_path = aip->hide_index;
	recovery_index = aip->cur_path_index;
	recovery_time = GameTime64;
	recovery_last_pos = objp->pos;
	if (!recovering && still_time >= F1_0 / 4) {
		const int previous = aip->cur_path_index - aip->PATH_DIR;
		if (previous >= 0 && previous < aip->path_length) {
			const point_seg *approach = &Point_segs[aip->hide_index + previous];
			if (approach->segnum >= 0 && approach->segnum <= Highest_segment_index &&
			    (approach->segnum == objp->segnum ||
			     find_connect_side(&Segments[approach->segnum], &Segments[objp->segnum]) >= 0) &&
			    vm_vec_dist(&objp->pos, &approach->point) > F1_0 &&
			    guidebot_route_waypoint_leg_clear(objp, &objp->pos, objp->segnum, &approach->point)) {
				recovery_point = approach->point;
				recovering = 1;
				vm_vec_zero(&objp->mtype.phys_info.velocity);
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
				fprintf(stderr, "ROUTE-CONFIRM recover approach actor_seg=%d approach_seg=%d path_index=%d\n",
				        objp->segnum, approach->segnum, aip->cur_path_index);
#endif
			}
		}
	}
	/* A portal can require an off-center approach even when both waypoints
	 * are occupiable. A long sweep can miss a rim hit by short movement steps;
	 * use the same stepped check that validates the replacement legs */
	if (!recovering && progress_time >= F1_0 / 4 &&
	    !recovery_leg_clear(objp, &objp->pos, objp->segnum, goal_point)) {
		const int previous = aip->cur_path_index - aip->PATH_DIR;
		const int segments[2] = { previous >= 0 && previous < aip->path_length ? Point_segs[aip->hide_index + previous].segnum : -1,
			                      objp->segnum };
		for (int candidate = 0; candidate < 2 && !recovering; ++candidate) {
			const int segnum = segments[candidate];
			vms_vector center;
			if (segnum < 0 || segnum > Highest_segment_index ||
			    (candidate && segnum == segments[0]) ||
			    (segnum != objp->segnum && find_connect_side(&Segments[segnum], &Segments[objp->segnum]) < 0))
				continue;
			if (find_recovery_waypoint(objp, segnum, goal_point, &center)) {
				recovery_point = precise_recovery_point = center;
				precise_recovery = recovering = 1;
				vm_vec_zero(&objp->mtype.phys_info.velocity);
#if defined(DXX_GUIDEBOT_ROUTE_PLANNER)
				fprintf(stderr, "ROUTE-CONFIRM recover portal actor_seg=%d approach_seg=%d path_index=%d\n",
				        objp->segnum, segnum, aip->cur_path_index);
#endif
			}
		}
	}
	if (!recovering && progress_time >= F1_0 &&
	    !recovery_leg_clear(objp, &objp->pos, objp->segnum, goal_point)) {
		progress_time = 0;
		if (recover_alternate_path(objp, goal_point)) {
			precise_recovery = 0;
			return;
		}
		if (repair_recovery_waypoint(objp, goal_point, &recovery_point)) {
			precise_recovery_point = recovery_point;
			precise_recovery = recovering = 1;
			vm_vec_zero(&objp->mtype.phys_info.velocity);
		}
	}
	if (recovering) {
		if (vm_vec_dist(&objp->pos, &recovery_point) <= (precise_recovery ? F1_0 / 32 : F1_0 / 2) ||
		    !guidebot_route_waypoint_leg_clear(objp, &objp->pos, objp->segnum, &recovery_point)) {
			if (precise_recovery)
				vm_vec_zero(&objp->mtype.phys_info.velocity);
			recovering = precise_recovery = 0;
			progress_time = 0;
			best_distance = distance;
		} else
			*goal_point = recovery_point;
	}
}
/* Approach recovery needs accurate arrival instead of blended momentum
 * Bound travel to half the remaining distance, including the 2x sim speed cap */
int guidebot_route_steer_approach(const object *objp, const vms_vector *goal_point,
                                  vms_vector *velocity)
{
	vms_vector direction;
	fix distance, speed;
	if (!precise_recovery || FrameTime <= 0 ||
	    goal_point->x != precise_recovery_point.x ||
	    goal_point->y != precise_recovery_point.y ||
	    goal_point->z != precise_recovery_point.z ||
	    !guidebot_route_waypoint_leg_clear(objp, &objp->pos, objp->segnum, &precise_recovery_point))
		return 0;
	distance = vm_vec_normalized_dir(&direction, &precise_recovery_point, &objp->pos);
	speed = min(vm_vec_mag(velocity), fixdiv(distance, FrameTime * 2));
	vm_vec_copy_scale(velocity, &direction, speed);
	return 1;
}
#endif
