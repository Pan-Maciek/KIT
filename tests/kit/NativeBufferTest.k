import kit.core.*
import kit.native.*
import kit.test.*

@Test
fun nativeBufferBytes() {
    val buffer = NativeBuffer.allocate(16L)
    assertThat(buffer.size).isEqualTo(16L)
    assertThat(buffer.isClosed).isFalse()
    for (i in 0 until 16) assertThat(buffer[i.toLong()].toInt()).isEqualTo(0)
    buffer[15L] = 255.toUByte()
    for (i in 0 until 32) {
        val temporary = NativeBuffer.allocate(32L)
        temporary[0L] = i.toUByte()
    }
    assertThat(buffer[15L].toInt()).isEqualTo(255)
    assertThat(assertThrows { buffer[-1L] } is IndexOutOfBoundsException).isTrue()
    assertThat(assertThrows { buffer[16L] = 0.toUByte() } is IndexOutOfBoundsException).isTrue()
}

@Test
fun nativeBufferClose() {
    val buffer = NativeBuffer.allocate(1L)
    val alias = buffer
    buffer.close()
    alias.close()
    assertThat(alias.isClosed).isTrue()
    assertThat(alias.size).isEqualTo(0L)
    assertThat(assertThrows { alias[0L] } is IllegalStateException).isTrue()
    assertThat(assertThrows { buffer[0L] = 1.toUByte() } is IllegalStateException).isTrue()
}

@Test
fun nativeBufferEmpty() {
    assertThat(assertThrows { NativeBuffer.allocate(-1L) } is IllegalArgumentException).isTrue()
    val empty = NativeBuffer.allocate(0L)
    assertThat(empty.isClosed).isFalse()
    assertThat(empty.size).isEqualTo(0L)
    assertThat(assertThrows { empty[0L] } is IndexOutOfBoundsException).isTrue()
    empty.close()
    assertThat(empty.isClosed).isTrue()
}
