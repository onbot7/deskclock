package dev.onbot.deskclock.util

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** Same vector as firmware test/feeds/test_textimg.c (k_vec). */
class Rle4Test {
    private fun bytes(vararg v: Int) = ByteArray(v.size) { v[it].toByte() }

    @Test fun encodesTheSharedVector() {
        // 5x2, row 0 = 0,0,15,7,0 (as 8-bit alpha), row 1 blank
        val alpha = bytes(0, 0, 255, 7 * 17, 0, 0, 0, 0, 0, 0)
        val expected = bytes(
            0x05, 0x80, 0x02, 0x00,
            0x00, 0x00, 0x04, 0x00, 0x05, 0x00,
            0x01, 0x81, 0xF7, 0x00,
            0x04,
        )
        assertArrayEquals(expected, Rle4.pack(alpha, 5, 2))
    }

    @Test fun longRunsSplitAt128() {
        val alpha = ByteArray(216) { if (it < 200) 0 else 255.toByte() }
        val out = Rle4.pack(alpha, 216, 1)
        // offsets 0 and end, then: 128 blank, 72 blank, 16 literal (8 bytes)
        val data = out.copyOfRange(8, out.size)
        assertArrayEquals(bytes(0x7F, 0x47, 0x8F) + ByteArray(8) { 0xFF.toByte() }, data)
    }

    @Test fun textLineIsMuchSmallerThanRaw() {
        // a 216x28 line: 2 px vertical strokes every 9 px across the x-height rows
        val alpha = ByteArray(216 * 28) { i -> if ((i % 216) % 9 < 2 && (i / 216) in 6..21) 255.toByte() else 0 }
        val rle = Rle4.pack(alpha, 216, 28)
        assertTrue("rle ${rle.size} vs raw ${4 + 108 * 28}", rle.size < (4 + 108 * 28) / 2)
    }
}
