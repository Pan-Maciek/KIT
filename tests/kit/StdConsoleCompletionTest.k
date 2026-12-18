// Tests for kit.console shell completion (Completion*.k): the dynamic `completeWords`, the
// generated bash, zsh and fish scripts (key fragments) and the built-in `completions` command.

import kit.collection.*
import kit.console.*
import kit.core.*
import kit.test.*

private fun hosts(): ArrayList<String> {
    val l = ArrayList<String>()
    l.add("localhost")
    l.add("lobby")
    l.add("other")
    return l
}

private fun envs(): ArrayList<String> {
    val l = ArrayList<String>()
    l.add("staging")
    l.add("production")
    return l
}

// A root `demo` with a global flag and a hidden global flag, `build` (alias `b`) with every
// kind of argument, `serve` with custom completers, `remote` with children and a hidden command.
private fun app(): Command {
    val verbose = flag("verbose", "Print more").short('v').global()
    val secret = flag("secret", "Not shown").hidden().global()
    val build = Command("build", "Build the project").alias("b")
    build.args(
        arrayOf(
            option("target", "Build target", stringValue)
                .short('t')
                .choices(arrayOf("debug", "release")),
            option("out", "Output file", stringValue).short('o').hint(ValueHint.File),
            flag("json", "Print JSON"), flag("cache", "Use the cache").negatable(),
            option("define", "Define a symbol", stringValue).short('D').value("KEY").many(),
            positional("files", "Sources", stringValue).hint(ValueHint.File).many()
        )
    )
    val serve = Command("serve", "Run the server (it's [fast]: yes)")
    serve.args(
        arrayOf(
            option("port", "Port", intRange(1, 65535)),
            option("host", "Host name", stringValue).complete { p -> hosts() },
            option("mode", "Run mode", choiceValue(arrayOf("dev", "prod"), arrayOf(1, 2))),
            positional("env", "Environment", stringValue).complete { p -> envs() }.required()
        )
    )
    val remote =
        Command("remote", "Manage remotes")
            .subcommand(
                Command("add", "Add a remote").arg(positional("name", "Remote name", stringValue))
            )
            .subcommand(Command("list", "List the remotes").alias("ls"))
    val hide = Command("hide", "Hidden helper").hidden().arg(flag("zzz", "Never shown"))
    return Command("demo", "A demo")
        .version("1.0")
        .arg(verbose)
        .arg(secret)
        .subcommands(arrayOf(build, serve, remote, hide))
}

private fun values(cs: ArrayList<Candidate>): String {
    val parts = ArrayList<String>()
    for (i in 0..cs.size() - 1) parts.add(cs[i].value)
    return joinToString(parts, ",")
}

private fun complete(words: Array<String>): String = values(completeWords(app(), words))

private fun has(text: String, part: String): Boolean = text.indexOf(part) >= 0

@Test
fun completesSubcommandsAndAliasesWithoutHiddenOnes() {
    assertThat(complete(arrayOf(""))).isEqualTo("build,b,serve,remote")
    assertThat(complete(arrayOf("b"))).isEqualTo("build,b")
    assertThat(complete(arrayOf("se"))).isEqualTo("serve")
    assertThat(complete(arrayOf("remote", ""))).isEqualTo("add,list,ls")
    assertThat(complete(arrayOf("nope", ""))).isEqualTo("")
    val cs = completeWords(app(), arrayOf("se"))
    assertThat(cs[0].description).isEqualTo("Run the server (it's [fast]: yes)")
}

@Test
fun completesOptionNamesWithShortFormsGlobalsAndBuiltins() {
    val all = complete(arrayOf("build", "-"))
    assertThat(all).isEqualTo(
        "-t,--target,-o,--out,--json,--cache,--no-cache,-D,--define,-v,--verbose,--color,-h,--help"
    )
    assertThat(complete(arrayOf("build", "--t"))).isEqualTo("--target")
    assertThat(complete(arrayOf("b", "--no"))).isEqualTo("--no-cache")
    assertThat(complete(arrayOf("-"))).isEqualTo("-v,--verbose,--color,-h,--help,-V,--version")
    assertThat(complete(arrayOf("remote", "add", "--ver"))).isEqualTo("--verbose")
    assertThat(complete(arrayOf("hide", "--z"))).isEqualTo("--zzz")
    assertThat(complete(arrayOf("serve", "--s"))).isEqualTo("")
}

@Test
fun optionsAlreadyUsedAreNotRepeatedUnlessMany() {
    assertThat(complete(arrayOf("build", "--json", "--j"))).isEqualTo("")
    assertThat(complete(arrayOf("build", "-D", "x=1", "-D", "y=2", "--d"))).isEqualTo("--define")
    assertThat(complete(arrayOf("build", "--cache", "--no"))).isEqualTo("")
    assertThat(complete(arrayOf("build", "-t", "debug", "--t"))).isEqualTo("")
    assertThat(has(complete(arrayOf("build", "--json", "-")), "--json")).isFalse()
    assertThat(has(complete(arrayOf("--verbose", "-")), "--verbose")).isFalse()
}

@Test
fun optionValuesComeFromChoices() {
    assertThat(complete(arrayOf("build", "--target", ""))).isEqualTo("debug,release")
    assertThat(complete(arrayOf("build", "--target", "re"))).isEqualTo("release")
    assertThat(complete(arrayOf("build", "-t", ""))).isEqualTo("debug,release")
    assertThat(complete(arrayOf("build", "--target=re"))).isEqualTo("--target=release")
    assertThat(complete(arrayOf("--color", ""))).isEqualTo("auto,always,never")
    assertThat(complete(arrayOf("build", "--color=n"))).isEqualTo("--color=never")
    assertThat(complete(arrayOf("serve", "--mode", ""))).isEqualTo("dev,prod")
}

@Test
fun optionValueIsConsumedAndNotTakenAsASubcommandOrPositional() {
    assertThat(complete(arrayOf("--color", "never", ""))).isEqualTo("build,b,serve,remote")
    assertThat(complete(arrayOf("serve", "--port", "8080", "--h"))).isEqualTo("--host,--help")
    assertThat(complete(arrayOf("build", "-t", "debug", ""))).isEqualTo("")
    assertThat(complete(arrayOf("build", "-tdebug", "--j"))).isEqualTo("--json")
}

@Test
fun customCompletersAreFilteredByThePrefix() {
    assertThat(complete(arrayOf("serve", "--host", ""))).isEqualTo("localhost,lobby,other")
    assertThat(complete(arrayOf("serve", "--host", "lo"))).isEqualTo("localhost,lobby")
    assertThat(complete(arrayOf("serve", "--host=ot"))).isEqualTo("--host=other")
    assertThat(complete(arrayOf("serve", "st"))).isEqualTo("staging")
    assertThat(complete(arrayOf("serve", ""))).isEqualTo("staging,production")
    // The completer can be set before `.many()` and still applies.
    val o = option("tag", "Tag", stringValue).complete { p -> hosts() }.many()
    assertThat(o.def.hint == ValueHint.Custom).isTrue()
    assertThat(o.def.completer != null).isTrue()
}

@Test
fun fileDirAndPlainHintsLeaveCompletionToTheShell() {
    assertThat(complete(arrayOf("build", "--out", ""))).isEqualTo("")
    assertThat(complete(arrayOf("build", ""))).isEqualTo("")
    assertThat(complete(arrayOf("build", "a.k", "b"))).isEqualTo("")
    assertThat(complete(arrayOf("serve", "--port", ""))).isEqualTo("")
}

@Test
fun positionalsAfterAWordBlockSubcommandsAndDashDashEndsOptions() {
    assertThat(complete(arrayOf("remote", "x", ""))).isEqualTo("")
    assertThat(complete(arrayOf("build", "--", "-"))).isEqualTo("")
    assertThat(complete(arrayOf("serve", "prod", ""))).isEqualTo("")
    // No words at all is the same as one empty word.
    assertThat(values(completeWords(app(), arrayOf()))).isEqualTo("build,b,serve,remote")
}

@Test
fun choiceValueParsersExposeTheirNamesAndChoicesSetTheHint() {
    val o = option("mode", "Run mode", choiceValue(arrayOf("x", "y"), arrayOf(1, 2)))
    assertThat(o.def.hint == ValueHint.Choices).isTrue()
    assertThat(joinToString(o.def.choices, ",")).isEqualTo("x,y")
    val p = positional("kind", "Kind", stringValue).choices(arrayOf("a", "b")).required()
    assertThat(p.def.hint == ValueHint.Choices).isTrue()
    assertThat(joinToString(p.def.choices, ",")).isEqualTo("a,b")
    val plain = option("n", "N", intRange(1, 5))
    assertThat(plain.def.hint == ValueHint.None).isTrue()
}

@Test
fun parsesShellNames() {
    assertThat(try? parseShell("bash") == Shell.Bash).isTrue()
    assertThat(try? parseShell("zsh") == Shell.Zsh).isTrue()
    assertThat(try? parseShell("fish") == Shell.Fish).isTrue()
    assertThat(try? parseShell("powershell") == null).isTrue()
}

@Test
fun bashScriptHasTablesAndHints() {
    val s = completionScript(app(), Shell.Bash)
    assertThat(s.startsWith("# bash completion for demo")).isTrue()
    assertThat(has(s, "complete -F _demo demo\n")).isTrue()
    assertThat(has(s, "demo:build|demo:b) cmd=demo__build; npos=0 ;;")).isTrue()
    assertThat(
        has(s, "demo__remote:list|demo__remote:ls) cmd=demo__remote__list; npos=0 ;;")
    ).isTrue()
    assertThat(has(s, "demo__build:--target) _demo_words 'debug release' ;;")).isTrue()
    assertThat(has(s, "demo__build:-o|demo__build:--out) _demo_files ;;")).isTrue()
    assertThat(has(s, "demo__serve:--host) _demo_dynamic ;;")).isTrue()
    assertThat(has(s, "demo__serve:--mode) _demo_words 'dev prod' ;;")).isTrue()
    assertThat(has(s, "demo__build:*) _demo_files ;;")).isTrue()
    assertThat(has(s, "demo__serve:0) _demo_dynamic ;;")).isTrue()
    assertThat(has(s, "demo:0) _demo_words 'build b serve remote' ;;")).isTrue()
    assertThat(has(s, "demo__remote:0) _demo_words 'add list ls' ;;")).isTrue()
    assertThat(
        has(
            s,
            "demo__build) _demo_words '-t --target -o --out --json --cache --no-cache -D --define -v --verbose --color -h --help' ;;"
        )
    ).isTrue()
    assertThat(has(s, "demo __complete -- ")).isTrue()
    assertThat(has(s, "hide")).isFalse()
    assertThat(has(s, "--secret")).isFalse()
    assertThat(has(s, "zzz")).isFalse()
}

@Test
fun zshScriptHasSpecsDescriptionsAndEscapes() {
    val s = completionScript(app(), Shell.Zsh)
    assertThat(s.startsWith("#compdef demo\n")).isTrue()
    assertThat(has(s, "_demo__build() {\n    _arguments \\\n")).isTrue()
    assertThat(has(s, "'(-t --target)-t+[Build target]:VALUE:(debug release)'")).isTrue()
    assertThat(has(s, "'(-t --target)--target=[Build target]:VALUE:(debug release)'")).isTrue()
    assertThat(has(s, "'(-o --out)--out=[Output file]:VALUE:_files'")).isTrue()
    assertThat(has(s, "'(--cache --no-cache)--no-cache[Use the cache]'")).isTrue()
    assertThat(has(s, "'*-D+[Define a symbol]:KEY:'")).isTrue()
    assertThat(has(s, "'*:files:_files'")).isTrue()
    assertThat(has(s, "'(--host)--host=[Host name]:VALUE:_demo_custom_values'")).isTrue()
    assertThat(has(s, "'1:env:_demo_custom_values'")).isTrue()
    assertThat(has(s, "'--color=")).isFalse()
    assertThat(
        has(
            s,
            "'(--color)--color=[When to use colors (auto, always, never)]:WHEN:(auto always never)'"
        )
    ).isTrue()
    assertThat(has(s, "'build:Build the project'")).isTrue()
    assertThat(has(s, "'b:Build the project'")).isTrue()
    assertThat(has(s, "'serve:Run the server (it'\\''s [fast]: yes)'")).isTrue()
    assertThat(has(s, "[Run the server")).isFalse()
    assertThat(has(s, "build|b) _demo__build && ret=0 ;;")).isTrue()
    assertThat(has(s, "_describe -t commands 'demo remote command' commands && ret=0")).isTrue()
    assertThat(has(s, "compdef _demo demo")).isTrue()
    assertThat(has(s, "hide")).isFalse()
    assertThat(has(s, "zzz")).isFalse()
}

@Test
fun zshEscapesDescriptionsInOptionSpecs() {
    val root = Command("demo", "A demo")
    root.arg(flag("odd", "Has [brackets], a: colon and it's \$HOME"))
    val s = completionScript(root, Shell.Zsh)
    assertThat(
        has(s, "'(--odd)--odd[Has \\[brackets\\], a\\: colon and it'\\''s \\\$HOME]'")
    ).isTrue()
}

@Test
fun fishScriptHasConditionsDescriptionsAndHints() {
    val s = completionScript(app(), Shell.Fish)
    assertThat(s.startsWith("# fish completion for demo")).isTrue()
    assertThat(has(s, "complete -c demo -f\n")).isTrue()
    assertThat(
        has(s, "complete -c demo -n '__demo_pos \"\" 0' -a 'build' -d 'Build the project'\n")
    ).isTrue()
    assertThat(
        has(s, "complete -c demo -n '__demo_pos \"\" 0' -a 'b' -d 'Build the project'\n")
    ).isTrue()
    assertThat(
        has(
            s,
            "complete -c demo -n '__demo_cmd build; and __demo_fresh -s t -l target' -s t -l target -x -a 'debug release' -d 'Build target'\n"
        )
    ).isTrue()
    assertThat(has(s, "-s o -l out -r -F -d 'Output file'\n")).isTrue()
    assertThat(
        has(s, "complete -c demo -n '__demo_cmd build' -l no-cache -d 'Use the cache'\n")
    ).isTrue()
    assertThat(has(s, "-s D -l define -x -d 'Define a symbol'\n")).isTrue()
    assertThat(has(s, "complete -c demo -n '__demo_pos build 0 rest' -F\n")).isTrue()
    assertThat(has(s, "-l host -x -a '(__demo_dynamic)' -d 'Host name'\n")).isTrue()
    assertThat(
        has(s, "complete -c demo -n '__demo_pos serve 0' -f -a '(__demo_dynamic)'\n")
    ).isTrue()
    assertThat(has(s, "complete -c demo -n '__demo_under remote'")).isFalse()
    assertThat(
        has(
            s,
            "complete -c demo -n '__demo_fresh -s v -l verbose' -s v -l verbose -d 'Print more'\n"
        )
    ).isTrue()
    assertThat(has(s, "-d 'Run the server (it\\'s [fast]: yes)'")).isTrue()
    assertThat(has(s, "complete -c demo -l color -x -a 'auto always never'")).isTrue()
    assertThat(has(s, "case 'remote:list' 'remote:ls'")).isTrue()
    assertThat(has(s, "set __demo_path 'remote/list'; continue")).isTrue()
    assertThat(has(s, "hide")).isFalse()
    assertThat(has(s, "zzz")).isFalse()
}

@Test
fun completionsCommandAttachesVisibleScriptCommandAndHiddenEndpoint() {
    val root = app().completions()
    val c = root.findChild("completions")!!
    assertThat(c.hidden).isFalse()
    assertThat(c.longAbout.indexOf("source <(demo completions bash)") >= 0).isTrue()
    assertThat(c.longAbout.indexOf("demo completions zsh > ~/.zfunc/_demo") >= 0).isTrue()
    assertThat(
        c.longAbout.indexOf("demo completions fish > ~/.config/fish/completions/demo.fish") >= 0
    ).isTrue()
    val d = root.findChild("__complete")!!
    assertThat(d.hidden).isTrue()
    assertThat(complete(arrayOf("")).indexOf("completions")).isEqualTo(-1)
    assertThat(values(completeWords(root, arrayOf("comp")))).isEqualTo("completions")
    assertThat(values(completeWords(root, arrayOf("completions", "")))).isEqualTo("bash,zsh,fish")
    assertThat(values(completeWords(root, arrayOf("__")))).isEqualTo("")
    assertThat(has(helpText(root, false, Stream.forFd(1)), "__complete")).isFalse()
    assertThat(has(completionScript(root, Shell.Bash), "__complete\n")).isFalse()
    // Running them prints to the real streams; the binary-level checks are in unified_cli.cmake.
    assertThat(try? root.parse(arrayOf("completions", "bash")) != null).isTrue()
    assertThat(try? root.parse(arrayOf("completions", "nope")) == null).isTrue()
    assertThat(try? root.parse(arrayOf("completions")) == null).isTrue()
    assertThat(
        try? root.parse(arrayOf("__complete", "--", "demo", "build", "--ta")) != null
    ).isTrue()
}
