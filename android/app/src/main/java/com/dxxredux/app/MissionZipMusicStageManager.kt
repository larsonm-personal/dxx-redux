package com.dxxredux.app

import java.io.File
import java.io.FileOutputStream
import java.io.InputStream
import java.security.MessageDigest
import java.util.Locale

class MissionZipMusicStageManager private constructor(
    cacheDir: File,
    private val beforePublish: (File, File) -> Unit,
) {
    constructor(cacheDir: File) : this(cacheDir, { _, _ -> })

    internal constructor(
        cacheDir: File,
        beforePublish: (File, File) -> Unit,
        testOnly: Unit = Unit,
    ) : this(cacheDir, beforePublish)

    private val root = File(cacheDir, "mission_zip_music")

    fun stageCompressedAudioTrack(
        catalog: MissionZipMusicCatalog,
        track: MissionZipMusicTrack,
    ): File? =
        AtomicFilePublication.transaction {
            if (!track.playable || track.kind != MissionZipMusic.KIND_COMPRESSED_AUDIO) return@transaction null
            if (track.sizeBytes > ExtractionLimits.MAX_ENTRY_BYTES) return@transaction null
            val archive = track.sourceFilePath?.let(::File) ?: File(catalog.archivePath)
            if (!archive.isFile && !archive.isDirectory) return@transaction null
            val cacheIdentity = stagedIdentity(catalog, track)
            val output = stagedFile(cacheIdentity, track)
            if (isCompleteGeneration(output, cacheIdentity, track.sizeBytes)) return@transaction output
            val targetDirectory = checkNotNull(output.parentFile)
            root.mkdirs()
            cleanupOldFiles(requiredBytes = track.sizeBytes.coerceAtLeast(0L))
            ImportStorageGuard.requireFreeSpace(
                root,
                track.sizeBytes.takeIf { it > 0L } ?: archive.length(),
                "stage ${track.displayName}",
            )
            val temporaryDirectory = AtomicFilePublication.uniqueSibling(targetDirectory, "tmp")
            check(temporaryDirectory.mkdir()) { "Could not create temporary music cache generation" }
            val temporaryOutput = File(temporaryDirectory, output.name)
            try {
                runCatching {
                    withTrack(archive, track) { input, _, _ ->
                        FileOutputStream(temporaryOutput).use { stream ->
                            input.copyTo(stream, 64 * 1024)
                            stream.fd.sync()
                        }
                    }
                }.getOrNull() ?: return@transaction null
                if (!validSize(temporaryOutput, track.sizeBytes)) return@transaction null
                val marker = identityFile(temporaryOutput)
                FileOutputStream(marker).use { stream ->
                    stream.write("$cacheIdentity\n${temporaryOutput.length()}".toByteArray(Charsets.US_ASCII))
                    stream.fd.sync()
                }
                AtomicFilePublication.publishDirectory(temporaryDirectory, targetDirectory, beforePublish)
                output.takeIf {
                    isCompleteGeneration(it, cacheIdentity, track.sizeBytes)
                }
            } finally {
                temporaryDirectory.deleteRecursively()
            }
        }

    fun readMidiTrackBytes(
        catalog: MissionZipMusicCatalog,
        track: MissionZipMusicTrack,
    ): ByteArray? {
        if (!track.playable || track.kind != MissionZipMusic.KIND_MIDI) return null
        if (track.sizeBytes < 0 || track.sizeBytes > MAX_MIDI_BYTES) return null
        val archive = track.sourceFilePath?.let(::File) ?: File(catalog.archivePath)
        if (!archive.isFile && !archive.isDirectory) return null
        return runCatching {
            withTrack(archive, track) { input, size, label ->
                val expectedSize = track.sizeBytes.takeIf { it > 0 } ?: size
                input.readBytesBounded(MAX_MIDI_BYTES, label, expectedSizeBytes = expectedSize)
            }
        }.getOrNull()
    }

    fun cleanupOldFiles(
        maxAgeMs: Long = 24L * 60L * 60L * 1000L,
        maxBytes: Long = MAX_CACHE_BYTES,
        requiredBytes: Long = 0L,
    ) {
        require(maxAgeMs >= 0L && maxBytes >= 0L && requiredBytes >= 0L)
        val cutoff = System.currentTimeMillis() - maxAgeMs
        val retained = mutableMapOf<File, Long>()
        for (child in root.listFiles().orEmpty()) {
            if (child.lastModified() < cutoff && child.deleteRecursively()) continue
            retained[child] = fileTreeBytes(child)
        }
        var total = retained.values.sum()
        val target = (maxBytes - requiredBytes).coerceAtLeast(0L)
        if (total <= target) return
        for (child in retained.keys.sortedWith(compareBy<File> { it.lastModified() }.thenBy { it.name })) {
            if (child.deleteRecursively()) total -= retained.getValue(child)
            if (total <= target) break
        }
    }

    private fun fileTreeBytes(file: File): Long =
        if (file.isFile) file.length() else file.listFiles().orEmpty().sumOf(::fileTreeBytes)

    private fun stagedFile(
        identity: String,
        track: MissionZipMusicTrack,
    ): File {
        val safeName = track.displayName.replace(Regex("[^a-zA-Z0-9._-]"), "_").ifBlank { "track.${track.extension}" }
        return File(File(root, identity), safeName)
    }

    private fun stagedIdentity(
        catalog: MissionZipMusicCatalog,
        track: MissionZipMusicTrack,
    ): String =
        sha256(
            listOf(
                "dxx-mission-music-stage-v1",
                catalog.sourceIdentity,
                track.id,
                track.archiveEntryPath,
                track.nestedEntryPath.orEmpty(),
                track.hogEntryName.orEmpty(),
            ).joinToString("\u0000"),
        )

    private fun identityFile(output: File): File = File(output.parentFile, "${output.name}.identity")

    private fun isCompleteGeneration(
        output: File,
        identity: String,
        declaredSize: Long,
    ): Boolean =
        runCatching {
            if (!validSize(output, declaredSize)) return@runCatching false
            val marker = identityFile(output).readLines(Charsets.US_ASCII)
            marker.size == 2 && marker[0] == identity && marker[1].toLongOrNull() == output.length()
        }.getOrDefault(false)

    private fun validSize(
        output: File,
        declaredSize: Long,
    ): Boolean =
        output.isFile &&
            if (declaredSize > 0L) output.length() == declaredSize else output.length() > 0L

    private fun sourceFile(
        rootDir: File,
        relativePath: String,
    ): File? {
        val rootCanonical = rootDir.canonicalFile
        val file =
            File(
                rootCanonical,
                normalizeArchivePath(relativePath).lowercase(Locale.US).replace('/', File.separatorChar),
            ).canonicalFile
        if (!file.path.startsWith(rootCanonical.path + File.separator)) return null
        return file.takeIf { it.isFile }
    }

    /** The stream is valid only during consume. A track can be stored directly,
     * inside a HOG, or at either of those locations inside a DXA
     */
    private fun <T : Any> withTrack(
        archive: File,
        track: MissionZipMusicTrack,
        consume: (InputStream, Long, String) -> T,
    ): T? {
        val budget = ExtractionBudget()

        fun readEntry(
            input: InputStream,
            size: Long,
            label: String,
        ): T? {
            val hogName = track.hogEntryName ?: return consume(input, size, label)
            val key = NativeHogArchive.key(hogName)
            var result: T? = null
            NativeHogArchive.visit(input, "music archive", budget) { entry, payload ->
                if (NativeHogArchive.key(entry.name) == key) {
                    result = consume(payload, entry.size, entry.name)
                }
            }
            return result
        }

        fun readSource(
            input: InputStream,
            size: Long,
            label: String,
        ): T? {
            val nested = track.nestedEntryPath
            if (nested != null) return withDxaEntry(input, nested, budget, ::readEntry)
            // NativeHogArchive accounts for its own payloads
            if (track.hogEntryName != null) return readEntry(input, size, label)
            budget.registerEntry(size, size, label)
            return consume(BudgetedEntryInputStream(input, budget, label, size), size, label)
        }

        val file =
            when {
                archive.isDirectory -> sourceFile(archive, track.archiveEntryPath) ?: return null
                track.sourceFilePath != null -> archive
                else -> null
            }
        if (file != null) {
            return file.inputStream().use { readSource(it, file.length(), file.name) }
        }
        return ArchiveFiles.open(archive).use { container ->
            val entry = container.findEntry(track.archiveEntryPath) ?: return null
            if (entry.isDirectory) return null
            container.openInputStream(entry).use { readSource(it, entry.sizeBytes, entry.path) }
        }
    }

    private fun <T : Any> withDxaEntry(
        input: InputStream,
        nestedPath: String,
        budget: ExtractionBudget,
        consume: (InputStream, Long, String) -> T?,
    ): T? {
        val wanted = normalizeArchivePath(nestedPath)
        withStagedZip(input, maxSourceBytes = ExtractionLimits.MAX_ENTRY_BYTES) { zip, _ ->
            while (true) {
                val entry = zip.nextEntry ?: break
                budget.registerEntry(
                    if (entry.isDirectory) 0 else entry.size,
                    if (entry.isDirectory) 0 else entry.compressedSize,
                    entry.name,
                )
                if (entry.isDirectory || !normalizeArchivePath(entry.name).equals(wanted, ignoreCase = true)) {
                    zip.closeEntry()
                    continue
                }
                val expanded = BudgetedEntryInputStream(zip, budget, entry.name, entry.compressedSize)
                val result = consume(expanded, entry.size, entry.name)
                // Streaming ZIP entries can report their sizes only after the data descriptor
                expanded.drain()
                zip.closeEntry()
                if (entry.size != expanded.entryBytes) return null
                budget.validateExpansion(expanded.entryBytes, entry.compressedSize, entry.name)
                return result
            }
        }
        return null
    }

    private class BudgetedEntryInputStream(
        private val input: InputStream,
        private val budget: ExtractionBudget,
        private val label: String,
        private val compressedSize: Long,
    ) : InputStream() {
        var entryBytes = 0L
            private set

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

        fun drain() {
            val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
            while (read(buffer) >= 0) {
                // Keep draining so the descriptor resolves exact entry sizes
            }
        }

        private fun account(count: Int) {
            entryBytes += count
            budget.accountActual(count, entryBytes, compressedSize, label)
        }
    }

    private fun sha256(text: String): String =
        MessageDigest
            .getInstance("SHA-256")
            .digest(text.toByteArray(Charsets.UTF_8))
            .joinToString("") { "%02x".format(it) }

    private companion object {
        const val MAX_CACHE_BYTES = 256L * 1024L * 1024L
        const val MAX_MIDI_BYTES = 64L * 1024L * 1024L
    }
}
