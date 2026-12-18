// Tests for the kit.console data model: ArgDef handles, Matches and Command.

import kit.collection.*
import kit.console.*
import kit.core.*
import kit.test.*

private val stringP: (String) -> String = { s -> s }
private val intP: (String) -> ParseError!Int = { s -> try parseInt(s) }

error class Odd(val text: String)

private fun oddParser(s: String): Odd!Int {
    val n = try parseInt(s) catch {
        else -> return Odd(s)
    }
    if (n % 2 != 0) return Odd(s)
    return n
}

@Test
fun idsAreDistinct() {
    val a = nextArgId()
    val b = nextArgId()
    assertThat(a != b).isTrue()
    val f1 = flag("a", "x")
    val f2 = flag("b", "y")
    assertThat(f1.def.id != f2.def.id).isTrue()
}

@Test
fun flagHandle() {
    val f = flag("json", "Print JSON").short('j').negatable().global().hidden()
    assertThat(f.def.name).isEqualTo("json")
    assertThat(f.def.about).isEqualTo("Print JSON")
    assertThat(f.def.kind == ArgKind.Flag).isTrue()
    assertThat(f.def.short == 'j').isTrue()
    assertThat(f.def.negatable).isTrue()
    assertThat(f.def.global).isTrue()
    assertThat(f.def.hidden).isTrue()
    val m = Matches()
    assertThat(m.get(f)).isFalse()
    m.addValue(f.def.id, "1")
    assertThat(m.get(f)).isTrue()
    assertThat(m.count(f.def.id)).isEqualTo(1)
    m.addValue(f.def.id, "0")
    assertThat(m.get(f)).isFalse()
    assertThat(m.has(f.def.id)).isTrue()
}

@Test
fun optionHandle() {
    val n = option("count", "How many", intP).short('n').value("N")
    assertThat(n.def.valueName).isEqualTo("N")
    assertThat(n.def.short == 'n').isTrue()
    val m = Matches()
    assertThat(m.get(n) == null).isTrue()
    m.addValue(n.def.id, "3")
    m.addValue(n.def.id, "7")
    assertThat(m.get(n) == 7).isTrue()
    val check = n.def.check
    assertThat(check != null).isTrue()
    assertThat(check!!("12")).isTrue()
    assertThat(check!!("x")).isFalse()
}

@Test
fun stringOptionAndCustomError() {
    val s = option("name", "Name", stringP)
    val o = option("even", "Even number", { s -> try oddParser(s) })
    val m = Matches()
    m.addValue(s.def.id, "hello")
    m.addValue(o.def.id, "4")
    assertThat(m.get(s) == "hello").isTrue()
    assertThat(m.get(o) == 4).isTrue()
    assertThat(o.def.check!!("3")).isFalse()
    assertThat(o.def.check!!("8")).isTrue()
}

@Test
fun optionDefaultRequiredMany() {
    val d = option("n", "n", intP).default("5")
    val r = option("m", "m", intP).required()
    val many = option("k", "k", stringP).many()
    assertThat(d.def.default == "5").isTrue()
    assertThat(r.def.required).isTrue()
    assertThat(many.def.many).isTrue()
    val m = Matches()
    assertThat(m.get(d)).isEqualTo(5)
    assertThat(m.get(many).size()).isEqualTo(0)
    m.addValue(d.def.id, "9")
    m.addValue(r.def.id, "2")
    m.addValue(many.def.id, "a")
    m.addValue(many.def.id, "b")
    assertThat(m.get(d)).isEqualTo(9)
    assertThat(m.get(r)).isEqualTo(2)
    val ks = m.get(many)
    assertThat(ks.size()).isEqualTo(2)
    assertThat(ks[0]).isEqualTo("a")
    assertThat(ks[1]).isEqualTo("b")
}

@Test
fun optionChoicesAndHint() {
    val c = option("mode", "Mode", stringP).choices(arrayOf("a", "b")).hidden().global()
    assertThat(c.def.choices.size()).isEqualTo(2)
    assertThat(c.def.hint == ValueHint.Choices).isTrue()
    assertThat(c.def.hidden).isTrue()
    val h = option("out", "Out", stringP).hint(ValueHint.File)
    assertThat(h.def.hint == ValueHint.File).isTrue()
}

@Test
fun positionalHandles() {
    val p = positional("file", "File", stringP)
    val files = positional("files", "Files", stringP).many()
    val req = positional("req", "Req", intP).required()
    val dflt = positional("d", "D", intP).default("1")
    assertThat(p.def.kind == ArgKind.Positional).isTrue()
    val m = Matches()
    assertThat(m.get(p) == null).isTrue()
    assertThat(m.get(dflt)).isEqualTo(1)
    m.addValue(p.def.id, "x.k")
    m.addValue(files.def.id, "a.k")
    m.addValue(files.def.id, "b.k")
    m.addValue(req.def.id, "4")
    assertThat(m.get(p) == "x.k").isTrue()
    assertThat(m.get(files).size()).isEqualTo(2)
    assertThat(m.get(req)).isEqualTo(4)
}

@Test
fun matchesPathAndTrailing() {
    val m = Matches()
    val names = ArrayList<String>()
    names.add("kit")
    names.add("run")
    m.setPath(names)
    m.addTrailing("--x")
    m.addTrailing("y")
    assertThat(m.path().size()).isEqualTo(2)
    assertThat(m.path()[1]).isEqualTo("run")
    assertThat(m.trailing().size()).isEqualTo(2)
    assertThat(m.values(12345).size()).isEqualTo(0)
    assertThat(m.has(12345)).isFalse()
    assertThat(m.count(12345)).isEqualTo(0)
}

private val gJson = flag("json", "JSON").short('j').global()
private val gPath = option("path", "Project", stringP).short('p').value("PATH").default(".")
private val gFiles = positional("file", "Files", stringP).many()

private val app = Command("kit", "The Kit toolchain").version("0.3")
private val checkCmd =
    app.subcommand("check", "Compile or verify")
        .args(arrayOf(gJson, gPath, gFiles))
        .example("kit check --json src/")
        .action { m -> assertThat(m.get(gJson)).isFalse() }
private val deep = checkCmd.subcommand("deep", "Deeper").alias("d").trailing("args")

@Test
fun builderChain() {
    assertThat(checkCmd.name).isEqualTo("check")
    assertThat(checkCmd.about).isEqualTo("Compile or verify")
    assertThat(checkCmd.path()).isEqualTo("kit check")
    assertThat(deep.path()).isEqualTo("kit check deep")
    assertThat(app.path()).isEqualTo("kit")
    assertThat(app.version == "0.3").isTrue()
    assertThat(app.children().size()).isEqualTo(1)
    assertThat(checkCmd.argDefs().size()).isEqualTo(3)
    assertThat(checkCmd.examples().size()).isEqualTo(1)
    assertThat(checkCmd.parent == null).isFalse()
    assertThat(app.parent == null).isTrue()
    assertThat(checkCmd.action != null).isTrue()
    assertThat(deep.trailingName == "args").isTrue()
    assertThat(deep.hidden).isFalse()
    assertThat(deep.hidden().hidden).isTrue()
    assertThat(checkCmd.longAbout("Long text").longAbout).isEqualTo("Long text")
}

@Test
fun aliasesAndChildLookup() {
    assertThat(app.findChild("check") != null).isTrue()
    assertThat(app.findChild("nope") == null).isTrue()
    assertThat(checkCmd.findChild("deep") != null).isTrue()
    val viaAlias = checkCmd.findChild("d")
    assertThat(viaAlias != null).isTrue()
    assertThat(viaAlias!!.name).isEqualTo("deep")
    assertThat(deep.aliases().size()).isEqualTo(1)
}

@Test
fun globalLookupThroughAncestors() {
    val root = Command("t", "t")
    val gColor = option("color", "Color", stringP).short('c').global()
    val local = flag("local", "Local").short('l')
    val verbose = flag("verbose", "V").short('v')
    root.arg(gColor).arg(verbose)
    val sub = root.subcommand("a", "a").arg(local)
    val subsub = sub.subcommand("b", "b")
    assertThat(subsub.findLong("color") != null).isTrue()
    assertThat(subsub.findShort('c') != null).isTrue()
    assertThat(sub.findLong("local") != null).isTrue()
    assertThat(subsub.findLong("local") == null).isTrue()
    assertThat(subsub.findLong("verbose") == null).isTrue()
    assertThat(root.findShort('v') != null).isTrue()
    assertThat(root.findLong("nope") == null).isTrue()
    assertThat(subsub.visibleDefs().size()).isEqualTo(1)
    assertThat(sub.visibleDefs().size()).isEqualTo(2)
}

// The message of the IllegalArgumentException that `body` throws, or "<no error>".
private fun argError(body: () -> Unit): String {
    try {
        body()
    } catch (e: IllegalArgumentException) {
        return e.message
    }
    return "<no error>"
}

@Test
fun attachChildBuiltFirst() {
    val local = flag("local", "Local").short('l')
    val child = Command("build", "Build").arg(local).action { m -> }
    assertThat(child.parent == null).isTrue()
    assertThat(child.path()).isEqualTo("build")
    val root = Command("kit", "Kit")
    val returned = root.subcommand(child)
    assertThat(returned === root).isTrue()
    assertThat(child.parent === root).isTrue()
    assertThat(child.path()).isEqualTo("kit build")
    assertThat(root.children().size()).isEqualTo(1)
    assertThat(root.findChild("build") === child).isTrue()
    assertThat(child.argDefs().size()).isEqualTo(1)
    assertThat(child.findShort('l') != null).isTrue()
}

@Test
fun chainedAttachKeepsDeclarationOrder() {
    val a = Command("a", "A")
    val b = Command("b", "B")
    val c = Command("c", "C")
    val root = Command("kit", "Kit").subcommand(a).subcommand(b).subcommand(c)
    assertThat(root.name).isEqualTo("kit")
    assertThat(root.children().size()).isEqualTo(3)
    assertThat(root.children()[0].name).isEqualTo("a")
    assertThat(root.children()[1].name).isEqualTo("b")
    assertThat(root.children()[2].name).isEqualTo("c")
    assertThat(c.path()).isEqualTo("kit c")
}

@Test
fun subcommandsAttachesAnArray() {
    val a = Command("a", "A")
    val b = Command("b", "B").alias("bee")
    val root = Command("kit", "Kit")
    val returned = root.subcommands(arrayOf(a, b))
    assertThat(returned === root).isTrue()
    assertThat(root.children().size()).isEqualTo(2)
    assertThat(root.findChild("bee") === b).isTrue()
    assertThat(a.parent === root).isTrue()
    assertThat(b.path()).isEqualTo("kit b")
    val empty = Command("e", "E").subcommands(arrayOf<Command>())
    assertThat(empty.children().size()).isEqualTo(0)
    val more = Command("m", "M").subcommands(arrayOf(Command("x", "X"))).subcommand(Command("y", "Y"))
    assertThat(more.children().size()).isEqualTo(2)
}

@Test
fun nestingBuiltBottomUp() {
    val leaf = Command("symbols", "Symbols")
    val group = Command("query", "Query").subcommand(leaf)
    assertThat(leaf.path()).isEqualTo("query symbols")
    val root = Command("kit", "Kit").subcommand(group)
    assertThat(leaf.path()).isEqualTo("kit query symbols")
    assertThat(group.path()).isEqualTo("kit query")
    assertThat(leaf.parent === group).isTrue()
    assertThat(group.parent === root).isTrue()
    assertThat(root.findChild("query")!!.findChild("symbols") === leaf).isTrue()
}

@Test
fun globalsFollowLateAttachment() {
    val gColor = option("color", "Color", stringP).short('c').global()
    val notGlobal = flag("plain", "Plain").short('n')
    val leaf = Command("leaf", "Leaf")
    val group = Command("group", "Group").arg(gColor).arg(notGlobal).subcommand(leaf)
    // The group is still standalone: its own global already reaches the leaf, the root's does not.
    assertThat(leaf.findLong("color") != null).isTrue()
    val root = Command("kit", "Kit")
    val rootGlobal = flag("verbose", "V").short('v').global()
    root.arg(rootGlobal)
    assertThat(leaf.findLong("verbose") == null).isTrue()
    root.subcommand(group)
    assertThat(leaf.findLong("verbose") != null).isTrue()
    assertThat(leaf.findShort('v') != null).isTrue()
    assertThat(leaf.findShort('c') != null).isTrue()
    assertThat(leaf.findLong("plain") == null).isTrue()
    assertThat(group.findLong("verbose") != null).isTrue()
    assertThat(leaf.visibleDefs().size()).isEqualTo(2)
    assertThat(root.findLong("color") == null).isTrue()
}

@Test
fun creatingSubcommandStillReturnsTheChild() {
    val root = Command("kit", "Kit")
    val made = root.subcommand("made", "Made")
    assertThat(made === root).isFalse()
    assertThat(made.parent === root).isTrue()
    assertThat(made.path()).isEqualTo("kit made")
    val attached = Command("attached", "Attached")
    root.subcommand(attached)
    assertThat(root.children().size()).isEqualTo(2)
    assertThat(root.children()[0] === made).isTrue()
    assertThat(root.children()[1] === attached).isTrue()
}

@Test
fun attachingTwiceOrCyclicallyFails() {
    val child = Command("child", "Child")
    val root = Command("kit", "Kit").subcommand(child)
    assertThat(argError { Command("other", "Other").subcommand(child) })
        .isEqualTo("command 'child' is already a subcommand of 'kit'")
    assertThat(argError { root.subcommand(child) })
        .isEqualTo("command 'child' is already a subcommand of 'kit'")
    assertThat(argError { root.subcommands(arrayOf(Command("fresh", "Fresh"), child)) })
        .isEqualTo("command 'child' is already a subcommand of 'kit'")
    assertThat(root.children().size()).isEqualTo(2)
    val solo = Command("solo", "Solo")
    assertThat(argError { solo.subcommand(solo) })
        .isEqualTo("command 'solo' cannot be attached to 'solo': it would contain itself")
    assertThat(solo.children().size()).isEqualTo(0)
    assertThat(solo.parent == null).isTrue()
    val grand = Command("grand", "Grand")
    val top = Command("top", "Top").subcommand(Command("mid", "Mid").subcommand(grand))
    assertThat(argError { grand.subcommand(top) })
        .isEqualTo("command 'top' cannot be attached to 'top mid grand': it would contain itself")
    assertThat(top.parent == null).isTrue()
    assertThat(grand.children().size()).isEqualTo(0)
}

@Test
fun duplicateSiblingNamesAndAliasesFail() {
    val root = Command("kit", "Kit").subcommand(Command("build", "Build").alias("b"))
    assertThat(argError { root.subcommand(Command("build", "Again")) })
        .isEqualTo("command 'kit' already has a subcommand named 'build'")
    assertThat(argError { root.subcommand("build", "Again") })
        .isEqualTo("command 'kit' already has a subcommand named 'build'")
    assertThat(argError { root.subcommand(Command("b", "Alias clash")) })
        .isEqualTo("command 'kit' already has a subcommand named 'b'")
    assertThat(argError { root.subcommand(Command("other", "Other").alias("b")) })
        .isEqualTo("command 'kit' already has a subcommand named 'b'")
    assertThat(argError { root.subcommand(Command("other", "Other").alias("build")) })
        .isEqualTo("command 'kit' already has a subcommand named 'build'")
    assertThat(argError { root.subcommands(arrayOf(Command("x", "X"), Command("x", "X again"))) })
        .isEqualTo("command 'kit' already has a subcommand named 'x'")
    // An alias given after attachment is checked against the siblings too.
    val late = Command("late", "Late")
    root.subcommand(late)
    assertThat(argError { late.alias("b") })
        .isEqualTo("command 'kit' already has a subcommand named 'b'")
    assertThat(argError { late.alias("kit-late").alias("build") })
        .isEqualTo("command 'kit' already has a subcommand named 'build'")
    assertThat(late.aliases().size()).isEqualTo(1)
    // The same name under different parents is fine.
    val other = Command("other", "Other").subcommand(Command("build", "Other build"))
    assertThat(other.findChild("build") != null).isTrue()
    assertThat(root.children().size()).isEqualTo(3)
}
