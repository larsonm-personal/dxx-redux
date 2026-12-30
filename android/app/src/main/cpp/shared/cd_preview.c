/*
 * cd_preview.c -- Standalone CD audio preview player for the launcher.
 *
 * Plays BIN/CUE audio tracks using direct file I/O and OpenSL ES,
 * without requiring SDL or PHYSFS.  Reuses the same sector format,
 * PCM decoding, and linear-interpolation resampling approach from
 * rbaudio_bin.c so that bugs in the core audio pipeline surface in
 * both the in-game player and the launcher preview.
 *
 * Thread model:
 *   - Main thread: JNI calls (start/stop/pause/seek/get_state)
 *   - Render thread (pthread): reads BIN, decodes PCM, resamples,
 *     writes to lock-free ring buffer
 *   - OpenSL ES callback thread: reads ring buffer, outputs audio
 */

#include "cd_preview.h"
#include "preview_output.h"
#include "music_playback_levels.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>
#include <unistd.h>
#include <android/log.h>

#include "../extract/cd_read_contract.h"
#include "cd_pcm.h"

#define TAG       "DXX-CdPreview"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

static struct preview_output s_output = {
	.tag = TAG,
	.volume = MUSIC_CD_PREVIEW_VOLUME_SCALE * MUSIC_CD_VOLUME_SCALE,
	.control_mutex = PTHREAD_MUTEX_INITIALIZER,
	.seek_target_ms = -1,
	.queue_mutex = PTHREAD_MUTEX_INITIALIZER,
};

/* ── Playback state ──────────────────────────────────────────────────── */

static FILE *s_track_file;
static pthread_mutex_t s_playback_mutex = PTHREAD_MUTEX_INITIALIZER;

static int s_start_sector = 0; /* first sector of current track */
static int s_read_sector = 0;  /* next sector to read */
static int s_track_end = 0;    /* sector past end */
static int s_output_rate = 48000;

static struct cd_pcm s_pcm;

static int track_sectors(void)
{
	return s_track_file ? s_track_end - s_start_sector : 0;
}

static int refill_pcm(void)
{
	cd_pcm_compact(&s_pcm);
	int previous = s_pcm.frames;
	while (s_read_sector < s_track_end && cd_pcm_has_space(&s_pcm)) {
		unsigned char raw[CUE_SECTOR_SIZE];
		long offset = (long) s_read_sector * CUE_SECTOR_SIZE;
		if (fseek(s_track_file, offset, SEEK_SET) != 0 ||
		    fread(raw, sizeof(raw), 1, s_track_file) != 1)
			break;
		cd_pcm_append(&s_pcm, raw);
		++s_read_sector;
	}
	return s_pcm.frames - previous;
}

static int render_cd_frames(short *out, int max_frames, int *source_finished)
{
	int written = 0;
	while (written < max_frames) {
		if (cd_pcm_needs_input(&s_pcm)) {
			if (refill_pcm() > 0) continue;
			if (s_pcm.position >= s_pcm.frames) {
				*source_finished = 1;
				break;
			}
		}
		cd_pcm_emit(&s_pcm, out + 2 * written, s_output_rate);
		++written;
	}
	return written;
}

static void *render_thread_func(void *data)
{
	enum { CHUNK = 2048 };
	short buf[CHUNK * 2];
	(void) data;

	LOGI("Preview render thread started");

	while (preview_output_state(&s_output) != PREVIEW_STOPPED) {
		int sleep_usec = 0;
		pthread_mutex_lock(&s_playback_mutex);
		if (preview_output_state(&s_output) != PREVIEW_PLAYING || preview_output_draining(&s_output)) {
			sleep_usec = 20000;
		} else if (PCM_RING_SAMPLES - pcm_ring_available(&s_output.ring) < CHUNK * 2u) {
			sleep_usec = 5000;
		} else {
			int source_finished = 0;
			int got = render_cd_frames(buf, CHUNK, &source_finished);
			preview_output_publish(&s_output, buf, got, source_finished);
		}
		pthread_mutex_unlock(&s_playback_mutex);
		if (sleep_usec) usleep((useconds_t) sleep_usec);
	}

	LOGI("Preview render thread exiting");
	return NULL;
}

/* ── Public API ──────────────────────────────────────────────────────── */

static void cd_preview_stop_internal(void)
{
	preview_output_stop(&s_output);
	if (s_track_file) {
		fclose(s_track_file);
		s_track_file = NULL;
	}
}

static FILE *open_bin_fd(int fd)
{
	int copy = dup(fd);
	if (copy < 0) return NULL;
	FILE *file = fdopen(copy, "rb");
	if (!file) close(copy);
	return file;
}

/* Read the sheet once with all BIN sizes. Only the selected track's file
 * needs to outlive this call */
static int start_bins(const char *const *paths, const int *fds, int count, const char *cue_path,
                      int audio_track_1based, int sample_rate)
{
	FILE *files[CUE_MAX_FILES] = { 0 };
	long long sizes[CUE_MAX_FILES];
	cue_disc_t disc;
	char *cue_text = NULL;
	int result = 0;
	int audio_index = 0;

	pthread_mutex_lock(&s_output.control_mutex);
	cd_preview_stop_internal();
	if ((!paths && !fds) || count < 1 || count > CUE_MAX_FILES || !cue_path ||
	    audio_track_1based < 1 || sample_rate <= 0) {
		LOGE("Invalid args: bins=%d cue=%s track=%d rate=%d",
		     count, cue_path ? cue_path : "NULL", audio_track_1based, sample_rate);
		goto done;
	}
	if (!cd_read_file_exact(cue_path, CD_CUE_MAX_BYTES, &cue_text, NULL)) {
		LOGE("Cannot open CUE: %s", cue_path);
		goto done;
	}
	for (int i = 0; i < count; ++i) {
		if (paths)
			files[i] = paths[i] ? fopen(paths[i], "rb") : NULL;
		else
			files[i] = open_bin_fd(fds[i]);
		if (!files[i] || fseek(files[i], 0, SEEK_END) != 0) {
			LOGE("Cannot open or seek BIN file %d", i);
			goto done;
		}
		sizes[i] = ftell(files[i]);
		if (fseek(files[i], 0, SEEK_SET) != 0) goto done;
	}
	if (cue_parse(cue_text, sizes, count, &disc) <= 0 || disc.num_files > count) {
		LOGE("Failed to compute track lengths from CUE");
		goto done;
	}

	/* Find the Nth audio track, skipping data tracks */
	for (int i = 0; i < disc.num_tracks; ++i) {
		const cue_track_info_t *track = &disc.tracks[i];
		if (track->type != CUE_TRACK_AUDIO) continue;
		if (++audio_index != audio_track_1based) continue;

		s_track_file = files[track->file_index];
		s_start_sector = s_read_sector = track->start_sector;
		s_track_end = s_start_sector + track->num_sectors;
		s_output_rate = sample_rate;
		cd_pcm_reset(&s_pcm);
		LOGI("Starting track %d (audio #%d): file=%d sectors %d-%d (%d), rate=%d",
		     i + 1, audio_index, track->file_index, s_start_sector, s_track_end - 1,
		     track->num_sectors, sample_rate);
		result = preview_output_start(&s_output, sample_rate, render_thread_func);
		if (result)
			files[track->file_index] = NULL;
		else
			s_track_file = NULL;
		goto done;
	}
	LOGE("Audio track %d not found (%d total CUE tracks)", audio_track_1based, disc.num_tracks);

done:
	free(cue_text);
	for (int i = 0; i < CUE_MAX_FILES; ++i)
		if (files[i]) fclose(files[i]);
	pthread_mutex_unlock(&s_output.control_mutex);
	return result;
}

int cd_preview_start(const char *bin_path, const char *cue_path,
                     int audio_track_1based, int sample_rate)
{
	return start_bins(&bin_path, NULL, 1, cue_path, audio_track_1based, sample_rate);
}

int cd_preview_start_multi(const char *const *bin_paths, int num_bins,
                           const char *cue_path, int audio_track_1based, int sample_rate)
{
	return start_bins(bin_paths, NULL, num_bins, cue_path, audio_track_1based, sample_rate);
}

int cd_preview_start_fd(int fd, const char *cue_path,
                        int audio_track_1based, int sample_rate)
{
	return start_bins(NULL, &fd, 1, cue_path, audio_track_1based, sample_rate);
}

int cd_preview_start_multi_fd(const int *fds, int num_fds,
                              const char *cue_path, int audio_track_1based, int sample_rate)
{
	return start_bins(NULL, fds, num_fds, cue_path, audio_track_1based, sample_rate);
}

void cd_preview_stop(void)
{
	pthread_mutex_lock(&s_output.control_mutex);
	cd_preview_stop_internal();
	pthread_mutex_unlock(&s_output.control_mutex);
}

void cd_preview_pause(void)
{
	pthread_mutex_lock(&s_output.control_mutex);
	preview_output_set_paused(&s_output, 1);
	pthread_mutex_unlock(&s_output.control_mutex);
}

void cd_preview_resume(void)
{
	pthread_mutex_lock(&s_output.control_mutex);
	preview_output_set_paused(&s_output, 0);
	pthread_mutex_unlock(&s_output.control_mutex);
}

int cd_preview_seek(float fraction)
{
	int target;
	int result = 0;

	pthread_mutex_lock(&s_output.control_mutex);
	pthread_mutex_lock(&s_playback_mutex);
	if (preview_output_state(&s_output) == PREVIEW_STOPPED || isnan(fraction)) goto done;
	if (fraction < 0.0f) fraction = 0.0f;
	if (fraction > 1.0f) fraction = 1.0f;

	target = s_start_sector + (int) ((double) fraction * track_sectors());
	if (target >= s_track_end) target = s_track_end - 1;
	if (target < s_start_sector) target = s_start_sector;

	s_read_sector = target;
	cd_pcm_reset(&s_pcm);
	/* Reset the queue while the decoder cannot publish an old block */
	long long input_frames = (long long) (target - s_start_sector) * CD_FRAMES_PER_SECTOR;
	result = preview_output_seek(&s_output, input_frames * s_output_rate / CD_SAMPLE_RATE);

done:
	pthread_mutex_unlock(&s_playback_mutex);
	pthread_mutex_unlock(&s_output.control_mutex);
	return result;
}

int cd_preview_get_state(int *out_position_ms, int *out_duration_ms)
{
	int state;
	pthread_mutex_lock(&s_output.control_mutex);
	/* Duration from sector count */
	int duration_ms = (int) ((long long) track_sectors() * CD_FRAMES_PER_SECTOR * 1000 /
	                         CD_SAMPLE_RATE);

	state = preview_output_state(&s_output);
	if (out_position_ms)
		*out_position_ms = preview_output_position_ms(&s_output, s_output_rate, duration_ms);
	if (out_duration_ms) *out_duration_ms = duration_ms;
	pthread_mutex_unlock(&s_output.control_mutex);
	return state;
}
