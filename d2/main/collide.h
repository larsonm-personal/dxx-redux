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
 * Header for collide.c
 *
 */


#ifndef _COLLIDE_H
#define _COLLIDE_H

#include "playsave.h"

#ifdef DXX_PUMO_CONTACT_DEVELOPER_PROBE
// Source receipt from the robot-weapon damage consumer, never a hit prediction.
typedef struct xl_robot_weapon_damage_sample {
	int level, weapon, weapon_signature, weapon_id, weapon_valid;
	int parent_type, parent_object, parent_signature, parent_actual_type, parent_actual_signature, parent_valid;
	int target, target_signature, target_id, target_valid;
	int requested_raw, before_raw, after_raw;
	long long accepted_delta_raw, game_time_raw;
} xl_robot_weapon_damage_sample;
void xl_robot_weapon_damage_set_observer(void (*observer)(const xl_robot_weapon_damage_sample *));

typedef struct xl_weapon_wall_contact {
	int level, object, signature, weapon_id, parent_object, parent_signature;
	int hit_segment, hit_side, point[3];
	int wall, trigger, base, overlay, eclip, destroyed, effect_dest, effect_flags;
	int blew_up;
} xl_weapon_wall_contact;
void xl_weapon_wall_set_contact_observer(void (*observer)(const xl_weapon_wall_contact *));
#endif

void collide_init();
void collide_two_objects(object * A, object * B, vms_vector *collision_point);
void collide_object_with_wall(object * A, fix hitspeed, short hitseg, short hitwall, vms_vector * hitpt);
extern void apply_damage_to_player(object *player, object *killer, fix damage, ubyte possibly_friendly);

// Returns 1 if robot died, else 0.
extern int apply_damage_to_robot(object *robot, fix damage, int killer_objnum);
extern int apply_damage_to_robot_from_projectile(object *robot, fix damage, int killer_objnum, const object *projectile);

extern int Immaterial;

#define PERSISTENT_DEBRIS (PlayerCfg.PersistentDebris && !(Game_mode & GM_MULTI)) // no persistent debris in multi

extern void collide_player_and_weapon(object * player, object * weapon, vms_vector *collision_point);
extern void collide_player_and_materialization_center(object *objp);
extern void collide_robot_and_materialization_center(object *objp);

extern void scrape_player_on_wall(object *obj, short hitseg, short hitwall, vms_vector * hitpt);
extern int maybe_detonate_weapon(object *obj0p, object *obj, vms_vector *pos);

extern void collide_player_and_nasty_robot(object * player, object * robot, vms_vector *collision_point);
extern fix64 Last_thief_hit_time;
extern fix64 collide_get_collision_delay_last_play_time(void);
extern void collide_set_collision_delay_last_play_time(fix64 last_play_time);

extern void net_destroy_controlcen(object *controlcen);
extern void collide_player_and_powerup(object * player, object * powerup, vms_vector *collision_point);
extern int collide_effect_pixel_opaque(int overlay, fix u, fix v);
extern int check_effect_blowup(segment *seg,int side,vms_vector *pnt, object *blower, int force_blowup_flag);
extern void apply_damage_to_controlcen(object *controlcen, fix damage, short who);
extern void apply_damage_to_controlcen_from_projectile(object *controlcen, fix damage, short who, const object *projectile);
extern void bump_one_object(object *obj0, vms_vector *hit_dir, fix damage);

char* weapon_id_to_name(int weapon_id); 

void do_shield_warnings();

#endif /* _COLLIDE_H */
