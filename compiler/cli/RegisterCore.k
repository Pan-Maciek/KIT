// Declares the `kit` core subcommands (version, run, build, test, check, ir) on the root command.
// Argument handles are locals of the register functions (no top-level values: lazy per-file
// initialisation would make cycles runtime errors); the bodies are in Commands.k.

import kit.collection.*
import kit.console.*
import kit.core.*

fun registerCoreCommands(root: Command) {
    registerVersion(root)
    registerRun(root)
    registerBuild(root)
    registerTest(root)
    registerCheck(root)
    registerIr(root)
}

private fun toList(items: List<String>): ArrayList<String> {
    val out = ArrayList<String>()
    for (s in items) out.add(s)
    return out
}

private fun registerVersion(root: Command) {
    val json = flag("json", "Print {\"version\": ..., \"arch\": ...} as JSON")
    root.subcommand("version", "Print the kit version")
        .args(arrayOf(json))
        .example("kit version")
        .example("kit version --json")
        .action { m -> versionCommand(m.get(json)) }
}

private fun registerRun(root: Command) {
    val inputs =
        positional(
            "input", "Source files, module images or a project, then arguments of the function",
            stringValue
        )
            .value("INPUT")
            .many()
    val entry = option("entry", "The function to run (default: main)", stringValue).value("NAME")
    val withTests = flag("with-tests", "Also compile the test directories of a project into it")
    val gcStress = flag("gc-stress", "Collect at every allocation (also KIT_GC_STRESS=1)")
    val gcStats = flag("gc-stats", "Print GC statistics to stderr")
    val sizeParser: (String) -> InvalidValue!Long = { s -> try parseByteCount(s) }
    val heapSize = option("heap-size", "The initial heap size", sizeParser).value("BYTES")
    val maxHeap = option("max-heap", "The maximum heap size", sizeParser).value("BYTES")
    val logParser: (String) -> InvalidChoice!Int = { s -> try parseLogSpec(s) }
    val log =
        option(
            "log",
            "Log collections (gc) and compilations (jit) to stderr: gc, jit or all, comma separated (also KIT_LOG)",
            logParser
        )
            .value("TAGS")
            .many()
    root.subcommand("run", "Run a function (default: main)")
        .longAbout(
            "Runs a function of .k files (compiled together into one module), .kimg module images " +
                "(several are linked into one program) or a kit.toml project; without inputs, the project in " +
                "the current directory. The first word that is not another input of the same kind starts the " +
                "arguments of the function, as does everything after `--`.\n\n" +
                "KIT_JIT_DUMP=fn|* prints the machine code compiled for a function."
        )
        .args(arrayOf(inputs, entry, withTests, gcStress, gcStats, heapSize, maxHeap, log))
        .trailing("args")
        .example("kit run hello.k")
        .example("kit run app.k --entry other -- first second")
        .example("kit run --gc-stats --log gc,jit app.k")
        .example("kit run --with-tests .")
        .action { m ->
            var flags = 0
            if (m.get(gcStress)) flags = flags or 1
            if (m.get(gcStats)) flags = flags or 2
            for (bits in m.get(log)) flags = flags or bits
            runCommand(
                m.get(inputs), m.get(entry) ?: "", m.get(withTests), flags, m.get(heapSize) ?: 0L,
                m.get(maxHeap) ?: 0L, m.trailing()
            )
        }
}

private fun registerBuild(root: Command) {
    val inputs =
        positional("input", "Source files, module images or a project", stringValue)
            .value("FILE")
            .many()
    val output =
        option("output", "The file to write (required unless the input is a project)", stringValue)
            .short('o')
            .value("OUT")
    val imageOnly =
        flag("image-only", "Write just the module image (run it with `kit run OUT.kimg`)")
    root.subcommand("build", "Build a self-contained executable")
        .longAbout(
            "Builds a self-contained executable OUT from .k files, module images or a project; without " +
                "inputs, the project in the current directory. A project may omit -o: OUT is then NAME, " +
                "NAME.kimg or NAME.klib in the current directory, after the module's name. A library " +
                "project (kind = \"library\") builds a .klib bundle instead."
        )
        .args(arrayOf(inputs, output, imageOnly))
        .example("kit build hello.k -o hello")
        .example("kit build")
        .example("kit build --image-only app.k -o app.kimg")
        .action { m -> buildCommand(toList(m.get(inputs)), m.get(output) ?: "", m.get(imageOnly)) }
}

private fun registerTest(root: Command) {
    val paths =
        positional("path", "The .k files or the project to test (default: .)", stringValue)
            .value("PATH")
            .many()
    val filter =
        option("filter", "Run only the tests whose name contains TEXT", stringValue).value("TEXT")
    val gcStress = flag("gc-stress", "Collect at every allocation")
    val list = flag("list", "Print each test as NAME, a tab, then FILE:LINE, without running it")
    val json =
        flag("json", "Print one JSON object (the results, or the error) instead of PASS/FAIL lines")
    root.subcommand("test", "Run the @Test functions of .k files or of a project")
        .args(arrayOf(paths, filter, gcStress, list, json))
        .example("kit test")
        .example("kit test --filter parse tests/ParserTest.k")
        .example("kit test --list --json")
        .action { m ->
            testCommand(
                toList(m.get(paths)), m.get(filter) ?: "", m.get(gcStress), m.get(list), m.get(json)
            )
        }
}

private fun registerCheck(root: Command) {
    val files =
        positional(
            "file", "Source files, module images or a project (default: the project in .)",
            stringValue
        )
            .value("FILE")
            .many()
    val asModule = flag("module", "Check all the files together as one module")
    val withTests = flag("with-tests", "Also compile the test directories of a project into it")
    val json = flag("json", "Print {\"ok\": BOOL, \"diagnostics\": [...]} and nothing else")
    root.subcommand("check", "Compile or verify")
        .args(arrayOf(files, asModule, withTests, json))
        .example("kit check")
        .example("kit check a.k b.k")
        .example("kit check --module --json a.k b.k")
        .action { m ->
            checkCommand(toList(m.get(files)), m.get(asModule), m.get(withTests), m.get(json))
        }
}

private fun registerIr(root: Command) {
    val ir = root.subcommand("ir", "Inspect the intermediate representation")
    val code = flag("code", "Print the code of each function").short('c')
    val verbose = flag("verbose", "Print every section in detail").short('v')
    val summary = flag("summary", "Print only a summary").short('s')
    val file =
        positional("file", "The .kimg module image", stringValue).value("FILE.kimg").required()
    val name = positional(
        "name", "Only the functions and types whose name contains NAME", stringValue
    ).value("NAME")
    ir.subcommand("inspect", "Inspect a binary .kimg module")
        .args(arrayOf(code, verbose, summary, file, name))
        .example("kit ir inspect app.kimg")
        .example("kit ir inspect -c app.kimg main")
        .action { m ->
            irInspectCommand(
                m.get(code), m.get(verbose), m.get(summary), m.get(file), m.get(name) ?: ""
            )
        }
}
