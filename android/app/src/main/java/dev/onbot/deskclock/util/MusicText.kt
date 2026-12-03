package dev.onbot.deskclock.util

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Typeface
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import android.text.TextUtils
import androidx.core.content.res.ResourcesCompat
import dev.onbot.deskclock.R

/**
 * Draws a line of text for the clock's music slide (title, artist, lyrics)
 * and packs it as 4-bit alpha (see [A4]). The phone's text stack does the
 * work: Selawik for Latin to match the clock, and Android's own per-glyph
 * fallback (Noto) for Japanese, Cyrillic, accents, emoji and everything else,
 * which the clock's flash could never hold.
 */
class MusicText(context: Context) {
    private val regular: Typeface = ResourcesCompat.getFont(context, R.font.selawik_regular) ?: Typeface.DEFAULT
    private val semibold: Typeface = ResourcesCompat.getFont(context, R.font.selawik_semibold) ?: Typeface.DEFAULT_BOLD

    /** True if [text] at [sizePx] wraps into a [w]x[h] box without cutting. */
    fun fits(text: String, sizePx: Float, w: Int, h: Int): Boolean {
        val paint = TextPaint(TextPaint.ANTI_ALIAS_FLAG).apply { textSize = sizePx; typeface = regular }
        val layout = StaticLayout.Builder.obtain(text, 0, text.length, paint, w).setIncludePad(false).build()
        return layout.height <= h
    }

    /** Text in a [w]x[h] box, left-aligned, up to [maxLines] lines with "…".
     *  The image is cropped to the text's own width (the clock pins it to the
     *  box's left edge), and with [tight] also to its height (the clock
     *  centres it): a one-line lyric is ~2 KB instead of a full 12 KB box,
     *  which the clock's ~40 KB of free RAM needs. */
    fun render(text: String, sizePx: Float, w: Int, h: Int, maxLines: Int = 1, bold: Boolean = false,
               tight: Boolean = false): ByteArray {
        val paint = TextPaint(TextPaint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            textSize = sizePx
            typeface = if (bold) semibold else regular
        }
        val layout = StaticLayout.Builder.obtain(text, 0, text.length, paint, w)
            .setAlignment(Layout.Alignment.ALIGN_NORMAL)
            .setMaxLines(maxLines)
            .setEllipsize(TextUtils.TruncateAt.END)
            .setIncludePad(false)
            .build()
        val outW = cropWidth(layout, w)
        val outH = if (tight) layout.height.coerceIn(1, h) else h
        val bmp = Bitmap.createBitmap(outW, outH, Bitmap.Config.ALPHA_8)
        val canvas = Canvas(bmp)
        // vertically centred in the box (tight: the box is the text)
        canvas.translate(0f, ((outH - layout.height) / 2f).coerceAtLeast(0f))
        layout.draw(canvas)
        val alpha = ByteArray(outW * outH)
        bmp.copyPixelsToBuffer(java.nio.ByteBuffer.wrap(alpha))
        bmp.recycle()
        return Rle4.pack(alpha, outW, outH)
    }

    /** One line at its full width (up to [MAX_LINE_W]), never cut: the clock
     *  scrolls lines wider than their box (marquee). */
    fun line(text: String, sizePx: Float, h: Int, bold: Boolean = false): ByteArray {
        val paint = TextPaint(TextPaint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            textSize = sizePx
            typeface = if (bold) semibold else regular
        }
        val w = (kotlin.math.ceil(paint.measureText(text)).toInt() + 2).coerceIn(1, MAX_LINE_W)
        val bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ALPHA_8)
        val fm = paint.fontMetrics
        val baseline = (h - (fm.descent - fm.ascent)) / 2f - fm.ascent
        Canvas(bmp).drawText(text, 0f, baseline, paint)
        val alpha = ByteArray(w * h)
        bmp.copyPixelsToBuffer(java.nio.ByteBuffer.wrap(alpha))
        bmp.recycle()
        return Rle4.pack(alpha, w, h)
    }

    private fun cropWidth(layout: StaticLayout, w: Int): Int {
        var right = 0f
        for (i in 0 until layout.lineCount) right = maxOf(right, layout.getLineRight(i))
        // a couple of px for antialiasing and italic overhang
        return (kotlin.math.ceil(right).toInt() + 2).coerceIn(1, w)
    }

    companion object {
        // Boxes the firmware lays out (ui/screen_media.c)
        const val W = 216
        /** firmware feeds/textimg.h TEXT_LINE_MAX_W */
        const val MAX_LINE_W = 1024
        fun title(t: MusicText, s: String) = t.line(s, 21f, 28)
        fun artist(t: MusicText, s: String) = t.line(s, 16f, 22)
        /** Whole lyric line in the 216x112 box: the largest size that fits
         *  without cutting (22, 19, 16, 14 px), "..." only as a last resort. */
        fun lyric(t: MusicText, s: String): ByteArray {
            for (size in floatArrayOf(22f, 19f, 16f, 14f)) {
                if (t.fits(s, size, W, 112)) return t.render(s, size, W, 112, maxLines = 8, tight = true)
            }
            return t.render(s, 14f, W, 112, maxLines = 7, tight = true)
        }
        fun next(t: MusicText, s: String) = t.render(s, 15f, W, 24)
    }
}
