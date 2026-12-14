fun main() {
    val s = Suite()
    runBasics(s)
    runHeap(s)
    runFlow(s)
    runClosures(s)
    runGenerics(s)
    runOptionals(s)
    if (s.failures > 0) exitProcess(1)
}
