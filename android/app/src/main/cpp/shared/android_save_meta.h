#ifndef ANDROID_SAVE_META_H
#define ANDROID_SAVE_META_H

#include <stddef.h>
#include <stdint.h>
#include <physfs.h>

#include "matcen_mode.h"

#define ANDROID_SAVE_META_TAG     0x44584153u /* "DXAS" */
#define ANDROID_SAVE_META_VERSION 7

/* Values 0-3 match MUSIC_TYPE_*; 4 distinguishes mission MIDI from base MIDI. */
#define ANDROID_SAVE_META_MUSIC_MISSION 4

/* Keep in sync with the highest escort_route_target_mode value in D2. */
#define ANDROID_SAVE_META_GUIDEBOT_ROUTE_TARGET_MAX 2

#define ANDROID_SAVE_META_CALLSIGN_LEN     8
#define ANDROID_SAVE_META_DESC_LEN         20
#define ANDROID_SAVE_META_MISSION_LEN      8
#define ANDROID_SAVE_META_LEVEL_NAME_LEN   36
#define ANDROID_SAVE_META_THUMB_W          200
#define ANDROID_SAVE_META_THUMB_H          100
#define ANDROID_SAVE_META_THUMB_RGB6_BYTES (ANDROID_SAVE_META_THUMB_W * ANDROID_SAVE_META_THUMB_H * 3)
#define ANDROID_SAVE_META_PATH_LEN         1024

enum {
	ANDROID_SAVE_META_GAME_D1 = 1,
	ANDROID_SAVE_META_GAME_D2 = 2
};

enum {
	ANDROID_SAVE_META_KIND_MANUAL = 0,
	ANDROID_SAVE_META_KIND_AUTO_MINIMIZE = 1,
	ANDROID_SAVE_META_KIND_AUTO_EXIT = 2,
	ANDROID_SAVE_META_KIND_AUTO_PROGRESS = 3,
	ANDROID_SAVE_META_KIND_AUTO_ABORT = 4,
	ANDROID_SAVE_META_KIND_AUTO_PERIODIC = 5
};

enum {
	ANDROID_SAVE_META_SLOT_QUICK = 3,
	ANDROID_SAVE_META_SLOT_AUTO_PERIODIC_A = 4,
	ANDROID_SAVE_META_SLOT_AUTO_PERIODIC_B = 5,
	ANDROID_SAVE_META_SLOT_AUTO_ABORT = 6,
	ANDROID_SAVE_META_SLOT_AUTO_PROGRESS = 7,
	ANDROID_SAVE_META_SLOT_AUTO_EXIT = 8,
	ANDROID_SAVE_META_SLOT_AUTO_MINIMIZE = 9
};

#define ANDROID_SAVE_DESC_AUTO_MINIMIZE "[auto] save"
#define ANDROID_SAVE_DESC_AUTO_EXIT     "[auto] exit"
#define ANDROID_SAVE_DESC_AUTO_ABORT    "[auto] abort"
#define ANDROID_SAVE_DESC_AUTO_PROGRESS "[auto] best"
#define ANDROID_SAVE_DESC_AUTO_PERIODIC "[auto] 5min"

enum {
	ANDROID_SAVE_META_THUMB_NONE = 0,
	ANDROID_SAVE_META_THUMB_RGB6 = 1
};

typedef struct android_save_meta_write_params {
	uint8_t game_id;
	uint8_t save_kind;
	uint8_t music_type;
	uint64_t wall_clock_unix_seconds;
	const char *callsign;
	const char *description;
	const char *mission_name;
	const char *mission_asset_key;
	int level_num;
	const char *level_name;
	uint32_t level_seconds;
	uint32_t total_seconds;
	uint8_t difficulty_changed;
	uint8_t difficulty_min;
	uint8_t difficulty_max;
	uint8_t guidebot_route_target_mode;
	uint8_t matcen_mode;
	uint8_t matcen_activation_counts[MATCEN_MODE_MAX_CENTERS];
	const uint8_t *thumbnail_rgb6;
	uint16_t thumbnail_width;
	uint16_t thumbnail_height;
} android_save_meta_write_params;

#pragma pack(push, 1)
typedef struct android_save_meta_footer {
	uint32_t tag;
	uint16_t version;
	uint16_t trailer_bytes;
} android_save_meta_footer;

typedef struct android_save_meta_disk {
	uint8_t game_id;
	uint8_t save_kind;
	uint8_t thumbnail_format;
	uint8_t matcen_mode;
	uint16_t thumbnail_width;
	uint16_t thumbnail_height;
	uint64_t wall_clock_unix_seconds;
	char callsign[ANDROID_SAVE_META_CALLSIGN_LEN + 1];
	char description[ANDROID_SAVE_META_DESC_LEN + 1];
	char mission_name[ANDROID_SAVE_META_MISSION_LEN + 1];
	/* Stable owner/descriptor/game digest; independent of package revision */
	char mission_asset_key[65];
	int32_t level_num;
	char level_name[ANDROID_SAVE_META_LEVEL_NAME_LEN];
	uint32_t level_seconds;
	uint32_t total_seconds;
	uint8_t difficulty_changed;
	uint8_t difficulty_min;
	uint8_t difficulty_max;
	uint8_t guidebot_route_target_mode;
	uint8_t music_type;
	uint8_t matcen_activation_counts[MATCEN_MODE_MAX_CENTERS];
	uint8_t thumbnail_rgb6[ANDROID_SAVE_META_THUMB_RGB6_BYTES];
	android_save_meta_footer footer;
} android_save_meta_disk;
#pragma pack(pop)

typedef struct android_save_meta_candidate {
	char path[ANDROID_SAVE_META_PATH_LEN];
	android_save_meta_disk meta;
} android_save_meta_candidate;

void android_save_meta_format_description(char *out, size_t out_size,
                                          const char *description,
                                          int save_kind, int level_num);
int android_save_meta_build(android_save_meta_disk *out,
                            const android_save_meta_write_params *params);
int android_save_meta_is_valid(const android_save_meta_disk *meta);
/* Returns NULL on success or a static diagnostic for the Save Explorer */
const char *android_save_meta_read_path_error(const char *path, android_save_meta_disk *out);
int android_save_meta_kind_priority(uint8_t save_kind);
int android_save_meta_is_newer(const char *path, const android_save_meta_disk *meta,
                               const char *best_path, const android_save_meta_disk *best);
int android_save_meta_read_path(const char *path, android_save_meta_disk *out);
int android_save_meta_write_physfs(PHYSFS_file *fp,
                                   const android_save_meta_write_params *params);
int android_save_meta_read_physfs(PHYSFS_file *fp, PHYSFS_sint64 file_len,
                                  android_save_meta_disk *out);
int android_save_meta_select_newest(const char *const *paths, int path_count,
                                    android_save_meta_candidate *out);
void android_save_meta_clear_cached_thumbnail(void);
void android_save_meta_set_cached_thumbnail_rgb6(const uint8_t *rgb6,
                                                 uint16_t width,
                                                 uint16_t height);
void android_save_meta_apply_cached_thumbnail(android_save_meta_write_params *params);

#endif
