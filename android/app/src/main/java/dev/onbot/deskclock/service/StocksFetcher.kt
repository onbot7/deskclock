package dev.onbot.deskclock.service

import dev.onbot.deskclock.data.Endpoint
import dev.onbot.deskclock.data.Markets
import dev.onbot.deskclock.net.Api
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/**
 * Prices for the clock's markets cards: while an enabled markets card exists,
 * fetch its symbols from Yahoo at the card's refresh rate (minimum 1 min)
 * and POST /stocks. The clock never fetches prices itself.
 */
class StocksFetcher(
    private val scope: CoroutineScope,
    private val endpoint: suspend () -> Endpoint?,
) {
    private var job: Job? = null
    private var lastFetch = 0L

    fun start() {
        job = scope.launch {
            while (isActive) {
                runCatching { tick() }
                delay(30_000)
            }
        }
    }

    fun stop() {
        job?.cancel()
    }

    /** Run a round now (after cards were edited). */
    fun kick() {
        lastFetch = 0
        // after a card save: let the clock finish its NVS write first
        scope.launch { kotlinx.coroutines.delay(2000); runCatching { tick() } }
    }

    private suspend fun tick() {
        val ep = endpoint() ?: return
        val cards = Api.cards(ep).filter { it.enabled && it.type == "stocks" }
        if (cards.isEmpty()) return
        val everyMs = cards.minOf { it.refresh.coerceIn(1, 60) } * 60_000L
        val now = System.currentTimeMillis()
        if (now - lastFetch < everyMs) return
        lastFetch = now
        val symbols = cards.flatMap { it.symbols }.distinct()
        val quotes = symbols.mapNotNull { s -> Api.yahoo(Markets.chartUrl(s))?.let { Markets.parseChart(it) } }
        if (quotes.isNotEmpty()) {
            Api.retryBusy { Api.postStocks(ep, quotes.map { q -> q.copy(pts = Markets.thin(q.pts.takeLast(96))) }) }
        }
    }

    companion object {
        @Volatile var instance: StocksFetcher? = null
    }
}
