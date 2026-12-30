package com.dxxredux.app

import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.nio.file.Files
import java.nio.file.attribute.FileTime
import java.util.concurrent.TimeUnit
import kotlin.io.path.createTempDirectory

class ConfigSlotRepositoryTest {
    @Test
    fun pairedPilotPreferenceWriteRollsBackAtomically() {
        val root = createTempDirectory("pilot-pref-transaction").toFile()
        try {
            val d1 =
                File(root, "d1x-redux/test.plx").apply {
                    requireNotNull(parentFile).mkdirs()
                    writeText("d1-old")
                }
            val d2 =
                File(root, "d2x-redux/Players/test.plr").apply {
                    requireNotNull(parentFile).mkdirs()
                    writeText("d2-old")
                }
            // Capture the precision available on the test filesystem
            Files.setLastModifiedTime(d1.toPath(), FileTime.from(120000789123L, TimeUnit.NANOSECONDS))
            val originalTime = Files.getLastModifiedTime(d1.toPath())
            check(d2.setLastModified(100000L))
            val result =
                writePilotPreferencesToAll(root) { game ->
                    if (game == "d1") {
                        d1.writeText("d1-new")
                        1
                    } else {
                        d2.writeText("d2-new")
                        -1
                    }
                }
            assertEquals(-1, result)
            assertEquals("d1-old", d1.readText())
            assertEquals("d2-old", d2.readText())
            assertEquals(originalTime, Files.getLastModifiedTime(d1.toPath()))
            assertEquals(100000L, d2.lastModified())

            val calls = mutableListOf<String>()
            assertEquals(
                -1,
                writePilotPreferencesToAll(root) { game ->
                    calls.add(game)
                    d1.writeText("partial")
                    -1
                },
            )
            assertEquals("d1-old", d1.readText())
            assertEquals(listOf("d1"), calls)

            val failure =
                runCatching {
                    writePilotPreferencesToAll(root) { game ->
                        if (game == "d2") {
                            d2.writeText("partial")
                            error("second writer threw")
                        }
                        d1.writeText("partial")
                        1
                    }
                }.exceptionOrNull()
            assertEquals("second writer threw", failure?.message)
            assertEquals("d1-old", d1.readText())
            assertEquals("d2-old", d2.readText())
        } finally {
            root.deleteRecursively()
        }
    }

    @Test
    fun slotNamesAreTrimmedAndLimited() {
        val normalized = normalizeConfigSlotName("  abc\n123456789012345678901234567890  ")

        assertEquals(CONFIG_SLOT_NAME_MAX_LENGTH, normalized.length)
        assertTrue(normalized.startsWith("abc123"))
    }

    @Test
    fun controllerSlotExportRoundTripsActiveIndexAndDefaultProtection() {
        val defaultConfig = ControllerConfigState(bindings = mapOf("A" to "Fire Primary"))
        val customConfig =
            ControllerConfigState(
                bindings = mapOf("B" to "Fire Secondary"),
                inverts = setOf("RS_Y"),
                thresholds = mapOf("RS_Y" to 42),
                axisResponses = mapOf("RS_Y" to ControllerAxisResponse(0.25f, 0.5f)),
            )
        val slotSet =
            ConfigSlotSet(
                activeIndex = 1,
                slots =
                    listOf(
                        ConfigSlot("renamed default", defaultConfig),
                        ConfigSlot("custom controller slot name over limit", customConfig),
                    ),
            )

        val exported = ControllerConfigSlotRepository.toExportJsonArray(slotSet)
        val roundTripped = ControllerConfigSlotRepository.fromExportJsonArray(exported, activeIndex = 1)

        assertEquals(1, roundTripped.safeActiveIndex)
        assertEquals(DEFAULT_CONFIG_SLOT_NAME, roundTripped.slots[0].name)
        assertEquals(CONFIG_SLOT_NAME_MAX_LENGTH, roundTripped.slots[1].name.length)
        assertEquals("Fire Secondary", roundTripped.activeSlot.value.bindings["B"])
        assertEquals(42, roundTripped.activeSlot.value.thresholds["RS_Y"])
        assertEquals(ControllerAxisResponse(0.25f, 0.5f), roundTripped.activeSlot.value.axisResponses["RS_Y"])
    }

    @Test
    fun touchSlotExportRoundTripsActiveIndexAndDefaultProtection() {
        val defaultLayout = TouchLayout(name = "Default Layout")
        val customLayout =
            TouchLayout(
                name = "Custom Layout",
                buttons =
                    listOf(
                        ButtonControl(
                            id = "fire",
                            xPct = 50f,
                            yPct = 60f,
                            binding = TouchBindings.BTN_FIRE_PRIMARY,
                        ),
                    ),
            )
        val slotSet =
            ConfigSlotSet(
                activeIndex = 1,
                slots =
                    listOf(
                        ConfigSlot("anything", defaultLayout),
                        ConfigSlot("touch custom", customLayout),
                    ),
            )

        val exported = TouchLayoutSlotRepository.toExportJsonArray(slotSet)
        val roundTripped = TouchLayoutSlotRepository.fromExportJsonArray(exported, activeIndex = 1)

        assertEquals(1, roundTripped.safeActiveIndex)
        assertEquals(DEFAULT_CONFIG_SLOT_NAME, roundTripped.slots[0].name)
        assertEquals("touch custom", roundTripped.activeSlot.name)
        assertEquals("Custom Layout", roundTripped.activeSlot.value.name)
        assertEquals(
            TouchBindings.BTN_FIRE_PRIMARY,
            roundTripped.activeSlot.value.buttons
                .single()
                .binding,
        )
    }

    @Test
    fun touchSlotsRejectMalformedEntriesWithoutCompactingActiveIdentity() {
        val layout = HumanReadableConfig.touchLayoutToHumanJson(TouchLayout(name = "valid"))
        val slots =
            JSONArray()
                .put(JSONObject().put("name", "first").put("layout", layout))
                .put(JSONObject().put("name", "broken"))
                .put(JSONObject().put("name", "active").put("layout", layout))

        assertThrows(IllegalArgumentException::class.java) {
            TouchLayoutSlotRepository.fromExportJsonArray(slots, activeIndex = 2)
        }
        assertThrows(IllegalArgumentException::class.java) {
            TouchLayoutSlotRepository.fromExportJsonArray(JSONArray().put(slots.get(0)), activeIndex = 1)
        }
    }

    @Test
    fun controllerSlotsRejectMalformedEntriesWithoutCompactingActiveIdentity() {
        val config = HumanReadableConfig.controllerConfigToHumanJson(ControllerConfigState())
        val slots =
            JSONArray()
                .put(JSONObject().put("name", "first").put("config", config))
                .put(JSONObject().put("name", "broken"))
                .put(JSONObject().put("name", "active").put("config", config))

        assertThrows(IllegalArgumentException::class.java) {
            ControllerConfigSlotRepository.fromExportJsonArray(slots, activeIndex = 2)
        }
        assertThrows(IllegalArgumentException::class.java) {
            ControllerConfigSlotRepository.fromExportJsonArray(JSONArray().put(slots.get(0)), activeIndex = 1)
        }
    }
}
