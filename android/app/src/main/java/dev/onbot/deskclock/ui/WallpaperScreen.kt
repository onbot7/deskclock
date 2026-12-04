package dev.onbot.deskclock.ui

import android.graphics.BitmapFactory
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import dev.onbot.deskclock.ui.metro.MetroFilledButton as Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import dev.onbot.deskclock.ui.metro.MetroButton as OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.data.WallpaperState
import dev.onbot.deskclock.data.DeviceConfig
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.ui.theme.TextFaint
import dev.onbot.deskclock.ui.theme.TextMuted
import dev.onbot.deskclock.util.WallpaperEncoder
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@Composable
fun WallpaperScreen(
    modifier: Modifier = Modifier,
    snackbar: (String) -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()

    var info by remember { mutableStateOf<WallpaperState?>(null) }
    var thumbs by remember { mutableStateOf<Map<Int, ImageBitmap>>(emptyMap()) }
    var pendingSlot by remember { mutableIntStateOf(-1) }
    var busy by remember { mutableStateOf(false) }
    var reload by remember { mutableIntStateOf(0) }

    LaunchedEffect(endpoint, reload) {
        val ep = endpoint ?: return@LaunchedEffect
        info = runCatching { Api.wallpaper(ep) }.getOrNull()
        val state = info ?: return@LaunchedEffect
        val loaded = withContext(Dispatchers.Default) {
            val result = mutableMapOf<Int, ImageBitmap>()
            for (slot in state.slots) {
                val bytes = runCatching { Api.wallpaperPreview(ep, slot.slot) }.getOrNull()
                val bitmap = bytes?.let { BitmapFactory.decodeByteArray(it, 0, it.size) }
                if (bitmap != null) result[slot.slot] = bitmap.asImageBitmap()
            }
            result
        }
        thumbs = loaded
    }

    val picker = rememberLauncherForActivityResult(
        ActivityResultContracts.PickVisualMedia(),
    ) { uri ->
        val ep = endpoint
        val slot = pendingSlot
        pendingSlot = -1
        if (uri == null || ep == null || slot < 0) return@rememberLauncherForActivityResult
        scope.launch {
            busy = true
            runCatching {
                val (pixels, preview) = withContext(Dispatchers.Default) {
                    WallpaperEncoder.prepare(context.contentResolver, uri)
                }
                Api.putWallpaperRaw(ep, slot, "Photo ${slot + 1}", pixels, preview)
                Api.patchConfig(ep, mapOf("wallpaper_index" to slot))
                val names = runCatching { Api.wallpaper(ep).slots.map { it.name } }.getOrNull()
                val c = BridgeState.config.value ?: DeviceConfig()
                BridgeState.config.value = c.copy(
                    wallpaperIndex = slot,
                    wallpaperNames = names ?: c.wallpaperNames,
                )
            }.onSuccess {
                snackbar("Wallpaper uploaded and applied")
                reload++
            }.onFailure { snackbar("Upload failed: ${it.message}") }
            busy = false
        }
    }

    fun select(slot: Int) {
        val ep = endpoint ?: return
        scope.launch {
            busy = true
            runCatching { Api.patchConfig(ep, mapOf("wallpaper_index" to slot)) }
                .onSuccess {
                    BridgeState.config.value = (BridgeState.config.value ?: DeviceConfig()).copy(wallpaperIndex = slot)
                    snackbar("Wallpaper switched")
                    reload++
                }
                .onFailure { snackbar("Failed: ${it.message}") }
            busy = false
        }
    }

    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 16.dp, vertical = 12.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Text(
            text = "Pick any photo from your gallery. It is resized to the display's " +
                "240x320 portrait and stored on the clock, so it stays after a reboot. " +
                "The active slot cannot be replaced — switch to another one first.",
            style = MaterialTheme.typography.bodySmall,
            color = TextMuted,
        )

        if (info == null) {
            SectionCard {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    CircularProgressIndicator(
                        modifier = Modifier.size(18.dp),
                        strokeWidth = 2.dp,
                    )
                    Spacer(Modifier.width(12.dp))
                    Text("Reading wallpaper slots…", style = MaterialTheme.typography.bodyMedium)
                }
            }
        } else {
            val active = info!!.active
            for (slot in info!!.slots) {
                val isActive = slot.slot == active
                SectionCard(title = "SLOT ${slot.slot + 1}") {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Box(
                            modifier = Modifier.size(72.dp, 96.dp),
                            contentAlignment = Alignment.Center,
                        ) {
                            val thumb = thumbs[slot.slot]
                            if (thumb != null) {
                                Image(
                                    bitmap = thumb,
                                    contentDescription = slot.name,
                                    modifier = Modifier.fillMaxSize(),
                                )
                            } else {
                                Text("Empty", style = MaterialTheme.typography.labelSmall,
                                    color = TextFaint)
                            }
                        }
                        Spacer(Modifier.width(12.dp))
                        Column(Modifier.weight(1f)) {
                            Text(
                                text = slot.name.ifBlank { "No image" },
                                style = MaterialTheme.typography.titleMedium,
                            )
                            if (isActive) {
                                Text("On the clock now", style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.primary)
                            }
                            Spacer(Modifier.height(6.dp))
                            Row {
                                Button(
                                    onClick = {
                                        pendingSlot = slot.slot
                                        picker.launch(
                                            PickVisualMediaRequest.Builder()
                                                .setMediaType(ActivityResultContracts.PickVisualMedia.ImageOnly)
                                                .build(),
                                        )
                                    },
                                    enabled = !busy && !isActive && endpoint != null,
                                ) {
                                    Text(if (slot.present) "Replace" else "Choose photo")
                                }
                                Spacer(Modifier.width(8.dp))
                                OutlinedButton(
                                    onClick = { select(slot.slot) },
                                    enabled = !busy && slot.present && !isActive,
                                ) {
                                    Text("Use")
                                }
                            }
                        }
                    }
                }
            }
            if (busy) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.Center,
                ) {
                    CircularProgressIndicator(modifier = Modifier.size(20.dp), strokeWidth = 2.dp)
                }
            }
        }
    }
}
