// Lexer for .k source files.

enum class Tk {
    Eof,
    Error,
    Ident,
    IntLit,
    DoubleLit,
    StringLit,
    CharLit,
    // A string with templates is a token sequence: TemplateStart, then
    // StringLit chunks and TemplateExprStart ... TemplateExprEnd groups, then
    // TemplateEnd.
    TemplateStart, TemplateExprStart, TemplateExprEnd, TemplateEnd,

    // Hard keywords
    KwFun, KwVal, KwVar, KwIf, KwElse, KwWhile, KwDo, KwFor, KwIn,
    KwReturn, KwBreak, KwContinue, KwWhen, KwTrue, KwFalse, KwIs, KwAs,
    KwNull, KwClass, KwObject, KwInterface, KwThis, KwSuper, KwThrow,
    KwTry, KwPackage, KwTypealias, KwTypeof,

    // Punctuation and operators
    LParen, RParen, LBrace, RBrace, LBracket, RBracket, Comma, Semi, Colon, ColonColon,
    Dot, DotDot, DotDotLt, Arrow, Question, QuestionDot, Elvis, At,
    Plus, Minus, Star, Slash, Percent, PlusPlus, MinusMinus, Bang, AndAnd, OrOr,
    Assign, PlusAssign, MinusAssign, StarAssign, SlashAssign, PercentAssign,
    EqEq, NotEq, EqEqEq, NotEqEq, Lt, Gt, Le, Ge
}

class Token(
    val kind: Tk,
    val text: String,
    val loc: SourceLoc,
    var nlBefore: Boolean,
    var longSuffix: Boolean,
    var unsignedSuffix: Boolean,
    var intValue: Long,
    var doubleValue: Double,
    var charValue: Int,
    var strValue: String
)

fun makeToken(kind: Tk, text: String, loc: SourceLoc): Token =
    Token(kind, text, loc, false, false, false, 0L, 0.0, 0, "")

fun tkName(k: Tk): String = when (k) {
    Tk.Eof -> "end of file"
    Tk.Error -> "error"
    Tk.Ident -> "identifier"
    Tk.IntLit -> "integer literal"
    Tk.DoubleLit -> "number"
    Tk.StringLit -> "string literal"
    Tk.CharLit -> "character literal"
    Tk.TemplateStart -> "string literal"
    Tk.TemplateExprStart -> "'\${'"
    Tk.TemplateExprEnd -> "'}'"
    Tk.TemplateEnd -> "end of string"
    Tk.KwFun -> "'fun'"
    Tk.KwVal -> "'val'"
    Tk.KwVar -> "'var'"
    Tk.KwIf -> "'if'"
    Tk.KwElse -> "'else'"
    Tk.KwWhile -> "'while'"
    Tk.KwDo -> "'do'"
    Tk.KwFor -> "'for'"
    Tk.KwIn -> "'in'"
    Tk.KwReturn -> "'return'"
    Tk.KwBreak -> "'break'"
    Tk.KwContinue -> "'continue'"
    Tk.KwWhen -> "'when'"
    Tk.KwTrue -> "'true'"
    Tk.KwFalse -> "'false'"
    Tk.KwIs -> "'is'"
    Tk.KwAs -> "'as'"
    Tk.KwNull -> "'null'"
    Tk.KwClass -> "'class'"
    Tk.KwObject -> "'object'"
    Tk.KwInterface -> "'interface'"
    Tk.KwThis -> "'this'"
    Tk.KwSuper -> "'super'"
    Tk.KwThrow -> "'throw'"
    Tk.KwTry -> "'try'"
    Tk.KwPackage -> "'package'"
    Tk.KwTypealias -> "'typealias'"
    Tk.KwTypeof -> "'typeof'"
    Tk.LParen -> "'('"
    Tk.RParen -> "')'"
    Tk.LBrace -> "'{'"
    Tk.RBrace -> "'}'"
    Tk.LBracket -> "'['"
    Tk.RBracket -> "']'"
    Tk.Comma -> "','"
    Tk.Semi -> "';'"
    Tk.Colon -> "':'"
    Tk.ColonColon -> "'::'"
    Tk.Dot -> "'.'"
    Tk.DotDot -> "'..'"
    Tk.DotDotLt -> "'..<'"
    Tk.Arrow -> "'->'"
    Tk.Question -> "'?'"
    Tk.QuestionDot -> "'?.'"
    Tk.Elvis -> "'?:'"
    Tk.At -> "'@'"
    Tk.Plus -> "'+'"
    Tk.Minus -> "'-'"
    Tk.Star -> "'*'"
    Tk.Slash -> "'/'"
    Tk.Percent -> "'%'"
    Tk.PlusPlus -> "'++'"
    Tk.MinusMinus -> "'--'"
    Tk.Bang -> "'!'"
    Tk.AndAnd -> "'&&'"
    Tk.OrOr -> "'||'"
    Tk.Assign -> "'='"
    Tk.PlusAssign -> "'+='"
    Tk.MinusAssign -> "'-='"
    Tk.StarAssign -> "'*='"
    Tk.SlashAssign -> "'/='"
    Tk.PercentAssign -> "'%='"
    Tk.EqEq -> "'=='"
    Tk.NotEq -> "'!='"
    Tk.EqEqEq -> "'==='"
    Tk.NotEqEq -> "'!=='"
    Tk.Lt -> "'<'"
    Tk.Gt -> "'>'"
    Tk.Le -> "'<='"
    Tk.Ge -> "'>='"
}

// Bound on strings nested in templates, as the lexer recurses on them.
private val kMaxTemplateNesting = 32

private fun isIdentStart(c: Char): Boolean = isAsciiLetter(c) || c == '_'

private fun isIdentChar(c: Char): Boolean = isAsciiLetterOrDigit(c) || c == '_'

private fun keywordKind(s: String): Tk {
    val n = s.length
    if (n !in 2..9) return Tk.Ident
    return when (s.byteAt(0).toInt().toChar()) {
        'a' -> if (s == "as") Tk.KwAs else Tk.Ident
        'b' -> if (s == "break") Tk.KwBreak else Tk.Ident
        'c' -> if (s == "class") Tk.KwClass else if (s == "continue") Tk.KwContinue else Tk.Ident
        'd' -> if (s == "do") Tk.KwDo else Tk.Ident
        'e' -> if (s == "else") Tk.KwElse else Tk.Ident
        'f' -> if (s == "fun") Tk.KwFun else if (s == "for") Tk.KwFor else if (s == "false") Tk.KwFalse else Tk.Ident
        'i' -> if (s == "if") Tk.KwIf else if (s == "in") Tk.KwIn else if (s == "is") Tk.KwIs else if (s == "interface") Tk.KwInterface else Tk.Ident
        'n' -> if (s == "null") Tk.KwNull else Tk.Ident
        'o' -> if (s == "object") Tk.KwObject else Tk.Ident
        'p' -> if (s == "package") Tk.KwPackage else Tk.Ident
        'r' -> if (s == "return") Tk.KwReturn else Tk.Ident
        's' -> if (s == "super") Tk.KwSuper else Tk.Ident
        't' -> if (s == "true") Tk.KwTrue else if (s == "this") Tk.KwThis else if (s == "throw") Tk.KwThrow else if (s == "try") Tk.KwTry else if (s == "typealias") Tk.KwTypealias else if (s == "typeof") Tk.KwTypeof else Tk.Ident
        'v' -> if (s == "val") Tk.KwVal else if (s == "var") Tk.KwVar else Tk.Ident
        'w' -> if (s == "while") Tk.KwWhile else if (s == "when") Tk.KwWhen else Tk.Ident
        else -> Tk.Ident
    }
}

// The value of a single-character escape (\n \t \r \b \' \" \\ \$) for the byte
// after the backslash, or -1.
private fun simpleEscape(e: Char): Int = when (e) {
    'n' -> '\n'.code
    't' -> '\t'.code
    'r' -> '\r'.code
    'b' -> '\b'.code
    '\'' -> '\''.code
    '"' -> '"'.code
    '\\' -> '\\'.code
    '$' -> '$'.code
    else -> -1
}

// The literal text of a raw string up to a `$` hole or the closing quotes.
// `token` is its index in the token list, or -1 for a string without holes.
private class RawChunk(var text: String, val at: SourceLoc, val atLineStart: Boolean, var token: Int)

// Source text is bytes, not a String: a file need not be valid UTF-8 (the
// lexer reports invalid bytes where they appear).
class Lexer(val bytes: ReadOnlyArray<UByte>, val len: Int, val diags: Diagnostics, val fileId: Int) {
    private var pos: Int = 0
    private var line: Int = 1
    private var col: Int = 1
    private var nlBefore: Boolean = false
    private var templateDepth: Int = 0
    private val out: ArrayList<Token> = ArrayList<Token>()

    private fun push(t: Token) {
        t.nlBefore = nlBefore
        nlBefore = false
        out.add(t)
    }

    // The byte at `pos + ahead` as a Char ('\u0000' past the end).
    private fun peek(ahead: Int): Char {
        val i = pos + ahead
        if (i >= len) return '\u0000'
        return bytes[i].toInt().toChar()
    }

    private fun atEnd(): Boolean = pos >= len

    private fun advance() {
        if (atEnd()) return
        if (bytes[pos].toInt() == 10) {
            line++
            col = 1
        } else {
            col++
        }
        pos++
    }

    private fun loc(): SourceLoc = SourceLoc(line, col, fileId)

    private fun skipTrivia() {
        while (true) {
            val c = peek(0)
            if (c == '\n') {
                nlBefore = true
                advance()
            } else if (c == ' ' || c == '\t' || c == '\r' || c == '\u000C') {
                advance()
            } else if (c == '/' && peek(1) == '/') {
                while (!atEnd() && peek(0) != '\n') advance()
            } else if (c == '/' && peek(1) == '*') {
                val start = loc()
                advance()
                advance()
                var depth = 1
                while (depth > 0 && !atEnd()) {
                    if (peek(0) == '/' && peek(1) == '*') {
                        advance()
                        advance()
                        depth++
                    } else if (peek(0) == '*' && peek(1) == '/') {
                        advance()
                        advance()
                        depth--
                    } else {
                        if (peek(0) == '\n') nlBefore = true
                        advance()
                    }
                }
                if (depth > 0) diags.error(start, "unterminated block comment")
            } else {
                return
            }
        }
    }

    private fun make(kind: Tk, start: Int, at: SourceLoc): Token =
        makeToken(kind, textOf(start, pos), at)

    // Source bytes [start, end) as a String; invalid UTF-8 becomes '?'.
    private fun textOf(start: Int, end: Int): String {
        val sb = StringBuilder()
        var i = start
        while (i < end) {
            val b = bytes[i].toInt()
            if (b < 0x80) {
                sb.appendByte(b.toUByte())
                i++
            } else {
                var n = 1
                while (i + n < end && n < 4 && ((bytes[i + n].toInt() and 0xC0) == 0x80)) n++
                if (isValidUtf8(bytes, i, i + n)) {
                    for (k in 0 until n) sb.appendByte(bytes[i + k])
                } else {
                    sb.append('?')
                }
                i += n
            }
        }
        return sb.toString()
    }

    private fun errTok(start: Int, at: SourceLoc, msg: String): Token {
        diags.error(at, msg)
        if (pos == start) advance()
        return make(Tk.Error, start, at)
    }

    private fun opTok(kind: Tk, count: Int, start: Int, at: SourceLoc): Token {
        for (i in 0 until count) advance()
        return make(kind, start, at)
    }

    // Reads the 4 hex digits of a `\uXXXX` escape (the `\u` is consumed).
    // Returns -1 if they are missing.
    private fun unicodeEscape(): Int {
        var cp = 0
        for (i in 0 until 4) {
            if (!isAsciiHexDigit(peek(0))) return -1
            cp = cp * 16 + hexDigitValue(peek(0))
            advance()
        }
        return cp
    }

    // "..." with Kotlin's escapes: \t \b \n \r \' \" \\ \$ and \uXXXX (a
    // surrogate pair of \u escapes is one code point). The bytes must be valid
    // UTF-8. `$name` and `${expr}` are templates: their tokens are pushed to
    // `out` here and the closing TemplateEnd is returned. Three or more quotes
    // start a raw string instead.
    private fun lexString(start: Int, at: SourceLoc): Token {
        if (peek(1) == '"' && peek(2) == '"') return lexRawString(0, start, at)
        advance()
        val value = StringBuilder()
        var ok = true
        var template = false
        var chunkAt = loc()
        while (true) {
            if (atEnd() || peek(0) == '\n') {
                diags.error(at, "unterminated string literal")
                return make(Tk.Error, start, at)
            }
            val c = peek(0)
            val here = loc()
            if (c == '"') {
                advance()
                break
            }
            if (c == '\\') {
                advance()
                val e = peek(0)
                val simple = simpleEscape(e)
                if (simple >= 0) {
                    value.appendByte(simple.toUByte())
                    advance()
                    continue
                }
                if (e == 'u') {
                    advance()
                    var cp = unicodeEscape()
                    if (cp < 0) {
                        if (ok) diags.error(here, "invalid \\u escape: expected 4 hex digits")
                        ok = false
                        continue
                    }
                    if (cp in 0xD800..0xDBFF && peek(0) == '\\' && peek(1) == 'u') {
                        val savePos = pos
                        val saveCol = col
                        advance()
                        advance()
                        val lo = unicodeEscape()
                        if (lo in 0xDC00..0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) shl 10) + (lo - 0xDC00)
                        } else {
                            pos = savePos  // no line break can be in between
                            col = saveCol
                        }
                    }
                    if (cp in 0xD800..0xDFFF) {
                        if (ok) diags.error(here, "invalid \\u escape: unpaired surrogate")
                        ok = false
                        continue
                    }
                    value.append(cp.toChar())
                    continue
                }
                if (e == '\n' || atEnd()) continue  // reported as unterminated
                if (ok) diags.error(here, "invalid escape '\\${byteToString(e.toUByte())}' in string literal")
                ok = false
                advance()
                continue
            }
            if (c == '$' && (isIdentStart(peek(1)) || peek(1) == '{')) {
                if (!template) {
                    push(makeToken(Tk.TemplateStart, "\"", at))
                    template = true
                }
                ok = pushChunk(value, chunkAt) && ok
                value.clear()
                if (!lexTemplateExpr(1)) return make(Tk.Error, start, at)
                chunkAt = loc()
                continue
            }
            value.appendByte(c.toUByte())
            advance()
        }
        if (template) {
            ok = pushChunk(value, chunkAt) && ok
            return makeToken(if (ok) Tk.TemplateEnd else Tk.Error, "\"", loc())
        }
        val str = value.toString()
        if (ok && !validString(str, at)) ok = false
        if (!ok) return make(Tk.Error, start, at)
        val tok = make(Tk.StringLit, start, at)
        tok.strValue = str
        return tok
    }

    private fun validString(s: String, at: SourceLoc): Boolean {
        if (isValidUtf8(s.toByteArray(), 0, s.length)) return true
        diags.error(at, "string literal is not valid UTF-8")
        return false
    }

    // The literal text between two templates, if any.
    private fun pushChunk(value: StringBuilder, at: SourceLoc): Boolean {
        if (value.length == 0) return true
        val str = value.toString()
        if (!validString(str, at)) return false
        val tok = makeToken(Tk.StringLit, str, at)
        tok.strValue = str
        push(tok)
        return true
    }

    // The number of `c` in a row, starting `ahead` bytes from here.
    private fun runLength(c: Char, ahead: Int): Int {
        var n = 0
        while (peek(ahead + n) == c) n++
        return n
    }

    // `$"""...` and friends: the number of `$` is what a hole needs.
    private fun lexDollarString(start: Int, at: SourceLoc): Token {
        val dollars = runLength('$', 0)
        val quotes = runLength('"', dollars)
        if (quotes == 0) return unexpectedChar('$'.code, start, at)
        for (i in 0 until dollars) advance()
        if (quotes < 3) return errTok(start, at, "a '\$' string needs three or more quotes: \$\"\"\"...\"\"\"")
        return lexRawString(dollars, start, at)
    }

    // A raw string, at its opening quotes: no escapes, closed by as many quotes
    // as opened it. With `dollars` > 0, that many `$` before a name or `{` start
    // a hole (further `$` before them are text). If a line break follows the
    // opening quotes, the string is multi-line: the closing quotes are on their
    // own line, the whitespace before them is removed from every line, and the
    // first and last line breaks are not part of the value. CRLF reads as LF.
    private fun lexRawString(dollars: Int, start: Int, at: SourceLoc): Token {
        val quotes = runLength('"', 0)
        for (i in 0 until quotes) advance()
        var blank = 0
        while (peek(blank) == ' ' || peek(blank) == '\t' || peek(blank) == '\r') blank++
        val multiline = peek(blank) == '\n'
        if (multiline) {
            for (i in 0..blank) advance()
        }

        val chunks = ArrayList<RawChunk>()
        val value = StringBuilder()
        var chunkAt = loc()
        var chunkAtLineStart = multiline
        var lineStart = multiline
        var indent = ""
        while (true) {
            if (lineStart) {
                var width = 0
                while (peek(width) == ' ' || peek(width) == '\t') width++
                val closing = runLength('"', width)
                if (closing >= quotes) {
                    indent = textOf(pos, pos + width)
                    for (i in 0 until width) advance()
                    val last = loc()
                    for (i in 0 until closing) advance()
                    if (closing > quotes) return tooManyQuotes(start, at, last)
                    break
                }
                lineStart = false
            }
            if (atEnd() || (!multiline && peek(0) == '\n')) {
                diags.error(at, "unterminated raw string literal")
                return make(Tk.Error, start, at)
            }
            val c = peek(0)
            if (c == '"') {
                val run = runLength('"', 0)
                val here = loc()
                for (i in 0 until run) advance()
                if (run < quotes) {
                    for (i in 0 until run) value.append('"')
                    continue
                }
                if (multiline) {
                    diags.error(here, "the closing quotes of a multi-line raw string must be on their own line")
                    return make(Tk.Error, start, at)
                }
                if (run > quotes) return tooManyQuotes(start, at, here)
                break
            }
            if (c == '$' && dollars > 0) {
                val run = runLength('$', 0)
                val next = peek(run)
                val hole = run >= dollars && (isIdentStart(next) || next == '{')
                val literal = if (hole) run - dollars else run
                for (i in 0 until literal) {
                    value.append('$')
                    advance()
                }
                if (!hole) continue
                if (chunks.isEmpty()) push(makeToken(Tk.TemplateStart, "\"", at))
                chunks.add(RawChunk(value.toString(), chunkAt, chunkAtLineStart, out.size()))
                push(makeToken(Tk.StringLit, "", chunkAt))
                value.clear()
                if (!lexTemplateExpr(dollars)) return make(Tk.Error, start, at)
                chunkAt = loc()
                chunkAtLineStart = false
                continue
            }
            if (c == '\r' && peek(1) == '\n') {
                advance()
                continue
            }
            if (c == '\n') lineStart = true
            value.appendByte(c.toUByte())
            advance()
        }

        val template = !chunks.isEmpty()
        var tail = value.toString()
        if (multiline && tail.endsWith("\n")) tail = tail.substring(0, tail.length - 1)
        chunks.add(RawChunk(tail, chunkAt, chunkAtLineStart, if (template) out.size() else -1))
        if (template) push(makeToken(Tk.StringLit, "", chunkAt))

        var ok = true
        for (i in 0 until chunks.size()) {
            val chunk = chunks[i]
            if (multiline && ok) ok = removeIndent(chunk, indent, i == chunks.size() - 1)
            if (ok) ok = validString(chunk.text, chunk.at)
        }
        if (!template) {
            if (!ok) return make(Tk.Error, start, at)
            val tok = make(Tk.StringLit, start, at)
            tok.strValue = chunks[0].text
            return tok
        }
        // Back to front, so that removing a token keeps the earlier indices.
        for (i in chunks.size() - 1 downTo 0) {
            val chunk = chunks[i]
            if (chunk.text.isEmpty()) out.removeAt(chunk.token) else out[chunk.token].strValue = chunk.text
        }
        return makeToken(if (ok) Tk.TemplateEnd else Tk.Error, "\"", loc())
    }

    private fun tooManyQuotes(start: Int, at: SourceLoc, here: SourceLoc): Token {
        diags.error(here, "too many quotes: a raw string closes with as many as opened it")
        return make(Tk.Error, start, at)
    }

    // Removes `indent` from each line of `chunk`. A blank line may stop short
    // of it. False (after reporting) at a line that does not start with it.
    private fun removeIndent(chunk: RawChunk, indent: String, isLast: Boolean): Boolean {
        val text = chunk.text
        val result = StringBuilder()
        var from = 0
        var line = chunk.at.line
        var atStart = chunk.atLineStart
        while (true) {
            var end = from
            while (end < text.length && text.byteAt(end).toInt() != 10) end++
            val part = text.substring(from, end)
            // Otherwise a hole follows, so the line is not blank.
            val wholeLine = end < text.length || isLast
            if (!atStart) {
                result.append(part)
            } else if (part.startsWith(indent)) {
                result.append(part.substring(indent.length))
            } else if (!wholeLine || !indent.startsWith(part)) {
                diags.error(SourceLoc(line, 1, fileId),
                    "a line of a raw string must start with the same whitespace as its closing quotes")
                return false
            }
            if (end == text.length) break
            result.append('\n')
            from = end + 1
            line++
            atStart = true
        }
        chunk.text = result.toString()
        return true
    }

    // A hole of `dollars` `$` at the current position, then a name or
    // `{ ... }`. False (after reporting) if the rest of the string cannot be
    // lexed.
    private fun lexTemplateExpr(dollars: Int): Boolean {
        val dollar = loc()
        for (i in 0 until dollars) advance()
        push(makeToken(Tk.TemplateExprStart, "$", dollar))
        if (peek(0) != '{') {
            push(nextTok())  // an identifier or keyword
            push(makeToken(Tk.TemplateExprEnd, "", loc()))
            return true
        }
        advance()
        if (templateDepth >= kMaxTemplateNesting) {
            diags.error(dollar, "string templates are nested too deeply")
            while (!atEnd() && peek(0) != '\n') advance()
            return false
        }
        templateDepth++
        var braces = 0
        while (true) {
            skipTrivia()
            val t = nextTok()
            if (t.kind == Tk.Eof) {
                diags.error(dollar, "unterminated '\${' in string literal")
                templateDepth--
                return false
            }
            if (t.kind == Tk.LBrace) braces++
            if (t.kind == Tk.RBrace) {
                if (braces == 0) {
                    push(makeToken(Tk.TemplateExprEnd, "}", t.loc))
                    break
                }
                braces--
            }
            push(t)
        }
        templateDepth--
        return true
    }

    // Skips to just past the closing '\'' of a bad character literal.
    private fun skipToClose() {
        while (!atEnd() && peek(0) != '\'' && peek(0) != '\n') {
            if (peek(0) == '\\' && peek(1) != '\n' && !atEnd()) advance()
            advance()
        }
        if (peek(0) == '\'') advance()
    }

    // 'c' with Kotlin's character escapes (\n \t \r \b \' \" \\ \$ \uXXXX) or a
    // single UTF-8 scalar value.
    private fun lexChar(start: Int, at: SourceLoc): Token {
        advance() // opening '\''
        if (atEnd() || peek(0) == '\n') {
            diags.error(at, "unterminated character literal")
            return make(Tk.Error, start, at)
        }
        if (peek(0) == '\'') {
            advance()
            return errTok(start, at, "empty character literal")
        }
        var cp = 0
        if (peek(0) == '\\') {
            val here = loc()
            advance()
            val e = peek(0)
            val simple = simpleEscape(e)
            if (simple >= 0) {
                cp = simple
                advance()
            } else if (e == 'u') {
                advance()
                val u = unicodeEscape()
                if (u < 0) {
                    skipToClose()
                    return errTok(start, here, "invalid \\u escape: expected 4 hex digits")
                }
                if (u in 0xD800..0xDFFF) {
                    skipToClose()
                    return errTok(start, here, "invalid \\u escape: unpaired surrogate")
                }
                cp = u
            } else {
                skipToClose()
                return errTok(start, here, "invalid escape '\\${byteToString(e.toUByte())}' in character literal")
            }
        } else {
            val b0 = peek(0).code
            val seqStart = pos
            advance()
            if (b0 < 0x80) {
                cp = b0
            } else {
                val extra = if ((b0 and 0xE0) == 0xC0) 1 else if ((b0 and 0xF0) == 0xE0) 2 else if ((b0 and 0xF8) == 0xF0) 3 else -1
                if (extra < 0) {
                    skipToClose()
                    return errTok(start, at, "character literal is not valid UTF-8")
                }
                cp = b0 and ((1 shl (6 - extra)) - 1)
                for (i in 0 until extra) {
                    val bx = peek(0).code
                    if ((bx and 0xC0) != 0x80) {
                        skipToClose()
                        return errTok(start, at, "character literal is not valid UTF-8")
                    }
                    cp = (cp shl 6) or (bx and 0x3F)
                    advance()
                }
                if (!isValidUtf8(bytes, seqStart, pos)) {
                    skipToClose()
                    return errTok(start, at, "character literal is not valid UTF-8")
                }
            }
        }
        if (peek(0) != '\'') {
            val nlHit = atEnd() || peek(0) == '\n'
            skipToClose()
            return errTok(start, at, if (nlHit) "unterminated character literal" else "too many characters in a character literal")
        }
        advance()
        val tok = make(Tk.CharLit, start, at)
        tok.charValue = cp
        return tok
    }

    // Reads a run of digits (in `base`) and underscores into `digits`.
    // Returns false if an underscore is misplaced (leading/trailing).
    private fun digitRun(digits: StringBuilder, base: Int): Boolean {
        var ok = true
        var any = false
        var last = '\u0000'
        while (true) {
            val c = peek(0)
            val digit = if (base == 16) isAsciiHexDigit(c) else if (base == 2) (c == '0' || c == '1') else isAsciiDigit(c)
            if (digit) {
                digits.appendByte(c.toUByte())
                any = true
            } else if (c == '_') {
                if (!any) ok = false
            } else {
                break
            }
            last = c
            advance()
        }
        if (last == '_') ok = false
        return ok
    }

    private fun lexNumber(start: Int, at: SourceLoc): Token {
        val digits = StringBuilder()
        var ok = true
        var base = 10
        var isDouble = false
        if (peek(0) == '0' && (peek(1) == 'x' || peek(1) == 'X' || peek(1) == 'b' || peek(1) == 'B')) {
            base = if (peek(1) == 'x' || peek(1) == 'X') 16 else 2
            advance()
            advance()
            ok = digitRun(digits, base) && digits.length > 0
        } else {
            if (peek(0) != '.') ok = digitRun(digits, 10)
            if (peek(0) == '.' && isAsciiDigit(peek(1))) {
                isDouble = true
                digits.append('.')
                advance()
                ok = digitRun(digits, 10) && ok
            }
            if (peek(0) == 'e' || peek(0) == 'E') {
                val s = peek(1)
                if (isAsciiDigit(s) || ((s == '+' || s == '-') && isAsciiDigit(peek(2)))) {
                    isDouble = true
                    digits.append('e')
                    advance()
                    if (peek(0) == '+' || peek(0) == '-') {
                        digits.appendByte(peek(0).toUByte())
                        advance()
                    }
                    ok = digitRun(digits, 10) && ok
                }
            }
        }

        var unsignedSuffix = false
        if (peek(0) == 'u' || peek(0) == 'U') {
            unsignedSuffix = true
            advance()
        }
        var longSuffix = false
        if (peek(0) == 'L') {
            longSuffix = true
            advance()
        }
        if (isIdentChar(peek(0)) || (peek(0) == '.' && isAsciiDigit(peek(1)))) {
            while (isIdentChar(peek(0)) || (peek(0) == '.' && isAsciiDigit(peek(1)))) advance()
            return errTok(start, at, "invalid number literal '${textOf(start, pos)}'")
        }
        if (!ok) return errTok(start, at, "malformed number literal '${textOf(start, pos)}'")

        val text = digits.toString()
        if (isDouble) {
            if (longSuffix) return errTok(start, at, "a floating-point literal cannot have an 'L' suffix")
            if (unsignedSuffix) return errTok(start, at, "a floating-point literal cannot have a 'u' suffix")
            var v = parseDouble(text)
            if (v > 1.7976931348623157e308) {
                // Underflow to zero is fine (negative exponent); overflow is not.
                val epos = text.indexOf('e')
                if (epos >= 0 && text.byteAt(epos + 1).toInt().toChar() == '-') {
                    v = 0.0
                } else {
                    return errTok(start, at, "floating-point literal is out of range")
                }
            }
            val tok = make(Tk.DoubleLit, start, at)
            tok.doubleValue = v
            return tok
        }
        // Unsigned 64-bit magnitude: overflow when v * base + d > 2^64 - 1, i.e.
        // v > q or (v == q and d > r), with q, r = divmod(2^64 - 1, base).
        val q = if (base == 16) 1152921504606846975L else if (base == 2) 9223372036854775807L else 1844674407370955161L
        val r = if (base == 16) 15 else if (base == 2) 1 else 5
        var v = 0L
        for (i in 0 until text.length) {
            val d = hexDigitValue(text.byteAt(i).toInt())
            if (v !in 0L..q || (v == q && d > r)) return errTok(start, at, "integer literal is too large")
            v = v * base.toLong() + d.toLong()
        }
        val tok = make(Tk.IntLit, start, at)
        tok.intValue = v
        tok.longSuffix = longSuffix
        tok.unsignedSuffix = unsignedSuffix
        return tok
    }

    private fun nextTok(): Token {
        val start = pos
        val at = loc()
        if (atEnd()) return make(Tk.Eof, start, at)
        val c = peek(0)

        if (isIdentStart(c)) {
            while (isIdentChar(peek(0))) advance()
            val text = textOf(start, pos)
            return makeToken(keywordKind(text), text, at)
        }
        if (isAsciiDigit(c) || (c == '.' && isAsciiDigit(peek(1)))) return lexNumber(start, at)
        if (c == '"') return lexString(start, at)
        if (c == '$') return lexDollarString(start, at)
        if (c == '\'') return lexChar(start, at)

        val c1 = peek(1)
        val c2 = peek(2)
        return when (c) {
            '(' -> opTok(Tk.LParen, 1, start, at)
            ')' -> opTok(Tk.RParen, 1, start, at)
            '{' -> opTok(Tk.LBrace, 1, start, at)
            '}' -> opTok(Tk.RBrace, 1, start, at)
            '[' -> opTok(Tk.LBracket, 1, start, at)
            ']' -> opTok(Tk.RBracket, 1, start, at)
            ',' -> opTok(Tk.Comma, 1, start, at)
            ';' -> opTok(Tk.Semi, 1, start, at)
            '@' -> opTok(Tk.At, 1, start, at)
            ':' -> if (c1 == ':') opTok(Tk.ColonColon, 2, start, at) else opTok(Tk.Colon, 1, start, at)
            '.' -> if (c1 == '.') {
                if (c2 == '<') opTok(Tk.DotDotLt, 3, start, at) else opTok(Tk.DotDot, 2, start, at)
            } else opTok(Tk.Dot, 1, start, at)
            '?' -> if (c1 == '.') opTok(Tk.QuestionDot, 2, start, at)
                  else if (c1 == ':') opTok(Tk.Elvis, 2, start, at)
                  else opTok(Tk.Question, 1, start, at)
            '+' -> if (c1 == '+') opTok(Tk.PlusPlus, 2, start, at)
                  else if (c1 == '=') opTok(Tk.PlusAssign, 2, start, at)
                  else opTok(Tk.Plus, 1, start, at)
            '-' -> if (c1 == '-') opTok(Tk.MinusMinus, 2, start, at)
                  else if (c1 == '=') opTok(Tk.MinusAssign, 2, start, at)
                  else if (c1 == '>') opTok(Tk.Arrow, 2, start, at)
                  else opTok(Tk.Minus, 1, start, at)
            '*' -> if (c1 == '=') opTok(Tk.StarAssign, 2, start, at) else opTok(Tk.Star, 1, start, at)
            '/' -> if (c1 == '=') opTok(Tk.SlashAssign, 2, start, at) else opTok(Tk.Slash, 1, start, at)
            '%' -> if (c1 == '=') opTok(Tk.PercentAssign, 2, start, at) else opTok(Tk.Percent, 1, start, at)
            '=' -> if (c1 == '=') {
                if (c2 == '=') opTok(Tk.EqEqEq, 3, start, at) else opTok(Tk.EqEq, 2, start, at)
            } else opTok(Tk.Assign, 1, start, at)
            '!' -> if (c1 == '=') {
                if (c2 == '=') opTok(Tk.NotEqEq, 3, start, at) else opTok(Tk.NotEq, 2, start, at)
            } else opTok(Tk.Bang, 1, start, at)
            '<' -> if (c1 == '=') opTok(Tk.Le, 2, start, at) else opTok(Tk.Lt, 1, start, at)
            '>' -> if (c1 == '=') opTok(Tk.Ge, 2, start, at) else opTok(Tk.Gt, 1, start, at)
            '&' -> if (c1 == '&') opTok(Tk.AndAnd, 2, start, at)
                  else errTok(start, at, "unexpected character '&' (did you mean '&&' or 'and'?)")
            '|' -> if (c1 == '|') opTok(Tk.OrOr, 2, start, at)
                   else errTok(start, at, "unexpected character '|' (did you mean '||' or 'or'?)")
            '`' -> errTok(start, at, "backtick identifiers are not supported")
            else -> unexpectedChar(c.code, start, at)
        }
    }

    private fun unexpectedChar(c: Int, start: Int, at: SourceLoc): Token {
        if (c >= 0x80) {
            advance()
            while (!atEnd() && (peek(0).code and 0xC0) == 0x80) advance()
            return errTok(start, at, "unexpected non-ASCII character")
        }
        if (c < 0x20 || c == 0x7F) return errTok(start, at, "unexpected character (code $c)")
        return errTok(start, at, "unexpected character '${byteToString(c.toUByte())}'")
    }

    fun run(): ArrayList<Token> {
        while (true) {
            skipTrivia()
            val t = nextTok()
            push(t)
            if (t.kind == Tk.Eof) break
        }
        return out
    }
}

fun lexBytes(bytes: ReadOnlyArray<UByte>, diags: Diagnostics, fileId: Int): ArrayList<Token> =
    Lexer(bytes, bytes.size, diags, fileId).run()
