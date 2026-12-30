package com.dxxredux.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class AtomicFilePublicationTest {
    @get:Rule val tmp = TemporaryFolder()

    @Test
    fun writeUtf8Batch_restoresEveryTargetAfterLaterPublishFailure() {
        val filesDir = tmp.newFolder("batchRollback")
        val root = File(filesDir, "root.cfg").apply { writeText("root-old") }
        val d1 = File(filesDir, "d1.cfg").apply { writeText("d1-old") }
        val d2 = File(filesDir, "d2.cfg").apply { writeText("d2-old") }

        try {
            AtomicFilePublication.writeUtf8Batch(
                listOf(root to "root-new", d1 to "d1-new", d2 to "d2-new"),
            ) { index, _, _ ->
                if (index == 2) error("injected third-target failure")
            }
            throw AssertionError("Expected injected publication failure")
        } catch (failure: IllegalStateException) {
            assertEquals("injected third-target failure", failure.message)
        }

        assertEquals("root-old", root.readText())
        assertEquals("d1-old", d1.readText())
        assertEquals("d2-old", d2.readText())
    }

    @Test
    fun failedManifestUpdateRestoresTheArchiveAndItsExtractedDirectory() {
        val archive = tmp.newFile("pack.7z").apply { writeText("old archive") }
        val cache = tmp.newFolder("pack")
        File(cache, "original").writeText("old files")
        val incoming = tmp.newFile("new.7z").apply { writeText("new archive") }
        val extracted = tmp.newFolder("new")
        File(extracted, "replacement").writeText("new files")
        val catalog = tmp.newFile("catalog.json").apply { writeText("old catalog") }

        val failure =
            assertThrows(IllegalStateException::class.java) {
                AtomicFilePublication.writeBytesBatch(
                    listOf(catalog to "new catalog".toByteArray()),
                    stagedFiles = listOf(incoming to archive),
                    stagedDirectory = extracted to cache,
                ) { _, _, destination ->
                    if (destination == catalog) {
                        assertEquals("new archive", archive.readText())
                        assertEquals("new files", File(cache, "replacement").readText())
                        error("failed to write catalog")
                    }
                }
            }

        assertEquals("failed to write catalog", failure.message)
        assertEquals("old archive", archive.readText())
        assertEquals("old files", File(cache, "original").readText())
        assertEquals("old catalog", catalog.readText())
        assertEquals("new archive", incoming.readText())
        assertEquals("new files", File(extracted, "replacement").readText())
        assertEquals(5, tmp.root.listFiles()?.size)
    }

    @Test
    fun overlappingDestinationsLeaveStagedFilesAndCatalogUntouched() {
        val catalog = tmp.newFile("catalog.json").apply { writeText("original") }
        val first = tmp.newFile("first.tmp").apply { writeText("first") }
        val second = tmp.newFile("second.tmp").apply { writeText("second") }

        assertThrows(IllegalArgumentException::class.java) {
            AtomicFilePublication.publishFiles(listOf(first to catalog, second to catalog))
        }
        assertThrows(IllegalArgumentException::class.java) {
            AtomicFilePublication.writeUtf8Batch(listOf(catalog to "a", catalog to "b"))
        }
        assertThrows(IllegalArgumentException::class.java) {
            AtomicFilePublication.writeBytesBatch(
                listOf(catalog to "updated".toByteArray()),
                stagedFiles = listOf(first to File(tmp.root, "./catalog.json")),
            )
        }
        assertEquals("first", first.readText())
        assertEquals("second", second.readText())
        assertEquals("original", catalog.readText())
        assertEquals(3, tmp.root.listFiles()?.size)
    }

    @Test
    fun aPublishedFileCannotBeTheSourceOfTheNextRename() {
        val incoming = tmp.newFile("incoming").apply { writeText("new") }
        val target = tmp.newFile("target").apply { writeText("old") }
        val other = File(tmp.root, "other")

        assertThrows(IllegalArgumentException::class.java) {
            AtomicFilePublication.publishFiles(listOf(incoming to target, target to other))
        }
        assertEquals("new", incoming.readText())
        assertEquals("old", target.readText())
        assertFalse(other.exists())
    }

    @Test
    fun failedCatalogPublicationReturnsStagedFilesToTheirOwner() {
        val catalog = tmp.newFile("catalog.json").apply { writeText("original") }
        val track = tmp.newFile("incoming.ogg").apply { writeText("recording") }
        val target = File(tmp.root, "published.ogg")
        val failure =
            runCatching {
                AtomicFilePublication.writeBytesBatch(
                    listOf(catalog to "new".toByteArray()),
                    stagedFiles = listOf(track to target),
                ) { _, _, file ->
                    if (file == catalog) {
                        assertEquals("recording", target.readText())
                        error("could not publish catalog")
                    }
                }
            }
        assertEquals("could not publish catalog", failure.exceptionOrNull()?.message)
        assertFalse(target.exists())
        assertEquals("recording", track.readText())
        assertEquals("original", catalog.readText())
    }

    @Test
    fun writeUtf8Batch_removesNewTargetDuringRollback() {
        val filesDir = tmp.newFolder("batchNewTargetRollback")
        val root = File(filesDir, "root.cfg")
        val d1 = File(filesDir, "d1.cfg").apply { writeText("d1-old") }

        try {
            AtomicFilePublication.writeUtf8Batch(listOf(root to "root-new", d1 to "d1-new")) {
                index,
                _,
                _,
                ->
                if (index == 1) error("injected second-target failure")
            }
            throw AssertionError("Expected injected publication failure")
        } catch (_: IllegalStateException) {
        }

        assertFalse(root.exists())
        assertEquals("d1-old", d1.readText())
    }

    @Test
    fun filePublicationPreservesAnExistingDirectory() {
        val target = tmp.newFolder("settings")
        val child = File(target, "keep.cfg").apply { writeText("original") }
        val failure = runCatching { AtomicFilePublication.writeUtf8(target, "wrong kind") }
        assertTrue(failure.isFailure)
        assertEquals("original", child.readText())
        assertEquals(
            listOf(target),
            tmp.root
                .listFiles()
                .orEmpty()
                .toList(),
        )
    }

    @Test
    fun blockedRestoreKeepsOriginalAndRollsBackOtherFiles() {
        val first = tmp.newFile("first").apply { writeText("first-old") }
        val second = tmp.newFile("second").apply { writeText("second-old") }
        val third = File(tmp.root, "third")
        val failure =
            runCatching {
                AtomicFilePublication.writeUtf8Batch(listOf(first to "a", second to "b", third to "c")) { index, _, _ ->
                    if (index == 2) {
                        check(second.delete() && second.mkdir())
                        File(second, "keep").writeText("preserve this directory")
                        error("failed publishing third file")
                    }
                }
            }.exceptionOrNull()

        assertEquals("failed publishing third file", failure?.message)
        assertEquals("first-old", first.readText())
        assertFalse(third.exists())
        assertEquals("preserve this directory", File(second, "keep").readText())
        assertEquals(1, failure?.suppressed?.size)
        val backup =
            tmp.root
                .listFiles()
                .orEmpty()
                .single { it.extension == "old" }
        assertEquals("second-old", backup.readText())
    }

    @Test
    fun stagedFilePairRestoresFirstWhenSecondRenameFails() {
        val first = tmp.newFile("audio.bin").apply { writeText("original") }
        val block = tmp.newFile("blocked")
        val staged = tmp.newFile("audio.tmp").apply { writeText("updated") }
        val other = tmp.newFile("index.tmp").apply { writeText("index") }
        val failure =
            runCatching {
                AtomicFilePublication.publishFiles(listOf(staged to first, other to File(block, "index.cue")))
            }

        assertTrue(failure.isFailure)
        assertEquals("original", first.readText())
        assertEquals("index", other.readText())
        assertFalse(
            tmp.root
                .listFiles()
                .orEmpty()
                .any { it.extension == "old" },
        )
    }
}
