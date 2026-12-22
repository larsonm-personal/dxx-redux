#ifndef DXX_ROUTE_COLLISION_H
#define DXX_ROUTE_COLLISION_H

#include "object.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Route pose occupancy, including closed doors and grates */
int route_object_intersects_blocking_wall(const object *objp);
/* Test a projected door crossing with the same limited exceptions as the sweep. */
int route_object_intersects_projected_wall(const object *objp, int (*passable)(void *, int, int), void *user);
/* The blocking face may belong to a neighboring segment. */
int route_object_blocking_face(const object *objp, int *hit_seg, int *hit_side);

#ifdef __cplusplus
}
#endif

#endif
