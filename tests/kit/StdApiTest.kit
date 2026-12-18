import kit.collection.*
import kit.core.*
import kit.io.*
import kit.test.*

@Test
fun listAccess() {
    val items = ArrayList<Int>()
    val view: List<Int> = items
    assertTrue(view.firstOrNull() == null && view.lastOrNull() == null, "empty list")
    assertTrue(assertThrows { view.first() } is IndexOutOfBoundsException, "first on empty list")
    items.add(4)
    items.add(7)
    assertTrue(view.isNotEmpty() && view.first() == 4 && view.lastOrNull() == 7, "list ends")
    assertTrue(view.getOrNull(-1) == null && view.getOrNull(2) == null, "absent indices")
    val nullable = ArrayList<String?>()
    nullable.add(null)
    nullable.add("last")
    assertTrue(nullable.firstOrNull() == null && nullable.getOrNull(1) == "last", "nullable values")
}

@Test
fun collectionSnapshots() {
    val m = HashMap<String, Int>()
    val s = HashSet<String>()
    assertFalse(m.isNotEmpty() || s.isNotEmpty(), "empty collections")
    m["a"] = 1
    s.add("a")
    assertTrue(m.isNotEmpty() && s.isNotEmpty(), "populated collections")
    val keys = m.keys()
    val values = s.toList()
    m.clear()
    s.clear()
    assertTrue(keys.first() == "a" && values.last() == "a", "independent snapshots")
    counterChecks()
}

private fun counterChecks() {
    val c = Counter<String>()
    assertTrue(
        c.isEmpty() && c.isNotEmpty() == false && c.size() == 0 && c.total() == 0, "empty counter"
    )
    assertThat(c["a"]).isEqualTo(0)
    assertFalse("a" in c, "missing key is absent")
    assertThat(c.remove("a")).isEqualTo(0)
    assertTrue(c.topK(3).isEmpty() && c.bottomK(3).isEmpty(), "empty rankings")

    c.add("a")
    c.add("a")
    c.add("b", 3)
    c.add("z", 0)
    assertThat(c["a"]).isEqualTo(2)
    assertThat(c["b"]).isEqualTo(3)
    assertThat(c["z"]).isEqualTo(0)
    assertFalse("z" in c, "adding zero does not insert")
    assertTrue("a" in c && c.isNotEmpty(), "present key")
    assertThat(c.size()).isEqualTo(2)
    assertThat(c.total()).isEqualTo(5)

    val compound = Counter<String>()
    compound["q"] += 2
    assertThat(compound["q"]).isEqualTo(2)
    assertThat(compound.total()).isEqualTo(2)
    c["a"] = 4
    assertThat(c["a"]).isEqualTo(4)
    assertThat(c.total()).isEqualTo(7)
    c["b"] = 0
    assertFalse("b" in c, "setting zero removes")
    assertThat(c.size()).isEqualTo(1)
    assertThat(c.total()).isEqualTo(4)
    assertTrue(assertThrows { c["x"] = -1 } is IllegalArgumentException, "negative value")
    assertTrue(assertThrows { c.add("x", -1) } is IllegalArgumentException, "negative increment")
    assertTrue(assertThrows { c.add("x", -2) } is IllegalArgumentException, "negative increment")

    val words = ArrayList<String>()
    words.add("x")
    words.add("x")
    words.add("y")
    c.addAll(words)
    assertThat(c["x"]).isEqualTo(2)
    assertThat(c["y"]).isEqualTo(1)
    val extra = Counter<String>()
    extra.add("y", 2)
    extra.add("a", 3)
    c.addAll(extra)
    assertThat(c["y"]).isEqualTo(3)
    assertThat(c["a"]).isEqualTo(7)
    assertThat(c.total()).isEqualTo(12)
    extra.addAll(extra)
    assertThat(extra["y"]).isEqualTo(4)
    assertThat(extra["a"]).isEqualTo(6)

    val freq = Counter<String>()
    freq.add("a", 1)
    freq.add("b", 4)
    freq.add("c", 2)
    freq.add("d", 5)
    freq.add("e", 3)
    val top = freq.topK(3)
    assertThat(top.size()).isEqualTo(3)
    assertThat(top[0].key).isEqualTo("d")
    assertThat(top[1].key).isEqualTo("b")
    assertThat(top[2].key).isEqualTo("e")
    val bottom = freq.bottomK(3)
    assertThat(bottom.size()).isEqualTo(3)
    assertThat(bottom[0].key).isEqualTo("a")
    assertThat(bottom[1].key).isEqualTo("c")
    assertThat(bottom[2].key).isEqualTo("e")
    assertThat(freq.topK(10).size()).isEqualTo(5)
    assertTrue(freq.topK(0).isEmpty() && freq.bottomK(-1).isEmpty(), "non-positive k")
    assertThat(freq.keys().size()).isEqualTo(5)
    assertThat(freq.entries().size()).isEqualTo(5)

    val same = Counter<String>()
    same.add("e", 3)
    same.add("a", 1)
    same.add("d", 5)
    same.add("c", 2)
    same.add("b", 4)
    assertTrue(freq == same, "counter equality ignores insertion order")
    assertThat(freq.hashCode()).isEqualTo(same.hashCode())
    same.add("a")
    assertFalse(freq == same, "different counts are unequal")
    assertThat(freq.remove("d")).isEqualTo(5)
    assertThat(freq["d"]).isEqualTo(0)
    assertThat(freq.total()).isEqualTo(10)
    freq.clear()
    assertTrue(freq.isEmpty() && freq.size() == 0 && freq.total() == 0, "cleared counter")
}

@Test
fun gridCells() {
    val grid = Grid<Int>(3, 2, 7)
    assertThat(grid.width).isEqualTo(3)
    assertThat(grid.height).isEqualTo(2)
    assertThat(grid.size()).isEqualTo(6)
    assertThat(grid[0, 0]).isEqualTo(7)
    assertThat(grid[1, 2]).isEqualTo(7)
    assertTrue(grid.inBounds(1, 2) && !grid.inBounds(2, 0) && !grid.inBounds(0, -1), "bounds")
    grid[1, 2] = 9
    assertThat(grid[1, 2]).isEqualTo(9)
    assertThat(grid[0, 2]).isEqualTo(7)
    grid.fill(4)
    assertThat(grid[0, 0]).isEqualTo(4)
    assertThat(grid[1, 2]).isEqualTo(4)
    assertTrue(assertThrows { grid[2, 0] } is IndexOutOfBoundsException, "row bounds")
    assertTrue(assertThrows { grid[0, 3] } is IndexOutOfBoundsException, "column bounds")
    assertTrue(assertThrows { grid[-1, 0] } is IndexOutOfBoundsException, "negative row")
    assertTrue(assertThrows { grid[0, -1] = 1 } is IndexOutOfBoundsException, "set bounds")
    val empty = Grid<Int>(0, 0, 0)
    assertTrue(empty.size() == 0 && !empty.inBounds(0, 0), "empty grid")
    assertTrue(assertThrows { Grid<Int>(-1, 2, 0) } is IllegalArgumentException, "width")
    assertTrue(assertThrows { Grid<Int>(2, -1, 0) } is IllegalArgumentException, "height")
}

@Test
fun stringLines() {
    assertTrue("".lines().isEmpty(), "empty string has no lines")
    assertThat("single".lines().size()).isEqualTo(1)
    val lines = "a\nb\n".lines()
    assertThat(lines.size()).isEqualTo(2)
    assertThat(lines[0]).isEqualTo("a")
    assertThat(lines[1]).isEqualTo("b")
    val mixed = "a\r\nb\rc".lines()
    assertThat(mixed.size()).isEqualTo(3)
    assertThat(mixed[0]).isEqualTo("a")
    assertThat(mixed[1]).isEqualTo("b")
    assertThat(mixed[2]).isEqualTo("c")
    val blanks = "a\n\nb\n".lines()
    assertThat(blanks.size()).isEqualTo(3)
    assertThat(blanks[1]).isEqualTo("")
    assertThat(joinToString(lines, "")).isEqualTo("ab")
}

@Test
fun stringAffixes() {
    assertThat("éé水".removePrefix("é")).isEqualTo("é水")
    assertThat("é水水".removeSuffix("水")).isEqualTo("é水")
    assertThat("a".removeSuffix("long")).isEqualTo("a")
    assertThat("abc".removePrefix("").removeSuffix("")).isEqualTo("abc")
    assertFalse("abc".removePrefix("abc").isNotEmpty(), "whole string removed")
}

@Test
fun growableBuffers() {
    val sb = StringBuilder.withCapacity(0)
    assertThat(sb.append("é").append('水').toString()).isEqualTo("é水")
    val b = ByteBuffer.withCapacity(0)
    b.put(1.toUByte())
    b.putULong(0xfedcba9876543210uL)
    val bytes = b.toImmutableArray()
    assertTrue(bytes[1].toInt() == 16 && bytes[8].toInt() == 254, "little endian")
    assertTrue(readULong(bytes, 1) == 0xfedcba9876543210uL, "64-bit round trip")
    b.clear()
    b.putAll("abc")
    assertTrue(b.size == 3 && b.byteAt(0).toInt() == 97, "reused buffer")
    assertTrue(assertThrows { readULong(bytes, 2) } is IndexOutOfBoundsException, "truncated input")
    assertTrue(
        assertThrows { ByteBuffer.withCapacity(-1) } is IllegalArgumentException, "byte capacity"
    )
    assertTrue(
        assertThrows { StringBuilder.withCapacity(-1) } is IllegalArgumentException,
        "string capacity"
    )
}

@Test
fun dequeOperations() {
    val d = ArrayDeque<Int>()
    val view: Deque<Int> = d
    assertTrue(view.isEmpty() && !view.isNotEmpty() && view.size() == 0, "empty deque")
    assertTrue(view.firstOrNull() == null && view.lastOrNull() == null, "empty ends")
    assertTrue(d.removeFirstOrNull() == null && d.removeLastOrNull() == null, "empty removes")
    assertTrue(assertThrows { view.first() } is IndexOutOfBoundsException, "first empty")
    assertTrue(assertThrows { view.last() } is IndexOutOfBoundsException, "last empty")
    assertTrue(assertThrows { d.removeFirst() } is IndexOutOfBoundsException, "remove first empty")
    assertTrue(assertThrows { d.removeLast() } is IndexOutOfBoundsException, "remove last empty")
    assertTrue(
        assertThrows { ArrayDeque<Int>.withCapacity(-1) } is IllegalArgumentException, "capacity"
    )

    d.add(2)
    d.addFirst(1)
    d.addLast(3)
    assertThat(view.size()).isEqualTo(3)
    assertThat(view.first()).isEqualTo(1)
    assertThat(view.last()).isEqualTo(3)
    assertThat(d.removeFirst()).isEqualTo(1)
    assertThat(d.removeLast()).isEqualTo(3)
    assertThat(view.firstOrNull()).isEqualTo(2)
    assertThat(d.removeFirstOrNull()).isEqualTo(2)
    assertThat(view.lastOrNull()).isEqualTo(null)

    val ring = ArrayDeque<Int>.withCapacity(2)
    ring.addLast(1)
    ring.addLast(2)
    assertThat(ring.removeFirst()).isEqualTo(1)
    ring.addLast(3)
    ring.addFirst(0)
    assertThat(ring.size()).isEqualTo(3)
    assertThat(ring.removeFirst()).isEqualTo(0)
    assertThat(ring.removeLast()).isEqualTo(3)
    assertThat(ring.firstOrNull()).isEqualTo(2)
    ring.addFirst(7)
    ring.addLast(8)
    assertThat(ring.removeLast()).isEqualTo(8)
    assertThat(ring.removeFirst()).isEqualTo(7)
    assertThat(ring.removeFirst()).isEqualTo(2)
    assertTrue(ring.isEmpty(), "drained deque")
    ring.addLast(4)
    ring.clear()
    assertTrue(ring.isEmpty() && ring.firstOrNull() == null, "cleared deque")
}

@Test
fun priorityQueueOrdering() {
    val pq = PriorityQueue<Int> { a, b -> a < b }
    assertTrue(pq.isEmpty() && !pq.isNotEmpty() && pq.peek() == null, "empty queue")
    assertTrue(pq.removeOrNull() == null, "empty removeOrNull")
    assertTrue(assertThrows { pq.remove() } is IndexOutOfBoundsException, "empty remove")
    val values = arrayOf(5, 1, 4, 2, 3, 3)
    for (value in values) pq.add(value)
    assertThat(pq.size()).isEqualTo(6)
    assertThat(pq.peek()).isEqualTo(1)
    assertThat(pq.remove()).isEqualTo(1)
    assertThat(pq.remove()).isEqualTo(2)
    assertThat(pq.removeOrNull()).isEqualTo(3)
    assertThat(pq.remove()).isEqualTo(3)
    assertThat(pq.remove()).isEqualTo(4)
    assertThat(pq.removeOrNull()).isEqualTo(5)
    assertTrue(pq.isEmpty(), "drained queue")

    pq.add(2)
    pq.add(9)
    pq.clear()
    assertTrue(pq.isEmpty() && pq.removeOrNull() == null, "cleared queue")

    val descending = PriorityQueue<Int> { a, b -> a > b }
    descending.add(4)
    descending.add(9)
    descending.add(1)
    assertThat(descending.remove()).isEqualTo(9)
    assertThat(descending.remove()).isEqualTo(4)
    assertThat(descending.remove()).isEqualTo(1)
}

@Test
fun mapGetOrPut() {
    val map = HashMap<String, Int>()
    val view: MutableMap<String, Int> = map
    var calls = 0
    assertThat(view.getOrPut("a") {
        calls++
        10
    }).isEqualTo(10)
    assertThat(view.getOrPut("a") {
        calls++
        99
    }).isEqualTo(10)
    assertThat(calls).isEqualTo(1)
    assertThat(map["a"]).isEqualTo(10)
    map["b"] = 20
    assertThat(view.getOrPut("b") {
        calls++
        99
    }).isEqualTo(20)
    assertThat(calls).isEqualTo(1)
    assertThat(map.size()).isEqualTo(2)
}

@Test
fun stringTrimAndSplit() {
    assertThat("".trim()).isEqualTo("")
    assertThat(" \t\r\nabc \t".trim()).isEqualTo("abc")
    assertThat("é x é".trim()).isEqualTo("é x é")
    val fields = "a,,b,".split(',')
    assertThat(fields.size()).isEqualTo(4)
    assertThat(fields[0]).isEqualTo("a")
    assertTrue(fields[1].isEmpty(), "empty middle field")
    assertThat(fields[2]).isEqualTo("b")
    assertTrue(fields[3].isEmpty(), "empty trailing field")
    val commas = ",".split(',')
    assertTrue(commas.size() == 2 && commas[0].isEmpty() && commas[1].isEmpty(), "all empty")
    val unicode = "a水b水".split('水')
    assertTrue(
        unicode.size() == 3 && unicode[0] == "a" && unicode[1] == "b" && unicode[2].isEmpty(),
        "wide separator"
    )
    val wordsByString = "a::b::".split("::")
    assertTrue(
        wordsByString.size() == 3 && wordsByString[0] == "a" && wordsByString[1] == "b" &&
            wordsByString[2].isEmpty(), "string separator"
    )
    assertTrue(assertThrows { "a".split("") } is IllegalArgumentException, "empty separator")
    assertTrue("".splitWhitespace().isEmpty(), "no fields in empty string")
    assertTrue(" \t\r\n".splitWhitespace().isEmpty(), "whitespace only")
    val tokens = "  a\tb \r\n c ".splitWhitespace()
    assertTrue(
        tokens.size() == 3 && tokens[0] == "a" && tokens[1] == "b" && tokens[2] == "c", "tokens"
    )
}

@Test
fun bitIntrinsicsAndBounds() {
    assertThat(0.popcount()).isEqualTo(0)
    assertThat(13.popcount()).isEqualTo(3)
    assertThat((-1).popcount()).isEqualTo(32)
    assertThat(1.leadingZeros()).isEqualTo(31)
    assertThat(0.leadingZeros()).isEqualTo(32)
    assertThat((1 shl 31).leadingZeros()).isEqualTo(0)
    assertThat(8.trailingZeros()).isEqualTo(3)
    assertThat(0.trailingZeros()).isEqualTo(32)
    assertThat(0L.popcount()).isEqualTo(0)
    assertThat((-1L).popcount()).isEqualTo(64)
    assertThat(1L.leadingZeros()).isEqualTo(63)
    assertThat(0L.leadingZeros()).isEqualTo(64)
    assertThat(8L.trailingZeros()).isEqualTo(3)
    assertThat(0L.trailingZeros()).isEqualTo(64)
    assertThat(4294967295u.popcount()).isEqualTo(32)
    assertThat(1u.leadingZeros()).isEqualTo(31)
    assertThat(8u.trailingZeros()).isEqualTo(3)
    assertThat(18446744073709551615uL.popcount()).isEqualTo(64)
    assertThat(1uL.leadingZeros()).isEqualTo(63)
    assertThat(8uL.trailingZeros()).isEqualTo(3)

    assertThat(min(3, 7)).isEqualTo(3)
    assertThat(max(3, 7)).isEqualTo(7)
    assertThat(min(3L, 7L)).isEqualTo(3L)
    assertThat(max(3L, 7L)).isEqualTo(7L)
    assertThat(min(3u, 7u)).isEqualTo(3u)
    assertThat(max(3u, 7u)).isEqualTo(7u)
    assertThat(min(3uL, 7uL)).isEqualTo(3uL)
    assertThat(max(3uL, 7uL)).isEqualTo(7uL)
    assertThat(min(2.5, 1.5)).isEqualTo(1.5)
    assertThat(max(2.5, 1.5)).isEqualTo(2.5)
    assertThat(min(3.toUByte(), 7.toUByte()).toInt()).isEqualTo(3)
    assertThat(max((-3).toShort(), 2.toShort()).toInt()).isEqualTo(2)
}
