#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "coop/coop_save_format.h"
#include "android_save_format.h"

static void write_save(FILE *file, unsigned version, int corrupt)
{
	unsigned char payload[5000] = { 0 };
	uint32_t tag = COOP_SAVE_META_TAG;
	uint16_t ver = (uint16_t) version;
	coop_save_footer footer = { 0 };
	memcpy(payload, &tag, sizeof(tag));
	memcpy(payload + sizeof(tag), &ver, sizeof(ver));
	footer.tag = COOP_SAVE_FOOTER_TAG;
	footer.version = ver;
	footer.payload_size = sizeof(payload);
	footer.checksum = coop_save_checksum(payload, sizeof(payload), 2166136261u);
	if (corrupt) payload[4097] ^= 1;
	rewind(file);
	assert(fwrite(payload, sizeof(payload), 1, file) == 1);
	assert(fwrite(&footer, sizeof(footer), 1, file) == 1);
	assert(fflush(file) == 0);
}

int main(void)
{
	FILE *file = tmpfile();
	long end;
	int version, swapped;
	assert(file);
	assert(fwrite("DGSS\x1f\x00\x00\x00", 8, 1, file) == 1);
	version = android_save_read_version(file, &swapped);
	assert(version == 31 && !swapped);
	assert(!d1_in_d2_save_version_supported(version));
	rewind(file);
	assert(fwrite("DGSS\x00\x00\x00\x1f", 8, 1, file) == 1);
	version = android_save_read_version(file, &swapped);
	assert(version == 31 && swapped);
	assert(!d1_in_d2_save_version_supported(version));
	assert(!d1_in_d2_save_version_supported(40));
	assert(d1_in_d2_save_version_supported(D1_IN_D2_SAVE_VERSION));
	assert(!d1_in_d2_save_version_supported(41));
#ifndef __ANDROID__
	assert(d1_in_d2_save_version_supported(42));
#else
	assert(!d1_in_d2_save_version_supported(42));
#endif
	assert(!d1_in_d2_save_version_supported(D1_IN_D2_SAVE_VERSION + 1));
	for (version = 0; version <= ANDROID_D1_IN_D2_SAVE_VERSION + 1; ++version) {
		assert(android_save_engine_version_supported(version, 1) == (version == ANDROID_D1_SAVE_VERSION));
		assert(android_save_engine_version_supported(version, 0) ==
		       (version == ANDROID_D2_SAVE_VERSION || version == ANDROID_D1_IN_D2_SAVE_VERSION));
		assert(android_save_version_supported(version, 1, 1) == (version == ANDROID_D1_SAVE_VERSION));
		assert(android_save_version_supported(version, 0, 0) == (version == ANDROID_D2_SAVE_VERSION));
		assert(android_save_version_supported(version, 0, 1) == (version == ANDROID_D1_IN_D2_SAVE_VERSION));
	}
	rewind(file);
	assert(fwrite("BAD!\x1f\x00\x00\x00", 8, 1, file) == 1);
	assert(!android_save_read_version(file, NULL));
	write_save(file, COOP_SAVE_META_VER, 0);
	end = ftell(file);
	assert(coop_save_format_supported(file, end));
	assert(!coop_save_format_supported(file, end - 1));
	assert(!coop_save_format_supported(file, 0));
	write_save(file, COOP_SAVE_META_VER - 1, 0);
	assert(!coop_save_format_supported(file, end));
	write_save(file, COOP_SAVE_META_VER, 1);
	assert(!coop_save_format_supported(file, end));
	write_save(file, COOP_SAVE_META_VER, 0);
	assert(fseek(file, end, SEEK_SET) == 0);
	assert(fwrite("optional Android trailer", 24, 1, file) == 1);
	assert(coop_save_format_supported(file, end));
	assert(!coop_save_format_supported(file, end + 24));
	fclose(file);
	return 0;
}
