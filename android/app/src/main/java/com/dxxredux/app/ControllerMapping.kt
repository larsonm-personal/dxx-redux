package com.dxxredux.app

// These four D-pad actions have no joystick button slot in either game
internal val dpadDirections =
    mapOf(
        "Pitch Forward" to HALF_AXIS_MAP.getValue("Pitch Up"),
        "Pitch Backward" to HALF_AXIS_MAP.getValue("Pitch Down"),
        "Turn Left" to HALF_AXIS_MAP.getValue("Turn Left"),
        "Turn Right" to HALF_AXIS_MAP.getValue("Turn Right"),
    )

internal data class ControllerAxis(
    val index: Int,
    val inverted: Boolean = false,
)

internal data class ControllerDirection(
    val axis: Int,
    val value: Float,
)

internal data class AxisCombiner(
    val axis: Int,
    val positive: Int,
    val negative: Int,
)

private data class ButtonBinding(
    val number: Int,
    val action: String,
    val secondary: Boolean,
)

// Old files can contain both a full stick assignment and buttons for its two directions
internal fun activeControllerBindings(bindings: Map<String, String>): Map<String, String> =
    bindings.filterKeys { control ->
        if (!control.endsWith("_neg") && !control.endsWith("_pos")) return@filterKeys true
        val axis = control.dropLast(4)
        val function = bindings[axis]
        axis !in AXIS_CONTROLS || (function !in AXIS_KC_INDEX && function !in HALF_AXIS_MAP)
    }

// The launcher, gameplay and touch hints must resolve the same sources even if a
// JSON reader returns the bindings in a different order
internal class ControllerMapping(
    bindings: Map<String, String>,
    inverts: Set<String> = emptySet(),
) {
    val axes: Map<String, ControllerAxis>
    val combiners: List<AxisCombiner>
    val directions: Map<Int, ControllerDirection>
    val meta: Map<Int, Int>
    private val buttons: List<ButtonBinding>

    init {
        val assigned = mutableMapOf<String, ControllerAxis>()
        val analogControls = mutableSetOf<String>()
        for ((control, index) in AXIS_CONTROLS) {
            val function = bindings[control] ?: continue
            if (function !in AXIS_KC_INDEX) continue
            assigned.putIfAbsent(function, ControllerAxis(index, control in inverts))
            analogControls += control
        }

        // A full axis takes precedence. Otherwise combine the first source of each sign
        val halves = mutableMapOf<Pair<String, Boolean>, Int>()
        for ((control, index) in AXIS_CONTROLS) {
            val direction = HALF_AXIS_MAP[bindings[control]] ?: continue
            if (direction.first in assigned) continue
            halves.putIfAbsent(direction, index)
            analogControls += control
        }
        val virtual = CONTROLLER_COMBINER_AXES.iterator()
        combiners =
            buildList {
                for (function in AXIS_FUNCTIONS) {
                    val positive = halves[function to true]
                    val negative = halves[function to false]
                    if (positive == null && negative == null) continue
                    val index = virtual.next()
                    assigned[function] = ControllerAxis(index)
                    add(AxisCombiner(index, positive ?: -1, negative ?: -1))
                }
            }

        val digital = mutableListOf<ButtonBinding>()
        val metaActions = mutableMapOf<Int, Int>()
        val keyAxes = mutableMapOf<Int, ControllerDirection>()
        for ((control, action) in activeControllerBindings(bindings).toSortedMap()) {
            if (control in analogControls) continue
            val dpad = DPAD_CONTROLS[control]
            val direction = dpadDirections[action]
            if (dpad != null && direction != null) {
                val (function, positive) = direction
                val source = assigned.getOrPut(function) { ControllerAxis(virtual.next()) }
                keyAxes[dpad] = ControllerDirection(source.index, if (positive xor source.inverted) 1f else -1f)
                continue
            }
            val button = BUTTON_CONTROLS[control] ?: dpad
            val number = button ?: axisButton(control) ?: continue
            val metaId = TouchBindings.metaActionIdForLabel(action)
            if (metaId >= 0) {
                metaActions[number] = metaId
            } else {
                digital += ButtonBinding(number, action, secondary = button == null)
            }
        }
        // Preserve the engine's gyro defaults if the user has not assigned those axes
        assigned.putIfAbsent("Slide U/D", ControllerAxis(7))
        assigned.putIfAbsent("Bank L/R", ControllerAxis(6))
        axes = assigned
        directions = keyAxes
        buttons = digital
        meta = metaActions
    }

    fun mixerButtons(game: String): Map<Int, List<Int>> {
        val slots = joystickButtons(game)
        val result = mutableMapOf<Int, MutableList<Int>>()
        for (button in buttons) {
            val index = slots[button.action]?.primary ?: continue
            result.getOrPut(button.number) { mutableListOf() }.add(index)
        }
        return result
    }

    fun joystickSettings(game: String): Map<Int, Int> {
        val slots = joystickButtons(game)
        val settings = mutableMapOf<Int, Int>()
        for ((function, source) in axes) {
            val index = AXIS_KC_INDEX.getValue(function)
            settings[index] = source.index
            settings[index + 1] = if (source.inverted) 1 else 0
        }
        for (slot in slots.values) settings[slot.primary] = TouchBindings.MIXER_BTN_BASE + slot.primary
        // All digital inputs reach the mixer. Native key configuration has only one secondary slot
        for (button in buttons) {
            if (!button.secondary) continue
            val slot = slots[button.action] ?: continue
            settings.putIfAbsent(slot.secondary, button.number)
        }
        return settings
    }
}

private fun axisButton(control: String): Int? {
    val negative = control.endsWith("_neg")
    val axis = if (negative || control.endsWith("_pos")) control.dropLast(4) else control
    val pair = AXIS_BUTTON_SDL[axis] ?: return null
    return if (negative) pair.first else pair.second
}
