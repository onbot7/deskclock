package dev.onbot.deskclock.util

import android.content.ContentResolver
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri

/**
 * PixelForge, the 7-pixel version: turns a pasted or picked image into the
 * byte payload the firmware's /led/pixels endpoint expects:
 *   [count=7][R,G,B] x 7
 * The centre row of a square crop is used — the ring is a single row of pixels.
 */
object PixelForge {
    private const val COUNT = 7

    fun strip(resolver: ContentResolver, uri: Uri): ByteArray {
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        resolver.openInputStream(uri).use { BitmapFactory.decodeStream(it, null, bounds) }
        val sample = maxOf(1, minOf(bounds.outWidth / 128, bounds.outHeight / 128))
        val opts = BitmapFactory.Options().apply { inSampleSize = sample }
        val bitmap = resolver.openInputStream(uri).use { BitmapFactory.decodeStream(it, null, opts) }
            ?: error("Cannot decode this image")

        val side = minOf(bitmap.width, bitmap.height)
        val x = (bitmap.width - side) / 2
        val y = (bitmap.height - side) / 2
        val square = Bitmap.createBitmap(bitmap, x, y, side, side)
        val small = Bitmap.createScaledBitmap(square, COUNT, COUNT, true)
        if (small !== square) square.recycle()
        if (bitmap !== small) bitmap.recycle()

        val out = ByteArray(1 + COUNT * 3)
        out[0] = COUNT.toByte()
        val row = small.height / 2
        val pixels = IntArray(COUNT)
        small.getPixels(pixels, 0, COUNT, 0, row, COUNT, 1)
        for (i in 0 until COUNT) {
            out[1 + i * 3] = ((pixels[i] shr 16) and 0xff).toByte()
            out[2 + i * 3] = ((pixels[i] shr 8) and 0xff).toByte()
            out[3 + i * 3] = (pixels[i] and 0xff).toByte()
        }
        small.recycle()
        return out
    }
}
