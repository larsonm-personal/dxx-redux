/*
 * midi_preview.c -- Standalone MIDI/HMP preview player for the launcher.
 *
 * Mirrors cd_preview.c architecture: OpenSL ES output, render thread,
 * lock-free ring buffer.  Renders MIDI via FluidSynth or ymfm with
 * TinyMidiLoader (TML) sequencing.
 *
 * HMP -> MIDI conversion reuses shared hmp2mid_mem(), which parses HMP
 * from a memory buffer.
 */

#include "midi_preview.h"
#include "preview_output.h"
#include "hmp_android_shared.h"
#include "hog_midi_catalog.h"
#include "midi_seek_timeline.h"
#include "music_decode_limits.h"
#include "music_playback_levels.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>
#include <sys/system_properties.h>
#include "android_log.h"
#include <android/log.h>
#include <android/asset_manager.h>
#include <math.h>

#include "u_mem.h"

#define TSF_NO_STDIO
#include "tsf.h"
#include "midi_messages.h"
#include "hmp_tsf_state.h"
#include "music_synth_hmp.h"

#define TAG       "DXX-MidiPreview"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

static struct preview_output s_output = {
	.tag = TAG,
	.volume = MUSIC_MIDI_PREVIEW_VOLUME_SCALE,
	.control_mutex = PTHREAD_MUTEX_INITIALIZER,
	.seek_target_ms = -1,
	.queue_mutex = PTHREAD_MUTEX_INITIALIZER,
};

static music_synth *s_tsf = NULL; /* SoundFont synth (persistent)    */
static char *s_soundfont_path;
static int s_reverb = 1, s_chorus = 1;
static int s_equalizer = 0;
static int s_prefer_fm;
static int s_renderer_snapshot;
static tml_message *s_midi = NULL; /* parsed MIDI message list        */
static struct midi_seek_timeline s_timeline;

static int s_duration_ms = 0;
static double s_hmp_end_ms;
static struct hmp_tsf_state s_hmp_saved_state;
static struct hmp_tsf_state s_hmp_initial_state;
static int s_output_rate = 48000;
static float s_gain_db = MUSIC_MIDI_PREVIEW_GAIN_DB;
static int s_max_voices = 128;

/* Android music diagnostics: no synth work or logging on the audio callback */
static unsigned int s_callback_count, s_underrun_count, s_consumed_frames, s_first_audio_ms;
static int s_diagnostics; /* Explicit adb opt-in; no per-chunk clocks or callback scans otherwise */
static double s_start_ms;

static double preview_now_ms(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (double) now.tv_sec * 1000.0 + (double) now.tv_nsec / 1000000.0;
}

// Shared native HOG index selects classic and extended member names

int hog_read_entry(const char *hog_path, const char *entry_name,
                   unsigned char **out_data, int *out_len)
{
	struct hog_midi_catalog catalog;
	size_t index;
	int result = 0;

	if (!hog_path || !entry_name || !out_data || !out_len)
		return 0;
	if (hog_midi_catalog_load(hog_path, &catalog) != HOG_MIDI_CATALOG_OK)
		return 0;
	for (index = 0; index < catalog.count; index++) {
		if (!hog_catalog_strcasecmp(catalog.entries[index].name, entry_name)) {
			result = hog_midi_catalog_read(hog_path, &catalog, index, out_data, out_len);
			break;
		}
	}
	hog_midi_catalog_free(&catalog);
	return result;
}

static int preview_accept_bank(const char *name)
{
	return hog_midi_has_extension(name, ".bnk") || hog_midi_has_extension(name, ".sng") ||
	       hog_midi_has_extension(name, ".hmq");
}
static unsigned char *preview_read_bank(void *context, const char *name, size_t *size)
{
	struct hog_midi_catalog catalog;
	unsigned char *data = NULL;
	int length = 0;
	const char *path = (const char *) context;
	if (hog_catalog_load_filtered(path, &catalog, preview_accept_bank) != HOG_MIDI_CATALOG_OK) return NULL;
	for (size_t i = 0; i < catalog.count; ++i) {
		size_t limit = hog_midi_has_extension(name, ".hmq") ? MUSIC_MIDI_ENCODED_MAX_BYTES : 65536;
		if (!hog_catalog_strcasecmp(catalog.entries[i].name, name) && catalog.entries[i].size <= limit) {
			hog_midi_catalog_read(path, &catalog, i, &data, &length);
			break;
		}
	}
	hog_midi_catalog_free(&catalog);
	*size = length;
	return data;
}

/* ── Render function ─────────────────────────────────────────────────── */

static unsigned int midi_event_time_ms(const void *event)
{
	return ((const tml_message *) event)->time;
}

static const void *midi_event_next(const void *event)
{
	return ((const tml_message *) event)->next;
}

static void dispatch_midi_event(void *context, const void *event)
{
	music_synth *synth = (music_synth *) context;
	const tml_message *m = (const tml_message *) event;

	switch (m->type) {
		case TML_NOTE_ON:
			music_synth_channel_note_on(synth, m->channel, m->key, m->velocity / 127.0f);
			break;
		case TML_NOTE_OFF:
			music_synth_channel_note_off(synth, m->channel, m->key);
			break;
		case TML_PROGRAM_CHANGE:
			music_synth_channel_set_presetnumber(synth, m->channel, m->program, (m->channel == 9));
			break;
		case TML_CONTROL_CHANGE:
			if (s_hmp_end_ms > 0)
				music_synth_hmp_control(synth, m->channel, m->control, m->control_value);
			else
				music_synth_channel_midi_control(synth, m->channel, m->control, m->control_value);
			break;
		case TML_PITCH_BEND:
			music_synth_channel_set_pitchwheel(synth, m->channel, m->pitch_bend);
			break;
		default:
			break;
	}
}

static void render_tsf_frames(void *context, short *output, int frames)
{
	music_synth_render_short((music_synth *) context, output, frames, 0);
}

static void reset_midi_timeline(void)
{
	static const struct midi_seek_timeline_ops ops = {
		midi_event_time_ms,
		midi_event_next,
		dispatch_midi_event,
		render_tsf_frames
	};
	midi_seek_timeline_init(&s_timeline, s_midi, s_output_rate, 2, s_tsf, &ops);
	if (s_hmp_end_ms > 0)
		midi_seek_timeline_set_range(&s_timeline, NULL, 0, s_hmp_end_ms);
}

static int render_midi_frames(short *out, int frames)
{
	int rendered = midi_seek_timeline_render(&s_timeline, out, frames);
	/* A short render ends the source, even if an HMP range ends before
	 * the next event. The callback owns completion of queued audio */
	preview_output_publish(&s_output, out, rendered, rendered < frames);
	return rendered;
}

struct approximate_seek_channel {
	unsigned char key_down[128];
	unsigned char sounding[128];
	unsigned char velocity[128];
	unsigned char sustain;
};

static void approximate_note_off(struct approximate_seek_channel *channel, int key)
{
	channel->key_down[key] = 0;
	if (!channel->sustain)
		channel->sounding[key] = 0;
}

static void approximate_control_change(struct approximate_seek_channel *channel,
                                       int control, int value)
{
	int key;

	if (control == 64) {
		channel->sustain = value >= 64;
		if (!channel->sustain)
			for (key = 0; key < 128; key++)
				if (!channel->key_down[key])
					channel->sounding[key] = 0;
	} else if (control == 120) {
		memset(channel->key_down, 0, sizeof(channel->key_down));
		memset(channel->sounding, 0, sizeof(channel->sounding));
	} else if (control == 121) {
		channel->sustain = 0;
		for (key = 0; key < 128; key++)
			if (!channel->key_down[key])
				channel->sounding[key] = 0;
	} else if (control == 123) {
		memset(channel->key_down, 0, sizeof(channel->key_down));
		if (!channel->sustain)
			memset(channel->sounding, 0, sizeof(channel->sounding));
	}
}

/*
 * Rebuild logical MIDI state without rendering the intervening PCM. Notes
 * sounding across the target restart their envelopes, which is acceptable for
 * a launcher preview and keeps seek work proportional to MIDI events instead
 * of elapsed audio frames.
 */
static void approximate_seek(int target_ms)
{
	struct approximate_seek_channel channels[16] = { 0 };
	tml_message *message = s_midi;
	int channel;
	int events = 0;
	int key;
	int notes = 0;

	music_synth_set_output(s_tsf, TSF_STEREO_INTERLEAVED, s_output_rate, s_gain_db);
	music_synth_reset(s_tsf);
	if (s_hmp_end_ms > 0)
		music_synth_hmp_begin(s_tsf, &s_hmp_initial_state);
	music_synth_set_max_voices(s_tsf, s_max_voices);
	while (message && message->time <= (unsigned int) target_ms) {
		channel = (unsigned char) message->channel;
		if (channel < 16) {
			struct approximate_seek_channel *seek_channel = &channels[channel];
			key = (unsigned char) message->key;
			switch (message->type) {
				case TML_NOTE_ON:
					if ((unsigned char) message->velocity) {
						seek_channel->key_down[key] = 1;
						seek_channel->sounding[key] = 1;
						seek_channel->velocity[key] = (unsigned char) message->velocity;
					} else {
						approximate_note_off(seek_channel, key);
					}
					break;
				case TML_NOTE_OFF:
					approximate_note_off(seek_channel, key);
					break;
				case TML_PROGRAM_CHANGE:
					music_synth_channel_set_presetnumber(s_tsf, channel,
					                                     (unsigned char) message->program,
					                                     channel == 9);
					break;
				case TML_CONTROL_CHANGE: {
					int control = (unsigned char) message->control;
					int value = (unsigned char) message->control_value;
					approximate_control_change(seek_channel, control, value);
					if (s_hmp_end_ms > 0)
						music_synth_hmp_control(s_tsf, channel, control, value);
					else
						music_synth_channel_midi_control(s_tsf, channel, control, value);
					break;
				}
				case TML_PITCH_BEND:
					music_synth_channel_set_pitchwheel(s_tsf, channel, message->pitch_bend);
					break;
				default:
					break;
			}
		}
		message = message->next;
		events++;
	}
	for (channel = 0; channel < 16; channel++)
		for (key = 0; key < 128; key++)
			if (channels[channel].sounding[key]) {
				music_synth_channel_note_on(s_tsf, channel, key,
				                            channels[channel].velocity[key] / 127.0f);
				notes++;
			}

	reset_midi_timeline();
	s_timeline.event = message;
	s_timeline.frame = midi_seek_timeline_frame_for_ms(target_ms, s_output_rate);
	if (!preview_output_seek(&s_output, (long long) s_timeline.frame)) return;
	LOGI("Approximate seek complete: target=%dms events=%d notes=%d",
	     target_ms, events, notes);
}

/* ── Render thread ───────────────────────────────────────────────────── */

static void *render_thread_func(void *data)
{
	enum { CHUNK = 2048 };
	short buf[CHUNK * 2];
	double report_at = preview_now_ms(), render_ms = 0, max_render_ms = 0;
	unsigned int rendered_frames = 0;
	(void) data;

	LOGI("MIDI preview render thread started");

	while (preview_output_state(&s_output) != PREVIEW_STOPPED) {
		int sleep_usec = 0;
		int target_ms = __atomic_load_n(&s_output.seek_target_ms, __ATOMIC_ACQUIRE);
		if (target_ms >= 0) {
			approximate_seek(target_ms);
			/* Keep the requested position visible until the new queue is ready.
			 * A newer seek during reconstruction takes precedence. */
			__atomic_compare_exchange_n(&s_output.seek_target_ms, &target_ms, -1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
		}
		if (preview_output_state(&s_output) != PREVIEW_PLAYING || preview_output_draining(&s_output)) {
			sleep_usec = 20000;
		} else {
			unsigned int space = PCM_RING_SAMPLES - pcm_ring_available(&s_output.ring);
			if (space < CHUNK * 2u) {
				sleep_usec = 5000;
			} else {
				double started = s_diagnostics ? preview_now_ms() : 0;
				int got = render_midi_frames(buf, CHUNK);
				double elapsed = s_diagnostics ? preview_now_ms() - started : 0;
				render_ms += elapsed;
				if (elapsed > max_render_ms) max_render_ms = elapsed;
				rendered_frames += (unsigned int) got;
			}
		}
		if (s_diagnostics && preview_now_ms() - report_at >= 1000) {
			debug_log_force(DLOG_PROFILING, "MIDI preview Progress: renderer=%s position_ms=%d rendered_frames=%u consumed_frames=%u callbacks=%u underruns=%u queued_frames=%u render_ms=%.3f max_render_ms=%.3f voices=%d first_audio_ms=%u",
			                music_synth_is_fm(s_tsf) ? "ymfm" : "fluidsynth", (int) midi_seek_timeline_position_ms(&s_timeline), rendered_frames,
			                __atomic_load_n(&s_consumed_frames, __ATOMIC_RELAXED), __atomic_load_n(&s_callback_count, __ATOMIC_RELAXED),
			                __atomic_load_n(&s_underrun_count, __ATOMIC_RELAXED), pcm_ring_available(&s_output.ring) / 2, render_ms, max_render_ms,
			                music_synth_active_voice_count(s_tsf), __atomic_load_n(&s_first_audio_ms, __ATOMIC_RELAXED));
			report_at = preview_now_ms();
			render_ms = max_render_ms = 0;
		}
		if (sleep_usec) usleep((useconds_t) sleep_usec);
	}

	LOGI("MIDI preview render thread exiting");
	return NULL;
}

static void report_midi_samples(const short *buf, int received)
{
	__atomic_add_fetch(&s_callback_count, 1u, __ATOMIC_RELAXED);
	__atomic_add_fetch(&s_consumed_frames, (unsigned int) received / 2, __ATOMIC_RELAXED);
	if (received < PREVIEW_BUFFER_FRAMES * 2)
		__atomic_add_fetch(&s_underrun_count, 1u, __ATOMIC_RELAXED);
	if (__atomic_load_n(&s_first_audio_ms, __ATOMIC_RELAXED)) return;
	for (int i = 0; i < received; ++i) {
		if (buf[i]) {
			__atomic_store_n(&s_first_audio_ms, 1u + (unsigned int) (preview_now_ms() - s_start_ms), __ATOMIC_RELAXED);
			break;
		}
	}
}

/* ── Public API ──────────────────────────────────────────────────────── */

static void midi_preview_stop_internal(void);

int midi_preview_init(AAssetManager *mgr, const char *soundfont_path, int prefer_fm, int reverb, int chorus, int equalizer)
{
	music_synth *replacement;
	char *path;
	if (!soundfont_path) return 0;
	pthread_mutex_lock(&s_output.control_mutex);
	if (s_tsf && s_soundfont_path && s_prefer_fm == prefer_fm && s_reverb == reverb && s_chorus == chorus && s_equalizer == equalizer && !strcmp(s_soundfont_path, soundfont_path)) {
		pthread_mutex_unlock(&s_output.control_mutex);
		return 1;
	}
	path = strdup(soundfont_path);
	replacement = path ? music_synth_load(mgr, path, prefer_fm) : NULL;
	if (!replacement) {
		free(path);
		pthread_mutex_unlock(&s_output.control_mutex);
		return 0;
	}
	/* Stop/join rendering before replacing its synth or freeing old samples */
	midi_preview_stop_internal();
	if (s_tsf) music_synth_close(s_tsf);
	free(s_soundfont_path);
	s_tsf = replacement;
	music_synth_set_effects(s_tsf, reverb, chorus);
	music_synth_set_eq(s_tsf, equalizer);
	s_equalizer = equalizer;
	s_reverb = reverb;
	s_chorus = chorus;
	memset(&s_hmp_saved_state, 0, sizeof(s_hmp_saved_state));
	memset(&s_hmp_initial_state, 0, sizeof(s_hmp_initial_state));
	s_soundfont_path = path;
	s_prefer_fm = prefer_fm;
	LOGI("SoundFont loaded (%d presets)", music_synth_get_presetcount(s_tsf));
	pthread_mutex_unlock(&s_output.control_mutex);
	return 1;
}

int midi_preview_get_eq(void)
{
	pthread_mutex_lock(&s_output.control_mutex);
	int result = music_synth_get_eq(s_tsf);
	pthread_mutex_unlock(&s_output.control_mutex);
	return result;
}

int midi_preview_start(const unsigned char *data, int len,
                       int is_hmp, int sample_rate, const char *hog_path, const char *song)
{
	unsigned char *midi_data = NULL;
	int midi_len = len;
	struct hmp_playback_info hmp_info;
	char timing[PROP_VALUE_MAX];
	pthread_mutex_lock(&s_output.control_mutex);

	/* Stop any existing preview */
	midi_preview_stop_internal();
	s_diagnostics = __system_property_get("debug.dxx.music_timing", timing) > 0 && !strcmp(timing, "1");
	s_start_ms = preview_now_ms();
	__atomic_store_n(&s_callback_count, 0u, __ATOMIC_RELAXED);
	__atomic_store_n(&s_underrun_count, 0u, __ATOMIC_RELAXED);
	__atomic_store_n(&s_consumed_frames, 0u, __ATOMIC_RELAXED);
	__atomic_store_n(&s_first_audio_ms, 0u, __ATOMIC_RELAXED);

	if (!data || len <= 0 || sample_rate < 8000 || sample_rate > 96000) {
		LOGE("Invalid args");
		pthread_mutex_unlock(&s_output.control_mutex);
		return 0;
	}
	if (!s_tsf) {
		LOGE("Not initialized -- call midi_preview_init first");
		pthread_mutex_unlock(&s_output.control_mutex);
		return 0;
	}

	__atomic_store_n(&s_renderer_snapshot, music_synth_prepare(s_tsf, song, is_hmp && hog_path && *hog_path ? preview_read_bank : NULL, (void *) hog_path), __ATOMIC_RELEASE);

	/* Convert HMP to MIDI if needed */
	s_hmp_end_ms = 0;
	if (is_hmp) {
		if (!music_synth_convert_hmp(s_tsf, data, len, 0, &midi_data, &midi_len, &hmp_info)) {
			LOGE("HMP -> MIDI conversion failed");
			pthread_mutex_unlock(&s_output.control_mutex);
			return 0;
		}
		__atomic_store_n(&s_renderer_snapshot, music_synth_is_fm(s_tsf), __ATOMIC_RELEASE);
		s_hmp_end_ms = hmp_info.end_ms;
		if (hmp_info.no_gm_arrangement)
			LOGI("HMP has no GM notes; retaining approximate all-track playback");
	}

	/* TML owns its event list. Standard MIDI can be parsed directly, and
	 * the converted HMP bytes can be released as soon as parsing returns */
	s_midi = tml_load_memory(is_hmp ? midi_data : data, midi_len);
	if (midi_data) d_free(midi_data);
	if (!s_midi) {
		LOGE("tml_load_memory failed");
		pthread_mutex_unlock(&s_output.control_mutex);
		return 0;
	}
	int duration_ms = is_hmp ? (int) (s_hmp_end_ms + 0.999999) : midi_message_duration_ms(s_midi);
	__atomic_store_n(&s_output_rate, sample_rate, __ATOMIC_RELEASE);
	__atomic_store_n(&s_duration_ms, duration_ms, __ATOMIC_RELEASE);
	s_output.report_samples = s_diagnostics ? report_midi_samples : NULL;

	/* Configure the shared renderer before restoring song state */
	music_synth_set_output(s_tsf, TSF_STEREO_INTERLEAVED, s_output_rate, s_gain_db);
	music_synth_reset(s_tsf);
	if (is_hmp) {
		s_hmp_initial_state = s_hmp_saved_state;
		music_synth_hmp_begin(s_tsf, &s_hmp_initial_state);
	}
	music_synth_set_max_voices(s_tsf, s_max_voices);
	reset_midi_timeline();

	LOGI("Starting MIDI playback (%d bytes, duration=%dms, rate=%d)",
	     midi_len, s_duration_ms, sample_rate);
	if (s_diagnostics)
		debug_log_force(DLOG_PROFILING, "MIDI preview prepared: song=%s prepare_ms=%.3f",
		                song ? song : "MIDI", preview_now_ms() - s_start_ms);

	if (!preview_output_start(&s_output, sample_rate, render_thread_func)) {
		midi_preview_stop_internal();
		pthread_mutex_unlock(&s_output.control_mutex);
		return 0;
	}
	pthread_mutex_unlock(&s_output.control_mutex);
	return 1;
}

static void midi_preview_stop_internal(void)
{
	/* The renderer is the sole owner of the running synth and timeline */
	preview_output_stop(&s_output);
	if (s_midi) {
		if (s_hmp_end_ms > 0 && s_tsf)
			music_synth_hmp_capture(s_tsf, &s_hmp_saved_state);
		tml_free(s_midi);
		s_midi = NULL;
		s_timeline.event = NULL;
	}
	__atomic_store_n(&s_duration_ms, 0, __ATOMIC_RELEASE);
	s_hmp_end_ms = 0;
}

void midi_preview_stop(void)
{
	pthread_mutex_lock(&s_output.control_mutex);
	midi_preview_stop_internal();
	pthread_mutex_unlock(&s_output.control_mutex);
}

void midi_preview_pause(void)
{
	pthread_mutex_lock(&s_output.control_mutex);
	preview_output_set_paused(&s_output, 1);
	pthread_mutex_unlock(&s_output.control_mutex);
}

void midi_preview_resume(void)
{
	pthread_mutex_lock(&s_output.control_mutex);
	preview_output_set_paused(&s_output, 0);
	pthread_mutex_unlock(&s_output.control_mutex);
}

int midi_preview_seek(float fraction)
{
	int target_ms;
	pthread_mutex_lock(&s_output.control_mutex);
	if (preview_output_state(&s_output) == PREVIEW_STOPPED || isnan(fraction)) {
		pthread_mutex_unlock(&s_output.control_mutex);
		return 0;
	}
	if (fraction < 0.0f) fraction = 0.0f;
	if (fraction > 1.0f) fraction = 1.0f;
	target_ms = (int) ((double) fraction * s_duration_ms);
	__atomic_store_n(&s_output.seek_target_ms, target_ms, __ATOMIC_RELEASE);
	pthread_mutex_unlock(&s_output.control_mutex);
	return 1;
}

int midi_preview_get_state(int *out_position_ms, int *out_duration_ms)
{
	int state = preview_output_state(&s_output);
	int duration_ms = __atomic_load_n(&s_duration_ms, __ATOMIC_ACQUIRE);
	if (out_position_ms) {
		int target_ms = __atomic_load_n(&s_output.seek_target_ms, __ATOMIC_ACQUIRE);
		int rate = __atomic_load_n(&s_output_rate, __ATOMIC_ACQUIRE);
		*out_position_ms = target_ms >= 0 && state != PREVIEW_STOPPED
		                       ? target_ms
		                       : preview_output_position_ms(&s_output, rate, duration_ms);
	}
	if (out_duration_ms) *out_duration_ms = duration_ms;
	return state;
}

int midi_preview_is_fm(void)
{
	return __atomic_load_n(&s_renderer_snapshot, __ATOMIC_ACQUIRE);
}
