package com.dxxredux.app.multiplayer

import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** A full save, retained level start or progress marker offered by the host dialog. */
internal data class CoopSaveEntry(
    val slot: Int,
    val level: Int,
    val timestamp: Long,
    val numPlayers: Int,
    val callsigns: List<String>,
    val clientIds: List<String> = emptyList(),
    val levelTimeSeconds: Int = 0,
    val type: String = "full_save",
    val totalScore: Int = 0,
    val mission: String = "",
    val game: String = "", // "d1" or "d2", used for recent games display
    val checkpointId: String? = null,
) {
    val secretAreaNumber: Int?
        get() = if (game == "d2" && type == "full_save" && slot in 0..9 && level in -127..-1) -level else null

    fun restoreSelection() = CoopRestoreSelection(slot.takeIf { it >= 0 }, checkpointId)

    // Network startup loads a normal mine before applying the selected full save
    val hostedLevel: Int
        get() = if (secretAreaNumber != null) 1 else level
}

private fun gameDirectory(
    filesDir: File,
    game: String,
): File =
    File(
        filesDir,
        if (game ==
            "d1"
        ) {
            "d1x-redux"
        } else {
            "d2x-redux"
        },
    )

private fun JSONObject.strings(
    key: String,
    fallback: String = "",
): List<String> {
    val values = optJSONArray(key) ?: return emptyList()
    return List(values.length()) { values.optString(it, fallback) }
}

/** Omit the mission filter only for the recent-games list. An empty string is the D1 built-in mission. */
internal fun readCoopAutosaveHistory(
    filesDir: File,
    game: String,
    myClientId: String,
    mission: String? = null,
): List<CoopSaveEntry> {
    val file = File(gameDirectory(filesDir, game), "coop_autosave_history.json")
    if (!file.isFile) return emptyList()
    val history =
        try {
            JSONArray(file.readText())
        } catch (_: Exception) {
            return emptyList()
        }
    return (0 until history.length())
        .mapNotNull { index ->
            val save = history.optJSONObject(index) ?: return@mapNotNull null
            val savedMission = save.optString("mission", "")
            if (mission != null && !savedMission.equals(mission, ignoreCase = true)) return@mapNotNull null
            val clientIds = save.strings("client_ids")
            if (myClientId !in clientIds) return@mapNotNull null
            CoopSaveEntry(
                slot = save.optInt("slot", -1),
                level = save.optInt("level", 0),
                timestamp = save.optLong("timestamp", 0),
                numPlayers = save.optInt("num_players", 0),
                callsigns = save.strings("callsigns", "?"),
                clientIds = clientIds,
                levelTimeSeconds = save.optInt("level_time_seconds", 0),
                type = save.optString("type", "full_save"),
                totalScore = save.optInt("total_score", 0),
                mission = savedMission,
                game = game,
            )
        }.sortedByDescending { it.timestamp }
}

internal fun readRestorableCoopSaves(
    filesDir: File,
    game: String,
    mission: String,
    myClientId: String,
): List<CoopSaveEntry> =
    readCoopAutosaveHistory(filesDir, game, myClientId, mission) +
        readCoopLevelStartCheckpointsForClient(filesDir, game, mission, myClientId)

internal data class CoopRestoreSelection(
    val slot: Int?,
    val checkpointId: String? = null,
)

/** LAN hosts restoring either a save slot or a retained level start require serialized admission. */
internal fun GameLaunchInfo.canLoadLevelInParallel(restore: CoopRestoreSelection?): Boolean =
    isLan && mode == "coop" && !hostObserver && restore?.slot == null && restore?.checkpointId == null

/** The engine reads one explicit choice per game. No selection means start fresh. */
internal fun writeCoopRestoreChoice(
    filesDir: File,
    game: String,
    selection: CoopRestoreSelection?,
) {
    val choice = JSONObject()
    when {
        selection?.checkpointId != null -> {
            choice
                .put(
                    "kind",
                    "level_start_highest",
                ).put("checkpoint_id", selection.checkpointId)
        }

        selection?.slot != null -> {
            choice.put("kind", "slot").put("slot", selection.slot)
        }

        else -> {
            choice.put("kind", "fresh")
        }
    }
    val dir = gameDirectory(filesDir, game)
    dir.mkdirs()
    File(dir, "coop_restore_slot.txt").writeText(choice.toString())
}

/** A missing or unreadable choice differs from an explicit fresh start. Also accept legacy numeric slots. */
internal fun readCoopRestoreSelection(
    filesDir: File,
    game: String,
): CoopRestoreSelection? {
    val file = File(gameDirectory(filesDir, game), "coop_restore_slot.txt")
    if (!file.isFile) return null
    return try {
        val text = file.readText().trim()
        if (!text.startsWith("{")) {
            return when (val slot = text.toIntOrNull() ?: return null) {
                in 0..9 -> CoopRestoreSelection(slot)
                -1 -> CoopRestoreSelection(null)
                else -> null
            }
        }
        val json = JSONObject(text)
        when (json.optString("kind")) {
            "slot" -> {
                json.optInt("slot", -1).takeIf { it in 0..9 }?.let { CoopRestoreSelection(it) }
            }

            "level_start_highest" -> {
                json
                    .optString("checkpoint_id")
                    .takeIf {
                        it.isNotBlank() &&
                            !json.isNull("checkpoint_id")
                    }?.let {
                        CoopRestoreSelection(null, it)
                    }
            }

            "fresh" -> {
                CoopRestoreSelection(null)
            }

            else -> {
                null
            }
        }
    } catch (_: Exception) {
        null
    }
}

internal fun initialCoopSaveSelection(
    coopSaves: List<CoopSaveEntry>,
    requestedSave: CoopSaveEntry? = null,
): CoopSaveEntry? {
    // A recycled slot must never silently select a different game.
    if (requestedSave != null) return coopSaves.firstOrNull { it == requestedSave }
    return coopSaves.filter { it.type == "full_save" }.maxByOrNull { it.timestamp }
        ?: coopSaves.filter { it.type == "level_start_highest" }.maxByOrNull { it.timestamp }
}

internal fun restoreSaveForHostedLevel(
    selectedSave: CoopSaveEntry?,
    levelNum: Int,
): CoopSaveEntry? =
    selectedSave?.takeIf {
        (it.slot >= 0 || it.checkpointId != null) && it.hostedLevel == levelNum
    }

internal fun readCoopLevelStartCheckpointsForClient(
    filesDir: File,
    game: String,
    mission: String,
    myClientId: String,
): List<CoopSaveEntry> {
    val dir = gameDirectory(filesDir, game)
    return dir
        .listFiles { file ->
            file.isFile && file.name.startsWith("coop_level_start_") && file.name.endsWith(".json")
        }?.mapNotNull { file ->
            try {
                val json = JSONObject(file.readText())
                if (json.optString("type") != "level_start_highest" ||
                    !json.optString("mission").equals(mission, ignoreCase = true) ||
                    json.optInt("level", 0) <= 0
                ) {
                    return@mapNotNull null
                }
                val clientIds = json.strings("client_ids")
                if (myClientId !in clientIds) return@mapNotNull null
                val savePath = json.optString("save_path")
                val saveFile = File(dir, savePath).canonicalFile
                if (savePath.isBlank() ||
                    !saveFile.path.startsWith(dir.canonicalPath + File.separator) ||
                    !saveFile.isFile ||
                    saveFile.length() != json.optLong("size", -1) ||
                    coopLevelStartChecksum(saveFile.readBytes()) != json.optLong("checksum", -1)
                ) {
                    return@mapNotNull null
                }
                CoopSaveEntry(
                    slot = -1,
                    level = json.getInt("level"),
                    timestamp = json.optLong("timestamp", 0),
                    numPlayers = json.optInt("num_players", 0),
                    callsigns = json.strings("callsigns", "?"),
                    clientIds = clientIds,
                    type = "level_start_highest",
                    totalScore = json.optInt("total_score", 0),
                    mission = json.optString("mission"),
                    game = game,
                    checkpointId = json.optString("checkpoint_id").takeIf { it.isNotBlank() },
                ).takeIf { it.checkpointId != null }
            } catch (_: Exception) {
                null
            }
        }?.sortedByDescending { it.level } ?: emptyList()
}

internal fun coopLevelStartChecksum(data: ByteArray): Long {
    var hash = 2166136261L
    data.forEach { byte ->
        hash = (hash xor (byte.toInt() and 0xff).toLong()) * 16777619L and 0xffffffffL
    }
    return if (hash == 0L) 1L else hash
}

/** Legacy progress has no participant list. Newer progress belongs only to the listed players. */
internal fun readCoopProgressAsEntry(
    filesDir: File,
    game: String,
    mission: String,
    myClientId: String,
): CoopSaveEntry? {
    val file = File(gameDirectory(filesDir, game), "coop_progress.json")
    if (!file.isFile) return null
    return try {
        val json = JSONObject(file.readText())
        val savedMission = json.optString("mission", "")
        if (!savedMission.equals(mission, ignoreCase = true)) return null
        val level = json.optInt("last_completed_level", 0)
        if (level <= 0) return null
        val clientIds = json.strings("client_ids")
        if (json.has("client_ids") && myClientId !in clientIds) return null
        CoopSaveEntry(
            slot = -1,
            level = level,
            timestamp = json.optLong("timestamp", 0),
            numPlayers = json.optInt("num_players", 0),
            callsigns = json.strings("players", "?"),
            clientIds = clientIds,
            type = "checkpoint",
            mission = savedMission,
            game = game,
        )
    } catch (_: Exception) {
        null
    }
}
