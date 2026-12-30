#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "args.h"
#include "config.h"
#include "console.h"
#include "physfsx.h"
#include "player.h"
#include "playsave.h"
#include "playsave_android_shared.h"
#include "state.h"
#include "strutil.h"

#include "android_log.h"
#include "android_resume_pilot.h"

void android_repair_player_callsign_for_autosave(const char *game_name)
{
	char fallback[CALLSIGN_LEN + 1];
	const char *repair_callsign = GameCfg.LastPlayer;
	const char *repair_source = "last_player";

	if (android_is_real_pilot_callsign(Players[Player_num].callsign))
		return;
	if (!android_is_real_pilot_callsign(repair_callsign)) {
		if (android_find_fallback_pilot(fallback, NULL)) {
			repair_callsign = fallback;
			repair_source = "player_file";
		} else {
			repair_callsign = "player";
			repair_source = "default";
		}
	}
	debug_log(DLOG_GAME,
	          "autosave repair: game=%s current='%s' last='%s' repair='%s' source=%s",
	          game_name, Players[Player_num].callsign, GameCfg.LastPlayer,
	          repair_callsign, repair_source);
	strcpy(Players[Player_num].callsign, repair_callsign);
	if (repair_callsign != GameCfg.LastPlayer)
		strcpy(GameCfg.LastPlayer, repair_callsign);
}

int android_load_pilot_from_resume_save(const char *save_path, const char *game_name)
{
	char save_callsign[CALLSIGN_LEN + 1];
	const char *load_source = "current";
	const char *reason = NULL;

	if (!save_path || !save_path[0]) {
		debug_log(DLOG_GAME, "startup resume prep: game=%s result=failed reason=empty_path",
		          game_name);
		return 0;
	}
	if (!state_get_save_file_callsign((char *) save_path, save_callsign, sizeof(save_callsign))) {
		con_printf(CON_URGENT, "startup resume: could not read save callsign\n");
		reason = "save_callsign_unreadable";
	} else if (!android_is_real_pilot_callsign(save_callsign)) {
		con_printf(CON_URGENT, "startup resume: save uses sentinel pilot '%s'\n", save_callsign);
		reason = "sentinel_save";
	}
	if (reason) {
		int can_fallback = android_is_real_pilot_callsign(Players[Player_num].callsign);

		debug_log(DLOG_GAME,
		          "startup resume prep: game=%s path='%s' result=%s reason=%s current='%s'",
		          game_name, save_path, can_fallback ? "fallback_current" : "failed", reason,
		          Players[Player_num].callsign);
		return can_fallback;
	}
	if (strcmp(Players[Player_num].callsign, save_callsign)) {
		char filename[PATH_MAX];
		char pilot[CALLSIGN_LEN + 1];
		char *ext;

		// Match the pilot argument's optional extension and space padding
		strcpy(pilot, save_callsign);
		pilot[strcspn(pilot, " ")] = '\0';
		ext = strrchr(pilot, '.');
		if (ext && !d_stricmp(ext, ".plr"))
			*ext = '\0';
		snprintf(filename, sizeof(filename), "%s%s.plr", GameArg.SysUsePlayersDir ? "Players/" : "", pilot);
		if (!plr_is_selectable(filename)) {
			con_printf(CON_URGENT,
			           "startup resume: pilot file %s for '%s'; using save callsign\n",
			           PHYSFSX_exists(filename, 1) ? "not selectable" : "not found", save_callsign);
			strcpy(Players[Player_num].callsign, save_callsign);
			load_source = "save_header";
		} else {
			strcpy(Players[Player_num].callsign, pilot);
			if (read_player_file() != EZERO) {
				con_printf(CON_URGENT,
				           "startup resume: pilot file load failed for '%s'\n",
				           save_callsign);
				debug_log(DLOG_GAME,
				          "startup resume prep: game=%s path='%s' result=failed reason=pilot_load callsign='%s'",
				          game_name, save_path, save_callsign);
				return 0;
			}
			WriteConfigFile();
			load_source = "player_file";
		}
	}
	debug_log(DLOG_GAME,
	          "startup resume prep: game=%s path='%s' result=ready callsign='%s' source=%s",
	          game_name, save_path, Players[Player_num].callsign, load_source);
	return 1;
}
