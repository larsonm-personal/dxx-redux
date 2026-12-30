package com.dxxredux.app

import android.content.Context
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Typeface
import android.view.View
import java.util.EnumSet

internal enum class OverlayPause { UI, GRAPHICS_CONFIRMATION, DETACHED }

/** In-game overlays that sample the engine or launcher on the UI thread */
internal abstract class PollingOverlay(
    context: Context,
    private val intervalMs: Long,
) : View(context) {
    // Releasing a graphics confirmation must not resume a background activity
    private val pauses = EnumSet.noneOf(OverlayPause::class.java)
    private var requested = false
    protected var polling = false
        private set

    private val tick =
        object : Runnable {
            override fun run() {
                if (!polling) return
                DormancyDiagnostics.recordIndependentOverlayPoll()
                poll()
                invalidate()
                if (polling) postDelayed(this, intervalMs)
            }
        }

    protected abstract fun poll()

    private fun updatePolling() {
        val active = requested && pauses.isEmpty()
        if (polling == active) return
        polling = active
        if (active) post(tick) else removeCallbacks(tick)
    }

    // The warp button polls even while hidden to find out when it can appear
    fun startPolling() {
        requested = true
        updatePolling()
    }

    open fun show() {
        visibility = VISIBLE
        startPolling()
    }

    open fun hide() {
        visibility = GONE
        requested = false
        updatePolling()
    }

    fun toggle() {
        if (visibility == VISIBLE) hide() else show()
    }

    fun suspendPolling(reason: OverlayPause = OverlayPause.UI) {
        pauses.add(reason)
        updatePolling()
    }

    fun resumePolling(reason: OverlayPause = OverlayPause.UI) {
        pauses.remove(reason)
        updatePolling()
    }

    override fun onDetachedFromWindow() {
        suspendPolling(OverlayPause.DETACHED)
        super.onDetachedFromWindow()
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        resumePolling(OverlayPause.DETACHED)
    }

    protected fun monospacePaint(color: Int = Color.WHITE): Paint =
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            this.color = color
            typeface = Typeface.MONOSPACE
        }

    protected fun fillPaint(color: Int): Paint = Paint().apply { this.color = color }
}
