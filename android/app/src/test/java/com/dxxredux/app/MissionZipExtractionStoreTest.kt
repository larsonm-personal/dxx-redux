package com.dxxredux.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import java.io.File
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class MissionZipExtractionStoreTest {
    @Test
    fun metadataTargetsKeepTheSelectedMissionsModDirectoryInScope() {
        val filesDir = File("build/test-mission-zip-extraction/metadata-scoped-mod").absoluteFile
        filesDir.deleteRecursively()
        val archive = File(filesDir, "mods/scoped.zip")
        requireNotNull(archive.parentFile).mkdirs()
        ZipOutputStream(archive.outputStream()).use { zip ->
            zip.writeEntry("missions/single/preview.mn2", missionDescriptor("Preview"))
            zip.writeEntry("missions/single/preview.hog", missionHog())
            zip.writeEntry("missions/other/other.mn2", missionDescriptor("Other"))
            zip.writeEntry("missions/other/other.hog", missionHog())
            zip.writeEntry("mods/PREVIEW/sounds/cue.wav", "owned sound")
            zip.writeEntry("mods/other-extra/other.hxm", "unrelated replacement")
        }
        val scan = requireNotNull(MissionZip.inspect(archive))
        val store = MissionZipExtractionStore(filesDir)
        val record = store.ensureExtracted(archive.name, archive, scan)
        val source = scan.missionSets.single { it.mission.displayName == "Preview" }
        val sibling = scan.missionSets.single { it.mission.displayName == "Other" }
        val setDir = File(filesDir, "set")
        val preview = requireNotNull(store.extractedTarget(archive.absolutePath, setDir, scan, source))
        val other = requireNotNull(store.extractedTarget(archive.absolutePath, setDir, scan, sibling))
        assertEquals(record.rootDir, File(requireNotNull(preview.sourcePath)))
        assertEquals("missions/single/preview.mn2", preview.missionFilename)
        assertEquals(listOf("missions/single/preview.hog"), preview.hogFiles)
        assertEquals(File(record.rootDir, "missions/other"), File(requireNotNull(other.sourcePath)))
        assertEquals("other.mn2", other.missionFilename)
        val cue = File(record.rootDir, "mods/PREVIEW/sounds/cue.wav")
        assertEquals("owned sound", cue.readText())
        assertTrue(cue.delete())
        assertNull(store.extractedTarget(archive.absolutePath, setDir, scan, source))
    }

    @Test
    fun metadataTargetsIncludeOwnedDxaOutsideMissionDirectory() {
        val filesDir = File("build/test-mission-zip-extraction/metadata-dxa").absoluteFile
        filesDir.deleteRecursively()
        val archive = File(filesDir, "mods/preview.zip")
        requireNotNull(archive.parentFile).mkdirs()
        val dxa =
            java.io.ByteArrayOutputStream().use { bytes ->
                ZipOutputStream(bytes).use { it.writeEntry("descent2.ham", "custom weapons") }
                bytes.toByteArray()
            }
        ZipOutputStream(archive.outputStream()).use { zip ->
            zip.writeEntry("missions/preview.mn2", missionDescriptor("Preview"))
            zip.writeEntry("missions/preview.hog", missionHog())
            zip.writeEntry("preview.dxa", dxa)
            zip.writeEntry("other/other.mn2", missionDescriptor("Other"))
            zip.writeEntry("other/other.hog", missionHog())
            zip.writeEntry("other/other.dxa", dxa)
        }
        val scan = requireNotNull(MissionZip.inspect(archive))
        val mission = scan.missionSets.single { it.mission.displayName == "Preview" }
        val setDir = File(filesDir, "set")
        val staged =
            LevelMetadataTargets
                .missionZipTargets(archive.absolutePath, setDir, scan)
                .single { it.displayName == "Preview" }
        assertEquals(listOf("preview.dxa"), staged.assetArchives)
        assertTrue("preview.dxa" in staged.archiveEntries)
        assertFalse("other/other.dxa" in staged.archiveEntries)
        val store = MissionZipExtractionStore(filesDir)
        val record = store.ensureExtracted(archive.name, archive, scan)
        val extracted = requireNotNull(store.extractedTarget(archive.absolutePath, setDir, scan, mission))
        assertEquals(record.rootDir, File(requireNotNull(extracted.sourcePath)))
        assertEquals(listOf("preview.dxa"), extracted.assetArchives)
        assertEquals(listOf("missions/preview.hog"), extracted.hogFiles)
        assertEquals("missions/preview.mn2", extracted.missionFilename)
        assertTrue(File(extracted.sourcePath, extracted.assetArchives.single()).isFile)
    }

    @Test
    fun concurrentManagersDoNotReplaceEachOthersStagingDirectory() {
        val filesDir = File("build/test-mission-zip-extraction/concurrent-publication").absoluteFile
        filesDir.deleteRecursively()
        val archive = File(filesDir, "mods/preview.zip")
        requireNotNull(archive.parentFile).mkdirs()
        writeMissionArchive(archive, emptyList())
        val scan = requireNotNull(MissionZip.inspect(archive))
        val staged = CountDownLatch(1)
        val release = CountDownLatch(1)
        val secondStarted = CountDownLatch(1)
        val secondFinished = CountDownLatch(1)
        val workers = Executors.newFixedThreadPool(2)
        try {
            val first =
                workers.submit<MissionZipExtractionRecord> {
                    MissionZipExtractionStore(
                        filesDir,
                    ).ensureExtracted(archive.name, archive, scan) { done, total, path ->
                        if (total > 0 && done == total && path.isEmpty()) {
                            staged.countDown()
                            check(release.await(10, TimeUnit.SECONDS))
                        }
                    }
                }
            assertTrue(staged.await(10, TimeUnit.SECONDS))
            val second =
                workers.submit<MissionZipExtractionRecord> {
                    secondStarted.countDown()
                    try {
                        MissionZipExtractionStore(filesDir).ensureExtracted(archive.name, archive, scan)
                    } finally {
                        secondFinished.countDown()
                    }
                }
            assertTrue(secondStarted.await(10, TimeUnit.SECONDS))
            assertFalse("A second manager must wait for publication", secondFinished.await(200, TimeUnit.MILLISECONDS))
            release.countDown()
            val firstRecord = first.get(10, TimeUnit.SECONDS)
            val secondRecord = second.get(10, TimeUnit.SECONDS)
            assertEquals(firstRecord.copy(files = firstRecord.files.sortedBy { it.relativePath }), secondRecord)
            assertNotNull(MissionZipExtractionStore(filesDir).freshRecord(archive.name, archive))
            assertTrue(firstRecord.files.all { File(firstRecord.rootDir, it.relativePath).isFile })
        } finally {
            release.countDown()
            workers.shutdownNow()
            workers.awaitTermination(10, TimeUnit.SECONDS)
        }
    }

    @Test
    fun launchFreshnessChecksMetadataWhileIntegrityAuditChecksBytes() {
        val filesDir = File("build/test-mission-zip-extraction/launch-freshness").absoluteFile
        filesDir.deleteRecursively()
        val archive = File(filesDir, "mods/preview.zip")
        requireNotNull(archive.parentFile).mkdirs()
        writeMissionArchive(archive, listOf("docs/readme.txt" to "original"))
        val store = MissionZipExtractionStore(filesDir)
        val record = store.ensureExtracted(archive.name, archive, requireNotNull(MissionZip.inspect(archive)))
        val output = File(record.rootDir, "docs/readme.txt")
        val timestamp = output.lastModified()
        output.writeText("changed!")
        assertTrue(output.setLastModified(timestamp))
        // No content reads on the launch path, including across manager/process reloads
        assertNotNull(MissionZipExtractionStore(filesDir).reusableRecord(archive.name, archive))
        assertNull(store.freshRecord(archive.name, archive))
        assertTrue(output.setLastModified(timestamp + 2000))
        assertNull(store.reusableRecord(archive.name, archive))
    }

    @Test
    fun freshRecordRejectsSameSizeArchiveWithChangedModificationTime() {
        val filesDir = File("build/test-mission-zip-extraction/freshness").absoluteFile
        filesDir.deleteRecursively()
        val modsDir = File(filesDir, "mods").apply { mkdirs() }
        val archive = File(modsDir, "preview.zip")
        ZipOutputStream(archive.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("preview.mn2"))
            zip.write(
                """
                name = Preview
                type = normal
                num_levels = 1
                preview.rl2
                """.trimIndent().toByteArray(),
            )
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("preview.hog"))
            zip.write(missionHog())
            zip.closeEntry()
        }
        val scan = requireNotNull(MissionZip.inspect(archive))
        val store = MissionZipExtractionStore(filesDir)
        val record = store.ensureExtracted(archive.name, archive, scan)

        assertNotNull(store.freshRecord(archive.name, archive))
        val changedTime = record.ownerLastModifiedMs + 2_000L
        check(archive.setLastModified(changedTime))
        assertNull(store.freshRecord(archive.name, archive))
    }

    @Test
    fun freshRecordRejectsChangedArchiveWithRestoredSizeAndModificationTime() {
        val filesDir = File("build/test-mission-zip-extraction/source-content").absoluteFile
        filesDir.deleteRecursively()
        val modsDir = File(filesDir, "mods").apply { mkdirs() }
        val archive = File(modsDir, "preview.zip")
        writeMissionArchive(archive, listOf("docs/readme.txt" to "original"))
        val store = MissionZipExtractionStore(filesDir)
        val originalRecord = store.ensureExtracted(archive.name, archive, requireNotNull(MissionZip.inspect(archive)))
        val originalLength = archive.length()

        writeMissionArchive(archive, listOf("docs/readme.txt" to "changed!"))
        assertEquals(originalLength, archive.length())
        assertTrue(archive.setLastModified(originalRecord.ownerLastModifiedMs))

        assertNull(store.freshRecord(archive.name, archive))
        val replacement = store.ensureExtracted(archive.name, archive, requireNotNull(MissionZip.inspect(archive)))
        assertEquals("changed!", File(replacement.rootDir, "docs/readme.txt").readText())
    }

    @Test
    fun freshRecordRejectsSameSizeExtractedFileReplacement() {
        val filesDir = File("build/test-mission-zip-extraction/output-content").absoluteFile
        filesDir.deleteRecursively()
        val modsDir = File(filesDir, "mods").apply { mkdirs() }
        val archive = File(modsDir, "preview.zip")
        writeMissionArchive(archive, listOf("docs/readme.txt" to "original"))
        val store = MissionZipExtractionStore(filesDir)
        val originalRecord = store.ensureExtracted(archive.name, archive, requireNotNull(MissionZip.inspect(archive)))
        val extracted = File(originalRecord.rootDir, "docs/readme.txt")

        extracted.writeText("changed!")
        assertEquals(8L, extracted.length())

        assertNull(store.freshRecord(archive.name, archive))
        val repaired = store.ensureExtracted(archive.name, archive, requireNotNull(MissionZip.inspect(archive)))
        assertEquals("original", File(repaired.rootDir, "docs/readme.txt").readText())
    }

    @Test
    fun extractedTargetPreservesParsedMissionDisplayName() {
        val filesDir = File("build/test-mission-zip-extraction/display-name").absoluteFile
        filesDir.deleteRecursively()
        val modsDir = File(filesDir, "mods").apply { mkdirs() }
        val archive = File(modsDir, "preview.zip")
        ZipOutputStream(archive.outputStream()).use { zip ->
            zip.writeEntry("preview.mn2", missionDescriptor("Detailed Preview Title"))
            zip.writeEntry("preview.hog", missionHog())
        }
        val scan = requireNotNull(MissionZip.inspect(archive))
        val store = MissionZipExtractionStore(filesDir)
        store.ensureExtracted(archive.name, archive, scan)

        val target = store.extractedTarget(archive.absolutePath, File(filesDir, "set"), scan, scan.missionSets.single())

        assertNotNull(target)
        assertEquals("Detailed Preview Title", target!!.missionDisplayName)
        assertEquals(setOf("normal", "coop"), target.missionModeFlags)
    }

    @Test
    fun outputProjectionRejectsPortablePathCollisionsInEitherOrder() {
        val collisions =
            listOf(
                listOf(file("first", "same.bin"), file("second", "same.bin")),
                listOf(file("upper", "Music/Track.ogg"), file("lower", "music/track.ogg")),
                listOf(file("slash", "docs/readme.txt"), file("backslash", "docs\\readme.txt")),
                listOf(file("dot", "a/../readme.txt"), file("plain", "readme.txt")),
                listOf(file("unicode upper", "\u00c4udio.ogg"), file("unicode lower", "\u00e4udio.ogg")),
                listOf(file("parent file", "data"), file("child", "data/level.rl2")),
                listOf(file("archive song", "missions/descent.sng"), file("generated song", "missions/descent.sng")),
            )
        for (collision in collisions) {
            val forward = collisionMessage(collision)
            val reverse = collisionMessage(collision.reversed())
            assertEquals(forward, reverse)
        }
    }

    @Test
    fun collidingReplacementPreservesPreviousPublishedGeneration() {
        val filesDir = File("build/test-mission-zip-extraction/collision-preserves-generation").absoluteFile
        filesDir.deleteRecursively()
        val modsDir = File(filesDir, "mods").apply { mkdirs() }
        val archive = File(modsDir, "preview.zip")
        writeMissionArchive(archive, listOf("docs/readme.txt" to "original"))
        val originalScan = requireNotNull(MissionZip.inspect(archive))
        val store = MissionZipExtractionStore(filesDir)
        val originalRecord = store.ensureExtracted(archive.name, archive, originalScan)
        val originalReadme = File(originalRecord.rootDir, "docs/readme.txt")
        assertEquals("original", originalReadme.readText())

        writeMissionArchive(
            archive,
            listOf(
                "docs/readme.txt" to "replacement",
                "DOCS/README.TXT" to "collision",
            ),
        )
        assertTrue(archive.setLastModified(originalRecord.ownerLastModifiedMs + 2_000L))
        val collidingScan = requireNotNull(MissionZip.inspect(archive))
        collisionMessage { store.ensureExtracted(archive.name, archive, collidingScan) }

        assertTrue(originalRecord.rootDir.isDirectory)
        assertEquals("original", originalReadme.readText())
        assertFalse(File(originalRecord.rootDir.parentFile, "preview.zip.tmp").exists())
    }

    @Test
    fun generatedRootSongAliasDoesNotCollideWithMissionDirectoryFile() {
        val filesDir = File("build/test-mission-zip-extraction/generated-alias-collision").absoluteFile
        filesDir.deleteRecursively()
        filesDir.mkdirs()
        val archive = File(filesDir, "rooted.zip")
        ZipOutputStream(archive.outputStream()).use { zip ->
            zip.writeEntry("missions/rooted.mn2", missionDescriptor("Rooted"))
            zip.writeEntry("missions/rooted.hog", missionHog())
            zip.writeEntry("custom.sng", "level01.ogg")
            zip.writeEntry("missions/descent.sng", "existing.ogg")
        }
        val scan = requireNotNull(MissionZip.inspect(archive))
        val target = File(filesDir, "target")

        val extracted = extractZipToRoot(archive, target, scan)

        assertEquals("level01.ogg", File(target, "descent.sng").readText())
        assertEquals("existing.ogg", File(target, "missions/descent.sng").readText())
        assertEquals("custom.sng", extracted.single { it.relativePath == "descent.sng" }.sourceEntryPath)
    }

    @Test
    fun exposesOnlySelectedRebirthSiblingToMissionDirectory() {
        val filesDir = File("build/test-mission-zip-extraction/rebirth-variant").absoluteFile
        filesDir.deleteRecursively()
        filesDir.mkdirs()
        val archive = File(filesDir, "variants.zip")
        ZipOutputStream(archive.outputStream()).use { zip ->
            for (variant in listOf("D2X", "DOS", "REBIRTH")) {
                zip.writeEntry("$variant/ULTERIOR.mn2", missionDescriptor("Ulterior"))
                zip.writeEntry("$variant/ULTERIOR.hog", missionHog())
                zip.writeEntry("$variant/descent2.s22", "$variant sound bank")
            }
            zip.writeEntry("BONUS.mn2", missionDescriptor("Bonus mission"))
            zip.writeEntry("BONUS.hog", missionHog())
            zip.writeEntry("TEST/EXITD2V.mn2", missionDescriptor("Test mission"))
            zip.writeEntry("TEST/EXITD2V.hog", missionHog())
        }
        val scan = requireNotNull(MissionZip.inspect(archive))
        val target = File(filesDir, "target")

        extractZipToRoot(archive, target, scan)

        assertTrue(File(target, "missions/REBIRTH/ULTERIOR.mn2").isFile)
        assertTrue(File(target, "missions/REBIRTH/ULTERIOR.hog").isFile)
        assertTrue(File(target, "missions/BONUS.mn2").isFile)
        assertTrue(File(target, "missions/BONUS.hog").isFile)
        assertFalse(File(target, "missions/D2X").exists())
        assertFalse(File(target, "missions/DOS").exists())
        assertFalse(File(target, "missions/TEST").exists())
        assertTrue(File(target, "D2X/ULTERIOR.mn2").isFile)
        assertTrue(File(target, "DOS/ULTERIOR.mn2").isFile)
        assertTrue(File(target, "TEST/EXITD2V.mn2").isFile)

        val store = MissionZipExtractionStore(filesDir)
        val record = store.ensureExtracted(archive.name, archive, scan)
        val pack = requireNotNull(missionLaunchPackage("variants", scan, record, "d2", false))
        val catalog = MissionLaunchCatalog(listOf(pack))
        val rebirth = requireNotNull(catalog.resolveLegacy("ULTERIOR", "d2"))
        val bonus = requireNotNull(catalog.resolveLegacy("BONUS", "d2"))
        assertEquals(2, catalog.missions.size)
        assertTrue(catalog.resourcesFor(rebirth).any { it.virtualPath == "REBIRTH/descent2.s22" })
        assertFalse(
            catalog.resourcesFor(rebirth).any {
                it.virtualPath.startsWith("DOS/") ||
                    it.virtualPath.startsWith("D2X/")
            },
        )
        assertFalse(catalog.resourcesFor(bonus).any { it.virtualPath.endsWith("descent2.s22") })
    }

    @Test
    fun rejectsCaseFoldedMissionTextureCollisions() {
        val root =
            java.nio.file.Files
                .createTempDirectory("xl-texture-collision")
                .toFile()
        try {
            val archive = File(root, "textures.zip")
            writeMissionArchive(
                archive,
                listOf(
                    "mods/preview/textures/CEIL002.TGA" to "first",
                    "mods/preview/textures/ceil002.tga" to "second",
                ),
            )
            val scan = requireNotNull(MissionZip.inspect(archive))
            val message = collisionMessage { extractZipToRoot(archive, File(root, "output"), scan) }
            assertTrue(message.contains("colliding", ignoreCase = true))
        } finally {
            root.deleteRecursively()
        }
    }

    private fun file(
        sourcePath: String,
        relativePath: String,
    ): ArchiveOutputProjection = ArchiveOutputProjection(sourcePath, relativePath, false)

    private fun collisionMessage(projections: List<ArchiveOutputProjection>): String =
        collisionMessage { validateArchiveOutputProjections(projections, "test archive") }

    private fun collisionMessage(block: () -> Unit): String =
        try {
            block()
            fail("Expected an archive output collision")
            ""
        } catch (expected: IllegalArgumentException) {
            requireNotNull(expected.message)
        }

    private fun writeMissionArchive(
        archive: File,
        extras: List<Pair<String, String>>,
    ) {
        ZipOutputStream(archive.outputStream()).use { zip ->
            zip.writeEntry("preview.mn2", missionDescriptor("Preview"))
            zip.writeEntry("preview.hog", missionHog())
            for ((path, contents) in extras) zip.writeEntry(path, contents)
        }
    }

    private fun missionDescriptor(name: String): String =
        """
        name = $name
        type = normal
        normal = yes
        coop = yes
        num_levels = 1
        preview.rl2
        """.trimIndent()

    private fun ZipOutputStream.writeEntry(
        path: String,
        contents: String,
    ) = writeEntry(path, contents.toByteArray())

    private fun ZipOutputStream.writeEntry(
        path: String,
        contents: ByteArray,
    ) {
        putNextEntry(ZipEntry(path))
        write(contents)
        closeEntry()
    }

    private fun missionHog(): ByteArray =
        java.io.ByteArrayOutputStream().use { output ->
            output.write("DHF".toByteArray(Charsets.US_ASCII))
            output.write("preview.rl2".toByteArray(Charsets.US_ASCII).copyOf(13))
            output.write(byteArrayOf(1, 0, 0, 0, 0))
            output.toByteArray()
        }
}
