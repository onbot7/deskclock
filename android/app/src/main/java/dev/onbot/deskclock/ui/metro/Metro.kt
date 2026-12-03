package dev.onbot.deskclock.ui.metro

import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.animateDpAsState
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import kotlinx.coroutines.launch
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.waitForUpOrCancellation
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.defaultMinSize
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Icon
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.LocalTextStyle
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.composed
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import dev.onbot.deskclock.ui.theme.LocalAccent
import dev.onbot.deskclock.ui.theme.Surface2
import dev.onbot.deskclock.ui.theme.TextFaint
import dev.onbot.deskclock.ui.theme.TextMuted

/* ---------------------------------------------------------------------------
 * Windows Phone 7 "tilt": a pressed element leans away from the finger
 * (up to ~10 deg) and sinks slightly. Observes touches without consuming
 * them, so it composes with clickable/sliders.
 * ------------------------------------------------------------------------- */
fun Modifier.metroTilt(enabled: Boolean = true): Modifier = composed {
    if (!enabled) return@composed this
    var size by remember { mutableStateOf(IntSize.Zero) }
    var rx by remember { mutableFloatStateOf(0f) }
    var ry by remember { mutableFloatStateOf(0f) }
    var pressed by remember { mutableStateOf(false) }
    val arx by animateFloatAsState(rx, tween(if (pressed) 60 else 180), label = "rx")
    val ary by animateFloatAsState(ry, tween(if (pressed) 60 else 180), label = "ry")
    val sc by animateFloatAsState(if (pressed) 0.97f else 1f, tween(120), label = "sc")
    this
        .onSizeChanged { size = it }
        .pointerInput(Unit) {
            awaitEachGesture {
                val down = awaitFirstDown(requireUnconsumed = false)
                if (size.width > 0 && size.height > 0) {
                    val nx = (down.position.x / size.width - 0.5f) * 2f
                    val ny = (down.position.y / size.height - 0.5f) * 2f
                    ry = nx * 10f
                    rx = -ny * 10f
                }
                pressed = true
                waitForUpOrCancellation()
                pressed = false
                rx = 0f; ry = 0f
            }
        }
        .graphicsLayer {
            rotationX = arx
            rotationY = ary
            scaleX = sc
            scaleY = sc
            cameraDistance = 12f * density
        }
}

/* ---------------------------------------------------------------------------
 * Buttons: square, 2 px white border, white text; pressed = inverted
 * (white fill, black text) exactly like WP7. filled = accent background.
 * ------------------------------------------------------------------------- */
@Composable
fun MetroButton(
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    filled: Boolean = false,
    contentPadding: PaddingValues = PaddingValues(horizontal = 18.dp, vertical = 8.dp),
    content: @Composable RowScope.() -> Unit,
) {
    val accent = LocalAccent.current
    val src = remember { MutableInteractionSource() }
    val pressed by src.collectIsPressedAsState()
    val border = if (enabled) Color.White else TextFaint
    val bg = when {
        !enabled -> Color.Transparent
        pressed -> Color.White
        filled -> accent
        else -> Color.Transparent
    }
    val fg = when {
        !enabled -> TextFaint
        pressed -> Color.Black
        else -> Color.White
    }
    Row(
        modifier = modifier
            .metroTilt(enabled)
            .defaultMinSize(minHeight = 44.dp)
            .border(2.dp, if (filled && enabled && !pressed) accent else border)
            .background(bg)
            .clickable(interactionSource = src, indication = null, enabled = enabled, onClick = onClick)
            .padding(contentPadding),
        horizontalArrangement = Arrangement.Center,
        verticalAlignment = Alignment.CenterVertically,
    ) {
        CompositionLocalProvider(
            LocalContentColor provides fg,
            LocalTextStyle provides MaterialTheme.typography.labelLarge.copy(
                fontWeight = FontWeight.SemiBold, color = fg),
        ) { content() }
    }
}

/** Drop-in for material3 Button (filled = accent). */
@Composable
fun MetroFilledButton(
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    content: @Composable RowScope.() -> Unit,
) = MetroButton(onClick, modifier, enabled, filled = true, content = content)

/** Drop-in for material3 TextButton: an accent text link. */
@Composable
fun MetroTextButton(
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    content: @Composable RowScope.() -> Unit,
) {
    val accent = LocalAccent.current
    Row(
        modifier = modifier
            .metroTilt(enabled)
            .clickable(enabled = enabled, onClick = onClick)
            .padding(horizontal = 8.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        CompositionLocalProvider(
            LocalContentColor provides if (enabled) accent else TextFaint,
            LocalTextStyle provides MaterialTheme.typography.labelLarge.copy(
                color = if (enabled) accent else TextFaint),
        ) { content() }
    }
}

/* ---------------------------------------------------------------------------
 * Chip (replaces FilterChip): square; selected = accent fill, otherwise a
 * subtle 2 px border.
 * ------------------------------------------------------------------------- */
@Composable
fun MetroChip(
    selected: Boolean,
    onClick: () -> Unit,
    label: @Composable () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    leadingIcon: (@Composable () -> Unit)? = null,
) {
    val accent = LocalAccent.current
    val bg by animateColorAsState(if (selected) accent else Color.Transparent, tween(150), label = "chip")
    Row(
        modifier = modifier
            .metroTilt(enabled)
            .defaultMinSize(minHeight = 36.dp)
            .border(2.dp, if (selected) accent else Color(0xFF555555))
            .background(bg)
            .clickable(enabled = enabled, onClick = onClick)
            .padding(horizontal = 12.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        CompositionLocalProvider(
            LocalContentColor provides if (enabled) Color.White else TextFaint,
            LocalTextStyle provides MaterialTheme.typography.bodyMedium,
        ) {
            leadingIcon?.let { it(); Spacer(Modifier.width(6.dp)) }
            label()
        }
    }
}

/* ---------------------------------------------------------------------------
 * WP7 toggle switch: a 2 px white frame, accent fill when on, and a solid
 * white rectangular thumb that slides across.
 * ------------------------------------------------------------------------- */
@Composable
fun MetroToggle(
    checked: Boolean,
    onCheckedChange: ((Boolean) -> Unit)?,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
) {
    val accent = LocalAccent.current
    val x by animateDpAsState(if (checked) 40.dp else 0.dp, tween(140), label = "thumb")
    val fill by animateColorAsState(if (checked) accent else Color.Transparent, tween(140), label = "fill")
    Box(
        modifier = modifier
            .size(width = 58.dp, height = 26.dp)
            .clickable(enabled = enabled && onCheckedChange != null) { onCheckedChange?.invoke(!checked) },
    ) {
        Box(
            Modifier
                .fillMaxWidth()
                .fillMaxHeight()
                .border(2.dp, if (enabled) Color.White else TextFaint)
                .padding(4.dp)
                .background(fill),
        )
        Box(
            Modifier
                .offset(x = x)
                .size(width = 18.dp, height = 26.dp)
                .background(if (enabled) Color.White else TextFaint),
        )
    }
}

/* ---------------------------------------------------------------------------
 * Sections: no cards. A lowercase light header and the content below,
 * separated by whitespace, as in WP7 settings pages.
 * ------------------------------------------------------------------------- */
@Composable
fun MetroSection(
    title: String?,
    modifier: Modifier = Modifier,
    trailing: (@Composable () -> Unit)? = null,
    content: @Composable ColumnScope.() -> Unit,
) {
    Column(modifier.fillMaxWidth().padding(top = 6.dp, bottom = 10.dp)) {
        if (title != null || trailing != null) {
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Text(
                    text = title.orEmpty().lowercase(),
                    style = MaterialTheme.typography.headlineMedium,
                    color = Color.White,
                    modifier = Modifier.weight(1f),
                )
                trailing?.invoke()
            }
            Spacer(Modifier.height(8.dp))
        }
        content()
    }
}

/** Two-line WP7 list item: big title, subtle (or accent) subtitle. */
@Composable
fun MetroListItem(
    title: String,
    subtitle: String? = null,
    modifier: Modifier = Modifier,
    accentSubtitle: Boolean = false,
    onClick: (() -> Unit)? = null,
    trailing: (@Composable () -> Unit)? = null,
) {
    Row(
        modifier = modifier
            .fillMaxWidth()
            .then(if (onClick != null) Modifier.metroTilt().clickable(onClick = onClick) else Modifier)
            .padding(vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.headlineSmall, color = Color.White,
                maxLines = 1, overflow = TextOverflow.Ellipsis)
            if (subtitle != null) {
                Text(subtitle, style = MaterialTheme.typography.bodySmall,
                    color = if (accentSubtitle) LocalAccent.current else TextMuted,
                    maxLines = 2, overflow = TextOverflow.Ellipsis)
            }
        }
        trailing?.invoke()
    }
}

/* ---------------------------------------------------------------------------
 * Live tile: accent square, content top-left, label bottom-left.
 * ------------------------------------------------------------------------- */
@Composable
fun MetroTile(
    label: String,
    modifier: Modifier = Modifier,
    color: Color = LocalAccent.current,
    onClick: (() -> Unit)? = null,
    content: @Composable ColumnScope.() -> Unit,
) {
    Box(
        modifier = modifier
            .metroTilt(onClick != null)
            .background(color)
            .then(if (onClick != null) Modifier.clickable(onClick = onClick) else Modifier)
            .padding(10.dp),
    ) {
        Column(Modifier.fillMaxWidth()) {
            CompositionLocalProvider(LocalContentColor provides Color.White) { content() }
        }
        Text(
            label, style = MaterialTheme.typography.bodySmall, color = Color.White,
            modifier = Modifier.align(Alignment.BottomStart),
            maxLines = 1, overflow = TextOverflow.Ellipsis,
        )
    }
}

/* ---------------------------------------------------------------------------
 * Application bar: WP7's bottom strip of round outlined icon buttons with an
 * ellipsis that reveals their labels.
 * ------------------------------------------------------------------------- */
data class AppBarAction(val icon: ImageVector, val label: String, val onClick: () -> Unit)

@Composable
fun MetroAppBar(actions: List<AppBarAction>, modifier: Modifier = Modifier) {
    var expanded by remember { mutableStateOf(false) }
    Column(
        modifier
            .fillMaxWidth()
            .background(Surface2)
            .navigationBarsPadding(),
    ) {
        Row(
            Modifier.fillMaxWidth().padding(top = 8.dp, bottom = if (expanded) 2.dp else 8.dp),
            horizontalArrangement = Arrangement.Center,
            verticalAlignment = Alignment.Top,
        ) {
            Spacer(Modifier.weight(1f))
            actions.forEach { a ->
                Column(
                    Modifier.width(72.dp).metroTilt().clickable { expanded = false; a.onClick() },
                    horizontalAlignment = Alignment.CenterHorizontally,
                ) {
                    Box(
                        Modifier.size(44.dp).border(2.dp, Color.White, CircleShape),
                        contentAlignment = Alignment.Center,
                    ) { Icon(a.icon, contentDescription = a.label, tint = Color.White, modifier = Modifier.size(22.dp)) }
                    if (expanded) {
                        Text(a.label.lowercase(), style = MaterialTheme.typography.bodySmall.copy(fontSize = 12.sp),
                            color = Color.White, modifier = Modifier.padding(top = 4.dp))
                    }
                }
            }
            Spacer(Modifier.weight(1f))
            Text(
                "•••", color = Color.White, fontSize = 14.sp,
                modifier = Modifier.clickable { expanded = !expanded }.padding(horizontal = 16.dp, vertical = 4.dp),
            )
        }
    }
}

/** WP7 small caps application title shown above pivot / page titles. */
@Composable
fun MetroAppTitle(text: String, modifier: Modifier = Modifier) {
    Text(
        text.uppercase(), style = MaterialTheme.typography.labelSmall.copy(fontSize = 13.sp),
        color = Color.White, modifier = modifier,
    )
}

/** Subtle hint text under controls. */
@Composable
fun MetroHint(text: String, modifier: Modifier = Modifier) {
    Text(text, style = MaterialTheme.typography.bodySmall, color = TextMuted, modifier = modifier)
}


/* ---------------------------------------------------------------------------
 * WP slider: 4 dp track, accent fill, tall square white thumb. Tap or drag
 * anywhere. Drop-in for material3 Slider (value / onValueChange /
 * onValueChangeFinished / valueRange / steps / enabled / modifier).
 * ------------------------------------------------------------------------- */
@Composable
fun MetroSlider(
    value: Float,
    onValueChange: (Float) -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    valueRange: ClosedFloatingPointRange<Float> = 0f..1f,
    steps: Int = 0,
    onValueChangeFinished: (() -> Unit)? = null,
) {
    val accent = LocalAccent.current
    var widthPx by remember { mutableStateOf(1) }
    val span = valueRange.endInclusive - valueRange.start
    val frac = if (span > 0f) ((value - valueRange.start) / span).coerceIn(0f, 1f) else 0f
    fun set(x: Float) {
        var f = (x / widthPx).coerceIn(0f, 1f)
        if (steps > 0) f = Math.round(f * (steps + 1)) / (steps + 1).toFloat()
        onValueChange(valueRange.start + f * span)
    }
    val density = androidx.compose.ui.platform.LocalDensity.current
    Box(
        modifier
            .fillMaxWidth()
            .height(36.dp)
            .onSizeChanged { widthPx = it.width.coerceAtLeast(1) }
            .then(if (!enabled) Modifier else Modifier.pointerInput(valueRange, steps) {
                awaitEachGesture {
                    val down = awaitFirstDown()
                    set(down.position.x)
                    do {
                        val ev = awaitPointerEvent()
                        val c = ev.changes.firstOrNull() ?: break
                        if (c.pressed) { set(c.position.x); c.consume() }
                    } while (c.pressed)
                    onValueChangeFinished?.invoke()
                }
            }),
        contentAlignment = Alignment.CenterStart,
    ) {
        Box(Modifier.fillMaxWidth().height(4.dp).background(if (enabled) Color(0xFF555555) else Color(0xFF333333)))
        Box(Modifier.fillMaxWidth(frac).height(4.dp).background(if (enabled) accent else TextFaint))
        Box(
            Modifier
                .offset(x = with(density) { (frac * widthPx).toDp() } - 5.dp)
                .size(width = 10.dp, height = 26.dp)
                .background(if (enabled) Color.White else TextFaint),
        )
    }
}


/** Metro page-enter: rows slide up 24 dp and fade in, 45 ms apart. */
fun Modifier.metroEnter(index: Int): Modifier = composed {
    val y = remember { androidx.compose.animation.core.Animatable(24f) }
    val a = remember { androidx.compose.animation.core.Animatable(0f) }
    androidx.compose.runtime.LaunchedEffect(Unit) {
        kotlinx.coroutines.delay(45L * index)
        kotlinx.coroutines.coroutineScope {
            launch { y.animateTo(0f, tween(420, easing = androidx.compose.animation.core.CubicBezierEasing(0.1f, 0.9f, 0.2f, 1f))) }
            launch { a.animateTo(1f, tween(240)) }
        }
    }
    graphicsLayer { translationY = y.value * density; alpha = a.value }
}
