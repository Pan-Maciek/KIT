package metrics

// Tests are part of the module, so they see `internal` declarations.
fun registryTest(): Int {
    val r = Registry()
    r.counter("a").inc()
    return r.counters.size() + r.at(0).value
}
