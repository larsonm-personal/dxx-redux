package com.dxxredux.app

import android.content.Context
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

internal data class ControllerConfigState(
    val bindings: Map<String, String> = emptyMap(),
    val inverts: Set<String> = emptySet(),
    val thresholds: Map<String, Int> = defaultThresholds(),
    val axisResponses: Map<String, ControllerAxisResponse> = defaultControllerAxisResponses(bindings),
)

internal fun readActiveControllerConfig(context: Context): ControllerConfigState? {
    val file = ControllerConfigSlotRepository.activeFile(context.filesDir)
    if (!file.exists()) return null
    return try {
        HumanReadableConfig.humanJsonToControllerConfig(JSONObject(file.readText())).value
    } catch (_: Exception) {
        null
    }
}

internal fun loadDefaultControllerConfig(context: Context): ControllerConfigState =
    try {
        val json =
            JSONObject(
                context.assets.open("configs/controller/default.json").bufferedReader().use { reader ->
                    reader.readText()
                },
            )
        val parsed = HumanReadableConfig.humanJsonToControllerConfig(json)
        parsed.warnings.forEach { android.util.Log.w("ControllerConfig", it) }
        parsed.value ?: ControllerConfigState()
    } catch (exception: Exception) {
        android.util.Log.e("ControllerConfig", "Failed to load default controller config", exception)
        ControllerConfigState()
    }

internal const val D1_JOY_SETTINGS_SIZE = 50
internal const val D2_JOY_SETTINGS_SIZE = 56
private const val D1_KEY_SETTINGS_SIZE = 50
private const val D2_KEY_SETTINGS_SIZE = 60

// Bump when the generated control tables change to rebuild them from the active bindings
// Keep synchronized with android_gamepad_config.cpp
internal const val CONTROLLER_CONFIG_VERSION = 7

internal fun isNativeControllerConfigValid(json: JSONObject): Boolean {
    fun exactInt(value: Any?): Int? =
        when (value) {
            is Int -> value
            is Long -> value.takeIf { it in Int.MIN_VALUE..Int.MAX_VALUE }?.toInt()
            else -> null
        }

    fun byteArray(
        name: String,
        size: Int,
    ): Boolean {
        val array = json.optJSONArray(name) ?: return false
        if (array.length() != size) return false
        return (0 until array.length()).all { index ->
            exactInt(array.opt(index))?.let { it in 0..255 } == true
        }
    }

    if (exactInt(json.opt("version")) != CONTROLLER_CONFIG_VERSION) return false
    if (exactInt(json.opt("control_type"))?.let { it in 0..3 } != true) return false
    if (exactInt(json.opt("automap_free_flight"))?.let { it in 0..1 } != true) return false
    if (!byteArray("key_settings_joystick_d1", D1_JOY_SETTINGS_SIZE)) return false
    if (!byteArray("key_settings_joystick_d2", D2_JOY_SETTINGS_SIZE)) return false
    if (!byteArray("key_settings_keyboard_d1", D1_KEY_SETTINGS_SIZE)) return false
    if (!byteArray("key_settings_keyboard_d2", D2_KEY_SETTINGS_SIZE)) return false
    val thresholds = json.optJSONObject("thresholds") ?: return false

    fun validThreshold(axis: String) = exactInt(thresholds.opt(axis))?.let { it in 0..95 } == true
    return listOf("LS_X", "LS_Y", "RS_X", "RS_Y", "LT", "RT").all(::validThreshold) &&
        listOf("BRAKE", "GAS").all { !thresholds.has(it) || validThreshold(it) }
}

internal fun buildNativeControllerConfig(config: ControllerConfigState): JSONObject {
    // Keep the editable fields identical to the slot. Only the engine needs byte tables
    val json = HumanReadableConfig.controllerConfigToHumanJson(config)
    json.remove("type")
    json.put("version", CONTROLLER_CONFIG_VERSION)
    json.put("control_type", 1)
    json.put("automap_free_flight", 1)
    val mapping = ControllerMapping(config.bindings, config.inverts)

    fun ByteArray.unsignedBytes() = JSONArray(map { it.toInt() and 0xff })
    for (game in listOf("d1", "d2")) {
        val settings = mapping.joystickSettings(game)
        val joy =
            NativePilotPatcher.nativeBuildJoySettings(
                settings.keys.toIntArray(),
                settings.values.toIntArray(),
                game,
            )
        val keyboard = NativePilotPatcher.nativeBuildKbSettings(intArrayOf(), intArrayOf(), game)
        json.put("key_settings_joystick_$game", joy.unsignedBytes())
        json.put("key_settings_keyboard_$game", keyboard.unsignedBytes())
    }
    return json
}

internal fun JSONObject.patchPilotControls(
    filesDir: File,
    game: String,
): Int {
    fun settings(key: String): ByteArray {
        val values = getJSONArray(key)
        return ByteArray(values.length()) { values.getInt(it).toByte() }
    }
    val joy = settings("key_settings_joystick_$game")
    val keyboard = settings("key_settings_keyboard_$game")
    return NativePilotPatcher.nativePatchPilotFiles(filesDir.absolutePath, joy, keyboard, getInt("control_type"), game)
}
