package com.dxxredux.app

import com.dxxredux.app.CustomAudioSetManager.AudioSet
import org.apache.commons.compress.archivers.sevenz.SevenZArchiveEntry
import org.apache.commons.compress.archivers.sevenz.SevenZOutputFile
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class CustomAudioImportStorageTest {
    @get:Rule
    val temporaryFolder = TemporaryFolder()

    private fun manager() = CustomAudioSetManager(temporaryFolder.root)

    private fun publishTracks(
        attemptDir: File,
        setDir: File,
        imported: List<String>,
    ) {
        val audio = manager()
        val original = setDir.list()?.toList()
        if (original != null) audio.addSet(AudioSet(setDir.name, "Original", original))
        audio.importTracks(
            AudioSet(setDir.name, "Incoming", imported),
            append = original != null,
            staged = imported.associateWith { File(attemptDir, it) },
        )
        assertEquals(original.orEmpty() + imported, manager().getSets().single().files)
    }

    @Test
    fun appendingLinkedAudioPreservesCurrentSettingsAndTrackMetadata() {
        val importer = manager()
        val existing =
            AudioSet(
                "set",
                "Original",
                listOf("one.ogg"),
                order = 3,
                embeddedTrackNames = mapOf("one.ogg" to "First"),
                referencedUris = mapOf("one.ogg" to "content://first"),
            )
        importer.addSet(existing)
        manager().setEnabled("set", false)
        val next =
            AudioSet(
                "set",
                "Incoming",
                listOf("two.flac"),
                trackNames = mapOf("two.flac" to "Second"),
                trackConfidences = mapOf("two.flac" to 0.875f),
                trackNumbers = mapOf("two.flac" to 2),
                referencedUris = mapOf("two.flac" to "content://second"),
            )
        importer.importTracks(next, append = true, staged = emptyMap())
        val expected =
            existing.copy(
                files = existing.files + next.files,
                enabled = false,
                trackNames = next.trackNames,
                trackConfidences = next.trackConfidences,
                trackNumbers = next.trackNumbers,
                referencedUris = existing.referencedUris + next.referencedUris,
            )
        assertEquals(expected, importer.getSets().single())
        assertEquals(expected, manager().getSets().single())
    }

    @Test
    fun removedTargetIsNotRecreatedByAnImportInProgress() {
        val importer = manager()
        importer.addSet(AudioSet("set", "Original", listOf("old.ogg")))
        val file = temporaryFolder.newFile("new.mp3")
        manager().removeSet("set")
        val failure =
            runCatching {
                importer.importTracks(
                    AudioSet("set", "Incoming", listOf(file.name)),
                    append = true,
                    staged = mapOf(file.name to file),
                )
            }
        assertTrue(failure.exceptionOrNull() is IllegalStateException)
        assertTrue(file.exists())
        assertFalse(importer.setDir("set").exists())
        assertTrue(manager().getSets().isEmpty())
    }

    @Test
    fun aLaterToggleCannotOverwriteAnAppendFromAnotherScreen() {
        val picker = manager()
        picker.addSet(AudioSet("set", "Music", listOf("one.ogg")))
        val file = temporaryFolder.newFile("two.mp3")
        manager().importTracks(
            AudioSet("set", "Incoming", listOf(file.name)),
            append = true,
            staged = mapOf(file.name to file),
        )
        picker.setEnabled("set", false)
        val saved = manager().getSets().single()
        assertFalse(saved.enabled)
        assertEquals(listOf("one.ogg", "two.mp3"), saved.files)
        assertEquals(saved, picker.getSets().single())
    }

    @Test
    fun failureToSaveLeavesTheInMemoryCatalogUntouched() {
        val audio = manager()
        val original = AudioSet("set", "Music", listOf("one.ogg"))
        audio.addSet(original)
        val catalog = File(temporaryFolder.root, "custom_audio_sets.json")
        assertTrue(catalog.delete())
        assertTrue(catalog.mkdir())
        assertTrue(runCatching { audio.setEnabled("set", false) }.isFailure)
        assertEquals(listOf(original), audio.getSets())
    }

    @Test
    fun acceptsOriginalDosTrackNamesFromZip() {
        val archive = temporaryFolder.newFile("legacy.zip")
        val name = "caf\u00e9.ogg"
        ZipOutputStream(archive.outputStream(), charset("IBM437")).use { output ->
            output.putNextEntry(ZipEntry("disc/$name"))
            output.write(byteArrayOf(1, 2, 3))
            output.closeEntry()
        }
        val folder = temporaryFolder.newFolder("legacy")
        assertEquals(listOf(name), extractZipAudio(archive.inputStream(), folder) { })
        assertArrayEquals(byteArrayOf(1, 2, 3), File(folder, name).readBytes())
    }

    @Test
    fun zipAndSevenZImportTheSameTracksAndReportTheirSizes() {
        val entries =
            mapOf(
                "disc/intro.OGG" to byteArrayOf(1, 2, 3),
                "ignored.txt" to byteArrayOf(4),
                "disc\\second.flac" to byteArrayOf(5, 6),
            )
        val zip = temporaryFolder.newFile("tracks.zip")
        ZipOutputStream(zip.outputStream()).use { output ->
            for ((name, bytes) in entries) {
                output.putNextEntry(ZipEntry(name))
                output.write(bytes)
                output.closeEntry()
            }
        }
        val sevenZ = temporaryFolder.newFile("tracks.7z")
        SevenZOutputFile(sevenZ).use { output ->
            for ((path, bytes) in entries) {
                output.putArchiveEntry(
                    SevenZArchiveEntry().apply {
                        name = path
                        size = bytes.size.toLong()
                    },
                )
                output.write(bytes)
                output.closeArchiveEntry()
            }
        }
        for (archive in listOf(zip, sevenZ)) {
            val folder = temporaryFolder.newFolder(archive.extension)
            val reported = mutableMapOf<String, Long>()
            val progress: (LauncherCopyProgress) -> Unit = { reported[it.label] = it.bytesDone }
            val tracks =
                if (archive == zip) {
                    extractZipAudio(zip.inputStream(), folder, progress)
                } else {
                    extractSevenZAudio(sevenZ, folder, progress)
                }
            assertEquals(listOf("intro.OGG", "second.flac"), tracks)
            assertEquals(tracks.toSet(), folder.list()!!.toSet())
            assertArrayEquals(entries.getValue("disc/intro.OGG"), File(folder, "intro.OGG").readBytes())
            assertArrayEquals(entries.getValue("disc\\second.flac"), File(folder, "second.flac").readBytes())
            assertEquals(mapOf("intro.OGG" to 3L, "second.flac" to 2L), reported)
        }
    }

    @Test
    fun failedAttemptCleanupPreservesExistingSet() {
        val setDir = File(temporaryFolder.root, "custom_music/set-a")
        assertTrue(setDir.mkdirs())
        val existingTrack = File(setDir, "existing.ogg")
        val existingBytes = byteArrayOf(1, 2, 3, 4)
        existingTrack.writeBytes(existingBytes)

        val attemptDir = createCopiedAudioImportAttemptDir(setDir)
        assertTrue(attemptDir.isDirectory)
        File(attemptDir, "partial.ogg").writeBytes(byteArrayOf(9, 9))
        assertTrue(attemptDir.deleteRecursively())

        assertTrue(setDir.isDirectory)
        assertArrayEquals(existingBytes, existingTrack.readBytes())
        assertFalse(File(setDir, "partial.ogg").exists())
    }

    @Test
    fun emptyAttemptDoesNotPublishNewSet() {
        val setDir = File(temporaryFolder.root, "custom_music/set-new")
        val attemptDir = createCopiedAudioImportAttemptDir(setDir)

        assertTrue(attemptDir.deleteRecursively())

        assertFalse(setDir.exists())
    }

    @Test
    fun publishingAttemptAppendsWithoutRemovingExistingTrack() {
        val setDir = File(temporaryFolder.root, "custom_music/set-a")
        assertTrue(setDir.mkdirs())
        val existingTrack = File(setDir, "existing.ogg")
        val existingBytes = byteArrayOf(1, 2, 3, 4)
        existingTrack.writeBytes(existingBytes)
        val attemptDir = createCopiedAudioImportAttemptDir(setDir)
        File(attemptDir, "added.ogg").writeBytes(byteArrayOf(5, 6, 7))

        publishTracks(attemptDir, setDir, listOf("added.ogg"))
        attemptDir.deleteRecursively()

        assertArrayEquals(existingBytes, existingTrack.readBytes())
        assertArrayEquals(byteArrayOf(5, 6, 7), File(setDir, "added.ogg").readBytes())
        assertFalse(attemptDir.exists())
    }

    @Test
    fun publishingANewSetExcludesFilesFromAnInterruptedArchive() {
        val setDir = File(temporaryFolder.root, "custom_music/clean")
        val attempt = createCopiedAudioImportAttemptDir(setDir)
        File(attempt, "completed.ogg").writeText("complete")
        File(attempt, "partial.ogg").writeText("partial")
        publishTracks(attempt, setDir, listOf("completed.ogg"))
        assertEquals(listOf("completed.ogg"), setDir.list()!!.toList())
    }

    @Test
    fun aMissingTrackCannotLeaveHalfAnAppend() {
        val setDir = temporaryFolder.newFolder("custom_music", "existing")
        File(setDir, "old.mp3").writeText("keep")
        val attempt = createCopiedAudioImportAttemptDir(setDir)
        File(attempt, "first.mp3").writeText("first")
        val failure =
            runCatching {
                publishTracks(attempt, setDir, listOf("first.mp3", "missing.mp3"))
            }
        assertTrue(failure.isFailure)
        assertEquals(listOf("old.mp3"), setDir.list()!!.toList())
        assertEquals("first", File(attempt, "first.mp3").readText())
        assertEquals(listOf("old.mp3"), manager().getSets().single().files)
    }

    @Test
    fun collisionPreflightRejectsExistingAndAttemptNamesCaseInsensitively() {
        val setDir = File(temporaryFolder.root, "custom_music/set-a")
        assertTrue(setDir.mkdirs())
        File(setDir, "existing.ogg").writeBytes(byteArrayOf(1))

        assertEquals(
            "EXISTING.OGG",
            findAudioImportCollision(setDir, emptyList(), listOf("EXISTING.OGG")),
        )
        assertEquals(
            "track.OGG",
            findAudioImportCollision(setDir, emptyList(), listOf("Track.ogg", "track.OGG")),
        )
        assertEquals(
            "linked.flac",
            findAudioImportCollision(setDir, listOf("Linked.FLAC"), listOf("linked.flac")),
        )
        assertNull(findAudioImportCollision(setDir, listOf("linked.flac"), listOf("new.mp3")))
    }
}
