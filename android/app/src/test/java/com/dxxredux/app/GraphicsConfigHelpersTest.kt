package com.dxxredux.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class GraphicsConfigHelpersTest {
    @Test
    fun presetsResetGraphicsForBothGamesAndRearmChooser() {
        val filesDir = filesDirWithConfigs()
        val noBackupFilesDir = tmp.newFolder("noBackup")
        updateAllConfigFiles(filesDir, listOf("MenuTexFilt" to "1", "GammaLevel" to "4"))
        for (preset in GameSettingsPreset.entries) {
            updateAllConfigFiles(
                filesDir,
                listOf("TexFilt" to "2", "MsaaLevel" to "4", "AnisoLevel" to "8"),
            )
            GraphicsFirstRunPreference.setEnabled(noBackupFilesDir, false)
            preset.resetGraphicsPreferences(filesDir, noBackupFilesDir)
            assertTrue(GraphicsFirstRunPreference.isEnabled(noBackupFilesDir))
            for (game in listOf("d1", "d2")) {
                val snapshot = readGraphicsConfigSnapshot(filesDir, game).toMap()
                assertEquals(0, snapshot["tex_filt"])
                assertEquals(0, snapshot["msaa_level"])
                assertEquals(0, snapshot["aniso_level"])
                assertEquals(if (preset == GameSettingsPreset.ORIGINAL) 0 else 1, snapshot["hud_tex_filt"])
                assertEquals(1, snapshot["menu_tex_filt"])
                assertEquals(4, snapshot["gamma_level"])
            }
            updateAllConfigFiles(filesDir, listOf("TexFilt" to "2", "HudTexFilt" to "1"))
            for (game in listOf("d1", "d2")) {
                val snapshot = readGraphicsConfigSnapshot(filesDir, game).toMap()
                assertEquals(2, snapshot["tex_filt"])
                assertEquals(1, snapshot["hud_tex_filt"])
            }
        }
    }

    @get:Rule
    val tmp = TemporaryFolder()

    private fun filesDirWithConfigs(): File {
        val filesDir = tmp.newFolder("filesDir")
        File(filesDir, "d1x-redux").mkdirs()
        File(filesDir, "d2x-redux").mkdirs()
        File(filesDir, "descent.cfg").writeText("TexFilt=0\n")
        File(filesDir, "d1x-redux/descent.cfg").writeText("TexFilt=1\n")
        File(filesDir, "d2x-redux/descent.cfg").writeText("TexFilt=2\n")
        return filesDir
    }

    private fun cfgText(
        filesDir: File,
        relative: String,
    ): String = File(filesDir, relative).readText()

    @Test
    fun presetFovSurvivesBothGameConfigSnapshotsAndManualOverride() {
        val filesDir = filesDirWithConfigs()
        for (preset in GameSettingsPreset.entries) {
            updateAllConfigFiles(filesDir, listOf("MainViewFov" to "120"))
            updateAllConfigFiles(filesDir, listOf("MainViewFov" to preset.mainViewFov.toString()))
            for (game in listOf("d1", "d2")) {
                assertEquals(0, readGraphicsConfigSnapshot(filesDir, game).toMap()["main_view_fov"])
            }
            assertEquals("1", readConfigValueForGame(filesDir, "d1", "TexFilt"))
            assertEquals("2", readConfigValueForGame(filesDir, "d2", "TexFilt"))
            updateAllConfigFiles(filesDir, listOf("MainViewFov" to "110"))
            for (game in listOf("d1", "d2")) {
                assertEquals(110, readGraphicsConfigSnapshot(filesDir, game).toMap()["main_view_fov"])
            }
        }
    }

    @Test
    fun readConfigValueForGame_usesRequestedGameBeforeRoot() {
        val filesDir = filesDirWithConfigs()

        assertEquals("1", readConfigValueForGame(filesDir, "d1", "TexFilt"))
        assertEquals("2", readConfigValueForGame(filesDir, "d2", "TexFilt"))
    }

    @Test
    fun updateAllConfigFiles_writesRootAndBothGameConfigs() {
        val filesDir = filesDirWithConfigs()

        updateAllConfigFiles(filesDir, listOf("ClassicDepth" to "1"))

        assertTrue(cfgText(filesDir, "descent.cfg").contains("ClassicDepth=1"))
        assertTrue(cfgText(filesDir, "d1x-redux/descent.cfg").contains("ClassicDepth=1"))
        assertTrue(cfgText(filesDir, "d2x-redux/descent.cfg").contains("ClassicDepth=1"))
    }

    @Test
    fun renderResolutionValidationProtectsMaintainedBudgetAndConfig() {
        assertFalse(isSupportedAndroidRenderResolution(319, 200))
        assertFalse(isSupportedAndroidRenderResolution(320, 199))
        assertTrue(isSupportedAndroidRenderResolution(320, 200))
        assertTrue(isSupportedAndroidRenderResolution(3840, 2160))
        assertFalse(isSupportedAndroidRenderResolution(3841, 2160))
        assertFalse(isSupportedAndroidRenderResolution(4096, 4096))
        assertFalse(isSupportedAndroidRenderResolution(60000, 60000))
        assertEquals(3840 to 2160, parseSupportedAndroidRenderResolution("3840x2160"))
        assertEquals(null, parseSupportedAndroidRenderResolution("60000x60000"))

        val root = tmp.newFolder("render-resolution")
        val cfg = root.resolve("descent.cfg").apply { writeText("ResolutionX=640\nResolutionY=480\n") }
        for (value in listOf("60000x60000", "-1x480", "640x480junk", "640X480", "640x")) {
            assertFalse(updateDescentCfgResolution(root, value))
            assertTrue(cfg.readText().contains("ResolutionX=640\nResolutionY=480"))
        }
        assertTrue(updateDescentCfgResolution(root, "1920x1080"))
        assertTrue(cfg.readText().contains("ResolutionX=1920\nResolutionY=1080"))
    }

    @Test
    fun updateAllConfigFiles_writesReplacementMetacharactersLiterally() {
        val filesDir = filesDirWithConfigs()
        val values = listOf("\$9", "\$0", "\${name}", "\\", "foo\\bar", "\\\\")

        for (value in values) {
            updateAllConfigFiles(filesDir, listOf("TexFilt" to value))

            for (relative in listOf("descent.cfg", "d1x-redux/descent.cfg", "d2x-redux/descent.cfg")) {
                assertEquals("TexFilt=$value\n", cfgText(filesDir, relative))
            }
        }
    }

    @Test
    fun cornerTextInset_writesRootAndBothGameConfigs() {
        val filesDir = filesDirWithConfigs()

        updateAllConfigFiles(filesDir, listOf("CornerTextInset" to "2"))

        assertEquals("2", readConfigValueForGame(filesDir, "d1", "CornerTextInset"))
        assertEquals("2", readConfigValueForGame(filesDir, "d2", "CornerTextInset"))
        assertTrue(cfgText(filesDir, "descent.cfg").contains("CornerTextInset=2"))
    }

    @Test
    fun updateConfigFilesForGame_writesRootAndSelectedGameOnly() {
        val filesDir = filesDirWithConfigs()

        updateConfigFilesForGame(filesDir, "d2", listOf("MovieTexFilt" to "1"))

        assertTrue(cfgText(filesDir, "descent.cfg").contains("MovieTexFilt=1"))
        assertTrue(cfgText(filesDir, "d2x-redux/descent.cfg").contains("MovieTexFilt=1"))
        assertFalse(cfgText(filesDir, "d1x-redux/descent.cfg").contains("MovieTexFilt="))
    }

    @Test
    fun readGraphicsConfigSnapshot_capturesCompleteGameConfigBeforeApply() {
        val filesDir = filesDirWithConfigs()
        File(filesDir, "d2x-redux/descent.cfg").writeText(
            """
            GammaLevel=4
            TexFilt=2
            MenuTexFilt=1
            HudTexFilt=0
            MainViewFov=110
            CornerTextInset=2
            AnisoLevel=8
            MsaaLevel=4
            ClassicDepth=1
            MovieTexFilt=1
            """.trimIndent() + "\n",
        )

        val snapshot = readGraphicsConfigSnapshot(filesDir, "d2")
        File(filesDir, "d2x-redux/descent.cfg").writeText("GammaLevel=0\nTexFilt=0\n")

        assertEquals(
            listOf(
                "gamma_level" to 4,
                "tex_filt" to 2,
                "menu_tex_filt" to 1,
                "hud_tex_filt" to 0,
                "main_view_fov" to 110,
                "corner_text_inset" to 2,
                "aniso_level" to 8,
                "msaa_level" to 4,
                "classic_depth" to 1,
                "movie_tex_filt" to 1,
            ),
            snapshot,
        )
    }

    @Test
    fun readGraphicsConfigSnapshot_excludesD2OnlyAndInvalidValuesForD1() {
        val filesDir = filesDirWithConfigs()
        File(filesDir, "d1x-redux/descent.cfg").writeText(
            "TexFilt=invalid\nMenuTexFilt=1\nMovieTexFilt=1\n",
        )

        assertEquals(listOf("menu_tex_filt" to 1), readGraphicsConfigSnapshot(filesDir, "d1"))
    }

    @Test
    fun applyGraphicsOptionSnapshot_reportsFailureForGenerationRetry() {
        val applied = mutableListOf<String>()

        val complete =
            applyGraphicsOptionSnapshot(listOf("gamma_level" to 4, "tex_filt" to 2, "msaa_level" to 4)) {
                name,
                _,
                ->
                applied.add(name)
                name != "tex_filt"
            }

        assertFalse(complete)
        assertEquals(listOf("gamma_level", "tex_filt"), applied)
    }

    @Test
    fun updateAllConfigFiles_preservesLargeUnknownContent() {
        val filesDir = filesDirWithConfigs()
        val unknown = "Unknown=" + "x".repeat(65_536) + "\n"
        File(filesDir, "descent.cfg").writeText(unknown + "TexFilt=0\n")

        updateAllConfigFiles(filesDir, listOf("TexFilt" to "2"))

        assertEquals(unknown + "TexFilt=2\n", File(filesDir, "descent.cfg").readText())
    }

    @Test
    fun configReadsMatchNativeLastAssignmentAndGamePrecedence() {
        val root = filesDirWithConfigs()
        File(root, "descent.cfg").writeText("MainViewFov=90\nGammaLevel=3\n")
        File(root, "d1x-redux/descent.cfg").writeText("MainViewFov=95\nMainViewFov=110\n")
        File(root, "d2x-redux/descent.cfg").writeText("MainViewFov=100\r\nMainViewFov=120\r\n")
        assertEquals("120", readConfigValue(root, "MainViewFov"))
        assertEquals("110", readConfigValueForGame(root, "d1", "MainViewFov"))
        assertEquals("3", readConfigValueForGame(root, "d2", "GammaLevel"))
        assertEquals(120, readGraphicsConfigSnapshot(root, "d2").toMap()["main_view_fov"])
    }

    @Test
    fun sharedSnapshotReadsProtectedSettingsOnceAndDoesNotSubstituteRawValues() {
        val root = filesDirWithConfigs()
        File(root, "d2x-redux/descent.cfg").writeText("TexFilt=1\nMsaaLevel=4\nGammaLevel=3\n")
        val previous = GraphicsConfigSerialization.nativeRead
        var reads = 0
        try {
            GraphicsConfigSerialization.nativeRead = {
                reads++
                mapOf("TexFilt" to 2)
            }
            val values = readConfigValues(root, listOf("TexFilt", "MsaaLevel", "GammaLevel"))
            assertEquals(mapOf("TexFilt" to "2", "GammaLevel" to "3"), values)
            assertEquals(1, reads)
        } finally {
            GraphicsConfigSerialization.nativeRead = previous
        }
    }

    @Test
    fun configWritePreservesUnknownRecordsAndUsesLiteralKeys() {
        val root = filesDirWithConfigs()
        val file = File(root, "descent.cfg")
        file.writeText("OtherXOption=1\r\nUnknown=trailing spaces  \r\n")
        updateAllConfigFiles(root, listOf("Other.Option" to "2", "Other.Option" to "3"))
        assertEquals("OtherXOption=1\r\nUnknown=trailing spaces  \r\nOther.Option=3\r\n", file.readText())
    }
}
