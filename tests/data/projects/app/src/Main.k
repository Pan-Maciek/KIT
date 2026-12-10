package demo

import metrics.*
import metrics.prometheus.scrape

fun main() {
    val r = Registry()
    val hits = r.counter("hits")
    hits.inc()
    hits.inc()
    r.counter("misses").inc()
    print(scrape(r))
    println(metrics.Counter("x").get())
}
