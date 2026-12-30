package com.dxxredux.app

internal enum class PreviewStatus { STOPPED, LOADING, PLAYING, PAUSED }

internal data class PreviewSnapshot(
    val status: PreviewStatus,
    val positionMs: Int = 0,
    val durationMs: Int = 0,
    val renderer: String? = null,
) {
    val canPause: Boolean
        get() = status == PreviewStatus.PLAYING || status == PreviewStatus.LOADING

    val canSeek: Boolean
        get() = durationMs > 0 && (status == PreviewStatus.PLAYING || status == PreviewStatus.PAUSED)
}

// jni_cd_preview.c and jni_midi_preview.c return state|position_ms|duration_ms[|renderer]
internal fun nativePreviewSnapshot(raw: String): PreviewSnapshot {
    val fields = raw.split('|')
    if (fields.size !in 3..4) return PreviewSnapshot(PreviewStatus.STOPPED)
    val status =
        when (fields[0]) {
            "1" -> PreviewStatus.PLAYING
            "-1" -> PreviewStatus.PAUSED
            else -> PreviewStatus.STOPPED
        }
    return PreviewSnapshot(
        status,
        fields[1].toIntOrNull() ?: 0,
        fields[2].toIntOrNull() ?: 0,
        fields.getOrNull(3),
    )
}

// Null navigation means a single-track preview; a boundary callback is a no-op
internal class PreviewTransport(
    val snapshot: () -> PreviewSnapshot,
    val start: () -> Unit,
    val pause: () -> Unit,
    val stop: () -> Unit,
    private val seek: (Int) -> Unit,
    val navigate: ((Int) -> Unit)? = null,
    val cancelPendingNavigation: () -> Unit = {},
) {
    fun seekTo(
        positionMs: Long,
        state: PreviewSnapshot = snapshot(),
    ) {
        if (state.canSeek) seek(positionMs.coerceIn(0, state.durationMs.toLong()).toInt())
    }

    fun skip(direction: Int) {
        if (navigate != null) {
            navigate(direction)
        } else {
            val state = snapshot()
            seekTo(state.positionMs + direction * 10_000L, state)
        }
    }
}
