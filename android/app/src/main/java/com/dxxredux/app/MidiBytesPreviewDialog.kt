package com.dxxredux.app

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

@Composable
fun MidiBytesPreviewDialog(
    title: String,
    trackName: String,
    detailLines: List<String>,
    isHmp: Boolean,
    loadBytes: suspend () -> ByteArray?,
    loadMetadata: (suspend () -> MidiMetadata?)? = null,
    onDismiss: () -> Unit,
    hogPath: String = "",
    autoPlay: Boolean = false,
    onSkip: ((Int) -> Unit)? = null,
    onCancelPending: () -> Unit = {},
) {
    val context = LocalContext.current
    var playbackStatus by remember { mutableStateOf<String?>(null) }
    var midiFallback by remember { mutableStateOf(false) }
    var loadError by remember { mutableStateOf<String?>(null) }
    val media =
        rememberNativePreviewSession(trackName, autoPlay, MidiPreviewBridge, onSkip, onCancelPending) { generation ->
            playbackStatus = null
            midiFallback = false
            loadError = null
            try {
                val soundfonts =
                    withContext(Dispatchers.IO) {
                        val data = checkNotNull(loadBytes()) { "Could not read $trackName" }
                        val started = MidiPreviewBridge.start(context, data, isHmp, hogPath, trackName, generation)
                        if (started) SoundfontStore(context).read() else null
                    }
                if (soundfonts == null) {
                    loadError = "Playback failed"
                    return@rememberNativePreviewSession
                }
                val renderer = MidiPreviewBridge.getState().renderer
                midiFallback = soundfonts.renderer == "ymfm" && renderer == "sf2"
                playbackStatus =
                    if (renderer == "ymfm") {
                        "Playing with ymfm FM"
                    } else {
                        val name =
                            soundfonts.fonts.firstOrNull { it.id == soundfonts.selected }?.name
                                ?: SoundfontCatalog.bundled(context).name
                        "Playing with MIDI $name"
                    }
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                loadError = "Playback failed: ${e.message}"
            }
        }

    PreviewPlayerDialog(
        title,
        media,
        onDismiss,
        loadMetadata =
            loadMetadata?.let { load ->
                { load()?.let(::midiMetadataPrintout)?.map(::AudioFilePreviewLine) }
            },
        emptyMetadataMessage = "No readable MIDI metadata.",
    ) {
        Text(trackName, fontSize = 14.sp, fontWeight = FontWeight.Medium)
        playbackStatus?.let {
            Text(it, fontSize = 12.sp)
        }
        if (midiFallback) {
            Text(
                "FM is unavailable for this song. Using MIDI soundfont playback instead.",
                fontSize = 12.sp,
                fontWeight = FontWeight.Bold,
            )
        }
        detailLines.forEach { line ->
            Text(
                line,
                fontSize = 12.sp,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }

        loadError?.let {
            Text(it, fontSize = 12.sp, color = MaterialTheme.colorScheme.error)
        }
    }
}

internal fun midiMetadataPrintout(metadata: MidiMetadata): List<String> =
    buildList {
        if (metadata.title.isNotBlank()) add("Title: ${metadata.title}")
        if (metadata.composer.isNotBlank()) add("Composer: ${metadata.composer}")
        add("SMF format ${metadata.smf_format}, ${metadata.track_count} tracks, division ${metadata.time_division}")
        if (metadata.inherited_from_midi) {
            add("Inherited from MIDI version: ${metadata.metadata_source_filename}")
        }
        metadata.text_events.forEach { event ->
            add("Track ${event.track_index + 1} ${event.type}: ${event.text}")
        }
        if (metadata.metadata_truncated) add("Metadata output was truncated.")
    }
