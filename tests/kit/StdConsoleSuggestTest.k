// Tests for kit.console edit distance and did-you-mean suggestions (std/kit/console/Suggest.k).

import kit.collection.*
import kit.console.*
import kit.core.*
import kit.test.*

private fun names(a: String, b: String, c: String): ArrayList<String> {
    val out = ArrayList<String>()
    out.add(a)
    out.add(b)
    out.add(c)
    return out
}

@Test
fun distanceTable() {
    assertThat(editDistance("", "")).isEqualTo(0)
    assertThat(editDistance("json", "json")).isEqualTo(0)
    assertThat(editDistance("kitten", "sitting")).isEqualTo(3)
    assertThat(editDistance("flaw", "lawn")).isEqualTo(2)
    assertThat(editDistance("abc", "abd")).isEqualTo(1)
    assertThat(editDistance("abc", "abcd")).isEqualTo(1)
    assertThat(editDistance("abcd", "abc")).isEqualTo(1)
    assertThat(editDistance("abc", "xyz")).isEqualTo(3)
    assertThat(editDistance("Json", "json")).isEqualTo(1)
}

@Test
fun distanceEmpty() {
    assertThat(editDistance("", "abc")).isEqualTo(3)
    assertThat(editDistance("abc", "")).isEqualTo(3)
}

@Test
fun distanceTransposition() {
    assertThat(editDistance("jsno", "json")).isEqualTo(1)
    assertThat(editDistance("ab", "ba")).isEqualTo(1)
    assertThat(editDistance("abcd", "badc")).isEqualTo(2)
}

@Test
fun distanceIsSymmetric() {
    assertThat(editDistance("verbose", "versbo")).isEqualTo(editDistance("versbo", "verbose"))
}

@Test
fun distanceCountsCodePoints() {
    assertThat(editDistance("caf\u00e9", "cafe")).isEqualTo(1)
    assertThat(editDistance("\u00e9", "e")).isEqualTo(1)
    assertThat(editDistance("", "\u00e9\u00e9")).isEqualTo(2)
    assertThat(editDistance("\u4f60\u597d", "\u4f60\u597d")).isEqualTo(0)
    assertThat(editDistance("\u4f60\u597d", "\u597d\u4f60")).isEqualTo(1)
}

@Test
fun suggestsTransposition() {
    val c = names("help", "json", "version")
    assertThat(suggest("jsno", c)).isEqualTo("json")
}

@Test
fun suggestsSingleEditForShortInput() {
    val c = names("help", "json", "version")
    assertThat(suggest("hel", c)).isEqualTo("help")
    assertThat(suggest("jsonn", c)).isEqualTo("json")
}

@Test
fun noSuggestionWhenFar() {
    val c = names("help", "json", "version")
    assertThat(suggest("zzzzzz", c)).isNull()
    assertThat(suggest("js", c)).isNull()
}

@Test
fun thresholdGrowsWithLength() {
    val c = names("verbose", "quiet", "color")
    // 7 characters: allowed distance 2.
    assertThat(suggest("verbsoe", c)).isEqualTo("verbose")
    assertThat(suggest("verbos", c)).isEqualTo("verbose")
    // 5 characters: allowed distance 1; "vrbse" is 2 from "verbose".
    assertThat(suggest("vrbse", c)).isNull()
    // 3 characters: allowed distance 1; "qui" is 2 from "quiet".
    assertThat(suggest("qui", c)).isNull()
    // 6 characters: allowed distance 2; "colour" is 1 from "color".
    assertThat(suggest("colour", c)).isEqualTo("color")
}

@Test
fun tiesGoToFirstCandidate() {
    val c = names("cat", "bat", "hat")
    assertThat(suggest("mat", c)).isEqualTo("cat")
    val d = names("bat", "cat", "hat")
    assertThat(suggest("mat", d)).isEqualTo("bat")
}

@Test
fun closestBeatsEarlier() {
    val c = names("jsonl", "json", "yaml")
    // "jsno" is 2 from "jsonl" (transposition + insertion) and 1 from "json".
    assertThat(suggest("jsno", c)).isEqualTo("json")
}

@Test
fun emptyInputAndEmptyCandidates() {
    assertThat(suggest("", names("a", "b", "c"))).isNull()
    assertThat(suggest("abc", ArrayList<String>())).isNull()
}

@Test
fun exactMatchIsReturned() {
    assertThat(suggest("json", names("help", "json", "version"))).isEqualTo("json")
}
