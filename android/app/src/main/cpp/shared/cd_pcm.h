#ifndef DXX_CD_PCM_H
#define DXX_CD_PCM_H

#include <string.h>

#include "../extract/cue_parser.h"

#define CD_SAMPLE_RATE       44100
#define CD_FRAMES_PER_SECTOR (CUE_SECTOR_SIZE / 4)
#define CD_PCM_CAPACITY      (CD_FRAMES_PER_SECTOR * 16)

/* Each playback thread owns its decoded stereo frames and interpolation state */
struct cd_pcm {
	short samples[CD_PCM_CAPACITY * 2];
	int frames;
	int position;
	unsigned phase; /* Fractional source position, in units of 1 / output_rate */
};

static inline void cd_pcm_reset(struct cd_pcm *pcm)
{
	pcm->frames = 0;
	pcm->position = 0;
	pcm->phase = 0;
}

static inline void cd_pcm_compact(struct cd_pcm *pcm)
{
	/* A downsampling step may already have skipped frames in the next block */
	if (pcm->position >= pcm->frames) {
		pcm->position -= pcm->frames;
		pcm->frames = 0;
	} else if (pcm->position) {
		pcm->frames -= pcm->position;
		memmove(pcm->samples, pcm->samples + 2 * pcm->position,
		        2 * pcm->frames * sizeof(short));
		pcm->position = 0;
	}
}

static inline int cd_pcm_has_space(const struct cd_pcm *pcm)
{
	return pcm->frames + CD_FRAMES_PER_SECTOR <= CD_PCM_CAPACITY;
}

static inline void cd_pcm_append(struct cd_pcm *pcm, const unsigned char *raw)
{
	short *dst = pcm->samples + 2 * pcm->frames;
	for (int i = 0; i < CUE_SECTOR_SIZE; i += 2)
		*dst++ = (short) (raw[i] | (raw[i + 1] << 8));
	pcm->frames += CD_FRAMES_PER_SECTOR;
}

/* Refill before interpolating the last buffered frame. At the end of the
 * track, hold the final sample for its full duration */
static inline int cd_pcm_needs_input(const struct cd_pcm *pcm)
{
	return pcm->position + 1 >= pcm->frames;
}

static inline void cd_pcm_emit(struct cd_pcm *pcm, short *out, unsigned output_rate)
{
	const short *current = pcm->samples + 2 * pcm->position;
	const short *next = cd_pcm_needs_input(pcm) ? current : current + 2;
	double fraction = (double) pcm->phase / output_rate;
	for (int i = 0; i < 2; ++i)
		out[i] = (short) (current[i] + (int) ((next[i] - current[i]) * fraction));

	/* An integer phase keeps the same timing across sector and buffer boundaries */
	pcm->phase += CD_SAMPLE_RATE;
	pcm->position += (int) (pcm->phase / output_rate);
	pcm->phase %= output_rate;
}

#endif
