/* Stereo OpenSL ES output for the standalone CD and MIDI previews */
#include "preview_output.h"

#include <android/log.h>
#include <string.h>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, output->tag, __VA_ARGS__)

static void mark_stopped(struct preview_output *output)
{
	__atomic_store_n(&output->state, PREVIEW_STOPPED, __ATOMIC_RELEASE);
}

void preview_output_set_paused(struct preview_output *output, int paused)
{
	/* A pause or resume racing with completion must never revive the player */
	int from = paused ? PREVIEW_PLAYING : PREVIEW_PAUSED;
	int to = paused ? PREVIEW_PAUSED : PREVIEW_PLAYING;
	__atomic_compare_exchange_n(&output->state, &from, to, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

void preview_output_publish(struct preview_output *output, const short *samples, int frames, int end)
{
	if (frames > 0)
		pcm_ring_write(&output->ring, samples, frames * 2);
	/* The consumer must observe the final write before it sees EOF */
	if (end)
		__atomic_store_n(&output->source_finished, 1, __ATOMIC_RELEASE);
}

static void finish_if_drained(struct preview_output *output)
{
	if (!preview_output_draining(output) || pcm_ring_available(&output->ring)) return;
	for (int i = 0; i < PREVIEW_BUFFER_COUNT; ++i)
		if (output->queued_frames[i]) return;

	/* A seek can arrive after EOF but before the device plays the last
	 * buffer. Never wait on the UI here. A silent buffer is already queued,
	 * so its callback can retry completion if a control is in progress */
	if (pthread_mutex_trylock(&output->control_mutex) != 0) return;
	if (__atomic_load_n(&output->seek_target_ms, __ATOMIC_ACQUIRE) < 0) {
		int playing = PREVIEW_PLAYING;
		__atomic_compare_exchange_n(&output->state, &playing, PREVIEW_STOPPED, 0,
		                            __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
	}
	pthread_mutex_unlock(&output->control_mutex);
}

void preview_output_callback(SLAndroidSimpleBufferQueueItf queue, void *context)
{
	struct preview_output *output = context;
	/* Only a seek holds this lock. It replaces the entire queue, including
	 * the buffer that triggered this callback */
	if (pthread_mutex_trylock(&output->queue_mutex) != 0) return;
	if (preview_output_state(output) == PREVIEW_STOPPED) {
		pthread_mutex_unlock(&output->queue_mutex);
		return;
	}

	const int index = output->next;
	short *buffer = output->buffers[index];
	const int count = PREVIEW_BUFFER_FRAMES * 2;
	int got = 0;
	/* OpenSL has now consumed this slot. Count played frames, not lookahead */
	if (output->queued_frames[index])
		__atomic_fetch_add(&output->played_frames, output->queued_frames[index], __ATOMIC_RELAXED);
	if (preview_output_state(output) == PREVIEW_PLAYING) {
		got = pcm_ring_read(&output->ring, buffer, count);
		if (output->volume < 0.99f)
			for (int i = 0; i < got; ++i)
				buffer[i] = (short) (buffer[i] * output->volume);
		if (output->report_samples)
			output->report_samples(buffer, got);
	}
	memset(buffer + got, 0, (count - got) * sizeof(short));

	SLresult r = (*queue)->Enqueue(queue, buffer, sizeof(output->buffers[index]));
	if (r != SL_RESULT_SUCCESS) {
		LOGE("Re-enqueue preview buffer: %d", (int) r);
		mark_stopped(output);
	} else {
		output->queued_frames[index] = got / 2;
		output->next = (index + 1) % PREVIEW_BUFFER_COUNT;
		finish_if_drained(output);
	}
	pthread_mutex_unlock(&output->queue_mutex);
}

/* The device is paused or has not started yet. Both queue slots must
 * contain silence before playback can start or resume */
static int prime_queue(struct preview_output *output, SLAndroidSimpleBufferQueueItf queue,
                       long long frame)
{
	pcm_ring_reset(&output->ring);
	__atomic_store_n(&output->source_finished, 0, __ATOMIC_RELEASE);
	__atomic_store_n(&output->played_frames, frame, __ATOMIC_RELAXED);
	output->next = 0;
	memset(output->queued_frames, 0, sizeof(output->queued_frames));
	memset(output->buffers, 0, sizeof(output->buffers));
	for (int i = 0; i < PREVIEW_BUFFER_COUNT; ++i) {
		SLresult r = (*queue)->Enqueue(queue, output->buffers[i], sizeof(output->buffers[i]));
		if (r != SL_RESULT_SUCCESS) {
			LOGE("Enqueue initial buffer %d: %d", i, (int) r);
			return 0;
		}
	}
	return 1;
}

int preview_output_seek(struct preview_output *output, long long frame)
{
	SLPlayItf play = output->device.play;
	SLAndroidSimpleBufferQueueItf queue = output->device.queue;
	if (!play || !queue) return 0;

	pthread_mutex_lock(&output->queue_mutex);
	if (preview_output_state(output) == PREVIEW_STOPPED) {
		pthread_mutex_unlock(&output->queue_mutex);
		return 0;
	}
	SLresult r = (*play)->SetPlayState(play, SL_PLAYSTATE_PAUSED);
	if (r == SL_RESULT_SUCCESS) r = (*queue)->Clear(queue);
	int ready = r == SL_RESULT_SUCCESS && prime_queue(output, queue, frame);
	pthread_mutex_unlock(&output->queue_mutex);

	if (ready) r = (*play)->SetPlayState(play, SL_PLAYSTATE_PLAYING);
	if (r != SL_RESULT_SUCCESS) LOGE("Seek preview queue: %d", (int) r);
	if (!ready || r != SL_RESULT_SUCCESS) {
		mark_stopped(output);
		return 0;
	}
	return 1;
}

static void destroy_device(struct preview_device *device)
{
	if (device->player) (*device->player)->Destroy(device->player);
	if (device->mix) (*device->mix)->Destroy(device->mix);
	if (device->engine) (*device->engine)->Destroy(device->engine);
	*device = (struct preview_device) { 0 };
}

void preview_output_stop(struct preview_output *output)
{
	mark_stopped(output);
	if (output->thread_created) {
		pthread_join(output->thread, NULL);
		output->thread_created = 0;
	}
	SLPlayItf play = output->device.play;
	if (play) {
		SLresult r = (*play)->SetPlayState(play, SL_PLAYSTATE_STOPPED);
		if (r != SL_RESULT_SUCCESS) LOGE("Stop audio player: %d", (int) r);
	}
	destroy_device(&output->device);
	pcm_ring_reset(&output->ring);
	__atomic_store_n(&output->played_frames, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&output->seek_target_ms, -1, __ATOMIC_RELEASE);
	__atomic_store_n(&output->source_finished, 0, __ATOMIC_RELEASE);
}

int preview_output_start(struct preview_output *output, int rate, void *(*render)(void *) )
{
	struct preview_device device = { 0 };
	SLEngineItf engine = NULL;
	SLresult r = slCreateEngine(&device.engine, 0, NULL, 0, NULL, NULL);
	if (r != SL_RESULT_SUCCESS || !device.engine) {
		LOGE("slCreateEngine: %d", (int) r);
		goto fail;
	}
	r = (*device.engine)->Realize(device.engine, SL_BOOLEAN_FALSE);
	if (r != SL_RESULT_SUCCESS) {
		LOGE("Realize engine: %d", (int) r);
		goto fail;
	}
	r = (*device.engine)->GetInterface(device.engine, SL_IID_ENGINE, &engine);
	if (r != SL_RESULT_SUCCESS || !engine) {
		LOGE("Get engine interface: %d", (int) r);
		goto fail;
	}

	r = (*engine)->CreateOutputMix(engine, &device.mix, 0, NULL, NULL);
	if (r != SL_RESULT_SUCCESS || !device.mix) {
		LOGE("CreateOutputMix: %d", (int) r);
		goto fail;
	}
	r = (*device.mix)->Realize(device.mix, SL_BOOLEAN_FALSE);
	if (r != SL_RESULT_SUCCESS) {
		LOGE("Realize output mix: %d", (int) r);
		goto fail;
	}

	SLDataLocator_AndroidSimpleBufferQueue loc_bq = {
		SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, PREVIEW_BUFFER_COUNT
	};
	SLDataFormat_PCM fmt = {
		SL_DATAFORMAT_PCM, 2,
		(SLuint32) (rate * 1000u),
		SL_PCMSAMPLEFORMAT_FIXED_16, SL_PCMSAMPLEFORMAT_FIXED_16,
		SL_SPEAKER_FRONT_LEFT | SL_SPEAKER_FRONT_RIGHT,
		SL_BYTEORDER_LITTLEENDIAN
	};
	SLDataSource src = { &loc_bq, &fmt };
	SLDataLocator_OutputMix loc_out = { SL_DATALOCATOR_OUTPUTMIX, device.mix };
	SLDataSink snk = { &loc_out, NULL };

	const SLInterfaceID ids[1] = { SL_IID_BUFFERQUEUE };
	const SLboolean req[1] = { SL_BOOLEAN_TRUE };

	r = (*engine)->CreateAudioPlayer(engine, &device.player,
	                                 &src, &snk, 1, ids, req);
	if (r != SL_RESULT_SUCCESS || !device.player) {
		LOGE("CreateAudioPlayer: %d", (int) r);
		goto fail;
	}
	r = (*device.player)->Realize(device.player, SL_BOOLEAN_FALSE);
	if (r != SL_RESULT_SUCCESS) {
		LOGE("Realize audio player: %d", (int) r);
		goto fail;
	}
	r = (*device.player)->GetInterface(device.player, SL_IID_PLAY, &device.play);
	if (r != SL_RESULT_SUCCESS || !device.play) {
		LOGE("Get play interface: %d", (int) r);
		goto fail;
	}
	r = (*device.player)->GetInterface(device.player, SL_IID_BUFFERQUEUE, &device.queue);
	if (r != SL_RESULT_SUCCESS || !device.queue) {
		LOGE("Get buffer queue interface: %d", (int) r);
		goto fail;
	}
	r = (*device.queue)->RegisterCallback(device.queue, preview_output_callback, output);
	if (r != SL_RESULT_SUCCESS) {
		LOGE("Register buffer queue callback: %d", (int) r);
		goto fail;
	}

	if (!prime_queue(output, device.queue, 0)) goto fail;
	__atomic_store_n(&output->state, PREVIEW_PLAYING, __ATOMIC_RELEASE);
	r = (*device.play)->SetPlayState(device.play, SL_PLAYSTATE_PLAYING);
	if (r != SL_RESULT_SUCCESS) {
		LOGE("Start audio player: %d", (int) r);
		goto fail;
	}

	/* The callback only needs the queue argument. Publish handles to the
	 * decoder thread once the whole device is ready */
	output->device = device;
	if (pthread_create(&output->thread, NULL, render, NULL) != 0) {
		LOGE("Failed to create preview render thread");
		preview_output_stop(output);
		return 0;
	}
	output->thread_created = 1;
	__android_log_print(ANDROID_LOG_INFO, output->tag, "OpenSL ES ready: %d Hz stereo, %d frames/buf",
	                    rate, PREVIEW_BUFFER_FRAMES);
	return 1;

fail:
	mark_stopped(output);
	destroy_device(&device);
	return 0;
}
