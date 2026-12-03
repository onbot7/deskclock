package dev.onbot.deskclock.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.ui.metro.MetroButton
import dev.onbot.deskclock.ui.metro.MetroHint
import kotlinx.coroutines.launch

/**
 * Recovery helper: send new Wi-Fi credentials to the clock (POST /wifi).
 * When the clock is in recovery, join its "deskclock-xxxx" network (QR on the
 * clock), then use "send via setup network" (192.168.4.1).
 */
@Composable
fun WifiCard(snackbar: (String) -> Unit) {
    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val status by BridgeState.status.collectAsStateWithLifecycle()
    val scope = rememberCoroutineScope()
    var ssid by remember { mutableStateOf("") }
    var pass by remember { mutableStateOf("") }
    var busy by remember { mutableStateOf(false) }

    fun send(viaSetup: Boolean) {
        val ep = endpoint ?: run { snackbar("Pair the clock first"); return }
        val target = if (viaSetup) ep.copy(host = "192.168.4.1") else ep
        if (ssid.isBlank()) { snackbar("Network name is required"); return }
        if (pass.isNotEmpty() && pass.length !in 8..63) { snackbar("Password must be 8 to 63 characters"); return }
        scope.launch {
            busy = true
            runCatching { Api.setWifi(target, ssid.trim(), pass) }
                .onSuccess { snackbar("Sent. The clock is reconnecting to $ssid"); pass = "" }
                .onFailure { snackbar("Failed: ${it.message}") }
            busy = false
        }
    }

    SectionCard(title = "clock wi-fi") {
        MetroHint(
            if (status?.recovery == true) "The clock is in recovery mode. Join its setup Wi-Fi (scan the QR on the clock), then send."
            else "Change the network the clock joins. If it is in recovery, join its setup Wi-Fi first.",
        )
        Spacer(Modifier.height(8.dp))
        OutlinedTextField(ssid, { ssid = it }, label = { Text("Network name") }, singleLine = true,
            modifier = Modifier.fillMaxWidth())
        OutlinedTextField(pass, { pass = it }, label = { Text("Password") }, singleLine = true,
            visualTransformation = PasswordVisualTransformation(),
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
            modifier = Modifier.fillMaxWidth())
        Spacer(Modifier.height(10.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            MetroButton(onClick = { send(false) }, enabled = !busy) { Text("send") }
            MetroButton(onClick = { send(true) }, enabled = !busy) { Text("send via setup network") }
        }
    }
}
