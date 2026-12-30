package com.dxxredux.app

import org.json.JSONArray
import org.json.JSONObject
import java.io.Closeable
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.security.MessageDigest
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap

internal const val MISSION_ZIP_EXTRACTED_DIR = ".extracted_mission_zips"
internal const val MISSION_ZIP_GENERATED_MISSION_DIR = "missions"

private const val MANIFEST_FILE = "manifest.json"
private const val MANIFEST_SCHEMA = "dxx-mission-zip-extractions-v6"
private val MISSION_ZIP_SONG_LIST_FILES = setOf("descent.sng", "dxx-r.sng")

internal data class MissionZipExtractedFile(
    val entryPath: String,
    val relativePath: String,
    val sizeBytes: Long,
    val contentSha256: String = "",
    val lastModifiedMs: Long = 0L,
    val sourceEntryPath: String = entryPath,
    val archiveModifiedDate: String = "",
)

internal data class MissionZipExtractionRecord(
    val ownerFilename: String,
    val ownerSizeBytes: Long,
    val ownerLastModifiedMs: Long,
    val ownerSha256: String = "",
    val rootDir: File,
    val files: List<MissionZipExtractedFile>,
    val archiveFormat: String = "zip",
    val importMode: String = MissionZip.EXTRACTED_BUNDLE,
    val sourceArchiveName: String = ownerFilename,
    val extractedSizeBytes: Long = files.sumOf { it.sizeBytes },
    val fileCount: Int = files.size,
)

internal data class MissionZipLinkedFile(
    val ownerFilename: String,
    val ownerFile: File,
    val rootDir: File,
    val relativePath: String,
    val sourceExists: Boolean,
)

internal data class MissionZipExtractedEntry(
    val file: File,
    val relativePath: String,
    val record: MissionZipExtractionRecord,
)

internal class MissionZipExtractionStore(
    private val filesDir: File,
) {
    companion object {
        // Managers for the same store publish to one manifest
        private val publicationLocks = ConcurrentHashMap<String, Any>()
    }

    private val publicationLock get() = publicationLocks.computeIfAbsent(rootDir.canonicalPath) { Any() }
    private val modsDir get() = File(filesDir, "mods")
    private val ownerDir get() =
        if (filesDir.name == "mod_support" && filesDir.parentFile?.name == ".content") {
            File(filesDir.parentFile, "mods")
        } else {
            modsDir
        }
    private val rootDir get() = File(modsDir, MISSION_ZIP_EXTRACTED_DIR)
    private val manifestFile get() = File(rootDir, MANIFEST_FILE)

    fun ensureExtracted(
        ownerFilename: String,
        modFile: File,
        scan: MissionZip.ScanResult,
        onProgress: (Long, Long, String) -> Unit = { _, _, _ -> },
    ): MissionZipExtractionRecord =
        synchronized(publicationLock) {
            freshRecord(ownerFilename, modFile)?.let { return it }
            stageExtraction(ownerFilename, modFile, scan, onProgress).use { staged ->
                publish(ownerFilename, staged)
                staged.record
            }
        }

    class StagedExtraction(
        val temporary: File,
        val record: MissionZipExtractionRecord,
    ) : Closeable {
        override fun close() {
            temporary.deleteRecursively()
        }
    }

    fun stageExtraction(
        ownerFilename: String,
        modFile: File,
        scan: MissionZip.ScanResult,
        onProgress: (Long, Long, String) -> Unit,
    ): StagedExtraction {
        if (!modFile.isFile) throw IOException("Mission archive is missing: ${modFile.absolutePath}")
        val ownerSizeBytes = modFile.length()
        val ownerLastModifiedMs = modFile.lastModified()
        val ownerSha256 = missionZipFileSha256(modFile)
        val ownerRoot = extractedRoot(ownerFilename)
        val tempRoot = AtomicFilePublication.uniqueSibling(ownerRoot, "tmp")
        try {
            val extractedFiles = extractZipToRoot(modFile, tempRoot, scan, onProgress)
            val ownerSha256After = missionZipFileSha256(modFile)
            if (modFile.length() != ownerSizeBytes ||
                modFile.lastModified() != ownerLastModifiedMs ||
                ownerSha256After != ownerSha256
            ) {
                throw IOException("Mission archive changed during extraction: ${modFile.name}")
            }
            val files =
                extractedFiles.map { file ->
                    val output = File(tempRoot, file.relativePath.replace('/', File.separatorChar))
                    file.copy(contentSha256 = missionZipFileSha256(output), lastModifiedMs = output.lastModified())
                }
            val record =
                MissionZipExtractionRecord(
                    ownerFilename = ownerFilename,
                    ownerSizeBytes = ownerSizeBytes,
                    ownerLastModifiedMs = ownerLastModifiedMs,
                    ownerSha256 = ownerSha256,
                    rootDir = ownerRoot,
                    files = files,
                    archiveFormat = scan.archiveFormat,
                    importMode = scan.importMode,
                    sourceArchiveName = ownerFilename,
                )
            return StagedExtraction(tempRoot, record)
        } catch (failure: Throwable) {
            tempRoot.deleteRecursively()
            throw failure
        }
    }

    // Publish the cache with its owner so a failed replacement leaves the previous pack usable
    fun publish(
        ownerFilename: String,
        extraction: StagedExtraction?,
        archive: Pair<File, File>? = null,
        modManifest: Pair<File, ByteArray>? = null,
    ) = synchronized(publicationLock) {
        val previous = records()
        val retained = previous.filterNot { it.ownerFilename == ownerFilename }
        val cacheManifest =
            when {
                extraction != null -> manifestFile to encodeRecords(retained + extraction.record).toByteArray()
                retained.size != previous.size -> manifestFile to encodeRecords(retained).toByteArray()
                else -> null
            }
        AtomicFilePublication.writeBytesBatch(
            listOfNotNull(cacheManifest, modManifest),
            stagedFiles = listOfNotNull(archive),
            stagedDirectory = extraction?.let { it.temporary to it.record.rootDir },
        )
        if (extraction == null && cacheManifest != null) extractedRoot(ownerFilename).deleteRecursively()
    }

    /** Full integrity audit, including edits that preserve size and modification time */
    fun freshRecord(
        ownerFilename: String,
        modFile: File? = File(ownerDir, ownerFilename),
    ): MissionZipExtractionRecord? =
        synchronized(publicationLock) {
            checkedRecord(ownerFilename, modFile, verifyContents = true)
        }

    /** Managed payloads are immutable and imports replace each owner with its cache */
    fun reusableRecord(
        ownerFilename: String,
        modFile: File? = File(ownerDir, ownerFilename),
    ): MissionZipExtractionRecord? =
        synchronized(publicationLock) {
            checkedRecord(ownerFilename, modFile, verifyContents = false)
        }

    private fun checkedRecord(
        ownerFilename: String,
        modFile: File? = File(ownerDir, ownerFilename),
        verifyContents: Boolean,
    ): MissionZipExtractionRecord? {
        val record = records().firstOrNull { it.ownerFilename == ownerFilename } ?: return null
        if (!record.hasValidContentIdentity()) return null
        if (!record.rootDir.isDirectory) return null
        if (modFile != null &&
            (
                !modFile.isFile ||
                    modFile.length() != record.ownerSizeBytes ||
                    modFile.lastModified() != record.ownerLastModifiedMs ||
                    record.ownerSha256.isBlank() ||
                    (verifyContents && runCatching { missionZipFileSha256(modFile) }.getOrNull() != record.ownerSha256)
            )
        ) {
            return null
        }
        val allFilesPresent =
            record.files.all { file ->
                File(record.rootDir, file.relativePath.replace('/', File.separatorChar)).let {
                    it.isFile &&
                        it.length() == file.sizeBytes &&
                        it.lastModified() == file.lastModifiedMs &&
                        file.contentSha256.isNotBlank() &&
                        (!verifyContents || runCatching { missionZipFileSha256(it) }.getOrNull() == file.contentSha256)
                }
            }
        return if (allFilesPresent) record else null
    }

    fun activePathLines(
        ownerFilename: String,
        modFile: File,
    ): List<String>? = reusableRecord(ownerFilename, modFile)?.let { activePathLines(it) }

    fun activePathLines(
        ownerFilename: String,
        modFile: File,
        scan: MissionZip.ScanResult,
    ): List<String> {
        val record = ensureExtracted(ownerFilename, modFile, scan)
        return activePathLines(record)
    }

    fun activePathLines(record: MissionZipExtractionRecord): List<String> =
        buildList {
            add(record.rootDir.absolutePath)
            for (file in record.files.filter { GameFileFormats.extensionOf(it.relativePath) == "dxa" }) {
                val archive = File(record.rootDir, file.relativePath.replace('/', File.separatorChar))
                if (archive.isFile) add(archive.absolutePath)
            }
        }

    fun extractedFileForRecordEntry(
        record: MissionZipExtractionRecord,
        entryPath: String,
    ): File? {
        val normalized = entryPath.replace('\\', '/').trim('/')
        val extracted = record.files.firstOrNull { it.entryPath.equals(normalized, ignoreCase = true) } ?: return null
        val file = File(record.rootDir, extracted.relativePath.replace('/', File.separatorChar))
        return file.takeIf { it.isFile }
    }

    fun extractedSummaryForRecordEntry(
        record: MissionZipExtractionRecord,
        entryPath: String,
    ): GameFileMetadata.Summary? =
        extractedFileForRecordEntry(record, entryPath)?.let(GameFileMetadata::summarizeLocalFile)

    fun removeOwner(ownerFilename: String): Boolean =
        synchronized(publicationLock) {
            var removed = false
            records().firstOrNull { it.ownerFilename == ownerFilename }?.let {
                if (it.rootDir.exists()) {
                    it.rootDir.deleteRecursively()
                    removed = true
                }
            }
            val root = extractedRoot(ownerFilename)
            if (root.exists()) {
                root.deleteRecursively()
                removed = true
            }
            val kept = records().filterNot { it.ownerFilename == ownerFilename }
            saveRecords(kept)
            return removed
        }

    fun pruneMissingOwners(): List<String> =
        synchronized(publicationLock) {
            val removed = mutableListOf<String>()
            val kept = mutableListOf<MissionZipExtractionRecord>()
            for (record in records()) {
                val owner = File(ownerDir, record.ownerFilename)
                if (owner.isFile && owner.length() == record.ownerSizeBytes) {
                    kept += record
                } else {
                    record.rootDir.deleteRecursively()
                    removed += record.ownerFilename
                }
            }
            if (removed.isNotEmpty()) saveRecords(kept)
            return removed
        }

    fun linkedFilesByAbsolutePath(): Map<String, MissionZipLinkedFile> =
        buildMap {
            for (record in records()) {
                val ownerFile = File(ownerDir, record.ownerFilename)
                for (file in record.files) {
                    val diskFile = File(record.rootDir, file.relativePath.replace('/', File.separatorChar))
                    if (!diskFile.isFile) continue
                    put(
                        diskFile.absolutePath,
                        MissionZipLinkedFile(
                            ownerFilename = record.ownerFilename,
                            ownerFile = ownerFile,
                            rootDir = record.rootDir,
                            relativePath = file.relativePath,
                            sourceExists = ownerFile.isFile,
                        ),
                    )
                }
            }
        }

    fun extractedEntryForArchiveEntry(
        archivePath: String,
        entryPath: String,
    ): MissionZipExtractedEntry? {
        val archive = File(archivePath)
        val normalized = entryPath.replace('\\', '/').trim('/')
        val record = reusableRecord(archive.name, archive) ?: return null
        val extracted = record.files.firstOrNull { it.entryPath.equals(normalized, ignoreCase = true) } ?: return null
        val file = File(record.rootDir, extracted.relativePath.replace('/', File.separatorChar))
        if (!file.isFile) return null
        return MissionZipExtractedEntry(file, extracted.relativePath, record)
    }

    fun findExtractedSameStemEntry(
        archivePath: String,
        entryPath: String,
        extension: String,
    ): MissionZipExtractedEntry? {
        val archive = File(archivePath)
        val normalized = entryPath.replace('\\', '/').trim('/')
        val record = reusableRecord(archive.name, archive) ?: return null
        val dir = normalized.substringBeforeLast('/', "")
        val stem = normalized.substringAfterLast('/').substringBeforeLast('.')
        val sibling = if (dir.isBlank()) "$stem.$extension" else "$dir/$stem.$extension"
        val extracted =
            record.files.firstOrNull { it.entryPath.equals(sibling, ignoreCase = true) }
                ?: record.files.firstOrNull {
                    it.entryPath
                        .substringAfterLast('/')
                        .lowercase(Locale.US) == "$stem.$extension".lowercase(Locale.US)
                }
                ?: return null
        val file = File(record.rootDir, extracted.relativePath.replace('/', File.separatorChar))
        if (!file.isFile) return null
        return MissionZipExtractedEntry(file, extracted.relativePath, record)
    }

    fun extractedTarget(
        archivePath: String,
        setDir: File,
        scan: MissionZip.ScanResult,
        missionSet: MissionZip.MissionSet,
    ): LevelMetadataTarget? {
        val archive = File(archivePath)
        val ownerFilename = archive.name
        val record = reusableRecord(ownerFilename, archive) ?: return null
        val mission = missionSet.mission
        val hogFiles =
            missionSet.constituents
                .filter { GameFileFormats.extensionOf(it.name) == "hog" }
                .map { stagedRelativePath(scan, it.path) }
        if (hogFiles.isEmpty()) return null
        val assetArchives =
            scan.constituents
                .filter {
                    GameFileFormats.isDxa(it.name) &&
                        missionResourceOwners(scan, it.path).let { owners -> owners.isEmpty() || missionSet in owners }
                }.map { stagedRelativePath(scan, it.path) }
        val sourceLayout =
            record.missionFileSourceLayout(
                stagedRelativePath(scan, mission.path),
                hogFiles + assetArchives,
            )
        val packageReport =
            runCatching {
                val owner = "extracted/${record.ownerSha256}"
                val pack = requireNotNull(missionLaunchPackage(owner, scan, record, mission.game, false))
                val catalog = MissionLaunchCatalog(listOf(pack))
                val key = MissionLaunchKey(owner, stagedRelativePath(scan, mission.path), mission.game)
                val resources = catalog.resourcesFor(key).sortedBy { it.virtualPath }
                XlCompatibility.inspectPackage(
                    owner,
                    key.descriptor,
                    resources.map { it.virtualPath },
                    resources.map { it.sha256 },
                )
            }.getOrNull()
        return LevelMetadataTarget(
            displayName = mission.displayName,
            game =
                mission.game.takeIf {
                    it == GameFileFormats.GAME_D1 || it == GameFileFormats.GAME_D2
                } ?: return null,
            sourceType = "mission_files",
            sourcePath = sourceLayout.root.absolutePath,
            provenanceDates = record.provenanceDates(missionSet.constituents.map { it.path }.toSet()),
            dataDir = setDir.absolutePath,
            missionName =
                mission.path
                    .substringAfterLast('/')
                    .substringBeforeLast('.'),
            missionDisplayName = mission.displayName,
            missionFilename = sourceLayout.relativeToRoot(stagedRelativePath(scan, mission.path)),
            missionPath = mission.path,
            missionType = mission.type,
            missionModeFlags = mission.modeFlags,
            hogFiles = hogFiles.map(sourceLayout::relativeToRoot),
            assetArchives = assetArchives.map(sourceLayout::relativeToRoot),
            normalLevelFiles = mission.levelNames,
            secretLevelFiles = mission.secretLevelNames,
            packageCompatibility = packageReport,
        )
    }

    private fun extractedRoot(ownerFilename: String): File = File(rootDir, safeMissionZipDirName(ownerFilename))

    private fun records(): List<MissionZipExtractionRecord> {
        if (!manifestFile.isFile) return emptyList()
        return try {
            val root = JSONObject(manifestFile.readText(Charsets.UTF_8))
            if (root.optString("schema") != MANIFEST_SCHEMA) return emptyList()
            val entries = root.optJSONArray("entries") ?: JSONArray()
            buildList {
                for (index in 0 until entries.length()) {
                    val obj = entries.optJSONObject(index) ?: continue
                    val owner = obj.optString("owner_filename").takeIf { it.isNotBlank() } ?: continue
                    val files = obj.optJSONArray("files") ?: JSONArray()
                    if (!obj.has("owner_size_bytes") ||
                        !obj.has("owner_last_modified_ms") ||
                        !obj.has("owner_sha256") ||
                        !obj.has("extracted_size_bytes") ||
                        !obj.has("file_count") ||
                        obj.optInt("file_count", -1) != files.length()
                    ) {
                        continue
                    }
                    val extractedFiles =
                        buildList {
                            for (fileIndex in 0 until files.length()) {
                                val file = files.optJSONObject(fileIndex) ?: continue
                                val relativePath = file.optString("relative_path")
                                if (relativePath.isBlank()) continue
                                add(
                                    MissionZipExtractedFile(
                                        entryPath = file.optString("entry_path"),
                                        relativePath = relativePath,
                                        sizeBytes = file.optLong("size_bytes"),
                                        contentSha256 = file.optString("sha256"),
                                        lastModifiedMs = file.getLong("last_modified_ms"),
                                        sourceEntryPath = file.getString("source_entry_path"),
                                        archiveModifiedDate = file.getString("archive_modified_date"),
                                    ),
                                )
                            }
                        }
                    val record =
                        MissionZipExtractionRecord(
                            ownerFilename = owner,
                            ownerSizeBytes = obj.optLong("owner_size_bytes"),
                            ownerLastModifiedMs = obj.optLong("owner_last_modified_ms"),
                            ownerSha256 = obj.optString("owner_sha256"),
                            rootDir = File(obj.optString("root_path").ifBlank { extractedRoot(owner).absolutePath }),
                            files = extractedFiles,
                            archiveFormat = obj.optString("archive_format", "zip"),
                            importMode = obj.optString("import_mode", MissionZip.EXTRACTED_BUNDLE),
                            sourceArchiveName = obj.optString("source_archive_name", owner),
                            extractedSizeBytes =
                                obj.optLong("extracted_size_bytes", extractedFiles.sumOf { it.sizeBytes }),
                            fileCount = obj.optInt("file_count", extractedFiles.size),
                        )
                    if (record.hasValidContentIdentity()) add(record)
                }
            }
        } catch (_: Exception) {
            emptyList()
        }
    }

    private fun saveRecords(records: List<MissionZipExtractionRecord>) {
        AtomicFilePublication.writeUtf8(manifestFile, encodeRecords(records))
    }

    private fun encodeRecords(records: List<MissionZipExtractionRecord>): String {
        val entries = JSONArray()
        records.sortedBy { it.ownerFilename.lowercase(Locale.US) }.forEach { record ->
            entries.put(
                JSONObject()
                    .put("owner_filename", record.ownerFilename)
                    .put("owner_size_bytes", record.ownerSizeBytes)
                    .put("owner_last_modified_ms", record.ownerLastModifiedMs)
                    .put("owner_sha256", record.ownerSha256)
                    .put("root_path", record.rootDir.absolutePath)
                    .put("archive_format", record.archiveFormat)
                    .put("import_mode", record.importMode)
                    .put("source_archive_name", record.sourceArchiveName)
                    .put("extracted_size_bytes", record.extractedSizeBytes)
                    .put("file_count", record.fileCount)
                    .put(
                        "files",
                        JSONArray().also { files ->
                            record.files.sortedBy { it.relativePath.lowercase(Locale.US) }.forEach { file ->
                                files.put(
                                    JSONObject()
                                        .put("entry_path", file.entryPath)
                                        .put("source_entry_path", file.sourceEntryPath)
                                        .put("archive_modified_date", file.archiveModifiedDate)
                                        .put("relative_path", file.relativePath)
                                        .put("size_bytes", file.sizeBytes)
                                        .put("sha256", file.contentSha256)
                                        .put("last_modified_ms", file.lastModifiedMs),
                                )
                            }
                        },
                    ),
            )
        }
        return JSONObject().put("schema", MANIFEST_SCHEMA).put("entries", entries).toString(2)
    }
}

private fun missionZipFileSha256(file: File): String {
    val digest = MessageDigest.getInstance("SHA-256")
    file.inputStream().buffered().use { input ->
        val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
        while (true) {
            val count = input.read(buffer)
            if (count < 0) break
            digest.update(buffer, 0, count)
        }
    }
    return digest.digest().joinToString("") { "%02x".format(Locale.US, it) }
}

internal fun MissionZipExtractionRecord.provenanceDates(paths: Set<String>): List<ArchiveProvenanceDate> =
    files.filter { it.entryPath in paths && it.archiveModifiedDate.isNotBlank() }.map {
        ArchiveProvenanceDate(it.entryPath, it.archiveModifiedDate, "${archiveFormat}_entry_mtime")
    }

private fun MissionZipExtractionRecord.hasValidContentIdentity(): Boolean {
    if (!ownerSha256.isSha256() || ownerSizeBytes < 0L || files.isEmpty() || fileCount != files.size) return false
    if (files.any { it.sizeBytes < 0L || !it.contentSha256.isSha256() }) return false
    if (files.map { it.relativePath.lowercase(Locale.US) }.toSet().size != files.size) return false
    val total = runCatching { files.fold(0L) { sum, file -> Math.addExact(sum, file.sizeBytes) } }.getOrNull()
    return total == extractedSizeBytes
}

private fun String.isSha256(): Boolean = length == 64 && all { it in '0'..'9' || it in 'a'..'f' }

internal fun missionZipExtractedStoreForArchivePath(archivePath: String): MissionZipExtractionStore? {
    val modsDir = File(archivePath).parentFile ?: return null
    val parent = modsDir.parentFile ?: return null
    val supportDir =
        if (modsDir.name == "mods" && parent.name == ".content") {
            File(parent, "mod_support")
        } else {
            parent
        }
    return MissionZipExtractionStore(supportDir)
}

internal fun missionZipLaunchStageBytes(entries: List<ArchiveFileEntry>): Long =
    ImportStorageGuard.archiveEntryBytes(entries.filterNot { it.isDirectory }.map { it.sizeBytes })

private fun isMissionSetConstituent(
    scan: MissionZip.ScanResult,
    path: String,
): Boolean =
    scan.missionSets.any { missionSet ->
        missionSet.constituents.any { it.path.equals(path, ignoreCase = true) }
    }

private fun isLaunchMissionSetConstituent(
    scan: MissionZip.ScanResult,
    path: String,
): Boolean =
    scan.effectiveMissionSets.any { missionSet ->
        missionSet.constituents.any { it.path.equals(path, ignoreCase = true) }
    }

internal fun stagedRelativePath(
    scan: MissionZip.ScanResult,
    path: String,
): String {
    val normalized = path.replace('\\', '/').trim('/')
    if (normalized.startsWith("$MISSION_ZIP_GENERATED_MISSION_DIR/", ignoreCase = true)) return normalized
    if (isLaunchMissionSetConstituent(scan, normalized)) return "$MISSION_ZIP_GENERATED_MISSION_DIR/$normalized"
    return normalized
}

internal fun safeMissionZipDirName(filename: String): String = filename.replace(Regex("[^a-zA-Z0-9._-]"), "_")

internal data class MissionFileSourceLayout(
    val root: File,
    val prefix: String,
) {
    fun relativeToRoot(path: String): String = if (prefix.isEmpty()) path else path.removePrefix(prefix)
}

internal fun MissionZipExtractionRecord.missionFileSourceLayout(
    descriptor: String,
    companions: List<String>,
): MissionFileSourceLayout {
    val stem = descriptor.substringAfterLast('/').substringBeforeLast('.')
    val modPrefix = "mods/$stem/"
    if (files.any { it.relativePath.startsWith(modPrefix, ignoreCase = true) }) {
        return MissionFileSourceLayout(rootDir, "")
    }
    val dirs =
        (companions + descriptor)
            .map { it.replace('\\', '/').trim('/').substringBeforeLast('/', "") }
            .distinctBy { it.lowercase(Locale.US) }
    if (dirs.size != 1 || dirs.single().isBlank()) return MissionFileSourceLayout(rootDir, "")
    val prefix = "${dirs.single().trim('/')}/"
    val root = File(rootDir, prefix.replace('/', File.separatorChar))
    return if (root.isDirectory) MissionFileSourceLayout(root, prefix) else MissionFileSourceLayout(rootDir, "")
}

private data class MissionZipPlannedEntry(
    val archiveEntry: ArchiveFileEntry,
    val entryPath: String,
    val relativePath: String,
)

private data class MissionZipExtractionPlan(
    val files: List<MissionZipPlannedEntry>,
    val generatedSongListSource: MissionZipPlannedEntry?,
)

private fun isGeneratedD2xxlCachePath(path: String): Boolean =
    path.substringBefore('/').equals("cache", ignoreCase = true)

private fun isD2xxlMissionModSongList(
    scan: MissionZip.ScanResult,
    path: String,
): Boolean {
    val parts = path.split('/')
    if (parts.size != 3 ||
        !parts[0].equals("mods", ignoreCase = true) ||
        !parts[2].equals("descent.sng", ignoreCase = true)
    ) {
        return false
    }
    return scan.missionSets.any { missionSet ->
        missionSet.mission.path
            .substringAfterLast('/')
            .substringBeforeLast('.')
            .equals(parts[1], ignoreCase = true)
    }
}

private fun missionZipExtractionPlan(
    entries: List<ArchiveFileEntry>,
    scan: MissionZip.ScanResult,
): MissionZipExtractionPlan {
    val candidates =
        entries.mapNotNull { entry ->
            val entryPath = normalizeArchivePath(entry.path)
            if (entryPath.isBlank()) return@mapNotNull null
            if (isGeneratedD2xxlCachePath(entryPath) && !isMissionSetConstituent(scan, entryPath)) {
                return@mapNotNull null
            }
            MissionZipPlannedEntry(entry, entryPath, stagedRelativePath(scan, entryPath))
        }
    val songLists =
        candidates.filter { candidate ->
            !candidate.archiveEntry.isDirectory &&
                launcherExtensionOf(candidate.entryPath) == "sng" &&
                (
                    (
                        '/' !in candidate.entryPath &&
                            candidate.entryPath.lowercase(Locale.US) !in MISSION_ZIP_SONG_LIST_FILES
                    ) || isD2xxlMissionModSongList(scan, candidate.entryPath)
                )
        }
    val engineSongListExists =
        candidates.any { candidate ->
            !candidate.archiveEntry.isDirectory &&
                '/' !in candidate.entryPath &&
                candidate.entryPath.lowercase(Locale.US) in MISSION_ZIP_SONG_LIST_FILES
        }
    val generatedSongListSource = songLists.singleOrNull().takeIf { !engineSongListExists }
    val generatedRelativePath = "descent.sng"
    val projections =
        candidates.map { candidate ->
            ArchiveOutputProjection(
                sourcePath = candidate.entryPath,
                relativePath = candidate.relativePath,
                isDirectory = candidate.archiveEntry.isDirectory,
            )
        } +
            listOfNotNull(
                generatedSongListSource?.let {
                    ArchiveOutputProjection("<generated descent.sng>", generatedRelativePath, false)
                },
            )
    val validated = validateArchiveOutputProjections(projections, "mission archive")
    return MissionZipExtractionPlan(
        files =
            candidates
                .zip(validated.take(candidates.size))
                .filterNot { it.first.archiveEntry.isDirectory }
                .map { (candidate, output) -> candidate.copy(relativePath = output.relativePath) },
        generatedSongListSource =
            generatedSongListSource?.let { source ->
                val index = candidates.indexOf(source)
                source.copy(relativePath = validated[index].relativePath)
            },
    )
}

internal fun extractZipToRoot(
    modFile: File,
    targetRoot: File,
    scan: MissionZip.ScanResult,
    onProgress: (Long, Long, String) -> Unit = { _, _, _ -> },
): List<MissionZipExtractedFile> {
    val stageRoot = targetRoot.canonicalFile
    val extractedFiles = mutableListOf<MissionZipExtractedFile>()
    var totalBytes = 0L
    var extractedBytes = 0L
    var lastReportedBytes = -1024L * 1024L
    var lastSpaceCheckBytes = 0L
    val extractionBudget = ExtractionBudget()

    fun report(
        path: String,
        force: Boolean = false,
    ) {
        if (force || extractedBytes - lastReportedBytes >= 1024L * 1024L || extractedBytes >= totalBytes) {
            lastReportedBytes = extractedBytes
            onProgress(extractedBytes.coerceAtMost(totalBytes), totalBytes, path)
        }
    }
    ArchiveFiles.open(modFile).use { archive ->
        val plan = missionZipExtractionPlan(archive.entries, scan)
        if (stageRoot.exists()) stageRoot.deleteRecursively()
        stageRoot.mkdirs()
        plan.files.forEach { planned ->
            val entry = planned.archiveEntry
            extractionBudget.registerEntry(
                entry.sizeBytes,
                entry.compressedSizeBytes ?: 0,
                entry.path,
            )
        }
        totalBytes = missionZipLaunchStageBytes(plan.files.map { it.archiveEntry })
        report("", force = true)
        ImportStorageGuard.requireFreeSpace(
            stageRoot,
            totalBytes,
            "extract ${modFile.name}",
        )
        for (planned in plan.files) {
            val entry = planned.archiveEntry
            val normalized = planned.entryPath
            val relativePath = planned.relativePath
            val output =
                File(
                    stageRoot,
                    relativePath.replace('/', File.separatorChar),
                ).canonicalFile
            if (!output.path.startsWith(stageRoot.path + File.separator)) continue
            output.parentFile?.mkdirs()
            archive.openInputStream(entry).use { input ->
                FileOutputStream(output).use { outputStream ->
                    input.copyToBounded(
                        output = outputStream,
                        budget = extractionBudget,
                        compressedSize = entry.compressedSizeBytes ?: -1,
                        label = normalized,
                    ) { count ->
                        extractedBytes += count.toLong()
                        if (extractedBytes - lastSpaceCheckBytes >= 8L * 1024L * 1024L) {
                            ImportStorageGuard.requireFreeSpace(stageRoot, 0, "extract ${modFile.name}")
                            lastSpaceCheckBytes = extractedBytes
                        }
                        report(normalized)
                    }
                }
            }
            report(normalized, force = true)
            extractedFiles +=
                MissionZipExtractedFile(
                    entryPath = normalized,
                    relativePath = relativePath,
                    sizeBytes = output.length(),
                    archiveModifiedDate = entry.modifiedDate.orEmpty(),
                )
        }
        plan.generatedSongListSource?.let { generatedSource ->
            val source = File(stageRoot, generatedSource.relativePath.replace('/', File.separatorChar))
            val relativePath = "descent.sng"
            val target = File(stageRoot, relativePath.replace('/', File.separatorChar))
            ImportStorageGuard.requireFreeSpace(target.parentFile ?: target, source.length(), "extract descent.sng")
            target.parentFile?.mkdirs()
            extractionBudget.registerEntry(source.length(), source.length(), relativePath)
            source.inputStream().use { input ->
                FileOutputStream(target).use { output ->
                    input.copyToBounded(output, extractionBudget, source.length(), relativePath)
                }
            }
            extractedFiles +=
                MissionZipExtractedFile(
                    entryPath = "",
                    relativePath = relativePath,
                    sizeBytes = target.length(),
                    sourceEntryPath = generatedSource.entryPath,
                )
        }
    }
    onProgress(totalBytes, totalBytes, "")
    return extractedFiles
}
