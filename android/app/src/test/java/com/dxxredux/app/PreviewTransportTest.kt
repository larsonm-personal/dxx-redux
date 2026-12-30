package com.dxxredux.app

import org.junit.Assert.assertEquals
import org.junit.Test

class PreviewTransportTest {
    @Test
    fun singleTrackSeeksClampAndPreservePlaybackState() {
        for (status in listOf(PreviewStatus.PAUSED, PreviewStatus.PLAYING)) {
            var state = PreviewSnapshot(status, 5_000, 24_000)
            val transport =
                PreviewTransport(
                    snapshot = { state },
                    start = { error("Unexpected start") },
                    pause = { error("Unexpected pause") },
                    stop = { error("Unexpected stop") },
                    seek = { state = state.copy(positionMs = it) },
                )
            transport.skip(-1)
            assertEquals(PreviewSnapshot(status, 0, 24_000), state)
            repeat(3) { transport.skip(1) }
            assertEquals(PreviewSnapshot(status, 24_000, 24_000), state)
        }
    }

    @Test
    fun playlistSkipsNeverFallBackToSeekingAtBoundaries() {
        val queue = listOf("first", "second", "third")
        var index = 0
        val transport =
            PreviewTransport(
                snapshot = { PreviewSnapshot(PreviewStatus.PLAYING, 5_000, 24_000) },
                start = {},
                pause = {},
                stop = {},
                seek = { error("Playlist commands must not seek") },
                navigate = { direction ->
                    if (index + direction in queue.indices) index += direction
                },
            )
        transport.skip(-1)
        assertEquals(0, index)
        repeat(4) { transport.skip(1) }
        assertEquals(2, index)
        transport.skip(-1)
        assertEquals(1, index)
    }

    @Test
    fun bothNativePreviewsUseTheSameStatesAndTimeUnits() {
        assertEquals(PreviewSnapshot(PreviewStatus.PLAYING, 400, 1000), nativePreviewSnapshot("1|400|1000"))
        assertEquals(
            PreviewSnapshot(PreviewStatus.PAUSED, 200, 500, "ymfm"),
            nativePreviewSnapshot("-1|200|500|ymfm"),
        )
        assertEquals(PreviewSnapshot(PreviewStatus.STOPPED, 500, 500), nativePreviewSnapshot("0|500|500"))
        assertEquals(PreviewSnapshot(PreviewStatus.STOPPED), nativePreviewSnapshot(""))
    }

    @Test
    fun seekingRequiresAnActiveTrackEvenAfterPlaybackReachedTheEnd() {
        var state = PreviewSnapshot(PreviewStatus.STOPPED, 500, 500)
        val positions = mutableListOf<Int>()
        val transport = PreviewTransport({ state }, {}, {}, {}, { positions += it })
        transport.seekTo(100)
        state = state.copy(status = PreviewStatus.LOADING)
        transport.seekTo(400)
        state = PreviewSnapshot(PreviewStatus.PLAYING)
        transport.seekTo(10)
        state = PreviewSnapshot(PreviewStatus.PAUSED, 10, 300)
        transport.seekTo(Long.MAX_VALUE)
        transport.seekTo(Long.MIN_VALUE)
        assertEquals(listOf(300, 0), positions)
    }
}
