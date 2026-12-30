package com.dxxredux.app

import java.io.File
import java.io.FileOutputStream
import java.util.UUID

internal object AtomicFilePublication {
    private val lock = Any()

    fun <T> transaction(block: () -> T): T = synchronized(lock, block)

    fun writeUtf8(
        target: File,
        text: String,
        beforePublish: (File, File) -> Unit = { _, _ -> },
    ) = writeUtf8Batch(listOf(target to text)) { _, temporary, file -> beforePublish(temporary, file) }

    fun writeUtf8Batch(
        updates: List<Pair<File, String>>,
        beforePublish: (Int, File, File) -> Unit = { _, _, _ -> },
    ) = writeBytesBatch(
        updates.map { (file, text) ->
            file to text.toByteArray(Charsets.UTF_8)
        },
        beforePublish = beforePublish,
    )

    fun writeBytesBatch(
        updates: List<Pair<File, ByteArray>>,
        stagedFiles: List<Pair<File, File>> = emptyList(),
        stagedDirectory: Pair<File, File>? = null,
        beforePublish: (Int, File, File) -> Unit = { _, _, _ -> },
    ) = transaction {
        val staged = mutableListOf<BatchEntry>()
        try {
            for ((target, data) in updates) {
                target.parentFile?.mkdirs()
                val temporary = uniqueSibling(target, "tmp")
                staged.add(BatchEntry(temporary, target))
                writeSynced(temporary, data)
            }
            // Publish large files first and their metadata last. On rollback
            // the caller still owns the files it supplied.
            val files = stagedFiles.map { (temporary, target) -> BatchEntry(temporary, target) }
            val directory = stagedDirectory?.let { BatchEntry(it.first, it.second, directory = true) }
            publishLocked(files + listOfNotNull(directory) + staged, beforePublish)
        } finally {
            staged.forEach { it.temporary.delete() }
        }
    }

    fun publishDirectory(
        temporary: File,
        target: File,
        beforePublish: (File, File) -> Unit = { _, _ -> },
    ) = transaction {
        publishLocked(listOf(BatchEntry(temporary, target, directory = true))) { _, source, destination ->
            beforePublish(source, destination)
        }
    }

    fun publishFile(
        temporary: File,
        target: File,
        beforePublish: (File, File) -> Unit = { _, _ -> },
    ) = transaction {
        publishLocked(listOf(BatchEntry(temporary, target))) { _, source, destination ->
            beforePublish(source, destination)
        }
    }

    fun publishFiles(files: List<Pair<File, File>>) =
        transaction {
            publishLocked(files.map { (source, target) -> BatchEntry(source, target) })
        }

    fun uniqueSibling(
        target: File,
        suffix: String,
    ): File = File(target.parentFile, ".${target.name}.${UUID.randomUUID()}.$suffix")

    private class BatchEntry(
        val temporary: File,
        val target: File,
        val directory: Boolean = false,
    ) {
        var backup: File? = null
        var published = false
    }

    private fun publishLocked(
        entries: List<BatchEntry>,
        beforePublish: (Int, File, File) -> Unit = { _, _, _ -> },
    ) {
        // Each rename needs its own source and destination, including during rollback
        val paths = mutableSetOf<File>()
        for (entry in entries) {
            require(paths.add(entry.temporary.absoluteFile.normalize())) { "Repeated path ${entry.temporary}" }
            require(paths.add(entry.target.absoluteFile.normalize())) { "Repeated path ${entry.target}" }
        }
        try {
            for ((index, entry) in entries.withIndex()) {
                val target = entry.target
                check(if (entry.directory) entry.temporary.isDirectory else entry.temporary.isFile) {
                    "Missing staged data for $target"
                }
                target.parentFile?.mkdirs()
                beforePublish(index, entry.temporary, target)
                if (target.exists()) {
                    check(target.isDirectory == entry.directory) { "Wrong destination type for $target" }
                    val backup = uniqueSibling(target, "old")
                    check(renameWithRetries(target, backup)) { "Could not retain the original $target" }
                    entry.backup = backup
                }
                check(renameWithRetries(entry.temporary, target)) { "Could not publish $target" }
                entry.published = true
            }
        } catch (failure: Throwable) {
            for (entry in entries.asReversed()) {
                try {
                    if (entry.published && entry.target.exists()) {
                        check(
                            entry.target.isDirectory == entry.directory &&
                                renameWithRetries(entry.target, entry.temporary),
                        ) {
                            "Could not undo publication of ${entry.target}"
                        }
                    }
                    entry.backup?.let { backup ->
                        check(!entry.target.exists() && renameWithRetries(backup, entry.target)) {
                            "Could not restore ${entry.target} from $backup"
                        }
                    }
                } catch (rollback: Throwable) {
                    // Retain the original for recovery and keep restoring the rest
                    failure.addSuppressed(rollback)
                }
            }
            throw failure
        }
        for (entry in entries) {
            val backup = entry.backup ?: continue
            if (entry.directory) backup.deleteRecursively() else backup.delete()
        }
    }

    private fun writeSynced(
        target: File,
        data: ByteArray,
    ) {
        FileOutputStream(target).use { stream ->
            stream.write(data)
            stream.flush()
            stream.fd.sync()
        }
    }

    private fun renameWithRetries(
        source: File,
        target: File,
    ): Boolean {
        repeat(RENAME_ATTEMPTS) { attempt ->
            if (source.renameTo(target)) return true
            if (attempt + 1 < RENAME_ATTEMPTS) Thread.sleep(RENAME_RETRY_DELAY_MS)
        }
        return false
    }

    private const val RENAME_ATTEMPTS = 3
    private const val RENAME_RETRY_DELAY_MS = 10L
}
