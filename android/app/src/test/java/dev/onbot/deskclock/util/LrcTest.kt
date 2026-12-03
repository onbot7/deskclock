package dev.onbot.deskclock.util

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class LrcTest {
    private val sample = """
        [ar:YOASOBI]
        [00:12.50] 沈むように溶けてゆくように
        [00:18.00]二人だけの空が広がる夜に
        [00:18.00]
        [01:02.3] Третья строка
        [00:05.120]first
    """.trimIndent()

    @Test fun parsesAndSortsTimedLines() {
        val l = Lrc.parse(sample)
        assertEquals(listOf(5120L, 12500L, 18000L, 62300L), l.map { it.timeMs })
        assertEquals("沈むように溶けてゆくように", l[1].text)
        assertEquals("Третья строка", l[3].text)
    }

    @Test fun emptyLinesAtTheSameTimeAreDropped() {
        assertTrue(Lrc.parse(sample).none { it.text.isBlank() })
    }

    @Test fun currentLineFollowsPosition() {
        val l = Lrc.parse(sample)
        assertEquals(-1, Lrc.indexAt(l, 1000))
        assertEquals(0, Lrc.indexAt(l, 5120))
        assertEquals(1, Lrc.indexAt(l, 17999))
        assertEquals(3, Lrc.indexAt(l, 999_999))
    }

    @Test fun plainTextHasNoTimedLines() {
        assertTrue(Lrc.parse("just words\nno tags").isEmpty())
        assertNull(Lrc.parse("").firstOrNull())
    }
}
