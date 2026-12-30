#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <nlohmann/json.hpp>
extern "C" {
#include "args.h"
#include "coop/coop_warp.h"
#include "object.h"
#include "config.h"
#include "dxxerror.h"
#include "game.h"
#include "u_mem.h"
#include "physfs.h"
#include "player.h"
#include "playsave.h"
#include "songs.h"
}
static void require(bool value, const char *message)
{
	if (!value) {
		std::fprintf(stderr, "FAIL: %s\n", message);
		std::exit(1);
	}
}
#include "../config_policy_fixture.hpp"
#include "../save_catalog_fixture.hpp"

static void test_coop_warp_targets()
{
	Game_mode = GM_MULTI_COOP;
	Player_num = 0;
	N_players = 3;
	for (int i = 0; i < N_players; ++i) {
		Players[i].objnum = i;
		Players[i].connected = CONNECT_PLAYING;
		Objects[i].type = OBJ_PLAYER;
		Objects[i].pos = {};
		Objects[i].pos.x = i * COOP_WARP_DISTANCE_THRESHOLD;
	}
	coop_warp_status warp{};
	coop_warp_reset();
	coop_warp_get_status(&warp);
	require(warp.available && warp.target_pnum == 1, "the local pilot is skipped");
	coop_warp_cycle_target();
	coop_warp_get_status(&warp);
	require(warp.available && warp.target_pnum == 2, "advance past the displayed teammate on the first long press");
	coop_warp_cycle_target();
	coop_warp_get_status(&warp);
	require(warp.available && warp.target_pnum == 1, "cycle back to the first teammate");
	Players[1].connected = CONNECT_DISCONNECTED;
	coop_warp_get_status(&warp);
	require(warp.available && warp.target_pnum == 2, "skip a disconnected teammate");
	Players[2].connected = CONNECT_DISCONNECTED;
	coop_warp_get_status(&warp);
	require(!warp.available, "hide warp when no teammates are available");
}

int main(int argc, char **argv)
{
	if (argc != 2) return 1;
	mem_init();
	error_init([](const char *message) { std::fprintf(stderr, "%s\n", message); });
	// Android accepts null when this native process has no Java Activity
	require(PHYSFS_init(nullptr) && PHYSFS_setWriteDir(".") && PHYSFS_mount(".", nullptr, 1), "initialize isolated config fixture directory");
	test_config_policy(argv[1]);
	test_save_catalog();
	test_coop_warp_targets();
	PHYSFS_deinit();
	return 0;
}
