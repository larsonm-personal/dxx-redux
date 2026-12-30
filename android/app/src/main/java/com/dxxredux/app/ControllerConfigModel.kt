package com.dxxredux.app

// Virtual button indices for each physical button control.
internal val BUTTON_CONTROLS =
    linkedMapOf(
        "A" to 0,
        "B" to 1,
        "X" to 2,
        "Y" to 3,
        "L1" to 4,
        "R1" to 5,
        "Select" to 6,
        "Start" to 7,
        "L3" to 8,
        "R3" to 9,
        "L2" to 26,
        "R2" to 27,
        "LT" to 19,
        "RT" to 21,
        "BRAKE" to 29,
        "GAS" to 31,
    )

// Virtual axis indices for each physical stick/trigger axis.
internal val AXIS_CONTROLS =
    linkedMapOf(
        "LS_X" to 0,
        "LS_Y" to 1,
        "RS_X" to 2,
        "RS_Y" to 3,
        "LT" to 4,
        "RT" to 5,
        "BRAKE" to 11,
        "GAS" to 12,
    )

// Axis-button SDL indices: axis -> (negative button, positive button).
// These match the layout from joy.c axis_button_map registration.
internal val AXIS_BUTTON_SDL =
    mapOf(
        "LS_X" to Pair(10, 11),
        "LS_Y" to Pair(12, 13),
        "RS_X" to Pair(14, 15),
        "RS_Y" to Pair(16, 17),
        "LT" to Pair(18, 19),
        "RT" to Pair(20, 21),
        "BRAKE" to Pair(28, 29),
        "GAS" to Pair(30, 31),
    )

// Mirror both columns of BT_JOY_BUTTON in d1/main/kconfig.c and d2/main/kconfig.c.
// Keep the engine's spelling for introspection and the launcher's labels for saved bindings
internal data class JoystickButtonSlots(
    val primary: Int,
    val secondary: Int,
    val nativeName: String,
)

private fun joystickButtons(d1: Boolean) =
    buildMap<String, JoystickButtonSlots> {
        fun button(
            label: String,
            primary: Int,
            secondary: Int,
            nativeName: String = label,
        ) {
            put(label, JoystickButtonSlots(primary, secondary, nativeName))
        }

        // The first thirteen secondary buttons form a contiguous block in each game
        val second = if (d1) 29 else 31
        button("Fire Primary", 0, second, "Fire primary")
        button("Fire Secondary", 1, second + 1, "Fire secondary")
        button("Accelerate", 2, second + 2)
        button("Reverse", 3, second + 3, if (d1) "Reverse" else "reverse")
        button("Fire Flare", 4, second + 4, "Fire flare")
        button("Slide On", 5, second + 5, "Slide on")
        button("Slide Left", 6, second + 6, "Slide left")
        button("Slide Right", 7, second + 7, "Slide right")
        button("Slide Up", 8, second + 8, "Slide up")
        button("Slide Down", 9, second + 9, "Slide down")
        button("Bank On", 10, second + 10, "Bank on")
        button("Bank Left", 11, second + 11, "Bank left")
        button("Bank Right", 12, second + 12, "Bank right")
        if (d1) {
            button("Rear View", 25, 42, "Rear view")
            button("Drop Bomb", 26, 43, "Drop bomb")
            button("Automap", 27, 28)
            button("Cycle Primary", 44, 46)
            button("Cycle Secondary", 45, 47)
        } else {
            button("Rear View", 25, 44, "REAR VIEW")
            button("Drop Bomb", 26, 45)
            button("Afterburner", 27, 46)
            button("Cycle Primary", 28, 47)
            button("Cycle Secondary", 29, 48)
            button("Headlight", 30, 49)
            button("Automap", 50, 51)
            button("Energy\u2192Shield", 52, 53, "Energy->Shield")
            button("Toggle Bomb", 54, 55)
        }
    }

private val D1_BUTTONS = joystickButtons(d1 = true)
private val D2_BUTTONS = joystickButtons(d1 = false)

internal fun joystickButtons(game: String): Map<String, JoystickButtonSlots> =
    if (game == "d1") D1_BUTTONS else D2_BUTTONS

// Each axis value is followed by its invert flag
internal val AXIS_KC_INDEX =
    linkedMapOf(
        "Pitch U/D" to 13,
        "Turn L/R" to 15,
        "Slide L/R" to 17,
        "Slide U/D" to 19,
        "Bank L/R" to 21,
        "Throttle" to 23,
    )

internal val BUTTON_FUNCTIONS = D2_BUTTONS.keys.toList()
internal val AXIS_FUNCTIONS = AXIS_KC_INDEX.keys.toList()

// D-pad direction -> virtual joystick button index (must match DPAD_BUTTON_BASE in joy.c).
internal val DPAD_CONTROLS =
    linkedMapOf(
        "DUp" to 22,
        "DDown" to 23,
        "DLeft" to 24,
        "DRight" to 25,
    )

internal val DPAD_FUNCTIONS =
    listOf(
        "Pitch Forward",
        "Pitch Backward",
        "Turn Left",
        "Turn Right",
        "Slide Left",
        "Slide Right",
        "Slide Up",
        "Slide Down",
        "Bank Left",
        "Bank Right",
        "Fire Primary",
        "Fire Secondary",
        "Fire Flare",
        "Accelerate",
        "Reverse",
        "Drop Bomb",
        "Rear View",
        "Automap",
        "Afterburner",
        "Cycle Primary",
        "Cycle Secondary",
        "Headlight",
        "Energy\u2192Shield",
        "Toggle Bomb",
    )

internal fun hasControllerMenuBinding(bindings: Map<String, String>): Boolean =
    bindings.values.any { TouchBindings.metaActionIdForLabel(it) == TouchBindings.META_MENU_CYCLE }

// Default axis-to-button activation threshold (percentage, 5-95).
const val DEFAULT_AXIS_THRESHOLD = 30
const val DEFAULT_STICK_DEAD_ZONE = 5

// Axis IDs that support per-axis thresholds.
private val THRESHOLD_AXES = AXIS_CONTROLS.keys.toList()
private val STICK_THRESHOLD_AXES = setOf("LS_X", "LS_Y", "RS_X", "RS_Y")

private fun defaultThresholdForAxis(axis: String): Int =
    if (axis in STICK_THRESHOLD_AXES) {
        DEFAULT_STICK_DEAD_ZONE
    } else {
        DEFAULT_AXIS_THRESHOLD
    }

internal fun thresholdForDialog(
    axis: String,
    buttonMode: Boolean,
    thresholds: Map<String, Int>,
): Int = thresholds[axis] ?: if (buttonMode) DEFAULT_AXIS_THRESHOLD else defaultThresholdForAxis(axis)

// Build a default thresholds map with per-axis defaults.
internal fun defaultThresholds(): Map<String, Int> = THRESHOLD_AXES.associateWith(::defaultThresholdForAxis)

internal fun defaultControllerAxisResponse(function: String?): ControllerAxisResponse =
    when (HALF_AXIS_MAP[function]?.first ?: function) {
        "Pitch U/D", "Turn L/R" -> ControllerAxisResponse.FINE
        else -> ControllerAxisResponse.LINEAR
    }

// Call at selection time, so later curve edits win and reselecting the same action is harmless
internal fun controllerResponseAfterMappingChange(
    previous: String?,
    selected: String?,
    response: ControllerAxisResponse,
): ControllerAxisResponse =
    if (previous != selected && (selected in AXIS_KC_INDEX || selected in HALF_AXIS_MAP)) {
        defaultControllerAxisResponse(selected)
    } else {
        response
    }

internal fun defaultControllerAxisResponses(
    bindings: Map<String, String> = emptyMap(),
): Map<String, ControllerAxisResponse> = THRESHOLD_AXES.associateWith { defaultControllerAxisResponse(bindings[it]) }

internal fun clampedControllerAxisResponses(
    values: Map<String, ControllerAxisResponse>,
    bindings: Map<String, String> = emptyMap(),
): Map<String, ControllerAxisResponse> {
    val result = defaultControllerAxisResponses(bindings).toMutableMap()
    for ((axis, response) in values) {
        if (axis in result) result[axis] = response.clamped()
    }
    return result
}

// Half-axis map: button function -> (axis function, isPositive).
// isPositive means this button corresponds to the positive half of the
// axis under the non-inverted sign convention in kconfig_read_controls().
// Shared constant: sign conventions must match kconfig.c axis handling
// (see pitch_time, heading_time, vertical_thrust_time, sideways_thrust_time,
// bank_time, forward_thrust_time).
internal val HALF_AXIS_MAP =
    mapOf(
        "Pitch Up" to Pair("Pitch U/D", false),
        "Pitch Down" to Pair("Pitch U/D", true),
        "Turn Left" to Pair("Turn L/R", false),
        "Turn Right" to Pair("Turn L/R", true),
        "Slide Up" to Pair("Slide U/D", true),
        "Slide Down" to Pair("Slide U/D", false),
        "Slide Right" to Pair("Slide L/R", true),
        "Slide Left" to Pair("Slide L/R", false),
        "Bank Left" to Pair("Bank L/R", false),
        "Bank Right" to Pair("Bank L/R", true),
        "Accelerate" to Pair("Throttle", false),
        "Reverse" to Pair("Throttle", true),
    )

internal val AXIS_COVERS_BUTTONS =
    HALF_AXIS_MAP.keys.groupBy { HALF_AXIS_MAP.getValue(it).first }

// Ordered list of half-axis options shown in the trigger picker dialog.
// These are direction-specific names for single-direction trigger assignment.
internal val TRIGGER_HALF_AXIS_OPTIONS = HALF_AXIS_MAP.keys.toList()
