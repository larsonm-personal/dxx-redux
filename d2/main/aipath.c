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
#include "escort_goal_policy.h"
#include "guidebot_route_internal.h"
#include "guidebot_path_recovery.h"
#include "route_collision.h"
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

/* Expand backwards to leave room for a crossing between each pair.
 * Only requested station paths supply a hull radius. */
static void insert_center_points(point_seg *psegs, int *num_points, fix radius)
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
		if (psegs[i].segnum == -1)
			continue;
		vms_vector	temp1, temp2;
		fix			dot;

		dot = vm_vec_dot(vm_vec_sub(&temp1, &psegs[i].point, &psegs[i-1].point), vm_vec_sub(&temp2, &psegs[i+1].point, &psegs[i].point));

		if ((fix64) dot * 9/8 > fixmul(vm_vec_mag(&temp1), vm_vec_mag(&temp2)) &&
		    (!radius || !guidebot_keep_station_crossing(&psegs[i], radius)))
			psegs[i].segnum = -1;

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

/* A room chosen by the direct lookup may have a center in solid
 * rock at ship radius. Before adding portal points, try an equally
 * short passage with two open links. Never bypass a wall action or
 * change the endpoints, search depth or random stream. */
static void guidebot_clear_direct_turns(const object *objp, point_seg *path, int count, fix radius)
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
			if (check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe) &&
			    guidebot_route_waypoint_leg_clear(objp, &cur[-1].point, from, &probe.pos) &&
			    guidebot_route_waypoint_leg_clear(objp, &probe.pos, alt, &cur[1].point)) {
				cur->segnum = alt;
				cur->point = probe.pos;
				break;
			}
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

static int guidebot_crossing_clear(const object *objp, point_seg *turn, int count, fix radius)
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
		q.wall_is_passable = guidebot_route_wall_is_passable;
		if (find_vector_intersection(&q, &hit) != HIT_NONE || hit.hit_seg != turn[j].segnum || hit.n_segs >= MAX_FVI_SEGS)
			return 0;
		for (int k = 0; k < hit.n_segs; ++k)
			if (hit.seglist[k] != turn[j-1].segnum && hit.seglist[k] != turn[j].segnum)
				return 0;
	}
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
static int guidebot_try_station_bend(const object *objp, point_seg *path, int *count, int hit, fix radius)
{
	int start = hit;
	if (path[start].segnum == path[start+1].segnum)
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
		guidebot_inset_turn(&turn[1], side, 3 * F1_0 / 4);
		guidebot_inset_turn(&turn[2], outside, F1_0 / 2);
		guidebot_inset_turn(&turn[3], guidebot_open_link(b, alt), 3 * F1_0 / 4);
		if (!guidebot_turn_clear(objp, turn, radius))
			continue;
		memcpy(path + start + 1, turn + 1, 3 * sizeof(*path));
		memmove(path + start + 4, path + end, (*count - end) * sizeof(*path));
		*count -= end - start - 4;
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
	object probe = { 0 };
	probe.size = radius;
	if (room == p[1].segnum) {
		/* A center can be closer to rock than the two flanking points. */
		if (room == p[2].segnum || p[-1].segnum == room ||
		    guidebot_open_link(p[-1].segnum, room) < 0 || guidebot_open_link(room, p[2].segnum) < 0)
			return 0;
		probe.segnum = room;
		probe.pos = p[1].point;
		if (!route_object_intersects_blocking_wall(&probe))
			return 0;
		probe.pos.x = (fix) (((fix64) p->point.x + p[2].point.x) / 2);
		probe.pos.y = (fix) (((fix64) p->point.y + p[2].point.y) / 2);
		probe.pos.z = (fix) (((fix64) p->point.z + p[2].point.z) / 2);
		if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe) ||
		    !guidebot_route_waypoint_leg_clear(objp, &p->point, room, &probe.pos) ||
		    !guidebot_route_waypoint_leg_clear(objp, &probe.pos, room, &p[2].point))
			return 0;
		p[1].point = probe.pos;
	} else {
		if (*count >= capacity || p[1].segnum == p[2].segnum)
			return 0;
		const int side = guidebot_open_link(room, p[1].segnum);
		if (side < 0)
			return 0;
		vms_vector mouth, offset;
		compute_center_point_on_side(&mouth, &Segments[room], side);
		vm_vec_sub(&offset, &p[1].point, &mouth);
		probe.segnum = p[1].segnum;
		vm_vec_scale_add(&probe.pos, &mouth, &offset, F1_0 / 64);
		if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe) ||
		    !guidebot_route_waypoint_leg_clear(objp, &p->point, room, &probe.pos) ||
		    !guidebot_route_waypoint_leg_clear(objp, &probe.pos, probe.segnum, &p[1].point))
			return 0;
		memmove(p + 2, p + 1, (*count - i - 1) * sizeof(*p));
		++*count;
		p[1].point = probe.pos;
	}
	return 1;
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
		const fix offsets[] = { radius / 2, radius, radius / 4 };
		for (int step = 0; step < (direct ? 3 : 2); ++step) {
			vm_vec_scale_add(&probe.pos, &p[j].point, &delta, offsets[step]);
			if (check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe) &&
			    guidebot_route_waypoint_leg_clear(objp, &p[j-1].point, p[j-1].segnum, &probe.pos) &&
			    guidebot_route_waypoint_leg_clear(objp, &probe.pos, room, &p[j+1].point)) {
				p[j].point = probe.pos;
				return 1;
			}
		}
	}
	return 0;
}

static int guidebot_route_find_blocked_segment(object *objp, point_seg *psegs,
	int *count, int start_seg, int end_seg, int *avoid_segment, int capacity)
{
	int i;
	fix radius;

	int num_points = *count;
	/* Bound local corrections per path, including rejected attempts. */
	int repairs = 0;
	if (!objp || !psegs || num_points < 2 || (!avoid_segment && !capacity))
		return 0;
	radius = objp->size;
	if (ConsoleObject && ConsoleObject->size > radius)
		radius = ConsoleObject->size;
	for (i = 0; i + 1 < num_points; ++i) {
		fvi_info hit_data;
		fvi_query query;
		int hit_type;
		int blocked_segment;

		memset(&query, 0, sizeof(query));
		memset(&hit_data, 0, sizeof(hit_data));
		query.p0 = &psegs[i].point;
		query.p1 = &psegs[i + 1].point;
		query.startseg = psegs[i].segnum;
		query.rad = radius;
		query.thisobjnum = objp - Objects;
		query.flags = FQ_PASSABLE_WALL_CALLBACK;
		query.wall_is_passable = guidebot_route_wall_is_passable;
		hit_type = find_vector_intersection(&query, &hit_data);
		if (hit_type == HIT_NONE)
			continue;
		if (capacity && repairs < 4 && hit_type == HIT_WALL && hit_data.hit_side_seg >= 0 &&
		    hit_data.hit_side_seg <= Highest_segment_index && hit_data.hit_side >= 0 &&
		    hit_data.hit_side < MAX_SIDES_PER_SEGMENT &&
		    Segments[hit_data.hit_side_seg].children[hit_data.hit_side] == -1) {
			++repairs;
			if ((repairs == 1 && (guidebot_try_taper(objp, psegs, *count, i, radius) ||
			                      guidebot_try_station_bend(objp, psegs, count, i, radius) ||
			                      guidebot_skew_crossing(objp, psegs, count, i, &hit_data, radius))) ||
			    guidebot_restore_turn(objp, psegs, count, capacity, i, radius) ||
			    guidebot_shift_clearance(objp, psegs, *count, i, &hit_data, radius, !avoid_segment) ||
			    (repairs == 1 && guidebot_shift_pair(objp, psegs, *count, i, &hit_data, radius))) {
				num_points = *count;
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
		/* Direct orders allow local repairs but no new graph search. */
		if (!avoid_segment)
			continue;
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
		if (!guidebot_route_hit_is_closed_trigger_barrier(&hit_data)) {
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
			if (clearance <= 0 || clearance >= objp->size)
				continue;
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
		*avoid_segment = blocked_segment;
		return 1;
	}
	return 0;
}
#endif

enum {
	GUIDEBOT_ROUTE_CHECK_SELECTED_PATH = 1,
	GUIDEBOT_ROUTE_AVOID_IMPOSSIBLE_ROOMS = 2,
	GUIDEBOT_DIRECT_REQUEST = 3
};

static int create_path_points_avoiding(object *objp, int start_seg, int end_seg, point_seg *psegs, short *num_points, int max_depth, int random_flag, int safety_flag, int avoid_seg, int avoid_seg2, int avoid_edge_from, int avoid_edge_to, int avoid_edge_from2, int avoid_edge_to2, int guidebot_route)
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
	const int direct_request = guidebot_route == GUIDEBOT_DIRECT_REQUEST;
	/* Direct targets came from the native companion search. Keep its
	 * doorway rules and use the larger hull only for the crossings. */
	if (direct_request)
		guidebot_route = 0;
	/* Beyond a reclosed door, the old approach is no longer available.
	 * Plan the replacement corridor with the player's full hull from the start. */
	if (guidebot_route == GUIDEBOT_ROUTE_CHECK_SELECTED_PATH && Escort_route_goal.beyond_remote_door)
		guidebot_route = GUIDEBOT_ROUTE_AVOID_IMPOSSIBLE_ROOMS;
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
			if (direct_request && side_passable && escort_route_direct_door_blocked(cur_seg, snum))
				side_passable = 0;
			if (guidebot_route && guidebot_route_recovery_edge_blocked(objp, end_seg, cur_seg, segp->children[snum]))
				side_passable = 0;
#endif

			if (IS_CHILD(segp->children[snum]) &&
			    !(((cur_seg == avoid_edge_from) && (segp->children[snum] == avoid_edge_to)) ||
			      ((cur_seg == avoid_edge_to) && (segp->children[snum] == avoid_edge_from)) ||
			      ((cur_seg == avoid_edge_from2) && (segp->children[snum] == avoid_edge_to2)) ||
			      ((cur_seg == avoid_edge_to2) && (segp->children[snum] == avoid_edge_from2))) &&
			    side_passable) {
				int			this_seg = segp->children[snum];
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
	fix clearance_radius = 0;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	/* The player follows the same bends to an object or station,
	 * including the path to its first prerequisite. */
	if (ConsoleObject &&
	    (direct_request || (guidebot_route && Escort_route_goal.active &&
	                       (escort_fixed_destination() || escort_route_is_object_request(Escort_special_goal)))))
		clearance_radius = objp->size > ConsoleObject->size ? objp->size : ConsoleObject->size;
	if (direct_request && clearance_radius && safety_flag)
		guidebot_clear_direct_turns(objp, original_psegs, l_num_points, clearance_radius);
	/* Preserve native path selection when the chosen rooms fit. Rejecting an
	 * unrelated branch during the randomized search changes simulation RNG. */
	if (guidebot_route == GUIDEBOT_ROUTE_CHECK_SELECTED_PATH) {
		for (i = 1; i < l_num_points; ++i) {
			if (level_metadata_guidebot_segment_excludes_hull(original_psegs[i].segnum))
				return create_path_points_avoiding(
				    objp, start_seg, requested_end_seg, original_psegs, num_points,
				    max_depth, random_flag, safety_flag, avoid_seg, avoid_seg2,
				    avoid_edge_from, avoid_edge_to, avoid_edge_from2, avoid_edge_to2,
				    GUIDEBOT_ROUTE_AVOID_IMPOSSIBLE_ROOMS);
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
			insert_center_points(original_psegs, &l_num_points, clearance_radius);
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
		                                    NULL, 2 * raw_num_points - 1);
	if (guidebot_route) {
		int blocked_segment;
		if (guidebot_route_find_blocked_segment(
		        objp, original_psegs, &l_num_points, start_seg, end_seg,
		        &blocked_segment, safety_flag && clearance_radius && avoid_seg < 0 && avoid_seg2 < 0 &&
		                          avoid_edge_from < 0 && avoid_edge_from2 < 0 ? 2 * raw_num_points - 1 : 0)) {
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
				    avoid_edge_from2, avoid_edge_to2, guidebot_route);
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
	                                   avoid_seg, -1, -1, -1, -1, -1, 0);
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
	    safety_flag, -1, -1, -1, -1, -1, -1, 1);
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
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		if (guidebot_route && guidebot_route != GUIDEBOT_DIRECT_REQUEST &&
		    !level_metadata_prepare_guidebot_path_view(objp - Objects))
			return 0;
#endif
		create_path_points_avoiding(objp, start_seg, end_seg, Point_segs_free_ptr,
		                            &aip->path_length, max_length, 1, safety_flag,
		                            avoid_seg, avoid_seg2, avoid_edge_from,
		                            avoid_edge_to, avoid_edge_from2, avoid_edge_to2,
		                            guidebot_route);
		aip->hide_index = Point_segs_free_ptr - Point_segs;
		aip->cur_path_index = 0;
		Point_segs_free_ptr += aip->path_length;
		if (Point_segs_free_ptr - Point_segs + MAX_PATH_LENGTH*2 > MAX_POINT_SEGS) {
			ai_reset_all_paths();
			return 0;
		}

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
