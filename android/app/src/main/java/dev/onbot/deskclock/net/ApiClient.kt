package dev.onbot.deskclock.net

import dev.onbot.deskclock.data.CmdBody
import dev.onbot.deskclock.data.DeviceConfig
import dev.onbot.deskclock.data.Endpoint
import dev.onbot.deskclock.data.LedEffects
import dev.onbot.deskclock.data.MediaUpdate
import dev.onbot.deskclock.data.NotifyUpdate
import dev.onbot.deskclock.data.Status
import dev.onbot.deskclock.data.WallpaperState
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import kotlinx.serialization.json.double
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.doubleOrNull
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.put
import kotlinx.serialization.json.buildJsonObject
import okhttp3.Request
import okhttp3.RequestBody.Companion.toRequestBody
import java.util.concurrent.TimeUnit

class ApiException(val code: Int, message: String) : Exception("HTTP $code: $message")

/**
 * Thin, stateless client for the device API (plan §6).
 *
 * Every call takes an [Endpoint] rather than holding one, so the service and
 * the UI can never disagree about which device they are talking to.
 */
class ApiClient {

    private val client = OkHttpClient.Builder()
        .connectTimeout(4, TimeUnit.SECONDS)
        .readTimeout(8, TimeUnit.SECONDS)
        .writeTimeout(30, TimeUnit.SECONDS)
        .retryOnConnectionFailure(true)
        .build()

    val json = Json {
        ignoreUnknownKeys = true
        explicitNulls = false
        encodeDefaults = true
        isLenient = true
    }

    private val jsonMedia = "application/json; charset=utf-8".toMediaType()

    // -- reads -------------------------------------------------------------

    suspend fun health(endpoint: Endpoint): Boolean = try {
        val req = Request.Builder()
            .url(endpoint.baseUrl + "/health")
            .get()
            .build()
        exec(req)
        true
    } catch (_: Exception) {
        false
    }

    suspend fun status(endpoint: Endpoint): Status {
        val req = auth(endpoint, "/status").get().build()
        return json.decodeFromString(Status.serializer(), exec(req))
    }

    suspend fun config(endpoint: Endpoint): DeviceConfig {
        val req = auth(endpoint, "/config").get().build()
        return json.decodeFromString(DeviceConfig.serializer(), exec(req))
    }

    suspend fun effects(endpoint: Endpoint): LedEffects {
        val req = auth(endpoint, "/effects").get().build()
        return json.decodeFromString(LedEffects.serializer(), exec(req))
    }

    /** What the ring shows right now (firmware 2.1.4+). */
    suspend fun ledState(endpoint: Endpoint): dev.onbot.deskclock.data.LedState {
        val req = auth(endpoint, "/led/state").get().build()
        return json.decodeFromString(dev.onbot.deskclock.data.LedState.serializer(), exec(req))
    }

    suspend fun wallpaper(endpoint: Endpoint): WallpaperState {
        val req = auth(endpoint, "/wallpaper").get().build()
        return json.decodeFromString(WallpaperState.serializer(), exec(req))
    }

    /** A 404 means the slot has no uploaded preview yet. */
    suspend fun wallpaperPreview(endpoint: Endpoint, slot: Int): ByteArray? =
        withContext(Dispatchers.IO) {
            val req = auth(endpoint, "/wallpaper/preview?slot=$slot").get().build()
            client.newCall(req).execute().use { resp ->
                if (resp.code == 404) return@use null
                if (!resp.isSuccessful) {
                    throw ApiException(resp.code, resp.body?.string().orEmpty())
                }
                resp.body?.bytes()
            }
        }

    // -- writes ------------------------------------------------------------

    suspend fun putConfig(endpoint: Endpoint, config: DeviceConfig) {
        val body = json.encodeToString(DeviceConfig.serializer(), config)
        val req = auth(endpoint, "/config")
            .post(body.toRequestBody(jsonMedia))
            .build()
        exec(req)
    }

    data class Place(val name: String, val admin1: String, val country: String, val lat: Double, val lon: Double)

    /** Open-Meteo geocoding (keyless). */
    suspend fun searchCity(q: String): List<Place> = withContext(Dispatchers.IO) {
        val url = "https://geocoding-api.open-meteo.com/v1/search?count=6&language=en&format=json&name=" +
            java.net.URLEncoder.encode(q, "UTF-8")
        client.newCall(Request.Builder().url(url).build()).execute().use { r ->
            val root = json.parseToJsonElement(r.body?.string().orEmpty()).jsonObject
            root["results"]?.jsonArray?.mapNotNull { e ->
                val o = e.jsonObject
                Place(
                    o["name"]?.jsonPrimitive?.content ?: "",
                    o["admin1"]?.jsonPrimitive?.content ?: "",
                    o["country"]?.jsonPrimitive?.content ?: "",
                    o["latitude"]?.jsonPrimitive?.doubleOrNull ?: return@mapNotNull null,
                    o["longitude"]?.jsonPrimitive?.doubleOrNull ?: return@mapNotNull null,
                )
            } ?: emptyList()
        }
    }

    /** New Wi-Fi credentials for the clock (also works on its 192.168.4.1 setup AP). */
    suspend fun setWifi(endpoint: Endpoint, ssid: String, pass: String) {
        val body = buildJsonObject { put("ssid", ssid); put("pass", pass) }.toString()
        exec(auth(endpoint, "/wifi").post(body.toRequestBody(jsonMedia)).build())
    }

    /** USGS / EMSC events fetched on the phone (see QuakeFetcher). */
    suspend fun postQuakes(endpoint: Endpoint, json: String) {
        val req = auth(endpoint, "/quake").post(json.toRequestBody(jsonMedia)).build()
        exec(req)
    }

    /** Sends only the given keys (the firmware applies partial /config). */
    suspend fun patchConfig(endpoint: Endpoint, fields: Map<String, Any>) {
        val body = configPatchBody(fields)
        val req = auth(endpoint, "/config").post(body.toRequestBody(jsonMedia)).build()
        exec(req)
    }

    /** needArt: the clock is not showing this track's art and wants it
     *  uploaded. lyricsView: the clock is showing its lyrics view. */
    data class MediaReply(val needArt: Boolean, val lyricsView: Boolean)

    suspend fun postMedia(endpoint: Endpoint, update: MediaUpdate): MediaReply {
        val body = json.encodeToString(MediaUpdate.serializer(), update)
        val req = auth(endpoint, "/media")
            .post(body.toRequestBody(jsonMedia))
            .build()
        val r = exec(req)
        return MediaReply(r.contains("\"need_art\":true"), r.contains("\"lyrics_view\":true"))
    }

    /** Colour picker, live: the clock shows it at once without saving. */
    suspend fun ledPreview(endpoint: Endpoint, hex: String) {
        val req = auth(endpoint, "/cmd").post("{\"led_preview\":\"$hex\"}".toRequestBody(jsonMedia)).build()
        exec(req)
    }

    /** Live sync for the song effect: only the given keys are sent. The
     *  clock clears it on a track change. */
    suspend fun mediaSync(endpoint: Endpoint, offsetMs: Int? = null, bpm: Double? = null, phaseMs: Long? = null) {
        val req = auth(endpoint, "/media/sync")
            .post(mediaSyncBody(offsetMs, bpm, phaseMs).toRequestBody(jsonMedia)).build()
        exec(req)
    }

    /** The song map for the "song" LED effect (util/SongMap.body()). */
    suspend fun postSongMap(endpoint: Endpoint, body: String) {
        val req = auth(endpoint, "/media/map")
            .post(body.toRequestBody("text/plain".toMediaType()))
            .build()
        exec(req)
    }

    /** The clock's reliability event log, newest first. */
    suspend fun log(endpoint: Endpoint): List<dev.onbot.deskclock.data.ClockEvent> {
        val req = auth(endpoint, "/log").get().build()
        return json.decodeFromString(dev.onbot.deskclock.data.ClockLog.serializer(), exec(req)).events
    }

    /** Whether the clock shows its lyrics view, from the tiny /health reply. */
    suspend fun lyricsView(endpoint: Endpoint): Boolean {
        val req = Request.Builder().url(endpoint.baseUrl + "/health").get().build()
        return exec(req).contains("\"lyrics_view\":true")
    }

    /** The clock answers 503 when its RAM is busy (an HTTPS fetch, or text
     *  over budget): wait a second and try again, a few times. */
    suspend fun <T> retryBusy(times: Int = 5, block: suspend () -> T): T {
        var n = 0
        while (true) {
            try {
                return block()
            } catch (e: ApiException) {
                if (e.code != 503 || ++n >= times) throw e
                kotlinx.coroutines.delay(1000)
            }
        }
    }

    suspend fun postNotify(endpoint: Endpoint, update: NotifyUpdate) {
        val body = json.encodeToString(NotifyUpdate.serializer(), update)
        val req = auth(endpoint, "/notify")
            .post(body.toRequestBody(jsonMedia))
            .build()
        exec(req)
    }

    /** Cover as JPEG or raw "R565" (see encodeArtRaw). */
    suspend fun postArt(endpoint: Endpoint, artId: String, body: ByteArray) {
        val raw = body.size > 4 && body[0] == 'R'.code.toByte() && body[1] == '5'.code.toByte()
        val req = auth(endpoint, "/media/art")
            .header("X-Art-Id", artId)
            .header("X-Art-Sha256", dev.onbot.deskclock.util.sha256Hex(body))
            .post(body.toRequestBody((if (raw) "application/octet-stream" else "image/jpeg").toMediaType()))
            .build()
        exec(req)
    }

    /** A phone-drawn text line for the music slide: slot = title, artist, lyric, next.
     *  An empty body clears the slot. */
    /** Boot logo mask (RLE4, util/LogoMask); an empty body removes it. */
    suspend fun postBootLogo(endpoint: Endpoint, body: ByteArray) {
        val req = auth(endpoint, "/boot/logo")
            .post(body.toRequestBody("application/octet-stream".toMediaType()))
            .build()
        exec(req)
    }

    /** Returns whether the clock is (still) showing its lyrics view. */
    suspend fun postText(endpoint: Endpoint, slot: String, img: ByteArray): Boolean {
        val req = auth(endpoint, "/media/text?slot=$slot")
            .post(img.toRequestBody("application/octet-stream".toMediaType()))
            .build()
        return exec(req).contains("\"lyrics_view\":true")
    }

    /** Framing expected by the firmware: u16 LE preview length, preview, JPEG. */
    suspend fun putWallpaper(
        endpoint: Endpoint,
        slot: Int,
        name: String,
        jpeg: ByteArray,
        preview: ByteArray,
    ) {
        require(preview.size in 1..4096) { "preview too large" }
        val body = ByteArray(2 + preview.size + jpeg.size)
        body[0] = (preview.size and 0xff).toByte()
        body[1] = ((preview.size shr 8) and 0xff).toByte()
        System.arraycopy(preview, 0, body, 2, preview.size)
        System.arraycopy(jpeg, 0, body, 2 + preview.size, jpeg.size)
        val req = auth(endpoint, "/wallpaper?slot=$slot")
            .header("X-Wall-Name", name.take(31))
            .post(body.toRequestBody("application/octet-stream".toMediaType()))
            .build()
        exec(req)
    }

    /** Dithered RGB565 wallpaper: u16 LE preview length, preview JPEG, then
     * exactly 153,600 pixel bytes. X-Wall-Crc32 lets the clock verify its
     * flash readback against what we sent. */
    suspend fun putWallpaperRaw(
        endpoint: Endpoint,
        slot: Int,
        name: String,
        pixels: ByteArray,
        preview: ByteArray,
    ) {
        require(preview.size in 1..4096) { "preview too large" }
        require(pixels.size == 240 * 320 * 2) { "wallpaper must be 240x320 RGB565" }
        val body = ByteArray(2 + preview.size + pixels.size)
        body[0] = (preview.size and 0xff).toByte()
        body[1] = ((preview.size shr 8) and 0xff).toByte()
        System.arraycopy(preview, 0, body, 2, preview.size)
        System.arraycopy(pixels, 0, body, 2 + preview.size, pixels.size)
        val crc = java.util.zip.CRC32().apply { update(pixels) }.value
        val req = auth(endpoint, "/wallpaper?slot=$slot&format=rgb565")
            .header("X-Wall-Name", name.take(31))
            .header("X-Wall-Crc32", "%08x".format(crc))
            .post(body.toRequestBody("application/octet-stream".toMediaType()))
            .build()
        exec(req)
    }

    /** PixelForge: 7 RGB triples, [count=7][R,G,B]x7. */
    suspend fun putLedPixels(endpoint: Endpoint, pixels: ByteArray, durationMs: Int) {
        val req = auth(endpoint, "/led/pixels")
            .header("X-Duration-Ms", durationMs.coerceIn(0, 60000).toString())
            .post(pixels.toRequestBody("application/octet-stream".toMediaType()))
            .build()
        exec(req)
    }

    suspend fun clearLedPixels(endpoint: Endpoint) {
        val req = auth(endpoint, "/led/pixels").delete().build()
        exec(req)
    }

    suspend fun cmd(endpoint: Endpoint, body: CmdBody) {
        val payload = json.encodeToString(CmdBody.serializer(), body)
        val req = auth(endpoint, "/cmd")
            .post(payload.toRequestBody(jsonMedia))
            .build()
        exec(req)
    }

    /** The clock's saved crash dump (ELF core, decode with the matching
     *  firmware ELF), or null when there is none. */
    suspend fun coredump(endpoint: Endpoint): ByteArray? = withContext(Dispatchers.IO) {
        val req = auth(endpoint, "/coredump").get().build()
        client.newBuilder().readTimeout(30, TimeUnit.SECONDS).build().newCall(req).execute().use { r ->
            if (r.code == 404) return@withContext null
            if (!r.isSuccessful) throw ApiException(r.code, r.message)
            r.body?.bytes()
        }
    }

    suspend fun clearCoredump(endpoint: Endpoint) {
        exec(auth(endpoint, "/cmd").post("{\"coredump_erase\":true}".toRequestBody(jsonMedia)).build())
    }

    /** New API token: the old one stops working at once; returns the new one. */
    suspend fun rotateToken(endpoint: Endpoint): String {
        val req = auth(endpoint, "/cmd").post("{\"rotate_token\":true}".toRequestBody(jsonMedia)).build()
        val body = exec(req)
        return Regex("\"token\"\\s*:\\s*\"([^\"]+)\"").find(body)?.groupValues?.get(1)
            ?: throw ApiException(500, "no token in reply")
    }

    // -- app-fed slides ------------------------------------------------------

    suspend fun cards(endpoint: Endpoint): List<dev.onbot.deskclock.data.Card> =
        json.decodeFromString(dev.onbot.deskclock.data.CardsBody.serializer(), exec(auth(endpoint, "/cards").get().build())).cards

    /** Full replace; [popup] = index of a card to show right away. */
    suspend fun putCards(endpoint: Endpoint, cards: List<dev.onbot.deskclock.data.Card>, popup: Int? = null) {
        val body = json.encodeToString(dev.onbot.deskclock.data.CardsBody.serializer(), dev.onbot.deskclock.data.CardsBody(cards, popup))
        exec(auth(endpoint, "/cards").post(body.toRequestBody(jsonMedia)).build())
    }

    suspend fun postStocks(endpoint: Endpoint, quotes: List<dev.onbot.deskclock.data.StockQuote>) {
        val body = json.encodeToString(dev.onbot.deskclock.data.QuotesBody.serializer(), dev.onbot.deskclock.data.QuotesBody(quotes))
        exec(auth(endpoint, "/stocks").post(body.toRequestBody(jsonMedia)).build())
    }

    suspend fun pomodoro(endpoint: Endpoint): dev.onbot.deskclock.data.Pomodoro =
        json.decodeFromString(dev.onbot.deskclock.data.Pomodoro.serializer(), exec(auth(endpoint, "/pomodoro").get().build()))

    /** action = start | pause | resume | skip | stop (start takes the extras). */
    suspend fun pomodoroCmd(endpoint: Endpoint, action: String, workMin: Int = 25, breakMin: Int = 5,
                            longMin: Int = 15, rounds: Int = 4, label: String = ""): dev.onbot.deskclock.data.Pomodoro {
        val o = kotlinx.serialization.json.buildJsonObject {
            put("action", kotlinx.serialization.json.JsonPrimitive(action))
            if (action == "start") {
                put("work_min", kotlinx.serialization.json.JsonPrimitive(workMin))
                put("break_min", kotlinx.serialization.json.JsonPrimitive(breakMin))
                put("long_min", kotlinx.serialization.json.JsonPrimitive(longMin))
                put("rounds", kotlinx.serialization.json.JsonPrimitive(rounds))
                put("label", kotlinx.serialization.json.JsonPrimitive(label))
            }
        }
        val res = exec(auth(endpoint, "/pomodoro").post(o.toString().toRequestBody(jsonMedia)).build())
        return json.decodeFromString(dev.onbot.deskclock.data.Pomodoro.serializer(), res)
    }

    /** Public Yahoo Finance request (no clock auth). */
    suspend fun yahoo(url: String): String? = withContext(Dispatchers.IO) {
        runCatching {
            client.newCall(Request.Builder().url(url).header("User-Agent", "Mozilla/5.0 (deskclock)").build())
                .execute().use { r -> if (r.isSuccessful) r.body?.string() else null }
        }.getOrNull()
    }

    // -- plumbing ----------------------------------------------------------

    private fun auth(endpoint: Endpoint, path: String): Request.Builder =
        Request.Builder()
            .url(endpoint.baseUrl + path)
            .header("X-Auth-Token", endpoint.token)

    private suspend fun exec(req: Request): String = withContext(Dispatchers.IO) {
        client.newCall(req).execute().use { resp ->
            val body = resp.body?.string().orEmpty()
            if (!resp.isSuccessful) {
                throw ApiException(resp.code, body.ifBlank { resp.message })
            }
            body
        }
    }
}

/** Single shared client: one connection pool, one thread pool. */
val Api = ApiClient()

/** POST /media/sync body: offset clamped to -10000..10000, bpm 0 or 40..240. */
fun mediaSyncBody(offsetMs: Int?, bpm: Double?, phaseMs: Long?): String {
    val m = LinkedHashMap<String, Any>()
    offsetMs?.let { m["offset_ms"] = it.coerceIn(-10_000, 10_000) }
    bpm?.let { m["bpm"] = if (it < 40.0 || it > 240.0) 0 else Math.round(it * 10) / 10.0 }
    phaseMs?.let { m["phase_ms"] = it }
    return configPatchBody(m)
}

/** JSON body for a partial /config: strings, numbers, booleans, lists and
 *  maps (nested) become their JSON form. */
fun configPatchBody(fields: Map<String, Any>): String =
    kotlinx.serialization.json.JsonObject(fields.mapValues { (_, v) -> toJson(v) }).toString()

private fun toJson(v: Any?): kotlinx.serialization.json.JsonElement = when (v) {
    null -> kotlinx.serialization.json.JsonNull
    is kotlinx.serialization.json.JsonElement -> v
    is String -> kotlinx.serialization.json.JsonPrimitive(v)
    is Boolean -> kotlinx.serialization.json.JsonPrimitive(v)
    is Number -> kotlinx.serialization.json.JsonPrimitive(v)
    is Map<*, *> -> kotlinx.serialization.json.JsonObject(v.entries.associate { (k, x) -> k.toString() to toJson(x) })
    is Iterable<*> -> kotlinx.serialization.json.JsonArray(v.map { toJson(it) })
    is Array<*> -> kotlinx.serialization.json.JsonArray(v.map { toJson(it) })
    else -> kotlinx.serialization.json.JsonPrimitive(v.toString())
}
