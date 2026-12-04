package dev.onbot.deskclock.ui

import androidx.compose.foundation.horizontalScroll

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
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import dev.onbot.deskclock.ui.metro.MetroFilledButton as Button
import androidx.compose.material3.MaterialTheme
import dev.onbot.deskclock.ui.metro.MetroButton as OutlinedButton
import androidx.compose.material3.OutlinedTextField
import dev.onbot.deskclock.ui.metro.MetroToggle as Switch
import androidx.compose.material3.Text
import dev.onbot.deskclock.ui.metro.MetroTextButton as TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.repeatOnLifecycle
import dev.onbot.deskclock.data.Endpoint
import dev.onbot.deskclock.data.SettingsStore
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.service.ClockService
import dev.onbot.deskclock.service.NotifyListener
import dev.onbot.deskclock.ui.theme.Bad
import dev.onbot.deskclock.ui.theme.Good
import dev.onbot.deskclock.ui.theme.TextFaint
import dev.onbot.deskclock.ui.theme.TextMuted
import dev.onbot.deskclock.util.isIgnoringBatteryOptimisations
import dev.onbot.deskclock.util.requestBatteryExemption
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

@Composable
fun SettingsScreen(
    settings: SettingsStore,
    modifier: Modifier = Modifier,
    snackbar: (String) -> Unit,
    onOpenDiagnostics: () -> Unit,
    onUnpaired: () -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()

    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val serviceRunning by BridgeState.serviceRunning.collectAsStateWithLifecycle()

    var host by remember { mutableStateOf("") }
    var port by remember { mutableStateOf("8266") }
    var token by remember { mutableStateOf("") }
    var initialised by remember { mutableStateOf(false) }
    var confirmUnpair by remember { mutableStateOf(false) }
    var tick by remember { mutableStateOf(0) }

    LaunchedEffect(endpoint) {
        if (!initialised && endpoint != null) {
            host = endpoint!!.host
            port = endpoint!!.port.toString()
            token = endpoint!!.token
            initialised = true
        }
    }

    val lifecycle = LocalLifecycleOwner.current.lifecycle
    LaunchedEffect(Unit) {
        lifecycle.repeatOnLifecycle(Lifecycle.State.RESUMED) {
            while (true) {
                delay(2_000)
                tick++
            }
        }
    }

    val notifyAccess = remember(tick) { NotifyListener.isEnabled(context) }
    val batteryOk = remember(tick) { isIgnoringBatteryOptimisations(context) }

    val versionName = remember {
        runCatching {
            context.packageManager.getPackageInfo(context.packageName, 0).versionName
        }.getOrNull() ?: "?"
    }

    fun saveEndpoint() {
        val parsedPort = port.trim().toIntOrNull() ?: 8266
        val ep = Endpoint(host.trim(), parsedPort, token.trim())
        if (ep.host.isBlank() || ep.token.isBlank()) {
            snackbar("Host and token cannot be empty")
            return
        }
        scope.launch {
            runCatching { Api.status(ep) }
                .onSuccess {
                    settings.saveEndpoint(ep)
                    BridgeState.endpoint.value = ep
                    BridgeState.status.value = it
                    BridgeState.lastStatusAt.value = System.currentTimeMillis()
                    snackbar("Connected to ${ep.display}")
                }
                .onFailure {
                    // Still save it: the device may simply be rebooting.
                    settings.saveEndpoint(ep)
                    BridgeState.endpoint.value = ep
                    snackbar("Saved, but unreachable: ${it.message}")
                }
        }
    }

    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 16.dp, vertical = 12.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        SectionCard(title = "DEVICE ADDRESS") {
            OutlinedTextField(
                value = host,
                onValueChange = { host = it.trim() },
                label = { Text("Host / IP") },
                singleLine = true,
                modifier = Modifier.fillMaxWidth(),
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri),
            )
            Spacer(Modifier.height(8.dp))
            OutlinedTextField(
                value = port,
                onValueChange = { input -> port = input.filter { it.isDigit() }.take(5) },
                label = { Text("Port") },
                singleLine = true,
                modifier = Modifier.fillMaxWidth(),
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
            )
            Spacer(Modifier.height(8.dp))
            OutlinedTextField(
                value = token,
                onValueChange = { token = it.filterNot { c -> c.isWhitespace() } },
                label = { Text("API token") },
                singleLine = true,
                modifier = Modifier.fillMaxWidth(),
                textStyle = MaterialTheme.typography.bodyMedium.copy(fontFamily = FontFamily.Monospace),
            )
            Spacer(Modifier.height(10.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(onClick = ::saveEndpoint, modifier = Modifier.weight(1f)) {
                    Text("Save & test")
                }
                OutlinedButton(
                    onClick = {
                        confirmUnpair = true
                    },
                    modifier = Modifier.weight(1f),
                ) {
                    Text("Unpair")
                }
            }
            Text(
                text = "Think someone else has the token? A new one locks out every other phone at once. " +
                    "This phone switches over by itself.",
                style = MaterialTheme.typography.bodySmall,
                color = TextMuted,
            )
            OutlinedButton(
                onClick = {
                    val ep = BridgeState.endpoint.value ?: return@OutlinedButton snackbar("Pair the clock first")
                    scope.launch {
                        runCatching { Api.rotateToken(ep) }
                            .onSuccess { t ->
                                val next = ep.copy(token = t)
                                settings.saveEndpoint(next)
                                BridgeState.endpoint.value = next
                                token = t
                                snackbar("New token set")
                            }
                            .onFailure { snackbar("Couldn't change the token: ${it.message}") }
                    }
                },
                modifier = Modifier.fillMaxWidth(),
            ) { Text("New token") }
        }

        FirmwareCard(snackbar = snackbar)

        BootCard(snackbar = snackbar)

        SectionCard(title = "WALLPAPER ROTATION") {
            val cfg by BridgeState.config.collectAsStateWithLifecycle()
            Text(
                text = "Switch between your saved wallpapers on a timer.",
                style = MaterialTheme.typography.bodySmall,
                color = TextMuted,
            )
            Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                listOf(0 to "off", 5 to "5 min", 15 to "15 min", 30 to "30 min", 60 to "1 h", 180 to "3 h").forEach { (m, label) ->
                    dev.onbot.deskclock.ui.metro.MetroChip(
                        selected = (cfg?.wallRotateMin ?: 0) == m,
                        onClick = {
                            val ep = endpoint ?: return@MetroChip
                            scope.launch {
                                runCatching { Api.patchConfig(ep, mapOf("wall_rotate_min" to m)) }
                                    .onSuccess { BridgeState.config.value = BridgeState.config.value?.copy(wallRotateMin = m) }
                            }
                        },
                        label = { Text(label) },
                    )
                }
            }
        }

        SectionCard(title = "CALLS") {
            val ctx = androidx.compose.ui.platform.LocalContext.current
            val store = remember { dev.onbot.deskclock.data.SettingsStore(ctx) }
            val take by store.callTakeoverFlow.collectAsStateWithLifecycle(false)
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("Show incoming calls", style = MaterialTheme.typography.titleMedium)
                    Text(
                        text = "When your phone rings, the clock jumps to the notifications slide with the caller's name until the call ends.",
                        style = MaterialTheme.typography.bodySmall,
                        color = TextMuted,
                    )
                }
                Switch(checked = take, onCheckedChange = { on -> scope.launch { store.setCallTakeover(on) } })
            }
        }

        SectionCard(title = "MUSIC") {
            val cfg by BridgeState.config.collectAsStateWithLifecycle()
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("Keep music on screen", style = MaterialTheme.typography.titleMedium)
                    Text(
                        text = "While something plays, the clock stays on the music slide and shows synced lyrics (LRCLIB). Pinning the music slide does the same.",
                        style = MaterialTheme.typography.bodySmall,
                        color = TextMuted,
                    )
                }
                Switch(
                    checked = cfg?.musicHold == true,
                    onCheckedChange = { on ->
                        val ep = endpoint ?: return@Switch
                        scope.launch {
                            runCatching { Api.patchConfig(ep, mapOf("music_hold" to on)) }
                                .onSuccess { BridgeState.config.value = BridgeState.config.value?.copy(musicHold = on) }
                        }
                    },
                )
            }
            Spacer(Modifier.height(12.dp))
            val saved by settings.tempoServerFlow.collectAsStateWithLifecycle("")
            var url by remember(saved) { mutableStateOf(saved) }
            Text("Tempo server", style = MaterialTheme.typography.titleMedium)
            Text(
                text = "The ring's song effect gets each song's real tempo from the Desk Clock tempo service. " +
                    "Only the artist and title of what's playing are sent. Put your own server here, or clear it to turn tempo off.",
                style = MaterialTheme.typography.bodySmall,
                color = TextMuted,
            )
            androidx.compose.material3.OutlinedTextField(
                url, { url = it.trim() },
                label = { Text("https://your-tempo.vercel.app") },
                singleLine = true, modifier = Modifier.fillMaxWidth(),
            )
            val valid = url.isEmpty() || url.startsWith("https://")
            if (url != saved && valid) {
                OutlinedButton(onClick = { scope.launch { settings.setTempoServer(url) } }) {
                    Text(if (url.isEmpty()) "turn off" else "save")
                }
            }
        }

        SectionCard(title = "BRIDGE SERVICE") {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(
                        text = if (serviceRunning) "Running" else "Stopped",
                        style = MaterialTheme.typography.titleMedium,
                    )
                    Text(
                        text = "Foreground service: polls the device and mirrors media.",
                        style = MaterialTheme.typography.bodySmall,
                        color = TextMuted,
                    )
                }
                Switch(
                    checked = serviceRunning,
                    onCheckedChange = { on ->
                        if (on) ClockService.start(context) else ClockService.stop(context)
                    },
                )
            }
            Spacer(Modifier.height(8.dp))
            OutlinedButton(onClick = onOpenDiagnostics, modifier = Modifier.fillMaxWidth()) {
                Text("Open diagnostics")
            }
        }

        SectionCard(title = "PERMISSIONS") {
            PermissionRow(
                label = "Notification access",
                detail = "Required for media sessions and notifications",
                granted = notifyAccess,
                onFix = { NotifyListener.openSettings(context) },
            )
            Spacer(Modifier.height(10.dp))
            PermissionRow(
                label = "Battery optimisation",
                detail = "Without this, Doze will kill the bridge overnight",
                granted = batteryOk,
                onFix = { requestBatteryExemption(context) },
            )
        }

        CityCard(snackbar = snackbar)

        WifiCard(snackbar = snackbar)

        DisplayTuningCard(snackbar = snackbar)

        SectionCard(title = "ABOUT") {
            KeyValueRow("App version", versionName)
            KeyValueRow("Package", context.packageName)
            KeyValueRow("Transport", "Cleartext HTTP over LAN")
            Spacer(Modifier.height(8.dp))
            Text(
                text = "Sideloaded build. Notification text crosses your local network unencrypted; " +
                    "that is fine at home and a bad idea on café Wi-Fi.",
                style = MaterialTheme.typography.bodySmall,
                color = TextFaint,
            )
        }
    }

    if (confirmUnpair) {
        AlertDialog(
            onDismissRequest = { confirmUnpair = false },
            title = { Text("Unpair this clock?") },
            text = { Text("The bridge stops and the app forgets the address and token. The device keeps its settings.") },
            confirmButton = {
                TextButton(
                    onClick = {
                        confirmUnpair = false
                        scope.launch {
                            settings.clearEndpoint()
                            runCatching { ClockService.stop(context) }
                            BridgeState.reset()
                            BridgeState.serviceRunning.value = false
                            onUnpaired()
                        }
                    },
                ) { Text("Unpair") }
            },
            dismissButton = {
                TextButton(onClick = { confirmUnpair = false }) { Text("Cancel") }
            },
        )
    }
}

@Composable
private fun PermissionRow(
    label: String,
    detail: String,
    granted: Boolean,
    onFix: () -> Unit,
) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        StatusDot(if (granted) Good else Bad, 10)
        Spacer(Modifier.width(10.dp))
        Column(Modifier.weight(1f)) {
            Text(text = label, style = MaterialTheme.typography.bodyMedium)
            Text(
                text = detail,
                style = MaterialTheme.typography.bodySmall,
                color = TextMuted,
            )
        }
        if (!granted) {
            OutlinedButton(onClick = onFix) { Text("Fix") }
        }
    }
}
