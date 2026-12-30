package com.dxxredux.app

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ControllerBindingEditorTest {
    @Test
    fun importingAnAnalogStickIgnoresHiddenButtonsEverywhere() {
        val json =
            JSONObject(
                """{"bindings":{"LS_X":"Turn L/R","LS_X_neg":"Menu","LS_X_pos":"Fire Primary","LS_Y_pos":"Fire Secondary"}}""",
            )
        val config = requireNotNull(HumanReadableConfig.humanJsonToControllerConfig(json).value)
        assertFalse(config.axisBinding("LS_X").buttonMode)
        assertTrue(config.axisBinding("LS_Y").buttonMode)
        assertFalse(hasControllerMenuBinding(config.bindings))
        val missing = ControllerAssignments(config.bindings).unassigned("d2")
        assertTrue("Fire Primary" in missing)
        assertFalse("Fire Secondary" in missing)
        val edited = config.withAxisBindings(config.axisBinding("LS_X"), config.axisBinding("LS_Y"))
        assertEquals(config, edited)
        assertEquals(ControllerAxis(0), ControllerMapping(edited.bindings).axes["Turn L/R"])
    }

    @Test
    fun unknownButtonsCannotSatisfyTheControllerOnlyMenuWarning() {
        assertFalse(hasControllerMenuBinding(mapOf("Missing" to "Menu")))
        assertTrue(hasControllerMenuBinding(mapOf("LS_X_neg" to "Menu")))
    }

    @Test
    fun openingTheDialogKeepsExplicitThresholdsEvenAtTheOtherModesDefault() {
        val original =
            ControllerConfigState(
                bindings = mapOf("LS_X" to "Turn L/R", "LS_Y_neg" to "Fire Primary"),
                thresholds = defaultThresholds() + mapOf("LS_X" to 30, "LS_Y" to 5),
            )
        val x = original.axisBinding("LS_X")
        val y = original.axisBinding("LS_Y")
        assertFalse(x.buttonMode)
        assertTrue(y.buttonMode)
        assertEquals(30, x.threshold)
        assertEquals(5, y.threshold)
        assertEquals(original, original.withAxisBindings(x, y))
    }

    @Test
    fun stickEditsOnlyAffectTheConfirmedConfigAndRemoveOldDirections() {
        val bindings = mapOf("RS_X" to "Turn L/R", "RS_Y_neg" to "Accelerate", "RS_Y_pos" to "Reverse")
        val original = ControllerConfigState(bindings, inverts = setOf("RS_X"))
        val x = original.axisBinding("RS_X").useButtons(true).copy(positive = "Rear View")
        val y =
            original
                .axisBinding("RS_Y")
                .useButtons(false)
                .select("Pitch U/D")
                .copy(inverted = true)
        assertEquals(bindings, original.bindings)
        assertEquals(DEFAULT_STICK_DEAD_ZONE, original.axisBinding("RS_X").threshold)
        val confirmed = original.withAxisBindings(x, y)
        assertEquals(mapOf("RS_X_pos" to "Rear View", "RS_Y" to "Pitch U/D"), confirmed.bindings)
        assertEquals(setOf("RS_Y"), confirmed.inverts)
        assertEquals(DEFAULT_AXIS_THRESHOLD, confirmed.thresholds["RS_X"])
        assertEquals(DEFAULT_STICK_DEAD_ZONE, confirmed.thresholds["RS_Y"])
        assertEquals(ControllerAxisResponse.FINE, confirmed.axisResponses["RS_Y"])
        assertEquals(bindings, original.bindings)
    }

    @Test
    fun triggerTuningAndReselectionPreserveOtherSourcesForTheAction() {
        val original =
            ControllerConfigState(
                mapOf(
                    "RT" to "Fire Primary",
                    "GAS" to "Fire Primary",
                    "R2" to "Fire Primary",
                ),
            )
        val edit = original.axisBinding("RT").copy(threshold = 65).select("Fire Primary")
        val saved = original.withAxisBindings(edit)
        assertEquals(original.bindings, saved.bindings)
        assertEquals(DEFAULT_AXIS_THRESHOLD, original.thresholds["RT"])
        assertEquals(65, saved.thresholds["RT"])
    }

    @Test
    fun stickDirectionsAndDpadPitchCountAsBindings() {
        val assigned =
            ControllerAssignments(
                mapOf(
                    "LS_Y_pos" to "Fire Primary",
                    "DUp" to "Pitch Forward",
                    "DDown" to "Pitch Backward",
                ),
            )
        val unassigned = assigned.unassigned("d1")
        assertFalse("Fire Primary" in unassigned)
        assertFalse("Pitch U/D" in unassigned)
        assertFalse("Afterburner" in unassigned)
        assertTrue("Afterburner" in assigned.unassigned("d2"))
    }

    @Test
    fun remappingAButtonDoesNotClearTheSameActionFromTheDpad() {
        val bindings = mutableMapOf("A" to "Fire Flare", "DUp" to "Fire Flare")
        bindings.assignControllerAction("B", "Fire Flare")
        assertEquals(mapOf("B" to "Fire Flare", "DUp" to "Fire Flare"), bindings)
        bindings.assignControllerAction("DUp", null)
        assertEquals(mapOf("B" to "Fire Flare"), bindings)
    }
}
