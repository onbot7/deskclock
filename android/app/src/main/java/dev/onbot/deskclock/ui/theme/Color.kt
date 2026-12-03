package dev.onbot.deskclock.ui.theme

import androidx.compose.ui.graphics.Color

/* Metro (Windows Phone 7 / Zune HD) dark theme. Names kept from the old
 * palette so every screen picks the new values up without edits. */

val MetroMagenta = Color(0xFFEC008C)       // Zune magenta, the default accent
val Amber = MetroMagenta                   // legacy name: "the accent"
val AmberDim = Color(0xFF6E0042)
val AmberSoft = Color(0xFFFF5CB8)

val Ink = Color(0xFF000000)                // pure black background
val Surface1 = Color(0xFF000000)           // Metro has no raised surfaces
val Surface2 = Color(0xFF1F1F1F)           // WP7 message-box / chrome grey
val Surface3 = Color(0xFF333333)
val Outline = Color(0xFFFFFFFF)            // 2 px white borders on controls

val TextPrimary = Color(0xFFFFFFFF)
val TextMuted = Color(0xFF999999)          // WP7 "subtle" text
val TextFaint = Color(0xFF666666)

val Good = Color(0xFF60A917)               // Metro green
val Warn = Color(0xFFF0A30A)               // Metro amber
val Bad = Color(0xFFE51400)                // Metro red

/** The accents Windows Phone 7 shipped with, offered in Settings. */
val MetroAccents: List<Pair<String, Color>> = listOf(
    "magenta" to Color(0xFFEC008C),
    "blue" to Color(0xFF1BA1E2),
    "lime" to Color(0xFFA4C400),
    "teal" to Color(0xFF00ABA9),
    "orange" to Color(0xFFFA6800),
    "red" to Color(0xFFE51400),
    "purple" to Color(0xFFAA00FF),
    "brown" to Color(0xFFA05000),
    "pink" to Color(0xFFF472D0),
    "green" to Color(0xFF339933),
)

fun parseHexColor(hex: String?, fallback: Color = MetroMagenta): Color = runCatching {
    val h = hex!!.removePrefix("#")
    Color(0xFF000000 or h.toLong(16))
}.getOrDefault(fallback)

fun Color.toHex(): String {
    val r = (red * 255).toInt(); val g = (green * 255).toInt(); val b = (blue * 255).toInt()
    return "#%02X%02X%02X".format(r, g, b)
}
