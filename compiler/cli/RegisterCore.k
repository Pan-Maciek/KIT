// The `kit` core subcommands (version, run, build, test, check, ir) as standalone command values that
// `buildKitApp()` in Main.k attaches to the root. Argument handles are private top-level values of this
// file, the bodies are functions in Commands.k. Top-level initialisation is lazy per file, so a command
// value may use argument values and body functions, but two files must never refer to each other's values.

import kit.collection.*
import kit.console.*
import kit.core.*

private fun toList(items: List<String>): ArrayList<String> {
    val out = ArrayList<String>()
    for (s in items) out.add(s)
    return out
}

private val versionJson = flag("json", "Print {\"version\": ..., \"arch\": ...} as JSON")

val versionCmd: Command =
    Command("version", "Print the kit version")
        .args(arrayOf(versionJson))
        .example("kit version")
        .example("kit version --json")
        .action { m -> versionCommand(m.get(versionJson)) }

private val runInputs =
    positional(
        "input", "Source files, module images or a project, then arguments of the function",
        stringValue
    )
        .value("INPUT")
        .hint(ValueHint.File)
        .many()
private val runEntry = option("entry", "The function to run (default: main)", stringValue).value("NAME")
private val runWithTests = flag("with-tests", "Also compile the test directories of a project into it")
private val runGcStress = flag("gc-stress", "Collect at every allocation (also KIT_GC_STRESS=1)")
private val runGcStats = flag("gc-stats", "Print GC statistics to stderr")
private val runSizeParser: (String) -> InvalidValue!Long = { s -> try parseByteCount(s) }
private val runHeapSize = option("heap-size", "The initial heap size", runSizeParser).value("BYTES")
private val runMaxHeap = option("max-heap", "The maximum heap size", runSizeParser).value("BYTES")
private val runLogParser: (String) -> InvalidChoice!Int = { s -> try parseLogSpec(s) }
private val runLog =
    option(
        "log",
        "Log collections (gc) and compilations (jit) to stderr: gc, jit or all, comma separated (also KIT_LOG)",
        runLogParser
    )
        .value("TAGS")
        .choices(arrayOf("gc", "jit", "all"))
        .many()

val runCmd: Command =
    Command("run", "Run a function (default: main)")
        .longAbout(
            "Runs a function of .k files (compiled together into one module), .kimg module images " +
                "(several are linked into one program) or a kit.toml project; without inputs, the project in " +
                "the current directory. The first word that is not another input of the same kind starts the " +
                "arguments of the function, as does everything after `--`.\n\n" +
                "KIT_JIT_DUMP=fn|* prints the machine code compiled for a function."
        )
        .args(
            arrayOf(
                runInputs, runEntry, runWithTests, runGcStress, runGcStats, runHeapSize, runMaxHeap,
                runLog
            )
        )
        .trailing("args")
        .example("kit run hello.k")
        .example("kit run app.k --entry other -- first second")
        .example("kit run --gc-stats --log gc,jit app.k")
        .example("kit run --with-tests .")
        .action { m ->
            var flags = 0
            if (m.get(runGcStress)) flags = flags or 1
            if (m.get(runGcStats)) flags = flags or 2
            for (bits in m.get(runLog)) flags = flags or bits
            runCommand(
                m.get(runInputs), m.get(runEntry) ?: "", m.get(runWithTests), flags,
                m.get(runHeapSize) ?: 0L, m.get(runMaxHeap) ?: 0L, m.trailing()
            )
        }

private val buildInputs =
    positional("input", "Source files, module images or a project", stringValue)
        .value("FILE")
        .hint(ValueHint.File)
        .many()
private val buildOutput =
    option("output", "The file to write (required unless the input is a project)", stringValue)
        .short('o')
        .value("OUT")
        .hint(ValueHint.File)
private val buildImageOnly =
    flag("image-only", "Write just the module image (run it with `kit run OUT.kimg`)")

val buildCmd: Command =
    Command("build", "Build a self-contained executable")
        .longAbout(
            "Builds a self-contained executable OUT from .k files, module images or a project; without " +
                "inputs, the project in the current directory. A project may omit -o: OUT is then NAME, " +
                "NAME.kimg or NAME.klib in the current directory, after the module's name. A library " +
                "project (kind = \"library\") builds a .klib bundle instead."
        )
        .args(arrayOf(buildInputs, buildOutput, buildImageOnly))
        .example("kit build hello.k -o hello")
        .example("kit build")
        .example("kit build --image-only app.k -o app.kimg")
        .action { m ->
            buildCommand(toList(m.get(buildInputs)), m.get(buildOutput) ?: "", m.get(buildImageOnly))
        }

private val testPaths =
    positional("path", "The .k files or the project to test (default: .)", stringValue)
        .value("PATH")
        .hint(ValueHint.File)
        .many()
private val testFilter =
    option("filter", "Run only the tests whose name contains TEXT", stringValue).value("TEXT")
private val testGcStress = flag("gc-stress", "Collect at every allocation")
private val testList = flag("list", "Print each test as NAME, a tab, then FILE:LINE, without running it")
private val testJson =
    flag("json", "Print one JSON object (the results, or the error) instead of PASS/FAIL lines")

val testCmd: Command =
    Command("test", "Run the @Test functions of .k files or of a project")
        .args(arrayOf(testPaths, testFilter, testGcStress, testList, testJson))
        .example("kit test")
        .example("kit test --filter parse tests/ParserTest.k")
        .example("kit test --list --json")
        .action { m ->
            testCommand(
                toList(m.get(testPaths)), m.get(testFilter) ?: "", m.get(testGcStress),
                m.get(testList), m.get(testJson)
            )
        }

private val checkFiles =
    positional(
        "file", "Source files, module images or a project (default: the project in .)",
        stringValue
    )
        .value("FILE")
        .hint(ValueHint.File)
        .many()
private val checkAsModule = flag("module", "Check all the files together as one module")
private val checkWithTests = flag("with-tests", "Also compile the test directories of a project into it")
private val checkJson = flag("json", "Print {\"ok\": BOOL, \"diagnostics\": [...]} and nothing else")

val checkCmd: Command =
    Command("check", "Compile or verify")
        .args(arrayOf(checkFiles, checkAsModule, checkWithTests, checkJson))
        .example("kit check")
        .example("kit check a.k b.k")
        .example("kit check --module --json a.k b.k")
        .action { m ->
            checkCommand(
                toList(m.get(checkFiles)), m.get(checkAsModule), m.get(checkWithTests), m.get(checkJson)
            )
        }

private val inspectCode = flag("code", "Print the code of each function").short('c')
private val inspectVerbose = flag("verbose", "Print every section in detail").short('v')
private val inspectSummary = flag("summary", "Print only a summary").short('s')
private val inspectFile =
    positional("file", "The .kimg module image", stringValue).value("FILE.kimg").hint(ValueHint.File).required()
private val inspectName = positional(
    "name", "Only the functions and types whose name contains NAME", stringValue
).value("NAME")

private val inspectCmd: Command =
    Command("inspect", "Inspect a binary .kimg module")
        .args(arrayOf(inspectCode, inspectVerbose, inspectSummary, inspectFile, inspectName))
        .example("kit ir inspect app.kimg")
        .example("kit ir inspect -c app.kimg main")
        .action { m ->
            irInspectCommand(
                m.get(inspectCode), m.get(inspectVerbose), m.get(inspectSummary), m.get(inspectFile),
                m.get(inspectName) ?: ""
            )
        }

val irCmd: Command =
    Command("ir", "Inspect the intermediate representation").subcommand(inspectCmd)
