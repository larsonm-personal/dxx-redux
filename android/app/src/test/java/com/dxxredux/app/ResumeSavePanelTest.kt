package com.dxxredux.app

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class ResumeSavePanelTest {
    @Test
    fun launcherPreparationLabelsDescribeRealLaunchPhases() {
        val startedAt = 42L
        val preparing =
            LauncherPreparationState(
                game = "d2",
                launchKind = "resume",
                phase = LauncherPreparationPhase.PREPARING,
                startedAtMs = startedAt,
            )

        assertEquals("Preparing saved game", launcherPreparationLabel(preparing))
        assertEquals(
            "Preparing multiplayer game",
            launcherPreparationLabel(preparing.copy(launchKind = "multiplayer")),
        )
        assertEquals(15_000L, MULTIPLAYER_LAUNCH_REQUEST_TIMEOUT_MS)
        assertEquals(
            "Pausing background analysis",
            launcherPreparationLabel(preparing.copy(phase = LauncherPreparationPhase.PAUSING_METADATA)),
        )
        assertEquals(
            "Starting Descent 1",
            launcherPreparationLabel(
                preparing.copy(game = "d1", phase = LauncherPreparationPhase.STARTING_GAME),
            ),
        )
        assertTrue(launcherPreparationShowsDialog(preparing))
        assertTrue(
            launcherPreparationShowsDialog(
                preparing.copy(phase = LauncherPreparationPhase.PAUSING_METADATA),
            ),
        )
        assertTrue(
            launcherPreparationShowsDialog(
                preparing.copy(phase = LauncherPreparationPhase.STARTING_GAME),
            ),
        )
    }

    @Test
    fun rgb6ThumbnailChannelsExpandToFullEightBitRange() {
        assertEquals(0, resumeSaveRgb6ChannelToRgb8(0))
        assertEquals(125, resumeSaveRgb6ChannelToRgb8(31))
        assertEquals(255, resumeSaveRgb6ChannelToRgb8(63))
        assertEquals(255, resumeSaveRgb6ChannelToRgb8(255))
    }

    @Test
    fun panelLabelsPutLoadInHeaderAndExplorerInBottomRow() {
        assertEquals("Load Last Save", resumePanelHeaderLoadLabel())
        assertEquals("Save Explorer", resumePanelSaveExplorerLabel())
    }

    @Test
    fun collapsedPanelUsesSaveExplorerLabel() {
        assertEquals("view saves", resumePanelCollapsedLabel())
    }

    @Test
    fun launcherThumbnailDimensionsAreDoubleInGameThumbnailSize() {
        assertEquals(200, RESUME_SAVE_THUMBNAIL_WIDTH)
        assertEquals(100, RESUME_SAVE_THUMBNAIL_HEIGHT)
        assertEquals(60_000, RESUME_SAVE_THUMBNAIL_RGB6_BYTES)
    }

    @Test
    fun decodeThumbnailRejectsOldSizeMetadata() {
        assertNull(
            decodeResumeSaveThumbnail(
                candidate(
                    "auto_exit",
                    slot = 8,
                    hasThumbnail = true,
                    thumbnailWidth = 100,
                    thumbnailHeight = 50,
                ),
                readRgb6 = { error("Do not read an unsupported image size") },
            ),
        )
    }

    @Test
    fun missingAndIncompleteThumbnailsDoNotBlockTheSave() {
        val save = candidate("auto_exit", 8, hasThumbnail = true, thumbnailWidth = 200, thumbnailHeight = 100)
        assertNull(decodeResumeSaveThumbnail(save) { null })
        assertNull(decodeResumeSaveThumbnail(save) { ByteArray(1) { 1 } })
        assertNull(decodeResumeSaveThumbnail(save) { ByteArray(RESUME_SAVE_THUMBNAIL_RGB6_BYTES) })
        assertNull(decodeResumeSaveThumbnail(save.copy(hasThumbnail = false)) { error("No image expected") })
    }

    @Test
    fun summaryRoundTripsThroughResumeAndExplorerWithoutLoadingImages() {
        val save = candidate("auto_exit", 8, hasThumbnail = true, thumbnailWidth = 200, thumbnailHeight = 100)
        val json = save.toJson().put("loadable", true).put("save_kind_priority", 5)
        val slot = SaveExplorerSlot.fromJson(json)
        val options = ResumeSaveOptions.fromJson(JSONObject().put("latest_overall", json).put("last_exit", json))
        assertEquals(save, options.latestOverall)
        assertEquals(save, options.lastExit)
        assertEquals(save, slot.toResumeCandidate())
        assertEquals(5, slot.saveKindPriority)
        assertNull(options.lastMinimize)
        assertNull(slot.copy(loadable = false).toResumeCandidate())
    }

    @Test
    fun choiceRowsUseAvailableCandidatesInDialogOrder() {
        val latest = candidate("auto_exit", slot = 8)
        val highest = candidate("auto_progress", slot = 7)
        val exit = candidate("auto_exit", slot = 8)
        val abort = candidate("auto_abort", slot = 6)
        val minimize = candidate("auto_minimize", slot = 9)

        val rows =
            resumeSaveChoiceRows(
                ResumeSaveOptions(
                    latestOverall = latest,
                    highestProgress = highest,
                    lastExit = exit,
                    lastAbort = abort,
                    lastMinimize = minimize,
                ),
            )

        assertEquals(
            listOf("Highest Progress", "Last Exit Save", "Last Abort Save", "Last Minimize Save"),
            rows.map { it.label },
        )
        assertEquals(listOf(highest, exit, abort, minimize), rows.map { it.candidate })
    }

    @Test
    fun choiceRowsSkipMissingCandidates() {
        val minimize = candidate("auto_minimize", slot = 9)

        val rows =
            resumeSaveChoiceRows(
                ResumeSaveOptions(
                    latestOverall = minimize,
                    highestProgress = null,
                    lastExit = null,
                    lastAbort = null,
                    lastMinimize = minimize,
                ),
            )

        assertEquals(listOf("Last Minimize Save"), rows.map { it.label })
        assertEquals(listOf(minimize), rows.map { it.candidate })
    }

    @Test
    fun resumeLaunchPathIsRelativeToActiveGameRoot() {
        val launchPath =
            resolveResumeSaveLaunchPath(File("/data/user/0/com.dxxredux.app/files"), candidate("auto_exit", 8))

        assertEquals("Players/test.sg8", launchPath)
    }

    @Test
    fun scopedResumeLaunchPathIsRelativeToActiveGameRoot() {
        val launchPath =
            resolveResumeSaveLaunchPath(
                File("/data/user/0/com.dxxredux.app/files"),
                candidate("auto_exit", 8).copy(
                    path = "/data/user/0/com.dxxredux.app/files/d2x-redux/Players/save_sets/single/test/d2/test.sg8",
                    relativePath = "d2x-redux/Players/save_sets/single/test/d2/test.sg8",
                ),
            )

        assertEquals("Players/save_sets/single/test/d2/test.sg8", launchPath)
    }

    @Test
    fun d1ResumeLaunchPathUsesD1Root() {
        val launchPath =
            resolveResumeSaveLaunchPath(
                File("/data/user/0/com.dxxredux.app/files"),
                candidate("auto_exit", 8).copy(
                    path = "/data/user/0/com.dxxredux.app/files/d1x-redux/Players/ace.sg8",
                    relativePath = "d1x-redux/Players/ace.sg8",
                    game = "d1",
                    callsign = "ace",
                ),
            )

        assertEquals("Players/ace.sg8", launchPath)
    }

    private fun candidate(
        saveKind: String,
        slot: Int,
        hasThumbnail: Boolean = false,
        thumbnailWidth: Int = 0,
        thumbnailHeight: Int = 0,
    ) = SaveSummary(
        path = "/data/user/0/com.dxxredux.app/files/d2x-redux/Players/test.sg$slot",
        relativePath = "d2x-redux/Players/test.sg$slot",
        game = "d2",
        saveKind = saveKind,
        saveTimeUnixSeconds = 1_700_000_000L + slot,
        callsign = "test",
        description = "[auto] save",
        missionName = "Counterstrike!",
        levelNum = 1,
        levelName = "Lunar Outpost",
        levelSeconds = 120L,
        totalSeconds = 240L,
        difficultyChanged = false,
        difficultyMin = 0,
        difficultyMax = 0,
        musicType = 2,
        slot = slot,
        hasThumbnail = hasThumbnail,
        thumbnailWidth = thumbnailWidth,
        thumbnailHeight = thumbnailHeight,
        metadataBacked = true,
    )
}
