package dev.onbot.deskclock.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.ui.metro.MetroButton
import dev.onbot.deskclock.ui.theme.TextMuted
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * Diagnostics: when the clock has saved a crash dump, save it to the phone
 * (to attach to a bug report; it decodes against that firmware's ELF) or
 * clear it. Nothing is sent anywhere by the app.
 */
@Composable
fun CrashDumpRow(present: Boolean, firmware: String) {
    val ctx = LocalContext.current
    val scope = rememberCoroutineScope()
    var msg by remember { mutableStateOf<String?>(null) }
    var busy by remember { mutableStateOf(false) }

    val save = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri ->
        val ep = BridgeState.endpoint.value
        if (uri == null || ep == null) return@rememberLauncherForActivityResult
        busy = true
        scope.launch {
            msg = runCatching {
                val bytes = Api.coredump(ep) ?: return@runCatching "The clock has no crash dump any more."
                withContext(Dispatchers.IO) {
                    ctx.contentResolver.openOutputStream(uri)?.use { it.write(bytes) }
                        ?: error("couldn't write the file")
                }
                "Saved (${bytes.size / 1024} KB). Attach it to a bug report with the firmware version $firmware."
            }.getOrElse { "Couldn't save it: ${it.message}" }
            busy = false
        }
    }

    if (!present && msg == null) return
    if (present) {
        Text("The clock saved a crash report from its last crash.", style = MaterialTheme.typography.bodySmall, color = TextMuted)
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            MetroButton(enabled = !busy, onClick = { save.launch("deskclock-crash-$firmware.bin") }) { Text("save report") }
            MetroButton(enabled = !busy, onClick = {
                val ep = BridgeState.endpoint.value ?: return@MetroButton
                busy = true
                scope.launch {
                    msg = runCatching { Api.clearCoredump(ep); "Cleared." }.getOrElse { "Couldn't clear it: ${it.message}" }
                    BridgeState.status.value?.let { st ->
                        BridgeState.status.value = st.copy(reset = st.reset?.copy(coredump = false))
                    }
                    busy = false
                }
            }) { Text("clear") }
        }
    }
    msg?.let { Text(it, style = MaterialTheme.typography.bodySmall, color = TextMuted) }
}
