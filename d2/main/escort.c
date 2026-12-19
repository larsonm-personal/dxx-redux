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
 * Escort robot behavior.
 *
 */

#include <stdio.h>		// for printf()
#include <stdlib.h>		// for rand() and qsort()
#include <string.h>		// for memset()

#include "window.h"
#include "inferno.h"
#include "console.h"
#include "fix.h"
#include "vecmat.h"
#include "gr.h"
#include "3d.h"
#include "palette.h"
#include "timer.h"

#include "object.h"
#include "dxxerror.h"
#include "ai.h"
#include "robot.h"
#include "fvi.h"
#include "physics.h"
#include "wall.h"
#include "player.h"
#include "fireball.h"
#include "game.h"
#include "powerup.h"
#include "cntrlcen.h"
#include "gauges.h"
#include "key.h"
#include "fuelcen.h"
#include "sounds.h"
#include "screens.h"
#include "text.h"
#include "gamefont.h"
#include "newmenu.h"
#include "playsave.h"
#include "gameseq.h"
#include "automap.h"
#include "laser.h"
#include "escort.h"
#include "guidebot_save_io.h"
#include "guidebot_escort_state.h"
#include "thief_network_policy.h"
#include "escort_exit_policy.h"
#include "escort_goal_policy.h"
#include "escort_owner_policy.h"
#include "guidebot_route_internal.h"
#include "secretarea.h"
#include "collide.h"
#include "maths.h"
#include "switch.h"
#include "input_demo_hooks.h"
#include "input_demo_recorder.h"
#include "input_demo_replay.h"
#ifdef DXX_XL_RUNTIME
#include "robot_disarm.h"
#endif

#ifdef NETWORK
#include "multi.h"
#include "multibot.h"
#endif

#ifdef __ANDROID__
#include <android/log.h>
#include "android_log.h"
#include "android_menu_scale.h"
#include "coop/coop_powerup_duplication.h"
#include "endlevel.h"
#define ESCORT_DIAG(fmt, ...) __android_log_print(ANDROID_LOG_INFO, "DXX-ESCORT", fmt, ##__VA_ARGS__)
#define ANDROID_JOY_BUTTON_A 0
#define ANDROID_JOY_BUTTON_B 1
#define ANDROID_DPAD_UP_BUTTON 22
#define ANDROID_DPAD_DOWN_BUTTON 23
#define ANDROID_DPAD_LEFT_BUTTON 24
#define ANDROID_DPAD_RIGHT_BUTTON 25
#else
#define ESCORT_DIAG(fmt, ...) ((void)0)
#ifdef DXX_GUIDEBOT_LIVE_ESCORT
#define DLOG_GUIDEBOT 0
#define DLOG_GAME 0
#define debug_log(...) ((void)0)
#endif
#endif

#ifdef EDITOR
#include "editor/editor.h"
#endif

void say_escort_goal(int goal_num);
struct escort_menu;
static void show_escort_menu(struct escort_menu *menu);
extern fix64 Buddy_last_seen_player, Buddy_last_player_path_created;

static const char *const Escort_goal_text[MAX_ESCORT_GOALS] = {
	"BLUE KEY",
	"YELLOW KEY",
	"RED KEY",
	"REACTOR",
	"EXIT",
	"ENERGY",
	"ENERGYCEN",
	"SHIELD",
	"POWERUP",
	"ROBOT",
	"HOSTAGES",
	"SPEW",
	"SCRAM",
	"EXIT",
	"BOSS",
	"MARKER 1",
	"MARKER 2",
	"MARKER 3",
	"MARKER 4",
	"MARKER 5",
	"MARKER 6",
	"MARKER 7",
	"MARKER 8",
	"MARKER 9",
	"SECRET",
	"PLAYER SHIP",
// -- too much work -- 	"KAMIKAZE  "
};

int	Max_escort_length = 200;
int	Escort_kill_object = -1;
ubyte Stolen_items[MAX_STOLEN_ITEMS];
int	Stolen_item_index;
fix64	Escort_last_path_created = 0;
int	Escort_goal_object = ESCORT_GOAL_UNSPECIFIED, Escort_special_goal = -1, Escort_goal_index = -1, Buddy_messages_suppressed = 0;
static int Escort_goal_secret_seg = -1;
static int Escort_goal_secret_side = -1;

fix64	Buddy_sorry_time;
int	Buddy_objnum, Buddy_allowed_to_talk;
int	Looking_for_marker;
int	Last_buddy_key;
#ifdef NETWORK
int	Escort_owner_player = -1;
static unsigned int Escort_owner_generation;
static unsigned int Escort_spawn_generation;
static int Escort_pending_docked;
static int Escort_cage_releaser = -1;
static int Escort_network_target_mode;
static void escort_apply_multiplayer_owner(int new_owner, int target_mode);
static int escort_owner_candidate_eligible(int pnum);
static void escort_request_docked_state(int docked);
static void escort_request_spawn(void);
#endif

fix64	Last_buddy_message_time;

#define ESCORT_KEY_FLAGS (PLAYER_FLAGS_BLUE_KEY | PLAYER_FLAGS_GOLD_KEY | PLAYER_FLAGS_RED_KEY)

int escort_is_companion_object(int objnum)
{
	if (objnum < 0 || objnum > Highest_object_index)
		return 0;
	if (Objects[objnum].type != OBJ_ROBOT)
		return 0;
	return Robot_info[Objects[objnum].id].companion;
}

static int escort_find_companion_object(void)
{
	int i;

	for (i = 0; i <= Highest_object_index; i++)
		if (escort_is_companion_object(i))
			return i;

	return -1;
}

static int escort_is_docked_object(int objnum)
{
	if (objnum < 0 || objnum > Highest_object_index)
		return 0;
	return Objects[objnum].type == OBJ_GHOST &&
	       Objects[objnum].control_type == CT_NONE &&
	       Objects[objnum].movement_type == MT_NONE &&
	       Objects[objnum].render_type == RT_NONE &&
	       Objects[objnum].id < N_robot_types &&
	       Robot_info[Objects[objnum].id].companion;
}

static int escort_find_docked_object(void)
{
	int i;

	for (i = 0; i <= Highest_object_index; i++)
		if (escort_is_docked_object(i))
			return i;
	return -1;
}

static int escort_refresh_buddy_objnum(void)
{
	if (escort_is_docked_object(Buddy_objnum))
		return 0;
	if (!escort_is_companion_object(Buddy_objnum))
		Buddy_objnum = escort_find_companion_object();
	return Buddy_objnum != -1;
}

int ok_for_buddy_to_talk(void);
#include "guidebot_goal_message_impl.h"

int escort_buddy_is_docked(void)
{
	int docked_objnum;

	if (escort_is_companion_object(Buddy_objnum))
		return 0;
	if (escort_is_docked_object(Buddy_objnum))
		return 1;
	docked_objnum = escort_find_docked_object();
	if (docked_objnum == -1)
		return 0;
	Buddy_objnum = docked_objnum;
	return 1;
}

int escort_buddy_is_active(void)
{
	if (!escort_is_companion_object(Buddy_objnum))
		return 0;
	return Objects[Buddy_objnum].shields >= 0 &&
	       !(Objects[Buddy_objnum].flags & (OF_EXPLODING | OF_SHOULD_BE_DEAD));
}

static int escort_goal_command_allowed(void);
static int escort_key_owner_player(void);
static void escort_clear_secret_goal(void);
int find_exit_segment(void);
#define STOLEN_ITEM_NONE 255
#define STOLEN_ITEM_PROXIMITY_MINE 254
#define STOLEN_ITEM_SMART_MINE 253

#if MAX_STOLEN_ITEMS != INPUT_DEMO_CHECKPOINT_STOLEN_ITEM_COUNT
#error Input demo stolen-item capacity must match the engine capacity
#endif

static int thief_stolen_item_index_is_valid(int index)
{
	return index >= 0 && index < MAX_STOLEN_ITEMS;
}

static int thief_full_drop_enabled(void)
{
#ifdef NETWORK
	return (Game_mode & GM_MULTI) && Netgame.FullDeathSpew;
#else
	return 0;
#endif
}

static int thief_find_stolen_item_slot(void)
{
	int i;

	if (!thief_stolen_item_index_is_valid(Stolen_item_index))
		return -1;

	if (!thief_full_drop_enabled())
		return Stolen_item_index;

	for (i=0; i<MAX_STOLEN_ITEMS; i++) {
		int slot = (Stolen_item_index+i) % MAX_STOLEN_ITEMS;
		if (Stolen_items[slot] == STOLEN_ITEM_NONE)
			return slot;
	}
	for (i=0; i<MAX_STOLEN_ITEMS; i++) {
		int slot = (Stolen_item_index+i) % MAX_STOLEN_ITEMS;
		if ((Stolen_items[slot] == POW_SHIELD_BOOST) || (Stolen_items[slot] == POW_ENERGY))
			return slot;
	}

	return -1;
}

static int thief_store_stolen_item(ubyte item)
{
	int slot = thief_find_stolen_item_slot();

	if (slot < 0)
		return 0;

	Stolen_items[slot] = item;
	Stolen_item_index = slot;
	return 1;
}


static void thief_drop_stolen_mine(object *objp, int weapon_id)
{
	int newseg;
	vms_vector randvec, tvec;

	make_random_vector(&randvec);
	vm_vec_add(&tvec, &objp->pos, &randvec);
	newseg = find_point_seg(&tvec, objp->segnum);
	if (newseg == -1) {
		tvec = objp->pos;
		newseg = objp->segnum;
	}
	Laser_create_new(&randvec, &tvec, newseg, objp - Objects, weapon_id, 0);
}

void init_buddy_for_level(void)
{
	escort_goal_message_reset();
	input_demo_reset_escort_state_probes();

	Buddy_allowed_to_talk = 0;
	Buddy_objnum = -1;
	Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
	Escort_special_goal = -1;
	Escort_goal_index = -1;
	Escort_goal_secret_seg = -1;
	Escort_goal_secret_side = -1;
	// New levels start a new game clock; discard the previous mine's path timers
	Buddy_last_seen_player = GameTime64;
	Buddy_last_player_path_created = GameTime64;
	Escort_last_path_created = GameTime64;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	escort_route_init_level();
#endif
	Buddy_messages_suppressed = 0;
#ifdef NETWORK
	Escort_owner_player = -1;
	Escort_owner_generation = 0;
	Escort_spawn_generation = 0;
	Escort_pending_docked = 0;
	Escort_cage_releaser = -1;
	Escort_network_target_mode = 0;
#endif

	Buddy_objnum = escort_find_companion_object();
	if (Buddy_objnum == -1)
		Buddy_objnum = escort_find_docked_object();

	Buddy_sorry_time = -F1_0;

	Looking_for_marker = -1;
	Last_buddy_key = -1;
}

static object *escort_docking_ship(void)
{
#ifdef NETWORK
	if ((Game_mode & GM_MULTI_COOP) &&
	    Escort_owner_player >= 0 && Escort_owner_player < MAX_PLAYERS &&
	    Players[Escort_owner_player].connected == CONNECT_PLAYING) {
		int objnum = Players[Escort_owner_player].objnum;
		if (objnum >= 0 && objnum <= Highest_object_index)
			return &Objects[objnum];
	}
#endif
	return ConsoleObject;
}

static void escort_apply_docked_state(int docked)
{
	object *buddy_objp;
	object *ship_objp = escort_docking_ship();

	if (!ship_objp)
		return;
	if (docked) {
		if (!escort_refresh_buddy_objnum())
			return;
	} else if (!escort_buddy_is_docked()) {
		return;
	}

	buddy_objp = &Objects[Buddy_objnum];
	buddy_objp->last_pos = ship_objp->pos;
	buddy_objp->pos = ship_objp->pos;
	buddy_objp->orient = ship_objp->orient;
	obj_relink(Buddy_objnum, ship_objp->segnum);
	vm_vec_zero(&buddy_objp->mtype.phys_info.velocity);
	vm_vec_zero(&buddy_objp->mtype.phys_info.thrust);
	vm_vec_zero(&buddy_objp->mtype.phys_info.rotvel);
	vm_vec_zero(&buddy_objp->mtype.phys_info.rotthrust);

	Escort_special_goal = -1;
	Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
	Escort_goal_index = -1;
	escort_clear_secret_goal();
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	escort_route_clear_goal();
	escort_route_note_replan(docked ? "guidebot_docked" : "guidebot_deployed");
#endif

	if (docked) {
		Buddy_allowed_to_talk = 0;
#ifdef NETWORK
		if (Game_mode & GM_MULTI_COOP) {
			multi_delete_controlled_robot(Buddy_objnum);
			buddy_objp->ctype.ai_info.REMOTE_OWNER = -1;
			buddy_objp->ctype.ai_info.REMOTE_SLOT_NUM = 0;
		}
#endif
		buddy_objp->type = OBJ_GHOST;
		buddy_objp->control_type = CT_NONE;
		buddy_objp->movement_type = MT_NONE;
		buddy_objp->render_type = RT_NONE;
	} else {
		buddy_objp->type = OBJ_ROBOT;
		buddy_objp->control_type = CT_AI;
		buddy_objp->movement_type = MT_PHYSICS;
		buddy_objp->render_type = RT_POLYOBJ;
		buddy_objp->rtype.pobj_info.model_num = Robot_info[buddy_objp->id].model_num;
		buddy_objp->rtype.pobj_info.subobj_flags = 0;
		buddy_objp->rtype.pobj_info.alt_textures = 0;
		buddy_objp->size = Polygon_models[buddy_objp->rtype.pobj_info.model_num].rad;
		buddy_objp->mtype.phys_info.mass = Robot_info[buddy_objp->id].mass;
		buddy_objp->mtype.phys_info.drag = Robot_info[buddy_objp->id].drag;
		buddy_objp->mtype.phys_info.flags = PF_LEVELLING;
		init_ai_object(Buddy_objnum, Robot_info[buddy_objp->id].behavior, -1);
		Buddy_allowed_to_talk = 1;
		Buddy_last_seen_player = GameTime64;
		Buddy_last_player_path_created = GameTime64;
		Escort_last_path_created = GameTime64;
#ifdef NETWORK
		if (Game_mode & GM_MULTI_COOP)
			multi_restore_companion_robot_control(Buddy_objnum, Escort_owner_player);
#endif
	}
}

void escort_spawn_at_player(void)
{
	object *buddy_objp;
	int old_buddy_objnum = Buddy_objnum;

	if (Game_mode & GM_MULTI) {
#ifdef NETWORK
		if (!(Game_mode & GM_MULTI_COOP)) {
			HUD_init_message_literal(HM_DEFAULT, "No Guide-Bot in Multiplayer!");
			return;
		}
		if (Escort_owner_player != -1 && Escort_owner_player != Player_num) {
			HUD_init_message_literal(HM_DEFAULT, "Guide-Bot is controlled by another player");
			return;
		}
#else
		HUD_init_message_literal(HM_DEFAULT, "No Guide-Bot in Multiplayer!");
		return;
#endif
	}

	if (escort_buddy_is_docked()) {
#ifdef NETWORK
		if (Game_mode & GM_MULTI_COOP) {
			escort_request_docked_state(0);
			return;
		}
#endif
		escort_apply_docked_state(0);
		HUD_init_message(HM_DEFAULT, "%s deployed", PlayerCfg.GuidebotName);
		return;
	}

	if (!escort_refresh_buddy_objnum()) {
#ifdef NETWORK
		if (Game_mode & GM_MULTI_COOP) {
			escort_request_spawn();
			return;
		}
#endif
		create_buddy_bot();
		Buddy_objnum = escort_find_companion_object();
		if (Buddy_objnum == -1) {
			HUD_init_message_literal(HM_DEFAULT, "No Guide-Bot type available");
			return;
		}
	}

	buddy_objp = &Objects[Buddy_objnum];
	buddy_objp->last_pos = ConsoleObject->pos;
	buddy_objp->pos = ConsoleObject->pos;
	buddy_objp->orient = ConsoleObject->orient;
	obj_relink(Buddy_objnum, ConsoleObject->segnum);
	vm_vec_zero(&buddy_objp->mtype.phys_info.velocity);
	vm_vec_zero(&buddy_objp->mtype.phys_info.thrust);
	vm_vec_zero(&buddy_objp->mtype.phys_info.rotvel);
	vm_vec_zero(&buddy_objp->mtype.phys_info.rotthrust);
	init_ai_object(Buddy_objnum, buddy_objp->ctype.ai_info.behavior, -1);
	Buddy_allowed_to_talk = 1;
	Buddy_last_seen_player = GameTime64;
	Buddy_last_player_path_created = GameTime64;
	Escort_last_path_created = GameTime64;
	Escort_special_goal = -1;
	Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
	Escort_goal_index = -1;
	Escort_goal_secret_seg = -1;
	Escort_goal_secret_side = -1;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_END_OF_LEVEL);
	escort_route_clear_goal();
	escort_route_note_replan("guidebot_spawned");
#endif
#ifdef NETWORK
	if (Game_mode & GM_MULTI_COOP) {
		int requested_owner = Player_num;

		if (multi_i_am_master() && !escort_owner_candidate_eligible(requested_owner)) {
			for (requested_owner = 0; requested_owner < N_players; ++requested_owner)
				if (escort_owner_candidate_eligible(requested_owner))
					break;
			if (requested_owner >= N_players)
				requested_owner = -1;
		}
		multi_send_escort_owner(requested_owner);
	}
#endif
	HUD_init_message(HM_DEFAULT, old_buddy_objnum == -1 ? "%s deployed" : "%s released", PlayerCfg.GuidebotName);
}

static int escort_try_warp_position(object *buddy_objp, const vms_vector *candidate, int start_seg, vms_vector *warp_pos, int *warp_segnum)
{
	int candidate_segnum;
	int old_segnum;
	vms_vector old_pos;

	candidate_segnum = find_point_seg(candidate, start_seg);
	if (candidate_segnum < 0)
		return 0;

	old_pos = buddy_objp->pos;
	old_segnum = buddy_objp->segnum;
	buddy_objp->pos = *candidate;
	buddy_objp->segnum = candidate_segnum;
	if (object_intersects_wall(buddy_objp)) {
		buddy_objp->pos = old_pos;
		buddy_objp->segnum = old_segnum;
		return 0;
	}

	buddy_objp->pos = old_pos;
	buddy_objp->segnum = old_segnum;
	*warp_pos = *candidate;
	*warp_segnum = candidate_segnum;
	return 1;
}

static int escort_try_warp_offset(object *buddy_objp, const vms_vector *dir, fix offset, vms_vector *warp_pos, int *warp_segnum)
{
	vms_vector candidate;

	vm_vec_scale_add(&candidate, &ConsoleObject->pos, dir, offset);
	return escort_try_warp_position(buddy_objp, &candidate, ConsoleObject->segnum, warp_pos, warp_segnum);
}

static int escort_find_warp_to_player_position(object *buddy_objp, vms_vector *warp_pos, int *warp_segnum)
{
	fix offset;
	vms_vector candidate;

	offset = ConsoleObject->size + buddy_objp->size + F1_0 / 2;
	if (escort_try_warp_offset(buddy_objp, &ConsoleObject->orient.fvec, -offset, warp_pos, warp_segnum))
		return 1;
	if (escort_try_warp_offset(buddy_objp, &ConsoleObject->orient.rvec, offset, warp_pos, warp_segnum))
		return 1;
	if (escort_try_warp_offset(buddy_objp, &ConsoleObject->orient.rvec, -offset, warp_pos, warp_segnum))
		return 1;
	if (escort_try_warp_offset(buddy_objp, &ConsoleObject->orient.uvec, offset, warp_pos, warp_segnum))
		return 1;
	if (escort_try_warp_offset(buddy_objp, &ConsoleObject->orient.uvec, -offset, warp_pos, warp_segnum))
		return 1;
	if (escort_try_warp_offset(buddy_objp, &ConsoleObject->orient.fvec, offset, warp_pos, warp_segnum))
		return 1;

	compute_segment_center(&candidate, &Segments[ConsoleObject->segnum]);
	if (escort_try_warp_position(buddy_objp, &candidate, ConsoleObject->segnum, warp_pos, warp_segnum))
		return 1;

	candidate = ConsoleObject->pos;
	return escort_try_warp_position(buddy_objp, &candidate, ConsoleObject->segnum, warp_pos, warp_segnum);
}

void escort_warp_to_player(void)
{
	object *buddy_objp;
	vms_vector warp_pos;
	int warp_segnum;
#ifdef NETWORK
	sbyte remote_owner;
#endif

	if (!ConsoleObject)
		return;

	if (Game_mode & GM_MULTI) {
#ifdef NETWORK
		if (!(Game_mode & GM_MULTI_COOP)) {
			HUD_init_message_literal(HM_DEFAULT, "No Guide-Bot in Multiplayer!");
			return;
		}
		if (Escort_owner_player != -1 && Escort_owner_player != Player_num) {
			HUD_init_message_literal(HM_DEFAULT, "Guide-Bot is controlled by another player");
			return;
		}
#else
		HUD_init_message_literal(HM_DEFAULT, "No Guide-Bot in Multiplayer!");
		return;
#endif
	}

	if (!escort_refresh_buddy_objnum()) {
		HUD_init_message_literal(HM_DEFAULT, "No Guide-Bot in mine.");
		return;
	}
	if (!escort_goal_command_allowed())
		return;

	buddy_objp = &Objects[Buddy_objnum];
#ifdef NETWORK
	if ((Game_mode & GM_MULTI_COOP) && Escort_owner_player == -1) {
		multi_send_escort_owner(Player_num);
	}
	if ((Game_mode & GM_MULTI_COOP) && Escort_owner_player != Player_num) {
		HUD_init_message_literal(HM_DEFAULT, "Guide-Bot control requested");
		return;
	}
#endif

	if (!escort_find_warp_to_player_position(buddy_objp, &warp_pos, &warp_segnum)) {
		HUD_init_message(HM_DEFAULT, "No clear space to warp %s", PlayerCfg.GuidebotName);
		return;
	}

#ifdef NETWORK
	remote_owner = buddy_objp->ctype.ai_info.REMOTE_OWNER;
#endif
	buddy_objp->last_pos = warp_pos;
	buddy_objp->pos = warp_pos;
	buddy_objp->orient = ConsoleObject->orient;
	obj_relink(Buddy_objnum, warp_segnum);
	vm_vec_zero(&buddy_objp->mtype.phys_info.velocity);
	vm_vec_zero(&buddy_objp->mtype.phys_info.thrust);
	vm_vec_zero(&buddy_objp->mtype.phys_info.rotvel);
	vm_vec_zero(&buddy_objp->mtype.phys_info.rotthrust);
	init_ai_object(Buddy_objnum, buddy_objp->ctype.ai_info.behavior, -1);
#ifdef NETWORK
	buddy_objp->ctype.ai_info.REMOTE_OWNER = remote_owner;
#endif
	buddy_objp->ctype.ai_info.hide_index = -1;
	buddy_objp->ctype.ai_info.path_length = 0;
	buddy_objp->ctype.ai_info.cur_path_index = 0;
	Ai_local_info[Buddy_objnum].mode = AIM_GOTO_PLAYER;
	Buddy_allowed_to_talk = 1;
	Buddy_last_seen_player = GameTime64;
	Buddy_last_player_path_created = GameTime64 - F1_0 * 2;
	Escort_last_path_created = GameTime64 - F1_0 * 2;
	HUD_init_message(HM_DEFAULT, "%s warped to you", PlayerCfg.GuidebotName);
}

void escort_recall_to_ship(void)
{
	object *buddy_objp;
	ai_static *aip;
	ai_local *ailp;

#ifdef NETWORK
	if ((Game_mode & GM_MULTI_COOP) && Escort_owner_player != Player_num) {
		HUD_init_message_literal(HM_DEFAULT, "Guide-Bot is controlled by another player");
		return;
	}
#endif
	if (!escort_goal_command_allowed())
		return;

	buddy_objp = &Objects[Buddy_objnum];
	aip = &buddy_objp->ctype.ai_info;
	ailp = &Ai_local_info[Buddy_objnum];
	Escort_special_goal = ESCORT_GOAL_RECALL;
	Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
	Escort_goal_index = -1;
	escort_clear_secret_goal();
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	escort_route_clear_goal();
	escort_route_note_replan("recall_to_ship");
#endif
	aip->hide_index = -1;
	aip->path_length = 0;
	aip->cur_path_index = 0;
	ailp->mode = AIM_GOTO_PLAYER;
	Escort_last_path_created = 0;
	Last_buddy_message_time = 0;
	buddy_goal_message("Returning to your ship.");
}

//	-----------------------------------------------------------------------------
//	See if segment from curseg through sidenum is reachable.
//	Return true if it is reachable, else return false.
int segment_is_reachable(int curseg, int sidenum)
{
	int		wall_num, rval;
	segment	*segp = &Segments[curseg];

	if (!IS_CHILD(segp->children[sidenum]))
		return 0;

	wall_num = segp->sides[sidenum].wall_num;

	//	If no wall, then it is reachable
	if (wall_num == -1)
		return 1;

	rval = ai_door_is_openable(NULL, segp, sidenum);

	return rval;

// -- MK, 10/17/95 -- 
// -- MK, 10/17/95 -- 	//	Hmm, a closed wall.  I think this mean not reachable.
// -- MK, 10/17/95 -- 	if (Walls[wall_num].type == WALL_CLOSED)
// -- MK, 10/17/95 -- 		return 0;
// -- MK, 10/17/95 -- 
// -- MK, 10/17/95 -- 	if (Walls[wall_num].type == WALL_DOOR) {
// -- MK, 10/17/95 -- 		if (Walls[wall_num].keys == KEY_NONE) {
// -- MK, 10/17/95 -- 			return 1;		//	@MK, 10/17/95: Be consistent with ai_door_is_openable
// -- MK, 10/17/95 -- // -- 			if (Walls[wall_num].flags & WALL_DOOR_LOCKED)
// -- MK, 10/17/95 -- // -- 				return 0;
// -- MK, 10/17/95 -- // -- 			else
// -- MK, 10/17/95 -- // -- 				return 1;
// -- MK, 10/17/95 -- 		} else if (Walls[wall_num].keys == KEY_BLUE)
// -- MK, 10/17/95 -- 			return (Players[Player_num].flags & PLAYER_FLAGS_BLUE_KEY);
// -- MK, 10/17/95 -- 		else if (Walls[wall_num].keys == KEY_GOLD)
// -- MK, 10/17/95 -- 			return (Players[Player_num].flags & PLAYER_FLAGS_GOLD_KEY);
// -- MK, 10/17/95 -- 		else if (Walls[wall_num].keys == KEY_RED)
// -- MK, 10/17/95 -- 			return (Players[Player_num].flags & PLAYER_FLAGS_RED_KEY);
// -- MK, 10/17/95 -- 		else
// -- MK, 10/17/95 -- 			Int3();	//	Impossible!  Doesn't have no key, but doesn't have any key!
// -- MK, 10/17/95 -- 	} else
// -- MK, 10/17/95 -- 		return 1;
// -- MK, 10/17/95 -- 
// -- MK, 10/17/95 -- 	Int3();	//	Hmm, thought 'if' above had to return!
// -- MK, 10/17/95 -- 	return 0;

}

//	-----------------------------------------------------------------------------
//	Create a breadth-first list of segments reachable from current segment.
//	max_segs is maximum number of segments to search.  Use MAX_SEGMENTS to search all.
//	On exit, *length <= max_segs.
//	Input:
//		start_seg
//	Output:
//		bfs_list:	array of shorts, each reachable segment.  Includes start segment.
//		length:		number of elements in bfs_list
static void escort_build_bfs_list(int start_seg, short bfs_list[], int *length, int max_segs, int direct_object)
{
	int	head, tail;
	int layer_end = 1, depth = 0;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	guidebot_shaft_list passages = { 0 };
#endif
	sbyte   visited[MAX_SEGMENTS];

	for (unsigned s=0; s<sizeof(visited)/sizeof(visited[0]); s++)
		visited[s] = 0;

	head = 0;
	tail = 0;

	bfs_list[head++] = start_seg;
	visited[start_seg] = 1;

	while ((head != tail) && (head < max_segs)) {
		int		i;
		int		curseg;
		segment	*cursegp;

		/* The path queue stops at the first insertion at max depth.
		 * A target in the preceding layer might not be dequeued yet.
		 * Leave that layer and longer trips to the indexed search */
		if (direct_object && tail == layer_end) {
			layer_end = head;
			if (++depth + 2 >= Max_escort_length)
				break;
		}
		curseg = bfs_list[tail++];
		cursegp = &Segments[curseg];

		for (i=0; i<MAX_SIDES_PER_SEGMENT; i++) {
			int	connected_seg;

			connected_seg = cursegp->children[i];

			if (IS_CHILD(connected_seg) && (visited[connected_seg] == 0)) {
				/* The companion can plan through a blastable wall, but
				 * the player still needs the instruction to open it. */
				if (direct_object) {
					const int w = cursegp->sides[i].wall_num;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
					if (escort_route_direct_side_blocked(&passages, curseg, i))
						continue;
#endif
					if (w >= 0 && w < Num_walls && Walls[w].type == WALL_BLASTABLE && !(Walls[w].flags & WALL_BLASTED))
						continue;
				}
				if (segment_is_reachable(curseg, i)) {
					bfs_list[head++] = connected_seg;
					if (head >= max_segs)
						break;
					visited[connected_seg] = 1;
					Assert(head < MAX_SEGMENTS);
				}
			}
		}
	}

	*length = head;
	
}

void create_bfs_list(int start_seg, short bfs_list[], int *length, int max_segs)
{
	escort_build_bfs_list(start_seg, bfs_list, length, max_segs, 0);
}

#ifdef NETWORK
void escort_note_cage_wall_destroyed(int segnum, int side, int playernum)
{
	int buddy_seg, other_seg, i;
	if (!(Game_mode & GM_MULTI_COOP) || Escort_owner_player != -1 ||
	    Buddy_allowed_to_talk || !escort_owner_candidate_eligible(playernum) ||
	    segnum < 0 || segnum > Highest_segment_index || side < 0 || side >= MAX_SIDES_PER_SEGMENT ||
	    !escort_refresh_buddy_objnum())
		return;
	buddy_seg = Objects[Buddy_objnum].segnum;
	other_seg = Segments[segnum].children[side];
	if (buddy_seg < 0 || buddy_seg > Highest_segment_index)
		return;
	/* Match the same cage and adjacent segments checked by ok_for_buddy_to_talk */
	for (i = -1; i < MAX_SIDES_PER_SEGMENT; ++i) {
		int cage_seg = i < 0 ? buddy_seg : Segments[buddy_seg].children[i];
		if (IS_CHILD(cage_seg) && (cage_seg == segnum || cage_seg == other_seg)) {
			Escort_cage_releaser = playernum;
#ifdef __ANDROID__
			debug_log(DLOG_GUIDEBOT, "cage wall destroyed: segment=%d side=%d releaser=%d", segnum, side, playernum);
#endif
			return;
		}
	}
}
#endif

//	-----------------------------------------------------------------------------
//	Return true if ok for buddy to talk, else return false.
//	Buddy is allowed to talk if the segment he is in does not contain a blastable wall that has not been blasted
//	AND he has never yet, since being initialized for level, been allowed to talk.
int ok_for_buddy_to_talk(void)
{
	int		i;
	segment	*segp;

	if (escort_buddy_is_docked())
		return 0;
	if (!escort_refresh_buddy_objnum())
		return 0;

	if (Buddy_allowed_to_talk)
		return 1;

	segp = &Segments[Objects[Buddy_objnum].segnum];

	for (i=0; i<MAX_SIDES_PER_SEGMENT; i++) {
		int	wall_num = segp->sides[i].wall_num;

		if (wall_num != -1) {
			if ((Walls[wall_num].type == WALL_BLASTABLE) && !(Walls[wall_num].flags & WALL_BLASTED))
				return 0;
		}

		//	Check one level deeper.
		if (IS_CHILD(segp->children[i])) {
			int		j;
			segment	*csegp = &Segments[segp->children[i]];

			for (j=0; j<MAX_SIDES_PER_SEGMENT; j++) {
				int	wall2 = csegp->sides[j].wall_num;

				if (wall2 != -1) {
					if ((Walls[wall2].type == WALL_BLASTABLE) && !(Walls[wall2].flags & WALL_BLASTED))
						return 0;
				}
			}
		}
	}

	Buddy_allowed_to_talk = 1;
#if defined(__ANDROID__) && defined(NETWORK)
	if (Game_mode & GM_MULTI_COOP)
		COOPLOG("guidebot cage release detected: obj=%d seg=%d player=%d owner=%d",
		        Buddy_objnum, Objects[Buddy_objnum].segnum, Player_num,
		        Escort_owner_player);
#endif

#ifdef NETWORK
	/* android port: only the master simulates passive cage release while the
	 * guidebot is unowned, so initial assignment cannot race across peers. */
	if ((Game_mode & GM_MULTI_COOP) && Escort_owner_player == -1 && multi_i_am_master()) {
		int owner_pnum = Escort_cage_releaser;
		if (!escort_owner_candidate_eligible(owner_pnum)) {
			for (owner_pnum = 0; owner_pnum < N_players; owner_pnum++)
				if (escort_owner_candidate_eligible(owner_pnum))
					break;
		}
		if (escort_owner_candidate_eligible(owner_pnum)) {
			multi_send_escort_owner(owner_pnum);
			ESCORT_DIAG("initial ownership assigned to player %d (releaser=%d)", owner_pnum, Escort_cage_releaser);
		}
	}
#endif

	return 1;
}

//	--------------------------------------------------------------------------------------------
void detect_escort_goal_accomplished(int index)
{
	int	i,j;
	int	detected = 0;
	/* Completion callers supply an object index or a station event */
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (index == ESCORT_REPAIR_CENTER_REACHED) {
		if (!guidebot_routing_is_enhanced() || Escort_special_goal != ESCORT_GOAL_SHIELD ||
		    !Buddy_allowed_to_talk || !Escort_route_goal.active ||
		    Escort_route_goal.objective_kind != ESCORT_ROUTE_OBJECTIVE_REPAIR_CENTER)
			return;
		detected = 1;
		goto dega_ok;
	}
#endif
	if ((index < 0 && !(index == -4 && Escort_special_goal == ESCORT_GOAL_ENERGYCEN)) ||
	    index > Highest_object_index)
		return;

	if (!Buddy_allowed_to_talk)
		return;

	//	If goal is to go away, how can it be achieved?
	if (Escort_special_goal == ESCORT_GOAL_SCRAM)
		return;

	if (Escort_special_goal == ESCORT_GOAL_SECRET)
		return;

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	/* An energy center is a segment. Only fuelcen_give_fuel reports entry,
	 * even if the player is already at full energy */
	if (guidebot_routing_is_enhanced() && Escort_special_goal == ESCORT_GOAL_ENERGYCEN && index != -4)
		return;
	/* The requested pickup can arrive before the first path or after a
	 * slot has been reused. Use the requested pickup type for completion */
	if (guidebot_routing_is_enhanced() &&
	    (Escort_special_goal == ESCORT_GOAL_ENERGY || Escort_special_goal == ESCORT_GOAL_SHIELD)) {
		const int pickup = Escort_special_goal == ESCORT_GOAL_ENERGY ? POW_ENERGY : POW_SHIELD_BOOST;
		if (index < 0 || Objects[index].type != OBJ_POWERUP || Objects[index].id != pickup)
			return;
		detected = 1;
		goto dega_ok;
	}
	if (guidebot_routing_is_enhanced() && escort_route_is_marker_request(Escort_special_goal)) {
		/* Neither a prerequisite nor a different marker completes this command. */
		if (index < 0 || Objects[index].type != OBJ_MARKER || Objects[index].id != Escort_special_goal - ESCORT_GOAL_MARKER1)
			return;
		detected = 1;
		escort_route_clear_goal();
		escort_goal_message_reset();
		escort_route_note_replan("marker_reached");
		goto dega_ok;
	}
	if (guidebot_routing_is_enhanced() && Escort_special_goal == ESCORT_GOAL_HOSTAGE) {
		if (index < 0 || index > Highest_object_index || Objects[index].type != OBJ_HOSTAGE)
			return;
		detected = 1;
		escort_route_clear_goal();
		escort_route_note_replan("hostage_rescued");
		goto dega_ok;
	}
#endif

//	See if goal found was a key.  Need to handle default goals differently.
//	Note, no buddy_met_goal sound when blow up reactor or exit.  Not great, but ok
//	since for reactor, noisy, for exit, buddy is disappearing.
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
if ((Escort_special_goal == -1) && !Escort_route_goal.active && (Escort_goal_index == index)) {
#else
if ((Escort_special_goal == -1) && (Escort_goal_index == index)) {
#endif
	detected = 1;
	goto dega_ok;
}

if ((Escort_goal_index <= ESCORT_GOAL_RED_KEY) && (index >= 0)) {
	if (Objects[index].type == OBJ_POWERUP)  {
		if (Objects[index].id == POW_KEY_BLUE) {
			if (Escort_goal_index == ESCORT_GOAL_BLUE_KEY) {
				detected = 1;
				goto dega_ok;
			}
		} else if (Objects[index].id == POW_KEY_GOLD) {
			if (Escort_goal_index == ESCORT_GOAL_GOLD_KEY) {
				detected = 1;
				goto dega_ok;
			}
		} else if (Objects[index].id == POW_KEY_RED) {
			if (Escort_goal_index == ESCORT_GOAL_RED_KEY) {
				detected = 1;
				goto dega_ok;
			}
		}
	}
}
	if (Escort_special_goal != -1)
	{
		if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN) {
			if (index == -4)
				detected = 1;
			else {
				for (i=0; i<MAX_SIDES_PER_SEGMENT; i++)
					if (Segments[index].children[i] == Escort_goal_index) {
						detected = 1;
						goto dega_ok;
					} else {
						for (j=0; j<MAX_SIDES_PER_SEGMENT; j++)
							if (Segments[i].children[j] == Escort_goal_index) {
								detected = 1;
								goto dega_ok;
							}
					}
			}
		} else if ((Objects[index].type == OBJ_POWERUP) && (Escort_special_goal == ESCORT_GOAL_POWERUP))
			detected = 1;	//	Any type of powerup picked up will do.
		else if (Escort_goal_index >= 0 && Escort_goal_index <= Highest_object_index &&
		         (Objects[index].type == Objects[Escort_goal_index].type) && (Objects[index].id == Objects[Escort_goal_index].id)) {
			//	Note: This will help a little bit in making the buddy believe a goal is satisfied.  Won't work for a general goal like "find any powerup"
			// because of the insistence of both type and id matching.
			detected = 1;
		}
	}

dega_ok: ;
	if (detected && ok_for_buddy_to_talk()) {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
		if (guidebot_routing_is_enhanced() && (Escort_special_goal == ESCORT_GOAL_ENERGYCEN ||
		                                       Escort_special_goal == ESCORT_GOAL_ENERGY || Escort_special_goal == ESCORT_GOAL_SHIELD)) {
			/* A pickup can satisfy a shield request during a repair
			 * detour or after the monitor has selected the drop. */
			if (Escort_special_goal == ESCORT_GOAL_SHIELD)
				escort_goal_message_reset();
			escort_route_clear_goal();
			if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN)
				escort_route_note_replan("energy_center_reached");
			else if (index == ESCORT_REPAIR_CENTER_REACHED)
				escort_route_note_replan("repair_center_reached");
			else
				escort_route_note_replan(Escort_special_goal == ESCORT_GOAL_SHIELD ? "shield_collected" : "energy_collected");
		}
#endif
		digi_play_sample_once(SOUND_BUDDY_MET_GOAL, F1_0);
		Escort_goal_index = -1;
		Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
		Escort_special_goal = -1;
		Looking_for_marker = -1;
	}

}

void change_guidebot_name()
{
	newmenu_item m[2];
	char text[GUIDEBOT_NAME_LEN+1]="";
	int item;

	strcpy(text,PlayerCfg.GuidebotName);

	m[0].type=NM_TYPE_INPUT; m[0].text_len = GUIDEBOT_NAME_LEN; m[0].text = text;
	m[1].type=NM_TYPE_MENU; m[1].text = TXT_OK;
	item = newmenu_do( NULL, "Enter Guide-bot name:", 2, m, NULL, NULL );

	if (item != -1) {
		strcpy(PlayerCfg.GuidebotName,text);
		strcpy(PlayerCfg.GuidebotNameReal,text);
		write_player_file();
	}
}

//	-----------------------------------------------------------------------------
void buddy_message(char * format, ... )
{
	if (Buddy_messages_suppressed)
		return;

#ifdef NETWORK
	if ((Game_mode & GM_MULTI) && !(Game_mode & GM_MULTI_COOP))
		return;
	if ((Game_mode & GM_MULTI_COOP) && Escort_owner_player != Player_num)
		return;
#endif

	if (Last_buddy_message_time + F1_0 < GameTime64) {
		if (ok_for_buddy_to_talk()) {
			char	gb_str[16], new_format[128];
			va_list	args;
			int t;

			va_start(args, format );
			vsprintf(new_format, format, args);
			va_end(args);

			gb_str[0] = CC_COLOR;
			gb_str[1] = BM_XRGB(28, 0, 0);
			strcpy(&gb_str[2], PlayerCfg.GuidebotName);
			t = strlen(gb_str);
			gb_str[t] = ':';
			gb_str[t+1] = CC_COLOR;
			gb_str[t+2] = BM_XRGB(0, 31, 0);
			gb_str[t+3] = 0;

			HUD_init_message(HM_DEFAULT, "%s %s", gb_str, new_format);

			Last_buddy_message_time = GameTime64;
		}
	}

}

//	-----------------------------------------------------------------------------
void thief_message(char * format, ... )
{

	char	gb_str[16], new_format[128];
	va_list	args;

	va_start(args, format );
	vsprintf(new_format, format, args);
	va_end(args);

	gb_str[0] = 1;
	gb_str[1] = BM_XRGB(28, 0, 0);
	strcpy(&gb_str[2], "THIEF:");
	gb_str[8] = 1;
	gb_str[9] = BM_XRGB(0, 31, 0);
	gb_str[10] = 0;

	HUD_init_message(HM_DEFAULT, "%s %s", gb_str, new_format);

}

//	-----------------------------------------------------------------------------
//	Return true if marker #id has been placed.
int marker_exists_in_mine(int id)
{
	int	i;

	for (i=0; i<=Highest_object_index; i++)
		if (Objects[i].type == OBJ_MARKER)
			if (Objects[i].id == id)
				return 1;

	return 0;
}

typedef struct escort_secret_goal_info {
	int display_index;
	int seg;
	int side;
	int bfs_rank;
} escort_secret_goal_info;

static void escort_clear_secret_goal(void);
static int escort_find_nearest_unfound_secret_entrance(int start_seg,
                                                       int skip_display_index,
                                                       escort_secret_goal_info *goal);
static void escort_report_secret_goal_failure(int goal_index);

//	-----------------------------------------------------------------------------
void set_escort_special_goal(int special_key)
{
	int marker_key;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	int using_route_command = 0;
#endif

	if (!escort_goal_command_allowed())
		return;
	escort_clear_secret_goal();
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	/* Completion callbacks can run before the new path selects its target.
	 * An object or segment index from the previous command is no longer valid */
	if (guidebot_routing_is_enhanced()) {
		Escort_goal_index = -1;
		escort_route_release_object_path();
	}
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_END_OF_LEVEL);
	escort_route_clear_goal();
	escort_route_note_replan("goal_command");
	escort_route_sync_target_mode();
#endif

	special_key = special_key & (~KEY_SHIFTED);

	marker_key = special_key;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	/* Only a repeated command selects a marker. Do not carry the
	 * previous marker over to a different numbered request. */
	if (guidebot_routing_is_enhanced() && Last_buddy_key != special_key)
		Looking_for_marker = -1;
#endif
	
	if (Last_buddy_key == special_key)
	{
		if ((Looking_for_marker == -1) && (special_key != KEY_0)) {
			if (marker_exists_in_mine(marker_key - KEY_1))
				Looking_for_marker = marker_key - KEY_1;
			else {
				Last_buddy_message_time = 0;	//	Force this message to get through.
				buddy_message("Marker %i not placed.", marker_key - KEY_1 + 1);
				Looking_for_marker = -1;
			}
		} else {
			Looking_for_marker = -1;
		}
	}

	Last_buddy_key = special_key;

	if (special_key == KEY_0)
		Looking_for_marker = -1;
		
	if ( Looking_for_marker != -1 ) {
		Escort_special_goal = ESCORT_GOAL_MARKER1 + marker_key - KEY_1;
	} else {
		switch (special_key) {
			case KEY_1:	Escort_special_goal = ESCORT_GOAL_ENERGY;			break;
			case KEY_2:	Escort_special_goal = ESCORT_GOAL_ENERGYCEN;		break;
			case KEY_3:	Escort_special_goal = ESCORT_GOAL_SHIELD;			break;
			case KEY_4:	Escort_special_goal = ESCORT_GOAL_POWERUP;		break;
			case KEY_5:	Escort_special_goal = ESCORT_GOAL_ROBOT;			break;
			case KEY_6:	Escort_special_goal = ESCORT_GOAL_HOSTAGE;		break;
			case KEY_7:	Escort_special_goal = ESCORT_GOAL_SCRAM;			break;
			case KEY_8:	Escort_special_goal = ESCORT_GOAL_PLAYER_SPEW;	break;
			case KEY_9:
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
				using_route_command = escort_route_adopt_exit_command();
				if (using_route_command) {
					Escort_special_goal = -1;
					break;
				}
#endif
				Escort_special_goal = ESCORT_GOAL_EXIT;
				break;
			case KEY_0:
				Escort_special_goal = -1;
				if (guidebot_routing_is_enhanced()) {
					/* Cancel the old status even when the default route is
					 * still pending. Keep the owner's message sequence. */
					escort_goal_message_store("");
					Escort_goal_index = -1;
					Escort_last_path_created = 0;
				}
				break;
			default:
				Int3();		//	Oops, called with illegal key value.
		}
	}

	Last_buddy_message_time = GameTime64 - 2*F1_0;	//	Allow next message to come through.

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (using_route_command) {
		if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT)
			escort_route_announce_exit_goal();
		else
			buddy_goal_message("Finding NEXT: %s", escort_get_route_goal_instruction());
	}
	else
#endif
		say_escort_goal(Escort_special_goal);
	// -- Escort_goal_object = escort_set_goal_object();

	Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
}

void escort_resume_default_goal(void)
{
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (!escort_goal_command_allowed())
		return;
#endif
	Looking_for_marker = -1;
	Last_buddy_key = -1;
	set_escort_special_goal(KEY_0);
	Last_buddy_key = -1;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_END_OF_LEVEL);
	escort_route_clear_goal();
	escort_route_note_replan("goal_command");
	escort_route_refresh_metadata();
	escort_route_next_goal();
	if (escort_route_next_waypoint_pending())
	{
		debug_log(DLOG_GAME, "Guide-Bot route help refused: still calculating");
		HUD_init_message_literal(HM_DEFAULT, "Still calculating");
	}
	Escort_last_path_created = 0;
	escort_route_sync_target_mode();
#endif
}

void escort_find_secret_goal(void)
{
	if (!guidebot_routing_is_enhanced()) {
		HUD_init_message_literal(HM_DEFAULT, "Find Secret requires Enhanced Guidebot routing");
		return;
	}
	escort_secret_goal_info goal;
	int skip_display_index = -1;
	int goal_index;

	if (!escort_goal_command_allowed())
		return;

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	escort_route_release_object_path();
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_END_OF_LEVEL);
	escort_route_clear_goal();
	escort_route_note_replan("secret_command");
	escort_route_sync_target_mode();
#endif
	if ((Escort_special_goal == ESCORT_GOAL_SECRET || Escort_goal_object == ESCORT_GOAL_SECRET) &&
	    Escort_goal_index > 0)
		skip_display_index = Escort_goal_index;
	goal_index = escort_find_nearest_unfound_secret_entrance(Objects[Buddy_objnum].segnum, skip_display_index, &goal);
	if (goal_index == -2 && skip_display_index > 0)
		goal_index = escort_find_nearest_unfound_secret_entrance(Objects[Buddy_objnum].segnum, -1, &goal);
	if (goal_index < 0) {
		escort_report_secret_goal_failure(goal_index);
		Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
		Escort_special_goal = -1;
		Escort_goal_index = goal_index;
		escort_clear_secret_goal();
		return;
	}

	Looking_for_marker = -1;
	Last_buddy_key = -1;
	Escort_special_goal = ESCORT_GOAL_SECRET;
	Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
	Escort_goal_index = goal.display_index;
	Escort_goal_secret_seg = goal.seg;
	Escort_goal_secret_side = goal.side;
	Last_buddy_message_time = GameTime64 - 2*F1_0;
	say_escort_goal(ESCORT_GOAL_SECRET);
}

void escort_find_unexplored_goal(void)
{
	if (!guidebot_routing_is_enhanced()) {
		HUD_init_message_literal(HM_DEFAULT, "Unexplored requires Enhanced Guidebot routing");
		return;
	}
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (!escort_goal_command_allowed())
		return;

	Looking_for_marker = -1;
	Last_buddy_key = -1;
	Escort_special_goal = -1;
	Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
	Escort_goal_index = -1;
	escort_clear_secret_goal();
	escort_route_release_object_path();
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_UNEXPLORED);
	escort_route_clear_goal();
	escort_route_note_replan("unexplored_command");
	escort_route_refresh_metadata();
	escort_route_next_goal();
	if (escort_route_next_waypoint_pending())
	{
		debug_log(DLOG_GAME, "Guide-Bot unexplored help refused: still calculating");
		HUD_init_message_literal(HM_DEFAULT, "Still calculating");
	}
	Escort_last_path_created = 0;
	Last_buddy_message_time = GameTime64 - 2*F1_0;
	escort_route_sync_target_mode();
#endif
}

void input_demo_apply_recorded_guidebot_goal(int special_key, int from_menu)
{
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	debug_log(DLOG_GUIDEBOT,
	          "command key=%d from_menu=%d previous_goal=%d previous_special=%d "
	          "marker=%d last_key=%d",
	          special_key, from_menu, Escort_goal_object, Escort_special_goal,
	          Looking_for_marker, Last_buddy_key);
#endif
	if (special_key == KEY_0) {
		escort_resume_default_goal();
		return;
	}
	if (special_key == KEY_R) {
		escort_recall_to_ship();
		return;
	}
	if (from_menu) {
		Looking_for_marker = -1;
		Last_buddy_key = -1;
		set_escort_special_goal(special_key);
		Last_buddy_key = -1;
		return;
	}
	set_escort_special_goal(special_key);
}

void input_demo_apply_recorded_guidebot_find_secret(void)
{
	escort_find_secret_goal();
}

void input_demo_apply_recorded_guidebot_find_unexplored(void)
{
	escort_find_unexplored_goal();
}

//	-----------------------------------------------------------------------------
//	Return id of boss.
int get_boss_id(void)
{
	int	i;

	for (i=0; i<=Highest_object_index; i++)
		if (Objects[i].type == OBJ_ROBOT)
			if (Robot_info[Objects[i].id].boss_flag)
				return Objects[i].id;

	return -1;
}

//	-----------------------------------------------------------------------------
//	Return object index if object of objtype, objid exists in mine, else return -1
//	"special" is used to find objects spewed by player which is hacked into flags field of powerup.
static int exists_in_mine_2(int segnum, int objtype, int objid, int special, int loose_only)
{
	if (Segments[segnum].objects != -1) {
		int		objnum = Segments[segnum].objects;

		while (objnum != -1) {
			object	*curobjp = &Objects[objnum];

			if (special == ESCORT_GOAL_PLAYER_SPEW) {
				if (curobjp->flags & OF_PLAYER_DROPPED)
					return objnum;
			}

			if (curobjp->type == objtype && (!loose_only || !(curobjp->flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED)))
#ifdef __ANDROID__
			    && !(objtype == OBJ_POWERUP &&
			         coop_powerup_duplication_hide(curobjp))
#endif
			) {
				//	Don't find escort robots if looking for robot!
				if ((curobjp->type == OBJ_ROBOT) && (Robot_info[curobjp->id].companion))
					;
				else if (objid == -1) {
					if ((objtype == OBJ_POWERUP) && (curobjp->id != POW_KEY_BLUE) && (curobjp->id != POW_KEY_GOLD) && (curobjp->id != POW_KEY_RED))
						return objnum;
					else
						return objnum;
				} else if (curobjp->id == objid)
					return objnum;
			}

			if (!loose_only && objtype == OBJ_POWERUP)
				if (curobjp->contains_count)
					if (curobjp->contains_type == OBJ_POWERUP)
						if (curobjp->contains_id == objid)
							return objnum;

			objnum = curobjp->next;
		}
	}

	return -1;
}

//	-----------------------------------------------------------------------------
//	Return nearest object of interest.
//	If special == ESCORT_GOAL_PLAYER_SPEW, then looking for any object spewed by player.
//	-1 means object does not exist in mine.
//	-2 means object does exist in mine, but buddy-bot can't reach it (eg, behind triggered wall)
int exists_in_mine(int start_seg, int objtype, int objid, int special)
{
	int	segindex, segnum;
	short	bfs_list[MAX_SEGMENTS];
	int	length;

	int direct_object = 0;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	direct_object = !(Game_mode & GM_MULTI) && guidebot_routing_is_enhanced() && escort_route_is_object_request(Escort_special_goal) &&
	                (objtype == OBJ_HOSTAGE || objtype == OBJ_MARKER || objtype == OBJ_POWERUP);
#endif
	/* Only loose supplies can satisfy a direct order. Leave authored
	 * contents to the ordinary carrier search, which checks the owner,
	 * drop threshold and inventory changes. */
	const int loose_only = direct_object && objtype == OBJ_POWERUP &&
	                       (objid == POW_ENERGY || objid == POW_SHIELD_BOOST);
	escort_build_bfs_list(start_seg, bfs_list, &length, MAX_SEGMENTS, direct_object);

	if (objtype == FUELCEN_CHECK) {
		for (segindex=0; segindex<length; segindex++) {
			segnum = bfs_list[segindex];
			if (Segment2s[segnum].special == SEGMENT_IS_FUELCEN)
				return segnum;
		}
	} else {
		for (segindex=0; segindex<length; segindex++) {
			int	objnum;

			segnum = bfs_list[segindex];

			objnum = exists_in_mine_2(segnum, objtype, objid, special, loose_only);
			if (objnum != -1)
				return objnum;

		}
	}

	//	Couldn't find what we're looking for by looking at connectivity.
	//	See if it's in the mine.  It could be hidden behind a trigger or switch
	//	which the buddybot doesn't understand.
	if (objtype == FUELCEN_CHECK) {
		for (segnum=0; segnum<=Highest_segment_index; segnum++)
			if (Segment2s[segnum].special == SEGMENT_IS_FUELCEN)
				return -2;
	} else {
		for (segnum=0; segnum<=Highest_segment_index; segnum++) {
			int	objnum;

			objnum = exists_in_mine_2(segnum, objtype, objid, special, 0);
			if (objnum != -1)
				return -2;
		}
	}

	return -1;
}

static void escort_clear_secret_goal(void)
{
	Escort_goal_secret_seg = -1;
	Escort_goal_secret_side = -1;
}

int escort_get_secret_goal_display_index(void)
{
	return (Escort_goal_object == ESCORT_GOAL_SECRET) ? Escort_goal_index : -1;
}

int escort_get_secret_goal_seg(void)
{
	return (Escort_goal_object == ESCORT_GOAL_SECRET) ? Escort_goal_secret_seg : -1;
}

int escort_get_secret_goal_side(void)
{
	return (Escort_goal_object == ESCORT_GOAL_SECRET) ? Escort_goal_secret_side : -1;
}

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
void escort_decline_marker(void)
{
	buddy_goal_message("Can't reach marker %d.", Escort_special_goal - ESCORT_GOAL_MARKER1 + 1);
	Looking_for_marker = -1;
}
#endif

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
int escort_get_looking_for_marker(void)
{
	return Looking_for_marker;
}

int escort_get_last_buddy_key(void)
{
	return Last_buddy_key;
}
#endif

static int escort_secret_goal_is_better(const escort_secret_goal_info *candidate,
                                        const escort_secret_goal_info *best)
{
	if (best->display_index < 0)
		return 1;
	if (candidate->bfs_rank != best->bfs_rank)
		return candidate->bfs_rank < best->bfs_rank;
	if (candidate->display_index != best->display_index)
		return candidate->display_index < best->display_index;
	if (candidate->seg != best->seg)
		return candidate->seg < best->seg;
	return candidate->side < best->side;
}

static int escort_find_nearest_unfound_secret_entrance(int start_seg,
                                                       int skip_display_index,
                                                       escort_secret_goal_info *goal)
{
	const secret_area_state *state = secret_area_get_state();
	escort_secret_goal_info best;
	short bfs_list[MAX_SEGMENTS];
	static int bfs_rank[MAX_SEGMENTS];
	int length;
	int total;
	int have_unfound = 0;
	int i;

	if (goal)
		memset(goal, 0, sizeof(*goal));
	if (!state || !state->enabled)
		return -1;
	total = secret_area_total(state);
	if (total <= 0)
		return -1;
	if (secret_area_found_count(state) >= total)
		return -4;
	if ((start_seg < 0) || (start_seg > Highest_segment_index))
		return -2;

	for (i=0; i<MAX_SEGMENTS; i++)
		bfs_rank[i] = -1;
	create_bfs_list(start_seg, bfs_list, &length, MAX_SEGMENTS);
	for (i=0; i<length; i++)
		if ((bfs_list[i] >= 0) && (bfs_list[i] < MAX_SEGMENTS))
			bfs_rank[bfs_list[i]] = i;

	best.display_index = -1;
	best.seg = -1;
	best.side = -1;
	best.bfs_rank = MAX_SEGMENTS;
	for (i=0; i<total; i++) {
		const secret_area_entry *secret = &state->secrets[i];
		int e;

		if (state->found[i])
			continue;
		have_unfound = 1;
		if (secret->display_index == skip_display_index)
			continue;
		for (e=0; e<secret->entrance_count; e++) {
			const secret_area_entrance *entrance = &secret->entrances[e];
			escort_secret_goal_info candidate;

			if ((entrance->seg < 0) || (entrance->seg > Highest_segment_index) ||
			    (entrance->seg >= MAX_SEGMENTS) || (bfs_rank[entrance->seg] < 0))
				continue;
			candidate.display_index = secret->display_index;
			candidate.seg = entrance->seg;
			candidate.side = entrance->side;
			candidate.bfs_rank = bfs_rank[entrance->seg];
			if (escort_secret_goal_is_better(&candidate, &best))
				best = candidate;
		}
	}

	if (best.display_index < 0)
		return have_unfound ? -2 : -4;
	if (goal)
		*goal = best;
	return best.display_index;
}

static void escort_report_secret_goal_failure(int goal_index)
{
	Last_buddy_message_time = 0;
	if (goal_index == -4)
		buddy_goal_message("All found.");
	else if (goal_index == -2)
		buddy_goal_message("Can't reach any secrets.");
	else
		buddy_goal_message("No secrets in mine.");
}

static int escort_goal_command_allowed(void)
{
	Buddy_messages_suppressed = 0;

	if (!Buddy_allowed_to_talk) {
		ok_for_buddy_to_talk();
		if (!Buddy_allowed_to_talk) {
			int	i;

			for (i=0; i<=Highest_object_index; i++)
				if ((Objects[i].type == OBJ_ROBOT) && Robot_info[Objects[i].id].companion) {
					HUD_init_message(HM_DEFAULT, "%s has not been released.",PlayerCfg.GuidebotName);
					break;
				}
			if (i == Highest_object_index+1)
				HUD_init_message_literal(HM_DEFAULT, "No Guide-Bot in mine.");

			return 0;
		}
	}

	return 1;
}

#ifdef __ANDROID__
void escort_notify_blastable_wall_destroyed(void)
{
#ifdef NETWORK
	if ((Game_mode & GM_MULTI_COOP) && !multi_i_am_master())
		return;
#endif
	if (!Buddy_allowed_to_talk)
		ok_for_buddy_to_talk();
}
#endif

static int escort_owned_key_flags(void)
{
	return Players[escort_key_owner_player()].flags & ESCORT_KEY_FLAGS;
}

static int escort_key_owner_player(void)
{
#ifdef NETWORK
	if ((Game_mode & GM_MULTI_COOP) &&
	    Escort_owner_player >= 0 && Escort_owner_player < MAX_PLAYERS &&
	    Players[Escort_owner_player].connected == CONNECT_PLAYING)
		return Escort_owner_player;
#endif
	return Player_num;
}



static int side_has_exit_trigger(int seg, int side)
{
	int wall_num;
	int trigger_num;

	if (seg < 0 || seg > Highest_segment_index || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
		return 0;
	wall_num = Segments[seg].sides[side].wall_num;
	if (wall_num < 0 || wall_num >= Num_walls)
		return 0;
	trigger_num = wall_trigger_index(Walls[wall_num].trigger);
	if (trigger_num < 0 || trigger_num >= Num_triggers)
		return 0;
	return (trigger_exit_flags(trigger_num) & TRIGGER_EXIT) != 0;
}

//	-----------------------------------------------------------------------------
//	Return true if it happened, else return false.
int find_exit_segment(void)
{
	int i, j;
	int external_segment = -1;
	int trigger_segment = -1;

	/* Classic D2 routes the Guide-Bot to the external flythrough endpoint. */
	for (i = 0; i <= Highest_segment_index && external_segment == -1; ++i)
		for (j = 0; j < MAX_SIDES_PER_SEGMENT; ++j)
			if (Segments[i].children[j] == -2) {
				external_segment = i;
				break;
			}

	if (!guidebot_routing_is_enhanced())
		return external_segment;

	/* Trigger-only community levels have no external endpoint to select. */
	for (i = 0; i <= Highest_segment_index && trigger_segment == -1; ++i)
		for (j = 0; j < MAX_SIDES_PER_SEGMENT; ++j)
			if (side_has_exit_trigger(i, j)) {
				trigger_segment = i;
				break;
			}

	return escort_exit_segment_preferred(external_segment, trigger_segment);
}

#define	BUDDY_MARKER_TEXT_LEN	25

//	-----------------------------------------------------------------------------
void say_escort_goal(int goal_num)
{
	if (Player_is_dead)
		return;

	switch (goal_num) {
		case ESCORT_GOAL_BLUE_KEY:		buddy_goal_message("Finding BLUE KEY");			break;
		case ESCORT_GOAL_GOLD_KEY:		buddy_goal_message("Finding YELLOW KEY");		break;
		case ESCORT_GOAL_RED_KEY:		buddy_goal_message("Finding RED KEY");			break;
		case ESCORT_GOAL_CONTROLCEN:	buddy_goal_message("Finding REACTOR");			break;
		case ESCORT_GOAL_EXIT:			buddy_goal_message("Finding EXIT");				break;
		case ESCORT_GOAL_ENERGY:		buddy_goal_message("Finding ENERGY");				break;
		case ESCORT_GOAL_ENERGYCEN:	buddy_goal_message("Finding ENERGY CENTER");	break;
		case ESCORT_GOAL_SHIELD:		buddy_goal_message("Finding a SHIELD");			break;
		case ESCORT_GOAL_POWERUP:		buddy_goal_message("Finding a POWERUP");			break;
		case ESCORT_GOAL_ROBOT:			buddy_goal_message("Finding a ROBOT");			break;
		case ESCORT_GOAL_HOSTAGE:		buddy_goal_message("Finding a HOSTAGE");			break;
		case ESCORT_GOAL_SCRAM:			buddy_goal_message("Staying away...");			break;
		case ESCORT_GOAL_BOSS:			buddy_goal_message("Finding BOSS robot");		break;
		case ESCORT_GOAL_PLAYER_SPEW:	buddy_goal_message("Finding your powerups");	break;
		case ESCORT_GOAL_SECRET:
			if (Escort_goal_index > 0)
				buddy_goal_message("Finding secret %i", Escort_goal_index);
			else
				buddy_goal_message("Finding secret");
			break;
		case ESCORT_GOAL_MARKER1:
		case ESCORT_GOAL_MARKER2:
		case ESCORT_GOAL_MARKER3:
		case ESCORT_GOAL_MARKER4:
		case ESCORT_GOAL_MARKER5:
		case ESCORT_GOAL_MARKER6:
		case ESCORT_GOAL_MARKER7:
		case ESCORT_GOAL_MARKER8:
		case ESCORT_GOAL_MARKER9:
			{ char marker_text[BUDDY_MARKER_TEXT_LEN];
			strncpy(marker_text, MarkerMessage[goal_num-ESCORT_GOAL_MARKER1], BUDDY_MARKER_TEXT_LEN-1);
			marker_text[BUDDY_MARKER_TEXT_LEN-1] = 0;
			buddy_goal_message("Finding marker %i: '%s'", goal_num-ESCORT_GOAL_MARKER1+1, marker_text);
			break;
			}
	}
}

//	-----------------------------------------------------------------------------
void escort_create_path_to_goal(object *objp)
{
	int	goal_seg = -1;
	int path_goal_seg = -1;
	int			objnum = objp-Objects;
	ai_static	*aip = &objp->ctype.ai_info;
	ai_local		*ailp = &Ai_local_info[objnum];
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	int using_route_goal = 0;
	int requested_index = -1;
	int requested_object = guidebot_routing_is_enhanced() && escort_route_is_object_request(Escort_special_goal);
#endif

	input_demo_log_escort_goal_probe("entry", objp, ailp, aip, -1, -1);

	if (Escort_special_goal != -1)
		Escort_goal_object = Escort_special_goal;

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (!escort_goal_is_pathable(Escort_goal_object)) {
		debug_log(DLOG_GAME,
		          "Guide-Bot ignored path request without a goal readiness=%s",
		          level_metadata_route_readiness_name(
		              level_metadata_get_route_readiness()));
		return;
	}
#endif

	Escort_kill_object = -1;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (requested_object) {
		requested_index = escort_route_prepare_object(objp);
		if (requested_index == ESCORT_OBJECT_PENDING) {
			Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
			if (Escort_special_goal != -1)
				Escort_goal_index = -1;
			return;
		}
		/* Only a missing pickup qualifies. Keep inaccessible items and
		 * pending carrier drops on their own command. A station refills
		 * to INITIAL_ENERGY and completes on entry, not on pickup. */
		if (requested_index == -1 && Escort_special_goal == ESCORT_GOAL_ENERGY &&
		    !(Game_mode & GM_MULTI) && !Player_is_dead && Players[Player_num].energy < INITIAL_ENERGY) {
			for (int i = 0; i < Num_fuelcenters; ++i) {
				const int room = Station[i].segnum;
				if (Station[i].Type != SEGMENT_IS_FUELCEN || room < 0 || room >= Num_segments ||
				    Segment2s[room].special != SEGMENT_IS_FUELCEN)
					continue;
				Escort_special_goal = ESCORT_GOAL_ENERGYCEN;
				requested_object = 0;
				buddy_goal_message("No energy pickups. Finding ENERGY CENTER.");
				break;
			}
		}
		Escort_goal_object = Escort_special_goal;
	}
	if (guidebot_routing_is_enhanced() && Escort_special_goal == ESCORT_GOAL_ENERGYCEN) {
		if (!escort_route_prepare_destination()) {
			Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
			Escort_goal_index = -1;
			return;
		}
		Escort_goal_object = ESCORT_GOAL_ENERGYCEN;
	}
#endif

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (!requested_object && Looking_for_marker != -1) {
#else
	if (Looking_for_marker != -1) {
#endif

		Escort_goal_index = exists_in_mine(objp->segnum, OBJ_MARKER, Escort_goal_object-ESCORT_GOAL_MARKER1, -1);
		if (Escort_goal_index > -1)
			goal_seg = Objects[Escort_goal_index].segnum;
	} else {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (guidebot_routing_is_enhanced() && Escort_route_goal.active) {
		if (Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_BOSS &&
		    Escort_route_goal.objective_object >= 0 &&
		    Escort_route_goal.objective_object <= Highest_object_index &&
		    Objects[Escort_route_goal.objective_object].type == OBJ_ROBOT &&
		    Robot_info[Objects[Escort_route_goal.objective_object].id].boss_flag) {
			Escort_route_goal.target_seg =
			    Objects[Escort_route_goal.objective_object].segnum;
			Escort_route_goal.objective_seg =
			    Escort_route_goal.target_seg;
		}
		goal_seg = Escort_route_goal.target_seg;
		Escort_goal_index = requested_object ? requested_index : goal_seg;
		using_route_goal = 1;
	} else if (requested_object) {
		Escort_goal_index = requested_index;
		if (requested_index >= 0)
			goal_seg = Objects[requested_index].segnum;
	} else
#endif
	{
			switch (Escort_goal_object) {
				case ESCORT_GOAL_BLUE_KEY:
					Escort_goal_index = exists_in_mine(objp->segnum, OBJ_POWERUP, POW_KEY_BLUE, -1);
					if (Escort_goal_index > -1) goal_seg = Objects[Escort_goal_index].segnum;
					break;
				case ESCORT_GOAL_GOLD_KEY:
					Escort_goal_index = exists_in_mine(objp->segnum, OBJ_POWERUP, POW_KEY_GOLD, -1);
					if (Escort_goal_index > -1) goal_seg = Objects[Escort_goal_index].segnum;
					break;
				case ESCORT_GOAL_RED_KEY:
					Escort_goal_index = exists_in_mine(objp->segnum, OBJ_POWERUP, POW_KEY_RED, -1);
					if (Escort_goal_index > -1) goal_seg = Objects[Escort_goal_index].segnum;
					break;
				case ESCORT_GOAL_CONTROLCEN:
					Escort_goal_index = exists_in_mine(objp->segnum, OBJ_CNTRLCEN, -1, -1);
					if (Escort_goal_index > -1) goal_seg = Objects[Escort_goal_index].segnum;
					break;
				case ESCORT_GOAL_EXIT:
				case ESCORT_GOAL_EXIT2:
					goal_seg = find_exit_segment();
					Escort_goal_index = goal_seg;
					break;
				case ESCORT_GOAL_ENERGY:
					Escort_goal_index = exists_in_mine(objp->segnum, OBJ_POWERUP, POW_ENERGY, -1);
					if (Escort_goal_index > -1) goal_seg = Objects[Escort_goal_index].segnum;
					break;
				case ESCORT_GOAL_ENERGYCEN:
					goal_seg = exists_in_mine(objp->segnum, FUELCEN_CHECK, -1, -1);
					Escort_goal_index = goal_seg;
					break;
				case ESCORT_GOAL_SHIELD:
					Escort_goal_index = exists_in_mine(objp->segnum, OBJ_POWERUP, POW_SHIELD_BOOST, -1);
					if (Escort_goal_index > -1) goal_seg = Objects[Escort_goal_index].segnum;
					break;
				case ESCORT_GOAL_POWERUP:
					Escort_goal_index = exists_in_mine(objp->segnum, OBJ_POWERUP, -1, -1);
					if (Escort_goal_index > -1) goal_seg = Objects[Escort_goal_index].segnum;
					break;
				case ESCORT_GOAL_ROBOT:
					Escort_goal_index = exists_in_mine(objp->segnum, OBJ_ROBOT, -1, -1);
					if (Escort_goal_index > -1) goal_seg = Objects[Escort_goal_index].segnum;
					break;
				case ESCORT_GOAL_HOSTAGE:
					Escort_goal_index = exists_in_mine(objp->segnum, OBJ_HOSTAGE, -1, -1);
					if (Escort_goal_index > -1) goal_seg = Objects[Escort_goal_index].segnum;
					break;
				case ESCORT_GOAL_PLAYER_SPEW:
					Escort_goal_index = exists_in_mine(objp->segnum, -1, -1, ESCORT_GOAL_PLAYER_SPEW);
					if (Escort_goal_index > -1) goal_seg = Objects[Escort_goal_index].segnum;
					break;
				case ESCORT_GOAL_SECRET: {
					escort_secret_goal_info secret_goal;

					Escort_goal_index = escort_find_nearest_unfound_secret_entrance(objp->segnum, -1, &secret_goal);
					if (Escort_goal_index > -1) {
						goal_seg = secret_goal.seg;
						Escort_goal_secret_seg = secret_goal.seg;
						Escort_goal_secret_side = secret_goal.side;
					} else {
						escort_clear_secret_goal();
					}
					break;
				}
				case ESCORT_GOAL_SCRAM:
					goal_seg = -3;		//	Kinda a hack.
					Escort_goal_index = goal_seg;
					break;
				case ESCORT_GOAL_BOSS: {
					int	boss_id;

					boss_id = get_boss_id();
					Escort_goal_index = boss_id == -1 ? -1 :
						exists_in_mine(objp->segnum, OBJ_ROBOT, boss_id, -1);
					if (Escort_goal_index > -1) goal_seg = Objects[Escort_goal_index].segnum;
					break;
				}
				default:
					Int3();	//	Oops, Illegal value in Escort_goal_object.
					goal_seg = 0;
					break;
			}
	}
	}

	path_goal_seg = goal_seg;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (using_route_goal)
		path_goal_seg = escort_route_physical_target(
		    objp, goal_seg, Max_escort_length);
#endif

	input_demo_log_escort_goal_probe("resolved", objp, ailp, aip, goal_seg,
		Escort_goal_index);

	if ((Escort_goal_index < 0) && (Escort_goal_index != -3)) {	//	I apologize for this statement -- MK, 09/22/95
		if (Escort_goal_object == ESCORT_GOAL_SECRET) {
			escort_report_secret_goal_failure(Escort_goal_index);
			Looking_for_marker = -1;
		} else if (Escort_goal_index == -1) {
			Last_buddy_message_time = 0;	//	Force this message to get through.
			buddy_goal_message("No %s in mine.", Escort_goal_text[Escort_goal_object-1]);
			Looking_for_marker = -1;
		} else if (Escort_goal_index == -2) {
			Last_buddy_message_time = 0;	//	Force this message to get through.
			buddy_goal_message("Can't reach %s.", Escort_goal_text[Escort_goal_object-1]);
			Looking_for_marker = -1;
		} else
			Int3();

		Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
		Escort_special_goal = -1;
		escort_clear_secret_goal();
	} else {
		if (goal_seg == -3) {
			// SIM RNG: this changes the live scram path the guidebot follows
			create_n_segment_path(objp, 16 + d_rand() * 16, -1);
			aip->path_length = polish_path(objp, &Point_segs[aip->hide_index], aip->path_length);
			input_demo_log_escort_path_state("escort_create_path_to_goal scram", objp);
		} else {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
			if (using_route_goal && Escort_route_avoid_seg >= 0 &&
			    Escort_route_avoid_trigger == Escort_route_goal.objective_trigger &&
			    Escort_route_avoid_wall == Escort_route_goal.objective_wall) {
				if (!create_path_to_segment_avoiding_edges(
				        objp, path_goal_seg, Max_escort_length, 1,
				        Escort_route_avoid_from_seg, Escort_route_avoid_seg,
				        Escort_route_avoid_from_seg2, Escort_route_avoid_seg2)) {
					debug_log(DLOG_GUIDEBOT,
					          "recovery avoid_failed obj=%d seg=%d avoid_edge=%d>%d avoid_edge2=%d>%d goal_seg=%d",
					          objnum, objp->segnum, Escort_route_avoid_from_seg,
					          Escort_route_avoid_seg, Escort_route_avoid_from_seg2,
					          Escort_route_avoid_seg2, goal_seg);
					Escort_route_avoid_from_seg = -1;
					Escort_route_avoid_seg = -1;
					Escort_route_avoid_from_seg2 = -1;
					Escort_route_avoid_seg2 = -1;
					Escort_route_avoid_trigger = -1;
					Escort_route_avoid_wall = -1;
					create_guidebot_route_path_to_segment(
					    objp, path_goal_seg, Max_escort_length, 1);
				}
			} else if (using_route_goal)
				create_guidebot_route_path_to_segment(
				    objp, path_goal_seg, Max_escort_length, 1);
			else if (requested_object && requested_index >= 0 && !(Game_mode & GM_MULTI))
				create_guidebot_direct_path(objp, goal_seg, Max_escort_length);
			else
#endif
				create_path_to_segment(objp, goal_seg, Max_escort_length, 1);	//	MK!: Last parm (safety_flag) used to be 1!!
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
			const int allocated = aip->path_length;
#endif
			if (aip->path_length > 3)
				aip->path_length = polish_path(objp, &Point_segs[aip->hide_index], aip->path_length);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
			if (using_route_goal && !escort_uses_recess_path(objp, path_goal_seg))
				escort_route_align_request_endpoint(objp, allocated);
			if (requested_object)
				escort_route_align_object_contact(objp, requested_index, allocated);
#endif
			input_demo_log_escort_path_state("escort_create_path_to_goal to_segment", objp);
			if ((aip->path_length > 0) && (Point_segs[aip->hide_index + aip->path_length - 1].segnum != path_goal_seg)) {
				{
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
					int partial_seg = Point_segs[aip->hide_index + aip->path_length - 1].segnum;

					if (using_route_goal) {
						debug_log(
						    DLOG_GUIDEBOT,
						    "route_partial_path obj=%d start=%d requested=%d endpoint=%d semantic=%d len=%d",
						    objnum, objp->segnum, path_goal_seg, partial_seg,
						    goal_seg, aip->path_length);
						/* Keep the semantic objective active and follow the usable
						 * portion of the path.  A later trigger, door, or key event
						 * can then extend it without replacing the route with SCRAM. */
						Escort_route_goal.guidance_mode =
						    ESCORT_ROUTE_GUIDANCE_NEAREST_PROGRESS_POINT;
						Escort_route_goal.guidance_seg = partial_seg;
						Escort_route_goal.frontier_player_openable_door = 0;
						path_goal_seg = partial_seg;
					} else
#endif
					{
						fix	dist_to_player;
						Last_buddy_message_time = 0;	//	Force this message to get through.
						if (Escort_goal_object == ESCORT_GOAL_SECRET)
							buddy_goal_message("Can't reach any secrets.");
						else
							buddy_goal_message("Can't reach %s.", Escort_goal_text[Escort_goal_object-1]);
						Looking_for_marker = -1;
						Escort_goal_object = ESCORT_GOAL_SCRAM;
						escort_clear_secret_goal();
						dist_to_player = find_connected_distance(&objp->pos, objp->segnum, &Believed_player_pos, Believed_player_seg, 100, WID_FLY_FLAG);
						if (dist_to_player > MIN_ESCORT_DISTANCE)
							create_path_to_player(objp, Max_escort_length, 1);	//	MK!: Last parm used to be 1!
						else {
							// SIM RNG: this changes the live fallback scram path the guidebot follows
							create_n_segment_path(objp, 8 + d_rand() * 8, -1);
							aip->path_length = polish_path(objp, &Point_segs[aip->hide_index], aip->path_length);
							input_demo_log_escort_path_state("escort_create_path_to_goal fallback_scram", objp);
						}
					}
				}
			}
		}

		ailp->mode = AIM_GOTO_OBJECT;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
		escort_trace_path("created", objp, ailp, aip, goal_seg);
#endif

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
		if (using_route_goal) {
			if (requested_object && escort_route_is_marker_request(Escort_special_goal)) {
				const int number = Escort_special_goal - ESCORT_GOAL_MARKER1 + 1;
				if (Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_MARKER && !escort_route_rejoining() && !Escort_route_goal.frontier_player_openable_door)
					buddy_goal_message("Finding marker %d", number);
				else
					buddy_goal_message("Marker %d: %s", number, escort_get_route_goal_instruction());
			} else if (requested_object) {
				const char *name = Escort_special_goal == ESCORT_GOAL_ENERGY ? "Energy" : "Shield";
				if (Escort_special_goal == ESCORT_GOAL_HOSTAGE)
					name = "Hostage";
				if ((Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_HOSTAGE ||
				     Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_SHIELD ||
				     Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_ENERGY_PICKUP) &&
				    !escort_route_rejoining() && !Escort_route_goal.frontier_player_openable_door)
					buddy_goal_message("Finding %s", name);
				else
					buddy_goal_message("%s: %s", name, escort_get_route_goal_instruction());
			} else if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN) {
				if (Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_ENERGY_CENTER &&
				    !escort_route_rejoining() && !Escort_route_goal.frontier_player_openable_door)
					buddy_goal_message("Finding ENERGY CENTER");
				else
					buddy_goal_message("Energy center: %s", escort_get_route_goal_instruction());
			} else if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT) {
				if (path_goal_seg != goal_seg && !escort_route_publish_reachable_pickup(goal_seg) &&
				    !Escort_route_goal.player_approach_available)
					buddy_goal_message("Can't reach EXIT yet; navigating as close as possible");
				else
					escort_route_announce_exit_goal();
			} else if (path_goal_seg != goal_seg &&
			           !Escort_route_goal.frontier_player_openable_door)
				buddy_goal_message("Can't reach next yet; navigating as close as possible");
			else
				buddy_goal_message("Finding NEXT: %s", escort_get_route_goal_instruction());
		}
		else
#endif
		say_escort_goal(Escort_goal_object);
	}

}

//	-----------------------------------------------------------------------------
//	Escort robot chooses goal object based on owned keys, location.
//	Returns goal object.
int escort_set_goal_object(void)
{
	int key_flags = escort_owned_key_flags();
	if (guidebot_routing_is_enhanced())
		return escort_enhanced_goal_object(key_flags);

	if (Escort_special_goal != -1)
		return ESCORT_GOAL_UNSPECIFIED;
	else if (!(key_flags & PLAYER_FLAGS_BLUE_KEY) && (exists_in_mine(ConsoleObject->segnum, OBJ_POWERUP, POW_KEY_BLUE, -1) != -1))
		return ESCORT_GOAL_BLUE_KEY;
	else if (!(key_flags & PLAYER_FLAGS_GOLD_KEY) && (exists_in_mine(ConsoleObject->segnum, OBJ_POWERUP, POW_KEY_GOLD, -1) != -1))
		return ESCORT_GOAL_GOLD_KEY;
	else if (!(key_flags & PLAYER_FLAGS_RED_KEY) && (exists_in_mine(ConsoleObject->segnum, OBJ_POWERUP, POW_KEY_RED, -1) != -1))
		return ESCORT_GOAL_RED_KEY;
	else if (Control_center_destroyed == 0) {
		if (Num_boss_teleport_segs)
			return ESCORT_GOAL_BOSS;
		else
			return ESCORT_GOAL_CONTROLCEN;
	} else
		return ESCORT_GOAL_EXIT;

}

#define	MAX_ESCORT_TIME_AWAY		(F1_0*4)

fix64	Buddy_last_seen_player = 0, Buddy_last_player_path_created;

//	-----------------------------------------------------------------------------
int time_to_visit_player(object *objp, ai_local *ailp, ai_static *aip)
{
	//	Note: This one has highest priority because, even if already going towards player,
	//	might be necessary to create a new path, as player can move.
	if (GameTime64 - Buddy_last_seen_player > MAX_ESCORT_TIME_AWAY)
		if (GameTime64 - Buddy_last_player_path_created > F1_0)
			return 1;

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	/* A nearby visible player is already following the objective route */
	if (guidebot_routing_is_enhanced() && Escort_route_goal.active && Buddy_last_seen_player == GameTime64 &&
	    vm_vec_dist_quick(&objp->pos, &ConsoleObject->pos) < MIN_ESCORT_DISTANCE &&
	    guidebot_route_waypoint_leg_clear(objp, &objp->pos, objp->segnum, &ConsoleObject->pos))
		return 0;
#endif

	if (ailp->mode == AIM_GOTO_PLAYER)
		return 0;

	if (objp->segnum == ConsoleObject->segnum)
		return 0;

	if (aip->cur_path_index < aip->path_length/2)
		return 0;
	
	return 1;
}

int	Buddy_objnum;
fix64	Last_come_back_message_time = 0;

fix64	Buddy_last_missile_time;
extern fix64	Re_init_thief_time;

void escort_get_input_demo_checkpoint_state(input_demo_checkpoint_escort_state *escort_state)
{
	if (!escort_state)
		return;

	input_demo_checkpoint_escort_state_clear(escort_state);
	escort_state->valid = 1;
	escort_state->buddy_allowed_to_talk = Buddy_allowed_to_talk;
	escort_state->buddy_last_seen_player = Buddy_last_seen_player;
	escort_state->buddy_last_player_path_created = Buddy_last_player_path_created;
	escort_state->escort_kill_object = Escort_kill_object;
	escort_state->escort_last_path_created = Escort_last_path_created;
	escort_state->escort_goal_object = Escort_goal_object;
	escort_state->escort_special_goal = Escort_special_goal;
	escort_state->escort_goal_index = Escort_goal_index;
	escort_state->buddy_messages_suppressed = Buddy_messages_suppressed;
	escort_state->buddy_sorry_time = Buddy_sorry_time;
	escort_state->looking_for_marker = Looking_for_marker;
	escort_state->last_buddy_key = Last_buddy_key;
	escort_state->last_buddy_message_time = Last_buddy_message_time;
	escort_state->last_come_back_message_time = Last_come_back_message_time;
	escort_state->buddy_last_missile_time = Buddy_last_missile_time;
#ifdef NETWORK
	escort_state->escort_owner_player = Escort_owner_player;
#endif
}

void escort_get_input_demo_checkpoint_thief_state(input_demo_checkpoint_thief_state *thief_state)
{
	if (!thief_state)
		return;

	input_demo_checkpoint_thief_state_clear(thief_state);
	thief_state->valid = 1;
	thief_state->stolen_item_index = Stolen_item_index;
	thief_state->re_init_thief_time = Re_init_thief_time;
	thief_state->last_thief_hit_time = Last_thief_hit_time;
}

#ifdef NETWORK
static void escort_validate_owner_after_restore(void)
{
	if (!(Game_mode & GM_MULTI_COOP))
		return;
	if ((Escort_owner_player < -1) ||
	    ((Escort_owner_player >= 0) && !escort_owner_candidate_eligible(Escort_owner_player)))
		Escort_owner_player = -1;
}

static void escort_restore_companion_robot_control(void)
{
	if (!(Game_mode & GM_MULTI_COOP))
		return;
	escort_validate_owner_after_restore();
	if (!escort_refresh_buddy_objnum())
		return;
	multi_restore_companion_robot_control(Buddy_objnum, Escort_owner_player);
}
#endif

#ifdef __ANDROID__
#include "android_save_probe.h"
#endif

void escort_capture_runtime_state(guidebot_escort_state *state)
{
#if MAX_STOLEN_ITEMS != GUIDEBOT_ESCORT_STOLEN_SLOTS
#error "Guidebot escort snapshot inventory does not match the native owner"
#endif
#define ESCORT_FIELD(type, name, kind) state->name = name;
#define ESCORT_LIMIT(type, name, kind, low, high) ESCORT_FIELD(type, name, kind)
#define ESCORT_TEXT(name, capacity) memcpy(state->name, name, sizeof(state->name));
#include "guidebot_escort_state_members.h"
#undef ESCORT_FIELD
#undef ESCORT_LIMIT
#undef ESCORT_TEXT

	memcpy(state->stolen, Stolen_items, sizeof(state->stolen));
	state->persistent_message = escort_goal_message_persistent();
}

int escort_save_runtime(guidebot_save_stream *s)
{
#define ESCORT_FIELD(type, name, kind) GB_FIELD(s, name, kind);
#define ESCORT_LIMIT(type, name, kind, low, high) GB_LIMIT(s, name, kind, low, high);
#define ESCORT_TEXT(name, capacity) GB_TEXT(s, name);
#include "guidebot_escort_state_members.h"
#undef ESCORT_FIELD
#undef ESCORT_LIMIT
#undef ESCORT_TEXT
#ifdef __ANDROID__
	if (s->writing) android_save_probe_mark("runtime_fixed");
#endif
	/* Framing lets metadata-only builds consume saves from live-routing builds */
	{
		unsigned int route_bytes = 0;
		guidebot_save_stream field;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		if (s->writing) {
			/* Preserve the earlier frame for saves with only landing data. */
			s->omit_guided_launch = !level_metadata_has_guided_launch();
			s->omit_landing_departures = s->omit_guided_launch && !level_metadata_has_landing_departures();
			guidebot_save_stream measure = *s;
			measure.writing = 2;
			measure.bytes = 0;
			escort_route_save_runtime(&measure);
#ifdef __ANDROID__
			if (s->writing) android_save_probe_mark("route_measure");
#endif
			level_metadata_save_runtime(&measure);
#ifdef __ANDROID__
			if (s->writing) android_save_probe_mark("metadata_measure");
#endif
			if (!measure.ok || measure.bytes > 2 * 1024 * 1024) return s->ok = 0;
			route_bytes = (unsigned int)measure.bytes;
		}
#endif
		field = *s;
		field.apply = 1;
		GB_LIMIT(&field, route_bytes, GB_UNSIGNED, 0, 2 * 1024 * 1024);
		s->ok = field.ok;
		s->bytes = field.bytes;
		if (route_bytes && s->ok) {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			const size_t start = s->bytes;
			if (!s->writing) {
				/* Each metadata layout has exact lengths for current and
				 * classic trigger capacities. The tag confirms the layout. */
				guidebot_save_stream measure = *s;
				measure.writing = 2;
				measure.bytes = 0;
				measure.trigger_capacity = 0;
				measure.omit_landing_departures = measure.omit_guided_launch = 0;
				escort_route_save_runtime(&measure);
				level_metadata_save_runtime(&measure);
				if (!measure.ok) return s->ok = 0;
				s->trigger_capacity = 0;
				s->omit_landing_departures = s->omit_guided_launch = 0;
				const size_t old_trigger_delta = MAX_TRIGGERS - DXX_CLASSIC_MAX_TRIGGERS;
				if (route_bytes != measure.bytes && route_bytes + old_trigger_delta != measure.bytes) {
					const size_t launches = level_metadata_launch_payload_size();
					if (launches > measure.bytes) return s->ok = 0;
					s->omit_guided_launch = 1;
					if (route_bytes + launches == measure.bytes || route_bytes + old_trigger_delta + launches == measure.bytes) {
						measure.bytes -= launches;
					} else {
						const size_t extension = level_metadata_landing_payload_size();
						if (extension > measure.bytes) return s->ok = 0;
						measure.bytes -= extension;
						s->omit_landing_departures = 1;
					}
				}
				if (route_bytes != measure.bytes) {
					if (MAX_TRIGGERS > DXX_CLASSIC_MAX_TRIGGERS &&
					    route_bytes + (MAX_TRIGGERS - DXX_CLASSIC_MAX_TRIGGERS) == measure.bytes)
						s->trigger_capacity = DXX_CLASSIC_MAX_TRIGGERS;
					else {
						guidebot_save_failure(s, "route frame size");
						return s->ok = 0;
					}
				}
			}
			escort_route_save_runtime(s);
#ifdef __ANDROID__
			if (s->writing) android_save_probe_mark("route_write");
#endif
			level_metadata_save_runtime(s);
#ifdef __ANDROID__
			if (s->writing) android_save_probe_mark("metadata_write");
#endif
			if (s->bytes - start != route_bytes) s->ok = 0;
#else
			unsigned char skipped[4096];
			while (route_bytes && s->ok) {
				const size_t count = route_bytes < sizeof(skipped) ? route_bytes : sizeof(skipped);
				guidebot_save_bytes(s, skipped, count);
				route_bytes -= (unsigned int)count;
			}
#endif
		}
	}
	return s->ok;
}

void escort_rebuild_runtime_state_after_restore(int preserve_runtime)
{
	if (preserve_runtime) {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		Escort_route_target_mode_restore_pending = 0;
#endif
#ifdef NETWORK
		escort_restore_companion_robot_control();
#endif
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
		escort_route_restore_object_request();
#endif
		return;
	}
	escort_goal_message_reset();
	ai_local *ailp = NULL;
	object *buddy_objp = NULL;
	input_demo_checkpoint_escort_state checkpoint_escort_state;
	input_demo_checkpoint_thief_state checkpoint_thief_state;
	int have_checkpoint_escort_state;
	int have_checkpoint_thief_state;
	fix64 raw_time_player_seen;
	fix64 raw_escort_last_path_created;
	int i;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	int preserve_route_target_mode = Escort_route_target_mode_restore_pending;
	Escort_route_target_mode_restore_pending = 0;
	escort_route_note_replan("save_restore");
#endif

	input_demo_reset_escort_state_probes();
	input_demo_checkpoint_escort_state_clear(&checkpoint_escort_state);
	input_demo_checkpoint_thief_state_clear(&checkpoint_thief_state);
	have_checkpoint_escort_state = input_demo_replay_get_checkpoint_escort_state(&checkpoint_escort_state);
	have_checkpoint_thief_state = input_demo_replay_get_checkpoint_thief_state(&checkpoint_thief_state);

	Buddy_objnum = -1;
	Buddy_last_seen_player = 0;
	Buddy_last_player_path_created = 0;
	Last_come_back_message_time = 0;
	Buddy_last_missile_time = 0;

	for (i = 0; i <= Highest_object_index; i++)
		if (escort_is_companion_object(i) || escort_is_docked_object(i)) {
			Buddy_objnum = i;
			break;
		}

	if (escort_buddy_is_docked()) {
		Buddy_allowed_to_talk = 0;
		Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
		Escort_special_goal = -1;
		Escort_goal_index = -1;
		return;
	}

	if (Buddy_objnum != -1) {
		buddy_objp = &Objects[Buddy_objnum];
		ailp = &Ai_local_info[Buddy_objnum];
	}

	if (have_checkpoint_thief_state) {
		if (thief_stolen_item_index_is_valid(checkpoint_thief_state.stolen_item_index))
			Stolen_item_index = checkpoint_thief_state.stolen_item_index;
		else
			Stolen_item_index = 0;
		Re_init_thief_time = checkpoint_thief_state.re_init_thief_time;
		Last_thief_hit_time = checkpoint_thief_state.last_thief_hit_time;
	}

	if (have_checkpoint_escort_state) {
		Buddy_allowed_to_talk = checkpoint_escort_state.buddy_allowed_to_talk;
		Buddy_last_seen_player = checkpoint_escort_state.buddy_last_seen_player;
		Buddy_last_player_path_created = checkpoint_escort_state.buddy_last_player_path_created;
		if (checkpoint_escort_state.escort_kill_object != INPUT_DEMO_CHECKPOINT_ESCORT_INT_UNSET)
			Escort_kill_object = checkpoint_escort_state.escort_kill_object;
		Escort_last_path_created = checkpoint_escort_state.escort_last_path_created;
		if (checkpoint_escort_state.escort_goal_object != INPUT_DEMO_CHECKPOINT_ESCORT_INT_UNSET)
			Escort_goal_object = checkpoint_escort_state.escort_goal_object;
		if (checkpoint_escort_state.escort_special_goal != INPUT_DEMO_CHECKPOINT_ESCORT_INT_UNSET)
			Escort_special_goal = checkpoint_escort_state.escort_special_goal;
		if (checkpoint_escort_state.escort_goal_index != INPUT_DEMO_CHECKPOINT_ESCORT_INT_UNSET)
			Escort_goal_index = checkpoint_escort_state.escort_goal_index;
		if (checkpoint_escort_state.buddy_messages_suppressed != INPUT_DEMO_CHECKPOINT_ESCORT_INT_UNSET)
			Buddy_messages_suppressed = checkpoint_escort_state.buddy_messages_suppressed;
		if (checkpoint_escort_state.buddy_sorry_time != INPUT_DEMO_CHECKPOINT_ESCORT_I64_UNSET)
			Buddy_sorry_time = checkpoint_escort_state.buddy_sorry_time;
		if (checkpoint_escort_state.looking_for_marker != INPUT_DEMO_CHECKPOINT_ESCORT_INT_UNSET)
			Looking_for_marker = checkpoint_escort_state.looking_for_marker;
		if (checkpoint_escort_state.last_buddy_key != INPUT_DEMO_CHECKPOINT_ESCORT_INT_UNSET)
			Last_buddy_key = checkpoint_escort_state.last_buddy_key;
		if (checkpoint_escort_state.last_buddy_message_time != INPUT_DEMO_CHECKPOINT_ESCORT_I64_UNSET)
			Last_buddy_message_time = checkpoint_escort_state.last_buddy_message_time;
		Last_come_back_message_time = checkpoint_escort_state.last_come_back_message_time;
		Buddy_last_missile_time = checkpoint_escort_state.buddy_last_missile_time;
	#ifdef NETWORK
		if (checkpoint_escort_state.escort_owner_player != INPUT_DEMO_CHECKPOINT_ESCORT_INT_UNSET)
			Escort_owner_player = checkpoint_escort_state.escort_owner_player;
	#endif
		input_demo_log_escort_restore_checkpoint(buddy_objp, ailp,
			have_checkpoint_thief_state, Buddy_messages_suppressed,
			Buddy_sorry_time, Looking_for_marker, Last_buddy_key,
			Last_buddy_message_time, Last_come_back_message_time,
			Buddy_last_missile_time, Re_init_thief_time,
			Last_thief_hit_time);
#ifdef NETWORK
		escort_restore_companion_robot_control();
#endif
		return;
	}

	if (Buddy_objnum == -1)
		return;

	raw_time_player_seen = ailp->time_player_seen;
	raw_escort_last_path_created = Escort_last_path_created;
#ifdef NETWORK
	escort_validate_owner_after_restore();
#endif
#if defined(__ANDROID__) && defined(NETWORK)
	/* Co-op metadata already restored release state. Deploy can place a free
	 * companion near an intact cage, which must not imprison him on rollback */
	if (!(Game_mode & GM_MULTI_COOP))
#endif
	Buddy_allowed_to_talk = 0;
	ok_for_buddy_to_talk();
	Buddy_last_seen_player = ailp->time_player_seen;
	if (Buddy_last_seen_player > GameTime64)
		Buddy_last_seen_player = GameTime64;
	if ((Buddy_last_seen_player < GameTime64 - MAX_ESCORT_TIME_AWAY) && ailp->previous_visibility)
		Buddy_last_seen_player = GameTime64;
	if (Buddy_last_seen_player < 0)
		Buddy_last_seen_player = 0;

	Buddy_last_player_path_created = Escort_last_path_created;
	if ((ailp->mode == AIM_GOTO_PLAYER) && (Buddy_last_player_path_created < GameTime64 - F1_0))
		Buddy_last_player_path_created = GameTime64;
	if (Buddy_last_player_path_created > GameTime64)
		Buddy_last_player_path_created = GameTime64;
	if (Buddy_last_player_path_created < 0)
		Buddy_last_player_path_created = 0;

	Last_come_back_message_time = Buddy_last_player_path_created;
	if (!input_demo_replay_is_loaded()) {
		Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
		Escort_special_goal = -1;
		Escort_goal_index = -1;
		escort_clear_secret_goal();
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
		if (!preserve_route_target_mode)
			escort_route_set_target_mode(ESCORT_ROUTE_TARGET_END_OF_LEVEL);
		escort_route_clear_goal();
#endif
	}
#ifdef NETWORK
	escort_restore_companion_robot_control();
#endif
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	/* Publish guidance from the restored world before any consumer can reuse the
	 * pre-restore decision.  Coop nonowners return without planning. */
	if (!input_demo_replay_is_loaded())
		escort_route_refresh_metadata();
#endif
	input_demo_log_escort_restore_normalization(buddy_objp, ailp, raw_time_player_seen, raw_escort_last_path_created);
	input_demo_log_escort_restore_state(buddy_objp, ailp);
}

//	-----------------------------------------------------------------------------
void bash_buddy_weapon_info(int weapon_objnum)
{
	object	*objp = &Objects[weapon_objnum];

	objp->ctype.laser_info.parent_num = ConsoleObject-Objects;
	objp->ctype.laser_info.parent_type = OBJ_PLAYER;
	objp->ctype.laser_info.parent_signature = ConsoleObject->signature;
#ifdef DXX_PUMO_CONTACT_DEVELOPER_PROBE
	xl_weapon_lifecycle_emit(XL_WEAPON_BUDDY_PARENT, weapon_objnum, ConsoleObject - Objects);
#endif
}

//	-----------------------------------------------------------------------------
int maybe_buddy_fire_mega(int objnum)
{
	object	*objp = &Objects[objnum];
	object	*buddy_objp = &Objects[Buddy_objnum];
	fix		dist, dot;
	vms_vector	vec_to_robot;
	int		weapon_objnum;

	vm_vec_sub(&vec_to_robot, &buddy_objp->pos, &objp->pos);
	dist = vm_vec_normalize_quick(&vec_to_robot);

	if (dist > F1_0*100)
		return 0;

	dot = vm_vec_dot(&vec_to_robot, &buddy_objp->orient.fvec);

	if (dot < F1_0/2)
		return 0;

	if (!object_to_object_visibility(buddy_objp, objp, FQ_TRANSWALL))
		return 0;

	if (Weapon_info[MEGA_ID].render_type == 0) {
		con_printf(CON_VERBOSE, "Buddy can't fire mega (shareware)\n");
		buddy_message("CLICK!");
		return 0;
	}

	buddy_message("GAHOOGA!");

	weapon_objnum = Laser_create_new_easy( &buddy_objp->orient.fvec, &buddy_objp->pos, objnum, MEGA_ID, 1);

	if (weapon_objnum != -1)
		bash_buddy_weapon_info(weapon_objnum);

	return 1;
}

//-----------------------------------------------------------------------------
int maybe_buddy_fire_smart(int objnum)
{
	object	*objp = &Objects[objnum];
	object	*buddy_objp = &Objects[Buddy_objnum];
	fix		dist;
	int		weapon_objnum;

	dist = vm_vec_dist_quick(&buddy_objp->pos, &objp->pos);

	if (dist > F1_0*80)
		return 0;

	if (!object_to_object_visibility(buddy_objp, objp, FQ_TRANSWALL))
		return 0;

	buddy_message("WHAMMO!");

	weapon_objnum = Laser_create_new_easy( &buddy_objp->orient.fvec, &buddy_objp->pos, objnum, SMART_ID, 1);

	if (weapon_objnum != -1)
		bash_buddy_weapon_info(weapon_objnum);

	return 1;
}

//	-----------------------------------------------------------------------------
void do_buddy_dude_stuff(void)
{
	int	i;

	if (!ok_for_buddy_to_talk())
		return;

	if (Buddy_last_missile_time > GameTime64)
		Buddy_last_missile_time = 0;

	if (Buddy_last_missile_time + F1_0*2 < GameTime64) {
		//	See if a robot potentially in view cone
		for (i=0; i<=Highest_object_index; i++)
			if ((Objects[i].type == OBJ_ROBOT) && !Robot_info[Objects[i].id].companion)
				if (maybe_buddy_fire_mega(i)) {
					Buddy_last_missile_time = GameTime64;
					return;
				}

		//	See if a robot near enough that buddy should fire smart missile
		for (i=0; i<=Highest_object_index; i++)
			if ((Objects[i].type == OBJ_ROBOT) && !Robot_info[Objects[i].id].companion)
				if (maybe_buddy_fire_smart(i)) {
					Buddy_last_missile_time = GameTime64;
					return;
				}

	}
}

//	-----------------------------------------------------------------------------
//	Called every frame (or something).
static int escort_should_wander_after_goal_path(const ai_static *aip)
{
	if (aip->path_length >= 3)
		return 0;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (escort_route_rejoining())
		return 0;
	/* Keep a valid one-edge route to the next room and let arrivals start their local patrol */
	if (guidebot_routing_is_enhanced() && Escort_route_goal.active &&
	    aip->path_length == 2 && aip->hide_index >= 0 &&
	    Point_segs[aip->hide_index].segnum != Escort_route_goal.guidance_seg &&
	    Point_segs[aip->hide_index + 1].segnum == Escort_route_goal.guidance_seg)
		return 0;
#endif
	return 1;
}

void do_escort_frame(object *objp, fix dist_to_player, int player_visibility)
{
	int			objnum = objp-Objects;
	ai_static	*aip = &objp->ctype.ai_info;
	ai_local		*ailp = &Ai_local_info[objnum];
	unsigned int replay_rng_state = 0;
	unsigned int replay_rng_call_count = 0;
	int player_rejoined = 0;
	int replay_should_visit_player = 0;
	fix64 replay_since_seen = 0;
	fix64 replay_since_player_path = 0;
	int replay_visit_away_gate = 0;
	int replay_visit_recent_path_gate = 0;
	int replay_visit_goto_player_gate = 0;
	int replay_visit_same_seg_gate = 0;
	int replay_visit_early_path_gate = 0;
	int replay_player_seg = -1;
	int replay_believed_seg = -1;
	int replay_state_probe_active = input_demo_trace_escort_active() &&
		Robot_info[objp->id].companion;
	int replay_rng_probe_active = input_demo_trace_escort_active() &&
		Robot_info[objp->id].companion && d_rand_get_state(&replay_rng_state);
	if (replay_rng_probe_active)
		replay_rng_call_count = d_rand_get_call_count();

	Buddy_objnum = objp-Objects;
	if (Escort_special_goal == ESCORT_GOAL_RECALL) {
		fix dock_distance = objp->size + ConsoleObject->size + F1_0;

		if (objp->segnum == ConsoleObject->segnum && dist_to_player <= dock_distance) {
#ifdef NETWORK
			if (Game_mode & GM_MULTI_COOP) {
				Escort_special_goal = -1;
				escort_request_docked_state(1);
			} else
#endif
			{
				escort_apply_docked_state(1);
				HUD_init_message(HM_DEFAULT, "%s docked", PlayerCfg.GuidebotName);
			}
			return;
		}
		if (Escort_last_path_created + F1_0 < GameTime64 || aip->path_length == 0) {
			create_path_to_player(objp, Max_escort_length, 1);
			aip->path_length = polish_path(objp, &Point_segs[aip->hide_index], aip->path_length);
			ailp->mode = AIM_GOTO_PLAYER;
			Escort_last_path_created = GameTime64;
		}
		return;
	}
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (!guidebot_routing_is_enhanced() && ailp->mode == AIM_GOTO_PLAYER &&
	    Escort_special_goal != ESCORT_GOAL_SCRAM)
		escort_goal_message_returning();
	escort_route_frame(objp, dist_to_player, player_visibility);
#endif

	if (player_visibility) {
		Buddy_last_seen_player = GameTime64;
		if (Players[Player_num].flags & PLAYER_FLAGS_HEADLIGHT_ON)	//	DAMN! MK, stupid bug, fixed 12/08/95, changed PLAYER_FLAGS_HEADLIGHT to PLAYER_FLAGS_HEADLIGHT_ON
			if (f2i(Players[Player_num].energy) < 40)
				if ((f2i(Players[Player_num].energy)/2) & 2)
					if (!Player_is_dead)
						buddy_message("Hey, your headlight's on!");

	}

	if (cheats.buddyangry)
		do_buddy_dude_stuff();

	if (Buddy_sorry_time + F1_0 > GameTime64) {
		Last_buddy_message_time = 0;	//	Force this message to get through.
		if (Buddy_sorry_time < GameTime64 + F1_0*2)
			buddy_message("Oops, sorry 'bout that...");
		Buddy_sorry_time = -F1_0*2;
	}

	//	If buddy not allowed to talk, then he is locked in his room.  Make him mostly do nothing unless you're nearby.
	if (!Buddy_allowed_to_talk)
		if (dist_to_player > F1_0*100 && FrameTime > 0)
			aip->SKIP_AI_COUNT = (F1_0/4)/FrameTime;

	//	AIM_WANDER has been co-opted for buddy behavior (didn't want to modify aistruct.h)
	//	It means the object has been told to get lost and has come to the end of its path.
	//	If the player is now visible, then create a path.
	if (ailp->mode == AIM_WANDER)
		if (player_visibility) {
			// SIM RNG: this changes the live rejoin path the guidebot follows
			create_n_segment_path(objp, 16 + d_rand() * 16, -1);
			aip->path_length = polish_path(objp, &Point_segs[aip->hide_index], aip->path_length);
			if (replay_rng_probe_active)
				input_demo_log_escort_rng_progress("after AIM_WANDER create_n_segment_path", &replay_rng_state, &replay_rng_call_count);
		}

	if (Escort_special_goal == ESCORT_GOAL_SCRAM) {
		if (player_visibility)
			if (Escort_last_path_created + F1_0*3 < GameTime64) {
				// SIM RNG: this changes the live scram path the guidebot follows
				create_n_segment_path(objp, 10 + d_rand() * 16, ConsoleObject->segnum);
				Escort_last_path_created = GameTime64;
				if (replay_rng_probe_active)
					input_demo_log_escort_rng_progress("after ESCORT_GOAL_SCRAM create_n_segment_path", &replay_rng_state, &replay_rng_call_count);
			}

		return;
	}

	//	Force checking for new goal every 5 seconds, and create new path, if necessary.
	if (((Escort_special_goal != ESCORT_GOAL_SCRAM) &&
	     ((Escort_last_path_created + F1_0*5) < GameTime64)) ||
		((Escort_special_goal == ESCORT_GOAL_SCRAM) && ((Escort_last_path_created + F1_0*15) < GameTime64))) {
		if (replay_state_probe_active)
			input_demo_log_escort_goal_reset();
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
		escort_trace_navigation_reset("periodic_goal_refresh", objp, ailp, aip);
#endif
		Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
		Escort_last_path_created = GameTime64;
	}
	if (replay_state_probe_active) {
		replay_player_seg = ConsoleObject->segnum;
		replay_believed_seg = Believed_player_seg;
		input_demo_log_escort_segment_change(objp, ailp, aip, replay_player_seg, replay_believed_seg);
		replay_since_seen = GameTime64 - Buddy_last_seen_player;
		replay_since_player_path = GameTime64 - Buddy_last_player_path_created;
		replay_visit_away_gate = replay_since_seen > MAX_ESCORT_TIME_AWAY;
		replay_visit_recent_path_gate = replay_since_player_path <= F1_0;
		replay_visit_goto_player_gate = ailp->mode == AIM_GOTO_PLAYER;
		replay_visit_same_seg_gate = objp->segnum == replay_player_seg;
		replay_visit_early_path_gate = aip->cur_path_index < aip->path_length/2;
		replay_should_visit_player = (Escort_special_goal != ESCORT_GOAL_SCRAM) && time_to_visit_player(objp, ailp, aip);
		input_demo_log_escort_visit_change(objp, ailp, aip, replay_player_seg, replay_believed_seg,
			replay_visit_away_gate, replay_visit_recent_path_gate, replay_visit_goto_player_gate,
			replay_visit_same_seg_gate, replay_visit_early_path_gate, replay_should_visit_player);
	}
	if (replay_state_probe_active)
		input_demo_log_escort_state(objp, ailp, aip, dist_to_player, player_visibility,
			replay_should_visit_player, replay_since_seen, replay_since_player_path,
			replay_visit_away_gate, replay_visit_recent_path_gate,
			replay_visit_goto_player_gate, replay_visit_same_seg_gate,
			replay_visit_early_path_gate);

	if (ailp->mode == AIM_GOTO_PLAYER) {
		player_rejoined = dist_to_player < MIN_ESCORT_DISTANCE;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		/* Meeting the player ends the return trip, regardless of path progress */
		if (guidebot_routing_is_enhanced())
			player_rejoined = player_visibility &&
			    vm_vec_dist_quick(&objp->pos, &ConsoleObject->pos) < MIN_ESCORT_DISTANCE - F1_0/4 &&
			    guidebot_route_waypoint_leg_clear(objp, &objp->pos, objp->segnum, &ConsoleObject->pos);
#endif
	}

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	/* A player who just teleported cannot be reached by the normal return
	 * path. Keep following the verified contact until the robot crosses. */
	const int rejoining = escort_route_rejoining();
	if (rejoining)
		ailp->mode = AIM_GOTO_OBJECT;
#else
	const int rejoining = 0;
#endif
	if (!rejoining && (Escort_special_goal != ESCORT_GOAL_SCRAM) && (replay_state_probe_active ? replay_should_visit_player : time_to_visit_player(objp, ailp, aip))) {
		int	max_len;

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
		escort_trace_navigation_reset(
		    GameTime64 - Buddy_last_seen_player > MAX_ESCORT_TIME_AWAY &&
		            GameTime64 - Buddy_last_player_path_created > F1_0 ?
		        "visit_player_away_timeout" :
		        "visit_player_path_midpoint",
		    objp, ailp, aip);
#endif
		Buddy_last_player_path_created = GameTime64;
		ailp->mode = AIM_GOTO_PLAYER;
		if (!player_visibility) {
			if ((Last_come_back_message_time + F1_0 < GameTime64) || (Last_come_back_message_time > GameTime64)) {
				buddy_goal_message("Coming back to get you.");
				Last_come_back_message_time = GameTime64;
			}
		}
		//	No point in Buddy creating very long path if he's not allowed to talk.  Really kills framerate.
		max_len = Max_escort_length;
		if (!Buddy_allowed_to_talk)
			max_len = 3;
		create_path_to_player(objp, max_len, 1);	//	MK!: Last parm used to be 1!
		aip->path_length = polish_path(objp, &Point_segs[aip->hide_index], aip->path_length);
		input_demo_log_escort_path_state("time_to_visit_player final", objp);
		if (replay_rng_probe_active)
			input_demo_log_escort_rng_progress("after time_to_visit_player create_path_to_player", &replay_rng_state, &replay_rng_call_count);
		ailp->mode = AIM_GOTO_PLAYER;
	} else if (!rejoining && GameTime64 - Buddy_last_seen_player > MAX_ESCORT_TIME_AWAY) {
		//	This is to prevent buddy from looking for a goal, which he will do because we only allow path creation once/second.
		return;
	} else if (player_rejoined) {
		Escort_goal_object = escort_set_goal_object();
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
		if (!escort_goal_request_is_pathable(Escort_goal_object, Escort_special_goal))
			return;
		if (Escort_route_goal.active &&
		    !escort_route_path_recalc_begin("player_rejoined"))
			return;
#endif
		ailp->mode = AIM_GOTO_OBJECT;		//	May look stupid to be before path creation, but ai_door_is_openable uses mode to determine what doors can be got through
		escort_create_path_to_goal(objp);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
		if (guidebot_routing_is_enhanced() && escort_route_request_pending())
			return;
#endif
		if (replay_rng_probe_active)
			input_demo_log_escort_rng_progress("after AIM_GOTO_PLAYER escort_create_path_to_goal", &replay_rng_state, &replay_rng_call_count);
		aip->path_length = polish_path(objp, &Point_segs[aip->hide_index], aip->path_length);
			input_demo_log_escort_path_state("AIM_GOTO_PLAYER final", objp);
		if (escort_should_wander_after_goal_path(aip)) {
			create_n_segment_path(objp, 5, Believed_player_seg);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
			escort_trace_path("short_path_fallback", objp, ailp, aip,
			                  Escort_goal_index);
#endif
				input_demo_log_escort_path_state("AIM_GOTO_PLAYER fallback", objp);
			if (replay_rng_probe_active)
				input_demo_log_escort_rng_progress("after AIM_GOTO_PLAYER fallback create_n_segment_path", &replay_rng_state, &replay_rng_call_count);
		}
		ailp->mode = AIM_GOTO_OBJECT;
	} else if (Escort_goal_object == ESCORT_GOAL_UNSPECIFIED) {
		if ((ailp->mode != AIM_GOTO_PLAYER) || player_rejoined) {
			Escort_goal_object = escort_set_goal_object();
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
			if (!escort_goal_request_is_pathable(Escort_goal_object, Escort_special_goal))
				return;
			if (Escort_route_goal.active &&
			    !escort_route_path_recalc_begin("unspecified_goal"))
				return;
#endif
			ailp->mode = AIM_GOTO_OBJECT;		//	May look stupid to be before path creation, but ai_door_is_openable uses mode to determine what doors can be got through
			escort_create_path_to_goal(objp);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
			if (guidebot_routing_is_enhanced() && escort_route_request_pending())
				return;
#endif
			if (replay_rng_probe_active)
				input_demo_log_escort_rng_progress("after unspecified escort_create_path_to_goal", &replay_rng_state, &replay_rng_call_count);
			aip->path_length = polish_path(objp, &Point_segs[aip->hide_index], aip->path_length);
			input_demo_log_escort_path_state("unspecified goal final", objp);
			if (escort_should_wander_after_goal_path(aip)) {
				create_n_segment_path(objp, 5, Believed_player_seg);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
				escort_trace_path("short_path_fallback", objp, ailp, aip,
				                  Escort_goal_index);
#endif
				input_demo_log_escort_path_state("unspecified fallback", objp);
				if (replay_rng_probe_active)
					input_demo_log_escort_rng_progress("after unspecified fallback create_n_segment_path", &replay_rng_state, &replay_rng_call_count);
			}
			ailp->mode = AIM_GOTO_OBJECT;
		}
	}
}

void invalidate_escort_goal(void)
{
	Escort_goal_object = -1;
}

const char *escort_current_goal_label(void)
{
	return Escort_goal_object > 0 && Escort_goal_object <= MAX_ESCORT_GOALS ?
	    Escort_goal_text[Escort_goal_object - 1] : "follow / idle";
}

void escort_note_player_key_flags(int old_flags, int new_flags)
{
	escort_note_player_key_flags_for_player(Player_num, old_flags, new_flags);
}

void escort_note_player_key_flags_for_player(int pnum, int old_flags, int new_flags)
{
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	int objective_key_flag;
#endif

	if ((old_flags ^ new_flags) & ESCORT_KEY_FLAGS) {
#ifdef NETWORK
		if ((Game_mode & GM_MULTI_COOP) &&
		    !escort_owner_key_change_relevant(pnum, escort_key_owner_player())) {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
			Escort_route_ignored_nonowner_key_change_count++;
#endif
			return;
		}
#else
		(void) pnum;
#endif
		invalidate_escort_goal();
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
		objective_key_flag = 0;
		if (Escort_route_goal.active &&
		    Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_KEY)
			objective_key_flag = escort_route_key_flag(
			    Escort_route_goal.objective_key_index);
		escort_route_record_event(
		    ESCORT_ROUTE_EVENT_OBJECT,
		    &Escort_route_object_generation,
		    escort_route_key_change_matches_objective(
		        old_flags, new_flags, objective_key_flag));
		escort_route_invalidate_request();
		escort_route_note_replan("key_change");
#endif
	}
}

void escort_note_boss_teleported(int objnum)
{
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (objnum < 0 || objnum > Highest_object_index ||
	    Objects[objnum].type != OBJ_ROBOT ||
	    !Robot_info[Objects[objnum].id].boss_flag ||
	    !Escort_route_goal.active ||
	    Escort_route_goal.objective_kind != LEVEL_METADATA_ROUTE_BOSS)
		return;
#ifdef NETWORK
	if ((Game_mode & GM_MULTI_COOP) && Escort_owner_player != Player_num)
		return;
#endif
	Escort_route_goal.target_seg = Objects[objnum].segnum;
	Escort_route_goal.objective_seg = Objects[objnum].segnum;
	Escort_last_path_created = 0;
	Escort_route_boss_move_invalidation_count++;
#else
	(void) objnum;
#endif
}

//	-------------------------------------------------------------------------------------------------
void do_snipe_frame(object *objp, fix dist_to_player, int player_visibility, vms_vector *vec_to_player)
{
	int			objnum = objp-Objects;
	ai_local		*ailp = &Ai_local_info[objnum];
	fix			connected_distance;
	int			replay_snipe_probe_active = input_demo_trace_snipe_detail_active(objp);

	if (replay_snipe_probe_active)
		input_demo_log_snipe_detail_probe(1,
			"entry", objp, ailp, player_visibility, dist_to_player);

	if (dist_to_player > F1_0*500)
		return;

	switch (ailp->mode) {
		case AIM_SNIPE_WAIT:
			if ((dist_to_player > F1_0*50) && (ailp->next_action_time > 0))
				return;

			ailp->next_action_time = SNIPE_WAIT_TIME;

			connected_distance = find_connected_distance(&objp->pos, objp->segnum, &Believed_player_pos, Believed_player_seg, 30, WID_FLY_FLAG);
			if (connected_distance < F1_0*500) {
				create_path_to_player(objp, 30, 1);
				ailp->mode = AIM_SNIPE_ATTACK;
				ailp->next_action_time = SNIPE_ATTACK_TIME;	//	have up to 10 seconds to find player.
			}
			break;

		case AIM_SNIPE_RETREAT:
		case AIM_SNIPE_RETREAT_BACKWARDS:
			if (ailp->next_action_time < 0) {
				ailp->mode = AIM_SNIPE_WAIT;
				ailp->next_action_time = SNIPE_WAIT_TIME;
			} else if ((player_visibility == 0) || (ailp->next_action_time > SNIPE_ABORT_RETREAT_TIME)) {
				ai_follow_path(objp, player_visibility, player_visibility, vec_to_player);
				ailp->mode = AIM_SNIPE_RETREAT_BACKWARDS;
			} else {
				ailp->mode = AIM_SNIPE_FIRE;
				ailp->next_action_time = SNIPE_FIRE_TIME/2;
			}
			break;

		case AIM_SNIPE_ATTACK:
			if (ailp->next_action_time < 0) {
				ailp->mode = AIM_SNIPE_RETREAT;
				ailp->next_action_time = SNIPE_WAIT_TIME;
			} else {
				ai_follow_path(objp, player_visibility, player_visibility, vec_to_player);
				if (player_visibility) {
					ailp->mode = AIM_SNIPE_FIRE;
					ailp->next_action_time = SNIPE_FIRE_TIME;
				} else
					ailp->mode = AIM_SNIPE_ATTACK;
			}
			break;

		case AIM_SNIPE_FIRE:
			if (ailp->next_action_time < 0) {
				ai_static	*aip = &objp->ctype.ai_info;
				// SIM RNG: these rolls set the live retreat path and retreat mode
				create_n_segment_path(objp, 10 + d_rand()/2048, ConsoleObject->segnum);
				aip->path_length = polish_path(objp, &Point_segs[aip->hide_index], aip->path_length);
				if (d_rand() < 8192)
					ailp->mode = AIM_SNIPE_RETREAT_BACKWARDS;
				else
					ailp->mode = AIM_SNIPE_RETREAT;
				ailp->next_action_time = SNIPE_RETREAT_TIME;
			} else {
			}
			break;

		default:
			Int3();	//	Oops, illegal mode for snipe behavior.
			ailp->mode = AIM_SNIPE_ATTACK;
			ailp->next_action_time = F1_0;
			break;
	}

	if (replay_snipe_probe_active)
		input_demo_log_snipe_detail_probe(0,
			"exit", objp, ailp, player_visibility, dist_to_player);

}

#define	THIEF_DEPTH	20

extern int pick_connected_segment(object *objp, int max_depth);

//	------------------------------------------------------------------------------------------------------
//	Choose segment to recreate thief in.
int choose_thief_recreation_segment(void)
{
	int	segnum = -1;
	int	cur_drop_depth;

	cur_drop_depth = THIEF_DEPTH;

	while ((segnum == -1) && (cur_drop_depth > THIEF_DEPTH/2)) {
		segnum = pick_connected_segment(&Objects[Players[Player_num].objnum], cur_drop_depth);
		if (Segment2s[segnum].special == SEGMENT_IS_CONTROLCEN)
			segnum = -1;
		cur_drop_depth--;
	}

	if (segnum == -1) {
		// SIM RNG: this picks the thief's live respawn segment if no connected path works
		return (d_rand() * Highest_segment_index) >> 15;
	} else
		return segnum;

}

extern object * create_morph_robot( segment *segp, vms_vector *object_pos, int object_id);

fix64	Re_init_thief_time = 0x3f000000;

//	----------------------------------------------------------------------
void recreate_thief(object *objp)
{
	int			segnum;
	vms_vector	center_point;
	object		*new_obj;

	segnum = choose_thief_recreation_segment();
	compute_segment_center(&center_point, &Segments[segnum]);

	new_obj = create_morph_robot( &Segments[segnum], &center_point, objp->id);
	init_ai_object(new_obj-Objects, AIB_SNIPE, -1);
	Re_init_thief_time = GameTime64 + F1_0*10;		//	In 10 seconds, re-initialize thief.
}

//	----------------------------------------------------------------------------
#define	THIEF_ATTACK_TIME		(F1_0*10)

fix	Thief_wait_times[NDL] = {F1_0*30, F1_0*25, F1_0*20, F1_0*15, F1_0*10};

void thief_apply_network_mode(object *objp, int mode, int victim_pnum, int prepare_path)
{
	ai_local *ailp;
	int avoid_seg;

	if (!objp || objp->type != OBJ_ROBOT || !Robot_info[objp->id].thief)
		return;
	if (!thief_network_mode_is_valid(mode, AIM_THIEF_ATTACK,
	                                 AIM_THIEF_RETREAT, AIM_THIEF_WAIT))
		return;

	ailp = &Ai_local_info[objp-Objects];
	ailp->mode = mode;
	if (mode == AIM_THIEF_RETREAT)
		ailp->next_action_time = Thief_wait_times[Difficulty_level]/2;
	if (!prepare_path)
		return;

	if (victim_pnum >= 0 && victim_pnum < MAX_PLAYERS &&
	    Players[victim_pnum].objnum >= 0 &&
	    Players[victim_pnum].objnum <= Highest_object_index)
		avoid_seg = Objects[Players[victim_pnum].objnum].segnum;
	else
		avoid_seg = ConsoleObject->segnum;

	if (mode == AIM_THIEF_ATTACK)
		create_path_to_player(objp, 30, 1);
	else if (mode == AIM_THIEF_RETREAT)
		create_n_segment_path(objp, 10, avoid_seg);
	else {
		objp->ctype.ai_info.hide_index = -1;
		objp->ctype.ai_info.path_length = 0;
		objp->ctype.ai_info.cur_path_index = 0;
	}
	ailp->mode = mode;
}

void thief_prepare_for_local_control(object *objp)
{
	int mode;

	if (!objp || objp->type != OBJ_ROBOT || !Robot_info[objp->id].thief)
		return;
	mode = Ai_local_info[objp-Objects].mode;
	if (!thief_network_mode_is_valid(mode, AIM_THIEF_ATTACK,
	                                 AIM_THIEF_RETREAT, AIM_THIEF_WAIT))
		mode = AIM_THIEF_ATTACK;
	thief_apply_network_mode(objp, mode, Player_num, 1);
}

//	-------------------------------------------------------------------------------------------------
void do_thief_frame(object *objp, fix dist_to_player, int player_visibility, vms_vector *vec_to_player)
{
	int			objnum = objp-Objects;
	ai_local		*ailp = &Ai_local_info[objnum];
	fix			connected_distance;
	int			replay_thief_probe_active = input_demo_trace_thief_detail_active(objp);

	if ((Current_level_num < 0) && (Re_init_thief_time < GameTime64)) {
		if (Re_init_thief_time > GameTime64 - F1_0*2)
			init_thief_for_level();
		Re_init_thief_time = 0x3f000000;
	}

	if ((dist_to_player > F1_0*500) && (ailp->next_action_time > 0))
		return;
#ifdef DXX_XL_RUNTIME
	if (xl_robot_disarmed(objnum)) return;
#endif

	if (replay_thief_probe_active)
		input_demo_log_thief_detail_probe(1,
			"entry", objp, ailp, player_visibility, dist_to_player);

	if (Player_is_dead)
		ailp->mode = AIM_THIEF_RETREAT;

	switch (ailp->mode) {
		case AIM_THIEF_WAIT:
			if (ailp->player_awareness_type >= PA_PLAYER_COLLISION) {
				ailp->player_awareness_type = 0;
				create_path_to_player(objp, 30, 1);
				ailp->mode = AIM_THIEF_ATTACK;
				ailp->next_action_time = THIEF_ATTACK_TIME/2;
				return;
			} else if (player_visibility) {
				create_n_segment_path(objp, 15, ConsoleObject->segnum);
				ailp->mode = AIM_THIEF_RETREAT;
				return;
			}

			if ((dist_to_player > F1_0*50) && (ailp->next_action_time > 0))
				return;

			ailp->next_action_time = Thief_wait_times[Difficulty_level]/2;

			connected_distance = find_connected_distance(&objp->pos, objp->segnum, &Believed_player_pos, Believed_player_seg, 30, WID_FLY_FLAG);
			if (connected_distance < F1_0*500) {
				create_path_to_player(objp, 30, 1);
				ailp->mode = AIM_THIEF_ATTACK;
				ailp->next_action_time = THIEF_ATTACK_TIME;	//	have up to 10 seconds to find player.
			}

			break;

		case AIM_THIEF_RETREAT:
			if (ailp->next_action_time < 0) {
				ailp->mode = AIM_THIEF_WAIT;
				ailp->next_action_time = Thief_wait_times[Difficulty_level];
			} else if ((dist_to_player < F1_0*100) || player_visibility || (ailp->player_awareness_type >= PA_PLAYER_COLLISION)) {
				ai_follow_path(objp, player_visibility, player_visibility, vec_to_player);
				if ((dist_to_player < F1_0*100) || (ailp->player_awareness_type >= PA_PLAYER_COLLISION)) {
					ai_static	*aip = &objp->ctype.ai_info;
					if (((aip->cur_path_index <=1) && (aip->PATH_DIR == -1)) || ((aip->cur_path_index >= aip->path_length-1) && (aip->PATH_DIR == 1))) {
						ailp->player_awareness_type = 0;
						create_n_segment_path(objp, 10, ConsoleObject->segnum);

						//	If path is real short, try again, allowing to go through player's segment
						if (aip->path_length < 4) {
							create_n_segment_path(objp, 10, -1);
						} else if (objp->shields* 4 < Robot_info[objp->id].strength) {
							//	If robot really low on hits, will run through player with even longer path
							if (aip->path_length < 8) {
								create_n_segment_path(objp, 10, -1);
							}
						}

						ailp->mode = AIM_THIEF_RETREAT;
					}
				} else
					ailp->mode = AIM_THIEF_RETREAT;

			}

			break;

		//	This means the thief goes from wherever he is to the player.
		//	Note: When thief successfully steals something, his action time is forced negative and his mode is changed
		//			to retreat to get him out of attack mode.
		case AIM_THIEF_ATTACK:
			if (ailp->player_awareness_type >= PA_PLAYER_COLLISION) {
				ailp->player_awareness_type = 0;
				// SIM RNG: this decides whether the thief breaks off into a retreat path
				if (d_rand() > 8192) {
					create_n_segment_path(objp, 10, ConsoleObject->segnum);
					Ai_local_info[objp-Objects].next_action_time = Thief_wait_times[Difficulty_level]/2;
					Ai_local_info[objp-Objects].mode = AIM_THIEF_RETREAT;
				}
			} else if (ailp->next_action_time < 0) {
				//	This forces him to create a new path every second.
				ailp->next_action_time = F1_0;
				create_path_to_player(objp, 100, 0);
				ailp->mode = AIM_THIEF_ATTACK;
			} else {
				if (player_visibility && (dist_to_player < F1_0*100)) {
					//	If the player is close to looking at the thief, thief shall run away.
					//	No more stupid thief trying to sneak up on you when you're looking right at him!
					if (dist_to_player > F1_0*60) {
						fix	dot = vm_vec_dot(vec_to_player, &ConsoleObject->orient.fvec);
						if (dot < -F1_0/2) {	//	Looking at least towards thief, so thief will run!
							create_n_segment_path(objp, 10, ConsoleObject->segnum);
							Ai_local_info[objp-Objects].next_action_time = Thief_wait_times[Difficulty_level]/2;
							Ai_local_info[objp-Objects].mode = AIM_THIEF_RETREAT;
						}
					} 
					ai_turn_towards_vector(vec_to_player, objp, F1_0/4);
					move_towards_player(objp, vec_to_player);
				} else {
					ai_static	*aip = &objp->ctype.ai_info;
					//	If path length == 0, then he will keep trying to create path, but he is probably stuck in his closet.
					if ((aip->path_length > 1) || ((d_tick_count & 0x0f) == 0)) {
						ai_follow_path(objp, player_visibility, player_visibility, vec_to_player);
						ailp->mode = AIM_THIEF_ATTACK;
					}
				}
			}
			break;

		default:
			ailp->mode = AIM_THIEF_ATTACK;
			ailp->next_action_time = F1_0;
			break;
	}

	if (replay_thief_probe_active)
		input_demo_log_thief_detail_probe(0,
			"exit", objp, ailp, player_visibility, dist_to_player);

}

//	----------------------------------------------------------------------------
//	Return true if this item (whose presence is indicated by Players[player_num].flags) gets stolen.
int maybe_steal_flag_item(int player_num, int flagval)
{
	if (Players[player_num].flags & flagval) {
		// SIM RNG: this decides whether the thief removes a real flag-backed inventory item
		if (d_rand() < THIEF_PROBABILITY) {
			int	powerup_index=-1;
			switch (flagval) {
				case PLAYER_FLAGS_INVULNERABLE:
					powerup_index = POW_INVULNERABILITY;
					thief_message("Invulnerability stolen!");
					break;
				case PLAYER_FLAGS_CLOAKED:
					powerup_index = POW_CLOAK;
					thief_message("Cloak stolen!");
					break;
				case PLAYER_FLAGS_MAP_ALL:
					powerup_index = POW_FULL_MAP;
					thief_message("Full map stolen!");
					break;
				case PLAYER_FLAGS_QUAD_LASERS:
					powerup_index = POW_QUAD_FIRE;
					thief_message("Quad lasers stolen!");
					break;
				case PLAYER_FLAGS_AFTERBURNER:
					powerup_index = POW_AFTERBURNER;
					thief_message("Afterburner stolen!");
					break;
// --				case PLAYER_FLAGS_AMMO_RACK:
// --					powerup_index = POW_AMMO_RACK;
// --					thief_message("Ammo Rack stolen!");
// --					break;
				case PLAYER_FLAGS_CONVERTER:
					powerup_index = POW_CONVERTER;
					thief_message("Converter stolen!");
					break;
				case PLAYER_FLAGS_HEADLIGHT:
					powerup_index = POW_HEADLIGHT;
					thief_message("Headlight stolen!");
					break;
			}
			Assert(powerup_index != -1);
			if (!thief_store_stolen_item((ubyte)powerup_index))
				return 0;
			Players[player_num].flags &= (~flagval);
			if (flagval == PLAYER_FLAGS_HEADLIGHT)
				Players[player_num].flags &= ~PLAYER_FLAGS_HEADLIGHT_ON;

			digi_play_sample_once(SOUND_WEAPON_STOLEN, F1_0);
			return 1;
		}
	}

	return 0;
}

//	----------------------------------------------------------------------------
int maybe_steal_secondary_weapon(int player_num, int weapon_num)
{
	if ((Players[player_num].secondary_weapon_flags & HAS_FLAG(weapon_num)) && Players[player_num].secondary_ammo[weapon_num])
		// SIM RNG: these rolls decide whether the thief removes real secondary inventory
		if (d_rand() < THIEF_PROBABILITY) {
			int stolen_item = -1;

			if ((weapon_num == PROXIMITY_INDEX) && !thief_full_drop_enabled())
				if (d_rand() > 8192)		//	Come in groups of 4, only add 1/4 of time.
					return 0;

			if (thief_full_drop_enabled()) {
				if (weapon_num == PROXIMITY_INDEX)
					stolen_item = STOLEN_ITEM_PROXIMITY_MINE;
				else if (weapon_num == SMART_MINE_INDEX)
					stolen_item = STOLEN_ITEM_SMART_MINE;
			}
			if ((weapon_num != PROXIMITY_INDEX) && (weapon_num != SMART_MINE_INDEX))
				stolen_item = Secondary_weapon_to_powerup[weapon_num];

			if ((stolen_item != -1) && !thief_store_stolen_item((ubyte)stolen_item))
				return 0;

			Players[player_num].secondary_ammo[weapon_num]--;

			thief_message("%s stolen!", SECONDARY_WEAPON_NAMES(weapon_num));		//	Danger! Danger! Use of literal!  Danger!
			if (Players[Player_num].secondary_ammo[weapon_num] == 0)
				auto_select_weapon(1);

			// -- compress_stolen_items();
			digi_play_sample_once(SOUND_WEAPON_STOLEN, F1_0);
			return 1;
		}

	return 0;
}

//	----------------------------------------------------------------------------
int maybe_steal_primary_weapon(int player_num, int weapon_num)
{
	if ((Players[player_num].primary_weapon_flags & HAS_FLAG(weapon_num)) && Players[player_num].primary_ammo[weapon_num]) {
		// SIM RNG: this decides whether the thief removes a real primary weapon or laser level
		if (d_rand() < THIEF_PROBABILITY) {
			if (weapon_num == 0) {
				if (Players[player_num].laser_level > 0) {
					ubyte stolen_item;

					if (Players[player_num].laser_level > 3) {
						stolen_item = POW_SUPER_LASER;
					} else {
						stolen_item = Primary_weapon_to_powerup[weapon_num];
					}
					if (!thief_store_stolen_item(stolen_item))
						return 0;
					thief_message("%s level decreased!", PRIMARY_WEAPON_NAMES(weapon_num));		//	Danger! Danger! Use of literal!  Danger!
					Players[player_num].laser_level--;
					digi_play_sample_once(SOUND_WEAPON_STOLEN, F1_0);
					return 1;
				}
			} else if (Players[player_num].primary_weapon_flags & (1 << weapon_num)) {
				if (!thief_store_stolen_item(Primary_weapon_to_powerup[weapon_num]))
					return 0;
				Players[player_num].primary_weapon_flags &= ~(1 << weapon_num);

				thief_message("%s stolen!", PRIMARY_WEAPON_NAMES(weapon_num));		//	Danger! Danger! Use of literal!  Danger!
				auto_select_weapon(0);
				digi_play_sample_once(SOUND_WEAPON_STOLEN, F1_0);
				return 1;
			}
		}
	}

	return 0;
}


//	----------------------------------------------------------------------------
//	Called for a thief-type robot.
//	If a item successfully stolen, returns true, else returns false.
//	If a wapon successfully stolen, do everything, removing it from player,
//	updating Stolen_items information, deselecting, etc.
int attempt_to_steal_item_3(object *objp, int player_num)
{
	int	i;

	if (Ai_local_info[objp-Objects].mode != AIM_THIEF_ATTACK)
		return 0;

	//	First, try to steal equipped items.

	if (maybe_steal_flag_item(player_num, PLAYER_FLAGS_INVULNERABLE))
		return 1;

	//	If primary weapon = laser, first try to rip away those nasty quad lasers!
	if (Players[Player_num].primary_weapon == 0)
		if (maybe_steal_flag_item(player_num, PLAYER_FLAGS_QUAD_LASERS))
			return 1;

	//	Makes it more likely to steal primary than secondary.
	for (i=0; i<2; i++)
		if (maybe_steal_primary_weapon(player_num, Players[Player_num].primary_weapon))
			return 1;

	if (maybe_steal_secondary_weapon(player_num, Players[Player_num].secondary_weapon))
		return 1;

	//	See what the player has and try to snag something.
	//	Try best things first.
	if (maybe_steal_flag_item(player_num, PLAYER_FLAGS_INVULNERABLE))
		return 1;
	if (maybe_steal_flag_item(player_num, PLAYER_FLAGS_CLOAKED))
		return 1;
	if (maybe_steal_flag_item(player_num, PLAYER_FLAGS_QUAD_LASERS))
		return 1;
	if (maybe_steal_flag_item(player_num, PLAYER_FLAGS_AFTERBURNER))
		return 1;
	if (maybe_steal_flag_item(player_num, PLAYER_FLAGS_CONVERTER))
		return 1;
// --	if (maybe_steal_flag_item(player_num, PLAYER_FLAGS_AMMO_RACK))	//	Can't steal because what if have too many items, say 15 homing missiles?
// --		return 1;
	if (maybe_steal_flag_item(player_num, PLAYER_FLAGS_HEADLIGHT))
		return 1;
	if (maybe_steal_flag_item(player_num, PLAYER_FLAGS_MAP_ALL))
		return 1;

	for (i=MAX_SECONDARY_WEAPONS-1; i>=0; i--) {
		if (maybe_steal_primary_weapon(player_num, i))
			return 1;
		if (maybe_steal_secondary_weapon(player_num, i))
			return 1;
	}

	return 0;
}

//	----------------------------------------------------------------------------
int attempt_to_steal_item_2(object *objp, int player_num)
{
	int	rval;

	rval = attempt_to_steal_item_3(objp, player_num);

	if (rval) {
		Stolen_item_index = (Stolen_item_index+1) % MAX_STOLEN_ITEMS;
		// SIM RNG: this decides whether a successful theft consumes an extra stolen-item slot
		if (d_rand() > 20000)	//	Occasionally, boost the value again
			Stolen_item_index = (Stolen_item_index+1) % MAX_STOLEN_ITEMS;
	}

	return rval;
}

//	----------------------------------------------------------------------------
//	Called for a thief-type robot.
//	If a item successfully stolen, returns true, else returns false.
//	If a wapon successfully stolen, do everything, removing it from player,
//	updating Stolen_items information, deselecting, etc.
int attempt_to_steal_item(object *objp, int player_num)
{
	int	i;
	int	rval = 0;

	if (objp->ctype.ai_info.dying_start_time)
		return 0;

	rval += attempt_to_steal_item_2(objp, player_num);

	for (i=0; i<3; i++) {
		// SIM RNG: this decides whether the thief steals additional real items in the same attack
		if (!rval || (d_rand() < 11000)) {	//	about 1/3 of time, steal another item
			rval += attempt_to_steal_item_2(objp, player_num);
		} else
			break;
	}
#ifdef NETWORK
	if (Game_mode & GM_MULTI) {
		int prepare_path = objp->ctype.ai_info.REMOTE_OWNER == Player_num;

		thief_apply_network_mode(objp, AIM_THIEF_RETREAT, player_num, prepare_path);
		multi_send_thief_state(objp, 1);
	} else
#endif
		thief_apply_network_mode(objp, AIM_THIEF_RETREAT, player_num, 1);
	if (rval) {
		PALETTE_FLASH_ADD(30, 15, -20);
		update_laser_weapon_info();
//		digi_link_sound_to_pos( SOUND_NASTY_ROBOT_HIT_1, objp->segnum, 0, &objp->pos, 0 , DEFAULT_ROBOT_SOUND_VOLUME);
//	I removed this to make the "steal sound" more obvious -AP
	}
	return rval;
}

// --------------------------------------------------------------------------------------------------------------
//	Indicate no items have been stolen.
void init_thief_for_level(void)
{
	int	i;

	for (i=0; i<MAX_STOLEN_ITEMS; i++)
		Stolen_items[i] = 255;

	Assert (MAX_STOLEN_ITEMS >= 3*2);	//	Oops!  Loop below will overwrite memory!
  
   if (!(Game_mode & GM_MULTI) || (Game_mode & GM_MULTI_COOP))
		for (i=0; i<3; i++) {
			Stolen_items[2*i] = POW_SHIELD_BOOST;
			Stolen_items[2*i+1] = POW_ENERGY;
		}

	Stolen_item_index = 0;
}

// --------------------------------------------------------------------------------------------------------------
void drop_stolen_items(object *objp, int remote)
{
	int i;

#ifdef NETWORK
	if (Game_mode & GM_MULTI)
		Net_create_loc = 0;
#endif

	for (i=0; i<MAX_STOLEN_ITEMS; i++) {
		if (Stolen_items[i] == STOLEN_ITEM_PROXIMITY_MINE)
			thief_drop_stolen_mine(objp, PROXIMITY_ID);
		else if (Stolen_items[i] == STOLEN_ITEM_SMART_MINE)
			thief_drop_stolen_mine(objp, SUPERPROX_ID);
		else if (Stolen_items[i] != STOLEN_ITEM_NONE) {
			int objnum = -1;
#ifdef NETWORK
			if (!(Game_mode & GM_MULTI) || !remote)
#endif
				objnum = drop_powerup(OBJ_POWERUP, Stolen_items[i], 1, &objp->mtype.phys_info.velocity, &objp->pos, objp->segnum);
#ifdef NETWORK
			if ((Game_mode & GM_MULTI) && objnum >= 0) {
				// Preserve this item's random spew direction on every peer
				multi_send_create_powerup(Stolen_items[i], Objects[objnum].segnum, objnum,
				                          &Objects[objnum].pos, &Objects[objnum].mtype.phys_info.velocity);
			}
#endif
#ifdef __ANDROID__
			COOPLOG("thief drop: remote=%d slot=%d type=%d obj=%d seg=%d velocity=(%d,%d,%d)",
			        remote, i, Stolen_items[i], objnum,
			        objnum >= 0 ? Objects[objnum].segnum : objp->segnum,
			        objnum >= 0 ? Objects[objnum].mtype.phys_info.velocity.x : 0,
			        objnum >= 0 ? Objects[objnum].mtype.phys_info.velocity.y : 0,
			        objnum >= 0 ? Objects[objnum].mtype.phys_info.velocity.z : 0);
#endif
		}
		Stolen_items[i] = STOLEN_ITEM_NONE;
	}

#ifdef NETWORK
	if (Game_mode & GM_MULTI)
		Net_create_loc = 0;
#endif
	Stolen_item_index = 0;

}

// --------------------------------------------------------------------------------------------------------------
#define ESCORT_MENU_ITEM_COUNT 15

typedef struct escort_menu
{
	char	goal_str[32];
	char	message_action[16];
	int	selected_item;
	int	item_count;
	int	keys[ESCORT_MENU_ITEM_COUNT];
	int	multiplayer_passthrough;
} escort_menu;

/* Match the Guide touch wheel: added commands require Enhanced routing,
 * and Find Secret additionally requires the reveal-unfound cheat */
static int escort_menu_key_available(int key)
{
	if (key == KEY_U || key == KEY_W || key == KEY_S)
		return guidebot_routing_is_enhanced() &&
		       (key != KEY_S || secret_area_get_reveal_unfound());
	return 1;
}

static void escort_menu_update_items(escort_menu *menu)
{
	static const int keys[] = {
		KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9,
		KEY_U, KEY_S, KEY_W, KEY_R, KEY_T
	};
	int i;
	int selected_key = menu->item_count ? menu->keys[menu->selected_item] : KEY_0;
	menu->item_count = 0;
	menu->selected_item = 0;
	for (i = 0; i < ESCORT_MENU_ITEM_COUNT; ++i) {
		if (!escort_menu_key_available(keys[i]))
			continue;
		if (keys[i] == selected_key)
			menu->selected_item = menu->item_count;
		menu->keys[menu->item_count++] = keys[i];
	}
}

static void escort_menu_item_text(escort_menu *menu, int item, char *buf, size_t bufsz)
{
	switch (menu->keys[item]) {
		case KEY_0:
			snprintf(buf, bufsz, "0.  Next Goal: %s", menu->goal_str);
			break;
		case KEY_1:
			snprintf(buf, bufsz, "1.  Find Energy Powerup");
			break;
		case KEY_2:
			snprintf(buf, bufsz, "2.  Find Energy Center");
			break;
		case KEY_3:
			snprintf(buf, bufsz, "3.  Find Shield Powerup");
			break;
		case KEY_4:
			snprintf(buf, bufsz, "4.  Find Any Powerup");
			break;
		case KEY_5:
			snprintf(buf, bufsz, "5.  Find a Robot");
			break;
		case KEY_6:
			snprintf(buf, bufsz, "6.  Find a Hostage");
			break;
		case KEY_7:
			snprintf(buf, bufsz, "7.  Stay Away From Me");
			break;
		case KEY_8:
			snprintf(buf, bufsz, "8.  Find My Powerups");
			break;
		case KEY_9:
			snprintf(buf, bufsz, "9.  Find the exit");
			break;
		case KEY_U:
			snprintf(buf, bufsz, "U.  Find Unexplored");
			break;
		case KEY_S:
			snprintf(buf, bufsz, "S.  Find Secret");
			break;
		case KEY_W:
			snprintf(buf, bufsz, "W.  Warp to Me");
			break;
		case KEY_R:
			snprintf(buf, bufsz, "R.  Recall to Ship");
			break;
		case KEY_T:
			snprintf(buf, bufsz, "T.  %s Messages", menu->message_action);
			break;
		default:
			buf[0] = '\0';
			break;
	}
}

static void escort_menu_move_selection(escort_menu *menu, int delta)
{
#ifdef __ANDROID__
	debug_log(DLOG_GUIDEBOT, "Guide menu navigation: from=%d delta=%d count=%d", menu->selected_item, delta, menu->item_count);
#endif
	menu->selected_item = (menu->selected_item + delta + menu->item_count) % menu->item_count;
}

static int escort_menu_activate_key(window *wind, int key)
{
	char error[256] = "";

	if (!escort_menu_key_available(key))
		return 1;

	switch (key) {
		case KEY_0:
		case KEY_1:
		case KEY_2:
		case KEY_3:
		case KEY_4:
		case KEY_5:
		case KEY_6:
		case KEY_7:
		case KEY_8:
		case KEY_9:
			input_demo_record_input_context();
			if (input_demo_recorder_is_active() &&
			    !input_demo_recorder_stage_direct_command_guidebot_goal(key, 1, error, sizeof(error)) &&
			    error[0])
				con_printf(CON_NORMAL, "Input demo recorder guidebot goal event failed: %s\n", error);
			input_demo_apply_recorded_guidebot_goal(key, 1);
			window_close(wind);
			return 1;

		case KEY_U:
			input_demo_record_direct_command_guidebot_find_unexplored();
			escort_find_unexplored_goal();
			window_close(wind);
			return 1;

		case KEY_S:
			input_demo_record_direct_command_guidebot_find_secret();
			escort_find_secret_goal();
			window_close(wind);
			return 1;

		case KEY_W:
			input_demo_record_direct_command_guidebot_warp_to_me();
			escort_warp_to_player();
			window_close(wind);
			return 1;

		case KEY_R:
			input_demo_record_input_context();
			if (input_demo_recorder_is_active() &&
			    !input_demo_recorder_stage_direct_command_guidebot_goal(key, 1, error, sizeof(error)) &&
			    error[0])
				con_printf(CON_NORMAL, "Input demo recorder guidebot recall event failed: %s\n", error);
			escort_recall_to_ship();
			window_close(wind);
			return 1;

		case KEY_T: {
			char	msg[32];
			int	temp;

			temp = !Buddy_messages_suppressed;

			if (temp)
				strcpy(msg, "suppressed");
			else
				strcpy(msg, "enabled");

			Buddy_messages_suppressed = 1;
			buddy_message("Messages %s.", msg);

			Buddy_messages_suppressed = temp;

			window_close(wind);
			return 1;
		}

		default:
			break;
	}

	return 0;
}

int escort_menu_keycommand(window *wind, d_event *event, escort_menu *menu)
{
	int	key;

	key = event_key_get(event);

	switch (key) {
		case KEY_0:
		case KEY_1:
		case KEY_2:
		case KEY_3:
		case KEY_4:
		case KEY_5:
		case KEY_6:
		case KEY_7:
		case KEY_8:
		case KEY_9:
		case KEY_U:
		case KEY_S:
		case KEY_W:
		case KEY_R:
		case KEY_T:
			return escort_menu_activate_key(wind, key);

		case KEY_UP:
			escort_menu_move_selection(menu, -1);
			return 1;

		case KEY_DOWN:
			escort_menu_move_selection(menu, 1);
			return 1;

		case KEY_ENTER:
			return escort_menu_activate_key(wind, menu->keys[menu->selected_item]);

		case KEY_ESC:
		case KEY_F4 + KEY_SHIFTED:
			window_close(wind);
			return 1;

		default:
			break;
	}

	return 0;
}

#ifdef __ANDROID__
static int escort_menu_joystick_button_down(window *wind, d_event *event, escort_menu *menu)
{
	switch (event_joystick_get_button(event)) {
		case ANDROID_DPAD_UP_BUTTON:
			escort_menu_move_selection(menu, -1);
			return 1;

		case ANDROID_DPAD_DOWN_BUTTON:
			escort_menu_move_selection(menu, 1);
			return 1;

		case ANDROID_DPAD_LEFT_BUTTON:
		case ANDROID_DPAD_RIGHT_BUTTON:
			return 1;

		case ANDROID_JOY_BUTTON_A:
			return escort_menu_activate_key(wind, menu->keys[menu->selected_item]);

		case ANDROID_JOY_BUTTON_B:
		case 3: /* Y: toggle the Guide Bot menu closed */
			window_close(wind);
			return 1;

		default:
			break;
	}

	return 0;
}
#endif

int escort_menu_handler(window *wind, d_event *event, escort_menu *menu)
{
	if (menu)
		escort_menu_update_items(menu);
	switch (event->type)
	{
		case EVENT_WINDOW_ACTIVATED:
			game_flush_inputs();
			break;
			
		case EVENT_KEY_COMMAND:
			return escort_menu_keycommand(wind, event, menu);

#ifdef __ANDROID__
		case EVENT_JOYSTICK_BUTTON_DOWN:
			return escort_menu_joystick_button_down(wind, event, menu);
#endif
			
		case EVENT_IDLE:
			if (menu->multiplayer_passthrough)
				return 0;
			timer_delay2(50);
			break;
			
		case EVENT_WINDOW_DRAW:
			show_escort_menu(menu);
			break;
			
		case EVENT_WINDOW_CLOSE:
#ifdef __ANDROID__
			android_menu_scale_clear();
		#endif
			d_free(menu);
			return 0;	// continue closing
			break;
			
		default:
			return 0;
			break;
	}

	return 1;
}

void do_escort_menu(void)
{
	int	next_goal;
	escort_menu *menu;
	window *wind;

	if (Game_mode & GM_MULTI) {
#ifdef NETWORK
		if (!(Game_mode & GM_MULTI_COOP)) {
			HUD_init_message_literal(HM_DEFAULT, "No Guide-Bot in Multiplayer!");
			return;
		}
		if (Escort_owner_player != Player_num) {
			HUD_init_message_literal(HM_DEFAULT, "Guide-Bot is controlled by another player");
			return;
		}
#else
		HUD_init_message_literal(HM_DEFAULT, "No Guide-Bot in Multiplayer!");
		return;
#endif
	}

	if (escort_buddy_is_docked()) {
		escort_spawn_at_player();
		return;
	}
	if (!escort_refresh_buddy_objnum()) {
		HUD_init_message_literal(HM_DEFAULT, "No Guide-Bot present in mine!");

		#if 0	//ndef NDEBUG	// Just use HELPVISHNU!!
		//	If no buddy bot, create one!
		HUD_init_message(HM_DEFAULT, "Debug Version: Creating Guide-Bot!");
		create_buddy_bot();
		#else
		return;
		#endif
	}

	ok_for_buddy_to_talk();	//	Needed here or we might not know buddy can talk when he can.

	if (!Buddy_allowed_to_talk) {
		HUD_init_message(HM_DEFAULT, "%s has not been released",PlayerCfg.GuidebotName);
		return;
	}

	MALLOC(menu, escort_menu, 1);
	if (!menu)
		return;
	menu->selected_item = 0;
	menu->item_count = 0;
	escort_menu_update_items(menu);
	menu->multiplayer_passthrough = (Game_mode & GM_MULTI) != 0;
	sprintf(menu->goal_str, "ERROR");
	sprintf(menu->message_action, "Suppress");
	
	//	This prevents the buddy from coming back if you've told him to scram.
	//	If we don't set next_goal, we get garbage there.
	if (Escort_special_goal == ESCORT_GOAL_SCRAM) {
		Escort_special_goal = -1;	//	Else setting next goal might fail.
		next_goal = escort_set_goal_object();
		Escort_special_goal = ESCORT_GOAL_SCRAM;
	} else {
		Escort_special_goal = -1;	//	Else setting next goal might fail.
		next_goal = escort_set_goal_object();
	}

	switch (next_goal) {
		case ESCORT_GOAL_UNSPECIFIED:
			Int3();
			break;
			
		case ESCORT_GOAL_BLUE_KEY:
			sprintf(menu->goal_str, "blue key");
			break;
		case ESCORT_GOAL_GOLD_KEY:
			sprintf(menu->goal_str, "yellow key");
			break;
		case ESCORT_GOAL_RED_KEY:
			sprintf(menu->goal_str, "red key");
			break;
		case ESCORT_GOAL_CONTROLCEN:
			sprintf(menu->goal_str, "reactor");
			break;
		case ESCORT_GOAL_BOSS:
			sprintf(menu->goal_str, "boss");
			break;
		case ESCORT_GOAL_EXIT:
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
			if (guidebot_routing_is_enhanced() && Escort_route_goal.active) {
				snprintf(
				    menu->goal_str, sizeof(menu->goal_str),
				    Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT ?
				        "exit: %s" : "next: %s",
				    escort_route_goal_label());
				break;
			}
#endif
			sprintf(menu->goal_str, "exit");
			break;
		case ESCORT_GOAL_MARKER1:
		case ESCORT_GOAL_MARKER2:
		case ESCORT_GOAL_MARKER3:
		case ESCORT_GOAL_MARKER4:
		case ESCORT_GOAL_MARKER5:
		case ESCORT_GOAL_MARKER6:
		case ESCORT_GOAL_MARKER7:
		case ESCORT_GOAL_MARKER8:
		case ESCORT_GOAL_MARKER9:
			sprintf(menu->goal_str, "marker %i", next_goal-ESCORT_GOAL_MARKER1+1);
			break;
		default:
			Int3();
			break;

	}
			
	if (!Buddy_messages_suppressed)
		sprintf(menu->message_action, "Suppress");
	else
		sprintf(menu->message_action, "Enable");

	// Just make it the full screen size and let show_escort_menu figure it out
	wind = window_create(&grd_curscreen->sc_canvas, 0, 0, SWIDTH, SHEIGHT, (int (*)(window *, d_event *, void *))escort_menu_handler, menu);
	if (!wind)
	{
		d_free(menu);
		return;
	}
	if (menu->multiplayer_passthrough)
		window_set_modal(wind, 0);
}

//	-------------------------------------------------------------------------------
//	Show the Buddy menu!
static void escort_menu_draw_contents(escort_menu *menu, const char *title,
	char rows[ESCORT_MENU_ITEM_COUNT][80], int x, int y, int content_w,
	int title_h)
{
	int i, item_y;

	gr_set_fontcolor(BM_XRGB(0, 28, 0), -1);
	gr_ustring(x, y, title);
	item_y = y + title_h + LINE_SPACING;
	for (i = 0; i < menu->item_count; i++) {
		if (i == menu->selected_item) {
			gr_setcolor(BM_XRGB(0, 28, 0));
			gr_rect(x - FSPACX(2), item_y - FSPACY(1), x + content_w + FSPACX(2), item_y + LINE_SPACING - FSPACY(1));
			gr_set_fontcolor(BM_XRGB(0, 0, 0), -1);
		} else {
			gr_set_fontcolor(BM_XRGB(0, 28, 0), -1);
		}
		gr_ustring(x, item_y, rows[i]);
		item_y += LINE_SPACING;
	}
}

#ifdef __ANDROID__
static int escort_menu_draw_scaled(escort_menu *menu, const char *title,
	char rows[ESCORT_MENU_ITEM_COUNT][80], int source_x, int source_y,
	int box_w, int box_h, int content_w, int title_h)
{
	android_menu_scale_result menu_scale;
	grs_bitmap source_bitmap;
	grs_canvas source_canvas;
	grs_canvas *save_canvas = grd_curcanv;

	if (!android_menu_scale_compute_cropped(source_x, source_y, box_w, box_h,
		SWIDTH, SHEIGHT, BORDERX, BORDERY, &menu_scale))
		return 0;

	gr_init_bitmap_alloc(&source_bitmap, BM_LINEAR, 0, 0, box_w, box_h, box_w);
	gr_init_canvas(&source_canvas, source_bitmap.bm_data, BM_LINEAR, box_w, box_h);
	gr_set_current_canvas(&source_canvas);
	gr_set_curfont(GAME_FONT);
	nm_draw_background(0, 0, box_w, box_h);
	escort_menu_draw_contents(menu, title, rows, BORDERX, BORDERY, content_w, title_h);
	gr_set_current_canvas(save_canvas);
	android_menu_scale_blit_bitmap(&source_bitmap, &menu_scale, 0);
	android_menu_scale_publish(&menu_scale);
	gr_free_bitmap_data(&source_bitmap);
	return 1;
}
#endif

static void show_escort_menu(escort_menu *menu)
{	
	char rows[ESCORT_MENU_ITEM_COUNT][80];
	const char *title = "Select Guide-Bot Command:";
	int i, w, h, aw, title_w, title_h, content_w, content_h;
	int x, y, box_w, box_h;

	gr_set_current_canvas(NULL);

	gr_set_curfont( GAME_FONT );

	gr_get_string_size(title, &title_w, &title_h, &aw);
	content_w = title_w;
	for (i = 0; i < menu->item_count; i++) {
		escort_menu_item_text(menu, i, rows[i], sizeof(rows[i]));
		gr_get_string_size(rows[i], &w, &h, &aw);
		if (w > content_w)
			content_w = w;
	}
	content_h = title_h + LINE_SPACING * (menu->item_count + 2);
	box_w = content_w + BORDERX * 2;
	box_h = content_h + BORDERY * 2;

	x = (SWIDTH - box_w) / 2 + BORDERX;
	y = (SHEIGHT - box_h) / 2 + BORDERY;

#ifdef __ANDROID__
	if (!escort_menu_draw_scaled(menu, title, rows, x - BORDERX, y - BORDERY,
		box_w, box_h, content_w, title_h))
		android_menu_scale_clear();
	else {
		reset_cockpit();
		return;
	}
#endif

	nm_draw_background(x - BORDERX, y - BORDERY, x + content_w + BORDERX, y + content_h + BORDERY);
	escort_menu_draw_contents(menu, title, rows, x, y, content_w, title_h);

	reset_cockpit();
}

#ifdef NETWORK
// android port: multiplayer coop guidebot support
enum {
	ESCORT_OWNER_PACKET_STATE = 0,
	ESCORT_OWNER_PACKET_REQUEST = 1,
	ESCORT_DOCK_PACKET_REQUEST = 2,
	ESCORT_DOCK_PACKET_STATE = 3,
	ESCORT_DEPLOY_PACKET_REQUEST = 4,
	ESCORT_DEPLOY_PACKET_STATE = 5,
	ESCORT_SPAWN_PACKET_REQUEST = 6
};

static int escort_route_target_mode_for_network(void)
{
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	return Escort_route_target_mode;
#else
	return Escort_network_target_mode;
#endif
}

static int escort_route_target_mode_valid(int target_mode)
{
	return target_mode == ESCORT_ROUTE_TARGET_END_OF_LEVEL ||
	       target_mode == ESCORT_ROUTE_TARGET_UNEXPLORED ||
	       target_mode == ESCORT_ROUTE_TARGET_EXIT;
}

static int escort_owner_candidate_eligible(int pnum)
{
	if (pnum < 0 || pnum >= N_players || pnum >= MAX_PLAYERS)
		return 0;
	return escort_owner_slot_eligible(
	    pnum,
	    N_players,
	    Players[pnum].connected == CONNECT_PLAYING,
	    Netgame.host_is_obs != 0);
}

static void escort_reset_navigation_for_owner(int new_owner)
{
	object *buddy_objp;
	ai_static *aip;
	ai_local *ailp;

	Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
	Escort_special_goal = -1;
	Escort_goal_index = -1;
	escort_clear_secret_goal();
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	escort_route_clear_goal();
	escort_unexplored_route_target_clear(&Escort_unexplored_route_target);
	escort_route_note_replan("owner_handoff");
#endif
	if (!escort_refresh_buddy_objnum())
		return;

	buddy_objp = &Objects[Buddy_objnum];
	aip = &buddy_objp->ctype.ai_info;
	ailp = &Ai_local_info[Buddy_objnum];
	aip->hide_index = -1;
	aip->path_length = 0;
	aip->cur_path_index = 0;
	aip->PATH_DIR = 1;
	ailp->mode = AIM_GOTO_PLAYER;
	Buddy_last_seen_player = GameTime64;
	Buddy_last_player_path_created = GameTime64;
	Escort_last_path_created = GameTime64;

	if (new_owner == Player_num && ConsoleObject) {
		create_path_to_player(buddy_objp, Max_escort_length, 1);
		if (aip->path_length > 3)
			aip->path_length = polish_path(buddy_objp, &Point_segs[aip->hide_index], aip->path_length);
		ailp->mode = AIM_GOTO_PLAYER;
	}
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	if (new_owner == Player_num) {
		escort_route_refresh_metadata();
		escort_route_next_goal();
	}
#endif
}

static void escort_apply_multiplayer_owner(int new_owner, int target_mode)
{
	int old_owner = Escort_owner_player;
	int owner_changed = old_owner != new_owner;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	int mode_changed;
#endif

	if (!escort_route_target_mode_valid(target_mode))
		target_mode = 0;
	Escort_network_target_mode = target_mode;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	mode_changed = Escort_route_target_mode != target_mode;

	escort_route_set_target_mode(target_mode);
	if (mode_changed && !owner_changed && new_owner != Player_num) {
		escort_route_clear_goal();
		escort_unexplored_route_target_clear(&Escort_unexplored_route_target);
		escort_route_note_replan("owner_mode_sync");
	}
#else
	(void) target_mode;
#endif

	Escort_owner_player = new_owner;
	if (escort_refresh_buddy_objnum()) {
		if (new_owner >= 0)
			Buddy_allowed_to_talk = 1;
		multi_restore_companion_robot_control(Buddy_objnum, new_owner);
	}

	if (!owner_changed)
		return;
	escort_reset_navigation_for_owner(new_owner);
	ESCORT_DIAG("ownership applied: old=%d new=%d mode=%d", old_owner, new_owner, target_mode);
	if (new_owner == Player_num)
		HUD_init_message_literal(HM_DEFAULT, "Guide-Bot: you have control");
	else if (new_owner >= 0)
		HUD_init_message(HM_DEFAULT, "Guide-Bot: %s has control", Players[new_owner].callsign);
	else
		HUD_init_message_literal(HM_DEFAULT, "Guide-Bot has no owner");
}

static void escort_send_owner_packet(int packet_kind, int owner_pnum, int target_mode, unsigned int generation)
{
	multibuf[0] = MULTI_ESCORT_OWNER;
	multibuf[1] = (ubyte)Player_num;
	multibuf[2] = (ubyte)(sbyte)owner_pnum;
	multibuf[3] = (ubyte)target_mode;
	multibuf[4] = (ubyte)packet_kind;
	multibuf[5] = (ubyte)generation;
	multibuf[6] = (ubyte)(generation >> 8);
	multibuf[7] = (ubyte)(generation >> 16);
	multibuf[8] = (ubyte)(generation >> 24);
	multi_send_data(multibuf, 9, 2);
}

static unsigned int escort_next_owner_generation(void)
{
	Escort_owner_generation++;
	if (Escort_owner_generation == 0)
		Escort_owner_generation = 1;
	return Escort_owner_generation;
}

#ifdef __ANDROID__
void escort_capture_secret_travel(int *state, int *owner, fix *shields)
{
	*state = escort_buddy_is_docked() ? 2 :
	         escort_refresh_buddy_objnum() && escort_buddy_is_active() && Buddy_allowed_to_talk ? 1 : 0;
	*owner = *state ? Escort_owner_player : -1;
	*shields = *state ? Objects[Buddy_objnum].shields : 0;
}

int escort_apply_secret_travel(int state, int owner, fix shields)
{
	int discard = state || Buddy_allowed_to_talk || escort_buddy_is_docked();
	if (!(Game_mode & GM_MULTI_COOP) || !game_is_time_paused()) return 0;
	/* A dormant mine contains the old companion too. Never restore a second
	 * copy, or resurrect that copy when the travelling companion was killed */
	if (discard) {
		for (int i = Highest_object_index; i >= 0; --i) {
			if (!escort_is_companion_object(i) && !escort_is_docked_object(i)) continue;
			multi_delete_controlled_robot(i);
			obj_delete(i);
		}
		/* Reset the companion, not the mine's restored switch history */
		Buddy_objnum = -1;
		Buddy_allowed_to_talk = 0;
		Escort_owner_player = -1;
		Escort_owner_generation = Escort_spawn_generation = 0;
		Escort_pending_docked = 0;
		Escort_cage_releaser = -1;
		Escort_network_target_mode = ESCORT_ROUTE_TARGET_END_OF_LEVEL;
		Looking_for_marker = Last_buddy_key = -1;
		escort_goal_message_reset();
		escort_route_set_target_mode(ESCORT_ROUTE_TARGET_END_OF_LEVEL);
		escort_reset_navigation_for_owner(-1);
	}
	if (!state) return 1;
	if (!escort_owner_candidate_eligible(owner)) {
		for (owner = 0; owner < N_players; ++owner)
			if (escort_owner_candidate_eligible(owner)) break;
		if (owner == N_players) return 0;
	}
	/* All peers have loaded the same world. Rebuild the free list so local
	 * allocation history cannot change this new level object's network ID
	 * Arrival agreement checks the ID before any robot traffic can resume */
	special_reset_objects();
	int robots_level = Players[Player_num].num_robots_level;
	int robots_total = Players[Player_num].num_robots_total;
	Buddy_objnum = create_buddy_bot_at_player(owner);
	/* Moving the same companion is not a newly generated enemy */
	Players[Player_num].num_robots_level = robots_level;
	Players[Player_num].num_robots_total = robots_total;
	if (Buddy_objnum < 0) return 0;
	object_owner[Buddy_objnum] = -1;
	Objects[Buddy_objnum].shields = shields;
	Buddy_allowed_to_talk = 1;
	Escort_owner_generation = Escort_spawn_generation = 1;
	escort_apply_multiplayer_owner(owner, ESCORT_ROUTE_TARGET_END_OF_LEVEL);
	if (state == 2) escort_apply_docked_state(1);
	ESCORT_DIAG("secret travel companion: level=%d object=%d state=%d owner=%d shields=%d",
	            Current_level_num, Buddy_objnum, state, owner, shields);
	return 1;
}
#endif

static void escort_spawn_for_owner(int owner)
{
	ubyte packet[11 + sizeof(shortpos)];
	shortpos position;
	unsigned int generation;
	int target_mode = ESCORT_ROUTE_TARGET_END_OF_LEVEL;

	if (!multi_i_am_master() || !escort_owner_candidate_eligible(owner) ||
	    Escort_owner_player != -1 || escort_refresh_buddy_objnum() || escort_buddy_is_docked())
		return;
	Buddy_objnum = create_buddy_bot_at_player(owner);
	if (Buddy_objnum < 0) {
		ESCORT_DIAG("deploy failed: owner=%d no companion could be created", owner);
		HUD_init_message_literal(HM_DEFAULT, "Could not create Guide-Bot");
		return;
	}
	map_objnum_local_to_local((short)Buddy_objnum);
	generation = escort_next_owner_generation();
	Escort_spawn_generation = generation;
	packet[0] = MULTI_ESCORT_SPAWN;
	packet[1] = (ubyte)Player_num;
	packet[2] = (ubyte)owner;
	packet[3] = Objects[Buddy_objnum].id;
	packet[4] = (ubyte)target_mode;
	PUT_INTEL_INT(packet + 5, generation);
	PUT_INTEL_SHORT(packet + 9, Buddy_objnum);
	create_shortpos(&position, &Objects[Buddy_objnum], 1);
	memcpy(packet + 11, &position, sizeof(position));
	/* Queue creation before ownership can queue position or navigation updates */
	multi_send_data(packet, sizeof(packet), 2);
	escort_apply_multiplayer_owner(owner, target_mode);
	ESCORT_DIAG("deploy created: owner=%d object=%d generation=%u", owner, Buddy_objnum, generation);
}

static void escort_request_spawn(void)
{
	if (!escort_owner_candidate_eligible(Player_num))
		return;
	ESCORT_DIAG("deploy requested: player=%d generation=%u", Player_num, Escort_owner_generation);
	if (multi_i_am_master())
		escort_spawn_for_owner(Player_num);
	else
		escort_send_owner_packet(ESCORT_SPAWN_PACKET_REQUEST, Player_num,
		                         ESCORT_ROUTE_TARGET_END_OF_LEVEL, Escort_owner_generation);
}

void multi_do_escort_spawn(const ubyte *buf, int authenticated_sender)
{
	int owner = buf[2];
	int robot_id = buf[3];
	int target_mode = buf[4];
	unsigned int generation = (unsigned int)GET_INTEL_INT(buf + 5);
	int remote_objnum = GET_INTEL_SHORT(buf + 9);
	int segment = GET_INTEL_SHORT(buf + 11 + offsetof(shortpos, segment));
	shortpos position;

	if (!(Game_mode & GM_MULTI_COOP) || authenticated_sender != multi_who_is_master() ||
	    !escort_owner_packet_sender_valid(buf[1], authenticated_sender) ||
	    owner < 0 || owner >= N_players || !escort_route_target_mode_valid(target_mode) ||
	    !escort_owner_generation_is_newer(generation, Escort_spawn_generation) ||
	    remote_objnum < 0 || remote_objnum >= DXX_CLASSIC_MAX_OBJECTS ||
	    segment < 0 || segment > Highest_segment_index ||
	    escort_refresh_buddy_objnum() || escort_buddy_is_docked())
		return;

	Buddy_objnum = create_buddy_bot_at_player(Player_num);
	if (Buddy_objnum < 0)
		return;
	if (Objects[Buddy_objnum].id != robot_id) {
		obj_delete(Buddy_objnum);
		Buddy_objnum = -1;
		return;
	}
	memcpy(&position, buf + 11, sizeof(position));
	extract_shortpos(&Objects[Buddy_objnum], &position, 1);
	Objects[Buddy_objnum].last_pos = Objects[Buddy_objnum].pos;
	map_objnum_local_to_remote((short)Buddy_objnum, (short)remote_objnum, (sbyte)authenticated_sender);
	Escort_spawn_generation = generation;
	/* Reliable packets may be reordered: creation must survive newer owner state */
	if (escort_owner_generation_is_newer(generation, Escort_owner_generation)) {
		Escort_owner_generation = generation;
		escort_apply_multiplayer_owner(owner, target_mode);
	} else {
		escort_apply_multiplayer_owner(Escort_owner_player, Escort_network_target_mode);
		escort_reset_navigation_for_owner(Escort_owner_player);
		if (Escort_pending_docked)
			escort_apply_docked_state(1);
	}
	ESCORT_DIAG("deploy received: owner=%d object=%d remote=%d generation=%u",
	            owner, Buddy_objnum, remote_objnum, generation);
}

static void escort_request_docked_state(int docked)
{
	int request_kind = docked ? ESCORT_DOCK_PACKET_REQUEST : ESCORT_DEPLOY_PACKET_REQUEST;
	int state_kind = docked ? ESCORT_DOCK_PACKET_STATE : ESCORT_DEPLOY_PACKET_STATE;
	int target_mode = escort_route_target_mode_for_network();

	if (!(Game_mode & GM_MULTI_COOP) || Escort_owner_player != Player_num)
		return;
	if (multi_i_am_master()) {
		unsigned int generation = escort_next_owner_generation();
		escort_apply_docked_state(docked);
		escort_send_owner_packet(state_kind, Escort_owner_player, target_mode, generation);
		HUD_init_message(HM_DEFAULT, "%s %s", PlayerCfg.GuidebotName,
		                 docked ? "docked" : "deployed");
	} else {
		escort_send_owner_packet(request_kind, Escort_owner_player, target_mode,
		                         Escort_owner_generation);
	}
}

unsigned int escort_get_owner_generation(void)
{
	return Escort_owner_generation;
}

void multi_send_escort_owner(int owner_pnum)
{
	int target_mode = escort_route_target_mode_for_network();

	if (!(Game_mode & GM_MULTI_COOP))
		return;
	if (owner_pnum != -1 && !escort_owner_candidate_eligible(owner_pnum))
		return;
	if (multi_i_am_master()) {
		unsigned int generation = escort_next_owner_generation();
		escort_apply_multiplayer_owner(owner_pnum, target_mode);
		escort_send_owner_packet(ESCORT_OWNER_PACKET_STATE, owner_pnum, target_mode, generation);
	} else {
		escort_send_owner_packet(ESCORT_OWNER_PACKET_REQUEST, owner_pnum, target_mode, Escort_owner_generation);
	}
}

void multi_do_escort_owner(const ubyte *buf, int authenticated_sender)
{
	int claimed_sender = (int)buf[1];
	int sender;
	int new_owner = (int)(sbyte)buf[2];
	int target_mode = (int)buf[3];
	int packet_kind = (int)buf[4];
	unsigned int generation = (unsigned int)buf[5] |
	                          ((unsigned int)buf[6] << 8) |
	                          ((unsigned int)buf[7] << 16) |
	                          ((unsigned int)buf[8] << 24);

	if (!escort_owner_packet_sender_valid(claimed_sender, authenticated_sender)) {
		ESCORT_DIAG("ownership packet rejected: claimed_sender=%d authenticated_sender=%d",
		            claimed_sender,
		            authenticated_sender);
		return;
	}
	sender = authenticated_sender;
	if (sender < 0 || sender >= N_players || sender >= MAX_PLAYERS)
		return;
	if (new_owner != -1 && !escort_owner_candidate_eligible(new_owner))
		return;
	if (!escort_route_target_mode_valid(target_mode))
		return;

	if (packet_kind == ESCORT_SPAWN_PACKET_REQUEST) {
		if (!(Game_mode & GM_MULTI_COOP) || !multi_i_am_master() || sender != new_owner ||
		    generation != Escort_owner_generation)
			return;
		escort_spawn_for_owner(sender);
		return;
	}

	if (packet_kind == ESCORT_DOCK_PACKET_REQUEST ||
	    packet_kind == ESCORT_DEPLOY_PACKET_REQUEST) {
		int docked = packet_kind == ESCORT_DOCK_PACKET_REQUEST;
		int state_kind = docked ? ESCORT_DOCK_PACKET_STATE : ESCORT_DEPLOY_PACKET_STATE;

		if (!multi_i_am_master() || sender != Escort_owner_player ||
		    new_owner != Escort_owner_player || generation != Escort_owner_generation)
			return;
		generation = escort_next_owner_generation();
		escort_apply_docked_state(docked);
		escort_send_owner_packet(state_kind, Escort_owner_player, target_mode, generation);
		return;
	}
	if (packet_kind == ESCORT_DOCK_PACKET_STATE ||
	    packet_kind == ESCORT_DEPLOY_PACKET_STATE) {
		int docked = packet_kind == ESCORT_DOCK_PACKET_STATE;

		if (sender != multi_who_is_master() ||
		    !escort_owner_generation_is_newer(generation, Escort_owner_generation))
			return;
		Escort_owner_generation = generation;
		Escort_pending_docked = docked;
		escort_apply_multiplayer_owner(new_owner, target_mode);
		escort_apply_docked_state(docked);
		if (Escort_owner_player == Player_num)
			HUD_init_message(HM_DEFAULT, "%s %s", PlayerCfg.GuidebotName,
			                 docked ? "docked" : "deployed");
		return;
	}

	if (packet_kind == ESCORT_OWNER_PACKET_REQUEST) {
		if (!multi_i_am_master())
			return;
		if (!escort_owner_request_allowed(Escort_owner_player,
		                                  sender,
		                                  new_owner,
		                                  escort_owner_candidate_eligible(sender),
		                                  new_owner == -1 || escort_owner_candidate_eligible(new_owner),
		                                  Escort_owner_generation,
		                                  generation))
			return;
		generation = escort_next_owner_generation();
		escort_apply_multiplayer_owner(new_owner, target_mode);
		escort_send_owner_packet(ESCORT_OWNER_PACKET_STATE, new_owner, target_mode, generation);
		return;
	}
	if (packet_kind != ESCORT_OWNER_PACKET_STATE || sender != multi_who_is_master())
		return;
	if (!escort_owner_generation_is_newer(generation, Escort_owner_generation))
		return;
	Escort_owner_generation = generation;
	escort_apply_multiplayer_owner(new_owner, target_mode);
}

void escort_transfer_ownership_on_disconnect(int gone_pnum)
{
	int new_owner = -1;
	int i;

	if (!multi_i_am_master() || Escort_owner_player != gone_pnum)
		return;

	// Pick lowest-numbered connected player as new owner
	for (i = 0; i < N_players; i++) {
		if (i == gone_pnum)
			continue;
		if (escort_owner_candidate_eligible(i)) {
			new_owner = i;
			break;
		}
	}

	ESCORT_DIAG("transfer_ownership: gone=%d new_owner=%d", gone_pnum, new_owner);
	multi_send_escort_owner(new_owner);
}

void escort_release_control(void)
{
	int offset, candidate;
	int new_owner = -1;

	if (Escort_owner_player != Player_num)
		return;
	if (!(Game_mode & GM_MULTI_COOP))
		return;

	for (offset = 1; offset < N_players; offset++) {
		candidate = (Player_num + offset) % N_players;
		if (escort_owner_candidate_eligible(candidate)) {
			new_owner = candidate;
			break;
		}
	}
	if (new_owner < 0)
		return;

	multi_send_escort_owner(new_owner);
	HUD_init_message_literal(HM_DEFAULT, "Guide-Bot control released");
}
#endif

/* Routing mode is session state; called on the game thread before new guidance */
void escort_reset_routing(void)
{
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	escort_route_reset_navigation();
#endif
	escort_clear_secret_goal();
	escort_goal_message_reset();
	Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
	Escort_special_goal = -1;
	Escort_goal_index = -1;
	Looking_for_marker = -1;
	Last_buddy_key = -1;
	Escort_last_path_created = 0;
	if (escort_is_companion_object(Buddy_objnum)) {
		object *objp = &Objects[Buddy_objnum];
		objp->ctype.ai_info.path_length = 0;
		objp->ctype.ai_info.cur_path_index = 0;
		Ai_local_info[Buddy_objnum].mode = AIM_GOTO_PLAYER;
	}
}

#ifdef INTROSPECT_ON
int escort_menu_get_selection(void *data)
{
	return ((escort_menu *)data)->selected_item;
}

int escort_menu_get_item_count(void *data)
{
	return ((escort_menu *)data)->item_count;
}

void escort_menu_get_item_text(void *data, int item, char *buf, size_t bufsz)
{
	escort_menu_item_text((escort_menu *)data, item, buf, bufsz);
}
#endif
