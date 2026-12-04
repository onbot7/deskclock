package dev.onbot.deskclock.util

/** Synced lyrics in LRC form ("[mm:ss.xx] text"), as LRCLIB serves them. */
object Lrc {
    data class Line(val timeMs: Long, val text: String)

    private val tag = Regex("""\[(\d{1,3}):(\d{1,2})(?:[.:](\d{1,3}))?]""")

    /** Timed, non-empty lines sorted by time; metadata tags and untimed text are dropped. */
    fun parse(lrc: String): List<Line> {
        val out = ArrayList<Line>()
        for (raw in lrc.lineSequence()) {
            val tags = tag.findAll(raw).toList()
            if (tags.isEmpty()) continue
            val text = raw.substring(tags.last().range.last + 1).trim()
            if (text.isEmpty()) continue
            for (t in tags) {
                val (m, s, frac) = t.destructured
                val ms = when (frac.length) { 0 -> 0L; 1 -> frac.toLong() * 100; 2 -> frac.toLong() * 10; else -> frac.take(3).toLong() }
                out += Line(m.toLong() * 60_000 + s.toLong() * 1000 + ms, text)
            }
        }
        return out.sortedBy { it.timeMs }
    }

    /** Lines moved by a sync offset (song time = position + offset), so a
     *  positive offset shows each line earlier. Order is kept. */
    fun shifted(lines: List<Line>, offsetMs: Int): List<Line> =
        if (offsetMs == 0) lines else lines.map { it.copy(timeMs = it.timeMs - offsetMs) }

    /** Index of the line being sung at [positionMs], or -1 before the first. */
    fun indexAt(lines: List<Line>, positionMs: Long): Int {
        var lo = 0
        var hi = lines.size - 1
        var ans = -1
        while (lo <= hi) {
            val mid = (lo + hi) ushr 1
            if (lines[mid].timeMs <= positionMs) { ans = mid; lo = mid + 1 } else hi = mid - 1
        }
        return ans
    }
}
