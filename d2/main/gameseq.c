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
 * Routines for EndGame, EndLevel, etc.
 *
 */


#ifdef __ANDROID__
#if defined(__ANDROID__) && !defined(NDEBUG)
#include "auto_net.h"
#endif

#include "android_sound_trace.h"
#include "android_loading_progress.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(_MSC_VER) && !defined(macintosh)
#include <unistd.h>
#endif
#include <time.h>
#include "inferno.h"
#include "input_demo_hooks.h"
#include "input_demo_recorder.h"
#include "input_demo_newdemo_shared.h"
#include "input_demo_replay.h"
#include "input_demo_start.h"
#include "game.h"
#include "player.h"
#include "key.h"
#include "object.h"
#include "physics.h"
#include "dxxerror.h"
#include "joy.h"
#include "iff.h"
#include "pcx.h"
#include "timer.h"
#include "render.h"
#include "laser.h"
#include "screens.h"
#include "textures.h"
#include "slew.h"
#include "gauges.h"
#include "texmap.h"
#include "3d.h"
#include "effects.h"
#include "menu.h"
#include "gameseg.h"
#include "wall.h"
#include "ai.h"
#include "fuelcen.h"
#include "switch.h"
#include "digi.h"
#include "gamesave.h"
#include "scores.h"
#include "boss_hud.h"
#include "coop_start_positions.h"
#include "secretarea.h"
#include "u_mem.h"
#include "palette.h"
#include "morph.h"
#include "lighting.h"
#include "newdemo.h"
#include "titles.h"
#include "collide.h"
#include "weapon.h"
#include "sounds.h"
#include "args.h"
#ifdef DXX_XL_RUNTIME
#include "preview.h"
#include "slow_motion_runtime.h"
#include "boss_spawn.h"
#include "camera_controller.h"
#include "mission_progress.h"
#include "linked_audio.h"
#include "gameplay_audio.h"
#include "spawn_points.h"
#include "resource_validation.h"
#endif
#include "gameseq.h"
#include "gamefont.h"
#include "newmenu.h"
#ifdef DXX_GUIDEBOT_ROUTE_DESKTOP
#include "route_confirmation_desktop.h"
#endif
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
#include "route_confirmation.h"
#endif
#include "endlevel.h"
#include "escort_owner_policy.h"
#ifdef NETWORK
#  include "multi.h"
#endif
#include "playsave.h"
#include "homing_compat.h"
#include "ctype.h"
#include "fireball.h"
#include "kconfig.h"
#include "config.h"
#include "robot.h"
#include "boss_health_shared.h"
#include "automap.h"
#include "cntrlcen.h"
#include "powerup.h"
#include "text.h"
#include "piggy.h"
#include "d1_in_d2/d1_in_d2.h"
#include "d1_in_d2/d1_in_d2_levels.h"
#include "texmerge.h"
#include "paging.h"
#include "mission.h"
#include "state.h"
#include "songs.h"
#include "matcen_mode.h"
#include "gamepal.h"
#include "movie.h"
#include "controls.h"
#include "credits.h"
#include "gamemine.h"
#ifdef ANDROID
#include "coop/coop_level_restart.h"
#include "coop/coop_briefing.h"
#include "net/net_udp_join_wait.h"
#include "coop/coop_endgame.h"
#include "coop/coop_powerup_duplication.h"
#include "coop/coop_recovery.h"
#include "coop/coop_travel.h"
#include "track_names.h"
#include "android_crash_handler.h"
#include "android_screen_advance.h"
#include "coop_save.h"
#include "coop_warp.h"
#include "android_log.h"
#include "android_profile.h"
#if defined(DXX_XL_RUNTIME) && defined(USE_SDLMIXER)
#include "android_ogg_prefetch.h"
#endif
#include "android_mod_assets.h"
#include "mod_save_compat.h"
#include "state_android_shared.h"
#include "android_route_metadata.h"
#include "merged_wall_debug.h"
#endif
#ifdef DXX_XL_CHECKPOINT_EXPORT
#include "mod_save_compat.h"
#endif
#ifdef EDITOR
#include "editor/editor.h"
#endif

#ifdef OGL
#include "ogl_init.h"
#endif

#include "strutil.h"
#include "rle.h"
#include "byteswap.h"
#include "segment.h"
#include "gameseg.h"
#include "multibot.h"
#include "multi.h"

#ifdef ANDROID
static unsigned int gameseq_mix_texture_debug(unsigned int hash, unsigned int value)
{
	hash ^= value;
	hash *= 16777619u;
	return hash;
}

static unsigned int gameseq_texture_table_signature(void)
{
	unsigned int hash = 2166136261u;

	for (int i = 0; i < NumTextures; i++) {
		unsigned int bitmap_index = Textures[i].index;
		hash = gameseq_mix_texture_debug(hash, (unsigned int)i);
		hash = gameseq_mix_texture_debug(hash, bitmap_index);
		if (bitmap_index < MAX_BITMAP_FILES) {
			hash = gameseq_mix_texture_debug(hash, (unsigned int)GameBitmaps[bitmap_index].bm_flags);
			hash = gameseq_mix_texture_debug(hash, (unsigned int)GameBitmaps[bitmap_index].bm_w);
			hash = gameseq_mix_texture_debug(hash, (unsigned int)GameBitmaps[bitmap_index].bm_h);
		}
	}

	return hash;
}

static unsigned int gameseq_segment_texture_signature(void)
{
	unsigned int hash = 2166136261u;

	for (int i = 0; i <= Highest_segment_index; i++) {
		for (int j = 0; j < 6; j++) {
			hash = gameseq_mix_texture_debug(hash, (unsigned int)i);
			hash = gameseq_mix_texture_debug(hash, (unsigned int)j);
			hash = gameseq_mix_texture_debug(hash, (unsigned int)(unsigned short)Segments[i].sides[j].tmap_num);
			hash = gameseq_mix_texture_debug(hash, (unsigned int)(unsigned short)Segments[i].sides[j].tmap_num2);
		}
	}

	return hash;
}

static void gameseq_log_multiplayer_texture_state(const char *phase, const char *level_name)
{
	if (!(Game_mode & GM_MULTI))
		return;

	debug_log_force(DLOG_TEXTURE,
	          "[leveltex] phase=%s level=%d file=%s mission=%s d1=%d game_mode=0x%x "
	          "net_mode=%u net_flags=0x%x monitors=0x%x palette=%s last_palette=%s last_pig_palette=%s "
	          "pig=%s textures=%d effects=%d highest_segment=%d texture_sig=%08x segment_sig=%08x",
	          phase,
	          Current_level_num,
	          level_name ? level_name : "",
	          Current_mission ? Current_mission_filename : "",
	          Current_mission ? EMULATING_D1 : 0,
	          Game_mode,
	          (unsigned int)Netgame.gamemode,
	          (unsigned int)Netgame.game_flags,
	          (unsigned int)Netgame.monitor_vector,
	          Current_level_palette,
	          last_palette_loaded,
	          last_palette_loaded_pig,
	          piggy_current_pigfile(),
	          NumTextures,
	          Num_effects,
	          Highest_segment_index,
	          gameseq_texture_table_signature(),
	          gameseq_segment_texture_signature());
}
#endif

void StartNewLevelSecret(int level_num, int page_in_textures);
void InitPlayerPosition(int random_flag);
void DoEndGame(void);
void AdvanceLevel(int secret_flag);
void StartLevel(int random);
void filter_objects_from_level();

//Current_level_num starts at 1 for the first level
//-1,-2,-3 are secret levels
//0 means not a real level loaded
int	Current_level_num=0,Next_level_num;
char	Current_level_name[LEVEL_NAME_LEN];

// Global variables describing the player
int	N_players=1;	// Number of players ( >1 means a net game, eh?)
int 	Player_num=0;	// The player number who is on the console.
player	Players[MAX_PLAYERS+4];	// Misc player info
obj_position	Player_init[MAX_PLAYERS];

// Global variables telling what sort of game we have
int NumNetPlayerPositions = -1;

extern fix ThisLevelTime;

// Extern from game.c to fix a bug in the cockpit!

extern int Last_level_path_created;

//	HUD_clear_messages external, declared in gauges.h
#ifndef _GAUGES_H
extern void HUD_clear_messages(); // From hud.c
#endif

//	Extra prototypes declared for the sake of LINT
void init_player_stats_new_ship(ubyte pnum);
void copy_defaults_to_robot_all(void);

int	Do_appearance_effect=0;

extern int Rear_view;

int	First_secret_visit = 1;

extern int descent_critical_error;

//--------------------------------------------------------------------
void verify_console_object()
{
	Assert( Player_num > -1 );
	Assert( Players[Player_num].objnum > -1 );
	ConsoleObject = &Objects[Players[Player_num].objnum];
	Assert( ConsoleObject->type==OBJ_PLAYER || (is_observer() && Player_num == OBSERVER_PLAYER_ID) );
	Assert( ConsoleObject->id==Player_num );
}

int count_number_of_robots()
{
	int robot_count;
	int i;

	robot_count = 0;
	for (i=0;i<=Highest_object_index;i++) {
		if (Objects[i].type == OBJ_ROBOT)
			robot_count++;
	}

	return robot_count;
}


int count_number_of_hostages()
{
	int count;
	int i;

	count = 0;
	for (i=0;i<=Highest_object_index;i++) {
		if (Objects[i].type == OBJ_HOSTAGE)
			count++;
	}

	return count;
}

#ifdef DXX_XL_RUNTIME
/* Singleplayer-only overflow; never changes network player arrays or packets */
static int xl_unused_starts[XL_SINGLEPLAYER_START_LIMIT - MAX_PLAYERS];
static int xl_unused_start_count;
#endif

void
gameseq_init_network_players()
{
	int i,k,j, real_start_count, generated_starts = 0, fallback_starts = 0;

	// Initialize network player start locations and object numbers

	ConsoleObject = &Objects[0];
#ifdef DXX_XL_RUNTIME
	xl_unused_start_count = 0;
#endif
	k = 0;
	j = 0;
	for (i=0;i<=Highest_object_index;i++) {

		if (( Objects[i].type==OBJ_PLAYER )	|| (Objects[i].type == OBJ_GHOST) || (Objects[i].type == OBJ_COOP))
		{
			if ( (!(Game_mode & GM_MULTI_COOP) && ((Objects[i].type == OBJ_PLAYER)||(Objects[i].type==OBJ_GHOST))) ||
	           ((Game_mode & GM_MULTI_COOP) && ((j == 0) || ( Objects[i].type==OBJ_COOP ))) )
			{
#ifdef DXX_XL_RUNTIME
				if (xl_level_extensions_active() && !(Game_mode & GM_MULTI) && k >= MAX_PLAYERS) {
					if (xl_unused_start_count >= XL_SINGLEPLAYER_START_LIMIT - MAX_PLAYERS)
						Error("XL player starts exceed qualified runtime capacity");
					Objects[i].type = OBJ_PLAYER;
					Objects[i].id = MAX_PLAYERS + xl_unused_start_count;
					xl_unused_starts[xl_unused_start_count++] = i;
					j++;
					continue;
				}
#endif
				Objects[i].type=OBJ_PLAYER;
				Player_init[k].pos = Objects[i].pos;
				Player_init[k].orient = Objects[i].orient;
				Player_init[k].segnum = Objects[i].segnum;
				Players[k].objnum = i;
				Objects[i].id = k;
				k++;
			}
			else
				obj_delete(i);
			j++;
		}

		if ((Objects[i].type==OBJ_ROBOT) && (Robot_info[Objects[i].id].companion) && (Game_mode & GM_MULTI) && !(Game_mode & GM_MULTI_COOP))
			obj_delete(i);		//kill the buddy in non-coop netgames

	}
	NumNetPlayerPositions = k;
	real_start_count = k;

	if (Game_mode & GM_MULTI) {
		// Ensure we have 8 starting locations, even if there aren't 8 in the file.  This makes observer mode work in all levels.
		for (; k < MAX_PLAYERS && real_start_count > 0; k++) {
			int source = k % real_start_count;

			if (Game_mode & GM_MULTI_COOP) {
				if (!coop_find_fanout_start(source, k, &Player_init[k].pos, &Player_init[k].segnum))
					fallback_starts++;
				Player_init[k].orient = Player_init[source].orient;
				generated_starts++;
			} else {
				Player_init[k].pos = Objects[k % NumNetPlayerPositions].pos;
				Player_init[k].orient = Objects[k % NumNetPlayerPositions].orient;
				Player_init[k].segnum = Objects[k % NumNetPlayerPositions].segnum;
			}

			i = obj_create(OBJ_PLAYER, k, Player_init[k].segnum, &Player_init[k].pos,
				&Player_init[k].orient, Polygon_models[Player_ship->model_num].rad,
				CT_NONE, MT_PHYSICS, RT_POLYOBJ);

			Players[k].objnum = i;
		}

		NumNetPlayerPositions = MAX_PLAYERS;
		if ((Game_mode & GM_MULTI_COOP) && generated_starts)
			con_printf(CON_VERBOSE, "coop starts: found %d generated %d fallback %d\n", real_start_count, generated_starts, fallback_starts);
	}
}

void gameseq_remove_unused_players()
{
	int i;

	// 'Remove' the unused players

#ifdef NETWORK
	if (Game_mode & GM_MULTI)
	{
		for (i=0; i < NumNetPlayerPositions; i++)
		{
			if ((i == 0 && Netgame.host_is_obs) || (!Players[i].connected) || (i >= N_players))
			{
				multi_make_player_ghost(i);
			}
		}
	}
	else
#endif
	{		// Note link to above if!!!
		for (i=1; i < NumNetPlayerPositions; i++)
		{
			obj_delete(Players[i].objnum);
		}
#ifdef DXX_XL_RUNTIME
		if (xl_level_extensions_active() && !(Game_mode & GM_MULTI)) {
			for (i = 0; i < xl_unused_start_count; ++i)
				obj_delete(xl_unused_starts[i]);
		}
	xl_unused_start_count = 0;
#endif
	}
}

fix StartingShields=INITIAL_SHIELDS;

// Setup player for new game
void init_player_stats_game(ubyte pnum)
{
	Players[pnum].score = 0;
	Players[pnum].last_score = 0;
	Players[pnum].lives = INITIAL_LIVES;
	Players[pnum].level = 1;
	Players[pnum].time_level = 0;
	Players[pnum].time_total = 0;
	Players[pnum].hours_level = 0;
	Players[pnum].hours_total = 0;
	Players[pnum].killer_objnum = -1;
	Players[pnum].net_killed_total = 0;
	Players[pnum].net_kills_total = 0;
	Players[pnum].num_kills_level = 0;
	Players[pnum].num_kills_total = 0;
	Players[pnum].num_robots_level = 0;
	Players[pnum].num_robots_total = 0;
	Players[pnum].KillGoalCount = 0;
	Players[pnum].hostages_rescued_total = 0;
	Players[pnum].hostages_level = 0;
	Players[pnum].hostages_total = 0;
	Players[pnum].laser_level = 0;
	Players[pnum].flags = 0;
	Players[pnum].shields_delta = 0;
	Players[pnum].shields_time = 0;

	init_player_stats_new_ship(pnum);

	if (pnum == Player_num)
		First_secret_visit = 1;

	if (pnum == Player_num && Game_mode & GM_MULTI)
		multi_send_ship_status();
}

static void init_ammo_and_energy_for_player(player *p)
{
	if (p->energy < INITIAL_ENERGY)
		p->energy = INITIAL_ENERGY;
	if (p->shields < StartingShields)
		p->shields = StartingShields;

//	for (i=0; i<MAX_PRIMARY_WEAPONS; i++)
//		if (Players[Player_num].primary_ammo[i] < Default_primary_ammo_level[i])
//			Players[Player_num].primary_ammo[i] = Default_primary_ammo_level[i];

//	for (i=0; i<MAX_SECONDARY_WEAPONS; i++)
//		if (Players[Player_num].secondary_ammo[i] < Default_secondary_ammo_level[i])
//			Players[Player_num].secondary_ammo[i] = Default_secondary_ammo_level[i];
	if (p->secondary_ammo[0] < 2 + NDL - Difficulty_level)
		p->secondary_ammo[0] = 2 + NDL - Difficulty_level;
}

void init_ammo_and_energy(void)
{
	init_ammo_and_energy_for_player(&Players[Player_num]);
}

static void init_normal_level_resources(player *p)
{
	init_ammo_and_energy_for_player(p);
	p->flags &= ~(KEY_BLUE | KEY_RED | KEY_GOLD | PLAYER_FLAGS_INVULNERABLE |
	              PLAYER_FLAGS_CLOAKED | PLAYER_FLAGS_MAP_ALL);
	p->cloak_time = 0;
	p->invulnerable_time = 0;
	if ((Game_mode & GM_MULTI) && !(Game_mode & GM_MULTI_COOP))
		p->flags |= KEY_BLUE | KEY_RED | KEY_GOLD;
}

#ifdef __ANDROID__
/* Apply only after committing travel; rollback retains the original cargo */
void coop_advance_player_stats(int pnum)
{
	player *p = &Players[pnum];
	p->hostages_rescued_total += p->hostages_on_board;
	p->hostages_on_board = 0;
	p->last_score = p->score;
	init_normal_level_resources(p);
	Objects[p->objnum].shields = p->shields;
	Netgame.player_flags[pnum] = p->flags;
	if (pnum == Player_num) {
		Next_flare_fire_time = Last_laser_fired_time = Next_laser_fire_time = Next_missile_fire_time = GameTime64;
#ifdef DXX_XL_RUNTIME
		xl_slow_motion_missile_fired();
#endif
		Fusion_charge = 0;
		Auto_fire_fusion_cannon_time = 0;
	}
}
#endif

extern	ubyte	Last_afterburner_state;

// Setup player for new level (After completion of previous level)
void init_player_stats_level(int secret_flag)
{
	// int	i;

	Players[Player_num].last_score = Players[Player_num].score;

	Players[Player_num].level = Current_level_num;

#ifdef NETWORK
	if (!Network_rejoined) {
#endif
		Players[Player_num].time_level = 0;
		Players[Player_num].hours_level = 0;
#ifdef NETWORK
	}
#endif

	Players[Player_num].killer_objnum = -1;

	Players[Player_num].num_kills_level = 0;
	Players[Player_num].num_robots_level = count_number_of_robots();
	Players[Player_num].num_robots_total += Players[Player_num].num_robots_level;

	// android port: coop QoL -- reset and compute per-player kill stats
	coop_reset_kill_stats();
	Coop_total_robot_score = coop_compute_total_robot_score();
	#ifdef ANDROID
	// android port: coop QoL -- reset warp target selection
	coop_warp_reset();
	#endif

	Players[Player_num].hostages_level = count_number_of_hostages();
	Players[Player_num].hostages_total += Players[Player_num].hostages_level;
	Players[Player_num].hostages_on_board = 0;

	if (!secret_flag) {
		init_normal_level_resources(&Players[Player_num]);
	}

	Player_is_dead = 0; // Added by RH
	Dead_player_camera = NULL;
	Players[Player_num].homing_object_dist = -F1_0; // Added by RH

	// properly init these cursed globals
	Next_flare_fire_time = Last_laser_fired_time = Next_laser_fire_time = Next_missile_fire_time = GameTime64;
#ifdef DXX_XL_RUNTIME
	xl_slow_motion_missile_fired();
#endif

	Controls.afterburner_state = 0;
	Last_afterburner_state = 0;

	digi_kill_sound_linked_to_object(Players[Player_num].objnum);

	init_gauges();

	Missile_viewer = NULL;
	Missile_viewer_sig = -1;

	if (Game_mode & GM_MULTI)
		multi_send_ship_status();
}

extern	void init_ai_for_ship(void);

// Setup player for a brand-new ship
void init_player_stats_new_ship(ubyte pnum)
{
	int i;
#ifdef __ANDROID__
	if (Game_mode & GM_MULTI_COOP)
		COOPLOG("new ship stats: local=%d player=%u level=%d world_restore=%d onboard=%u secondary=%x",
		        Player_num, pnum, Current_level_num, coop_world_restore_active(),
		        Players[pnum].hostages_on_board, Players[pnum].secondary_weapon_flags);
#endif

	if (pnum == Player_num)
	{
		if (Newdemo_state == ND_STATE_RECORDING)
		{
			newdemo_record_laser_level(Players[Player_num].laser_level, 0);
			newdemo_record_player_weapon(0, 0);
			newdemo_record_player_weapon(1, 0);
		}
		Players[Player_num].primary_weapon = 0;
		Players[Player_num].secondary_weapon = 0;
		for (i=0; i<MAX_PRIMARY_WEAPONS; i++)
			Primary_last_was_super[i] = 0;
		for (i=1; i<MAX_SECONDARY_WEAPONS; i++)
			Secondary_last_was_super[i] = 0;
		dead_player_end(); //player no longer dead
		Player_is_dead = 0;
		Player_exploded = 0;
		Player_eggs_dropped = 0;
#ifdef __ANDROID__
		coop_recovery_alive(pnum);
		coop_travel_player_reappeared(pnum);
#endif

		int delete_camera = 1; 
#ifdef NETWORK	
		if ((Game_mode & GM_MULTI) && (Netgame.SpawnStyle == SPAWN_STYLE_PREVIEW)) {	
			delete_camera = 0; 
		}	
#endif
		if(delete_camera)
			Dead_player_camera = 0;

		Global_laser_firing_count=0;
		Controls.afterburner_state = 0;
		Last_afterburner_state = 0;
		Missile_viewer=NULL; //reset missile camera if out there
		Missile_viewer_sig=-1;
		init_ai_for_ship();

		PrimaryWeaponPickedUp = 0;
		SecondaryWeaponPickedUp = 0;
	}

	Players[pnum].energy = INITIAL_ENERGY;
	Players[pnum].shields = StartingShields;
	Players[pnum].shields_certain = 1;
	Players[pnum].laser_level = 0;
	Players[pnum].killer_objnum = -1;
	Players[pnum].hostages_on_board = 0;
	for (i=0; i<MAX_PRIMARY_WEAPONS; i++)
		Players[pnum].primary_ammo[i] = 0;
	for (i=1; i<MAX_SECONDARY_WEAPONS; i++)
		Players[pnum].secondary_ammo[i] = 0;
	Players[pnum].secondary_ammo[0] = 2 + NDL - Difficulty_level;
	Players[pnum].primary_weapon_flags = HAS_LASER_FLAG;
	Players[pnum].secondary_weapon_flags = HAS_CONCUSSION_FLAG;
	Players[pnum].afterburner_charge = 0;
	Players[pnum].flags &= ~( PLAYER_FLAGS_QUAD_LASERS | PLAYER_FLAGS_AFTERBURNER | PLAYER_FLAGS_CLOAKED | PLAYER_FLAGS_INVULNERABLE | PLAYER_FLAGS_MAP_ALL | PLAYER_FLAGS_CONVERTER | PLAYER_FLAGS_AMMO_RACK | PLAYER_FLAGS_HEADLIGHT | PLAYER_FLAGS_HEADLIGHT_ON | PLAYER_FLAGS_FLAG);
	Players[pnum].cloak_time = 0;
	Players[pnum].invulnerable_time = 0;
	Players[pnum].homing_object_dist = -F1_0; // Added by RH
	RespawningConcussions[pnum] = 0; 	
	VulcanAmmoBoxesOnBoard[pnum] = 0; 		
	VulcanBoxAmmo[pnum] = 0; 

#ifdef NETWORK
	if(Game_mode & GM_MULTI && Netgame.BornWithBurner && !is_observer()) {
		Players[pnum].flags |= PLAYER_FLAGS_AFTERBURNER;
		Players[pnum].afterburner_charge = f1_0;
	}
#endif
	digi_kill_sound_linked_to_object(Players[pnum].objnum);

	if (pnum == Player_num && Game_mode & GM_MULTI)
		multi_send_ship_status();
}

extern void init_stuck_objects(void);

#ifdef EDITOR

extern int Slide_segs_computed;

extern int game_handler(window *wind, d_event *event, void *data);

//reset stuff so game is semi-normal when playing from editor
void editor_reset_stuff_on_level()
{
	gameseq_init_network_players();
	init_player_stats_level(0);
	Viewer = ConsoleObject;
	ConsoleObject = Viewer = &Objects[Players[Player_num].objnum];
	ConsoleObject->id=Player_num;
	ConsoleObject->control_type = CT_FLYING;
	ConsoleObject->movement_type = MT_PHYSICS;
	Game_suspended = 0;
	verify_console_object();
	Control_center_destroyed = 0;
	if (Newdemo_state != ND_STATE_PLAYBACK)
		gameseq_remove_unused_players();
	init_cockpit();
	init_robots_for_level();
	init_ai_objects();
	init_morphs();
	init_all_matcens();
	init_player_stats_new_ship(Player_num);
	init_controlcen_for_level();
	automap_clear_visited();
	init_stuck_objects();
	init_thief_for_level();

	Slide_segs_computed = 0;
	if (!Game_wind)
		Game_wind = window_create(&grd_curscreen->sc_canvas, 0, 0, SWIDTH, SHEIGHT, game_handler, NULL);
}
#endif

//do whatever needs to be done when a player dies in multiplayer
void DoGameOver()
{
//	nm_messagebox( TXT_GAME_OVER, 1, TXT_OK, "" );
	if (input_demo_replay_is_loaded()) {
		input_demo_finish_replay_from_game_over();
		if (Game_wind)
			window_close(Game_wind);
		return;
	}

	if (PLAYING_BUILTIN_MISSION)
		scores_maybe_add_player(0);

	if (Game_wind)
		window_close(Game_wind);		// Exit out of game loop
}

//update various information about the player
void update_player_stats()
{
	Players[Player_num].time_level += FrameTime;	//the never-ending march of time...
	if ( Players[Player_num].time_level > i2f(3600) )	{
		Players[Player_num].time_level -= i2f(3600);
		Players[Player_num].hours_level++;
	}

	Players[Player_num].time_total += FrameTime;	//the never-ending march of time...
	if ( Players[Player_num].time_total > i2f(3600) )	{
		Players[Player_num].time_total -= i2f(3600);
		Players[Player_num].hours_total++;
	}
}

//hack to not start object when loading level
extern int Dont_start_sound_objects;

//go through this level and start any eclip sounds
void set_sound_sources()
{
#ifdef DXX_XL_RUNTIME
	if (xl_gameplay_surface_audio()) return;
#endif
	int segnum,sidenum;
	segment *seg;

	digi_init_sounds();		//clear old sounds

	Dont_start_sound_objects = 1;
#ifdef DXX_XL_RUNTIME
	xl_audio_defer_objects(1);
#endif

	for (seg=&Segments[0],segnum=0;segnum<=Highest_segment_index;seg++,segnum++)
		for (sidenum=0;sidenum<MAX_SIDES_PER_SEGMENT;sidenum++) {
			int tm,ec,sn;

			if (WALL_IS_DOORWAY(seg,sidenum) & WID_RENDER_FLAG)
				if ((((tm=seg->sides[sidenum].tmap_num2) != 0) && ((ec=TmapInfo[tm&0x3fff].eclip_num)!=-1)) || ((ec=TmapInfo[seg->sides[sidenum].tmap_num].eclip_num)!=-1))
					if ((sn=Effects[ec].sound_num)!=-1) {
						vms_vector pnt;
						int csegnum = seg->children[sidenum];

						//check for sound on other side of wall.  Don't add on
						//both walls if sound travels through wall.  If sound
						//does travel through wall, add sound for lower-numbered
						//segment.

						if (IS_CHILD(csegnum) && csegnum < segnum) {
							if (WALL_IS_DOORWAY(seg, sidenum) & (WID_FLY_FLAG+WID_RENDPAST_FLAG)) {
								segment *csegp;
								int csidenum;

								csegp = &Segments[seg->children[sidenum]];
								csidenum = find_connect_side(seg, csegp);

								if (csegp->sides[csidenum].tmap_num2 == seg->sides[sidenum].tmap_num2)
									continue;		//skip this one
							}
						}

						compute_center_point_on_side(&pnt,seg,sidenum);
						digi_link_sound_to_pos(sn,segnum,sidenum,&pnt,1, F1_0/2);
					}
		}

	Dont_start_sound_objects = 0;
#ifdef DXX_XL_RUNTIME
	xl_audio_defer_objects(0);
#endif

}


//fix flash_dist=i2f(1);
fix flash_dist=(F1_0 * 9) / 10;

//create flash for player appearance
void create_player_appearance_effect(object *player_obj)
{
	vms_vector pos;
	object *effect_obj;

#ifndef NDEBUG
	{
		int objnum = player_obj-Objects;
		if ( (objnum < 0) || (objnum > Highest_object_index) )
			Int3(); // See Rob, trying to track down weird network bug
	}
#endif

	if (player_obj == Viewer)
		vm_vec_scale_add(&pos, &player_obj->pos, &player_obj->orient.fvec, fixmul(player_obj->size,flash_dist));
	else
		pos = player_obj->pos;

	effect_obj = object_create_explosion(player_obj->segnum, &pos, player_obj->size, VCLIP_PLAYER_APPEARANCE );

	if (effect_obj) {
		effect_obj->orient = player_obj->orient;

		if ( Vclip[VCLIP_PLAYER_APPEARANCE].sound_num > -1 )
			digi_link_sound_to_object( Vclip[VCLIP_PLAYER_APPEARANCE].sound_num, effect_obj-Objects, 0, F1_0);
	}
}

//
// New Game sequencing functions
//

// routine to calculate the checksum of the segments.
void do_checksum_calc(ubyte *b, int len, unsigned int *s1, unsigned int *s2)
{

	while(len--) {
		*s1 += *b++;
		if (*s1 >= 255) *s1 -= 255;
		*s2 += *s1;
	}
}

ushort netmisc_calc_checksum()
{
	int i, j, k;
	unsigned int sum1,sum2;
	short s;
	int t;

	sum1 = sum2 = 0;
	for (i = 0; i < Highest_segment_index + 1; i++) {
		for (j = 0; j < MAX_SIDES_PER_SEGMENT; j++) {
			do_checksum_calc((unsigned char *)&(Segments[i].sides[j].type), 1, &sum1, &sum2);
			do_checksum_calc(&(Segments[i].sides[j].pad), 1, &sum1, &sum2);
			s = INTEL_SHORT(Segments[i].sides[j].wall_num);
			do_checksum_calc((ubyte *)&s, 2, &sum1, &sum2);
			s = INTEL_SHORT(Segments[i].sides[j].tmap_num);
			do_checksum_calc((ubyte *)&s, 2, &sum1, &sum2);
			s = INTEL_SHORT(Segments[i].sides[j].tmap_num2);
			do_checksum_calc((ubyte *)&s, 2, &sum1, &sum2);
			for (k = 0; k < 4; k++) {
				t = INTEL_INT(((int)Segments[i].sides[j].uvls[k].u));
				do_checksum_calc((ubyte *)&t, 4, &sum1, &sum2);
				t = INTEL_INT(((int)Segments[i].sides[j].uvls[k].v));
				do_checksum_calc((ubyte *)&t, 4, &sum1, &sum2);
				t = INTEL_INT(((int)Segments[i].sides[j].uvls[k].l));
				do_checksum_calc((ubyte *)&t, 4, &sum1, &sum2);
			}
			for (k = 0; k < 2; k++) {
				t = INTEL_INT(((int)Segments[i].sides[j].normals[k].x));
				do_checksum_calc((ubyte *)&t, 4, &sum1, &sum2);
				t = INTEL_INT(((int)Segments[i].sides[j].normals[k].y));
				do_checksum_calc((ubyte *)&t, 4, &sum1, &sum2);
				t = INTEL_INT(((int)Segments[i].sides[j].normals[k].z));
				do_checksum_calc((ubyte *)&t, 4, &sum1, &sum2);
			}
		}
		for (j = 0; j < MAX_SIDES_PER_SEGMENT; j++) {
			s = INTEL_SHORT(Segments[i].children[j]);
			do_checksum_calc((ubyte *)&s, 2, &sum1, &sum2);
		}
		for (j = 0; j < MAX_VERTICES_PER_SEGMENT; j++) {
			s = INTEL_SHORT(Segments[i].verts[j]);
			do_checksum_calc((ubyte *)&s, 2, &sum1, &sum2);
		}
		t = INTEL_INT(Segments[i].objects);
		do_checksum_calc((ubyte *)&t, 4, &sum1, &sum2);
	}
	sum2 %= 255;
	return ((sum1<<8)+ sum2);
}

void free_polygon_models();
void load_robot_replacements(char *level_name);
int read_hamfile();
extern int Robot_replacements_loaded;

void reset_level_robots_file(void)
{
#ifdef DXX_XL_RUNTIME
	if (*xl_resource_base_rejection()) return;
#endif
	if (Robot_replacements_loaded) {
		bm_free_extra_objbitmaps();
		if (Current_mission)
			d1_in_d2_load_mission_assets();
		else {
			free_polygon_models();
			read_hamfile();
		}
		Robot_replacements_loaded = 0;
	}
}

int load_level_robots_file(const char *level_name)
{
	int base_player_ship_radius;
	if (d1_in_d2_has_native_assets())
		return Polygon_models[Player_ship->model_num].rad;

	reset_level_robots_file();
	base_player_ship_radius = Polygon_models[Player_ship->model_num].rad;
	load_robot_replacements((char *) level_name);
	Robot_replacements_loaded |= multi_change_weapon_info();
	for (int i = 0; i <= Highest_object_index; i++)
		if (Objects[i].type == OBJ_ROBOT && !verify_robot_object(&Objects[i])) {
			gamesave_note_ignored_inert_robot_object();
			con_printf(CON_URGENT, "Ignoring robot object %d with unusable definition %u\n",
			           i, Objects[i].id);
			obj_delete(i);
			if (Gamesave_num_org_robots > 0)
				--Gamesave_num_org_robots;
		}
#ifdef DXX_XL_RUNTIME
	xl_initialize_camera_objects();
	xl_camera_controller_bind_level();
	// Boss roles and collision radii must use the final per-level definitions
	if (xl_level_extensions_active()) xl_boss_spawn_load();
#endif
	return base_player_ship_radius;
}

// load just the hxm file
void load_level_robots(int level_num)
{
	char *level_name;
#ifdef __ANDROID__
	int base_switch_projectile_radius;
#endif

	Assert(level_num <= Last_level  && level_num >= Last_secret_level  && level_num != 0);

	if (level_num<0)		//secret level
		level_name = Secret_level_names[-level_num-1];
	else					//normal level
		level_name = Level_names[level_num-1];

#ifdef __ANDROID__
	level_metadata_set_switch_projectile_radius_override(0);
	reset_level_robots_file();
	base_switch_projectile_radius =
		level_metadata_get_switch_projectile_radius();
#endif
	load_level_robots_file(level_name);
#ifdef __ANDROID__
	level_metadata_set_switch_projectile_radius_override(
		base_switch_projectile_radius);
#endif
}

//load a level off disk. level numbers start at 1.  Secret levels are -1,-2,-3
void LoadLevel(int level_num,int page_in_textures)
{
	char *level_name;
	player save_player;
	int load_ret;
	int d1_assets;
	const int skip_level_presentation = newdemo_dump_active() || GameArg.SysInputDemoNoRender;
#ifdef __ANDROID__
	const int owns_loading_progress = !skip_level_presentation && !android_loading_progress_is_active();
	if (owns_loading_progress) {
		android_loading_progress_begin("Loading level", 0);
		android_loading_progress_update("Loading level", 0, 0);
	}
	struct android_profile_level_load_metrics load_profile = { 0 };
	const long long load_profile_start_us = android_profile_monotonic_us();
	long long load_profile_phase_us = load_profile_start_us;
#endif

	save_player = Players[Player_num];

	if (Newdemo_state == ND_STATE_PLAYBACK && level_num == 0) {
		// Workaround for Redux bug. We're hoping that the demo was recorded in a one-level
		// mission; otherwise we don't have a good way to guess which one to load.
		level_num = 1;
		nm_messagebox(NULL, 1, TXT_OK, "This demo was recorded in\nan old version of D2X-Redux.\n"
			"Some game information\nmay be missing.");
	}

	Assert(level_num <= Last_level  && level_num >= Last_secret_level  && level_num != 0);

	if (level_num<0)		//secret level
		level_name = Secret_level_names[-level_num-1];
	else					//normal level
		level_name = Level_names[level_num-1];

	if (!skip_level_presentation) {
		gr_set_current_canvas(NULL);
		gr_clear_canvas(BM_XRGB(0, 0, 0));		//so palette switching is less obvious
	}

#if defined(__ANDROID__) && defined(DXX_XL_RUNTIME)
	android_mod_sound_level_prepare(level_num);
#endif
	d1_assets = d1_in_d2_prepare_level_assets(level_name);
	if (!d1_assets)
		reset_level_robots_file(); // restore mission models before initial object verification
	#if defined(__ANDROID__) && !defined(NDEBUG)
	/* Exercise the real missing-file error path after launcher admission */
	if (auto_net_lan_startup && auto_net_launcher_join_active && auto_net_startup_test_packet_fault == 8)
		load_ret = load_level("__missing_startup_test_level__");
	else
#endif
#ifdef DXX_XL_RUNTIME
	load_ret = xl_preview_load_level_at(level_name, level_num);
#else
	load_ret = load_level(level_name);		//actually load the data from disk!
#endif

	if (load_ret) {
#ifdef DXX_XL_RUNTIME
		if (*xl_level_rejection())
			Error("Cannot run XL level: %s", xl_level_rejection());
		else
#endif
		Error("Couldn't load level file <%s>, error = %d",level_name,load_ret);
	}

	Current_level_num=level_num;
#ifdef ANDROID
	gameseq_log_multiplayer_texture_state("after-load-level", level_name);
#endif
#ifdef ANDROID
	level_overlay_notify(level_num, Current_level_name);
	load_profile.file_us = android_profile_take_elapsed_us(&load_profile_phase_us);
#endif

	// Level PIG metadata and identity are required even without presentation
	load_palette(Current_level_palette,1,1);		//don't change screen

	if (!skip_level_presentation)
		show_boxed_message(TXT_LOADING, 0);
#ifdef RELEASE
	if (!skip_level_presentation)
		timer_delay(F1_0);
#endif

#ifdef __ANDROID__
	load_profile.presentation_us = android_profile_take_elapsed_us(&load_profile_phase_us);
#endif

	load_endlevel_data(level_num);
#ifdef __ANDROID__
	load_profile.endlevel_us = android_profile_take_elapsed_us(&load_profile_phase_us);
#endif

	if (!d1_assets)
		load_bitmap_replacements(level_name);
#ifdef ANDROID
	gameseq_log_multiplayer_texture_state("after-bitmap-replacements", level_name);
	load_profile.replacements_us = android_profile_take_elapsed_us(&load_profile_phase_us);
#endif

	load_level_robots(level_num);
#ifdef DXX_XL_RUNTIME
	if (!xl_classic_lighting_prepare(level_name))
		Error("Cannot prepare experimental XL lighting: %s", xl_level_rejection());
#endif
#if defined(__ANDROID__) || defined(DXX_XL_CHECKPOINT_EXPORT)
	mod_save_capture_level(level_name);
#endif
#ifdef __ANDROID__
	secret_area_prepare_current_level();
	if (escort_route_metadata_request_allowed(
	        (Game_mode & GM_MULTI) != 0,
	        (Game_mode & GM_MULTI_COOP) != 0,
	        input_demo_recorder_is_active(),
	        input_demo_replay_is_loaded())) {
		const char *normal_level_files[MAX_LEVELS_PER_MISSION];
		const char *secret_level_files[MAX_SECRET_LEVELS_PER_MISSION];
		int secret_entry_levels[MAX_SECRET_LEVELS_PER_MISSION];
		int i;

		for (i = 0; i < Last_level; ++i)
			normal_level_files[i] = Level_names[i];
		for (i = 0; i < N_secret_levels; ++i) {
			secret_level_files[i] = Secret_level_names[i];
			secret_entry_levels[i] = Secret_level_table[i];
		}
		android_route_metadata_request(
		    "d2", d1_in_d2_use_d1_gameplay() ? "d1" : "d2",
		    Current_mission ? Current_mission_filename : "",
		    Current_level_num, level_name, normal_level_files, Last_level,
		    secret_level_files, secret_entry_levels, N_secret_levels);
	}
#else
	secret_area_rescan_current_level();
#endif
#ifdef ANDROID
	gameseq_log_multiplayer_texture_state("after-robots", level_name);
	load_profile.robots_us = android_profile_take_elapsed_us(&load_profile_phase_us);
#endif

	if ( page_in_textures && !skip_level_presentation ) {
#if defined(__ANDROID__) && defined(DXX_XL_RUNTIME) && defined(USE_SDLMIXER)
		if (!(Game_mode & GM_MULTI) && !d1_assets) songs_prepare_level_music(level_num);
#endif
#ifdef __ANDROID__
		if (owns_loading_progress) android_loading_progress_update("Caching level textures", 0, 0);
#endif
		piggy_load_level_data();
#ifdef OGL
		ogl_cache_level_textures();
#endif
	}

#ifdef __ANDROID__
	load_profile.textures_us = android_profile_take_elapsed_us(&load_profile_phase_us);
#endif

#ifdef ANDROID
	if (Game_mode & GM_MULTI) {
		debug_log_force(DLOG_TEXTURE,
			"[texcache] event=post_level_load_flush game=d2 mode=0x%x level=%d",
			Game_mode,
			Current_level_num);
		texmerge_flush();
		android_merged_wall_cached_texmerge_clear_cache();
	}
#endif

#ifdef NETWORK
	my_segments_checksum = netmisc_calc_checksum();

	reset_network_objects();
#endif

#ifdef __ANDROID__
	load_profile.network_us = android_profile_take_elapsed_us(&load_profile_phase_us);
#endif

	Players[Player_num] = save_player;

#ifdef __ANDROID__
	android_sound_trace_level();
#endif
	set_sound_sources();
#ifdef __ANDROID__
	load_profile.sound_us = android_profile_take_elapsed_us(&load_profile_phase_us);
	if (owns_loading_progress) android_loading_progress_update("Starting level music", 0, 0);
#endif

	songs_play_level_song( Current_level_num, 0 );
#if defined(__ANDROID__) && defined(DXX_XL_RUNTIME) && defined(USE_SDLMIXER)
	android_ogg_prefetch_clear();
#endif
#ifdef __ANDROID__
	load_profile.music_us = android_profile_take_elapsed_us(&load_profile_phase_us);
#endif

	if (!skip_level_presentation)
		gr_palette_load(gr_palette);		//actually load the palette

#ifdef __ANDROID__
	load_profile.finish_us = android_profile_take_elapsed_us(&load_profile_phase_us);
	load_profile.total_us = load_profile_phase_us - load_profile_start_us;
	android_profile_log_level_load("d2", Current_level_num, level_name,
	                               Game_mode, &load_profile);
	if (owns_loading_progress) android_loading_progress_end();
#endif

//	WIN(HideCursorW());
}

//sets up Player_num & ConsoleObject
void InitPlayerObject()
{
	Assert(Player_num>=0 && Player_num<MAX_PLAYERS);

	if (Player_num != 0 )	{
		Players[0] = Players[Player_num];
		Player_num = 0;
	}

	Players[Player_num].objnum = 0;

	ConsoleObject = &Objects[Players[Player_num].objnum];

	ConsoleObject->type				= OBJ_PLAYER;
	ConsoleObject->id					= Player_num;
	ConsoleObject->control_type	= CT_FLYING;
	ConsoleObject->movement_type	= MT_PHYSICS;
}

extern void init_seismic_disturbances(void);

//starts a new game on the given level
void StartNewGame(int start_level)
{
#ifdef __ANDROID__
	if (!state_android_clear_new_game_secret_state()) {
		nm_messagebox(NULL, 1, TXT_OK, "Unable to clear the previous secret-level state");
		return;
	}
#endif
	controls_reset_wiggle_phase();
	state_quick_item = -1;	// for first blind save, pick slot to save in

	game_disable_cheats();
	matcen_mode_reset_game();

	Game_mode = GM_NORMAL;

	Next_level_num = 0;
#ifdef DXX_XL_RUNTIME
	xl_mission_progress_new_game();
#endif
	guidebot_routing_start_session();

	InitPlayerObject();				//make sure player's object set up

	init_player_stats_game(Player_num);		//clear all stats

	N_players = 1;

	difficulty_reset_history();
	Players[Player_num].starting_level = start_level;		// Mark where they started

	if (start_level < 0)
		StartNewLevelSecret(start_level, 0);
	else
		StartNewLevel(start_level);
	init_seismic_disturbances();
}

#ifdef DXX_GUIDEBOT_ROUTE_DESKTOP
static int route_flight_score_menu(newmenu *menu, d_event *event, void *user)
{
	(void)menu;
	(void)user;
	if (event->type == EVENT_NEWMENU_DRAW)
		route_confirmation_desktop_score_drawn();
	return 0;
}
#endif

//	-----------------------------------------------------------------------------
//	Does the bonus scoring.
//	Call with dead_flag = 1 if player died, but deserves some portion of bonus (only skill points), anyway.
void DoEndLevelScoreGlitz(int network)
{
	int level_points, skill_points, energy_points, shield_points, hostage_points;
	int	all_hostage_points;
	int	endgame_points;
	char	all_hostage_text[64];
	char	endgame_text[64];
#ifdef __ANDROID__
	#define N_GLITZITEMS 21 /* base 11 + blank + up to 8 player kill rows + 1 header */
#else
	#define N_GLITZITEMS 11
#endif
	char				m_str[N_GLITZITEMS][30];
	newmenu_item	m[N_GLITZITEMS+1];
	int				i,c;
	char				title[128];
	int				is_last_level;
	int				mine_level;

#ifdef __ANDROID__
	/* Android port: record coop level completion for session resume */
	coop_write_progress_json();
#endif

	//	Compute level player is on, deal with secret levels (negative numbers)
	mine_level = Players[Player_num].level;
	if (mine_level < 0)
		mine_level *= -(Last_level/N_secret_levels);

	level_points = Players[Player_num].score-Players[Player_num].last_score;

	if (!cheats.enabled) {
		if (!d1_in_d2_level_bonuses(level_points, &skill_points, &shield_points, &energy_points)) {
			if (Difficulty_level > 1) {
				skill_points = level_points * Difficulty_level / 4;
				skill_points -= skill_points % 100;
			} else
				skill_points = 0;
			shield_points = f2i(Players[Player_num].shields) * 5 * mine_level;
			energy_points = f2i(Players[Player_num].energy) * 2 * mine_level;
			shield_points -= shield_points % 50;
			energy_points -= energy_points % 50;
		}
		hostage_points = Players[Player_num].hostages_on_board * 500 * (Difficulty_level + 1);
	} else {
		skill_points = 0;
		shield_points = 0;
		energy_points = 0;
		hostage_points = 0;
	}

	all_hostage_text[0] = 0;
	endgame_text[0] = 0;

	if (!cheats.enabled && (Players[Player_num].hostages_on_board == Players[Player_num].hostages_level)) {
		all_hostage_points = Players[Player_num].hostages_on_board * 1000 * (Difficulty_level+1);
		sprintf(all_hostage_text, "%s%i\n", TXT_FULL_RESCUE_BONUS, all_hostage_points);
	} else
		all_hostage_points = 0;

	if (!cheats.enabled && !(Game_mode & GM_MULTI) && (Players[Player_num].lives) && (Current_level_num == Last_level)) {		//player has finished the game!
		endgame_points = Players[Player_num].lives * 10000;
		sprintf(endgame_text, "%s%i\n", TXT_SHIP_BONUS, endgame_points);
		is_last_level=1;
	} else
		endgame_points = is_last_level = 0;

	add_bonus_points_to_score(skill_points + energy_points + shield_points + hostage_points + all_hostage_points + endgame_points);

	c = 0;
	sprintf(m_str[c++], "%s%i", TXT_SHIELD_BONUS, shield_points);		// Return at start to lower menu...
	sprintf(m_str[c++], "%s%i", TXT_ENERGY_BONUS, energy_points);
	sprintf(m_str[c++], "%s%i", TXT_HOSTAGE_BONUS, hostage_points);
	sprintf(m_str[c++], "%s%i", TXT_SKILL_BONUS, skill_points);

	sprintf(m_str[c++], "%s", all_hostage_text);
	if (!(Game_mode & GM_MULTI) && (Players[Player_num].lives) && (Current_level_num == Last_level))
		sprintf(m_str[c++], "%s", endgame_text);

	sprintf(m_str[c++], "%s%i\n", TXT_TOTAL_BONUS, shield_points+energy_points+hostage_points+skill_points+all_hostage_points+endgame_points);
	sprintf(m_str[c++], "%s%i", TXT_TOTAL_SCORE, Players[Player_num].score);

#ifdef __ANDROID__
	/* Android port: per-player kill breakdown in coop */
	if (Game_mode & GM_MULTI_COOP) {
		int total_kills = 0;
		for (i = 0; i < N_players; i++)
			total_kills += Coop_kill_stats[i].robots_killed;
		sprintf(m_str[c++], " ");
		for (i = 0; i < N_players; i++) {
			int pct = total_kills > 0
				? (Coop_kill_stats[i].robots_killed * 100 / total_kills) : 0;
			snprintf(m_str[c], sizeof(m_str[c]),
				"  %s: %d kills %d%%",
				Players[i].callsign,
				Coop_kill_stats[i].robots_killed, pct);
			c++;
		}
	}
#endif

	for (i=0; i<c; i++) {
		m[i].type = NM_TYPE_TEXT;
		m[i].text = m_str[i];
	}

	// m[c].type = NM_TYPE_MENU;	m[c++].text = "Ok";

	const char *completion_level_name = Current_level_name;
#ifdef __ANDROID__
	/* Android menus also expose their titles through introspection */
	char display_level_name[LEVEL_NAME_LEN];
	level_metadata_choose_level_display_name(Gamesave_current_filename, Current_level_name,
		display_level_name, sizeof(display_level_name));
	completion_level_name = display_level_name;
#endif
	if (Current_level_num < 0)
		sprintf(title,"%s%s %d %s\n %s %s",is_last_level?"\n\n\n":"\n",TXT_SECRET_LEVEL, -Current_level_num, TXT_COMPLETE, completion_level_name, TXT_DESTROYED);
	else
		sprintf(title,"%s%s %d %s\n%s %s",is_last_level?"\n\n\n":"\n",TXT_LEVEL, Current_level_num, TXT_COMPLETE, completion_level_name, TXT_DESTROYED);

	Assert(c <= N_GLITZITEMS);

#ifdef DXX_XL_RUNTIME
	if (xl_preview_pilot_active() && GameArg.SysInputDemoNoRender)
		return;
#endif

#ifdef __ANDROID__
	extern void game_flush_inputs(void);
	game_flush_inputs();
	android_screen_advance_begin(ANDROID_SCREEN_ADVANCE_LEVELCOMPLETE, 1);
#endif
#ifdef NETWORK
	if ( network && (Game_mode & GM_NETWORK) )
		newmenu_do2(NULL, title, c, m, multi_endlevel_poll1, NULL, 0, STARS_BACKGROUND);
	else
#endif
		// NOTE LINK TO ABOVE!!!
		#ifdef DXX_GUIDEBOT_ROUTE_DESKTOP
		newmenu_do2(NULL, title, c, m, route_confirmation_desktop_is_active() ? route_flight_score_menu : NULL, NULL, 0, STARS_BACKGROUND);
		#else
		newmenu_do2(NULL, title, c, m, NULL, NULL, 0, STARS_BACKGROUND);
		#endif
#ifdef __ANDROID__
	android_screen_advance_end(ANDROID_SCREEN_ADVANCE_LEVELCOMPLETE);
#endif
}

//	-----------------------------------------------------------------------------------------------------
//called when the player is starting a level (new game or new ship)
void StartSecretLevel()
{
	Assert(!Player_is_dead);

	InitPlayerPosition(0);

	verify_console_object();

	ConsoleObject->control_type	= CT_FLYING;
	ConsoleObject->movement_type	= MT_PHYSICS;

	// -- WHY? -- disable_matcens();
	clear_transient_objects(0);		//0 means leave proximity bombs

	// create_player_appearance_effect(ConsoleObject);
	Do_appearance_effect = 1;

	ai_reset_all_paths();
	// -- NO? -- reset_time();

	reset_rear_view();
	Auto_fire_fusion_cannon_time = 0;
	Fusion_charge = 0;
}

extern void set_pos_from_return_segment(void);

//	Returns true if secret level has been destroyed.
int p_secret_level_destroyed(void)
{
	if (First_secret_visit) {
		return 0;		//	Never been there, can't have been destroyed.
	} else {
		if (PHYSFSX_exists(SECRETC_FILENAME,0))
		{
			return 0;
		} else {
			return 1;
		}
	}
}

//	-----------------------------------------------------------------------------------------------------
#define TXT_SECRET_RETURN  "Returning to level %i", Entered_from_level
#define TXT_SECRET_ADVANCE "Base level destroyed.\nAdvancing to level %i", Entered_from_level+1

int draw_stars_bg(newmenu *menu, d_event *event, grs_bitmap *background)
{
	menu = menu;
	
	switch (event->type)
	{
		case EVENT_WINDOW_DRAW:
			gr_set_current_canvas(NULL);
			show_fullscr(background);
			break;
			
		default:
			break;
	}
	
	return 0;
}

void do_screen_message(char *fmt, ...)
{
	va_list arglist;
	grs_bitmap background;
	char msg[1024];
	
	// Headless native transitions must not open a modal presentation screen
	if ((Game_mode & GM_MULTI) || GameArg.SysInputDemoNoRender)
		return;
	
	gr_init_bitmap_data(&background);
	if (pcx_read_bitmap(STARS_BACKGROUND, &background, BM_LINEAR, gr_palette) != PCX_ERROR_NONE)
		return;

	gr_palette_load(gr_palette);

	va_start(arglist, fmt);
	vsprintf(msg, fmt, arglist);
	va_end(arglist);
	
	nm_messagebox1(NULL, (int (*)(newmenu *, d_event *, void *))draw_stars_bg, &background, 1, TXT_OK, msg);
	gr_free_bitmap_data(&background);
}

//	-----------------------------------------------------------------------------------------------------
// called when the player is starting a new level for normal game mode and restore state
//	Need to deal with whether this is the first time coming to this level or not.  If not the
//	first time, instead of initializing various things, need to do a game restore for all the
//	robots, powerups, walls, doors, etc.
void StartNewLevelSecret(int level_num, int page_in_textures)
{
	const int fresh_secret = First_secret_visit;
	const int skip_level_intro = input_demo_consume_skip_level_intro();
	input_demo_stop_quick_recording_common();
        ThisLevelTime=0;

	last_drawn_cockpit = -1;

	if (Newdemo_state == ND_STATE_PAUSED)
		Newdemo_state = ND_STATE_RECORDING;

	if (Newdemo_state == ND_STATE_RECORDING) {
		newdemo_set_new_level(level_num);
		newdemo_record_start_frame(FrameTime );
	} else if (Newdemo_state != ND_STATE_PLAYBACK && !skip_level_intro) {

		set_screen_mode(SCREEN_MENU);

		if (First_secret_visit) {
			do_screen_message(TXT_SECRET_EXIT);
		} else {
			if (PHYSFSX_exists(SECRETC_FILENAME,0))
			{
				do_screen_message(TXT_SECRET_EXIT);
			} else {
				do_screen_message("Secret level already destroyed.\nAdvancing to level %i.", Current_level_num+1);
			}
		}
	}

	if (fresh_secret)
		input_demo_begin_new_level(level_num);
	LoadLevel(level_num,page_in_textures);

	Assert(Current_level_num == level_num); // make sure level set right

	gameseq_init_network_players(); // Initialize the Players array for this level

	HUD_clear_messages();
	boss_hud_reset();

	automap_clear_visited();

	Viewer = &Objects[Players[Player_num].objnum];

	gameseq_remove_unused_players();

	Game_suspended = 0;

	Control_center_destroyed = 0;

	init_cockpit();
	reset_palette_add();

	if (First_secret_visit || (Newdemo_state == ND_STATE_PLAYBACK)) {
		/* Keep secret-level HUD counts separate from the saved parent mine */
		Players[Player_num].num_kills_level = 0;
		Players[Player_num].num_robots_level = count_number_of_robots();
		Players[Player_num].hostages_level = count_number_of_hostages();
		Players[Player_num].hostages_on_board = 0;
		init_robots_for_level();
		init_ai_objects();
		weapon_reset_seismic_runtime_state();
		init_morphs();
		init_all_matcens();
		reset_special_effects();
		init_exploding_walls();
		StartSecretLevel();
	} else {
		if (PHYSFSX_exists(SECRETC_FILENAME,0))
		{
			int	pw_save, sw_save;

			pw_save = Players[Player_num].primary_weapon;
			sw_save = Players[Player_num].secondary_weapon;
			state_restore_all(1, 1, SECRETC_FILENAME);
			Players[Player_num].primary_weapon = pw_save;
			Players[Player_num].secondary_weapon = sw_save;
			reset_special_effects();
			init_exploding_walls();
			StartSecretLevel();
			// -- No: This is only for returning to base level: set_pos_from_return_segment();
		} else {
			do_screen_message("Secret level already destroyed.\nAdvancing to level %i.", Current_level_num+1);
			return;
		}
	}

	if (First_secret_visit) {
		copy_defaults_to_robot_all();
	}

	init_controlcen_for_level();

	// Say player can use FLASH cheat to mark path to exit.
	Last_level_path_created = -1;

	First_secret_visit = 0;
	if (!Game_wind)
		game();
	if (fresh_secret)
		input_demo_end_new_level(level_num);
}

int	Entered_from_level;

// ---------------------------------------------------------------------------------------------------------------
//	Called from switch.c when player is on a secret level and hits exit to return to base level.
static void exit_secret_level(int save_secret)
{
	if (d1_in_d2_finish_level(0))
		return;

	if (Newdemo_state == ND_STATE_PLAYBACK)
		return;

	if (Game_wind)
		window_set_visible(Game_wind, 0);

	if (save_secret && !Control_center_destroyed) {
		state_save_all(2, SECRETC_FILENAME, 0);
	}

	if (PHYSFSX_exists(SECRETB_FILENAME,0))
	{
		int	pw_save, sw_save;

		do_screen_message(TXT_SECRET_RETURN);
		pw_save = Players[Player_num].primary_weapon;
		sw_save = Players[Player_num].secondary_weapon;
		state_restore_all(1, 1, SECRETB_FILENAME);
		Players[Player_num].primary_weapon = pw_save;
		Players[Player_num].secondary_weapon = sw_save;
	} else {
		// File doesn't exist, so can't return to base level.  Advance to next one.
		if (Entered_from_level == Last_level)
			DoEndGame();
		else {
			do_screen_message(TXT_SECRET_ADVANCE);
			StartNewLevel(Entered_from_level+1);
		}
	}

	if (Game_wind)
		window_set_visible(Game_wind, 1);
	reset_time();
}

void ExitSecretLevel(void)
{
	exit_secret_level(1);
}

/* A fly-out saved the secret before changing player pose and control state */
void ExitSecretLevelAfterFlyout(void)
{
	exit_secret_level(0);
}

// ---------------------------------------------------------------------------------------------------------------
//	Set invulnerable_time and cloak_time in player struct to preserve amount of time left to
//	be invulnerable or cloaked.
void do_cloak_invul_secret_stuff(fix64 old_gametime)
{
	if (Players[Player_num].flags & PLAYER_FLAGS_INVULNERABLE) {
		fix64	time_used;

		time_used = old_gametime - Players[Player_num].invulnerable_time;
		Players[Player_num].invulnerable_time = GameTime64 - time_used;
	}

	if (Players[Player_num].flags & PLAYER_FLAGS_CLOAKED) {
		fix	time_used;

		time_used = old_gametime - Players[Player_num].cloak_time;
		Players[Player_num].cloak_time = GameTime64 - time_used;
	}
}

// ---------------------------------------------------------------------------------------------------------------
//	Called from switch.c when player passes through secret exit.  That means he was on a non-secret level and he
//	is passing to the secret level.
//	Do a savegame.
void EnterSecretLevel(void)
{
	if (d1_in_d2_finish_level(1))
		return;

	int i;

	Assert(! (Game_mode & GM_MULTI) );

	if (Game_wind)
		window_set_visible(Game_wind, 0);

	digi_play_sample( SOUND_SECRET_EXIT, F1_0 );	// after above call which stops all sounds
	
	Entered_from_level = Current_level_num;

	if (Control_center_destroyed)
		DoEndLevelScoreGlitz(0);

	if (Newdemo_state != ND_STATE_PLAYBACK)
		state_save_all(1, NULL, 0);	//	Not between levels (ie, save all), IS a secret level, NO filename override

	//	Find secret level number to go to, stuff in Next_level_num.
	for (i=0; i<-Last_secret_level; i++)
		if (Secret_level_table[i]==Current_level_num) {
			Next_level_num = -(i+1);
			break;
		} else if (Secret_level_table[i] > Current_level_num) {	//	Allows multiple exits in same group.
			Next_level_num = -i;
			break;
		}

	if (! (i<-Last_secret_level))		//didn't find level, so must be last
		Next_level_num = Last_secret_level;

#ifdef DXX_XL_RUNTIME
	if (Next_level_num < 0 && !xl_level_supported_at(Secret_level_names[-Next_level_num - 1], 0, Next_level_num)) {
		nm_messagebox("Cannot enter XL secret level", 1, TXT_OK, "%s", xl_level_rejection());
		if (Game_wind) window_set_visible(Game_wind, 1);
		reset_time();
		return;
	}
#endif
	StartNewLevelSecret(Next_level_num, 1);

	// do_cloak_invul_stuff();
	if (Game_wind)
		window_set_visible(Game_wind, 1);
	reset_time();
}

//called when the player has finished a level
void PlayerFinishedLevel(int secret_flag)
{
	if (d1_in_d2_finish_level(secret_flag))
		return;

	Assert(!secret_flag);

	if (Game_wind)
		window_set_visible(Game_wind, 0);

#ifdef __ANDROID__
	coop_flyout_run(NULL);
#endif

	//credit the player for hostages
	Players[Player_num].hostages_rescued_total += Players[Player_num].hostages_on_board;

	if (Game_mode & GM_NETWORK)
	{
		Players[Player_num].connected = CONNECT_WAITING; // Finished but did not die
	}

	last_drawn_cockpit = -1;

	AdvanceLevel(secret_flag);				//now go on to the next one (if one)

	if (Game_wind)
		window_set_visible(Game_wind, 1);
	reset_time();
}

#if defined(D2_OEM) || defined(COMPILATION)
#define MOVIE_REQUIRED 0
#else
#define MOVIE_REQUIRED 1
#endif

#ifdef D2_OEM
#define ENDMOVIE "endo"
#else
#define ENDMOVIE "end"
#endif

void show_order_form();

//called when the player has finished the last level
void DoEndGame(void)
{
#ifdef __ANDROID__
	coop_endgame_begin();
#endif
	if ((Newdemo_state == ND_STATE_RECORDING) || (Newdemo_state == ND_STATE_PAUSED))
		newdemo_stop_recording(0);

	set_screen_mode( SCREEN_MENU );

	gr_set_current_canvas(NULL);

	key_flush();

	if (PLAYING_BUILTIN_MISSION && (!(Game_mode & GM_MULTI)
#ifdef __ANDROID__
	    || coop_endgame_released()
#endif
	    ))
	{ // Built-in campaign ending
		int played=MOVIE_NOT_PLAYED;	//default is not played

		init_subtitles(ENDMOVIE ".tex");	//ingore errors
		played = PlayMovie(ENDMOVIE,MOVIE_REQUIRED);
		close_subtitles();
		if (!played)
		{
			do_end_briefing_screens(Ending_text_filename);
		}
   }
   else if (!(Game_mode & GM_MULTI)
#ifdef __ANDROID__
	    || coop_endgame_released()
#endif
	    )
   {
		char tname[FILENAME_LEN];

		do_end_briefing_screens (Ending_text_filename);

		//try doing special credits
		snprintf(tname, sizeof(tname), "%.8s.ctb", Current_mission_filename);
		credits_show(tname);
	}

	key_flush();

#ifdef NETWORK
	if (Game_mode & GM_MULTI)
		multi_endlevel_score();
	else
#endif
		// NOTE LINK TO ABOVE
		DoEndLevelScoreGlitz(0);

	if (PLAYING_BUILTIN_MISSION && !((Game_mode & GM_MULTI) && !(Game_mode & GM_MULTI_COOP))) {
		gr_set_current_canvas( NULL );
		gr_clear_canvas(BM_XRGB(0,0,0));
		load_palette(D2_DEFAULT_PALETTE,0,1);
		scores_maybe_add_player(0);
	}

	if (Game_wind)
		window_close(Game_wind);		// Exit out of game loop
}

#ifdef __ANDROID__
void coop_finish_secret_campaign(void)
{
	/* Travel has committed on every peer. Preserve the final ship/score values;
	 * only credit the hostages that this player brought out, once */
	Assert((Game_mode & GM_MULTI_COOP) && Current_level_num < 0 && game_is_time_paused());
	Players[Player_num].hostages_rescued_total += Players[Player_num].hostages_on_board;
	Players[Player_num].hostages_on_board = 0;
	COOPLOG("secret campaign finished: player=%d level=%d", Player_num, Current_level_num);
	DoEndGame();
}
#endif

//called to go to the next level (if there is one)
//if secret_flag is true, advance to secret level, else next normal one
//	Return true if game over.
void AdvanceLevel(int secret_flag)
{
#ifdef DXX_XL_RUNTIME
	if (xl_preview_pilot_active() && xl_test_stop_after_level()) {
		DoEndLevelScoreGlitz(0);
		xl_preview_complete_pilot();
		if (Game_wind && !GameArg.SysInputDemoNoRender)
			window_close(Game_wind);
		return;
	}
#endif
#ifdef NETWORK
	int result;
#endif

	Assert(!secret_flag);

#ifdef __ANDROID__
	if (Game_mode & GM_MULTI_COOP) {
		COOPLOG("AdvanceLevel begin: game=d2 current=%d last=%d players=%d master=%d",
		        Current_level_num, Last_level, N_players, multi_i_am_master());
		crash_breadcrumb_v("d2 coop AdvanceLevel begin current=%d", Current_level_num);
	}
#endif

	if (Current_level_num != Last_level) {
#ifdef NETWORK
		if (Game_mode & GM_MULTI)
			multi_endlevel_score();
		else
#endif
			// NOTE LINK TO ABOVE!!!
			DoEndLevelScoreGlitz(0);		//give bonuses
	}


#ifdef DXX_XL_RUNTIME
	const int xl_progression = xl_mission_progress_prepare_advance();
	if (xl_progression < 0) {
		nm_messagebox("Cannot leave XL level", 1, TXT_OK, "%s", xl_mission_progress_error());
		if (Game_wind) window_close(Game_wind);
		return;
	}
#endif
	Control_center_destroyed = 0;

	#ifdef EDITOR
	if (Current_level_num == 0)
	{
		window_close(Game_wind);		//not a real level
	}
	#endif

#ifdef NETWORK
	if (Game_mode & GM_MULTI)	{
		result = multi_endlevel(&secret_flag); // Wait for other players to reach this point
#ifdef __ANDROID__
		if (Game_mode & GM_MULTI_COOP)
			COOPLOG("AdvanceLevel endlevel sync: game=d2 current=%d result=%d players=%d",
			        Current_level_num, result, N_players);
#endif
		if (result) // failed to sync
		{
			if (Current_level_num == Last_level)		//player has finished the game!
				if (Game_wind)
					window_close(Game_wind);		// Exit out of game loop

			return;
		}
	}
#endif

	if (
#ifdef DXX_XL_RUNTIME
	    xl_progression ? Next_level_num > Last_level :
#endif
	    Current_level_num == Last_level) {		//player has finished the game!

#if defined(DXX_XL_RUNTIME) && (defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER))
		// The verification runner ends at the native commitment before interactive credits.
		if (xl_level_extensions_active() &&
		    route_confirmation_native_mission_end(xl_progression ? Next_level_num : Current_level_num + 1))
			return;
#endif
		DoEndGame();

	} else {
#ifdef DXX_XL_RUNTIME
		if (!xl_progression)
#endif
			Next_level_num = Current_level_num + 1;

#ifdef DXX_XL_RUNTIME
		// The completed flyout may have replaced mission models with exit scenery
		// Reload clean mission definitions before preflighting the committed travel
		if (xl_progression) reset_level_robots_file();
		if (!xl_prepare_level_transition(Level_names[Next_level_num - 1], Game_mode & GM_MULTI, Next_level_num)) {
			nm_messagebox("Cannot continue to XL level", 1, TXT_OK, "%s", xl_level_rejection());
			if (Game_wind) window_close(Game_wind);
			return;
		}
#endif

#ifdef __ANDROID__
		if (Game_mode & GM_MULTI_COOP)
			COOPLOG("AdvanceLevel starting next: game=d2 current=%d next=%d players=%d",
			        Current_level_num, Next_level_num, N_players);
#endif
#ifdef DXX_XL_RUNTIME
		const int xl_reentered = xl_progression ? xl_mission_progress_reenter() : 0;
		if (xl_reentered < 0) {
			xl_clear_level_preflight();
			nm_messagebox("Cannot revisit XL level", 1, TXT_OK, "%s", xl_mission_progress_error());
			if (Game_wind) window_close(Game_wind);
			return;
		}
		if (!xl_reentered)
#endif
			StartNewLevel(Next_level_num);
#ifdef DXX_XL_RUNTIME
		xl_clear_level_preflight();
#endif
#ifdef __ANDROID__
		if (Game_mode & GM_MULTI_COOP)
			COOPLOG("AdvanceLevel returned: game=d2 current=%d next=%d game_window=%d",
			        Current_level_num, Next_level_num, Game_wind != NULL);
#endif

	}
}

void DoPlayerDead()
{
#ifdef __ANDROID__
	if (coop_hold_death_for_travel()) return;
#endif

	int cycle_window_vis = 1;
#ifdef NETWORK
	if ( (Game_mode & GM_MULTI) && (Netgame.SpawnStyle == SPAWN_STYLE_PREVIEW))  {
		cycle_window_vis = 0; 
	}
#endif

	reset_auto_select();

	if (Game_wind && cycle_window_vis)
		window_set_visible(Game_wind, 0);

	reset_palette_add();

	gr_palette_load (gr_palette);

	dead_player_end();		//terminate death sequence (if playing)

	#ifdef EDITOR
	if (Game_mode == GM_EDITOR) {			//test mine, not real level
		object * playerobj = &Objects[Players[Player_num].objnum];
		//nm_messagebox( "You're Dead!", 1, "Continue", "Not a real game, though." );
		if (Game_wind)
			window_set_visible(Game_wind, 1);
		load_level("gamesave.lvl");
		init_player_stats_new_ship(Player_num);
		playerobj->flags &= ~OF_SHOULD_BE_DEAD;
		StartLevel(0);
		return;
	}
	#endif

#ifdef NETWORK
	if ( Game_mode&GM_MULTI )
	{
		multi_do_death(Players[Player_num].objnum);
	}
	else
#endif
	{				//Note link to above else!
		Players[Player_num].lives--;
		if (Players[Player_num].lives == 0)
		{
			DoGameOver();
			return;
		}
	}

	if (d1_in_d2_finish_death()) {
		/* Common sound/window/timing completion below */
	} else if ( Control_center_destroyed ) {

		//clear out stuff so no bonus
		Players[Player_num].hostages_on_board = 0;
		Players[Player_num].energy = 0;
		Players[Player_num].shields = 0;
		Players[Player_num].connected = CONNECT_DIED_IN_MINE;

#ifdef __ANDROID__
		coop_flyout_run(NULL);
#endif
		do_screen_message(TXT_DIED_IN_MINE); // Give them some indication of what happened

		if (Current_level_num < 0) {
			if (PHYSFSX_exists(SECRETB_FILENAME,0))
			{
				do_screen_message(TXT_SECRET_RETURN);
				state_restore_all(1, 2, SECRETB_FILENAME);			//	2 means you died
				set_pos_from_return_segment();
				Players[Player_num].lives--;						//	re-lose the life, Players[Player_num].lives got written over in restore.
			} else {
				if (Entered_from_level == Last_level)
					DoEndGame();
				else {
					do_screen_message(TXT_SECRET_ADVANCE);
					StartNewLevel(Entered_from_level+1);
					init_player_stats_new_ship(Player_num);	//	New, MK, 05/29/96!, fix bug with dying in secret level, advance to next level, keep powerups!
				}
			}
		} else {

#ifdef DXX_XL_RUNTIME
			xl_mission_progress_find_exit();
#endif
			AdvanceLevel(0);			//if finished, go on to next level

			init_player_stats_new_ship(Player_num);
			last_drawn_cockpit = -1;
		}

	} else if (Current_level_num < 0
#ifdef __ANDROID__
	           /* An intact co-op secret uses ordinary death/drop/respawn */
	           && !(Game_mode & GM_MULTI_COOP)
#endif
	) {
		if (PHYSFSX_exists(SECRETB_FILENAME,0))
		{
			do_screen_message(TXT_SECRET_RETURN);
			if (!Control_center_destroyed)
				state_save_all(2, SECRETC_FILENAME, 0);
			state_restore_all(1, 2, SECRETB_FILENAME);
			set_pos_from_return_segment();
			Players[Player_num].lives--;						//	re-lose the life, Players[Player_num].lives got written over in restore.
		} else {
			do_screen_message(TXT_DIED_IN_MINE); // Give them some indication of what happened
			if (Entered_from_level == Last_level)
				DoEndGame();
			else {
				do_screen_message(TXT_SECRET_ADVANCE);
				StartNewLevel(Entered_from_level+1);
				init_player_stats_new_ship(Player_num);	//	New, MK, 05/29/96!, fix bug with dying in secret level, advance to next level, keep powerups!
			}
		}
	} else {
		init_player_stats_new_ship(Player_num);
		StartLevel(1);
	}

	digi_sync_sounds();

	if (Game_wind && cycle_window_vis)
		window_set_visible(Game_wind, 1);
	reset_time();
}

extern int BigWindowSwitch;

//called when the player is starting a new level for normal game mode and restore state
//	secret_flag set if came from a secret level
void StartNewLevelSub(int level_num, int page_in_textures, int secret_flag)
{
#ifdef __ANDROID__
	struct android_profile_level_init_metrics init_profile = { 0 };
	const long long init_profile_start_us = android_profile_monotonic_us();
	long long init_profile_before_load_us;
	long long init_profile_after_load_us;
	coop_recovery_level_leave();
	coop_powerup_duplication_reset();
	if (Game_mode & GM_MULTI_COOP) {
		COOPLOG("StartNewLevelSub begin: game=d2 requested=%d current=%d page=%d players=%d master=%d",
		        level_num, Current_level_num, page_in_textures, N_players,
		        multi_i_am_master());
		crash_breadcrumb_v("d2 coop StartNewLevelSub begin level=%d", level_num);
	}
#endif
	if (!(Game_mode & GM_MULTI)) {
		last_drawn_cockpit = -1;
	}
   BigWindowSwitch=0;

#ifndef __ANDROID__
	if (GameArg.GameLogSplit) {
		// Include the mission name, level number and timestamp in the log filename
		char log_filename[PATH_MAX];
		time_t now = time(NULL);
		struct tm *t = localtime(&now);
		snprintf(log_filename, SDL_arraysize(log_filename), "gamelog-%s-%d-%04d%02d%02d-%02d%02d%02d.txt",
			Current_mission_filename, level_num, t->tm_year + 1900, t->tm_mon, t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec);

		con_switch_log(log_filename);
	}
#endif

	if (Newdemo_state == ND_STATE_PAUSED)
		Newdemo_state = ND_STATE_RECORDING;

	if (Newdemo_state == ND_STATE_RECORDING) {
		newdemo_set_new_level(level_num);
		newdemo_record_start_frame(FrameTime );
	}

#ifdef __ANDROID__
	init_profile_before_load_us = android_profile_monotonic_us();
#endif
	LoadLevel(level_num,page_in_textures);
#ifdef __ANDROID__
	init_profile_after_load_us = android_profile_monotonic_us();
#endif

#ifdef __ANDROID__
	if (Game_mode & GM_MULTI_COOP) {
		COOPLOG("StartNewLevelSub loaded: game=d2 requested=%d current=%d objects=%d segments=%d starts=%d",
		        level_num, Current_level_num, Highest_object_index + 1,
		        Highest_segment_index + 1, NumNetPlayerPositions);
		crash_breadcrumb_v("d2 coop level loaded level=%d", Current_level_num);
	}
#endif

	Assert(Current_level_num == level_num);	//make sure level set right

	gameseq_init_network_players(); // Initialize the Players array for
											  // this level

	Viewer = &Objects[Players[Player_num].objnum];

	Assert(N_players <= NumNetPlayerPositions);
		//If this assert fails, there's not enough start positions

#ifdef NETWORK
	if (Game_mode & GM_NETWORK)
	{
		int level_sync_result;
#ifdef __ANDROID__
		if (Game_mode & GM_MULTI_COOP) {
			COOPLOG("StartNewLevelSub sync begin: game=d2 level=%d player=%d players=%d master=%d",
			        Current_level_num, Player_num, N_players, multi_i_am_master());
			crash_breadcrumb_v("d2 coop level sync begin level=%d", Current_level_num);
		}
#endif
#ifdef __ANDROID__
		const long long sync_start_us = android_profile_monotonic_us();
#endif
		level_sync_result = multi_level_sync(); // After calling this, Player_num is set
#ifdef __ANDROID__
		init_profile.network_sync_us = android_profile_monotonic_us() - sync_start_us;
#endif
#ifdef __ANDROID__
		if (Game_mode & GM_MULTI_COOP) {
			COOPLOG("StartNewLevelSub sync done: game=d2 level=%d result=%d player=%d players=%d",
			        Current_level_num, level_sync_result, Player_num, N_players);
			crash_breadcrumb_v("d2 coop level sync done level=%d result=%d player=%d players=%d status=%d",
			                   Current_level_num, level_sync_result, Player_num,
			                   N_players, Network_status);
		}
#endif
		if (level_sync_result)
		{
			songs_play_song( SONG_TITLE, 1 ); // level song already plays but we fail to start level...
			return;
		}

		// Reset the timestamp when we can send another ship status packet (for observer mode)
		Next_ship_status_time = GameTime64;

		if (imulti_new_game)
		{
			for (int i = 0; i < MAX_PLAYERS; i++)
			{
				init_player_stats_new_ship(i);
			}
		}
	}
#endif

	HUD_clear_messages();
	boss_hud_reset();

	automap_clear_visited();

	init_player_stats_level(secret_flag);

	load_palette(Current_level_palette,0,1);
	gr_palette_load(gr_palette);
#if defined(OGL) && defined(__ANDROID__)
	// Palette-indexed GL textures must be rebuilt after the final level palette is active.
	ogl_invalidate_game_palette_textures();
#endif

#ifdef __ANDROID__
	if (Game_mode & GM_MULTI_COOP)
		crash_breadcrumb_v("d2 coop init player_stats done player=%d", Player_num);
#endif

#ifdef NETWORK
	if ((Game_mode & GM_MULTI_COOP) && Network_rejoined)
	{
		int i;
		for (i = 0; i < N_players; i++)
			Players[i].flags |= Netgame.player_flags[i];
	}

	if (Game_mode & GM_MULTI)
	{
		multi_prep_level(); // Removes robots from level if necessary
#ifdef ANDROID
		gameseq_log_multiplayer_texture_state("after-multi-prep", NULL);
#endif
	}
#endif

	gameseq_remove_unused_players();

#ifdef __ANDROID__
	if (Game_mode & GM_MULTI_COOP)
		crash_breadcrumb_v("d2 coop init multi_prep done player=%d objects=%d",
		                   Player_num, Highest_object_index + 1);
#endif

	Game_suspended = 0;

	Control_center_destroyed = 0;

	set_screen_mode(SCREEN_GAME);

	init_cockpit();
	init_robots_for_level();
	init_ai_objects();
	weapon_reset_seismic_runtime_state();
	init_morphs();
	init_all_matcens();
	reset_palette_add();
	init_thief_for_level();
	init_stuck_objects();
	if (!(Game_mode & GM_MULTI))
		filter_objects_from_level();

	if (!(Game_mode & GM_MULTI) && !cheats.enabled)
		set_highest_level(Current_level_num);
	else
		read_player_file();		//get window sizes
	input_demo_apply_level_player_cfg();

	reset_special_effects();
	init_exploding_walls();

#ifdef __ANDROID__
	if (Game_mode & GM_MULTI_COOP)
		crash_breadcrumb_v("d2 coop init subsystems done player=%d obj=%d",
		                   Player_num,
		                   Player_num >= 0 && Player_num < MAX_PLAYERS
		                       ? Players[Player_num].objnum
		                       : -1);
#endif

#ifdef OGL
	gr_remap_mono_fonts();
#endif


#ifdef NETWORK
	if (Network_rejoined == 1)
	{
#ifdef __ANDROID__
		coop_briefing_disarm_for_rejoin();
#endif
		Network_rejoined = 0;
		StartLevel(1);
	}
	else
#endif
	{
#ifdef __ANDROID__
		if (Game_mode & GM_MULTI_COOP)
			crash_breadcrumb_v("d2 coop StartLevel enter player=%d", Player_num);
#endif
		StartLevel(0);		// Note link to above if!
	}

#ifdef __ANDROID__
	if (Game_mode & GM_MULTI_COOP)
		crash_breadcrumb_v("d2 coop StartLevel done player=%d", Player_num);
#endif

	copy_defaults_to_robot_all();
	init_controlcen_for_level();

	reset_respawnable_bots();

	{
		const int original_homing = homing_compat_original_enabled(
			PlayerCfg.OriginalHoming, Netgame.OriginalHoming,
			Game_mode, GM_MULTI, GM_MULTI_COOP);
		set_homing_update_rate(original_homing ? HOMING_COMPAT_REFERENCE_FPS :
			(Game_mode & GM_MULTI ? Netgame.HomingUpdateRate : HOMING_COMPAT_REFERENCE_FPS),
			original_homing);
	}

	//	Say player can use FLASH cheat to mark path to exit.
	Last_level_path_created = -1;

	// Initialise for palette_restore()
	// Also takes care of nm_draw_background() possibly being called
	if (!((Game_mode & GM_MULTI) && (Newdemo_state != ND_STATE_PLAYBACK)))
		full_palette_save();

	int autodemo_enabled_for_game_mode =
		(!(Game_mode & GM_MULTI) && PlayerCfg.AutoDemoSp) ||
		((Game_mode & GM_MULTI) && PlayerCfg.AutoDemoMp);
	if (autodemo_enabled_for_game_mode && !input_demo_new_level_pending() &&
	    !input_demo_replay_is_loaded() && Newdemo_state == ND_STATE_NORMAL) {
		newdemo_start_recording(1);
	}

	if (!Game_wind)
	{
		game();
	}
#ifdef __ANDROID__
	init_profile.total_us = android_profile_monotonic_us() - init_profile_start_us;
	init_profile.pre_load_us = init_profile_before_load_us - init_profile_start_us;
	init_profile.load_us = init_profile_after_load_us - init_profile_before_load_us;
	init_profile.post_load_us = init_profile.total_us - init_profile.pre_load_us -
	                            init_profile.load_us - init_profile.network_sync_us;
	android_profile_log_level_init("d2", level_num, Current_level_num,
	                               Game_mode, &init_profile);
	if (Game_mode & GM_MULTI_COOP) {
		COOPLOG("StartNewLevelSub ready: game=d2 level=%d player=%d objects=%d game_window=%d",
		        Current_level_num, Player_num, Highest_object_index + 1,
		        Game_wind != NULL);
		crash_breadcrumb_v("d2 coop StartNewLevelSub ready level=%d", Current_level_num);
	}
#endif
}

#ifdef NETWORK
extern char PowerupsInMine[MAX_POWERUP_TYPES], MaxPowerupsAllowed[MAX_POWERUP_TYPES];
#endif
void bash_to_shield (int i,char *s)
{
#ifdef NETWORK
	int type=Objects[i].id;
#endif

#ifdef NETWORK
	PowerupsInMine[type]=MaxPowerupsAllowed[type]=0;
#endif

	Objects[i].id = POW_SHIELD_BOOST;
	Objects[i].rtype.vclip_info.vclip_num = Powerup_info[Objects[i].id].vclip_num;
	Objects[i].rtype.vclip_info.frametime = Vclip[Objects[i].rtype.vclip_info.vclip_num].frame_time;
	Objects[i].size = Powerup_info[POW_SHIELD_BOOST].size;
}


void filter_objects_from_level()
 {
  int i;

  for (i=0;i<=Highest_object_index;i++)
	{
	 if (Objects[i].type==OBJ_POWERUP)
     if (Objects[i].id==POW_FLAG_RED || Objects[i].id==POW_FLAG_BLUE)
	   bash_to_shield (i,"Flag!!!!");
   }

 }

struct {
	int	level_num;
	char	movie_name[FILENAME_LEN];
} intro_movie[] = { 	{ 1,"pla"},
							{ 5,"plb"},
							{ 9,"plc"},
							{13,"pld"},
							{17,"ple"},
							{21,"plf"},
							{24,"plg"}};

#define NUM_INTRO_MOVIES (sizeof(intro_movie) / sizeof(*intro_movie))

/* Movie selection shared with the mission metadata survey */
const char *level_intro_movie_filename(int level)
{
	if (!Current_mission || EMULATING_D1 || !PLAYING_BUILTIN_MISSION || is_SHAREWARE || is_MAC_SHARE || is_D2_OEM)
		return NULL;
	for (unsigned i = 0; i < NUM_INTRO_MOVIES; ++i)
		if (intro_movie[i].level_num == level) return intro_movie[i].movie_name;
	return NULL;
}

const char *endgame_movie_filename(void)
{
	return Current_mission && !EMULATING_D1 && PLAYING_BUILTIN_MISSION ? ENDMOVIE : NULL;
}

extern int robot_movies;	//0 means none, 1 means lowres, 2 means hires
extern int intro_played;	//true if big intro movie played

void ShowLevelIntro(int level_num)
{
	//if shareware, show a briefing?
	if (
#ifdef __ANDROID__
	    !coop_briefing_presenting() &&
#endif
	    input_demo_consume_skip_level_intro()) {
		return;
	}

	if (GameArg.SysInputDemoNoRender)
		return;

	if (!(Game_mode & GM_MULTI)
#ifdef __ANDROID__
	    || coop_briefing_presenting()
#endif
	) {
		int i;

		ubyte save_pal[sizeof(gr_palette)];

		#ifdef __ANDROID__
		if (!PLAYING_BUILTIN_MISSION && !EMULATING_D1)
			xl_briefing_progress_begin();
		#endif
		d1_in_d2_prepare_intro_assets();
		memcpy(save_pal,gr_palette,sizeof(gr_palette));

		if (PLAYING_BUILTIN_MISSION) {

			if (is_SHAREWARE || is_MAC_SHARE)
			{
				if (level_num==1)
					do_briefing_screens (Briefing_text_filename, 1);
			}
			else if (is_D2_OEM)
			{
				if (level_num == 1 && !intro_played)
					do_briefing_screens(Briefing_text_filename, 1);
			}
			else // full version
			{
				for (i=0;i<NUM_INTRO_MOVIES;i++)
				{
					if (intro_movie[i].level_num == level_num)
					{
						Screen_mode = -1;
						PlayMovie(intro_movie[i].movie_name,MOVIE_REQUIRED);
						break;
					}
				}

				do_briefing_screens (Briefing_text_filename,level_num);
			}
		}
		else	//not the built-in mission (maybe d1, too).  check for add-on briefing
		{
			do_briefing_screens(Briefing_text_filename, level_num);
		}

		memcpy(gr_palette,save_pal,sizeof(gr_palette));
		#ifdef __ANDROID__
		xl_briefing_progress_end();
		#endif
	}
}

//	---------------------------------------------------------------------------
//	If starting a level which appears in the Secret_level_table, then set First_secret_visit.
//	Reason: On this level, if player goes to a secret level, he will be going to a different
//	secret level than he's ever been to before.
//	Sets the global First_secret_visit if necessary.  Otherwise leaves it unchanged.
void maybe_set_first_secret_visit(int level_num)
{
	int	i;

	for (i=0; i<N_secret_levels; i++) {
		if (Secret_level_table[i] == level_num) {
			First_secret_visit = 1;
		}
	}
}

//called when the player is starting a new level for normal game model
//	secret_flag if came from a secret level
void StartNewLevel(int level_num)
{
	input_demo_stop_quick_recording_common();
	hide_menus();

	GameTime64 = 0;
	controls_reset_wiggle_phase();
	ThisLevelTime=0;

	if (level_num > 0) {
		maybe_set_first_secret_visit(level_num);
	}

	ShowLevelIntro(level_num);

	#ifdef __ANDROID__
	coop_campaign_note_normal_level(level_num);
	coop_briefing_arm(ShowLevelIntro, level_num);
	#endif
	input_demo_begin_new_level(level_num);
	StartNewLevelSub(level_num, 1, 0 );
	input_demo_end_new_level(level_num);
#ifdef __ANDROID__
	if (net_join_wait_restart()) return;
	coop_briefing_run(ShowLevelIntro, level_num);
	coop_level_restart_note_natural_level(level_num);
#endif

}

struct spawn_point_candidate {
	int start_num;
	fix closest_distance;
	fix cumulative_weight;
};

int spawn_point_sort_func(const void* element1, const void* element2)
{
	const struct spawn_point_candidate* candidate1 = element1;
	const struct spawn_point_candidate* candidate2 = element2;
	return candidate2->closest_distance - candidate1->closest_distance;
}

int choose_multi_spawn_point()
{
	struct spawn_point_candidate candidates[MAX_PLAYERS];

	// Calculate the distance to closest player for each spawn point
	for (int start_num = 0; start_num < NumNetPlayerPositions; start_num++) {
		candidates[start_num].start_num = start_num;
		candidates[start_num].closest_distance = -1;

		for (int i = 0; i < N_players; i++) {
			if ((i != Player_num) && (Objects[Players[i].objnum].type == OBJ_PLAYER)) {
				fix distance;

				// If the start point is visible to this player, use the straight line distance.
				// Also divide it by 2; we want to discourage the selection of spawns within
				// line-of-sight of other players.
				fvi_query fq;
				fq.p0 = &Objects[Players[i].objnum].pos;
				fq.p1 = &Player_init[start_num].pos;
				fq.startseg = Objects[Players[i].objnum].segnum;
				fq.rad = 0x10;
				fq.thisobjnum = Players[i].objnum;
				fq.ignore_obj_list = NULL;
				fq.flags = FQ_TRANSWALL;
				fvi_info hit_data;
				if (find_vector_intersection(&fq, &hit_data) == HIT_NONE) {
					distance = vm_vec_dist(&Objects[Players[i].objnum].pos, &Player_init[start_num].pos) / 2;
				}
				else {
					// Path-find from this player to the start point, and use that distance.
					distance = find_connected_distance(&Objects[Players[i].objnum].pos, Objects[Players[i].objnum].segnum,
						&Player_init[start_num].pos, Player_init[start_num].segnum, -1, WID_FLY_FLAG);
					// find_connected_distance returns -1 if it can't find a path to that location.
					// We used a max_depth of -1 to reduce the chances of that happening, but just
					// in case it still does, treat invalid distances as 1000 (since that's what's
					// written into the FCD cache anyway - we just don't want to call the function
					// twice).
					if (distance < 0) distance = i2f(1000);
				}

				if (distance < candidates[start_num].closest_distance ||
					candidates[start_num].closest_distance < 0)
					candidates[start_num].closest_distance = distance;
			}
		}

		// This usually means there are no other players in the map - just weight them equally
		if (candidates[start_num].closest_distance < 0)
			candidates[start_num].closest_distance = i2f(1000);
	}

	// Sort them in order of descending closest distance...
	qsort(candidates, NumNetPlayerPositions, sizeof(struct spawn_point_candidate), spawn_point_sort_func);
	// Figure out weights for the best half of the candidates
	// (uses closest distance but scaled so they sum to 1, for RNG purposes)
	int num_candidates = NumNetPlayerPositions / 2;
	fix total_cumulative_weight = 0;
	fix weight_adjustment = 0;
	if (num_candidates > 1)
	{
		// This is a little fudge to ensure that the most likely candidate is no more than twice as
        // likely to be chosen as the least likely candidate.
		fix min_closest_distance = candidates[num_candidates - 1].closest_distance;
		fix max_closest_distance = candidates[0].closest_distance;
		if (max_closest_distance > 2 * min_closest_distance) {
			weight_adjustment = max_closest_distance - 2 * min_closest_distance;
		}
	}
	for (int start_num = 0; start_num < num_candidates; start_num++) {
		total_cumulative_weight += candidates[start_num].closest_distance + weight_adjustment;
		candidates[start_num].cumulative_weight = total_cumulative_weight;
	}
	for (int start_num = 0; start_num < num_candidates; start_num++) {
		candidates[start_num].cumulative_weight = fixdiv(candidates[start_num].cumulative_weight, total_cumulative_weight);
		con_printf(CON_VERBOSE, "Start %d: nearest player %.1f, cumulative weight %.3f\n", candidates[start_num].start_num,
			f2fl(candidates[start_num].closest_distance), f2fl(candidates[start_num].cumulative_weight));
	}

	// Now do a weighted random selection from those candidates
	timer_update();
	d_srand((fix)timer_query());
	// F1_0 is 65536; d_rand is 0-32767, so we need to double it
	int result = d_rand() * 2;
	// Figure out where we landed...
	for (int start_num = 0; start_num < num_candidates; start_num++) {
		if (candidates[start_num].cumulative_weight > result ||
			start_num == num_candidates - 1) {
			con_printf(CON_VERBOSE, "Result %.3f: chose start %d\n", f2fl(result), candidates[start_num].start_num);
			return candidates[start_num].start_num;
		}
	}

	// We shouldn't get here... but just return 0 (first start) if we do
	Assert(0);
	return 0;
}

int previewed_spawn_point = 0; 

//initialize the player object position & orientation (at start of game, or new ship)
void InitPlayerPosition(int random_flag)
{
	int NewPlayer=0;

	if (is_observer())
		NewPlayer = 0;
	else if (! ((Game_mode & GM_MULTI) && !(Game_mode&GM_MULTI_COOP)) ) // If not deathmatch
		NewPlayer = Player_num;
#ifdef NETWORK	
	else if ((Game_mode & GM_MULTI) && (Netgame.SpawnStyle == SPAWN_STYLE_PREVIEW) && Dead_player_camera != NULL)
		NewPlayer = previewed_spawn_point; 
#endif	
	else if (random_flag == 1)
	{
		if (Netgame.NewSpawnAlgorithm) {
			NewPlayer = choose_multi_spawn_point();
		}
		else {
			int i, trys=0;
			fix closest_dist = 0x7ffffff, dist;

			timer_update();
			d_srand((fix)timer_query());
			do {
				trys++;
				NewPlayer = d_rand() % NumNetPlayerPositions;

				closest_dist = 0x7fffffff;

				for (i=0; i<N_players; i++ )	{
					if ( (i!=Player_num) && (Objects[Players[i].objnum].type == OBJ_PLAYER) )	{
						dist = find_connected_distance(&Objects[Players[i].objnum].pos, Objects[Players[i].objnum].segnum, &Player_init[NewPlayer].pos, Player_init[NewPlayer].segnum, 15, WID_FLY_FLAG ); // Used to be 5, search up to 15 segments
						if ( (dist < closest_dist) && (dist >= 0) )	{
							closest_dist = dist;
						}
					}
				}

			} while ( (closest_dist<i2f(15*20)) && (trys<MAX_PLAYERS*2) );
		}
	}
	else {
		// If deathmatch and not random, positions were already determined by sync packet
		reset_player_object();
		reset_cruise();
		return;
	}
	Assert(NewPlayer >= 0);
	Assert(NewPlayer < NumNetPlayerPositions);
	ConsoleObject->pos = Player_init[NewPlayer].pos;
	ConsoleObject->orient = Player_init[NewPlayer].orient;
#ifdef NETWORK	
	if ((Game_mode & GM_MULTI) && (Netgame.SpawnStyle == SPAWN_STYLE_PREVIEW) && Dead_player_camera != NULL) {
		ConsoleObject->orient = Dead_player_camera->orient;  
		Dead_player_camera = NULL; 
	}

	if (is_observer()) {
		ConsoleObject->pos = Objects[Players[Current_obs_player].objnum].pos;
		ConsoleObject->orient = Objects[Players[Current_obs_player].objnum].orient;
		obj_relink_all();
	} else
#endif
		obj_relink(ConsoleObject-Objects,Player_init[NewPlayer].segnum);
#ifdef DXX_XL_RUNTIME
	xl_spawn_apply(NewPlayer, ConsoleObject-Objects);
#endif
	reset_player_object();
	reset_cruise();
}

//	-----------------------------------------------------------------------------------------------------
//	Initialize default parameters for one robot, copying from Robot_info to *objp.
//	What about setting size!?  Where does that come from?
void copy_defaults_to_robot(object *objp)
{
	robot_info	*robptr;
	int			objid;

	Assert(objp->type == OBJ_ROBOT);
	objid = objp->id;
	Assert(objid < N_robot_types);

	robptr = &Robot_info[objid];

	//	Boost shield for Thief and Buddy based on level.
	objp->shields = robptr->strength;

	if ((robptr->thief) || (robptr->companion)) {
		objp->shields = d2_thief_or_companion_health_maximum(
		    robptr->strength, Current_level_num, Difficulty_level,
		    robptr->companion);
	} else if (robptr->boss_flag) { // MK, 01/16/95, make boss shields lower on lower diff levels.
		objp->shields = boss_health_maximum_for_difficulty(
		    robptr->strength, Difficulty_level);
	}
}

//	-----------------------------------------------------------------------------------------------------
//	Copy all values from the robot info structure to all instances of robots.
//	This allows us to change bitmaps.tbl and have these changes manifested in existing robots.
//	This function should be called at level load time.
void copy_defaults_to_robot_all()
{
	int	i;

	for (i=0; i<=Highest_object_index; i++)
		if (Objects[i].type == OBJ_ROBOT)
			copy_defaults_to_robot(&Objects[i]);

}

extern void clear_stuck_objects(void);

//	-----------------------------------------------------------------------------------------------------
//called when the player is starting a level (new game or new ship)
void StartLevel(int random_flag)
{
	Assert(!Player_is_dead);

	InitPlayerPosition(random_flag);

	verify_console_object();

	ConsoleObject->control_type	= CT_FLYING;
	ConsoleObject->movement_type	= MT_PHYSICS;

	// create_player_appearance_effect(ConsoleObject);
	Do_appearance_effect = 1;

	if (Game_mode & GM_MULTI)
	{
		if ((Game_mode & GM_MULTI_COOP) || (Game_mode & GM_MULTI_ROBOTS))
			multi_send_score();
	 	multi_send_reappear();
		multi_do_protocol_frame(1, 1);
	}
	else // in Singleplayer, after we died ...
	{
		disable_matcens(); // ... disable matcens and ...
		clear_transient_objects(0); // ... clear all transient objects.
		clear_stuck_objects(); // and stuck ones.
	}

	ai_reset_all_paths();
	ai_init_boss_for_ship();

	reset_rear_view();
	Auto_fire_fusion_cannon_time = 0;
	Fusion_charge = 0;
}
