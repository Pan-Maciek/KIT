// Tests for kit.console streams (std/kit/console/Stream.k) that need no terminal.

import kit.console.*
import kit.core.*
import kit.test.*

private val esc = "\u001b["
private val reset = "\u001b[0m"

@Test
fun streamBasics() {
    val s = Stream.forFd(1)
    assertThat(s.width > 0).isTrue()
    assertThat(s.mode).isEqualTo(ColorMode.Auto)
    // out/err are usable top-level instances
    assertThat(out.width > 0).isTrue()
    assertThat(err.width > 0).isTrue()
    if (!s.isTty) assertThat(s.width).isEqualTo(80)
}

@Test
fun modeForcesColor() {
    val s = Stream.forFd(2)
    s.mode = ColorMode.Never
    assertThat(s.usesColor()).isFalse()
    assertThat(s.paint(red, "x")).isEqualTo("x")
    assertThat(s.red("x")).isEqualTo("x")
    s.mode = ColorMode.Always
    assertThat(s.usesColor()).isTrue()
    assertThat(s.paint(red, "x")).isEqualTo("${esc}31mx$reset")
    assertThat(s.paint(bold + green, "x")).isEqualTo("${esc}1;32mx$reset")
    assertThat(s.paint(plain, "x")).isEqualTo("x")
    s.mode = ColorMode.Never
    assertThat(s.usesColor()).isFalse()
}

@Test
fun shortcuts() {
    val s = Stream.forFd(1)
    s.mode = ColorMode.Always
    assertThat(s.red("a")).isEqualTo("${esc}31ma$reset")
    assertThat(s.green("a")).isEqualTo("${esc}32ma$reset")
    assertThat(s.yellow("a")).isEqualTo("${esc}33ma$reset")
    assertThat(s.blue("a")).isEqualTo("${esc}34ma$reset")
    assertThat(s.magenta("a")).isEqualTo("${esc}35ma$reset")
    assertThat(s.cyan("a")).isEqualTo("${esc}36ma$reset")
    assertThat(s.gray("a")).isEqualTo("${esc}90ma$reset")
    assertThat(s.bold("a")).isEqualTo("${esc}1ma$reset")
    assertThat(s.dim("a")).isEqualTo("${esc}2ma$reset")
    assertThat(s.underline("a")).isEqualTo("${esc}4ma$reset")
    // usable inside templates
    assertThat("${s.bold("ok")} done").isEqualTo("${esc}1mok$reset done")
    s.mode = ColorMode.Never
    assertThat(s.bold("ok")).isEqualTo("ok")
}

@Test
fun wrapBasic() {
    assertThat(wrapText("aaa bbb ccc ddd", 7, 0)).isEqualTo("aaa bbb\nccc ddd")
    assertThat(wrapText("aaa bbb ccc", 100, 0)).isEqualTo("aaa bbb ccc")
    assertThat(wrapText("aaa  bbb", 100, 0)).isEqualTo("aaa bbb")
    assertThat(wrapText("", 10, 2)).isEqualTo("")
    // a long word gets its own line
    assertThat(wrapText("a bbbbbbbbbb c", 5, 0)).isEqualTo("a\nbbbbbbbbbb\nc")
}

@Test
fun wrapIndentAndParagraphs() {
    assertThat(wrapText("aaa bbb ccc", 9, 2)).isEqualTo("  aaa bbb\n  ccc")
    assertThat(wrapText("one two\n\nthree", 100, 1)).isEqualTo(" one two\n\n three")
    val s = Stream.forFd(1)
    assertThat(s.wrap("hi there", 4)).isEqualTo("    hi there")
}

@Test
fun wrapIgnoresAnsi() {
    val a = "${esc}31maaa$reset"
    val b = "${esc}32mbbb$reset"
    assertThat(wrapText("$a $b", 7, 0)).isEqualTo("$a $b")
    assertThat(wrapText("$a $b", 6, 0)).isEqualTo("$a\n$b")
}
