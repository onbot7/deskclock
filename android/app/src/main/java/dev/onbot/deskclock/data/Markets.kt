package dev.onbot.deskclock.data

import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.doubleOrNull
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.longOrNull

/**
 * Yahoo Finance's keyless (and unofficial) chart and search endpoints, for
 * the clock's markets cards. Pure parsing, unit-tested on saved responses.
 */
object Markets {
    /** Points the clock keeps per quote (firmware feeds/stocks.h STK_PTS). */
    const val CLOCK_PTS = 32

    /** Every k-th point from the first, as the clock would thin them: sending
     *  only these keeps the /stocks body (and its parse on the clock) small. */
    fun thin(pts: List<Double>, max: Int = CLOCK_PTS): List<Double> {
        if (pts.size <= max) return pts
        val k = (pts.size + max - 1) / max
        return pts.filterIndexed { i, _ -> i % k == 0 }.take(max)
    }

    enum class Country(val label: String, val suffixes: List<String>, val defaults: List<String>) {
        US("United States", emptyList(), listOf("^GSPC", "AAPL", "MSFT", "NVDA", "GOOGL", "AMZN")),
        INDIA("India", listOf(".NS", ".BO"), listOf("^NSEI", "RELIANCE.NS", "TCS.NS", "INFY.NS", "HDFCBANK.NS", "ITC.NS")),
        UK("United Kingdom", listOf(".L"), listOf("^FTSE", "VOD.L", "BP.L", "HSBA.L", "AZN.L", "SHEL.L")),
        JAPAN("Japan", listOf(".T"), listOf("^N225", "7203.T", "6758.T", "9984.T", "8306.T", "6861.T")),
        GERMANY("Germany", listOf(".DE"), listOf("^GDAXI", "SAP.DE", "SIE.DE", "ALV.DE", "BMW.DE", "BAS.DE")),
    }

    data class Hit(val symbol: String, val name: String, val exchange: String)

    private val json = Json { ignoreUnknownKeys = true }

    fun chartUrl(sym: String) =
        "https://query1.finance.yahoo.com/v8/finance/chart/${java.net.URLEncoder.encode(sym, "UTF-8")}?range=1d&interval=15m"

    fun searchUrl(q: String) =
        "https://query1.finance.yahoo.com/v1/finance/search?quotesCount=10&newsCount=0&q=${java.net.URLEncoder.encode(q, "UTF-8")}"

    /** Quote from a chart response, or null when Yahoo has no result. */
    fun parseChart(body: String): StockQuote? = runCatching {
        val r = json.parseToJsonElement(body).jsonObject["chart"]!!.jsonObject["result"]!!.jsonArray[0].jsonObject
        val m = r["meta"]!!.jsonObject
        val closes = r["indicators"]?.jsonObject?.get("quote")?.jsonArray?.getOrNull(0)?.jsonObject?.get("close") as? JsonArray
        StockQuote(
            sym = m["symbol"]!!.jsonPrimitive.content,
            name = (m["shortName"] ?: m["longName"])?.jsonPrimitive?.contentOrNull ?: "",
            cur = m["currency"]?.jsonPrimitive?.contentOrNull ?: "",
            price = m["regularMarketPrice"]!!.jsonPrimitive.doubleOrNull!!,
            prev = (m["chartPreviousClose"] ?: m["previousClose"])!!.jsonPrimitive.doubleOrNull!!,
            ts = m["regularMarketTime"]?.jsonPrimitive?.longOrNull ?: 0,
            pts = closes?.mapNotNull { it.jsonPrimitive.doubleOrNull } ?: emptyList(),
        )
    }.getOrNull()

    /** Search hits listed on the country's exchanges (US = no suffix). */
    fun filterSearch(body: String, c: Country): List<Hit> = runCatching {
        json.parseToJsonElement(body).jsonObject["quotes"]!!.jsonArray.mapNotNull {
            val o = it.jsonObject
            val sym = o["symbol"]?.jsonPrimitive?.contentOrNull ?: return@mapNotNull null
            val type = o["quoteType"]?.jsonPrimitive?.contentOrNull ?: ""
            if (type != "EQUITY" && type != "INDEX" && type != "ETF") return@mapNotNull null
            val local = if (c.suffixes.isEmpty()) '.' !in sym else c.suffixes.any { s -> sym.endsWith(s) }
            if (!local) return@mapNotNull null
            Hit(sym, (o["shortname"] ?: o["longname"])?.jsonPrimitive?.contentOrNull ?: sym,
                o["exchDisp"]?.jsonPrimitive?.contentOrNull ?: "")
        }
    }.getOrDefault(emptyList())
}
