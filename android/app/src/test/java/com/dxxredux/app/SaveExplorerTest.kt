package com.dxxredux.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test

class SaveExplorerTest {
    @Test
    fun openAllSlotsIfThereAreNoResumeCandidates() {
        assertEquals(listOf("Choose Save", "Most Recent", "Save Set", "All Slots"), saveExplorerModeLabels())
        assertEquals("Choose Save", saveExplorerModeLabels()[saveExplorerInitialPage(hasResumeCandidate = true)])
        assertEquals("All Slots", saveExplorerModeLabels()[saveExplorerInitialPage(hasResumeCandidate = false)])
    }

    @Test
    fun modeNavigationMovesAcrossTabsAndStopsAtEdges() {
        assertEquals("Most Recent", saveExplorerModeLabelAfter("Choose Save", 1))
        assertEquals("Choose Save", saveExplorerModeLabelAfter("Choose Save", -1))
        assertEquals("All Slots", saveExplorerModeLabelAfter("All Slots", 1))
    }

    @Test
    fun livePageIndexTracksPagerOffset() {
        assertEquals(0, saveExplorerLivePageIndex(0, 0.49f))
        assertEquals(1, saveExplorerLivePageIndex(0, 0.50f))
        assertEquals(1, saveExplorerLivePageIndex(1, -0.49f))
        assertEquals(1, saveExplorerLivePageIndex(1, -0.50f))
    }

    @Test
    fun saveSetRowsDefaultToMostRecentSavesBeforeEmptySlots() {
        val newest =
            slot(
                path = "/files/d2x-redux/Players/save_sets/single/test/d2/test.sg4",
                relativePath = "d2x-redux/Players/save_sets/single/test/d2/test.sg4",
                saveKind = "manual",
                saveTimeUnixSeconds = 1_700_000_300L,
                slot = 4,
            )
        val middle =
            newest.copy(
                save =
                    newest.save.copy(
                        path = "/files/d2x-redux/Players/save_sets/single/test/d2/test.sg1",
                        relativePath = "d2x-redux/Players/save_sets/single/test/d2/test.sg1",
                        saveTimeUnixSeconds = 1_700_000_200L,
                        slot = 1,
                    ),
            )
        val oldest =
            newest.copy(
                save =
                    newest.save.copy(
                        path = "/files/d2x-redux/Players/save_sets/single/test/d2/test.sg7",
                        relativePath = "d2x-redux/Players/save_sets/single/test/d2/test.sg7",
                        saveTimeUnixSeconds = 1_700_000_100L,
                        slot = 7,
                    ),
            )

        val rows = SaveExplorerSets(listOf(oldest, newest, middle)).rows

        assertEquals(listOf(4, 1, 7, 0, 2, 3, 5, 6, 8, 9), rows.map { it.slotIndex })
        assertEquals(listOf(newest, middle, oldest), rows.take(3).map { it.slot })
        assertEquals(List(7) { null }, rows.drop(3).map { it.slot })
    }

    @Test
    fun saveSetRowsUseModifiedTimeWhenSaveTimeIsMissing() {
        val undatedNewer =
            slot(
                path = "/files/d2x-redux/Players/save_sets/single/test/d2/test.sg2",
                relativePath = "d2x-redux/Players/save_sets/single/test/d2/test.sg2",
                saveKind = "manual",
                saveTimeUnixSeconds = 0L,
                modifiedUnixSeconds = 1_700_000_400L,
                slot = 2,
            )
        val datedOlder =
            undatedNewer.copy(
                save =
                    undatedNewer.save.copy(
                        path = "/files/d2x-redux/Players/save_sets/single/test/d2/test.sg3",
                        relativePath = "d2x-redux/Players/save_sets/single/test/d2/test.sg3",
                        saveTimeUnixSeconds = 1_700_000_300L,
                        slot = 3,
                    ),
                modifiedUnixSeconds = 1_700_000_300L,
            )

        val rows = SaveExplorerSets(listOf(datedOlder, undatedNewer)).rows

        assertEquals(listOf(2, 3), rows.take(2).map { it.slotIndex })
    }

    @Test
    fun aDifferentSetCannotHideTheSelectedSaveWithMatchingMetadata() {
        val selected = slot("pilot", "pilot", "manual", 10, slot = 1)
        val otherPilot = slot("other", "other", "manual", 20, slot = 1, pilot = "other", loadable = false)
        val otherMission =
            slot("misfiled", "misfiled", "manual", 30, slot = 1, missionKey = "other", missionName = "d2")
        val selection = SaveSetSelection("d2", "single", "test", "d2")
        val rows = SaveExplorerSets(listOf(otherPilot, otherMission, selected), selection).rows
        assertEquals(selected, rows.first().slot)
    }

    @Test
    fun refreshingKeepsTheSelectedSetAndFallsBackOnlyForMissingChoices() {
        val first = slot("first", "first", "manual", 30, slot = 0, pilot = "Ace", missionKey = "mine")
        val second = slot("second", "second", "manual", 20, slot = 1, pilot = "Max", missionKey = "mine")
        val third = slot("third", "third", "manual", 10, slot = 2, pilot = "Max", missionKey = "escape")
        val preferred = SaveSetSelection("d2", "single", "Max", "escape")
        val sets = SaveExplorerSets(listOf(first, second, third), preferred)
        assertEquals(preferred, sets.selection)
        assertEquals(listOf("mine", "escape"), sets.missions)
        assertEquals(third, sets.rows.first().slot)

        val afterDelete = SaveExplorerSets(listOf(first, second), sets.selection)
        assertEquals(preferred.copy(mission = "mine"), afterDelete.selection)
        assertEquals(second, afterDelete.rows.first().slot)
        assertEquals(SaveSetSelection(), SaveExplorerSets(emptyList(), afterDelete.selection).selection)
    }

    @Test
    fun unavailableGameDataAndUnsupportedSavesHaveDifferentMessages() {
        val missing = slot("a", "a", "manual", 30, slot = 1, loadable = false)
        val old = missing.copy(orphan = true, orphanReason = "incompatible_save_version")
        assertNull(missing.toResumeCandidate())
        assertEquals("Game data unavailable in this file set", saveExplorerStatusMessage(missing))
        assertEquals("This save uses an incompatible format", saveExplorerStatusMessage(old))
    }

    @Test
    fun deleteReportsBothAnUnchangedFileAndAnIncompleteCleanup() {
        assertNull(SaveExplorerBridge.DeleteResult(true, "").message())
        assertEquals(
            "Save deleted, but the last save set could not be updated",
            SaveExplorerBridge.DeleteResult(true, "save_set_cleanup_failed").message(),
        )
        assertEquals(
            "Save changed. Select it again to delete it.",
            SaveExplorerBridge.DeleteResult(false, "timestamp_changed").message(),
        )
    }

    @Test
    fun recentSlotsCollapseAutosavesFromSameSaveMomentBeforeTakingTen() {
        val duplicateMinimize =
            slot(
                path = "/files/d2x-redux/Players/test.sg9",
                relativePath = "d2x-redux/Players/test.sg9",
                saveKind = "auto_minimize",
                saveKindPriority = 4,
                saveTimeUnixSeconds = 1_700_000_100L,
                slot = 9,
            )
        val duplicateProgress =
            duplicateMinimize.copy(
                save =
                    duplicateMinimize.save.copy(
                        path = "/files/d2x-redux/Players/save_sets/single/test/d2/test.sg7",
                        relativePath = "d2x-redux/Players/save_sets/single/test/d2/test.sg7",
                        saveKind = "auto_progress",
                        slot = 7,
                    ),
                saveKindPriority = 3,
            )
        val olderDistinct =
            slot(
                path = "/files/d2x-redux/Players/test.sg8",
                relativePath = "d2x-redux/Players/test.sg8",
                saveKind = "auto_exit",
                saveTimeUnixSeconds = 1_700_000_000L,
                slot = 8,
            )

        val recent = saveExplorerRecentSlots(listOf(olderDistinct, duplicateProgress, duplicateMinimize))

        assertEquals(listOf(duplicateMinimize, olderDistinct), recent)
    }

    @Test
    fun recentSlotsUseModifiedTimeWhenSaveTimeIsMissing() {
        val undated = slot("new", "new", "manual", 0L, modifiedUnixSeconds = 400L, slot = 0)
        val older = slot("old", "old", "manual", 300L, slot = 1)
        assertEquals(listOf(undated, older), saveExplorerRecentSlots(listOf(older, undated)))
    }

    @Test
    fun saveSetBreaksTiesWithTheMostRecentlyUpdatedFile() {
        val newer = slot("new", "new", "manual", 100L, modifiedUnixSeconds = 400L, slot = 0)
        val older = slot("old", "old", "manual", 100L, modifiedUnixSeconds = 300L, slot = 0)
        val rows = SaveExplorerSets(listOf(older, newer)).rows
        assertEquals(newer, rows.first().slot)
        assertEquals(10, rows.size)
    }

    @Test
    fun recentSlotsKeepManualSavesWithDifferentPaths() {
        val first =
            slot(
                path = "/files/d2x-redux/Players/test.sg0",
                relativePath = "d2x-redux/Players/test.sg0",
                saveKind = "manual",
                saveTimeUnixSeconds = 1_700_000_100L,
                slot = 0,
            )
        val second =
            first.copy(
                save =
                    first.save.copy(
                        path = "/files/d2x-redux/Players/test.sg1",
                        relativePath = "d2x-redux/Players/test.sg1",
                        slot = 1,
                    ),
            )

        assertEquals(listOf(first, second), saveExplorerRecentSlots(listOf(second, first)))
    }

    @Test
    fun metadataMissingLoadableSlotsCanStillLaunchByPath() {
        val loadableLegacy =
            slot(
                path = "/files/d2x-redux/Players/test.sg0",
                relativePath = "d2x-redux/Players/test.sg0",
                saveKind = "unknown",
                saveTimeUnixSeconds = 1_700_000_100L,
                slot = 0,
                metadataBacked = false,
                loadable = true,
                orphan = true,
                orphanReason = "metadata_footer_missing",
            )
        val blockedLegacy = loadableLegacy.copy(loadable = false)

        assertNotNull(loadableLegacy.toResumeCandidate())
        assertNull(blockedLegacy.toResumeCandidate())
    }

    @Test
    fun detailRowsIncludeMissionSetAndResumeMetadata() {
        val detailRows =
            saveExplorerDetailRows(
                slot(
                    path = "/files/d2x-redux/Players/save_sets/single/test/obsidian/test.sg8",
                    relativePath = "d2x-redux/Players/save_sets/single/test/obsidian/test.sg8",
                    saveKind = "auto_exit",
                    saveTimeUnixSeconds = 1_700_000_100L,
                    slot = 8,
                    missionKey = "obsidian",
                    missionName = "Obsidian",
                    levelSeconds = 121L,
                    totalSeconds = 3661L,
                ),
            )
        val rows = detailRows.associate { it.label to it.value }

        assertEquals("Level Set", detailRows.first().label)
        assertEquals("Descent 2 (d2)", rows["Game"])
        assertEquals("Obsidian (obsidian)", rows["Level Set"])
        assertEquals("Auto-save on exit", rows["Save Kind"])
        assertEquals("CD", rows["Music"])
        assertEquals("2:01", rows["Level Time"])
        assertEquals("1:01:01", rows["Total Time"])
    }

    @Test
    fun onlyCustomMissionsGetProminentHeadings() {
        val base =
            slot(
                path = "/files/d2x-redux/Players/test.sg0",
                relativePath = "d2x-redux/Players/test.sg0",
                saveKind = "manual",
                saveTimeUnixSeconds = 1_700_000_100L,
                slot = 0,
            )
        val namedCustom = base.copy(missionKey = "obsidian", save = base.save.copy(missionName = "Obsidian"))
        val unnamedCustom = base.copy(missionKey = "lost_levels", save = base.save.copy(missionName = ""))

        assertNull(saveExplorerMissionHeading(base))
        assertEquals("Obsidian", saveExplorerMissionHeading(namedCustom))
        assertEquals("lost_levels", saveExplorerMissionHeading(unnamedCustom))
    }

    @Test
    fun saveMetadataLabelsCoverEveryNativeValueAndStayConsistent() {
        assertEquals(
            listOf("None", "Base game MIDI", "CD", "Files", "Mission soundtrack", "Unknown"),
            (0..5).map(::saveMetadataMusicTypeLabel),
        )
        val kindLabels =
            listOf("manual", "auto_minimize", "auto_exit", "auto_progress", "auto_abort", "auto_periodic", "unknown")
                .map(::saveMetadataKindLabel)
        assertEquals(
            listOf(
                "Manual save",
                "Auto-save on minimize",
                "Auto-save on exit",
                "Highest progress save",
                "Abort save",
                "Periodic auto-save",
                "Unknown save kind",
            ),
            kindLabels,
        )

        val periodic =
            slot(
                path = "/files/d2x-redux/Players/test.sg5",
                relativePath = "d2x-redux/Players/test.sg5",
                saveKind = "auto_periodic",
                saveTimeUnixSeconds = 1_700_000_100L,
                slot = 5,
            )
        val details = saveExplorerDetailRows(periodic).associate { it.label to it.value }
        assertEquals("Periodic auto-save", details["Save Kind"])
        assertEquals(true, saveExplorerSecondaryLine(periodic).contains("| Periodic auto-save |"))
    }

    @Test
    fun coopNotLoadableStatusExplainsMultiplayerRestore() {
        val coopSlot =
            slot(
                path = "/files/d2x-redux/Players/save_sets/coop/d2/coopsave.sg8",
                relativePath = "d2x-redux/Players/save_sets/coop/d2/coopsave.sg8",
                saveKind = "auto_progress",
                saveTimeUnixSeconds = 1_700_000_100L,
                slot = 8,
                scope = "coop",
                pilot = "coopsave",
                loadable = false,
                orphan = true,
                orphanReason = "not_loadable_from_launcher",
            )
        val rows = saveExplorerDetailRows(coopSlot).associate { it.label to it.value }

        assertEquals("Co-op save: use Multiplayer > Host LAN Game > Restore from save", rows["Status"])
        assertEquals(
            "Co-op save: use Multiplayer > Host LAN Game > Restore from save",
            saveExplorerStatusMessage(coopSlot),
        )
    }

    private fun slot(
        path: String,
        relativePath: String,
        saveKind: String,
        saveTimeUnixSeconds: Long,
        saveKindPriority: Int = 1,
        modifiedUnixSeconds: Long = saveTimeUnixSeconds,
        slot: Int,
        metadataBacked: Boolean = true,
        loadable: Boolean = true,
        orphan: Boolean = false,
        orphanReason: String = "",
        scope: String = "single",
        pilot: String = "test",
        missionKey: String = "d2",
        missionName: String = "Counterstrike!",
        levelSeconds: Long = 120L,
        totalSeconds: Long = 240L,
    ) = SaveExplorerSlot(
        save =
            SaveSummary(
                path = path,
                relativePath = relativePath,
                game = "d2",
                saveKind = saveKind,
                saveTimeUnixSeconds = saveTimeUnixSeconds,
                callsign = "test",
                description = "[auto] save",
                missionName = missionName,
                levelNum = 1,
                levelName = "Lunar Outpost",
                levelSeconds = levelSeconds,
                totalSeconds = totalSeconds,
                difficultyChanged = false,
                difficultyMin = 0,
                difficultyMax = 0,
                musicType = 2,
                slot = slot,
                hasThumbnail = false,
                thumbnailWidth = 0,
                thumbnailHeight = 0,
                metadataBacked = metadataBacked,
            ),
        scope = scope,
        pilot = pilot,
        missionKey = missionKey,
        saveKindPriority = saveKindPriority,
        loadable = loadable,
        orphan = orphan,
        orphanReason = orphanReason,
        sizeBytes = 1024L,
        modifiedUnixSeconds = modifiedUnixSeconds,
    )
}
