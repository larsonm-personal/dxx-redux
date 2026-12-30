package com.dxxredux.app

import android.content.Context
import android.util.Log
import org.json.JSONObject
import java.io.File

internal object ControllerConfigSlotRepository : ConfigSlotRepository<ControllerConfigState>(
    "controller_config",
    "config",
) {
    override fun defaultValue(context: Context) = loadDefaultControllerConfig(context)

    override fun loadActive(context: Context) = readActiveControllerConfig(context) ?: defaultValue(context)

    override fun export(value: ControllerConfigState) = HumanReadableConfig.controllerConfigToHumanJson(value)

    override fun parse(json: JSONObject) = HumanReadableConfig.humanJsonToControllerConfig(json)

    override fun activeJson(value: ControllerConfigState) = buildNativeControllerConfig(value)

    /** Refresh generated tables after an upgrade without resetting bindings or patching pilots */
    fun ensureActiveConfig(context: Context) {
        AtomicFilePublication.transaction {
            val file = activeFile(context.filesDir)
            if (file.isFile) {
                try {
                    if (isNativeControllerConfigValid(JSONObject(file.readText()))) return@transaction
                } catch (error: Exception) {
                    Log.w("ControllerConfig", "Could not read active config, rebuilding from slots", error)
                }
            }
            val active = load(context).activeSlot.value
            AtomicFilePublication.writeUtf8(file, activeJson(active).toString(2))
            Log.i("ControllerConfig", "Rebuilt controller config (version $CONTROLLER_CONFIG_VERSION)")
        }
    }

    override fun afterSave(
        filesDir: File,
        active: JSONObject,
        gameVariant: String,
    ) {
        active.patchPilotControls(filesDir, gameVariant)
    }
}
