package dev.onbot.deskclock.data

import org.junit.Assert.assertEquals
import org.junit.Test

class QuakeLabelTest {
    @Test fun nearQuakeShowsDistance() {
        assertEquals("120 km\nNear Town", quakeLabel(120, "Near Town"))
        assertEquals("500 km\nEdge", quakeLabel(500, "Edge"))
    }

    @Test fun farQuakeHidesDistance() {
        assertEquals("Far Away Island", quakeLabel(501, "Far Away Island"))
        assertEquals("Far Away Island", QuakeInfo(distanceKm = 11091, place = "Far Away Island").label())
    }
}
