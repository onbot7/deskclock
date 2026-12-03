package dev.onbot.deskclock.util

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Test

class A4Test {
    @Test fun headerAndNibbles() {
        // 3 x 2 alpha: row 0 = 255, 0, 136; row 1 = 17, 34, 51
        val out = A4.pack(byteArrayOf(-1, 0, -120, 17, 34, 51), 3, 2)
        assertArrayEquals(byteArrayOf(3, 0, 2, 0), out.copyOfRange(0, 4))   // u16 LE w, h
        assertEquals(4 + 2 * 2, out.size)                                    // stride = (3 + 1) / 2
        assertEquals(0xF0, out[4].toInt() and 0xFF)                          // 255 -> F, 0 -> 0
        assertEquals(0x80, out[5].toInt() and 0xFF)                          // 136 -> 8, pad 0
        assertEquals(0x12, out[6].toInt() and 0xFF)                          // 17 -> 1, 34 -> 2
        assertEquals(0x30, out[7].toInt() and 0xFF)
    }
}
