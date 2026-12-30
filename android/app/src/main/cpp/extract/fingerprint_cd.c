/*
 * fingerprint_cd.c -- Standalone tool to fingerprint audio tracks from BIN/CUE
 *                     CD images using Chromaprint.
 *
 * Usage: fingerprint_cd <cue_file>
 *
 * Parses the CUE sheet, reads raw CD-DA audio sectors from BIN file(s),
 * and outputs per-track JSON lines to stdout with SHA-1 hash, Chromaprint
 * base64 fingerprint, and duration in milliseconds.
 *
 * Data tracks get SHA-1 only (no fingerprint).  Audio tracks get all three.
 *
 * Build (via CMake from repo root):
 *   cmake -S android/app/src/main/cpp/extract -B android/tests/build
 *   cmake --build android/tests/build --config Release --target fingerprint_cd
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cd_cli.h"
#include "fingerprint_gen.h"
#include "json_writer.h"

static int feed_audio(void *context, const int16_t *samples, size_t frames)
{
	return fingerprint_stream_feed(context, samples, frames);
}

/* Escape a string for JSON output (handles quotes and backslashes) */
static void json_escape(FILE *output, const char *src)
{
	json_write_string(output, src);
}

/* ── Main ────────────────────────────────────────────────────────────── */

int main(int argc, char *argv[])
{
	cue_disc_t disc;
	int errors = 0;

	if (argc < 2) {
		fprintf(stderr, "Usage: fingerprint_cd <cue_file>\n");
		return 1;
	}

	if (!cd_cli_load(argv[1], &disc))
		return 1;
	for (int i = 0; i < disc.num_tracks; ++i) {
		const cue_track_info_t *t = &disc.tracks[i];
		char sha_hex[41];
		fingerprint_stream_t *audio_stream =
		    t->type == CUE_TRACK_AUDIO ? fingerprint_stream_new(44100, 2) : NULL;
		int bin_fd = cd_cli_read_track(argv[1], &disc, i, sha_hex, feed_audio, audio_stream);
		if (bin_fd < 0) {
			fingerprint_stream_free(audio_stream);
			errors++;
			continue;
		}
		cue_image_close_track(bin_fd);

		if (t->type == CUE_TRACK_AUDIO) {
			if (!audio_stream) {
				fprintf(stderr, "ERROR: Could not initialize fingerprint for track %d\n",
				        t->track_num);
				printf("{\"track\": %d, \"type\": \"audio\", \"sha1\": \"%s\", "
				       "\"error\": \"fingerprint initialization failed\"}\n",
				       t->track_num, sha_hex);
				errors++;
				continue;
			}
			fingerprint_result_t fp = { 0 };
			int rc = fingerprint_stream_finish(audio_stream, &fp);
			fingerprint_stream_free(audio_stream);

			if (rc == 0 && fp.encoded) {
				printf("{\"track\": %d, \"type\": \"audio\", \"sha1\": \"%s\", "
				       "\"chromaprint\": ",
				       t->track_num, sha_hex);
				json_escape(stdout, fp.encoded);
				printf(", \"duration_ms\": %d", fp.duration_ms);
				if (t->title[0]) {
					printf(", \"title\": ");
					json_escape(stdout, t->title);
				}
				printf("}\n");

				fprintf(stderr, "  Track %d: audio  sha1=%s  fp_len=%d  duration=%dms\n",
				        t->track_num, sha_hex, fp.fp_len, fp.duration_ms);
			} else {
				printf("{\"track\": %d, \"type\": \"audio\", \"sha1\": \"%s\", "
				       "\"error\": \"fingerprint failed\"}\n",
				       t->track_num, sha_hex);
				fprintf(stderr, "  Track %d: fingerprint FAILED\n", t->track_num);
				errors++;
			}
			fingerprint_free(&fp);
		} else {
			/* Data track -- SHA-1 only */
			printf("{\"track\": %d, \"type\": \"data\", \"sha1\": \"%s\"}\n",
			       t->track_num, sha_hex);
			fprintf(stderr, "  Track %d: data   sha1=%s\n", t->track_num, sha_hex);
		}
	}

	fprintf(stderr, "\nDone: %d tracks processed, %d errors\n",
	        disc.num_tracks, errors);
	return errors > 0 ? 1 : 0;
}
