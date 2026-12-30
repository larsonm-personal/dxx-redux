/*
 * extract_cd.c — Standalone tool to extract game files from BIN/CUE CD images
 *                and compute per-track SHA-1 hashes.
 *
 * Usage: extract_cd <cue_or_iso_file> [output_dir]
 *
 * Extract game files from ISO 9660 and HFS data tracks to the given directory
 * (default: data_tracks beside the input). Print per-track hashes as JSON lines.
 *
 * Build (via CMake from repo root):
 *   cmake -S android/app/src/main/cpp/extract -B android/tests/build
 *   cmake --build android/tests/build --config Release --target extract_cd
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#include <direct.h>
#define strcasecmp        _stricmp
#define open_bin(p)       _open(p, _O_RDONLY | _O_BINARY)
#define close_fd(fd)      _close(fd)
#define read_fd(fd, b, n) _read(fd, b, (unsigned int) (n))
#define mkdir_p(d)        _mkdir(d)
#else
#include <fcntl.h>
#include <unistd.h>
#define open_bin(p)       open(p, O_RDONLY)
#define close_fd(fd)      close(fd)
#define read_fd(fd, b, n) read(fd, b, n)
#define mkdir_p(d)        mkdir(d, 0755)
#endif

#include "cd_cli.h"
#include "sha1.h"
#include "hfs_reader.h"
#include "iso9660_reader.h"
#include "mac_hfs_extract.h"
#include "sow_extract.h"
#include "game_file_extensions.h"
#include "json_writer.h"

/* ── File helpers ────────────────────────────────────────────────────── */

static int path_has_extension(const char *path, const char *ext)
{
	const char *dot = strrchr(path, '.');

	if (!dot || !ext) return 0;
	return strcasecmp(dot, ext) == 0;
}

/* The filesystem readers seek to absolute sectors, so they can use the same
 * open file that supplied the hash */
static int hash_iso(int fd, char sha_hex[41])
{
	dxx_sha1_ctx_t hash;
	unsigned char digest[20], buffer[64 * 1024];
	int n;

	dxx_sha1_init(&hash);
	while ((n = read_fd(fd, buffer, sizeof(buffer))) > 0)
		dxx_sha1_update(&hash, buffer, (size_t) n);
	if (n < 0) return 0;
	dxx_sha1_final(&hash, digest);
	dxx_sha1_hex(digest, sha_hex);
	return 1;
}

struct data_result {
	int files;
	int hfs;
	const char *error;
};

/* A standalone ISO has no CUE track and starts at sector zero */
static struct data_result extract_data(int fd, const cue_track_info_t *track,
                                       const char *out_dir, dxx_extract_attempt_budget_t *budget)
{
	struct data_result result = { 0 };
	iso_file_list_t *list = iso_file_list_create();
	if (!list) {
		result.error = "cannot allocate ISO catalog";
		return result;
	}

	int count = track ? iso_list_track_files(fd, track->start_sector, track->num_sectors,
	                                         track->sector_size, track->user_data_offset, list)
	                  : iso_list_image_files(fd, list);
	if (count > 0) {
		mkdir_p(out_dir);
		if (track)
			result.files = iso_extract_track_files_with_budget(
			    fd, track->start_sector, track->num_sectors, track->sector_size,
			    track->user_data_offset, list, out_dir, NULL, NULL, NULL, budget);
		else
			result.files = iso_extract_image_files_with_budget(
			    fd, list, out_dir, NULL, NULL, NULL, budget);
		if (result.files < 0) result.error = "ISO extraction failed";
	}
	iso_file_list_destroy(list);
	if (count >= 0) return result;

	/* Mac discs can have an HFS volume in place of the ISO filesystem */
	hfs_partition_info_t info;
	if (!track || track->sector_mode != CUE_SECTOR_MODE1_2352 ||
	    hfs_find_partition(fd, track->start_sector, track->num_sectors, &info) != 0) {
		result.error = "ISO listing failed";
		return result;
	}

	result.hfs = 1;
	mkdir_p(out_dir);
	result.files = mac_extract_files_from_hfs_track_with_budget(
	    fd, track->start_sector, track->num_sectors, out_dir, NULL,
	    dxx_android_mac_disc_extract_extensions, NULL, NULL, budget);
	if (result.files <= 0) result.error = "HFS extraction failed";
	return result;
}

static void print_data_result(const cue_track_info_t *track, const char *sha_hex,
                              const struct data_result *result)
{
	int number = track ? track->track_num : 1;
	printf("{\"track\": %d, \"type\": \"data\"", number);
	if (*sha_hex) printf(", \"sha1\": \"%s\"", sha_hex);
	if (!track) printf(", \"source_format\": \"iso\"");
	if (result->hfs) printf(", \"filesystem\": \"hfs\"");
	if (result->error) {
		fprintf(stderr, "ERROR: Track %d: %s\n", number, result->error);
		printf(", \"error\": ");
		json_write_string(stdout, result->error);
	} else {
		fprintf(stderr, "  Track %d: extracted %d files\n", number, result->files);
		printf(", \"files_extracted\": %d", result->files);
	}
	printf("}\n");
}

int main(int argc, char *argv[])
{
	char default_dir[1024];
	const char *out_dir;
	int data_tracks_extracted = 0, total_files_extracted = 0;
	int errors = 0;
	int is_iso;
	cue_disc_t disc;
	dxx_extract_attempt_budget_t attempt_budget;

	if (argc < 2) {
		fprintf(stderr, "Usage: extract_cd <cue_or_iso_file> [output_dir]\n");
		return 1;
	}

	is_iso = path_has_extension(argv[1], ".iso");
	dxx_extract_attempt_budget_init(&attempt_budget, NULL, NULL);

	if (argc >= 3) {
		out_dir = argv[2];
	} else {
		if (!cue_sibling_path(default_dir, sizeof(default_dir), argv[1], "data_tracks")) {
			fprintf(stderr, "ERROR: Output directory path too long\n");
			return 1;
		}
		out_dir = default_dir;
	}

	if (!is_iso && !cd_cli_load(argv[1], &disc)) return 1;
	const int tracks = is_iso ? 1 : disc.num_tracks;
	for (int i = 0; i < tracks; ++i) {
		const cue_track_info_t *track = is_iso ? NULL : &disc.tracks[i];
		struct data_result result = { 0 };
		char sha_hex[41] = "";
		int fd;

		if (track) {
			fd = cd_cli_read_track(argv[1], &disc, i, sha_hex, NULL, NULL);
			if (fd < 0) {
				errors++;
				continue;
			}
			if (track->type == CUE_TRACK_AUDIO) {
				printf("{\"track\": %d, \"type\": \"audio\", \"sha1\": \"%s\"}\n",
				       track->track_num, sha_hex);
				close_fd(fd);
				continue;
			}
		} else {
			fd = open_bin(argv[1]);
			if (fd < 0)
				result.error = "cannot open ISO";
			else if (!hash_iso(fd, sha_hex))
				result.error = "cannot hash ISO";
		}

		if (!result.error)
			result = extract_data(fd, track, out_dir, &attempt_budget);
		if (fd >= 0) close_fd(fd);
		print_data_result(track, sha_hex, &result);
		if (result.error) {
			errors++;
		} else if (result.files > 0) {
			data_tracks_extracted++;
			total_files_extracted += result.files;
		}
	}

	/* ── Post-ISO: scan for and extract .sow archives ────────────── */
	if (data_tracks_extracted > 0) {
		int sow_count = sow_extract_directory(out_dir, NULL, NULL, NULL, &attempt_budget);
		if (sow_count < 0) {
			printf("{\"sow\": \"staged disc\", \"error\": \"extraction failed\"}\n");
			errors++;
		} else if (sow_count > 0) {
			printf("{\"sow\": \"staged disc\", \"files_extracted\": %d}\n", sow_count);
			total_files_extracted += sow_count;
		}
	}

	fprintf(stderr, "\nDone: %d data tracks extracted, %d total files, %d errors\n",
	        data_tracks_extracted, total_files_extracted, errors);
	return errors > 0 ? 1 : 0;
}
