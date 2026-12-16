import kit.io.*

fun main() {
    val s = Suite()
    runBasics(s)
    runHeap(s)
    runInlineArrays(s)
    runImmortals(s)
    runFlow(s)
    runClosures(s)
    runGenerics(s)
    runOptionals(s)
    runErrors(s)
    runExceptions(s)
    if (s.failures > 0) exitProcess(1)
}
