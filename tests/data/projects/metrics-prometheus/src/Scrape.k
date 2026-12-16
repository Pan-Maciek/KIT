// Shares the `metrics` root with metrics-core, in its own package.
package metrics.prometheus

import metrics.Registry
import metrics.line
import kit.core.*

fun scrape(r: Registry): String {
    val sb = StringBuilder()
    for (i in 0 until r.size()) {
        sb.append("# ")
        sb.append(line(r.at(i)))
        sb.append("\n")
    }
    return sb.toString()
}
