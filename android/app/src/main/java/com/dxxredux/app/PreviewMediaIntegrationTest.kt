package com.dxxredux.app

import android.content.Context
import android.media.AudioManager
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.system.Os
import android.system.OsConstants
import android.view.KeyEvent
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeout
import java.io.ByteArrayOutputStream
import java.io.DataOutputStream
import java.io.File
import kotlin.math.abs

/** Device integration test invoked by the launcher automation runner */
internal suspend fun testPreviewMediaControls(
    context: Context,
    audioPath: String,
    mediaKeySessionReady: (LauncherPreviewMediaSession) -> Boolean = { true },
) = withContext(Dispatchers.Main) {
    check(BuildConfig.DEBUG)
    val audioFile = File(context.filesDir, audioPath)
    check(audioFile.isFile) { "Missing preview test audio: $audioPath" }
    val scratch = File(context.cacheDir, "preview-media-test").apply { mkdirs() }
    val bin = File(scratch, "test.bin")
    val cue = File(scratch, "test.cue")
    withContext(Dispatchers.IO) {
        val sector = ByteArray(2352)
        bin.outputStream().use { output -> repeat(45 * 75) { output.write(sector) } }
        cue.writeText("FILE \"test.bin\" BINARY\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n")
        ParcelFileDescriptor.open(bin, ParcelFileDescriptor.MODE_READ_ONLY).use { file ->
            val pos = Os.lseek(file.fileDescriptor, 37L, OsConstants.SEEK_SET)
            val track = checkNotNull(FingerprintBridge.fingerprintDiscTrackFd(file.fd, 75, 10 * 75))
            check(track.encoded.isNotEmpty() && track.durationMs == 10_000)
            check(FingerprintBridge.fingerprintDiscTrackFd(file.fd, 44 * 75, 2 * 75) == null)
            check(Os.lseek(file.fileDescriptor, 0L, OsConstants.SEEK_CUR) == pos)
        }
        val audio = checkNotNull(FingerprintBridge.fingerprintAudioFile(audioFile.absolutePath))
        check(audio.encoded.isNotEmpty() && audio.durationMs > 0)
        check(MidiPreviewBridge.init(context)) { "MIDI renderer initialization failed" }
    }
    val midi =
        ByteArrayOutputStream()
            .also { output ->
                DataOutputStream(output).use { data ->
                    data.writeBytes("MThd")
                    data.writeInt(6)
                    data.writeShort(0)
                    data.writeShort(1)
                    data.writeShort(480)
                    // 45 seconds at the default 500000 us/quarter tempo
                    val events =
                        byteArrayOf(
                            0,
                            0x90.toByte(),
                            60,
                            30,
                            0x82.toByte(),
                            0xd1.toByte(),
                            0x40,
                            0x80.toByte(),
                            60,
                            0,
                            0,
                            0xff.toByte(),
                            0x2f,
                            0,
                        )
                    data.writeBytes("MTrk")
                    data.writeInt(events.size)
                    data.write(events)
                }
            }.toByteArray()
    val disc =
        AudioSourceManager.AudioSource(
            id = "test",
            cuePath = cue.absolutePath,
            binPaths = listOf(bin.absolutePath),
            discLabel = "Test",
            discId = "unknown",
            trackCount = 1,
            audioTrackCount = 1,
            legacyDiscId = 0L,
        )
    val players =
        listOf(
            "MIDI" to
                MidiPreviewBridge.transport { generation ->
                    check(MidiPreviewBridge.start(context, midi, false, generation = generation))
                },
            "CD" to
                CdPreviewBridge.transport { generation ->
                    check(CdPreviewBridge.start(context, disc, 1, generation))
                },
            "MP3" to AudioFilePreviewPlayer(context, Uri.fromFile(audioFile)).transport(),
        )
    val audio = context.getSystemService(AudioManager::class.java)

    suspend fun press(key: Int) {
        LauncherDebugLog.log("preview-media-test dispatch ${KeyEvent.keyCodeToString(key)}")
        audio.dispatchMediaKeyEvent(KeyEvent(KeyEvent.ACTION_DOWN, key))
        audio.dispatchMediaKeyEvent(KeyEvent(KeyEvent.ACTION_UP, key))
        delay(250)
    }
    // Rejected ordinary requests leave the native bridges ready for the successful starts below
    val missingFont = File(scratch, "absent-preview-font.sf2")
    val missingBin = File(scratch, "absent-preview-track.bin")
    check(!missingFont.exists() && !missingBin.exists())
    check(!MidiPreviewBridge.validateSoundfont(missingFont.path))
    check(MidiPreviewBridge.getState().status == PreviewStatus.STOPPED)
    check(!MidiPreviewBridge.seek(0.5f))
    check(!CdPreviewBridge.start(context, disc.copy(binPaths = listOf(missingBin.path)), 1))
    check(CdPreviewBridge.getState().status == PreviewStatus.STOPPED)
    check(!CdPreviewBridge.seek(0.5f))
    LauncherDebugLog.log("preview-media-test PASS rejected requests")

    // A short local track followed by a linked one must keep the CUE file order
    val intro = File(scratch, "intro.bin")
    val mixedCue = File(scratch, "mixed.cue")
    try {
        withContext(Dispatchers.IO) {
            intro.writeBytes(ByteArray(75 * 2352))
            mixedCue.writeText(
                "FILE \"intro.bin\" BINARY\n  TRACK 01 AUDIO\n    INDEX 01 00:00:00\n" +
                    "FILE \"test.bin\" BINARY\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n",
            )
            val mixed =
                disc.copy(
                    cuePath = mixedCue.absolutePath,
                    binPaths = emptyList(),
                    binContentUris = listOf(intro.path, Uri.fromFile(bin).toString()),
                    trackCount = 2,
                    audioTrackCount = 2,
                )
            check(CdPreviewBridge.start(context, mixed, 2))
            check(CdPreviewBridge.getState().durationMs == 45_000) { "Wrong BIN used for track 2" }
        }
    } finally {
        CdPreviewBridge.stop()
        intro.delete()
        mixedCue.delete()
    }

    for ((name, player) in players) {
        val media = LauncherPreviewMediaSession(context, "Test $name") { player }

        suspend fun expect(
            label: String,
            condition: (PreviewSnapshot) -> Boolean,
        ) {
            repeat(40) {
                media.refresh()
                if (condition(media.playback) && player.snapshot().status == media.playback.status) return
                delay(100)
            }
            error("$name $label: ${player.snapshot()}")
        }
        try {
            media.play()
            expect("start") {
                it.status == PreviewStatus.PLAYING && it.durationMs > 20_000 && mediaKeySessionReady(media)
            }
            press(KeyEvent.KEYCODE_MEDIA_PAUSE)
            expect("pause") { it.status == PreviewStatus.PAUSED }
            val initial = player.snapshot().positionMs
            press(KeyEvent.KEYCODE_MEDIA_NEXT)
            expect("paused +10s") { it.status == PreviewStatus.PAUSED && abs(it.positionMs - initial - 10_000) < 700 }
            press(KeyEvent.KEYCODE_MEDIA_PREVIOUS)
            expect("paused -10s") { it.status == PreviewStatus.PAUSED && abs(it.positionMs - initial) < 700 }
            press(KeyEvent.KEYCODE_MEDIA_PREVIOUS)
            expect("clamp start") { it.status == PreviewStatus.PAUSED && it.positionMs < 700 }
            // An explicit Pause must not toggle back to playing
            press(KeyEvent.KEYCODE_MEDIA_PAUSE)
            expect("idempotent pause") { it.status == PreviewStatus.PAUSED }
            press(KeyEvent.KEYCODE_MEDIA_PLAY)
            expect("resume") { it.status == PreviewStatus.PLAYING }
            press(KeyEvent.KEYCODE_MEDIA_NEXT)
            expect("playing +10s") { it.status == PreviewStatus.PLAYING && it.positionMs >= 9_500 }
            press(KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE)
            expect("toggle pause") { it.status == PreviewStatus.PAUSED }
            press(KeyEvent.KEYCODE_MEDIA_STOP)
            expect("stop") { it.status == PreviewStatus.STOPPED }
            check(
                !LauncherPreviewMediaSession.dispatchKeyEvent(
                    KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_MEDIA_PLAY),
                ),
            )
            media.foreground = false
            media.play()
            check(player.snapshot().status == PreviewStatus.STOPPED) { "$name restarted outside launcher" }
            // Native playback is shared. A retired dialog can be disposed after the next one starts
            media.foreground = true
            media.play()
            expect("restart") { it.status == PreviewStatus.PLAYING }
            val next = LauncherPreviewMediaSession(context, "Next $name") { player }
            try {
                next.play()
                withTimeout(4_000) {
                    while (player.snapshot().status == PreviewStatus.LOADING) delay(20)
                }
                next.refresh()
                check(next.playback.status == PreviewStatus.PLAYING) { "$name replacement did not start" }
                media.release()
                check(player.snapshot().status == PreviewStatus.PLAYING) { "$name stopped by the old dialog" }
            } finally {
                next.release()
            }
            LauncherDebugLog.log("preview-media-test PASS $name")
        } finally {
            media.release()
        }
    }
    bin.delete()
    cue.delete()
}
