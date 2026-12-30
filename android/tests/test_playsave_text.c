#include "playsave_text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int write_fixture(const char *path, const unsigned char *data, size_t size)
{
	FILE *f = fopen(path, "wb");
	int ok = f && fwrite(data, 1, size, f) == size;

	if (f)
		fclose(f);
	return ok;
}

static unsigned char *read_fixture(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	long length;
	unsigned char *data;

	if (!f || fseek(f, 0, SEEK_END) || (length = ftell(f)) < 0 ||
	    fseek(f, 0, SEEK_SET)) {
		if (f)
			fclose(f);
		return NULL;
	}
	data = malloc((size_t) length + 1);
	if (!data || fread(data, 1, (size_t) length, f) != (size_t) length) {
		free(data);
		fclose(f);
		return NULL;
	}
	data[length] = 0;
	*size = (size_t) length;
	fclose(f);
	return data;
}

static int expect_contents(const char *path, const char *expected)
{
	size_t length;
	unsigned char *result = read_fixture(path, &length);
	int ok = result && length == strlen(expected) && !memcmp(result, expected, length);
	if (!ok)
		fprintf(stderr, "Expected:\n%s\nGot:\n%s\n", expected, result ? (char *) result : "(missing)");
	free(result);
	return ok;
}

static int check_sections(const char *path)
{
	const struct playsave_text_entry mode = { "mode=", "mode=2\n" };
	const struct playsave_text_entry volume = { "volume=", "volume=5\n" };
	const char *header = "[D2X Options]\n";
	const char *expected = "[D2X Options]\n[cockpit]\nmode=2\n[end]\n[music]\nvolume=5\n[end]\n[end]\n";
	const char *inputs[] = {
		"", "[D2X Options]\n[cockpit]\nmode=0\n[end]\n",
		"[D2X Options]\n[cockpit]\nmode=0\n[end]\n[end]\n"
	};
	size_t i;

	for (i = 0; i < sizeof(inputs) / sizeof(inputs[0]); ++i) {
		if (!write_fixture(path, (const unsigned char *) inputs[i], strlen(inputs[i])) ||
		    !playsave_text_update_section(path, header, "[cockpit]", &mode, 1) ||
		    !playsave_text_update_section(path, header, "[music]", &volume, 1) ||
		    !expect_contents(path, expected))
			return 0;
	}

	// A missing line ending must not join a new setting to the previous line.
	const char last[] = "[D2X Options]\n[CoCkPiT]\r\nkeep=1";
	if (!write_fixture(path, (const unsigned char *) last, sizeof(last) - 1) ||
	    !playsave_text_update_section(path, header, "[cockpit]", &mode, 1) ||
	    !expect_contents(path, "[D2X Options]\n[CoCkPiT]\r\nkeep=1\nmode=2\n[end]\n[end]\n"))
		return 0;

	const char interrupted[] = "[D2X Options]\n[cockpit]\nextra=keep\n[music]\nvolume=5\n[end]\n[end]\n";
	int value = -1;
	struct playsave_text_field field = { "mode=", &value, atoi };
	if (!write_fixture(path, (const unsigned char *) interrupted, sizeof(interrupted) - 1) ||
	    !playsave_text_update_section(path, header, "[cockpit]", &mode, 1) ||
	    !expect_contents(path, "[D2X Options]\n[cockpit]\nextra=keep\nmode=2\n[end]\n[music]\nvolume=5\n[end]\n[end]\n") ||
	    !playsave_text_read_section(path, "[COCKPIT]", &field, 1) || value != 2)
		return 0;

	const char nested[] = "[D2X OPTIONS]\n[observer]\n[first person]\nmode=9\n[end]\n[end]\n[end]\n";
	value = -1;
	if (!write_fixture(path, (const unsigned char *) nested, sizeof(nested) - 1) ||
	    !playsave_text_update_section(path, header, "[cockpit]", &mode, 1) ||
	    !expect_contents(path, "[D2X OPTIONS]\n[observer]\n[first person]\nmode=9\n[end]\n[end]\n[cockpit]\nmode=2\n[end]\n[end]\n") ||
	    playsave_text_read_section(path, "[observer]", &field, 1) || value != -1)
		return 0;

	// Match the engine's Mac, DOS and Unix line endings without moving unrelated text
	const char classic[] = "[D2X Options]\r[cockpit]\rkeep=7\rmode=3\r[end]\r[end]\r";
	if (!write_fixture(path, (const unsigned char *) classic, sizeof(classic) - 1) ||
	    !playsave_text_read_section(path, "[cockpit]", &field, 1) || value != 3 ||
	    !playsave_text_update_section(path, header, "[cockpit]", &mode, 1) ||
	    !expect_contents(path, "[D2X Options]\r[cockpit]\rkeep=7\rmode=2\n[end]\r[end]\r")) {
		fprintf(stderr, "Classic Mac pilot options failed\n");
		return 0;
	}

	// Only top-level settings inside the options block are visible to the game
	const char scoped[] = "[D2X Options]\n[observer]\n[cockpit]\nmode=9\n[end]\n[end]\n"
	                      "[cockpit]\nmode=0\n[end]\n[CoCkPiT]\nmode=3\n[end]\n[end]\n"
	                      "[cockpit]\nmode=5\n[end]\n";
	if (!write_fixture(path, (const unsigned char *) scoped, sizeof(scoped) - 1) ||
	    !playsave_text_read_section(path, "[cockpit]", &field, 1) || value != 3 ||
	    !playsave_text_update_section(path, header, "[cockpit]", &mode, 1) ||
	    !playsave_text_read_section(path, "[cockpit]", &field, 1) || value != 2) {
		fprintf(stderr, "Pilot section scope failed, read mode %d\n", value);
		return 0;
	}

	const char duplicates[] = "[D2X Options]\n[music]\nVOLUME=0\nvolume=3\n[end]\n[music]\nname=keep\n[end]\n[end]\n";
	return write_fixture(path, (const unsigned char *) duplicates, sizeof(duplicates) - 1) &&
	       playsave_text_update_section(path, header, "[music]", &volume, 1) &&
	       expect_contents(path, "[D2X Options]\n[music]\nvolume=5\n[end]\n[music]\nname=keep\n[end]\n[end]\n");
}

int main(void)
{
	const char *path = "test_playsave_text.tmp";
	const char prefix[] = "[D1X Options]\n[cockpit]\nmode=1\nunknown=keep\n[end]\n";
	const char suffix[] = "[graphics]\nalphaeffects=0\n[end]\n[end]\n";
	const char empty_options[] = "[D1X Options]\n[end]\n";
	const char malformed[] = "[cockpit]\nunknown=keep\n";
	const struct playsave_text_entry entries[] = {
		{ "mode=", "mode=2\n" },
		{ "robothostagecounts=", "robothostagecounts=1\n" },
		{ "bosshealthbar=", "bosshealthbar=0\n" },
		{ "mapcheatsaccessible=", "mapcheatsaccessible=1\n" }
	};
	const size_t filler_size = 65537;
	unsigned char *fixture = malloc(sizeof(prefix) - 1 + filler_size + sizeof(suffix));
	unsigned char *result;
	size_t fixture_size, result_size;
	int ok = 0;

	if (!fixture)
		return 1;
	memcpy(fixture, prefix, sizeof(prefix) - 1);
	memset(fixture + sizeof(prefix) - 1, '#', filler_size);
	fixture[sizeof(prefix) - 1 + filler_size - 1] = '\n';
	memcpy(fixture + sizeof(prefix) - 1 + filler_size, suffix, sizeof(suffix));
	fixture_size = sizeof(prefix) - 1 + filler_size + sizeof(suffix) - 1;
	if (!write_fixture(path, fixture, fixture_size) ||
	    !playsave_text_update_section(path, "[D1X Options]", "[cockpit]",
	                                  entries, sizeof(entries) / sizeof(entries[0])))
		goto cleanup;
	result = read_fixture(path, &result_size);
	if (!result)
		goto cleanup;
	if (!strstr((char *) result, "mode=2\nunknown=keep\nrobothostagecounts=1\nbosshealthbar=0\nmapcheatsaccessible=1\n[end]\n") ||
	    strstr((char *) result, "mode=1\n") || result_size <= filler_size ||
	    memcmp(result + result_size - sizeof(suffix) + 1, suffix,
	           sizeof(suffix) - 1)) {
		free(result);
		goto cleanup;
	}
	free(result);

	if (!write_fixture(path, (const unsigned char *) empty_options,
	                   sizeof(empty_options) - 1) ||
	    !playsave_text_update_section(path, "[D1X Options]", "[cockpit]",
	                                  entries, sizeof(entries) / sizeof(entries[0])))
		goto cleanup;
	result = read_fixture(path, &result_size);
	if (!result || !strstr((char *) result,
	                       "[cockpit]\nmode=2\nrobothostagecounts=1\nbosshealthbar=0\nmapcheatsaccessible=1\n[end]\n[end]\n")) {
		free(result);
		goto cleanup;
	}
	free(result);

	if (!write_fixture(path, (const unsigned char *) malformed,
	                   sizeof(malformed) - 1) ||
	    !playsave_text_update_section(path, "[D1X Options]", "[cockpit]",
	                                  entries, sizeof(entries) / sizeof(entries[0])))
		goto cleanup;
	result = read_fixture(path, &result_size);
	if (!result || !strstr((char *) result,
	                       "unknown=keep\nmode=2\nrobothostagecounts=1\nbosshealthbar=0\nmapcheatsaccessible=1\n[end]\n")) {
		free(result);
		goto cleanup;
	}
	free(result);
	ok = check_sections(path);

cleanup:
	remove(path);
	free(fixture);
	return ok ? 0 : 1;
}
