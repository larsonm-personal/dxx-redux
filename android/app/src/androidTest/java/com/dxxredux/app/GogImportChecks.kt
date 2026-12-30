package com.dxxredux.app

import android.content.Context
import android.os.ParcelFileDescriptor
import java.io.File
import java.util.UUID

/** Exercise both JNI entry points with an existing file from an earlier import. */
internal fun checkGogImportCancellation(
    context: Context,
    installer: String,
) {
    val source = File(context.cacheDir, installer)
    val first = checkNotNull(GogImportBridge.listFiles(source.path)).first()
    val output = File(context.cacheDir, "gog-check-${UUID.randomUUID()}")
    check(output.mkdir())
    try {
        val existing = File(output, first.name)
        existing.parentFile?.mkdirs()
        existing.writeText("previous")

        fun cancel(afterStart: Boolean) =
            object : GogImportBridge.ExtractProgress {
                override fun onProgress(
                    currentFile: String,
                    bytesDone: Long,
                    bytesTotal: Long,
                ): Int {
                    check(currentFile.replace('\\', '/') == first.name)
                    return if (!afterStart || bytesDone > 0) 1 else 0
                }
            }

        fun verify(status: Int) {
            check(status == GogImportBridge.EXTRACT_CANCELLED)
            check(existing.isFile && existing.readText() == "previous") { "Cancellation lost the previous file" }
            check(output.walkTopDown().filter { it.isFile }.single() == existing)
        }

        verify(GogImportBridge.extractFiles(source.path, output.path, cancel(afterStart = false)))
        ParcelFileDescriptor.open(source, ParcelFileDescriptor.MODE_READ_ONLY).use { descriptor ->
            verify(GogImportBridge.extractFilesFromFd(descriptor.fd, output.path, cancel(afterStart = true)))
        }
    } finally {
        output.deleteRecursively()
    }
}
