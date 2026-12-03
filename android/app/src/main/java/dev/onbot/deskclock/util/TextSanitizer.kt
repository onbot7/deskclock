package dev.onbot.deskclock.util

/**
 * The device font is a subset: ASCII plus Cyrillic (U+0410..U+044F, Ё/ё).
 * LVGL has no emoji glyphs and no Devanagari/Bengali shaping, so anything else
 * renders as tofu. Strip it here, on the phone, where we can also substitute
 * sensible ASCII for typographic punctuation.
 */
object TextSanitizer {

    private val replacements = mapOf(
        '\u2018' to '\'', '\u2019' to '\'', '\u201A' to '\'', '\u201B' to '\'',
        '\u201C' to '"', '\u201D' to '"', '\u201E' to '"', '\u201F' to '"',
        '\u2013' to '-', '\u2014' to '-', '\u2212' to '-', '\u2010' to '-', '\u2011' to '-',
        '\u2026' to '.', '\u00A0' to ' ', '\u2022' to '-', '\u00B7' to '.',
    )

    fun clean(input: String): String {
        if (input.isEmpty()) return input
        val sb = StringBuilder(input.length)
        for (raw in input) {
            val ch = replacements[raw] ?: raw
            if (isSupported(ch)) {
                sb.append(ch)
            } else if (ch.isWhitespace()) {
                sb.append(' ')
            }
        }
        return sb.toString()
            .replace(Regex("\\s+"), " ")
            .trim()
    }

    /** Keep if at least half the visible characters survive. */
    fun cleanOrNull(input: String): String? {
        val out = clean(input)
        val visibleIn = input.count { !it.isWhitespace() }
        val visibleOut = out.count { !it.isWhitespace() }
        if (visibleOut == 0) return null
        if (visibleIn > 0 && visibleOut * 2 < visibleIn) return null
        return out
    }

    private fun isSupported(c: Char): Boolean = when (c.code) {
        in 0x20..0x7E -> true          // printable ASCII
        0x0401, 0x0451 -> true          // Ё ё
        in 0x0410..0x044F -> true       // А..я
        else -> false
    }
}
