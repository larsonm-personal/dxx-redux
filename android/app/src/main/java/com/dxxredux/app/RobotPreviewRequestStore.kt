package com.dxxredux.app

import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.Locale

internal data class RobotPreviewRuntimeRequest(
    val game: String,
    val requestFile: File,
    val dataDir: File,
    val robotNumber: Int,
    val robotLabel: String,
)

internal object RobotPreviewRequestStore : PreviewRequestStore("robot") {
    fun baseGameForFile(name: String): String? =
        when (name.lowercase(Locale.US)) {
            "descent.hog", "descent.pig" -> GameFileFormats.GAME_D1
            "descent2.hog", "d2demo.hog", "descent2.ham", "d2demo.ham" -> GameFileFormats.GAME_D2
            else -> null
        }

    fun findSourceLevel(
        levels: List<LevelMetadataLevelRow>,
        item: LevelMetadataReplacementItem,
    ): LevelMetadataLevelRow? =
        levels.firstOrNull { row -> row.isPreviewable() && row.replacementGroups.any { item in it.items } }

    internal fun navigationEntries(
        levels: List<LevelMetadataLevelRow>,
    ): List<Pair<LevelMetadataLevelRow, LevelMetadataReplacementItem>> =
        levels
            .filter { it.isPreviewable() }
            .flatMap { row ->
                row.replacementGroups
                    .flatMap { it.items }
                    .filter { it.kind == "robot" && it.number >= 0 }
                    .map { row to it }
            }.distinctBy { it.second }

    fun create(
        cacheDir: File,
        target: LevelMetadataTarget,
        row: LevelMetadataLevelRow,
        item: LevelMetadataReplacementItem,
        robotLabel: String,
        levels: List<LevelMetadataLevelRow> = listOf(row),
    ): PreviewLaunchRequest {
        require(item.kind == "robot" && item.number >= 0) { "Replacement is not a previewable robot" }
        require(row.isPreviewable() && row.replacementGroups.any { item in it.items }) {
            "Robot replacement is not present in a successfully scanned level"
        }
        val entries = navigationEntries(levels)
        val selectedIndex = entries.indexOfFirst { it.second == item }
        require(selectedIndex >= 0) { "Selected robot is missing from mission replacements" }
        return createRequest(cacheDir, target.game) { workDir ->
            levelRequest(target, entries[selectedIndex].first, workDir)
                .put("robot_number", item.number)
                .put("robot_label", robotLabel)
                .put("robot_numbers", JSONArray(entries.map { it.second.number }.distinct()))
                .put("robot_navigation", navigationJson(entries))
                .put("robot_navigation_index", selectedIndex)
        }
    }

    private fun navigationJson(entries: List<Pair<LevelMetadataLevelRow, LevelMetadataReplacementItem>>): JSONArray =
        JSONArray(
            entries.map { (source, replacement) ->
                JSONObject()
                    .put("robot_number", replacement.number)
                    .put("level_file", source.levelFile)
                    .put("level_num", source.levelNum)
                    .put("secret_level", source.secret)
            },
        )

    fun createBase(
        cacheDir: File,
        game: String,
        dataDir: File,
        robotNumber: Int,
        robotLabel: String,
    ): PreviewLaunchRequest {
        require(robotNumber >= 0) { "Robot preview number is invalid" }
        val base = directory(dataDir.path, "base data")
        return createRequest(cacheDir, game) { workDir ->
            JSONObject()
                .put("schema", schema)
                .put("request_id", workDir.name)
                .put("game", game)
                .put("source_name", if (game == GameFileFormats.GAME_D1) "Descent" else "Descent 2")
                .put("source_type", "base_game")
                .put("data_dir", base.absolutePath)
                .put("base_game", true)
                .put("level_num", 0)
                .put("robot_number", robotNumber)
                .put("robot_label", robotLabel)
        }
    }

    fun validateForLaunch(
        cacheDir: File,
        requestPath: String,
        expectedGame: String,
    ): RobotPreviewRuntimeRequest {
        val (requestFile, dataDir, request) = readRequest(cacheDir, requestPath, expectedGame)
        val robotNumber = request.optInt("robot_number", -1)
        require(robotNumber >= 0) { "Robot preview number is invalid" }
        request.optJSONArray("robot_numbers")?.let { numbers ->
            val navigationNumbers =
                List(numbers.length()) { index -> numbers.optInt(index, -1) }
            require(navigationNumbers.isNotEmpty() && navigationNumbers.all { it >= 0 }) {
                "Robot preview navigation list is invalid"
            }
            require(navigationNumbers.distinct().size == navigationNumbers.size) {
                "Robot preview navigation list contains duplicates"
            }
            require(robotNumber in navigationNumbers) {
                "Robot preview navigation list does not contain the selected robot"
            }
        }
        request.optJSONArray("robot_navigation")?.let { entries ->
            val index = request.optInt("robot_navigation_index", -1)
            require(index in 0 until entries.length()) { "Robot preview navigation index is invalid" }
            for (entryIndex in 0 until entries.length()) {
                val entry = entries.getJSONObject(entryIndex)
                require(entry.optInt("robot_number", -1) >= 0 && entry.optString("level_file").isNotBlank()) {
                    "Robot preview navigation source is invalid"
                }
            }
            val selected = entries.getJSONObject(index)
            require(
                selected.getInt("robot_number") == robotNumber &&
                    selected.getString("level_file") == request.optString("level_file"),
            ) {
                "Robot preview navigation selection does not match source level"
            }
        }
        return RobotPreviewRuntimeRequest(
            expectedGame,
            requestFile,
            dataDir,
            robotNumber,
            request.optString("robot_label", "Robot $robotNumber"),
        )
    }
}
