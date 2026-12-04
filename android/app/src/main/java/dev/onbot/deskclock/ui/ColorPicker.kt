package dev.onbot.deskclock.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.positionChange
import kotlin.math.abs
import androidx.compose.ui.unit.dp

/**
 * LED colour field: hue left to right, saturation top (full colour) to
 * bottom (white). Brightness isn't here, the ring has its own. [onChange]
 * fires continuously while dragging (send it live); [onDone] when the finger
 * lifts (save it).
 *
 * The field sits in a scrolling page: a drag that starts mostly up or down
 * is left to the page and picks nothing. Taps and sideways drags pick.
 * [onDone] only fires for a pick that finished, never for a cancelled one.
 */
@Composable
fun LedColorField(
    initial: Int,
    onChange: (Int) -> Unit,
    onDone: (Int) -> Unit,
    modifier: Modifier = Modifier,
) {
    val hsv = remember(initial) { FloatArray(3).also { android.graphics.Color.colorToHSV(initial, it) } }
    var hue by remember(initial) { mutableFloatStateOf(hsv[0]) }
    var sat by remember(initial) { mutableFloatStateOf(hsv[1]) }
    fun color() = android.graphics.Color.HSVToColor(floatArrayOf(hue, sat, 1f))
    fun at(p: Offset, w: Float, h: Float) {
        hue = (p.x / w).coerceIn(0f, 1f) * 360f
        sat = 1f - (p.y / h).coerceIn(0f, 1f)
    }
    val hues = remember { List(13) { Color.hsv(it * 30f % 360f, 1f, 1f) } }
    Canvas(
        modifier
            .fillMaxWidth()
            .height(160.dp)
            // keyed on initial: hue/sat are re-made when it changes
            .pointerInput(initial) {
                awaitEachGesture {
                    val w = size.width.toFloat()
                    val h = size.height.toFloat()
                    val down = awaitFirstDown(requireUnconsumed = true)
                    val slop = viewConfiguration.touchSlop
                    var moved = Offset.Zero
                    var dragging = false
                    while (true) {
                        val ev = awaitPointerEvent()
                        val c = ev.changes.firstOrNull { it.id == down.id } ?: break   // cancelled
                        if (!c.pressed) {
                            if (c.isConsumed) break                                      // taken elsewhere
                            if (!dragging) at(down.position, w, h)                       // a tap
                            else at(c.position, w, h)
                            c.consume()
                            onChange(color()); onDone(color())
                            break
                        }
                        if (dragging) {
                            c.consume()
                            at(c.position, w, h)
                            onChange(color())
                            continue
                        }
                        if (c.isConsumed) break                                          // the page scrolls
                        moved += c.positionChange()
                        if (moved.getDistance() > slop) {
                            if (abs(moved.x) <= abs(moved.y)) break                      // vertical: let the page scroll
                            dragging = true
                            c.consume()
                            at(c.position, w, h)
                            onChange(color())
                        }
                    }
                }
            },
    ) {
        drawRect(Brush.horizontalGradient(hues))
        drawRect(Brush.verticalGradient(listOf(Color.Transparent, Color.White)))
        val c = Offset(hue / 360f * size.width, (1f - sat) * size.height)
        drawCircle(Color.Black, radius = 13f, center = c, style = Stroke(width = 4f))
        drawCircle(Color.White, radius = 10f, center = c, style = Stroke(width = 3f))
    }
}
