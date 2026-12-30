package com.dxxredux.app

import java.io.File

internal data class LevelPreviewRuntimeRequest(
    val game: String,
    val requestFile: File,
    val dataDir: File,
)

internal object LevelPreviewRequestStore : PreviewRequestStore("level") {
    fun create(
        cacheDir: File,
        target: LevelMetadataTarget,
        row: LevelMetadataLevelRow,
    ): PreviewLaunchRequest {
        val knownLevels = target.normalLevelFiles + target.secretLevelFiles + listOfNotNull(target.levelFile)
        require(knownLevels.isEmpty() || knownLevels.any { it.equals(row.levelFile, ignoreCase = true) }) {
            "Preview level is not part of the selected metadata target"
        }
        return createRequest(cacheDir, target.game) { workDir -> levelRequest(target, row, workDir) }
    }

    fun validateForLaunch(
        cacheDir: File,
        requestPath: String,
        expectedGame: String,
    ): LevelPreviewRuntimeRequest {
        val request = readRequest(cacheDir, requestPath, expectedGame)
        return LevelPreviewRuntimeRequest(expectedGame, request.file, request.dataDir)
    }
}
