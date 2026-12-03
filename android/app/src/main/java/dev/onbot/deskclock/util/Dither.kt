package dev.onbot.deskclock.util

/**
 * RGB888 -> RGB565 (little-endian, LVGL's in-memory order on the ESP32) for
 * wallpapers. Serpentine Stucki error diffusion: the error goes to 12
 * neighbours over three rows instead of Floyd–Steinberg's 4, which gives a
 * finer, less "wormy" grain on a 240x320 panel. The error is damped to 88 %
 * so noise does not build up in flat areas (the panel's vivid profile
 * exaggerates it). Pure Kotlin so it is unit-tested on the JVM; the Linux app
 * carries the same code (desktop/.../Work.kt).
 */
object Dither {
    private const val DAMP = 0.88f
    // Stucki weights / 42, as (dx, dy, weight); dx is mirrored on right-to-left rows
    private val K = intArrayOf(
        1, 0, 8, 2, 0, 4,
        -2, 1, 2, -1, 1, 4, 0, 1, 8, 1, 1, 4, 2, 1, 2,
        -2, 2, 1, -1, 2, 2, 0, 2, 4, 1, 2, 2, 2, 2, 1,
    )

    fun rgb565(argb: IntArray, w: Int, h: Int): ByteArray {
        val pad = 2
        val stride = (w + 2 * pad) * 3
        val rows = Array(3) { FloatArray(stride) }   // error for rows y, y+1, y+2
        val out = ByteArray(w * h * 2)
        for (y in 0 until h) {
            val ltr = y % 2 == 0
            for (xi in 0 until w) {
                val x = if (ltr) xi else w - 1 - xi
                val p = argb[y * w + x]
                val e = (x + pad) * 3
                val cur = rows[0]
                val r = (((p shr 16) and 0xFF) + cur[e]).coerceIn(0f, 255f)
                val g = (((p shr 8) and 0xFF) + cur[e + 1]).coerceIn(0f, 255f)
                val b = ((p and 0xFF) + cur[e + 2]).coerceIn(0f, 255f)
                val r5 = (r * 31f / 255f + 0.5f).toInt()
                val g6 = (g * 63f / 255f + 0.5f).toInt()
                val b5 = (b * 31f / 255f + 0.5f).toInt()
                val v = (r5 shl 11) or (g6 shl 5) or b5
                val o = (y * w + x) * 2
                out[o] = (v and 0xFF).toByte()
                out[o + 1] = ((v shr 8) and 0xFF).toByte()
                val er = (r - r5 * 255f / 31f) * DAMP / 42f
                val eg = (g - g6 * 255f / 63f) * DAMP / 42f
                val eb = (b - b5 * 255f / 31f) * DAMP / 42f
                var k = 0
                while (k < K.size) {
                    val dx = if (ltr) K[k] else -K[k]
                    val row = rows[K[k + 1]]
                    val wgt = K[k + 2]
                    val t = e + dx * 3
                    row[t] += er * wgt; row[t + 1] += eg * wgt; row[t + 2] += eb * wgt
                    k += 3
                }
            }
            val done = rows[0]
            rows[0] = rows[1]; rows[1] = rows[2]; rows[2] = done
            java.util.Arrays.fill(done, 0f)
        }
        return out
    }
}
