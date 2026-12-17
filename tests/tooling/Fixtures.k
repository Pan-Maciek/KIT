import kit.core.*
import kit.io.*

// Keep incomplete and deliberately unformatted sources outside the test compilation.
fun fixture(name: String): String = try! readFileText("tests/tooling/fixtures/$name.k.txt")
