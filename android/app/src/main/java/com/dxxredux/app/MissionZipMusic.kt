package com.dxxredux.app

import com.dxxredux.app.GameFileFormats.extensionOf
import com.dxxredux.app.GameFileFormats.leafName
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.security.MessageDigest
import java.util.Locale

data class MissionZipMusicCatalog(
    val archivePath: String,
    val sources: List<MissionZipMusicSource>,
    val sourceIdentity: String,
    val songLists: List<MissionZipMusicSongList> = emptyList(),
) {
    val hasListableTracks: Boolean get() = sources.any { it.tracks.isNotEmpty() }
}

data class MissionZipMusicSource(
    val id: String,
    val label: String,
    val containerPath: String,
    val tracks: List<MissionZipMusicTrack>,
)

data class MissionZipMusicSongList(
    val archiveEntryPath: String,
    val displayName: String,
    val references: List<String>,
)

internal data class MissionZipMusicSongListEntry(
    val index: Int,
    val track: MissionZipMusicTrack,
)

data class MissionZipMusicTrack(
    val id: String,
    val displayName: String,
    val sourceRelativeName: String = displayName,
    val archiveEntryPath: String,
    val nestedEntryPath: String? = null,
    val hogEntryName: String? = null,
    val kind: String,
    val extension: String,
    val sizeBytes: Long,
    val playable: Boolean,
    val sourceFilePath: String? = null,
)

object MissionZipMusic {
    const val KIND_SONG_REFERENCE = "song_reference"
    const val KIND_MIDI = "midi"
    const val KIND_COMPRESSED_AUDIO = "compressed_audio"

    private val SONG_LIST_FILES = setOf("descent.sng", "dxx-r.sng")
    private val MIDI_EXTENSIONS = setOf("hmp", "hmq", "mid", "midi")
    private val COMPRESSED_AUDIO_EXTENSIONS = setOf("flac", "mp3", "ogg", "wav")
    private val PLAYABLE_EXTENSIONS = MIDI_EXTENSIONS + COMPRESSED_AUDIO_EXTENSIONS

    // Keep the complete catalog for preview lookup and alternate MIDI metadata.
    // Explicit playlists and authored music directories define the browsing view.
    internal fun soundtrackSources(catalog: MissionZipMusicCatalog): List<MissionZipMusicSource> {
        val selectedIds =
            catalog.songLists
                .flatMap { resolveSongList(catalog, it) }
                .map { it.track.id }
                .toSet()

        fun parts(track: MissionZipMusicTrack): List<String> =
            (track.nestedEntryPath ?: track.archiveEntryPath)
                .replace(
                    '\\',
                    '/',
                ).lowercase(Locale.ROOT)
                .split('/')
                .dropLast(1)
        val hasMusicDirectory = catalog.sources.any { source -> source.tracks.any { "music" in parts(it) } }
        return catalog.sources.mapNotNull { source ->
            val tracks =
                source.tracks.filter { track ->
                    val directories = parts(track)
                    when {
                        track.id in selectedIds || track.kind == KIND_SONG_REFERENCE -> true
                        directories.any { it in setOf("sound", "sounds", "sfx") } -> false
                        "music" in directories -> true
                        hasMusicDirectory || catalog.songLists.isNotEmpty() -> false
                        else -> true
                    }
                }
            source.copy(tracks = tracks).takeIf { tracks.isNotEmpty() }
        }
    }

    private fun logSkippedOptionalSource(
        path: String,
        error: Exception,
    ) {
        runCatching {
            android.util.Log.w("DXX-MissionZipMusic", "Skipping optional music source $path", error)
        }
    }

    fun inspect(file: java.io.File): MissionZipMusicCatalog? = inspect(file, MissionMusicCatalogBudget())

    internal fun inspect(
        file: java.io.File,
        catalogBudget: MissionMusicCatalogBudget,
    ): MissionZipMusicCatalog? = runCatching { inspectOrThrow(file, catalogBudget) }.getOrNull()

    private fun inspectOrThrow(
        file: java.io.File,
        catalogBudget: MissionMusicCatalogBudget,
    ): MissionZipMusicCatalog? {
        if (!file.isFile) return null
        val songLists = mutableListOf<MissionZipMusicSongList>()
        val sources =
            runCatching {
                ArchiveFiles.open(file).use { archive ->
                    val metadataBudget = musicMetadataBudget()
                    buildList {
                        val archiveBuilder =
                            SourceBuilder(
                                id = "archive",
                                label = "Archive music",
                                containerPath = "",
                                catalogBudget = catalogBudget,
                            )
                        for (entry in archive.entries) {
                            catalogBudget.visit(entry.path)
                            if (entry.isDirectory) continue
                            val normalized = normalizeArchivePath(entry.path)
                            try {
                                when (extensionOf(normalized)) {
                                    "sng" -> {
                                        archive.openInputStream(entry).use { input ->
                                            val references =
                                                parseSongListReferences(
                                                    input
                                                        .readBytesBounded(
                                                            ExtractionLimits.MAX_DESCRIPTOR_BYTES,
                                                            normalized,
                                                            metadataBudget,
                                                            entry.compressedSizeBytes ?: -1,
                                                            expectedSizeBytes = entry.sizeBytes,
                                                        ).toString(Charsets.UTF_8),
                                                )
                                            archiveBuilder.addSongList(
                                                normalized,
                                                references,
                                            )
                                            if (references.isNotEmpty()) {
                                                catalogBudget.retain(normalized, normalized)
                                                songLists +=
                                                    MissionZipMusicSongList(
                                                        archiveEntryPath = normalized,
                                                        displayName = leafName(normalized),
                                                        references = references,
                                                    )
                                            }
                                        }
                                    }

                                    in PLAYABLE_EXTENSIONS -> {
                                        archiveBuilder.addPlayable(
                                            archiveEntryPath = normalized,
                                            nestedEntryPath = null,
                                            hogEntryName = null,
                                            name = leafName(normalized),
                                            sourceRelativeName = normalized,
                                            sizeBytes = entry.sizeBytes,
                                        )
                                    }

                                    "dxa" -> {
                                        archive.openInputStream(entry).use { input ->
                                            scanDxa(normalized, input, catalogBudget = catalogBudget)?.let { add(it) }
                                        }
                                    }

                                    "hog" -> {
                                        archive.openInputStream(entry).use { input ->
                                            scanHog(normalized, input, catalogBudget = catalogBudget)?.let { add(it) }
                                        }
                                    }
                                }
                            } catch (e: MissionMusicCatalogRejected) {
                                throw e
                            } catch (e: Exception) {
                                logSkippedOptionalSource(normalized, e)
                            }
                        }
                        archiveBuilder.build()?.let { add(0, it) }
                    }
                }
            }.getOrNull()
                ?: return null
        catalogBudget.retain("catalog", file.absolutePath)
        return MissionZipMusicCatalog(file.absolutePath, sources, contentIdentity(file, sources), songLists)
            .takeIf { it.hasListableTracks }
    }

    internal fun inspectExtracted(record: MissionZipExtractionRecord): MissionZipMusicCatalog? =
        inspectExtracted(record, MissionMusicCatalogBudget())

    internal fun inspectExtracted(
        record: MissionZipExtractionRecord,
        catalogBudget: MissionMusicCatalogBudget,
    ): MissionZipMusicCatalog? = runCatching { inspectExtractedOrThrow(record, catalogBudget) }.getOrNull()

    private fun inspectExtractedOrThrow(
        record: MissionZipExtractionRecord,
        catalogBudget: MissionMusicCatalogBudget,
    ): MissionZipMusicCatalog? {
        if (!record.rootDir.isDirectory) return null
        val songLists = mutableListOf<MissionZipMusicSongList>()
        val sources =
            buildList {
                val entryBudget = ExtractionBudget()
                val metadataBudget = musicMetadataBudget()
                val archiveBuilder =
                    SourceBuilder(
                        id = "archive",
                        label = "Archive music",
                        containerPath = "",
                        catalogBudget = catalogBudget,
                    )
                for (file in record.files) {
                    if (file.entryPath.isBlank()) continue
                    val relativePath = normalizeArchivePath(file.relativePath)
                    val diskFile = File(record.rootDir, relativePath.replace('/', File.separatorChar))
                    if (!diskFile.isFile) continue
                    catalogBudget.visit(relativePath)
                    entryBudget.registerEntry(file.sizeBytes, file.sizeBytes, relativePath)
                    try {
                        when (extensionOf(relativePath)) {
                            "sng" -> {
                                val references =
                                    diskFile.inputStream().use {
                                        parseSongListReferences(
                                            it
                                                .readBytesBounded(
                                                    ExtractionLimits.MAX_DESCRIPTOR_BYTES,
                                                    relativePath,
                                                    metadataBudget,
                                                    file.sizeBytes,
                                                    expectedSizeBytes = file.sizeBytes,
                                                ).toString(Charsets.UTF_8),
                                        )
                                    }
                                archiveBuilder.addSongList(
                                    relativePath,
                                    references,
                                )
                                val entryPath = normalizeArchivePath(file.entryPath)
                                if (references.isNotEmpty()) {
                                    catalogBudget.retain(entryPath, entryPath)
                                    songLists +=
                                        MissionZipMusicSongList(
                                            archiveEntryPath = entryPath,
                                            displayName = leafName(entryPath),
                                            references = references,
                                        )
                                }
                            }

                            in PLAYABLE_EXTENSIONS -> {
                                archiveBuilder.addPlayable(
                                    archiveEntryPath = relativePath,
                                    nestedEntryPath = null,
                                    hogEntryName = null,
                                    name = leafName(relativePath),
                                    sourceRelativeName = relativePath,
                                    sizeBytes = file.sizeBytes,
                                    sourceFilePath = diskFile.absolutePath,
                                )
                            }

                            "dxa" -> {
                                diskFile.inputStream().use { input ->
                                    scanDxa(
                                        relativePath,
                                        input,
                                        sourceFilePath = diskFile.absolutePath,
                                        catalogBudget = catalogBudget,
                                    )?.let { add(it) }
                                }
                            }

                            "hog" -> {
                                diskFile.inputStream().use { input ->
                                    scanHog(
                                        relativePath,
                                        input,
                                        sourceFilePath = diskFile.absolutePath,
                                        catalogBudget = catalogBudget,
                                    )?.let { add(it) }
                                }
                            }
                        }
                    } catch (e: MissionMusicCatalogRejected) {
                        throw e
                    } catch (e: Exception) {
                        logSkippedOptionalSource(relativePath, e)
                    }
                }
                archiveBuilder.build()?.let { add(0, it) }
            }
        catalogBudget.retain("catalog", record.rootDir.absolutePath)
        return MissionZipMusicCatalog(
            record.rootDir.absolutePath,
            sources,
            contentIdentity(record.rootDir, sources),
            songLists,
        ).takeIf { it.hasListableTracks }
    }

    internal fun songListForPath(
        catalog: MissionZipMusicCatalog,
        path: String,
    ): MissionZipMusicSongList? {
        val normalized = normalizeArchivePath(path)
        return catalog.songLists.singleOrNull { it.archiveEntryPath.equals(normalized, ignoreCase = true) }
    }

    internal fun resolveSongList(
        catalog: MissionZipMusicCatalog,
        songList: MissionZipMusicSongList,
    ): List<MissionZipMusicSongListEntry> {
        val playableTracks =
            catalog.sources
                .flatMap { it.tracks }
                .filter { it.playable }
                .distinctBy { it.id }
        val byName = playableTracks.groupBy { normalizeArchivePath(it.sourceRelativeName).lowercase(Locale.US) }
        val byLeaf = playableTracks.groupBy { leafName(it.sourceRelativeName).lowercase(Locale.US) }
        return songList.references.mapIndexed { index, reference ->
            val normalized = normalizeArchivePath(reference)
            val exactMatches = byName[normalized.lowercase(Locale.US)].orEmpty()
            val resolved =
                exactMatches.singleOrNull()
                    ?: if (exactMatches.isEmpty()) {
                        byLeaf[leafName(normalized).lowercase(Locale.US)].orEmpty().singleOrNull()
                    } else {
                        null
                    }
            MissionZipMusicSongListEntry(
                index = index,
                track =
                    resolved?.copy(displayName = reference) ?: MissionZipMusicTrack(
                        id = "song-list:${songList.archiveEntryPath}:$index:${normalized.lowercase(Locale.US)}",
                        displayName = reference,
                        sourceRelativeName = normalized,
                        archiveEntryPath = songList.archiveEntryPath,
                        kind = KIND_SONG_REFERENCE,
                        extension = extensionOf(reference),
                        sizeBytes = 0,
                        playable = false,
                    ),
            )
        }
    }

    internal fun midiMetadataPeer(
        catalog: MissionZipMusicCatalog,
        track: MissionZipMusicTrack,
    ): MissionZipMusicTrack? {
        if (!track.extension.equals("hmp", ignoreCase = true)) return null
        val source =
            catalog.sources.singleOrNull { candidate -> candidate.tracks.any { it.id == track.id } } ?: return null
        val normalizedName = normalizeArchivePath(track.sourceRelativeName)
        val stem = normalizedName.substringBeforeLast('.', normalizedName)
        return source.tracks
            .filter { candidate ->
                candidate.extension.equals("mid", ignoreCase = true) &&
                    normalizeArchivePath(candidate.sourceRelativeName)
                        .substringBeforeLast('.', candidate.sourceRelativeName)
                        .equals(stem, ignoreCase = true)
            }.singleOrNull()
    }

    private fun contentIdentity(
        root: File,
        sources: List<MissionZipMusicSource>,
    ): String {
        val digest = MessageDigest.getInstance("SHA-256")

        fun add(value: String) {
            val bytes = value.toByteArray(Charsets.UTF_8)
            digest.update((bytes.size ushr 24).toByte())
            digest.update((bytes.size ushr 16).toByte())
            digest.update((bytes.size ushr 8).toByte())
            digest.update(bytes.size.toByte())
            digest.update(bytes)
        }

        fun addFile(file: File) {
            file.inputStream().use { input ->
                val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
                while (true) {
                    val read = input.read(buffer)
                    if (read < 0) break
                    digest.update(buffer, 0, read)
                }
            }
        }

        add("dxx-mission-music-source-v1")
        sources
            .sortedBy { it.id }
            .forEach { source ->
                add(source.id)
                add(source.containerPath)
                source.tracks.sortedBy { it.id }.forEach { track ->
                    add(track.id)
                    add(track.archiveEntryPath)
                    add(track.nestedEntryPath.orEmpty())
                    add(track.hogEntryName.orEmpty())
                    add(track.kind)
                    add(track.extension)
                    add(track.sizeBytes.toString())
                }
            }
        if (root.isFile) {
            add("archive")
            addFile(root)
        } else {
            sources
                .flatMap { it.tracks }
                .mapNotNull { track ->
                    val file = track.sourceFilePath?.let(::File) ?: return@mapNotNull null
                    track.archiveEntryPath to file
                }.distinctBy { it.first.lowercase(Locale.US) }
                .sortedBy { it.first.lowercase(Locale.US) }
                .forEach { (path, file) ->
                    add(normalizeArchivePath(path))
                    addFile(file)
                }
        }
        return digest.digest().joinToString("") { "%02x".format(it) }
    }

    private fun scanDxa(
        archiveEntryPath: String,
        input: InputStream,
        sourceFilePath: String? = null,
        catalogBudget: MissionMusicCatalogBudget,
    ): MissionZipMusicSource? {
        val entryBudget = catalogBudget.expansionBudget
        val builder =
            SourceBuilder(
                id = "dxa:$archiveEntryPath",
                label = "${leafName(archiveEntryPath)} music",
                containerPath = archiveEntryPath,
                catalogBudget = catalogBudget,
            )
        withDxaArchive(input) { archive ->
            for (entry in archive.entries) {
                catalogBudget.visit("$archiveEntryPath:${entry.path}")
                if (entry.isDirectory) continue
                val nestedPath = normalizeArchivePath(entry.path)
                when (extensionOf(nestedPath)) {
                    "sng" -> {
                        val bytes =
                            archive.readDxaEntry(entry, entryBudget) {
                                it.readBytesBounded(
                                    ExtractionLimits.MAX_DESCRIPTOR_BYTES,
                                    nestedPath,
                                    expectedSizeBytes = entry.sizeBytes,
                                )
                            }
                        builder.addSongList(archiveEntryPath, parseSongListReferences(bytes.toString(Charsets.UTF_8)))
                    }

                    "hog" -> {
                        val hog =
                            archive.readDxaEntry(entry, entryBudget) {
                                scanHog(archiveEntryPath, it, nestedPath, sourceFilePath, catalogBudget)
                            }
                        hog?.tracks?.forEach(builder::addTrack)
                    }

                    in PLAYABLE_EXTENSIONS -> {
                        // Check the entire track before advertising it, without retaining its data
                        archive.readDxaEntry(entry, entryBudget) { }
                        builder.addPlayable(
                            archiveEntryPath = archiveEntryPath,
                            nestedEntryPath = nestedPath,
                            hogEntryName = null,
                            name = leafName(nestedPath),
                            sourceRelativeName = nestedPath,
                            sizeBytes = entry.sizeBytes,
                            sourceFilePath = sourceFilePath,
                        )
                    }
                }
            }
        }
        return builder.build()
    }

    private fun scanHog(
        archiveEntryPath: String,
        input: InputStream,
        nestedEntryPath: String? = null,
        sourceFilePath: String? = null,
        catalogBudget: MissionMusicCatalogBudget,
    ): MissionZipMusicSource? {
        val containerPath = nestedEntryPath ?: archiveEntryPath
        val builder =
            SourceBuilder(
                id = "hog:$archiveEntryPath:${nestedEntryPath.orEmpty()}",
                label = "${leafName(containerPath)} music",
                containerPath = containerPath,
                catalogBudget = catalogBudget,
            )
        NativeHogArchive.visit(input, containerPath, catalogBudget.expansionBudget) { entry, payload ->
            val entryName = entry.name
            val size = entry.size
            catalogBudget.visit("$containerPath:$entryName")
            if (leafName(entryName).lowercase(Locale.US) in SONG_LIST_FILES) {
                val bytes =
                    payload.readBytesBounded(
                        ExtractionLimits.MAX_DESCRIPTOR_BYTES,
                        entryName,
                        expectedSizeBytes = size,
                    )
                builder.addSongList(archiveEntryPath, parseSongListReferences(bytes.toString(Charsets.UTF_8)))
            } else if (extensionOf(entryName) in PLAYABLE_EXTENSIONS) {
                builder.addPlayable(
                    archiveEntryPath = archiveEntryPath,
                    nestedEntryPath = nestedEntryPath,
                    hogEntryName = entryName,
                    name = entryName,
                    sourceRelativeName = entryName,
                    sizeBytes = size,
                    sourceFilePath = sourceFilePath,
                )
            }
        }
        return builder.build()
    }

    private class SourceBuilder(
        private val id: String,
        private val label: String,
        private val containerPath: String,
        private val catalogBudget: MissionMusicCatalogBudget,
    ) {
        private data class SongReference(
            val name: String,
            val archiveEntryPath: String,
            val index: Int,
        )

        private val songReferences = mutableListOf<SongReference>()
        private val playableTracks = mutableListOf<MissionZipMusicTrack>()

        fun addSongList(
            archiveEntryPath: String,
            references: List<String>,
        ) {
            references.forEachIndexed { index, name ->
                catalogBudget.retain("$containerPath:$name", name, archiveEntryPath)
                songReferences += SongReference(name, archiveEntryPath, index)
            }
        }

        fun addPlayable(
            archiveEntryPath: String,
            nestedEntryPath: String?,
            hogEntryName: String?,
            name: String,
            sourceRelativeName: String = name,
            sizeBytes: Long,
            sourceFilePath: String? = null,
        ) {
            val ext = extensionOf(name)
            catalogBudget.retain(
                "$containerPath:$name",
                id,
                archiveEntryPath,
                nestedEntryPath.orEmpty(),
                hogEntryName.orEmpty(),
                name,
                sourceRelativeName,
                sourceFilePath.orEmpty(),
            )
            playableTracks +=
                MissionZipMusicTrack(
                    id =
                        listOf(id, archiveEntryPath, nestedEntryPath.orEmpty(), hogEntryName.orEmpty(), name)
                            .joinToString(":"),
                    displayName = name,
                    sourceRelativeName = normalizeArchivePath(sourceRelativeName),
                    archiveEntryPath = archiveEntryPath,
                    nestedEntryPath = nestedEntryPath,
                    hogEntryName = hogEntryName,
                    kind = if (ext in MIDI_EXTENSIONS) KIND_MIDI else KIND_COMPRESSED_AUDIO,
                    extension = ext,
                    sizeBytes = sizeBytes,
                    playable = true,
                    sourceFilePath = sourceFilePath,
                )
        }

        fun addTrack(track: MissionZipMusicTrack) {
            if (track.kind == KIND_SONG_REFERENCE) {
                songReferences += SongReference(track.displayName, track.archiveEntryPath, songReferences.size)
            } else {
                playableTracks += track
            }
        }

        fun build(): MissionZipMusicSource? =
            buildDisplayTracks().takeIf { it.isNotEmpty() }?.let {
                catalogBudget.retain(containerPath, id, label, containerPath)
                MissionZipMusicSource(id, label, containerPath, it)
            }

        private fun buildDisplayTracks(): List<MissionZipMusicTrack> {
            if (songReferences.isEmpty()) return playableTracks
            val byName =
                playableTracks
                    .groupBy { it.sourceRelativeName.lowercase(Locale.US) }
                    .mapValues { (_, tracks) -> ArrayDeque(tracks) }
            val byLeafName =
                playableTracks
                    .groupBy { leafName(it.sourceRelativeName).lowercase(Locale.US) }
            val usedTrackIds = mutableSetOf<String>()
            val usedNames = mutableSetOf<String>()
            val displayTracks = mutableListOf<MissionZipMusicTrack>()

            songReferences.forEach { reference ->
                val nameKey = reference.name.lowercase(Locale.US)
                if (!usedNames.add(nameKey)) return@forEach
                val exact = byName[nameKey].removeFirstUnused(usedTrackIds)
                val leafMatches = byLeafName[leafName(reference.name).lowercase(Locale.US)].orEmpty()
                val playable = exact ?: leafMatches.singleOrNull()?.takeIf { it.id !in usedTrackIds }
                if (playable != null) {
                    displayTracks +=
                        if ('/' in reference.name || '\\' in reference.name) {
                            catalogBudget.retain(
                                "$containerPath:${reference.name}",
                                playable.id,
                                reference.name,
                            )
                            playable.copy(displayName = normalizeArchivePath(reference.name))
                        } else {
                            playable
                        }
                    usedTrackIds += playable.id
                } else {
                    catalogBudget.retain(
                        "$containerPath:${reference.name}",
                        id,
                        reference.name,
                        reference.archiveEntryPath,
                    )
                    displayTracks +=
                        MissionZipMusicTrack(
                            id = "$id:sng:${reference.index}:$nameKey",
                            displayName = reference.name,
                            archiveEntryPath = reference.archiveEntryPath,
                            kind = KIND_SONG_REFERENCE,
                            extension = extensionOf(reference.name),
                            sizeBytes = 0,
                            playable = false,
                        )
                }
            }

            val duplicateLeaves =
                playableTracks
                    .groupingBy { leafName(it.sourceRelativeName).lowercase(Locale.US) }
                    .eachCount()
            playableTracks.forEach { track ->
                if (track.id !in usedTrackIds) {
                    val leafKey = leafName(track.sourceRelativeName).lowercase(Locale.US)
                    displayTracks +=
                        if (duplicateLeaves.getValue(leafKey) > 1) {
                            track.copy(displayName = track.sourceRelativeName)
                        } else {
                            track
                        }
                }
            }
            return displayTracks
        }

        private fun ArrayDeque<MissionZipMusicTrack>?.removeFirstUnused(
            usedTrackIds: Set<String>,
        ): MissionZipMusicTrack? {
            if (this == null) return null
            while (isNotEmpty()) {
                val track = removeFirst()
                if (track.id !in usedTrackIds) return track
            }
            return null
        }
    }

    private fun parseSongListReferences(text: String): List<String> =
        text
            .lineSequence()
            .map {
                it
                    .trim()
                    .substringBefore(' ')
                    .substringBefore('\t')
                    .trim()
            }.filter { it.isNotBlank() && !it.startsWith(";") && !it.startsWith("#") }
            .toList()

    private fun musicMetadataBudget() =
        ExtractionBudget(
            maxEntryBytes = ExtractionLimits.MAX_DESCRIPTOR_BYTES,
            maxTotalBytes = ExtractionLimits.MAX_METADATA_BYTES,
        )
}

// A DXA is a ZIP inside the mission archive. Catalog and preview use the same names and sizes
internal fun <T> withDxaArchive(
    input: InputStream,
    read: (ReadableArchiveFile) -> T,
): T =
    withStagedZipFile(input, maxSourceBytes = ExtractionLimits.MAX_ENTRY_BYTES, allowDeflate64 = true) { file, _ ->
        ArchiveFiles.open(file).use(read)
    }

internal fun <T> ReadableArchiveFile.readDxaEntry(
    entry: ArchiveFileEntry,
    budget: ExtractionBudget,
    read: (InputStream) -> T,
): T {
    val compressedSize = entry.compressedSizeBytes ?: -1L
    budget.registerEntry(entry.sizeBytes, compressedSize, entry.path)
    return openInputStream(entry).use { input ->
        val stream = MusicEntryInputStream(input, budget, entry.path, compressedSize)
        val result = read(stream)
        stream.finish(entry.sizeBytes)
        result
    }
}

internal class MusicEntryInputStream(
    private val input: InputStream,
    private val budget: ExtractionBudget,
    private val label: String,
    private val compressedSize: Long,
) : InputStream() {
    private var entryBytes = 0L

    override fun read(): Int {
        val value = input.read()
        if (value >= 0) account(1)
        return value
    }

    override fun read(
        bytes: ByteArray,
        offset: Int,
        length: Int,
    ): Int {
        val count = input.read(bytes, offset, length)
        if (count > 0) account(count)
        return count
    }

    fun finish(size: Long) {
        if (entryBytes < size) {
            val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
            while (read(buffer) > 0) {
                // Validate the complete entry even when only listing a track
            }
        }
        if (entryBytes != size || read() != -1) throw IOException("$label has inconsistent expanded size")
        budget.validateExpansion(entryBytes, compressedSize, label)
    }

    private fun account(count: Int) {
        entryBytes += count
        budget.accountActual(count, entryBytes, compressedSize, label)
    }
}
