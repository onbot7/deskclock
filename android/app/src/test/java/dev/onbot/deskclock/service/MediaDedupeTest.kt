package dev.onbot.deskclock.service

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class MediaDedupeTest {
    private val k = mediaKey("t|a|b", 200_000, true, 1f)

    @Test fun keyIgnoresPositionButTracksStateAndRate() {
        assertEquals(k, mediaKey("t|a|b", 200_000, true, 1f))
        assertNotEquals(k, mediaKey("t|a|b", 200_000, false, 1f))
        assertNotEquals(k, mediaKey("t|a|b", 200_000, true, 1.5f))
        assertNotEquals(k, mediaKey("u|a|b", 200_000, true, 1f))
    }

    @Test fun heartbeatGoesOutWhilePlayingEvenWithSameKey() {
        assertTrue(shouldSendMedia(force = false, heartbeat = true, playing = true, key = k, lastKey = k))
        assertFalse(shouldSendMedia(force = false, heartbeat = true, playing = false, key = k, lastKey = k))
    }

    @Test fun callbacksDedupeOnKey() {
        assertFalse(shouldSendMedia(force = false, heartbeat = false, playing = true, key = k, lastKey = k))
        assertTrue(shouldSendMedia(force = false, heartbeat = false, playing = false, key = "x", lastKey = k))
        assertTrue(shouldSendMedia(force = true, heartbeat = false, playing = false, key = k, lastKey = k))
    }
}
