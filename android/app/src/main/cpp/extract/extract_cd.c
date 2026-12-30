/*
 * extract_cd.c — Standalone tool to extract game files from BIN/CUE CD images
 *                and compute per-track SHA-1 hashes.
 *
 * Usage: extract_cd <cue_file> [output_dir]
 *
 * Parses the CUE sheet, opens BIN file(s), extracts game files from ISO 9660
 * data tracks to <output_dir>/data_tracks/ (default: alongside the CUE file),
 * and prints per-track SHA-1 hashes as JSON lines to stdout.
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

static int progress_cb(const char *filename, long long done, long long total, void *ud);

static int hash_file_bytes(const char *path, char sha_hex[41])
{
	dxx_sha1_ctx_t sha_ctx;
	unsigned char sha_digest[20];
	unsigned char buf[64 * 1024];
	int fd, n;

	fd = open_bin(path);
	if (fd < 0)
		return -1;

	dxx_sha1_init(&sha_ctx);
	for (;;) {
		n = read_fd(fd, buf, sizeof(buf));
		if (n < 0) {
			close_fd(fd);
			return -1;
		}
		if (n == 0)
			break;
		dxx_sha1_update(&sha_ctx, buf, (unsigned int) n);
	}
	close_fd(fd);

	dxx_sha1_final(&sha_ctx, sha_digest);
	dxx_sha1_hex(sha_digest, sha_hex);
	return 0;
}

static void print_iso_json_line(const char *sha_hex, int files_extracted, const char *error)
{
	if (error) {
		if (sha_hex && *sha_hex) {
			printf("{\"track\": 1, \"type\": \"data\", \"sha1\": ");
			json_write_string(stdout, sha_hex);
			printf(", \"source_format\": \"iso\", \"error\": ");
		} else {
			printf("{\"track\": 1, \"type\": \"data\", \"source_format\": \"iso\", \"error\": ");
		}
		json_write_string(stdout, error);
		printf("}\n");
		return;
	}

	printf("{\"track\": 1, \"type\": \"data\", \"sha1\": ");
	json_write_string(stdout, sha_hex);
	printf(", \"files_extracted\": %d, \"source_format\": \"iso\"}\n",
	       files_extracted);
}

static void extract_iso_image(const char *iso_path,
                              const char *out_dir,
                              int *data_tracks_extracted,
                              int *total_files_extracted,
                              int *errors,
                              dxx_extract_attempt_budget_t *budget)
{
	char sha_hex[41] = "";
	iso_file_list_t *file_list;
	int iso_fd, nf;

	if (hash_file_bytes(iso_path, sha_hex) < 0) {
		fprintf(stderr, "ERROR: Cannot hash ISO: %s\n", iso_path);
		print_iso_json_line(NULL, 0, "cannot hash ISO");
		(*errors)++;
		return;
	}

	iso_fd = open_bin(iso_path);
	if (iso_fd < 0) {
		fprintf(stderr, "ERROR: Cannot open ISO: %s\n", iso_path);
		print_iso_json_line(sha_hex, 0, "cannot open ISO");
		(*errors)++;
		return;
	}

	file_list = iso_file_list_create();
	if (!file_list) {
		fprintf(stderr, "ERROR: Cannot allocate ISO catalog\n");
		print_iso_json_line(sha_hex, 0, "cannot allocate ISO catalog");
		(*errors)++;
		close_fd(iso_fd);
		return;
	}

	nf = iso_list_image_files(iso_fd, file_list);
	if (nf > 0) {
		int extracted;

		mkdir_p(out_dir);
		extracted = iso_extract_image_files_with_budget(
		    iso_fd, file_list, out_dir, NULL, progress_cb, NULL, budget);
		if (extracted >= 0) {
			if (extracted > 0) {
				(*data_tracks_extracted)++;
				(*total_files_extracted) += extracted;
			}
			fprintf(stderr, "  ISO image: extracted %d files to %s\n",
			        extracted, out_dir);
			print_iso_json_line(sha_hex, extracted, NULL);
		} else {
			fprintf(stderr, "  ISO image: extraction failed\n");
			print_iso_json_line(sha_hex, 0, "ISO extraction failed");
			(*errors)++;
		}
	} else if (nf == 0) {
		fprintf(stderr, "  ISO image: no files found\n");
		print_iso_json_line(sha_hex, 0, NULL);
	} else {
		fprintf(stderr, "  ISO image: listing failed\n");
		print_iso_json_line(sha_hex, 0, "ISO listing failed");
		(*errors)++;
	}

	iso_file_list_destroy(file_list);
	close_fd(iso_fd);
}

/* ── Main ────────────────────────────────────────────────────────────── */

static int progress_cb(const char *filename, long long done, long long total, void *ud)
{
	(void) ud;
	(void) done;
	(void) total;
	(void) filename;
	return 0; /* continue */
}

int main(int argc, char *argv[])
{
	char default_dir[1024];
	const char *out_dir;
	int data_tracks_extracted = 0, total_files_extracted = 0;
	int errors = 0;
	int is_iso;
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

	if (is_iso) {
		fprintf(stderr, "Processing ISO image: %s\n", argv[1]);
		extract_iso_image(argv[1], out_dir,
		                  &data_tracks_extracted,
		                  &total_files_extracted,
		                  &errors, &attempt_budget);
	} else {
		cue_disc_t disc;
		if (!cd_cli_load(argv[1], &disc))
			return 1;
		for (int i = 0; i < disc.num_tracks; ++i) {
			const cue_track_info_t *t = &disc.tracks[i];
			char sha_hex[41];
			int bin_fd = cd_cli_read_track(argv[1], &disc, i, sha_hex, NULL, NULL);
			if (bin_fd < 0) {
				errors++;
				continue;
			}

			/* Extract ISO files from data tracks */
			if (t->type == CUE_TRACK_DATA) {
				iso_file_list_t *file_list;
				int nf;

				/* ISO and HFS readers seek to absolute sectors on this descriptor */
				file_list = iso_file_list_create();
				if (!file_list) {
					fprintf(stderr, "ERROR: Cannot allocate ISO catalog\n");
					errors++;
					printf("{\"track\": %d, \"type\": \"data\", \"sha1\": \"%s\", \"error\": \"cannot allocate ISO catalog\"}\n",
					       t->track_num, sha_hex);
					close_fd(bin_fd);
					continue;
				}

				nf = iso_list_track_files(bin_fd, t->start_sector, t->num_sectors,
				                          t->sector_size, t->user_data_offset, file_list);
				if (nf > 0) {
					int extracted;
					mkdir_p(out_dir);
					extracted = iso_extract_track_files_with_budget(bin_fd, t->start_sector, t->num_sectors,
					                                                t->sector_size, t->user_data_offset,
					                                                file_list, out_dir, NULL, progress_cb, NULL,
					                                                &attempt_budget);
					if (extracted > 0) {
						data_tracks_extracted++;
						total_files_extracted += extracted;
						fprintf(stderr, "  Track %d: extracted %d files to %s\n",
						        t->track_num, extracted, out_dir);
						printf("{\"track\": %d, \"type\": \"data\", \"sha1\": \"%s\", \"files_extracted\": %d}\n",
						       t->track_num, sha_hex, extracted);
					} else {
						fprintf(stderr, "  Track %d: ISO extraction failed\n", t->track_num);
						printf("{\"track\": %d, \"type\": \"data\", \"sha1\": \"%s\", \"files_extracted\": 0}\n",
						       t->track_num, sha_hex);
					}
				} else if (nf == 0) {
					fprintf(stderr, "  Track %d: no files found in ISO\n", t->track_num);
					printf("{\"track\": %d, \"type\": \"data\", \"sha1\": \"%s\", \"files_extracted\": 0}\n",
					       t->track_num, sha_hex);
				} else if (t->sector_mode == CUE_SECTOR_MODE1_2352) {
					hfs_partition_info_t hfs_info;

					if (hfs_find_partition(bin_fd, t->start_sector, t->num_sectors, &hfs_info) == 0) {
						int extracted;

						fprintf(stderr,
						        "  Track %d: detected HFS volume '%s' (%u blocks)\n",
						        t->track_num,
						        hfs_info.volume_name[0] ? hfs_info.volume_name : hfs_info.partition_name,
						        hfs_info.partition_block_count);

						extracted = mac_extract_files_from_hfs_track_with_budget(bin_fd, t->start_sector, t->num_sectors,
						                                                         out_dir,
						                                                         NULL,
						                                                         dxx_android_mac_disc_extract_extensions,
						                                                         progress_cb,
						                                                         NULL,
						                                                         &attempt_budget);
						if (extracted > 0) {
							data_tracks_extracted++;
							total_files_extracted += extracted;
							fprintf(stderr, "  Track %d: extracted %d files from HFS to %s\n",
							        t->track_num, extracted, out_dir);
							printf("{\"track\": %d, \"type\": \"data\", \"sha1\": \"%s\", \"filesystem\": \"hfs\", \"files_extracted\": %d}\n",
							       t->track_num, sha_hex, extracted);
						} else {
							fprintf(stderr, "  Track %d: HFS extraction failed\n", t->track_num);
							printf("{\"track\": %d, \"type\": \"data\", \"sha1\": \"%s\", \"filesystem\": \"hfs\", \"error\": \"HFS extraction failed\"}\n",
							       t->track_num, sha_hex);
							errors++;
						}
					} else {
						fprintf(stderr, "  Track %d: ISO listing failed (not ISO 9660?)\n", t->track_num);
						printf("{\"track\": %d, \"type\": \"data\", \"sha1\": \"%s\", \"error\": \"ISO listing failed\"}\n",
						       t->track_num, sha_hex);
						errors++;
					}
				} else {
					fprintf(stderr, "  Track %d: ISO listing failed\n", t->track_num);
					printf("{\"track\": %d, \"type\": \"data\", \"sha1\": \"%s\", \"files_extracted\": 0}\n",
					       t->track_num, sha_hex);
				}
				iso_file_list_destroy(file_list);
			} else {
				/* Audio track — just output the hash */
				printf("{\"track\": %d, \"type\": \"audio\", \"sha1\": \"%s\"}\n",
				       t->track_num, sha_hex);
			}

			close_fd(bin_fd);
		}
	}

	fprintf(stderr, "\nDone: %d data tracks extracted, %d total files, %d errors\n",
	        data_tracks_extracted, total_files_extracted, errors);

	/* ── Post-ISO: scan for and extract .sow archives ────────────── */
	if (data_tracks_extracted > 0) {
		int sow_count = sow_extract_directory(out_dir, NULL, progress_cb, NULL, &attempt_budget);
		if (sow_count < 0) {
			printf("{\"sow\": \"staged disc\", \"error\": \"extraction failed\"}\n");
			errors++;
		} else if (sow_count > 0) {
			printf("{\"sow\": \"staged disc\", \"files_extracted\": %d}\n", sow_count);
			total_files_extracted += sow_count;
		}
	}

	return errors > 0 ? 1 : 0;
}
