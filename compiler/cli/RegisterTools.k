// Declares the `kit` tool subcommands (doc, fmt, new, lsp) on the root command.

import kit.collection.*
import kit.console.*
import kit.core.*

fun registerToolCommands(root: Command) {
    registerDoc(root)
    registerFmt(root)
    registerNew(root)
    registerLsp(root)
}

private fun registerDoc(root: Command) {
    val all = flag("all", "Include private and internal declarations").short('a')
    val json = flag("json", "Print JSON instead of text")
    val path =
        option(
            "path", "Project, .k file or directory to document (default: the working directory)",
            stringValue
        )
            .short('p')
            .value("PATH")
            .hint(ValueHint.File)
    val query =
        positional("QUERY", "A package, symbol or Type.member (default: an overview)", stringValue)
    root.subcommand("doc", "Show API documentation for a project, package or symbol")
        .args(arrayOf(all, json, path, query))
        .example("kit doc")
        .example("kit doc kit.collection")
        .example("kit doc --json ArrayList.add")
        .action { m -> cmdDoc(m.get(all), m.get(json), m.get(path), m.get(query)) }
}

private fun registerFmt(root: Command) {
    val fix = flag("fix", "Apply safe semantic fixes before formatting")
    val check = flag("check", "Print each file that would change and exit 1 if any")
    val diff = flag("diff", "Print unified diffs instead of writing")
    val stdin = flag("stdin", "Read standard input and write the result to standard output")
    val stdout = flag("stdout", "Print one file to standard output without writing it")
    val paths =
        positional(
            "path", "Files, directories or kit.toml (default: the project or .)", stringValue
        )
            .value("PATH")
            .hint(ValueHint.File)
            .many()
    root.subcommand(
        "fmt", "Format .k files in place (default: the project or the working directory)"
    )
        .args(arrayOf(fix, check, diff, stdin, stdout, paths))
        .example("kit fmt --check")
        .example("kit fmt --diff src/Main.k")
        .example("kit fmt --stdin")
        .action { m ->
            cmdFmt(m.get(check), m.get(diff), m.get(stdin), m.get(stdout), m.get(fix), m.get(paths))
        }
}

private fun registerNew(root: Command) {
    val kind =
        positional(
            "KIND", "What to create: app or lib",
            choiceValue(arrayOf("app", "lib"), arrayOf("app", "lib"))
        ).required()
    val name =
        positional("NAME", "The module name and the directory to create", stringValue).required()
    root.subcommand("new", "Create a project in the directory NAME")
        .args(arrayOf(kind, name))
        .example("kit new app hello")
        .example("kit new lib mylib")
        .action { m -> cmdNew(m.get(kind), m.get(name)) }
}

private fun registerLsp(root: Command) {
    val stdio = flag("stdio", "Use standard input and output (the default and only transport)")
    root.subcommand("lsp", "Run the language server over standard input and output")
        .args(arrayOf(stdio))
        .action { m -> cmdLsp() }
}
