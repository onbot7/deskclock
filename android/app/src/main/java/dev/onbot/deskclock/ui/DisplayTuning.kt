package dev.onbot.deskclock.ui

import androidx.compose.foundation.layout.Arrangement
import dev.onbot.deskclock.ui.metro.metroTilt
import dev.onbot.deskclock.ui.metro.MetroToggle as Switch
import dev.onbot.deskclock.ui.metro.MetroListItem
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.clickable
import androidx.compose.foundation.border
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.width
import dev.onbot.deskclock.ui.metro.MetroChip as FilterChip
import androidx.compose.material3.MaterialTheme
import dev.onbot.deskclock.ui.metro.MetroButton as OutlinedButton
import dev.onbot.deskclock.ui.metro.MetroSlider as Slider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.data.DeviceConfig
import dev.onbot.deskclock.data.PICTURE_DEFAULTS
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.ui.theme.TextFaint
import dev.onbot.deskclock.ui.theme.TextMuted
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

/**
 * Live ILI9341 drive tuning. TN panels have one "sweet" viewing direction; the
 * glass is mounted rotated, so head-on can look milky. These four registers
 * move where the contrast lands. Each slider applies on release, instantly,
 * and is saved on the clock.
 */
@OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)
@Composable
fun DisplayTuningCard(snackbar: (String) -> Unit) {
    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val stored by BridgeState.config.collectAsStateWithLifecycle()
    val scope = rememberCoroutineScope()

    var profile by remember { mutableStateOf("vivid") }
    var vrh by remember { mutableFloatStateOf(0x23.toFloat()) }
    var vcomh by remember { mutableFloatStateOf(0x3E.toFloat()) }
    var vcoml by remember { mutableFloatStateOf(0x28.toFloat()) }
    var voff by remember { mutableFloatStateOf(0x06.toFloat()) }
    var blDay by remember { mutableFloatStateOf(100f) }
    var blNight by remember { mutableFloatStateOf(25f) }
    var sat by remember { mutableFloatStateOf(100f) }
    // picture: key -> value, defaults from PICTURE_DEFAULTS (lcd_sat lives in sat)
    val pic = remember { androidx.compose.runtime.mutableStateMapOf<String, Float>() }
    fun picOf(key: String) = pic[key] ?: (PICTURE_DEFAULTS[key] ?: 0).toFloat()
    var loaded by remember { mutableStateOf(false) }

    LaunchedEffect(stored) {
        val c = stored ?: return@LaunchedEffect
        if (loaded) return@LaunchedEffect
        profile = c.lcdProfile; vrh = c.lcdVrh.toFloat(); vcomh = c.lcdVcomh.toFloat()
        vcoml = c.lcdVcoml.toFloat(); voff = c.lcdVoff.toFloat()
        blDay = c.blDay.toFloat(); blNight = c.blNight.toFloat()
        sat = c.lcdSat.toFloat()
        pictureValues(c).forEach { (k, v) -> pic[k] = v.toFloat() }
        loaded = true
    }

    fun send(fields: Map<String, Any>, note: String? = null) {
        val ep = endpoint ?: run { snackbar("No device connected"); return }
        scope.launch {
            runCatching { Api.patchConfig(ep, fields) }
                .onSuccess {
                    val c = BridgeState.config.value ?: DeviceConfig()
                    BridgeState.config.value = c.copy(
                        lcdProfile = profile, lcdVrh = vrh.roundToInt(),
                        lcdVcomh = vcomh.roundToInt(), lcdVcoml = vcoml.roundToInt(),
                        lcdVoff = voff.roundToInt(),
                        blDay = blDay.roundToInt(), blNight = blNight.roundToInt(),
                        lcdSat = sat.roundToInt(),
                        lcdExposure = picOf("lcd_exposure").roundToInt(),
                        lcdContrast = picOf("lcd_contrast").roundToInt(),
                        lcdGamma = picOf("lcd_gamma").roundToInt(),
                        lcdHighlights = picOf("lcd_highlights").roundToInt(),
                        lcdShadows = picOf("lcd_shadows").roundToInt(),
                        lcdWarmth = picOf("lcd_warmth").roundToInt(),
                        lcdTint = picOf("lcd_tint").roundToInt(),
                        lcdVibrance = picOf("lcd_vibrance").roundToInt(),
                        lcdSharpen = picOf("lcd_sharpen").roundToInt(),
                    )
                    note?.let(snackbar)
                }
                .onFailure { snackbar("Failed: ${it.message}") }
        }
    }

    // WP7 "theme > accent colour": ten squares; the clock and this app follow.
    SectionCard(title = "accent") {
        val live by BridgeState.status.collectAsStateWithLifecycle()
        val current = live?.accent ?: stored?.accent ?: "#EC008C"
        val auto = live?.accentAuto ?: stored?.accentAuto ?: true
        MetroListItem(
            title = "from wallpaper",
            subtitle = if (auto) "on \u00B7 the clock and this app take the wallpaper's colour"
                       else "off \u00B7 using the colour you picked",
            trailing = {
                Switch(checked = auto, onCheckedChange = { on ->
                    send(mapOf("accent_auto" to on), if (on) "Accent follows the wallpaper" else "Accent fixed")
                })
            },
        )
        Spacer(Modifier.height(6.dp))
        androidx.compose.foundation.layout.FlowRow(
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            dev.onbot.deskclock.ui.theme.MetroAccents.forEach { (name, color) ->
                val hex = run {
                    "#%02X%02X%02X".format((color.red * 255).toInt(), (color.green * 255).toInt(), (color.blue * 255).toInt())
                }
                val sel = !auto && hex.equals(current, ignoreCase = true)
                androidx.compose.foundation.layout.Box(
                    Modifier
                        .size(52.dp)
                        .metroTilt()
                        .background(color)
                        .then(if (sel) Modifier.border(3.dp, androidx.compose.ui.graphics.Color.White) else Modifier)
                        .clickable {
                            val c = BridgeState.config.value ?: DeviceConfig()
                            BridgeState.config.value = c.copy(accent = hex)
                            send(mapOf("accent" to hex), "Accent: $name")
                        },
                )
            }
        }
    }

    SectionCard(title = "DISPLAY") {
        Text(
            "Look at the clock straight on while you adjust. Each slider applies " +
                "the moment you let go.",
            style = MaterialTheme.typography.bodySmall, color = TextMuted,
        )
        TuneSlider("Brightness", blDay, 1f..100f, "%d%%", onChange = { blDay = it },
            onDone = { send(mapOf("bl_day" to blDay.roundToInt())) })
        TuneSlider("Night (quiet hours)", blNight, 0f..100f, "%d%%", onChange = { blNight = it },
            onDone = { send(mapOf("bl_night" to blNight.roundToInt())) })
        Text(
            "Brightness needs the module's LED pin on GPIO 27 instead of 3.3 V.",
            style = MaterialTheme.typography.bodySmall, color = TextFaint,
        )
        Spacer(Modifier.height(8.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            listOf("vivid" to "Tunable", "soft" to "Factory (Espressif)").forEach { (key, label) ->
                FilterChip(
                    selected = profile == key,
                    onClick = {
                        profile = key
                        send(mapOf("lcd_profile" to key), "Profile saved, restart the clock to apply")
                    },
                    label = { Text(label) },
                )
            }
        }
        if (profile == "vivid") {
            TuneSlider("Drive (GVDD)", vrh, 3f..63f, "%d", onChange = { vrh = it }, onDone = { send(mapOf("lcd_vrh" to vrh.roundToInt())) })
            TuneSlider("VCOM high", vcomh, 0f..100f, "%d", onChange = { vcomh = it }, onDone = { send(mapOf("lcd_vcomh" to vcomh.roundToInt())) })
            TuneSlider("VCOM low", vcoml, 0f..100f, "%d", onChange = { vcoml = it }, onDone = { send(mapOf("lcd_vcoml" to vcoml.roundToInt())) })
            TuneSlider("VCOM offset", voff, 0f..127f, "%+d", shift = -64, onChange = { voff = it }, onDone = { send(mapOf("lcd_voff" to voff.roundToInt())) })
            Spacer(Modifier.height(4.dp))
            Text(
                "Milky head-on? Try lowering VCOM offset first, then Drive.",
                style = MaterialTheme.typography.bodySmall, color = TextFaint,
            )
            Spacer(Modifier.height(6.dp))
            OutlinedButton(onClick = {
                vrh = 0x23.toFloat(); vcomh = 0x3E.toFloat(); vcoml = 0x28.toFloat(); voff = 0x06.toFloat()
                send(
                    mapOf("lcd_vrh" to 0x23, "lcd_vcomh" to 0x3E, "lcd_vcoml" to 0x28, "lcd_voff" to 0x06),
                    "Display tuning reset",
                )
            }) { Text("Reset to defaults") }
        }
    }

    SectionCard(title = "PICTURE") {
        Text(
            "How the clock draws every image. Each slider applies when you let go.",
            style = MaterialTheme.typography.bodySmall, color = TextMuted,
        )
        PICTURE_SLIDERS.forEach { s ->
            if (s.key == "lcd_sat") {
                TuneSlider(s.label, sat, s.range, "%d%%", onChange = { sat = it },
                    onDone = { send(mapOf("lcd_sat" to sat.roundToInt())) })
            } else {
                TuneSlider(s.label, picOf(s.key), s.range, s.fmt, display = s.display,
                    onChange = { pic[s.key] = it },
                    onDone = { send(mapOf(s.key to picOf(s.key).roundToInt())) })
            }
        }
        Spacer(Modifier.height(6.dp))
        OutlinedButton(onClick = {
            PICTURE_DEFAULTS.forEach { (k, v) -> if (k == "lcd_sat") sat = v.toFloat() else pic[k] = v.toFloat() }
            send(PICTURE_DEFAULTS, "Picture reset")
        }) { Text("Reset picture") }
    }
}

/** One picture slider: config key, label, range, value format. */
internal data class PictureSlider(
    val key: String,
    val label: String,
    val range: ClosedFloatingPointRange<Float>,
    val fmt: String = "%+d",
    val display: ((Int) -> String)? = null,
)

internal val PICTURE_SLIDERS = listOf(
    PictureSlider("lcd_exposure", "Exposure", -100f..100f),
    PictureSlider("lcd_contrast", "Contrast", -100f..100f),
    PictureSlider("lcd_gamma", "Gamma", 50f..200f, display = ::gammaText),
    PictureSlider("lcd_highlights", "Highlights", -100f..100f),
    PictureSlider("lcd_shadows", "Shadows", -100f..100f),
    PictureSlider("lcd_warmth", "Warmth", -100f..100f),
    PictureSlider("lcd_tint", "Tint", -100f..100f),
    PictureSlider("lcd_vibrance", "Vibrance", -100f..100f),
    PictureSlider("lcd_sat", "Saturation", 0f..200f, "%d%%"),
    PictureSlider("lcd_sharpen", "Sharpening", 0f..100f, "%d"),
)

/** lcd_gamma is gamma x 100: 100 shows as 1.00. */
internal fun gammaText(v: Int): String = String.format(java.util.Locale.US, "%.2f", v / 100.0)

/** The picture keys of a config, as sent to /config. */
internal fun pictureValues(c: DeviceConfig): Map<String, Int> = linkedMapOf(
    "lcd_exposure" to c.lcdExposure, "lcd_contrast" to c.lcdContrast, "lcd_gamma" to c.lcdGamma,
    "lcd_highlights" to c.lcdHighlights, "lcd_shadows" to c.lcdShadows, "lcd_warmth" to c.lcdWarmth,
    "lcd_tint" to c.lcdTint, "lcd_vibrance" to c.lcdVibrance, "lcd_sat" to c.lcdSat,
    "lcd_sharpen" to c.lcdSharpen,
)

@Composable
private fun TuneSlider(
    label: String,
    value: Float,
    range: ClosedFloatingPointRange<Float>,
    fmt: String,
    shift: Int = 0,
    display: ((Int) -> String)? = null,
    onChange: (Float) -> Unit,
    onDone: () -> Unit,
) {
    Spacer(Modifier.height(6.dp))
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Text(label, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.width(110.dp))
        Slider(
            value = value,
            onValueChange = { onChange(it.roundToInt().toFloat()) },
            onValueChangeFinished = onDone,
            valueRange = range,
            modifier = Modifier.weight(1f),
        )
        Text(display?.invoke(value.roundToInt() + shift) ?: fmt.format(value.roundToInt() + shift), modifier = Modifier.width(44.dp),
            style = MaterialTheme.typography.bodySmall, color = TextMuted)
    }
}
