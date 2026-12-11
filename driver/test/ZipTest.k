package driver

private fun bytes(s: String): Array<UByte> = s.toByteArray()

private fun sample(): ArrayList<ZipEntry> {
    val out = ArrayList<ZipEntry>()
    out.add(ZipEntry("META/module.toml", bytes("[module]\nname = \"x\"\n")))
    out.add(ZipEntry("module.kir", bytes("fun f() -> void {\nentry:\n  ret\n}\n")))
    out.add(ZipEntry("empty", Array<UByte>(0)))
    out.add(ZipEntry("src/a/b.k", bytes("package a\n")))
    return out
}

private fun entriesOf(archive: ReadOnlyArray<UByte>): List<ZipEntry> {
    val r = readZip(archive)
    return when (r) {
        is Ok<List<ZipEntry>> -> r.value
        is Fail<List<ZipEntry>> -> panic(r.message)
    }
}

private fun errorOf(archive: ReadOnlyArray<UByte>): String {
    val r = readZip(archive)
    return when (r) {
        is Ok<List<ZipEntry>> -> panic("the archive was accepted")
        is Fail<List<ZipEntry>> -> r.message
    }
}

private fun sameBytes(a: ReadOnlyArray<UByte>, b: ReadOnlyArray<UByte>): Boolean {
    if (a.size != b.size) return false
    for (i in 0 until a.size) {
        if (a[i] != b[i]) return false
    }
    return true
}

private fun checkSample(entries: List<ZipEntry>) {
    val expected = sample()
    assertThat(entries.size()).isEqualTo(expected.size())
    for (i in 0 until expected.size()) {
        assertThat(entries.get(i).name).isEqualTo(expected[i].name)
        assertThat(sameBytes(entries.get(i).data, expected[i].data)).isTrue()
    }
}

@Test
fun zipCrc32KnownValues() {
    assertThat(crc32(bytes(""))).isEqualTo(0u)
    assertThat(crc32(bytes("123456789"))).isEqualTo(0xcbf43926u)
}

@Test
fun zipRoundTripAndDeterminism() {
    val archive = writeZip(sample())
    assertThat(sameBytes(archive, writeZip(sample()))).isTrue()
    checkSample(entriesOf(archive))
    assertThat(entriesOf(writeZip(ArrayList<ZipEntry>())).size()).isEqualTo(0)
}

@Test
fun zipEntryNames() {
    assertThat(validEntryName("src/a.k")).isTrue()
    for (bad in arrayOf("", "/abs", "a/", "a//b", "../x", "a/../b", "./a", "a\\b", "c:x"))
        assertThat(validEntryName(bad)).isFalse()
    val evil = ArrayList<ZipEntry>()
    evil.add(ZipEntry("../evil", bytes("x")))
    assertThat(errorOf(writeZip(evil))).contains("unsafe entry name")
    val twice = ArrayList<ZipEntry>()
    twice.add(ZipEntry("a", bytes("1")))
    twice.add(ZipEntry("a", bytes("2")))
    assertThat(errorOf(writeZip(twice))).contains("duplicate entry 'a'")
}

@Test
fun zipRejectsCorruption() {
    val archive = writeZip(sample())
    // Every truncation fails cleanly.
    for (n in 0 until archive.size) assertThat(errorOf(copyOfRange(archive, 0, n)).isEmpty()).isFalse()
    // Flipping any byte either fails or (in ignored fields such as times and
    // attributes) still yields the original contents.
    for (i in 0 until archive.size) {
        val copy = archive.toArray()
        copy[i] = (copy[i].toInt() xor 0x5a).toUByte()
        val r = readZip(copy)
        if (r is Ok<List<ZipEntry>>) {
            assertThat(r.value.size()).isEqualTo(sample().size())
            for (k in 0 until r.value.size()) assertThat(sameBytes(r.value.get(k).data, sample()[k].data)).isTrue()
        }
    }
    // Compressed entries are not supported (method 8 = deflate). The method is
    // read from the first central directory record.
    val deflated = archive.toArray()
    val cdOffset = readUInt(archive, archive.size - 6).toInt()
    deflated[cdOffset + 10] = 8u
    assertThat(errorOf(deflated)).contains("compression method 8 is not supported")
}
