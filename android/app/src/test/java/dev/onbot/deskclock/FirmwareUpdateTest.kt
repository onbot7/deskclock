package dev.onbot.deskclock

import dev.onbot.deskclock.net.FirmwareUpdate
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test

class FirmwareUpdateTest {
    @Test fun versions() {
        assertTrue(FirmwareUpdate.newer("2.1.1", "2.1.0"))
        assertTrue(FirmwareUpdate.newer("2.10.0", "2.9.9"))
        assertTrue(FirmwareUpdate.newer("v3", "2.9"))
        assertFalse(FirmwareUpdate.newer("2.1.0", "2.1.0"))
        assertFalse(FirmwareUpdate.newer("2.1.0", "2.1.0-4-gabc1234"))
        assertFalse(FirmwareUpdate.newer("2.0.9", "2.1"))
    }

    private fun image(project: String, version: String, size: Int = 200_000): ByteArray {
        val b = ByteArray(size)
        b[0] = 0xE9.toByte()
        val magic = 0xABCD5432L
        for (i in 0..3) b[0x20 + i] = ((magic shr (8 * i)) and 0xff).toByte()
        version.toByteArray().copyInto(b, 0x20 + 16)
        project.toByteArray().copyInto(b, 0x20 + 48)
        return b
    }

    @Test fun acceptsClockImage() {
        assertEquals("2.1.1", FirmwareUpdate.check(image("deskclock", "2.1.1")).version)
    }

    @Test fun rejectsOthers() {
        for (bad in listOf(image("updater", "2.1.1"), image("deskclock", "2.1.1", 1000), ByteArray(200_000))) {
            try {
                FirmwareUpdate.check(bad); fail("accepted a bad image")
            } catch (_: IllegalArgumentException) {
            }
        }
    }
}
