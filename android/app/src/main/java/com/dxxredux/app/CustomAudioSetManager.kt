package com.dxxredux.app

import android.util.Log
import kotlinx.coroutines.CancellationException
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/**
 * Manages custom audio file sets (MP3/OGG/FLAC) for jukebox music playback.
 *
 * Each "set" is a named group of audio files that were imported together.
 * Sets are persisted under the owning file set when [fileSetDir] is provided.
 * Before game launch, [writeM3U] generates an M3U playlist from all enabled
 * sets for the C engine's jukebox to read.
 */
class CustomAudioSetManager(
    private val filesDir: File,
    private val fileSetDir: File? = null,
) {
    companion object {
        private const val TAG = "DXX-CustomAudio"
        private const val SETS_FILE = "custom_audio_sets.json"
        const val MUSIC_DIR = "custom_music"
        const val PLAYLIST_FILE = "custom_music.m3u"
        const val NAMES_FILE = "custom_music_names.json"

        fun forActiveSet(filesDir: File): CustomAudioSetManager {
            val fileSets = FileSetManager(filesDir)
            return CustomAudioSetManager(filesDir, fileSets.getSetDir(fileSets.getActive()))
        }
    }

    private val storageDir
        get() = fileSetDir?.let { File(it, ".content/custom_audio") } ?: filesDir

    private fun logInfo(message: String) {
        runCatching { Log.i(TAG, message) }
    }

    private fun logWarn(message: String) {
        runCatching { Log.w(TAG, message) }
    }

    private fun logError(
        message: String,
        error: Throwable,
    ) {
        runCatching { Log.e(TAG, message, error) }
    }

    data class AudioSet(
        val id: String,
        val label: String,
        // filenames relative to filesDir/custom_music/<id>/
        val files: List<String>,
        val enabled: Boolean = true,
        val order: Int = 0,
        // fingerprint-matched track names: filename -> track name
        val trackNames: Map<String, String> = emptyMap(),
        // embedded Title (Composer) fallback names: filename -> display name
        val embeddedTrackNames: Map<String, String> = emptyMap(),
        // fingerprint match confidence: filename -> confidence (0.0-1.0)
        val trackConfidences: Map<String, Float> = emptyMap(),
        // fingerprint match CD track number: filename -> 1-based track number
        val trackNumbers: Map<String, Int> = emptyMap(),
        // referenced (not copied) files: filename -> SAF content URI string
        val referencedUris: Map<String, String> = emptyMap(),
    )

    @Volatile
    private var sets: List<AudioSet> =
        try {
            AtomicFilePublication.transaction { readSets() }
        } catch (e: Exception) {
            logError("Failed to load $SETS_FILE", e)
            emptyList()
        }

    fun getSets(): List<AudioSet> = sets.sortedBy { it.order }

    fun getEnabledSets(): List<AudioSet> = sets.filter { it.enabled }.sortedBy { it.order }

    internal fun trackedSafUris(): List<String> = sets.flatMap { it.referencedUris.values }

    fun hasUsableTrack(canAccessUri: (String) -> Boolean = { false }): Boolean =
        getEnabledSets().any { set ->
            set.files.any { name ->
                val uri = set.referencedUris[name]
                if (uri != null) canAccessUri(uri) else File(setDir(set.id), name).isFile
            }
        }

    fun addSet(set: AudioSet) =
        withCurrentSets {
            save(sets.filterNot { it.id == set.id } + set)
            logInfo("Added set: ${set.label} (${set.files.size} files)")
        }

    /** Recheck the destination after slow copies and fingerprint matching. */
    internal fun importTracks(
        incoming: AudioSet,
        append: Boolean,
        staged: Map<String, File>,
    ) = withCurrentSets {
        val existing = sets.firstOrNull { it.id == incoming.id }
        check(!append || existing != null) { "The selected audio set no longer exists" }
        check(append || existing == null) { "The new audio set already exists" }

        val destination = setDir(incoming.id)
        val collision = findAudioImportCollision(destination, existing?.files.orEmpty(), incoming.files)
        check(collision == null) { "Audio file already exists in this set: $collision" }
        val files =
            incoming.files
                .filterNot { it in incoming.referencedUris }
                .map { staged.getValue(it) to File(destination, it) }
        val updated =
            if (existing == null) {
                sets + incoming.copy(order = sets.size)
            } else {
                sets.map { if (it.id == incoming.id) it.append(incoming) else it }
            }
        save(updated, files)
    }

    private fun AudioSet.append(other: AudioSet): AudioSet =
        copy(
            files = files + other.files,
            trackNames = trackNames + other.trackNames,
            embeddedTrackNames = embeddedTrackNames + other.embeddedTrackNames,
            trackConfidences = trackConfidences + other.trackConfidences,
            trackNumbers = trackNumbers + other.trackNumbers,
            referencedUris = referencedUris + other.referencedUris,
        )

    fun removeSet(
        id: String,
        deleteFiles: Boolean = false,
    ) = withCurrentSets {
        val set = sets.firstOrNull { it.id == id } ?: return@withCurrentSets
        save(sets - set)
        if (deleteFiles) {
            // Only delete the set directory (copied files). Referenced files stay
            val dir = setDir(id)
            if (dir.exists()) dir.deleteRecursively()
        }
    }

    fun removeReferencedFile(
        id: String,
        filename: String,
    ) = withCurrentSets {
        val set = sets.firstOrNull { it.id == id } ?: return@withCurrentSets
        val updated = removeReferencedFileFromSet(set, filename)
        if (updated == null) {
            save(sets - set)
            logInfo("Removed final referenced file '$filename' and deleted set '${set.label}'")
            return@withCurrentSets
        }
        save(sets.map { if (it.id == id) updated else it })
        logInfo("Removed referenced file '$filename' from set '${set.label}'")
    }

    fun setEnabled(
        id: String,
        enabled: Boolean,
    ) = withCurrentSets {
        save(sets.map { if (it.id == id) it.copy(enabled = enabled) else it })
    }

    fun swapOrder(
        firstId: String,
        secondId: String,
    ) = withCurrentSets {
        val order = swappedAudioOrder(getSets().map { it.id }, firstId, secondId) ?: return@withCurrentSets
        save(sets.map { it.copy(order = order.getValue(it.id)) })
    }

    /** Directory where a set's files are stored */
    fun setDir(id: String): File = File(File(storageDir, MUSIC_DIR), id)

    /**
     * Write an M3U playlist from all enabled sets' files, sorted alphabetically.
     * Referenced (non-copied) files are staged to a temp directory so the C
     * engine can read them by filesystem path.
     * Returns the absolute playlist path, or null if no files
     */
    fun writeM3U(
        context: android.content.Context? = null,
        onProgress: (String, Long, Long) -> Unit = { _, _, _ -> },
    ): String? =
        writeM3UWith(
            referenceStager =
                context?.let {
                    { uri, staged, filename ->
                        LauncherFileCopy.copyUriToFile(
                            context,
                            android.net.Uri.parse(uri),
                            staged,
                            filename,
                            maxBytes = ExtractionLimits.MAX_ENTRY_BYTES,
                        ) { progress ->
                            onProgress(progress.label, progress.bytesDone, progress.bytesTotal)
                        }
                    }
                },
            embeddedNameReader = { file, extension ->
                AudioTagMetadataBridge.parsePath(file, extension)?.display_name?.takeIf { it.isNotBlank() }
            },
        )

    internal fun writeM3UWith(
        referenceStager: ((String, File, String) -> Unit)?,
        embeddedNameReader: (File, String) -> String?,
    ): String? {
        val paths = mutableListOf<String>()
        val names = mutableListOf<MusicNameSidecar.Record>()
        val embeddedNameUpdates = mutableMapOf<String, MutableMap<String, String>>()
        val stageDir = File(filesDir, "custom_music_stage")
        // Preserve set order. Resolve each playable track once for both the playlist and its names
        for (set in getLevelMusicSets()) {
            val dir = setDir(set.id)
            for (filename in set.files.sorted()) {
                val refUri = set.referencedUris[filename]
                val staged = refUri != null && referenceStager != null
                val file = if (staged) File(stageDir, "${set.id}_$filename") else File(dir, filename)
                if (staged) {
                    stageDir.mkdirs()
                    try {
                        referenceStager(refUri, file, filename)
                    } catch (e: CancellationException) {
                        throw e
                    } catch (e: InsufficientStorageException) {
                        throw e
                    } catch (e: Exception) {
                        logWarn("Failed to stage referenced file $filename: ${e.message}")
                        continue
                    }
                }
                if (!file.isFile) continue
                paths += file.absolutePath
                if (staged) {
                    try {
                        embeddedNameReader(file, GameFileFormats.extensionOf(filename)).usableTrackName()?.let {
                            embeddedNameUpdates.getOrPut(set.id) { mutableMapOf() }[filename] = it
                        }
                    } catch (e: CancellationException) {
                        throw e
                    } catch (e: Exception) {
                        logWarn("Could not read embedded title for $filename: ${e.message}")
                    }
                }
                val name =
                    set.trackNames[filename].usableTrackName()
                        ?: embeddedNameUpdates[set.id]?.get(filename)
                        ?: set.embeddedTrackNames[filename].usableTrackName()
                        ?: continue
                names += MusicNameSidecar.Record(listOf(file.absolutePath), emptyList(), name)
            }
        }
        if (paths.isEmpty()) return null
        val playlist = File(filesDir, PLAYLIST_FILE)
        val namesFile = File(filesDir, NAMES_FILE)
        val m3u = paths.joinToString("\n", prefix = "# Custom audio playlist\n", postfix = "\n")
        if (names.isEmpty()) {
            AtomicFilePublication.writeUtf8(playlist, m3u)
            namesFile.delete()
        } else {
            AtomicFilePublication.writeUtf8Batch(listOf(playlist to m3u, namesFile to MusicNameSidecar.encode(names)))
        }
        if (embeddedNameUpdates.isNotEmpty()) {
            withCurrentSets {
                save(
                    sets.map { set ->
                        val additions = embeddedNameUpdates[set.id] ?: return@map set
                        val retained = additions.filterKeys { it in set.referencedUris }
                        set.copy(embeddedTrackNames = set.embeddedTrackNames + retained)
                    },
                )
            }
        }
        logInfo("Wrote $PLAYLIST_FILE with ${paths.size} tracks, ${names.size} names")
        return playlist.absolutePath
    }

    data class TrackDetail(
        val filename: String,
        val setId: String,
        val setLabel: String,
        val file: File,
        val referencedUri: String?,
        val matchedName: String?,
        val embeddedName: String? = null,
        val confidence: Float? = null,
        val trackNum: Int? = null,
    )

    // Descent Maximum's Zophar archive prefixes movie soundtracks with "(mov)"
    private fun getLevelMusicSets(): List<AudioSet> =
        getEnabledSets().map { set ->
            set.copy(files = set.files.filterNot { it.startsWith("(mov)", ignoreCase = true) })
        }

    /** Get detailed track list including fingerprint-matched names */
    fun getDetailedTrackList(): List<TrackDetail> {
        val tracks = mutableListOf<TrackDetail>()
        for (set in getLevelMusicSets()) {
            val dir = setDir(set.id)
            for (filename in set.files.sorted()) {
                tracks +=
                    TrackDetail(
                        filename = filename,
                        setId = set.id,
                        setLabel = set.label,
                        file = File(dir, filename),
                        referencedUri = set.referencedUris[filename],
                        matchedName = set.trackNames[filename].usableTrackName(),
                        embeddedName = set.embeddedTrackNames[filename].usableTrackName(),
                        confidence = set.trackConfidences[filename],
                        trackNum = set.trackNumbers[filename],
                    )
            }
        }
        return tracks
    }

    // ── Persistence ───────────────────────────────────────────────

    // Setup, the music picker and playlist generation each own a manager.
    // Read the latest catalog under the same lock as the write.
    private fun withCurrentSets(edit: () -> Unit) =
        AtomicFilePublication.transaction {
            sets = readSets()
            edit()
        }

    private fun readSets(): List<AudioSet> {
        val file = File(storageDir, SETS_FILE)
        if (!file.exists()) return emptyList()
        val records = JSONObject(file.readText()).getJSONArray("sets")
        return List(records.length()) { index ->
            val obj = records.getJSONObject(index)
            val files = obj.getJSONArray("files")
            AudioSet(
                id = obj.getString("id"),
                label = obj.optString("label", "Unnamed"),
                files = List(files.length()) { files.getString(it) },
                enabled = obj.optBoolean("enabled", true),
                order = obj.optInt("order", 0),
                trackNames = obj.trackMap("trackNames") { getString(it) },
                embeddedTrackNames = obj.trackMap("embeddedTrackNames") { getString(it) },
                trackConfidences = obj.trackMap("trackConfidences") { getDouble(it).toFloat() },
                trackNumbers = obj.trackMap("trackNumbers") { getInt(it) },
                referencedUris = obj.trackMap("referencedUris") { getString(it) },
            )
        }
    }

    private fun <T> JSONObject.trackMap(
        name: String,
        value: JSONObject.(String) -> T,
    ): Map<String, T> {
        val entries = optJSONObject(name) ?: return emptyMap()
        return entries.keys().asSequence().associateWith { entries.value(it) }
    }

    private fun save(
        updated: List<AudioSet>,
        stagedFiles: List<Pair<File, File>> = emptyList(),
    ) {
        val records = JSONArray()
        for (set in updated) {
            val obj = JSONObject()
            obj.put("id", set.id)
            obj.put("label", set.label)
            obj.put("files", JSONArray(set.files))
            obj.put("enabled", set.enabled)
            obj.put("order", set.order)
            if (set.trackNames.isNotEmpty()) obj.put("trackNames", JSONObject(set.trackNames))
            if (set.embeddedTrackNames.isNotEmpty()) obj.put("embeddedTrackNames", JSONObject(set.embeddedTrackNames))
            if (set.trackConfidences.isNotEmpty()) {
                obj.put("trackConfidences", JSONObject(set.trackConfidences.mapValues { it.value.toDouble() }))
            }
            if (set.trackNumbers.isNotEmpty()) obj.put("trackNumbers", JSONObject(set.trackNumbers))
            if (set.referencedUris.isNotEmpty()) obj.put("referencedUris", JSONObject(set.referencedUris))
            records.put(obj)
        }
        val text = JSONObject().put("sets", records).toString(2) + "\n"
        AtomicFilePublication.writeBytesBatch(
            listOf(File(storageDir, SETS_FILE) to text.toByteArray()),
            stagedFiles = stagedFiles,
        )
        sets = updated
    }
}

internal fun removeReferencedFileFromSet(
    set: CustomAudioSetManager.AudioSet,
    filename: String,
): CustomAudioSetManager.AudioSet? {
    val updated =
        set.copy(
            files = set.files.filter { it != filename },
            trackNames = set.trackNames - filename,
            embeddedTrackNames = set.embeddedTrackNames - filename,
            trackConfidences = set.trackConfidences - filename,
            trackNumbers = set.trackNumbers - filename,
            referencedUris = set.referencedUris - filename,
        )
    return updated.takeIf { it.files.isNotEmpty() }
}
