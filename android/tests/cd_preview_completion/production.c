/* Real source reader/resampler/pthread/callback/public controls. Only the
 * OpenSL device endpoint is controlled, with the real two-buffer FIFO contract
 */
#include "../../app/src/main/cpp/shared/cd_preview.c"
#include "midi_preview.h"
#include <math.h>

struct preview_output *midi_tail_output(void);
int publish_midi_tail(void);
int midi_tail_position(void);
#include <time.h>

static const short *queued[PREVIEW_BUFFER_COUNT];
static int queue_head, queue_count, audible_samples;
static short expected_value;
static int reject_enqueue;

static void require(int condition, const char *message)
{
	if (!condition) {
		fprintf(stderr, "FAIL: %s\n", message);
		exit(1);
	}
}

static SLresult enqueue(SLAndroidSimpleBufferQueueItf self, const void *buffer, SLuint32 size)
{
	(void) self;
	require(size == sizeof(s_output.buffers[0]), "fixed stereo OpenSL buffer size");
	if (reject_enqueue) return SL_RESULT_BUFFER_INSUFFICIENT;
	require(queue_count < PREVIEW_BUFFER_COUNT, "OpenSL FIFO capacity");
	queued[(queue_head + queue_count) % PREVIEW_BUFFER_COUNT] = buffer;
	++queue_count;
	return SL_RESULT_SUCCESS;
}

static SLresult clear_queue(SLAndroidSimpleBufferQueueItf self)
{
	(void) self;
	queue_head = queue_count = 0;
	return SL_RESULT_SUCCESS;
}

static SLresult set_play_state(SLPlayItf self, SLuint32 state)
{
	(void) self;
	if (state == SL_PLAYSTATE_STOPPED) queue_head = queue_count = 0;
	return SL_RESULT_SUCCESS;
}

static void destroy_player(SLObjectItf self)
{
	(void) self;
	queue_head = queue_count = 0;
}

static const struct SLAndroidSimpleBufferQueueItf_ queue_table = { .Enqueue = enqueue, .Clear = clear_queue };
static const struct SLAndroidSimpleBufferQueueItf_ *const queue_interface = &queue_table;
static const struct SLPlayItf_ play_table = { .SetPlayState = set_play_state };
static const struct SLPlayItf_ *const play_interface = &play_table;
static const struct SLObjectItf_ object_table = { .Destroy = destroy_player };
static const struct SLObjectItf_ *const object_interface = &object_table;

static void prime_queue(struct preview_output *output)
{
	output->device.queue = &queue_interface;
	output->device.play = &play_interface;
	output->device.player = &object_interface;
	output->volume = 1;
	__atomic_store_n(&output->state, PREVIEW_PLAYING, __ATOMIC_RELEASE);
	require(preview_output_seek(output, 0), "prime production output");
}

/* Complete the oldest buffer before calling the actual registered callback */
static void consume_device_buffer(struct preview_output *output)
{
	require(queue_count == PREVIEW_BUFFER_COUNT, "two live OpenSL buffers");
	const short *samples = queued[queue_head];
	int zero_seen = 0;
	for (int i = 0; i < PREVIEW_BUFFER_FRAMES * 2; ++i) {
		if (samples[i]) {
			require(!zero_seen && samples[i] == expected_value,
			        "exact ordered preview samples without stale generation");
			++audible_samples;
		} else {
			zero_seen = 1;
		}
	}
	queue_head = (queue_head + 1) % PREVIEW_BUFFER_COUNT;
	--queue_count;
	preview_output_callback(output->device.queue, output);
}

static long long monotonic_ms(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (long long) now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void wait_for_audio(void)
{
	long long started = monotonic_ms();
	while (!pcm_ring_available(&s_output.ring)) {
		require(monotonic_ms() - started < 5000, "producer publishes preview audio");
		usleep(1000);
	}
}

static FILE *write_fixture(int sectors, short value)
{
	FILE *file = fopen("preview-tail.bin", "w+b");
	require(file != NULL, "create valid preview audio fixture");
	short sector[CUE_SECTOR_SIZE / sizeof(short)];
	for (int i = 0; i < CUE_SECTOR_SIZE / (int) sizeof(short); ++i) sector[i] = value;
	for (int i = 0; i < sectors; ++i)
		require(fwrite(sector, sizeof(sector), 1, file) == 1, "write complete CD sector");
	require(fflush(file) == 0, "flush fixture");
	return file;
}

static int prepare(int sectors, int rate, short value)
{
	expected_value = value;
	audible_samples = 0;
	s_track_file = write_fixture(sectors, value);
	s_start_sector = s_read_sector = 0;
	s_track_end = sectors;
	s_output_rate = rate;
	cd_pcm_reset(&s_pcm);
	prime_queue(&s_output);
	require(pthread_create(&s_output.thread, NULL, render_thread_func, NULL) == 0, "start actual preview pthread");
	s_output.thread_created = 1;
	wait_for_audio();
	return (int) ceil(sectors * CD_FRAMES_PER_SECTOR * (double) rate / CD_SAMPLE_RATE) * 2;
}

static void drain(int expected)
{
	long long started = monotonic_ms();
	while (cd_preview_get_state(NULL, NULL) != CDP_STOPPED) {
		require(audible_samples <= expected, "no duplicated preview samples");
		consume_device_buffer(&s_output);
		if (audible_samples < expected)
			require(cd_preview_get_state(NULL, NULL) == CDP_PLAYING,
			        "state stays playing through ring and device-queue drain");
		require(monotonic_ms() - started < 10000, "preview must finish after audible tail");
		usleep(100);
	}
	require(audible_samples == expected, "stopped only after final device buffer consumption");
	require(pcm_ring_available(&s_output.ring) == 0, "no stranded preview ring samples");
}

static void stop_and_check(void)
{
	cd_preview_stop();
	require(!s_output.thread_created && !s_track_file && !s_output.device.player,
	        "public stop releases producer, file and device");
	require(queue_count == 0 && pcm_ring_available(&s_output.ring) == 0,
	        "stop discards both queued output domains");
	int position, duration;
	require(cd_preview_get_state(&position, &duration) == CDP_STOPPED, "explicit stopped state");
	require(position == 0 && duration == 0, "explicit stop clears timing for the old disc");
}

static struct preview_output *queue_midi_tail(void)
{
	struct preview_output *output = midi_tail_output();
	prime_queue(output);
	expected_value = 1234;
	audible_samples = 0;
	require(publish_midi_tail() == 240, "synthetic five-millisecond MIDI timeline");
	require(midi_preview_get_state(NULL, NULL) == MDP_PLAYING, "MIDI renderer EOF leaves queued samples playing");
	require(midi_tail_position() == 0, "lookahead does not advance the playback position");
	consume_device_buffer(output);
	require(pcm_ring_available(&output->ring) == 0 && midi_tail_position() == 0, "tail submitted to OpenSL");
	require(midi_preview_get_state(NULL, NULL) == MDP_PLAYING, "MIDI state survives ring drain");
	consume_device_buffer(output);
	require(audible_samples == 0 && midi_preview_get_state(NULL, NULL) == MDP_PLAYING, "initial silence is not completion");
	return output;
}

static void check_midi_tail(void)
{
	struct preview_output *output = queue_midi_tail();
	consume_device_buffer(output);
	require(audible_samples == 480, "MIDI plays every sample once");
	require(midi_tail_position() == 5, "position reflects the final buffer immediately");
	require(midi_preview_get_state(NULL, NULL) == MDP_STOPPED, "MIDI stops at device completion");
	midi_preview_pause();
	midi_preview_resume();
	require(midi_preview_get_state(NULL, NULL) == MDP_STOPPED, "MIDI controls cannot revive a finished track");
	consume_device_buffer(output);
	require(queue_count == PREVIEW_BUFFER_COUNT - 1, "finished output does not keep re-enqueuing silence");
	preview_output_stop(output);
}

/* Hold back the renderer after it publishes EOF. A UI seek can still arrive
 * between submission and playback of the last buffer */
static void check_midi_seek_while_draining(void)
{
	struct preview_output *output = queue_midi_tail();
	require(midi_preview_seek(0.5f), "seek accepted before the last buffer plays");
	consume_device_buffer(output);
	require(audible_samples == 480, "last buffer reached the device");
	require(midi_preview_get_state(NULL, NULL) == MDP_PLAYING && midi_tail_position() == 2,
	        "device drain must leave an accepted seek for the renderer");
	preview_output_stop(output);
}

static void check_control_during_drain(void)
{
	struct preview_output *output = queue_midi_tail();
	pthread_mutex_lock(&output->control_mutex);
	consume_device_buffer(output);
	pthread_mutex_unlock(&output->control_mutex);
	require(audible_samples == 480 && midi_preview_get_state(NULL, NULL) == MDP_PLAYING,
	        "a busy control defers completion without blocking the callback");
	consume_device_buffer(output);
	require(audible_samples == 480 && midi_preview_get_state(NULL, NULL) == MDP_STOPPED,
	        "completion retries on the next buffer without duplicating audio");
	preview_output_stop(output);
}

static void check_multifile(int use_fd)
{
	const char *paths[] = { "preview-data.bin", "preview-tail.bin" };
	FILE *data = fopen(paths[0], "w+b");
	FILE *audio = write_fixture(1, 1234);
	require(data && !fseek(data, CUE_SECTOR_SIZE - 1, SEEK_SET) && fputc(0, data) == 0 && !fflush(data), "create data BIN");
	FILE *cue = fopen("preview-tail.cue", "w");
	require(cue != NULL, "create multi-file CUE");
	fputs("FILE \"preview-data.bin\" BINARY\n  TRACK 01 MODE1/2352\n    INDEX 01 00:00:00\n"
	      "FILE \"preview-tail.bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n",
	      cue);
	require(!fclose(cue), "close multi-file CUE");
	int fds[] = { fileno(data), fileno(audio) };
	require(!cd_preview_start_multi(paths, 1, "preview-tail.cue", 1, 44100), "missing second BIN rejected");
	require(!s_track_file && !s_output.thread_created, "failed setup releases the selected track");
	int started = use_fd ? cd_preview_start_multi_fd(fds, 2, "preview-tail.cue", 1, 44100)
	                     : cd_preview_start_multi(paths, 2, "preview-tail.cue", 1, 44100);
	require(started, "multi-file preview selects first audio track after data");
	require(fclose(data) == 0 && fclose(audio) == 0, "caller retains ownership of descriptors");
	long long start = monotonic_ms();
	while (cd_preview_get_state(NULL, NULL) != CDP_STOPPED) {
		require(monotonic_ms() - start < 10000, "multi-file preview drains");
		usleep(1000);
	}
	require(preview_output_frames(&s_output) == 588, "complete multi-file output");
	cd_preview_stop();
	require(!remove(paths[0]) && !remove(paths[1]), "remove multi-file BIN fixtures");
}

/* A signed stereo ramp makes repeats, swaps and skips visible across a refill */
static void check_stereo_timing(void)
{
	enum { sectors = 17,
		   frames = sectors * CD_FRAMES_PER_SECTOR };
	static const int rates[] = { 16000, 32768, 44100, 48000, 96000 };
	FILE *file = fopen("preview-tail.bin", "w+b");
	require(file != NULL, "create stereo timing fixture");
	for (int i = 0; i < frames; ++i) {
		short left = (short) (2 * i - 12000);
		short pair[] = { left, (short) -left };
		require(fwrite(pair, sizeof(pair), 1, file) == 1, "write stereo ramp");
	}
	require(!fflush(file), "flush stereo ramp");
	s_track_file = file;
	for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); ++i) {
		int rate = rates[i];
		int finished = 0;
		int written = 0;
		s_read_sector = 0;
		s_track_end = sectors;
		s_output_rate = rate;
		cd_pcm_reset(&s_pcm);
		while (!finished) {
			short out[257 * 2];
			int count = render_cd_frames(out, 257, &finished);
			require(finished || count == 257, "render block before end of track");
			for (int j = 0; j < count; ++j, ++written) {
				int position = (int) (2LL * written * CD_SAMPLE_RATE / rate);
				if (position > 2 * (frames - 1)) position = 2 * (frames - 1);
				require(out[2 * j] == position - 12000 && out[2 * j + 1] == 12000 - position,
				        "interpolation keeps exact stereo position across refills");
			}
		}
		require(written == (frames * rate + CD_SAMPLE_RATE - 1) / CD_SAMPLE_RATE,
		        "all stereo frames are rendered at the output rate");
	}
	fclose(file);
	s_track_file = NULL;
}

int run_cd_preview_completion(const char *trace_path)
{
	static const char *names[] = { "short", "full-chunk", "equal-ring", "longer-ring", "pause", "stop-queued", "replace-queued", "seek-after-eof", "seek-after-completion" };
	FILE *trace = fopen(trace_path, "w");
	require(trace != NULL, "open trace");
	check_stereo_timing();
	fputs("[\n", trace);
	for (int scenario = 0; scenario < 9; ++scenario) {
		int sectors = scenario == 1 ? 4 : scenario == 2 ? 300
		                              : scenario == 3   ? 301
		                                                : 1;
		int rate = scenario == 1 ? 38400 : scenario == 2 || scenario == 3 ? 32768
		                                                                  : 44100;
		int expected = prepare(sectors, rate, 1234);
		require(cd_preview_get_state(NULL, NULL) == CDP_PLAYING,
		        "source EOF must not report stopped with queued ring audio");
		if (scenario >= 4 && scenario <= 7) {
			/* The first callback submits the complete short tail to OpenSL */
			consume_device_buffer(&s_output);
			require(pcm_ring_available(&s_output.ring) == 0 && audible_samples == 0,
			        "tail queued in device but not consumed");
			require(cd_preview_get_state(NULL, NULL) == CDP_PLAYING,
			        "ring empty is not device completion");
		}
		if (scenario == 4) {
			cd_preview_pause();
			require(cd_preview_get_state(NULL, NULL) == CDP_PAUSED, "paused preview state");
			unsigned int queued = pcm_ring_available(&s_output.ring);
			consume_device_buffer(&s_output);
			consume_device_buffer(&s_output);
			require(pcm_ring_available(&s_output.ring) == queued, "pause preserves ring");
			require(cd_preview_get_state(NULL, NULL) == CDP_PAUSED, "paused tail does not complete state");
			cd_preview_resume();
		}
		if (scenario == 5) {
			stop_and_check();
			require(audible_samples == 0, "explicit stop discards pending tail");
		} else {
			if (scenario == 6) {
				stop_and_check();
				expected = prepare(1, 44100, 2345);
			}
			if (scenario == 7) {
				require(cd_preview_seek(0) == 1, "seek remains usable while EOF drains");
				require(cd_preview_get_state(NULL, NULL) == CDP_PLAYING, "seek clears EOF/completion");
				wait_for_audio();
			}
			drain(expected);
			if (scenario == 8)
				require(cd_preview_seek(0) == 0, "completed preview retains stopped seek policy");
			stop_and_check();
		}
		fprintf(trace, "%s  {\"scenario\":\"%s\",\"audible_samples\":%d}",
		        scenario ? ",\n" : "", names[scenario], audible_samples);
		require(remove("preview-tail.bin") == 0, "remove ordinary fixture");
	}
	cd_preview_pause();
	require(cd_preview_get_state(NULL, NULL) == CDP_STOPPED && !cd_preview_seek(0), "pause cannot revive a stopped preview");
	cd_preview_resume();
	require(cd_preview_get_state(NULL, NULL) == CDP_STOPPED, "resume cannot revive a stopped preview");
	fputs(",\n  {\"scenario\":\"controls-after-stop\"}", trace);

	prepare(1, 44100, 1234);
	reject_enqueue = 1;
	consume_device_buffer(&s_output);
	reject_enqueue = 0;
	require(cd_preview_get_state(NULL, NULL) == CDP_STOPPED, "runtime enqueue failure stops playback");
	stop_and_check();
	require(!remove("preview-tail.bin"), "remove simulated failure fixture");
	fputs(",\n  {\"scenario\":\"failed-enqueue\"}", trace);

	check_midi_tail();
	fputs(",\n  {\"scenario\":\"midi-tail\",\"audible_samples\":480}", trace);
	check_midi_seek_while_draining();
	fputs(",\n  {\"scenario\":\"midi-seek-while-draining\"}", trace);
	check_control_during_drain();
	fputs(",\n  {\"scenario\":\"busy-control-at-end\"}", trace);
	/* End-to-end valid BIN/CUE parsing and real platform OpenSL callbacks */
	FILE *cue = fopen("preview-tail.cue", "w");
	require(cue != NULL, "create valid CUE");
	fputs("FILE \"preview-tail.bin\" BINARY\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n", cue);
	require(fclose(cue) == 0, "save valid CUE");
	for (int full = 0; full < 2; ++full) {
		FILE *file = write_fixture(full ? 4 : 1, 1234);
		require(fclose(file) == 0, "close seed before public start");
		require(cd_preview_start("preview-tail.bin", "preview-tail.cue", 1,
		                         full ? 38400 : 44100),
		        "public preview with real OpenSL");
		require(cd_preview_get_state(NULL, NULL) == CDP_PLAYING, "real preview initially playing");
		long long started = monotonic_ms();
		while (cd_preview_get_state(NULL, NULL) != CDP_STOPPED) {
			require(monotonic_ms() - started < 10000, "real OpenSL consumes final preview buffer");
			usleep(1000);
		}
		long long frames = preview_output_frames(&s_output);
		require(frames == (full ? 2048 : 588), "real output receives complete valid track");
		int position, duration;
		cd_preview_get_state(&position, &duration);
		require(duration == (full ? 53 : 13) && position == duration,
		        "natural completion keeps the final time available");
		require(pcm_ring_available(&s_output.ring) == 0, "real output leaves no ring tail");
		for (int i = 0; i < PREVIEW_BUFFER_COUNT; ++i)
			require(s_output.queued_frames[i] == 0, "real output has consumed each audio buffer");
		fprintf(trace, ",\n  {\"scenario\":\"real-opensl-%s\",\"output_frames\":%lld}",
		        full ? "full-chunk" : "short", frames);
		cd_preview_stop();
		require(!s_output.device.player && !s_output.thread_created && !s_track_file, "real preview stop releases resources");
		require(remove("preview-tail.bin") == 0, "remove real preview fixture");
	}
	check_multifile(0);
	check_multifile(1);
	fputs(",\n  {\"scenario\":\"multi-path\"},\n  {\"scenario\":\"multi-fd\"}", trace);
	require(remove("preview-tail.cue") == 0, "remove CUE fixture");
	fputs("\n]\n", trace);
	require(fclose(trace) == 0, "save trace");
	puts("PASS: 18 actual production CD and MIDI preview completion cases");
	return 0;
}
