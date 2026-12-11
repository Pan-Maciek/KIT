class Pair<A, B>(val first: A, val second: B) {
    operator fun equals(other: Pair<A, B>): Boolean = first == other.first && second == other.second

    override fun hashCode(): Int = hashOf(first) * 31 + hashOf(second)
}
