/* OpenSL output shared by the launcher previews. Each preview owns a separate
 * player, decoder thread and stereo queue. State values match CDP_* and MDP_* */
#ifndef DXX_PREVIEW_OUTPUT_H
#define DXX_PREVIEW_OUTPUT_H

#include "pcm_ring.h"
#include <pthread.h>
#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>

enum { PREVIEW_BUFFER_COUNT = 2,
	   PREVIEW_BUFFER_FRAMES = 1024 };
enum { PREVIEW_PAUSED = -1,
	   PREVIEW_STOPPED = 0,
	   PREVIEW_PLAYING = 1 };

struct preview_device {
	SLObjectItf engine, mix, player;
	SLPlayItf play;
	SLAndroidSimpleBufferQueueItf queue;
};

struct preview_output {
	const char *tag;
	float volume;
	void (*report_samples)(const short *samples, int count);

	/* UI operations serialize with final completion. The decoder clears an
	 * asynchronous seek after replacing the queue. -1 means no pending seek */
	pthread_mutex_t control_mutex;
	int seek_target_ms;

	struct preview_device device;
	pthread_t thread;
	int thread_created;
	int state;
	struct pcm_ring ring;
	int source_finished;
	long long played_frames;

	/* Only the device callback and a seek touch the live queue */
	pthread_mutex_t queue_mutex;
	short buffers[PREVIEW_BUFFER_COUNT][PREVIEW_BUFFER_FRAMES * 2];
	int queued_frames[PREVIEW_BUFFER_COUNT];
	int next;
};

static inline int preview_output_state(const struct preview_output *output)
{
	return __atomic_load_n(&output->state, __ATOMIC_ACQUIRE);
}

static inline int preview_output_draining(const struct preview_output *output)
{
	return __atomic_load_n(&output->source_finished, __ATOMIC_ACQUIRE);
}

static inline long long preview_output_frames(const struct preview_output *output)
{
	return __atomic_load_n(&output->played_frames, __ATOMIC_RELAXED);
}

static inline int preview_output_position_ms(const struct preview_output *output, int rate, int duration_ms)
{
	long long ms = rate > 0 ? preview_output_frames(output) * 1000 / rate : 0;
	return ms < duration_ms ? (int) ms : duration_ms;
}

/* The caller serializes control operations and stops before replacing a source */
int preview_output_start(struct preview_output *output, int rate, void *(*render)(void *) );
void preview_output_stop(struct preview_output *output);
void preview_output_set_paused(struct preview_output *output, int paused);

/* The decoder owns publication and excludes it during seek */
void preview_output_publish(struct preview_output *output, const short *samples, int frames, int end);
int preview_output_seek(struct preview_output *output, long long frame);
void preview_output_callback(SLAndroidSimpleBufferQueueItf queue, void *context);

#endif
