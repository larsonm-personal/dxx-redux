package com.dxxredux.app

import android.content.Context
import org.json.JSONObject

internal object TouchLayoutSlotRepository : ConfigSlotRepository<TouchLayout>("touch_layout", "layout") {
    override fun defaultValue(context: Context) = TouchLayoutRepository.defaultLayout(context)

    override fun loadActive(context: Context) = TouchLayoutRepository.load(context)

    override fun export(value: TouchLayout) = HumanReadableConfig.touchLayoutToHumanJson(value)

    override fun parse(json: JSONObject) = HumanReadableConfig.humanJsonToTouchLayout(json)

    override fun activeJson(value: TouchLayout) = value.toJson()
}
