package com.dxxredux.app

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Test
import java.io.File

class ControllerTriggerBindingsTest {
    @Test
    fun switchingSourcesInTheSameSampleDoesNotReleaseTheAction() {
        val events = mutableListOf<Pair<Int, Int>>()
        val mixer = InputMixer({ action, value -> events.add(action to value) }, { _, _, _ -> })
        val buttons = ControllerMapping(mapOf("RT" to "Drop Bomb", "GAS" to "Drop Bomb")).mixerButtons("d2")
        val inputs = ControllerAxisButtons(defaultThresholds(), buttons)
        val sample = FloatArray(CONTROLLER_SAMPLE_AXIS_COUNT)

        fun update(
            rt: Float,
            gas: Float,
        ) {
            sample[AXIS_CONTROLS.getValue("RT")] = rt
            sample[AXIS_CONTROLS.getValue("GAS")] = gas
            inputs.mix(mixer, sample)
        }
        update(1f, 0f)
        update(0f, 1f)
        update(1f, 0f)
        update(0f, 0f)
        assertEquals(listOf(26 to 1, 26 to 0), events)
    }

    @Test
    fun twoTriggerAliasesActivateMenuOnlyOncePerSample() {
        val mapping = ControllerMapping(mapOf("LT" to "Menu", "BRAKE" to "Menu"))
        val inputs = ControllerAxisButtons(defaultThresholds(), emptyMap(), mapping.meta)
        val events = mutableListOf<Pair<Int, Boolean>>()
        val sample = FloatArray(CONTROLLER_SAMPLE_AXIS_COUNT)
        sample[AXIS_CONTROLS.getValue("LT")] = 1f
        sample[AXIS_CONTROLS.getValue("BRAKE")] = 1f
        inputs.dispatchMeta(sample) { meta, active -> events.add(meta to active) }
        assertEquals(listOf(TouchBindings.META_MENU_CYCLE to true), events)
    }

    @Test
    fun joystickLayoutCoversEveryNativeControlExactlyOnce() {
        for ((game, count) in mapOf("d1" to 48, "d2" to 56)) {
            val buttonSlots = joystickButtons(game).values.flatMap { listOf(it.primary, it.secondary) }
            val axisSlots = AXIS_KC_INDEX.values.flatMap { listOf(it, it + 1) }
            assertEquals(game, (0 until count).toList(), (buttonSlots + axisSlots).sorted())
        }
    }

    @Test
    fun proportionalTriggersDoNotAlsoEmitDigitalActions() {
        for (game in listOf("d1", "d2")) {
            val bindings = mapOf("RT" to "Accelerate", "GAS" to "Reverse", "R2" to "Fire Primary")
            val mapping = ControllerMapping(bindings)
            assertEquals(setOf(27), mapping.mixerButtons(game).keys)
            assertEquals(1, mapping.combiners.size)
        }
    }

    @Test
    fun activeAxesIgnoreOldDirectionButtonsInBothTables() {
        val bindings =
            mapOf(
                "LS_X" to "Turn L/R",
                "LS_X_neg" to "Fire Primary",
                "RT" to "Accelerate",
                "RT_pos" to "Drop Bomb",
                "LS_Y_pos" to "Fire Secondary",
                "DUp" to "Rear View",
            )
        for (game in listOf("d1", "d2")) {
            val mapping = ControllerMapping(bindings)
            val settings = mapping.joystickSettings(game)
            val buttons = mapping.mixerButtons(game)
            val left = AXIS_BUTTON_SDL.getValue("LS_X").first
            val trigger = AXIS_BUTTON_SDL.getValue("RT").second
            val down = AXIS_BUTTON_SDL.getValue("LS_Y").second
            val up = DPAD_CONTROLS.getValue("DUp")
            assertEquals(false, left in settings.values || trigger in settings.values)
            assertEquals(mapOf(down to listOf(1), up to listOf(25)), buttons)
        }
    }

    @Test
    fun repeatedAxisButtonsUseOneNativeSlotAndKeepEveryMixerSource() {
        val bindings = mapOf("LS_Y_pos" to "Fire Primary", "RS_X_neg" to "Fire Primary")
        for (game in listOf("d1", "d2")) {
            val mapping = ControllerMapping(bindings)
            val native = mapping.joystickSettings(game)
            val secondarySlot = if (game == "d1") 29 else 31
            assertEquals(AXIS_BUTTON_SDL.getValue("LS_Y").second, native.getValue(secondarySlot))
            assertEquals(2, mapping.mixerButtons(game).size)
            assertEquals(native, ControllerMapping(bindings.toList().reversed().toMap()).joystickSettings(game))
        }
    }

    @Test
    fun everyDpadChoiceHasAGameplayDestination() {
        val number = DPAD_CONTROLS.getValue("DUp")
        for (game in listOf("d1", "d2")) {
            for (choice in DPAD_FUNCTIONS) {
                if (game == "d1" && choice in TouchBindings.D2_ONLY_BUTTON_LABELS) continue
                val mapping = ControllerMapping(mapOf("DUp" to choice))
                val direction = mapping.directions[number]
                if (direction == null) {
                    assertEquals(
                        choice,
                        listOf(joystickButtons(game).getValue(choice).primary),
                        mapping.mixerButtons(game)[number],
                    )
                } else {
                    val slot = if (choice.startsWith("Pitch")) 13 else 15
                    assertEquals(choice, direction.axis, mapping.joystickSettings(game).getValue(slot))
                    val expected = if (choice == "Pitch Forward" || choice == "Turn Left") -1f else 1f
                    assertEquals(choice, expected, direction.value, 0f)
                }
            }
        }
    }

    @Test
    fun opposingKeysShareTheInvertedStickAndReleaseTheirOwnContribution() {
        val mapping =
            ControllerMapping(
                mapOf("RS_X" to "Turn L/R", "DLeft" to "Turn Left", "DRight" to "Turn Right"),
                setOf("RS_X"),
            )
        val left = mapping.directions.getValue(DPAD_CONTROLS.getValue("DLeft"))
        val right = mapping.directions.getValue(DPAD_CONTROLS.getValue("DRight"))
        val changes = mutableListOf<Pair<Int, Float>>()
        val mixer = InputMixer({ _, _ -> }, { axis, value, _ -> changes += axis to value })
        val axis = AXIS_CONTROLS.getValue("RS_X") + CONTROLLER_NORMALIZED_AXIS_OFFSET
        mixer.setAxes("ctrl", mapOf(axis to 0.25f))
        left.dispatch(mixer, "ctrl:left", true)
        right.dispatch(mixer, "ctrl:right", true)
        left.dispatch(mixer, "ctrl:left", false)
        right.dispatch(mixer, "ctrl:right", false)
        mixer.clearSources("ctrl")
        assertEquals(listOf(0.25f, 1f, 0.25f, -0.75f, 0.25f, 0f).map { axis to it }, changes)
    }

    @Test
    fun halfAxisAndDpadResolutionIsIndependentOfSavedObjectOrder() {
        val bindings = mapOf("RT" to "Accelerate", "LT" to "Reverse", "GAS" to "Slide Left", "DUp" to "Pitch Forward")
        val first = ControllerMapping(bindings)
        val second = ControllerMapping(bindings.toList().reversed().toMap())
        assertEquals(first.combiners, second.combiners)
        assertEquals(first.directions, second.directions)
        assertEquals(first.axes, second.axes)
        val sample = FloatArray(CONTROLLER_SAMPLE_AXIS_COUNT)
        sample[AXIS_CONTROLS.getValue("LT")] = 1f
        val output = controllerAxes(sample, ControllerConfigState(bindings), first.combiners)
        val throttle = first.axes.getValue("Throttle")
        assertEquals(1f, output.getValue(throttle.index + CONTROLLER_NORMALIZED_AXIS_OFFSET), 0.0001f)
    }

    @Test
    fun defaultTriggerSourcesShareActionsAndReleaseOnlyWhenAllAreReleased() {
        val json = JSONObject(File("src/main/assets/configs/controller/default.json").readText())
        val config = HumanReadableConfig.humanJsonToControllerConfig(json).value!!
        for (game in listOf("d1", "d2")) {
            val mapping = ControllerMapping(config.bindings, config.inverts)
            val settings = mapping.joystickSettings(game)
            val buttonMap = mapping.mixerButtons(game)
            val inputs = ControllerAxisButtons(config.thresholds, buttonMap)
            for ((action, controls) in listOf(0 to listOf("RT", "GAS", "R2"), 1 to listOf("LT", "BRAKE", "L2"))) {
                assertEquals(TouchBindings.MIXER_BTN_BASE + action, settings.getValue(action))
                for (control in controls) assertEquals(listOf(action), buttonMap[BUTTON_CONTROLS.getValue(control)])
                val events = mutableListOf<Pair<Int, Int>>()
                val mixer = InputMixer({ button, pressed -> events += button to pressed }, { _, _, _ -> })
                val values = FloatArray(CONTROLLER_SAMPLE_AXIS_COUNT)
                val firstAxis = AXIS_CONTROLS.getValue(controls[0])
                val secondAxis = AXIS_CONTROLS.getValue(controls[1])
                values[firstAxis] = 0.29f
                inputs.mix(mixer, values)
                assertEquals(emptyList<Pair<Int, Int>>(), events)
                values[firstAxis] = 1f
                inputs.mix(mixer, values)
                values[secondAxis] = 1f
                inputs.mix(mixer, values)
                mixer.setButton(action, "ctrl:key", true)
                values[firstAxis] = 0f
                inputs.mix(mixer, values)
                mixer.setButton(action, "ctrl:key", false)
                assertEquals(listOf(action to 1), events)
                values[secondAxis] = 0f
                inputs.mix(mixer, values)
                assertEquals(listOf(action to 1, action to 0), events)
            }
        }
    }
}
