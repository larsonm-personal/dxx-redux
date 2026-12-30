package com.dxxredux.app

import android.content.Context

/** Mid-game join request shown while the host decides whether to admit a player. */
internal class AcceptJoinButtonView(
    context: Context,
) : MultiplayerActionButtonView(
        context,
        fillColor = 0x880066AA.toInt(),
        pressedColor = 0xAA0088DD.toInt(),
        borderColor = 0xAA00AAFF.toInt(),
        textColor = 0xFFCCDDFF.toInt(),
        textScale = 0.40f,
    ) {
    var callsign: String = ""
        set(value) {
            if (field == value) return
            field = value
            label = if (value.isEmpty()) "" else "ACCEPT: $value"
        }

    override fun buttonBounds(
        width: Int,
        height: Int,
    ): ActionButtonBounds = TopEdgeActionButtonLayout.acceptJoin(width, height)
}
