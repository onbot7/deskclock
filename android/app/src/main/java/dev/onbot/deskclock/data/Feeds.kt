package dev.onbot.deskclock.data

import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable

// Shapes of the clock's feed endpoints (firmware main/feeds/ headers).

@Serializable
data class StockAlert(val above: Double? = null, val below: Double? = null)

/** One app-built card (slides 9-12): "message" or "stocks". */
@Serializable
data class Card(
    val enabled: Boolean = true,
    val type: String = "message",
    val title: String = "note",
    val days: Int = 127,                 // bit0 = Monday .. bit6 = Sunday
    val from: Int = 0,                   // shown when from <= hour < to; equal = all day
    val to: Int = 0,
    val dwell: Int = 8,
    val led: String = "",
    val color: Int = -1,                 // -1 = wallpaper, else 0xRRGGBB background
    // message
    val text: String = "",
    val footer: String = "",
    val size: String = "large",          // small | medium | large
    val align: String = "left",          // left | center
    val icon: String = "",
    val received: Long = 0,
    // stocks
    val symbols: List<String> = emptyList(),
    val redgreen: Boolean = true,
    val refresh: Int = 5,                // minutes, read by the apps
    val alerts: Map<String, StockAlert> = emptyMap(),
)

@Serializable
data class CardsBody(val cards: List<Card>, val popup: Int? = null)

@Serializable
data class StockQuote(
    val sym: String,
    val name: String = "",
    val cur: String = "",
    val price: Double,
    val prev: Double,
    val ts: Long = 0,
    val pts: List<Double> = emptyList(),
)

@Serializable
data class QuotesBody(val quotes: List<StockQuote>)

@Serializable
data class Pomodoro(
    val phase: String = "idle",          // idle | work | break | long_break
    @SerialName("remaining_s") val remainingS: Int = 0,
    val round: Int = 0,
    val rounds: Int = 4,
    val paused: Boolean = false,
    val label: String = "",
    @SerialName("work_min") val workMin: Int = 25,
    @SerialName("break_min") val breakMin: Int = 5,
    @SerialName("long_min") val longMin: Int = 15,
)
