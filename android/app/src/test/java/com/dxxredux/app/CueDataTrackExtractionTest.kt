package com.dxxredux.app

import kotlinx.coroutines.Job
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import java.io.File
import kotlin.io.path.createTempDirectory

class CueDataTrackExtractionTest {
    private fun track(
        number: Int,
        type: Int,
        fileIndex: Int,
        sectors: Int,
        sectorMode: Int = if (type == 1) DiscImportBridge.CUE_SECTOR_AUDIO else DiscImportBridge.CUE_SECTOR_MODE1_2352,
        sectorSize: Int = 2352,
        userDataOffset: Int = if (type == 1) 0 else 16,
    ) = DiscImportBridge.CueTrack(
        number,
        type,
        fileIndex,
        0,
        sectors,
        "Track $number",
        sectorMode,
        sectorSize,
        userDataOffset,
    )

    @Test
    fun extractsEveryDataTrackInCueOrderAndLaterBytesWin() {
        val root = createTempDirectory("cue-data-tracks").toFile()
        try {
            val setDir = File(root, "set")
            val tracks =
                listOf(
                    track(1, 0, 0, 10),
                    track(2, 1, 0, 5),
                    track(3, 0, 0, 20),
                    track(4, 0, 1, 30),
                )
            val visited = mutableListOf<Pair<Int, Int>>()

            val result =
                extractCueDataTracks(
                    setDir = setDir,
                    tracks = tracks,
                    imageCount = 2,
                    extractTrack = { cueTrack, outputDir, _, _ ->
                        visited += cueTrack.trackNum to cueTrack.fileIndex
                        File(outputDir, "track-${cueTrack.trackNum}.hog").writeText("unique")
                        File(outputDir, "overlay.hog").writeText("track-${cueTrack.trackNum}")
                        CueDataTrackAttempt(1, 0)
                    },
                    postProcess = { _, _, _ -> 0 },
                )

            assertTrue(result.succeeded)
            assertEquals(3, result.processedTracks)
            assertEquals(listOf(1 to 0, 3 to 0, 4 to 1), visited)
            assertEquals("track-4", File(setDir, "overlay.hog").readText())
            assertTrue(File(setDir, "track-1.hog").isFile)
            assertTrue(File(setDir, "track-3.hog").isFile)
            assertTrue(File(setDir, "track-4.hog").isFile)
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun oneAttemptBudgetFlowsAcrossTracksAndNestedPostProcessing() {
        val root = createTempDirectory("cue-attempt-budget").toFile()
        try {
            var shared: DiscExtractionAttempt? = null
            val observedBytes = mutableListOf<Long>()
            val result =
                extractCueDataTracks(
                    setDir = File(root, "set"),
                    tracks = listOf(track(1, 0, 0, 10), track(2, 0, 0, 10)),
                    imageCount = 1,
                    extractTrack = { cueTrack, outputDir, _, attempt ->
                        shared?.let { assertSame(it, attempt) } ?: run { shared = attempt }
                        observedBytes += attempt.outputBytes
                        attempt.state[0] += cueTrack.trackNum.toLong()
                        File(outputDir, "track-${cueTrack.trackNum}.hog").writeText("data")
                        CueDataTrackAttempt(1, 0)
                    },
                    postProcess = { _, _, attempt ->
                        assertSame(shared, attempt)
                        observedBytes += attempt.outputBytes
                        0
                    },
                )

            assertTrue(result.succeeded)
            assertEquals(listOf(0L, 1L, 3L), observedBytes)
            assertFalse(root.listFiles().orEmpty().any { it.name.startsWith(".disc-import-") })
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun laterFailureDoesNotPublishEarlierTrack() {
        val root = createTempDirectory("cue-data-failure").toFile()
        try {
            val setDir = File(root, "set").apply { mkdirs() }
            File(setDir, "existing.hog").writeText("original")
            val tracks = listOf(track(1, 0, 0, 10), track(2, 0, 1, 20))

            val result =
                extractCueDataTracks(
                    setDir = setDir,
                    tracks = tracks,
                    imageCount = 2,
                    extractTrack = { cueTrack, outputDir, _, _ ->
                        File(outputDir, "new.hog").writeText("track-${cueTrack.trackNum}")
                        if (cueTrack.trackNum == 2) {
                            CueDataTrackAttempt(-1, -1)
                        } else {
                            CueDataTrackAttempt(1, 0)
                        }
                    },
                    postProcess = { _, _, _ -> 0 },
                )

            assertFalse(result.succeeded)
            assertEquals(2, result.failedTrackNumber)
            assertEquals("original", File(setDir, "existing.hog").readText())
            assertFalse(File(setDir, "new.hog").exists())
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun progressStopsWithTheDialogAndKeepsTheLastVisibleMessage() {
        val job = Job()
        val updates = mutableListOf<String>()
        val progress = DiscExtractionProgress(job) { message, _, _ -> updates += message }

        assertEquals(0, progress.onProgress("data", 0, 0))
        assertEquals(0, progress.onProgress("data", 3, 4))
        assertEquals(0, progress.onProgress("data", Long.MAX_VALUE, Long.MAX_VALUE))
        job.cancel()
        assertTrue(progress.cancelled)
        assertTrue(progress.onProgress("next", 1, 1) != 0)
        assertEquals(listOf("Extracting data (0%)", "Extracting data (75%)", "Extracting data (100%)"), updates)
    }

    @Test
    fun cancellationAfterTheLastIsoCallbackDiscardsTheStagingDirectory() {
        val root = createTempDirectory("iso-cancel").toFile()
        try {
            val job = Job()
            val progress = DiscExtractionProgress(job) { _, _, _ -> }
            val counts =
                extractIsoDiscContent(File(root, "set"), "disc.iso", progress) { staging ->
                    File(staging, "descent.hog").writeText("staged")
                    progress.onProgress("descent.hog", 6, 6)
                    job.cancel()
                    1
                }
            assertEquals(DiscImportBridge.EXTRACT_CANCELLED to 0, counts)
            assertTrue(root.listFiles()!!.isEmpty())
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun cancelledMacFallbackNeverPublishesAnEarlierTrack() {
        val root = createTempDirectory("cue-cancel-mac").toFile()
        try {
            val setDir = File(root, "set").apply { mkdirs() }
            val existing = File(setDir, "primary.hog").apply { writeText("original") }
            val result =
                extractCueDataTracks(
                    setDir = setDir,
                    tracks = listOf(track(1, 0, 0, 10), track(2, 0, 0, 10)),
                    imageCount = 1,
                    extractTrack = { track, outputDir, _, _ ->
                        if (track.trackNum == 1) {
                            File(outputDir, existing.name).writeText("replacement")
                            CueDataTrackAttempt(1, 0)
                        } else {
                            CueDataTrackAttempt(0, DiscImportBridge.EXTRACT_CANCELLED)
                        }
                    },
                    postProcess = { _, _, _ -> 0 },
                )

            assertEquals("original", existing.readText())
            assertFalse(result.succeeded)
            assertTrue(result.cancelled)
            assertEquals(2, result.failedTrackNumber)
            assertEquals(1, result.processedTracks)
            assertEquals(listOf(setDir), root.listFiles()!!.toList())
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun cancelledNestedArchiveReturnsCancellationAndDiscardsAllFiles() {
        val root = createTempDirectory("cue-cancel-nested").toFile()
        try {
            val setDir = File(root, "set")
            val result =
                extractCueDataTracks(
                    setDir = setDir,
                    tracks = listOf(track(1, 0, 0, 10)),
                    imageCount = 1,
                    extractTrack = { _, outputDir, _, _ ->
                        File(outputDir, "primary.hog").writeText("complete")
                        CueDataTrackAttempt(1, 0)
                    },
                    postProcess = { _, _, _ -> DiscImportBridge.EXTRACT_CANCELLED },
                )
            assertTrue(result.cancelled)
            assertFalse(result.succeeded)
            assertFalse(setDir.exists())
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun nestedArchiveFailureDoesNotPublishPrimaryFiles() {
        val root = createTempDirectory("cue-sow-failure").toFile()
        try {
            val setDir = File(root, "set")
            val result =
                extractCueDataTracks(
                    setDir = setDir,
                    tracks = listOf(track(1, 0, 0, 10)),
                    imageCount = 1,
                    extractTrack = { _, outputDir, _, _ ->
                        File(outputDir, "primary.hog").writeText("complete")
                        CueDataTrackAttempt(1, 0)
                    },
                    postProcess = { outputDir, _, _ ->
                        File(outputDir, "partial.pig").writeText("partial")
                        -1
                    },
                )

            assertFalse(result.succeeded)
            assertFalse(File(setDir, "primary.hog").exists())
            assertFalse(File(setDir, "partial.pig").exists())
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun archivePublicationRollsBackEarlierReplacement() {
        val root = createTempDirectory("archive-publish-failure").toFile()
        try {
            val setDir = File(root, "set").apply { mkdirs() }
            val stagingDir = File(root, "staging").apply { mkdirs() }
            File(setDir, "first.hog").writeText("original")
            File(setDir, "blocked").writeText("not a directory")
            File(stagingDir, "first.hog").writeText("replacement")
            File(stagingDir, "blocked/second.hog").apply {
                parentFile?.mkdirs()
                writeText("second")
            }

            try {
                publishStagedArchiveFiles(stagingDir, setDir)
                fail("publication should fail when a destination parent is a file")
            } catch (_: IllegalStateException) {
                assertEquals("original", File(setDir, "first.hog").readText())
                assertFalse(File(setDir, "blocked/second.hog").exists())
            }
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun cancellationStopsBeforeNextTrackAndProgressCoversAllTracks() {
        val root = createTempDirectory("cue-data-cancel").toFile()
        try {
            val setDir = File(root, "set")
            val tracks = listOf(track(1, 0, 0, 10), track(2, 0, 0, 20))
            val progressValues = mutableListOf<Pair<Long, Long>>()
            var calls = 0
            val progress =
                object : DiscImportBridge.ExtractProgress {
                    override fun onProgress(
                        currentFile: String,
                        bytesDone: Long,
                        bytesTotal: Long,
                    ): Int {
                        progressValues += bytesDone to bytesTotal
                        return 1
                    }
                }

            val result =
                extractCueDataTracks(
                    setDir = setDir,
                    tracks = tracks,
                    imageCount = 1,
                    progress = progress,
                    extractTrack = { _, outputDir, trackProgress, _ ->
                        calls++
                        File(outputDir, "partial.hog").writeText("partial")
                        trackProgress?.onProgress("partial.hog", 100, 100)
                        CueDataTrackAttempt(1, 0)
                    },
                    postProcess = { _, _, _ -> 0 },
                )

            assertTrue(result.cancelled)
            assertEquals(1, calls)
            assertEquals(23_520L to 70_560L, progressValues.single())
            assertFalse(File(setDir, "partial.hog").exists())
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun rejectsMalformedLaterTrackBeforeExtraction() {
        val root = createTempDirectory("cue-data-invalid").toFile()
        try {
            val tracks = listOf(track(1, 0, 0, 10), track(2, 0, 2, 20))
            var calls = 0
            val result =
                extractCueDataTracks(
                    setDir = File(root, "set"),
                    tracks = tracks,
                    imageCount = 2,
                    extractTrack = { _, _, _, _ ->
                        calls++
                        CueDataTrackAttempt(1, 0)
                    },
                    postProcess = { _, _, _ -> 0 },
                )

            assertFalse(result.succeeded)
            assertEquals(2, result.failedTrackNumber)
            assertEquals(0, calls)
            assertEquals(70_560L, cueDataTrackStorageBytes(tracks))
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun peakStorageIncludesOneNonseekableImage() {
        val tracks = listOf(track(1, 0, 0, 10), track(2, 1, 0, 20))

        assertEquals(723_520L, cueDataTrackPeakStorageBytes(tracks, 700_000L))
    }

    @Test
    fun peakStorageRejectsInvalidOrOverflowingStageSize() {
        val tracks = listOf(track(1, 0, 0, 10))

        try {
            cueDataTrackPeakStorageBytes(tracks, -1L)
            fail("negative staging size should fail")
        } catch (_: IllegalArgumentException) {
        }
        try {
            cueDataTrackPeakStorageBytes(tracks, Long.MAX_VALUE)
            fail("overflowing staging size should fail")
        } catch (_: ArithmeticException) {
        }
    }

    @Test
    fun storageAndProgressHonorPerTrackSectorSize() {
        val tracks =
            listOf(
                track(
                    1,
                    0,
                    0,
                    10,
                    DiscImportBridge.CUE_SECTOR_MODE1_2048,
                    2048,
                    0,
                ),
                track(2, 0, 1, 20),
            )

        assertEquals(67_520L, cueDataTrackStorageBytes(tracks))
    }

    @Test
    fun rejectsInconsistentDataSectorGeometryBeforeExtraction() {
        val root = createTempDirectory("cue-data-geometry").toFile()
        try {
            val invalid =
                track(
                    1,
                    0,
                    0,
                    10,
                    DiscImportBridge.CUE_SECTOR_MODE1_2048,
                    2352,
                    0,
                )
            var calls = 0
            val result =
                extractCueDataTracks(
                    setDir = File(root, "set"),
                    tracks = listOf(invalid),
                    imageCount = 1,
                    extractTrack = { _, _, _, _ ->
                        calls++
                        CueDataTrackAttempt(1, 0)
                    },
                )

            assertFalse(result.succeeded)
            assertEquals(0, calls)
        } finally {
            root.deleteRecursively()
        }
    }
}
