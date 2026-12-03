package dev.onbot.deskclock.util

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.RectF
import android.net.Uri
import com.caverock.androidsvg.PreserveAspectRatio
import com.caverock.androidsvg.SVG

/**
 * A boot logo for the clock from an SVG or a bitmap: drawn into a [SIDE]
 * square, turned into a one-colour mask (the clock tints it with the boot text
 * colour), cropped to the ink and packed as RLE4 (firmware feeds/textimg.h).
 */
object LogoMask {
    const val SIDE = 96

    class Result(val body: ByteArray, val preview: Bitmap)

    fun fromUri(context: Context, uri: Uri): Result {
        val cr = context.contentResolver
        val type = cr.getType(uri).orEmpty()
        val isSvg = type.contains("svg") || uri.toString().lowercase().endsWith(".svg")
        val bmp = Bitmap.createBitmap(SIDE, SIDE, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bmp)
        if (isSvg) {
            val svg = cr.openInputStream(uri)!!.use { SVG.getFromInputStream(it) }
            svg.documentPreserveAspectRatio = PreserveAspectRatio.LETTERBOX
            svg.renderToCanvas(canvas, RectF(0f, 0f, SIDE.toFloat(), SIDE.toFloat()))
        } else {
            val src = cr.openInputStream(uri)!!.use { BitmapFactory.decodeStream(it) }
                ?: error("not an image")
            val k = minOf(SIDE.toFloat() / src.width, SIDE.toFloat() / src.height)
            val w = (src.width * k).toInt().coerceAtLeast(1)
            val h = (src.height * k).toInt().coerceAtLeast(1)
            val scaled = Bitmap.createScaledBitmap(src, w, h, true)
            canvas.drawBitmap(scaled, ((SIDE - w) / 2).toFloat(), ((SIDE - h) / 2).toFloat(), null)
        }
        val px = IntArray(SIDE * SIDE)
        bmp.getPixels(px, 0, SIDE, 0, 0, SIDE, SIDE)
        val mask = toMask(px)
        // crop to the ink
        var x0 = SIDE; var y0 = SIDE; var x1 = -1; var y1 = -1
        for (y in 0 until SIDE) for (x in 0 until SIDE) {
            if ((mask[y * SIDE + x].toInt() and 0xFF) > 8) {
                if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y
            }
        }
        require(x1 >= 0) { "the image is empty" }
        val w = x1 - x0 + 1; val h = y1 - y0 + 1
        val crop = ByteArray(w * h) { i -> mask[(y0 + i / w) * SIDE + x0 + i % w] }
        val preview = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        preview.setPixels(IntArray(w * h) { i -> (crop[i].toInt() and 0xFF) shl 24 or 0xFFFFFF }, 0, w, 0, 0, w, h)
        return Result(Rle4.pack(crop, w, h), preview)
    }

    /** Alpha when the image has transparency; else ink by brightness, dark
     *  ink on a light background or light ink on a dark one. */
    fun toMask(argb: IntArray): ByteArray {
        val transparent = argb.any { (it ushr 24) < 250 }
        if (transparent) return ByteArray(argb.size) { (argb[it] ushr 24).toByte() }
        val lum = IntArray(argb.size) {
            val c = argb[it]
            (((c shr 16) and 0xFF) * 77 + ((c shr 8) and 0xFF) * 150 + (c and 0xFF) * 29) shr 8
        }
        val darkInk = lum.average() > 128
        return ByteArray(argb.size) { (if (darkInk) 255 - lum[it] else lum[it]).toByte() }
    }
}
