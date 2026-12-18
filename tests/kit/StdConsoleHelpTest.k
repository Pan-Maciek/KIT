// Tests for the kit.console help renderer (Help.k): golden strings with colour off.

import kit.collection.*
import kit.console.*
import kit.core.*
import kit.test.*

private fun plainStream(): Stream {
    val s = Stream.forFd(1)
    s.mode = ColorMode.Never
    return s
}

// A root `kit` with a version, a global flag, a leaf `check` using every argument kind, an
// alias, a hidden subcommand and a subcommand with children of its own.
private fun buildRoot(): Command {
    val verbose = flag("verbose", "Print more").short('v').global()
    val root = Command("kit", "The Kit toolchain").version("0.3").arg(verbose)
    val check =
        root.subcommand("check", "Compile or verify")
            .alias("c")
            .alias("chk")
            .longAbout("Compile the given sources and report diagnostics without writing an image.")
            .example("kit check --json src/")
            .example("kit check -p proj")
    check.args(
        arrayOf(
            flag("json", "Print diagnostics as JSON").short('j'),
            option("path", "Project or file", pathValue).short('p').value("PATH").default("."),
            option("level", "How strict to be", stringValue)
                .choices(arrayOf("lax", "strict"))
                .required(),
            option("define", "Define a symbol", stringValue).short('D').value("KEY").many(),
            flag("incremental", "Reuse earlier results").negatable(),
            flag("secret", "Not shown").hidden(),
            positional("mode", "What to check", stringValue).required(),
            positional("file", "Source files", stringValue).many()
        )
    )
    root.subcommand("internal", "Hidden helper").hidden()
    root.subcommand("query", "Ask questions").subcommand("symbols", "List symbols")
    return root
}

private fun checkOf(root: Command): Command = root.findChild("check")!!

@Test
fun usageLeaf() {
    assertThat(usageLine(checkOf(buildRoot()))).isEqualTo(
        "Usage: kit check [OPTIONS] <MODE> [FILE]..."
    )
}

@Test
fun usageRootAndTrailing() {
    val root = buildRoot()
    assertThat(usageLine(root)).isEqualTo("Usage: kit [OPTIONS] <COMMAND>")
    val both = Command("tool", "T").action({ m -> }).trailing("args")
    both.subcommand("x", "X")
    assertThat(usageLine(both)).isEqualTo("Usage: tool [OPTIONS] [-- <ARGS>...] [COMMAND]")
}

@Test
fun hintUsesPath() {
    val q = buildRoot().findChild("query")!!.findChild("symbols")!!
    assertThat(shortHint(q)).isEqualTo("For more information, try 'kit query symbols --help'.")
}

@Test
fun rootShortHelp() {
    val expected = """
        The Kit toolchain

        Usage: kit [OPTIONS] <COMMAND>

        Commands:
          check (c, chk)  Compile or verify
          query           Ask questions

        Options:
          -v, --verbose       Print more
              --color <WHEN>  When to use colors (auto, always, never)
          -h, --help          Print help (see more with '--help')
          -V, --version       Print version
        """
    assertThat(helpTextWidth(buildRoot(), false, plainStream(), 80)).isEqualTo(expected)
}

@Test
fun rootLongHelp() {
    val expected = """
        The Kit toolchain

        Usage: kit [OPTIONS] <COMMAND>

        Commands:
          check (c, chk)  Compile or verify
          query           Ask questions

        Options:
          -v, --verbose       Print more
              --color <WHEN>  When to use colors [default: auto] [possible values: auto,
                              always, never]
          -h, --help          Print help
          -V, --version       Print version
        """
    assertThat(helpTextWidth(buildRoot(), true, plainStream(), 80)).isEqualTo(expected)
}

@Test
fun leafLongHelp() {
    val expected = """
        Compile the given sources and report diagnostics without
        writing an image.

        Usage: kit check [OPTIONS] <MODE> [FILE]...

        Arguments:
          <MODE>     What to check [required]
          [FILE]...  Source files

        Options:
          -j, --json              Print diagnostics as JSON
          -p, --path <PATH>       Project or file [default: .]
              --level <VALUE>     How strict to be [required]
                                  [possible values: lax, strict]
          -D, --define <KEY>...   Define a symbol
              --[no-]incremental  Reuse earlier results
          -v, --verbose           Print more
              --color <WHEN>      When to use colors [default: auto]
                                  [possible values: auto, always,
                                  never]
          -h, --help              Print help

        Examples:
          kit check --json src/
          kit check -p proj
        """
    assertThat(helpTextWidth(checkOf(buildRoot()), true, plainStream(), 60)).isEqualTo(expected)
}

@Test
fun leafShortHelp() {
    val expected = """
        Compile or verify

        Usage: kit check [OPTIONS] <MODE> [FILE]...

        Arguments:
          <MODE>     What to check [required]
          [FILE]...  Source files

        Options:
          -j, --json              Print diagnostics as JSON
          -p, --path <PATH>       Project or file [default: .]
              --level <VALUE>     How strict to be [required]
          -D, --define <KEY>...   Define a symbol
              --[no-]incremental  Reuse earlier results
          -v, --verbose           Print more
              --color <WHEN>      When to use colors (auto, always, never)
          -h, --help              Print help (see more with '--help')
        """
    assertThat(helpTextWidth(checkOf(buildRoot()), false, plainStream(), 80)).isEqualTo(expected)
}

@Test
fun nestedInheritsGlobalsWithoutVersion() {
    val q = buildRoot().findChild("query")!!.findChild("symbols")!!
    val expected = """
        List symbols

        Usage: kit query symbols [OPTIONS]

        Options:
          -v, --verbose       Print more
              --color <WHEN>  When to use colors (auto, always, never)
          -h, --help          Print help (see more with '--help')
        """
    assertThat(helpTextWidth(q, false, plainStream(), 80)).isEqualTo(expected)
}

// The same shape as the `query` branch of `buildRoot`, composed bottom-up from standalone values.
private fun lateRoot(): Command {
    val colorG = option("mode", "Output mode", stringValue).short('m').value("MODE").global()
    val symbols = Command("symbols", "List symbols").example("kit query symbols Foo")
    val refs = Command("refs", "List references").alias("r")
    val query = Command("query", "Ask questions").arg(colorG).subcommands(arrayOf(symbols, refs))
    return Command("kit", "The Kit toolchain").version("0.3").subcommand(query)
}

@Test
fun lateAttachedTreeHelp() {
    val root = lateRoot()
    val expectedRoot = """
        The Kit toolchain

        Usage: kit [OPTIONS] <COMMAND>

        Commands:
          query  Ask questions

        Options:
              --color <WHEN>  When to use colors (auto, always, never)
          -h, --help          Print help (see more with '--help')
          -V, --version       Print version
        """
    assertThat(helpTextWidth(root, false, plainStream(), 80)).isEqualTo(expectedRoot)
    val expectedGroup = """
        Ask questions

        Usage: kit query [OPTIONS] <COMMAND>

        Commands:
          symbols   List symbols
          refs (r)  List references

        Options:
          -m, --mode <MODE>   Output mode
              --color <WHEN>  When to use colors (auto, always, never)
          -h, --help          Print help (see more with '--help')
        """
    assertThat(helpTextWidth(root.findChild("query")!!, false, plainStream(), 80)).isEqualTo(expectedGroup)
}

@Test
fun lateAttachedLeafHelpUsesFullPathAndInheritsGlobals() {
    val leaf = lateRoot().findChild("query")!!.findChild("symbols")!!
    assertThat(usageLine(leaf)).isEqualTo("Usage: kit query symbols [OPTIONS]")
    assertThat(shortHint(leaf)).isEqualTo("For more information, try 'kit query symbols --help'.")
    val expected = """
        List symbols

        Usage: kit query symbols [OPTIONS]

        Options:
          -m, --mode <MODE>   Output mode
              --color <WHEN>  When to use colors (auto, always, never)
          -h, --help          Print help (see more with '--help')
        """
    assertThat(helpTextWidth(leaf, false, plainStream(), 80)).isEqualTo(expected)
    val longExpected = """
        List symbols

        Usage: kit query symbols [OPTIONS]

        Options:
          -m, --mode <MODE>   Output mode
              --color <WHEN>  When to use colors [default: auto] [possible values: auto,
                              always, never]
          -h, --help          Print help

        Examples:
          kit query symbols Foo
        """
    assertThat(helpTextWidth(leaf, true, plainStream(), 80)).isEqualTo(longExpected)
}

@Test
fun wrapsLongDescription() {
    val c = Command("app", "App")
    c.arg(
        flag(
            "quiet",
            "Suppress every message that would normally be printed to the terminal while running"
        )
    )
    val expected = """
        App

        Usage: app [OPTIONS]

        Options:
              --quiet         Suppress every message that
                              would normally be printed to
                              the terminal while running
              --color <WHEN>  When to use colors (auto,
                              always, never)
          -h, --help          Print help (see more with
                              '--help')
        """
    assertThat(helpTextWidth(c, false, plainStream(), 50)).isEqualTo(expected)
}

@Test
fun colourKeepsVisibleText() {
    val s = Stream.forFd(1)
    s.mode = ColorMode.Always
    val root = buildRoot()
    val coloured = helpTextWidth(root, true, s, 70)
    assertThat(coloured.contains("\u001b[")).isTrue()
    assertThat(stripAnsi(coloured)).isEqualTo(helpTextWidth(root, true, plainStream(), 70))
}

private fun stripAnsi(text: String): String {
    val sb = StringBuilder.new()
    var i = 0
    val n = text.length
    while (i < n) {
        if (text.byteAt(i).toInt() == 27 && i + 1 < n && text.byteAt(i + 1).toInt() == 91) {
            i += 2
            while (i < n && (text.byteAt(i).toInt() < 64 || text.byteAt(i).toInt() > 126)) i += 1
            i += 1
        } else {
            sb.append(text.substring(i, i + 1))
            i += 1
        }
    }
    return sb.toString()
}
