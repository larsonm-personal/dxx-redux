package com.dxxredux.app

import android.content.Context
import android.net.Uri
import android.os.CancellationSignal
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import android.util.Log
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import org.apache.commons.compress.archivers.sevenz.SevenZFile
import java.io.Closeable
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.util.Locale
import java.util.concurrent.atomic.AtomicBoolean

internal data class FoundFile(
    val name: String,
    val uri: Uri,
)

internal data class ExtractedFile(
    val name: String,
    val tmpFile: File,
    val sha256: String,
    val sizeBytes: Long,
)

internal data class DirectoryImportScanResult(
    val uris: List<Uri>,
    val scannedFileCount: Int,
    val skippedUnknownFileCount: Int,
)

internal data class ZipExtractionResult(
    val files: List<ExtractedFile>,
    val hadAudioFiles: Boolean,
    val error: String? = null,
)

internal fun cleanupZipExtractionAttempt(paths: List<File>) {
    paths.asReversed().forEach { it.deleteRecursively() }
}

internal fun ambiguousLogicalImportName(paths: Collection<String>): String? =
    paths
        .groupBy { path -> path.substringAfterLast('/').substringAfterLast('\\').lowercase(Locale.ROOT) }
        .toSortedMap()
        .entries
        .firstOrNull { it.value.size > 1 }
        ?.key

internal fun archiveGameFilename(path: String): String =
    portableGameFilenameIdentity(path.substringAfterLast('/').substringAfterLast('\\'))

internal fun selectSevenZGameEntries(
    entries: Iterable<org.apache.commons.compress.archivers.sevenz.SevenZArchiveEntry>,
    wantedFiles: Set<String>,
): List<org.apache.commons.compress.archivers.sevenz.SevenZArchiveEntry> {
    val scope = wantedFiles
    val selected = entries.filter { !it.isDirectory && archiveGameFilename(it.name) in scope }
    val collision = ambiguousLogicalImportName(selected.map { it.name })
    require(collision == null) { "Archive has colliding game-file outputs for $collision" }
    return selected
}

internal fun isDirectGameDataImportName(
    name: String,
    allGameFileNames: Set<String> = ALL_GAME_FILENAMES,
): Boolean =
    AndroidGameFileExtensions.hasGameExtension(name) ||
        name.lowercase(Locale.ROOT) in allGameFileNames

internal suspend fun scanTreeForImportUris(
    context: Context,
    treeUri: Uri,
): DirectoryImportScanResult {
    val rootDocumentId = DocumentsContract.getTreeDocumentId(treeUri)
    val traversal =
        withTimeoutOrNull(IMPORT_TREE_SCAN_TIMEOUT_MS) {
            traverseImportTree(rootDocumentId, ALL_GAME_FILENAMES) { parentId, remainingRowBudget ->
                queryImportTreeRows(context, treeUri, parentId, remainingRowBudget)
            }
        }
            ?: throw ImportTreeScanException(
                "selected folder scan exceeded ${IMPORT_TREE_SCAN_TIMEOUT_MS / 1000} seconds",
            )
    return DirectoryImportScanResult(
        uris = traversal.importableDocumentIds.map { DocumentsContract.buildDocumentUriUsingTree(treeUri, it) },
        scannedFileCount = traversal.scannedFileCount,
        skippedUnknownFileCount = traversal.skippedUnknownFileCount,
    )
}

private suspend fun queryImportTreeRows(
    context: Context,
    treeUri: Uri,
    parentDocumentId: String,
    remainingRowBudget: Int,
): List<ImportTreeRow> =
    coroutineScope {
        val cancellationSignal = CancellationSignal()
        val queryTimedOut = AtomicBoolean(false)
        val cancellationTask =
            launch(Dispatchers.Default) {
                try {
                    delay(IMPORT_TREE_QUERY_TIMEOUT_MS)
                    queryTimedOut.set(true)
                } finally {
                    cancellationSignal.cancel()
                }
            }
        try {
            val childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, parentDocumentId)
            val cursor =
                context.contentResolver.query(
                    childrenUri,
                    arrayOf(
                        DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                        DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                        DocumentsContract.Document.COLUMN_MIME_TYPE,
                    ),
                    null,
                    null,
                    null,
                    cancellationSignal,
                ) ?: return@coroutineScope emptyList()
            val rows = mutableListOf<ImportTreeRow>()
            cursor.use {
                while (it.moveToNext()) {
                    currentCoroutineContext().ensureActive()
                    if (rows.size >= remainingRowBudget) {
                        throw ImportTreeScanException(
                            "selected folder exceeds the $MAX_IMPORT_TREE_ROWS-row scan limit",
                        )
                    }
                    val documentId =
                        it.getString(0)
                            ?: throw ImportTreeScanException("provider returned a null document ID")
                    rows.add(
                        ImportTreeRow(
                            documentId = documentId,
                            displayName = it.getString(1),
                            mimeType = it.getString(2) ?: "",
                        ),
                    )
                }
            }
            cancellationTask.cancelAndJoin()
            if (queryTimedOut.get()) {
                throw ImportTreeScanException("provider query exceeded ${IMPORT_TREE_QUERY_TIMEOUT_MS / 1000} seconds")
            }
            rows
        } catch (e: Exception) {
            currentCoroutineContext().ensureActive()
            if (queryTimedOut.get()) {
                throw ImportTreeScanException("provider query exceeded ${IMPORT_TREE_QUERY_TIMEOUT_MS / 1000} seconds")
            }
            throw e
        } finally {
            cancellationTask.cancelAndJoin()
        }
    }

internal fun importFile(
    context: Context,
    source: FoundFile,
    destDir: File,
    onProgress: (LauncherCopyProgress) -> Unit = {},
): Boolean =
    try {
        val canonicalName = requireSafeProviderDisplayName(source.name).lowercase(Locale.ROOT)
        val actualDestDir =
            if (canonicalName.endsWith(".dem")) {
                File(destDir, "demos").also { it.mkdirs() }
            } else {
                destDir
            }
        val destFile = File(actualDestDir, canonicalName)
        ImportStorageGuard.requireFreeSpace(
            actualDestDir,
            ImportStorageGuard.queryUriSizeBytes(context.contentResolver, source.uri) ?: 0L,
            "import ${source.name}",
        )
        LauncherFileCopy.copyUriToFile(
            context,
            source.uri,
            destFile,
            source.name,
            maxBytes = ExtractionLimits.MAX_TOTAL_BYTES,
            onProgress = onProgress,
        )
        Log.i("DXX-Setup", "Imported ${source.name} -> $canonicalName (${destFile.length()} bytes)")
        true
    } catch (e: InsufficientStorageException) {
        Log.e("DXX-Setup", "Not enough space to import ${source.name}", e)
        ImportStorageGuard.recordFailure(context.filesDir, "Import failed for ${source.name}", e)
        false
    } catch (e: Exception) {
        Log.e("DXX-Setup", "Failed to import ${source.name}", e)
        ImportStorageGuard.recordFailure(context.filesDir, "Import failed for ${source.name}", e)
        false
    }

internal fun getDisplayName(
    context: Context,
    uri: Uri,
): String? =
    try {
        context.contentResolver
            .query(
                uri,
                arrayOf(OpenableColumns.DISPLAY_NAME),
                null,
                null,
                null,
            )?.use { cursor ->
                if (cursor.moveToFirst()) cursor.getString(0) else null
            }
    } catch (e: Exception) {
        null
    }

internal suspend fun extractZipContents(
    context: Context,
    zipUri: Uri,
    tmpDir: File,
    budget: ExtractionBudget,
    archiveName: String? = null,
    wantedFiles: Set<String> = ALL_GAME_FILENAMES,
    onProgress: suspend (String, Long, Long) -> Unit,
): ZipExtractionResult =
    kotlinx.coroutines.withContext(Dispatchers.IO) {
        tmpDir.mkdirs()
        val results = mutableListOf<ExtractedFile>()
        val sowFiles = mutableMapOf<String, File>()
        val attemptPaths = mutableListOf<File>()
        val logicalSources = mutableMapOf<String, String>()
        var foundAudio = false
        val audioExts = setOf("mp3", "ogg", "flac")
        val demoPackage =
            archiveName
                ?.takeIf {
                    wantedFiles == ALL_GAME_FILENAMES
                }?.let { DemoInstallerPackages.matchByName(it) }
        val expectedDemoFiles = demoPackage?.expectedFiles?.toSet()

        fun shouldKeepGameFile(name: String): Boolean =
            if (expectedDemoFiles != null) {
                name in expectedDemoFiles
            } else {
                name in wantedFiles
            }

        fun failure(message: String?): ZipExtractionResult {
            cleanupZipExtractionAttempt(attemptPaths)
            results.clear()
            sowFiles.clear()
            return ZipExtractionResult(emptyList(), foundAudio, message)
        }
        try {
            val extractionContext = currentCoroutineContext()
            context.contentResolver.openInputStream(zipUri)?.use { raw ->
                withStagedZip(raw) { zis, _ ->
                    var entry = zis.nextEntry
                    while (entry != null) {
                        extractionContext.ensureActive()
                        val name = archiveGameFilename(entry.name)
                        budget.registerEntry(entry.size, entry.compressedSize, entry.name)
                        if (wantedFiles == ALL_GAME_FILENAMES && !entry.isDirectory && !foundAudio) {
                            val ext = name.substringAfterLast('.', "")
                            if (ext in audioExts) foundAudio = true
                        }
                        if (!entry.isDirectory &&
                            (shouldKeepGameFile(name) || (wantedFiles == ALL_GAME_FILENAMES && name.endsWith(".sow")))
                        ) {
                            if (shouldKeepGameFile(name)) {
                                val prior = logicalSources.putIfAbsent(name, entry.name)
                                if (prior != null) {
                                    return@withContext failure(
                                        "Archive has colliding game-file outputs for $name: $prior, ${entry.name}",
                                    )
                                }
                            }
                            val totalBytes = entry.size.takeIf { it > 0L } ?: 0L
                            kotlinx.coroutines.withContext(Dispatchers.Main) {
                                onProgress(name, 0L, totalBytes)
                            }
                            ImportStorageGuard.requireFreeSpace(
                                tmpDir,
                                totalBytes,
                                "extract $name",
                            )
                            val tmpFile = AtomicFilePublication.uniqueSibling(File(tmpDir, name), "entry")
                            attemptPaths.add(tmpFile)
                            val digest = java.security.MessageDigest.getInstance("SHA-256")
                            var size = 0L
                            var lastReported = 0L
                            var complete = false
                            try {
                                FileOutputStream(tmpFile).use { out ->
                                    val buf = ByteArray(8192)
                                    while (true) {
                                        extractionContext.ensureActive()
                                        val n = zis.read(buf)
                                        if (n < 0) break
                                        if (n == 0) continue
                                        budget.accountActual(n, size + n, entry.compressedSize, entry.name)
                                        out.write(buf, 0, n)
                                        digest.update(buf, 0, n)
                                        size += n
                                        if (size - lastReported >= 1024L * 1024L || size == totalBytes) {
                                            lastReported = size
                                            kotlinx.coroutines.withContext(Dispatchers.Main) {
                                                onProgress(name, size, totalBytes)
                                            }
                                        }
                                    }
                                    budget.accountActual(0, size, entry.compressedSize, entry.name)
                                    if (totalBytes > 0L && size != totalBytes) {
                                        throw java.io.IOException(
                                            "Incomplete archive entry $name: expected $totalBytes bytes, received $size",
                                        )
                                    }
                                    out.flush()
                                    out.fd.sync()
                                }
                                kotlinx.coroutines.withContext(Dispatchers.Main) {
                                    onProgress(name, size, totalBytes)
                                }
                                val sha256 = digest.digest().joinToString("") { "%02x".format(it) }
                                if (name.endsWith(".sow")) {
                                    if (sowFiles.putIfAbsent(name, tmpFile) != null) {
                                        return@withContext failure("Archive has duplicate SOW volume $name")
                                    }
                                    Log.i("DXX-Setup", "Extracted SOW from archive: $name ($size bytes)")
                                } else {
                                    results.add(ExtractedFile(name, tmpFile, sha256, size))
                                    Log.i(
                                        "DXX-Setup",
                                        "Extracted from ZIP: $name ($size bytes, sha256=${sha256.take(16)}...)",
                                    )
                                }
                                complete = true
                            } finally {
                                if (!complete) tmpFile.delete()
                            }
                        }
                        zis.closeEntry()
                        entry = zis.nextEntry
                    }
                }
            }
            if (sowFiles.isNotEmpty()) {
                val sowOutputDir = AtomicFilePublication.uniqueSibling(File(tmpDir, "sow-output"), "directory")
                if (!sowOutputDir.mkdirs()) return@withContext failure("Could not stage SOW output")
                attemptPaths.add(sowOutputDir)
                val sowAttempt = budget.newDiscExtractionAttempt()
                val count =
                    DiscImportBridge.extractSowArchives(
                        sowFiles.values.map { it.absolutePath },
                        sowOutputDir.absolutePath,
                        object : DiscImportBridge.ExtractProgress {
                            override fun onProgress(
                                currentFile: String,
                                bytesDone: Long,
                                bytesTotal: Long,
                            ): Int = if (extractionContext.isActive) 0 else 1
                        },
                        attempt = sowAttempt,
                    )
                extractionContext.ensureActive()
                if (count <
                    0
                ) {
                    return@withContext failure("SOW volume assembly failed: incomplete or conflicting installer")
                }
                budget.acceptDiscExtractionAttempt(sowAttempt)
                Log.i("DXX-Setup", "Assembled $count entries from ${sowFiles.keys.joinToString()}")
                val extractedFiles = sowOutputDir.listFiles()?.filter { it.isFile } ?: emptyList()
                for (file in extractedFiles.sortedBy { it.name.lowercase(Locale.ROOT) }) {
                    val lowerName = file.name.lowercase(Locale.ROOT)
                    if (!shouldKeepGameFile(lowerName) || file.length() <= 1L) continue
                    val prior = logicalSources.putIfAbsent(lowerName, "SOW:${file.name}")
                    if (prior != null) {
                        return@withContext failure("Nested SOW has colliding game-file output $lowerName with $prior")
                    }
                    val sha256 = AssetManifest.computeSha256(file) ?: throw IOException("Could not hash $lowerName")
                    results.add(ExtractedFile(lowerName, file, sha256, file.length()))
                    Log.i("DXX-Setup", "Extracted from nested SOW: $lowerName (${file.length()} bytes, sha256=$sha256)")
                }
            }
            val selectedNames = wantedFiles
            if (selectedNames != wantedFiles) {
                results.filter { it.name !in selectedNames }.forEach { it.tmpFile.delete() }
                results.removeAll { it.name !in selectedNames }
                foundAudio = false
            }
            val missing = expectedDemoFiles.orEmpty() - results.map { it.name }.toSet()
            if (missing.isNotEmpty()) {
                return@withContext failure(
                    "Installer is missing required files: ${missing.joinToString()}",
                )
            }
        } catch (e: CancellationException) {
            failure("ZIP extraction cancelled")
            throw e
        } catch (e: InsufficientStorageException) {
            Log.e("DXX-Setup", "ZIP extraction ran out of space", e)
            ImportStorageGuard.recordFailure(context.filesDir, "ZIP extraction failed", e)
            return@withContext failure(e.message)
        } catch (e: Exception) {
            Log.e("DXX-Setup", "ZIP extraction failed", e)
            ImportStorageGuard.recordFailure(context.filesDir, "ZIP extraction failed", e)
            return@withContext failure("ZIP extraction failed: ${e.message}")
        }
        ZipExtractionResult(results, foundAudio)
    }

internal suspend fun matchDemoInstallerPackage(
    context: Context,
    filename: String,
    uri: Uri,
): DemoInstallerPackages.PackageInfo? {
    DemoInstallerPackages.matchByName(filename)?.let { return it }
    val lowerName = filename.lowercase(Locale.ROOT)
    if (!lowerName.endsWith(".zip") &&
        !lowerName.endsWith(".exe") &&
        !lowerName.endsWith(".sit") &&
        !lowerName.endsWith(".hqx")
    ) {
        return null
    }
    val sha256 = computeContentSha256(context, uri) ?: return null
    val matched = DemoInstallerPackages.matchBySha256(sha256) ?: return null
    Log.i("DXX-Setup", "Matched demo installer by hash: $filename -> ${matched.filename}")
    return matched
}

private suspend fun computeContentSha256(
    context: Context,
    uri: Uri,
): String? =
    withContext(Dispatchers.IO) {
        try {
            val digest = java.security.MessageDigest.getInstance("SHA-256")
            val buffer = ByteArray(8192)
            context.contentResolver.openInputStream(uri)?.use { input ->
                while (true) {
                    val n = input.read(buffer)
                    if (n <= 0) break
                    digest.update(buffer, 0, n)
                }
            } ?: return@withContext null
            digest.digest().joinToString("") { "%02x".format(it) }
        } catch (e: Exception) {
            Log.w("DXX-Setup", "Failed to hash picked archive $uri", e)
            null
        }
    }

internal suspend fun extractStuffitContents(
    context: Context,
    archiveUri: Uri,
    tmpDir: File,
    archiveName: String? = null,
    onProgress: suspend (String, Long, Long) -> Unit,
): ZipExtractionResult =
    kotlinx.coroutines.withContext(Dispatchers.IO) {
        tmpDir.mkdirs()
        val safeName =
            (archiveName ?: "archive")
                .lowercase(Locale.ROOT)
                .replace(Regex("[^a-z0-9._-]"), "_")
        val workDir = File(tmpDir, ".sit_$safeName")
        if (workDir.exists()) workDir.deleteRecursively()
        workDir.mkdirs()
        val tmpArchive = File(workDir, ".tmp_sit_import")
        val results = mutableListOf<ExtractedFile>()
        val isBinHex = archiveName?.lowercase(Locale.ROOT)?.endsWith(".hqx") == true
        val expectedDemoFiles =
            archiveName
                ?.let { DemoInstallerPackages.matchByName(it) }
                ?.expectedFiles
                ?.toSet()

        fun shouldKeepGameFile(name: String): Boolean =
            if (expectedDemoFiles != null) {
                name in expectedDemoFiles
            } else {
                name in ALL_GAME_FILENAMES
            }

        try {
            ImportStorageGuard.requireFreeSpace(
                workDir,
                ImportStorageGuard.queryUriSizeBytes(context.contentResolver, archiveUri) ?: 0L,
                "stage StuffIt archive",
            )
            if (isBinHex) {
                val total = ImportStorageGuard.queryUriSizeBytes(context.contentResolver, archiveUri) ?: 0L
                kotlinx.coroutines.withContext(Dispatchers.Main) {
                    onProgress("Decoding BinHex archive", 0L, total)
                }
                context.contentResolver.openInputStream(archiveUri)?.use { input ->
                    BinHexDecoder.decodeDataFork(input, tmpArchive)
                } ?: return@withContext ZipExtractionResult(results, false, "Unable to open BinHex archive")
                kotlinx.coroutines.withContext(Dispatchers.Main) {
                    onProgress("Decoding BinHex archive", total, total)
                }
            } else {
                copyUriToFileWithProgress(context, archiveUri, tmpArchive) { copied, total ->
                    kotlinx.coroutines.withContext(Dispatchers.Main) {
                        onProgress("Copying archive", copied, total)
                    }
                }
            }
            kotlinx.coroutines.withContext(Dispatchers.Main) {
                onProgress("Extracting StuffIt archive", 0L, tmpArchive.length())
            }
            val count = DiscImportBridge.extractStuffitFiles(tmpArchive.absolutePath, workDir.absolutePath, null)
            if (count < 0) {
                return@withContext ZipExtractionResult(results, false, "StuffIt extraction failed")
            }
            kotlinx.coroutines.withContext(Dispatchers.Main) {
                onProgress("Extracting StuffIt archive", tmpArchive.length(), tmpArchive.length())
            }
            val extractedFiles = workDir.listFiles()?.filter { it.isFile } ?: emptyList()
            for (file in extractedFiles.sortedBy { it.name.lowercase(Locale.ROOT) }) {
                val lowerName = file.name.lowercase(Locale.ROOT)
                if (!shouldKeepGameFile(lowerName) || file.length() <= 1L) continue
                val sha256 = AssetManifest.computeSha256(file)
                if (sha256 != null) {
                    results.add(ExtractedFile(lowerName, file, sha256, file.length()))
                    Log.i(
                        "DXX-Setup",
                        "Extracted from StuffIt: $lowerName (${file.length()} bytes, sha256=${sha256.take(16)}...)",
                    )
                }
            }
        } catch (e: InsufficientStorageException) {
            Log.e("DXX-Setup", "StuffIt extraction ran out of space", e)
            ImportStorageGuard.recordFailure(context.filesDir, "StuffIt extraction failed", e)
            return@withContext ZipExtractionResult(results, false, e.message)
        } catch (e: Exception) {
            Log.e("DXX-Setup", "StuffIt extraction failed", e)
            ImportStorageGuard.recordFailure(context.filesDir, "StuffIt extraction failed", e)
            return@withContext ZipExtractionResult(results, false, "StuffIt extraction failed: ${e.message}")
        }
        val missing = expectedDemoFiles.orEmpty() - results.map { it.name }.toSet()
        if (missing.isNotEmpty()) {
            results.forEach { it.tmpFile.delete() }
            return@withContext ZipExtractionResult(
                emptyList(),
                false,
                "Installer is missing required files: ${missing.joinToString()}",
            )
        }
        ZipExtractionResult(results, false)
    }

internal suspend fun extract7zContents(
    context: Context,
    archiveUri: Uri,
    tmpDir: File,
    wantedFiles: Set<String> = ALL_GAME_FILENAMES,
    onProgress: suspend (String, Long, Long) -> Unit,
): ZipExtractionResult =
    kotlinx.coroutines.withContext(Dispatchers.IO) {
        tmpDir.mkdirs()
        val results = mutableListOf<ExtractedFile>()
        val logicalSources = mutableMapOf<String, String>()
        var foundAudio = false
        val audioExts = setOf("mp3", "ogg", "flac")
        val tmpArchive = File(tmpDir, ".tmp_7z_import")
        val attemptFiles = mutableListOf<File>()
        val extractionContext = currentCoroutineContext()
        var succeeded = false
        var directSource: android.os.ParcelFileDescriptor.AutoCloseInputStream? = null
        try {
            // Seekable providers allow header/entry reads without copying the distribution
            directSource =
                try {
                    context.contentResolver.openFileDescriptor(archiveUri, "r")?.let {
                        val stream = android.os.ParcelFileDescriptor.AutoCloseInputStream(it)
                        try {
                            check(stream.channel.size() > 0)
                            stream.channel.position(0)
                            stream
                        } catch (error: Exception) {
                            stream.close()
                            null
                        }
                    }
                } catch (_: Exception) {
                    null
                }
            if (directSource == null) {
                ImportStorageGuard.requireFreeSpace(
                    tmpDir,
                    ImportStorageGuard.queryUriSizeBytes(context.contentResolver, archiveUri) ?: 0L,
                    "stage 7z archive",
                )
                copyUriToFileWithProgress(context, archiveUri, tmpArchive) { copied, total ->
                    kotlinx.coroutines.withContext(Dispatchers.Main) {
                        onProgress("Copying archive", copied, total)
                    }
                }
            }
            val builder = SevenZFile.builder().setMaxMemoryLimitKiB(ExtractionLimits.MAX_SEVEN_Z_DECODER_MEMORY_KIB)
            val reader =
                directSource?.let { builder.setSeekableByteChannel(it.channel).get() }
                    ?: builder.setFile(tmpArchive).get()
            reader.use { szf ->
                val entries = szf.entries.toList()
                val scope = wantedFiles
                val selected = selectSevenZGameEntries(entries, scope).toSet()
                for (entry in entries) {
                    val name = archiveGameFilename(entry.name)
                    if (scope == ALL_GAME_FILENAMES && !entry.isDirectory && !foundAudio) {
                        val ext = name.substringAfterLast('.', "")
                        if (ext in audioExts) foundAudio = true
                    }
                    if (entry in selected) {
                        val prior = logicalSources.putIfAbsent(name, entry.name)
                        if (prior != null) {
                            return@withContext ZipExtractionResult(
                                emptyList(),
                                foundAudio,
                                "Archive has colliding game-file outputs for $name: $prior, ${entry.name}",
                            )
                        }
                        val totalBytes = entry.size.takeIf { it > 0L } ?: 0L
                        kotlinx.coroutines.withContext(Dispatchers.Main) {
                            onProgress(name, 0L, totalBytes)
                        }
                        ImportStorageGuard.requireFreeSpace(
                            tmpDir,
                            totalBytes,
                            "extract $name",
                        )
                        val tmpFile = AtomicFilePublication.uniqueSibling(File(tmpDir, name), "entry")
                        attemptFiles.add(tmpFile)
                        val digest = java.security.MessageDigest.getInstance("SHA-256")
                        var size = 0L
                        var lastReported = 0L
                        szf.getInputStream(entry).use { input ->
                            FileOutputStream(tmpFile).use { out ->
                                val buf = ByteArray(8192)
                                while (true) {
                                    val n = input.read(buf)
                                    extractionContext.ensureActive()
                                    if (n < 0) break
                                    if (n == 0) {
                                        val byte = input.read()
                                        if (byte < 0) break
                                        out.write(byte)
                                        digest.update(byte.toByte())
                                        size++
                                    } else {
                                        out.write(buf, 0, n)
                                        digest.update(buf, 0, n)
                                        size += n
                                    }
                                    if (size - lastReported >= 1024L * 1024L || size == totalBytes) {
                                        lastReported = size
                                        kotlinx.coroutines.withContext(Dispatchers.Main) {
                                            onProgress(name, size, totalBytes)
                                        }
                                    }
                                }
                                if (totalBytes > 0L && size != totalBytes) {
                                    throw java.io.IOException(
                                        "Incomplete archive entry $name: expected $totalBytes bytes, received $size",
                                    )
                                }
                                out.flush()
                                out.fd.sync()
                            }
                        }
                        kotlinx.coroutines.withContext(Dispatchers.Main) {
                            onProgress(name, size, totalBytes)
                        }
                        val sha256 = digest.digest().joinToString("") { "%02x".format(it) }
                        results.add(ExtractedFile(name, tmpFile, sha256, size))
                        Log.i("DXX-Setup", "Extracted from 7z: $name ($size bytes, sha256=${sha256.take(16)}...)")
                    }
                }
            }
            succeeded = true
        } catch (e: CancellationException) {
            throw e
        } catch (e: InsufficientStorageException) {
            Log.e("DXX-Setup", "7z extraction ran out of space", e)
            ImportStorageGuard.recordFailure(context.filesDir, "7z extraction failed", e)
            return@withContext ZipExtractionResult(emptyList(), foundAudio, e.message)
        } catch (e: Exception) {
            Log.e("DXX-Setup", "7z extraction failed", e)
            ImportStorageGuard.recordFailure(context.filesDir, "7z extraction failed", e)
            return@withContext ZipExtractionResult(emptyList(), foundAudio, "7z extraction failed: ${e.message}")
        } finally {
            if (!succeeded) attemptFiles.forEach { it.delete() }
            directSource?.close()
            tmpArchive.delete()
        }
        ZipExtractionResult(results, foundAudio)
    }

internal suspend fun extractRarContents(
    context: Context,
    archiveUri: Uri,
    tmpDir: File,
    onProgress: suspend (String, Long, Long) -> Unit,
): ZipExtractionResult =
    kotlinx.coroutines.withContext(Dispatchers.IO) {
        tmpDir.mkdirs()
        val safeName = "rar_${System.currentTimeMillis()}"
        val workDir = File(tmpDir, ".$safeName")
        if (workDir.exists()) workDir.deleteRecursively()
        workDir.mkdirs()
        val tmpArchive = File(workDir, ".tmp_rar_import")
        val results = mutableListOf<ExtractedFile>()
        var foundAudio = false
        val audioExts = setOf("mp3", "ogg", "flac")
        try {
            ImportStorageGuard.requireFreeSpace(
                workDir,
                ImportStorageGuard.queryUriSizeBytes(context.contentResolver, archiveUri) ?: 0L,
                "stage RAR archive",
            )
            copyUriToFileWithProgress(context, archiveUri, tmpArchive) { copied, total ->
                kotlinx.coroutines.withContext(Dispatchers.Main) {
                    onProgress("Copying archive", copied, total)
                }
            }
            kotlinx.coroutines.withContext(Dispatchers.Main) {
                onProgress("Extracting RAR archive", 0L, tmpArchive.length())
            }
            extractRarArchiveToDirectory(tmpArchive, workDir)
            kotlinx.coroutines.withContext(Dispatchers.Main) {
                onProgress("Extracting RAR archive", tmpArchive.length(), tmpArchive.length())
            }
            val extractedFiles =
                workDir
                    .walkTopDown()
                    .filter { it.isFile && it != tmpArchive }
                    .toList()
            ambiguousLogicalImportName(
                extractedFiles
                    .filter {
                        it.name.lowercase(
                            Locale.ROOT,
                        ) in ALL_GAME_FILENAMES
                    }.map { it.relativeTo(workDir).path },
            )?.let { collision ->
                throw IOException("RAR has colliding game-file outputs for $collision")
            }
            for (file in extractedFiles.sortedBy { it.name.lowercase(Locale.ROOT) }) {
                val lowerName = file.name.lowercase(Locale.ROOT)
                val ext = lowerName.substringAfterLast('.', "")
                if (ext in audioExts) foundAudio = true
                if (lowerName !in ALL_GAME_FILENAMES || file.length() <= 1L) continue
                val sha256 = AssetManifest.computeSha256(file)
                if (sha256 != null) {
                    val staged = AtomicFilePublication.uniqueSibling(File(tmpDir, lowerName), "entry")
                    LauncherFileCopy.copyFileToFile(file, staged, lowerName)
                    results.add(ExtractedFile(lowerName, staged, sha256, staged.length()))
                    Log.i(
                        "DXX-Setup",
                        "Extracted from RAR: $lowerName (${staged.length()} bytes, sha256=${sha256.take(16)}...)",
                    )
                }
            }
        } catch (e: InsufficientStorageException) {
            Log.e("DXX-Setup", "RAR extraction ran out of space", e)
            ImportStorageGuard.recordFailure(context.filesDir, "RAR extraction failed", e)
            return@withContext ZipExtractionResult(results, foundAudio, e.message)
        } catch (e: Exception) {
            Log.e("DXX-Setup", "RAR extraction failed", e)
            ImportStorageGuard.recordFailure(context.filesDir, "RAR extraction failed", e)
            return@withContext ZipExtractionResult(results, foundAudio, "RAR extraction failed: ${e.message}")
        } finally {
            workDir.deleteRecursively()
        }
        ZipExtractionResult(results, foundAudio)
    }

// A picker result can stay on screen while a second installer is working
internal class ImportWorkspace(
    filesDir: File,
) : Closeable {
    private val root = File(filesDir, "tmp")
    private var folder: File? = null
    private var closed = false

    // A seekable installer can use the provider directly and never needs a directory
    val directory: File
        get() =
            synchronized(active) {
                if (closed) throw CancellationException("Import already closed")
                folder ?: OwnedCacheDirectories.create(root).also {
                    folder = it
                    active.add(it)
                }
            }

    override fun close() {
        val owned =
            synchronized(active) {
                closed = true
                val dir = folder ?: return
                folder = null
                active.remove(dir)
                dir
            }
        OwnedCacheDirectories.delete(root, owned)
    }

    companion object {
        private val active = mutableSetOf<File>()

        fun cleanStale(filesDir: File): List<String> {
            val stale =
                synchronized(active) {
                    File(filesDir, "tmp").listFiles().orEmpty().filterNot { it in active }
                }
            // Include loose files left by older launcher versions
            return stale.filter { it.deleteRecursively() }.map { it.name }
        }
    }
}

internal data class PreparedArchiveImport(
    val workspace: ImportWorkspace,
    val files: List<ExtractedFile>,
    val packageName: String?,
    val audioUris: List<Uri>,
    val errors: List<String>,
)

internal suspend fun prepareArchiveImport(
    context: Context,
    archives: List<Pair<String, Uri>>,
    workspace: ImportWorkspace,
    onProgress: (LauncherCopyProgress) -> Unit,
): PreparedArchiveImport {
    val allExtracted = mutableListOf<ExtractedFile>()
    val zipExtractionBudget = ExtractionBudget()
    var anyAudio = false
    val archiveErrors = mutableListOf<String>()
    for ((arcName, arcUri) in archives) {
        currentCoroutineContext().ensureActive()
        val archiveDir = OwnedCacheDirectories.create(workspace.directory)
        val arcLower = portableGameFilenameIdentity(arcName)
        val progress: suspend (String, Long, Long) -> Unit = { name, copied, total ->
            currentCoroutineContext().ensureActive()
            onProgress(LauncherCopyProgress("$arcName: $name", copied, total))
        }
        val result =
            if (arcLower.endsWith(".7z")) {
                extract7zContents(
                    context,
                    arcUri,
                    archiveDir,
                    ALL_GAME_FILENAMES,
                    onProgress = progress,
                )
            } else if (arcLower.endsWith(".rar")) {
                extractRarContents(context, arcUri, archiveDir, progress)
            } else if (arcLower.endsWith(".sit") || arcLower.endsWith(".hqx")) {
                extractStuffitContents(
                    context,
                    arcUri,
                    archiveDir,
                    archiveName = arcName,
                    onProgress = progress,
                )
            } else {
                extractZipContents(
                    context,
                    arcUri,
                    archiveDir,
                    budget = zipExtractionBudget,
                    archiveName = arcName,
                    wantedFiles = ALL_GAME_FILENAMES,
                    onProgress = progress,
                )
            }
        allExtracted.addAll(result.files)
        if (result.hadAudioFiles) anyAudio = true
        if (result.error != null) archiveErrors.add("$arcName: ${result.error}")
    }
    ambiguousLogicalImportName(allExtracted.map { it.name })?.let { collision ->
        allExtracted.clear()
        archiveErrors.add("Selected archives have colliding game-file output $collision")
    }
    return PreparedArchiveImport(
        workspace,
        allExtracted,
        KnownVersions.identifyPackage(allExtracted.associate { it.name to it.sha256 }),
        if (anyAudio) archives.map { it.second } else emptyList(),
        archiveErrors,
    )
}

internal suspend fun copyUriToFileWithProgress(
    context: Context,
    uri: Uri,
    dest: File,
    onProgress: suspend (Long, Long) -> Unit = { _, _ -> },
) {
    val totalBytes = ImportStorageGuard.queryUriSizeBytes(context.contentResolver, uri) ?: 0L
    ImportStorageGuard.requireFreeSpace(dest.parentFile ?: dest, totalBytes, dest.name)
    dest.parentFile?.mkdirs()
    val temporary = AtomicFilePublication.uniqueSibling(dest, "copy")
    var copiedBytes = 0L
    var lastReported = 0L
    onProgress(0L, totalBytes)
    try {
        context.contentResolver.openInputStream(uri)?.use { input ->
            FileOutputStream(temporary).use { output ->
                val buffer = ByteArray(64 * 1024)
                while (true) {
                    val n = input.read(buffer)
                    if (n < 0) break
                    if (n == 0) {
                        val byte = input.read()
                        if (byte < 0) break
                        output.write(byte)
                        copiedBytes++
                    } else {
                        output.write(buffer, 0, n)
                        copiedBytes += n.toLong()
                    }
                    if (copiedBytes - lastReported >= 1024L * 1024L || copiedBytes == totalBytes) {
                        lastReported = copiedBytes
                        onProgress(copiedBytes, totalBytes)
                    }
                }
                if (totalBytes > 0L && copiedBytes != totalBytes) {
                    throw java.io.IOException(
                        "Incomplete copy of ${dest.name}: expected $totalBytes bytes, received $copiedBytes",
                    )
                }
                output.flush()
                output.fd.sync()
            }
        } ?: throw java.io.IOException("Could not open selected file")
        AtomicFilePublication.publishFile(temporary, dest)
        onProgress(copiedBytes, totalBytes)
    } finally {
        temporary.delete()
    }
}

/** Downloaded demos use this same extraction and publication path in device tests */
internal suspend fun installDemoArchive(
    context: Context,
    archive: File,
    archiveName: String,
    tmpDir: File,
    setDir: File,
): Int =
    kotlinx.coroutines.withContext(Dispatchers.IO) {
        val uri = Uri.fromFile(archive)
        val result =
            if (archiveName.endsWith(".sit", true) || archiveName.endsWith(".hqx", true)) {
                extractStuffitContents(context, uri, tmpDir, archiveName) { _, _, _ -> }
            } else {
                extractZipContents(context, uri, tmpDir, ExtractionBudget(), archiveName) { _, _, _ -> }
            }
        check(result.error == null) { result.error ?: "Extraction failed" }
        check(result.files.isNotEmpty()) { "No game files found in installer" }
        val missing =
            DemoInstallerPackages.matchByName(archiveName)?.expectedFiles.orEmpty() -
                result.files.map { it.name }.toSet()
        check(missing.isEmpty()) { "Installer is missing required files: ${missing.joinToString()}" }
        val publication = AtomicFilePublication.uniqueSibling(File(tmpDir, "demo-publication"), "directory")
        check(publication.mkdirs()) { "Could not stage demo publication" }
        try {
            val oldManifest = File(setDir, "assets.json")
            if (oldManifest.isFile) LauncherFileCopy.copyFileToFile(oldManifest, File(publication, "assets.json"))
            val manifest = AssetManifest(publication)
            for (file in result.files) {
                LauncherFileCopy.copyFileToFile(file.tmpFile, File(publication, file.name), file.name)
                manifest.upsert(file.name, file.sha256, file.sizeBytes)
            }
            publishStagedArchiveFiles(publication, setDir)
            result.files.size
        } finally {
            publication.deleteRecursively()
        }
    }
