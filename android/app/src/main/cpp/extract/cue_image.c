/* Local BIN/CUE files used by desktop CD tools and media fixtures */
#include "cue_image.h"
#include "cd_read_contract.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <io.h>
#include <share.h>
static int open_bin(const char *path)
{
	int fd;
	return _sopen_s(&fd, path, _O_RDONLY | _O_BINARY, _SH_DENYNO, 0) == 0 ? fd : -1;
}
#define seek_bin  _lseeki64
#define stat_file _stat64
#define stat_t    struct __stat64
#else
#include <unistd.h>
#define open_bin(path) open(path, O_RDONLY)
#define seek_bin       lseek
#define stat_file      stat
#define stat_t         struct stat
#endif

int cue_sibling_path(char *out, size_t capacity, const char *source, const char *name)
{
	const char *leaf = source;
	size_t prefix, length;
	for (const char *p = source; *p; ++p)
		if (*p == '/' || *p == '\\') leaf = p + 1;
	prefix = (size_t) (leaf - source);
	length = strlen(name);
	if (prefix >= capacity || length >= capacity - prefix)
		return 0;
	memcpy(out, source, prefix);
	memcpy(out + prefix, name, length + 1);
	return 1;
}

static enum cue_image_status parse_image(const char *path, const char *text, cue_disc_t *disc)
{
	long long sizes[CUE_MAX_FILES];
	cue_disc_t declared;

	/* Establish the file order before resolving the length of each final track */
	if (cue_parse(text, NULL, 0, &declared) <= 0) {
		fprintf(stderr, "ERROR: Failed to parse CUE file: %s\n", path);
		return CUE_IMAGE_ERROR;
	}
	for (int i = 0; i < declared.num_files; ++i) {
		char bin[1024];
		stat_t info;
		if (!cue_sibling_path(bin, sizeof(bin), path, declared.files[i].filename)) {
			fprintf(stderr, "ERROR: BIN path too long for CUE: %s\n", path);
			return CUE_IMAGE_ERROR;
		}
		if (stat_file(bin, &info) != 0 || info.st_size < 0) {
			fprintf(stderr, "ERROR: Cannot stat BIN file: %s\n", bin);
			return CUE_IMAGE_ERROR;
		}
		sizes[i] = info.st_size;
	}
	if (cue_parse(text, sizes, declared.num_files, disc) <= 0) {
		fprintf(stderr, "ERROR: CUE track geometry exceeds its source files: %s\n", path);
		*disc = declared;
		return CUE_IMAGE_INVALID_SPAN;
	}
	return CUE_IMAGE_OK;
}

enum cue_image_status cue_image_load(const char *path, cue_disc_t *disc)
{
	char *text;
	enum cue_image_status status;
	if (!cd_read_file_exact(path, CD_CUE_MAX_BYTES, &text, NULL)) {
		fprintf(stderr, "ERROR: Cannot read complete CUE file: %s\n", path);
		return CUE_IMAGE_ERROR;
	}
	status = parse_image(path, text, disc);
	free(text);
	return status;
}

const char *cue_image_open_track(const char *path, const cue_disc_t *disc,
                                 const cue_track_info_t *track, int *fd)
{
	char bin[1024];
	long long offset;
	const cue_bin_file_t *file;
	*fd = -1;
	if (track->file_index < 0 || track->file_index >= disc->num_files)
		return "invalid track span";
	file = &disc->files[track->file_index];
	if (!cd_track_span_with_stride(track->start_sector, track->num_sectors,
	                               track->sector_size, file->file_size, &offset, NULL))
		return "invalid track span";
	if (!cue_sibling_path(bin, sizeof(bin), path, file->filename))
		return "BIN path too long";
	*fd = open_bin(bin);
	if (*fd < 0) return "cannot open BIN";
	if (seek_bin(*fd, offset, SEEK_SET) != offset) {
		cue_image_close_track(*fd);
		*fd = -1;
		return "seek failed";
	}
	return NULL;
}

void cue_image_close_track(int fd)
{
#ifdef _WIN32
	_close(fd);
#else
	close(fd);
#endif
}
