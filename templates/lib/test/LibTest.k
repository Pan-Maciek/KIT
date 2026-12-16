package {{package}}

import kit.test.*

@Test
fun findsSharedHours() {
    val morning = Booking(9, 12)
    val shared = morning.overlap(Booking(11, 14))
    assertThat(shared?.start ?: -1).isEqualTo(11)
    assertThat(11 in morning).isEqualTo(true)
    assertThat(12 in morning).isEqualTo(false)
    assertThat(morning.overlap(Booking(12, 14)) == null).isEqualTo(true)
}
