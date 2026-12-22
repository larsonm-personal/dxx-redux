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
 * Header for cntrlcen.c
 *
 */

#ifndef _CNTRLCEN_H
#define _CNTRLCEN_H

#include "vecmat.h"
#include "object.h"
#include "wall.h"
//#include "switch.h"

#include "rewind_file.h"

#define CONTROLCEN_WEAPON_NUM   6

#define MAX_CONTROLCEN_LINKS    10

typedef struct control_center_triggers {
	short   num_links;
	short   seg[MAX_CONTROLCEN_LINKS];
	short   side[MAX_CONTROLCEN_LINKS];
} __pack__ control_center_triggers;

extern control_center_triggers ControlCenterTriggers;
extern int control_center_triggers_are_valid(const control_center_triggers *cct, int highest_segment_index);

typedef struct reactor {
	int model_num;
	int n_guns;
	/* Location of the gun on the reactor model */
	vms_vector gun_points[MAX_CONTROLCEN_GUNS];
	/* Orientation of the gun on the reactor model */
	vms_vector gun_dirs[MAX_CONTROLCEN_GUNS];
} __pack__ reactor;

#define MAX_REACTORS 7

extern int Num_reactors;

extern reactor Reactors[MAX_REACTORS];

static inline int get_num_reactor_models()
{
	return Num_reactors;
}

static inline int get_reactor_model_number(int id)
{
	return Reactors[id].model_num;
}

static inline reactor *get_reactor_definition(int id)
{
	if (id >= MAX_REACTORS) return &Reactors[0]; // workaround for badly-ported D1 levels
	return &Reactors[id];
}

//@@extern int N_controlcen_guns;
extern int Control_center_been_hit;
extern int Control_center_player_been_seen;
extern int Control_center_next_fire_time;
extern int Control_center_present;
extern int Dead_controlcen_object_num;
extern fix64 Last_time_cc_vis_check;
extern fix controlcen_death_silence;

//@@extern vms_vector controlcen_gun_points[MAX_CONTROLCEN_GUNS];
//@@extern vms_vector controlcen_gun_dirs[MAX_CONTROLCEN_GUNS];

// do whatever this thing does in a frame
extern void do_controlcen_frame(object *obj);

// Initialize control center for a level.
// Call when a new level is started.
extern int controlcen_boss_replaces_reactor(void);
extern void init_controlcen_for_level(void);
extern void calc_controlcen_gun_point(const reactor *reactor, object *obj,int gun_num);
extern int calc_best_gun(int num_guns, const object *objreactor, const vms_vector *objpos);

extern void do_controlcen_destroyed_stuff(object *objp);
extern void do_controlcen_dead_frame(void);

#define DEFAULT_CONTROL_CENTER_EXPLOSION_TIME 30    // Note: Usually uses Alan_pavlish_reactor_times, but can be overridden in editor.

extern fix Countdown_timer;
extern int Control_center_destroyed, Countdown_seconds_left, Total_countdown_time;
extern int Reactor_countdown_paused;
int reactor_countdown_is_active(void);
int reactor_countdown_set_paused(int paused, fix remaining_time);
void reactor_countdown_reset_pause(void);
int control_center_countdown_duration(void);
extern int Base_control_center_explosion_time;      // how long to blow up on insane
extern int Reactor_strength;

/*
 * reads n reactor structs from a PHYSFS_file
 */
extern int reactor_read_n(reactor *r, int n, rewind_file *fp);

/*
 * reads n control_center_triggers structs from a PHYSFS_file
 */
extern int control_center_triggers_read_n(control_center_triggers *cct, int n, rewind_file *fp);

/*
 * reads n control_center_triggers structs from a PHYSFS_file and swaps if specified
 */
extern int control_center_triggers_read_n_swap(control_center_triggers *cct, int n, int swap, rewind_file *fp);

extern int control_center_triggers_write(control_center_triggers *cct, rewind_file *fp);

#endif /* _CNTRLCEN_H */
