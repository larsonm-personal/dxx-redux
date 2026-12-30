/*
 * Standalone CUE sheet parser for BIN/CUE disc images.
 *
 * Handles single-FILE and multi-FILE CUE sheets.  Multi-FILE sheets
 * have separate BIN files per track (common for rips where each track
 * is a separate .bin).  Sector offsets are relative to the parent BIN
 * file — callers must map file_index → file handle for I/O.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>

#include "cue_parser.h"

#ifdef _MSC_VER
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

#ifdef ANDROID
#include <android/log.h>
#define CUE_LOG(...) __android_log_print(ANDROID_LOG_INFO, "CueParser", __VA_ARGS__)
#else
#define CUE_LOG(...) ((void) 0)
#endif

int cue_msf_to_sector(const char *msf)
{
	const unsigned char *p = (const unsigned char *) msf;
	unsigned long long component[3] = { 0, 0, 0 };
	int i;
	long long sector;

	if (!p) return -1;
	for (i = 0; i < 3; i++) {
		if (!isdigit(*p)) return -1;
		do {
			unsigned int digit = (unsigned int) (*p - '0');
			if (component[i] > ((unsigned long long) INT_MAX - digit) / 10)
				return -1;
			component[i] = component[i] * 10 + digit;
			p++;
		} while (isdigit(*p));
		if (i < 2) {
			if (*p++ != ':') return -1;
		} else if (*p != '\0') {
			return -1;
		}
	}
	if (component[1] >= 60 || component[2] >= 75) return -1;
	sector = (long long) component[0] * 60 * 75 +
	         (long long) component[1] * 75 + (long long) component[2];
	return sector <= INT_MAX ? (int) sector : -1;
}

/* Preserve the source length so a filename can never refer to a truncated path */
static size_t copy_quoted(const char *args, char *out, size_t capacity)
{
	const char *first = strchr(args, '"');
	const char *last = first ? strchr(first + 1, '"') : NULL;
	if (!last) return 0;
	size_t length = (size_t) (last - first - 1);
	size_t copied = length < capacity ? length : capacity - 1;
	memcpy(out, first + 1, copied);
	out[copied] = '\0';
	return length;
}

/* TRACK and INDEX both take a decimal number followed by a single token */
static char *numbered_value(char *args, int *number)
{
	char *end;
	long n = strtol(args, &end, 10);
	if (end == args || n < 0 || n > CUE_MAX_TRACKS || (*end != ' ' && *end != '\t'))
		return NULL;
	end += strspn(end, " \t");
	if (!*end) return NULL;
	end[strcspn(end, " \t")] = '\0';
	*number = (int) n;
	return end;
}

static int set_track_format(cue_track_info_t *track, const char *name)
{
	static const struct {
		const char *name;
		int mode, stride, offset;
	} formats[] = {
		{ "AUDIO", CUE_SECTOR_AUDIO, CUE_SECTOR_SIZE, 0 },
		{ "MODE1/2352", CUE_SECTOR_MODE1_2352, CUE_SECTOR_SIZE, 16 },
		{ "MODE1/2048", CUE_SECTOR_MODE1_2048, 2048, 0 },
		{ "MODE2/2352", CUE_SECTOR_MODE2_2352, CUE_SECTOR_SIZE, 24 }
	};
	for (size_t i = 0; i < sizeof(formats) / sizeof(formats[0]); ++i) {
		if (strcasecmp(name, formats[i].name)) continue;
		track->sector_mode = formats[i].mode;
		track->sector_size = formats[i].stride;
		track->user_data_offset = formats[i].offset;
		track->type = track->sector_mode == CUE_SECTOR_AUDIO ? CUE_TRACK_AUDIO : CUE_TRACK_DATA;
		return 1;
	}
	return 0;
}

/* Each FILE appends a contiguous group. Its last track ends at the file size,
 * which the caller may omit on the first pass while discovering filenames */
static int set_track_lengths(cue_disc_t *disc)
{
	for (int i = 0; i < disc->num_tracks; ++i) {
		cue_track_info_t *track = &disc->tracks[i];
		const cue_track_info_t *next = i + 1 < disc->num_tracks ? &disc->tracks[i + 1] : NULL;
		if (track->start_sector < 0) return 0;
		if (next && next->file_index == track->file_index) {
			if (next->sector_size != track->sector_size || next->start_sector <= track->start_sector)
				return 0;
			track->num_sectors = next->start_sector - track->start_sector;
		} else {
			long long bytes = disc->files[track->file_index].file_size;
			if (bytes < 0) continue;
			if (bytes % track->sector_size != 0) return 0;
			long long sectors = bytes / track->sector_size;
			if (sectors > INT_MAX || sectors <= track->start_sector) return 0;
			track->num_sectors = (int) sectors - track->start_sector;
		}
	}
	return 1;
}

int cue_parse(const char *cue_text,
              const long long *bin_sizes, int num_bin_sizes,
              cue_disc_t *out)
{
	const char *p = cue_text;
	cue_track_info_t *track = NULL;
	if (!cue_text || !out) return 0;
	memset(out, 0, sizeof(*out));

	while (*p) {
		char line[512];
		size_t length = strcspn(p, "\r\n");
		size_t copied = length < sizeof(line) ? length : sizeof(line) - 1;
		memcpy(line, p, copied);
		line[copied] = '\0';
		p += length;
		p += strspn(p, "\r\n");

		char *key = line + strspn(line, " \t");
		char *args = key + strcspn(key, " \t");
		if (!*args) continue;
		*args++ = '\0';
		args += strspn(args, " \t");

		if (!strcasecmp(key, "FILE")) {
			if (out->num_files >= CUE_MAX_FILES) goto parse_failure;
			int index = out->num_files++;
			cue_bin_file_t *file = &out->files[index];
			file->file_index = index;
			file->file_size = -1;
			if (bin_sizes && index < num_bin_sizes) {
				if (bin_sizes[index] <= 0) goto parse_failure;
				file->file_size = bin_sizes[index];
			}
			if (copy_quoted(args, file->filename, sizeof(file->filename)) >= sizeof(file->filename))
				goto parse_failure;
			track = NULL;
		} else if (!strcasecmp(key, "TRACK")) {
			int number;
			char *format = numbered_value(args, &number);
			if (!format || !number || !out->num_files || out->num_tracks >= CUE_MAX_TRACKS)
				goto parse_failure;
			track = &out->tracks[out->num_tracks++];
			track->track_num = number;
			track->file_index = out->num_files - 1;
			track->start_sector = -1; /* Waiting for INDEX 01 */
			if (!set_track_format(track, format)) goto parse_failure;
		} else if (track && !strcasecmp(key, "TITLE")) {
			copy_quoted(args, track->title, sizeof(track->title));
		} else if (track && !strcasecmp(key, "INDEX")) {
			int number;
			const char *msf = numbered_value(args, &number);
			if (!msf) goto parse_failure;
			if (number != 1) continue;
			if (track->start_sector >= 0) goto parse_failure;
			track->start_sector = cue_msf_to_sector(msf);
			if (track->start_sector < 0) goto parse_failure;
		}
	}

	if (!set_track_lengths(out)) goto parse_failure;
	CUE_LOG("Parsed %d files, %d tracks", out->num_files, out->num_tracks);
#ifdef ANDROID
	for (int i = 0; i < out->num_tracks; ++i) {
		track = &out->tracks[i];
		CUE_LOG("  Track %d: %s  file=%d  start=%d  len=%d  title='%s'",
		        track->track_num, track->type == CUE_TRACK_AUDIO ? "audio" : "data",
		        track->file_index, track->start_sector, track->num_sectors, track->title);
	}
#endif
	return out->num_tracks;

parse_failure:
	memset(out, 0, sizeof(*out));
	return 0;
}
