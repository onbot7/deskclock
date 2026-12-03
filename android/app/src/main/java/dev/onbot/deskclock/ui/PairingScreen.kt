package dev.onbot.deskclock.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import dev.onbot.deskclock.ui.metro.MetroFilledButton as Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import dev.onbot.deskclock.ui.metro.MetroButton as OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.activity.compose.rememberLauncherForActivityResult
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions
import dev.onbot.deskclock.data.Endpoint
import dev.onbot.deskclock.data.QrPayload
import dev.onbot.deskclock.data.SettingsStore
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.service.ClockService
import dev.onbot.deskclock.ui.theme.Ink
import dev.onbot.deskclock.ui.theme.TextFaint
import dev.onbot.deskclock.ui.theme.TextMuted
import kotlinx.coroutines.launch
import kotlinx.serialization.json.Json

@Composable
fun PairingScreen(onPaired: () -> Unit) {
    val context = LocalContext.current
    val settings = remember { SettingsStore(context) }
    val scope = rememberCoroutineScope()

    var host by rememberSaveable { mutableStateOf("") }
    var port by rememberSaveable { mutableStateOf("8266") }
    var token by rememberSaveable { mutableStateOf("") }
    var busy by remember { mutableStateOf(false) }
    var error by remember { mutableStateOf<String?>(null) }
    var scanned by remember { mutableStateOf(false) }

    val scanner = rememberLauncherForActivityResult(ScanContract()) { result ->
        val raw = result.contents
        if (raw.isNullOrBlank()) return@rememberLauncherForActivityResult
        val endpoint = parseQr(raw)
        if (endpoint == null) {
            error = "That QR code is not a Desk Clock pairing code."
        } else {
            host = endpoint.host
            port = endpoint.port.toString()
            token = endpoint.token
            scanned = true
            error = null
        }
    }

    fun connect() {
        val parsedPort = port.trim().toIntOrNull() ?: 8266
        val endpoint = Endpoint(host.trim(), parsedPort, token.trim())
        if (endpoint.host.isBlank()) {
            error = "Enter the device IP (or scan the QR code)."
            return
        }
        if (endpoint.token.isBlank()) {
            error = "Enter the token shown in the clock's Pair Mode (hold the pad 3 s)."
            return
        }

        busy = true
        error = null
        scope.launch {
            try {
                Api.status(endpoint)
                settings.saveEndpoint(endpoint)
                BridgeState.endpoint.value = endpoint
                runCatching { ClockService.start(context) }
                onPaired()
            } catch (e: Exception) {
                error = "Could not reach ${endpoint.display} — ${e.message ?: "no response"}"
            } finally {
                busy = false
            }
        }
    }

    Scaffold(containerColor = Ink) { padding ->
        Column(
            modifier = Modifier
                .padding(padding)
                .fillMaxSize()
                .verticalScroll(rememberScrollState())
                .imePadding()
                .padding(horizontal = 24.dp, vertical = 32.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp),
        ) {
            Text(
                text = "Desk Clock",
                style = MaterialTheme.typography.displaySmall,
            )
            Text(
                text = "Pair with the clock on your desk. Hold the pad on the clock for 3 seconds: " +
                    "it shows Pair Mode with a QR code. Scan it, or type the address and token it shows.",
                style = MaterialTheme.typography.bodyMedium,
                color = TextMuted,
            )

            Spacer(Modifier.height(8.dp))

            Button(
                onClick = {
                    scanner.launch(
                        ScanOptions().apply {
                            setDesiredBarcodeFormats(ScanOptions.QR_CODE)
                            setPrompt("Point at the clock's QR code")
                            setBeepEnabled(false)
                            setOrientationLocked(false)
                        },
                    )
                },
                modifier = Modifier.fillMaxWidth(),
                enabled = !busy,
            ) {
                Text("Scan QR code")
            }

            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                HorizontalDivider(Modifier.weight(1f))
                Text("or enter manually", style = MaterialTheme.typography.bodySmall, color = TextFaint)
                HorizontalDivider(Modifier.weight(1f))
            }

            OutlinedTextField(
                value = host,
                onValueChange = { host = it.trim() },
                label = { Text("Device IP") },
                placeholder = { Text("192.168.1.42") },
                singleLine = true,
                modifier = Modifier.fillMaxWidth(),
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri),
            )

            OutlinedTextField(
                value = port,
                onValueChange = { input -> port = input.filter { it.isDigit() }.take(5) },
                label = { Text("Port") },
                singleLine = true,
                modifier = Modifier.fillMaxWidth(),
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
            )

            OutlinedTextField(
                value = token,
                onValueChange = { token = it.filterNot { c -> c.isWhitespace() } },
                label = { Text("API token") },
                singleLine = true,
                modifier = Modifier.fillMaxWidth(),
                textStyle = MaterialTheme.typography.bodyMedium.copy(fontFamily = FontFamily.Monospace),
            )

            if (scanned) {
                Text(
                    text = "Filled from QR. Tap Connect to verify.",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.primary,
                )
            }

            error?.let {
                Text(
                    text = it,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.error,
                )
            }

            Button(
                onClick = ::connect,
                modifier = Modifier.fillMaxWidth(),
                enabled = !busy,
            ) {
                if (busy) {
                    CircularProgressIndicator(
                        modifier = Modifier.size(18.dp),
                        strokeWidth = 2.dp,
                        color = MaterialTheme.colorScheme.onPrimary,
                    )
                    Spacer(Modifier.size(10.dp))
                }
                Text(if (busy) "Checking…" else "Connect")
            }

            // emulator / mock-server shortcut: debug builds only
            val debuggable = (androidx.compose.ui.platform.LocalContext.current.applicationInfo.flags and
                android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0
            if (debuggable) {
                OutlinedButton(
                    onClick = {
                        host = "10.0.2.2"
                        port = "8266"
                        token = "devtoken123"
                        error = null
                    },
                    modifier = Modifier.fillMaxWidth(),
                    enabled = !busy,
                ) {
                    Text("Fill mock-server defaults")
                }

                Text(
                    text = "Testing against the mock server? Run `python3 tools/mock_server.py` on your " +
                        "computer and use its LAN IP, port 8266, token devtoken123.",
                    style = MaterialTheme.typography.bodySmall,
                    color = TextFaint,
                )
            }
        }
    }
}

private val qrJson = Json { ignoreUnknownKeys = true; isLenient = true }

fun parseQr(raw: String): Endpoint? = runCatching {
    qrJson.decodeFromString(QrPayload.serializer(), raw).toEndpoint()
}.getOrNull()
