package com.dxxredux.app

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.view.MotionEvent

/**
 * Overlay button that appears during coop multiplayer when warp-to-player
 * is available.  Tapping warps to the displayed target.  Long-pressing
 * cycles to the next eligible target.
 *
 * android port: coop QoL -- Phase 5 warp button
 */
internal class WarpButtonOverlay(
    context: Context,
    private val currentTarget: () -> String,
    private val requestWarp: (target: String, cycle: Boolean) -> Unit,
) : PollingOverlay(context, POLL_INTERVAL_MS) {
    private var targetName = ""

    private val btnRect = RectF()

    private val bgPaint =
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0x88004400.toInt()
            style = Paint.Style.FILL
        }
    private val bgPressedPaint =
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xAA006600.toInt()
            style = Paint.Style.FILL
        }
    private val borderPaint =
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xCC00FF00.toInt()
            style = Paint.Style.STROKE
            strokeWidth = 2f
        }
    private val textPaint =
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xDD00FF00.toInt()
            textAlign = Paint.Align.CENTER
            isFakeBoldText = true
        }
    private val subTextPaint =
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = 0xAA00CC00.toInt()
            textAlign = Paint.Align.CENTER
        }

    public override fun poll() {
        val name = currentTarget()
        if (name != targetName) isPressed = false
        targetName = name
        visibility = if (name.isEmpty()) GONE else VISIBLE
    }

    override fun onSizeChanged(
        w: Int,
        h: Int,
        oldW: Int,
        oldH: Int,
    ) {
        super.onSizeChanged(w, h, oldW, oldH)
        val buttonBounds = TopEdgeActionButtonLayout.warp(w, h)
        val btnH = buttonBounds.bottom - buttonBounds.top
        btnRect.set(buttonBounds.left, buttonBounds.top, buttonBounds.right, buttonBounds.bottom)
        textPaint.textSize = btnH * 0.35f
        subTextPaint.textSize = btnH * 0.25f
        borderPaint.strokeWidth = btnH * 0.03f
    }

    override fun onDraw(canvas: Canvas) {
        if (targetName.isEmpty()) return
        val r = btnRect.height() * 0.15f
        canvas.drawRoundRect(btnRect, r, r, if (isPressed) bgPressedPaint else bgPaint)
        canvas.drawRoundRect(btnRect, r, r, borderPaint)

        val cx = btnRect.centerX()
        val topY = btnRect.top + btnRect.height() * 0.42f
        canvas.drawText("WARP", cx, topY, textPaint)

        val botY = btnRect.top + btnRect.height() * 0.75f
        canvas.drawText("to $targetName", cx, botY, subTextPaint)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean =
        handleActionButtonTouch(event, btnRect, polling && targetName.isNotEmpty()) { heldMs ->
            // A teammate can leave before the next poll
            if (targetName == currentTarget()) {
                requestWarp(targetName, heldMs > LONG_PRESS_MS)
            }
        }

    companion object {
        private const val POLL_INTERVAL_MS = 500L
        private const val LONG_PRESS_MS = 600L
    }
}
