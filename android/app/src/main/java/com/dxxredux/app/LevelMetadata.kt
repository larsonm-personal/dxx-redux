package com.dxxredux.app

import android.app.ActivityManager
import android.app.Service
import android.content.Context
import android.content.Intent
import android.os.IBinder
import android.os.Process
import android.os.SystemClock
import android.util.Log
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.RandomAccessFile
import java.util.Locale
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean

private const val LEVEL_METADATA_TIMEOUT_MS = 120_000L
internal const val LEVEL_METADATA_POLL_MS = 100L
private const val LEVEL_METADATA_WORKER_START_TIMEOUT_MS = 5_000L
private const val LEVEL_METADATA_WORKER_RESULT_GRACE_MS = 1_000L
private const val LEVEL_METADATA_CANCELLATION_GRACE_MS = 2_000L
private const val LEVEL_METADATA_PROGRESS_EXTENSION_MS = 120_000L
private const val LEVEL_METADATA_MAX_ZIP_FILES = 240
private const val LEVEL_METADATA_MAX_ZIP_TOTAL_BYTES = 256L * 1024L * 1024L
private const val LEVEL_METADATA_MAX_ZIP_ENTRY_BYTES = 64L * 1024L * 1024L
private const val LEVEL_METADATA_D1_PROCESS_SUFFIX = ":levelmeta_d1"
private const val LEVEL_METADATA_D2_PROCESS_SUFFIX = ":levelmeta_d2"
private const val LEVEL_METADATA_CACHE_MAX_AGE_MS = 24L * 60L * 60L * 1_000L
private const val LEVEL_METADATA_WORKER_FILE = "worker.json"
private const val LEVEL_METADATA_QUEUED_FILE = "queued.json"
private const val LEVEL_METADATA_CANCELLATION_FILE = "cancel"
private const val LEVEL_METADATA_WORKER_OWNER_D1_FILE = "worker-owner-d1.json"
private const val LEVEL_METADATA_WORKER_OWNER_D2_FILE = "worker-owner-d2.json"
private const val LEVEL_METADATA_WORKER_IDENTITY_MAX_BYTES = 4_096L
private const val LEVEL_METADATA_GLOBAL_LOCK_FILE = "worker-global.lock"

internal data class RouteMetadataPlayerProfile(
    val difficulty: Int,
    val laserLevel: Int,
)

internal data class LevelMetadataTarget(
    val displayName: String,
    val game: String,
    val sourceType: String,
    val sourcePath: String? = null,
    val dataDir: String? = null,
    val extraDataDir: String? = null,
    val missionName: String? = null,
    val missionDisplayName: String? = null,
    val missionFilename: String? = null,
    val missionPath: String? = null,
    val missionType: String? = null,
    val missionModeFlags: Set<String> = emptySet(),
    val levelFile: String? = null,
    val levelNum: Int = 1,
    val hogFile: String? = null,
    val hogFiles: List<String> = emptyList(),
    val assetArchives: List<String> = emptyList(),
    val normalLevelFiles: List<String> = emptyList(),
    val secretLevelFiles: List<String> = emptyList(),
    val archivePath: String? = null,
    val archiveEntries: List<String> = emptyList(),
    val missionAssetContext: String = "",
    val provenanceDates: List<ArchiveProvenanceDate> = emptyList(),
    // Engine selects the worker/cache namespace; content selects its native asset lifecycle
    val contentGame: String = game,
    // Snapshot from the verified extraction catalog; never used for runtime admission
    val packageCompatibility: XlCompatibilityReport? = null,
    val playerProfile: RouteMetadataPlayerProfile? = null,
)

internal data class LevelMetadataCheckpointUpdate(
    val progress: MetadataLoadProgress,
    val activityId: String,
    val stage: String = "level_progress",
    val phase: String = "",
    val taskId: Int = 0,
    val levelIdentity: String = "",
    val analysisProgress: LevelMetadataAnalysisProgress =
        LevelMetadataAnalysisProgress(overall = progress),
)

internal data class LevelMetadataAnalysisProgress(
    val overall: MetadataLoadProgress,
    val currentLevel: MetadataLoadProgress? = null,
    val estimatedLevel: MetadataLoadProgress? = null,
)

internal class LevelMetadataLevelProgressEstimator {
    companion object {
        const val TOTAL = 1_000
        private const val SECRET_END = 100
        private const val TOPOLOGY_END = 200
        private const val SUMMARY_END = 300
        private const val ROUTE_SPAN = TOTAL - SUMMARY_END
        private const val FIRST_ROUTE_INNER_TASK_ID = 5
        private const val UNFINISHED_MAX = TOTAL - 1
    }

    private var levelIdentity = ""
    private var maximum = 0

    fun observe(update: LevelMetadataCheckpointUpdate): MetadataLoadProgress {
        if (update.levelIdentity.isNotBlank() && update.levelIdentity != levelIdentity) {
            levelIdentity = update.levelIdentity
            maximum = 0
        }
        val rawFraction =
            update.progress.fraction
                ?.toDouble()
                ?.coerceIn(0.0, 1.0) ?: 0.0
        val candidate =
            when {
                update.stage == "level_done" -> {
                    TOTAL
                }

                update.stage != "level_progress" -> {
                    maximum
                }

                update.phase == "secret_areas" -> {
                    (rawFraction * SECRET_END).toInt()
                }

                update.phase == "level_topology" -> {
                    SECRET_END + (rawFraction * (TOPOLOGY_END - SECRET_END)).toInt()
                }

                update.phase == "level_summary" -> {
                    TOPOLOGY_END + (rawFraction * (SUMMARY_END - TOPOLOGY_END)).toInt()
                }

                update.phase == "route_planning" && update.progress.completed >= update.progress.total -> {
                    TOTAL
                }

                else -> {
                    val completedInnerTasks =
                        (update.taskId - FIRST_ROUTE_INNER_TASK_ID).coerceAtLeast(0)
                    val estimatedInner = 1.0 - Math.pow(0.9, completedInnerTasks + rawFraction)
                    SUMMARY_END + (ROUTE_SPAN * estimatedInner).toInt()
                }
            }
        maximum = maxOf(maximum, candidate.coerceIn(0, if (candidate >= TOTAL) TOTAL else UNFINISHED_MAX))
        return MetadataLoadProgress("Estimated level progress", maximum, TOTAL)
    }
}

internal class LevelMetadataProgressDeadline(
    startedAtMs: Long,
    private val initialTimeoutMs: Long = LEVEL_METADATA_TIMEOUT_MS,
    private val progressExtensionMs: Long = LEVEL_METADATA_PROGRESS_EXTENSION_MS,
) {
    private var deadlineMs = startedAtMs + initialTimeoutMs
    private var activityId: String? = null
    private var creditedCompleted = 0

    fun observe(
        update: LevelMetadataCheckpointUpdate,
        nowMs: Long,
    ) {
        val progress = update.progress
        if (progress.total <= 0) return
        val completed = progress.completed.coerceIn(0, progress.total)
        if (update.activityId != activityId) {
            activityId = update.activityId
            creditedCompleted = completed
            deadlineMs = maxOf(deadlineMs, nowMs + progressExtensionMs)
            return
        }
        if (completed <= creditedCompleted) return
        creditedCompleted = completed
        deadlineMs = maxOf(deadlineMs, nowMs + progressExtensionMs)
    }

    fun isExpired(nowMs: Long): Boolean = nowMs >= deadlineMs
}

internal class LevelMetadataWorkerResultGrace(
    private val graceMs: Long = LEVEL_METADATA_WORKER_RESULT_GRACE_MS,
) {
    private var workerMissingSinceMs: Long? = null

    fun shouldStop(
        workerRunning: Boolean,
        resultExists: Boolean,
        startTimeoutElapsed: Boolean,
        nowMs: Long,
    ): Boolean {
        if (workerRunning || resultExists || !startTimeoutElapsed) {
            workerMissingSinceMs = null
            return false
        }
        val missingSince = workerMissingSinceMs
        if (missingSince == null) {
            workerMissingSinceMs = nowMs
            return false
        }
        return nowMs - missingSince >= graceMs
    }
}

internal data class LevelMetadataWorkerIdentity(
    val requestId: String,
    val pid: Int,
    val processStartTicks: Long,
) {
    fun matches(
        expectedRequestId: String,
        runningPid: Int,
        runningStartTicks: Long?,
    ): Boolean =
        requestId == expectedRequestId &&
            pid == runningPid &&
            runningStartTicks == processStartTicks

    fun toJson(): String =
        JSONObject()
            .put("request_id", requestId)
            .put("pid", pid)
            .put("process_start_ticks", processStartTicks)
            .toString(2) + "\n"

    companion object {
        fun fromJson(text: String): LevelMetadataWorkerIdentity? =
            runCatching {
                val json = JSONObject(text)
                val requestId = json.optString("request_id")
                val pid = json.optInt("pid", -1)
                val processStartTicks = json.optLong("process_start_ticks", -1L)
                if (requestId.isBlank() || pid <= 0 || processStartTicks < 0L) return@runCatching null
                LevelMetadataWorkerIdentity(requestId, pid, processStartTicks)
            }.getOrNull()
    }
}

internal object LevelMetadataWorkerOwnerStore {
    @Synchronized
    fun publish(
        file: File,
        identity: LevelMetadataWorkerIdentity,
    ) {
        file.parentFile?.mkdirs()
        RandomAccessFile(file, "rw").use { owner ->
            owner.channel.lock().use {
                owner.setLength(0)
                owner.write(identity.toJson().toByteArray(Charsets.UTF_8))
                owner.fd.sync()
            }
        }
    }

    @Synchronized
    fun read(file: File): LevelMetadataWorkerIdentity? {
        if (!file.isFile) return null
        return runCatching {
            RandomAccessFile(file, "rw").use { owner ->
                owner.channel.lock().use { readLocked(owner) }
            }
        }.getOrNull()
    }

    @Synchronized
    fun clearIfOwned(
        file: File,
        identity: LevelMetadataWorkerIdentity,
    ) {
        if (!file.isFile) return
        runCatching {
            RandomAccessFile(file, "rw").use { owner ->
                owner.channel.lock().use {
                    if (readLocked(owner) == identity) {
                        owner.setLength(0)
                        owner.fd.sync()
                    }
                }
            }
        }
    }

    private fun readLocked(owner: RandomAccessFile): LevelMetadataWorkerIdentity? {
        val length = owner.length()
        if (length <= 0L || length > LEVEL_METADATA_WORKER_IDENTITY_MAX_BYTES) return null
        val bytes = ByteArray(length.toInt())
        owner.seek(0)
        owner.readFully(bytes)
        return LevelMetadataWorkerIdentity.fromJson(bytes.toString(Charsets.UTF_8))
    }
}

internal fun levelMetadataBackgroundRequestPriority(
    cacheRoot: File,
    identity: LevelMetadataWorkerIdentity,
): RouteMetadataPriority? =
    runCatching {
        val request = JSONObject(File(File(cacheRoot, identity.requestId), "request.json").readText(Charsets.UTF_8))
        if (request.optString("request_id") != identity.requestId || !request.optBoolean("background")) {
            return@runCatching null
        }
        RouteMetadataPriority.entries.firstOrNull { it.wireName == request.optString("priority") }
    }.getOrNull()

internal fun parseProcessStartTicks(stat: String): Long? {
    val commandEnd = stat.lastIndexOf(')')
    if (commandEnd < 0 || commandEnd + 1 >= stat.length) return null
    val fields = stat.substring(commandEnd + 1).trim().split(Regex("\\s+"))
    return fields.getOrNull(19)?.toLongOrNull()?.takeIf { it >= 0L }
}

private fun processStartTicks(pid: Int): Long? =
    runCatching { parseProcessStartTicks(File("/proc/$pid/stat").readText(Charsets.US_ASCII)) }.getOrNull()

private fun workerOwnerFile(
    cacheRoot: File,
    game: String,
): File =
    File(
        cacheRoot,
        if (game == GameFileFormats.GAME_D1) {
            LEVEL_METADATA_WORKER_OWNER_D1_FILE
        } else {
            LEVEL_METADATA_WORKER_OWNER_D2_FILE
        },
    )

internal data class LevelMetadataRouteOpenLink(
    val seg: Int = -1,
    val side: Int = -1,
    val wall: Int = -1,
)

internal data class LevelMetadataPosition(
    val x: Double,
    val y: Double,
    val z: Double,
)

internal data class LevelMetadataRouteStep(
    val index: Int,
    val kind: String,
    val activationKind: String = "",
    val requiredWeapon: String = "",
    val calculated: Boolean = true,
    val label: String,
    val seg: Int = -1,
    val side: Int = -1,
    val wall: Int = -1,
    val labelPosition: LevelMetadataPosition? = null,
    val distance: Double = 0.0,
    val key: String = "",
    val canBeBypassed: Boolean = false,
    val keyCarrierObjnum: Int = -1,
    val trigger: Int = -1,
    val triggerType: String = "",
    val triggerTypeId: Int = -1,
    val opens: List<LevelMetadataRouteOpenLink> = emptyList(),
)

internal data class LevelMetadataReplacement(
    val kind: String,
    val label: String,
    val baseGame: Int = 0,
    val mod: Int = 0,
    val baseGameText: String = "",
    val modText: String = "",
    val format: String = "integer",
)

internal data class LevelMetadataReplacementItem(
    val kind: String,
    val number: Int,
    val label: String,
    val summary: String,
    val fields: List<LevelMetadataReplacement>,
)

internal data class LevelMetadataReplacementGroup(
    val kind: String,
    val label: String,
    val summary: String,
    val items: List<LevelMetadataReplacementItem>,
)

internal data class MissionIntentDeclarations(
    val anarchyOnly: Boolean,
    val normal: Boolean,
    val coop: Boolean,
    val anarchy: Boolean,
    val roboAnarchy: Boolean,
    val captureFlag: Boolean,
    val hoard: Boolean,
) {
    fun enabledLabels(): List<String> =
        buildList {
            if (anarchyOnly) add("Anarchy-only mission")
            if (normal) add("Normal")
            if (coop) add("Coop")
            if (anarchy) add("Anarchy")
            if (roboAnarchy) add("Robo-anarchy")
            if (captureFlag) add("Capture the flag")
            if (hoard) add("Hoard")
        }
}

internal data class MissionIntentSummary(
    val classification: String,
    val rule: String,
    val confidence: String,
    val reason: String,
    val declarations: MissionIntentDeclarations,
    val normalLevels: Int,
    val campaignActorLevels: Int,
    val arenaLikeLevels: Int,
    val soloLikeLevels: Int,
    val playerStartMin: Int,
    val playerStartMax: Int,
    val coopStartMin: Int,
    val coopStartMax: Int,
    val robots: Int,
    val hostages: Int,
    val matcens: Int,
    val guidebots: Int,
    val powerups: Int,
    val reactors: Int,
)

internal data class LevelMetadataLevelRow(
    val levelNum: Int,
    val secret: Boolean,
    val levelName: String,
    val levelFile: String,
    val segmentCount: Int = 0,
    val wallCount: Int = 0,
    val triggerCount: Int = 0,
    val objectCount: Int = 0,
    val textureCount: Int = 0,
    val playerStarts: Int = 0,
    val coopOnlyStarts: Int = 0,
    val powerups: Int = 0,
    val reactors: Int = 0,
    val robots: Int,
    val hostages: Int,
    val secrets: Int,
    val secretAreasComplete: Boolean = false,
    val matcens: Int,
    val energyCenters: Int,
    val mineVolume: Double,
    val mineVolumeNormalized: Double,
    val mineVolumeText: String,
    val travelDistance: Double,
    val travelTimeSeconds: Int,
    val travelTimeText: String,
    val guidebotCount: Int,
    val guidebotPlaced: Boolean,
    val guidebotAccessible: Boolean,
    val guidebotPlacementNote: String,
    val guidebotNote: String,
    val routeStatus: String,
    val routeProblem: String,
    val routeNote: String,
    val routeRequiredKeyMask: Int = 0,
    val routeCompletingKeyMaskSet: Int = 0,
    val routeCacheFile: String = "",
    val routeReadiness: String = "",
    val failureKind: String = "",
    val visibilityEntries: Int = 0,
    val visibilityCheckpointSequence: Int = 0,
    val routeSteps: List<LevelMetadataRouteStep>,
    val status: String,
    val problems: List<String>,
    val notes: List<String>,
    val dataWarnings: List<String> = emptyList(),
    val replacements: List<LevelMetadataReplacement> = emptyList(),
    val replacementGroups: List<LevelMetadataReplacementGroup> = emptyList(),
)

internal data class LevelMetadataResult(
    val status: String,
    val source: String,
    val game: String,
    val missionName: String,
    val missionFilename: String,
    val coopStarts: String,
    val musicTracks: List<LevelMetadataMusicTrack>,
    val levels: List<LevelMetadataLevelRow>,
    val problems: List<String>,
    val diagnostics: List<String> = emptyList(),
    val failureKind: String = "",
    val missionIntent: MissionIntentSummary? = null,
    val nativeJson: String = "",
    val provenance: JSONObject? = null,
    val movies: MissionMovieScan? = null,
) {
    companion object {
        fun fromJson(text: String): LevelMetadataResult {
            val obj = JSONObject(text)
            val levels = obj.optJSONArray("levels") ?: JSONArray()
            val musicTracksJson = obj.optJSONArray("music_tracks") ?: JSONArray()
            val musicTracks =
                buildList {
                    for (index in 0 until musicTracksJson.length()) {
                        val row = musicTracksJson.optJSONObject(index) ?: continue
                        val events = row.optJSONArray("text_events") ?: JSONArray()
                        add(
                            LevelMetadataMusicTrack(
                                slotIndex = row.optInt("slot_index"),
                                slotKind = row.optString("slot_kind"),
                                filename = row.optString("filename"),
                                format = row.optString("format"),
                                resolvedName = row.optString("resolved_name"),
                                durationMs = row.optInt("duration_ms"),
                                metadata =
                                    MidiMetadata(
                                        parse_status = row.optString("parse_status", "invalid"),
                                        smf_format = row.optInt("smf_format"),
                                        track_count = row.optInt("track_count"),
                                        time_division = row.optInt("time_division"),
                                        title = row.optString("title"),
                                        composer = row.optString("composer"),
                                        display_name = row.optString("display_name"),
                                        metadata_source_filename = row.optString("metadata_source_filename"),
                                        inherited_from_midi = row.optBoolean("inherited_from_midi"),
                                        metadata_truncated = row.optBoolean("metadata_truncated"),
                                        text_events =
                                            buildList {
                                                for (eventIndex in 0 until events.length()) {
                                                    val event = events.optJSONObject(eventIndex) ?: continue
                                                    add(
                                                        MidiTextEvent(
                                                            track_index = event.optInt("track_index"),
                                                            type = event.optString("type"),
                                                            text = event.optString("text"),
                                                        ),
                                                    )
                                                }
                                            },
                                    ),
                                audioMetadata = audioTagMetadataFromJson(row),
                            ),
                        )
                    }
                }
            val rows =
                buildList {
                    for (index in 0 until levels.length()) {
                        val row = levels.optJSONObject(index) ?: continue
                        add(
                            LevelMetadataLevelRow(
                                levelNum = row.optInt("level_num"),
                                secret = row.optBoolean("secret"),
                                levelName = row.optString("level_name"),
                                levelFile = row.optString("level_file"),
                                segmentCount = row.optInt("segment_count"),
                                wallCount = row.optInt("wall_count"),
                                triggerCount = row.optInt("trigger_count"),
                                objectCount = row.optInt("object_count"),
                                textureCount = row.optInt("texture_count"),
                                playerStarts = row.optInt("player_starts"),
                                coopOnlyStarts = row.optInt("coop_only_starts"),
                                powerups = row.optInt("powerups"),
                                reactors = row.optInt("reactors"),
                                robots = row.optInt("robots"),
                                hostages = row.optInt("hostages"),
                                secrets = row.optInt("secrets"),
                                secretAreasComplete = row.optBoolean("secret_areas_complete", false),
                                matcens = row.optInt("matcens"),
                                energyCenters = row.optInt("energy_centers"),
                                mineVolume = row.optDouble("mine_volume"),
                                mineVolumeNormalized = row.optDouble("mine_volume_normalized"),
                                mineVolumeText = row.optString("mine_volume_text"),
                                travelDistance = row.optDouble("travel_distance"),
                                travelTimeSeconds = row.optInt("travel_time_seconds"),
                                travelTimeText = row.optString("travel_time_text"),
                                guidebotCount = row.optInt("guidebot_count"),
                                guidebotPlaced = row.optBoolean("guidebot_placed"),
                                guidebotAccessible = row.optBoolean("guidebot_accessible"),
                                guidebotPlacementNote = row.optString("guidebot_placement_note"),
                                guidebotNote = row.optString("guidebot_note"),
                                routeStatus = row.optString("route_status"),
                                routeProblem = row.optString("route_problem"),
                                routeNote = row.optString("route_note"),
                                routeRequiredKeyMask = row.optInt("route_required_key_mask"),
                                routeCompletingKeyMaskSet = row.optInt("route_completing_key_mask_set"),
                                routeCacheFile = row.optString("route_cache_file"),
                                routeReadiness = row.optString("route_readiness"),
                                failureKind = row.optString("failure_kind"),
                                visibilityEntries = row.optInt("visibility_entries"),
                                visibilityCheckpointSequence = row.optInt("visibility_checkpoint_sequence"),
                                routeSteps = row.optRouteSteps("route_steps"),
                                status = row.optString("status", "ok"),
                                problems = row.optStringList("problems"),
                                notes = row.optStringList("notes"),
                                dataWarnings = row.optStringList("data_warnings"),
                                replacements = row.optReplacements("replacements"),
                                replacementGroups = row.optReplacementGroups("replacement_groups"),
                            ),
                        )
                    }
                }
            return LevelMetadataResult(
                status = obj.optString("status", "failed"),
                source = obj.optString("source"),
                game = obj.optString("game"),
                missionName = obj.optString("mission_name"),
                missionFilename = obj.optString("mission_filename"),
                coopStarts = obj.optString("coop_starts"),
                musicTracks = musicTracks,
                levels = rows,
                problems = obj.optStringList("problems"),
                diagnostics = obj.optStringList("diagnostics"),
                failureKind = obj.optString("failure_kind"),
                missionIntent = obj.optMissionIntent("mission_intent"),
                nativeJson = text,
                provenance = obj.optJSONObject("provenance"),
                movies = obj.optJSONObject("movies")?.let(MissionMovieScan::fromJson),
            )
        }

        fun failed(
            source: String,
            game: String,
            problem: String,
            diagnostics: List<String> = emptyList(),
            status: String = "failed",
            failureKind: String = "analysis_failed",
        ): LevelMetadataResult =
            LevelMetadataResult(
                status = status,
                source = source,
                game = game,
                missionName = "",
                missionFilename = "",
                coopStarts = "",
                musicTracks = emptyList(),
                levels = emptyList(),
                problems = listOf(problem),
                diagnostics = diagnostics,
                failureKind = failureKind,
            )
    }
}

private fun JSONObject.optMissionIntent(name: String): MissionIntentSummary? {
    val value = optJSONObject(name) ?: return null
    val classification = value.optString("classification")
    if (classification.isBlank()) return null
    val declarations = value.optJSONObject("declarations") ?: JSONObject()
    return MissionIntentSummary(
        classification = classification,
        rule = value.optString("rule"),
        confidence = value.optString("confidence"),
        reason = value.optString("reason"),
        declarations =
            MissionIntentDeclarations(
                anarchyOnly = declarations.optBoolean("anarchy_only"),
                normal = declarations.optBoolean("normal"),
                coop = declarations.optBoolean("coop"),
                anarchy = declarations.optBoolean("anarchy"),
                roboAnarchy = declarations.optBoolean("robo_anarchy"),
                captureFlag = declarations.optBoolean("capture_flag"),
                hoard = declarations.optBoolean("hoard"),
            ),
        normalLevels = value.optInt("normal_levels"),
        campaignActorLevels = value.optInt("campaign_actor_levels"),
        arenaLikeLevels = value.optInt("arena_like_levels"),
        soloLikeLevels = value.optInt("solo_like_levels"),
        playerStartMin = value.optInt("player_start_min"),
        playerStartMax = value.optInt("player_start_max"),
        coopStartMin = value.optInt("coop_start_min"),
        coopStartMax = value.optInt("coop_start_max"),
        robots = value.optInt("robots"),
        hostages = value.optInt("hostages"),
        matcens = value.optInt("matcens"),
        guidebots = value.optInt("guidebots"),
        powerups = value.optInt("powerups"),
        reactors = value.optInt("reactors"),
    )
}

internal data class LevelMetadataMusicTrack(
    val slotIndex: Int,
    val slotKind: String,
    val filename: String,
    val format: String,
    val resolvedName: String,
    val durationMs: Int,
    val metadata: MidiMetadata,
    val audioMetadata: AudioTagMetadata? = null,
)

private fun audioTagMetadataFromJson(row: JSONObject): AudioTagMetadata? {
    val format = row.optString("format")
    if (format !in setOf("mp3", "ogg", "flac")) return null
    val propertiesJson = row.optJSONArray("properties") ?: JSONArray()
    val properties =
        buildList {
            for (propertyIndex in 0 until propertiesJson.length()) {
                val property = propertiesJson.optJSONObject(propertyIndex) ?: continue
                val valuesJson = property.optJSONArray("values") ?: JSONArray()
                add(
                    AudioTagProperty(
                        key = property.optString("key"),
                        values = (0 until valuesJson.length()).map { valuesJson.optString(it) },
                    ),
                )
            }
        }
    return AudioTagMetadata(
        parse_status = row.optString("parse_status", "invalid"),
        format = format,
        title = row.optString("title"),
        composer = row.optString("composer"),
        artist = row.optString("artist"),
        album_artist = row.optString("album_artist"),
        album = row.optString("album"),
        date = row.optString("date"),
        genre = row.optString("genre"),
        comment = row.optString("comment"),
        copyright = row.optString("copyright"),
        track_number = row.optString("track_number"),
        disc_number = row.optString("disc_number"),
        display_name = row.optString("display_name"),
        metadata_truncated = row.optBoolean("metadata_truncated"),
        properties = properties,
    )
}

internal object LevelMetadataTargets {
    private val directExtensions = setOf("hog", "msn", "mn2", "rdl", "rl2", "sdl", "sl2")

    fun canAnalyzeFile(name: String): Boolean = GameFileFormats.extensionOf(name) in directExtensions

    fun canAnalyzeZipConstituent(name: String): Boolean = canAnalyzeFile(name)

    fun canAnalyzeMissionZip(scan: MissionZip.ScanResult): Boolean =
        scan.constituents.any { canAnalyzeZipConstituent(it.name) }

    fun missionZipTargets(
        archivePath: String,
        setDir: File,
        scan: MissionZip.ScanResult,
    ): List<LevelMetadataTarget> {
        val sets = scan.effectiveMissionSets.ifEmpty { listOf(MissionZip.MissionSet(scan.mission, scan.constituents)) }
        return sets.mapNotNull { missionZipTarget(archivePath, setDir, scan, it) }
    }

    fun directFile(
        file: File,
        setDir: File,
        metadata: GameFileMetadata.Summary?,
    ): LevelMetadataTarget? {
        if (!file.isFile || !canAnalyzeFile(file.name)) return null
        val game = gameForFile(file.name, metadata?.contents?.map { it.name }.orEmpty()) ?: return null
        val ext = GameFileFormats.extensionOf(file.name)
        if (ext == "hog") {
            if (!isBaseHog(file.name)) {
                descriptorForHog(file, game)?.let { mission ->
                    return LevelMetadataTarget(
                        displayName = file.name,
                        game = game,
                        sourceType = "hog",
                        sourcePath = file.absolutePath,
                        dataDir = setDir.absolutePath,
                        extraDataDir = file.parentFile?.absolutePath ?: setDir.absolutePath,
                        missionName = file.name.substringBeforeLast('.'),
                        missionDisplayName = mission.displayName,
                        missionFilename = descriptorFileNameForHog(file, game),
                        missionType = mission.type,
                        missionModeFlags = mission.modeFlags,
                        hogFile = file.name,
                        normalLevelFiles = mission.levelNames,
                        secretLevelFiles = mission.secretLevelNames,
                    )
                }
            }
            hogLevelFiles(
                metadata?.contents.orEmpty(),
                baseGame = isBaseHog(file.name),
            ).takeIf { it.first.isNotEmpty() || it.second.isNotEmpty() }?.let {
                return LevelMetadataTarget(
                    displayName = file.name,
                    game = game,
                    sourceType = "hog",
                    sourcePath = file.absolutePath,
                    dataDir = setDir.absolutePath,
                    missionName = missionNameFor(file.name, game),
                    hogFile = file.name,
                    normalLevelFiles = it.first,
                    secretLevelFiles = it.second,
                )
            }
        }
        if (GameFileFormats.isMissionDescriptor(file.name)) {
            descriptorTargetForFile(file, setDir, game)?.let { return it }
        }
        return LevelMetadataTarget(
            displayName = file.name,
            game = game,
            sourceType = if (GameFileFormats.isLevelFile(file.name)) "level" else "mission",
            sourcePath = file.absolutePath,
            dataDir = setDir.absolutePath,
            missionName = missionNameFor(file.name, game),
            levelFile = if (GameFileFormats.isLevelFile(file.name)) file.name else null,
            levelNum = if (ext == "sdl" || ext == "sl2") -1 else 1,
        )
    }

    fun missionZip(
        archivePath: String,
        setDir: File,
        scan: MissionZip.ScanResult,
    ): LevelMetadataTarget? = missionZipTargets(archivePath, setDir, scan).firstOrNull()

    private fun missionZipTarget(
        archivePath: String,
        setDir: File,
        scan: MissionZip.ScanResult,
        missionSet: MissionZip.MissionSet,
    ): LevelMetadataTarget? {
        if (!canAnalyzeMissionZip(scan)) return null
        missionZipExtractedStoreForArchivePath(archivePath)
            ?.extractedTarget(archivePath, setDir, scan, missionSet)
            ?.let { return it }
        val supportArchives =
            scan.constituents.filter {
                GameFileFormats.isDxa(it.name) &&
                    missionResourceOwners(scan, it.path).let { owners -> owners.isEmpty() || missionSet in owners }
            }
        val entries = (missionSet.constituents + supportArchives).map { it.path }.distinct()
        val mission = missionSet.mission
        return LevelMetadataTarget(
            displayName = mission.displayName,
            game =
                mission.game.takeIf {
                    it == GameFileFormats.GAME_D1 || it == GameFileFormats.GAME_D2
                } ?: return null,
            sourceType = "mission_files",
            dataDir = setDir.absolutePath,
            archivePath = archivePath,
            archiveEntries = entries,
            assetArchives = supportArchives.map { it.name },
            missionName =
                mission.path
                    .substringAfterLast('/')
                    .substringBeforeLast('.'),
            missionDisplayName = mission.displayName,
            missionFilename = mission.path.substringAfterLast('/').substringAfterLast('\\'),
            missionPath = mission.path,
            missionType = mission.type,
            missionModeFlags = mission.modeFlags,
            hogFiles =
                missionSet.constituents
                    .filter { GameFileFormats.extensionOf(it.name) == "hog" }
                    .map { it.name },
            normalLevelFiles = mission.levelNames,
            secretLevelFiles = mission.secretLevelNames,
        )
    }

    fun genericZip(
        archivePath: String,
        setDir: File,
        displayName: String,
        gameHint: String,
    ): LevelMetadataTarget? {
        val archive = File(archivePath)
        if (!archive.isFile) return null
        val archiveEntries = mutableListOf<String>()
        val hogFiles = mutableListOf<String>()
        val normalLevels = mutableListOf<String>()
        val secretLevels = mutableListOf<String>()
        val gameHints = mutableListOf<String>()
        ArchiveFiles.open(archive).use { source ->
            val entries =
                source
                    .entries
                    .asSequence()
                    .filterNot { it.isDirectory }
                    .take(LEVEL_METADATA_MAX_ZIP_FILES + 1)
                    .toList()
            if (entries.size > LEVEL_METADATA_MAX_ZIP_FILES) return null
            entries.forEach { entry ->
                val name = entry.name
                when {
                    GameFileFormats.isLevelFile(name) -> {
                        archiveEntries += entry.path
                        gameHints += GameFileFormats.gameForLevel(name).orEmpty()
                        if (GameFileFormats.extensionOf(name) in setOf("sdl", "sl2")) {
                            secretLevels += name
                        } else {
                            normalLevels += name
                        }
                    }

                    GameFileFormats.extensionOf(name) == "hog" -> {
                        val summary =
                            runCatching {
                                GameFileMetadata.summarizeZipConstituent(archive, entry.path, name)
                            }.getOrNull()
                        val hogLevels = hogLevelFiles(summary?.contents.orEmpty())
                        if (hogLevels.first.isNotEmpty() || hogLevels.second.isNotEmpty()) {
                            archiveEntries += entry.path
                            hogFiles += name
                            normalLevels += hogLevels.first
                            secretLevels += hogLevels.second
                            gameForFile(name, summary?.contents?.map { it.name }.orEmpty())?.let { gameHints += it }
                        }
                    }
                }
            }
        }
        if (archiveEntries.isEmpty() || (normalLevels.isEmpty() && secretLevels.isEmpty())) return null
        val game =
            gameHint
                .takeIf { it == GameFileFormats.GAME_D1 || it == GameFileFormats.GAME_D2 }
                ?: gameHints
                    .filter { it == GameFileFormats.GAME_D1 || it == GameFileFormats.GAME_D2 }
                    .distinct()
                    .singleOrNull()
                ?: return null
        return LevelMetadataTarget(
            displayName = displayName,
            game = game,
            sourceType = "mission_files",
            dataDir = setDir.absolutePath,
            archivePath = archivePath,
            archiveEntries = archiveEntries,
            missionName = displayName.substringBeforeLast('.'),
            hogFiles = hogFiles,
            normalLevelFiles = normalLevels,
            secretLevelFiles = secretLevels,
        )
    }

    fun zipConstituent(
        archivePath: String,
        setDir: File,
        constituent: MissionZip.Constituent,
        metadata: GameFileMetadata.Summary? = null,
    ): LevelMetadataTarget? {
        if (!canAnalyzeZipConstituent(constituent.name)) return null
        extractedConstituentTarget(archivePath, setDir, constituent, metadata)?.let { return it }
        val game = gameForFile(constituent.name, metadata?.contents?.map { it.name }.orEmpty()) ?: return null
        val ext = GameFileFormats.extensionOf(constituent.name)
        if (GameFileFormats.isMissionDescriptor(constituent.name)) {
            descriptorTargetForZipConstituent(archivePath, setDir, constituent, game)?.let { return it }
        }
        if (ext == "hog") {
            if (!isBaseHog(constituent.name)) {
                descriptorTargetForZipHog(archivePath, setDir, constituent, game)?.let { return it }
            }
            hogLevelFiles(
                metadata?.contents.orEmpty(),
                baseGame = isBaseHog(constituent.name),
            ).takeIf { it.first.isNotEmpty() || it.second.isNotEmpty() }?.let {
                return LevelMetadataTarget(
                    displayName = constituent.name,
                    game = game,
                    sourceType = "hog",
                    dataDir = setDir.absolutePath,
                    archivePath = archivePath,
                    archiveEntries = listOf(constituent.path),
                    missionName = missionNameFor(constituent.name, game),
                    hogFile = constituent.name,
                    normalLevelFiles = it.first,
                    secretLevelFiles = it.second,
                )
            }
        }
        return LevelMetadataTarget(
            displayName = constituent.name,
            game = game,
            sourceType = if (GameFileFormats.isLevelFile(constituent.name)) "level" else "mission",
            dataDir = setDir.absolutePath,
            archivePath = archivePath,
            archiveEntries = listOf(constituent.path),
            missionName = missionNameFor(constituent.name, game),
            levelFile = if (GameFileFormats.isLevelFile(constituent.name)) constituent.name else null,
            levelNum = if (ext == "sdl" || ext == "sl2") -1 else 1,
        )
    }

    private fun extractedConstituentTarget(
        archivePath: String,
        setDir: File,
        constituent: MissionZip.Constituent,
        metadata: GameFileMetadata.Summary?,
    ): LevelMetadataTarget? {
        val store = missionZipExtractedStoreForArchivePath(archivePath) ?: return null
        val extracted = store.extractedEntryForArchiveEntry(archivePath, constituent.path) ?: return null
        val record = extracted.record

        fun withProvenance(target: LevelMetadataTarget): LevelMetadataTarget {
            val files =
                (target.hogFiles + listOfNotNull(target.missionFilename))
                    .map {
                        File(target.sourcePath.orEmpty(), it).absolutePath
                    }.toSet()
            val paths =
                record.files
                    .filter {
                        File(record.rootDir, it.relativePath).absolutePath in files
                    }.map { it.entryPath }
                    .toSet()
            return target.copy(provenanceDates = record.provenanceDates(paths))
        }
        val ext = GameFileFormats.extensionOf(constituent.name)
        val game = gameForFile(constituent.name, metadata?.contents?.map { it.name }.orEmpty()) ?: return null
        if (GameFileFormats.isMissionDescriptor(constituent.name)) {
            extractedDescriptorTarget(store, archivePath, setDir, constituent, extracted, game)?.let {
                return withProvenance(it)
            }
        }
        if (ext == "hog" && !isBaseHog(constituent.name)) {
            extractedHogTarget(store, archivePath, setDir, constituent, extracted, game)?.let {
                return withProvenance(it)
            }
            return directFile(extracted.file, setDir, metadata)
        }
        return null
    }

    private fun extractedDescriptorTarget(
        store: MissionZipExtractionStore,
        archivePath: String,
        setDir: File,
        constituent: MissionZip.Constituent,
        extracted: MissionZipExtractedEntry,
        game: String,
    ): LevelMetadataTarget? {
        val mission =
            runCatching {
                MissionZip.parseMissionDescriptor(constituent.path, extracted.file.readBytes())
            }.getOrNull() ?: return null
        val hog = store.findExtractedSameStemEntry(archivePath, constituent.path, "hog") ?: return null
        val sourceLayout =
            extracted.record.missionFileSourceLayout(extracted.relativePath, listOf(hog.relativePath))
        return LevelMetadataTarget(
            displayName = constituent.name,
            game = game,
            sourceType = "mission_files",
            sourcePath = sourceLayout.root.absolutePath,
            dataDir = setDir.absolutePath,
            missionName = constituent.name.substringBeforeLast('.'),
            missionDisplayName = mission.displayName,
            missionFilename = sourceLayout.relativeToRoot(extracted.relativePath),
            missionPath = constituent.path,
            missionType = mission.type,
            missionModeFlags = mission.modeFlags,
            hogFiles = listOf(sourceLayout.relativeToRoot(hog.relativePath)),
            normalLevelFiles = mission.levelNames,
            secretLevelFiles = mission.secretLevelNames,
        )
    }

    private fun extractedHogTarget(
        store: MissionZipExtractionStore,
        archivePath: String,
        setDir: File,
        constituent: MissionZip.Constituent,
        extracted: MissionZipExtractedEntry,
        game: String,
    ): LevelMetadataTarget? {
        val descriptorExt = if (game == GameFileFormats.GAME_D1) "msn" else "mn2"
        val descriptor = store.findExtractedSameStemEntry(archivePath, constituent.path, descriptorExt) ?: return null
        val mission =
            runCatching {
                MissionZip.parseMissionDescriptor(
                    descriptor.relativePath,
                    descriptor.file.readBytes(),
                )
            }.getOrNull() ?: return null
        val sourceLayout =
            extracted.record.missionFileSourceLayout(descriptor.relativePath, listOf(extracted.relativePath))
        return LevelMetadataTarget(
            displayName = constituent.name,
            game = game,
            sourceType = "mission_files",
            sourcePath = sourceLayout.root.absolutePath,
            dataDir = setDir.absolutePath,
            missionName = constituent.name.substringBeforeLast('.'),
            missionDisplayName = mission.displayName,
            missionFilename = sourceLayout.relativeToRoot(descriptor.relativePath),
            missionPath = descriptor.relativePath,
            missionType = mission.type,
            missionModeFlags = mission.modeFlags,
            hogFiles = listOf(sourceLayout.relativeToRoot(extracted.relativePath)),
            normalLevelFiles = mission.levelNames,
            secretLevelFiles = mission.secretLevelNames,
        )
    }

    private fun gameForFile(
        name: String,
        children: List<String>,
    ): String? {
        GameFileFormats.gameForDescriptor(name)?.let { return it }
        GameFileFormats.gameForLevel(name)?.let { return it }
        val lower = name.lowercase(Locale.US)
        if (lower == "descent.hog") return GameFileFormats.GAME_D1
        if (lower == "descent2.hog" || lower == "d2demo.hog") return GameFileFormats.GAME_D2
        val hints = children.mapNotNull { GameFileFormats.gameForLevel(it) }.distinct()
        return hints.singleOrNull()
    }

    private fun missionNameFor(
        name: String,
        game: String,
    ): String {
        val lower = name.lowercase(Locale.US)
        return when {
            game == GameFileFormats.GAME_D1 && lower == "descent.hog" -> ""
            game == GameFileFormats.GAME_D2 && lower == "descent2.hog" -> "d2"
            game == GameFileFormats.GAME_D2 && lower == "d2demo.hog" -> "d2demo"
            else -> name.substringAfterLast('/').substringBeforeLast('.')
        }
    }

    internal fun isBaseHog(name: String): Boolean =
        when (name.lowercase(Locale.US)) {
            "descent.hog", "descent2.hog", "d2demo.hog" -> true
            else -> false
        }

    private fun hogLevelFiles(
        entries: List<GameFileMetadata.EntrySummary>,
        baseGame: Boolean = false,
    ): Pair<List<String>, List<String>> {
        val normal = mutableListOf<String>()
        val secret = mutableListOf<String>()
        entries.forEach { entry ->
            when (GameFileFormats.extensionOf(entry.name)) {
                "rdl", "rl2" -> {
                    if (baseGame && isBaseSecretLevel(entry.name)) {
                        secret += entry.name
                    } else {
                        normal += entry.name
                    }
                }

                "sdl", "sl2" -> {
                    secret += entry.name
                }
            }
        }
        return normal to secret
    }

    private fun isBaseSecretLevel(name: String): Boolean {
        val stem = name.substringAfterLast('/').substringBeforeLast('.').lowercase(Locale.US)
        return stem.matches(Regex("levels[0-9]+")) || stem.endsWith("-s")
    }

    private fun descriptorTargetForFile(
        descriptor: File,
        setDir: File,
        game: String,
    ): LevelMetadataTarget? {
        val mission =
            runCatching {
                MissionZip.parseMissionDescriptor(descriptor.name, descriptor.readBytes())
            }.getOrNull() ?: return null
        val hogName = "${descriptor.name.substringBeforeLast('.')}.hog"
        val adjacentHog = File(descriptor.parentFile, hogName)
        val hog =
            adjacentHog.takeIf { it.isFile }
                ?: findFile(setDir, hogName)?.let { File(setDir, it) }
                ?: return null
        return LevelMetadataTarget(
            displayName = descriptor.name,
            game = game,
            sourceType = "hog",
            sourcePath = hog.absolutePath,
            dataDir = setDir.absolutePath,
            extraDataDir = descriptor.parentFile?.absolutePath ?: setDir.absolutePath,
            missionName = descriptor.name.substringBeforeLast('.'),
            missionDisplayName = mission.displayName,
            missionFilename = descriptor.name,
            missionType = mission.type,
            missionModeFlags = mission.modeFlags,
            hogFile = hog.name,
            normalLevelFiles = mission.levelNames,
            secretLevelFiles = mission.secretLevelNames,
        )
    }

    private fun descriptorTargetForZipConstituent(
        archivePath: String,
        setDir: File,
        constituent: MissionZip.Constituent,
        game: String,
    ): LevelMetadataTarget? {
        val archive = File(archivePath)
        if (!archive.isFile) return null
        ArchiveFiles.open(archive).use { source ->
            val descriptorEntry = source.findEntry(constituent.path) ?: return null
            val mission =
                runCatching {
                    source.openInputStream(descriptorEntry).use {
                        MissionZip.parseMissionDescriptor(constituent.path, it.readBytes())
                    }
                }.getOrNull() ?: return null
            val hogEntry = findSameStemArchiveEntry(source, constituent.path, "hog") ?: return null
            val hogName = hogEntry.name
            return LevelMetadataTarget(
                displayName = constituent.name,
                game = game,
                sourceType = "mission_files",
                dataDir = setDir.absolutePath,
                archivePath = archivePath,
                archiveEntries = listOf(constituent.path, hogEntry.path),
                missionName = constituent.name.substringBeforeLast('.'),
                missionDisplayName = mission.displayName,
                missionFilename = constituent.name,
                missionType = mission.type,
                missionModeFlags = mission.modeFlags,
                hogFiles = listOf(hogName),
                normalLevelFiles = mission.levelNames,
                secretLevelFiles = mission.secretLevelNames,
            )
        }
    }

    private fun descriptorTargetForZipHog(
        archivePath: String,
        setDir: File,
        constituent: MissionZip.Constituent,
        game: String,
    ): LevelMetadataTarget? {
        val archive = File(archivePath)
        if (!archive.isFile) return null
        val descriptorExt = if (game == GameFileFormats.GAME_D1) "msn" else "mn2"
        ArchiveFiles.open(archive).use { source ->
            val descriptorEntry = findSameStemArchiveEntry(source, constituent.path, descriptorExt) ?: return null
            val mission =
                runCatching {
                    source.openInputStream(descriptorEntry).use {
                        MissionZip.parseMissionDescriptor(descriptorEntry.path, it.readBytes())
                    }
                }.getOrNull() ?: return null
            return LevelMetadataTarget(
                displayName = constituent.name,
                game = game,
                sourceType = "mission_files",
                dataDir = setDir.absolutePath,
                archivePath = archivePath,
                archiveEntries = listOf(constituent.path, descriptorEntry.path),
                missionName = constituent.name.substringBeforeLast('.'),
                missionDisplayName = mission.displayName,
                missionFilename = descriptorEntry.name.substringAfterLast('/').substringAfterLast('\\'),
                missionType = mission.type,
                missionModeFlags = mission.modeFlags,
                hogFiles = listOf(constituent.name),
                normalLevelFiles = mission.levelNames,
                secretLevelFiles = mission.secretLevelNames,
            )
        }
    }

    private fun findSameStemArchiveEntry(
        archive: ReadableArchiveFile,
        path: String,
        extension: String,
    ): ArchiveFileEntry? {
        val normalized = path.replace('\\', '/').trim('/')
        val dir = normalized.substringBeforeLast('/', "")
        val stem = normalized.substringAfterLast('/').substringBeforeLast('.')
        val sibling = if (dir.isBlank()) "$stem.$extension" else "$dir/$stem.$extension"
        archive.findEntry(sibling)?.let { return it }
        val wanted = "$stem.$extension".lowercase(Locale.US)
        return archive.entries.firstOrNull {
            !it.isDirectory &&
                it.name.lowercase(Locale.US) == wanted
        }
    }

    private fun descriptorForHog(
        hogFile: File,
        game: String,
    ): GameFileFormats.MissionDescriptor? {
        val descriptorExt = if (game == GameFileFormats.GAME_D1) "msn" else "mn2"
        val descriptor = File(hogFile.parentFile, "${hogFile.name.substringBeforeLast('.')}.$descriptorExt")
        if (!descriptor.isFile) return null
        return runCatching {
            MissionZip.parseMissionDescriptor(descriptor.name, descriptor.readBytes())
        }.getOrNull()
    }

    private fun descriptorFileNameForHog(
        hogFile: File,
        game: String,
    ): String {
        val descriptorExt = if (game == GameFileFormats.GAME_D1) "msn" else "mn2"
        return "${hogFile.name.substringBeforeLast('.')}.$descriptorExt"
    }
}

internal object LevelMetadataAnalyzer {
    internal fun hasWorkerProcessForGameLaunch(context: Context): Boolean =
        workerProcessesForGameLaunch(context).isNotEmpty()

    internal fun terminateWorkerProcessesForGameLaunch(context: Context): Int =
        workerProcessesForGameLaunch(context).count { process ->
            runCatching {
                Log.w("DXX-LevelMetadata", "Terminating metadata process ${process.processName} for game launch")
                Process.killProcess(process.pid)
            }.isSuccess
        }

    private fun workerProcessesForGameLaunch(context: Context): List<ActivityManager.RunningAppProcessInfo> {
        val activityManager =
            context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager ?: return emptyList()
        val processNames =
            setOf(
                context.packageName + LEVEL_METADATA_D1_PROCESS_SUFFIX,
                context.packageName + LEVEL_METADATA_D2_PROCESS_SUFFIX,
            )
        return activityManager.runningAppProcesses?.filter { it.processName in processNames }.orEmpty()
    }

    suspend fun analyze(
        context: Context,
        target: LevelMetadataTarget,
        background: Boolean = false,
        priority: RouteMetadataPriority = if (background) RouteMetadataPriority.FILL else RouteMetadataPriority.ACTIVE,
        cpuDutyPercent: Int = priority.cpuDutyPercent,
        cpuDutyControlFile: File? = null,
        totalTimeoutMs: Long = Long.MAX_VALUE,
        moviesOnly: Boolean = false,
        onProgress: suspend (LevelMetadataAnalysisProgress) -> Unit = {},
    ): LevelMetadataResult =
        withContext(Dispatchers.IO) {
            // Movie-only requests return before native level decoding or route simulation.
            if (!moviesOnly) xlCompatibilityAnalysisFailure(target)?.let { return@withContext it }
            val stepCount = 5
            val expectedLevelCount =
                if (moviesOnly) 0 else (target.normalLevelFiles.size + target.secretLevelFiles.size).coerceAtLeast(0)
            var completedLevelCount = 0
            val levelProgressEstimator = LevelMetadataLevelProgressEstimator()

            suspend fun progress(
                label: String,
                completed: Int,
            ) {
                onProgress(
                    LevelMetadataAnalysisProgress(
                        overall =
                            MetadataLoadProgress(
                                "Overall analysis",
                                completedLevelCount,
                                expectedLevelCount,
                            ),
                        currentLevel = MetadataLoadProgress(label, completed, stepCount),
                    ),
                )
            }

            val appContext = context.applicationContext
            progress("Checking metadata cache", 0)
            val resultCacheRoot = File(appContext.filesDir, "level_metadata_results")
            val identityStartedAt = SystemClock.elapsedRealtime()
            val addons =
                try {
                    val set = target.dataDir?.let(::File)
                    val setsRoot = File(ImportLocationManager(appContext.filesDir).getActiveRoot(), "sets")
                    if (!moviesOnly && target.game == "d2" && target.contentGame == "d2" &&
                        target.sourceType != "active_level" &&
                        set?.parentFile?.canonicalFile == setsRoot.canonicalFile &&
                        File(set, ".content/mods").isDirectory
                    ) {
                        FileSetContentManager.withContentLock {
                            ModManager(appContext.filesDir, appContext, set).enabledXlMetadataAddons()
                        }
                    } else {
                        emptyList()
                    }
                } catch (e: Exception) {
                    return@withContext LevelMetadataResult.failed(
                        target.displayName,
                        target.game,
                        e.message ?: e.javaClass.simpleName,
                    )
                }
            val resultCacheIdentity = if (moviesOnly) null else LevelMetadataResultCache.identify(target, addons)
            val cachedResult =
                resultCacheIdentity?.let {
                    LevelMetadataResultCache.read(resultCacheRoot, it, target, expectedLevelCount)
                }
            RouteMetadataDiagnostics.log(
                "Level metadata result cache source=${target.displayName} " +
                    "hit=${cachedResult != null} identifiable=${resultCacheIdentity != null} " +
                    "files=${resultCacheIdentity?.sourceFiles ?: 0} " +
                    "bytes=${resultCacheIdentity?.sourceBytes ?: 0} " +
                    "elapsed_ms=${SystemClock.elapsedRealtime() - identityStartedAt}",
            )
            if (cachedResult != null) {
                completedLevelCount = expectedLevelCount
                progress("Analysis complete", stepCount)
                return@withContext cachedResult
            }
            val cacheRoot = File(appContext.cacheDir, "level_metadata")
            OwnedCacheDirectories.prune(cacheRoot, LEVEL_METADATA_CACHE_MAX_AGE_MS)
            val workDir = OwnedCacheDirectories.create(cacheRoot)
            val requestId = workDir.name
            val resultFile = File(workDir, "result.json")
            val checkpointFile = File(workDir, "checkpoint.json")
            val requestFile = File(workDir, "request.json")
            val workerFile = File(workDir, LEVEL_METADATA_WORKER_FILE)
            val queuedFile = File(workDir, LEVEL_METADATA_QUEUED_FILE)
            val cancellationFile = File(workDir, LEVEL_METADATA_CANCELLATION_FILE)
            val ownerFile = workerOwnerFile(cacheRoot, target.game)
            val startedAt = System.currentTimeMillis()
            val profilingStartedAt = SystemClock.elapsedRealtime()
            var workerStarted = false
            try {
                progress("Preparing analysis files", 0)
                val prepareStartedAt = SystemClock.elapsedRealtime()
                val request =
                    try {
                        buildRequestJson(
                            target,
                            requestId,
                            workDir,
                            resultFile,
                            checkpointFile,
                            background,
                            priority,
                            cpuDutyPercent,
                            cpuDutyControlFile,
                            totalTimeoutMs,
                        ).also { request ->
                            if (addons.isNotEmpty()) {
                                val directory = File(workDir, "selected_xl_resources")
                                ResourceModStore.stageMetadataAddons(addons, directory)
                                request.put("xl_resource_directory", directory.absolutePath)
                            }
                            if (moviesOnly) {
                                request.put("movies_only", true)
                                // Include enabled global media from the same file set as gameplay
                                val paths =
                                    target.dataDir?.let {
                                        FileSetContentManager(
                                            File(it),
                                        ).buildLaunchPaths(target.game)
                                    }
                                request.put("movie_search_paths", JSONArray(paths.orEmpty()))
                            }
                        }
                    } catch (e: CancellationException) {
                        throw e
                    } catch (e: Exception) {
                        return@withContext LevelMetadataResult.failed(
                            target.displayName,
                            target.game,
                            e.message ?: e.javaClass.simpleName,
                        )
                    }
                RouteMetadataDiagnostics.log(
                    "Level metadata prepared request=$requestId source=${target.displayName} " +
                        "source_type=${target.sourceType} archive=${target.archivePath != null} " +
                        "entries=${target.archiveEntries.size} levels=$expectedLevelCount " +
                        "elapsed_ms=${SystemClock.elapsedRealtime() - prepareStartedAt}",
                )

                progress("Writing analysis request", 1)
                val workerIntent =
                    Intent(appContext, serviceClassForGame(target.game))
                        .putExtra(LevelMetadataAnalysisService.EXTRA_REQUEST_PATH, requestFile.absolutePath)
                try {
                    OwnedCacheDirectories.writeUtf8Atomically(workDir, requestFile.name, request.toString(2) + "\n")
                    if (preemptLowerPriorityWorker(appContext, cacheRoot, target.game, priority)) {
                        progress("Switching from background analysis", 2)
                    }
                    progress("Starting analysis worker", 2)
                    RouteMetadataDiagnostics.log(
                        "Level metadata submit request=$requestId source=${target.displayName} " +
                            "priority=${priority.wireName} background=$background",
                    )
                    appContext.startService(workerIntent)
                    workerStarted = true
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    return@withContext LevelMetadataResult.failed(
                        target.displayName,
                        target.game,
                        e.message ?: e.javaClass.simpleName,
                    )
                }
                val workerStartedAt = SystemClock.elapsedRealtime()
                val progressDeadline = LevelMetadataProgressDeadline(workerStartedAt)
                val workerResultGrace = LevelMetadataWorkerResultGrace()
                if (expectedLevelCount > 0) {
                    onProgress(
                        LevelMetadataAnalysisProgress(
                            overall = MetadataLoadProgress("Overall analysis", 0, expectedLevelCount),
                            currentLevel = MetadataLoadProgress("Starting first level", 0, 0),
                        ),
                    )
                } else {
                    progress("Scanning levels", 3)
                }
                var lastCheckpoint = ""
                var busyRetries = 0

                while (true) {
                    if (resultFile.isFile) {
                        progress("Reading analysis result", 4)
                        val parseStartedAt = SystemClock.elapsedRealtime()
                        val resultText = runCatching { resultFile.readText(Charsets.UTF_8) }.getOrDefault("")
                        val parsed = parseResultText(target, resultText)
                        if (parsed.failureKind == "busy" && resultFile.delete()) {
                            busyRetries++
                            RouteMetadataDiagnostics.log(
                                "Level metadata resubmit busy request=$requestId source=${target.displayName} " +
                                    "retry=$busyRetries",
                            )
                            delay(LEVEL_METADATA_POLL_MS)
                            appContext.startService(workerIntent)
                            continue
                        }
                        completedLevelCount = expectedLevelCount
                        val cachePublished =
                            resultCacheIdentity?.let { identity ->
                                runCatching {
                                    LevelMetadataResultCache.publish(
                                        resultCacheRoot,
                                        identity,
                                        target,
                                        expectedLevelCount,
                                        resultText,
                                        parsed,
                                    )
                                }.getOrDefault(false)
                            } ?: false
                        RouteMetadataDiagnostics.log(
                            "Level metadata complete request=$requestId source=${target.displayName} " +
                                "worker_ms=${SystemClock.elapsedRealtime() - workerStartedAt} " +
                                "parse_ms=${SystemClock.elapsedRealtime() - parseStartedAt} " +
                                "total_ms=${SystemClock.elapsedRealtime() - profilingStartedAt} " +
                                "status=${parsed.status} levels=${parsed.levels.size} " +
                                "result_cache_published=$cachePublished",
                        )
                        progress("Analysis complete", 5)
                        return@withContext parsed
                    }
                    if (checkpointFile.isFile) {
                        runCatching { checkpointFile.readText(Charsets.UTF_8) }
                            .getOrNull()
                            ?.takeIf { it != lastCheckpoint }
                            ?.let { checkpoint ->
                                lastCheckpoint = checkpoint
                                parseLevelMetadataCheckpointUpdate(checkpoint)?.let { update ->
                                    progressDeadline.observe(update, SystemClock.elapsedRealtime())
                                    completedLevelCount =
                                        maxOf(completedLevelCount, update.analysisProgress.overall.completed)
                                    onProgress(
                                        update.analysisProgress.copy(
                                            estimatedLevel = levelProgressEstimator.observe(update),
                                        ),
                                    )
                                }
                            }
                    }
                    if (resultFile.isFile) continue
                    val now = SystemClock.elapsedRealtime()
                    val workerRunning =
                        isOwnedWorkerProcessRunning(
                            appContext,
                            target.game,
                            requestId,
                            workerFile,
                            queuedFile,
                            ownerFile,
                        )
                    if (workerResultGrace.shouldStop(
                            workerRunning = workerRunning,
                            resultExists = resultFile.isFile,
                            startTimeoutElapsed = now - workerStartedAt > LEVEL_METADATA_WORKER_START_TIMEOUT_MS,
                            nowMs = now,
                        )
                    ) {
                        break
                    }
                    if (progressDeadline.isExpired(now)) break
                    delay(LEVEL_METADATA_POLL_MS)
                }

                cancelOwnedWorker(
                    appContext,
                    target.game,
                    requestId,
                    workerFile,
                    queuedFile,
                    ownerFile,
                    cancellationFile,
                )
                progress("Collecting diagnostics", 4)
                val diagnostics = collectDiagnostics(appContext, startedAt, checkpointFile)
                val status = if (diagnostics.any { it.contains("crash", ignoreCase = true) }) "crashed" else "timeout"
                RouteMetadataDiagnostics.log(
                    "Level metadata failed request=$requestId source=${target.displayName} " +
                        "total_ms=${SystemClock.elapsedRealtime() - profilingStartedAt} status=$status",
                )
                LevelMetadataResult.failed(
                    target.displayName,
                    target.game,
                    if (status == "crashed") "Analysis worker crashed" else "Analysis timed out",
                    diagnostics,
                    status,
                    status,
                )
            } finally {
                withContext(NonCancellable) {
                    if (workerStarted) {
                        cancelOwnedWorker(
                            appContext,
                            target.game,
                            requestId,
                            workerFile,
                            queuedFile,
                            ownerFile,
                            cancellationFile,
                        )
                    }
                    RouteMetadataDiagnostics.log(
                        "Level metadata dispose request=$requestId source=${target.displayName} " +
                            "result_deleted=${resultFile.isFile} " +
                            "elapsed_ms=${SystemClock.elapsedRealtime() - profilingStartedAt}",
                    )
                    OwnedCacheDirectories.delete(cacheRoot, workDir)
                }
            }
        }

    internal fun parseLevelMetadataCheckpointProgress(text: String): MetadataLoadProgress? =
        parseLevelMetadataCheckpointUpdate(text)?.progress

    internal fun parseLevelMetadataCheckpointUpdate(text: String): LevelMetadataCheckpointUpdate? =
        runCatching {
            val checkpoint = JSONObject(text)
            val stage = checkpoint.optString("stage")
            if (stage != "level" && stage != "level_done" && stage != "level_progress") {
                return@runCatching null
            }
            val total = checkpoint.optInt("total", 0)
            if (total <= 0) return@runCatching null
            val completed = checkpoint.optInt("completed", 0).coerceIn(0, total)
            val detail = checkpoint.optString("detail").substringAfterLast('/').substringAfterLast('\\')
            val phase = checkpoint.optString("phase")
            val taskId = checkpoint.optInt("task_id", 0)
            val label =
                if (stage == "level_progress") {
                    levelMetadataTaskLabel(phase, detail)
                } else if (stage == "level" && detail.isNotBlank()) {
                    "Scanning $detail"
                } else {
                    "Scanning levels"
                }
            val activityId =
                if (stage == "level_progress") {
                    "$detail:$taskId"
                } else {
                    "levels:$detail"
                }
            val taskProgress = MetadataLoadProgress(label, completed, total)
            val overallProgress =
                if (stage == "level_progress") {
                    val levelTotal = checkpoint.optInt("level_total", 0)
                    MetadataLoadProgress(
                        label = "Overall analysis",
                        completed = checkpoint.optInt("level_completed", 0).coerceIn(0, levelTotal.coerceAtLeast(0)),
                        total = levelTotal,
                    )
                } else {
                    MetadataLoadProgress("Overall analysis", completed, total)
                }
            val currentLevelProgress =
                when (stage) {
                    "level_progress" -> {
                        taskProgress
                    }

                    "level" -> {
                        MetadataLoadProgress(
                            if (detail.isBlank()) "Starting level" else "Starting $detail",
                            0,
                            0,
                        )
                    }

                    else -> {
                        MetadataLoadProgress(
                            if (detail.isBlank()) "Level complete" else "Completed $detail",
                            1,
                            1,
                        )
                    }
                }
            LevelMetadataCheckpointUpdate(
                progress = taskProgress,
                activityId = activityId,
                stage = stage,
                phase = phase,
                taskId = taskId,
                levelIdentity = detail,
                analysisProgress =
                    LevelMetadataAnalysisProgress(
                        overall = overallProgress,
                        currentLevel = currentLevelProgress,
                    ),
            )
        }.getOrNull()

    private fun levelMetadataTaskLabel(
        phase: String,
        detail: String,
    ): String {
        val action =
            when (phase) {
                "secret_areas" -> "Scanning secret areas"
                "level_topology" -> "Indexing level geometry"
                "level_summary" -> "Summarizing level"
                "route_planning" -> "Planning completion route"
                "route_visibility" -> "Checking switch firing paths"
                "route_target_visibility" -> "Checking objective visibility"
                else -> "Analyzing level"
            }
        return if (detail.isBlank()) action else "$action in $detail"
    }

    private fun serviceClassForGame(game: String): Class<out LevelMetadataAnalysisService> =
        if (game == GameFileFormats.GAME_D1) {
            LevelMetadataD1AnalysisService::class.java
        } else {
            LevelMetadataD2AnalysisService::class.java
        }

    private fun parseResultText(
        target: LevelMetadataTarget,
        text: String,
    ): LevelMetadataResult =
        try {
            LevelMetadataResult.fromJson(text)
        } catch (e: Exception) {
            LevelMetadataResult.failed(target.displayName, target.game, "Bad analysis result: ${e.message}")
        }

    private fun buildRequestJson(
        target: LevelMetadataTarget,
        requestId: String,
        workDir: File,
        resultFile: File,
        checkpointFile: File,
        background: Boolean,
        priority: RouteMetadataPriority,
        cpuDutyPercent: Int,
        cpuDutyControlFile: File?,
        totalTimeoutMs: Long,
    ): JSONObject =
        buildPreparedRequestJson(target, requestId, workDir, "dxx-level-metadata-request-v1")
            .put("result_path", resultFile.absolutePath)
            .put("checkpoint_path", checkpointFile.absolutePath)
            .put("cancellation_path", File(workDir, LEVEL_METADATA_CANCELLATION_FILE).absolutePath)
            .put("background", background)
            .put("priority", priority.wireName)
            .put("cpu_duty_percent", cpuDutyPercent.coerceIn(1, 100))
            .put("cpu_duty_control_path", cpuDutyControlFile?.absolutePath.orEmpty())
            .put("fvi_limit", priority.fviLimit)
            .put("defer_guidebot_accessibility", target.sourceType == "active_level")
            .put("total_timeout_ms", totalTimeoutMs)

    internal fun buildPreviewRequestJson(
        target: LevelMetadataTarget,
        row: LevelMetadataLevelRow,
        requestId: String,
        workDir: File,
        previewWriteDir: File,
    ): JSONObject =
        buildPreparedRequestJson(target, requestId, workDir, "dxx-level-preview-request-v1")
            .put("level_file", row.levelFile)
            .put("level_num", row.levelNum)
            .put("secret_level", row.secret)
            .put("preview_write_dir", previewWriteDir.absolutePath)

    internal fun buildRobotPreviewRequestJson(
        target: LevelMetadataTarget,
        row: LevelMetadataLevelRow,
        requestId: String,
        workDir: File,
        previewWriteDir: File,
        robotNumber: Int,
        robotLabel: String,
        robotNumbers: List<Int>,
    ): JSONObject =
        buildPreparedRequestJson(target, requestId, workDir, "dxx-robot-preview-request-v1")
            .put("level_file", row.levelFile)
            .put("level_num", row.levelNum)
            .put("secret_level", row.secret)
            .put("robot_number", robotNumber)
            .put("robot_label", robotLabel)
            .put("robot_numbers", JSONArray(robotNumbers))
            .put("preview_write_dir", previewWriteDir.absolutePath)

    internal fun buildBaseRobotPreviewRequestJson(
        game: String,
        dataDir: File,
        requestId: String,
        previewWriteDir: File,
        robotNumber: Int,
        robotLabel: String,
    ): JSONObject =
        JSONObject()
            .put("schema", "dxx-robot-preview-request-v1")
            .put("request_id", requestId)
            .put("game", game)
            .put("source_name", if (game == GameFileFormats.GAME_D1) "Descent" else "Descent 2")
            .put("source_type", "base_game")
            .put("data_dir", dataDir.canonicalPath)
            .put("base_game", true)
            .put("level_num", 0)
            .put("robot_number", robotNumber)
            .put("robot_label", robotLabel)
            .put("preview_write_dir", previewWriteDir.absolutePath)

    private fun buildPreparedRequestJson(
        target: LevelMetadataTarget,
        requestId: String,
        workDir: File,
        schema: String,
    ): JSONObject {
        val stageDir = File(workDir, "staged")
        val prepared = prepareTarget(target, stageDir)
        return JSONObject()
            .put("schema", schema)
            .put("request_id", requestId)
            .put("game", target.game)
            .put("content_game", target.contentGame)
            .put("source_name", target.displayName)
            .put("source_path", target.sourcePath.orEmpty())
            .put("archive_path", target.archivePath.orEmpty())
            .put("source_type", prepared.sourceType)
            .put("mission_asset_context", target.missionAssetContext)
            .put("data_dir", prepared.dataDir)
            .put("extra_data_dir", prepared.extraDataDir)
            .put("mission_name", prepared.missionName)
            .put("mission_display_name", prepared.missionDisplayName)
            .put("mission_filename", prepared.missionFilename)
            .put("mission_type", target.missionType.orEmpty())
            .put("mission_mode_flags", JSONArray(target.missionModeFlags.sorted()))
            .put("level_file", prepared.levelFile)
            .put("level_num", prepared.levelNum)
            .put("hog_path", prepared.hogPath)
            .put("hog_paths", JSONArray(prepared.hogPaths))
            // Shared native request field: mounted before reading mission HAM/robot/weapon data
            .put("asset_archive_paths", JSONArray(prepared.assetArchivePaths))
            .put("normal_level_files", JSONArray(prepared.normalLevelFiles))
            .put("secret_level_files", JSONArray(prepared.secretLevelFiles))
            .put("provenance_file_dates", provenanceDatesJson(prepared.provenanceDates))
            .apply {
                target.playerProfile?.let { profile ->
                    put(
                        "player_route_profile",
                        JSONObject().put("difficulty", profile.difficulty).put("laser_level", profile.laserLevel),
                    )
                }
            }
    }

    private data class PreparedTarget(
        val sourceType: String,
        val dataDir: String,
        val extraDataDir: String,
        val missionName: String,
        val missionDisplayName: String,
        val missionFilename: String,
        val levelFile: String,
        val levelNum: Int,
        val hogPath: String,
        val hogPaths: List<String>,
        val normalLevelFiles: List<String>,
        val secretLevelFiles: List<String>,
        val assetArchivePaths: List<String> = emptyList(),
        val provenanceDates: List<ArchiveProvenanceDate> = emptyList(),
    )

    private fun prepareTarget(
        target: LevelMetadataTarget,
        stageDir: File,
    ): PreparedTarget {
        val archivePath = target.archivePath
        if (archivePath != null) {
            val dates = stageArchiveEntries(File(archivePath), target.archiveEntries, stageDir)
            val stagedHog =
                target.hogFile
                    ?.takeIf { target.sourceType == "hog" }
                    ?.let { File(stageDir, it).absolutePath }
                    .orEmpty()
            val stagedHogs =
                (target.hogFiles + listOfNotNull(target.hogFile).filter { target.sourceType == "hog" })
                    .distinctBy { it.lowercase(Locale.US) }
                    .map { File(stageDir, it).absolutePath }
            return PreparedTarget(
                sourceType = target.sourceType,
                dataDir = target.dataDir.orEmpty(),
                extraDataDir = stageDir.absolutePath,
                missionName = target.missionName.orEmpty(),
                missionDisplayName = target.missionDisplayName.orEmpty(),
                missionFilename = target.missionFilename.orEmpty(),
                levelFile = target.levelFile.orEmpty(),
                levelNum = target.levelNum,
                hogPath = stagedHog,
                provenanceDates = dates,
                hogPaths = stagedHogs,
                assetArchivePaths = target.assetArchives.map { File(stageDir, it).absolutePath },
                normalLevelFiles = target.normalLevelFiles,
                secretLevelFiles = target.secretLevelFiles,
            )
        }
        val source = target.sourcePath?.let(::File)
        if (source?.isDirectory == true && target.sourceType == "mission_files") {
            val hogPaths =
                target.hogFiles
                    .map { File(source, it.replace('/', File.separatorChar)).absolutePath }
                    .filter { File(it).isFile }
            return PreparedTarget(
                sourceType = target.sourceType,
                dataDir = target.dataDir.orEmpty(),
                extraDataDir = source.absolutePath,
                provenanceDates = target.provenanceDates,
                missionName = target.missionName.orEmpty(),
                missionDisplayName = target.missionDisplayName.orEmpty(),
                missionFilename = target.missionFilename.orEmpty(),
                levelFile = target.levelFile.orEmpty(),
                levelNum = target.levelNum,
                hogPath = "",
                hogPaths = hogPaths,
                assetArchivePaths = target.assetArchives.map { File(source, it).absolutePath },
                normalLevelFiles = target.normalLevelFiles,
                secretLevelFiles = target.secretLevelFiles,
            )
        }
        return PreparedTarget(
            sourceType = target.sourceType,
            dataDir = target.dataDir ?: source?.parentFile?.absolutePath.orEmpty(),
            extraDataDir = target.extraDataDir.orEmpty(),
            missionName = target.missionName.orEmpty(),
            missionDisplayName = target.missionDisplayName.orEmpty(),
            missionFilename = target.missionFilename.orEmpty(),
            levelFile = target.levelFile ?: source?.name.orEmpty(),
            levelNum = target.levelNum,
            hogPath = if (target.sourceType == "hog") source?.absolutePath.orEmpty() else "",
            hogPaths = if (target.sourceType == "hog") listOfNotNull(source?.absolutePath) else emptyList(),
            normalLevelFiles = target.normalLevelFiles,
            secretLevelFiles = target.secretLevelFiles,
        )
    }

    internal fun stageArchiveEntries(
        archive: File,
        entryPaths: List<String>,
        stageDir: File,
    ): List<ArchiveProvenanceDate> {
        val dates = mutableListOf<ArchiveProvenanceDate>()
        if (!archive.isFile) throw IllegalArgumentException("Mission archive is missing")
        if (entryPaths.size > LEVEL_METADATA_MAX_ZIP_FILES) throw IllegalArgumentException("Too many archive entries")
        stageDir.mkdirs()
        var total = 0L
        val buffer = ByteArray(8192)
        val usedNames = mutableSetOf<String>()
        ArchiveFiles.open(archive).use { source ->
            val documentPaths =
                entryPaths.filter(GameFileFormats::isMissionDescriptor).mapNotNull {
                    source
                        .findEntry(it.substringBeforeLast('.') + ".txt")
                        ?.takeIf { entry ->
                            !entry.isDirectory && entry.sizeBytes <= 65_536
                        }?.path
                }
            val selectedPaths = (entryPaths + documentPaths).distinct()
            require(selectedPaths.size <= LEVEL_METADATA_MAX_ZIP_FILES) { "Too many archive entries" }
            ImportStorageGuard.requireFreeSpace(
                stageDir,
                levelMetadataArchiveStageBytes(source, selectedPaths),
                "stage level metadata files",
            )
            selectedPaths.forEach { path ->
                val entry = source.findEntry(path) ?: throw IllegalArgumentException("Archive entry is missing: $path")
                if (entry.isDirectory) return@forEach
                val leaf = path.substringAfterLast('/').substringAfterLast('\\')
                if (leaf.isBlank() || leaf == "." || leaf == ".." || !usedNames.add(leaf.lowercase(Locale.US))) {
                    throw IllegalArgumentException("Unsafe or duplicate archive entry: $path")
                }
                val declaredSize = entry.sizeBytes.coerceAtLeast(0)
                if (declaredSize >
                    LEVEL_METADATA_MAX_ZIP_ENTRY_BYTES
                ) {
                    throw IllegalArgumentException("Archive entry is too large: $leaf")
                }
                if (declaredSize > 0 && total + declaredSize >
                    LEVEL_METADATA_MAX_ZIP_TOTAL_BYTES
                ) {
                    throw IllegalArgumentException("Mission archive is too large")
                }
                val out = File(stageDir, leaf)
                entry.modifiedDate?.let {
                    dates +=
                        ArchiveProvenanceDate(
                            entry.path,
                            it,
                            "${source.format}_entry_mtime",
                        )
                }
                var copied = 0L
                source.openInputStream(entry).use { input ->
                    out.outputStream().use { output ->
                        while (true) {
                            val read = input.read(buffer)
                            if (read <= 0) break
                            copied += read.toLong()
                            if (copied > LEVEL_METADATA_MAX_ZIP_ENTRY_BYTES) {
                                throw IllegalArgumentException("Archive entry is too large: $leaf")
                            }
                            if (total + copied > LEVEL_METADATA_MAX_ZIP_TOTAL_BYTES) {
                                throw IllegalArgumentException("Mission archive is too large")
                            }
                            output.write(buffer, 0, read)
                        }
                    }
                }
                if (GameFileFormats.isMissionDescriptor(leaf)) {
                    copyStageAlias(out, File(File(stageDir, "missions"), leaf))
                }
                if (GameFileFormats.isMissionDescriptor(leaf) || GameFileFormats.isLevelFile(leaf)) {
                    val lowerLeaf = leaf.lowercase(Locale.US)
                    copyStageAlias(out, File(stageDir, lowerLeaf))
                    copyStageAlias(out, File(File(stageDir, "missions"), lowerLeaf))
                }
                total += copied
            }
        }
        return dates
    }

    private fun copyStageAlias(
        source: File,
        target: File,
    ) {
        if (source.absolutePath == target.absolutePath ||
            runCatching { source.canonicalFile == target.canonicalFile }.getOrDefault(false)
        ) {
            return
        }
        target.parentFile?.mkdirs()
        ImportStorageGuard.requireFreeSpace(target.parentFile ?: target, source.length(), "stage ${target.name}")
        source.copyTo(target, overwrite = true)
    }

    private fun levelMetadataArchiveStageBytes(
        archive: ReadableArchiveFile,
        entryPaths: List<String>,
    ): Long =
        ImportStorageGuard.archiveEntryBytes(
            entryPaths.mapNotNull { path ->
                archive.findEntry(path)?.takeUnless { it.isDirectory }?.sizeBytes
            },
        )

    private fun collectDiagnostics(
        context: Context,
        startedAt: Long,
        checkpointFile: File,
    ): List<String> =
        buildList {
            if (checkpointFile.isFile) {
                runCatching {
                    val checkpoint = JSONObject(checkpointFile.readText(Charsets.UTF_8))
                    add("Last stage: ${checkpoint.optString("stage")} ${checkpoint.optString("detail")}".trim())
                }
            }
            CrashLog
                .listCrashFiles(context)
                .filter { it.lastModified() >= startedAt - 1_000L }
                .take(3)
                .forEach { add("Crash report saved: ${it.name}") }
        }

    private fun requestWorkerCancellation(cancellationFile: File) {
        runCatching {
            if (cancellationFile.parentFile?.isDirectory == true) cancellationFile.createNewFile()
        }
    }

    private suspend fun preemptLowerPriorityWorker(
        context: Context,
        cacheRoot: File,
        game: String,
        incomingPriority: RouteMetadataPriority,
    ): Boolean {
        val ownerFile = workerOwnerFile(cacheRoot, game)
        val identity = LevelMetadataWorkerOwnerStore.read(ownerFile) ?: return false
        val runningPriority = levelMetadataBackgroundRequestPriority(cacheRoot, identity) ?: return false
        if (!RouteMetadataPreemption.shouldPreempt(runningPriority, incomingPriority)) return false
        val workDir = File(cacheRoot, identity.requestId)
        RouteMetadataDiagnostics.log(
            "Level metadata preempt request=${identity.requestId} priority=${runningPriority.wireName} " +
                "incoming=${incomingPriority.wireName}",
        )
        cancelOwnedWorker(
            context,
            game,
            identity.requestId,
            File(workDir, LEVEL_METADATA_WORKER_FILE),
            File(workDir, LEVEL_METADATA_QUEUED_FILE),
            ownerFile,
            File(workDir, LEVEL_METADATA_CANCELLATION_FILE),
        )
        return true
    }

    private suspend fun cancelOwnedWorker(
        context: Context,
        game: String,
        requestId: String,
        workerFile: File,
        queuedFile: File,
        ownerFile: File,
        cancellationFile: File,
    ) {
        requestWorkerCancellation(cancellationFile)
        val identityWasPublished = workerFile.isFile
        if (!identityWasPublished) return
        val graceDeadline = SystemClock.elapsedRealtime() + LEVEL_METADATA_CANCELLATION_GRACE_MS
        while (SystemClock.elapsedRealtime() < graceDeadline) {
            if (!isOwnedWorkerProcessRunning(context, game, requestId, workerFile, queuedFile, ownerFile)) return
            delay(LEVEL_METADATA_POLL_MS)
        }
        repeat(10) {
            killOwnedWorkerProcess(context, game, requestId, workerFile, ownerFile)
            delay(LEVEL_METADATA_POLL_MS)
            if (!isOwnedWorkerProcessRunning(context, game, requestId, workerFile, queuedFile, ownerFile)) return
        }
    }

    private fun isOwnedWorkerProcessRunning(
        context: Context,
        game: String,
        requestId: String,
        workerFile: File,
        queuedFile: File,
        ownerFile: File,
    ): Boolean {
        readWorkerIdentity(workerFile)?.let { identity ->
            if (LevelMetadataWorkerOwnerStore.read(ownerFile) != identity) return false
            return identityMatchesProcess(context, game, requestId, identity)
        }
        val queuedIdentity = readWorkerIdentity(queuedFile) ?: return false
        return identityMatchesProcess(context, game, requestId, queuedIdentity)
    }

    private fun identityMatchesProcess(
        context: Context,
        game: String,
        requestId: String,
        identity: LevelMetadataWorkerIdentity,
    ): Boolean {
        val process = levelMetadataWorkerProcess(context, game, identity.pid) ?: return false
        val runningStartTicks = processStartTicks(process.pid)
        return identity.requestId == requestId &&
            identity.pid == process.pid &&
            (runningStartTicks == null || runningStartTicks == identity.processStartTicks)
    }

    private fun killOwnedWorkerProcess(
        context: Context,
        game: String,
        requestId: String,
        workerFile: File,
        ownerFile: File,
    ) {
        val identity = readWorkerIdentity(workerFile) ?: return
        if (LevelMetadataWorkerOwnerStore.read(ownerFile) != identity) return
        val process = levelMetadataWorkerProcess(context, game, identity.pid) ?: return
        val runningStartTicks = processStartTicks(process.pid)
        if (identity.requestId == requestId &&
            identity.pid == process.pid &&
            (runningStartTicks == null || runningStartTicks == identity.processStartTicks)
        ) {
            Process.killProcess(process.pid)
        }
    }

    private fun readWorkerIdentity(workerFile: File): LevelMetadataWorkerIdentity? =
        runCatching { LevelMetadataWorkerIdentity.fromJson(workerFile.readText(Charsets.UTF_8)) }.getOrNull()

    private fun levelMetadataWorkerProcess(
        context: Context,
        game: String,
        pid: Int,
    ): ActivityManager.RunningAppProcessInfo? {
        val activityManager = context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager ?: return null
        val processName =
            context.packageName +
                if (game == GameFileFormats.GAME_D1) {
                    LEVEL_METADATA_D1_PROCESS_SUFFIX
                } else {
                    LEVEL_METADATA_D2_PROCESS_SUFFIX
                }
        return activityManager.runningAppProcesses?.firstOrNull { it.pid == pid && it.processName == processName }
    }
}

internal object LevelMetadataNativeBridge {
    private var loadedLibrary: String? = null

    fun analyze(
        context: Context,
        requestJson: String,
        game: String,
    ): String? {
        val library =
            when (game) {
                GameFileFormats.GAME_D1 -> "dxx-redux-d1"
                else -> "dxx-redux-d2"
            }
        if (loadedLibrary != library) {
            System.loadLibrary(library)
            loadedLibrary = library
            CrashLog.installNativeHandler(context)
        }
        return nativeAnalyzeLevelMetadata(context, requestJson)
    }

    private external fun nativeAnalyzeLevelMetadata(
        context: Context,
        requestJson: String,
    ): String?
}

internal object LevelMetadataAnalysisSingleFlight {
    private val running = AtomicBoolean(false)

    fun tryEnter(): Boolean = running.compareAndSet(false, true)

    fun exit() {
        running.set(false)
    }

    fun resetForTest() {
        running.set(false)
    }
}

internal class LevelMetadataServiceLifetime {
    private var latestStartId = 0
    private var pendingCommands = 0

    @Synchronized
    fun started(startId: Int) {
        require(startId > 0)
        latestStartId = maxOf(latestStartId, startId)
        pendingCommands++
    }

    @Synchronized
    fun completed(): Int? {
        check(pendingCommands > 0)
        pendingCommands--
        return if (pendingCommands == 0) latestStartId else null
    }
}

internal class LevelMetadataServiceCommandQueue(
    private val onDrained: (Int) -> Unit,
    private val executor: ExecutorService =
        Executors.newSingleThreadExecutor { command ->
            Thread(command, "level-metadata-command")
        },
) {
    private val lifetime = LevelMetadataServiceLifetime()

    fun submit(
        startId: Int,
        command: () -> Unit,
    ) {
        lifetime.started(startId)
        try {
            executor.execute {
                try {
                    runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_BACKGROUND) }
                    command()
                } finally {
                    completeCommand()
                }
            }
        } catch (e: RuntimeException) {
            completeCommand()
            throw e
        }
    }

    fun shutdown() {
        executor.shutdown()
    }

    private fun completeCommand() {
        lifetime.completed()?.let(onDrained)
    }
}

open class LevelMetadataAnalysisService : Service() {
    private lateinit var commandQueue: LevelMetadataServiceCommandQueue
    private var restartRequired = false

    override fun onCreate() {
        super.onCreate()
        commandQueue =
            LevelMetadataServiceCommandQueue(
                onDrained = { startId ->
                    if (stopSelfResult(startId) && restartRequired) {
                        Log.w(TAG, "Retiring metadata worker after native runtime failure")
                        Process.killProcess(Process.myPid())
                    }
                },
            )
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(
        intent: Intent?,
        flags: Int,
        startId: Int,
    ): Int {
        val requestPath = intent?.getStringExtra(EXTRA_REQUEST_PATH)
        if (requestPath == null) {
            commandQueue.submit(startId) {}
            return START_NOT_STICKY
        }
        val requestFile = File(requestPath)
        val queuedFile = File(requestFile.parentFile, LEVEL_METADATA_QUEUED_FILE)
        runCatching { publishQueuedIdentity(requestFile, queuedFile) }
            .onFailure { Log.e(TAG, "Level metadata queue publication failed", it) }
        RouteMetadataDiagnostics.log("Level metadata service queued request=${requestFile.parentFile?.name.orEmpty()}")
        commandQueue.submit(startId) {
            try {
                if (!LevelMetadataAnalysisSingleFlight.tryEnter()) {
                    runCatching { writeBusyResult(requestFile) }
                        .onFailure { Log.e(TAG, "Level metadata busy result failed", it) }
                    return@submit
                }
                try {
                    runCatching { runOwnedAnalysis(requestFile, queuedFile) }
                        .onFailure { Log.e(TAG, "Level metadata analysis failed", it) }
                } finally {
                    LevelMetadataAnalysisSingleFlight.exit()
                }
            } finally {
                queuedFile.delete()
            }
        }
        return START_NOT_STICKY
    }

    override fun onDestroy() {
        commandQueue.shutdown()
        super.onDestroy()
    }

    private fun publishQueuedIdentity(
        requestFile: File,
        queuedFile: File,
    ) {
        val workDir = requestFile.parentFile ?: error("Level metadata request directory is missing")
        val requestId = workDir.name
        val pid = Process.myPid()
        val startTicks = processStartTicks(pid) ?: error("Could not identify level metadata service process")
        OwnedCacheDirectories.writeUtf8Atomically(
            workDir,
            queuedFile.name,
            LevelMetadataWorkerIdentity(requestId, pid, startTicks).toJson(),
        )
    }

    private fun runOwnedAnalysis(
        requestFile: File,
        queuedFile: File,
    ) {
        val requestJson = requestFile.readText(Charsets.UTF_8)
        val request = JSONObject(requestJson)
        val priority =
            RouteMetadataPriority.entries.firstOrNull {
                it.wireName == request.optString("priority")
            } ?: RouteMetadataPriority.FILL
        runCatching { Process.setThreadPriority(priority.threadPriority) }
        val requestId = request.optString("request_id")
        RouteMetadataDiagnostics.log(
            "Level metadata worker starting request=$requestId source=${request.optString("source_name")} " +
                "game=${request.optString(
                    "game",
                )} content=${request.optString("content_game", request.optString("game"))} " +
                "priority=${priority.wireName} cpu_duty_percent=${request.optInt("cpu_duty_percent")}",
        )
        val workDir = requestFile.parentFile ?: error("Level metadata request directory is missing")
        require(requestId.isNotBlank() && requestId == workDir.name) { "Invalid level metadata request identity" }
        val cancellationFile = File(workDir, LEVEL_METADATA_CANCELLATION_FILE)
        if (cancellationFile.exists()) return
        val pid = Process.myPid()
        val startTicks = processStartTicks(pid) ?: error("Could not identify level metadata worker process")
        val identity = LevelMetadataWorkerIdentity(requestId, pid, startTicks)
        val ownerFile =
            workerOwnerFile(
                workDir.parentFile ?: error("Level metadata cache root is missing"),
                request.optString("game"),
            )
        val lockFile = File(workDir.parentFile, LEVEL_METADATA_GLOBAL_LOCK_FILE)
        RandomAccessFile(lockFile, "rw").use { lockAccess ->
            val lock = lockAccess.channel.tryLock()
            if (lock == null) {
                writeBusyResult(requestFile)
                return
            }
            lock.use {
                LevelMetadataWorkerOwnerStore.publish(ownerFile, identity)
                try {
                    val workerFile =
                        OwnedCacheDirectories.writeUtf8Atomically(
                            workDir,
                            LEVEL_METADATA_WORKER_FILE,
                            identity.toJson(),
                        )
                    queuedFile.delete()
                    if (cancellationFile.exists()) {
                        workerFile.delete()
                        return
                    }
                    val watchdog = startWatchdog(request, cancellationFile)
                    try {
                        runAnalysis(requestJson, request)
                    } finally {
                        watchdog.interrupt()
                        workerFile.delete()
                    }
                } finally {
                    LevelMetadataWorkerOwnerStore.clearIfOwned(ownerFile, identity)
                }
            }
        }
    }

    private fun runAnalysis(
        requestJson: String,
        request: JSONObject,
    ) {
        val resultPath = request.optString("result_path")
        val resultFile = File(resultPath)
        if (restartRequired) {
            // Accepted requests retry once this process has drained and retired
            writeResult(resultFile, failedJson(request, "Metadata worker is restarting", "busy"))
            return
        }
        val result =
            try {
                LevelMetadataNativeBridge.analyze(this, requestJson, request.optString("game"))
                    ?: failedJson(request, "Native bridge returned no result", "internal_error")
            } catch (e: Throwable) {
                failedJson(request, e.message ?: e.javaClass.simpleName, "internal_error")
            }
        // Native initialization and mount retirement own this protocol flag
        restartRequired = runCatching { JSONObject(result).optBoolean("worker_restart_required") }.getOrDefault(false)
        writeResult(resultFile, result)
    }

    private fun startWatchdog(
        request: JSONObject,
        cancellationFile: File,
    ): Thread =
        Thread {
            val startedAt = SystemClock.elapsedRealtime()
            val totalTimeoutMs = request.optLong("total_timeout_ms", Long.MAX_VALUE)
            val deadline = LevelMetadataProgressDeadline(SystemClock.elapsedRealtime())
            val checkpointFile = File(request.optString("checkpoint_path"))
            var lastCheckpoint = ""
            var cancellationStartedAt = -1L
            while (!Thread.currentThread().isInterrupted) {
                if (cancellationFile.exists()) {
                    if (cancellationStartedAt < 0L) {
                        cancellationStartedAt = SystemClock.elapsedRealtime()
                        Log.w(TAG, "Waiting for level metadata worker checkpoint flush")
                    } else if (SystemClock.elapsedRealtime() - cancellationStartedAt >=
                        LEVEL_METADATA_CANCELLATION_GRACE_MS
                    ) {
                        Log.w(TAG, "Canceling unresponsive level metadata worker")
                        Process.killProcess(Process.myPid())
                        return@Thread
                    }
                }
                if (checkpointFile.isFile) {
                    runCatching { checkpointFile.readText(Charsets.UTF_8) }
                        .getOrNull()
                        ?.takeIf { it != lastCheckpoint }
                        ?.let { checkpoint ->
                            lastCheckpoint = checkpoint
                            LevelMetadataAnalyzer.parseLevelMetadataCheckpointUpdate(checkpoint)?.let { update ->
                                deadline.observe(update, SystemClock.elapsedRealtime())
                            }
                        }
                }
                if (deadline.isExpired(SystemClock.elapsedRealtime())) {
                    Log.e(TAG, "Level metadata worker deadline expired")
                    Process.killProcess(Process.myPid())
                    return@Thread
                }
                if (SystemClock.elapsedRealtime() - startedAt >= totalTimeoutMs) {
                    Log.e(TAG, "Level metadata worker total deadline expired")
                    Process.killProcess(Process.myPid())
                    return@Thread
                }
                try {
                    Thread.sleep(LEVEL_METADATA_POLL_MS)
                } catch (_: InterruptedException) {
                    return@Thread
                }
            }
        }.apply {
            name = "level-metadata-watchdog"
            isDaemon = true
            start()
        }

    private fun writeBusyResult(requestFile: File) {
        val requestJson = requestFile.readText(Charsets.UTF_8)
        val request = JSONObject(requestJson)
        writeResult(
            File(request.optString("result_path")),
            failedJson(request, "Level metadata analysis is already running", "busy"),
        )
    }

    private fun writeResult(
        resultFile: File,
        result: String,
    ) {
        val formattedResult = formatJsonResult(result)
        resultFile.parentFile?.mkdirs()
        val tmp = File(resultFile.parentFile, resultFile.name + ".tmp")
        tmp.writeText(formattedResult, Charsets.UTF_8)
        if (!tmp.renameTo(resultFile)) {
            resultFile.writeText(formattedResult, Charsets.UTF_8)
            tmp.delete()
        }
    }

    private fun formatJsonResult(text: String): String {
        val trimmed = text.trim()
        val formatted =
            try {
                MissionMetadataProjection.formatMatcenRows(
                    if (trimmed.startsWith("[")) JSONArray(trimmed).toString(2) else JSONObject(trimmed).toString(2),
                )
            } catch (e: Throwable) {
                trimmed
            }
        return formatted + "\n"
    }

    private fun failedJson(
        request: JSONObject,
        problem: String,
        failureKind: String,
    ): String =
        JSONObject()
            .put("schema", "dxx-level-metadata-v1")
            .put("status", "failed")
            .put("request_id", request.optString("request_id"))
            .put("game", request.optString("game"))
            .put("source", request.optString("source_name"))
            .put("failure_kind", failureKind)
            .put("levels", JSONArray())
            .put("problems", JSONArray().put(problem))
            .toString(2)

    companion object {
        const val EXTRA_REQUEST_PATH = "request_path"
        private const val TAG = "DXX-LevelMetadata"
    }
}

class LevelMetadataD1AnalysisService : LevelMetadataAnalysisService()

class LevelMetadataD2AnalysisService : LevelMetadataAnalysisService()

private fun JSONObject.optStringList(name: String): List<String> {
    val array = optJSONArray(name) ?: return emptyList()
    return buildList {
        for (index in 0 until array.length()) {
            val value = array.optString(index)
            if (value.isNotBlank()) add(value)
        }
    }
}

private fun JSONObject.optRouteSteps(name: String): List<LevelMetadataRouteStep> {
    val array = optJSONArray(name) ?: return emptyList()
    return buildList {
        for (index in 0 until array.length()) {
            val step = array.optJSONObject(index) ?: continue
            val opens = step.optJSONArray("opens") ?: JSONArray()
            val labelPosition = step.optJSONObject("label_pos")
            add(
                LevelMetadataRouteStep(
                    index = step.optInt("index", index),
                    kind = step.optString("kind"),
                    activationKind = step.optString("activation_kind"),
                    requiredWeapon = step.optString("required_weapon"),
                    calculated = step.optBoolean("calculated", true),
                    label = step.optString("label"),
                    seg = step.optInt("seg", -1),
                    side = step.optInt("side", -1),
                    wall = step.optInt("wall", -1),
                    labelPosition =
                        labelPosition?.let {
                            LevelMetadataPosition(
                                x = it.optDouble("x"),
                                y = it.optDouble("y"),
                                z = it.optDouble("z"),
                            )
                        },
                    distance = step.optDouble("distance", 0.0),
                    key = step.optString("key"),
                    canBeBypassed = step.optBoolean("can_be_bypassed", false),
                    keyCarrierObjnum = step.optInt("key_carrier_objnum", -1),
                    trigger = step.optInt("trigger", -1),
                    triggerType = step.optString("trigger_type"),
                    triggerTypeId = step.optInt("trigger_type_id", -1),
                    opens =
                        buildList {
                            for (openIndex in 0 until opens.length()) {
                                val open = opens.optJSONObject(openIndex) ?: continue
                                add(
                                    LevelMetadataRouteOpenLink(
                                        seg = open.optInt("seg", -1),
                                        side = open.optInt("side", -1),
                                        wall = open.optInt("wall", -1),
                                    ),
                                )
                            }
                        },
                ),
            )
        }
    }
}

private fun JSONObject.optReplacements(name: String): List<LevelMetadataReplacement> {
    val array = optJSONArray(name) ?: return emptyList()
    return buildList {
        for (index in 0 until array.length()) {
            val replacement = array.optJSONObject(index) ?: continue
            val baseGame = replacement.optInt("base_game")
            val mod = replacement.optInt("mod")
            val baseGameText = replacement.optString("base_game_text")
            val modText = replacement.optString("mod_text")
            if (baseGameText.isBlank() && modText.isBlank() && baseGame == mod) continue
            add(
                LevelMetadataReplacement(
                    kind = replacement.optString("kind"),
                    label = replacement.optString("label"),
                    baseGame = baseGame,
                    mod = mod,
                    baseGameText = baseGameText,
                    modText = modText,
                    format = replacement.optString("format", "integer"),
                ),
            )
        }
    }
}

private fun JSONObject.optReplacementGroups(name: String): List<LevelMetadataReplacementGroup> {
    val array = optJSONArray(name) ?: return emptyList()
    return buildList {
        for (groupIndex in 0 until array.length()) {
            val group = array.optJSONObject(groupIndex) ?: continue
            val items = group.optJSONArray("items") ?: JSONArray()
            add(
                LevelMetadataReplacementGroup(
                    kind = group.optString("kind"),
                    label = group.optString("label"),
                    summary = group.optString("summary"),
                    items =
                        buildList {
                            for (itemIndex in 0 until items.length()) {
                                val item = items.optJSONObject(itemIndex) ?: continue
                                add(
                                    LevelMetadataReplacementItem(
                                        kind = item.optString("kind"),
                                        number = item.optInt("number", -1),
                                        label = item.optString("label"),
                                        summary = item.optString("summary"),
                                        fields = item.optReplacements("fields"),
                                    ),
                                )
                            }
                        },
                ),
            )
        }
    }
}
