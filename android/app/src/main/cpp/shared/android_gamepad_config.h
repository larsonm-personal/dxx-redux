#ifndef ANDROID_GAMEPAD_CONFIG_H
#define ANDROID_GAMEPAD_CONFIG_H

#ifdef __cplusplus
extern "C" {
#endif

/* Pilot-independent defaults for preview and reset */
void android_default_key_settings(unsigned char *keyboard, unsigned char *joystick, unsigned char *mouse);

/* Activate a new pilot's initial controls, or reload bindings for an existing pilot */
void android_apply_gamepad_defaults(void);
int android_reload_live_gamepad_config(void);

#ifdef __cplusplus
}
#endif

#endif
