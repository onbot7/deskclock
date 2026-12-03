package dev.onbot.deskclock.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.data.CmdBody
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.ui.metro.MetroButton
import dev.onbot.deskclock.ui.metro.MetroChip
import dev.onbot.deskclock.ui.metro.MetroFilledButton
import dev.onbot.deskclock.ui.metro.MetroHint
import dev.onbot.deskclock.ui.theme.TextMuted
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

private val ICONS = listOf("clock", "none", "☀", "☁", "☂", "☃", "☈", "☔",
    "☽", "☾", "♥", "♪", "⚡", "❄")
private val BG = listOf("black", "accent", "wallpaper", "#1D1D1D", "#1BA1E2", "#A4C400", "#E51400", "#AA00FF", "#008A00")
private val FG = listOf("#FFFFFF", "#000000", "#FFE0A0", "#1BA1E2", "#A4C400", "#F472D0")

private fun hexColor(s: String): Color? = runCatching { Color(0xFF000000 or s.removePrefix("#").toLong(16)) }.getOrNull()

/** Boot screen designer: text, subtitle, icon, background, colour. */
@Composable
fun BootCard(snackbar: (String) -> Unit) {
    val endpoint by BridgeState.endpoint.collectAsStateWithLifecycle()
    val cfg by BridgeState.config.collectAsStateWithLifecycle()
    val scope = rememberCoroutineScope()
    var text by remember { mutableStateOf("onbot") }
    var sub by remember { mutableStateOf("") }
    var icon by remember { mutableStateOf("clock") }
    var bg by remember { mutableStateOf("black") }
    var fg by remember { mutableStateOf("#FFFFFF") }
    var loaded by remember { mutableStateOf(false) }
    var logo by remember { mutableStateOf<android.graphics.Bitmap?>(null) }
    val context = androidx.compose.ui.platform.LocalContext.current
    // your own logo: an SVG or picture, drawn here into a one-colour mask
    val pick = androidx.activity.compose.rememberLauncherForActivityResult(
        androidx.activity.result.contract.ActivityResultContracts.GetContent()
    ) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        val ep = endpoint ?: return@rememberLauncherForActivityResult snackbar("Pair the clock first")
        scope.launch {
            runCatching {
                val r = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.Default) {
                    dev.onbot.deskclock.util.LogoMask.fromUri(context, uri)
                }
                Api.retryBusy { Api.postBootLogo(ep, r.body) }
                r
            }.onSuccess { r ->
                logo = r.preview
                icon = "logo"
                snackbar("Logo sent: save to use it")
            }.onFailure { snackbar("Logo failed: ${it.message}") }
        }
    }
    LaunchedEffect(cfg) {
        val c = cfg ?: return@LaunchedEffect
        if (loaded) return@LaunchedEffect
        text = c.bootText; sub = c.bootSub; icon = c.bootIcon; bg = c.bootBg; fg = c.bootFg; loaded = true
    }

    fun save(preview: Boolean) {
        val ep = endpoint ?: return snackbar("Pair the clock first")
        if (text.isBlank()) return snackbar("The boot text can't be empty")
        scope.launch {
            runCatching {
                Api.patchConfig(ep, mapOf("boot_text" to text.trim(), "boot_sub" to sub.trim(), "boot_icon" to icon,
                    "boot_bg" to bg, "boot_fg" to fg))
                if (preview) { delay(200); Api.cmd(ep, CmdBody(previewBoot = true)) }
            }.onSuccess {
                BridgeState.config.value = BridgeState.config.value?.copy(bootText = text.trim(), bootSub = sub.trim(),
                    bootIcon = icon, bootBg = bg, bootFg = fg)
                snackbar(if (preview) "Playing it on the clock" else "Saved")
            }.onFailure { snackbar("Failed: ${it.message}") }
        }
    }

    SectionCard(title = "BOOT SCREEN") {
        // small preview
        val bgCol = when (bg) { "black" -> Color.Black; "accent" -> Color(0xFF1BA1E2); "wallpaper" -> Color(0xFF3A3A5A); else -> hexColor(bg) ?: Color.Black }
        val fgCol = hexColor(fg) ?: Color.White
        Box(Modifier.fillMaxWidth().height(120.dp).background(bgCol), contentAlignment = Alignment.Center) {
            androidx.compose.foundation.layout.Column(horizontalAlignment = Alignment.CenterHorizontally) {
                val l = logo
                if (icon == "logo" && l != null) {
                    androidx.compose.foundation.Image(l.asImageBitmap(), null, Modifier.size(48.dp),
                        colorFilter = androidx.compose.ui.graphics.ColorFilter.tint(fgCol))
                } else {
                    Text(when (icon) { "clock" -> "◷"; "none" -> ""; "logo" -> "▣"; else -> icon }, color = fgCol, fontSize = 30.sp)
                }
                Text(text, color = fgCol, fontSize = 20.sp)
                if (sub.isNotEmpty()) Text(sub, color = fgCol.copy(alpha = 0.8f), fontSize = 12.sp)
            }
        }
        Spacer(Modifier.height(8.dp))
        OutlinedTextField(text, { if (it.toByteArray().size <= 15) text = it }, label = { Text("text") },
            singleLine = true, modifier = Modifier.fillMaxWidth())
        OutlinedTextField(sub, { if (it.toByteArray().size <= 23) sub = it }, label = { Text("subtitle (optional)") },
            singleLine = true, modifier = Modifier.fillMaxWidth())
        Text("icon", color = TextMuted)
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            ICONS.forEach { i ->
                MetroChip(selected = icon == i, onClick = { icon = i }, label = { Text(if (i == "clock") "clock" else i) })
            }
            MetroChip(selected = icon == "logo", onClick = { pick.launch("image/*") }, label = { Text("your logo (SVG/PNG)…") })
        }
        Text("background", color = TextMuted)
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            BG.forEach { b ->
                val c = hexColor(b)
                if (c == null) MetroChip(selected = bg == b, onClick = { bg = b }, label = { Text(b) })
                else Box(Modifier.size(36.dp).background(c).border(if (bg == b) 3.dp else 1.dp,
                    if (bg == b) Color.White else Color(0xFF555555)).clickable { bg = b })
            }
        }
        Text("text colour", color = TextMuted)
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            FG.forEach { f ->
                Box(Modifier.size(36.dp).background(hexColor(f)!!).border(if (fg == f) 3.dp else 1.dp,
                    if (fg == f) Color(0xFF1BA1E2) else Color(0xFF555555)).clickable { fg = f })
            }
        }
        Spacer(Modifier.height(8.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            MetroFilledButton(onClick = { save(false) }) { Text("save") }
            MetroButton(onClick = { save(true) }) { Text("save & preview on clock") }
        }
        MetroHint("The boot screen also waits for Wi-Fi, the time and the weather, and shows what it is waiting for.")
    }
}
