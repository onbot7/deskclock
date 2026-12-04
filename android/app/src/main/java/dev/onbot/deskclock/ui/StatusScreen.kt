package dev.onbot.deskclock.ui

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.basicMarquee
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import dev.onbot.deskclock.ui.metro.metroEnter
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Refresh
import androidx.compose.material3.AlertDialog
import dev.onbot.deskclock.ui.metro.MetroFilledButton as Button
import dev.onbot.deskclock.ui.metro.MetroFilledButton as FilledTonalButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import dev.onbot.deskclock.ui.metro.MetroButton as OutlinedButton
import androidx.compose.material3.Text
import dev.onbot.deskclock.ui.metro.MetroTextButton as TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.repeatOnLifecycle
import dev.onbot.deskclock.data.CmdBody
import dev.onbot.deskclock.data.Status
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.net.ConnectionState
import dev.onbot.deskclock.ui.theme.Bad
import dev.onbot.deskclock.ui.theme.Good
import dev.onbot.deskclock.ui.theme.Surface3
import dev.onbot.deskclock.ui.theme.TextFaint
import dev.onbot.deskclock.ui.theme.TextMuted
import dev.onbot.deskclock.ui.theme.Warn
import dev.onbot.deskclock.util.formatDuration
import dev.onbot.deskclock.util.formatUptime
import dev.onbot.deskclock.util.relativeTime
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

@OptIn(ExperimentalFoundationApi::class)
@Composable
fun StatusScreen(
    modifier: Modifier = Modifier,
    snackbar: (String) -> Unit,
    onOpenDiagnostics: () -> Unit,
    /** Now playing tile: opens the LED page (song effect and its sync). */
    onOpenLed: () -> Unit = {},
) {
    val context = androidx.compose.ui.platform.LocalContext.current
    val scope = rememberCoroutineScope()

    val status by BridgeState.status.collectAsStateWithLifecycle()
    val connection by BridgeState.connection.collectAsStateWithLifecycle()
    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val lastError by BridgeState.lastError.collectAsStateWithLifecycle()
    val lastStatusAt by BridgeState.lastStatusAt.collectAsStateWithLifecycle()
    val lastNotifyAt by BridgeState.lastNotifyAt.collectAsStateWithLifecycle()
    val lastArtAt by BridgeState.lastArtAt.collectAsStateWithLifecycle()
    val mediaAccess by BridgeState.mediaAccess.collectAsStateWithLifecycle()

    var confirmReboot by remember { mutableStateOf(false) }
    var tick by remember { mutableIntStateOf(0) }

    val lifecycle = LocalLifecycleOwner.current.lifecycle
    LaunchedEffect(Unit) {
        lifecycle.repeatOnLifecycle(Lifecycle.State.RESUMED) {
            while (true) {
                delay(2_000)
                tick++
            }
        }
    }

    // Re-check after the user returns from the system permission page.
    val notifyAccess = remember(tick) { dev.onbot.deskclock.service.NotifyListener.isEnabled(context) }

    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 16.dp, vertical = 12.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        // -- live tiles (WP7 start screen) ----------------------------------
        StatusTiles(
            status = status,
            online = connection == ConnectionState.CONNECTED,
            onDiagnostics = onOpenDiagnostics,
            onOpenLed = onOpenLed,
        )

        // -- connection: one compact line, tap to refresh --------------------
        Row(
            Modifier.fillMaxWidth().clickable {
                val ep = endpoint ?: return@clickable
                scope.launch {
                    runCatching { Api.status(ep) }
                        .onSuccess {
                            BridgeState.status.value = it
                            BridgeState.lastStatusAt.value = System.currentTimeMillis()
                            BridgeState.connection.value = ConnectionState.CONNECTED
                            BridgeState.lastError.value = null
                        }
                        .onFailure { snackbar("Refresh failed: ${it.message}") }
                }
            }.padding(vertical = 6.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            StatusDot(connectionColor(connection), 10)
            Spacer(Modifier.width(10.dp))
            Column(Modifier.weight(1f)) {
                Text(connectionLabel(connection).lowercase(), style = MaterialTheme.typography.headlineSmall)
                Text(
                    listOfNotNull(endpoint?.display, status?.let { "${it.rssi} dBm" },
                        "updated ${relativeTime(lastStatusAt)}").joinToString(" \u00B7 "),
                    style = MaterialTheme.typography.bodySmall, color = TextMuted,
                )
                if (lastError != null && connection != ConnectionState.CONNECTED) {
                    Text(lastError.orEmpty(), style = MaterialTheme.typography.bodySmall, color = Bad)
                }
            }
            Text("refresh", style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.primary)
        }

        // -- warnings -------------------------------------------------------
        if (!mediaAccess || !notifyAccess) {
            SectionCard {
                Text(
                    text = if (!notifyAccess) {
                        "Notification access is off. Media and notifications will not reach the clock."
                    } else {
                        "Media session access is unavailable. Toggle notification access off and on."
                    },
                    style = MaterialTheme.typography.bodyMedium,
                    color = Warn,
                )
                Spacer(Modifier.height(10.dp))
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    FilledTonalButton(onClick = onOpenDiagnostics) { Text("Diagnostics") }
                    OutlinedButton(
                        onClick = {
                            dev.onbot.deskclock.service.NotifyListener.openSettings(context)
                        },
                    ) { Text("Grant access") }
                }
            }
        }

        // -- actions --------------------------------------------------------
        SectionCard(title = "ACTIONS") {
            // Showcase: the clock counts down 3 s, tours every feature, ends on "thank you!"
            Button(onClick = {
                val ep = endpoint ?: return@Button
                scope.launch {
                    runCatching { Api.cmd(ep, CmdBody(showcase = true)) }
                        .onSuccess { snackbar("Showcase starting on the clock. Tap the pad to stop.") }
                        .onFailure { snackbar("Failed: ${it.message}") }
                }
            }) { Text("showcase") }
            Spacer(Modifier.height(8.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(
                    onClick = {
                        val ep = endpoint ?: return@Button
                        scope.launch {
                            runCatching { Api.cmd(ep, CmdBody(testAlert = "nearby")) }
                                .onSuccess {
                                    // Pull immediately so the new quake card appears
                                    // without waiting for the next 5 s poll.
                                    runCatching { Api.status(ep) }.onSuccess { fresh ->
                                        BridgeState.status.value = fresh
                                        BridgeState.lastStatusAt.value = System.currentTimeMillis()
                                    }
                                    snackbar("Test alert sent")
                                }
                                .onFailure { snackbar("Failed: ${it.message}") }
                        }
                    },
                    modifier = Modifier.weight(1f),
                ) { Text("Test quake alert") }

                OutlinedButton(
                    onClick = { confirmReboot = true },
                    modifier = Modifier.weight(1f),
                ) { Text("Reboot device") }
            }
        }
    }

    if (confirmReboot) {
        AlertDialog(
            onDismissRequest = { confirmReboot = false },
            title = { Text("Reboot the clock?") },
            text = { Text("The display will go dark for a few seconds while it restarts.") },
            confirmButton = {
                TextButton(
                    onClick = {
                        confirmReboot = false
                        val ep = endpoint ?: return@TextButton
                        scope.launch {
                            runCatching { Api.cmd(ep, CmdBody(reboot = true)) }
                                .onSuccess { snackbar("Reboot requested") }
                                .onFailure { snackbar("Failed: ${it.message}") }
                        }
                    },
                ) { Text("Reboot") }
            },
            dismissButton = {
                TextButton(onClick = { confirmReboot = false }) { Text("Cancel") }
            },
        )
    }
}

@Composable
private fun ArtPlaceholder(title: String) {
    Box(
        modifier = Modifier
            .size(56.dp)
            .clip(RoundedCornerShape(12.dp))
            .background(Surface3),
        contentAlignment = Alignment.Center,
    ) {
        Text(
            text = title.take(1).uppercase(),
            style = MaterialTheme.typography.headlineSmall,
            color = MaterialTheme.colorScheme.primary,
        )
    }
}

private fun connectionColor(state: ConnectionState) = when (state) {
    ConnectionState.CONNECTED -> Good
    ConnectionState.CONNECTING -> Warn
    ConnectionState.ERROR -> Bad
    ConnectionState.DISCONNECTED -> TextFaint
}

private fun connectionLabel(state: ConnectionState) = when (state) {
    ConnectionState.CONNECTED -> "Connected"
    ConnectionState.CONNECTING -> "Connecting…"
    ConnectionState.ERROR -> "Connected, last poll failed"
    ConnectionState.DISCONNECTED -> "Not connected"
}


/** Live tile flipping between two faces every [period] ms (WP8 "flip"). */
@Composable
private fun FlipTile(
    label: String, modifier: Modifier, color: androidx.compose.ui.graphics.Color,
    period: Long = 6000L, front: @Composable () -> Unit, back: (@Composable () -> Unit)?,
) {
    var flipped by remember { mutableStateOf(false) }
    if (back != null) LaunchedEffect(Unit) { while (true) { delay(period); flipped = !flipped } }
    val rot by androidx.compose.animation.core.animateFloatAsState(
        if (flipped) 180f else 0f, androidx.compose.animation.core.tween(650), label = "flip")
    dev.onbot.deskclock.ui.metro.MetroTile(
        label = label, color = color,
        modifier = modifier.graphicsLayer { rotationX = rot; cameraDistance = 14f * density },
    ) {
        // the face flips halfway through the turn; un-mirror the back
        Box(Modifier.graphicsLayer { rotationX = if (rot > 90f) 180f else 0f }) {
            if (rot > 90f && back != null) back() else front()
        }
    }
}

/** WP8 start screen: 3 columns, compact medium tiles, two wide tiles. */
@Composable
private fun StatusTiles(
    status: dev.onbot.deskclock.data.Status?,
    online: Boolean,
    onDiagnostics: () -> Unit,
    onOpenLed: () -> Unit,
) {
    val gap = 6.dp
    val accent = MaterialTheme.colorScheme.primary
    val h = 108.dp
    Column(verticalArrangement = Arrangement.spacedBy(gap)) {
        Row(Modifier.metroEnter(1), horizontalArrangement = Arrangement.spacedBy(gap)) {
            dev.onbot.deskclock.ui.metro.MetroTile("desk clock", Modifier.weight(2f).height(h), onClick = onDiagnostics) {
                Text(if (online) "online" else "offline", style = MaterialTheme.typography.headlineLarge)
                Text("${status?.ssid ?: "-"} \u00B7 ${status?.rssi ?: 0} dBm", style = MaterialTheme.typography.bodySmall)
            }
            val w = status?.weather
            FlipTile("weather", Modifier.weight(1f).height(h), accent,
                front = {
                    Text(if (w != null) "${(w.tempC + .5f).toInt()}\u00B0" else "--", style = MaterialTheme.typography.displayMedium)
                },
                back = w?.aqi?.let { a -> {
                    Column { Text("$a", style = MaterialTheme.typography.displaySmall); Text("air", style = MaterialTheme.typography.bodySmall) }
                } })
        }
        Row(Modifier.metroEnter(2), horizontalArrangement = Arrangement.spacedBy(gap)) {
            val q = status?.quake
            val qc = when {
                q == null -> accent
                (q.mmi ?: q.estMmi) >= 6 -> Bad
                (q.mmi ?: q.estMmi) >= 4 -> Warn
                else -> accent
            }
            FlipTile("seismic", Modifier.weight(1f).height(h), qc, period = 7000L,
                front = { Text(q?.let { "%.1f".format(it.mag) } ?: "--", style = MaterialTheme.typography.displayMedium) },
                back = q?.let { qq -> { Text(qq.label(), style = MaterialTheme.typography.bodySmall, maxLines = 4) } })
            val m = status?.media
            dev.onbot.deskclock.ui.metro.MetroTile("now playing", Modifier.weight(2f).height(h),
                onClick = if (m != null && m.playing) onOpenLed else null) {
                Text(if (m != null && m.title.isNotBlank()) m.title else "nothing playing",
                    style = MaterialTheme.typography.titleLarge, maxLines = 2,
                    overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis)
                if (m != null && m.artist.isNotBlank()) Text(m.artist, style = MaterialTheme.typography.bodySmall, maxLines = 1)
            }
        }
        Row(Modifier.metroEnter(3), horizontalArrangement = Arrangement.spacedBy(gap)) {
            dev.onbot.deskclock.ui.metro.MetroTile("memory", Modifier.weight(1f).height(h)) {
                Text(if (status != null) "${status.heapFree / 1024}" else "--", style = MaterialTheme.typography.displayMedium)
            }
            dev.onbot.deskclock.ui.metro.MetroTile("uptime", Modifier.weight(1f).height(h)) {
                Text(status?.let { formatUptime(it.uptimeS) } ?: "--", style = MaterialTheme.typography.headlineLarge)
            }
            dev.onbot.deskclock.ui.metro.MetroTile("slide", Modifier.weight(1f).height(h)) {
                Text(status?.slideName?.lowercase()?.ifBlank { "-" } ?: "-", style = MaterialTheme.typography.titleLarge, maxLines = 2)
            }
        }
    }
}
