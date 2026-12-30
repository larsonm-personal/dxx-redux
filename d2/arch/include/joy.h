/*
 *
 * Header for joystick functions
 *
 */

#ifndef _JOY_H
#define _JOY_H

#include "pstypes.h"
#include "fix.h"
#include <SDL.h>

struct d_event;

#define MAX_JOYSTICKS				16
#define MAX_AXES_PER_JOYSTICK		128
#define MAX_BUTTONS_PER_JOYSTICK	128
#define MAX_HATS_PER_JOYSTICK		4
/* Kotlin InputMixer sends button = MIXER_BTN_BASE + kc_joystick_index.
 * Shared constant with TouchBindings.kt MIXER_BTN_BASE. */
#define MIXER_BTN_BASE				100
#define JOY_MAX_AXES				(MAX_AXES_PER_JOYSTICK * MAX_JOYSTICKS)
#define JOY_MAX_BUTTONS				(MAX_BUTTONS_PER_JOYSTICK * MAX_JOYSTICKS)

extern int joy_num_axes; // set to Joystick.n_axes. solve different?
extern void joy_init();
extern void joy_close();
extern void event_joystick_get_axis(struct d_event *event, int *axis, int *value);
#ifdef ANDROID
extern int event_joystick_get_previous_axis_value(struct d_event *event);
#endif
extern int event_joystick_get_touch_source(struct d_event *event);
extern void joy_flush();
extern int event_joystick_get_button(struct d_event *event);
extern int joy_get_button_state(int button);
extern void joy_button_handler(SDL_JoyButtonEvent *jbe);
extern void joy_hat_handler(SDL_JoyHatEvent *jhe);
extern int joy_axis_handler(SDL_JoyAxisEvent *jae);
extern int joy_axisbutton_handler(SDL_JoyAxisEvent *jae);
#if defined(ANDROID) && defined(INTROSPECT_ON)
extern unsigned int joy_axisbutton_get_down_edges(int button);
extern unsigned int joy_axisbutton_get_up_edges(int button);
#endif

extern int joy_axis_button_deadzone[JOY_MAX_AXES];
extern int joy_apply_deadzone(int value, int deadzone);

#endif // _JOY_H
