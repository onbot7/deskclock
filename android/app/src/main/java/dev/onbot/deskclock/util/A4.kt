package dev.onbot.deskclock.util

/**
 * The clock's text-line format (firmware feeds/textimg.h): u16 LE width,
 * u16 LE height, then rows of 4-bit alpha, two pixels per byte (high nibble
 * first), each row padded to a whole byte.
 */
object A4 {
    fun pack(alpha: ByteArray, w: Int, h: Int): ByteArray {
        val stride = (w + 1) / 2
        val out = ByteArray(4 + stride * h)
        out[0] = (w and 0xFF).toByte(); out[1] = (w shr 8).toByte()
        out[2] = (h and 0xFF).toByte(); out[3] = (h shr 8).toByte()
        for (y in 0 until h) {
            for (x in 0 until w) {
                val a = ((alpha[y * w + x].toInt() and 0xFF) + 8) / 17    // 0..255 -> 0..15
                val o = 4 + y * stride + x / 2
                out[o] = (out[o].toInt() or if (x % 2 == 0) a shl 4 else a).toByte()
            }
        }
        return out
    }
}
