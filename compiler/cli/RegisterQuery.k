// The `kit` code-intelligence subcommands (query, todos, refactor) as standalone command values that
// `buildKitApp()` in Main.k attaches to the root. `--path` and `--json` are shared by all of them, so they
// are private top-level values of this file; the bodies are functions in QueryCommand.k.

import kit.collection.*
import kit.console.*
import kit.core.*

private fun targetAbout(): String =
    "FILE:LINE:COL (1-based) or a symbol: Name, pkg.Name, Type.member or pkg.Type.member"

private val pathOpt =
    option(
        "path",
        "Project, .k file or directory to load (default: the target's file, or the working directory)",
        stringValue
    )
        .short('p')
        .value("PATH")
        .hint(ValueHint.File)
private val jsonFlag = flag("json", "Print JSON instead of text")

private fun queryOptions(path: String?, json: Boolean): QryOptions = QryOptions(path, json)

// `kit query SUB TARGET [--path P] [--json]` for the subcommands that take just a target.
private fun targetQuery(sub: String, about: String): Command {
    val target = positional("TARGET", targetAbout(), stringValue).required()
    return Command(sub, about)
        .args(arrayOf(target, pathOpt, jsonFlag))
        .example("kit query $sub src/Main.k:12:5")
        .example("kit query $sub Type.member --json")
        .action { m -> runQuery(sub, m.get(target), queryOptions(m.get(pathOpt), m.get(jsonFlag))) }
}

private val symbolsAll = flag("all", "Include std declarations and locals")
private val symbolsFilter = positional("FILTER", "Only symbols whose name contains FILTER", stringValue)

private val symbolsCmd: Command =
    Command(
        "symbols",
        "Symbols of the workspace whose name contains FILTER (outline of a .k file given as --path)"
    )
        .args(arrayOf(symbolsFilter, symbolsAll, pathOpt, jsonFlag))
        .example("kit query symbols Parser")
        .example("kit query symbols --path src/Main.k")
        .action { m ->
            val o = queryOptions(m.get(pathOpt), m.get(jsonFlag))
            o.showAll = m.get(symbolsAll)
            val f = m.get(symbolsFilter)
            runQuery("symbols", if (f == null) "" else f, o)
        }

private val diagnosticsCmd: Command =
    Command(
        "diagnostics",
        "Errors and warnings of the workspace's own sources (redundant '!!', casts, safe calls, unused imports and variables)"
    )
        .args(arrayOf(pathOpt, jsonFlag))
        .example("kit query diagnostics")
        .example("kit query diagnostics --path src --json")
        .action { m -> runQuery("diagnostics", "", queryOptions(m.get(pathOpt), m.get(jsonFlag))) }

private val refsIncludeDecl = flag("include-decl", "Also list the declaration itself")
private val refsTarget = positional("TARGET", targetAbout(), stringValue).required()

private val refsCmd: Command =
    Command("refs", "Every reference to a symbol")
        .args(arrayOf(refsTarget, refsIncludeDecl, pathOpt, jsonFlag))
        .example("kit query refs src/Main.k:12:5")
        .example("kit query refs Type.member --include-decl --json")
        .action { m ->
            val o = queryOptions(m.get(pathOpt), m.get(jsonFlag))
            o.includeDecl = m.get(refsIncludeDecl)
            runQuery("refs", m.get(refsTarget), o)
        }

val queryCmd: Command =
    Command(
        "query", "Semantic search of a project: symbols, definitions, references, diagnostics"
    )
        .subcommands(
            arrayOf(
                symbolsCmd,
                diagnosticsCmd,
                targetQuery("def", "Where a symbol is declared, its signature and documentation"),
                refsCmd,
                targetQuery("callers", "The declarations that use a symbol"),
                targetQuery("impls", "The implementations of a trait or trait member"),
                targetQuery("type", "The type, error set and type declaration at a target")
            )
        )

val todosCmd: Command =
    Command(
        "todos", "List every TODO(...) call and `TODO: text` comment in a project's own sources"
    )
        .longAbout(
            "Lists every call of the std `TODO(...)` function and every `TODO: text` comment (the same as `TODO(\"text\")`) in the workspace's own sources, sorted by location. With --json it prints {\"ok\", \"count\", \"todos\": [{\"file\", \"line\", \"col\", \"kind\", \"message\", \"text\", \"function\"}]}; kind is \"call\" or \"comment\", message the reason (\"\" for `TODO()`)."
        )
        .args(arrayOf(pathOpt, jsonFlag))
        .example("kit todos")
        .example("kit todos --path src --json")
        .action { m -> runTodos(queryOptions(m.get(pathOpt), m.get(jsonFlag))) }

private val refactorCheckOnly =
    flag("check", "List the files that would change and exit 1 if any, without writing")
private val refactorShowDiff = flag("diff", "Print unified diffs without writing")

private val renameTarget = positional("TARGET", targetAbout(), stringValue).required()
private val renameNewName = positional("NEW_NAME", "The new name of the symbol", stringValue).required()

private val renameCmd: Command =
    Command("rename", "Rename a symbol everywhere")
        .args(arrayOf(renameTarget, renameNewName, pathOpt, refactorCheckOnly, refactorShowDiff, jsonFlag))
        .example("kit refactor rename Type.member newName --diff")
        .example("kit refactor rename src/Main.k:12:5 newName --check")
        .action { m ->
            val o = queryOptions(m.get(pathOpt), m.get(jsonFlag))
            o.check = m.get(refactorCheckOnly)
            o.diff = m.get(refactorShowDiff)
            runRefactorRename(m.get(renameTarget), m.get(renameNewName), o)
        }

private val organizePaths =
    positional(
        "PATH",
        "Files, directories or kit.toml to organize (default: every source of the workspace)",
        stringValue
    )
        .hint(ValueHint.File)
        .many()

private val organizeImportsCmd: Command =
    Command("organize-imports", "Sort and prune imports")
        .args(arrayOf(organizePaths, pathOpt, refactorCheckOnly, refactorShowDiff, jsonFlag))
        .example("kit refactor organize-imports --check")
        .example("kit refactor organize-imports src/Main.k --diff")
        .action { m ->
            val o = queryOptions(m.get(pathOpt), m.get(jsonFlag))
            o.check = m.get(refactorCheckOnly)
            o.diff = m.get(refactorShowDiff)
            runRefactorOrganizeImports(m.get(organizePaths), o)
        }

private val stubTarget =
    positional(
        "TARGET", "FILE:LINE:COL (1-based) of a class, or the class name", stringValue
    ).required()

private val stubTraitCmd: Command =
    Command("stub-trait", "Stub the missing trait members of a class")
        .args(arrayOf(stubTarget, pathOpt, refactorCheckOnly, refactorShowDiff, jsonFlag))
        .example("kit refactor stub-trait src/Main.k:12:7 --diff")
        .action { m ->
            val o = queryOptions(m.get(pathOpt), m.get(jsonFlag))
            o.check = m.get(refactorCheckOnly)
            o.diff = m.get(refactorShowDiff)
            runRefactorStubTrait(m.get(stubTarget), o)
        }

val refactorCmd: Command =
    Command(
        "refactor", "Safe semantic edits: rename, organize imports, stub trait members"
    )
        .longAbout(
            "Every edit is checked with the parser and the type checker before anything is written. --check lists the files that would change (exit 1 if any); --diff prints unified diffs; neither writes. With --json it prints {\"ok\", \"changed\", \"applied\", \"files\": [{\"file\", \"diff\", \"editCount\"}]}."
        )
        .subcommands(arrayOf(renameCmd, organizeImportsCmd, stubTraitCmd))
