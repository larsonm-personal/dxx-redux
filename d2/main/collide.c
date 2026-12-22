#ifdef DXX_XL_RUNTIME
#include "preview.h"
#include "slow_motion_runtime.h"
#include "gameplay_audio.h"
#include "texture_pixels.h"
#include "projectile.h"
#include "fluids.h"
#include "speed_boost.h"
#include "robot_generator.h"
#include "boss_spawn.h"
#include "resource_validation.h"
#include "camera_collision.h"
#include "object_birth.h"
#include "gauss_random.h"
#endif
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
 * Routines to handle collisions
 *
 */

#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#ifdef DXX_PUMO_CONTACT_DEVELOPER_PROBE
#include <string.h>
#endif

#include "rle.h"
#include "inferno.h"
#include "game.h"
#include "gr.h"
#include "stdlib.h"
#include "timer.h"
#include "bm.h"
#include "3d.h"
#include "segment.h"
#include "texmap.h"
#include "laser.h"
#include "key.h"
#include "gameseg.h"
#include "object.h"
#include "physics.h"
#include "slew.h"
#include "render.h"
#include "wall.h"
#include "vclip.h"
#include "polyobj.h"
#include "fireball.h"
#include "laser.h"
#include "dxxerror.h"
#include "ai.h"
#include "hostage.h"
#include "fuelcen.h"
#include "sounds.h"
#include "robot.h"
#include "weapon.h"
#include "player.h"
#include "gauges.h"
#include "boss_hud.h"
#include "powerup.h"
#include "newmenu.h"
#include "scores.h"
#include "effects.h"
#include "textures.h"
#include "args.h"
#ifdef NETWORK
#include "multi.h"
#ifdef __ANDROID__
#include "coop/coop_powerup_duplication.h"
#include "coop/coop_recovery.h"
#include "coop/coop_travel.h"
#endif
#endif
#include "cntrlcen.h"
#include "newdemo.h"
#include "endlevel.h"
#include "multibot.h"
#include "piggy.h"
#include "text.h"
#include "automap.h"
#include "switch.h"
#include "palette.h"
#include "gameseq.h"
#include "d1_in_d2/d1_in_d2_semantics.h"
#include "d1_in_d2/d1_in_d2.h"
#include "d1_in_d2/d1_in_d2_ai.h"
#include "d1_in_d2/d1_in_d2_weapons.h"
#include "input_demo_hooks.h"
#ifdef __ANDROID__
#include "game_introspect.h"
#endif
#include "input_demo_replay.h"
#include "input_demo_recorder.h"
#include "input_demo_debug_logging.h"
#include "route_confirmation.h"
#ifdef EDITOR
#include "editor/editor.h"
#endif

#include "collide.h"
#ifdef DXX_PUMO_CONTACT_DEVELOPER_PROBE
static void (*xl_robot_weapon_damage_observer)(const xl_robot_weapon_damage_sample *);
void xl_robot_weapon_damage_set_observer(void (*observer)(const xl_robot_weapon_damage_sample *))
{
	xl_robot_weapon_damage_observer = observer;
}
static void (*xl_weapon_wall_contact_observer)(const xl_weapon_wall_contact *);
void xl_weapon_wall_set_contact_observer(void (*observer)(const xl_weapon_wall_contact *))
{
	xl_weapon_wall_contact_observer = observer;
}
#endif
#include "escort.h"
#include "coop/coop_robot_door.h"
#include "multibot.h"

#define WALL_DAMAGE_SCALE (128) // Was 32 before 8:55 am on Thursday, September 15, changed by MK, walls were hurting me more than robots!
#define WALL_DAMAGE_THRESHOLD (F1_0/3)
#define WALL_LOUDNESS_SCALE (20)
#define FORCE_DAMAGE_THRESHOLD (F1_0/3)
#define STANDARD_EXPL_DELAY (F1_0/4)

static fix64 Collision_delay_last_play_time = 0;

fix64 collide_get_collision_delay_last_play_time(void)
{
	return Collision_delay_last_play_time;
}

void collide_set_collision_delay_last_play_time(fix64 last_play_time)
{
	Collision_delay_last_play_time = last_play_time;
}

int check_collision_delayfunc_exec()
{
	if (Collision_delay_last_play_time + (F1_0/3) < GameTime64 || Collision_delay_last_play_time > GameTime64)
	{
		Collision_delay_last_play_time = GameTime64;
		// SIM RNG: this gate also controls live collision explosion spawning
		Collision_delay_last_play_time -= (d_rand()/2); // add some randomness
		return 1;
	}
	return 0;
}

//	-------------------------------------------------------------------------------------------------------------





















//	The only reason this routine is called (as of 10/12/94) is so Brain guys can open doors.
void collide_robot_and_wall( object * robot, fix hitspeed, short hitseg, short hitwall, vms_vector * hitpt)
{
	ai_local		*ailp = &Ai_local_info[robot-Objects];

	if ((robot->id == ROBOT_BRAIN) || (robot->ctype.ai_info.behavior == AIB_RUN_FROM) || (Robot_info[robot->id].companion == 1) || (robot->ctype.ai_info.behavior == AIB_SNIPE)) {
		int	wall_num = Segments[hitseg].sides[hitwall].wall_num;
		if (wall_num != -1) {
			if ((Walls[wall_num].type == WALL_DOOR) && (Walls[wall_num].keys == KEY_NONE) && (Walls[wall_num].state == WALL_DOOR_CLOSED) && !(Walls[wall_num].flags & WALL_DOOR_LOCKED)) {
				coop_robot_open_door(robot, hitseg, hitwall);
			// -- Changed from this, 10/19/95, MK: Don't want buddy getting stranded from player
			//-- } else if ((Robot_info[robot->id].companion == 1) && (Walls[wall_num].type == WALL_DOOR) && (Walls[wall_num].keys != KEY_NONE) && (Walls[wall_num].state == WALL_DOOR_CLOSED) && !(Walls[wall_num].flags & WALL_DOOR_LOCKED)) {
			} else if ((Robot_info[robot->id].companion == 1) && (Walls[wall_num].type == WALL_DOOR)) {
				if ((ailp->mode == AIM_GOTO_PLAYER) || (Escort_special_goal == ESCORT_GOAL_SCRAM)) {
					if (Walls[wall_num].keys != KEY_NONE) {
						if (Walls[wall_num].keys & Players[Player_num].flags)
							coop_robot_open_door(robot, hitseg, hitwall);
					} else if (!(Walls[wall_num].flags & WALL_DOOR_LOCKED))
						coop_robot_open_door(robot, hitseg, hitwall);
				}
			} else if (Robot_info[robot->id].thief && Walls[wall_num].type == WALL_DOOR) {
				// Thieves can open doors for which the player has a key.
				if (Walls[wall_num].keys != KEY_NONE)
					if (Walls[wall_num].keys & Players[Player_num].flags)
							coop_robot_open_door(robot, hitseg, hitwall);
			}
		}
	}

	return;
}

//##void collide_hostage_and_wall( object * hostage, fix hitspeed, short hitseg, short hitwall, vms_vector * hitpt)	{
//##	return;
//##}

//	-------------------------------------------------------------------------------------------------------------

int apply_damage_to_clutter(object *clutter, fix damage)
{
	if ( clutter->flags&OF_EXPLODING) return 0;

	if (clutter->shields < 0 ) return 0;	//clutter already dead...

	clutter->shields -= damage;

	if (clutter->shields < 0) {
		explode_object(clutter,0);
		return 1;
	} else
		return 0;
}

//given the specified force, apply damage from that force to an object
void apply_force_damage(object *obj,fix force,object *other_obj)
{
	int	result;
	fix damage;

	if (obj->flags & (OF_EXPLODING|OF_SHOULD_BE_DEAD))
		return;		//already exploding or dead

	damage = fixdiv(force,obj->mtype.phys_info.mass) / 8;

	if ((other_obj->type == OBJ_PLAYER) && cheats.monsterdamage)
		damage = 0x7fffffff;

#ifdef DXX_XL_RUNTIME
	if (!xl_level_extensions_active() || (Game_mode & GM_MULTI))
#endif
		if (damage < FORCE_DAMAGE_THRESHOLD)
			return;

	switch (obj->type) {

		case OBJ_ROBOT:

			if (Robot_info[obj->id].attack_type == 1) {
				if (other_obj->type == OBJ_WEAPON)
					result = apply_damage_to_robot_from_projectile(obj, damage/4, other_obj->ctype.laser_info.parent_num, other_obj);
				else
					result = apply_damage_to_robot(obj,damage/4, other_obj-Objects);
			}
			else {
				if (other_obj->type == OBJ_WEAPON)
					result = apply_damage_to_robot_from_projectile(obj, damage/2, other_obj->ctype.laser_info.parent_num, other_obj);
				else
					result = apply_damage_to_robot(obj,damage/2, other_obj-Objects);
			}

			if (result && d1_in_d2_force_kill_credit_allowed(other_obj) &&
			    (other_obj->ctype.laser_info.parent_signature == ConsoleObject->signature)) {
				add_points_to_score(Robot_info[obj->id].score_value);
				// android port: coop QoL -- track local player robot kill
				coop_record_robot_kill(Player_num, Robot_info[obj->id].score_value);
			}
			break;

		case OBJ_PLAYER:

			//	If colliding with a claw type robot, do damage proportional to FrameTime because you can collide with those
			//	bots every frame since they don't move.
			if ( (other_obj->type == OBJ_ROBOT) && (Robot_info[other_obj->id].attack_type) )
				damage = fixmul(damage, FrameTime*2);

			//	Make trainee easier.
			damage = d1_in_d2_contact_damage(damage);

			#ifdef NETWORK
			if (obj->id == Player_num && Game_mode & GM_MULTI)
			{
				con_printf(CON_NORMAL, "You took %.1f damage from colliding with a ship, shields now %.1f\n", f2fl(damage), f2fl(Players[Player_num].shields - damage));

				multi_send_damage(damage, Players[Player_num].shields, OBJ_PLAYER, other_obj->id, DAMAGE_COLLISION, NULL);
			}
			#endif

			apply_damage_to_player(obj,other_obj,damage, 0);
			break;

		case OBJ_CLUTTER:

			apply_damage_to_clutter(obj,damage);
			break;

		case OBJ_CNTRLCEN: // Never hits! Reactor does not have MT_PHYSICS - it's stationary! So no force damage here.

			apply_damage_to_controlcen(obj,damage, other_obj-Objects);
			break;

		case OBJ_WEAPON:

			break; //weapons don't take damage

		default:

			Int3();

	}
}

//	-----------------------------------------------------------------------------
static fix bump_damage_force_magnitude(const vms_vector *force)
{
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active() && !(Game_mode & GM_MULTI) && !d1_in_d2_use_d1_gameplay())
		return vm_vec_mag(force);
#endif
	return vm_vec_mag_quick(force);
}

void bump_this_object(object *objp, object *other_objp, vms_vector *force, int damage_flag)
{
#ifdef DXX_XL_RUNTIME
	if (objp == ConsoleObject && xl_speed_boost_player_locked()) return;
#endif
	fix force_mag;

	if (! (objp->mtype.phys_info.flags & PF_PERSISTENT))
	{
		if (objp->type == OBJ_PLAYER) {
			vms_vector force2;
			force2.x = force->x/4;
			force2.y = force->y/4;
			force2.z = force->z/4;
			phys_apply_force(objp,&force2);
			if (damage_flag && ((other_objp->type != OBJ_ROBOT) || !Robot_info[other_objp->id].companion)) {
				force_mag = bump_damage_force_magnitude(&force2);
				apply_force_damage(objp, force_mag, other_objp);
			}
		} else if ((objp->type == OBJ_ROBOT) || (objp->type == OBJ_CLUTTER) || (objp->type == OBJ_CNTRLCEN)) {
			if (
#ifdef DXX_XL_RUNTIME
			    (xl_level_extensions_active() && !(Game_mode & GM_MULTI) && objp->type != OBJ_ROBOT) ||
#endif
			    !Robot_info[objp->id].boss_flag) {
				vms_vector force2;
#ifdef DXX_XL_RUNTIME
				if (xl_level_extensions_active() && !(Game_mode & GM_MULTI) && !d1_in_d2_use_d1_gameplay()) {
					const float scale = 1.0f / (float) (4 + Difficulty_level);
					force2.x = (fix) (force->x * scale);
					force2.y = (fix) (force->y * scale);
					force2.z = (fix) (force->z * scale);
				} else
#endif
				{
					force2.x = force->x / (4 + Difficulty_level);
					force2.y = force->y / (4 + Difficulty_level);
					force2.z = force->z / (4 + Difficulty_level);
				}

				phys_apply_force(objp, force);
				phys_apply_rot(objp, &force2);
				if (damage_flag) {
#ifdef DXX_XL_RUNTIME
					force_mag = bump_damage_force_magnitude(xl_level_extensions_active() && !(Game_mode & GM_MULTI) ? &force2 : force);
#else
					force_mag = bump_damage_force_magnitude(force);
#endif
					apply_force_damage(objp, force_mag, other_objp);
				}
			}
		}
	}
}

//	-----------------------------------------------------------------------------
//deal with two objects bumping into each other.  Apply force from collision
//to each robot.  The flags tells whether the objects should take damage from
//the collision.
void bump_two_objects(object *obj0,object *obj1,int damage_flag)
{
#ifdef DXX_XL_RUNTIME
	if (xl_static_robot_bump(obj0, obj1)) return;
#endif
	vms_vector	force;
	object		*t=NULL;
	fix scale_num = 0;
	fix scale_den = 0;
	vms_vector relative_velocity = {0, 0, 0};

	vm_vec_zero(&force);

	if (obj0->movement_type != MT_PHYSICS)
		t=obj1;
	else if (obj1->movement_type != MT_PHYSICS)
		t=obj0;

	if (t) {
		Assert(t->movement_type == MT_PHYSICS);
		fix force_scale = -t->mtype.phys_info.mass;
		vms_vector reflected_velocity;
		int reflected = 0;
#ifdef DXX_XL_RUNTIME
		reflected = xl_nonphysical_bump_reflection(t, &force, &reflected_velocity);
#endif
		if (reflected)
			force_scale *= 2;
		else
			vm_vec_copy_scale(&force,&t->mtype.phys_info.velocity,force_scale);
		input_demo_log_player_bump_probe("nonphysics_pre", obj0, obj1, &force, &force, force_scale, F1_0, damage_flag);
		if (reflected)
			t->mtype.phys_info.velocity = reflected_velocity;
		else
			phys_apply_force(t,&force);
		input_demo_log_player_bump_probe("nonphysics_post", obj0, obj1, &force, &force, force_scale, F1_0, damage_flag);
		return;
	}

#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active() && !(Game_mode & GM_MULTI) && !d1_in_d2_use_d1_gameplay()) {
		const double x = (double) obj1->pos.x - obj0->pos.x;
		const double y = (double) obj1->pos.y - obj0->pos.y;
		const double z = (double) obj1->pos.z - obj0->pos.z;
		const double dot0 = obj0->mtype.phys_info.velocity.x * x + obj0->mtype.phys_info.velocity.y * y + obj0->mtype.phys_info.velocity.z * z;
		const double dot1 = obj1->mtype.phys_info.velocity.x * x + obj1->mtype.phys_info.velocity.y * y + obj1->mtype.phys_info.velocity.z * z;
		// Fixed Dot truncates toward zero; sub-unit signed sums are not separating.
		if (dot0 <= -(double) F1_0 && dot1 >= (double) F1_0)
			return;
	}
#endif

	vm_vec_sub(&relative_velocity,&obj0->mtype.phys_info.velocity,&obj1->mtype.phys_info.velocity);
	force = relative_velocity;
	scale_num = 2*fixmul(obj0->mtype.phys_info.mass,obj1->mtype.phys_info.mass);
	scale_den = obj0->mtype.phys_info.mass+obj1->mtype.phys_info.mass;
	vm_vec_scale2(&force,scale_num,scale_den);
	input_demo_log_player_bump_probe("pre", obj0, obj1, &relative_velocity, &force, scale_num, scale_den, damage_flag);

	bump_this_object(obj1, obj0, &force, damage_flag);
	vm_vec_negate(&force);
	bump_this_object(obj0, obj1, &force, damage_flag);
	vm_vec_negate(&force);
	input_demo_log_player_bump_probe("post", obj0, obj1, &relative_velocity, &force, scale_num, scale_den, damage_flag);

}

void bump_one_object(object *obj0, vms_vector *hit_dir, fix damage)
{
	vms_vector	hit_vec;

	hit_vec = *hit_dir;
	vm_vec_scale(&hit_vec, damage);

	phys_apply_force(obj0,&hit_vec);

}

void collide_player_and_wall( object * playerobj, fix hitspeed, short hitseg, short hitwall, vms_vector * hitpt)
{
	fix damage;
	char ForceFieldHit=0;
	int tmap_num,tmap_num2;

	if (playerobj->id != Player_num) // Execute only for local player
		return;

	if (is_observer()) { return; }

	tmap_num = Segments[hitseg].sides[hitwall].tmap_num;

	//	If this wall does damage, don't make *BONK* sound, we'll be making another sound.
	if (TmapInfo[tmap_num].damage > 0)
		return;

	if (TmapInfo[tmap_num].flags & TMI_FORCE_FIELD) {
		vms_vector force;

		PALETTE_FLASH_ADD(0, 0, 60);	//flash blue

		//knock player around
		// SIM RNG: this directly perturbs live player physics on forcefield hits
#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active() && !(Game_mode & GM_MULTI) && !d1_in_d2_use_d1_gameplay()) {
			force.x = 40 * (16383 - d_rand());
			force.y = 40 * (16383 - d_rand());
			force.z = 40 * (16383 - d_rand());
		} else
#endif
		{
		force.x = 40*(d_rand() - 16384);
		force.y = 40*(d_rand() - 16384);
		force.z = 40*(d_rand() - 16384);
		}
		phys_apply_rot(playerobj, &force);

		//make sound
		digi_link_sound_to_pos( SOUND_FORCEFIELD_BOUNCE_PLAYER, hitseg, 0, hitpt, 0, f1_0 );
#ifdef NETWORK
		if (Game_mode & GM_MULTI)
			multi_send_play_sound(SOUND_FORCEFIELD_BOUNCE_PLAYER, f1_0);
#endif
		ForceFieldHit=1;
	}
	else {

    	wall_hit_process( &Segments[hitseg], hitwall, 20, playerobj->id, playerobj );
	}

	//	** Damage from hitting wall **
#ifdef DXX_XL_RUNTIME
	if (xl_preview_no_damage_segment(hitseg)) return;
#endif
	//	If the player has less than 10% shields, don't take damage from bump
	// Note: Does quad damage if hit a force field - JL
	damage = (hitspeed / WALL_DAMAGE_SCALE) * (ForceFieldHit*8 + 1);

	tmap_num2 = Segments[hitseg].sides[hitwall].tmap_num2;
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active()) tmap_num2 &= 0x3fff;
#endif

	//don't do wall damage and sound if hit lava or water
	if ((TmapInfo[tmap_num].flags & (TMI_WATER|TMI_VOLATILE)) || (tmap_num2 && (TmapInfo[tmap_num2&0x3fff].flags & (TMI_WATER|TMI_VOLATILE))))
		damage = 0;

	if (damage >= WALL_DAMAGE_THRESHOLD) {
		int	volume;
		volume = (hitspeed-(WALL_DAMAGE_SCALE*WALL_DAMAGE_THRESHOLD)) / WALL_LOUDNESS_SCALE ;

		if (input_demo_trace_collision_pose_active())
			input_demo_log_collision_player_wall_impact(
				input_demo_trace_collision_mode_name(),
				input_demo_trace_collision_frame_index(),
				playerobj,
				hitseg,
				hitwall,
				hitspeed,
				damage,
				ForceFieldHit);

		input_demo_set_awareness_source("collide_player_wall", playerobj - Objects, hitseg);
		create_awareness_event(playerobj, PA_WEAPON_WALL_COLLISION);

		if ( volume > F1_0 )
			volume = F1_0;
		if (volume > 0 && !ForceFieldHit) {  // uhhhgly hack
			digi_link_sound_to_pos( SOUND_PLAYER_HIT_WALL, hitseg, 0, hitpt, 0, volume );
			#ifdef NETWORK
			if (Game_mode & GM_MULTI)
				multi_send_play_sound(SOUND_PLAYER_HIT_WALL, volume);
			#endif
		}

		if (!(Players[Player_num].flags & PLAYER_FLAGS_INVULNERABLE)) {
			if ( Players[Player_num].shields > f1_0*10 || ForceFieldHit) {
				#ifdef NETWORK
				if (Game_mode & GM_MULTI)
				{
					con_printf(CON_NORMAL, "You took %.1f damage from hitting a wall, shields now %.1f\n", f2fl(damage), f2fl(Players[Player_num].shields - damage));

					multi_send_damage(damage, Players[Player_num].shields, OBJ_WALL, 0, DAMAGE_WALL, NULL);
				}
			  	#endif
			  	apply_damage_to_player( playerobj, playerobj, damage, 0 );			  	
			}
				if (input_demo_replay_collision_probe_active() && playerobj == ConsoleObject)
					input_demo_log_replay_player_wall_collision(playerobj, hitseg, hitwall, hitspeed, hitpt);
		}

		// -- No point in doing this unless we compute a reasonable hitpt.  Currently it is just the player's position. --MK, 01/18/96
		// -- if (!(TmapInfo[Segments[hitseg].sides[hitwall].tmap_num].flags & TMI_FORCE_FIELD)) {
		// -- 	vms_vector	hitpt1;
		// -- 	int			hitseg1;
		// --
		// -- 		vm_vec_avg(&hitpt1, hitpt, &Objects[Players[Player_num].objnum].pos);
		// -- 	hitseg1 = find_point_seg(&hitpt1, Objects[Players[Player_num].objnum].segnum);
		// -- 	if (hitseg1 != -1)
		// -- 		object_create_explosion( hitseg, hitpt, Weapon_info[0].impact_size, Weapon_info[0].wall_hit_vclip );
		// -- }

	}

	return;
}

fix64	Last_volatile_scrape_sound_time = 0;

void collide_weapon_and_wall( object * weapon, fix hitspeed, short hitseg, short hitwall, vms_vector * hitpt);
void collide_debris_and_wall( object * debris, fix hitspeed, short hitseg, short hitwall, vms_vector * hitpt);

//see if wall is volatile or water
//if volatile, cause damage to player
//returns 1=lava, 2=water
int check_volatile_wall(object *obj,int segnum,int sidenum,vms_vector *hitpt)
{
	fix tmap_num,d,water;

#ifdef DXX_XL_RUNTIME
	const int xl_type = xl_fluid_wall(obj-Objects, segnum, sidenum);
	if (xl_type >= 0) return xl_type ? ((xl_type & 1) ? 1 : 2) : 0;
#endif

	Assert(obj->type==OBJ_PLAYER);

	tmap_num = Segments[segnum].sides[sidenum].tmap_num;

	d = TmapInfo[tmap_num].damage;
	water = (TmapInfo[tmap_num].flags & TMI_WATER);
#ifdef DXX_XL_RUNTIME
	if (!d && !water && xl_preview_water_segment(segnum))
		return xl_preview_water_contact(obj-Objects, segnum);
#endif

	if (d > 0 || water) {

		if (obj->id == Player_num) {

			if (d > 0
#ifdef DXX_XL_RUNTIME
			    && !xl_preview_no_damage_segment(segnum)
#endif
			) {
				fix damage = fixmul(d,FrameTime);

				damage = d1_in_d2_contact_damage(damage);

				if (!(Players[Player_num].flags & PLAYER_FLAGS_INVULNERABLE)) {
					#ifdef NETWORK
					if (Game_mode & GM_MULTI)
					{
						con_printf(CON_NORMAL, "You took %.1f damage from lava, shields now %.1f\n", f2fl(damage), f2fl(Players[Player_num].shields - damage));

						multi_send_damage(damage, Players[Player_num].shields, OBJ_WALL, 0, DAMAGE_LAVA, NULL);
					}
					#endif
					  	
					apply_damage_to_player( obj, obj, damage, 0 );
				}

				PALETTE_FLASH_ADD(f2i(damage*4), 0, 0);	//flash red
			}

			/* D1 draws the shove direction before the rotational kick */
			if (!d1_in_d2_use_d1_gameplay()
#ifdef DXX_XL_RUNTIME
			    && (!xl_preview_no_damage_segment(segnum) || obj->mtype.phys_info.thrust.x ||
			        obj->mtype.phys_info.thrust.y || obj->mtype.phys_info.thrust.z)
#endif
			) {
				// SIM RNG: D2 spins the hit object before its wall bump
				obj->mtype.phys_info.rotvel.x = (d_rand() - 16384)/2;
				obj->mtype.phys_info.rotvel.z = (d_rand() - 16384)/2;
			}
		}

		return (d>0)?1:2;
	}
	else
	 {
		return 0;
	 }
}

//this gets called when an object is scraping along the wall
void scrape_player_on_wall(object *obj, short hitseg, short hitside, vms_vector * hitpt )
{
	int type;

#ifdef DXX_XL_RUNTIME
	const int32_t point[3] = { hitpt->x, hitpt->y, hitpt->z };
	if (xl_fluid_scrape(obj-Objects, hitseg, hitside, point)) return;
#endif

	if (obj->type != OBJ_PLAYER || obj->id != Player_num)
		return;

	if ((type=check_volatile_wall(obj,hitseg,hitside,hitpt))!=0) {
		vms_vector	hit_dir, rand_vec;

		if ((GameTime64 > Last_volatile_scrape_sound_time + F1_0/4) || (GameTime64 < Last_volatile_scrape_sound_time)) {
			int sound = (type==1)?SOUND_VOLATILE_WALL_HISS:SOUND_SHIP_IN_WATER;

			Last_volatile_scrape_sound_time = GameTime64;

			digi_link_sound_to_pos( sound, hitseg, 0, hitpt, 0, F1_0 );
#ifdef NETWORK
			if (Game_mode & GM_MULTI)
				multi_send_play_sound(sound, F1_0);
#endif
		}

		#ifdef COMPACT_SEGS
			get_side_normal(&Segments[hitseg], higside, 0, &hit_dir );
		#else
			hit_dir = Segments[hitseg].sides[hitside].normals[0];
		#endif

		make_random_vector(&rand_vec);
		vm_vec_scale_add2(&hit_dir, &rand_vec, F1_0/8);
		vm_vec_normalize_quick(&hit_dir);
		bump_one_object(obj, &hit_dir, F1_0*8);
		if (d1_in_d2_use_d1_gameplay()) {
			// SIM RNG: native D1 spins the hit object after its wall bump
			obj->mtype.phys_info.rotvel.x = (d_rand() - 16384)/2;
			obj->mtype.phys_info.rotvel.z = (d_rand() - 16384)/2;
		}
	}
}

/* Route guidance must hit the same pixel as a real switch impact.
 * Classic effects rotate the texel after rounding and only skip color 255. */
int collide_effect_pixel_opaque(int overlay, fix u, fix v)
{
	const int tm = overlay & 0x3fff;
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active())
		return !xl_texture_pixel_transparency(tm, (overlay >> 14) & 3, u, v);
#endif
	if (!tm || tm >= MAX_TEXTURES || Textures[tm].index >= MAX_BITMAP_FILES)
		return 0;
	PIGGY_PAGE_IN(Textures[tm]);
	grs_bitmap *bm = &GameBitmaps[Textures[tm].index];
	if (!bm->bm_data || bm->bm_w <= 0 || bm->bm_h <= 0)
		return 0;
	int x = ((unsigned) f2i(u * bm->bm_w)) % bm->bm_w;
	int y = ((unsigned) f2i(v * bm->bm_h)) % bm->bm_h;
	int t;
	switch (overlay & 0xc000) {
		case 0x4000:
			t = y;
			y = x;
			x = bm->bm_w - t - 1;
			break;
		case 0x8000:
			y = bm->bm_h - y - 1;
			x = bm->bm_w - x - 1;
			break;
		case 0xc000:
			t = x;
			x = y;
			y = bm->bm_h - t - 1;
			break;
	}
	if (x < 0 || x >= bm->bm_w || y < 0 || y >= bm->bm_h)
		return 0;
	if (bm->bm_flags & BM_FLAG_RLE)
		bm = rle_expand_texture(bm);
	return bm->bm_data[y * bm->bm_w + x] != TRANSPARENCY_COLOR;
}

//if an effect is hit, and it can blow up, then blow it up
//returns true if it blew up
int check_effect_blowup(segment *seg,int side,vms_vector *pnt, object *blower, int force_blowup_flag)
{
	int tm,tmf,ec,db;
	int permanent_trigger = 0;

#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active() && !(seg->sides[side].tmap_num2 & 0x3fff)) return 0;
	permanent_trigger = xl_wall_has_permanent_trigger(seg->sides[side].wall_num);
#endif

	db=0;

	//	If this wall has a trigger and the blower-upper is not the player or the buddy, abort!
	{
		int	ok_to_blow = 0;

		if (blower->ctype.laser_info.parent_type == OBJ_ROBOT &&
			blower->ctype.laser_info.parent_signature == Objects[blower->ctype.laser_info.parent_num].signature)
			if (Robot_info[Objects[blower->ctype.laser_info.parent_num].id].companion)
				ok_to_blow = 1;

		if (!(ok_to_blow || (blower->ctype.laser_info.parent_type == OBJ_PLAYER))) {
			int	trigger_num, wall_num;

			wall_num = seg->sides[side].wall_num;
			if ( wall_num != -1 ) {
				trigger_num = wall_trigger_index(Walls[wall_num].trigger);

				if (trigger_num != -1)
					return 0;
			}
		}
	}


	if ((tm=seg->sides[side].tmap_num2) != 0) {

		tmf = tm&0xc000;		//tm flags
		tm &= 0x3fff;			//tm without flags

		//check if it's an animation (monitor) or casts light
		if ((((ec=TmapInfo[tm].eclip_num)!=-1) && ((db=Effects[ec].dest_bm_num)!=-1 && !(Effects[ec].flags&EF_ONE_SHOT))) ||	(ec==-1 && (TmapInfo[tm].destroyed!=-1))) {
			fix u,v;
			if (force_blowup_flag)
				PIGGY_PAGE_IN(Textures[tm]);
			else
				find_hitpoint_uv(&u,&v,NULL,pnt,seg,side,0);	//evil: always say face zero
			if (force_blowup_flag || collide_effect_pixel_opaque(tm | tmf, u, v)) {
				int vc,sound_num;
				fix dest_size;


#ifdef NETWORK
				if ((Game_mode & GM_MULTI) && Netgame.AlwaysLighting)
			   	if (!(ec!=-1 && db!=-1 && !(Effects[ec].flags&EF_ONE_SHOT)))
				   	return(0);
#endif

				//note: this must get called before the texture changes,
				//because we use the light value of the texture to change
				//the static light in the segment
				if (!permanent_trigger) subtract_light(seg-Segments,side);

				if (Newdemo_state == ND_STATE_RECORDING)
					newdemo_record_effect_blowup( seg-Segments, side, pnt);

				if (ec!=-1) {
					dest_size = Effects[ec].dest_size;
					vc = Effects[ec].dest_vclip;
				} else {
					dest_size = i2f(20);
					vc = 3;
				}

				object_create_explosion( seg-Segments, pnt, dest_size, vc );

				if (ec!=-1 && db!=-1 && !(Effects[ec].flags&EF_ONE_SHOT)) {

					if ((sound_num = Vclip[vc].sound_num) != -1)
		  				digi_link_sound_to_pos( sound_num, seg-Segments, 0, pnt,  0, F1_0 );

					if ((sound_num=Effects[ec].sound_num)!=-1)		//kill sound
						digi_kill_sound_linked_to_segment(seg-Segments,side,sound_num);

					if (!permanent_trigger && Effects[ec].dest_eclip!=-1 && Effects[Effects[ec].dest_eclip].segnum==-1) {
						int bm_num;
						eclip *new_ec;

						new_ec = &Effects[Effects[ec].dest_eclip];
						bm_num = new_ec->changing_wall_texture;

						new_ec->time_left = new_ec->vc.frame_time;
						new_ec->frame_count = 0;
						new_ec->segnum = seg-Segments;
						new_ec->sidenum = side;
						new_ec->flags |= EF_ONE_SHOT;
						new_ec->dest_bm_num = Effects[ec].dest_bm_num;

						Assert(bm_num!=0 && seg->sides[side].tmap_num2!=0);
						seg->sides[side].tmap_num2 = bm_num | tmf;		//replace with destoyed

					}
					else if (!permanent_trigger) {
						Assert(db!=0 && seg->sides[side].tmap_num2!=0);
						seg->sides[side].tmap_num2 = db | tmf;		//replace with destoyed
					}
				}
				else {
					if (!permanent_trigger) seg->sides[side].tmap_num2 = TmapInfo[tm].destroyed | tmf;

					//assume this is a light, and play light sound
		  			digi_link_sound_to_pos( SOUND_LIGHT_BLOWNUP, seg-Segments, 0, pnt,  0, F1_0 );
				}


				return 1;		//blew up!
			}
		}
	}

	return 0;		//didn't blow up
}

//these gets added to the weapon's values when the weapon hits a volitle wall
#define VOLATILE_WALL_EXPL_STRENGTH i2f(10)
#define VOLATILE_WALL_IMPACT_SIZE	i2f(3)
#define VOLATILE_WALL_DAMAGE_FORCE	i2f(5)
#define VOLATILE_WALL_DAMAGE_RADIUS	i2f(30)

// int Show_seg_and_side = 0;

void collide_weapon_and_wall( object * weapon, fix hitspeed, short hitseg, short hitwall, vms_vector * hitpt)
{
	segment *seg = &Segments[hitseg];
	int blew_up;
	int wall_type;
	int playernum;
	int	robot_escort;

	if (!d1_in_d2_weapon_wall_impact_allowed(weapon))
		return;

	fix volume = (is_observer() && Objects[weapon->ctype.laser_info.parent_num].type == OBJ_CNTRLCEN) ? F1_0 / 4 : F1_0;

	if (weapon->id == OMEGA_ID)
		if (!ok_to_do_omega_damage(weapon)) // see comment in laser.c
			return;

	//	If this is a guided missile and it strikes fairly directly, clear bounce flag.
	if (weapon->id == GUIDEDMISS_ID) {
		fix	dot;
#ifdef __ANDROID__
		game_introspect_record_guided_wall_hit(weapon, hitseg, hitwall, hitpt->x, hitpt->y, hitpt->z);
#endif

		dot = vm_vec_dot(&weapon->orient.fvec, &Segments[hitseg].sides[hitwall].normals[0]);
		if (dot < -F1_0/6) {
			weapon->mtype.phys_info.flags &= ~PF_BOUNCE;
		}
	}

	//if an energy weapon hits a forcefield, let it bounce
	if ((TmapInfo[seg->sides[hitwall].tmap_num].flags & TMI_FORCE_FIELD) &&
		 !(weapon->type == OBJ_WEAPON && Weapon_info[weapon->id].energy_usage==0)) {

		//make sound
		digi_link_sound_to_pos( SOUND_FORCEFIELD_BOUNCE_WEAPON, hitseg, 0, hitpt, 0, volume );
#ifdef NETWORK
		if (Game_mode & GM_MULTI)
			multi_send_play_sound(SOUND_FORCEFIELD_BOUNCE_WEAPON, volume);
#endif

		return;	//bail here. physics code will bounce this object
	}

	#ifndef NDEBUG
	if (keyd_pressed[KEY_LAPOSTRO])
		if (weapon->ctype.laser_info.parent_num == Players[Player_num].objnum) {
			//	MK: Real pain when you need to know a seg:side and you've got quad lasers.
			HUD_init_message(HM_DEFAULT, "Hit at segment = %i, side = %i", hitseg, hitwall);
			if (weapon->id < 4)
				subtract_light(hitseg, hitwall);
			else if (weapon->id == FLARE_ID)
				add_light(hitseg, hitwall);
		}

		//@@#ifdef EDITOR
		//@@Cursegp = &Segments[hitseg];
		//@@Curside = hitwall;
		//@@#endif
	#endif

	if ((weapon->mtype.phys_info.velocity.x == 0) && (weapon->mtype.phys_info.velocity.y == 0) && (weapon->mtype.phys_info.velocity.z == 0)) {
		Int3();	//	Contact Matt: This is impossible.  A weapon with 0 velocity hit a wall, which doesn't move.
		return;
	}

#ifdef DXX_PUMO_CONTACT_DEVELOPER_PROBE
	xl_weapon_wall_contact contact = { 0 };
	int observe_contact = 0;
	if (xl_weapon_wall_contact_observer && weapon->ctype.laser_info.parent_type == OBJ_PLAYER &&
	    weapon->ctype.laser_info.parent_num == Players[Player_num].objnum &&
	    weapon->ctype.laser_info.parent_signature == Objects[Players[Player_num].objnum].signature) {
		const int wall_num = seg->sides[hitwall].wall_num;
		const int overlay = seg->sides[hitwall].tmap_num2 & 0x3fff;
		contact.object = weapon - Objects;
		contact.level = Current_level_num;
		contact.signature = weapon->signature;
		contact.weapon_id = weapon->id;
		contact.parent_object = weapon->ctype.laser_info.parent_num;
		contact.parent_signature = weapon->ctype.laser_info.parent_signature;
		contact.hit_segment = hitseg;
		contact.hit_side = hitwall;
		contact.point[0] = hitpt->x;
		contact.point[1] = hitpt->y;
		contact.point[2] = hitpt->z;
		contact.wall = wall_num;
		contact.trigger = wall_num >= 0 && wall_num < Num_walls ? wall_trigger_index(Walls[wall_num].trigger) : -1;
		contact.base = seg->sides[hitwall].tmap_num;
		contact.overlay = seg->sides[hitwall].tmap_num2;
		contact.eclip = contact.destroyed = contact.effect_dest = contact.effect_flags = -1;
		if (overlay > 0 && overlay < NumTextures) {
			contact.eclip = TmapInfo[overlay].eclip_num;
			contact.destroyed = TmapInfo[overlay].destroyed;
			if (contact.eclip >= 0 && contact.eclip < Num_effects) {
				contact.effect_dest = Effects[contact.eclip].dest_bm_num;
				contact.effect_flags = Effects[contact.eclip].flags;
			}
		}
		observe_contact = 1;
	}
#endif
	blew_up = check_effect_blowup(seg,hitwall,hitpt, weapon, 0);
#ifdef DXX_PUMO_CONTACT_DEVELOPER_PROBE
	if (observe_contact) {
		contact.blew_up = blew_up;
		xl_weapon_wall_contact_observer(&contact);
	}
#endif

	//if ((seg->sides[hitwall].tmap_num2==0) && (TmapInfo[seg->sides[hitwall].tmap_num].flags & TMI_VOLATILE)) {

	if ((weapon->ctype.laser_info.parent_type == OBJ_ROBOT) &&
		(weapon->ctype.laser_info.parent_signature == Objects[weapon->ctype.laser_info.parent_num].signature) &&
		(Robot_info[Objects[weapon->ctype.laser_info.parent_num].id].companion==1)) {
		robot_escort = 1;

		if (Game_mode & GM_MULTI) {
#ifdef NETWORK
			if (Game_mode & GM_MULTI_COOP)
				playernum = (Escort_owner_player >= 0 && Escort_owner_player < MAX_PLAYERS &&
				             Players[Escort_owner_player].connected != CONNECT_DISCONNECTED) ? Escort_owner_player : Player_num;
			else
#endif
			{
				Int3();  // Get Jason!
				return;
			}
		} else
			playernum = Player_num;		//if single player, he's the player's buddy
	}
	else {
		robot_escort = 0;

		if (Objects[weapon->ctype.laser_info.parent_num].type == OBJ_PLAYER)
			playernum = Objects[weapon->ctype.laser_info.parent_num].id;
		else
			playernum = -1;		//not a player (thus a robot)
	}

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	route_confirmation_note_player_wall_shot(weapon, hitseg, hitwall, blew_up, hitpt);
#endif
	if (blew_up) {		//could be a wall switch
		//for wall triggers, always say that the player shot it out.  This is
		//because robots can shoot out wall triggers, and so the trigger better
		//take effect
		//	NO -- Changed by MK, 10/18/95.  We don't want robots blowing puzzles.  Only player or buddy can open!
		int trigger_actor = weapon->ctype.laser_info.parent_num;
#ifdef DXX_XL_RUNTIME
		// XL credits direct companion switch hits to the local player
		if (robot_escort && !(Game_mode & GM_MULTI) && Objects[trigger_actor].type == OBJ_ROBOT && xl_level_extensions_active())
			trigger_actor = Players[Player_num].objnum;
#endif
		check_trigger(seg, hitwall, trigger_actor, 1);
	}

	if (weapon->id == EARTHSHAKER_ID)
		smega_rock_stuff_at(&weapon->pos);

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	const int blastable_wall = seg->sides[hitwall].wall_num;
	const fix blastable_hp = blastable_wall >= 0 && blastable_wall < Num_walls && Walls[blastable_wall].type == WALL_BLASTABLE ? Walls[blastable_wall].hps : 0;
#endif
	wall_type = wall_hit_process( seg, hitwall, weapon->shields, playernum, weapon );
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	if (blastable_hp > 0 && Walls[blastable_wall].hps < blastable_hp)
		route_confirmation_note_blastable_wall_damage(weapon, hitseg, hitwall, blastable_wall, blastable_hp, Walls[blastable_wall].hps);
#endif
	int overlay = seg->sides[hitwall].tmap_num2;
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active()) overlay &= 0x3fff;
#endif

	// Wall is volatile if either tmap 1 or 2 is volatile
	if ((TmapInfo[seg->sides[hitwall].tmap_num].flags & TMI_VOLATILE) || (overlay && (TmapInfo[overlay&0x3fff].flags & TMI_VOLATILE))) {
		weapon_info *wi = &Weapon_info[weapon->id];
		int vclip;

		//we've hit a volatile wall

		digi_link_sound_to_pos( SOUND_VOLATILE_WALL_HIT,hitseg, 0, hitpt, 0, volume );

		if (!d1_in_d2_volatile_weapon_impact(weapon, hitseg, hitpt)) {
			//for most weapons, use volatile wall hit.  For mega, use its special vclip
			vclip = (weapon->id == MEGA_ID)?Weapon_info[weapon->id].robot_hit_vclip:VCLIP_VOLATILE_WALL_HIT;

			//	New by MK: If powerful badass, explode as badass, not due to lava, fixes megas being wimpy in lava.
			if (wi->damage_radius >= VOLATILE_WALL_DAMAGE_RADIUS/2) {
				explode_badass_weapon(weapon, d1_in_d2_badass_explosion_pos(weapon, hitpt));
			} else {
				object_create_badass_explosion( weapon, hitseg, hitpt,
					wi->impact_size + VOLATILE_WALL_IMPACT_SIZE,
					vclip,
					wi->strength[Difficulty_level]/4+VOLATILE_WALL_EXPL_STRENGTH,	//	diminished by mk on 12/08/94, i was doing 70 damage hitting lava on lvl 1.
					wi->damage_radius+VOLATILE_WALL_DAMAGE_RADIUS,
					wi->strength[Difficulty_level]/2+VOLATILE_WALL_DAMAGE_FORCE,
					weapon->ctype.laser_info.parent_num );
			}
		}

		weapon->flags |= OF_SHOULD_BE_DEAD;		//make flares die in lava

	}
	else if ((TmapInfo[seg->sides[hitwall].tmap_num].flags & TMI_WATER) || (overlay && (TmapInfo[overlay&0x3fff].flags & TMI_WATER))) {
		weapon_info *wi = &Weapon_info[weapon->id];

		//we've hit water

		//	MK: 09/13/95: Badass in water is 1/2 normal intensity.
		if ( Weapon_info[weapon->id].matter ) {

			digi_link_sound_to_pos( SOUND_MISSILE_HIT_WATER,hitseg, 0, hitpt, 0, volume );

			if ( Weapon_info[weapon->id].damage_radius ) {

#ifdef DXX_XL_RUNTIME
				if (!xl_gameplay_weapon_explosion(weapon-Objects, 1))
#endif
					digi_link_sound_to_object(SOUND_BADASS_EXPLOSION, weapon-Objects, 0, volume);

				//	MK: 09/13/95: Badass in water is 1/2 normal intensity.
				object_create_badass_explosion( weapon, hitseg, hitpt,
					wi->impact_size/2,
					wi->robot_hit_vclip,
					wi->strength[Difficulty_level]/4,
					wi->damage_radius,
					wi->strength[Difficulty_level]/2,
					weapon->ctype.laser_info.parent_num );
			}
			else
				object_create_explosion( weapon->segnum, &weapon->pos, Weapon_info[weapon->id].impact_size, Weapon_info[weapon->id].wall_hit_vclip );

		} else {
			digi_link_sound_to_pos( SOUND_LASER_HIT_WATER,hitseg, 0, hitpt, 0, volume );
			object_create_explosion( weapon->segnum, &weapon->pos, Weapon_info[weapon->id].impact_size, VCLIP_WATER_HIT );
		}

		weapon->flags |= OF_SHOULD_BE_DEAD;		//make flares die in water

	}
	else {

		if (weapon->mtype.phys_info.flags & PF_BOUNCE) {

			//do special bound sound & effect

		}
		else {

			//if it's not the player's weapon, or it is the player's and there
			//is no wall, and no blowing up monitor, then play sound
			if ((weapon->ctype.laser_info.parent_type != OBJ_PLAYER) ||	((seg->sides[hitwall].wall_num == -1 || wall_type==WHP_NOT_SPECIAL) && !blew_up))
				if ((Weapon_info[weapon->id].wall_hit_sound > -1 ) && (!(weapon->flags & OF_SILENT)))
					digi_link_sound_to_pos( Weapon_info[weapon->id].wall_hit_sound,weapon->segnum, 0, &weapon->pos, 0, volume );

			if ( Weapon_info[weapon->id].wall_hit_vclip > -1 )	{
				if ( Weapon_info[weapon->id].damage_radius )
					explode_badass_weapon(weapon, d1_in_d2_badass_explosion_pos(weapon, hitpt));
				else
					object_create_explosion( weapon->segnum, &weapon->pos, Weapon_info[weapon->id].impact_size, Weapon_info[weapon->id].wall_hit_vclip );
			}
		}
	}

	//	If weapon fired by player or companion...
	if (( weapon->ctype.laser_info.parent_type== OBJ_PLAYER ) || robot_escort) {

		if (!(weapon->flags & OF_SILENT) && (weapon->ctype.laser_info.parent_num == Players[Player_num].objnum)) {
			input_demo_record_wall_impact_event(weapon, hitwall, blew_up, robot_escort);
			if (input_demo_trace_collision_pose_active())
				input_demo_log_collision_weapon_wall_impact(
					input_demo_trace_collision_mode_name(),
					input_demo_trace_collision_frame_index(),
					weapon,
					hitwall,
					blew_up,
					robot_escort);
			input_demo_set_awareness_source("collide_weapon_wall", weapon - Objects, hitseg);
			create_awareness_event(weapon, PA_WEAPON_WALL_COLLISION);			// object "weapon" can attract attention to player
		}

//		if (weapon->id != FLARE_ID) {
//	We now allow flares to open doors.
		{

			if (((weapon->id != FLARE_ID) || (weapon->ctype.laser_info.parent_type != OBJ_PLAYER)) && !(weapon->mtype.phys_info.flags & PF_BOUNCE))
				weapon->flags |= OF_SHOULD_BE_DEAD;

			//don't let flares stick in force fields
			if ((weapon->id == FLARE_ID) && (TmapInfo[seg->sides[hitwall].tmap_num].flags & TMI_FORCE_FIELD))
				weapon->flags |= OF_SHOULD_BE_DEAD;

			if (!(weapon->flags & OF_SILENT)) {
				switch (wall_type) {

					case WHP_NOT_SPECIAL:
						//should be handled above
						//digi_link_sound_to_pos( Weapon_info[weapon->id].wall_hit_sound, weapon->segnum, 0, &weapon->pos, 0, volume );
						break;

					case WHP_NO_KEY:
						//play special hit door sound (if/when we get it)
						digi_link_sound_to_pos( SOUND_WEAPON_HIT_DOOR, weapon->segnum, 0, &weapon->pos, 0, volume );
#ifdef NETWORK
			         if (Game_mode & GM_MULTI)
							multi_send_play_sound( SOUND_WEAPON_HIT_DOOR, volume );
#endif

						break;

					case WHP_BLASTABLE:
						//play special blastable wall sound (if/when we get it)
						if ((Weapon_info[weapon->id].wall_hit_sound > -1 ) && (!(weapon->flags & OF_SILENT)))
							digi_link_sound_to_pos( SOUND_WEAPON_HIT_BLASTABLE, weapon->segnum, 0, &weapon->pos, 0, volume );
						break;

					case WHP_DOOR:
						//don't play anything, since door open sound will play
						break;
				}
			} // else
		} // else {
			//	if (weapon->lifeleft <= 0)
			//	weapon->flags |= OF_SHOULD_BE_DEAD;
		// }

	} else {
		// This is a robot's laser
		if (!(weapon->mtype.phys_info.flags & PF_BOUNCE))
			weapon->flags |= OF_SHOULD_BE_DEAD;
	}

	return;
}

//##void collide_camera_and_wall( object * camera, fix hitspeed, short hitseg, short hitwall, vms_vector * hitpt)	{
//##	return;
//##}

//##void collide_powerup_and_wall( object * powerup, fix hitspeed, short hitseg, short hitwall, vms_vector * hitpt)	{
//##	return;
//##}

void collide_debris_and_wall( object * debris, fix hitspeed, short hitseg, short hitwall, vms_vector * hitpt)	{
	if (!PERSISTENT_DEBRIS || TmapInfo[Segments[hitseg].sides[hitwall].tmap_num].damage) {
		input_demo_log_debris_collision_event("wall_hit", debris, NULL,
			hitspeed, hitseg, hitwall, hitpt);
		explode_object(debris,0);
	}
	return;
}

//##void collide_fireball_and_fireball( object * fireball1, object * fireball2, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_fireball_and_robot( object * fireball, object * robot, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_fireball_and_hostage( object * fireball, object * hostage, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_fireball_and_player( object * fireball, object * player, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_fireball_and_weapon( object * fireball, object * weapon, vms_vector *collision_point ) {
//##	//weapon->flags |= OF_SHOULD_BE_DEAD;
//##	return;
//##}

//##void collide_fireball_and_camera( object * fireball, object * camera, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_fireball_and_powerup( object * fireball, object * powerup, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_fireball_and_debris( object * fireball, object * debris, vms_vector *collision_point ) {
//##	return;
//##}

//	-------------------------------------------------------------------------------------------------------------------
void collide_robot_and_robot( object * robot1, object * robot2, vms_vector *collision_point ) {
	bump_two_objects(robot1, robot2, 1);
	return;
}

void collide_robot_and_controlcen( object * obj1, object * obj2, vms_vector *collision_point )
{
	if (obj1->type == OBJ_ROBOT) {
		vms_vector	hitvec;
		vm_vec_normalize(vm_vec_sub(&hitvec, &obj2->pos, &obj1->pos));
		bump_one_object(obj1, &hitvec, 0);
	} else {
		vms_vector	hitvec;
		vm_vec_normalize(vm_vec_sub(&hitvec, &obj1->pos, &obj2->pos));
		bump_one_object(obj2, &hitvec, 0);
	}
}

//##void collide_robot_and_hostage( object * robot, object * hostage, vms_vector *collision_point ) {
//##	return;
//##}

fix64 Last_thief_hit_time;

void collide_robot_and_player( object * robot, object * playerobj, vms_vector *collision_point )
{
#ifdef DXX_XL_RUNTIME
	if (xl_static_robot_player_contact(robot, playerobj)) return;
#endif
	int	steal_attempt = 0;
	input_demo_log_replay_collision_pair("collide_robot_player_entry", robot,
		playerobj, collision_point);
	input_demo_debug_log_player_robot_contact_probe("robot_player_entry", (void *)playerobj, (void *)robot, (void *)collision_point, 0);

	if (object_is_observer(playerobj)) {
		return;
	}

	if (!d1_in_d2_robot_contact_allowed(robot)) {
		input_demo_debug_log_player_robot_contact_probe("robot_player_skip_exploding", (void *)playerobj, (void *)robot, (void *)collision_point, 0);
		return;
	}

	if (playerobj->id == Player_num) {
		if (Robot_info[robot->id].companion) {	//	Player and companion don't collide.
			input_demo_debug_log_player_robot_contact_probe("robot_player_skip_companion", (void *)playerobj, (void *)robot, (void *)collision_point, 0);
			return;
		}
		if (Robot_info[robot->id].kamikaze) {
			apply_damage_to_robot(robot, robot->shields+1, playerobj-Objects);
			input_demo_debug_log_player_robot_contact_probe("robot_player_kamikaze", (void *)playerobj, (void *)robot, (void *)collision_point, 0);
			if (playerobj == ConsoleObject) {
				add_points_to_score(Robot_info[robot->id].score_value);
				// android port: coop QoL -- track local player robot kill
				coop_record_robot_kill(Player_num, Robot_info[robot->id].score_value);
			}
		}

		if (Robot_info[robot->id].thief) {
			int replay_thief_contact_probe_active = input_demo_trace_thief_contact_active(robot);
			if (Ai_local_info[robot-Objects].mode == AIM_THIEF_ATTACK) {
				int pre_mercury_ammo = Players[playerobj->id].secondary_ammo[8];
				int pre_stolen_item_index = Stolen_item_index;
				Last_thief_hit_time = GameTime64;
				attempt_to_steal_item(robot, playerobj->id);
				steal_attempt = 1;
				if (replay_thief_contact_probe_active)
					printf(
						"Input demo replay thief contact: frame=%u step=attack obj=%d seg=%d mode=%d aware=%d next_action=%d last_hit=%lld mercury=%d->%d stolen_index=%d->%d player_seg=%d robot_pos=(%d,%d,%d) player_pos=(%d,%d,%d)\n",
						input_demo_trace_frame_index(),
						(int)(robot - Objects),
						robot->segnum,
						Ai_local_info[robot-Objects].mode,
						Ai_local_info[robot-Objects].player_awareness_type,
						Ai_local_info[robot-Objects].next_action_time,
						(long long)Last_thief_hit_time,
						pre_mercury_ammo,
						Players[playerobj->id].secondary_ammo[8],
						pre_stolen_item_index,
						Stolen_item_index,
						playerobj->segnum,
						robot->pos.x,
						robot->pos.y,
						robot->pos.z,
						playerobj->pos.x,
						playerobj->pos.y,
						playerobj->pos.z);
					fflush(stdout);
				input_demo_debug_log_player_robot_contact_probe("robot_player_thief_attack", (void *)playerobj, (void *)robot, (void *)collision_point, 0);
			} else if (GameTime64 - Last_thief_hit_time < F1_0*2) {
				if (replay_thief_contact_probe_active)
					printf(
						"Input demo replay thief contact: frame=%u step=skip_window obj=%d seg=%d mode=%d aware=%d next_action=%d last_hit=%lld player_seg=%d robot_pos=(%d,%d,%d) player_pos=(%d,%d,%d)\n",
						input_demo_trace_frame_index(),
						(int)(robot - Objects),
						robot->segnum,
						Ai_local_info[robot-Objects].mode,
						Ai_local_info[robot-Objects].player_awareness_type,
						Ai_local_info[robot-Objects].next_action_time,
						(long long)Last_thief_hit_time,
						playerobj->segnum,
						robot->pos.x,
						robot->pos.y,
						robot->pos.z,
						playerobj->pos.x,
						playerobj->pos.y,
						playerobj->pos.z);
					fflush(stdout);
				input_demo_debug_log_player_robot_contact_probe("robot_player_skip_thief_window", (void *)playerobj, (void *)robot, (void *)collision_point, 0);
				return;		//	ZOUNDS!  BRILLIANT!  Thief not collide with player if not stealing!
								// NO!  VERY DUMB!  makes thief look very stupid if player hits him while cloaked! -AP
			}
			else
				Last_thief_hit_time = GameTime64;
		}

		if (input_demo_trace_collision_pose_active())
			input_demo_log_collision_player_robot_impact(
				input_demo_trace_collision_mode_name(),
				input_demo_trace_collision_frame_index(),
				playerobj,
				robot);

		input_demo_set_awareness_source("collide_player_robot", playerobj - Objects, robot - Objects);
		create_awareness_event(playerobj, PA_PLAYER_COLLISION);			// object robot can attract attention to player
		do_ai_robot_hit_attack(robot, playerobj, collision_point);
		do_ai_robot_hit(robot, PA_WEAPON_ROBOT_COLLISION);
	}
#ifdef NETWORK
	else
	{
		input_demo_debug_log_player_robot_contact_probe("robot_player_network_handoff", (void *)playerobj, (void *)robot, (void *)collision_point, 0);
		multi_robot_request_change(robot, playerobj->id);
		return; // only controlling player should make damage otherwise we might juggle robot back and forth, killing it instantly
	}
#endif

	if (check_collision_delayfunc_exec())
	{
		int	collision_seg = find_point_seg(collision_point, playerobj->segnum);;

		// added this if to remove the bump sound if it's the thief.
		// A "steal" sound was added and it was getting obscured by the bump. -AP 10/3/95
		//	Changed by MK to make this sound unless the robot stole.
		if ((!steal_attempt) && !Robot_info[robot->id].energy_drain)
			digi_link_sound_to_pos( SOUND_ROBOT_HIT_PLAYER, playerobj->segnum, 0, collision_point, 0, F1_0 );

		if (collision_seg != -1)
			object_create_explosion( collision_seg, collision_point, Weapon_info[0].impact_size, Weapon_info[0].wall_hit_vclip );
	}

	input_demo_debug_log_player_robot_contact_probe("robot_player_before_bump", (void *)playerobj, (void *)robot, (void *)collision_point, 0);
	bump_two_objects(robot, playerobj, 1);
	input_demo_debug_log_player_robot_contact_probe("robot_player_after_bump", (void *)playerobj, (void *)robot, (void *)collision_point, 0);
	return;
}

// Provide a way for network message to instantly destroy the control center
// without awarding points or anything.

//	if controlcen == NULL, that means don't do the explosion because the control center
//	was actually in another object.
void net_destroy_controlcen(object *controlcen)
{
	if (Control_center_destroyed != 1) {

		do_controlcen_destroyed_stuff(controlcen);

		if ((controlcen != NULL) && !(controlcen->flags&(OF_EXPLODING|OF_DESTROYED))) {
			digi_link_sound_to_pos( SOUND_CONTROL_CENTER_DESTROYED, controlcen->segnum, 0, &controlcen->pos, 0, F1_0 );
			explode_object(controlcen,0);
		}
	}

}

//	-----------------------------------------------------------------------------
void apply_damage_to_controlcen(object *controlcen, fix damage, short who)
{
	apply_damage_to_controlcen_from_projectile(controlcen, damage, who, NULL);
}

void apply_damage_to_controlcen_from_projectile(object *controlcen, fix damage, short who, const object *projectile)
{
	int	whotype;
	fix old_shields;

	//	Only allow a player to damage the control center.

	if ((who < 0) || (who > Highest_object_index))
		return;

	whotype = Objects[who].type;
	if (whotype != OBJ_PLAYER) {
		return;
	}

	#ifdef NETWORK
	if ((Game_mode & GM_MULTI) && !(Game_mode & GM_MULTI_COOP) && ((i2f(Players[Player_num].hours_level*3600)+Players[Player_num].time_level) < Netgame.control_invul_time))
	{
		if (Objects[who].id == Player_num) {
			int secs = f2i(Netgame.control_invul_time-(i2f(Players[Player_num].hours_level*3600)+Players[Player_num].time_level)) % 60;
			int mins = f2i(Netgame.control_invul_time-(i2f(Players[Player_num].hours_level*3600)+Players[Player_num].time_level)) / 60;
			HUD_init_message(HM_DEFAULT, "%s %d:%02d.", TXT_CNTRLCEN_INVUL, mins, secs);
		}
		return;
	}
	#endif

	if (Objects[who].id == Player_num) {
		Control_center_been_hit = 1;
		ai_do_cloak_stuff();
	}

	old_shields = controlcen->shields;
	if ( controlcen->shields >= 0 )
		controlcen->shields -= damage;

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	route_confirmation_note_reactor_damage(&Objects[who], controlcen, projectile, old_shields);
#endif
	if (Objects[who].id == Player_num)
		input_demo_log_reactor_hit(controlcen, damage, old_shields);

	if ( (controlcen->shields < 0) && !(controlcen->flags&(OF_EXPLODING|OF_DESTROYED)) ) {
		input_demo_log_reactor_destroyed(controlcen);

		do_controlcen_destroyed_stuff(controlcen);

		#ifdef NETWORK
		if (Game_mode & GM_MULTI) {
			if (who == Players[Player_num].objnum)
				add_points_to_score(CONTROL_CEN_SCORE);
			multi_send_destroy_controlcen((ushort)(controlcen-Objects), Objects[who].id );
		}
		#endif

		if (!(Game_mode & GM_MULTI))
			add_points_to_score(CONTROL_CEN_SCORE);

		digi_link_sound_to_pos( SOUND_CONTROL_CENTER_DESTROYED, controlcen->segnum, 0, &controlcen->pos, 0, F1_0 );

		explode_object(controlcen,0);
	}
}

void collide_player_and_controlcen( object * controlcen, object * playerobj, vms_vector *collision_point )
{
	if (object_is_observer(playerobj)) {
		return;
	}

	if (playerobj->id == Player_num) {
		Control_center_been_hit = 1;
		ai_do_cloak_stuff();				//	In case player cloaked, make control center know where he is.
	}

	if (check_collision_delayfunc_exec())
		digi_link_sound_to_pos( SOUND_ROBOT_HIT_PLAYER, playerobj->segnum, 0, collision_point, 0, F1_0 );

	bump_two_objects(controlcen, playerobj, 1);

	return;
}

void collide_player_and_marker( object * marker, object * playerobj, vms_vector *collision_point )
{
	if (playerobj->id==Player_num) {
		int drawn;

		if (Game_mode & GM_MULTI)
		{
			drawn = HUD_init_message(HM_DEFAULT|HM_MAYDUPL, "MARKER %s: %s",Players[marker->id/2].callsign,MarkerMessage[marker->id]);
		}
		else
		{
			if (MarkerMessage[marker->id][0])
				drawn = HUD_init_message(HM_DEFAULT|HM_MAYDUPL, "MARKER %d: %s", marker->id+1,MarkerMessage[marker->id]);
			else
				drawn = HUD_init_message(HM_DEFAULT|HM_MAYDUPL, "MARKER %d", marker->id+1);
	   }

		if (drawn)
			digi_play_sample( SOUND_MARKER_HIT, F1_0 );

		detect_escort_goal_accomplished(marker-Objects);
   }
}

//	If a persistent weapon and other object is not a weapon, weaken it, else kill it.
//	If both objects are weapons, weaken the weapon.
void maybe_kill_weapon(object *weapon, object *other_obj)
{
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active()) {
		xl_projectile_impact(weapon-Objects, other_obj-Objects);
		return;
	}
#endif
	if (is_proximity_bomb_or_smart_mine_or_placed_mine(weapon->id)) {
		weapon->flags |= OF_SHOULD_BE_DEAD;
		return;
	}

	//	Changed, 10/12/95, MK: Make weapon-weapon collisions always kill both weapons if not persistent.
	//	Reason: Otherwise you can't use proxbombs to detonate incoming homing missiles (or mega missiles).
	if (weapon->mtype.phys_info.flags & PF_PERSISTENT) {
		//	Weapons do a lot of damage to weapons, other objects do much less.
		if (!(weapon->mtype.phys_info.flags & PF_PERSISTENT)) {
			if (other_obj->type == OBJ_WEAPON)
				weapon->shields -= other_obj->shields/2;
			else
				weapon->shields -= other_obj->shields/4;

			if (weapon->shields <= 0) {
				weapon->shields = 0;
				weapon->flags |= OF_SHOULD_BE_DEAD;	// weapon->lifeleft = 1;
			}
		}
	} else
		weapon->flags |= OF_SHOULD_BE_DEAD;	// weapon->lifeleft = 1;

// -- 	if ((weapon->mtype.phys_info.flags & PF_PERSISTENT) || (other_obj->type == OBJ_WEAPON)) {
// -- 		//	Weapons do a lot of damage to weapons, other objects do much less.
// -- 		if (!(weapon->mtype.phys_info.flags & PF_PERSISTENT)) {
// -- 			if (other_obj->type == OBJ_WEAPON)
// -- 				weapon->shields -= other_obj->shields/2;
// -- 			else
// -- 				weapon->shields -= other_obj->shields/4;
// --
// -- 			if (weapon->shields <= 0) {
// -- 				weapon->shields = 0;
// -- 				weapon->flags |= OF_SHOULD_BE_DEAD;
// -- 			}
// -- 		}
// -- 	} else
// -- 		weapon->flags |= OF_SHOULD_BE_DEAD;
}

void collide_weapon_and_controlcen( object * weapon, object *controlcen, vms_vector *collision_point  )
{

	if (weapon->id == OMEGA_ID)
		if (!ok_to_do_omega_damage(weapon)) // see comment in laser.c
			return;

	if (weapon->ctype.laser_info.parent_type == OBJ_PLAYER) {
		fix	damage = weapon->shields;

		/*
		* Check if persistent weapon already hit this object. If yes, abort.
		* If no, add this object to hitobj_list and do it's damage.
		*/
		if ((weapon->mtype.phys_info.flags & PF_PERSISTENT)
#ifdef DXX_XL_RUNTIME
			&& !xl_level_extensions_active()
#endif
		)
		{
			damage = weapon->shields*2; // to not alter Gameplay too much, multiply damage by 2.
			if (!weapon->ctype.laser_info.hitobj_list[controlcen-Objects])
			{
				weapon->ctype.laser_info.hitobj_list[controlcen-Objects] = 1;
				weapon->ctype.laser_info.last_hitobj = controlcen-Objects;
			}
			else
			{
				return;
			}
		}

		if (
#ifdef DXX_XL_RUNTIME
		    (!(xl_level_extensions_active() && !(Game_mode & GM_MULTI) && !d1_in_d2_use_d1_gameplay()) ||
		     (weapon->ctype.laser_info.parent_num >= 0 && weapon->ctype.laser_info.parent_num <= Highest_object_index)) &&
#endif
		    Objects[weapon->ctype.laser_info.parent_num].id == Player_num)
			Control_center_been_hit = 1;

		if ( Weapon_info[weapon->id].damage_radius )
			explode_badass_weapon(weapon, d1_in_d2_badass_explosion_pos(weapon, collision_point));
		else
			object_create_explosion(controlcen->segnum, collision_point, d1_in_d2_reactor_impact_size(controlcen->size), VCLIP_SMALL_EXPLOSION);

		digi_link_sound_to_pos( SOUND_CONTROL_CENTER_HIT, controlcen->segnum, 0, collision_point, 0, F1_0 );

		damage = fixmul(damage, weapon->ctype.laser_info.multiplier);

		apply_damage_to_controlcen_from_projectile(controlcen, damage, weapon->ctype.laser_info.parent_num, weapon);

		maybe_kill_weapon(weapon,controlcen);
	} else {	//	If robot weapon hits control center, blow it up, make it go away, but do no damage to control center.
		object_create_explosion(controlcen->segnum, collision_point, d1_in_d2_reactor_impact_size(controlcen->size), VCLIP_SMALL_EXPLOSION);
		maybe_kill_weapon(weapon,controlcen);
	}

}

void collide_weapon_and_clutter( object * weapon, object *clutter, vms_vector *collision_point  )	{
	short exp_vclip = VCLIP_SMALL_EXPLOSION;

	if ( clutter->shields >= 0 )
		clutter->shields -= weapon->shields;

	digi_link_sound_to_pos( SOUND_LASER_HIT_CLUTTER, weapon->segnum, 0, collision_point, 0, F1_0 );

	object_create_explosion( clutter->segnum, collision_point, ((clutter->size/3)*3)/4, exp_vclip );

	if ( (clutter->shields < 0) && !(clutter->flags&(OF_EXPLODING|OF_DESTROYED)))
		explode_object(clutter,STANDARD_EXPL_DELAY);

	maybe_kill_weapon(weapon,clutter);
}

//--mk, 121094 -- extern void spin_robot(object *robot, vms_vector *collision_point);

extern object *explode_badass_object(object *objp, fix damage, fix distance, fix force);

int	Final_boss_is_dead = 0;
fix	Final_boss_countdown_time = 0;

//	------------------------------------------------------------------------------------------------------
void do_final_boss_frame(void)
{

	if (!Final_boss_is_dead)
		return;

	if (!Control_center_destroyed)
		return;

	if (Final_boss_countdown_time == 0)
		Final_boss_countdown_time = F1_0*2;

	Final_boss_countdown_time -= FrameTime;
	if (Final_boss_countdown_time > 0)
		return;
	if (route_confirmation_handle_final_boss_endlevel())
		return;

	start_endlevel_sequence();		//pretend we hit the exit trigger

}

//	------------------------------------------------------------------------------------------------------
//	This is all the ugly stuff we do when you kill the final boss so that you don't die or something
//	which would ruin the logic of the cut sequence.
void do_final_boss_hacks(void)
{
	if (Player_is_dead) {
		Int3();		//	Uh-oh, player is dead.  Try to rescue him.
		Player_is_dead = 0;
	}

	if (Players[Player_num].shields <= 0)
		Players[Player_num].shields = 1;

	//	If you're not invulnerable, get invulnerable!
	if (!(Players[Player_num].flags & PLAYER_FLAGS_INVULNERABLE)) {
		Players[Player_num].invulnerable_time = GameTime64;
		Players[Player_num].flags |= PLAYER_FLAGS_INVULNERABLE;
	}
	if (!(Game_mode & GM_MULTI))
		buddy_message("Nice job, %s!", Players[Player_num].callsign);

	Final_boss_is_dead = 1;
}

extern int multi_all_players_alive();
void multi_send_finish_game ();

//	------------------------------------------------------------------------------------------------------
//	Return 1 if robot died, else return 0
int apply_damage_to_robot(object *robot, fix damage, int killer_objnum)
{
	return apply_damage_to_robot_from_projectile(robot, damage, killer_objnum, NULL);
}

int apply_damage_to_robot_from_projectile(object *robot, fix damage, int killer_objnum, const object *projectile)
{
#ifdef NETWORK
   char isthief;
	char i,temp_stolen[MAX_STOLEN_ITEMS];
#endif
	const fix old_shields = robot->shields;

	if ( robot->flags&OF_EXPLODING) return 0;

	if (robot->shields < 0 ) return 0;	//robot already dead...

#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active()) {
		const int64_t created = xl_object_birth_time(robot - Objects);
		if (Robot_info[robot->id].strength <= 0 || GameTime64 < created ||
		    (uint64_t) GameTime64 - (uint64_t) created < F1_0)
			return 0;
		if (!(Game_mode & GM_MULTI) && !cheats.robotskillrobots &&
		    killer_objnum >= 0 && killer_objnum <= Highest_object_index &&
		    Objects[killer_objnum].type == OBJ_ROBOT &&
		    !Robot_info[Objects[killer_objnum].id].companion)
			return 0;
	}
#endif

	if (Robot_info[robot->id].boss_flag && !d1_in_d2_ai_note_boss_damage(robot)) {
#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active()) xl_boss_note_hit(robot - Objects);
		else
#endif
		Boss_hit_time = GameTime64;
	}

	//	Buddy invulnerable on level 24 so he can give you his important messages.  Bah.
	//	Also invulnerable if his cheat for firing weapons is in effect.
	//	android port: companion is invulnerable in all coop levels (can't respawn)
	if (Robot_info[robot->id].companion) {
#ifdef NETWORK
		if (Game_mode & GM_MULTI_COOP)
			return 0;
		if (PLAYING_BUILTIN_MISSION && Current_level_num == Last_level)
			return 0;
#endif
	}

//	if (robot->control_type == CT_REMOTE)
//		return 0; // Can't damange a robot controlled by another player

// -- MK, 10/21/95, unused! --	if (Robot_info[robot->id].boss_flag)
//		Boss_been_hit = 1;

	robot->shields -= damage;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	route_confirmation_note_robot_damage(robot, killer_objnum, projectile, old_shields);
#endif
	newdemo_dump_note_robot_damage(robot, old_shields, damage);
	input_demo_record_robot_damage_event(robot, damage, old_shields);
	input_demo_log_replay_robot_damage(robot, damage, old_shields);
	const int d1_boss_result = d1_in_d2_ai_finish_boss_damage(robot, killer_objnum);
	if (d1_boss_result >= 0)
		return d1_boss_result;
	//	Do unspeakable hacks to make sure player doesn't die after killing boss.  Or before, sort of.
	if (Robot_info[robot->id].boss_flag)
		if (PLAYING_BUILTIN_MISSION && Current_level_num == Last_level)
			if (robot->shields < 0)
			 {
#ifdef NETWORK
				if (Game_mode & GM_MULTI)
				  {
					 if (!multi_all_players_alive()) // everyones gotta be alive
					   robot->shields=1;
					 else
					  {
					    multi_send_finish_game();
					    do_final_boss_hacks();
					  }

					}
				else
#endif
				  {	// NOTE LINK TO ABOVE!!!
					if ((Players[Player_num].shields < 0) || Player_is_dead)
						robot->shields = 1;		//	Sorry, we can't allow you to kill the final boss after you've died.  Rough luck.
					else
						do_final_boss_hacks();
				  }
			  }

	if (robot->shields < 0) {
#ifdef DXX_XL_RUNTIME
		if (!xl_level_extensions_active() || (Game_mode & GM_MULTI) || killer_objnum >= 0)
#endif
		{
			Players[Player_num].num_kills_level++;
			Players[Player_num].num_kills_total++;
		}
#ifdef NETWORK
		if (Game_mode & GM_MULTI) {
		 if (Robot_info[robot->id].thief)
			isthief=1;
		 else
			isthief=0;

		 if (isthief)
			for (i=0;i<MAX_STOLEN_ITEMS;i++)
			 temp_stolen[(int)i]=Stolen_items[(int)i];

			if (multi_explode_robot_sub(robot-Objects, killer_objnum, Robot_info[robot->id].thief, 0))
			{
			 if (isthief)
   			for (i=0;i<MAX_STOLEN_ITEMS;i++)
				  Stolen_items[(int)i]=temp_stolen[(int)i];

				multi_send_robot_explode(robot-Objects, killer_objnum,Robot_info[robot->id].thief);

				if (multi_i_am_master() && Game_mode & GM_MULTI_ROBOTS) {
					kill_respawnable_robot(robot);
				}

	     	   if (isthief)
   				for (i=0;i<MAX_STOLEN_ITEMS;i++)
					  Stolen_items[(int)i]=255;

				return 1;
			}
			else
				return 0;
		}
#endif

		if (Robot_info[robot->id].boss_flag) {
			start_boss_death_sequence(robot);	//do_controlcen_destroyed_stuff(NULL);
		} else if (Robot_info[robot->id].death_roll) {
			start_robot_death_sequence(robot);	//do_controlcen_destroyed_stuff(NULL);
		} else {
			if (robot->id == SPECIAL_REACTOR_ROBOT)
				special_reactor_stuff();
			//if (Robot_info[robot->id].smart_blobs)
			//	create_smart_children(robot, Robot_info[robot->id].smart_blobs);
			//if (Robot_info[robot->id].badass)
			//	explode_badass_object(robot, F1_0*Robot_info[robot->id].badass, F1_0*40, F1_0*150);
			if (Robot_info[robot->id].kamikaze)
				explode_object(robot,1);		//	Kamikaze, explode right away, IN YOUR FACE!
			else
				explode_object(robot,STANDARD_EXPL_DELAY);
		}
		return 1;
	} else {
#ifdef DXX_XL_RUNTIME
		if (killer_objnum == Players[Player_num].objnum)
			xl_object_trigger_event(robot-Objects, 1);
#endif
		return 0;
	}
}

extern int boss_spew_robot(object *objp, vms_vector *pos);

//--ubyte	Boss_teleports[NUM_D2_BOSSES] = 				{1,1,1,1,1,1};		// Set byte if this boss can teleport
//--ubyte	Boss_cloaks[NUM_D2_BOSSES] = 					{1,1,1,1,1,1};		// Set byte if this boss can cloak
//--ubyte	Boss_spews_bots_energy[NUM_D2_BOSSES] = 	{1,1,0,0,1,1};		//	Set byte if boss spews bots when hit by energy weapon.
//--ubyte	Boss_spews_bots_matter[NUM_D2_BOSSES] = 	{0,0,1,0,1,1};		//	Set byte if boss spews bots when hit by matter weapon.
//--ubyte	Boss_invulnerable_energy[NUM_D2_BOSSES] = {0,0,1,1,0,0};		//	Set byte if boss is invulnerable to energy weapons.
//--ubyte	Boss_invulnerable_matter[NUM_D2_BOSSES] = {0,0,0,1,0,0};		//	Set byte if boss is invulnerable to matter weapons.
//--ubyte	Boss_invulnerable_spot[NUM_D2_BOSSES] = 	{0,0,0,0,1,1};		//	Set byte if boss is invulnerable in all but a certain spot.  (Dot product fvec|vec_to_collision < BOSS_INVULNERABLE_DOT)

//#define	BOSS_INVULNERABLE_DOT	0		//	If a boss is invulnerable over most of his body, fvec(dot)vec_to_collision must be less than this for damage to occur.
int	Boss_invulnerable_dot = 0;

int	Buddy_gave_hint_count = 5;
fix64	Last_time_buddy_gave_hint = 0;

//	------------------------------------------------------------------------------------------------------
//	Return true if damage done to boss, else return false.
#ifdef DXX_XL_RUNTIME
static double xl_boss_reflection_normalize(vms_vector *vector)
{
	const double x = vector->x, y = vector->y, z = vector->z;
	const double magnitude = floor(sqrt(x * x + y * y + z * z));
	if (magnitude) {
		vector->x = (fix) (x / magnitude * 65536.0);
		vector->y = (fix) (y / magnitude * 65536.0);
		vector->z = (fix) (z / magnitude * 65536.0);
	} else
		vm_vec_zero(vector);
	return magnitude;
}
#endif

int do_boss_weapon_collision(object *robot, object *weapon, vms_vector *collision_point)
{
	int	d2_boss_index;
	int	damage_flag;

	damage_flag = 1;

	d2_boss_index = Robot_info[robot->id].boss_flag;
#ifdef DXX_XL_RUNTIME
	d2_boss_index = xl_boss_effective_profile(d2_boss_index);
#endif
	d2_boss_index -= BOSS_D2;

	Assert((d2_boss_index >= 0) && (d2_boss_index < NUM_D2_BOSSES));

	//	See if should spew a bot.
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active()) xl_boss_weapon_spawn(robot - Objects, weapon - Objects, collision_point);
	else
#endif
	if (weapon->ctype.laser_info.parent_type == OBJ_PLAYER)
		if ((Weapon_info[weapon->id].matter && Boss_spews_bots_matter[d2_boss_index]) || (!Weapon_info[weapon->id].matter && Boss_spews_bots_energy[d2_boss_index])) {
			if (Boss_spew_more[d2_boss_index])
				// SIM RNG: this decides whether the boss spits an extra live robot
				if (d_rand() > 16384) {
					if (boss_spew_robot(robot, collision_point) != -1)
						Last_gate_time = GameTime64 - Gate_interval - 1;	//	Force allowing spew of another bot.
				}
			boss_spew_robot(robot, collision_point);
		}

	if (Boss_invulnerable_spot[d2_boss_index]) {
		fix dot;
		vms_vector tvec1;

		//	Boss only vulnerable in back.  See if hit there.
		vm_vec_sub(&tvec1, collision_point, &robot->pos);
#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active() && !(Game_mode & GM_MULTI) && !d1_in_d2_use_d1_gameplay()) {
			const double x = tvec1.x, y = tvec1.y, z = tvec1.z;
			const double magnitude = floor(sqrt(x * x + y * y + z * z));
			if (magnitude) {
				tvec1.x = (fix) ((double) tvec1.x / magnitude * 65536.0);
				tvec1.y = (fix) ((double) tvec1.y / magnitude * 65536.0);
				tvec1.z = (fix) ((double) tvec1.z / magnitude * 65536.0);
			} else
				vm_vec_zero(&tvec1);
			dot = (fix) (((double) tvec1.x * robot->orient.fvec.x +
			              (double) tvec1.y * robot->orient.fvec.y +
			              (double) tvec1.z * robot->orient.fvec.z) /
			             65536.0);
		} else
#endif
		{
			vm_vec_normalize_quick(&tvec1); //	Note, if BOSS_INVULNERABLE_DOT is close to F1_0 (in magnitude), then should probably use non-quick version.
			dot = vm_vec_dot(&tvec1, &robot->orient.fvec);
		}
		if (dot > Boss_invulnerable_dot) {
			int new_obj;
			int segnum;

			segnum = find_point_seg(collision_point, robot->segnum);
			digi_link_sound_to_pos( SOUND_WEAPON_HIT_DOOR, segnum, 0, collision_point, 0, F1_0);
			damage_flag = 0;

			if (Buddy_objnum != -1)
			{
				if (Last_time_buddy_gave_hint == 0)
					// FX RNG: buddy hint delay is message timing only
					Last_time_buddy_gave_hint = d_rand_fx()*32 + F1_0*16;

				if (Buddy_gave_hint_count) {
					if (Last_time_buddy_gave_hint + F1_0*20 < GameTime64) {
						int	sval;

						Buddy_gave_hint_count--;
						Last_time_buddy_gave_hint = GameTime64;
						// FX RNG: buddy hint text choice is UI only
						sval = (d_rand_fx()*4) >> 15;
						switch (sval) {
							case 0:	buddy_message("Hit him in the back!");	break;
							case 1:	buddy_message("He's invulnerable there!");	break;
							case 2:	buddy_message("Get behind him and fire!");	break;
							case 3:
							default:
										buddy_message("Hit the glowing spot!");	break;
						}
					}
				}
			}

			//	Cause weapon to bounce.
			//	Make a copy of this weapon, because the physics wants to destroy it.
			if (!Weapon_info[weapon->id].matter) {
				new_obj = obj_create(weapon->type, weapon->id, weapon->segnum, &weapon->pos,
					&weapon->orient, weapon->size, weapon->control_type, weapon->movement_type, weapon->render_type);

				if (new_obj != -1) {
					vms_vector	vec_to_point;
					vms_vector	weap_vec;
					fix			speed;

					if (weapon->render_type == RT_POLYOBJ) {
						fix model_radius;
						Objects[new_obj].rtype.pobj_info.model_num = Weapon_info[Objects[new_obj].id].model_num;
						model_radius = Polygon_models[Objects[new_obj].rtype.pobj_info.model_num].rad;
#ifdef DXX_XL_RUNTIME
						model_radius = xl_custom_model_radius(Objects[new_obj].rtype.pobj_info.model_num, model_radius);
#endif
						Objects[new_obj].size = fixdiv(model_radius,Weapon_info[Objects[new_obj].id].po_len_to_width_ratio);
					}

					Objects[new_obj].mtype.phys_info.mass = Weapon_info[weapon->id].mass;
					Objects[new_obj].mtype.phys_info.drag = Weapon_info[weapon->id].drag;
					vm_vec_zero(&Objects[new_obj].mtype.phys_info.thrust);

					vm_vec_sub(&vec_to_point, collision_point, &robot->pos);
#ifdef DXX_XL_RUNTIME
					if (xl_level_extensions_active() && !(Game_mode & GM_MULTI) && !d1_in_d2_use_d1_gameplay()) {
						xl_boss_reflection_normalize(&vec_to_point);
						weap_vec = weapon->mtype.phys_info.velocity;
						const double full_speed = xl_boss_reflection_normalize(&weap_vec);
						const fix scale = (fix) floor(full_speed / 4.0);
						// Products fit int64; division preserves source truncation for negative components
						vec_to_point.x = (fix) (((int64_t) vec_to_point.x - 2 * (int64_t) weap_vec.x) * scale / F1_0);
						vec_to_point.y = (fix) (((int64_t) vec_to_point.y - 2 * (int64_t) weap_vec.y) * scale / F1_0);
						vec_to_point.z = (fix) (((int64_t) vec_to_point.z - 2 * (int64_t) weap_vec.z) * scale / F1_0);
					} else
#endif
					{
						vm_vec_normalize_quick(&vec_to_point);
						weap_vec = weapon->mtype.phys_info.velocity;
						speed = vm_vec_normalize_quick(&weap_vec);
						vm_vec_scale_add2(&vec_to_point, &weap_vec, -F1_0 * 2);
						vm_vec_scale(&vec_to_point, speed / 4);
					}
					Objects[new_obj].mtype.phys_info.velocity = vec_to_point;
#ifdef DXX_PUMO_CONTACT_DEVELOPER_PROBE
					xl_weapon_lifecycle_emit(XL_WEAPON_REFLECTION, new_obj, weapon - Objects);
#endif
				}
			}
		}
	} else if ((Weapon_info[weapon->id].matter && Boss_invulnerable_matter[d2_boss_index]) || (!Weapon_info[weapon->id].matter && Boss_invulnerable_energy[d2_boss_index])) {
		int	segnum;

		segnum = find_point_seg(collision_point, robot->segnum);
		digi_link_sound_to_pos( SOUND_WEAPON_HIT_DOOR, segnum, 0, collision_point, 0, F1_0);
		damage_flag = 0;
	}

	return damage_flag;
}

//	------------------------------------------------------------------------------------------------------
static int ordinary_gauss_signed_random(void)
{
	const int draw = d_rand();
#ifdef DXX_XL_RUNTIME
	return xl_gauss_signed_draw(draw, xl_level_extensions_active() && !(Game_mode & GM_MULTI));
#else
	return draw - 16384;
#endif
}

void collide_robot_and_weapon( object * robot, object * weapon, vms_vector *collision_point )
{
	int	damage_flag=1;
	int	boss_invul_flag=0;

	input_demo_log_replay_collision_pair("collide_robot_weapon_entry", robot,
		weapon, collision_point);
	input_demo_debug_log_weapon_robot_path_probe("entry", (void *)weapon, (void *)robot, (void *)collision_point);
	input_demo_debug_log_weapon_robot_reason_probe("entry", (void *)weapon, (void *)robot, (void *)collision_point);
	if (weapon->id == OMEGA_ID)
		if (!ok_to_do_omega_damage(weapon)) // see comment in laser.c
		{
			input_demo_debug_log_weapon_robot_reason_probe("skip_omega_gate", (void *)weapon, (void *)robot, (void *)collision_point);
			return;
		}

	if (!d1_in_d2_ai_boss_weapon_hit(robot) && Robot_info[robot->id].boss_flag) {
#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active()) xl_boss_note_hit(robot - Objects);
		else
#endif
		Boss_hit_time = GameTime64;
		#ifdef DXX_XL_RUNTIME
		if (xl_boss_effective_profile(Robot_info[robot->id].boss_flag) >= BOSS_D2) {
#else
		if (Robot_info[robot->id].boss_flag >= BOSS_D2) {
#endif
			damage_flag = do_boss_weapon_collision(robot, weapon, collision_point);
			boss_invul_flag = !damage_flag;
		}
	}

#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active() && !(Game_mode & GM_MULTI) && !cheats.robotskillrobots &&
	    weapon->ctype.laser_info.parent_type == OBJ_ROBOT)
		return;
#endif

	//	Put in at request of Jasen (and Adam) because the Buddy-Bot gets in their way.
	//	MK has so much fun whacking his butt around the mine he never cared...
	if ((Robot_info[robot->id].companion) && ((weapon->ctype.laser_info.parent_type != OBJ_ROBOT) && !cheats.robotskillrobots)) {
		input_demo_debug_log_weapon_robot_path_probe("skip_companion", (void *)weapon, (void *)robot, (void *)collision_point);
		input_demo_debug_log_weapon_robot_reason_probe("skip_companion", (void *)weapon, (void *)robot, (void *)collision_point);
		return;
	}

	if (weapon->id == EARTHSHAKER_ID)
		smega_rock_stuff_at(&weapon->pos);

#if 1
	/*
	 * Check if persistent weapon already hit this object. If yes, abort.
	 * If no, add this object to hitobj_list and do it's damage.
	 */
	if (weapon->mtype.phys_info.flags & PF_PERSISTENT)
	{
		#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active()) {
			if (xl_projectile_add_hit(weapon-Objects, robot-Objects) < 0) return;
		} else
		#endif
		if (!weapon->ctype.laser_info.hitobj_list[robot-Objects])
		{
			weapon->ctype.laser_info.hitobj_list[robot-Objects] = 1;
			weapon->ctype.laser_info.last_hitobj = robot-Objects;
		}
		else
		{
			input_demo_debug_log_weapon_robot_path_probe("skip_persistent_repeat", (void *)weapon, (void *)robot, (void *)collision_point);
			input_demo_debug_log_weapon_robot_reason_probe("skip_persistent_repeat", (void *)weapon, (void *)robot, (void *)collision_point);
			return;
		}
	}
#else
	//	If a persistent weapon hit robot most recently, quick abort, else we cream the same robot many times,
	//	depending on frame rate.
	if (weapon->mtype.phys_info.flags & PF_PERSISTENT) {
		if (weapon->ctype.laser_info.last_hitobj == robot-Objects)
			return;
		else
			weapon->ctype.laser_info.last_hitobj = robot-Objects;
	}
#endif

	if (weapon->ctype.laser_info.parent_signature == robot->signature) {
		input_demo_debug_log_weapon_robot_path_probe("skip_parent_signature_robot", (void *)weapon, (void *)robot, (void *)collision_point);
		input_demo_debug_log_weapon_robot_reason_probe("skip_parent_signature_robot", (void *)weapon, (void *)robot, (void *)collision_point);
		return;
	}

	//	Changed, 10/04/95, put out blobs based on skill level and power of weapon doing damage.
	//	Also, only a weapon hit from a player weapon causes smart blobs.
	if ((weapon->ctype.laser_info.parent_type == OBJ_PLAYER) && (Robot_info[robot->id].energy_blobs)
#ifdef DXX_XL_RUNTIME
	    && !xl_static_robot(robot)
#endif
	)
		if ((robot->shields > 0) && Weapon_is_energy[weapon->id]) {
			fix	probval;
			int	num_blobs;

			probval = (Difficulty_level+2) * min(weapon->shields, robot->shields);
			probval = Robot_info[robot->id].energy_blobs * probval/(NDL*32);

			num_blobs = probval >> 16;
			// SIM RNG: this decides whether one more smart child actually spawns
			if (2*d_rand() < (probval & 0xffff))
				num_blobs++;

			if (num_blobs)
				create_smart_children(robot, num_blobs);
		}

	//	Note: If weapon hits an invulnerable boss, it will still do badass damage, including to the boss,
	//	unless this is trapped elsewhere.
	if ( Weapon_info[weapon->id].damage_radius )
	{
		object *badass_expl_obj = NULL;
		const int badass_vclip = Weapon_info[weapon->id].robot_hit_vclip;
		if (boss_invul_flag) {			//don't make badass sound
			weapon_info *wi = &Weapon_info[weapon->id];

			//this code copied from explode_badass_weapon()

			badass_expl_obj = object_create_badass_explosion( weapon, weapon->segnum, collision_point,
							wi->impact_size,
							wi->robot_hit_vclip,
							wi->strength[Difficulty_level],
							wi->damage_radius,wi->strength[Difficulty_level],
							weapon->ctype.laser_info.parent_num );

		}
		else		//normal badass explosion
			badass_expl_obj = explode_badass_weapon(weapon, d1_in_d2_badass_explosion_pos(weapon, collision_point));
		input_demo_log_weapon_robot_path_event("badass_explosion", weapon,
			robot, collision_point, damage_flag, boss_invul_flag,
			badass_vclip, badass_expl_obj);
	}

	if ( ((weapon->ctype.laser_info.parent_type==OBJ_PLAYER) || cheats.robotskillrobots) && !(robot->flags & OF_EXPLODING) )	{
		object *expl_obj=NULL;
		int impact_vclip = -1;
		int boss_objnum = boss_hud_note_weapon_collision(robot, weapon);

#ifdef NETWORK
		if (boss_objnum >= 0 && (Game_mode & GM_MULTI_COOP) &&
		    weapon->ctype.laser_info.parent_num == Players[Player_num].objnum)
			multi_send_boss_actions(boss_objnum, BOSS_ACTION_HUD_SHOT, 0, 0);
#endif

		input_demo_debug_log_weapon_robot_path_probe("accept", (void *)weapon, (void *)robot, (void *)collision_point);
input_demo_debug_log_weapon_robot_reason_probe("accept", (void *)weapon, (void *)robot, (void *)collision_point);
			input_demo_debug_log_weapon_robot_accept_seq((void *)weapon, (void *)robot);
		input_demo_log_weapon_robot_path_event("accept_pre", weapon, robot,
			collision_point, damage_flag, boss_invul_flag, -1, NULL);

		if (weapon->ctype.laser_info.parent_num == Players[Player_num].objnum) {
			input_demo_record_robot_impact_event(weapon, robot);
			if (input_demo_trace_collision_pose_active())
				input_demo_log_collision_weapon_robot_impact(
					input_demo_trace_collision_mode_name(),
					input_demo_trace_collision_frame_index(),
					weapon,
					robot);
			input_demo_set_awareness_source("collide_weapon_robot", weapon - Objects, robot - Objects);
			create_awareness_event(weapon, PA_WEAPON_ROBOT_COLLISION);			// object "weapon" can attract attention to player
			do_ai_robot_hit(robot, PA_WEAPON_ROBOT_COLLISION);
		}
#ifdef NETWORK
	       	else
			multi_robot_request_change(robot, Objects[weapon->ctype.laser_info.parent_num].id);
#endif

		if ( Robot_info[robot->id].exp1_vclip_num > -1 ) {
			impact_vclip = Robot_info[robot->id].exp1_vclip_num;
			expl_obj = object_create_explosion( weapon->segnum, collision_point, (robot->size/2*3)/4, Robot_info[robot->id].exp1_vclip_num );
		}
		else if ( Weapon_info[weapon->id].robot_hit_vclip > -1 ) {
			impact_vclip = Weapon_info[weapon->id].robot_hit_vclip;
			expl_obj = object_create_explosion( weapon->segnum, collision_point, Weapon_info[weapon->id].impact_size, Weapon_info[weapon->id].robot_hit_vclip );
		}
		input_demo_log_weapon_robot_path_event("accept_explosion", weapon,
			robot, collision_point, damage_flag, boss_invul_flag,
			impact_vclip, expl_obj);

		if (expl_obj)
			obj_attach(robot,expl_obj);

		if ( damage_flag && (Robot_info[robot->id].exp1_sound_num > -1 ))
			digi_link_sound_to_pos( Robot_info[robot->id].exp1_sound_num, robot->segnum, 0, collision_point, 0, F1_0 );

		if (!(weapon->flags & OF_HARMLESS)) {
			fix	damage = weapon->shields;
			fix robot_old_shields = robot->shields;
			int robot_died;
#ifdef DXX_PUMO_CONTACT_DEVELOPER_PROBE
			xl_robot_weapon_damage_sample damage_sample;
			const int observe_damage = xl_robot_weapon_damage_observer != NULL;
			if (observe_damage) {
				memset(&damage_sample, 0, sizeof(damage_sample));
				const int parent = weapon->ctype.laser_info.parent_num;
				damage_sample.level = Current_level_num;
				damage_sample.game_time_raw = GameTime64;
				damage_sample.weapon = weapon - Objects;
				damage_sample.weapon_signature = weapon->signature;
				damage_sample.weapon_id = weapon->id;
				damage_sample.parent_type = weapon->ctype.laser_info.parent_type;
				damage_sample.parent_object = parent;
				damage_sample.parent_signature = weapon->ctype.laser_info.parent_signature;
				damage_sample.parent_actual_type = -1;
				damage_sample.parent_actual_signature = -1;
				if (parent >= 0 && parent <= Highest_object_index) {
					damage_sample.parent_actual_type = Objects[parent].type;
					damage_sample.parent_actual_signature = Objects[parent].signature;
				}
				damage_sample.target = robot - Objects;
				damage_sample.target_signature = robot->signature;
				damage_sample.target_id = robot->id;
				damage_sample.before_raw = robot_old_shields;
			}
#endif

			if (damage_flag)
				damage = fixmul(damage, weapon->ctype.laser_info.multiplier);
			else
				damage = 0;

			//	Cut Gauss damage on bosses because it just breaks the game.  Bosses are so easy to
			//	hit, and missing a robot is what prevents the Gauss from being game-breaking.
			if (weapon->id == GAUSS_ID)
				if (Robot_info[robot->id].boss_flag)
					damage = damage * (2*NDL-Difficulty_level)/(2*NDL);

#ifdef DXX_PUMO_CONTACT_DEVELOPER_PROBE
			if (observe_damage) damage_sample.requested_raw = damage;
#endif

			if (weapon->ctype.laser_info.parent_num == Players[Player_num].objnum)
				input_demo_debug_log_weapon_robot_collision_pose("weapon_robot pre_damage", (void *)weapon, (void *)robot, (void *)collision_point, (int)damage, (int)robot_old_shields);

			robot_died = apply_damage_to_robot_from_projectile(robot, damage, weapon->ctype.laser_info.parent_num, weapon);
#ifdef DXX_PUMO_CONTACT_DEVELOPER_PROBE
			if (observe_damage) {
				const int parent = damage_sample.parent_object;
				const int weapon_slot = damage_sample.weapon;
				const int target = damage_sample.target;
				// Slots remain allocated, but the original robot may have been retired/reused.
				damage_sample.parent_valid = parent >= 0 && parent <= Highest_object_index &&
					Objects[parent].type == damage_sample.parent_actual_type &&
					Objects[parent].signature == damage_sample.parent_actual_signature;
				damage_sample.weapon_valid = weapon_slot >= 0 && weapon_slot <= Highest_object_index &&
					Objects[weapon_slot].type == OBJ_WEAPON && Objects[weapon_slot].id == damage_sample.weapon_id &&
					Objects[weapon_slot].signature == damage_sample.weapon_signature;
				damage_sample.target_valid = target >= 0 && target <= Highest_object_index &&
					Objects[target].type == OBJ_ROBOT && Objects[target].id == damage_sample.target_id &&
					Objects[target].signature == damage_sample.target_signature;
				if (damage_sample.target_valid) {
					damage_sample.after_raw = Objects[target].shields;
					damage_sample.accepted_delta_raw = (long long)damage_sample.before_raw - (long long)damage_sample.after_raw;
				}
				xl_robot_weapon_damage_observer(&damage_sample);
			}
#endif
			input_demo_log_replay_weapon_robot_resolution("collide_robot_weapon_resolve",
				weapon, robot, collision_point, damage, robot_old_shields,
				robot_died);
			if (weapon->ctype.laser_info.parent_num == Players[Player_num].objnum)
				input_demo_debug_log_weapon_robot_collision_pose("weapon_robot post_damage", (void *)weapon, (void *)robot, (void *)collision_point, (int)damage, (int)robot_old_shields);

			if (!robot_died)
				bump_two_objects(robot, weapon, 0);		//only bump if not dead. no damage from bump
			else if (weapon->ctype.laser_info.parent_signature == ConsoleObject->signature) {
				add_points_to_score(Robot_info[robot->id].score_value);
				// android port: coop QoL -- track local player robot kill
				coop_record_robot_kill(Player_num, Robot_info[robot->id].score_value);
				detect_escort_goal_accomplished(robot-Objects);
			}
			input_demo_trace_robot_damage(robot, weapon, robot_old_shields, damage, robot_died);
		}


		//	If Gauss Cannon, spin robot.
		if ((robot != NULL) && (!Robot_info[robot->id].companion) && (!Robot_info[robot->id].boss_flag) && (weapon->id == GAUSS_ID)
#ifdef DXX_XL_RUNTIME
		    && !xl_static_robot_gauss(robot)
#endif
		) {
			ai_static	*aip = &robot->ctype.ai_info;

			if (aip->SKIP_AI_COUNT * FrameTime < F1_0) {
				aip->SKIP_AI_COUNT++;
				// SIM RNG: these rolls directly torque live robot physics
				robot->mtype.phys_info.rotthrust.x = fixmul(ordinary_gauss_signed_random(), FrameTime * aip->SKIP_AI_COUNT);
				robot->mtype.phys_info.rotthrust.y = fixmul(ordinary_gauss_signed_random(), FrameTime * aip->SKIP_AI_COUNT);
				robot->mtype.phys_info.rotthrust.z = fixmul(ordinary_gauss_signed_random(), FrameTime * aip->SKIP_AI_COUNT);
				robot->mtype.phys_info.flags |= PF_USES_THRUST;

			}
		}

	}
	else if ((weapon->ctype.laser_info.parent_type == OBJ_PLAYER) && (robot->flags & OF_EXPLODING))
	{
		input_demo_debug_log_weapon_robot_path_probe("skip_robot_exploding", (void *)weapon, (void *)robot, (void *)collision_point);
		input_demo_debug_log_weapon_robot_reason_probe("skip_robot_exploding", (void *)weapon, (void *)robot, (void *)collision_point);
		input_demo_log_weapon_robot_path_event("skip_robot_exploding",
			weapon, robot, collision_point, damage_flag, boss_invul_flag,
			-1, NULL);
	}
	else
	{
		input_demo_debug_log_weapon_robot_reason_probe("skip_accept_gate", (void *)weapon, (void *)robot, (void *)collision_point);
		input_demo_log_weapon_robot_path_event("skip_accept_gate", weapon,
			robot, collision_point, damage_flag, boss_invul_flag, -1,
			NULL);
	}

	maybe_kill_weapon(weapon,robot);

	return;
}

//##void collide_robot_and_camera( object * robot, object * camera, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_robot_and_powerup( object * robot, object * powerup, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_robot_and_debris( object * robot, object * debris, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_hostage_and_hostage( object * hostage1, object * hostage2, vms_vector *collision_point ) {
//##	return;
//##}

void collide_hostage_and_player( object * hostage, object * player, vms_vector *collision_point ) {
	if (object_is_observer(player)) {
		return;
	}

	// Give player points, etc.
	if ( player == ConsoleObject )	{
		detect_escort_goal_accomplished(hostage-Objects);
		add_points_to_score(HOSTAGE_SCORE);

		// Do effect
		hostage_rescue(hostage->id);

		// Remove the hostage object.
		hostage->flags |= OF_SHOULD_BE_DEAD;

		#ifdef NETWORK
		if (Game_mode & GM_MULTI)
		{
			multi_send_remobj(hostage-Objects);
#ifdef __ANDROID__
			multi_send_ship_status();
#endif
		}
		#endif
	}
	return;
}

//--unused-- void collide_hostage_and_weapon( object * hostage, object * weapon, vms_vector *collision_point )
//--unused-- {
//--unused-- 	//	Cannot kill hostages, as per Matt's edict!
//--unused-- 	//	(A fine edict, but in contradiction to the milestone: "Robots attack hostages.")
//--unused-- 	hostage->shields -= weapon->shields/2;
//--unused--
//--unused-- 	create_awareness_event(weapon, PA_WEAPON_ROBOT_COLLISION);			// object "weapon" can attract attention to player
//--unused--
//--unused-- 	//PLAY_SOUND_3D( SOUND_HOSTAGE_KILLED, collision_point, hostage->segnum );
//--unused-- 	digi_link_sound_to_pos( SOUND_HOSTAGE_KILLED, hostage->segnum , 0, collision_point, 0, F1_0 );
//--unused--
//--unused--
//--unused-- 	if (hostage->shields <= 0) {
//--unused-- 		explode_object(hostage,0);
//--unused-- 		hostage->flags |= OF_SHOULD_BE_DEAD;
//--unused-- 	}
//--unused--
//--unused-- 	if ( Weapon_info[weapon->id].damage_radius )
//--unused-- 		explode_badass_weapon(weapon);
//--unused--
//--unused-- 	maybe_kill_weapon(weapon,hostage);
//--unused--
//--unused-- }

//##void collide_hostage_and_camera( object * hostage, object * camera, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_hostage_and_powerup( object * hostage, object * powerup, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_hostage_and_debris( object * hostage, object * debris, vms_vector *collision_point ) {
//##	return;
//##}

void collide_player_and_player( object * player1, object * player2, vms_vector *collision_point )
{
#ifdef DXX_XL_RUNTIME
	if (xl_preview_no_damage_segment(player1->segnum)) return;
#endif
	if ((player1->id == Player_num || player2->id == Player_num) && is_observer()) {
		return;
	}

	static fix64 last_player_bump[MAX_PLAYERS] = { 0, 0, 0, 0, 0, 0, 0, 0 };
	int damage_flag = 1, otherpl = -1;

	if (check_collision_delayfunc_exec())
		digi_link_sound_to_pos( SOUND_ROBOT_HIT_PLAYER, player1->segnum, 0, collision_point, 0, F1_0 );

	// Multi is special - as always. Clients do the bump damage locally but the remote players do their collision result (change velocity) on their own. So after our initial collision, ignore further collision damage till remote players (hopefully) react.
	if (Game_mode & GM_MULTI)
	{
		damage_flag = 0;
		if (!(player1->id == Player_num || player2->id == Player_num))
			return;
		if (player1->id >= MAX_PLAYERS || player2->id >= MAX_PLAYERS)
			return;
		otherpl = (player1->id==Player_num)?player2->id:player1->id;
		if (last_player_bump[otherpl] + (F1_0/Netgame.PacketsPerSec) < GameTime64 || last_player_bump[otherpl] > GameTime64)
		{
			last_player_bump[otherpl] = GameTime64;
			damage_flag = 1;
		}
	}

	bump_two_objects(player1, player2, damage_flag);
	return;
}

int maybe_drop_primary_weapon_egg(object *playerobj, int weapon_index)
{
	int weapon_flag = HAS_FLAG(weapon_index);
	int powerup_num;

	powerup_num = Primary_weapon_to_powerup[weapon_index];

	if (Players[playerobj->id].primary_weapon_flags & weapon_flag)
		return call_object_create_egg(playerobj, 1, OBJ_POWERUP, powerup_num);
	else
		return -1;
}

void maybe_drop_secondary_weapon_egg(object *playerobj, int weapon_index, int count)
{
	int weapon_flag = HAS_FLAG(weapon_index);
	int powerup_num;

	powerup_num = Secondary_weapon_to_powerup[weapon_index];

	if (Players[playerobj->id].secondary_weapon_flags & weapon_flag) {
		int	i, max_count;

		if(weapon_index == PROXIMITY_INDEX) {
			max_count = min(count, 3);
		} else {
			max_count = count; // Drop 5 smarts/megas! 
		}
		for (i=0; i<max_count; i++)
			call_object_create_egg(playerobj, 1, OBJ_POWERUP, powerup_num);
	}
}

void drop_missile_1_or_4(object *playerobj,int missile_index, ubyte force)
{
	int num_missiles,powerup_id;

	num_missiles = Players[playerobj->id].secondary_ammo[missile_index];
	powerup_id = Secondary_weapon_to_powerup[missile_index];

	if(! force) {
		if(missile_index == CONCUSSION_INDEX && Game_mode & GM_MULTI && Netgame.RespawnConcs) {
			num_missiles = RespawningConcussions[playerobj->id];
		} 
	}
	
	//	if (num_missiles > 10)
	//		num_missiles = 10;	

	call_object_create_egg(playerobj, num_missiles/4, OBJ_POWERUP, powerup_id+1);
	call_object_create_egg(playerobj, num_missiles%4, OBJ_POWERUP, powerup_id);
}

// -- int	Items_destroyed = 0;


void drop_player_eggs_remote(object *playerobj, ubyte remote);
void drop_player_eggs(object *playerobj) {
	drop_player_eggs_remote(playerobj, 0); 
}

static void drop_player_death_mines(object *playerobj, int weapon_id, int mine_count, int use_fallback)
{
	while (mine_count-- > 0) {
		int newseg;
		vms_vector randvec, tvec;

		make_random_vector(&randvec);
		vm_vec_add(&tvec, &playerobj->pos, &randvec);
		newseg = find_point_seg(&tvec, playerobj->segnum);
		if ((newseg == -1) && use_fallback) {
			tvec = playerobj->pos;
			newseg = playerobj->segnum;
		}
		if (newseg != -1)
			{
#ifdef __ANDROID__
			int created = Laser_create_new(&randvec, &tvec, newseg, playerobj - Objects, weapon_id, 0);
			coop_recovery_consume_mine(playerobj->id, weapon_id == SUPERPROX_ID ? SMART_MINE_INDEX : PROXIMITY_INDEX, created);
#else
			Laser_create_new(&randvec, &tvec, newseg, playerobj - Objects, weapon_id, 0);
#endif
		}
	}
}

void drop_player_eggs_remote(object *playerobj, ubyte remote)
{
	if ((playerobj->type == OBJ_PLAYER) || (playerobj->type == OBJ_GHOST)) {
		int	rthresh;
		int	pnum = playerobj->id;
		int	objnum;
		int	vulcan_ammo=0;

#ifdef __ANDROID__
		coop_recovery_begin_drop(pnum);
#endif

		// -- Items_destroyed = 0;

		// Seed the random number generator so in net play the eggs will always
		// drop the same way
		#ifdef NETWORK
		if (Game_mode & GM_MULTI)
		{
			Net_create_loc = 0;
			d_srand(5483L);
		}
		#endif

		//	If the player had smart mines, maybe arm one of them.
		rthresh = 30000;
		// SIM RNG: this decides whether a real armed smart mine spawns on death
		if ((Game_mode & GM_MULTI) && Netgame.FullDeathSpew)
			drop_player_death_mines(playerobj, SUPERPROX_ID, Players[playerobj->id].secondary_ammo[SMART_MINE_INDEX] % 4, 1);
		else
			while ((Players[playerobj->id].secondary_ammo[SMART_MINE_INDEX]%4==1) && (d_rand() < rthresh)) {
				drop_player_death_mines(playerobj, SUPERPROX_ID, 1, 0);
				rthresh /= 2;
			}

		//	If the player had proximity bombs, maybe arm one of them.

		if ((Game_mode & GM_MULTI) && !(Game_mode & GM_HOARD))
		{
			rthresh = 30000;
			if (Netgame.FullDeathSpew)
				drop_player_death_mines(playerobj, PROXIMITY_ID, Players[playerobj->id].secondary_ammo[PROXIMITY_INDEX] % 4, 1);
			else
				while ((Players[playerobj->id].secondary_ammo[PROXIMITY_INDEX]%4==1) && (d_rand() < rthresh)) {
					drop_player_death_mines(playerobj, PROXIMITY_ID, 1, 0);
					rthresh /= 2;
				}
		}

		//	If the player dies and he has powerful lasers, create the powerups here.

		if (Players[pnum].laser_level > MAX_LASER_LEVEL)
			call_object_create_egg(playerobj, Players[pnum].laser_level-MAX_LASER_LEVEL, OBJ_POWERUP, POW_SUPER_LASER);
		else if (Players[pnum].laser_level >= 1)
			call_object_create_egg(playerobj, Players[pnum].laser_level, OBJ_POWERUP, POW_LASER);	// Note: laser_level = 0 for laser level 1.

		//	Drop quad laser if appropos
		if (Players[pnum].flags & PLAYER_FLAGS_QUAD_LASERS)
			call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_QUAD_FIRE);

		if (Players[pnum].flags & PLAYER_FLAGS_CLOAKED)
			call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_CLOAK);

		if (Players[pnum].flags & PLAYER_FLAGS_MAP_ALL)
			call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_FULL_MAP);

		if (Players[pnum].flags & PLAYER_FLAGS_AFTERBURNER) {
#ifdef NETWORK
			if(Game_mode & GM_MULTI && Netgame.BornWithBurner) {
				// Drop nothing
			} else 
#endif			
				call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_AFTERBURNER);
		}

		if (Players[pnum].flags & PLAYER_FLAGS_AMMO_RACK)
			call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_AMMO_RACK);

		if (Players[pnum].flags & PLAYER_FLAGS_CONVERTER)
			call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_CONVERTER);

#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active() && !(Game_mode & GM_MULTI)) {
			if (Players[pnum].flags & XL_PLAYER_FLAGS_SLOW_MOTION)
				call_object_create_egg(playerobj, 1, OBJ_POWERUP, 48);
			if (Players[pnum].flags & XL_PLAYER_FLAGS_BULLET_TIME)
				call_object_create_egg(playerobj, 1, OBJ_POWERUP, 49);
		}
#endif

		if (Players[pnum].flags & PLAYER_FLAGS_HEADLIGHT)
			call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_HEADLIGHT);

		// drop the other enemies flag if you have it

#ifdef NETWORK
		if ((Game_mode & GM_CAPTURE) && (Players[pnum].flags & PLAYER_FLAGS_FLAG))
		{
		 if ((get_team (pnum)==TEAM_RED))
			call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_FLAG_BLUE);
		 else
			call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_FLAG_RED);
		}


		if (Game_mode & GM_HOARD)
		{
			// Drop hoard orbs

			int max_count,i;

			max_count = min(Players[pnum].secondary_ammo[PROXIMITY_INDEX], 12);
			for (i=0; i<max_count; i++)
				call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_HOARD_ORB);
		}
#endif

		


		//Drop the vulcan, gauss, and ammo
		vulcan_ammo = Players[pnum].primary_ammo[VULCAN_INDEX];
		int min_vulcan_ammo = VULCAN_WEAPON_AMMO_AMOUNT;
		if ( (Game_mode & GM_MULTI) &&
			 (!(Game_mode & GM_MULTI_COOP)) &&
			 Netgame.LowVulcan )
		{
			min_vulcan_ammo = VULCAN_WEAPON_AMMO_AMOUNT /2;
		}
		if (vulcan_ammo < min_vulcan_ammo) {
			vulcan_ammo = min_vulcan_ammo; 
		}
		if( (Game_mode & GM_MULTI) && ! (Game_mode & GM_MULTI_COOP)) {
			if( (Netgame.GaussAmmoStyle == GAUSS_STYLE_STEADY_RECHARGING) ||
			    (Netgame.GaussAmmoStyle == GAUSS_STYLE_STEADY_RESPAWNING) )
			{
				vulcan_ammo = min_vulcan_ammo;
			}
		}
		if ((Players[pnum].primary_weapon_flags & HAS_FLAG(VULCAN_INDEX)) && (Players[pnum].primary_weapon_flags & HAS_FLAG(GAUSS_INDEX)))
			vulcan_ammo /= 2;		//if both vulcan & gauss, each gets half
		objnum = maybe_drop_primary_weapon_egg(playerobj, VULCAN_INDEX);
		if (objnum!=-1)
			Objects[objnum].ctype.powerup_info.count = vulcan_ammo;
		objnum = maybe_drop_primary_weapon_egg(playerobj, GAUSS_INDEX);
		if (objnum!=-1)
			Objects[objnum].ctype.powerup_info.count = vulcan_ammo;


		//	Drop the rest of the primary weapons
		maybe_drop_primary_weapon_egg(playerobj, SPREADFIRE_INDEX);
		maybe_drop_primary_weapon_egg(playerobj, PLASMA_INDEX);
		maybe_drop_primary_weapon_egg(playerobj, FUSION_INDEX);

		maybe_drop_primary_weapon_egg(playerobj, HELIX_INDEX);
		maybe_drop_primary_weapon_egg(playerobj, PHOENIX_INDEX);

		objnum = maybe_drop_primary_weapon_egg(playerobj, OMEGA_INDEX);
		if (objnum!=-1)
			Objects[objnum].ctype.powerup_info.count = (playerobj->id==Player_num)?Omega_charge:MAX_OMEGA_CHARGE;

		//	Drop the secondary weapons
		//	Note, proximity weapon only comes in packets of 4.  So drop n/2, but a max of 3 (handled inside maybe_drop..)  Make sense?

		if (!(Game_mode & GM_HOARD))
			maybe_drop_secondary_weapon_egg(playerobj, PROXIMITY_INDEX, (Players[playerobj->id].secondary_ammo[PROXIMITY_INDEX])/4);

		maybe_drop_secondary_weapon_egg(playerobj, SMART_INDEX, Players[playerobj->id].secondary_ammo[SMART_INDEX]);
		maybe_drop_secondary_weapon_egg(playerobj, MEGA_INDEX, Players[playerobj->id].secondary_ammo[MEGA_INDEX]);

		maybe_drop_secondary_weapon_egg(playerobj, SMART_MINE_INDEX,(Players[playerobj->id].secondary_ammo[SMART_MINE_INDEX])/4);
		maybe_drop_secondary_weapon_egg(playerobj, SMISSILE5_INDEX, Players[playerobj->id].secondary_ammo[SMISSILE5_INDEX]);

		//	Drop the player's missiles in packs of 1 and/or 4
		drop_missile_1_or_4(playerobj,HOMING_INDEX, remote);
		drop_missile_1_or_4(playerobj,GUIDED_INDEX, remote);
		drop_missile_1_or_4(playerobj,CONCUSSION_INDEX, remote);
		drop_missile_1_or_4(playerobj,SMISSILE1_INDEX, remote);
		drop_missile_1_or_4(playerobj,SMISSILE4_INDEX, remote);

		// If multi
		// 		If steady -- just drop the boxes
		//      If duplicating -- drop ammo even if gauss on board
		//      If depleting   -- drop ammo unless gauss or vulcan
		// coop or sp -- drop ammo unless gauss or vulcan

		if( (! (Game_mode & GM_MULTI))  ||
			  (  Game_mode & GM_MULTI_COOP)   || 
			  ( Netgame.GaussAmmoStyle == GAUSS_STYLE_DEPLETING)) {

			if (! (
				  (Players[playerobj->id].primary_weapon_flags & HAS_FLAG(VULCAN_INDEX)) ||
				  (Players[playerobj->id].primary_weapon_flags & HAS_FLAG(GAUSS_INDEX))
			   ) ) {
				int	amount = Players[playerobj->id].primary_ammo[VULCAN_INDEX];
				if (amount > 200) {
					amount = 200;
				}
				while (amount > 0) {
					call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_VULCAN_AMMO);
					amount -= VULCAN_AMMO_AMOUNT;
				}
			}
		} else if (Netgame.GaussAmmoStyle == GAUSS_STYLE_DUPLICATING) {
			if (! (Players[playerobj->id].primary_weapon_flags & HAS_FLAG(VULCAN_INDEX)) ) {
				int	amount = Players[playerobj->id].primary_ammo[VULCAN_INDEX];
				if (amount > 200) {
					amount = 200;
				}
				while (amount > 0) {
					call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_VULCAN_AMMO);
					amount -= VULCAN_AMMO_AMOUNT;
				}
			}			
		} else if ( (Netgame.GaussAmmoStyle == GAUSS_STYLE_STEADY_RECHARGING) ||
			        (Netgame.GaussAmmoStyle == GAUSS_STYLE_STEADY_RESPAWNING) )
		{
			int boxes = VulcanAmmoBoxesOnBoard[playerobj->id];
			while (boxes > 0) {
				call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_VULCAN_AMMO);
				boxes -= 1;
			}
		}


		//	Always drop a shield and energy powerup.
		if (Game_mode & GM_MULTI) {
			call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_SHIELD_BOOST);
			call_object_create_egg(playerobj, 1, OBJ_POWERUP, POW_ENERGY);
		}

//--		//	Drop all the keys.
//--		if (Players[Player_num].flags & PLAYER_FLAGS_BLUE_KEY) {
//--			playerobj->contains_count = 1;
//--			playerobj->contains_type = OBJ_POWERUP;
//--			playerobj->contains_id = POW_KEY_BLUE;
//--			object_create_egg(playerobj);
//--		}
//--		if (Players[Player_num].flags & PLAYER_FLAGS_RED_KEY) {
//--			playerobj->contains_count = 1;
//--			playerobj->contains_type = OBJ_POWERUP;
//--			playerobj->contains_id = POW_KEY_RED;
//--			object_create_egg(playerobj);
//--		}
//--		if (Players[Player_num].flags & PLAYER_FLAGS_GOLD_KEY) {
//--			playerobj->contains_count = 1;
//--			playerobj->contains_type = OBJ_POWERUP;
//--			playerobj->contains_id = POW_KEY_GOLD;
//--			object_create_egg(playerobj);
//--		}

// -- 		if (Items_destroyed) {
// -- 			if (Items_destroyed == 1)
// -- 				HUD_init_message(HM_DEFAULT, "%i item was destroyed.", Items_destroyed);
// -- 			else
// -- 				HUD_init_message(HM_DEFAULT, "%i items were destroyed.", Items_destroyed);
// -- 			Items_destroyed = 0;
// -- 		}
	}

}

// -- removed, 09/06/95, MK -- void destroy_primary_weapon(int weapon_index)
// -- removed, 09/06/95, MK -- {
// -- removed, 09/06/95, MK -- 	if (weapon_index == MAX_PRIMARY_WEAPONS) {
// -- removed, 09/06/95, MK -- 		HUD_init_message(HM_DEFAULT, "Quad lasers destroyed!");
// -- removed, 09/06/95, MK -- 		Players[Player_num].flags &= ~PLAYER_FLAGS_QUAD_LASERS;
// -- removed, 09/06/95, MK -- 		update_laser_weapon_info();
// -- removed, 09/06/95, MK -- 	} else if (weapon_index == 0) {
// -- removed, 09/06/95, MK -- 		Assert(Players[Player_num].laser_level > 0);
// -- removed, 09/06/95, MK -- 		HUD_init_message(HM_DEFAULT, "%s degraded!", Text_string[104+weapon_index]);		//	Danger! Danger! Use of literal!  Danger!
// -- removed, 09/06/95, MK -- 		Players[Player_num].laser_level--;
// -- removed, 09/06/95, MK -- 		update_laser_weapon_info();
// -- removed, 09/06/95, MK -- 	} else {
// -- removed, 09/06/95, MK -- 		HUD_init_message(HM_DEFAULT, "%s destroyed!", Text_string[104+weapon_index]);		//	Danger! Danger! Use of literal!  Danger!
// -- removed, 09/06/95, MK -- 		Players[Player_num].primary_weapon_flags &= ~(1 << weapon_index);
// -- removed, 09/06/95, MK -- 		auto_select_weapon(0);
// -- removed, 09/06/95, MK -- 	}
// -- removed, 09/06/95, MK --
// -- removed, 09/06/95, MK -- }
// -- removed, 09/06/95, MK --
// -- removed, 09/06/95, MK -- void destroy_secondary_weapon(int weapon_index)
// -- removed, 09/06/95, MK -- {
// -- removed, 09/06/95, MK -- 	if (Players[Player_num].secondary_ammo <= 0)
// -- removed, 09/06/95, MK -- 		return;
// -- removed, 09/06/95, MK --
// -- removed, 09/06/95, MK -- 	HUD_init_message(HM_DEFAULT, "%s destroyed!", Text_string[114+weapon_index]);		//	Danger! Danger! Use of literal!  Danger!
// -- removed, 09/06/95, MK -- 	if (--Players[Player_num].secondary_ammo[weapon_index] == 0)
// -- removed, 09/06/95, MK -- 		auto_select_weapon(1);
// -- removed, 09/06/95, MK --
// -- removed, 09/06/95, MK -- }
// -- removed, 09/06/95, MK --
// -- removed, 09/06/95, MK -- #define	LOSE_WEAPON_THRESHOLD	(F1_0*30)


fix total_ouch = 0;
fix64 last_damage_time = 0; 
void shield_warning_damage(fix ouch) {
	total_ouch += ouch; 
	last_damage_time = timer_query(); 
}

void reset_shield_warning_damage() {
	total_ouch = 0;
	last_damage_time = 0; 
}

void do_shield_warnings() {
	if(total_ouch > 0 && timer_query() - last_damage_time > F1_0/12) {
		int pre_shields = (Players[Player_num].shields + total_ouch) / F1_0; 
		int post_shields = Players[Player_num].shields / F1_0; 

		int warning_increment = 10; 
		
		if(PlayerCfg.ShieldWarnings) {
			
			if(pre_shields >= warning_increment*1 && post_shields < warning_increment*1) {
				HUD_init_message_literal(HM_MULTI, "Shield critical!"); 
				digi_play_sample(SOUND_BAD_SELECTION, F1_0);
				reset_shield_warning_damage();
			} else if(pre_shields >= warning_increment*2 && post_shields < warning_increment*2) {
				HUD_init_message_literal(HM_MULTI, "Shields low."); 
				digi_play_sample(SOUND_BAD_SELECTION, F1_0);
				reset_shield_warning_damage();
			} else if(pre_shields >= warning_increment*4 && post_shields < warning_increment*4) {
				HUD_init_message_literal(HM_MULTI, "Shield warning."); 
				digi_play_sample(SOUND_BAD_SELECTION, F1_0);
				reset_shield_warning_damage();
			}		


		}
	}
}

extern fix64 Buddy_sorry_time;

void apply_damage_to_player(object *playerobj, object *killer, fix damage, ubyte possibly_friendly)
{
#ifdef DXX_XL_RUNTIME
	if (xl_preview_no_damage_segment(playerobj->segnum)) return;
#endif
#ifdef __ANDROID__
	/* Each ship's accepted damage stops at its transition freeze boundary */
	if (coop_travel_blocks_gameplay()) return;
#endif
	if (Player_is_dead)
		return;

	if (Players[Player_num].flags & PLAYER_FLAGS_INVULNERABLE)
		return;

	if (multi_maybe_disable_friendly_fire(killer) && possibly_friendly)
		return;

	if (Endlevel_sequence)
		return;

	if (object_is_observer(playerobj)) {
		return;
	}

	//for the player, the 'real' shields are maintained in the Players[]
	//array.  The shields value in the player's object are, I think, not
	//used anywhere.  This routine, however, sets the objects shields to
	//be a mirror of the value in the Player structure.

	if (playerobj->id == Player_num) {		//is this the local player?
		fix old_shields = Players[Player_num].shields;
		int killer_obj = killer ? (int)(killer - Objects) : -1;
		int killer_type = killer ? killer->type : -1;
		int killer_id = killer ? killer->id : -1;
		int killer_sig = killer ? killer->signature : -1;
		int killer_seg = killer ? killer->segnum : -1;
		Players[Player_num].shields -= damage;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		route_confirmation_note_player_damage(playerobj, killer, old_shields, Players[Player_num].shields);
#endif
#ifdef __ANDROID__
		game_introspect_record_player_damage(damage, old_shields, killer);
#endif
		{
			char extra_json[224];
			char extra_log[224];

			snprintf(extra_json, sizeof(extra_json), ",\"killer_type\":%d,\"killer_obj\":%d,\"killer_id\":%d,\"killer_sig\":%d,\"killer_seg\":%d,\"friendly\":%d", killer_type, killer_obj, killer_id, killer_sig, killer_seg, possibly_friendly);
			snprintf(extra_log, sizeof(extra_log), " killer_type=%d killer_obj=%d killer_id=%d killer_sig=%d killer_seg=%d friendly=%d", killer_type, killer_obj, killer_id, killer_sig, killer_seg, possibly_friendly);
			input_demo_trace_player_shield_change("apply_damage", old_shields, Players[Player_num].shields, extra_json, extra_log);
		}
		input_demo_record_player_damage_event(damage, old_shields, killer, possibly_friendly);
		if (input_demo_trace_collision_pose_active())
			input_demo_log_player_damage_probe(
				input_demo_trace_collision_mode_name(),
				input_demo_trace_collision_frame_index(),
				damage,
				old_shields,
				Players[Player_num].shields,
				killer_type,
				killer_obj,
				killer_id,
				killer_sig,
				killer_seg,
				possibly_friendly);
		PALETTE_FLASH_ADD(f2i(damage)*4,-f2i(damage/2),-f2i(damage/2));	//flash red

		if (Players[Player_num].shields < 0)	{
			// Don't auto select when you're dead.
			reset_auto_select();

  			Players[Player_num].killer_objnum = killer-Objects;

//			if ( killer && (killer->type == OBJ_PLAYER))
//				Players[Player_num].killer_objnum = killer-Objects;

			playerobj->flags |= OF_SHOULD_BE_DEAD;

			if (Buddy_objnum != -1)
				if (killer && (killer->type == OBJ_ROBOT) && (Robot_info[killer->id].companion))
					Buddy_sorry_time = GameTime64;

			reset_shield_warning_damage(); 
		} else {
			shield_warning_damage(damage);
		}


		playerobj->shields = Players[Player_num].shields;		//mirror

	}
}

char* weapon_id_to_name(int weapon_id) {
	switch(weapon_id) {
		case LASER_ID_L1:
		case LASER_ID_L2:
		case LASER_ID_L3:
		case LASER_ID_L4:
			return "laser";
		case LASER_ID_L5:
		case LASER_ID_L6:
			return "super laser";			
		case VULCAN_ID: return "vulcan";
		case GAUSS_ID: return "gauss";		
		case SPREADFIRE_ID: return "spreadfire";
		case HELIX_ID: return "helix";		
		case PLASMA_ID: return "plasma";
		case PHOENIX_ID: return "phoenix";		
		case FUSION_ID: return "fusion";
		case OMEGA_ID: return "omega";		
		case CONCUSSION_ID: return "concussion";
		case FLASH_ID: return "flash";		
		case HOMING_ID: return "homer";
		case GUIDEDMISS_ID: return "guided";		
		case PROXIMITY_ID: return "proxy";
		case SUPERPROX_ID: return "smart mine";	
		case SMART_MINE_HOMING_ID: return "smart mine blob"; 	
		case SMART_ID: return "smart"; 
		case MERCURY_ID: return "mercury";		
		case PLAYER_SMART_HOMING_ID: return "smart blob"; 
		case MEGA_ID: return "mega";
		case EARTHSHAKER_ID: return "shaker";	
		case EARTHSHAKER_MEGA_ID: return "shaker shocklet";	
		case FLARE_ID: return "flare"; 
		case PMINE_ID: return "little red mine";
		default: con_printf(CON_NORMAL, "Unknown weapon: %d\n", weapon_id); return "unknown weapon"; 
	}
}

void collide_player_and_weapon( object * playerobj, object * weapon, vms_vector *collision_point )
{
#ifdef DXX_XL_RUNTIME
	if (xl_preview_no_damage_segment(playerobj->segnum)) return;
#endif
	fix		damage = weapon->shields;
	object * killer=NULL;
	int boss_objnum;

	if (object_is_observer(playerobj)) {
		return;
	}

	// android port: companion flares should never damage players in coop
	if (weapon->ctype.laser_info.parent_type == OBJ_ROBOT &&
	    weapon->ctype.laser_info.parent_num >= 0 &&
	    weapon->ctype.laser_info.parent_num <= Highest_object_index &&
	    Objects[weapon->ctype.laser_info.parent_num].type == OBJ_ROBOT &&
	    Robot_info[Objects[weapon->ctype.laser_info.parent_num].id].companion)
		return;

	if (weapon->id == OMEGA_ID) {
		if (!ok_to_do_omega_damage(weapon)) // see comment in laser.c
			return;
		if ((Game_mode & GM_MULTI) && Netgame.RebalancedWeapons)
			damage *= get_rebalanced_omega_damage_scale(weapon);
		}

	//	Don't collide own smart mines unless direct hit.
	if (weapon->id == SUPERPROX_ID)
		if (playerobj-Objects == weapon->ctype.laser_info.parent_num)
			if (vm_vec_dist_quick(collision_point, &playerobj->pos) > playerobj->size)
				return;

	if (weapon->id == EARTHSHAKER_ID)
		smega_rock_stuff_at(&weapon->pos);

	damage = fixmul(damage, weapon->ctype.laser_info.multiplier);
#ifndef SHAREWARE
	if (Game_mode & GM_MULTI)
		damage = fixmul(damage, Weapon_info[weapon->id].multi_damage_scale);
#endif

#if 1
	/*
	 * Check if persistent weapon already hit this object. If yes, abort.
	 * If no, add this object to hitobj_list and do it's damage.
	 */
	if (weapon->mtype.phys_info.flags & PF_PERSISTENT)
	{
		#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active()) {
			if (xl_projectile_add_hit(weapon-Objects, playerobj-Objects) < 0) return;
		} else
		#endif
		if (!weapon->ctype.laser_info.hitobj_list[playerobj-Objects])
		{
			weapon->ctype.laser_info.hitobj_list[playerobj-Objects] = 1;
			weapon->ctype.laser_info.last_hitobj = playerobj-Objects;
		}
		else
		{
			return;
		}
	}
#else
	if (weapon->mtype.phys_info.flags & PF_PERSISTENT)
	{
		if (weapon->ctype.laser_info.last_hitobj == playerobj-Objects)
			return;
		else
			weapon->ctype.laser_info.last_hitobj = playerobj-Objects;
	}
#endif

	boss_objnum = boss_hud_note_weapon_collision(playerobj, weapon);
#ifdef NETWORK
	if (boss_objnum >= 0 && (Game_mode & GM_MULTI_COOP) && playerobj->id == Player_num)
		multi_send_boss_actions(boss_objnum, BOSS_ACTION_HUD_SHOT, 0, 0);
#endif

	if (playerobj->id == Player_num)
	{
		if (!(Players[Player_num].flags & PLAYER_FLAGS_INVULNERABLE))
		{
			digi_link_sound_to_pos( SOUND_PLAYER_GOT_HIT, playerobj->segnum, 0, collision_point, 0, F1_0 );
			#ifdef NETWORK
			if (Game_mode & GM_MULTI)
				multi_send_play_sound(SOUND_PLAYER_GOT_HIT, F1_0);
			#endif
		}
		else
		{
			digi_link_sound_to_pos( SOUND_WEAPON_HIT_DOOR, playerobj->segnum, 0, collision_point, 0, F1_0);
			#ifdef NETWORK
			if (Game_mode & GM_MULTI)
				multi_send_play_sound(SOUND_WEAPON_HIT_DOOR, F1_0);
			#endif
		}
	}

	// Send to other players that the local player got hit
	if ((Game_mode & GM_MULTI) && Netgame.RemoteHitSpark && playerobj->id == Player_num)
		multi_send_create_explosion2(playerobj->segnum, collision_point, i2f(10)/2, VCLIP_PLAYER_HIT);

	// Show local hit if it won't be received from player
	if (!(Game_mode & GM_MULTI) || !Netgame.RemoteHitSpark || playerobj->id == Player_num)
		object_create_explosion( playerobj->segnum, collision_point, i2f(10)/2, VCLIP_PLAYER_HIT );

	if ((input_demo_recorder_is_active() || input_demo_replay_is_loaded()) && playerobj->id == Player_num) {
		input_demo_log_player_weapon_hit(
			input_demo_trace_collision_mode_name(),
			input_demo_trace_collision_frame_index(),
			weapon,
			playerobj,
			damage,
			collision_point);
	}

	if ( Weapon_info[weapon->id].damage_radius ) {
		vms_vector player2weapon;
		vm_vec_sub(&player2weapon, collision_point, &playerobj->pos);
		fix mag = vm_vec_mag(&player2weapon); 
		if(/*mag < playerobj->size &&*/ mag > 0) {
			vm_vec_scale_add(collision_point, &playerobj->pos, &player2weapon, fixdiv(playerobj->size, mag)); 
		}
		
		explode_badass_weapon(weapon, d1_in_d2_prepare_player_explosion_pos(weapon, collision_point));

	}

	maybe_kill_weapon(weapon,playerobj);

	if (input_demo_replay_is_loaded() &&
		input_demo_replay_homing_desync_probe_active() &&
		input_demo_disable_homing_player_bump() &&
		Weapon_info[weapon->id].homing_flag &&
		weapon->ctype.laser_info.parent_type == OBJ_ROBOT) {
		char probe[192];
		snprintf(probe, sizeof(probe),
			"skip_player_weapon_bump obj=%d weapon_obj=%d weapon_sig=%d weapon_id=%d parent_type=%d parent=%d",
			(int)(playerobj - Objects), (int)(weapon - Objects), weapon->signature,
			weapon->id, weapon->ctype.laser_info.parent_type,
			weapon->ctype.laser_info.parent_num);
		input_demo_append_replay_probe_message("collide_skip_homing_bump", playerobj, probe);
	} else {
		bump_two_objects(playerobj, weapon, 0);	//no damage from bump
	}

	if ( !Weapon_info[weapon->id].damage_radius ) {
		if ( weapon->ctype.laser_info.parent_num > -1 )
			killer = &Objects[weapon->ctype.laser_info.parent_num];

//		if (weapon->id == SMART_HOMING_ID)
//			damage /= 4;

		if (!(weapon->flags & OF_HARMLESS)) {
			if(playerobj->id == Player_num && ! Player_is_dead) {
				char* killer_name;
				char* weapon_name; 

				short parent_type = weapon->ctype.laser_info.parent_type;
				switch(parent_type) {
					case OBJ_PLAYER: 
						killer_name = Players[killer->id].callsign; 
						weapon_name = weapon_id_to_name(weapon->id); 
						break;

					case OBJ_ROBOT:
						killer_name = "a robot";
						weapon_name = "weapon";
						break;

					case OBJ_CNTRLCEN:
						killer_name = "the reactor";
						weapon_name = "defenses";
						break;

					default:
						killer_name = "something";
						weapon_name = weapon_id_to_name(weapon->id);
				}
				 
				#ifdef NETWORK
				if (Game_mode & GM_MULTI)
				{
					con_printf(CON_NORMAL, "You took %.1f damage from %s's %s, shields now %.1f\n",
						f2fl(damage), killer_name, weapon_name, f2fl(Players[Player_num].shields - damage));

					multi_send_damage(damage, Players[Player_num].shields, killer->type, killer->id, DAMAGE_WEAPON, weapon);
				}
				#endif
			}

			fix player_old_shields = Players[Player_num].shields;
			apply_damage_to_player( playerobj, killer, damage, 1);
			input_demo_trace_player_weapon_damage(playerobj, weapon, player_old_shields, damage);

		}

	}

	//	Robots become aware of you if you get hit.
	ai_do_cloak_stuff();

	return;
}

//	Nasty robots are the ones that attack you by running into you and doing lots of damage.
void collide_player_and_nasty_robot( object * playerobj, object * robot, vms_vector *collision_point )
{
	if (object_is_observer(playerobj)) {
		return;
	}

//	if (!(Robot_info[robot->id].energy_drain && Players[playerobj->id].energy))
		digi_link_sound_to_pos( Robot_info[robot->id].claw_sound, playerobj->segnum, 0, collision_point, 0, F1_0 );

	object_create_explosion( playerobj->segnum, collision_point, i2f(10)/2, VCLIP_PLAYER_HIT );

		fix damage = F1_0*(Difficulty_level+1);
		input_demo_record_claw_contact_event("nasty_before_damage", robot,
			playerobj, collision_point, -1,
			vm_vec_dist_quick(&playerobj->pos, &robot->pos), damage);
		input_demo_debug_log_player_robot_contact_probe("before_bump", (void *)playerobj, (void *)robot, (void *)collision_point, damage);

	bump_two_objects(playerobj, robot, 0);	//no damage from bump
		input_demo_debug_log_player_robot_contact_probe("after_bump", (void *)playerobj, (void *)robot, (void *)collision_point, damage);

	#ifdef NETWORK
		if (Game_mode & GM_MULTI)
		{
			con_printf(CON_NORMAL, "You took %.1f damage from bumping a robot, shields now %.1f\n", f2fl(damage), f2fl(Players[Player_num].shields - damage));

			multi_send_damage(damage, Players[Player_num].shields, OBJ_ROBOT, 0, DAMAGE_COLLISION, NULL);
		}
	#endif
	apply_damage_to_player( playerobj, robot, damage, 0);
	input_demo_record_claw_contact_event("nasty_after_damage", robot,
		playerobj, collision_point, -1,
		vm_vec_dist_quick(&playerobj->pos, &robot->pos), damage);
	input_demo_debug_log_player_robot_contact_probe("after_damage", (void *)playerobj, (void *)robot, (void *)collision_point, damage);

	return;
}

void collide_player_and_materialization_center(object *objp)
{
#ifdef DXX_XL_RUNTIME
	if (xl_robot_generator_contact(objp - Objects)) return;
#endif
	if (is_observer()) {
		return;
	}

	int	side;
	vms_vector	exit_dir;
	segment	*segp = &Segments[objp->segnum];

	digi_link_sound_to_pos(SOUND_PLAYER_GOT_HIT, objp->segnum, 0, &objp->pos, 0, F1_0);
//	digi_play_sample( SOUND_PLAYER_GOT_HIT, F1_0 );

	object_create_explosion( objp->segnum, &objp->pos, i2f(10)/2, VCLIP_PLAYER_HIT );

	if (objp->id != Player_num)
		return;

	for (side=0; side<MAX_SIDES_PER_SEGMENT; side++)
		if (WALL_IS_DOORWAY(segp, side) & WID_FLY_FLAG) {
			vms_vector	exit_point, rand_vec;

			compute_center_point_on_side(&exit_point, segp, side);
			vm_vec_sub(&exit_dir, &exit_point, &objp->pos);
			vm_vec_normalize_quick(&exit_dir);
			make_random_vector(&rand_vec);
			rand_vec.x /= 4;	rand_vec.y /= 4;	rand_vec.z /= 4;
			vm_vec_add2(&exit_dir, &rand_vec);
			vm_vec_normalize_quick(&exit_dir);
		}

	bump_one_object(objp, &exit_dir, 64*F1_0);

	apply_damage_to_player( objp, objp, 4*F1_0, 0);	//	Changed, MK, 2/19/96, make killer the player, so if you die in matcen, will say you killed yourself

	return;

}

void collide_robot_and_materialization_center(object *objp)
{
#ifdef DXX_XL_RUNTIME
	if (xl_robot_generator_contact(objp - Objects)) return;
#endif
	int	side;
	vms_vector	exit_dir;
	segment *segp=&Segments[objp->segnum];

	vm_vec_zero(&exit_dir);
	digi_link_sound_to_pos(SOUND_ROBOT_HIT, objp->segnum, 0, &objp->pos, 0, F1_0);

	if ( Robot_info[objp->id].exp1_vclip_num > -1 )
		object_create_explosion( objp->segnum, &objp->pos, (objp->size/2*3)/4, Robot_info[objp->id].exp1_vclip_num );

	for (side=0; side<MAX_SIDES_PER_SEGMENT; side++)
		if (WALL_IS_DOORWAY(segp, side) & WID_FLY_FLAG) {
			vms_vector	exit_point;

			compute_center_point_on_side(&exit_point, segp, side);
			vm_vec_sub(&exit_dir, &exit_point, &objp->pos);
			vm_vec_normalize_quick(&exit_dir);
		}

	bump_one_object(objp, &exit_dir, 8*F1_0);

	apply_damage_to_robot( objp, F1_0, -1);

	return;

}

//##void collide_player_and_camera( object * playerobj, object * camera, vms_vector *collision_point ) {
//##	return;
//##}

extern int Network_got_powerup; // HACK!!!

void collide_player_and_powerup( object * playerobj, object * powerup, vms_vector *collision_point ) {
	if (object_is_observer(playerobj)) {
		return;
	}

	if (!Endlevel_sequence && !Player_is_dead && (playerobj->id == Player_num )) {
		int powerup_used;
		int energy_before = Players[Player_num].energy;
		int shields_before = Players[Player_num].shields;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		int route_flags_before = Players[Player_num].flags;
		const int route_ammo_index = powerup->id == POW_GUIDED_MISSILE_1 || powerup->id == POW_GUIDED_MISSILE_4 ? GUIDED_INDEX
		                            : powerup->id == POW_SMARTBOMB_WEAPON                                      ? SMART_INDEX : HOMING_INDEX;
		int route_ammo_before = Players[Player_num].secondary_ammo[route_ammo_index];
		int route_primary_flags_before = Players[Player_num].primary_weapon_flags;
#endif
#ifdef __ANDROID__
		int duplicate_for_player = coop_powerup_duplication_eligible(powerup);

		if (duplicate_for_player &&
		    coop_powerup_duplication_collected(powerup, Player_num))
			return;
#endif

		if (input_demo_replay_powerup_probe_active())
			input_demo_log_replay_powerup_probe_before(powerup, energy_before, shields_before);

		#ifdef __ANDROID__
		if (coop_recovery_pickup_blocked(powerup)) return;
		coop_player_record pickup_before;
		coop_snapshot_player(Player_num, &pickup_before);
		#endif
		powerup_used = do_powerup(powerup);
#ifdef __ANDROID__
		coop_recovery_note_pickup(powerup, &pickup_before, powerup_used);
#endif
		if (input_demo_replay_powerup_probe_active())
			input_demo_log_replay_powerup_probe_after(powerup, powerup_used, energy_before,
				Players[Player_num].energy, shields_before, Players[Player_num].shields);

		if (powerup_used)	{
#ifdef __ANDROID__
			if (duplicate_for_player) {
				if (coop_powerup_duplication_record(powerup, Player_num)) {
					coop_powerup_duplication_send(powerup);
					return;
				}
			}
#endif
			powerup->flags |= OF_SHOULD_BE_DEAD;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			route_confirmation_note_player_pickup(playerobj, powerup, shields_before, energy_before, route_flags_before, route_ammo_before, route_primary_flags_before);
#endif
			#ifdef NETWORK
			if (Game_mode & GM_MULTI)
				multi_send_remobj(powerup-Objects);
			#endif
		}
	}
#ifndef SHAREWARE
	else if ((Game_mode & GM_MULTI_COOP) && (playerobj->id != Player_num))
	{
		int old_flags = Players[playerobj->id].flags;

		switch (powerup->id) {
			case POW_KEY_BLUE:
				Players[playerobj->id].flags |= PLAYER_FLAGS_BLUE_KEY;
				break;
			case POW_KEY_RED:
				Players[playerobj->id].flags |= PLAYER_FLAGS_RED_KEY;
				break;
			case POW_KEY_GOLD:
				Players[playerobj->id].flags |= PLAYER_FLAGS_GOLD_KEY;
				break;
			default:
				break;
		}
		escort_note_player_key_flags_for_player(
		    playerobj->id, old_flags, Players[playerobj->id].flags);
	}
#endif
	return;
}

//##void collide_player_and_debris( object * playerobj, object * debris, vms_vector *collision_point ) {
//##	return;
//##}

void collide_player_and_clutter( object * playerobj, object * clutter, vms_vector *collision_point ) {
#ifdef DXX_XL_RUNTIME
	if (xl_preview_no_damage_segment(playerobj->segnum)) return;
#endif
	if (object_is_observer(playerobj)) {
		return;
	}

	if (check_collision_delayfunc_exec())
		digi_link_sound_to_pos( SOUND_ROBOT_HIT_PLAYER, playerobj->segnum, 0, collision_point, 0, F1_0 );
	bump_two_objects(clutter, playerobj, 1);
	return;
}

//	See if weapon1 creates a badass explosion.  If so, create the explosion
//	Return true if weapon does proximity (as opposed to only contact) damage when it explodes.
int maybe_detonate_weapon(object *weapon1, object *weapon2, vms_vector *collision_point)
{
	if ( Weapon_info[weapon1->id].damage_radius ) {
		fix	dist;

		dist = vm_vec_dist_quick(&weapon1->pos, &weapon2->pos);
		if (dist < F1_0*5) {
			maybe_kill_weapon(weapon1,weapon2);
			if (weapon1->flags & OF_SHOULD_BE_DEAD) {
				explode_badass_weapon(weapon1, d1_in_d2_badass_explosion_pos(weapon1, collision_point));
				digi_link_sound_to_pos( Weapon_info[weapon1->id].robot_hit_sound, weapon1->segnum , 0, collision_point, 0, F1_0 );
			}
			return 1;
		} else {
			weapon1->lifeleft = min(dist/64, F1_0);
			return 1;
		}
	} else
		return 0;
}

void collide_weapon_and_weapon( object * weapon1, object * weapon2, vms_vector *collision_point )
{
	// -- Does this look buggy??:  if (weapon1->id == PMINE_ID && weapon1->id == PMINE_ID)
	if (weapon1->id == PMINE_ID && weapon2->id == PMINE_ID)
		return;		//these can't blow each other up

	if (weapon1->id == OMEGA_ID) {
		if (!ok_to_do_omega_damage(weapon1)) // see comment in laser.c
			return;
	} else if (weapon2->id == OMEGA_ID) {
		if (!ok_to_do_omega_damage(weapon2)) // see comment in laser.c
			return;
	}

	if ((Weapon_info[weapon1->id].destroyable) || (Weapon_info[weapon2->id].destroyable)) {
		// shooting Plasma will make bombs explode one drops at the same time since hitboxes overlap. Small HACK to get around this issue. if the player moves away from the bomb at least...
		if ((GameTime64 < weapon1->ctype.laser_info.creation_time + (F1_0/5)) && (GameTime64 < weapon2->ctype.laser_info.creation_time + (F1_0/5)) && (weapon1->ctype.laser_info.parent_num == weapon2->ctype.laser_info.parent_num))
			return;
		//	Bug reported by Adam Q. Pletcher on September 9, 1994, smart bomb homing missiles were toasting each other.
		if ((weapon1->id == weapon2->id) && (weapon1->ctype.laser_info.parent_num == weapon2->ctype.laser_info.parent_num))
			return;

		if (Weapon_info[weapon1->id].destroyable)
			if (maybe_detonate_weapon(weapon1, weapon2, collision_point))
				maybe_detonate_weapon(weapon2,weapon1, collision_point);

		if (Weapon_info[weapon2->id].destroyable)
			if (maybe_detonate_weapon(weapon2, weapon1, collision_point))
				maybe_detonate_weapon(weapon1,weapon2, collision_point);

	}

}

//##void collide_weapon_and_camera( object * weapon, object * camera, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_weapon_and_powerup( object * weapon, object * powerup, vms_vector *collision_point ) {
//##	return;
//##}

void collide_weapon_and_debris( object * weapon, object * debris, vms_vector *collision_point ) {

	//	Hack!  Prevent debris from causing bombs spewed at player death to detonate!
	if ((weapon->id == PROXIMITY_ID) || (weapon->id == SUPERPROX_ID)) {
		if (weapon->ctype.laser_info.creation_time + F1_0/2 > GameTime64)
			return;
	}

	if ( (weapon->ctype.laser_info.parent_type==OBJ_PLAYER) && !(debris->flags & OF_EXPLODING) )	{
		digi_link_sound_to_pos( SOUND_ROBOT_HIT, weapon->segnum , 0, collision_point, 0, F1_0 );

		input_demo_log_debris_collision_event("weapon_hit", debris, weapon,
			0, debris->segnum, -1, collision_point);
		explode_object(debris,0);
		if ( Weapon_info[weapon->id].damage_radius )
			explode_badass_weapon(weapon, d1_in_d2_badass_explosion_pos(weapon, collision_point));
		maybe_kill_weapon(weapon,debris);
		if (!(weapon->mtype.phys_info.flags & PF_PERSISTENT))
			weapon->flags |= OF_SHOULD_BE_DEAD;
	}
	return;
}

//##void collide_camera_and_camera( object * camera1, object * camera2, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_camera_and_powerup( object * camera, object * powerup, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_camera_and_debris( object * camera, object * debris, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_powerup_and_powerup( object * powerup1, object * powerup2, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_powerup_and_debris( object * powerup, object * debris, vms_vector *collision_point ) {
//##	return;
//##}

//##void collide_debris_and_debris( object * debris1, object * debris2, vms_vector *collision_point ) {
//##	return;
//##}


/* DPH: Put these macros on one long line to avoid CR/LF problems on linux */
#define COLLISION_OF(a,b) (((a)<<8) + (b))

#define DO_COLLISION(type1,type2,collision_function)	case COLLISION_OF( (type1), (type2) ):	(collision_function)( (A), (B), collision_point ); break;   case COLLISION_OF( (type2), (type1) ):  (collision_function)( (B), (A), collision_point );  break;

#define DO_SAME_COLLISION(type1,type2,collision_function)    case COLLISION_OF( (type1), (type1) ):  (collision_function)( (A), (B), collision_point ); break;

//these next two macros define a case that does nothing
#define NO_COLLISION(type1,type2,collision_function)	case COLLISION_OF( (type1), (type2) ):	break;	case COLLISION_OF( (type2), (type1) ):	break;

#define NO_SAME_COLLISION(type1,type2,collision_function)    case COLLISION_OF( (type1), (type1) ):    break;

/* DPH: These ones are never used so I'm not going to bother */
#ifndef __GNUC__
#define IGNORE_COLLISION(type1,type2,collision_function)					\
	case COLLISION_OF( (type1), (type2) ):										\
		break;																			\
	case COLLISION_OF( (type2), (type1) ):										\
		break;

#define ERROR_COLLISION(type1,type2,collision_function)					\
	case COLLISION_OF( (type1), (type2) ):										\
		Error( "Error in collision type!" );									\
		break;																			\
	case COLLISION_OF( (type2), (type1) ):										\
		Error( "Error in collision type!" );									\
		break;
#endif

void collide_two_objects( object * A, object * B, vms_vector *collision_point )
{
	int collision_type;

	if (object_is_observer(A) || object_is_observer(B)) {
		return;
	}
#ifdef DXX_XL_RUNTIME
	if (xl_camera_passive_contact(A, B)) return;
	if (xl_camera_player_contact(A, B, collision_point)) return;
	if (xl_camera_weapon_contact(A, B, collision_point)) return;
#endif

	if (input_demo_replay_collision_probe_active() &&
		(A == ConsoleObject || B == ConsoleObject))
		input_demo_log_replay_object_object_collision(A, B, collision_point);

	collision_type = COLLISION_OF(A->type,B->type);

	if (collision_type == COLLISION_OF(OBJ_ROBOT, OBJ_WEAPON) ||
		collision_type == COLLISION_OF(OBJ_WEAPON, OBJ_ROBOT)) {
		object *weapon = A->type == OBJ_WEAPON ? A : B;
		object *robot = A->type == OBJ_ROBOT ? A : B;

		input_demo_debug_log_weapon_robot_dispatch_probe((void *)weapon, (void *)robot, (void *)collision_point);
	}

	switch( collision_type )	{
	NO_SAME_COLLISION( OBJ_FIREBALL, OBJ_FIREBALL,   collide_fireball_and_fireball )
	DO_SAME_COLLISION( OBJ_ROBOT, OBJ_ROBOT, collide_robot_and_robot )
	NO_SAME_COLLISION( OBJ_HOSTAGE, OBJ_HOSTAGE,  collide_hostage_and_hostage )
	DO_SAME_COLLISION( OBJ_PLAYER, OBJ_PLAYER,  collide_player_and_player )
	DO_SAME_COLLISION( OBJ_WEAPON, OBJ_WEAPON,  collide_weapon_and_weapon )
	NO_SAME_COLLISION( OBJ_CAMERA, OBJ_CAMERA, collide_camera_and_camera )
	NO_SAME_COLLISION( OBJ_POWERUP, OBJ_POWERUP,  collide_powerup_and_powerup )
	NO_SAME_COLLISION( OBJ_DEBRIS, OBJ_DEBRIS,  collide_debris_and_debris )
	NO_SAME_COLLISION( OBJ_MARKER, OBJ_MARKER,  NULL )
	NO_COLLISION( OBJ_FIREBALL, OBJ_ROBOT,   collide_fireball_and_robot )
	NO_COLLISION( OBJ_FIREBALL, OBJ_HOSTAGE, collide_fireball_and_hostage )
	NO_COLLISION( OBJ_FIREBALL, OBJ_PLAYER,  collide_fireball_and_player )
	NO_COLLISION( OBJ_FIREBALL, OBJ_WEAPON,  collide_fireball_and_weapon )
	NO_COLLISION( OBJ_FIREBALL, OBJ_CAMERA,  collide_fireball_and_camera )
	NO_COLLISION( OBJ_FIREBALL, OBJ_POWERUP, collide_fireball_and_powerup )
	NO_COLLISION( OBJ_FIREBALL, OBJ_DEBRIS,  collide_fireball_and_debris )
	NO_COLLISION( OBJ_ROBOT, OBJ_HOSTAGE, collide_robot_and_hostage )
	DO_COLLISION( OBJ_ROBOT, OBJ_PLAYER,  collide_robot_and_player )
	DO_COLLISION( OBJ_ROBOT, OBJ_WEAPON,  collide_robot_and_weapon )
	NO_COLLISION( OBJ_ROBOT, OBJ_CAMERA,  collide_robot_and_camera )
	NO_COLLISION( OBJ_ROBOT, OBJ_POWERUP, collide_robot_and_powerup )
	NO_COLLISION( OBJ_ROBOT, OBJ_DEBRIS,  collide_robot_and_debris )
	DO_COLLISION( OBJ_HOSTAGE, OBJ_PLAYER,  collide_hostage_and_player )
	NO_COLLISION( OBJ_HOSTAGE, OBJ_WEAPON,  collide_hostage_and_weapon )
	NO_COLLISION( OBJ_HOSTAGE, OBJ_CAMERA,  collide_hostage_and_camera )
	NO_COLLISION( OBJ_HOSTAGE, OBJ_POWERUP, collide_hostage_and_powerup )
	NO_COLLISION( OBJ_HOSTAGE, OBJ_DEBRIS,  collide_hostage_and_debris )
	DO_COLLISION( OBJ_PLAYER, OBJ_WEAPON,  collide_player_and_weapon )
	NO_COLLISION( OBJ_PLAYER, OBJ_CAMERA,  collide_player_and_camera )
	DO_COLLISION( OBJ_PLAYER, OBJ_POWERUP, collide_player_and_powerup )
	NO_COLLISION( OBJ_PLAYER, OBJ_DEBRIS,  collide_player_and_debris )
	DO_COLLISION( OBJ_PLAYER, OBJ_CNTRLCEN, collide_player_and_controlcen )
	DO_COLLISION( OBJ_PLAYER, OBJ_CLUTTER, collide_player_and_clutter )
	NO_COLLISION( OBJ_WEAPON, OBJ_CAMERA,  collide_weapon_and_camera )
	NO_COLLISION( OBJ_WEAPON, OBJ_POWERUP, collide_weapon_and_powerup )
	DO_COLLISION( OBJ_WEAPON, OBJ_DEBRIS,  collide_weapon_and_debris )
	NO_COLLISION( OBJ_CAMERA, OBJ_POWERUP, collide_camera_and_powerup )
	NO_COLLISION( OBJ_CAMERA, OBJ_DEBRIS,  collide_camera_and_debris )
	NO_COLLISION( OBJ_POWERUP, OBJ_DEBRIS,  collide_powerup_and_debris )
	DO_COLLISION( OBJ_WEAPON, OBJ_CNTRLCEN, collide_weapon_and_controlcen )
	DO_COLLISION( OBJ_ROBOT, OBJ_CNTRLCEN, collide_robot_and_controlcen )
	DO_COLLISION( OBJ_WEAPON, OBJ_CLUTTER, collide_weapon_and_clutter )

	DO_COLLISION( OBJ_MARKER, OBJ_PLAYER,  collide_player_and_marker)
	NO_COLLISION( OBJ_MARKER, OBJ_ROBOT,   NULL)
	NO_COLLISION( OBJ_MARKER, OBJ_HOSTAGE, NULL)
	NO_COLLISION( OBJ_MARKER, OBJ_WEAPON,  NULL)
	NO_COLLISION( OBJ_MARKER, OBJ_CAMERA,  NULL)
	NO_COLLISION( OBJ_MARKER, OBJ_POWERUP, NULL)
	NO_COLLISION( OBJ_MARKER, OBJ_DEBRIS,  NULL)

	default:
		Int3();	//Error( "Unhandled collision_type in collide.c!\n" );
	}
}

#define ENABLE_COLLISION(type1,type2)					\
	CollisionResult[type1][type2] = RESULT_CHECK;	\
	CollisionResult[type2][type1] = RESULT_CHECK;

#define DISABLE_COLLISION(type1,type2)					\
	CollisionResult[type1][type2] = RESULT_NOTHING;	\
	CollisionResult[type2][type1] = RESULT_NOTHING;

void collide_init()	{
	int i, j;

	for (i=0; i < MAX_OBJECT_TYPES; i++ )
		for (j=0; j < MAX_OBJECT_TYPES; j++ )
			CollisionResult[i][j] = RESULT_NOTHING;

	ENABLE_COLLISION( OBJ_WALL, OBJ_ROBOT );
	ENABLE_COLLISION( OBJ_WALL, OBJ_WEAPON );
	ENABLE_COLLISION( OBJ_WALL, OBJ_PLAYER  );
	DISABLE_COLLISION( OBJ_FIREBALL, OBJ_FIREBALL );

	ENABLE_COLLISION( OBJ_ROBOT, OBJ_ROBOT );
//	DISABLE_COLLISION( OBJ_ROBOT, OBJ_ROBOT );	//	ALERT: WARNING: HACK: MK = RESPONSIBLE! TESTING!!

	DISABLE_COLLISION( OBJ_HOSTAGE, OBJ_HOSTAGE );
	ENABLE_COLLISION( OBJ_PLAYER, OBJ_PLAYER );
	ENABLE_COLLISION( OBJ_WEAPON, OBJ_WEAPON );
	DISABLE_COLLISION( OBJ_CAMERA, OBJ_CAMERA );
	DISABLE_COLLISION( OBJ_POWERUP, OBJ_POWERUP );
	DISABLE_COLLISION( OBJ_DEBRIS, OBJ_DEBRIS );
	DISABLE_COLLISION( OBJ_FIREBALL, OBJ_ROBOT );
	DISABLE_COLLISION( OBJ_FIREBALL, OBJ_HOSTAGE );
	DISABLE_COLLISION( OBJ_FIREBALL, OBJ_PLAYER );
	DISABLE_COLLISION( OBJ_FIREBALL, OBJ_WEAPON );
	DISABLE_COLLISION( OBJ_FIREBALL, OBJ_CAMERA );
	DISABLE_COLLISION( OBJ_FIREBALL, OBJ_POWERUP );
	DISABLE_COLLISION( OBJ_FIREBALL, OBJ_DEBRIS );
	DISABLE_COLLISION( OBJ_ROBOT, OBJ_HOSTAGE );
	ENABLE_COLLISION( OBJ_ROBOT, OBJ_PLAYER );
	ENABLE_COLLISION( OBJ_ROBOT, OBJ_WEAPON );
	DISABLE_COLLISION( OBJ_ROBOT, OBJ_CAMERA );
	DISABLE_COLLISION( OBJ_ROBOT, OBJ_POWERUP );
	DISABLE_COLLISION( OBJ_ROBOT, OBJ_DEBRIS );
	ENABLE_COLLISION( OBJ_HOSTAGE, OBJ_PLAYER );
	ENABLE_COLLISION( OBJ_HOSTAGE, OBJ_WEAPON );
	DISABLE_COLLISION( OBJ_HOSTAGE, OBJ_CAMERA );
	DISABLE_COLLISION( OBJ_HOSTAGE, OBJ_POWERUP );
	DISABLE_COLLISION( OBJ_HOSTAGE, OBJ_DEBRIS );
	ENABLE_COLLISION( OBJ_PLAYER, OBJ_WEAPON );
	DISABLE_COLLISION( OBJ_PLAYER, OBJ_CAMERA );
	ENABLE_COLLISION( OBJ_PLAYER, OBJ_POWERUP );
	DISABLE_COLLISION( OBJ_PLAYER, OBJ_DEBRIS );
	DISABLE_COLLISION( OBJ_WEAPON, OBJ_CAMERA );
	DISABLE_COLLISION( OBJ_WEAPON, OBJ_POWERUP );
	ENABLE_COLLISION( OBJ_WEAPON, OBJ_DEBRIS );
	DISABLE_COLLISION( OBJ_CAMERA, OBJ_POWERUP );
	DISABLE_COLLISION( OBJ_CAMERA, OBJ_DEBRIS );
	DISABLE_COLLISION( OBJ_POWERUP, OBJ_DEBRIS );
	ENABLE_COLLISION( OBJ_POWERUP, OBJ_WALL );
	ENABLE_COLLISION( OBJ_WEAPON, OBJ_CNTRLCEN )
	ENABLE_COLLISION( OBJ_WEAPON, OBJ_CLUTTER )
	ENABLE_COLLISION( OBJ_PLAYER, OBJ_CNTRLCEN )
	ENABLE_COLLISION( OBJ_ROBOT, OBJ_CNTRLCEN )
	ENABLE_COLLISION( OBJ_PLAYER, OBJ_CLUTTER )

	ENABLE_COLLISION( OBJ_PLAYER, OBJ_MARKER );

	ENABLE_COLLISION( OBJ_DEBRIS, OBJ_WALL );

}

void collide_object_with_wall( object * A, fix hitspeed, short hitseg, short hitwall, vms_vector * hitpt )
{

	switch( A->type )	{
	case OBJ_NONE:
		Error( "A object of type NONE hit a wall!\n");
		break;
	case OBJ_PLAYER:		collide_player_and_wall(A,hitspeed,hitseg,hitwall,hitpt); break;
	case OBJ_WEAPON:		collide_weapon_and_wall(A,hitspeed,hitseg,hitwall,hitpt); break;
	case OBJ_DEBRIS:		collide_debris_and_wall(A,hitspeed,hitseg,hitwall,hitpt); break;

	case OBJ_FIREBALL:	break;		//collide_fireball_and_wall(A,hitspeed,hitseg,hitwall,hitpt);
	case OBJ_ROBOT:		collide_robot_and_wall(A,hitspeed,hitseg,hitwall,hitpt); break;
	case OBJ_HOSTAGE:		break;		//collide_hostage_and_wall(A,hitspeed,hitseg,hitwall,hitpt);
	case OBJ_CAMERA:		break;		//collide_camera_and_wall(A,hitspeed,hitseg,hitwall,hitpt);
	case OBJ_POWERUP:		break;		//collide_powerup_and_wall(A,hitspeed,hitseg,hitwall,hitpt);
	case OBJ_GHOST:		break;	//do nothing

	default:
		Error( "Unhandled object type hit wall in collide.c\n" );
	}
}
