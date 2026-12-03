package dev.onbot.deskclock.ui

import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.ApiClient
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.ui.metro.MetroHint
import dev.onbot.deskclock.ui.metro.MetroListItem
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/** City changer: Open-Meteo geocoding search -> {city, home_lat, home_lon}. */
@Composable
fun CityCard(snackbar: (String) -> Unit) {
    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val cfg by BridgeState.config.collectAsStateWithLifecycle()
    val scope = rememberCoroutineScope()
    var query by remember { mutableStateOf("") }
    var results by remember { mutableStateOf<List<ApiClient.Place>>(emptyList()) }

    LaunchedEffect(query) {
        if (query.trim().length < 2) { results = emptyList(); return@LaunchedEffect }
        delay(350)                                   // debounce typing
        results = runCatching { Api.searchCity(query.trim()) }.getOrDefault(emptyList())
    }

    SectionCard(title = "city") {
        MetroHint("Weather, air quality and quake distances use this place. Now: ${cfg?.city ?: "-"}")
        Spacer(Modifier.height(8.dp))
        OutlinedTextField(query, { query = it }, label = { Text("Search a city") }, singleLine = true,
            modifier = Modifier.fillMaxWidth())
        results.forEach { p ->
            MetroListItem(
                title = p.name,
                subtitle = listOf(p.admin1, p.country).filter { it.isNotBlank() }.joinToString(", "),
                onClick = {
                    val ep = endpoint ?: run { snackbar("Pair the clock first"); return@MetroListItem }
                    scope.launch {
                        runCatching {
                            Api.patchConfig(ep, mapOf("city" to p.name.take(31), "home_lat" to p.lat, "home_lon" to p.lon))
                        }.onSuccess {
                            BridgeState.config.value = BridgeState.config.value?.copy(city = p.name)
                            snackbar("Clock moved to ${p.name}")
                            query = ""; results = emptyList()
                        }.onFailure { snackbar("Failed: ${it.message}") }
                    }
                },
            )
        }
    }
}
