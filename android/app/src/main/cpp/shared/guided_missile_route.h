#ifndef DXX_GUIDED_MISSILE_ROUTE_H
#define DXX_GUIDED_MISSILE_ROUTE_H

#define GUIDED_MISSILE_ROUTE_MAX_POINTS 32

#ifdef __cplusplus
extern "C" {
#endif

typedef struct guided_missile_route_point {
	int segment;
	int position[3];
} guided_missile_route_point;

typedef struct guided_missile_route {
	int wall;
	guided_missile_route_point launch;
	int point_count;
	guided_missile_route_point points[GUIDED_MISSILE_ROUTE_MAX_POINTS];
} guided_missile_route;

/* Predicts projectile geometry only; equipment and physical flight need separate verification */
int guided_missile_route_find(int wall, const int *launch_segments, int launch_count,
                              int player_radius, int (*consume_work)(void *), void *work_user,
                              guided_missile_route *result);

/* Verify a normal shot and a guided launch from the same occupiable position. */
int guided_missile_route_after_door(int wall, const int *rooms, int count, int player_radius,
                                    int (*consume)(void *), void *user, guided_missile_route *shot, int *door_wall, int aim[3]);

/* Restrict live recovery to the target's nearby projectile geometry */
int guided_missile_route_find_nearby(int wall, const int *launch_segments, int launch_count,
                                     int player_radius, int (*consume_work)(void *), void *work_user,
                                     guided_missile_route *result);

/* Test the geometry after a certified permanent wall opening. */
int guided_missile_route_after_open_wall(int wall, const int *launch_segments, int launch_count,
                                         int player_radius, int opened_wall, int (*consume_work)(void *),
                                         void *work_user, guided_missile_route *result);

/* Recover a nearby route through a textured opening using poses on both sides. */
int guided_missile_route_find_nearby_interior(int wall, const int *launch_segments, int launch_count,
                                              int player_radius, int (*consume_work)(void *), void *work_user,
                                              guided_missile_route *result);

/* Prepare a nearby optional switch route with live object clearance. */
int guided_missile_route_find_optional(int wall, const int *launch_segments, int launch_count,
                                       int player_radius, int (*consume_work)(void *), void *work_user,
                                       guided_missile_route *result);

/* Short optional shot at the unlocked back face of an asymmetric door. */
int guided_missile_route_find_reverse_door(int wall, const int *rooms, int count, int player_radius,
                                           int (*consume_work)(void *), void *work_user, guided_missile_route *result);

/* A stock missile can approach some rear faces through an adjacent grate. */
int guided_missile_route_find_return(int wall, int front_room, const unsigned short *reachable, int player_radius, int buddy_radius,
                                     int (*consume_work)(void *), void *work_user,
                                     guided_missile_route *result, int *projectile_room);

#ifdef __cplusplus
}
#endif
#endif
