package com.dxxredux.app

import android.content.Context
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** A decoded import writes only after every section has been checked */
internal class ConfigSlotImport(
    val repository: ConfigSlotRepository<*>,
    val save: (Context) -> String,
)

/** The editable slots and the generated active file must describe the same selection */
internal abstract class ConfigSlotRepository<T : Any>(
    private val name: String,
    private val valueKey: String,
) {
    private val type = "${name}_slots"
    private val activeKey = "active_${name}_slot"
    private val title = name.replace('_', ' ').replaceFirstChar(Char::uppercaseChar)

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

    private fun activeOnly(context: Context) =
        ConfigSlotSet(0, listOf(ConfigSlot(DEFAULT_CONFIG_SLOT_NAME, loadActive(context))))

    private fun readSlots(context: Context): ConfigSlotSet<T> {
        val file = slotsFile(context.filesDir)
        if (!file.exists()) return activeOnly(context)
        val json = JSONObject(file.readText())
        return fromExportJsonArray(json.getJSONArray("slots"), json.opt("active") as? Int)
    }

    // Display the active controls if the list is unreadable. An edit must never save that fallback over other slots
    fun load(context: Context): ConfigSlotSet<T> =
        AtomicFilePublication.transaction {
            try {
                readSlots(context)
            } catch (error: Exception) {
                Log.e("ConfigSlots", "Stored $type is invalid, leaving it unchanged", error)
                runCatching { LauncherDebugLog.log("Could not load $type: ${error.message}") }
                activeOnly(context)
            }
        }

    private fun ConfigSlotSet<T>.withActiveValue(value: T?): ConfigSlotSet<T> {
        if (value == null) return this
        val edited = slots.toMutableList()
        edited[activeIndex] = activeSlot.copy(value = value)
        return copy(slots = edited)
    }

    fun saveActive(
        context: Context,
        value: T,
        gameVariant: String = "d2",
    ) = AtomicFilePublication.transaction {
        replaceSlots(context, readSlots(context).withActiveValue(value), gameVariant)
    }

    fun selectSlot(
        context: Context,
        slotIndex: Int,
        gameVariant: String = "d2",
        currentValue: T? = null,
    ) = AtomicFilePublication.transaction {
        val current = readSlots(context).withActiveValue(currentValue)
        require(slotIndex in current.slots.indices) { "Missing $name slot $slotIndex" }
        replaceSlots(context, current.copy(activeIndex = slotIndex), gameVariant)
    }

    fun renameActiveSlot(
        context: Context,
        name: String,
    ) = AtomicFilePublication.transaction {
        val current = readSlots(context)
        if (current.activeIndex == 0) return@transaction current
        val slots = current.slots.toMutableList()
        slots[current.activeIndex] = current.activeSlot.copy(name = normalizeConfigSlotName(name))
        val updated = current.copy(slots = slots)
        // A rename must not republish controls or rewrite pilot files
        AtomicFilePublication.writeUtf8(slotsFile(context.filesDir), encodeSlots(updated))
        updated
    }

    fun addDefaultSlot(
        context: Context,
        name: String,
        gameVariant: String = "d2",
        currentValue: T? = null,
    ) = addSlot(context, name, defaultValue(context), gameVariant, currentValue)

    fun duplicateActiveSlot(
        context: Context,
        name: String,
        value: T,
        gameVariant: String = "d2",
    ) = addSlot(context, name, value, gameVariant, null)

    // New saves edits in the original slot. Duplicate puts them in the copy only
    private fun addSlot(
        context: Context,
        name: String,
        value: T,
        gameVariant: String,
        currentValue: T?,
    ) = AtomicFilePublication.transaction {
        val current = readSlots(context).withActiveValue(currentValue)
        val slots = current.slots + ConfigSlot(normalizeConfigSlotName(name), value)
        replaceSlots(context, ConfigSlotSet(slots.lastIndex, slots), gameVariant)
    }

    fun deleteActiveSlot(
        context: Context,
        gameVariant: String = "d2",
    ) = AtomicFilePublication.transaction {
        val current = readSlots(context)
        if (current.activeIndex == 0) return@transaction current
        val slots = current.slots.toMutableList()
        slots.removeAt(current.activeIndex)
        val next = minOf(current.activeIndex, slots.lastIndex)
        replaceSlots(context, ConfigSlotSet(next, slots), gameVariant)
    }

    private fun replaceSlots(
        context: Context,
        updated: ConfigSlotSet<T>,
        gameVariant: String = "d2",
    ): ConfigSlotSet<T> {
        val active = activeJson(updated.activeSlot.value)
        val filesDir = context.filesDir
        AtomicFilePublication.writeUtf8Batch(
            listOf(slotsFile(filesDir) to encodeSlots(updated), activeFile(filesDir) to active.toString(2)),
        )
        afterSave(filesDir, active, gameVariant)
        return updated
    }

    fun clear(context: Context) {
        AtomicFilePublication.transaction { slotsFile(context.filesDir).delete() }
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

    private fun readValue(
        raw: Any?,
        path: String,
    ): T {
        require(raw is JSONObject) { "$path must be an object" }
        val result = parse(raw)
        require(result.value != null && result.warnings.isEmpty()) {
            "$path is invalid: ${result.warnings.joinToString("; ")}"
        }
        return result.value
    }

    fun fromExportJsonArray(
        slotsArray: JSONArray,
        activeIndex: Int?,
    ): ConfigSlotSet<T> {
        require(slotsArray.length() > 0) { "$type must not be empty" }
        require(activeIndex != null) { "$activeKey must be an integer" }
        require(activeIndex in 0 until slotsArray.length()) { "$activeKey is outside $type" }
        val slots =
            List(slotsArray.length()) { index ->
                val path = "$type[$index]"
                val item = requireNotNull(slotsArray.optJSONObject(index)) { "$path must be an object" }
                require(!item.has("name") || item.opt("name") is String) { "$path.name must be a string" }
                ConfigSlot(item.optString("name"), readValue(item.opt(valueKey), "$path.$valueKey"))
            }
        return ConfigSlotSet(activeIndex, normalizeNames(slots))
    }

    fun prepareActiveImport(raw: Any?): ConfigSlotImport {
        val value = readValue(raw, name)
        return ConfigSlotImport(this) { context ->
            saveActive(context, value)
            "$title imported successfully."
        }
    }

    fun prepareCombinedImport(json: JSONObject): ConfigSlotImport? {
        if (json.has(name)) {
            require(!json.has(type)) { "Use either $type or $name" }
            return prepareActiveImport(json.opt(name))
        }
        if (!json.has(type)) return null
        val array = requireNotNull(json.optJSONArray(type)) { "$type must be an array" }
        val slots = fromExportJsonArray(array, json.opt(activeKey) as? Int)
        return ConfigSlotImport(this) { context ->
            replaceSlots(context, slots)
            "$title slots: imported ${slots.slots.size} slot(s)"
        }
    }

    fun exportInto(
        json: JSONObject,
        context: Context,
    ) {
        val slots = load(context)
        json.put(type, toExportJsonArray(slots))
        json.put(activeKey, slots.safeActiveIndex)
    }

    private fun normalizeNames(slots: List<ConfigSlot<T>>) =
        slots.mapIndexed { index, slot ->
            if (index == 0) {
                slot.copy(name = DEFAULT_CONFIG_SLOT_NAME)
            } else {
                slot.copy(name = normalizeConfigSlotName(slot.name, "slot ${index + 1}"))
            }
        }
}
