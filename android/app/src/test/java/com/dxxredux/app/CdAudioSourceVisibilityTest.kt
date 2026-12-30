package com.dxxredux.app

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class CdAudioSourceVisibilityTest {
    @get:Rule val temporaryFolder = TemporaryFolder()

    @Test
    fun keepsSparseNamesBoundToPhysicalCueTracks() {
        val source =
            testSource(
                id = "sparse-names",
                trackCount = 6,
                audioTrackNumbers = listOf(2, 4, 5, 6),
                trackNames = mapOf(2 to "First", 4 to "  ", 5 to "Third", 6 to "Fourth"),
            )

        assertEquals(
            listOf(
                CdPreviewTrack("First", 1, 2),
                CdPreviewTrack("Track 8", 2, 4),
                CdPreviewTrack("Third", 3, 5),
                CdPreviewTrack("Fourth", 4, 6),
            ),
            buildCdPreviewTracks(source, firstDisplayTrackNumber = 7),
        )
    }

    @Test
    fun reportsMissingBinsButUsesLocalCueInsteadOfOriginalImportUri() {
        val root = temporaryFolder.root
        File(root, "disc.cue").writeText("FILE disc.bin BINARY")
        val source =
            testSource(
                id = "vertigo",
                binContentUris = listOf("content://good-bin", "content://broken-bin"),
                cueContentUri = "content://broken-original-cue",
            )
        assertEquals(
            listOf("BIN: content://broken-bin"),
            inaccessibleCdSourceFiles(root, source) { uri, _ -> !uri.contains("broken") },
        )
        File(root, "disc.cue").delete()
        assertEquals(
            listOf("BIN: content://broken-bin", "CUE: disc.cue"),
            inaccessibleCdSourceFiles(root, source) { uri, _ -> !uri.contains("broken") },
        )
    }

    @Test
    fun movingACdSourceKeepsChangesFromAnotherManager() {
        val root = temporaryFolder.root
        val first = AudioSourceManager(root)
        first.addSource(testSource("a"))
        first.addSource(testSource("b"))
        val other = AudioSourceManager(root)
        other.addSource(testSource("c"))
        other.setEnabled("a", false)

        first.swapOrder("a", "b")
        val sources = AudioSourceManager(root).getSources()
        assertEquals(listOf("b", "a", "c"), sources.map { it.id })
        assertEquals(listOf(0, 1, 2), sources.map { it.order })
        assertEquals(listOf(true, false, true), sources.map { it.enabled })
    }

    @Test
    fun registryRetainsUnavailableAndDeselectedSourcesForSettings() {
        val root = temporaryFolder.root
        val setDir = File(root, "sets/default").apply { mkdirs() }
        val manager = AudioSourceManager(root, setDir)
        manager.addSource(testSource("vertigo", binContentUris = listOf("content://missing")))
        manager.addSource(testSource("macplay").copy(enabled = false))
        manager.addSource(testSource("abyss"))
        val sources = AudioSourceManager(root, setDir).getSources()
        assertEquals(listOf("vertigo", "macplay", "abyss"), sources.map { it.id })
        assertEquals(false, sources[1].enabled)
    }

    @Test
    fun resolvesLocalPreviewPathForMergedAndRelativeSources() {
        val filesDir = temporaryFolder.newFolder("files")
        val mergedBin = temporaryFolder.newFile("merged-disc.bin")
        val mergedBinB = temporaryFolder.newFile("merged-disc-b.bin")

        val mergedSource = testSource(id = "merged", binContentUris = listOf(mergedBin.absolutePath))
        val multiMergedSource =
            testSource(
                id = "multi-merged",
                binContentUris = listOf(mergedBin.absolutePath, mergedBinB.absolutePath),
                binPaths = listOf("disc-a.bin", "disc-b.bin"),
            )
        val relativeSource = testSource(id = "relative")
        val safSource = testSource(id = "saf", binContentUris = listOf("content://good-bin"))
        val multiRelativeSource = testSource(id = "multi-relative", binPaths = listOf("disc-a.bin", "disc-b.bin"))

        assertEquals(listOf(mergedBin.absolutePath), resolveCdPreviewLocalBinPaths(filesDir, mergedSource))
        assertEquals(
            listOf(File(filesDir, "disc.bin").absolutePath),
            resolveCdPreviewLocalBinPaths(filesDir, relativeSource),
        )
        assertNull(resolveCdPreviewLocalBinPaths(filesDir, safSource))
        assertEquals(
            listOf(mergedBin.absolutePath, mergedBinB.absolutePath),
            resolveCdPreviewLocalBinPaths(filesDir, multiMergedSource),
        )
        assertEquals(
            listOf(File(filesDir, "disc-a.bin").absolutePath, File(filesDir, "disc-b.bin").absolutePath),
            resolveCdPreviewLocalBinPaths(filesDir, multiRelativeSource),
        )
    }

    @Test
    fun resolvesPlaylistCuePathToAbsoluteLocalCueForMergedSources() {
        val filesDir = temporaryFolder.root
        val localCue = File(filesDir, "disc.cue")
        localCue.writeText("FILE \"disc.bin\" BINARY\n")
        val mergedSource = testSource(id = "merged", binContentUris = listOf(File(filesDir, "merged.bin").absolutePath))

        assertEquals(localCue.absolutePath, resolvePlaylistCuePath(filesDir, mergedSource) { "fallback.cue" })
    }

    @Test
    fun resolvesPlaylistCuePathToAbsoluteGeneratedCueOutsideFilesDir() {
        val testRoot = temporaryFolder.root
        val filesDir = File(testRoot, "files").also { it.mkdirs() }
        val cdAudioDir = File(testRoot, "external-import/cd_audio").also { it.mkdirs() }
        val localCue = File(cdAudioDir, "disc.cue")
        val localBin = File(cdAudioDir, "disc.bin")
        localCue.writeText("$GENERATED_MERGED_CUE_MARKER\nFILE \"disc.bin\" BINARY\n")
        localBin.writeText("test")
        val mergedSource =
            testSource(
                id = "merged-import-root",
                binContentUris = listOf(localBin.absolutePath),
                cuePath = localCue.absolutePath,
            )

        assertEquals(localCue.absolutePath, resolvePlaylistCuePath(filesDir, mergedSource) { "fallback.cue" })
    }

    @Test
    fun fallsBackToStagedCuePathForSafPlaylistSources() {
        val filesDir = temporaryFolder.root
        val safSource = testSource(id = "saf", binContentUris = listOf("content://good-bin"))

        assertEquals("fallback.cue", resolvePlaylistCuePath(filesDir, safSource) { "fallback.cue" })
    }

    @Test
    fun reservesSafEntriesForActualSafBackedCdSources() {
        val localSource = testSource(id = "local")
        val mergedLocalSource = testSource(id = "merged", binContentUris = listOf(File("/tmp/merged.bin").absolutePath))
        val safSource =
            testSource(id = "saf", binContentUris = listOf("content://good-bin"), cueContentUri = "content://good-cue")
        val multiSafSource =
            testSource(id = "multi-saf", binContentUris = listOf("content://good-bin-1", "content://good-bin-2"))

        assertEquals(false, hasSafLinkedCdContent(localSource))
        assertEquals(false, hasSafLinkedCdContent(mergedLocalSource))
        assertEquals(true, hasSafLinkedCdContent(safSource))
        assertEquals(true, hasSafLinkedCdContent(multiSafSource))
    }

    @Test
    fun aMissingLinkedDiscCannotPlayAnUnrelatedLocalCopy() {
        val root = temporaryFolder.root
        val setDir = temporaryFolder.newFolder("active")
        val manager = AudioSourceManager(root, setDir)
        File(root, "disc.cue").writeText("FILE disc.bin BINARY")
        File(setDir, "disc.bin").writeText("unrelated")
        val missing = File(temporaryFolder.newFolder("external"), "disc.bin")
        manager.addSource(testSource("missing", binContentUris = listOf(missing.absolutePath)))
        assertEquals(false, manager.writePlaylist())
        assertEquals(false, manager.hasPlayableDisc { true })
        assertEquals(false, File(root, "audio_playlist.json").exists())
    }

    @Test
    fun discDirectoriesAndEmptyBinListsAreNotPlayable() {
        val root = temporaryFolder.root
        val manager = AudioSourceManager(root)
        File(root, "disc.cue").writeText("FILE disc.bin BINARY")
        File(root, "disc.bin").mkdir()
        manager.addSource(testSource("directory"))
        manager.addSource(testSource("empty", binPaths = emptyList()))
        assertEquals(false, manager.writePlaylist())
    }

    @Test
    fun unavailableLinkDoesNotDisplaceAPlayableDisc() {
        val root = temporaryFolder.root
        val manager = AudioSourceManager(root)
        File(root, "disc.cue").writeText("FILE disc.bin BINARY")
        File(root, "disc.bin").writeText("playable")
        manager.addSource(testSource("missing", binContentUris = listOf("content://missing")))
        assertEquals(false, manager.hasPlayableDisc { false })
        assertEquals(true, manager.hasPlayableDisc { true })
        manager.addSource(testSource("local"))
        assertEquals(true, manager.hasPlayableDisc { false })
        assertEquals(true, manager.writePlaylist())
        val sources = JSONObject(File(root, "audio_playlist.json").readText()).getJSONArray("sources")
        assertEquals(1, sources.length())
        assertEquals("local", sources.getJSONObject(0).getString("label"))
    }

    private fun testSource(
        id: String,
        binContentUris: List<String> = emptyList(),
        cueContentUri: String? = null,
        cuePath: String = "disc.cue",
        binPaths: List<String> = listOf("disc.bin"),
        trackCount: Int = 10,
        audioTrackNumbers: List<Int> = emptyList(),
        trackNames: Map<Int, String> = emptyMap(),
    ) = AudioSourceManager.AudioSource(
        id = id,
        cuePath = cuePath,
        binPaths = binPaths,
        discLabel = id,
        discId = "unknown",
        trackCount = trackCount,
        audioTrackCount = if (audioTrackNumbers.isEmpty()) 9 else audioTrackNumbers.size,
        audioTrackNumbers = audioTrackNumbers,
        legacyDiscId = 0L,
        trackNames = trackNames,
        binContentUris = binContentUris,
        cueContentUri = cueContentUri,
    )
}
