import kit.test.*

@Test
fun greetsGuestsByNameOrProject() {
    assertThat(greeting(null, Tone.Friendly)).isEqualTo("Hello, {{name}}!")
    assertThat(greeting("Ada", Tone.Formal)).isEqualTo("Welcome, Ada.")
}
