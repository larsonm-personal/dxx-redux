package com.dxxredux.app

import android.util.Log
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import com.dxxredux.app.NavigationAlertDialog as AlertDialog

data class AudioFilePreviewLine(
    val text: String,
    val primary: Boolean = false,
    val small: Boolean = false,
)

@Composable
private fun MetadataPrintout(
    lines: List<AudioFilePreviewLine>?,
    loading: Boolean,
    emptyMessage: String,
) {
    when {
        loading -> {
            Text("Reading metadata...", fontSize = 12.sp)
        }

        lines.isNullOrEmpty() -> {
            Text(emptyMessage, fontSize = 12.sp)
        }

        else -> {
            lines.forEach { line ->
                Text(
                    line.text,
                    fontSize = if (line.small) 10.sp else 11.sp,
                    color =
                        if (line.primary) {
                            MaterialTheme.colorScheme.primary
                        } else {
                            MaterialTheme.colorScheme.onSurfaceVariant
                        },
                )
            }
        }
    }
}

internal fun formatPreviewTime(ms: Int): String {
    val seconds = ms / 1000
    return "%d:%02d".format(seconds / 60, seconds % 60)
}

@Composable
internal fun PreviewPlayerDialog(
    title: String,
    media: LauncherPreviewMediaSession,
    onDismiss: () -> Unit,
    available: Boolean = true,
    loadMetadata: (suspend () -> List<AudioFilePreviewLine>?)? = null,
    emptyMetadataMessage: String = "No readable embedded metadata.",
    details: @Composable () -> Unit,
) {
    val playFocus = remember { FocusRequester() }
    val sliderFocus = remember { FocusRequester() }
    val closeFocus = remember { FocusRequester() }
    var showMetadata by remember(media) { mutableStateOf(false) }
    var metadata by remember(media) { mutableStateOf<List<AudioFilePreviewLine>?>(null) }

    LaunchedEffect(media, showMetadata) {
        if (showMetadata && metadata == null && loadMetadata != null) {
            metadata =
                try {
                    withContext(Dispatchers.IO) { loadMetadata().orEmpty() }
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    Log.w("DXX-AudioPreview", "Could not load preview metadata", e)
                    emptyList()
                }
        }
    }

    AlertDialog(
        modifier = Modifier.repeatVerticalDpadFocus(closeFocus),
        onDismissRequest = onDismiss,
        title = { Text(title, fontSize = 16.sp) },
        text = {
            Column(
                modifier = Modifier.heightIn(max = 460.dp).verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                details()
                if (showMetadata) MetadataPrintout(metadata, metadata == null, emptyMetadataMessage)
                if (available) {
                    Spacer(modifier = Modifier.height(4.dp))
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        TextButton(
                            onClick = media::toggle,
                            modifier = Modifier.focusRequester(playFocus).tvFocusBorder(),
                        ) {
                            val label =
                                when (media.playback.status) {
                                    PreviewStatus.STOPPED -> "Play"
                                    PreviewStatus.LOADING -> "Cancel"
                                    PreviewStatus.PAUSED -> "Resume"
                                    PreviewStatus.PLAYING -> "Pause"
                                }
                            Text(label, fontSize = 13.sp)
                        }
                        if (media.playback.status == PreviewStatus.PAUSED ||
                            media.playback.status == PreviewStatus.PLAYING
                        ) {
                            TextButton(onClick = media::stop, modifier = Modifier.tvFocusBorder()) {
                                Text("Stop", fontSize = 13.sp)
                            }
                        }
                        if (loadMetadata != null) {
                            TextButton(
                                onClick = { showMetadata = !showMetadata },
                                modifier = Modifier.tvFocusBorder(),
                            ) { Text(if (showMetadata) "Hide metadata" else "Metadata", fontSize = 13.sp) }
                        }
                    }
                    PreviewSlider(media, sliderFocus, playFocus, closeFocus)
                }
            }
        },
        confirmButton = {
            TextButton(
                onClick = onDismiss,
                modifier =
                    Modifier
                        .focusRequester(closeFocus)
                        .focusProperties {
                            if (available) up = if (media.playback.canSeek) sliderFocus else playFocus
                        }.tvFocusBorder(),
            ) { Text("Close") }
        },
    )
}

@Composable
private fun PreviewSlider(
    media: LauncherPreviewMediaSession,
    sliderFocus: FocusRequester,
    playFocus: FocusRequester,
    closeFocus: FocusRequester,
) {
    val state = media.playback
    val durationMs = state.durationMs
    var draggingTo by remember(media, state.canSeek) { mutableStateOf<Int?>(null) }
    val positionMs = draggingTo ?: state.positionMs
    Slider(
        value = if (durationMs > 0) positionMs.toFloat() / durationMs else 0f,
        onValueChange = { fraction -> draggingTo = (fraction * durationMs).toInt() },
        onValueChangeFinished = {
            draggingTo?.let { media.seekTo(it.toLong()) }
            draggingTo = null
        },
        enabled = state.canSeek,
        modifier =
            Modifier
                .fillMaxWidth()
                .focusRequester(sliderFocus)
                .focusProperties {
                    up = playFocus
                    down = closeFocus
                }.tvFocusBorder()
                .repeatVerticalDpadFocus(),
    )
    if (durationMs > 0) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
        ) {
            Text(formatPreviewTime(positionMs), fontSize = 10.sp)
            Text(formatPreviewTime(durationMs), fontSize = 10.sp)
        }
    }
}
