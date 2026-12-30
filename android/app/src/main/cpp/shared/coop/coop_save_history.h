#ifndef COOP_SAVE_HISTORY_H
#define COOP_SAVE_HISTORY_H

#include <limits.h>
#include "coop_save.h"
#include "state_checkpoint.h"

/* Capture these on the game thread before the save borrows the autosave callsign.
 * Attachment paths and text point into this object until copied into the checkpoint job */
enum { COOP_AUTOSAVE_FILE_COUNT = 4 };
typedef struct coop_autosave_history {
	char history_path[PATH_MAX];
	char info_path[PATH_MAX];
	char entry[2048];
	char info[256];
	state_checkpoint_attachment files[COOP_AUTOSAVE_FILE_COUNT];
} coop_autosave_history;

int coop_capture_autosave_history(int slot, coop_autosave_history *out);

int coop_publish_progress(int completed_level, const coop_player_record *records, unsigned playing,
                          const rewind_memory_buffer *inventory);

#endif
