package com.dxxredux.app

import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

private fun ControllerMapping.settingsBytes(game: String): ByteArray {
    val size = if (game == "d1") D1_JOY_SETTINGS_SIZE else D2_JOY_SETTINGS_SIZE
    val bytes = ByteArray(size) { 0xff.toByte() }
    for (index in AXIS_KC_INDEX.values) bytes[index + 1] = 0
    for ((index, value) in joystickSettings(game)) bytes[index] = value.toByte()
    return bytes
}

class ControllerConfigSerializationTest {
    @Test
    fun malformedControllerFieldsCannotReplaceExistingControlsWithDefaults() {
        for ((field, value) in listOf(
            "bindings" to JSONObject().put("A", 1),
            "inverts" to JSONObject(),
            "inverts" to JSONArray().put(false),
            "thresholds" to JSONArray(),
            "thresholds" to JSONObject().put("LT", 1.5),
            "thresholds" to JSONObject().put("RS_Y", "12"),
            "thresholds" to JSONObject().put("RS_X", 96),
            "axis_responses" to JSONArray(),
            "axis_responses" to JSONObject().put("LT", JSONObject().put("expo", "none")),
            "axis_responses" to JSONObject().put("LS_X", JSONObject().put("center", -0.5)),
        )) {
            val json = JSONObject().put("bindings", JSONObject().put("A", "Fire Primary")).put(field, value)
            val result = HumanReadableConfig.humanJsonToControllerConfig(json)
            assertFalse("Accepted $field=$value", result.success)
            assertTrue("$field=$value", result.warnings.any { it.contains(field) })
        }
    }

    @Test
    fun independentShouldersAndAxesCompileToDistinctRuntimeInputs() {
        val bindings =
            mapOf(
                "L2" to "Fire Primary",
                "R2" to "Fire Secondary",
                "BRAKE" to "Fire Flare",
                "GAS" to "Drop Bomb",
            )
        for (game in listOf("d1", "d2")) {
            val settings = ControllerMapping(bindings).settingsBytes(game)
            val result = ControllerMapping(mapOf("BRAKE" to "Throttle", "GAS" to "Slide L/R"))
            val analogSettings = result.settingsBytes(game)
            assertEquals(11, analogSettings[23].toInt() and 0xFF)
            assertEquals(12, analogSettings[17].toInt() and 0xFF)
            assertEquals(104, settings[4].toInt() and 0xFF)
            assertEquals(126, settings[26].toInt() and 0xFF)
            assertEquals(255, settings[if (game == "d1") 33 else 35].toInt() and 0xFF)
            assertEquals(255, settings[if (game == "d1") 43 else 45].toInt() and 0xFF)
        }
        assertEquals(26, BUTTON_CONTROLS.getValue("L2"))
        assertEquals(27, BUTTON_CONTROLS.getValue("R2"))
        assertEquals(4, AXIS_CONTROLS.getValue("LT"))
        assertEquals(5, AXIS_CONTROLS.getValue("RT"))
    }

    private fun nativeBytes(count: Int): JSONArray = JSONArray().apply { repeat(count) { put(255) } }

    private fun validNativeConfig(): JSONObject =
        JSONObject()
            .put("version", CONTROLLER_CONFIG_VERSION)
            .put("control_type", 1)
            .put("automap_free_flight", 1)
            .put("key_settings_joystick_d1", nativeBytes(50))
            .put("key_settings_joystick_d2", nativeBytes(56))
            .put("key_settings_keyboard_d1", nativeBytes(50))
            .put("key_settings_keyboard_d2", nativeBytes(60))
            .put(
                "thresholds",
                JSONObject()
                    .put(
                        "LS_X",
                        20,
                    ).put("LS_Y", 20)
                    .put("RS_X", 20)
                    .put("RS_Y", 20)
                    .put("LT", 20)
                    .put("RT", 20),
            )

    @Test
    fun nativeConfigValidationRequiresCompleteTypedDomains() {
        assertTrue(isNativeControllerConfigValid(validNativeConfig()))
        assertFalse(isNativeControllerConfigValid(validNativeConfig().put("key_settings_keyboard_d2", nativeBytes(50))))
        assertFalse(isNativeControllerConfigValid(validNativeConfig().put("key_settings_keyboard_d1", nativeBytes(60))))
        assertFalse(isNativeControllerConfigValid(validNativeConfig().apply { remove("key_settings_keyboard_d1") }))
        assertFalse(
            isNativeControllerConfigValid(validNativeConfig().apply { getJSONObject("thresholds").put("GAS", 96) }),
        )
        assertFalse(isNativeControllerConfigValid(validNativeConfig().put("control_type", "1")))
        assertFalse(isNativeControllerConfigValid(validNativeConfig().put("automap_free_flight", 2)))
        for (size in listOf(49, 61)) {
            assertFalse(
                isNativeControllerConfigValid(validNativeConfig().put("key_settings_keyboard_d2", nativeBytes(size))),
            )
        }
        assertFalse(isNativeControllerConfigValid(validNativeConfig().put("key_settings_joystick_d1", nativeBytes(49))))
        assertFalse(
            isNativeControllerConfigValid(validNativeConfig().apply { getJSONObject("thresholds").put("RT", 96) }),
        )
        assertFalse(
            isNativeControllerConfigValid(
                validNativeConfig().apply { getJSONArray("key_settings_joystick_d2").put(0, -1) },
            ),
        )
    }

    @Test
    fun joystickSettings_preservesD2HighButtonSlots() {
        val settings = ControllerMapping(emptyMap()).settingsBytes("d2")

        assertEquals(56, settings.size)
        assertEquals(104, settings[4].toInt() and 0xFF)
        assertEquals(127, settings[27].toInt() and 0xFF)
        assertEquals(128, settings[28].toInt() and 0xFF)
        assertEquals(129, settings[29].toInt() and 0xFF)
        assertEquals(150, settings[50].toInt() and 0xFF)
        assertEquals(152, settings[52].toInt() and 0xFF)
        assertEquals(154, settings[54].toInt() and 0xFF)
    }

    @Test
    fun joystickSettings_keepsD1ButtonBounds() {
        val settings = ControllerMapping(emptyMap()).settingsBytes("d1")

        assertEquals(50, settings.size)
        assertEquals(104, settings[4].toInt() and 0xFF)
        assertEquals(127, settings[27].toInt() and 0xFF)
        assertEquals(144, settings[44].toInt() and 0xFF)
        assertEquals(145, settings[45].toInt() and 0xFF)
    }
}
