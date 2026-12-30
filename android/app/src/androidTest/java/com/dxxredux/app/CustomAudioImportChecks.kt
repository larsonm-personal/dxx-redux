package com.dxxredux.app

import android.content.Context
import android.net.Uri
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.runBlocking
import java.io.File
import java.util.UUID
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

/** Exercise the launcher's real document reads without changing the active music catalog. */
internal fun checkCustomAudioImport(context: Context) =
    runBlocking {
        val folder = File(context.cacheDir, "audio-check-${UUID.randomUUID()}")
        check(folder.mkdir())
        val sources = File(context.filesDir, "saf_provider_source")
        sources.mkdirs()
        val track = File(sources, "${folder.name}.mp3")
        val archive = File(sources, "${folder.name}.zip")

        fun uri(
            mode: String,
            file: File,
        ) = Uri.parse("content://${context.packageName}.saf-test/$mode/${file.name}")

        try {
            val audio = CustomAudioSetManager(folder)
            track.writeBytes(byteArrayOf(1, 2, 3, 4))
            check(importAudioFiles(context, audio, "Provider", listOf(uri("seekable", track))))
            val set = audio.getSets().single()
            val destination = audio.setDir(set.id)
            check(set.files == listOf(track.name))
            check(File(destination, track.name).readBytes().contentEquals(track.readBytes()))

            val bytes = byteArrayOf(5, 6, 7)
            ZipOutputStream(archive.outputStream()).use { zip ->
                zip.putNextEntry(ZipEntry("disc/second.ogg"))
                zip.write(bytes)
                zip.closeEntry()
            }
            val selection = listOf(uri("pipe", archive))
            val failure =
                runCatching {
                    importAudioFiles(context, audio, "", selection, set.id) { _, _, _ ->
                        throw CancellationException("cancel during copy")
                    }
                }
            check(failure.exceptionOrNull() is CancellationException)
            check(CustomAudioSetManager(folder).getSets() == listOf(set))
            check(destination.list()?.toList() == set.files)
            check(destination.parentFile?.list()?.toList() == listOf(set.id))

            check(importAudioFiles(context, audio, "", selection, set.id))
            val saved = CustomAudioSetManager(folder).getSets().single()
            check(saved.files == listOf(track.name, "second.ogg"))
            check(saved.label == set.label)
            check(File(destination, "second.ogg").readBytes().contentEquals(bytes))

            // The link option applies only to loose files in a mixed selection
            val linked = uri("seekable", track)
            check(importAudioFiles(context, audio, "Mixed", selection + linked, copyToStorage = false))
            val mixed = CustomAudioSetManager(folder).getSets().single { it.label == "Mixed" }
            check(mixed.files == listOf("second.ogg", track.name)) { "Missing mixed import: ${mixed.files}" }
            check(mixed.referencedUris == mapOf(track.name to linked.toString()))
            check(!File(audio.setDir(mixed.id), track.name).exists())
            check(File(audio.setDir(mixed.id), "second.ogg").readBytes().contentEquals(bytes))
        } finally {
            archive.delete()
            track.delete()
            folder.deleteRecursively()
        }
    }
