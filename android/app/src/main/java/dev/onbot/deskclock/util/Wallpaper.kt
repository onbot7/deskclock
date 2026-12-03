package dev.onbot.deskclock.util

import android.content.ContentResolver
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Matrix
import android.media.ExifInterface
import android.net.Uri
import java.io.ByteArrayOutputStream

/**
 * Turns a full-resolution gallery photo into what the firmware stores: exact
 * 240x320 RGB565 pixels (Stucki-dithered here, see Dither.kt, so 16-bit colour does
 * not band on skies and gradients, and there are no JPEG artefacts) plus a
 * tiny preview JPEG for the picker. All heavy work happens on the phone.
 */
object WallpaperEncoder {
    const val WIDTH = 240
    const val HEIGHT = 320

    /** Pair of (153,600 B RGB565 little-endian pixels, preview JPEG).
     * Call off the main thread. */
    fun prepare(resolver: ContentResolver, uri: Uri): Pair<ByteArray, ByteArray> {
        val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        resolver.openInputStream(uri).use { input ->
            BitmapFactory.decodeStream(input, null, bounds)
        }
        val boundsW = bounds.outWidth
        val boundsH = bounds.outHeight
        if (boundsW <= 0 || boundsH <= 0) {
            error("Cannot read this image")
        }

        // Decode at roughly 2x the panel size, then sample down. Keeps peak
        // bitmap memory bounded even for a 48 MP camera photo.
        val sample = maxOf(1, minOf(boundsW / (WIDTH * 2), boundsH / (HEIGHT * 2)))
        val opts = BitmapFactory.Options().apply { inSampleSize = sample }
        var bitmap = resolver.openInputStream(uri).use { input ->
            BitmapFactory.decodeStream(input, null, opts)
        } ?: error("Cannot decode this image")
        bitmap = rotateToUp(bitmap, resolver, uri)

        val target = WIDTH.toFloat() / HEIGHT
        val source = bitmap.width.toFloat() / bitmap.height
        val cropW: Int
        val cropH: Int
        if (source > target) {
            cropH = bitmap.height
            cropW = (cropH * target).toInt().coerceAtLeast(1)
        } else {
            cropW = bitmap.width
            cropH = (cropW / target).toInt().coerceAtLeast(1)
        }
        val x = (bitmap.width - cropW) / 2
        val y = (bitmap.height - cropH) / 2
        var cur = Bitmap.createBitmap(bitmap, x, y, cropW, cropH)
        if (cur !== bitmap) bitmap.recycle()
        // Halve with bilinear filtering until within 2x, then one final step:
        // a single big bilinear jump aliases fine detail (hair, foliage, text).
        while (cur.width >= WIDTH * 2 && cur.height >= HEIGHT * 2) {
            val half = Bitmap.createScaledBitmap(cur, cur.width / 2, cur.height / 2, true)
            if (half !== cur) cur.recycle()
            cur = half
        }
        val scaled = Bitmap.createScaledBitmap(cur, WIDTH, HEIGHT, true)
        if (scaled !== cur) cur.recycle()

        val pixels = ditherRgb565(scaled)
        val preview = compressScaled(scaled, 64, 85, 60)
        scaled.recycle()
        return pixels to preview
    }

    /** RGB565 little-endian via [Dither] (serpentine Stucki, damped). */
    fun ditherRgb565(bmp: Bitmap): ByteArray {
        val w = bmp.width
        val h = bmp.height
        val argb = IntArray(w * h)
        bmp.getPixels(argb, 0, w, 0, 0, w, h)
        return Dither.rgb565(argb, w, h)
    }

    @Suppress("DEPRECATION")
    private fun rotateToUp(bitmap: Bitmap, resolver: ContentResolver, uri: Uri): Bitmap {
        return try {
            val orientation = resolver.openInputStream(uri)?.use { stream: java.io.InputStream ->
                ExifInterface(stream).getAttributeInt(
                    ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL,
                )
            } ?: ExifInterface.ORIENTATION_NORMAL
            val degrees = when (orientation) {
                ExifInterface.ORIENTATION_ROTATE_90 -> 90f
                ExifInterface.ORIENTATION_ROTATE_180 -> 180f
                ExifInterface.ORIENTATION_ROTATE_270 -> 270f
                else -> return bitmap
            }
            val rotated = Bitmap.createBitmap(
                bitmap, 0, 0, bitmap.width, bitmap.height,
                Matrix().apply { postRotate(degrees) }, true,
            )
            bitmap.recycle()
            rotated
        } catch (_: Exception) {
            bitmap
        }
    }

    private fun compress(bitmap: Bitmap, quality: Int): ByteArray {
        val out = ByteArrayOutputStream()
        bitmap.compress(Bitmap.CompressFormat.JPEG, quality, out)
        return out.toByteArray()
    }

    private fun compressScaled(
        bitmap: Bitmap, width: Int, height: Int, quality: Int,
    ): ByteArray {
        val small = Bitmap.createScaledBitmap(bitmap, width, height, true)
        val out = ByteArrayOutputStream()
        small.compress(Bitmap.CompressFormat.JPEG, quality, out)
        small.recycle()
        return out.toByteArray()
    }
}
