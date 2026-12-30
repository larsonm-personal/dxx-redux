package com.dxxredux.app

import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class RobotPreviewRequestStoreTest {
    @get:Rule val temporaryFolder = TemporaryFolder()

    @Test
    fun baseRequestDoesNotRequireMissionOrLevelContext() {
        val root = temporaryFolder.root
        val cacheDir = File(root, "cache").apply { mkdirs() }
        val dataDir = File(root, "data").apply { mkdirs() }

        val launch = RobotPreviewRequestStore.createBase(cacheDir, "d1", dataDir, 23, "Robot 23")
        val request = JSONObject(launch.requestFile.readText())
        val runtime = RobotPreviewRequestStore.validateForLaunch(cacheDir, launch.requestFile.absolutePath, "d1")

        assertTrue(request.getBoolean("base_game"))
        assertEquals("base_game", request.getString("source_type"))
        assertEquals(0, request.getInt("level_num"))
        assertFalse(request.has("level_file"))
        assertEquals(23, runtime.robotNumber)
    }

    @Test
    fun failedStartOnlyRemovesItsOwnRequest() {
        val cache = temporaryFolder.newFolder("cache")
        val data = temporaryFolder.newFolder("data")

        fun create() = RobotPreviewRequestStore.createBase(cache, "d2", data, 1, "Robot 1")

        lateinit var started: PreviewLaunchRequest
        runBlocking { launchPreviewRequest(cache, ::create) { started = it } }
        lateinit var failed: PreviewLaunchRequest
        val failure =
            assertThrows(IllegalStateException::class.java) {
                runBlocking {
                    launchPreviewRequest(cache, ::create) {
                        failed = it
                        error("No activity")
                    }
                }
            }

        assertEquals("No activity", failure.message)
        assertFalse(failed.requestFile.parentFile!!.exists())
        assertTrue(started.requestFile.isFile)
        assertTrue(started.delete(cache))
    }

    @Test
    fun cancellationBeforeTheUiReceivesTheRequestReleasesTheDirectory() {
        val cache = temporaryFolder.newFolder("cache")
        val data = temporaryFolder.newFolder("data")
        lateinit var prepared: PreviewLaunchRequest
        runBlocking {
            launch {
                launchPreviewRequest(
                    cache,
                    prepare = {
                        prepared = RobotPreviewRequestStore.createBase(cache, "d1", data, 1, "Robot 1")
                        cancel()
                        prepared
                    },
                    start = { error("Cancelled preview must not launch") },
                )
            }.join()
        }
        assertFalse(prepared.requestFile.parentFile!!.exists())
    }

    @Test
    fun missingBaseDataPathCannotDefaultToTheWorkingDirectory() {
        val cache = temporaryFolder.newFolder("cache")
        val data = temporaryFolder.newFolder("data")
        val file = RobotPreviewRequestStore.createBase(cache, "d2", data, 1, "Robot 1").requestFile
        val request = JSONObject(file.readText())
        request.remove("data_dir")
        file.writeText(request.toString())
        assertThrows(IllegalArgumentException::class.java) {
            RobotPreviewRequestStore.validateForLaunch(cache, file.path, "d2")
        }
    }

    @Test
    fun baseRobotBrowserIsAvailableFromCoreDataFiles() {
        assertEquals("d1", RobotPreviewRequestStore.baseGameForFile("DESCENT.HOG"))
        assertEquals("d1", RobotPreviewRequestStore.baseGameForFile("descent.pig"))
        assertEquals("d2", RobotPreviewRequestStore.baseGameForFile("descent2.hog"))
        assertEquals("d2", RobotPreviewRequestStore.baseGameForFile("descent2.ham"))
        assertEquals(null, RobotPreviewRequestStore.baseGameForFile("water.pig"))
    }

    @Test
    fun requestRetainsRobotAndSourceLevelContext() {
        val root = temporaryFolder.root
        val cacheDir = File(root, "cache").apply { mkdirs() }
        val dataDir = File(root, "data").apply { mkdirs() }
        val level = File(dataDir, "preview.rl2").apply { writeBytes(byteArrayOf(1, 2, 3)) }
        val item = robotItem(60)
        val row = previewLevelRow(level.name, item)
        val target =
            LevelMetadataTarget(
                displayName = level.name,
                game = GameFileFormats.GAME_D2,
                sourceType = "level",
                sourcePath = level.path,
                dataDir = dataDir.path,
                levelFile = level.name,
            )

        val launch = RobotPreviewRequestStore.create(cacheDir, target, row, item, "Lou Guard (Robot 60)")
        val request = JSONObject(launch.requestFile.readText())
        val runtime = RobotPreviewRequestStore.validateForLaunch(cacheDir, launch.requestFile.absolutePath, "d2")

        assertEquals("dxx-robot-preview-request-v1", request.getString("schema"))
        assertEquals(level.name, request.getString("level_file"))
        assertEquals(60, request.getInt("robot_number"))
        assertEquals("Lou Guard (Robot 60)", runtime.robotLabel)
        assertEquals(dataDir.canonicalFile, runtime.dataDir)
        assertTrue(RobotPreviewRequestStore.delete(cacheDir, launch.requestFile.absolutePath))
        assertFalse(launch.requestFile.parentFile!!.exists())
    }

    @Test
    fun sourceLevelIsTheLevelThatContainsTheReplacement() {
        val wanted = robotItem(60)
        val unrelated = previewLevelRow("level1.rl2", robotItem(4))
        val source = previewLevelRow("level4.rl2", wanted)

        val failed = source.copy(levelFile = "failed.rl2", status = "failed")
        val unnamed = source.copy(levelFile = "")
        val candidates = listOf(unrelated, failed, unnamed, source)
        assertEquals(source, RobotPreviewRequestStore.findSourceLevel(candidates, wanted))
        assertEquals(listOf(unrelated, source), RobotPreviewRequestStore.navigationEntries(candidates).map { it.first })
    }

    @Test
    fun missionNavigationIsIndependentOfStartingRobotAndPreservesVariants() {
        val root = temporaryFolder.root
        val cacheDir = File(root, "cache").apply { mkdirs() }
        val dataDir = File(root, "data").apply { mkdirs() }
        val level = File(dataDir, "early.rl2").apply { writeBytes(byteArrayOf(1)) }
        val earlyRobot = robotItem(4)
        val laterRobot = robotItem(60)
        val variant = earlyRobot.copy(fields = earlyRobot.fields.map { it.copy(mod = 300) })
        val early = previewLevelRow(level.name, earlyRobot)
        val later = previewLevelRow("later.rl2", laterRobot)
        val variantLevel = previewLevelRow("variant.rl2", variant)
        val levels = listOf(early, later, early.copy(levelFile = "duplicate.rl2"), variantLevel)
        val target =
            LevelMetadataTarget(
                displayName = level.name,
                game = "d2",
                sourceType = "level",
                sourcePath = level.path,
                dataDir = dataDir.path,
                levelFile = level.name,
            )
        val requests =
            listOf(early to earlyRobot, later to laterRobot, variantLevel to variant).map { (row, item) ->
                val launch = RobotPreviewRequestStore.create(cacheDir, target, row, item, item.label, levels)
                JSONObject(launch.requestFile.readText())
            }
        val entries = requests.first().getJSONArray("robot_navigation")
        assertEquals(3, entries.length())
        assertEquals("early.rl2", entries.getJSONObject(0).getString("level_file"))
        assertEquals("later.rl2", entries.getJSONObject(1).getString("level_file"))
        assertEquals("variant.rl2", entries.getJSONObject(2).getString("level_file"))
        requests.forEachIndexed { index, request ->
            assertEquals(entries.toString(), request.getJSONArray("robot_navigation").toString())
            assertEquals(index, request.getInt("robot_navigation_index"))
        }
    }

    private fun robotItem(number: Int) =
        LevelMetadataReplacementItem(
            kind = "robot",
            number = number,
            label = "Robot $number",
            summary = "1 change",
            fields =
                listOf(
                    LevelMetadataReplacement(
                        kind = "strength",
                        label = "Strength",
                        baseGame = 100,
                        mod = 200,
                    ),
                ),
        )
}
