package dev.onbot.deskclock.net

import dev.onbot.deskclock.data.LedState
import dev.onbot.deskclock.data.PICTURE_DEFAULTS
import dev.onbot.deskclock.data.Status
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class SyncBodyTest {
    @Test fun mediaSyncSendsOnlyGivenKeys() {
        assertEquals("""{"offset_ms":-120}""", mediaSyncBody(-120, null, null))
        assertEquals("""{"bpm":118.5,"phase_ms":34250}""", mediaSyncBody(null, 118.5, 34_250))
        assertEquals("""{"offset_ms":10000,"bpm":0}""", mediaSyncBody(50_000, 300.0, null))
        assertEquals("""{"bpm":0}""", mediaSyncBody(null, 0.0, null))
    }

    @Test fun pictureResetHasAllKeys() {
        val body = configPatchBody(PICTURE_DEFAULTS)
        listOf("lcd_exposure\":0", "lcd_contrast\":0", "lcd_gamma\":100", "lcd_highlights\":0",
            "lcd_shadows\":0", "lcd_warmth\":0", "lcd_tint\":0", "lcd_vibrance\":0",
            "lcd_sat\":100", "lcd_sharpen\":0").forEach { assertTrue(it, body.contains("\"$it")) }
        assertEquals(10, PICTURE_DEFAULTS.size)
    }

    @Test fun decodesLedStateAndSongOffset() {
        val st = Api.json.decodeFromString(LedState.serializer(),
            """{"mode":"song","palette":"default","effective_palette":"warm","preview":false,"quiet":true,"ma":182.5,
               "px":[[255,0,0],[0,255,0],[0,0,255],[1,2,3],[0,0,0],[9,9,9],[255,255,255]]}""")
        assertEquals(7, st.px.size)
        assertEquals(listOf(0, 0, 255), st.px[2])
        assertEquals("warm", st.effectivePalette)
        val s = Api.json.decodeFromString(Status.serializer(),
            """{"song":{"map":true,"sections":4,"lines":30,"bpm":118.5,"offset_ms":-120}}""")
        assertEquals(-120, s.song!!.offsetMs)
        assertEquals(118.5, s.song!!.bpm, 0.0)
    }
}
