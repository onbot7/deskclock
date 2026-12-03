package dev.onbot.deskclock.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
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
import androidx.compose.ui.unit.dp

/**
 * LED colour field: hue left to right, saturation top (full colour) to
 * bottom (white). Brightness isn't here, the ring has its own. [onChange]
 * fires continuously while dragging (send it live); [onDone] when the finger
 * lifts (save it).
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
            .pointerInput(Unit) {
                detectTapGestures { p ->
                    at(p, size.width.toFloat(), size.height.toFloat())
                    onChange(color()); onDone(color())
                }
            }
            .pointerInput(Unit) {
                detectDragGestures(
                    onDragStart = { p -> at(p, size.width.toFloat(), size.height.toFloat()); onChange(color()) },
                    onDragEnd = { onDone(color()) },
                    onDragCancel = { onDone(color()) },
                ) { change, _ ->
                    at(change.position, size.width.toFloat(), size.height.toFloat())
                    onChange(color())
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
