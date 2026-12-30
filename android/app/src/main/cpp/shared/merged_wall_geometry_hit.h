#ifndef DXX_REDUX_MERGED_WALL_GEOMETRY_HIT_H
#define DXX_REDUX_MERGED_WALL_GEOMETRY_HIT_H

#include <math.h>

static inline int merged_wall_projected_polygon_contains_point(int nv,
                                                               const int *pt_projected,
                                                               const float *pt_sx,
                                                               const float *pt_sy,
                                                               float px, float py)
{
	double twice_area = 0;
	int negative = 0, positive = 0;

	if (!pt_projected || !pt_sx || !pt_sy || nv < 3)
		return 0;

	for (int i = 0; i < nv; i++) {
		const int next = (i + 1) % nv;
		if (!pt_projected[i] || !pt_projected[next])
			return 0;
		const double dx = (double) pt_sx[next] - pt_sx[i];
		const double dy = (double) pt_sy[next] - pt_sy[i];
		const double cross = dx * ((double) py - pt_sy[i]) - dy * ((double) px - pt_sx[i]);
		twice_area += cross;

		/* Keep the existing edge tolerance, capped at half a pixel even
		 * for very short edges. The cross product scales with edge length */
		if (fabs(cross) <= 0.5 && cross * cross <= 0.25 * (dx * dx + dy * dy))
			continue;
		if (cross < 0)
			negative = 1;
		else
			positive = 1;
		if (negative && positive)
			return 0;
	}

	/* Check against the actual winding even if only one edge was far
	 * enough to count. A face projected to a point or line has no area */
	return twice_area > 0 ? !negative : twice_area < 0 && !positive;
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
