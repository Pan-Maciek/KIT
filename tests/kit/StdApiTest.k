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
    assertTrue(assertThrows { ByteBuffer.withCapacity(-1) } is IllegalArgumentException, "byte capacity")
    assertTrue(assertThrows { StringBuilder.withCapacity(-1) } is IllegalArgumentException, "string capacity")
}
