package kit.console

import kit.core.*

// Pure colour on/off decision. Callers read the environment and the tty state and pass
// them in, which keeps this unit-testable.

/// The `--color` setting: `Auto` defers to the environment and the tty.
enum class ColorMode { Auto, Always, Never }

/// `--color` was given something other than `auto`, `always` or `never`.
error class InvalidColorMode(val text: String)

/// Parses the value of `--color=auto|always|never` (case-sensitive).
fun parseColorMode(text: String): InvalidColorMode!ColorMode {
    if (text == "auto") return ColorMode.Auto
    if (text == "always") return ColorMode.Always
    if (text == "never") return ColorMode.Never
    return InvalidColorMode(text)
}

/// Whether a stream should use colour. First match wins:
///
/// 1. `mode` is `Always` (on) or `Never` (off)
/// 2. `NO_COLOR` set and non-empty: off (https://no-color.org)
/// 3. `CLICOLOR_FORCE` set and neither empty nor `"0"`: on
/// 4. `TERM` is `"dumb"`: off
/// 5. otherwise `isTty`
///
/// `null` means the variable is unset.
fun colorEnabled(
    mode: ColorMode, isTty: Boolean, noColor: String?, cliColorForce: String?, term: String?
): Boolean {
    if (mode == ColorMode.Always) return true
    if (mode == ColorMode.Never) return false
    if (noColor != null && noColor.isNotEmpty()) return false
    if (cliColorForce != null && cliColorForce.isNotEmpty() && cliColorForce != "0") return true
    if (term == "dumb") return false
    return isTty
}
