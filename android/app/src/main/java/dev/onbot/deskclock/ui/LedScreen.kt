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
        loaded = true
    }

    // live colour: newest value wins, sent at most ~20x a second, RAM only on the clock
    val live = remember { kotlinx.coroutines.flow.MutableStateFlow<Int?>(null) }
    LaunchedEffect(endpoint) {
        live.collect { c ->
            val ep = endpoint ?: return@collect
            if (c != null) {
                runCatching { Api.ledPreview(ep, String.format("#%06X", c and 0xFFFFFF)) }
                kotlinx.coroutines.delay(50)
            }
        }
    }
    fun saveColor(c: Int) {
        val hex = String.format("#%06X", c and 0xFFFFFF)
        color = hex
        palette = "custom"
        val ep = endpoint ?: return
        scope.launch {
            runCatching { Api.patchConfig(ep, mapOf("led_color" to hex, "led_palette" to "custom")) }
                .onSuccess { BridgeState.config.value = BridgeState.config.value?.copy(ledColor = hex, ledPalette = "custom") }
        }
    }

    fun apply() {
        val ep = endpoint ?: return
        val base = stored ?: DeviceConfig()
        val cfg = base.copy(
            ledMode = mode,
            ledPalette = palette,
            ledColor = color,
            ledSpeed = speed.roundToInt(),
            ledIntensity = intensity.roundToInt(),
        )
        scope.launch {
            saving = true
            runCatching { Api.putConfig(ep, cfg) }
                .onSuccess {
                    BridgeState.config.value = cfg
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
        val base = stored ?: DeviceConfig()
        val cfg = base.copy(bootLed = choice)
        bootLed = choice
        scope.launch {
            bootBusy = true
            runCatching {
                Api.putConfig(ep, cfg)
                Api.cmd(ep, CmdBody(previewBoot = true))
            }.onSuccess {
                BridgeState.config.value = cfg
                snackbar("Boot animation: $choice — playing on the clock")
            }.onFailure { snackbar("Failed: ${it.message}") }
            bootBusy = false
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
                )
            }
            Text(
                text = "Soft on purpose. The real ring sits behind parchment and 3 mm acrylic, " +
                    "so sharp pixels would be a lie.",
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
                text = "Sparkle and strobe read as flicker through the diffuser — bench only.",
                style = MaterialTheme.typography.bodySmall,
                color = TextFaint,
            )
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
            // colour picker: live on the ring while dragging, saved on release
            androidx.compose.foundation.layout.Spacer(Modifier.height(10.dp))
            Row(verticalAlignment = Alignment.CenterVertically) {
                androidx.compose.foundation.layout.Box(
                    Modifier.size(28.dp).background(androidx.compose.ui.graphics.Color(android.graphics.Color.parseColor(color))),
                )
                androidx.compose.foundation.layout.Spacer(Modifier.width(10.dp))
                Text("$color${if (palette == "custom") "  (in use)" else ""}",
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
            Text(
                text = "The firmware caps total draw at 250 mA and drops to 15% during quiet hours.",
                style = MaterialTheme.typography.bodySmall,
                color = TextFaint,
            )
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
                        .onSuccess { snackbar("Test alert sent — watch the ring") }
                        .onFailure { snackbar("Failed: ${it.message}") }
                }
            },
            modifier = Modifier.fillMaxWidth(),
            enabled = endpoint != null,
        ) {
            Text("Test quake alert")
        }
    }
}
