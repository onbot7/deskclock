package dev.onbot.deskclock.ui

import android.os.SystemClock
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.data.SettingsStore
import dev.onbot.deskclock.data.SongStatus
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.ui.metro.MetroButton
import dev.onbot.deskclock.ui.metro.MetroFilledButton
import dev.onbot.deskclock.ui.metro.MetroHint
import dev.onbot.deskclock.ui.theme.TextFaint
import dev.onbot.deskclock.ui.theme.TextMuted
import dev.onbot.deskclock.util.SongSync
import dev.onbot.deskclock.util.TrackSync
import kotlinx.coroutines.launch

/**
 * Live sync for the "song" effect: nudge the offset by ear, tap the beat.
 * Both are saved per track on the phone and sent again when the track
 * plays next time (MediaWatcher). The offset also moves the lyric lines.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun SongSyncCard(snackbar: (String) -> Unit) {
    val context = LocalContext.current
    val settings = remember { SettingsStore(context) }
    val scope = rememberCoroutineScope()
    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val playhead by BridgeState.playhead.collectAsStateWithLifecycle()
    val storedSync by BridgeState.trackSync.collectAsStateWithLifecycle()
    val storedKey by BridgeState.trackSyncKey.collectAsStateWithLifecycle()
    val status by BridgeState.status.collectAsStateWithLifecycle()

    val key = playhead?.trackKey
    val sync = if (key != null && key == storedKey) storedSync else TrackSync()
    var taps by remember(key) { mutableStateOf(emptyList<Long>()) }

    fun update(next: TrackSync, offsetMs: Int? = null, bpm: Double? = null, phaseMs: Long? = null) {
        val k = key ?: run { snackbar("Nothing playing"); return }
        BridgeState.trackSync.value = next
        BridgeState.trackSyncKey.value = k
        scope.launch {
            runCatching { settings.saveTrackSync(k, next) }
            val ep = endpoint ?: return@launch
            runCatching { Api.mediaSync(ep, offsetMs, bpm, phaseMs) }
                .onFailure { snackbar("Sync failed: ${it.message}") }
        }
    }

    fun nudge(deltaMs: Int) {
        val o = SongSync.clampOffset(sync.offsetMs + deltaMs)
        update(sync.copy(offsetMs = o), offsetMs = o)
    }

    fun tap() {
        val now = SystemClock.elapsedRealtime()
        taps = SongSync.addTap(taps, now)
        val bpm = SongSync.tapBpm(taps) ?: return
        val pos = playhead?.positionAt(now) ?: return
        val phase = SongSync.tapPhase(pos, sync.offsetMs)
        update(sync.copy(bpm = bpm, phaseMs = phase), bpm = bpm, phaseMs = phase)
    }

    SectionCard(title = "SONG SYNC") {
        Text(
            "Lights or lyrics off the beat? Nudge until they match. Saved for this song.",
            style = MaterialTheme.typography.bodySmall, color = TextMuted,
        )
        Spacer(Modifier.height(8.dp))
        Text("Offset ${formatOffset(sync.offsetMs)}", style = MaterialTheme.typography.titleMedium)
        Spacer(Modifier.height(6.dp))
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            listOf(-500, -100, -20, 20, 100, 500).forEach { d ->
                MetroButton(onClick = { nudge(d) }, enabled = key != null) { Text("%+d".format(d)) }
            }
            MetroButton(onClick = { update(sync.copy(offsetMs = 0), offsetMs = 0) },
                enabled = key != null && sync.offsetMs != 0) { Text("Reset") }
        }
        Spacer(Modifier.height(4.dp))
        Text("Plus: lights and lyrics come earlier. Minus: later.",
            style = MaterialTheme.typography.bodySmall, color = TextFaint)

        Spacer(Modifier.height(12.dp))
        Text("Tap tempo", style = MaterialTheme.typography.titleMedium)
        Spacer(Modifier.height(6.dp))
        MetroFilledButton(
            onClick = ::tap,
            enabled = key != null && playhead?.playing == true,
            modifier = Modifier.fillMaxWidth().height(96.dp),
        ) { Text("TAP", style = MaterialTheme.typography.headlineMedium) }
        Spacer(Modifier.height(6.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(
                tapText(taps.size, sync.bpm),
                style = MaterialTheme.typography.bodyMedium,
                modifier = Modifier.weight(1f),
            )
            MetroButton(
                onClick = { taps = emptyList(); update(sync.copy(bpm = 0.0, phaseMs = 0), bpm = 0.0) },
                enabled = key != null && sync.bpm > 0,
            ) { Text("Clear") }
        }
        Spacer(Modifier.height(8.dp))
        MetroHint(songStatusText(status?.song))
    }
}

internal fun formatOffset(ms: Int): String = if (ms == 0) "0 ms" else "%+d ms".format(ms)

internal fun tapText(taps: Int, bpm: Double): String = when {
    taps in 1 until SongSync.MIN_TAPS -> "$taps of ${SongSync.MIN_TAPS} taps"
    bpm > 0 -> "%.1f BPM".format(bpm)
    else -> "Tap along with the beat, 4 taps or more"
}

/** One line from /status.song: what the clock holds for the song effect. */
internal fun songStatusText(song: SongStatus?): String {
    if (song == null) return "Clock: no song info"
    val parts = mutableListOf("map " + if (song.map) "yes" else "no")
    if (song.map) parts += "${song.sections} parts, ${song.lines} lines"
    parts += if (song.bpm > 0) "%.1f BPM".format(song.bpm) else "no tempo"
    parts += "offset " + formatOffset(song.offsetMs)
    return "Clock: " + parts.joinToString(", ")
}
