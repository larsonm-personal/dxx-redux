#ifndef ANDROID_SAVE_FORMAT_H
#define ANDROID_SAVE_FORMAT_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Android save formats are pre-release: accept only the current format */
#define ANDROID_D1_SAVE_VERSION       24
#define ANDROID_D2_SAVE_VERSION       47
#define ANDROID_D1_IN_D2_SAVE_VERSION 48

static inline int android_save_version_supported(int version, int d1_engine, int d1_mission)
{
	return version == (d1_engine ? ANDROID_D1_SAVE_VERSION : d1_mission ? ANDROID_D1_IN_D2_SAVE_VERSION
	                                                                    : ANDROID_D2_SAVE_VERSION);
}

/* Before mission selection the D2 engine accepts both of its current layouts */
static inline int android_save_engine_version_supported(int version, int d1_engine)
{
	return android_save_version_supported(version, d1_engine, 0) ||
	       (!d1_engine && android_save_version_supported(version, 0, 1));
}

/* DGSS header is common to D1/D2 saves, including byte-swapped saves */
static inline int android_save_read_version(FILE *file, int *swapped)
{
	uint8_t header[8];
	uint32_t value;
	if (!file || fseek(file, 0, SEEK_SET) ||
	    fread(header, sizeof(header), 1, file) != 1 || memcmp(header, "DGSS", 4))
		return 0;
	value = (uint32_t) header[4] | ((uint32_t) header[5] << 8) |
	        ((uint32_t) header[6] << 16) | ((uint32_t) header[7] << 24);
	if (swapped)
		*swapped = (value & 0xffff0000u) != 0;
	if (value & 0xffff0000u)
		value = (value >> 24) | ((value >> 8) & 0xff00u) |
		        ((value << 8) & 0xff0000u) | (value << 24);
	return value <= 0xffffu ? (int) value : 0;
}

#endif
