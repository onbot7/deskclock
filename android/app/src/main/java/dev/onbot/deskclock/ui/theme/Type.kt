package dev.onbot.deskclock.ui.theme

import androidx.compose.material3.Typography
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp
import dev.onbot.deskclock.R

/* Selawik is Microsoft's open-licence (OFL) metric twin of Segoe UI, the
 * Metro typeface. The clock's firmware fonts are generated from it too. */
val Selawik = FontFamily(
    Font(R.font.selawik_light, FontWeight.Light),
    Font(R.font.selawik_regular, FontWeight.Normal),
    Font(R.font.selawik_semibold, FontWeight.SemiBold),
    Font(R.font.selawik_bold, FontWeight.Bold),
)

private fun s(size: Int, weight: FontWeight, line: Int = (size * 1.2).toInt(), track: Double = 0.0) =
    TextStyle(fontFamily = Selawik, fontWeight = weight, fontSize = size.sp,
        lineHeight = line.sp, letterSpacing = track.sp)

/* WP7 type ramp: pivot headers 60 light, page titles 48 light, list titles
 * 32 semilight, body 20/17, subtle 15, app title 13 caps. */
val DeskTypography = Typography(
    displayLarge = s(60, FontWeight.Light, 64, -1.5),
    displayMedium = s(48, FontWeight.Light, 52, -1.0),
    displaySmall = s(36, FontWeight.Light, 40, -0.5),
    headlineLarge = s(32, FontWeight.Light, 36),
    headlineMedium = s(28, FontWeight.Light, 32),
    headlineSmall = s(24, FontWeight.Normal, 28),
    titleLarge = s(22, FontWeight.Normal, 26),
    titleMedium = s(18, FontWeight.SemiBold, 22),
    titleSmall = s(16, FontWeight.SemiBold, 20),
    bodyLarge = s(18, FontWeight.Normal, 24),
    bodyMedium = s(16, FontWeight.Normal, 22),
    bodySmall = s(14, FontWeight.Normal, 18),
    labelLarge = s(16, FontWeight.SemiBold, 20),
    labelMedium = s(14, FontWeight.SemiBold, 18),
    labelSmall = s(12, FontWeight.SemiBold, 16, 1.2),
)
