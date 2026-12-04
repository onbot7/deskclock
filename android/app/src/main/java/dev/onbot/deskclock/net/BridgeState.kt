package dev.onbot.deskclock.net

import dev.onbot.deskclock.data.DeviceConfig
import dev.onbot.deskclock.data.Endpoint
import dev.onbot.deskclock.data.Status
import kotlinx.coroutines.flow.MutableStateFlow

enum class ConnectionState { DISCONNECTED, CONNECTING, CONNECTED, ERROR }

/**
 * Process-wide, observable device state.
 *
 * The foreground service writes it; Compose reads it. Keeping it in one object
 * means the UI does not need to bind to the service just to show a status card.
 */
object BridgeState {
    val endpoint = MutableStateFlow<Endpoint?>(null)
    val status = MutableStateFlow<Status?>(null)
    val config = MutableStateFlow<DeviceConfig?>(null)
    val connection = MutableStateFlow(ConnectionState.DISCONNECTED)
    val lastError = MutableStateFlow<String?>(null)

    /** Epoch millis of the last successful call, per channel. */
    val lastStatusAt = MutableStateFlow(0L)
    val lastNotifyAt = MutableStateFlow(0L)
    val lastArtAt = MutableStateFlow(0L)
    val lastMediaAt = MutableStateFlow(0L)
    /** Last quake push to the clock, and why the last attempt failed (null = fine). */
    val lastQuakeAt = MutableStateFlow(0L)
    val quakeError = MutableStateFlow<String?>(null)

    /** True once the notification listener permission is granted and sessions work. */
    val mediaAccess = MutableStateFlow(false)

    val serviceRunning = MutableStateFlow(false)

    /** What drives the ring's "song" effect for the current track:
     *  "lyrics" (synced lyrics map), "beat" (tempo only) or "none". */
    val songSource = MutableStateFlow<String?>(null)

    /** The phone player's position as last read (MediaWatcher), for tap tempo. */
    val playhead = MutableStateFlow<dev.onbot.deskclock.util.Playhead?>(null)

    /** Saved live sync of the current track; the lyric lines follow its offset. */
    val trackSync = MutableStateFlow(dev.onbot.deskclock.util.TrackSync())
    /** Track key (SongSync.trackKey) that [trackSync] belongs to. */
    val trackSyncKey = MutableStateFlow<String?>(null)

    fun reset() {
        status.value = null
        connection.value = ConnectionState.DISCONNECTED
        lastError.value = null
        lastStatusAt.value = 0L
    }

    /** Packages seen posting notifications (before allowlist filtering), so
     * apps without a launcher icon can still be picked in the allowlist. */
    val notifiers = kotlinx.coroutines.flow.MutableStateFlow<Set<String>>(emptySet())
    fun sawNotifier(pkg: String) {
        if (pkg !in notifiers.value) notifiers.value = notifiers.value + pkg
    }
}
