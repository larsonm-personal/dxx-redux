/* Shared Android playsave helper bodies for d1/main/playsave.c and d2/main/playsave.c. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ANDROID__
#include <unistd.h>
#endif

#include "args.h"
#include "coop_save.h"
#include "config.h"
#include "digi.h"
#include "game.h"
#include "physfsx.h"
#include "playsave.h"
#include "songs.h"
#include "songs_android_shared.h"
#include "strutil.h"
#include "playsave_android_shared.h"
#include "playsave_text.h"
#include "playsave_transaction.h"

int android_is_real_pilot_callsign(const char *callsign)
{
	return callsign && callsign[0] && d_stricmp(callsign, COOP_AUTOSAVE_CALLSIGN);
}

int android_pilot_filename_is_selectable(const char *filename)
{
	const char *base, *dot;
	char callsign[CALLSIGN_LEN + 1];

	if (!filename)
		return 0;
	base = strrchr(filename, '/');
	base = base ? base + 1 : filename;
	dot = strchr(base, '.');
	if (!dot || dot - base > CALLSIGN_LEN || d_stricmp(dot, ".plr"))
		return 0;
	memcpy(callsign, base, dot - base);
	callsign[dot - base] = '\0';
	return android_is_real_pilot_callsign(callsign);
}

int android_find_fallback_pilot(char *callsign, const char *excluded_callsign)
{
	static const char *const types[] = { ".plr", NULL };
	const char *dir = GameArg.SysUsePlayersDir ? "Players/" : "";
	char **list = PHYSFSX_findFiles(dir, types);

	callsign[0] = '\0';
	if (!list)
		return 0;
	for (char **entry = list; *entry; ++entry) {
		char filename[sizeof("Players/") + CALLSIGN_LEN + sizeof(".plr")];
		char *dot = strrchr(*entry, '.');

		if (!dot || dot - *entry > CALLSIGN_LEN)
			continue;
		snprintf(filename, sizeof(filename), "%s%s", dir, *entry);
		*dot = '\0';
		if (excluded_callsign && !d_stricmp(*entry, excluded_callsign))
			continue;
		if (plr_is_selectable(filename)) {
			strcpy(callsign, *entry);
			break;
		}
	}
	PHYSFS_freeList(list);
	return callsign[0] != '\0';
}

static const char *playsave_android_options_header(void)
{
#ifdef DXX_BUILD_DESCENT_II
	return "[D2X Options]\n";
#else
	return "[D1X Options]\n";
#endif
}

void android_get_default_pilot_prefs(int *cockpit_mode, int *auto_leveling)
{
	if (cockpit_mode)
		*cockpit_mode = CM_FULL_COCKPIT;
	if (auto_leveling)
		*auto_leveling = 1;
}

void android_get_default_visual_prefs(int *alpha_effects, int *dynlight_color)
{
	if (alpha_effects)
		*alpha_effects = 0;
	if (dynlight_color)
		*dynlight_color = 0;
}

void android_get_default_hud_prefs(int *show_counts, int *show_boss_health_bar, int *map_cheats_accessible)
{
	if (show_counts)
		*show_counts = 0;
	if (show_boss_health_bar)
		*show_boss_health_bar = 1;
	if (map_cheats_accessible)
		*map_cheats_accessible = 1;
}

/* Keep the source IDs in sync with NativePilotPreferences.kt. */
enum music_source {
	SOURCE_MISSION,
	SOURCE_FILES,
	SOURCE_CD,
	SOURCE_MIDI
};

static const char *const source_names[] = { "mission", "files", "cd", "midi" };

void android_get_default_music_prefs(int *source, int *prefer_mission, int *play_order, int *volume)
{
	if (source)
		*source = SOURCE_MIDI;
	if (prefer_mission)
		*prefer_mission = 0;
	if (play_order)
		*play_order = 0;
	if (volume)
		*volume = 8;
}

static int music_source_id(const char *value)
{
	for (int i = SOURCE_MISSION; i <= SOURCE_MIDI; ++i)
		if (!d_stricmp(value, source_names[i]))
			return i;
	return -1;
}

static int parse_music_source(const char *value)
{
	int source = music_source_id(value);
	return source < 0 ? SOURCE_CD : source;
}

static int clamp_setting(long value, int maximum)
{
	if (value < 0)
		return 0;
	return value > maximum ? maximum : (int) value;
}

static int parse_flag(const char *value)
{
	return strtol(value, NULL, 10) != 0;
}

static int parse_order(const char *value)
{
	return clamp_setting(strtol(value, NULL, 10), 2);
}

static int parse_volume(const char *value)
{
	return clamp_setting(strtol(value, NULL, 10), 8);
}

static void apply_music_source(const char *value)
{
	int source = music_source_id(value);
	switch (source) {
		case SOURCE_MISSION:
		case SOURCE_MIDI:
			GameCfg.MusicType = MUSIC_TYPE_BUILTIN;
			break;
		case SOURCE_FILES:
			GameCfg.MusicType = MUSIC_TYPE_CUSTOM;
			break;
		case SOURCE_CD:
			GameCfg.MusicType = MUSIC_TYPE_REDBOOK;
			break;
		default:
			return;
	}
	android_music_set_prefer_mission_soundtrack(source == SOURCE_MISSION);
}

// Both engines have already consumed [music]. Preserve the order of source
// and prefermission since a later preference overrides the source default.
void playsave_android_read_music_section(PHYSFS_File *file)
{
	char line[256];
	for (;;) {
		const PHYSFS_sint64 start = PHYSFS_tell(file);
		char *end = PHYSFSX_fgets(line, sizeof(line), file);
		if (!end || !d_stricmp(line, "[end]"))
			break;
		// A truncated line must not turn its tail into a new setting.
		if (end == line + sizeof(line) - 1) {
			do {
				end = PHYSFSX_fgets(line, sizeof(line), file);
			} while (end == line + sizeof(line) - 1);
			continue;
		}
		if (line[0] == '[') {
			// Leave the next section for the outer reader if [end] was missing.
			if (start >= 0)
				PHYSFS_seek(file, (PHYSFS_uint64) start);
			break;
		}
		char *value = strchr(line, '=');
		if (!value)
			continue;
		*value++ = '\0';
		if (!d_stricmp(line, "source"))
			apply_music_source(value);
		else if (!d_stricmp(line, "prefermission"))
			android_music_set_prefer_mission_soundtrack(parse_flag(value));
		else if (!d_stricmp(line, "playorder"))
			GameCfg.CMLevelMusicPlayOrder = parse_order(value);
		else if (!d_stricmp(line, "volume")) {
			GameCfg.MusicVolume = (ubyte) parse_volume(value);
			songs_set_volume(GameCfg.MusicVolume);
		}
	}
}

void playsave_android_write_music_section(PHYSFS_File *file)
{
	int prefer = android_music_get_prefer_mission_soundtrack();
	int source = SOURCE_CD;
	if (GameCfg.MusicType == MUSIC_TYPE_BUILTIN)
		source = prefer ? SOURCE_MISSION : SOURCE_MIDI;
	else if (GameCfg.MusicType == MUSIC_TYPE_CUSTOM)
		source = SOURCE_FILES;
	PHYSFSX_printf(file, "[music]\nsource=%s\nprefermission=%i\nplayorder=%i\nvolume=%i\n[end]\n",
	               source_names[source], prefer, GameCfg.CMLevelMusicPlayOrder, GameCfg.MusicVolume);
}

int plx_read_music_prefs(const char *path, int *source, int *prefer_mission, int *play_order, int *volume)
{
	const struct playsave_text_field fields[] = {
		{ "source=", source, parse_music_source },
		{ "prefermission=", prefer_mission, parse_flag },
		{ "playorder=", play_order, parse_order },
		{ "volume=", volume, parse_volume }
	};
	return playsave_text_read_section(path, "[music]", fields, sizeof(fields) / sizeof(fields[0]));
}

int plx_write_music_prefs(const char *path, int source, int prefer_mission, int play_order, int volume)
{
	char source_line[64];
	char prefer_line[32];
	char order_line[32];
	char volume_line[32];
	const struct playsave_text_entry entries[] = {
		{ "source=", source_line },
		{ "prefermission=", prefer_line },
		{ "playorder=", order_line },
		{ "volume=", volume_line }
	};

	snprintf(source_line, sizeof(source_line), "source=%s\n", source_names[clamp_setting(source, SOURCE_MIDI)]);
	snprintf(prefer_line, sizeof(prefer_line), "prefermission=%i\n", !!prefer_mission);
	snprintf(order_line, sizeof(order_line), "playorder=%i\n", clamp_setting(play_order, 2));
	snprintf(volume_line, sizeof(volume_line), "volume=%i\n", clamp_setting(volume, 8));
	return playsave_text_update_section(path, playsave_android_options_header(),
	                                    "[music]", entries, sizeof(entries) / sizeof(entries[0]));
}

int plx_read_hud_prefs(const char *path, int *show_counts, int *show_boss_health_bar, int *map_cheats_accessible)
{
	const struct playsave_text_field fields[] = {
		{ "robothostagecounts=", show_counts, parse_flag },
		{ "bosshealthbar=", show_boss_health_bar, parse_flag },
		{ "mapcheatsaccessible=", map_cheats_accessible, parse_flag }
	};
	android_get_default_hud_prefs(NULL, show_boss_health_bar, map_cheats_accessible);
	return playsave_text_read_section(path, "[cockpit]", fields, sizeof(fields) / sizeof(fields[0]));
}

int plx_write_hud_prefs(const char *path, int show_counts, int show_boss_health_bar, int map_cheats_accessible)
{
	char counts_line[64];
	char boss_line[64];
	char map_cheats_line[64];
	const struct playsave_text_entry entries[] = {
		{ "robothostagecounts=", counts_line },
		{ "bosshealthbar=", boss_line },
		{ "mapcheatsaccessible=", map_cheats_line }
	};

	snprintf(counts_line, sizeof(counts_line), "robothostagecounts=%i\n", !!show_counts);
	snprintf(boss_line, sizeof(boss_line), "bosshealthbar=%i\n", !!show_boss_health_bar);
	snprintf(map_cheats_line, sizeof(map_cheats_line), "mapcheatsaccessible=%i\n", !!map_cheats_accessible);
	return playsave_text_update_section(path, playsave_android_options_header(),
	                                    "[cockpit]", entries, sizeof(entries) / sizeof(entries[0]));
}

int plx_reset_autoselect_only_once(const char *path)
{
	const struct playsave_text_entry entry = {
		"autoselectonlyfirstweaponpickup=", "autoselectonlyfirstweaponpickup=0\n"
	};
	return playsave_text_update_section(path, playsave_android_options_header(),
	                                    "[toggles]", &entry, 1);
}

int plx_read_original_homing(const char *path, int *original_homing)
{
	const struct playsave_text_field field = { "originalhoming=", original_homing, parse_flag };
	return playsave_text_read_section(path, "[toggles]", &field, 1);
}

int plx_write_original_homing(const char *path, int original_homing)
{
	char line[32];
	struct playsave_text_entry entry = { "originalhoming=", line };

	snprintf(line, sizeof(line), "originalhoming=%i\n",
	         original_homing ? 1 : 0);
	return playsave_text_update_section(path, playsave_android_options_header(),
	                                    "[toggles]", &entry, 1);
}

int plx_read_visual_prefs(const char *path, int *alpha_effects, int *dynlight_color)
{
	const struct playsave_text_field fields[] = {
		{ "alphaeffects=", alpha_effects, parse_flag },
		{ "dynlightcolor=", dynlight_color, parse_flag }
	};
	return playsave_text_read_section(path, "[graphics]", fields, sizeof(fields) / sizeof(fields[0]));
}

int plx_write_visual_prefs(const char *path, int alpha_effects, int dynlight_color)
{
	char alpha_line[32];
	char dynlight_line[32];
	const struct playsave_text_entry entries[] = {
		{ "alphaeffects=", alpha_line },
		{ "dynlightcolor=", dynlight_line }
	};

	snprintf(alpha_line, sizeof(alpha_line), "alphaeffects=%i\n", !!alpha_effects);
	snprintf(dynlight_line, sizeof(dynlight_line), "dynlightcolor=%i\n", !!dynlight_color);
	return playsave_text_update_section(path, playsave_android_options_header(),
	                                    "[graphics]", entries, sizeof(entries) / sizeof(entries[0]));
}

int playsave_android_read_u16le(FILE *f, int *value)
{
	unsigned char buf[2];

	if (fread(buf, 1, 2, f) != 2)
		return 0;
	*value = buf[0] | (buf[1] << 8);
	return 1;
}

int playsave_android_read_u32le(FILE *f, unsigned int *value)
{
	unsigned char buf[4];

	if (fread(buf, 1, 4, f) != 4)
		return 0;
	*value = (unsigned) buf[0] | ((unsigned) buf[1] << 8) |
	         ((unsigned) buf[2] << 16) | ((unsigned) buf[3] << 24);
	return 1;
}

int playsave_android_patch_keysettings_common(const char *path,
                                              long ks_base,
                                              long control_type_offset,
                                              const ubyte *kb,
                                              int kb_len,
                                              const ubyte *joy,
                                              int joy_len,
                                              const ubyte *mouse,
                                              int mouse_len,
                                              int control_type)
{
	struct playsave_file_patch patches[4];
	unsigned char control = (unsigned char) control_type;
	size_t count = 0;

	if (!path || ks_base < 0 || control_type_offset < 0 || kb_len < 0 ||
	    joy_len < 0 || mouse_len < 0 || (!kb && kb_len) ||
	    (!joy && joy_len))
		return 0;

	patches[count].offset = (size_t) ks_base;
	patches[count].data = kb;
	patches[count++].size = kb_len < MAX_CONTROLS ? kb_len : MAX_CONTROLS;
	patches[count].offset = (size_t) (ks_base + MAX_CONTROLS);
	patches[count].data = joy;
	patches[count++].size = joy_len < MAX_CONTROLS ? joy_len : MAX_CONTROLS;
	if (mouse != NULL && mouse_len > 0) {
		patches[count].offset = (size_t) (ks_base + 5 * MAX_CONTROLS);
		patches[count].data = mouse;
		patches[count++].size = mouse_len < MAX_CONTROLS ? mouse_len : MAX_CONTROLS;
	}
	patches[count].offset = (size_t) control_type_offset;
	patches[count].data = &control;
	patches[count++].size = 1;
	return playsave_atomic_patch_file(path, patches, count);
}

int playsave_android_patch_u32le(const char *path, long offset,
                                 unsigned int value)
{
	unsigned char data[4] = {
		(unsigned char) (value & 0xff),
		(unsigned char) ((value >> 8) & 0xff),
		(unsigned char) ((value >> 16) & 0xff),
		(unsigned char) ((value >> 24) & 0xff)
	};
	struct playsave_file_patch patch = { (size_t) offset, data, sizeof(data) };

	return offset >= 0 && playsave_atomic_patch_file(path, &patch, 1);
}

int playsave_android_patch_u8_values(const char *path, const long *offsets,
                                     const unsigned char *values, int count)
{
	struct playsave_file_patch patches[8];
	int i;

	if (!offsets || !values || count < 0 || count > 8)
		return 0;
	for (i = 0; i < count; i++) {
		if (offsets[i] < 0)
			return 0;
		patches[i].offset = (size_t) offsets[i];
		patches[i].data = &values[i];
		patches[i].size = 1;
	}
	return playsave_atomic_patch_file(path, patches, (size_t) count);
}

int playsave_android_patch_weapon_order(const char *path, long offset,
                                        const ubyte *primary, int primary_len, const ubyte *secondary,
                                        int secondary_len)
{
	unsigned char data[2 * MAX_CONTROLS];
	struct playsave_file_patch patch;
	int count = primary_len > secondary_len ? primary_len : secondary_len;
	int i;

	if (offset < 0 || !primary || !secondary || primary_len < 0 ||
	    secondary_len < 0 || count > MAX_CONTROLS)
		return 0;
	for (i = 0; i < count; i++) {
		data[2 * i] = i < primary_len ? primary[i] : 0;
		data[2 * i + 1] = i < secondary_len ? secondary[i] : 0;
	}
	patch.offset = (size_t) offset;
	patch.data = data;
	patch.size = (size_t) (2 * count);
	return playsave_atomic_patch_file(path, &patch, 1);
}
