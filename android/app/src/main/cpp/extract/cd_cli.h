#ifndef DXX_CD_CLI_H
#define DXX_CD_CLI_H

#include <stdint.h>
#include "cue_image.h"

typedef int (*cd_audio_sink)(void *context, const int16_t *samples, size_t frames);

int cd_cli_load(const char *path, cue_disc_t *disc);

/* Return the open descriptor for further extraction, or -1 after reporting an error */
int cd_cli_read_track(const char *path, const cue_disc_t *disc, int index, char sha_hex[41],
                      cd_audio_sink feed, void *context);

#endif
