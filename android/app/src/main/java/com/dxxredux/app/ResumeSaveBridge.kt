package com.dxxredux.app

import android.util.Log
import org.json.JSONObject
import java.io.File

data class ResumeSaveOptions(
    val latestOverall: SaveSummary?,
    val highestProgress: SaveSummary?,
    val lastExit: SaveSummary?,
    val lastAbort: SaveSummary?,
    val lastMinimize: SaveSummary?,
) {
    companion object {
        fun fromJson(obj: JSONObject): ResumeSaveOptions {
            fun candidate(name: String) = obj.optJSONObject(name)?.let(SaveSummary::fromJson)
            return ResumeSaveOptions(
                latestOverall = candidate("latest_overall"),
                highestProgress = candidate("highest_progress"),
                lastExit = candidate("last_exit"),
                lastAbort = candidate("last_abort"),
                lastMinimize = candidate("last_minimize"),
            )
        }
    }
}

object ResumeSaveBridge {
    private const val TAG = "DXX-ResumeSave"

    init {
        System.loadLibrary("dxx-redux-d2")
    }

    fun findOptions(filesDir: File): ResumeSaveOptions? {
        val raw =
            try {
                nativeFindSaveOptions(filesDir.absolutePath)
            } catch (e: UnsatisfiedLinkError) {
                Log.w(TAG, "Resume-save bridge unavailable", e)
                null
            } ?: return null

        return try {
            ResumeSaveOptions.fromJson(JSONObject(raw))
        } catch (e: Exception) {
            Log.w(TAG, "Failed to parse native resume-save options JSON", e)
            null
        }
    }

    internal fun readThumbnailRgb6(path: String): ByteArray? =
        try {
            nativeReadThumbnailRgb6(path)
        } catch (e: UnsatisfiedLinkError) {
            Log.w(TAG, "Resume-save thumbnail bridge unavailable", e)
            null
        } catch (e: Exception) {
            Log.w(TAG, "Failed to read resume-save thumbnail", e)
            null
        }

    private external fun nativeFindSaveOptions(filesDir: String): String?

    private external fun nativeReadThumbnailRgb6(savePath: String): ByteArray?
}
