package dev.onbot.deskclock.util

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class SongSyncTest {
    @Test fun trackKeyNormalises() {
        assertEquals("yoasobi|idol", SongSync.trackKey("  YOASOBI ", "Idol "))
        assertEquals("|idol", SongSync.trackKey("", "Idol"))
        assertNull(SongSync.trackKey("YOASOBI", "  "))
    }

    @Test fun encodeDecode() {
        val s = TrackSync(offsetMs = -120, bpm = 118.5, phaseMs = 34_250)
        assertEquals(s, TrackSync.decode(s.encode()))
        assertEquals(TrackSync(), TrackSync.decode(null))
        assertEquals(TrackSync(), TrackSync.decode("garbage"))
        assertEquals(TrackSync(), TrackSync.decode("1,x,3"))
        // out of range is clamped / dropped
        assertEquals(TrackSync(10_000, 0.0, 0), TrackSync.decode("99999,300,-5"))
    }

    @Test fun tapBpmNeedsFourTaps() {
        assertNull(SongSync.tapBpm(listOf(0L, 500L, 1000L)))
        assertEquals(120.0, SongSync.tapBpm(listOf(0L, 500L, 1000L, 1500L))!!, 0.001)
    }

    @Test fun tapBpmMedianIgnoresOutlier() {
        // one late tap (700 ms) among 500 ms gaps
        assertEquals(120.0, SongSync.tapBpm(listOf(0L, 500L, 1000L, 1700L, 2200L, 2700L))!!, 0.001)
        // even count: mean of the middle two (500, 520) -> 117.6
        assertEquals(117.6, SongSync.tapBpm(listOf(0L, 500L, 1020L, 1520L, 2060L))!!, 0.001)
    }

    @Test fun tapBpmOutOfRange() {
        assertNull(SongSync.tapBpm(listOf(0L, 100L, 200L, 300L)))        // 600 BPM
        assertNull(SongSync.tapBpm(listOf(0L, 2000L, 4000L, 6000L)))     // 30 BPM
    }

    @Test fun addTapRestartsAfterPause() {
        var t = SongSync.addTap(emptyList(), 1000)
        t = SongSync.addTap(t, 1500)
        assertEquals(listOf(1000L, 1500L), t)
        assertEquals(listOf(5000L), SongSync.addTap(t, 5000))
        assertEquals(listOf(200L), SongSync.addTap(t, 200))   // clock went back
    }

    @Test fun phaseIsPositionPlusOffset() {
        assertEquals(30_100L, SongSync.tapPhase(30_000, 100))
        assertEquals(29_500L, SongSync.tapPhase(30_000, -500))
        assertEquals(0L, SongSync.tapPhase(100, -500))
    }

    @Test fun playheadExtrapolates() {
        val p = Playhead("a|b", 10_000, 1_000, 1f, true)
        assertEquals(12_000L, p.positionAt(3_000))
        assertEquals(10_000L, p.copy(playing = false).positionAt(3_000))
        assertEquals(14_000L, p.copy(rate = 2f).positionAt(3_000))
    }

    @Test fun lyricsShiftWithOffset() {
        val lines = listOf(Lrc.Line(1_000, "a"), Lrc.Line(5_000, "b"), Lrc.Line(9_000, "c"))
        assertEquals(lines, Lrc.shifted(lines, 0))
        val early = Lrc.shifted(lines, 500)
        assertEquals(listOf(500L, 4_500L, 8_500L), early.map { it.timeMs })
        // at 4.6 s the +500 ms offset already shows "b"; unshifted is still on "a"
        assertEquals(0, Lrc.indexAt(lines, 4_600))
        assertEquals(1, Lrc.indexAt(early, 4_600))
        assertEquals(listOf(1_300L, 5_300L, 9_300L), Lrc.shifted(lines, -300).map { it.timeMs })
    }
}
