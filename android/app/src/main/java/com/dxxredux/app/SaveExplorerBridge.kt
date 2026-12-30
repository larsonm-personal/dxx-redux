package com.dxxredux.app

import android.util.Log
import org.json.JSONObject
import java.io.File

data class SaveExplorerSlot(
    val save: SaveSummary,
    val scope: String,
    val pilot: String,
    val missionKey: String,
    val saveKindPriority: Int,
    val loadable: Boolean,
    val orphan: Boolean,
    val orphanReason: String,
    val sizeBytes: Long,
    val modifiedUnixSeconds: Long,
) {
    fun toResumeCandidate(): SaveSummary? = save.takeIf { loadable }

    companion object {
        fun fromJson(obj: JSONObject): SaveExplorerSlot =
            SaveExplorerSlot(
                save = SaveSummary.fromJson(obj),
                scope = obj.optString("scope", "single"),
                pilot = obj.optString("pilot"),
                missionKey = obj.optString("mission_key"),
                saveKindPriority = obj.optInt("save_kind_priority"),
                loadable = obj.optBoolean("loadable"),
                orphan = obj.optBoolean("orphan"),
                orphanReason = obj.optString("orphan_reason"),
                sizeBytes = obj.optLong("size_bytes"),
                modifiedUnixSeconds = obj.optLong("modified_unix_seconds"),
            )
    }
}

object SaveExplorerBridge {
    private const val TAG = "DXX-SaveExplorer"

    init {
        System.loadLibrary("dxx-redux-d2")
    }

    data class DeleteResult(
        val deleted: Boolean,
        val reason: String,
    )

    internal fun listSlots(
        filesDir: File,
        games: SaveGameData,
    ): List<SaveExplorerSlot> {
        val raw =
            try {
                nativeListSaveSlots(filesDir.absolutePath, games.d1, games.d2, games.d1InD2)
            } catch (e: UnsatisfiedLinkError) {
                Log.w(TAG, "Save-explorer bridge unavailable", e)
                null
            } ?: return emptyList()

        return try {
            val array = JSONObject(raw).optJSONArray("slots") ?: return emptyList()
            List(array.length()) { index -> SaveExplorerSlot.fromJson(array.getJSONObject(index)) }
        } catch (e: Exception) {
            Log.w(TAG, "Failed to parse save-explorer JSON", e)
            emptyList()
        }
    }

    fun deleteSlot(
        filesDir: File,
        slot: SaveExplorerSlot,
    ): DeleteResult {
        val raw =
            try {
                nativeDeleteSaveSlot(
                    filesDir.absolutePath,
                    slot.save.path,
                    slot.save.saveTimeUnixSeconds,
                    slot.save.slot,
                )
            } catch (e: UnsatisfiedLinkError) {
                Log.w(TAG, "Save-explorer bridge unavailable", e)
                null
            } ?: return DeleteResult(false, "bridge_unavailable")

        return try {
            val obj = JSONObject(raw)
            DeleteResult(
                deleted = obj.optBoolean("deleted"),
                reason = obj.optString("reason"),
            )
        } catch (e: Exception) {
            Log.w(TAG, "Failed to parse save-explorer delete JSON", e)
            DeleteResult(false, "bad_delete_result")
        }
    }

    private external fun nativeListSaveSlots(
        filesDir: String,
        d1: Boolean,
        d2: Boolean,
        d1InD2: Boolean,
    ): String?

    private external fun nativeDeleteSaveSlot(
        filesDir: String,
        path: String,
        expectedTimestamp: Long,
        expectedSlot: Int,
    ): String?
}
