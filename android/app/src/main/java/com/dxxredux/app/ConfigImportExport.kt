package com.dxxredux.app

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.util.Log
import com.dxxredux.app.multiplayer.HostGameDefaults
import com.dxxredux.app.multiplayer.HostGameSettings
import kotlinx.coroutines.CancellationException
import org.json.JSONObject
import java.io.File

/** Utilities for exporting and importing touch-layout and controller configs. */
object ConfigImportExport {
    private const val TAG = "ConfigImportExport"
    private const val MIME_JSON = "application/json"
    private const val COMBINED_CONFIG_VERSION = 3

    internal enum class ExportedPreferenceType(
        val displayName: String,
    ) {
        BOOLEAN("Boolean"),
        INTEGER("Integer"),
        STRING("String"),
        ;

        fun accepts(value: Any?): Boolean =
            when (this) {
                BOOLEAN -> value is Boolean
                INTEGER -> value is Int
                STRING -> value is String
            }
    }

    internal data class ExportedPreference(
        val key: String,
        val type: ExportedPreferenceType,
        val defaultValue: Any? = null,
        val storageKey: String = key,
    )

    // SharedPreferences included in config export with their declared runtime type.
    // Excludes debug/session/device-specific keys like selected_game, host_*, debug_log_*.
    internal val EXPORTED_PREFERENCES =
        listOf(
            ExportedPreference("render_resolution", ExportedPreferenceType.STRING),
            ExportedPreference("game_orientation", ExportedPreferenceType.STRING),
            ExportedPreference("music_mode", ExportedPreferenceType.STRING),
            ExportedPreference(PREF_MIDI_EDITOR_SOURCE, ExportedPreferenceType.STRING, DEFAULT_MIDI_EDITOR_SOURCE),
            // Match SoundfontStore.read defaults so untouched MIDI settings also round-trip
            ExportedPreference(
                SoundfontStore.PREF_RENDERER,
                ExportedPreferenceType.STRING,
                SoundfontStore.DEFAULT_RENDERER,
            ),
            ExportedPreference(SoundfontStore.PREF_SOUNDFONT, ExportedPreferenceType.STRING, ""),
            ExportedPreference(SoundfontStore.PREF_REVERB, ExportedPreferenceType.BOOLEAN, true),
            ExportedPreference(SoundfontStore.PREF_CHORUS, ExportedPreferenceType.BOOLEAN, true),
            ExportedPreference(SoundfontStore.PREF_EQ, ExportedPreferenceType.STRING, "{}"),
            ExportedPreference("touch_overlay_enabled", ExportedPreferenceType.BOOLEAN),
            ExportedPreference(PREF_ALLOW_ACOUSTID_WEB_LOOKUPS, ExportedPreferenceType.BOOLEAN),
            ExportedPreference(PREF_SHOW_RESUME_OFFER, ExportedPreferenceType.BOOLEAN),
            ExportedPreference(PREF_SHOW_PROGRESS_BARS, ExportedPreferenceType.BOOLEAN, true),
            ExportedPreference(PREF_SHOW_DEMO_INSTALLER_OFFER, ExportedPreferenceType.BOOLEAN),
            ExportedPreference(PREF_GUIDEBOT_HELPER_LINE, ExportedPreferenceType.BOOLEAN),
            ExportedPreference(PREF_PERSIST_GUIDEBOT_GOAL, ExportedPreferenceType.BOOLEAN),
            ExportedPreference(
                PREF_GUIDEBOT_ROUTING_MODE,
                ExportedPreferenceType.INTEGER,
                GuidebotRoutingMode.ENHANCED,
            ),
            ExportedPreference(PREF_NEAREST_PLAYER_LINE, ExportedPreferenceType.BOOLEAN),
            ExportedPreference(PREF_HEADLIGHT_OFF_BY_DEFAULT, ExportedPreferenceType.BOOLEAN),
        )

    internal val HOST_PREFERENCES =
        with(HostGameSettings()) {
            listOf(
                ExportedPreference("game", ExportedPreferenceType.STRING, game),
                ExportedPreference("mode", ExportedPreferenceType.STRING, mode),
                ExportedPreference("difficulty", ExportedPreferenceType.INTEGER, difficulty),
                ExportedPreference("level_num", ExportedPreferenceType.INTEGER, levelNum),
                ExportedPreference("max_players", ExportedPreferenceType.INTEGER, maxPlayers),
                ExportedPreference("coop_qol", ExportedPreferenceType.BOOLEAN, coopQol),
                ExportedPreference("duplicate_energy_shields", ExportedPreferenceType.BOOLEAN, duplicateEnergyShields),
                ExportedPreference("full_death_spew", ExportedPreferenceType.BOOLEAN, fullDeathSpew),
                ExportedPreference("coop_briefings", ExportedPreferenceType.BOOLEAN, coopBriefings),
                ExportedPreference("allow_secret_warps", ExportedPreferenceType.BOOLEAN, allowSecretWarps),
                ExportedPreference("player_spew_no_expire", ExportedPreferenceType.BOOLEAN, playerSpewNoExpire),
                ExportedPreference(
                    "clients_can_request_rewind",
                    ExportedPreferenceType.BOOLEAN,
                    clientsCanRequestRewind,
                ),
                ExportedPreference(
                    "restrict_noncoop_fov_to_base",
                    ExportedPreferenceType.BOOLEAN,
                    restrictNonCoopFovToBase,
                ),
                ExportedPreference("offer_mission_download", ExportedPreferenceType.BOOLEAN, offerMissionDownload),
                ExportedPreference(
                    "mission_d1",
                    ExportedPreferenceType.STRING,
                    HostGameDefaults.defaultMissionForGame("d1"),
                ),
                ExportedPreference(
                    "mission_d2",
                    ExportedPreferenceType.STRING,
                    HostGameDefaults.defaultMissionForGame("d2"),
                ),
            ).map { it.copy(storageKey = "host_${it.key}") }
        }

    internal data class DecodedPreferences(
        val values: Map<ExportedPreference, Any> = emptyMap(),
        val error: String? = null,
    )

    private val COMBINED_SECTIONS =
        setOf(
            "touch_layout_slots",
            "touch_layout",
            "controller_config_slots",
            "controller_config",
            "autoselect_d1",
            "autoselect_d2",
            "app_settings",
            "engine_prefs",
            "host_defaults",
        )

    internal fun exportPreferenceValues(
        allPrefs: Map<String, *>,
        fields: List<ExportedPreference> = EXPORTED_PREFERENCES,
    ): JSONObject {
        val json = JSONObject()
        for (pref in fields) {
            val value = allPrefs[pref.storageKey] ?: pref.defaultValue
            if (pref.type.accepts(value)) json.put(pref.key, value)
        }
        return json
    }

    internal fun decodePreferenceValues(
        json: JSONObject,
        fields: List<ExportedPreference> = EXPORTED_PREFERENCES,
    ): DecodedPreferences {
        val decoded = linkedMapOf<ExportedPreference, Any>()
        for (pref in fields) {
            if (!json.has(pref.key)) continue
            val value = json.get(pref.key)
            if (!pref.type.accepts(value)) {
                return DecodedPreferences(error = "'${pref.key}' must be ${pref.type.displayName}")
            }
            if (pref.key == PREF_GUIDEBOT_ROUTING_MODE &&
                value !in listOf(GuidebotRoutingMode.ORIGINAL, GuidebotRoutingMode.ENHANCED)
            ) {
                return DecodedPreferences(error = "'${pref.key}' must be Original (0) or Enhanced (1)")
            }
            if (pref.key == SoundfontStore.PREF_EQ &&
                runCatching { MusicEq.decodeProfiles(value as String) }.isFailure
            ) {
                return DecodedPreferences(error = "Unknown music EQ preset")
            }
            if (pref.key == SoundfontStore.PREF_RENDERER && value !in SoundfontStore.RENDERERS) {
                return DecodedPreferences(error = "Unknown MIDI renderer")
            }
            if (pref.key == SoundfontStore.PREF_SOUNDFONT && value != "" &&
                !(value as String).matches(Regex("[0-9a-f]{64}"))
            ) {
                return DecodedPreferences(error = "Invalid soundfont identity")
            }
            decoded[pref] = value
        }
        return DecodedPreferences(values = decoded)
    }

    private fun exactInt(
        json: JSONObject,
        key: String,
    ): Int? = json.opt(key) as? Int

    private fun validateSlotArray(
        json: JSONObject,
        arrayKey: String,
        activeKey: String,
        valueKey: String,
        validateValue: (JSONObject) -> Boolean,
    ): String? {
        val slots = json.opt(arrayKey) as? org.json.JSONArray ?: return "$arrayKey must be an array"
        if (slots.length() == 0) return "$arrayKey must not be empty"
        for (index in 0 until slots.length()) {
            val slot = slots.opt(index) as? JSONObject ?: return "$arrayKey[$index] must be an object"
            if (slot.has("name") && slot.opt("name") !is String) return "$arrayKey[$index].name must be a string"
            val value = slot.opt(valueKey) as? JSONObject ?: return "$arrayKey[$index].$valueKey must be an object"
            if (!validateValue(value)) return "$arrayKey[$index].$valueKey is invalid"
        }
        val active = exactInt(json, activeKey) ?: return "$activeKey must be an integer"
        if (active !in 0 until slots.length()) return "$activeKey is outside $arrayKey"
        return null
    }

    internal fun validateCombinedConfig(json: JSONObject): String? {
        if (json.opt("type") != "combined_config") return "type must be combined_config"
        if (exactInt(json, "version") != COMBINED_CONFIG_VERSION) {
            return "version must be $COMBINED_CONFIG_VERSION"
        }
        if (COMBINED_SECTIONS.none(json::has)) return "no recognizable sections"
        if (json.has("touch_layout_slots") && json.has("touch_layout")) {
            return "touch layout must use either slots or a single layout"
        }
        if (json.has("controller_config_slots") && json.has("controller_config")) {
            return "controller config must use either slots or a single config"
        }
        if (json.has("touch_layout_slots")) {
            validateSlotArray(
                json,
                "touch_layout_slots",
                "active_touch_layout_slot",
                "layout",
            ) {
                HumanReadableConfig.humanJsonToTouchLayout(it).let { result ->
                    result.value != null &&
                        result.warnings.isEmpty()
                }
            }?.let { return it }
        } else if (json.has("touch_layout")) {
            val layout = json.opt("touch_layout") as? JSONObject ?: return "touch_layout must be an object"
            val parsed = HumanReadableConfig.humanJsonToTouchLayout(layout)
            if (parsed.value == null || parsed.warnings.isNotEmpty()) return "touch_layout is invalid"
        }
        if (json.has("controller_config_slots")) {
            validateSlotArray(
                json,
                "controller_config_slots",
                "active_controller_config_slot",
                "config",
            ) {
                HumanReadableConfig.humanJsonToControllerConfig(it).let { result ->
                    result.value != null && result.warnings.isEmpty()
                }
            }?.let { return it }
        } else if (json.has("controller_config")) {
            val config = json.opt("controller_config") as? JSONObject ?: return "controller_config must be an object"
            val parsed = HumanReadableConfig.humanJsonToControllerConfig(config)
            if (parsed.value == null || parsed.warnings.isNotEmpty()) return "controller_config is invalid"
        }
        for (game in listOf("d1", "d2")) {
            val key = "autoselect_$game"
            if (!json.has(key)) continue
            val values = json.opt(key) as? org.json.JSONArray ?: return "$key must be an array"
            for (index in 0 until values.length()) {
                if (values.opt(index) !is Int) return "$key[$index] must be an integer"
            }
        }
        if (json.has("app_settings")) {
            val settings = json.opt("app_settings") as? JSONObject ?: return "app_settings must be an object"
            decodePreferenceValues(settings).error?.let { return it }
            if (settings.has("render_resolution")) {
                val resolution =
                    settings.opt("render_resolution") as? String
                        ?: return "app_settings.render_resolution must be a string"
                if (parseSupportedAndroidRenderResolution(resolution) == null) {
                    return "app_settings.render_resolution is unsupported"
                }
            }
            if (settings.has("descent_cfg")) {
                val cfg = settings.opt("descent_cfg") as? JSONObject ?: return "descent_cfg must be an object"
                for (key in EXPORTED_CFG_KEYS) {
                    if (cfg.has(key) && cfg.opt(key) !is String) return "descent_cfg.$key must be a string"
                }
            }
        }
        if (json.has("engine_prefs")) {
            val prefs = json.opt("engine_prefs") as? JSONObject ?: return "engine_prefs must be an object"
            for (game in listOf("d1", "d2")) {
                if (!prefs.has(game)) continue
                val gamePrefs = prefs.opt(game) as? JSONObject ?: return "engine_prefs.$game must be an object"
                val cockpit =
                    exactInt(gamePrefs, "cockpit_mode") ?: return "engine_prefs.$game.cockpit_mode must be an integer"
                if (cockpit !in setOf(0, 2, 3)) return "engine_prefs.$game.cockpit_mode is invalid"
                for (key in listOf(
                    "auto_leveling",
                    "show_robot_hostage_counts",
                    "show_boss_health_bar",
                    "map_cheats_accessible",
                    "headlight_active_default",
                    "original_homing",
                )) {
                    if (gamePrefs.has(key) &&
                        gamePrefs.opt(key) !is Boolean
                    ) {
                        return "engine_prefs.$game.$key must be Boolean"
                    }
                }
                if (!gamePrefs.has("auto_leveling")) return "engine_prefs.$game.auto_leveling is required"
            }
        }
        if (json.has("host_defaults")) {
            val defaults = json.opt("host_defaults") as? JSONObject ?: return "host_defaults must be an object"
            decodePreferenceValues(defaults, HOST_PREFERENCES).error?.let { return "host_defaults: $it" }
        }
        return null
    }

    // descent.cfg keys managed through the launcher UI
    private val EXPORTED_CFG_KEYS =
        listOf(
            "TexFilt",
            "ColorDepth",
            "MsaaLevel",
            "AnisoLevel",
            "MenuTexFilt",
            "HudTexFilt",
            "MainViewFov",
            "CornerTextInset",
            "ClassicDepth",
            "MovieTexFilt",
        )

    // ── Export ───────────────────────────────────────────────────────────────

    /** Export current touch layout as human-readable JSON via share sheet. */
    fun exportTouchLayout(context: Context): Boolean {
        val layout = TouchLayoutSlotRepository.load(context).activeSlot.value
        val json = HumanReadableConfig.touchLayoutToHumanJson(layout)
        return shareJson(context, json, "touch_layout.json", "Share Touch Layout")
    }

    /** Export current controller config as human-readable JSON via share sheet. */
    fun exportControllerConfig(context: Context): Boolean {
        val config = ControllerConfigSlotRepository.load(context).activeSlot.value
        val json = HumanReadableConfig.controllerConfigToHumanJson(config)
        return shareJson(context, json, "controller_config.json", "Share Controller Config")
    }

    /** Export both configs as a combined JSON via share sheet. */
    fun exportAll(context: Context): Boolean {
        val combined = JSONObject()
        combined.put("type", "combined_config")
        combined.put("version", COMBINED_CONFIG_VERSION)

        val touchSlots = TouchLayoutSlotRepository.load(context)
        combined.put("touch_layout_slots", TouchLayoutSlotRepository.toExportJsonArray(touchSlots))
        combined.put("active_touch_layout_slot", touchSlots.safeActiveIndex)

        val controllerSlots = ControllerConfigSlotRepository.load(context)
        combined.put("controller_config_slots", ControllerConfigSlotRepository.toExportJsonArray(controllerSlots))
        combined.put("active_controller_config_slot", controllerSlots.safeActiveIndex)

        // Autoselect weapon ordering for both games
        val filesDir = context.filesDir.absolutePath
        for (game in listOf("d1", "d2")) {
            try {
                val data = NativeAutoselectPatcher.readAutoselect(game, filesDir)
                if (data.isNotEmpty()) {
                    val arr = org.json.JSONArray()
                    for (v in data) arr.put(v)
                    combined.put("autoselect_$game", arr)
                }
            } catch (_: Exception) {
                // Native lib may not be loaded in all contexts; skip quietly
            }
        }

        // App settings: SharedPreferences + descent.cfg graphics keys
        val prefs = context.getSharedPreferences("dxx_prefs", Context.MODE_PRIVATE)
        val appSettings = exportPreferenceValues(prefs.all)
        val cfgObj = JSONObject(readConfigValues(context.filesDir, EXPORTED_CFG_KEYS))
        if (cfgObj.length() > 0) appSettings.put("descent_cfg", cfgObj)
        if (appSettings.length() > 0) combined.put("app_settings", appSettings)

        val enginePrefs = exportEnginePrefs(context.filesDir)
        if (enginePrefs.length() > 0) combined.put("engine_prefs", enginePrefs)

        combined.put("host_defaults", exportPreferenceValues(prefs.all, HOST_PREFERENCES))

        return shareJson(context, combined, "dxx_revival_config.json", "Share Config")
    }

    // ── Import ──────────────────────────────────────────────────────────────

    /**
     * Import a config from a content:// URI. Returns a human-readable summary
     * of what was imported, or an error message.
     */
    internal suspend fun prepareFromUri(
        context: Context,
        uri: Uri,
    ): ConfigImportPreparation =
        onConfigImportWorker {
            val size = ImportStorageGuard.queryUriSizeBytes(context.contentResolver, uri)
            if (size != null && size > MAX_CONFIG_IMPORT_BYTES) {
                return@onConfigImportWorker ConfigImportPreparation.Error(
                    "Error: configuration file exceeds $MAX_CONFIG_IMPORT_BYTES bytes",
                )
            }
            try {
                context.contentResolver
                    .openInputStream(uri)
                    ?.use(::prepareConfigImport)
                    ?: ConfigImportPreparation.Error("Error: could not open file")
            } catch (e: Exception) {
                Log.e(TAG, "Failed to read import file", e)
                ConfigImportPreparation.Error("Error: ${e.message}")
            }
        }

    suspend fun importFromUri(
        context: Context,
        uri: Uri,
    ): String =
        when (val preparation = prepareFromUri(context, uri)) {
            is ConfigImportPreparation.Error -> preparation.message
            is ConfigImportPreparation.Ready -> importPrepared(context, preparation.config)
        }

    internal suspend fun importPrepared(
        context: Context,
        prepared: PreparedConfigImport,
    ): String =
        onConfigImportWorker {
            when (prepared.type) {
                "touch_layout" -> importTouchLayout(context, prepared.json)
                "controller_config" -> importControllerConfig(context, prepared.json)
                "combined_config" -> importCombined(context, prepared.json)
                else -> "Error: unrecognized config type"
            }
        }

    private fun importTouchLayout(
        context: Context,
        json: JSONObject,
    ): String {
        val result = HumanReadableConfig.humanJsonToTouchLayout(json)
        if (result.value == null) {
            val msg = result.warnings.joinToString("; ")
            return "Touch layout import failed: $msg"
        }
        TouchLayoutSlotRepository.saveActive(context, result.value)
        val warnings =
            if (result.warnings.isNotEmpty()) {
                "\nWarnings: ${result.warnings.joinToString("; ")}"
            } else {
                ""
            }
        return "Touch layout imported successfully.$warnings"
    }

    private fun importControllerConfig(
        context: Context,
        json: JSONObject,
    ): String {
        val result = HumanReadableConfig.humanJsonToControllerConfig(json)
        if (result.value == null) {
            val msg = result.warnings.joinToString("; ")
            return "Controller config import failed: $msg"
        }
        ControllerConfigSlotRepository.saveActive(context, result.value)
        val warnings =
            if (result.warnings.isNotEmpty()) {
                "\nWarnings: ${result.warnings.joinToString("; ")}"
            } else {
                ""
            }
        return "Controller config imported successfully.$warnings"
    }

    private fun importCombined(
        context: Context,
        json: JSONObject,
    ): String {
        validateCombinedConfig(json)?.let { return "Combined config import failed: $it" }
        val orders = mutableMapOf<String, Pair<IntArray, IntArray>>()
        for (game in listOf("d1", "d2")) {
            val key = "autoselect_$game"
            if (!json.has(key)) continue
            val values = json.getJSONArray(key)
            val primary =
                NativeAutoselectPatcher
                    .parseWeaponEntries(
                        NativeAutoselectPatcher.getPrimaryWeaponEntries(game),
                    ).keys
            val secondary =
                NativeAutoselectPatcher
                    .parseWeaponEntries(
                        NativeAutoselectPatcher.getSecondaryWeaponEntries(game),
                    ).keys
            if (values.length() != primary.size + secondary.size) {
                return "Combined config import failed: $key has an invalid entry count"
            }
            val primaryValues = (0 until primary.size).map(values::getInt)
            val secondaryValues = (primary.size until values.length()).map(values::getInt)
            if (primaryValues.toSet() != primary || secondaryValues.toSet() != secondary) {
                return "Combined config import failed: $key is not a weapon-order permutation"
            }
            orders[game] = primaryValues.toIntArray() to secondaryValues.toIntArray()
        }
        return runCombinedImportTransaction(context, json) {
            val results = mutableListOf<String>()
            if (json.has("touch_layout_slots")) {
                val imported =
                    TouchLayoutSlotRepository.fromExportJsonArray(
                        json.getJSONArray("touch_layout_slots"),
                        json.optInt("active_touch_layout_slot", 0),
                    )
                checkNotNull(imported) { "Invalid touch layout slots" }
                val saved = TouchLayoutSlotRepository.replaceSlots(context, imported)
                results.add("Touch layout slots: imported ${saved.slots.size} slot(s)")
            } else if (json.has("touch_layout")) {
                results.add(importTouchLayout(context, json.getJSONObject("touch_layout")))
            }
            if (json.has("controller_config_slots")) {
                val imported =
                    ControllerConfigSlotRepository.fromExportJsonArray(
                        json.getJSONArray("controller_config_slots"),
                        json.optInt("active_controller_config_slot", 0),
                    )
                checkNotNull(imported) { "Invalid controller config slots" }
                val saved = ControllerConfigSlotRepository.replaceSlots(context, imported)
                results.add("Controller config slots: imported ${saved.slots.size} slot(s)")
            } else if (json.has("controller_config")) {
                results.add(importControllerConfig(context, json.getJSONObject("controller_config")))
            }
            for ((game, order) in orders) {
                val (primary, secondary) = order
                val count =
                    NativeAutoselectPatcher.writeAutoselect(
                        game,
                        context.filesDir.absolutePath,
                        primary,
                        secondary,
                    )
                check(count >= 0) { "Could not apply autoselect settings for $game" }
                results.add("Autoselect ($game): patched $count file(s)")
            }
            if (json.has("engine_prefs")) {
                results.add(importEnginePrefs(context, json.getJSONObject("engine_prefs")))
            }
            if (json.has("host_defaults")) {
                results.add(importHostDefaults(context, json.getJSONObject("host_defaults")))
            }
            if (json.has("app_settings")) {
                results.add(importAppSettings(context, json.getJSONObject("app_settings")))
            }
            results.joinToString("\n")
        }
    }

    private fun runCombinedImportTransaction(
        context: Context,
        json: JSONObject,
        import: () -> String,
    ): String =
        AtomicFilePublication.transaction {
            val settings = json.optJSONObject("app_settings")
            val writesConfig = settings != null && (settings.has("descent_cfg") || settings.has("render_resolution"))
            // Keep the game process out until the journal and its config files agree again
            try {
                val lock = if (writesConfig) GraphicsConfigSerialization.nativeLock?.invoke(context.filesDir) else null
                lock.use {
                    val backup = ImportBackup(context, json, writesConfig)
                    try {
                        import()
                    } catch (failure: Throwable) {
                        backup.restore(failure)
                        throw failure
                    }
                }
            } catch (failure: Exception) {
                if (failure is CancellationException) throw failure
                val reason = failure.message ?: failure.javaClass.simpleName
                if (failure.suppressed.isNotEmpty()) {
                    Log.e(TAG, "Config import rollback was incomplete", failure)
                    "Combined config import failed: $reason. Some changes could not be restored."
                } else {
                    "Combined config import failed: $reason"
                }
            }
        }

    private class ImportBackup(
        context: Context,
        json: JSONObject,
        writesConfig: Boolean,
    ) {
        private val prefs = context.getSharedPreferences("dxx_prefs", Context.MODE_PRIVATE)
        private val preferenceValues =
            buildMap {
                val all = prefs.all
                for ((section, fields) in listOf(
                    "app_settings" to EXPORTED_PREFERENCES,
                    "host_defaults" to HOST_PREFERENCES,
                )) {
                    val settings = json.optJSONObject(section) ?: continue
                    for (field in fields) {
                        if (settings.has(field.key)) put(field.storageKey, all[field.storageKey])
                    }
                }
            }

        private val root = context.filesDir
        private val hasControllers = json.has("controller_config_slots") || json.has("controller_config")
        private val files =
            buildList {
                if (json.has("touch_layout_slots") || json.has("touch_layout")) {
                    add(TouchLayoutSlotRepository.slotsFile(root))
                    add(TouchLayoutSlotRepository.activeFile(root))
                }
                if (hasControllers) {
                    add(ControllerConfigSlotRepository.slotsFile(root))
                    add(ControllerConfigSlotRepository.activeFile(root))
                }
                if (writesConfig) {
                    addAll(descentConfigFiles(root))
                    // graphics_safety_store.cpp retries a pending write on the next launch
                    add(File(root, "graphics_safety.json"))
                }
            }
        private val originals = files.filter(File::isFile).associateWith(File::readBytes)
        private val missing = files.filterNot(File::exists)
        private val pilots =
            if (hasControllers || json.has("autoselect_d1") || json.has("autoselect_d2") || json.has("engine_prefs")) {
                PilotPreferenceSnapshot(root)
            } else {
                null
            }

        fun restore(failure: Throwable) {
            // Restore independent groups even if another group cannot be restored
            fun attempt(block: () -> Unit) {
                try {
                    block()
                } catch (rollback: Throwable) {
                    failure.addSuppressed(rollback)
                }
            }
            attempt { pilots?.restore() }
            attempt { AtomicFilePublication.writeBytesBatch(originals.entries.map { it.key to it.value }) }
            for (file in missing) {
                if (file.isFile) attempt { check(file.delete()) { "Could not remove $file" } }
            }
            if (preferenceValues.isNotEmpty()) attempt(::restorePreferences)
        }

        private fun restorePreferences() {
            val editor = prefs.edit()
            for ((key, value) in preferenceValues) {
                when (value) {
                    is Boolean -> editor.putBoolean(key, value)
                    is Int -> editor.putInt(key, value)
                    is Long -> editor.putLong(key, value)
                    is Float -> editor.putFloat(key, value)
                    is String -> editor.putString(key, value)
                    is Set<*> -> editor.putStringSet(key, value.filterIsInstance<String>().toSet())
                    null -> editor.remove(key)
                }
            }
            check(editor.commit()) { "Could not restore preferences after failed combined import" }
        }
    }

    private fun applyPreferences(
        context: Context,
        decoded: DecodedPreferences,
    ): Int {
        check(decoded.error == null) { decoded.error.orEmpty() }
        val editor = context.getSharedPreferences("dxx_prefs", Context.MODE_PRIVATE).edit()
        for ((pref, value) in decoded.values) {
            when (pref.type) {
                ExportedPreferenceType.BOOLEAN -> editor.putBoolean(pref.storageKey, value as Boolean)
                ExportedPreferenceType.INTEGER -> editor.putInt(pref.storageKey, value as Int)
                ExportedPreferenceType.STRING -> editor.putString(pref.storageKey, value as String)
            }
        }
        check(editor.commit()) { "Could not persist imported settings" }
        return decoded.values.size
    }

    private fun importAppSettings(
        context: Context,
        json: JSONObject,
    ): String {
        var count = applyPreferences(context, decodePreferenceValues(json))

        val pairs = mutableListOf<Pair<String, String>>()
        json.optJSONObject("descent_cfg")?.let { cfg ->
            for (key in EXPORTED_CFG_KEYS) {
                if (!cfg.has(key)) continue
                val pair = key to cfg.getString(key)
                if (key == "MovieTexFilt") {
                    updateConfigFilesForGame(context.filesDir, "d2", listOf(pair))
                } else {
                    pairs.add(pair)
                }
                count++
            }
        }
        // Resolution is a preference even when there is no descent_cfg section
        if (json.has("render_resolution")) {
            val (width, height) =
                checkNotNull(
                    parseSupportedAndroidRenderResolution(json.getString("render_resolution")),
                )
            pairs.add("ResolutionX" to width.toString())
            pairs.add("ResolutionY" to height.toString())
        }
        if (pairs.isNotEmpty()) updateAllConfigFiles(context.filesDir, pairs)
        return "App settings: imported $count setting(s)"
    }

    private fun exportEnginePrefs(filesDir: File): JSONObject {
        val json = JSONObject()
        for (game in listOf("d1", "d2")) {
            try {
                val prefs = NativePilotPreferences.readEnginePrefs(game, filesDir.absolutePath)
                if (!prefs.hasPilotFile) continue
                val homingPrefs = NativePilotPreferences.readOriginalHomingPrefs(game, filesDir.absolutePath)
                json.put(
                    game,
                    JSONObject().apply {
                        put("cockpit_mode", prefs.cockpitMode)
                        put("auto_leveling", prefs.autoLeveling)
                        put("show_robot_hostage_counts", prefs.showRobotHostageCounts)
                        put("show_boss_health_bar", prefs.showBossHealthBar)
                        put("map_cheats_accessible", prefs.mapCheatsAccessible)
                        put("headlight_active_default", prefs.headlightActiveDefault)
                        put("original_homing", homingPrefs.enabled)
                    },
                )
            } catch (_: Exception) {
                // Native libs are not always available in every context.
            }
        }
        return json
    }

    private fun importEnginePrefs(
        context: Context,
        json: JSONObject,
    ): String {
        val results = mutableListOf<String>()
        for (game in listOf("d1", "d2")) {
            val obj = json.optJSONObject(game) ?: continue
            val count =
                NativePilotPreferences.writeEnginePrefs(
                    game,
                    context.filesDir.absolutePath,
                    obj.getInt("cockpit_mode"),
                    obj.getBoolean("auto_leveling"),
                    obj.optBoolean("show_robot_hostage_counts", false),
                    obj.optBoolean("show_boss_health_bar", true),
                    obj.optBoolean("map_cheats_accessible", true),
                    obj.optBoolean("headlight_active_default", false),
                    originalHoming = if (obj.has("original_homing")) obj.getBoolean("original_homing") else null,
                )
            check(count >= 0) { "Could not save engine settings for $game" }
            results.add(
                if (count > 0) {
                    "Engine prefs ($game): patched $count file(s)"
                } else {
                    "Engine prefs ($game): no pilot files found"
                },
            )
        }
        return if (results.isNotEmpty()) results.joinToString("\n") else "Engine prefs: no recognized settings"
    }

    private fun importHostDefaults(
        context: Context,
        json: JSONObject,
    ): String {
        val count = applyPreferences(context, decodePreferenceValues(json, HOST_PREFERENCES))
        return "Host defaults: imported $count setting(s)"
    }

    // ── Helpers ─────────────────────────────────────────────────────────────

    private fun shareJson(
        context: Context,
        json: JSONObject,
        filename: String,
        chooserTitle: String,
    ): Boolean =
        try {
            val uri =
                FileProviderGrantStore.writeUtf8(
                    context,
                    FileProviderGrantStore.CONFIG_EXPORTS,
                    filename,
                    json.toString(2),
                )
            val intent =
                Intent(Intent.ACTION_SEND).apply {
                    type = MIME_JSON
                    putExtra(Intent.EXTRA_STREAM, uri)
                    attachReadGrant(uri)
                }
            val chooser = Intent.createChooser(intent, chooserTitle)
            chooser.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            context.startActivity(chooser)
            true
        } catch (e: Exception) {
            Log.e(TAG, "Share failed", e)
            false
        }
}
