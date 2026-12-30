#ifndef DXX_TEST_CD_FIXTURE_H
#define DXX_TEST_CD_FIXTURE_H

#include <stdio.h>
#include <sys/stat.h>
#include "cue_image.h"

/* The dependency-light build has no external media directory */
#ifndef DXX_TEST_CD_IMAGES
#define DXX_TEST_CD_IMAGES "CD images"
#endif
#define MACPLAY_DIR      DXX_TEST_CD_IMAGES "/Descent - Mac macplay"
#define PRIMARY_CUE_PATH MACPLAY_DIR "/Descent - Mac macplay.cue"

static int tests_run;
static int tests_passed;
static int tests_skipped;

#define TEST(name)                \
	do {                          \
		tests_run++;              \
		printf("  %-50s ", name); \
		fflush(stdout);           \
	} while (0)

#define PASS()            \
	do {                  \
		tests_passed++;   \
		printf("PASS\n"); \
	} while (0)

#define SKIP(msg)                  \
	do {                           \
		tests_skipped++;           \
		printf("SKIP: %s\n", msg); \
	} while (0)

#define FAIL(msg)                  \
	do {                           \
		printf("FAIL: %s\n", msg); \
	} while (0)

static long long file_size(const char *path)
{
#ifdef _WIN32
	struct __stat64 st;
	if (_stat64(path, &st) != 0) return -1;
#else
	struct stat st;
	if (stat(path, &st) != 0) return -1;
#endif
	return st.st_size;
}

static int file_exists(const char *path)
{
	return file_size(path) >= 0;
}

typedef struct {
	int fd;
	int track_start_sector;
	int track_num_sectors;
} cue_data_track_t;

static int open_cue_data_track(const char *path, cue_data_track_t *out)
{
	cue_disc_t disc;
	out->fd = -1;
	if (!file_exists(path)) return -2;
	if (cue_image_load(path, &disc) != CUE_IMAGE_OK) return -1;
	for (int i = 0; i < disc.num_tracks; ++i) {
		const cue_track_info_t *track = &disc.tracks[i];
		if (track->type != CUE_TRACK_DATA) continue;
		if (cue_image_open_track(path, &disc, track, &out->fd)) return -1;
		out->track_start_sector = track->start_sector;
		out->track_num_sectors = track->num_sectors;
		return 0;
	}
	return -1;
}

static void close_cue_data_track(cue_data_track_t *track)
{
	if (track->fd >= 0) {
		cue_image_close_track(track->fd);
		track->fd = -1;
	}
}

#endif
