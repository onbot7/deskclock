package dev.onbot.deskclock.ui

import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.data.Pomodoro
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.ui.metro.MetroButton
import dev.onbot.deskclock.ui.metro.MetroFilledButton
import dev.onbot.deskclock.ui.metro.MetroHint
import dev.onbot.deskclock.ui.metro.MetroSlider
import dev.onbot.deskclock.ui.theme.TextMuted
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/** Pomodoro focus timer: the clock runs it, this page starts and steers it. */
@Composable
fun FocusScreen(modifier: Modifier = Modifier, snackbar: (String) -> Unit) {
    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val scope = rememberCoroutineScope()
    var state by remember { mutableStateOf<Pomodoro?>(null) }
    var label by remember { mutableStateOf("") }
    var work by remember { mutableFloatStateOf(25f) }
    var brk by remember { mutableFloatStateOf(5f) }
    var long by remember { mutableFloatStateOf(15f) }
    var rounds by remember { mutableFloatStateOf(4f) }

    // live view while the page is open
    LaunchedEffect(endpoint) {
        val ep = endpoint ?: return@LaunchedEffect
        while (true) {
            runCatching { Api.pomodoro(ep) }.onSuccess { state = it }
            delay(1000)
        }
    }

    fun send(action: String) {
        val ep = endpoint ?: return snackbar("Pair the clock first")
        scope.launch {
            runCatching {
                Api.pomodoroCmd(ep, action, work.toInt(), brk.toInt(), long.toInt(), rounds.toInt(), label.trim())
            }.onSuccess { state = it }.onFailure { snackbar("Failed: ${it.message}") }
        }
    }

    Column(modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(start = 16.dp, end = 16.dp, top = 12.dp, bottom = 24.dp)) {
        val s = state
        val active = s != null && s.phase != "idle"
        SectionCard(title = if (active) s!!.phase.replace('_', ' ').uppercase() + " · ROUND ${s.round} OF ${s.rounds}" else "FOCUS") {
            if (active) {
                Text("%d:%02d".format(s!!.remainingS / 60, s.remainingS % 60),
                    fontSize = 64.sp, fontWeight = FontWeight.Light)
                if (s.label.isNotEmpty()) Text(s.label, style = MaterialTheme.typography.titleMedium)
                if (s.paused) Text("paused", color = TextMuted)
                Spacer(Modifier.height(12.dp))
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    MetroFilledButton(onClick = { send(if (s.paused) "resume" else "pause") }) {
                        Text(if (s.paused) "resume" else "pause")
                    }
                    MetroButton(onClick = { send("skip") }) { Text("skip") }
                    MetroButton(onClick = { send("stop") }) { Text("stop") }
                }
                MetroHint("Tap the clock's pad to pause or resume. The ring fills as the time passes.")
            } else {
                Text("No session running", style = MaterialTheme.typography.titleMedium)
                MetroHint("The clock runs the timer, so it keeps going while your phone sleeps.")
            }
        }

        SectionCard(title = "NEW SESSION") {
            OutlinedTextField(label, { if (it.length <= 23) label = it }, label = { Text("What are you working on?") },
                singleLine = true, modifier = Modifier.fillMaxWidth())
            Spacer(Modifier.height(8.dp))
            Text("work ${work.toInt()} min", color = TextMuted)
            MetroSlider(work, { work = it }, valueRange = 5f..90f, steps = 16)
            Text("break ${brk.toInt()} min", color = TextMuted)
            MetroSlider(brk, { brk = it }, valueRange = 1f..30f, steps = 28)
            Text("long break ${long.toInt()} min", color = TextMuted)
            MetroSlider(long, { long = it }, valueRange = 5f..60f, steps = 10)
            Text("rounds ${rounds.toInt()}", color = TextMuted)
            MetroSlider(rounds, { rounds = it }, valueRange = 1f..12f, steps = 10)
            Spacer(Modifier.height(8.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                MetroFilledButton(onClick = { send("start") }) { Text(if (active) "restart" else "start") }
                MetroButton(onClick = { work = 25f; brk = 5f; long = 15f; rounds = 4f }) { Text("classic 25/5") }
                MetroButton(onClick = { work = 50f; brk = 10f; long = 20f; rounds = 3f }) { Text("deep 50/10") }
            }
        }
    }
}
