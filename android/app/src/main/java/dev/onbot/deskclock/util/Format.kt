package dev.onbot.deskclock.util

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import java.io.ByteArrayOutputStream
import java.security.MessageDigest

/** Firmware shows art as a sharp 200x200 sleeve decoded straight into flash
 * (ART_DIM). Centre-crop to a square and send exactly 200 px: baseline JPEG
 * (Bitmap.compress never writes progressive), 4:2:0, which TJPGD decodes. */
const val ART_SIDE = 200

fun encodeArt(bitmap: Bitmap, side: Int = ART_SIDE, quality: Int = 90): ByteArray {
    val edge = minOf(bitmap.width, bitmap.height)
    val cropped = if (bitmap.width == bitmap.height) bitmap
    else Bitmap.createBitmap(bitmap, (bitmap.width - edge) / 2, (bitmap.height - edge) / 2, edge, edge)
    val scaled = if (edge == side) cropped
    else Bitmap.createScaledBitmap(cropped, side, side, true)
    val out = ByteArrayOutputStream()
    scaled.compress(Bitmap.CompressFormat.JPEG, quality, out)
    if (scaled !== cropped && scaled !== bitmap) scaled.recycle()
    if (cropped !== bitmap) cropped.recycle()
    return out.toByteArray()
}

/**
 * Cover for the clock as raw RGB565: "R565", u16 LE width, u16 LE height,
 * then Stucki-dithered pixels. The clock copies it straight into flash and
 * shows it 1:1, so there are no JPEG artefacts and no scaling.
 */
const val ART_RAW_SIDE = 192

fun encodeArtRaw(bitmap: Bitmap, side: Int = ART_RAW_SIDE): ByteArray {
    val edge = minOf(bitmap.width, bitmap.height)
    val cropped = if (bitmap.width == bitmap.height) bitmap
    else Bitmap.createBitmap(bitmap, (bitmap.width - edge) / 2, (bitmap.height - edge) / 2, edge, edge)
    var cur = cropped
    // halve with filtering until within 2x, then one last step (less aliasing)
    while (cur.width >= side * 2) {
        val half = Bitmap.createScaledBitmap(cur, cur.width / 2, cur.height / 2, true)
        if (cur !== bitmap) cur.recycle()
        cur = half
    }
    val scaled = if (cur.width == side) cur else Bitmap.createScaledBitmap(cur, side, side, true)
    if (scaled !== cur && cur !== bitmap) cur.recycle()
    val px = IntArray(side * side)
    scaled.getPixels(px, 0, side, 0, 0, side, side)
    if (scaled !== bitmap) scaled.recycle()
    val pixels = Dither.rgb565(px, side, side)
    val out = ByteArray(8 + pixels.size)
    "R565".toByteArray().copyInto(out)
    out[4] = (side and 0xFF).toByte(); out[5] = (side shr 8).toByte()
    out[6] = (side and 0xFF).toByte(); out[7] = (side shr 8).toByte()
    pixels.copyInto(out, 8)
    return out
}

fun sha256Hex(bytes: ByteArray): String =
    MessageDigest.getInstance("SHA-256").digest(bytes).joinToString("") { "%02x".format(it) }

fun decodeArt(bytes: ByteArray): Bitmap? =
    BitmapFactory.decodeByteArray(bytes, 0, bytes.size)

fun sha256Short(bytes: ByteArray, bytesOf: Int = 8): String {
    val digest = MessageDigest.getInstance("SHA-256").digest(bytes)
    val sb = StringBuilder(bytesOf * 2)
    for (i in 0 until bytesOf) {
        sb.append("%02x".format(digest[i]))
    }
    return sb.toString()
}

fun formatUptime(seconds: Long): String {
    if (seconds <= 0) return "-"
    val d = seconds / 86_400
    val h = (seconds % 86_400) / 3_600
    val m = (seconds % 3_600) / 60
    return when {
        d > 0 -> "${d}d ${h}h"
        h > 0 -> "${h}h ${m}m"
        else -> "${m}m"
    }
}

/** "just now" / "4 m" / "2 h" / "-" for an epoch-millis timestamp. */
fun relativeTime(epochMillis: Long?, now: Long = System.currentTimeMillis()): String {
    if (epochMillis == null || epochMillis <= 0L) return "-"
    val delta = (now - epochMillis).coerceAtLeast(0L) / 1000
    return when {
        delta < 5 -> "just now"
        delta < 60 -> "$delta s"
        delta < 3_600 -> "${delta / 60} m"
        delta < 86_400 -> "${delta / 3_600} h"
        else -> "${delta / 86_400} d"
    }
}

fun formatDuration(ms: Long): String {
    if (ms <= 0) return "0:00"
    val total = ms / 1000
    val m = total / 60
    val s = total % 60
    return "%d:%02d".format(m, s)
}
