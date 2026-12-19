# `kit.console`: building CLI applications

Status: terminal, styling, arguments, commands, parser, help, `run`, and shell completion are shipped.
User input (§3) is partial. Companion to [tooling.md](tooling.md). API reference:
[reference.md](../language/reference.md) §11.

## 1. Goals and constraints

Goal: high-quality CLI apps with little code: argument parsing, subcommands, generated help, shell
completion (bash, zsh, fish), colour that turns itself off when not interactive, and user input.

- **Package `kit.console` inside std.** Std is embedded in `kit` and linked into every program, so the
  compiler uses it with no new dependency.
- **No reflection and no default or named arguments**, so a derive-style API is impossible. Commands are
  built with fluent builders, and values are read through typed handles.
- **No implicit `toString`.** Colour helpers return `String`, so they work in templates.
- **Pure and testable.** `parse` and `run` take `args` and return a result. Only `main` calls `exitProcess`.

## 2. What shipped

- **Terminal:** tty detection, terminal width, `getEnv`, `setEcho`, and `readLine()`. Colour is decided
  per stream (`stdout` and `stderr` separately), first match wins: `--color=always|never`, then
  `NO_COLOR` / `CLICOLOR_FORCE`, then `TERM=dumb`, then whether the stream is a tty.
- **Styling:** composable immutable `Style` values and a `Stream` with `paint`, colour shortcuts, `wrap`,
  and `wrap`.
- **Commands and parsing:** arguments are standalone typed handles (`flag`, `option`, `positional`) that
  can be shared across commands. `m.get(arg)` is the single typed accessor. `parse` validates values with
  an erased validator, so the typed read cannot fail. Commands carry their parent, so `path()`, help, and
  inherited global options follow the final tree; attaching a command twice or creating a name clash
  throws `IllegalArgumentException`.
- **Help:** generated only from the command model, so it cannot drift from the parser. `-h`, `--help`,
  `help CMD`, aligned and wrapped to the terminal width, with `.example(...)` and `.longAbout(...)`.
- **Errors:** usage errors (`error class UsageError`) print the usage line, a did-you-mean suggestion, and
  exit status 2.
- **Completion:** `root.completions()` adds `completions bash|zsh|fish` and a hidden `__complete`
  subcommand. Scripts are generated from the command tree (subcommands, aliases, options, descriptions,
  and a value hint per argument). Hints are `File`/`Dir`/`None`/`Choices` (static in the script) or
  `Custom` (a `.complete { prefix -> ... }` callback that starts a process).
- **The `kit` CLI** is built on the library: every subcommand declares its arguments with it, and the
  compiler's hand-written parser and usage banner are gone.

## 3. Input (partial)

Shipped: `readLine()` and `setEcho` in `kit.console` (`Term.kit`).

Designed, not implemented: `prompt(msg, default?)`, `confirm(msg, default)`, `select(msg, choices)`, and
`password(msg)` (echo off). When stdin is not interactive they fail with `error object NotInteractive`
unless a default is given, so scripts never hang. Spinners, progress bars, and richer tables are later work.

## 4. Open items

- **Echo restore on signal.** `setEcho(false)` restores the terminal on normal exit only. An interrupted
  password prompt could leave echo off. Open for `password` (§3).
- **`readLine()` ambiguity.** It returns `null` both at end of input and for a line that is not UTF-8.
  The input design (§3) should tell these apart.
- **Exit status of actions.** `.action` takes a `(Matches) -> Unit`, so an action that wants a specific
  status calls `exitProcess`. An int-returning variant would let `run` return it.
- **Commands attach once.** A command carries its parent, so a `kit`-style tree can be built only once per
  process. Tests that need several trees build them with functions.
- **Completion limits.** The bash script does not hide options already used; the zsh script ignores the
  positionals of a command that also has subcommands. A `Custom` completer costs a process start (about
  0.3 s for `kit`). Interactive zsh completion has not been exercised in a pty.
- **Non-goals:** man pages and markdown output.
