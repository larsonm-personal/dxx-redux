package com.dxxredux.app

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class CustomAudioSetManagerTest {
    @get:Rule val temporaryFolder = TemporaryFolder()

    @Test
    fun reorderingTiedRanksKeepsTheOtherAlbumsAndTheirState() {
        val dir = temporaryFolder.root
        val manager = CustomAudioSetManager(dir)

        fun add(id: String) = manager.addSet(CustomAudioSetManager.AudioSet(id, id, listOf("$id.ogg")))

        add("a")
        add("b")
        add("c")
        CustomAudioSetManager(dir).setEnabled("a", false)
        manager.swapOrder("a", "b")
        manager.swapOrder("a", "missing")

        val sets = CustomAudioSetManager(dir).getSets()
        assertEquals(listOf("b", "a", "c"), sets.map { it.id })
        assertEquals(listOf(0, 1, 2), sets.map { it.order })
        assertEquals(listOf(true, false, true), sets.map { it.enabled })
    }

    @Test
    fun movieTracksStayImportedButAreExcludedFromPlayback() {
        val filesDir = temporaryFolder.root
        val manager = CustomAudioSetManager(filesDir)
        val filenames = listOf("(mov) INTRO.mp3", "(MOV) END.mp3", "level (mov).mp3")
        manager.setDir("album").mkdirs()
        filenames.forEach { File(manager.setDir("album"), it).writeText("fixture") }
        manager.addSet(
            CustomAudioSetManager.AudioSet(
                id = "album",
                label = "Album",
                files = filenames,
                trackNames = filenames.associateWith { it },
                referencedUris = mapOf("(MOV) END.mp3" to "content://movie"),
            ),
        )

        val playlist =
            manager.writeM3UWith(
                referenceStager = { _, _, _ -> error("Movie should not be staged") },
                embeddedNameReader = { _, _ -> null },
            )!!
        assertEquals(
            listOf(File(manager.setDir("album"), "level (mov).mp3").absolutePath),
            File(playlist).readLines().filterNot { it.startsWith("#") },
        )
        assertEquals(listOf("level (mov).mp3"), manager.getDetailedTrackList().map { it.filename })
        val records = JSONObject(File(filesDir, CustomAudioSetManager.NAMES_FILE).readText()).getJSONArray("records")
        assertEquals(1, records.length())
        assertEquals("level (mov).mp3", records.getJSONObject(0).getString("name"))
        assertEquals(filenames, CustomAudioSetManager(filesDir).getSets().single().files)

        manager.removeSet("album")
        manager.addSet(CustomAudioSetManager.AudioSet("movies", "Movies", listOf("(mov) INTRO.mp3")))
        File(manager.setDir("movies").apply { mkdirs() }, "(mov) INTRO.mp3").writeText("fixture")
        assertFalse(manager.hasUsableTrack())
        assertNull(manager.writeM3U())
        assertTrue(manager.getDetailedTrackList().isEmpty())
    }

    @Test
    fun aLinkedTrackDoesNotFallBackToAnUnrelatedLocalCopy() {
        val manager = CustomAudioSetManager(temporaryFolder.root)
        val name = "track.ogg"
        manager.addSet(
            CustomAudioSetManager.AudioSet(
                "set",
                "Linked",
                listOf(name),
                referencedUris = mapOf(name to "content://test/track"),
            ),
        )
        File(manager.setDir("set").apply { mkdirs() }, name).writeText("old track")
        assertFalse(manager.hasUsableTrack())
        assertTrue(manager.hasUsableTrack { true })
        assertNull(manager.writeM3U())
    }

    @Test
    fun playlistAndEmptyTrackNamesArePublishedTogether() {
        val root = temporaryFolder.root
        val manager = CustomAudioSetManager(root)
        manager.addSet(CustomAudioSetManager.AudioSet("set", "Untitled", listOf("track.ogg")))
        File(manager.setDir("set").apply { mkdirs() }, "track.ogg").writeText("fixture")
        val playlist = File(root, CustomAudioSetManager.PLAYLIST_FILE).apply { writeText("previous") }
        val blocked = temporaryFolder.newFolder(CustomAudioSetManager.NAMES_FILE)
        assertTrue(runCatching { manager.writeM3U() }.isFailure)
        assertEquals("previous", playlist.readText())
        check(blocked.delete())
        assertEquals(playlist.absolutePath, manager.writeM3U())
        assertEquals(0, JSONObject(blocked.readText()).getJSONArray("records").length())
    }

    @Test
    fun fileSetScopedCustomMusicStateAndPayloadsAreIsolated() {
        val filesDir = temporaryFolder.root
        val setA = File(filesDir, "sets/a").apply { mkdirs() }
        val setB = File(filesDir, "sets/b").apply { mkdirs() }
        val managerA = CustomAudioSetManager(filesDir, setA)
        val managerB = CustomAudioSetManager(filesDir, setB)
        managerA.setDir("album").mkdirs()
        File(managerA.setDir("album"), "track.ogg").writeText("track")
        managerA.addSet(CustomAudioSetManager.AudioSet("album", "Set A album", listOf("track.ogg")))

        assertEquals(listOf("album"), CustomAudioSetManager(filesDir, setA).getSets().map { it.id })
        assertTrue(managerB.getSets().isEmpty())
        val preview = managerA.getDetailedTrackList().single()
        assertEquals(File(setA, ".content/custom_audio/custom_music/album/track.ogg"), preview.file)
        assertTrue(preview.file.isFile)
        assertNull(preview.referencedUri)
        assertTrue(File(setA, ".content/custom_audio/custom_audio_sets.json").isFile)
        assertEquals(false, File(setB, ".content/custom_audio/custom_audio_sets.json").exists())
    }

    @Test
    fun removeReferencedFileFromSetDropsOnlyThatTrackMetadata() {
        val remaining =
            removeReferencedFileFromSet(
                CustomAudioSetManager.AudioSet(
                    id = "set-a",
                    label = "Set A",
                    files = listOf("one.ogg", "two.ogg"),
                    trackNames = mapOf("one.ogg" to "One", "two.ogg" to "Two"),
                    embeddedTrackNames = mapOf("one.ogg" to "Embedded One", "two.ogg" to "Embedded Two"),
                    trackConfidences = mapOf("one.ogg" to 0.9f, "two.ogg" to 0.8f),
                    trackNumbers = mapOf("one.ogg" to 1, "two.ogg" to 2),
                    referencedUris = mapOf("one.ogg" to "content://one", "two.ogg" to "content://two"),
                ),
                "one.ogg",
            )!!

        assertEquals(listOf("two.ogg"), remaining.files)
        assertEquals(mapOf("two.ogg" to "Two"), remaining.trackNames)
        assertEquals(mapOf("two.ogg" to "Embedded Two"), remaining.embeddedTrackNames)
        assertEquals(mapOf("two.ogg" to 0.8f), remaining.trackConfidences)
        assertEquals(mapOf("two.ogg" to 2), remaining.trackNumbers)
        assertEquals(mapOf("two.ogg" to "content://two"), remaining.referencedUris)
    }

    @Test
    fun removeReferencedFileFromSetReturnsNullForLastTrack() {
        val remaining =
            removeReferencedFileFromSet(
                CustomAudioSetManager.AudioSet(
                    id = "set-a",
                    label = "Set A",
                    files = listOf("one.ogg"),
                    referencedUris = mapOf("one.ogg" to "content://one"),
                ),
                "one.ogg",
            )

        assertNull(remaining)
    }

    @Test
    fun failedPlaylistGenerationPreservesLastPublishedPlaylist() {
        val filesDir = temporaryFolder.root
        val playlist = File(filesDir, CustomAudioSetManager.PLAYLIST_FILE)
        val names = File(filesDir, CustomAudioSetManager.NAMES_FILE)
        playlist.writeText("last-good\n")
        names.writeText("last-good-names\n")
        CustomAudioSetManager(filesDir).addSet(
            CustomAudioSetManager.AudioSet("missing", "Missing", listOf("missing.ogg")),
        )

        assertNull(CustomAudioSetManager(filesDir).writeM3U())
        assertEquals("last-good\n", playlist.readText())
        assertEquals("last-good-names\n", names.readText())
        assertTrue(playlist.isFile)
    }

    @Test
    fun embeddedNamesPersistAndPopulatePlaylistSidecar() {
        val filesDir = temporaryFolder.root
        val trackDir = File(filesDir, "${CustomAudioSetManager.MUSIC_DIR}/set-a")
        trackDir.mkdirs()
        File(trackDir, "fallback.ogg").writeText("fixture")
        File(trackDir, "matched.ogg").writeText("fixture")
        CustomAudioSetManager(filesDir).addSet(
            CustomAudioSetManager.AudioSet(
                id = "set-a",
                label = "Set A",
                files = listOf("fallback.ogg", "matched.ogg"),
                trackNames = mapOf("matched.ogg" to "Database Match"),
                embeddedTrackNames =
                    mapOf(
                        "fallback.ogg" to "Embedded Fallback (Composer)",
                        "matched.ogg" to "Embedded Matched",
                    ),
            ),
        )

        val reloaded = CustomAudioSetManager(filesDir)
        assertEquals("Embedded Fallback (Composer)", reloaded.getSets().single().embeddedTrackNames["fallback.ogg"])
        reloaded.writeM3U()

        val records = JSONObject(File(filesDir, CustomAudioSetManager.NAMES_FILE).readText()).getJSONArray("records")
        val names = (0 until records.length()).map { records.getJSONObject(it).getString("name") }
        assertEquals(listOf("Embedded Fallback (Composer)", "Database Match"), names)
    }

    @Test
    fun referencedTrackIsStagedParsedPersistedAndUsesMatchFirst() {
        val filesDir = temporaryFolder.root
        val manager = CustomAudioSetManager(filesDir)
        manager.addSet(
            CustomAudioSetManager.AudioSet(
                id = "linked",
                label = "Linked",
                files = listOf("fallback.flac", "matched.ogg"),
                trackNames = mapOf("matched.ogg" to "Database Match"),
                referencedUris =
                    mapOf(
                        "fallback.flac" to "content://test/fallback",
                        "matched.ogg" to "content://test/matched",
                    ),
            ),
        )
        val references = manager.getDetailedTrackList().map { it.referencedUri }
        assertEquals(listOf("content://test/fallback", "content://test/matched"), references)
        val stagedUris = mutableListOf<String>()

        manager.writeM3UWith(
            referenceStager = { uri, target, _ ->
                stagedUris += uri
                target.writeText("staged")
            },
            embeddedNameReader = { _, extension -> "Embedded ${extension.uppercase()}" },
        )

        assertEquals(listOf("content://test/fallback", "content://test/matched"), stagedUris)
        assertEquals(
            mapOf("fallback.flac" to "Embedded FLAC", "matched.ogg" to "Embedded OGG"),
            CustomAudioSetManager(filesDir).getSets().single().embeddedTrackNames,
        )
        val records = JSONObject(File(filesDir, CustomAudioSetManager.NAMES_FILE).readText()).getJSONArray("records")
        val names = (0 until records.length()).map { records.getJSONObject(it).getString("name") }
        assertEquals(listOf("Embedded FLAC", "Database Match"), names)
        val playlist = File(filesDir, CustomAudioSetManager.PLAYLIST_FILE).readLines()
        assertTrue(playlist.any { it.endsWith("linked_fallback.flac") })
        assertTrue(playlist.any { it.endsWith("linked_matched.ogg") })
    }

    @Test
    fun unreadableTagsDoNotDiscardAnOtherwisePlayableTrack() {
        val manager = CustomAudioSetManager(temporaryFolder.root)
        manager.addSet(
            CustomAudioSetManager.AudioSet(
                id = "linked",
                label = "Linked",
                files = listOf("untagged.ogg"),
                referencedUris = mapOf("untagged.ogg" to "content://test/untagged"),
            ),
        )
        val playlist =
            manager.writeM3UWith(
                referenceStager = { _, file, _ -> file.writeText("playable") },
                embeddedNameReader = { _, _ -> error("Cannot parse metadata") },
            )
        val path = File(checkNotNull(playlist)).readLines().drop(1).single()
        assertEquals("playable", File(path).readText())
    }

    @Test
    fun onlyPublishedPathsGetNamesAndUnusableMatchesFallBackToEmbeddedTitles() {
        val filesDir = temporaryFolder.root
        val manager = CustomAudioSetManager(filesDir)
        val dir = manager.setDir("mixed").apply { mkdirs() }
        val playable = File(dir, "ok.ogg").apply { writeText("fixture") }
        manager.addSet(
            CustomAudioSetManager.AudioSet(
                id = "mixed",
                label = "Mixed",
                files = listOf("absent.ogg", "offline.ogg", "ok.ogg"),
                trackNames =
                    mapOf(
                        "absent.ogg" to "Missing",
                        "offline.ogg" to "No access",
                        "ok.ogg" to "[unknown] - [untitled]",
                    ),
                referencedUris = mapOf("offline.ogg" to "content://test/offline"),
                embeddedTrackNames = mapOf("ok.ogg" to "Embedded"),
            ),
        )

        val playlist =
            manager.writeM3UWith(
                referenceStager = { _, _, _ -> error("Unavailable") },
                embeddedNameReader = { _, _ -> null },
            )
        assertEquals(listOf(playable.absolutePath), File(checkNotNull(playlist)).readLines().drop(1))
        val records = JSONObject(File(filesDir, CustomAudioSetManager.NAMES_FILE).readText()).getJSONArray("records")
        assertEquals(1, records.length())
        assertEquals(playable.invariantSeparatorsPath, records.getJSONObject(0).getJSONArray("paths").getString(0))
        assertEquals("Embedded", records.getJSONObject(0).getString("name"))
        val detail = manager.getDetailedTrackList().single { it.filename == "ok.ogg" }
        assertNull(detail.matchedName)
        assertEquals("Embedded", detail.embeddedName)
    }
}
