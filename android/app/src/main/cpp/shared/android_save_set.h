#ifndef ANDROID_SAVE_SET_H
#define ANDROID_SAVE_SET_H

#include <stddef.h>

#define ANDROID_SAVE_SET_ROOT_PLAYERS   "Players/save_sets"
#define ANDROID_SAVE_SET_ROOT_LOCAL     "save_sets"
#define ANDROID_SAVE_SET_COOP_CALLSIGN  "coopsave"
#define ANDROID_SAVE_SET_SECRET_SUFFIX  "secret.sgc"
#define ANDROID_SAVE_SET_COOP_PROGRESS  "coop_progress.json"
#define ANDROID_SAVE_SET_COOP_INVENTORY "coop_progress_inventory.bin"

/* The original D1 campaign has an empty filename, but its directory and pointers need a name */
#define ANDROID_SAVE_SET_DEFAULT_MISSION "default"

static inline const char *android_save_set_mission_id(const char *mission)
{
	return mission && mission[0] ? mission : ANDROID_SAVE_SET_DEFAULT_MISSION;
}

void android_save_set_sanitize_component(char *dst, size_t dst_size,
                                         const char *src,
                                         const char *fallback);
/* Returns the slot number for .sg0-.sg9 or .mg0-.mg9, otherwise -1 */
int android_save_set_parse_slot(const char *path, int *coop);
int android_save_set_build_slot_path(char *dst, size_t dst_size,
                                     int use_players_dir,
                                     const char *scope,
                                     const char *pilot,
                                     const char *mission,
                                     int slotnum,
                                     int coop);
int android_save_set_build_secret_path(char *dst, size_t dst_size,
                                       int use_players_dir,
                                       const char *pilot,
                                       const char *mission,
                                       int slotnum);
int android_save_set_build_sidecar_path(char *dst, size_t dst_size,
                                        int use_players_dir,
                                        const char *scope,
                                        const char *pilot,
                                        const char *mission,
                                        const char *filename);

#endif
