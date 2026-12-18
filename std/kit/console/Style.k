package kit.console

import kit.collection.*
import kit.core.*

// Terminal styling: colours and a composable, immutable `Style` that renders
// ANSI SGR escape sequences. Pure: it never looks at a terminal; a `Stream`
// decides whether to call `render` (see ColorPolicy.k).

/// The 16 standard terminal colours: the 8 ANSI colours and their bright variants.
///
/// This is an enum so that `Color.Red` reads naturally (Kit has no companion
/// objects). The 256-colour palette and 24-bit RGB are not entries; use
/// `Style.fgIndex`/`bgIndex` and `Style.fgRgb`/`bgRgb`. The ordinal of an entry is its
/// palette index (0-7 standard, 8-15 bright).
enum class Color {
    Black, Red, Green, Yellow, Blue, Magenta, Cyan, White, BrightBlack, BrightRed, BrightGreen,
    BrightYellow, BrightBlue, BrightMagenta, BrightCyan, BrightWhite
}

// Internal colour encoding held in a Style: -1 = unset, 0..255 = palette index,
// RGB_FLAG | 0xRRGGBB = 24-bit colour.
private val rgbFlag = 0x1000000

private val escape = "\u001b["
private val resetCode = "\u001b[0m"

private fun sgrColor(encoded: Int, base: Int): String {
    if (encoded >= rgbFlag) {
        val rgb = encoded - rgbFlag
        val r = rgb shr 16 and 255
        val g = rgb shr 8 and 255
        val b = rgb and 255
        return "${base + 8};2;$r;$g;$b"
    }
    if (encoded < 8) return stringOf(base + encoded)
    if (encoded < 16) return stringOf(base + 60 + encoded - 8)
    return "${base + 8};5;$encoded"
}

private fun clampByte(n: Int): Int = if (n < 0) 0 else if (n > 255) 255 else n

/// An immutable set of text attributes: foreground, background, bold, dim, italic,
/// underline, strikethrough. Every combinator returns a new `Style`.
///
/// ```
/// val s = bold.fg(Color.Red)        // top-level shortcut `bold`
/// s.render("error")                 // "\u001b[1;31merror\u001b[0m"
/// (green + underline).render("ok")  // combine with `+` or `and`
/// ```
///
/// Combining (`a + b`, `a.and(b)`): attributes of `b` are added to `a`; where both set
/// a foreground (or background), `b` wins.
class Style {
    private val fgCode: Int
    private val bgCode: Int
    private val flags: Int  // 1 bold, 2 dim, 4 italic, 8 underline, 16 strikethrough

    constructor fun none(): Style = Style { fgCode = -1, bgCode = -1, flags = 0 }

    private constructor fun raw(fg: Int, bg: Int, flags: Int): Style = Style {
        fgCode = fg,
        bgCode = bg,
        flags = flags
    }

    private fun make(fg: Int, bg: Int, flags: Int): Style = Style.raw(fg, bg, flags)

    /// Whether this style has no attributes (renders text unchanged).
    val isEmpty: Boolean get() = fgCode < 0 && bgCode < 0 && flags == 0

    fun fg(c: Color): Style = make(c.ordinal, bgCode, flags)
    fun bg(c: Color): Style = make(fgCode, c.ordinal, flags)
    /// Foreground from the 256-colour palette; `n` is clamped to 0..255.
    fun fgIndex(n: Int): Style = make(clampByte(n), bgCode, flags)
    /// Background from the 256-colour palette; `n` is clamped to 0..255.
    fun bgIndex(n: Int): Style = make(fgCode, clampByte(n), flags)
    /// 24-bit foreground; components are clamped to 0..255.
    fun fgRgb(r: Int, g: Int, b: Int): Style =
        make(rgbFlag + (clampByte(r) shl 16) + (clampByte(g) shl 8) + clampByte(b), bgCode, flags)
    /// 24-bit background; components are clamped to 0..255.
    fun bgRgb(r: Int, g: Int, b: Int): Style =
        make(fgCode, rgbFlag + (clampByte(r) shl 16) + (clampByte(g) shl 8) + clampByte(b), flags)

    fun bold(): Style = make(fgCode, bgCode, flags or 1)
    fun dim(): Style = make(fgCode, bgCode, flags or 2)
    fun italic(): Style = make(fgCode, bgCode, flags or 4)
    fun underline(): Style = make(fgCode, bgCode, flags or 8)
    fun strikethrough(): Style = make(fgCode, bgCode, flags or 16)

    /// This style with `other` layered on top (see the class comment).
    fun and(other: Style): Style = make(
        if (other.fgCode >= 0) other.fgCode else fgCode,
        if (other.bgCode >= 0) other.bgCode else bgCode, flags or other.flags
    )

    operator fun plus(other: Style): Style = and(other)

    operator fun equals(other: Style): Boolean =
        fgCode == other.fgCode && bgCode == other.bgCode && flags == other.flags

    override fun hashCode(): ULong =
        (fgCode + 1).toULong() * 1000003uL + (bgCode + 1).toULong() * 1009uL + flags.toULong()

    /// The SGR parameter list without the `ESC[` and `m`, e.g. `1;31`; empty for `none`.
    /// Order: bold, dim, italic, underline, strikethrough, foreground, background.
    fun codes(): String {
        val sb = StringBuilder.new()
        if (flags and 1 != 0) sep(sb).append("1")
        if (flags and 2 != 0) sep(sb).append("2")
        if (flags and 4 != 0) sep(sb).append("3")
        if (flags and 8 != 0) sep(sb).append("4")
        if (flags and 16 != 0) sep(sb).append("9")
        if (fgCode >= 0) sep(sb).append(sgrColor(fgCode, 30))
        if (bgCode >= 0) sep(sb).append(sgrColor(bgCode, 40))
        return sb.toString()
    }

    private fun sep(sb: StringBuilder): StringBuilder {
        if (sb.toString().isNotEmpty()) sb.append(";")
        return sb
    }

    /// Wraps `s` in this style's escape sequence followed by a reset. An empty style
    /// (or empty `s`) returns `s` unchanged, so no stray escapes are emitted.
    ///
    /// Nesting: if `s` already contains resets (`ESC[0m`, e.g. it was produced by
    /// another style's `render`), each embedded reset is followed by this style's
    /// opening sequence again, so the outer style continues after the inner span
    /// instead of being cancelled by it. A reset at the very end is not re-opened.
    /// Inner attributes are not undone for the rest of the inner span; the inner
    /// style simply stacks on top of the outer one.
    fun render(s: String): String {
        if (isEmpty || s.isEmpty()) return s
        val open = escape + codes() + "m"
        val parts = s.split(resetCode)
        val sb = StringBuilder.new()
        sb.append(open)
        val last = parts.size() - 1
        for (i in 0..last) {
            sb.append(parts[i])
            if (i < last) {
                sb.append(resetCode)
                if (i + 1 < last || parts[i + 1].isNotEmpty()) sb.append(open)
            }
        }
        sb.append(resetCode)
        return sb.toString()
    }
}

/// The empty style: `plain.render(s) == s`.
val plain: Style = Style.none()

val red: Style = plain.fg(Color.Red)
val green: Style = plain.fg(Color.Green)
val yellow: Style = plain.fg(Color.Yellow)
val blue: Style = plain.fg(Color.Blue)
val magenta: Style = plain.fg(Color.Magenta)
val cyan: Style = plain.fg(Color.Cyan)
/// Bright black, the conventional "gray".
val gray: Style = plain.fg(Color.BrightBlack)
val bold: Style = plain.bold()
val dim: Style = plain.dim()
val underline: Style = plain.underline()
