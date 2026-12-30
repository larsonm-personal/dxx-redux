package com.dxxredux.app.multiplayer

import com.dxxredux.app.lobby.LanLobbyAnnounce
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class MultiplayerResumePrefsTest {
    @get:Rule
    val tempFolder = TemporaryFolder()

    @Test
    fun resumeRecordRoundTripsThroughJson() {
        val record =
            MultiplayerResumeRecord(
                updatedAtMs = 1234L,
                role = "host",
                transport = "lan",
                game = "d2",
                mission = "d2",
                mode = "coop",
                difficulty = 2,
                levelNum = 7,
                maxPlayers = 4,
                coopQol = true,
                duplicateEnergyShields = true,
                fullDeathSpew = false,
                playerSpewNoExpire = false,
                localCallsign = "Miner",
                localClientId = "local-id",
                hostCallsign = "Miner",
                hostClientId = "host-id",
                lanHostAddr = "192.168.1.20",
                lanHostPort = 42424,
                serverUrl = null,
                lobbyId = "lobby-1",
                peerCallsigns = listOf("Miner", "Wing"),
                peerClientIds = listOf("local-id", "peer-id"),
                restoreSelection = CoopRestoreSelection.Slot(7),
                coopRestoreSaveTime = 99L,
                coopRestoreLevel = 7,
                hostMigrated = true,
                clientsCanRequestRewind = true,
            )

        val decoded = decodeMultiplayerResumeRecord(encodeMultiplayerResumeRecord(record))

        assertEquals(record, decoded)
    }

    @Test
    fun coopRestoreSlotFreshSelectionIsExplicitButNotASlot() {
        val filesDir = tempFolder.newFolder()

        writeCoopRestoreChoice(filesDir, "d2", CoopRestoreSelection.Slot(7))

        assertEquals(7, readCoopRestoreSelection(filesDir, "d2")?.slot)

        writeCoopRestoreChoice(filesDir, "d2", null)

        val freshSelection = readCoopRestoreSelection(filesDir, "d2") ?: error("fresh selection missing")
        assertNull(freshSelection.slot)
    }

    @Test
    fun retainedLevelStartSelectionRoundTripsAsTypedChoice() {
        val filesDir = tempFolder.newFolder()

        writeCoopRestoreChoice(filesDir, "d2", CoopRestoreSelection.LevelStart("d2"))

        val selection = readCoopRestoreSelection(filesDir, "d2") ?: error("retained selection missing")
        assertNull(selection.slot)
        assertEquals(CoopRestoreSelection.LevelStart("d2"), selection)
    }

    @Test
    fun resumeRecordRoundTripsRetainedCheckpointChoice() {
        val record =
            hostResumeRecord(level = 6).copy(
                restoreSelection = CoopRestoreSelection.LevelStart("d2"),
                coopRestoreLevel = 6,
            )

        val decoded = decodeMultiplayerResumeRecord(encodeMultiplayerResumeRecord(record))

        assertEquals(record, decoded)
        assertEquals(CoopRestoreSelection.LevelStart("d2"), decoded?.restoreSelection)
        assertEquals("Level-start checkpoint", decoded?.let(::multiplayerResumeRestoreLabel))
    }

    @Test
    fun legacyFreshResumeSelectsNewestValidSave() {
        val retained =
            coopSave(level = 6, timestamp = 100L).copy(
                slot = -1,
                type = "level_start_highest",
                checkpointId = "d2",
            )
        val level7 = coopSave(level = 7, timestamp = 200L)
        val record = hostResumeRecord(level = 6)

        val resolved = resolveCoopHostResumeRecord(record, listOf(retained, level7))

        assertEquals(7, resolved.levelNum)
        assertEquals(level7.slot, resolved.restoreSelection?.slot)
        assertEquals("Save slot ${level7.slot}", multiplayerResumeRestoreLabel(resolved))
    }

    @Test
    fun staleRecordedSlotFallsBackToNewestValidSave() {
        val level7 = coopSave(level = 7, timestamp = 200L)
        val stale =
            hostResumeRecord(level = 6).copy(
                restoreSelection = CoopRestoreSelection.Slot(5),
                coopRestoreSaveTime = 100L,
                coopRestoreLevel = 6,
            )

        val resolved = resolveCoopHostResumeRecord(stale, listOf(level7))

        assertEquals(7, resolved.levelNum)
        assertEquals(level7.slot, resolved.restoreSelection?.slot)
    }

    @Test
    fun previousCheckpointAndExplicitFreshYieldToNewestProgress() {
        val retained =
            coopSave(level = 6, timestamp = 100L).copy(
                slot = -1,
                type = "level_start_highest",
                checkpointId = "d2",
            )
        val level7 = coopSave(level = 7, timestamp = 200L)
        val typed =
            hostResumeRecord(level = 6).copy(
                restoreSelection = CoopRestoreSelection.LevelStart("d2"),
            )
        val fresh = hostResumeRecord(level = 6).copy(restoreSelection = CoopRestoreSelection.Fresh)

        assertEquals(level7.slot, resolveCoopHostResumeRecord(typed, listOf(level7, retained)).restoreSelection?.slot)
        assertEquals(level7.slot, resolveCoopHostResumeRecord(fresh, listOf(level7, retained)).restoreSelection?.slot)
    }

    @Test
    fun newestProgressCanBeOnALowerOrSecretLevel() {
        val oldSave = coopSave(level = 7, timestamp = 100L)
        val latest = coopSave(level = -1, timestamp = 300L).copy(slot = 8)
        val record =
            hostResumeRecord(level = 7).copy(
                restoreSelection = CoopRestoreSelection.Slot(oldSave.slot),
                coopRestoreSaveTime = oldSave.timestamp,
                coopRestoreLevel = oldSave.level,
            )

        val resolved = resolveCoopHostResumeRecord(record, listOf(oldSave, latest))

        assertEquals(-1, resolved.levelNum)
        assertEquals(latest.slot, resolved.restoreSelection?.slot)
        assertEquals(latest.timestamp, resolved.coopRestoreSaveTime)
    }

    @Test
    fun freshResumeWithoutSavesKeepsItsLevel() {
        val record = hostResumeRecord(level = 6)
        assertEquals(
            record,
            resolveCoopHostResumeRecord(record.copy(restoreSelection = CoopRestoreSelection.Fresh), emptyList()),
        )
    }

    @Test
    fun firstStrikeKeepsItsEmptyMissionAndHasASelectableCheckpoint() {
        val dir = tempFolder.newFolder()
        val gameDir = dir.resolve("d1x-redux")
        val savePath = "Players/save_sets/coop/default/level_start_highest.sav"
        val save = gameDir.resolve(savePath)
        save.parentFile?.mkdirs()
        // Match the engine capture fixture, including its single-byte save
        save.writeBytes(byteArrayOf(6))
        val manifest = gameDir.resolve("coop_level_start_default.json")

        fun offers(id: String): List<CoopSaveEntry> {
            manifest.writeText(
                """
                {
                    "type":"level_start_highest", "checkpoint_id":$id, "mission":"", "level":3,
                    "client_ids":["local"], "save_path":"$savePath", "size":1, "checksum":51141113
                }
                """.trimIndent(),
            )
            return readRestorableCoopSaves(dir, "d1", "", "local", 7)
        }

        val entry = offers("\"default\"").single()
        assertEquals("", entry.mission)
        writeCoopRestoreChoice(dir, "d1", entry.restoreSelection())
        assertEquals(CoopRestoreSelection.LevelStart("default"), readCoopRestoreSelection(dir, "d1"))
        assertTrue(offers("null").isEmpty())
        assertTrue(offers("5").isEmpty())
        save.writeBytes(byteArrayOf(7))
        assertTrue(offers("\"default\"").isEmpty())
    }

    @Test
    fun retainedLevelStartOfferRequiresMatchingSaveChecksum() {
        val filesDir = tempFolder.newFolder()
        val gameDir = filesDir.resolve("d2x-redux")
        val savePath = "savesets/coop/d2/level_start_highest.sav"
        val save = gameDir.resolve(savePath)
        val bytes = ByteArray(2 * 8192 + 31) { it.toByte() }
        save.parentFile?.mkdirs()
        save.writeBytes(bytes)
        gameDir.resolve("coop_level_start_d2.json").writeText(
            """
            {
                "type":"level_start_highest",
                "checkpoint_id":"d2",
                "mission":"d2",
                "level":6,
                "timestamp":123,
                "num_players":2,
                "callsigns":["Miner","Wing"],
                "client_ids":["local-id","peer-id"],
                "save_path":"$savePath",
                "size":${bytes.size},
                "checksum":1437798456
            }
            """.trimIndent(),
        )

        val offers = readCoopLevelStartCheckpointsForClient(filesDir, "d2", "d2", "local-id")
        assertEquals(1, offers.size)
        assertEquals(6, offers.single().level)

        save.appendText("corrupt")
        assertTrue(readCoopLevelStartCheckpointsForClient(filesDir, "d2", "d2", "local-id").isEmpty())
    }

    @Test
    fun initialCoopSaveSelectionDefaultsToNewestFullSave() {
        val save5 =
            CoopSaveEntry(
                slot = 5,
                level = 4,
                timestamp = 100L,
                numPlayers = 2,
                callsigns = listOf("Miner", "Wing"),
            )
        val save6 = save5.copy(slot = 6, level = 5, timestamp = 200L)
        val saves = listOf(save5, save6)

        assertEquals(save6, initialCoopSaveSelection(saves))
    }

    @Test
    fun recentSaveWinsOverNewerSaveAndDoesNotFollowReusedSlot() {
        val requested = coopSave(4, 100)
        val other = requested.copy(slot = 7, timestamp = 200)
        val recycled = requested.copy(timestamp = 300)
        assertEquals(requested, initialCoopSaveSelection(listOf(other, requested.copy()), requested))
        assertNull(initialCoopSaveSelection(listOf(other, recycled), requested))
    }

    @Test
    fun recentAndMissionHistoryAgreeOnLocalPlayersAndBuiltInMission() {
        val dir = tempFolder.newFolder()
        val history = dir.resolve("d1x-redux/coop_autosave_history.json")
        history.parentFile?.mkdirs()
        history.writeText(
            """
            [
              {"mission":"", "client_ids":["peer","local"], "slot":3, "level":4, "timestamp":10, "callsigns":["Miner","Wing"]},
              null,
              {"mission":"mine", "client_ids":["peer"], "slot":4, "level":1, "timestamp":30},
              {"mission":"Mine", "client_ids":["local"], "slot":5, "level":1, "timestamp":20},
              {"mission":"Mine", "client_ids":["local"], "slot":8, "level":0, "timestamp":90},
              {"mission":"Mine", "client_ids":["local"], "slot":4.2, "level":7, "timestamp":80},
              {"mission":"Mine", "client_ids":["local"], "slot":12, "level":5, "timestamp":70},
              {"mission":"Mine", "client_ids":["local"], "level":6, "timestamp":60},
              {"mission":"Mine", "client_ids":["local"], "slot":7, "level":1, "type":"checkpoint"},
              {"mission":"Mine", "slot":6, "level":1, "timestamp":40}
            ]
            """.trimIndent(),
        )
        val recent = readCoopAutosaveHistory(dir, "d1", "local")
        assertEquals(listOf(5, 3), recent.map { it.slot })
        assertEquals(listOf("Miner", "Wing"), recent.last().callsigns)
        assertEquals(listOf("peer", "local"), recent.last().clientIds)
        assertEquals(recent.last(), readCoopAutosaveHistory(dir, "d1", "local", "").single())
        assertEquals(recent.first(), readCoopAutosaveHistory(dir, "d1", "local", "mine").single())
        history.writeText("[")
        assertTrue(readCoopAutosaveHistory(dir, "d1", "local").isEmpty())
    }

    @Test
    fun progressRequiresMatchingMissionAndParticipantButAcceptsLegacyProgress() {
        val dir = tempFolder.newFolder()
        val progress = dir.resolve("d2x-redux/coop_progress.json")
        progress.parentFile?.mkdirs()

        fun readProgress() = readCoopProgressAsEntry(dir, "d2", "d2", "local")
        progress.writeText("""{"mission":"D2","timestamp":123,"last_completed_level":5,"client_ids":["peer"]}""")
        assertNull(readProgress())
        progress.writeText("""{"mission":"other","timestamp":123,"last_completed_level":6,"client_ids":["local"]}""")
        assertNull(readProgress())
        progress.writeText("""{"mission":"D2","timestamp":123,"last_completed_level":7,"client_ids":["local"]}""")
        assertEquals(7, readProgress()?.level)
        progress.writeText("""{"mission":"D2","timestamp":123,"last_completed_level":8}""")
        assertEquals(8, readProgress()?.level)
    }

    @Test
    fun parallelLoadingIsOnlyForFreshLanCoop() {
        val launch =
            GameLaunchInfo(
                game = "d2",
                mission = "d2",
                mode = "coop",
                difficulty = 1,
                levelNum = 4,
                maxPlayers = 4,
                yourSlot = 0,
                isHost = true,
                peers = emptyList(),
                isLan = true,
            )
        assertTrue(launch.canLoadLevelInParallel(null))
        assertTrue(launch.canLoadLevelInParallel(CoopRestoreSelection.Fresh))
        assertFalse(launch.canLoadLevelInParallel(CoopRestoreSelection.Progress("", 3, 100)))
        assertFalse(launch.canLoadLevelInParallel(CoopRestoreSelection.Slot(0)))
        assertFalse(launch.canLoadLevelInParallel(CoopRestoreSelection.LevelStart("retained")))
        assertFalse(launch.copy(hostObserver = true).canLoadLevelInParallel(null))
        assertFalse(launch.copy(mode = "anarchy").canLoadLevelInParallel(null))
        assertFalse(launch.copy(isLan = false).canLoadLevelInParallel(null))
    }

    @Test
    fun progressResumesOnFollowingLevelAndIdentifiesTheSelectedSnapshot() {
        val dir = tempFolder.newFolder()
        val root = dir.resolve("d1x-redux").also { it.mkdirs() }
        val progress = root.resolve("coop_progress.json")
        val data = """{"mission":"","timestamp":4000000000,"last_completed_level":4,"client_ids":["local"]}"""
        progress.writeText(data)
        assertTrue(readRestorableCoopSaves(dir, "d1", "", "local", 4).isEmpty())
        val entry = readRestorableCoopSaves(dir, "d1", "", "local", 5).single()
        assertEquals(entry, initialCoopSaveSelection(listOf(entry)))
        assertEquals(5, entry.hostedLevel)
        val choice = CoopRestoreSelection.Progress("", 4, 4000000000L)
        assertEquals(choice, entry.restoreSelection())
        val record = resolveCoopHostResumeRecord(hostResumeRecord(4).copy(game = "d1", mission = ""), listOf(entry))
        assertEquals(choice, record.restoreSelection)
        assertEquals(5, record.levelNum)
        assertEquals(record, decodeMultiplayerResumeRecord(encodeMultiplayerResumeRecord(record)))
        writeCoopRestoreChoice(dir, "d1", record.restoreSelection)
        assertEquals(choice, readCoopRestoreSelection(dir, "d1"))

        fun warning() = CoopSaveCompatibility.hostWarning(dir, "d1", "")
        assertEquals(CoopSaveCompatibility.WARNING, warning())
        val revision = CoopSaveCompatibility.hostRevision(dir, "d1", "")
        root.resolve("coop_progress_inventory.bin").writeText("gear")
        assertNull(warning())
        assertNull(CoopSaveCompatibility.hostWarning(dir, "d1", null))
        assertEquals(CoopSaveCompatibility.WARNING, CoopSaveCompatibility.hostWarning(dir, "d1", "other"))
        assertFalse(revision == CoopSaveCompatibility.hostRevision(dir, "d1", ""))
        progress.writeText(data.replace("4000000000", "4000000001"))
        assertEquals(CoopSaveCompatibility.WARNING, warning())

        progress.writeText(data.replace("\"mission\":\"\"", "\"mission\":\"Mine\""))
        assertEquals(CoopSaveCompatibility.WARNING, warning())
        writeCoopRestoreChoice(dir, "d1", choice.copy(mission = "mine"))
        assertNull(CoopSaveCompatibility.hostWarning(dir, "d1", "MINE"))
    }

    @Test
    fun restoreChoiceAcceptsOldSlotsAndRejectsInvalidEntries() {
        val dir = tempFolder.newFolder()
        val file = dir.resolve("d1x-redux/coop_restore_slot.txt")
        file.parentFile?.mkdirs()

        fun selection() = readCoopRestoreSelection(dir, "d1")
        assertNull(selection())
        file.writeText("-1")
        assertEquals(CoopRestoreSelection.Fresh, selection())
        file.writeText("9\n")
        assertEquals(CoopRestoreSelection.Slot(9), selection())
        file.writeText("-0")
        assertEquals(CoopRestoreSelection.Slot(0), selection())
        for (bad in listOf(
            "10",
            "-2",
            "+1",
            "05",
            "-01",
            "{",
            """{"kind":"slot"}""",
            """{"kind":"progress","mission":"","last_completed_level":0,"timestamp":1}""",
            """{"kind":"progress","mission":"","last_completed_level":2,"timestamp":"10"}""",
            """{"kind":"progress","mission":"","last_completed_level":2}""",
            """{"kind":"slot","slot":1.5}""",
            """{"kind":"slot","slot":4294967297}""",
            """{"kind":"level_start_highest","checkpoint_id":42}""",
            """{"kind":"level_start_highest","checkpoint_id":null}""",
        )) {
            file.writeText(bad)
            assertNull(selection())
            assertEquals(CoopSaveCompatibility.WARNING, CoopSaveCompatibility.hostWarning(dir, "d1", ""))
        }
    }

    @Test
    fun initialCoopSaveSelectionSupportsRetainedLevelStart() {
        val fullSave =
            CoopSaveEntry(
                slot = 5,
                level = 4,
                timestamp = 100L,
                numPlayers = 2,
                callsigns = listOf("Miner", "Wing"),
            )
        val retained =
            fullSave.copy(
                slot = -1,
                level = 6,
                type = "level_start_highest",
                checkpointId = "d2",
            )

        assertEquals(retained, initialCoopSaveSelection(listOf(retained)))
        assertEquals(fullSave, initialCoopSaveSelection(listOf(fullSave, retained)))
        assertEquals(retained, restoreSaveForHostedLevel(retained, 6))
    }

    @Test
    fun restoreRequiresMatchingHostedLevel() {
        val save =
            CoopSaveEntry(
                slot = 5,
                level = 4,
                timestamp = 100L,
                numPlayers = 2,
                callsigns = listOf("Miner", "Wing"),
            )
        val checkpoint = save.copy(slot = -1, type = "checkpoint")

        assertEquals(save, restoreSaveForHostedLevel(save, 4))
        assertNull(restoreSaveForHostedLevel(save, 5))
        assertNull(restoreSaveForHostedLevel(checkpoint, 4))
        assertEquals(checkpoint, restoreSaveForHostedLevel(checkpoint, 5))
        assertEquals("5", coopLevelTextAfterSaveSelection("1", checkpoint))
        assertNull(restoreSaveForHostedLevel(null, 4))
    }

    @Test
    fun startFreshPreservesCurrentLevelText() {
        val save =
            CoopSaveEntry(
                slot = 5,
                level = 4,
                timestamp = 100L,
                numPlayers = 2,
                callsigns = listOf("Miner", "Wing"),
            )

        assertEquals("4", coopLevelTextAfterSaveSelection("9", save))
        assertEquals("9", coopLevelTextAfterSaveSelection("9", null))
        assertEquals("9", coopLevelTextAfterSaveSelection("9", save.copy(level = 0)))
    }

    @Test
    fun secretSaveSelectionRetainsDestinationThroughNormalMineStartup() {
        val save =
            CoopSaveEntry(
                slot = 5,
                level = -2,
                timestamp = 100L,
                numPlayers = 2,
                callsigns = listOf("Miner", "Wing"),
                game = "d2",
                mission = "d2",
            )
        assertEquals(2, save.secretAreaNumber)
        assertEquals("1", coopLevelTextAfterSaveSelection("8", save))
        assertEquals(save, restoreSaveForHostedLevel(save, 1))
        assertNull(restoreSaveForHostedLevel(save, 2))
        val resumed = resolveCoopHostResumeRecord(hostResumeRecord(level = 8), listOf(save))
        assertEquals(1, resumed.levelNum)
        assertEquals(-2, resumed.coopRestoreLevel)
        assertEquals(5, resumed.restoreSelection?.slot)
        assertEquals(
            1,
            resumed
                .toHostSettings()
                .testGameInfo()["level_num"]
                ?.jsonPrimitive
                ?.intOrNull,
        )
        assertEquals(resumed, decodeMultiplayerResumeRecord(encodeMultiplayerResumeRecord(resumed)))
        assertEquals("1", coopLevelTextAfterSaveSelection("1", null))
    }

    @Test
    fun secretStartupMappingRequiresAnActualD2FullSave() {
        val save =
            CoopSaveEntry(
                slot = 5,
                level = -2,
                timestamp = 100L,
                numPlayers = 2,
                callsigns = listOf("Miner", "Wing"),
                game = "d2",
            )
        for (invalid in listOf(
            save.copy(game = "d1"),
            save.copy(type = "checkpoint"),
            save.copy(slot = -1),
            save.copy(level = -128),
        )) {
            assertNull(invalid.secretAreaNumber)
            assertNull(restoreSaveForHostedLevel(invalid, 1))
        }
    }

    @Test
    fun invalidSchemaIsIgnored() {
        val json = """{"schema_version":999,"role":"host","transport":"lan","game":"d2"}"""

        assertNull(decodeMultiplayerResumeRecord(json))
    }

    @Test
    fun hostLanCoopPredicateRequiresHostLanCoop() {
        val hostLanCoop =
            MultiplayerResumeRecord(
                updatedAtMs = 1L,
                role = "host",
                transport = "lan",
                game = "d1",
                mission = "",
                mode = "coop",
                difficulty = 1,
                levelNum = 1,
                maxPlayers = 4,
                localCallsign = "Pilot",
            )
        val clientLanCoop = hostLanCoop.copy(role = "client")
        val hostOnlineCoop = hostLanCoop.copy(transport = "matchmaking")
        val hostLanAnarchy = hostLanCoop.copy(mode = "anarchy")

        assertTrue(hostLanCoop.isHostLanCoop())
        assertFalse(clientLanCoop.isHostLanCoop())
        assertFalse(hostOnlineCoop.isHostLanCoop())
        assertFalse(hostLanAnarchy.isHostLanCoop())
    }

    @Test
    fun clientLanCoopPredicateRequiresHostAddress() {
        val clientLanCoop =
            MultiplayerResumeRecord(
                updatedAtMs = 1L,
                role = "client",
                transport = "lan",
                game = "d2",
                mission = "d2",
                mode = "coop",
                difficulty = 1,
                levelNum = 1,
                maxPlayers = 4,
                localCallsign = "Wing",
                lanHostAddr = "192.168.1.20",
            )

        assertTrue(clientLanCoop.isClientLanCoop())
        assertFalse(clientLanCoop.copy(role = "host").isClientLanCoop())
        assertFalse(clientLanCoop.copy(mode = "anarchy").isClientLanCoop())
        assertFalse(clientLanCoop.copy(lanHostAddr = null).isClientLanCoop())
    }

    @Test
    fun clientLanResumeMatchesStableHostIdBeforeSessionDetails() {
        val record =
            MultiplayerResumeRecord(
                updatedAtMs = 1L,
                role = "client",
                transport = "lan",
                game = "d2",
                mission = "d2",
                mode = "coop",
                difficulty = 1,
                levelNum = 1,
                maxPlayers = 4,
                localCallsign = "Wing",
                hostCallsign = "Host",
                hostClientId = "host-id",
                lanHostAddr = "192.168.1.20",
            )

        assertTrue(record.matchesLanResumeHost(lanAnnounce(hostClientId = "host-id", mission = "other")))
        assertFalse(record.matchesLanResumeHost(lanAnnounce(hostClientId = "other-id")))
    }

    @Test
    fun clientLanResumeFallsBackToHostNameAndSession() {
        val record =
            MultiplayerResumeRecord(
                updatedAtMs = 1L,
                role = "client",
                transport = "lan",
                game = "d2",
                mission = "d2",
                mode = "coop",
                difficulty = 1,
                levelNum = 1,
                maxPlayers = 4,
                localCallsign = "Wing",
                hostCallsign = "Host",
                lanHostAddr = "192.168.1.20",
            )

        assertTrue(record.matchesLanResumeHost(lanAnnounce(hostClientId = null)))
        assertFalse(record.matchesLanResumeHost(lanAnnounce(hostClientId = null, mission = "other")))
    }

    @Test
    fun onlineCoopPredicatesRequireServerUrl() {
        val hostOnlineCoop =
            MultiplayerResumeRecord(
                updatedAtMs = 1L,
                role = "host",
                transport = "matchmaking",
                game = "d2",
                mission = "d2",
                mode = "coop",
                difficulty = 1,
                levelNum = 1,
                maxPlayers = 4,
                localCallsign = "Host",
                serverUrl = "ws://server",
            )
        val clientOnlineCoop = hostOnlineCoop.copy(role = "client")

        assertTrue(hostOnlineCoop.isHostOnlineCoop())
        assertFalse(hostOnlineCoop.copy(serverUrl = null).isHostOnlineCoop())
        assertTrue(clientOnlineCoop.isClientOnlineCoop())
        assertFalse(clientOnlineCoop.copy(mode = "anarchy").isClientOnlineCoop())
    }

    @Test
    fun onlineClientResumeMatchesLobbyIdBeforeSessionDetails() {
        val record = onlineClientRecord(lobbyId = "saved-lobby")

        assertTrue(record.matchesOnlineLobby(onlineLobby(lobbyId = "saved-lobby", mission = "other")))
        assertFalse(record.matchesOnlineLobby(onlineLobby(lobbyId = "other-lobby", hostCallsign = "Other")))
    }

    @Test
    fun onlineClientResumeFallsBackToHostNameAndSession() {
        val record = onlineClientRecord(lobbyId = null)

        assertTrue(record.matchesOnlineLobby(onlineLobby()))
        assertFalse(record.matchesOnlineLobby(onlineLobby(mission = "other")))
        assertFalse(record.matchesOnlineLobby(onlineLobby(hostCallsign = "Other")))
    }

    @Test
    fun resumedHostsKeepTheMissionAndTheDownloadChoice() {
        val mission =
            MissionScanner.MissionInfo(
                filename = "mine",
                displayName = "Mine",
                levelCount = 4,
                descriptorPath = "mine.mn2",
                wrapperFilename = "mine.zip",
                contentSizeBytes = 512,
                contentSha256 = "a".repeat(64),
            )
        assertTrue(mission.transferable)
        for (offer in listOf(false, true)) {
            val record = hostResumeRecord(2).copy(mission = mission.filename, offerMissionDownload = offer)
            val decoded = checkNotNull(decodeMultiplayerResumeRecord(encodeMultiplayerResumeRecord(record)))
            val settings = decoded.toHostSettings()
            val lan = settings.missionRequirement(mission, missionDownloadSupported = true)
            assertEquals(offer, lan.offerAvailable)
            val online = settings.missionRequirement(mission, missionDownloadSupported = false)
            assertFalse(online.offerAvailable)
            val info = settings.toGameInfoJson(online)
            assertEquals(online, missionRequirementFromGameInfo(info))
        }
    }

    @Test
    fun resumeRecordBuildsOnlineGameInfo() {
        val gameInfo =
            onlineClientRecord()
                .copy(difficulty = 3, levelNum = 5, clientsCanRequestRewind = true)
                .toHostSettings()
                .testGameInfo()

        assertEquals("d2", gameInfo["game"]?.jsonPrimitive?.content)
        assertEquals("coop", gameInfo["mode"]?.jsonPrimitive?.content)
        assertEquals(3, gameInfo["difficulty"]?.jsonPrimitive?.intOrNull)
        assertEquals(5, gameInfo["level_num"]?.jsonPrimitive?.intOrNull)
        assertEquals("true", gameInfo["player_spew_no_expire"]?.jsonPrimitive?.content)
        assertEquals("true", gameInfo["clients_can_request_rewind"]?.jsonPrimitive?.content)
    }

    @Test
    fun newAndResumedHostsPublishTheSameGameplayOptions() {
        val record =
            hostResumeRecord(4).copy(
                mission = "",
                game = "d1",
                coopQol = false,
                duplicateEnergyShields = true,
                fullDeathSpew = false,
                coopBriefings = true,
                allowSecretWarps = false,
                playerSpewNoExpire = true,
                clientsCanRequestRewind = false,
                restrictNonCoopFovToBase = true,
            )
        val settings =
            HostGameSettings(
                game = "d1",
                levelNum = 4,
                coopQol = false,
                duplicateEnergyShields = true,
                fullDeathSpew = false,
                allowSecretWarps = false,
                restrictNonCoopFovToBase = true,
            )
        val fields = settings.testGameInfo()
        assertEquals(fields, record.toHostSettings().testGameInfo())
        assertEquals("", fields["mission"]?.jsonPrimitive?.content)
        assertEquals("true", fields["duplicate_energy_shields"]?.jsonPrimitive?.content)
        assertEquals("false", fields["full_death_spew"]?.jsonPrimitive?.content)
        assertEquals("false", fields["allow_secret_warps"]?.jsonPrimitive?.content)
        assertEquals("true", fields["restrict_noncoop_fov_to_base"]?.jsonPrimitive?.content)
    }

    private fun HostGameSettings.testGameInfo() =
        toGameInfoJson(missionRequirement(MissionScanner.MissionInfo(mission.orEmpty(), "Test mission"), false))

    private fun hostResumeRecord(level: Int): MultiplayerResumeRecord =
        MultiplayerResumeRecord(
            updatedAtMs = 1L,
            role = "host",
            transport = "lan",
            game = "d2",
            mission = "d2",
            mode = "coop",
            difficulty = 1,
            levelNum = level,
            maxPlayers = 4,
            localCallsign = "Miner",
        )

    private fun coopSave(
        level: Int,
        timestamp: Long,
    ): CoopSaveEntry =
        CoopSaveEntry(
            slot = 6,
            level = level,
            timestamp = timestamp,
            numPlayers = 2,
            callsigns = listOf("Miner", "Wing"),
        )

    private fun lanAnnounce(
        hostClientId: String?,
        mission: String = "d2",
    ): LanLobbyAnnounce =
        LanLobbyAnnounce(
            lobbyId = "lobby",
            callsign = "Host",
            game = "d2",
            mission = mission,
            mode = "coop",
            playerCount = 2,
            maxPlayers = 4,
            hostAddress = "192.168.1.20",
            hostClientId = hostClientId,
        )

    private fun onlineClientRecord(lobbyId: String? = "lobby"): MultiplayerResumeRecord =
        MultiplayerResumeRecord(
            updatedAtMs = 1L,
            role = "client",
            transport = "matchmaking",
            game = "d2",
            mission = "d2",
            mode = "coop",
            difficulty = 1,
            levelNum = 1,
            maxPlayers = 4,
            localCallsign = "Wing",
            hostCallsign = "Host",
            serverUrl = "ws://server",
            lobbyId = lobbyId,
        )

    private fun onlineLobby(
        lobbyId: String = "lobby",
        hostCallsign: String = "Host",
        mission: String = "d2",
    ): LobbyInfo =
        LobbyInfo(
            lobbyId = lobbyId,
            hostCallsign = hostCallsign,
            game = "d2",
            playerCount = 1,
            maxPlayers = 4,
            joinable = true,
            gameInfo =
                JsonObject(
                    mapOf(
                        "mission" to JsonPrimitive(mission),
                        "mode" to JsonPrimitive("coop"),
                    ),
                ),
        )
}
