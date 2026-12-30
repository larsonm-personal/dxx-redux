#ifndef DXX_REDUX_MERGED_WALL_GEOMETRY_HIT_H
#define DXX_REDUX_MERGED_WALL_GEOMETRY_HIT_H

#include <math.h>

static inline int merged_wall_projected_polygon_contains_point(int nv,
                                                               const int *pt_projected,
                                                               const float *pt_sx,
                                                               const float *pt_sy,
                                                               float px, float py)
{
	float sign = 0.0f;
	double twice_area = 0;
	int i;

	if (!pt_projected || !pt_sx || !pt_sy || nv < 3)
		return 0;

	for (i = 0; i < nv; i++)
		if (!pt_projected[i])
			return 0;

	for (i = 0; i < nv; i++) {
		int next = (i + 1) % nv;
		float cross = (pt_sx[next] - pt_sx[i]) * (py - pt_sy[i]) -
		              (pt_sy[next] - pt_sy[i]) * (px - pt_sx[i]);

		/* A collapsed face has no interior. Keep the edge tolerance
		 * independent of area so tiny nonzero faces can still be hit */
		twice_area += (double) pt_sx[i] * pt_sy[next] - (double) pt_sy[i] * pt_sx[next];
		if (fabsf(cross) <= 0.5f)
			continue;
		if (sign == 0.0f) {
			sign = cross;
			continue;
		}
		if ((sign < 0.0f && cross > 0.0f) || (sign > 0.0f && cross < 0.0f))
			return 0;
	}

	return twice_area != 0;
}

enum merged_wall_geometry_outcome {
	MERGED_WALL_GEOMETRY_NO_WALL = 0,
	MERGED_WALL_GEOMETRY_WALL_HIT,
	MERGED_WALL_GEOMETRY_BAD_STARTSEG,
	MERGED_WALL_GEOMETRY_INVALID_WALL_HIT
};

static inline enum merged_wall_geometry_outcome
merged_wall_classify_geometry_hit(int fate, int hit_wall, int hit_bad_p0,
                                  int hit_side_seg, int hit_seg, int hit_side,
                                  int highest_segment_index, int max_sides,
                                  int *segnum_out, int *sidenum_out)
{
	int segnum;

	if (segnum_out)
		*segnum_out = -1;
	if (sidenum_out)
		*sidenum_out = -1;
	if (fate != hit_wall)
		return fate == hit_bad_p0 ? MERGED_WALL_GEOMETRY_BAD_STARTSEG
		                          : MERGED_WALL_GEOMETRY_NO_WALL;

	segnum = hit_side_seg >= 0 ? hit_side_seg : hit_seg;
	if (segnum < 0 || segnum > highest_segment_index ||
	    hit_side < 0 || hit_side >= max_sides)
		return MERGED_WALL_GEOMETRY_INVALID_WALL_HIT;
	if (segnum_out)
		*segnum_out = segnum;
	if (sidenum_out)
		*sidenum_out = hit_side;
	return MERGED_WALL_GEOMETRY_WALL_HIT;
}

static inline const char *
merged_wall_geometry_outcome_status(enum merged_wall_geometry_outcome outcome)
{
	switch (outcome) {
		case MERGED_WALL_GEOMETRY_WALL_HIT:
			return "hit";
		case MERGED_WALL_GEOMETRY_BAD_STARTSEG:
			return "bad_startseg";
		case MERGED_WALL_GEOMETRY_INVALID_WALL_HIT:
			return "invalid_wall_hit";
		default:
			return "no_wall";
	}
}

#endif
