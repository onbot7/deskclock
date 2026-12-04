package dev.onbot.deskclock.ui

import dev.onbot.deskclock.data.SongStatus
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class LedTextTest {
    @Test fun hhMm() {
        assertTrue(isHhMm("23:00")); assertTrue(isHhMm("07:30")); assertTrue(isHhMm("00:00"))
        assertFalse(isHhMm("24:00")); assertFalse(isHhMm("7:30")); assertFalse(isHhMm("12:60")); assertFalse(isHhMm(""))
    }

    @Test fun songSource() {
        assertEquals("Beat only (no synced lyrics)", songSourceText("beat", null))
        assertEquals("No synced lyrics for this song: using the groove effect", songSourceText("none", null))
        assertEquals("Following the lyrics", songSourceText("lyrics", null))
        assertEquals("Following the lyrics (4 parts, 30 lines)",
            songSourceText(null, SongStatus(map = true, sections = 4, lines = 30, bpm = 0.0)))
        assertEquals("Beat only (no synced lyrics)", songSourceText(null, SongStatus(map = true, bpm = 120.0)))
    }
}

class LedLiveTest {
    @Test fun pxColours() {
        val c = ledPxColors(listOf(listOf(255, 0, 0), listOf(0, 0, 0), listOf(64, 64, 64)))
        assertEquals(0xFFFF0000.toInt(), c[0])
        assertEquals(0xFF000000.toInt(), c[1])
        // dim LEDs are lifted for the screen
        assertTrue((c[2] and 0xFF) > 64)
    }

    @Test fun syncTexts() {
        assertEquals("+120 ms", formatOffset(120))
        assertEquals("-20 ms", formatOffset(-20))
        assertEquals("0 ms", formatOffset(0))
        assertEquals("2 of 4 taps", tapText(2, 0.0))
        assertEquals("118.5 BPM", tapText(5, 118.5))
        assertEquals("Clock: map yes, 4 parts, 30 lines, 118.5 BPM, offset -120 ms",
            songStatusText(SongStatus(map = true, sections = 4, lines = 30, bpm = 118.5, offsetMs = -120)))
        assertEquals("1.00", gammaText(100))
        assertEquals("0.50", gammaText(50))
    }
}
