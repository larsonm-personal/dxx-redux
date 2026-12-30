package com.dxxredux.app

import kotlinx.coroutines.CancellationException
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class OwnedCacheDirectoriesTest {
    @get:Rule val temporaryFolder = TemporaryFolder()

    @Test
    fun closingOneImportPreservesAnotherAndOnlyReportsAbandonedFiles() {
        val files = temporaryFolder.newFolder("imports")
        val root = File(files, "tmp")
        ImportWorkspace(files).use { selection ->
            val picked = File(selection.directory, "descent.hog").apply { writeText("pending") }
            val abandoned = OwnedCacheDirectories.create(root)
            File(abandoned, "partial").writeText("partial")
            val legacy = File(root, "installer.exe").apply { writeText("legacy") }
            val second = ImportWorkspace(files)
            val copy = File(second.directory, picked.name).apply { writeText("demo") }

            assertEquals(setOf(abandoned.name, legacy.name), ImportWorkspace.cleanStale(files).toSet())
            assertFalse(abandoned.exists())
            assertFalse(legacy.exists())
            assertEquals("demo", copy.readText())
            second.close()
            assertFalse(copy.parentFile!!.exists())
            assertEquals("pending", picked.readText())
            assertEquals(picked.parentFile, selection.directory)
        }
        assertTrue(root.list().orEmpty().isEmpty())
    }

    @Test
    fun cancelledAndUnusedImportsLeaveNoScratchFiles() {
        val files = temporaryFolder.newFolder("cancel")
        val root = File(files, "tmp")
        val unused = ImportWorkspace(files)
        unused.close()
        assertThrows(CancellationException::class.java) { unused.directory }
        assertFalse(root.exists())
        assertThrows(CancellationException::class.java) {
            ImportWorkspace(files).use {
                File(it.directory, "partial").writeText("partial")
                throw CancellationException("cancel")
            }
        }
        assertTrue(root.list().orEmpty().isEmpty())
    }

    @Test
    fun deleteRefusesDirectoriesOutsideTheOwnedRoot() {
        val base = temporaryFolder.newFolder("delete-scope")
        val root = File(base, "preview")
        val owned = OwnedCacheDirectories.create(root)
        val outside = File(base, owned.name).apply { mkdirs() }
        File(outside, "keep.txt").writeText("keep")

        assertFalse(OwnedCacheDirectories.delete(root, outside))
        assertTrue(File(outside, "keep.txt").isFile)
        assertTrue(OwnedCacheDirectories.delete(root, owned))
        assertFalse(owned.exists())
    }

    @Test
    fun pruneDeletesOnlyOldUuidChildren() {
        val base = temporaryFolder.newFolder("prune")
        val root = File(base, "preview")
        val old = OwnedCacheDirectories.create(root)
        val fresh = OwnedCacheDirectories.create(root)
        val unrelated = File(root, "do-not-delete").apply { mkdirs() }
        check(old.setLastModified(1_000L))
        check(fresh.setLastModified(9_000L))
        check(unrelated.setLastModified(1_000L))

        assertEquals(1, OwnedCacheDirectories.prune(root, maxAgeMs = 5_000L, nowMs = 10_000L))
        assertFalse(old.exists())
        assertTrue(fresh.isDirectory)
        assertTrue(unrelated.isDirectory)
    }

    @Test
    fun atomicWritePublishesOnlyTheFinalFile() {
        val root = File(temporaryFolder.newFolder("atomic-write"), "preview")
        val directory = OwnedCacheDirectories.create(root)

        val target = OwnedCacheDirectories.writeUtf8Atomically(directory, "request.json", "{\"ready\":true}\n")

        assertEquals("{\"ready\":true}\n", target.readText())
        assertFalse(File(directory, "request.json.tmp").exists())
    }
}
