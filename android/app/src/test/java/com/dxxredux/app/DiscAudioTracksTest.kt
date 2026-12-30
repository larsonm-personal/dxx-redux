package com.dxxredux.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test
import java.io.Closeable
import java.io.FileNotFoundException

class DiscAudioTracksTest {
    private fun track(
        number: Int,
        file: Int,
        audio: Boolean = true,
    ) = DiscImportBridge.CueTrack(number, if (audio) 1 else 0, file, 0, 75, "")

    @Test
    fun opensOnlyAudioImagesOnceAndReportsAllAudioTracks() {
        val tracks =
            listOf(
                track(1, 0, audio = false),
                track(2, 1),
                track(3, 1),
                track(4, 2),
                track(5, 3),
                track(6, 4),
            )
        val events = mutableListOf<String>()
        val progress = mutableListOf<Pair<Int, Int>>()
        val names =
            identifyDiscAudio(
                tracks,
                onProgress = { current, total -> progress.add(current to total) },
                openImage = { index ->
                    events.add("open $index")
                    when (index) {
                        2 -> null
                        3 -> throw FileNotFoundException()
                        else -> Closeable { events.add("close $index") }
                    }
                },
            ) { _, track ->
                events.add("read ${track.trackNum}")
                if (track.trackNum == 3) null else "song ${track.trackNum}"
            }
        assertEquals(mapOf(2 to "song 2", 6 to "song 6"), names)
        assertEquals((1..5).map { it to 5 }, progress)
        assertEquals(
            listOf("open 1", "read 2", "read 3", "close 1", "open 2", "open 3", "open 4", "read 6", "close 4"),
            events,
        )
    }

    @Test
    fun releasesCurrentImageWhenMatchingStops() {
        val closed = mutableListOf<Int>()
        assertThrows(IllegalStateException::class.java) {
            identifyDiscAudio(
                listOf(track(1, 0), track(2, 1)),
                onProgress = null,
                openImage = { index -> Closeable { closed.add(index) } },
            ) { _, _ -> error("stop") }
        }
        assertEquals(listOf(0), closed)
    }
}
