package com.dxxredux.app

import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.IOException

class PickedModImportTest {
    private val dxa = ModManager.ModInfo("mod.dxa", "Mod", true, 0L, 42L, "both")
    private val level = dxa.copy(filename = "level.zip", displayName = "Level", kind = ModManager.MOD_KIND_MISSION_ZIP)
    private val cached =
        level.copy(
            filename = "pack.7z",
            displayName = "Pack",
            importMode = MissionZip.EXTRACTED_BUNDLE,
        )

    @Test
    fun successesRetainTheirOrderAndUseTheImportModeForTheCacheHint() =
        runBlocking {
            val files = listOf(dxa, level, cached).map { it.filename to it }
            val result = importPickedMods(files) { _, mod -> mod }

            assertTrue(result.contentChanged)
            assertTrue(result.failures.isEmpty())
            assertTrue(result.status.cachedLevelPack)
            assertEquals(
                "Imported mod: Mod; Imported level pack: Level; Extracted level pack: Pack (cached for faster launches)",
                result.status.text,
            )
        }

    @Test
    fun partialSuccessRefreshesContentAndKeepsEveryErrorVisible() =
        runBlocking {
            val result =
                importPickedMods(listOf("missing.dxa" to null, "broken.zip" to level, "pack.7z" to cached)) { _, mod ->
                    if (mod == level) throw IOException("no space")
                    mod
                }
            assertTrue(result.contentChanged)
            assertFalse(result.status.cachedLevelPack)
            assertEquals(
                listOf("Failed to import missing.dxa", "Failed to import broken.zip: no space"),
                result.failures,
            )
            assertEquals(result.failures.joinToString("; "), result.status.text)
        }

    @Test
    fun textInAFilenameCannotSignalSuccessOrSelectTheCacheHint() =
        runBlocking {
            val name = "Imported mod: Extracted level pack: failure.zip"
            val result = importPickedMods(listOf(name to Unit)) { _, _ -> null }

            assertFalse(result.contentChanged)
            assertFalse(result.status.cachedLevelPack)
            assertEquals("Failed to import $name", result.status.text)
        }

    @Test
    fun cancellationStopsBeforeOpeningAnotherFile() {
        val visited = mutableListOf<String>()
        assertThrows(CancellationException::class.java) {
            runBlocking {
                importPickedMods(listOf("first" to Unit, "second" to Unit)) { name, _ ->
                    visited += name
                    throw CancellationException()
                }
            }
        }
        assertEquals(listOf("first"), visited)
    }
}
