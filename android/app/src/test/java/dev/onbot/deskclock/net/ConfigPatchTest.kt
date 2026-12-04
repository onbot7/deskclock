package dev.onbot.deskclock.net

import org.junit.Assert.assertEquals
import org.junit.Test

class ConfigPatchTest {
    @Test fun encodesScalarsListsAndMaps() {
        val body = configPatchBody(linkedMapOf(
            "quiet_enabled" to false,
            "quiet_start" to "22:30",
            "lcd_sat" to 120,
            "slide_order" to listOf(1, 3, 2),
            "slide_dwell_s" to mapOf("1" to 15),
        ))
        assertEquals(
            """{"quiet_enabled":false,"quiet_start":"22:30","lcd_sat":120,"slide_order":[1,3,2],"slide_dwell_s":{"1":15}}""",
            body,
        )
    }
}
