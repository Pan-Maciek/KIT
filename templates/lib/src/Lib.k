package {{package}}

// Half-open intervals let adjacent bookings share a boundary.
struct Booking(val start: Int, val end: Int) {
    operator fun contains(hour: Int): Boolean = start <= hour < end

    fun overlap(other: Booking): Booking? {
        val first = if (start > other.start) start else other.start
        val last = if (end < other.end) end else other.end
        return if (first < last) Booking(first, last) else null
    }
}
