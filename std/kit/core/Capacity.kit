package kit.core

// Called only when the current allocation is full or too small for a bulk append.
// Grow geometrically, including from zero, without overflowing the signed array length.
internal fun grownCapacity(capacity: Int, size: Int, extra: Int): Int {
    check(extra <= 2147483647 - size, "array capacity exceeded")
    val needed = size + extra
    val doubled = if (capacity > 1073741823) 2147483647 else capacity * 2
    return if (needed > doubled) needed else doubled
}
