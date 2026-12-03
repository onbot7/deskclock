package dev.onbot.deskclock.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.data.Card
import dev.onbot.deskclock.data.Markets
import dev.onbot.deskclock.data.StockAlert
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.service.StocksFetcher
import dev.onbot.deskclock.ui.metro.MetroButton
import dev.onbot.deskclock.ui.metro.MetroChip
import dev.onbot.deskclock.ui.metro.MetroFilledButton
import dev.onbot.deskclock.ui.metro.MetroHint
import dev.onbot.deskclock.ui.metro.MetroListItem
import dev.onbot.deskclock.ui.metro.MetroSlider
import dev.onbot.deskclock.ui.metro.MetroToggle
import dev.onbot.deskclock.ui.theme.TextMuted
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/** Clock cards (slides 9-12): notes and markets, up to four. */
@Composable
fun CardsScreen(modifier: Modifier = Modifier, snackbar: (String) -> Unit) {
    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val scope = rememberCoroutineScope()
    var cards by remember { mutableStateOf<List<Card>>(emptyList()) }
    var editing by remember { mutableIntStateOf(-1) }
    var loaded by remember { mutableStateOf(false) }

    LaunchedEffect(endpoint) {
        val ep = endpoint ?: return@LaunchedEffect
        runCatching { Api.cards(ep) }.onSuccess { cards = it; loaded = true }
            .onFailure { snackbar("Could not read cards: ${it.message}") }
    }

    fun save(list: List<Card>, popup: Int? = null) {
        val ep = endpoint ?: return snackbar("Pair the clock first")
        scope.launch {
            runCatching { Api.retryBusy { Api.putCards(ep, list, popup) } }
                .onSuccess {
                    cards = list
                    StocksFetcher.instance?.kick()      // prices right away for new symbols
                    snackbar(if (popup != null) "Showing it on the clock" else "Saved")
                }
                .onFailure { snackbar("Not saved: ${it.message}") }
        }
    }

    Column(modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(start = 16.dp, end = 16.dp, top = 12.dp, bottom = 24.dp)) {
        SectionCard(title = "CARDS ON THE CLOCK") {
            if (!loaded) MetroHint("Connecting to the clock...")
            if (loaded && cards.isEmpty()) MetroHint("No cards yet. Add a note or a markets card.")
            cards.forEachIndexed { i, c ->
                Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                    Column(Modifier.weight(1f).clickable { editing = if (editing == i) -1 else i }.padding(vertical = 6.dp)) {
                        Text(c.title, style = MaterialTheme.typography.titleMedium)
                        Text(if (c.type == "stocks") "markets · ${c.symbols.joinToString(", ")}"
                             else "note · ${c.text.take(40)}", color = TextMuted, maxLines = 1)
                    }
                    MetroToggle(c.enabled, { on -> save(cards.toMutableList().also { it[i] = c.copy(enabled = on) }) })
                }
                if (editing == i) {
                    CardEditor(
                        card = c,
                        onSave = { edited, show -> editing = -1; save(cards.toMutableList().also { it[i] = edited }, if (show) i else null) },
                        onDelete = { editing = -1; save(cards.toMutableList().also { it.removeAt(i) }) },
                    )
                }
            }
            if (cards.size < 4) {
                Spacer(Modifier.height(8.dp))
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    MetroButton(onClick = {
                        cards = cards + Card(type = "message", title = "note", text = "Write something")
                        editing = cards.size - 1
                    }) { Text("+ note") }
                    MetroButton(onClick = {
                        cards = cards + Card(type = "stocks", title = "markets", symbols = Markets.Country.US.defaults)
                        editing = cards.size - 1
                    }) { Text("+ markets") }
                }
            }
        }
    }
}

private val SWATCHES = listOf(-1, 0x1D1D1D, 0x1BA1E2, 0xA4C400, 0xE51400, 0xFA6800, 0xAA00FF, 0x008A00, 0xD80073)
private val DAYS = listOf("M", "T", "W", "T", "F", "S", "S")

@Composable
private fun CardEditor(card: Card, onSave: (Card, Boolean) -> Unit, onDelete: () -> Unit) {
    var c by remember(card) { mutableStateOf(card) }
    Column(Modifier.fillMaxWidth().border(1.dp, Color(0xFF333333)).padding(12.dp)) {
        OutlinedTextField(c.title, { if (it.length <= 23) c = c.copy(title = it) }, label = { Text("title (top of the slide)") },
            singleLine = true, modifier = Modifier.fillMaxWidth())
        Spacer(Modifier.height(8.dp))
        if (c.type == "message") NoteFields(c) { c = it } else MarketFields(c) { c = it }

        Spacer(Modifier.height(8.dp))
        Text("background", color = TextMuted)
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            SWATCHES.forEach { col ->
                val sel = c.color == col
                Box(
                    Modifier.size(36.dp)
                        .background(if (col < 0) Color(0xFF444466) else Color(0xFF000000 or col.toLong()))
                        .border(if (sel) 3.dp else 1.dp, if (sel) Color.White else Color(0xFF555555))
                        .clickable { c = c.copy(color = col) },
                    contentAlignment = Alignment.Center,
                ) { if (col < 0) Text("wall", color = Color.White, style = MaterialTheme.typography.labelSmall) }
            }
        }
        Spacer(Modifier.height(8.dp))
        Text("days", color = TextMuted)
        Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
            DAYS.forEachIndexed { d, name ->
                val on = c.days and (1 shl d) != 0
                MetroChip(selected = on, onClick = {
                    val next = c.days xor (1 shl d)
                    if (next != 0) c = c.copy(days = next)
                }, label = { Text(name) })
            }
        }
        Text(if (c.from == c.to) "hours: all day" else "hours: %02d:00 to %02d:00".format(c.from, c.to), color = TextMuted)
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("from", Modifier.width(40.dp), color = TextMuted)
            MetroSlider(c.from.toFloat(), { c = c.copy(from = it.toInt()) }, Modifier.weight(1f), valueRange = 0f..23f, steps = 22)
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("to", Modifier.width(40.dp), color = TextMuted)
            MetroSlider(c.to.toFloat(), { c = c.copy(to = it.toInt()) }, Modifier.weight(1f), valueRange = 0f..23f, steps = 22)
        }
        Text("on screen ${c.dwell} s", color = TextMuted)
        MetroSlider(c.dwell.toFloat(), { c = c.copy(dwell = it.toInt()) }, valueRange = 3f..60f, steps = 56)
        Spacer(Modifier.height(8.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            MetroFilledButton(onClick = { onSave(c, false) }) { Text("save") }
            MetroButton(onClick = { onSave(c, true) }) { Text("save & show now") }
            MetroButton(onClick = onDelete) { Text("delete") }
        }
    }
}

@Composable
private fun NoteFields(c: Card, update: (Card) -> Unit) {
    OutlinedTextField(c.text, { if (it.toByteArray().size < 160) update(c.copy(text = it)) },
        label = { Text("note") }, minLines = 3, modifier = Modifier.fillMaxWidth())
    OutlinedTextField(c.footer, { if (it.toByteArray().size < 40) update(c.copy(footer = it)) },
        label = { Text("footer (optional)") }, singleLine = true, modifier = Modifier.fillMaxWidth())
    Spacer(Modifier.height(6.dp))
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        listOf("small", "medium", "large").forEach { s ->
            MetroChip(selected = c.size == s, onClick = { update(c.copy(size = s)) }, label = { Text(s) })
        }
        Spacer(Modifier.width(8.dp))
        listOf("left", "center").forEach { a ->
            MetroChip(selected = c.align == a, onClick = { update(c.copy(align = a)) }, label = { Text(a) })
        }
    }
    MetroHint("The clock shows the date and time it received the note.")
}

@Composable
private fun MarketFields(c: Card, update: (Card) -> Unit) {
    var country by remember { mutableStateOf(Markets.Country.US) }
    var query by remember { mutableStateOf("") }
    var hits by remember { mutableStateOf<List<Markets.Hit>>(emptyList()) }
    LaunchedEffect(query, country) {
        if (query.trim().length < 2) { hits = emptyList(); return@LaunchedEffect }
        delay(350)
        hits = Api.yahoo(Markets.searchUrl(query.trim()))?.let { Markets.filterSearch(it, country) } ?: emptyList()
    }
    Text("market", color = TextMuted)
    Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        Markets.Country.entries.forEach { k ->
            MetroChip(selected = country == k, onClick = { country = k }, label = { Text(k.label) })
        }
    }
    MetroButton(onClick = { update(c.copy(symbols = country.defaults)) }) { Text("use ${country.label} defaults") }
    Spacer(Modifier.height(6.dp))
    Text("symbols (first one is shown large, up to 6)", color = TextMuted)
    c.symbols.forEachIndexed { i, s ->
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(s, Modifier.weight(1f), style = MaterialTheme.typography.titleMedium)
            if (i > 0) MetroButton(onClick = {
                update(c.copy(symbols = c.symbols.toMutableList().also { l -> l.add(0, l.removeAt(i)) }))
            }) { Text("top") }
            Spacer(Modifier.width(6.dp))
            MetroButton(onClick = { update(c.copy(symbols = c.symbols - s, alerts = c.alerts - s)) }) { Text("remove") }
        }
        AlertRow(c, s, update)
    }
    if (c.symbols.size < 6) {
        OutlinedTextField(query, { query = it }, label = { Text("search a stock or index") },
            singleLine = true, modifier = Modifier.fillMaxWidth())
        hits.take(6).forEach { h ->
            MetroListItem(title = h.symbol, subtitle = "${h.name} · ${h.exchange}", onClick = {
                if (h.symbol !in c.symbols) update(c.copy(symbols = c.symbols + h.symbol))
                query = ""
            })
        }
    }
    Row(verticalAlignment = Alignment.CenterVertically) {
        Text("green / red colours", Modifier.weight(1f))
        MetroToggle(c.redgreen, { update(c.copy(redgreen = it)) })
    }
    Text("refresh every ${c.refresh} min", color = TextMuted)
    MetroSlider(c.refresh.toFloat(), { update(c.copy(refresh = it.toInt())) }, valueRange = 1f..60f, steps = 58)
    MetroHint("Prices come from Yahoo Finance (unofficial, may be delayed). The app fetches them; the clock shows the last prices for an hour.")
}

@Composable
private fun AlertRow(c: Card, sym: String, update: (Card) -> Unit) {
    val a = c.alerts[sym] ?: StockAlert()
    fun set(above: Double?, below: Double?) {
        val m = c.alerts.toMutableMap()
        if (above == null && below == null) m.remove(sym) else m[sym] = StockAlert(above, below)
        update(c.copy(alerts = m))
    }
    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        OutlinedTextField(a.above?.toString() ?: "", { set(it.toDoubleOrNull(), a.below) },
            label = { Text("alert above") }, singleLine = true, modifier = Modifier.weight(1f),
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal))
        OutlinedTextField(a.below?.toString() ?: "", { set(a.above, it.toDoubleOrNull()) },
            label = { Text("alert below") }, singleLine = true, modifier = Modifier.weight(1f),
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal))
    }
}
