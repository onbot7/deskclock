package dev.onbot.deskclock.service

import dev.onbot.deskclock.util.Lrc
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import okhttp3.HttpUrl.Companion.toHttpUrl
import okhttp3.OkHttpClient
import okhttp3.Request
import java.util.concurrent.TimeUnit

/**
 * Synced lyrics from LRCLIB (lrclib.net): free, no key, community lyrics in
 * every language. Exact match first (title + artist + duration), then a
 * search. Empty list when nothing synced is found.
 */
object Lyrics {
    private val http = OkHttpClient.Builder()
        .connectTimeout(8, TimeUnit.SECONDS).readTimeout(10, TimeUnit.SECONDS).build()
    private val json = Json { ignoreUnknownKeys = true }

    suspend fun fetch(title: String, artist: String, album: String, durationMs: Long): List<Lrc.Line> =
        withContext(Dispatchers.IO) {
            runCatching {
                val get = "https://lrclib.net/api/get".toHttpUrl().newBuilder()
                    .addQueryParameter("track_name", title)
                    .addQueryParameter("artist_name", artist)
                    .apply { if (album.isNotBlank()) addQueryParameter("album_name", album) }
                    .apply { if (durationMs > 0) addQueryParameter("duration", (durationMs / 1000).toString()) }
                    .build()
                synced(call(get.toString()))?.let { return@runCatching Lrc.parse(it) }
                val search = "https://lrclib.net/api/search".toHttpUrl().newBuilder()
                    .addQueryParameter("track_name", title)
                    .addQueryParameter("artist_name", artist).build()
                val body = call(search.toString()) ?: return@runCatching emptyList()
                json.parseToJsonElement(body).jsonArray.firstNotNullOfOrNull {
                    it.jsonObject["syncedLyrics"]?.jsonPrimitive?.contentOrNull?.takeIf { s -> s.isNotBlank() }
                }?.let { Lrc.parse(it) } ?: emptyList()
            }.getOrDefault(emptyList())
        }

    private fun call(url: String): String? =
        http.newCall(Request.Builder().url(url).header("User-Agent", "DeskClock/2.0 (desk clock companion)").build())
            .execute().use { r -> if (r.isSuccessful) r.body?.string() else null }

    private fun synced(body: String?): String? = body?.let {
        json.parseToJsonElement(it).jsonObject["syncedLyrics"]?.jsonPrimitive?.contentOrNull?.takeIf { s -> s.isNotBlank() }
    }
}
