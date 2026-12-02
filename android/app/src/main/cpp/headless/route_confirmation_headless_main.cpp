#include "headless_diagnostics.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <set>
#include <fstream>
#include <nlohmann/json.hpp>

#ifdef DXX_XL_RUNTIME
#include "preview.h"
#include "route_confirmation_level_identity.h"
#endif

#include <physfs.h>
#include <SDL.h>

/* Include this before the legacy engine headers, some of which intentionally
 * change structure packing for on-disk formats. */
#include "route_confirmation.h"
#include "route_confirmation_result.h"

extern "C" {
#include "args.h"
#include "bm.h"
#include "config.h"
#include "console.h"
#include "digi.h"
#include "dxxerror.h"
#include "game.h"
#include "gameseq.h"
#include "gamesave.h"
#include "escort.h"
#include "endlevel.h"
#include "segment.h"
#include "gr.h"
#include "inferno.h"
#include "input_demo_start.h"
#include "level_metadata_scan.h"
#include "maths.h"
#include "messagebox.h"
#include "mission.h"
#include "newdemo.h"
#include "physfsx.h"
#include "piggy.h"
#include "player.h"
#include "playsave.h"
#include "screens.h"
#include "songs.h"
#include "state.h"
#include "texmerge.h"
#include "text.h"
#include "u_mem.h"
}

#ifdef inline
#undef inline
#endif

extern "C" void piggy_init_pigfile(char *filename);
extern "C" void GameProcessFrame(void);
#ifdef DXX_GUIDEBOT_LIVE_ESCORT
extern int test_guidebot_live_navigation(const char *output, const char *return_target);
#endif

namespace
{
unsigned char *Headless_screen_pixels = nullptr;

const char *find_arg_value(int argc, char *argv[], const char *name)
{
	for (int index = 1; index + 1 < argc; ++index)
		if (!strcmp(argv[index], name))
			return argv[index + 1];
	return nullptr;
}

int parse_level(const char *text, int *level)
{
	char *end = nullptr;
	long value;
	if (!text || !level)
		return 0;
	value = strtol(text, &end, 10);
	if (!end || *end || value == 0 || value < -127 || value > 127)
		return 0;
	*level = static_cast<int>(value);
	return 1;
}

int configure_time_limit(const char *text)
{
	char *end = nullptr;
	const unsigned long value = text ? strtoul(text, &end, 10) : 0;
	return text && end && !*end && value <= 3600 &&
	       route_confirmation_set_time_limit_seconds(
	           static_cast<unsigned int>(value));
}

int init_headless_audio()
{
	static char sdl_audio_driver[] = "SDL_AUDIODRIVER=dummy";
	GameArg.SndNoMusic = 1;
	SDL_putenv(sdl_audio_driver);
	digi_select_system(GameArg.SndDisableSdlMixer ? SDLAUDIO_SYSTEM : SDLMIXER_SYSTEM);
	if (digi_init())
		return 0;
	digi_set_digi_volume(0);
	songs_set_volume(0);
	return 1;
}

int init_headless_screen(char *error, size_t error_size)
{
	const int screen_w = static_cast<int>(SM_W(Game_screen_mode));
	const int screen_h = static_cast<int>(SM_H(Game_screen_mode));
	if (grd_curscreen)
		return 1;
	CALLOC(grd_curscreen, grs_screen, 1);
	MALLOC(Headless_screen_pixels, unsigned char, screen_w *screen_h);
	if (!grd_curscreen || !Headless_screen_pixels) {
		snprintf(error, error_size, "%s", "screen allocation failed");
		return 0;
	}
	memset(Headless_screen_pixels, 0,
	       static_cast<size_t>(screen_w * screen_h));
	grd_curscreen->sc_mode = Game_screen_mode;
	grd_curscreen->sc_w = static_cast<short>(screen_w);
	grd_curscreen->sc_h = static_cast<short>(screen_h);
	grd_curscreen->sc_aspect =
	    fixdiv(grd_curscreen->sc_w * GameCfg.AspectX,
	           grd_curscreen->sc_h * GameCfg.AspectY);
	gr_init_canvas(&grd_curscreen->sc_canvas, Headless_screen_pixels,
	               BM_LINEAR, screen_w, screen_h);
	gr_set_current_canvas(nullptr);
	return 1;
}

void close_headless_game_data()
{
	// Stop the audio callback before releasing its game-data buffers
	digi_close();
	gamedata_close();
}

int init_headless_runtime(int argc, char *argv[], char *error,
                          size_t error_size)
{
	mem_init();
	error_init(headless_error);
	set_warn_func(headless_warning);
	fprintf(stderr, "ROUTE-CONFIRM phase=filesystem-init\n");
	PHYSFSX_init(argc, argv);
	if (const char *user_dir = find_arg_value(argc, argv, "-route-confirm-user-dir")) {
		const std::string previous_write_dir = PHYSFS_getWriteDir() ? PHYSFS_getWriteDir() : "";
		if (!PHYSFS_setWriteDir(user_dir)) {
			snprintf(error, error_size, "could not select isolated user directory");
			return 0;
		}
		if (!previous_write_dir.empty())
			PHYSFS_removeFromSearchPath(previous_write_dir.c_str());
		if (!PHYSFS_addToSearchPath(user_dir, 0)) {
			snprintf(error, error_size, "could not mount isolated user directory");
			return 0;
		}
	}
	con_init();
	if (GameArg.SysShowCmdHelp) {
		snprintf(error, error_size, "%s", "help requested");
		return 0;
	}
	if (!PHYSFSX_checkSupportedArchiveTypes()) {
		snprintf(error, error_size, "%s", "archive type check failed");
		return 0;
	}
	if (!PHYSFSX_contfile_init("descent2.hog", 1) &&
	    !PHYSFSX_contfile_init("d2demo.hog", 1)) {
		snprintf(error, error_size, "%s",
		         "could not find descent2.hog or d2demo.hog");
		return 0;
	}
	fprintf(stderr, "ROUTE-CONFIRM phase=text-load\n");
	load_text();
	fprintf(stderr, "ROUTE-CONFIRM phase=config-read\n");
	ReadConfigFile();
	fprintf(stderr, "ROUTE-CONFIRM phase=audio-init\n");
	if (!init_headless_audio()) {
		snprintf(error, error_size, "%s", "audio init failed");
		return 0;
	}
	PHYSFSX_addArchiveContent();
	fprintf(stderr, "ROUTE-CONFIRM phase=gamedata-init\n");
	gamedata_init();
	// Match the normal engine lifecycle, including early exits after initialization
	atexit(close_headless_game_data);
	texmerge_init(10);
	{
		char groupa_pig[] = "groupa.pig";
		piggy_init_pigfile(groupa_pig);
	}
	fprintf(stderr, "ROUTE-CONFIRM phase=game-init\n");
	if (!init_headless_screen(error, error_size))
		return 0;
	Screen_mode = SCREEN_GAME;
	init_game();
	// Headless runs bypass pilot selection but still need valid player defaults
	new_player_config();
	snprintf(Players[Player_num].callsign,
	         sizeof(Players[Player_num].callsign), "%s", "RouteBot");
	GameArg.SysUseNiceFPS = 0;
	GameArg.SysInputDemoNoRender = 1;
	return 1;
}

int load_requested_mission(const char *requested, char *error,
                           size_t error_size)
{
	std::string mission = requested && *requested ? requested : "d2";
	if (load_mission_by_name(&mission[0]))
		return 1;
	snprintf(error, error_size, "could not load mission %s", mission.c_str());
	return 0;
}

} // namespace

static void route_start_progress(void *, const char *stage, int completed, int total)
{
	if ((completed == 0 || completed == total) &&
	    (!strcmp(stage, "secret_areas") || !strcmp(stage, "level_summary") || !strcmp(stage, "route_planning")))
		fprintf(stderr, "ROUTE-CONFIRM preparation=%s completed=%d total=%d\n", stage, completed, total);
}

int main(int argc, char *argv[])
{
	/* Preserve the last completed startup phase even if the process crashes */
	setvbuf(stderr, nullptr, _IONBF, 0);
	fprintf(stderr, "ROUTE-CONFIRM phase=entry\n");
	char error[256] = "";
	const char *output = find_arg_value(argc, argv, "-route-confirm-json-out");
	const char *load_proof = find_arg_value(argc, argv, "-route-confirm-load-proof");
	const char *readiness_proof = find_arg_value(argc, argv, "-xl-readiness-proof");
	nlohmann::ordered_json readiness;
	const auto readiness_phase = [&](const char *phase) {
		if (!readiness_proof) return;
		readiness["schema"] = "dxx-xl-load-tick-v1";
		readiness["phase"] = phase;
		std::ofstream stream(readiness_proof);
		stream << readiness.dump(2) << '\n';
	};
	readiness_phase("initializing");
	const char *mission = find_arg_value(argc, argv, "-mission");
	const char *extra_dir = find_arg_value(argc, argv, "-extra-dir");
	const char *level_text = find_arg_value(argc, argv, "-level");
	const char *checkpoint = find_arg_value(argc, argv, "-route-confirm-checkpoint");
	const char *segment_goal = find_arg_value(argc, argv, "-route-confirm-segment");
	const char *key_goal = find_arg_value(argc, argv, "-route-confirm-key");
	const char *checkpoint_out = find_arg_value(argc, argv, "-route-confirm-checkpoint-out");
	const char *exit_goal = find_arg_value(argc, argv, "-route-confirm-exit-trigger");
	const char *destination = find_arg_value(argc, argv, "-route-confirm-destination");
	const char *difficulty = find_arg_value(argc, argv, "-route-confirm-flight-difficulty");
	const char *respawns = find_arg_value(argc, argv, "-route-confirm-flight-respawns");
	const char *prefix_actions = find_arg_value(argc, argv, "-route-confirm-save-after-prerequisites");
	bool player_flight = false, zero_thrust = false, observe_advice = false, observe_progression = false;
	bool boost = false, boost_control = false, observe_combat = false;
	bool save_prerequisite = false;
	bool native_transition = false;
	for (int index = 1; index < argc; ++index) {
		if (!strcmp(argv[index], "-route-confirm-native-transition")) native_transition = true;
		if (!strcmp(argv[index], "-route-confirm-player-flight")) player_flight = true;
		if (!strcmp(argv[index], "-route-confirm-observe-advice")) observe_advice = true;
		if (!strcmp(argv[index], "-route-confirm-observe-progression")) observe_progression = true;
		if (!strcmp(argv[index], "-route-confirm-observe-combat")) observe_combat = true;
		if (!strcmp(argv[index], "-route-confirm-zero-thrust")) zero_thrust = true;
		if (!strcmp(argv[index], "-route-confirm-boost")) boost = true;
		if (!strcmp(argv[index], "-route-confirm-boost-control")) boost_control = true;
		if (!strcmp(argv[index], "-route-confirm-save-first-prerequisite")) save_prerequisite = true;
	}
	for (int index = 1; index < argc; ++index)
		if ((!strcmp(argv[index], "-route-confirm-load-proof") && (!load_proof || !*load_proof)) ||
		    (!strcmp(argv[index], "-xl-readiness-proof") && (!readiness_proof || !*readiness_proof)) ||
		    (!strcmp(argv[index], "-route-confirm-checkpoint") && (!checkpoint || !*checkpoint)) ||
		    (!strcmp(argv[index], "-route-confirm-checkpoint-out") && (!checkpoint_out || !*checkpoint_out)) ||
		    (!strcmp(argv[index], "-route-confirm-segment") && (!segment_goal || !*segment_goal)) ||
		    (!strcmp(argv[index], "-route-confirm-key") && (!key_goal || !*key_goal)) ||
		    (!strcmp(argv[index], "-route-confirm-exit-trigger") && (!exit_goal || !*exit_goal)) ||
		    (!strcmp(argv[index], "-route-confirm-destination") && (!destination || !*destination)) ||
		    (!strcmp(argv[index], "-route-confirm-flight-difficulty") && (!difficulty || !*difficulty)) ||
		    (!strcmp(argv[index], "-route-confirm-save-after-prerequisites") && (!prefix_actions || !*prefix_actions)) ||
		    (!strcmp(argv[index], "-route-confirm-flight-respawns") && (!respawns || !*respawns))) {
			fprintf(stderr, "ROUTE-CONFIRM FAIL value required for %s\n", argv[index]);
			return 1;
		}
	const char *time_limit_text =
	    find_arg_value(argc, argv, "-route-confirm-timeout-seconds");
	int level = 0;
	if (!output || !parse_level(level_text, &level) ||
	    (readiness_proof && (checkpoint || checkpoint_out || segment_goal || key_goal || exit_goal || load_proof || player_flight)) ||
	    (player_flight && (segment_goal || key_goal || exit_goal || find_arg_value(argc, argv, "-route-confirm-speed-percent"))) ||
	    ((save_prerequisite || prefix_actions) && (!player_flight || !destination || !checkpoint_out)) ||
	    (save_prerequisite && prefix_actions) ||
	    ((observe_advice || observe_progression) && (!player_flight || !destination)) ||
	    (observe_advice && observe_progression) ||
	    !route_confirmation_configure_advice_observer(observe_progression ? 2 : observe_advice) ||
	    !route_confirmation_configure_player_prefix(save_prerequisite ? "1" : prefix_actions) ||
	    (key_goal && exit_goal) || (segment_goal && (key_goal || exit_goal)) || (native_transition && !exit_goal) ||
	    !route_confirmation_configure_player_flight(player_flight, zero_thrust, destination, difficulty, boost, boost_control, respawns, observe_combat) ||
	    !route_confirmation_configure_key_goal(key_goal) ||
	    !route_confirmation_configure_segment_goal(segment_goal) ||
	    !route_confirmation_configure_exit_goal(exit_goal) ||
	    !route_confirmation_configure_speed(find_arg_value(argc, argv, "-route-confirm-speed-percent")) ||
	    (time_limit_text && !configure_time_limit(time_limit_text))) {
		fprintf(stderr,
		        "usage: %s -route-confirm-json-out <path> -level <number> "
		        "[-mission <name>] [-hogdir <dir>] "
		        "[-route-confirm-timeout-seconds <1..3600>] "
		        "[-route-confirm-checkpoint <mounted save path>] "
		        "[-route-confirm-key <blue|red|gold> | -route-confirm-segment <number>] "
		        "[-route-confirm-load-proof <path>] "
		        "[-route-confirm-checkpoint-out <mounted save path>] "
		        "[-route-confirm-save-first-prerequisite | -route-confirm-save-after-prerequisites <count|boost-release|reactor-first-hit|reactor-hit-count:N|timed-door-crossing|portal-crossing:ROOM:SIDE>] "
		        "[-route-confirm-exit-trigger <number>] [-route-confirm-native-transition] "
		        "[-route-confirm-player-flight [-route-confirm-zero-thrust] [-route-confirm-flight-difficulty <0..4>] "
		        "[-route-confirm-flight-respawns <0..7>] [-route-confirm-observe-combat] [-route-confirm-observe-advice | -route-confirm-observe-progression] "
		        "[-route-confirm-destination <ordinal> | -route-confirm-boost [-route-confirm-boost-control]]] "
		        "[-route-confirm-speed-percent <100..200>]\n",
		        argc > 0 ? argv[0] : "dxx-redux-d2-headless-route");
		return 1;
	}
	fprintf(stderr, "ROUTE-CONFIRM phase=runtime-init\n");
	if (!init_headless_runtime(argc, argv, error, sizeof(error))) {
		fprintf(stderr, "ROUTE-CONFIRM FAIL init %s\n",
		        error[0] ? error : "runtime initialization failed");
		return 1;
	}
	if (extra_dir && *extra_dir && !PHYSFS_addToSearchPath(extra_dir, 0)) {
		fprintf(stderr, "ROUTE-CONFIRM FAIL could not mount extra dir %s\n",
		        extra_dir);
		return 1;
	}
	readiness_phase("mission_load");
	fprintf(stderr, "ROUTE-CONFIRM phase=mission-load\n");
	if (!load_requested_mission(mission, error, sizeof(error))) {
		fprintf(stderr, "ROUTE-CONFIRM FAIL mission %s\n",
		        error[0] ? error : "mission load failed");
		return 1;
	}
	if ((level > 0 && level > Last_level) ||
	    (level < 0 && level < Last_secret_level)) {
		fprintf(stderr, "ROUTE-CONFIRM FAIL level %d outside mission range\n",
		        level);
		return 1;
	}
	d_srand_stream(D_RNG_SIM, ROUTE_CONFIRMATION_CANONICAL_SEED);
	d_srand_stream(D_RNG_FX, ROUTE_CONFIRMATION_CANONICAL_SEED);
	d_rand_reset_stream_call_count(D_RNG_SIM);
	d_rand_reset_stream_call_count(D_RNG_FX);
	Difficulty_level = player_flight ? route_confirmation_player_flight_difficulty() : 2;
	input_demo_set_skip_level_intro(1);
	/* Secret-level startup normally opens a modal stars-screen message.  Mark
	 * only the load itself as demo playback so the no-window executable takes
	 * the existing noninteractive branch, then restore normal simulation. */
	if (level < 0)
		Newdemo_state = ND_STATE_PLAYBACK;
	level_metadata_set_progress_callback(route_start_progress, nullptr);
	fprintf(stderr, "ROUTE-CONFIRM phase=level-load level=%d\n", level);
	readiness_phase("level_load");
	StartNewGame(level);
	if (level < 0)
		Newdemo_state = ND_STATE_NORMAL;
	if (readiness_proof) {
		// No route controller, robot deletion, invulnerability or granted keys.
		level_metadata_set_progress_callback(nullptr, nullptr);
		readiness["mission"] = Current_mission_filename;
		readiness["level"] = Current_level_num;
		readiness["level_file"] = Gamesave_current_filename;
		readiness["segments"] = Num_segments;
#ifdef DXX_XL_RUNTIME
		const auto level_source_sha256 = readiness_level_source_sha256(Gamesave_current_filename);
		if (!level_source_sha256.empty()) readiness["level_source_sha256"] = level_source_sha256;
		readiness["xl_active"] = xl_level_extensions_active() != 0;
		readiness["level_version"] = xl_source_level_version();
#else
		readiness["xl_active"] = false;
#endif
		readiness["frames"] = 0;
		readiness["difficulty"] = Difficulty_level;
		readiness["fixed_hz"] = 60;
		readiness["seed"] = ROUTE_CONFIRMATION_CANONICAL_SEED;
		readiness["assisted"] = false;
		readiness_phase("loaded");
		int remainder = 0;
		for (int frame = 0; frame < 120; ++frame) {
			remainder += F1_0;
			FrameTime = remainder / 60;
			remainder %= 60;
			calc_game_time();
			GameProcessFrame();
			if (Current_level_num != level || Player_is_dead || Endlevel_sequence) {
				readiness["stop"] = { { "frame", frame + 1 }, { "level", Current_level_num }, { "player_dead", Player_is_dead != 0 }, { "endlevel_sequence", Endlevel_sequence != 0 } };
				readiness_phase("simulation_failed");
				return 1;
			}
			readiness["frames"] = frame + 1;
		}
		readiness_phase("loaded_ticked");
		return 0;
	}
	nlohmann::ordered_json proof;
	if (load_proof) {
		proof = { { "mission", Current_mission_filename }, { "level", Current_level_num }, { "level_file", Gamesave_current_filename }, { "segments", Num_segments } };
#ifdef DXX_XL_RUNTIME
		proof["xl_active"] = xl_level_extensions_active() != 0;
		proof["level_version"] = xl_source_level_version();
		proof["game_version"] = xl_source_game_version();
#else
		proof["xl_active"] = false;
#endif
	}
	std::set<int> visited_segments;
	if (checkpoint) {
		const std::string expected_mission = Current_mission_filename;
		fprintf(stderr, "ROUTE-CONFIRM phase=checkpoint-restore\n");
		if (!PHYSFS_exists(checkpoint) ||
		    !state_restore_all_sub(const_cast<char *>(checkpoint), 0) ||
		    Current_level_num != level || expected_mission != Current_mission_filename ||
		    Game_mode != GM_NORMAL) {
			fprintf(stderr, "ROUTE-CONFIRM FAIL checkpoint restore or mission/level mismatch\n");
			return 1;
		}
	}
#ifdef DXX_GUIDEBOT_LIVE_ESCORT
	level_metadata_set_progress_callback(nullptr, nullptr);
	return test_guidebot_live_navigation(output, find_arg_value(argc, argv, "-escort-return-target"));
#endif
	fprintf(stderr, "ROUTE-CONFIRM phase=route-start\n");
	if (player_flight)
		route_confirmation_capture_start_member();
	if (!(checkpoint ? route_confirmation_start_from_current_state() : route_confirmation_start())) {
		fprintf(stderr, "ROUTE-CONFIRM FAIL start %s\n",
		        route_confirmation_get_summary()->problem);
	}
	level_metadata_set_progress_callback(nullptr, nullptr);
	fprintf(stderr, "ROUTE-CONFIRM phase=simulation\n");
	bool earned_prefix = false;
	while (!route_confirmation_is_terminal()) {
		route_confirmation_prepare_frame_time();
		calc_game_time();
		GameProcessFrame();
		const int actor = player_flight ? Players[Player_num].objnum : Buddy_objnum;
		if (load_proof && actor >= 0 && actor <= Highest_object_index &&
		    Objects[actor].segnum >= 0 && Objects[actor].segnum < Num_segments)
			visited_segments.insert(Objects[actor].segnum);
		if ((save_prerequisite || prefix_actions) && route_confirmation_finish_player_prefix())
			earned_prefix = true;
	}
	{
		const route_confirmation_summary *summary =
		    route_confirmation_get_summary();
		fprintf(stderr, "ROUTE-CONFIRM phase=result frames=%u\n", summary->frame_count);
		if (native_transition && summary->status == ROUTE_CONFIRMATION_CONFIRMED &&
		    !route_confirmation_run_exit_transition()) {
			fprintf(stderr, "ROUTE-CONFIRM FAIL requested native exit transition did not change level\n");
			return 1;
		}
		if (!route_confirmation_write_json(output, mission, level, error,
		                                   sizeof(error))) {
			fprintf(stderr, "ROUTE-CONFIRM FAIL %s\n", error);
			return 1;
		}
		printf("ROUTE-CONFIRM %s mission=%s level=%d frames=%u out=%s\n",
		       summary->status == ROUTE_CONFIRMATION_CONFIRMED ? "OK" : "FAIL",
		       mission && *mission ? mission : "d2", level,
		       summary->frame_count, output);
		if (checkpoint_out && (summary->status == ROUTE_CONFIRMATION_CONFIRMED || earned_prefix)) {
			char description[] = "Route verification checkpoint";
			if (!earned_prefix && !summary->transitioned_level && !route_confirmation_commit_player_position()) {
				fprintf(stderr, "ROUTE-CONFIRM FAIL could not commit verified player position\n");
				return 1;
			}
			stop_time();
			if (!state_save_all_sub(const_cast<char *>(checkpoint_out), description)) {
				fprintf(stderr, "ROUTE-CONFIRM FAIL could not save verified world\n");
				return 1;
			}
		}
		if (load_proof) {
			proof["visited_segments"] = visited_segments.size();
			std::ofstream stream(load_proof);
			stream << proof.dump(2) << '\n';
			stream.close();
			if (!stream) return 1;
		}
		fprintf(stderr, "ROUTE-CONFIRM phase=shutdown\n");
		args_exit();
		return summary->status == ROUTE_CONFIRMATION_CONFIRMED ? 0 : 2;
	}
}
