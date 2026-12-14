package {{package}}

@Test
fun greets() {
    assertThat(greeting()).isEqualTo("Hello from {{name}}!")
}
