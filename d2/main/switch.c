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
 * New Triggers and Switches.
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "gauges.h"
#include "newmenu.h"
#include "game.h"
#include "switch.h"
#ifdef DXX_XL_RUNTIME
#include "equipment.h"
#endif
#include "d1_in_d2/d1_in_d2_levels.h"
#include "inferno.h"
#include "segment.h"
#include "dxxerror.h"
#include "gameseg.h"
#include "wall.h"
#include "texmap.h"
#include "fuelcen.h"
#include "cntrlcen.h"
#include "newdemo.h"
#include "player.h"
#include "endlevel.h"
#include "gameseq.h"
#include "multi.h"
#include "palette.h"
#include "robot.h"
#include "bm.h"
#include "byteswap.h"

#include "rewind_file_compat.h"
#include "input_demo_hooks.h"
#ifdef DXX_XL_RUNTIME
#include "preview.h"
#endif
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
#include "guidebot_extensions.h"
#include "route_confirmation.h"
#endif
#ifdef __ANDROID__
#include "android_log.h"
#include "android_profile.h"
#include "escort.h"
#include "coop/coop_travel.h"
#endif

#ifdef EDITOR
#include "editor/editor.h"
#endif

trigger Triggers[MAX_TRIGGERS];
int Num_triggers;

int trigger_exit_flags(int trigger_num)
{
	if (trigger_num < 0 || trigger_num >= Num_triggers || trigger_num >= MAX_TRIGGERS)
		return 0;
	const trigger *trig = &Triggers[trigger_num];
	const int native_flags = d1_in_d2_trigger_exit_flags(trig);
	if (native_flags >= 0)
		return native_flags;
	return trig->type == TT_EXIT ? TRIGGER_EXIT : trig->type == TT_SECRET_EXIT ? TRIGGER_SECRET_EXIT : 0;
}

static void input_demo_log_trigger_probe(const char *phase, segment *seg, short side, short objnum, int shot, int trigger_num);

//link Links[MAX_WALL_LINKS];
//int Num_links;

#ifdef EDITOR
fix trigger_time_count=F1_0;

//-----------------------------------------------------------------
// Initializes all the switches.
void trigger_init()
{
	int i;

	Num_triggers = 0;

	for (i=0;i<MAX_TRIGGERS;i++)
		{
		Triggers[i].type = 0;
		Triggers[i].flags = 0;
		Triggers[i].num_links = 0;
		Triggers[i].value = 0;
		Triggers[i].time = -1;
		memset(&Triggers[i].d1_saved, 0, sizeof(Triggers[i].d1_saved));
	    }
}
#endif

//-----------------------------------------------------------------
// Executes a link, attached to a trigger.
// Toggles all walls linked to the switch.
// Opens doors, Blasts blast walls, turns off illusions.
void do_link(const trigger *trig)
{
	int i;

	if (trig != NULL) {
		for (i=0;i<trig->num_links;i++) {
			wall_toggle(trig->seg[i], trig->side[i]);
  		}
  	}
}

//close a door
void do_close_door(const trigger *trig)
{
	int i;

	if (trig != NULL) {
		for (i=0;i<trig->num_links;i++) {
#ifdef DXX_XL_RUNTIME
            if (xl_authored_close_door(trig->seg[i], trig->side[i])) continue;
#endif
			wall_close_door(&Segments[trig->seg[i]], trig->side[i]);
		}
  	}
}

//turns lighting on.  returns true if lights were actually turned on. (they
//would not be if they had previously been shot out).
int do_light_on(const trigger *trig)
{
	int i,ret=0;

	if (trig != NULL) {
		for (i=0;i<trig->num_links;i++) {
			int segnum,sidenum;
			segnum = trig->seg[i];
			sidenum = trig->side[i];

			//check if tmap2 casts light before turning the light on.  This
			//is to keep us from turning on blown-out lights
			if (TmapInfo[Segments[segnum].sides[sidenum].tmap_num2 & 0x3fff].lighting) {
				ret |= add_light(segnum, sidenum); 		//any light sets flag
				enable_flicker(segnum, sidenum);
			}
		}
	}

	return ret;
}

//turns lighting off.  returns true if lights were actually turned off. (they
//would not be if they had previously been shot out).
int do_light_off(const trigger *trig)
{
	int i,ret=0;

	if (trig != NULL) {
		for (i=0;i<trig->num_links;i++) {
			int segnum,sidenum;
			segnum = trig->seg[i];
			sidenum = trig->side[i];

			//check if tmap2 casts light before turning the light off.  This
			//is to keep us from turning off blown-out lights
			if (TmapInfo[Segments[segnum].sides[sidenum].tmap_num2 & 0x3fff].lighting) {
				ret |= subtract_light(segnum, sidenum); 	//any light sets flag
				disable_flicker(segnum, sidenum);
			}
  		}
  	}

	return ret;
}

// Unlocks all doors linked to the switch.
void do_unlock_doors(const trigger *trig)
{
	int i;

	if (trig != NULL) {
		for (i=0;i<trig->num_links;i++) {
			const int wall_num = Segments[trig->seg[i]].sides[trig->side[i]].wall_num;
			if (wall_num < 0 || wall_num >= Num_walls)
				continue;
			/* Unlocking also removes a key requirement on an otherwise unlocked door. */
			if (!(Walls[wall_num].flags & WALL_DOOR_LOCKED) && Walls[wall_num].keys == KEY_NONE)
				continue;
			Walls[wall_num].flags &= ~WALL_DOOR_LOCKED;
			Walls[wall_num].keys = KEY_NONE;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			escort_route_notify_wall_changed(wall_num);
#endif
		}
  	}
}

// Return trigger number if door is controlled by a wall switch, else return -1.
int door_is_wall_switched(int wall_num)
{
	int i, t;

	for (t=0; t<Num_triggers; t++) {
		for (i=0; i<Triggers[t].num_links; i++) {
			if (Segments[Triggers[t].seg[i]].sides[Triggers[t].side[i]].wall_num == wall_num) {
				return t;
			}
	  	}
	}

	return -1;
}

void flag_wall_switched_doors(void)
{
	int	i;

	for (i=0; i<Num_walls; i++) {
		if (door_is_wall_switched(i))
			Walls[i].flags |= WALL_WALL_SWITCH;
	}

}

// Locks all doors linked to the switch.
void do_lock_doors(const trigger *trig)
{
	int i;

	if (trig != NULL) {
		for (i=0;i<trig->num_links;i++) {
			const int wall_num = Segments[trig->seg[i]].sides[trig->side[i]].wall_num;
			if (wall_num < 0 || wall_num >= Num_walls || (Walls[wall_num].flags & WALL_DOOR_LOCKED))
				continue;
			Walls[wall_num].flags |= WALL_DOOR_LOCKED;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			escort_route_notify_wall_changed(wall_num);
#endif
		}
  	}
}

// Instant transitions can target both faces in the same link list
static void set_trigger_wall_type(int wall_num, int new_type)
{
	if (wall_num < 0 || wall_num >= Num_walls || Walls[wall_num].type == new_type)
		return;
	Walls[wall_num].type = new_type;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	escort_route_notify_wall_changed(wall_num);
#endif
}

// Changes walls pointed to by a trigger. returns true if any walls changed
int do_change_walls(const trigger *trig)
{
	int i,ret=0;
	int trigger_num = -1;
	for (i=0; i<Num_triggers; i++)
		if (trig == &Triggers[i]) { trigger_num = i; break; }
#ifdef __ANDROID__
	const long long profile_started_us = android_profile_monotonic_us();
	long long profile_transition_us = 0;
	long long profile_stuck_us = 0;
#endif

	if (trig != NULL) {
		for (i=0;i<trig->num_links;i++) {
			segment *segp,*csegp;
			short side,cside;
			int new_wall_type;
#ifdef __ANDROID__
			long long phase_started_us;
			long long transition_us;
			long long stuck_us;
#endif

			segp = &Segments[trig->seg[i]];
			side = trig->side[i];
			input_demo_log_trigger_probe("change_link_before", segp, side, -1, 0, trigger_num);
#ifdef DXX_XL_RUNTIME
			/* XL DoChangeWalls skips an absent wall and continues with later links */
			if (xl_level_extensions_active() && segp->sides[side].wall_num == -1)
				continue;
#endif

			if (segp->children[side] < 0)
			{
				csegp = NULL;
				cside = -1;
			}
			else
			{
				csegp = &Segments[segp->children[side]];
				cside = find_connect_side(segp, csegp);
				Assert(cside != -1);
			}

			//segp->sides[side].wall_num = -1;
			//csegp->sides[cside].wall_num = -1;

			switch (trig->type) {
				case TT_OPEN_WALL:		new_wall_type = WALL_OPEN; break;
				case TT_CLOSE_WALL:		new_wall_type = WALL_CLOSED; break;
				case TT_ILLUSORY_WALL:	new_wall_type = WALL_ILLUSION; break;
			        default:
					Assert(0); /* new_wall_type unset */
					return(0);
					break;
			}

			if (Walls[segp->sides[side].wall_num].type == new_wall_type &&
			    (cside < 0 || csegp->sides[cside].wall_num < 0 ||
			     Walls[csegp->sides[cside].wall_num].type == new_wall_type))
				continue;		//already in correct state, so skip

			ret = 1;

#ifdef __ANDROID__
			phase_started_us = android_profile_monotonic_us();
#endif
			switch (trig->type) {

				case TT_OPEN_WALL:
					if ((TmapInfo[segp->sides[side].tmap_num].flags & TMI_FORCE_FIELD)) {
						vms_vector pos;
						compute_center_point_on_side(&pos, segp, side );
						#ifdef DXX_XL_RUNTIME
						if (xl_trigger_cue_enabled(trig, SOUND_FORCEFIELD_OFF))
						#endif
						digi_link_sound_to_pos( SOUND_FORCEFIELD_OFF, segp-Segments, side, &pos, 0, F1_0 );
						set_trigger_wall_type(segp->sides[side].wall_num, new_wall_type);
						digi_kill_sound_linked_to_segment(segp-Segments,side,SOUND_FORCEFIELD_HUM);
						if (cside > -1 && csegp->sides[cside].wall_num > -1)
						{
							set_trigger_wall_type(csegp->sides[cside].wall_num, new_wall_type);
							digi_kill_sound_linked_to_segment(csegp-Segments, cside, SOUND_FORCEFIELD_HUM);
						}
					}
					else
						start_wall_cloak(segp,side);

					ret = 1;

					break;

				case TT_CLOSE_WALL:
					if ((TmapInfo[segp->sides[side].tmap_num].flags & TMI_FORCE_FIELD)) {
						vms_vector pos;
						compute_center_point_on_side(&pos, segp, side );
						digi_link_sound_to_pos(SOUND_FORCEFIELD_HUM,segp-Segments,side,&pos,1, F1_0/2);
						set_trigger_wall_type(segp->sides[side].wall_num, new_wall_type);
						if (cside > -1 && csegp->sides[cside].wall_num > -1)
							set_trigger_wall_type(csegp->sides[cside].wall_num, new_wall_type);
					}
					else
						start_wall_decloak(segp,side);
					break;

				case TT_ILLUSORY_WALL:
					set_trigger_wall_type(segp->sides[side].wall_num, new_wall_type);
					if (cside > -1 && csegp->sides[cside].wall_num > -1)
						set_trigger_wall_type(csegp->sides[cside].wall_num, new_wall_type);
					break;
			}
#ifdef __ANDROID__
			transition_us = android_profile_monotonic_us() - phase_started_us;
			profile_transition_us += transition_us;
#endif
			input_demo_log_trigger_probe("change_link_after", segp, side, -1, 0, trigger_num);


#ifdef __ANDROID__
			phase_started_us = android_profile_monotonic_us();
#endif
			kill_stuck_objects(segp->sides[side].wall_num);
			if (cside > -1 && csegp->sides[cside].wall_num > -1)
				kill_stuck_objects(csegp->sides[cside].wall_num);
#ifdef __ANDROID__
			stuck_us = android_profile_monotonic_us() - phase_started_us;
			profile_stuck_us += stuck_us;
			if (debug_log_enabled[DLOG_PROFILING])
				debug_log(
				    DLOG_PROFILING,
				    "wall_trigger_link trigger=%d link=%d seg=%d side=%d wall=%d "
				    "child=%d cside=%d transition_us=%lld stuck_us=%lld",
				    trigger_num, i, (int) (segp - Segments), side,
				    segp->sides[side].wall_num, segp->children[side], cside,
				    transition_us, stuck_us);
#endif

  		}
  	}
#ifdef __ANDROID__
	if (debug_log_enabled[DLOG_PROFILING])
		debug_log(
		    DLOG_PROFILING,
		    "wall_trigger_change trigger=%d type=%d links=%d changed=%d "
		    "total_us=%lld transition_us=%lld stuck_us=%lld",
		    trigger_num,
		    trigger_num >= 0 && trigger_num < Num_triggers
		        ? trig->type
		        : -1,
		    trigger_num >= 0 && trigger_num < Num_triggers
		        ? trig->num_links
		        : 0,
		    ret, android_profile_monotonic_us() - profile_started_us,
		    profile_transition_us, profile_stuck_us);
#endif

	return ret;
}

static void print_trigger_message(int pnum, int trig, int shot, const char *message)
{
	char text[MULTI_TRIGGER_MESSAGE_LEN];

	if (pnum != Player_num || !shot || (Triggers[trig].flags & TF_NO_MESSAGE))
		return;

	snprintf(text, sizeof(text), message, Triggers[trig].num_links > 1 ? "s" : "");
	HUD_init_message_literal(HM_DEFAULT, text);
#ifdef NETWORK
	if (Game_mode & GM_MULTI_COOP)
		multi_send_trigger_message(text);
#endif
}


static void do_matcen(const trigger *trig, int player)
{
	if (!trig)
		return;
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active()) {
		xl_trigger_producers(trig, player == Player_num);
		return;
	}
#else
	(void)player;
#endif
	for (int i = 0; i < trig->num_links; ++i)
		trigger_matcen(trig->seg[i]);
}

void do_il_on(const trigger *trig)
{
	int i;
#ifdef DXX_XL_RUNTIME
	if (xl_trigger_illusion_action(trig)) return;
#endif

	if (trig != NULL) {
		for (i=0;i<trig->num_links;i++) {
			wall_illusion_on(&Segments[trig->seg[i]], trig->side[i]);
  		}
  	}
}

void do_il_off(const trigger *trig)
{
	int i;
#ifdef DXX_XL_RUNTIME
	if (xl_trigger_illusion_action(trig)) return;
#endif

	if (trig != NULL) {
		for (i=0;i<trig->num_links;i++) {
			vms_vector	cp;
			segment		*seg = &Segments[trig->seg[i]];
			int			side = trig->side[i];

			wall_illusion_off(seg, side);

			compute_center_point_on_side(&cp, seg, side );
			digi_link_sound_to_pos( SOUND_WALL_REMOVED, seg-Segments, side, &cp, 0, F1_0 );

  		}
  	}
}

extern void EnterSecretLevel(void);
extern void ExitSecretLevel(void);

static void input_demo_log_trigger_probe(const char *phase, segment *seg, short side, short objnum, int shot, int trigger_num)
{
	char probe[512];
	object *objp = NULL;
	int wall_num = -1;
	int wall_type = -1;
	int wall_state = -1;
	int wall_flags = -1;
	int wall_trigger = -1;
	int obj_type = -1;
	int obj_id = -1;
	int obj_sig = -1;
	int obj_seg = -1;
	int player_connected = (Player_num >= 0 && Player_num < MAX_PLAYERS) ? Players[Player_num].connected : -1;

	if (!input_demo_replay_homing_desync_probe_active())
		return;
	if (objnum >= 0 && objnum <= Highest_object_index) {
		objp = &Objects[objnum];
		obj_type = objp->type;
		obj_id = objp->id;
		obj_sig = objp->signature;
		obj_seg = objp->segnum;
	}
	if (seg && side >= 0 && side < MAX_SIDES_PER_SEGMENT) {
		wall_num = seg->sides[side].wall_num;
		if (wall_num >= 0 && wall_num < Num_walls) {
			wall *wallp = &Walls[wall_num];

			wall_type = wallp->type;
			wall_state = wallp->state;
			wall_flags = wallp->flags;
			wall_trigger = wall_trigger_index(wallp->trigger);
		}
	}
	snprintf(probe, sizeof(probe),
		"phase=%s seg=%d side=%d shot=%d obj=%d obj_type=%d obj_id=%d obj_sig=%d obj_seg=%d wall=%d wall_type=%d wall_state=%d wall_flags=0x%x wall_trigger=%d trigger=%d game_mode=0x%x player=%d connected=%d",
		phase,
		seg ? (int)(seg - Segments) : -1,
		side,
		shot,
		objnum,
		obj_type,
		obj_id,
		obj_sig,
		obj_seg,
		wall_num,
		wall_type,
		wall_state,
		wall_flags,
		wall_trigger,
		trigger_num,
		Game_mode,
		Player_num,
		player_connected);
	input_demo_append_replay_probe_message("trigger_probe", objp, probe);
}

int wall_is_forcefield(trigger *trig)
{
	int i;

	for (i=0;i<trig->num_links;i++)
		if ((TmapInfo[Segments[trig->seg[i]].sides[trig->side[i]].tmap_num].flags & TMI_FORCE_FIELD))
			break;

	return (i<trig->num_links);
}

#ifdef DXX_XL_RUNTIME
// Object events use the same leaf mechanics without a player-only wall entry
int xl_object_classic_action(const trigger *trig)
{
	switch (trig->type) {
		case TT_OPEN_DOOR: do_link(trig); break;
		case TT_CLOSE_DOOR: do_close_door(trig); break;
		case TT_UNLOCK_DOOR: do_unlock_doors(trig); break;
		case TT_LOCK_DOOR: do_lock_doors(trig); break;
		case TT_OPEN_WALL:
		case TT_CLOSE_WALL:
		case TT_ILLUSORY_WALL: do_change_walls(trig); break;
		case TT_MATCEN: do_matcen(trig, -1); break;
		case TT_ILLUSION_ON: do_il_on(trig); break;
		case TT_ILLUSION_OFF: do_il_off(trig); break;
		case TT_LIGHT_OFF: do_light_off(trig); break;
		case TT_LIGHT_ON: do_light_on(trig); break;
		// Reference object events pass player -1, so these skip player transitions
		case TT_EXIT:
		case TT_SECRET_EXIT: break;
		default: return 1;
	}
	return 0;
}
#endif

int check_trigger_sub(int trigger_num, int pnum,int shot)
{
	if (trigger_num < 0 || trigger_num >= Num_triggers)
		return 1;
	trigger *trig = &Triggers[trigger_num];

	if (pnum < 0 || pnum >= MAX_PLAYERS)
		return 1;
	if ((Game_mode & GM_MULTI) && (Players[pnum].connected != CONNECT_PLAYING)) // as a host we may want to handle triggers for our clients. to do that properly we must check wether we (host) or client is actually playing.
		return 1;

#ifdef DXX_XL_RUNTIME
	const int xl_result = xl_wall_trigger(trigger_num, Players[pnum].objnum, shot);
	if (xl_result >= 0) {
		xl_preview_trigger_result(trigger_num, shot, xl_result);
		return xl_result;
	}
#endif

#ifdef __ANDROID__
	if (coop_travel_handle_exit_trigger(trigger_num, pnum, shot))
		return 1;
#endif
	const int native_result = d1_in_d2_activate_trigger(trigger_num, pnum);
	if (native_result >= 0) {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		if (!native_result)
			escort_route_notify_trigger_changed(trigger_num);
#endif
		return native_result;
	}
	if (trig->flags & TF_DISABLED)
		return 1;		//1 means don't send trigger hit to other players

	if ((trig->flags & TF_ONE_SHOT)
#ifdef DXX_XL_RUNTIME
	    && !xl_wall_trigger_stock_active()
#endif
	)		//if this is a one-shot...
		trig->flags |= TF_DISABLED;		//..then don't let it happen again

	switch (trig->type) {

		case TT_EXIT:

			if (pnum!=Player_num)
			  break;

                        if (!EMULATING_D1)
			  digi_stop_digi_sounds();  //Sound shouldn't cut out when exiting a D1 lvl

			if (Current_level_num > 0) {
#ifdef DXX_XL_RUNTIME
				xl_wall_trigger_exit();
#endif
				start_endlevel_sequence();
			} else if (Current_level_num < 0) {
				if ((Players[Player_num].shields < 0) || Player_is_dead)
					break;
				// Authored secret exits can also have a rendered escape tunnel
#ifdef DXX_XL_RUNTIME
				xl_wall_trigger_exit();
#endif
				start_endlevel_sequence();
				return 1;
			} else {
				#ifdef EDITOR
					nm_messagebox( "Yo!", 1, "You have hit the exit trigger!", "" );
				#else
					Int3();		//level num == 0, but no editor!
				#endif
			}
			return 1;
			break;

		case TT_SECRET_EXIT: {
			int	truth;

			if (pnum!=Player_num)
				break;

			if ((Players[Player_num].shields < 0) || Player_is_dead)
				break;

			if (is_SHAREWARE || is_MAC_SHARE) {
				HUD_init_message_literal(HM_DEFAULT, "Secret Level Teleporter disabled in Descent 2 Demo");
				digi_play_sample( SOUND_BAD_SELECTION, F1_0 );
				break;
			}

			if (Game_mode & GM_MULTI) {
				HUD_init_message_literal(HM_DEFAULT, "Secret Level Teleporter disabled in multiplayer!");
				digi_play_sample( SOUND_BAD_SELECTION, F1_0 );
				break;
			}

			truth = p_secret_level_destroyed();

			if (Newdemo_state == ND_STATE_RECORDING)			// record whether we're really going to the secret level
				newdemo_record_secret_exit_blown(truth);

			if ((Newdemo_state != ND_STATE_PLAYBACK) && truth) {
				HUD_init_message_literal(HM_DEFAULT, "Secret Level destroyed.  Exit disabled.");
				digi_play_sample( SOUND_BAD_SELECTION, F1_0 );
				break;
			}

			if (Newdemo_state == ND_STATE_RECORDING)		// stop demo recording
				if (!newdemo_stop_quick_recording())
					Newdemo_state = ND_STATE_PAUSED;

			digi_stop_digi_sounds();

#ifdef DXX_XL_RUNTIME
			xl_wall_trigger_exit();
#endif
			EnterSecretLevel();
			Control_center_destroyed = 0;
			return 1;
			break;

		}

		case TT_OPEN_DOOR:
			do_link(trig);
			print_trigger_message (pnum,trigger_num,shot,"Door%s opened!");

			break;

		case TT_CLOSE_DOOR:
			do_close_door(trig);
			print_trigger_message (pnum,trigger_num,shot,"Door%s closed!");
			break;

		case TT_UNLOCK_DOOR:
			do_unlock_doors(trig);
			print_trigger_message (pnum,trigger_num,shot,"Door%s unlocked!");

			break;

		case TT_LOCK_DOOR:
			do_lock_doors(trig);
			print_trigger_message (pnum,trigger_num,shot,"Door%s locked!");

			break;

		case TT_OPEN_WALL:
			if (do_change_walls(trig))
			{
				if (wall_is_forcefield(trig))
					print_trigger_message (pnum,trigger_num,shot,"Force field%s deactivated!");
				else
					print_trigger_message (pnum,trigger_num,shot,"Wall%s opened!");
			}
			break;

		case TT_CLOSE_WALL:
			if (do_change_walls(trig))
			{
				if (wall_is_forcefield(trig))
					print_trigger_message (pnum,trigger_num,shot,"Force field%s activated!");
				else
					print_trigger_message (pnum,trigger_num,shot,"Wall%s closed!");
			}
			break;

		case TT_ILLUSORY_WALL:
			//don't know what to say, so say nothing
			do_change_walls(trig);
			break;

		case TT_MATCEN:
			if (!(Game_mode & GM_MULTI) || (Game_mode & GM_MULTI_ROBOTS))
				do_matcen(trig, pnum);
			break;

		case TT_ILLUSION_ON:
			do_il_on(trig);
			print_trigger_message (pnum,trigger_num,shot,"Illusion%s on!");
			break;

		case TT_ILLUSION_OFF:
			do_il_off(trig);
			print_trigger_message (pnum,trigger_num,shot,"Illusion%s off!");
			break;

		case TT_LIGHT_OFF:
			if (do_light_off(trig))
				print_trigger_message (pnum,trigger_num,shot,"Light%s off!");
			break;

		case TT_LIGHT_ON:
			if (do_light_on(trig))
				print_trigger_message (pnum,trigger_num,shot,"Light%s on!");

			break;

		default:
			Int3();
			break;
	}

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	escort_route_notify_trigger_changed(trigger_num);
#endif

	return 0;
}

//-----------------------------------------------------------------
// Checks for a trigger whenever an object hits a trigger side.
void check_trigger(segment *seg, short side, short objnum,int shot)
{
	int wall_num, trigger_num;	//, ctrigger_num;
	//segment *csegp;
 	//short cside;
	input_demo_log_trigger_probe("entry", seg, side, objnum, shot, -1);

#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active() && side >= 0 && side < MAX_SIDES_PER_SEGMENT) {
		const int xl_wall = seg->sides[side].wall_num;
		if (xl_wall >= 0 && xl_wall < Num_walls) {
			const int xl_trigger = wall_trigger_index(Walls[xl_wall].trigger);
			/* Classic player actions retain recording and route-confirmation entry gates */
			if (xl_trigger >= 0 && xl_trigger < Num_triggers &&
			    (Triggers[xl_trigger].type > 13 || (objnum >= 0 && objnum <= Highest_object_index && Objects[objnum].type != OBJ_PLAYER))) {
				const int xl_result = xl_wall_trigger(xl_trigger, objnum, shot);
				if (xl_result >= 0) {
					xl_preview_trigger_result(xl_trigger, shot, xl_result);
					return;
				}
			}
		}
	}
#endif

	if ((Game_mode & GM_MULTI) && (Players[Player_num].connected != CONNECT_PLAYING)) { // as a host we may want to handle triggers for our clients. so this function may be called when we are not playing.
		input_demo_log_trigger_probe("skip_not_connected", seg, side, objnum, shot, -1);
		return;
	}

	if ((objnum == Players[Player_num].objnum) || ((Objects[objnum].type == OBJ_ROBOT) && (Robot_info[Objects[objnum].id].companion))) {

		if ( Newdemo_state == ND_STATE_RECORDING )
			newdemo_record_trigger( seg-Segments, side, objnum,shot);

		wall_num = seg->sides[side].wall_num;
		if ( wall_num == -1 ) {
			input_demo_log_trigger_probe("skip_no_wall", seg, side, objnum, shot, -1);
			return;
		}

		trigger_num = wall_trigger_index(Walls[wall_num].trigger);

		if (trigger_num < 0 || trigger_num >= Num_triggers) {
			input_demo_log_trigger_probe("skip_no_trigger", seg, side, objnum, shot, -1);
			return;
		}

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
		const int exit_flags = trigger_exit_flags(trigger_num);
		if (exit_flags &&
		    route_confirmation_handle_requested_exit_trigger(objnum, trigger_num))
			return;
		if ((exit_flags & TRIGGER_EXIT) &&
		    route_confirmation_handle_exit_trigger(objnum))
			return;
#endif

		input_demo_log_trigger_probe("before_sub", seg, side, objnum, shot, trigger_num);
		#ifdef __ANDROID__
		/* Capture the crossed wall before later movement or network delivery */
		if (coop_travel_handle_exit_crossing(trigger_num, objnum == Players[Player_num].objnum ? Player_num : -1, shot, seg - Segments, side))
			return;
		#endif

		int result = d1_in_d2_cross_trigger(trigger_num, seg, side, objnum, shot);
		if (result < 0)
			result = check_trigger_sub(trigger_num, Player_num, shot);
#ifdef DXX_XL_RUNTIME
		xl_preview_trigger_result(trigger_num, shot, result);
#endif
		if (result) {
			input_demo_log_trigger_probe("sub_returned_skip", seg, side, objnum, shot, trigger_num);
			return;
		}

		input_demo_log_trigger_probe("handled", seg, side, objnum, shot, trigger_num);
		input_demo_trace_trigger_activation(seg - Segments, side, objnum, shot, trigger_num);

#ifdef NETWORK
		if (Game_mode & GM_MULTI)
			multi_send_trigger(trigger_num);
#endif
	}
}

void triggers_frame_process()
{
	int i;
#ifdef DXX_XL_RUNTIME
	xl_wall_trigger_frame();
#endif

	for (i=0;i<Num_triggers;i++) {
#ifdef DXX_XL_RUNTIME
		/* XL time is a scheduling descriptor, not a stock countdown */
		if (xl_level_extensions_active())
			continue;
#endif
		if (Triggers[i].time >= 0)
			Triggers[i].time -= FrameTime;
	}
}

/*
 * reads a v29_trigger structure from a PHYSFS_file
 */
extern void v29_trigger_read(v29_trigger *t, PHYSFS_file *fp)
{
	int i;

	t->type = PHYSFSX_readByte(fp);
	t->flags = PHYSFSX_readShort(fp);
	t->value = PHYSFSX_readFix(fp);
	t->time = PHYSFSX_readFix(fp);
	t->link_num = PHYSFSX_readByte(fp);
	t->num_links = PHYSFSX_readShort(fp);
	for (i=0; i<MAX_WALLS_PER_LINK; i++ )
		t->seg[i] = PHYSFSX_readShort(fp);
	for (i=0; i<MAX_WALLS_PER_LINK; i++ )
		t->side[i] = PHYSFSX_readShort(fp);
}

/*
 * reads a v30_trigger structure from a PHYSFS_file
 */
extern void v30_trigger_read(v30_trigger *t, PHYSFS_file *fp)
{
	int i;

	t->flags = PHYSFSX_readShort(fp);
	t->num_links = PHYSFSX_readByte(fp);
	t->pad = PHYSFSX_readByte(fp);
	t->value = PHYSFSX_readFix(fp);
	t->time = PHYSFSX_readFix(fp);
	for (i=0; i<MAX_WALLS_PER_LINK; i++ )
		t->seg[i] = PHYSFSX_readShort(fp);
	for (i=0; i<MAX_WALLS_PER_LINK; i++ )
		t->side[i] = PHYSFSX_readShort(fp);
}

/*
 * reads a trigger structure from a PHYSFS_file
 */
extern void trigger_read(trigger *t, PHYSFS_file *fp)
{
	int i;
	memset(&t->d1_saved, 0, sizeof(t->d1_saved));

	t->type = PHYSFSX_readByte(fp);
	t->flags = PHYSFSX_readByte(fp);
	t->num_links = PHYSFSX_readByte(fp);
	t->pad = PHYSFSX_readByte(fp);
	t->value = PHYSFSX_readFix(fp);
	t->time = PHYSFSX_readFix(fp);
	for (i=0; i<MAX_WALLS_PER_LINK; i++ )
		t->seg[i] = PHYSFSX_readShort(fp);
	for (i=0; i<MAX_WALLS_PER_LINK; i++ )
		t->side[i] = PHYSFSX_readShort(fp);
}

void trigger_swap(trigger *t, int swap)
{
	int i;

	if (!swap)
		return;

	t->value = SWAPINT(t->value);
	t->time = SWAPINT(t->time);
	for (i=0; i<MAX_WALLS_PER_LINK; i++ )
		t->seg[i] = SWAPSHORT(t->seg[i]);
	for (i=0; i<MAX_WALLS_PER_LINK; i++ )
		t->side[i] = SWAPSHORT(t->side[i]);
}

/*
 * reads n trigger structs from a PHYSFS_file and swaps if specified
 */
int trigger_read_n_swap(trigger *t, int n, int swap, PHYSFS_file *fp)
{
	int i;

	for (i = 0; i < n; i++) {
		memset(&t[i].d1_saved, 0, sizeof(t[i].d1_saved));
		if (PHYSFS_read(fp, &t[i], TRIGGER_DISK_SIZE, 1) != 1) return 0;
		if (swap)
			trigger_swap(&t[i], swap);
	}
	return 1;
}

void trigger_write(trigger *t, short version, PHYSFS_file *fp)
{
	int i;

	if (version <= 29)
		PHYSFSX_writeU8(fp, 0);		// unused 'type'
	else if (version >= 31)
		PHYSFSX_writeU8(fp, t->type);

	short source_flags;
	if (version <= 30 && d1_in_d2_trigger_source_flags(t, &source_flags))
		PHYSFS_writeSLE16(fp, source_flags);
	else if (version <= 30)
		switch (t->type)
		{
			case TT_OPEN_DOOR:
				PHYSFS_writeSLE16(fp, TRIGGER_CONTROL_DOORS | ((t->flags & TF_ONE_SHOT) ? TRIGGER_ONE_SHOT : 0));
				break;

			case TT_EXIT:
				PHYSFS_writeSLE16(fp, TRIGGER_EXIT | ((t->flags & TF_ONE_SHOT) ? TRIGGER_ONE_SHOT : 0));
				break;

			case TT_MATCEN:
				PHYSFS_writeSLE16(fp, TRIGGER_MATCEN | ((t->flags & TF_ONE_SHOT) ? TRIGGER_ONE_SHOT : 0));
				break;

			case TT_ILLUSION_OFF:
				PHYSFS_writeSLE16(fp, TRIGGER_ILLUSION_OFF | ((t->flags & TF_ONE_SHOT) ? TRIGGER_ONE_SHOT : 0));
				break;

			case TT_SECRET_EXIT:
				PHYSFS_writeSLE16(fp, TRIGGER_SECRET_EXIT | ((t->flags & TF_ONE_SHOT) ? TRIGGER_ONE_SHOT : 0));
				break;

			case TT_ILLUSION_ON:
				PHYSFS_writeSLE16(fp, TRIGGER_ILLUSION_ON | ((t->flags & TF_ONE_SHOT) ? TRIGGER_ONE_SHOT : 0));
				break;

			case TT_UNLOCK_DOOR:
				PHYSFS_writeSLE16(fp, TRIGGER_UNLOCK_DOORS | ((t->flags & TF_ONE_SHOT) ? TRIGGER_ONE_SHOT : 0));
				break;

			case TT_OPEN_WALL:
				PHYSFS_writeSLE16(fp, TRIGGER_OPEN_WALL | ((t->flags & TF_ONE_SHOT) ? TRIGGER_ONE_SHOT : 0));
				break;

			case TT_CLOSE_WALL:
				PHYSFS_writeSLE16(fp, TRIGGER_CLOSE_WALL | ((t->flags & TF_ONE_SHOT) ? TRIGGER_ONE_SHOT : 0));
				break;

			case TT_ILLUSORY_WALL:
				PHYSFS_writeSLE16(fp, TRIGGER_ILLUSORY_WALL | ((t->flags & TF_ONE_SHOT) ? TRIGGER_ONE_SHOT : 0));
				break;

			default:
				Int3();
				PHYSFS_writeSLE16(fp, 0);
				break;
		}
	else
		PHYSFSX_writeU8(fp, t->flags);

	if (version >= 30)
	{
		PHYSFSX_writeU8(fp, t->num_links);
		PHYSFSX_writeU8(fp, t->pad);
	}

	PHYSFSX_writeFix(fp, t->value);
	PHYSFSX_writeFix(fp, t->time);

	if (version <= 29)
	{
		PHYSFSX_writeU8(fp, d1_in_d2_trigger_source_link(t));
		PHYSFS_writeSLE16(fp, t->num_links);
	}

	for (i = 0; i < MAX_WALLS_PER_LINK; i++)
		PHYSFS_writeSLE16(fp, t->seg[i]);
	for (i = 0; i < MAX_WALLS_PER_LINK; i++)
		PHYSFS_writeSLE16(fp, t->side[i]);
}
