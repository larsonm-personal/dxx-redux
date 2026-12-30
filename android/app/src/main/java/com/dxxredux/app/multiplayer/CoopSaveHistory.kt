package com.dxxredux.app.multiplayer

import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.IOException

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

internal fun coopGameDirectory(
    filesDir: File,
    game: String,
): File {
    val directory = if (game == "d1") "d1x-redux" else "d2x-redux"
    return File(filesDir, directory)
}

private fun JSONObject.checkpointId(): String? = (opt("checkpoint_id") as? String)?.takeIf { it.isNotBlank() }

private fun JSONObject.saveSlot(): Int? = (opt("slot") as? Int)?.takeIf { it in 0..9 }

private fun JSONObject.strings(
    key: String,
    fallback: String = "",
): List<String> {
    val values = optJSONArray(key) ?: return emptyList()
    return List(values.length()) { values.optString(it, fallback) }
}

private fun coopSidecar(
    directory: File,
    mission: String?,
    name: String,
): File {
    // The root copy is the recent list. Each mission keeps its own copy beside its slots
    if (mission != null) {
        val scoped = CoopSaveCompatibility.slotFile(directory, mission, 0)?.resolveSibling(name)
        if (scoped?.isFile == true) return scoped
    }
    return File(directory, name)
}

/** Omit the mission filter only for the recent-games list. An empty string is the D1 built-in mission. */
internal fun readCoopAutosaveHistory(
    filesDir: File,
    game: String,
    myClientId: String,
    mission: String? = null,
): List<CoopSaveEntry> {
    val directory = coopGameDirectory(filesDir, game)
    val file = coopSidecar(directory, mission, "coop_autosave_history.json")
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
            val savedMission = save.opt("mission") as? String ?: return@mapNotNull null
            if (mission != null && !savedMission.equals(mission, ignoreCase = true)) return@mapNotNull null
            val clientIds = save.strings("client_ids")
            if (myClientId !in clientIds) return@mapNotNull null
            val slot = save.saveSlot() ?: return@mapNotNull null
            val level = save.opt("level") as? Int ?: return@mapNotNull null
            if (level == 0 || save.optString("type", "full_save") != "full_save") return@mapNotNull null
            // Deleting a save leaves its history in place. Without the engine we can only show the warning
            if (CoopSaveCompatibility.slotFile(directory, savedMission, slot)?.isFile == false) return@mapNotNull null
            CoopSaveEntry(
                slot = slot,
                level = level,
                timestamp = save.optLong("timestamp", 0),
                numPlayers = save.optInt("num_players", 0),
                callsigns = save.strings("callsigns", "?"),
                clientIds = clientIds,
                levelTimeSeconds = save.optInt("level_time_seconds", 0),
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
            choice.put("kind", "level_start_highest")
            choice.put("checkpoint_id", selection.checkpointId)
        }

        selection?.slot != null -> {
            choice.put("kind", "slot").put("slot", selection.slot)
        }

        else -> {
            choice.put("kind", "fresh")
        }
    }
    val dir = coopGameDirectory(filesDir, game)
    dir.mkdirs()
    File(dir, "coop_restore_slot.txt").writeText(choice.toString())
}

/** A missing or unreadable choice differs from an explicit fresh start. Also accept legacy numeric slots. */
internal fun readCoopRestoreSelection(
    filesDir: File,
    game: String,
): CoopRestoreSelection? {
    val file = File(coopGameDirectory(filesDir, game), "coop_restore_slot.txt")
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
            "slot" -> json.saveSlot()?.let { CoopRestoreSelection(it) }
            "level_start_highest" -> json.checkpointId()?.let { CoopRestoreSelection(null, it) }
            "fresh" -> CoopRestoreSelection(null)
            else -> null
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

internal data class CoopLevelStart(
    val id: String,
    val file: File,
    val manifest: JSONObject,
)

/** The host's compatibility check and the picker must resolve the same checkpoint. */
internal fun coopLevelStarts(
    directory: File,
    mission: String,
): List<CoopLevelStart> {
    val manifests =
        directory.listFiles { file ->
            file.isFile && file.name.startsWith("coop_level_start_") && file.extension == "json"
        } ?: return emptyList()
    return manifests.mapNotNull { file ->
        try {
            val json = JSONObject(file.readText())
            val id = json.checkpointId() ?: return@mapNotNull null
            if (json.optString("type") != "level_start_highest" ||
                !json.getString("mission").equals(mission, ignoreCase = true) ||
                json.optInt("level", 0) <= 0
            ) {
                return@mapNotNull null
            }
            val save = File(directory, json.getString("save_path")).canonicalFile
            if (!save.path.startsWith(directory.canonicalPath + File.separator)) return@mapNotNull null
            CoopLevelStart(id, save, json)
        } catch (_: Exception) {
            null
        }
    }
}

internal fun readCoopLevelStartCheckpointsForClient(
    filesDir: File,
    game: String,
    mission: String,
    myClientId: String,
): List<CoopSaveEntry> =
    coopLevelStarts(coopGameDirectory(filesDir, game), mission)
        .mapNotNull { (id, file, json) ->
            val clientIds = json.strings("client_ids")
            if (myClientId !in clientIds || !file.isFile || file.length() != json.optLong("size", -1)) {
                return@mapNotNull null
            }
            if (coopLevelStartChecksum(file) != json.optLong("checksum", -1)) return@mapNotNull null
            CoopSaveEntry(
                slot = -1,
                level = json.getInt("level"),
                timestamp = json.optLong("timestamp", 0),
                numPlayers = json.optInt("num_players", 0),
                callsigns = json.strings("callsigns", "?"),
                clientIds = clientIds,
                type = "level_start_highest",
                totalScore = json.optInt("total_score", 0),
                mission = json.getString("mission"),
                game = game,
                checkpointId = id,
            )
        }.sortedByDescending { it.level }

private fun coopLevelStartChecksum(file: File): Long? =
    try {
        var hash = 2166136261L
        file.forEachBlock { bytes, size ->
            for (index in 0 until size) {
                hash = (hash xor (bytes[index].toLong() and 0xff)) * 16777619L and 0xffffffffL
            }
        }
        if (hash == 0L) 1L else hash
    } catch (_: IOException) {
        null
    }

/** Legacy progress has no participant list. Newer progress belongs only to the listed players. */
internal fun readCoopProgressAsEntry(
    filesDir: File,
    game: String,
    mission: String,
    myClientId: String,
): CoopSaveEntry? {
    val file = coopSidecar(coopGameDirectory(filesDir, game), mission, "coop_progress.json")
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
