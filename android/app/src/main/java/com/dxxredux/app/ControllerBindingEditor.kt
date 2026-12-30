package com.dxxredux.app

// Dialogs edit a copy. A canceled slider or mode change must not reach the active slot
internal data class AxisBinding(
    val control: String,
    val function: String?,
    val threshold: Int,
    val response: ControllerAxisResponse,
    val inverted: Boolean,
    val buttonMode: Boolean,
    val negative: String?,
    val positive: String?,
) {
    val hasBinding: Boolean
        get() = if (buttonMode) negative != null || positive != null else function != null

    fun select(action: String?) =
        copy(function = action, response = controllerResponseAfterMappingChange(function, action, response))

    fun useButtons(enabled: Boolean) =
        if (enabled == buttonMode) {
            this
        } else {
            copy(buttonMode = enabled, threshold = if (enabled) DEFAULT_AXIS_THRESHOLD else DEFAULT_STICK_DEAD_ZONE)
        }
}

internal fun ControllerConfigState.axisBinding(control: String): AxisBinding {
    val negative = bindings["${control}_neg"]
    val positive = bindings["${control}_pos"]
    val buttonMode = control !in BUTTON_CONTROLS && (negative != null || positive != null)
    return AxisBinding(
        control = control,
        function = bindings[control],
        threshold = thresholdForDialog(control, buttonMode, thresholds),
        response = axisResponses[control] ?: defaultControllerAxisResponse(bindings[control]),
        inverted = control in inverts,
        buttonMode = buttonMode,
        negative = negative,
        positive = positive,
    )
}

// Re-selecting an existing assignment must preserve other inputs sharing the same action
internal fun MutableMap<String, String>.assignControllerAction(
    control: String,
    action: String?,
) {
    if (action == null) {
        remove(control)
        return
    }
    if (get(control) == action) return
    val group =
        when (control) {
            in DPAD_CONTROLS -> DPAD_CONTROLS.keys
            in BUTTON_CONTROLS -> BUTTON_CONTROLS.keys
            else -> AXIS_CONTROLS.keys
        }
    val previous = entries.firstOrNull { it.key in group && it.value == action }
    if (previous != null) remove(previous.key)
    put(control, action)
}

internal fun ControllerConfigState.withAxisBindings(vararg edits: AxisBinding): ControllerConfigState {
    val next = bindings.toMutableMap()
    val nextInverts = inverts.toMutableSet()
    val nextThresholds = thresholds.toMutableMap()
    val nextResponses = axisResponses.toMutableMap()
    for (edit in edits) {
        val key = edit.control
        val negative = "${key}_neg"
        val positive = "${key}_pos"
        next.remove(negative)
        next.remove(positive)
        nextInverts.remove(key)
        nextThresholds[key] = edit.threshold
        if (edit.buttonMode) {
            next.remove(key)
            edit.negative?.let { next[negative] = it }
            edit.positive?.let { next[positive] = it }
        } else {
            next.assignControllerAction(key, edit.function)
            if (edit.inverted) nextInverts.add(key)
            nextResponses[key] = edit.response
        }
    }
    return ControllerConfigState(next, nextInverts, nextThresholds, nextResponses)
}

internal class ControllerAssignments(
    bindings: Map<String, String>,
) {
    val dpad = bindings.filterKeys { it in DPAD_CONTROLS }.values.toSet()
    val axes = bindings.filterKeys { it in AXIS_CONTROLS }.values.toSet()
    val buttons =
        bindings
            .filterKeys { it in BUTTON_CONTROLS || it.endsWith("_neg") || it.endsWith("_pos") }
            .values
            .toSet() + dpad + axes.flatMap { AXIS_COVERS_BUTTONS[it].orEmpty() }

    fun unassigned(game: String): List<String> {
        val directions = buttons.mapNotNull { dpadDirections[it] ?: HALF_AXIS_MAP[it] }.toSet()
        val missingButtons =
            BUTTON_FUNCTIONS.filter { it !in buttons && (game != "d1" || it !in TouchBindings.D2_ONLY_BUTTON_LABELS) }
        val missingAxes =
            AXIS_FUNCTIONS.filter { axis ->
                axis !in axes && ((axis to false) !in directions || (axis to true) !in directions)
            }
        return missingButtons + missingAxes
    }
}
