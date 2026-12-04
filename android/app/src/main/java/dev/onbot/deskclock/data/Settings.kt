package dev.onbot.deskclock.data

import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import androidx.datastore.core.DataStore
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.intPreferencesKey
import androidx.datastore.preferences.core.stringPreferencesKey
import androidx.datastore.preferences.core.stringSetPreferencesKey
import androidx.datastore.preferences.preferencesDataStore
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map

// Top-level delegate: one DataStore instance per process, which is what the
// library requires. Always construct SettingsStore with an application context.
private val Context.settingsStore: DataStore<Preferences> by preferencesDataStore("deskclock_settings")

class SettingsStore(context: Context) {

    private val appContext = context.applicationContext
    private val ds = appContext.settingsStore

    private object K {
        val HOST = stringPreferencesKey("host")
        val PORT = intPreferencesKey("port")
        val TOKEN = stringPreferencesKey("token")
        val ALLOWLIST = stringSetPreferencesKey("allowlist")
        val ALLOWLIST_READY = booleanPreferencesKey("allowlist_ready")
        val CALL_TAKEOVER = booleanPreferencesKey("call_takeover")
        val TEMPO_SERVER = stringPreferencesKey("tempo_server")
    }

    // -- endpoint ----------------------------------------------------------

    val endpointFlow: Flow<Endpoint?> = ds.data.map { p ->
        val host = p[K.HOST]
        val token = p[K.TOKEN]
        if (host.isNullOrBlank() || token.isNullOrBlank()) {
            null
        } else {
            Endpoint(host = host, port = p[K.PORT] ?: 8266, token = token)
        }
    }

    suspend fun endpoint(): Endpoint? = endpointFlow.first()

    suspend fun saveEndpoint(endpoint: Endpoint) {
        ds.edit {
            it[K.HOST] = endpoint.host.trim()
            it[K.PORT] = endpoint.port
            it[K.TOKEN] = endpoint.token.trim()
        }
    }

    suspend fun clearEndpoint() {
        ds.edit {
            it.remove(K.HOST)
            it.remove(K.PORT)
            it.remove(K.TOKEN)
        }
    }

    // -- tempo server (cloud/tempo): base https URL, "" = off --------------

    /** The project's own tempo service (cloud/tempo on Vercel) unless the user
     *  set another one; "off" turns tempo lookups off. */
    val tempoServerFlow: Flow<String> = ds.data.map {
        when (val v = it[K.TEMPO_SERVER]) { null, "" -> DEFAULT_TEMPO_SERVER; "off" -> ""; else -> v }
    }

    suspend fun setTempoServer(url: String) {
        ds.edit { it[K.TEMPO_SERVER] = url.trim().trimEnd('/').ifEmpty { "off" } }
    }

    companion object {
        const val DEFAULT_TEMPO_SERVER = "https://quartz-12b7fb.vercel.app"
    }

    // -- per-track live sync (offset, tapped tempo), keyed by artist|title --

    suspend fun trackSync(key: String): dev.onbot.deskclock.util.TrackSync =
        dev.onbot.deskclock.util.TrackSync.decode(ds.data.first()[stringPreferencesKey("sync:$key")])

    suspend fun saveTrackSync(key: String, sync: dev.onbot.deskclock.util.TrackSync) {
        val k = stringPreferencesKey("sync:$key")
        ds.edit { if (sync.isDefault) it.remove(k) else it[k] = sync.encode() }
    }

    // -- call takeover: incoming calls take over the clock (off by default) --

    val callTakeoverFlow: Flow<Boolean> = ds.data.map { it[K.CALL_TAKEOVER] ?: false }

    suspend fun setCallTakeover(on: Boolean) {
        ds.edit { it[K.CALL_TAKEOVER] = on }
    }

    // -- notification allowlist -------------------------------------------

    val allowlistFlow: Flow<Set<String>> = ds.data.map { it[K.ALLOWLIST] ?: emptySet() }

    suspend fun allowlist(): Set<String> = allowlistFlow.first()

    suspend fun setAllowed(pkg: String, allowed: Boolean) {
        ds.edit { p ->
            val current = (p[K.ALLOWLIST] ?: emptySet()).toMutableSet()
            if (allowed) current.add(pkg) else current.remove(pkg)
            p[K.ALLOWLIST] = current
            p[K.ALLOWLIST_READY] = true
        }
    }

    suspend fun setAllowlist(pkgs: Set<String>) {
        ds.edit {
            it[K.ALLOWLIST] = pkgs
            it[K.ALLOWLIST_READY] = true
        }
    }

    /**
     * First run: turn on the apps a clock actually needs. Messaging, dialer and
     * calendar roles only. Everything else stays off until the user opts in.
     */
    suspend fun ensureDefaults() {
        val prefs = ds.data.first()
        if (prefs[K.ALLOWLIST_READY] == true) return

        val pm = appContext.packageManager
        val wanted = linkedSetOf<String>()

        // System dialer/SMS apps often have no launcher activity. RoleManager's
        // getRoleHolders() is a hidden SystemApi, so resolve the intents instead.
        wanted.addAll(defaultTelephonyApps(pm))

        // Common messaging apps, only if actually installed.
        val candidates = listOf(
            "com.google.android.apps.messaging",
            "com.android.mms",
            "com.whatsapp",
            "com.whatsapp.w4b",
            "org.telegram.messenger",
            "org.thoughtcrime.securesms",
            "com.discord",
            "com.google.android.gm",
            "com.google.android.calendar",
        )
        candidates.forEach { pkg ->
            runCatching {
                pm.getPackageInfo(pkg, 0)
                wanted.add(pkg)
            }
        }

        ds.edit {
            it[K.ALLOWLIST] = wanted
            it[K.ALLOWLIST_READY] = true
        }
    }
}

data class InstalledApp(
    val packageName: String,
    val label: String,
)

/** Launchable apps plus dialer/SMS/calendar role holders, sorted by label. */
fun loadInstalledApps(context: Context): List<InstalledApp> {
    val pm = context.packageManager
    val out = LinkedHashMap<String, InstalledApp>()

    fun add(pkg: String) {
        if (out.containsKey(pkg)) return
        val label = runCatching {
            val ai = pm.getApplicationInfo(pkg, 0)
            pm.getApplicationLabel(ai).toString()
        }.getOrDefault(pkg)
        out[pkg] = InstalledApp(pkg, label)
    }

    runCatching {
        val intent = android.content.Intent(android.content.Intent.ACTION_MAIN)
            .addCategory(android.content.Intent.CATEGORY_LAUNCHER)
        pm.queryIntentActivities(intent, 0).forEach { add(it.activityInfo.packageName) }
    }

    defaultTelephonyApps(pm).forEach { add(it) }
    // Apps seen posting notifications (incl. ones with no launcher icon).
    dev.onbot.deskclock.net.BridgeState.notifiers.value.forEach { pkg ->
        runCatching { pm.getApplicationInfo(pkg, 0) }.onSuccess { add(pkg) }
    }

    return out.values.sortedBy { it.label.lowercase() }
}

/** Dialer + SMS apps, resolved through public intents (no hidden APIs). */
private fun defaultTelephonyApps(pm: PackageManager): Set<String> {
    val out = linkedSetOf<String>()
    listOf(
        Intent(Intent.ACTION_DIAL, Uri.parse("tel:")),
        Intent(Intent.ACTION_SENDTO, Uri.parse("smsto:")),
    ).forEach { intent ->
        runCatching {
            pm.queryIntentActivities(intent, 0).forEach { out.add(it.activityInfo.packageName) }
        }
    }
    return out
}

fun appLabel(context: Context, pkg: String): String = runCatching {
    val pm = context.packageManager
    val ai = pm.getApplicationInfo(pkg, 0)
    pm.getApplicationLabel(ai).toString()
}.getOrDefault(pkg)
