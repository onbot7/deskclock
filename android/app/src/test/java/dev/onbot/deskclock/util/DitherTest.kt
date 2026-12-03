package dev.onbot.deskclock.util

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class DitherTest {
    private fun decode(out: ByteArray, i: Int): Triple<Int, Int, Int> {
        val v = (out[i * 2].toInt() and 0xFF) or ((out[i * 2 + 1].toInt() and 0xFF) shl 8)
        return Triple((v shr 11) * 255 / 31, ((v shr 5) and 63) * 255 / 63, (v and 31) * 255 / 31)
    }

    @Test fun exactColoursStayExact() {
        // 0x00FF00 and black/white are exactly representable: no noise at all
        val w = 16; val h = 8
        for (c in intArrayOf(0x000000, 0xFFFFFF, 0x00FF00)) {
            val out = Dither.rgb565(IntArray(w * h) { c }, w, h)
            for (i in 0 until w * h) {
                val (r, g, b) = decode(out, i)
                assertEquals(c, (r shl 16) or (g shl 8) or b)
            }
        }
    }

    @Test fun flatGreyKeepsItsAverage() {
        val w = 64; val h = 64
        val out = Dither.rgb565(IntArray(w * h) { 0x808080 }, w, h)
        var sum = 0.0
        for (i in 0 until w * h) sum += decode(out, i).first
        assertEquals(128.0, sum / (w * h), 1.5)
    }

    @Test fun gradientColumnsKeepTheirAverage() {
        val w = 64; val h = 64
        val px = IntArray(w * h) { i -> val v = (i % w) * 255 / (w - 1); (v shl 16) or (v shl 8) or v }
        val out = Dither.rgb565(px, w, h)
        for (x in 4 until w - 4) {
            var s = 0.0
            for (y in 0 until h) s += decode(out, y * w + x).second
            val want = x * 255.0 / (w - 1)
            assertEquals("column $x", want, s / h, 3.0)
        }
    }

    @Test fun noPixelStraysFarFromItsSource() {
        // damping keeps the error bounded: never more than ~1.5 quantisation steps off
        val w = 48; val h = 48
        val px = IntArray(w * h) { i -> ((i * 37) % 256 shl 16) or ((i * 91) % 256 shl 8) or ((i * 53) % 256) }
        val out = Dither.rgb565(px, w, h)
        for (i in 0 until w * h) {
            val (r, _, _) = decode(out, i)
            assertTrue("pixel $i", kotlin.math.abs(r - ((px[i] shr 16) and 0xFF)) <= 13)
        }
    }

    @Test fun littleEndianLayout() {
        val out = Dither.rgb565(intArrayOf(0xFF0000), 1, 1)
        assertEquals(0x00, out[0].toInt() and 0xFF)
        assertEquals(0xF8, out[1].toInt() and 0xFF)
    }
}
