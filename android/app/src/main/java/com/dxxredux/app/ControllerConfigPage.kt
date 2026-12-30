package com.dxxredux.app

import android.content.Context
import android.content.res.Configuration
import android.os.SystemClock
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.widget.Toast
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.snapshots.SnapshotStateList
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.platform.LocalWindowInfo
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import kotlin.math.abs
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sqrt
import com.dxxredux.app.NavigationAlertDialog as AlertDialog

// ── Colors ──────────────────────────────────────────────────────────────────
private val cOutline = Color(0xFF9E9E9E)
private val cFill = Color(0xFF2A2A2A)
private val cActive = Color(0xFF4CAF50)
private val cInactive = Color(0xFF555555)
private val cStickBg = Color(0xFF333333)
private val cStickDot = Color(0xFF888888)
private val cStickDotActive = Color(0xFF66BB6A)
private val cLabel = Color(0xFFBBBBBB)
private val cTriggerBg = Color(0xFF333333)
private val cTriggerFill = Color(0xFF66BB6A)
private val cDpadBg = Color(0xFF333333)
private val cDpadActive = Color(0xFF4CAF50)
private val cPhoneBody = Color(0xFF1A1A1A)
private val cPhoneScreen = Color(0xFF0D47A1)
private val cAssignLabel = Color(0xFFFFAB40) // amber for function labels
private val cHighlight = Color(0x44FFFF00) // translucent yellow for selection

// Shared sizing for picker dialog radio rows
private val PICKER_RADIO_SIZE = 24.dp
private val PICKER_RADIO_GAP = 4.dp
private val PICKER_FONT_SIZE = 13.sp

private const val NAV_INPUT_THRESHOLD = 0.5f
private const val FRESH_AXIS_SAMPLE_POLL_MS = 50L
private const val FRESH_AXIS_SAMPLE_POLLS = 4
private const val ACTION_BUTTON_COLUMNS = 2
private const val ACTION_BUTTON_ROWS = 6
private val actionButtonHighlightShape = RoundedCornerShape(6.dp)

private fun moveActionButtonSelection(
    currentIndex: Int,
    navX: Int,
    navY: Int,
): Int {
    val boundedIndex = currentIndex.coerceIn(0, ACTION_BUTTON_COLUMNS * ACTION_BUTTON_ROWS - 1)
    var column = boundedIndex % ACTION_BUTTON_COLUMNS
    var row = boundedIndex / ACTION_BUTTON_COLUMNS
    if (navX < 0) column = 0
    if (navX > 0) column = ACTION_BUTTON_COLUMNS - 1
    if (navY < 0) row = (row - 1).coerceAtLeast(0)
    if (navY > 0) row = (row + 1).coerceAtMost(ACTION_BUTTON_ROWS - 1)
    return row * ACTION_BUTTON_COLUMNS + column
}

@Composable
private fun Modifier.actionButtonHighlight(selected: Boolean): Modifier {
    if (!selected) return this
    // The mapping grid handles D-pad navigation itself, so Compose focus does not scroll it
    val requester = remember { BringIntoViewRequester() }
    LaunchedEffect(requester) { requester.bringIntoView() }
    return bringIntoViewRequester(requester).border(3.dp, tvFocusBorderColor, actionButtonHighlightShape)
}

private fun refreshAxisIndicesForControl(controlId: String?): Pair<Set<Int>, Set<Int>> =
    when (controlId) {
        "LS" -> setOf(0, 1) to emptySet()
        "RS" -> setOf(2, 3) to emptySet()
        "LT" -> setOf(4) to emptySet()
        "RT" -> setOf(5) to emptySet()
        "BRAKE" -> setOf(11) to emptySet()
        "GAS" -> setOf(12) to emptySet()
        "DLeft", "DRight" -> emptySet<Int>() to setOf(0)
        "DUp", "DDown" -> emptySet<Int>() to setOf(1)
        else -> emptySet<Int>() to emptySet()
    }

private fun abbreviate(label: String): String =
    when (label) {
        "Fire Primary" -> "Fire1"
        "Fire Secondary" -> "Fire2"
        "Accelerate" -> "Accel"
        "Reverse" -> "Rev"
        "Fire Flare" -> "Flare"
        "Slide On" -> "SldOn"
        "Slide Left" -> "Sld←"
        "Slide Right" -> "Sld→"
        "Slide Up" -> "Sld↑"
        "Slide Down" -> "Sld↓"
        "Bank On" -> "BnkOn"
        "Bank Left" -> "Bnk←"
        "Bank Right" -> "Bnk→"
        "Rear View" -> "Rear"
        "Drop Bomb" -> "Bomb"
        "Afterburner" -> "ABurn"
        "Cycle Primary" -> "Cyc1"
        "Cycle Secondary" -> "Cyc2"
        "Headlight" -> "Light"
        "Automap" -> "Map"
        "Energy\u2192Shield" -> "E\u2192S"
        "Toggle Bomb" -> "TgBmb"
        "Pitch U/D" -> "Pitch"
        "Turn L/R" -> "Turn"
        "Slide L/R" -> "SldLR"
        "Slide U/D" -> "SldUD"
        "Bank L/R" -> "Bank"
        "Throttle" -> "Thrtl"
        "Pitch Forward" -> "Pit\u2191"
        "Pitch Backward" -> "Pit\u2193"
        "Pitch Up" -> "Pit\u2191"
        "Pitch Down" -> "Pit\u2193"
        "Turn Left" -> "Trn\u2190"
        "Turn Right" -> "Trn\u2192"
        else -> label.take(5)
    }

// Returns (negative-direction label, positive-direction label) for an axis function
private fun axisNegLabel(funcLabel: String): String =
    when (funcLabel) {
        "Pitch U/D" -> "Pit\u2191"
        "Turn L/R" -> "Trn\u2190"
        "Slide L/R" -> "Sld\u2190"
        "Slide U/D" -> "Sld\u2191"
        "Bank L/R" -> "Bnk\u2190"
        "Throttle" -> "Thr+"
        else -> funcLabel.take(4)
    }

private fun axisPosLabel(funcLabel: String): String =
    when (funcLabel) {
        "Pitch U/D" -> "Pit\u2193"
        "Turn L/R" -> "Trn\u2192"
        "Slide L/R" -> "Sld\u2192"
        "Slide U/D" -> "Sld\u2193"
        "Bank L/R" -> "Bnk\u2192"
        "Throttle" -> "Thr\u2212"
        else -> funcLabel.take(4)
    }

// ── Main Composable ─────────────────────────────────────────────────────────

@Composable
internal fun ControllerConfigPage(
    axes: FloatArray,
    dpadAxes: FloatArray,
    axisGeneration: Int,
    pressedButtons: SnapshotStateList<String>,
    rawControllerInputs: ControllerInputDiagnosticsSnapshot = ControllerInputDiagnosticsSnapshot(),
    onRawDialogKeyEvent: (KeyEvent) -> Unit = {},
    onActionSelectionChanged: (Int) -> Unit = {},
    onHoldSelectionChanged: (ControllerLongPressDetector.Trigger?) -> Unit = {},
    onMappingStateChanged: (String?, Map<String, String>) -> Unit = { _, _ -> },
    gameVariant: String = "d2",
    controllerNavigationActive: Boolean = false,
    onDialogGenericMotionEvent: ((View, MotionEvent) -> Boolean)? = null,
    onDialogViewChanged: (View?) -> Unit = {},
    onPickerOpenChanged: (Boolean) -> Unit = {},
    sectionTarget: String? = null,
    onBack: () -> Unit,
) {
    @Suppress("UNUSED_EXPRESSION")
    axisGeneration

    val draft = rememberSettingsEditorDraft("controller.editor")
    val context = LocalContext.current
    val coroutineScope = rememberCoroutineScope()
    val hasTouchscreen =
        remember(context) {
            context.packageManager.hasSystemFeature(android.content.pm.PackageManager.FEATURE_TOUCHSCREEN)
        }
    val actionButtonHighlightVisible =
        shouldShowControllerFocusHighlight(
            hasTouchscreen = hasTouchscreen,
            controllerNavigationActive = controllerNavigationActive,
        )
    var controllerSlots by draft.state(
        "controllerSlots",
    ) { mutableStateOf(ControllerConfigSlotRepository.load(context)) }
    val activeSlotName = controllerSlots.activeSlot.name

    // Bindings state: control ID → function label
    val bindings = draft.state("bindings") { mutableStateMapOf<String, String>() }
    val inverts = draft.state("inverts") { mutableStateListOf<String>() } // inverted axis control IDs
    val thresholds = draft.state("thresholds") { mutableStateMapOf<String, Int>() }
    val axisResponses = draft.state("axisResponses") { mutableStateMapOf<String, ControllerAxisResponse>() }
    var initialized by draft.state("initialized") { mutableStateOf(false) }

    fun loadControllerConfigState(config: ControllerConfigState) {
        bindings.clear()
        bindings.putAll(config.bindings)
        inverts.clear()
        inverts.addAll(config.inverts)
        thresholds.clear()
        thresholds.putAll(config.thresholds)
        axisResponses.clear()
        axisResponses.putAll(config.axisResponses)
    }

    fun currentControllerConfigState(): ControllerConfigState =
        ControllerConfigState(
            bindings = bindings.toMap(),
            inverts = inverts.toSet(),
            thresholds = thresholds.toMap(),
            axisResponses = axisResponses.toMap(),
        )

    if (!initialized) {
        loadControllerConfigState(controllerSlots.activeSlot.value)
        initialized = true
    }

    // SAF file picker for importing controller configs
    val importPickerLauncher =
        rememberLauncherForActivityResult(
            contract =
                androidx.activity.result.contract.ActivityResultContracts
                    .OpenDocument(),
        ) { uri ->
            if (uri == null) return@rememberLauncherForActivityResult
            coroutineScope.launch {
                val msg = ConfigImportExport.importFromUri(context, uri)
                Toast.makeText(context, msg, Toast.LENGTH_LONG).show()
                controllerSlots = ControllerConfigSlotRepository.load(context)
                loadControllerConfigState(controllerSlots.activeSlot.value)
            }
        }

    // Touch/dialog state
    val controlBounds = remember { mutableMapOf<String, Rect>() }
    var selectedControl by draft.state("selectedControl") { mutableStateOf<String?>(null) }
    var showSlotDialog by draft.state("showSlotDialog") { mutableStateOf(false) }
    var showControllerPresetPicker by draft.state("showControllerPresetPicker") { mutableStateOf(false) }
    var showRawInputs by draft.state("showRawInputs") { mutableStateOf(false) }
    var showExitPrompt by remember { mutableStateOf(false) }
    var selectedActionButtonIndex by draft.state("selectedActionButtonIndex") { mutableIntStateOf(0) }
    val highlightedAction = if (actionButtonHighlightVisible) selectedActionButtonIndex else -1
    SideEffect { onActionSelectionChanged(selectedActionButtonIndex) }
    LaunchedEffect(sectionTarget) {
        selectedActionButtonIndex =
            when (sectionTarget) {
                SettingsSections.CONTROLLER_SLOTS -> 0
                SettingsSections.CONTROLLER_PRESETS -> 1
                SettingsSections.CONTROLLER_EXPORT -> 2
                SettingsSections.CONTROLLER_IMPORT -> 3
                SettingsSections.CONTROLLER_RAW -> 6
                else -> selectedActionButtonIndex
            }
    }
    var suppressActionButtonARelease by remember { mutableStateOf(false) }
    var staleAxisIndices by remember { mutableStateOf(emptySet<Int>()) }
    var staleDpadIndices by remember { mutableStateOf(emptySet<Int>()) }
    var refreshAxisJob by remember { mutableStateOf<Job?>(null) }
    val longPressDetector = remember { ControllerLongPressDetector() }
    val axisGenerationState by rememberUpdatedState(axisGeneration)
    SideEffect { onMappingStateChanged(selectedControl, bindings.toMap()) }

    DisposableEffect(Unit) {
        onHoldSelectionChanged(null)
        onDispose {
            onHoldSelectionChanged(null)
            onMappingStateChanged(null, emptyMap())
        }
    }

    fun logPickerState(message: String) {
        LauncherDebugLog.log("[ctrl-picker] $message")
    }

    fun requestFreshAxisSample(controlId: String?) {
        val (axisIndices, dpadIndices) = refreshAxisIndicesForControl(controlId)
        if (axisIndices.isEmpty() && dpadIndices.isEmpty()) return
        refreshAxisJob?.cancel()
        staleAxisIndices = emptySet()
        staleDpadIndices = emptySet()
        val refreshGeneration = axisGenerationState
        refreshAxisJob =
            coroutineScope.launch {
                repeat(FRESH_AXIS_SAMPLE_POLLS) {
                    delay(FRESH_AXIS_SAMPLE_POLL_MS)
                    if (axisGenerationState != refreshGeneration) return@launch
                }
                if (axisGenerationState == refreshGeneration) {
                    staleAxisIndices = axisIndices
                    staleDpadIndices = dpadIndices
                }
            }
    }

    val buttonHatX =
        when {
            "D-Left" in pressedButtons -> -1f
            "D-Right" in pressedButtons -> 1f
            else -> 0f
        }
    val buttonHatY =
        when {
            "D-Up" in pressedButtons -> -1f
            "D-Down" in pressedButtons -> 1f
            else -> 0f
        }
    val hatX =
        when {
            0 in staleDpadIndices -> 0f
            abs(dpadAxes[0]) >= NAV_INPUT_THRESHOLD -> dpadAxes[0]
            else -> buttonHatX
        }
    val hatY =
        when {
            1 in staleDpadIndices -> 0f
            abs(dpadAxes[1]) >= NAV_INPUT_THRESHOLD -> dpadAxes[1]
            else -> buttonHatY
        }
    val lx = if (0 in staleAxisIndices) 0f else axes[0]
    val ly = if (1 in staleAxisIndices) 0f else axes[1]
    val rx = if (2 in staleAxisIndices) 0f else axes[2]
    val ry = if (3 in staleAxisIndices) 0f else axes[3]
    val lt = if (4 in staleAxisIndices) 0f else axes[4]
    val rt = if (5 in staleAxisIndices) 0f else axes[5]
    val effectiveAxes = axes.copyOf(CONTROLLER_SAMPLE_AXIS_COUNT)
    for (index in staleAxisIndices) effectiveAxes[index] = 0f
    val effectiveDpadAxes = floatArrayOf(hatX, hatY)

    LaunchedEffect(axisGeneration) {
        if (selectedControl != null) {
            logPickerState(
                "live axisGen=$axisGeneration sel=${selectedControl ?: "<none>"} " +
                    "axes=[${"%.3f".format(
                        lx,
                    )},${"%.3f".format(
                        ly,
                    )},${"%.3f".format(rx)},${"%.3f".format(ry)},${"%.3f".format(lt)},${"%.3f".format(rt)}] " +
                    "staleAxes=${staleAxisIndices.sorted()} staleDpad=${staleDpadIndices.sorted()}",
            )
        }
        if (staleAxisIndices.isNotEmpty() || staleDpadIndices.isNotEmpty()) {
            refreshAxisJob?.cancel()
            staleAxisIndices = emptySet()
            staleDpadIndices = emptySet()
        }
    }

    fun openControlPicker(controlId: String) {
        logPickerState(
            "open control=$controlId axisGen=$axisGeneration sel=${selectedControl ?: "<none>"} " +
                "axes=[${"%.3f".format(
                    lx,
                )},${"%.3f".format(
                    ly,
                )},${"%.3f".format(rx)},${"%.3f".format(ry)},${"%.3f".format(lt)},${"%.3f".format(rt)}]",
        )
        selectedControl = controlId
        requestFreshAxisSample(controlId)
    }

    fun heldAxisControlId(axisIndex: Int): String? =
        when (axisIndex) {
            0,
            1,
            -> "LS"

            2,
            3,
            -> "RS"

            4 -> "LT"

            5 -> "RT"

            11 -> "BRAKE"

            12 -> "GAS"

            else -> null
        }

    fun heldButtonControlId(buttonName: String): String? =
        when (buttonName) {
            "D-Up" -> "DUp"
            "D-Down" -> "DDown"
            "D-Left" -> "DLeft"
            "D-Right" -> "DRight"
            in BUTTON_CONTROLS -> buttonName
            else -> null
        }

    val showRawInputsState by rememberUpdatedState(showRawInputs)
    val axesState by rememberUpdatedState(effectiveAxes)
    val dpadAxesState by rememberUpdatedState(effectiveDpadAxes)
    val pressedButtonsState by rememberUpdatedState(pressedButtons)
    val windowFocused by rememberUpdatedState(LocalWindowInfo.current.isWindowFocused)

    val pickerOpen =
        selectedControl != null || showRawInputs ||
            showSlotDialog || showControllerPresetPicker || showExitPrompt
    val pickerOpenState by rememberUpdatedState(pickerOpen)

    DisposableEffect(pickerOpen) {
        onPickerOpenChanged(pickerOpen)
        onDispose { onPickerOpenChanged(false) }
    }

    fun cancelSelection() {
        onBack()
    }

    fun saveSelection() {
        try {
            controllerSlots =
                ControllerConfigSlotRepository.saveActive(
                    context,
                    currentControllerConfigState(),
                    gameVariant,
                )
            Toast.makeText(context, "Saved", Toast.LENGTH_SHORT).show()
            onBack()
        } catch (_: Exception) {
            Toast.makeText(context, "Could not save controller mapping. Please retry", Toast.LENGTH_LONG).show()
        }
    }

    val requestBack =
        rememberSettingsEditorExit(
            dirty = currentControllerConfigState() != controllerSlots.activeSlot.value,
            onSaveAndLeave = { saveSelection() },
            onLeave = onBack,
            mixedImmediateSaves = true,
            onPromptOpenChanged = { showExitPrompt = it },
        )
    val requestBackState by rememberUpdatedState(requestBack)

    fun exportSelection() {
        controllerSlots =
            ControllerConfigSlotRepository.saveActive(
                context,
                currentControllerConfigState(),
                gameVariant,
            )
        if (!ConfigImportExport.exportControllerConfig(context)) {
            Toast.makeText(context, "Export failed", Toast.LENGTH_SHORT).show()
        }
    }

    fun importSelection() {
        importPickerLauncher.launch(arrayOf("application/json", "*/*"))
    }

    val runSelectedActionState by rememberUpdatedState(
        newValue = {
            when (selectedActionButtonIndex) {
                0 -> showSlotDialog = true
                1 -> showControllerPresetPicker = true
                2 -> exportSelection()
                3 -> importSelection()
                4 -> cancelSelection()
                5 -> saveSelection()
                6, 7 -> showRawInputs = true
                8 -> openControlPicker("BRAKE")
                9 -> openControlPicker("GAS")
                10 -> openControlPicker("L2")
                11 -> openControlPicker("R2")
            }
        },
    )

    LaunchedEffect(Unit) {
        val horizontalRepeat = NavigationDirectionRepeat()
        val verticalRepeat = NavigationDirectionRepeat()
        var wasADown = false
        var wasBDown = false
        while (true) {
            val pickerOpen = pickerOpenState
            val currentButtons = pressedButtonsState.toList()
            val bDown = "B" in currentButtons
            if (wasBDown && !bDown) {
                if (showRawInputsState) {
                    showRawInputs = false
                } else if (windowFocused && !pickerOpen) {
                    requestBackState()
                }
            }
            wasBDown = bDown
            val trigger =
                longPressDetector.update(
                    nowMs = SystemClock.elapsedRealtime(),
                    axes = axesState,
                    dpadAxes = dpadAxesState,
                    pressedButtons = currentButtons,
                    gated = pickerOpen || !windowFocused,
                )
            val openedControl =
                when (trigger) {
                    is ControllerLongPressDetector.Trigger.Axis -> heldAxisControlId(trigger.axisIndex)
                    is ControllerLongPressDetector.Trigger.Button -> heldButtonControlId(trigger.buttonName)
                    null -> null
                }
            if (openedControl != null) {
                onHoldSelectionChanged(trigger)
                logPickerState("trigger opened=$openedControl trigger=$trigger pickerOpen=$pickerOpen")
                if (trigger is ControllerLongPressDetector.Trigger.Button && trigger.buttonName == "A") {
                    suppressActionButtonARelease = true
                }
                openControlPicker(openedControl)
            }

            val nowMs = SystemClock.elapsedRealtime()
            if (windowFocused && !pickerOpen && openedControl == null) {
                val dpadPressedX =
                    when {
                        "D-Left" in currentButtons -> -1
                        "D-Right" in currentButtons -> 1
                        else -> 0
                    }
                val dpadPressedY =
                    when {
                        "D-Up" in currentButtons -> -1
                        "D-Down" in currentButtons -> 1
                        else -> 0
                    }
                val hatDirX =
                    when {
                        dpadAxesState[0] <= -NAV_INPUT_THRESHOLD -> -1
                        dpadAxesState[0] >= NAV_INPUT_THRESHOLD -> 1
                        else -> 0
                    }
                val hatDirY =
                    when {
                        dpadAxesState[1] <= -NAV_INPUT_THRESHOLD -> -1
                        dpadAxesState[1] >= NAV_INPUT_THRESHOLD -> 1
                        else -> 0
                    }
                val stickDirX =
                    when {
                        axesState[0] <= -NAV_INPUT_THRESHOLD -> -1
                        axesState[0] >= NAV_INPUT_THRESHOLD -> 1
                        else -> 0
                    }
                val stickDirY =
                    when {
                        axesState[1] <= -NAV_INPUT_THRESHOLD -> -1
                        axesState[1] >= NAV_INPUT_THRESHOLD -> 1
                        else -> 0
                    }
                val navX =
                    when {
                        dpadPressedX != 0 -> dpadPressedX
                        hatDirX != 0 -> hatDirX
                        else -> stickDirX
                    }
                val navY =
                    when {
                        dpadPressedY != 0 -> dpadPressedY
                        hatDirY != 0 -> hatDirY
                        else -> stickDirY
                    }
                if (horizontalRepeat.update(navX, nowMs)) {
                    selectedActionButtonIndex = moveActionButtonSelection(selectedActionButtonIndex, navX, 0)
                }
                if (verticalRepeat.update(navY, nowMs)) {
                    selectedActionButtonIndex = moveActionButtonSelection(selectedActionButtonIndex, 0, navY)
                }
            } else {
                horizontalRepeat.update(0, nowMs)
                verticalRepeat.update(0, nowMs)
            }

            val aDown = "A" in currentButtons
            if (!aDown && wasADown) {
                if (!pickerOpen && !suppressActionButtonARelease) {
                    runSelectedActionState()
                }
                suppressActionButtonARelease = false
            }
            wasADown = aDown
            delay(50)
        }
    }

    val isLandscape = LocalConfiguration.current.orientation == Configuration.ORIENTATION_LANDSCAPE

    // ── Unassigned functions (computed once, used in both layouts) ──
    val assigned = remember(bindings.toMap()) { ControllerAssignments(bindings) }
    val allUnassigned = remember(assigned, gameVariant) { assigned.unassigned(gameVariant) }

    val controllerCanvas: @Composable (Modifier) -> Unit = { sizeModifier ->
        val textMeasurer = rememberTextMeasurer()
        Canvas(
            modifier =
                Modifier
                    .fillMaxWidth()
                    .then(sizeModifier)
                    .background(Color(0xFF121212))
                    .pointerInput(Unit) {
                        detectTapGestures { offset ->
                            for ((id, rect) in controlBounds) {
                                if (rect.contains(offset)) {
                                    // Direction labels map back to their parent stick
                                    val resolvedId =
                                        when {
                                            id.startsWith("LS_L") -> "LS"
                                            id.startsWith("RS_L") -> "RS"
                                            else -> id
                                        }
                                    openControlPicker(resolvedId)
                                    break
                                }
                            }
                        }
                    },
        ) {
            val w = size.width
            val h = size.height
            val scale = min(w, h)

            val phoneW = w * 0.30f
            val phoneH = h * 0.70f
            val phoneX = (w - phoneW) / 2f
            val phoneY = (h - phoneH) / 2f

            val gripW = w * 0.24f
            val gripH = h * 0.82f
            val gripY = (h - gripH) / 2f
            val leftGripX = phoneX - gripW + 8f
            val rightGripX = phoneX + phoneW - 8f

            // ── Grips ──
            drawRoundRect(
                color = cFill,
                topLeft = Offset(leftGripX, gripY),
                size = Size(gripW, gripH),
                cornerRadius = CornerRadius(scale * 0.04f),
            )
            drawRoundRect(
                color = cOutline,
                topLeft = Offset(leftGripX, gripY),
                size = Size(gripW, gripH),
                cornerRadius = CornerRadius(scale * 0.04f),
                style = Stroke(2f),
            )
            drawRoundRect(
                color = cFill,
                topLeft = Offset(rightGripX, gripY),
                size = Size(gripW, gripH),
                cornerRadius = CornerRadius(scale * 0.04f),
            )
            drawRoundRect(
                color = cOutline,
                topLeft = Offset(rightGripX, gripY),
                size = Size(gripW, gripH),
                cornerRadius = CornerRadius(scale * 0.04f),
                style = Stroke(2f),
            )

            // ── Phone body ──
            drawRoundRect(
                color = cPhoneBody,
                topLeft = Offset(phoneX, phoneY),
                size = Size(phoneW, phoneH),
                cornerRadius = CornerRadius(scale * 0.02f),
            )
            val screenMargin = scale * 0.015f
            drawRoundRect(
                color = cPhoneScreen,
                topLeft = Offset(phoneX + screenMargin, phoneY + screenMargin),
                size = Size(phoneW - screenMargin * 2, phoneH - screenMargin * 2),
                cornerRadius = CornerRadius(scale * 0.01f),
            )

            // ── Left grip controls ──
            val lgCx = leftGripX + gripW / 2f
            val stickR = scale * 0.055f
            val touchPad = scale * 0.03f // extra padding for touch targets
            val btnR = scale * 0.026f

            // Left stick
            val lsCx = lgCx
            val lsCy = gripY + gripH * 0.30f
            drawStick(lsCx, lsCy, stickR, lx, ly, "LS")
            controlBounds["LS"] =
                Rect(
                    lsCx - stickR,
                    lsCy - stickR,
                    lsCx + stickR,
                    lsCy + stickR,
                )
            // Show directional labels around left stick
            val lsxFunc = bindings["LS_X"]
            val lsyFunc = bindings["LS_Y"]
            val sLabelOff = stickR + scale * 0.035f
            val lsxInv = "LS_X" in inverts
            val lsyInv = "LS_Y" in inverts
            // Y axis: axis mode or button mode
            val lsyNeg = bindings["LS_Y_neg"]
            val lsyPos = bindings["LS_Y_pos"]
            if (lsyNeg != null || lsyPos != null) {
                // Button mode Y
                if (lsyNeg != null) {
                    val topC = if (ly < -0.3f) cActive else cAssignLabel
                    drawFuncLabel(textMeasurer, abbreviate(lsyNeg), lsCx, lsCy - sLabelOff, scale, topC)
                }
                if (lsyPos != null) {
                    val botC = if (ly > 0.3f) cActive else cAssignLabel
                    drawFuncLabel(textMeasurer, abbreviate(lsyPos), lsCx, lsCy + sLabelOff, scale, botC)
                }
            } else if (lsyFunc != null) {
                val topLabel = if (lsyInv) axisPosLabel(lsyFunc) else axisNegLabel(lsyFunc)
                val botLabel = if (lsyInv) axisNegLabel(lsyFunc) else axisPosLabel(lsyFunc)
                val topC = if (ly < -0.3f) cActive else cAssignLabel
                drawFuncLabel(textMeasurer, topLabel, lsCx, lsCy - sLabelOff, scale, topC)
                val botC = if (ly > 0.3f) cActive else cAssignLabel
                drawFuncLabel(textMeasurer, botLabel, lsCx, lsCy + sLabelOff, scale, botC)
            }
            // X axis: axis mode or button mode
            val lsxNeg = bindings["LS_X_neg"]
            val lsxPos = bindings["LS_X_pos"]
            if (lsxNeg != null || lsxPos != null) {
                if (lsxNeg != null) {
                    val leftC = if (lx < -0.3f) cActive else cAssignLabel
                    drawFuncLabel(textMeasurer, abbreviate(lsxNeg), lsCx - sLabelOff * 1.5f, lsCy, scale, leftC)
                }
                if (lsxPos != null) {
                    val rightC = if (lx > 0.3f) cActive else cAssignLabel
                    drawFuncLabel(textMeasurer, abbreviate(lsxPos), lsCx + sLabelOff * 1.5f, lsCy, scale, rightC)
                }
            } else if (lsxFunc != null) {
                val leftLabel = if (lsxInv) axisPosLabel(lsxFunc) else axisNegLabel(lsxFunc)
                val rightLabel = if (lsxInv) axisNegLabel(lsxFunc) else axisPosLabel(lsxFunc)
                val leftC = if (lx < -0.3f) cActive else cAssignLabel
                drawFuncLabel(textMeasurer, leftLabel, lsCx - sLabelOff * 1.5f, lsCy, scale, leftC)
                val rightC = if (lx > 0.3f) cActive else cAssignLabel
                drawFuncLabel(textMeasurer, rightLabel, lsCx + sLabelOff * 1.5f, lsCy, scale, rightC)
            }
            // Highlight if selected
            if (selectedControl == "LS") {
                drawCircle(cHighlight, stickR, Offset(lsCx, lsCy))
            }

            // D-pad (interactive)
            val dpadCx = lgCx
            val dpadCy = gripY + gripH * 0.72f
            val dpadSize = scale * 0.07f
            drawDpad(dpadCx, dpadCy, dpadSize, hatX, hatY)
            // D-pad touch bounds for each arm
            val dArmW = dpadSize * 0.35f
            controlBounds["DUp"] =
                Rect(
                    dpadCx - dArmW / 2 - touchPad,
                    dpadCy - dpadSize - touchPad,
                    dpadCx + dArmW / 2 + touchPad,
                    dpadCy - touchPad,
                )
            controlBounds["DDown"] =
                Rect(
                    dpadCx - dArmW / 2 - touchPad,
                    dpadCy + touchPad,
                    dpadCx + dArmW / 2 + touchPad,
                    dpadCy + dpadSize + touchPad,
                )
            controlBounds["DLeft"] =
                Rect(
                    dpadCx - dpadSize - touchPad,
                    dpadCy - dArmW / 2 - touchPad,
                    dpadCx - touchPad,
                    dpadCy + dArmW / 2 + touchPad,
                )
            controlBounds["DRight"] =
                Rect(
                    dpadCx + touchPad,
                    dpadCy - dArmW / 2 - touchPad,
                    dpadCx + dpadSize + touchPad,
                    dpadCy + dArmW / 2 + touchPad,
                )
            // D-pad direction labels
            val dLabelOff = dpadSize + scale * 0.025f
            bindings["DUp"]?.let {
                val c = if (hatY < -0.5f) cActive else cAssignLabel
                drawFuncLabel(textMeasurer, abbreviate(it), dpadCx, dpadCy - dLabelOff, scale, c)
            }
            bindings["DDown"]?.let {
                val c = if (hatY > 0.5f) cActive else cAssignLabel
                drawFuncLabel(textMeasurer, abbreviate(it), dpadCx, dpadCy + dLabelOff, scale, c)
            }
            bindings["DLeft"]?.let {
                val c = if (hatX < -0.5f) cActive else cAssignLabel
                drawFuncLabel(textMeasurer, abbreviate(it), dpadCx - dLabelOff * 1.5f, dpadCy, scale, c)
            }
            bindings["DRight"]?.let {
                val c = if (hatX > 0.5f) cActive else cAssignLabel
                drawFuncLabel(textMeasurer, abbreviate(it), dpadCx + dLabelOff * 1.5f, dpadCy, scale, c)
            }
            controlBounds[selectedControl ?: ""]?.let { selectedRect ->
                if (selectedControl in DPAD_CONTROLS) {
                    drawRect(
                        cHighlight,
                        Offset(selectedRect.left, selectedRect.top),
                        Size(selectedRect.width, selectedRect.height),
                    )
                }
            }

            // L1 bumper
            val bumperH = scale * 0.025f
            val bumperW = gripW * 0.6f
            val l1X = lgCx - bumperW / 2f
            val l1Y = gripY + scale * 0.02f
            val l1Pressed = "L1" in pressedButtons
            drawRoundRect(
                color = if (l1Pressed) cActive else cInactive,
                topLeft = Offset(l1X, l1Y),
                size = Size(bumperW, bumperH),
                cornerRadius = CornerRadius(bumperH / 2f),
            )
            controlBounds["L1"] =
                Rect(
                    l1X - touchPad,
                    l1Y - touchPad,
                    l1X + bumperW + touchPad,
                    l1Y + bumperH + touchPad,
                )
            drawLabel(textMeasurer, "L1", l1X + bumperW / 2f, l1Y + bumperH + scale * 0.012f, scale)
            bindings["L1"]?.let {
                val c = if (l1Pressed) cActive else cAssignLabel
                drawFuncLabel(
                    textMeasurer,
                    abbreviate(it),
                    l1X - scale * 0.01f,
                    l1Y + bumperH / 2f,
                    scale,
                    c,
                    align = TextAlign.Right,
                )
            }

            // LT trigger
            val triggerW = gripW * 0.5f
            val triggerH = scale * 0.03f
            val l2X = lgCx - triggerW / 2f
            val l2Y = gripY - triggerH - scale * 0.015f
            drawTrigger(l2X, l2Y, triggerW, triggerH, lt)
            controlBounds["LT"] =
                Rect(
                    l2X - touchPad,
                    l2Y - touchPad,
                    l2X + triggerW + touchPad,
                    l2Y + triggerH + touchPad,
                )
            drawLabel(textMeasurer, "LT", l2X + triggerW / 2f, l2Y - scale * 0.02f, scale)
            bindings["LT"]?.let {
                val c = if (lt > 0.1f) cActive else cAssignLabel
                drawFuncLabel(
                    textMeasurer,
                    abbreviate(it),
                    l2X - scale * 0.01f,
                    l2Y + triggerH / 2f,
                    scale,
                    c,
                    align = TextAlign.Right,
                )
            }

            // L3 (stick press) – small circle, down-left from left stick
            val l3Offset = stickR + btnR * 3 // 2.5× button-radius gap from stick edge
            val invSqrt2 = 0.7071f // 1/sqrt(2) for 45° diagonal
            val l3Cx = lsCx - l3Offset * invSqrt2
            val l3Cy = lsCy + l3Offset * invSqrt2
            val l3Pressed = "L3" in pressedButtons
            run {
                val dx = l3Cx - lsCx
                val dy = l3Cy - lsCy
                val dist = sqrt(dx * dx + dy * dy)
                val nx = dx / dist
                val ny = dy / dist
                drawLine(
                    cOutline,
                    Offset(lsCx + stickR * nx, lsCy + stickR * ny),
                    Offset(l3Cx - btnR * nx, l3Cy - btnR * ny),
                    strokeWidth = 1.5f,
                )
            }
            drawFaceButton(textMeasurer, l3Cx, l3Cy, btnR, "Dn", l3Pressed, scale)
            controlBounds["L3"] =
                Rect(
                    l3Cx - btnR - touchPad,
                    l3Cy - btnR - touchPad,
                    l3Cx + btnR + touchPad,
                    l3Cy + btnR + touchPad,
                )
            bindings["L3"]?.let {
                val c = if (l3Pressed) cActive else cAssignLabel
                drawFuncLabel(
                    textMeasurer,
                    abbreviate(it),
                    l3Cx,
                    l3Cy + btnR + scale * 0.02f,
                    scale,
                    c,
                )
            }
            if (selectedControl == "L3") {
                drawCircle(cHighlight, btnR + touchPad, Offset(l3Cx, l3Cy))
            }

            // ── Right grip controls ──
            val rgCx = rightGripX + gripW / 2f

            // Right stick (vertically aligned with D-pad center)
            val rsCx = rgCx
            val rsCy = dpadCy
            drawStick(rsCx, rsCy, stickR, rx, ry, "RS")
            controlBounds["RS"] =
                Rect(
                    rsCx - stickR,
                    rsCy - stickR,
                    rsCx + stickR,
                    rsCy + stickR,
                )
            val rsxFunc = bindings["RS_X"]
            val rsyFunc = bindings["RS_Y"]
            val rsxInv = "RS_X" in inverts
            val rsyInv = "RS_Y" in inverts
            // Y axis: axis mode or button mode
            val rsyNeg = bindings["RS_Y_neg"]
            val rsyPos = bindings["RS_Y_pos"]
            if (rsyNeg != null || rsyPos != null) {
                if (rsyNeg != null) {
                    val topC = if (ry < -0.3f) cActive else cAssignLabel
                    drawFuncLabel(textMeasurer, abbreviate(rsyNeg), rsCx, rsCy - sLabelOff, scale, topC)
                }
                if (rsyPos != null) {
                    val botC = if (ry > 0.3f) cActive else cAssignLabel
                    drawFuncLabel(textMeasurer, abbreviate(rsyPos), rsCx, rsCy + sLabelOff, scale, botC)
                }
            } else if (rsyFunc != null) {
                val topLabel = if (rsyInv) axisPosLabel(rsyFunc) else axisNegLabel(rsyFunc)
                val botLabel = if (rsyInv) axisNegLabel(rsyFunc) else axisPosLabel(rsyFunc)
                val topC = if (ry < -0.3f) cActive else cAssignLabel
                drawFuncLabel(textMeasurer, topLabel, rsCx, rsCy - sLabelOff, scale, topC)
                val botC = if (ry > 0.3f) cActive else cAssignLabel
                drawFuncLabel(textMeasurer, botLabel, rsCx, rsCy + sLabelOff, scale, botC)
            }
            val rsxNeg = bindings["RS_X_neg"]
            val rsxPos = bindings["RS_X_pos"]
            if (rsxNeg != null || rsxPos != null) {
                if (rsxNeg != null) {
                    val leftC = if (rx < -0.3f) cActive else cAssignLabel
                    drawFuncLabel(textMeasurer, abbreviate(rsxNeg), rsCx - sLabelOff * 1.5f, rsCy, scale, leftC)
                }
                if (rsxPos != null) {
                    val rightC = if (rx > 0.3f) cActive else cAssignLabel
                    drawFuncLabel(textMeasurer, abbreviate(rsxPos), rsCx + sLabelOff * 1.5f, rsCy, scale, rightC)
                }
            } else if (rsxFunc != null) {
                val leftLabel = if (rsxInv) axisPosLabel(rsxFunc) else axisNegLabel(rsxFunc)
                val rightLabel = if (rsxInv) axisNegLabel(rsxFunc) else axisPosLabel(rsxFunc)
                val leftC = if (rx < -0.3f) cActive else cAssignLabel
                drawFuncLabel(textMeasurer, leftLabel, rsCx - sLabelOff * 1.5f, rsCy, scale, leftC)
                val rightC = if (rx > 0.3f) cActive else cAssignLabel
                drawFuncLabel(textMeasurer, rightLabel, rsCx + sLabelOff * 1.5f, rsCy, scale, rightC)
            }
            if (selectedControl == "RS") {
                drawCircle(cHighlight, stickR, Offset(rsCx, rsCy))
            }

            // Face buttons ABXY
            val btnCx = rgCx
            val btnCy = gripY + gripH * 0.30f
            val btnSpacing = scale * 0.046f

            data class FaceBtn(
                val id: String,
                val cx: Float,
                val cy: Float,
            )
            val faceButtons =
                listOf(
                    FaceBtn("Y", btnCx, btnCy - btnSpacing),
                    FaceBtn("A", btnCx, btnCy + btnSpacing),
                    FaceBtn("X", btnCx - btnSpacing, btnCy),
                    FaceBtn("B", btnCx + btnSpacing, btnCy),
                )
            for (fb in faceButtons) {
                val pressed = fb.id in pressedButtons
                drawFaceButton(textMeasurer, fb.cx, fb.cy, btnR, fb.id, pressed, scale)
                // Touch bounds = circle only (no touchPad) to avoid overlap
                controlBounds[fb.id] =
                    Rect(
                        fb.cx - btnR,
                        fb.cy - btnR,
                        fb.cx + btnR,
                        fb.cy + btnR,
                    )
                bindings[fb.id]?.let {
                    val c = if (pressed) cActive else cAssignLabel
                    val abbr = abbreviate(it)
                    when (fb.id) {
                        "A" -> {
                            drawFuncLabel(
                                textMeasurer,
                                abbr,
                                fb.cx,
                                fb.cy + btnR + scale * 0.024f,
                                scale,
                                c,
                            )
                        }

                        "B" -> {
                            drawFuncLabel(
                                textMeasurer,
                                abbr,
                                fb.cx + btnR + scale * 0.01f,
                                fb.cy,
                                scale,
                                c,
                                align = TextAlign.Left,
                            )
                        }

                        "X" -> {
                            drawFuncLabel(
                                textMeasurer,
                                abbr,
                                fb.cx - btnR - scale * 0.01f,
                                fb.cy,
                                scale,
                                c,
                                align = TextAlign.Right,
                            )
                        }

                        "Y" -> {
                            drawFuncLabel(
                                textMeasurer,
                                abbr,
                                fb.cx,
                                fb.cy - btnR - scale * 0.024f,
                                scale,
                                c,
                            )
                        }

                        else -> {
                            drawFuncLabel(
                                textMeasurer,
                                abbr,
                                fb.cx,
                                fb.cy + btnR + scale * 0.025f,
                                scale,
                                c,
                            )
                        }
                    }
                }
                if (selectedControl == fb.id) {
                    drawCircle(cHighlight, btnR + touchPad, Offset(fb.cx, fb.cy))
                }
            }

            // R1 bumper
            val r1X = rgCx - bumperW / 2f
            val r1Y = gripY + scale * 0.02f
            val r1Pressed = "R1" in pressedButtons
            drawRoundRect(
                color = if (r1Pressed) cActive else cInactive,
                topLeft = Offset(r1X, r1Y),
                size = Size(bumperW, bumperH),
                cornerRadius = CornerRadius(bumperH / 2f),
            )
            controlBounds["R1"] =
                Rect(
                    r1X - touchPad,
                    r1Y - touchPad,
                    r1X + bumperW + touchPad,
                    r1Y + bumperH + touchPad,
                )
            drawLabel(textMeasurer, "R1", r1X + bumperW / 2f, r1Y + bumperH + scale * 0.012f, scale)
            bindings["R1"]?.let {
                val c = if (r1Pressed) cActive else cAssignLabel
                drawFuncLabel(
                    textMeasurer,
                    abbreviate(it),
                    r1X + bumperW + scale * 0.01f,
                    r1Y + bumperH / 2f,
                    scale,
                    c,
                    align = TextAlign.Left,
                )
            }

            // RT trigger
            val r2X = rgCx - triggerW / 2f
            val r2Y = gripY - triggerH - scale * 0.015f
            drawTrigger(r2X, r2Y, triggerW, triggerH, rt)
            controlBounds["RT"] =
                Rect(
                    r2X - touchPad,
                    r2Y - touchPad,
                    r2X + triggerW + touchPad,
                    r2Y + triggerH + touchPad,
                )
            drawLabel(textMeasurer, "RT", r2X + triggerW / 2f, r2Y - scale * 0.02f, scale)
            bindings["RT"]?.let {
                val c = if (rt > 0.1f) cActive else cAssignLabel
                drawFuncLabel(
                    textMeasurer,
                    abbreviate(it),
                    r2X + triggerW + scale * 0.01f,
                    r2Y + triggerH / 2f,
                    scale,
                    c,
                    align = TextAlign.Left,
                )
            }

            // Digital shoulders remain distinct from LT/RT and BRAKE/GAS axes
            for ((control, cx) in listOf("L2" to lgCx, "R2" to rgCx)) {
                val buttonY = gripY + scale * 0.105f
                val buttonX = cx - bumperW / 2f
                val pressed = control in pressedButtons
                drawRoundRect(
                    color = if (pressed) cActive else cInactive,
                    topLeft = Offset(buttonX, buttonY),
                    size = Size(bumperW, bumperH),
                    cornerRadius = CornerRadius(bumperH / 2f),
                )
                drawLabel(textMeasurer, control, cx, buttonY + bumperH / 2f, scale)
                val pad = scale * 0.008f
                controlBounds[control] =
                    Rect(buttonX - pad, buttonY - pad, buttonX + bumperW + pad, buttonY + bumperH + pad)
                bindings[control]?.let { function ->
                    if (control == "L2") {
                        drawFuncLabel(
                            textMeasurer,
                            abbreviate(function),
                            buttonX - scale * 0.01f,
                            buttonY + bumperH / 2f,
                            scale,
                            cAssignLabel,
                            align = TextAlign.Right,
                        )
                    } else {
                        drawFuncLabel(
                            textMeasurer,
                            abbreviate(function),
                            buttonX + bumperW + scale * 0.01f,
                            buttonY + bumperH / 2f,
                            scale,
                            cAssignLabel,
                            align = TextAlign.Left,
                        )
                    }
                }
            }

            // R3 (stick press) – small circle, up-right from right stick
            val r3Cx = rsCx + l3Offset * invSqrt2
            val r3Cy = rsCy - l3Offset * invSqrt2
            val r3Pressed = "R3" in pressedButtons
            run {
                val dx = r3Cx - rsCx
                val dy = r3Cy - rsCy
                val dist = sqrt(dx * dx + dy * dy)
                val nx = dx / dist
                val ny = dy / dist
                drawLine(
                    cOutline,
                    Offset(rsCx + stickR * nx, rsCy + stickR * ny),
                    Offset(r3Cx - btnR * nx, r3Cy - btnR * ny),
                    strokeWidth = 1.5f,
                )
            }
            drawFaceButton(textMeasurer, r3Cx, r3Cy, btnR, "Dn", r3Pressed, scale)
            controlBounds["R3"] =
                Rect(
                    r3Cx - btnR - touchPad,
                    r3Cy - btnR - touchPad,
                    r3Cx + btnR + touchPad,
                    r3Cy + btnR + touchPad,
                )
            bindings["R3"]?.let {
                val c = if (r3Pressed) cActive else cAssignLabel
                drawFuncLabel(
                    textMeasurer,
                    abbreviate(it),
                    r3Cx,
                    r3Cy - btnR - scale * 0.02f,
                    scale,
                    c,
                )
            }
            if (selectedControl == "R3") {
                drawCircle(cHighlight, btnR + touchPad, Offset(r3Cx, r3Cy))
            }

            // ── Center buttons (Select / Start) ──
            val centerBtnR = btnR // same size as A/B/X/Y
            val centerY = phoneY + phoneH * 0.20f - centerBtnR * 2
            val selX = phoneX + phoneW * 0.25f
            val staX = phoneX + phoneW * 0.75f

            val selPressed = "Select" in pressedButtons
            drawFaceButton(textMeasurer, selX, centerY, centerBtnR, "Sel", selPressed, scale)
            controlBounds["Select"] =
                Rect(
                    selX - centerBtnR - touchPad,
                    centerY - centerBtnR - touchPad,
                    selX + centerBtnR + touchPad,
                    centerY + centerBtnR + touchPad,
                )
            bindings["Select"]?.let {
                val c = if (selPressed) cActive else cAssignLabel
                drawFuncLabel(
                    textMeasurer,
                    abbreviate(it),
                    selX,
                    centerY + centerBtnR + scale * 0.02f,
                    scale,
                    c,
                )
            }
            if (selectedControl == "Select") {
                drawCircle(cHighlight, centerBtnR + touchPad, Offset(selX, centerY))
            }

            val staPressed = "Start" in pressedButtons
            drawFaceButton(textMeasurer, staX, centerY, centerBtnR, "Sta", staPressed, scale)
            controlBounds["Start"] =
                Rect(
                    staX - centerBtnR - touchPad,
                    centerY - centerBtnR - touchPad,
                    staX + centerBtnR + touchPad,
                    centerY + centerBtnR + touchPad,
                )
            bindings["Start"]?.let {
                val c = if (staPressed) cActive else cAssignLabel
                drawFuncLabel(
                    textMeasurer,
                    abbreviate(it),
                    staX,
                    centerY + centerBtnR + scale * 0.02f,
                    scale,
                    c,
                )
            }
            if (selectedControl == "Start") {
                drawCircle(cHighlight, centerBtnR + touchPad, Offset(staX, centerY))
            }

            // ── Expand touch bounds to cover function labels ──
            val labelPad = scale * 0.035f
            val growBounds = { id: String, cx: Float, cy: Float ->
                controlBounds[id]?.let { r ->
                    controlBounds[id] =
                        Rect(
                            minOf(r.left, cx - labelPad),
                            minOf(r.top, cy - labelPad),
                            maxOf(r.right, cx + labelPad),
                            maxOf(r.bottom, cy + labelPad),
                        )
                }
            }
            // Stick direction labels as separate touch targets (open same picker)
            for ((stickId, sCx, sCy) in listOf(Triple("LS", lsCx, lsCy), Triple("RS", rsCx, rsCy))) {
                controlBounds["${stickId}_LU"] =
                    Rect(sCx - labelPad, sCy - sLabelOff - labelPad, sCx + labelPad, sCy - sLabelOff + labelPad)
                controlBounds["${stickId}_LD"] =
                    Rect(sCx - labelPad, sCy + sLabelOff - labelPad, sCx + labelPad, sCy + sLabelOff + labelPad)
                controlBounds["${stickId}_LL"] =
                    Rect(
                        sCx - sLabelOff * 1.5f - labelPad,
                        sCy - labelPad,
                        sCx - sLabelOff * 1.5f + labelPad,
                        sCy + labelPad,
                    )
                controlBounds["${stickId}_LR"] =
                    Rect(
                        sCx + sLabelOff * 1.5f - labelPad,
                        sCy - labelPad,
                        sCx + sLabelOff * 1.5f + labelPad,
                        sCy + labelPad,
                    )
            }
            // D-pad
            growBounds("DUp", dpadCx, dpadCy - dLabelOff)
            growBounds("DDown", dpadCx, dpadCy + dLabelOff)
            growBounds("DLeft", dpadCx - dLabelOff * 1.5f, dpadCy)
            growBounds("DRight", dpadCx + dLabelOff * 1.5f, dpadCy)
            // Bumpers
            growBounds("L1", l1X - scale * 0.01f, l1Y + bumperH / 2f)
            growBounds("R1", r1X + bumperW + scale * 0.01f, r1Y + bumperH / 2f)
            // Triggers
            growBounds("LT", l2X - scale * 0.01f, l2Y + triggerH / 2f)
            growBounds("RT", r2X + triggerW + scale * 0.01f, r2Y + triggerH / 2f)
            // Face buttons
            for (fb in faceButtons) {
                when (fb.id) {
                    "A" -> growBounds(fb.id, fb.cx, fb.cy + btnR + scale * 0.024f)
                    "B" -> growBounds(fb.id, fb.cx + btnR + scale * 0.01f, fb.cy)
                    "X" -> growBounds(fb.id, fb.cx - btnR - scale * 0.01f, fb.cy)
                    "Y" -> growBounds(fb.id, fb.cx, fb.cy - btnR - scale * 0.024f)
                    else -> growBounds(fb.id, fb.cx, fb.cy + btnR + scale * 0.025f)
                }
            }
            // Center buttons
            growBounds("Select", selX, centerY + centerBtnR + scale * 0.02f)
            growBounds("Start", staX, centerY + centerBtnR + scale * 0.02f)
            // L3 / R3
            growBounds("L3", l3Cx, l3Cy + btnR + scale * 0.02f)
            growBounds("R3", r3Cx, r3Cy - btnR - scale * 0.02f)
        }
    }

    val infoAndButtons: @Composable ColumnScope.() -> Unit = {
        val touchlessAndroid =
            remember(context) {
                !hasTouchscreen
            }
        val missingMenuBinding = touchlessAndroid && !hasControllerMenuBinding(bindings)

        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Text(
                text = "Controller Layout",
                fontSize = 16.sp,
                fontWeight = FontWeight.Bold,
                color = MaterialTheme.colorScheme.primary,
            )
            Text(
                text = "Tap to assign; hold 2s (axis >=80%)",
                fontSize = 11.sp,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        Spacer(modifier = Modifier.height(4.dp))

        if (allUnassigned.isNotEmpty()) {
            Text(
                text = "Unassigned: ${allUnassigned.joinToString(", ")}",
                fontSize = 10.sp,
                color = Color(0xFFEF5350),
                maxLines = 3,
            )
        }

        if (missingMenuBinding) {
            Text(
                text = "No menu button",
                fontSize = 11.sp,
                fontWeight = FontWeight.Bold,
                color = Color(0xFFF44336),
            )
        }

        // ── Controller detection (poll once/second) ──
        var pollTick by remember { mutableIntStateOf(0) }
        LaunchedEffect(Unit) {
            while (true) {
                kotlinx.coroutines.delay(1000)
                pollTick++
            }
        }
        val gamepads =
            remember(axisGeneration, pollTick) {
                try {
                    InputDevice
                        .getDeviceIds()
                        .toList()
                        .mapNotNull { InputDevice.getDevice(it) }
                        .filter { d ->
                            val src = d.sources
                            src and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD ||
                                src and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK
                        }
                } catch (_: Exception) {
                    emptyList()
                }
            }
        val displayedController = selectDisplayedController(gamepads.map(::controllerDisplayDevice))
        val hasController = displayedController != null
        Text(
            text =
                if (hasController) {
                    "\u2713 ${displayedController.name}"
                } else {
                    "\u2717 Not detected"
                },
            color = if (hasController) Color(0xFF4CAF50) else Color(0xFFF44336),
            fontSize = 11.sp,
            fontWeight = FontWeight.SemiBold,
        )
        Spacer(modifier = Modifier.height(4.dp))

        // ── Live readout ──
        ControllerRawInputSummary(rawControllerInputs)
        val activeButtonsStr = pressedButtons.joinToString(", ").ifEmpty { "none" }
        Text(
            text = "Pressed buttons: $activeButtonsStr",
            fontSize = 11.sp,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Text(
            text =
                "L-Stick: (${"%.2f".format(lx)}, ${"%.2f".format(ly)})  " +
                    "R-Stick: (${"%.2f".format(rx)}, ${"%.2f".format(ry)})",
            fontSize = 11.sp,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Text(
            text =
                "Triggers: LT=${"%.2f".format(lt)}  RT=${"%.2f".format(rt)}  " +
                    "D-Pad: (${"%.1f".format(hatX)}, ${"%.1f".format(hatY)})",
            fontSize = 11.sp,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )

        Spacer(modifier = Modifier.height(8.dp))

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            OutlinedButton(
                onClick = {
                    selectedActionButtonIndex = 0
                    showSlotDialog = true
                },
                modifier =
                    Modifier
                        .weight(1f)
                        .height(36.dp)
                        .actionButtonHighlight(highlightedAction == 0)
                        .settingsSectionTarget(SettingsSections.CONTROLLER_SLOTS, sectionTarget)
                        .focusProperties { canFocus = sectionTarget == SettingsSections.CONTROLLER_SLOTS },
                contentPadding = PaddingValues(horizontal = 4.dp, vertical = 2.dp),
            ) {
                Text("Choose Slot", fontSize = 12.sp)
            }
            OutlinedButton(
                onClick = {
                    selectedActionButtonIndex = 1
                    showControllerPresetPicker = true
                },
                modifier =
                    Modifier
                        .weight(1f)
                        .height(36.dp)
                        .actionButtonHighlight(highlightedAction == 1)
                        .settingsSectionTarget(SettingsSections.CONTROLLER_PRESETS, sectionTarget)
                        .focusProperties { canFocus = sectionTarget == SettingsSections.CONTROLLER_PRESETS },
                contentPadding = PaddingValues(horizontal = 4.dp, vertical = 2.dp),
            ) {
                Text("Apply Preset", fontSize = 12.sp)
            }
        }

        Spacer(modifier = Modifier.height(4.dp))

        // ── Export / Import buttons ──
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            OutlinedButton(
                onClick = {
                    selectedActionButtonIndex = 2
                    exportSelection()
                },
                modifier =
                    Modifier
                        .weight(1f)
                        .height(38.dp)
                        .actionButtonHighlight(highlightedAction == 2)
                        .settingsSectionTarget(SettingsSections.CONTROLLER_EXPORT, sectionTarget)
                        .focusProperties { canFocus = sectionTarget == SettingsSections.CONTROLLER_EXPORT },
            ) {
                Text("Export", fontSize = 12.sp)
            }
            OutlinedButton(
                onClick = {
                    selectedActionButtonIndex = 3
                    importSelection()
                },
                modifier =
                    Modifier
                        .weight(1f)
                        .height(38.dp)
                        .actionButtonHighlight(highlightedAction == 3)
                        .settingsSectionTarget(SettingsSections.CONTROLLER_IMPORT, sectionTarget)
                        .focusProperties { canFocus = sectionTarget == SettingsSections.CONTROLLER_IMPORT },
                contentPadding = PaddingValues(horizontal = 4.dp, vertical = 2.dp),
            ) {
                Text("Import", fontSize = 12.sp)
            }
        }

        Spacer(modifier = Modifier.height(4.dp))

        // ── Save & Cancel buttons ──
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            OutlinedButton(
                onClick = {
                    selectedActionButtonIndex = 4
                    cancelSelection()
                },
                modifier =
                    Modifier
                        .weight(1f)
                        .height(36.dp)
                        .actionButtonHighlight(highlightedAction == 4)
                        .focusProperties { canFocus = false },
            ) {
                Text("Cancel", fontSize = 13.sp)
            }
            Button(
                onClick = {
                    selectedActionButtonIndex = 5
                    saveSelection()
                },
                modifier =
                    Modifier
                        .weight(1f)
                        .height(36.dp)
                        .actionButtonHighlight(highlightedAction == 5)
                        .focusProperties { canFocus = false },
                contentPadding = PaddingValues(horizontal = 8.dp, vertical = 0.dp),
                colors =
                    ButtonDefaults.buttonColors(
                        containerColor = MaterialTheme.colorScheme.primary,
                    ),
            ) {
                Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    Text(
                        text = "Save",
                        fontSize = 13.sp,
                        fontWeight = FontWeight.Bold,
                    )
                    Text(
                        text = "(to all pilots)",
                        fontSize = 8.sp,
                    )
                }
            }
        }
    }

    val infoWithRawInputs: @Composable ColumnScope.() -> Unit = {
        infoAndButtons()
        Spacer(modifier = Modifier.height(4.dp))
        OutlinedButton(
            onClick = { showRawInputs = true },
            modifier =
                Modifier
                    .fillMaxWidth()
                    .height(36.dp)
                    .actionButtonHighlight(highlightedAction in 6..7)
                    .settingsSectionTarget(SettingsSections.CONTROLLER_RAW, sectionTarget)
                    .focusProperties { canFocus = sectionTarget == SettingsSections.CONTROLLER_RAW },
        ) { Text("Raw inputs", fontSize = 12.sp) }
        Text("Additional inputs", fontSize = 12.sp, fontWeight = FontWeight.Bold)
        for ((rowIndex, controls) in listOf(listOf("BRAKE", "GAS"), listOf("L2", "R2")).withIndex()) {
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                for ((column, control) in controls.withIndex()) {
                    val selectionIndex = 8 + rowIndex * 2 + column
                    OutlinedButton(
                        onClick = {
                            selectedActionButtonIndex = selectionIndex
                            openControlPicker(control)
                        },
                        modifier =
                            Modifier
                                .weight(1f)
                                .actionButtonHighlight(highlightedAction == selectionIndex)
                                .focusProperties { canFocus = false },
                    ) {
                        Text("$control: ${bindings[control] ?: "None"}", fontSize = 11.sp)
                    }
                }
            }
        }
    }

    // ── Layout ──

    Surface(
        modifier = Modifier.fillMaxSize(),
        color = MaterialTheme.colorScheme.background,
    ) {
        if (isLandscape) {
            Row(
                modifier =
                    Modifier
                        .fillMaxSize()
                        .safeDrawingPadding()
                        .padding(8.dp),
            ) {
                Box(modifier = Modifier.weight(1f).fillMaxHeight().padding(end = 8.dp)) {
                    controllerCanvas(
                        Modifier.fillMaxHeight().settingsSectionTarget(
                            SettingsSections.CONTROLLER_RESPONSE,
                            sectionTarget,
                            focusContainer = true,
                        ),
                    )
                    Text(
                        text = "slot: $activeSlotName",
                        modifier = Modifier.align(Alignment.TopCenter).padding(top = 4.dp),
                        fontSize = 9.sp,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                val rightScroll = rememberScrollState()
                Box(modifier = Modifier.weight(1f).fillMaxHeight()) {
                    Column(
                        modifier =
                            Modifier
                                .fillMaxSize()
                                .verticalScroll(rightScroll)
                                .padding(start = 8.dp),
                    ) {
                        infoWithRawInputs()
                    }
                    SharedScrollArrows(rightScroll)
                }
            }
        } else {
            Column(
                modifier =
                    Modifier
                        .fillMaxSize()
                        .safeDrawingPadding()
                        .padding(12.dp),
            ) {
                Box(modifier = Modifier.weight(1f).fillMaxWidth()) {
                    controllerCanvas(
                        Modifier.fillMaxSize().settingsSectionTarget(
                            SettingsSections.CONTROLLER_RESPONSE,
                            sectionTarget,
                            focusContainer = true,
                        ),
                    )
                    Text(
                        text = "slot: $activeSlotName",
                        modifier = Modifier.align(Alignment.TopCenter).padding(top = 4.dp),
                        fontSize = 9.sp,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                Spacer(modifier = Modifier.height(6.dp))
                infoWithRawInputs()
            }
        }
    }

    // ── Dialogs ──

    if (showSlotDialog) {
        ConfigSlotDialog(
            title = "Controller Slots",
            slotNames = controllerSlots.slots.map { slot -> slot.name },
            activeIndex = controllerSlots.safeActiveIndex,
            onSelectSlot = { slotIndex ->
                controllerSlots = ControllerConfigSlotRepository.selectSlot(context, slotIndex, gameVariant)
                loadControllerConfigState(controllerSlots.activeSlot.value)
            },
            onRenameActiveSlot = { name ->
                controllerSlots = ControllerConfigSlotRepository.renameActiveSlot(context, name)
            },
            onNewSlot = { name ->
                controllerSlots = ControllerConfigSlotRepository.addDefaultSlot(context, name, gameVariant)
                loadControllerConfigState(controllerSlots.activeSlot.value)
            },
            onDuplicateActiveSlot = { name ->
                controllerSlots =
                    ControllerConfigSlotRepository.duplicateActiveSlot(
                        context,
                        name,
                        currentControllerConfigState(),
                        gameVariant,
                    )
                loadControllerConfigState(controllerSlots.activeSlot.value)
            },
            onDeleteActiveSlot = {
                controllerSlots = ControllerConfigSlotRepository.deleteActiveSlot(context, gameVariant)
                loadControllerConfigState(controllerSlots.activeSlot.value)
            },
            onDismiss = { showSlotDialog = false },
        )
    }

    if (showControllerPresetPicker) {
        AlertDialog(
            onDismissRequest = { showControllerPresetPicker = false },
            title = { Text("Apply Preset") },
            text = {
                Column {
                    TextButton(
                        onClick = {
                            loadControllerConfigState(loadDefaultControllerConfig(context))
                            showControllerPresetPicker = false
                        },
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        Text("Default Controller", fontSize = 14.sp)
                    }
                }
            },
            confirmButton = {},
            dismissButton = {
                TextButton(onClick = { showControllerPresetPicker = false }) { Text("Cancel") }
            },
        )
    }

    if (showRawInputs) {
        AlertDialog(
            onDismissRequest = { showRawInputs = false },
            modifier =
                Modifier.onPreviewKeyEvent { event ->
                    onRawDialogKeyEvent(event.nativeKeyEvent)
                    if (event.nativeKeyEvent.keyCode == KeyEvent.KEYCODE_BUTTON_B) {
                        if (event.nativeKeyEvent.action == KeyEvent.ACTION_UP) showRawInputs = false
                        true
                    } else {
                        false
                    }
                },
            title = { Text("Raw controller inputs") },
            text = {
                DialogGenericMotionBridge(onDialogGenericMotionEvent, onDialogViewChanged)
                ControllerRawInputReadout(rawControllerInputs, requestFocus = true)
            },
            confirmButton = { TextButton(onClick = { showRawInputs = false }) { Text("Close") } },
        )
    }

    val control = selectedControl ?: return

    fun closePicker() {
        selectedControl = null
        requestFreshAxisSample(control)
    }

    val config = currentControllerConfigState()
    if (control == "LS" || control == "RS") {
        StickPickerDialog(
            stick = control,
            initialX = config.axisBinding("${control}_X"),
            initialY = config.axisBinding("${control}_Y"),
            assigned = assigned,
            gameVariant = gameVariant,
            xAxisValue = if (control == "LS") lx else rx,
            yAxisValue = if (control == "LS") ly else ry,
            onDialogGenericMotionEvent = onDialogGenericMotionEvent,
            onDialogViewChanged = onDialogViewChanged,
            onConfirm = { x, y ->
                loadControllerConfigState(config.withAxisBindings(x, y))
                closePicker()
            },
            onDismiss = ::closePicker,
        )
    } else {
        val isDpad = control in DPAD_CONTROLS
        val trigger = if (control in AXIS_CONTROLS) config.axisBinding(control) else null
        FunctionPickerDialog(
            controlLabel = if (isDpad) "D-Pad ${control.drop(1)}" else control,
            currentFunc = bindings[control],
            assignedFunctions = if (isDpad) assigned.dpad else assigned.buttons,
            gameVariant = gameVariant,
            dpad = isDpad,
            trigger = trigger,
            axisValue = trigger?.let { effectiveAxes[AXIS_CONTROLS.getValue(control)] } ?: 0f,
            onDialogGenericMotionEvent = if (isDpad) null else onDialogGenericMotionEvent,
            onDialogViewChanged = onDialogViewChanged,
            onSelect = { action, edited ->
                if (edited == null) {
                    bindings.assignControllerAction(control, action)
                } else {
                    loadControllerConfigState(config.withAxisBindings(edited.select(action)))
                }
                closePicker()
            },
            onDismiss = ::closePicker,
        )
    }
}

// ── Picker Dialogs ──────────────────────────────────────────────────────────

@Composable
private fun DialogGenericMotionBridge(
    onGenericMotionEvent: ((View, MotionEvent) -> Boolean)? = null,
    onDialogViewChanged: (View?) -> Unit = {},
) {
    val view = LocalView.current
    val motionHandler by rememberUpdatedState(onGenericMotionEvent)
    val dialogViewChanged by rememberUpdatedState(onDialogViewChanged)

    DisposableEffect(view) {
        val dialogView = view.rootView
        dialogViewChanged(dialogView)
        view.requestFocus()
        val listener =
            if (motionHandler != null) {
                View.OnGenericMotionListener { _, event ->
                    val handler = motionHandler
                    handler?.invoke(view, event) ?: false
                }
            } else {
                null
            }
        if (listener != null) view.setOnGenericMotionListener(listener)
        onDispose {
            if (listener != null) view.setOnGenericMotionListener(null)
            dialogViewChanged(null)
        }
    }
}

@Composable
private fun FunctionChoice(
    action: String?,
    current: String?,
    assigned: Set<String>,
    d2Only: Boolean = false,
    onSelect: (String?) -> Unit,
) {
    val selected = action == current
    Row(
        modifier = Modifier.fillMaxWidth().selectable(selected, role = Role.RadioButton) { onSelect(action) },
        verticalAlignment = Alignment.CenterVertically,
    ) {
        RadioButton(selected = selected, onClick = null, modifier = Modifier.size(PICKER_RADIO_SIZE))
        Spacer(Modifier.width(PICKER_RADIO_GAP))
        Text(
            if (d2Only) "$action (D2 only)" else action ?: "None",
            fontSize = PICKER_FONT_SIZE,
            fontStyle = if (d2Only) FontStyle.Italic else FontStyle.Normal,
            color =
                when {
                    action == null -> Color.Gray
                    d2Only -> Color(0xFF999999)
                    !selected && action !in assigned -> Color(0xFFEF5350)
                    else -> Color.Unspecified
                },
        )
    }
}

@Composable
private fun AxisThresholdEditor(
    binding: AxisBinding,
    axisValue: Float,
    trigger: Boolean,
    buttonMode: Boolean,
    onChange: (AxisBinding) -> Unit,
) {
    val label = if (buttonMode) "Threshold" else "Dead zone"
    AxisThresholdBar(axisValue, binding.threshold)
    Spacer(Modifier.height(6.dp))
    Text(
        "$label: ${binding.threshold}%",
        fontSize = if (trigger) 12.sp else 11.sp,
        fontWeight = FontWeight.SemiBold,
    )
    Slider(
        value = binding.threshold.toFloat(),
        onValueChange = { onChange(binding.copy(threshold = it.roundToInt())) },
        valueRange = if (buttonMode) 5f..95f else 0f..95f,
        steps = if (buttonMode) 17 else 18,
        modifier = Modifier.fillMaxWidth().tvFocusBorder(),
    )
    if (!buttonMode) {
        Spacer(Modifier.height(6.dp))
        ControllerResponseEditor(binding.response, binding.threshold, axisValue, trigger) {
            onChange(binding.copy(response = it))
        }
    }
    Spacer(Modifier.height(6.dp))
}

@Composable
private fun FunctionPickerDialog(
    controlLabel: String,
    currentFunc: String?,
    assignedFunctions: Set<String>,
    gameVariant: String,
    dpad: Boolean = false,
    trigger: AxisBinding? = null,
    axisValue: Float = 0f,
    onDialogGenericMotionEvent: ((View, MotionEvent) -> Boolean)? = null,
    onDialogViewChanged: (View?) -> Unit = {},
    onSelect: (String?, AxisBinding?) -> Unit,
    onDismiss: () -> Unit,
) {
    val draft = rememberSettingsEditorDraft("controller.button.$controlLabel")
    var edited by draft.state("trigger") { mutableStateOf(trigger) }
    var showExtra by draft.state("extra") { mutableStateOf(false) }
    val isAxisFunc = currentFunc in AXIS_KC_INDEX || currentFunc in HALF_AXIS_MAP
    var showAxisFunctions by draft.state("showAxes") { mutableStateOf(isAxisFunc) }
    val dismissFocus = remember { FocusRequester() }
    val saveFocus = remember { FocusRequester() }
    val canConfirm = currentFunc != null && !dpad
    val options =
        when {
            showExtra -> TouchBindings.META_BUTTON_LABELS.values
            dpad -> DPAD_FUNCTIONS
            else -> BUTTON_FUNCTIONS
        }
    val d2Only = if (showExtra) TouchBindings.D2_ONLY_META_LABELS else TouchBindings.D2_ONLY_BUTTON_LABELS

    fun choose(action: String?) = onSelect(action, edited)

    AlertDialog(
        modifier = Modifier.repeatVerticalDpadFocus(if (canConfirm) saveFocus else dismissFocus),
        onDismissRequest = onDismiss,
        title = { Text("Assign: $controlLabel") },
        text = {
            DialogGenericMotionBridge(onDialogGenericMotionEvent, onDialogViewChanged)
            val scroll = rememberScrollState()
            Box(modifier = Modifier.heightIn(max = 400.dp)) {
                Column(modifier = Modifier.fillMaxWidth().verticalScroll(scroll)) {
                    edited?.let { binding ->
                        AxisThresholdEditor(
                            binding,
                            axisValue,
                            trigger = true,
                            buttonMode = !isAxisFunc,
                        ) { edited = it }
                    }
                    TextButton(onClick = { showExtra = !showExtra }) {
                        Text(if (showExtra) "Standard" else "Extra", fontSize = PICKER_FONT_SIZE)
                    }
                    FunctionChoice(null, currentFunc, assignedFunctions, onSelect = ::choose)
                    if (trigger != null) {
                        TextButton(onClick = { showAxisFunctions = !showAxisFunctions }) {
                            Text(
                                if (showAxisFunctions) "Hide axis functions" else "Axis functions",
                                fontSize = PICKER_FONT_SIZE,
                            )
                        }
                        if (showAxisFunctions) {
                            PickerSectionLabel("Single-Direction Axis")
                            for (action in TRIGGER_HALF_AXIS_OPTIONS) {
                                FunctionChoice(action, currentFunc, assignedFunctions, onSelect = ::choose)
                            }
                            PickerSectionLabel("Button Functions")
                        }
                    }
                    for (action in options) {
                        FunctionChoice(
                            action,
                            currentFunc,
                            assignedFunctions,
                            gameVariant == "d1" && action in d2Only,
                            ::choose,
                        )
                    }
                }
                SharedScrollArrows(scroll)
            }
        },
        confirmButton = {
            if (canConfirm) {
                TextButton(
                    onClick = { choose(currentFunc) },
                    modifier = Modifier.focusRequester(saveFocus),
                ) { Text("Done") }
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss, modifier = Modifier.focusRequester(dismissFocus)) { Text("Cancel") }
        },
    )
}

@Composable
private fun PickerSectionLabel(label: String) {
    Spacer(Modifier.height(4.dp))
    Text(
        label,
        fontSize = 11.sp,
        fontWeight = FontWeight.SemiBold,
        color = MaterialTheme.colorScheme.primary,
        modifier = Modifier.padding(vertical = 2.dp),
    )
}

@Composable
private fun StickPickerDialog(
    stick: String,
    initialX: AxisBinding,
    initialY: AxisBinding,
    assigned: ControllerAssignments,
    gameVariant: String,
    xAxisValue: Float,
    yAxisValue: Float,
    onDialogGenericMotionEvent: ((View, MotionEvent) -> Boolean)?,
    onDialogViewChanged: (View?) -> Unit,
    onConfirm: (AxisBinding, AxisBinding) -> Unit,
    onDismiss: () -> Unit,
) {
    val draft = rememberSettingsEditorDraft("controller.stick.$stick")
    var x by draft.state("x") { mutableStateOf(initialX) }
    var y by draft.state("y") { mutableStateOf(initialY) }
    val confirmFocus = remember { FocusRequester() }
    AlertDialog(
        modifier = Modifier.repeatVerticalDpadFocus(confirmFocus),
        onDismissRequest = onDismiss,
        title = { Text(if (stick == "LS") "Left Stick" else "Right Stick") },
        text = {
            DialogGenericMotionBridge(onDialogGenericMotionEvent, onDialogViewChanged)
            val scroll = rememberScrollState()
            Box(modifier = Modifier.heightIn(max = 450.dp)) {
                Column(modifier = Modifier.fillMaxWidth().verticalScroll(scroll)) {
                    StickAxisEditor(x, xAxisValue, assigned, gameVariant) { x = it }
                    Spacer(Modifier.height(8.dp))
                    StickAxisEditor(y, yAxisValue, assigned, gameVariant) { y = it }
                }
                SharedScrollArrows(scroll)
            }
        },
        confirmButton = {
            TextButton(onClick = { onConfirm(x, y) }, modifier = Modifier.focusRequester(confirmFocus)) {
                Text(if (x.hasBinding && y.hasBinding) "Save" else "OK")
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) { Text("Cancel") }
        },
    )
}

@Composable
private fun StickAxisEditor(
    binding: AxisBinding,
    axisValue: Float,
    assigned: ControllerAssignments,
    gameVariant: String,
    onChange: (AxisBinding) -> Unit,
) {
    val horizontal = binding.control.endsWith("_X")
    Text(if (horizontal) "X Axis (left/right)" else "Y Axis (up/down)", fontWeight = FontWeight.Bold, fontSize = 14.sp)
    AxisThresholdEditor(binding, axisValue, trigger = false, buttonMode = binding.buttonMode, onChange = onChange)
    Row(verticalAlignment = Alignment.CenterVertically) {
        Checkbox(checked = binding.buttonMode, onCheckedChange = { onChange(binding.useButtons(it)) })
        Text("Use as buttons", fontSize = 12.sp)
        if (!binding.buttonMode) {
            Spacer(Modifier.weight(1f))
            Checkbox(checked = binding.inverted, onCheckedChange = { onChange(binding.copy(inverted = it)) })
            Text("Invert", fontSize = 12.sp)
        }
    }
    if (binding.buttonMode) {
        val negative = if (horizontal) "Left" else "Up"
        val positive = if (horizontal) "Right" else "Down"
        AxisButtonPicker("$negative (single direction)", binding.negative, assigned.buttons, gameVariant) {
            onChange(binding.copy(negative = it))
        }
        AxisButtonPicker("$positive (single direction)", binding.positive, assigned.buttons, gameVariant) {
            onChange(binding.copy(positive = it))
        }
    } else {
        FunctionChoice(null, binding.function, assigned.axes) { onChange(binding.select(it)) }
        for (action in AXIS_FUNCTIONS) {
            FunctionChoice(action, binding.function, assigned.axes) { onChange(binding.select(it)) }
        }
    }
}

// Compact function picker for axis-as-buttons within StickPickerDialog
@Composable
private fun AxisButtonPicker(
    label: String,
    currentFunc: String?,
    assignedFunctions: Set<String>,
    gameVariant: String,
    onSelect: (String?) -> Unit,
) {
    var showPicker by remember { mutableStateOf(false) }
    Row(
        modifier = Modifier.fillMaxWidth().padding(vertical = 2.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(label, fontSize = 12.sp, modifier = Modifier.width(140.dp))
        TextButton(onClick = { showPicker = true }) {
            Text(
                currentFunc ?: "None",
                fontSize = 12.sp,
                color = if (currentFunc != null) Color.Unspecified else Color.Gray,
            )
        }
    }
    if (showPicker) {
        FunctionPickerDialog(
            controlLabel = label,
            currentFunc = currentFunc,
            assignedFunctions = assignedFunctions,
            gameVariant = gameVariant,
            onSelect = { func, _ ->
                onSelect(func)
                showPicker = false
            },
            onDismiss = { showPicker = false },
        )
    }
}

@Composable
private fun AxisThresholdBar(
    axisValue: Float,
    thresholdPct: Int,
    modifier: Modifier = Modifier,
) {
    val absVal = abs(axisValue)
    val thresholdFrac = thresholdPct / 100f
    val aboveThreshold = absVal >= thresholdFrac
    Canvas(
        modifier =
            modifier
                .fillMaxWidth()
                .height(24.dp),
    ) {
        val w = size.width
        val h = size.height
        // Background
        drawRoundRect(Color(0xFF333333), cornerRadius = CornerRadius(4f, 4f))
        // Fill
        val fillW = w * absVal
        if (fillW > 0f) {
            val fillColor = if (aboveThreshold) Color(0xFF4CAF50) else Color(0xFFEF5350)
            drawRoundRect(fillColor, size = Size(fillW, h), cornerRadius = CornerRadius(4f, 4f))
        }
        // Threshold marker
        val markerX = w * thresholdFrac
        drawLine(Color.White, Offset(markerX, 0f), Offset(markerX, h), strokeWidth = 2f)
    }
}

// ── Canvas drawing helpers ──────────────────────────────────────────────────

private fun DrawScope.drawStick(
    cx: Float,
    cy: Float,
    radius: Float,
    deflectX: Float,
    deflectY: Float,
    label: String,
) {
    drawCircle(color = cStickBg, radius = radius, center = Offset(cx, cy))
    drawCircle(color = cOutline, radius = radius, center = Offset(cx, cy), style = Stroke(1.5f))

    val dotR = radius * 0.4f
    val dotX = cx + deflectX * radius * 0.7f
    val dotY = cy + deflectY * radius * 0.7f
    val isDeflected = abs(deflectX) > 0.1f || abs(deflectY) > 0.1f
    drawCircle(
        color = if (isDeflected) cStickDotActive else cStickDot,
        radius = dotR,
        center = Offset(dotX, dotY),
    )
}

private fun DrawScope.drawDpad(
    cx: Float,
    cy: Float,
    armLen: Float,
    hatX: Float,
    hatY: Float,
) {
    val armW = armLen * 0.35f
    val arms =
        listOf(
            Triple(Offset(cx - armW / 2, cy - armLen), Size(armW, armLen), hatY < -0.5f),
            Triple(Offset(cx - armW / 2, cy), Size(armW, armLen), hatY > 0.5f),
            Triple(Offset(cx - armLen, cy - armW / 2), Size(armLen, armW), hatX < -0.5f),
            Triple(Offset(cx, cy - armW / 2), Size(armLen, armW), hatX > 0.5f),
        )
    drawRect(color = cDpadBg, topLeft = Offset(cx - armW / 2, cy - armW / 2), size = Size(armW, armW))
    for ((offset, sz, active) in arms) {
        drawRect(color = if (active) cDpadActive else cDpadBg, topLeft = offset, size = sz)
        drawRect(color = cOutline, topLeft = offset, size = sz, style = Stroke(1f))
    }
}

private fun DrawScope.drawFaceButton(
    textMeasurer: androidx.compose.ui.text.TextMeasurer,
    cx: Float,
    cy: Float,
    radius: Float,
    label: String,
    pressed: Boolean,
    scale: Float,
) {
    drawCircle(
        color = if (pressed) cActive else cInactive,
        radius = radius,
        center = Offset(cx, cy),
    )
    drawCircle(color = cOutline, radius = radius, center = Offset(cx, cy), style = Stroke(1f))
    val style =
        TextStyle(
            color = cLabel,
            fontSize = (scale * 0.016f).sp,
            fontWeight = FontWeight.Bold,
        )
    val result = textMeasurer.measure(label, style)
    drawText(
        textLayoutResult = result,
        topLeft = Offset(cx - result.size.width / 2f, cy - result.size.height / 2f),
    )
}

private fun DrawScope.drawTrigger(
    x: Float,
    y: Float,
    w: Float,
    h: Float,
    value: Float,
) {
    drawRoundRect(
        color = cTriggerBg,
        topLeft = Offset(x, y),
        size = Size(w, h),
        cornerRadius = CornerRadius(h / 2f),
    )
    if (value > 0.02f) {
        val fillW = w * value.coerceIn(0f, 1f)
        drawRoundRect(
            color = cTriggerFill,
            topLeft = Offset(x, y),
            size = Size(fillW, h),
            cornerRadius = CornerRadius(h / 2f),
        )
    }
    drawRoundRect(
        color = cOutline,
        topLeft = Offset(x, y),
        size = Size(w, h),
        cornerRadius = CornerRadius(h / 2f),
        style = Stroke(1f),
    )
}

private fun DrawScope.drawLabel(
    textMeasurer: androidx.compose.ui.text.TextMeasurer,
    text: String,
    cx: Float,
    cy: Float,
    scale: Float,
) {
    val style =
        TextStyle(
            color = cLabel,
            fontSize = (scale * 0.022f).sp,
            fontWeight = FontWeight.Medium,
        )
    val result = textMeasurer.measure(text, style)
    drawText(
        textLayoutResult = result,
        topLeft = Offset(cx - result.size.width / 2f, cy - result.size.height / 2f),
    )
}

private fun DrawScope.drawFuncLabel(
    textMeasurer: androidx.compose.ui.text.TextMeasurer,
    text: String,
    x: Float,
    cy: Float,
    scale: Float,
    color: Color = cAssignLabel,
    align: TextAlign = TextAlign.Center,
) {
    val style = TextStyle(color = color, fontSize = (scale * 0.017f).sp, fontWeight = FontWeight.Normal)
    val result = textMeasurer.measure(text, style)
    val left =
        when (align) {
            TextAlign.Left -> x
            TextAlign.Right -> x - result.size.width
            else -> x - result.size.width / 2f
        }
    drawText(textLayoutResult = result, topLeft = Offset(left, cy - result.size.height / 2f))
}
