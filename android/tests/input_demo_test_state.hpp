#pragma once

#include <string.h>

#include "input_demo_fixture.h"
#include "input_demo_test_support.hpp"

extern "C" {
#include "maths.h"
}

#ifndef DXX_INPUT_DEMO_BUILD_NUMBERi
#define DXX_INPUT_DEMO_BUILD_NUMBERi 0
#endif

#ifndef DXX_INPUT_DEMO_GIT_VERSION
#define DXX_INPUT_DEMO_GIT_VERSION "unknown"
#endif

inline const char *input_demo_test_game_name(void)
{
#if defined(INPUT_DEMO_TEST_D2)
	return "d2";
#else
	return "d1";
#endif
}

inline int input_demo_test_game_id(void)
{
#if defined(INPUT_DEMO_TEST_D2)
	return INPUT_DEMO_GAME_D2;
#else
	return INPUT_DEMO_GAME_D1;
#endif
}

inline int input_demo_test_build_number(void)
{
	return DXX_INPUT_DEMO_BUILD_NUMBERi;
}

inline const char *input_demo_test_git_version(void)
{
	return DXX_INPUT_DEMO_GIT_VERSION;
}

inline const char *input_demo_test_arch(void)
{
#if defined(__aarch64__) || defined(_M_ARM64)
	return "arm64";
#elif defined(__arm__) || defined(_M_ARM)
	return "arm";
#elif defined(__x86_64__) || defined(_M_X64)
	return "x86_64";
#elif defined(__i386__) || defined(_M_IX86)
	return "x86";
#else
	return "unknown";
#endif
}

inline const char *input_demo_test_rng_mode(void)
{
	return d_rand_get_replay_mode() == D_RAND_REPLAY_MODE_LCG_STATE ? "lcg_state" : "libc_reseed";
}

inline void fill_test_player_cfg(input_demo_player_cfg *player_cfg)
{
#if defined(INPUT_DEMO_TEST_D2)
	static const uint8_t primary_order[] = { 9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 255 };
	static const uint8_t secondary_order[] = { 9, 8, 4, 3, 1, 5, 0, 255, 7, 6, 2 };
#else
	static const uint8_t primary_order[] = { 4, 3, 2, 1, 0, 255, 16 };
	static const uint8_t secondary_order[] = { 4, 3, 1, 0, 255, 2 };
#endif

	input_demo_player_cfg_clear(player_cfg);
	player_cfg->auto_leveling = 1;
	player_cfg->persistent_debris = 1;
#if defined(INPUT_DEMO_TEST_D2)
	player_cfg->has_headlight_active_default = 1;
	player_cfg->headlight_active_default = 0;
#endif
	player_cfg->no_fire_autoselect = 1;
	player_cfg->cycle_autoselect_only = 1;
	player_cfg->select_after_fire = 0;
	player_cfg->classic_autoselect_weapon = 1;
	player_cfg->original_homing = 1;
	static_assert(sizeof(primary_order) <= sizeof(player_cfg->primary_order), "Primary weapon order too large");
	static_assert(sizeof(secondary_order) <= sizeof(player_cfg->secondary_order), "Secondary weapon order too large");
	player_cfg->primary_order_count = sizeof(primary_order);
	player_cfg->secondary_order_count = sizeof(secondary_order);
	memcpy(player_cfg->primary_order, primary_order, sizeof(primary_order));
	memcpy(player_cfg->secondary_order, secondary_order, sizeof(secondary_order));
}

inline void fill_test_frame_state(input_demo_result *result, int frame_index)
{
	input_demo_result_clear(result);
	result->has_game_time64 = 1;
	result->game_time64 = 3276 + (int64_t) frame_index * 3276;
	result->player0.present = 1;
	result->player0.energy = 67 - frame_index;
	result->player0.shields = 42 + frame_index;
	result->player0.score = 12500 + frame_index;
	result->player0.lives = 3;
	result->player0.laser_level = 1 + frame_index;
	result->player0.primary_weapon = 0;
	result->player0.secondary_weapon = frame_index;
	result->player0.primary_ammo[1] = (uint16_t) (200 + frame_index);
	result->player0.secondary_ammo[0] = (uint16_t) (4 + frame_index);
	result->position.present = 1;
	result->position.segment = 142 + frame_index;
	result->position.x = 12345678 + frame_index;
	result->position.y = -8765432 - frame_index;
	result->position.z = 3456789 + frame_index;
	result->position.has_forward = 1;
	result->position.fx = 65536;
	result->level_summary.present = 1;
	result->level_summary.robots_alive = 23 - frame_index;
	result->level_summary.robots_killed = 8 + frame_index;
	result->level_summary.hostages_remaining = 2;
	result->level_summary.powerups_remaining = 15 - frame_index;
	result->level_summary.control_center_destroyed = frame_index == 2 ? 1 : 0;
}

inline void fill_test_checkpoint_escort_state(input_demo_checkpoint_escort_state *escort_state)
{
	input_demo_checkpoint_escort_state_clear(escort_state);
	escort_state->valid = 1;
	escort_state->buddy_allowed_to_talk = 0;
	escort_state->buddy_last_seen_player = 1077412;
	escort_state->buddy_last_player_path_created = 899154;
	escort_state->escort_kill_object = 42;
	escort_state->escort_last_path_created = 1077412;
	escort_state->escort_goal_object = 11;
	escort_state->escort_special_goal = -1;
	escort_state->escort_goal_index = 31;
	escort_state->buddy_messages_suppressed = 1;
	escort_state->buddy_sorry_time = 262144;
	escort_state->looking_for_marker = -1;
	escort_state->last_buddy_key = 7;
	escort_state->last_buddy_message_time = 65536;
	escort_state->last_come_back_message_time = 899154;
	escort_state->buddy_last_missile_time = 524288;
	escort_state->escort_owner_player = -1;
}

inline int expect_test_checkpoint_escort_state(const std::string &context, const input_demo_checkpoint_escort_state *escort_state)
{
	if (!escort_state || !escort_state->valid)
		return report_failure(context + " checkpoint escort state missing");
	if (escort_state->buddy_allowed_to_talk != 0 ||
	    escort_state->buddy_last_seen_player != 1077412 ||
	    escort_state->buddy_last_player_path_created != 899154 ||
	    escort_state->escort_kill_object != 42 ||
	    escort_state->escort_last_path_created != 1077412 ||
	    escort_state->escort_goal_object != 11 ||
	    escort_state->escort_special_goal != -1 ||
	    escort_state->escort_goal_index != 31 ||
	    escort_state->buddy_messages_suppressed != 1 ||
	    escort_state->buddy_sorry_time != 262144 ||
	    escort_state->looking_for_marker != -1 ||
	    escort_state->last_buddy_key != 7 ||
	    escort_state->last_buddy_message_time != 65536 ||
	    escort_state->last_come_back_message_time != 899154 ||
	    escort_state->buddy_last_missile_time != 524288 ||
	    escort_state->escort_owner_player != -1)
		return report_failure(context + " checkpoint escort state mismatch");
	return 0;
}

inline void fill_test_checkpoint_thief_state(input_demo_checkpoint_thief_state *thief_state)
{
	input_demo_checkpoint_thief_state_clear(thief_state);
	thief_state->valid = 1;
	thief_state->stolen_item_index = 5;
	thief_state->re_init_thief_time = 1703936;
	thief_state->last_thief_hit_time = 1507328;
}

inline int expect_test_checkpoint_thief_state(const std::string &context, const input_demo_checkpoint_thief_state *thief_state)
{
	if (!thief_state || !thief_state->valid)
		return report_failure(context + " checkpoint thief state missing");
	if (thief_state->stolen_item_index != 5 ||
	    thief_state->re_init_thief_time != 1703936 ||
	    thief_state->last_thief_hit_time != 1507328)
		return report_failure(context + " checkpoint thief state mismatch");
	return 0;
}
