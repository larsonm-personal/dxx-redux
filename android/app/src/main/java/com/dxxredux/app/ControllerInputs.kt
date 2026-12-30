package com.dxxredux.app

import android.view.MotionEvent

// IDs match android_virtual_gamepad.h; 6/7 are gyro and 8-10 are combiners
internal const val CONTROLLER_SAMPLE_AXIS_COUNT = 13
internal val CONTROLLER_COMBINER_AXES = listOf(8, 9, 10, 13, 14, 15)
internal val CONTROLLER_MOTION_AXES =
    linkedMapOf(
        "LS_X" to MotionEvent.AXIS_X,
        "LS_Y" to MotionEvent.AXIS_Y,
        "RS_X" to MotionEvent.AXIS_Z,
        "RS_Y" to MotionEvent.AXIS_RZ,
        "LT" to MotionEvent.AXIS_LTRIGGER,
        "RT" to MotionEvent.AXIS_RTRIGGER,
        "BRAKE" to MotionEvent.AXIS_BRAKE,
        "GAS" to MotionEvent.AXIS_GAS,
    )

// Every Android source remains independently bindable, even when values coincide
internal fun readControllerAxes(
    event: MotionEvent,
    values: FloatArray,
) {
    for ((control, motionAxis) in CONTROLLER_MOTION_AXES) {
        values[AXIS_CONTROLS.getValue(control)] = event.getAxisValue(motionAxis)
    }
}

// Shared with android_axis_mailbox.h: normalized controller channels map to logical axes 0-15
internal const val CONTROLLER_NORMALIZED_AXIS_OFFSET = 16

// Resolve all sources for an action together. A single motion event can release
// one trigger and press another that sends the same action
internal class ControllerAxisButtons(
    thresholds: Map<String, Int>,
    buttonMap: Map<Int, List<Int>>,
    metaMap: Map<Int, Int> = emptyMap(),
) {
    private data class Source(
        val axis: Int,
        val sign: Int,
        val threshold: Float,
    ) {
        fun pressed(values: FloatArray): Boolean = values[axis] * sign > threshold
    }

    private val buttons = mutableMapOf<Int, MutableList<Source>>()
    private val meta = mutableMapOf<Int, MutableList<Source>>()

    init {
        for ((control, pair) in AXIS_BUTTON_SDL) {
            val axis = AXIS_CONTROLS.getValue(control)
            val threshold = thresholds.getValue(control).coerceIn(0, 95) / 100f

            fun bind(
                number: Int,
                sign: Int,
            ) {
                val source = Source(axis, sign, threshold)
                metaMap[number]?.let { meta.getOrPut(it) { mutableListOf() }.add(source) }
                for (action in buttonMap[number].orEmpty()) buttons.getOrPut(action) { mutableListOf() }.add(source)
            }
            bind(pair.first, -1)
            bind(pair.second, 1)
        }
    }

    fun dispatchMeta(
        values: FloatArray,
        dispatch: (Int, Boolean) -> Unit,
    ) {
        for ((action, inputs) in meta) dispatch(action, inputs.any { it.pressed(values) })
    }

    fun mix(
        mixer: InputMixer,
        values: FloatArray,
    ) {
        for ((action, inputs) in buttons) mixer.setButton(action, "ctrl:axis", inputs.any { it.pressed(values) })
    }
}

internal fun ControllerDirection.dispatch(
    mixer: InputMixer,
    source: String,
    pressed: Boolean,
) {
    mixer.setAxis(axis + CONTROLLER_NORMALIZED_AXIS_OFFSET, source, if (pressed) value else 0f)
}

// Native controller channels keep touch and gyro contributions separate
internal fun controllerAxes(
    raw: FloatArray,
    config: ControllerConfigState,
    combiners: List<AxisCombiner>,
): Map<Int, Float> {
    val result = mutableMapOf<Int, Float>()
    for ((control, index) in AXIS_CONTROLS) {
        result[index + CONTROLLER_NORMALIZED_AXIS_OFFSET] =
            applyControllerAxisResponse(
                raw[index],
                config.thresholds.getValue(control),
                config.axisResponses.getValue(control),
            )
    }

    fun sample(index: Int) = result[index + CONTROLLER_NORMALIZED_AXIS_OFFSET] ?: 0f
    for ((axis, positive, negative) in combiners) {
        result[axis + CONTROLLER_NORMALIZED_AXIS_OFFSET] = (sample(positive) - sample(negative)).coerceIn(-1f, 1f)
    }
    return result
}
