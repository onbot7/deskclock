package dev.onbot.deskclock.service

import dev.onbot.deskclock.data.Endpoint
import dev.onbot.deskclock.net.Api
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import dev.onbot.deskclock.net.BridgeState
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.double
import kotlinx.serialization.json.doubleOrNull
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.long
import kotlinx.serialization.json.longOrNull
import kotlinx.serialization.json.put
import okhttp3.OkHttpClient
import okhttp3.Request
import java.time.Instant
import java.util.concurrent.TimeUnit

/**
 * USGS + EMSC are fetched here, on the phone (plenty of RAM, no 4 KB TLS
 * record limit), and pushed to the clock with POST /quake. The clock fetches
 * no quakes itself, so with no app running the last quake ages out.
 * pushNow() runs a round early (at most once a minute), e.g. when the clock
 * has just rebooted and shows no quake.
 */
class QuakeFetcher(
    private val scope: CoroutineScope,
    private val endpoint: suspend () -> Endpoint?,
) {
    private val http = OkHttpClient.Builder()
        .connectTimeout(8, TimeUnit.SECONDS)
        .readTimeout(15, TimeUnit.SECONDS)
        .build()
    private var job: Job? = null
    private val wake = Channel<Unit>(Channel.CONFLATED)
    @Volatile private var lastRun = 0L

    fun pushNow() {
        if (System.currentTimeMillis() - lastRun >= MIN_GAP_MS) wake.trySend(Unit)
    }

    fun start() {
        job = scope.launch {
            while (isActive) {
                val ep = endpoint()
                if (ep != null) {
                    lastRun = System.currentTimeMillis()
                    val errors = listOf(
                        runCatching { push(ep, "usgs", fetchUsgs()) },
                        runCatching { push(ep, "emsc", fetchEmsc()) },
                    ).mapNotNull { it.exceptionOrNull()?.let { e -> e.message ?: e::class.java.simpleName } }
                    if (errors.size < 2) BridgeState.lastQuakeAt.value = System.currentTimeMillis()
                    BridgeState.quakeError.value = errors.firstOrNull()
                }
                withTimeoutOrNull(PERIOD_MS) { wake.receive() }
            }
        }
    }

    fun stop() {
        job?.cancel()
    }

    private suspend fun get(url: String): JsonObject = withContext(Dispatchers.IO) {
        http.newCall(Request.Builder().url(url).header("User-Agent", "deskclock-app").build())
            .execute().use { resp ->
                check(resp.isSuccessful) { "HTTP ${resp.code}" }
                Api.json.parseToJsonElement(resp.body?.string().orEmpty()).jsonObject
            }
    }

    /** GeoJSON: coordinates [lon, lat, depth], properties.time in ms. */
    private fun features(root: JsonObject, timeIso: Boolean): JsonArray = buildJsonArray {
        root["features"]?.jsonArray?.take(MAX_EVENTS)?.forEach { f ->
            val o = f.jsonObject
            val p = o["properties"]?.jsonObject ?: return@forEach
            val c = o["geometry"]?.jsonObject?.get("coordinates")?.jsonArray ?: return@forEach
            val mag = p["mag"]?.jsonPrimitive?.doubleOrNull ?: return@forEach
            if (mag < MIN_MAG) return@forEach
            val t = if (timeIso) {
                runCatching { Instant.parse(p["time"]?.jsonPrimitive?.content ?: "").epochSecond }.getOrNull()
            } else {
                p["time"]?.jsonPrimitive?.longOrNull?.div(1000)
            } ?: return@forEach
            add(buildJsonObject {
                put("id", o["id"]?.jsonPrimitive?.content ?: "")
                put("place", (p["place"] ?: p["flynn_region"])?.jsonPrimitive?.content ?: "")
                put("lat", c[1].jsonPrimitive.double)
                put("lon", c[0].jsonPrimitive.double)
                put("depth_km", c.getOrNull(2)?.jsonPrimitive?.doubleOrNull?.let { kotlin.math.abs(it) } ?: 10.0)
                put("mag", mag)
                put("time", t)
                // USGS's own intensity for the event (ShakeMap), when known
                p["mmi"]?.jsonPrimitive?.doubleOrNull?.let { put("mmi", it) }
            })
        }
    }

    private suspend fun fetchUsgs(): JsonArray =
        features(get("https://earthquake.usgs.gov/earthquakes/feed/v1.0/summary/2.5_day.geojson"), timeIso = false)

    private suspend fun fetchEmsc(): JsonArray {
        val since = Instant.now().minusSeconds(86_400).toString().substringBefore('.')
        return features(get("https://www.seismicportal.eu/fdsnws/event/1/query?format=json" +
            "&limit=$MAX_EVENTS&orderby=time&minmagnitude=$MIN_MAG&starttime=$since"), timeIso = true)
    }

    private suspend fun push(ep: Endpoint, src: String, events: JsonArray) {
        if (events.isEmpty()) return
        Api.postQuakes(ep, buildJsonObject { put("src", src); put("events", events) }.toString())
    }

    companion object {
        const val PERIOD_MS = 5 * 60_000L
        const val MIN_GAP_MS = 60_000L
        const val MAX_EVENTS = 25
        const val MIN_MAG = 4.0
    }
}
