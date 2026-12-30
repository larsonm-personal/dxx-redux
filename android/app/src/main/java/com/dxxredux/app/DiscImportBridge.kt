package com.dxxredux.app

import android.os.ParcelFileDescriptor
import java.io.File

class DiscExtractionAttempt internal constructor(
    internal val state: LongArray = longArrayOf(0L, 0L, 0L),
) {
    val outputBytes: Long get() = state[0]
    val entries: Long get() = state[1]
    val cancelled: Boolean get() = state[2] != 0L
}

/**
 * JNI bridge for BIN/CUE disc import operations.
 *
 * Wraps the native CUE parser and ISO 9660 reader for use during
 * the CD image import flow in SetupActivity.
 */
object DiscImportBridge {
    const val EXTRACT_CANCELLED = -3
    private const val TAG = "DXX-DiscImport"

    const val CUE_SECTOR_AUDIO = 0
    const val CUE_SECTOR_MODE1_2352 = 1
    const val CUE_SECTOR_MODE1_2048 = 2
    const val CUE_SECTOR_MODE2_2352 = 3

    private fun parseIsoEntries(raw: Array<String>): List<IsoFile>? {
        val parsed = ArrayList<IsoFile>(raw.size)
        for (entry in raw) {
            val separator = entry.indexOf('|')
            if (separator <= 0 || separator != entry.lastIndexOf('|')) return null
            val size = entry.substring(separator + 1).toLongOrNull() ?: return null
            if (size < 0L) return null
            parsed += IsoFile(entry.substring(0, separator), size)
        }
        return parsed
    }

    init {
        System.loadLibrary("dxx-redux-d2")
    }

    // ── CUE parsing ───────────────────────────────────────────────

    /** Parsed track from a CUE sheet */
    data class CueTrack(
        val trackNum: Int,
        val type: Int, // 0 = data, 1 = audio
        val fileIndex: Int,
        val startSector: Int,
        val numSectors: Int,
        val title: String,
        val sectorMode: Int = if (type == 1) CUE_SECTOR_AUDIO else CUE_SECTOR_MODE1_2352,
        val sectorSize: Int = 2352,
        val userDataOffset: Int = if (type == 1) 0 else 16,
    ) {
        val isData get() = type == 0
        val isAudio get() = type == 1
    }

    /**
     * Parse a CUE file and return its tracks.
     *
     * @param cuePath  Filesystem path to the .cue file
     * @param binSizes Array of BIN file sizes (one per FILE directive in the CUE)
     * @return List of tracks, or null on parse failure
     */
    fun parseCue(
        cuePath: String,
        binSizes: LongArray,
    ): List<CueTrack>? {
        val rows = nativeParseCueRows(cuePath, binSizes) ?: return null
        return rows.map { row ->
            val fields = row.split('|', limit = 9)
            if (fields.size != 9) return null
            CueTrack(
                trackNum = fields[0].toIntOrNull() ?: return null,
                type = fields[1].toIntOrNull() ?: return null,
                sectorMode = fields[2].toIntOrNull() ?: return null,
                sectorSize = fields[3].toIntOrNull() ?: return null,
                userDataOffset = fields[4].toIntOrNull() ?: return null,
                fileIndex = fields[5].toIntOrNull() ?: return null,
                startSector = fields[6].toIntOrNull() ?: return null,
                numSectors = fields[7].toIntOrNull() ?: return null,
                title = fields[8],
            )
        }
    }

    // ── ISO 9660 listing ──────────────────────────────────────────

    /** A file found on an ISO 9660 data track */
    data class IsoFile(
        val path: String,
        val size: Long,
    )

    /**
     * List files on an ISO 9660 data track within a BIN file.
     *
     * @param binFd        Open file descriptor for the BIN file
     * @param trackStart   Start sector of the data track
     * @param trackSectors Number of sectors in the data track
     * @return List of files, or null on error
     */
    fun listIsoFiles(
        binFd: Int,
        trackStart: Int,
        trackSectors: Int,
        sectorStride: Int,
        userDataOffset: Int,
    ): List<IsoFile>? {
        val raw = nativeListIsoFiles(binFd, trackStart, trackSectors, sectorStride, userDataOffset) ?: return null
        return parseIsoEntries(raw)
    }

    /**
     * List files from a BIN file path (opens the fd internally).
     */
    fun listIsoFiles(
        binPath: String,
        trackStart: Int,
        trackSectors: Int,
        sectorStride: Int,
        userDataOffset: Int,
    ): List<IsoFile>? {
        val pfd =
            ParcelFileDescriptor.open(
                File(binPath),
                ParcelFileDescriptor.MODE_READ_ONLY,
            )
        return try {
            listIsoFiles(pfd.fd, trackStart, trackSectors, sectorStride, userDataOffset)
        } finally {
            pfd.close()
        }
    }

    /**
     * List files from a standalone ISO image.
     */
    fun listIsoImageFiles(isoFd: Int): List<IsoFile>? {
        val raw = nativeListIsoImageFiles(isoFd) ?: return null
        return parseIsoEntries(raw)
    }

    /**
     * List files from an ISO file path (opens the fd internally).
     */
    fun listIsoImageFiles(isoPath: String): List<IsoFile>? {
        val pfd =
            ParcelFileDescriptor.open(
                File(isoPath),
                ParcelFileDescriptor.MODE_READ_ONLY,
            )
        return try {
            listIsoImageFiles(pfd.fd)
        } finally {
            pfd.close()
        }
    }

    // ── ISO 9660 extraction ───────────────────────────────────────

    /** Callback interface for extraction progress */
    interface ExtractProgress {
        /** Check between native callbacks, especially before publishing staged files */
        val cancelled: Boolean get() = false

        /** Called with current file name and byte progress. Return non-zero to cancel. */
        fun onProgress(
            currentFile: String,
            bytesDone: Long,
            bytesTotal: Long,
        ): Int
    }

    /**
     * Extract game files from an ISO 9660 data track.
     *
     * @param binFd        Open file descriptor for the BIN file
     * @param trackStart   Start sector of the data track
     * @param trackSectors Number of sectors in the data track
     * @param outputDir    Directory to extract files into (must exist)
     * @param progress     Optional progress callback
     * @return Number of files extracted, or -1 on error
     */
    fun extractIsoFiles(
        binFd: Int,
        trackStart: Int,
        trackSectors: Int,
        sectorStride: Int,
        userDataOffset: Int,
        outputDir: String,
        progress: ExtractProgress? = null,
        attempt: DiscExtractionAttempt = DiscExtractionAttempt(),
    ): Int =
        nativeExtractIsoFiles(
            binFd,
            trackStart,
            trackSectors,
            sectorStride,
            userDataOffset,
            outputDir,
            progress,
            attempt.state,
        )

    /**
     * Extract from a BIN file path (opens the fd internally).
     */
    fun extractIsoFiles(
        binPath: String,
        trackStart: Int,
        trackSectors: Int,
        sectorStride: Int,
        userDataOffset: Int,
        outputDir: String,
        progress: ExtractProgress? = null,
        attempt: DiscExtractionAttempt = DiscExtractionAttempt(),
    ): Int {
        val pfd =
            ParcelFileDescriptor.open(
                File(binPath),
                ParcelFileDescriptor.MODE_READ_ONLY,
            )
        return try {
            extractIsoFiles(
                pfd.fd,
                trackStart,
                trackSectors,
                sectorStride,
                userDataOffset,
                outputDir,
                progress,
                attempt,
            )
        } finally {
            pfd.close()
        }
    }

    /**
     * Extract game files from a standalone ISO image.
     */
    fun extractIsoImageFiles(
        isoFd: Int,
        outputDir: String,
        progress: ExtractProgress? = null,
        attempt: DiscExtractionAttempt = DiscExtractionAttempt(),
    ): Int = nativeExtractIsoImageFiles(isoFd, outputDir, progress, attempt.state)

    /**
     * Extract from an ISO file path (opens the fd internally).
     */
    fun extractIsoImageFiles(
        isoPath: String,
        outputDir: String,
        progress: ExtractProgress? = null,
        attempt: DiscExtractionAttempt = DiscExtractionAttempt(),
    ): Int {
        val pfd =
            ParcelFileDescriptor.open(
                File(isoPath),
                ParcelFileDescriptor.MODE_READ_ONLY,
            )
        return try {
            extractIsoImageFiles(pfd.fd, outputDir, progress, attempt)
        } finally {
            pfd.close()
        }
    }

    /**
     * Extract game files from a Mac HFS track or STi2 installer archive.
     *
     * @param binFd        Open file descriptor for the BIN file
     * @param trackStart   Start sector of the data track
     * @param trackSectors Number of sectors in the data track
     * @param outputDir    Directory to extract files into
     * @param progress     Optional progress callback
     * @return Number of files extracted, or -1 on error
     */
    fun extractMacFiles(
        binFd: Int,
        trackStart: Int,
        trackSectors: Int,
        outputDir: String,
        progress: ExtractProgress? = null,
        attempt: DiscExtractionAttempt = DiscExtractionAttempt(),
    ): Int = nativeExtractMacFiles(binFd, trackStart, trackSectors, outputDir, progress, attempt.state)

    /**
     * Extract from a BIN file path (opens the fd internally).
     */
    fun extractMacFiles(
        binPath: String,
        trackStart: Int,
        trackSectors: Int,
        outputDir: String,
        progress: ExtractProgress? = null,
        attempt: DiscExtractionAttempt = DiscExtractionAttempt(),
    ): Int {
        val pfd =
            ParcelFileDescriptor.open(
                File(binPath),
                ParcelFileDescriptor.MODE_READ_ONLY,
            )
        return try {
            extractMacFiles(pfd.fd, trackStart, trackSectors, outputDir, progress, attempt)
        } finally {
            pfd.close()
        }
    }

    /**
     * Extract game files from a classic StuffIt archive, including nested STi installers.
     */
    fun extractStuffitFiles(
        sitPath: String,
        outputDir: String,
        progress: ExtractProgress? = null,
    ): Int = nativeExtractStuffitFiles(sitPath, outputDir, progress)

    // ── SOW (ARJ) archive operations ──────────────────────────────

    /**
     * Scan a directory tree for .sow files.
     *
     * @param dirPath Directory to scan recursively
     * @return List of absolute paths to .sow files found, or null on error
     */
    fun scanSowFiles(dirPath: String): List<String>? {
        val raw = nativeScanSowFiles(dirPath) ?: return null
        return raw.toList()
    }

    /**
     * Extract files from a .sow (ARJ) archive.
     *
     * @param sowPath   Path to the .sow file
     * @param outputDir Directory to extract files into
     * @param progress  Optional progress callback
     * @return Number of files extracted, or -1 on error
     */
    fun extractSowFiles(
        sowPath: String,
        outputDir: String,
        progress: ExtractProgress? = null,
        attempt: DiscExtractionAttempt = DiscExtractionAttempt(),
    ): Int = extractSowArchives(listOf(sowPath), outputDir, progress, attempt)

    /** Assemble complete volumes using their native continuation metadata */
    fun extractSowArchives(
        paths: List<String>,
        outputDir: String,
        progress: ExtractProgress? = null,
        attempt: DiscExtractionAttempt = DiscExtractionAttempt(),
    ): Int = nativeExtractSowArchives(paths.toTypedArray(), outputDir, progress, attempt.state)

    fun extractSowDirectory(
        directory: String,
        progress: ExtractProgress? = null,
        attempt: DiscExtractionAttempt = DiscExtractionAttempt(),
    ): Int = nativeExtractSowArchives(null, directory, progress, attempt.state)

    // ── Native methods ────────────────────────────────────────────

    private external fun nativeParseCueRows(
        cuePath: String,
        binSizes: LongArray,
    ): Array<String>?

    private external fun nativeListIsoFiles(
        binFd: Int,
        trackStart: Int,
        trackSectors: Int,
        sectorStride: Int,
        userDataOffset: Int,
    ): Array<String>?

    private external fun nativeListIsoImageFiles(isoFd: Int): Array<String>?

    private external fun nativeExtractIsoFiles(
        binFd: Int,
        trackStart: Int,
        trackSectors: Int,
        sectorStride: Int,
        userDataOffset: Int,
        outputDir: String,
        progress: ExtractProgress?,
        attemptState: LongArray,
    ): Int

    private external fun nativeExtractIsoImageFiles(
        isoFd: Int,
        outputDir: String,
        progress: ExtractProgress?,
        attemptState: LongArray,
    ): Int

    private external fun nativeExtractMacFiles(
        binFd: Int,
        trackStart: Int,
        trackSectors: Int,
        outputDir: String,
        progress: ExtractProgress?,
        attemptState: LongArray,
    ): Int

    private external fun nativeExtractStuffitFiles(
        sitPath: String,
        outputDir: String,
        progress: ExtractProgress?,
    ): Int

    private external fun nativeScanSowFiles(dirPath: String): Array<String>?

    private external fun nativeExtractSowArchives(
        paths: Array<String>?,
        outputDir: String,
        progress: ExtractProgress?,
        attemptState: LongArray,
    ): Int
}
