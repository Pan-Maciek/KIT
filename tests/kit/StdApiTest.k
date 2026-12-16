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
