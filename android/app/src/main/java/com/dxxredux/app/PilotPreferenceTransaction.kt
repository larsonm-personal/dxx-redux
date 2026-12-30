package com.dxxredux.app

import java.io.File

private const val MAX_PILOT_PREF_FILE_BYTES = 16L * 1024L * 1024L
private const val MAX_PILOT_PREF_TOTAL_BYTES = 64L * 1024L * 1024L

// The newest pilot supplies weapon order, so rollback must restore timestamps too
internal class PilotPreferenceSnapshot(
    filesDir: File,
) {
    private data class Original(
        val file: File,
        val bytes: ByteArray,
        val modified: Long,
    )

    private val originals =
        buildList {
            var totalBytes = 0L
            for (game in listOf("d1x-redux", "d2x-redux")) {
                val root = File(filesDir, game)
                for (directory in listOf(root, File(root, "Players"))) {
                    if (!directory.isDirectory) continue
                    for (file in checkNotNull(directory.listFiles())) {
                        if (!file.isFile || !file.isPilotPreference()) continue
                        val length = file.length()
                        check(length in 0..MAX_PILOT_PREF_FILE_BYTES)
                        totalBytes += length
                        check(totalBytes <= MAX_PILOT_PREF_TOTAL_BYTES)
                        add(Original(file, file.readBytes(), file.lastModified()))
                    }
                }
            }
        }

    private fun File.isPilotPreference() =
        nameWithoutExtension.isNotEmpty() && (extension.equals("plr", true) || extension.equals("plx", true))

    fun restore() {
        AtomicFilePublication.writeBytesBatch(originals.map { it.file to it.bytes })
        for ((file, _, modified) in originals) {
            check(file.setLastModified(modified)) { "Could not restore the timestamp of $file" }
        }
    }
}

internal fun writePilotPreferencesToAll(
    filesDir: File,
    writeGame: (String) -> Int,
): Int =
    AtomicFilePublication.transaction {
        val snapshot =
            try {
                PilotPreferenceSnapshot(filesDir)
            } catch (_: Exception) {
                return@transaction -1
            }

        var failure: Throwable? = null
        try {
            val d1 = writeGame("d1")
            if (d1 >= 0) {
                val d2 = writeGame("d2")
                if (d2 >= 0) return@transaction d1 + d2
            }
        } catch (error: Throwable) {
            failure = error
        }

        try {
            snapshot.restore()
        } catch (rollback: Throwable) {
            if (failure == null) return@transaction -2
            failure.addSuppressed(rollback)
        }
        if (failure != null) throw failure
        -1
    }
