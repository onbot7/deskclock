package dev.onbot.deskclock.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import dev.onbot.deskclock.ui.metro.MetroFilledButton as Button
import androidx.compose.material3.MaterialTheme
import dev.onbot.deskclock.ui.metro.MetroButton as OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import dev.onbot.deskclock.net.Api
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.repeatOnLifecycle
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.net.ConnectionState
import dev.onbot.deskclock.service.ClockService
import dev.onbot.deskclock.service.NotifyListener
import dev.onbot.deskclock.ui.theme.Bad
import dev.onbot.deskclock.ui.theme.Good
import dev.onbot.deskclock.ui.theme.TextFaint
import dev.onbot.deskclock.ui.theme.TextMuted
import dev.onbot.deskclock.ui.theme.Warn
import dev.onbot.deskclock.util.isIgnoringBatteryOptimisations
import dev.onbot.deskclock.util.relativeTime
import dev.onbot.deskclock.util.requestBatteryExemption
import kotlinx.coroutines.delay

private data class Check(
    val label: String,
    val ok: Boolean,
    val detail: String,
    val warnOnly: Boolean = false,
    val action: String? = null,
    val onAction: (() -> Unit)? = null,
)

@Composable
fun DiagnosticsScreen(
    modifier: Modifier = Modifier,
    onOpenSettings: () -> Unit,
) {
    val context = LocalContext.current

    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val connection by BridgeState.connection.collectAsStateWithLifecycle()
    val lastStatusAt by BridgeState.lastStatusAt.collectAsStateWithLifecycle()
    val lastError by BridgeState.lastError.collectAsStateWithLifecycle()
    val lastNotifyAt by BridgeState.lastNotifyAt.collectAsStateWithLifecycle()
    val lastArtAt by BridgeState.lastArtAt.collectAsStateWithLifecycle()
    val lastQuakeAt by BridgeState.lastQuakeAt.collectAsStateWithLifecycle()
    val quakeError by BridgeState.quakeError.collectAsStateWithLifecycle()
    val mediaAccess by BridgeState.mediaAccess.collectAsStateWithLifecycle()
    val serviceRunning by BridgeState.serviceRunning.collectAsStateWithLifecycle()
    val status by BridgeState.status.collectAsStateWithLifecycle()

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

    val checks = remember(tick, endpoint, connection, lastStatusAt, lastError, serviceRunning, lastQuakeAt, quakeError) {
        buildList {
            val notifyAccess = NotifyListener.isEnabled(context)
            val batteryOk = isIgnoringBatteryOptimisations(context)
            val recentlyPolled =
                System.currentTimeMillis() - lastStatusAt < 15_000 && lastStatusAt > 0

            add(
                Check(
                    label = "Device address configured",
                    ok = endpoint != null,
                    detail = endpoint?.display ?: "No address stored",
                    action = if (endpoint == null) "Set" else null,
                    onAction = if (endpoint == null) onOpenSettings else null,
                ),
            )

            add(
                Check(
                    label = "Device reachable",
                    ok = recentlyPolled,
                    detail = if (recentlyPolled) "Last poll ${relativeTime(lastStatusAt)}"
                    else "Last successful poll ${relativeTime(lastStatusAt)}",
                    action = "Retry",
                    onAction = { ClockService.start(context) },
                ),
            )

            add(
                Check(
                    label = "Token accepted",
                    ok = lastError?.contains("401") != true,
                    detail = lastError?.takeIf { it.contains("401") } ?: "No auth errors",
                ),
            )

            add(
                Check(
                    label = "Bridge service running",
                    ok = serviceRunning,
                    detail = if (serviceRunning) "Foreground service active" else "Not started",
                    action = if (serviceRunning) null else "Start",
                    onAction = if (serviceRunning) null else ({ ClockService.start(context) }),
                ),
            )

            add(
                Check(
                    label = "Notification access",
                    ok = notifyAccess,
                    detail = if (notifyAccess) "Granted" else "Off — media and notifications are blind",
                    action = if (notifyAccess) null else "Grant",
                    onAction = if (notifyAccess) null else ({ NotifyListener.openSettings(context) }),
                ),
            )

            add(
                Check(
                    label = "Media sessions readable",
                    ok = mediaAccess,
                    detail = if (mediaAccess) "Session listener attached"
                    else "Unavailable until notification access is granted",
                ),
            )

            add(
                Check(
                    label = "Battery optimisation",
                    ok = batteryOk,
                    detail = if (batteryOk) "Exempt" else "Doze may kill the bridge overnight",
                    action = if (batteryOk) null else "Fix",
                    onAction = if (batteryOk) null else ({ requestBatteryExemption(context) }),
                ),
            )

            add(
                Check(
                    label = "Last notification sent",
                    ok = lastNotifyAt > 0,
                    warnOnly = true,
                    detail = relativeTime(lastNotifyAt),
                ),
            )

            add(
                Check(
                    label = "Last album art upload",
                    ok = lastArtAt > 0,
                    warnOnly = true,
                    detail = relativeTime(lastArtAt),
                ),
            )

            // The clock fetches no quakes itself: this phone is its source.
            add(
                Check(
                    label = "Last earthquake push",
                    ok = lastQuakeAt > 0 && quakeError == null,
                    warnOnly = true,
                    detail = quakeError?.let { "failed: $it" } ?: relativeTime(lastQuakeAt),
                ),
            )
        }
    }

    val failures = checks.count { !it.ok && !it.warnOnly }

    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 16.dp, vertical = 12.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        SectionCard {
            Text(
                text = if (failures == 0) "Everything checks out." else "$failures problem(s) found.",
                style = MaterialTheme.typography.headlineSmall,
                color = if (failures == 0) Good else Bad,
            )
            Text(
                text = "If something is wrong, this is the screen that tells you why — before " +
                    "you start re-flashing firmware.",
                style = MaterialTheme.typography.bodySmall,
                color = TextMuted,
            )
        }

        SectionCard(title = "CHECKS") {
            checks.forEach { check ->
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(vertical = 7.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    StatusDot(
                        color = when {
                            check.ok -> Good
                            check.warnOnly -> Warn
                            else -> Bad
                        },
                        10,
                    )
                    Spacer(Modifier.width(10.dp))
                    Column(Modifier.weight(1f)) {
                        Text(text = check.label, style = MaterialTheme.typography.bodyMedium)
                        Text(
                            text = check.detail,
                            style = MaterialTheme.typography.bodySmall,
                            color = TextFaint,
                        )
                    }
                    if (check.action != null && check.onAction != null) {
                        OutlinedButton(onClick = check.onAction) { Text(check.action) }
                    }
                }
            }
        }

        if (status != null) {
            SectionCard(title = "DEVICE") {
                KeyValueRow("Firmware", status?.fw ?: "-")
                KeyValueRow("Slide", "${status?.slide} · ${status?.slideName}")
                KeyValueRow("Heap", "${(status?.heapFree ?: 0) / 1024} KB")
                KeyValueRow("Largest block", "${(status?.heapLargest ?: 0) / 1024} KB")
                status?.reset?.let { r ->
                    KeyValueRow("Last restart", r.reason.ifEmpty { "-" })
                    KeyValueRow("Restarts / crashes", "${r.boots} / ${r.crashes}")
                    KeyValueRow("Lowest free RAM", "${r.heapMin / 1024} KB")
                    CrashDumpRow(present = r.coredump, firmware = status?.fw.orEmpty())
                    r.hang?.let { h ->
                        KeyValueRow("Recovered from", "${h.reason} stall after ${h.uptimeS / 60} min")
                    }
                }
                KeyValueRow(
                    "Connection",
                    when (connection) {
                        ConnectionState.CONNECTED -> "connected"
                        ConnectionState.CONNECTING -> "connecting"
                        ConnectionState.ERROR -> "poll failing"
                        ConnectionState.DISCONNECTED -> "disconnected"
                    },
                )
            }
        }

        // what the clock logged: Wi-Fi drops (reason code), restarts and why
        var events by remember { mutableStateOf<List<dev.onbot.deskclock.data.ClockEvent>>(emptyList()) }
        androidx.compose.runtime.LaunchedEffect(status?.uptimeS?.div(60)) {
            val ep = dev.onbot.deskclock.net.BridgeState.endpoint.value ?: return@LaunchedEffect
            runCatching { events = Api.log(ep) }
        }
        if (events.isNotEmpty()) {
            SectionCard(title = "CLOCK EVENTS") {
                val fmt = java.text.SimpleDateFormat("MMM d HH:mm", java.util.Locale.getDefault())
                events.take(20).forEach { e ->
                    val whenText = if (e.t > 0) fmt.format(java.util.Date(e.t * 1000)) else "boot ${e.boot} +${e.up / 60} min"
                    KeyValueRow(whenText, e.describe())
                }
            }
        }

        // local crash notes (nothing is sent anywhere)
        var crash by remember { mutableStateOf(dev.onbot.deskclock.util.CrashLog.lastCrash(context)) }
        var notes by remember { mutableStateOf(dev.onbot.deskclock.util.CrashLog.notes(context)) }
        if (crash != null || notes != null) {
            SectionCard(title = "APP PROBLEMS") {
                val text = listOfNotNull(crash, notes).joinToString("\n")
                Text(text.takeLast(1500), style = MaterialTheme.typography.bodySmall, color = TextMuted)
                androidx.compose.foundation.layout.Row(horizontalArrangement = androidx.compose.foundation.layout.Arrangement.spacedBy(8.dp)) {
                    OutlinedButton(onClick = {
                        val cm = context.getSystemService(android.content.ClipboardManager::class.java)
                        cm?.setPrimaryClip(android.content.ClipData.newPlainText("desk clock report", text))
                    }) { Text("Copy") }
                    OutlinedButton(onClick = {
                        dev.onbot.deskclock.util.CrashLog.clear(context); crash = null; notes = null
                    }) { Text("Clear") }
                }
            }
        }

        Button(
            onClick = { ClockService.start(context) },
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text("Restart bridge")
        }

        Spacer(Modifier.height(4.dp))
    }
}
