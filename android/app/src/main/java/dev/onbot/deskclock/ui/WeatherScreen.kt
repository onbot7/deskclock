package dev.onbot.deskclock.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.ui.metro.metroEnter
import dev.onbot.deskclock.ui.theme.LocalAccent
import dev.onbot.deskclock.ui.theme.TextMuted

/** WMO weather code -> a text glyph (no emoji presentation). */
private fun glyph(code: Int, day: Boolean = true): String = when (code) {
    0, 1 -> if (day) "☀︎" else "☽"
    2, 3 -> "☁︎"
    45, 48 -> "☁︎"
    in 51..67, in 80..82 -> "☂︎"
    in 71..77, 85, 86 -> "❄︎"
    in 95..99 -> "⚡︎"
    else -> "☁︎"
}

private fun aqiColor(aqi: Int) = when {
    aqi <= 50 -> Color(0xFF60A917)
    aqi <= 100 -> Color(0xFFE3C800)
    aqi <= 150 -> Color(0xFFF0A30A)
    aqi <= 200 -> Color(0xFFE51400)
    aqi <= 300 -> Color(0xFFAA00FF)
    else -> Color(0xFF7E1E1E)
}

/** Weather pivot page: the clock's weather slide, in Metro typography. */
@Composable
fun WeatherScreen(modifier: Modifier = Modifier) {
    val status by BridgeState.status.collectAsStateWithLifecycle()
    val w = status?.weather
    Column(
        modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp),
    ) {
        if (w == null) {
            Text("no weather yet", style = MaterialTheme.typography.headlineMedium, color = TextMuted)
            return@Column
        }
        val cfgCity by BridgeState.config.collectAsStateWithLifecycle()
        Text("${(cfgCity?.city?.ifBlank { null } ?: "home").uppercase()} · NOW", style = MaterialTheme.typography.labelSmall,
            color = LocalAccent.current, modifier = Modifier.metroEnter(0))
        Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.metroEnter(1)) {
            Text("${(w.tempC + .5f).toInt()}", fontSize = 120.sp, fontWeight = FontWeight.Light,
                style = MaterialTheme.typography.displayLarge, lineHeight = 120.sp)
            Text("°", fontSize = 40.sp, fontWeight = FontWeight.Light, modifier = Modifier.align(Alignment.Top).padding(top = 18.dp))
            Spacer(Modifier.weight(1f))
            Text(glyph(w.code, w.isDay == 1), fontSize = 64.sp)
        }
        Text(w.condition.lowercase().ifBlank { "--" }, style = MaterialTheme.typography.headlineLarge,
            modifier = Modifier.metroEnter(2))
        Text("high ${(w.tmaxC + .5f).toInt()}° · low ${(w.tminC + .5f).toInt()}° · feels ${(w.feelsC + .5f).toInt()}° · UV ${"%.0f".format(w.uv)}",
            style = MaterialTheme.typography.bodyMedium, color = TextMuted, modifier = Modifier.metroEnter(3))
        Spacer(Modifier.height(16.dp))
        Box(Modifier.fillMaxWidth().height(1.dp).background(Color(0x44FFFFFF)))
        Spacer(Modifier.height(14.dp))
        Row(Modifier.fillMaxWidth().metroEnter(4)) {
            Stat("WIND", "${"%.0f".format(w.windKmh)} km/h", Modifier.weight(1f))
            Stat("HUMIDITY", "${w.humidity}%", Modifier.weight(1f))
            Column(Modifier.weight(1f)) {
                Text("AIR", style = MaterialTheme.typography.labelSmall, color = TextMuted)
                Row(verticalAlignment = Alignment.CenterVertically) {
                    if (w.aqi != null) { Box(Modifier.size(10.dp).background(aqiColor(w.aqi))); Spacer(Modifier.width(6.dp)) }
                    Text(w.aqi?.toString() ?: "--", style = MaterialTheme.typography.headlineSmall)
                }
                if (w.aqiBand.isNotBlank()) Text(w.aqiBand.lowercase(), style = MaterialTheme.typography.bodySmall, color = TextMuted)
            }
        }
        Spacer(Modifier.height(24.dp))
        Text("next hours", style = MaterialTheme.typography.headlineMedium, modifier = Modifier.metroEnter(5))
        Spacer(Modifier.height(10.dp))
        Row(Modifier.fillMaxWidth().metroEnter(6), horizontalArrangement = Arrangement.SpaceBetween) {
            w.hourly.forEach { h ->
                Column(horizontalAlignment = Alignment.Start) {
                    Text("%02d:00".format(h.hour), style = MaterialTheme.typography.bodySmall, color = TextMuted)
                    Text(glyph(h.code), fontSize = 28.sp)
                    Text("${(h.tempC + .5f).toInt()}°", style = MaterialTheme.typography.headlineSmall)
                    if (h.precipPct >= 20) Text("${h.precipPct}%", style = MaterialTheme.typography.bodySmall, color = LocalAccent.current)
                }
            }
        }
        Spacer(Modifier.height(24.dp))
    }
}

@Composable
private fun Stat(label: String, value: String, modifier: Modifier) {
    Column(modifier) {
        Text(label, style = MaterialTheme.typography.labelSmall, color = TextMuted)
        Text(value, style = MaterialTheme.typography.headlineSmall)
    }
}
