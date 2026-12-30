#pragma once

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>

extern "C" {
#include "args.h"
#include "bm.h"
#include "config.h"
#include "game.h"
#include "gr.h"
#include "inferno.h"
#include "mission.h"
#include "physfsx.h"
#include "screens.h"
#include "texmerge.h"
#include "text.h"
}

#ifndef __ANDROID__
#include "headless_audio.h"

// Desktop tools skip the normal game shutdown path. Register each completed
// stage so failed loads and successful runs unwind in the same order
static inline void init_headless_filesystem(int argc, char *argv[])
{
	PHYSFSX_init(argc, argv);
	atexit(args_exit);
}

static void close_headless_game_data()
{
	stop_headless_audio();
	texmerge_close();
	gamedata_close();
	free_mission();
	PHYSFSX_removeArchiveContent();
}
#endif

static void load_headless_text()
{
	load_text();
#ifndef __ANDROID__
	atexit(free_text);
#endif
}

static void init_headless_game_data()
{
	gamedata_init();
#ifndef __ANDROID__
	atexit(close_headless_game_data);
#endif
}

static bool init_headless_screen(char *error, size_t error_size)
{
	if (grd_curscreen)
		return true;

	// The synthetic canvas borrows its storage for the lifetime of the worker
	static grs_screen screen{};
	static std::unique_ptr<unsigned char[]> pixels;
	const int width = SM_W(Game_screen_mode);
	const int height = SM_H(Game_screen_mode);
	if (width <= 0 || height <= 0) {
		snprintf(error, error_size, "invalid screen dimensions %dx%d", width, height);
		return false;
	}
	pixels.reset(new (std::nothrow) unsigned char[static_cast<size_t>(width) * height]());
	if (!pixels) {
		snprintf(error, error_size, "screen allocation failed");
		return false;
	}
	screen.sc_mode = Game_screen_mode;
	screen.sc_w = static_cast<short>(width);
	screen.sc_h = static_cast<short>(height);
	screen.sc_aspect = fixdiv(width * GameCfg.AspectX, height * GameCfg.AspectY);
	gr_init_canvas(&screen.sc_canvas, pixels.get(), BM_LINEAR, width, height);
	grd_curscreen = &screen;
	gr_set_current_canvas(nullptr);
	return true;
}

static void init_headless_game()
{
	Screen_mode = SCREEN_GAME;
	init_game();
#ifndef __ANDROID__
	atexit(close_game);
#endif
}
