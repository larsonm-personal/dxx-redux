package com.dxxredux.app

import android.content.Context
import android.net.Uri
import android.os.ParcelFileDescriptor
import java.io.File
import java.io.IOException

/**
 * JNI bridge for CD audio preview playback in the launcher.
 *
 * Uses a standalone C player (cd_preview.c) that reads BIN/CUE files
 * directly via fopen and outputs through OpenSL ES -- no SDL required.
 * Shares PCM decode and resample logic with the in-game player
 * (rbaudio_bin.c) so bugs surface in both code paths.
 */
internal object CdPreviewBridge : NativePreviewBridge() {
    init {
        System.loadLibrary("dxx-redux-d2")
    }

    /** The native player duplicates each BIN descriptor before this returns. Call on IO */
    fun start(
        context: Context,
        source: AudioSourceManager.AudioSource,
        audioTrack: Int,
        generation: Long = reserveStart(),
    ): Boolean {
        val cuePath = resolveCdAudioSourceFile(context.filesDir, source.cuePath).absolutePath
        val sampleRate = previewSampleRate(context)
        val paths = resolveCdPreviewLocalBinPaths(context.filesDir, source)
        if (paths != null) {
            return runReserved(generation) {
                if (paths.size == 1) {
                    nativeStart(paths.first(), cuePath, audioTrack, sampleRate)
                } else {
                    nativeStartMulti(paths.toTypedArray(), cuePath, audioTrack, sampleRate)
                }
            }
        }
        if (source.binContentUris.isEmpty()) return false

        // CUE file indices refer to the original order, even with a mix of local and linked files
        val handles = mutableListOf<ParcelFileDescriptor>()
        try {
            for (path in source.binContentUris) {
                handles +=
                    if (isLocalCdContentPath(path)) {
                        ParcelFileDescriptor.open(File(path), ParcelFileDescriptor.MODE_READ_ONLY)
                    } else {
                        context.contentResolver.openFileDescriptor(Uri.parse(path), "r")
                            ?: throw IOException("Could not open BIN URI: $path")
                    }
            }
            return runReserved(generation) {
                if (handles.size == 1) {
                    nativeStartFd(handles.first().fd, cuePath, audioTrack, sampleRate)
                } else {
                    nativeStartMultiFd(handles.map { it.fd }.toIntArray(), cuePath, audioTrack, sampleRate)
                }
            }
        } finally {
            handles.forEach { runCatching { it.close() } }
        }
    }

    // ── JNI declarations ──────────────────────────────────────────

    @JvmStatic private external fun nativeStart(
        binPath: String,
        cuePath: String,
        audioTrack: Int,
        sampleRate: Int,
    ): Boolean

    @JvmStatic private external fun nativeStartMulti(
        binPaths: Array<String>,
        cuePath: String,
        audioTrack: Int,
        sampleRate: Int,
    ): Boolean

    @JvmStatic private external fun nativeStartFd(
        fd: Int,
        cuePath: String,
        audioTrack: Int,
        sampleRate: Int,
    ): Boolean

    @JvmStatic private external fun nativeStartMultiFd(
        fds: IntArray,
        cuePath: String,
        audioTrack: Int,
        sampleRate: Int,
    ): Boolean

    external override fun nativeStop()

    external override fun nativePause()

    external override fun nativeResume()

    external override fun nativeSeek(fraction: Float): Boolean

    external override fun nativeGetState(): String
}
