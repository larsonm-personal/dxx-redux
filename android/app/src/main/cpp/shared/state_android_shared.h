#ifndef STATE_ANDROID_SHARED_H
#define STATE_ANDROID_SHARED_H

#include <stddef.h>

#include "android_save_meta.h"
#include "coop_save.h"
#include "rewind_file.h"

/* Shared Android state helpers. Implementation lives in state_android_shared.c. */

extern int g_android_save_blank_thumbnail;

void state_android_cache_launcher_thumbnail(void);

rewind_file *state_android_open_read_buffered(const char *filename);
rewind_file *state_android_open_write_buffered(const char *filename);
int state_android_close_file(rewind_file *file);
int state_android_read_android_metadata_trailer(rewind_file *file,
                                                android_save_meta_disk *meta);
int state_android_load_saved_mission(rewind_file *file, char *legacy_name);
int state_android_read_coop_metadata_trailer(rewind_file *file,
                                             coop_save_metadata *meta);
int state_android_preflight_coop_restore(rewind_file *file, const char *filename);
int state_android_build_save_filename(char *filename, size_t filename_size,
                                      int slotnum, int coop, int for_save);
int state_android_build_coop_autosave_filename(char *filename,
                                               size_t filename_size,
                                               int slotnum);
int state_android_build_secret_filename(char *filename, size_t filename_size,
                                        int slotnum);
int state_android_build_coop_sidecar_filename(char *filename,
                                              size_t filename_size,
                                              const char *sidecar_name);
int state_android_save_filename_is_coop(const char *filename);
void state_android_ensure_parent_dirs_for_path(const char *filename);
int state_android_capture_last_save_set(char *filename, size_t filename_size,
                                        char *text, size_t text_size);
int state_android_write_save_metadata(rewind_file *fp, const char *desc,
                                      const char *mission_filename);
void state_android_restore_music_source_from_meta(const android_save_meta_disk *meta);
void state_android_restore_matcen_mode_from_meta(const android_save_meta_disk *meta);
void state_android_restore_player_flight_state(void);
void state_android_prepare_modal_error_background(const char *reason);
/* Publish a closed staged file and restore the previous file on rename failure. */
int state_android_publish_single_file(const char *temporary, const char *filename);
int state_android_save_to_path(const char *filename, const char *desc,
                               int save_kind, int blank_thumbnail);
int state_save_to_memory(rewind_memory_buffer *buffer, const char *desc,
                         int save_kind, int blank_thumbnail);
int state_restore_from_memory(const rewind_memory_buffer *buffer);
int state_restore_coop_from_memory(const rewind_memory_buffer *buffer);
int state_android_coop_callsign_remap_allowed(void);
int state_android_save_to_slot(int slotnum, const char *desc, int save_kind);
/* Returns 1 when restored, 0 on restore failure, and -1 when the slot is absent. */
int state_android_restore_slot(int slotnum);
/* Returns 1 when committed, 0 when safely skipped, and -1 on failure. */
int state_android_save_lifecycle_checkpoint(int slotnum, const char *desc,
                                            int save_kind);
void state_android_maybe_periodic_autosave(void);
void state_android_secret_companion_changed(void);
int state_android_clear_new_game_secret_state(void);
int state_android_recover_save_path(const char *filename);
#if defined(__ANDROID__) && defined(INTROSPECT_ON)
/* Diagnostic trigger: use the real scheduler without advancing the world clock */
int state_android_periodic_autosave_test_due(void);
#endif

#endif
