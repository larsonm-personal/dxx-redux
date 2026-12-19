#ifdef DXX_XL_RUNTIME
#include "preview.h"
#include "slow_motion_runtime.h"
#include "transparency_scene.h"
#include "projectile.h"
#include "object_birth.h"
#include "explosion_motion.h"
#include "camera_controller.h"
#include "object_pool.h"
#include "fluids.h"
#include "blocked.h"
#include "speed_boost.h"
#include "boss_spawn.h"
#include "segment_damage.h"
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
 * object rendering
 *
 */

#include <string.h>	// for memset
#include <stdio.h>
#include <limits.h>

#include "inferno.h"
#include "game.h"
#include "gr.h"
#include "stdlib.h"
#include "bm.h"
#include "3d.h"
#include "segment.h"
#include "texmap.h"
#include "laser.h"
#include "key.h"
#include "gameseg.h"
#include "textures.h"
#include "byteswap.h"
#include "object.h"
#include "player_death_runtime.h"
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
#include "morph.h"
#include "cntrlcen.h"
#include "powerup.h"
#ifdef __ANDROID__
#include "coop/coop_recovery.h"
#include "coop/coop_travel.h"
#endif
#include "fuelcen.h"
#include "endlevel.h"
#include "sounds.h"
#include "collide.h"
#include "lighting.h"
#include "newdemo.h"
#include "player.h"
#include "weapon.h"
#include "newmenu.h"
#include "gauges.h"
#include "multi.h"
#ifdef __ANDROID__
#include "net/rejoin_diagnostics.h"
#endif
#include "menu.h"
#include "args.h"
#include "text.h"
#include "piggy.h"
#include "switch.h"
#include "gameseq.h"
#include "playsave.h"
#include "timer.h"
#include "d1_in_d2/d1_in_d2_ai.h"
#include "object_decode_context.h"
#include "d1_in_d2/d1_in_d2_semantics.h"
#include "homing_compat.h"
#include "d1_in_d2/d1_in_d2_weapons.h"
#include "input_demo_hooks.h"
#include "render_gameplay_view.h"
#include "route_confirmation.h"
#include "input_demo_energy_trace.h"
#include "input_demo_recorder.h"
#include "input_demo_replay.h"
#include "input_demo_debug_logging.h"
#include "input_demo_rng_trace.h"
#include "interp.h"
#ifdef __ANDROID__
#include "android_profile.h"
#include "android_render_fov.h"
#include "android_screen_advance.h"
#include "coop/coop_powerup_duplication.h"
#include "escort.h"
#endif
#ifdef EDITOR
#include "editor/editor.h"
#endif

#ifdef DXX_PUMO_CONTACT_DEVELOPER_PROBE
static void (*xl_weapon_lifecycle_observer)(const xl_weapon_lifecycle_sample *);
void xl_weapon_lifecycle_set_observer(void (*observer)(const xl_weapon_lifecycle_sample *))
{
	xl_weapon_lifecycle_observer = observer;
}
void xl_weapon_lifecycle_emit(int kind, int object_num, int source_object)
{
	if (!xl_weapon_lifecycle_observer || object_num < 0 || object_num > Highest_object_index) return;
	const object *weapon = &Objects[object_num];
	if (weapon->type != OBJ_WEAPON) return;
	xl_weapon_lifecycle_sample sample = { 0 };
	sample.kind = kind;
	sample.level = Current_level_num;
	sample.object = object_num;
	sample.signature = weapon->signature;
	sample.weapon_id = weapon->id;
	sample.segment = weapon->segnum;
	sample.position[0] = weapon->pos.x;
	sample.position[1] = weapon->pos.y;
	sample.position[2] = weapon->pos.z;
	sample.radius = weapon->size;
	sample.movement_type = weapon->movement_type;
	sample.flags = weapon->flags;
	sample.lifeleft = weapon->lifeleft;
	sample.parent_type = weapon->ctype.laser_info.parent_type;
	sample.parent_object = weapon->ctype.laser_info.parent_num;
	sample.parent_signature = weapon->ctype.laser_info.parent_signature;
	sample.source_object = source_object;
	sample.source_signature = source_object >= 0 && source_object <= Highest_object_index ? Objects[source_object].signature : -1;
	sample.game_time_raw = GameTime64;
	sample.creation_time_raw = weapon->ctype.laser_info.creation_time;
	xl_weapon_lifecycle_observer(&sample);
}
#endif

void obj_detach_all(object *parent);
void obj_detach_one(object *sub);

/*
 *  Global variables
 */

ubyte CollisionResult[MAX_OBJECT_TYPES][MAX_OBJECT_TYPES];

object *ConsoleObject;					//the object that is the player

static short free_obj_list[MAX_OBJECTS];
static int object_cleanup_active;
static int object_signature_seed = 0;



//Data for objects

// -- Object stuff

//info on the various types of objects
#ifndef NDEBUG
object	Object_minus_one;
#endif

object Objects[MAX_OBJECTS];
int num_objects=0;
int Highest_object_index=0;
int Highest_ever_object_index=0;

static int input_demo_allocator_probe_active(void)
{
	return input_demo_recorder_is_active() || input_demo_replay_is_loaded();
}

static int input_demo_current_move_objnum = -1;
static int input_demo_current_move_signature = -1;
static int input_demo_current_move_type = -1;
static int input_demo_current_move_id = -1;
static int input_demo_current_move_segnum = -1;
static int input_demo_current_move_control_type = -1;

static void input_demo_log_allocator_event(const char *step, int objnum,
	object *objp, int type, int id, int signature, int segnum, int flags)
{
	char message[384];
	const int free0 = (num_objects < object_capacity()) ? free_obj_list[num_objects] : -1;
	const int free1 = (num_objects + 1 < object_capacity()) ? free_obj_list[num_objects + 1] : -1;
	const int free2 = (num_objects + 2 < object_capacity()) ? free_obj_list[num_objects + 2] : -1;
	const int free3 = (num_objects + 3 < object_capacity()) ? free_obj_list[num_objects + 3] : -1;

	if (!step || !input_demo_allocator_probe_active())
		return;

	snprintf(message, sizeof(message),
		"step=%s slot=%d type=%d id=%d sig=%d seg=%d flags=0x%x num=%d highest=%d sig_seed=%d free0=%d free1=%d free2=%d free3=%d ctx_obj=%d ctx_sig=%d ctx_type=%d ctx_id=%d ctx_seg=%d ctx_control=%d",
		step,
		objnum,
		type,
		id,
		signature,
		segnum,
		flags,
		num_objects,
		Highest_object_index,
		object_signature_seed,
		free0,
		free1,
		free2,
		free3,
		input_demo_current_move_objnum,
		input_demo_current_move_signature,
		input_demo_current_move_type,
		input_demo_current_move_id,
		input_demo_current_move_segnum,
		input_demo_current_move_control_type);
	message[sizeof(message) - 1] = 0;
	input_demo_append_replay_probe_message("allocator", objp, message);
}

static void input_demo_log_small_fireball_event(const char *step,
	object *source_obj, int sound_flag, fix size_scale, fix size,
	int segnum, const vms_vector *pos, object *spawned_obj)
{
	char message[512];

	if (!step || !source_obj || !pos || !input_demo_allocator_probe_active())
		return;

	snprintf(message, sizeof(message),
		"step=%s source=%d/%d/%d/%d/%d flags=0x%x sound=%d size_scale=%d size=%d seg=%d pos=(%d,%d,%d) spawned=%d/%d/%d/%d/%d",
		step,
		(int)(source_obj - Objects),
		source_obj->signature,
		source_obj->type,
		source_obj->id,
		source_obj->segnum,
		source_obj->flags,
		sound_flag,
		size_scale,
		size,
		segnum,
		pos->x,
		pos->y,
		pos->z,
		spawned_obj ? (int)(spawned_obj - Objects) : -1,
		spawned_obj ? spawned_obj->signature : -1,
		spawned_obj ? spawned_obj->type : -1,
		spawned_obj ? spawned_obj->id : -1,
		spawned_obj ? spawned_obj->segnum : -1);
	input_demo_append_replay_probe_message("small_fireball",
		spawned_obj ? spawned_obj : source_obj, message);
}

// grs_bitmap *robot_bms[MAX_ROBOT_BITMAPS];	//all bitmaps for all robots

// int robot_bm_nums[MAX_ROBOT_TYPES];		//starting bitmap num for each robot
// int robot_n_bitmaps[MAX_ROBOT_TYPES];		//how many bitmaps for each robot

// char *robot_names[MAX_ROBOT_TYPES];		//name of each robot

//--unused-- int Num_robot_types=0;

int print_object_info = 0;
//@@int Object_viewer = 0;

//object * Slew_object = NULL;	// Object containing slew object info.

//--unused-- int Player_controller_type = 0;

window_rendered_data Window_rendered_data[MAX_RENDERED_WINDOWS];

#if defined(EDITOR) || !defined(NDEBUG)
char	Object_type_names[MAX_OBJECT_TYPES][9] = {
	"WALL    ",
	"FIREBALL",
	"ROBOT   ",
	"HOSTAGE ",
	"PLAYER  ",
	"WEAPON  ",
	"CAMERA  ",
	"POWERUP ",
	"DEBRIS  ",
	"CNTRLCEN",
	"FLARE   ",
	"CLUTTER ",
	"GHOST   ",
	"LIGHT   ",
	"COOP    ",
	"MARKER  ",
};
#endif

// CED -- Retrohomers variables
static unsigned int homerFrameCount = 0; 
static fix currentHomerFrameTime = F0_0; 
static int doHomerFrame = 0; 
static int originalHoming = 0;
static float idealHomerFPS = 25.0;
static fix idealHomerFrameTime = F1_0/25;

extern int Unused_object_slots;
extern int Debris_object_count;


#ifndef RELEASE
//set viewer object to next object in array
void object_goto_next_viewer()
{
	int i, start_obj = 0;

	start_obj = Viewer - Objects;		//get viewer object number
	
	for (i=0;i<=Highest_object_index;i++) {

		start_obj++;
		if (start_obj > Highest_object_index ) start_obj = 0;

		if (Objects[start_obj].type != OBJ_NONE )	{
			Viewer = &Objects[start_obj];
			return;
		}
	}

	Error( "Couldn't find a viewer object!" );

}

//set viewer object to next object in array
void object_goto_prev_viewer()
{
	int i, start_obj = 0;

	start_obj = Viewer - Objects;		//get viewer object number
	
	for (i=0; i<=Highest_object_index; i++) {

		start_obj--;
		if (start_obj < 0 ) start_obj = Highest_object_index;

		if (Objects[start_obj].type != OBJ_NONE )	{
			Viewer = &Objects[start_obj];
			return;
		}
	}

	Error( "Couldn't find a viewer object!" );

}
#endif

object *obj_find_first_of_type (int type)
{
	int i;

	for (i=0;i<=Highest_object_index;i++)
		if (Objects[i].type==type)
			return (&Objects[i]);
	return ((object *)NULL);
}

int obj_return_num_of_type (int type)
{
	int i,count=0;

	for (i=0;i<=Highest_object_index;i++)
		if (Objects[i].type==type)
			count++;
	return (count);
}
int obj_return_num_of_typeid (int type,int id)
{
	int i,count=0;

	for (i=0;i<=Highest_object_index;i++)
		if (Objects[i].type==type && Objects[i].id==id)
			count++;
	return (count);
}

//draw an object that has one bitmap & doesn't rotate
void draw_object_blob(object *obj,bitmap_index bmi)
{
	grs_bitmap * bm = &GameBitmaps[bmi.index];
	vms_vector pos = obj->pos;

	PIGGY_PAGE_IN( bmi );

	// draw these with slight offset to viewer preventing too much ugly clipping
	if ( obj->type == OBJ_FIREBALL && obj->id == VCLIP_VOLATILE_WALL_HIT )
	{
		vms_vector offs_vec;
		vm_vec_normalized_dir_quick(&offs_vec,&Viewer->pos,&obj->pos);
		vm_vec_scale_add2(&pos,&offs_vec,F1_0);
	}

#ifdef OGL
	if( (Game_mode & GM_MULTI) && 
		Netgame.DarkSmartBlobs &&
		obj->type == OBJ_WEAPON && 
		obj->id == PLAYER_SMART_HOMING_ID &&
		obj->ctype.laser_info.parent_num == Players[Player_num].objnum) {

#ifdef OGL
		g3_draw_bitmap_colorwarp(&pos,fixmuldiv(obj->size,bm->bm_w,bm->bm_h),obj->size,bm, 0.0, 0.4, 0.0);
#else
		// Color warping not implemented in software renderer
		g3_draw_bitmap(&pos, fixmuldiv(obj->size, bm->bm_w, bm->bm_h), obj->size, bm);
#endif

	} else
#endif
	{
		if (bm->bm_w > bm->bm_h)
			g3_draw_bitmap(&pos,obj->size,fixmuldiv(obj->size,bm->bm_h,bm->bm_w),bm);
		
		else
			g3_draw_bitmap(&pos,fixmuldiv(obj->size,bm->bm_w,bm->bm_h),obj->size,bm);
			

	}
}

//draw an object that is a texture-mapped rod
void draw_object_tmap_rod(object *obj,bitmap_index bitmapi,int lighted)
{
	grs_bitmap * bitmap = &GameBitmaps[bitmapi.index];
	g3s_lrgb light;

	vms_vector delta,top_v,bot_v;
	g3s_point top_p,bot_p;

	PIGGY_PAGE_IN(bitmapi);

	bitmap->bm_handle = bitmapi.index;

	vm_vec_copy_scale(&delta,&obj->orient.uvec,obj->size);

	vm_vec_add(&top_v,&obj->pos,&delta);
	vm_vec_sub(&bot_v,&obj->pos,&delta);

	g3_rotate_point(&top_p,&top_v);
	g3_rotate_point(&bot_p,&bot_v);

	if (lighted)
	{
		light = compute_object_light(obj,&top_p.p3_vec);
	}
	else
	{
		light.r = light.g = light.b = f1_0;
	}

	g3_draw_rod_tmap(bitmap,&bot_p,obj->size,&top_p,obj->size,light);
}

int	Linear_tmap_polygon_objects = 1;

extern fix Max_thrust;

//used for robot engine glow
#define MAX_VELOCITY i2f(50)

//what darkening level to use when cloaked
#define CLOAKED_FADE_LEVEL		28

#define	CLOAK_FADEIN_DURATION_PLAYER	F2_0
#define	CLOAK_FADEOUT_DURATION_PLAYER	F2_0

#define	CLOAK_FADEIN_DURATION_ROBOT	F1_0
#define	CLOAK_FADEOUT_DURATION_ROBOT	F1_0

//do special cloaked render
void draw_cloaked_object(object *obj,g3s_lrgb light,fix *glow,fix64 cloak_start_time,fix64 cloak_end_time)
{
	fix cloak_delta_time,total_cloaked_time;
	fix light_scale=F1_0;
	int cloak_value=0;
	int fading=0;		//if true, fading, else cloaking
	fix	Cloak_fadein_duration=F1_0;
	fix	Cloak_fadeout_duration=F1_0;


	total_cloaked_time = cloak_end_time-cloak_start_time;

	switch (obj->type) {
		case OBJ_PLAYER:
			Cloak_fadein_duration = CLOAK_FADEIN_DURATION_PLAYER;
			Cloak_fadeout_duration = CLOAK_FADEOUT_DURATION_PLAYER;
			break;
		case OBJ_ROBOT:
			Cloak_fadein_duration = CLOAK_FADEIN_DURATION_ROBOT;
			Cloak_fadeout_duration = CLOAK_FADEOUT_DURATION_ROBOT;
			break;
		default:
			Int3();		//	Contact Mike: Unexpected object type in draw_cloaked_object.
	}

	cloak_delta_time = GameTime64 - cloak_start_time;

	if (cloak_delta_time < Cloak_fadein_duration/2) {

		light_scale = fixdiv(Cloak_fadein_duration/2 - cloak_delta_time,Cloak_fadein_duration/2);
		fading = 1;

	}
	else if (cloak_delta_time < Cloak_fadein_duration) {

		cloak_value = f2i(fixdiv(cloak_delta_time - Cloak_fadein_duration/2,Cloak_fadein_duration/2) * CLOAKED_FADE_LEVEL);

	} else if (GameTime64 < cloak_end_time-Cloak_fadeout_duration) {
		static int cloak_delta=0,cloak_dir=1;
		static fix cloak_timer=0;

		//note, if more than one cloaked object is visible at once, the
		//pulse rate will change!

		cloak_timer -= FrameTime;
		while (cloak_timer < 0) {

			cloak_timer += Cloak_fadeout_duration/12;

			cloak_delta += cloak_dir;

			if (cloak_delta==0 || cloak_delta==4)
				cloak_dir = -cloak_dir;
		}

		cloak_value = CLOAKED_FADE_LEVEL - cloak_delta;
	
	} else if (GameTime64 < cloak_end_time-Cloak_fadeout_duration/2) {

		cloak_value = f2i(fixdiv(total_cloaked_time - Cloak_fadeout_duration/2 - cloak_delta_time,Cloak_fadeout_duration/2) * CLOAKED_FADE_LEVEL);

	} else {

		light_scale = fixdiv(Cloak_fadeout_duration/2 - (total_cloaked_time - cloak_delta_time),Cloak_fadeout_duration/2);
		fading = 1;
	}


	if (fading) {
		fix save_glow;
		g3s_lrgb new_light;
		bitmap_index * alt_textures = NULL;

#ifdef NETWORK
		if ( obj->rtype.pobj_info.alt_textures > 0 )
			alt_textures = multi_player_textures[obj->rtype.pobj_info.alt_textures-1];
#endif

		new_light.r = fixmul(light.r,light_scale);
		new_light.g = fixmul(light.g,light_scale);
		new_light.b = fixmul(light.b,light_scale);
		save_glow = glow[0];
		glow[0] = fixmul(glow[0],light_scale);
		draw_polygon_model(&obj->pos,
				   &obj->orient,
				   (vms_angvec *)&obj->rtype.pobj_info.anim_angles,
				   obj->rtype.pobj_info.model_num,obj->rtype.pobj_info.subobj_flags,
				   new_light,
				   glow,
				   alt_textures );
		glow[0] = save_glow;
	}
	else {
		gr_settransblend(cloak_value, GR_BLEND_NORMAL);
		gr_setcolor(BM_XRGB(0,0,0));	//set to black (matters for s3)
		g3_set_special_render(draw_tmap_flat,NULL,NULL);		//use special flat drawer
		draw_polygon_model(&obj->pos,
				   &obj->orient,
				   (vms_angvec *)&obj->rtype.pobj_info.anim_angles,
				   obj->rtype.pobj_info.model_num,obj->rtype.pobj_info.subobj_flags,
				   light,
				   glow,
				   NULL );
		g3_set_special_render(NULL,NULL,NULL);
		gr_settransblend(GR_FADE_OFF, GR_BLEND_NORMAL);
	}

}

//draw an object which renders as a polygon model
void draw_polygon_object(object *obj)
{
	g3s_lrgb light;
	int	imsave;
	fix engine_glow_value[2];		//element 0 is for engine glow, 1 for headlight

	light = compute_object_light(obj,NULL);

	//	If option set for bright players in netgame, brighten them!
#ifdef NETWORK
	if ((Newdemo_state == ND_STATE_PLAYBACK ? Newdemo_game_mode : Game_mode) & GM_MULTI)
		if (Netgame.BrightPlayers)
			light.r = light.g = light.b = F1_0*2;
#endif

	//make robots brighter according to robot glow field
	if (obj->type == OBJ_ROBOT)
	{
		light.r += (Robot_info[obj->id].glow<<12); //convert 4:4 to 16:16
		light.g += (Robot_info[obj->id].glow<<12); //convert 4:4 to 16:16
		light.b += (Robot_info[obj->id].glow<<12); //convert 4:4 to 16:16
	}

	if (obj->type == OBJ_WEAPON)
	{
		if (obj->id == FLARE_ID)
		{
			light.r += F1_0*2;
			light.g += F1_0*2;
			light.b += F1_0*2;
		}
	}

	if (obj->type == OBJ_MARKER)
	{
 		light.r += F1_0*2;
		light.g += F1_0*2;
		light.b += F1_0*2;
	}


	imsave = Interpolation_method;
	if (Linear_tmap_polygon_objects)
		Interpolation_method = 1;

	//set engine glow value
	engine_glow_value[0] = f1_0/5;
	if (obj->movement_type == MT_PHYSICS) {

		if (obj->mtype.phys_info.flags & PF_USES_THRUST && obj->type==OBJ_PLAYER && obj->id==Player_num) {
			fix thrust_mag = vm_vec_mag_quick(&obj->mtype.phys_info.thrust);
			engine_glow_value[0] += (fixdiv(thrust_mag,Player_ship->max_thrust)*4)/5;
		}
		else {
			fix speed = vm_vec_mag_quick(&obj->mtype.phys_info.velocity);
			engine_glow_value[0] += (fixdiv(speed,MAX_VELOCITY)*3)/5;
		}
	}

	//set value for player headlight
	if (obj->type == OBJ_PLAYER) {
		if (Players[obj->id].flags & PLAYER_FLAGS_HEADLIGHT && !Endlevel_sequence)
			if (Players[obj->id].flags & PLAYER_FLAGS_HEADLIGHT_ON)
				engine_glow_value[1] = -2;		//draw white!
			else
				engine_glow_value[1] = -1;		//draw normal color (grey)
		else
			engine_glow_value[1] = -3;			//don't draw
	}

	if (obj->rtype.pobj_info.tmap_override != -1) {
		bitmap_index bm_ptrs[MAX_POLYOBJ_TEXTURES];
		const bitmap_index override_bitmap = Textures[obj->rtype.pobj_info.tmap_override];
		int i;

		// A simpler model selected at draw time can use additional texture slots
		for (i=0; i<MAX_POLYOBJ_TEXTURES; i++)
			bm_ptrs[i] = override_bitmap;

		draw_polygon_model(&obj->pos,
				   &obj->orient,
				   (vms_angvec *)&obj->rtype.pobj_info.anim_angles,
				   obj->rtype.pobj_info.model_num,
				   obj->rtype.pobj_info.subobj_flags,
				   light,
				   engine_glow_value,
				   bm_ptrs);
	}
	else {
		if (obj->type==OBJ_PLAYER && (Players[obj->id].flags&PLAYER_FLAGS_CLOAKED))
		{
			draw_cloaked_object(obj,light,engine_glow_value,Players[obj->id].cloak_time,Players[obj->id].cloak_time+CLOAK_TIME_MAX);
		}
		else if ((obj->type == OBJ_ROBOT) && (obj->ctype.ai_info.CLOAKED)) {
			if (Robot_info[obj->id].boss_flag) {
				fix64 start = Boss_cloak_start_time, end = Boss_cloak_end_time;
#ifdef DXX_XL_RUNTIME
				xl_boss_cloak_times(obj - Objects, &start, &end);
#endif
				draw_cloaked_object(obj,light,engine_glow_value, start, end);
			}
			else
				draw_cloaked_object(obj,light,engine_glow_value, GameTime64-F1_0*10, GameTime64+F1_0*10);
		} else {
			bitmap_index * alt_textures = NULL;
	
#ifdef NETWORK
			if ( obj->rtype.pobj_info.alt_textures > 0 )
				alt_textures = multi_player_textures[obj->rtype.pobj_info.alt_textures-1];
#endif

			//	Snipers get bright when they fire.
			if (Ai_local_info[obj-Objects].next_fire < F1_0/8) {
				if (obj->ctype.ai_info.behavior == AIB_SNIPE)
				{
					light.r = 2*light.r + F1_0;
					light.g = 2*light.g + F1_0;
					light.b = 2*light.b + F1_0;
				}
			}

			if (obj->type == OBJ_WEAPON && (Weapon_info[obj->id].model_num_inner > -1 )) {
				fix dist_to_eye = vm_vec_dist_quick(&Viewer->pos, &obj->pos);
				gr_settransblend(GR_FADE_OFF, GR_BLEND_ADDITIVE_A);
				if (dist_to_eye < Simple_model_threshhold_scale * F1_0*2)
					draw_polygon_model(&obj->pos,
							   &obj->orient,
							   (vms_angvec *)&obj->rtype.pobj_info.anim_angles,
							   Weapon_info[obj->id].model_num_inner,
							   obj->rtype.pobj_info.subobj_flags,
							   light,
							   engine_glow_value,
							   alt_textures);
			}

			int observed = is_observer() && Obs_at_distance && obj->type == OBJ_PLAYER && is_observing_player() && Players[Current_obs_player].objnum == obj - Objects;
			if (observed && PlayerCfg.ObsTransparentThirdPerson[get_observer_game_mode()])
				gr_settransblend(CLOAKED_FADE_LEVEL*2/3, GR_BLEND_NORMAL);
			const g3s_lrgb *ambient = NULL;
#ifdef DXX_XL_RUNTIME
			g3s_lrgb room;
			if (obj->type == OBJ_ROBOT && xl_preview_room_light(obj->segnum, &room.r, &room.g, &room.b))
				ambient = &room;
#endif
			draw_polygon_model_ambient(&obj->pos,
					   &obj->orient,
					   (vms_angvec *)&obj->rtype.pobj_info.anim_angles,obj->rtype.pobj_info.model_num,
					   obj->rtype.pobj_info.subobj_flags,
					   light,
					   engine_glow_value,
					   alt_textures, ambient);
			if (observed && PlayerCfg.ObsTransparentThirdPerson[get_observer_game_mode()])
				gr_settransblend(GR_FADE_OFF, GR_BLEND_NORMAL);

#ifndef OGL // in software rendering must draw inner model last
			if (obj->type == OBJ_WEAPON && (Weapon_info[obj->id].model_num_inner > -1 )) {
				fix dist_to_eye = vm_vec_dist_quick(&Viewer->pos, &obj->pos);
				gr_settransblend(GR_FADE_OFF, GR_BLEND_ADDITIVE_A);
				if (dist_to_eye < Simple_model_threshhold_scale * F1_0*2)
					draw_polygon_model(&obj->pos,
							   &obj->orient,
							   (vms_angvec *)&obj->rtype.pobj_info.anim_angles,
							   Weapon_info[obj->id].model_num_inner,
							   obj->rtype.pobj_info.subobj_flags,
							   light,
							   engine_glow_value,
							   alt_textures);
			}
#endif

			if (obj->type == OBJ_WEAPON && (Weapon_info[obj->id].model_num_inner > -1 ))
				gr_settransblend(GR_FADE_OFF, GR_BLEND_NORMAL);
		}
	}

	Interpolation_method = imsave;

}

//------------------------------------------------------------------------------
// These variables are used to keep a list of the 3 closest robots to the viewer.
// The code works like this: Every time render object is called with a polygon model,
// it finds the distance of that robot to the viewer.  If this distance if within 10
// segments of the viewer, it does the following: If there aren't already 3 robots in
// the closet-robots list, it just sticks that object into the list along with its distance.
// If the list already contains 3 robots, then it finds the robot in that list that is
// farthest from the viewer. If that object is farther than the object currently being
// rendered, then the new object takes over that far object's slot.  *Then* after all
// objects are rendered, object_render_targets is called an it draws a target on top
// of all the objects.

//091494: #define MAX_CLOSE_ROBOTS 3
//--unused-- static int Object_draw_lock_boxes = 0;
//091494: static int Object_num_close = 0;
//091494: static object * Object_close_ones[MAX_CLOSE_ROBOTS];
//091494: static fix Object_close_distance[MAX_CLOSE_ROBOTS];

//091494: set_close_objects(object *obj)
//091494: {
//091494: 	fix dist;
//091494:
//091494: 	if ( (obj->type != OBJ_ROBOT) || (Object_draw_lock_boxes==0) )	
//091494: 		return;
//091494:
//091494: 	// The following code keeps a list of the 10 closest robots to the
//091494: 	// viewer.  See comments in front of this function for how this works.
//091494: 	dist = vm_vec_dist( &obj->pos, &Viewer->pos );
//091494: 	if ( dist < i2f(20*10) )	{				
//091494: 		if ( Object_num_close < MAX_CLOSE_ROBOTS )	{
//091494: 			Object_close_ones[Object_num_close] = obj;
//091494: 			Object_close_distance[Object_num_close] = dist;
//091494: 			Object_num_close++;
//091494: 		} else {
//091494: 			int i, farthest_robot;
//091494: 			fix farthest_distance;
//091494: 			// Find the farthest robot in the list
//091494: 			farthest_robot = 0;
//091494: 			farthest_distance = Object_close_distance[0];
//091494: 			for (i=1; i<Object_num_close; i++ )	{
//091494: 				if ( Object_close_distance[i] > farthest_distance )	{
//091494: 					farthest_distance = Object_close_distance[i];
//091494: 					farthest_robot = i;
//091494: 				}
//091494: 			}
//091494: 			// If this object is closer to the viewer than
//091494: 			// the farthest in the list, replace the farthest with this object.
//091494: 			if ( farthest_distance > dist )	{
//091494: 				Object_close_ones[farthest_robot] = obj;
//091494: 				Object_close_distance[farthest_robot] = dist;
//091494: 			}
//091494: 		}
//091494: 	}
//091494: }

int	Player_fired_laser_this_frame=-1;



// -----------------------------------------------------------------------------
// update all robots from gameplay view orientation so warning state does not
// depend on rendering execution
void update_all_robot_location_info_with_view(const vms_vector *viewer_eye, const vms_matrix *view_orient)
{
	int i;
	vms_matrix gameplay_orientation;

	if (Player_fired_laser_this_frame == -1)
		return;

	/* Original warning coordinates used the scaled g3 matrix, not raw axes */
	render_gameplay_view_orientation(&gameplay_orientation, view_orient);

	for (i = 0; i <= Highest_object_index; i++) {
		object *obj = &Objects[i];
		vms_vector vec_to_obj;
		fix view_x, view_y, view_z;
		int prev_danger_obj;
		int prev_danger_sig;
		int near_center;

		if ((obj->type != OBJ_ROBOT) || (obj->render_type != RT_POLYOBJ))
			continue;

		prev_danger_obj = obj->ctype.ai_info.danger_laser_num;
		prev_danger_sig = obj->ctype.ai_info.danger_laser_signature;

		vm_vec_sub(&vec_to_obj, &obj->pos, viewer_eye);
		view_x = vm_vec_dot(&vec_to_obj, &gameplay_orientation.rvec);
		view_y = vm_vec_dot(&vec_to_obj, &gameplay_orientation.uvec);
		view_z = vm_vec_dot(&vec_to_obj, &gameplay_orientation.fvec);

		if (view_z <= 0) {
			input_demo_debug_log_warning_probe("headless_view", (void *)obj, (int)view_x, (int)view_y, (int)view_z, 0, prev_danger_obj, prev_danger_sig);
			continue;
		}

		near_center = (abs(view_x) < F1_0*4) && (abs(view_y) < F1_0*4);
		if (near_center) {
			obj->ctype.ai_info.danger_laser_num = Player_fired_laser_this_frame;
			obj->ctype.ai_info.danger_laser_signature = Objects[Player_fired_laser_this_frame].signature;
		}

		input_demo_debug_log_warning_probe("headless_view", (void *)obj, (int)view_x, (int)view_y, (int)view_z, near_center, prev_danger_obj, prev_danger_sig);
	}
}

//	------------------------------------------------------------------------------------------------------------------
static void make_random_vector_fx(vms_vector *vec)
{
	// FX RNG: cosmetic effect offsets and death-camera wall avoidance
	vec->x = (d_rand_fx() - 16384) | 1;
	vec->y = d_rand_fx() - 16384;
	vec->z = d_rand_fx() - 16384;

	vm_vec_normalize_quick(vec);
}

void create_small_fireball_on_object(object *objp, fix size_scale, int sound_flag)
{
	fix			size;
	vms_vector	pos, rand_vec;
	int			segnum;

	// SIM RNG: retain original geometry, admission and world-update draw order; crackle stays FX
	pos = objp->pos;
	make_random_vector(&rand_vec);

	vm_vec_scale(&rand_vec, objp->size/2);

	vm_vec_add2(&pos, &rand_vec);

	size = d1_in_d2_small_fireball_size(objp, size_scale, d_rand());

	segnum = find_point_seg(&pos, objp->segnum);
	if (segnum != -1) {
		object *expl_obj;
		expl_obj = object_create_explosion(segnum, &pos, size, VCLIP_SMALL_EXPLOSION);
		if (!expl_obj) {
			input_demo_log_small_fireball_event("create_failed", objp,
				sound_flag, size_scale, size, segnum, &pos, NULL);
			return;
		}
		input_demo_log_small_fireball_event("create", objp, sound_flag,
			size_scale, size, segnum, &pos, expl_obj);
		obj_attach(objp,expl_obj);
		if (d_rand_fx() < 8192) {
			fix	vol = F1_0/2;
			if (objp->type == OBJ_ROBOT)
				vol *= 2;
			if (sound_flag)
				digi_link_sound_to_object(SOUND_EXPLODING_WALL, objp-Objects, 0, vol);
		}
	}
}

//	------------------------------------------------------------------------------------------------------------------
void create_vclip_on_object(object *objp, fix size_scale, int vclip_num)
{
	fix			size;
	vms_vector	pos, rand_vec;
	int			segnum;

	// FX RNG: graphics only, this only varies attached vclip placement and size
	pos = objp->pos;
	make_random_vector_fx(&rand_vec);

	vm_vec_scale(&rand_vec, objp->size/2);

	vm_vec_add2(&pos, &rand_vec);

	size = fixmul(size_scale, F1_0 + d_rand_fx()*4);

	segnum = find_point_seg(&pos, objp->segnum);
	if (segnum != -1) {
		object *expl_obj;
		expl_obj = object_create_explosion(segnum, &pos, size, vclip_num);
		if (!expl_obj)
			return;

		expl_obj->movement_type = MT_PHYSICS;
		expl_obj->mtype.phys_info.velocity.x = objp->mtype.phys_info.velocity.x/2;
		expl_obj->mtype.phys_info.velocity.y = objp->mtype.phys_info.velocity.y/2;
		expl_obj->mtype.phys_info.velocity.z = objp->mtype.phys_info.velocity.z/2;
	}
}

// -- mk, 02/05/95 -- #define	VCLIP_INVULNERABILITY_EFFECT	VCLIP_SMALL_EXPLOSION
// -- mk, 02/05/95 --
// -- mk, 02/05/95 -- // -----------------------------------------------------------------------------
// -- mk, 02/05/95 -- void do_player_invulnerability_effect(object *objp)
// -- mk, 02/05/95 -- {
// -- mk, 02/05/95 -- 	if (d_rand() < FrameTime*8) {
// -- mk, 02/05/95 -- 		create_vclip_on_object(objp, F1_0, VCLIP_INVULNERABILITY_EFFECT);
// -- mk, 02/05/95 -- 	}
// -- mk, 02/05/95 -- }

// -----------------------------------------------------------------------------
//	Render an object.  Calls one of several routines based on type
void render_object(object *obj)
{
	int mld_save;
#ifdef __ANDROID__
	long long profile_start_us;
	int profile_model_num;

	if (coop_powerup_duplication_hide(obj))
		return;
#endif

	/* Flyout peers are rendered separately on their timed cinematic tracks */
	if (Endlevel_sequence && obj->type == OBJ_PLAYER && obj != ConsoleObject)
		return;

	if ( obj == Viewer )
		return;

	// Don't draw a player if we are observing them in first person.
	if (is_observer() && !Obs_at_distance && obj->type == OBJ_PLAYER && is_observing_player() && Players[Current_obs_player].objnum == obj - Objects) {
		return;
	}

	if ( obj->type==OBJ_NONE )
	{
		#ifndef NDEBUG
		Int3();
		#endif
		return;
	}

#ifdef ANDROID
	if (android_render_cpu_visibility_only()) {
		android_render_record_visible_object(obj);
		return;
	}
#endif
#ifdef DXX_XL_RUNTIME
	if (xl_transparency_object((int)(obj - Objects))) return;
#endif
	mld_save = Max_linear_depth;
	Max_linear_depth = Max_linear_depth_objects;
#ifdef __ANDROID__
	profile_start_us = android_profile_object_begin();
	profile_model_num =
	    (obj->render_type == RT_POLYOBJ || obj->render_type == RT_MORPH) ?
	        obj->rtype.pobj_info.model_num :
	        -1;
#endif

	switch (obj->render_type)
	{
		case RT_NONE:
			break; //doesn't render, like the player

		case RT_POLYOBJ:
			if ( PlayerCfg.AlphaEffects && obj->type == OBJ_MARKER ) // set nice transparency/blending for certrain objects
				gr_settransblend( 10, GR_BLEND_ADDITIVE_A );

			draw_polygon_object(obj);
			break;

		case RT_MORPH:
			draw_morph_object(obj);
			break;

		case RT_THRUSTER:
		case RT_FIREBALL:
			if ( PlayerCfg.AlphaEffects ) // set nice transparency/blending for certrain objects
				gr_settransblend( GR_FADE_OFF, GR_BLEND_ADDITIVE_C );

			draw_fireball(obj);
			break;

		case RT_WEAPON_VCLIP:
			if ( PlayerCfg.AlphaEffects && !is_proximity_bomb_or_smart_mine(obj->id)) // set nice transparency/blending for certain objects
				gr_settransblend( 7, GR_BLEND_ADDITIVE_A );

			draw_weapon_vclip(obj);
			break;

		case RT_HOSTAGE:
			draw_hostage(obj);
			break;

		case RT_POWERUP:
			if ( PlayerCfg.AlphaEffects ) // set nice transparency/blending for certrain objects
				switch ( obj->id )
				{
					case POW_EXTRA_LIFE:
					case POW_ENERGY:
					case POW_SHIELD_BOOST:
					case POW_CLOAK:
					case POW_INVULNERABILITY:
					case POW_HOARD_ORB:
						gr_settransblend( 7, GR_BLEND_ADDITIVE_A );
						break;
				}

			draw_powerup(obj);
			break;

		case RT_LASER:
			if ( PlayerCfg.AlphaEffects ) // set nice transparency/blending for certrain objects
				gr_settransblend( 7, GR_BLEND_ADDITIVE_A );

			Laser_render(obj);
			break;

		default:
			Error("Unknown render_type <%d>",obj->render_type);
	}

	gr_settransblend( GR_FADE_OFF, GR_BLEND_NORMAL ); // revert any transparency/blending setting back to normal

	if (
#ifdef ANDROID
		android_render_records_objects() &&
#endif
		obj->render_type != RT_NONE && Newdemo_state == ND_STATE_RECORDING )
		newdemo_record_render_object(obj);

	Max_linear_depth = mld_save;
#ifdef __ANDROID__
	android_profile_object_end(profile_start_us, (int) (obj - Objects), obj->type,
	                           obj->id, obj->render_type, profile_model_num);
#endif

}

void check_and_fix_matrix(vms_matrix *m);

#define vm_angvec_zero(v) (v)->p=(v)->b=(v)->h=0

void reset_player_object()
{
#ifdef DXX_XL_RUNTIME
	xl_preview_reset_player_thrust();
#endif
	render_reset_gameplay_view_objects();
	int i;

	//Init physics

	vm_vec_zero(&ConsoleObject->mtype.phys_info.velocity);
	vm_vec_zero(&ConsoleObject->mtype.phys_info.thrust);
	vm_vec_zero(&ConsoleObject->mtype.phys_info.rotvel);
	vm_vec_zero(&ConsoleObject->mtype.phys_info.rotthrust);
	ConsoleObject->mtype.phys_info.brakes = ConsoleObject->mtype.phys_info.turnroll = 0;
	ConsoleObject->mtype.phys_info.mass = Player_ship->mass;
	ConsoleObject->mtype.phys_info.drag = Player_ship->drag;
	ConsoleObject->mtype.phys_info.flags |= PF_TURNROLL | PF_LEVELLING | PF_WIGGLE | PF_USES_THRUST;

	//Init render info

	ConsoleObject->render_type = is_observer() ? RT_NONE : RT_POLYOBJ;
	ConsoleObject->rtype.pobj_info.model_num = Player_ship->model_num;		//what model is this?
	ConsoleObject->rtype.pobj_info.subobj_flags = 0;		//zero the flags
	ConsoleObject->rtype.pobj_info.tmap_override = -1;		//no tmap override!

	for (i=0;i<MAX_SUBMODELS;i++)
		vm_angvec_zero(&ConsoleObject->rtype.pobj_info.anim_angles[i]);

	// Clear misc

	ConsoleObject->flags = 0;

}


//make object0 the player, setting all relevant fields
void init_player_object()
{
	ConsoleObject->type = OBJ_PLAYER;
	ConsoleObject->id = 0;					//no sub-types for player

	ConsoleObject->signature = 0;			//player has zero, others start at 1

	ConsoleObject->size = Polygon_models[Player_ship->model_num].rad;

	ConsoleObject->control_type = CT_SLEW;			//default is player slewing
	ConsoleObject->movement_type = MT_PHYSICS;		//change this sometime

	ConsoleObject->lifeleft = IMMORTAL_TIME;

	ConsoleObject->attached_obj = -1;

	reset_player_object();

}

//sets up the free list & init player & whatever else
void init_objects()
{
#ifdef DXX_XL_RUNTIME
	xl_object_birth_clear();
	xl_explosion_motion_clear();
	xl_camera_controller_clear();
	xl_projectile_clear();
#endif
	render_reset_gameplay_view_objects();
	int i;

	collide_init();

	for (i=0;i<MAX_OBJECTS;i++) {
		free_obj_list[i] = i;
		Objects[i].type = OBJ_NONE;
		Objects[i].segnum = -1;
	}

	for (unsigned j=0;j<sizeof(Segments)/sizeof(Segments[0]);j++)
		Segments[j].objects = -1;

	ConsoleObject = Viewer = &Objects[0];

	init_player_object();
	obj_link(ConsoleObject-Objects,0);	//put in the world in segment 0

	num_objects = 1;						//just the player
	Highest_object_index = 0;
	object_signature_seed = 0;

	
}

//after calling init_object(), the network code has grabbed specific
//object slots without allocating them.  Go though the objects & build
//the free list, then set the apporpriate globals
void special_reset_objects(void)
{
	render_reset_gameplay_view_objects();
	int i;

	num_objects=object_capacity();

	Highest_object_index = 0;
	Assert(Objects[0].type != OBJ_NONE);		//0 should be used

	for (i=object_capacity();i--;)
		if (Objects[i].type == OBJ_NONE)
			free_obj_list[--num_objects] = i;
		else
			if (i > Highest_object_index)
				Highest_object_index = i;

	object_signature_seed = 0;
	for (i = 0; i <= Highest_object_index; i++)
		if (Objects[i].type != OBJ_NONE && Objects[i].signature > object_signature_seed)
			object_signature_seed = Objects[i].signature;
}

void object_get_runtime_state(object_runtime_state *state)
{
	if (!state)
		return;

	state->num_objects = num_objects;
	state->highest_object_index = Highest_object_index;
	memcpy(state->free_obj_list, free_obj_list, sizeof(free_obj_list));
	state->signature_seed = object_signature_seed;
	state->homer_frame_count = homerFrameCount;
	state->current_homer_frame_time = currentHomerFrameTime;
	state->do_homer_frame = doHomerFrame;
}

static int object_signature_limit(void)
{
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active()) return INT_MAX;
#endif
	return SHRT_MAX;
}

int object_validate_runtime_state(const object_runtime_state *state)
{
	ubyte free_seen[MAX_OBJECTS];
	int highest_live = -1;
	int live_count = 0;
	int i;

	if (!state || state->num_objects < 0 || state->num_objects > object_capacity() ||
	    state->highest_object_index < -1 || state->highest_object_index >= object_capacity() ||
	    state->signature_seed < 0 || state->signature_seed > object_signature_limit() || state->do_homer_frame < 0 || state->do_homer_frame > 1)
		return 0;

	memset(free_seen, 0, sizeof(free_seen));
	for (i = 0; i < object_capacity(); i++) {
		if (Objects[i].type != OBJ_NONE) {
			live_count++;
			highest_live = i;
		}
	}
	if (state->num_objects != live_count || state->highest_object_index != highest_live)
		return 0;
	for (i = state->num_objects; i < object_capacity(); i++) {
		int objnum = state->free_obj_list[i];
		if (objnum < 0 || objnum >= object_capacity() || free_seen[objnum] ||
		    Objects[objnum].type != OBJ_NONE)
			return 0;
		free_seen[objnum] = 1;
	}
	for (i = 0; i < object_capacity(); i++)
		if ((Objects[i].type == OBJ_NONE) != (free_seen[i] != 0))
			return 0;
	return 1;
}

void object_set_runtime_state(const object_runtime_state *state)
{
	int i;

	if (!state)
		return;

	num_objects = state->num_objects;
	Highest_object_index = state->highest_object_index;
	if (Highest_object_index > Highest_ever_object_index)
		Highest_ever_object_index = Highest_object_index;
	memcpy(free_obj_list, state->free_obj_list, (size_t)object_capacity() * sizeof(free_obj_list[0]));
	for (i = object_capacity(); i < MAX_OBJECTS; ++i)
		free_obj_list[i] = i;
	object_signature_seed = state->signature_seed < 0 ? 0 : state->signature_seed;
	homerFrameCount = state->homer_frame_count;
	currentHomerFrameTime = state->current_homer_frame_time;
	doHomerFrame = state->do_homer_frame;

	Debris_object_count = 0;
	Unused_object_slots = 0;
	for (i = 0; i <= Highest_object_index; i++) {
		if (Objects[i].type == OBJ_DEBRIS)
			Debris_object_count++;
		if (Objects[i].type == OBJ_NONE)
			Unused_object_slots++;
	}
}

#ifndef NDEBUG
int is_object_in_seg( int segnum, int objn )
{
	int objnum, count = 0;

	for (objnum=Segments[segnum].objects;objnum!=-1;objnum=Objects[objnum].next)	{
		if ( count > MAX_OBJECTS ) 	{
			Int3();
			return count;
		}
		if ( objnum==objn ) count++;
	}
	 return count;
}

int search_all_segments_for_object( int objnum )
{
	int i;
	int count = 0;

	for (i=0; i<=Highest_segment_index; i++) {
		count += is_object_in_seg( i, objnum );
	}
	return count;
}

void johns_obj_unlink(int segnum, int objnum)
{
	object  *obj = &Objects[objnum];
	segment *seg = &Segments[segnum];

	Assert(objnum != -1);

	if (obj->prev == -1)
		seg->objects = obj->next;
	else
		Objects[obj->prev].next = obj->next;

	if (obj->next != -1) Objects[obj->next].prev = obj->prev;
}

void remove_incorrect_objects()
{
	int segnum, objnum, count;

	for (segnum=0; segnum <= Highest_segment_index; segnum++) {
		count = 0;
		for (objnum=Segments[segnum].objects;objnum!=-1;objnum=Objects[objnum].next)	{
			count++;
			#ifndef NDEBUG
			if ( count > MAX_OBJECTS )	{
				Int3();
			}
			#endif
			if (Objects[objnum].segnum != segnum )	{
				#ifndef NDEBUG
				Int3();
				#endif
				johns_obj_unlink(segnum,objnum);
			}
		}
	}
}

void remove_all_objects_but( int segnum, int objnum )
{
	int i;

	for (i=0; i<=Highest_segment_index; i++) {
		if (segnum != i )	{
			if (is_object_in_seg( i, objnum ))	{
				johns_obj_unlink( i, objnum );
			}
		}
	}
}

int check_duplicate_objects()
{
	int i, count=0;
	
	for (i=0;i<=Highest_object_index;i++) {
		if ( Objects[i].type != OBJ_NONE )	{
			count = search_all_segments_for_object( i );
			if ( count > 1 )	{
				#ifndef NDEBUG
				Int3();
				#endif
				remove_all_objects_but( Objects[i].segnum,  i );
				return count;
			}
		}
	}
	return count;
}

void list_seg_objects( int segnum )
{
	int objnum, count = 0;

	for (objnum=Segments[segnum].objects;objnum!=-1;objnum=Objects[objnum].next)	{
		count++;
		if ( count > MAX_OBJECTS ) 	{
			Int3();
			return;
		}
	}
	return;

}
#endif

//link the object into the list for its segment
static void obj_link_from(int objnum, int segnum, int previous_seg)
{
	object *obj = &Objects[objnum];

	Assert(objnum != -1);

	Assert(obj->segnum == -1);

	Assert(segnum>=0 && segnum<=Highest_segment_index);

	obj->segnum = segnum;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	/* Any watched request, including a numbered marker, can lose its
	 * return path when the player crosses a one-way connection. */
	if (obj == ConsoleObject ||
	    ((Escort_special_goal == ESCORT_GOAL_ENERGYCEN || Escort_special_goal == ESCORT_GOAL_HOSTAGE ||
	      Escort_special_goal == ESCORT_GOAL_SHIELD || Escort_special_goal == ESCORT_GOAL_ENERGY) &&
	     (obj->type == OBJ_POWERUP || obj->type == OBJ_ROBOT || obj->type == OBJ_HOSTAGE)))
		escort_route_note_object_source(objnum, previous_seg);
#else
	(void) previous_seg;
#endif
	
	if (Segments[segnum].objects != objnum)
		obj->next = Segments[segnum].objects;

	obj->prev = -1;

	Segments[segnum].objects = objnum;

	if (obj->next != -1) Objects[obj->next].prev = objnum;
	
	//list_seg_objects( segnum );
	//check_duplicate_objects();

	Assert(Objects[0].next != 0);
	if (Objects[0].next == 0)
		Objects[0].next = -1;

	Assert(Objects[0].prev != 0);
	if (Objects[0].prev == 0)
		Objects[0].prev = -1;
}

void obj_link(int objnum, int segnum)
{
	obj_link_from(objnum, segnum, -1);
}

void obj_unlink(int objnum)
{
	object  *obj = &Objects[objnum];
	segment *seg = &Segments[obj->segnum];

	Assert(objnum != -1);

	if (obj->prev == -1)
		seg->objects = obj->next;
	else
		Objects[obj->prev].next = obj->next;

	if (obj->next != -1) Objects[obj->next].prev = obj->prev;

	obj->segnum = -1;

	Assert(Objects[0].next != 0);
	Assert(Objects[0].prev != 0);
}

/* A fresh authored level replaces every object, including signature identity */
void object_clear_level_objects(void)
{
	int i;
	object_signature_seed = 0;
	for (i = 0; i < MAX_OBJECTS; ++i) {
		Objects[i].type = OBJ_NONE;
		Objects[i].signature = 0;
	}
}

// Returns a new, unique signature for a new object
int obj_get_signature()
{
	int free = 0, i = 0;

	while (!free)
	{
		free = 1;
		object_signature_seed = object_signature_seed >= object_signature_limit() ? 0 : object_signature_seed + 1;
		for (i = 0; i < object_capacity(); i++)
		{
			if ((object_signature_seed == Objects[i].signature) && (Objects[i].type != OBJ_NONE))
			{
				free = 0;
			}
		}
	}

	return object_signature_seed;
}

int Debris_object_count=0;

int	Unused_object_slots;

//returns the number of a free object, updating Highest_object_index.
//Generally, obj_create() should be called to get an object, since it
//fills in important fields and does the linking.
//returns -1 if no free objects
int obj_allocate(void)
{
	int objnum;
#ifdef DXX_XL_RUNTIME
	if (!object_cleanup_active && xl_level_extensions_active() && num_objects >= object_capacity() - 2) {
		xl_object_reclaim(object_capacity() - 10);
		obj_delete_all_that_should_be_dead();
	}
#endif

	if ( num_objects >= object_capacity() ) {
		return -1;
	}

	objnum = free_obj_list[num_objects++];
#ifdef DXX_XL_RUNTIME
	xl_projectile_forget(objnum);
#endif

	if (objnum > Highest_object_index) {
		Highest_object_index = objnum;
		if (Highest_object_index > Highest_ever_object_index)
			Highest_ever_object_index = Highest_object_index;
	}

{
int	i;
Unused_object_slots=0;
for (i=0; i<=Highest_object_index; i++)
	if (Objects[i].type == OBJ_NONE)
		Unused_object_slots++;
}
	return objnum;
}

//frees up an object.  Generally, obj_delete() should be called to get
//rid of an object.  This function deallocates the object entry after
//the object has been unlinked
void obj_free(int objnum)
{
#ifdef __ANDROID__
	if (num_objects <= 1 && (Game_mode & GM_MULTI_COOP)) {
		REJOIN_LOG("allocator_low obj=%d allocated=%d", objnum, num_objects);
		rejoin_diag_world("obj_free");
	}
#endif
	free_obj_list[--num_objects] = objnum;
	Assert(num_objects >= 0);

	if (objnum == Highest_object_index)
		while (Objects[--Highest_object_index].type == OBJ_NONE);
}

//-----------------------------------------------------------------------------
//	Scan the object list, freeing down to num_used objects
//	Returns number of slots freed.
static void free_object_slots(int num_used)
{
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active()) {
		xl_object_reclaim(num_used);
		return;
	}
#endif
	int	i, olind;
	int	obj_list[DXX_CLASSIC_MAX_OBJECTS];
	int	num_already_free, num_to_free;

	olind = 0;
	num_already_free = object_capacity() - Highest_object_index - 1;

	if (object_capacity() - num_already_free < num_used)
		return;

	for (i=0; i<=Highest_object_index; i++) {
		if (Objects[i].flags & OF_SHOULD_BE_DEAD) {
			num_already_free++;
			if (object_capacity() - num_already_free < num_used)
				return;
		} else
			switch (Objects[i].type) {
				case OBJ_NONE:
					num_already_free++;
					if (object_capacity() - num_already_free < num_used)
						return;
					break;
				case OBJ_WALL:
				case OBJ_FLARE:
					Int3();		//	This is curious.  What is an object that is a wall?
					break;
				case OBJ_FIREBALL:
				case OBJ_WEAPON:
				case OBJ_DEBRIS:
					obj_list[olind++] = i;
					break;
				case OBJ_ROBOT:
				case OBJ_HOSTAGE:
				case OBJ_PLAYER:
				case OBJ_CNTRLCEN:
				case OBJ_CLUTTER:
				case OBJ_GHOST:
				case OBJ_LIGHT:
				case OBJ_CAMERA:
				case OBJ_POWERUP:
					break;
			}

	}

	num_to_free = object_capacity() - num_used - num_already_free;

	if (num_to_free > olind) {
		num_to_free = olind;
	}

	for (i=0; i<num_to_free; i++)
		if (Objects[obj_list[i]].type == OBJ_DEBRIS) {
			num_to_free--;
			Objects[obj_list[i]].flags |= OF_SHOULD_BE_DEAD;
		}

	if (!num_to_free)
		return;

	for (i=0; i<num_to_free; i++)
		if (Objects[obj_list[i]].type == OBJ_FIREBALL  &&  Objects[obj_list[i]].ctype.expl_info.delete_objnum==-1) {
			num_to_free--;
			Objects[obj_list[i]].flags |= OF_SHOULD_BE_DEAD;
		}

	if (!num_to_free)
		return;

	for (i=0; i<num_to_free; i++)
		if ((Objects[obj_list[i]].type == OBJ_WEAPON) && (Objects[obj_list[i]].id == FLARE_ID)) {
			num_to_free--;
			Objects[obj_list[i]].flags |= OF_SHOULD_BE_DEAD;
		}

	if (!num_to_free)
		return;

	for (i=0; i<num_to_free; i++)
		if ((Objects[obj_list[i]].type == OBJ_WEAPON) && (Objects[obj_list[i]].id != FLARE_ID)) {
			num_to_free--;
			Objects[obj_list[i]].flags |= OF_SHOULD_BE_DEAD;
		}
}

//-----------------------------------------------------------------------------
//initialize a new object.  adds to the list for the given segment
//note that segnum is really just a suggestion, since this routine actually
//searches for the correct segment
//returns the object number
int obj_create(enum object_type_t type,ubyte id,int segnum,const vms_vector *pos,
				const vms_matrix *orient,fix size,ubyte ctype,ubyte mtype,ubyte rtype)
{
	int objnum;
	object *obj;

	// Some consistency checking. FIXME: Add more debug output here to probably trace all possible occurances back.
	if (segnum < 0 || segnum > Highest_segment_index)
		return -1;

	Assert(ctype <= CT_CNTRLCEN);

	if (type==OBJ_DEBRIS && Debris_object_count>=Max_debris_objects && !PERSISTENT_DEBRIS)
		return -1;

	if (get_seg_masks(pos, segnum, 0, __FILE__, __LINE__).centermask != 0)
		if ((segnum=find_point_seg(pos,segnum))==-1) {
			return -1;		//don't create this object
		}

	// Find next free object
	objnum = obj_allocate();

	if (objnum == -1)		//no free objects
		return -1;

	Assert(Objects[objnum].type == OBJ_NONE);		//make sure unused

	obj = &Objects[objnum];

	Assert(obj->segnum == -1);

	// Zero out object structure to keep weird bugs from happening
	// in uninitialized fields.
	memset( obj, 0, sizeof(object) );

	obj->signature				= obj_get_signature();
	obj->type 					= type;
	obj->id 						= id;
	obj->last_pos				= *pos;
	obj->pos 					= *pos;
	obj->size 					= size;
	obj->flags 					= 0;
	//@@if (orient != NULL)
	//@@	obj->orient 			= *orient;

	d1_in_d2_initialize_object_orientation(obj, orient);

	obj->control_type 		= ctype;
	obj->movement_type 		= mtype;
	obj->render_type 			= rtype;
	obj->contains_type		= -1;

	obj->lifeleft 				= IMMORTAL_TIME;		//assume immortal
	obj->attached_obj			= -1;

	if (obj->control_type == CT_POWERUP)
		obj->ctype.powerup_info.count = 1;

	// Init physics info for this object
	if (obj->movement_type == MT_PHYSICS) {

		vm_vec_zero(&obj->mtype.phys_info.velocity);
		vm_vec_zero(&obj->mtype.phys_info.thrust);
		vm_vec_zero(&obj->mtype.phys_info.rotvel);
		vm_vec_zero(&obj->mtype.phys_info.rotthrust);

		obj->mtype.phys_info.mass		= 0;
		obj->mtype.phys_info.drag 		= 0;
		obj->mtype.phys_info.brakes	= 0;
		obj->mtype.phys_info.turnroll	= 0;
		obj->mtype.phys_info.flags		= 0;
	}

	if (obj->render_type == RT_POLYOBJ)
		obj->rtype.pobj_info.tmap_override = -1;

	obj->shields 				= 20*F1_0;

	segnum = find_point_seg(pos,segnum);		//find correct segment

	Assert(segnum!=-1);

	obj->segnum = -1;					//set to zero by memset, above
	obj_link(objnum,segnum);

	//	Set (or not) persistent bit in phys_info.
	if (obj->type == OBJ_WEAPON) {
		Assert(obj->control_type == CT_WEAPON);
		obj->mtype.phys_info.flags |= (Weapon_info[obj->id].persistent*PF_PERSISTENT);
		obj->ctype.laser_info.creation_time = GameTime64;
		obj->ctype.laser_info.creation_framecount = homerFrameCount;
		obj->ctype.laser_info.last_hitobj = -1;
		memset(&obj->ctype.laser_info.hitobj_list, 0, sizeof(obj->ctype.laser_info.hitobj_list));
		obj->ctype.laser_info.multiplier = F1_0;
	}

	if (obj->control_type == CT_POWERUP)
		obj->ctype.powerup_info.creation_time = GameTime64;

	if (obj->control_type == CT_EXPLOSION)
		obj->ctype.expl_info.next_attach = obj->ctype.expl_info.prev_attach = obj->ctype.expl_info.attach_parent = -1;

	if (obj->type == OBJ_DEBRIS)
		Debris_object_count++;

	#ifdef DXX_XL_RUNTIME
	xl_object_birth_created(objnum);
	#endif
	input_demo_log_allocator_event("create", objnum, obj, obj->type,
		obj->id, obj->signature, obj->segnum, obj->flags);
#ifdef DXX_PUMO_CONTACT_DEVELOPER_PROBE
	if (type == OBJ_WEAPON) xl_weapon_lifecycle_emit(XL_WEAPON_BIRTH, objnum, -1);
#endif

	return objnum;
}

#ifdef EDITOR
//create a copy of an object. returns new object number
int obj_create_copy(int objnum, vms_vector *new_pos, int newsegnum)
{
	int newobjnum;
	object *obj;

	// Find next free object
	newobjnum = obj_allocate();

	if (newobjnum == -1)
		return -1;

	obj = &Objects[newobjnum];

	*obj = Objects[objnum];

	obj->pos = obj->last_pos = *new_pos;

	obj->next = obj->prev = obj->segnum = -1;

	obj_link(newobjnum,newsegnum);

	obj->signature				= obj_get_signature();

	//we probably should initialize sub-structures here

	return newobjnum;

}
#endif

extern void newdemo_record_guided_end();

//remove object from the world
void obj_delete(int objnum)
{
	int pnum;
	object *obj = &Objects[objnum];
	const int old_type = obj->type;
	const int old_id = obj->id;
	const int old_signature = obj->signature;
	const int old_segnum = obj->segnum;
	const int old_flags = obj->flags;

	Assert(objnum != -1);
	Assert(objnum != 0 );
	Assert(obj->type != OBJ_NONE);
	Assert(obj != ConsoleObject);

#ifdef DXX_PUMO_CONTACT_DEVELOPER_PROBE
	if (obj->type == OBJ_WEAPON) xl_weapon_lifecycle_emit(XL_WEAPON_RETIRE, objnum, -1);
#endif

#ifdef DXX_XL_RUNTIME
	xl_speed_boost_forget(objnum);
	xl_projectile_forget(objnum);
#endif
	input_demo_log_robot_lifecycle_delete(objnum, obj);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	escort_route_notify_object_changed(objnum);
#endif

	if (obj->type==OBJ_WEAPON && obj->id==GUIDEDMISS_ID && obj->ctype.laser_info.parent_type==OBJ_PLAYER)
	{
		pnum=Objects[obj->ctype.laser_info.parent_num].id;

		if (pnum!=Player_num) {
			Guided_missile[pnum]=NULL;
		}
		else if (Newdemo_state==ND_STATE_RECORDING)
			newdemo_record_guided_end();
		
	}

	if (obj == Viewer)		//deleting the viewer?
		Viewer = ConsoleObject;						//..make the player the viewer

	// Stop reactor effects before this slot can be reused for another object
	if (objnum == Dead_controlcen_object_num)
		Dead_controlcen_object_num = -1;

	if (obj->flags & OF_ATTACHED)		//detach this from object
		obj_detach_one(obj);

	if (obj->attached_obj != -1)		//detach all objects from this
		obj_detach_all(obj);

	if (obj->type == OBJ_DEBRIS)
		Debris_object_count--;

	obj_unlink(objnum);

	Assert(Objects[0].next != 0);

	obj->type = OBJ_NONE;		//unused!
	obj->signature = -1;
	obj->segnum=-1;				// zero it!

	obj_free(objnum);
	input_demo_log_allocator_event("delete", objnum, NULL, old_type,
		old_id, old_signature, old_segnum, old_flags);
}

#define	DEATH_SEQUENCE_LENGTH			(F1_0*5)
#define	DEATH_SEQUENCE_EXPLODE_TIME	(F1_0*2)

int		Player_is_dead = 0;			//	If !0, then player is dead, but game continues so he can watch.
object	*Dead_player_camera = NULL;	//	Object index of object watching deader.
object	*Viewer_save;
int		Player_flags_save;
int		Player_exploded = 0;
int		Death_sequence_aborted=0;
int		Player_eggs_dropped=0;
static fix time_dead;
fix		Camera_to_player_dist_goal=F1_0*4;
ubyte		Control_type_save, Render_type_save;

void player_death_get_runtime_state(player_death_runtime_state *state)
{
	state->active = Player_is_dead;
	state->exploded = Player_exploded;
	state->eggs_dropped = Player_eggs_dropped;
	state->aborted = Player_is_dead ? Death_sequence_aborted : 0;
	state->elapsed = Player_is_dead ? time_dead : 0;
	state->saved_flags = Player_is_dead ? Player_flags_save : 0;
	state->saved_control = Player_is_dead ? Control_type_save : 0;
}

//	------------------------------------------------------------------------------------------------------------------
void dead_player_end(void)
{
#ifdef __ANDROID__
	android_screen_advance_end(ANDROID_SCREEN_ADVANCE_DEATH);
#endif
	if (!Player_is_dead)
		return;

	if (Newdemo_state == ND_STATE_RECORDING)
		newdemo_record_restore_cockpit();

	Player_is_dead = 0;
	Player_exploded = 0;
	obj_delete(Dead_player_camera-Objects);
	//Dead_player_camera = NULL;
	select_cockpit(PlayerCfg.PreferredCockpitMode);
	Viewer = Viewer_save;
	ConsoleObject->type = OBJ_PLAYER;
	ConsoleObject->flags = Player_flags_save;

	Assert((Control_type_save == CT_FLYING) || (Control_type_save == CT_SLEW));

	ConsoleObject->control_type = Control_type_save;
	ConsoleObject->render_type = Render_type_save;
	Players[Player_num].flags &= ~PLAYER_FLAGS_INVULNERABLE;
	Player_eggs_dropped = 0;

}

//	------------------------------------------------------------------------------------------------------------------
//	Camera is less than size of player away from
void set_camera_pos(vms_vector *camera_pos, object *objp)
{
	int	count = 0;
	fix	camera_player_dist;
	fix	far_scale;

	camera_player_dist = vm_vec_dist_quick(camera_pos, &objp->pos);

	if (camera_player_dist < Camera_to_player_dist_goal) { //2*objp->size) {
		//	Camera is too close to player object, so move it away.
		vms_vector	player_camera_vec;
		fvi_query	fq;
		fvi_info		hit_data;
		vms_vector	local_p1;

		vm_vec_sub(&player_camera_vec, camera_pos, &objp->pos);
		if ((player_camera_vec.x == 0) && (player_camera_vec.y == 0) && (player_camera_vec.z == 0))
			player_camera_vec.x += F1_0/16;

		hit_data.hit_type = HIT_WALL;
		far_scale = F1_0;

		while ((hit_data.hit_type != HIT_NONE) && (count++ < 6)) {
			vms_vector	closer_p1;
			vm_vec_normalize_quick(&player_camera_vec);
			vm_vec_scale(&player_camera_vec, Camera_to_player_dist_goal);

			fq.p0 = &objp->pos;
			vm_vec_add(&closer_p1, &objp->pos, &player_camera_vec);		//	This is the actual point we want to put the camera at.
			vm_vec_scale(&player_camera_vec, far_scale);						//	...but find a point 50% further away...
			vm_vec_add(&local_p1, &objp->pos, &player_camera_vec);		//	...so we won't have to do as many cuts.

			fq.p1 = &local_p1;
			fq.startseg = objp->segnum;
			fq.rad = 0;
			fq.thisobjnum = objp-Objects;
			fq.ignore_obj_list = NULL;
			fq.flags = 0;
			find_vector_intersection( &fq, &hit_data);

			if (hit_data.hit_type == HIT_NONE) {
				*camera_pos = closer_p1;
			} else {
				make_random_vector_fx(&player_camera_vec);
				far_scale = 3*F1_0/2;
			}
		}
	}
}

extern void drop_player_eggs(object *objp);
extern int get_explosion_vclip(object *obj,int stage);
extern void multi_cap_objects();

extern int previewed_spawn_point;

#ifdef __ANDROID__
void start_player_death_sequence(object *player);
int coop_hold_death_for_travel(void)
{
	if (!coop_travel_defer_death_screen()) return 0;
	/* Countdown expiry calls DoPlayerDead directly, without a kill/drop */
	if (!Player_is_dead) {
		Players[Player_num].shields = -F1_0;
		Players[Player_num].killer_objnum = Players[Player_num].objnum;
		start_player_death_sequence(ConsoleObject);
	}
	android_screen_advance_end(ANDROID_SCREEN_ADVANCE_DEATH);
	return 1;
}

int coop_finish_death_for_travel(void)
{
	if (!(Game_mode & GM_MULTI_COOP) || !game_is_time_paused() ||
	    !coop_travel_settling_players()) return 0;
	if (!Player_is_dead && Players[Player_num].shields <= 0)
		start_player_death_sequence(ConsoleObject);
	if (!Player_is_dead) return !multi_local_death_pending();
	if (multi_local_death_pending()) return 0;
	if (!Dead_player_camera || Dead_player_camera == ConsoleObject) return 0;
	con_printf(CON_NORMAL, "Android co-op travel settles death: player=%d level=%d eggs=%d deaths=%d",
	           Player_num, Current_level_num, Player_eggs_dropped, Players[Player_num].net_killed_total);
	/* The normal early-respawn path drops gear without waiting for the blast */
	if (!Player_eggs_dropped) {
		if (Game_mode & GM_NETWORK) multi_powcap_cap_objects();
		drop_player_eggs(ConsoleObject);
		Player_eggs_dropped = 1;
		multi_send_player_explode(MULTI_PLAYER_EXPLODE);
	}
	Players[Player_num].hostages_on_board = 0;
	/* DoPlayerDead can advance a destroyed mine and reset the caller's pause */
	init_player_stats_new_ship(Player_num);
	Players[Player_num].connected = Netgame.players[Player_num].connected = CONNECT_PLAYING;
	StartLevel(1);
	time_dead = 0;
	Death_sequence_aborted = 0;
	game_flush_inputs();
	return 2;
}
#endif

//	------------------------------------------------------------------------------------------------------------------
void dead_player_frame(void)
{
	vms_vector	fvec;

	int turn_camera = 1;
	#ifdef NETWORK
		if((Game_mode & GM_NETWORK) && (Netgame.SpawnStyle == SPAWN_STYLE_PREVIEW) && Player_exploded) {
			turn_camera = 0;
		}
	#endif

	if (Player_is_dead)
	{
		time_dead += FrameTime;

		//	If unable to create camera at time of death, create now.
		if (Dead_player_camera == Viewer_save) {
			int		objnum;
			object	*player = &Objects[Players[Player_num].objnum];

			objnum = obj_create(OBJ_CAMERA, 0, player->segnum, &player->pos, &player->orient, 0, CT_NONE, MT_NONE, RT_NONE);

			if (objnum != -1)
				Viewer = Dead_player_camera = &Objects[objnum];
			else {
				Int3();
			}
		}		

		ConsoleObject->mtype.phys_info.rotvel.x = max(0, DEATH_SEQUENCE_EXPLODE_TIME - time_dead)/4;
		ConsoleObject->mtype.phys_info.rotvel.y = max(0, DEATH_SEQUENCE_EXPLODE_TIME - time_dead)/2;
		ConsoleObject->mtype.phys_info.rotvel.z = max(0, DEATH_SEQUENCE_EXPLODE_TIME - time_dead)/3;

		Camera_to_player_dist_goal = min(time_dead*8, F1_0*20) + ConsoleObject->size;

		if(turn_camera)
			set_camera_pos(&Dead_player_camera->pos, ConsoleObject);

		// the following line uncommented by WraithX, 4-12-00
		if (time_dead < DEATH_SEQUENCE_EXPLODE_TIME + F1_0 * 2)
		{
			vm_vec_sub(&fvec, &ConsoleObject->pos, &Dead_player_camera->pos);

			if(turn_camera) {
				vm_vector_2_matrix(&Dead_player_camera->orient, &fvec, NULL, NULL);
				Dead_player_camera->mtype.phys_info = ConsoleObject->mtype.phys_info;

				Dead_player_camera->mtype.phys_info.velocity.x = 0; 
				Dead_player_camera->mtype.phys_info.velocity.y = 0; 
				Dead_player_camera->mtype.phys_info.velocity.z = 0; 

				Dead_player_camera->mtype.phys_info.thrust.x = 0; 
				Dead_player_camera->mtype.phys_info.thrust.y = 0; 
				Dead_player_camera->mtype.phys_info.thrust.z = 0; 					
			}	

			// the following "if" added by WraithX to get rid of camera "wiggle"
			if (Dead_player_camera->mtype.phys_info.flags & PF_WIGGLE)
			{
				Dead_player_camera->mtype.phys_info.flags = (Dead_player_camera->mtype.phys_info.flags & ~PF_WIGGLE);
			}// end "if" added by WraithX, 4/13/00

		// the following line uncommented by WraithX, 4-12-00
		}
		else
		{
			// the following line uncommented by WraithX, 4-11-00
			Dead_player_camera->movement_type = MT_PHYSICS;
			//Dead_player_camera->mtype.phys_info.rotvel.y = F1_0/8;
		// the following line uncommented by WraithX, 4-12-00
		}
		// end addition by WX

		if (time_dead > DEATH_SEQUENCE_EXPLODE_TIME) {
			if (!Player_exploded) {

				if (Players[Player_num].hostages_on_board > 1)
					HUD_init_message(HM_DEFAULT, TXT_SHIP_DESTROYED_2, Players[Player_num].hostages_on_board);
				else if (Players[Player_num].hostages_on_board == 1)
					HUD_init_message_literal(HM_DEFAULT, TXT_SHIP_DESTROYED_1);
				else
					HUD_init_message_literal(HM_DEFAULT, TXT_SHIP_DESTROYED_0);
				Players[Player_num].hostages_on_board = 0;
#if defined(__ANDROID__) && defined(NETWORK)
				if (Game_mode & GM_MULTI_COOP)
					multi_send_ship_status();
#endif

				Player_exploded = 1;
#ifdef __ANDROID__
				android_screen_advance_set_ready(ANDROID_SCREEN_ADVANCE_DEATH, 1);
#endif
#ifdef NETWORK
				if (Game_mode & GM_NETWORK)
					multi_powcap_cap_objects();
#endif
				
				drop_player_eggs(ConsoleObject);
				Player_eggs_dropped = 1;
#ifdef NETWORK
				if (Game_mode & GM_MULTI)
				{
					multi_send_player_explode(MULTI_PLAYER_EXPLODE);
				}
#endif

				explode_badass_player(ConsoleObject);

				//is this next line needed, given the badass call above?
				explode_object(ConsoleObject,0);
				ConsoleObject->flags &= ~OF_SHOULD_BE_DEAD;		//don't really kill player
				ConsoleObject->render_type = RT_NONE;				//..just make him disappear
				ConsoleObject->type = OBJ_GHOST;						//..and kill intersections
				Players[Player_num].flags &= ~PLAYER_FLAGS_HEADLIGHT_ON;

#ifdef NETWORK
				if((Game_mode & GM_NETWORK) && (Netgame.SpawnStyle == SPAWN_STYLE_PREVIEW)) {
					d_srand((fix)timer_query());
					previewed_spawn_point = d_rand() % NumNetPlayerPositions;

					Dead_player_camera->pos = Player_init[previewed_spawn_point].pos;
					Dead_player_camera->orient = Player_init[previewed_spawn_point].orient;
					obj_relink(Dead_player_camera-Objects,Player_init[previewed_spawn_point].segnum);	

					Dead_player_camera->control_type = CT_FLYING;
					Dead_player_camera->movement_type = MT_PHYSICS; 

					// Avoid first shot coming out at death site
					ConsoleObject->pos = Player_init[previewed_spawn_point].pos;
					ConsoleObject->orient = Player_init[previewed_spawn_point].orient;
				}
#endif					
			}
		} else {
			// SIM RNG: retain original shared-pool fireball cadence
			if (d_rand() < FrameTime*4) {
				#ifdef NETWORK
				if (Game_mode & GM_MULTI)
					multi_send_create_explosion(Player_num);
				#endif
				create_small_fireball_on_object(ConsoleObject, F1_0, 1);
			}
		}


		if (Death_sequence_aborted) { //time_dead > DEATH_SEQUENCE_LENGTH) {
			if (!Player_eggs_dropped) {
			
#ifdef NETWORK
				if (Game_mode & GM_NETWORK)
					multi_powcap_cap_objects();
#endif
				
				drop_player_eggs(ConsoleObject);
				Player_eggs_dropped = 1;
#ifdef NETWORK
				if (Game_mode & GM_MULTI)
				{
					multi_send_player_explode(MULTI_PLAYER_EXPLODE);
				}
#endif
			}

			DoPlayerDead();		//kill_player();
		}
	}
	else
		time_dead = 0;
}

//	------------------------------------------------------------------------------------------------------------------
void start_player_death_sequence(object *player)
{
#ifdef DXX_XL_RUNTIME
	xl_speed_boost_forget(player-Objects);
#endif
	int	objnum;

	Assert(player == ConsoleObject);
	if ((Player_is_dead != 0) || (Dead_player_camera != NULL))
		return;

	//Assert(Player_is_dead == 0);
	//Assert(Dead_player_camera == NULL);

	reset_rear_view();

	if (!(Game_mode & GM_MULTI))
		HUD_clear_messages();

	Death_sequence_aborted = 0;
	// A respawn can die again before an alive frame clears the old clock
	time_dead = 0;

	#ifdef NETWORK
	if (Game_mode & GM_MULTI)
	{
		int killer_pnum = Player_num;
		if (Players[Player_num].killer_objnum > 0 && Players[Player_num].killer_objnum < Highest_object_index)
			killer_pnum = Objects[Players[Player_num].killer_objnum].id;
		
		// If Hoard, increase number of orbs by 1. Only if you haven't killed yourself. This prevents cheating
		if (Game_mode & GM_HOARD)
			if (Players[Player_num].secondary_ammo[PROXIMITY_INDEX]<12)
				if (!(Players[Player_num].killer_objnum == Players[Player_num].objnum || ((Game_mode & GM_TEAM) && get_team(Player_num) == get_team(killer_pnum))))
					Players[Player_num].secondary_ammo[PROXIMITY_INDEX]++;
		multi_send_kill(Players[Player_num].objnum);
	}
	#endif
	
	PaletteRedAdd = 40;
	Player_is_dead = 1;
#ifdef __ANDROID__
	android_screen_advance_begin(ANDROID_SCREEN_ADVANCE_DEATH, 0);
#endif

	//Players[Player_num].flags &= ~(PLAYER_FLAGS_AFTERBURNER);

	vm_vec_zero(&player->mtype.phys_info.rotthrust);
	vm_vec_zero(&player->mtype.phys_info.thrust);

	objnum = obj_create(OBJ_CAMERA, 0, player->segnum, &player->pos, &player->orient, 0, CT_NONE, MT_NONE, RT_NONE);
	Viewer_save = Viewer;
	if (objnum != -1)
		Viewer = Dead_player_camera = &Objects[objnum];
	else {
		Int3();
		Dead_player_camera = Viewer;
	}

	select_cockpit(CM_LETTERBOX);
	if (Newdemo_state == ND_STATE_RECORDING)
		newdemo_record_letterbox();

	Player_flags_save = player->flags;
	Control_type_save = player->control_type;
	Render_type_save = player->render_type;

	player->flags &= ~OF_SHOULD_BE_DEAD;
//	Players[Player_num].flags |= PLAYER_FLAGS_INVULNERABLE;
	player->control_type = CT_NONE;
	player->shields = INITIAL_SHIELDS;

	PALETTE_FLASH_SET(0,0,0);
}

//	------------------------------------------------------------------------------------------------------------------
void obj_delete_all_that_should_be_dead()
{
	int i;
	object *objp;
	int		local_dead_player_object=-1;

	object_cleanup_active = 1;
	// Move all objects
	objp = Objects;

	for (i=0;i<=Highest_object_index;i++) {
		if ((objp->type!=OBJ_NONE) && (objp->flags&OF_SHOULD_BE_DEAD) )	{
			Assert(!(objp->type==OBJ_FIREBALL && objp->ctype.expl_info.delete_time!=-1));
			if (objp->type==OBJ_PLAYER) {
				if ( objp->id == Player_num ) {
					if (local_dead_player_object == -1) {
						start_player_death_sequence(objp);
						local_dead_player_object = objp-Objects;
					} else
						Int3();	//	Contact Mike: Illegal, killed player twice in this frame!
									// Ok to continue, won't start death sequence again!
					// kill_player();
				}
			} else {					
#ifdef DXX_XL_RUNTIME
				xl_object_trigger_event(i, 0);
#endif
				obj_delete(i);
			}
		}
		objp++;
	}
	object_cleanup_active = 0;
}

//when an object has moved into a new segment, this function unlinks it
//from its old segment, and links it into the new segment
void obj_relink(int objnum,int newsegnum)
{
	Assert((objnum >= 0) && (objnum <= Highest_object_index));
	Assert((newsegnum <= Highest_segment_index) && (newsegnum >= 0));

	const int previous_seg = Objects[objnum].segnum;
	obj_unlink(objnum);
	obj_link_from(objnum, newsegnum, previous_seg);
}

// for getting out of messed up linking situations (i.e. caused by demo playback)
void obj_relink_all(void)
{
	int segnum;
	int objnum;
	object *obj;
	
	for (segnum=0; segnum <= Highest_segment_index; segnum++)
		Segments[segnum].objects = -1;
	
	for (objnum=0,obj=&Objects[0];objnum<=Highest_object_index;objnum++,obj++)
		if (obj->type != OBJ_NONE)
		{
			segnum = obj->segnum;
			obj->next = obj->prev = obj->segnum = -1;
			
			if (segnum < 0 || segnum > Highest_segment_index)
				segnum = 0;
			obj_link(objnum, segnum);
		}
}

//process a continuously-spinning object
void
spin_object(object *obj)
{
	vms_angvec rotangs;
	vms_matrix rotmat, new_pm;

	Assert(obj->movement_type == MT_SPINNING);

	rotangs.p = fixmul(obj->mtype.spin_rate.x,FrameTime);
	rotangs.h = fixmul(obj->mtype.spin_rate.y,FrameTime);
	rotangs.b = fixmul(obj->mtype.spin_rate.z,FrameTime);

	vm_angles_2_matrix(&rotmat,&rotangs);

	vm_matrix_x_matrix(&new_pm,&obj->orient,&rotmat);
	obj->orient = new_pm;

	check_and_fix_matrix(&obj->orient);
}

int Drop_afterburner_blob_flag;		//ugly hack
extern void multi_send_drop_blobs(char);
extern void fuelcen_check_for_goal (segment *);

//see if wall is volatile, and if so, cause damage to player
//returns true if player is in lava
int check_volatile_wall(object *obj,int segnum,int sidenum,vms_vector *hitpt);

//	Time at which this object last created afterburner blobs.
fix64	Last_afterburner_time[MAX_OBJECTS];

//--------------------------------------------------------------------
//move an object for the current frame
void object_move_one( object * obj )
{

	#ifndef DEMO_ONLY
	int	previous_segment = obj->segnum;

	obj->last_pos = obj->pos;			// Save the current position

	if ((obj->type==OBJ_PLAYER) && (Player_num==obj->id))	{
#ifdef NETWORK
      if (Game_mode & GM_CAPTURE)
			 fuelcen_check_for_goal (&Segments[obj->segnum]);
      if (Game_mode & GM_HOARD)
			 fuelcen_check_for_hoard_goal (&Segments[obj->segnum]);
#endif

#ifdef DXX_XL_RUNTIME
		if (xl_segment_damage_tick(obj)) {
#endif
		fix fuel=fuelcen_give_fuel( &Segments[obj->segnum], INITIAL_ENERGY-Players[Player_num].energy );
		if (fuel > 0 )	{
			fix energy_before = Players[Player_num].energy;
			Players[Player_num].energy += fuel;
			if (!input_demo_replay_is_loaded() ||
				(input_demo_replay_next_frame_index() >= 817 && input_demo_replay_next_frame_index() <= 818))
				input_demo_trace_energy_change("fuelcen_refuel", energy_before, Players[Player_num].energy, "", "");

			if (Game_mode & GM_MULTI)
				multi_send_ship_status();
		}

		fix shields = repaircen_give_shields( &Segments[obj->segnum], INITIAL_SHIELDS-Players[Player_num].shields );
		if (shields > 0) {
			fix shields_before = Players[Player_num].shields;
			char extra_json[160];
			char extra_log[160];

			Players[Player_num].shields += shields;
			snprintf(extra_json, sizeof(extra_json), ",\"seg\":%d,\"repair_raw\":%d", obj->segnum, shields);
			snprintf(extra_log, sizeof(extra_log), " seg=%d repair_raw=%d", obj->segnum, shields);
			input_demo_trace_player_shield_change("repaircen", shields_before, Players[Player_num].shields, extra_json, extra_log);
		}
#ifdef DXX_XL_RUNTIME
		}
#endif
	}

	if (obj->lifeleft != IMMORTAL_TIME) //if not immortal...
#ifdef DXX_XL_RUNTIME
		obj->lifeleft -= xl_slow_motion_lifetime(obj, FrameTime);
#else
		obj->lifeleft -= FrameTime; //...inevitable countdown towards death
#endif

	Drop_afterburner_blob_flag = 0;

	switch (obj->control_type) {

		case CT_NONE: break;

		case CT_FLYING:
			read_flying_controls( obj );

			break;

		case CT_REPAIRCEN: Int3();	// -- hey! these are no longer supported!! -- do_repair_sequence(obj); break;

		case CT_POWERUP: do_powerup_frame(obj); break;
	
		case CT_MORPH:			//morph implies AI
			do_morph_frame(obj);
			//NOTE: FALLS INTO AI HERE!!!!

		case CT_AI:
			//NOTE LINK TO CT_MORPH ABOVE!!!
			if (Game_suspended & SUSP_ROBOTS) return;
			if (input_demo_replay_homing_desync_probe_active()) {
				unsigned int rng_before = 0;
				unsigned int rng_call_count_before = d_rand_get_call_count();
				unsigned int rng_after = 0;
				unsigned int rng_call_count_after;

				d_rand_get_state(&rng_before);
				input_demo_rng_trace_set_object_context((int)(obj - Objects),
					obj->signature, obj->id);
				do_ai_frame(obj);
				input_demo_rng_trace_clear_object_context();
				rng_call_count_after = d_rand_get_call_count();
				d_rand_get_state(&rng_after);
				if ((rng_after != rng_before) ||
					(rng_call_count_after != rng_call_count_before)) {
					char probe[768];

					snprintf(probe, sizeof(probe),
						"behavior=%d mode=%d cur_state=%d goal_state=%d gun=%d player_seg=%d believed_seg=%d goal_seg=%d prev_vis=%d aware=%d aware_time=%d retry=%d retry_chain=%d rapid=%d skip=%d dist=%d seen=%lld since=%d next_action=%d next_fire=%d next_fire2=%d path_index=%d path_length=%d hide=%d dir=%d calls=%u->%u state=%u->%u pos=(%d,%d,%d) vel=(%d,%d,%d)",
						obj->ctype.ai_info.behavior,
						Ai_local_info[obj-Objects].mode,
						obj->ctype.ai_info.CURRENT_STATE,
						obj->ctype.ai_info.GOAL_STATE,
						obj->ctype.ai_info.CURRENT_GUN,
						ConsoleObject ? ConsoleObject->segnum : -1,
						Believed_player_seg,
						Ai_local_info[obj-Objects].goal_segment,
						Ai_local_info[obj-Objects].previous_visibility,
						Ai_local_info[obj-Objects].player_awareness_type,
						Ai_local_info[obj-Objects].player_awareness_time,
						Ai_local_info[obj-Objects].retry_count,
						Ai_local_info[obj-Objects].consecutive_retries,
						Ai_local_info[obj-Objects].rapidfire_count,
						obj->ctype.ai_info.SKIP_AI_COUNT,
						vm_vec_dist_quick(&obj->pos, &ConsoleObject->pos),
						(long long)Ai_local_info[obj-Objects].time_player_seen,
						Ai_local_info[obj-Objects].time_since_processed,
						Ai_local_info[obj-Objects].next_action_time,
						Ai_local_info[obj-Objects].next_fire,
						Ai_local_info[obj-Objects].next_fire2,
						obj->ctype.ai_info.cur_path_index,
						obj->ctype.ai_info.path_length,
						obj->ctype.ai_info.hide_index,
						obj->ctype.ai_info.PATH_DIR,
						rng_call_count_before,
						rng_call_count_after,
						rng_before,
						rng_after,
						obj->pos.x,
						obj->pos.y,
						obj->pos.z,
						obj->mtype.phys_info.velocity.x,
						obj->mtype.phys_info.velocity.y,
						obj->mtype.phys_info.velocity.z);
					input_demo_append_replay_probe_message("ai_rng", obj, probe);
				}
			} else if (input_demo_trace_ai_rng_active(obj)) {
				unsigned int rng_before = 0;
				unsigned int rng_call_count_before = d_rand_get_call_count();
				unsigned int rng_after = 0;
				unsigned int rng_call_count_after;

				d_rand_get_state(&rng_before);
				input_demo_rng_trace_set_object_context((int)(obj - Objects),
					obj->signature, obj->id);
				do_ai_frame(obj);
				input_demo_rng_trace_clear_object_context();
				rng_call_count_after = d_rand_get_call_count();
				d_rand_get_state(&rng_after);
				input_demo_log_ai_rng_probe(obj, rng_before,
					rng_call_count_before, rng_after,
					rng_call_count_after);
			} else {
				input_demo_rng_trace_set_object_context((int)(obj - Objects),
					obj->signature, obj->id);
				do_ai_frame(obj);
				input_demo_rng_trace_clear_object_context();
			}
			break;

		case CT_WEAPON:
			input_demo_rng_trace_set_object_context((int)(obj - Objects),
				obj->signature, obj->id);
			Laser_do_weapon_sequence(obj, doHomerFrame, idealHomerFrameTime, homerFrameCount, originalHoming);
			input_demo_rng_trace_clear_object_context();
			break; // CED
		case CT_EXPLOSION:
			input_demo_rng_trace_set_object_context((int)(obj - Objects),
				obj->signature, obj->id);
			do_explosion_sequence(obj);
			input_demo_rng_trace_clear_object_context();
			break;

		#ifndef RELEASE
		case CT_SLEW:
			if ( keyd_pressed[KEY_PAD5] ) slew_stop();
			if ( keyd_pressed[KEY_NUMLOCK] ) 		{
				slew_reset_orient();
			}
			slew_frame(0 );		// Does velocity addition for us.
			break;
		#endif


//		case CT_FLYTHROUGH:
//			do_flythrough(obj,0);			// HACK:do_flythrough should operate on an object!!!!
//			//check_object_seg(obj);
//			return;	// DON'T DO THE REST OF OBJECT STUFF SINCE THIS IS A SPECIAL CASE!!!
//			break;

		case CT_DEBRIS: do_debris_frame(obj); break;

		case CT_LIGHT: break;		//doesn't do anything

		case CT_REMOTE: break;		//doesn't do anything

		case CT_CNTRLCEN: do_controlcen_frame(obj); break;
#ifdef DXX_XL_RUNTIME
		case 18: xl_camera_controller_frame(obj - Objects); break; // XL CT_CAMERA
#endif

		default:

#ifdef __DJGPP__
			Error("Unknown control type %d in object %li, sig/type/id = %i/%i/%i",obj->control_type, obj-Objects, obj->signature, obj->type, obj->id);
#else
			con_printf(CON_NORMAL, "Unknown control type %d in object %i, sig/type/id = %i/%i/%i",obj->control_type, (int)(obj-Objects), obj->signature, obj->type, obj->id);
#endif

			break;

	}

#ifdef __ANDROID__
	if (obj->lifeleft < 0 && obj->type == OBJ_POWERUP && coop_recovery_expire(obj))
		obj->lifeleft = F1_0;
#endif
	if (obj->lifeleft < 0 ) {		// We died of old age
		obj->flags |= OF_SHOULD_BE_DEAD;
		if ( obj->type==OBJ_WEAPON && Weapon_info[obj->id].damage_radius )
			explode_badass_weapon(obj,&obj->pos);
		else if ( obj->type==OBJ_ROBOT)	//make robots explode
			explode_object(obj,0);
	}

	if (obj->type == OBJ_NONE || obj->flags&OF_SHOULD_BE_DEAD)
		return;         // object has been deleted

	input_demo_rng_trace_set_object_context((int)(obj - Objects),
		obj->signature, obj->id);

	switch (obj->movement_type) {

		case MT_NONE:			break;				//this doesn't move

		case MT_PHYSICS:
			do_physics_sim(obj);
#ifdef DXX_XL_RUNTIME
            xl_blocked_note_move(obj-Objects, previous_segment);
#endif
			break;	//move by physics

		case MT_SPINNING:		spin_object(obj); break;

	}

	//	If player and moved to another segment, see if hit any triggers.
#ifdef DXX_XL_RUNTIME
	if (obj->type != OBJ_PLAYER && obj->movement_type == MT_PHYSICS && previous_segment != obj->segnum)
		xl_wall_teleport_crossings(obj - Objects, phys_seglist, n_phys_segs);
#endif
	// also check in player under a lavafall
	if (obj->type == OBJ_PLAYER && obj->movement_type==MT_PHYSICS)	{
		if (previous_segment != obj->segnum) {
			int	connect_side,i;
			int	old_level = Current_level_num;
			for (i=0;i<n_phys_segs-1;i++) {
				const int from = phys_seglist[i], to = phys_seglist[i+1];
				connect_side = find_connect_side(&Segments[to], &Segments[from]);
				if (connect_side != -1) {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
					route_confirmation_note_player_crossing(obj, from, connect_side, to, 0);
#endif
					check_trigger(&Segments[from], connect_side, obj-Objects,0);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
					route_confirmation_note_player_crossing(obj, from, connect_side, to, 1);
#endif
				}

				//maybe we've gone on to the next level.  if so, bail!
				if (Current_level_num != old_level) {
					input_demo_rng_trace_clear_object_context();
					return;
				}
			}
		}

		{
			int sidemask,under_lavafall=0;
			static int lavafall_hiss_playing[MAX_PLAYERS]={0};

#ifdef DXX_XL_RUNTIME
			if (!xl_fluid_frame(obj-Objects, &lavafall_hiss_playing[obj->id])) {
#endif

			sidemask = get_seg_masks(&obj->pos, obj->segnum, obj->size, __FILE__, __LINE__).sidemask;
			if (sidemask) {
				int sidenum,bit,wall_num;
	
				for (sidenum=0,bit=1;sidenum<6;bit<<=1,sidenum++)
					if ((sidemask & bit) && ((wall_num=Segments[obj->segnum].sides[sidenum].wall_num)!=-1) && Walls[wall_num].type==WALL_ILLUSION) {
						int type;
						if ((type=check_volatile_wall(obj,obj->segnum,sidenum,&obj->pos))!=0) {
							int sound = (type==1)?SOUND_LAVAFALL_HISS:SOUND_SHIP_IN_WATERFALL;
							under_lavafall = 1;
#ifdef DXX_XL_RUNTIME
							sound = xl_preview_water_sound(obj-Objects, sidenum, sound);
							lavafall_hiss_playing[obj->id] = xl_preview_fluid_loop(obj-Objects, sound, lavafall_hiss_playing[obj->id]);
#else
							if (!lavafall_hiss_playing[obj->id]) {
								digi_link_sound_to_object3( sound, obj-Objects, 1, F1_0, i2f(256), -1, -1);
								lavafall_hiss_playing[obj->id] = 1;
							}
#endif
						}
					}
			}
	
#ifdef DXX_XL_RUNTIME
			if (!under_lavafall && xl_preview_water_frame(obj-Objects)) {
				under_lavafall = 1;
				lavafall_hiss_playing[obj->id] = xl_preview_fluid_loop(obj-Objects, SOUND_SHIP_IN_WATER, lavafall_hiss_playing[obj->id]);
			}
#endif
			if (!under_lavafall && lavafall_hiss_playing[obj->id]) {
				digi_kill_sound_linked_to_object( obj-Objects);
				lavafall_hiss_playing[obj->id] = 0;
			}
#ifdef DXX_XL_RUNTIME
			}
#endif
		}
	}

	//see if guided missile has flown through exit trigger
	if (obj==Guided_missile[Player_num] && obj->signature==Guided_missile_sig[Player_num]) {
		if (previous_segment != obj->segnum) {
			int	connect_side;
			connect_side = find_connect_side(&Segments[obj->segnum], &Segments[previous_segment]);
			if (connect_side != -1) {
				int wall_num,trigger_num;
				wall_num = Segments[previous_segment].sides[connect_side].wall_num;
				if ( wall_num != -1 ) {
					trigger_num = wall_trigger_index(Walls[wall_num].trigger);
					if (trigger_num != -1)
						if (trigger_exit_flags(trigger_num) & TRIGGER_EXIT)
							Guided_missile[Player_num]->lifeleft = 0;
				}
			}
		}
	}

	if (Drop_afterburner_blob_flag) {
		Assert(obj==ConsoleObject);
		drop_afterburner_blobs(obj, 2, i2f(5)/2, -1);	//	-1 means use default lifetime
#ifdef NETWORK
		if (Game_mode & GM_MULTI)
			multi_send_drop_blobs(Player_num);
#endif
		Drop_afterburner_blob_flag = 0;
	}

	if ((obj->type == OBJ_WEAPON) && (Weapon_info[obj->id].afterburner_size)) {
		int	objnum = obj-Objects;
		fix	vel = vm_vec_mag_quick(&obj->mtype.phys_info.velocity);
		fix	delay, lifetime;

		if (vel > F1_0*200)
			delay = F1_0/16;
		else if (vel > F1_0*40)
			delay = fixdiv(F1_0*13,vel);
		else
			delay = F1_0/4;

		lifetime = (delay * 3)/2;
		if (!(Game_mode & GM_MULTI)) {
			delay /= 2;
			lifetime *= 2;
		}

		if ((Last_afterburner_time[objnum] + delay < GameTime64) || (Last_afterburner_time[objnum] > GameTime64)) {
			drop_afterburner_blobs(obj, 1, i2f(Weapon_info[obj->id].afterburner_size)/16, lifetime);
			Last_afterburner_time[objnum] = GameTime64;
		}
	}

	#else
		obj++;		//kill warning
	#endif		//DEMO_ONLY
	input_demo_rng_trace_clear_object_context();
}

//--------------------------------------------------------------------
//move all objects for the current frame
void object_move_all()
{
#ifdef DXX_XL_RUNTIME
	xl_camera_controller_begin_frame();
#endif
	int i;
	object *objp;
	const int frame_level = Current_level_num;

	if (Highest_object_index > MAX_USED_OBJECTS)
		free_object_slots(MAX_USED_OBJECTS);		//	Free all possible object slots.

	obj_delete_all_that_should_be_dead();

	if (PlayerCfg.AutoLeveling)
		ConsoleObject->mtype.phys_info.flags |= PF_LEVELLING;
	else
		ConsoleObject->mtype.phys_info.flags &= ~PF_LEVELLING;

	// Move all objects
	objp = Objects;

 	// CED -- If a homer frame is owed, run it and take the time off the counter
 	idealHomerFrameTime = F1_0/idealHomerFPS; 
	currentHomerFrameTime += FrameTime;
	if(currentHomerFrameTime >= idealHomerFrameTime) {
		homerFrameCount++; 
		doHomerFrame = 1;
		currentHomerFrameTime -= idealHomerFrameTime; 
	} else {
		doHomerFrame = 0; 
	}

    // CED -- Don't let slowdowns have a lasting impact; 
    //   allow you to build up at most 3 frames worth
    if(currentHomerFrameTime > idealHomerFrameTime*3) {
    	currentHomerFrameTime = idealHomerFrameTime*3; 
    }

	#ifndef DEMO_ONLY
	for (i=0;i<=Highest_object_index;i++) {
		if ( (objp->type != OBJ_NONE) && (!(objp->flags&OF_SHOULD_BE_DEAD)) )	{
			input_demo_current_move_objnum = i;
			input_demo_current_move_signature = objp->signature;
			input_demo_current_move_type = objp->type;
			input_demo_current_move_id = objp->id;
			input_demo_current_move_segnum = objp->segnum;
			input_demo_current_move_control_type = objp->control_type;
			object_move_one( objp );
			input_demo_debug_log_object_watch_after_slot(i);
			input_demo_current_move_objnum = -1;
			input_demo_current_move_signature = -1;
			input_demo_current_move_type = -1;
			input_demo_current_move_id = -1;
			input_demo_current_move_segnum = -1;
			input_demo_current_move_control_type = -1;
			// A trigger can replace Objects and reset timing while this slot runs
			if (Current_level_num != frame_level) return;
		}
		objp++;
	}
	#else
		i=0;	//kill warning
	#endif

//	check_duplicate_objects();
//	remove_incorrect_objects();

}


//--unused-- // -----------------------------------------------------------
//--unused-- //	Moved here from eobject.c on 02/09/94 by MK.
//--unused-- int find_last_obj(int i)
//--unused-- {
//--unused-- 	for (i=MAX_OBJECTS;--i>=0;)
//--unused-- 		if (Objects[i].type != OBJ_NONE) break;
//--unused--
//--unused-- 	return i;
//--unused--
//--unused-- }


//make object array non-sparse
void compress_objects(void)
{
	int start_i;	//,last_i;

	//last_i = find_last_obj(MAX_OBJECTS);

	//	Note: It's proper to do < (rather than <=) Highest_object_index here because we
	//	are just removing gaps, and the last object can't be a gap.
	for (start_i=0;start_i<Highest_object_index;start_i++)

		if (Objects[start_i].type == OBJ_NONE) {

			int	segnum_copy;

			segnum_copy = Objects[Highest_object_index].segnum;

			obj_unlink(Highest_object_index);

			Objects[start_i] = Objects[Highest_object_index];

			#ifdef EDITOR
			if (Cur_object_index == Highest_object_index)
				Cur_object_index = start_i;
			#endif

			Objects[Highest_object_index].type = OBJ_NONE;

			obj_link(start_i,segnum_copy);

			while (Objects[--Highest_object_index].type == OBJ_NONE);

			//last_i = find_last_obj(last_i);
			
		}

	reset_objects(num_objects);

}

//called after load.  Takes number of objects,  and objects should be
//compressed.  resets free list, marks unused objects as unused
void reset_objects(int n_objs)
{
	render_reset_gameplay_view_objects();
	int i;

	num_objects = n_objs;

	Assert(num_objects>0);

	for (i=num_objects;i<MAX_OBJECTS;i++) {
		free_obj_list[i] = i;
		memset( &Objects[i], 0, sizeof(object) );
		Objects[i].type = OBJ_NONE;
		Objects[i].segnum = -1;
	}

	Highest_object_index = num_objects-1;

	Debris_object_count = 0;
}

//Tries to find a segment for an object, using find_point_seg()
int find_object_seg(object * obj )
{
	return find_point_seg(&obj->pos,obj->segnum);
}


//If an object is in a segment, set its segnum field and make sure it's
//properly linked.  If not in any segment, returns 0, else 1.
//callers should generally use find_vector_intersection()
int update_object_seg(object * obj )
{
	int newseg;

	newseg = find_object_seg(obj);

	if (newseg == -1) {
		return 0;
	}

	if ( newseg != obj->segnum )
		obj_relink(obj-Objects, newseg );

	return 1;
}


//go through all objects and make sure they have the correct segment numbers
void
fix_object_segs()
{
	int i;

	for (i=0;i<=Highest_object_index;i++)
		if (Objects[i].type != OBJ_NONE)
#ifdef DXX_XL_RUNTIME
			if (!xl_preserve_effect_position(Objects[i].type))
#endif
			if (update_object_seg(&Objects[i]) == 0) {
				Int3();
				compute_segment_center(&Objects[i].pos,&Segments[Objects[i].segnum]);
			}
}


//--unused-- void object_use_new_object_list( object * new_list )
//--unused-- {
//--unused-- 	int i, segnum;
//--unused-- 	object *obj;
//--unused--
//--unused-- 	// First, unlink all the old objects for the segments array
//--unused-- 	for (segnum=0; segnum <= Highest_segment_index; segnum++) {
//--unused-- 		Segments[segnum].objects = -1;
//--unused-- 	}
//--unused-- 	// Then, erase all the objects
//--unused-- 	reset_objects(1);
//--unused--
//--unused-- 	// Fill in the object array
//--unused-- 	memcpy( Objects, new_list, sizeof(object)*MAX_OBJECTS );
//--unused--
//--unused-- 	Highest_object_index=-1;
//--unused--
//--unused-- 	// Relink 'em
//--unused-- 	for (i=0; i<MAX_OBJECTS; i++ )	{
//--unused-- 		obj = &Objects[i];
//--unused-- 		if ( obj->type != OBJ_NONE )	{
//--unused-- 			num_objects++;
//--unused-- 			Highest_object_index = i;
//--unused-- 			segnum = obj->segnum;
//--unused-- 			obj->next = obj->prev = obj->segnum = -1;
//--unused-- 			obj_link(i,segnum);
//--unused-- 		} else {
//--unused-- 			obj->next = obj->prev = obj->segnum = -1;
//--unused-- 		}
//--unused-- 	}
//--unused-- 	
//--unused-- }

//delete objects, such as weapons & explosions, that shouldn't stay between levels
//	Changed by MK on 10/15/94, don't remove proximity bombs.
//if clear_all is set, clear even proximity bombs
void clear_transient_objects(int clear_all)
{
	int objnum;
	object *obj;

	for (objnum=0,obj=&Objects[0];objnum<=Highest_object_index;objnum++,obj++)
		if (((obj->type == OBJ_WEAPON) && !(Weapon_info[obj->id].flags&WIF_PLACABLE) && (clear_all || !is_proximity_bomb_or_smart_mine(obj->id))) ||
			 obj->type == OBJ_FIREBALL ||
			 obj->type == OBJ_DEBRIS ||
			 obj->type == OBJ_DEBRIS ||
			 (obj->type!=OBJ_NONE && obj->flags & OF_EXPLODING)) {
			obj_delete(objnum);
		}
}

//attaches an object, such as a fireball, to another object, such as a robot
void obj_attach(object *parent,object *sub)
{
	Assert(sub->type == OBJ_FIREBALL);
	Assert(sub->control_type == CT_EXPLOSION);

	Assert(sub->ctype.expl_info.next_attach==-1);
	Assert(sub->ctype.expl_info.prev_attach==-1);

	Assert(parent->attached_obj==-1 || Objects[parent->attached_obj].ctype.expl_info.prev_attach==-1);

	sub->ctype.expl_info.next_attach = parent->attached_obj;

	if (sub->ctype.expl_info.next_attach != -1)
		Objects[sub->ctype.expl_info.next_attach].ctype.expl_info.prev_attach = sub-Objects;

	parent->attached_obj = sub-Objects;

	sub->ctype.expl_info.attach_parent = parent-Objects;
	sub->flags |= OF_ATTACHED;

	Assert(sub->ctype.expl_info.next_attach != sub-Objects);
	Assert(sub->ctype.expl_info.prev_attach != sub-Objects);
}

//dettaches one object
void obj_detach_one(object *sub)
{
	Assert(sub->flags & OF_ATTACHED);
	Assert(sub->ctype.expl_info.attach_parent != -1);

	if ((Objects[sub->ctype.expl_info.attach_parent].type == OBJ_NONE) || (Objects[sub->ctype.expl_info.attach_parent].attached_obj == -1))
	{
		sub->flags &= ~OF_ATTACHED;
		return;
	}

	if (sub->ctype.expl_info.next_attach != -1) {
		Assert(Objects[sub->ctype.expl_info.next_attach].ctype.expl_info.prev_attach=sub-Objects);
		Objects[sub->ctype.expl_info.next_attach].ctype.expl_info.prev_attach = sub->ctype.expl_info.prev_attach;
	}

	if (sub->ctype.expl_info.prev_attach != -1) {
		Assert(Objects[sub->ctype.expl_info.prev_attach].ctype.expl_info.next_attach=sub-Objects);
		Objects[sub->ctype.expl_info.prev_attach].ctype.expl_info.next_attach = sub->ctype.expl_info.next_attach;
	}
	else {
		Assert(Objects[sub->ctype.expl_info.attach_parent].attached_obj=sub-Objects);
		Objects[sub->ctype.expl_info.attach_parent].attached_obj = sub->ctype.expl_info.next_attach;
	}

	sub->ctype.expl_info.next_attach = sub->ctype.expl_info.prev_attach = -1;
	sub->flags &= ~OF_ATTACHED;

}

//dettaches all objects from this object
void obj_detach_all(object *parent)
{
	while (parent->attached_obj != -1)
		obj_detach_one(&Objects[parent->attached_obj]);
}

//creates a marker object in the world.  returns the object number
int drop_marker_object(vms_vector *pos,int segnum,vms_matrix *orient, int marker_num)
{
	int objnum;

	Assert(Marker_model_num != -1);

	objnum = obj_create(OBJ_MARKER, marker_num, segnum, pos, orient, Polygon_models[Marker_model_num].rad, CT_NONE, MT_NONE, RT_POLYOBJ);

	if (objnum >= 0) {
		object *obj = &Objects[objnum];

		obj->rtype.pobj_info.model_num = Marker_model_num;

		vm_vec_copy_scale(&obj->mtype.spin_rate,&obj->orient.uvec,F1_0/2);

		//	MK, 10/16/95: Using lifeleft to make it flash, thus able to trim lightlevel from all objects.
		obj->lifeleft = IMMORTAL_TIME - 1;
	}

	return objnum;	
}


static int guided_missile_camera_is_valid(object *viewer)
{
	int objnum;

	if (!viewer)
		return 0;
	objnum = (int)(viewer - Objects);
	return objnum >= 0 && objnum <= Highest_object_index && viewer->type == OBJ_WEAPON && viewer->id == GUIDEDMISS_ID &&
		viewer->signature == Guided_missile_sig[Player_num];
}

static int player_missile_camera_weapon_is_valid(object *viewer)
{
	laser_info *laser;
	object *parent;
	int objnum;

	if (!viewer)
		return 0;
	objnum = (int)(viewer - Objects);
	if (objnum < 0 || objnum > Highest_object_index || viewer->type != OBJ_WEAPON)
		return 0;
	switch (viewer->id) {
		case CONCUSSION_ID:
		case HOMING_ID:
		case SMART_ID:
		case MEGA_ID:
		case FLASH_ID:
		case GUIDEDMISS_ID:
		case MERCURY_ID:
		case EARTHSHAKER_ID:
			break;
		default:
			return 0;
	}
	laser = &viewer->ctype.laser_info;
	if (laser->parent_type != OBJ_PLAYER || laser->parent_num < 0 || laser->parent_num > Highest_object_index)
		return 0;
	parent = &Objects[laser->parent_num];
	return parent->type == OBJ_PLAYER && parent->id == Player_num && parent->signature == laser->parent_signature;
}

static object *find_player_missile_camera_viewer(void)
{
	object *best = NULL;
	int i;

	for (i=0; i<=Highest_object_index; i++) {
		object *candidate = &Objects[i];

		if (!player_missile_camera_weapon_is_valid(candidate))
			continue;
		if (!best || candidate->ctype.laser_info.creation_time < best->ctype.laser_info.creation_time)
			best = candidate;
	}
	return best;
}

static object *get_missile_camera_viewer(void)
{
	object *viewer = Guided_missile[Player_num];

	if (guided_missile_camera_is_valid(viewer))
		return viewer;
	if (viewer)
		Guided_missile[Player_num] = NULL;
	viewer = Missile_viewer;
	if (player_missile_camera_weapon_is_valid(viewer) && Missile_viewer_sig == -1)
		Missile_viewer_sig = viewer->signature;
	if (player_missile_camera_weapon_is_valid(viewer) && viewer->signature == Missile_viewer_sig)
		return viewer;
	if (viewer) {
		Missile_viewer = NULL;
		Missile_viewer_sig = -1;
	}
	viewer = find_player_missile_camera_viewer();
	if (!viewer)
		return NULL;
	Missile_viewer = viewer;
	Missile_viewer_sig = viewer->signature;
	return viewer;
}

static int missile_camera_can_wake_robot(object *viewer, object *robot)
{
	int robot_objnum = (int)(robot - Objects);
	fix dist;
	fix dot;
	int visible;
	vms_vector vec_to_robot;

	if (robot_objnum < 0 || robot_objnum > Highest_object_index)
		return 0;
	if (robot->type != OBJ_ROBOT)
		return 0;
	if (!d1_in_d2_ai_camera_can_wake(robot))
		return 0;
	if (Ai_local_info[robot_objnum].player_awareness_type != 0)
		return 0;
	vm_vec_sub(&vec_to_robot, &robot->pos, &viewer->pos);
	dist = vm_vec_normalize_quick(&vec_to_robot);
	if (dist <= 0 || dist >= F1_0*100)
		return 0;
	dot = vm_vec_dot(&vec_to_robot, &viewer->orient.fvec);
	if (dist >= F1_0*50 && dot <= F1_0/4)
		return 0;
	visible = object_to_object_visibility(viewer, robot, FQ_TRANSWALL) != 0;
	return visible;
}

static void wake_up_robot_from_missile_camera(object *robot)
{
	int robot_objnum = (int)(robot - Objects);
	ai_local *ailp = &Ai_local_info[robot_objnum];

	robot->ctype.ai_info.SUB_FLAGS |= SUB_FLAGS_CAMERA_AWAKE;
	ailp->player_awareness_type = PA_WEAPON_ROBOT_COLLISION;
	ailp->player_awareness_time = F1_0*3;
	ailp->previous_visibility = 2;
}

void wake_up_missile_camera_robots(void)
{
	object *viewer;
	int fcval;
	int i;

	viewer = get_missile_camera_viewer();
	fcval = d_tick_count & 3;
	if (!viewer)
		return;
	Ai_last_missile_camera = (int)(viewer - Objects);
	for (i=0; i<=Highest_object_index; i++) {
		if ((i & 3) != fcval)
			continue;
		if (missile_camera_can_wake_robot(viewer, &Objects[i]))
			wake_up_robot_from_missile_camera(&Objects[i]);
	}
}

// Swap endianess of given object_rw if swap == 1
int object_rw_swap_for_context(object_rw *obj, int swap, int native_ai_format,
                               const d2_object_decode_context *context)
{
	if (!obj || (context && !object_decode_context_valid(context))) return 0;
	if (!swap)
		return 1;

	obj->signature     = SWAPINT(obj->signature);
	obj->next          = SWAPSHORT(obj->next);
	obj->prev          = SWAPSHORT(obj->prev);
	obj->segnum        = SWAPSHORT(obj->segnum);
	obj->attached_obj  = SWAPSHORT(obj->attached_obj);
	obj->pos.x         = SWAPINT(obj->pos.x);
	obj->pos.y         = SWAPINT(obj->pos.y);
	obj->pos.z         = SWAPINT(obj->pos.z);
	obj->orient.rvec.x = SWAPINT(obj->orient.rvec.x);
	obj->orient.rvec.y = SWAPINT(obj->orient.rvec.y);
	obj->orient.rvec.z = SWAPINT(obj->orient.rvec.z);
	obj->orient.fvec.x = SWAPINT(obj->orient.fvec.x);
	obj->orient.fvec.y = SWAPINT(obj->orient.fvec.y);
	obj->orient.fvec.z = SWAPINT(obj->orient.fvec.z);
	obj->orient.uvec.x = SWAPINT(obj->orient.uvec.x);
	obj->orient.uvec.y = SWAPINT(obj->orient.uvec.y);
	obj->orient.uvec.z = SWAPINT(obj->orient.uvec.z);
	obj->size          = SWAPINT(obj->size);
	obj->shields       = SWAPINT(obj->shields);
	obj->last_pos.x    = SWAPINT(obj->last_pos.x);
	obj->last_pos.y    = SWAPINT(obj->last_pos.y);
	obj->last_pos.z    = SWAPINT(obj->last_pos.z);
	obj->lifeleft      = SWAPINT(obj->lifeleft);
	
	switch (obj->movement_type)
	{
		case MT_PHYSICS:
			obj->mtype.phys_info.velocity.x  = SWAPINT(obj->mtype.phys_info.velocity.x);
			obj->mtype.phys_info.velocity.y  = SWAPINT(obj->mtype.phys_info.velocity.y);
			obj->mtype.phys_info.velocity.z  = SWAPINT(obj->mtype.phys_info.velocity.z);
			obj->mtype.phys_info.thrust.x    = SWAPINT(obj->mtype.phys_info.thrust.x);
			obj->mtype.phys_info.thrust.y    = SWAPINT(obj->mtype.phys_info.thrust.y);
			obj->mtype.phys_info.thrust.z    = SWAPINT(obj->mtype.phys_info.thrust.z);
			obj->mtype.phys_info.mass        = SWAPINT(obj->mtype.phys_info.mass);
			obj->mtype.phys_info.drag        = SWAPINT(obj->mtype.phys_info.drag);
			obj->mtype.phys_info.brakes      = SWAPINT(obj->mtype.phys_info.brakes);
			obj->mtype.phys_info.rotvel.x    = SWAPINT(obj->mtype.phys_info.rotvel.x);
			obj->mtype.phys_info.rotvel.y    = SWAPINT(obj->mtype.phys_info.rotvel.y);
			obj->mtype.phys_info.rotvel.z    = SWAPINT(obj->mtype.phys_info.rotvel.z);
			obj->mtype.phys_info.rotthrust.x = SWAPINT(obj->mtype.phys_info.rotthrust.x);
			obj->mtype.phys_info.rotthrust.y = SWAPINT(obj->mtype.phys_info.rotthrust.y);
			obj->mtype.phys_info.rotthrust.z = SWAPINT(obj->mtype.phys_info.rotthrust.z);
			obj->mtype.phys_info.turnroll    = SWAPSHORT(obj->mtype.phys_info.turnroll);
			obj->mtype.phys_info.flags       = SWAPSHORT(obj->mtype.phys_info.flags);
			break;
			
		case MT_SPINNING:
			obj->mtype.spin_rate.x = SWAPINT(obj->mtype.spin_rate.x);
			obj->mtype.spin_rate.y = SWAPINT(obj->mtype.spin_rate.y);
			obj->mtype.spin_rate.z = SWAPINT(obj->mtype.spin_rate.z);
			break;
	}
	
	switch (obj->control_type)
	{
		case CT_WEAPON:
			obj->ctype.laser_info.parent_type      = SWAPSHORT(obj->ctype.laser_info.parent_type);
			obj->ctype.laser_info.parent_num       = SWAPSHORT(obj->ctype.laser_info.parent_num);
			obj->ctype.laser_info.parent_signature = SWAPINT(obj->ctype.laser_info.parent_signature);
			obj->ctype.laser_info.creation_time    = SWAPINT(obj->ctype.laser_info.creation_time);
			obj->ctype.laser_info.last_hitobj      = SWAPSHORT(obj->ctype.laser_info.last_hitobj);
			obj->ctype.laser_info.track_goal       = SWAPSHORT(obj->ctype.laser_info.track_goal);
			obj->ctype.laser_info.multiplier       = SWAPINT(obj->ctype.laser_info.multiplier);
			break;
			
		case CT_EXPLOSION:
			obj->ctype.expl_info.spawn_time    = SWAPINT(obj->ctype.expl_info.spawn_time);
			obj->ctype.expl_info.delete_time   = SWAPINT(obj->ctype.expl_info.delete_time);
			obj->ctype.expl_info.delete_objnum = SWAPSHORT(obj->ctype.expl_info.delete_objnum);
			obj->ctype.expl_info.attach_parent = SWAPSHORT(obj->ctype.expl_info.attach_parent);
			obj->ctype.expl_info.prev_attach   = SWAPSHORT(obj->ctype.expl_info.prev_attach);
			obj->ctype.expl_info.next_attach   = SWAPSHORT(obj->ctype.expl_info.next_attach);
			break;
			
		case CT_MORPH:
		case CT_AI:
			if (native_ai_format && d1_in_d2_ai_swap_object_for_context(obj, context)) break;
			obj->ctype.ai_info.hide_segment           = SWAPSHORT(obj->ctype.ai_info.hide_segment);
			obj->ctype.ai_info.hide_index             = SWAPSHORT(obj->ctype.ai_info.hide_index);
			obj->ctype.ai_info.path_length            = SWAPSHORT(obj->ctype.ai_info.path_length);
			obj->ctype.ai_info.danger_laser_num       = SWAPSHORT(obj->ctype.ai_info.danger_laser_num);
			obj->ctype.ai_info.danger_laser_signature = SWAPINT(obj->ctype.ai_info.danger_laser_signature);
			obj->ctype.ai_info.dying_start_time       = SWAPINT(obj->ctype.ai_info.dying_start_time);
			break;
			
		case CT_LIGHT:
			obj->ctype.light_info.intensity = SWAPINT(obj->ctype.light_info.intensity);
			break;
			
		case CT_POWERUP:
			obj->ctype.powerup_info.count         = SWAPINT(obj->ctype.powerup_info.count);
			obj->ctype.powerup_info.creation_time = SWAPINT(obj->ctype.powerup_info.creation_time);
			obj->ctype.powerup_info.flags         = SWAPINT(obj->ctype.powerup_info.flags);
			break;
	}
	
	switch (obj->render_type)
	{
		case RT_MORPH:
		case RT_POLYOBJ:
		case RT_NONE: // HACK below
		{
			int i;
			if (obj->render_type == RT_NONE && obj->type != OBJ_GHOST) // HACK: when a player is dead or not connected yet, clients still expect to get polyobj data - even if render_type == RT_NONE at this time.
				break;
			obj->rtype.pobj_info.model_num                = SWAPINT(obj->rtype.pobj_info.model_num);
			for (i=0;i<MAX_SUBMODELS;i++)
			{
				obj->rtype.pobj_info.anim_angles[i].p = SWAPSHORT(obj->rtype.pobj_info.anim_angles[i].p);
				obj->rtype.pobj_info.anim_angles[i].b = SWAPSHORT(obj->rtype.pobj_info.anim_angles[i].b);
				obj->rtype.pobj_info.anim_angles[i].h = SWAPSHORT(obj->rtype.pobj_info.anim_angles[i].h);
			}
			obj->rtype.pobj_info.subobj_flags             = SWAPINT(obj->rtype.pobj_info.subobj_flags);
			obj->rtype.pobj_info.tmap_override            = SWAPINT(obj->rtype.pobj_info.tmap_override);
			obj->rtype.pobj_info.alt_textures             = SWAPINT(obj->rtype.pobj_info.alt_textures);
			break;
		}
			
		case RT_WEAPON_VCLIP:
		case RT_HOSTAGE:
		case RT_POWERUP:
		case RT_THRUSTER:
		case RT_FIREBALL:
			obj->rtype.vclip_info.vclip_num = SWAPINT(obj->rtype.vclip_info.vclip_num);
			obj->rtype.vclip_info.frametime = SWAPINT(obj->rtype.vclip_info.frametime);
			break;
			
		case RT_LASER:
			break;
			
	}
	return 1;
}

void object_rw_swap(object_rw *obj, int swap, int native_ai_format)
{
	object_rw_swap_for_context(obj, swap, native_ai_format, NULL);
}

void set_homing_update_rate(int update_rate, int original_homing) {
	idealHomerFPS = update_rate;
	idealHomerFrameTime = F1_0 / update_rate;
	currentHomerFrameTime = 0;
	originalHoming = original_homing;

	//	Set value to determine whether homing missile can see target.
	//	The lower frametime is, the more likely that it can see its target.
	if (!d1_in_d2_configure_homing(idealHomerFrameTime)) {
		Min_acquirable_dot = MIN_TRACKABLE_DOT;
		if (original_homing)
			Min_trackable_dot = homing_compat_d2_original_retention_dot(
				idealHomerFrameTime, Min_acquirable_dot);
		else
			Min_trackable_dot = homing_compat_d1_retention_dot(idealHomerFrameTime,
				Min_acquirable_dot);
	}

	con_printf(CON_DEBUG, "Homing update rate: %d (%s)\n", update_rate,
		original_homing ? "original" : "redux");
}
