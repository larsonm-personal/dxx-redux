package com.dxxredux.app

import android.content.Context
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** The editable slots and the generated active file must describe the same selection */
internal abstract class ConfigSlotRepository<T : Any>(
    private val name: String,
    private val valueKey: String,
) {
    private val type = "${name}_slots"

    protected abstract fun defaultValue(context: Context): T

    protected abstract fun loadActive(context: Context): T

    protected abstract fun export(value: T): JSONObject

    protected abstract fun parse(json: JSONObject): HumanReadableConfig.ParseResult<T>

    protected abstract fun activeJson(value: T): JSONObject

    protected open fun afterSave(
        filesDir: File,
        active: JSONObject,
        gameVariant: String,
    ) = Unit

    fun activeFile(filesDir: File) = File(filesDir, "$name.json")

    fun slotsFile(filesDir: File) = File(filesDir, "$type.json")

    fun load(context: Context): ConfigSlotSet<T> {
        val file = slotsFile(context.filesDir)
        if (file.isFile) {
            try {
                val json = JSONObject(file.readText())
                val slots = json.getJSONArray("slots")
                return checkNotNull(fromExportJsonArray(slots, json.optInt("active", 0))) { "Invalid slot list" }
            } catch (error: Exception) {
                Log.e("ConfigSlots", "Stored $type is invalid, leaving it unchanged", error)
                runCatching { LauncherDebugLog.log("Could not load $type: ${error.message}") }
            }
        }
        return ConfigSlotSet(0, listOf(ConfigSlot(DEFAULT_CONFIG_SLOT_NAME, loadActive(context))))
    }

    fun saveActive(
        context: Context,
        value: T,
        gameVariant: String = "d2",
    ): ConfigSlotSet<T> {
        val current = load(context)
        val slots = current.slots.toMutableList()
        slots[current.safeActiveIndex] = current.activeSlot.copy(value = value)
        return replaceSlots(context, current.copy(slots = slots), gameVariant)
    }

    fun selectSlot(
        context: Context,
        slotIndex: Int,
        gameVariant: String = "d2",
    ) = replaceSlots(context, load(context).copy(activeIndex = slotIndex), gameVariant)

    fun renameActiveSlot(
        context: Context,
        name: String,
    ): ConfigSlotSet<T> {
        val current = load(context)
        if (current.safeActiveIndex == 0) return current
        val slots = current.slots.toMutableList()
        slots[current.safeActiveIndex] = current.activeSlot.copy(name = normalizeConfigSlotName(name))
        val updated = current.copy(slots = slots)
        // A rename must not republish controls or rewrite pilot files
        AtomicFilePublication.writeUtf8(slotsFile(context.filesDir), encodeSlots(updated))
        return updated
    }

    fun addDefaultSlot(
        context: Context,
        name: String,
        gameVariant: String = "d2",
    ) = duplicateActiveSlot(context, name, defaultValue(context), gameVariant)

    fun duplicateActiveSlot(
        context: Context,
        name: String,
        value: T,
        gameVariant: String = "d2",
    ): ConfigSlotSet<T> {
        val slots = load(context).slots + ConfigSlot(normalizeConfigSlotName(name), value)
        return replaceSlots(context, ConfigSlotSet(slots.lastIndex, slots), gameVariant)
    }

    fun deleteActiveSlot(
        context: Context,
        gameVariant: String = "d2",
    ): ConfigSlotSet<T> {
        val current = load(context)
        if (current.safeActiveIndex == 0) return current
        val slots = current.slots.toMutableList()
        slots.removeAt(current.safeActiveIndex)
        return replaceSlots(context, current.copy(slots = slots), gameVariant)
    }

    fun replaceSlots(
        context: Context,
        slotSet: ConfigSlotSet<T>,
        gameVariant: String = "d2",
    ): ConfigSlotSet<T> {
        val slots = slotSet.slots.ifEmpty { listOf(ConfigSlot(DEFAULT_CONFIG_SLOT_NAME, defaultValue(context))) }
        val updated = ConfigSlotSet(slotSet.activeIndex.coerceIn(0, slots.lastIndex), normalizeNames(slots))
        val active = activeJson(updated.activeSlot.value)
        val filesDir = context.filesDir
        AtomicFilePublication.transaction {
            AtomicFilePublication.writeUtf8Batch(
                listOf(slotsFile(filesDir) to encodeSlots(updated), activeFile(filesDir) to active.toString(2)),
            )
            afterSave(filesDir, active, gameVariant)
        }
        return updated
    }

    fun clear(context: Context) {
        slotsFile(context.filesDir).delete()
    }

    private fun encodeSlots(slots: ConfigSlotSet<T>) =
        JSONObject()
            .put("type", type)
            .put("version", 1)
            .put("active", slots.safeActiveIndex)
            .put("slots", toExportJsonArray(slots))
            .toString(2)

    fun toExportJsonArray(slotSet: ConfigSlotSet<T>): JSONArray =
        JSONArray().apply {
            for (slot in normalizeNames(slotSet.slots)) {
                put(JSONObject().put("name", slot.name).put(valueKey, export(slot.value)))
            }
        }

    fun fromExportJsonArray(
        slotsArray: JSONArray,
        activeIndex: Int,
    ): ConfigSlotSet<T>? {
        if (activeIndex !in 0 until slotsArray.length()) return null
        val slots = mutableListOf<ConfigSlot<T>>()
        for (index in 0 until slotsArray.length()) {
            val item = slotsArray.optJSONObject(index) ?: return null
            if (item.has("name") && item.opt("name") !is String) return null
            val parsed = parse(item.optJSONObject(valueKey) ?: return null)
            if (parsed.warnings.isNotEmpty()) return null
            val name = item.optString("name", "slot ${index + 1}")
            slots.add(ConfigSlot(name, parsed.value ?: return null))
        }
        return ConfigSlotSet(activeIndex, normalizeNames(slots))
    }

    private fun normalizeNames(slots: List<ConfigSlot<T>>) =
        slots.mapIndexed { index, slot ->
            val label =
                if (index ==
                    0
                ) {
                    DEFAULT_CONFIG_SLOT_NAME
                } else {
                    normalizeConfigSlotName(slot.name, "slot ${index + 1}")
                }
            slot.copy(name = label)
        }
}
