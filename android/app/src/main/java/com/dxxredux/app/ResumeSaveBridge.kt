package com.dxxredux.app

import android.util.Log
import org.json.JSONObject
import java.io.File

// Matches save_catalog::GameData. A D1 mission played in D2 needs D1 assets
internal data class SaveGameData(
    val d1: Boolean,
    val d2: Boolean,
    val d1InD2: Boolean,
)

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

    // Null means there are no saves. An empty set of choices still opens Save Explorer
    internal fun findOptions(
        filesDir: File,
        games: SaveGameData = SaveGameData(d1 = true, d2 = true, d1InD2 = true),
    ): ResumeSaveOptions? {
        val raw =
            try {
                nativeFindSaveOptions(filesDir.absolutePath, games.d1, games.d2, games.d1InD2)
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

    private external fun nativeFindSaveOptions(
        filesDir: String,
        d1: Boolean,
        d2: Boolean,
        d1InD2: Boolean,
    ): String?

    private external fun nativeReadThumbnailRgb6(savePath: String): ByteArray?
}
