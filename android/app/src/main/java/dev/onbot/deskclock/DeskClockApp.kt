package dev.onbot.deskclock

import android.app.Application
import dev.onbot.deskclock.data.SettingsStore
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch

class DeskClockApp : Application() {

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)

    override fun onCreate() {
        super.onCreate()
        dev.onbot.deskclock.util.CrashLog.install(this)
        val settings = SettingsStore(this)
        scope.launch {
            runCatching { settings.ensureDefaults() }
        }
    }
}
