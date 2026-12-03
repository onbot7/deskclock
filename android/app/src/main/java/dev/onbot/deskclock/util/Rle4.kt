package dev.onbot.deskclock.util

/**
 * The clock's compact text-image format (firmware feeds/textimg.h, "RLE4"):
 * u16 LE (width | 0x8000), u16 LE height, u16 LE row offsets [h + 1] into the
 * data, then per row tokens: t < 0x80 = t + 1 transparent pixels,
 * t >= 0x80 = (t & 0x7F) + 1 literal 4-bit pixels, two per byte, high nibble
 * first. Text is mostly transparent, so a line is 1-3 KB instead of up to
 * 12 KB of raw 4-bit rows, which the clock's small heap can't afford.
 */
object Rle4 {
    fun pack(alpha: ByteArray, w: Int, h: Int): ByteArray {
        require(w in 1..0x7FFF && h >= 1 && alpha.size >= w * h)
        val data = java.io.ByteArrayOutputStream()
        val offsets = IntArray(h + 1)
        val q = IntArray(w)
        for (y in 0 until h) {
            offsets[y] = data.size()
            for (x in 0 until w) q[x] = ((alpha[y * w + x].toInt() and 0xFF) + 8) / 17   // 0..15
            var x = 0
            while (x < w) {
                if (q[x] == 0) {
                    var n = 0
                    while (x + n < w && q[x + n] == 0 && n < 128) n++
                    data.write(n - 1)
                    x += n
                } else {
                    // a literal run; a lone transparent pixel is cheaper kept inside it
                    var n = 0
                    while (x + n < w && n < 128 &&
                        !(q[x + n] == 0 && (x + n + 1 >= w || q[x + n + 1] == 0))) n++
                    data.write(0x80 or (n - 1))
                    var k = 0
                    while (k < n) {
                        val hi = q[x + k]
                        val lo = if (k + 1 < n) q[x + k + 1] else 0
                        data.write((hi shl 4) or lo)
                        k += 2
                    }
                    x += n
                }
            }
        }
        offsets[h] = data.size()
        require(offsets[h] <= 0xFFFF) { "text image too large" }
        val body = data.toByteArray()
        val out = ByteArray(4 + 2 * (h + 1) + body.size)
        fun put16(i: Int, v: Int) { out[i] = (v and 0xFF).toByte(); out[i + 1] = (v shr 8 and 0xFF).toByte() }
        put16(0, w or 0x8000)
        put16(2, h)
        for (i in 0..h) put16(4 + 2 * i, offsets[i])
        body.copyInto(out, 4 + 2 * (h + 1))
        return out
    }
}
