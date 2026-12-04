package dev.onbot.deskclock.util

/**
 * Per-track live sync for the ring's "song" effect and the lyric lines.
 *
 * Offset sense, shared with the clock: song time = player position + offset.
 * A positive offset makes lights and lyrics come earlier.
 */
object SongSync {
    const val OFFSET_LIMIT = 10_000
    const val MIN_TAPS = 4
    /** A pause longer than this between taps starts a new series. */
    const val TAP_GAP_MS = 2_500L

    /** Storage key for a track: "artist|title", trimmed and lower case. */
    fun trackKey(artist: String, title: String): String? {
        val t = title.trim().lowercase()
        if (t.isEmpty()) return null
        return artist.trim().lowercase() + "|" + t
    }

    fun clampOffset(ms: Int): Int = ms.coerceIn(-OFFSET_LIMIT, OFFSET_LIMIT)

    /** Adds a tap at [nowMs] (monotonic clock), starting over after a long pause. */
    fun addTap(taps: List<Long>, nowMs: Long): List<Long> {
        val last = taps.lastOrNull()
        return if (last == null || nowMs - last > TAP_GAP_MS || nowMs < last) listOf(nowMs)
        else (taps + nowMs).takeLast(16)
    }

    /** Tempo from the taps: 60000 / median interval. Null with fewer than
     *  [MIN_TAPS] taps or outside 40..240 BPM. */
    fun tapBpm(taps: List<Long>): Double? {
        if (taps.size < MIN_TAPS) return null
        val gaps = taps.zipWithNext { a, b -> b - a }.filter { it > 0 }.sorted()
        if (gaps.isEmpty()) return null
        val mid = gaps.size / 2
        val median = if (gaps.size % 2 == 1) gaps[mid].toDouble() else (gaps[mid - 1] + gaps[mid]) / 2.0
        val bpm = 60_000.0 / median
        if (bpm < 40.0 || bpm > 240.0) return null
        return Math.round(bpm * 10) / 10.0
    }

    /** Where the last tap falls in song time. */
    fun tapPhase(positionAtLastTapMs: Long, offsetMs: Int): Long =
        (positionAtLastTapMs + offsetMs).coerceAtLeast(0L)
}

/** What is saved per track. bpm 0 = no tapped tempo. */
data class TrackSync(val offsetMs: Int = 0, val bpm: Double = 0.0, val phaseMs: Long = 0) {
    val isDefault: Boolean get() = offsetMs == 0 && bpm == 0.0

    fun encode(): String = "$offsetMs,$bpm,$phaseMs"

    companion object {
        fun decode(s: String?): TrackSync {
            val p = s?.split(',') ?: return TrackSync()
            if (p.size != 3) return TrackSync()
            val o = p[0].trim().toIntOrNull() ?: return TrackSync()
            val b = p[1].trim().toDoubleOrNull() ?: return TrackSync()
            val ph = p[2].trim().toLongOrNull() ?: return TrackSync()
            return TrackSync(SongSync.clampOffset(o), if (b in 40.0..240.0) b else 0.0, ph.coerceAtLeast(0))
        }
    }
}

/** The player's position as last seen, to work out the position now. */
data class Playhead(
    val trackKey: String?,
    val positionMs: Long,
    val atElapsedMs: Long,
    val rate: Float,
    val playing: Boolean,
) {
    fun positionAt(nowElapsedMs: Long): Long =
        if (!playing) positionMs
        else positionMs + ((nowElapsedMs - atElapsedMs).coerceAtLeast(0) * rate).toLong()
}
