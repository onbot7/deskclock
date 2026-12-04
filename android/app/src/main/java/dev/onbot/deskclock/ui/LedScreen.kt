package dev.onbot.deskclock.ui

import androidx.compose.foundation.layout.size

import androidx.compose.foundation.background

import androidx.compose.foundation.clickable

import android.content.ClipboardManager
import android.content.Context
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import dev.onbot.deskclock.ui.metro.MetroFilledButton as Button
import androidx.compose.material3.CircularProgressIndicator
import dev.onbot.deskclock.ui.metro.MetroChip as FilterChip
import androidx.compose.material3.MaterialTheme
import dev.onbot.deskclock.ui.metro.MetroButton as OutlinedButton
import dev.onbot.deskclock.ui.metro.MetroSlider as Slider
import dev.onbot.deskclock.ui.metro.MetroHint
import dev.onbot.deskclock.ui.metro.MetroToggle
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.OutlinedTextField
import androidx.compose.ui.text.input.KeyboardType
import dev.onbot.deskclock.data.SongStatus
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
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.data.CmdBody
import dev.onbot.deskclock.data.DeviceConfig
import dev.onbot.deskclock.data.LED_MODES
import dev.onbot.deskclock.data.LED_MODES_IN_CASE
import dev.onbot.deskclock.data.BOOT_LED_MODES
import dev.onbot.deskclock.data.LED_PALETTES
import dev.onbot.deskclock.data.LedEffects
import dev.onbot.deskclock.data.LedState
import dev.onbot.deskclock.data.LED_MAX_MA_LIMIT
import androidx.compose.material3.AlertDialog
import dev.onbot.deskclock.ui.metro.MetroTextButton as TextButton
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.ui.ring.RingPreview
import dev.onbot.deskclock.ui.theme.TextFaint
import dev.onbot.deskclock.ui.theme.TextMuted
import dev.onbot.deskclock.util.PixelForge
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.roundToInt

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun LedScreen(
    modifier: Modifier = Modifier,
    snackbar: (String) -> Unit,
    /** This page is the one on screen: only then is the ring polled. */
    visible: Boolean = true,
) {
    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val stored by BridgeState.config.collectAsStateWithLifecycle()
    val scope = rememberCoroutineScope()
    val context = LocalContext.current

    var mode by remember { mutableStateOf("rainbow") }
    var palette by remember { mutableStateOf("default") }
    var color by remember { mutableStateOf("#1BA1E2") }      // custom palette colour
    var speed by remember { mutableFloatStateOf(128f) }
    var intensity by remember { mutableFloatStateOf(128f) }
    var loaded by remember { mutableStateOf(false) }
    var saving by remember { mutableStateOf(false) }
    var effects by remember { mutableStateOf(LedEffects()) }
    var pixelDuration by remember { mutableFloatStateOf(10000f) }
    var pixelBusy by remember { mutableStateOf(false) }
    var bootLed by remember { mutableStateOf("comet") }
    var bootBusy by remember { mutableStateOf(false) }
    var quietOn by remember { mutableStateOf(true) }
    var quietStart by remember { mutableStateOf("23:00") }
    var quietEnd by remember { mutableStateOf("07:00") }
    val liveStatus by BridgeState.status.collectAsStateWithLifecycle()
    val songSource by BridgeState.songSource.collectAsStateWithLifecycle()
    val playhead by BridgeState.playhead.collectAsStateWithLifecycle()
    var maxMa by remember { mutableFloatStateOf(250f) }
    var confirmReset by remember { mutableStateOf(false) }
    var resetBusy by remember { mutableStateOf(false) }
    var ledState by remember { mutableStateOf<LedState?>(null) }
    val lifecycle = LocalLifecycleOwner.current.lifecycle

    // live ring: what the clock's LEDs show, once a second while this page is
    // on screen; three misses in a row (older firmware) fall back to simulating
    LaunchedEffect(endpoint, visible) {
        val ep = endpoint
        if (ep == null || !visible) { ledState = null; return@LaunchedEffect }
        lifecycle.repeatOnLifecycle(Lifecycle.State.RESUMED) {
            var misses = 0
            while (misses < 3) {
                runCatching { Api.ledState(ep) }
                    .onSuccess { ledState = it; misses = 0 }
                    .onFailure { misses++; if (misses >= 3) ledState = null }
                kotlinx.coroutines.delay(1000)
            }
        }
    }

    LaunchedEffect(endpoint) {
        val ep = endpoint ?: return@LaunchedEffect
        runCatching { Api.effects(ep) }.onSuccess { effects = it }
    }

    fun sendPixels(uri: Uri) {
        val ep = endpoint
        if (ep == null) {
            snackbar("No device connected")
            return
        }
        scope.launch {
            pixelBusy = true
            runCatching {
                val payload = withContext(Dispatchers.Default) {
                    PixelForge.strip(context.contentResolver, uri)
                }
                Api.putLedPixels(ep, payload, pixelDuration.toInt())
            }.onSuccess { snackbar("Image sent to the LEDs") }
                .onFailure { snackbar("Image failed: ${it.message}") }
            pixelBusy = false
        }
    }

    val pixelPicker = rememberLauncherForActivityResult(
        ActivityResultContracts.PickVisualMedia(),
    ) { uri -> if (uri != null) sendPixels(uri) }

    LaunchedEffect(stored) {
        val cfg = stored ?: return@LaunchedEffect
        if (loaded) return@LaunchedEffect
        mode = cfg.ledMode
        palette = cfg.ledPalette
        color = cfg.ledColor
        speed = cfg.ledSpeed.toFloat()
        intensity = cfg.ledIntensity.toFloat()
        bootLed = cfg.bootLed
        quietOn = cfg.quietEnabled
        quietStart = cfg.quietStart
        quietEnd = cfg.quietEnd
        maxMa = cfg.ledMaxMa.toFloat()
        loaded = true
    }

    // live colour: newest value wins, sent at most ~20x a second, RAM only on the clock
    val live = remember { kotlinx.coroutines.flow.MutableStateFlow<Int?>(null) }
    LaunchedEffect(endpoint) {
        live.collect { c ->
            val ep = endpoint ?: return@collect
            if (c != null) {
                runCatching { Api.ledPreview(ep, String.format("#%06X", c and 0xFFFFFF)) }
                // a StateFlow replays its value to every new collector: clear it once
                // sent, or a restart of this effect re-sends an old preview and puts
                // the ring back on "custom" (newer picks in flight are left alone)
                live.compareAndSet(c, null)
                kotlinx.coroutines.delay(50)
            }
        }
    }
    fun saveColor(c: Int) {
        live.value = null
        val hex = String.format("#%06X", c and 0xFFFFFF)
        color = hex
        palette = "custom"
        val ep = endpoint ?: return
        scope.launch {
            runCatching { Api.patchConfig(ep, mapOf("led_color" to hex, "led_palette" to "custom")) }
                .onSuccess { BridgeState.config.value = BridgeState.config.value?.copy(ledColor = hex, ledPalette = "custom") }
        }
    }

    /** Sends only the LED keys, so a stale cached config can't undo other
     *  settings. Chips and sliders call it straight away. */
    fun apply() {
        val ep = endpoint ?: return
        val fields = mapOf(
            "led_mode" to mode,
            "led_palette" to palette,
            "led_color" to color,
            "led_speed" to speed.roundToInt(),
            "led_intensity" to intensity.roundToInt(),
        )
        scope.launch {
            saving = true
            runCatching { Api.patchConfig(ep, fields) }
                .onSuccess {
                    BridgeState.config.value = (BridgeState.config.value ?: DeviceConfig()).copy(
                        ledMode = fields["led_mode"] as String,
                        ledPalette = fields["led_palette"] as String,
                        ledColor = fields["led_color"] as String,
                        ledSpeed = fields["led_speed"] as Int,
                        ledIntensity = fields["led_intensity"] as Int,
                    )
                    // applied silently: chips give the feedback
                }
                .onFailure { snackbar("Failed: ${it.message}") }
            saving = false
        }
    }

    /** Saves only the boot flavour, then asks the clock to replay its boot
     * screen so the choice can be seen without a reboot. */
    fun applyBoot(choice: String) {
        val ep = endpoint ?: run { snackbar("No device connected"); return }
        bootLed = choice
        scope.launch {
            bootBusy = true
            runCatching {
                Api.patchConfig(ep, mapOf("boot_led" to choice))
                Api.cmd(ep, CmdBody(previewBoot = true))
            }.onSuccess {
                BridgeState.config.value = (BridgeState.config.value ?: DeviceConfig()).copy(bootLed = choice)
                snackbar("Boot animation: $choice, playing on the clock")
            }.onFailure { snackbar("Failed: ${it.message}") }
            bootBusy = false
        }
    }

    /** Quiet hours: on/off and the HH:MM window, only those keys. */
    fun sendQuiet(fields: Map<String, Any>, note: String? = null) {
        val ep = endpoint ?: run { snackbar("No device connected"); return }
        scope.launch {
            runCatching { Api.patchConfig(ep, fields) }
                .onSuccess {
                    val c = BridgeState.config.value ?: DeviceConfig()
                    BridgeState.config.value = c.copy(
                        quietEnabled = fields["quiet_enabled"] as? Boolean ?: c.quietEnabled,
                        quietStart = fields["quiet_start"] as? String ?: c.quietStart,
                        quietEnd = fields["quiet_end"] as? String ?: c.quietEnd,
                    )
                    note?.let(snackbar)
                }
                .onFailure { snackbar("Failed: ${it.message}") }
        }
    }

    /** Clock puts every LED setting back to its default; the screen reloads
     *  from the fresh /config. */
    fun resetLed() {
        val ep = endpoint ?: run { snackbar("No device connected"); return }
        scope.launch {
            resetBusy = true
            runCatching {
                Api.cmd(ep, CmdBody(ledReset = true))
                Api.config(ep)
            }.onSuccess { cfg ->
                mode = cfg.ledMode; palette = cfg.ledPalette; color = cfg.ledColor
                speed = cfg.ledSpeed.toFloat(); intensity = cfg.ledIntensity.toFloat()
                bootLed = cfg.bootLed; maxMa = cfg.ledMaxMa.toFloat()
                quietOn = cfg.quietEnabled; quietStart = cfg.quietStart; quietEnd = cfg.quietEnd
                BridgeState.config.value = cfg
                snackbar("LED settings reset")
            }.onFailure { snackbar("Reset failed: ${it.message}") }
            resetBusy = false
        }
    }

    fun saveMaxMa() {
        val ep = endpoint ?: run { snackbar("No device connected"); return }
        val ma = maxMa.roundToInt()
        scope.launch {
            runCatching { Api.patchConfig(ep, mapOf("led_max_ma" to ma)) }
                .onSuccess { BridgeState.config.value = (BridgeState.config.value ?: DeviceConfig()).copy(ledMaxMa = ma) }
                .onFailure { snackbar("Failed: ${it.message}") }
        }
    }

    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 16.dp, vertical = 12.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        SectionCard(title = "PREVIEW") {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.Center,
            ) {
                RingPreview(
                    mode = mode,
                    palette = palette,
                    speed = speed.roundToInt(),
                    intensity = intensity.roundToInt(),
                    px = ledState?.let { st -> ledPxColors(st.px).map { androidx.compose.ui.graphics.Color(it) } },
                )
            }
            Text(
                text = ledState?.let { liveRingText(it) } ?: "Simulated. The clock shares its live ring from firmware 2.1.4.",
                style = MaterialTheme.typography.bodySmall,
                color = TextFaint,
            )
        }

        SectionCard(title = "EFFECT") {
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                val modes = effects.modes.ifEmpty { LED_MODES }
                val inCaseModes = effects.inCase.ifEmpty { LED_MODES_IN_CASE }
                modes.forEach { candidate ->
                    val inCase = candidate in inCaseModes
                    FilterChip(
                        selected = mode == candidate,
                        onClick = { mode = candidate; apply() },   // tap = live on the ring
                        label = {
                            Text(if (inCase) candidate else "$candidate (bench)")
                        },
                    )
                }
            }
            Spacer(Modifier.height(6.dp))
            Text(
                text = "Sparkle and strobe read as flicker through the diffuser: bench only.",
                style = MaterialTheme.typography.bodySmall,
                color = TextFaint,
            )
            if (mode == "song") {
                Spacer(Modifier.height(6.dp))
                MetroHint(songSourceText(songSource, liveStatus?.song))
            }
        }

        if (mode == "song" && (liveStatus?.media?.playing == true || playhead?.playing == true)) {
            SongSyncCard(snackbar)
        }

        SectionCard(title = "BOOT ANIMATION") {
            Text(
                text = "What the ring does while the clock starts up. Picking one " +
                    "saves it and replays the boot screen on the clock.",
                style = MaterialTheme.typography.bodySmall,
                color = TextMuted,
            )
            Spacer(Modifier.height(8.dp))
            val known = effects.bootModes.ifEmpty { BOOT_LED_MODES.map { it.first } }
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                known.forEach { candidate ->
                    FilterChip(
                        selected = bootLed == candidate,
                        enabled = !bootBusy,
                        onClick = { applyBoot(candidate) },
                        label = { Text(candidate) },
                    )
                }
            }
            Spacer(Modifier.height(6.dp))
            Text(
                text = BOOT_LED_MODES.firstOrNull { it.first == bootLed }?.second ?: "",
                style = MaterialTheme.typography.bodySmall,
                color = TextFaint,
            )
            Spacer(Modifier.height(4.dp))
            OutlinedButton(
                onClick = { applyBoot(bootLed) },
                enabled = !bootBusy && endpoint != null,
            ) { Text("Replay on clock") }
        }

        SectionCard(title = "PIXELFORGE") {
            Text(
                text = "Paste or pick an image and it becomes a 7-pixel strip on the ring " +
                    "for the chosen time. Your effect settings are untouched.",
                style = MaterialTheme.typography.bodySmall,
                color = TextMuted,
            )
            Spacer(Modifier.height(8.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(
                    onClick = {
                        pixelPicker.launch(
                            PickVisualMediaRequest.Builder()
                                .setMediaType(ActivityResultContracts.PickVisualMedia.ImageOnly)
                                .build(),
                        )
                    },
                    enabled = !pixelBusy && endpoint != null,
                ) {
                    Text("Pick image")
                }
                OutlinedButton(
                    onClick = {
                        val clip = context.getSystemService(Context.CLIPBOARD_SERVICE)
                            as? ClipboardManager
                        val uri = clip?.primaryClip?.getItemAt(0)?.uri
                        if (uri != null) sendPixels(uri) else snackbar("No image in clipboard")
                    },
                    enabled = !pixelBusy && endpoint != null,
                ) {
                    Text("Paste image")
                }
                OutlinedButton(
                    onClick = {
                        val ep = endpoint ?: return@OutlinedButton
                        scope.launch { runCatching { Api.clearLedPixels(ep) } }
                        snackbar("Image cleared")
                    },
                    enabled = !pixelBusy && endpoint != null,
                ) {
                    Text("Stop")
                }
            }
            Spacer(Modifier.height(6.dp))
            Text(
                text = "Show for ${(pixelDuration / 1000).toInt()}s",
                style = MaterialTheme.typography.bodySmall,
                color = TextMuted,
            )
            Slider(
                value = pixelDuration,
                onValueChange = { pixelDuration = it },
                valueRange = 1000f..60000f,
                modifier = Modifier.fillMaxWidth(),
            )
        }

        SectionCard(title = "PALETTE") {
            FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                LED_PALETTES.forEach { candidate ->
                    FilterChip(
                        selected = palette == candidate,
                        onClick = { palette = candidate; apply() },
                        label = { Text(candidate) },
                    )
                }
            }
            // colour picker, custom palette only: live on the ring while
            // dragging, saved on release
            if (palette == "custom") {
            androidx.compose.foundation.layout.Spacer(Modifier.height(10.dp))
            Row(verticalAlignment = Alignment.CenterVertically) {
                androidx.compose.foundation.layout.Box(
                    Modifier.size(28.dp).background(androidx.compose.ui.graphics.Color(android.graphics.Color.parseColor(color))),
                )
                androidx.compose.foundation.layout.Spacer(Modifier.width(10.dp))
                Text(color,
                    style = MaterialTheme.typography.bodySmall, color = TextMuted)
            }
            androidx.compose.foundation.layout.Spacer(Modifier.height(8.dp))
            LedColorField(
                initial = android.graphics.Color.parseColor(color),
                onChange = { c -> live.value = c },
                onDone = { c -> saveColor(c) },
            )
            androidx.compose.foundation.layout.Spacer(Modifier.height(8.dp))
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                listOf(0xFFFFFF, 0xFFD8A0, 0xFF3B30, 0xFF9500, 0xFFCC00, 0x34C759, 0x00C7BE, 0x1BA1E2,
                    0x007AFF, 0x5856D6, 0xAF52DE, 0xFF2D55).forEach { c ->
                    androidx.compose.foundation.layout.Box(
                        Modifier.size(30.dp)
                            .background(androidx.compose.ui.graphics.Color(0xFF000000.toInt() or c))
                            .clickable { saveColor(c) },
                    )
                }
            }
            } else {
                Spacer(Modifier.height(6.dp))
                MetroHint("Pick custom to choose your own colour.")
            }
        }

        SectionCard(title = "SPEED & BRIGHTNESS") {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    text = "Speed",
                    style = MaterialTheme.typography.bodySmall,
                    color = TextMuted,
                    modifier = Modifier.width(72.dp),
                )
                Slider(
                    value = speed,
                    onValueChange = { speed = it },
                    onValueChangeFinished = ::apply,
                    valueRange = 0f..255f,
                    modifier = Modifier.weight(1f),
                )
                Text(
                    text = speed.roundToInt().toString(),
                    style = MaterialTheme.typography.bodySmall,
                    color = TextMuted,
                    modifier = Modifier.width(36.dp),
                )
            }
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    text = "Bright",
                    style = MaterialTheme.typography.bodySmall,
                    color = TextMuted,
                    modifier = Modifier.width(72.dp),
                )
                Slider(
                    value = intensity,
                    onValueChange = { intensity = it },
                    onValueChangeFinished = ::apply,
                    valueRange = 0f..255f,
                    modifier = Modifier.weight(1f),
                )
                Text(
                    text = intensity.roundToInt().toString(),
                    style = MaterialTheme.typography.bodySmall,
                    color = TextMuted,
                    modifier = Modifier.width(36.dp),
                )
            }
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    text = "Max mA",
                    style = MaterialTheme.typography.bodySmall,
                    color = TextMuted,
                    modifier = Modifier.width(72.dp),
                )
                Slider(
                    value = maxMa,
                    onValueChange = { maxMa = ((it / 10f).roundToInt() * 10).toFloat() },
                    onValueChangeFinished = ::saveMaxMa,
                    valueRange = 20f..LED_MAX_MA_LIMIT.toFloat(),
                    modifier = Modifier.weight(1f),
                )
                Text(
                    text = maxMa.roundToInt().toString(),
                    style = MaterialTheme.typography.bodySmall,
                    color = TextMuted,
                    modifier = Modifier.width(36.dp),
                )
            }
            if (maxMa > 250f) {
                Text(
                    text = "Above 250 mA your 5 V supply must handle it.",
                    style = MaterialTheme.typography.bodySmall,
                )
            }
            Text(
                text = "The clock caps the ring at ${stored?.ledMaxMa ?: 250} mA. " +
                    (if (quietOn) "During quiet hours it dims the ring to a warm colour."
                     else "Quiet hours are off, so the ring stays as set all night."),
                style = MaterialTheme.typography.bodySmall,
                color = TextFaint,
            )
        }

        SectionCard(title = "QUIET HOURS") {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    "Dim the ring at night",
                    style = MaterialTheme.typography.bodyMedium,
                    modifier = Modifier.weight(1f),
                )
                MetroToggle(
                    checked = quietOn,
                    enabled = endpoint != null,
                    onCheckedChange = { on ->
                        quietOn = on
                        sendQuiet(mapOf("quiet_enabled" to on), if (on) "Quiet hours on" else "Quiet hours off")
                    },
                )
            }
            Spacer(Modifier.height(8.dp))
            val okStart = isHhMm(quietStart)
            val okEnd = isHhMm(quietEnd)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                OutlinedTextField(
                    value = quietStart,
                    onValueChange = { if (it.length <= 5) quietStart = it },
                    label = { Text("from") },
                    singleLine = true,
                    isError = !okStart,
                    enabled = quietOn,
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                    modifier = Modifier.weight(1f),
                )
                OutlinedTextField(
                    value = quietEnd,
                    onValueChange = { if (it.length <= 5) quietEnd = it },
                    label = { Text("to") },
                    singleLine = true,
                    isError = !okEnd,
                    enabled = quietOn,
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                    modifier = Modifier.weight(1f),
                )
            }
            Spacer(Modifier.height(6.dp))
            val changed = quietStart != (stored?.quietStart ?: "23:00") || quietEnd != (stored?.quietEnd ?: "07:00")
            OutlinedButton(
                onClick = { sendQuiet(mapOf("quiet_start" to quietStart, "quiet_end" to quietEnd), "Quiet hours saved") },
                enabled = endpoint != null && quietOn && okStart && okEnd && changed,
            ) { Text("Save times") }
            Spacer(Modifier.height(6.dp))
            MetroHint(if (okStart && okEnd) "24-hour time, for example 23:00 to 07:00." else "Use HH:MM, for example 23:00.")
            if (liveStatus?.quiet == true) {
                Spacer(Modifier.height(4.dp))
                Text(
                    "Quiet mode is on now: the ring is dimmed to a warm colour.",
                    style = MaterialTheme.typography.bodySmall,
                )
            }
        }

        Button(
            onClick = ::apply,
            modifier = Modifier.fillMaxWidth(),
            enabled = !saving && endpoint != null,
        ) {
            if (saving) {
                CircularProgressIndicator(
                    modifier = Modifier.width(18.dp).height(18.dp),
                    strokeWidth = 2.dp,
                    color = MaterialTheme.colorScheme.onPrimary,
                )
                Spacer(Modifier.width(10.dp))
            }
            Text(if (saving) "Saving…" else "Apply to device")
        }

        OutlinedButton(
            onClick = {
                val ep = endpoint ?: return@OutlinedButton
                scope.launch {
                    runCatching { Api.cmd(ep, CmdBody(testAlert = "nearby")) }
                        .onSuccess { snackbar("Test alert sent, watch the ring") }
                        .onFailure { snackbar("Failed: ${it.message}") }
                }
            },
            modifier = Modifier.fillMaxWidth(),
            enabled = endpoint != null,
        ) {
            Text("Test quake alert")
        }

        OutlinedButton(
            onClick = { confirmReset = true },
            modifier = Modifier.fillMaxWidth(),
            enabled = endpoint != null && !resetBusy,
        ) {
            Text(if (resetBusy) "Resetting..." else "Reset LED settings")
        }
    }

    if (confirmReset) {
        AlertDialog(
            onDismissRequest = { confirmReset = false },
            title = { Text("Reset LED settings?") },
            text = { Text("Effect, palette, colour, speed, brightness and max current go back to their defaults.") },
            confirmButton = {
                TextButton(onClick = { confirmReset = false; resetLed() }) { Text("Reset") }
            },
            dismissButton = {
                TextButton(onClick = { confirmReset = false }) { Text("Cancel") }
            },
        )
    }
}

/** /led/state pixels as ARGB for the preview. LEDs look far brighter than
 *  their raw PWM value on a screen, so a 1/2.2 gamma lifts the low end. */
internal fun ledPxColors(px: List<List<Int>>): List<Int> = px.map { p ->
    fun ch(i: Int): Int {
        val v = (p.getOrNull(i) ?: 0).coerceIn(0, 255)
        return (255.0 * Math.pow(v / 255.0, 1 / 2.2)).roundToInt().coerceIn(0, 255)
    }
    (0xFF shl 24) or (ch(0) shl 16) or (ch(1) shl 8) or ch(2)
}

/** Caption under the live ring. */
internal fun liveRingText(st: LedState): String {
    val notes = buildList {
        add("Live from the clock, ${st.ma.roundToInt()} mA")
        if (st.preview) add("colour preview")
        if (st.quiet) add("quiet hours")
        if (st.effectivePalette.isNotBlank() && st.effectivePalette != st.palette) add("palette ${st.effectivePalette}")
    }
    return notes.joinToString(", ") + "."
}

private val HH_MM = Regex("^([01]\\d|2[0-3]):[0-5]\\d$")

/** "HH:MM", 24-hour, as the clock's /config takes it. */
internal fun isHhMm(s: String): Boolean = HH_MM.matches(s)

/** What drives the "song" effect: from the phone's own map when it has
 *  built one, else from what the clock reports holding. */
internal fun songSourceText(source: String?, song: SongStatus?): String {
    val src = source ?: when {
        song == null || !song.map -> null
        song.lines > 0 -> "lyrics"
        song.bpm > 0 -> "beat"
        else -> null
    }
    return when (src) {
        "lyrics" -> "Following the lyrics" +
            (song?.takeIf { it.map && it.sections > 0 }?.let { " (${it.sections} parts, ${it.lines} lines)" } ?: "")
        "beat" -> "Beat only (no synced lyrics)"
        "none" -> "No synced lyrics for this song: using the groove effect"
        else -> "Play a song on the phone to drive the ring"
    }
}
