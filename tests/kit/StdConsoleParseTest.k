// Tests for the kit.console parser (std/kit/console/Parse.k).

import kit.collection.*
import kit.console.*
import kit.core.*
import kit.test.*

val jsonF = flag("json", "Print JSON").short('j').negatable()
val verboseF = flag("verbose", "Verbose").short('v').global()
val quietF = flag("quiet", "Quiet").short('q')
val pathO = option("path", "Path", pathValue).short('p').value("PATH").default(".")
val portO = option("port", "Port", intRange(1, 65535)).short('P')
val tagsO = option("tag", "Tags", stringValue).short('t').many()
val reqO = option("need", "Needed", stringValue).required()
val fileP = positional("file", "Files", stringValue).many()
val oneP = positional("one", "One", stringValue).value("FILE").required()
val twoP = positional("two", "Two", intValue)

fun app(): Command = Command("kit", "The kit").version("1.0")

fun runOf(o: ParseOutcome): Run = o as Run

fun errOf(root: Command, a: Array<String>): String {
    val o = try parse(root, a) catch {
        else -> return ex.message
    }
    return "<no error>"
}

fun checkCmd(root: Command): Command {
    val c = root.subcommand("check", "Check").alias("c")
    c.args(arrayOf(jsonF, pathO, portO, tagsO, quietF, fileP))
    c.action { m -> }
    return c
}

@Test
fun noArgsOnLeafRuns() {
    val c = Command("leaf", "Leaf").arg(jsonF).action { m -> }
    val r = runOf(try! parse(c, arrayOf<String>()))
    assertThat(r.matches.get(jsonF)).isFalse()
    assertThat(r.command.name).isEqualTo("leaf")
    assertThat(r.matches.path().size()).isEqualTo(1)
}

@Test
fun noArgsOnGroupShowsHelp() {
    val root = app()
    checkCmd(root)
    val o = try! parse(root, arrayOf<String>())
    assertThat(o is ShowHelp).isTrue()
    assertThat((o as ShowHelp).long).isFalse()
}

@Test
fun subcommandAndPath() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! parse(root, arrayOf("check")))
    assertThat(r.command.name).isEqualTo("check")
    assertThat(r.matches.path().size()).isEqualTo(2)
    assertThat(r.matches.path()[0]).isEqualTo("kit")
    assertThat(r.matches.path()[1]).isEqualTo("check")
}

@Test
fun subcommandAlias() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! parse(root, arrayOf("c", "--json")))
    assertThat(r.command.name).isEqualTo("check")
    assertThat(r.matches.get(jsonF)).isTrue()
}

@Test
fun longOptionEquals() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! parse(root, arrayOf("check", "--path=/x/y")))
    assertThat(r.matches.get(pathO)).isEqualTo("/x/y")
}

@Test
fun longOptionSeparateValue() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! parse(root, arrayOf("check", "--path", "src")))
    assertThat(r.matches.get(pathO)).isEqualTo("src")
}

@Test
fun shortOptionSeparateAndAttached() {
    val root = app()
    checkCmd(root)
    val a = runOf(try! parse(root, arrayOf("check", "-p", "src")))
    assertThat(a.matches.get(pathO)).isEqualTo("src")
    val b = runOf(try! parse(root, arrayOf("check", "-psrc")))
    assertThat(b.matches.get(pathO)).isEqualTo("src")
}

@Test
fun optionValueMayStartWithDash() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! parse(root, arrayOf("check", "--path", "-x")))
    assertThat(r.matches.get(pathO)).isEqualTo("-x")
}

@Test
fun defaultsAreNotStored() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! parse(root, arrayOf("check")))
    assertThat(r.matches.get(pathO)).isEqualTo(".")
    assertThat(r.matches.has(pathO.def.id)).isFalse()
    assertThat(r.matches.get(portO) == null).isTrue()
    assertThat(r.matches.get(tagsO).size()).isEqualTo(0)
}

@Test
fun flagsAndClusters() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! parse(root, arrayOf("check", "-jq")))
    assertThat(r.matches.get(jsonF)).isTrue()
    assertThat(r.matches.get(quietF)).isTrue()
}

@Test
fun clusterLastTakesValue() {
    val root = app()
    checkCmd(root)
    val a = runOf(try! parse(root, arrayOf("check", "-jp", "src")))
    assertThat(a.matches.get(jsonF)).isTrue()
    assertThat(a.matches.get(pathO)).isEqualTo("src")
    val b = runOf(try! parse(root, arrayOf("check", "-jqpsrc")))
    assertThat(b.matches.get(quietF)).isTrue()
    assertThat(b.matches.get(pathO)).isEqualTo("src")
}

@Test
fun negatableFlag() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! parse(root, arrayOf("check", "--json", "--no-json")))
    assertThat(r.matches.get(jsonF)).isFalse()
    assertThat(r.matches.values(jsonF.def.id)[1]).isEqualTo("0")
    val r2 = runOf(try! parse(root, arrayOf("check", "--no-json", "--json")))
    assertThat(r2.matches.get(jsonF)).isTrue()
}

@Test
fun nonNegatableNoFlagIsUnknown() {
    val root = app()
    checkCmd(root)
    assertThat(errOf(root, arrayOf("check", "--no-quiet"))).startsWith(
        "unknown option '--no-quiet'"
    )
}

@Test
fun repeatedFlagIsHarmless() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! parse(root, arrayOf("check", "--quiet", "-q", "-qq")))
    assertThat(r.matches.get(quietF)).isTrue()
    assertThat(r.matches.count(quietF.def.id)).isEqualTo(4)
}

@Test
fun repeatedOptionIsError() {
    val root = app()
    checkCmd(root)
    assertThat(errOf(root, arrayOf("check", "--path", "a", "--path=b"))).isEqualTo(
        "the argument '--path' cannot be used multiple times"
    )
    assertThat(errOf(root, arrayOf("check", "-p", "a", "-pb"))).isEqualTo(
        "the argument '-p' cannot be used multiple times"
    )
}

@Test
fun manyOptionCollects() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! parse(root, arrayOf("check", "--tag", "a", "-tb", "--tag=c")))
    val t = r.matches.get(tagsO)
    assertThat(t.size()).isEqualTo(3)
    assertThat(t[0]).isEqualTo("a")
    assertThat(t[1]).isEqualTo("b")
    assertThat(t[2]).isEqualTo("c")
}

@Test
fun manyPositionalAbsorbsRest() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! parse(root, arrayOf("check", "a.k", "b.k", "--json", "c.k")))
    val f = r.matches.get(fileP)
    assertThat(f.size()).isEqualTo(3)
    assertThat(f[2]).isEqualTo("c.k")
    assertThat(r.matches.get(jsonF)).isTrue()
}

@Test
fun positionalsFillInOrder() {
    val c = Command("p", "P").args(arrayOf(oneP, twoP)).action { m -> }
    val r = runOf(try! parse(c, arrayOf("x", "7")))
    assertThat(r.matches.get(oneP)).isEqualTo("x")
    assertThat(r.matches.get(twoP)).isEqualTo(7)
    assertThat(errOf(c, arrayOf("x", "7", "y"))).isEqualTo("unexpected argument 'y'")
}

@Test
fun missingRequiredPositional() {
    val c = Command("p", "P").args(arrayOf(oneP, twoP)).action { m -> }
    assertThat(errOf(c, arrayOf<String>())).isEqualTo("missing required argument '<FILE>'")
}

@Test
fun missingRequiredOption() {
    val c = Command("p", "P").arg(reqO).action { m -> }
    assertThat(errOf(c, arrayOf<String>())).isEqualTo("missing required option '--need'")
    val r = runOf(try! parse(c, arrayOf("--need", "z")))
    assertThat(r.matches.get(reqO)).isEqualTo("z")
}

@Test
fun optionRequiresValue() {
    val root = app()
    checkCmd(root)
    assertThat(errOf(root, arrayOf("check", "--path"))).isEqualTo(
        "option '--path' requires a value"
    )
    assertThat(errOf(root, arrayOf("check", "-p"))).isEqualTo("option '-p' requires a value")
}

@Test
fun flagRejectsInlineValue() {
    val root = app()
    checkCmd(root)
    assertThat(errOf(root, arrayOf("check", "--json=1"))).isEqualTo(
        "option '--json' does not take a value"
    )
}

@Test
fun invalidValue() {
    val root = app()
    checkCmd(root)
    assertThat(errOf(root, arrayOf("check", "--port", "x"))).isEqualTo(
        "invalid value 'x' for '--port': expected an integer between 1 and 65535"
    )
    assertThat(errOf(root, arrayOf("check", "--port=70000"))).isEqualTo(
        "invalid value '70000' for '--port': expected an integer between 1 and 65535"
    )
    val r = runOf(try! parse(root, arrayOf("check", "--port=8080")))
    assertThat(r.matches.get(portO)).isEqualTo(8080)
}

@Test
fun invalidPositionalValue() {
    val c = Command("p", "P").args(arrayOf(oneP, twoP)).action { m -> }
    assertThat(errOf(c, arrayOf("x", "y"))).isEqualTo(
        "invalid value 'y' for '<two>': expected a number"
    )
}

@Test
fun invalidChoiceListsAllowed() {
    val names = arrayOf("fast", "slow")
    val o = option("mode", "Mode", choiceValue(names, arrayOf(1, 2))).choices(names)
    val c = Command("p", "P").arg(o).action { m -> }
    assertThat(errOf(c, arrayOf("--mode", "x"))).isEqualTo(
        "invalid value 'x' for '--mode': expected one of: fast, slow"
    )
    val r = runOf(try! parse(c, arrayOf("--mode=slow")))
    assertThat(r.matches.get(o)).isEqualTo(2)
}

@Test
fun unknownOptionSuggests() {
    val root = app()
    checkCmd(root)
    assertThat(errOf(root, arrayOf("check", "--jsno"))).isEqualTo(
        "unknown option '--jsno'; did you mean '--json'?"
    )
    assertThat(errOf(root, arrayOf("check", "--zzzzzz"))).isEqualTo("unknown option '--zzzzzz'")
    assertThat(errOf(root, arrayOf("check", "-z"))).isEqualTo("unknown option '-z'")
}

@Test
fun unknownCommandSuggests() {
    val root = app()
    checkCmd(root)
    assertThat(errOf(root, arrayOf("chek"))).isEqualTo(
        "unknown command 'chek'; did you mean 'check'?"
    )
    assertThat(errOf(root, arrayOf("zzzzzz"))).isEqualTo("unknown command 'zzzzzz'")
}

@Test
fun errorCarriesCommand() {
    val root = app()
    checkCmd(root)
    var name = "<none>"
    try parse(root, arrayOf("check", "--bad")) catch {
        else -> name = ex.command.name
    }
    assertThat(name).isEqualTo("check")
}

@Test
fun globalOptionAfterSubcommand() {
    val root = app()
    root.arg(verboseF)
    checkCmd(root)
    val a = runOf(try! parse(root, arrayOf("check", "--verbose")))
    assertThat(a.matches.get(verboseF)).isTrue()
    val b = runOf(try! parse(root, arrayOf("-v", "check")))
    assertThat(b.matches.get(verboseF)).isTrue()
    val c = runOf(try! parse(root, arrayOf("check", "-jv")))
    assertThat(c.matches.get(verboseF)).isTrue()
}

@Test
fun nonGlobalParentOptionNotInherited() {
    val root = app()
    root.arg(quietF)
    val sub = root.subcommand("sub", "Sub").action { m -> }
    assertThat(errOf(root, arrayOf("sub", "--quiet"))).startsWith("unknown option '--quiet'")
    assertThat(sub.name).isEqualTo("sub")
}

@Test
fun doubleDashMakesPositionals() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! parse(root, arrayOf("check", "--", "--json", "-x")))
    assertThat(r.matches.get(jsonF)).isFalse()
    val f = r.matches.get(fileP)
    assertThat(f.size()).isEqualTo(2)
    assertThat(f[0]).isEqualTo("--json")
}

@Test
fun doubleDashStopsSubcommandSelection() {
    val root = app()
    checkCmd(root)
    assertThat(errOf(root, arrayOf("--", "check"))).isEqualTo("unexpected argument 'check'")
}

@Test
fun trailingCollectsAfterDoubleDash() {
    val c = Command("run", "Run").arg(oneP).trailing("args").action { m -> }
    val r = runOf(try! parse(c, arrayOf("prog.k", "--", "-a", "b", "--")))
    assertThat(r.matches.get(oneP)).isEqualTo("prog.k")
    val t = r.matches.trailing()
    assertThat(t.size()).isEqualTo(3)
    assertThat(t[0]).isEqualTo("-a")
    assertThat(t[2]).isEqualTo("--")
}

@Test
fun bareDashIsPositional() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! parse(root, arrayOf("check", "-")))
    assertThat(r.matches.get(fileP)[0]).isEqualTo("-")
}

@Test
fun wordAfterPositionalIsNotSubcommand() {
    val root = app()
    val g = root.subcommand("g", "G").arg(fileP).action { m -> }
    g.subcommand("sub", "Sub").action { m -> }
    val r = runOf(try! parse(root, arrayOf("g", "a", "sub")))
    assertThat(r.command.name).isEqualTo("g")
    assertThat(r.matches.get(fileP).size()).isEqualTo(2)
}

@Test
fun builtinHelp() {
    val root = app()
    checkCmd(root)
    val s = try! parse(root, arrayOf("-h"))
    assertThat((s as ShowHelp).long).isFalse()
    assertThat(s.command.name).isEqualTo("kit")
    val l = try! parse(root, arrayOf("check", "--help"))
    assertThat((l as ShowHelp).long).isTrue()
    assertThat(l.command.name).isEqualTo("check")
}

@Test
fun helpBeatsUsageErrors() {
    val root = app()
    checkCmd(root)
    val o = try! parse(root, arrayOf("check", "--bogus", "-h"))
    assertThat(o is ShowHelp).isTrue()
    val o2 = try! parse(root, arrayOf("check", "--port", "x", "--help"))
    assertThat(o2 is ShowHelp).isTrue()
}

@Test
fun helpPseudoSubcommand() {
    val root = app()
    val check = checkCmd(root)
    check.subcommand("deep", "Deep").action { m -> }
    val a = try! parse(root, arrayOf("help"))
    assertThat((a as ShowHelp).command.name).isEqualTo("kit")
    assertThat(a.long).isFalse()
    val b = try! parse(root, arrayOf("help", "check"))
    assertThat((b as ShowHelp).command.name).isEqualTo("check")
    val c = try! parse(root, arrayOf("help", "check", "deep"))
    assertThat((c as ShowHelp).command.name).isEqualTo("deep")
    assertThat(errOf(root, arrayOf("help", "chek"))).isEqualTo(
        "unknown command 'chek'; did you mean 'check'?"
    )
}

@Test
fun declaredHelpSubcommandWins() {
    val root = app()
    root.subcommand("help", "Own help").action { m -> }
    val r = runOf(try! parse(root, arrayOf("help")))
    assertThat(r.command.name).isEqualTo("help")
}

@Test
fun builtinVersion() {
    val root = app()
    checkCmd(root)
    val a = try! parse(root, arrayOf("--version"))
    assertThat(a is ShowVersion).isTrue()
    val b = try! parse(root, arrayOf("-V"))
    assertThat((b as ShowVersion).command.name).isEqualTo("kit")
}

@Test
fun versionOnlyOnRootWithVersion() {
    val root = app()
    checkCmd(root)
    assertThat(errOf(root, arrayOf("check", "--version"))).startsWith("unknown option '--version'")
    val bare = Command("bare", "Bare").action { m -> }
    assertThat(errOf(bare, arrayOf("-V"))).isEqualTo("unknown option '-V'")
}

@Test
fun colorMode() {
    val root = app()
    checkCmd(root)
    val a = runOf(try! parse(root, arrayOf("check", "--color=never")))
    assertThat(a.colorMode == ColorMode.Never).isTrue()
    val b = runOf(try! parse(root, arrayOf("--color", "always", "check")))
    assertThat(b.colorMode == ColorMode.Always).isTrue()
    val c = runOf(try! parse(root, arrayOf("check")))
    assertThat(c.colorMode == null).isTrue()
    val d = try! parse(root, arrayOf("--help", "--color=auto"))
    assertThat(d.colorMode == ColorMode.Auto).isTrue()
    val e = try! parse(root, arrayOf("--version", "--color=never"))
    assertThat(e.colorMode == ColorMode.Never).isTrue()
}

@Test
fun colorErrors() {
    val root = app()
    checkCmd(root)
    assertThat(errOf(root, arrayOf("check", "--color=red"))).isEqualTo(
        "invalid value 'red' for '--color': expected one of: auto, always, never"
    )
    assertThat(errOf(root, arrayOf("check", "--color"))).isEqualTo(
        "option '--color' requires a value"
    )
}

@Test
fun commandParseMember() {
    val root = app()
    checkCmd(root)
    val r = runOf(try! root.parse(arrayOf("check", "--json")))
    assertThat(r.matches.get(jsonF)).isTrue()
}

@Test
fun appDeclaredOptionOverridesBuiltin() {
    val own = flag("color", "Own colour")
    val c = Command("p", "P").arg(own).action { m -> }
    val r = runOf(try! parse(c, arrayOf("--color")))
    assertThat(r.matches.get(own)).isTrue()
    assertThat(r.colorMode == null).isTrue()
}

@Test
fun requiredCheckedAcrossChain() {
    val root = app()
    root.arg(reqO)
    val sub = root.subcommand("sub", "Sub").action { m -> }
    assertThat(errOf(root, arrayOf("sub"))).isEqualTo("missing required option '--need'")
    val r = runOf(try! parse(root, arrayOf("--need", "x", "sub")))
    assertThat(r.matches.get(reqO)).isEqualTo("x")
    assertThat(sub.name).isEqualTo("sub")
}

// A tree composed bottom-up: leaves first, then the group (with its own global), then the root.
private val groupQuietF = flag("quiet", "Quiet").short('q').global()

private fun lateTree(): Command {
    val leaf = Command("leaf", "Leaf").args(arrayOf(jsonF, fileP)).action { m -> }
    val other = Command("other", "Other").alias("o").action { m -> }
    val group = Command("group", "Group").arg(groupQuietF).subcommands(arrayOf(leaf, other))
    return app().arg(verboseF).subcommand(group)
}

@Test
fun lateAttachedTreeParsesPathsAndAliases() {
    val root = lateTree()
    val r = runOf(try! parse(root, arrayOf("group", "leaf", "--json", "a.k")))
    assertThat(r.command.name).isEqualTo("leaf")
    assertThat(r.command.path()).isEqualTo("kit group leaf")
    assertThat(r.matches.path().size()).isEqualTo(3)
    assertThat(r.matches.path()[1]).isEqualTo("group")
    assertThat(r.matches.get(jsonF)).isTrue()
    assertThat(r.matches.get(fileP).size()).isEqualTo(1)
    assertThat(runOf(try! parse(root, arrayOf("group", "o"))).command.name).isEqualTo("other")
    assertThat(errOf(root, arrayOf("group", "nope"))).startsWith("unknown")
}

@Test
fun lateAttachedGlobalsAreInheritedByDescendants() {
    val root = lateTree()
    // `--verbose` is the root's global, `--quiet` the group's: both reach the leaf and `other`.
    val a = runOf(try! parse(root, arrayOf("group", "leaf", "-v", "--quiet")))
    assertThat(a.matches.get(verboseF)).isTrue()
    assertThat(a.matches.get(groupQuietF)).isTrue()
    val b = runOf(try! parse(root, arrayOf("-v", "group", "--quiet", "o")))
    assertThat(b.matches.get(verboseF)).isTrue()
    assertThat(b.matches.get(groupQuietF)).isTrue()
    assertThat(errOf(root, arrayOf("--json", "group", "leaf"))).startsWith("unknown option '--json'")
    // The group's global does not reach back up to the root.
    assertThat(errOf(root, arrayOf("--quiet", "group", "leaf"))).startsWith("unknown option '--quiet'")
}

@Test
fun lateAttachedGroupWithoutActionShowsHelp() {
    val root = lateTree()
    val o = try! parse(root, arrayOf("group"))
    assertThat(o is ShowHelp).isTrue()
    assertThat((o as ShowHelp).command.name).isEqualTo("group")
}
