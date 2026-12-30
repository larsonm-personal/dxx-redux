/*
 * android_pilot_prefs.cpp -- JNI wrapper for launcher-side engine preferences
 * stored in pilot-related files.
 *
 * File format knowledge stays in playsave.c so Kotlin does not duplicate the
 * D1/D2 player-file layouts.
 */

#ifdef ANDROID

#include <jni.h>
#include <cctype>
#include <initializer_list>
#include <map>
#include <android/log.h>

#include "shared/pilot_files.hpp"
#include "shared/pilot_pref_transaction.h"

extern "C" {
#include "game.h"
#include "playsave.h"
#include "shared/playsave_android_shared.h"
}

#define LOG_TAG   "DXX-PilotPrefs"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

#define JNI_FUNC(method) PILOT_JNI(NativePilotPreferences, method)

struct selected_pilot {
	const char *plr = nullptr;
	const char *plx = nullptr;
	bool multiple = false;
};

static std::string pilot_identity(const std::string &path)
{
	// File extensions are fixed and a pilot's two files share a directory
	std::string name = path.substr(0, path.size() - 4);
	for (char &ch : name)
		ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
	return name;
}

static selected_pilot select_pilot(const pilot_files &files)
{
	// Prefer one complete profile to mixing settings from two unrelated pilots
	std::map<std::string, const char *> options;
	for (const auto &path : files.plx)
		options.emplace(pilot_identity(path), path.c_str());

	const bool multiple = files.plr.size() > 1 || files.plx.size() > 1;
	for (const auto &path : files.plr) {
		const auto found = options.find(pilot_identity(path));
		if (found != options.end())
			return { path.c_str(), found->second, multiple };
	}

	// D1 stores cockpit mode in the PLX, D2 in the PLR
	const char *plr = files.plr.empty() ? nullptr : files.plr.front().c_str();
	const char *plx = files.plx.empty() ? nullptr : files.plx.front().c_str();
	const bool unmatched = plr && plx;
#ifdef DXX_BUILD_DESCENT_II
	return { plr, plr ? nullptr : plx, multiple || unmatched };
#else
	return { plx ? nullptr : plr, plx, multiple || unmatched };
#endif
}

static int patch_pilots(const pilot_files &files, void *ctx, pilot_pref_patch_fn patch_plx,
                        pilot_pref_patch_fn patch_plr = nullptr)
{
	if (!files.complete)
		return -1;

	std::vector<pilot_pref_patch_target> targets;
	for (const auto &path : files.plx)
		targets.push_back({ path.c_str(), patch_plx, ctx });
	if (patch_plr) {
		for (const auto &path : files.plr)
			targets.push_back({ path.c_str(), patch_plr, ctx });
	}
	return pilot_pref_patch_transaction(targets.data(), targets.size());
}

static jintArray preferences(JNIEnv *env, std::initializer_list<jint> values)
{
	const auto size = static_cast<jsize>(values.size());
	jintArray result = env->NewIntArray(size);
	if (result)
		env->SetIntArrayRegion(result, 0, size, values.begin());
	return result;
}

struct write_ctx {
	int cockpit_mode;
	int auto_leveling;
	int show_counts;
	int show_boss_health_bar;
	int map_cheats_accessible;
	int headlight_active_default;
	int reset_autoselect_only_once;
	int original_homing; // -1 leaves the existing preference unchanged
};

struct visual_write_ctx {
	int alpha_effects;
	int dynlight_color;
};

struct original_homing_write_ctx {
	int original_homing;
};

struct music_write_ctx {
	int source;
	int prefer_mission;
	int play_order;
	int volume;
};

static int write_visual_visitor(const char *path, void *ctx)
{
	struct visual_write_ctx *wc = (struct visual_write_ctx *) ctx;
	return plx_write_visual_prefs(path, wc->alpha_effects, wc->dynlight_color);
}

static int write_original_homing_visitor(const char *path, void *ctx)
{
	struct original_homing_write_ctx *wc = (struct original_homing_write_ctx *) ctx;
	return plx_write_original_homing(path, wc->original_homing);
}

static int write_music_visitor(const char *path, void *ctx)
{
	struct music_write_ctx *wc = (struct music_write_ctx *) ctx;
	return plx_write_music_prefs(path, wc->source, wc->prefer_mission, wc->play_order, wc->volume);
}

static int write_player_prefs(const char *path, void *ctx)
{
	const auto &prefs = *static_cast<write_ctx *>(ctx);
#ifdef DXX_BUILD_DESCENT_II
	return plr_patch_cockpit_autolevel(path, prefs.cockpit_mode, prefs.auto_leveling, prefs.headlight_active_default);
#else
	return plr_patch_autoleveling(path, prefs.auto_leveling);
#endif
}

static int write_option_prefs(const char *path, void *ctx)
{
	const auto &prefs = *static_cast<write_ctx *>(ctx);
#ifndef DXX_BUILD_DESCENT_II
	if (plx_write_cockpit_mode(path, prefs.cockpit_mode) != 1)
		return 0;
#endif
	return plx_write_hud_prefs(path, prefs.show_counts, prefs.show_boss_health_bar, prefs.map_cheats_accessible) == 1 &&
	       (!prefs.reset_autoselect_only_once || plx_reset_autoselect_only_once(path) == 1) &&
	       (prefs.original_homing < 0 || plx_write_original_homing(path, prefs.original_homing) == 1);
}

extern "C" JNIEXPORT jintArray JNICALL
JNI_FUNC(nativeReadEnginePrefs)(JNIEnv *env, jclass, jstring jfilesDir)
{
	const pilot_files files(env, jfilesDir);
	if (env->ExceptionCheck())
		return nullptr;
	const auto pilot = select_pilot(files);
	int cockpit, leveling, counts, health, cheats, headlight = 0;
	android_get_default_pilot_prefs(&cockpit, &leveling);
	android_get_default_hud_prefs(&counts, &health, &cheats);
#ifdef DXX_BUILD_DESCENT_II
	if (pilot.plr)
		plr_read_cockpit_autolevel(pilot.plr, &cockpit, &leveling, &headlight);
#else
	if (pilot.plr)
		plr_read_autoleveling(pilot.plr, &leveling);
	if (pilot.plx)
		plx_read_cockpit_mode(pilot.plx, &cockpit);
#endif
	if (pilot.plx)
		plx_read_hud_prefs(pilot.plx, &counts, &health, &cheats);

	LOGI("nativeReadEnginePrefs: has_pilot=%d cockpit=%d autolevel=%d counts=%d boss_health=%d map_cheats=%d headlight_default=%d",
	     pilot.plr || pilot.plx, cockpit, leveling, counts, health, cheats, headlight);
	return preferences(env, { pilot.plr || pilot.plx, cockpit, !!leveling, !!counts, !!health, !!headlight, !!cheats, pilot.multiple });
}

extern "C" JNIEXPORT jint JNICALL
JNI_FUNC(nativeWriteEnginePrefs)(JNIEnv *env,
                                 jclass,
                                 jstring jfilesDir,
                                 jint cockpitMode,
                                 jboolean autoLeveling,
                                 jboolean showRobotHostageCounts,
                                 jboolean showBossHealthBar,
                                 jboolean mapCheatsAccessible,
                                 jboolean headlightActiveDefault,
                                 jboolean resetAutoselectOnlyOnce, jint originalHoming)
{
	if (!jfilesDir || !cockpit_mode_is_persistable(cockpitMode)) {
		LOGI("nativeWriteEnginePrefs: rejected cockpit mode %d", cockpitMode);
		return -1;
	}
	write_ctx wc = { cockpitMode, autoLeveling, showRobotHostageCounts, showBossHealthBar,
		             mapCheatsAccessible, headlightActiveDefault, resetAutoselectOnlyOnce, originalHoming };
	const pilot_files files(env, jfilesDir);
	const int total = patch_pilots(files, &wc, write_option_prefs, write_player_prefs);
	LOGI("nativeWriteEnginePrefs: cockpit=%d autolevel=%d counts=%d boss_health=%d map_cheats=%d headlight_default=%d patched=%d",
	     wc.cockpit_mode, wc.auto_leveling, wc.show_counts, wc.show_boss_health_bar, wc.map_cheats_accessible, wc.headlight_active_default, total);
	return total;
}

extern "C" JNIEXPORT jintArray JNICALL
JNI_FUNC(nativeReadVisualPrefs)(JNIEnv *env, jclass, jstring jfilesDir)
{
	const pilot_files files(env, jfilesDir);
	if (env->ExceptionCheck())
		return nullptr;
	const char *path = select_pilot(files).plx;
	int alpha, dynlight;
	android_get_default_visual_prefs(&alpha, &dynlight);
	if (path)
		plx_read_visual_prefs(path, &alpha, &dynlight);
	LOGI("nativeReadVisualPrefs: has_pilot=%d alpha=%d dynlight=%d", path != nullptr, alpha, dynlight);
	return preferences(env, { path != nullptr, !!alpha, !!dynlight });
}

extern "C" JNIEXPORT jintArray JNICALL
JNI_FUNC(nativeReadOriginalHomingPrefs)(JNIEnv *env, jclass, jstring jfilesDir)
{
	const pilot_files files(env, jfilesDir);
	if (env->ExceptionCheck())
		return nullptr;
	const char *path = select_pilot(files).plx;
	int original = 1;
	if (path)
		plx_read_original_homing(path, &original);
	LOGI("nativeReadOriginalHomingPrefs: has_pilot=%d original_homing=%d", path != nullptr, original);
	return preferences(env, { path != nullptr, !!original });
}

extern "C" JNIEXPORT jint JNICALL
JNI_FUNC(nativeWriteOriginalHomingPrefs)(JNIEnv *env,
                                         jclass,
                                         jstring jfilesDir,
                                         jboolean originalHoming)
{
	original_homing_write_ctx wc = { originalHoming };
	const pilot_files files(env, jfilesDir);
	const int total = patch_pilots(files, &wc, write_original_homing_visitor);
	LOGI("nativeWriteOriginalHomingPrefs: original_homing=%d patched=%d",
	     wc.original_homing, total);
	return total;
}

extern "C" JNIEXPORT jint JNICALL
JNI_FUNC(nativeWriteVisualPrefs)(JNIEnv *env,
                                 jclass,
                                 jstring jfilesDir,
                                 jboolean alphaEffects,
                                 jboolean dynlightColor)
{
	visual_write_ctx wc = { alphaEffects, dynlightColor };
	const pilot_files files(env, jfilesDir);
	const int total = patch_pilots(files, &wc, write_visual_visitor);
	LOGI("nativeWriteVisualPrefs: alpha=%d dynlight=%d patched=%d", wc.alpha_effects, wc.dynlight_color, total);
	return total;
}

extern "C" JNIEXPORT jintArray JNICALL
JNI_FUNC(nativeReadMusicPrefs)(JNIEnv *env, jclass, jstring jfilesDir)
{
	const pilot_files files(env, jfilesDir);
	if (env->ExceptionCheck())
		return nullptr;
	const char *path = select_pilot(files).plx;
	int source, prefer, order, volume;
	android_get_default_music_prefs(&source, &prefer, &order, &volume);
	if (path)
		plx_read_music_prefs(path, &source, &prefer, &order, &volume);
	LOGI("nativeReadMusicPrefs: has_pilot=%d source=%d prefer=%d play_order=%d volume=%d",
	     path != nullptr, source, prefer, order, volume);
	return preferences(env, { path != nullptr, source, !!prefer, order, volume });
}

extern "C" JNIEXPORT jint JNICALL
JNI_FUNC(nativeWriteMusicPrefs)(JNIEnv *env,
                                jclass,
                                jstring jfilesDir,
                                jint source,
                                jboolean preferMission,
                                jint playOrder,
                                jint volume)
{
	music_write_ctx wc = { source, preferMission, playOrder, volume };
	const pilot_files files(env, jfilesDir);
	const int total = patch_pilots(files, &wc, write_music_visitor);
	LOGI("nativeWriteMusicPrefs: source=%d prefer=%d play_order=%d volume=%d patched=%d",
	     wc.source, wc.prefer_mission, wc.play_order, wc.volume, total);
	return total;
}

#endif
