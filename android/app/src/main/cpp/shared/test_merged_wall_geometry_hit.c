#include <stdio.h>
#include <string.h>

#include "merged_wall_geometry_hit.h"

static int check_outcome(const char *profile, const char *case_name,
                         int fate, int hit_wall, int hit_bad_p0,
                         int hit_side_seg, int hit_seg, int hit_side,
                         enum merged_wall_geometry_outcome expected_outcome,
                         int expected_seg, int expected_side, const char *expected_status)
{
	int segnum = 99;
	int sidenum = 99;
	enum merged_wall_geometry_outcome outcome =
	    merged_wall_classify_geometry_hit(fate, hit_wall, hit_bad_p0,
	                                      hit_side_seg, hit_seg, hit_side,
	                                      9, 6, &segnum, &sidenum);
	const char *status = merged_wall_geometry_outcome_status(outcome);

	if (outcome != expected_outcome || segnum != expected_seg ||
	    sidenum != expected_side || strcmp(status, expected_status) != 0) {
		fprintf(stderr,
		        "%s %s failed: outcome=%d seg=%d side=%d status=%s\n",
		        profile, case_name, (int) outcome, segnum, sidenum, status);
		return 0;
	}
	return 1;
}

static int check_profile(const char *profile, int hit_none, int hit_wall, int hit_bad_p0)
{
	return check_outcome(profile, "wall", hit_wall, hit_wall, hit_bad_p0,
	                     4, 2, 3, MERGED_WALL_GEOMETRY_WALL_HIT, 4, 3, "hit") &&
	       check_outcome(profile, "wall-hit-segment", hit_wall, hit_wall, hit_bad_p0,
	                     -1, 2, 5, MERGED_WALL_GEOMETRY_WALL_HIT, 2, 5, "hit") &&
	       check_outcome(profile, "none", hit_none, hit_wall, hit_bad_p0,
	                     4, 2, 3, MERGED_WALL_GEOMETRY_NO_WALL, -1, -1, "no_wall") &&
	       check_outcome(profile, "bad-start", hit_bad_p0, hit_wall, hit_bad_p0,
	                     4, 2, 3, MERGED_WALL_GEOMETRY_BAD_STARTSEG, -1, -1, "bad_startseg") &&
	       check_outcome(profile, "invalid-segment", hit_wall, hit_wall, hit_bad_p0,
	                     10, 2, 3, MERGED_WALL_GEOMETRY_INVALID_WALL_HIT, -1, -1,
	                     "invalid_wall_hit") &&
	       check_outcome(profile, "invalid-side", hit_wall, hit_wall, hit_bad_p0,
	                     4, 2, 6, MERGED_WALL_GEOMETRY_INVALID_WALL_HIT, -1, -1,
	                     "invalid_wall_hit");
}

static int check_projected_hit(void)
{
	const int projected[] = { 1, 1, 1, 1 };
	const int clipped[] = { 1, 1, 0, 1 };
	const float x[] = { 0, 8, 8, 0 };
	const float y[] = { 0, 0, 8, 8 };
	const float flat[] = { 4, 4, 4, 4 };
	const float small_x[] = { 0, 0.5f, 0 };
	const float small_y[] = { 0, 0, 0.5f };
	const float tiny_x[] = { 0, 0.01f, 0 };
	const float tiny_y[] = { 0, 0, 0.01f };

	if (!merged_wall_projected_polygon_contains_point(4, projected, x, y, 4, 4) ||
	    !merged_wall_projected_polygon_contains_point(4, projected, y, x, 0, 8) ||
	    !merged_wall_projected_polygon_contains_point(3, projected, small_x, small_y, 0.1f, 0.1f) ||
	    merged_wall_projected_polygon_contains_point(4, clipped, x, y, 4, 4) ||
	    merged_wall_projected_polygon_contains_point(4, projected, x, y, 12, 4)) {
		fprintf(stderr, "FAIL: projected wall bounds, winding, clipping or edge tolerance\n");
		return 0;
	}
	if (merged_wall_projected_polygon_contains_point(3, projected, tiny_x, tiny_y, 8, 8) ||
	    merged_wall_projected_polygon_contains_point(3, projected, small_y, small_x, 1, 1)) {
		fprintf(stderr, "FAIL: a subpixel face must not cover distant pixels\n");
		return 0;
	}
	if (merged_wall_projected_polygon_contains_point(4, projected, flat, flat, 100, 100) ||
	    merged_wall_projected_polygon_contains_point(4, projected, x, flat, 4, 4)) {
		fprintf(stderr, "FAIL: a face projected to a point or a line cannot cover a pixel\n");
		return 0;
	}
	return 1;
}

int main(void)
{
	if (!check_projected_hit())
		return 1;
	if (!check_profile("d1", 0, 1, 3) || !check_profile("d2", 0, 1, 3))
		return 1;
	puts("merged wall geometry hit tests passed");
	return 0;
}
