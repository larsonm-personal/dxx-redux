#ifndef ANDROID_MENU_NAVIGATION_H
#define ANDROID_MENU_NAVIGATION_H

#include "event.h"
#include "joy.h"
#include "key.h"

/* Virtual button IDs match MainActivity.gamepadButtonIndex and DPAD_JOY_BUTTON_BASE */
typedef struct android_menu_key_event {
	event_type type;
	int keycode;
} android_menu_key_event;

static inline int android_menu_button_key(int button)
{
	switch (button) {
		case 0: return KEY_ENTER;
		case 1: return KEY_ESC;
		case 4: return KEY_PAGEUP;
		case 5: return KEY_PAGEDOWN;
		case 22: return KEY_UP;
		case 23: return KEY_DOWN;
		case 24: return KEY_LEFT;
		case 25: return KEY_RIGHT;
		default: return -1;
	}
}

// Only screens that explicitly request shortcuts map X and Y to commands.
static inline int android_menu_translate_button(d_event *event, android_menu_key_event *key)
{
	if (event->type != EVENT_JOYSTICK_BUTTON_DOWN)
		return 0;
	int button = event_joystick_get_button(event);
	key->type = EVENT_KEY_COMMAND;
	switch (button) {
		case 2: key->keycode = KEY_CTRLED + KEY_D; break;
		case 3: key->keycode = KEY_CTRLED + KEY_R; break;
		default: key->keycode = android_menu_button_key(button); break;
	}
	return key->keycode >= 0;
}

// Android repeats held axes every frame. The release may have been delivered
// to a different window, so use the joystick's previous sample for both sticks.
static inline int android_menu_stick_key(int axis, int previous, int value)
{
	if (axis < 0 || axis > 3)
		return -1;
	const int horizontal = axis == 0 || axis == 2;
	if (value < -64 && previous >= -64)
		return horizontal ? KEY_LEFT : KEY_UP;
	if (value > 64 && previous <= 64)
		return horizontal ? KEY_RIGHT : KEY_DOWN;
	return -1;
}

static inline int android_menu_navigation_key(d_event *event)
{
	if (event->type == EVENT_JOYSTICK_BUTTON_DOWN)
		return android_menu_button_key(event_joystick_get_button(event));
	if (event->type == EVENT_JOYSTICK_MOVED) {
		int axis, value;
		event_joystick_get_axis(event, &axis, &value);
		return android_menu_stick_key(axis, event_joystick_get_previous_axis_value(event), value);
	}
	return -1;
}

#endif
