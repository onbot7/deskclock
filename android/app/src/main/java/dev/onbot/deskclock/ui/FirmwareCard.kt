package dev.onbot.deskclock.ui

import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.net.FirmwareUpdate
import dev.onbot.deskclock.ui.metro.MetroButton
import dev.onbot.deskclock.ui.metro.MetroFilledButton
import dev.onbot.deskclock.ui.metro.MetroHint
import dev.onbot.deskclock.ui.theme.TextMuted
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * Settings → FIRMWARE: the clock's version, check GitHub for a newer
 * release, or install a .bin from the phone. Same flow as tools/ota.sh.
 */
@Composable
fun FirmwareCard(snackbar: (String) -> Unit) {
    val ctx = LocalContext.current
    val view = LocalView.current
    val scope = rememberCoroutineScope()
    val status by BridgeState.status.collectAsStateWithLifecycle()
    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val running = status?.fw.orEmpty()

    var checking by remember { mutableStateOf(false) }
    var release by remember { mutableStateOf<FirmwareUpdate.Release?>(null) }
    var upToDate by remember { mutableStateOf(false) }
    var busy by remember { mutableStateOf(false) }
    var step by remember { mutableStateOf("") }
    var progress by remember { mutableStateOf<Float?>(null) }
    var error by remember { mutableStateOf<String?>(null) }

    // keep the phone awake while an update runs
    DisposableEffect(busy) {
        view.keepScreenOn = busy
        onDispose { view.keepScreenOn = false }
    }

    fun startUpdate(load: suspend () -> FirmwareUpdate.Image) {
        val ep = endpoint ?: return snackbar("Pair the clock first")
        busy = true; error = null; progress = null; step = "Getting the firmware…"
        scope.launch {
            runCatching {
                val img = load()
                FirmwareUpdate.install(ep, img) { s ->
                    when (s) {
                        FirmwareUpdate.Step.Restarting -> { step = "Restarting the clock into its updater…"; progress = null }
                        is FirmwareUpdate.Step.Uploading -> {
                            step = "Sending ${img.version}: ${s.sent / 1024} of ${s.total / 1024} KB"
                            progress = s.sent.toFloat() / s.total
                        }
                        FirmwareUpdate.Step.Installing -> { step = "Installing, the clock restarts…"; progress = null }
                        is FirmwareUpdate.Step.Done -> step = "Updated to ${s.version}"
                    }
                }
            }.onSuccess {
                release = null
                snackbar(step)
            }.onFailure {
                error = it.message ?: "Update failed"
                step = ""
            }
            busy = false
            progress = null
        }
    }

    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri == null) return@rememberLauncherForActivityResult
        startUpdate {
            val bytes = withContext(Dispatchers.IO) {
                ctx.contentResolver.openInputStream(uri)?.use { it.readBytes() }
            } ?: throw dev.onbot.deskclock.net.UpdateError("Couldn't read that file.")
            FirmwareUpdate.check(bytes)
        }
    }

    SectionCard(title = "FIRMWARE") {
        Text(
            if (running.isNotEmpty()) "On the clock: $running" else "Clock not reachable",
            style = MaterialTheme.typography.titleMedium,
        )
        val rel = release
        when {
            busy -> {
                Text(step, style = MaterialTheme.typography.bodyMedium)
                val p = progress
                if (p != null) LinearProgressIndicator(progress = { p }, modifier = Modifier.fillMaxWidth())
                else LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
                MetroHint("Keep the clock powered. If anything goes wrong it returns to the firmware it has now.")
            }
            rel != null -> {
                Text("Version ${rel.version} is available", style = MaterialTheme.typography.bodyMedium)
                if (rel.notes.isNotBlank()) {
                    Text(rel.notes.lines().take(6).joinToString("\n"), style = MaterialTheme.typography.bodySmall, color = TextMuted)
                }
                MetroFilledButton(onClick = { startUpdate { FirmwareUpdate.download(rel) } }) { Text("install ${rel.version}") }
            }
            upToDate -> MetroHint("This is the latest version.")
        }
        error?.let { Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error) }
        if (!busy) {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                MetroButton(
                    enabled = !checking,
                    onClick = {
                        checking = true; error = null; upToDate = false
                        scope.launch {
                            runCatching { FirmwareUpdate.latest() }
                                .onSuccess { r ->
                                    when {
                                        r == null -> error = "No releases published yet."
                                        running.isEmpty() || FirmwareUpdate.newer(r.version, running) -> release = r
                                        else -> upToDate = true
                                    }
                                }
                                .onFailure { error = "Couldn't reach GitHub: ${it.message}" }
                            checking = false
                        }
                    },
                ) { Text(if (checking) "checking…" else "check for update") }
                MetroButton(onClick = { picker.launch(arrayOf("application/octet-stream", "*/*")) }) {
                    Text("from file")
                }
            }
        }
    }
}


