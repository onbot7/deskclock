package dev.onbot.deskclock.util

/**
 * A song's shape from its synced lyrics, for the clock's "song" LED effect:
 * sections (colour per part, the chorus always the same colour) and the
 * start of every line (pulses land on the music, since lines start on it).
 *
 * Keys: 0 = intro / instrumental break, 1 = chorus (lines that repeat in the
 * song), 2, 3, ... = each new verse-like part. No audio and no lookups.
 */
data class SongMap(
    val sections: List<Pair<Long, Int>>,
    val lines: List<Long>,
    val bpm: Double = 0.0,      // the track's tempo when known (own server's /api/bpm)
    val beatOfs: Long = 0,      // where the beat grid starts, lined up with the lyrics
) {

    /** Wire format for POST /media/map: s=ms:key,...&l=ms,...[&b=bpm&o=ms] */
    fun body(): String =
        "s=" + sections.joinToString(",") { "${it.first}:${it.second}" } +
            "&l=" + lines.joinToString(",") +
            (if (bpm > 0) "&b=${"%.3f".format(java.util.Locale.US, bpm)}&o=$beatOfs" else "")

    /** The same map with a tempo, its grid aligned to the lyric lines. */
    fun withTempo(bpm: Double): SongMap = copy(bpm = bpm, beatOfs = beatOffset(lines, bpm))

    companion object {
        private const val INTRO_MS = 4_000L
        private const val MAX_SECTIONS = 48
        private const val MAX_LINES = 160

        private fun norm(s: String) = s.lowercase().filter { it.isLetterOrDigit() }

        /** Phase of the beat grid that best fits the line starts (lines tend
         *  to start on a beat): circular mean of each start's place in its beat. */
        fun beatOffset(lineMs: List<Long>, bpm: Double): Long {
            if (lineMs.isEmpty() || bpm <= 0) return 0
            val period = 60_000.0 / bpm
            var x = 0.0
            var y = 0.0
            for (t in lineMs) {
                val a = (t % period) / period * 2 * Math.PI
                x += Math.cos(a); y += Math.sin(a)
            }
            var phase = Math.atan2(y, x) / (2 * Math.PI)
            if (phase < 0) phase += 1.0
            return Math.round(phase * period) % Math.round(period)
        }

        /** No synced lyrics but a known tempo: one part, beats only. */
        fun tempoOnly(bpm: Double) = SongMap(listOf(0L to 2), emptyList(), bpm, 0)

        fun build(input: List<Lrc.Line>): SongMap? {
            val lines = input.filter { norm(it.text).isNotEmpty() }.sortedBy { it.timeMs }
            if (lines.isEmpty()) return null
            val counts = lines.groupingBy { norm(it.text) }.eachCount()
            val repeated = lines.map { (counts[norm(it.text)] ?: 0) >= 2 }

            val gaps = lines.zipWithNext { a, b -> b.timeMs - a.timeMs }.sorted()
            val median = if (gaps.isEmpty()) 3_000L
                else if (gaps.size % 2 == 1) gaps[gaps.size / 2]
                else (gaps[gaps.size / 2 - 1] + gaps[gaps.size / 2]) / 2
            val lineLen = (median * 22 / 10)              // a line plus a little air
            val breakGap = maxOf(6_000L, lineLen)

            val out = mutableListOf<Pair<Long, Int>>()
            var nextVerse = 2
            fun add(t: Long, key: Int) {
                if (out.isEmpty() || out.last().second != key) out += t to key
            }
            if (lines[0].timeMs > INTRO_MS) add(0, 0)
            for (i in lines.indices) {
                val gapBefore = if (i == 0) 0L else lines[i].timeMs - lines[i - 1].timeMs
                if (i > 0 && gapBefore > breakGap) add(lines[i - 1].timeMs + lineLen, 0)
                val newPart = i == 0 || gapBefore > breakGap || repeated[i] != repeated[i - 1]
                if (newPart) {
                    if (repeated[i]) add(lines[i].timeMs, 1)
                    else add(lines[i].timeMs, nextVerse++)
                }
            }
            return SongMap(out.take(MAX_SECTIONS), lines.map { it.timeMs }.take(MAX_LINES))
        }
    }
}
