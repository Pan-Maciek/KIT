import fixtures.Widget
import fixtures.Source

fun main() {
    val widget = Widget(7)
    val unused = 1
    val read = widget.read()
}

@Test
fun editorTest() {}
