package com.dxxredux.app

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.io.IOException

class AudioSourceManagerPersistenceTest {
    @get:Rule val temporaryFolder = TemporaryFolder()

    @Test
    fun failedWriteDoesNotLeaveAnUnpublishedSourceInMemory() {
        val blocker = temporaryFolder.newFile("blocked")
        val manager = AudioSourceManager(blocker)
        val source = testDisc("unpublished")
        assertTrue(runCatching { manager.addSource(source) }.isFailure)
        assertTrue(manager.getSources().isEmpty())

        check(blocker.delete() && blocker.mkdir())
        val accepted = testDisc("accepted")
        manager.addSource(accepted)
        assertEquals(listOf(accepted), AudioSourceManager(blocker).getSources())
    }

    @Test
    fun malformedRegistryCannotBeOverwrittenByAnUnrelatedEdit() {
        val root = temporaryFolder.root
        val manager = AudioSourceManager(root)
        manager.addSource(testDisc("one"))
        val registry = manager.registryFile()
        val original = registry.readText()
        registry.writeText("incomplete")
        val edit = runCatching { manager.addSource(testDisc("two")) }
        assertTrue(edit.isFailure)
        assertEquals("incomplete", registry.readText())
        registry.writeText(original)
        manager.addSource(testDisc("three"))
        assertEquals(listOf("one", "three"), AudioSourceManager(root).getSources().map { it.id })
    }

    @Test
    fun startupPruningDoesNotRewriteAnUnreadableRegistry() {
        val root = temporaryFolder.root
        val registry = AudioSourceManager(root).registryFile().apply { writeText("incomplete") }
        val manager = AudioSourceManager(root)
        assertTrue(manager.getSources().isEmpty())
        assertTrue(manager.pruneMissingSources().isEmpty())
        assertEquals("incomplete", registry.readText())
    }

    private fun testDisc(id: String) =
        AudioSourceManager.AudioSource(
            id = id,
            cuePath = "$id.cue",
            binPaths = listOf("$id.bin"),
            discLabel = id,
            discId = "unknown",
            trackCount = 2,
            audioTrackCount = 1,
            legacyDiscId = 0L,
        )

    @Test
    fun importedCdAudioTracksContributeToFingerprintInventory() {
        fun source(
            id: String,
            audioTracks: Int,
        ) = AudioSourceManager.AudioSource(
            id = id,
            cuePath = "$id.cue",
            binPaths = listOf("$id.bin"),
            discLabel = id,
            discId = "unknown",
            trackCount = audioTracks + 1,
            audioTrackCount = audioTracks,
            legacyDiscId = 0L,
        )

        assertEquals(13, countImportedCdAudioTracks(listOf(source("macplay", 13))))
        assertEquals(15, countImportedCdAudioTracks(listOf(source("macplay", 13), source("other", 2))))
    }

    @Test
    fun fileSetScopedRegistriesKeepSourcesIsolated() {
        val filesDir = temporaryFolder.root
        val setA = File(filesDir, "sets/a").apply { mkdirs() }
        val setB = File(filesDir, "sets/b").apply { mkdirs() }
        val managerA = AudioSourceManager(filesDir, setA)
        val managerB = AudioSourceManager(filesDir, setB)
        val source =
            AudioSourceManager.AudioSource(
                id = "set-a-disc",
                cuePath = "disc.cue",
                binPaths = listOf("disc.bin"),
                discLabel = "Set A",
                discId = "unknown",
                trackCount = 2,
                audioTrackCount = 1,
                legacyDiscId = 0L,
            )
        managerA.addSource(source)

        assertEquals(listOf("set-a-disc"), AudioSourceManager(filesDir, setA).getSources().map { it.id })
        assertTrue(managerB.getSources().isEmpty())
        assertTrue(File(setA, ".content/audio/audio_sources.json").isFile)
        assertEquals(false, File(setB, ".content/audio/audio_sources.json").exists())
        assertEquals(false, File(filesDir, "audio_sources.json").exists())
    }

    @Test
    fun managedCueBundleRemainsRegisteredWhenItsContentEntryIsDisabled() {
        val filesDir = temporaryFolder.root
        val setDir = File(filesDir, "sets/default").apply { mkdirs() }
        File(setDir, "disc.cue").writeText("FILE disc.bin BINARY\n  TRACK 01 MODE1/2352\n")
        File(setDir, "disc.bin").writeText("disc")
        val contentManager = FileSetContentManager(setDir)
        val contentId =
            contentManager
                .reconcile()
                .entries
                .single()
                .id
        val audioManager = AudioSourceManager(filesDir, setDir)
        val source =
            AudioSourceManager.AudioSource(
                id = "managed-disc",
                cuePath = "disc.cue",
                binPaths = listOf("disc.bin"),
                discLabel = "Managed disc",
                discId = "unknown",
                trackCount = 2,
                audioTrackCount = 1,
                legacyDiscId = 0L,
            )
        audioManager.addSource(source)

        assertTrue(audioManager.writePlaylist())
        contentManager.setEnabled(contentId, false)
        assertTrue(audioManager.pruneMissingSources(setDir).isEmpty())
        assertEquals(listOf("managed-disc"), audioManager.getSources().map { it.id })
        assertFalse(audioManager.writePlaylist())
    }

    @Test
    fun savesMultipleBinContentUris() {
        val filesDir = temporaryFolder.root

        val manager = AudioSourceManager(filesDir)
        val source =
            AudioSourceManager.AudioSource(
                id = "multi-bin-saf",
                cuePath = "disc.cue",
                binPaths = listOf("disc-a.bin", "disc-b.bin"),
                discLabel = "Multi",
                discId = "unknown",
                trackCount = 12,
                audioTrackCount = 11,
                audioTrackNumbers = (2..12).toList(),
                legacyDiscId = 0L,
                binContentUris = listOf("content://disc-a", "content://disc-b"),
                cueContentUri = "content://disc-cue",
            )
        manager.addSource(source)

        val saved = JSONObject(File(filesDir, "audio_sources.json").readText())
        val savedSource = saved.getJSONArray("sources").getJSONObject(0)
        val savedUris = savedSource.getJSONArray("bin_content_uris")
        val savedTrackNumbers = savedSource.getJSONArray("audio_track_numbers")

        assertEquals(
            listOf("content://disc-a", "content://disc-b"),
            (0 until savedUris.length()).map(savedUris::getString),
        )
        assertEquals((2..12).toList(), (0 until savedTrackNumbers.length()).map(savedTrackNumbers::getInt))
        assertFalse(savedSource.has("bin_content_uri"))
        assertEquals(source.binContentUris, AudioSourceManager(filesDir).getSources().single().binContentUris)
        assertEquals("content://disc-cue", savedSource.getString("cue_content_uri"))
        assertEquals((2..12).toList(), AudioSourceManager(filesDir).getSources().single().audioTrackNumbers)
    }

    @Test
    fun removingSourceRetainsUrisOwnedByRemainingSources() {
        val filesDir = temporaryFolder.root
        val tree = "content://provider/tree/music"
        val firstBin = "$tree/document/music%2Ffirst.bin"
        val secondBin = "$tree/document/music%2Fsecond.bin"
        val manager = AudioSourceManager(filesDir)

        fun source(
            id: String,
            binUri: String,
        ) = AudioSourceManager.AudioSource(
            id = id,
            cuePath = "$id.cue",
            binPaths = listOf("$id.bin"),
            discLabel = id,
            discId = "unknown",
            trackCount = 2,
            audioTrackCount = 1,
            legacyDiscId = 0L,
            binContentUris = listOf(binUri),
        )

        manager.addSource(source("first", firstBin))
        manager.addSource(source("second", secondBin))

        var removedUris: Collection<String> = emptyList()
        var retainedUris: Collection<String> = emptyList()
        manager.removeSource("first") { removed, retained ->
            removedUris = removed
            retainedUris = retained
        }

        assertEquals(listOf(firstBin), removedUris)
        assertEquals(listOf(secondBin), retainedUris)
        assertTrue(collectPersistedPermissionUrisToRelease(listOf(tree), removedUris, retainedUris).isEmpty())
        assertEquals(listOf("second"), AudioSourceManager(filesDir).getSources().map { it.id })

        manager.removeSource("second") { removed, retained ->
            removedUris = removed
            retainedUris = retained
        }
        assertEquals(setOf(tree), collectPersistedPermissionUrisToRelease(listOf(tree), removedUris, retainedUris))
    }

    @Test
    fun startupDiscardsStalePlaylistWhenNoDiscCanBeOpened() {
        val filesDir = temporaryFolder.root
        val playlist = File(filesDir, "audio_playlist.json")
        playlist.writeText("previous game")
        val manager = AudioSourceManager(filesDir)
        manager.prepareGamePlaylist(null)

        assertFalse(playlist.exists())
    }

    @Test
    fun invalidCueAtStartupDiscardsStalePlaylist() {
        val filesDir = temporaryFolder.root
        val manager = AudioSourceManager(filesDir)
        manager.addSource(testDisc("empty"))
        temporaryFolder.newFile("empty.cue")
        temporaryFolder.newFile("empty.bin")
        val playlist = temporaryFolder.newFile("audio_playlist.json")
        playlist.writeText("previous game")

        val error = runCatching { manager.prepareGamePlaylist(null) }.exceptionOrNull()
        assertTrue(error is IOException)
        assertFalse(playlist.exists())
    }

    @Test
    fun emptyPlaylistGenerationPreservesLastPublishedPlaylist() {
        val filesDir = temporaryFolder.root
        val playlist = File(filesDir, "audio_playlist.json")
        playlist.writeText("last-good\n")

        assertEquals(false, AudioSourceManager(filesDir).writePlaylist())
        assertEquals("last-good\n", playlist.readText())
    }
}
