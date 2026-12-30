package com.dxxredux.app

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.view.MotionEvent
import android.view.View
import kotlin.math.min

/** Full-screen overlay that takes a touch only if it starts on its button. */
internal abstract class MultiplayerActionButtonView(
    context: Context,
    private val fillColor: Int,
    private val pressedColor: Int,
    borderColor: Int,
    textColor: Int,
    private val textScale: Float,
) : View(context) {
    private val bounds = RectF()
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val border =
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = borderColor
            style = Paint.Style.STROKE
        }
    private val text =
        Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = textColor
            textAlign = Paint.Align.CENTER
            isFakeBoldText = true
        }

    protected var label = ""
        set(value) {
            if (field == value) return
            // The requested player may change between touch down and up.
            isPressed = false
            field = value
            contentDescription = value
            invalidate()
        }

    protected abstract fun buttonBounds(
        width: Int,
        height: Int,
    ): ActionButtonBounds

    override fun onSizeChanged(
        w: Int,
        h: Int,
        oldW: Int,
        oldH: Int,
    ) {
        super.onSizeChanged(w, h, oldW, oldH)
        val button = buttonBounds(w, h)
        bounds.set(button.left, button.top, button.right, button.bottom)
        text.textSize = bounds.height() * textScale
        border.strokeWidth = min(w, h) * 0.003f
    }

    override fun onDraw(canvas: Canvas) {
        if (label.isEmpty()) return
        val radius = bounds.height() / 2f
        fill.color = if (isPressed) pressedColor else fillColor
        canvas.drawRoundRect(bounds, radius, radius, fill)
        canvas.drawRoundRect(bounds, radius, radius, border)
        val baseline = bounds.centerY() - (text.descent() + text.ascent()) / 2f
        canvas.drawText(label, bounds.centerX(), baseline, text)
    }

    override fun onVisibilityChanged(
        changedView: View,
        visibility: Int,
    ) {
        super.onVisibilityChanged(changedView, visibility)
        if (visibility != VISIBLE) isPressed = false
    }

    override fun onTouchEvent(event: MotionEvent): Boolean =
        handleActionButtonTouch(event, bounds, label.isNotEmpty()) { performClick() }
}

/** A second pointer, interruption or release outside the button cancels the press */
internal inline fun View.handleActionButtonTouch(
    event: MotionEvent,
    bounds: RectF,
    available: Boolean,
    onRelease: (heldMs: Long) -> Unit,
): Boolean {
    val action = event.actionMasked
    val inside = isEnabled && available && bounds.contains(event.x, event.y)
    if (action == MotionEvent.ACTION_DOWN) {
        isPressed = inside
        invalidate()
        return isPressed
    }
    if (!isPressed) return false
    if (action == MotionEvent.ACTION_MOVE) return true

    isPressed = false
    invalidate()
    if (action == MotionEvent.ACTION_UP && inside) onRelease(event.eventTime - event.downTime)
    return true
}
