package dev.onbot.deskclock

import android.Manifest
import android.content.pm.PackageManager
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.padding
import androidx.activity.compose.BackHandler
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.FastOutSlowInEasing
import androidx.compose.animation.core.tween
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.pager.HorizontalPager
import androidx.compose.foundation.pager.rememberPagerState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material.icons.filled.Info
import androidx.compose.material.icons.filled.Build
import dev.onbot.deskclock.ui.AboutScreen
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.composed
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.TransformOrigin
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.unit.dp
import dev.onbot.deskclock.ui.metro.AppBarAction
import dev.onbot.deskclock.ui.metro.MetroAppBar
import dev.onbot.deskclock.ui.metro.MetroAppTitle
import dev.onbot.deskclock.ui.theme.LocalAccent
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.ArrowBack
import androidx.compose.material.icons.filled.Home
import androidx.compose.material.icons.filled.List
import androidx.compose.material.icons.filled.Notifications
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material.icons.filled.Star
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.core.content.ContextCompat
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import dev.onbot.deskclock.data.SettingsStore
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.service.ClockService
import dev.onbot.deskclock.ui.DiagnosticsScreen
import dev.onbot.deskclock.ui.LedScreen
import dev.onbot.deskclock.ui.NotificationsScreen
import dev.onbot.deskclock.ui.PairingScreen
import dev.onbot.deskclock.ui.SettingsScreen
import dev.onbot.deskclock.ui.SlidesScreen
import dev.onbot.deskclock.ui.StatusScreen
import dev.onbot.deskclock.ui.WallpaperScreen
import dev.onbot.deskclock.ui.theme.DeskClockTheme
import dev.onbot.deskclock.ui.theme.Ink
import kotlinx.coroutines.launch

class MainActivity : ComponentActivity() {

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent {
            DeskClockTheme {
                // Root surface: without it LocalContentColor is black and every
                // untinted Text (list titles, app names) vanished on the black bg.
                androidx.compose.material3.Surface(
                    color = Ink,
                    contentColor = androidx.compose.ui.graphics.Color.White,
                ) {
                    AppRoot()
                }
            }
        }
    }
}

private enum class Tab(val label: String) {
    STATUS("status"),
    WEATHER("weather"),
    CARDS("cards"),
    FOCUS("focus"),
    NOTIFS("notifications"),
    SLIDES("slides"),
    WALLPAPER("wallpaper"),
    LED("ring"),
}

private enum class Overlay { NONE, SETTINGS, DIAGNOSTICS, ABOUT }

@Composable
private fun AppRoot() {
    val context = LocalContext.current
    val settings = remember { SettingsStore(context) }
    val endpoint by settings.endpointFlow.collectAsStateWithLifecycle(initialValue = null)
    val snackbarHost = remember { SnackbarHostState() }
    val scope = rememberCoroutineScope()

    // Android 13+ needs a runtime prompt for the foreground-service notification.
    val notifPermission = rememberLauncherForActivityResult(
        ActivityResultContracts.RequestPermission(),
    ) { }

    LaunchedEffect(Unit) {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            val granted = ContextCompat.checkSelfPermission(
                context,
                Manifest.permission.POST_NOTIFICATIONS,
            ) == PackageManager.PERMISSION_GRANTED
            if (!granted) notifPermission.launch(Manifest.permission.POST_NOTIFICATIONS)
        }
    }

    LaunchedEffect(endpoint) {
        BridgeState.endpoint.value = endpoint
        if (endpoint != null) {
            runCatching { ClockService.start(context) }
        }
    }

    if (endpoint == null) {
        PairingScreen(
            onPaired = {
                scope.launch {
                    snackbarHost.showSnackbar("Paired. Bridge starting…")
                }
            },
        )
        return
    }

    MainScaffold(settings = settings, snackbarHost = snackbarHost)
}

@Composable
private fun MainScaffold(
    settings: SettingsStore,
    snackbarHost: SnackbarHostState,
) {
    var overlay by rememberSaveable { mutableStateOf(Overlay.NONE) }
    val scope = rememberCoroutineScope()
    val pager = rememberPagerState(pageCount = { Tab.entries.size })

    val notify: (String) -> Unit = { message ->
        scope.launch { snackbarHost.showSnackbar(message) }
    }

    BackHandler(enabled = overlay != Overlay.NONE) { overlay = Overlay.NONE }

    Box(Modifier.fillMaxSize().background(Ink)) {
        Column(Modifier.fillMaxSize().statusBarsPadding()) {
            Box(Modifier.weight(1f)) {
                // Pivot (the home)
                if (overlay == Overlay.NONE) {
                    Column(Modifier.fillMaxSize().turnstile()) {
                        MetroAppTitle("desk clock", Modifier.padding(start = 20.dp, top = 14.dp))
                        PivotHeaders(
                            titles = Tab.entries.map { it.label },
                            selected = pager.currentPage,
                            offset = pager.currentPageOffsetFraction,
                            onSelect = { scope.launch { pager.animateScrollToPage(it) } },
                        )
                        HorizontalPager(
                            state = pager,
                            modifier = Modifier.fillMaxSize(),
                            beyondViewportPageCount = 1,
                        ) { page ->
                            val m = Modifier.fillMaxSize()
                            when (Tab.entries[page]) {
                                Tab.STATUS -> StatusScreen(modifier = m, snackbar = notify,
                                    onOpenDiagnostics = { overlay = Overlay.DIAGNOSTICS },
                                    onOpenLed = { scope.launch { pager.animateScrollToPage(Tab.LED.ordinal) } })
                                Tab.WEATHER -> dev.onbot.deskclock.ui.WeatherScreen(modifier = m)
                                Tab.CARDS -> dev.onbot.deskclock.ui.CardsScreen(modifier = m, snackbar = notify)
                                Tab.FOCUS -> dev.onbot.deskclock.ui.FocusScreen(modifier = m, snackbar = notify)
                                Tab.NOTIFS -> NotificationsScreen(settings = settings, modifier = m, snackbar = notify)
                                Tab.SLIDES -> SlidesScreen(modifier = m, snackbar = notify)
                                Tab.WALLPAPER -> WallpaperScreen(modifier = m, snackbar = notify)
                                Tab.LED -> LedScreen(modifier = m, snackbar = notify, visible = pager.currentPage == page)
                            }
                        }
                    }
                } else {
                    // WP7 page: app title + big lowercase page title, turnstile in
                    Column(Modifier.fillMaxSize().turnstile()) {
                        if (overlay != Overlay.ABOUT) {
                            MetroAppTitle("desk clock", Modifier.padding(start = 20.dp, top = 14.dp))
                        } else {
                            Spacer(Modifier.width(1.dp).padding(top = 14.dp))
                        }
                        Text(
                            when (overlay) { Overlay.SETTINGS -> "settings"; Overlay.ABOUT -> "about"; else -> "diagnostics" },
                            style = MaterialTheme.typography.displayLarge,
                            color = Color.White,
                            maxLines = 1,
                            modifier = Modifier.padding(start = 16.dp, bottom = 4.dp),
                        )
                        val m = Modifier.fillMaxSize()
                        if (overlay == Overlay.ABOUT) {
                            AboutScreen(modifier = m, snackbar = notify)
                        } else if (overlay == Overlay.SETTINGS) {
                            SettingsScreen(settings = settings, modifier = m, snackbar = notify,
                                onOpenDiagnostics = { overlay = Overlay.DIAGNOSTICS },
                                onUnpaired = { overlay = Overlay.NONE })
                        } else {
                            DiagnosticsScreen(modifier = m, onOpenSettings = { overlay = Overlay.SETTINGS })
                        }
                    }
                }
            }
            MetroAppBar(
                actions = if (overlay == Overlay.NONE) listOf(
                    AppBarAction(Icons.Filled.Settings, "settings") { overlay = Overlay.SETTINGS },
                    AppBarAction(Icons.Filled.Build, "diagnostics") { overlay = Overlay.DIAGNOSTICS },
                    AppBarAction(Icons.Filled.Info, "about") { overlay = Overlay.ABOUT },
                ) else listOf(
                    AppBarAction(Icons.Filled.ArrowBack, "back") { overlay = Overlay.NONE },
                ),
            )
        }
        SnackbarHost(snackbarHost, Modifier.align(Alignment.TopCenter).statusBarsPadding()) { data ->
            // WP7 toast: full-width accent strip at the top
            Box(
                Modifier.fillMaxWidth().background(LocalAccent.current).padding(horizontal = 16.dp, vertical = 12.dp),
            ) { Text(data.visuals.message, color = Color.White, style = MaterialTheme.typography.bodyMedium) }
        }
    }
}

/** Pivot headers: lowercase 60 sp light, selected white, others grey, the
 * strip sliding with the pager so the current header is always flush left. */
@Composable
private fun PivotHeaders(titles: List<String>, selected: Int, offset: Float, onSelect: (Int) -> Unit) {
    val scroll = rememberScrollState()
    val density = LocalDensity.current
    val widths = remember { mutableStateMapOf<Int, Int>() }
    LaunchedEffect(selected, offset, widths.size) {
        var x = 0
        for (i in 0 until selected) x += widths[i] ?: 0
        val cur = widths[selected] ?: 0
        val target = (x + offset * cur).toInt().coerceAtLeast(0)
        scroll.scrollTo(target)
    }
    Row(
        Modifier.fillMaxWidth().horizontalScroll(scroll, enabled = false)
            .padding(start = 14.dp),
    ) {
        titles.forEachIndexed { i, t ->
            val col by animateColorAsState(if (i == selected) Color.White else Color(0xFF555555), label = "pivot")
            Text(
                t,
                style = MaterialTheme.typography.displayLarge,
                color = col,
                maxLines = 1,
                modifier = Modifier
                    .onSizeChanged { widths[i] = it.width }
                    .clickable(interactionSource = remember { MutableInteractionSource() }, indication = null) { onSelect(i) }
                    .padding(end = with(density) { 20.dp }),
            )
        }
        Spacer(Modifier.width(400.dp))
    }
}

/** WP7 turnstile: the page swings in around its left edge. */
private fun Modifier.turnstile(): Modifier = composed {
    val angle = remember { Animatable(-70f) }
    val alpha = remember { Animatable(0f) }
    LaunchedEffect(Unit) {
        launch { angle.animateTo(0f, tween(320, easing = FastOutSlowInEasing)) }
        alpha.animateTo(1f, tween(200))
    }
    graphicsLayer {
        rotationY = angle.value
        this.alpha = alpha.value
        transformOrigin = TransformOrigin(0f, 0.5f)
        cameraDistance = 14f * density
    }
}
