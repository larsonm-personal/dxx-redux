/*
 *
 * SDL joystick support
 *
 * On Android, this registers a virtual gamepad with fixed button/axis IDs
 * rather than enumerating real SDL joysticks. These virtual IDs form the
 * contract between the Kotlin input layer and the kconfig game bindings:
 *
 *   Axes:    0=LX, 1=LY, 2=RX, 3=RY, 4=LT, 5=RT, 6=BK, 7=SU
 *   Buttons: 0-9 = A,B,X,Y,L1,R1,Sel,Sta,L3,R3
 *            10-21 = axis-buttons (2 per axis, even=neg, odd=pos)
 *            22-25 = DUp,DDown,DLeft,DRight
 *            100+  = InputMixer (MIXER_BTN_BASE + kc_joystick_index)
 *
 * See android_gamepad_config.cpp for how these IDs are stored in
 * PlayerCfg.KeySettings[1][] and build-919-fixes.md for full docs.
 */

#include <string.h>   // for memset

#include "joy.h"
#include "dxxerror.h"
#include "timer.h"
#include "console.h"
#include "event.h"
#include "text.h"
#include "u_mem.h"
#include "playsave.h"
#include "kconfig.h"
#ifdef ANDROID
#include "android_axis_mailbox.h"
#include "android_virtual_gamepad.h"
#include "android_log.h"
#ifdef INTROSPECT_ON
#include "game_automate.h"
#endif
#endif

extern char *joybutton_text[]; //from kconfig.c
extern char *joyaxis_text[]; //from kconfig.c

int num_joysticks = 0;
int joy_num_axes = 0;
int joy_axis_button_deadzone[JOY_MAX_AXES];
#if defined(ANDROID) && defined(INTROSPECT_ON)
static unsigned int joy_axisbutton_down_edges[JOY_MAX_BUTTONS];
static unsigned int joy_axisbutton_up_edges[JOY_MAX_BUTTONS];

unsigned int joy_axisbutton_get_down_edges(int button)
{
	return button >= 0 && button < JOY_MAX_BUTTONS ? joy_axisbutton_down_edges[button] : 0;
}

unsigned int joy_axisbutton_get_up_edges(int button)
{
	return button >= 0 && button < JOY_MAX_BUTTONS ? joy_axisbutton_up_edges[button] : 0;
}
#endif

/* This struct is a "virtual" joystick, which includes all the axes
 * and buttons of every joystick found.
 */
static struct joyinfo {
	int n_axes;
	int n_buttons;
	int axis_value[JOY_MAX_AXES];
	ubyte button_state[JOY_MAX_BUTTONS];
	ubyte button_last_state[JOY_MAX_BUTTONS]; // for HAT movement only
} Joystick;

typedef struct d_event_joystickbutton
{
	event_type type;
	int button;
} d_event_joystickbutton;

typedef struct d_event_joystick_moved
{
	event_type	type;	// EVENT_JOYSTICK_MOVED
	int		axis;
	int 		value;
	int		touch_source;
#ifdef ANDROID
	int		previous_value;
#endif
} d_event_joystick_moved;

#ifdef ANDROID
/* Shared with android_input.c: mark touch-sourced virtual axes in the high bit. */
#define ANDROID_TOUCH_AXIS_FLAG 0x80
#endif

/* This struct is an array, with one entry for each physical joystick
 * found.
 */
static struct {
	SDL_Joystick *handle;
	int n_axes;
	int n_buttons;
	int n_hats;
	int hat_map[MAX_HATS_PER_JOYSTICK];  //Note: Descent expects hats to be buttons, so these are indices into Joystick.buttons
	int axis_map[MAX_AXES_PER_JOYSTICK];
	int button_map[MAX_BUTTONS_PER_JOYSTICK];
	int axis_button_map[MAX_AXES_PER_JOYSTICK];
} SDL_Joysticks[MAX_JOYSTICKS];

void joy_button_handler(SDL_JoyButtonEvent *jbe)
{
	int button;
	d_event_joystickbutton event;

#ifdef ANDROID
	/* Android uses a virtual joystick: button indices 0-25 and mixer
	 * buttons (100+) are already the final button value. button_map[]
	 * is never populated because no physical SDL_Joystick is opened,
	 * so identity pass-through is correct. Before this, D-pad buttons
	 * 22-25 and axis-buttons 10-21 all mapped to button 0 (Enter). */
	button = jbe->button;
#else
	button = SDL_Joysticks[jbe->which].button_map[jbe->button];
#endif

	Joystick.button_state[button] = jbe->state;

	event.type = (jbe->type == SDL_JOYBUTTONDOWN) ? EVENT_JOYSTICK_BUTTON_DOWN : EVENT_JOYSTICK_BUTTON_UP;
	event.button = button;
	con_printf(CON_DEBUG, "Sending event %s, button %d\n", (jbe->type == SDL_JOYBUTTONDOWN) ? "EVENT_JOYSTICK_BUTTON_DOWN" : "EVENT_JOYSTICK_JOYSTICK_UP", event.button);
	event_send((d_event *)&event);
}

void joy_hat_handler(SDL_JoyHatEvent *jhe)
{
	int hat = SDL_Joysticks[jhe->which].hat_map[jhe->hat];
	int hbi;
	d_event_joystickbutton event;

	//Save last state of the hat-button
	Joystick.button_last_state[hat  ] = Joystick.button_state[hat  ];
	Joystick.button_last_state[hat+1] = Joystick.button_state[hat+1];
	Joystick.button_last_state[hat+2] = Joystick.button_state[hat+2];
	Joystick.button_last_state[hat+3] = Joystick.button_state[hat+3];

	//get current state of the hat-button
	Joystick.button_state[hat  ] = ((jhe->value & SDL_HAT_UP)>0);
	Joystick.button_state[hat+1] = ((jhe->value & SDL_HAT_RIGHT)>0);
	Joystick.button_state[hat+2] = ((jhe->value & SDL_HAT_DOWN)>0);
	Joystick.button_state[hat+3] = ((jhe->value & SDL_HAT_LEFT)>0);

	//determine if a hat-button up or down event based on state and last_state
	for(hbi=0;hbi<4;hbi++)
	{
		if( !Joystick.button_last_state[hat+hbi] && Joystick.button_state[hat+hbi]) //last_state up, current state down
		{
			event.type = EVENT_JOYSTICK_BUTTON_DOWN;
			event.button = hat+hbi;
			con_printf(CON_DEBUG, "Sending event EVENT_JOYSTICK_BUTTON_DOWN, button %d\n", event.button);
			event_send((d_event *)&event);
		}
		else if(Joystick.button_last_state[hat+hbi] && !Joystick.button_state[hat+hbi])  //last_state down, current state up
		{
			event.type = EVENT_JOYSTICK_BUTTON_UP;
			event.button = hat+hbi;
			con_printf(CON_DEBUG, "Sending event EVENT_JOYSTICK_BUTTON_UP, button %d\n", event.button);
			event_send((d_event *)&event);
		}
	}
}

int joy_axis_handler(SDL_JoyAxisEvent *jae)
{
	int axis;
	int touch_source = 0;
	d_event_joystick_moved event;
	static int joy_axis_diag_count[JOY_MAX_AXES];
	int axis_value;

#ifdef ANDROID
	/* Android: virtual joystick, axis_map[] is not populated. Identity
	 * pass-through; see comment in joy_button_handler. */
	axis = jae->axis & ~ANDROID_TOUCH_AXIS_FLAG;
	touch_source = (jae->axis & ANDROID_TOUCH_AXIS_FLAG) != 0;
#else
	axis = SDL_Joysticks[jae->which].axis_map[jae->axis];
#endif

	axis_value = jae->value/256;
#ifdef ANDROID
	if (axis >= ANDROID_CONTROLLER_AXIS_OFFSET && axis < ANDROID_AXIS_MAILBOX_AXIS_COUNT)
		axis_value = jae->value;
#endif
#ifdef ANDROID
	debug_log(DLOG_TOUCH_INPUT, "quantize axis=%d touch=%d raw=%d quantized=%d",
	          axis, touch_source, jae->value, axis_value);
#endif
	// inaccurate stick is inaccurate. SDL might send SDL_JoyAxisEvent even if the value is the same as before.
#ifdef ANDROID
	/* Held virtual axes need repeated nonzero events because kconfig.c scales them by the current FrameTime. */
	if (Joystick.axis_value[axis] == axis_value && axis_value == 0)
		return 0;
#else
	if (Joystick.axis_value[axis] == axis_value)
		return 0;
#endif

	event.type = EVENT_JOYSTICK_MOVED;
	event.axis = axis;
#ifdef ANDROID
	event.previous_value = Joystick.axis_value[axis];
#endif
	event.value = Joystick.axis_value[axis] = axis_value;
	event.touch_source = touch_source;
	#ifdef ANDROID
	if (axis >= 0 && axis < JOY_MAX_AXES && (axis == 2 || axis == 3) && jae->value != 0) {
		int abs_value = event.value < 0 ? -event.value : event.value;
		int count = ++joy_axis_diag_count[axis];
		if (count <= 24 || (abs_value <= 48 && (count % 8) == 0) || (count % 64) == 0)
			debug_log(DLOG_GAME, "[joy-sdl] axis=%d touch=%d raw=%d event=%d\n", axis, touch_source, jae->value, event.value);
	}
	#endif
	con_printf(CON_DEBUG, "Sending event EVENT_JOYSTICK_MOVED, axis: %d, value: %d\n",event.axis, event.value);
	event_send((d_event *)&event);

	return 1;
}

int joy_apply_deadzone(int value, int deadzone)
{
	if (value > deadzone)
		return ((value - deadzone) * 128) / (128 - deadzone);
	else if (value < -deadzone)
		return ((value + deadzone) * 128) / (128 - deadzone);
	else
		return 0;
}

static int send_axis_button_event(unsigned button, event_type e)
{
	d_event_joystickbutton event;

	Joystick.button_state[button] = (e == EVENT_JOYSTICK_BUTTON_UP) ? 0 : 1;
#if defined(ANDROID) && defined(INTROSPECT_ON)
	if (e == EVENT_JOYSTICK_BUTTON_UP)
		++joy_axisbutton_up_edges[button];
	else
		++joy_axisbutton_down_edges[button];
	game_automate_axis_button_edge(e != EVENT_JOYSTICK_BUTTON_UP);
#endif
	event.type = e;
	event.button = button;
	con_printf(CON_DEBUG, "Sending event %sEVENT_JOYSTICK_BUTTON_DOWN, button %d\n",
		(e == EVENT_JOYSTICK_BUTTON_UP ? "EVENT_JOYSTICK_BUTTON_UP" : "EVENT_JOYSTICK_BUTTON_DOWN"), button);
	event_send((d_event *)&event);
	return 1;
}

int joy_axisbutton_handler(SDL_JoyAxisEvent *jae)
{
	int button;
	int sent = 0;
	int axis = jae->axis;

	#ifdef ANDROID
	axis &= ~ANDROID_TOUCH_AXIS_FLAG;
	#endif

	button = SDL_Joysticks[jae->which].axis_button_map[axis];
	if (button < 0)
		return 0;

#ifdef ANDROID
	/* On Android the button registration order is: base = "-" button,
	 * base+1 = "+" button.  Map them correctly so positive axis motion
	 * fires the "+" button and negative fires the "-" button. */
	int neg_btn = button;
	int pos_btn = button + 1;
#else
	// Desktop: original mapping
	int neg_btn = button + 1;
	int pos_btn = button;
#endif

	int deadzone = joy_axis_button_deadzone[axis];
	int prev_value = joy_apply_deadzone(Joystick.axis_value[axis], deadzone);
	int new_value = joy_apply_deadzone(jae->value/256, deadzone);

	if (prev_value <= 0 && new_value >= 0) // positive pressed
	{
		if (prev_value < 0) // Do previous direction release first if the case
			sent |= send_axis_button_event(neg_btn, EVENT_JOYSTICK_BUTTON_UP);
		if (new_value > 0)
			sent |= send_axis_button_event(pos_btn, EVENT_JOYSTICK_BUTTON_DOWN);
	}
	else if (prev_value >= 0 && new_value <= 0) // negative pressed
	{
		if (prev_value > 0) // Do previous direction release first if the case
			sent |= send_axis_button_event(pos_btn, EVENT_JOYSTICK_BUTTON_UP);
		if (new_value < 0)
			sent |= send_axis_button_event(neg_btn, EVENT_JOYSTICK_BUTTON_DOWN);
	}

	return sent;
}


/* ----------------------------------------------- */

void joy_init()
{
	int i,j,n;
	char temp[64];

#ifdef ANDROID
	/* On Android we never use real SDL joysticks (SDL 1.2 has no Android
	 * joystick backend).  SDL_Init(SDL_INIT_JOYSTICK) would fail and
	 * cause an early return, leaving axis_map / button_map all-zero --
	 * which maps every axis to axis 0 and every button to button 0.
	 * Instead, skip straight to registering our virtual gamepad. */
	memset(&Joystick, 0, sizeof(Joystick));
	memset(joyaxis_text, 0, JOY_MAX_AXES * sizeof(char *));
	memset(joybutton_text, 0, JOY_MAX_BUTTONS * sizeof(char *));
	for (i = 0; i < JOY_MAX_AXES; i++)
		joy_axis_button_deadzone[i] = 38;
	for (i = 0; i < ANDROID_AXIS_MAILBOX_AXIS_BUTTON_COUNT; ++i)
		android_axis_mailbox_set_button_deadzone(i, 38);

	SDL_Joysticks[0].handle = NULL;
	SDL_Joysticks[0].n_axes = ANDROID_VIRTUAL_GAMEPAD_BASE_AXES;
	SDL_Joysticks[0].n_buttons = ANDROID_VIRTUAL_GAMEPAD_BASE_BUTTONS;
	SDL_Joysticks[0].n_hats = 0;
	android_virtual_gamepad_init(SDL_Joysticks[0].axis_map,
	    SDL_Joysticks[0].button_map, SDL_Joysticks[0].axis_button_map,
	    joyaxis_text, joybutton_text);
	Joystick.n_axes = ANDROID_VIRTUAL_GAMEPAD_AXES;
	Joystick.n_buttons = ANDROID_VIRTUAL_GAMEPAD_BUTTONS;
	num_joysticks = 1;
	con_printf(CON_NORMAL, "android-joystick: registered virtual gamepad (%d axes, %d buttons)\n", Joystick.n_axes, Joystick.n_buttons);

	joy_num_axes = Joystick.n_axes;
	return;
#endif /* ANDROID */

	if (SDL_Init(SDL_INIT_JOYSTICK) < 0) {
		con_printf(CON_NORMAL, "sdl-joystick: initialisation failed: %s.",SDL_GetError());
		return;
	}

	memset(&Joystick,0,sizeof(Joystick));
	memset(joyaxis_text, 0, JOY_MAX_AXES * sizeof(char *));
	memset(joybutton_text, 0, JOY_MAX_BUTTONS * sizeof(char *));
	for (i = 0; i < JOY_MAX_AXES; i++)
		joy_axis_button_deadzone[i] = 38;

	n = SDL_NumJoysticks();

	if (n >= MAX_JOYSTICKS) {
		Warning("sdl-joystick: found %d joysticks, only %d supported.\n", n, MAX_JOYSTICKS);
		n = MAX_JOYSTICKS;
	} else
		con_printf(CON_NORMAL, "sdl-joystick: found %d joysticks\n", n);

	for (i = 0; i < n; i++) {
		con_printf(CON_NORMAL, "sdl-joystick %d: %s\n", i, SDL_JoystickName(i));
		SDL_Joysticks[num_joysticks].handle = SDL_JoystickOpen(i);
		if (SDL_Joysticks[num_joysticks].handle) {

			SDL_Joysticks[num_joysticks].n_axes
				= SDL_JoystickNumAxes(SDL_Joysticks[num_joysticks].handle);
			if(SDL_Joysticks[num_joysticks].n_axes > MAX_AXES_PER_JOYSTICK)
			{
				Warning("sdl-joystick: found %d axes, only %d supported.\n", SDL_Joysticks[num_joysticks].n_axes, MAX_AXES_PER_JOYSTICK);
				SDL_Joysticks[num_joysticks].n_axes = MAX_AXES_PER_JOYSTICK;
			}

			SDL_Joysticks[num_joysticks].n_buttons
				= SDL_JoystickNumButtons(SDL_Joysticks[num_joysticks].handle);
			if(SDL_Joysticks[num_joysticks].n_buttons > MAX_BUTTONS_PER_JOYSTICK)
			{
				Warning("sdl-joystick: found %d buttons, only %d supported.\n", SDL_Joysticks[num_joysticks].n_buttons, MAX_BUTTONS_PER_JOYSTICK);
				SDL_Joysticks[num_joysticks].n_buttons = MAX_BUTTONS_PER_JOYSTICK;
			}

			SDL_Joysticks[num_joysticks].n_hats
				= SDL_JoystickNumHats(SDL_Joysticks[num_joysticks].handle);
			if(SDL_Joysticks[num_joysticks].n_hats > MAX_HATS_PER_JOYSTICK)
			{
				Warning("sdl-joystick: found %d hats, only %d supported.\n", SDL_Joysticks[num_joysticks].n_hats, MAX_HATS_PER_JOYSTICK);
				SDL_Joysticks[num_joysticks].n_hats = MAX_HATS_PER_JOYSTICK;
			}

			con_printf(CON_NORMAL, "sdl-joystick: %d axes\n", SDL_Joysticks[num_joysticks].n_axes);
			con_printf(CON_NORMAL, "sdl-joystick: %d buttons\n", SDL_Joysticks[num_joysticks].n_buttons);
			con_printf(CON_NORMAL, "sdl-joystick: %d hats\n", SDL_Joysticks[num_joysticks].n_hats);

			for (j=0; j < SDL_Joysticks[num_joysticks].n_axes; j++)
			{
				sprintf(temp, "J%d A%d", i + 1, j + 1);
				joyaxis_text[Joystick.n_axes] = d_strdup(temp);
				SDL_Joysticks[num_joysticks].axis_map[j] = Joystick.n_axes++;
			}
			for (j=0; j < SDL_Joysticks[num_joysticks].n_buttons; j++)
			{
				sprintf(temp, "J%d B%d", i + 1, j + 1);
				joybutton_text[Joystick.n_buttons] = d_strdup(temp);
				SDL_Joysticks[num_joysticks].button_map[j] = Joystick.n_buttons++;
			}
			for (j=0; j < SDL_Joysticks[num_joysticks].n_hats; j++)
			{
				if (Joystick.n_buttons + 4 > MAX_BUTTONS_PER_JOYSTICK)
					break;
				SDL_Joysticks[num_joysticks].hat_map[j] = Joystick.n_buttons;
				//a hat counts as four buttons
				sprintf(temp, "J%d H%d%c", i + 1, j + 1, 0202);
				joybutton_text[Joystick.n_buttons++] = d_strdup(temp);
				sprintf(temp, "J%d H%d%c", i + 1, j + 1, 0177);
				joybutton_text[Joystick.n_buttons++] = d_strdup(temp);
				sprintf(temp, "J%d H%d%c", i + 1, j + 1, 0200);
				joybutton_text[Joystick.n_buttons++] = d_strdup(temp);
				sprintf(temp, "J%d H%d%c", i + 1, j + 1, 0201);
				joybutton_text[Joystick.n_buttons++] = d_strdup(temp);
			}
			for (j=0; j < SDL_Joysticks[num_joysticks].n_axes; j++)
			{
				if (Joystick.n_buttons + 2 > MAX_BUTTONS_PER_JOYSTICK)
					break;
				SDL_Joysticks[num_joysticks].axis_button_map[j] = Joystick.n_buttons;
				//an axis count as 2 buttons. negative - and positive +
				sprintf(temp, "J%d -A%d", i + 1, j + 1);
				joybutton_text[Joystick.n_buttons++] = d_strdup(temp);
				sprintf(temp, "J%d +A%d", i + 1, j + 1);
				joybutton_text[Joystick.n_buttons++] = d_strdup(temp);
			}

			num_joysticks++;
		}
		else
			con_printf(CON_NORMAL, "sdl-joystick: initialization failed!\n");

		con_printf(CON_NORMAL, "sdl-joystick: %d axes (total)\n", Joystick.n_axes);
		con_printf(CON_NORMAL, "sdl-joystick: %d buttons (total)\n", Joystick.n_buttons);
	}

	joy_num_axes = Joystick.n_axes;
}

void joy_close()
{
	SDL_JoystickClose(SDL_Joysticks[num_joysticks].handle);

	while (Joystick.n_axes--)
		d_free(joyaxis_text[Joystick.n_axes]);
	while (Joystick.n_buttons--)
		d_free(joybutton_text[Joystick.n_buttons]);
}

void event_joystick_get_axis(d_event *event, int *axis, int *value)
{
	Assert(event->type == EVENT_JOYSTICK_MOVED);

	*axis  = ((d_event_joystick_moved *)event)->axis;
	*value = ((d_event_joystick_moved *)event)->value;
}

#ifdef ANDROID
int event_joystick_get_previous_axis_value(d_event *event)
{
	Assert(event->type == EVENT_JOYSTICK_MOVED);
	return ((d_event_joystick_moved *)event)->previous_value;
}
#endif

int event_joystick_get_touch_source(d_event *event)
{
	Assert(event->type == EVENT_JOYSTICK_MOVED);

	return ((d_event_joystick_moved *)event)->touch_source;
}

void joy_flush()
{
	int i;

	if (!num_joysticks)
		return;

	for (i = 0; i < Joystick.n_buttons; i++)
		Joystick.button_state[i] = SDL_RELEASED;
}

int joy_get_button_state(int button)
{
	if (button < 0 || button >= JOY_MAX_BUTTONS)
		return 0;
	return Joystick.button_state[button] ? 1 : 0;
}

int event_joystick_get_button(d_event *event)
{
	Assert((event->type == EVENT_JOYSTICK_BUTTON_DOWN) || (event->type == EVENT_JOYSTICK_BUTTON_UP));
	return ((d_event_joystickbutton *)event)->button;
}
