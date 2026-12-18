# `kit.console`: building CLI applications

**Status (2026-12-18): implemented in `std/kit/console/`: terminal and styling, arguments, commands,
parser, help, `run`, and shell completion. The `kit` CLI itself is built on it. User input
(section 2.6) is designed but not implemented; see section 4 for the open items.**
Companion to [tooling.md](tooling.md). The first user is the compiler itself: before this
library, `compiler/cli/Commands.kit` hand-parsed arguments and kept a hand-written usage banner.
Now each `kit` subcommand is a command value declared in `compiler/cli/Register*.kit` and composed
by `buildKitApp()` in `compiler/entry/Main.kit`.

## 1. Goals and constraints

Goal: high-quality CLI apps with little code: argument parsing, subcommands, generated help,
shell completion (bash, zsh, fish), coloured output that turns itself off when it is not
interactive, and user input.

- **Package `kit.console` inside std.** Std is already embedded in `kit` and linked into every
  program, so the compiler uses it with no new dependency. Only syntax that
  `bootstrap/kit.kimg` supports may be used. This was checked: the seed compiles the library and
  the compiler's use of it, so no seed promotion was needed.
- **No reflection and no default or named arguments**, so a derive-style API is impossible. The
  command model is built with fluent builders, and values are read through typed handles.
- **No implicit `toString`.** Colour helpers return `String`, so they work in templates.
- **Pure and testable.** `parse` and `run` take `args` and return a result. Only `main` calls
  `exitProcess`.

## 2. Layers

Each layer is usable without the ones above it.

### 2.1 Terminal

New runtime natives, wrapped in `kit.io`/`kit.console`: `isatty(fd)`, `terminalWidth()`,
`getEnv(name)` (already exists as `kit.rt.getEnv`), `setEcho(Boolean)` and a buffered
`readLine()`.

Colour is decided once per stream (`stdout` and `stderr` separately), first match wins:

1. an explicit `--color=always|never`
2. `NO_COLOR` (off), `CLICOLOR_FORCE` (on)
3. `TERM=dumb` (off)
4. whether the stream is a tty

### 2.2 Styled output

```k
out.println("${out.green("ok")} built ${out.bold(name)}")
err.println("${err.red("error:")} $msg")
```

`Style` is a composable value: `bold.fg(Color.Red)`, combined with other styles. Kit has no
companion objects, so the starting points are top-level vals (`bold`, `red`, `plain`, ...) and
`Style.none()`.
`stream.paint(style, s)` returns plain `s` when the stream has colour off. Named shortcuts
(`green`, `bold`, ...) are built on it. A `Stream` also exposes `isTty`, `width`, and the
`wrap`/`table` helpers that help output uses.

### 2.3 Commands and parsing

```k
// Arguments are standalone specs, so they can be shared by several commands and
// referenced from the action lambda (which must not name vals declared after it).
val json  = flag("json", "Print diagnostics as JSON")
val path  = option("path", "Project or file", pathValue).value("PATH").default(".")
val files = positional("file", "Source files").many()

// Commands are plain values: build each one on its own, then attach it to a parent. Not
// `val check`: a top-level val must not shadow a default kit.core function (`check`).
val checkCmd = Command("check", "Compile or verify")
    .args(arrayOf(json, path, files))    // or .arg(json).arg(path).arg(files)
    .example("kit check --json src/")
    .action { runCheck(it.get(json), it.get(path), it.get(files)) }
val queryCmd = Command("query", "Ask questions").subcommand(symbolsCmd).subcommand(refsCmd)

val app = Command("kit", "The Kit toolchain").version("0.3")
    .subcommands(arrayOf(checkCmd, queryCmd))    // or .subcommand(checkCmd).subcommand(queryCmd)

fun main(args: Array<String>) = exitProcess(app.run(args))

// Shorthand when the child is not reused: creates, attaches and returns the NEW child.
//     app.subcommand("lint", "Lint sources").action { runLint() }
```

- Arguments are standalone typed handles over a shared, non-generic, mutable `ArgDef`
  (name, about, short, value name, kind, many, required, default text, hint, erased validator;
  `id` from a private counter since Kit has no identity hash). Two traits:
  `ArgSpec` (non-generic, exposes the `ArgDef`; what `.arg` and `.args(Array<ArgSpec>)` take) and
  `Arg<T> : ArgSpec` with `fun read(m: Matches): T`. Kit has no `vararg` and no `listOf`, so
  `.args` takes an array (`arrayOf(a, b, c)` infers `Array<ArgSpec>` from the parameter type).
- `m.get(a: Arg<T>): T` is the single accessor (overloads must share a return type).
  Handles: `flag` is `Arg<Boolean>`; `option(name, about, parser)` is `Arg<T?>`;
  `.default("text")` and `.required()` give `Arg<T>`; `.many()` gives `Arg<List<T>>`. Type-changing
  builder methods return a new handle over the same `ArgDef`; the others mutate and return `this`.
- `Matches` holds only raw text (`HashMap<Int, ArrayList<String>>`, flags as counts) and the matched
  command path. `parse` validates every value with the `ArgDef`'s erased validator, so `read`
  re-parses with the typed parser and cannot fail. No reified generics or casts are needed.
- `.default` takes **text**, run through the parser (checked at declaration), so help can show
  `[default: .]` without a universal `toString`.
- Language notes (from the feasibility spike, all probed on the current compiler):
  `get` must be a member (no extension functions, no `::fn` references, so pass lambdas);
  `get(Flag)` and `get(Opt<T>)` overloads are rejected (return types differ), hence the one
  generic `get`; handle vals and the id counter must live in files without cross-file
  back-dependencies, because top-level initialisation is lazy per file and a cycle is a runtime
  error (put the counter in its own file); use `size()` on lists and maps.
- A value parser is `(String) -> E!T`, where `E` is `ParseError` (the existing `kit.core` set)
  or a custom `error class`. The lambda body needs `try`: `{ s -> try parseInt(s) }`. std ships `int`, `long`, `double`, `path`
  and `choice` for enums.
- Composition: `subcommand(child: Command)` attaches an existing command and returns the **parent**
  (so calls chain), `subcommands(arrayOf(a, b))` attaches several and also returns the parent, and
  `subcommand(name, about)` creates, attaches and returns the **new child** (the two overloads share
  the return type `Command`). A command's parent link is set on attachment, so `path()`, help, parse
  and inherited `global` arguments all follow the final tree, whatever the order in which the pieces
  were built. A command has at most one parent: attaching one that already has a parent, attaching a
  command to itself or one of its own descendants, or giving two siblings the same name or alias
  (including `alias()` on an attached command) throws `IllegalArgumentException` with a message that
  names the commands. `subcommands` attaches in order, so children before the failing one stay
  attached. Because the values carry their parent, build each tree once per process.
- Forms: `--x=v`, `--x v`, `-abc`, `-xv`, `--`, repeated and required options, `--no-x`.
- Global options (`--color`, `--help`, `--version`) are inherited by subcommands.
  `.trailing("args")` collects everything after `--` (`kit run file -- args...`).
- `parse(args): UsageError!Matches` is pure. `run(args): Int` parses, dispatches, prints help
  and errors, and **returns** the exit code (0, or 2 for a usage error).
- `error class UsageError(command, message)`. Unknown names get did-you-mean suggestions by
  edit distance.

### 2.4 Help

Generated only from the command model, so it cannot drift from the parser. No man pages and no
markdown output.

- `-h` is the short form and `--help` the long form. `app help check` also works.
- Output is aligned and wrapped to the terminal width, with coloured headings when the stream
  allows it.
- Commands may carry `.example(...)` and `.longAbout(...)`.
- The compiler's hand-written usage banner is replaced by this output.

### 2.5 Completion

Implemented in `Completion.kit` (model, walker), `CompletionBash.kit`, `CompletionZsh.kit` and
`CompletionFish.kit`.

```k
enum class Shell { Bash, Zsh, Fish }
fun parseShell(text: String): InvalidShell!Shell
fun completionScript(root: Command, shell: Shell): String            // pure, no printing
class Candidate(val value: String, val description: String)
fun completeWords(root: Command, words: Array<String>): ArrayList<Candidate>   // pure
Command.completions(): Command                                       // returns the root
```

- `root.completions()` (attach it last, after the other subcommands) adds a visible
  `completions SHELL` subcommand (SHELL: bash, zsh or fish; its `--help` explains installation:
  bash `source <(kit completions bash)` or a file in a bash-completion directory, zsh
  `kit completions zsh > ~/.zfunc/_kit` with `fpath=(~/.zfunc $fpath)` before `compinit`, fish
  `kit completions fish > ~/.config/fish/completions/kit.fish`) and a hidden `__complete`
  subcommand. Hidden commands and arguments are never listed in help or in scripts.
- Scripts are generated from the model, in declaration order: subcommands with aliases, long
  and short options (own, inherited `global` ones, the built-in `--help`/`-h`, `--version`/`-V`
  on a root with a version, and `--color` with auto/always/never), descriptions (zsh and fish
  show them) and a value hint per argument. The program name in the scripts is `root.name`.
- **Hints.** `ValueHint.File`/`Dir` use the shell's own file completion, `Choices` are listed
  in the script, `None` completes nothing, and `Custom` calls back into the program. The hint
  is encoded statically in the script, so `completeWords` returns no candidates for
  `File`/`Dir`/`None`. `.choices(names)` sets `Choices`; an option or positional built with
  `choiceValue(names, values)` gets its names and the `Choices` hint automatically (the
  declaration probes the parser once with a text no name can be and reads the `InvalidChoice`
  it fails with). `.complete { prefix -> ArrayList<String> }` on an option or positional (also
  after `.default/.required/.many`, they share the `ArgDef`) stores `ArgDef.completer` and
  sets `Custom`; the results are filtered by the typed prefix.
- **`__complete`.** `PROGRAM __complete -- WORDS...` takes the whole command line (program name
  first, the word being completed last, possibly empty) and prints one candidate per line as
  `value`, a tab and the description (no tab when there is none). Everything static stays in
  the script and only `Custom` hints start a process. Because the candidates replace the
  whole word, `--opt=PREFIX` completes to `--opt=value` and the bash and zsh scripts strip the
  `--opt=` part (fish does it in `__PROG_dynamic`).
- **`completeWords`** follows subcommands and aliases and options (an option that takes a value
  consumes the next word; `--` ends options). For the last word: after a value-taking option
  its values; a word starting with `-` completes option names (long, short, `--no-NAME`; those
  already used are left out unless `many`); otherwise subcommand names and aliases while no
  positional was consumed, and the values of the next positional.
- **Script details.** bash: one `_PROG` function with `case` tables per command path (state
  machine over `COMP_LINE`, bash 3.2 compatible, `compgen -f/-d` for files, `compopt -o
  filenames` when available). zsh: `_arguments` per command (`_PROG`, `_PROG__sub`, ...), `_describe` for
  subcommands, usable as an autoloaded `_PROG` or sourced. fish: `complete -c PROG` entries
  with `-n` conditions that call helper functions (`__PROG_cmd`, `__PROG_pos`, ...) which walk
  `commandline -opc` once per command line. Limits: the bash script does not hide
  options that were already used; the zsh script ignores the positionals of a command that also
  has subcommands.

### 2.6 Input

`prompt(msg, default?)`, `confirm(msg, default)`, `select(msg, choices)`,
`password(msg)` (echo off) and `readLine()`. When stdin is not interactive they fail with
`error object NotInteractive` unless a default is given, so scripts never hang.
Spinners, progress bars and richer tables are later work.

## 3. Phases

1. **Natives and terminal**: natives, std wrappers, colour detection, `Style`, `Stream`.
   Done, including the seed-compatibility check.
2. **Commands, parser, help**: done. Every `kit` subcommand (`version`, `run`, `build`, `test`,
   `check`, `ir inspect`, `query`, `todos`, `refactor`, `doc`, `fmt`, `new`, `lsp`) declares its
   arguments with the library. `kit compile ...` and `kit FILE.kit` keep the low-level
   `runCompileCommand` path.
3. **Completion**: done (section 2.5).
4. **Input**: not started (section 2.6).
5. **Remove** the compiler's hand-rolled parsing and usage banner: done as part of phase 2.

[reference.md](../language/reference.md) §11 and [changes.md](../changes.md) describe what
exists.

## 4. Open items

- **Input** (section 2.6) is not implemented. Two limits of the terminal layer matter for it:
  `setEcho(false)` restores the terminal on normal exit only, not on a signal (an interrupted
  password prompt could leave echo off), and `readLine()` returns `null` both at end of input
  and for a line that is not UTF-8.
- **Exit status of actions.** `.action` takes a `(Matches) -> Unit`, so an action that wants a
  specific status calls `exitProcess`. An int-returning variant would let `run` return it.
- **Behaviour changes of the `kit` port.** Usage errors are the library's (`error: ...`, usage
  line, hint, status 2) instead of hand-written `kit X: ...` text. In `kit run a.kit foo --entry x`
  the option `--entry` is now an option (use `--` to pass it to the function). `kit doc` takes the
  last of repeated `--path` options.
- **Command values attach once.** A command carries its parent, so the `kit` tree can be built
  only once per process; tests that need several trees build them with functions.
- **Completion limits**: see the end of section 2.5. Real interactive zsh completion was not
  exercised (the sandbox cannot open a pty), and a `Custom` completer costs a process start
  (about 0.3 s for `kit`).
- **Not done**: man pages and markdown generation were dropped by decision; spinners,
  progress bars and richer tables are later work.
