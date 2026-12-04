package dev.onbot.deskclock.ui.ring

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.BlurEffect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.unit.dp
import kotlin.math.cos
import kotlin.math.sin

/**
 * A 7-dot preview of the physical ring. It intentionally looks a little soft:
 * the real thing sits behind parchment and 3 mm acrylic, and a crisp preview
 * would set the wrong expectation.
 */
@Composable
fun RingPreview(
    mode: String,
    palette: String,
    speed: Int,
    intensity: Int,
    modifier: Modifier = Modifier,
    size: Int = 200,
    /** Live colours from the clock (GET /led/state); null = simulate. */
    px: List<Color>? = null,
) {
    var time by remember { mutableFloatStateOf(0f) }

    LaunchedEffect(mode, palette, speed, intensity) {
        var last = 0L
        while (true) {
            androidx.compose.runtime.withFrameNanos { now ->
                if (last != 0L) {
                    val dt = ((now - last).coerceAtMost(80_000_000L)) / 1_000_000_000f
                    // speed 0..255 -> 0.25x .. 2.0x
                    val factor = 0.25f + (speed.coerceIn(0, 255) / 255f) * 1.75f
                    time += dt * factor
                }
                last = now
            }
        }
    }

    // `time` is read inside the draw lambda, not in composition: a frame tick
    // only redraws the canvas instead of recomposing this composable 60x/s.
    Canvas(modifier = modifier.size(size.dp)) {
        val colors = px?.takeIf { it.isNotEmpty() } ?: RingMath.colors(mode, palette, time, intensity)
        val center = Offset(this.size.width / 2f, this.size.height / 2f)
        val radius = this.size.minDimension * 0.30f
        val dot = this.size.minDimension * 0.085f

        // faint backing ring
        drawCircle(
            color = Color(0xFF1A1A20),
            radius = radius,
            center = center,
            style = androidx.compose.ui.graphics.drawscope.Stroke(width = 2f),
        )

        colors.forEachIndexed { i, color ->
            val angle = (-90f + i * (360f / colors.size)) * (Math.PI / 180f)
            val p = Offset(
                x = center.x + cos(angle).toFloat() * radius,
                y = center.y + sin(angle).toFloat() * radius,
            )
            // soft halo
            drawCircle(color = color.copy(alpha = 0.25f), radius = dot * 1.9f, center = p)
            drawCircle(color = color, radius = dot, center = p)
        }
    }
}
