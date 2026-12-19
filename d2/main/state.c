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
 * Functions to save/restore game state.
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "pstypes.h"
#include "inferno.h"
#include "segment.h"
#include "textures.h"
#include "wall.h"
#include "object.h"
#include "gamemine.h"
#include "dxxerror.h"
#include "gamefont.h"
#include "gameseg.h"
#include "switch.h"
#ifdef DXX_XL_RUNTIME
#include "trigger_state.h"
#include "preview.h"
#include "pog_resources.h"
#include "slow_motion_runtime.h"
#include "camera_collision.h"
#include "doors.h"
#include "cloak.h"
#endif
#include "game.h"
#include "effects.h"
#include "endlevel.h"
#include "newmenu.h"
#include "fuelcen.h"
#include "hash.h"
#include "key.h"
#include "piggy.h"
#include "player.h"
#include "cntrlcen.h"
#include "morph.h"
#include "polyobj.h"
#include "weapon.h"
#include "render.h"
#include "gameseq.h"
#include "gauges.h"
#include "newdemo.h"
#include "automap.h"
#include "secretarea.h"
#include "piggy.h"
#include "paging.h"
#include "titles.h"
#include "text.h"
#include "mission.h"
#include "pcx.h"
#include "u_mem.h"
#include "args.h"
#include "ai.h"
#include "d1_in_d2/d1_in_d2_ai.h"
#include "d1_in_d2/d1_in_d2.h"
#include "d1_in_d2/d1_in_d2_levels.h"
#include "fireball.h"
#include "controls.h"
#include "laser.h"
#include "state.h"
#include "object_decode_context.h"
#include "android_crash_handler.h"
#ifdef __ANDROID__
#include "android_pause.h"
#endif
#include "collide.h"
#include "multi.h"
#include "escort.h"
#include "guidebot_save_io.h"
#include "escort_owner_policy.h"
#include "gr.h"
#include "palette.h"
#ifdef OGL
#include "ogl_init.h"
#endif
#include "physfsx.h"
#include "input_demo_hooks.h"
#include "input_demo_replay.h"
#ifdef __ANDROID__
#include "android_resume_pilot.h"
#include "android_rewind.h"
#include "android_save_meta.h"
#include "state_android_shared.h"
#include "state_checkpoint.h"
#include "android_save_probe.h"
#include "coop_save.h"
#include "coop/coop_powerup_duplication.h"
#include "coop/coop_recovery.h"
#include "coop/coop_restore_remap.h"
#include "coop_indicator_lines.h"
#include "android_log.h"
#include "android_profile.h"
#include "config.h"
#endif

// Version 36 uses original static AI records for native D1 actors
// Version 37 appends full-width relative Fusion, refueling and collision clocks
// Version 38 records the session Guidebot routing algorithm
// Version 39 binds imported D1 optional asset IDs before the object array
// Version 40 also binds original base and custom definition sources
// Versions 41 (D2) and 42 (D1-in-D2) preserve Guidebot runtime state
// Versions 45 (D2) and 46 (D1-in-D2) preserve active guided missile ownership
#define STATE_GUIDED_RUNTIME_VERSION 45
#ifdef __ANDROID__
#include "android_save_format.h"
#define STATE_VERSION ANDROID_D2_SAVE_VERSION
#else
#include "save_epoch_format.h"
#define STATE_VERSION SAVE_EPOCH_D2_VERSION
#endif
#define STATE_GUIDEBOT_ROUTING_VERSION 38
#define STATE_D1_TRIGGER_STORAGE_VERSION       34
#define STATE_D1_BOSS_STATE_VERSION 33
#define STATE_D1_AI_STORAGE_VERSION 32
#define STATE_AUTOSELECT_RUNTIME_VERSION 31
#define STATE_COMPATIBLE_VERSION 20
#define STATE_RUNTIME_VERSION 23
#define STATE_FIDELITY_VERSION 23
#define STATE_EFFECT_RUNTIME_VERSION 24
#define STATE_AI_PATH_RUNTIME_VERSION 25
#define STATE_OBJECT_SIGNATURE_RUNTIME_VERSION 26
#define STATE_FX_RNG_RUNTIME_VERSION 27
#define STATE_SECRET_AREA_RUNTIME_VERSION 29
#define STATE_SECRET_AREA_IDENTITY_VERSION 30
// 0 - Put DGSS (Descent Game State Save) id at tof.
// 1 - Added Difficulty level save
// 2 - Added cheats.enabled flag
// 3 - Added between levels save.
// 4 - Added mission support
// 5 - Mike changed ai and object structure.
// 6 - Added buggin' cheat save
// 7 - Added other cheat saves and game_id.
// 8 - Added AI stuff for escort and thief.
// 9 - Save palette with screen shot
// 12- Saved last_was_super array
// 13- Saved palette flash stuff
// 14- Save cloaking wall stuff
// 15- Save additional ai info
// 16- Save Light_subtracted
// 17- New marker save
// 18- Took out saving of old cheat status
// 19- Saved cheats.enabled flag
// 20- First_secret_visit
// 22- Omega_charge
// 23- Store thumbnail as raw RGB instead of indexed + palette
//     Save deterministic runtime state for checkpoint fidelity:
//     transient weapon, morph, wall, reactor, afterburner state,
//     transient AI awareness and aim state
// 24- Save effect loop time and runtime effect overrides so animated
//     wall/object textures restore deterministically from saves/checkpoints
// 25- Save AI path allocator timing and player path cursors for replay checkpoints
// 26- Save object signature seed for deterministic post-checkpoint object creation
// 27- Save FX RNG state and call count for deterministic checkpoint replay
// 28- Save difficulty change history for mid-level difficulty edits
// 29- Save generated secret-area found bits

#define NUM_SAVES 10
#define THUMBNAIL_W 100
#define THUMBNAIL_H 50
#define THUMBNAIL_PALETTE_BYTES (256*3)
#define THUMBNAIL_RGB_BYTES (THUMBNAIL_W * THUMBNAIL_H * 3)
#define STATE_THUMBNAIL_PALETTE_VERSION 9
#define STATE_THUMBNAIL_RGB_VERSION 23
#define DESC_LENGTH 20

extern void apply_all_changed_light(void);

extern int Do_appearance_effect;

extern int Physics_cheat_flag;

int state_save_all_sub(char *filename, char *desc);
int state_restore_all_sub(char *filename, int secret_restore);
int copy_file(char *old_file, char *new_file);

int state_runtime_version(void)
{
	return STATE_RUNTIME_VERSION;
}

extern int First_secret_visit;
extern int Final_boss_is_dead;

#ifdef __ANDROID__
#include "state_android_shared.h"
#include "mod_save_compat.h"

static PHYSFS_sint64 state_android_physfs_raw_length(struct PHYSFS_File *file)
{
	return PHYSFS_fileLength(file);
}

static int state_android_physfs_raw_eof(struct PHYSFS_File *file)
{
	return PHYSFS_eof(file);
}

static PHYSFS_sint64 state_android_physfs_raw_read(struct PHYSFS_File *file,
	void *buffer,
	PHYSFS_uint32 obj_size,
	PHYSFS_uint32 obj_count)
{
	return PHYSFS_readBytes(file, buffer, (PHYSFS_uint64)obj_size * obj_count) / obj_size;
}

static PHYSFS_sint64 state_android_physfs_raw_write(struct PHYSFS_File *file,
	const void *buffer,
	PHYSFS_uint32 obj_size,
	PHYSFS_uint32 obj_count)
{
	return PHYSFS_writeBytes(file, buffer, (PHYSFS_uint64)obj_size * obj_count) / obj_size;
}

static int state_android_physfs_raw_close(struct PHYSFS_File *file)
{
	return PHYSFS_close(file);
}

#define PHYSFS_file rewind_file
#define PHYSFS_read rewind_file_read
#define PHYSFS_write rewind_file_write
#define PHYSFS_seek rewind_file_seek
#define PHYSFS_tell rewind_file_tell
#define PHYSFS_fileLength rewind_file_length
#define PHYSFS_eof rewind_file_eof
#define PHYSFS_close state_android_close_file
#define PHYSFS_writeSLE16 rewind_file_write_sle16
#define PHYSFS_writeSLE32 rewind_file_write_sle32
#define PHYSFSX_openReadBuffered state_android_open_read_buffered
#define PHYSFSX_openWriteBuffered state_android_open_write_buffered
#define PHYSFSX_readInt rewind_file_read_int
#define PHYSFSX_readShort rewind_file_read_short
#define PHYSFSX_readByte rewind_file_read_byte
#define PHYSFSX_readFix rewind_file_read_fix
#define PHYSFSX_readFixAng rewind_file_read_fixang
#define PHYSFSX_readSXE16 rewind_file_read_sxe16
#define PHYSFSX_readSXE32 rewind_file_read_sxe32
#define PHYSFSX_readVector(v, fp) rewind_file_read_vector((fp), (v))
#define PHYSFSX_readVectorX rewind_file_read_vector_x
#define PHYSFSX_readAngleVec(v, fp) rewind_file_read_anglevec((fp), (v))
#define PHYSFSX_readAngleVecX rewind_file_read_anglevec_x
#define PHYSFSX_writeFix rewind_file_write_fix
#define PHYSFSX_writeU8 rewind_file_write_u8
#define PHYSFSX_writeVector rewind_file_write_vector
#endif

#ifdef __ANDROID__
static int state_android_remap_escort_owner(const coop_save_metadata *meta)
{
	int original_slot_by_current_slot[MAX_PLAYERS];
	unsigned char eligible[MAX_PLAYERS];
	int player_count = N_players < MAX_PLAYERS ? N_players : MAX_PLAYERS;
	int current_slot;
	int saved_owner;

	if (!meta)
		return -1;
	saved_owner = meta->escort_owner_player;
	if (saved_owner < 0 || saved_owner >= MAX_PLAYERS)
		return -1;

	for (current_slot = 0; current_slot < player_count; current_slot++) {
		int meta_index;

		original_slot_by_current_slot[current_slot] = -1;
		eligible[current_slot] = (unsigned char) escort_owner_slot_eligible(
		    current_slot,
		    player_count,
		    Players[current_slot].connected == CONNECT_PLAYING,
		    Netgame.host_is_obs != 0);
		if (!eligible[current_slot])
			continue;
		meta_index = coop_find_player_in_metadata(
			Players[current_slot].callsign,
			Netgame.players[current_slot].client_id,
			meta);
		if (meta_index >= 0 && meta_index < meta->num_active_players &&
		    meta->active_players[meta_index].original_slot == saved_owner)
			original_slot_by_current_slot[current_slot] =
			    meta->active_players[meta_index].original_slot;
	}
	return escort_owner_remap_saved_slot(
	    saved_owner,
	    original_slot_by_current_slot,
	    eligible,
	    player_count);
}

static int state_android_first_eligible_escort_owner(void)
{
	unsigned char eligible[MAX_PLAYERS];
	int player_count = N_players < MAX_PLAYERS ? N_players : MAX_PLAYERS;
	int i;

	for (i = 0; i < player_count; ++i)
		eligible[i] = (unsigned char) escort_owner_slot_eligible(
		    i,
		    player_count,
		    Players[i].connected == CONNECT_PLAYING,
		    Netgame.host_is_obs != 0);
	return escort_owner_first_eligible_slot(eligible, player_count);
}
#endif

#ifndef __ANDROID__
static PHYSFS_sint64 state_android_physfs_raw_length(struct PHYSFS_File *file)
{
	return PHYSFS_fileLength(file);
}

static int state_android_physfs_raw_eof(struct PHYSFS_File *file)
{
	return PHYSFS_eof(file);
}

static PHYSFS_sint64 state_android_physfs_raw_read(struct PHYSFS_File *file,
	void *buffer,
	PHYSFS_uint32 obj_size,
	PHYSFS_uint32 obj_count)
{
	return PHYSFS_read(file, buffer, obj_size, obj_count);
}

static PHYSFS_sint64 state_android_physfs_raw_write(struct PHYSFS_File *file,
	const void *buffer,
	PHYSFS_uint32 obj_size,
	PHYSFS_uint32 obj_count)
{
	return PHYSFS_write(file, buffer, obj_size, obj_count);
}

static int state_android_physfs_raw_close(struct PHYSFS_File *file)
{
	return PHYSFS_close(file);
}
#endif

#include "autoselect_runtime.h"
#include "cadence_runtime.h"
#include "wiggle_phase_runtime.h"
#include "save_epoch_runtime.h"
#include "seismic_runtime.h"

extern fix64 Time_flash_last_played;
#include "fusion_autofire_runtime.h"

static fix state_time_to_delta_fix(fix64 time_value)
{
	fix64 delta = time_value - GameTime64;
	fix64 min_delta = (fix64)(F1_0 * (-18000));
	fix64 max_delta = (fix64)(F1_0 * 18000);

	if (delta < min_delta)
		return (fix)min_delta;
	if (delta > max_delta)
		return (fix)max_delta;
	return (fix)delta;
}

static void state_write_time_delta(PHYSFS_file *fp, fix64 time_value)
{
	fix delta = state_time_to_delta_fix(time_value);
	PHYSFS_write(fp, &delta, sizeof(delta), 1);
}

static fix64 state_read_time_delta(PHYSFS_file *fp, int swap)
{
	return (fix64)PHYSFSX_readSXE32(fp, swap);
}

static void state_write_fix64_value(PHYSFS_file *fp, fix64 value)
{
	PHYSFS_uint32 low, high;
	PHYSFS_uint64 raw_value;

	raw_value = (PHYSFS_uint64)value;
	low = (PHYSFS_uint32)(raw_value & 0xffffffffu);
	high = (PHYSFS_uint32)(raw_value >> 32);
	PHYSFS_write(fp, &low, sizeof(low), 1);
	PHYSFS_write(fp, &high, sizeof(high), 1);
}

static fix64 state_read_fix64_value(PHYSFS_file *fp, int swap)
{
	PHYSFS_uint32 low, high;
	PHYSFS_uint64 raw_value;

	low = (PHYSFS_uint32)PHYSFSX_readSXE32(fp, swap);
	high = (PHYSFS_uint32)PHYSFSX_readSXE32(fp, swap);
	raw_value = ((PHYSFS_uint64)high << 32) | (PHYSFS_uint64)low;
	return (fix64)raw_value;
}

static void state_write_physics_info(PHYSFS_file *fp, physics_info *phys_info)
{
	PHYSFSX_writeVector(fp, &phys_info->velocity);
	PHYSFSX_writeVector(fp, &phys_info->thrust);
	PHYSFS_write(fp, &phys_info->mass, sizeof(phys_info->mass), 1);
	PHYSFS_write(fp, &phys_info->drag, sizeof(phys_info->drag), 1);
	PHYSFS_write(fp, &phys_info->brakes, sizeof(phys_info->brakes), 1);
	PHYSFSX_writeVector(fp, &phys_info->rotvel);
	PHYSFSX_writeVector(fp, &phys_info->rotthrust);
	PHYSFS_write(fp, &phys_info->turnroll, sizeof(phys_info->turnroll), 1);
	PHYSFS_write(fp, &phys_info->flags, sizeof(phys_info->flags), 1);
}

static void state_read_physics_info(PHYSFS_file *fp, int swap, physics_info *phys_info)
{
	/* Vector helpers use fixed little-endian bytes; raw scalars use save order */
	PHYSFSX_readVector(&phys_info->velocity, fp);
	PHYSFSX_readVector(&phys_info->thrust, fp);
	phys_info->mass = PHYSFSX_readSXE32(fp, swap);
	phys_info->drag = PHYSFSX_readSXE32(fp, swap);
	phys_info->brakes = PHYSFSX_readSXE32(fp, swap);
	PHYSFSX_readVector(&phys_info->rotvel, fp);
	PHYSFSX_readVector(&phys_info->rotthrust, fp);
	phys_info->turnroll = (fixang)PHYSFSX_readSXE16(fp, swap);
	phys_info->flags = (ushort)PHYSFSX_readSXE16(fp, swap);
}

static void state_clear_stuck_object_state(void)
{
	int i;

	Num_stuck_objects = 0;
	for (i = 0; i < MAX_STUCK_OBJECTS; i++) {
		Stuck_objects[i].objnum = -1;
		Stuck_objects[i].wallnum = -1;
		Stuck_objects[i].signature = 0;
	}
}

static void state_clear_controlcen_runtime_state(void)
{
	Last_time_cc_vis_check = 0;
	controlcen_death_silence = 0;
}

static void state_clear_afterburner_runtime_state(void)
{
	memset(Last_afterburner_time, 0, sizeof(Last_afterburner_time));
}

static int state_effect_has_runtime_override(int effect_num, fix64 effect_loop_time)
{
	int frame_count;
	fix time_left;
	eclip *ec;

	ec = &Effects[effect_num];
	effect_get_loop_state(ec, effect_loop_time, &frame_count, &time_left);
	if (ec->flags & (EF_ONE_SHOT | EF_STOPPED))
		return 1;
	if (ec->segnum != -1)
		return 1;
	if (ec->frame_count != frame_count)
		return 1;
	if (ec->time_left != time_left)
		return 1;
	return 0;
}

static void state_write_effect_runtime_state(PHYSFS_file *fp, fix64 effect_loop_time)
{
	int count, dynamic_flags, i;
#ifdef DXX_XL_CHECKPOINT_EXPORT
	extern void xl_checkpoint_effect_offset(struct PHYSFS_File *file);
	xl_checkpoint_effect_offset(fp);
#endif
#ifdef __ANDROID__
	mod_save_effect_offset(fp);
#endif

	count = 0;
	state_write_fix64_value(fp, effect_loop_time);
	for (i = 0; i < Num_effects; i++)
		if (state_effect_has_runtime_override(i, effect_loop_time))
			count++;

	PHYSFS_write(fp, &count, sizeof(count), 1);
	for (i = 0; i < Num_effects; i++) {
		if (!state_effect_has_runtime_override(i, effect_loop_time))
			continue;

		dynamic_flags = Effects[i].flags & (EF_ONE_SHOT | EF_STOPPED);
		PHYSFS_write(fp, &i, sizeof(i), 1);
		PHYSFS_write(fp, &Effects[i].time_left, sizeof(Effects[i].time_left), 1);
		PHYSFS_write(fp, &Effects[i].frame_count, sizeof(Effects[i].frame_count), 1);
		PHYSFS_write(fp, &dynamic_flags, sizeof(dynamic_flags), 1);
		PHYSFS_write(fp, &Effects[i].segnum, sizeof(Effects[i].segnum), 1);
		PHYSFS_write(fp, &Effects[i].sidenum, sizeof(Effects[i].sidenum), 1);
		PHYSFS_write(fp, &Effects[i].dest_bm_num, sizeof(Effects[i].dest_bm_num), 1);
	}
}

static void state_read_effect_runtime_state(PHYSFS_file *fp, int swap, int apply, int version, fix64 default_effect_loop_time)
{
#ifdef __ANDROID__
	if (version >= STATE_EFFECT_RUNTIME_VERSION) {
		mod_save_read_effects(fp, swap, apply);
		return;
	}
#endif
	fix64 effect_loop_time;
	int count, dynamic_flags, i;

	effect_loop_time = default_effect_loop_time;
	if (version >= STATE_EFFECT_RUNTIME_VERSION)
		effect_loop_time = state_read_fix64_value(fp, swap);

	if (version < STATE_EFFECT_RUNTIME_VERSION) {
		if (apply)
			reset_special_effects_to_time(effect_loop_time);
		return;
	}

	count = PHYSFSX_readSXE32(fp, swap);
	if (apply)
		reset_special_effects_to_time(effect_loop_time);

	for (i = 0; i < count; i++) {
		int dest_bm_num, effect_num, frame_count, segnum, sidenum;
		fix time_left;

		effect_num = PHYSFSX_readSXE32(fp, swap);
		time_left = PHYSFSX_readSXE32(fp, swap);
		frame_count = PHYSFSX_readSXE32(fp, swap);
		dynamic_flags = PHYSFSX_readSXE32(fp, swap);
		segnum = PHYSFSX_readSXE32(fp, swap);
		sidenum = PHYSFSX_readSXE32(fp, swap);
		dest_bm_num = PHYSFSX_readSXE32(fp, swap);

		if (!apply)
			continue;
		if (effect_num < 0 || effect_num >= Num_effects)
			continue;

		Effects[effect_num].time_left = time_left;
		Effects[effect_num].frame_count = frame_count;
		Effects[effect_num].flags =
			(Effects[effect_num].flags & ~(EF_ONE_SHOT | EF_STOPPED)) |
			(dynamic_flags & (EF_ONE_SHOT | EF_STOPPED));
		Effects[effect_num].segnum = segnum;
		Effects[effect_num].sidenum = sidenum;
		Effects[effect_num].dest_bm_num = dest_bm_num;
	}

	if (!apply)
		return;

	for (i = 0; i < Num_effects; i++)
		effect_apply_bitmap_state(i);
}

static void state_write_weapon_fidelity_state(PHYSFS_file *fp)
{
	int i;

	for (i = 0; i <= Highest_object_index; i++) {
		if (Objects[i].type == OBJ_NONE || Objects[i].control_type != CT_WEAPON)
			continue;
		PHYSFS_write(fp, &Objects[i].ctype.laser_info.creation_framecount,
			sizeof(Objects[i].ctype.laser_info.creation_framecount), 1);
		PHYSFS_write(fp, Objects[i].ctype.laser_info.hitobj_list,
			sizeof(Objects[i].ctype.laser_info.hitobj_list[0]), DXX_CLASSIC_MAX_OBJECTS);
	}
}

static void state_read_weapon_fidelity_state(PHYSFS_file *fp, int swap, int apply)
{
	int i;

	for (i = 0; i <= Highest_object_index; i++) {
		int creation_framecount;
		ubyte scratch_hitobj_list[DXX_CLASSIC_MAX_OBJECTS];
		ubyte *hitobj_list;

		if (Objects[i].type == OBJ_NONE || Objects[i].control_type != CT_WEAPON)
			continue;

		creation_framecount = PHYSFSX_readSXE32(fp, swap);
		hitobj_list = apply ? Objects[i].ctype.laser_info.hitobj_list : scratch_hitobj_list;
		PHYSFS_read(fp, hitobj_list, sizeof(hitobj_list[0]), DXX_CLASSIC_MAX_OBJECTS);
		if (apply)
			Objects[i].ctype.laser_info.creation_framecount = creation_framecount;
	}
}

static void state_write_morph_state(PHYSFS_file *fp)
{
	int active_morphs = 0;
	int i, j;

	for (i = 0; i < MAX_MORPH_OBJECTS; i++)
		if (morph_slot_is_active(&morph_objects[i]))
			active_morphs++;

	PHYSFS_write(fp, &active_morphs, sizeof(active_morphs), 1);
	for (i = 0; i < MAX_MORPH_OBJECTS; i++) {
		int objnum;
		morph_data *md;

		if (!morph_slot_is_active(&morph_objects[i]))
			continue;

		md = &morph_objects[i];
		objnum = (int)(md->obj - Objects);
		PHYSFS_write(fp, &objnum, sizeof(objnum), 1);
		PHYSFS_write(fp, &md->Morph_sig, sizeof(md->Morph_sig), 1);
		for (j = 0; j < MAX_VECS; j++)
			PHYSFSX_writeVector(fp, &md->morph_vecs[j]);
		for (j = 0; j < MAX_VECS; j++)
			PHYSFSX_writeVector(fp, &md->morph_deltas[j]);
		for (j = 0; j < MAX_VECS; j++)
			PHYSFS_write(fp, &md->morph_times[j], sizeof(md->morph_times[j]), 1);
		for (j = 0; j < MAX_SUBMODELS; j++)
			PHYSFS_write(fp, &md->submodel_active[j], sizeof(md->submodel_active[j]), 1);
		for (j = 0; j < MAX_SUBMODELS; j++)
			PHYSFS_write(fp, &md->n_morphing_points[j], sizeof(md->n_morphing_points[j]), 1);
		for (j = 0; j < MAX_SUBMODELS; j++)
			PHYSFS_write(fp, &md->submodel_startpoints[j], sizeof(md->submodel_startpoints[j]), 1);
		PHYSFS_write(fp, &md->n_submodels_active, sizeof(md->n_submodels_active), 1);
		PHYSFS_write(fp, &md->morph_save_control_type, sizeof(md->morph_save_control_type), 1);
		PHYSFS_write(fp, &md->morph_save_movement_type, sizeof(md->morph_save_movement_type), 1);
		state_write_physics_info(fp, &md->morph_save_phys_info);
	}
}

static void state_read_morph_state(PHYSFS_file *fp, int swap, int apply, const morph_slot_layout *layout)
{
	int active_morphs = PHYSFSX_readSXE32(fp, swap);
	int next_slot = 0;
	int i, j;

	for (i = 0; i < active_morphs; i++) {
		int objnum = PHYSFSX_readSXE32(fp, swap);
		int morph_sig = PHYSFSX_readSXE32(fp, swap);
		morph_data *md = NULL;
		int model_parts = 0;

		if (apply && next_slot < MAX_MORPH_OBJECTS && objnum >= 0 && objnum <= Highest_object_index &&
			Objects[objnum].type != OBJ_NONE && Objects[objnum].signature == morph_sig &&
			Objects[objnum].render_type == RT_MORPH) {
			md = &morph_objects[layout->slots[next_slot++]];
			memset(md, 0, sizeof(*md));
			md->obj = &Objects[objnum];
			md->Morph_sig = morph_sig;
			model_parts = Polygon_models[md->obj->rtype.pobj_info.model_num].n_models;
		}

		for (j = 0; j < MAX_VECS; j++) {
			vms_vector value;
			PHYSFSX_readVector(&value, fp);
			if (md)
				md->morph_vecs[j] = value;
		}
		for (j = 0; j < MAX_VECS; j++) {
			vms_vector value;
			PHYSFSX_readVector(&value, fp);
			if (md)
				md->morph_deltas[j] = value;
		}
		for (j = 0; j < MAX_VECS; j++) {
			fix value = PHYSFSX_readSXE32(fp, swap);
			if (md)
				md->morph_times[j] = value;
		}
		for (j = 0; j < MAX_SUBMODELS; j++) {
			int value = PHYSFSX_readSXE32(fp, swap);
			if (md)
				md->submodel_active[j] = value;
		}
		for (j = 0; j < MAX_SUBMODELS; j++) {
			int value = PHYSFSX_readSXE32(fp, swap);
			if (md)
				md->n_morphing_points[j] = j < model_parts ? value : 0;
		}
		for (j = 0; j < MAX_SUBMODELS; j++) {
			int value = PHYSFSX_readSXE32(fp, swap);
			if (md)
				md->submodel_startpoints[j] = j < model_parts ? value : 0;
		}
		{
			int n_submodels_active = PHYSFSX_readSXE32(fp, swap);
			ubyte morph_save_control_type;
			ubyte morph_save_movement_type;
			physics_info morph_save_phys_info;

			PHYSFS_read(fp, &morph_save_control_type, sizeof(morph_save_control_type), 1);
			PHYSFS_read(fp, &morph_save_movement_type, sizeof(morph_save_movement_type), 1);
			state_read_physics_info(fp, swap, &morph_save_phys_info);
			if (md) {
				md->n_submodels_active = n_submodels_active;
				md->morph_save_control_type = morph_save_control_type;
				md->morph_save_movement_type = morph_save_movement_type;
				md->morph_save_phys_info = morph_save_phys_info;
			}
		}
	}
}

static void state_write_stuck_object_state(PHYSFS_file *fp)
{
	int i, count = 0;

	for (i = 0; i < MAX_STUCK_OBJECTS; i++)
		if (Stuck_objects[i].wallnum != -1)
			count++;
	PHYSFS_write(fp, &count, sizeof(count), 1);
	for (i = 0; i < MAX_STUCK_OBJECTS; i++) {
		PHYSFS_write(fp, &Stuck_objects[i].objnum, sizeof(Stuck_objects[i].objnum), 1);
		PHYSFS_write(fp, &Stuck_objects[i].wallnum, sizeof(Stuck_objects[i].wallnum), 1);
		PHYSFS_write(fp, &Stuck_objects[i].signature, sizeof(Stuck_objects[i].signature), 1);
	}
}

static void state_read_stuck_object_state(PHYSFS_file *fp, int swap, int apply)
{
	int i, active = 0;

	(void)PHYSFSX_readSXE32(fp, swap);

	for (i = 0; i < MAX_STUCK_OBJECTS; i++) {
		short objnum = (short)PHYSFSX_readSXE16(fp, swap);
		short wallnum = (short)PHYSFSX_readSXE16(fp, swap);
		int signature = PHYSFSX_readSXE32(fp, swap);

		if (!apply)
			continue;

		Stuck_objects[i].objnum = objnum;
		Stuck_objects[i].wallnum = wallnum;
		Stuck_objects[i].signature = signature;
		if (wallnum != -1)
			active++;
	}

	if (apply)
		Num_stuck_objects = active;
}

static void state_write_controlcen_runtime_state(PHYSFS_file *fp)
{
	state_write_time_delta(fp, Last_time_cc_vis_check);
	PHYSFS_write(fp, &controlcen_death_silence, sizeof(controlcen_death_silence), 1);
}

static void state_read_controlcen_runtime_state(PHYSFS_file *fp, int swap, int apply)
{
	fix64 last_time_cc_vis_check = GameTime64 + state_read_time_delta(fp, swap);
	fix death_silence = PHYSFSX_readSXE32(fp, swap);

	if (!apply)
		return;

	Last_time_cc_vis_check = last_time_cc_vis_check;
	controlcen_death_silence = death_silence;
}

static void state_write_afterburner_runtime_state(PHYSFS_file *fp)
{
	int i;

	for (i = 0; i < object_capacity(); i++)
		state_write_time_delta(fp, Last_afterburner_time[i]);
}

static void state_read_afterburner_runtime_state(PHYSFS_file *fp, int swap, int apply)
{
	int i;

	for (i = 0; i < object_capacity(); i++) {
		fix64 last_afterburner_time = GameTime64 + state_read_time_delta(fp, swap);
		if (apply)
			Last_afterburner_time[i] = last_afterburner_time;
	}
}

static void state_log_checkpoint_allocator_snapshot(const char *label,
	const object_runtime_state *object_state)
{
	char message[256];

	if (!label || !object_state)
		return;

	snprintf(message, sizeof(message),
		"stage=%s num=%d highest=%d sig_seed=%d free0=%d free1=%d free2=%d free3=%d",
		label,
		object_state->num_objects,
		object_state->highest_object_index,
		object_state->signature_seed,
		object_state->free_obj_list[0],
		object_state->free_obj_list[1],
		object_state->free_obj_list[2],
		object_state->free_obj_list[3]);
	message[sizeof(message) - 1] = 0;
	input_demo_append_replay_probe_message("checkpoint_allocator", NULL,
		message);
}

/* The player map is captured before coop restore replaces player objects */
typedef struct state_guided_owner {
	int player, objnum, signature;
} state_guided_owner;

static int state_guided_object_valid(int objnum, int signature, int parent_num, int parent_signature)
{
	object *obj;
	if (objnum < 0 || objnum > Highest_object_index)
		return 0;
	obj = &Objects[objnum];
	return obj->type == OBJ_WEAPON && obj->id == GUIDEDMISS_ID &&
	       !(obj->flags & OF_SHOULD_BE_DEAD) && obj->signature == signature &&
	       obj->ctype.laser_info.parent_type == OBJ_PLAYER &&
	       obj->ctype.laser_info.parent_num == parent_num &&
	       obj->ctype.laser_info.parent_signature == parent_signature;
}

static void state_restore_guided_identity(int objnum, int signature, const state_guided_owner *owner)
{
	int player = owner->player, parent;
	if (player < 0 || player >= MAX_PLAYERS ||
	    !state_guided_object_valid(objnum, signature, owner->objnum, owner->signature))
		return;
	parent = Players[player].objnum;
	if (parent < 0 || parent > Highest_object_index ||
	    Objects[parent].type != OBJ_PLAYER || Objects[parent].id != player)
		return;
	Objects[objnum].ctype.laser_info.parent_num = parent;
	Objects[objnum].ctype.laser_info.parent_signature = Objects[parent].signature;
	Guided_missile[player] = &Objects[objnum];
	Guided_missile_sig[player] = signature;
}

static int state_write_guided_state(PHYSFS_file *fp)
{
	int player;
	for (player = 0; player < MAX_PLAYERS; player++) {
		int objnum, saved_objnum = -1, signature = -1;
		int parent = Players[player].objnum;
		if (parent >= 0 && parent <= Highest_object_index &&
		    Objects[parent].type == OBJ_PLAYER && Objects[parent].id == player) {
			for (objnum = 0; objnum <= Highest_object_index; objnum++)
				if (Guided_missile[player] == &Objects[objnum] &&
				    state_guided_object_valid(objnum, Guided_missile_sig[player], parent, Objects[parent].signature)) {
					saved_objnum = objnum;
					signature = Objects[objnum].signature;
					break;
				}
		}
		if (!PHYSFS_writeSLE32(fp, saved_objnum) || !PHYSFS_writeSLE32(fp, signature))
			return 0;
	}
	return 1;
}

static int state_write_runtime_state(PHYSFS_file *fp)
{
	object_runtime_state object_state;
	ai_path_runtime_state ai_path_state;
	game_d_tick_state d_tick_state;
	laser_runtime_state laser_state;
	int has_rng_state = 0;
	int has_fx_rng_state = 0;
	int i;
	unsigned int fx_rng_call_count = 0;
	unsigned int fx_rng_state = 0;
	unsigned int rng_state = 0;

	object_get_runtime_state(&object_state);
	ai_path_get_runtime_state(&ai_path_state);
	game_get_d_tick_state(&d_tick_state);
	laser_get_runtime_state(&laser_state);
	laser_state.missile_gun &= 1;
	has_rng_state = d_rand_get_state(&rng_state);
	has_fx_rng_state = d_rand_get_stream_state(D_RNG_FX, &fx_rng_state);
	fx_rng_call_count = d_rand_get_stream_call_count(D_RNG_FX);

	state_write_time_delta(fp, Next_laser_fire_time);
	state_write_time_delta(fp, Next_missile_fire_time);
	state_write_time_delta(fp, Last_laser_fired_time);
	state_write_time_delta(fp, Next_flare_fire_time);
	state_write_time_delta(fp, Auto_fire_fusion_cannon_time);
	PHYSFS_write(fp, &Global_laser_firing_count, sizeof(Global_laser_firing_count), 1);
	PHYSFS_write(fp, &Global_missile_firing_count, sizeof(Global_missile_firing_count), 1);
	PHYSFS_write(fp, &has_rng_state, sizeof(has_rng_state), 1);
	PHYSFS_write(fp, &rng_state, sizeof(rng_state), 1);
	PHYSFS_write(fp, &has_fx_rng_state, sizeof(has_fx_rng_state), 1);
	PHYSFS_write(fp, &fx_rng_state, sizeof(fx_rng_state), 1);
	PHYSFS_write(fp, &fx_rng_call_count, sizeof(fx_rng_call_count), 1);
	PHYSFS_write(fp, &d_tick_state.count, sizeof(d_tick_state.count), 1);
	PHYSFS_write(fp, &d_tick_state.step, sizeof(d_tick_state.step), 1);
	PHYSFS_write(fp, &d_tick_state.timer, sizeof(d_tick_state.timer), 1);
	PHYSFS_write(fp, &object_state.num_objects, sizeof(object_state.num_objects), 1);
	PHYSFS_write(fp, &object_state.highest_object_index, sizeof(object_state.highest_object_index), 1);
	for (i = 0; i < object_capacity(); i++)
		PHYSFS_write(fp, &object_state.free_obj_list[i], sizeof(object_state.free_obj_list[i]), 1);
	PHYSFS_write(fp, &object_state.signature_seed, sizeof(object_state.signature_seed), 1);
	PHYSFS_write(fp, &object_state.homer_frame_count, sizeof(object_state.homer_frame_count), 1);
	PHYSFS_write(fp, &object_state.current_homer_frame_time, sizeof(object_state.current_homer_frame_time), 1);
	PHYSFS_write(fp, &object_state.do_homer_frame, sizeof(object_state.do_homer_frame), 1);
	PHYSFS_write(fp, &laser_state.fusion_charge, sizeof(laser_state.fusion_charge), 1);
	PHYSFS_write(fp, &laser_state.spreadfire_toggle, sizeof(laser_state.spreadfire_toggle), 1);
	PHYSFS_write(fp, &laser_state.missile_gun, sizeof(laser_state.missile_gun), 1);
	PHYSFS_write(fp, &laser_state.proximity_dropped, sizeof(laser_state.proximity_dropped), 1);
	PHYSFS_write(fp, &laser_state.helix_orientation, sizeof(laser_state.helix_orientation), 1);
	PHYSFS_write(fp, &laser_state.smartmines_dropped, sizeof(laser_state.smartmines_dropped), 1);
	state_write_time_delta(fp, laser_state.last_omega_fire_time);
	state_write_weapon_fidelity_state(fp);
	state_write_morph_state(fp);
	state_write_stuck_object_state(fp);
	state_write_controlcen_runtime_state(fp);
	state_write_afterburner_runtime_state(fp);
	PHYSFS_write(fp, &ai_path_state.last_tick_garbage_collected, sizeof(ai_path_state.last_tick_garbage_collected), 1);
	PHYSFS_write(fp, &ai_path_state.last_buddy_polish_path_tick, sizeof(ai_path_state.last_buddy_polish_path_tick), 1);
	PHYSFS_write(fp, &ai_path_state.player_path_length, sizeof(ai_path_state.player_path_length), 1);
	PHYSFS_write(fp, &ai_path_state.player_hide_index, sizeof(ai_path_state.player_hide_index), 1);
	PHYSFS_write(fp, &ai_path_state.player_cur_path_index, sizeof(ai_path_state.player_cur_path_index), 1);
	PHYSFS_write(fp, &ai_path_state.player_following_path_flag, sizeof(ai_path_state.player_following_path_flag), 1);
	PHYSFS_write(fp, &ai_path_state.player_goal_segment, sizeof(ai_path_state.player_goal_segment), 1);
	state_write_effect_runtime_state(fp, GameTime64);
	secret_area_write_runtime_state(fp);
	autoselect_write_runtime_state(fp);
	d1_in_d2_ai_write_saved_storage(fp);
	d1_in_d2_ai_write_boss_saved_state(fp);
	d1_in_d2_write_trigger_storage(fp);
	cadence_runtime_write(fp, GameTime64);
	PHYSFS_writeSLE32(fp, guidebot_routing_mode());
	{
		guidebot_save_stream stream = { fp, 1, 0, 1, GameTime64, 0 };
		if (!escort_save_runtime(&stream)) return 0;
	}
	return state_write_guided_state(fp) && wiggle_phase_runtime_write(fp) &&
		fusion_autofire_runtime_write(fp, Auto_fire_fusion_cannon_time) &&
		seismic_runtime_write(fp) && save_timer_active_write(fp, Time_flash_last_played);
}

/* velocity, thrust, rotvel, rotthrust; mass, drag, brakes; turnroll, flags */
#define STATE_PHYSICS_INFO_DISK_BYTES ((size_t) (4 * 3 * sizeof(int) + 3 * sizeof(int) + 2 * sizeof(short)))

static int state_runtime_read_s16(PHYSFS_file *fp, int swap, short *value)
{
	PHYSFS_sint16 raw;
	if (PHYSFS_read(fp, &raw, sizeof(raw), 1) != 1)
		return 0;
	*value = (short)(swap ? SWAPSHORT(raw) : raw);
	return 1;
}

static int state_runtime_read_s32(PHYSFS_file *fp, int swap, int *value)
{
	PHYSFS_sint32 raw;
	if (PHYSFS_read(fp, &raw, sizeof(raw), 1) != 1)
		return 0;
	*value = swap ? SWAPINT(raw) : raw;
	return 1;
}

static int state_runtime_skip(PHYSFS_file *fp, size_t bytes)
{
	PHYSFS_sint64 length = PHYSFS_fileLength(fp);
	PHYSFS_sint64 position = PHYSFS_tell(fp);
	if (length < 0 || position < 0 || position > length ||
	    bytes > (size_t)(length - position))
		return 0;
	return PHYSFS_seek(fp, position + (PHYSFS_sint64)bytes);
}

static int state_runtime_control_type_valid(unsigned char value)
{
	return value == CT_NONE || value == CT_AI || value == CT_EXPLOSION ||
	       value == CT_FLYING || value == CT_SLEW || value == CT_FLYTHROUGH ||
	       value == CT_WEAPON || value == CT_REPAIRCEN || value == CT_MORPH ||
	       value == CT_DEBRIS || value == CT_POWERUP || value == CT_LIGHT ||
	       value == CT_REMOTE || value == CT_CNTRLCEN;
}

static int state_validate_morph_runtime_state(PHYSFS_file *fp, int swap, morph_slot_layout *layout)
{
	ubyte seen[MAX_OBJECTS];
	int active_morphs, i, j;

	memset(seen, 0, sizeof(seen));
	if (!state_runtime_read_s32(fp, swap, &active_morphs) ||
	    active_morphs < 0 || active_morphs > MAX_MORPH_OBJECTS)
		return 0;
	layout->count = active_morphs;
	for (i = 0; i < active_morphs; i++) {
		int active_count = 0;
		int model_num, morph_sig, n_submodels_active, objnum;
		int active[MAX_SUBMODELS], counts[MAX_SUBMODELS], starts[MAX_SUBMODELS];
		unsigned char control_type, movement_type;

		if (!state_runtime_read_s32(fp, swap, &objnum) ||
		    !state_runtime_read_s32(fp, swap, &morph_sig) ||
		    objnum < 0 || objnum > Highest_object_index || seen[objnum] ||
		    Objects[objnum].type == OBJ_NONE || Objects[objnum].signature != morph_sig ||
		    Objects[objnum].render_type != RT_MORPH)
			return 0;
		layout->objects[i] = objnum;
		layout->signatures[i] = morph_sig;
		layout->slots[i] = i;
		seen[objnum] = 1;
		model_num = Objects[objnum].rtype.pobj_info.model_num;
		if (model_num < 0 || model_num >= N_polygon_models ||
		    Polygon_models[model_num].n_models < 1 ||
		    Polygon_models[model_num].n_models > MAX_SUBMODELS ||
		    !state_runtime_skip(fp, (size_t)MAX_VECS * 2 * 3 * sizeof(int)) ||
		    !state_runtime_skip(fp, (size_t)MAX_VECS * sizeof(int)))
			return 0;
		for (j = 0; j < MAX_SUBMODELS; j++)
			if (!state_runtime_read_s32(fp, swap, &active[j]))
				return 0;
		for (j = 0; j < MAX_SUBMODELS; j++)
			if (!state_runtime_read_s32(fp, swap, &counts[j]))
				return 0;
		for (j = 0; j < MAX_SUBMODELS; j++)
			if (!state_runtime_read_s32(fp, swap, &starts[j]))
				return 0;
		if (!state_runtime_read_s32(fp, swap, &n_submodels_active) ||
		    PHYSFS_read(fp, &control_type, sizeof(control_type), 1) != 1 ||
		    PHYSFS_read(fp, &movement_type, sizeof(movement_type), 1) != 1 ||
		    !state_runtime_skip(fp, STATE_PHYSICS_INFO_DISK_BYTES))
			return 0;
		/* Older saves can retain bounded counters from the previous occupant of a morph slot. */
		for (j = 0; j < MAX_SUBMODELS; j++) {
			if (active[j] < 0 || active[j] > 2 || counts[j] < 0 ||
			    starts[j] < 0 || starts[j] > MAX_VECS ||
			    counts[j] > MAX_VECS - starts[j] ||
			    (j >= Polygon_models[model_num].n_models && active[j]))
				return 0;
			if (active[j] == 1)
				active_count++;
		}
		if (n_submodels_active != active_count ||
		    !state_runtime_control_type_valid(control_type) ||
		    (movement_type != MT_NONE && movement_type != MT_PHYSICS &&
		     movement_type != MT_SPINNING))
			return 0;
	}
	return 1;
}

static int state_validate_stuck_runtime_state(PHYSFS_file *fp, int swap)
{
	int count, i;

	if (!state_runtime_read_s32(fp, swap, &count))
		return 0;
	(void)count;
	for (i = 0; i < MAX_STUCK_OBJECTS; i++) {
		int signature;
		short objnum, wallnum;
		if (!state_runtime_read_s16(fp, swap, &objnum) ||
		    !state_runtime_read_s16(fp, swap, &wallnum) ||
		    !state_runtime_read_s32(fp, swap, &signature))
			return 0;
		/* wallnum is the historical occupancy sentinel; inactive slots retain
		 * stale objnum/signature values after removal. */
		if (wallnum == -1)
			continue;
		if (objnum < 0 || objnum > Highest_object_index ||
		    Objects[objnum].type == OBJ_NONE || Objects[objnum].signature != signature ||
		    wallnum >= Num_walls)
			return 0;
	}
	return 1;
}

static int state_validate_effect_runtime_state(PHYSFS_file *fp, int swap, int version)
{
#ifdef __ANDROID__
	if (version >= STATE_EFFECT_RUNTIME_VERSION)
		return mod_save_validate_effects(fp, swap);
#endif
	ubyte seen[MAX_EFFECTS];
	int count, i;

	if (version < STATE_EFFECT_RUNTIME_VERSION)
		return 1;
	memset(seen, 0, sizeof(seen));
	if (!state_runtime_skip(fp, 2 * sizeof(int)) ||
	    !state_runtime_read_s32(fp, swap, &count) || count < 0 || count > Num_effects)
		return 0;
	for (i = 0; i < count; i++) {
		int dest_bm_num, dynamic_flags, effect_num, frame_count, segnum, sidenum, time_left;
		if (!state_runtime_read_s32(fp, swap, &effect_num) ||
		    !state_runtime_read_s32(fp, swap, &time_left) ||
		    !state_runtime_read_s32(fp, swap, &frame_count) ||
		    !state_runtime_read_s32(fp, swap, &dynamic_flags) ||
		    !state_runtime_read_s32(fp, swap, &segnum) ||
		    !state_runtime_read_s32(fp, swap, &sidenum) ||
		    !state_runtime_read_s32(fp, swap, &dest_bm_num) ||
		    effect_num < 0 || effect_num >= Num_effects || seen[effect_num] ||
		    time_left < 0 ||
#ifdef DXX_XL_RUNTIME
		    xl_pog_effect_frames(&Effects[effect_num]) < 1 ||
		    frame_count < 0 || frame_count >= xl_pog_effect_frames(&Effects[effect_num]) ||
#else
		    Effects[effect_num].vc.num_frames < 1 ||
		    frame_count < 0 || frame_count >= Effects[effect_num].vc.num_frames ||
#endif
		    (dynamic_flags & ~(EF_ONE_SHOT | EF_STOPPED)))
			return 0;
		seen[effect_num] = 1;
		if (segnum != -1 &&
		    (segnum < 0 || segnum > Highest_segment_index || sidenum < 0 || sidenum >= 6 ||
		     dest_bm_num <= 0 || dest_bm_num >= NumTextures))
			return 0;
		if ((dynamic_flags & EF_ONE_SHOT) && segnum == -1)
			return 0;
	}
	return 1;
}

static int state_validate_runtime_state(PHYSFS_file *fp, int swap, int version, fix64 saved_epoch, morph_slot_layout *layout, PHYSFS_sint64 *runtime_end)
{
	PHYSFS_sint64 start = PHYSFS_tell(fp);
	const char *validation_stage = "header";
	game_d_tick_state d_tick_state;
	object_runtime_state object_state;
	laser_runtime_state laser_state;
	int global_laser_firing_count;
	int global_missile_firing_count;
	int i, valid = 0;

	memset(&object_state, 0, sizeof(object_state));
	memset(&laser_state, 0, sizeof(laser_state));
	if (start < 0 || !state_runtime_skip(fp, 5 * sizeof(int)) ||
	    !state_runtime_read_s32(fp, swap, &global_laser_firing_count) ||
	    !state_runtime_read_s32(fp, swap, &global_missile_firing_count) ||
	    !laser_pending_fire_count_is_valid(global_laser_firing_count) ||
	    !laser_pending_fire_count_is_valid(global_missile_firing_count) ||
	    !state_runtime_skip(fp, 2 * sizeof(int)))
		goto done;
	if (version >= STATE_FX_RNG_RUNTIME_VERSION && !state_runtime_skip(fp, 3 * sizeof(int)))
		goto done;
	if (!state_runtime_read_s32(fp, swap, &d_tick_state.count) ||
	    !state_runtime_read_s32(fp, swap, &d_tick_state.step) ||
	    !state_runtime_read_s32(fp, swap, &d_tick_state.timer))
		goto done;
	if (!game_d_tick_state_is_valid(&d_tick_state)) {
		goto done;
	}
	validation_stage = "objects";
	if (!state_runtime_read_s32(fp, swap, &object_state.num_objects) ||
	    !state_runtime_read_s32(fp, swap, &object_state.highest_object_index))
		goto done;
	for (i = 0; i < object_capacity(); i++)
		if (!state_runtime_read_s16(fp, swap, &object_state.free_obj_list[i]))
			goto done;
	if (version >= STATE_OBJECT_SIGNATURE_RUNTIME_VERSION) {
		if (!state_runtime_read_s32(fp, swap, &object_state.signature_seed))
			goto done;
	} else {
		object_state.signature_seed = 0;
	}
	if (!state_runtime_skip(fp, 2 * sizeof(int)) ||
	    !state_runtime_read_s32(fp, swap, &object_state.do_homer_frame))
		goto done;
	if (!object_validate_runtime_state(&object_state))
		goto done;
	validation_stage = "laser";
	if (!state_runtime_read_s32(fp, swap, &laser_state.fusion_charge) ||
	    !state_runtime_read_s32(fp, swap, &laser_state.spreadfire_toggle) ||
	    !state_runtime_read_s32(fp, swap, &laser_state.missile_gun) ||
	    !state_runtime_read_s32(fp, swap, &laser_state.proximity_dropped) ||
	    !state_runtime_read_s32(fp, swap, &laser_state.helix_orientation) ||
	    !state_runtime_read_s32(fp, swap, &laser_state.smartmines_dropped) ||
	    !state_runtime_skip(fp, sizeof(int)))
		goto done;
	if (!laser_runtime_state_is_valid(&laser_state))
		goto done;
	if (version >= STATE_FIDELITY_VERSION) {
		validation_stage = "weapon fidelity";
		for (i = 0; i <= Highest_object_index; i++)
			if (Objects[i].type != OBJ_NONE && Objects[i].control_type == CT_WEAPON &&
			    !state_runtime_skip(fp, sizeof(int) + DXX_CLASSIC_MAX_OBJECTS))
				goto done;
		validation_stage = "morph";
		if (!state_validate_morph_runtime_state(fp, swap, layout))
			goto done;
		validation_stage = "stuck objects";
		if (!state_validate_stuck_runtime_state(fp, swap))
			goto done;
		if (!state_runtime_skip(fp, 2 * sizeof(int) + (size_t)object_capacity() * sizeof(int)))
			goto done;
	}
	if (version >= STATE_AI_PATH_RUNTIME_VERSION &&
	    !state_runtime_skip(fp, 6 * sizeof(int) + sizeof(short)))
		goto done;
	validation_stage = "effects";
	if (!state_validate_effect_runtime_state(fp, swap, version))
		goto done;
	validation_stage = "secret area identities";
	if (version >= STATE_SECRET_AREA_IDENTITY_VERSION) {
		if (!secret_area_validate_runtime_state(fp))
			goto done;
	} else if (version >= STATE_SECRET_AREA_RUNTIME_VERSION &&
	    !state_runtime_skip(fp, sizeof(int) + SECRET_AREA_MAX_GENERATED))
		goto done;
	if (version >= STATE_AUTOSELECT_RUNTIME_VERSION &&
	    !autoselect_read_runtime_state(fp, swap, 0))
		goto done;
	validation_stage = "original D1 AI storage";
	if (version >= STATE_D1_AI_STORAGE_VERSION &&
	    !d1_in_d2_ai_read_saved_storage(fp, swap, 0))
		goto done;
	validation_stage = "original D1 boss state";
	if (version >= STATE_D1_BOSS_STATE_VERSION &&
	    !d1_in_d2_ai_read_boss_saved_state(fp, swap, 0))
		goto done;
	validation_stage = "original D1 trigger storage";
	if (version >= STATE_D1_TRIGGER_STORAGE_VERSION &&
	    !d1_in_d2_read_trigger_storage(fp, swap, 0))
		goto done;
	validation_stage = "cadence clocks";
	if (version >= CADENCE_D2_SAVE_VERSION &&
	    !cadence_runtime_read(fp, swap, 0, GameTime64))
		goto done;
	validation_stage = "Guidebot routing mode";
	if (version >= STATE_GUIDEBOT_ROUTING_VERSION) {
		int mode;
		/* This field is explicitly little-endian, independent of the save header */
		if (!state_runtime_read_s32(fp, 0, &mode) || !guidebot_routing_valid(INTEL_INT(mode)))
			goto done;
	}
	validation_stage = "Guidebot runtime";
	if (version >= GUIDEBOT_RUNTIME_SAVE_VERSION) {
		guidebot_save_stream stream = { fp, 0, 0, 1, GameTime64, 0 };
		if (!escort_save_runtime(&stream)) goto done;
	}
	validation_stage = "Guided missile ownership";
	if (version >= STATE_GUIDED_RUNTIME_VERSION) {
		int player;
		for (player = 0; player < MAX_PLAYERS; player++) {
			int objnum, signature;
			/* Explicitly little-endian, independent of the save header */
			if (!state_runtime_read_s32(fp, 0, &objnum) ||
			    !state_runtime_read_s32(fp, 0, &signature)) goto done;
			objnum = INTEL_INT(objnum);
			signature = INTEL_INT(signature);
			if (objnum < -1 || objnum >= object_capacity() || (objnum == -1 && signature != -1)) goto done;
		}
	}
	validation_stage = "wiggle phase";
	if (version >= WIGGLE_PHASE_D2_SAVE_VERSION &&
	    !wiggle_phase_runtime_read(fp, swap, 0))
		goto done;
	validation_stage = "Fusion autofire active";
	if (version >= WIGGLE_PHASE_D2_SAVE_VERSION &&
	    !fusion_autofire_runtime_read(fp, swap, NULL))
		goto done;
	validation_stage = "seismic and flash runtime";
	if (version >= SAVE_EPOCH_D2_VERSION &&
	    (!seismic_runtime_read(fp, swap, 0, saved_epoch, GameTime64) ||
	     !save_timer_active_read(fp, swap, NULL)))
		goto done;
	*runtime_end = PHYSFS_tell(fp);
	valid = *runtime_end >= start;
done:
#ifdef __ANDROID__
	if (!valid)
		debug_log_force(DLOG_GAME,
			"Android runtime restore validation failed: stage=%s level=%d player=%d saved_objects=%d saved_highest=%d live_highest=%d offset=%lld start=%lld",
			validation_stage, Current_level_num, Player_num, object_state.num_objects,
			object_state.highest_object_index, Highest_object_index,
			(long long)PHYSFS_tell(fp), (long long)start);
#else
	(void)validation_stage;
#endif
	if (start >= 0)
		PHYSFS_seek(fp, start);
	return valid;
}

static void state_read_runtime_state(PHYSFS_file *fp, int swap, int secret_restore, int version, int *saved_guidebot_mode, const state_guided_owner owners[MAX_PLAYERS], fix64 saved_epoch, const morph_slot_layout *layout)
{
	object_runtime_state object_state;
	ai_path_runtime_state ai_path_state;
	game_d_tick_state d_tick_state;
	laser_runtime_state laser_state;
	int apply_runtime_state = !secret_restore;
	fix64 next_laser_fire_time = GameTime64 + state_read_time_delta(fp, swap);
	fix64 next_missile_fire_time = GameTime64 + state_read_time_delta(fp, swap);
	fix64 last_laser_fired_time = GameTime64 + state_read_time_delta(fp, swap);
	fix64 next_flare_fire_time = GameTime64 + state_read_time_delta(fp, swap);
	fix64 auto_fire_fusion_cannon_time = GameTime64 + state_read_time_delta(fp, swap);
	int have_legacy_fx_rng_seed = 0;
	int global_laser_firing_count;
	int global_missile_firing_count;
	int has_rng_state;
	int has_fx_rng_state = 0;
	int i;
	unsigned int fx_rng_call_count = 0;
	unsigned int fx_rng_state = 0;
	unsigned int legacy_fx_rng_call_count = 0;
	unsigned int legacy_fx_rng_state = 0;
	unsigned int rng_state;

	global_laser_firing_count = PHYSFSX_readSXE32(fp, swap);
	global_missile_firing_count = PHYSFSX_readSXE32(fp, swap);
	has_rng_state = PHYSFSX_readSXE32(fp, swap);
	rng_state = (unsigned int)PHYSFSX_readSXE32(fp, swap);
	if (version >= STATE_FX_RNG_RUNTIME_VERSION) {
		has_fx_rng_state = PHYSFSX_readSXE32(fp, swap);
		fx_rng_state = (unsigned int)PHYSFSX_readSXE32(fp, swap);
		fx_rng_call_count = (unsigned int)PHYSFSX_readSXE32(fp, swap);
	}
	d_tick_state.count = PHYSFSX_readSXE32(fp, swap);
	d_tick_state.step = PHYSFSX_readSXE32(fp, swap);
	d_tick_state.timer = PHYSFSX_readSXE32(fp, swap);
	object_state.num_objects = PHYSFSX_readSXE32(fp, swap);
	object_state.highest_object_index = PHYSFSX_readSXE32(fp, swap);
	for (i = 0; i < object_capacity(); i++)
		object_state.free_obj_list[i] = (short)PHYSFSX_readSXE16(fp, swap);
	if (version >= STATE_OBJECT_SIGNATURE_RUNTIME_VERSION)
		object_state.signature_seed = PHYSFSX_readSXE32(fp, swap);
	else
		object_state.signature_seed = 0;
	object_state.homer_frame_count = (unsigned int)PHYSFSX_readSXE32(fp, swap);
	object_state.current_homer_frame_time = PHYSFSX_readSXE32(fp, swap);
	object_state.do_homer_frame = PHYSFSX_readSXE32(fp, swap);
	laser_state.fusion_charge = PHYSFSX_readSXE32(fp, swap);
	laser_state.spreadfire_toggle = PHYSFSX_readSXE32(fp, swap);
	laser_state.missile_gun = PHYSFSX_readSXE32(fp, swap);
	laser_state.proximity_dropped = PHYSFSX_readSXE32(fp, swap);
	laser_state.helix_orientation = PHYSFSX_readSXE32(fp, swap);
	laser_state.smartmines_dropped = PHYSFSX_readSXE32(fp, swap);
	laser_state.last_omega_fire_time = GameTime64 + state_read_time_delta(fp, swap);
	if (version >= STATE_FIDELITY_VERSION) {
		state_read_weapon_fidelity_state(fp, swap, apply_runtime_state);
		state_read_morph_state(fp, swap, apply_runtime_state, layout);
		state_read_stuck_object_state(fp, swap, apply_runtime_state);
		state_read_controlcen_runtime_state(fp, swap, apply_runtime_state);
		state_read_afterburner_runtime_state(fp, swap, apply_runtime_state);
	}
	if (version >= STATE_AI_PATH_RUNTIME_VERSION) {
		ai_path_state.last_tick_garbage_collected = PHYSFSX_readSXE32(fp, swap);
		ai_path_state.last_buddy_polish_path_tick = PHYSFSX_readSXE32(fp, swap);
		ai_path_state.player_path_length = PHYSFSX_readSXE16(fp, swap);
		ai_path_state.player_hide_index = PHYSFSX_readSXE32(fp, swap);
		ai_path_state.player_cur_path_index = PHYSFSX_readSXE32(fp, swap);
		ai_path_state.player_following_path_flag = PHYSFSX_readSXE32(fp, swap);
		ai_path_state.player_goal_segment = PHYSFSX_readSXE32(fp, swap);
	}
	state_read_effect_runtime_state(fp, swap, apply_runtime_state, version, GameTime64);
	if (version >= STATE_SECRET_AREA_RUNTIME_VERSION)
		secret_area_read_runtime_state(fp, swap, version >= STATE_SECRET_AREA_IDENTITY_VERSION);
	if (version >= STATE_AUTOSELECT_RUNTIME_VERSION)
		autoselect_read_runtime_state(fp, swap, !secret_restore);
	if (version >= STATE_D1_AI_STORAGE_VERSION)
		d1_in_d2_ai_read_saved_storage(fp, swap, !secret_restore);
	if (version >= STATE_D1_BOSS_STATE_VERSION)
		d1_in_d2_ai_read_boss_saved_state(fp, swap, !secret_restore);
	if (version >= STATE_D1_TRIGGER_STORAGE_VERSION)
		d1_in_d2_read_trigger_storage(fp, swap, !secret_restore);
	if (version >= CADENCE_D2_SAVE_VERSION)
		cadence_runtime_read(fp, swap, !secret_restore, GameTime64);
	if (version >= STATE_GUIDEBOT_ROUTING_VERSION) {
		int mode = PHYSFSX_readInt(fp);
		*saved_guidebot_mode = mode;
		if (!secret_restore)
			guidebot_routing_restore_mode(mode);
	} else if (!secret_restore)
		guidebot_routing_restore_mode(guidebot_routing_default());

	if (version >= GUIDEBOT_RUNTIME_SAVE_VERSION) {
		guidebot_save_stream stream = { fp, 0, !secret_restore, 1, GameTime64, 0 };
		escort_save_runtime(&stream);
	}

	if (version >= STATE_GUIDED_RUNTIME_VERSION) {
		for (i = 0; i < MAX_PLAYERS; i++) {
			Guided_missile[i] = NULL;
			Guided_missile_sig[i] = -1;
		}
		for (i = 0; i < MAX_PLAYERS; i++) {
			int objnum = PHYSFSX_readInt(fp), signature = PHYSFSX_readInt(fp);
			if (!secret_restore)
				state_restore_guided_identity(objnum, signature, &owners[i]);
		}
	}

	if (version >= WIGGLE_PHASE_D2_SAVE_VERSION)
		wiggle_phase_runtime_read(fp, swap, !secret_restore);
	if (version >= WIGGLE_PHASE_D2_SAVE_VERSION)
		fusion_autofire_runtime_read(fp, swap, &auto_fire_fusion_cannon_time);
	if (version >= SAVE_EPOCH_D2_VERSION) {
		seismic_runtime_read(fp, swap, !secret_restore, saved_epoch, GameTime64);
		save_timer_active_read(fp, swap, secret_restore ? NULL : &Time_flash_last_played);
	} else {
		const seismic_runtime_state empty = { { 0 }, 0, 0, 0 };
		weapon_set_seismic_runtime_state(&empty);
	}

	if (secret_restore) {
		/* Preserve the existing secret-return phase reset, not saved player runtime */
		controls_reset_wiggle_phase();
		return;
	}

	Next_laser_fire_time = next_laser_fire_time;
	Next_missile_fire_time = next_missile_fire_time;
	Last_laser_fired_time = last_laser_fired_time;
	Next_flare_fire_time = next_flare_fire_time;
	Auto_fire_fusion_cannon_time = auto_fire_fusion_cannon_time;
	Global_laser_firing_count = global_laser_firing_count;
	Global_missile_firing_count = global_missile_firing_count;
	if (has_rng_state)
		d_rand_set_state(rng_state);
	d_rand_reset_call_count();
	if (has_fx_rng_state) {
		d_rand_set_stream_state(D_RNG_FX, fx_rng_state);
		d_rand_set_stream_call_count(D_RNG_FX, fx_rng_call_count);
	} else if (input_demo_replay_has_checkpoint()) {
		have_legacy_fx_rng_seed = input_demo_replay_get_legacy_fx_rng_seed(
			&legacy_fx_rng_state,
			&legacy_fx_rng_call_count);
		if (have_legacy_fx_rng_seed) {
			d_rand_set_stream_state(D_RNG_FX, legacy_fx_rng_state);
			d_rand_set_stream_call_count(D_RNG_FX, legacy_fx_rng_call_count);
		}
	}
	game_set_d_tick_state(&d_tick_state);
	object_set_runtime_state(&object_state);
	state_log_checkpoint_allocator_snapshot("post_apply", &object_state);
	if (version >= STATE_AI_PATH_RUNTIME_VERSION)
		ai_path_set_runtime_state(&ai_path_state);
	laser_set_runtime_state(&laser_state);
	if (version < STATE_GUIDED_RUNTIME_VERSION)
		rebuild_guided_missile_state();
	if (input_demo_replay_has_checkpoint())
		input_demo_log_checkpoint_runtime_restore(
			GameTime64,
			Next_laser_fire_time - GameTime64,
			Next_missile_fire_time - GameTime64,
			Last_laser_fired_time - GameTime64,
			Next_flare_fire_time - GameTime64,
			Auto_fire_fusion_cannon_time - GameTime64,
			Global_laser_firing_count,
			Global_missile_firing_count,
			laser_state.spreadfire_toggle,
			laser_state.missile_gun,
			laser_state.helix_orientation,
			laser_state.proximity_dropped,
			laser_state.smartmines_dropped,
			laser_state.last_omega_fire_time - GameTime64,
			d_tick_state.count,
			d_tick_state.step,
			d_tick_state.timer,
			rng_state,
			has_rng_state);
}

static void state_log_checkpoint_ai_restore_state(void)
{
	int i;

	if (!input_demo_replay_is_loaded() || !input_demo_replay_has_checkpoint())
		return;

	for (i = 0; i <= Highest_object_index; i++) {
		object *obj = &Objects[i];
		ai_local *ailp;
		char probe[768];

		if ((obj->type != OBJ_ROBOT) || (obj->control_type != CT_AI))
			continue;

		ailp = &Ai_local_info[i];
		snprintf(probe, sizeof(probe),
			"behavior=%d mode=%d cur_state=%d goal_state=%d gun=%d "
			"player_seg=%d believed_seg=%d goal_seg=%d prev_vis=%d aware=%d "
			"aware_time=%d retry=%d retry_chain=%d rapid=%d skip=%d "
			"seen=%lld since=%d next_action=%d next_fire=%d next_fire2=%d "
			"path_index=%d path_length=%d hide=%d dir=%d pos=(%d,%d,%d) vel=(%d,%d,%d)",
			obj->ctype.ai_info.behavior,
			ailp->mode,
			obj->ctype.ai_info.CURRENT_STATE,
			obj->ctype.ai_info.GOAL_STATE,
			obj->ctype.ai_info.CURRENT_GUN,
			ConsoleObject ? ConsoleObject->segnum : -1,
			Believed_player_seg,
			ailp->goal_segment,
			ailp->previous_visibility,
			ailp->player_awareness_type,
			ailp->player_awareness_time,
			ailp->retry_count,
			ailp->consecutive_retries,
			ailp->rapidfire_count,
			obj->ctype.ai_info.SKIP_AI_COUNT,
			(long long)ailp->time_player_seen,
			ailp->time_since_processed,
			ailp->next_action_time,
			ailp->next_fire,
			ailp->next_fire2,
			obj->ctype.ai_info.cur_path_index,
			obj->ctype.ai_info.path_length,
			obj->ctype.ai_info.hide_index,
			obj->ctype.ai_info.PATH_DIR,
			obj->pos.x,
			obj->pos.y,
			obj->pos.z,
			obj->mtype.phys_info.velocity.x,
			obj->mtype.phys_info.velocity.y,
			obj->mtype.phys_info.velocity.z);
		input_demo_append_replay_probe_message("restore_ai", obj, probe);
	}
}

int sc_last_item= 0;

char dgss_id[4] = "DGSS";

uint state_game_id;

#ifndef __ANDROID__
static int g_android_save_blank_thumbnail = 0;
#endif

static int state_thumbnail_has_palette(int version)
{
	return version >= STATE_THUMBNAIL_PALETTE_VERSION && version < STATE_THUMBNAIL_RGB_VERSION;
}

static int state_thumbnail_is_rgb(int version)
{
	return version >= STATE_THUMBNAIL_RGB_VERSION;
}

static void state_skip_thumbnail(PHYSFS_file *fp, int version)
{
	if (state_thumbnail_is_rgb(version)) {
		PHYSFS_seek(fp, PHYSFS_tell(fp) + THUMBNAIL_RGB_BYTES);
		return;
	}
	PHYSFS_seek(fp, PHYSFS_tell(fp) + THUMBNAIL_W * THUMBNAIL_H);
	if (state_thumbnail_has_palette(version))
		PHYSFS_seek(fp, PHYSFS_tell(fp) + THUMBNAIL_PALETTE_BYTES);
}

static grs_bitmap *state_read_thumbnail(PHYSFS_file *fp, int version)
{
	grs_bitmap *bmp;

	bmp = gr_create_bitmap(THUMBNAIL_W, THUMBNAIL_H);
	if (!bmp) {
		state_skip_thumbnail(fp, version);
		return NULL;
	}

	if (state_thumbnail_is_rgb(version)) {
		// Read packed 6-bit RGB and quantize to the currently active OGL
		// palette so the bitmap indices match what ogl_ubitblt_i uploads
		// through gr_current_pal at draw time. This sidesteps the
		// gr_palette / gr_current_pal split and any stale Computed_colors
		// cache, which were the root cause of garbled preview thumbnails.
		ubyte *rgb = d_malloc(THUMBNAIL_RGB_BYTES);
		int i;
		if (!rgb) {
			PHYSFS_seek(fp, PHYSFS_tell(fp) + THUMBNAIL_RGB_BYTES);
			gr_free_bitmap(bmp);
			return NULL;
		}
		PHYSFS_read(fp, rgb, THUMBNAIL_RGB_BYTES, 1);
		for (i = 0; i < THUMBNAIL_W * THUMBNAIL_H; i++)
			bmp->bm_data[i] = gr_find_closest_color_current(rgb[i*3], rgb[i*3+1], rgb[i*3+2]);
		d_free(rgb);
		return bmp;
	}

	PHYSFS_read(fp, bmp->bm_data, THUMBNAIL_W * THUMBNAIL_H, 1);
	if (state_thumbnail_has_palette(version)) {
		ubyte pal[THUMBNAIL_PALETTE_BYTES];
		int i;

		PHYSFS_read(fp, pal, 3, 256);
		for (i = 0; i < THUMBNAIL_W * THUMBNAIL_H; i++) {
			ubyte idx = bmp->bm_data[i];
			bmp->bm_data[i] = gr_find_closest_color_current(pal[idx*3], pal[idx*3+1], pal[idx*3+2]);
		}
	}

	return bmp;
}

static void state_write_blank_thumbnail(PHYSFS_file *fp)
{
	static const ubyte zero[THUMBNAIL_RGB_BYTES] = { 0 };
#ifdef __ANDROID__
	android_save_meta_clear_cached_thumbnail();
#endif
	PHYSFS_write(fp, zero, THUMBNAIL_RGB_BYTES, 1);
}

// Following functions convert object to object_rw and back to be written to/read from Savegames. Mostly object differs to object_rw in terms of timer values (fix/fix64). as we reset GameTime64 for writing so it can fit into fix it's not necessary to increment savegame version. But if we once store something else into object which might be useful after restoring, it might be handy to increment Savegame version and actually store these new infos.
// turn object to object_rw to be saved to Savegame.
void state_object_to_object_rw(object *obj, object_rw *obj_rw)
{
	obj_rw->signature     = obj->signature;
	obj_rw->type          = obj->type;
	obj_rw->id            = obj->id;
	obj_rw->next          = obj->next;
	obj_rw->prev          = obj->prev;
	obj_rw->control_type  = obj->control_type;
	obj_rw->movement_type = obj->movement_type;
	obj_rw->render_type   = obj->render_type;
	obj_rw->flags         = obj->flags;
	obj_rw->segnum        = obj->segnum;
	obj_rw->attached_obj  = obj->attached_obj;
	obj_rw->pos.x         = obj->pos.x;
	obj_rw->pos.y         = obj->pos.y;
	obj_rw->pos.z         = obj->pos.z;
	obj_rw->orient.rvec.x = obj->orient.rvec.x;
	obj_rw->orient.rvec.y = obj->orient.rvec.y;
	obj_rw->orient.rvec.z = obj->orient.rvec.z;
	obj_rw->orient.fvec.x = obj->orient.fvec.x;
	obj_rw->orient.fvec.y = obj->orient.fvec.y;
	obj_rw->orient.fvec.z = obj->orient.fvec.z;
	obj_rw->orient.uvec.x = obj->orient.uvec.x;
	obj_rw->orient.uvec.y = obj->orient.uvec.y;
	obj_rw->orient.uvec.z = obj->orient.uvec.z;
	obj_rw->size          = obj->size;
	obj_rw->shields       = obj->shields;
	obj_rw->last_pos.x    = obj->last_pos.x;
	obj_rw->last_pos.y    = obj->last_pos.y;
	obj_rw->last_pos.z    = obj->last_pos.z;
	obj_rw->contains_type = obj->contains_type;
	obj_rw->contains_id   = obj->contains_id;
	obj_rw->contains_count= obj->contains_count;
	obj_rw->matcen_creator= obj->matcen_creator;
	obj_rw->lifeleft      = obj->lifeleft;
	
	switch (obj_rw->movement_type)
	{
		case MT_PHYSICS:
			obj_rw->mtype.phys_info.velocity.x  = obj->mtype.phys_info.velocity.x;
			obj_rw->mtype.phys_info.velocity.y  = obj->mtype.phys_info.velocity.y;
			obj_rw->mtype.phys_info.velocity.z  = obj->mtype.phys_info.velocity.z;
			obj_rw->mtype.phys_info.thrust.x    = obj->mtype.phys_info.thrust.x;
			obj_rw->mtype.phys_info.thrust.y    = obj->mtype.phys_info.thrust.y;
			obj_rw->mtype.phys_info.thrust.z    = obj->mtype.phys_info.thrust.z;
			obj_rw->mtype.phys_info.mass        = obj->mtype.phys_info.mass;
			obj_rw->mtype.phys_info.drag        = obj->mtype.phys_info.drag;
			obj_rw->mtype.phys_info.brakes      = obj->mtype.phys_info.brakes;
			obj_rw->mtype.phys_info.rotvel.x    = obj->mtype.phys_info.rotvel.x;
			obj_rw->mtype.phys_info.rotvel.y    = obj->mtype.phys_info.rotvel.y;
			obj_rw->mtype.phys_info.rotvel.z    = obj->mtype.phys_info.rotvel.z;
			obj_rw->mtype.phys_info.rotthrust.x = obj->mtype.phys_info.rotthrust.x;
			obj_rw->mtype.phys_info.rotthrust.y = obj->mtype.phys_info.rotthrust.y;
			obj_rw->mtype.phys_info.rotthrust.z = obj->mtype.phys_info.rotthrust.z;
			obj_rw->mtype.phys_info.turnroll    = obj->mtype.phys_info.turnroll;
			obj_rw->mtype.phys_info.flags       = obj->mtype.phys_info.flags;
			break;
			
		case MT_SPINNING:
			obj_rw->mtype.spin_rate.x = obj->mtype.spin_rate.x;
			obj_rw->mtype.spin_rate.y = obj->mtype.spin_rate.y;
			obj_rw->mtype.spin_rate.z = obj->mtype.spin_rate.z;
			break;
	}
	
	switch (obj_rw->control_type)
	{
		case CT_WEAPON:
			obj_rw->ctype.laser_info.parent_type      = obj->ctype.laser_info.parent_type;
			obj_rw->ctype.laser_info.parent_num       = obj->ctype.laser_info.parent_num;
			obj_rw->ctype.laser_info.parent_signature = obj->ctype.laser_info.parent_signature;
			if (obj->ctype.laser_info.creation_time - GameTime64 < F1_0*(-18000))
				obj_rw->ctype.laser_info.creation_time = F1_0*(-18000);
			else
				obj_rw->ctype.laser_info.creation_time = obj->ctype.laser_info.creation_time - GameTime64;
			obj_rw->ctype.laser_info.last_hitobj      = obj->ctype.laser_info.last_hitobj;
			obj_rw->ctype.laser_info.track_goal       = obj->ctype.laser_info.track_goal;
			obj_rw->ctype.laser_info.multiplier       = obj->ctype.laser_info.multiplier;
			break;
			
		case CT_EXPLOSION:
			obj_rw->ctype.expl_info.spawn_time    = obj->ctype.expl_info.spawn_time;
			obj_rw->ctype.expl_info.delete_time   = obj->ctype.expl_info.delete_time;
			obj_rw->ctype.expl_info.delete_objnum = obj->ctype.expl_info.delete_objnum;
			obj_rw->ctype.expl_info.attach_parent = obj->ctype.expl_info.attach_parent;
			obj_rw->ctype.expl_info.prev_attach   = obj->ctype.expl_info.prev_attach;
			obj_rw->ctype.expl_info.next_attach   = obj->ctype.expl_info.next_attach;
			break;

		case CT_MORPH:
		case CT_AI:
		{
			int i;
			if (d1_in_d2_ai_write_object(obj, obj_rw, 1)) break;
			obj_rw->ctype.ai_info.behavior               = obj->ctype.ai_info.behavior; 
			for (i = 0; i < MAX_AI_FLAGS; i++)
				obj_rw->ctype.ai_info.flags[i]       = obj->ctype.ai_info.flags[i]; 
			/*
			 * Multiplayer robot ownership is runtime transport state.  The
			 * robot_controlled[] slot table is intentionally not part of a
			 * save, so persisting its object-side owner/slot half creates an
			 * invalid association after restore.
			 */
			obj_rw->ctype.ai_info.REMOTE_OWNER = -1;
			obj_rw->ctype.ai_info.REMOTE_SLOT_NUM = 0;
			obj_rw->ctype.ai_info.hide_segment           = obj->ctype.ai_info.hide_segment;
			obj_rw->ctype.ai_info.hide_index             = obj->ctype.ai_info.hide_index;
			obj_rw->ctype.ai_info.path_length            = obj->ctype.ai_info.path_length;
			obj_rw->ctype.ai_info.cur_path_index         = obj->ctype.ai_info.cur_path_index;
			obj_rw->ctype.ai_info.dying_sound_playing    = obj->ctype.ai_info.dying_sound_playing;
			obj_rw->ctype.ai_info.danger_laser_num       = obj->ctype.ai_info.danger_laser_num;
			obj_rw->ctype.ai_info.danger_laser_signature = obj->ctype.ai_info.danger_laser_signature;
			if (obj->ctype.ai_info.dying_start_time == 0) // if bot not dead, anything but 0 will kill it
				obj_rw->ctype.ai_info.dying_start_time = 0;
			else {
				obj_rw->ctype.ai_info.dying_start_time = obj->ctype.ai_info.dying_start_time - GameTime64;
				// Preserve the active death sequence when its relative start time is zero
				if (obj_rw->ctype.ai_info.dying_start_time == 0)
					obj_rw->ctype.ai_info.dying_start_time = -1;
			}
			break;
		}
			
		case CT_LIGHT:
			obj_rw->ctype.light_info.intensity = obj->ctype.light_info.intensity;
			break;
			
		case CT_POWERUP:
			obj_rw->ctype.powerup_info.count         = obj->ctype.powerup_info.count;
			if (obj->ctype.powerup_info.creation_time - GameTime64 < F1_0*(-18000))
				obj_rw->ctype.powerup_info.creation_time = F1_0*(-18000);
			else
				obj_rw->ctype.powerup_info.creation_time = obj->ctype.powerup_info.creation_time - GameTime64;
			obj_rw->ctype.powerup_info.flags         = obj->ctype.powerup_info.flags;
			break;
	}
	
	switch (obj_rw->render_type)
	{
		case RT_MORPH:
		case RT_POLYOBJ:
		case RT_NONE: // HACK below
		{
			int i;
			if (obj->render_type == RT_NONE && obj->type != OBJ_GHOST) // HACK: when a player is dead or not connected yet, clients still expect to get polyobj data - even if render_type == RT_NONE at this time. Here it's not important, but it might be for Multiplayer Savegames.
				break;
			obj_rw->rtype.pobj_info.model_num                = obj->rtype.pobj_info.model_num;
			for (i=0;i<MAX_SUBMODELS;i++)
			{
				obj_rw->rtype.pobj_info.anim_angles[i].p = obj->rtype.pobj_info.anim_angles[i].p;
				obj_rw->rtype.pobj_info.anim_angles[i].b = obj->rtype.pobj_info.anim_angles[i].b;
				obj_rw->rtype.pobj_info.anim_angles[i].h = obj->rtype.pobj_info.anim_angles[i].h;
			}
			obj_rw->rtype.pobj_info.subobj_flags             = obj->rtype.pobj_info.subobj_flags;
			obj_rw->rtype.pobj_info.tmap_override            = obj->rtype.pobj_info.tmap_override;
			obj_rw->rtype.pobj_info.alt_textures             = obj->rtype.pobj_info.alt_textures;
			break;
		}
			
		case RT_WEAPON_VCLIP:
		case RT_HOSTAGE:
		case RT_POWERUP:
		case RT_THRUSTER:
		case RT_FIREBALL:
			obj_rw->rtype.vclip_info.vclip_num = obj->rtype.vclip_info.vclip_num;
			obj_rw->rtype.vclip_info.frametime = obj->rtype.vclip_info.frametime;
			obj_rw->rtype.vclip_info.framenum  = obj->rtype.vclip_info.framenum;
			break;
			
		case RT_LASER:
			break;
			
	}
}

// turn object_rw to object after reading from Savegame
int state_decode_object(const object_rw *obj_rw, object *obj, int native_ai_format,
                        const d2_object_decode_context *context)
{
	const reactor *reactor_definition = NULL;
	if (!obj_rw || !obj || !object_decode_context_valid(context)) return 0;
	if (obj_rw->control_type == CT_CNTRLCEN && obj_rw->type == OBJ_CNTRLCEN && obj_rw->render_type == RT_POLYOBJ) {
		if (context->reactor_capacity < 1 || context->reactor_capacity > MAX_REACTORS) return 0;
		/* Preserve the native fallback for badly ported D1 reactor IDs */
		const int id = obj_rw->id >= context->reactor_capacity ? 0 : obj_rw->id;
		reactor_definition = &context->reactors[id];
		if (reactor_definition->n_guns < 0 || reactor_definition->n_guns > MAX_CONTROLCEN_GUNS) return 0;
	}
	obj->signature     = obj_rw->signature;
	obj->type          = obj_rw->type;
	obj->id            = obj_rw->id;
	obj->next          = obj_rw->next;
	obj->prev          = obj_rw->prev;
	obj->control_type  = obj_rw->control_type;
	obj->movement_type = obj_rw->movement_type;
	obj->render_type   = obj_rw->render_type;
	obj->flags         = obj_rw->flags;
	obj->segnum        = obj_rw->segnum;
	obj->attached_obj  = obj_rw->attached_obj;
	obj->pos.x         = obj_rw->pos.x;
	obj->pos.y         = obj_rw->pos.y;
	obj->pos.z         = obj_rw->pos.z;
	obj->orient.rvec.x = obj_rw->orient.rvec.x;
	obj->orient.rvec.y = obj_rw->orient.rvec.y;
	obj->orient.rvec.z = obj_rw->orient.rvec.z;
	obj->orient.fvec.x = obj_rw->orient.fvec.x;
	obj->orient.fvec.y = obj_rw->orient.fvec.y;
	obj->orient.fvec.z = obj_rw->orient.fvec.z;
	obj->orient.uvec.x = obj_rw->orient.uvec.x;
	obj->orient.uvec.y = obj_rw->orient.uvec.y;
	obj->orient.uvec.z = obj_rw->orient.uvec.z;
	obj->size          = obj_rw->size;
	obj->shields       = obj_rw->shields;
	obj->last_pos.x    = obj_rw->last_pos.x;
	obj->last_pos.y    = obj_rw->last_pos.y;
	obj->last_pos.z    = obj_rw->last_pos.z;
	obj->contains_type = obj_rw->contains_type;
	obj->contains_id   = obj_rw->contains_id;
	obj->contains_count= obj_rw->contains_count;
	obj->matcen_creator= obj_rw->matcen_creator;
	obj->lifeleft      = obj_rw->lifeleft;
	
	switch (obj->movement_type)
	{
		case MT_PHYSICS:
			obj->mtype.phys_info.velocity.x  = obj_rw->mtype.phys_info.velocity.x;
			obj->mtype.phys_info.velocity.y  = obj_rw->mtype.phys_info.velocity.y;
			obj->mtype.phys_info.velocity.z  = obj_rw->mtype.phys_info.velocity.z;
			obj->mtype.phys_info.thrust.x    = obj_rw->mtype.phys_info.thrust.x;
			obj->mtype.phys_info.thrust.y    = obj_rw->mtype.phys_info.thrust.y;
			obj->mtype.phys_info.thrust.z    = obj_rw->mtype.phys_info.thrust.z;
			obj->mtype.phys_info.mass        = obj_rw->mtype.phys_info.mass;
			obj->mtype.phys_info.drag        = obj_rw->mtype.phys_info.drag;
			obj->mtype.phys_info.brakes      = obj_rw->mtype.phys_info.brakes;
			obj->mtype.phys_info.rotvel.x    = obj_rw->mtype.phys_info.rotvel.x;
			obj->mtype.phys_info.rotvel.y    = obj_rw->mtype.phys_info.rotvel.y;
			obj->mtype.phys_info.rotvel.z    = obj_rw->mtype.phys_info.rotvel.z;
			obj->mtype.phys_info.rotthrust.x = obj_rw->mtype.phys_info.rotthrust.x;
			obj->mtype.phys_info.rotthrust.y = obj_rw->mtype.phys_info.rotthrust.y;
			obj->mtype.phys_info.rotthrust.z = obj_rw->mtype.phys_info.rotthrust.z;
			obj->mtype.phys_info.turnroll    = obj_rw->mtype.phys_info.turnroll;
			obj->mtype.phys_info.flags       = obj_rw->mtype.phys_info.flags;
			break;
			
		case MT_SPINNING:
			obj->mtype.spin_rate.x = obj_rw->mtype.spin_rate.x;
			obj->mtype.spin_rate.y = obj_rw->mtype.spin_rate.y;
			obj->mtype.spin_rate.z = obj_rw->mtype.spin_rate.z;
			break;
	}
	
	switch (obj->control_type)
	{
		case CT_WEAPON:
			obj->ctype.laser_info.parent_type      = obj_rw->ctype.laser_info.parent_type;
			obj->ctype.laser_info.parent_num       = obj_rw->ctype.laser_info.parent_num;
			obj->ctype.laser_info.parent_signature = obj_rw->ctype.laser_info.parent_signature;
			obj->ctype.laser_info.creation_time    = context->epoch + (fix64)obj_rw->ctype.laser_info.creation_time;
			obj->ctype.laser_info.creation_framecount = 0;
			memset(obj->ctype.laser_info.hitobj_list, 0, sizeof(obj->ctype.laser_info.hitobj_list));
			obj->ctype.laser_info.last_hitobj      = obj_rw->ctype.laser_info.last_hitobj;
			if (obj->ctype.laser_info.last_hitobj >= 0 && obj->ctype.laser_info.last_hitobj < DXX_CLASSIC_MAX_OBJECTS
			    && !context->xl
			)
				obj->ctype.laser_info.hitobj_list[obj->ctype.laser_info.last_hitobj] = 1; // restore most recent hitobj to hitobj_list
			obj->ctype.laser_info.track_goal       = obj_rw->ctype.laser_info.track_goal;
			obj->ctype.laser_info.multiplier       = obj_rw->ctype.laser_info.multiplier;
			break;
			
		case CT_EXPLOSION:
			obj->ctype.expl_info.spawn_time    = obj_rw->ctype.expl_info.spawn_time;
			obj->ctype.expl_info.delete_time   = obj_rw->ctype.expl_info.delete_time;
			obj->ctype.expl_info.delete_objnum = obj_rw->ctype.expl_info.delete_objnum;
			obj->ctype.expl_info.attach_parent = obj_rw->ctype.expl_info.attach_parent;
			obj->ctype.expl_info.prev_attach   = obj_rw->ctype.expl_info.prev_attach;
			obj->ctype.expl_info.next_attach   = obj_rw->ctype.expl_info.next_attach;
			break;

		case CT_MORPH:
		case CT_AI:
		{
			int i;
			if (native_ai_format && d1_in_d2_ai_read_object_for_context(obj_rw, obj, context)) break;
			obj->ctype.ai_info.behavior               = obj_rw->ctype.ai_info.behavior; 
			for (i = 0; i < MAX_AI_FLAGS; i++)
				obj->ctype.ai_info.flags[i]       = obj_rw->ctype.ai_info.flags[i]; 
			obj->ctype.ai_info.hide_segment           = obj_rw->ctype.ai_info.hide_segment;
			obj->ctype.ai_info.hide_index             = obj_rw->ctype.ai_info.hide_index;
			obj->ctype.ai_info.path_length            = obj_rw->ctype.ai_info.path_length;
			obj->ctype.ai_info.cur_path_index         = obj_rw->ctype.ai_info.cur_path_index;
			obj->ctype.ai_info.dying_sound_playing    = obj_rw->ctype.ai_info.dying_sound_playing;
			obj->ctype.ai_info.danger_laser_num       = obj_rw->ctype.ai_info.danger_laser_num;
			obj->ctype.ai_info.danger_laser_signature = obj_rw->ctype.ai_info.danger_laser_signature;
			obj->ctype.ai_info.dying_start_time = obj_rw->ctype.ai_info.dying_start_time ?
				context->epoch + obj_rw->ctype.ai_info.dying_start_time : 0;
			if (obj_rw->ctype.ai_info.dying_start_time && !obj->ctype.ai_info.dying_start_time)
				obj->ctype.ai_info.dying_start_time = -1;
			break;
		}
			
		case CT_LIGHT:
			obj->ctype.light_info.intensity = obj_rw->ctype.light_info.intensity;
			break;
			
		case CT_POWERUP:
			obj->ctype.powerup_info.count         = obj_rw->ctype.powerup_info.count;
			obj->ctype.powerup_info.creation_time = context->epoch + (fix64)obj_rw->ctype.powerup_info.creation_time;
			obj->ctype.powerup_info.flags         = obj_rw->ctype.powerup_info.flags;
			break;
		case CT_CNTRLCEN:
		{
			// Boss levels keep a hidden CT_CNTRLCEN placeholder as OBJ_GHOST/RT_NONE.
			// Only rebuild gun points for the live reactor object.
			int i = 0;
			if (obj->type != OBJ_CNTRLCEN || obj->render_type != RT_POLYOBJ)
				break;
			for (i=0; i<reactor_definition->n_guns; i++)
				calc_controlcen_gun_point(reactor_definition, obj, i);
			break;
		}
	}
	
	switch (obj->render_type)
	{
		case RT_MORPH:
		case RT_POLYOBJ:
		case RT_NONE: // HACK below
		{
			int i;
			if (obj->render_type == RT_NONE && obj->type != OBJ_GHOST) // HACK: when a player is dead or not connected yet, clients still expect to get polyobj data - even if render_type == RT_NONE at this time. Here it's not important, but it might be for Multiplayer Savegames.
				break;
			obj->rtype.pobj_info.model_num                = obj_rw->rtype.pobj_info.model_num;
			for (i=0;i<MAX_SUBMODELS;i++)
			{
				obj->rtype.pobj_info.anim_angles[i].p = obj_rw->rtype.pobj_info.anim_angles[i].p;
				obj->rtype.pobj_info.anim_angles[i].b = obj_rw->rtype.pobj_info.anim_angles[i].b;
				obj->rtype.pobj_info.anim_angles[i].h = obj_rw->rtype.pobj_info.anim_angles[i].h;
			}
			obj->rtype.pobj_info.subobj_flags             = obj_rw->rtype.pobj_info.subobj_flags;
			obj->rtype.pobj_info.tmap_override            = obj_rw->rtype.pobj_info.tmap_override;
			obj->rtype.pobj_info.alt_textures             = obj_rw->rtype.pobj_info.alt_textures;
			break;
		}
			
		case RT_WEAPON_VCLIP:
		case RT_HOSTAGE:
		case RT_POWERUP:
		case RT_THRUSTER:
		case RT_FIREBALL:
			obj->rtype.vclip_info.vclip_num = obj_rw->rtype.vclip_info.vclip_num;
			obj->rtype.vclip_info.frametime = obj_rw->rtype.vclip_info.frametime;
			obj->rtype.vclip_info.framenum  = obj_rw->rtype.vclip_info.framenum;
			break;
			
		case RT_LASER:
			break;
			
	}
	return 1;
}

static d2_object_decode_context state_live_decode_context(void)
{
	d2_object_decode_context context;
	context.epoch = GameTime64;
	context.original_d1 = d1_in_d2_use_d1_gameplay();
	context.xl = 0;
#ifdef DXX_XL_RUNTIME
	context.xl = xl_level_extensions_active();
#endif
	context.robots = Robot_info;
	context.robot_count = N_robot_types;
	context.reactors = Reactors;
	context.reactor_capacity = MAX_REACTORS;
	return context;
}

void state_object_rw_to_object(object_rw *saved, object *decoded, int native_ai_format)
{
	const d2_object_decode_context context = state_live_decode_context();
	if (!state_decode_object(saved, decoded, native_ai_format, &context))
		Warning("Invalid native object restore context");
}

int state_read_object(PHYSFS_file *file, int swap, int native_ai_format,
                      const d2_object_decode_context *context, object *decoded)
{
	object_rw saved;
	if (!file || !decoded || !object_decode_context_valid(context)) return 0;
	const PHYSFS_sint64 start = PHYSFS_tell(file);
	if (start < 0) return 0;
	if (PHYSFS_read(file, &saved, sizeof(saved), 1) == 1 &&
	    object_rw_swap_for_context(&saved, swap, native_ai_format, context) &&
	    state_decode_object(&saved, decoded, native_ai_format, context)) return 1;
	PHYSFS_seek(file, start);
	return 0;
}

static void state_relink_objects_by_index(void)
{
	int i, segnum;
	object *obj;

	for (i=0; i<=Highest_segment_index; i++)
		Segments[i].objects = -1;

	for (i=0; i<=Highest_object_index; i++ ) {
		obj = &Objects[i];
		segnum = obj->segnum;
		obj->next = obj->prev = obj->segnum = -1;
		if ( obj->type != OBJ_NONE )
			obj_link(i,segnum);
	}
}

static int state_restore_segment_object_links(void)
{
	int i, segnum, objnum;
	int segment_heads[MAX_SEGMENTS];
	ubyte seen[MAX_OBJECTS];

	memset(seen, 0, sizeof(seen));

	for (segnum=0; segnum <= Highest_segment_index; segnum++)
		segment_heads[segnum] = -1;

	for (i=0; i<=Highest_object_index; i++) {
		object *obj = &Objects[i];

		if (obj->type == OBJ_NONE)
			continue;
		if (obj->segnum < 0 || obj->segnum > Highest_segment_index)
			return 0;
		if (obj->prev == -1) {
			if (segment_heads[obj->segnum] != -1)
				return 0;
			segment_heads[obj->segnum] = i;
		}
	}

	for (i=0; i<=Highest_object_index; i++) {
		object *obj = &Objects[i];

		if (obj->type == OBJ_NONE)
			continue;
		segnum = obj->segnum;
		if (obj->prev == -1) {
			if (segment_heads[segnum] != i)
				return 0;
		} else {
			if (obj->prev < 0 || obj->prev > Highest_object_index)
				return 0;
			if (Objects[obj->prev].type == OBJ_NONE ||
				Objects[obj->prev].segnum != segnum ||
				Objects[obj->prev].next != i)
				return 0;
		}
		if (obj->next != -1) {
			if (obj->next < 0 || obj->next > Highest_object_index)
				return 0;
			if (Objects[obj->next].type == OBJ_NONE ||
				Objects[obj->next].segnum != segnum ||
				Objects[obj->next].prev != i)
				return 0;
		}
	}

	for (segnum=0; segnum <= Highest_segment_index; segnum++)
		for (objnum=segment_heads[segnum]; objnum!=-1; objnum=Objects[objnum].next) {
			if (objnum < 0 || objnum > Highest_object_index)
				return 0;
			if (seen[objnum])
				return 0;
			if (Objects[objnum].type == OBJ_NONE || Objects[objnum].segnum != segnum)
				return 0;
			seen[objnum] = 1;
		}

	for (i=0; i<=Highest_object_index; i++)
		if (Objects[i].type != OBJ_NONE && !seen[i])
			return 0;

	for (segnum=0; segnum <= Highest_segment_index; segnum++)
		Segments[segnum].objects = segment_heads[segnum];

	return 1;
}

// Following functions convert player to player_rw and back to be written to/read from Savegames. player only differ to player_rw in terms of timer values (fix/fix64). as we reset GameTime64 for writing so it can fit into fix it's not necessary to increment savegame version. But if we once store something else into object which might be useful after restoring, it might be handy to increment Savegame version and actually store these new infos.
// turn player to player_rw to be saved to Savegame.
void state_player_to_player_rw(player *pl, player_rw *pl_rw)
{
	int i=0;
	memcpy(pl_rw->callsign, pl->callsign, CALLSIGN_LEN+1);
	memcpy(pl_rw->net_address, pl->net_address, 6);
	pl_rw->connected                 = pl->connected;
	pl_rw->objnum                    = pl->objnum;
	pl_rw->n_packets_got             = pl->n_packets_got;
	pl_rw->n_packets_sent            = pl->n_packets_sent;
	pl_rw->flags                     = pl->flags;
	pl_rw->energy                    = pl->energy;
	pl_rw->shields                   = pl->shields;
	pl_rw->lives                     = pl->lives;
	pl_rw->level                     = pl->level;
	pl_rw->laser_level               = pl->laser_level;
	pl_rw->starting_level            = pl->starting_level;
	pl_rw->killer_objnum             = pl->killer_objnum;
	pl_rw->primary_weapon_flags      = pl->primary_weapon_flags;
	pl_rw->secondary_weapon_flags    = pl->secondary_weapon_flags;
	for (i = 0; i < MAX_PRIMARY_WEAPONS; i++)
		pl_rw->primary_ammo[i]   = pl->primary_ammo[i];
	for (i = 0; i < MAX_SECONDARY_WEAPONS; i++)
		pl_rw->secondary_ammo[i] = pl->secondary_ammo[i];
	pl_rw->last_score                = pl->last_score;
	pl_rw->score                     = pl->score;
	pl_rw->time_level                = pl->time_level;
	pl_rw->time_total                = pl->time_total;
	if (pl->cloak_time - GameTime64 < F1_0*(-18000))
		pl_rw->cloak_time        = F1_0*(-18000);
	else
		pl_rw->cloak_time        = pl->cloak_time - GameTime64;
	if (pl->invulnerable_time - GameTime64 < F1_0*(-18000))
		pl_rw->invulnerable_time = F1_0*(-18000);
	else
		pl_rw->invulnerable_time = pl->invulnerable_time - GameTime64;
	pl_rw->KillGoalCount             = pl->KillGoalCount;
	pl_rw->net_killed_total          = pl->net_killed_total;
	pl_rw->net_kills_total           = pl->net_kills_total;
	pl_rw->num_kills_level           = pl->num_kills_level;
	pl_rw->num_kills_total           = pl->num_kills_total;
	pl_rw->num_robots_level          = pl->num_robots_level;
	pl_rw->num_robots_total          = pl->num_robots_total;
	pl_rw->hostages_rescued_total    = pl->hostages_rescued_total;
	pl_rw->hostages_total            = pl->hostages_total;
	pl_rw->hostages_on_board         = pl->hostages_on_board;
	pl_rw->hostages_level            = pl->hostages_level;
	pl_rw->homing_object_dist        = pl->homing_object_dist;
	pl_rw->hours_level               = pl->hours_level;
	pl_rw->hours_total               = pl->hours_total;
}

// turn player_rw to player after reading from Savegame
int state_decode_player(const player_rw *pl_rw, player *pl, int64_t epoch)
{
	if (!pl_rw || !pl || !object_decode_epoch_valid(epoch)) return 0;
	int i=0;
	/* player_rw omits newer runtime fields, so initialize them deterministically. */
	memset(pl, 0, sizeof(*pl));
	pl->shields_certain = 1;
	memcpy(pl->callsign, pl_rw->callsign, CALLSIGN_LEN+1);
	memcpy(pl->net_address, pl_rw->net_address, 6);
	pl->connected                 = pl_rw->connected;
	pl->objnum                    = pl_rw->objnum;
	pl->n_packets_got             = pl_rw->n_packets_got;
	pl->n_packets_sent            = pl_rw->n_packets_sent;
	pl->flags                     = pl_rw->flags;
	pl->energy                    = pl_rw->energy;
	pl->shields                   = pl_rw->shields;
	pl->lives                     = pl_rw->lives;
	pl->level                     = pl_rw->level;
	pl->laser_level               = pl_rw->laser_level;
	pl->starting_level            = pl_rw->starting_level;
	pl->killer_objnum             = pl_rw->killer_objnum;
	pl->primary_weapon_flags      = pl_rw->primary_weapon_flags;
	pl->secondary_weapon_flags    = pl_rw->secondary_weapon_flags;
	for (i = 0; i < MAX_PRIMARY_WEAPONS; i++)
		pl->primary_ammo[i]   = pl_rw->primary_ammo[i];
	for (i = 0; i < MAX_SECONDARY_WEAPONS; i++)
		pl->secondary_ammo[i] = pl_rw->secondary_ammo[i];
	pl->last_score                = pl_rw->last_score;
	pl->score                     = pl_rw->score;
	pl->time_level                = pl_rw->time_level;
	pl->time_total                = pl_rw->time_total;
	/* cloak/invulnerability are stored as GameTime64-relative offsets in player_rw */
	pl->cloak_time                = epoch + pl_rw->cloak_time;
	pl->invulnerable_time         = epoch + pl_rw->invulnerable_time;
	pl->KillGoalCount             = pl_rw->KillGoalCount;
	pl->net_killed_total          = pl_rw->net_killed_total;
	pl->net_kills_total           = pl_rw->net_kills_total;
	pl->num_kills_level           = pl_rw->num_kills_level;
	pl->num_kills_total           = pl_rw->num_kills_total;
	pl->num_robots_level          = pl_rw->num_robots_level;
	pl->num_robots_total          = pl_rw->num_robots_total;
	pl->hostages_rescued_total    = pl_rw->hostages_rescued_total;
	pl->hostages_total            = pl_rw->hostages_total;
	pl->hostages_on_board         = pl_rw->hostages_on_board;
	pl->hostages_level            = pl_rw->hostages_level;
	pl->homing_object_dist        = pl_rw->homing_object_dist;
	pl->hours_level               = pl_rw->hours_level;
	pl->hours_total               = pl_rw->hours_total;
	return 1;
}

void state_player_rw_to_player(player_rw *saved, player *decoded)
{
	if (!state_decode_player(saved, decoded, GameTime64))
		Warning("Invalid native player restore epoch");
}

int state_read_player(PHYSFS_file *file, int swap, int64_t epoch, player *decoded)
{
	player_rw saved;
	if (!file || !decoded || !object_decode_epoch_valid(epoch)) return 0;
	const PHYSFS_sint64 start = PHYSFS_tell(file);
	if (start < 0) return 0;
	if (PHYSFS_read(file, &saved, sizeof(saved), 1) == 1) {
		player_rw_swap(&saved, swap);
		if (state_decode_player(&saved, decoded, epoch)) return 1;
	}
	PHYSFS_seek(file, start);
	return 0;
}


//-------------------------------------------------------------------
int state_callback(newmenu *menu, d_event *event, grs_bitmap *sc_bmp[])
{
	newmenu_item *items = newmenu_get_items(menu);
	int citem = newmenu_get_citem(menu);
	
	if ( (citem > 0) && (event->type == EVENT_NEWMENU_DRAW) )
	{
		if ( sc_bmp[citem-1] )	{
			int preview_x = (grd_curcanv->cv_bitmap.bm_w/2)-FSPACX(THUMBNAIL_W/2);

		#ifndef OGL
			grs_canvas *save_canv = grd_curcanv;
			grs_canvas *temp_canv = gr_create_canvas(FSPACX(THUMBNAIL_W),FSPACY(THUMBNAIL_H));
		#else
			int preview_y = items[0].y-FSPACY(3);
			int preview_w = FSPACX(THUMBNAIL_W);
			int preview_h = FSPACY(THUMBNAIL_H);

			/* D2 thumbnails are already remapped into the current palette when loaded.
			 * Upload them with the transient indexed blit path so OGL uses gr_current_pal
			 * instead of the cached bitmap uploader's default palette. */
			if (grd_curcanv->cv_bitmap.bm_type == BM_OGL) {
				ogl_ubitblt_i(preview_w, preview_h, preview_x, preview_y,
					THUMBNAIL_W, THUMBNAIL_H, 0, 0, sc_bmp[citem-1], &grd_curcanv->cv_bitmap, 1);
			} else {
				grs_canvas *temp_canv = gr_create_canvas(preview_w, preview_h);
				if (temp_canv) {
					gr_bitmap_scale_to(sc_bmp[citem-1], &temp_canv->cv_bitmap);
					gr_bitmap(preview_x, preview_y, &temp_canv->cv_bitmap);
					gr_free_canvas(temp_canv);
				}
			}
		#endif

		#ifndef OGL
			grs_point vertbuf[3] = {{0,0}, {0,0}, {i2f(THUMBNAIL_W*2),i2f(THUMBNAIL_H*24/10)} };
			gr_set_current_canvas(temp_canv);
			scale_bitmap(sc_bmp[citem-1], vertbuf, 0);
			gr_set_current_canvas( save_canv );
			gr_bitmap( preview_x, items[0].y-3, &temp_canv->cv_bitmap);
			gr_free_canvas(temp_canv);
		#endif
		}
		
		return 1;
	}
	
	return 0;
}

#if 0
void rpad_string( char * string, int max_chars )
{
	int i, end_found;

	end_found = 0;
	for( i=0; i<max_chars; i++ )	{
		if ( *string == 0 )
			end_found = 1;
		if ( end_found )
			*string = ' ';
		string++;
	}
	*string = 0;		// NULL terminate
}
#endif

static int state_default_item = 0;
//Since state_default_item should ALWAYS point to a valid savegame slot, we use this to check if we once already actually SAVED a game. If yes, state_quick_item will be equal state_default_item, otherwise it should be -1 on every new mission and tell us we need to select a slot for quicksave.
int state_quick_item = -1;

#ifdef __ANDROID__
static int state_android_empty_save_name_active = 0;

const char *state_android_get_empty_save_name(void)
{
	static char name[DESC_LENGTH + 1];

	if (!state_android_empty_save_name_active)
		return NULL;
	snprintf(name, sizeof(name), "level %d", Current_level_num);
	return name;
}
#endif

/* Present a menu for selection of a savegame filename.
 * For saving, dsc should be a pre-allocated buffer into which the new
 * savegame description will be stored.
 * For restoring, dsc should be NULL, in which case empty slots will not be
 * selectable and savagames descriptions will not be editable.
 */
int state_get_savegame_filename(char * fname, char * dsc, char * caption, int blind_save)
{
	PHYSFS_file * fp;
	int i, choice, version, nsaves;
	newmenu_item m[NUM_SAVES+1];
	char filename[NUM_SAVES][PATH_MAX];
	char desc[NUM_SAVES][DESC_LENGTH + 16];
	grs_bitmap *sc_bmp[NUM_SAVES];
	char id[5], dummy_callsign[CALLSIGN_LEN+1];
	int valid;

	nsaves=0;
	m[0].type = NM_TYPE_TEXT; m[0].text = "\n\n\n\n";
	for (i=0;i<NUM_SAVES; i++ )	{
		sc_bmp[i] = NULL;
#ifdef __ANDROID__
		state_android_build_save_filename(filename[i], PATH_MAX, i,
			(Game_mode & GM_MULTI_COOP) ? 1 : 0, dsc != NULL);
#else
		snprintf( filename[i], PATH_MAX, GameArg.SysUsePlayersDir? "Players/%s.%sg%x" : "%s.%sg%x", Players[Player_num].callsign, (Game_mode & GM_MULTI_COOP)?"m":"s", i );
#endif
		valid = 0;
		fp = PHYSFSX_openReadBuffered(filename[i]);
#ifdef __ANDROID__
		/* Autosave slots use COOP_AUTOSAVE_CALLSIGN instead of the
		 * player's callsign so they survive callsign changes */
		if (!fp && (Game_mode & GM_MULTI_COOP) &&
		    i >= COOP_AUTOSAVE_SLOT_FIRST && i < COOP_AUTOSAVE_SLOT_FIRST + COOP_AUTOSAVE_SLOT_COUNT) {
			state_android_build_coop_autosave_filename(filename[i], PATH_MAX, i);
			fp = PHYSFSX_openReadBuffered(filename[i]);
		}
#endif
		if ( fp ) {
			//Read id
			PHYSFS_read(fp, id, sizeof(char) * 4, 1);
			if ( !memcmp( id, dgss_id, 4 )) {
				//Read version
				PHYSFS_read(fp, &version, sizeof(int), 1);
				// In case it's Coop, read state_game_id & callsign as well
				if (Game_mode & GM_MULTI_COOP)
				{
					PHYSFS_seek(fp, PHYSFS_tell(fp) + sizeof(PHYSFS_sint32)); // skip state_game_id
					PHYSFS_read(fp, &dummy_callsign, sizeof(char)*CALLSIGN_LEN+1, 1);
				}
				if ((version >= STATE_COMPATIBLE_VERSION) || (SWAPINT(version) >= STATE_COMPATIBLE_VERSION)) {
					// Read description
					PHYSFS_read(fp, desc[i], sizeof(char) * DESC_LENGTH, 1);
					//rpad_string( desc[i], DESC_LENGTH-1 );
					if (dsc == NULL) m[i+1].type = NM_TYPE_MENU;
					// Read thumbnail
					sc_bmp[i] = state_read_thumbnail(fp, version);
					nsaves++;
					valid = 1;
				}
			}
			PHYSFS_close(fp);
		} 
		if (!valid) {
			strcpy( desc[i], TXT_EMPTY );
			//rpad_string( desc[i], DESC_LENGTH-1 );
			if (dsc == NULL) m[i+1].type = NM_TYPE_TEXT;
		}
		if (dsc != NULL) {
			m[i+1].type = NM_TYPE_INPUT_MENU;
		}
		m[i+1].text_len = DESC_LENGTH-1;
		m[i+1].text = desc[i];
	}

	if ( dsc == NULL && nsaves < 1 )	{
		nm_messagebox( NULL, 1, "Ok", "No saved games were found!" );
		return 0;
	}

	sc_last_item = -1;

	if (blind_save && state_quick_item < 0)
		blind_save = 0;		// haven't picked a slot yet

	if (blind_save)
		choice = state_default_item + 1;
	else {
#ifdef __ANDROID__
		extern volatile int g_saveload_menu_active;
		g_saveload_menu_active = 1;
		state_android_empty_save_name_active = dsc != NULL;
#endif
		choice = newmenu_do2( NULL, caption, NUM_SAVES+1, m, (int (*)(newmenu *, d_event *, void *))state_callback, sc_bmp, state_default_item + 1, NULL );
#ifdef __ANDROID__
		state_android_empty_save_name_active = 0;
		g_saveload_menu_active = 0;
#endif
	}

	for (i=0; i<NUM_SAVES; i++ )	{
		if ( sc_bmp[i] )
			gr_free_bitmap( sc_bmp[i] );
	}

	if (choice > 0) {
		strcpy( fname, filename[choice-1] );
		if ( dsc != NULL ) strcpy( dsc, desc[choice-1] );
		state_quick_item = state_default_item = choice - 1;
		return choice;
	}
	return 0;
}

int state_get_save_file(char * fname, char * dsc, int blind_save)
{
	return state_get_savegame_filename(fname, dsc, "Save Game", blind_save);
}

int state_get_restore_file(char * fname)
{
	return state_get_savegame_filename(fname, NULL, "Select Game to Restore", 0);
}

#define	DESC_OFFSET	8

//	-----------------------------------------------------------------------------------
//	Imagine if C had a function to copy a file...
int copy_file(char *old_file, char *new_file)
{
	sbyte	*buf;
	int		buf_size;
	struct PHYSFS_File *in_file, *out_file;

	out_file = PHYSFS_openWrite(new_file);

	if (out_file == NULL)
		return -1;

	in_file = PHYSFS_openRead(old_file);

	if (in_file == NULL)
		return -2;

	buf_size = state_android_physfs_raw_length(in_file);
	while (buf_size && !(buf = d_malloc(buf_size)))
		buf_size /= 2;
	if (buf_size == 0)
		return -5;	// likely to be an empty file

	while (!state_android_physfs_raw_eof(in_file))
	{
		int bytes_read;

		bytes_read = state_android_physfs_raw_read(in_file, buf, 1, buf_size);
		if (bytes_read < 0)
			Error("Cannot read from file <%s>: %s", old_file, PHYSFS_getLastError());

		Assert(bytes_read == buf_size || state_android_physfs_raw_eof(in_file));

		if (state_android_physfs_raw_write(out_file, buf, 1, bytes_read) < bytes_read)
			Error("Cannot write to file <%s>: %s", new_file, PHYSFS_getLastError());
	}

	d_free(buf);

	if (!state_android_physfs_raw_close(in_file))
	{
		state_android_physfs_raw_close(out_file);
		return -3;
	}

	if (!state_android_physfs_raw_close(out_file))
		return -4;

	return 0;
}

extern int Final_boss_is_dead;

//	-----------------------------------------------------------------------------------
int state_save_all(int secret_save, char *filename_override, int blind_save)
{
	int	rval, filenum = -1;
	char	filename[PATH_MAX], desc[DESC_LENGTH+1];

#ifdef __ANDROID__
	state_checkpoint_drain();
#endif

	if ((Current_level_num < 0) && (secret_save == 0)
#ifdef __ANDROID__
	    && !(Game_mode & GM_MULTI_COOP)
#endif
	) {
		HUD_init_message_literal(HM_DEFAULT,  "Can't save in secret level!" );
		return 0;
	}

	if (Final_boss_is_dead)		//don't allow save while final boss is dying
		return 0;

	if ( Game_mode & GM_MULTI )
	{
		if (Game_mode & GM_MULTI_COOP)
			multi_initiate_save_game();
		return 0;
	}

	//	If this is a secret save and the control center has been destroyed, don't allow
	//	return to the base level.
	if (secret_save && (Control_center_destroyed)) {
		PHYSFS_delete(SECRETB_FILENAME);
		return 0;
	}

	stop_time();

	memset(&filename, '\0', PATH_MAX);
	memset(&desc, '\0', DESC_LENGTH+1);
	if (secret_save == 1) {
		filename_override = filename;
		sprintf(filename_override, SECRETB_FILENAME);
	} else if (secret_save == 2) {
		filename_override = filename;
		sprintf(filename_override, SECRETC_FILENAME);
	} else {
		if (!(filenum = state_get_save_file(filename, desc, blind_save)))
		{
			start_time();
			return 0;
		}
	}
		
	//	MK, 1/1/96
	//	Do special secret level stuff.
	//	If secret.sgc exists, then copy it to Nsecret.sgc (where N = filenum).
	//	If it doesn't exist, then delete Nsecret.sgc
	if (!secret_save && !(Game_mode & GM_MULTI_COOP)) {
		int	rval;
		char	temp_fname[PATH_MAX], fc;

		if (filenum != -1) {

			if (filenum >= 10)
				fc = (filenum-10) + 'a';
			else
				fc = '0' + filenum;

#ifdef __ANDROID__
			state_android_build_secret_filename(temp_fname, PATH_MAX, filenum);
#else
			sprintf(temp_fname, GameArg.SysUsePlayersDir? "Players/%csecret.sgc" : "%csecret.sgc", fc);
#endif

			if (PHYSFSX_exists(temp_fname,0))
			{
				if (!PHYSFS_delete(temp_fname))
					Error("Cannot delete file <%s>: %s", temp_fname, PHYSFS_getLastError());
			}

			if (PHYSFSX_exists(SECRETC_FILENAME,0))
			{
#ifdef __ANDROID__
				state_android_ensure_parent_dirs_for_path(temp_fname);
#endif
				rval = copy_file(SECRETC_FILENAME, temp_fname);
				Assert(rval == 0);	//	Oops, error copying secret.sgc to temp_fname!
				(void)rval;
			}
		}
	}

#ifdef __ANDROID__
	rval = state_android_save_to_path(filename, desc,
	                                    ANDROID_SAVE_META_KIND_MANUAL, 0);
	if (secret_save == 2) state_android_secret_companion_changed();
#else
	rval = state_save_all_sub(filename, desc);
#endif

	if (rval && !secret_save)
		HUD_init_message_literal(HM_DEFAULT, "Game saved");

	return rval;
}

extern	fix	Flash_effect;
extern fix64 Time_flash_last_played;


int state_save_all_sub(char *filename, char *desc)
{
	int i,j;
	PHYSFS_file *fp;
	grs_canvas * cnv;
	char mission_filename[9] = {0};
	char long_mission[128] = {0};
	const char *mission_name = Current_mission ? Current_mission_filename : NULL;
	const size_t mission_length = mission_name ? strlen(mission_name) : 0;
#ifdef __ANDROID__
	int wrote_launcher_thumbnail = 0;
#endif
#if defined(OGL) && !defined(OGLES)
	GLint gl_draw_buffer;
#endif
	fix tmptime32 = 0;

	if (!save_epoch_valid(GameTime64) || !mission_length || mission_length >= sizeof(long_mission)) {
		start_time();
		return 0;
	}

	/* Active flyouts and deaths are not resumable gameplay checkpoints */
	if (Endlevel_sequence || Player_is_dead) {
#ifdef __ANDROID__
		debug_log_force(DLOG_COOP_DESYNC, "save rejected: dead=%d flyout=%d paused=%d mode=%x", Player_is_dead, Endlevel_sequence, game_is_time_paused(), Game_mode);
#endif
		/* Balance the caller's save pause on rejection, as on every other exit */
		start_time();
		return 0;
	}

	#ifndef NDEBUG
	if (GameArg.SysUsePlayersDir && strncmp(filename, "Players/", 8))
		Int3();
	#endif

	fp = PHYSFSX_openWriteBuffered(filename);
	if ( !fp ) {
		nm_messagebox(NULL, 1, TXT_OK, "Error writing savegame.\nPossibly out of disk\nspace.");
		start_time();
		return 0;
	}

//Save id
	PHYSFS_write(fp, dgss_id, sizeof(char) * 4, 1);

//Save version
	/* Ordinary D2 retains its existing format; only imported D1 adds identity */
	i = d1_in_d2_use_d1_gameplay() ? D1_IN_D2_SAVE_VERSION : STATE_VERSION;
	PHYSFS_write(fp, &i, sizeof(int), 1);

// Save Coop state_game_id and this Player's callsign. Oh the redundancy... we have this one later on but Coop games want to read this before loading a state so for easy access save this here, too
	if (Game_mode & GM_MULTI_COOP)
	{
		PHYSFS_write(fp, &state_game_id, sizeof(uint), 1);
		PHYSFS_write(fp, &Players[Player_num].callsign, sizeof(char)*CALLSIGN_LEN+1, 1);
	}

//Save description
	PHYSFS_write(fp, desc, sizeof(char) * DESC_LENGTH, 1);

#ifdef __ANDROID__
	android_save_probe_mark("open_header");
#endif
// Save the current screen shot...
	// Headless verification saves native world state without a render context
	if (g_android_save_blank_thumbnail || GameArg.SysInputDemoNoRender) {
		state_write_blank_thumbnail(fp);
	} else {
	cnv = gr_create_canvas( THUMBNAIL_W, THUMBNAIL_H );
	if ( cnv )
	{
#ifdef OGL
		ubyte *buf;
		ubyte *rgb;
		int k;
#endif
		grs_canvas * cnv_save;
		cnv_save = grd_curcanv;

		gr_set_current_canvas( cnv );

		render_frame(0, 0);

#if defined(OGL)
		buf = d_malloc(THUMBNAIL_W * THUMBNAIL_H * 4);
		rgb = d_malloc(THUMBNAIL_RGB_BYTES);
#ifndef OGLES
 		glGetIntegerv(GL_DRAW_BUFFER, &gl_draw_buffer);
 		glReadBuffer(gl_draw_buffer);
#endif
		ogl_prepare_framebuffer_readback();
		glReadPixels(0, SHEIGHT - THUMBNAIL_H, THUMBNAIL_W, THUMBNAIL_H, GL_RGBA, GL_UNSIGNED_BYTE, buf);
		// Store as 6-bit RGB (Descent palette range), Y-flipped so the
		// thumbnail reads top-down at preview time.
		k = THUMBNAIL_H;
		for (i = 0; i < THUMBNAIL_W * THUMBNAIL_H; i++) {
			int dst;
			if (!(j = i % THUMBNAIL_W))
				k--;
			dst = (THUMBNAIL_W * k + j) * 3;
			rgb[dst]     = buf[4*i]     / 4;
			rgb[dst + 1] = buf[4*i + 1] / 4;
			rgb[dst + 2] = buf[4*i + 2] / 4;
		}
		if (PHYSFS_write(fp, rgb, THUMBNAIL_RGB_BYTES, 1) == 1) {
#ifdef __ANDROID__
			wrote_launcher_thumbnail = 1;
#endif
		} else {
#ifdef __ANDROID__
			android_save_meta_clear_cached_thumbnail();
#endif
		}
		d_free(rgb);
		d_free(buf);
#else
		{
			ubyte *rgb = d_malloc(THUMBNAIL_RGB_BYTES);
			if (rgb) {
				for (i = 0; i < THUMBNAIL_W * THUMBNAIL_H; i++) {
					ubyte idx = cnv->cv_bitmap.bm_data[i];
					rgb[i*3]     = gr_palette[idx*3];
					rgb[i*3 + 1] = gr_palette[idx*3 + 1];
					rgb[i*3 + 2] = gr_palette[idx*3 + 2];
				}
				if (PHYSFS_write(fp, rgb, THUMBNAIL_RGB_BYTES, 1) == 1) {
#ifdef __ANDROID__
					wrote_launcher_thumbnail = 1;
#endif
				} else {
#ifdef __ANDROID__
					android_save_meta_clear_cached_thumbnail();
#endif
				}
				d_free(rgb);
			} else {
				state_write_blank_thumbnail(fp);
			}
		}
#endif

		gr_set_current_canvas(cnv_save);
		gr_free_canvas( cnv );
#ifdef __ANDROID__
		if (wrote_launcher_thumbnail)
			state_android_cache_launcher_thumbnail();
#endif
	}
	else
	{
		state_write_blank_thumbnail(fp);
	}
	}

#ifdef __ANDROID__
	android_save_probe_mark("thumbnail");
#endif
// Save the Between levels flag...
	i = 0;
	PHYSFS_write(fp, &i, sizeof(int), 1);

// Save the mission info...
	/* The native reader accepts the Rebirth pathname field after marker 1. */
	if (mission_length < sizeof(mission_filename))
		memcpy(mission_filename, mission_name, mission_length);
	else {
		mission_filename[8] = 1;
		memcpy(long_mission, mission_name, mission_length);
	}
	if (PHYSFS_write(fp, mission_filename, sizeof(mission_filename), 1) != 1 ||
	    (mission_filename[8] == 1 && PHYSFS_write(fp, long_mission, sizeof(long_mission), 1) != 1)) {
		PHYSFS_close(fp);
		start_time();
		return 0;
	}

//Save level info
	PHYSFS_write(fp, &Current_level_num, sizeof(int), 1);
	PHYSFS_write(fp, &Next_level_num, sizeof(int), 1);

//Save GameTime
// Legacy fixed32 clock stays zero: existing timestamp fields remain relative.
// New saves carry an authoritative fixed64 epoch immediately afterward, so
// ordinary restore preserves simulation phase without changing those codecs.
	tmptime32 = 0;
	PHYSFS_write(fp, &tmptime32, sizeof(fix), 1);
	if (!save_epoch_write(fp, GameTime64)) {
		PHYSFS_close(fp);
		start_time();
		return 0;
	}

//Save player info
	//PHYSFS_write(fp, &Players[Player_num], sizeof(player), 1);
	{
		player_rw pl_rw;
		memset(&pl_rw, 0, sizeof(player_rw));
		state_player_to_player_rw(&Players[Player_num], &pl_rw);
		PHYSFS_write(fp, &pl_rw, sizeof(player_rw), 1);
	}

// Save the current weapon info
	PHYSFS_write(fp, &Players[Player_num].primary_weapon, sizeof(sbyte), 1);
	PHYSFS_write(fp, &Players[Player_num].secondary_weapon, sizeof(sbyte), 1);

// Save the difficulty level
	PHYSFS_write(fp, &Difficulty_level, sizeof(int), 1);
	PHYSFS_write(fp, &Difficulty_level_changed, sizeof(int), 1);
	PHYSFS_write(fp, &Difficulty_level_min_seen, sizeof(int), 1);
	PHYSFS_write(fp, &Difficulty_level_max_seen, sizeof(int), 1);

// Save cheats enabled
	PHYSFS_write(fp, &cheats.enabled, sizeof(int), 1);

//Save object info
	if (d1_in_d2_use_d1_gameplay() && !d1_in_d2_write_saved_asset_identity(fp)) {
		PHYSFS_close(fp);
		return 0;
	}
	i = Highest_object_index+1;
	PHYSFS_write(fp, &i, sizeof(int), 1);
	//PHYSFS_write(fp, Objects, sizeof(object), i);
	for (i = 0; i <= Highest_object_index; i++)
	{
		object_rw obj_rw;
		memset(&obj_rw, 0, sizeof(object_rw));
		state_object_to_object_rw(&Objects[i], &obj_rw);
#ifdef __ANDROID__
		if (Objects[i].type == OBJ_ROBOT && Robot_info[Objects[i].id].boss_flag)
			debug_log(DLOG_GAME,
			          "save boss shields: obj=%d robot=%d shields=%d strength=%d difficulty=%d",
			          i, Objects[i].id, Objects[i].shields,
			          Robot_info[Objects[i].id].strength, Difficulty_level);
#endif
		PHYSFS_write(fp, &obj_rw, sizeof(object_rw), 1);
	}
	
//Save wall info
	i = Num_walls;
	PHYSFS_write(fp, &i, sizeof(int), 1);
	PHYSFS_write(fp, Walls, sizeof(wall), i);

//Save exploding wall info
	i = MAX_EXPLODING_WALLS;
	PHYSFS_write(fp, &i, sizeof(int), 1);
	PHYSFS_write(fp, expl_wall_list, sizeof(*expl_wall_list), i);

//Save door info
	i = Num_open_doors;
	PHYSFS_write(fp, &i, sizeof(int), 1);
	PHYSFS_write(fp, ActiveDoors, sizeof(active_door), i);

//Save cloaking wall info
	i = Num_cloaking_walls;
	PHYSFS_write(fp, &i, sizeof(int), 1);
	PHYSFS_write(fp, CloakingWalls, sizeof(cloaking_wall), i);

//Save trigger info
	PHYSFS_write(fp, &Num_triggers, sizeof(int), 1);
	for (i = 0; i < Num_triggers; ++i)
		PHYSFS_write(fp, &Triggers[i], TRIGGER_DISK_SIZE, 1);

	// Save tmap info
	for (i = 0; i <= Highest_segment_index; i++)
	{
		for (j = 0; j < 6; j++)
		{
			PHYSFS_write(fp, &Segments[i].sides[j].wall_num, sizeof(short), 1);
			PHYSFS_write(fp, &Segments[i].sides[j].tmap_num, sizeof(short), 1);
			PHYSFS_write(fp, &Segments[i].sides[j].tmap_num2, sizeof(short), 1);
		}
	}

// Save the fuelcen info
	PHYSFS_write(fp, &Control_center_destroyed, sizeof(int), 1);
	PHYSFS_write(fp, &Countdown_timer, sizeof(int), 1);
	PHYSFS_write(fp, &Num_robot_centers, sizeof(int), 1);
	PHYSFS_write(fp, RobotCenters, sizeof(matcen_info), Num_robot_centers);
	PHYSFS_write(fp, &ControlCenterTriggers, sizeof(control_center_triggers), 1);
	PHYSFS_write(fp, &Num_fuelcenters, sizeof(int), 1);
	PHYSFS_write(fp, Station, sizeof(FuelCenter), Num_fuelcenters);

// Save the control cen info
	PHYSFS_write(fp, &Control_center_been_hit, sizeof(int), 1);
	PHYSFS_write(fp, &Control_center_player_been_seen, sizeof(int), 1);
	PHYSFS_write(fp, &Control_center_next_fire_time, sizeof(int), 1);
	PHYSFS_write(fp, &Control_center_present, sizeof(int), 1);
	PHYSFS_write(fp, &Dead_controlcen_object_num, sizeof(int), 1);

// Save the AI state
	ai_save_state( fp );

// Save the automap visited info
	if ( Highest_segment_index+1 > MAX_SEGMENTS_ORIGINAL )
	{
		PHYSFS_write(fp, Automap_visited, sizeof(ubyte), Highest_segment_index + 1);
	}
	else
		PHYSFS_write(fp, Automap_visited, sizeof(ubyte), MAX_SEGMENTS_ORIGINAL);

	PHYSFS_write(fp, &state_game_id, sizeof(uint), 1);
	i = 0;
	PHYSFS_write(fp, &cheats.rapidfire, sizeof(int), 1);
	PHYSFS_write(fp, &i, sizeof(int), 1); // was Lunacy
	PHYSFS_write(fp, &i, sizeof(int), 1); // was Lunacy, too... and one was Ugly robot stuff a long time ago...

	// Save automap marker info

	PHYSFS_write(fp, MarkerObject, sizeof(MarkerObject) ,1);
	PHYSFS_write(fp, &Players[0].callsign[0], sizeof(char), (NUM_MARKERS)*(CALLSIGN_LEN+1)); // PHYSFS_write(fp, MarkerOwner, sizeof(MarkerOwner), 1); MarkerOwner is obsolete
	PHYSFS_write(fp, MarkerMessage, sizeof(MarkerMessage), 1);

	PHYSFS_write(fp, &Players[Player_num].afterburner_charge, sizeof(fix), 1);

	//save last was super information
	PHYSFS_write(fp, &Primary_last_was_super, sizeof(Primary_last_was_super), 1);
	PHYSFS_write(fp, &Secondary_last_was_super, sizeof(Secondary_last_was_super), 1);

	//	Save flash effect stuff
	PHYSFS_write(fp, &Flash_effect, sizeof(int), 1);
	if (Time_flash_last_played - GameTime64 < F1_0*(-18000))
		tmptime32 = F1_0*(-18000);
	else
		tmptime32 = Time_flash_last_played - GameTime64;
	PHYSFS_write(fp, &tmptime32, sizeof(fix), 1);
	PHYSFS_write(fp, &PaletteRedAdd, sizeof(int), 1);
	PHYSFS_write(fp, &PaletteGreenAdd, sizeof(int), 1);
	PHYSFS_write(fp, &PaletteBlueAdd, sizeof(int), 1);
	if ( Highest_segment_index+1 > MAX_SEGMENTS_ORIGINAL )
	{
		PHYSFS_write(fp, Light_subtracted, sizeof(Light_subtracted[0]), Highest_segment_index + 1);
	}
	else
		PHYSFS_write(fp, Light_subtracted, sizeof(Light_subtracted[0]), MAX_SEGMENTS_ORIGINAL);
	PHYSFS_write(fp, &First_secret_visit, sizeof(First_secret_visit), 1);
	PHYSFS_write(fp, &Omega_charge, sizeof(Omega_charge), 1);

// Save Coop Info
	if (Game_mode & GM_MULTI_COOP)
	{
		for (i = 0; i < MAX_PLAYERS; i++) // I know, I know we only allow 4 players in coop. I screwed that up. But if we ever allow 8 players in coop, who's gonna laugh then?
		{
			player_rw pl_rw;
			memset(&pl_rw, 0, sizeof(player_rw));
			state_player_to_player_rw(&Players[i], &pl_rw);
			PHYSFS_write(fp, &pl_rw, sizeof(player_rw), 1);
		}
		PHYSFS_write(fp, &Netgame.mission_title, sizeof(char), MISSION_NAME_LEN+1);
		PHYSFS_write(fp, &Netgame.mission_name, sizeof(char), 9);
		PHYSFS_write(fp, &Netgame.levelnum, sizeof(int), 1);
		PHYSFS_write(fp, &Netgame.difficulty, sizeof(ubyte), 1);
		PHYSFS_write(fp, &Netgame.game_status, sizeof(ubyte), 1);
		PHYSFS_write(fp, &Netgame.numplayers, sizeof(ubyte), 1);
		PHYSFS_write(fp, &Netgame.max_numplayers, sizeof(ubyte), 1);
		PHYSFS_write(fp, &Netgame.numconnected, sizeof(ubyte), 1);
		PHYSFS_write(fp, &Netgame.level_time, sizeof(int), 1);
	}

#ifdef __ANDROID__
	android_save_probe_mark("world");
#endif
	if (!state_write_runtime_state(fp)) {
		PHYSFS_close(fp);
		start_time();
		return 0;
	}
#ifdef DXX_XL_RUNTIME
	if (!xl_wall_trigger_write(fp)) {
		PHYSFS_close(fp);
		start_time();
		return 0;
	}
#endif

#ifdef __ANDROID__
	android_save_probe_mark("runtime");
	if (!state_android_write_save_metadata(fp, desc, mission_name)) {
		con_printf(CON_URGENT,
			"coop_save: failed to write complete metadata\n");
		PHYSFS_close(fp);
		start_time();
		return 0;
	}
#endif

#ifdef __ANDROID__
	android_save_probe_mark("launcher_metadata");
#endif
	if (!PHYSFS_close(fp)) {
		start_time();
		return 0;
	}
	
	start_time();

	return 1;
}

//	-----------------------------------------------------------------------------------
//	Set the player's position from the globals Secret_return_segment and Secret_return_orient.
void set_pos_from_return_segment(void)
{
	int	plobjnum = Players[Player_num].objnum;

	compute_segment_center(&Objects[plobjnum].pos, &Segments[Secret_return_segment]);
	obj_relink(plobjnum, Secret_return_segment);
	reset_player_object();
	Objects[plobjnum].orient = Secret_return_orient;
}

//	-----------------------------------------------------------------------------------
#ifdef __ANDROID__
static int state_android_slot_from_direct_restore_path(const char *filename)
{
	const char *dot;
	int slot;

	if (!filename) {
		debug_log(DLOG_GAME,
		          "restore direct path slot parse: filename=<null> slot=-1 reason=null");
		return -1;
	}
	dot = strrchr(filename, '.');
	if (!dot || dot[4] != '\0') {
		debug_log(DLOG_GAME,
		          "restore direct path slot parse: filename='%s' slot=-1 reason=bad_suffix",
		          filename);
		return -1;
	}
	if ((dot[1] != 's' && dot[1] != 'S' && dot[1] != 'm' && dot[1] != 'M') ||
	    (dot[2] != 'g' && dot[2] != 'G') ||
	    dot[3] < '0' || dot[3] > '9') {
		debug_log(DLOG_GAME,
		          "restore direct path slot parse: filename='%s' slot=-1 reason=not_save_slot",
		          filename);
		return -1;
	}
	slot = dot[3] - '0';
	debug_log(DLOG_GAME,
	          "restore direct path slot parse: filename='%s' slot=%d",
	          filename, slot);
	return slot;
}
#endif

int state_restore_all(int in_game, int secret_restore, char *filename_override)
{
	char filename[PATH_MAX];
	int	filenum = -1;

#ifdef __ANDROID__
	state_checkpoint_drain();
	debug_log(DLOG_GAME,
	          "restore all enter: game=d2 in_game=%d secret=%d override='%s' newdemo=%d game_mode=%d level=%d callsign='%s'",
	          in_game, secret_restore, filename_override ? filename_override : "",
	          Newdemo_state, Game_mode, Current_level_num,
	          Players[Player_num].callsign);
#endif
	if (in_game && (Current_level_num < 0) && (secret_restore == 0)
#ifdef __ANDROID__
	    && !(Game_mode & GM_MULTI_COOP)
#endif
	) {
#ifdef __ANDROID__
		debug_log(DLOG_GAME,
		          "restore all return: game=d2 reason=secret_level_guard level=%d",
		          Current_level_num);
#endif
		HUD_init_message_literal(HM_DEFAULT,  "Can't restore in secret level!" );
		return 0;
	}

	if ( Newdemo_state == ND_STATE_RECORDING ) {
#ifdef __ANDROID__
		debug_log(DLOG_GAME, "restore all: game=d2 stopping active demo recording");
#endif
		newdemo_stop_recording(0);
	}

	if ( Newdemo_state != ND_STATE_NORMAL ) {
#ifdef __ANDROID__
		debug_log(DLOG_GAME,
		          "restore all return: game=d2 reason=newdemo_state state=%d",
		          Newdemo_state);
#endif
		return 0;
	}

	if ( Game_mode & GM_MULTI )
	{
#ifdef __ANDROID__
		debug_log(DLOG_GAME,
		          "restore all return: game=d2 reason=multiplayer mode=%d",
		          Game_mode);
#endif
		if (Game_mode & GM_MULTI_COOP)
			multi_initiate_restore_game();
		return 0;
	}

	stop_time();

	if (filename_override) {
		strcpy(filename, filename_override);
#ifdef __ANDROID__
		if (!state_android_recover_save_path(filename)) {
			start_time();
			return 0;
		}
		filenum = state_android_slot_from_direct_restore_path(filename_override);
		debug_log(DLOG_GAME,
		          "restore all filename selected: game=d2 source=override file='%s' slot=%d",
		          filename, filenum);
#else
		filenum = NUM_SAVES+1; // place outside of save slots
#endif
	} else if (!(filenum = state_get_restore_file(filename)))	{
#ifdef __ANDROID__
		debug_log(DLOG_GAME, "restore all return: game=d2 reason=no_restore_file");
#endif
		start_time();
		return 0;
	}
	
	//	MK, 1/1/96
	//	Do special secret level stuff.
	//	If Nsecret.sgc (where N = filenum) exists, then copy it to secret.sgc.
	#ifdef __ANDROID__
	/* Commit the companion only after the primary and companion preflights succeed */
	if (!secret_restore && in_game && nm_messagebox(NULL, 2, "Yes", "No", "Restore Game?") != 0) {
		start_time();
		return 0;
	}
	start_time();
	if (!state_restore_all_sub(filename, secret_restore)) return 0;
	#endif
	//	If it doesn't exist, then delete secret.sgc
	if (!secret_restore) {
		int	rval;
		int	has_companion;
		char	temp_fname[PATH_MAX], fc;

		if (filenum != -1) {
			if (filenum >= 10)
				fc = (filenum-10) + 'a';
			else
				fc = '0' + filenum;

#ifdef __ANDROID__
			if (!state_android_build_secret_filename(temp_fname, PATH_MAX, filenum)) {
				debug_log(DLOG_GAME,
				          "restore secret companion skipped: game=d2 reason=build_failed slot=%d",
				          filenum);
				temp_fname[0] = '\0';
			}
#else
			snprintf(temp_fname, PATH_MAX, GameArg.SysUsePlayersDir? "Players/%csecret.sgc" : "%csecret.sgc", fc);
#endif
			has_companion = temp_fname[0] && PHYSFSX_exists(temp_fname,0);

#ifdef __ANDROID__
			debug_log(DLOG_GAME,
			          "restore secret companion: game=d2 slot=%d companion='%s' exists=%d mission_loaded=%d",
			          filenum, temp_fname, has_companion,
			          Current_mission ? 1 : 0);
#endif
			if (has_companion)
			{
				rval = copy_file(temp_fname, SECRETC_FILENAME);
#ifdef __ANDROID__
				if (rval)
					debug_log(DLOG_GAME,
					          "restore secret companion copy failed: game=d2 companion='%s' result=%d",
					          temp_fname, rval);
#endif
				Assert(rval == 0);	//	Oops, error copying temp_fname to secret.sgc!
				(void)rval;
			} else {
				PHYSFS_delete(SECRETC_FILENAME);
			}
#ifdef __ANDROID__
			state_android_secret_companion_changed();
#endif
		}
#ifdef __ANDROID__
		else {
			debug_log(DLOG_GAME,
			          "restore secret companion skipped: game=d2 reason=no_slot file='%s'",
			          filename);
		}
#endif
	}

#ifndef __ANDROID__
	if ( !secret_restore && in_game ) {
		int choice;
		choice =  nm_messagebox( NULL, 2, "Yes", "No", "Restore Game?" );
		if ( choice != 0 )	{
			start_time();
			return 0;
		}
	}

	start_time();

	return state_restore_all_sub(filename, secret_restore);
#else
	return 1;
#endif
}

int state_restore_all_path(int in_game, char *filename_override)
{
	return state_restore_all(in_game, 0, filename_override);
}

extern void init_player_stats_new_ship(ubyte pnum);

void ShowLevelIntro(int level_num);

extern void do_cloak_invul_secret_stuff(fix64 old_gametime);
extern void copy_defaults_to_robot(object *objp);

static int restore_requires_menu;
#if defined(__ANDROID__) && defined(INTROSPECT_ON)
static int restore_test_fail_after_hide;
void state_restore_test_fail_after_hide(void) { restore_test_fail_after_hide = 1; }
#endif
int state_restore_take_menu_request(void)
{
	int requested = restore_requires_menu;
	restore_requires_menu = 0;
#ifdef __ANDROID__
	if (requested) debug_log_force(DLOG_COOP_DESYNC, "restore menu request consumed: level=%d mode=%x window=%p", Current_level_num, Game_mode, (void *) Game_wind);
#endif
	return requested;
}

#ifdef __ANDROID__
static int state_restore_all_sub_impl(char *filename, int secret_restore, int *world_changed);
int state_restore_all_sub(char *filename, int secret_restore)
{
	int world_changed = 0;
	mod_save_begin();
	android_restore_begin("d2", filename, Current_level_num,
	                      (Game_mode & GM_MULTI_COOP) && multi_i_am_master(),
	                      Game_wind && window_is_visible(Game_wind));
	int result = state_restore_all_sub_impl(filename, secret_restore, &world_changed);
	mod_save_finished(result);
	if (Game_wind && !window_is_visible(Game_wind)) window_set_visible(Game_wind, 1);
	if (!result && world_changed) {
		restore_requires_menu = 1;
		debug_log_force(DLOG_COOP_DESYNC, "restore menu request armed: level=%d mode=%x window=%p", Current_level_num, Game_mode, (void *) Game_wind);
	}
	android_restore_finished(result, Game_wind && window_is_visible(Game_wind));
	if (result) android_pause_new_session();
	return result;
}
static int state_restore_all_sub_impl(char *filename, int secret_restore, int *world_changed)
#else
int state_restore_all_sub(char *filename, int secret_restore)
#endif
{
	int version,i, j, segnum, coop_player_got[MAX_PLAYERS], coop_org_objnum = Players[Player_num].objnum;
	int saved_guidebot_mode = -1;
#ifdef DXX_XL_RUNTIME
	struct xl_saved_trigger_input *incoming_xl = NULL;
#endif
	d2_object_decode_context decode_context;
	state_guided_owner guided_owners[MAX_PLAYERS];
	object * obj;
	PHYSFS_file *fp;
	int swap = 0;	// if file is not endian native, have to swap all shorts and ints
	int current_level;
	char mission[128];
	char desc[DESC_LENGTH+1];
	char id[5];
	char org_callsign[CALLSIGN_LEN+16];
	fix tmptime32 = 0;
	fix64	old_gametime = GameTime64;
	fix64 saved_epoch = 0;
	// Save restoration owns the global level. Keep its texture scratch
	// off the thread stack when restoring large XL maps.
	static short TempTmapNum[MAX_SEGMENTS][MAX_SIDES_PER_SEGMENT];
	static short TempTmapNum2[MAX_SEGMENTS][MAX_SIDES_PER_SEGMENT];
#ifdef __ANDROID__
	player coop_live_players[MAX_PLAYERS];
	const fix64 coop_live_time = GameTime64;
	memcpy(coop_live_players, Players, sizeof(coop_live_players));
	struct android_profile_restore_metrics restore_profile = { 0 };
	const long long restore_profile_start_us = android_profile_monotonic_us();
	const int restore_profile_had_game_window = Game_wind != NULL;
	long long restore_profile_before_level_us;
	long long restore_profile_after_level_us;
	long long restore_profile_after_state_us;
	if (!(Game_mode & GM_MULTI_COOP) && state_android_save_filename_is_coop(filename)) {
		debug_log(DLOG_GAME, "restore rejected coop save in single-player: game=d2 file='%s'", filename);
		state_android_prepare_modal_error_background("coop save launched as single-player");
		nm_messagebox(NULL, 1, "Ok",
		              "This is a co-op save.\nIt cannot be loaded as\na single-player game.");
		return 0;
	}
#endif

#ifdef __ANDROID__
	debug_log(DLOG_GAME,
	          "restore sub enter: game=d2 file='%s' secret=%d callsign='%s' mode=%d",
	          filename ? filename : "", secret_restore, Players[Player_num].callsign,
	          Game_mode);
#endif
	#ifndef NDEBUG
	if (GameArg.SysUsePlayersDir && strncmp(filename, "Players/", 8))
		Int3();
	#endif

#ifdef __ANDROID__
	debug_log(DLOG_GAME, "restore sub before open: game=d2 file='%s'", filename);
#endif
	fp = PHYSFSX_openReadBuffered(filename);
	if ( !fp ) {
		con_printf(CON_URGENT, "restore: could not open '%s'\n", filename);
#ifdef __ANDROID__
		debug_log(DLOG_GAME, "restore open failed: game=d2 file='%s' current_callsign='%s' game_mode=%d",
			filename, Players[Player_num].callsign, Game_mode);
#endif
		return 0;
	}
#ifdef __ANDROID__
	debug_log(DLOG_GAME, "restore open: game=d2 file='%s' current_callsign='%s' player_num=%d game_mode=%d secret_restore=%d",
		filename, Players[Player_num].callsign, Player_num, Game_mode, secret_restore);
#endif

//Read id
	#ifdef __ANDROID__
	/* android port: preflight before replacing live state */
	if (!state_android_preflight_coop_restore(fp, filename)) {
		PHYSFS_close(fp);
		return 0;
	}
	#endif
	PHYSFS_read(fp, id, sizeof(char) * 4, 1);
	if ( memcmp( id, dgss_id, 4 )) {
		con_printf(CON_URGENT, "restore: bad save id in '%s'\n", filename);
#ifdef __ANDROID__
		debug_log(DLOG_GAME, "restore bad id: game=d2 file='%s' id='%c%c%c%c'",
			filename, id[0], id[1], id[2], id[3]);
#endif
		PHYSFS_close(fp);
		return 0;
	}

//Read version
	//Check for swapped file here, as dgss_id is written as a string (i.e. endian independent)
	PHYSFS_read(fp, &version, sizeof(int), 1);
	if (version & 0xffff0000)
	{
		swap = 1;
		version = SWAPINT(version);
	}
#ifdef __ANDROID__
	debug_log(DLOG_GAME, "restore version: game=d2 file='%s' version=%d swap=%d compatible=%d runtime=%d",
		filename, version, swap, STATE_COMPATIBLE_VERSION, STATE_RUNTIME_VERSION);
#endif

	if (version < STATE_COMPATIBLE_VERSION) {
		con_printf(CON_URGENT, "restore: unsupported save version %d in '%s'\n", version, filename);
#ifdef __ANDROID__
		debug_log(DLOG_GAME, "restore unsupported version: game=d2 file='%s' version=%d compatible=%d",
			filename, version, STATE_COMPATIBLE_VERSION);
#endif
		PHYSFS_close(fp);
		return 0;
	}

// Read Coop state_game_id. Oh the redundancy... we have this one later on but Coop games want to read this before loading a state so for easy access we have this here
	if (Game_mode & GM_MULTI_COOP)
	{
		char saved_callsign[CALLSIGN_LEN+1];
		state_game_id = PHYSFSX_readSXE32(fp, swap);
		PHYSFS_read(fp, &saved_callsign, sizeof(char)*CALLSIGN_LEN+1, 1);
#ifdef __ANDROID__
		if (strcmp(saved_callsign, Players[Player_num].callsign) &&
		    strcmp(saved_callsign, COOP_AUTOSAVE_CALLSIGN) &&
		    state_android_coop_callsign_remap_allowed())
			COOPLOG("restore accepting authoritative coop callsign remap: game=d2 file='%s' saved='%s' current='%s'",
			        filename, saved_callsign, Players[Player_num].callsign);
		if (strcmp(saved_callsign, Players[Player_num].callsign) &&
		    strcmp(saved_callsign, COOP_AUTOSAVE_CALLSIGN) &&
		    !state_android_coop_callsign_remap_allowed())
#else
		if (strcmp(saved_callsign, Players[Player_num].callsign))
#endif
		{
			con_printf(CON_URGENT, "restore: coop callsign mismatch '%s' vs '%s'\n",
				saved_callsign, Players[Player_num].callsign);
#ifdef __ANDROID__
			COOPLOG("restore coop callsign mismatch: game=d2 file='%s' saved='%s' current='%s'",
				filename, saved_callsign, Players[Player_num].callsign);
#endif
			PHYSFS_close(fp);
			return 0;
		}
	}

// Read description
	PHYSFS_read(fp, desc, sizeof(char) * DESC_LENGTH, 1);
	desc[DESC_LENGTH] = '\0';

// Skip the current screen shot...
	state_skip_thumbnail(fp, version);

// Read the Between levels flag...
	i = PHYSFSX_readSXE32(fp, swap);
	i = 0;

// Read the mission info...
	PHYSFS_read(fp, mission, sizeof(char) * 9, 1);

	if (mission[8] == 1) { // rebirth savegame_mission_name_abi::pathname
		char *p;
		PHYSFS_read(fp, mission, 128, 1);
		if (mission[127]) {
			con_printf(CON_URGENT, "restore: invalid mission name in '%s'\n", filename);
#ifdef __ANDROID__
			debug_log(DLOG_GAME, "restore invalid mission name: game=d2 file='%s'", filename);
#endif
			PHYSFS_close(fp);
			return 0;
		}
		if ((p = strrchr(mission, '/')))
			memmove(mission, p + 1, strlen(p + 1) + 1);
	}

	if (version >= SAVE_EPOCH_D2_VERSION && !save_epoch_preflight(fp, swap)) {
		PHYSFS_close(fp);
		return 0;
	}

#ifdef __ANDROID__
	if (!state_android_load_saved_mission(fp, mission)) {
#else
	if (!load_mission_by_name( mission ))   {
#endif
		con_printf(CON_URGENT, "restore: unable to load mission '%s' from '%s'\n", mission, filename);
#ifdef __ANDROID__
		debug_log(DLOG_GAME, "restore unable to load mission: game=d2 file='%s' mission='%s'",
			filename, mission);
		state_android_prepare_modal_error_background("restore missing mission");
#endif
		nm_messagebox( NULL, 1, "Ok", "Error!\nUnable to load mission\n'%s'\n", mission );
		PHYSFS_close(fp);
		return 0;
	}

	if (!d1_in_d2_saved_format_supported(version)) {
		PHYSFS_close(fp);
		/* Mission selection may have changed mounts; leave any existing game */
		if (Game_wind && !window_is_visible(Game_wind)) window_set_visible(Game_wind, 1);
		restore_requires_menu = Game_wind != NULL;
		return 0;
	}

//Read level info
	current_level = PHYSFSX_readSXE32(fp, swap);
	PHYSFS_seek(fp, PHYSFS_tell(fp) + sizeof(PHYSFS_sint32)); // skip Next_level_num
#ifdef __ANDROID__
	if (!mod_save_prepare(fp, current_level, version, swap)) {
		*world_changed = Game_wind != NULL;
		PHYSFS_close(fp);
		return 0;
	}
	if (!secret_restore) {
		char companion[PATH_MAX];
		int slot = state_android_slot_from_direct_restore_path(filename);
		if (slot >= 0 && state_android_build_secret_filename(companion, sizeof(companion), slot) &&
		    !mod_save_check_companion(companion)) {
			*world_changed = Game_wind != NULL;
			PHYSFS_close(fp);
			return 0;
		}
	}
#endif
#ifdef __ANDROID__
	if (Game_mode & GM_MULTI_COOP)
		COOPLOG("restore saved level: game=d2 file='%s' saved_level=%d current_before=%d net_before=%d secret=%d state_game_id=%u mission='%s'",
		        filename, current_level, Current_level_num,
		        Netgame.levelnum, secret_restore, state_game_id, mission);
#endif

//Restore GameTime
	tmptime32 = PHYSFSX_readSXE32(fp, swap);
	if (version >= SAVE_EPOCH_D2_VERSION && !save_epoch_read(fp, swap, &saved_epoch)) {
		PHYSFS_close(fp);
		return 0;
	}
	#ifdef __ANDROID__
	if (android_rewind_restore_game_time64_active())
		GameTime64 = (fix64) android_rewind_restore_game_time64();
	else {
	#endif
		GameTime64 = (fix64)tmptime32;
		if (input_demo_replay_has_checkpoint())
			GameTime64 += input_demo_replay_checkpoint_start_gt();
		else if (version >= SAVE_EPOCH_D2_VERSION) {
			if (!secret_restore)
				GameTime64 = saved_epoch;
#ifdef DXX_XL_RUNTIME
			else if (!xl_secret_restore_clock(current_level, saved_epoch, &GameTime64)) {
				PHYSFS_close(fp);
				return 0;
			}
#endif
		}
	#ifdef __ANDROID__
	}
	#endif

#ifdef __ANDROID__
	*world_changed = 1;
	android_restore_phase("replacing world");
#endif
// Start new game....
	if (!(Game_mode & GM_MULTI_COOP))
	{
		Game_mode = GM_NORMAL;
#ifdef NETWORK
		change_playernum_to(0);
#endif
		N_players = 1;

		strcpy( org_callsign, Players[0].callsign );
		if (!secret_restore) {
			InitPlayerObject();				//make sure player's object set up
			init_player_stats_game(0);		//clear all stats
		}
	}
	else // in coop we want to stay the player we are already.
	{
		strcpy( org_callsign, Players[Player_num].callsign );
		if (!secret_restore
#ifdef __ANDROID__
		    && !coop_world_restore_active()
#endif
		)
			init_player_stats_game(Player_num);
	}

	if (Game_wind)
		window_set_visible(Game_wind, 0);
#if defined(__ANDROID__) && defined(INTROSPECT_ON)
	if (restore_test_fail_after_hide) {
		restore_test_fail_after_hide = 0;
		android_restore_phase("injected core restore failure after hiding window");
		PHYSFS_close(fp);
		return 0;
	}
#endif


//Read player info

	{
		player prepared_player;
		const fix64 prepared_epoch = GameTime64;
		if (!state_read_player(fp, swap, prepared_epoch, &prepared_player)) {
			PHYSFS_close(fp);
			return 0;
		}
#ifdef __ANDROID__
		restore_profile_before_level_us = android_profile_monotonic_us();
		if (Game_mode & GM_MULTI_COOP)
			COOPLOG("restore StartNewLevelSub begin: game=d2 saved_level=%d current_before=%d net_before=%d",
			        current_level, Current_level_num, Netgame.levelnum);
#endif
#ifdef DXX_XL_RUNTIME
		// Resource preparation runs before the retained player payload is installed
		const uint32_t previous_equipment_hint = xl_time_equipment_restore_hint(prepared_player.flags);
#endif
		StartNewLevelSub(current_level, 1, secret_restore);
		decode_context = state_live_decode_context();
#ifdef DXX_XL_RUNTIME
		xl_time_equipment_restore_hint(previous_equipment_hint);
#endif
		if (decode_context.epoch != prepared_epoch) {
			PHYSFS_close(fp);
			return 0;
		}
#ifdef __ANDROID__
		if (multi_save_transfer_sync_poll(0)) {
			android_restore_phase("co-op level synchronization interrupted");
			PHYSFS_close(fp);
			return 0;
		}
		if (Game_mode & GM_MULTI_COOP) {
			/* The destination mine can assign a different local ship object */
			COOPLOG("restore local ship index: source=%d destination=%d player=%d",
				coop_org_objnum, Players[Player_num].objnum, Player_num);
			coop_org_objnum = Players[Player_num].objnum;
		}
		restore_profile_after_level_us = android_profile_monotonic_us();
		if (Game_mode & GM_MULTI_COOP)
			COOPLOG("restore StartNewLevelSub done: game=d2 saved_level=%d current_after=%d net_after=%d player_num=%d",
			        current_level, Current_level_num, Netgame.levelnum,
			        Player_num);
#endif

		if (secret_restore) {
			const player dummy_player = prepared_player;
			if (secret_restore == 1) {		//	This means he didn't die, so he keeps what he got in the secret level.
				Players[Player_num].level = dummy_player.level;
				Players[Player_num].last_score = dummy_player.last_score;
				Players[Player_num].time_level = dummy_player.time_level;

				Players[Player_num].num_kills_level = dummy_player.num_kills_level;
				Players[Player_num].num_robots_level = dummy_player.num_robots_level;
				Players[Player_num].num_robots_total = dummy_player.num_robots_total;
				Players[Player_num].hostages_rescued_total = dummy_player.hostages_rescued_total;
				Players[Player_num].hostages_total = dummy_player.hostages_total;
				Players[Player_num].hostages_on_board = dummy_player.hostages_on_board;
				Players[Player_num].hostages_level = dummy_player.hostages_level;
				Players[Player_num].homing_object_dist = dummy_player.homing_object_dist;
				Players[Player_num].hours_level = dummy_player.hours_level;
				Players[Player_num].hours_total = dummy_player.hours_total;
				do_cloak_invul_secret_stuff(old_gametime);
			} else {
				Players[Player_num] = dummy_player;
			}
		} else {
			Players[Player_num] = prepared_player;
		}
	}
	strcpy( Players[Player_num].callsign, org_callsign );
	if (Game_mode & GM_MULTI_COOP)
		Players[Player_num].objnum = coop_org_objnum;

// Restore the weapon states
	PHYSFS_read(fp, &Players[Player_num].primary_weapon, sizeof(sbyte), 1);
	PHYSFS_read(fp, &Players[Player_num].secondary_weapon, sizeof(sbyte), 1);
	if (Players[Player_num].primary_weapon < 0 ||
	    Players[Player_num].primary_weapon >= MAX_PRIMARY_WEAPONS)
		Players[Player_num].primary_weapon = LASER_INDEX;
	if (Players[Player_num].secondary_weapon < 0 ||
	    Players[Player_num].secondary_weapon >= MAX_SECONDARY_WEAPONS)
		Players[Player_num].secondary_weapon = CONCUSSION_INDEX;

	select_weapon(Players[Player_num].primary_weapon, 0, 0, 0);
	select_weapon(Players[Player_num].secondary_weapon, 1, 0, 0);

// Restore the difficulty level
	Difficulty_level = PHYSFSX_readSXE32(fp, swap);
	if (version >= 28) {
		int difficulty_changed = PHYSFSX_readSXE32(fp, swap);
		int difficulty_min = PHYSFSX_readSXE32(fp, swap);
		int difficulty_max = PHYSFSX_readSXE32(fp, swap);
		difficulty_restore_history(difficulty_changed, difficulty_min, difficulty_max);
	} else {
		difficulty_restore_history(0, Difficulty_level, Difficulty_level);
	}

// Restore the cheats enabled flag
	game_disable_cheats(); // disable cheats first
	cheats.enabled = PHYSFSX_readSXE32(fp, swap);

	/* Definitions are now prepared, but no saved object references are installed */
	if (d1_in_d2_save_version_supported(version) && !d1_in_d2_read_saved_asset_identity(fp, swap)) {
		PHYSFS_close(fp);
		/* The fresh world must not run with partly restored player state */
		if (Game_wind && !window_is_visible(Game_wind)) window_set_visible(Game_wind, 1);
		restore_requires_menu = 1;
		return 0;
	}

	Do_appearance_effect = 0;			// Don't do this for middle o' game stuff.

	//Clear out all the objects from the lvl file
#ifdef DXX_XL_RUNTIME
	xl_static_robot_restore_prepare();
#endif
	for (segnum=0; segnum <= Highest_segment_index; segnum++)
		Segments[segnum].objects = -1;
	reset_objects(1);
	init_morphs();
	state_clear_stuck_object_state();
	state_clear_controlcen_runtime_state();
	state_clear_afterburner_runtime_state();

	//Read objects, and pop 'em into their respective segments.
	if (!state_runtime_read_s32(fp, swap, &i) || i < 1 || i > object_capacity()) {
		PHYSFS_close(fp);
		restore_requires_menu = Game_wind != NULL;
		return 0;
	}
	Highest_object_index = i-1;
	//object_read_n_swap(Objects, i, swap, fp);
	for (i=0; i<=Highest_object_index; i++ )
	{
		if (!state_read_object(fp, swap, version >= D1_AI_OBJECT_SAVE_VERSION, &decode_context, &Objects[i])) {
			PHYSFS_close(fp);
			return 0;
		}
		/* Multiplayer texture bindings belong to the old session. Zero is a native unbound value. */
		object *obj = &Objects[i];
		if ((obj->render_type == RT_POLYOBJ || obj->render_type == RT_MORPH ||
		     (obj->render_type == RT_NONE && obj->type == OBJ_GHOST)) &&
		    obj->rtype.pobj_info.alt_textures != 0)
			obj->rtype.pobj_info.alt_textures = -1;
	}

#ifdef __ANDROID__
	if (Game_mode & GM_MULTI_COOP) {
		int restored_robot_owners = 0;
		int restored_thief_owners = 0;

		for (i = 0; i <= Highest_object_index; i++)
			if (Objects[i].type == OBJ_ROBOT &&
			    Objects[i].control_type == CT_AI &&
			    Objects[i].ctype.ai_info.REMOTE_OWNER != -1) {
				restored_robot_owners++;
				if (Objects[i].id < N_robot_types &&
				    Robot_info[Objects[i].id].thief)
					restored_thief_owners++;
			}
		COOPLOG("restore robot ownership payload: owned=%d thief_owned=%d expected=0",
		        restored_robot_owners, restored_thief_owners);
	}
#endif

	// Legacy Rebirth saves can omit signatures; modern saves preserve zero identities
	if (version < STATE_OBJECT_SIGNATURE_RUNTIME_VERSION && !Objects[0].signature && !Objects[1].signature)
		for (i=0; i<=Highest_object_index; i++)
			Objects[i].signature = i + 1;

	if (!state_restore_segment_object_links()) {
		input_demo_append_replay_probe_message("checkpoint_object_links", NULL,
			"restore=invalid fallback=relink_by_index");
		state_relink_objects_by_index();
	} else {
		input_demo_append_replay_probe_message("checkpoint_object_links", NULL,
			"restore=ok");
	}

	for (i=0; i<=Highest_object_index; i++ )	{
		obj = &Objects[i];

		//look for, and fix, D2 boss with bogus shields; native D1 preserves saved health
		if (obj->type == OBJ_ROBOT && Robot_info[obj->id].boss_flag &&
#ifdef DXX_XL_RUNTIME
		    !xl_level_extensions_active() &&
#endif
		    d1_in_d2_ai_actor_role(obj) == D1_AI_ENGINE_ACTOR) {
			fix save_shields = obj->shields;
			fix default_shields;

			copy_defaults_to_robot(obj);		//calculate starting shields
			default_shields = obj->shields;

			//if in valid range, use loaded shield value
			if (save_shields > 0 && save_shields <= obj->shields)
				obj->shields = save_shields;
			else
				obj->shields /= 2;  //give player a break
#ifdef __ANDROID__
			debug_log(DLOG_GAME,
			          "restore boss shields: obj=%d robot=%d saved=%d default=%d result=%d valid=%d difficulty=%d",
			          i, obj->id, save_shields, default_shields, obj->shields,
			          save_shields > 0 && save_shields <= default_shields,
			          Difficulty_level);
#endif
		}
	}
	special_reset_objects();

	//	1 = Didn't die on secret level.
	//	2 = Died on secret level.
	if (secret_restore && (Current_level_num >= 0)) {
		set_pos_from_return_segment();
		if (secret_restore == 2)
			init_player_stats_new_ship(Player_num);
	}

	//Restore wall info
	i = PHYSFSX_readSXE32(fp, swap);
	if (i < 0 || i > MAX_WALLS
#ifdef DXX_XL_RUNTIME
	    || (!xl_level_extensions_active() && i > DXX_CLASSIC_MAX_WALLS)
#endif
	) {
		Warning("Invalid saved wall count %d", i);
		PHYSFS_close(fp);
		return 0;
	}
	Num_walls = i;
	wall_read_n_swap(Walls, Num_walls, swap, fp);

	//Check for rebirth linked_wall value
	for (i=0;i<Num_walls;i++)
		if (Walls[i].linked_wall == 65535) // rebirth dcx::wallnum_t::None
			Walls[i].linked_wall = -1;

	//now that we have the walls, check if any sounds are linked to
	//walls that are now open
	for (i=0;i<Num_walls;i++) {
		if (Walls[i].type == WALL_OPEN)
			digi_kill_sound_linked_to_segment(Walls[i].segnum,Walls[i].sidenum,-1);	//-1 means kill any sound
	}

	//Restore exploding wall info
	if (version >= 10) {
		i = PHYSFSX_readSXE32(fp, swap);
		expl_wall_read_n_swap(expl_wall_list, i, swap, fp);
	}

	//Restore door info
	{
		active_door saved_doors[MAX_DOORS];
		int count;
		if (!state_runtime_read_s32(fp, swap, &count) || count < 0 || count > MAX_DOORS ||
		    PHYSFS_read(fp, saved_doors, sizeof(active_door), count) != count) {
			PHYSFS_close(fp);
			restore_requires_menu = Game_wind != NULL;
			return 0;
		}
		for (j = 0; j < count; ++j) active_door_swap(&saved_doors[j], swap);
#ifdef DXX_XL_RUNTIME
		if (!xl_door_state_valid(saved_doors, count)) {
			PHYSFS_close(fp);
			restore_requires_menu = Game_wind != NULL;
			return 0;
		}
#endif
		memset(ActiveDoors, 0, sizeof(ActiveDoors));
		memcpy(ActiveDoors, saved_doors, count * sizeof(active_door));
		Num_open_doors = count;
	}

	if (version >= 14) {		//Restore cloaking wall info
		cloaking_wall saved_cloaks[MAX_CLOAKING_WALL_STORAGE];
		int cloak_limit = MAX_CLOAKING_WALLS;
#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active()) cloak_limit = DXX_XL_MAX_CLOAKING_WALLS;
#endif
		i = PHYSFSX_readSXE32(fp, swap);
		if (i < 0 || i > cloak_limit || PHYSFS_read(fp, saved_cloaks, sizeof(cloaking_wall), i) != i) {
			Warning("Invalid saved cloak table");
			PHYSFS_close(fp);
			return 0;
		}
		for (j = 0; j < i; ++j) cloaking_wall_swap(&saved_cloaks[j], swap);
#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active() && !xl_cloak_saved_valid(saved_cloaks, i)) {
			Warning("Invalid saved XL cloak state");
			PHYSFS_close(fp);
			return 0;
		}
#endif
		memcpy(CloakingWalls, saved_cloaks, i * sizeof(cloaking_wall));
		Num_cloaking_walls = i;
	}

	//Restore trigger info
	{
		trigger saved_triggers[MAX_TRIGGERS];
		int trigger_limit = DXX_CLASSIC_MAX_TRIGGERS;
#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active()) trigger_limit = DXX_XL_MAX_TRIGGERS;
#endif
		i = PHYSFSX_readSXE32(fp, swap);
		if (i < 0 || i > trigger_limit ||
#ifdef DXX_XL_RUNTIME
			(xl_level_extensions_active() && i != Num_triggers) ||
#endif
			!trigger_read_n_swap(saved_triggers, i, swap, fp)) {
			Warning("Invalid saved trigger table");
			PHYSFS_close(fp);
			return 0;
		}
		memcpy(Triggers, saved_triggers, i * sizeof(trigger));
		Num_triggers = i;
	}

	//Restore tmap info (to temp values so we can use compiled-in tmap info to compute static_light
	for (i=0; i<=Highest_segment_index; i++ )	{
		for (j=0; j<6; j++ )	{
			Segments[i].sides[j].wall_num = PHYSFSX_readSXE16(fp, swap);
			TempTmapNum[i][j] = PHYSFSX_readSXE16(fp, swap);
			TempTmapNum2[i][j] = PHYSFSX_readSXE16(fp, swap);
		}
	}

	//Restore the fuelcen info
	Control_center_destroyed = PHYSFSX_readSXE32(fp, swap);
	reactor_countdown_reset_pause();
	Countdown_timer = PHYSFSX_readSXE32(fp, swap);
	Countdown_seconds_left = f2i(Countdown_timer + F1_0*7/8);
	{
		matcen_info saved_centers[MAX_ROBOT_CENTERS];
		int center_limit = DXX_CLASSIC_MAX_ROBOT_CENTERS;
#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active()) center_limit = DXX_XL_MAX_ROBOT_CENTERS;
#endif
		i = PHYSFSX_readSXE32(fp, swap);
		if (i < 0 || i > center_limit ||
#ifdef DXX_XL_RUNTIME
			(xl_level_extensions_active() && i != Num_robot_centers) ||
#endif
			!matcen_info_read_n_swap(saved_centers, i, swap, fp)) {
			Warning("Invalid saved robot center table");
			PHYSFS_close(fp);
			return 0;
		}
		memcpy(RobotCenters, saved_centers, i * sizeof(matcen_info));
		Num_robot_centers = i;
	}
	if (!control_center_triggers_read_n_swap(&ControlCenterTriggers, 1, swap, fp)) {
		PHYSFS_close(fp);
		return 0;
	}
	i = PHYSFSX_readSXE32(fp, swap);
	if (i < 0 || i > MAX_NUM_FUELCENS ||
#ifdef DXX_XL_RUNTIME
		(xl_level_extensions_active() ? i != Num_fuelcenters : i > DXX_CLASSIC_MAX_STATIONS) ||
#endif
		!fuelcen_read_n_swap(Station, i, swap, fp)) {
		Warning("Invalid saved station table");
		PHYSFS_close(fp);
		return 0;
	}
	Num_fuelcenters = i;

	// Restore the control cen info
	Control_center_been_hit = PHYSFSX_readSXE32(fp, swap);
	Control_center_player_been_seen = PHYSFSX_readSXE32(fp, swap);
	Control_center_next_fire_time = PHYSFSX_readSXE32(fp, swap);
	Control_center_present = PHYSFSX_readSXE32(fp, swap);
	Dead_controlcen_object_num = PHYSFSX_readSXE32(fp, swap);
	if (Control_center_destroyed)
		Total_countdown_time = Countdown_timer/F0_5; // we do not need to know this, but it should not be 0 either...
		

	// Restore the AI state
	if (!ai_restore_state(fp, version, swap)) {
		PHYSFS_close(fp);
		return 0;
	}
	/* Core D2 records have no original D1 fields; only the extension restores them */
	d1_in_d2_ai_reset_saved_storage();
	difficulty_refresh_runtime_parameters();

	// Restore the automap visited info
	if ( Highest_segment_index+1 > MAX_SEGMENTS_ORIGINAL )
	{
		memset(&Automap_visited, 0, MAX_SEGMENTS);
		PHYSFS_read(fp, Automap_visited, sizeof(ubyte), Highest_segment_index + 1);
	}
	else
		PHYSFS_read(fp, Automap_visited, sizeof(ubyte), MAX_SEGMENTS_ORIGINAL);
	secret_area_restore_found_from_automap(Automap_visited, Highest_segment_index + 1);

	//	Restore hacked up weapon system stuff.
	Auto_fire_fusion_cannon_time = 0;
	Next_laser_fire_time = GameTime64;
	Next_missile_fire_time = GameTime64;
	Last_laser_fired_time = GameTime64;

	state_game_id = 0;

	if ( version >= 7 )	{
		state_game_id = PHYSFSX_readSXE32(fp, swap);
		cheats.rapidfire = PHYSFSX_readSXE32(fp, swap);
		PHYSFS_seek(fp, PHYSFS_tell(fp) + sizeof(PHYSFS_sint32)); // PHYSFSX_readSXE32(fp, swap); // was Lunacy
		PHYSFS_seek(fp, PHYSFS_tell(fp) + sizeof(PHYSFS_sint32)); // PHYSFSX_readSXE32(fp, swap); // was Lunacy, too... and one was Ugly robot stuff a long time ago...
	}

	if (version >= 17) {
		for (i = 0; i < NUM_MARKERS; i++)
			MarkerObject[i] = PHYSFSX_readSXE32(fp, swap);
		PHYSFS_seek(fp, PHYSFS_tell(fp) + (NUM_MARKERS)*(CALLSIGN_LEN+1)); // PHYSFS_read(fp, MarkerOwner, sizeof(MarkerOwner), 1); // skip obsolete MarkerOwner
		PHYSFS_read(fp, MarkerMessage, sizeof(MarkerMessage), 1);
	}
	else {
		int num;

		// skip dummy info

		num = PHYSFSX_readSXE32(fp, swap);           // was NumOfMarkers
		PHYSFS_seek(fp, PHYSFS_tell(fp) + sizeof(PHYSFS_sint32)); // PHYSFSX_readSXE32(fp, swap); // was CurMarker

		PHYSFS_seek(fp, PHYSFS_tell(fp) + num * (sizeof(vms_vector) + 40));

		for (num=0;num<NUM_MARKERS;num++)
			MarkerObject[num] = -1;
	}

	if (version>=11) {
		if (secret_restore != 1)
			Players[Player_num].afterburner_charge = PHYSFSX_readSXE32(fp, swap);
		else {
			PHYSFSX_readSXE32(fp, swap);
		}
		if (Players[Player_num].afterburner_charge < 0)
			Players[Player_num].afterburner_charge = 0;
		else if (Players[Player_num].afterburner_charge > F1_0)
			Players[Player_num].afterburner_charge = F1_0;
	}
	if (version>=12) {
		//read last was super information
		PHYSFS_read(fp, &Primary_last_was_super, sizeof(Primary_last_was_super), 1);
		PHYSFS_read(fp, &Secondary_last_was_super, sizeof(Secondary_last_was_super), 1);
	}

	if (version >= 12) {
		Flash_effect = PHYSFSX_readSXE32(fp, swap);
		tmptime32 = PHYSFSX_readSXE32(fp, swap);
		Time_flash_last_played = (fix64)tmptime32;
		if (version >= SAVE_EPOCH_D2_VERSION)
			Time_flash_last_played += GameTime64;
		PaletteRedAdd = PHYSFSX_readSXE32(fp, swap);
		PaletteGreenAdd = PHYSFSX_readSXE32(fp, swap);
		PaletteBlueAdd = PHYSFSX_readSXE32(fp, swap);
	} else {
		Flash_effect = 0;
		Time_flash_last_played = 0;
		PaletteRedAdd = 0;
		PaletteGreenAdd = 0;
		PaletteBlueAdd = 0;
	}

	//	Load Light_subtracted
	if (version >= 16) {
		if ( Highest_segment_index+1 > MAX_SEGMENTS_ORIGINAL )
		{
			memset(&Light_subtracted, 0, sizeof(Light_subtracted[0])*MAX_SEGMENTS);
			PHYSFS_read(fp, Light_subtracted, sizeof(Light_subtracted[0]), Highest_segment_index + 1);
		}
		else
			PHYSFS_read(fp, Light_subtracted, sizeof(Light_subtracted[0]), MAX_SEGMENTS_ORIGINAL);
		apply_all_changed_light();
	} else {
		int	i;
		for (i=0; i<=Highest_segment_index; i++)
			Light_subtracted[i] = 0;
	}

	// static_light should now be computed - now actually set tmap info
	for (i=0; i<=Highest_segment_index; i++ )	{
		for (j=0; j<6; j++ )	{
			Segments[i].sides[j].tmap_num=TempTmapNum[i][j];
			Segments[i].sides[j].tmap_num2=TempTmapNum2[i][j];
		}
	}

	{
		/* Secret returns override this flag but must still consume its disk word */
		int saved_first_secret_visit = version >= 20 ? PHYSFSX_readSXE32(fp, swap) : 1;
		First_secret_visit = secret_restore ? 0 : saved_first_secret_visit;
	}

	if (version >= 22)
	{
		if (secret_restore != 1)
			Omega_charge = PHYSFSX_readSXE32(fp, swap);
		else
			PHYSFSX_readSXE32(fp, swap);
	}

	for (i = 0; i < MAX_PLAYERS; i++) {
		int parent = Players[i].objnum;
		guided_owners[i].player = (Game_mode & GM_MULTI_COOP) ? -1 : i;
		guided_owners[i].objnum = parent;
		guided_owners[i].signature = parent >= 0 && parent <= Highest_object_index ? Objects[parent].signature : -1;
	}

// Read Coop Info
	if (Game_mode & GM_MULTI_COOP)
	{
		player restore_players[MAX_PLAYERS];
		object restore_objects[MAX_PLAYERS];
		ubyte restore_object_valid[MAX_PLAYERS] = { 0 };
		int coop_got_nplayers = 0;

		for (i = 0; i < MAX_PLAYERS; i++) 
		{
			object *obj;

			// prepare arrays for mapping our players below
			coop_player_got[i] = 0;

			// read the stored players
			if (!state_read_player(fp, swap, decode_context.epoch, &restore_players[i])) {
				PHYSFS_close(fp);
				return 0;
			}
			
			// make all (previous) player objects to ghosts but store them first for later remapping
			obj = NULL;
			if (restore_players[i].objnum >= 0 &&
			    restore_players[i].objnum <= Highest_object_index)
				obj = &Objects[restore_players[i].objnum];
			if (restore_players[i].connected == CONNECT_PLAYING && obj && obj->type == OBJ_PLAYER)
			{
				guided_owners[i].objnum = restore_players[i].objnum;
				guided_owners[i].signature = obj->signature;
				memcpy(&restore_objects[i], obj, sizeof(object));
				restore_object_valid[i] = 1;
				obj->type = OBJ_GHOST;
				multi_reset_player_object(obj);
			}
		}
		#ifdef __ANDROID__
		for (i = 0; i < N_players; i++)
		{
			COOPLOG("restore_players[%d]: callsign='%s' connected=%d objnum=%d",
				i, restore_players[i].callsign, restore_players[i].connected,
				restore_players[i].objnum);
			COOPLOG("current_players[%d]: callsign='%s' connected=%d objnum=%d",
				i, Players[i].callsign, Players[i].connected,
				Players[i].objnum);
		}
		#endif
#ifdef __ANDROID__
		coop_got_nplayers = coop_remap_restored_players(fp, restore_players,
			restore_objects, restore_object_valid, coop_player_got,
			coop_live_players, coop_live_time);
		{
			coop_save_metadata meta;
			if (state_android_read_coop_metadata_trailer(fp, &meta))
				for (i = 0; i < MAX_PLAYERS; i++) {
					int index, saved;
					if (!coop_player_got[i]) continue;
					index = coop_find_player_in_metadata(Players[i].callsign, Netgame.players[i].client_id, &meta);
					if (index < 0 || index >= meta.num_active_players) continue;
					saved = meta.active_players[index].original_slot;
					if (saved >= 0 && saved < MAX_PLAYERS) guided_owners[saved].player = i;
				}
		}
#else
		for (i = 0; i < MAX_PLAYERS; i++) // copy restored players to the current slots
		{
			for (j = 0; j < MAX_PLAYERS; j++)
			{
				// map stored players to current players depending on their unique (which we made sure) callsign
				if (Players[i].connected == CONNECT_PLAYING && Players[i].objnum >= 0 && Players[i].objnum <= Highest_object_index && restore_players[j].connected == CONNECT_PLAYING && restore_object_valid[j] && !strcmp(Players[i].callsign, restore_players[j].callsign))
				{
					object *obj;
					int sav_objnum = Players[i].objnum;
					
					memcpy(&Players[i], &restore_players[j], sizeof(player));
					Players[i].objnum = sav_objnum;
					
					guided_owners[j].player = i;
					coop_player_got[i] = 1;
					coop_got_nplayers++;

					obj = &Objects[Players[i].objnum];
					obj->id = i;
					obj->control_type = restore_objects[j].control_type;
					obj->movement_type = restore_objects[j].movement_type;
					obj->render_type = restore_objects[j].render_type;
					obj->flags = restore_objects[j].flags;
					obj->pos = restore_objects[j].pos;
					obj->orient = restore_objects[j].orient;
					obj->size = restore_objects[j].size;
					obj->shields = restore_objects[j].shields;
					obj->lifeleft = restore_objects[j].lifeleft;
					obj->mtype.phys_info = restore_objects[j].mtype.phys_info;
					obj->rtype.pobj_info = restore_objects[j].rtype.pobj_info;
					obj->type = OBJ_PLAYER;
					multi_reset_player_object(obj);
					update_object_seg(obj);
				}
			}
		}
#endif
		PHYSFS_read(fp, &Netgame.mission_title, sizeof(char), MISSION_NAME_LEN+1);
		PHYSFS_read(fp, &Netgame.mission_name, sizeof(char), 9);
		Netgame.levelnum = PHYSFSX_readSXE32(fp, swap);
		PHYSFS_read(fp, &Netgame.difficulty, sizeof(ubyte), 1);
		PHYSFS_read(fp, &Netgame.game_status, sizeof(ubyte), 1);
		PHYSFS_read(fp, &Netgame.numplayers, sizeof(ubyte), 1);
		PHYSFS_read(fp, &Netgame.max_numplayers, sizeof(ubyte), 1);
		PHYSFS_read(fp, &Netgame.numconnected, sizeof(ubyte), 1);
		Netgame.level_time = PHYSFSX_readSXE32(fp, swap);
#ifdef __ANDROID__
		if (Game_mode & GM_MULTI_COOP)
			COOPLOG("restore netgame read: game=d2 file='%s' saved_net_level=%d current_level=%d diff=%d status=%d num=%d max=%d connected=%d mission='%s'",
			        filename, Netgame.levelnum, Current_level_num,
			        Netgame.difficulty, Netgame.game_status,
			        Netgame.numplayers, Netgame.max_numplayers,
			        Netgame.numconnected, Netgame.mission_name);
		/* Player count may differ from saved state (new joiners or
		 * disconnected players). Re-derive from live session so the
		 * networking layer stays consistent. */
		coop_normalize_restored_netgame_players("d2");
#endif
		for (i = 0; i < MAX_PLAYERS; i++)
		{
			Netgame.killed[i] = Players[i].net_killed_total;
			Netgame.player_score[i] = Players[i].score;
			Netgame.player_flags[i] = Players[i].flags;
		}
#ifdef __ANDROID__
		/* Don't disconnect players that weren't in the save -- they
		 * are new joiners who should keep their current state */
		(void)0;
#else
		for (i = 0; i < MAX_PLAYERS; i++) // Disconnect connected players not available in this Savegame
			if (!coop_player_got[i] && Players[i].connected == CONNECT_PLAYING)
				multi_disconnect_player(i);
#endif
		Viewer = ConsoleObject = &Objects[Players[Player_num].objnum]; // make sure Viewer and ConsoleObject are set up (which we skipped by not using InitPlayerObject but we need since objects changed while loading)
		special_reset_objects(); // since we juggeled around with objects to remap coop players rebuild the index of free objects
#ifdef __ANDROID__
		/* android port: coop restore -- if matching failed the console
		 * object is still OBJ_GHOST from Phase 1.  multi_reset_player_object
		 * also clears PF_TURNROLL|PF_LEVELLING|PF_WIGGLE and doesn't set
		 * CT_FLYING.  Fix all of it so controls work. */
		{
			extern int Player_is_dead;
			Player_is_dead = 0;
		}
		ConsoleObject->type = OBJ_PLAYER;
		fly_init(ConsoleObject);
		ConsoleObject->mtype.phys_info.flags |= PF_TURNROLL | PF_LEVELLING | PF_WIGGLE | PF_USES_THRUST;
		HUD_init_message_literal(HM_DEFAULT, "Coop restore: controls reinit");
		COOPLOG("fly_init applied: type=%d ct=%d mt=%d pf=0x%x obj_flags=0x%x dead=%d",
			ConsoleObject->type, ConsoleObject->control_type, ConsoleObject->movement_type,
			ConsoleObject->mtype.phys_info.flags, ConsoleObject->flags, Player_is_dead);
		coop_indicator_diag_trigger();
#endif
	}

#ifdef __ANDROID__
	state_android_restore_player_flight_state();
#endif

	/* Older saves have no pickup history; do not inherit it from another ship */
	if (version < STATE_AUTOSELECT_RUNTIME_VERSION && !secret_restore) {
		PrimaryWeaponPickedUp = 0;
		SecondaryWeaponPickedUp = 0;
		reset_auto_select();
	}

	if (version >= STATE_RUNTIME_VERSION) {
		morph_slot_layout layout = { 0 };
		PHYSFS_sint64 runtime_end;
		if (!state_validate_runtime_state(fp, swap, version, saved_epoch, &layout, &runtime_end)) {
			PHYSFS_close(fp);
			return 0;
		}
#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active() && !xl_prepare_saved_trigger_input(fp, runtime_end, &layout, &incoming_xl)) {
			PHYSFS_close(fp);
			return 0;
		}
#endif
		state_read_runtime_state(fp, swap, secret_restore, version, &saved_guidebot_mode, guided_owners, saved_epoch, &layout);
	} else if (!secret_restore)
		guidebot_routing_restore_mode(guidebot_routing_default());
	if (version < WIGGLE_PHASE_D2_SAVE_VERSION || secret_restore)
		controls_reset_wiggle_phase();
	if (version < CADENCE_D2_SAVE_VERSION && !secret_restore)
		cadence_runtime_reset();
	state_log_checkpoint_ai_restore_state();
#ifdef DXX_XL_RUNTIME
	if (!xl_apply_saved_trigger_input(fp, incoming_xl)) {
		PHYSFS_close(fp);
		return 0;
	}
	const uint32_t restored_xl_cached_clock = xl_level_extensions_active() ? xl_input_demo_cached_clock() : 0;
#endif

#ifdef __ANDROID__
	debug_log(DLOG_GAME,
		"restore save complete: game=d2 file='%s' current_level=%d callsign='%s' highest_object=%d game_mode=%d secret_restore=%d",
		filename, Current_level_num, Players[Player_num].callsign,
		Highest_object_index, Game_mode, secret_restore);
	{
		if (!mod_save_adapt_world()) { PHYSFS_close(fp); return 0; }
		mod_save_skip_trailer(fp);
		PHYSFS_sint64 pos_after_base = PHYSFS_tell(fp);
		PHYSFS_sint64 file_len = PHYSFS_fileLength(fp);
		android_save_meta_disk android_meta;
		int have_android_meta = state_android_read_android_metadata_trailer(fp, &android_meta);
		coop_save_metadata coop_meta;
		int have_coop_meta = state_android_read_coop_metadata_trailer(fp, &coop_meta);
		state_android_restore_matcen_mode_from_meta(have_android_meta ? &android_meta : NULL);
		if (have_android_meta) {
			state_android_restore_music_source_from_meta(&android_meta);
			escort_restore_route_target_mode(android_meta.guidebot_route_target_mode);
		}
		if (have_coop_meta) {
			coop_restore_reactor_metadata(&coop_meta);
			COOPLOG("coop_save: restored metadata (%d active, %d absent)",
				coop_meta.num_active_players, coop_meta.num_absent_players);
			if (!coop_world_restore_active()) {
			Netgame.DuplicateEnergyShields =
				coop_meta.duplicate_energy_shields;
			Netgame.CoopBriefings = coop_meta.coop_briefings;
			Netgame.AllowSecretWarps = coop_meta.allow_secret_warps;
			}
            android_restore_phase("applying optional gear");
            coop_powerup_duplication_apply_pending();
            if (coop_world_restore_active()) {
                if (coop_powerup_duplication_restore_result().discarded ||
                    !coop_recovery_apply_world_pending()) {
                    PHYSFS_close(fp);
                    return 0;
                }
            } else {
                coop_recovery_apply_pending();
                coop_campaign_apply_pending();
            }
            coop_gear_restore_result pickups = coop_powerup_duplication_restore_result();
            coop_gear_restore_result recovery = coop_recovery_restore_result();
            android_restore_gear_summary((unsigned) pickups.accepted, (unsigned) pickups.discarded,
                                         (unsigned) recovery.accepted, (unsigned) recovery.discarded);
            if (!coop_source_restore_validate_gear()) {
                PHYSFS_close(fp);
                return 0;
            }
			/* Restore inventory revisions with the saved player slot mapping */
            for (int rp = 0; !coop_world_restore_active() && rp < MAX_PLAYERS; rp++) {
                int saved = coop_find_player_in_metadata(Players[rp].callsign,
                    Netgame.players[rp].client_id, &coop_meta);
                if (saved >= 0 && saved < 8) {
                    coop_player_record record = coop_meta.active_players[saved];
                    /* Restored ships are alive; do not resurrect inventory already in spew */
                    coop_recovery_alive(rp);
                    if (record.shields <= 0) {
                        record.shields = i2f(100);
                        record.energy = i2f(100);
                    }
                    coop_apply_record_to_player(rp, &record, 1);
                    int old_slot = coop_meta.active_players[saved].original_slot;
                    if (old_slot < MAX_PLAYERS) {
                        coop_recovery_set_restore_serial(rp, coop_meta.recovery_restore_serials[old_slot]);
                        coop_recovery_set_life(rp, coop_meta.recovery_lives[old_slot]);
                    }
                }
            }
            /* Repopulate the absent player list so returning players get inventory back */
			if ((Game_mode & GM_MULTI_COOP) && !coop_world_restore_active())
				coop_load_absent_from_metadata(&coop_meta);
			coop_restore_player_spew_lifetimes();
			/* Restore guidebot ownership state (v2+) */
			if (coop_meta.version >= 2 && (Game_mode & GM_MULTI_COOP)) {
				Buddy_allowed_to_talk = coop_meta.buddy_allowed_to_talk;
				Escort_owner_player = state_android_remap_escort_owner(&coop_meta);
				if (Escort_owner_player < 0 && Buddy_allowed_to_talk)
					Escort_owner_player = state_android_first_eligible_escort_owner();
				if (Escort_owner_player >= 0 && Escort_owner_player < MAX_PLAYERS) {
					if (Escort_owner_player == Player_num)
						HUD_init_message_literal(HM_DEFAULT, "Guide-Bot: you have control");
					else
						HUD_init_message(HM_DEFAULT, "Guide-Bot: %s has control", Players[Escort_owner_player].callsign);
				}
			}
			} else if (Game_mode & GM_MULTI_COOP) {
				con_printf(CON_URGENT,
					"coop_save: unsupported or missing coop metadata\n");
				PHYSFS_close(fp);
				return 0;
			} else if (!(have_android_meta &&
				file_len - pos_after_base == (PHYSFS_sint64)sizeof(android_meta)) &&
				pos_after_base != file_len)
			con_printf(CON_URGENT, "savegame not completely read, might be corrupt! (cur %d, size %d)",
				(int)pos_after_base, (int)file_len);
	}
#else
	if (PHYSFS_tell(fp) != PHYSFS_fileLength(fp))
		con_printf(CON_URGENT, "savegame not completely read, might be corrupt! (cur %d, size %d)",
			(int)PHYSFS_tell(fp), (int)PHYSFS_fileLength(fp));
#endif

	PHYSFS_close(fp);
	#ifdef __ANDROID__
	restore_profile_after_state_us = android_profile_monotonic_us();
	#endif
	#ifdef __ANDROID__
	{
		int64_t collision_delay_last_play_time = 0;
		if (android_rewind_get_restore_collision_delay_last_play_time(&collision_delay_last_play_time))
			collide_set_collision_delay_last_play_time((fix64)collision_delay_last_play_time);
	}
	#endif
	escort_rebuild_runtime_state_after_restore(version >= GUIDEBOT_RUNTIME_SAVE_VERSION && !secret_restore);
	/* Replay metadata or a synchronized co-op policy can override the saved mode */
	if (!secret_restore && saved_guidebot_mode >= 0 && saved_guidebot_mode != guidebot_routing_mode())
		escort_reset_routing();
	/* A single-player save resumes with the current routing preference
	 * Apply it after rebuilding the companion so a change clears saved paths */
	if (!secret_restore && !(Game_mode & GM_MULTI) && !input_demo_replay_is_loaded())
		guidebot_routing_start_session();

	if (Game_wind && !window_is_visible(Game_wind)) {
		/* Activation restores the menu palette and clears its flash clock.
		 * Keep the newly loaded state across that presentation transition. */
		if (version >= SAVE_EPOCH_D2_VERSION && !secret_restore) {
			const int red = PaletteRedAdd, green = PaletteGreenAdd, blue = PaletteBlueAdd;
			const fix64 flash_time = Time_flash_last_played;
			window_set_visible(Game_wind, 1);
			PaletteRedAdd = red; PaletteGreenAdd = green; PaletteBlueAdd = blue;
			Time_flash_last_played = flash_time;
			gr_palette_step_up(red, green, blue);
		} else
			window_set_visible(Game_wind, 1);
	}
	reset_time();
	#ifdef DXX_XL_RUNTIME
	/* Exclude restore finalization from the saved gameplay clock's elapsed time */
	if (xl_level_extensions_active()) xl_input_demo_restore_cached_clock(restored_xl_cached_clock);
	#endif

	#ifdef __ANDROID__
	restore_profile.total_us = android_profile_monotonic_us() - restore_profile_start_us;
	restore_profile.pre_level_us = restore_profile_before_level_us - restore_profile_start_us;
	restore_profile.level_init_us = restore_profile_after_level_us - restore_profile_before_level_us;
	restore_profile.state_data_us = restore_profile_after_state_us - restore_profile_after_level_us;
	restore_profile.finalize_us = restore_profile.total_us - restore_profile.pre_level_us -
	                              restore_profile.level_init_us - restore_profile.state_data_us;
	android_profile_log_restore("d2", Current_level_num, filename, Game_mode,
	                            restore_profile_had_game_window, &restore_profile);
	#endif

	return 1;
}

int state_get_game_id(char *filename)
{
	int version;
	PHYSFS_file *fp;
	int swap = 0;	// if file is not endian native, have to swap all shorts and ints
	char id[5], saved_callsign[CALLSIGN_LEN+1];

	#ifndef NDEBUG
	if (GameArg.SysUsePlayersDir && strncmp(filename, "Players/", 8))
		Int3();
	#endif

	if (!(Game_mode & GM_MULTI_COOP))
		return 0;

	fp = PHYSFSX_openReadBuffered(filename);
	if ( !fp ) return 0;

//Read id
	PHYSFS_read(fp, id, sizeof(char) * 4, 1);
	if ( memcmp( id, dgss_id, 4 )) {
		PHYSFS_close(fp);
		return 0;
	}

//Read version
	//Check for swapped file here, as dgss_id is written as a string (i.e. endian independent)
	PHYSFS_read(fp, &version, sizeof(int), 1);
	if (version & 0xffff0000)
	{
		swap = 1;
		version = SWAPINT(version);
	}

	if (version < STATE_COMPATIBLE_VERSION) {
		PHYSFS_close(fp);
		return 0;
	}

// Read Coop state_game_id to validate the savegame we are about to load matches the others
	state_game_id = PHYSFSX_readSXE32(fp, swap);
	PHYSFS_read(fp, &saved_callsign, sizeof(char)*CALLSIGN_LEN+1, 1);
#ifdef __ANDROID__
	/* Autosaves use COOP_AUTOSAVE_CALLSIGN -- accept both it and the
	 * current player's callsign so autosaves survive session changes */
	if (strcmp(saved_callsign, Players[Player_num].callsign) &&
	    strcmp(saved_callsign, COOP_AUTOSAVE_CALLSIGN))
		return 0;
#else
	if (strcmp(saved_callsign, Players[Player_num].callsign)) // check the callsign of the palyer who saved this state. It MUST match. If we transferred this savegame from pilot A to pilot B, others won't be able to restore us. So bail out here if this is the case.
		return 0;
#endif

	return state_game_id;
}

#ifdef __ANDROID__
int state_get_save_file_callsign(char *filename, char *callsign, int callsign_size)
{
	PHYSFS_file *fp;
	char id[5];
	char mission[128];
	int version;
	int swap = 0;
	player_rw pl_rw;

	if (!filename || !callsign || callsign_size <= 0)
		return 0;
	callsign[0] = '\0';
	fp = PHYSFSX_openReadBuffered(filename);
	if (!fp)
		return 0;

	PHYSFS_read(fp, id, sizeof(char) * 4, 1);
	if (memcmp(id, dgss_id, 4)) {
		PHYSFS_close(fp);
		return 0;
	}
	PHYSFS_read(fp, &version, sizeof(int), 1);
	if (version & 0xffff0000) {
		swap = 1;
		version = SWAPINT(version);
	}
	/* The saved mission is not selected yet; either current D2-engine layout is readable */
	if (!android_save_version_supported(version, 0, 0) &&
	    !android_save_version_supported(version, 0, 1)) {
		PHYSFS_close(fp);
		return 0;
	}

	PHYSFS_seek(fp, PHYSFS_tell(fp) + DESC_LENGTH);
	state_skip_thumbnail(fp, version);
	PHYSFSX_readSXE32(fp, swap);
	PHYSFS_read(fp, mission, sizeof(char) * 9, 1);
	if (mission[8] == 1)
		PHYSFS_read(fp, mission, 128, 1);
	PHYSFSX_readSXE32(fp, swap);
	PHYSFSX_readSXE32(fp, swap);
	PHYSFSX_readSXE32(fp, swap);
	if (version >= SAVE_EPOCH_D2_VERSION) {
		fix64 saved_epoch;
		if (!save_epoch_read(fp, swap, &saved_epoch)) {
			PHYSFS_close(fp);
			return 0;
		}
	}
	memset(&pl_rw, 0, sizeof(pl_rw));
	if (PHYSFS_read(fp, &pl_rw, sizeof(pl_rw), 1) != 1) {
		PHYSFS_close(fp);
		return 0;
	}
	PHYSFS_close(fp);
	strncpy(callsign, pl_rw.callsign, callsign_size - 1);
	callsign[callsign_size - 1] = '\0';
	return callsign[0] != '\0';
}
#endif
