package dev.onbot.deskclock.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class MarketsTest {
    private fun res(name: String) = javaClass.classLoader!!.getResource(name)!!.readText()

    @Test fun parsesYahooChart() {
        val q = Markets.parseChart(res("aapl.json"))!!
        assertEquals("AAPL", q.sym)
        assertEquals("USD", q.cur)
        assertTrue(q.price > 0 && q.prev > 0)
        assertTrue(q.pts.isNotEmpty() && q.pts.none { it.isNaN() })   // nulls dropped
    }

    @Test fun nullsInClosesAreDropped() {
        val js = """{"chart":{"result":[{"meta":{"symbol":"X","currency":"USD","regularMarketPrice":2.5,
            "chartPreviousClose":2.0,"regularMarketTime":1},"indicators":{"quote":[{"close":[1.0,null,3.0]}]}}]}}"""
        assertEquals(listOf(1.0, 3.0), Markets.parseChart(js)!!.pts)
    }

    @Test fun missingResultIsNull() {
        assertNull(Markets.parseChart("""{"chart":{"result":null,"error":{"code":"Not Found"}}}"""))
        assertNull(Markets.parseChart("not json"))
    }

    @Test fun searchFiltersByCountry() {
        val js = res("search_reliance.json")
        val india = Markets.filterSearch(js, Markets.Country.INDIA)
        assertTrue(india.isNotEmpty() && india.all { it.symbol.endsWith(".NS") || it.symbol.endsWith(".BO") })
        val us = Markets.filterSearch("""{"quotes":[{"symbol":"AAPL","shortname":"Apple","quoteType":"EQUITY"},
            {"symbol":"VOD.L","shortname":"Vodafone","quoteType":"EQUITY"},{"symbol":"^GSPC","shortname":"S&P 500","quoteType":"INDEX"}]}""",
            Markets.Country.US)
        assertEquals(listOf("AAPL", "^GSPC"), us.map { it.symbol })
    }

    /** The clock keeps 32 points (firmware feeds/stocks.c): send no more. */
    @Test fun thinKeepsEveryKthPointFromTheFirst() {
        val t = Markets.thin((0 until 96).map { it.toDouble() })
        assertEquals(32, t.size)
        assertEquals(0.0, t.first(), 0.0)
        assertEquals(93.0, t.last(), 0.0)
        val short = listOf(1.0, 2.0, 3.0)
        assertEquals(short, Markets.thin(short))
    }
}
