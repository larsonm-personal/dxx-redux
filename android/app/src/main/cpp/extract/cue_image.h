#ifndef DXX_CUE_IMAGE_H
#define DXX_CUE_IMAGE_H

#include <stddef.h>
#include "cue_parser.h"

enum cue_image_status {
	CUE_IMAGE_OK,
	CUE_IMAGE_ERROR,
	CUE_IMAGE_INVALID_SPAN
};

/* Resolve a companion filename relative to a CUE or ISO, without truncating it */
int cue_sibling_path(char *out, size_t capacity, const char *source, const char *name);

/* The declared tracks remain available on CUE_IMAGE_INVALID_SPAN for diagnostics */
enum cue_image_status cue_image_load(const char *path, cue_disc_t *disc);

/* Open at the first sector. On success the caller owns *fd, on failure return an error label */
const char *cue_image_open_track(const char *path, const cue_disc_t *disc,
                                 const cue_track_info_t *track, int *fd);
void cue_image_close_track(int fd);

#endif
