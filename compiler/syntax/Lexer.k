// Lexer for .k source files.

import kit.collection.*
import kit.core.*
import kit.text.*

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

// Comments and blank lines, kept only on request (docs/design/tooling.md §2.2).
enum class TriviaKind { LineComment, BlockComment, DocComment, BlankLine }

// A comment's span covers its delimiters but not the line break after it; a blank line's covers its whitespace.
class Trivia(val kind: TriviaKind, val span: Span)

class LexResult(val tokens: ArrayList<Token>, val trivia: ArrayList<Trivia>, val source: SourceText)

// `text` is set for identifiers, keywords and punctuation; literals are read through `loc` and the value fields.
class Token(
    val kind: Tk,
    val text: String,
    val loc: Span,
    var nlBefore: Boolean,
    var longSuffix: Boolean,
    var unsignedSuffix: Boolean,
    var intValue: Long,
    var doubleValue: Double,
    var charValue: Int,
    var strValue: String
)

fun makeToken(kind: Tk, text: String, loc: Span): Token =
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

// Whether the `len` bytes from `start` spell `s`.
private fun spells(bytes: ReadOnlyArray<UByte>, start: Int, len: Int, s: String): Boolean {
    if (len != s.length) return false
    for (i in 0 until len) if (bytes[start + i] != s.byteAt(i)) return false
    return true
}

private fun keywordKindSlice(bytes: ReadOnlyArray<UByte>, start: Int, len: Int): Tk {
    if (len !in 2..9) return Tk.Ident
    return when (bytes[start].toInt().toChar()) {
        'a' -> if (spells(bytes, start, len, "as")) Tk.KwAs else Tk.Ident
        'b' -> if (spells(bytes, start, len, "break")) Tk.KwBreak else Tk.Ident
        'c' ->
            if (spells(bytes, start, len, "class")) Tk.KwClass
            else if (spells(bytes, start, len, "continue")) Tk.KwContinue
            else Tk.Ident
        'd' -> if (spells(bytes, start, len, "do")) Tk.KwDo else Tk.Ident
        'e' -> if (spells(bytes, start, len, "else")) Tk.KwElse else Tk.Ident
        'f' ->
            if (spells(bytes, start, len, "fun")) Tk.KwFun
            else if (spells(bytes, start, len, "for")) Tk.KwFor
            else if (spells(bytes, start, len, "false")) Tk.KwFalse
            else Tk.Ident
        'i' ->
            if (spells(bytes, start, len, "if")) Tk.KwIf
            else if (spells(bytes, start, len, "in")) Tk.KwIn
            else if (spells(bytes, start, len, "is")) Tk.KwIs
            else if (spells(bytes, start, len, "interface")) Tk.KwInterface
            else Tk.Ident
        'n' -> if (spells(bytes, start, len, "null")) Tk.KwNull else Tk.Ident
        'o' -> if (spells(bytes, start, len, "object")) Tk.KwObject else Tk.Ident
        'p' -> if (spells(bytes, start, len, "package")) Tk.KwPackage else Tk.Ident
        'r' -> if (spells(bytes, start, len, "return")) Tk.KwReturn else Tk.Ident
        's' -> if (spells(bytes, start, len, "super")) Tk.KwSuper else Tk.Ident
        't' ->
            if (spells(bytes, start, len, "true")) Tk.KwTrue
            else if (spells(bytes, start, len, "this")) Tk.KwThis
            else if (spells(bytes, start, len, "throw")) Tk.KwThrow
            else if (spells(bytes, start, len, "try")) Tk.KwTry
            else if (spells(bytes, start, len, "typealias")) Tk.KwTypealias
            else if (spells(bytes, start, len, "typeof")) Tk.KwTypeof
            else Tk.Ident
        'v' ->
            if (spells(bytes, start, len, "val")) Tk.KwVal
            else if (spells(bytes, start, len, "var")) Tk.KwVar
            else Tk.Ident
        'w' ->
            if (spells(bytes, start, len, "while")) Tk.KwWhile
            else if (spells(bytes, start, len, "when")) Tk.KwWhen
            else Tk.Ident
        else -> Tk.Ident
    }
}

// The constant for a common soft keyword, so that lexing one makes no String; null for any other name.
private fun internSoftKeyword(bytes: ReadOnlyArray<UByte>, start: Int, len: Int): String? {
    if (len !in 2..11) return null
    return when (bytes[start].toInt().toChar()) {
        'a' -> if (spells(bytes, start, len, "abstract")) "abstract" else null
        'b' -> if (spells(bytes, start, len, "by")) "by" else null
        'c' ->
            if (spells(bytes, start, len, "constructor")) "constructor"
            else if (spells(bytes, start, len, "catch")) "catch"
            else null
        'd' -> if (spells(bytes, start, len, "downTo")) "downTo" else null
        'e' ->
            if (spells(bytes, start, len, "enum")) "enum"
            else if (spells(bytes, start, len, "error")) "error"
            else if (spells(bytes, start, len, "external")) "external"
            else null
        'f' -> if (spells(bytes, start, len, "final")) "final" else null
        'g' -> if (spells(bytes, start, len, "get")) "get" else null
        'i' ->
            if (spells(bytes, start, len, "internal")) "internal"
            else if (spells(bytes, start, len, "import")) "import"
            else if (spells(bytes, start, len, "inline")) "inline"
            else if (spells(bytes, start, len, "it")) "it"
            else null
        'l' -> if (spells(bytes, start, len, "lateinit")) "lateinit" else null
        'o' ->
            if (spells(bytes, start, len, "override")) "override"
            else if (spells(bytes, start, len, "open")) "open"
            else if (spells(bytes, start, len, "operator")) "operator"
            else if (spells(bytes, start, len, "out")) "out"
            else null
        'p' ->
            if (spells(bytes, start, len, "private")) "private"
            else if (spells(bytes, start, len, "protected")) "protected"
            else null
        'r' ->
            if (spells(bytes, start, len, "ref")) "ref"
            else if (spells(bytes, start, len, "reified")) "reified"
            else null
        's' ->
            if (spells(bytes, start, len, "sealed")) "sealed"
            else if (spells(bytes, start, len, "struct")) "struct"
            else if (spells(bytes, start, len, "set")) "set"
            else if (spells(bytes, start, len, "step")) "step"
            else null
        't' ->
            if (spells(bytes, start, len, "trait")) "trait"
            else if (spells(bytes, start, len, "type")) "type"
            else null
        'u' -> if (spells(bytes, start, len, "until")) "until" else null
        else -> null
    }
}

// The text of a keyword or punctuation token; "" for the other kinds.
private fun staticTokenText(k: Tk): String = when (k) {
    Tk.KwFun -> "fun"
    Tk.KwVal -> "val"
    Tk.KwVar -> "var"
    Tk.KwIf -> "if"
    Tk.KwElse -> "else"
    Tk.KwWhile -> "while"
    Tk.KwDo -> "do"
    Tk.KwFor -> "for"
    Tk.KwIn -> "in"
    Tk.KwReturn -> "return"
    Tk.KwBreak -> "break"
    Tk.KwContinue -> "continue"
    Tk.KwWhen -> "when"
    Tk.KwTrue -> "true"
    Tk.KwFalse -> "false"
    Tk.KwIs -> "is"
    Tk.KwAs -> "as"
    Tk.KwNull -> "null"
    Tk.KwClass -> "class"
    Tk.KwObject -> "object"
    Tk.KwInterface -> "interface"
    Tk.KwThis -> "this"
    Tk.KwSuper -> "super"
    Tk.KwThrow -> "throw"
    Tk.KwTry -> "try"
    Tk.KwPackage -> "package"
    Tk.KwTypealias -> "typealias"
    Tk.KwTypeof -> "typeof"
    Tk.LParen -> "("
    Tk.RParen -> ")"
    Tk.LBrace -> "{"
    Tk.RBrace -> "}"
    Tk.LBracket -> "["
    Tk.RBracket -> "]"
    Tk.Comma -> ","
    Tk.Semi -> ";"
    Tk.Colon -> ":"
    Tk.ColonColon -> "::"
    Tk.Dot -> "."
    Tk.DotDot -> ".."
    Tk.DotDotLt -> "..<"
    Tk.Arrow -> "->"
    Tk.Question -> "?"
    Tk.QuestionDot -> "?."
    Tk.Elvis -> "?:"
    Tk.At -> "@"
    Tk.Plus -> "+"
    Tk.Minus -> "-"
    Tk.Star -> "*"
    Tk.Slash -> "/"
    Tk.Percent -> "%"
    Tk.PlusPlus -> "++"
    Tk.MinusMinus -> "--"
    Tk.Bang -> "!"
    Tk.AndAnd -> "&&"
    Tk.OrOr -> "||"
    Tk.Assign -> "="
    Tk.PlusAssign -> "+="
    Tk.MinusAssign -> "-="
    Tk.StarAssign -> "*="
    Tk.SlashAssign -> "/="
    Tk.PercentAssign -> "%="
    Tk.EqEq -> "=="
    Tk.NotEq -> "!="
    Tk.EqEqEq -> "==="
    Tk.NotEqEq -> "!=="
    Tk.Lt -> "<"
    Tk.Gt -> ">"
    Tk.Le -> "<="
    Tk.Ge -> ">="
    else -> ""
}

// The only places that know what a doc comment looks like: `/** ... */` and `/// ...`, but not `/**/`,
// `/*** ... */` or `////`. `[start, end)` is the whole comment.
private fun isLineDocComment(bytes: ReadOnlyArray<UByte>, start: Int, end: Int): Boolean {
    val slash = '/'.code
    return end - start >= 3 && bytes[start].toInt() == slash && bytes[start + 1].toInt() == slash &&
        bytes[start + 2].toInt() == slash && (end - start == 3 || bytes[start + 3].toInt() != slash)
}

private fun isBlockDocComment(bytes: ReadOnlyArray<UByte>, start: Int, end: Int): Boolean {
    val slash = '/'.code
    val star = '*'.code
    if (end - start < 5) return false
    if (bytes[start].toInt() != slash || bytes[start + 1].toInt() != star || bytes[start + 2].toInt() != star) {
        return false
    }
    val next = bytes[start + 3].toInt()
    return next != star && next != slash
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
private class RawChunk(var text: String, val at: Span, val atLineStart: Boolean, var token: Int)

// Source text is bytes, not a String: a file need not be valid UTF-8 (the
// lexer reports invalid bytes where they appear).
class Lexer(val source: SourceText, val diags: Diagnostics, val collectTrivia: Boolean) {
    private val bytes: ReadOnlyArray<UByte> = source.bytes
    private val len: Int = source.bytes.size
    private val fileId: Int = source.fileId
    private var pos: Int = 0
    private var nlBefore: Boolean = false
    private var templateDepth: Int = 0
    private val out: ArrayList<Token> = ArrayList<Token>()
    // In source order; empty unless `collectTrivia`.
    val trivia: ArrayList<Trivia> = ArrayList<Trivia>()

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
        if (!atEnd()) pos++
    }

    private fun spanFrom(start: Int): Span = Span(fileId, start, pos - start)

    private fun pointSpan(atPos: Int): Span = Span(fileId, atPos, 0)

    private fun skipTrivia() {
        while (true) {
            if (collectTrivia && (pos == 0 || bytes[pos - 1].toInt() == 10)) noteBlankLine()
            val c = peek(0)
            if (c == '\n') {
                nlBefore = true
                advance()
            } else if (c == ' ' || c == '\t' || c == '\r' || c == '\u000C') {
                advance()
            } else if (c == '/' && peek(1) == '/') {
                val start = pos
                while (!atEnd() && peek(0) != '\n') advance()
                if (collectTrivia) noteLineComment(start)
            } else if (c == '/' && peek(1) == '*') {
                val start = pos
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
                if (depth > 0) {
                    diags.error(Span(fileId, start, 2), "unterminated block comment")
                } else if (collectTrivia) {
                    val kind = if (isBlockDocComment(bytes, start, pos)) TriviaKind.DocComment
                               else TriviaKind.BlockComment
                    trivia.add(Trivia(kind, spanFrom(start)))
                }
            } else {
                return
            }
        }
    }

    // At the start of a line: notes it if only whitespace comes before its line break.
    private fun noteBlankLine() {
        var ahead = 0
        while (peek(ahead) == ' ' || peek(ahead) == '\t' || peek(ahead) == '\r' || peek(ahead) == '\u000C') ahead++
        if (peek(ahead) != '\n') return
        if (ahead > 0 && peek(ahead - 1) == '\r') ahead--
        trivia.add(Trivia(TriviaKind.BlankLine, Span(fileId, pos, ahead)))
    }

    // The `//` comment from `start` to here, without the '\r' of a CRLF.
    private fun noteLineComment(start: Int) {
        var end = pos
        if (end > start && bytes[end - 1].toInt() == 13) end--
        val kind = if (isLineDocComment(bytes, start, end)) TriviaKind.DocComment else TriviaKind.LineComment
        trivia.add(Trivia(kind, Span(fileId, start, end - start)))
    }

    // A token from `start` to here.
    private fun make(kind: Tk, start: Int): Token =
        makeToken(kind, staticTokenText(kind), spanFrom(start))

    // Reports `msg` from `at` to here, and gives an Error token from `start`.
    private fun errTok(start: Int, at: Int, msg: String): Token {
        if (pos == start) advance()
        diags.error(spanFrom(at), msg)
        return make(Tk.Error, start)
    }

    private fun opTok(kind: Tk, count: Int, start: Int): Token {
        for (i in 0 until count) advance()
        return make(kind, start)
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
    private fun lexString(start: Int): Token {
        if (peek(1) == '"' && peek(2) == '"') return lexRawString(0, start)
        advance()
        val value = StringBuilder()
        var ok = true
        var template = false
        var chunkStart = pos
        var close = pos
        while (true) {
            if (atEnd() || peek(0) == '\n') {
                diags.error(spanFrom(start), "unterminated string literal")
                return make(Tk.Error, start)
            }
            val c = peek(0)
            val here = pos
            if (c == '"') {
                close = pos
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
                        if (ok) diags.error(spanFrom(here), "invalid \\u escape: expected 4 hex digits")
                        ok = false
                        continue
                    }
                    if (cp in 0xD800..0xDBFF && peek(0) == '\\' && peek(1) == 'u') {
                        val savePos = pos
                        advance()
                        advance()
                        val lo = unicodeEscape()
                        if (lo in 0xDC00..0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) shl 10) + (lo - 0xDC00)
                        } else {
                            pos = savePos
                        }
                    }
                    if (cp in 0xD800..0xDFFF) {
                        if (ok) diags.error(spanFrom(here), "invalid \\u escape: unpaired surrogate")
                        ok = false
                        continue
                    }
                    value.append(cp.toChar())
                    continue
                }
                if (e == '\n' || atEnd()) continue  // reported as unterminated
                if (ok) diags.error(spanFrom(here), "invalid escape '\\${byteToString(e.toUByte())}' in string literal")
                ok = false
                advance()
                continue
            }
            if (c == '$' && (isIdentStart(peek(1)) || peek(1) == '{')) {
                if (!template) {
                    push(makeToken(Tk.TemplateStart, "\"", Span(fileId, start, 1)))
                    template = true
                }
                ok = pushChunk(value, chunkStart, here) && ok
                value.clear()
                if (!lexTemplateExpr(1)) return make(Tk.Error, start)
                chunkStart = pos
                continue
            }
            value.appendByte(c.toUByte())
            advance()
        }
        if (template) {
            ok = pushChunk(value, chunkStart, close) && ok
            return makeToken(if (ok) Tk.TemplateEnd else Tk.Error, "\"", Span(fileId, close, 1))
        }
        val str = value.toString()
        if (ok && !validString(str, start)) ok = false
        if (!ok) return make(Tk.Error, start)
        val tok = make(Tk.StringLit, start)
        tok.strValue = str
        return tok
    }

    private fun validString(s: String, at: Int): Boolean {
        if (isValidUtf8(s.toByteArray(), 0, s.length)) return true
        diags.error(pointSpan(at), "string literal is not valid UTF-8")
        return false
    }

    // The literal text between two templates, if any, written in [from, to).
    private fun pushChunk(value: StringBuilder, from: Int, to: Int): Boolean {
        if (value.length == 0) return true
        val str = value.toString()
        if (!validString(str, from)) return false
        val tok = makeToken(Tk.StringLit, "", Span(fileId, from, to - from))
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
    private fun lexDollarString(start: Int): Token {
        val dollars = runLength('$', 0)
        val quotes = runLength('"', dollars)
        if (quotes == 0) return unexpectedChar('$'.code, start)
        for (i in 0 until dollars) advance()
        if (quotes < 3) return errTok(start, start, "a '\$' string needs three or more quotes: \$\"\"\"...\"\"\"")
        return lexRawString(dollars, start)
    }

    // A raw string, at its opening quotes: no escapes, closed by as many quotes
    // as opened it. With `dollars` > 0, that many `$` before a name or `{` start
    // a hole (further `$` before them are text). If a line break follows the
    // opening quotes, the string is multi-line: the closing quotes are on their
    // own line, the whitespace before them is removed from every line, and the
    // first and last line breaks are not part of the value. CRLF reads as LF.
    private fun lexRawString(dollars: Int, start: Int): Token {
        val quotes = runLength('"', 0)
        for (i in 0 until quotes) advance()
        val opening = spanFrom(start)
        var blank = 0
        while (peek(blank) == ' ' || peek(blank) == '\t' || peek(blank) == '\r') blank++
        val multiline = peek(blank) == '\n'
        if (multiline) {
            for (i in 0..blank) advance()
        }

        val chunks = ArrayList<RawChunk>()
        val value = StringBuilder()
        var chunkStart = pos
        // Where the last chunk ends, and where the closing quotes are.
        var tailEnd = pos
        var close = pos
        var chunkAtLineStart = multiline
        var lineStart = multiline
        var indent = ""
        while (true) {
            if (lineStart) {
                var width = 0
                while (peek(width) == ' ' || peek(width) == '\t') width++
                val closing = runLength('"', width)
                if (closing >= quotes) {
                    tailEnd = pos
                    indent = source.textOf(pos, pos + width)
                    for (i in 0 until width) advance()
                    close = pos
                    for (i in 0 until closing) advance()
                    if (closing > quotes) return tooManyQuotes(start, close)
                    break
                }
                lineStart = false
            }
            if (atEnd() || (!multiline && peek(0) == '\n')) {
                diags.error(spanFrom(start), "unterminated raw string literal")
                return make(Tk.Error, start)
            }
            val c = peek(0)
            if (c == '"') {
                val run = runLength('"', 0)
                val here = pos
                for (i in 0 until run) advance()
                if (run < quotes) {
                    for (i in 0 until run) value.append('"')
                    continue
                }
                if (multiline) {
                    diags.error(spanFrom(here), "the closing quotes of a multi-line raw string must be on their own line")
                    return make(Tk.Error, start)
                }
                if (run > quotes) return tooManyQuotes(start, here)
                tailEnd = here
                close = here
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
                if (chunks.isEmpty()) push(makeToken(Tk.TemplateStart, "\"", opening))
                val chunkAt = spanFrom(chunkStart)
                chunks.add(RawChunk(value.toString(), chunkAt, chunkAtLineStart, out.size()))
                push(makeToken(Tk.StringLit, "", chunkAt))
                value.clear()
                if (!lexTemplateExpr(dollars)) return make(Tk.Error, start)
                chunkStart = pos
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
        val tailAt = Span(fileId, chunkStart, tailEnd - chunkStart)
        chunks.add(RawChunk(tail, tailAt, chunkAtLineStart, if (template) out.size() else -1))
        if (template) push(makeToken(Tk.StringLit, "", tailAt))

        var ok = true
        for (i in 0 until chunks.size()) {
            val chunk = chunks[i]
            if (multiline && ok) ok = removeIndent(chunk, indent, i == chunks.size() - 1)
            if (ok) ok = validString(chunk.text, chunk.at.start)
        }
        if (!template) {
            if (!ok) return make(Tk.Error, start)
            val tok = make(Tk.StringLit, start)
            tok.strValue = chunks[0].text
            return tok
        }
        // Back to front, so that removing a token keeps the earlier indices.
        for (i in chunks.size() - 1 downTo 0) {
            val chunk = chunks[i]
            if (chunk.text.isEmpty()) out.removeAt(chunk.token) else out[chunk.token].strValue = chunk.text
        }
        return makeToken(if (ok) Tk.TemplateEnd else Tk.Error, "\"", Span(fileId, close, quotes))
    }

    private fun tooManyQuotes(start: Int, here: Int): Token {
        diags.error(spanFrom(here), "too many quotes: a raw string closes with as many as opened it")
        return make(Tk.Error, start)
    }

    // Removes `indent` from each line of `chunk`. A blank line may stop short
    // of it. False (after reporting) at a line that does not start with it.
    private fun removeIndent(chunk: RawChunk, indent: String, isLast: Boolean): Boolean {
        val text = chunk.text
        val result = StringBuilder()
        var from = 0
        var line = source.lineCol(chunk.at.start).line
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
                diags.error(pointSpan(source.lineStartOffset(line)),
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
        val start = pos
        for (i in 0 until dollars) advance()
        val braced = peek(0) == '{'
        val dollar = Span(fileId, start, if (braced) dollars + 1 else dollars)  // `$` or `${`
        push(makeToken(Tk.TemplateExprStart, "$", dollar))
        if (!braced) {
            push(nextTok())  // an identifier or keyword
            push(makeToken(Tk.TemplateExprEnd, "", pointSpan(pos)))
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
    private fun lexChar(start: Int): Token {
        advance() // opening '\''
        if (atEnd() || peek(0) == '\n') {
            diags.error(spanFrom(start), "unterminated character literal")
            return make(Tk.Error, start)
        }
        if (peek(0) == '\'') {
            advance()
            return errTok(start, start, "empty character literal")
        }
        var cp = 0
        if (peek(0) == '\\') {
            val here = pos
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
                    return errTok(start, start, "character literal is not valid UTF-8")
                }
                cp = b0 and ((1 shl (6 - extra)) - 1)
                for (i in 0 until extra) {
                    val bx = peek(0).code
                    if ((bx and 0xC0) != 0x80) {
                        skipToClose()
                        return errTok(start, start, "character literal is not valid UTF-8")
                    }
                    cp = (cp shl 6) or (bx and 0x3F)
                    advance()
                }
                if (!isValidUtf8(bytes, seqStart, pos)) {
                    skipToClose()
                    return errTok(start, start, "character literal is not valid UTF-8")
                }
            }
        }
        if (peek(0) != '\'') {
            val nlHit = atEnd() || peek(0) == '\n'
            skipToClose()
            return errTok(start, start, if (nlHit) "unterminated character literal" else "too many characters in a character literal")
        }
        advance()
        val tok = make(Tk.CharLit, start)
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

    private fun lexNumber(start: Int): Token {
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
            return errTok(start, start, "invalid number literal '${source.textOf(start, pos)}'")
        }
        if (!ok) return errTok(start, start, "malformed number literal '${source.textOf(start, pos)}'")

        val text = digits.toString()
        if (isDouble) {
            if (longSuffix) return errTok(start, start, "a floating-point literal cannot have an 'L' suffix")
            if (unsignedSuffix) return errTok(start, start, "a floating-point literal cannot have a 'u' suffix")
            // Underflow to zero is fine; overflow is not.
            val v = try parseDouble(text) catch {
                is NumberOverflow -> return errTok(start, start, "floating-point literal is out of range")
                else -> return errTok(start, start, "malformed number literal '${source.textOf(start, pos)}'")
            }
            val tok = make(Tk.DoubleLit, start)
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
            if (v !in 0L..q || (v == q && d > r)) return errTok(start, start, "integer literal is too large")
            v = v * base.toLong() + d.toLong()
        }
        val tok = make(Tk.IntLit, start)
        tok.intValue = v
        tok.longSuffix = longSuffix
        tok.unsignedSuffix = unsignedSuffix
        return tok
    }

    private fun nextTok(): Token {
        val start = pos
        if (atEnd()) return make(Tk.Eof, start)
        val c = peek(0)

        if (isIdentStart(c)) {
            while (isIdentChar(peek(0))) advance()
            val kind = keywordKindSlice(bytes, start, pos - start)
            if (kind != Tk.Ident) return make(kind, start)
            val text = internSoftKeyword(bytes, start, pos - start) ?: source.textOf(start, pos)
            return makeToken(kind, text, spanFrom(start))
        }
        if (isAsciiDigit(c) || (c == '.' && isAsciiDigit(peek(1)))) return lexNumber(start)
        if (c == '"') return lexString(start)
        if (c == '$') return lexDollarString(start)
        if (c == '\'') return lexChar(start)

        val c1 = peek(1)
        val c2 = peek(2)
        return when (c) {
            '(' -> opTok(Tk.LParen, 1, start)
            ')' -> opTok(Tk.RParen, 1, start)
            '{' -> opTok(Tk.LBrace, 1, start)
            '}' -> opTok(Tk.RBrace, 1, start)
            '[' -> opTok(Tk.LBracket, 1, start)
            ']' -> opTok(Tk.RBracket, 1, start)
            ',' -> opTok(Tk.Comma, 1, start)
            ';' -> opTok(Tk.Semi, 1, start)
            '@' -> opTok(Tk.At, 1, start)
            ':' -> if (c1 == ':') opTok(Tk.ColonColon, 2, start) else opTok(Tk.Colon, 1, start)
            '.' -> if (c1 == '.') {
                if (c2 == '<') opTok(Tk.DotDotLt, 3, start) else opTok(Tk.DotDot, 2, start)
            } else opTok(Tk.Dot, 1, start)
            '?' -> if (c1 == '.') opTok(Tk.QuestionDot, 2, start)
                  else if (c1 == ':') opTok(Tk.Elvis, 2, start)
                  else opTok(Tk.Question, 1, start)
            '+' -> if (c1 == '+') opTok(Tk.PlusPlus, 2, start)
                  else if (c1 == '=') opTok(Tk.PlusAssign, 2, start)
                  else opTok(Tk.Plus, 1, start)
            '-' -> if (c1 == '-') opTok(Tk.MinusMinus, 2, start)
                  else if (c1 == '=') opTok(Tk.MinusAssign, 2, start)
                  else if (c1 == '>') opTok(Tk.Arrow, 2, start)
                  else opTok(Tk.Minus, 1, start)
            '*' -> if (c1 == '=') opTok(Tk.StarAssign, 2, start) else opTok(Tk.Star, 1, start)
            '/' -> if (c1 == '=') opTok(Tk.SlashAssign, 2, start) else opTok(Tk.Slash, 1, start)
            '%' -> if (c1 == '=') opTok(Tk.PercentAssign, 2, start) else opTok(Tk.Percent, 1, start)
            '=' -> if (c1 == '=') {
                if (c2 == '=') opTok(Tk.EqEqEq, 3, start) else opTok(Tk.EqEq, 2, start)
            } else opTok(Tk.Assign, 1, start)
            '!' -> if (c1 == '=') {
                if (c2 == '=') opTok(Tk.NotEqEq, 3, start) else opTok(Tk.NotEq, 2, start)
            } else opTok(Tk.Bang, 1, start)
            '<' -> if (c1 == '=') opTok(Tk.Le, 2, start) else opTok(Tk.Lt, 1, start)
            '>' -> if (c1 == '=') opTok(Tk.Ge, 2, start) else opTok(Tk.Gt, 1, start)
            '&' -> if (c1 == '&') opTok(Tk.AndAnd, 2, start)
                  else errTok(start, start, "unexpected character '&' (did you mean '&&' or 'and'?)")
            '|' -> if (c1 == '|') opTok(Tk.OrOr, 2, start)
                   else errTok(start, start, "unexpected character '|' (did you mean '||' or 'or'?)")
            '`' -> errTok(start, start, "backtick identifiers are not supported")
            else -> unexpectedChar(c.code, start)
        }
    }

    private fun unexpectedChar(c: Int, start: Int): Token {
        if (c >= 0x80) {
            advance()
            while (!atEnd() && (peek(0).code and 0xC0) == 0x80) advance()
            return errTok(start, start, "unexpected non-ASCII character")
        }
        if (c < 0x20 || c == 0x7F) return errTok(start, start, "unexpected character (code $c)")
        return errTok(start, start, "unexpected character '${byteToString(c.toUByte())}'")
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

fun lexSource(source: SourceText, diags: Diagnostics): ArrayList<Token> =
    Lexer(source, diags, false).run()

// Also keeps comments and blank lines, for tools.
fun lexSourceWithTrivia(source: SourceText, diags: Diagnostics): LexResult {
    val lexer = Lexer(source, diags, true)
    val tokens = lexer.run()
    return LexResult(tokens, lexer.trivia, source)
}

// For bytes that `diags` does not know: errors then have no line or column when formatted.
fun lexBytes(bytes: ReadOnlyArray<UByte>, diags: Diagnostics, fileId: Int): ArrayList<Token> =
    lexSource(makeSourceText(fileId, "", bytes), diags)
