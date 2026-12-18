package com.dxxredux.app

import android.content.Context
import android.util.Log
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.delay
import java.io.File
import java.io.IOException

internal object RouteMetadataBackground {
    private const val TOTAL_TIMEOUT_MS = 10L * 60L * 1_000L
    private const val RETRY_DELAY_MS = 2_000L

    suspend fun computeMission(
        context: Context,
        game: String,
        contentGame: String,
        mission: String,
        currentLevelNum: Int,
        currentLevelFile: String,
        currentRouteReadiness: String,
        normalLevelFiles: List<String>,
        secretLevelFiles: List<String>,
        secretEntryLevels: List<Int>,
        missionAssetContext: String,
        playerProfile: RouteMetadataPlayerProfile,
        onCurrentReady: (Boolean) -> Unit,
        onCurrentProgress: (Int, RouteMetadataProgressState) -> Unit = { _, _ -> },
    ) {
        val fileSets = FileSetManager(context.filesDir)
        val dataDir = fileSets.getSetDir(fileSets.getActive()).absolutePath
        val ledger = RouteMetadataLedger(context.filesDir)
        val monitor = RouteMetadataPrecomputeMonitor(context.filesDir)
        val sourceIdentity =
            listOf(
                game,
                contentGame,
                mission,
                missionAssetContext,
                playerProfile.difficulty,
                playerProfile.laserLevel,
                File(dataDir).lastModified(),
                normalLevelFiles.joinToString("/"),
                secretLevelFiles.joinToString("/"),
            ).joinToString("|")
        val levels =
            RouteMetadataMissionOrdering.order(
                currentLevelNum,
                currentLevelFile,
                normalLevelFiles,
                secretLevelFiles,
                secretEntryLevels,
            )
        val currentWork = RouteMetadataCurrentWork.forReadiness(currentRouteReadiness)
        var currentReported = false
        val progressTracker = RouteMetadataCurrentProgressTracker(currentLevelNum)

        fun reportCurrent(
            ready: Boolean,
            failureDetail: String = "analysis ended without a current-level result",
        ) {
            if (!currentReported) {
                currentReported = true
                if (!ready) {
                    val message =
                        "Route metadata unavailable game=$game mission=$mission " +
                            "level=$currentLevelNum file=$currentLevelFile reason=$failureDetail"
                    DebugLog.log(DebugLogCategory.GAME, message)
                    Log.w("DXX-RouteMetadata", message)
                    runCatching {
                        monitor.coordinatorEvent(
                            "current_level_unavailable",
                            "game=$game level=$currentLevelNum file=$currentLevelFile reason=$failureDetail",
                            mission,
                        )
                    }.onFailure { Log.w("DXX-RouteMetadata", "Could not persist failure diagnostic", it) }
                }
                onCurrentReady(ready)
            }
        }

        try {
            if (currentWork.ready) reportCurrent(true)
            if (currentWork.ready) {
                progressTracker.onReadiness(currentLevelNum, currentRouteReadiness)?.let {
                    onCurrentProgress(it.permille, it.state)
                }
            }
            for (level in levels) {
                if (level.levelNum == currentLevelNum && currentWork.skip) continue
                val target =
                    LevelMetadataTarget(
                        displayName = "Active game mission",
                        game = game,
                        contentGame = contentGame,
                        sourceType = "active_level",
                        missionAssetContext = missionAssetContext,
                        playerProfile = playerProfile,
                        dataDir = dataDir,
                        missionName = mission,
                        levelFile = level.levelFile,
                        levelNum = level.levelNum,
                        normalLevelFiles = if (level.levelNum > 0) listOf(level.levelFile) else emptyList(),
                        secretLevelFiles = if (level.levelNum < 0) listOf(level.levelFile) else emptyList(),
                    )
                val jobId =
                    listOf(
                        game,
                        mission,
                        level.levelNum.toString(),
                        level.levelFile,
                        sourceIdentity,
                        ROUTE_METADATA_CACHE_GENERATION.toString(),
                    ).joinToString("|")
                val existing = ledger.read(jobId)
                if (level.levelNum != currentLevelNum &&
                    existing?.status == RouteMetadataLedgerStatus.COMPLETE &&
                    cacheArtifact(context, game, existing.cacheFile).isFile
                ) {
                    continue
                }
                if (existing?.status == RouteMetadataLedgerStatus.FAILED) {
                    if (level.levelNum == currentLevelNum) {
                        progressTracker.onFailure(level.levelNum)?.let {
                            onCurrentProgress(it.permille, it.state)
                        }
                        reportCurrent(
                            false,
                            "cached_failure kind=${existing.failureKind} " +
                                "count=${existing.failureCount} updated_at_ms=${existing.updatedAtMs} " +
                                "fingerprint=${existing.failureFingerprint}",
                        )
                    }
                    continue
                }

                var priority =
                    if (level.levelNum == currentLevelNum) currentWork.priority else level.priority
                var attempt = 0
                while (true) {
                    val analysisStartedAt = System.currentTimeMillis()
                    var lastHeartbeatAt = android.os.SystemClock.elapsedRealtime()
                    val result =
                        LevelMetadataAnalyzer.analyze(
                            context,
                            target,
                            background = true,
                            priority = priority,
                            cpuDutyControlFile =
                                if (level.levelNum == currentLevelNum && !currentReported) {
                                    RouteMetadataInGameCpuPolicy.controlFile(context.filesDir)
                                } else {
                                    null
                                },
                            totalTimeoutMs = TOTAL_TIMEOUT_MS,
                            onProgress = { progress ->
                                val now = android.os.SystemClock.elapsedRealtime()
                                if (now - lastHeartbeatAt >= 30_000L) {
                                    monitor.heartbeat(
                                        RouteMetadataPrecomputeJob(target, sourceIdentity, enabled = true),
                                        priority,
                                        routeMetadataProgressDetail(progress),
                                    )
                                    lastHeartbeatAt = now
                                }
                                progressTracker.onAnalysisProgress(level.levelNum, progress)?.let {
                                    onCurrentProgress(it.permille, it.state)
                                }
                            },
                        )
                    val row = result.levels.singleOrNull()
                    val cacheFile = row?.routeCacheFile.orEmpty()
                    val cachePublished = cacheFile.isNotBlank() && cacheArtifact(context, game, cacheFile).isFile
                    val assessment =
                        RouteMetadataAttemptClassifier.classify(
                            result,
                            cachePublished,
                            ledger.read(jobId),
                        )
                    val recorded = ledger.record(jobId, assessment)
                    monitor.inGameLevelFinished(
                        mission,
                        level.levelNum,
                        level.levelFile,
                        recorded.status,
                        priority,
                        System.currentTimeMillis() - analysisStartedAt,
                    )
                    RouteMetadataDiagnostics.log(
                        "Route metadata in-game level=${level.levelNum} " +
                            "priority=${priority.wireName} status=${recorded.status.wireName} " +
                            "readiness=${row?.routeReadiness.orEmpty()} progress=${recorded.progressToken}",
                    )

                    if (level.levelNum == currentLevelNum &&
                        cachePublished &&
                        row?.routeReadiness in setOf("next_ready", "complete")
                    ) {
                        progressTracker.onReadiness(level.levelNum, row?.routeReadiness.orEmpty())?.let {
                            onCurrentProgress(it.permille, it.state)
                        }
                        reportCurrent(true)
                        priority = RouteMetadataPriority.NEXT
                    }
                    if (assessment.status == RouteMetadataLedgerStatus.COMPLETE) {
                        if (level.levelNum == currentLevelNum) reportCurrent(true)
                        break
                    }
                    if (assessment.status == RouteMetadataLedgerStatus.FAILED || !assessment.shouldRetry) {
                        if (level.levelNum == currentLevelNum) {
                            progressTracker.onFailure(level.levelNum)?.let {
                                onCurrentProgress(it.permille, it.state)
                            }
                            reportCurrent(
                                false,
                                "worker_failure kind=${assessment.failureKind} " +
                                    "status=${result.status} readiness=${row?.routeReadiness.orEmpty()} " +
                                    "cache_published=$cachePublished count=${recorded.failureCount} " +
                                    "fingerprint=${assessment.failureFingerprint} " +
                                    "problems=${(result.problems + row?.problems.orEmpty()).distinct().joinToString(
                                        "; ",
                                    )}",
                            )
                        }
                        Log.w(
                            "DXX-RouteMetadata",
                            "Route metadata stopped level=${level.levelNum} kind=${assessment.failureKind}",
                        )
                        break
                    }
                    attempt++
                    delay(minOf(attempt * RETRY_DELAY_MS, 10_000L))
                }
            }
            monitor.inGameMissionFinished(mission, levels.size)
        } catch (e: CancellationException) {
            reportCurrent(false, "cancelled")
            throw e
        } catch (e: IOException) {
            // Optional background caches must not terminate gameplay when storage becomes unavailable
            Log.w("DXX-RouteMetadata", "Route metadata storage unavailable", e)
            reportCurrent(false, "storage=${e.message.orEmpty()}")
        } catch (e: Exception) {
            reportCurrent(false, "exception=${e.javaClass.simpleName} message=${e.message.orEmpty()}")
            throw e
        } finally {
            reportCurrent(false)
        }
    }

    private fun cacheArtifact(
        context: Context,
        game: String,
        filename: String,
    ): File {
        val gameDir = if (game == GameFileFormats.GAME_D1) "d1x-redux" else "d2x-redux"
        return File(File(context.filesDir, gameDir), filename)
    }
}

internal enum class RouteMetadataProgressState(
    val wireValue: Int,
) {
    CALCULATING(0),
    USEFUL(1),
    COMPLETE(2),
    FAILED(3),
}

internal data class RouteMetadataProgressEvent(
    val permille: Int,
    val state: RouteMetadataProgressState,
)

internal class RouteMetadataCurrentProgressTracker(
    private val currentLevelNum: Int,
) {
    private var permille = 0

    fun onAnalysisProgress(
        levelNum: Int,
        progress: LevelMetadataAnalysisProgress,
    ): RouteMetadataProgressEvent? {
        if (levelNum != currentLevelNum) return null
        permille = maxOf(permille, progress.estimatedLevel?.completed ?: 0).coerceAtMost(999)
        return RouteMetadataProgressEvent(permille, RouteMetadataProgressState.CALCULATING)
    }

    fun onReadiness(
        levelNum: Int,
        readiness: String,
    ): RouteMetadataProgressEvent? {
        if (levelNum != currentLevelNum) return null
        return when (readiness) {
            "complete" -> {
                permille = LevelMetadataLevelProgressEstimator.TOTAL
                RouteMetadataProgressEvent(permille, RouteMetadataProgressState.COMPLETE)
            }

            "next_ready" -> {
                permille = permille.coerceAtMost(999)
                RouteMetadataProgressEvent(permille, RouteMetadataProgressState.USEFUL)
            }

            else -> {
                null
            }
        }
    }

    fun onFailure(levelNum: Int): RouteMetadataProgressEvent? =
        if (levelNum == currentLevelNum) {
            RouteMetadataProgressEvent(permille, RouteMetadataProgressState.FAILED)
        } else {
            null
        }
}
