package dev.onbot.deskclock.util

import android.content.Context
import java.io.File
import java.io.PrintWriter
import java.io.StringWriter
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * Local crash notes, nothing leaves the phone: the last uncaught crash
 * (installed by DeskClockApp) and recent caught failures from background work,
 * shown in Diagnostics with a Copy button so a user can paste them into an issue.
 */
object CrashLog {
    private const val CRASH = "last_crash.txt"
    private const val NOTES = "notes.txt"
    private const val NOTES_MAX = 16 * 1024

    fun install(context: Context) {
        val app = context.applicationContext
        val previous = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { t, e ->
            runCatching { File(app.filesDir, CRASH).writeText(header("crash in ${t.name}") + trace(e)) }
            previous?.uncaughtException(t, e)
        }
    }

    /** A caught failure worth knowing about (kept short, newest last). */
    fun note(context: Context, what: String, e: Throwable) {
        runCatching {
            val f = File(context.applicationContext.filesDir, NOTES)
            val text = (if (f.exists()) f.readText() else "") + header(what) + (e.message ?: e::class.java.name) + "\n"
            f.writeText(text.takeLast(NOTES_MAX))
        }
    }

    fun lastCrash(context: Context): String? =
        File(context.filesDir, CRASH).takeIf { it.exists() }?.readText()

    fun notes(context: Context): String? =
        File(context.filesDir, NOTES).takeIf { it.exists() }?.readText()

    fun clear(context: Context) {
        File(context.filesDir, CRASH).delete()
        File(context.filesDir, NOTES).delete()
    }

    private fun header(what: String) =
        "--- ${SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(Date())} $what\n"

    private fun trace(e: Throwable) = StringWriter().also { e.printStackTrace(PrintWriter(it)) }.toString()
}
