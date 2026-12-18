// kit:ignore-diagnostics
// Ported from tests/compiler/modules.cpp (compile-diagnostic cases).

import kit.core.*
import kit.test.*

private fun shapes(rest: String): String =
    "trait Shape { fun describe(): Int = 100 }\n" +
        "trait Left : Shape { override fun describe(): Int = 11 }\n" +
        "trait Right : Shape { override fun describe(): Int = 22 }\n" + rest

@Test
fun conflictingDefaultMethodsNeedAnOverride() {
    val conflict = "inherits more than one implementation of 'describe' (from 'Left', 'Right'); override it"
    assertRejects(shapes("class Both : Left, Right\n"), "class 'Both' " + conflict)
    assertRejects(shapes("trait Joined : Left, Right\n"), "trait 'Joined' " + conflict)
    assertRejects(shapes("class Some : Left, Right\n"), "class 'Some' " + conflict)
    // A sub-trait may take the body away again.
    assertRejects(
        shapes("trait Re : Shape { override fun describe(): Int }\nclass Missing : Re\n"),
        "class 'Missing' does not implement 'Shape.describe'"
    )
}
