package com.dxxredux.app

import android.content.Context
import android.media.MediaPlayer
import android.net.Uri
import android.util.Log
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.sp
import java.io.File

private const val AUDIO_PREVIEW_TAG = "DXX-AudioPreview"

internal class AudioFilePreviewPlayer(
    private val context: Context,
    private val uri: Uri,
) {
    private var preparing = false
    private var finishedAt = 0
    private val owner =
        AudioPreviewResourceOwner<MediaPlayer> { player ->
            player.setOnPreparedListener(null)
            player.setOnCompletionListener(null)
            player.setOnErrorListener(null)
            runCatching { player.release() }
                .onFailure { Log.e(AUDIO_PREVIEW_TAG, "Failed to release audio preview", it) }
        }

    private fun release(
        expected: MediaPlayer? = owner.current,
        endPosition: Int = 0,
    ) {
        if (owner.release(expected)) {
            preparing = false
            finishedAt = endPosition
        }
    }

    private fun snapshot(): PreviewSnapshot {
        val player = owner.current ?: return PreviewSnapshot(PreviewStatus.STOPPED, finishedAt, finishedAt)
        if (preparing) return PreviewSnapshot(PreviewStatus.LOADING)
        return try {
            PreviewSnapshot(
                if (player.isPlaying) PreviewStatus.PLAYING else PreviewStatus.PAUSED,
                player.currentPosition,
                player.duration.coerceAtLeast(0),
            )
        } catch (e: IllegalStateException) {
            Log.e(AUDIO_PREVIEW_TAG, "Audio preview polling failed", e)
            release(player)
            PreviewSnapshot(PreviewStatus.STOPPED)
        }
    }

    private fun control(action: (MediaPlayer) -> Unit) {
        val player = owner.current ?: return
        try {
            action(player)
        } catch (e: IllegalStateException) {
            Log.e(AUDIO_PREVIEW_TAG, "Failed to control ${uri.lastPathSegment}", e)
            release(player)
        }
    }

    private fun play() {
        if (owner.current != null) {
            if (!preparing) control { it.start() }
            return
        }
        finishedAt = 0
        try {
            initializeAudioPreviewResource(owner, MediaPlayer()) { player ->
                player.setOnPreparedListener { prepared ->
                    if (owner.current === prepared) {
                        preparing = false
                        control { it.start() }
                    }
                }
                player.setOnCompletionListener { completed ->
                    if (owner.current === completed) {
                        release(completed, runCatching { completed.duration }.getOrDefault(0))
                    }
                }
                player.setOnErrorListener { failed, what, extra ->
                    Log.e(AUDIO_PREVIEW_TAG, "Audio preview error what=$what extra=$extra")
                    release(failed)
                    true
                }
                player.setAudioAttributes(previewAudioAttributes)
                player.setDataSource(context, uri)
                preparing = true
                player.prepareAsync()
            }
        } catch (e: Exception) {
            preparing = false
            Log.e(AUDIO_PREVIEW_TAG, "Failed to play ${uri.lastPathSegment}", e)
        }
    }

    fun transport(
        onSkip: ((Int) -> Unit)? = null,
        onCancelPending: () -> Unit = {},
    ) = PreviewTransport(
        snapshot = ::snapshot,
        start = ::play,
        pause = { control { it.pause() } },
        stop = { release() },
        seek = { target -> control { it.seekTo(target) } },
        navigate = onSkip,
        cancelPendingNavigation = onCancelPending,
    )
}

@Composable
fun AudioFilePreviewDialog(
    title: String,
    audioFile: File,
    lines: List<AudioFilePreviewLine>,
    loadMetadata: (suspend () -> List<AudioFilePreviewLine>)? = null,
    onDismiss: () -> Unit,
    autoPlay: Boolean = false,
    onSkip: ((Int) -> Unit)? = null,
    onCancelPending: () -> Unit = {},
    linkedUri: Uri? = null,
) {
    val context = LocalContext.current
    val player =
        remember(context, audioFile, linkedUri) {
            AudioFilePreviewPlayer(context, linkedUri ?: Uri.fromFile(audioFile))
        }
    val media = rememberPreviewMediaSession(audioFile.name, autoPlay, player.transport(onSkip, onCancelPending))
    PreviewPlayerDialog(
        title = title,
        media = media,
        onDismiss = onDismiss,
        available = linkedUri != null || remember(audioFile) { audioFile.isFile },
        loadMetadata = loadMetadata,
    ) {
        lines.forEach { line ->
            Text(
                line.text,
                fontSize = if (line.small) 10.sp else 12.sp,
                color =
                    if (line.primary) {
                        MaterialTheme.colorScheme.primary
                    } else if (line.small) {
                        MaterialTheme.colorScheme.onSurfaceVariant
                    } else {
                        MaterialTheme.colorScheme.onSurface
                    },
            )
        }
    }
}
