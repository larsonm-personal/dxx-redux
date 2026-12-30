package com.dxxredux.app

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class LevelPreviewRequestStoreTest {
    @get:Rule val temporaryFolder = TemporaryFolder()

    @Test
    fun directHogRequestMountsAdjacentMissionDescriptor() {
        val root = temporaryFolder.root
        val cacheDir = File(root, "cache").apply { mkdirs() }
        val dataDir = File(root, "data").apply { mkdirs() }
        val hog = File(dataDir, "chaos.hog").apply { writeBytes(byteArrayOf(1, 2, 3)) }
        File(dataDir, "chaos.msn").writeText(
            "name = Total Chaos\ntype = anarchy\nnum_levels = 1\nchaos1.rdl\n",
        )
        val metadata =
            GameFileMetadata.Summary(
                format = "HOG",
                scope = "Mission archive",
                game = "D1",
                detailRows = emptyList(),
                categories = emptyList(),
                contents = listOf(GameFileMetadata.EntrySummary("chaos1.rdl", 1, "D1 level")),
            )
        val target = requireNotNull(LevelMetadataTargets.directFile(hog, dataDir, metadata))

        val launch = LevelPreviewRequestStore.create(cacheDir, target, previewLevelRow("chaos1.rdl"))
        val request = JSONObject(launch.requestFile.readText())

        assertEquals(hog.canonicalPath, request.getString("hog_path"))
        assertEquals(dataDir.canonicalPath, request.getString("extra_data_dir"))
        assertEquals("chaos.msn", request.getString("mission_filename"))
        assertEquals("anarchy", request.getString("mission_type"))
    }

    @Test
    fun requestUsesCanonicalInputsAndIsolatedWriteDirectory() {
        val root = temporaryFolder.root
        val cacheDir = File(root, "cache").apply { mkdirs() }
        val dataDir = File(root, "data").apply { mkdirs() }
        val level = File(dataDir, "preview.rl2").apply { writeBytes(byteArrayOf(1, 2, 3)) }
        val target =
            LevelMetadataTarget(
                displayName = level.name,
                game = GameFileFormats.GAME_D2,
                sourceType = "level",
                sourcePath = level.path,
                dataDir = dataDir.path,
                levelFile = level.name,
            )
        val row = previewLevelRow(level.name)

        val launch = LevelPreviewRequestStore.create(cacheDir, target, row)
        val request = JSONObject(launch.requestFile.readText())
        val writeDir = File(request.getString("preview_write_dir"))

        assertEquals("dxx-level-preview-request-v1", request.getString("schema"))
        assertEquals(level.canonicalPath, request.getString("source_path"))
        assertEquals(dataDir.canonicalPath, request.getString("data_dir"))
        assertEquals(level.name, request.getString("level_file"))
        assertEquals(1, request.getInt("level_num"))
        assertFalse(request.getBoolean("secret_level"))
        assertTrue(writeDir.isDirectory)
        assertEquals(launch.requestFile.parentFile!!.canonicalFile, writeDir.parentFile!!.canonicalFile)
        val runtime = LevelPreviewRequestStore.validateForLaunch(cacheDir, launch.requestFile.absolutePath, "d2")
        assertEquals(dataDir.canonicalFile, runtime.dataDir)
        assertTrue(LevelPreviewRequestStore.delete(cacheDir, launch.requestFile.absolutePath))
        assertFalse(launch.requestFile.parentFile!!.exists())
    }

    @Test
    fun requestMountsManagedDescriptorDirectoryAlongsideRootHog() {
        val root = temporaryFolder.root
        val cacheDir = File(root, "cache").apply { mkdirs() }
        val dataDir = File(root, "data").apply { mkdirs() }
        val descriptorDir = File(dataDir, ".content/vertigo/payload/missions").apply { mkdirs() }
        val descriptor = File(descriptorDir, "d2x.mn2").apply { writeText("name = Vertigo") }
        val hog = File(dataDir, "d2x.hog").apply { writeBytes(byteArrayOf(1, 2, 3)) }
        val target =
            LevelMetadataTarget(
                displayName = descriptor.name,
                game = GameFileFormats.GAME_D2,
                sourceType = "hog",
                sourcePath = hog.path,
                dataDir = dataDir.path,
                extraDataDir = descriptorDir.path,
                missionName = "d2x",
                missionFilename = descriptor.name,
                levelFile = "d2xlvl01.rl2",
            )

        val launch = LevelPreviewRequestStore.create(cacheDir, target, previewLevelRow("d2xlvl01.rl2"))
        val request = JSONObject(launch.requestFile.readText())

        assertEquals(hog.canonicalPath, request.getString("hog_path"))
        assertEquals(descriptorDir.canonicalPath, request.getString("extra_data_dir"))
        assertEquals("d2x.mn2", request.getString("mission_filename"))
    }

    @Test
    fun failedRequestLeavesNoWorkingDirectoryAndPreservesOtherPreviews() {
        val cache = temporaryFolder.newFolder("cache")
        val data = temporaryFolder.newFolder("data")
        val level = File(data, "level.rl2").apply { writeText("level") }
        val target =
            LevelMetadataTarget(
                displayName = level.name,
                game = "d2",
                sourceType = "level",
                sourcePath = level.path,
                dataDir = data.path,
                levelFile = level.name,
            )
        val row = previewLevelRow(level.name)
        val existing = LevelPreviewRequestStore.create(cache, target, row).requestFile
        val invalid = target.copy(archivePath = File(data, "missing.zip").path)
        assertThrows(IllegalArgumentException::class.java) { LevelPreviewRequestStore.create(cache, invalid, row) }
        assertEquals(
            listOf(existing.parentFile),
            existing.parentFile!!
                .parentFile!!
                .listFiles()!!
                .toList(),
        )
        assertTrue(existing.isFile)
        assertFalse(RobotPreviewRequestStore.delete(cache, existing.path))
    }

    @Test
    fun cleanupRefusesARequestOutsidePreviewCache() {
        val root = temporaryFolder.root
        val cacheDir = File(root, "cache").apply { mkdirs() }
        val outside = File(root, "request.json").apply { writeText("keep") }

        assertFalse(LevelPreviewRequestStore.delete(cacheDir, outside.absolutePath))
        assertTrue(outside.isFile)
    }
}
