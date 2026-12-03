package com.dxxredux.app

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File

internal suspend fun xlCompatibilityAnalysisFailure(target: LevelMetadataTarget): LevelMetadataResult? {
    // The OpenGL D2 worker checks the selected member and its mounted resources.
    if (target.game == "d2" && target.contentGame == "d2" && BuildConfig.RENDERER == "OpenGL ES") return null
    val blockers = inspectXlCompatibilityTarget(target).analysisBlockers()
    if (blockers.isEmpty()) return null
    return LevelMetadataResult.failed(
        source = target.displayName,
        game = target.game,
        problem =
            "XL feature inspection is available above. " +
                "Route simulation and classic-engine level statistics are not available for this XL format.",
        diagnostics = blockers.map { "${it.source}: ${it.summary}" },
        failureKind = "unsupported_format",
    )
}

internal suspend fun inspectXlCompatibilityTarget(target: LevelMetadataTarget): List<XlCompatibilityReport> =
    withContext(Dispatchers.IO) {
        buildList {
            target.packageCompatibility?.let { add(it) }
            val archive = target.archivePath?.let(::File)
            if (archive?.isFile == true) {
                target.archiveEntries.distinct().forEach { path ->
                    if (GameFileFormats.extensionOf(path) in setOf("hog", "mn2", "msn", "rl2")) {
                        val summary =
                            runCatching {
                                GameFileMetadata.summarizeZipConstituent(
                                    archive,
                                    path,
                                    path.substringAfterLast('/'),
                                )
                            }.getOrNull()
                        addAll(summary?.xlCompatibility.orEmpty())
                    }
                }
            } else {
                val source = target.sourcePath?.let(::File)
                if (source?.isFile == true) {
                    addAll(
                        runCatching {
                            GameFileMetadata.summarizeLocalFile(
                                source,
                            )
                        }.getOrNull()?.xlCompatibility.orEmpty(),
                    )
                } else {
                    val root = source?.takeIf { it.isDirectory } ?: target.extraDataDir?.let(::File)
                    if (root != null) {
                        val names =
                            target.hogFiles +
                                listOfNotNull(target.hogFile, target.missionFilename, target.levelFile) +
                                target.normalLevelFiles +
                                target.secretLevelFiles
                        names.distinct().forEach { name ->
                            val file = File(root, name).canonicalFile
                            if (file.toPath().startsWith(root.canonicalFile.toPath()) && file.isFile) {
                                addAll(
                                    runCatching {
                                        GameFileMetadata.summarizeLocalFile(
                                            file,
                                        )
                                    }.getOrNull()?.xlCompatibility.orEmpty(),
                                )
                            }
                        }
                    }
                }
            }
        }.distinctBy { it.source }
    }
