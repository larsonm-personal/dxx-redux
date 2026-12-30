package com.dxxredux.app

import org.junit.Assert.assertEquals
import org.junit.Test

class MissionArchiveProgressFormatTest {
    @Test
    fun countProgressDoesNotUseByteUnits() {
        assertEquals(
            "4 / 8",
            LauncherCopyProgress("Tracks", 4L, 8L, LauncherCopyProgress.Stage.TRACKS).formattedAmount(),
        )
    }

    @Test
    fun byteProgressStillUsesSizeUnits() {
        assertEquals(
            "4 B / 8 B",
            LauncherCopyProgress("Identifying music tracks: Mission.zip", 4L, 8L).formattedAmount(),
        )
    }
}
