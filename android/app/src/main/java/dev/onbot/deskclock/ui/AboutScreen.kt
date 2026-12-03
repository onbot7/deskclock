package dev.onbot.deskclock.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.compose.ui.platform.LocalContext
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.ui.metro.MetroListItem
import dev.onbot.deskclock.ui.theme.LocalAccent

/** About page (app only; the clock has no About slide). */
@Composable
fun AboutScreen(modifier: Modifier = Modifier, snackbar: (String) -> Unit) {
    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val status by BridgeState.status.collectAsStateWithLifecycle()
    val ctx = LocalContext.current
    val appVersion = runCatching {
        ctx.packageManager.getPackageInfo(ctx.packageName, 0).versionName
    }.getOrNull() ?: "?"

    Column(
        modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp),
        verticalArrangement = Arrangement.spacedBy(2.dp),
    ) {
        Spacer(Modifier.height(12.dp))
        MetroListItem("app", "$appVersion \u00B7 ${ctx.packageName}")
        MetroListItem("clock firmware", status?.fw?.ifBlank { null } ?: "not connected")
        MetroListItem("author", "onbot", accentSubtitle = true)
        MetroListItem("credits", "ESP-IDF, LVGL, Selawik (OFL), Open-Meteo, USGS, EMSC")
        Spacer(Modifier.height(24.dp))
    }
}
