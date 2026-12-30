/*
 * android_autoselect.cpp -- JNI wrapper for weapon autoselect ordering
 * editor in the launcher.
 *
 * File format knowledge lives in playsave.c (D2 binary .plr) and
 * playsave.c (D1 text .plx).  Weapon names come from text.h.
 * Default orderings come from weapon.c.
 *
 * This file handles: JNI marshaling, pilot file scanning, and
 * dispatching to the appropriate playsave.c functions.
 */

#ifdef ANDROID

#include <jni.h>
#include <cstring>
#include <array>
#include <tuple>
#include "shared/pilot_files.hpp"
#include "shared/pilot_pref_transaction.h"
#include <sys/stat.h>
#include <android/log.h>

/* Use built-in English strings so text.h macros return literals
 * without needing the game's text resource files loaded. */
#define USE_BUILTIN_ENGLISH_TEXT_STRINGS

extern "C" {
#include "dxxerror.h"
#include "playsave.h"
#include "weapon.h"
#include "text.h"
}

#define LOG_TAG   "DXX-Autoselect"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

#define JNI_FUNC(method) PILOT_JNI(NativeAutoselectPatcher, method)

/* Order array lengths.  Shared constants: keep in sync with playsave.h */
#ifdef DXX_BUILD_DESCENT_II
#define PRIM_ORDER_LEN (MAX_PRIMARY_WEAPONS + 1)   /* 11 */
#define SEC_ORDER_LEN  (MAX_SECONDARY_WEAPONS + 1) /* 11 */
#else
#define PRIM_ORDER_LEN (MAX_PRIMARY_WEAPONS + 2)   /* 7 */
#define SEC_ORDER_LEN  (MAX_SECONDARY_WEAPONS + 1) /* 6 */
#endif

struct weapon_orders {
	std::array<ubyte, PRIM_ORDER_LEN> primary;
	std::array<ubyte, SEC_ORDER_LEN> secondary;

	bool operator==(const weapon_orders &other) const
	{
		return primary == other.primary && secondary == other.secondary;
	}

	bool read(const char *path)
	{
#ifdef DXX_BUILD_DESCENT_II
		return plr_read_weapon_order(path, primary.data(), primary.size(), secondary.data(), secondary.size());
#else
		return plx_read_weapon_order(path, primary.data(), primary.size(), secondary.data(), secondary.size());
#endif
	}

	int write(const char *path) const
	{
#ifdef DXX_BUILD_DESCENT_II
		return plr_patch_weapon_order(path, primary.data(), primary.size(), secondary.data(), secondary.size());
#else
		return plx_write_weapon_order(path, primary.data(), primary.size(), secondary.data(), secondary.size());
#endif
	}
};

static const std::vector<std::string> &order_files(const pilot_files &files)
{
#ifdef DXX_BUILD_DESCENT_II
	return files.plr;
#else
	return files.plx;
#endif
}

template <size_t N>
static bool read_valid_order(JNIEnv *env, jintArray values, std::array<ubyte, N> &out, bool secondary)
{
	if (!values || env->GetArrayLength(values) != N)
		return false;
	jint raw[N];
	env->GetIntArrayRegion(values, 0, N, raw);
	if (env->ExceptionCheck())
		return false;
	for (size_t i = 0; i < N; ++i) {
		if (raw[i] < 0 || raw[i] > 255)
			return false;
		out[i] = static_cast<ubyte>(raw[i]);
	}
	return weapon_order_is_valid(out.data(), N, secondary);
}

template <size_t N>
static jintArray int_array(JNIEnv *env, const jint (&values)[N])
{
	jintArray result = env->NewIntArray(N);
	if (result)
		env->SetIntArrayRegion(result, 0, N, values);
	return result;
}

extern "C" JNIEXPORT jintArray JNICALL
JNI_FUNC(nativeReadAutoselectSummary)(JNIEnv *env, jclass, jstring jfilesDir)
{
	const pilot_files files(env, jfilesDir);
	if (env->ExceptionCheck())
		return nullptr;
	weapon_orders newest{};
	timespec newest_time{};
	std::string newest_path;
	int valid_count = 0;
	bool mismatch = false;
	for (const auto &path : order_files(files)) {
		weapon_orders current;
		if (!current.read(path.c_str()))
			continue;
		if (valid_count && !(current == newest))
			mismatch = true;

		struct stat st{};
		const timespec time = stat(path.c_str(), &st) == 0 ? st.st_mtim : timespec{};
		const auto stamp = std::tie(time.tv_sec, time.tv_nsec);
		const auto best = std::tie(newest_time.tv_sec, newest_time.tv_nsec);
		if (!valid_count || stamp > best || (stamp == best && path < newest_path)) {
			newest_time = time;
			newest_path = path;
			newest = current;
		}
		++valid_count;
	}
	if (!valid_count)
		return env->NewIntArray(0);

	LOGI("nativeReadAutoselectSummary: read newest from %s (%d valid, mismatch=%d)",
	     newest_path.c_str(), valid_count, mismatch);
	jint flat[4 + PRIM_ORDER_LEN + SEC_ORDER_LEN] = { valid_count, mismatch, PRIM_ORDER_LEN, SEC_ORDER_LEN };
	auto secondary = std::copy(newest.primary.begin(), newest.primary.end(), flat + 4);
	std::copy(newest.secondary.begin(), newest.secondary.end(), secondary);
	return int_array(env, flat);
}

extern "C" JNIEXPORT jint JNICALL
JNI_FUNC(nativeWriteAutoselect)(JNIEnv *env, jclass, jstring jfilesDir, jintArray jprimary, jintArray jsecondary)
{
	weapon_orders order;
	if (!jfilesDir || !read_valid_order(env, jprimary, order.primary, false) ||
	    !read_valid_order(env, jsecondary, order.secondary, true)) {
		LOGE("nativeWriteAutoselect: rejected invalid weapon order");
		return -1;
	}

	const pilot_files files(env, jfilesDir);
	if (!files.complete)
		return -1;
	const auto patch = [](const char *path, void *context) {
		return static_cast<const weapon_orders *>(context)->write(path);
	};
	std::vector<pilot_pref_patch_target> targets;
	for (const auto &path : order_files(files))
		targets.push_back({ path.c_str(), patch, &order });
	const int total = pilot_pref_patch_transaction(targets.data(), targets.size());
	LOGI("nativeWriteAutoselect: patched %d file(s) in %s", total, pilot_directory);
	return total;
}

extern "C" JNIEXPORT jintArray JNICALL
JNI_FUNC(nativeCountAutoselectMismatches)(JNIEnv *env, jclass, jstring jfilesDir, jintArray jprimary, jintArray jsecondary)
{
	weapon_orders requested;
	if (!read_valid_order(env, jprimary, requested.primary, false) ||
	    !read_valid_order(env, jsecondary, requested.secondary, true))
		return env->ExceptionCheck() ? nullptr : env->NewIntArray(0);

	const pilot_files files(env, jfilesDir);
	if (env->ExceptionCheck())
		return nullptr;
	int valid_count = 0, mismatch_count = 0;
	for (const auto &path : order_files(files)) {
		weapon_orders current;
		if (!current.read(path.c_str()))
			continue;
		++valid_count;
		if (!(current == requested))
			++mismatch_count;
	}
	LOGI("nativeCountAutoselectMismatches: %d mismatch(es) across %d pilot file(s) in %s",
	     mismatch_count, valid_count, pilot_directory);
	const jint counts[] = { valid_count, mismatch_count };
	return int_array(env, counts);
}

/*
 * Weapon entries: paired [indexStr, name, indexStr, name, ...]
 * Enumerates every weapon index that appears in an ordering
 * (including the separator) with its display name.
 * Names come from text.h; separator and D1 Quad Lasers are special-cased.
 */
static const char *primary_weapon_name(int idx)
{
	if (idx == 255)
		return "--- Never Autoselect below ---";
#ifndef DXX_BUILD_DESCENT_II
	if (idx == 16)
		return "Quad Lasers";
#endif
	unsigned u = (unsigned) idx;
	return PRIMARY_WEAPON_NAMES(u);
}

static const char *secondary_weapon_name(int idx)
{
	if (idx == 255)
		return "--- Never Autoselect below ---";
	unsigned u = (unsigned) idx;
	return SECONDARY_WEAPON_NAMES(u);
}

static jobjectArray build_weapon_entries(JNIEnv *env, const ubyte *order,
                                         int order_len,
                                         const char *(*name_fn)(int) )
{
	jclass strClass = env->FindClass("java/lang/String");
	jobjectArray result = env->NewObjectArray(order_len * 2, strClass, NULL);
	for (int i = 0; i < order_len; i++) {
		int idx = order[i];
		char idx_str[16];
		snprintf(idx_str, sizeof(idx_str), "%d", idx);
		env->SetObjectArrayElement(result, i * 2,
		                           env->NewStringUTF(idx_str));
		env->SetObjectArrayElement(result, i * 2 + 1,
		                           env->NewStringUTF(name_fn(idx)));
	}
	return result;
}

extern "C" JNIEXPORT jobjectArray JNICALL
JNI_FUNC(nativeGetPrimaryWeaponEntries)(
    JNIEnv *env, jclass)
{
	return build_weapon_entries(env, DefaultPrimaryOrder, PRIM_ORDER_LEN,
	                            primary_weapon_name);
}

extern "C" JNIEXPORT jobjectArray JNICALL
JNI_FUNC(nativeGetSecondaryWeaponEntries)(
    JNIEnv *env, jclass)
{
	return build_weapon_entries(env, DefaultSecondaryOrder, SEC_ORDER_LEN,
	                            secondary_weapon_name);
}

#endif /* ANDROID */
