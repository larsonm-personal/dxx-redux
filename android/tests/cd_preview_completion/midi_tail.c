/* A finite synthetic timeline exercises the real preview renderer without a
 * soundfont, a song or a physical audio device */
#include "../../app/src/main/cpp/shared/midi_preview.c"

static unsigned int event_time(const void *event)
{
	(void) event;
	return 0;
}

static const void *no_event(const void *event)
{
	(void) event;
	return NULL;
}

static void no_dispatch(void *context, const void *event)
{
	(void) context;
	(void) event;
	abort();
}

static void fill_samples(void *context, short *out, int frames)
{
	(void) context;
	for (int i = 0; i < frames * 2; ++i) out[i] = 1234;
}

struct preview_output *midi_tail_output(void)
{
	return &s_output;
}

int publish_midi_tail(void)
{
	const struct midi_seek_timeline_ops ops = { event_time, no_event, no_dispatch, fill_samples };
	midi_seek_timeline_init(&s_timeline, NULL, 48000, 2, NULL, &ops);
	if (!midi_seek_timeline_set_range(&s_timeline, NULL, 0, 5)) return 0;
	s_output_rate = 48000;
	s_duration_ms = 5;
	short samples[2048 * 2];
	return render_midi_frames(samples, 2048);
}

int midi_tail_position(void)
{
	int position;
	midi_preview_get_state(&position, NULL);
	return position;
}
