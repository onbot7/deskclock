package dev.onbot.deskclock.net

import dev.onbot.deskclock.data.Endpoint
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody
import okhttp3.RequestBody.Companion.toRequestBody
import okio.BufferedSink
import java.util.concurrent.TimeUnit

/**
 * Firmware updates from the phone, the same steps as tools/ota.sh:
 * ask the clock to restart into its updater, wait for the updater, upload
 * the new firmware (the clock shows a progress bar too), then wait for the
 * clock to come back on the new version. If anything fails the updater goes
 * back to the old firmware by itself.
 */
object FirmwareUpdate {
    /** GitHub repository whose releases carry deskclock-ota.bin. */
    const val REPO = "onbot7/deskclock"
    const val ASSET = "deskclock-ota.bin"

    data class Release(val version: String, val url: String, val notes: String, val size: Long)

    /** A clock image checked before upload: ESP32 app, project "deskclock". */
    data class Image(val bytes: ByteArray, val version: String)

    sealed interface Step {
        data object Restarting : Step
        data class Uploading(val sent: Long, val total: Long) : Step
        data object Installing : Step
        data class Done(val version: String) : Step
    }

    private val http = OkHttpClient.Builder()
        .connectTimeout(5, TimeUnit.SECONDS)
        .readTimeout(20, TimeUnit.SECONDS)
        .build()

    // the upload: the updater writes flash as it receives, so allow time
    private val upload = http.newBuilder()
        .writeTimeout(300, TimeUnit.SECONDS)
        .readTimeout(120, TimeUnit.SECONDS)
        .retryOnConnectionFailure(false)
        .build()

    private val json = Json { ignoreUnknownKeys = true }

    /** Latest published release, or null when there is none with the asset. */
    suspend fun latest(): Release? = withContext(Dispatchers.IO) {
        val req = Request.Builder().url("https://api.github.com/repos/$REPO/releases/latest")
            .header("Accept", "application/vnd.github+json").build()
        http.newCall(req).execute().use { r ->
            if (!r.isSuccessful) return@withContext null
            val o = json.parseToJsonElement(r.body?.string().orEmpty()).jsonObject
            val tag = o["tag_name"]?.jsonPrimitive?.content ?: return@withContext null
            val asset = o["assets"]?.jsonArray?.map { it.jsonObject }
                ?.firstOrNull { it["name"]?.jsonPrimitive?.content == ASSET } ?: return@withContext null
            Release(
                version = tag.removePrefix("v"),
                url = asset["browser_download_url"]!!.jsonPrimitive.content,
                notes = o["body"]?.jsonPrimitive?.content.orEmpty(),
                size = asset["size"]?.jsonPrimitive?.content?.toLongOrNull() ?: 0L,
            )
        }
    }

    suspend fun download(rel: Release): Image = withContext(Dispatchers.IO) {
        val req = Request.Builder().url(rel.url).build()
        val bytes = upload.newCall(req).execute().use { r ->
            if (!r.isSuccessful) throw UpdateError("Download failed (HTTP ${r.code}).")
            r.body!!.bytes()
        }
        check(bytes)
    }

    /** Validates a firmware file: ESP image magic, app description, project. */
    fun check(bytes: ByteArray): Image {
        fun u32(o: Int) = (bytes[o].toLong() and 0xff) or ((bytes[o + 1].toLong() and 0xff) shl 8) or
            ((bytes[o + 2].toLong() and 0xff) shl 16) or ((bytes[o + 3].toLong() and 0xff) shl 24)
        fun cstr(o: Int, n: Int): String {
            val end = (o until o + n).firstOrNull { bytes[it] == 0.toByte() } ?: (o + n)
            return String(bytes, o, end - o, Charsets.US_ASCII)
        }
        require(bytes.size in 64 * 1024..0x190000) { "That file is not clock firmware (wrong size)." }
        require(bytes[0] == 0xE9.toByte()) { "That file is not ESP32 firmware." }
        // esp_app_desc_t follows the 24-byte image header and the 8-byte segment header
        require(u32(0x20) == 0xABCD5432L) { "That file has no app description." }
        val project = cstr(0x20 + 48, 32)
        require(project == "deskclock") {
            if (project == "updater") "That's the updater, not the clock firmware."
            else "That firmware is for \"$project\", not the desk clock."
        }
        return Image(bytes, cstr(0x20 + 16, 32))
    }

    /** 2.10.0 > 2.9.1; "2.1.0-3-gabc" counts as 2.1.0. */
    fun newer(a: String, b: String): Boolean {
        fun parts(v: String) = v.removePrefix("v").substringBefore('-').split('.').map { it.toIntOrNull() ?: 0 }
        val x = parts(a)
        val y = parts(b)
        for (i in 0 until maxOf(x.size, y.size)) {
            val d = x.getOrElse(i) { 0 } - y.getOrElse(i) { 0 }
            if (d != 0) return d > 0
        }
        return false
    }

    private suspend fun health(ep: Endpoint): String? = withContext(Dispatchers.IO) {
        runCatching {
            http.newBuilder().readTimeout(3, TimeUnit.SECONDS).connectTimeout(3, TimeUnit.SECONDS).build()
                .newCall(Request.Builder().url(ep.baseUrl + "/health").build()).execute()
                .use { if (it.isSuccessful) it.body?.string() else null }
        }.getOrNull()
    }

    private suspend fun waitFor(timeoutMs: Long, what: suspend () -> Boolean): Boolean {
        val end = System.currentTimeMillis() + timeoutMs
        while (System.currentTimeMillis() < end) {
            if (what()) return true
            delay(2000)
        }
        return false
    }

    /** Runs the whole update, reporting each step. Throws with a plain message on failure. */
    suspend fun install(ep: Endpoint, img: Image, onStep: (Step) -> Unit) {
        onStep(Step.Restarting)
        if (health(ep)?.contains("\"updater\":true") != true) {
            runCatching {
                withContext(Dispatchers.IO) {
                    http.newCall(
                        Request.Builder().url(ep.baseUrl + "/cmd").header("X-Auth-Token", ep.token)
                            .post("{\"update\":true}".toRequestBody(JSON)).build(),
                    ).execute().use { r ->
                        if (r.code == 401) throw UpdateError("The clock didn't accept this phone's token.")
                        if (r.code == 500) throw UpdateError("This clock has no updater installed. Update it over USB once.")
                    }
                }
            }.onFailure { if (it is UpdateError) throw it }   // a dropped reply is normal: it's restarting
            if (!waitFor(90_000) { health(ep)?.contains("\"updater\":true") == true }) {
                throw UpdateError("The updater didn't come up. The clock goes back to normal by itself.")
            }
        }

        val total = img.bytes.size.toLong()
        val body = object : RequestBody() {
            override fun contentType() = "application/octet-stream".toMediaType()
            override fun contentLength() = total
            override fun writeTo(sink: BufferedSink) {
                var sent = 0
                while (sent < img.bytes.size) {
                    val n = minOf(4096, img.bytes.size - sent)
                    sink.write(img.bytes, sent, n)
                    sent += n
                    if (sent % 32768 < 4096 || sent == img.bytes.size) onStep(Step.Uploading(sent.toLong(), total))
                }
            }
        }
        withContext(Dispatchers.IO) {
            upload.newCall(
                Request.Builder().url(ep.baseUrl + "/ota").header("X-Auth-Token", ep.token).post(body).build(),
            ).execute().use { r ->
                if (!r.isSuccessful) {
                    val msg = r.body?.string().orEmpty().take(200)
                    throw UpdateError("The clock refused the firmware: ${msg.ifBlank { r.message }}")
                }
            }
        }

        onStep(Step.Installing)
        var running = ""
        val back = waitFor(120_000) {
            runCatching { Api.status(ep) }.getOrNull()?.fw?.also { running = it }?.isNotEmpty() == true
        }
        if (!back) throw UpdateError("The clock didn't come back within 2 minutes. Check its screen.")
        if (running != img.version) {
            throw UpdateError("The clock is running $running, not ${img.version}: it went back to the old firmware.")
        }
        onStep(Step.Done(running))
    }

    private val JSON = "application/json".toMediaType()
}

/** A failed update step, with a message meant for the user. */
class UpdateError(message: String) : Exception(message)
