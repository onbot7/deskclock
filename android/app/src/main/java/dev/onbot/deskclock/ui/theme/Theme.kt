package dev.onbot.deskclock.ui.theme

import androidx.compose.foundation.shape.CornerSize
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.net.BridgeState

/** The live accent: whatever the clock is set to (config "accent"). */
val LocalAccent = staticCompositionLocalOf { MetroMagenta }

/* Metro has no rounded corners anywhere. */
private val SquareShapes = Shapes(
    extraSmall = androidx.compose.foundation.shape.RoundedCornerShape(CornerSize(0)),
    small = androidx.compose.foundation.shape.RoundedCornerShape(CornerSize(0)),
    medium = androidx.compose.foundation.shape.RoundedCornerShape(CornerSize(0)),
    large = androidx.compose.foundation.shape.RoundedCornerShape(CornerSize(0)),
    extraLarge = androidx.compose.foundation.shape.RoundedCornerShape(CornerSize(0)),
)

private fun scheme(accent: Color) = darkColorScheme(
    primary = accent,
    onPrimary = Color.White,
    primaryContainer = accent,
    onPrimaryContainer = Color.White,
    secondary = accent,
    onSecondary = Color.White,
    tertiary = accent,
    background = Ink,
    onBackground = TextPrimary,
    surface = Ink,
    onSurface = TextPrimary,
    surfaceVariant = Surface2,
    onSurfaceVariant = TextMuted,
    surfaceContainerLowest = Ink,
    surfaceContainerLow = Ink,
    surfaceContainer = Surface2,
    surfaceContainerHigh = Surface2,
    surfaceContainerHighest = Surface3,
    inverseSurface = Color.White,
    inverseOnSurface = Ink,
    outline = Outline,
    outlineVariant = Surface3,
    error = Bad,
    onError = Color.White,
)

@Composable
fun DeskClockTheme(content: @Composable () -> Unit) {
    val cfg by BridgeState.config.collectAsStateWithLifecycle()
    val status by BridgeState.status.collectAsStateWithLifecycle()
    // /status carries the live accent (wallpaper-derived when auto), polled
    // every few seconds, so a new wallpaper re-themes the app on its own.
    val target = parseHexColor(status?.accent ?: cfg?.accent)
    val accent by androidx.compose.animation.animateColorAsState(
        target, androidx.compose.animation.core.tween(600), label = "accent")
    androidx.compose.runtime.CompositionLocalProvider(LocalAccent provides accent) {
        MaterialTheme(
            colorScheme = scheme(accent),
            typography = DeskTypography,
            shapes = SquareShapes,
            content = content,
        )
    }
}
