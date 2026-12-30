package com.dxxredux.app

import android.content.Context
import android.net.Uri
import android.util.Log
import android.widget.Toast
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.util.Locale
import java.util.UUID
import java.util.zip.ZipInputStream

private const val TAG = "DXX-MusicPicker"

private val AUDIO_EXTENSIONS = setOf("mp3", "ogg", "flac")
private val ARCHIVE_EXTENSIONS = setOf("zip", "dxa", "7z")

internal fun isCustomAudioFile(name: String): Boolean = name.substringAfterLast('.').lowercase() in AUDIO_EXTENSIONS

private fun isArchiveFile(name: String): Boolean = name.substringAfterLast('.').lowercase() in ARCHIVE_EXTENSIONS

internal fun createCopiedAudioImportAttemptDir(destDir: File): File {
    val parent = destDir.parentFile ?: throw IOException("Audio set directory has no parent")
    if (!parent.exists() && !parent.mkdirs()) {
        throw IOException("Could not create custom audio directory")
    }
    val attemptDir = File(parent, ".${destDir.name}.import-${UUID.randomUUID()}")
    if (!attemptDir.mkdirs()) {
        throw IOException("Could not create custom audio import directory")
    }
    return attemptDir
}

internal fun findAudioImportCollision(
    destDir: File,
    retainedNames: Collection<String>,
    imported: Collection<String>,
): String? {
    val reserved = mutableSetOf<String>()
    retainedNames.forEach { reserved.add(it.lowercase(Locale.ROOT)) }
    destDir.list()?.forEach { reserved.add(it.lowercase(Locale.ROOT)) }
    for (filename in imported) {
        if (!reserved.add(filename.lowercase(Locale.ROOT))) return filename
    }
    return null
}

internal suspend fun importAudioFiles(
    ctx: Context,
    customMgr: CustomAudioSetManager,
    setName: String,
    uris: List<Uri>,
    targetSetId: String? = null,
    copyToStorage: Boolean = true,
    onProgress: (String, Long, Long) -> Unit = { _, _, _ -> },
): Boolean {
    val setId = targetSetId ?: UUID.randomUUID().toString().take(8)
    val destDir = customMgr.setDir(setId)
    return try {
        withContext(Dispatchers.IO) {
            val report: (LauncherCopyProgress) -> Unit = {
                ensureActive()
                onProgress(it.label, it.bytesDone, it.bytesTotal)
            }
            val attempt = if (copyToStorage) createCopiedAudioImportAttemptDir(destDir) else null
            val imported = mutableListOf<String>()
            val staged = mutableMapOf<String, File>()
            val references = mutableMapOf<String, String>()
            try {
                for ((index, uri) in uris.withIndex()) {
                    ensureActive()
                    try {
                        val name = requireSafeProviderDisplayName(customAudioDisplayName(ctx, uri) ?: continue)
                        if (attempt != null) {
                            // A failed archive must never overwrite a completed track from another URI.
                            val directory = File(attempt, index.toString())
                            val names = stageAudioSource(ctx, uri, name, directory, report)
                            for (track in names) staged[track] = File(directory, track)
                            imported.addAll(names)
                        } else if (isCustomAudioFile(name)) {
                            if (!persistReadPermissionForUri(ctx, uri)) {
                                Log.w(TAG, "Could not persist URI permission for $name")
                            }
                            references[name] = uri.toString()
                            imported.add(name)
                        }
                    } catch (e: CancellationException) {
                        throw e
                    } catch (e: InsufficientStorageException) {
                        throw e
                    } catch (e: Exception) {
                        Log.e(TAG, "Failed to import: $uri", e)
                    }
                }
                if (imported.isEmpty()) {
                    withContext(Dispatchers.Main) {
                        Toast.makeText(ctx, "No audio files found in import", Toast.LENGTH_SHORT).show()
                    }
                    return@withContext false
                }
                val tracks = identifyTracks(ctx, setId, setName, imported, staged, references)
                ensureActive()
                customMgr.importTracks(tracks, append = targetSetId != null, staged = staged)
                Log.i(TAG, "Imported ${imported.size} files into set '$setId'")
                true
            } finally {
                attempt?.deleteRecursively()
            }
        }
    } catch (e: CancellationException) {
        throw e
    } catch (e: InsufficientStorageException) {
        throw e
    } catch (e: Exception) {
        Log.e(TAG, "Could not save custom audio set", e)
        withContext(Dispatchers.Main) {
            Toast.makeText(ctx, e.message ?: "Could not save audio files", Toast.LENGTH_LONG).show()
        }
        false
    }
}

private fun identifyTracks(
    ctx: Context,
    id: String,
    label: String,
    files: List<String>,
    staged: Map<String, File>,
    references: Map<String, String>,
): CustomAudioSetManager.AudioSet {
    val embedded = mutableMapOf<String, String>()
    val names = mutableMapOf<String, String>()
    val confidences = mutableMapOf<String, Float>()
    val numbers = mutableMapOf<String, Int>()
    for ((name, file) in staged) {
        AudioTagMetadataBridge
            .parsePath(file, name.substringAfterLast('.', ""))
            ?.display_name
            .usableTrackName()
            ?.let { embedded[name] = it }
    }
    try {
        FingerprintBridge.ensureDbLoaded(ctx)
        for (file in files) {
            val source = staged[file]
            val match =
                if (source != null) {
                    FingerprintBridge.fingerprintAndMatch(source.absolutePath)
                } else {
                    val uri = references[file]?.let(Uri::parse) ?: continue
                    FingerprintBridge.fingerprintAndMatch(ctx.contentResolver, uri)
                } ?: continue
            names[file] = match.name.usableTrackName() ?: continue
            confidences[file] = match.confidence
            numbers[file] = match.trackNum
        }
    } catch (e: CancellationException) {
        throw e
    } catch (e: Exception) {
        Log.w(TAG, "Fingerprint matching failed (non-fatal)", e)
    }
    return CustomAudioSetManager.AudioSet(
        id = id,
        label = label,
        files = files,
        trackNames = names,
        embeddedTrackNames = embedded,
        trackConfidences = confidences,
        trackNumbers = numbers,
        referencedUris = references,
    )
}

private fun stageAudioSource(
    ctx: Context,
    uri: Uri,
    name: String,
    directory: File,
    report: (LauncherCopyProgress) -> Unit,
): List<String> {
    if (!isArchiveFile(name) && !isCustomAudioFile(name)) return emptyList()
    if (!directory.mkdirs()) throw IOException("Could not create audio staging directory")
    if (isCustomAudioFile(name)) {
        LauncherFileCopy.copyUriToFile(ctx, uri, File(directory, name), name, ExtractionLimits.MAX_ENTRY_BYTES, report)
        return listOf(name)
    }
    if (name.endsWith(".7z", ignoreCase = true)) {
        // SevenZFile requires a seekable file.
        val archive = File(directory, "source.7z")
        try {
            LauncherFileCopy.copyUriToFile(
                ctx,
                uri,
                archive,
                "Copying archive",
                ExtractionLimits.MAX_ZIP_SOURCE_BYTES,
                report,
            )
            return extractSevenZAudio(archive, directory, report)
        } finally {
            archive.delete()
        }
    }
    val input = ctx.contentResolver.openInputStream(uri) ?: throw IOException("Could not read $name")
    return extractZipAudio(input, directory, report)
}

internal fun extractZipAudio(
    input: InputStream,
    directory: File,
    report: (LauncherCopyProgress) -> Unit,
): List<String> =
    buildList {
        ZipInputStream(input).use { zip ->
            while (true) {
                val entry = zip.nextEntry ?: break
                val name = normalizeArchivePath(entry.name).substringAfterLast('/')
                if (!entry.isDirectory && isCustomAudioFile(name)) {
                    add(copyAudioEntry(directory, name, entry.size, zip, report))
                }
                zip.closeEntry()
            }
        }
    }

internal fun extractSevenZAudio(
    file: File,
    directory: File,
    report: (LauncherCopyProgress) -> Unit,
): List<String> =
    buildList {
        ArchiveFiles.open(file).use { archive ->
            for (entry in archive.entries) {
                if (entry.isDirectory || !isCustomAudioFile(entry.name)) continue
                archive.openInputStream(entry).use { input ->
                    add(copyAudioEntry(directory, entry.name, entry.sizeBytes, input, report))
                }
            }
        }
    }

private fun copyAudioEntry(
    directory: File,
    name: String,
    size: Long,
    input: InputStream,
    report: (LauncherCopyProgress) -> Unit,
): String {
    val filename = name.replace("..", "_")
    val expected = size.coerceAtLeast(0L)
    ImportStorageGuard.requireFreeSpace(directory, expected, "extract $filename")
    File(directory, filename).outputStream().use { output ->
        LauncherFileCopy.copyStream(
            input,
            output,
            expected,
            filename,
            ExtractionLimits.MAX_ENTRY_BYTES,
            onProgress = report,
        )
    }
    return filename
}

internal fun customAudioDisplayName(
    ctx: Context,
    uri: Uri,
): String? = getDisplayName(ctx, uri) ?: uri.lastPathSegment?.substringAfterLast('/')
