package dev.onbot.deskclock.ui.ring

import androidx.compose.ui.graphics.Color
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.pow
import kotlin.math.sin

/**
 * Pure preview maths for the 7-pixel ring. Mirrors the firmware effect table in
 * `led.c`; kept separate so it can be unit-tested without hardware. It is a
 * visual approximation (the firmware also scales by the configured speed).
 */
object RingMath {

    const val COUNT = 7

    fun colors(
        mode: String,
        palette: String,
        timeSeconds: Float,
        intensity: Int,
        count: Int = COUNT,
    ): List<Color> {
        val v = (intensity.coerceIn(0, 255) / 255f)
        val out = ArrayList<Color>(count)
        val b = baseHue(palette)

        for (i in 0 until count) {
            val x = i.toFloat() / count
            val color: Color = when (mode) {
                "solid" -> hsv(b + span(palette) * 0.5f, 0.85f, v)

                "breathe" -> {
                    val wave = 0.5f + 0.5f * sin(timeSeconds * TAU / 3.0f)
                    hsv(b + span(palette) * 0.5f, 0.85f, v * (0.15f + 0.85f * wave))
                }

                "colorloop" -> hsv((b + timeSeconds * 40f) % 360f, 0.9f, v)

                "blink" -> hsv(b + span(palette) * 0.5f, 0.95f,
                    if (frac(timeSeconds * 1.5f) < 0.5f) v else 0f)

                "strobe" -> hsv(b + span(palette) * 0.5f, 0.95f,
                    if (frac(timeSeconds * 8f) < 0.15f) v else 0f)

                "wipe" -> hsv(b + span(palette) * 0.5f, 0.9f,
                    if (x <= frac(timeSeconds * 0.5f)) v else 0f)

                "sweep" -> {
                    val d = abs(i - (frac(timeSeconds * 0.5f) * (count + 2) - 1))
                    hsv(b + span(palette) * 0.5f, 0.9f, v * bright(d, 2f))
                }

                "dynamic" -> hsv(b + span(palette) * frac(x + timeSeconds * 0.075f), 0.9f, v)

                "scan" -> {
                    val d = abs(i - triangle(timeSeconds * 0.4f) * (count - 1))
                    hsv(b + span(palette) * 0.5f, 0.9f, v * bright(d, 1.5f))
                }

                "dualscan" -> {
                    val head = triangle(timeSeconds * 0.4f) * (count - 1)
                    val d = minOf(abs(i - head), abs(i - (count - 1 - head)))
                    hsv(b + span(palette) * 0.5f, 0.9f, v * bright(d, 1.5f))
                }

                "fade" -> hsv(b + span(palette) * 0.5f, 0.9f, v * triangle(timeSeconds * 0.25f))

                "running" -> {
                    val ph = frac(x - timeSeconds * 0.1f)
                    hsv(b + span(palette) * ph, 0.9f, v * (1f - ph))
                }

                "saw" -> hsv(b + span(palette) * 0.5f, 0.9f,
                    v * (0.15f + 0.85f * frac(x + timeSeconds * 0.075f)))

                "twinkle" -> {
                    val n = hash01(i * 131 + floor(timeSeconds * 3f).toInt() * 17)
                    hsv(b + span(palette) * n, 0.8f, v * if (n > 0.55f) 1f else 0.1f)
                }

                "dissolve" -> {
                    val phase = floor(timeSeconds).toInt()
                    val n = hash01(i * 71 + phase * 13)
                    hsv(b + span(palette) * if (n > frac(timeSeconds)) 0.15f else 0.75f, 0.9f, v)
                }

                "chase" -> {
                    val head = frac(timeSeconds * 0.35f) * count
                    val d = circularDistance(x, head / count)
                    hsv(b + span(palette) * 0.5f, 0.9f, v * (1f - d * 3.2f).coerceIn(0f, 1f))
                }

                "dual" -> {
                    val phase = frac(x + timeSeconds * 0.12f)
                    hsv(b + span(palette) * if (phase < 0.5f) 0.25f else 0.75f, 0.85f, v)
                }

                "sinelon" -> {
                    val pos = triangle(timeSeconds * 0.22f)
                    val d = circularDistance(x, pos)
                    hsv(b + span(palette) * 0.5f, 0.8f, v * (1f - d * 4f).coerceIn(0f, 1f))
                }

                "lighthouse" -> {
                    val head = (floor(timeSeconds * 1.5f).toInt() % count)
                    val d = ((i - head + count) % count).toFloat()
                    hsv(b + span(palette) * 0.5f, 0.9f, v * 0.62f.pow(d))
                }

                "meteor" -> {
                    val head = frac(timeSeconds * 0.4f) * (count + 8)
                    val d = head - i
                    val bright = if (d in 0f..4f) 0.5f.pow(d) else 0f
                    hsv(b + span(palette) * 0.5f, 0.9f, v * bright)
                }

                "ripple" -> {
                    val phase = frac(timeSeconds * 0.25f) * (count / 2f + 1)
                    val di = if (i < count / 2) i else count - 1 - i
                    hsv(b + span(palette) * 0.5f, 0.9f, v * bright(abs(di - phase), 1f))
                }

                "oscillate" -> {
                    val mid = (count - 1) * 0.5f
                    val spread = mid * (0.5f + 0.5f * sin(timeSeconds * TAU / 3f))
                    val d = minOf(abs(i - (mid - spread)), abs(i - (mid + spread)))
                    hsv(b + span(palette) * 0.5f, 0.9f, v * bright(d, 1f))
                }

                "juggle" -> {
                    var bright = 0f
                    for (k in 0..2) {
                        val pos = (count - 1) * (0.5f + 0.5f * sin(timeSeconds * (1f + k * 0.37f) + k * 2.1f))
                        val d = abs(i - pos)
                        if (d < 1.2f) bright = maxOf(bright, 1f - d / 1.2f)
                    }
                    hsv(b + span(palette) * (0.2f + 0.3f * i), 0.9f, v * bright)
                }

                "colorwaves" -> {
                    val wave = sin(i * 0.9f - timeSeconds * 2f)
                    hsv(b + span(palette) * (0.5f + 0.5f * wave), 0.9f, v)
                }

                "sparkle" -> {
                    val tick = floor(timeSeconds * 5f).toInt()
                    val n = hash01(i * 37 + tick * 17)
                    hsv(b + span(palette) * n, 0.65f, if (n > 0.62f) v else v * 0.12f)
                }

                else -> hsv((x * 360f + timeSeconds * 30f) % 360f, 0.9f, v)
            }
            out.add(color)
        }
        return out
    }

    private const val TAU = (2.0 * PI).toFloat()

    private fun baseHue(palette: String): Float = when (palette) {
        "warm" -> 5f
        "cool" -> 180f
        "forest" -> 80f
        else -> 0f
    }

    private fun span(palette: String): Float = when (palette) {
        "warm" -> 40f
        "cool" -> 100f
        "forest" -> 70f
        else -> 360f
    }

    private fun bright(distance: Float, width: Float): Float =
        (1f - distance / width).coerceIn(0f, 1f)

    private fun frac(x: Float): Float = x - floor(x)

    private fun circularDistance(a: Float, b: Float): Float {
        val d = abs(a - b) % 1f
        return if (d > 0.5f) 1f - d else d
    }

    private fun triangle(t: Float): Float {
        val p = frac(t)
        return if (p < 0.5f) p * 2f else 2f - p * 2f
    }

    private fun hash01(seed: Int): Float {
        var x = seed
        x = (x shl 13) xor x
        x = (x shr 17) xor x
        x = (x shl 5) xor x
        return (x and 0x7FFFFFFF).toFloat() / 0x7FFFFFFF.toFloat()
    }

    private fun hsv(h: Float, s: Float, v: Float): Color =
        Color.hsv(h.mod(360f), s.coerceIn(0f, 1f), v.coerceIn(0f, 1f))
}
