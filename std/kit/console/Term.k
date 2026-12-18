package kit.console

import kit.core.*

// Terminal, environment and line-input helpers backed by static runtime natives.

@Native("kit.rt.isTty")
private external fun rtIsTty(fd: Int): Boolean

@Native("kit.rt.terminalWidth")
private external fun rtTerminalWidth(fd: Int): Int

@Native("kit.rt.getEnv")
private external fun rtGetEnv(name: ReadOnlyArray<UByte>, nameLen: Int): Array<UByte>?

@Native("kit.rt.setEcho")
private external fun rtSetEcho(on: Boolean): Boolean

@Native("kit.rt.stdinReadLine")
private external fun rtStdinReadLine(): Array<UByte>?

/// Whether file descriptor `fd` (0 standard input, 1 standard output, 2 standard
/// error) is a terminal.
fun isTty(fd: Int): Boolean = rtIsTty(fd)

/// The width in columns of the terminal on `fd`; null if `fd` is not a terminal
/// or its width is unknown.
fun terminalWidth(fd: Int): Int? {
    val w = rtTerminalWidth(fd)
    return if (w > 0) w else null
}

/// The value of the environment variable `name`; null if it is not set or is
/// not UTF-8.
fun getEnv(name: String): String? {
    val n = name.toByteArray()
    val v = rtGetEnv(n, n.size) ?: return null
    return try? stringFromBytes(v, v.size)
}

/// Turns the echo of typed characters on or off for standard input (for password
/// prompts). Returns true if the terminal state was changed, false if standard
/// input is not a terminal or already had that state. The original state is
/// restored by `setEcho(true)` and when the process exits normally.
fun setEcho(on: Boolean): Boolean = rtSetEcho(on)

/// The next line of standard input without its "\n" or "\r\n"; null at the end of
/// input, or if the line is not UTF-8. Buffered, so it can be mixed with
/// `readStdin` and `readStdinText`.
fun readLine(): String? {
    val raw = rtStdinReadLine() ?: return null
    return try? stringFromBytes(raw, raw.size)
}
