package dev.onbot.deskclock.service

import kotlinx.coroutines.flow.first
import okhttp3.HttpUrl.Companion.toHttpUrlOrNull
import android.content.ComponentName
import android.content.Context
import android.graphics.Bitmap
import android.media.MediaMetadata
import android.media.session.MediaController
import android.media.session.MediaSessionManager
import android.media.session.PlaybackState
import android.os.Handler
import android.os.Looper
import dev.onbot.deskclock.data.MediaUpdate
import dev.onbot.deskclock.data.SettingsStore
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.util.TextSanitizer
import dev.onbot.deskclock.util.sha256Short
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.distinctUntilChangedBy
import kotlinx.coroutines.flow.filterNotNull
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext

/**
 * Mirrors the phone's active media session to the device.
 *
 * Media sessions are only readable once notification access is granted. Users
 * almost always pair first and grant the permission afterwards, so registration
 * is retried on every heartbeat — a one-shot attempt silently never recovers.
 */
class MediaWatcher(
    context: Context,
    private val settings: SettingsStore,
    private val scope: CoroutineScope,
) {
    private val appContext = context.applicationContext
    private val manager: MediaSessionManager? =
        appContext.getSystemService(MediaSessionManager::class.java)

    private val listenerComponent = ComponentName(appContext, NotifyListener::class.java)

    private var controller: MediaController? = null
    private val text by lazy { dev.onbot.deskclock.util.MusicText(appContext) }
    private var pushCount = 0
    // synced lyrics for the current track (LRCLIB), sent line by line while
    // the clock shows its lyrics view
    @Volatile private var lyrics: List<dev.onbot.deskclock.util.Lrc.Line> = emptyList()
    private var lyricsKey: String? = null
    private var tempoKey: String? = null
    private var tempoBpm = 0.0
    private var lyricsJob: Job? = null
    private var lastKey: String? = null
    private var lastArtId: String? = null
    private var heartbeat: Job? = null
    private val workers = mutableListOf<Job>()
    private var registered = false

    // force = false is deliberate. Some players fire onPlaybackStateChanged on
    // every position tick; forcing would mean an HTTP POST per tick. The dedupe
    // key covers track, playing state and rate; the heartbeat carries position.
    private val callback = object : MediaController.Callback() {
        override fun onMetadataChanged(metadata: MediaMetadata?) = push(force = false)
        override fun onPlaybackStateChanged(state: PlaybackState?) = push(force = false)
    }

    private val sessionsChanged = MediaSessionManager.OnActiveSessionsChangedListener { list ->
        attach(list)
        push(force = false)
    }

    fun start() {
        startLyricsLoop()
        startWorkers()
        tryAttach()
        heartbeat = scope.launch {
            while (isActive) {
                delay(HEARTBEAT_MS)
                if (!registered || !BridgeState.mediaAccess.value || controller == null) {
                    tryAttach()
                }
                push(force = false, heartbeat = true)
            }
        }
    }

    /** The clock restarted (its uptime went down): it lost the track, cover,
     *  title images and song map, so send them all again now. */
    fun clockRebooted() {
        val s = snapNow() ?: snaps.value ?: return
        lastKey = null
        scope.launch {
            runCatching { sendMedia(s, fromResend = true) }
            runCatching { sendTrack(s, refresh = true) }
        }
    }

    fun stop() {
        lyricsJob?.cancel()
        workers.forEach { it.cancel() }
        workers.clear()
        heartbeat?.cancel()
        heartbeat = null
        runCatching { controller?.unregisterCallback(callback) }
        runCatching {
            if (registered) manager?.removeOnActiveSessionsChangedListener(sessionsChanged)
        }
        registered = false
        controller = null
        BridgeState.mediaAccess.value = false
    }

    /** Safe to call repeatedly — it is idempotent while access is unavailable. */
    private fun tryAttach() {
        val mgr = manager ?: return
        try {
            if (!registered) {
                mgr.addOnActiveSessionsChangedListener(sessionsChanged, listenerComponent)
                registered = true
            }
            attach(mgr.getActiveSessions(listenerComponent))
            BridgeState.mediaAccess.value = true
        } catch (_: SecurityException) {
            BridgeState.mediaAccess.value = false
        } catch (_: Exception) {
            BridgeState.mediaAccess.value = false
        }
    }

    private fun attach(sessions: List<MediaController>?) {
        val chosen = sessions?.firstOrNull {
            it.playbackState?.state == PlaybackState.STATE_PLAYING
        } ?: sessions?.firstOrNull()

        if (chosen?.sessionToken == controller?.sessionToken) return

        runCatching { controller?.unregisterCallback(callback) }
        controller = chosen
        chosen?.registerCallback(callback, Handler(Looper.getMainLooper()))
        push(force = true)
    }

    /** What the player reports right now, raw: the phone draws title/artist
     *  images and looks up lyrics from these (any script); /media gets the
     *  cleaned text the clock's own fonts can show. */
    private data class Snap(
        val title: String, val artist: String, val album: String,
        val duration: Long, val playing: Boolean, val position: Long,
        val rate: Float, val metadata: MediaMetadata,
    ) {
        val track get() = "$title|$artist|$album"
    }

    /* Latest snapshot. Two workers read it (started in start()):
     *  - media: posts /media in order, one at a time (no overlapping posts);
     *  - track: per track, after a 400 ms settle, sends the cover and the
     *    title/artist images. A newer track cancels it (collectLatest), so
     *    skipping through ten songs uploads one cover, not ten at once. */
    private val snaps = MutableStateFlow<Snap?>(null)
    private val trackLock = Mutex()
    @Volatile private var lyricsView = false
    @Volatile private var curArt: ByteArray? = null
    @Volatile private var curArtId = ""
    @Volatile private var curTrack = ""

    /** The player's state right now, position extrapolated to this moment. */
    private fun snapNow(): Snap? {
        val c = controller ?: return null
        val metadata = c.metadata ?: return null
        val state = c.playbackState

        val title = metadata.getString(MediaMetadata.METADATA_KEY_TITLE)?.takeIf { it.isNotBlank() }
            ?: return null
        val artist = metadata.getString(MediaMetadata.METADATA_KEY_ARTIST)
            ?: metadata.getString(MediaMetadata.METADATA_KEY_ALBUM_ARTIST)
            ?: ""
        val album = metadata.getString(MediaMetadata.METADATA_KEY_ALBUM) ?: ""
        val duration = metadata.getLong(MediaMetadata.METADATA_KEY_DURATION)
        val playing = state?.state == PlaybackState.STATE_PLAYING
        // the session's position is only as fresh as the player's last report
        // (often minutes old): extrapolate it to now
        val position = state?.let { positionNow(it) }?.coerceAtLeast(0L) ?: 0L
        val rate = state?.playbackSpeed?.takeIf { playing && it > 0f && !it.isNaN() } ?: 1f
        return Snap(title, artist, album, duration, playing, position, rate, metadata)
    }

    /** [heartbeat]: the periodic send that carries the position; it goes out
     *  every [HEARTBEAT_MS] while playing, whatever the dedupe key says. */
    private fun push(force: Boolean, heartbeat: Boolean = false) {
        val s = snapNow() ?: return
        BridgeState.playhead.value = dev.onbot.deskclock.util.Playhead(
            dev.onbot.deskclock.util.SongSync.trackKey(s.artist, s.title), s.position,
            android.os.SystemClock.elapsedRealtime(), s.rate, s.playing,
        )
        val key = mediaKey(s.track, s.duration, s.playing, s.rate)
        if (!shouldSendMedia(force, heartbeat, s.playing, key, lastKey)) return
        lastKey = key
        snaps.value = s
    }

    private fun startWorkers() {
        workers += scope.launch {
            snaps.filterNotNull().collect { s -> runCatching { sendMedia(s, fromResend = false) } }
        }
        workers += scope.launch {
            snaps.filterNotNull().distinctUntilChangedBy { it.track }.collectLatest { s ->
                delay(400)                       // let fast skipping settle
                runCatching { sendTrack(s, refresh = false) }
            }
        }
    }

    private suspend fun sendMedia(s: Snap, fromResend: Boolean) {
        val endpoint = settings.endpoint() ?: return
        val reply = Api.retryBusy {
            Api.postMedia(endpoint, MediaUpdate(
                source = "APP", playing = s.playing, title = TextSanitizer.clean(s.title),
                artist = TextSanitizer.clean(s.artist), album = TextSanitizer.clean(s.album), durationMs = s.duration, positionMs = s.position, rate = s.rate,
                artId = if (s.track == curTrack) curArtId else "",
            ))
        }
        BridgeState.lastMediaAt.value = System.currentTimeMillis()
        lyricsView = reply.lyricsView
        // the clock rebooted or lost the cover: resend this track's cover and text
        if (reply.needArt && !fromResend && s.track == curTrack) scope.launch { runCatching { sendTrack(s, refresh = true) } }
        else if (++pushCount % 8 == 0 && s.track == curTrack) scope.launch { runCatching { sendText(s) } }
    }

    /** Song map, cover, then title/artist for one track. Each step runs on
     *  its own, so a cover upload the clock refuses can't cost the ring its
     *  song map. The clock clears the text images itself when /media reports
     *  a new title. */
    private suspend fun sendTrack(s: Snap, refresh: Boolean) = trackLock.withLock {
        val endpoint = settings.endpoint() ?: return@withLock
        if (!refresh || curArt == null || s.track != curTrack) {
            curTrack = s.track
            curArt = withContext(Dispatchers.Default) { runCatching { extractArt(s.metadata) }.getOrNull() }
            curArtId = curArt?.let { sha256Short(it) } ?: ""
        }
        // the song's shape for the ring's "song" effect (the clock drops it on
        // a track change, so it goes with every track send). Lyrics first: the
        // map is built from them.
        runCatching { sendSongMap(endpoint, s) }
        val art = curArt
        if (art != null && (refresh || curArtId != lastArtId)) {
            runCatching {
                Api.retryBusy { Api.postArt(endpoint, curArtId, art) }
                lastArtId = curArtId
                BridgeState.lastArtAt.value = System.currentTimeMillis()
            }
        }
        runCatching { sendText(s) }
    }

    private suspend fun sendSongMap(endpoint: dev.onbot.deskclock.data.Endpoint, s: Snap) {
        // this track's saved live sync: the lyric lines follow its offset now,
        // the clock gets it after the map (it clears sync on a track change)
        val syncKey = dev.onbot.deskclock.util.SongSync.trackKey(s.artist, s.title)
        if (syncKey != BridgeState.trackSyncKey.value) {
            BridgeState.trackSync.value = syncKey?.let { settings.trackSync(it) } ?: dev.onbot.deskclock.util.TrackSync()
            BridgeState.trackSyncKey.value = syncKey
        }
        // cached per track; the key is set only once a lookup finished, so a
        // lookup cut short by a skip is redone next time
        if (s.track != lyricsKey) {
            lyrics = emptyList()
            lyrics = Lyrics.fetch(s.title, s.artist, s.album, s.duration)
            lyricsKey = s.track
        }
        // tempo: looked up once per track; only firmware 2.1.0+ takes it, and
        // only 30..260 BPM (anything else would get the whole map rejected)
        if (s.track != tempoKey) {
            tempoBpm = 0.0
            tempoBpm = withContext(Dispatchers.IO) { tempo(s.artist, s.title) }
            tempoKey = s.track
        }
        val fw = BridgeState.status.value?.fw.orEmpty()
        val takesTempo = dev.onbot.deskclock.net.FirmwareUpdate.newer(fw, "2.0.99")
        val bpm = if (takesTempo && tempoBpm in 30.0..260.0) tempoBpm else 0.0
        val base = dev.onbot.deskclock.util.SongMap.build(lyrics)
        val map = when {
            base != null && bpm > 0 -> base.withTempo(bpm)
            base != null -> base
            bpm > 0 -> dev.onbot.deskclock.util.SongMap.tempoOnly(bpm)
            else -> null
        }
        BridgeState.songSource.value = when {
            base != null -> "lyrics"
            bpm > 0 -> "beat"
            else -> "none"
        }
        if (map != null) Api.retryBusy { Api.postSongMap(endpoint, map.body()) }
        val sync = BridgeState.trackSync.value
        if (!sync.isDefault) runCatching {
            Api.mediaSync(endpoint, sync.offsetMs, sync.bpm.takeIf { it > 0 },
                sync.phaseMs.takeIf { sync.bpm > 0 })
        }
    }

    private suspend fun sendText(s: Snap) {
        val endpoint = settings.endpoint() ?: return
        val t = withContext(Dispatchers.Default) {
            dev.onbot.deskclock.util.MusicText.title(text, s.title) to
                dev.onbot.deskclock.util.MusicText.artist(text, s.artist)
        }
        Api.retryBusy { Api.postText(endpoint, "title", t.first) }
        Api.retryBusy { Api.postText(endpoint, "artist", t.second) }
    }

    /** Position now, from the session's last report (players report rarely). */
    private fun positionNow(state: PlaybackState): Long {
        if (state.state != PlaybackState.STATE_PLAYING) return state.position
        val dt = android.os.SystemClock.elapsedRealtime() - state.lastPositionUpdateTime
        return state.position + (dt * state.playbackSpeed).toLong()
    }

    /** While a track with synced lyrics plays and the clock shows its lyrics
     *  view, send the current and next line each time the line changes. The
     *  view flag comes from /media and /media/text replies, and from the tiny
     *  /health every 3 s while lyrics exist but the view is off. */
    private fun startLyricsLoop() {
        lyricsJob = scope.launch {
            var lastIdx = Int.MIN_VALUE
            var lastCheck = 0L
            var shiftedFrom: List<dev.onbot.deskclock.util.Lrc.Line>? = null
            var shiftedBy = 0
            var shifted: List<dev.onbot.deskclock.util.Lrc.Line> = emptyList()
            while (isActive) {
                delay(300)
                val lines = lyrics
                val state = controller?.playbackState
                if (lines.isEmpty() || state?.state != PlaybackState.STATE_PLAYING) {
                    lastIdx = Int.MIN_VALUE
                    continue
                }
                val endpoint = settings.endpoint() ?: continue
                val now = android.os.SystemClock.elapsedRealtime()
                if (!lyricsView && now - lastCheck > 3000) {
                    lastCheck = now
                    lyricsView = runCatching { Api.lyricsView(endpoint) }.getOrDefault(false)
                }
                if (!lyricsView) {
                    lastIdx = Int.MIN_VALUE
                    continue
                }
                // the track's live sync offset moves every line (song time = position + offset)
                val offset = BridgeState.trackSync.value.offsetMs
                if (lines !== shiftedFrom || offset != shiftedBy) {
                    shifted = dev.onbot.deskclock.util.Lrc.shifted(lines, offset)
                    shiftedFrom = lines; shiftedBy = offset
                }
                val idx = dev.onbot.deskclock.util.Lrc.indexAt(shifted, positionNow(state))
                if (idx == lastIdx) continue
                val cur = if (idx >= 0) lines[idx].text else "\u266A"
                val nxt = lines.getOrNull(idx + 1)?.text ?: ""
                // the clock answers 503 when its RAM is busy: keep the line and retry
                val sent = runCatching {
                    val imgs = withContext(Dispatchers.Default) {
                        dev.onbot.deskclock.util.MusicText.lyric(text, cur) to
                            (if (nxt.isNotEmpty()) dev.onbot.deskclock.util.MusicText.next(text, nxt) else ByteArray(0))
                    }
                    lyricsView = Api.postText(endpoint, "lyric", imgs.first)
                    if (lyricsView) lyricsView = Api.postText(endpoint, "next", imgs.second)
                }.isSuccess
                if (sent) lastIdx = idx else delay(1000)
            }
        }
    }

    /**
     * Best cover for a sharp 192 px tile. Players often hand the session only
     * a small thumbnail (100-150 px), which looked blurry blown up. In order:
     * the full-size image behind the art URI, the session bitmap, and if the
     * best is still under 192 px, a 600 px cover from iTunes search.
     */
    private fun extractArt(metadata: MediaMetadata): ByteArray? {
        val side = dev.onbot.deskclock.util.ART_RAW_SIDE
        val candidates = sequence {
            for (k in listOf(MediaMetadata.METADATA_KEY_ALBUM_ART_URI, MediaMetadata.METADATA_KEY_ART_URI,
                             MediaMetadata.METADATA_KEY_DISPLAY_ICON_URI)) {
                metadata.getString(k)?.takeIf { it.isNotBlank() }?.let { uri -> loadUri(uri)?.let { yield(it) } }
            }
            for (k in listOf(MediaMetadata.METADATA_KEY_ALBUM_ART, MediaMetadata.METADATA_KEY_ART,
                             MediaMetadata.METADATA_KEY_DISPLAY_ICON)) {
                metadata.getBitmap(k)?.let { yield(it) }
            }
        }
        var best: Bitmap? = null
        for (b in candidates) {
            if (best == null || minOf(b.width, b.height) > minOf(best.width, best.height)) best = b
            if (minOf(b.width, b.height) >= side) break
        }
        if (best == null || minOf(best.width, best.height) < side) {
            val title = metadata.getString(MediaMetadata.METADATA_KEY_TITLE) ?: ""
            val artist = metadata.getString(MediaMetadata.METADATA_KEY_ARTIST) ?: ""
            itunesCover(artist, title)?.let { val b = best; if (b == null || it.width > b.width) best = it }
        }
        val b = best ?: return null
        return runCatching { dev.onbot.deskclock.util.encodeArtRaw(b) }.getOrNull()
    }

    private fun loadUri(uri: String): Bitmap? = runCatching {
        if (uri.startsWith("http")) httpBitmap(uri)
        else appContext.contentResolver.openInputStream(android.net.Uri.parse(uri))?.use {
            android.graphics.BitmapFactory.decodeStream(it)
        }
    }.getOrNull()

    private val http by lazy {
        okhttp3.OkHttpClient.Builder().connectTimeout(6, java.util.concurrent.TimeUnit.SECONDS)
            .readTimeout(10, java.util.concurrent.TimeUnit.SECONDS).build()
    }

    private fun httpBitmap(url: String): Bitmap? =
        http.newCall(okhttp3.Request.Builder().url(url).header("User-Agent", "DeskClock/2.0").build()).execute().use { r ->
            if (!r.isSuccessful) null else r.body?.bytes()?.let { android.graphics.BitmapFactory.decodeByteArray(it, 0, it.size) }
        }

    /** The track's tempo from the user's own server (cloud/tempo, Settings →
     *  Music → Tempo server); 0 when not set or unknown. */
    private suspend fun tempo(artist: String, title: String): Double = runCatching {
        val base = settings.tempoServerFlow.first()
        if (!base.startsWith("https://") || title.isBlank()) return 0.0
        val url = (base + "/api/bpm").toHttpUrlOrNull()?.newBuilder()
            ?.addQueryParameter("a", artist)?.addQueryParameter("t", title)?.build() ?: return 0.0
        val body = http.newCall(okhttp3.Request.Builder().url(url).build()).execute().use { it.body?.string() } ?: return 0.0
        Regex("\"bpm\"\\s*:\\s*([0-9.]+)").find(body)?.groupValues?.get(1)?.toDoubleOrNull() ?: 0.0
    }.getOrDefault(0.0)

    /** iTunes Search (free, keyless): artwork at 600x600 for "artist title". */
    private fun itunesCover(artist: String, title: String): Bitmap? = runCatching {
        if (title.isBlank()) return null
        val url = okhttp3.HttpUrl.Builder().scheme("https").host("itunes.apple.com").addPathSegment("search")
            .addQueryParameter("term", "$artist $title".trim()).addQueryParameter("entity", "song")
            .addQueryParameter("limit", "1").build()
        val body = http.newCall(okhttp3.Request.Builder().url(url).build()).execute().use { it.body?.string() } ?: return null
        val art = Regex("\"artworkUrl100\"\\s*:\\s*\"([^\"]+)\"").find(body)?.groupValues?.get(1) ?: return null
        httpBitmap(art.replace("100x100bb", "600x600bb"))
    }.getOrNull()

    companion object {
        // Position is interpolated on the device from (position, rate, timestamp),
        // so a 15 s heartbeat is visually identical to a 5 s one — and two thirds
        // fewer radio wakeups while music is playing.
        private const val HEARTBEAT_MS = 15_000L
    }
}

/** Dedupe key for /media: what the clock can't work out by itself. Position
 *  is left out on purpose (it moves every tick); the heartbeat carries it. */
internal fun mediaKey(track: String, duration: Long, playing: Boolean, rate: Float): String =
    "$track|$duration|$playing|$rate"

/** Whether a /media push goes out: forced pushes always, heartbeats while
 *  playing, player callbacks only when the key changed (play, pause, skip). */
internal fun shouldSendMedia(
    force: Boolean, heartbeat: Boolean, playing: Boolean, key: String, lastKey: String?,
): Boolean = when {
    force -> true
    heartbeat -> playing
    else -> key != lastKey
}
