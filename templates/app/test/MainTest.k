@Test
fun greets() {
    assertThat(greeting()).isEqualTo("Hello, {{name}}!")
}
