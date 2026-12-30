#ifndef ANDROID_PILOT_LISTBOX_HOLD_H
#define ANDROID_PILOT_LISTBOX_HOLD_H

#ifdef ANDROID

#include "newmenu.h"

#ifdef __cplusplus
extern "C" {
#endif

void android_pilot_listbox_hold_clear(listbox *lb);
int android_pilot_listbox_hold_poll(
    listbox *lb, const char *title, int nitems, int item,
    int (*listbox_callback)(listbox *lb, d_event *event, void *userdata),
    void *userdata);
void android_pilot_listbox_mouse_down(listbox *lb, const char *title, int nitems,
                                      int item);
int android_pilot_listbox_mouse_up(
    listbox *lb, const char *title, int nitems, int item,
    int (*listbox_callback)(listbox *lb, d_event *event, void *userdata),
    void *userdata);
int android_pilot_listbox_joy_a_down(listbox *lb, const char *title, int nitems, int item);
int android_pilot_listbox_joy_a_up(
    listbox *lb, const char *title, int nitems, int item, struct window *wind,
    int (*listbox_key_command)(struct window *wind, d_event *event,
                               listbox *lb),
    int (*listbox_callback)(listbox *lb, d_event *event, void *userdata),
    void *userdata);

#ifdef __cplusplus
}
#endif

#endif

#endif