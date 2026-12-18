// Tests for kit.console styling (std/kit/console/Style.k) and colour policy (ColorPolicy.k).

import kit.console.*
import kit.core.*
import kit.test.*

private val esc = "\u001b["
private val reset = "\u001b[0m"

@Test
fun emptyStyleRendersPlain() {
    assertThat(plain.render("hi")).isEqualTo("hi")
    assertThat(plain.isEmpty).isTrue()
    assertThat(bold.render("")).isEqualTo("")
    assertThat(plain.codes()).isEqualTo("")
}

@Test
fun singleStyles() {
    assertThat(red.render("x")).isEqualTo("${esc}31mx$reset")
    assertThat(green.render("x")).isEqualTo("${esc}32mx$reset")
    assertThat(yellow.codes()).isEqualTo("33")
    assertThat(blue.codes()).isEqualTo("34")
    assertThat(magenta.codes()).isEqualTo("35")
    assertThat(cyan.codes()).isEqualTo("36")
    assertThat(gray.codes()).isEqualTo("90")
    assertThat(bold.render("x")).isEqualTo("${esc}1mx$reset")
    assertThat(dim.codes()).isEqualTo("2")
    assertThat(underline.codes()).isEqualTo("4")
    assertThat(plain.italic().codes()).isEqualTo("3")
    assertThat(plain.strikethrough().codes()).isEqualTo("9")
}

@Test
fun colorKinds() {
    assertThat(plain.fg(Color.Black).codes()).isEqualTo("30")
    assertThat(plain.fg(Color.White).codes()).isEqualTo("37")
    assertThat(plain.fg(Color.BrightRed).codes()).isEqualTo("91")
    assertThat(plain.fg(Color.BrightWhite).codes()).isEqualTo("97")
    assertThat(plain.bg(Color.Blue).codes()).isEqualTo("44")
    assertThat(plain.bg(Color.BrightGreen).codes()).isEqualTo("102")
    assertThat(plain.fgIndex(208).codes()).isEqualTo("38;5;208")
    assertThat(plain.bgIndex(17).codes()).isEqualTo("48;5;17")
    assertThat(plain.fgIndex(999).codes()).isEqualTo("38;5;255")
    assertThat(plain.fgRgb(1, 2, 3).codes()).isEqualTo("38;2;1;2;3")
    assertThat(plain.bgRgb(255, 128, 0).codes()).isEqualTo("48;2;255;128;0")
    assertThat(plain.fgRgb(-5, 300, 7).codes()).isEqualTo("38;2;0;255;7")
}

@Test
fun composition() {
    val s = bold.fg(Color.Red)
    assertThat(s.render("e")).isEqualTo("${esc}1;31me$reset")
    assertThat(plain.fg(Color.Red).bold().codes()).isEqualTo("1;31")
    assertThat((green + underline).codes()).isEqualTo("4;32")
    assertThat(green.and(bold).and(plain.bg(Color.Black)).codes()).isEqualTo("1;32;40")
    // later foreground wins, attributes accumulate
    assertThat(red.and(plain.fg(Color.Blue)).codes()).isEqualTo("34")
    assertThat((bold + bold).codes()).isEqualTo("1")
    assertThat(plain.bold().dim().italic().underline().strikethrough().codes()).isEqualTo(
        "1;2;3;4;9"
    )
    assertThat((plain + red).codes()).isEqualTo("31")
    // immutability
    val base = plain.bold()
    base.fg(Color.Red)
    assertThat(base.codes()).isEqualTo("1")
    assertThat(red.codes()).isEqualTo("31")
}

@Test
fun equality() {
    assertThat(bold.fg(Color.Red) == red.bold()).isTrue()
    assertThat(red == green).isFalse()
    assertThat(plain == Style.none()).isTrue()
}

@Test
fun nestedRender() {
    val inner = green.render("in")
    val outer = bold.render("a ${inner} b")
    assertThat(outer).isEqualTo("${esc}1ma ${esc}32min$reset${esc}1m b$reset")
    // reset at the very end is not re-opened
    assertThat(bold.render(inner)).isEqualTo("${esc}1m${esc}32min$reset$reset")
    // two adjacent resets: the second one is also followed by content only if present
    assertThat(bold.render("${inner}${inner}")).isEqualTo(
        "${esc}1m${esc}32min$reset${esc}1m${esc}32min$reset$reset"
    )
    // empty style leaves nested text untouched
    assertThat(plain.render(inner)).isEqualTo(inner)
}

@Test
fun colorPolicyExplicitMode() {
    assertThat(colorEnabled(ColorMode.Always, false, "1", null, "dumb")).isTrue()
    assertThat(colorEnabled(ColorMode.Never, true, null, "1", "xterm")).isFalse()
}

@Test
fun colorPolicyEnvironment() {
    // NO_COLOR set and non-empty: off, even on a tty and over CLICOLOR_FORCE
    assertThat(colorEnabled(ColorMode.Auto, true, "1", null, "xterm")).isFalse()
    assertThat(colorEnabled(ColorMode.Auto, true, "1", "1", "xterm")).isFalse()
    // empty NO_COLOR is ignored
    assertThat(colorEnabled(ColorMode.Auto, true, "", null, "xterm")).isTrue()
    assertThat(colorEnabled(ColorMode.Auto, false, "", null, "xterm")).isFalse()
    // CLICOLOR_FORCE on unless empty or "0"; beats non-tty and TERM=dumb
    assertThat(colorEnabled(ColorMode.Auto, false, null, "1", "xterm")).isTrue()
    assertThat(colorEnabled(ColorMode.Auto, false, null, "yes", "dumb")).isTrue()
    assertThat(colorEnabled(ColorMode.Auto, false, null, "0", "xterm")).isFalse()
    assertThat(colorEnabled(ColorMode.Auto, false, null, "", "xterm")).isFalse()
    assertThat(colorEnabled(ColorMode.Auto, true, null, "0", "xterm")).isTrue()
}

@Test
fun colorPolicyTermAndTty() {
    assertThat(colorEnabled(ColorMode.Auto, true, null, null, "dumb")).isFalse()
    assertThat(colorEnabled(ColorMode.Auto, true, null, null, "xterm-256color")).isTrue()
    assertThat(colorEnabled(ColorMode.Auto, true, null, null, null)).isTrue()
    assertThat(colorEnabled(ColorMode.Auto, false, null, null, "xterm")).isFalse()
    assertThat(colorEnabled(ColorMode.Auto, false, null, null, null)).isFalse()
}

@Test
fun parseColorModes() {
    assertThat(try! parseColorMode("auto")).isEqualTo(ColorMode.Auto)
    assertThat(try! parseColorMode("always")).isEqualTo(ColorMode.Always)
    assertThat(try! parseColorMode("never")).isEqualTo(ColorMode.Never)
    val bad = try? parseColorMode("sometimes")
    assertThat(bad == null).isTrue()
    assertThat(modeOrError("blue")).isEqualTo("rejected:blue")
    assertThat(modeOrError("never")).isEqualTo("Never")
}

private fun modeOrError(text: String): String {
    val mode = try parseColorMode(text) catch {
        is InvalidColorMode -> return "rejected:" + ex.text
    }
    return mode.name
}
