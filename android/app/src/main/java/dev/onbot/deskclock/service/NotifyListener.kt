package dev.onbot.deskclock.service

import android.app.Notification
import android.content.ComponentName
import android.content.Context
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification
import dev.onbot.deskclock.data.NotifyUpdate
import dev.onbot.deskclock.data.SettingsStore
import dev.onbot.deskclock.data.appLabel
import dev.onbot.deskclock.net.Api
import dev.onbot.deskclock.net.BridgeState
import dev.onbot.deskclock.util.TextSanitizer
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.launch

/**
 * Allowlist-first notification forwarder.
 *
 * Pipeline, in order (plan §11.1):
 *   allowlist -> not our own app -> not a group summary -> not ongoing
 *   -> not a media notification -> dedupe on key+postTime -> rate cap
 */
class NotifyListener : NotificationListenerService() {

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO +
        kotlinx.coroutines.CoroutineExceptionHandler { _, e ->
            dev.onbot.deskclock.util.CrashLog.note(this, "notification listener", e)
        })
    private lateinit var settings: SettingsStore

    private val allowlist = MutableStateFlow<Set<String>>(emptySet())
    private val callTakeover = MutableStateFlow(false)
    @Volatile private var callKey: String? = null
    private val recentKeys = ArrayDeque<String>()
    private val recentTimes = ArrayDeque<Long>()

    override fun onCreate() {
        super.onCreate()
        settings = SettingsStore(this)
        scope.launch {
            settings.allowlistFlow.collect { allowlist.value = it }
        }
        scope.launch {
            settings.callTakeoverFlow.collect { callTakeover.value = it }
        }
    }

    override fun onDestroy() {
        scope.cancel()
        super.onDestroy()
    }

    override fun onListenerConnected() {
        super.onListenerConnected()
        BridgeState.mediaAccess.value = true
        runCatching {
            activeNotifications?.forEach { sbn ->
                sbn.packageName?.takeIf { it != packageName }?.let(BridgeState::sawNotifier)
            }
        }
    }

    /* Call takeover (Settings, off by default): the dialer's incoming-call
     * notification (category CALL, from any app) goes to the clock and pins
     * the notifications slide until the call notification goes away. */
    private fun onCall(sbn: StatusBarNotification, n: Notification) {
        if (callKey == sbn.key) return
        callKey = sbn.key
        val who = n.extras.getCharSequence(Notification.EXTRA_TITLE)?.toString().orEmpty()
        val name = TextSanitizer.cleanOrNull(who) ?: "Unknown caller"
        scope.launch {
            val ep = settings.endpoint() ?: return@launch
            runCatching {
                Api.postNotify(ep, NotifyUpdate(app = "Phone", title = "Incoming call", text = name,
                    ts = System.currentTimeMillis() / 1000))
                Api.cmd(ep, dev.onbot.deskclock.data.CmdBody(screen = 7))
            }
        }
    }

    override fun onNotificationRemoved(sbn: StatusBarNotification) {
        if (sbn.key != callKey) return
        callKey = null
        scope.launch {
            val ep = settings.endpoint() ?: return@launch
            runCatching { Api.cmd(ep, dev.onbot.deskclock.data.CmdBody(screen = 0)) }
        }
    }

    override fun onNotificationPosted(sbn: StatusBarNotification) {
        val pkg = sbn.packageName ?: return
        if (pkg == packageName) return
        sbn.notification?.let { n ->
            if (callTakeover.value && n.category == Notification.CATEGORY_CALL) {
                onCall(sbn, n)
                return
            }
        }
        BridgeState.sawNotifier(pkg)
        if (pkg !in allowlist.value) return

        val n: Notification = sbn.notification ?: return
        val flags = n.flags

        if (flags and Notification.FLAG_GROUP_SUMMARY != 0) return
        if (flags and Notification.FLAG_ONGOING_EVENT != 0) return
        if (n.category == Notification.CATEGORY_TRANSPORT) return
        if (n.category == Notification.CATEGORY_PROGRESS) return

        val key = "${sbn.key}:${sbn.postTime}"
        synchronized(recentKeys) {
            if (key in recentKeys) return
            recentKeys.addLast(key)
            if (recentKeys.size > 64) recentKeys.removeFirst()
        }

        if (!underRateCap()) return

        val extras = n.extras
        val rawTitle = extras.getCharSequence(Notification.EXTRA_TITLE)?.toString().orEmpty()
        val rawText = extras.getCharSequence(Notification.EXTRA_TEXT)?.toString()
            ?: extras.getCharSequence(Notification.EXTRA_BIG_TEXT)?.toString()
            ?: ""

        if (rawTitle.isBlank() && rawText.isBlank()) return

        val title = TextSanitizer.cleanOrNull(rawTitle) ?: ""
        val text = TextSanitizer.cleanOrNull(rawText) ?: ""
        if (title.isBlank() && text.isBlank()) return

        val label = appLabel(this, pkg)
        val postedAt = sbn.postTime / 1000

        scope.launch {
            val endpoint = settings.endpoint() ?: return@launch
            runCatching {
                Api.postNotify(
                    endpoint,
                    NotifyUpdate(app = label, title = title, text = text, ts = postedAt),
                )
            }.onSuccess {
                BridgeState.lastNotifyAt.value = System.currentTimeMillis()
            }
        }
    }

    /** At most 3 notifications per second reach the device. */
    private fun underRateCap(): Boolean = synchronized(recentTimes) {
        val now = System.currentTimeMillis()
        while (recentTimes.isNotEmpty() && now - recentTimes.first() > 1_000) {
            recentTimes.removeFirst()
        }
        if (recentTimes.size >= 3) {
            false
        } else {
            recentTimes.addLast(now)
            true
        }
    }

    companion object {
        fun isEnabled(context: Context): Boolean {
            val flat = android.provider.Settings.Secure.getString(
                context.contentResolver,
                "enabled_notification_listeners",
            ).orEmpty()
            val component = ComponentName(context, NotifyListener::class.java)
            return flat.split(':').any {
                ComponentName.unflattenFromString(it) == component
            }
        }

        fun openSettings(context: Context) {
            val intent = android.content.Intent(
                android.provider.Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS,
            ).addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK)
            runCatching { context.startActivity(intent) }
        }
    }
}
