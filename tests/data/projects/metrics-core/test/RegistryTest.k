package metrics
import kit.test.*

// Tests are part of the module, so they see `internal` declarations.
fun registryTest(): Int {
    val r = Registry()
    r.counter("a").inc()
    return r.counters.size() + r.at(0).value
}

@Test
fun countsIncrements() {
    val c = Registry().counter("hits")
    c.inc()
    assertThat(c.value).isEqualTo(1)
    assertThat(describe(c)).isEqualTo("hits 1")
}
