/* Shared track reading and line-delimited diagnostics for the desktop CD tools */
#include "cd_cli.h"
#include "sha1.h"

#include <stdio.h>
#ifdef _WIN32
#include <io.h>
#define read_sector _read
#else
#include <unistd.h>
#define read_sector read
#endif

static void track_error(const cue_track_info_t *track, const char *reason)
{
	printf("{\"track\": %d, \"type\": \"%s\", \"error\": \"%s\"}\n",
	       track->track_num, track->type == CUE_TRACK_AUDIO ? "audio" : "data", reason);
}

int cd_cli_load(const char *path, cue_disc_t *disc)
{
	enum cue_image_status status = cue_image_load(path, disc);
	if (status == CUE_IMAGE_INVALID_SPAN) {
		for (int i = 0; i < disc->num_tracks; ++i)
			track_error(&disc->tracks[i], "invalid or incomplete track span");
	}
	if (status != CUE_IMAGE_OK) return 0;
	fprintf(stderr, "Parsed %d tracks from %d file(s)\n", disc->num_tracks, disc->num_files);
	return 1;
}

int cd_cli_read_track(const char *path, const cue_disc_t *disc, int index, char sha_hex[41],
                      cd_audio_sink feed, void *context)
{
	const cue_track_info_t *track = &disc->tracks[index];
	int fd;
	const char *error = cue_image_open_track(path, disc, track, &fd);
	dxx_sha1_ctx_t hash;
	unsigned char digest[20];
	int16_t sector[CUE_SECTOR_SIZE / sizeof(int16_t)];

	if (error) {
		fprintf(stderr, "ERROR: Track %d: %s\n", track->track_num, error);
		track_error(track, error);
		return -1;
	}

	/* Hash the raw sectors, including any headers, in the same pass as audio decoding */
	dxx_sha1_init(&hash);
	for (int i = 0; i < track->num_sectors; ++i) {
		int n = (int) read_sector(fd, sector, track->sector_size);
		if (n != track->sector_size) {
			fprintf(stderr, "ERROR: Short read on track %d sector %d (got %d)\n", track->track_num, i, n);
			error = feed ? "incomplete track read" : "short read";
			break;
		}
		dxx_sha1_update(&hash, (const uint8_t *) sector, (size_t) n);
		if (feed && context && track->type == CUE_TRACK_AUDIO &&
		    feed(context, sector, (size_t) n / (2 * sizeof(int16_t))) != 0) {
			error = "incomplete track read";
			break;
		}
	}
	if (error) {
		track_error(track, error);
		cue_image_close_track(fd);
		return -1;
	}
	dxx_sha1_final(&hash, digest);
	dxx_sha1_hex(digest, sha_hex);
	return fd;
}
