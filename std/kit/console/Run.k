package kit.console

import kit.core.*

// The application driver: parses the arguments, prints help, version and usage errors, and
// runs the selected command's action. It never exits the process: `runApp` returns the exit
// status and only `main` decides what to do with it.

/// The exit status of a successful run, of `--help` and of `--version`.
val exitOk = 0

/// The exit status of a usage error (unknown option, missing argument, bad value).
val exitUsage = 2

// Applies a `--color` choice to both standard streams.
private fun applyColor(mode: ColorMode?) {
    if (mode != null) {
        out.mode = mode
        err.mode = mode
    }
}

// Prints a usage error to standard error and returns its exit status.
private fun reportUsage(e: UsageError): Int {
    val prefix = err.paint(bold.fg(Color.Red), "error:")
    err.println("${prefix} ${e.message}")
    err.println("")
    err.println(usageLine(e.command))
    err.println("")
    err.println(shortHint(e.command))
    return exitUsage
}

/// Parses `args` against `root` and acts on the result:
///
/// - `-h`, `--help` and `help ...` print help to standard output and return 0;
/// - `-V`, `--version` print `NAME VERSION` and return 0;
/// - a usage error prints the error, the usage line and a hint to standard error and returns 2;
/// - otherwise the selected command's action runs and 0 is returned. A selected command that
///   has no action prints its help instead.
///
/// `--color` is applied to `out` and `err` before anything is printed.
fun runApp(root: Command, args: Array<String>): Int {
    val outcome = try parseArgs(root, args) catch {
        is UsageError -> return reportUsage(ex)
    }
    applyColor(outcome.colorMode)
    when (outcome) {
        is ShowHelp -> {
            out.println(helpText(outcome.command, outcome.long, out))
            return exitOk
        }
        is ShowVersion -> {
            out.println("${outcome.command.name} ${outcome.command.version ?: ""}")
            return exitOk
        }
        is Run -> {
            val action = outcome.command.action
            if (action == null) {
                out.println(helpText(outcome.command, false, out))
            } else {
                action(outcome.matches)
            }
            return exitOk
        }
    }
}
