// The `kit` tool subcommands (doc, fmt, new, lsp) as standalone command values that `buildKitApp()` in
// Main.k attaches to the root. Argument handles are private top-level values of this file.

import kit.collection.*
import kit.console.*
import kit.core.*

private val docAll = flag("all", "Include private and internal declarations").short('a')
private val docJson = flag("json", "Print JSON instead of text")
private val docPath =
    option(
        "path", "Project, .k file or directory to document (default: the working directory)",
        stringValue
    )
        .short('p')
        .value("PATH")
        .hint(ValueHint.File)
private val docQuery =
    positional("QUERY", "A package, symbol or Type.member (default: an overview)", stringValue)

val docCmd: Command =
    Command("doc", "Show API documentation for a project, package or symbol")
        .args(arrayOf(docAll, docJson, docPath, docQuery))
        .example("kit doc")
        .example("kit doc kit.collection")
        .example("kit doc --json ArrayList.add")
        .action { m -> cmdDoc(m.get(docAll), m.get(docJson), m.get(docPath), m.get(docQuery)) }

private val fmtFix = flag("fix", "Apply safe semantic fixes before formatting")
private val fmtCheck = flag("check", "Print each file that would change and exit 1 if any")
private val fmtDiff = flag("diff", "Print unified diffs instead of writing")
private val fmtStdin = flag("stdin", "Read standard input and write the result to standard output")
private val fmtStdout = flag("stdout", "Print one file to standard output without writing it")
private val fmtPaths =
    positional(
        "path", "Files, directories or kit.toml (default: the project or .)", stringValue
    )
        .value("PATH")
        .hint(ValueHint.File)
        .many()

val fmtCmd: Command =
    Command("fmt", "Format .k files in place (default: the project or the working directory)")
        .args(arrayOf(fmtFix, fmtCheck, fmtDiff, fmtStdin, fmtStdout, fmtPaths))
        .example("kit fmt --check")
        .example("kit fmt --diff src/Main.k")
        .example("kit fmt --stdin")
        .action { m ->
            cmdFmt(
                m.get(fmtCheck), m.get(fmtDiff), m.get(fmtStdin), m.get(fmtStdout), m.get(fmtFix),
                m.get(fmtPaths)
            )
        }

private val newKind =
    positional(
        "KIND", "What to create: app or lib",
        choiceValue(arrayOf("app", "lib"), arrayOf("app", "lib"))
    ).required()
private val newName =
    positional("NAME", "The module name and the directory to create", stringValue).required()

val newCmd: Command =
    Command("new", "Create a project in the directory NAME")
        .args(arrayOf(newKind, newName))
        .example("kit new app hello")
        .example("kit new lib mylib")
        .action { m -> cmdNew(m.get(newKind), m.get(newName)) }

private val lspStdio = flag("stdio", "Use standard input and output (the default and only transport)")

val lspCmd: Command =
    Command("lsp", "Run the language server over standard input and output")
        .args(arrayOf(lspStdio))
        .action { m -> cmdLsp() }
