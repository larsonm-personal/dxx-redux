/*
 * android_gamepad_config.cpp -- Read controller_config.json (written by the
 * Setup-screen UI) and apply gamepad bindings to new pilot configs.
 *
 * This file is part of the two-layer virtual button/axis mapping model:
 *
 *   Physical input (Kotlin) -> virtual button/axis ID -> game action (kconfig)
 *
 * PlayerCfg.KeySettings[1][action_index] stores the virtual ID that the
 * game engine looks up when processing joystick events.  The virtual IDs
 * are shared with ControllerConfigModel.kt and android_virtual_gamepad.h
 *
 * The JNI entry point patches .plr files by calling plr_patch_keysettings()
 * with the engine's layout for the current game.
 *
 * Uses nlohmann/json for parsing.
 */

#ifdef ANDROID

#include <jni.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <string>
#include <cstring>
#include "shared/pilot_files.hpp"
#include <android/log.h>
#include <physfs.h>
#ifdef __cplusplus
extern "C" {
#endif
#include "android_log.h"
#ifdef __cplusplus
}
#endif

using json = nlohmann::json;

#define LOG_TAG   "DXX-GamepadCfg"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

/* Engine headers (C linkage) */
extern "C" {
#include "shared/android_gamepad_config.h"
#include "shared/android_graphics_options.h"
#include "shared/android_axis_mailbox.h"
#include "shared/kconfig_android_shared.h"
#include "playsave.h"
#include "shared/playsave_android_shared.h"
#include "kconfig.h"
#include "joy.h"

extern struct player_config PlayerCfg;
}

static const kconfig_android_layout *controller_layout()
{
#ifdef DXX_BUILD_DESCENT_II
	return kconfig_android_get_layout(KCONFIG_ANDROID_D2);
#else
	return kconfig_android_get_layout(KCONFIG_ANDROID_D1);
#endif
}

extern "C" void android_default_key_settings(ubyte *keyboard, ubyte *joystick, ubyte *mouse)
{
	std::memcpy(keyboard, DefaultKeySettings[0], MAX_CONTROLS);
	std::memcpy(joystick, DefaultKeySettings[1], MAX_CONTROLS);
	std::memcpy(mouse, DefaultKeySettings[2], MAX_CONTROLS);
	kconfig_android_apply_default_overrides(controller_layout(), joystick, MAX_CONTROLS);
}

static std::string controller_config_path()
{
	const char *write_dir = PHYSFS_getWriteDir();
	if (!write_dir || !write_dir[0])
		return std::string();
	std::string root(write_dir);
	while (!root.empty() && (root.back() == '/' || root.back() == '\\'))
		root.pop_back();
	const size_t slash = root.find_last_of("/\\");
	if (slash == std::string::npos)
		return std::string();
	root.resize(slash + 1);
	return root + "controller_config.json";
}

static int clamp_threshold_pct(int pct)
{
	if (pct < 5) pct = 5;
	if (pct > 95) pct = 95;
	return pct;
}

static int threshold_pct_to_axis_button_deadzone(int pct)
{
	return clamp_threshold_pct(pct) * 128 / 100;
}

static int threshold_pct_to_playercfg_deadzone(int pct, int scale)
{
	int raw_deadzone = threshold_pct_to_axis_button_deadzone(pct);
	int value = (raw_deadzone + scale / 2) / scale;
	if (value < 0) value = 0;
	if (value > 16) value = 16;
	return value;
}

static bool json_int_in_range(const json &value, int minimum, int maximum,
                              int *result)
{
	if (!result || !value.is_number_integer())
		return false;
	const int64_t parsed = value.get<int64_t>();
	if (parsed < minimum || parsed > maximum)
		return false;
	*result = static_cast<int>(parsed);
	return true;
}

static bool json_byte_array(const json &value, ubyte *output, size_t count)
{
	if (!output || !value.is_array() || value.size() != count)
		return false;
	for (size_t index = 0; index < value.size(); ++index) {
		int parsed;
		if (!json_int_in_range(value[index], 0, 255, &parsed))
			return false;
		output[index] = static_cast<ubyte>(parsed);
	}
	return true;
}

/*
 * Read controller_config.json and apply key_settings arrays + control type
 * into the current PlayerCfg.  Returns true if a config was loaded.
 */
static bool load_config_into_playercfg(void)
{
	const std::string config_path = controller_config_path();
	if (config_path.empty())
		return false;
	std::ifstream ifs(config_path);
	struct player_config staged;
	int staged_axis_deadzone[ANDROID_AXIS_MAILBOX_AXIS_BUTTON_COUNT] = {};
	int axis_pct[ANDROID_AXIS_MAILBOX_AXIS_BUTTON_COUNT] = {};
	int control_type;
	int automap_free_flight;
	json cfg;
	const auto *layout = controller_layout();
	if (!ifs.is_open())
		return false;
	staged = PlayerCfg;

	/* D1 and D2 have different kconfig indices and table sizes */
#ifdef DXX_BUILD_DESCENT_II
	const char *joy_key = "key_settings_joystick_d2";
	const char *keyboard_key = "key_settings_keyboard_d2";
#else
	const char *joy_key = "key_settings_joystick_d1";
	const char *keyboard_key = "key_settings_keyboard_d1";
#endif
	static const struct {
		const char *name;
		int axis;
	} axis_map[] = {
		{ "LS_X", 0 },
		{ "LS_Y", 1 },
		{ "RS_X", 2 },
		{ "RS_Y", 3 },
		{ "LT", 4 },
		{ "RT", 5 },
		{ "BRAKE", 11 },
		{ "GAS", 12 },
	};
	static const struct {
		int keysettings_index;
		int deadzone_index;
		int scale;
	} analog_deadzone_map[] = {
		{ 15, 0, 8 },
		{ 13, 1, 8 },
		{ 17, 2, 8 },
		{ 19, 3, 8 },
		{ 21, 4, 8 },
		{ 23, 5, 3 },
	};

	try {
		int version;
		cfg = json::parse(ifs);
		if (!cfg.is_object() || !cfg.contains("version") ||
		    // Keep synchronized with ControllerConfigStore.kt
		    !json_int_in_range(cfg["version"], 7, 7, &version) ||
		    !cfg.contains(joy_key) ||
		    !json_byte_array(cfg[joy_key], staged.KeySettings[1], layout->joystick_size) ||
		    !cfg.contains(keyboard_key) ||
		    !json_byte_array(cfg[keyboard_key], staged.KeySettings[0], layout->settings_size) ||
		    !cfg.contains("control_type") ||
		    !json_int_in_range(cfg["control_type"], 0, 3, &control_type) ||
		    !cfg.contains("automap_free_flight") ||
		    !json_int_in_range(cfg["automap_free_flight"], 0, 1, &automap_free_flight) ||
		    !cfg.contains("thresholds") || !cfg["thresholds"].is_object())
			return false;
		staged.ControlType = static_cast<ubyte>(control_type);
		staged.AutomapFreeFlight = static_cast<ubyte>(automap_free_flight);
		for (size_t i = 0; i < sizeof(axis_map) / sizeof(axis_map[0]); ++i) {
			int pct;
			if (axis_map[i].axis >= 11 && !cfg["thresholds"].contains(axis_map[i].name))
				pct = 30;
			else if (!cfg["thresholds"].contains(axis_map[i].name) ||
			         !json_int_in_range(cfg["thresholds"][axis_map[i].name], 0, 95, &pct))
				return false;
			axis_pct[axis_map[i].axis] = pct;
			staged_axis_deadzone[axis_map[i].axis] =
			    threshold_pct_to_axis_button_deadzone(pct);
		}
		for (size_t i = 0; i < sizeof(analog_deadzone_map) / sizeof(analog_deadzone_map[0]); ++i) {
			const int bound_axis = staged.KeySettings[1][analog_deadzone_map[i].keysettings_index];
			if ((bound_axis >= 0 && bound_axis < 6) || bound_axis == 11 || bound_axis == 12)
				staged.JoystickDead[analog_deadzone_map[i].deadzone_index] =
				    threshold_pct_to_playercfg_deadzone(
				        axis_pct[bound_axis], analog_deadzone_map[i].scale);
		}
	} catch (...) {
		return false;
	}

	PlayerCfg = staged;
	for (const auto &entry : axis_map) {
		const int axis = entry.axis;
		joy_axis_button_deadzone[axis] = staged_axis_deadzone[axis];
		android_axis_mailbox_set_button_deadzone(axis, staged_axis_deadzone[axis]);
	}
	return true;
}

static void apply_android_virtual_axis_defaults(void)
{
	/* Virtual gyro axes: only apply defaults if the user's config didn't
	 * specify values for these slots.  A half-axis combiner or explicit
	 * axis binding writes a real value (< 0xFF); clobbering it with the
	 * gyro axis would orphan the user's mapping. */
	if (PlayerCfg.KeySettings[1][19] == 0xFF)
		PlayerCfg.KeySettings[1][19] = 7; /* Slide U/D = axis 7 (SU) */
	if (PlayerCfg.KeySettings[1][21] == 0xFF)
		PlayerCfg.KeySettings[1][21] = 6; /* Bank L/R  = axis 6 (BK) */
}

extern "C" int android_reload_live_gamepad_config(void)
{
	if (!load_config_into_playercfg())
		return 0;

	apply_android_virtual_axis_defaults();
	LOGI("Reloaded live controller config: joy[1]=%d joy[19]=%d joy[21]=%d ctl=%d",
	     PlayerCfg.KeySettings[1][1], PlayerCfg.KeySettings[1][19],
	     PlayerCfg.KeySettings[1][21], PlayerCfg.ControlType);
	debug_log(DLOG_GAME,
	          "[joy-map] reload ctl=%d pitch=%d turn=%d slide=%d throttle=%d\n",
	          PlayerCfg.ControlType,
	          PlayerCfg.KeySettings[1][13],
	          PlayerCfg.KeySettings[1][15],
	          PlayerCfg.KeySettings[1][17],
	          PlayerCfg.KeySettings[1][23]);
	return 1;
}

/* A new pilot starts with Android bindings. An existing pilot keeps saved
 * assignments if the launcher settings are unavailable */
extern "C" void android_apply_gamepad_defaults(void)
{
	PlayerCfg.ControlType = CONTROL_USING_JOYSTICK;
	PlayerCfg.AutomapFreeFlight = 1;
	if (!android_reload_live_gamepad_config()) {
		LOGI("No valid controller config, keeping pilot bindings");
		apply_android_virtual_axis_defaults();
	}
	kc_set_controls();
	android_graphics_apply_pilot_defaults();
}

/* -- JNI entry point: patch all .plr files ----------------------- */

static int patch_all_plr_files(const pilot_files &files,
                               const ubyte *kb, int kb_len, const ubyte *joy, int joy_len,
                               const ubyte *mouse, int mouse_len, int control_type)
{
	if (!files.complete)
		return -1;
	int total = 0;
	for (const auto &path : files.plr)
		total += plr_patch_keysettings(path.c_str(), kb, kb_len, joy, joy_len, mouse, mouse_len, control_type);
	LOGI("Patched controls in %d of %zu pilot file(s) in %s", total, files.plr.size(), pilot_directory);
	return total;
}

extern "C" JNIEXPORT jint JNICALL
PILOT_JNI(NativePilotPatcher, nativePatchPilotFiles)(
    JNIEnv *env, jclass, jstring jfilesDir, jbyteArray jjoy, jbyteArray jkb, jint controlType)
{
	ubyte joy[KCONFIG_ANDROID_MAX_SETTINGS], kb[KCONFIG_ANDROID_MAX_SETTINGS];
	const auto joy_len = std::min<jsize>(env->GetArrayLength(jjoy), sizeof(joy));
	const auto kb_len = std::min<jsize>(env->GetArrayLength(jkb), sizeof(kb));
	env->GetByteArrayRegion(jjoy, 0, joy_len, reinterpret_cast<jbyte *>(joy));
	if (env->ExceptionCheck())
		return -1;
	env->GetByteArrayRegion(jkb, 0, kb_len, reinterpret_cast<jbyte *>(kb));
	if (env->ExceptionCheck())
		return -1;
	return patch_all_plr_files(pilot_files(env, jfilesDir), kb, kb_len, joy, joy_len, nullptr, 0, controlType);
}

/* -- JNI: reset all pilot files to engine defaults ------------ */

extern "C" JNIEXPORT jint JNICALL
PILOT_JNI(NativePilotPatcher, nativeResetToDefaults)(JNIEnv *env, jclass, jstring jfilesDir)
{
	ubyte kb[MAX_CONTROLS], joy[MAX_CONTROLS], mouse[MAX_CONTROLS];
	android_default_key_settings(kb, joy, mouse);
	return patch_all_plr_files(pilot_files(env, jfilesDir), kb, MAX_CONTROLS, joy, MAX_CONTROLS,
	                           mouse, MAX_CONTROLS, CONTROL_USING_JOYSTICK);
}

/* Build one KeySettings array from parallel (index, value) pairs */
extern "C" JNIEXPORT jbyteArray JNICALL
PILOT_JNI(NativePilotPatcher, nativeBuildSettings)(
    JNIEnv *env, jclass, jintArray jindices, jintArray jvalues, jboolean joystick)
{
	const jsize count = std::min<jsize>(env->GetArrayLength(jindices), env->GetArrayLength(jvalues));
	std::vector<jint> indices(count), values(count);
	if (count) {
		env->GetIntArrayRegion(jindices, 0, count, indices.data());
		if (env->ExceptionCheck())
			return nullptr;
		env->GetIntArrayRegion(jvalues, 0, count, values.data());
		if (env->ExceptionCheck())
			return nullptr;
	}

	const auto *layout = controller_layout();
	const jsize size = joystick ? layout->joystick_size : layout->settings_size;
	ubyte out[KCONFIG_ANDROID_MAX_SETTINGS];
	if (joystick)
		kconfig_android_fill_joy_settings(layout, indices.data(), values.data(), count, out, size);
	else
		kconfig_android_fill_kb_settings(DefaultKeySettings[0], indices.data(), values.data(), count, out, size);

	jbyteArray result = env->NewByteArray(size);
	if (result)
		env->SetByteArrayRegion(result, 0, size, reinterpret_cast<const jbyte *>(out));
	return result;
}

#endif /* ANDROID */
