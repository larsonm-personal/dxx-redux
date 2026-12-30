/*
 * MIDI music playback using the shared FluidSynth/ymfm renderer.
 *
 * Replaces digi_mixer_music.c on Android (or any platform without a
 * working SDL_mixer MIDI backend).  HMP files are converted to standard
 * MIDI in memory (via hmp2mid), parsed with TinyMidiLoader, then rendered
 * to PCM through music_synth feeding Mix_HookMusic().
 *
 * Requires:
 *   - music_synth (FluidSynth SF2 and ymfm FM synthesis)
 *   - tml.h  (TinyMidiLoader — MIDI parser, single-header C library)
 *   - A General MIDI .sf2 soundfont available at runtime
 */

#include <SDL.h>
#include <SDL_mixer.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <physfs.h>

#ifdef ANDROID
#include "pcm_ring.h"
#include <limits.h>
#include <android/log.h>
#include <android/asset_manager.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "android_crash_handler.h"
#include "android_lifecycle_diagnostics.h"
#include "android_log.h"
#include "android_mission_assets.h"
#include "android_ogg_prefetch.h"
#ifdef INTROSPECT_ON
#include "android_audio_capture.h"
#endif
#include <sys/system_properties.h>
#define TSFMUSIC_LOG(...) __android_log_print(ANDROID_LOG_INFO, "TSF-Music", __VA_ARGS__)
#else
#define TSFMUSIC_LOG(...) ((void) 0)
#endif

/* TinySoundFont — implementation in libtsf.so */
#define TSF_NO_STDIO
#include "tsf.h"

/* TinyMidiLoader — implementation in libtsf.so */
#define TML_NO_STDIO
#include "tml.h"

#include "args.h"
#include "music_playback_levels.h"
#if defined(ANDROID) && defined(DXX_BUILD_DESCENT_II)
#include "mission.h"
#endif
#include "hmp.h"
#include "hmp_android_shared.h"
#include "midi_seek_timeline.h"
#include "hmp_tsf_state.h"
#include "music_synth_hmp.h"
#include "digi_mixer_music.h"
#include "u_mem.h"
#include "console.h"

/* ── Globals ─────────────────────────────────────────────────────────── */

static int g_renderer_snapshot;
static music_synth *g_tsf = NULL;      /* SoundFont synth instance       */
static tml_message *g_midi = NULL;     /* parsed MIDI message list       */
static tml_message *g_midi_cur = NULL; /* current playback cursor        */
static int g_is_hmp;
static struct hmp_playback_info g_hmp_info;
static struct midi_seek_timeline g_hmp_timeline;
static struct hmp_tsf_state g_hmp_saved_state;

static unsigned char *g_midi_buf = NULL; /* tracked HMP conversion or malloc-owned MIDI read */

static void tsf_free_midi_buffer(void)
{
	if (g_midi_buf) {
		if (g_is_hmp)
			d_free(g_midi_buf);
		else
			free(g_midi_buf);
		g_midi_buf = NULL;
	}
}

static double g_playback_msec = 0.0; /* current playback time (ms)     */
static int g_playing = 0;            /* 1 = music is actively playing  */
static int g_paused = 0;             /* 1 = playback is paused         */
static int g_requested_paused = 0;   /* latest requested pause state   */
static int g_loop = 0;               /* 1 = loop when reaching the end */
static int g_song_finished = 0;      /* set by audio thread at end     */
static int g_source_finished = 0;    /* producer EOF; ring may remain  */
static int g_bg_paused = 0;          /* 1 = paused due to app background */
#ifdef ANDROID
static pthread_mutex_t g_background_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_background_cond = PTHREAD_COND_INITIALIZER;
static int g_render_thread_alive;
static int g_background_waiting;
#endif
static float g_volume = 1.0f;     /* 0.0 – 1.0 volume scale        */
static int g_output_rate = 48000; /* actual SDL output sample rate  */

static void (*g_finished_hook)(void) = NULL; /* callback when song ends  */

/* ── PCM playback state (OGG/MP3/FLAC via pcm_decoders) ─────────────── */
#include "pcm_decoders.h"
#include "music_wav_decode.h"
#include "music_decode_limits.h"
#include "bounded_music_read.h"
static int g_is_pcm;       /* 1 = PCM playback, 0 = MIDI         */
static int16_t *g_pcm_buf; /* decoded interleaved PCM samples     */
static size_t g_pcm_total; /* total frames (per-channel samples)  */
static double g_pcm_pos;   /* fractional playback position        */
static int g_pcm_channels; /* 1 or 2                              */
static int g_pcm_rate;     /* source sample rate (e.g. 44100)     */

/* ── Configurable gain (dB) ──────────────────────────────────────────────── */
#ifdef ANDROID
/* Raise in-game MIDI by 3 dB on the shared 0..8 music slider */
static float g_gain_db = MUSIC_GAMEPLAY_GAIN_DB;
#else
static float g_gain_db = -10.0f;
#endif
static int g_max_voices = 128; /* voice limit (runtime-tunable) */
/* Set on the game thread with the render worker stopped, before starting a song */
static float g_source_gain_db;

#ifdef ANDROID
static int tsf_atomic_load_int(const int *value)
{
	return __atomic_load_n(value, __ATOMIC_ACQUIRE);
}

static void tsf_atomic_store_int(int *value, int new_value)
{
	__atomic_store_n(value, new_value, __ATOMIC_RELEASE);
}

static float tsf_atomic_load_float(const float *value)
{
	float result;
	__atomic_load(value, &result, __ATOMIC_ACQUIRE);
	return result;
}

static void tsf_atomic_store_float(float *value, float new_value)
{
	__atomic_store(value, &new_value, __ATOMIC_RELEASE);
}
#else
#define tsf_atomic_load_int(value)               (*(value))
#define tsf_atomic_store_int(value, new_value)   (*(value) = (new_value))
#define tsf_atomic_load_float(value)             (*(value))
#define tsf_atomic_store_float(value, new_value) (*(value) = (new_value))
#endif

/* ── Audio diagnostics ──────────────────────────────────────────────────── */
#ifdef ANDROID
#include <time.h>
static int g_clip_count = 0;         /* samples that clipped       */
static int g_sample_count_total = 0; /* total samples rendered     */
static int g_peak_sample = 0;        /* peak absolute sample value */
static int g_active_voices_max = 0;  /* peak active voice count    */

/* Ring-buffer diagnostics */
static int g_rb_underruns = 0; /* callback found buffer empty */
static int g_rb_cb_count = 0;  /* total callbacks             */
static unsigned int g_render_pass_count = 0;
static unsigned int g_callback_trace_count = 0;
/* Opt-in Android startup diagnostics, kept off the audio callback's logging path */
static int g_music_timing;
static Uint32 g_music_start_ticks;
static unsigned int g_first_audio_ms;

static long tsf_music_gettid(void)
{
	return (long) syscall(__NR_gettid);
}

static int tsf_music_should_trace(unsigned int count)
{
	return count <= 8u || (count % 64u) == 0u;
}
#endif

/* ── AAssetManager (Android) ─────────────────────────────────────────── */

#ifdef ANDROID
extern AAssetManager *g_asset_manager; /* set in jni_main.c              */
extern char *g_music_soundfont_path;
extern int g_music_prefer_fm;
extern int g_music_reverb, g_music_chorus;
extern int g_music_equalizer;
#endif

/* ── Soundfont loading ───────────────────────────────────────────────── */

static float tsf_output_gain_db(void)
{
	return tsf_atomic_load_float(&g_gain_db) + tsf_atomic_load_float(&g_source_gain_db);
}

static int tsf_music_load_soundfont(void)
{
	if (g_tsf) return 1; /* already loaded */

	/* Query the actual output sample rate from SDL_mixer */
	{
		int freq = 0;
		Uint16 fmt;
		int ch;
		if (Mix_QuerySpec(&freq, &fmt, &ch) && freq > 0) {
			g_output_rate = freq;
		} else {
			g_output_rate = 48000; /* fallback */
		}
		TSFMUSIC_LOG("SDL mixer output: %d Hz, fmt=0x%04X, ch=%d", g_output_rate, fmt, ch);
	}
	if (g_output_rate < 8000 || g_output_rate > 96000) {
		TSFMUSIC_LOG("Unsupported MIDI sample rate: %d", g_output_rate);
		return 0;
	}

#ifdef ANDROID
	if (!g_asset_manager) {
		TSFMUSIC_LOG("No AAssetManager — cannot load soundfont");
		return 0;
	}

	g_tsf = music_synth_load(g_asset_manager, g_music_soundfont_path, g_music_prefer_fm);

	if (!g_tsf) {
		TSFMUSIC_LOG("tsf_load_memory failed");
		return 0;
	}

	music_synth_set_effects(g_tsf, g_music_reverb, g_music_chorus);
	music_synth_set_eq(g_tsf, g_music_equalizer);
	TSFMUSIC_LOG("Soundfont loaded (%d presets)", music_synth_get_presetcount(g_tsf));
#endif

	/* Configure output: stereo interleaved, match SDL mixer rate */
	music_synth_set_output(g_tsf, TSF_STEREO_INTERLEAVED, g_output_rate,
	                       tsf_output_gain_db());
	music_synth_set_max_voices(g_tsf, tsf_atomic_load_int(&g_max_voices));

	TSFMUSIC_LOG("TSF configured: rate=%d, max_voices=%d, gain=%.1fdB",
	             g_output_rate, tsf_atomic_load_int(&g_max_voices),
	             tsf_output_gain_db());

	return 1;
}

/* ── Shared render function ───────────────────────────────────────────
 *
 * Advances the MIDI timeline and renders TSF into a signed-16-bit
 * stereo interleaved buffer.  Used by the render thread (Android) or
 * called directly from the audio callback (desktop).
 *
 * Returns the number of stereo frames actually rendered (may be less
 * than requested if the song ends without looping).
 */
static unsigned int hmp_event_time(const void *event)
{
	return ((const tml_message *) event)->time;
}

static const void *hmp_event_next(const void *event)
{
	return ((const tml_message *) event)->next;
}

static void hmp_dispatch(void *context, const void *event)
{
	music_synth *synth = context;
	const tml_message *m = event;
	switch (m->type) {
		case TML_NOTE_ON:
			music_synth_channel_note_on(synth, m->channel, m->key, m->velocity / 127.0f);
			break;
		case TML_NOTE_OFF:
			music_synth_channel_note_off(synth, m->channel, m->key);
			break;
		case TML_PROGRAM_CHANGE:
			music_synth_channel_set_presetnumber(synth, m->channel, m->program, m->channel == 9);
			break;
		case TML_CONTROL_CHANGE:
			music_synth_hmp_control(synth, m->channel, m->control, m->control_value);
			break;
		case TML_PITCH_BEND:
			music_synth_channel_set_pitchwheel(synth, m->channel, m->pitch_bend);
			break;
		default:
			break;
	}
}

static void hmp_render(void *context, short *out, int frames)
{
	music_synth_render_short(context, out, frames, 0);
#ifdef ANDROID
	{
		int i;
		__atomic_add_fetch(&g_render_pass_count, 1u, __ATOMIC_RELAXED);
		for (i = 0; i < frames * 2; i++) {
			int abs_val = out[i] < 0 ? -out[i] : out[i];
			if (abs_val > tsf_atomic_load_int(&g_peak_sample))
				tsf_atomic_store_int(&g_peak_sample, abs_val);
			if (out[i] == 32767 || out[i] == -32768)
				__atomic_add_fetch(&g_clip_count, 1, __ATOMIC_RELAXED);
		}
		__atomic_add_fetch(&g_sample_count_total, frames * 2, __ATOMIC_RELAXED);
	}
#endif
}

static const struct midi_seek_timeline_ops hmp_timeline_ops = {
	hmp_event_time, hmp_event_next, hmp_dispatch, hmp_render
};

static int render_frames(short *out, int frames, int *source_finished)
{
	double rate = (double) g_output_rate;
	int rendered = 0;
	if (g_is_hmp) {
		rendered = midi_seek_timeline_render(&g_hmp_timeline, out, frames);
		g_playback_msec = midi_seek_timeline_position_ms(&g_hmp_timeline);
		if (rendered < frames)
			*source_finished = 1;
		return rendered;
	}

	/* Process in 256-frame blocks for adequate MIDI event timing */
	enum { BLOCK = 256 };

	while (frames > 0 && g_midi_cur) {
		int block = (frames > BLOCK) ? BLOCK : frames;
#ifdef ANDROID
		unsigned int pass = __atomic_add_fetch(&g_render_pass_count, 1u,
		                                       __ATOMIC_RELAXED);
		int trace = tsf_music_should_trace(pass);
		if (trace)
			crash_breadcrumb_v("tsf_render #%u enter tid=%ld cur=%p ms=%ld",
			                   pass, tsf_music_gettid(), (void *) g_midi_cur,
			                   (long) g_playback_msec);
#endif

		double block_ms = block * (1000.0 / rate);
		g_playback_msec += block_ms;

		/* Dispatch MIDI events up to current time */
#ifdef ANDROID
		if (trace)
			crash_breadcrumb_v("tsf_render #%u events", pass);
#endif
		while (g_midi_cur && g_midi_cur->time <= (unsigned int) g_playback_msec) {
			tml_message *m = g_midi_cur;
			switch (m->type) {
				case TML_NOTE_ON:
					music_synth_channel_note_on(g_tsf, m->channel, m->key,
					                            m->velocity / 127.0f);
					break;
				case TML_NOTE_OFF:
					music_synth_channel_note_off(g_tsf, m->channel, m->key);
					break;
				case TML_PROGRAM_CHANGE:
					music_synth_channel_set_presetnumber(g_tsf, m->channel,
					                                     m->program,
					                                     (m->channel == 9));
					break;
				case TML_CONTROL_CHANGE:
					music_synth_channel_midi_control(g_tsf, m->channel,
					                                 m->control, m->control_value);
					break;
				case TML_PITCH_BEND:
					music_synth_channel_set_pitchwheel(g_tsf, m->channel,
					                                   m->pitch_bend);
					break;
				default:
					break;
			}
			g_midi_cur = m->next;
		}

#ifdef ANDROID
		if (trace)
			crash_breadcrumb_v("tsf_render #%u synth", pass);
#endif
		music_synth_render_short(g_tsf, out, block, 0);
#ifdef ANDROID
		if (trace)
			crash_breadcrumb_v("tsf_render #%u synth_done", pass);
#endif

#ifdef ANDROID
		/* Clipping detection (on rendered PCM before volume) */
		{
			int i, n = block * 2;
			for (i = 0; i < n; i++) {
				int abs_val = out[i] < 0 ? -out[i] : out[i];
				if (abs_val > tsf_atomic_load_int(&g_peak_sample))
					tsf_atomic_store_int(&g_peak_sample, abs_val);
				if (out[i] == 32767 || out[i] == -32768)
					__atomic_add_fetch(&g_clip_count, 1, __ATOMIC_RELAXED);
				__atomic_add_fetch(&g_sample_count_total, 1, __ATOMIC_RELAXED);
			}
		}
#endif

		out += block * 2;
		frames -= block;
		rendered += block;
	}

	/* End of MIDI — loop or stop */
	if (!g_midi_cur) {
		if (g_loop) {
			g_midi_cur = g_midi;
			g_playback_msec = 0.0;
			music_synth_reset(g_tsf);
			music_synth_set_output(g_tsf, TSF_STEREO_INTERLEAVED, g_output_rate,
			                       tsf_output_gain_db());
		} else {
			*source_finished = 1;
			music_synth_reset(g_tsf);
			music_synth_set_output(g_tsf, TSF_STEREO_INTERLEAVED, g_output_rate,
			                       tsf_output_gain_db());
		}
	}

	return rendered;
}

/* ── PCM render: resample decoded audio into stereo output buffer ───── */

static int pcm_render_frames(short *out, int frames, int *source_finished)
{
	if (!g_pcm_buf || g_pcm_total == 0) return 0;

	double ratio = (double) g_pcm_rate / (double) g_output_rate;
	int rendered = 0;

	while (frames > 0) {
		size_t idx = (size_t) g_pcm_pos;
		if (idx >= g_pcm_total - 1) {
			if (g_loop) {
				g_pcm_pos = 0.0;
				idx = 0;
			} else {
				*source_finished = 1;
				break;
			}
		}

		double frac = g_pcm_pos - (double) idx;
		size_t next = idx + 1;
		if (next >= g_pcm_total) next = 0;

		int16_t s0l, s1l, s0r, s1r;
		if (g_pcm_channels >= 2) {
			s0l = g_pcm_buf[idx * 2];
			s1l = g_pcm_buf[next * 2];
			s0r = g_pcm_buf[idx * 2 + 1];
			s1r = g_pcm_buf[next * 2 + 1];
		} else {
			s0l = s0r = g_pcm_buf[idx];
			s1l = s1r = g_pcm_buf[next];
		}

		out[0] = (short) (s0l + (int) ((s1l - s0l) * frac));
		out[1] = (short) (s0r + (int) ((s1r - s0r) * frac));
		out += 2;
		frames--;
		rendered++;
		g_pcm_pos += ratio;
	}

	return rendered;
}

/* ═══════════════════════════════════════════════════════════════════════
 *  Android: lock-free SPSC ring buffer + background render thread
 *
 *  The render thread calls render_frames() into a ~2.7-second ring
 *  buffer.  The Mix_HookMusic callback just copies pre-rendered PCM
 *  out of the buffer — essentially zero CPU, no overrun risk.
 * ═══════════════════════════════════════════════════════════════════════ */
#ifdef ANDROID

/* Power-of-2 ring buffer:  2^18 = 262144 samples = 131072 frames
 *                          = 2.73 seconds at 48 kHz stereo               */
static struct pcm_ring g_rb;
static SDL_Thread *g_render_thread = NULL;
static volatile int g_render_running;

enum tsf_tuning_command_type {
	TSF_TUNING_GAIN,
	TSF_TUNING_VOICES,
	TSF_TUNING_VOLUME,
	TSF_TUNING_PAUSED
};

struct tsf_tuning_command {
	enum tsf_tuning_command_type type;
	union {
		float real_value;
		int int_value;
	} value;
};

#define TSF_TUNING_QUEUE_CAPACITY 64
static struct tsf_tuning_command g_tuning_queue[TSF_TUNING_QUEUE_CAPACITY];
static unsigned int g_tuning_head;
static unsigned int g_tuning_count;
static pthread_mutex_t g_tuning_mutex = PTHREAD_MUTEX_INITIALIZER;
static int g_render_accepting_commands;

static void tsf_reset_render_diagnostics(void)
{
	tsf_atomic_store_int(&g_clip_count, 0);
	tsf_atomic_store_int(&g_sample_count_total, 0);
	tsf_atomic_store_int(&g_peak_sample, 0);
	tsf_atomic_store_int(&g_active_voices_max, 0);
}

static void tsf_apply_tuning_command(const struct tsf_tuning_command *command,
                                     int mutate_synth)
{
	switch (command->type) {
		case TSF_TUNING_GAIN:
			tsf_atomic_store_float(&g_gain_db, command->value.real_value);
			if (mutate_synth && g_tsf)
				music_synth_set_output(g_tsf, TSF_STEREO_INTERLEAVED, g_output_rate,
				                       tsf_output_gain_db());
			tsf_reset_render_diagnostics();
			break;
		case TSF_TUNING_VOICES:
			tsf_atomic_store_int(&g_max_voices, command->value.int_value);
			if (mutate_synth && g_tsf)
				music_synth_set_max_voices(g_tsf, command->value.int_value);
			tsf_atomic_store_int(&g_active_voices_max, 0);
			break;
		case TSF_TUNING_VOLUME:
			tsf_atomic_store_float(&g_volume, command->value.real_value);
			break;
		case TSF_TUNING_PAUSED:
			tsf_atomic_store_int(&g_paused, command->value.int_value);
			break;
	}
}

static void tsf_drain_pending_tuning(int mutate_synth)
{
	struct tsf_tuning_command commands[TSF_TUNING_QUEUE_CAPACITY];
	unsigned int count;
	unsigned int i;

	pthread_mutex_lock(&g_tuning_mutex);
	count = g_tuning_count;
	for (i = 0; i < count; ++i)
		commands[i] = g_tuning_queue[(g_tuning_head + i) % TSF_TUNING_QUEUE_CAPACITY];
	g_tuning_head = (g_tuning_head + count) % TSF_TUNING_QUEUE_CAPACITY;
	g_tuning_count = 0;
	pthread_mutex_unlock(&g_tuning_mutex);

	for (i = 0; i < count; ++i)
		tsf_apply_tuning_command(&commands[i], mutate_synth);
}

static void tsf_apply_pending_tuning(void)
{
	tsf_drain_pending_tuning(1);
}

static void tsf_submit_tuning_command(struct tsf_tuning_command command)
{
	for (;;) {
		unsigned int tail;

		pthread_mutex_lock(&g_tuning_mutex);
		if (!g_render_accepting_commands) {
			if (command.type == TSF_TUNING_PAUSED)
				tsf_atomic_store_int(&g_requested_paused,
				                     command.value.int_value);
			tsf_apply_tuning_command(&command, 0);
			pthread_mutex_unlock(&g_tuning_mutex);
			return;
		}
		if (g_tuning_count < TSF_TUNING_QUEUE_CAPACITY) {
			if (command.type == TSF_TUNING_PAUSED)
				tsf_atomic_store_int(&g_requested_paused,
				                     command.value.int_value);
			tail = (g_tuning_head + g_tuning_count) % TSF_TUNING_QUEUE_CAPACITY;
			g_tuning_queue[tail] = command;
			++g_tuning_count;
			pthread_mutex_unlock(&g_tuning_mutex);
			return;
		}
		pthread_mutex_unlock(&g_tuning_mutex);
		SDL_Delay(1);
	}
}

static void tsf_finish_tuning_ownership(void)
{
	unsigned int i;

	pthread_mutex_lock(&g_tuning_mutex);
	for (i = 0; i < g_tuning_count; ++i) {
		unsigned int index =
		    (g_tuning_head + i) % TSF_TUNING_QUEUE_CAPACITY;
		tsf_apply_tuning_command(&g_tuning_queue[index], 1);
	}
	g_tuning_head =
	    (g_tuning_head + g_tuning_count) % TSF_TUNING_QUEUE_CAPACITY;
	g_tuning_count = 0;
	g_render_accepting_commands = 0;
	pthread_mutex_unlock(&g_tuning_mutex);
}

/* ── Render thread ──────────────────────────────────────────────────── */

static int render_thread_func(void *data)
{
	(void) data;
	enum { CHUNK = 2048 }; /* frames per render pass */
	short buf[CHUNK * 2];
	int first_audio_reported = 0;

	TSFMUSIC_LOG("Render thread started");
	crash_breadcrumb_v("tsf_thread start tid=%ld", tsf_music_gettid());

	if (g_tsf) {
		music_synth_set_output(g_tsf, TSF_STEREO_INTERLEAVED, g_output_rate,
		                       tsf_output_gain_db());
		music_synth_set_max_voices(g_tsf, tsf_atomic_load_int(&g_max_voices));
	}

	for (;;) {
		if (g_music_timing && !first_audio_reported) {
			unsigned int first = __atomic_load_n(&g_first_audio_ms, __ATOMIC_RELAXED);
			if (first) {
				debug_log_force(DLOG_PROFILING, "Music first audio: fm=%d elapsed_ms=%u", tsf_atomic_load_int(&g_renderer_snapshot), first - 1);
				first_audio_reported = 1;
			}
		}
		android_lifecycle_diagnostics_count(ANDROID_LIFECYCLE_COUNTER_MUSIC_PRODUCER_WAKE);
		tsf_apply_pending_tuning();
		if (!__atomic_load_n(&g_render_running, __ATOMIC_SEQ_CST))
			break;
		if (tsf_atomic_load_int(&g_bg_paused)) {
			pthread_mutex_lock(&g_background_mutex);
			g_background_waiting = 1;
			pthread_cond_broadcast(&g_background_cond);
			while (tsf_atomic_load_int(&g_bg_paused) &&
			       __atomic_load_n(&g_render_running, __ATOMIC_SEQ_CST))
				pthread_cond_wait(&g_background_cond, &g_background_mutex);
			g_background_waiting = 0;
			pthread_mutex_unlock(&g_background_mutex);
			continue;
		}

		/* Pause: don't produce data */
		if (!tsf_atomic_load_int(&g_playing) ||
		    tsf_atomic_load_int(&g_paused)) {
			SDL_Delay(20);
			continue;
		}

		/* Check available space (samples, not frames) */
		unsigned int filled = pcm_ring_available(&g_rb);
		unsigned int space = PCM_RING_SAMPLES - filled;
		if (space < CHUNK * 2) {
			SDL_Delay(5); /* buffer is full enough */
			continue;
		}

		int frames = CHUNK;
		int source_finished = 0;
		int got = g_is_pcm ? pcm_render_frames(buf, frames, &source_finished)
		                   : render_frames(buf, frames, &source_finished);

		/* Track peak active voices (MIDI only) */
		if (!g_is_pcm && g_tsf) {
			int active = music_synth_active_voice_count(g_tsf);
			if (active > tsf_atomic_load_int(&g_active_voices_max))
				tsf_atomic_store_int(&g_active_voices_max, active);
		}

		if (got > 0)
			pcm_ring_write(&g_rb, buf, got * 2);
		/* Publish EOF only after the final samples are visible to the callback */
		if (source_finished)
			tsf_atomic_store_int(&g_source_finished, 1);
	}

	tsf_finish_tuning_ownership();
	pthread_mutex_lock(&g_background_mutex);
	g_background_waiting = 0;
	g_render_thread_alive = 0;
	pthread_cond_broadcast(&g_background_cond);
	pthread_mutex_unlock(&g_background_mutex);
	TSFMUSIC_LOG("Render thread exiting");
	crash_breadcrumb_v("tsf_thread exit tid=%ld", tsf_music_gettid());
	return 0;
}

static int render_thread_start(void)
{
	if (g_render_thread) return 1; /* already running */
	pcm_ring_reset(&g_rb);
	pthread_mutex_lock(&g_tuning_mutex);
	g_render_accepting_commands = 1;
	__atomic_store_n(&g_render_running, 1, __ATOMIC_SEQ_CST);
	pthread_mutex_unlock(&g_tuning_mutex);
	pthread_mutex_lock(&g_background_mutex);
	g_render_thread_alive = 1;
	pthread_mutex_unlock(&g_background_mutex);
	g_render_thread = SDL_CreateThread(render_thread_func, NULL);
	if (!g_render_thread) {
		unsigned int i;
		pthread_mutex_lock(&g_tuning_mutex);
		for (i = 0; i < g_tuning_count; ++i) {
			unsigned int index =
			    (g_tuning_head + i) % TSF_TUNING_QUEUE_CAPACITY;
			tsf_apply_tuning_command(&g_tuning_queue[index], 0);
		}
		g_tuning_head =
		    (g_tuning_head + g_tuning_count) % TSF_TUNING_QUEUE_CAPACITY;
		g_tuning_count = 0;
		g_render_accepting_commands = 0;
		__atomic_store_n(&g_render_running, 0, __ATOMIC_SEQ_CST);
		pthread_mutex_unlock(&g_tuning_mutex);
		pthread_mutex_lock(&g_background_mutex);
		g_render_thread_alive = 0;
		pthread_cond_broadcast(&g_background_cond);
		pthread_mutex_unlock(&g_background_mutex);
		return 0;
	}
	return 1;
}

static void render_thread_stop(void)
{
	if (!g_render_thread) return;
	__atomic_store_n(&g_render_running, 0, __ATOMIC_SEQ_CST);
	pthread_mutex_lock(&g_background_mutex);
	pthread_cond_broadcast(&g_background_cond);
	pthread_mutex_unlock(&g_background_mutex);
	SDL_WaitThread(g_render_thread, NULL);
	g_render_thread = NULL;
}

/* ── Audio callback (Android): just drain ring buffer ───────────────── */

static void tsf_music_callback(void *udata, Uint8 *stream, int len)
{
	(void) udata;
	int needed = len / (int) sizeof(short); /* total samples (stereo) */
	short *out = (short *) stream;
	unsigned int cb = __atomic_add_fetch(&g_callback_trace_count, 1u,
	                                     __ATOMIC_RELAXED);
	int trace = tsf_music_should_trace(cb);
	float volume;

	__atomic_add_fetch(&g_rb_cb_count, 1, __ATOMIC_RELAXED);
	if (trace)
		crash_breadcrumb_v("tsf_cb #%u enter tid=%ld need=%d fill=%u", cb,
		                   tsf_music_gettid(), needed, pcm_ring_available(&g_rb));

	if (!tsf_atomic_load_int(&g_playing) ||
	    tsf_atomic_load_int(&g_paused) ||
	    tsf_atomic_load_int(&g_bg_paused)) {
		memset(stream, 0, len);
		return;
	}

	int got = pcm_ring_read(&g_rb, out, needed);
	if (g_music_timing && !__atomic_load_n(&g_first_audio_ms, __ATOMIC_RELAXED)) {
		for (int i = 0; i < got; ++i)
			if (out[i]) {
				__atomic_store_n(&g_first_audio_ms, 1u + SDL_GetTicks() - g_music_start_ticks, __ATOMIC_RELAXED);
				break;
			}
	}
	if (trace)
		crash_breadcrumb_v("tsf_cb #%u got=%d", cb, got);

	/* Zero-fill if ring buffer had less data than needed (underrun) */
	if (got < needed) {
		memset(out + got, 0, (needed - got) * (int) sizeof(short));
		if (tsf_atomic_load_int(&g_playing)) {
			int underruns = __atomic_add_fetch(&g_rb_underruns, 1,
			                                   __ATOMIC_RELAXED);
			if (underruns <= 10 || (underruns % 50) == 0)
				TSFMUSIC_LOG("MIDI underrun #%d: got=%d needed=%d rb_fill=%u",
				             underruns, got, needed, pcm_ring_available(&g_rb));
		}
	}

	/* Apply volume scaling (cheap — just multiply) */
	volume = tsf_atomic_load_float(&g_volume) * AUDIO_GAMEPLAY_HEADROOM_SCALE;
	if (g_is_pcm)
		volume *= MUSIC_FILE_VOLUME_SCALE;
	if (volume < 0.99f) {
		int i;
		for (i = 0; i < got; i++)
			out[i] = (short) (out[i] * volume);
	}

#ifdef INTROSPECT_ON
	/* Diagnostic stem tap before SDL_mixer adds effects, at output volume */
	androidaud_capture_music(stream, len);
#endif

	/* Producer EOF is not audible completion.  Publish completion only
	 * after this callback consumes the final queued sample. */
	if (tsf_atomic_load_int(&g_source_finished) && pcm_ring_available(&g_rb) == 0) {
		tsf_atomic_store_int(&g_playing, 0);
		tsf_atomic_store_int(&g_song_finished, 1);
	}
}

#else /* !ANDROID — desktop: render directly in callback */

static void tsf_music_callback(void *udata, Uint8 *stream, int len)
{
	(void) udata;
	float volume;

	if (!tsf_atomic_load_int(&g_playing) ||
	    tsf_atomic_load_int(&g_paused) ||
	    tsf_atomic_load_int(&g_bg_paused)) {
		memset(stream, 0, len);
		return;
	}

	if (!g_is_pcm && (!g_tsf || !g_midi_cur)) {
		memset(stream, 0, len);
		return;
	}

	int frames = len / (2 * (int) sizeof(short));
	short *out = (short *) stream;

	int source_finished = 0;
	int got = g_is_pcm ? pcm_render_frames(out, frames, &source_finished)
	                   : render_frames(out, frames, &source_finished);

	/* Zero-fill remainder */
	if (got < frames)
		memset(out + got * 2, 0, (frames - got) * 2 * sizeof(short));

	/* Apply volume scaling */
	volume = tsf_atomic_load_float(&g_volume);
	if (volume < 0.99f) {
		int i, n = got * 2;
		for (i = 0; i < n; i++)
			out[i] = (short) (out[i] * volume);
	}
}

#endif /* ANDROID */

/* ── Public API (implements digi_mixer_music.h) ──────────────────────── */
/* Dispatch the finished-song callback on the game thread (safe context). */
static void tsf_dispatch_finished(void)
{
	if (tsf_atomic_load_int(&g_song_finished)) {
		tsf_atomic_store_int(&g_song_finished, 0);
		if (g_finished_hook) {
			void (*hook)(void) = g_finished_hook;
			g_finished_hook = NULL;
			hook();
		}
	}
}

void mix_poll_music(void)
{
	tsf_dispatch_finished();
}

static int64_t music_read_physfs_chunk(void *context,
                                       unsigned char *destination, size_t maximum)
{
	return PHYSFS_readBytes((PHYSFS_file *) context, destination,
	                        (PHYSFS_uint64) maximum);
}

static int64_t music_read_stdio_chunk(void *context,
                                      unsigned char *destination, size_t maximum)
{
	FILE *file = (FILE *) context;
	size_t amount = fread(destination, 1, maximum, file);

	if (!amount && ferror(file))
		return -1;
	return (int64_t) amount;
}

static unsigned char *music_read_physfs_bounded(PHYSFS_file *file,
                                                size_t maximum, size_t *size)
{
	PHYSFS_sint64 declared_size;
	unsigned char *data;
	size_t admitted_size;
	int valid = 1;

	if (!file || !size)
		return NULL;
	declared_size = PHYSFS_fileLength(file);
	if (!music_encoded_size_allowed(declared_size, maximum, &admitted_size)) {
		PHYSFS_close(file);
		return NULL;
	}
	data = (unsigned char *) malloc(admitted_size);
	if (!data) {
		PHYSFS_close(file);
		return NULL;
	}
	if (!bounded_music_read_exact(music_read_physfs_chunk, file, data, admitted_size) ||
	    PHYSFS_tell(file) != declared_size ||
	    PHYSFS_fileLength(file) != declared_size)
		valid = 0;
	if (!PHYSFS_close(file))
		valid = 0;
	if (!valid) {
		free(data);
		return NULL;
	}
	*size = admitted_size;
	return data;
}

static unsigned char *music_read_stdio_bounded(const char *filename,
                                               size_t maximum, size_t *size)
{
	FILE *file;
	long declared_size;
	unsigned char *data;
	size_t admitted_size;
	int valid = 1;

	if (!filename || !size)
		return NULL;
	file = fopen(filename, "rb");
	if (!file)
		return NULL;
	if (fseek(file, 0, SEEK_END) || (declared_size = ftell(file)) < 0 ||
	    !music_encoded_size_allowed((int64_t) declared_size, maximum, &admitted_size) ||
	    fseek(file, 0, SEEK_SET)) {
		fclose(file);
		return NULL;
	}
	data = (unsigned char *) malloc(admitted_size);
	if (!data) {
		fclose(file);
		return NULL;
	}
	if (!bounded_music_read_exact(music_read_stdio_chunk, file, data, admitted_size) ||
	    fgetc(file) != EOF || ferror(file))
		valid = 0;
	if (fclose(file))
		valid = 0;
	if (!valid) {
		free(data);
		return NULL;
	}
	*size = admitted_size;
	return data;
}

static unsigned char *music_read_bank(void *context, const char *name, size_t *size)
{
	(void) context;
	PHYSFS_file *file = PHYSFS_openRead(name);
	const char *extension = strrchr(name, '.');
	size_t limit = extension && !d_stricmp(extension, ".hmq") ? MUSIC_MIDI_ENCODED_MAX_BYTES : 65536;
	return file ? music_read_physfs_bounded(file, limit, size) : NULL;
}

#ifdef ANDROID
static struct {
	SDL_Thread *thread;
	char filename[PATH_MAX];
	unsigned generation;
	unsigned char *encoded;
	size_t encoded_size;
	pcm_decode_result_t decoded;
	Uint32 decode_ms;
} ogg_prefetch;

static int decode_prefetched_ogg(void *unused)
{
	(void) unused;
	const Uint32 start = SDL_GetTicks();
	const int status = pcm_decode_memory(ogg_prefetch.encoded, ogg_prefetch.encoded_size, ".ogg", &ogg_prefetch.decoded);
	free(ogg_prefetch.encoded);
	ogg_prefetch.encoded = NULL;
	ogg_prefetch.decode_ms = SDL_GetTicks() - start;
	return status;
}

void android_ogg_prefetch_clear(void)
{
	if (!ogg_prefetch.thread) return;
	SDL_WaitThread(ogg_prefetch.thread, NULL);
	ogg_prefetch.thread = NULL;
	pcm_decode_free(&ogg_prefetch.decoded);
}

void android_ogg_prefetch_start(const char *filename)
{
	android_ogg_prefetch_clear();
	const char *extension = strrchr(filename, '.');
	if (!extension || d_stricmp(extension, ".ogg") || !*android_mission_assets_key() ||
	    strlen(filename) >= sizeof(ogg_prefetch.filename)) return;
	PHYSFS_file *file = PHYSFS_openRead(filename);
	if (!file) return;
	/* Read from the published mission on the game thread; the worker only decodes bytes */
	ogg_prefetch.encoded = music_read_physfs_bounded(file, 8u * 1024u * 1024u, &ogg_prefetch.encoded_size);
	if (!ogg_prefetch.encoded) return;
	strcpy(ogg_prefetch.filename, filename);
	ogg_prefetch.generation = android_mission_assets_generation();
	ogg_prefetch.thread = SDL_CreateThread(decode_prefetched_ogg, NULL);
	if (!ogg_prefetch.thread) {
		free(ogg_prefetch.encoded);
		ogg_prefetch.encoded = NULL;
	}
}

static int take_prefetched_ogg(const char *filename, pcm_decode_result_t *pcm)
{
	if (!ogg_prefetch.thread) return 0;
	if (strcmp(ogg_prefetch.filename, filename) || ogg_prefetch.generation != android_mission_assets_generation()) {
		android_ogg_prefetch_clear();
		return 0;
	}
	const Uint32 start = SDL_GetTicks();
	int status;
	SDL_WaitThread(ogg_prefetch.thread, &status);
	ogg_prefetch.thread = NULL;
	debug_log_force(DLOG_PROFILING, "Mission Ogg prepared: decode_ms=%u wait_ms=%u status=%d",
	                ogg_prefetch.decode_ms, SDL_GetTicks() - start, status);
	if (status != PCM_DECODE_OK) {
		// Normal playback can retry after releasing the previous track
		pcm_decode_free(&ogg_prefetch.decoded);
		return 0;
	}
	*pcm = ogg_prefetch.decoded;
	memset(&ogg_prefetch.decoded, 0, sizeof(ogg_prefetch.decoded));
	return 1;
}
#endif

int mix_play_file(char *filename, int loop, void (*hook_finished_track)(void))
{
	unsigned int bufsize = 0;
	char *fptr;
#ifdef ANDROID
	const Uint32 started = SDL_GetTicks();
	Uint32 stopped;
	char timing[PROP_VALUE_MAX];
#endif

	crash_breadcrumb_v("mix_play_file enter tid=%ld file=%s loop=%d",
	                   tsf_music_gettid(), filename, loop);
	tsf_dispatch_finished();
	crash_breadcrumb("mix_play_file: dispatch_finished_done");
	mix_free_music();
	crash_breadcrumb("mix_play_file: preflight_free_done");
#ifdef ANDROID
	stopped = SDL_GetTicks();
	g_music_start_ticks = started;
	__atomic_store_n(&g_first_audio_ms, 0u, __ATOMIC_RELAXED);
	g_music_timing = __system_property_get("debug.dxx.music_timing", timing) > 0 && !strcmp(timing, "1");
#endif

	fptr = strrchr(filename, '.');
	if (!fptr) return 0;

	/* ── PCM path: OGG / MP3 / FLAC ─────────────────────────────────── */
	if (!d_stricmp(fptr, ".ogg") || !d_stricmp(fptr, ".mp3") ||
	    !d_stricmp(fptr, ".flac") || !d_stricmp(fptr, ".wav")) {
		pcm_decode_result_t pcm = { 0 };
		int decode_status = PCM_DECODE_OK;
#ifdef ANDROID
		if (!take_prefetched_ogg(filename, &pcm))
#endif
		{
			size_t fsize = 0;
			PHYSFS_file *fh = PHYSFS_openRead(filename);
			/* Absolute paths can come from M3U jukebox entries */
			unsigned char *fbuf = fh ? music_read_physfs_bounded(fh, MUSIC_PCM_ENCODED_MAX_BYTES, &fsize)
			                         : music_read_stdio_bounded(filename, MUSIC_PCM_ENCODED_MAX_BYTES, &fsize);
			if (!fbuf) {
				con_printf(CON_CRITICAL, "PCM: bounded file read failed for %s\n", filename);
				return 0;
			}
			decode_status = !d_stricmp(fptr, ".wav") ? music_decode_wav(fbuf, fsize, &pcm) : pcm_decode_memory(fbuf, fsize, fptr, &pcm);
			free(fbuf);
		}
		if (decode_status != PCM_DECODE_OK) {
			con_printf(CON_CRITICAL,
			           decode_status == PCM_DECODE_UNSUPPORTED_CHANNELS
			               ? "PCM: unsupported channel layout for %s; mono or stereo required\n"
			               : "PCM: decode failed for %s\n",
			           filename);
			return 0;
		}
		if (pcm_decode_result_status(&pcm) != PCM_DECODE_OK ||
		    pcm.pcm_samples != pcm.total_samples) {
			con_printf(CON_CRITICAL, "PCM: incomplete or invalid decoded audio for %s\n",
			           filename);
			pcm_decode_free(&pcm);
			return 0;
		}

		/* Query SDL output rate if not yet known */
		if (g_output_rate <= 0) {
			int freq = 0;
			Uint16 fmt;
			int ch;
			if (Mix_QuerySpec(&freq, &fmt, &ch) && freq > 0)
				g_output_rate = freq;
			else
				g_output_rate = 48000;
		}

		g_pcm_buf = pcm.pcm_data;
		g_pcm_total = pcm.total_samples;
		g_pcm_channels = pcm.channels;
		g_pcm_rate = pcm.sample_rate;
		g_pcm_pos = 0.0;
		g_is_pcm = 1;

		TSFMUSIC_LOG("Playing PCM %s (%zu frames, %dHz %dch, loop=%d)",
		             filename, g_pcm_total, g_pcm_rate, g_pcm_channels, loop);

		g_loop = loop;
		tsf_atomic_store_int(&g_requested_paused, 0);
		tsf_atomic_store_int(&g_paused, 0);
		tsf_atomic_store_int(&g_source_finished, 0);
		tsf_atomic_store_int(&g_playing, 1);
		g_finished_hook = hook_finished_track ? hook_finished_track : mix_free_music;

#ifdef ANDROID
		tsf_atomic_store_int(&g_rb_underruns, 0);
		tsf_atomic_store_int(&g_rb_cb_count, 0);
		__atomic_store_n(&g_render_pass_count, 0u, __ATOMIC_RELEASE);
		__atomic_store_n(&g_callback_trace_count, 0u, __ATOMIC_RELEASE);
		if (!render_thread_start()) {
			mix_free_music();
			return 0;
		}
#endif
		Mix_HookMusic(tsf_music_callback, NULL);
		return 1;
	}

	/* ── MIDI path: HMP / MID ────────────────────────────────────────── */
	g_is_pcm = 0;

	/* Load the soundfont on first call */
	if (!tsf_music_load_soundfont()) {
		con_printf(CON_CRITICAL, "TSF: Cannot load soundfont -- no music\n");
		return 0;
	}

	tsf_atomic_store_int(&g_renderer_snapshot, music_synth_prepare(g_tsf, filename, music_read_bank, NULL));

	/* Convert HMP through the same bounded playback converter as preview/export */
	g_is_hmp = 0;
	if (!d_stricmp(fptr, ".hmp") || !d_stricmp(fptr, ".hmq")) {
		size_t hmp_size = 0;
		int midi_len = 0, converted;
		PHYSFS_file *fh = PHYSFS_openRead(filename);
		unsigned char *hmp_data;
		if (!fh)
			return 0;
		hmp_data = music_read_physfs_bounded(fh, MUSIC_MIDI_ENCODED_MAX_BYTES, &hmp_size);
		if (!hmp_data)
			return 0;
		converted = music_synth_convert_hmp(g_tsf, hmp_data, (int) hmp_size, loop,
		                                    &g_midi_buf, &midi_len, &g_hmp_info);
		tsf_atomic_store_int(&g_renderer_snapshot, music_synth_is_fm(g_tsf));
		free(hmp_data);
		if (!converted) {
			con_printf(CON_CRITICAL, "TSF: HMP playback conversion failed for %s\n", filename);
			return 0;
		}
		bufsize = (unsigned int) midi_len;
		g_is_hmp = 1;
		if (g_hmp_info.no_gm_arrangement)
			TSFMUSIC_LOG("HMP %s has no GM notes; retaining approximate all-track playback", filename);
		if (g_hmp_info.unsupported_branches)
			TSFMUSIC_LOG("HMP %s has unsupported branches; using linear playback", filename);
	} else {
		/* For .mid files, read via PhysFS */
		size_t midi_size = 0;
		PHYSFS_file *fh = PHYSFS_openRead(filename);
		if (!fh) {
			con_printf(CON_CRITICAL, "TSF: cannot open %s\n", filename);
			return 0;
		}
		g_midi_buf = music_read_physfs_bounded(fh, MUSIC_MIDI_ENCODED_MAX_BYTES,
		                                       &midi_size);
		if (!g_midi_buf) {
			con_printf(CON_CRITICAL, "TSF: bounded file read failed for %s\n", filename);
			return 0;
		}
		bufsize = (unsigned int) midi_size;
	}
	crash_breadcrumb_v("tsf_music midi=%s bytes=%u ptr=%p a4=%lu a8=%lu",
	                   fptr, bufsize, (void *) g_midi_buf,
	                   ((unsigned long) g_midi_buf) & 3ul,
	                   ((unsigned long) g_midi_buf) & 7ul);

	/* Parse MIDI with TinyMidiLoader */
	g_midi = tml_load_memory(g_midi_buf, (int) bufsize);
	if (!g_midi) {
		con_printf(CON_CRITICAL, "TSF: tml_load_memory failed for %s\n",
		           filename);
		tsf_free_midi_buffer();
		return 0;
	}

	TSFMUSIC_LOG("Playing %s (%u bytes MIDI, loop=%d)", filename, bufsize, loop);
	crash_breadcrumb_v("tsf_music parsed cur=%p first=%u", (void *) g_midi,
	                   g_midi ? g_midi->time : 0u);

	/* Calibrate the measured D2 bundled profile without changing D1 or FM peaks */
	tsf_atomic_store_float(&g_source_gain_db, 0.0f);
#if defined(ANDROID) && defined(DXX_BUILD_DESCENT_II)
	if ((!Current_mission || !EMULATING_D1) && music_synth_get_eq(g_tsf) == 2)
		tsf_atomic_store_float(&g_source_gain_db, MUSIC_D2_SF2_BOOST_DB);
#endif
#ifdef ANDROID
	debug_log(DLOG_GAME, "Music playback calibration: source_boost=%.1fdB output_gain=%.1fdB",
	          tsf_atomic_load_float(&g_source_gain_db), tsf_output_gain_db());
#endif

	/* Reset synth state for new song */
	music_synth_reset(g_tsf);
	music_synth_set_output(g_tsf, TSF_STEREO_INTERLEAVED, g_output_rate,
	                       tsf_output_gain_db());
	if (g_is_hmp) {
		tml_message *repeat_event = NULL;
		music_synth_hmp_begin(g_tsf, &g_hmp_saved_state);
		if (loop) {
			for (repeat_event = g_midi; repeat_event; repeat_event = repeat_event->next)
				if (repeat_event->time >= (unsigned int) g_hmp_info.repeat_ms)
					break;
		}
		midi_seek_timeline_init(&g_hmp_timeline, g_midi, g_output_rate, 2,
		                        g_tsf, &hmp_timeline_ops);
		midi_seek_timeline_set_range(&g_hmp_timeline, repeat_event,
		                             g_hmp_info.repeat_ms, g_hmp_info.end_ms);
	}

#ifdef ANDROID
	/* Reset diagnostics for the new song */
	tsf_reset_render_diagnostics();
	tsf_atomic_store_int(&g_rb_underruns, 0);
	tsf_atomic_store_int(&g_rb_cb_count, 0);
	__atomic_store_n(&g_render_pass_count, 0u, __ATOMIC_RELEASE);
	__atomic_store_n(&g_callback_trace_count, 0u, __ATOMIC_RELEASE);
#endif

	/* Start playback */
	g_midi_cur = g_midi;
	g_playback_msec = 0.0;
	g_loop = loop;
	tsf_atomic_store_int(&g_requested_paused, 0);
	tsf_atomic_store_int(&g_paused, 0);
	tsf_atomic_store_int(&g_source_finished, 0);
	tsf_atomic_store_int(&g_playing, 1);
	g_finished_hook = hook_finished_track ? hook_finished_track : mix_free_music;

#ifdef ANDROID
	/* Start background render thread -- fills ring buffer ahead */
	if (g_music_timing)
		debug_log_force(DLOG_PROFILING, "Music prepared: song=%s fm=%d stop_ms=%u prepare_ms=%u total_ms=%u",
		                filename, tsf_atomic_load_int(&g_renderer_snapshot), stopped - started, SDL_GetTicks() - stopped, SDL_GetTicks() - started);
	if (!render_thread_start()) {
		mix_free_music();
		return 0;
	}
#endif

	Mix_HookMusic(tsf_music_callback, NULL);

	return 1;
}

void mix_free_music(void)
{
#ifdef ANDROID
	crash_breadcrumb_v("mix_free enter tid=%ld playing=%d render=%p midi=%p cur=%p buf=%p",
	                   tsf_music_gettid(), tsf_atomic_load_int(&g_playing),
	                   (void *) g_render_thread,
	                   (void *) g_midi, (void *) g_midi_cur,
	                   (void *) g_midi_buf);

#ifdef ANDROID
	render_thread_stop();
	crash_breadcrumb("mix_free: render_thread_stop_done");
#endif
#endif
	Mix_HookMusic(NULL, NULL);
	crash_breadcrumb("mix_free: hook_cleared");
	tsf_atomic_store_int(&g_playing, 0);
	tsf_atomic_store_int(&g_requested_paused, 0);
	tsf_atomic_store_int(&g_paused, 0);
	tsf_atomic_store_int(&g_song_finished, 0);
	tsf_atomic_store_int(&g_source_finished, 0);

	/* Clean up PCM state */
	tsf_atomic_store_float(&g_source_gain_db, 0.0f);
	if (g_pcm_buf) {
		free(g_pcm_buf);
		g_pcm_buf = NULL;
	}
	g_pcm_total = 0;
	g_pcm_pos = 0.0;
	g_is_pcm = 0;

	/* Clean up MIDI state */
	if (g_is_hmp && g_tsf)
		music_synth_hmp_capture(g_tsf, &g_hmp_saved_state);
	g_midi_cur = NULL;
	memset(&g_hmp_timeline, 0, sizeof(g_hmp_timeline));

	if (g_midi) {
		crash_breadcrumb_v("mix_free: tml_free %p", (void *) g_midi);
		tml_free(g_midi);
		crash_breadcrumb("mix_free: tml_free_done");
		g_midi = NULL;
	}

	if (g_midi_buf) {
		crash_breadcrumb_v("mix_free: midi_buf_free %p", (void *) g_midi_buf);
		tsf_free_midi_buffer();
		crash_breadcrumb("mix_free: midi_buf_free_done");
	}
	g_is_hmp = 0;

	/* Stop all voices but keep the synth loaded */
	if (g_tsf) {
		music_synth_reset(g_tsf);
		music_synth_set_output(g_tsf, TSF_STEREO_INTERLEAVED, g_output_rate,
		                       tsf_output_gain_db());
	}
}

void mix_set_music_volume(int vol)
{
	/* vol is 0..8 from the game.  Map to 0.0 – 1.0. */
#ifdef ANDROID
	struct tsf_tuning_command command = { TSF_TUNING_VOLUME };
	command.value.real_value = (vol > 0) ? (vol / 8.0f) : 0.0f;
	tsf_submit_tuning_command(command);
#else
	tsf_atomic_store_float(&g_volume, (vol > 0) ? (vol / 8.0f) : 0.0f);
#endif
}

void mix_stop_music(void)
{
	mix_free_music();
}

void mix_pause_music(void)
{
#ifdef ANDROID
	struct tsf_tuning_command command = { TSF_TUNING_PAUSED };
	command.value.int_value = 1;
	tsf_submit_tuning_command(command);
#else
	tsf_atomic_store_int(&g_paused, 1);
#endif
}

void mix_resume_music(void)
{
#ifdef ANDROID
	struct tsf_tuning_command command = { TSF_TUNING_PAUSED };
	command.value.int_value = 0;
	tsf_submit_tuning_command(command);
#else
	tsf_atomic_store_int(&g_paused, 0);
#endif
}

void mix_pause_resume_music(void)
{
#ifdef ANDROID
	if (tsf_atomic_load_int(&g_requested_paused))
#else
	if (tsf_atomic_load_int(&g_paused))
#endif
		mix_resume_music();
	else
		mix_pause_music();
}

/* ── Background pause (called from JNI on lifecycle transitions) ────── */

void mix_background_pause(void)
{
	tsf_atomic_store_int(&g_bg_paused, 1);
	pthread_mutex_lock(&g_background_mutex);
	while (g_render_thread_alive &&
	       __atomic_load_n(&g_render_running, __ATOMIC_SEQ_CST) &&
	       !g_background_waiting)
		pthread_cond_wait(&g_background_cond, &g_background_mutex);
	pthread_mutex_unlock(&g_background_mutex);
}

void mix_background_resume(void)
{
	tsf_atomic_store_int(&g_bg_paused, 0);
	pthread_mutex_lock(&g_background_mutex);
	pthread_cond_broadcast(&g_background_cond);
	pthread_mutex_unlock(&g_background_mutex);
}

/* ── Diagnostic accessors (called from game_introspect.cpp) ──────────── */

int tsf_music_get_output_rate(void)
{
	return g_output_rate;
}
int tsf_music_get_playing(void)
{
	return tsf_atomic_load_int(&g_playing);
}
int tsf_music_get_paused(void)
{
	return tsf_atomic_load_int(&g_paused);
}
#ifdef ANDROID
int tsf_music_get_cb_count(void)
{
	return tsf_atomic_load_int(&g_rb_cb_count);
}
long tsf_music_get_cb_max_ns(void)
{
	return 0;
} /* no longer measured */
long tsf_music_get_cb_total_ns(void)
{
	return 0;
}
int tsf_music_get_cb_overrun_count(void)
{
	return tsf_atomic_load_int(&g_rb_underruns);
}
int tsf_music_get_clip_count(void)
{
	return tsf_atomic_load_int(&g_clip_count);
}
int tsf_music_get_sample_count(void)
{
	return tsf_atomic_load_int(&g_sample_count_total);
}
int tsf_music_get_peak_sample(void)
{
	return tsf_atomic_load_int(&g_peak_sample);
}
int tsf_music_get_active_voices_max(void)
{
	return tsf_atomic_load_int(&g_active_voices_max);
}
int tsf_music_get_eq(void)
{
	return music_synth_get_eq(g_tsf);
}

int tsf_music_get_max_voices(void)
{
	return tsf_atomic_load_int(&g_max_voices);
}
int tsf_music_get_rb_fill(void)
{
	return (int) pcm_ring_available(&g_rb);
}
int tsf_music_get_rb_capacity(void)
{
	return PCM_RING_SAMPLES;
}
float tsf_music_get_gain_db(void)
{
	return tsf_atomic_load_float(&g_gain_db);
}
float tsf_music_get_source_gain_db(void)
{
	return tsf_atomic_load_float(&g_source_gain_db);
}
void tsf_music_set_gain_db(float db)
{
	struct tsf_tuning_command command = { TSF_TUNING_GAIN };
	if (!isfinite(db))
		return;
	command.value.real_value = db;
	tsf_submit_tuning_command(command);
}
void tsf_music_set_max_voices(int n)
{
	struct tsf_tuning_command command = { TSF_TUNING_VOICES };
	if (n < 8) n = 8;
	if (n > 256) n = 256;
	command.value.int_value = n;
	tsf_submit_tuning_command(command);
}
#endif

int music_get_fm_active(void)
{
	return tsf_atomic_load_int(&g_renderer_snapshot);
}
