#include "headless_args.hpp"
#include "headless_diagnostics.h"
#include <stdio.h>
#include <string.h>
#include <memory>

#include <SDL.h>

#include "input_demo_assets.h"
#include "input_demo_fp_env.h"
#include "input_demo_hooks.h"
#include "input_demo_rng_trace.h"
#include "input_demo_start.h"
#include "input_demo_replay.h"
#include "input_demo_state_trace.h"
#include "input_demo_world_trace.h"

extern "C" {
#include "args.h"
#include "bm.h"
#include "config.h"
#include "console.h"
#include "digi.h"
#ifdef DXX_BUILD_DESCENT_II
#include "d1_in_d2/d1_in_d2.h"
#endif
#include "dxxerror.h"
#include "game.h"
#include "gr.h"
#include "inferno.h"
#include "messagebox.h"
#include "physfsx.h"
#include "piggy.h"
#include "player.h"
#include "playsave.h"
#include "screens.h"
#include "songs.h"
#include "timer.h"
#include "texmerge.h"
#include "text.h"
#include "u_mem.h"
}

#ifdef inline
#undef inline
#endif

#include "headless_runtime.hpp"

#ifdef DXX_BUILD_DESCENT_II
#define HEADLESS_GAME_NAME "d2"
#else
#define HEADLESS_GAME_NAME "d1"
#endif

static bool read_optional_arg(int argc, char *argv[], const char *name, const char *&value)
{
	const int index = find_arg_index(argc, argv, name);
	if (index >= 0 && index + 1 == argc) {
		fprintf(stderr, "HEADLESS-RUN FAIL args missing value for %s\n", name);
		return false;
	}
	value = index >= 0 ? argv[index + 1] : nullptr;
	return true;
}

static int init_headless_runtime(int argc, char *argv[], int console_output_mode, char *error, size_t error_size)
{
	if (!input_demo_configure_startup_fp_environment(error, error_size))
		return 0;
	mem_init();
	error_init(headless_error);
	set_warn_func(headless_warning);
	init_headless_filesystem(argc, argv);
	if (console_output_mode == 1)
		GameArg.DbgVerbose = -1;
	con_init();
	if (GameArg.SysShowCmdHelp) {
		snprintf(error, error_size, "%s", "help requested");
		return 0;
	}
	if (!PHYSFSX_checkSupportedArchiveTypes()) {
		snprintf(error, error_size, "%s", "archive type check failed");
		return 0;
	}
#ifdef DXX_BUILD_DESCENT_II
	if (!d1_in_d2_init_base_resources(2)) {
		snprintf(error, error_size, "%s",
		         "could not find descent2.hog or d2demo.hog; pass -hogdir <dir> with Descent 2 data files");
		return 0;
	}
#else
	if (!input_demo_assets_mount("d1_hog", "descent.hog", 1)) {
		snprintf(error, error_size, "%s",
		         "could not find descent.hog; pass -hogdir <dir> with Descent data files");
		return 0;
	}
#endif
	load_headless_text();
	ReadConfigFile();
	if (!init_headless_audio()) {
		snprintf(error, error_size, "%s", "audio init failed");
		return 0;
	}
	PHYSFSX_addArchiveContent();
#ifdef DXX_BUILD_DESCENT_II
	gr_use_palette_table(d1_in_d2_startup_palette());
#else
	{
		char palette[] = "palette.256";
		gr_use_palette_table(palette);
	}
#endif
	init_headless_game_data();
	texmerge_init(10);
#ifdef DXX_BUILD_DESCENT_II
	d1_in_d2_init_startup_bitmaps();
#endif
	if (!init_headless_screen(error, error_size))
		return 0;
	init_headless_game();
	// Headless runs bypass pilot selection but still need valid player defaults
	new_player_config();
	Players[Player_num].callsign[0] = '\0';
	GameArg.SysUseNiceFPS = 0;
	GameArg.SysInputDemoNoRender = 1;
	return 1;
}

int main(int argc, char *argv[])
{
	char error[256] = "";
	const char *demo_path = find_arg_value(argc, argv, "-inputdemo-replay");
	const char *actual_result_path, *state_log_path, *rng_trace_path, *console_output_value;
	int console_output_mode = 2;
	char mission_name[64] = "";
	char start_mode[32] = "";
	char result_path[260] = "";
	int level_num = 0;
	int difficulty = 0;
	unsigned int frame_count = 0;

	if (!demo_path) {
		fprintf(stderr, "usage: %s -inputdemo-replay <demo.dximdemo> [-inputdemo-actual-result <actual_result.json>] [-inputdemo-state-log <actual_state.jsonl>] [-inputdemo-rng-trace <actual_rngtrace.jsonl>] [-headless-console-output <1|2>]\n", argc > 0 ? argv[0] : "dxx-redux-" HEADLESS_GAME_NAME "-headless");
		return 1;
	}
	if (!read_optional_arg(argc, argv, "-inputdemo-actual-result", actual_result_path) ||
	    !read_optional_arg(argc, argv, "-inputdemo-state-log", state_log_path) ||
	    !read_optional_arg(argc, argv, "-inputdemo-rng-trace", rng_trace_path) ||
	    !read_optional_arg(argc, argv, "-headless-console-output", console_output_value))
		return 1;
	if (console_output_value &&
	    (!parse_headless_int(console_output_value, console_output_mode) ||
	     (console_output_mode != 1 && console_output_mode != 2))) {
		fprintf(stderr, "HEADLESS-RUN FAIL args invalid -headless-console-output (use 1 or 2)\n");
		return 1;
	}
	if (!init_headless_runtime(argc, argv, console_output_mode, error, sizeof(error))) {
		fprintf(stderr, "HEADLESS-RUN FAIL init %s\n", error[0] ? error : "runtime init failed");
		return 1;
	}

	if (!input_demo_load_replay_from_path(demo_path, error, sizeof(error))) {
		fprintf(stderr, "HEADLESS-RUN FAIL load %s\n", error[0] ? error : "replay load failed");
		return 1;
	}
	if (actual_result_path)
		input_demo_replay_set_actual_result_path(actual_result_path);
	if (rng_trace_path && !input_demo_rng_trace_start_replay(rng_trace_path, error, sizeof(error))) {
		fprintf(stderr, "HEADLESS-RUN FAIL rng trace %s\n", error[0] ? error : "rng trace start failed");
		input_demo_replay_unload();
		return 1;
	}
	snprintf(mission_name, sizeof(mission_name), "%s",
	         input_demo_replay_mission() ? input_demo_replay_mission() : "");
	snprintf(start_mode, sizeof(start_mode), "%s",
	         input_demo_replay_start_mode() ? input_demo_replay_start_mode() : "");
	level_num = input_demo_replay_level();
	difficulty = input_demo_replay_difficulty();
	frame_count = (unsigned int) input_demo_replay_frame_count();
	if (input_demo_replay_actual_result_path())
		snprintf(result_path, sizeof(result_path), "%s", input_demo_replay_actual_result_path());
	if (state_log_path && !input_demo_state_trace_start_replay(state_log_path, error, sizeof(error))) {
		fprintf(stderr, "HEADLESS-RUN FAIL state trace %s\n", error[0] ? error : "state trace start failed");
		input_demo_replay_unload();
		return 1;
	}
	if (input_demo_start_loaded_replay()) {
		fprintf(stderr, "HEADLESS-RUN FAIL start replay\n");
		return 1;
	}
	while (input_demo_replay_is_loaded()) {
		timer_update();
		if (!input_demo_step_replay_frame())
			break;
	}
	if (input_demo_replay_is_loaded()) {
		input_demo_trace_boundary("aborted");
		input_demo_replay_unload();
	}
	if (!input_demo_replay_actual_result_written()) {
		fprintf(stderr, "HEADLESS-RUN FAIL replay aborted or terminal result was not written\n");
		return 1;
	}

	printf("HEADLESS-RUN OK game=" HEADLESS_GAME_NAME " mission=%s level=%d difficulty=%d start_mode=%s frames=%u result=%s\n",
	       mission_name,
	       level_num,
	       difficulty,
	       start_mode,
	       frame_count,
	       result_path[0] ? result_path : "<none>");
	return 0;
}
