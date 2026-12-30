package com.dxxredux.app

import android.content.Context
import kotlin.math.min

/** Bottom-center button for the host on the player selection screen. */
internal class StartGameButtonView(
    context: Context,
) : MultiplayerActionButtonView(
        context,
        fillColor = 0x88006600.toInt(),
        pressedColor = 0xAA009900.toInt(),
        borderColor = 0xAA00CC00.toInt(),
        textColor = 0xFFCCFFCC.toInt(),
        textScale = 0.45f,
    ) {
    init {
        label = "START GAME"
    }

    override fun buttonBounds(
        width: Int,
        height: Int,
    ): ActionButtonBounds {
        val edge = min(width, height)
        val halfWidth = edge * 0.15f
        val center = width / 2f
        val bottom = height - edge * 0.04f
        return ActionButtonBounds(center - halfWidth, bottom - edge * 0.07f, center + halfWidth, bottom)
    }
}
