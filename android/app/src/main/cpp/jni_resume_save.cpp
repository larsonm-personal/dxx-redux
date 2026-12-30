#ifdef ANDROID

#include <jni.h>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "jni_string.h"
#include "save_catalog.hpp"

extern "C" {
#include "android_save_meta.h"
#include "android_save_set.h"
#include "android_save_format.h"
#include "coop/coop_save_format.h"
}

using OwnedString = std::unique_ptr<char, decltype(&std::free)>;

static OwnedString utf8(JNIEnv *env, jstring input)
{
	char *value = nullptr;
	if (input && !env->ExceptionCheck())
		dxx_jni_string_to_utf8(env, input, &value);
	return OwnedString(value, std::free);
}

template <typename Query>
static jstring query_catalog(JNIEnv *env, jstring directory, Query query)
{
	auto root = utf8(env, directory);
	if (!root)
		return nullptr;
	try {
		const auto result = query(root.get());
		if (result.is_null())
			return nullptr;
		const std::string text = result.dump();
		return dxx_jni_string_from_utf8_n(env, text.data(), text.size());
	} catch (const std::exception &) {
		return nullptr;
	}
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_dxxredux_app_multiplayer_CoopSaveCompatibility_nativeSlotPath(
    JNIEnv *env, jobject, jstring root_arg, jstring mission_arg, jint slot)
{
	auto root = utf8(env, root_arg);
	auto mission = utf8(env, mission_arg);
	char relative[ANDROID_SAVE_META_PATH_LEN];
	if (!root || !mission)
		return nullptr;
	if (!android_save_set_build_slot_path(relative, sizeof(relative), 1, "coop",
	                                      ANDROID_SAVE_SET_COOP_CALLSIGN, mission.get(), slot, 1))
		return env->NewStringUTF("");
	try {
		const std::string path = std::string(root.get()) + "/" + relative;
		return dxx_jni_string_from_utf8_n(env, path.data(), path.size());
	} catch (const std::exception &) {
		return nullptr;
	}
}

extern "C" JNIEXPORT jint JNICALL
Java_com_dxxredux_app_multiplayer_CoopSaveCompatibility_nativeCompatibilityStatus(
    JNIEnv *env, jobject, jstring path_arg, jboolean d1_engine, jboolean d1_mission)
{
	auto path = utf8(env, path_arg);
	FILE *file = path ? fopen(path.get(), "rb") : nullptr;
	if (!file) return -1;
	int version = android_save_read_version(file, nullptr);
	if (!version) {
		fclose(file);
		return -1;
	}
	if (!android_save_version_supported(version, d1_engine, d1_mission)) {
		fclose(file);
		return version;
	}
	int supported = 0;
	if (!fseek(file, 0, SEEK_END)) {
		long end = ftell(file);
		android_save_meta_disk meta;
		if (!android_save_meta_read_file_error(file, &meta))
			end -= (long) sizeof(meta);
		supported = coop_save_format_supported(file, end);
	}
	fclose(file);
	// Keep status values synchronized with CoopSaveCompatibility.kt
	return supported ? 0 : -1;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_dxxredux_app_ResumeSaveBridge_nativeFindSaveOptions(
    JNIEnv *env, jobject, jstring root, jboolean d1, jboolean d2, jboolean d1_in_d2)
{
	return query_catalog(env, root, [&](const char *files_dir) {
		return save_catalog::resume_options(files_dir, { d1 != 0, d2 != 0, d1_in_d2 != 0 });
	});
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_dxxredux_app_SaveExplorerBridge_nativeListSaveSlots(
    JNIEnv *env, jobject, jstring root, jboolean d1, jboolean d2, jboolean d1_in_d2)
{
	return query_catalog(env, root, [&](const char *files_dir) {
		return save_catalog::list_slots(files_dir, { d1 != 0, d2 != 0, d1_in_d2 != 0 });
	});
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_dxxredux_app_SaveExplorerBridge_nativeDeleteSaveSlot(
    JNIEnv *env, jobject, jstring root, jstring path, jlong timestamp, jint slot)
{
	auto file = utf8(env, path);
	if (env->ExceptionCheck())
		return nullptr;
	return query_catalog(env, root, [&](const char *files_dir) {
		return save_catalog::delete_slot(files_dir, file.get(), timestamp, slot);
	});
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_com_dxxredux_app_ResumeSaveBridge_nativeReadThumbnailRgb6(JNIEnv *env, jobject, jstring path)
{
	auto file = utf8(env, path);
	android_save_meta_disk meta;
	if (!file || !android_save_meta_read_path(file.get(), &meta) ||
	    meta.thumbnail_format != ANDROID_SAVE_META_THUMB_RGB6)
		return nullptr;
	constexpr jsize length = sizeof(meta.thumbnail_rgb6);
	auto out = env->NewByteArray(length);
	if (!out || env->ExceptionCheck())
		return nullptr;
	env->SetByteArrayRegion(out, 0, length, reinterpret_cast<const jbyte *>(meta.thumbnail_rgb6));
	return env->ExceptionCheck() ? nullptr : out;
}

#endif
