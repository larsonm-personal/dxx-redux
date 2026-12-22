#ifndef DXX_ROUTE_COLLISION_H
#define DXX_ROUTE_COLLISION_H

#include "object.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Route pose occupancy, including closed doors and grates */
int route_object_intersects_blocking_wall(const object *objp);
/* The blocking face may belong to a neighboring segment. */
int route_object_blocking_face(const object *objp, int *hit_seg, int *hit_side);

#ifdef __cplusplus
}
#endif

#endif
