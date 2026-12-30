#ifndef PLAYSAVE_ANDROID_SHARED_H
#define PLAYSAVE_ANDROID_SHARED_H

#include <stdio.h>
#include "pstypes.h"

#ifdef __cplusplus
extern "C" {
#endif

struct PHYSFS_File;
void playsave_android_read_music_section(struct PHYSFS_File *file);
void playsave_android_write_music_section(struct PHYSFS_File *file);

int android_is_real_pilot_callsign(const char *callsign);
int android_pilot_filename_is_selectable(const char *filename);
int android_find_fallback_pilot(char *callsign, const char *excluded_callsign);

void android_get_default_pilot_prefs(int *cockpit_mode, int *auto_leveling);
void android_get_default_visual_prefs(int *alpha_effects, int *dynlight_color);
void android_get_default_hud_prefs(int *show_counts, int *show_boss_health_bar, int *map_cheats_accessible);
void android_get_default_music_prefs(int *source, int *prefer_mission, int *play_order, int *volume);
int plx_read_hud_prefs(const char *path, int *show_counts, int *show_boss_health_bar, int *map_cheats_accessible);
int plx_write_hud_prefs(const char *path, int show_counts, int show_boss_health_bar, int map_cheats_accessible);
int plx_read_original_homing(const char *path, int *original_homing);
int plx_write_original_homing(const char *path, int original_homing);
int plx_reset_autoselect_only_once(const char *path);
int plx_read_visual_prefs(const char *path, int *alpha_effects, int *dynlight_color);
int plx_write_visual_prefs(const char *path, int alpha_effects, int dynlight_color);
int plx_read_music_prefs(const char *path, int *source, int *prefer_mission, int *play_order, int *volume);
int plx_write_music_prefs(const char *path, int source, int prefer_mission, int play_order, int volume);
struct playsave_binary_layout;
int playsave_android_get_layout(FILE *f, struct playsave_binary_layout *layout);
FILE *playsave_android_open_pilot(const char *path, struct playsave_binary_layout *layout);
int plr_patch_keysettings(const char *path,
                          const ubyte *kb, int kb_len,
                          const ubyte *joy, int joy_len,
                          const ubyte *mouse, int mouse_len,
                          int control_type);
int playsave_android_patch_u32le(const char *path, long offset,
                                 unsigned int value);
int playsave_android_patch_u8_values(const char *path, const long *offsets,
                                     const unsigned char *values, int count);
int playsave_android_patch_weapon_order(const char *path, long offset,
                                        const ubyte *primary, int primary_len, const ubyte *secondary,
                                        int secondary_len);

#ifdef __cplusplus
}
#endif

#endif /* PLAYSAVE_ANDROID_SHARED_H */
