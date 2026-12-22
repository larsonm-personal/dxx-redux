/*
THE COMPUTER CODE CONTAINED HEREIN IS THE SOLE PROPERTY OF PARALLAX
SOFTWARE CORPORATION ("PARALLAX").  PARALLAX, IN DISTRIBUTING THE CODE TO
END-USERS, AND SUBJECT TO ALL OF THE TERMS AND CONDITIONS HEREIN, GRANTS A
ROYALTY-FREE, PERPETUAL LICENSE TO SUCH END-USERS FOR USE BY SUCH END-USERS
IN USING, DISPLAYING,  AND CREATING DERIVATIVE WORKS THEREOF, SO LONG AS
SUCH USE, DISPLAY OR CREATION IS FOR NON-COMMERCIAL, ROYALTY OR REVENUE
FREE PURPOSES.  IN NO EVENT SHALL THE END-USER USE THE COMPUTER CODE
CONTAINED HEREIN FOR REVENUE-BEARING PURPOSES.  THE END-USER UNDERSTANDS
AND AGREES TO THE TERMS HEREIN AND ACCEPTS THE SAME BY USE OF THIS FILE.
COPYRIGHT 1993-1999 PARALLAX SOFTWARE CORPORATION.  ALL RIGHTS RESERVED.
*/

/*
 *
 * AI path forming stuff.
 *
 */

#include <stdio.h>		//	for printf()
#include <stdlib.h>		// for d_rand() and qsort()
#include <string.h>		// for memset()
#include "u_mem.h"

#include "inferno.h"
#include "console.h"
#include "3d.h"

#include "object.h"
#include "dxxerror.h"
#include "ai.h"
#include "robot.h"
#include "fvi.h"
#include "physics.h"
#include "wall.h"
#ifdef EDITOR
#include "editor/editor.h"
#include "editor/esegment.h"
#endif
#include "player.h"
#include "fireball.h"
#include "game.h"
#include "deterministic_math.h"
#include "d1_in_d2/d1_in_d2.h"
#include "d1_in_d2/d1_in_d2_ai.h"
#include "input_demo_hooks.h"
#include "guidebot_routing.h"
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
#include "escort.h"
#include "guidebot_extensions.h"
#include "key.h"
#include "escort_goal_policy.h"
#include "guidebot_route_internal.h"
#include "guidebot_path_recovery.h"
#include "route_collision.h"
#ifdef DXX_XL_RUNTIME
#include "cloak.h"
#include "route_transport.h"
#endif
#include "route_confirmation.h"
#include "secretarea.h"
#include "switch.h"
#endif

#define	PARALLAX	0		//	If !0, then special debugging for Parallax eyes enabled.

//	Length in segments of avoidance path
#define	AVOID_SEG_LENGTH	7

#ifdef NDEBUG
#define	PATH_VALIDATION 0
#else
#define	PATH_VALIDATION 1
#endif

void validate_all_paths(void);
void ai_path_set_orient_and_vel(object *objp, vms_vector* goal_point, int player_visibility, vms_vector *vec_to_player);
void maybe_ai_path_garbage_collect(void);
void ai_path_garbage_collect(void);
#if PATH_VALIDATION
int validate_path(int debug_flag, point_seg* psegs, int num_points);
#endif

//	------------------------------------------------------------------------
void create_random_xlate(sbyte *xt)
{
	int	i;

	for (i=0; i<MAX_SIDES_PER_SEGMENT; i++)
		xt[i] = i;

	for (i=0; i<MAX_SIDES_PER_SEGMENT; i++) {
		// SIM RNG: this shuffles side traversal order and can change live path choice
		int	j = (d_rand()*MAX_SIDES_PER_SEGMENT)/(D_RAND_MAX+1);
		sbyte temp_byte;
		Assert((j >= 0) && (j < MAX_SIDES_PER_SEGMENT));

		temp_byte = xt[j];
		xt[j] = xt[i];
		xt[i] = temp_byte;
	}

}

//	-----------------------------------------------------------------------------------------------------------
/* An almost straight shortcut can clip the inside of a curved tunnel. */
static int guidebot_clips_turn(const vms_vector *point, int segnum, int neighbor, fix radius)
{
	const segmasks mask = get_seg_masks(point, segnum, radius, __FILE__, __LINE__);
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int child = Segments[segnum].children[side];
		if (!(mask.sidemask & (1 << side)) || child == neighbor)
			continue;
		/* A neighboring passage can hide the inside edge of a turn.
		 * Keep the crossing when the ship would also enter a third room. */
		if (child == -1 || !mask.centermask)
			return 1;
	}
	return 0;
}

/* Test the midpoint of the shortcut against just the two adjacent rooms. */
static int guidebot_keep_station_crossing(point_seg *crossing, fix radius)
{
	const point_seg *from = crossing - 1, *to = crossing + 1;
	vms_vector mid;
	mid.x = (fix) (((fix64) from->point.x + to->point.x) / 2);
	mid.y = (fix) (((fix64) from->point.y + to->point.y) / 2);
	mid.z = (fix) (((fix64) from->point.z + to->point.z) / 2);
	if (!guidebot_clips_turn(&mid, from->segnum, to->segnum, radius) &&
	    !guidebot_clips_turn(&mid, to->segnum, from->segnum, radius))
		return 0;

	const int side = find_connect_side(&Segments[to->segnum], &Segments[from->segnum]);
	if (side >= 0) {
		/* Step just inside the receiving room. Extending the incoming
		 * direction past the opening can cut the inside of the turn. */
		vms_vector mouth, offset, point;
		compute_center_point_on_side(&mouth, &Segments[from->segnum], side);
		vm_vec_sub(&offset, &to->point, &mouth);
		vm_vec_scale_add(&point, &mouth, &offset, F1_0 / 64);
		if (!get_seg_masks(&point, to->segnum, 0, __FILE__, __LINE__).centermask)
			crossing->point = point;
	}
	return 1;
}

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
static int guidebot_open_link(int room, int child);
static int guidebot_shaft(const object *objp, int room, int entry, point_seg *out, guidebot_shaft_list *passages);
static int guidebot_object_order(void);

/* At a skewed opening, the trailing edge of the hull may still
 * touch rock in the first room well after the midpoint. Keep the
 * crossing only if the shortcut fails and both new legs are clear. */
static int guidebot_keep_lip(const object *objp, point_seg *p, fix radius)
{
	const int from = p[-1].segnum, room = p[1].segnum;
	if (!guidebot_object_order() || p->segnum != room || guidebot_open_link(from, room) < 0 ||
	    get_seg_masks(&p[1].point, room, radius, __FILE__, __LINE__).sidemask)
		return 0;
	vms_vector q, delta;
	vm_vec_sub(&delta, &p[1].point, &p[-1].point);
	vm_vec_scale_add(&q, &p[-1].point, &delta, 3 * F1_0 / 4);
	if (!guidebot_clips_turn(&q, from, room, radius) ||
	    guidebot_route_waypoint_leg_clear(objp, &p[-1].point, from, &p[1].point))
		return 0;
	point_seg turn[3] = { p[-1], *p, p[1] };
	const int entry = guidebot_open_link(room, from);
	compute_center_point_on_side(&q, &Segments[room], entry);
	vm_vec_sub(&delta, &p[1].point, &q);
	vm_vec_scale_add(&turn[1].point, &q, &delta, F1_0 / 64);
	if (!guidebot_route_legs_clear(objp, turn, 3))
		return 0;
	p->point = turn[1].point;
	return 1;
}
#endif

/* Expand backwards to leave room for a crossing between each pair.
 * Only requested GuideBot paths supply a hull radius. */
static void insert_center_points(const object *objp, point_seg *psegs, int *num_points, fix radius, int has_shaft)
{
	int	i, j, last_point;
	int	count=*num_points;

	last_point = *num_points-1;

	for (i=last_point; i>0; i--) {
		int			connect_side, temp_segnum;
		vms_vector	center_point, new_point;

		psegs[2*i] = psegs[i];
		connect_side = find_connect_side(&Segments[psegs[i].segnum], &Segments[psegs[i-1].segnum]);
		Assert(connect_side != -1);	//	Impossible!  These two segments must be connected, they were created by create_path_points (which was created by mk!)
		if (connect_side == -1)			//	Try to blow past the assert, this should at least prevent a hang.
			connect_side = 0;
		compute_center_point_on_side(&center_point, &Segments[psegs[i-1].segnum], connect_side);
		vm_vec_sub(&new_point, &psegs[i-1].point, &center_point);
		new_point.x /= 16;
		new_point.y /= 16;
		new_point.z /= 16;
		vm_vec_sub(&psegs[2*i-1].point, &center_point, &new_point);
		psegs[2*i-1].segnum = psegs[2*i].segnum;
		if (radius) {
			/* A skewed face can place the nominal crossing back in the
			 * room we just left. Keep its assigned owner and move inward. */
			point_seg *crossing = &psegs[2*i-1];
			point_seg *from = &psegs[i-1];
			const segmasks masks = get_seg_masks(&from->point, from->segnum, radius, __FILE__, __LINE__);
			/* A folded cell can place the vertex average outside its
			 * own faces. Try a short move toward each face in turn. */
			if (i > 1 && masks.centermask) {
				for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
					vms_vector mouth, offset, point;
					compute_center_point_on_side(&mouth, &Segments[from->segnum], side);
					vm_vec_sub(&offset, &mouth, &from->point);
					vm_vec_scale_add(&point, &from->point, &offset, F1_0 / 2);
					if (!get_seg_masks(&point, from->segnum, 0, __FILE__, __LINE__).centermask) {
						from->point = point;
						break;
					}
				}
			}
			/* When the hull spans both openings in a thin cell, extending
			 * the incoming vector can put the exit point against its lip. */
			const int opposite = Side_opposite[connect_side];
			if (i > 1 && Segments[from->segnum].children[opposite] == psegs[i-2].segnum &&
			    (masks.sidemask & (1 << connect_side)) && (masks.sidemask & (1 << opposite))) {
				vms_vector offset;
				vm_vec_sub(&offset, &psegs[2*i].point, &center_point);
				vm_vec_scale_add(&crossing->point, &center_point, &offset, F1_0 / 4);
			}
			if (get_seg_masks(&crossing->point, crossing->segnum, 0, __FILE__, __LINE__).centermask) {
				vms_vector offset;
				vm_vec_sub(&offset, &psegs[2*i].point, &crossing->point);
				vm_vec_scale_add2(&crossing->point, &offset, F1_0 / 4);
				if (get_seg_masks(&crossing->point, crossing->segnum, 0, __FILE__, __LINE__).centermask)
					crossing->segnum = -1;
			}
		} else {
			temp_segnum = find_point_seg(&psegs[2*i-1].point, psegs[2*i].segnum);
			if (temp_segnum == -1)
				psegs[2*i-1].point = center_point;
		}
		count++;
	}

	//	Now, remove unnecessary center points.
	//	A center point is unnecessary if it is close to the line between the two adjacent points.
	//	MK, OPTIMIZE!  Can get away with about half the math since every vector gets computed twice.
	for (i=1; i<count-1; i+=2) {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		if (has_shaft && i + 3 < count) {
			const int shaft = psegs[i+1].segnum;
			const int entry = guidebot_open_link(shaft, psegs[i-1].segnum);
			if (entry >= 0 && Segments[shaft].children[Side_opposite[entry]] == psegs[i+3].segnum &&
			    level_metadata_guidebot_side_excludes_hull(shaft, entry) &&
			    guidebot_shaft(objp, shaft, entry, psegs+i-1, NULL)) {
				i += 2;
				continue;
			}
		}
#endif
		if (psegs[i].segnum == -1)
			continue;
		vms_vector	temp1, temp2;
		fix			dot;

		dot = vm_vec_dot(vm_vec_sub(&temp1, &psegs[i].point, &psegs[i-1].point), vm_vec_sub(&temp2, &psegs[i+1].point, &psegs[i].point));

		const fix product = fixmul(vm_vec_mag(&temp1), vm_vec_mag(&temp2));
		if ((fix64) dot * 9/8 > product &&
		    (!radius || !guidebot_keep_station_crossing(&psegs[i], radius))) {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			if (radius && (fix64) dot * 64 < (fix64) product * 63 &&
			    guidebot_keep_lip(objp, psegs + i, radius))
				continue;
#else
			(void)objp;
			(void)has_shaft;
#endif
			psegs[i].segnum = -1;
		}

	}

	//	Now, scan for points with segnum == -1
	j = 0;
	for (i=0; i<count; i++)
		if (psegs[i].segnum != -1)
			psegs[j++] = psegs[i];

	*num_points = j;
}

#ifdef EDITOR
int	Safety_flag_override = 0;
int	Random_flag_override = 0;
int	Ai_path_debug=0;
#endif

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
/* When an oblique wall clips both approaches to a narrow portal, try
 * one point half a ship radius inside the mouth and half a radius
 * across it, away from the line of approach. Keep both legs clear. */
static void guidebot_try_offset_bend(const object *objp, const point_seg *mid, point_seg *candidate)
{
	const int room = mid->segnum, target = mid[1].segnum;
	if (!ConsoleObject || room < 0 || room > Highest_segment_index || target < 0 || target > Highest_segment_index)
		return;
	segment *seg = &Segments[room];
	const int side = find_connect_side(&Segments[target], seg);
	if (side < 0 || seg->sides[side].type != SIDE_IS_QUAD || !(WALL_IS_DOORWAY(seg, side) & WID_FLY_FLAG))
		return;

	vms_vector mouth, normal, tangent;
	compute_center_point_on_side(&mouth, seg, side);
#ifdef COMPACT_SEGS
	get_side_normal(seg, side, 0, &normal);
#else
	normal = seg->sides[side].normals[0];
#endif
	vm_vec_sub(&tangent, &mouth, &mid->point);
	vm_vec_scale_add2(&tangent, &normal, -vm_vec_dot(&tangent, &normal));
	object probe = { 0 };
	probe.segnum = room;
	probe.size = objp->size > ConsoleObject->size ? objp->size : ConsoleObject->size;
	if (vm_vec_normalize(&tangent) < probe.size)
		return;
	vm_vec_scale_add(&probe.pos, &mouth, &normal, probe.size / 2);
	vm_vec_scale_add2(&probe.pos, &tangent, probe.size / 2);
	if (check_obj_seg(&probe) && !object_intersects_wall(&probe) &&
	    guidebot_route_waypoint_leg_clear(objp, &probe.pos, room, &mid[1].point) &&
	    guidebot_route_waypoint_leg_clear(objp, &mid[-1].point, mid[-1].segnum, &probe.pos))
		candidate->point = probe.pos;
}
#endif

//	-----------------------------------------------------------------------------------------------------------
//	Move points halfway to outside of segment.
static void move_towards_outside(point_seg *psegs, int *num_points, object *objp, int rand_flag, int guidebot_route)
{
	int	i;
	point_seg *new_psegs;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	const int protect_exit_path = guidebot_route && Escort_route_goal.active &&
		Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT &&
		Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_EXIT;
#else
	(void)guidebot_route;
#endif
	// Door-crossing points can expand a 200-segment GuideBot path beyond 200 points
	if (*num_points <= 2)
		return;
	new_psegs = (point_seg *)d_malloc(sizeof(*new_psegs) * (size_t)*num_points);

	for (i=1; i<*num_points-1; i++) {
		fix			segment_size;
		int			segnum;
		vms_vector	a, b, c, d, e;
		vms_vector	goal_pos;
		int			count;
		int			temp_segnum;

		// -- psegs[i].segnum = find_point_seg(&psegs[i].point, psegs[i].segnum);
		temp_segnum = find_point_seg(&psegs[i].point, psegs[i].segnum);
		// Keep the original waypoint when it cannot be located for smoothing
		// Never propagate the invalid segment sentinel into collision probes
		if (temp_segnum == -1) {
			new_psegs[i] = psegs[i];
			continue;
		}
		psegs[i].segnum = temp_segnum;
		segnum = psegs[i].segnum;

		vm_vec_sub(&a, &psegs[i].point, &psegs[i-1].point);
		vm_vec_sub(&b, &psegs[i+1].point, &psegs[i].point);
		vm_vec_sub(&c, &psegs[i+1].point, &psegs[i-1].point);
		//	I don't think we can use quick version here and this is _very_ rarely called. --MK, 07/03/95
		vm_vec_normalize_quick(&a);
		vm_vec_normalize_quick(&b);
		if (abs(vm_vec_dot(&a, &b)) > 3*F1_0/4 ) {
			if (abs(a.z) < F1_0/2) {
				if (rand_flag) {
					// SIM RNG: this perturbs live path geometry and downstream robot movement
					e.x = (d_rand()-16384)/2;
					e.y = (d_rand()-16384)/2;
					e.z = abs(e.x) + abs(e.y) + 1;
					vm_vec_normalize_quick(&e);
				} else {
					e.x = 0;
					e.y = 0;
					e.z = F1_0;
				}
			} else {
				if (rand_flag) {
					// SIM RNG: this perturbs live path geometry and downstream robot movement
					e.y = (d_rand()-16384)/2;
					e.z = (d_rand()-16384)/2;
					e.x = abs(e.y) + abs(e.z) + 1;
					vm_vec_normalize_quick(&e);
				} else {
					e.x = F1_0;
					e.y = 0;
					e.z = 0;
				}
			}
		} else {
			vm_vec_cross(&d, &a, &b);
			vm_vec_cross(&e, &c, &d);
			vm_vec_normalize_quick(&e);
		}

if (vm_vec_mag_quick(&e) < F1_0/2)
	Int3();

		segment_size = vm_vec_dist_quick(&Vertices[Segments[segnum].verts[0]], &Vertices[Segments[segnum].verts[6]]);
		if (segment_size > F1_0*40)
			segment_size = F1_0*40;

		vm_vec_scale_add(&goal_pos, &psegs[i].point, &e, segment_size/4);

		count = 3;
		while (count) {
			fvi_query	fq;
			fvi_info		hit_data;
			int			hit_type;
	
			fq.p0						= &psegs[i].point;
			fq.startseg				= psegs[i].segnum;
			fq.p1						= &goal_pos;
			fq.rad					= objp->size;
			fq.thisobjnum			= objp-Objects;
			fq.ignore_obj_list	= NULL;
			fq.flags					= 0;
	
			hit_type = find_vector_intersection(&fq, &hit_data);
	
			if (hit_type == HIT_NONE)
				count = 0;
			else {
				if ((count == 3) && (hit_type == HIT_BAD_P0))
					Int3();
				goal_pos.x = (fq.p0->x + hit_data.hit_pnt.x)/2;
				goal_pos.y = (fq.p0->y + hit_data.hit_pnt.y)/2;
				goal_pos.z = (fq.p0->z + hit_data.hit_pnt.z)/2;
				count--;
				if (count == 0) {	//	Couldn't move towards outside, that's ok, sometimes things can't be moved.
					goal_pos = psegs[i].point;
				}
			}
		}

		/* Smoothing must stay in the original cell. Looking for a
		 * different owner can scan the entire mine on a miss. */
		if (!get_seg_masks(&goal_pos, segnum, 0, __FILE__, __LINE__).centermask) {
			new_psegs[i].point = goal_pos;
			new_psegs[i].segnum = segnum;
		} else {
			new_psegs[i].point = psegs[i].point;
			new_psegs[i].segnum = psegs[i].segnum;
		}

	}

	for (i=1; i<*num_points-1; i++) {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		/* The player's ship must fit both legs after smoothing an exit route */
		if (protect_exit_path && !vm_vec_equal(&psegs[i].point, &new_psegs[i].point) &&
		    (!guidebot_route_waypoint_leg_clear(objp, &psegs[i-1].point, psegs[i-1].segnum, &new_psegs[i].point) ||
		     !guidebot_route_waypoint_leg_clear(objp, &new_psegs[i].point, new_psegs[i].segnum, &psegs[i+1].point)))
			continue;
		/* Smoothing the final bend can clip the entrance to a requested
		 * destination. Keep the original point only if both legs fit. */
		if (i == *num_points - 2 && guidebot_route && Escort_route_goal.active &&
		    psegs[i+1].segnum == Escort_route_goal.target_seg &&
		    (Escort_special_goal == ESCORT_GOAL_ENERGYCEN || escort_route_is_object_request(Escort_special_goal)) &&
		    (Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_NONE ||
		     Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY) &&
		    !vm_vec_equal(&psegs[i].point, &new_psegs[i].point) &&
		    !guidebot_route_waypoint_leg_clear(objp, &new_psegs[i].point, new_psegs[i].segnum, &psegs[i+1].point)) {
			if (guidebot_route_waypoint_leg_clear(objp, &psegs[i].point, psegs[i].segnum, &psegs[i+1].point) &&
			    guidebot_route_waypoint_leg_clear(objp, &psegs[i-1].point, psegs[i-1].segnum, &psegs[i].point))
				continue;
			guidebot_try_offset_bend(objp, &psegs[i], &new_psegs[i]);
		}
#endif
		psegs[i] = new_psegs[i];
	}
	d_free(new_psegs);
}


//	-----------------------------------------------------------------------------------------------------------
//	Create a path from objp->pos to the center of end_seg.
//	Return a list of (segment_num, point_locations) at psegs
//	Return number of points in *num_points.
//	if max_depth == -1, then there is no maximum depth.
//	If unable to create path, return -1, else return 0.
//	If random_flag !0, then introduce randomness into path by looking at sides in random order.  This means
//	that a path between two segments won't always be the same, unless it is unique.
//	If safety_flag is set, then additional points are added to "make sure" that points are reachable.  I would
//	like to say that it ensures that the object can move between the points, but that would require knowing what
//	the object is (which isn't passed, right?) and making fvi calls (slow, right?).  So, consider it the more_or_less_safe_flag.
//	If end_seg == -2, then end seg will never be found and this routine will drop out due to depth (probably called by create_n_segment_path).
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
static int guidebot_route_wall_is_passable(void *user, int seg, int side)
{
	(void) user;
	return level_metadata_guidebot_side_passable_current(seg, side);
}

static int guidebot_route_hit_is_closed_trigger_barrier(
	const fvi_info *hit_data)
{
	int trigger_num;
	int wall_num;

	if (!hit_data || hit_data->hit_type != HIT_WALL ||
	    hit_data->hit_side_seg < 0 ||
	    hit_data->hit_side_seg > Highest_segment_index ||
	    hit_data->hit_side < 0 ||
	    hit_data->hit_side >= MAX_SIDES_PER_SEGMENT)
		return 0;
	wall_num = Segments[hit_data->hit_side_seg]
	               .sides[hit_data->hit_side]
	               .wall_num;
	if (wall_num < 0 || wall_num >= Num_walls ||
	    Walls[wall_num].type != WALL_CLOSED)
		return 0;
	for (trigger_num = 0; trigger_num < Num_triggers; ++trigger_num) {
		int link;
		if (Triggers[trigger_num].type != TT_OPEN_WALL ||
		    (Triggers[trigger_num].flags & TF_DISABLED))
			continue;
		for (link = 0; link < Triggers[trigger_num].num_links; ++link)
			if (Triggers[trigger_num].seg[link] ==
			        hit_data->hit_side_seg &&
			    Triggers[trigger_num].side[link] == hit_data->hit_side)
				return 1;
	}
	return 0;
}

/* Shared full-radius sweep for route geometry and final-target shortcuts */
int guidebot_route_waypoint_leg_clear(const object *objp, const vms_vector *from,
	int segnum, const vms_vector *to)
{
	fvi_query query;
	fvi_info hit;
	vms_vector start, end;
	if (!objp || segnum < 0 || segnum > Highest_segment_index)
		return 0;
	start = *from;
	end = *to;
	memset(&query, 0, sizeof(query));
	memset(&hit, 0, sizeof(hit));
	query.p0 = &start;
	query.p1 = &end;
	query.startseg = segnum;
	query.rad = objp->size;
	if (ConsoleObject && ConsoleObject->size > query.rad)
		query.rad = ConsoleObject->size;
	query.thisobjnum = objp - Objects;
	return find_vector_intersection(&query, &hit) == HIT_NONE;
}

/* Keep arbitrary route waypoints out of solid geometry without changing valid
 * points or relaxing the ship radius, using a deterministic interior search */
int guidebot_route_adjust_waypoint(const object *objp, int segnum, vms_vector *point)
{
	object probe;
	vms_vector center, offset;
	int sample, hit_seg = -1, hit_side = -1, hit_face = -1;
	if (!objp || segnum < 0 || segnum > Highest_segment_index)
		return 0;
	memset(&probe, 0, sizeof(probe));
	probe.segnum = segnum;
	probe.pos = *point;
	probe.size = objp->size;
	if (ConsoleObject && ConsoleObject->size > probe.size)
		probe.size = ConsoleObject->size;
	if (!object_intersects_wall_d(&probe, &hit_seg, &hit_side, &hit_face))
		return 1;
	/* Door-contact waypoints are intentional interaction targets, not malformed
	 * geometry points; preserve them while the door or blastable wall is closed */
	if (hit_seg >= 0 && hit_side >= 0) {
		int wall_num = Segments[hit_seg].sides[hit_side].wall_num;
		if (wall_num >= 0 && (Walls[wall_num].type == WALL_DOOR ||
		                      Walls[wall_num].type == WALL_BLASTABLE))
			return 0;
	}
	compute_segment_center(&center, &Segments[segnum]);
	vm_vec_sub(&offset, &center, point);
	for (sample = 1; sample <= 16; ++sample) {
		vm_vec_scale_add(&probe.pos, point, &offset, sample * (F1_0 / 16));
		if (get_seg_masks(&probe.pos, segnum, 0, __FILE__, __LINE__).centermask || object_intersects_wall(&probe))
			continue;
		if (!guidebot_route_waypoint_leg_clear(objp, &center, segnum, &probe.pos))
			continue;
		*point = probe.pos;
		return 1;
	}
	return 0;
}

/* Require a bare, reciprocal opening. Never move a station path
 * across a keyed door, trigger or other wall to straighten a bend. */
static int guidebot_open_link(int room, int child)
{
	const int side = find_connect_side(&Segments[child], &Segments[room]);
	const int back = find_connect_side(&Segments[room], &Segments[child]);
	if (side < 0 || back < 0 || Segments[room].sides[side].wall_num >= 0 ||
	    Segments[child].sides[back].wall_num >= 0)
		return -1;
	return side;
}

/* A partitioned shaft can fit both ships along a shared edge
 * even though no single face fits either hull at its center. */
static int guidebot_shaft(const object *objp, int room, int entry, point_seg *out, guidebot_shaft_list *passages)
{
	const segment *seg = &Segments[room];
	const int exit = Side_opposite[entry];
	const int from = seg->children[entry], to = seg->children[exit];
	if (from < 0 || to < 0 || from == to || !objp || !ConsoleObject ||
	    Segment2s[room].special != SEGMENT_IS_NOTHING || level_metadata_guidebot_segment_excludes_hull(room))
		return 0;
	int mask = 0, open = 0;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int other = seg->children[side];
		if (other == -1)
			continue;
		if (other < 0 || guidebot_open_link(room, other) != side ||
		    !level_metadata_guidebot_side_excludes_hull(room, side))
			return 0;
		if (side != entry && side != exit) {
			if (mask & (1 << Side_opposite[side]))
				return 0;
			mask |= 1 << side;
			++open;
		}
	}
	if (open != 2)
		return 0;
	/* A transit point cannot serve as a destination. */
	if (seg->objects != -1)
		return 0;
	if (passages)
		++passages->attempts;
	vms_vector ends[2];
	for (int i = 0; i < 2; ++i) {
		const int face = i ? exit : entry;
		int found = 0;
		for (int j = 0; j < 4; ++j) {
			int v = Side_to_verts[face][j], sides = 0;
			for (int f = 0; f < MAX_SIDES_PER_SEGMENT; ++f)
				if (mask & (1 << f))
					for (int k = 0; k < 4; ++k)
						sides += Side_to_verts[f][k] == v;
			if (sides != 2)
				continue;
			vms_vector offset;
			const vms_vector *corner = Vertices + seg->verts[v];
			compute_center_point_on_side(&ends[i], &Segments[room], face);
			vm_vec_sub(&offset, &ends[i], corner);
			vm_vec_scale_add(&ends[i], corner, &offset, F1_0 / 64);
			found = 1;
			break;
		}
		if (!found)
			return 0;
	}
	object probe = { 0 };
	probe.size = objp->size > ConsoleObject->size ? objp->size : ConsoleObject->size;
	point_seg turn[5] = { 0 };
	turn[0].segnum = turn[1].segnum = from;
	turn[2].segnum = room;
	turn[3].segnum = turn[4].segnum = to;
	compute_segment_center(&turn[0].point, &Segments[from]);
	compute_segment_center(&turn[4].point, &Segments[to]);
	vms_vector dir;
	if (!vm_vec_normalized_dir(&dir, &ends[1], &ends[0]))
		return 0;
	vm_vec_scale_add(&turn[1].point, &ends[0], &dir, -probe.size);
	vm_vec_avg(&turn[2].point, &ends[0], &ends[1]);
	vm_vec_scale_add(&turn[3].point, &ends[1], &dir, probe.size);
	for (int j = 0; j < 5; ++j) {
		probe.segnum = turn[j].segnum;
		probe.pos = turn[j].point;
		if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
			return 0;
	}
	if (!guidebot_route_legs_clear(objp, turn, 5))
		return 0;
	if (out)
		memcpy(out + 1, turn + 1, 3 * sizeof(*turn));
	return 1;
}

int guidebot_route_shaft_side(guidebot_shaft_list *passages, int room, int side)
{
	for (int i = 0; i < passages->count; ++i)
		if (passages->room[i] == room)
			return passages->exit[i] == side;

	const int next = Segments[room].children[side];
	if (next < 0 || Buddy_objnum < 0 || Buddy_objnum > Highest_object_index ||
	    passages->attempts >= GUIDEBOT_MAX_SHAFTS)
		return 0;
	const int back = guidebot_open_link(next, room);
	if (back < 0 || !guidebot_shaft(&Objects[Buddy_objnum], next, back, NULL, passages))
		return 0;
	passages->room[passages->count] = next;
	passages->exit[passages->count++] = Side_opposite[back];
	return 1;
}

/* A room chosen by the lookup may have a center in solid
 * rock at ship radius. Before adding portal points, try an equally
 * short passage with two open links. Never bypass a wall action or
 * change the endpoints, search depth or random stream. */
static void guidebot_clear_blocked_turns(const object *objp, point_seg *path, int count, fix radius)
{
	object probe = { 0 };
	probe.size = radius;
	int tries = 0;
	for (int i = 1; i + 1 < count && tries < 16; ++i) {
		point_seg *cur = &path[i];
		const int from = cur[-1].segnum, room = cur->segnum, to = cur[1].segnum;
		if (Segment2s[room].special != SEGMENT_IS_NOTHING ||
		    !get_seg_masks(&cur->point, room, radius, __FILE__, __LINE__).sidemask ||
		    guidebot_open_link(from, room) < 0 || guidebot_open_link(room, to) < 0)
			continue;
		probe.pos = cur->point;
		probe.segnum = room;
		if (!route_object_intersects_blocking_wall(&probe))
			continue;
		for (int side = 0; side < MAX_SIDES_PER_SEGMENT && tries < 16; ++side) {
			const int alt = Segments[from].children[side];
			if (alt < 0 || alt > Highest_segment_index || alt == room || alt == to ||
			    Segment2s[alt].special != SEGMENT_IS_NOTHING || guidebot_open_link(from, alt) != side)
				continue;
			const int exit_side = guidebot_open_link(alt, to);
			if (exit_side < 0 || !level_metadata_guidebot_side_passable_current(from, side) ||
			    !level_metadata_guidebot_side_passable_current(alt, exit_side))
				continue;
			++tries;
			compute_segment_center(&probe.pos, &Segments[alt]);
			probe.segnum = alt;
			if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
				continue;
			if (Escort_route_goal.active) {
				/* Approaching an ordinary door can overlap its face.
				 * Require both actors to have access at the new turn. */
				point_seg turn[3] = { cur[-1], *cur, cur[1] };
				turn[1].point = probe.pos;
				turn[1].segnum = alt;
				if (!guidebot_route_legs_clear(objp, turn, 3))
					continue;
			} else if (!guidebot_route_waypoint_leg_clear(objp, &cur[-1].point, from, &probe.pos) ||
			           !guidebot_route_waypoint_leg_clear(objp, &probe.pos, alt, &cur[1].point))
				continue;
			cur->segnum = alt;
			cur->point = probe.pos;
			break;
		}
	}
}

static int guidebot_turn_clear(const object *objp, const point_seg turn[5], fix radius)
{
	object probe = { 0 };
	probe.size = radius;
	for (int i = 1; i <= 4; ++i) {
		probe.pos = turn[i].point;
		probe.segnum = turn[i].segnum;
		if ((i < 4 && (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))) ||
		    !guidebot_route_waypoint_leg_clear(objp, &turn[i-1].point, turn[i-1].segnum, &turn[i].point))
			return 0;
	}
	return 1;
}

static vms_vector guidebot_side_normal(int room, int face)
{
#ifdef COMPACT_SEGS
	vms_vector normal;
	get_side_normal(&Segments[room], face, 0, &normal);
	return normal;
#else
	return Segments[room].sides[face].normals[0];
#endif
}

/* A short sloped room can put both hulls across an ordinary door.
 * Keep the approach fixed and check the same three legs under the
 * path builder's door policy. Never treat a keyed or triggered wall
 * as part of the opening. */
static int guidebot_plain_door(int room, int side)
{
	const int w = Segments[room].sides[side].wall_num;
	return w >= 0 && w < Num_walls && Walls[w].type == WALL_DOOR &&
	       Walls[w].keys == KEY_NONE && !(Walls[w].flags & WALL_DOOR_LOCKED) &&
	       wall_trigger_index(Walls[w].trigger) < 0 && level_metadata_guidebot_side_passable_current(room, side);
}

/* A ship sweep must not inherit the companion's permission to
 * cross a closed wall that needs a separate player action. */
static int guidebot_crossing_door(void *user, int room, int side)
{
	(void) user;
	return guidebot_plain_door(room, side);
}

/* Test a proposed turn after the player opens this one face.
 * Keep the live path check and the companion's own rules intact. */
static int guidebot_project_door(void *user, int room, int side)
{
	const wall *opening = user;
	return (opening->segnum == room && opening->sidenum == side) || guidebot_plain_door(room, side);
}

static void guidebot_sweep_walls(fvi_query *query, const object *actor, wall *opening)
{
	if (actor == ConsoleObject && opening) {
		query->wall_is_passable = guidebot_project_door;
		query->wall_is_passable_user = opening;
	} else
		query->wall_is_passable = actor == ConsoleObject ? guidebot_crossing_door : guidebot_route_wall_is_passable;
}

static int guidebot_turn_sweep(const object *objp, point_seg *turn, int count, fix radius, wall *opening)
{
	for (int j = 1; j < count; ++j) {
		if (get_seg_masks(&turn[j].point, turn[j].segnum, 0, __FILE__, __LINE__).centermask)
			return 0;
		fvi_query q = { 0 };
		fvi_info hit = { 0 };
		q.p0 = &turn[j-1].point;
		q.p1 = &turn[j].point;
		q.startseg = turn[j-1].segnum;
		q.rad = radius;
		q.thisobjnum = objp - Objects;
		q.flags = FQ_PASSABLE_WALL_CALLBACK | FQ_GET_SEGLIST;
		if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN)
			q.flags |= FQ_REUSE_HULL_MASKS;
		guidebot_sweep_walls(&q, objp, opening);
		if (find_vector_intersection(&q, &hit) != HIT_NONE || hit.hit_seg != turn[j].segnum || hit.n_segs >= MAX_FVI_SEGS)
			return 0;
		for (int k = 0; k < hit.n_segs; ++k)
			if (hit.seglist[k] != turn[j-1].segnum && hit.seglist[k] != turn[j].segnum)
				return 0;
	}
	return 1;
}

static int guidebot_crossing_clear(const object *objp, point_seg *turn, int count, fix radius)
{
	return guidebot_turn_sweep(objp, turn, count, radius, NULL);
}

/* An almost flat connector can taper to a much smaller exit.
 * Approach along the exit normal and keep the crossing halfway
 * between the two faces, inside the original connector. */
static int guidebot_flat_crossing(const object *objp, point_seg *p, fix radius)
{
	const int from = p->segnum, room = p[1].segnum;
	const int side = guidebot_open_link(room, p[2].segnum);
	if (side < 0 || guidebot_open_link(room, from) != Side_opposite[side] ||
	    Segment2s[room].special != SEGMENT_IS_NOTHING || Segment2s[from].special != SEGMENT_IS_NOTHING ||
	    (p[-1].segnum != from && guidebot_open_link(p[-1].segnum, from) < 0))
		return 0;
	vms_vector entrance, mouth, delta;
	compute_center_point_on_side(&entrance, &Segments[room], Side_opposite[side]);
	compute_center_point_on_side(&mouth, &Segments[room], side);
	const vms_vector normal = guidebot_side_normal(room, side);
	vm_vec_sub(&delta, &entrance, &mouth);
	const fix depth = vm_vec_dot(&delta, &normal);
	if (depth <= 0 || depth >= radius)
		return 0;
	point_seg turn[4] = { p[-1], p[0], p[1], p[2] };
	vm_vec_scale_add(&turn[1].point, &mouth, &normal, radius);
	vm_vec_scale_add(&turn[2].point, &mouth, &normal, depth / 2);
	object probe = { 0 };
	probe.size = radius;
	for (int j = 1; j <= 2; ++j) {
		probe.pos = turn[j].point;
		probe.segnum = turn[j].segnum;
		if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
			return 0;
	}
	if (!guidebot_route_legs_clear(objp, turn, 4))
		return 0;
	p->point = turn[1].point;
	p[1].point = turn[2].point;
	return 1;
}

/* With offset openings, the average of the eight vertices can put
 * the path against the slope. Try a line normal to the entrance
 * through the center of the far opening. Keep each waypoint at its
 * original depth in its room and check the approach and departure. */
static int guidebot_try_taper(const object *objp, point_seg *p, int count, int i, fix radius)
{
	/* The first rejected leg may join the two waypoints inside
	 * the taper. In that case the incoming leg already passed. */
	const int interior = p[i].segnum == p[i+1].segnum;
	if (interior)
		--i;
	if (i < 1 || i + 3 >= count)
		return 0;
	const int room = p[i+1].segnum, from = p[i].segnum;
	if (room == from || room != p[i+2].segnum || room == p[i+3].segnum ||
	    Segment2s[room].special != SEGMENT_IS_NOTHING)
		return 0;
	const int entry = guidebot_open_link(room, from);
	if (entry < 0)
		return 0;
	const int far = p[i+3].segnum;
	const int side = Side_opposite[entry];
	const int door = guidebot_plain_door(room, side);
	/* A double point in the preceding room already describes its
	 * entrance. Leave both points there untouched. */
	const int keep_approach = door || interior || p[i-1].segnum == from;
	if (door) {
		const int back = find_connect_side(&Segments[room], &Segments[far]);
		if (Segments[room].children[side] != far || back < 0 || !guidebot_plain_door(far, back))
			return 0;
	} else if ((!keep_approach && guidebot_open_link(p[i-1].segnum, from) < 0) ||
	           guidebot_open_link(room, far) != side)
		return 0;
	vms_vector normal = guidebot_side_normal(room, entry), mouth;
	compute_center_point_on_side(&mouth, &Segments[room], Side_opposite[entry]);
	point_seg trial[5] = { p[i-1], p[i], p[i+1], p[i+2], p[i+3] };
	for (int j = keep_approach ? 2 : 1; j <= 3; ++j) {
		const fix depth = vm_dist_to_plane(&trial[j].point, &normal, &mouth);
		vm_vec_scale_add(&trial[j].point, &mouth, &normal, depth);
	}
	if (keep_approach ? !guidebot_crossing_clear(objp, trial + 1, 4, radius) : !guidebot_turn_clear(objp, trial, radius))
		return 0;
	memcpy(p + i, trial + 1, 3 * sizeof(*p));
	return 1;
}

/* An oblique room can put both the inset and center against the
 * same rim. Try a single point near the entrance, biased
 * toward the opposite side. Require the original two open links. */
static int guidebot_skew_crossing(const object *objp, point_seg *p, int *count, int i, const fvi_info *hit, fix radius)
{
	if (i + 3 >= *count || p[i+1].segnum != p[i+2].segnum || hit->hit_side_seg != p[i+1].segnum)
		return 0;
	const int room = p[i+1].segnum;
	const int entry = guidebot_open_link(room, p[i].segnum);
	if (entry < 0 || Segment2s[room].special != SEGMENT_IS_NOTHING ||
	    guidebot_open_link(room, p[i+3].segnum) != Side_opposite[entry])
		return 0;
	const int side = Side_opposite[hit->hit_side];
	if (side == entry || side == Side_opposite[entry])
		return 0;
	vms_vector mouth, exit_center, across, delta;
	compute_center_point_on_side(&mouth, &Segments[room], entry);
	compute_center_point_on_side(&exit_center, &Segments[room], Side_opposite[entry]);
	compute_center_point_on_side(&across, &Segments[room], side);
	vm_vec_sub(&delta, &exit_center, &mouth);
	vm_vec_scale_add2(&mouth, &delta, F1_0 / 4);
	vm_vec_sub(&delta, &across, &mouth);
	point_seg turn[3] = { p[i], p[i+1], p[i+3] };
	vm_vec_scale_add(&turn[1].point, &mouth, &delta, F1_0 / 4);
	object probe = { 0 };
	probe.segnum = room;
	probe.size = radius;
	probe.pos = turn[1].point;
	if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe) ||
	    !guidebot_crossing_clear(objp, turn, 3, radius))
		return 0;
	p[i+1] = turn[1];
	memmove(p + i + 2, p + i + 3, (*count - i - 3) * sizeof(*p));
	--*count;
	return 1;
}

static void guidebot_inset_turn(point_seg *p, int side, fix fraction)
{
	vms_vector mouth, offset;
	compute_segment_center(&p->point, &Segments[p->segnum]);
	if (side >= 0) {
		compute_center_point_on_side(&mouth, &Segments[p->segnum], side);
		vm_vec_sub(&offset, &mouth, &p->point);
		vm_vec_scale_add2(&p->point, &offset, fraction);
	}
}

/* A shallow bend and an adjacent wider cell can connect the same
 * rooms. Keep the endpoints and hop count. Try this once at the first
 * obstruction, before falling back to the normal avoidance search. */
static int guidebot_try_open_bend(const object *objp, point_seg *path, int *count, int hit, fix radius, int departure)
{
	int start = hit;
	if (departure) {
		/* An inset on the far side can belong to the wrong room
		 * when the connector is almost flat. Look back at the last
		 * bend and use its actual departure center. */
		if (hit + 2 >= *count || path[hit+1].segnum != path[hit+2].segnum)
			return 0;
		for (int rooms = 0; rooms < 3;) {
			if (!start || hit - start >= 6)
				return 0;
			--start;
			if (path[start].segnum != path[start+1].segnum)
				++rooms;
		}
	}
	if (!departure && path[start].segnum == path[start+1].segnum)
		--start;
	if (start < 0)
		return 0;

	/* The path may include an inset and a center in the same room. */
	int end = start;
	point_seg turn[5];
	turn[0] = path[start];
	for (int i = 1; i <= 4; ++i) {
		do {
			if (++end >= *count)
				return 0;
		} while (path[end].segnum == path[end-1].segnum);
		turn[i] = path[end];
		if (guidebot_open_link(turn[i-1].segnum, turn[i].segnum) < 0)
			return 0;
	}
	if (departure) {
		if (end != hit + 1)
			return 0;
		turn[4] = path[++end];
	}
	const int a = turn[1].segnum, old = turn[2].segnum, b = turn[3].segnum;
	if (Segment2s[old].special != SEGMENT_IS_NOTHING)
		return 0;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int alt = Segments[a].children[side];
		if (alt < 0 || alt == old || alt == turn[0].segnum || alt == turn[4].segnum ||
		    Segment2s[alt].special != SEGMENT_IS_NOTHING || guidebot_open_link(a, alt) != side)
			continue;
		const int exit_side = guidebot_open_link(alt, b);
		if (exit_side < 0 || !level_metadata_guidebot_side_passable_current(a, side) ||
		    !level_metadata_guidebot_side_passable_current(alt, exit_side))
			continue;

		/* Favor the two mouths and the outside of the bend. */
		if (departure) {
			const int entry = guidebot_open_link(a, turn[0].segnum);
			const int exit = guidebot_open_link(b, turn[4].segnum);
			if (entry < 0 || exit < 0 || Side_opposite[entry] != side ||
			    Side_opposite[exit] != guidebot_open_link(b, alt))
				continue;
		}
		int outside = -1;
		for (int s = 0; s < MAX_SIDES_PER_SEGMENT; ++s) {
			const int opposite = Side_opposite[s];
			if (Segments[alt].children[s] == -1 && Segments[alt].children[opposite] >= 0 &&
			    Segments[alt].sides[opposite].wall_num < 0) {
				outside = opposite;
				break;
			}
		}
		turn[2].segnum = alt;
		if (departure) {
			compute_segment_center(&turn[2].point, &Segments[alt]);
			guidebot_inset_turn(&turn[3], guidebot_open_link(b, alt), F1_0 / 2);
			if (!guidebot_turn_clear(objp, turn, radius) || !guidebot_route_legs_clear(objp, turn, 5))
				continue;
		} else {
			guidebot_inset_turn(&turn[1], side, 3 * F1_0 / 4);
			guidebot_inset_turn(&turn[2], outside, F1_0 / 2);
			guidebot_inset_turn(&turn[3], guidebot_open_link(b, alt), 3 * F1_0 / 4);
			if (!guidebot_turn_clear(objp, turn, radius))
				continue;
		}
		memcpy(path + start + 1, turn + 1, 3 * sizeof(*path));
		memmove(path + start + 4, path + end, (*count - end) * sizeof(*path));
		*count -= end - start - 4;
		return 1;
	}
	return 0;
}

static int guidebot_bend_clear(const object *bot, point_seg *turn, int count, wall *opening)
{
	return ConsoleObject && guidebot_crossing_clear(bot, turn, count, bot->size) &&
	       guidebot_turn_sweep(ConsoleObject, turn, count, ConsoleObject->size, opening);
}

int guidebot_route_legs_clear(const object *objp, point_seg *turn, int count)
{
	return guidebot_bend_clear(objp, turn, count, NULL);
}

static vms_vector guidebot_midpoint(const vms_vector *p, const vms_vector *q)
{
	vms_vector point;
	point.x = (fix) (((fix64) p->x + q->x) / 2);
	point.y = (fix) (((fix64) p->y + q->y) / 2);
	point.z = (fix) (((fix64) p->z + q->z) / 2);
	return point;
}

static int guidebot_recenter_turn(const object *objp, point_seg *p, fix radius)
{
	const int room = p->segnum;
	object probe = { 0 };
	probe.size = radius;
	/* A center can be closer to rock than the two flanking points. */
	if (room == p[2].segnum || p[-1].segnum == room ||
	    guidebot_open_link(p[-1].segnum, room) < 0 || guidebot_open_link(room, p[2].segnum) < 0)
		return 0;
	probe.segnum = room;
	probe.pos = p[1].point;
	if (!route_object_intersects_blocking_wall(&probe))
		return 0;
	/* Keep the replacement on the entrance-to-exit chord. If
	 * its midpoint has left this cell, try near the entrance. */
	for (int step = 0; step < 2; ++step) {
		if (!step)
			probe.pos = guidebot_midpoint(&p->point, &p[2].point);
		else {
			vms_vector offset;
			vm_vec_sub(&offset, &p[2].point, &p->point);
			vm_vec_scale_add(&probe.pos, &p->point, &offset, F1_0 / 8);
		}
		if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
			continue;
		point_seg trial[3] = { p[0], p[1], p[2] };
		trial[1].point = probe.pos;
		if (!guidebot_route_waypoint_leg_clear(objp, &p->point, room, &probe.pos) ||
		    !guidebot_route_waypoint_leg_clear(objp, &probe.pos, room, &p[2].point) ||
		    !guidebot_route_legs_clear(objp, trial, 3))
			continue;
		p[1].point = probe.pos;
		return 1;
	}
	return 0;
}

/* Only repair a chord the full-radius sweep has actually rejected.
 * Reuse space reserved by insert_center_points for a removed crossing. */
static int guidebot_restore_turn(const object *objp, point_seg *path, int *count, int capacity, int i, fix radius)
{
	point_seg *p = path + i;
	const int room = p->segnum;
	if (i < 1 || i + 2 >= *count || room == Escort_route_goal.target_seg)
		return 0;
	if (room == p[1].segnum)
		return guidebot_recenter_turn(objp, p, radius);
	if (*count >= capacity || p[1].segnum == p[2].segnum)
		return 0;
	const int side = guidebot_open_link(room, p[1].segnum);
	if (side < 0)
		return 0;
	vms_vector mouth, offset;
	compute_center_point_on_side(&mouth, &Segments[room], side);
	object probe = { 0 };
	probe.size = radius;
	/* A nonplanar opening can put its vertex average on the
	 * near side. Keep a short inset in the room that owns it. */
	for (int j = 1; j >= 0; --j) {
		vm_vec_sub(&offset, &p[j].point, &mouth);
		probe.segnum = p[j].segnum;
		vm_vec_scale_add(&probe.pos, &mouth, &offset, F1_0 / 64);
		if (!check_obj_seg(&probe))
			continue;
		point_seg turn[3] = { p[0], p[j], p[1] };
		turn[1].point = probe.pos;
		if (route_object_intersects_blocking_wall(&probe) ||
		    !guidebot_route_waypoint_leg_clear(objp, &p->point, room, &probe.pos) ||
		    !guidebot_route_waypoint_leg_clear(objp, &probe.pos, probe.segnum, &p[1].point) ||
		    !guidebot_route_legs_clear(objp, turn, 3))
			return 0;
		memmove(p + 2, p + 1, (*count - i - 1) * sizeof(*p));
		++*count;
		p[1] = turn[1];
		return 1;
	}
	return 0;
}

/* At a sloping opening the two consecutive points can both graze
 * the same rock face. Move them together across an open link. Keep
 * the neighboring legs and both endpoint rooms fixed. */
static int guidebot_shift_pair(const object *objp, point_seg *path, int count, int i, const fvi_info *hit, fix radius)
{
	/* A hit inside the room needs only a small nudge at the next
	 * opening. A hit across rooms needs more space at the lip. */
	const int interior = path[i].segnum == path[i+1].segnum;
	if (interior)
		++i;
	if (!i || i + 2 >= count || guidebot_open_link(path[i].segnum, path[i+1].segnum) < 0)
		return 0;
	point_seg turn[4] = { path[i-1], path[i], path[i+1], path[i+2] };
	const vms_vector normal = guidebot_side_normal(hit->hit_side_seg, hit->hit_side);
	for (int j = 1; j <= 2; ++j) {
		const int room = turn[j].segnum;
		const int other = turn[j == 1 ? 0 : 3].segnum;
		if (room == Escort_route_goal.target_seg || Segment2s[room].special != SEGMENT_IS_NOTHING ||
		    (room != other && guidebot_open_link(room, other) < 0))
			return 0;
		vm_vec_scale_add2(&turn[j].point, &normal, interior ? radius / 4 : 3 * radius / 4);
	}
	/* Different radii can visit different faces at a shared edge. */
	const fix smaller = ConsoleObject && ConsoleObject->size < objp->size ? ConsoleObject->size : objp->size;
	if (!guidebot_crossing_clear(objp, turn, 4, radius) ||
	    (radius != smaller && !guidebot_crossing_clear(objp, turn, 4, smaller)))
		return 0;
	path[i].point = turn[1].point;
	path[i+1].point = turn[2].point;
	return 1;
}

/* At a trapezoidal opening, moving away from either sloping wall
 * alone can hit the other one. Slide the inset toward the wider
 * end, keeping its depth and the following room center fixed. */
static int guidebot_widen_crossing(const object *objp, point_seg *path, int count, int i,
                                   const fvi_info *hit, fix radius)
{
	const int from = path[i].segnum, room = path[i+1].segnum;
	if (!ConsoleObject || i + 2 >= count || room != path[i+2].segnum || from == room ||
	    hit->hit_side_seg != from || room == Escort_route_goal.target_seg ||
	    Segment2s[room].special != SEGMENT_IS_NOTHING)
		return 0;
	const int side = guidebot_open_link(from, room);
	if (side < 0)
		return 0;

	int vertices[4];
	if (get_side_verts(vertices, from, side) != 4)
		return 0;
	const vms_vector *corner[4];
	for (int k = 0; k < 4; ++k)
		corner[k] = &Vertices[vertices[k]];
	for (int k = 0; k < 4; ++k) {
		const vms_vector *a = corner[k], *b = corner[(k+1)%4];
		if (vm_vec_dist(a, b) >= radius)
			continue;
		const vms_vector *c = corner[(k+2)%4], *d = corner[(k+3)%4];
		if (vm_vec_dist(c, d) < 2 * radius)
			continue;
		vms_vector narrow, wide, delta;
		narrow = guidebot_midpoint(a, b);
		wide = guidebot_midpoint(c, d);
		vm_vec_sub(&delta, &wide, &narrow);
		const vms_vector normal = guidebot_side_normal(from, side);
		vm_vec_scale_add2(&delta, &normal, -vm_vec_dot(&normal, &delta));
		if (vm_vec_normalize(&delta) < radius)
			return 0;
		point_seg turn[3] = { path[i], path[i+1], path[i+2] };
		vm_vec_scale_add2(&turn[1].point, &delta, radius / 2);
		if (!guidebot_route_legs_clear(objp, turn, 3))
			return 0;
		path[i+1].point = turn[1].point;
		return 1;
	}
	return 0;
}

/* Align across a currently flyable illusion only when both
 * sides allow flight and neither face activates a trigger. */
static int guidebot_illusion_face(int room, int child)
{
	const int side = find_connect_side(&Segments[child], &Segments[room]);
	if (side < 0)
		return 0;
	const int wall = Segments[room].sides[side].wall_num;
	return wall >= 0 && wall < Num_walls && Walls[wall].type == WALL_ILLUSION &&
	       wall_trigger_index(Walls[wall].trigger) < 0 && level_metadata_guidebot_side_passable_current(room, side) && (WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG);
}

static int guidebot_adjust_inner_point(const object *bot, point_seg *p, int *budget, int allow_door);

/* The normal contact adjustment can already have moved the last
 * point. Leave it alone unless the final leg still hits a wall. */
void guidebot_route_adjust_pickup(const object *objp, const object *target)
{
	const ai_static *ai = &objp->ctype.ai_info;
	if (!ConsoleObject || ai->hide_index < 0 || ai->path_length < 2 || ai->hide_index + ai->path_length > MAX_POINT_SEGS)
		return;
	point_seg *last = Point_segs + ai->hide_index + ai->path_length - 1;
	const int room = last->segnum;
	const int from = last[-1].segnum;
	if (from != room && guidebot_open_link(from, room) < 0 &&
	    !(guidebot_illusion_face(from, room) && guidebot_illusion_face(room, from)))
		return;
	const fix radius = ConsoleObject->size;
	const fix larger = objp->size > radius ? objp->size : radius;
	/* The previous center can become repairable when contact
	 * alignment moves the endpoint away from rock. */
	if (ai->path_length >= 4 && last[-2].segnum == last[-1].segnum &&
	    last[-1].segnum != room && last[-1].segnum != Escort_route_goal.target_seg &&
	    get_seg_masks(&last[-1].point, last[-1].segnum, larger, __FILE__, __LINE__).sidemask)
		guidebot_recenter_turn(objp, last - 2, larger);
	point_seg trial[2] = { last[-1], *last };
	/* A clear room center can still be too far from the pickup. */
	if (vm_vec_dist(&last->point, &target->pos) - radius < target->size) {
		if (guidebot_route_legs_clear(objp, trial, 2))
			return;
		/* Aligning contact can send the last leg through a third
		 * room. Preserve that contact and refit only the approach. */
		int budget = 64;
		if (ai->path_length >= 3 && guidebot_adjust_inner_point(objp, last - 1, &budget, 0))
			return;
	}
	object probe = { 0 };
	probe.size = larger;
	probe.segnum = room;
	/* The pickup can overlap rock. Try the near side of its
	 * contact sphere, then the room's face and corner directions. */
	for (int side = -1; side < MAX_SIDES_PER_SEGMENT + MAX_VERTICES_PER_SEGMENT; ++side) {
		vms_vector toward, direction;
		if (side < 0)
			toward = trial[0].point;
		else if (side < MAX_SIDES_PER_SEGMENT)
			compute_center_point_on_side(&toward, &Segments[room], side);
		else {
			const int vertex = Segments[room].verts[side - MAX_SIDES_PER_SEGMENT];
			if (vertex < 0 || vertex > Highest_vertex_index)
				continue;
			toward = Vertices[vertex];
		}
		if (vm_vec_normalized_dir(&direction, &toward, &target->pos) <= 0)
			continue;
		vm_vec_scale_add(&probe.pos, &target->pos, &direction,
		                 side < MAX_SIDES_PER_SEGMENT ? radius / 2 : radius);
		trial[1].point = probe.pos;
		if (vm_vec_dist(&probe.pos, &target->pos) - ConsoleObject->size < target->size &&
		    check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe) &&
		    guidebot_route_legs_clear(objp, trial, 2)) {
			last->point = probe.pos;
			return;
		}
	}
}

/* A row of low cells can put several consecutive centers against
 * the same floor. Lift the short final approach together, only for
 * an actual pickup and only within reach of the selected object. */
static int guidebot_shift_pickup_path(const object *objp, point_seg *path, int count, int i,
                                      const fvi_info *hit, fix radius)
{
	enum { MAX_SHIFTED_POINTS = 5 };
	const int length = count - i;
	if (!ConsoleObject || length < 3 || length > MAX_SHIFTED_POINTS + 1 ||
	    (Escort_special_goal != ESCORT_GOAL_ENERGY && Escort_special_goal != ESCORT_GOAL_SHIELD &&
	     Escort_special_goal != ESCORT_GOAL_HOSTAGE))
		return 0;
	/* A single shallow room already has its own contact alignment. */
	if (path[i+1].segnum == path[count-1].segnum)
		return 0;
	int index = Escort_goal_index;
	if (Escort_route_goal.active) {
		if (Escort_route_goal.objective_kind != LEVEL_METADATA_ROUTE_KEY ||
		    Escort_route_goal.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY)
			return 0;
		index = Escort_route_goal.objective_object;
	}
	if (index < 0 || index > Highest_object_index)
		return 0;
	const object *target = &Objects[index];
	if ((target->type != OBJ_POWERUP && target->type != OBJ_HOSTAGE) || target->size <= 0 ||
	    target->segnum != path[count-1].segnum || (target->flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED)))
		return 0;
	for (int j = i + 1; j < count; ++j) {
		const int room = path[j].segnum, from = path[j-1].segnum;
		if (Segment2s[room].special != SEGMENT_IS_NOTHING ||
		    (room != from && guidebot_open_link(from, room) < 0))
			return 0;
	}
	point_seg trial[MAX_SHIFTED_POINTS + 1];
	object probe = { 0 };
	probe.size = radius;
	for (int j = i + 1; j < count; ++j) {
		probe.segnum = path[j].segnum;
		probe.pos = path[j].point;
		if (!route_object_intersects_blocking_wall(&probe))
			return 0;
	}
	for (int step = 1; step <= 2; ++step) {
		memcpy(trial, path + i, length * sizeof(*trial));
		int j;
		for (j = length - 1; j > 0; --j) {
			vm_vec_scale_add2(&trial[j].point, &hit->hit_wallnorm, step * radius / 4);
			probe.pos = trial[j].point;
			probe.segnum = trial[j].segnum;
			if ((j == length - 1 && vm_vec_dist(&probe.pos, &target->pos) - ConsoleObject->size >= target->size) ||
			    !check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
				break;
		}
		if (!j && guidebot_route_legs_clear(objp, trial, length)) {
			memcpy(path + i + 1, trial + 1, (length - 1) * sizeof(*trial));
			return 1;
		}
	}
	return 0;
}

/* A sloped approach can clip the jamb of an ordinary door. Keep
 * both portal points and the destination fixed. Only move a room
 * center between them, with no change of room or door policy. */
static int guidebot_shift_door_approach(const object *objp, point_seg *path, int count, int i,
                                        const fvi_info *hit, fix radius)
{
	const int room = path[i].segnum, next = path[i+1].segnum;
	if (!ConsoleObject || !i || i + 2 >= count || room == next || room != hit->hit_side_seg ||
	    path[i-1].segnum != room || path[i+2].segnum != next ||
	    room == Escort_route_goal.target_seg || Segment2s[room].special != SEGMENT_IS_NOTHING)
		return 0;
	const int side = find_connect_side(&Segments[next], &Segments[room]);
	const int back = find_connect_side(&Segments[room], &Segments[next]);
	if (side < 0 || back < 0 || !guidebot_plain_door(room, side) || !guidebot_plain_door(next, back))
		return 0;

	point_seg turn[4] = { path[i-1], path[i], path[i+1], path[i+2] };
	const vms_vector normal = guidebot_side_normal(room, hit->hit_side);
	vm_vec_scale_add2(&turn[1].point, &normal, radius / 4);
	if (!guidebot_route_legs_clear(objp, turn, 4)) {
		if ((!guidebot_object_order() && Escort_special_goal != ESCORT_GOAL_ENERGYCEN) ||
		    hit->hit_side < 0 || hit->hit_side >= MAX_SIDES_PER_SEGMENT)
			return 0;
		vms_vector edge;
		compute_center_point_on_side(&edge, &Segments[room], Side_opposite[hit->hit_side]);
		turn[1].point = guidebot_midpoint(&path[i].point, &edge);
		if (!guidebot_route_legs_clear(objp, turn, 4))
			return 0;
	}
	path[i].point = turn[1].point;
	return 1;
}

/* A long chord after an ordinary door can clear a whole sweep
 * while shorter steps graze rock in the receiving room. */
static int guidebot_shift_door_exit(const object *objp, point_seg *turn, fix radius)
{
	const int from = turn[0].segnum, room = turn[1].segnum;
	if (room != turn[2].segnum || room == from || room == turn[3].segnum ||
	    room == Escort_route_goal.target_seg || Segment2s[room].special != SEGMENT_IS_NOTHING)
		return 0;
	const int side = find_connect_side(&Segments[room], &Segments[from]);
	const int back = find_connect_side(&Segments[from], &Segments[room]);
	if (side < 0 || back < 0 || !guidebot_plain_door(from, side) || !guidebot_plain_door(room, back) ||
	    guidebot_open_link(room, turn[3].segnum) < 0)
		return 0;
	vms_vector mid = guidebot_midpoint(&turn[1].point, &turn[2].point);
	int mask = get_seg_masks(&mid, room, radius, __FILE__, __LINE__).sidemask;
	if (!mask || (mask & (mask - 1)) || guidebot_route_waypoint_leg_clear(objp, &turn[1].point, room, &mid))
		return 0;
	for (int face = 0; face < MAX_SIDES_PER_SEGMENT; ++face) {
		if (!(mask & (1 << face)) || Segments[room].children[face] != -1)
			continue;
		vms_vector edge;
		compute_center_point_on_side(&edge, &Segments[room], Side_opposite[face]);
		point_seg test[4] = { turn[0], turn[1], turn[2], turn[3] };
		test[2].point = guidebot_midpoint(&test[2].point, &edge);
		point_seg split[3] = { test[1], test[1], test[2] };
		split[1].point = guidebot_midpoint(&test[1].point, &test[2].point);
		if (!guidebot_route_legs_clear(objp, test, 4) || !guidebot_route_legs_clear(objp, split, 3))
			return 0;
		turn[2] = test[2];
		return 1;
	}
	return 0;
}

static int guidebot_object_order(void)
{
	return Escort_special_goal == ESCORT_GOAL_ENERGY || Escort_special_goal == ESCORT_GOAL_SHIELD ||
	       Escort_special_goal == ESCORT_GOAL_HOSTAGE;
}

/* A portal can have a passive open wall on the receiving side.
 * Leave any trigger or door on the ordinary action path. */
static int guidebot_passive_side(int room, int side)
{
	if (side < 0 || !level_metadata_guidebot_side_passable_current(room, side))
		return 0;
	const int w = Segments[room].sides[side].wall_num;
	return w < 0 || (w < Num_walls && Walls[w].type == WALL_OPEN && wall_trigger_index(Walls[w].trigger) < 0);
}

/* A skewed opening can require moving the departure center and
 * the landing together. Keep both room assignments and both outer
 * points. Test the three affected legs before changing either point. */
static int guidebot_inset_pair(const object *objp, point_seg *p, const fvi_info *hit, fix radius)
{
	const int from = p->segnum, room = p[1].segnum;
	if (from != hit->hit_side_seg || from == room || (from != p[-1].segnum && guidebot_open_link(p[-1].segnum,from)<0) || room != p[2].segnum ||
	    from == Escort_route_goal.target_seg ||
	    Segment2s[from].special != SEGMENT_IS_NOTHING || Segment2s[room].special != SEGMENT_IS_NOTHING)
		return 0;
	const int exit = find_connect_side(&Segments[room], &Segments[from]);
	if (!guidebot_passive_side(from, exit) ||
	    !guidebot_passive_side(room, find_connect_side(&Segments[from], &Segments[room])))
		return 0;
	point_seg turn[4] = { p[-1], p[0], p[1], p[2] };
	const vms_vector normal = guidebot_side_normal(from, hit->hit_side);
	vms_vector delta;
	vm_vec_sub(&delta, &p[2].point, &p[1].point);
	object probe = { 0 };
	probe.size = radius;
	/* Only one point remains in the approach cell. First move the
     * landing away from rock. At a twist, try moving both toward
     * the same side of the bend, keeping both neighbors fixed. */
    if (from != p[-1].segnum) {
        for (int face = -1; face < MAX_SIDES_PER_SEGMENT; ++face) {
            if (face == exit || face == Side_opposite[exit] || face == hit->hit_side)
                continue;
            if (face < 0)
                vm_vec_scale_add(&turn[2].point, &p[1].point, &normal, 3 * radius / 16);
            else {
                vms_vector a, b;
                compute_center_point_on_side(&a, &Segments[from], face);
                compute_center_point_on_side(&b, &Segments[room], face);
                vm_vec_sub(&a, &a, &p->point);
                vm_vec_sub(&b, &b, &p[1].point);
                vm_vec_scale_add(&turn[1].point, &p->point, &a, F1_0/8);
                vm_vec_scale_add(&turn[2].point, &p[1].point, &b, 5*F1_0/8);
            }
            probe.segnum=from;probe.pos=turn[1].point;
            if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))continue;
            probe.segnum=room;probe.pos=turn[2].point;
            if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe) || !guidebot_route_legs_clear(objp,turn,4))continue;
            p[0]=turn[1];p[1]=turn[2];return 1;
        }
        return 0;
    }
    /* Try the landing alone, then the other faces around the
	 * opening, sliding the landing deeper on tight turns. */
	for (int side = -1; side < MAX_SIDES_PER_SEGMENT; ++side) {
		if (side == exit || side == Side_opposite[exit] ||
		    side == hit->hit_side)
			continue;
		for (int deep = 0; deep < (side < 0 ? 1 : 2); ++deep) {
			if (side < 0)
				vm_vec_scale_add(&turn[2].point, &p[1].point, &normal, 3 * radius / 4);
			else {
				guidebot_inset_turn(turn + 1, side, deep ? 5 * F1_0 / 8 : F1_0 / 2);
				vm_vec_scale_add(&turn[2].point, &p[1].point, &delta, deep ? F1_0 / 4 : 0);
			}
			probe.segnum = from;
			probe.pos = turn[1].point;
			if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
				continue;
			probe.segnum = room;
			probe.pos = turn[2].point;
			if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe) ||
			    !guidebot_route_legs_clear(objp, turn, 4))
				continue;
			p[0] = turn[1];
			p[1] = turn[2];
			return 1;
		}
	}
	return 0;
}

/* On a skewed bend a fixed displacement can leave the point
 * outside the room. Pull it toward the opposite face or the
 * departure portal without replacing either neighbor. */
static int guidebot_inset_bend(const object *objp, point_seg *p, const fvi_info *hit, fix radius, int more)
{
	const int room = p[1].segnum;
	if (room != hit->hit_side_seg || room == Escort_route_goal.target_seg ||
	    Segment2s[room].special != SEGMENT_IS_NOTHING)
		return 0;
	/* An interior leg can clip the corner before the exit. Inset
	 * its endpoint only when the following crossing is open. */
	if (room == p[0].segnum) {
		if (room == p[2].segnum || guidebot_open_link(room, p[2].segnum) < 0)
			return 0;
	} else if (guidebot_open_link(p[0].segnum, room) < 0)
		return 0;
	const int opposite = Side_opposite[hit->hit_side];
	const int leave = room == p[2].segnum ? -1 : guidebot_open_link(room, p[2].segnum);
	const fix shifts[] = { F1_0 / 8, F1_0 / 16, F1_0 / 2, 15 * F1_0 / 16 };
	point_seg turn[3] = { p[0], p[1], p[2] };
	object probe = { 0 };
	probe.segnum = room;
	probe.size = radius;
	for (int n = 0; n < 2; ++n) {
		if (n && (leave < 0 || leave == opposite))
			break;
		vms_vector face, delta;
		compute_center_point_on_side(&face, &Segments[room], n ? leave : opposite);
		vm_vec_sub(&delta, &face, &p[1].point);
		for (int j = 0; j < 4; ++j) {
			vm_vec_scale_add(&probe.pos, &p[1].point, &delta, shifts[j]);
			if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
				continue;
			turn[1].point = probe.pos;
			if (guidebot_route_legs_clear(objp, turn, 3)) {
				p[1].point = probe.pos;
				return 1;
			}
		}
	}
	/* On a shallow slope the inset and center can both be
	 * buried. Move the inset by a radius and ease back toward
	 * the center, preserving the approach to the next room. */
	if (more && room == p[2].segnum && room != p[3].segnum) {
		point_seg trial[4] = { p[0], p[1], p[2], p[3] };
		const vms_vector normal = guidebot_side_normal(room, hit->hit_side);
		vm_vec_scale_add2(&trial[1].point, &normal, radius);
		vm_vec_scale_add2(&trial[2].point, &normal, radius / 8);
		for (int j = 1; j <= 2; ++j) {
			probe.pos = trial[j].point;
			if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
				return 0;
		}
		if (guidebot_route_legs_clear(objp, trial, 4)) {
			p[1] = trial[1];
			p[2] = trial[2];
			return 1;
		}
	}
	return 0;
}

/* If a leg brushes a slope, move one interior point away from rock.
 * At a crossing, slide along the opening to preserve the point's depth.
 * Both adjacent legs must clear the larger hull in their original rooms. */
static int guidebot_shift_clearance(const object *objp, point_seg *p, int count, int i, const fvi_info *hit, fix radius, int direct)
{
	vms_vector normal = guidebot_side_normal(hit->hit_side_seg, hit->hit_side);
	for (int j = i + 1; j >= i; --j) {
		if (!j || j + 1 >= count)
			continue;
		const int room = p[j].segnum;
		if (room == Escort_route_goal.target_seg || Segment2s[room].special != SEGMENT_IS_NOTHING ||
		    (room != p[j+1].segnum && guidebot_open_link(room, p[j+1].segnum) < 0))
			continue;
		vms_vector delta = normal;
		if (room != p[j-1].segnum) {
			const int entry = guidebot_open_link(room, p[j-1].segnum);
			if (entry < 0)
				continue;
			if (room == p[j+1].segnum) {
				vms_vector inward = guidebot_side_normal(room, entry);
				vm_vec_scale_add2(&delta, &inward, -vm_vec_dot(&inward, &normal));
			}
		}
		object probe = { 0 };
		probe.size = radius;
		probe.segnum = room;
		const int landing = room != p[j-1].segnum && room == p[j+1].segnum;
		const fix offsets[] = { radius / 2, radius, radius / 4, radius / 32 };
		const int tight = landing && hit->hit_side_seg == p[j-1].segnum && guidebot_object_order();
		const int steps = tight ? 4 : (direct ? 3 : 2);
		for (int step = 0; step < steps; ++step) {
			if (!direct && step == 2)
				continue;
			vm_vec_scale_add(&probe.pos, &p[j].point, &delta, offsets[step]);
			if (check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe) &&
			    guidebot_route_waypoint_leg_clear(objp, &p[j-1].point, p[j-1].segnum, &probe.pos) &&
			    guidebot_route_waypoint_leg_clear(objp, &probe.pos, room, &p[j+1].point)) {
				/* A long sweep past a lip can miss the contact
				 * on the first short movement out of the opening. */
				if (step >= 2 && landing) {
					point_seg turn[3] = { p[j-1], p[j], p[j+1] };
					turn[1].point = probe.pos;
					/* A nearly full-height hull may have only a small
					 * fraction of its radius to spare above a slope. */
					if (!guidebot_route_legs_clear(objp, turn, 3))
						continue;
					vms_vector dir;
					vm_vec_normalized_dir(&dir, &p[j+1].point, &probe.pos);
					vm_vec_scale_add(&turn[2].point, &probe.pos, &dir, radius / 2);
					if (!guidebot_route_legs_clear(objp, turn + 1, 2)) {
						vm_vec_normalized_dir(&dir, &probe.pos, &p[j-1].point);
						vm_vec_scale_add2(&probe.pos, &dir, radius / 4);
						turn[1].point = probe.pos;
						turn[2] = p[j+1];
						if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe) ||
						    !guidebot_route_legs_clear(objp, turn, 3))
							continue;
					}
				}
				p[j].point = probe.pos;
				return 1;
			}
		}
	}
	return 0;
}

/* An internal center on a folded side can sweep cleanly into a
 * third room. Back up within the intended cell and require the
 * original two crossings for both ships. */
/* When two thin rooms share a third opening, a straight chord
 * can graze the rim behind the ship. Bias the entry toward the
 * shared opening and the center toward the exit. Keep both outer
 * points, room assignments and all three swept legs. */
static int guidebot_shared_turn(const object *objp, point_seg *p, fix radius)
{
	const int from = p[0].segnum, room = p[1].segnum;
	if (room != p[2].segnum || from == room || from == p[3].segnum ||
	    room == Escort_route_goal.target_seg || Segment2s[room].special != SEGMENT_IS_NOTHING ||
	    guidebot_open_link(room, from) < 0 || guidebot_open_link(room, p[3].segnum) < 0)
		return 0;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int other = Segments[room].children[side];
		if (other < 0 || other == from || guidebot_open_link(room, other) != side ||
		    guidebot_open_link(other, from) < 0)
			continue;
		point_seg turn[4] = { p[0], p[1], p[2], p[3] };
		object probe = { 0 };
		probe.size = radius;
		probe.segnum = room;
		vms_vector face, delta;
		vm_vec_sub(&delta, &p[3].point, &p[2].point);
		vm_vec_scale_add(&probe.pos, &p[2].point, &delta, 3 * F1_0 / 8);
		if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
			return 0;
		turn[2].point = probe.pos;
		compute_center_point_on_side(&face, &Segments[room], side);
		vm_vec_sub(&delta, &face, &p[1].point);
		for (int i = 1; i <= 2; ++i) {
			vm_vec_scale_add(&probe.pos, &p[1].point, &delta, i * F1_0 / 16);
			turn[1].point = probe.pos;
			if (check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe) &&
			    guidebot_route_legs_clear(objp, turn, 4)) {
				p[1].point = turn[1].point;
				p[2].point = turn[2].point;
				return 1;
			}
		}
	}
	return 0;
}

static int guidebot_keep_crossing_room(const object *objp, point_seg *p, fix radius, int entering)
{
	const int room = p[1].segnum;
	if ((room == Escort_route_goal.target_seg && (!entering || !guidebot_object_order())) ||
	    Segment2s[room].special != SEGMENT_IS_NOTHING ||
	    guidebot_open_link(room, p->segnum) < 0 ||
	    (entering ? room != p[2].segnum : guidebot_open_link(room, p[2].segnum) < 0))
		return 0;
	vms_vector offset;
	vm_vec_sub(&offset, &p[entering ? 2 : 0].point, &p[1].point);
	object probe = { 0 };
	probe.size = radius;
	probe.segnum = room;
	vm_vec_scale_add(&probe.pos, &p[1].point, &offset, entering ? F1_0 / 4 : F1_0 / 16);
	point_seg trial[3] = { p[0], p[1], p[2] };
	trial[1].point = probe.pos;
	if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe) ||
	    !guidebot_route_legs_clear(objp, trial, 3))
		return 0;
	p[1].point = probe.pos;
	return 1;
}

/* Through a short tapered passage, a straight approach to
 * the portal can graze the rim. Add one point in the departure
 * room to turn across the mouth before entering the taper.
 * Keep the center and exit of the receiving room fixed. */
static int guidebot_turn_at_lip(const object *objp, point_seg *path, int *count, int capacity,
                                int i, fix radius, const fvi_info *hit)
{
	if (*count >= capacity || i + 3 >= *count)
		return 0;
	point_seg *p = path + i;
	const int from = p[0].segnum, room = p[1].segnum;
	if (room != hit->hit_side_seg || room != p[2].segnum || room == from ||
	    room == Escort_route_goal.target_seg || Segment2s[room].special != SEGMENT_IS_NOTHING)
		return 0;
	const int entry = guidebot_open_link(room, from);
	if (entry < 0 || guidebot_open_link(room, p[3].segnum) != Side_opposite[entry])
		return 0;
	vms_vector mouth, far, edge, axis, lateral;
	compute_center_point_on_side(&mouth, &Segments[room], entry);
	compute_center_point_on_side(&far, &Segments[room], Side_opposite[entry]);
	const fix depth = vm_vec_normalized_dir(&axis, &far, &mouth);
	if (!depth || depth > radius)
		return 0;
	compute_center_point_on_side(&edge, &Segments[room], hit->hit_side);
	if (!vm_vec_normalized_dir(&lateral, &p[2].point, &edge))
		return 0;
	point_seg turn[5] = { p[0], p[0], p[0], p[2], p[3] };
	vm_vec_scale_add(&turn[1].point, &mouth, &axis, -radius / 4);
	vm_vec_scale_add2(&turn[1].point, &lateral, 3 * radius / 16);
	vm_vec_scale_add(&turn[2].point, &mouth, &axis, -3 * radius / 16);
	vm_vec_scale_add2(&turn[2].point, &lateral, radius / 2);
	object probe = { 0 };
	probe.size = radius;
	probe.segnum = from;
	for (int j = 1; j <= 2; ++j) {
		probe.pos = turn[j].point;
		if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
			return 0;
	}
	if (!guidebot_route_legs_clear(objp, turn, 5))
		return 0;
	memmove(p + 3, p + 2, (*count - i - 2) * sizeof(*p));
	p[1] = turn[1];
	p[2] = turn[2];
	++*count;
	return 1;
}

/* In a short starting room the center can overlap the face
 * behind both ships. Aim toward the open exit from the real start
 * instead. Keep the same room and check the join to the next leg. */
static int guidebot_shift_start(const object *objp, point_seg *path, fix radius)
{
	const int room = path->segnum, next = path[1].segnum;
	if (!ConsoleObject || room != objp->segnum || room != ConsoleObject->segnum || next == room ||
	    !get_seg_masks(&path->point, room, radius, __FILE__, __LINE__).sidemask)
		return 0;
	const int side = guidebot_open_link(room, next);
	if (side < 0)
		return 0;
	const int back = Side_opposite[side];
	const int wall = Segments[room].sides[back].wall_num;
	if (Segments[room].children[back] != -1 &&
	    (wall < 0 || wall >= Num_walls || (Walls[wall].type != WALL_CLOSED &&
	     (Walls[wall].type != WALL_DOOR || !(Walls[wall].flags & WALL_DOOR_LOCKED)))))
		return 0;
	object probe = { 0 };
	probe.segnum = room;
	probe.size = radius;
	probe.pos = path->point;
	int hit_room, hit_side;
	if (!route_object_blocking_face(&probe, &hit_room, &hit_side) || hit_room != room || hit_side != back)
		return 0;
	/* A ship already at the center has no incoming leg. It
	 * can also move safely away from a door it overlaps. */
	point_seg approach[2] = { path[0], path[0] };
	approach[0].point = objp->pos;
	if (!vm_vec_dist(&approach[0].point, &path->point) ||
	    guidebot_crossing_clear(objp, approach, 2, objp->size)) {
		approach[0].point = ConsoleObject->pos;
		if (!vm_vec_dist(&approach[0].point, &path->point) ||
		    guidebot_crossing_clear(ConsoleObject, approach, 2, ConsoleObject->size))
			return 0;
	}
	vms_vector mouth;
	compute_center_point_on_side(&mouth, &Segments[room], side);
	probe.pos = guidebot_midpoint(&objp->pos, &mouth);
	if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
		return 0;
	point_seg trial[3] = { path[0], path[0], path[1] };
	trial[0].point = objp->pos;
	trial[1].point = probe.pos;
	if (!guidebot_crossing_clear(objp, trial, 3, objp->size))
		return 0;
	trial[0].point = ConsoleObject->pos;
	if (!guidebot_crossing_clear(ConsoleObject, trial, 3, ConsoleObject->size))
		return 0;
	path->point = probe.pos;
	return 1;
}

/* Stacked cells can be shallower than the ship. Try a short
 * offset toward a bare neighboring face, keeping the center on
 * this side of it and verifying both ships from the last point. */
static int guidebot_fit_center(const object *objp, point_seg *leg, fix radius, int *budget)
{
	const int room = leg[1].segnum;
	object probe = { 0 };
	probe.segnum = room;
	probe.size = radius;
	for (int face = -1; face < MAX_SIDES_PER_SEGMENT; ++face) {
		if (face >= 0 && (!budget || !*budget || Segments[room].children[face] < 0 ||
		                  Segments[room].sides[face].wall_num >= 0))
			continue;
		const fix shifts[] = { 3 * F1_0 / 8, F1_0 / 4, 5 * F1_0 / 8 };
		for (int step = 0; step < (face < 0 ? 1 : 3); ++step) {
			if (face >= 0) {
				if (!*budget)
					return 0;
				--*budget;
			}
			guidebot_inset_turn(leg + 1, face, shifts[step]);
			probe.pos = leg[1].point;
			if (check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe) &&
			    guidebot_route_legs_clear(objp, leg, 2))
				return 1;
		}
	}
	return 0;
}

/* A thin room may have no safe point between its two openings.
 * Look for a short open-sided passage back to the same path. The
 * replaced section and its substitute must be free of actions. */
static int guidebot_bypass_thin_turn(const object *objp, point_seg *path, int *count,
                                      int capacity, int i, fix radius, int *budget)
{
	enum { MAX_HOPS = 8, MAX_ROOMS = 48 };
	/* Anchor a station detour at the last accepted point so the
	 * queue does not spend its room budget retracing the approach. */
	const int station = Escort_special_goal == ESCORT_GOAL_ENERGYCEN;
	const int start = !station && i > 1 ? i - 1 : i;
	const int blocked = path[i+1].segnum;
	if (i + 2 >= *count || path[start].segnum == blocked)
		return 0;
	object probe = { 0 };
	probe.size = radius;
	probe.segnum = blocked;
	probe.pos = path[i+1].point;
	if (!route_object_intersects_blocking_wall(&probe))
		return 0;
	int last = start;
	/* Each crossing may have both a portal point and a center.
	 * Bound the scan in points and the detour in room transitions. */
	int crossings = 0;
	while (last + 1 < *count && last - start < 2 * MAX_HOPS) {
		const int a = path[last].segnum, b = path[last+1].segnum;
		if (a == Escort_route_goal.target_seg || Segment2s[a].special != SEGMENT_IS_NOTHING)
			break;
		if (a != b) {
			if (crossings >= MAX_HOPS || guidebot_open_link(a, b) < 0)
				break;
			++crossings;
		}
		++last;
	}
	if (last <= i + 1)
		return 0;
	/* Do not join immediately before another obstructed turn. */
	int after = i + 1;
	for (int j = i + 2; j < last; ++j) {
		probe.segnum = path[j].segnum;
		probe.pos = path[j].point;
		if (route_object_intersects_blocking_wall(&probe))
			after = j;
	}
	point_seg queue[MAX_ROOMS];
	int parent[MAX_ROOMS], depth[MAX_ROOMS];
	queue[0] = path[start];
	parent[0] = -1;
	depth[0] = 0;
	int tail = 1;
	for (int head = 0; head < tail; ++head) {
		const int room = queue[head].segnum, hops = depth[head] + 1;
		for (int face = 0; face < MAX_SIDES_PER_SEGMENT; ++face) {
			const int alt = Segments[room].children[face];
			if (alt < 0 || alt > Highest_segment_index || alt == blocked ||
			    (start && alt == path[start-1].segnum) ||
			    guidebot_open_link(room, alt) != face || !level_metadata_guidebot_side_passable_current(room, face))
				continue;
			point_seg leg[2] = { queue[head], queue[head] };
			for (int j = last; j > after; --j) {
				const int change = hops - (j - start);
				if (path[j].segnum != alt || change > 2 || *count + change > capacity)
					continue;
				leg[1] = path[j];
				if (station) {
					point_seg trial[MAX_HOPS + 1];
					trial[0] = queue[0];
					for (int k = head; k; k = parent[k])
						trial[depth[k]] = queue[k];
					trial[hops] = path[j];
					if (!guidebot_route_legs_clear(objp, trial, hops + 1))
						return 0;
				} else if (!guidebot_route_legs_clear(objp, leg, 2))
					continue;
				memmove(path + start + hops, path + j, (*count - j) * sizeof(*path));
				for (int k = head; k; k = parent[k])
					path[start + depth[k]] = queue[k];
				*count += change;
				return 1;
			}
			if (hops == MAX_HOPS || tail == MAX_ROOMS || alt == Escort_route_goal.target_seg ||
			    Segment2s[alt].special != SEGMENT_IS_NOTHING)
				continue;
			int k = 0;
			while (k < tail && queue[k].segnum != alt)
				++k;
			if (k < tail)
				continue;
			leg[1].segnum = alt;
			/* Station detours use only room centers. Sweep the complete
			 * connection once instead of testing every dead end. */
			if (station) {
				compute_segment_center(&leg[1].point, &Segments[alt]);
				probe.segnum = alt;
				probe.pos = leg[1].point;
				if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
					continue;
			} else if (!guidebot_fit_center(objp, leg, radius, budget))
				continue;
			queue[tail] = leg[1];
			depth[tail] = hops;
			parent[tail++] = head;
		}
	}
	return 0;
}

/* At a closed wall, several preceding or following centers
 * can touch the same low ceiling. Refit a bounded run together.
 * Only replace it once the path rejoins at a verified waypoint. */
static int guidebot_refit_corridor(const object *objp, point_seg *path, int *count,
                                    int capacity, int i, fix radius, int *resume)
{
	enum { MAX_RUN = 20 };
	point_seg trial[MAX_RUN];
	int budget = 96;
	int start = i;
	object probe = { 0 };
	probe.size = radius;
	while (start >= 0) {
		if (i - start >= MAX_RUN)
			return 0;
		probe.segnum = path[start].segnum;
		probe.pos = path[start].point;
		if (!route_object_intersects_blocking_wall(&probe))
			break;
		--start;
	}
	if (start < 0) {
		if (!ConsoleObject || objp->segnum != path[0].segnum || ConsoleObject->segnum != objp->segnum ||
		    vm_vec_dist(&objp->pos, &ConsoleObject->pos))
			return 0;
		trial[0] = path[0];
		trial[0].point = objp->pos;
	} else
		trial[0] = path[start];
	int end = i + 1;
	while (end + 1 < *count && end - start < MAX_RUN) {
		probe.pos = path[end].point;
		probe.segnum = path[end].segnum;
		if (!route_object_intersects_blocking_wall(&probe))
			break;
		++end;
	}
	if (end - start >= MAX_RUN || end <= i + 1)
		return 0;
	int n = 0;
	for (int j = start + 1; j < end; ++j) {
		if (j > start + 1 && path[j].segnum == path[j-1].segnum)
			continue;
		if (path[j].segnum == Escort_route_goal.target_seg ||
		    Segment2s[path[j].segnum].special != SEGMENT_IS_NOTHING)
			return 0;
		trial[n+1] = path[j];
		if (!guidebot_fit_center(objp, trial + n, radius, &budget)) {
			int left = end - j + 2;
			if (j != i + 1 || n + left > MAX_RUN)
				return 0;
			memcpy(trial + n + 1, path + j, (left - 1) * sizeof(*trial));
			if (!guidebot_bypass_thin_turn(objp, trial + n, &left, MAX_RUN - n, 0, radius, &budget))
				return 0;
			n += left - 2;
			break;
		}
		++n;
	}
	trial[n+1] = path[end];
	if (!guidebot_route_legs_clear(objp, trial + n, 2))
		return 0;
	const int change = start + n + 1 - end;
	if (*count + change > capacity)
		return 0;
	memmove(path + end + change, path + end, (*count - end) * sizeof(*path));
	memcpy(path + (start + 1), trial + 1, n * sizeof(*path));
	*count += change;
	*resume = end + change;
	return 1;
}

/* A closed panel can run alongside a sloping passage. Move
 * parallel to the passage, keeping the crossing in the bare
 * opening and both neighbors in their original cells. */
static int guidebot_clear_panel(const object *objp, point_seg *p, int face, fix radius)
{
	const int room = p->segnum, next = p[1].segnum;
	const int w = Segments[room].sides[face].wall_num;
	if (w < 0 || w >= Num_walls || Walls[w].type != WALL_CLOSED ||
	    room == next || p[2].segnum != next || p[-1].segnum == room ||
	    guidebot_open_link(p[-1].segnum, room) < 0 || guidebot_open_link(room, next) < 0 ||
	    Segment2s[room].special != SEGMENT_IS_NOTHING || Segment2s[next].special != SEGMENT_IS_NOTHING)
		return 0;
	point_seg trial[4] = { p[-1], p[0], p[1], p[2] };
	vms_vector wall, direction;
	compute_center_point_on_side(&wall, &Segments[room], face);
	if (!vm_vec_normalized_dir(&direction, &p->point, &wall))
		return 0;
	vm_vec_scale_add2(&trial[1].point, &direction, radius);
	object probe = { 0 };
	probe.size = radius;
	probe.segnum = room;
	probe.pos = trial[1].point;
	if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
		return 0;
	probe.segnum = next;
	for (int j = 0; j < MAX_VERTICES_PER_SEGMENT; ++j) {
		int v = Segments[next].verts[j];
		if (v < 0 || v > Highest_vertex_index || !vm_vec_normalized_dir(&direction, &Vertices[v], &p[1].point))
			continue;
		vm_vec_scale_add(&probe.pos, &p[1].point, &direction, radius / 2);
		trial[2].point = probe.pos;
		if (check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe) &&
		    guidebot_route_legs_clear(objp, trial, 4)) {
			p->point = trial[1].point;
			p[1].point = trial[2].point;
			return 1;
		}
	}
	return 0;
}

/* The first and last rooms can meet through several parallel
 * cells. For a two-hop bend, try the same open alternative with
 * both portal points inset and the same outside endpoints. */
static int guidebot_short_bend(const object *objp, point_seg *p)
{
	const int a = p[0].segnum, old = p[1].segnum, b = p[3].segnum;
	if (a == b || old == b || old == a || old != p[2].segnum || b != p[4].segnum ||
	    Segment2s[old].special != SEGMENT_IS_NOTHING || old == Escort_route_goal.target_seg ||
	    guidebot_open_link(a, old) < 0 || guidebot_open_link(old, b) < 0)
		return 0;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int alt = Segments[a].children[side];
		if (alt < 0 || alt > Highest_segment_index || alt == old || alt == a || alt == b ||
		    Segment2s[alt].special != SEGMENT_IS_NOTHING || guidebot_open_link(a, alt) != side)
			continue;
		const int exit_side = guidebot_open_link(alt, b);
		if (exit_side < 0 || !level_metadata_guidebot_side_passable_current(a, side) ||
		    !level_metadata_guidebot_side_passable_current(alt, exit_side))
			continue;
		point_seg turn[5] = { p[0], p[1], p[2], p[3], p[4] };
		turn[1].segnum = turn[2].segnum = alt;
		guidebot_inset_turn(&turn[1], guidebot_open_link(alt, a), 3 * F1_0 / 4);
		compute_segment_center(&turn[2].point, &Segments[alt]);
		guidebot_inset_turn(&turn[3], guidebot_open_link(b, alt), 3 * F1_0 / 4);
		if (guidebot_route_legs_clear(objp, turn, 5)) {
			memcpy(p + 1, turn + 1, 3 * sizeof(*p));
			return 1;
		}
	}
	return 0;
}

/* An inset can remain against the rim of a thin receiving room.
 * Move away from the solid face without changing either neighbor. */
static int guidebot_settle_crossing(const object *objp, point_seg *p, fix radius, const fvi_info *hit)
{
	const int room = p[1].segnum;
	if (room != hit->hit_side_seg || room == p->segnum || Segment2s[room].special != SEGMENT_IS_NOTHING)
		return 0;
	if (room == p[2].segnum) {
		if (guidebot_open_link(room, p->segnum) < 0)
			return 0;
	} else {
		/* The first center past an open door can graze the
		 * opposite rim. Keep both crossings in their rooms. */
		const int in = find_connect_side(&Segments[p->segnum], &Segments[room]);
		const int out = find_connect_side(&Segments[room], &Segments[p->segnum]);
		if (in < 0 || out < 0 || guidebot_open_link(room, p[2].segnum) < 0 ||
		    !(WALL_IS_DOORWAY(&Segments[room], in) & WID_FLY_FLAG) ||
		    !(WALL_IS_DOORWAY(&Segments[p->segnum], out) & WID_FLY_FLAG))
			return 0;
	}
	object probe = { 0 };
	probe.size = radius;
	probe.segnum = room;
	point_seg trial[3] = { p[0], p[1], p[2] };
	vms_vector mouth, offset;
	compute_center_point_on_side(&mouth, &Segments[room], Side_opposite[hit->hit_side]);
	vm_vec_sub(&offset, &mouth, &p[1].point);
	vm_vec_scale_add(&probe.pos, &p[1].point, &offset, 3 * F1_0 / 4);
	trial[1].point = probe.pos;
	if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe) ||
	    !guidebot_route_legs_clear(objp, trial, 3))
		return 0;
	p[1].point = probe.pos;
	return 1;
}

static int guidebot_boss_passage_clear(const object *actor, const point_seg *from, const point_seg *to);

/* When the portal waypoint fits, a redundant inward offset can still
 * hit a sloping side. Keep the crossing and take the exact shorter turn. */
static int guidebot_trim_recess_turn(const object *objp, point_seg *path, int *count, int i)
{
	if (!ConsoleObject || i + 2 >= *count || path[i].segnum != path[i + 1].segnum ||
	    path[i + 2].segnum == path[i].segnum ||
	    guidebot_open_link(path[i].segnum, path[i + 2].segnum) < 0)
		return 0;
	if (!guidebot_boss_passage_clear(objp, &path[i], &path[i + 2]) ||
	    !guidebot_boss_passage_clear(ConsoleObject, &path[i], &path[i + 2]))
		return 0;
	memmove(path + i + 1, path + i + 2, (*count - i - 2) * sizeof(*path));
	--*count;
	return 1;
}


/* A crossing just inside the next room can still clip the rim behind it.
 * Slide along the opening without moving the destination center. */
static int guidebot_station_rim(const object *objp, point_seg *p, fix radius, const fvi_info *hit)
{
	const int from = p->segnum, room = p[1].segnum;
	if (from != hit->hit_side_seg || room == from || room != p[2].segnum)
		return 0;
	const int entry = find_connect_side(&Segments[from], &Segments[room]);
	const int bare = guidebot_open_link(room, from) >= 0;
	if (entry < 0)
		return 0;
	/* Only slide a walled crossing at the final station, with a
	 * currently open, permitted passage in both directions. */
	if (!bare) {
		const int out = find_connect_side(&Segments[room], &Segments[from]);
		if (room != Escort_route_goal.target_seg || Segment2s[room].special != SEGMENT_IS_FUELCEN ||
		    out < 0 || Segments[room].sides[entry].wall_num < 0 || Segments[from].sides[out].wall_num < 0 ||
		    !(WALL_IS_DOORWAY(&Segments[room], entry) & WID_FLY_FLAG) ||
		    !(WALL_IS_DOORWAY(&Segments[from], out) & WID_FLY_FLAG) ||
		    !level_metadata_guidebot_side_passable_current(room, entry) ||
		    !level_metadata_guidebot_side_passable_current(from, out))
			return 0;
	}
	const vms_vector inward = guidebot_side_normal(room, entry);
	vms_vector delta = guidebot_side_normal(from, hit->hit_side);
	vm_vec_scale_add2(&delta, &inward, -vm_vec_dot(&inward, &delta));
	point_seg turn[3] = { p[0], p[1], p[2] };
	object probe = { 0 };
	probe.size = radius;
	probe.segnum = room;
	if (!bare && !vm_vec_normalize(&delta))
		return 0;
	/* The far side of a narrow opening can block a full inset.
	 * Try smaller displacements along the same portal, checking both legs. */
	for (fix shift = bare ? radius / 4 : radius / 8; shift > 0; shift /= 2) {
		vm_vec_scale_add(&probe.pos, &p[1].point, &delta, shift);
		turn[1].point = probe.pos;
		if (check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe) &&
		    guidebot_route_legs_clear(objp, turn, 3)) {
			p[1].point = probe.pos;
			return 1;
		}
		if (!bare || shift <= radius / 32)
			break;
	}
	return 0;
}

/* An ordinary unlocked door can supply a short return to the same
 * station approach when a neighboring closed panel clips the ship. */
static int guidebot_station_detour_link(int from, int to)
{
	if (guidebot_open_link(from, to) >= 0)
		return 1;
	const int side = find_connect_side(&Segments[to], &Segments[from]);
	const int reciprocal = find_connect_side(&Segments[from], &Segments[to]);
	return side >= 0 && reciprocal >= 0 && guidebot_plain_door(from, side) && guidebot_plain_door(to, reciprocal);
}

/* Where two shallow cells turn around a common open edge, their
 * centers can both clip the inside corner. Follow the outside edge
 * on the open end, keeping a radius of space for the turn. */
static int guidebot_station_edge(const object *objp, point_seg *p, fix radius, int face)
{
	const int a = p[1].segnum, b = p[2].segnum;
	if (a == b || b != p[3].segnum || a == Escort_route_goal.target_seg || b == Escort_route_goal.target_seg ||
	    Segment2s[a].special != SEGMENT_IS_NOTHING || Segment2s[b].special != SEGMENT_IS_NOTHING ||
	    Segments[a].children[face] != -1)
		return 0;
	const int in = guidebot_open_link(a, p[0].segnum), out = guidebot_open_link(b, p[4].segnum);
	const int cross = guidebot_open_link(a, b);
	if (in != Side_opposite[face] || out < 0 || cross < 0 || Segments[b].children[Side_opposite[out]] != -1)
		return 0;
	int flank = -1;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int n = Segments[a].children[side];
		if (n >= 0 && n <= Highest_segment_index && n != b && n != p[0].segnum &&
		    guidebot_open_link(a, n) == side && guidebot_open_link(b, n) >= 0) {
			flank = side;
			break;
		}
	}
	if (flank < 0)
		return 0;
	/* Both outer openings must share the same two portal vertices. */
	int portal[4], approach[4], departure[4], opening[4];
	if (get_side_verts(portal, a, cross) != 4 || get_side_verts(approach, a, in) != 4 ||
	    get_side_verts(departure, b, out) != 4 || get_side_verts(opening, a, flank) != 4)
		return 0;
	const vms_vector *edge[2] = { NULL, NULL };
	for (int j = 0; j < 4; ++j) {
		const int v = portal[j];
		int entry = 0, exit = 0, open = 0;
		for (int k = 0; k < 4; ++k) {
			entry |= v == approach[k];
			exit |= v == departure[k];
			open |= v == opening[k];
		}
		if (entry && exit)
			edge[open] = &Vertices[v];
	}
	if (!edge[0] || !edge[1])
		return 0;
	vms_vector mid, along;
	vm_vec_avg(&mid, edge[0], edge[1]);
	if (vm_vec_normalized_dir(&along, edge[1], edge[0]) <= 2 * radius)
		return 0;
	point_seg turn[4] = { p[0], p[1], p[2], p[4] };
	object probe = { 0 };
	probe.size = radius;
	for (int j = 1; j <= 2; ++j) {
		const int side = j == 1 ? in : out;
		probe.segnum = turn[j].segnum;
		vms_vector mouth, across;
		const vms_vector normal = guidebot_side_normal(probe.segnum, side);
		compute_center_point_on_side(&mouth, &Segments[probe.segnum], side);
		if (vm_vec_normalized_dir(&across, &mouth, &mid) < radius)
			return 0;
		vm_vec_scale_add(&probe.pos, &mid, &along, radius);
		vm_vec_scale_add2(&probe.pos, &across, radius);
		vm_vec_scale_add2(&probe.pos, &normal, radius / 8);
		if (route_object_intersects_blocking_wall(&probe))
			return 0;
		turn[j].point = probe.pos;
	}
	if (!guidebot_route_legs_clear(objp, turn, 4))
		return 0;
	p[1] = turn[1];
	p[2] = turn[2];
	return 1;
}

/* A shortcut across the center can still scrape a solid lip
 * in a third room on its first half. Respect current door access. */
static int guidebot_station_lip(point_seg *p, vms_vector *mid)
{
	fvi_query query = { 0 };
	fvi_info hit = { 0 };
	query.p0 = &p->point;
	query.p1 = mid;
	query.startseg = p->segnum;
	query.rad = ConsoleObject->size;
	query.thisobjnum = ConsoleObject - Objects;
	query.flags = FQ_REUSE_HULL_MASKS | FQ_PASSABLE_WALL_CALLBACK;
	query.wall_is_passable = guidebot_crossing_door;
	return find_vector_intersection(&query, &hit) == HIT_WALL &&
	       hit.hit_side_seg != p->segnum && hit.hit_side_seg >= 0 && hit.hit_side_seg <= Highest_segment_index &&
	       hit.hit_side >= 0 && hit.hit_side < MAX_SIDES_PER_SEGMENT &&
	       Segments[hit.hit_side_seg].children[hit.hit_side] == -1;
}

/* A cramped bend may have no room at its center. Stay inside
 * the two mouths and preserve the actual passage through this cell. */
static int guidebot_station_turn(const object *objp, point_seg *p, int remaining,
                                 const fvi_info *hit, fix radius)
{
	const int room = p[1].segnum, face = hit->hit_side;
	const int end = 2 + (p[2].segnum == room);
	if (end >= remaining || room == Escort_route_goal.target_seg ||
	    Segment2s[room].special != SEGMENT_IS_NOTHING || p[0].segnum == p[end].segnum)
		return 0;
	const int entry = guidebot_open_link(room, p[0].segnum);
	if (entry < 0 || !guidebot_station_detour_link(room, p[end].segnum))
		return 0;
	const int out = find_connect_side(&Segments[p[end].segnum], &Segments[room]);
	const int w = Segments[room].sides[face].wall_num;
	const int locked = hit->hit_side_seg == room && w >= 0 && w < Num_walls &&
	                   Walls[w].type == WALL_DOOR && (Walls[w].flags & WALL_DOOR_LOCKED);
	if (out < 0)
		return 0;
	if (!locked && Escort_route_goal.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_NONE)
		return 0;
	if (locked) {
		if (Escort_route_goal.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY ||
		    guidebot_open_link(room, p[end].segnum) < 0)
			return 0;
	} else if (hit->hit_side_seg == room) {
		if (end != 3 || entry != Side_opposite[face] || Segments[room].children[face] != -1)
			return 0;
	} else if (hit->hit_side_seg != p[end].segnum || !guidebot_plain_door(room, out))
		return 0;
	object probe = { 0 };
	probe.segnum = room;
	probe.size = radius;
	if (!locked) {
		probe.pos = p[end-1].point;
		if (!route_object_intersects_blocking_wall(&probe))
			return 0;
	}
	point_seg turn[3] = { p[0], p[1], p[end] };
	guidebot_inset_turn(turn + 1, out, locked ? 7 * F1_0 / 8 : 3 * F1_0 / 4);
	if (locked) {
		vms_vector center, mouth, offset;
		compute_segment_center(&center, &Segments[room]);
		compute_center_point_on_side(&mouth, &Segments[room], entry);
		vm_vec_sub(&offset, &mouth, &center);
		vm_vec_scale_add2(&turn[1].point, &offset, 7 * F1_0 / 8);
	}
	probe.pos = turn[1].point;
	if ((locked ? route_object_intersects_blocking_wall(&probe) :
	              route_object_intersects_projected_wall(&probe, guidebot_crossing_door, NULL)) ||
	    !guidebot_route_legs_clear(objp, turn, 3))
		return 0;
	p[1] = turn[1];
	if (end == 3)
		memmove(p+2, p+3, (remaining-3) * sizeof(*p));
	return end;
}

/* A closed panel in a shallow passage can affect several consecutive
 * centers. Move away from the obstructed surface until the original
 * line is clear again. Only replace a complete, checked span. */
static int guidebot_station_lift(const object *objp, point_seg *p, int count, int face, fix radius)
{
	point_seg turn[12] = { p[0] };
	object probe = { 0 };
	probe.size = radius;
	for (int j = 1; j + 1 < count && j + 1 < 12; ++j) {
		turn[j] = p[j];
		const int room = p[j].segnum;
		if (room == Escort_route_goal.target_seg || Segment2s[room].special != SEGMENT_IS_NOTHING)
			return 0;
		probe.segnum = room;
		probe.pos = p[j].point;
		int wall, side;
		if (!route_object_blocking_face(&probe, &wall, &side))
			return 0;
		const int rejoin = wall != room;
		if (rejoin) {
			if (p[j+1].segnum != room)
				return 0;
			guidebot_inset_turn(turn + j, face, F1_0 / 4);
		} else {
			if (side != face)
				return 0;
			const vms_vector normal = guidebot_side_normal(room, face);
			vm_vec_scale_add2(&turn[j].point, &normal, radius / 4);
		}
		probe.pos = turn[j].point;
		if (route_object_intersects_blocking_wall(&probe))
			return 0;
		if (!rejoin)
			continue;
		turn[j+1] = p[j+1];
		if (!guidebot_route_legs_clear(objp, turn, j + 2))
			return 0;
		memcpy(p+1, turn+1, j * sizeof(*p));
		return j;
	}
	return 0;
}

static int guidebot_station_neighbor(int room, int side)
{
	const int child = Segments[room].children[side];
	return child >= 0 && child <= Highest_segment_index && child != Escort_route_goal.target_seg &&
	       Segment2s[child].special == SEGMENT_IS_NOTHING && guidebot_open_link(room, child) == side &&
	       level_metadata_guidebot_side_passable_current(room, side) ? child : -1;
}

/* When the first bend runs along a closed gate, the approach can
 * already be scraping the same surface. Start the trial at the live
 * actor positions. Never change either pose or the chosen objective. */
static int guidebot_station_gate(const object *objp, point_seg *p, int *count, int i, fix radius)
{
	if (i < 6 || i > 16 || i + 3 >= *count || p[i+1].segnum != p[i+2].segnum ||
	    !ConsoleObject || p[0].segnum != objp->segnum || p[0].segnum != ConsoleObject->segnum ||
	    !vm_vec_equal(&objp->pos, &ConsoleObject->pos) || vm_vec_equal(&p[0].point, &objp->pos))
		return 0;
	const int from = p[i].segnum, blocked = p[i+1].segnum, target = p[i+3].segnum;
	const int gate = guidebot_open_link(from, blocked);
	if (gate < 0 || guidebot_open_link(blocked, target) < 0 || blocked == Escort_route_goal.target_seg ||
	    Segment2s[blocked].special != SEGMENT_IS_NOTHING || Segment2s[from].special != SEGMENT_IS_NOTHING)
		return 0;
	point_seg turn[22];
	turn[0] = p[0];
	turn[0].point = objp->pos;
	turn[1] = p[0];
	if (guidebot_crossing_clear(ConsoleObject, turn, 2, ConsoleObject->size))
		return 0;
	int len = 1;
	object probe = { 0 };
	probe.size = radius;
	for (int j = 0; j < i && p[j].segnum != from; ++j) {
		if (p[j].segnum == p[j+1].segnum)
			continue;
		probe.segnum = p[j].segnum;
		probe.pos = p[j].point;
		int wall, side;
		if (Segment2s[probe.segnum].special != SEGMENT_IS_NOTHING || probe.segnum == Escort_route_goal.target_seg ||
		    !route_object_blocking_face(&probe, &wall, &side) || wall != probe.segnum)
			return 0;
		const vms_vector normal = guidebot_side_normal(wall, side);
		vm_vec_scale_add2(&probe.pos, &normal, radius / 4);
		if (route_object_intersects_blocking_wall(&probe))
			return 0;
		turn[len] = p[j];
		turn[len++].point = probe.pos;
	}
	const int in = guidebot_open_link(from, turn[len-1].segnum);
	if (in < 0 || len + 4 > i + 3)
		return 0;
	const int a = guidebot_station_neighbor(from, Side_opposite[in]);
	if (a < 0 || a == blocked)
		return 0;
	/* Look one row farther out, through bare openings only. */
	int b = -1, c = -1, across = -1;
	for (int s = 0; s < MAX_SIDES_PER_SEGMENT && c < 0; ++s) {
		b = guidebot_station_neighbor(a, s);
		if (b < 0 || b == blocked || b == from || b == target)
			continue;
		for (int t = 0; t < MAX_SIDES_PER_SEGMENT; ++t) {
			const int next = guidebot_station_neighbor(b, t);
			if (next < 0 || next == blocked || next == from || next == a || next == target ||
			    guidebot_open_link(next, target) < 0 || !level_metadata_guidebot_side_passable_current(next, guidebot_open_link(next, target)))
				continue;
			c = next;
			across = s;
			break;
		}
	}
	if (c < 0)
		return 0;
	for (int j = 0; j < *count; ++j)
		if (p[j].segnum == a || p[j].segnum == b || p[j].segnum == c)
			return 0;
	point_seg *bend = turn + len;
	bend[0] = p[i];
	vms_vector center, mouth, offset;
	compute_segment_center(&center, &Segments[from]);
	compute_center_point_on_side(&mouth, &Segments[from], in);
	vm_vec_sub(&offset, &mouth, &center);
	guidebot_inset_turn(bend, Side_opposite[gate], F1_0 / 4);
	vm_vec_scale_add2(&bend[0].point, &offset, F1_0 / 4);
	bend[1].segnum = a;
	bend[2].segnum = b;
	bend[3].segnum = c;
	bend[4] = p[i+3];
	for (int j = 1; j <= 3; ++j)
		compute_segment_center(&bend[j].point, &Segments[bend[j].segnum]);
	for (int s = 0; s < MAX_SIDES_PER_SEGMENT; ++s) {
		if (s == across || s == Side_opposite[across] || Segments[a].children[s] != -1 ||
		    Segments[a].children[Side_opposite[s]] != -1)
			continue;
		const vms_vector normal = guidebot_side_normal(a, s);
		vm_vec_scale_add2(&bend[1].point, &normal, radius / 8);
		break;
	}
	probe.segnum = b;
	probe.pos = bend[2].point;
	int wall, side;
	if (!route_object_blocking_face(&probe, &wall, &side) || wall != b)
		return 0;
	const vms_vector normal = guidebot_side_normal(b, side);
	vm_vec_scale_add2(&bend[2].point, &normal, radius / 2);
	for (int j = 0; j < 4; ++j) {
		probe.pos = bend[j].point;
		probe.segnum = bend[j].segnum;
		if (route_object_intersects_blocking_wall(&probe))
			return 0;
	}
	if (!guidebot_route_legs_clear(objp, turn, len + 5))
		return 0;
	memcpy(p, turn+1, (len+3) * sizeof(*p));
	memmove(p+len+3, p+i+3, (*count-i-3) * sizeof(*p));
	*count -= i - len;
	return len + 2;
}


/* Repeated bends in a tunnel can consume the normal repair budget.
 * Where the next opening already has a retained crossing, try a single
 * inset at the preceding center. Do not add another search or waypoint. */
static int guidebot_station_tunnel(const object *objp, point_seg *p, int face, fix radius)
{
	const int room = p[1].segnum;
	const int entry = guidebot_open_link(room, p[0].segnum);
	if (entry < 0 || p[2].segnum != p[3].segnum || room == Escort_route_goal.target_seg ||
	    Segment2s[room].special != SEGMENT_IS_NOTHING ||
	    guidebot_open_link(room, p[2].segnum) != Side_opposite[entry] ||
	    Segments[room].children[face] != -1 || Segments[room].children[Side_opposite[face]] != -1)
		return 0;
	point_seg turn[3] = { p[0], p[1], p[2] };
	guidebot_inset_turn(turn+1, Side_opposite[face], F1_0 / 8);
	object probe = { 0 };
	probe.segnum = room;
	probe.size = radius;
	probe.pos = turn[1].point;
	if (route_object_intersects_blocking_wall(&probe) || !guidebot_route_legs_clear(objp, turn, 3))
		return 0;
	p[1] = turn[1];
	return 1;
}

static int guidebot_station_panel_detour(const object *objp, point_seg *path, int *count, int index)
{
	const int start = path[index].segnum, blocked = path[index + 1].segnum;
	if (start == blocked || guidebot_open_link(start, blocked) < 0)
		return 0;
	for (int resume = index + 2; resume < *count && resume <= index + 4; ++resume) {
		const int skipped = path[resume - 1].segnum, target = path[resume].segnum;
		if (skipped == Escort_route_goal.target_seg || Segment2s[skipped].special != SEGMENT_IS_NOTHING ||
		    (skipped != target && guidebot_open_link(skipped, target) < 0))
			break;
		if (target == blocked || target == start)
			continue;
		for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
			const int middle = Segments[start].children[side];
			if (middle < 0 || middle > Highest_segment_index || middle == blocked || middle == target ||
			    middle == Escort_route_goal.target_seg || (index && middle == path[index - 1].segnum) ||
			    Segment2s[middle].special != SEGMENT_IS_NOTHING ||
			    !guidebot_station_detour_link(start, middle) || !guidebot_station_detour_link(middle, target) ||
			    (guidebot_open_link(start, middle) < 0 && guidebot_open_link(middle, target) < 0))
				continue;
			point_seg trial[3] = { path[index], path[index], path[resume] };
			trial[1].segnum = middle;
			compute_segment_center(&trial[1].point, &Segments[middle]);
			if (!guidebot_route_legs_clear(objp, trial, 3))
				continue;
			path[index + 1] = trial[1];
			memmove(path + index + 2, path + resume, (*count - resume) * sizeof(*path));
			*count -= resume - index - 2;
			return 1;
		}
	}
	return 0;
}

/* A narrow trigger approach can put both room centers and their crossing
 * against the same wall. Keep the endpoint in the trigger room and shift
 * the three points together only if both ships can follow the new legs. */
static void guidebot_align_trigger_approach(const object *objp, point_seg *p, fix radius)
{
	if (p[2].segnum != p[3].segnum || p[3].segnum != Escort_route_goal.objective_seg ||
	    guidebot_open_link(p[0].segnum, p[1].segnum) < 0 ||
	    guidebot_open_link(p[1].segnum, p[2].segnum) < 0)
		return;
	object probe = { 0 };
	probe.size = radius;
	probe.pos = p[1].point;
	probe.segnum = p[1].segnum;
	int room, side;
	if (!route_object_blocking_face(&probe, &room, &side) || room != probe.segnum ||
	    side < 0 || side >= MAX_SIDES_PER_SEGMENT || Segments[room].children[side] != -1)
		return;
	const vms_vector normal = guidebot_side_normal(room, side);
	point_seg turn[4] = { p[0], p[1], p[2], p[3] };
	for (int i = 1; i < 4; ++i) {
		vm_vec_scale_add2(&turn[i].point, &normal, radius / 2);
		probe.pos = turn[i].point;
		probe.segnum = turn[i].segnum;
		if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
			return;
	}
	if (guidebot_route_legs_clear(objp, turn, 4))
		memcpy(p + 1, turn + 1, 3 * sizeof(*p));
}

struct guidebot_detour_hits {
	int first, last;
};

static int guidebot_route_find_blocked_segment(object *objp, point_seg *psegs,
	int *count, int start_seg, int end_seg, int *avoid_segment, int capacity, struct guidebot_detour_hits *hits)
{
	int i;
	fix radius;

	int num_points = *count;
	const int repairing = hits && !avoid_segment;
	const int clear_tail = repairing ? num_points - hits->last - 2 : 0;
	/* Bound local corrections, including rejected attempts.
	 * Long object paths can traverse several separate bends.
	 * Allow a second group only beyond a standard safe path. */
	const int repair_limit = num_points > 2 * MAX_PATH_LENGTH && guidebot_object_order() ? 8 : 4;
	const int recess = capacity && Escort_route_goal.active &&
	                   Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL &&
	                   Escort_route_goal.target_seg != Escort_route_goal.objective_seg;
	int repairs = 0, missed = -1, tried_bypass = 0;
	if (!objp || !psegs || num_points < 2 || (!avoid_segment && !capacity))
		return 0;
	radius = objp->size;
	if (ConsoleObject && ConsoleObject->size > radius)
		radius = ConsoleObject->size;
	if (capacity && (guidebot_object_order() || Escort_special_goal == ESCORT_GOAL_ENERGYCEN))
		repairs += guidebot_shift_start(objp, psegs, radius);
	/* The first pass already swept the unchanged prefix and suffix.
	 * Count the suffix from the end as repairs can insert points. */
	for (i = repairing ? hits->first : 0; i + 1 + clear_tail < num_points; ++i) {
		if (repairing && repairs >= repair_limit)
			break;
		fvi_info hit_data;
		fvi_query query;
		int hit_type;
		int blocked_segment;
		const int prior_repairs = repairs;

		memset(&query, 0, sizeof(query));
		memset(&hit_data, 0, sizeof(hit_data));
		query.p0 = &psegs[i].point;
		query.p1 = &psegs[i + 1].point;
		query.startseg = psegs[i].segnum;
		query.rad = radius;
		query.thisobjnum = objp - Objects;
		query.flags = FQ_PASSABLE_WALL_CALLBACK;
		if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN)
			query.flags |= FQ_REUSE_HULL_MASKS;
		query.wall_is_passable = guidebot_route_wall_is_passable;
		hit_type = find_vector_intersection(&query, &hit_data);
		if (hits && avoid_segment && hit_type != HIT_NONE) {
			if (hits->first < 0)
				hits->first = i;
			hits->last = i;
		}
		if (recess && repairs < repair_limit && hit_type == HIT_WALL &&
		    guidebot_trim_recess_turn(objp, psegs, count, i)) {
			++repairs;
			num_points = *count;
			continue;
		}
		if (hit_type == HIT_NONE) {
			if (capacity && repairs < repair_limit && i > 0 && i + 2 < num_points && guidebot_object_order() &&
			    guidebot_shift_door_exit(objp, psegs + i - 1, radius)) {
				++repairs;
				continue;
			}
			/* An interior chord can graze a third cell on the
			 * first half only. Drop the redundant center only
			 * after confirming the complete replacement leg. */
			if (capacity && repairs < repair_limit && i > 0 && i + 2 < num_points &&
			    psegs[i].segnum == psegs[i+1].segnum &&
			    (guidebot_object_order() || (Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_NONE &&
			                                  Escort_special_goal == ESCORT_GOAL_ENERGYCEN &&
			                                  vm_vec_dist_quick(&psegs[i].point, &psegs[i+1].point) > radius * 2)) &&
			    psegs[i].segnum != psegs[i+2].segnum &&
			    guidebot_open_link(psegs[i].segnum, psegs[i+2].segnum) >= 0) {
				int mask = get_seg_masks(&psegs[i+1].point, psegs[i].segnum, radius, __FILE__, __LINE__).sidemask;
				if (mask && (mask & (mask - 1))) {
					vms_vector mid = guidebot_midpoint(&psegs[i].point, &psegs[i+1].point);
					point_seg replacement[2] = { psegs[i], psegs[i+2] };
					if ((guidebot_object_order() ?
					     !guidebot_route_waypoint_leg_clear(objp, &psegs[i].point, psegs[i].segnum, &mid) :
					     ConsoleObject && guidebot_station_lip(psegs+i, &mid)) &&
					    guidebot_route_legs_clear(objp, replacement, 2)) {
						memmove(psegs+i+1, psegs+i+2, (num_points-i-2) * sizeof(*psegs));
						*count = --num_points;
						++repairs;
						continue;
					}
				}
			}
			if (capacity && hit_data.hit_seg != psegs[i+1].segnum && i + 2 < num_points &&
			    repairs < repair_limit && (guidebot_object_order() || Escort_special_goal == ESCORT_GOAL_ENERGYCEN)) {
				++repairs;
				if (!guidebot_keep_crossing_room(objp, psegs + i, radius, 0) && guidebot_object_order() &&
				    guidebot_try_open_bend(objp, psegs, count, i, radius, 1)) {
					num_points = *count;
					i = i < 7 ? -1 : i - 7;
				}
			}
			continue;
		}
		if (capacity && repairs == repair_limit && hit_type == HIT_WALL &&
		    Escort_special_goal == ESCORT_GOAL_ENERGYCEN && i + 3 < num_points &&
		    hit_data.hit_side_seg == psegs[i].segnum && hit_data.hit_side >= 0 &&
		    hit_data.hit_side < MAX_SIDES_PER_SEGMENT && psegs[i+2].segnum == psegs[i+3].segnum &&
		    Segments[hit_data.hit_side_seg].children[hit_data.hit_side] == -1) {
			++repairs;
			if (guidebot_station_tunnel(objp, psegs+i, hit_data.hit_side, radius)) {
				++i;
				continue;
			}
		}
		if (capacity && repairs < repair_limit && hit_type == HIT_WALL &&
		    Escort_special_goal == ESCORT_GOAL_ENERGYCEN && i + 2 < num_points &&
		    hit_data.hit_side >= 0 && hit_data.hit_side < MAX_SIDES_PER_SEGMENT) {
			if (repairing && i + 4 < num_points && hit_data.hit_side_seg == psegs[i+1].segnum &&
			    guidebot_station_edge(objp, psegs + i, radius, hit_data.hit_side)) {
				memmove(psegs+i+3, psegs+i+4, (num_points-i-4) * sizeof(*psegs));
				*count = --num_points;
				++repairs;
				i += 2;
				continue;
			}
			if (hit_data.hit_side_seg != psegs[i+1].segnum ||
			    (Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY &&
			     Segments[hit_data.hit_side_seg].children[hit_data.hit_side] >= 0)) {
				const int start = i - (i > 0 && psegs[i].segnum == hit_data.hit_side_seg &&
				                       psegs[i].segnum == psegs[i+1].segnum);
				const int end = guidebot_station_turn(objp, psegs + start, num_points - start, &hit_data, radius);
				if (end) {
					++repairs;
					num_points -= end - 2;
					*count = num_points;
					i = start + 1;
					continue;
				}
			}
		}
		if (capacity && repairs < repair_limit && hit_type == HIT_WALL && hit_data.hit_side_seg >= 0 &&
		    hit_data.hit_side_seg <= Highest_segment_index && hit_data.hit_side >= 0 &&
		    hit_data.hit_side < MAX_SIDES_PER_SEGMENT &&
		    Segments[hit_data.hit_side_seg].children[hit_data.hit_side] == -1) {
			++repairs;
			if ((repairs == 1 && guidebot_object_order() && i + 4 < *count && guidebot_short_bend(objp, psegs + i)) ||
			    (repairs == 1 && (guidebot_try_taper(objp, psegs, *count, i, radius) ||
			                      guidebot_try_open_bend(objp, psegs, count, i, radius, 0) ||
			                      guidebot_skew_crossing(objp, psegs, count, i, &hit_data, radius))) ||
			    (i > 0 && i + 2 < num_points && guidebot_object_order() &&
			     guidebot_flat_crossing(objp, psegs + i, radius)) ||
			    guidebot_restore_turn(objp, psegs, count, capacity, i, radius) ||
			    guidebot_shift_clearance(objp, psegs, *count, i, &hit_data, radius, !avoid_segment) ||
			    (repairs == 1 && (guidebot_shift_pair(objp, psegs, *count, i, &hit_data, radius) ||
			                      guidebot_shift_door_approach(objp, psegs, *count, i, &hit_data, radius) ||
			                      guidebot_widen_crossing(objp, psegs, *count, i, &hit_data, radius))) ||
			    (i + 2 < num_points && hit_data.hit_side_seg != psegs[i].segnum &&
			     hit_data.hit_side_seg != psegs[i+1].segnum &&
			     (guidebot_keep_crossing_room(objp, psegs + i, radius, 1) ||
			      (i + 3 < num_points && guidebot_object_order() && guidebot_shared_turn(objp, psegs + i, radius)))) ||
			    (guidebot_object_order() && i + 2 < num_points && guidebot_settle_crossing(objp, psegs + i, radius, &hit_data)) ||
			    (guidebot_object_order() &&
			     (guidebot_turn_at_lip(objp, psegs, count, capacity, i, radius, &hit_data) ||
			      (i + 2 < num_points && hit_data.hit_side_seg == psegs[i].segnum &&
			       psegs[i+1].segnum == Escort_route_goal.target_seg &&
			       guidebot_keep_crossing_room(objp, psegs + i, radius, 1)))) ||
			    (Escort_special_goal == ESCORT_GOAL_ENERGYCEN && i + 2 < num_points &&
			     guidebot_station_rim(objp, psegs + i, radius, &hit_data)) ||
			    guidebot_shift_pickup_path(objp, psegs, *count, i, &hit_data, radius) ||
			    (guidebot_object_order() && i + 2 < num_points &&
			     (guidebot_inset_bend(objp, psegs + i, &hit_data, radius, i + 3 < num_points) ||
			      (i > 0 && guidebot_inset_pair(objp, psegs + i, &hit_data, radius))))) {
				num_points = *count;
				/* Fixing the departure can make the preceding bend
				 * repairable. Revisit only that rejected leg. */
				if (i > 0 && missed == i - 1 && repairs < repair_limit) {
					--i;
					missed = -1;
				}
				--i;
				continue;
			}
			/* Drop a redundant crossing only if the larger hull can reach the next point. */
			if (!avoid_segment && i + 3 < num_points && psegs[i+1].segnum == psegs[i+2].segnum &&
			    guidebot_open_link(psegs[i].segnum, psegs[i+1].segnum) >= 0) {
				query.p1 = &psegs[i+2].point;
				fvi_info alternate = { 0 };
				if (find_vector_intersection(&query, &alternate) == HIT_NONE) {
					memmove(psegs+i+1,psegs+i+2,(num_points-i-2)*sizeof(*psegs));
					*count = --num_points;
					continue;
				}
			}
		}
		/* Keep a usable crossing. Only replace an occupied center after
		 * the existing adjustments have declined the solid-face hit. */
		if (capacity && prior_repairs < repair_limit && hit_type == HIT_WALL &&
		    Escort_special_goal == ESCORT_GOAL_ENERGYCEN && i + 3 < num_points &&
		    hit_data.hit_side_seg == psegs[i+1].segnum && hit_data.hit_side >= 0 &&
		    hit_data.hit_side < MAX_SIDES_PER_SEGMENT && psegs[i+1].segnum == psegs[i+2].segnum &&
		    Segments[hit_data.hit_side_seg].children[hit_data.hit_side] == -1 &&
		    guidebot_station_turn(objp, psegs+i, num_points-i, &hit_data, radius)) {
			*count = --num_points;
			++i;
			continue;
		}
		if (capacity && repairs < repair_limit && hit_type == HIT_WALL && guidebot_object_order() &&
		    i > 0 && i + 2 < num_points && hit_data.hit_side_seg == psegs[i].segnum &&
		    hit_data.hit_side >= 0 && hit_data.hit_side < MAX_SIDES_PER_SEGMENT &&
		    guidebot_clear_panel(objp, psegs + i, hit_data.hit_side, radius)) {
			++repairs;
			continue;
		}
		if (capacity && repairs < repair_limit && hit_type == HIT_WALL &&
		    (guidebot_object_order() || Escort_special_goal == ESCORT_GOAL_ENERGYCEN) &&
		    hit_data.hit_side_seg == psegs[i+1].segnum && hit_data.hit_side >= 0 &&
		    hit_data.hit_side < MAX_SIDES_PER_SEGMENT) {
			const int w = Segments[hit_data.hit_side_seg].sides[hit_data.hit_side].wall_num;
			if (w >= 0 && w < Num_walls && Walls[w].type == WALL_CLOSED) {
				if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN && Escort_route_goal.active &&
				    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT &&
				    psegs[i].segnum != psegs[i+1].segnum) {
					const int end = guidebot_station_gate(objp, psegs, count, i, radius);
					if (end) {
						++repairs;
						num_points = *count;
						i = end;
						continue;
					}
					const int lifted = guidebot_station_lift(objp, psegs+i, num_points-i, hit_data.hit_side, radius);
					if (lifted) {
						++repairs;
						i += lifted;
						continue;
					}
				}
				int resume;
				++repairs;
				if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN && guidebot_station_panel_detour(objp, psegs, count, i)) {
					num_points = *count;
					continue;
				}
				if (guidebot_object_order() && guidebot_refit_corridor(objp, psegs, count, capacity, i, radius, &resume)) {
					num_points = *count;
					i = resume - 1;
					continue;
				}
			}
		}
		/* Only bypass a station bend on the selected retry. Doing so
		 * earlier can change the randomized search for the station. */
		const int station_turn = repairing && Escort_special_goal == ESCORT_GOAL_ENERGYCEN &&
		                         hit_type == HIT_WALL && hit_data.hit_side_seg == psegs[i+1].segnum &&
		                         hit_data.hit_side >= 0 && hit_data.hit_side < MAX_SIDES_PER_SEGMENT &&
		                         Segments[hit_data.hit_side_seg].children[hit_data.hit_side] == -1;
		if (capacity && prior_repairs < repair_limit && !tried_bypass &&
		    hit_type == HIT_WALL && (guidebot_object_order() || station_turn)) {
			repairs = prior_repairs + 1;
			tried_bypass = 1;
			if (guidebot_bypass_thin_turn(objp, psegs, count, capacity, i, radius, NULL)) {
				num_points = *count;
				i -= i > 1 ? 2 : 1;
				continue;
			}
		}
		/* Direct orders allow local repairs but no new graph search. */
		if (!avoid_segment) {
			missed = i;
			continue;
		}
		/* A shooting objective can occupy a shallow segment whose center
		 * overlaps the switch itself. Keep its approach available so normal
		 * aiming and collision handling can activate the wall from outside */
		if (hit_type == HIT_WALL && i + 2 == num_points &&
		    psegs[i + 1].segnum == end_seg && Escort_route_goal.active &&
		    Escort_route_goal.target_seg == end_seg &&
		    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
		    hit_data.hit_side_seg == Escort_route_goal.objective_seg &&
		    hit_data.hit_side == Escort_route_goal.objective_side)
			continue;
		/* The center of a thin cell can intersect a permanent grate.
		 * Allow the same bounded retry around this interior room. */
		int closed = 0;
		if (hit_type == HIT_WALL && i && hit_data.hit_side_seg == psegs[i+1].segnum && hit_data.hit_side >= 0 &&
		    hit_data.hit_side < MAX_SIDES_PER_SEGMENT && guidebot_object_order()) {
			const int w = Segments[hit_data.hit_side_seg].sides[hit_data.hit_side].wall_num;
			closed = w >= 0 && w < Num_walls && Walls[w].type == WALL_CLOSED;
		}
		if (!closed && !guidebot_route_hit_is_closed_trigger_barrier(&hit_data)) {
			object probe;
			int clearance;
			/* Android route navigation: reject an interior waypoint whose
			 * collision shell intersects solid level geometry.  Door contacts
			 * still belong to normal interaction and frontier handling */
			if (hit_type != HIT_WALL || hit_data.hit_side_seg < 0 ||
			    hit_data.hit_side_seg > Highest_segment_index ||
			    hit_data.hit_side < 0 || hit_data.hit_side >= MAX_SIDES_PER_SEGMENT ||
			    Segments[hit_data.hit_side_seg].sides[hit_data.hit_side].wall_num >= 0)
				continue;
			memset(&probe, 0, sizeof(probe));
			probe.pos = psegs[i + 1].point;
			probe.segnum = psegs[i + 1].segnum;
			probe.size = radius;
			if (!object_intersects_wall(&probe))
				continue;
			compute_segment_center(&probe.pos, &Segments[probe.segnum]);
			if (!object_intersects_wall(&probe))
				continue;
			/* The topology cache excludes isolated skewed centers from its
			 * narrow components. Those can still have usable physical paths */
			clearance = level_metadata_segment_clearance_current(probe.segnum);
			if (clearance <= 0 || clearance >= objp->size) {
				/* The station search will not retry this occupied center.
				 * Try one adjacent room and rejoin the original corridor. */
				if (capacity && prior_repairs < repair_limit && Escort_special_goal == ESCORT_GOAL_ENERGYCEN &&
				    hit_data.hit_side_seg == psegs[i + 1].segnum && Segments[probe.segnum].children[hit_data.hit_side] == -1 &&
				    guidebot_station_panel_detour(objp, psegs, count, i))
					num_points = *count;
				continue;
			}
		}
		/* A collision against an unrelated side of the segment being left can
		 * be a harmless consequence of move_towards_outside.  The failure this
		 * recovery addresses is an unoccupiable destination waypoint whose
		 * collision shell overlaps a still-closed, trigger-retractable wall
		 * or confirmed narrow solid geometry */
		if (hit_data.hit_side_seg != psegs[i + 1].segnum)
			continue;
		/* Avoid the interior segment reached by this bad leg.  Avoiding only
		 * the crossed edge can let the breadth-first search enter the same
		 * too-tight pocket from its other side on the retry. */
		blocked_segment = psegs[i + 1].segnum;
		if (blocked_segment == start_seg || blocked_segment == end_seg)
			blocked_segment = psegs[i].segnum;
		if (blocked_segment == start_seg || blocked_segment == end_seg ||
		    blocked_segment < 0 || blocked_segment > Highest_segment_index)
			continue;
		/* The remaining legs have not yet been checked */
		if (hits)
			hits->last = num_points - 2;
		*avoid_segment = blocked_segment;
		return 1;
	}
	return 0;
}

/* Check the pilot and companion independently through a small interval.
 * The full-segment sweep can miss a lip near the start of a turn. */
static int guidebot_short_sweep(const object *actor, const point_seg *from, const point_seg *to, wall *opening)
{
	const int distance = vm_vec_dist(&from->point, &to->point);
	if (!distance)
		return from->segnum == to->segnum;
	const int samples = min(160, 1 + distance / max(1, actor->size / 2));
	vms_vector start = from->point;
	fvi_query query = { 0 };
	query.startseg = from->segnum;
	query.rad = actor->size;
	query.thisobjnum = actor - Objects;
	query.flags = FQ_GET_SEGLIST | FQ_PASSABLE_WALL_CALLBACK;
	guidebot_sweep_walls(&query, actor, opening);
	for (int i = 1; i <= samples; ++i) {
		vms_vector end = {
			from->point.x + (fix) (((fix64) to->point.x - from->point.x) * i / samples),
			from->point.y + (fix) (((fix64) to->point.y - from->point.y) * i / samples),
			from->point.z + (fix) (((fix64) to->point.z - from->point.z) * i / samples)
		};
		fvi_info hit = { 0 };
		query.p0 = &start;
		query.p1 = &end;
		if (find_vector_intersection(&query, &hit) != HIT_NONE ||
		    (hit.hit_seg != from->segnum && hit.hit_seg != to->segnum) || hit.n_segs >= MAX_FVI_SEGS)
			return 0;
		for (int j = 0; j < hit.n_segs; ++j)
			if (hit.seglist[j] != from->segnum && hit.seglist[j] != to->segnum)
				return 0;
		query.startseg = hit.hit_seg;
		start = end;
	}
	return query.startseg == to->segnum;
}

static int guidebot_boss_passage_clear(const object *actor, const point_seg *from, const point_seg *to)
{
	return guidebot_short_sweep(actor, from, to, NULL);
}

/* A short expanding connector can put its center far to the side
 * of the entrance. Finish crossing before steering into the larger
 * room. Keep the original entrance point and the outgoing center. */
static void guidebot_station_flare(const object *buddy, point_seg *p, int *count, fix radius)
{
	if (*count < 5 || p[0].segnum == p[1].segnum || p[1].segnum != p[2].segnum ||
	    p[3].segnum != p[4].segnum || p[1].segnum == p[3].segnum ||
	    Segment2s[p[1].segnum].special != SEGMENT_IS_NOTHING)
		return;
	const int room = p[1].segnum;
	const int side = guidebot_open_link(room, p[3].segnum);
	if (side < 0 || Segments[room].children[Side_opposite[side]] != p[0].segnum ||
	    p[0].segnum == p[3].segnum)
		return;
	vms_vector entrance, exit;
	compute_center_point_on_side(&entrance, &Segments[room], Side_opposite[side]);
	compute_center_point_on_side(&exit, &Segments[room], side);
	const vms_vector normal = guidebot_side_normal(room, Side_opposite[side]);
	const fix depth = vm_dist_to_plane(&exit, &normal, &entrance);
	if (depth <= 0 || depth >= radius || vm_vec_dist_quick(&p[1].point, &p[2].point) < 2 * radius ||
	    guidebot_route_legs_clear(buddy, p + 1, 2))
		return;
	point_seg turn[3] = { p[1], p[3], p[4] };
	vm_vec_scale_add(&turn[1].point, &entrance, &normal, depth + 2 * radius);
	object probe = { 0 };
	probe.pos = turn[1].point;
	probe.segnum = turn[1].segnum;
	probe.size = radius;
	if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe) ||
	    !guidebot_route_legs_clear(buddy, turn, 3))
		return;
	for (int i = 1; i < 3; ++i)
		if (!guidebot_boss_passage_clear(buddy, &turn[i-1], &turn[i]) ||
		    !guidebot_boss_passage_clear(ConsoleObject, &turn[i-1], &turn[i]))
			return;
	p[2] = turn[1];
	memmove(p + 3, p + 4, (*count - 4) * sizeof(*p));
	--*count;
}

/* A retry can avoid at most two open, directed connections. Leave a
 * closed door or an obstructed endpoint to the ordinary action path. */
static int guidebot_boss_blocked_edges(const object *buddy, const point_seg *path, int length, int edges[2][2])
{
	if (!ConsoleObject || length <= 0)
		return -1;
	const point_seg pilot = { ConsoleObject->segnum, ConsoleObject->pos };
	const point_seg companion = { buddy->segnum, buddy->pos };
	if (!guidebot_boss_passage_clear(ConsoleObject, &pilot, path) ||
	    !guidebot_boss_passage_clear(buddy, &companion, path))
		return -1;
	int count = 0;
	for (int i = 1; i < length; ++i) {
		const point_seg *from = &path[i - 1], *to = &path[i];
		if (guidebot_boss_passage_clear(ConsoleObject, from, to) && guidebot_boss_passage_clear(buddy, from, to))
			continue;
		if (count == 2 || from->segnum == to->segnum || guidebot_open_link(from->segnum, to->segnum) < 0)
			return -1;
		edges[count][0] = from->segnum;
		edges[count++][1] = to->segnum;
	}
	return count;
}

static int station_point_fits(const point_seg *point, fix radius)
{
	object probe = { 0 };
	probe.size = radius;
	probe.segnum = point->segnum;
	probe.pos = point->point;
	return check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe);
}

/* Connect short runs of occupied centers without ever installing a
 * partial path. Store one predecessor per reachable position, so the
 * cost is bounded by adjacent layers rather than whole paths. */
enum { STATION_RUN = 5, STATION_POINTS = 16 };
struct station_layer {
	point_seg point[STATION_POINTS];
	int parent[STATION_POINTS];
	int count;
};

static int station_leg_clear(const object *buddy, point_seg from, point_seg to)
{
	point_seg leg[3] = { from, to, from };
	return guidebot_route_legs_clear(buddy, leg, 3) &&
	       guidebot_boss_passage_clear(ConsoleObject, &from, &to) &&
	       guidebot_boss_passage_clear(buddy, &from, &to);
}

/* A short turn may graze the outer corner even with clear centers.
 * Try moving one or both ends of the crossing along the inward normal.
 * If the far side is too shallow, turn closer to the outgoing portal. */
static int guidebot_inset_station_turn(const object *buddy, point_seg *p, fix radius, const fvi_info *hit)
{
	const int room = hit->hit_side_seg, face = hit->hit_side;
	if ((room != p[1].segnum && room != p[2].segnum) || face < 0 || face >= MAX_SIDES_PER_SEGMENT ||
	    Segments[room].children[face] != -1 || Segments[room].sides[face].wall_num >= 0 ||
	    guidebot_open_link(p[1].segnum, p[2].segnum) < 0 ||
	    Segment2s[p[1].segnum].special != SEGMENT_IS_NOTHING ||
	    Segment2s[p[2].segnum].special != SEGMENT_IS_NOTHING)
		return 0;
	const vms_vector normal = guidebot_side_normal(room, face);
	const int contact = room == p[1].segnum ? 1 : 2;
	for (int attempt = 0; attempt < 5; ++attempt) {
		point_seg turn[4] = { p[0], p[1], p[2], p[3] };
		if (attempt < 4) {
			const fix shift = attempt < 2 ? radius / 8 : 3 * radius / 4;
			vm_vec_scale_add2(&turn[contact].point, &normal, shift);
			if (attempt & 1)
				vm_vec_scale_add2(&turn[3 - contact].point, &normal, shift);
		} else {
			if (contact != 2 || p[3].segnum == room)
				return 0;
			const int exit = guidebot_open_link(room, p[3].segnum);
			if (exit < 0)
				return 0;
			vms_vector mouth, offset;
			compute_center_point_on_side(&mouth, &Segments[room], exit);
			vm_vec_sub(&offset, &p[2].point, &mouth);
			vm_vec_scale_add(&turn[2].point, &mouth, &offset, F1_0 / 8);
		}
		if (!station_point_fits(&turn[1], radius) || !station_point_fits(&turn[2], radius) ||
		    !station_leg_clear(buddy, turn[1], turn[2]) || !station_leg_clear(buddy, turn[0], turn[1]) ||
		    !station_leg_clear(buddy, turn[2], turn[3]))
			continue;
		p[1] = turn[1];
		p[2] = turn[2];
		return 1;
	}
	return 0;
}


static void station_add_point(const object *buddy, struct station_layer *layer, const point_seg *center,
                              const vms_vector *target, fix amount, fix radius, int *budget)
{
	if (*budget <= 0 || layer->count >= STATION_POINTS)
		return;
	point_seg *trial = layer->point + layer->count;
	trial->segnum = center->segnum;
	vms_vector offset;
	vm_vec_sub(&offset, target, &center->point);
	vm_vec_scale_add(&trial->point, &center->point, &offset, amount);
	if (!station_point_fits(trial, radius))
		return;
	for (int i = 0; i < layer[-1].count && *budget > 0; ++i) {
		--*budget;
		if (station_leg_clear(buddy, layer[-1].point[i], *trial)) {
			layer->parent[layer->count++] = i;
			break;
		}
	}
}

enum station_fit { STATION_RIM, STATION_CENTER, STATION_CORNER };

static int station_fit_run(const object *buddy, point_seg *start, int *count, int end,
                           const int *rooms, int length, int terminal, enum station_fit fit, int side, fix radius, int *budget)
{
	if (length < 1 || length > STATION_RUN || end >= *count || end < length + !terminal)
		return 0;
	struct station_layer layers[STATION_RUN + 1];
	layers[0].point[0] = start[0];
	layers[0].count = 1;
	for (int j = 1; j <= length; ++j) {
		struct station_layer *layer = layers + j;
		layer->count = 0;
		point_seg center;
		const int room = rooms[j - 1];
		center.segnum = room;
		compute_segment_center(&center.point, &Segments[room]);
		station_add_point(buddy, layer, &center, &center.point, 0, radius, budget);
		if (fit == STATION_RIM) {
			if (guidebot_station_neighbor(room, side) < 0)
				return 0;
			vms_vector lip;
			compute_center_point_on_side(&lip, &Segments[room], side);
			for (int scale = 4; scale <= 16; scale *= 2)
				station_add_point(buddy, layer, &center, &lip, F1_0 - F1_0 / scale, radius, budget);
		} else {
			for (int f = 0; f < MAX_SIDES_PER_SEGMENT; ++f) {
				if (Segments[room].children[f] < 0)
					continue;
				vms_vector mouth;
				compute_center_point_on_side(&mouth, &Segments[room], f);
				if (fit == STATION_CENTER)
					station_add_point(buddy, layer, &center, &mouth, 3 * F1_0 / 8, radius, budget);
				else if (Segments[room].children[f] == (j == length ? start[end].segnum : rooms[j])) {
					for (int n = 1; n < 8; n += 2)
						station_add_point(buddy, layer, &center, &mouth, n * F1_0 / 8, radius, budget);
				}
			}
			for (int v = 0; v < 8 && (fit == STATION_CORNER || !layer->count); ++v)
				station_add_point(buddy, layer, &center, &Vertices[Segments[room].verts[v]],
				                  fit == STATION_CENTER ? F1_0 / 8 : F1_0 / 2, radius, budget);
		}
		if (!layer->count)
			return 0;
	}
	for (int i = 0; i < layers[length].count; ++i) {
		if (!terminal) {
			if (*budget <= 0)
				return 0;
			--*budget;
			if (!station_leg_clear(buddy, layers[length].point[i], start[end]))
				continue;
		}
		int at = i;
		for (int j = length; j; --j) {
			start[j] = layers[j].point[at];
			at = layers[j].parent[at];
		}
		const int drop = end - length - (terminal ? 0 : 1);
		if (!terminal)
			memmove(start + length + 1, start + end, (*count - end) * sizeof(*start));
		*count -= drop;
		return 1;
	}
	return 0;
}

static int station_refit(const object *buddy, point_seg *p, int *count, const fvi_info *hit, fix radius, int *budget)
{
	const int left = *count;
	if (left < 3 || *budget <= 0)
		return 0;
	const int a = p[0].segnum, b = p[1].segnum, c = p[2].segnum;
	if (a != b && b == c && left == 3 && b == Escort_route_goal.target_seg &&
	    Segment2s[b].special == SEGMENT_IS_FUELCEN &&
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_NONE)
		return station_fit_run(buddy, p, count, 2, &b, 1, 1, STATION_CENTER, 0, radius, budget);

	/* Both unmarked links of a cramped corner may have an open
	 * parallel route through a common neighbor. */
	if (a == b || hit->hit_side < 0 || hit->hit_side >= MAX_SIDES_PER_SEGMENT)
		return 0;
	if (b == c && left >= 7 && p[3].segnum == p[4].segnum && p[5].segnum == p[6].segnum) {
		const int blocked = p[3].segnum, exit = p[5].segnum;
		if (blocked == b || blocked == exit || exit == b || blocked == Escort_route_goal.target_seg ||
		    blocked == Escort_route_goal.objective_seg || blocked == Escort_route_goal.guidance_seg ||
		    Segment2s[blocked].special != SEGMENT_IS_NOTHING ||
		    guidebot_open_link(b, blocked) < 0 || guidebot_open_link(blocked, exit) < 0)
			return 0;
		for (int s = 0; s < 6; ++s) {
			const int next = guidebot_station_neighbor(b, s);
			if (next < 0 || next == exit || next == a || next == blocked || (left > 7 && next == p[7].segnum) ||
			    guidebot_open_link(next, exit) < 0)
				continue;
			const int rooms[3] = { b, next, exit };
			if (hit->hit_side_seg != b && station_fit_run(buddy, p, count, 6, rooms, 3, 0, STATION_CENTER, 0, radius, budget))
				return 1;
			if (left > 7 && station_fit_run(buddy, p, count, 7, rooms, 3, 0, STATION_CORNER, 0, radius, budget))
				return 1;
		}
		/* A third room sharing the inside edge can give both hulls
		 * space to round the corner. Keep both original rooms and
		 * recheck the full approach before replacing any points. */
		for (int side = 0; side < MAX_SIDES_PER_SEGMENT && *budget > 0; ++side) {
			const int next = guidebot_station_neighbor(b, side);
			if (next < 0 || next == a || next == blocked || next == exit ||
			    next == Escort_route_goal.objective_seg || next == Escort_route_goal.guidance_seg ||
			    guidebot_open_link(next, blocked) < 0)
				continue;
			const int rooms[4] = { b, next, blocked, exit };
			if (station_fit_run(buddy, p, count, 6, rooms, 4, 0, STATION_CENTER, 0, radius, budget))
				return 1;
		}
	}
	/* A narrow turn can require moving both sides of the crossing
	 * together. Only refit ordinary rooms between open links. */
	if (b == c && left >= 6 && p[3].segnum == p[4].segnum && hit->hit_side_seg == b &&
	    Segment2s[b].special == SEGMENT_IS_NOTHING && Segment2s[p[3].segnum].special == SEGMENT_IS_NOTHING &&
	    guidebot_open_link(a, b) >= 0 && guidebot_open_link(b, p[3].segnum) >= 0 &&
	    guidebot_open_link(p[3].segnum, p[5].segnum) >= 0) {
		const int rooms[2] = { b, p[3].segnum };
		if (station_fit_run(buddy, p, count, 5, rooms, 2, 0, STATION_CORNER, 0, radius, budget))
			return 1;
	}
	if (hit->hit_side_seg != b || Segments[b].children[hit->hit_side] != -1)
		return 0;
	/* Keep every room and door on the selected approach to a fuel
	 * center. Refit the shaft and both bends in one pass. */
	if (b != c && left >= 7 && c == p[3].segnum && p[4].segnum == p[5].segnum &&
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_NONE &&
	    Segment2s[p[4].segnum].special == SEGMENT_IS_FUELCEN) {
		const int rooms[3] = { b, c, p[4].segnum };
		return station_fit_run(buddy, p, count, 6, rooms, 3, 0, STATION_CENTER, 0, radius, budget);
	}
	/* A carrier at the end of a taper may require all the last
	 * centers to move toward the open side together. Keep its room. */
	if (left <= 2 * STATION_RUN + 1 && Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER &&
	    p[left - 1].segnum == Escort_route_goal.target_seg) {
		int rooms[STATION_RUN], n = 0;
		for (int i = 1; i < left; ++i) {
			const int room = p[i].segnum;
			if (room == p[i - 1].segnum)
				continue;
			if (n >= STATION_RUN || guidebot_open_link(p[i - 1].segnum, room) < 0)
				return 0;
			rooms[n++] = room;
		}
		if (n > 1)
			return station_fit_run(buddy, p, count, left - 1, rooms, n, 1, STATION_RIM, Side_opposite[hit->hit_side], radius, budget);
	}
	return 0;
}


/* Finishing the selected path can leave one or both hulls grazing a
 * corner. Check each new leg both whole and split, without allowing
 * the ship to cut across a third room. */
static int guidebot_split_sweep(const object *bot, const point_seg *leg, wall *opening)
{
	point_seg halves[] = { leg[0], leg[0], leg[1] };
	halves[1].point = guidebot_midpoint(&halves[0].point, &halves[2].point);
	if (get_seg_masks(&halves[1].point, halves[0].segnum, 0, __FILE__, __LINE__).centermask)
		halves[1].segnum = halves[2].segnum;
	return guidebot_bend_clear(bot, halves, 3, opening);
}

static int guidebot_bend_point_clear(const object *bot, const point_seg *point)
{
	object probe = *bot;
	probe.segnum = point->segnum;
	probe.pos = point->point;
	probe.size = max(bot->size, ConsoleObject->size);
	return check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe);
}

static int guidebot_bend_leg_clear(const object *bot, point_seg *leg)
{
	return guidebot_route_legs_clear(bot, leg, 2) && guidebot_split_sweep(bot, leg, NULL);
}

static int guidebot_check_turn(const object *bot, point_seg *turn, wall *opening)
{
	return guidebot_bend_point_clear(bot, turn + 1) && guidebot_bend_clear(bot, turn, 3, opening) &&
	       guidebot_split_sweep(bot, turn, opening) && guidebot_split_sweep(bot, turn + 1, opening);
}

static int guidebot_check_bend(const object *bot, point_seg *turn)
{
	return guidebot_check_turn(bot, turn, NULL);
}

/* Both faces of an illusion must already allow flight. A touch
 * trigger is a separate action and keeps its original approach. */
static int guidebot_bend_link(int room, int neighbor)
{
	return room == neighbor || guidebot_open_link(room, neighbor) >= 0 ||
	       (guidebot_illusion_face(room, neighbor) && guidebot_illusion_face(neighbor, room));
}

/* Some paired doors store zero for the key on one face. The
 * companion cannot initiate that crossing. An opening already
 * started by the player can participate in a two-hull bend check. */
static int guidebot_opening_face(int room, int side, int w)
{
	return Walls[w].type == WALL_DOOR &&
	       (Walls[w].keys == KEY_NONE || !Walls[w].keys) &&
	       !(Walls[w].flags & (WALL_DOOR_LOCKED | WALL_BUDDY_PROOF)) &&
	       wall_trigger_index(Walls[w].trigger) < 0 &&
	       (Walls[w].state == WALL_DOOR_OPENING || (WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG));
}

/* A robot generator on the door responds to a crossing. It
 * does not control the door. Only adjust a turn while the
 * ordinary timed door is fully open on both sides. */
static int guidebot_waiting_face(int room, int side, int w)
{
	return Walls[w].type == WALL_DOOR && Walls[w].segnum == room && Walls[w].sidenum == side &&
	       Walls[w].keys == KEY_NONE && Walls[w].state == WALL_DOOR_WAITING &&
	       Walls[w].flags == (WALL_DOOR_AUTO | WALL_DOOR_OPENED) &&
	       Walls[w].linked_wall == -1 && wall_trigger_index(Walls[w].controlling_trigger) < 0 &&
	       w != Escort_route_goal.objective_wall && (WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG) &&
	       level_metadata_guidebot_side_passable_current(room, side);
}

static int guidebot_switch_target(int room, int side)
{
	if (room < 0 || room >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
		return -1;
	const int w = Segments[room].sides[side].wall_num;
	if (w < 0 || w >= Num_walls || Walls[w].segnum != room || Walls[w].sidenum != side ||
	    w == Escort_route_goal.objective_wall || wall_trigger_index(Walls[w].trigger) >= 0)
		return -1;
	return w;
}

/* A crossing may start a generator or open a remote wall or door. The
 * action never grants permission to pass its target. */
static int guidebot_crossing_switch(int first, int second, int allow_opener)
{
	if ((first < 0) == (second < 0) ||
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER)
		return 0;
	const int index = first >= 0 ? first : second;
	if (index >= Num_triggers || index == Escort_route_goal.objective_trigger)
		return 0;
	const trigger *action = &Triggers[index];
	const int opener = action->type == TT_OPEN_WALL || action->type == TT_OPEN_DOOR;
	if ((action->type != TT_MATCEN && !(allow_opener && opener)) || action->time != -1 ||
	    (action->flags && action->flags != TF_ONE_SHOT && action->flags != (TF_ONE_SHOT | TF_DISABLED)) ||
	    action->num_links < 1 || action->num_links > MAX_WALLS_PER_LINK)
		return 0;
	for (int i = 0; i < action->num_links; ++i) {
		const int target = action->seg[i];
		if (action->type == TT_MATCEN) {
			if (target < 0 || target >= Num_segments || Segment2s[target].special != SEGMENT_IS_ROBOTMAKER)
				return 0;
			continue;
		}
		const int w = guidebot_switch_target(target, action->side[i]);
		if (w < 0)
			return 0;
		/* TT_OPEN_DOOR also destroys blastable walls. Only a
		 * switch linked exclusively to doors qualifies here. */
		if (action->type == TT_OPEN_DOOR) {
			if (Walls[w].type != WALL_DOOR || (Walls[w].flags & WALL_BUDDY_PROOF) ||
			    (Walls[w].keys && Walls[w].keys != KEY_NONE))
				return 0;
		} else if (Walls[w].type != WALL_OPEN && Walls[w].type != WALL_CLOSED &&
		           !(Walls[w].type == WALL_CLOAKED && Walls[w].state == WALL_DOOR_CLOAKING))
			return 0;
	}
	return 1;
}

static int guidebot_door_link(int room, int neighbor)
{
	const int side = find_connect_side(&Segments[neighbor], &Segments[room]);
	const int back = find_connect_side(&Segments[room], &Segments[neighbor]);
	if (side < 0 || back < 0) return -1;
	if (guidebot_plain_door(room, side) && guidebot_plain_door(neighbor, back)) return side;
	const int a = Segments[room].sides[side].wall_num, b = Segments[neighbor].sides[back].wall_num;
	if (a < 0 || a >= Num_walls || b < 0 || b >= Num_walls)
		return -1;
	if (Walls[a].keys && Walls[b].keys) {
		if (guidebot_waiting_face(room, side, a) && guidebot_waiting_face(neighbor, back, b) &&
		    guidebot_crossing_switch(wall_trigger_index(Walls[a].trigger), wall_trigger_index(Walls[b].trigger), 0))
			return side;
		return -1;
	}
	return guidebot_opening_face(room, side, a) && guidebot_opening_face(neighbor, back, b) ? side : -1;
}

static int guidebot_exit_link(int room, int neighbor, int allow_door)
{
	return guidebot_bend_link(room, neighbor) || (allow_door && room != neighbor && guidebot_door_link(room, neighbor) >= 0);
}

static int guidebot_refit_point(const object *bot, point_seg *p, int *budget)
{
	const int room = p->segnum;
	point_seg trial[] = { p[-1], p[0], p[1] };
	for (int side = -2; side < MAX_SIDES_PER_SEGMENT; ++side) {
		vms_vector pivot, offset;
		if (side == -2)
			pivot = guidebot_midpoint(&trial[0].point, &trial[2].point);
		else if (side == -1)
			compute_segment_center(&pivot, &Segments[room]);
		else
			compute_center_point_on_side(&pivot, &Segments[room], side);
		vm_vec_sub(&offset, &pivot, &p->point);
		for (int part = 1; part <= 8; ++part) {
			if (*budget <= 0)
				return 0;
			--*budget;
			vm_vec_scale_add(&trial[1].point, &p->point, &offset, F1_0 * part / 8);
			if (guidebot_check_bend(bot, trial)) {
				p->point = trial[1].point;
				return 1;
			}
		}
	}
	return 0;
}

static int guidebot_adjust_inner_point(const object *bot, point_seg *p, int *budget, int allow_door)
{
	const int room = p->segnum;
	if (Segment2s[room].special != SEGMENT_IS_NOTHING ||
	    (Escort_route_goal.active && room == Escort_route_goal.target_seg) ||
	    !guidebot_exit_link(room, p[-1].segnum, allow_door) || !guidebot_exit_link(room, p[1].segnum, allow_door))
		return 0;

	return guidebot_refit_point(bot, p, budget);
}

/* An open portal can carry a directional touch trigger. Keep that
 * crossing between the same rooms and leave its action to the player. */
static int guidebot_open_trigger(int room, int neighbor)
{
	const int side = find_connect_side(&Segments[neighbor], &Segments[room]);
	const int back = find_connect_side(&Segments[room], &Segments[neighbor]);
	if (side < 0 || back < 0 ||
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER)
		return -1;
	const int w = Segments[room].sides[side].wall_num;
	const int far = Segments[neighbor].sides[back].wall_num;
	if (w < 0 || w >= Num_walls || Walls[w].type != WALL_OPEN || Walls[w].flags ||
	    (Walls[w].keys && Walls[w].keys != KEY_NONE) ||
	    !level_metadata_guidebot_side_passable_current(room, side) ||
	    !(WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG))
		return -1;
	if (far >= 0 && (far >= Num_walls || Walls[far].type != WALL_OPEN || Walls[far].flags ||
	                 (Walls[far].keys && Walls[far].keys != KEY_NONE) ||
	                 wall_trigger_index(Walls[far].trigger) >= 0 ||
	                 !level_metadata_guidebot_side_passable_current(neighbor, back) ||
	                 !(WALL_IS_DOORWAY(&Segments[neighbor], back) & WID_FLY_FLAG)))
		return -1;
	const int trigger_num = wall_trigger_index(Walls[w].trigger);
	if (trigger_num < 0 || trigger_num >= Num_triggers || Triggers[trigger_num].flags ||
	    Triggers[trigger_num].num_links <= 0 || Triggers[trigger_num].num_links > MAX_WALLS_PER_LINK)
		return -1;
	const int type = Triggers[trigger_num].type;
	return type == TT_OPEN_DOOR || type == TT_MATCEN ? side : -1;
}

/* Two approaches to a room can open the same door on entry. On the
 * outgoing leg the second trigger faces away from the player. */
static int guidebot_return_switch(int from, int middle, int next)
{
	if (next == middle || next == from)
		return 0;
	const int enter = guidebot_open_trigger(from, middle);
	const int back = guidebot_open_trigger(next, middle);
	if (enter < 0 || back < 0)
		return 0;
	const int first = wall_trigger_index(Walls[Segments[from].sides[enter].wall_num].trigger);
	const int second = wall_trigger_index(Walls[Segments[next].sides[back].wall_num].trigger);
	if (Triggers[first].type != TT_OPEN_DOOR || Triggers[second].type != TT_OPEN_DOOR ||
	    Triggers[first].num_links != 1 || Triggers[second].num_links != 1)
		return 0;
	const int room = Triggers[first].seg[0], side = Triggers[first].side[0];
	if (room != Triggers[second].seg[0] || side != Triggers[second].side[0] ||
	    room < 0 || room >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
		return 0;
	const int wall_num = Segments[room].sides[side].wall_num;
	return wall_num >= 0 && wall_num < Num_walls && Walls[wall_num].type == WALL_DOOR;
}

/* Adjacent waypoints can block each other's independent correction.
 * Keep the outside anchors and all four rooms. Test each hull through
 * the entire crossing, including both approaches, before committing. */
static int guidebot_adjust_exit_pair(const object *bot, point_seg *p, int *budget, int allow_door)
{
	const int a = p[0].segnum, b = p[1].segnum;
	if (a == b || Segment2s[a].special != SEGMENT_IS_NOTHING || Segment2s[b].special != SEGMENT_IS_NOTHING ||
	    a == Escort_route_goal.target_seg || b == Escort_route_goal.target_seg)
		return 0;
	int portal = guidebot_open_link(a, b);
	if (portal < 0 && allow_door)
		portal = guidebot_door_link(a, b);
	const int triggered = portal < 0 && allow_door;
	if (triggered)
		portal = guidebot_open_trigger(a, b);
	if (portal < 0 || !guidebot_exit_link(a, p[-1].segnum, allow_door))
		return 0;
	/* The next portal can have an action only on the way back.
	 * Keep the forward crossing and its fixed landing intact. */
	const int reverse = !guidebot_exit_link(b, p[2].segnum, allow_door);
	if (reverse && (!triggered || !guidebot_return_switch(a, b, p[2].segnum)))
		return 0;

	point_seg turn[] = { p[-1], p[0], p[1], p[2] };
	vms_vector mouth;
	compute_center_point_on_side(&mouth, &Segments[a], portal);
	vms_vector choice[2][7];
	for (int j = 0; j < 2; ++j) {
		vms_vector center;
		compute_segment_center(&center, &Segments[p[j].segnum]);
		choice[j][0] = guidebot_midpoint(&p[j].point, &mouth);
		choice[j][1] = guidebot_midpoint(&center, &mouth);
		choice[j][2] = center;
		choice[j][3] = guidebot_midpoint(&choice[j][0], &mouth);
		choice[j][4] = guidebot_midpoint(&choice[j][1], &mouth);
		choice[j][5] = guidebot_midpoint(&p[j].point, &center);
		choice[j][6] = p[j].point;
	}
	/* Each outside leg depends on only one of the two choices.
	 * Test it once per position. Keep the pair order and charge
	 * every combination against the same search budget. */
	int exit_checked[7] = { 0 }, exit_clear[7] = { 0 };
	for (int x = 0; x < 7 && *budget > 0; ++x) {
		turn[1].point = choice[0][x];
		const int entry = guidebot_bend_point_clear(bot, turn + 1) &&
		                  guidebot_bend_leg_clear(bot, turn);
		for (int y = 0; y < 7 && *budget > 0; ++y) {
			--*budget;
			if (!entry)
				continue;
			turn[2].point = choice[1][y];
			if (!exit_checked[y]) {
				exit_clear[y] = guidebot_bend_point_clear(bot, turn + 2) &&
				           guidebot_bend_leg_clear(bot, turn + 2);
				exit_checked[y] = 1;
			}
			if (exit_clear[y] && guidebot_bend_leg_clear(bot, turn + 1)) {
				if (triggered && (!guidebot_boss_passage_clear(bot, turn + 1, turn + 2) ||
				                  !guidebot_boss_passage_clear(ConsoleObject, turn + 1, turn + 2)))
					continue;
				if (reverse && (!guidebot_boss_passage_clear(bot, turn + 2, turn + 3) ||
				                !guidebot_boss_passage_clear(ConsoleObject, turn + 2, turn + 3)))
					continue;
				p[0].point = turn[1].point;
				p[1].point = turn[2].point;
				return 1;
			}
		}
	}
	return 0;
}

static void guidebot_adjust_bends(const object *bot, point_seg *path, int count, int budget, int pairs, int allow_door)
{
	/* Two consecutive blocked legs share a waypoint. If its
	 * search failed and neither neighbor moved, the second search
	 * would try the same points. Preserve its budget cost. */
	int repeat_cost = 0;
	for (int j = 1; j < count && budget > 0; ++j) {
		const int retry = repeat_cost;
		repeat_cost = 0;
		if (guidebot_route_legs_clear(bot, path + j - 1, 2))
			continue;
		const int before = budget;
		if (j + 1 < count && guidebot_adjust_inner_point(bot, path + j, &budget, allow_door))
			continue;
		repeat_cost = before - budget;
		if (retry)
			budget -= min(retry, budget);
		else if (j > 1 && guidebot_adjust_inner_point(bot, path + j - 1, &budget, allow_door))
			repeat_cost = 0;
	}
	for (int j = 2; j + 1 < count && pairs > 0; ++j)
		if (!guidebot_route_legs_clear(bot, path + j - 1, 2))
			guidebot_adjust_exit_pair(bot, path + j - 1, &pairs, allow_door);
}

/* A generator reacts to a crossing in one direction. It
 * does not lock the door. If it faces the approach, project
 * this door only while fitting the turn through it. */
static int guidebot_generator_turn(int room, int next, wall **opening)
{
	const int side = find_connect_side(&Segments[next], &Segments[room]);
	const int back = find_connect_side(&Segments[room], &Segments[next]);
	if (side < 0 || back < 0)
		return 0;
	for (int i = 0; i < 2; ++i) {
		const int seg = i ? next : room, face = i ? back : side;
		const int w = Segments[seg].sides[face].wall_num;
		if (w < 0 || w >= Num_walls || w == Escort_route_goal.objective_wall ||
		    Walls[w].segnum != seg || Walls[w].sidenum != face || Walls[w].type != WALL_DOOR ||
		    Walls[w].state != WALL_DOOR_CLOSED || Walls[w].flags != WALL_DOOR_AUTO ||
		    Walls[w].keys != KEY_NONE || Walls[w].linked_wall != -1 ||
		    wall_trigger_index(Walls[w].controlling_trigger) >= 0)
			return 0;
	}
	wall *front = &Walls[Segments[room].sides[side].wall_num];
	const int rear = Segments[next].sides[back].wall_num;
	const int action = wall_trigger_index(front->trigger);
	if (!level_metadata_guidebot_side_passable_current(room, side) ||
	    !guidebot_crossing_switch(action, wall_trigger_index(Walls[rear].trigger), 0))
		return 0;
	if (action >= 0)
		*opening = front;
	return 1;
}

static int guidebot_xl_open_entry(int room, int next)
{
#ifdef DXX_XL_RUNTIME
	if (room == next || Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER)
		return 0;
	const int side = find_connect_side(&Segments[next], &Segments[room]);
	return xl_route_open_entry(room, side, next, Escort_route_goal.objective_wall) &&
	       level_metadata_guidebot_side_passable_current(room, side);
#else
	(void)room;
	(void)next;
	return 0;
#endif
}

/* Some open walls keep door flags. Require the actual wall
 * type and both live passability checks before fitting the turn.
 * Nothing changes the flags or the door the switch controls. */
static int guidebot_flagged_opening(int room, int next)
{
	if (room == next || Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER)
		return 0;
	int flags = 0, first = -1, faces = 0;
	for (int i = 0; i < 2; ++i) {
		const int from = i ? next : room, to = i ? room : next;
		const int side = find_connect_side(&Segments[to], &Segments[from]);
		if (side < 0)
			return 0;
		const int w = Segments[from].sides[side].wall_num;
		if (w < -1 || w >= Num_walls || !(WALL_IS_DOORWAY(&Segments[from], side) & WID_FLY_FLAG) ||
		    !level_metadata_guidebot_side_passable_current(from, side))
			return 0;
		if (w < 0)
			continue;
		if (w == Escort_route_goal.objective_wall ||
		    Walls[w].segnum != from || Walls[w].sidenum != side || Walls[w].type != WALL_OPEN ||
		    Walls[w].state != WALL_DOOR_CLOSED || (Walls[w].keys && Walls[w].keys != KEY_NONE) ||
		    !Walls[w].flags || (Walls[w].flags & ~(WALL_DOOR_AUTO | WALL_DOOR_LOCKED)) ||
		    Walls[w].linked_wall != -1 || wall_trigger_index(Walls[w].controlling_trigger) >= 0)
			return 0;
		const int action = wall_trigger_index(Walls[w].trigger);
		if (i && action >= 0)
			return 0;
		if (!i)
			first = action;
		if (faces && flags != Walls[w].flags)
			return 0;
		flags = Walls[w].flags;
		++faces;
	}
	if (first < 0)
		return faces == 1 && flags == WALL_DOOR_AUTO;
	return faces == 2 && (flags & WALL_DOOR_LOCKED) && guidebot_crossing_switch(first, -1, 1);
}

static int guidebot_paired_entry(int room, int next);

enum { GUIDEBOT_MAX_BEND_POINTS = 8 };

/* A run of obstructed points can block every one-point change.
 * Connect a few legal positions per room to the two fixed anchors. */
static int guidebot_fit_chain(const object *bot, point_seg *path, int count, int *budget, int detailed, int short_steps)
{
	/* Two rings and four connecting edges in segment vertex order. */
	static const ubyte edge_verts[][2] = {
		{ 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 },
		{ 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 },
		{ 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 }
	};
	enum {
		simple = 4 + 2 * MAX_SIDES_PER_SEGMENT,
		corners = simple + MAX_SIDES_PER_SEGMENT,
		edges = corners + 2 * MAX_VERTICES_PER_SEGMENT,
		choices = edges + 2 * (sizeof(edge_verts) / sizeof(edge_verts[0]))
	};
	if (count < 3 || count > GUIDEBOT_MAX_BEND_POINTS) return 0;
	int directional = 0;
	wall *opening = NULL;
	for (int j = 1; j < count; ++j) {
		const int from = path[j - 1].segnum, to = path[j].segnum;
		if (guidebot_exit_link(from, to, 1))
			continue;
		if (!detailed || directional ||
		    (!guidebot_xl_open_entry(from, to) && !guidebot_generator_turn(from, to, &opening) &&
		     !guidebot_paired_entry(from, to) && !guidebot_flagged_opening(from, to)))
			return 0;
		directional = 1;
	}
	for (int j = 1; j + 1 < count; ++j) {
		const int room = path[j].segnum;
		/* The last approach may already be in the reactor room.
		 * Keep the firing position itself fixed. */
		if (Segment2s[room].special == SEGMENT_IS_CONTROLCEN && room == Escort_route_goal.target_seg &&
		    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR &&
		    j + 2 == count && room == path[j + 1].segnum)
			continue;
		if (Segment2s[room].special != SEGMENT_IS_NOTHING || room == Escort_route_goal.target_seg)
			return 0;
	}

	struct next_point {
		vms_vector point;
		int previous;
	};
	struct next_point route[GUIDEBOT_MAX_BEND_POINTS][choices];
	/* Each entry remembers one reachable predecessor. Backtrack only
	 * after reaching the fixed last point, then recheck every bend
	 * including its two halves before publishing any changes. */
	int previous_count = 1;
	route[0][0].point = path[0].point;
	route[0][0].previous = 0;
	object probe = *bot;
	if (probe.size < ConsoleObject->size) probe.size = ConsoleObject->size;
	for (int j = 1; j < count; ++j) {
		int used = 0;
		const int room = path[j].segnum;
		probe.segnum = room;
		vms_vector center;
		compute_segment_center(&center, &Segments[room]);
		/* Keep the last anchor. Interior choices include the existing
		 * point, center, two chords and offsets toward each side.
		 * The last pass adds deeper face offsets and positions toward
		 * vertices and edges, always inside the same room. */
		const int candidates = j + 1 == count ? 1 : detailed ? choices : simple;
		for (int i = 0; i < candidates; ++i) {
			if (*budget <= 0) return 0;
			--*budget;
			vms_vector p;
			if (!i)
				p = path[j].point;
			else if (i == 1)
				p = center;
			else if (i == 2)
				p = guidebot_midpoint(&path[j - 1].point, &path[j + 1].point);
			else if (i == 3)
				p = guidebot_midpoint(&center, &path[j].point);
			else if (i < corners) {
				vms_vector pivot;
				compute_center_point_on_side(&pivot, &Segments[room], (i - 4) % MAX_SIDES_PER_SEGMENT);
				p = guidebot_midpoint(i < 4 + MAX_SIDES_PER_SEGMENT || i >= simple ? &center : &path[j].point, &pivot);
				if (i >= simple)
					p = guidebot_midpoint(&p, &pivot);
			} else if (i < edges) {
				const int corner = (i - corners) / 2;
				p = guidebot_midpoint((i - corners) % 2 ? &path[j].point : &center, &Vertices[Segments[room].verts[corner]]);
			} else {
				const segment *seg = &Segments[room];
				const int edge = (i - edges) / 2;
				const int a = edge_verts[edge][0], b = edge_verts[edge][1];
				const vms_vector pivot = guidebot_midpoint(&Vertices[seg->verts[a]], &Vertices[seg->verts[b]]);
				p = guidebot_midpoint(&path[j].point, &pivot);
				if ((i - edges) % 2)
					p = guidebot_midpoint(&p, &pivot);
			}
			probe.pos = p;
			if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
				continue;
			point_seg leg[] = { path[j - 1], path[j] };
			leg[1].point = p;
			for (int q = 0; q < previous_count; ++q) {
				if (*budget <= 0) return 0;
				--*budget;
				leg[0].point = route[j - 1][q].point;
				if (!guidebot_bend_clear(bot, leg, 2, opening))
					continue;
				if (detailed && !guidebot_split_sweep(bot, leg, opening))
					continue;
				/* Keep the two hulls on the forward path through
				 * each adjusted leg at a directional opening. */
				if ((directional || short_steps) && (!guidebot_boss_passage_clear(bot, leg, leg + 1) ||
				                    !guidebot_short_sweep(ConsoleObject, leg, leg + 1, opening)))
					continue;
				route[j][used].point = p;
				route[j][used++].previous = q;
				break;
			}
		}
		if (!used) return 0;
		previous_count = used;
	}
	point_seg trial[GUIDEBOT_MAX_BEND_POINTS];
	for (int j = count - 1, k = 0; j >= 0; --j) {
		trial[j] = path[j];
		trial[j].point = route[j][k].point;
		if (j) k = route[j][k].previous;
	}
	for (int j = 1; j + 1 < count; ++j)
		if (!guidebot_check_turn(bot, trial + j - 1, opening)) return 0;
	for (int j = 1; j + 1 < count; ++j)
		path[j] = trial[j];
	return 1;
}

static int guidebot_try_chain(const object *bot, point_seg *path, int count, int *budget, int detailed)
{
	return guidebot_fit_chain(bot, path, count, budget, detailed, 0);
}

static int guidebot_exit_chain(const object *bot, point_seg *path, int count, int *budget)
{
	return guidebot_try_chain(bot, path, count, budget, 0);
}

/* Some openings use an illusion or a wall marked open on just
 * one face. Require the current passage in both directions and
 * leave switches and other actions alone. */
static int guidebot_passive_face(int room, int next)
{
	const int side = find_connect_side(&Segments[next], &Segments[room]);
	if (side < 0)
		return 0;
	const int w = Segments[room].sides[side].wall_num;
	if (w >= 0 && (w >= Num_walls || (Walls[w].type != WALL_OPEN && Walls[w].type != WALL_ILLUSION) ||
	               Walls[w].flags || (Walls[w].keys && Walls[w].keys != KEY_NONE) ||
	               wall_trigger_index(Walls[w].trigger) >= 0))
		return 0;
	return (WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG) &&
	       level_metadata_guidebot_side_passable_current(room, side);
}

static int guidebot_blastable_face(int room, int side, int w, int flags)
{
	return w >= 0 && w < Num_walls && Walls[w].segnum == room && Walls[w].sidenum == side &&
	       Walls[w].type == WALL_BLASTABLE && (Walls[w].flags & ~WALL_DOOR_AUTO) == flags &&
	       (!Walls[w].keys || Walls[w].keys == KEY_NONE) && wall_trigger_index(Walls[w].trigger) < 0;
}

/* A wall can be out of hit points while its explosion still
 * blocks flight. Both faces must have finished opening. */
static int guidebot_destroyed_face(int room, int other)
{
	const int side = find_connect_side(&Segments[other], &Segments[room]);
	if (side < 0)
		return 0;
	const int w = Segments[room].sides[side].wall_num;
	return w != Escort_route_goal.objective_wall && guidebot_blastable_face(room, side, w, WALL_BLASTED) &&
	       (WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG) &&
	       level_metadata_guidebot_side_passable_current(room, side);
}

static int guidebot_corridor_link(int room, int next)
{
	return guidebot_exit_link(room, next, 1) ||
	       (guidebot_passive_face(room, next) && guidebot_passive_face(next, room)) ||
	       (guidebot_destroyed_face(room, next) && guidebot_destroyed_face(next, room));
}

static int guidebot_xl_corridor_link(int room, int next)
{
#ifdef DXX_XL_RUNTIME
	const int side = find_connect_side(&Segments[next], &Segments[room]);
	const int back = find_connect_side(&Segments[room], &Segments[next]);
	if (side < 0 || back < 0 ||
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER)
		return 0;
	const int wall = Segments[room].sides[side].wall_num;
	if (wall < 0 || wall >= Num_walls || wall == Escort_route_goal.objective_wall ||
	    wall_trigger_index(Walls[wall].trigger) == Escort_route_goal.objective_trigger)
		return 0;
	if (xl_route_spawn_contact(wall)) {
		const int far = Segments[next].sides[back].wall_num;
		if (Walls[wall].segnum != room || Walls[wall].sidenum != side ||
		    (far >= 0 && far == Escort_route_goal.objective_wall) || !guidebot_passive_face(next, room))
			return 0;
	} else {
		const int far = Segments[next].sides[back].wall_num;
		if (!xl_route_speed_release_pair(room, side, next, back) || far == Escort_route_goal.objective_wall ||
		    wall_trigger_index(Walls[far].trigger) == Escort_route_goal.objective_trigger)
			return 0;
	}
	return (WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG) &&
	       (WALL_IS_DOORWAY(&Segments[next], back) & WID_FLY_FLAG) &&
	       level_metadata_guidebot_side_passable_current(room, side) &&
	       level_metadata_guidebot_side_passable_current(next, back);
#else
	(void)room;
	(void)next;
	return 0;
#endif
}

/* A return switch can face away from the route. Only accept a
 * single opener for an ordinary door at the fixed near anchor.
 * The outgoing face must have no action of its own. */
static int guidebot_reverse_door(const point_seg *path, int i)
{
	if (i < 2)
		return 0;
	const int room = path[i - 1].segnum, next = path[i].segnum;
	const int back = guidebot_open_trigger(next, room);
	if (back < 0 || !guidebot_passive_face(room, next))
		return 0;
	const int wall = Segments[next].sides[back].wall_num;
	const int trigger_num = wall_trigger_index(Walls[wall].trigger);
	const trigger *action = &Triggers[trigger_num];
	const int anchor = path[0].segnum, side = action->side[0];
	if (wall == Escort_route_goal.objective_wall || trigger_num == Escort_route_goal.objective_trigger ||
	    action->type != TT_OPEN_DOOR || action->num_links != 1 || action->seg[0] != anchor ||
	    (action->time && action->time != -1) || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
		return 0;
	const int other = Segments[anchor].children[side];
	if (other < 0 || other > Highest_segment_index || other == path[1].segnum ||
	    guidebot_door_link(anchor, other) != side)
		return 0;
	const int far = find_connect_side(&Segments[anchor], &Segments[other]);
	return Segments[anchor].sides[side].wall_num != Escort_route_goal.objective_wall &&
	       Segments[other].sides[far].wall_num != Escort_route_goal.objective_wall;
}

static int guidebot_corridor_allowed(const point_seg *path, int count, int *contact)
{
	for (int i = 1; i < count; ++i) {
		const int room = path[i].segnum;
		if (!guidebot_corridor_link(path[i - 1].segnum, room)) {
			if (!contact || *contact >= 0 ||
			    (!guidebot_xl_corridor_link(path[i - 1].segnum, room) && !guidebot_reverse_door(path, i)))
				return 0;
			*contact = i;
		}
		/* Fuel is granted by room. In Find Exit, keep the same
		 * crossing and never move the actual objective. */
		const int special = Segment2s[room].special;
		if (i + 1 < count && (room == Escort_route_goal.target_seg ||
		                      (special != SEGMENT_IS_NOTHING && special != SEGMENT_IS_FUELCEN)))
			return 0;
	}
	return 1;
}

/* A row of points on shared edges may land in neighboring rooms,
 * even when the mine looks like a straight corridor. Keep the rooms
 * and both anchors, and try a common inset toward each room center. */
static int guidebot_inset_corridor(const object *bot, point_seg *path, int count, int *budget)
{
	enum { limit = 24, scales = 6 };
	int contact = -1;
	if (count < 3 || count > limit || !guidebot_corridor_allowed(path, count, &contact))
		return 0;
	point_seg trial[limit];
	memcpy(trial, path, count * sizeof(*trial));
	/* Begin at 1/32 and double up to the center. When a leg's
	 * midpoint falls on a portal, also try the half inset biased
	 * slightly toward the outgoing or incoming face. */
	for (int attempt = 0; attempt < scales + 2; ++attempt) {
		const int divisor = attempt < scales ? 32 >> attempt : 2;
		if (*budget < count - 2)
			return 0;
		*budget -= count - 2;
		for (int i = 1; i + 1 < count; ++i) {
			vms_vector center, delta;
			compute_segment_center(&center, &Segments[path[i].segnum]);
			vm_vec_sub(&delta, &center, &path[i].point);
			vm_vec_scale_add(&trial[i].point, &path[i].point, &delta, F1_0 / divisor);
			if (attempt >= scales) {
				const int to = path[attempt == scales ? i + 1 : i - 1].segnum;
				const int room = path[i].segnum;
				const int side = find_connect_side(&Segments[to], &Segments[room]);
				if (side >= 0) {
					vms_vector face;
					compute_center_point_on_side(&face, &Segments[room], side);
					vm_vec_sub(&delta, &face, &trial[i].point);
					vm_vec_scale_add2(&trial[i].point, &delta, F1_0 / 16);
				}
			}
		}
		int i;
		for (i = 1; i + 1 < count; ++i)
			if (!guidebot_check_bend(bot, trial + i - 1))
				break;
		if (i + 1 == count) {
			/* Preserve the directed contact even in short steps. */
			if (contact > 0 &&
			    (!guidebot_boss_passage_clear(bot, trial + contact - 1, trial + contact) ||
			     !guidebot_boss_passage_clear(ConsoleObject, trial + contact - 1, trial + contact)))
				continue;
			memcpy(path + 1, trial + 1, (count - 2) * sizeof(*path));
			return 1;
		}
	}
	return 0;
}

/* A neighboring wall can block a stop without identifying
 * an opposite face in this room. */
static int guidebot_inset_side(object *probe, const point_seg *p)
{
	int room, side;
	probe->segnum = p->segnum;
	probe->pos = p->point;
	if (!route_object_blocking_face(probe, &room, &side))
		return -1;
	return room == p->segnum && side >= 0 && side < MAX_SIDES_PER_SEGMENT ? Side_opposite[side] : MAX_SIDES_PER_SEGMENT;
}

/* An outward offset can leave a whole row inside the same
 * wall even when the forward sweeps miss it. Keep the nearest
 * intact anchors and only publish a complete repair. */
static int guidebot_recenter_corridors(const object *bot, point_seg *path, int count, int first, int minimum)
{
	enum { limit = 32 };
	int budget = 96, remaining = 128, clear = 1;
	object probe = *bot;
	if (probe.size < ConsoleObject->size)
		probe.size = ConsoleObject->size;
	for (int j = first; j < count && budget > 0; ++j) {
		if (guidebot_route_legs_clear(bot, path + j - 1, 2))
			continue;
		int left = j - 1, right = j;
		while (left > 0 && j - left < limit && guidebot_inset_side(&probe, path + left) >= 0)
			--left;
		while (right + 1 < count && right - left < limit && guidebot_inset_side(&probe, path + right) >= 0)
			++right;
		const int width = right - left + 1;
		j = right;
		budget -= width;
		if (width < minimum || width > limit || budget < 0 ||
		    !guidebot_corridor_allowed(path + left, width, NULL)) {
			clear = 0;
			continue;
		}
		point_seg trial[limit];
		memcpy(trial, path + left, width * sizeof(*trial));
		/* The middle of a thin room can itself overlap rock. Try an
		 * inset corner with both approaches intact. */
		for (int i = 1; i + 1 < width; ++i)
			compute_segment_center(&trial[i].point, &Segments[trial[i].segnum]);
		for (int i = 1; i + 1 < width; ++i) {
			if (guidebot_inset_side(&probe, trial + i) < 0)
				continue;
			const segment *seg = &Segments[trial[i].segnum];
			const vms_vector center = trial[i].point;
			for (int corner = 0; corner < MAX_VERTICES_PER_SEGMENT; ++corner) {
				const vms_vector *v = &Vertices[seg->verts[corner]];
				const vms_vector mid = guidebot_midpoint(&center, v);
				trial[i].point = guidebot_midpoint(&mid, v);
				if (guidebot_check_bend(bot, trial + i - 1))
					break;
				trial[i].point = center;
			}
		}
		/* At a sharp turn, move the last two centers toward the
		 * outgoing faces and away from the original obstruction. */
		for (int i = 2; i + 1 < width; ++i) {
			if (guidebot_route_legs_clear(bot, trial + i - 1, 2))
				continue;
			const int prev = trial[i - 1].segnum, room = trial[i].segnum;
			const int side = find_connect_side(&Segments[room], &Segments[prev]);
			const int next = find_connect_side(&Segments[trial[i + 1].segnum], &Segments[room]);
			guidebot_inset_turn(trial + i - 1, side, 7 * F1_0 / 8);
			guidebot_inset_turn(trial + i, next, 3 * F1_0 / 4);
			const int away = guidebot_inset_side(&probe, path + left + i - 1);
			if (away >= 0 && away < MAX_SIDES_PER_SEGMENT) {
				vms_vector center, face, delta;
				compute_segment_center(&center, &Segments[prev]);
				compute_center_point_on_side(&face, &Segments[prev], away);
				vm_vec_sub(&delta, &face, &center);
				vm_vec_scale_add2(&trial[i - 1].point, &delta, F1_0 / 8);
			}
		}
		/* A midpoint exactly on a portal may fail the split sweep.
		 * Try a small offset. Each accepted point verifies both
		 * adjacent legs again, including the one just changed. */
		int i;
		for (i = 1; i + 1 < width; ++i) {
			if (guidebot_check_bend(bot, trial + i - 1))
				continue;
			const int side = find_connect_side(&Segments[trial[i + 1].segnum], &Segments[trial[i].segnum]);
			const vms_vector saved = trial[i].point;
			guidebot_inset_turn(trial + i, side, F1_0 / 16);
			if (guidebot_check_bend(bot, trial + i - 1))
				continue;
			trial[i].point = saved;
			if (!guidebot_adjust_inner_point(bot, trial + i, &remaining, 1))
				break;
		}
		if (i + 1 == width)
			memcpy(path + left + 1, trial + 1, (width - 2) * sizeof(*path));
		else
			clear = 0;
	}
	return clear && budget > 0;
}

/* Some narrow turns have no clear path through the usual
 * midpoints. Share one extra budget across the remaining blocked
 * runs. Leave both anchors, triggers and the objective in place. */
static void guidebot_refine_turns(const object *bot, point_seg *path, int count, int first)
{
	int budget = 850;
	object probe = *bot;
	if (probe.size < ConsoleObject->size)
		probe.size = ConsoleObject->size;
	for (int j = first; j < count && budget > 0; ++j) {
		if (guidebot_route_legs_clear(bot, path + j - 1, 2))
			continue;
		int left = j - 1, right = j;
		while (left > 0 && j - left < GUIDEBOT_MAX_BEND_POINTS && guidebot_inset_side(&probe, path + left) >= 0)
			--left;
		while (right + 1 < count && right - left < GUIDEBOT_MAX_BEND_POINTS &&
		       (guidebot_inset_side(&probe, path + right) >= 0 || !guidebot_route_legs_clear(bot, path + right, 2)))
			++right;
		j = right;
		const int width = right - left + 1;
		if (guidebot_try_chain(bot, path + left, width, &budget, 1))
			continue;
		/* A single grazing leg may need both ends adjusted.
		 * Try wider anchors only on short runs. */
		if (width == 2 && left > 0 && right + 1 < count &&
		    guidebot_try_chain(bot, path + left - 1, width + 2, &budget, 1))
			continue;
		/* A low tunnel can need one more landing point.
		 * Keep its entrance fixed and spend the remaining budget. */
		if (width > 4 && !guidebot_xl_open_entry(path[left].segnum, path[left + 1].segnum))
			continue;
		if (right + 1 < count && guidebot_try_chain(bot, path + left, width + 1, &budget, 1))
			continue;
		if (left > 0 && width <= 4)
			guidebot_try_chain(bot, path + left - 1, width + 1, &budget, 1);
	}
}

#ifdef DXX_XL_RUNTIME
/* In a bend between two directed boosts the same outward offset
 * can clip the inside wall on approach or departure. Stay in the
 * original four rooms and keep both contact directions. */
static int guidebot_boost_turn(const object *bot, point_seg *path, int *budget)
{
	int walls[2];
	for (int j = 0; j < 4; j += 2) {
		const int room = path[j].segnum, child = path[j + 1].segnum;
		const int side = find_connect_side(&Segments[child], &Segments[room]);
		const int back = find_connect_side(&Segments[room], &Segments[child]);
		if (side < 0 || back < 0 || Segments[child].sides[back].wall_num >= 0)
			return 0;
		const int w = Segments[room].sides[side].wall_num;
		if (w < 0 || w >= Num_walls || Walls[w].segnum != room || Walls[w].sidenum != side ||
		    w == Escort_route_goal.objective_wall ||
		    wall_trigger_index(Walls[w].trigger) == Escort_route_goal.objective_trigger ||
		    !(WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG) ||
		    !level_metadata_guidebot_side_passable_current(room, side))
			return 0;
		walls[j / 2] = w;
	}
	if (guidebot_open_link(path[1].segnum, path[2].segnum) < 0 ||
	    !xl_route_speed_boost_pair(walls[0], walls[1]))
		return 0;
	for (int j = 0; j < 4; ++j) {
		const int room = path[j].segnum;
		if (Segment2s[room].special != SEGMENT_IS_NOTHING || room == Escort_route_goal.target_seg ||
		    room == Escort_route_goal.objective_seg || room == Escort_route_goal.guidance_seg)
			return 0;
	}
	point_seg trial[4];
	for (int j = 1; j <= 2; ++j) {
		memcpy(trial, path, sizeof(trial));
		const vms_vector pivot = guidebot_midpoint(&path[j - 1].point, &path[j + 1].point);
		vms_vector delta;
		vm_vec_sub(&delta, &pivot, &path[j].point);
		for (int part = 1; part <= 8 && *budget > 0; ++part) {
			--*budget;
			vm_vec_scale_add(&trial[j].point, &path[j].point, &delta, F1_0 * part / 8);
			if (!guidebot_check_bend(bot, trial) || !guidebot_check_bend(bot, trial + 1))
				continue;
			int k;
			for (k = 1; k < 4; ++k)
				if (!guidebot_boss_passage_clear(bot, trial + k - 1, trial + k) ||
				    !guidebot_boss_passage_clear(ConsoleObject, trial + k - 1, trial + k))
					break;
			if (k == 4) {
				path[j].point = trial[j].point;
				return 1;
			}
		}
	}
	return 0;
}
#endif

/* Open portals and illusions can carry a switch in just one
 * direction. Keep that contact on its original face. */
static int guidebot_switch_face(int room, int side, int *action)
{
	if (side < 0)
		return 0;
	const int w = Segments[room].sides[side].wall_num;
	if (w >= 0 && (w >= Num_walls || Walls[w].segnum != room || Walls[w].sidenum != side ||
	               w == Escort_route_goal.objective_wall ||
	               (Walls[w].type != WALL_OPEN && Walls[w].type != WALL_ILLUSION) ||
	               (Walls[w].flags & ~WALL_DOOR_AUTO) || (Walls[w].keys && Walls[w].keys != KEY_NONE)))
		return 0;
	*action = w < 0 ? -1 : wall_trigger_index(Walls[w].trigger);
	return (WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG) &&
	       level_metadata_guidebot_side_passable_current(room, side);
}

/* Two independent contacts on the same open passage. Preserve
 * the order of the faces and never apply either action here. */
static int guidebot_paired_entry(int room, int next)
{
	if (room == next)
		return 0;
	const int side = find_connect_side(&Segments[next], &Segments[room]);
	const int back = find_connect_side(&Segments[room], &Segments[next]);
	int first, second;
	if (!guidebot_switch_face(room, side, &first) || !guidebot_switch_face(next, back, &second) ||
	    first < 0 || second < 0 || first == second || second >= Num_triggers ||
	    second == Escort_route_goal.objective_trigger || !guidebot_crossing_switch(first, -1, 1))
		return 0;
	const int a = Segments[room].sides[side].wall_num, b = Segments[next].sides[back].wall_num;
	if (Walls[a].type != WALL_OPEN || Walls[b].type != WALL_OPEN ||
	    Walls[a].state != WALL_DOOR_CLOSED || Walls[b].state != WALL_DOOR_CLOSED ||
	    wall_trigger_index(Walls[a].controlling_trigger) >= 0 || wall_trigger_index(Walls[b].controlling_trigger) >= 0)
		return 0;
	const trigger *enter = &Triggers[first], *leave = &Triggers[second];
	if (enter->type == TT_MATCEN)
		return !enter->flags && !leave->flags && enter->num_links == 1 && leave->num_links == 1 &&
		       enter->seg[0] == leave->seg[0] && guidebot_crossing_switch(-1, second, 0);
	/* An entry can open walls while the return switch operates
	 * remote doors. No reverse contact is made on this leg. */
	if (enter->type != TT_OPEN_WALL || enter->flags || leave->type != TT_OPEN_DOOR ||
	    (leave->flags & ~TF_NO_MESSAGE) || leave->time != -1 ||
	    leave->num_links < 1 || leave->num_links > MAX_WALLS_PER_LINK)
		return 0;
	for (int i = 0; i < leave->num_links; ++i) {
		const int target = leave->seg[i];
		const int w = guidebot_switch_target(target, leave->side[i]);
		if (target == room || target == next || w < 0 || Walls[w].type != WALL_DOOR ||
		    (Walls[w].keys && Walls[w].keys != KEY_NONE))
			return 0;
	}
	return 1;
}

static int guidebot_switch_link(int room, int next)
{
	int first, second;
	return room != next &&
	       guidebot_switch_face(room, find_connect_side(&Segments[next], &Segments[room]), &first) &&
	       guidebot_switch_face(next, find_connect_side(&Segments[room], &Segments[next]), &second) &&
	       guidebot_crossing_switch(first, second, 1);
}

/* Try either end of the crossing after the ordinary turns. Check
 * the actual contact in short steps before moving a waypoint. */
static int guidebot_open_contact(int room, int side, int *index)
{
	int action;
	if (!guidebot_switch_face(room, side, &action))
		return 0;
	const int w = Segments[room].sides[side].wall_num;
	if (w < 0 || Walls[w].type != WALL_OPEN || Walls[w].flags ||
	    Walls[w].state != WALL_DOOR_CLOSED || Walls[w].linked_wall != -1)
		return 0;
	if (!index)
		return action < 0;
	*index = action;
	return action >= 0 && action < Num_triggers && action != Escort_route_goal.objective_trigger;
}

/* The next switch can close the entrance behind the player.
 * Check the turn and both contacts while they are still open. */
static int guidebot_close_behind(int from, int room, int to)
{
	if (from == room || room == to || from == to ||
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER)
		return 0;
	int index;
	if (!guidebot_open_contact(room, find_connect_side(&Segments[to], &Segments[room]), &index))
		return 0;
	const int entry = find_connect_side(&Segments[room], &Segments[from]);
	const trigger *action = &Triggers[index];
	return action->type == TT_CLOSE_WALL && !action->flags && action->time == -1 &&
	       action->num_links == 1 && action->seg[0] == from && action->side[0] == entry &&
	       guidebot_open_contact(from, entry, NULL) &&
	       guidebot_open_contact(room, find_connect_side(&Segments[from], &Segments[room]), NULL) &&
	       guidebot_open_contact(to, find_connect_side(&Segments[room], &Segments[to]), NULL);
}

static void guidebot_switch_turns(const object *bot, point_seg *path, int count, int first)
{
	int budget = 384;
	for (int i = max(1, first - 1); i + 1 < count && budget > 0; ++i) {
		const int room = path[i].segnum;
		if (Segment2s[room].special != SEGMENT_IS_NOTHING || room == Escort_route_goal.target_seg)
			continue;
		const int from = path[i - 1].segnum, to = path[i + 1].segnum;
		int incoming = guidebot_switch_link(from, room);
		int outgoing = guidebot_switch_link(room, to);
		if (!incoming && !outgoing && guidebot_close_behind(from, room, to))
			incoming = outgoing = 1;
		if ((!incoming && !outgoing) ||
		    (!incoming && !guidebot_exit_link(room, from, 1)) || (!outgoing && !guidebot_exit_link(room, to, 1)) ||
		    guidebot_route_legs_clear(bot, path + i - 1, 3))
			continue;
		point_seg trial[] = { path[i - 1], path[i], path[i + 1] };
		if (!guidebot_refit_point(bot, trial + 1, &budget))
			continue;
		if (incoming && (!guidebot_boss_passage_clear(bot, trial, trial + 1) ||
		                 !guidebot_boss_passage_clear(ConsoleObject, trial, trial + 1)))
			continue;
		if (outgoing && (!guidebot_boss_passage_clear(bot, trial + 1, trial + 2) ||
		                 !guidebot_boss_passage_clear(ConsoleObject, trial + 1, trial + 2)))
			continue;
		path[i].point = trial[1].point;
		/* Moving the stop may unblock a preceding ordinary bend. */
		if (!incoming && i > 1 && !guidebot_route_legs_clear(bot, path + i - 2, 2))
			guidebot_adjust_inner_point(bot, path + i - 1, &budget, 1);
	}
}

/* A continuous sweep can miss a lip at the entrance to an
 * open timed door. A second door can also lie beyond the
 * first bend search. Check the actual approach in short steps. */
static void guidebot_refine_generator_turns(const object *bot, point_seg *path, int count)
{
	int budget = 1260;
	for (int j = 1; j < count && budget > 0; ++j) {
		const int room = path[j - 1].segnum, next = path[j].segnum;
		if (room == next)
			continue;
		const int side = find_connect_side(&Segments[next], &Segments[room]);
		if (side < 0)
			continue;
		const int w = Segments[room].sides[side].wall_num;
		if (w < 0 || w >= Num_walls || Walls[w].type != WALL_DOOR || wall_trigger_index(Walls[w].trigger) < 0)
			continue;
		wall *opening = NULL;
		if (Walls[w].state == WALL_DOOR_WAITING) {
			if (guidebot_door_link(room, next) < 0)
				continue;
		} else if (!guidebot_generator_turn(room, next, &opening))
			continue;
		if (guidebot_boss_passage_clear(bot, path + j - 1, path + j) &&
		    guidebot_short_sweep(ConsoleObject, path + j - 1, path + j, opening))
			continue;
		if (j + 1 < count && guidebot_fit_chain(bot, path + j - 1, 3, &budget, 1, 1))
			continue;
		if (j > 1 && guidebot_fit_chain(bot, path + j - 2, 3, &budget, 1, 1))
			continue;
		if (j + 2 < count && guidebot_fit_chain(bot, path + j - 1, 4, &budget, 1, 1))
			continue;
		if (j > 1 && j + 1 < count)
			guidebot_fit_chain(bot, path + j - 2, 4, &budget, 1, 1);
	}
}

static void guidebot_chain_pass(const object *bot, point_seg *path, int count)
{
	int budget = 860, inset = 320, missed = -1;
	for (int j = 1; j < count && (budget > 0 || inset > 0); ++j) {
		if (guidebot_route_legs_clear(bot, path + j - 1, 2))
			continue;
#ifdef DXX_XL_RUNTIME
		if (inset > 0 && ((j + 2 < count && guidebot_boost_turn(bot, path + j - 1, &inset)) ||
		                  (j > 1 && j + 1 < count && guidebot_boost_turn(bot, path + j - 2, &inset))))
			continue;
#endif
		int end = j;
		while (end + 1 < count && !guidebot_route_legs_clear(bot, path + end, 2))
			++end;

		/* Anchor the blocked run on each side. Do not cross a
		 * protected portal to find an extra anchor. */
		int left = j >= 2 ? j - 2 : 0;
		int right = end + 1 < count ? end + 1 : count - 1;
		if (left < j - 1 && !guidebot_exit_link(path[left].segnum, path[left + 1].segnum, 1))
			++left;
		if (right > end && !guidebot_exit_link(path[right].segnum, path[right - 1].segnum, 1))
			--right;

		/* A sweep can reach a waypoint where the larger hull would
		 * still overlap rock. Look for a clear landing farther on. */
		object probe = *bot;
		if (probe.size < ConsoleObject->size) probe.size = ConsoleObject->size;
		while (right + 1 < count && right - left + 1 < GUIDEBOT_MAX_BEND_POINTS) {
			probe.pos = path[right].point;
			probe.segnum = path[right].segnum;
			if (!route_object_intersects_blocking_wall(&probe) ||
			    !guidebot_exit_link(probe.segnum, path[right + 1].segnum, 1))
				break;
			++right;
		}

		/* Prefer the smallest change, then include one adjacent point
		 * on both sides or on just one side if necessary. */
		const int immediate = j - 1;
		const int length = right - left + 1;
		j = end;
		if (guidebot_exit_chain(bot, path + left, length, &budget))
			continue;
		if (left > 0 && right + 1 < count && guidebot_exit_chain(bot, path + left - 1, length + 2, &budget))
			continue;
		if (left > 0 && guidebot_exit_chain(bot, path + left - 1, length + 1, &budget))
			continue;
		if (right + 1 < count && guidebot_exit_chain(bot, path + left, length + 1, &budget))
			continue;
		if (!inset) {
			if (missed < 0)
				missed = immediate + 1;
			continue;
		}
		/* Only the final corridor pass also accepts one-sided
		 * illusions. Recover a skipped anchor at either end. */
		if (left == immediate && left > 0 && guidebot_corridor_link(path[left - 1].segnum, path[left].segnum))
			--left;
		if (right == end && right + 1 < count && guidebot_corridor_link(path[right].segnum, path[right + 1].segnum))
			++right;
		if (guidebot_inset_corridor(bot, path + left, right - left + 1, &inset))
			continue;
		if (immediate != left && guidebot_inset_corridor(bot, path + immediate, right - immediate + 1, &inset))
			continue;
		if (right + 1 < count && guidebot_inset_corridor(bot, path + left, right - left + 2, &inset))
			continue;
		/* A single failed approach can end just before the
		 * return switch. Keep the linked door as the near anchor. */
		if (immediate != left && right + 1 < count && guidebot_reverse_door(path + immediate, right - immediate + 1) &&
		    guidebot_inset_corridor(bot, path + immediate, right - immediate + 2, &inset))
			continue;
		if (missed < 0)
			missed = immediate + 1;
	}
	if (missed > 0 && !guidebot_recenter_corridors(bot, path, count, missed, 3))
		guidebot_refine_turns(bot, path, count, missed);
	if (missed > 0)
		guidebot_switch_turns(bot, path, count, missed);
	guidebot_refine_generator_turns(bot, path, count);
}

static int guidebot_stop_side(int room)
{
	const escort_route_goal *goal = &Escort_route_goal;
	if (goal->guidance_seg != room)
		return -1;
	if (goal->frontier_player_openable_door) {
		const int w = escort_route_frontier_door();
		if (w < 0 || Walls[w].state != WALL_DOOR_CLOSED || (Walls[w].flags & WALL_DOOR_OPENED))
			return -1;
		return Walls[w].sidenum;
	}
	const int side = goal->objective_side, w = goal->objective_wall;
	if (!goal->active || goal->target_seg != room || goal->objective_seg != room ||
	    side < 0 || side >= MAX_SIDES_PER_SEGMENT || w < 0 || w >= Num_walls ||
	    Segments[room].sides[side].wall_num != w || Walls[w].segnum != room || Walls[w].sidenum != side)
		return -1;
	if (goal->objective_kind == LEVEL_METADATA_ROUTE_BLASTABLE_WALL) {
		if (goal->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL ||
		    goal->guidance_mode != ESCORT_ROUTE_GUIDANCE_REACH_SWITCH_AREA ||
		    goal->objective_trigger >= 0 || goal->beyond_remote_door || goal->switch_firing_position_available ||
		    goal->player_approach_available || goal->requires_guided_missile || goal->requires_smart_missile ||
		    goal->requires_phoenix || goal->requires_vulcan || !guidebot_blastable_face(room, side, w, 0) ||
		    Walls[w].hps < 0 || (WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG))
			return -1;
		return side;
	}
	if (goal->objective_kind != LEVEL_METADATA_ROUTE_HIDDEN_DOOR ||
	    goal->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR ||
	    goal->guidance_mode != ESCORT_ROUTE_GUIDANCE_REACH_HIDDEN_DOOR || goal->door_requires_shot ||
	    Walls[w].type != WALL_DOOR || Walls[w].keys != KEY_NONE ||
	    (Walls[w].state != WALL_DOOR_CLOSED && Walls[w].state != WALL_DOOR_CLOSING) ||
	    (Walls[w].flags & (WALL_DOOR_LOCKED | WALL_DOOR_OPENED)) || wall_trigger_index(Walls[w].trigger) >= 0)
		return -1;
	return side;
}

/* A shallow room can put the stop inside the wall the player
 * needs to open or destroy. Back up within the marked room.
 * Leave prepared firing positions and trigger approaches alone. */
static void guidebot_wall_stop(const object *bot, point_seg *path, int count)
{
	const int room = path[count - 1].segnum;
	const int side = guidebot_stop_side(room);
	if (side < 0)
		return;
	const int previous = path[count - 2].segnum;
	const int entry = find_connect_side(&Segments[previous], &Segments[room]);
	if (entry < 0 || !guidebot_bend_link(room, previous))
		return;
	point_seg *last = path + count - 1;
	object probe = *bot;
	probe.size = max(bot->size, ConsoleObject->size);
	probe.segnum = room;
	probe.pos = last->point;
	if (!(get_seg_masks(&probe.pos, room, probe.size, __FILE__, __LINE__).sidemask & (1 << side)) ||
	    !route_object_intersects_blocking_wall(&probe))
		return;

	vms_vector mouth, entrance, delta;
	compute_center_point_on_side(&mouth, &Segments[room], side);
	compute_center_point_on_side(&entrance, &Segments[room], entry);
	vm_vec_sub(&delta, &entrance, &last->point);
	const int length = min(count, 4);
	int budget = 128;
	for (int step = 1; step < 16; ++step) {
		vm_vec_scale_add(&probe.pos, &last->point, &delta, step * F1_0 / 16);
		if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
			continue;

		/* The requested face must be the first obstacle. */
		fvi_query q = { 0 };
		fvi_info hit = { 0 };
		q.p0 = &probe.pos;
		q.p1 = &mouth;
		q.startseg = room;
		q.rad = ConsoleObject->size;
		q.thisobjnum = ConsoleObject - Objects;
		if (find_vector_intersection(&q, &hit) != HIT_WALL || hit.hit_side_seg != room || hit.hit_side != side)
			continue;

		if (Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_BLASTABLE_WALL &&
		    !Escort_route_goal.frontier_player_openable_door) {
			const int pose[3] = { probe.pos.x, probe.pos.y, probe.pos.z };
			const level_metadata_scan_view *view = level_metadata_route_view_current(Buddy_objnum);
			if (!view || !view->wall_shootable_from_live_pose ||
			    !view->wall_shootable_from_live_pose(view->user, room, pose, Escort_route_goal.objective_wall))
				continue;
		}

		/* A blocked stop can also have prevented the preceding turn
		 * from being repaired. Publish the short tail together. */
		point_seg trial[4];
		memcpy(trial, path + count - length, length * sizeof(*trial));
		trial[length - 1].point = probe.pos;
		if (guidebot_route_legs_clear(bot, trial, length) || guidebot_exit_chain(bot, trial, length, &budget)) {
			memcpy(path + count - length, trial, length * sizeof(*trial));
			return;
		}
	}
}

static void guidebot_finish_bends(const object *bot, point_seg *path, int count, int find_exit)
{
	if (!ConsoleObject || count < 2 || (Game_mode & GM_MULTI))
		return;
	if (find_exit)
		guidebot_wall_stop(bot, path, count);
	if (count < 3)
		return;
	/* Leave a prepared contact approach intact. Keep both anchors fixed during bend repair. */
	if (Escort_route_goal.active && Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER)
		count -= 3;
	/* A row longer than the bend solver can cover will waste
	 * its budget on points that cannot be corrected in isolation.
	 * Try those rows first. Leave short turns to the usual passes. */
	if (find_exit && guidebot_recenter_corridors(bot, path, count, 1, GUIDEBOT_MAX_BEND_POINTS + 1))
		return;
	/* Preserve every successful open crossing. On exit requests only,
	 * spend a second bounded pass on the remaining obstructions, now
	 * allowing ordinary doors that are openable from either side. */
	guidebot_adjust_bends(bot, path, count, find_exit ? 1024 : 256, find_exit ? 384 : 0, 0);
	if (find_exit) {
		guidebot_adjust_bends(bot, path, count, 768, 256, 1);
		guidebot_chain_pass(bot, path, count);
	}
}

/* Work on the final route only. Changing an intermediate candidate
 * can change avoidance retries and the random choices on later orders.
 * At most four obstructed legs can start a repair. All layered trials
 * share one limit across the entire order. */
int guidebot_finish_station_path(const object *buddy, point_seg *path, int count)
{
	const fix radius = max(buddy->size, ConsoleObject->size);
	int budget = 128, attempts = 0;
	for (int i = 1; i + 1 < count && attempts < 4 && budget > 0; ++i) {
		fvi_query q = { 0 };
		fvi_info hit = { 0 };
		q.p0 = &path[i].point;
		q.p1 = &path[i + 1].point;
		q.startseg = path[i].segnum;
		q.rad = ConsoleObject->size;
		q.thisobjnum = ConsoleObject - Objects;
		q.flags = FQ_PASSABLE_WALL_CALLBACK | FQ_REUSE_HULL_MASKS;
		q.wall_is_passable = guidebot_crossing_door;
		if (find_vector_intersection(&q, &hit) != HIT_WALL ||
		    guidebot_boss_passage_clear(ConsoleObject, path + i, path + i + 1))
			continue;
		++attempts;
		if (path[i].segnum != path[i + 1].segnum && i + 2 < count &&
		    guidebot_inset_station_turn(buddy, path + i - 1, radius, &hit))
			continue;
		int start = i;
		if (i >= 2 && path[i - 1].segnum == path[i].segnum)
			start -= 2;
		else if (path[i].segnum == path[i + 1].segnum)
			--start;
		int left = count - start;
		if (station_refit(buddy, path + start, &left, &hit, radius, &budget)) {
			count = start + left;
			i = start;
		}
	}
	/* Give the ordinary station refit priority. Only the remaining
	 * failures may move a point inside its current room. */
	guidebot_finish_bends(buddy, path, count, 0);
	return count;
}

#endif

enum {
	GUIDEBOT_ROUTE_CHECK_SELECTED_PATH = 1,
	GUIDEBOT_ROUTE_AVOID_IMPOSSIBLE_ROOMS = 2,
	GUIDEBOT_DIRECT_REQUEST = 3
};

static int create_path_points_avoiding(object *objp, int start_seg, int end_seg, point_seg *psegs, short *num_points, int max_depth, int random_flag, int safety_flag, int avoid_seg, int avoid_seg2, int avoid_edge_from, int avoid_edge_to, int avoid_edge_from2, int avoid_edge_to2, int directed_edges, int guidebot_route)
{
	int		cur_seg;
	int		sidenum;
	int		qtail = 0, qhead = 0;
	int		i;
	sbyte   visited[MAX_SEGMENTS];
	seg_seg	seg_queue[MAX_SEGMENTS];
	short		depth[MAX_SEGMENTS];
	int		cur_depth;
	sbyte   random_xlate[MAX_SIDES_PER_SEGMENT];
	point_seg	*original_psegs = psegs;
	int		l_num_points;
	int		replay_path_probe_active;
	unsigned int	replay_rng_state = 0;
	unsigned int	replay_rng_call_count = 0;
	int		random_xlate_seed_count = 0;
	int		random_xlate_refresh_roll_count = 0;
	int		random_xlate_refresh_count = 0;
	int		queue_push_count = 0;
	int		raw_num_points = 0;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	const int requested_end_seg = end_seg;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	/* A missing pickup used to consume no path RNG. Keep the substitute
	 * route stable across reissues and leave later commands' draws alone.
	 * Visit the front face first, then the remaining sides in index order. */
	const int refill = guidebot_route && Escort_special_goal == ESCORT_GOAL_ENERGYCEN &&
	                   escort_get_last_buddy_key() == KEY_1;
#else
	const int refill = 0;
#endif
	if (refill)
		random_flag = 0;
	guidebot_shaft_list passages = { 0 };
	const int direct_request = guidebot_route == GUIDEBOT_DIRECT_REQUEST;
	/* Direct targets came from the native companion search. Keep its
	 * doorway rules and use the larger hull only for the crossings. */
	if (direct_request)
		guidebot_route = 0;
	/* Beyond a reclosed door, the old approach is no longer available.
	 * Plan the replacement corridor with the player's full hull from the start. */
	if (guidebot_route == GUIDEBOT_ROUTE_CHECK_SELECTED_PATH && Escort_route_goal.beyond_remote_door)
		guidebot_route = GUIDEBOT_ROUTE_AVOID_IMPOSSIBLE_ROOMS;
	const int recess_approach = guidebot_route && Escort_route_goal.active &&
	                            Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL &&
	                            Escort_route_goal.target_seg != Escort_route_goal.objective_seg &&
	                            Escort_route_goal.target_seg == end_seg;
#endif

#if PATH_VALIDATION
	validate_all_paths();
#endif

/* Explicit Guide-Bot guidance must not inherit a robot's player-avoidance route */
if (!guidebot_route && (objp->type == OBJ_ROBOT) && (objp->ctype.ai_info.behavior == AIB_RUN_FROM)) {
	random_flag = 1;
	avoid_seg = ConsoleObject->segnum;
	avoid_seg2 = -1;
	// Int3();
}

	if (max_depth == -1)
		max_depth = MAX_PATH_LENGTH;

	l_num_points = 0;
	replay_path_probe_active = input_demo_replay_path_probe_active(objp) && d_rand_get_state(&replay_rng_state);
	if (replay_path_probe_active)
		replay_rng_call_count = d_rand_get_call_count();
//random_flag = Random_flag_override; //!! debug!!
//safety_flag = Safety_flag_override; //!! debug!!

//	for (i=0; i<=Highest_segment_index; i++) {
//		visited[i] = 0;
//		depth[i] = 0;
//	}
	memset(visited, 0, sizeof(visited[0])*(Highest_segment_index+1));
	memset(depth, 0, sizeof(depth[0])*(Highest_segment_index+1));

	//	If there is a segment we're not allowed to visit, mark it.
	if (avoid_seg != -1) {
		Assert(avoid_seg <= Highest_segment_index);
		if ((start_seg != avoid_seg) && (end_seg != avoid_seg)) {
			visited[avoid_seg] = 1;
			depth[avoid_seg] = 0;
		}
	}
	if (avoid_seg2 != -1) {
		Assert(avoid_seg2 <= Highest_segment_index);
		if ((start_seg != avoid_seg2) && (end_seg != avoid_seg2)) {
			visited[avoid_seg2] = 1;
			depth[avoid_seg2] = 0;
		}
	}

	if (random_flag) {
		create_random_xlate(random_xlate);
		random_xlate_seed_count++;
	}

	cur_seg = start_seg;
	visited[cur_seg] = 1;
	cur_depth = 0;

	while (cur_seg != end_seg) {
		segment	*segp = &Segments[cur_seg];

		if (random_flag) {
			random_xlate_refresh_roll_count++;
			// SIM RNG: this decides whether the live path perturbation basis is refreshed
			if (d_rand() < 8192) {
				create_random_xlate(random_xlate);
				random_xlate_refresh_count++;
			}
		}

		for (sidenum = 0; sidenum < MAX_SIDES_PER_SEGMENT; sidenum++) {

			int	snum = sidenum;
			int side_passable;

			if (random_flag)
				snum = random_xlate[sidenum];
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			if (refill)
				snum = sidenum ? sidenum - 1 : WFRONT;
			/* The first side updates recovery state even in a dead end.
			 * Later solid sides and visited rooms cannot extend the queue. */
			if (guidebot_route && Escort_special_goal == ESCORT_GOAL_ENERGYCEN && sidenum &&
			    (!IS_CHILD(segp->children[snum]) || segp->children[snum] > Highest_segment_index ||
			     visited[segp->children[snum]]))
				continue;
			if (guidebot_route == GUIDEBOT_ROUTE_CHECK_SELECTED_PATH)
				side_passable = level_metadata_guidebot_side_open_current(cur_seg, snum);
			else if (guidebot_route)
				side_passable = level_metadata_guidebot_side_passable_current(
				    cur_seg, snum);
			else
#else
			(void) guidebot_route;
#endif
				side_passable =
				    (WALL_IS_DOORWAY(segp, snum) & WID_FLY_FLAG) ||
				    ai_door_is_openable(objp, segp, snum);

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			if (direct_request && side_passable && IS_CHILD(segp->children[snum]) &&
			    !visited[segp->children[snum]] && escort_route_direct_side_blocked(&passages, cur_seg, snum))
				side_passable = 0;
			if (guidebot_route && guidebot_route_recovery_edge_blocked(objp, end_seg, cur_seg, segp->children[snum]))
				side_passable = 0;
			if (side_passable && recess_approach && qhead &&
			    !level_metadata_guidebot_turn_current(cur_seg, seg_queue[qhead - 1].start, snum))
				side_passable = 0;
#endif

			const int this_seg = segp->children[snum];
			const int blocked_forward = (cur_seg == avoid_edge_from && this_seg == avoid_edge_to) ||
			                            (cur_seg == avoid_edge_from2 && this_seg == avoid_edge_to2);
			const int blocked_reverse = !directed_edges && ((cur_seg == avoid_edge_to && this_seg == avoid_edge_from) ||
			                                               (cur_seg == avoid_edge_to2 && this_seg == avoid_edge_from2));
			if (IS_CHILD(this_seg) && !blocked_forward && !blocked_reverse && side_passable) {
				Assert(this_seg != -1);
				if (((cur_seg == avoid_seg) || (this_seg == avoid_seg)) && (ConsoleObject->segnum == avoid_seg)) {
					vms_vector	center_point;

					fvi_query	fq;
					fvi_info		hit_data;
					int			hit_type;
	
					compute_center_point_on_side(&center_point, segp, snum);

					fq.p0						= &objp->pos;
					fq.startseg				= objp->segnum;
					fq.p1						= &center_point;
					fq.rad					= objp->size;
					fq.thisobjnum			= objp-Objects;
					fq.ignore_obj_list	= NULL;
					fq.flags					= 0;

					hit_type = find_vector_intersection(&fq, &hit_data);
					if (hit_type != HIT_NONE) {
						goto dont_add;
					}
				}

				if (!visited[this_seg]) {
					seg_queue[qtail].start = cur_seg;
					seg_queue[qtail].end = this_seg;
					visited[this_seg] = 1;
					depth[qtail++] = cur_depth+1;
					queue_push_count++;
					if (depth[qtail-1] == max_depth) {
						end_seg = seg_queue[qtail-1].end;
						goto cpp_done1;
					}	// end if (depth[...
				}	// end if (!visited...
			}	// if (WALL_IS_DOORWAY(...
dont_add: ;
		}	//	for (sidenum...

		if (qtail <= 0)
			break;

		if (qhead >= qtail) {
			//	Couldn't get to goal, return a path as far as we got, which probably acceptable to the unparticular caller.
			end_seg = seg_queue[qtail-1].end;
			break;
		}

		cur_seg = seg_queue[qhead].end;
		cur_depth = depth[qhead];
		qhead++;

cpp_done1: ;
	}	//	while (cur_seg ...

	if (qtail > 0)
	{
		//	Set qtail to the segment which ends at the goal.
		while (seg_queue[--qtail].end != end_seg)
			if (qtail < 0) {
				*num_points = l_num_points;
				return -1;
			}
	}
	else
		qtail = -1;

	#ifdef EDITOR
	// -- N_selected_segs = 0;
	#endif

	while (qtail >= 0) {
		int	parent_seg, this_seg;

		this_seg = seg_queue[qtail].end;
		parent_seg = seg_queue[qtail].start;
		Assert((this_seg >= 0) && (this_seg <= Highest_segment_index));
		psegs->segnum = this_seg;
		compute_segment_center(&psegs->point,&Segments[this_seg]);
		psegs++;
		l_num_points++;
		#ifdef EDITOR
		// -- Selected_segs[N_selected_segs++] = this_seg;
		#endif

		if (parent_seg == start_seg)
			break;

		while (seg_queue[--qtail].end != parent_seg)
			Assert(qtail >= 0);
	}

	Assert((start_seg >= 0) && (start_seg <= Highest_segment_index));
	psegs->segnum = start_seg;
	compute_segment_center(&psegs->point,&Segments[start_seg]);
	psegs++;
	l_num_points++;

#if PATH_VALIDATION
	validate_path(1, original_psegs, l_num_points);
#endif

	//	Now, reverse point_segs in place.
	for (i=0; i< l_num_points/2; i++) {
		point_seg		temp_point_seg = *(original_psegs + i);
		*(original_psegs + i) = *(original_psegs + l_num_points - i - 1);
		*(original_psegs + l_num_points - i - 1) = temp_point_seg;
	}
#if PATH_VALIDATION
	validate_path(2, original_psegs, l_num_points);
#endif
	raw_num_points = l_num_points;
	int has_shaft = 0;
	fix clearance_radius = 0;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	/* The player follows the same bends to an object or station,
	 * including the path to its first prerequisite. */
	if (ConsoleObject &&
	    (direct_request || (guidebot_route && Escort_route_goal.active &&
	                       (escort_fixed_destination() || escort_route_is_object_request(Escort_special_goal)))))
		clearance_radius = objp->size > ConsoleObject->size ? objp->size : ConsoleObject->size;
	has_shaft = direct_request && passages.count && clearance_radius;
	if ((direct_request || guidebot_object_order()) && clearance_radius && safety_flag)
		guidebot_clear_blocked_turns(objp, original_psegs, l_num_points, clearance_radius);
	/* Preserve native path selection when the chosen rooms fit. Rejecting an
	 * unrelated branch during the randomized search changes simulation RNG. */
	if (guidebot_route == GUIDEBOT_ROUTE_CHECK_SELECTED_PATH) {
		for (i = 1; i < l_num_points; ++i) {
			if (level_metadata_guidebot_segment_excludes_hull(original_psegs[i].segnum))
				return create_path_points_avoiding(
				    objp, start_seg, requested_end_seg, original_psegs, num_points,
				    max_depth, random_flag, safety_flag, avoid_seg, avoid_seg2,
				    avoid_edge_from, avoid_edge_to, avoid_edge_from2, avoid_edge_to2,
				    directed_edges, GUIDEBOT_ROUTE_AVOID_IMPOSSIBLE_ROOMS);
		}
	}
#endif

	//	Now, if safety_flag set, then insert the point at the center of the side connecting two segments
	//	between the two points.  This is messy because we must insert into the list.  The simplest (and not too slow)
	//	way to do this is to start at the end of the list and go backwards.
	if (safety_flag) {
		if (psegs - Point_segs + l_num_points + 2 > MAX_POINT_SEGS) {
			//	Ouch!  Cannot insert center points in path.  So return unsafe path.
			ai_reset_all_paths();
			*num_points = l_num_points;
			if (replay_path_probe_active) {
				input_demo_log_path_probe(objp,
					start_seg,
					end_seg,
					max_depth,
					random_flag,
					safety_flag,
					avoid_seg,
					-1,
					replay_rng_state,
					replay_rng_call_count);
				input_demo_log_path_detail(objp,
					start_seg,
					end_seg,
					random_flag,
					random_xlate_seed_count,
					random_xlate_refresh_roll_count,
					random_xlate_refresh_count,
					queue_push_count,
					raw_num_points,
					l_num_points);
				input_demo_log_path_points("create_path_points partial", objp, original_psegs, l_num_points);
			}
			return -1;
		} else {
			// int	old_num_points = l_num_points;
			insert_center_points(objp, original_psegs, &l_num_points, clearance_radius, has_shaft);
		}
	}

#if PATH_VALIDATION
	validate_path(3, original_psegs, l_num_points);
#endif

// -- MK, 10/30/95 -- This code causes apparent discontinuities in the path, moving a point
//	into a new segment.  It is not necessarily bad, but it makes it hard to track down actual
//	discontinuity problems.
	if (objp->type == OBJ_ROBOT)
		/* Outward smoothing can obstruct either adjacent leg after
		 * a station path has already chosen its crossings. */
		if (Robot_info[objp->id].companion && !clearance_radius)
			move_towards_outside(original_psegs, &l_num_points, objp, 0, guidebot_route);

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	if (direct_request && clearance_radius && safety_flag)
		guidebot_route_find_blocked_segment(objp, original_psegs, &l_num_points, start_seg, end_seg,
		                                    NULL, 2 * raw_num_points - 1, NULL);
	if (guidebot_route) {
		int blocked_segment;
		struct guidebot_detour_hits hits = { -1, -1 };
		const int station_detour = safety_flag && clearance_radius && avoid_seg >= 0 &&
		                            avoid_edge_from < 0 && avoid_edge_from2 < 0 &&
		                            Escort_special_goal == ESCORT_GOAL_ENERGYCEN;
		if (guidebot_route_find_blocked_segment(
		        objp, original_psegs, &l_num_points, start_seg, end_seg,
		        &blocked_segment, safety_flag && clearance_radius &&
		                          (guidebot_object_order() || (avoid_seg < 0 && avoid_seg2 < 0)) &&
		                          avoid_edge_from < 0 && avoid_edge_from2 < 0 ? 2 * raw_num_points - 1 : 0,
		        station_detour ? &hits : NULL)) {
			const int retry_avoid = avoid_seg == -1 ? blocked_segment : avoid_seg;
			const int retry_avoid2 = avoid_seg == -1 ? avoid_seg2 : blocked_segment;
			if (avoid_seg == -1 || (avoid_seg2 == -1 && blocked_segment != avoid_seg)) {
				point_seg *saved = (point_seg *) d_malloc(sizeof(*saved) * (size_t) l_num_points);
				int result;
				memcpy(saved, original_psegs, sizeof(*saved) * (size_t) l_num_points);
				result = create_path_points_avoiding(
				    objp, start_seg, end_seg, original_psegs, num_points,
				    max_depth, random_flag, safety_flag, retry_avoid,
				    retry_avoid2, avoid_edge_from, avoid_edge_to,
				    avoid_edge_from2, avoid_edge_to2, directed_edges, guidebot_route);
				/* Avoidance must still reach the original endpoint. A disconnected
				 * fallback can otherwise send repeated replans around a loop */
				if (result == 0 && *num_points > 0 &&
				    original_psegs[*num_points - 1].segnum == end_seg) {
					d_free(saved);
					return result;
				}
				memcpy(original_psegs, saved, sizeof(*saved) * (size_t) l_num_points);
				d_free(saved);
			}
		}
		/* Keep the station search and its random draws intact. Repair
		 * only the selected detour, after any further retry failed. */
		if (station_detour && hits.first >= 0)
			guidebot_route_find_blocked_segment(objp, original_psegs, &l_num_points, start_seg, end_seg,
			                                    NULL, 2 * raw_num_points - 1, &hits);
		if (station_detour && hits.first >= 0 && l_num_points >= 4 && Escort_route_goal.active &&
		    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER)
			guidebot_align_trigger_approach(objp, original_psegs + l_num_points - 4, clearance_radius);
	}
	if (guidebot_route && safety_flag && clearance_radius && Escort_special_goal == ESCORT_GOAL_ENERGYCEN &&
	    Escort_route_goal.active && Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_NONE)
		guidebot_station_flare(objp, original_psegs, &l_num_points, clearance_radius);
	if (guidebot_route && safety_flag && avoid_seg < 0 && avoid_seg2 < 0 && avoid_edge_from < 0 && avoid_edge_from2 < 0 &&
	    Escort_special_goal == ESCORT_GOAL_HOSTAGE && Escort_route_goal.active &&
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS &&
	    l_num_points > 1 && original_psegs[l_num_points - 1].segnum == requested_end_seg && end_seg == requested_end_seg &&
	    max_depth >= 0 && original_psegs - Point_segs + 2 * max_depth + 3 < MAX_POINT_SEGS) {
		int edges[2][2] = { { -1, -1 }, { -1, -1 } };
		if (guidebot_boss_blocked_edges(objp, original_psegs, l_num_points, edges) > 0) {
			point_seg *saved = (point_seg *) d_malloc(sizeof(*saved) * (size_t) l_num_points);
			memcpy(saved, original_psegs, sizeof(*saved) * (size_t) l_num_points);
			const int result = create_path_points_avoiding(objp, start_seg, end_seg, original_psegs, num_points,
			                                               max_depth, random_flag, safety_flag, -1, -1,
			                                               edges[0][0], edges[0][1], edges[1][0], edges[1][1], 1, guidebot_route);
			if (result == 0 && *num_points > 0 && original_psegs[*num_points - 1].segnum == end_seg &&
			    guidebot_boss_blocked_edges(objp, original_psegs, *num_points, edges) == 0) {
				d_free(saved);
				return 0;
			}
			memcpy(original_psegs, saved, sizeof(*saved) * (size_t) l_num_points);
			d_free(saved);
		}
	}
#else
	(void) guidebot_route;
#endif

#if PATH_VALIDATION
	validate_path(4, original_psegs, l_num_points);
#endif

	*num_points = l_num_points;
	if (replay_path_probe_active) {
		input_demo_log_path_probe(objp,
			start_seg,
			end_seg,
			max_depth,
			random_flag,
			safety_flag,
			avoid_seg,
			0,
			replay_rng_state,
			replay_rng_call_count);
		input_demo_log_path_detail(objp,
			start_seg,
			end_seg,
			random_flag,
			random_xlate_seed_count,
			random_xlate_refresh_roll_count,
			random_xlate_refresh_count,
			queue_push_count,
			raw_num_points,
			l_num_points);
		input_demo_log_path_points("create_path_points final", objp, original_psegs, l_num_points);
	}
	return 0;
}

int create_path_points(object *objp, int start_seg, int end_seg, point_seg *psegs, short *num_points, int max_depth, int random_flag, int safety_flag, int avoid_seg)
{
	const int native = d1_in_d2_ai_create_path_points(objp, start_seg, end_seg, psegs,
		num_points, max_depth, random_flag, safety_flag, avoid_seg);
	if (native != D1_AI_PATH_NOT_APPLICABLE)
		return native;
	return create_path_points_avoiding(objp, start_seg, end_seg, psegs, num_points,
	                                   max_depth, random_flag, safety_flag,
	                                   avoid_seg, -1, -1, -1, -1, -1, 0, 0);
}

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
int create_guidebot_route_path_points(object *objp, int start_seg, int end_seg, point_seg *psegs, short *num_points, int max_depth, int random_flag, int safety_flag)
{
	if (!level_metadata_prepare_guidebot_path_view(objp - Objects)) {
		*num_points = 0;
		return -1;
	}
	return create_path_points_avoiding(
	    objp, start_seg, end_seg, psegs, num_points, max_depth, random_flag,
	    safety_flag, -1, -1, -1, -1, -1, -1, 0, 1);
}
#endif

int	Last_buddy_polish_path_tick;

//	-------------------------------------------------------------------------------------------------------
//	polish_path
//	Takes an existing path and makes it nicer.
//	Drops as many leading points as possible still maintaining direct accessibility
//	from current position to first point.
//	Will not shorten path to fewer than 3 points.
//	Returns number of points.
//	Starting position in psegs doesn't change.
//	Changed, MK, 10/18/95.  I think this was causing robots to get hung up on walls.
//				Only drop up to the first three points.
int polish_path(object *objp, point_seg *psegs, int num_points)
{
	int	i, first_point=0;

	if (num_points <= 4)
		return num_points;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	if (objp->type == OBJ_ROBOT && escort_uses_recess_path(objp, Ai_local_info[objp - Objects].goal_segment))
		return num_points;
#endif

	//	Prevent the buddy from polishing his path twice in one tick, which can cause him to get hung up.  Pretty ugly, huh?
	if (Robot_info[objp->id].companion)
	{
		if (d_tick_count == Last_buddy_polish_path_tick)
			return num_points;
		else
			Last_buddy_polish_path_tick = d_tick_count;
	}

	// -- MK: 10/18/95: for (i=0; i<num_points-3; i++) {
	for (i=0; i<2; i++) {
		fvi_query	fq;
		fvi_info		hit_data;
		int			hit_type;
	
		fq.p0						= &objp->pos;
		fq.startseg				= objp->segnum;
		fq.p1						= &psegs[i].point;
		fq.rad					= objp->size;
		fq.thisobjnum			= objp-Objects;
		fq.ignore_obj_list	= NULL;
		fq.flags					= 0;

		hit_type = find_vector_intersection(&fq, &hit_data);
	
		if (hit_type == HIT_NONE)
			first_point = i+1;
		else
			break;		
	}

	if (first_point) {
		//	Scrunch down all the psegs.
		for (i=first_point; i<num_points; i++)
			psegs[i-first_point] = psegs[i];
	}

	return num_points - first_point;
}

#ifndef NDEBUG
//	-------------------------------------------------------------------------------------------------------
//	Make sure that there are connections between all segments on path.
//	Note that if path has been optimized, connections may not be direct, so this function is useless, or worse.
//	Return true if valid, else return false.
int validate_path(int debug_flag, point_seg *psegs, int num_points)
{
#if PATH_VALIDATION
	int		i, curseg;

	curseg = psegs->segnum;
	if ((curseg < 0) || (curseg > Highest_segment_index)) {
		Int3();		//	Contact Mike: Debug trap for elusive, nasty bug.
		return 0;
	}

if (num_points == 0)
	return 1;

	for (i=1; i<num_points; i++) {
		int	sidenum;
		int	nextseg = psegs[i].segnum;

		if ((nextseg < 0) || (nextseg > Highest_segment_index)) {
			Int3();		//	Contact Mike: Debug trap for elusive, nasty bug.
			return 0;
		}

		if (curseg != nextseg) {
			for (sidenum=0; sidenum<MAX_SIDES_PER_SEGMENT; sidenum++)
				if (Segments[curseg].children[sidenum] == nextseg)
					break;

			// Assert(sidenum != MAX_SIDES_PER_SEGMENT);	//	Hey, created path is not contiguous, why!?
			if (sidenum == MAX_SIDES_PER_SEGMENT) {
				Int3();
				return 0;
			}
			curseg = nextseg;
		}
	}
#endif
	return 1;

}
#endif

#ifndef NDEBUG
//	-----------------------------------------------------------------------------------------------------------
void validate_all_paths(void)
{

#if PATH_VALIDATION
	int	i;
#ifdef __ANDROID__
	static int last_reported_objnum = -1;
	static int last_reported_hide_index = -1;
	static int last_reported_path_length = -1;
#endif

	for (i=0; i<=Highest_object_index; i++) {
		if (Objects[i].type == OBJ_ROBOT) {
			object		*objp = &Objects[i];
			ai_static	*aip = &objp->ctype.ai_info;
			//ai_local		*ailp = &Ai_local_info[i];

			if (objp->control_type == CT_AI) {
				if ((aip->hide_index != -1) && (aip->path_length > 0))
					if (!validate_path(4, &Point_segs[aip->hide_index], aip->path_length)) {
#ifdef __ANDROID__
						if (Robot_info[objp->id].companion &&
						    (i != last_reported_objnum ||
						     aip->hide_index != last_reported_hide_index ||
						     aip->path_length != last_reported_path_length)) {
							escort_trace_navigation_reset(
							    "path_validation_noncontiguous_observed", objp,
							    &Ai_local_info[i], aip);
							last_reported_objnum = i;
							last_reported_hide_index = aip->hide_index;
							last_reported_path_length = aip->path_length;
						}
#endif
						Int3();	//	This path is bogus!  Who corrupted it!  Danger! Danger!
									//	Contact Mike, he caused this mess.
						//force_dump_ai_objects_all("Error in validate_all_paths");
					}
			}
		}
	}
#endif

}
#endif

//	-------------------------------------------------------------------------------------------------------
//	Creates a path from the objects current segment (objp->segnum) to the specified segment for the object to
//	hide in Ai_local_info[objnum].goal_segment.
//	Sets	objp->ctype.ai_info.hide_index,		a pointer into Point_segs, the first point_seg of the path.
//			objp->ctype.ai_info.path_length,		length of path
//			Point_segs_free_ptr				global pointer into Point_segs array
//	Change, 10/07/95: Used to create path to ConsoleObject->pos.  Now creates path to Believed_player_pos.
void create_path_to_player(object *objp, int max_length, int safety_flag)
{
	if (d1_in_d2_ai_create_path_to_player(objp, max_length, safety_flag))
		return;
	ai_static	*aip = &objp->ctype.ai_info;
	ai_local		*ailp = &Ai_local_info[objp-Objects];
	int			start_seg, end_seg;
	int			replay_path_request_probe_active;

	if (max_length == -1)
		max_length = MAX_DEPTH_TO_SEARCH_FOR_PLAYER;

	ailp->time_player_seen = GameTime64;			//	Prevent from resetting path quickly.
	ailp->goal_segment = Believed_player_seg;
	/* D1 enemy memory is event-driven, unlike D2's continuous tracking
	 * Let the optional companion rejoin an uncloaked player without updating
	 * the shared enemy awareness cache */
	if (d1_in_d2_use_d1_gameplay() && Robot_info[objp->id].companion &&
	    !(Players[Player_num].flags & PLAYER_FLAGS_CLOAKED))
		ailp->goal_segment = ConsoleObject->segnum;

	start_seg = objp->segnum;
	end_seg = ailp->goal_segment;
	replay_path_request_probe_active = input_demo_replay_path_request_probe_active(objp);
	if (replay_path_request_probe_active)
		input_demo_log_path_request("create_path_to_player begin", objp, start_seg, end_seg, max_length, safety_flag, -1);

	if (end_seg == -1) {
		;
	} else {
		create_path_points(objp, start_seg, end_seg, Point_segs_free_ptr, &aip->path_length, max_length, 1, safety_flag, -1);
		aip->path_length = polish_path(objp, Point_segs_free_ptr, aip->path_length);
		aip->hide_index = Point_segs_free_ptr - Point_segs;
		aip->cur_path_index = 0;
		Point_segs_free_ptr += aip->path_length;
		if (Point_segs_free_ptr - Point_segs + MAX_PATH_LENGTH*2 > MAX_POINT_SEGS) {
			//Int3();	//	Contact Mike: This is stupid.  Should call maybe_ai_garbage_collect before the add.
			//force_dump_ai_objects_all("Error in create_path_to_player");
			ai_reset_all_paths();
			return;
		}
//		Assert(Point_segs_free_ptr - Point_segs + MAX_PATH_LENGTH*2 < MAX_POINT_SEGS);
		aip->PATH_DIR = 1;		//	Initialize to moving forward.
		// -- UNUSED! aip->SUBMODE = AISM_GOHIDE;		//	This forces immediate movement.
		ailp->mode = AIM_FOLLOW_PATH;
		ailp->player_awareness_type = 0;		//	If robot too aware of player, will set mode to chase
	}

	maybe_ai_path_garbage_collect();
	if (replay_path_request_probe_active && (end_seg != -1) && (aip->path_length > 0))
		input_demo_log_path_points("create_path_to_player final", objp, &Point_segs[aip->hide_index], aip->path_length);
	if (replay_path_request_probe_active)
		input_demo_log_path_request(end_seg == -1 ? "create_path_to_player skipped" : "create_path_to_player done", objp, start_seg, end_seg, max_length, safety_flag, -1);

}

//	-------------------------------------------------------------------------------------------------------
//	Creates a path from the object's current segment (objp->segnum) to segment goalseg.
static int create_path_to_segment_internal(object *objp, int goalseg, int max_length, int safety_flag, int avoid_seg, int avoid_seg2, int avoid_edge_from, int avoid_edge_to, int avoid_edge_from2, int avoid_edge_to2, int guidebot_route)
{
	ai_static	*aip = &objp->ctype.ai_info;
	ai_local		*ailp = &Ai_local_info[objp-Objects];
	int			start_seg, end_seg;
	int			replay_path_request_probe_active;

	if (max_length == -1)
		max_length = MAX_DEPTH_TO_SEARCH_FOR_PLAYER;

	ailp->time_player_seen = GameTime64;			//	Prevent from resetting path quickly.
	ailp->goal_segment = goalseg;

	start_seg = objp->segnum;
	end_seg = ailp->goal_segment;
	replay_path_request_probe_active = input_demo_replay_path_request_probe_active(objp);
	if (replay_path_request_probe_active)
		input_demo_log_path_request("create_path_to_segment begin", objp, start_seg, end_seg, max_length, safety_flag, avoid_seg);

	if (end_seg == -1) {
		;
	} else {
		int prepared_count = 0;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		if (guidebot_route && guidebot_route != GUIDEBOT_DIRECT_REQUEST &&
		    !level_metadata_prepare_guidebot_path_view(objp - Objects))
			return 0;
		if (guidebot_route && guidebot_route != GUIDEBOT_DIRECT_REQUEST)
			prepared_count = escort_copy_recess_path(
			    objp, end_seg, Point_segs_free_ptr, MAX_POINT_SEGS - (Point_segs_free_ptr - Point_segs));
		if (prepared_count < 0) {
			/* Keep the installed route while either actor is between
			 * the owned points that can serve as a new starting pose. */
			return aip->path_length > 0 && aip->hide_index >= 0 &&
			       aip->hide_index + aip->path_length <= MAX_POINT_SEGS &&
			       Point_segs[aip->hide_index + aip->path_length - 1].segnum == end_seg;
		}
#endif
		if (prepared_count)
			aip->path_length = prepared_count;
		else
			create_path_points_avoiding(objp, start_seg, end_seg, Point_segs_free_ptr,
			                            &aip->path_length, max_length, 1, safety_flag,
			                            avoid_seg, avoid_seg2, avoid_edge_from,
			                            avoid_edge_to, avoid_edge_from2, avoid_edge_to2,
			                            0, guidebot_route);
		aip->hide_index = Point_segs_free_ptr - Point_segs;
		aip->cur_path_index = 0;
		Point_segs_free_ptr += aip->path_length;
		if (Point_segs_free_ptr - Point_segs + MAX_PATH_LENGTH*2 > MAX_POINT_SEGS) {
			ai_reset_all_paths();
			return 0;
		}

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		/* Find Exit can lead to a key, a switch or the reactor. Repair
		 * obstructed turns only after choosing that objective and its
		 * approach. Leave prepared paths and other commands alone. */
		const int find_exit = guidebot_route != GUIDEBOT_DIRECT_REQUEST && Escort_special_goal == ESCORT_GOAL_UNSPECIFIED &&
		                      Escort_route_goal.active &&
		                      escort_get_route_target_mode() == ESCORT_ROUTE_TARGET_EXIT;
		if (!prepared_count && guidebot_route && safety_flag && (guidebot_object_order() || find_exit) &&
		    (aip->path_length > 2 || (find_exit && aip->path_length == 2)) &&
		    Point_segs[aip->hide_index + aip->path_length - 1].segnum == end_seg)
			guidebot_finish_bends(objp, &Point_segs[aip->hide_index], aip->path_length, find_exit);
#endif

		aip->PATH_DIR = 1;		//	Initialize to moving forward.
		// -- UNUSED! aip->SUBMODE = AISM_GOHIDE;		//	This forces immediate movement.
		ailp->player_awareness_type = 0;		//	If robot too aware of player, will set mode to chase
	}

	maybe_ai_path_garbage_collect();
	if (replay_path_request_probe_active && (end_seg != -1) && (aip->path_length > 0))
		input_demo_log_path_points("create_path_to_segment final", objp, &Point_segs[aip->hide_index], aip->path_length);
	if (replay_path_request_probe_active)
		input_demo_log_path_request(end_seg == -1 ? "create_path_to_segment skipped" : "create_path_to_segment done", objp, start_seg, end_seg, max_length, safety_flag, avoid_seg);

	return aip->path_length > 0 && aip->hide_index >= 0 &&
	       Point_segs[aip->hide_index + aip->path_length - 1].segnum == end_seg;

}

void create_path_to_segment(object *objp, int goalseg, int max_length, int safety_flag)
{
	create_path_to_segment_internal(objp, goalseg, max_length, safety_flag,
	                                -1, -1, -1, -1, -1, -1, 0);

}

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
void create_guidebot_direct_path(object *objp, int goalseg, int max_length)
{
	create_path_to_segment_internal(objp, goalseg, max_length, 1,
	                                -1, -1, -1, -1, -1, -1, GUIDEBOT_DIRECT_REQUEST);
}

void create_guidebot_route_path_to_segment(object *objp, int goalseg, int max_length, int safety_flag)
{
	create_path_to_segment_internal(objp, goalseg, max_length, safety_flag,
	                                -1, -1, -1, -1, -1, -1, 1);
}

int create_path_to_segment_avoiding(object *objp, int goalseg, int max_length, int safety_flag, int avoid_seg, int avoid_seg2)
{
	return create_path_to_segment_internal(objp, goalseg, max_length, safety_flag,
	                                       avoid_seg, avoid_seg2, -1, -1, -1, -1, 0);

}

int create_path_to_segment_avoiding_edges(object *objp, int goalseg, int max_length, int safety_flag, int avoid_from, int avoid_to, int avoid_from2, int avoid_to2)
{
	return create_path_to_segment_internal(objp, goalseg, max_length, safety_flag,
	                                       -1, -1, avoid_from, avoid_to,
	                                       avoid_from2, avoid_to2, 1);

}
#endif

//	-------------------------------------------------------------------------------------------------------
//	Creates a path from the objects current segment (objp->segnum) to the specified segment for the object to
//	hide in Ai_local_info[objnum].goal_segment
//	Sets	objp->ctype.ai_info.hide_index,		a pointer into Point_segs, the first point_seg of the path.
//			objp->ctype.ai_info.path_length,		length of path
//			Point_segs_free_ptr				global pointer into Point_segs array
void create_path_to_station(object *objp, int max_length)
{
	if (d1_in_d2_ai_create_path_to_station(objp, max_length))
		return;
	ai_static	*aip = &objp->ctype.ai_info;
	ai_local		*ailp = &Ai_local_info[objp-Objects];
	int			start_seg, end_seg;

	if (max_length == -1)
		max_length = MAX_DEPTH_TO_SEARCH_FOR_PLAYER;

	ailp->time_player_seen = GameTime64;			//	Prevent from resetting path quickly.

	start_seg = objp->segnum;
	end_seg = aip->hide_segment;

	if (end_seg == -1) {
		;
	} else {
		create_path_points(objp, start_seg, end_seg, Point_segs_free_ptr, &aip->path_length, max_length, 1, 1, -1);
		aip->path_length = polish_path(objp, Point_segs_free_ptr, aip->path_length);
		aip->hide_index = Point_segs_free_ptr - Point_segs;
		aip->cur_path_index = 0;

		Point_segs_free_ptr += aip->path_length;
		if (Point_segs_free_ptr - Point_segs + MAX_PATH_LENGTH*2 > MAX_POINT_SEGS) {
			//Int3();	//	Contact Mike: Stupid.
			//force_dump_ai_objects_all("Error in create_path_to_station");
			ai_reset_all_paths();
			return;
		}
//		Assert(Point_segs_free_ptr - Point_segs + MAX_PATH_LENGTH*2 < MAX_POINT_SEGS);
		aip->PATH_DIR = 1;		//	Initialize to moving forward.
		// aip->SUBMODE = AISM_GOHIDE;		//	This forces immediate movement.
		ailp->mode = AIM_FOLLOW_PATH;
		ailp->player_awareness_type = 0;
	}


	maybe_ai_path_garbage_collect();

}


//	-------------------------------------------------------------------------------------------------------
//	Create a path of length path_length for an object, stuffing info in ai_info field.
void create_n_segment_path(object *objp, int path_length, int avoid_seg)
{
	if (d1_in_d2_ai_create_random_path(objp, path_length, avoid_seg))
		return;
	ai_static	*aip=&objp->ctype.ai_info;
	ai_local		*ailp = &Ai_local_info[objp-Objects];
	int			requested_path_length = path_length;
	int			replay_path_request_probe_active = input_demo_replay_path_request_probe_active(objp);

	if (replay_path_request_probe_active)
		input_demo_log_path_request("create_n_segment_path begin", objp, objp->segnum, -2, requested_path_length, 0, avoid_seg);

	if (create_path_points(objp, objp->segnum, -2, Point_segs_free_ptr, &aip->path_length, path_length, 1, 0, avoid_seg) == -1) {
		Point_segs_free_ptr += aip->path_length;
		while ((create_path_points(objp, objp->segnum, -2, Point_segs_free_ptr, &aip->path_length, --path_length, 1, 0, -1) == -1)) {
			Assert(path_length);
		}
	}

	aip->hide_index = Point_segs_free_ptr - Point_segs;
	aip->cur_path_index = 0;
#if PATH_VALIDATION
	validate_path(8, Point_segs_free_ptr, aip->path_length);
#endif
	Point_segs_free_ptr += aip->path_length;
	if (Point_segs_free_ptr - Point_segs + MAX_PATH_LENGTH*2 > MAX_POINT_SEGS) {
		//Int3();	//	Contact Mike: This is curious, though not deadly. /eip++;g
		//force_dump_ai_objects_all("Error in crete_n_segment_path 2");
		ai_reset_all_paths();
	}

	aip->PATH_DIR = 1;		//	Initialize to moving forward.
	// -- UNUSED! aip->SUBMODE = -1;		//	Don't know what this means.
	ailp->mode = AIM_FOLLOW_PATH;

	//	If this robot is visible (player_visibility is not available) and it's running away, move towards outside with
	//	randomness to prevent a stream of bots from going away down the center of a corridor.
	if (Ai_local_info[objp-Objects].previous_visibility) {
		if (aip->path_length) {
			int	t_num_points = aip->path_length;
			move_towards_outside(&Point_segs[aip->hide_index], &t_num_points, objp, 1, 0);
			aip->path_length = t_num_points;
		}
	}

	maybe_ai_path_garbage_collect();
	if (replay_path_request_probe_active && (aip->path_length > 0))
		input_demo_log_path_points("create_n_segment_path final", objp, &Point_segs[aip->hide_index], aip->path_length);
	if (replay_path_request_probe_active)
		input_demo_log_path_request("create_n_segment_path done", objp, objp->segnum, -2, requested_path_length, 0, avoid_seg);

}

//	-------------------------------------------------------------------------------------------------------
void create_n_segment_path_to_door(object *objp, int path_length, int avoid_seg)
{
	create_n_segment_path(objp, path_length, avoid_seg);
}

extern int Connected_segment_distance;

#define Int3_if(cond) if (!cond) Int3();

//	----------------------------------------------------------------------------------------------------
void move_object_to_goal(object *objp, vms_vector *goal_point, int goal_seg)
{
	ai_static	*aip = &objp->ctype.ai_info;
	int			segnum;

	if (aip->path_length < 2)
		return;

	Assert(objp->segnum != -1);

	Assert(aip->path_length >= 2);

	if (aip->cur_path_index <= 0) {
		if (aip->behavior == AIB_STATION) {
			create_path_to_station(objp, 15);
			return;
		}
		aip->cur_path_index = 1;
		aip->PATH_DIR = 1;
	} else if (aip->cur_path_index >= aip->path_length - 1) {
		if (aip->behavior == AIB_STATION) {
			create_path_to_station(objp, 15);
			if (aip->path_length == 0) {
				ai_local		*ailp = &Ai_local_info[objp-Objects];
				ailp->mode = AIM_STILL;
			}
			return;
		}
		Assert(aip->path_length != 0);
		aip->cur_path_index = aip->path_length-2;
		aip->PATH_DIR = -1;
	} else
		aip->cur_path_index += aip->PATH_DIR;

	//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));

	objp->pos = *goal_point;
	segnum = find_object_seg(objp);

	if (segnum == -1) {
		Int3();	//	Oops, object is not in any segment.
					// Contact Mike: This is impossible.
		//	Hack, move object to center of segment it used to be in.
		compute_segment_center(&objp->pos, &Segments[objp->segnum]);
	} else
		obj_relink(objp-Objects, segnum);
}

// -- too much work -- //	----------------------------------------------------------------------------------------------------------
// -- too much work -- //	Return true if the object the companion wants to kill is reachable.
// -- too much work -- int attack_kill_object(object *objp)
// -- too much work -- {
// -- too much work -- 	object		*kill_objp;
// -- too much work -- 	fvi_info		hit_data;
// -- too much work -- 	int			fate;
// -- too much work -- 	fvi_query	fq;
// -- too much work --
// -- too much work -- 	if (Escort_kill_object == -1)
// -- too much work -- 		return 0;
// -- too much work --
// -- too much work -- 	kill_objp = &Objects[Escort_kill_object];
// -- too much work --
// -- too much work -- 	fq.p0						= &objp->pos;
// -- too much work -- 	fq.startseg				= objp->segnum;
// -- too much work -- 	fq.p1						= &kill_objp->pos;
// -- too much work -- 	fq.rad					= objp->size;
// -- too much work -- 	fq.thisobjnum			= objp-Objects;
// -- too much work -- 	fq.ignore_obj_list	= NULL;
// -- too much work -- 	fq.flags					= 0;
// -- too much work --
// -- too much work -- 	fate = find_vector_intersection(&fq,&hit_data);
// -- too much work --
// -- too much work -- 	if (fate == HIT_NONE)
// -- too much work -- 		return 1;
// -- too much work -- 	else
// -- too much work -- 		return 0;
// -- too much work -- }

//	----------------------------------------------------------------------------------------------------------
//	Optimization: If current velocity will take robot near goal, don't change velocity
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)

static int guidebot_route_waypoint_reached(const object *objp,
	const point_seg *waypoint, fix distance, fix threshold_distance)
{
	int side;
	if (waypoint->segnum == objp->segnum)
		return distance < threshold_distance;
	/* Safety paths place portal waypoints just inside the destination segment.
	 * A large actor can stop one radius short of such a point while still being
	 * correctly aligned with an open portal.  Permit that one adjacent step,
	 * but never use geometric proximity to skip a closed door or solid wall. */
	if (distance >= threshold_distance + objp->size ||
	    waypoint->segnum < 0 || waypoint->segnum > Highest_segment_index ||
	    objp->segnum < 0 || objp->segnum > Highest_segment_index)
		return 0;
	side = find_connect_side(&Segments[waypoint->segnum],
	                         &Segments[objp->segnum]);
	if (side >= 0 &&
	    (WALL_IS_DOORWAY(&Segments[objp->segnum], side) & WID_FLY_FLAG)) {
		/* Consuming a neighboring waypoint must not steer through a wall
		 * toward its successor before physics crosses the current portal */
		const ai_static *aip = &objp->ctype.ai_info;
		const int next = aip->cur_path_index + aip->PATH_DIR;
		return next >= 0 && next < aip->path_length &&
		       (Point_segs[aip->hide_index + next].segnum == waypoint->segnum ||
		        guidebot_route_waypoint_leg_clear(objp, &objp->pos, objp->segnum,
		            &Point_segs[aip->hide_index + next].point));
	}
	return 0;
}
#endif

void ai_follow_path(object *objp, int player_visibility, int previous_visibility, vms_vector *vec_to_player)
{
	if (d1_in_d2_ai_follow_path(objp, player_visibility))
		return;
	ai_static		*aip = &objp->ctype.ai_info;

	vms_vector	goal_point, new_goal_point;
	fix			dist_to_goal;
	robot_info	*robptr = &Robot_info[objp->id];
	int			forced_break, original_dir, original_index;
	ai_local		*ailp = &Ai_local_info[objp-Objects];
	fix			threshold_distance;
	fix			velocity_mag;


	if ((aip->hide_index == -1) || (aip->path_length == 0))
	{
#ifdef __ANDROID__
		if (robptr->companion)
			escort_trace_navigation_reset(
			    "path_follower_missing_path", objp, ailp, aip);
#endif
		if (ailp->mode == AIM_RUN_FROM_OBJECT) {
			create_n_segment_path(objp, 5, -1);
			//--Int3_if((aip->path_length != 0));
			ailp->mode = AIM_RUN_FROM_OBJECT;
		} else {
			create_n_segment_path(objp, 5, -1);
			//--Int3_if((aip->path_length != 0));
		}
	}

	if ((aip->hide_index + aip->path_length > Point_segs_free_ptr - Point_segs) && (aip->path_length>0)) {
		Int3();	//	Contact Mike: Bad.  Path goes into what is believed to be free space.
		//	This is debugging code.  Figure out why garbage collection
		//	didn't compress this object's path information.
		ai_path_garbage_collect();
		//force_dump_ai_objects_all("Error in ai_follow_path");
		ai_reset_all_paths();
	}

	if (aip->path_length < 2) {
		const int d2_snipe_behavior = aip->behavior == AIB_SNIPE;
		if (d2_snipe_behavior || (ailp->mode == AIM_RUN_FROM_OBJECT)) {
			if (ConsoleObject->segnum == objp->segnum) {
				create_n_segment_path(objp, AVOID_SEG_LENGTH, -1);			//	Can't avoid segment player is in, robot is already in it! (That's what the -1 is for)
				//--Int3_if((aip->path_length != 0));
			} else {
				create_n_segment_path(objp, AVOID_SEG_LENGTH, ConsoleObject->segnum);
				//--Int3_if((aip->path_length != 0));
			}
			if (d2_snipe_behavior) {
				if (robptr->thief)
					ailp->mode = AIM_THIEF_ATTACK;	//	It gets bashed in create_n_segment_path
				else
					ailp->mode = AIM_SNIPE_FIRE;	//	It gets bashed in create_n_segment_path
			} else {
				ailp->mode = AIM_RUN_FROM_OBJECT;	//	It gets bashed in create_n_segment_path
			}
		} else if (robptr->companion == 0) {
			ailp->mode = AIM_STILL;
			aip->path_length = 0;
			return;
		}
	}

	//--Int3_if(((aip->PATH_DIR == -1) || (aip->PATH_DIR == 1)));
	//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));

	goal_point = Point_segs[aip->hide_index + aip->cur_path_index].point;
	dist_to_goal = vm_vec_dist_quick(&goal_point, &objp->pos);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	/* Repair the waypoint being approached, not future points behind doors
	 * Its incoming leg must be clear from the actor's actual position */
	if (escort_route_follows_objective(objp)) {
		point_seg *waypoint = &Point_segs[aip->hide_index + aip->cur_path_index];
		vms_vector adjusted = waypoint->point;
		fvi_query query;
		fvi_info hit;
		memset(&query, 0, sizeof(query));
		memset(&hit, 0, sizeof(hit));
		query.p0 = &objp->pos;
		query.p1 = &waypoint->point;
		query.startseg = objp->segnum;
		query.rad = objp->size;
		if (ConsoleObject && ConsoleObject->size > query.rad)
			query.rad = ConsoleObject->size;
		query.thisobjnum = objp - Objects;
		/* A proximity waypoint need not be occupied exactly. Repair it only
		 * when its approach is actually stopped at geometry, not while a normal
		 * approach can still reach the follower's acceptance region */
		if (find_vector_intersection(&query, &hit) == HIT_WALL &&
		    vm_vec_dist_quick(&objp->pos, &hit.hit_pnt) <= F1_0 / 4 &&
		    guidebot_route_adjust_waypoint(objp, waypoint->segnum, &adjusted) &&
		    memcmp(&adjusted, &waypoint->point, sizeof(adjusted)) &&
		    guidebot_route_waypoint_leg_clear(objp, &objp->pos, objp->segnum, &adjusted)) {
			waypoint->point = goal_point = adjusted;
			dist_to_goal = vm_vec_dist_quick(&goal_point, &objp->pos);
		}
	}
#endif

	//	If running from player, only run until can't be seen.
	if (ailp->mode == AIM_RUN_FROM_OBJECT) {
		if ((player_visibility == 0) && (ailp->player_awareness_type == 0)) {
			fix	vel_scale;

			vel_scale = F1_0 - FrameTime/2;
			if (vel_scale < F1_0/2)
				vel_scale = F1_0/2;

			vm_vec_scale(&objp->mtype.phys_info.velocity, vel_scale);

			return;
		} else if (!(d_tick_count ^ ((objp-Objects) & 0x07))) {		//	Done 1/8 ticks.
			//	If player on path (beyond point robot is now at), then create a new path.
			point_seg	*curpsp = &Point_segs[aip->hide_index];
			int			player_segnum = ConsoleObject->segnum;
			int			i;

			//	This is probably being done every frame, which is wasteful.
			for (i=aip->cur_path_index; i<aip->path_length; i++) {
				if (curpsp[i].segnum == player_segnum) {
					if (player_segnum != objp->segnum) {
						create_n_segment_path(objp, AVOID_SEG_LENGTH, player_segnum);
					} else {
						create_n_segment_path(objp, AVOID_SEG_LENGTH, -1);
					}
					Assert(aip->path_length != 0);
					ailp->mode = AIM_RUN_FROM_OBJECT;	//	It gets bashed in create_n_segment_path
					break;
				}
			}
			if (player_visibility) {
				ailp->player_awareness_type = 1;
				ailp->player_awareness_time = F1_0;
			}
		}
	}

	//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));

	if (aip->cur_path_index < 0) {
		aip->cur_path_index = 0;
	} else if (aip->cur_path_index >= aip->path_length) {
		if (ailp->mode == AIM_RUN_FROM_OBJECT) {
			create_n_segment_path(objp, AVOID_SEG_LENGTH, ConsoleObject->segnum);
			ailp->mode = AIM_RUN_FROM_OBJECT;	//	It gets bashed in create_n_segment_path
			Assert(aip->path_length != 0);
		} else {
			aip->cur_path_index = aip->path_length-1;
		}
	}

	goal_point = Point_segs[aip->hide_index + aip->cur_path_index].point;

	//	If near goal, pick another goal point.
	forced_break = 0;		//	Gets set for short paths.
	original_dir = aip->PATH_DIR;
	original_index = aip->cur_path_index;
	velocity_mag = vm_vec_mag_quick(&objp->mtype.phys_info.velocity);
	threshold_distance = fixmul(velocity_mag, FrameTime)*2 + F1_0*2;
	if (input_demo_replay_follow_probe_active(objp) && (dist_to_goal < threshold_distance))
		input_demo_log_follow_advance_trigger(objp, dist_to_goal,
			threshold_distance, velocity_mag);
	if (input_demo_replay_follow_probe_active(objp) && (dist_to_goal < threshold_distance))
		input_demo_log_path_robot_state("follow advance trigger", objp);

	new_goal_point = Point_segs[aip->hide_index + aip->cur_path_index].point;

	//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));

	/* Route paths can fold back through geometrically close rooms separated by
	 * solid walls.  Do not consume a waypoint assigned to a later segment until
	 * physics has actually moved the companion into that segment.  Otherwise a
	 * fast companion can advance several nearby points in one frame and then
	 * steer directly at the later point through the intervening wall. */
	while (
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	       (escort_route_follows_objective(objp)
	            ? guidebot_route_waypoint_reached(
	                  objp,
	                  &Point_segs[aip->hide_index + aip->cur_path_index],
	                  dist_to_goal, threshold_distance)
	            : dist_to_goal < threshold_distance) &&
#else
	       (dist_to_goal < threshold_distance) &&
#endif
	       !forced_break) {
		//	Advance to next point on path.
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		/* The serialized cursor is a signed byte, even though route paths may
		 * contain hundreds of points. Retire only the consumed prefix of a
		 * forward companion path before incrementing beyond its range. Keep
		 * byte-sized paths intact for Classic midpoint and endpoint patrol. The
		 * terminal point and every remaining leg stay unchanged, as do the
		 * save/network AI layouts and ordinary robot patrol behavior */
		if (robptr->companion && (guidebot_routing_is_enhanced() || aip->path_length > 128) &&
		    aip->PATH_DIR > 0 && aip->cur_path_index >= 120) {
			const int consumed = aip->cur_path_index;
			aip->hide_index += consumed;
			aip->path_length -= consumed;
			aip->cur_path_index = 0;
			original_index -= consumed;
		}
#endif
		aip->cur_path_index += aip->PATH_DIR;

		//	See if next point wraps past end of path (in either direction), and if so, deal with it based on mode.
		if ((aip->cur_path_index >= aip->path_length) || (aip->cur_path_index < 0)) {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			/* The scripted route driver needs an exact endpoint for player actions
			 * Live escort paths retain the original end-of-path patrol behavior */
			if (escort_route_follows_objective(objp) &&
			    route_confirmation_controls_companion(objp) && aip->PATH_DIR > 0) {
				aip->cur_path_index = aip->path_length - 1;
				break;
			}
#endif
			if (input_demo_replay_follow_probe_active(objp))
				input_demo_log_follow_wrap(objp, player_visibility);
			if (input_demo_replay_follow_probe_active(objp))
				input_demo_log_path_robot_state("follow wrap", objp);
			//	Buddy bot.  If he's in mode to get away from player and at end of line,
			//	if player visible, then make a new path, else just return.
			if (robptr->companion) {
				if (Escort_special_goal == ESCORT_GOAL_SCRAM)
				{
					if (player_visibility) {
						// SIM RNG: this changes the live escape path the companion follows
						create_n_segment_path(objp, 16 + d_rand() * 16, -1);
						aip->path_length = polish_path(objp, &Point_segs[aip->hide_index], aip->path_length);
						Assert(aip->path_length != 0);
						ailp->mode = AIM_WANDER;	//	Special buddy mode.
						//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));
						return;
					} else {
						ailp->mode = AIM_WANDER;	//	Special buddy mode.
						vm_vec_zero(&objp->mtype.phys_info.velocity);
						vm_vec_zero(&objp->mtype.phys_info.rotvel);
						//!!Assert((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length));
						return;
					}
				}
			}

			if (aip->behavior == AIB_FOLLOW) {
				create_n_segment_path(objp, 10, ConsoleObject->segnum);
				//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));
			} else if (aip->behavior == AIB_STATION) {
				create_path_to_station(objp, 15);
				if ((aip->hide_segment != Point_segs[aip->hide_index+aip->path_length-1].segnum) || (aip->path_length == 0)) {
					ailp->mode = AIM_STILL;
				} else {
					//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));
				}
				return;
			} else if (ailp->mode == AIM_FOLLOW_PATH) {
				create_path_to_player(objp, 10, 1);
				if (aip->hide_segment != Point_segs[aip->hide_index+aip->path_length-1].segnum) {
					ailp->mode = AIM_STILL;
					return;
				} else {
					//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));
				}
			} else if (ailp->mode == AIM_RUN_FROM_OBJECT) {
				create_n_segment_path(objp, AVOID_SEG_LENGTH, ConsoleObject->segnum);
				ailp->mode = AIM_RUN_FROM_OBJECT;	//	It gets bashed in create_n_segment_path
				if (aip->path_length < 1) {
					create_n_segment_path(objp, AVOID_SEG_LENGTH, ConsoleObject->segnum);
					ailp->mode = AIM_RUN_FROM_OBJECT;	//	It gets bashed in create_n_segment_path
					if (aip->path_length < 1) {
						aip->behavior = AIB_NORMAL;
						ailp->mode = AIM_STILL;
						return;
					}
				}
				//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));
			} else {
				//	Reached end of the line.  First see if opposite end point is reachable, and if so, go there.
				//	If not, turn around.
				int			opposite_end_index;
				vms_vector	*opposite_end_point;
				fvi_info		hit_data;
				int			fate;
				fvi_query	fq;

				// See which end we're nearer and look at the opposite end point.
				if (abs(aip->cur_path_index - aip->path_length) < aip->cur_path_index) {
					//	Nearer to far end (ie, index not 0), so try to reach 0.
					opposite_end_index = 0;
				} else {
					//	Nearer to 0 end, so try to reach far end.
					opposite_end_index = aip->path_length-1;
				}

				//--Int3_if(((opposite_end_index >= 0) && (opposite_end_index < aip->path_length)));

				opposite_end_point = &Point_segs[aip->hide_index + opposite_end_index].point;

				fq.p0						= &objp->pos;
				fq.startseg				= objp->segnum;
				fq.p1						= opposite_end_point;
				fq.rad					= objp->size;
				fq.thisobjnum			= objp-Objects;
				fq.ignore_obj_list	= NULL;
				fq.flags					= 0; 				//what about trans walls???

				fate = find_vector_intersection(&fq,&hit_data);

				if (fate != HIT_WALL) {
					//	We can be circular!  Do it!
					//	Path direction is unchanged.
					aip->cur_path_index = opposite_end_index;
				} else {
					aip->PATH_DIR = -aip->PATH_DIR;
					aip->cur_path_index += aip->PATH_DIR;
				}
				//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));
			}
			break;
		} else {
			new_goal_point = Point_segs[aip->hide_index + aip->cur_path_index].point;
			goal_point = new_goal_point;
			dist_to_goal = vm_vec_dist_quick(&goal_point, &objp->pos);
			//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));
		}

		//	If went all the way around to original point, in same direction, then get out of here!
		if ((aip->cur_path_index == original_index) && (aip->PATH_DIR == original_dir)) {
#ifdef __ANDROID__
			if (robptr->companion)
				escort_trace_navigation_reset(
				    "path_follower_circular_fallback", objp, ailp, aip);
#endif
			create_path_to_player(objp, 3, 1);
			//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));
			forced_break = 1;
		}
		//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));
	}	//	end while

	if (input_demo_replay_follow_probe_active(objp) && ((aip->cur_path_index != original_index) || (aip->PATH_DIR != original_dir)))
		input_demo_log_follow_advance_result(objp, original_index,
			original_dir, dist_to_goal, threshold_distance, velocity_mag,
			forced_break);
	if (input_demo_replay_follow_probe_active(objp) && ((aip->cur_path_index != original_index) || (aip->PATH_DIR != original_dir)))
		input_demo_log_path_robot_state("follow advance result", objp);

	//	Set velocity (objp->mtype.phys_info.velocity) and orientation (objp->orient) for this object.
	//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	if (escort_route_follows_objective(objp))
		guidebot_route_recover_approach(objp, &goal_point);
#endif
	ai_path_set_orient_and_vel(objp, &goal_point, player_visibility, vec_to_player);
	//--Int3_if(((aip->cur_path_index >= 0) && (aip->cur_path_index < aip->path_length)));

}

typedef struct {
	short	path_start, objnum;
} obj_path;

int path_index_compare(obj_path *i1, obj_path *i2)
{
	if (i1->path_start < i2->path_start)
		return -1;
	else if (i1->path_start == i2->path_start)
		return 0;
	else
		return 1;
}

//	----------------------------------------------------------------------------------------------------------
//	Set orientation matrix and velocity for objp based on its desire to get to a point.
void ai_path_set_orient_and_vel(object *objp, vms_vector *goal_point, int player_visibility, vms_vector *vec_to_player)
{
	vms_vector	cur_vel = objp->mtype.phys_info.velocity;
	vms_vector	norm_cur_vel;
	vms_vector	norm_vec_to_goal;
	vms_vector	cur_pos = objp->pos;
	vms_vector	norm_fvec;
	fix			speed_scale;
	fix			dot;
	robot_info	*robptr = &Robot_info[objp->id];
	fix			max_speed;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	static object *motion_actor;
	static int motion_signature;
	static fix64 motion_time;
	static fix64 motion_contact_time;
	static int motion_pending;
	static vms_vector motion_goal, motion_command;
	int contact_reversed_motion = 0;
	if (robptr->companion && (!escort_route_follows_objective(objp) ||
	    motion_actor != objp || motion_signature != objp->signature ||
	    memcmp(&motion_goal, goal_point, sizeof(motion_goal)) ||
	    GameTime64 < motion_contact_time || GameTime64 - motion_contact_time > 2 * F1_0))
		motion_pending = 0;
	if (escort_route_follows_objective(objp) &&
	    motion_actor == objp && motion_signature == objp->signature &&
	    GameTime64 > motion_time && GameTime64 - motion_time <= F1_0 / 4 &&
	    !memcmp(&motion_goal, goal_point, sizeof(motion_goal))) {
		vms_vector actual = cur_vel;
		vm_vec_normalize_quick(&actual);
		contact_reversed_motion = vm_vec_dot(&actual, &motion_command) < 0;
	}
#endif

	//	If evading player, use highest difficulty level speed, plus something based on diff level
	max_speed = robptr->max_speed[Difficulty_level];
	if ((Ai_local_info[objp-Objects].mode == AIM_RUN_FROM_OBJECT) ||
	    (objp->ctype.ai_info.behavior == AIB_SNIPE))
		max_speed = max_speed*3/2;

	vm_vec_sub(&norm_vec_to_goal, goal_point, &cur_pos);
	vm_vec_normalize_quick(&norm_vec_to_goal);

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	/* Track actual motion between steering updates, not commanded velocity */
	static object *portal_actor;
	static int portal_signature;
	static vms_vector portal_last_pos;
	static fix64 portal_last_time;
	static fix portal_still_time;
	int portal_stalled = 0;
	if (robptr->companion) {
		const fix64 elapsed = GameTime64 - portal_last_time;
		if (escort_route_follows_objective(objp) && portal_actor == objp &&
		    portal_signature == objp->signature && elapsed > 0 && elapsed <= F1_0 / 4 &&
		    vm_vec_dist(&objp->pos, &portal_last_pos) <= F1_0 / 64)
			portal_still_time = min(F1_0, portal_still_time + (fix)elapsed);
		else
			portal_still_time = 0;
		portal_actor = objp;
		portal_signature = objp->signature;
		portal_last_pos = objp->pos;
		portal_last_time = GameTime64;
		portal_stalled = portal_still_time >= F1_0 / 4;
	}
	/* A clear waypoint can still be approached with wall-bound momentum.
	 * If the next motion hits a portal rim, align through its clear center
	 * before blending steering. Keep the route cursor and full radius */
	if (escort_route_follows_objective(objp) && portal_stalled &&
	    objp->ctype.ai_info.hide_index >= 0 &&
	    objp->ctype.ai_info.cur_path_index >= 0 &&
	    objp->ctype.ai_info.cur_path_index < objp->ctype.ai_info.path_length &&
	    objp->ctype.ai_info.hide_index + objp->ctype.ai_info.cur_path_index < MAX_POINT_SEGS &&
	    guidebot_route_waypoint_leg_clear(objp, &objp->pos, objp->segnum, goal_point)) {
		vms_vector next;
		fvi_query query;
		fvi_info hit;
		vm_vec_scale_add(&next, &objp->pos, &cur_vel, FrameTime * 2);
		memset(&query, 0, sizeof(query));
		memset(&hit, 0, sizeof(hit));
		query.p0 = &objp->pos;
		query.p1 = &next;
		query.startseg = objp->segnum;
		query.rad = objp->size;
		query.thisobjnum = objp - Objects;
		if (find_vector_intersection(&query, &hit) == HIT_WALL) {
			const int nextseg = Point_segs[objp->ctype.ai_info.hide_index + objp->ctype.ai_info.cur_path_index].segnum;
			const int side = nextseg >= 0 && nextseg <= Highest_segment_index && nextseg != objp->segnum
			    ? find_connect_side(&Segments[nextseg], &Segments[objp->segnum]) : -1;
			if (side >= 0 && (WALL_IS_DOORWAY(&Segments[objp->segnum], side) & WID_FLY_FLAG)) {
				vms_vector center;
				compute_center_point_on_side(&center, &Segments[objp->segnum], side);
				if (guidebot_route_waypoint_leg_clear(objp, &objp->pos, objp->segnum, &center)) {
					vm_vec_sub(&norm_vec_to_goal, &center, &objp->pos);
					vm_vec_normalize_quick(&norm_vec_to_goal);
					vm_vec_zero(&cur_vel);
				}
			}
		}
	}
#endif
	norm_cur_vel = cur_vel;
	vm_vec_normalize_quick(&norm_cur_vel);

	norm_fvec = objp->orient.fvec;
	vm_vec_normalize_quick(&norm_fvec);

	dot = vm_vec_dot(&norm_vec_to_goal, &norm_fvec);

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	/* Contact can reverse motion without reversing facing. Normalizing and
	 * blending opposing vectors then perpetuates backward travel. Recognize
	 * an openable-door reversal, including oblique impacts, when facing the
	 * goal but moving away from it. Brake while its full-radius approach
	 * remains blocked, then resume ordinary steering. Never open the wall here */
	if (escort_route_follows_objective(objp) && contact_reversed_motion && dot > 0 &&
	    vm_vec_dot(&norm_vec_to_goal, &norm_cur_vel) < 0) {
		fvi_query query;
		fvi_info hit;
		memset(&query, 0, sizeof(query));
		memset(&hit, 0, sizeof(hit));
		query.p0 = &objp->pos;
		query.p1 = goal_point;
		query.startseg = objp->segnum;
		query.rad = objp->size;
		if (ConsoleObject && ConsoleObject->size > query.rad)
			query.rad = ConsoleObject->size;
		query.thisobjnum = objp - Objects;
		/* An opening door is temporary contact, unlike a solid obstacle
		 * from which the actor may need to back away */
		if (find_vector_intersection(&query, &hit) == HIT_WALL &&
		    hit.hit_seg >= 0 && hit.hit_seg <= Highest_segment_index &&
		    hit.hit_side >= 0 && hit.hit_side < 6) {
			const int wall = Segments[hit.hit_seg].sides[hit.hit_side].wall_num;
			if (wall >= 0 && wall < Num_walls && Walls[wall].type == WALL_DOOR &&
			    ai_door_is_openable(objp, &Segments[hit.hit_seg], hit.hit_side)) {
				motion_pending = 1;
				motion_contact_time = GameTime64;
			}
		}
	}
	if (escort_route_follows_objective(objp) && motion_pending) {
		norm_cur_vel = norm_vec_to_goal;
		vm_vec_zero(&objp->mtype.phys_info.velocity);
		if (guidebot_route_waypoint_leg_clear(objp, &objp->pos, objp->segnum, goal_point))
			motion_pending = 0;
		else
			max_speed = 0;
	}
#endif

	//	If very close to facing opposite desired vector, perturb vector
	if (dot < -15*F1_0/16) {
		norm_cur_vel = norm_vec_to_goal;
	} else {
		if (robptr->companion && !guidebot_routing_is_enhanced())
			guidebot_original_path_smoothing(&norm_cur_vel, &norm_vec_to_goal, FrameTime);
		else {
			norm_cur_vel.x += dxx_ai_path_smoothing_delta(norm_vec_to_goal.x, FrameTime);
			norm_cur_vel.y += dxx_ai_path_smoothing_delta(norm_vec_to_goal.y, FrameTime);
			norm_cur_vel.z += dxx_ai_path_smoothing_delta(norm_vec_to_goal.z, FrameTime);
		}
	}

	vm_vec_normalize_quick(&norm_cur_vel);

	//	Set speed based on this robot type's maximum allowed speed and how hard it is turning.
	//	How hard it is turning is based on the dot product of (vector to goal) and (current velocity vector)
	//	Note that since 3*F1_0/4 is added to dot product, it is possible for the robot to back up.

	//	Set speed and orientation.
	if (dot < 0)
		dot /= -4;

	//	If in snipe mode, can move fast even if not facing that direction.
	if (objp->ctype.ai_info.behavior == AIB_SNIPE)
		if (dot < F1_0/2)
			dot = (dot + F1_0)/2;

	speed_scale = fixmul(max_speed, dot);
	vm_vec_scale(&norm_cur_vel, speed_scale);
	int precise_approach = 0;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	/* Bound the new precision command before test-speed scaling. Capping an
	 * already scaled command changes portal recovery; smoothing defeats arrival */
	if (escort_route_follows_objective(objp))
		precise_approach = guidebot_route_steer_approach(objp, goal_point, &norm_cur_vel);
	route_confirmation_scale_path_velocity(objp, &norm_cur_vel);
#endif
	/* Match Android guidebot motion during input-demo record/replay so
	 * checkpoint-backed replays stay deterministic on desktop. */
	if (robptr->companion && guidebot_routing_is_enhanced() && !precise_approach && input_demo_should_match_android_companion_velocity()) {
		objp->mtype.phys_info.velocity.x = (objp->mtype.phys_info.velocity.x + norm_cur_vel.x) / 2;
		objp->mtype.phys_info.velocity.y = (objp->mtype.phys_info.velocity.y + norm_cur_vel.y) / 2;
		objp->mtype.phys_info.velocity.z = (objp->mtype.phys_info.velocity.z + norm_cur_vel.z) / 2;
	} else
	objp->mtype.phys_info.velocity = norm_cur_vel;

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	if (robptr->companion) {
		motion_actor = objp;
		motion_signature = objp->signature;
		motion_time = GameTime64;
		motion_goal = *goal_point;
		motion_command = objp->mtype.phys_info.velocity;
		vm_vec_normalize_quick(&motion_command);
	}
#endif

	if ((Ai_local_info[objp-Objects].mode == AIM_RUN_FROM_OBJECT) ||
	    (robptr->companion == 1) ||
	    (objp->ctype.ai_info.behavior == AIB_SNIPE)) {
		if (Ai_local_info[objp-Objects].mode == AIM_SNIPE_RETREAT_BACKWARDS) {
			if ((player_visibility) && (vec_to_player != NULL))
				norm_vec_to_goal = *vec_to_player;
			else
				vm_vec_negate(&norm_vec_to_goal);
		}
		ai_turn_towards_vector(&norm_vec_to_goal, objp, robptr->turn_time[NDL-1]/2);
	} else
		ai_turn_towards_vector(&norm_vec_to_goal, objp, robptr->turn_time[Difficulty_level]);

}

int	Last_tick_garbage_collected = 0;
#ifdef EDITOR
extern short Player_path_length;
extern int Player_hide_index;
extern int Player_cur_path_index;
extern int Player_following_path_flag;
extern int Player_goal_segment;
#endif

void ai_path_get_runtime_state(ai_path_runtime_state *state)
{
	if (!state)
		return;

	state->last_tick_garbage_collected = Last_tick_garbage_collected;
	state->last_buddy_polish_path_tick = Last_buddy_polish_path_tick;
#ifdef EDITOR
	state->player_path_length = (short)Player_path_length;
	state->player_hide_index = Player_hide_index;
	state->player_cur_path_index = Player_cur_path_index;
	state->player_following_path_flag = Player_following_path_flag;
	state->player_goal_segment = Player_goal_segment;
#else
	state->player_path_length = 0;
	state->player_hide_index = -1;
	state->player_cur_path_index = 0;
	state->player_following_path_flag = 0;
	state->player_goal_segment = -1;
#endif
}

void ai_path_set_runtime_state(const ai_path_runtime_state *state)
{
	if (!state)
		return;

	Last_tick_garbage_collected = state->last_tick_garbage_collected;
	Last_buddy_polish_path_tick = state->last_buddy_polish_path_tick;
#ifdef EDITOR
	Player_path_length = state->player_path_length;
	Player_hide_index = state->player_hide_index;
	Player_cur_path_index = state->player_cur_path_index;
	Player_following_path_flag = state->player_following_path_flag;
	Player_goal_segment = state->player_goal_segment;
#endif
}

//	----------------------------------------------------------------------------------------------------------
//	Garbage colledion -- Free all unused records in Point_segs and compress all paths.
void ai_path_garbage_collect(void)
{
	int	free_path_index = 0;
	int	num_path_objects = 0;
	int	objnum;
	int	objind;
	obj_path		object_list[MAX_OBJECTS];

#ifndef NDEBUG
	force_dump_ai_objects_all("***** Start ai_path_garbage_collect *****");
#endif

	Last_tick_garbage_collected = d_tick_count;

#if PATH_VALIDATION
	validate_all_paths();
#endif
	//	Create a list of objects which have paths of length 1 or more.
	for (objnum=0; objnum <= Highest_object_index; objnum++) {
		object	*objp = &Objects[objnum];

		if ((objp->type == OBJ_ROBOT) && ((objp->control_type == CT_AI) || (objp->control_type == CT_MORPH))) {
			ai_static	*aip = &objp->ctype.ai_info;

			if (aip->path_length) {
				object_list[num_path_objects].path_start = aip->hide_index;
				object_list[num_path_objects++].objnum = objnum;
			}
		}
	}

	qsort(object_list, num_path_objects, sizeof(object_list[0]),
			(int (*)(void const *,void const *))path_index_compare);

	for (objind=0; objind < num_path_objects; objind++) {
		object		*objp;
		ai_static	*aip;
		int			i;
		int			old_index;

		objnum = object_list[objind].objnum;
		objp = &Objects[objnum];
		aip = &objp->ctype.ai_info;
		old_index = aip->hide_index;

		aip->hide_index = free_path_index;
		for (i=0; i<aip->path_length; i++)
			Point_segs[free_path_index++] = Point_segs[old_index++];
	}

	Point_segs_free_ptr = &Point_segs[free_path_index];

#ifndef NDEBUG
	{
	int i;

	force_dump_ai_objects_all("***** Finish ai_path_garbage_collect *****");

	for (i=0; i<=Highest_object_index; i++) {
		ai_static	*aip = &Objects[i].ctype.ai_info;

		if ((Objects[i].type == OBJ_ROBOT) && (Objects[i].control_type == CT_AI))
			if ((aip->hide_index + aip->path_length > Point_segs_free_ptr - Point_segs) && (aip->path_length>0))
				Int3();		//	Contact Mike: Debug trap for nasty, elusive bug.
	}

	validate_all_paths();
	}
#endif

}

//	-----------------------------------------------------------------------------
//	Do garbage collection if not been done for awhile, or things getting really critical.
void maybe_ai_path_garbage_collect(void)
{
	if (Point_segs_free_ptr - Point_segs > MAX_POINT_SEGS - MAX_PATH_LENGTH) {
		if (Last_tick_garbage_collected+1 >= d_tick_count) {
			//	This is kind of bad.  Garbage collected last frame or this frame.
			//	Just destroy all paths.  Too bad for the robots.  They are memory wasteful.
			ai_reset_all_paths();
		} else {
			//	We are really close to full, but didn't just garbage collect, so maybe this is recoverable.
			ai_path_garbage_collect();
		}
	} else if (Point_segs_free_ptr - Point_segs > 3*MAX_POINT_SEGS/4) {
		if (Last_tick_garbage_collected + 16 < d_tick_count) {
			ai_path_garbage_collect();
		}
	} else if (Point_segs_free_ptr - Point_segs > MAX_POINT_SEGS/2) {
		if (Last_tick_garbage_collected + 256 < d_tick_count) {
			ai_path_garbage_collect();
		}
	}
}

//	-----------------------------------------------------------------------------
//	Reset all paths.  Do garbage collection.
//	Should be called at the start of each level.
void ai_reset_all_paths(void)
{
	int	i;

#ifdef __ANDROID__
	if (escort_is_companion_object(Buddy_objnum))
		escort_trace_navigation_reset(
		    "ai_reset_all_paths_before", &Objects[Buddy_objnum],
		    &Ai_local_info[Buddy_objnum],
		    &Objects[Buddy_objnum].ctype.ai_info);
#endif
	for (i=0; i<=Highest_object_index; i++)
		if (Objects[i].control_type == CT_AI) {
			Objects[i].ctype.ai_info.hide_index = -1;
			Objects[i].ctype.ai_info.path_length = 0;
		}

	ai_path_garbage_collect();
#ifdef __ANDROID__
	if (escort_is_companion_object(Buddy_objnum))
		escort_trace_navigation_reset(
		    "ai_reset_all_paths_after", &Objects[Buddy_objnum],
		    &Ai_local_info[Buddy_objnum],
		    &Objects[Buddy_objnum].ctype.ai_info);
#endif

}

//	---------------------------------------------------------------------------------------------------------
//	Probably called because a robot bashed a wall, getting a bunch of retries.
//	Try to resume path.
void attempt_to_resume_path(object *objp)
{
	ai_static *aip = &objp->ctype.ai_info;
	int new_path_index;

	if ((aip->behavior == AIB_STATION) && (Robot_info[objp->id].companion != 1))
		// SIM RNG: this decides whether a stuck station robot gives up and goes still
		if (d_rand() > 8192) {
			ai_local *ailp = &Ai_local_info[objp-Objects];

			aip->hide_segment = objp->segnum;
			ailp->mode = AIM_STILL;
		}

	new_path_index = aip->cur_path_index - aip->PATH_DIR;

	if ((new_path_index >= 0) && (new_path_index < aip->path_length)) {
		aip->cur_path_index = new_path_index;
	} else {
		// At end of line and have nowhere to go.
		move_towards_segment_center(objp);
		create_path_to_station(objp, 15);
	}
}

//	----------------------------------------------------------------------------------------------------------
//					DEBUG FUNCTIONS FOLLOW
//	----------------------------------------------------------------------------------------------------------

#ifdef EDITOR
int	Test_size = 1000;

void test_create_path_many(void)
{
	point_seg	point_segs[200];
	short			num_points;

	int			i;

	for (i=0; i<Test_size; i++) {
		Cursegp = &Segments[(d_rand() * (Highest_segment_index + 1)) / D_RAND_MAX];
		Markedsegp = &Segments[(d_rand() * (Highest_segment_index + 1)) / D_RAND_MAX];
		create_path_points(&Objects[0], Cursegp-Segments, Markedsegp-Segments, point_segs, &num_points, -1, 0, 0, -1);
	}

}

void test_create_path(void)
{
	point_seg	point_segs[200];
	short			num_points;

	create_path_points(&Objects[0], Cursegp-Segments, Markedsegp-Segments, point_segs, &num_points, -1, 0, 0, -1);

}

//	For all segments in mine, create paths to all segments in mine, print results.
void test_create_all_paths(void)
{
	int	start_seg, end_seg;
	short	resultant_length;

	Point_segs_free_ptr = Point_segs;

	for (start_seg=0; start_seg<=Highest_segment_index-1; start_seg++) {
		if (Segments[start_seg].segnum != -1) {
			for (end_seg=start_seg+1; end_seg<=Highest_segment_index; end_seg++) {
				if (Segments[end_seg].segnum != -1) {
					create_path_points(&Objects[0], start_seg, end_seg, Point_segs_free_ptr, &resultant_length, -1, 0, 0, -1);
				}
			}
		}
	}
}

short	Player_path_length=0;
int	Player_hide_index=-1;
int	Player_cur_path_index=0;
int	Player_following_path_flag=0;

//	------------------------------------------------------------------------------------------------------------------
//	Set orientation matrix and velocity for objp based on its desire to get to a point.
void player_path_set_orient_and_vel(object *objp, vms_vector *goal_point)
{
	vms_vector	cur_vel = objp->mtype.phys_info.velocity;
	vms_vector	norm_cur_vel;
	vms_vector	norm_vec_to_goal;
	vms_vector	cur_pos = objp->pos;
	vms_vector	norm_fvec;
	fix			speed_scale;
	fix			dot;
	fix			max_speed;

	max_speed = Robot_info[objp->id].max_speed[Difficulty_level];

	vm_vec_sub(&norm_vec_to_goal, goal_point, &cur_pos);
	vm_vec_normalize_quick(&norm_vec_to_goal);

	norm_cur_vel = cur_vel;
	vm_vec_normalize_quick(&norm_cur_vel);

	norm_fvec = objp->orient.fvec;
	vm_vec_normalize_quick(&norm_fvec);

	dot = vm_vec_dot(&norm_vec_to_goal, &norm_fvec);
	if (Ai_local_info[objp-Objects].mode == AIM_SNIPE_RETREAT_BACKWARDS) {
		dot = -dot;
	}

	//	If very close to facing opposite desired vector, perturb vector
	if (dot < -15*F1_0/16) {
		norm_cur_vel = norm_vec_to_goal;
	} else {
		norm_cur_vel.x += dxx_ai_path_smoothing_delta(norm_vec_to_goal.x, FrameTime);
		norm_cur_vel.y += dxx_ai_path_smoothing_delta(norm_vec_to_goal.y, FrameTime);
		norm_cur_vel.z += dxx_ai_path_smoothing_delta(norm_vec_to_goal.z, FrameTime);
	}

	vm_vec_normalize_quick(&norm_cur_vel);

	//	Set speed based on this robot type's maximum allowed speed and how hard it is turning.
	//	How hard it is turning is based on the dot product of (vector to goal) and (current velocity vector)
	//	Note that since 3*F1_0/4 is added to dot product, it is possible for the robot to back up.

	//	Set speed and orientation.
	if (dot < 0)
		dot /= 4;

	speed_scale = fixmul(max_speed, dot);
	vm_vec_scale(&norm_cur_vel, speed_scale);
	objp->mtype.phys_info.velocity = norm_cur_vel;
	ai_turn_towards_vector(&norm_vec_to_goal, objp, F1_0);

}

//	----------------------------------------------------------------------------------------------------------
//	Optimization: If current velocity will take robot near goal, don't change velocity
void player_follow_path(object *objp)
{
	vms_vector	goal_point;
	fix			dist_to_goal;
	int			count, forced_break, original_index;
	int			goal_seg;
	fix			threshold_distance;

	if (!Player_following_path_flag)
		return;

	if (Player_hide_index == -1)
		return;

	if (Player_path_length < 2)
		return;

	goal_point = Point_segs[Player_hide_index + Player_cur_path_index].point;
	goal_seg = Point_segs[Player_hide_index + Player_cur_path_index].segnum;
	Assert((goal_seg >= 0) && (goal_seg <= Highest_segment_index));
	(void)goal_seg;
	dist_to_goal = vm_vec_dist_quick(&goal_point, &objp->pos);

	if (Player_cur_path_index < 0)
		Player_cur_path_index = 0;
	else if (Player_cur_path_index >= Player_path_length)
		Player_cur_path_index = Player_path_length-1;

	goal_point = Point_segs[Player_hide_index + Player_cur_path_index].point;

	count=0;

	//	If near goal, pick another goal point.
	forced_break = 0;		//	Gets set for short paths.
	//original_dir = 1;
	original_index = Player_cur_path_index;
	threshold_distance = fixmul(vm_vec_mag_quick(&objp->mtype.phys_info.velocity), FrameTime)*2 + F1_0*2;

	while ((dist_to_goal < threshold_distance) && !forced_break) {

		//	----- Debug stuff -----
		if (count++ > 20) {
			break;
		}

		//	Advance to next point on path.
		Player_cur_path_index += 1;

		//	See if next point wraps past end of path (in either direction), and if so, deal with it based on mode.
		if ((Player_cur_path_index >= Player_path_length) || (Player_cur_path_index < 0)) {
			Player_following_path_flag = 0;
			forced_break = 1;
		}

		//	If went all the way around to original point, in same direction, then get out of here!
		if (Player_cur_path_index == original_index) {
			Player_following_path_flag = 0;
			forced_break = 1;
		}

		goal_point = Point_segs[Player_hide_index + Player_cur_path_index].point;
		dist_to_goal = vm_vec_dist_quick(&goal_point, &objp->pos);

	}	//	end while

	//	Set velocity (objp->mtype.phys_info.velocity) and orientation (objp->orient) for this object.
	player_path_set_orient_and_vel(objp, &goal_point);

}


//	------------------------------------------------------------------------------------------------------------------
//	Create path for player from current segment to goal segment.
void create_player_path_to_segment(int segnum)
{
	object		*objp = ConsoleObject;

	Player_path_length=0;
	Player_hide_index=-1;
	Player_cur_path_index=0;
	Player_following_path_flag=0;

	if (create_path_points(objp, objp->segnum, segnum, Point_segs_free_ptr, &Player_path_length, 100, 0, 0, -1) == -1)
		con_printf(CON_DEBUG,"Unable to form path of length %i for myself\n", 100);

	Player_following_path_flag = 1;

	Player_hide_index = Point_segs_free_ptr - Point_segs;
	Player_cur_path_index = 0;
	Point_segs_free_ptr += Player_path_length;
	if (Point_segs_free_ptr - Point_segs + MAX_PATH_LENGTH*2 > MAX_POINT_SEGS) {
		//Int3();	//	Contact Mike: This is curious, though not deadly. /eip++;g
		ai_reset_all_paths();
	}

}
int	Player_goal_segment = -1;

void check_create_player_path(void)
{
	if (Player_goal_segment != -1)
		create_player_path_to_segment(Player_goal_segment);

	Player_goal_segment = -1;
}

#endif

//	----------------------------------------------------------------------------------------------------------
//					DEBUG FUNCTIONS ENDED
//	----------------------------------------------------------------------------------------------------------
