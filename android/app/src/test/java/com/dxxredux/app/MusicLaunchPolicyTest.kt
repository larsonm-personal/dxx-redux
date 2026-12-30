package com.dxxredux.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class MusicLaunchPolicyTest {
    @Test
    fun pilotMissionMusicDoesNotRequireThePreviouslySelectedDisc() {
        val pilot = NativePilotPreferences.MusicPrefs(true, "mission", true, 0, 8)
        assertEquals("mission", pilot.sourceForLaunch("cd"))
        assertEquals("cd", pilot.copy(source = "cd").sourceForLaunch("files"))
    }

    @Test
    fun launcherSelectionOnlyAppliesWithoutAPilot() {
        val absent = NativePilotPreferences.MusicPrefs(false, "midi", false, 0, 8)
        assertEquals("files", absent.sourceForLaunch("files"))
        assertEquals("mission", absent.sourceForLaunch("mission"))
        assertEquals("midi", absent.sourceForLaunch(null))
        assertEquals("midi", absent.sourceForLaunch("unknown"))
    }

    @Test
    fun otherSourcesSkipTheMissionArchiveLookup() {
        for (source in listOf("cd", "files", "midi", null, "unknown")) {
            val policy = resolveMusicLaunchPolicy(source) { error("Unexpected mission lookup for $source") }
            assertFalse(policy.useMissionZipSoundtrack)
        }
    }

    @Test
    fun selectedMissionSourceUsesBundledSoundtrack() {
        val policy = resolveMusicLaunchPolicy("mission") { true }

        assertEquals("1", policy.musicType)
        assertTrue(policy.useMissionZipSoundtrack)
        assertFalse(policy.useCdTrackOrder)
        assertFalse(policy.useCustomAudioFiles)
    }

    @Test
    fun latestExplicitCdSelectionWinsWhenMissionHasSoundtrack() {
        val policy = resolveMusicLaunchPolicy("cd") { true }

        assertEquals("2", policy.musicType)
        assertFalse(policy.useMissionZipSoundtrack)
        assertTrue(policy.useCdTrackOrder)
        assertFalse(policy.useCustomAudioFiles)
    }

    @Test
    fun latestExplicitFileSelectionWinsWhenMissionHasSoundtrack() {
        val policy = resolveMusicLaunchPolicy("files") { true }

        assertEquals("3", policy.musicType)
        assertFalse(policy.useMissionZipSoundtrack)
        assertFalse(policy.useCdTrackOrder)
        assertTrue(policy.useCustomAudioFiles)
    }

    @Test
    fun baseMidiSelectionDoesNotBecomeMissionSelection() {
        val policy = resolveMusicLaunchPolicy("midi") { true }

        assertEquals("1", policy.musicType)
        assertFalse(policy.useMissionZipSoundtrack)
    }

    @Test
    fun missionSelectionFallsBackToBuiltinWhenModHasNoSoundtrack() {
        val policy = resolveMusicLaunchPolicy("mission") { false }

        assertEquals("1", policy.musicType)
        assertFalse(policy.useMissionZipSoundtrack)
    }

    @Test
    fun missingOrUnknownSourceUsesPlayableMidiDefault() {
        for (source in listOf(null, "unknown")) {
            val policy = resolveMusicLaunchPolicy(source) { false }

            assertEquals("1", policy.musicType)
            assertFalse(policy.useCdTrackOrder)
            assertFalse(policy.useCustomAudioFiles)
        }
    }
}
