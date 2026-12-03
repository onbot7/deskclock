package dev.onbot.deskclock.util

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class SongMapTest {
    private fun l(s: Int, t: String) = Lrc.Line(s * 1000L, t)

    @Test fun chorusRepeatsGetTheSameColourVersesNew() {
        val lines = listOf(
            l(10, "walking down the street"), l(14, "nothing on my mind"),      // verse
            l(18, "oh you"), l(22, "only you"),                               // chorus
            l(26, "lights are low tonight"), l(30, "and the room is cold"),   // verse 2
            l(34, "Oh, you!"), l(38, "only you"),                             // chorus again
        )
        val m = SongMap.build(lines)!!
        // intro before the first line (10 s in), then verse, chorus, verse 2, chorus
        assertEquals(listOf(0L to 0, 10_000L to 2, 18_000L to 1, 26_000L to 3, 34_000L to 1), m.sections)
        assertEquals(lines.map { it.timeMs }, m.lines)
    }

    @Test fun longGapBecomesABreak() {
        val lines = listOf(l(1, "a one"), l(4, "a two"), l(7, "a three"), l(30, "b one"), l(33, "b two"))
        val m = SongMap.build(lines)!!
        // median gap 3 s: after "a three" the song is in a break until 30 s
        assertEquals(listOf(1_000L to 2, 13_600L to 0, 30_000L to 3), m.sections)
    }

    @Test fun wireFormat() {
        val m = SongMap(listOf(0L to 0, 12_000L to 2), listOf(12_000L, 15_500L))
        assertEquals("s=0:0,12000:2&l=12000,15500", m.body())
    }

    @Test fun noLinesNoMap() {
        assertNull(SongMap.build(emptyList()))
    }

    @Test fun beatGridLinesUpWithTheLyrics() {
        // 120 BPM = 500 ms beats; lines land on 250 + n*500
        assertEquals(250L, SongMap.beatOffset(listOf(1_250L, 1_750L, 3_250L, 4_750L), 120.0))
        // lines just either side of a beat boundary average to it, not to the middle
        assertEquals(0L, SongMap.beatOffset(listOf(990L, 1_010L, 1_990L, 2_010L), 120.0))
    }

    @Test fun tempoGoesOnTheWire() {
        val m = SongMap(listOf(0L to 2), listOf(1_000L), bpm = 96.5, beatOfs = 120)
        assertEquals("s=0:2&l=1000&b=96.500&o=120", m.body())
    }
}
