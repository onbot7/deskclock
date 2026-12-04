package dev.onbot.deskclock.data

import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable

/**
 * Where the device lives. Port defaults to 8266 because the ESP32 firmware
 * serves the API there; 80 is possible but needs a root-ish config.
 */
@Serializable
data class Endpoint(
    val host: String,
    val port: Int = 8266,
    val token: String,
) {
    val baseUrl: String get() = "http://$host:$port"
    val display: String get() = if (port == 80) host else "$host:$port"
}

// ---------------------------------------------------------------------------
// Device -> app payloads. Every field has a default so a firmware that grows a
// field (or a mock that lacks one) still deserialises.
// ---------------------------------------------------------------------------

@Serializable
data class Status(
    val fw: String = "",
    @SerialName("uptime_s") val uptimeS: Long = 0,
    val reset: ResetInfo? = null,
    @SerialName("heap_free") val heapFree: Long = 0,
    @SerialName("heap_largest") val heapLargest: Long = 0,
    val rssi: Int = 0,
    val ip: String = "",
    val ssid: String = "",
    val state: String = "UNKNOWN",
    val slide: Int = 0,
    @SerialName("slide_name") val slideName: String = "",
    @SerialName("last_notify_ts") val lastNotifyTs: Long? = null,
    @SerialName("last_art_ts") val lastArtTs: Long? = null,
    val media: MediaInfo? = null,
    val weather: WeatherInfo? = null,
    val quake: QuakeInfo? = null,
    val ota: OtaInfo = OtaInfo(),
    /** Live accent: manual pick, or extracted from the wallpaper when auto. */
    val accent: String? = null,
    @SerialName("accent_auto") val accentAuto: Boolean = true,
    val recovery: Boolean = false,
    /** Music slide held on the clock: send synced lyric lines. */
    @SerialName("lyrics_view") val lyricsView: Boolean = false,
    /** Quiet hours are active right now (ring dimmed to a warm colour). */
    val quiet: Boolean = false,
    /** The song map the clock holds for the "song" LED effect. */
    val song: SongStatus? = null,
)

@Serializable
data class SongStatus(
    val map: Boolean = false,
    val sections: Int = 0,
    val lines: Int = 0,
    val bpm: Double = 0.0,
    /** Live sync the app set for this track (POST /media/sync). */
    @SerialName("offset_ms") val offsetMs: Int = 0,
)

@Serializable
data class MediaInfo(
    val source: String = "",
    val playing: Boolean = false,
    val title: String = "",
    val artist: String = "",
    val album: String = "",
    @SerialName("duration_ms") val durationMs: Long = 0,
    @SerialName("position_ms") val positionMs: Long = 0,
    val rate: Float = 1f,
    val loved: Boolean = false,
    val plays: Int? = null,
    @SerialName("art_id") val artId: String = "",
)

@Serializable
data class WeatherInfo(
    @SerialName("temp_c") val tempC: Float = 0f,
    @SerialName("feels_c") val feelsC: Float = 0f,
    val humidity: Int = 0,
    @SerialName("wind_kmh") val windKmh: Float = 0f,
    @SerialName("pressure_hpa") val pressureHpa: Float = 0f,
    val code: Int = 0,
    @SerialName("is_day") val isDay: Int = 1,
    val uv: Float = 0f,
    val aqi: Int? = null,
    @SerialName("aqi_band") val aqiBand: String = "",
    val condition: String = "",
    @SerialName("tmax_c") val tmaxC: Float = 0f,
    @SerialName("tmin_c") val tminC: Float = 0f,
    val hourly: List<HourInfo> = emptyList(),
    val sunrise: String = "",
    val sunset: String = "",
)

@Serializable
data class QuakeInfo(
    val id: String = "",
    val mag: Float = 0f,
    val place: String = "",
    @SerialName("distance_km") val distanceKm: Int = 0,
    @SerialName("depth_km") val depthKm: Float = 0f,
    @SerialName("est_mmi") val estMmi: Int = 0,
    val mmi: Int? = null,
    @SerialName("age_s") val ageS: Long = 0,
) {
    /** Tile text. Privacy: the distance shows only for quakes within
     *  [SHOW_DISTANCE_MAX_KM]; a far distance plus a named epicentre would
     *  let anyone work out where the clock lives. */
    fun label(): String = quakeLabel(distanceKm, place)
}

const val SHOW_DISTANCE_MAX_KM = 500

fun quakeLabel(distanceKm: Int, place: String): String =
    if (distanceKm in 0..SHOW_DISTANCE_MAX_KM) "$distanceKm km\n$place" else place

@Serializable
data class OtaInfo(
    val state: String = "IDLE",
    val progress: Int = 0,
    val error: String? = null,
)

// ---------------------------------------------------------------------------
// Device configuration (GET/POST /config)
// ---------------------------------------------------------------------------

@Serializable
data class DeviceConfig(
    /** Keep the music slide up while something plays (shows lyrics). */
    @SerialName("music_hold") val musicHold: Boolean = false,
    @SerialName("wall_rotate_min") val wallRotateMin: Int = 0,
    @SerialName("slide_order") val slideOrder: List<Int> = listOf(1, 2, 3, 4),
    @SerialName("slide_enabled") val slideEnabled: List<Int> = listOf(1, 2, 3, 4),
    @SerialName("slide_dwell_s") val slideDwellS: Map<String, Int> =
        mapOf("1" to 15, "2" to 6, "3" to 5, "4" to 5),
    @SerialName("led_mode") val ledMode: String = "rainbow",
    @SerialName("led_color") val ledColor: String = "#1BA1E2",
    @SerialName("led_palette") val ledPalette: String = "default",
    @SerialName("led_speed") val ledSpeed: Int = 128,
    @SerialName("led_intensity") val ledIntensity: Int = 128,
    @SerialName("quiet_start") val quietStart: String = "23:00",
    @SerialName("quiet_end") val quietEnd: String = "07:00",
    @SerialName("quiet_enabled") val quietEnabled: Boolean = true,
    /** LED ring current cap in mA (app offers 20..420). */
    @SerialName("led_max_ma") val ledMaxMa: Int = 250,
    @SerialName("near_radius_km") val nearRadiusKm: Int = 300,
    @SerialName("near_min_mag") val nearMinMag: Float = 3.5f,
    @SerialName("global_min_mag") val globalMinMag: Float = 6.0f,
    @SerialName("wallpaper_index") val wallpaperIndex: Int = 0,
    @SerialName("wallpaper_names") val wallpaperNames: List<String> = emptyList(),
    val accent: String = "#EC008C",
    @SerialName("accent_auto") val accentAuto: Boolean = true,
    @SerialName("boot_led") val bootLed: String = "comet",
    @SerialName("boot_text") val bootText: String = "onbot",
    @SerialName("boot_sub") val bootSub: String = "",
    @SerialName("boot_icon") val bootIcon: String = "clock",
    @SerialName("boot_bg") val bootBg: String = "black",
    @SerialName("boot_fg") val bootFg: String = "#FFFFFF",
    val city: String = "",
    @SerialName("lcd_profile") val lcdProfile: String = "vivid",
    @SerialName("lcd_vrh") val lcdVrh: Int = 0x23,
    @SerialName("lcd_vcomh") val lcdVcomh: Int = 0x3E,
    @SerialName("lcd_vcoml") val lcdVcoml: Int = 0x28,
    @SerialName("lcd_voff") val lcdVoff: Int = 0x06,
    @SerialName("bl_day") val blDay: Int = 100,
    @SerialName("bl_night") val blNight: Int = 25,
    /** Display saturation, percent (0..200). */
    @SerialName("lcd_sat") val lcdSat: Int = 100,
    /** Picture: exposure, contrast, highlights, shadows, warmth, tint and
     *  vibrance -100..100 (0); gamma 50..200 (100 = 1.00); sharpen 0..100. */
    @SerialName("lcd_exposure") val lcdExposure: Int = 0,
    @SerialName("lcd_contrast") val lcdContrast: Int = 0,
    @SerialName("lcd_gamma") val lcdGamma: Int = 100,
    @SerialName("lcd_highlights") val lcdHighlights: Int = 0,
    @SerialName("lcd_shadows") val lcdShadows: Int = 0,
    @SerialName("lcd_warmth") val lcdWarmth: Int = 0,
    @SerialName("lcd_tint") val lcdTint: Int = 0,
    @SerialName("lcd_vibrance") val lcdVibrance: Int = 0,
    @SerialName("lcd_sharpen") val lcdSharpen: Int = 0,
)

/** Picture keys at their defaults: one /config patch resets them all. */
val PICTURE_DEFAULTS: Map<String, Int> = linkedMapOf(
    "lcd_exposure" to 0, "lcd_contrast" to 0, "lcd_gamma" to 100, "lcd_highlights" to 0,
    "lcd_shadows" to 0, "lcd_warmth" to 0, "lcd_tint" to 0, "lcd_vibrance" to 0,
    "lcd_sat" to 100, "lcd_sharpen" to 0,
)

/** Highest LED current the app offers (firmware 2.1.4+ takes up to 420). */
const val LED_MAX_MA_LIMIT = 420

/** GET /led/state: what the ring shows right now, 7 pixels as [r,g,b]. */
@Serializable
data class LedState(
    val mode: String = "",
    val palette: String = "",
    @SerialName("effective_palette") val effectivePalette: String = "",
    val preview: Boolean = false,
    val quiet: Boolean = false,
    val ma: Double = 0.0,
    val px: List<List<Int>> = emptyList(),
)

@Serializable
data class WallpaperSlotInfo(
    val slot: Int = 0,
    val present: Boolean = false,
    val name: String = "",
)

@Serializable
data class LedEffects(
    val modes: List<String> = emptyList(),
    @SerialName("in_case") val inCase: List<String> = emptyList(),
    @SerialName("boot_modes") val bootModes: List<String> = emptyList(),
)

@Serializable
data class WallpaperState(
    val count: Int = 3,
    val active: Int = 0,
    val uploading: Boolean = false,
    val slots: List<WallpaperSlotInfo> = emptyList(),
)

// ---------------------------------------------------------------------------
// App -> device payloads
// ---------------------------------------------------------------------------

@Serializable
data class MediaUpdate(
    val source: String = "APP",
    val playing: Boolean,
    val title: String,
    val artist: String,
    val album: String,
    @SerialName("duration_ms") val durationMs: Long,
    @SerialName("position_ms") val positionMs: Long,
    val rate: Float = 1f,
    val loved: Boolean = false,
    val plays: Int? = null,
    @SerialName("art_id") val artId: String = "",
)

@Serializable
data class NotifyUpdate(
    val app: String,
    val title: String,
    val text: String,
    val ts: Long,
)

@Serializable
data class CmdBody(
    val screen: Int? = null,
    @SerialName("test_alert") val testAlert: String? = null,
    val reboot: Boolean? = null,
    @SerialName("preview_boot") val previewBoot: Boolean? = null,
    val showcase: Boolean? = null,
    /** Put every LED setting back to its default on the clock. */
    @SerialName("led_reset") val ledReset: Boolean? = null,
)

// ---------------------------------------------------------------------------
// QR pairing payload: {"h":"deskclock.local","ip":"192.168.1.42","t":"..."}
// ---------------------------------------------------------------------------

@Serializable
data class QrPayload(
    val h: String? = null,
    val ip: String? = null,
    val t: String? = null,
    val p: Int? = null,
) {
    fun toEndpoint(): Endpoint? {
        val host = ip?.takeIf { it.isNotBlank() } ?: h?.takeIf { it.isNotBlank() } ?: return null
        val token = t?.takeIf { it.isNotBlank() } ?: return null
        return Endpoint(host = host, port = p ?: 8266, token = token)
    }
}

// ---------------------------------------------------------------------------
// UI-side descriptors
// ---------------------------------------------------------------------------

data class SlideDescriptor(
    val id: Int,
    val name: String,
    val subtitle: String,
    val defaultDwell: Int,
)

val SLIDES: List<SlideDescriptor> = listOf(
    SlideDescriptor(1, "Clock", "Big time, date, now playing", 15),
    SlideDescriptor(2, "Weather", "Condition, temp, chips, hourly", 6),
    SlideDescriptor(3, "Now playing", "Album art, title, artist, synced lyrics", 5),
    SlideDescriptor(4, "Seismic", "Magnitude, MMI ladder, world map", 5),
    SlideDescriptor(5, "System", "Memory, Wi-Fi signal graph, uptime, firmware", 5),
    SlideDescriptor(6, "Focus timer", "Pomodoro ring, shown while a session runs (focus tab)", 5),
    SlideDescriptor(7, "Notifications", "Three latest from your allowlisted apps", 6),
    SlideDescriptor(9, "Card 1", "Note or markets card (cards tab)", 8),
    SlideDescriptor(10, "Card 2", "Note or markets card (cards tab)", 8),
    SlideDescriptor(11, "Card 3", "Note or markets card (cards tab)", 8),
    SlideDescriptor(12, "Card 4", "Note or markets card (cards tab)", 8),
)

/** Fallback only: the app shows the clock's own list (GET /effects). */
val LED_MODES: List<String> = listOf(
    "colorloop", "rainbow", "solid", "breathe", "comet", "chase", "twinkle", "lighthouse",
    "ripple", "ocean", "fire", "candle", "aurora", "plasma", "heartbeat", "flash", "freqmatrix",
)

val LED_PALETTES: List<String> = listOf("default", "warm", "cool", "forest", "custom", "album")

/** Boot ring flavours (firmware led.c s_boot_modes), with one-line descriptions. */
val BOOT_LED_MODES: List<Pair<String, String>> = listOf(
    "comet" to "One comet that speeds up as the clock wakes",
    "bloom" to "Pixels open one by one, then breathe",
    "spectrum" to "A rainbow that spins up and saturates",
    "pulse" to "A heartbeat, lub-dub, quickening",
    "orbit" to "Two comets circling opposite ways",
    "ignite" to "Sparks that catch until the ring is lit",
    "sunrise" to "Deep red warming through amber to soft white",
    "radar" to "One sweep with a long phosphor afterglow",
    "rain" to "Drops land and fade, falling faster",
    "pendulum" to "A dot swinging back and forth",
    "galaxy" to "Accent and its opposite colour spiralling",
    "fill" to "Lights one by one like a progress bar, then pulses",
    "off" to "Ring stays dark while booting",
)

/** Modes that survive the parchment diffuser + 3 mm acrylic (plan §10.5). */
val LED_MODES_IN_CASE: Set<String> = LED_MODES.toSet()


@Serializable
data class HourInfo(
    val hour: Int = 0,
    val code: Int = 0,
    @SerialName("temp_c") val tempC: Float = 0f,
    @SerialName("precip_pct") val precipPct: Int = 0,
)

/** /status.reset: why the clock last restarted, and what its watchdog saw. */
@Serializable
data class ResetInfo(
    val reason: String = "",
    val boots: Int = 0,
    val crashes: Int = 0,
    @SerialName("heap_min") val heapMin: Int = 0,
    val coredump: Boolean = false,      // a crash dump is saved on the clock
    val hang: HangInfo? = null,
)

@Serializable
data class HangInfo(
    val reason: String = "",
    @SerialName("uptime_s") val uptimeS: Long = 0,
    @SerialName("heap_free") val heapFree: Int = 0,
)

/** One entry of the clock's event log (GET /log, firmware evlog.c). */
@Serializable
data class ClockEvent(
    val type: String = "",
    val code: Int = 0,
    val t: Long = 0,
    val up: Long = 0,
    val boot: Int = 0,
) {
    fun describe(): String = when (type) {
        "boot" -> "started (" + when (code) {
            1 -> "power on"; 3 -> "restart"; 4 -> "crash"; 5, 6, 7 -> "watchdog"; 9 -> "power dip"; else -> "reason $code"
        } + ")"
        "wifi_disconnect" -> "Wi-Fi dropped (reason $code)"
        "got_ip" -> "Wi-Fi connected"
        "lost_ip" -> "lost IP address"
        "hotspot_on" -> "setup hotspot opened"
        "hotspot_off" -> "setup hotspot closed"
        "offline_reboot" -> "restarted after 30 min offline"
        "wifi_rejoin" -> "rejoined Wi-Fi (router silent)"
        "hang" -> if (code == 5) "restarted: memory stayed too low"
            else "recovered from a freeze (" + listOf("", "screen", "network", "web server", "Wi-Fi")
                .getOrElse(code) { "?" } + ")"
        "low_heap" -> "memory low (${code * 64 / 1024} KB free)"
        "reboot_cmd" -> if (code == 2) "restarted to update" else "restarted from the app"
        else -> type
    }
}

@Serializable
data class ClockLog(val events: List<ClockEvent> = emptyList())
