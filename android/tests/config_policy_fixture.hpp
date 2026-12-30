// Real native config I/O, shared by desktop and Android library integration
extern "C" {
#include "coop_save.h"
#ifdef ANDROID
#include "android_render_fov.h"
extern int ogl_aniso_level, ogl_msaa_samples, g_texfilt_level;
#endif
#ifdef __ANDROID__
#include "auto_net.h"
#include "android_resume_pilot.h"
#include "android_gamepad_config.h"
#include "android_menu_navigation.h"
#include "playsave_android_shared.h"
#include "digi.h"
#include "jukebox.h"
#include "songs_android_shared.h"
#include "state_android_shared.h"
#include "text.h"
#endif
}

static void test_config_policy(const char *output)
{
	using nlohmann::json;
	json trace = json::array();
	Player_num = 0;
#ifdef __ANDROID__
	std::strcpy(auto_net_callsign, "guest");
#endif
	auto write = [](const char *name, const std::string &text) {
		PHYSFS_file *file = PHYSFS_openWrite(name);
		require(file && PHYSFS_writeBytes(file, text.data(), text.size()) == static_cast<PHYSFS_sint64>(text.size()) && PHYSFS_close(file), "write config fixture");
	};
	auto read = [](const char *name = "descent.cfg") {
		PHYSFS_file *file = PHYSFS_openRead(name);
		require(file != nullptr, "open serialized config");
		std::string text(static_cast<size_t>(PHYSFS_fileLength(file)), '\0');
		require(PHYSFS_readBytes(file, &text[0], text.size()) == static_cast<PHYSFS_sint64>(text.size()) && PHYSFS_close(file), "read serialized config");
		return text;
	};
	for (int discs = 0; discs < 4; ++discs) {
		for (const char *name : { "descent.cfg", "descent_ii.gog", "descent_ii.inst" })
			if (PHYSFS_exists(name)) require(PHYSFS_delete(name), "clear owned config fixture");
		// First-run policy checks only presence; these markers are never decoded
		if (discs & 1) write("descent_ii.gog", "presence marker\n");
		if (discs & 2) write("descent_ii.inst", "presence marker\n");
		PlayerCfg = {};
		Game_screen_mode = SM(800, 600);
#ifdef ANDROID
		ogl_aniso_level = 11;
		ogl_msaa_samples = 22;
		g_texfilt_level = 33;
		android_render_set_main_view_fov(110);
#endif
		require(ReadConfigFile() == 1, "missing config retains native startup return");
#ifdef ANDROID
		require(PlayerCfg.ControlType == CONTROL_USING_JOYSTICK && PlayerCfg.AutomapFreeFlight == 1, "Android first-run pilot defaults retained");
		require(ogl_aniso_level == 11 && ogl_msaa_samples == 22 && g_texfilt_level == 33 && android_render_get_main_view_fov() == 110, "missing config does not apply loaded graphics");
#else
		require(PlayerCfg.ControlType == 0 && PlayerCfg.AutomapFreeFlight == 0, "desktop startup leaves pilot controls unchanged");
#endif
#if defined(ANDROID) && defined(DXX_BUILD_DESCENT_II)
		require(GameCfg.MusicType == (discs == 3 ? MUSIC_TYPE_REDBOOK : MUSIC_TYPE_BUILTIN) && GameCfg.OrigTrackOrder == (discs == 3), "D2 first-run disc/music defaults retained");
#endif
		trace.push_back({ { "no_file", discs }, { "control", PlayerCfg.ControlType }, { "automap", PlayerCfg.AutomapFreeFlight }, { "music", static_cast<int>(GameCfg.MusicType) }, { "track_order", static_cast<int>(GameCfg.OrigTrackOrder) }, { "screen", Game_screen_mode } });
	}
	for (const char *name : { "descent_ii.gog", "descent_ii.inst" })
		if (PHYSFS_exists(name)) require(PHYSFS_delete(name), "remove first-run presence marker");
	for (const char *current : { "", COOP_AUTOSAVE_CALLSIGN, "guest", "GUEST", "pilot", "CoOp" })
		for (const char *saved : { "", COOP_AUTOSAVE_CALLSIGN, "saved", "guest" }) {
			GameCfg = {};
			Game_screen_mode = SM(800, 600);
			std::strcpy(Players[0].callsign, current);
			std::strcpy(GameCfg.LastPlayer, saved);
			const char *expected = current;
#ifdef ANDROID
			bool retain = !*current || !std::strcmp(current, COOP_AUTOSAVE_CALLSIGN);
#ifdef __ANDROID__
			retain = retain || !std::strcmp(current, "guest") || !std::strcmp(current, "GUEST");
#endif
			if (retain) expected = *saved && std::strcmp(saved, COOP_AUTOSAVE_CALLSIGN) ? saved : "";
#endif
			require(WriteConfigFile() == 0, "write actual pilot retention config");
			const std::string serialized = read();
			require(ReadConfigFile() == 0 && !std::strcmp(GameCfg.LastPlayer, expected), "last-player round trip preserves native selection");
			require(!std::strcmp(Players[0].callsign, current), "config write leaves current pilot unchanged");
			trace.push_back({ { "current", current }, { "saved", saved }, { "last_player", GameCfg.LastPlayer }, { "config", serialized } });
		}
	for (int filter : { -1, 0, 1, 2, 3 })
		for (int fov : { 0, 90, 100, 110, 120, 130 }) {
			const std::string text = "TexFilt=" + std::to_string(filter) + "\nMainViewFov=" + std::to_string(fov) + "\nAnisoLevel=4\nMsaaLevel=8\nMenuTexFilt=2\nHudTexFilt=0\nMusicType=2\nOrigTrackOrder=1\nMovieTexFilt=1\n";
			write("descent.cfg", text);
			require(ReadConfigFile() == 0, "load actual graphics config");
#ifdef ANDROID
			const int expected_filter = (std::max) (0, (std::min) (2, filter));
			const int expected_fov = fov == 100 || fov == 110 || fov == 120 ? fov : 0;
			require(GameCfg.TexFilt == expected_filter && g_texfilt_level == expected_filter && ogl_aniso_level == 4 && ogl_msaa_samples == 8, "loaded graphics synchronize native runtime globals");
			require(GameCfg.MainViewFov == expected_fov && android_render_get_main_view_fov() == expected_fov, "loaded FOV retains native clamp policy");
#else
			require(GameCfg.TexFilt == filter && GameCfg.MainViewFov == fov, "desktop config parsing remains unchanged");
#endif
			require(GameCfg.MenuTexFilt == 2 && GameCfg.HudTexFilt == 0 && GameCfg.MusicType == 2 && GameCfg.OrigTrackOrder == 1, "adjacent graphics and music fields retained");
#ifdef DXX_BUILD_DESCENT_II
			require(GameCfg.MovieTexFilt == 1, "D2 movie policy retained");
#endif
			require(WriteConfigFile() == 0, "round trip loaded graphics config");
			trace.push_back({ { "filter_input", filter }, { "fov_input", fov }, { "filter", static_cast<int>(GameCfg.TexFilt) }, { "fov", static_cast<int>(GameCfg.MainViewFov) }, { "config", read() } });
		}
#ifdef __ANDROID__
	// Single saves and co-op inventory share the same final rename and rollback.
	{
		const char *path = "saved.bin", *stage = "saved.bin.tmp", *backup = "saved.bin.bak";
		write(backup, "recovery");
		require(!state_android_publish_single_file(stage, path) && read(backup) == "recovery",
		        "failed publish leaves a lone recovery file intact");
		write(stage, "original");
		require(state_android_publish_single_file(stage, path) && read(path) == "original" && !PHYSFS_exists(backup),
		        "initial publish retires old backup");
		require(!state_android_publish_single_file(stage, path) && read(path) == "original" && !PHYSFS_exists(backup),
		        "failed replacement rolls back");
		write(stage, "replacement");
		require(state_android_publish_single_file(stage, path) && read(path) == "replacement" &&
		            !PHYSFS_exists(stage) && !PHYSFS_exists(backup),
		        "successful replacement consumes staging files");
		require(PHYSFS_delete(path), "remove published file");
	}
	// Exercise the launcher readers against real pilot options files.
	{
		const char *path = "settings.plx";
		int source = -1, prefer = -1, order = -1, volume = 6;
		write(path, "[music]ignored\nvolume=0\n[end]\n[MuSiC]\r\n" + std::string(255, '#') +
		                "volume=1\n[graphics]\nvolume=3\n[end]\n");
		require(!plx_read_music_prefs(path, &source, &prefer, &order, &volume) && volume == 6,
		        "a header suffix, line continuation or next section cannot change volume");
		write(path, "[music]\r\nSOURCE=FiLes\r\nPreferMission=-1\nplayorder=7\nvolume=-2\n[end]\n");
		require(plx_read_music_prefs(path, &source, &prefer, &order, &volume) &&
		            source == 1 && prefer == 1 && order == 2 && volume == 0,
		        "mixed case PLX music keys and bounded values");
		require(PHYSFS_delete(path), "remove music input");

		require(plx_write_hud_prefs(path, 1, 0, 1) && plx_write_visual_prefs(path, 1, 0) &&
		            plx_write_original_homing(path, 1) && plx_write_music_prefs(path, 3, 0, -1, 10),
		        "create and extend launcher pilot options");
		int counts = -1, health = -1, cheats = -1, alpha = -1, color = -1, homing = -1;
		require(plx_read_hud_prefs(path, &counts, &health, &cheats) && counts == 1 && health == 0 && cheats == 1 &&
		            plx_read_visual_prefs(path, &alpha, &color) && alpha == 1 && color == 0 &&
		            plx_read_original_homing(path, &homing) && homing == 1 &&
		            plx_read_music_prefs(path, &source, &prefer, &order, &volume) &&
		            source == 3 && prefer == 0 && order == 0 && volume == 8,
		        "launcher preferences round trip independently");
		require(PHYSFS_delete(path), "remove launcher pilot options");
	}
	// new_player_config copies localized macros even without a mounted game
	static char label[] = "test";
	for (int i = 0; i < N_TEXT_STRINGS; ++i)
		Text_string[i] = label;
	for (int subdir : { 0, 1 }) {
		GameArg.SysUsePlayersDir = subdir;
		const std::string dir = subdir ? "Players/" : "";
		if (subdir) require(PHYSFS_mkdir("Players"), "create fixture players directory");
		const auto plr = dir + "longname.plr";
		const auto mixed = dir + "longname.PlR";
		const auto plx = dir + "longname.plx";
		const auto options = dir + "longname.PlX";
		std::strcpy(Players[0].callsign, "longname");
		new_player_config();
		require(write_player_file() == 0 && plr_is_selectable(plr.c_str()), "create selectable pilot");
		// Use the game writer's actual header, including the native player version
		const auto original = read(plr.c_str());
		const auto header = original.substr(0, 20);
		int leveling = -1;
#ifdef DXX_BUILD_DESCENT_II
		int cockpit = -1, headlight = -1;
		const auto load = [&] { return plr_read_cockpit_autolevel(plr.c_str(), &cockpit, &leveling, &headlight); };
		const auto patch = [&] { return plr_patch_cockpit_autolevel(plr.c_str(), CM_STATUS_BAR, 0, 1); };
#else
		const auto load = [&] { return plr_read_autoleveling(plr.c_str(), &leveling); };
		const auto patch = [&] { return plr_patch_autoleveling(plr.c_str(), 0); };
#endif
		write(plr.c_str(), header);
		require(!patch() && read(plr.c_str()) == header, "refuse preference edits on a header-only pilot");
		require(!load() && leveling == -1, "a short pilot cannot override launcher defaults");
		write(plr.c_str(), original);
		require(patch() && load() && !leveling, "pilot auto-leveling round trip");
#ifdef DXX_BUILD_DESCENT_II
		require(cockpit == CM_STATUS_BAR && headlight, "D2 cockpit and headlight round trip");
#endif
		const ubyte keyboard = 11, joystick = 8, mouse = 1;
		require(plr_patch_keysettings(plr.c_str(), &keyboard, 1, &joystick, 1, &mouse, 1, CONTROL_USING_JOYSTICK) &&
		            read_player_file() == 0 && PlayerCfg.KeySettings[0][0] == keyboard && PlayerCfg.KeySettings[1][0] == joystick &&
		            PlayerCfg.KeySettings[2][0] == mouse && PlayerCfg.ControlType == CONTROL_USING_JOYSTICK && !PlayerCfg.AutoLeveling,
		        "game reads patched controls without changing pilot preferences");
		for (const char *name : { "COOPSAVE.plr", "a.b.plr", "toolonggg.plr", ".plr" }) {
			const auto invalid = dir + name;
			require(!std::rename(plr.c_str(), invalid.c_str()) && !plr_is_selectable(invalid.c_str()), "reject invalid pilot filename");
			require(!std::rename(invalid.c_str(), plr.c_str()), "restore valid pilot name");
		}
		require(!std::rename(plr.c_str(), mixed.c_str()) && !std::rename(plx.c_str(), options.c_str()), "use mixed-case extensions");
		write((dir + "bad.plr").c_str(), "invalid");
		char fallback[CALLSIGN_LEN + 1];
		require(!android_find_fallback_pilot(fallback, "LONGNAME") && !fallback[0], "skip unreadable and transient pilots");
		Players[0].callsign[0] = '\0';
		GameCfg.LastPlayer[0] = '\0';
		android_repair_player_callsign_for_autosave("test");
		require(!std::strcmp(Players[0].callsign, "longname") && !std::strcmp(GameCfg.LastPlayer, "longname"),
		        "fallback selects a readable pilot with a mixed-case extension");
		require(plx_write_music_prefs(options.c_str(), 1, 1, 2, 6), "set custom pilot music");
		require(read_player_file() == 0, "load selected pilot");
		require(GameCfg.MusicType == MUSIC_TYPE_CUSTOM && GameCfg.CMLevelMusicPlayOrder == 2 && GameCfg.MusicVolume == 6,
		        "game reads launcher music settings");
		require(write_player_file() == 0 && PHYSFS_exists(mixed.c_str()) && PHYSFS_exists(options.c_str()) &&
		            !PHYSFS_exists(plr.c_str()) && !PHYSFS_exists(plx.c_str()),
		        "write back to the selected pilot without creating lowercase duplicates");
		int source, prefer, order, volume;
		require(plx_read_music_prefs(options.c_str(), &source, &prefer, &order, &volume) &&
		            source == 1 && prefer == 1 && order == 2 && volume == 6,
		        "launcher reads game music settings");
		require(PHYSFS_delete(mixed.c_str()), "remove selected pilot");
		std::strcpy(Players[0].callsign, "coopsave");
		std::strcpy(GameCfg.LastPlayer, "COOPSAVE");
		android_repair_player_callsign_for_autosave("test");
		require(!std::strcmp(Players[0].callsign, "player"), "empty directory falls back to default");
	}
	GameArg.SysUsePlayersDir = 0;

	// Stick direction changes, including a direct reversal, generate one command.
	require(android_menu_stick_key(0, 0, -64) == -1 && android_menu_stick_key(1, 0, 64) == -1 &&
	            android_menu_stick_key(2, -64, -65) == KEY_LEFT && android_menu_stick_key(3, 64, 65) == KEY_DOWN &&
	            android_menu_stick_key(1, 90, -100) == KEY_UP && android_menu_stick_key(0, -80, 127) == KEY_RIGHT &&
	            android_menu_stick_key(1, -80, -100) == -1 && android_menu_stick_key(4, 0, 127) == -1,
	        "menu command threshold and held stick suppression");
	require(android_menu_button_key(2) == -1 && android_menu_button_key(3) == -1 &&
	            android_menu_button_key(4) == KEY_PAGEUP && android_menu_button_key(5) == KEY_PAGEDOWN &&
	            android_menu_button_key(24) == KEY_LEFT && android_menu_button_key(25) == KEY_RIGHT,
	        "ordinary menus leave pilot and demo shortcuts to their callbacks");

	// Both games share one launcher configuration but have different control layouts
	json controller = {
		{ "version", 7 },
		{ "control_type", 1 },
		{ "automap_free_flight", 1 },
		{ "key_settings_joystick_d1", std::vector<int>(50, 11) },
		{ "key_settings_joystick_d2", std::vector<int>(56, 22) },
		{ "key_settings_keyboard_d1", std::vector<int>(50, 33) },
		{ "key_settings_keyboard_d2", std::vector<int>(60, 44) },
	};
	for (const char *axis : { "LS_X", "LS_Y", "RS_X", "RS_Y", "LT", "RT" })
		controller["thresholds"][axis] = 30;
	write("controller_config.json", controller.dump());
	require(PHYSFS_setWriteDir("./Players"), "select a game directory below launcher settings");
	require(android_reload_live_gamepad_config(), "both engines load one shared controller config");
#ifdef DXX_BUILD_DESCENT_II
	const char *keyboard = "key_settings_keyboard_d2";
	require(PlayerCfg.KeySettings[0][59] == 44 && PlayerCfg.KeySettings[1][55] == 22, "D2 reads its complete control tables");
#else
	const char *keyboard = "key_settings_keyboard_d1";
	require(PlayerCfg.KeySettings[0][49] == 33 && PlayerCfg.KeySettings[1][49] == 11, "D1 reads its complete control tables");
#endif
	require(PHYSFS_setWriteDir("."), "prepare invalid controller fixture");
	controller[keyboard].push_back(0);
	controller["control_type"] = 0;
	write("controller_config.json", controller.dump());
	require(PHYSFS_setWriteDir("./Players"), "return to game directory");
	require(!android_reload_live_gamepad_config() && PlayerCfg.ControlType == 1, "reject wrong keyboard size before publishing");

	// A new pilot must have usable touch axes even without a valid launcher config
	PlayerCfg.KeySettings[1][13] = 4;
	android_apply_gamepad_defaults();
	require(PlayerCfg.KeySettings[1][13] == 4, "unreadable launcher config keeps existing pilot bindings");
	require(new_player_config(), "initialize a new pilot");
	android_apply_gamepad_defaults();
	unsigned char defaults[3][MAX_CONTROLS];
	android_default_key_settings(defaults[0], defaults[1], defaults[2]);
	require(!std::memcmp(defaults[0], DefaultKeySettings[0], MAX_CONTROLS), "reset preserves keyboard defaults");
	require(!std::memcmp(defaults[2], DefaultKeySettings[2], MAX_CONTROLS), "reset preserves mouse defaults");
	const int expected_axes[] = { 3, 2, 0, 7, 6, 1 };
	for (int axis = 0; axis < 6; ++axis) {
		const int slot = 13 + 2 * axis;
		require(defaults[1][slot] == expected_axes[axis], "preview and reset touch axis default");
		require(PlayerCfg.KeySettings[1][slot] == expected_axes[axis], "new pilot touch axis default");
	}
	require(PHYSFS_setWriteDir("."), "restore fixture write directory");

	// A playlist may still contain a file the player cannot open
	{
		const auto saved = GameCfg;
		write("playlist.m3u", "first.ogg\nunavailable\n");
		GameCfg.MusicType = MUSIC_TYPE_CUSTOM;
		std::strcpy(GameCfg.CMLevelMusicPath, "playlist.m3u");
		jukebox_load();
		require(jukebox_is_loaded() && jukebox_numtracks() == 2, "load custom playlist");
		require(!songs_next_track(), "reject an unplayable jukebox entry");
		int type, track, total;
		char name[32];
		require(songs_get_track_info(&type, &track, &total, name, sizeof(name)) == 0 &&
		            type == MUSIC_TYPE_CUSTOM && track == 0 && total == 2 && !std::strcmp(name, "first.ogg"),
		        "a rejected track leaves the jukebox selection alone");
		jukebox_unload();
		GameCfg = saved;
		require(PHYSFS_delete("playlist.m3u"), "remove custom playlist");
	}

	// A sentinel in a saved config must never become a selectable pilot
	write("descent.cfg", "LastPlayer=CoOpSaVe\n");
	require(ReadConfigFile() == 0 && !GameCfg.LastPlayer[0], "reject mixed-case autosave callsign on read");
	std::strcpy(Players[0].callsign, "COOPSAVE");
	std::strcpy(GameCfg.LastPlayer, "real");
	require(WriteConfigFile() == 0 && ReadConfigFile() == 0 && !std::strcmp(GameCfg.LastPlayer, "real"),
	        "mixed-case autosave leaves the saved pilot intact");
	android_repair_player_callsign_for_autosave("test");
	require(!std::strcmp(Players[0].callsign, "real") && !std::strcmp(GameCfg.LastPlayer, "real"), "repair uses last pilot");
#endif
	require(PHYSFS_delete("descent.cfg"), "remove owned config fixture");
	std::FILE *file = std::fopen(output, "wb");
	const std::string text = trace.dump(2) + "\n";
	require(file && std::fwrite(text.data(), 1, text.size(), file) == text.size() && std::fclose(file) == 0, "write stable config policy trace");
	std::printf("PASS: %zu actual config policy cases\n", trace.size());
}
