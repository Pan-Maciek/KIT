// Tests for the kit.console driver (std/kit/console/Run.k): exit statuses and action dispatch.
// Help, version and error text go to the real streams, so only the statuses and the effects
// of the actions are checked here; the text itself is covered by the help and parse tests.

import kit.console.*
import kit.core.*
import kit.test.*

private var ran = 0
private var lastJson = false

private val jsonFlag = flag("json", "Print JSON")
private val fileArg = positional("file", "Source file", stringValue)

private fun app(): Command {
    val root = Command("demo", "A demo").version("1.2")
    root.subcommand("check", "Compile or verify")
        .args(arrayOf(jsonFlag, fileArg))
        .action { m ->
            ran += 1
            lastJson = m.get(jsonFlag)
        }
    root.subcommand("group", "A group without an action")
    return root
}

// The same tree as `app()`, composed bottom-up from standalone commands.
private fun lateApp(): Command {
    val check =
        Command("check", "Compile or verify").args(arrayOf(jsonFlag, fileArg)).action { m ->
            ran += 1
            lastJson = m.get(jsonFlag)
        }
    val group = Command("group", "A group without an action").subcommand(Command("inner", "Inner").action { m -> ran += 10 })
    return Command("demo", "A demo").version("1.2").subcommands(arrayOf(check, group))
}

@Test
fun runsActionsOfALateAttachedTree() {
    ran = 0
    lastJson = false
    assertThat(lateApp().run(arrayOf("check", "--json", "a.k"))).isEqualTo(0)
    assertThat(ran).isEqualTo(1)
    assertThat(lastJson).isTrue()
    assertThat(lateApp().run(arrayOf("group", "inner"))).isEqualTo(0)
    assertThat(ran).isEqualTo(11)
    assertThat(lateApp().run(arrayOf("group"))).isEqualTo(0)
    assertThat(lateApp().run(arrayOf("group", "nope"))).isEqualTo(2)
    assertThat(ran).isEqualTo(11)
}

@Test
fun runsTheSelectedAction() {
    ran = 0
    lastJson = false
    assertThat(app().run(arrayOf("check", "--json", "a.k"))).isEqualTo(0)
    assertThat(ran).isEqualTo(1)
    assertThat(lastJson).isTrue()
}

@Test
fun usageErrorsReturnTwoAndSkipTheAction() {
    ran = 0
    assertThat(app().run(arrayOf("check", "--jsno"))).isEqualTo(2)
    assertThat(app().run(arrayOf("chek"))).isEqualTo(2)
    assertThat(ran).isEqualTo(0)
}

@Test
fun helpAndVersionReturnZeroWithoutRunning() {
    ran = 0
    assertThat(app().run(arrayOf("--help"))).isEqualTo(0)
    assertThat(app().run(arrayOf("check", "-h"))).isEqualTo(0)
    assertThat(app().run(arrayOf("help", "check"))).isEqualTo(0)
    assertThat(app().run(arrayOf("--version"))).isEqualTo(0)
    assertThat(ran).isEqualTo(0)
}

@Test
fun groupWithoutActionShowsHelp() {
    assertThat(app().run(arrayOf("group"))).isEqualTo(0)
    assertThat(app().run(arrayOf())).isEqualTo(0)
}

@Test
fun colorChoiceIsAppliedToTheStreams() {
    out.mode = ColorMode.Auto
    err.mode = ColorMode.Auto
    assertThat(app().run(arrayOf("--color=never", "check", "a.k"))).isEqualTo(0)
    assertThat(out.mode == ColorMode.Never).isTrue()
    assertThat(err.mode == ColorMode.Never).isTrue()
}
