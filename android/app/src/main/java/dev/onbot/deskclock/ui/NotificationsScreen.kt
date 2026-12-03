package dev.onbot.deskclock.ui

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Search
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import dev.onbot.deskclock.ui.metro.MetroButton as OutlinedButton
import androidx.compose.material3.OutlinedTextField
import dev.onbot.deskclock.ui.metro.MetroToggle as Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.core.graphics.drawable.toBitmap
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.data.InstalledApp
import dev.onbot.deskclock.data.SettingsStore
import dev.onbot.deskclock.data.loadInstalledApps
import dev.onbot.deskclock.service.NotifyListener
import dev.onbot.deskclock.ui.theme.Surface3
import dev.onbot.deskclock.ui.theme.TextFaint
import dev.onbot.deskclock.ui.theme.TextMuted
import dev.onbot.deskclock.ui.theme.Warn
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@Composable
fun NotificationsScreen(
    settings: SettingsStore,
    modifier: Modifier = Modifier,
    snackbar: (String) -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()

    val allowlist by settings.allowlistFlow.collectAsStateWithLifecycle(initialValue = emptySet())
    var apps by remember { mutableStateOf<List<InstalledApp>>(emptyList()) }
    var query by rememberSaveable { mutableStateOf("") }
    var loading by remember { mutableStateOf(true) }
    var accessGranted by remember { mutableStateOf(NotifyListener.isEnabled(context)) }

    LaunchedEffect(Unit) {
        apps = withContext(Dispatchers.IO) { loadInstalledApps(context) }
        loading = false
    }

    // Re-check when the user comes back from the system settings page.
    LaunchedEffect(allowlist) {
        accessGranted = NotifyListener.isEnabled(context)
    }

    val visible = remember(apps, query, allowlist) {
        val filtered = if (query.isBlank()) apps else apps.filter {
            it.label.contains(query, ignoreCase = true) ||
                it.packageName.contains(query, ignoreCase = true)
        }
        filtered.sortedWith(
            compareByDescending<InstalledApp> { it.packageName in allowlist }
                .thenBy { it.label.lowercase() },
        )
    }

    Column(modifier = modifier.fillMaxSize()) {
        Column(Modifier.padding(horizontal = 16.dp, vertical = 12.dp)) {
            Text(
                text = "Only the apps switched on here can send notifications to the clock. " +
                    "Everything else is dropped on the phone.",
                style = MaterialTheme.typography.bodySmall,
                color = TextMuted,
            )

            if (!accessGranted) {
                Spacer(Modifier.height(10.dp))
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = "Notification access is off",
                        style = MaterialTheme.typography.bodyMedium,
                        color = Warn,
                        modifier = Modifier.weight(1f),
                    )
                    OutlinedButton(onClick = { NotifyListener.openSettings(context) }) {
                        Text("Grant")
                    }
                }
            }

            Spacer(Modifier.height(12.dp))

            OutlinedTextField(
                value = query,
                onValueChange = { query = it },
                modifier = Modifier.fillMaxWidth(),
                singleLine = true,
                placeholder = { Text("Search apps") },
                leadingIcon = { Icon(Icons.Filled.Search, contentDescription = null) },
            )

            Spacer(Modifier.height(10.dp))

            Text(
                text = when {
                    loading -> "Loading apps…"
                    else -> "${allowlist.size} of ${apps.size} apps allowed"
                },
                style = MaterialTheme.typography.labelSmall,
                color = TextFaint,
            )
        }

        HorizontalDivider(color = Surface3)

        LazyColumn(
            modifier = Modifier.fillMaxSize(),
            contentPadding = PaddingValues(bottom = 24.dp),
        ) {
            items(visible, key = { it.packageName }) { app ->
                val checked = app.packageName in allowlist
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 16.dp, vertical = 10.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    AppIcon(app.packageName)
                    Spacer(Modifier.width(14.dp))
                    Column(Modifier.weight(1f)) {
                        Text(
                            text = app.label,
                            style = MaterialTheme.typography.bodyMedium,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                        Text(
                            text = app.packageName,
                            style = MaterialTheme.typography.bodySmall,
                            color = TextFaint,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                    Switch(
                        checked = checked,
                        onCheckedChange = { value ->
                            scope.launch {
                                runCatching { settings.setAllowed(app.packageName, value) }
                                    .onFailure { snackbar("Could not save: ${it.message}") }
                            }
                        },
                    )
                }
                HorizontalDivider(color = Surface3.copy(alpha = 0.5f))
            }
        }
    }
}

@Composable
private fun AppIcon(pkg: String) {
    val context = LocalContext.current
    val image by produceState<ImageBitmap?>(initialValue = null, pkg) {
        value = withContext(Dispatchers.IO) {
            runCatching {
                context.packageManager.getApplicationIcon(pkg)
                    .toBitmap(width = 96, height = 96)
                    .asImageBitmap()
            }.getOrNull()
        }
    }

    val shape = RoundedCornerShape(10.dp)
    if (image != null) {
        Image(
            bitmap = image!!,
            contentDescription = null,
            modifier = Modifier
                .size(38.dp)
                .clip(shape),
        )
    } else {
        Box(
            modifier = Modifier
                .size(38.dp)
                .clip(shape)
                .background(Surface3),
            contentAlignment = Alignment.Center,
        ) {
            Text(
                text = pkg.substringAfterLast('.').take(1).uppercase(),
                style = MaterialTheme.typography.titleMedium,
                color = TextMuted,
            )
        }
    }
}
