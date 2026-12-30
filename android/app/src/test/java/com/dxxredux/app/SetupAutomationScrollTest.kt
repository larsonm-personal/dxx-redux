package com.dxxredux.app

import org.junit.Assert.assertEquals
import org.junit.Test

class SetupAutomationScrollTest {
    private fun button(
        label: String,
        id: Int?,
        enabled: Boolean = true,
    ) = SetupActivity.ButtonInfo(label, enabled, false, 10f, 10f, 40f, 20f, id)

    @Test
    fun matchesExactLabelBeforePartialAndKeepsScanOrder() {
        val first = button("Open settings", 3)
        val exact = button("Settings", 7, enabled = false)
        val buttons = listOf(first, exact, button("Settings", 12))
        assertEquals(exact, buttons.findButtonByText("SETTINGS"))
        assertEquals(first, buttons.findButtonByText("open"))
        assertEquals(null, buttons.findButtonByText("open", exactOnly = true))
        assertEquals(null, buttons.findButtonByText("missing"))
    }

    @Test
    fun checkableLabelsRemainVisibleButDoNotCaptureAccessibilityClicks() {
        val checkable = button("Music", null)
        val clickable = button("Music settings", 15)
        val buttons = listOf(checkable, clickable)
        assertEquals(checkable, buttons.findButtonByText("music"))
        assertEquals(clickable, buttons.findButtonByText("music", clickableOnly = true))
        assertEquals(null, buttons.findButtonByText("music", exactOnly = true, clickableOnly = true))
    }

    @Test
    fun largestScrollNodeIdsIncludesEqualLauncherPanes() {
        assertEquals(
            listOf(11, 27),
            largestScrollNodeIds(
                listOf(
                    4 to 200,
                    11 to 800,
                    27 to 800,
                    31 to 0,
                ),
            ),
        )
    }

    @Test
    fun largestScrollNodeIdsRejectsZeroAreaNodes() {
        assertEquals(emptyList<Int>(), largestScrollNodeIds(listOf(11 to 0, 27 to 0)))
    }

    @Test
    fun landscapeGesturesCoverBothLauncherPanes() {
        assertEquals(listOf(0.25f, 0.75f), scrollGestureXFractions(isLandscape = true))
        assertEquals(listOf(0.5f), scrollGestureXFractions(isLandscape = false))
    }

    @Test
    fun accessibilityScanIncludesVirtualChildrenBeyondSemanticsIds() {
        assertEquals(544, accessibilityScanMaxId(setOf(2, 44)))
        assertEquals(16383, accessibilityScanMaxId(emptySet()))
    }

    @Test
    fun scrollScanIncludesProviderNodesOutsideTheSemanticsRange() {
        assertEquals(16383, accessibilityScrollScanMaxId(setOf(2, 44)))
        assertEquals(20000, accessibilityScrollScanMaxId(setOf(19500)))
    }
}
