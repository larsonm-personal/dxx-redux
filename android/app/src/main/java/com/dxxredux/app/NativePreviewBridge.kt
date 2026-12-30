package com.dxxredux.app

import kotlinx.coroutines.Job
import java.util.concurrent.atomic.AtomicLong

/** Each native player has its own lock. Stop and changes to renderer settings supersede pending starts */
internal abstract class NativePreviewBridge {
    protected val lifecycleLock = Any()
    private val requestedGeneration = AtomicLong()

    protected abstract fun nativeGetState(): String

    protected abstract fun nativePause()

    protected abstract fun nativeResume()

    protected abstract fun nativeStop()

    protected abstract fun nativeSeek(fraction: Float): Boolean

    fun reserveStart(): Long = requestedGeneration.incrementAndGet()

    protected fun invalidateStart() {
        requestedGeneration.incrementAndGet()
    }

    protected fun runReserved(
        generation: Long,
        start: () -> Boolean,
    ): Boolean =
        synchronized(lifecycleLock) {
            generation == requestedGeneration.get() && start()
        }

    fun getState(): PreviewSnapshot = nativePreviewSnapshot(synchronized(lifecycleLock) { nativeGetState() })

    fun pause() = synchronized(lifecycleLock) { nativePause() }

    fun resume() = synchronized(lifecycleLock) { nativeResume() }

    fun stop() =
        synchronized(lifecycleLock) {
            invalidateStart()
            nativeStop()
        }

    fun seek(fraction: Float): Boolean = synchronized(lifecycleLock) { nativeSeek(fraction) }

    private fun seekTo(positionMs: Int) {
        val state = getState()
        if (state.canSeek) seek(positionMs.toFloat() / state.durationMs)
    }

    fun transport(
        preparation: () -> Job? = { null },
        onSkip: ((Int) -> Unit)? = null,
        onCancelPending: () -> Unit = {},
        start: (Long) -> Unit,
    ) = PreviewTransport(
        snapshot = {
            if (preparation()?.isActive == true) PreviewSnapshot(PreviewStatus.LOADING) else getState()
        },
        start = {
            if (getState().status == PreviewStatus.PAUSED) resume() else start(reserveStart())
        },
        pause = ::pause,
        stop = {
            preparation()?.cancel()
            stop()
        },
        seek = ::seekTo,
        navigate = onSkip,
        cancelPendingNavigation = onCancelPending,
    )
}
