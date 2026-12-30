package com.dxxredux.app

import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ConfigImportExportPreferenceTest {
    private fun validationError(json: JSONObject): String? =
        try {
            ConfigImportExport.prepareCombinedConfig(json)
            null
        } catch (error: IllegalArgumentException) {
            error.message
        }

    private fun minimalCombinedConfig(): JSONObject =
        JSONObject()
            .put("type", "combined_config")
            .put("version", 3)
            .put("host_defaults", JSONObject().put("game", "d2"))

    @Test
    fun untouchedMidiDefaultsAreExplicitInExports() {
        val json = ConfigImportExport.exportPreferenceValues(emptyMap<String, Any>())
        assertEquals(SoundfontStore.DEFAULT_RENDERER, json.getString(SoundfontStore.PREF_RENDERER))
        assertEquals("", json.getString(SoundfontStore.PREF_SOUNDFONT))
        assertTrue(json.getBoolean(SoundfontStore.PREF_REVERB))
        assertTrue(json.getBoolean(SoundfontStore.PREF_CHORUS))
        assertEquals("{}", json.getString(SoundfontStore.PREF_EQ))
        assertEquals("d1-builtin", json.getString(PREF_MIDI_EDITOR_SOURCE))
        val decoded = ConfigImportExport.decodePreferenceValues(json)
        assertNull(decoded.error)
        assertEquals(GuidebotRoutingMode.ENHANCED, json.getInt(PREF_GUIDEBOT_ROUTING_MODE))
        assertTrue(json.getBoolean(PREF_SHOW_PROGRESS_BARS))
        assertEquals(8, decoded.values.size)
    }

    @Test
    fun midiEffectsExportAndImportIndependently() {
        for (reverb in listOf(false, true)) {
            for (chorus in listOf(false, true)) {
                val source = mapOf(SoundfontStore.PREF_REVERB to reverb, SoundfontStore.PREF_CHORUS to chorus)
                val json = ConfigImportExport.exportPreferenceValues(source)
                val decoded = ConfigImportExport.decodePreferenceValues(json)
                assertNull(decoded.error)
                val restored = decoded.values.mapKeys { it.key.key }
                assertEquals(reverb, restored[SoundfontStore.PREF_REVERB])
                assertEquals(chorus, restored[SoundfontStore.PREF_CHORUS])
            }
        }
    }

    @Test
    fun exportedPreferencesRoundTripWithDeclaredTypes() {
        for (booleanValue in listOf(false, true)) {
            val source =
                ConfigImportExport.EXPORTED_PREFERENCES.associate { pref ->
                    pref.key to
                        when (pref.type) {
                            ConfigImportExport.ExportedPreferenceType.BOOLEAN -> {
                                booleanValue
                            }

                            ConfigImportExport.ExportedPreferenceType.INTEGER -> {
                                if (booleanValue) 1 else 0
                            }

                            ConfigImportExport.ExportedPreferenceType.STRING -> {
                                when (pref.key) {
                                    SoundfontStore.PREF_RENDERER -> {
                                        "ymfm"
                                    }

                                    SoundfontStore.PREF_SOUNDFONT -> {
                                        "a".repeat(64)
                                    }

                                    SoundfontStore.PREF_EQ -> {
                                        MusicEq.encodeProfiles(
                                            mapOf(MusicEq.BUNDLED to MusicEq.BROAD),
                                        )
                                    }

                                    else -> {
                                        "value-${pref.key}"
                                    }
                                }
                            }
                        }
                }

            val json = ConfigImportExport.exportPreferenceValues(source)
            val decoded = ConfigImportExport.decodePreferenceValues(json)

            assertNull(decoded.error)
            assertEquals(source, decoded.values.mapKeys { it.key.key })
            for (pref in ConfigImportExport.EXPORTED_PREFERENCES) {
                when (pref.type) {
                    ConfigImportExport.ExportedPreferenceType.INTEGER -> {
                        assertTrue(json.get(pref.key) is Int)
                    }

                    ConfigImportExport.ExportedPreferenceType.BOOLEAN -> {
                        assertTrue(json.get(pref.key) is Boolean)
                    }

                    ConfigImportExport.ExportedPreferenceType.STRING -> {
                        assertTrue(json.get(pref.key) is String)
                    }
                }
            }
        }
    }

    @Test
    fun acoustIdAndHeadlightPreferencesAreDeclaredBooleans() {
        val booleanKeys =
            ConfigImportExport.EXPORTED_PREFERENCES
                .filter { it.type == ConfigImportExport.ExportedPreferenceType.BOOLEAN }
                .map { it.key }
                .toSet()

        assertTrue(PREF_ALLOW_ACOUSTID_WEB_LOOKUPS in booleanKeys)
        assertTrue(PREF_HEADLIGHT_OFF_BY_DEFAULT in booleanKeys)
    }

    @Test
    fun absentPreferencesProduceAnEmptyValidatedImport() {
        val decoded = ConfigImportExport.decodePreferenceValues(JSONObject())

        assertNull(decoded.error)
        assertTrue(decoded.values.isEmpty())
    }

    @Test
    fun wrongJsonTypeReturnsFieldErrorBeforePublishingValues() {
        for (pref in ConfigImportExport.EXPORTED_PREFERENCES) {
            val wrongValues =
                when (pref.type) {
                    ConfigImportExport.ExportedPreferenceType.INTEGER -> {
                        listOf("0", true, 0.5, -1, 2, JSONObject(), JSONArray(), JSONObject.NULL)
                    }

                    ConfigImportExport.ExportedPreferenceType.BOOLEAN -> {
                        listOf("true", 1, JSONObject(), JSONArray(), JSONObject.NULL)
                    }

                    ConfigImportExport.ExportedPreferenceType.STRING -> {
                        listOf(true, 1, JSONObject(), JSONArray(), JSONObject.NULL)
                    }
                }
            for (wrongValue in wrongValues) {
                val decoded =
                    ConfigImportExport.decodePreferenceValues(
                        JSONObject().put(pref.key, wrongValue),
                    )

                assertTrue(decoded.error?.contains(pref.key) == true)
                assertFalse(decoded.values.isNotEmpty())
            }
        }
    }

    @Test
    fun combinedConfigRequiresSupportedVersionAndTypedSections() {
        assertNull(validationError(minimalCombinedConfig()))
        for (version in listOf(null, 2, 4, "3")) {
            val json = minimalCombinedConfig()
            if (version == null) json.remove("version") else json.put("version", version)
            assertTrue(validationError(json)?.contains("version") == true)
        }
        for (json in listOf(
            minimalCombinedConfig().put("touch_layout_slots", JSONObject()),
            minimalCombinedConfig().put("controller_config_slots", JSONObject()),
            minimalCombinedConfig().put("host_defaults", JSONArray()),
        )) {
            assertTrue(validationError(json) != null)
        }
    }

    @Test
    fun controllerSlotErrorsIdentifyTheSlotAndField() {
        val config = HumanReadableConfig.controllerConfigToHumanJson(ControllerConfigState())
        val broken = JSONObject().put("bindings", JSONObject()).put("inverts", "RT")
        val slots =
            JSONArray()
                .put(JSONObject().put("config", config))
                .put(JSONObject().put("config", broken))
        val json =
            minimalCombinedConfig()
                .put("controller_config_slots", slots)
                .put("active_controller_config_slot", 0)

        val error = validationError(json)
        assertTrue(error, error != null && "controller_config_slots[1].config" in error && "inverts" in error)
        slots.remove(1)
        assertNull(validationError(json))
        json.put("active_controller_config_slot", "0")
        assertTrue(validationError(json)?.contains("active_controller_config_slot") == true)
    }

    @Test
    fun combinedConfigRejectsWrongPreferenceAndHostFieldTypes() {
        val preference =
            minimalCombinedConfig().put("app_settings", JSONObject().put("touch_overlay_enabled", "true"))
        val host = minimalCombinedConfig().put("host_defaults", JSONObject().put("max_players", "4"))
        assertTrue(validationError(preference)?.contains("touch_overlay_enabled") == true)
        assertTrue(validationError(host)?.contains("max_players") == true)
    }

    @Test
    fun hostDefaultsUseTheirStoredNamesAndRoundTripEveryDeclaredType() {
        val fields = ConfigImportExport.HOST_PREFERENCES
        val defaults = ConfigImportExport.exportPreferenceValues(emptyMap<String, Any>(), fields)
        assertTrue(defaults.getBoolean("offer_mission_download"))
        assertFalse(defaults.getBoolean("restrict_noncoop_fov_to_base"))
        assertEquals("d2", defaults.getString("game"))
        assertEquals("coop", defaults.getString("mode"))
        assertEquals("", defaults.getString("mission_d1"))
        assertEquals("d2", defaults.getString("mission_d2"))
        val stored =
            fields.associate { field ->
                val value =
                    when (val default = defaults.get(field.key)) {
                        is Boolean -> !default
                        is Int -> default + 1
                        else -> "custom"
                    }
                "host_${field.key}" to value
            }
        val exported = ConfigImportExport.exportPreferenceValues(stored, fields)
        val decoded = ConfigImportExport.decodePreferenceValues(exported, fields)
        assertNull(decoded.error)
        assertEquals(stored, decoded.values.mapKeys { it.key.storageKey })
        assertFalse(ConfigImportExport.exportPreferenceValues(stored).has("host_game"))
    }
}
