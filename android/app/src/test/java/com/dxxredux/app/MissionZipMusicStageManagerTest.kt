package com.dxxredux.app

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.util.concurrent.Callable
import java.util.concurrent.Executors
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class MissionZipMusicStageManagerTest {
    @get:Rule val temporaryFolder = TemporaryFolder()

    @Test
    fun rejectsMidiLargerThanMaterializationLimitBeforeReading() {
        val track =
            MissionZipMusicTrack(
                id = "large-midi",
                displayName = "large.mid",
                archiveEntryPath = "large.mid",
                kind = MissionZipMusic.KIND_MIDI,
                extension = "mid",
                sizeBytes = 64L * 1024L * 1024L + 1L,
                playable = true,
            )
        val catalog = MissionZipMusicCatalog("missing.zip", emptyList(), "large-midi")

        assertNull(
            MissionZipMusicStageManager(temporaryFolder.newFolder("large-midi")).readMidiTrackBytes(catalog, track),
        )
    }

    @Test
    fun stagesTopLevelAudioTrack() {
        val payload = byteArrayOf(1, 3, 5, 7)
        val zip =
            createZip("stage-top-level") {
                writeEntry("song01.ogg", payload)
            }
        val catalog = MissionZipMusic.inspect(zip)
        val track =
            catalog!!
                .sources
                .single()
                .tracks
                .single()

        val staged =
            MissionZipMusicStageManager(
                temporaryFolder.newFolder("stage-top-level"),
            ).stageCompressedAudioTrack(catalog, track)

        assertNotNull(staged)
        assertArrayEquals(payload, staged!!.readBytes())
    }

    @Test
    fun unchangedSourceReusesTheStagedFile() {
        val payload = byteArrayOf(1, 3, 5, 7)
        val zip =
            createZip("stage-reuse") {
                writeEntry("song01.ogg", payload)
            }
        val catalog = MissionZipMusic.inspect(zip)!!
        val track =
            catalog.sources
                .single()
                .tracks
                .single()
        val manager = MissionZipMusicStageManager(temporaryFolder.newFolder("stage-reuse"))
        val first = manager.stageCompressedAudioTrack(catalog, track)!!
        val fixedMtime = 1_781_012_345_000L
        first.setLastModified(fixedMtime)

        val second = manager.stageCompressedAudioTrack(MissionZipMusic.inspect(zip)!!, track)!!

        assertEquals(first.absolutePath, second.absolutePath)
        assertEquals(fixedMtime, second.lastModified())
        assertArrayEquals(payload, second.readBytes())
    }

    @Test
    fun stagesNestedDxaAudioTrack() {
        val payload = byteArrayOf(2, 4, 6, 8)
        val zip =
            createZip("stage-dxa") {
                writeEntry(
                    "music.dxa",
                    createZipBytes {
                        writeEntry("song01.ogg", payload)
                    },
                )
            }
        val catalog = MissionZipMusic.inspect(zip)
        val track =
            catalog!!
                .sources
                .single()
                .tracks
                .single()

        val staged =
            MissionZipMusicStageManager(
                temporaryFolder.newFolder("stage-dxa"),
            ).stageCompressedAudioTrack(catalog, track)

        assertNotNull(staged)
        assertArrayEquals(payload, staged!!.readBytes())
    }

    @Test
    fun exactDxaPathWinsOverAnEarlierCaseInsensitiveMatch() {
        val expected = byteArrayOf(4, 5, 6)
        val dxa =
            createZipBytes {
                writeEntry("SONG.OGG", byteArrayOf(1, 2, 3))
                writeEntry("song.ogg", expected)
                writeEntry("TRACK.HMP", byteArrayOf(7, 8, 9))
                writeEntry("track.hmp", expected)
            }
        val archive = createZip("case-dxa") { writeEntry("music.dxa", dxa) }
        val catalog = requireNotNull(MissionZipMusic.inspect(archive))
        val tracks = catalog.sources.single().tracks
        val manager = MissionZipMusicStageManager(temporaryFolder.newFolder())
        val song = tracks.single { it.nestedEntryPath == "song.ogg" }
        val midi = tracks.single { it.nestedEntryPath == "track.hmp" }

        assertArrayEquals(expected, manager.stageCompressedAudioTrack(catalog, song)?.readBytes())
        assertArrayEquals(expected, manager.readMidiTrackBytes(catalog, midi))
    }

    @Test
    fun stagesHogContainedAudioTrack() {
        val payload = byteArrayOf(9, 7, 5, 3)
        val zip =
            createZip("stage-hog") {
                writeEntry(
                    "mission.hog",
                    createHogBytes(
                        "level01.rl2" to ByteArray(8),
                        "game01.ogg" to payload,
                    ),
                )
            }
        val catalog = MissionZipMusic.inspect(zip)
        val track =
            catalog!!
                .sources
                .single()
                .tracks
                .single()

        val staged =
            MissionZipMusicStageManager(
                temporaryFolder.newFolder("stage-hog"),
            ).stageCompressedAudioTrack(catalog, track)

        assertNotNull(staged)
        assertArrayEquals(payload, staged!!.readBytes())
    }

    @Test
    fun nestedHogTracksAreIdenticalAcrossZipDirectoryAndDirectSources() {
        val audio = byteArrayOf(5, 6, 7)
        val midi = byteArrayOf(1, 2, 3, 4)
        val dxa =
            createZipBytes {
                writeEntry("unrelated", byteArrayOf(0))
                writeEntry("Music.HOG", createHogBytes("a.ogg" to audio, "b.hmp" to midi))
            }
        val dir = temporaryFolder.newFolder("nested-hog")
        val source = File(dir, "music.dxa").apply { writeBytes(dxa) }
        val zip = createZip("nested-hog") { writeEntry("Music.Dxa", dxa) }
        val manager = MissionZipMusicStageManager(dir)
        for (mode in listOf("zip", "directory", "file")) {
            val container = if (mode == "zip") zip else dir
            val catalog = MissionZipMusicCatalog(container.absolutePath, emptyList(), mode)
            val track =
                MissionZipMusicTrack(
                    id = "audio",
                    displayName = "a.ogg",
                    archiveEntryPath = "music.dxa",
                    nestedEntryPath = "music.hog",
                    hogEntryName = "A.OGG",
                    kind = MissionZipMusic.KIND_COMPRESSED_AUDIO,
                    extension = "ogg",
                    sizeBytes = audio.size.toLong(),
                    playable = true,
                    sourceFilePath = if (mode == "file") source.absolutePath else null,
                )
            val preview =
                track.copy(
                    id = "midi",
                    displayName = "b.hmp",
                    hogEntryName = "B.HMP",
                    kind = MissionZipMusic.KIND_MIDI,
                    extension = "hmp",
                    sizeBytes = midi.size.toLong(),
                )
            assertArrayEquals(mode, audio, manager.stageCompressedAudioTrack(catalog, track)?.readBytes())
            assertArrayEquals(mode, midi, manager.readMidiTrackBytes(catalog, preview))
            assertNull(mode, manager.readMidiTrackBytes(catalog, preview.copy(hogEntryName = "missing.hmp")))
        }
    }

    @Test
    fun changedMidiSizeRequiresTheCatalogToBeRefreshed() {
        val dir = temporaryFolder.newFolder("changed-midi")
        val source = File(dir, "song.hmp").apply { writeBytes(byteArrayOf(1, 2)) }
        val catalog = MissionZipMusicCatalog(dir.absolutePath, emptyList(), "changed-midi")
        val track =
            MissionZipMusicTrack(
                id = "midi",
                displayName = source.name,
                archiveEntryPath = source.name,
                kind = MissionZipMusic.KIND_MIDI,
                extension = "hmp",
                sizeBytes = source.length(),
                playable = true,
                sourceFilePath = source.absolutePath,
            )
        val manager = MissionZipMusicStageManager(dir)
        assertArrayEquals(source.readBytes(), manager.readMidiTrackBytes(catalog, track))
        source.appendBytes(byteArrayOf(3, 4))
        assertNull(manager.readMidiTrackBytes(catalog, track))
        assertArrayEquals(
            source.readBytes(),
            manager.readMidiTrackBytes(catalog, track.copy(sizeBytes = source.length())),
        )
    }

    @Test
    fun rejectsTruncatedHogAudioAndMidiEntries() {
        val hog =
            temporaryFolder.newFile("truncated-music.hog").apply {
                writeBytes(createTruncatedHogBytes("game01.ogg", 8, byteArrayOf(1, 2, 3, 4)))
            }
        val audio =
            MissionZipMusicTrack(
                id = "short-audio",
                displayName = "game01.ogg",
                archiveEntryPath = hog.name,
                hogEntryName = "game01.ogg",
                kind = MissionZipMusic.KIND_COMPRESSED_AUDIO,
                extension = "ogg",
                sizeBytes = 8,
                playable = true,
                sourceFilePath = hog.absolutePath,
            )
        val catalog =
            MissionZipMusicCatalog(
                hog.absolutePath,
                listOf(MissionZipMusicSource("hog", "HOG", hog.name, listOf(audio))),
                "truncated-hog",
            )
        val manager = MissionZipMusicStageManager(temporaryFolder.newFolder("truncated-hog"))

        assertNull(manager.stageCompressedAudioTrack(catalog, audio))
        assertNull(manager.readMidiTrackBytes(catalog, audio.copy(kind = MissionZipMusic.KIND_MIDI)))
    }

    @Test
    fun publicationFailureExposesNoPartialGeneration() {
        val zip = createZip("publish-failure") { writeEntry("song01.ogg", byteArrayOf(1, 2, 3, 4)) }
        val catalog = MissionZipMusic.inspect(zip)!!
        val track =
            catalog.sources
                .single()
                .tracks
                .single()
        val cacheDir = temporaryFolder.newFolder("publish-failure")
        val manager =
            MissionZipMusicStageManager(cacheDir) { _, _ -> throw IOException("injected publication failure") }

        assertNull(runCatching { manager.stageCompressedAudioTrack(catalog, track) }.getOrNull())
        assertTrue(cacheDir.walkTopDown().none { it.isFile })
    }

    @Test
    fun concurrentSameKeyStagingReturnsOneCompleteGeneration() {
        val payload = byteArrayOf(5, 6, 7, 8)
        val zip = createZip("concurrent-stage") { writeEntry("song01.ogg", payload) }
        val catalog = MissionZipMusic.inspect(zip)!!
        val track =
            catalog.sources
                .single()
                .tracks
                .single()
        val cacheDir = temporaryFolder.newFolder("concurrent-stage")
        val pool = Executors.newFixedThreadPool(6)
        val staged =
            try {
                pool
                    .invokeAll(
                        (1..12).map {
                            Callable {
                                MissionZipMusicStageManager(cacheDir).stageCompressedAudioTrack(catalog, track)!!
                            }
                        },
                    ).map { it.get() }
            } finally {
                pool.shutdownNow()
            }

        assertEquals(1, staged.map { it.absolutePath }.distinct().size)
        staged.forEach { assertArrayEquals(payload, it.readBytes()) }
        assertTrue(cacheDir.walkTopDown().none { it.name.endsWith(".tmp") })
    }

    @Test
    fun stagesSelectedAudioTrackFromLargeZipOnly() {
        val payload = byteArrayOf(11, 13, 17, 19)
        val zip =
            createZip("stage-large") {
                writeEntry("song01.ogg", payload)
                writeLargeEntry("padding.dat", MissionZip.SMALL_IN_MEMORY_LIMIT_BYTES + 1024L)
            }
        val catalog = MissionZipMusic.inspect(zip)
        val track =
            catalog!!
                .sources
                .single()
                .tracks
                .single()
        val cacheDir = temporaryFolder.newFolder("stage-large")

        val staged = MissionZipMusicStageManager(cacheDir).stageCompressedAudioTrack(catalog, track)

        assertNotNull(staged)
        assertArrayEquals(payload, staged!!.readBytes())
        val stagedFiles = cacheDir.walkTopDown().filter { it.isFile }.toList()
        assertEquals(2, stagedFiles.size)
        assertEquals(payload.size.toLong(), stagedFiles.single { it.extension == "ogg" }.length())
        assertTrue(zip.length() < MissionZip.SMALL_IN_MEMORY_LIMIT_BYTES)
    }

    @Test
    fun sameNamedArchivesWithSameMetadataStageTheirOwnContent() {
        val cacheDir = temporaryFolder.newFolder("same-name")
        val first = createZip("same-name-a") { writeEntry("song01.ogg", byteArrayOf(1, 2, 3, 4)) }
        val second = File(first.parentFile, "other/${first.name}").also { it.parentFile?.mkdirs() }
        createZip("same-name-b") { writeEntry("song01.ogg", byteArrayOf(4, 3, 2, 1)) }.copyTo(second)
        val fixedMtime = 1_781_012_345_000L
        first.setLastModified(fixedMtime)
        second.setLastModified(fixedMtime)
        assertEquals(first.length(), second.length())
        val firstCatalog = MissionZipMusic.inspect(first)!!
        val secondCatalog = MissionZipMusic.inspect(second)!!
        val manager = MissionZipMusicStageManager(cacheDir)

        val firstStaged =
            manager.stageCompressedAudioTrack(
                firstCatalog,
                firstCatalog.sources
                    .single()
                    .tracks
                    .single(),
            )
        val secondStaged =
            manager.stageCompressedAudioTrack(
                secondCatalog,
                secondCatalog.sources
                    .single()
                    .tracks
                    .single(),
            )

        assertArrayEquals(byteArrayOf(1, 2, 3, 4), firstStaged!!.readBytes())
        assertArrayEquals(byteArrayOf(4, 3, 2, 1), secondStaged!!.readBytes())
        assertTrue(firstStaged.absolutePath != secondStaged.absolutePath)
    }

    @Test
    fun cleanupEvictsOldestGenerationsToReserveCacheCapacity() {
        val cacheDir = temporaryFolder.newFolder("capacity-cleanup")
        val root = File(cacheDir, "mission_zip_music")
        val old = File(root, "old").also { it.mkdirs() }
        val recent = File(root, "recent").also { it.mkdirs() }
        File(old, "track.ogg").writeBytes(ByteArray(6))
        File(recent, "track.ogg").writeBytes(ByteArray(6))
        old.setLastModified(1_000L)
        recent.setLastModified(2_000L)

        MissionZipMusicStageManager(cacheDir).cleanupOldFiles(
            maxAgeMs = Long.MAX_VALUE,
            maxBytes = 10L,
            requiredBytes = 4L,
        )

        assertFalse(old.exists())
        assertTrue(recent.exists())
    }

    @Test
    fun inPlaceSameMetadataReplacementInvalidatesStagedContent() {
        val cacheDir = temporaryFolder.newFolder("replacement")
        val zip = createZip("replacement") { writeEntry("song01.ogg", byteArrayOf(1, 2, 3, 4)) }
        val fixedMtime = 1_781_012_345_000L
        zip.setLastModified(fixedMtime)
        val firstCatalog = MissionZipMusic.inspect(zip)!!
        val firstTrack =
            firstCatalog.sources
                .single()
                .tracks
                .single()
        val manager = MissionZipMusicStageManager(cacheDir)
        val firstStaged = manager.stageCompressedAudioTrack(firstCatalog, firstTrack)!!
        val replacement = createZip("replacement-new") { writeEntry("song01.ogg", byteArrayOf(4, 3, 2, 1)) }
        assertEquals(zip.length(), replacement.length())
        replacement.copyTo(zip, overwrite = true)
        zip.setLastModified(fixedMtime)
        val secondCatalog = MissionZipMusic.inspect(zip)!!

        val secondStaged =
            manager.stageCompressedAudioTrack(
                secondCatalog,
                secondCatalog.sources
                    .single()
                    .tracks
                    .single(),
            )!!

        assertArrayEquals(byteArrayOf(1, 2, 3, 4), firstStaged.readBytes())
        assertArrayEquals(byteArrayOf(4, 3, 2, 1), secondStaged.readBytes())
        assertTrue(firstStaged.absolutePath != secondStaged.absolutePath)
    }

    @Test
    fun readsTopLevelMidiTrackBytes() {
        val payload = byteArrayOf(0x4d, 0x54, 0x68, 0x64)
        val zip =
            createZip("stage-midi-top-level") {
                writeEntry("song01.mid", payload)
            }
        val catalog = MissionZipMusic.inspect(zip)
        val track =
            catalog!!
                .sources
                .single()
                .tracks
                .single()

        val data =
            MissionZipMusicStageManager(
                temporaryFolder.newFolder("stage-midi-top-level"),
            ).readMidiTrackBytes(catalog, track)

        assertArrayEquals(payload, data)
    }

    @Test
    fun readsNestedDxaMidiTrackBytes() {
        val payload = byteArrayOf(0x48, 0x4d, 0x49, 0x4d)
        val zip =
            createZip("stage-midi-dxa") {
                writeEntry(
                    "music.dxa",
                    createZipBytes {
                        writeEntry("song01.hmp", payload)
                    },
                )
            }
        val catalog = MissionZipMusic.inspect(zip)
        val track =
            catalog!!
                .sources
                .single()
                .tracks
                .single()

        val data =
            MissionZipMusicStageManager(
                temporaryFolder.newFolder("stage-midi-dxa"),
            ).readMidiTrackBytes(catalog, track)

        assertArrayEquals(payload, data)
    }

    @Test
    fun readsHogContainedMidiTrackBytes() {
        val payload = byteArrayOf(0x48, 0x4d, 0x49, 0x51)
        val zip =
            createZip("stage-midi-hog") {
                writeEntry(
                    "mission.hog",
                    createHogBytes(
                        "level01.rl2" to ByteArray(8),
                        "game01.hmq" to payload,
                    ),
                )
            }
        val catalog = MissionZipMusic.inspect(zip)
        val track =
            catalog!!
                .sources
                .single()
                .tracks
                .single()

        val data =
            MissionZipMusicStageManager(
                temporaryFolder.newFolder("stage-midi-hog"),
            ).readMidiTrackBytes(catalog, track)

        assertArrayEquals(payload, data)
    }

    private fun createZip(
        prefix: String,
        writeEntries: ZipOutputStream.() -> Unit,
    ): File {
        val zipFile = File.createTempFile(prefix, ".zip", temporaryFolder.root)
        ZipOutputStream(zipFile.outputStream()).use { it.writeEntries() }
        return zipFile
    }

    private fun createZipBytes(writeEntries: ZipOutputStream.() -> Unit): ByteArray =
        ByteArrayOutputStream().use { output ->
            ZipOutputStream(output).use { it.writeEntries() }
            output.toByteArray()
        }

    private fun ZipOutputStream.writeEntry(
        name: String,
        bytes: ByteArray,
    ) {
        putNextEntry(ZipEntry(name))
        write(bytes)
        closeEntry()
    }

    private fun ZipOutputStream.writeLargeEntry(
        name: String,
        sizeBytes: Long,
    ) {
        putNextEntry(ZipEntry(name))
        val chunk = ByteArray(1024 * 1024)
        var state = 0x13579bdf
        var remaining = sizeBytes
        while (remaining > 0) {
            for (index in 0 until 4096) {
                state = state * 1103515245 + 12345
                chunk[index] = (state ushr 16).toByte()
            }
            val count = minOf(chunk.size.toLong(), remaining).toInt()
            write(chunk, 0, count)
            remaining -= count.toLong()
        }
        closeEntry()
    }

    private fun createHogBytes(vararg entries: Pair<String, ByteArray>): ByteArray =
        ByteArrayOutputStream().use { output ->
            output.write("DHF".toByteArray(Charsets.US_ASCII))
            entries.forEach { (name, data) ->
                output.write(fixedName(name, 13))
                output.write(leInt(data.size))
                output.write(data)
            }
            output.toByteArray()
        }

    private fun createTruncatedHogBytes(
        name: String,
        declaredSize: Int,
        payload: ByteArray,
    ): ByteArray =
        ByteArrayOutputStream().use { output ->
            output.write("DHF".toByteArray(Charsets.US_ASCII))
            output.write(fixedName(name, 13))
            output.write(leInt(declaredSize))
            output.write(payload)
            output.toByteArray()
        }

    private fun fixedName(
        name: String,
        size: Int,
    ): ByteArray {
        val out = ByteArray(size)
        val bytes = name.toByteArray(Charsets.US_ASCII)
        bytes.copyInto(out, endIndex = minOf(bytes.size, size))
        return out
    }

    private fun leInt(value: Int): ByteArray =
        byteArrayOf(
            (value and 0xff).toByte(),
            ((value shr 8) and 0xff).toByte(),
            ((value shr 16) and 0xff).toByte(),
            ((value shr 24) and 0xff).toByte(),
        )
}
