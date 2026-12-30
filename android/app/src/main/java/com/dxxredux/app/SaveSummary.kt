package com.dxxredux.app

import org.json.JSONObject

data class SaveSummary(
    val path: String,
    val relativePath: String,
    val game: String,
    val saveKind: String,
    val saveTimeUnixSeconds: Long,
    val callsign: String,
    val description: String,
    val missionName: String,
    val levelNum: Int,
    val levelName: String,
    val levelSeconds: Long,
    val totalSeconds: Long,
    val difficultyChanged: Boolean,
    val difficultyMin: Int,
    val difficultyMax: Int,
    val musicType: Int,
    val slot: Int,
    val hasThumbnail: Boolean,
    val thumbnailWidth: Int,
    val thumbnailHeight: Int,
    val metadataBacked: Boolean,
) {
    fun toJson(): JSONObject =
        JSONObject().apply {
            put("path", path)
            put("relative_path", relativePath)
            put("game", game)
            put("save_kind", saveKind)
            put("save_time_unix_seconds", saveTimeUnixSeconds)
            put("callsign", callsign)
            put("description", description)
            put("mission_name", missionName)
            put("level_num", levelNum)
            put("level_name", levelName)
            put("level_seconds", levelSeconds)
            put("total_seconds", totalSeconds)
            put("difficulty_changed", difficultyChanged)
            put("difficulty_min", difficultyMin)
            put("difficulty_max", difficultyMax)
            put("music_type", musicType)
            put("slot", slot)
            put("has_thumbnail", hasThumbnail)
            put("thumbnail_width", thumbnailWidth)
            put("thumbnail_height", thumbnailHeight)
            put("metadata_backed", metadataBacked)
        }

    companion object {
        fun fromJson(obj: JSONObject): SaveSummary =
            SaveSummary(
                path = obj.optString("path"),
                relativePath = obj.optString("relative_path"),
                game = obj.optString("game"),
                saveKind = obj.optString("save_kind"),
                saveTimeUnixSeconds = obj.optLong("save_time_unix_seconds"),
                callsign = obj.optString("callsign"),
                description = obj.optString("description"),
                missionName = obj.optString("mission_name"),
                levelNum = obj.optInt("level_num"),
                levelName = obj.optString("level_name"),
                levelSeconds = obj.optLong("level_seconds"),
                totalSeconds = obj.optLong("total_seconds"),
                difficultyChanged = obj.optBoolean("difficulty_changed"),
                difficultyMin = obj.optInt("difficulty_min"),
                difficultyMax = obj.optInt("difficulty_max"),
                musicType = obj.optInt("music_type", MUSIC_TYPE_REDBOOK),
                slot = obj.optInt("slot", -1),
                hasThumbnail = obj.optBoolean("has_thumbnail"),
                thumbnailWidth = obj.optInt("thumbnail_width"),
                thumbnailHeight = obj.optInt("thumbnail_height"),
                metadataBacked = obj.optBoolean("metadata_backed"),
            )
    }
}
