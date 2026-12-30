/*
 * jni_fingerprint.c -- JNI bridge for Chromaprint fingerprinting.
 *
 * Exposes fingerprint DB loading, audio fingerprinting, and matching
 * to Kotlin via FingerprintBridge.kt.  Used during disc import and
 * audio source scanning to automatically identify tracks.
 */

#include <jni.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>
#include <android/log.h>

#include "chromaprint_db.h"
#include "extract/cd_read_contract.h"
#include "fingerprint_gen.h"
#include "cd_pcm.h"
#include "chromaprint.h"
#include "jni_string.h"

#define TAG       "DXX-Fingerprint"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

/* ── Database loading ────────────────────────────────────────────────── */

/*
 * Set match confidence threshold (0.0-1.0).
 * Called before loading DB, from fingerprint_config.jsonc values.
 */
JNIEXPORT jboolean JNICALL
Java_com_dxxredux_app_FingerprintBridge_nativeSetMatchThreshold(
    JNIEnv *env, jclass clazz, jfloat threshold)
{
	if (!chromaprint_db_set_threshold(threshold)) {
		LOGE("Rejected invalid match threshold");
		return JNI_FALSE;
	}
	LOGI("Match threshold set to %.3f", (double) threshold);
	return JNI_TRUE;
}

/*
 * Set duration pre-filter tolerance (0.0-1.0 fraction).
 */
JNIEXPORT void JNICALL
Java_com_dxxredux_app_FingerprintBridge_nativeSetDurationTolerance(
    JNIEnv *env, jclass clazz, jfloat tolerance)
{
	chromaprint_db_set_duration_tolerance(tolerance);
	LOGI("Duration tolerance set to %.3f", (double) tolerance);
}

/*
 * Load the fingerprint database from a JSON array string.
 * The JSON is the flattened known_discs chromaprint data produced by Kotlin.
 * Returns number of entries loaded, or -1 on error.
 */
JNIEXPORT jint JNICALL
Java_com_dxxredux_app_FingerprintBridge_nativeLoadFingerprintDb(
    JNIEnv *env, jclass clazz, jstring jsonData)
{
	char *json = NULL;
	if (!dxx_jni_string_to_utf8(env, jsonData, &json)) return -1;

	int len = (int) strlen(json);
	int count = chromaprint_db_load(json, len);

	free(json);
	LOGI("Loaded fingerprint DB: %d entries", count);
	return count;
}

static int read_audio_file(JNIEnv *env, jstring file_path, fingerprint_result_t *fp)
{
	char *path = NULL;
	if (!dxx_jni_string_to_utf8(env, file_path, &path)) return -1;
	int rc = fingerprint_from_audio_file(path, fp);
	free(path);
	return rc;
}

/* Positional reads leave the caller's file descriptor and offset intact */
static int read_disc_track(int fd, int start_sector, int sectors, fingerprint_result_t *fp)
{
	enum { sectors_per_chunk = 64 };
	struct stat info;
	long long offset;
	if (fd < 0 || fstat(fd, &info) != 0 ||
	    !cd_track_span(start_sector, sectors, info.st_size, &offset, NULL)) {
		LOGE("Rejected invalid or incomplete disc track span");
		return -1;
	}

	int rc = -1;
	uint8_t *buffer = malloc(sectors_per_chunk * CUE_SECTOR_SIZE);
	fingerprint_stream_t *stream = fingerprint_stream_new(CD_SAMPLE_RATE, 2);
	if (!buffer || !stream) {
		LOGE("Failed to initialize complete-track fingerprinting");
		goto done;
	}

	for (int remaining = sectors; remaining > 0;) {
		int chunk = remaining < sectors_per_chunk ? remaining : sectors_per_chunk;
		size_t size = (size_t) chunk * CUE_SECTOR_SIZE;
		size_t filled = 0;
		while (filled < size) {
			ssize_t n = pread(fd, buffer + filled, size - filled, (off_t) offset);
			if (n < 0 && errno == EINTR) continue;
			if (n <= 0) {
				LOGW("Incomplete disc track read at byte %lld", offset);
				goto done;
			}
			filled += (size_t) n;
			offset += n;
		}
		if (fingerprint_stream_feed(stream, (const int16_t *) buffer,
		                            (size_t) chunk * CD_FRAMES_PER_SECTOR) != 0)
			goto done;
		remaining -= chunk;
	}
	rc = fingerprint_stream_finish(stream, fp);
done:
	fingerprint_stream_free(stream);
	free(buffer);
	return rc;
}

static jobject new_fingerprint_result(JNIEnv *env, const fingerprint_result_t *fp)
{
	if (!fp->encoded) return NULL;
	jclass cls = (*env)->FindClass(env, "com/dxxredux/app/FingerprintBridge$FingerprintResult");
	if (!cls) return NULL;
	jmethodID constructor = (*env)->GetMethodID(env, cls, "<init>", "(Ljava/lang/String;I)V");
	if (!constructor) return NULL;
	jstring encoded = dxx_jni_string_from_utf8(env, fp->encoded);
	if (!encoded || (*env)->ExceptionCheck(env)) return NULL;
	return (*env)->NewObject(env, cls, constructor, encoded, fp->duration_ms);
}

JNIEXPORT jobject JNICALL
Java_com_dxxredux_app_FingerprintBridge_nativeFingerprintAudioFile(
    JNIEnv *env, jclass clazz, jstring filePath)
{
	fingerprint_result_t fp = { 0 };
	int rc = read_audio_file(env, filePath, &fp);
	jobject result = rc == 0 ? new_fingerprint_result(env, &fp) : NULL;
	fingerprint_free(&fp);
	return result;
}

JNIEXPORT jobject JNICALL
Java_com_dxxredux_app_FingerprintBridge_nativeFingerprintDiscTrack(
    JNIEnv *env, jclass clazz,
    jint binFd, jint startSector, jint numSectors)
{
	fingerprint_result_t fp = { 0 };
	int rc = read_disc_track(binFd, startSector, numSectors, &fp);
	jobject result = rc == 0 ? new_fingerprint_result(env, &fp) : NULL;
	fingerprint_free(&fp);
	return result;
}

static jobject new_match_result(JNIEnv *env, const chromaprint_db_match_t *match)
{
	jclass result_class = (*env)->FindClass(
	    env, "com/dxxredux/app/FingerprintBridge$MatchResult");
	if (!result_class) return NULL;
	jmethodID constructor = (*env)->GetMethodID(
	    env, result_class, "<init>", "(FLjava/lang/String;Ljava/lang/String;I)V");
	if (!constructor || (*env)->ExceptionCheck(env)) return NULL;
	jstring name = dxx_jni_string_from_utf8(env, match->name);
	if (!name || (*env)->ExceptionCheck(env)) return NULL;
	jstring disc_id = dxx_jni_string_from_utf8(env, match->disc_id);
	if (!disc_id || (*env)->ExceptionCheck(env)) return NULL;
	return (*env)->NewObject(env, result_class, constructor, match->confidence,
	                         name, disc_id, match->track_num);
}

static jobject match_samples(JNIEnv *env, const uint32_t *raw, int length, int duration_ms)
{
	chromaprint_db_match_t match = { 0 };
	if (chromaprint_db_match(raw, length, duration_ms, &match) != CHROMAPRINT_DB_MATCH_FOUND)
		return NULL;
	jobject result = new_match_result(env, &match);
	chromaprint_db_match_free(&match);
	return result;
}

/*
 * Match a base64-encoded fingerprint against the loaded database.
 *
 * Returns a typed MatchResult or null if no match.
 */
JNIEXPORT jobject JNICALL
Java_com_dxxredux_app_FingerprintBridge_nativeMatchFingerprint(
    JNIEnv *env, jclass clazz,
    jstring encodedFp, jint durationMs)
{
	char *b64 = NULL;
	if (!dxx_jni_string_to_utf8(env, encodedFp, &b64)) return NULL;

	/* Decode the base64 fingerprint to raw */
	uint32_t *raw_fp = NULL;
	int raw_len = 0;
	int algorithm = 0;
	int ok = chromaprint_decode_fingerprint(b64, (int) strlen(b64),
	                                        &raw_fp, &raw_len,
	                                        &algorithm, 1);
	free(b64);

	jobject result = ok && raw_fp ? match_samples(env, raw_fp, raw_len, durationMs) : NULL;
	if (raw_fp) chromaprint_dealloc(raw_fp);
	return result;
}

/*
 * Convenience: fingerprint an audio file AND match it in one call.
 * Returns a typed MatchResult or null if no match.
 */
JNIEXPORT jobject JNICALL
Java_com_dxxredux_app_FingerprintBridge_nativeFingerprintAndMatch(
    JNIEnv *env, jclass clazz, jstring filePath)
{
	fingerprint_result_t fp = { 0 };
	jobject result = NULL;
	if (read_audio_file(env, filePath, &fp) == 0 && fp.raw_fp)
		result = match_samples(env, fp.raw_fp, fp.fp_len, fp.duration_ms);
	fingerprint_free(&fp);
	return result;
}

/* ── DB info ─────────────────────────────────────────────────────────── */

JNIEXPORT jint JNICALL
Java_com_dxxredux_app_FingerprintBridge_nativeGetDbCount(
    JNIEnv *env, jclass clazz)
{
	return chromaprint_db_count();
}
