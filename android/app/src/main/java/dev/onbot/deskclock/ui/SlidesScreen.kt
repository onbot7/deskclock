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
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.KeyboardArrowDown
import androidx.compose.material.icons.filled.KeyboardArrowUp
import dev.onbot.deskclock.ui.metro.MetroFilledButton as Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import dev.onbot.deskclock.ui.metro.MetroSlider as Slider
import dev.onbot.deskclock.ui.metro.MetroToggle as Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.data.DeviceConfig
import dev.onbot.deskclock.data.SLIDES
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.ui.theme.TextFaint
import dev.onbot.deskclock.ui.theme.TextMuted
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

@Composable
fun SlidesScreen(
    modifier: Modifier = Modifier,
    snackbar: (String) -> Unit,
) {
    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val stored by BridgeState.config.collectAsStateWithLifecycle()
    val scope = rememberCoroutineScope()

    var order by remember { mutableStateOf<List<Int>>(emptyList()) }
    var enabled by remember { mutableStateOf<Set<Int>>(emptySet()) }
    var dwell by remember { mutableStateOf<Map<Int, Int>>(emptyMap()) }
    var loaded by remember { mutableStateOf(false) }
    var saving by remember { mutableStateOf(false) }

    LaunchedEffect(stored) {
        val cfg = stored ?: return@LaunchedEffect
        if (loaded) return@LaunchedEffect
        order = cfg.slideOrder.ifEmpty { listOf(1, 2, 3, 4) }
        enabled = cfg.slideEnabled.toSet()
        dwell = cfg.slideDwellS.mapNotNull { (k, v) -> k.toIntOrNull()?.let { it to v } }.toMap()
        loaded = true
    }

    LaunchedEffect(endpoint) {
        if (stored == null) {
            val ep = endpoint ?: return@LaunchedEffect
            runCatching { Api.config(ep) }.onSuccess { BridgeState.config.value = it }
        }
    }

    fun move(index: Int, delta: Int) {
        val list = order.toMutableList()
        val target = index + delta
        if (target !in list.indices) return
        val tmp = list[index]
        list[index] = list[target]
        list[target] = tmp
        order = list
    }

    fun apply() {
        val ep = endpoint ?: return
        val newOrder = order
        val newEnabled = enabled.sorted()
        val newDwell = dwell.mapKeys { (k, _) -> k.toString() }
        scope.launch {
            saving = true
            // only the rotation keys: a stale cached config must not undo others
            runCatching {
                Api.patchConfig(ep, mapOf(
                    "slide_order" to newOrder,
                    "slide_enabled" to newEnabled,
                    "slide_dwell_s" to newDwell,
                ))
            }
                .onSuccess {
                    BridgeState.config.value = (BridgeState.config.value ?: DeviceConfig()).copy(
                        slideOrder = newOrder, slideEnabled = newEnabled, slideDwellS = newDwell,
                    )
                    snackbar("Rotation saved")
                }
                .onFailure { snackbar("Failed: ${it.message}") }
            saving = false
        }
    }

    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 16.dp, vertical = 12.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Text(
            text = "Order and dwell time. Dwell is weighted: the clock should sit on screen " +
                "longer than the quake card.",
            style = MaterialTheme.typography.bodySmall,
            color = TextMuted,
        )

        if (!loaded) {
            SectionCard {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    CircularProgressIndicator(
                        modifier = Modifier.width(18.dp).height(18.dp),
                        strokeWidth = 2.dp,
                    )
                    Spacer(Modifier.width(12.dp))
                    Text("Loading device configuration…", style = MaterialTheme.typography.bodyMedium)
                }
            }
        } else {
            order.forEachIndexed { index, id ->
                val descriptor = SLIDES.firstOrNull { it.id == id }
                val isEnabled = id in enabled
                val seconds = dwell[id] ?: descriptor?.defaultDwell ?: 5

                SectionCard {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Column(Modifier.weight(1f)) {
                            Text(
                                text = "${index + 1}. ${descriptor?.name ?: "Slide $id"}",
                                style = MaterialTheme.typography.titleMedium,
                            )
                            Text(
                                text = descriptor?.subtitle ?: "",
                                style = MaterialTheme.typography.bodySmall,
                                color = TextFaint,
                            )
                        }

                        IconButton(
                            onClick = { move(index, -1) },
                            enabled = index > 0,
                        ) {
                            Icon(Icons.Filled.KeyboardArrowUp, contentDescription = "Move up")
                        }
                        IconButton(
                            onClick = { move(index, +1) },
                            enabled = index < order.lastIndex,
                        ) {
                            Icon(Icons.Filled.KeyboardArrowDown, contentDescription = "Move down")
                        }
                        Switch(
                            checked = isEnabled,
                            onCheckedChange = { on ->
                                enabled = if (on) enabled + id else enabled - id
                            },
                        )
                    }

                    if (isEnabled) {
                        Spacer(Modifier.height(6.dp))
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Text(
                                text = "Dwell",
                                style = MaterialTheme.typography.bodySmall,
                                color = TextMuted,
                                modifier = Modifier.width(52.dp),
                            )
                            Slider(
                                value = seconds.toFloat(),
                                onValueChange = {
                                    dwell = dwell + (id to it.roundToInt())
                                },
                                valueRange = 3f..120f,
                                modifier = Modifier.weight(1f),
                            )
                            Text(
                                text = "${seconds}s",
                                style = MaterialTheme.typography.bodySmall,
                                color = TextMuted,
                                modifier = Modifier.width(44.dp),
                            )
                        }
                    }
                }
            }

            Spacer(Modifier.height(4.dp))

            Button(
                onClick = ::apply,
                modifier = Modifier.fillMaxWidth(),
                enabled = !saving && endpoint != null,
            ) {
                if (saving) {
                    CircularProgressIndicator(
                        modifier = Modifier.width(18.dp).height(18.dp),
                        strokeWidth = 2.dp,
                        color = MaterialTheme.colorScheme.onPrimary,
                    )
                    Spacer(Modifier.width(10.dp))
                }
                Text(if (saving) "Saving…" else "Apply to device")
            }

            Text(
                text = "Slides 5–7 are optional firmware features. Enabling one that is not " +
                    "implemented is harmless — the device skips it.",
                style = MaterialTheme.typography.bodySmall,
                color = TextFaint,
            )
        }
    }
}
