package dev.onbot.deskclock.service

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.ProcessLifecycleOwner
import dev.onbot.deskclock.MainActivity
import dev.onbot.deskclock.R
import dev.onbot.deskclock.data.SettingsStore
import dev.onbot.deskclock.data.Status
import dev.onbot.deskclock.util.CrashLog
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.net.ConnectionState
import kotlinx.coroutines.CoroutineExceptionHandler
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/**
 * Foreground bridge. Owns the connection to the device and the media watcher.
 *
 * Everything here is deliberately dumb: poll /status, publish it to
 * [BridgeState], and let the UI render from that. No state lives only here.
 */
class ClockService : Service() {

    // one failing worker (bad reply, parse error) must never take the app down
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default +
        CoroutineExceptionHandler { _, e -> CrashLog.note(this, "service worker", e) })
    private lateinit var settings: SettingsStore
    private var pollJob: Job? = null
    private var mediaWatcher: MediaWatcher? = null
    private var quakeFetcher: QuakeFetcher? = null
    private var stocksFetcher: StocksFetcher? = null
    private var lastUptime = 0L

    override fun onCreate() {
        super.onCreate()
        settings = SettingsStore(this)
        BridgeState.serviceRunning.value = true
        createChannel()
        if (!startForegroundCompat(buildNotification(null))) stopSelf()
    }

    /* Android 15 caps some foreground-service types; ours (connectedDevice)
     * isn't, but stop cleanly if the system ever asks, or it kills the app. */
    override fun onTimeout(startId: Int, fgsType: Int) {
        stopSelf()
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (pollJob == null) startBridge()
        return START_STICKY
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onDestroy() {
        BridgeState.serviceRunning.value = false
        mediaWatcher?.stop()
        quakeFetcher?.stop()
        stocksFetcher?.stop()
        StocksFetcher.instance = null
        mediaWatcher = null
        scope.cancel()
        super.onDestroy()
    }

    // -- bridge ------------------------------------------------------------

    private fun startBridge() {
        pollJob = scope.launch {
            while (isActive) {
                val foreground = ProcessLifecycleOwner.get().lifecycle.currentState
                    .isAtLeast(Lifecycle.State.STARTED)
                val interval = if (foreground) POLL_FOREGROUND_MS else POLL_BACKGROUND_MS

                val endpoint = settings.endpoint()
                if (endpoint == null) {
                    BridgeState.endpoint.value = null
                    BridgeState.connection.value = ConnectionState.DISCONNECTED
                    BridgeState.lastError.value = "No device configured"
                    delay(interval)
                    continue
                }

                BridgeState.endpoint.value = endpoint
                if (BridgeState.lastStatusAt.value == 0L) {
                    BridgeState.connection.value = ConnectionState.CONNECTING
                }

                try {
                    val status = Api.status(endpoint)
                    BridgeState.status.value = status
                    BridgeState.lastStatusAt.value = System.currentTimeMillis()
                    BridgeState.connection.value = ConnectionState.CONNECTED
                    BridgeState.lastError.value = null
                    // Clock has no quake, or just rebooted: refill it now rather
                    // than on the next 5-minute round.
                    if (status.quake == null || status.uptimeS < lastUptime) quakeFetcher?.pushNow()
                    // rebooted: it lost the track, cover and song map too
                    if (status.uptimeS < lastUptime) mediaWatcher?.clockRebooted()
                    lastUptime = status.uptimeS

                    if (BridgeState.config.value == null) {
                        runCatching { BridgeState.config.value = Api.config(endpoint) }
                    }

                    updateNotification(status)
                } catch (e: Exception) {
                    BridgeState.connection.value =
                        if (BridgeState.lastStatusAt.value > 0L) ConnectionState.ERROR
                        else ConnectionState.DISCONNECTED
                    BridgeState.lastError.value = e.message ?: e::class.java.simpleName
                }

                delay(interval)
            }
        }

        mediaWatcher = MediaWatcher(this, settings, scope).also { it.start() }
        quakeFetcher = QuakeFetcher(scope) { settings.endpoint() }.also { it.start() }
        stocksFetcher = StocksFetcher(scope) { settings.endpoint() }.also { it.start(); StocksFetcher.instance = it }
    }

    // -- notification ------------------------------------------------------

    private fun createChannel() {
        val channel = NotificationChannel(
            CHANNEL_ID,
            "Device bridge",
            NotificationManager.IMPORTANCE_LOW,
        ).apply {
            description = "Keeps the clock fed with media and notifications"
            setShowBadge(false)
            enableVibration(false)
        }
        getSystemService(NotificationManager::class.java)?.createNotificationChannel(channel)
    }

    private fun buildNotification(status: Status?): Notification {
        val open = PendingIntent.getActivity(
            this,
            0,
            Intent(this, MainActivity::class.java),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )

        val line = when {
            status == null -> "Connecting to device…"
            else -> buildString {
                append(status.ssid.ifBlank { status.ip })
                append(" · ")
                append(status.slideName.ifBlank { "slide ${status.slide}" })
                status.media?.title?.takeIf { it.isNotBlank() }?.let {
                    append(" · ")
                    append(it)
                }
            }
        }

        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_stat_clock)
            .setContentTitle("Desk Clock")
            .setContentText(line)
            .setOngoing(true)
            .setSilent(true)
            .setShowWhen(false)
            .setContentIntent(open)
            .setForegroundServiceBehavior(NotificationCompat.FOREGROUND_SERVICE_IMMEDIATE)
            .build()
    }

    private fun updateNotification(status: Status) {
        runCatching {
            NotificationManagerCompat.from(this).notify(NOTIF_ID, buildNotification(status))
        }
    }

    /** False when Android refuses (e.g. a sticky restart from the background on
     *  Android 12+); the next app open starts the service again. Before this
     *  the refusal threw and crashed the app. */
    private fun startForegroundCompat(notification: Notification): Boolean = try {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            startForeground(NOTIF_ID, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE)
        } else {
            startForeground(NOTIF_ID, notification)
        }
        true
    } catch (e: Exception) {
        CrashLog.note(this, "startForeground refused", e)
        false
    }

    companion object {
        private const val CHANNEL_ID = "bridge"
        private const val NOTIF_ID = 1001
        // 5 s when you are looking at the app, 60 s when it is in the background.
        // The device interpolates playback position, so a slow background poll
        // costs nothing in correctness but saves ~20 wakeups per minute.
        private const val POLL_FOREGROUND_MS = 5_000L
        private const val POLL_BACKGROUND_MS = 60_000L

        fun start(context: Context) {
            val intent = Intent(context, ClockService::class.java)
            try {
                ContextCompat.startForegroundService(context, intent)
            } catch (e: Exception) {
                CrashLog.note(context, "service start refused", e)   // background start not allowed
            }
        }

        fun stop(context: Context) {
            context.stopService(Intent(context, ClockService::class.java))
        }
    }
}
