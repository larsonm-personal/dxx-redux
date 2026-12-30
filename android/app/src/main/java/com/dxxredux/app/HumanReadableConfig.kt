package com.dxxredux.app

import android.util.Log
import org.json.JSONArray
import org.json.JSONObject

/**
 * Translates between the internal integer-based config format (used at runtime
 * in touch_layout.json / controller_config.json) and a human-readable format
 * (used in bundled asset configs and export/import files).
 *
 * In the human-readable format, binding and axis fields use string names
 * ("Fire Primary", "Left Stick X") instead of raw integers (0, 1).
 */
object HumanReadableConfig {
    private const val TAG = "HumanReadableConfig"

    /** Result of a parse operation: the parsed value (if possible) plus any warnings. */
    data class ParseResult<T>(
        val value: T?,
        val warnings: List<String>,
    ) {
        val success: Boolean get() = value != null
    }

    // ── Touch Layout: internal -> human-readable ──

    fun touchLayoutToHumanJson(layout: TouchLayout): JSONObject {
        val j = JSONObject()
        j.put("type", "touch_layout")
        j.put("version", layout.version)
        j.put("name", layout.name)
        j.put("globalOpacity", layout.globalOpacity.toDouble())
        j.put("hideControllerBoundControls", layout.hideControllerBoundControls)
        j.put("sticks", JSONArray(layout.sticks.map { stickToHuman(it) }))
        j.put("buttons", JSONArray(layout.buttons.map { buttonToHuman(it) }))
        j.put("sliders", JSONArray(layout.sliders.map { sliderToHuman(it) }))
        j.put("radialMenus", JSONArray(layout.radialMenus.map { radialToHuman(it) }))
        j.put("dpads", JSONArray(layout.dpads.map { dpadToHuman(it) }))
        j.put("gyro", gyroToHuman(layout.gyro))
        if (layout.diagnostics.isNotEmpty()) {
            j.put("diagnostics", JSONArray(layout.diagnostics.map { it.toJson() }))
        }
        if (layout.axisRegions.isNotEmpty()) {
            j.put("axisRegions", JSONArray(layout.axisRegions.map { axisRegionToHuman(it) }))
        }
        j.put("moreActions", layout.moreActions.toJson())
        return j
    }

    private fun stickToHuman(s: AnalogStickControl): JSONObject {
        val j = s.toJson()
        j.put("axisX", TouchBindings.axisToName(s.axisX))
        j.put("axisY", TouchBindings.axisToName(s.axisY))
        if (s.buttonMode) {
            j.put("negXBinding", TouchBindings.bindingToName(s.negXBinding))
            j.put("posXBinding", TouchBindings.bindingToName(s.posXBinding))
            j.put("negYBinding", TouchBindings.bindingToName(s.negYBinding))
            j.put("posYBinding", TouchBindings.bindingToName(s.posYBinding))
        }
        if (s.doubleTapBinding >= 0) {
            j.put("doubleTapBinding", TouchBindings.bindingToName(s.doubleTapBinding))
        }
        if (s.extremeActions.isNotEmpty()) {
            j.put(
                "extremeActions",
                JSONArray(
                    s.extremeActions.map { action ->
                        action.toJson().apply {
                            put("binding", TouchBindings.bindingToName(action.binding))
                        }
                    },
                ),
            )
        }
        return j
    }

    private fun buttonToHuman(b: ButtonControl): JSONObject {
        val j = b.toJson()
        j.put("binding", TouchBindings.bindingToName(b.binding))
        if (b.longPressBinding >= 0) {
            j.put("longPressBinding", TouchBindings.bindingToName(b.longPressBinding))
        }
        return j
    }

    private fun sliderToHuman(s: SliderControl): JSONObject {
        val j = s.toJson()
        j.put("axis", TouchBindings.axisToName(s.axis))
        return j
    }

    private fun radialToHuman(r: RadialMenuControl): JSONObject {
        val j = r.toJson()
        val segs = JSONArray()
        for (seg in r.segments) {
            val sj = seg.toJson()
            sj.put("binding", TouchBindings.bindingToName(seg.binding))
            segs.put(sj)
        }
        j.put("segments", segs)
        if (r.centerBinding >= 0) {
            j.put("centerBinding", TouchBindings.bindingToName(r.centerBinding))
        }
        return j
    }

    private fun dpadToHuman(d: DPadControl): JSONObject {
        val j = d.toJson()
        j.put("up", TouchBindings.bindingToName(d.upBinding))
        j.put("down", TouchBindings.bindingToName(d.downBinding))
        j.put("left", TouchBindings.bindingToName(d.leftBinding))
        j.put("right", TouchBindings.bindingToName(d.rightBinding))
        return j
    }

    private fun gyroToHuman(g: GyroConfig): JSONObject {
        val j = g.toJson()
        j.put("axisX", TouchBindings.axisToName(g.axisX))
        j.put("axisY", TouchBindings.axisToName(g.axisY))
        if (g.axisZ >= 0) j.put("axisZ", TouchBindings.axisToName(g.axisZ))
        return j
    }

    private fun axisRegionToHuman(ar: AxisRegionControl): JSONObject {
        val j = ar.toJson()
        j.put("axis", TouchBindings.axisToName(ar.axis))
        return j
    }

    // ── Touch Layout: human-readable -> internal ──

    fun humanJsonToTouchLayout(json: JSONObject): ParseResult<TouchLayout> {
        val warnings = mutableListOf<String>()
        try {
            if (json.optString("type", "") != "touch_layout") {
                throw IllegalArgumentException("type must be touch_layout")
            }
            val version = json.opt("version")
            if (version !is Int || version != CURRENT_TOUCH_LAYOUT_VERSION) {
                throw IllegalArgumentException(
                    "version must be $CURRENT_TOUCH_LAYOUT_VERSION",
                )
            }
            for (key in listOf("sticks", "buttons", "sliders", "radialMenus", "dpads")) {
                require(json.optJSONArray(key) != null) { "$key must be an array" }
            }
            val normalized = resolveControlNames(json, warnings)
            if (warnings.isNotEmpty()) return ParseResult(null, warnings)
            return ParseResult(TouchLayout.fromJson(normalized), warnings)
        } catch (e: Exception) {
            warnings.add("Failed to parse touch layout: ${e.message}")
            try {
                Log.e(TAG, "Touch layout parse failed", e)
            } catch (_: RuntimeException) {
                // android.util.Log is unavailable in local JVM tests
            }
            return ParseResult(null, warnings)
        }
    }

    // Only axes and bindings have a different representation here. Leave the
    // remaining fields, defaults and validation to the ordinary layout reader
    private fun resolveControlNames(
        source: JSONObject,
        warnings: MutableList<String>,
    ): JSONObject {
        val layout = source.copyFields()
        layout.put("name", source.optString("name", "Imported"))

        fun controls(
            key: String,
            kind: String,
            convert: (JSONObject, String) -> Unit,
        ) {
            layout.mapObjects(key, warnings) { item, _ ->
                val id = item.optString("id", "")
                item.put("id", id)
                convert(item, "$kind '$id'")
            }
        }

        fun axis(
            item: JSONObject,
            key: String,
            context: String,
            optional: Boolean = false,
        ) = resolveField(
            item,
            key,
            context,
            warnings,
            optional,
            "axis",
            TouchBindings::nameToAxis,
            TouchBindings::isSupportedAxis,
        )

        fun binding(
            item: JSONObject,
            key: String,
            context: String,
            optional: Boolean = false,
        ) = resolveField(
            item,
            key,
            context,
            warnings,
            optional,
            "binding",
            TouchBindings::nameToBinding,
            TouchBindings::isSupportedBinding,
        )

        controls("sticks", "stick") { stick, context ->
            axis(stick, "axisX", context)
            axis(stick, "axisY", context)
            val buttonMode = stick.optBoolean("buttonMode")
            for (key in listOf("negXBinding", "posXBinding", "negYBinding", "posYBinding")) {
                if (buttonMode) binding(stick, key, context) else stick.remove(key)
            }
            binding(stick, "doubleTapBinding", context, optional = true)
            stick.mapObjects("extremeActions", warnings) { action, i ->
                if (action.has("binding")) binding(action, "binding", "$context extreme action $i")
            }
        }
        controls("buttons", "button") { button, context ->
            binding(button, "binding", context)
            binding(button, "longPressBinding", "$context long press", optional = true)
        }
        controls("sliders", "slider") { slider, context ->
            axis(slider, "axis", context)
        }
        controls("radialMenus", "radial") { radial, context ->
            if (radial.optJSONArray("segments") == null) {
                warnings.add("Radial menu '${radial.getString("id")}': missing segments array")
            }
            radial.mapObjects("segments", warnings) { segment, i ->
                binding(segment, "binding", "$context segment $i")
            }
            binding(radial, "centerBinding", "$context center", optional = true)
        }
        controls("dpads", "dpad") { dpad, context ->
            for (key in listOf("up", "down", "left", "right")) binding(dpad, key, context)
        }
        controls("axisRegions", "axis_region") { region, context ->
            axis(region, "axis", context)
        }
        if (layout.has("gyro")) {
            val gyro = layout.getJSONObject("gyro").copyFields()
            axis(gyro, "axisX", "gyro")
            axis(gyro, "axisY", "gyro")
            axis(gyro, "axisZ", "gyro", optional = true)
            layout.put("gyro", gyro)
        }
        return layout
    }

    // Copy just the objects we change so an import never rewrites the caller's preset
    private fun JSONObject.copyFields(): JSONObject = JSONObject(this, keys().asSequence().toList().toTypedArray())

    private fun JSONObject.mapObjects(
        key: String,
        warnings: MutableList<String>,
        convert: (JSONObject, Int) -> Unit,
    ) {
        if (!has(key)) return
        val source = getJSONArray(key)
        val result = JSONArray()
        for (i in 0 until source.length()) {
            try {
                val item = source.getJSONObject(i).copyFields()
                convert(item, i)
                result.put(item)
            } catch (e: Exception) {
                warnings.add("$key[$i]: parse error: ${e.message}")
            }
        }
        put(key, result)
    }

    private fun resolveField(
        item: JSONObject,
        key: String,
        context: String,
        warnings: MutableList<String>,
        optional: Boolean,
        kind: String,
        fromName: (String) -> Int?,
        supported: (Int) -> Boolean,
    ) {
        if (!item.has(key)) {
            if (!optional) warnings.add("$context: missing required field '$key'")
            return
        }
        val raw = item.get(key)
        val value =
            when (raw) {
                is Int, is Long -> {
                    (raw as Number).toLong()
                }

                is Number -> {
                    warnings.add("$context: field '$key' must be an integer or maintained $kind name")
                    return
                }

                else -> {
                    val resolved = fromName(raw.toString())
                    if (resolved == null) {
                        warnings.add("$context: unknown $kind name '$raw' for field '$key'")
                        return
                    }
                    resolved.toLong()
                }
            }
        if (optional && raw is Number && value == -1L) return
        if (value !in Int.MIN_VALUE.toLong()..Int.MAX_VALUE.toLong() || !supported(value.toInt())) {
            warnings.add("$context: unsupported $kind '$value' for field '$key'")
            return
        }
        item.put(key, value.toInt())
    }

    // ── Controller Config: human-readable ──

    internal fun controllerConfigToHumanJson(config: ControllerConfigState): JSONObject {
        val (bindings, inverts, thresholds, axisResponses) = config
        val j = JSONObject()
        j.put("type", "controller_config")
        j.put("version", 1)
        val bindingsObj = JSONObject()
        for ((k, v) in bindings) bindingsObj.put(k, v)
        j.put("bindings", bindingsObj)
        j.put("inverts", JSONArray(inverts.toList()))
        if (thresholds.isNotEmpty()) {
            val tObj = JSONObject()
            for ((k, v) in thresholds) tObj.put(k, v)
            j.put("thresholds", tObj)
        }
        if (axisResponses.isNotEmpty()) {
            val eObj = JSONObject()
            for ((k, v) in axisResponses) eObj.put(k, v.clamped().toJson())
            j.put("axis_responses", eObj)
        }
        return j
    }

    internal fun humanJsonToControllerConfig(json: JSONObject): ParseResult<ControllerConfigState> {
        val warnings = mutableListOf<String>()
        try {
            if (!json.has("bindings")) {
                warnings.add("Controller config: missing 'bindings' object")
                return ParseResult(null, warnings)
            }
            val bindingsObj = json.getJSONObject("bindings")
            val bindings = mutableMapOf<String, String>()
            for (key in bindingsObj.keys()) {
                bindings[key] = bindingsObj.getString(key)
            }
            val inverts = mutableSetOf<String>()
            val invertsArr = json.optJSONArray("inverts")
            if (invertsArr != null) {
                for (i in 0 until invertsArr.length()) {
                    inverts.add(invertsArr.getString(i))
                }
            }
            val thresholds = defaultThresholds().toMutableMap()
            json.optJSONObject("thresholds")?.let { values ->
                for (key in values.keys()) {
                    if (key in thresholds) thresholds[key] = values.getInt(key).coerceIn(0, 95)
                }
            }
            val axisResponses = mutableMapOf<String, ControllerAxisResponse>()
            val eObj = json.optJSONObject("axis_responses")
            if (eObj != null) {
                for (key in eObj.keys()) {
                    axisResponses[key] = ControllerAxisResponse.fromJson(eObj.getJSONObject(key))
                }
            }
            return ParseResult(
                ControllerConfigState(
                    bindings,
                    inverts,
                    thresholds,
                    clampedControllerAxisResponses(axisResponses, bindings),
                ),
                warnings,
            )
        } catch (e: Exception) {
            warnings.add("Controller config parse failed: ${e.message}")
            Log.e(TAG, "Controller config parse failed", e)
            return ParseResult(null, warnings)
        }
    }

    // ── Config type detection ──

    /** Detect the type of a config JSON by its "type" field or by structure. */
    fun detectConfigType(json: JSONObject): String {
        val type = json.optString("type", "")
        if (type.isNotEmpty()) return type
        // Infer from structure
        if (json.has("touch_layout_slots") || json.has("controller_config_slots")) {
            return "combined_config"
        }
        if (json.has("sticks") || json.has("buttons") || json.has("radialMenus")) {
            return "touch_layout"
        }
        if (json.has("bindings")) return "controller_config"
        return "unknown"
    }
}
