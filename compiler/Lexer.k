// Lexer for .k source files.

enum class Tk {
    Eof,
    Error,
    Ident,
    IntLit,
    DoubleLit,
    StringLit,
    CharLit,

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
    var intValue: Long,
    var intOverflow: Boolean,
    var doubleValue: Double,
    var charValue: Int,
    var strValue: String
)

fun makeToken(kind: Tk, text: String, loc: SourceLoc): Token =
    Token(kind, text, loc, false, false, 0L, false, 0.0, 0, "")

fun tkName(k: Tk): String = when (k) {
    Tk.Eof -> "end of file"
    Tk.Error -> "error"
    Tk.Ident -> "identifier"
    Tk.IntLit -> "integer literal"
    Tk.DoubleLit -> "number"
    Tk.StringLit -> "string literal"
    Tk.CharLit -> "character literal"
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

private fun isIdentStart(c: Int): Boolean =
    (c >= 97 && c <= 122) || (c >= 65 && c <= 90) || c == 95

private fun isDigit(c: Int): Boolean = c >= 48 && c <= 57

private fun isIdentChar(c: Int): Boolean = isIdentStart(c) || isDigit(c)

private fun isHex(c: Int): Boolean =
    isDigit(c) || (c >= 97 && c <= 102) || (c >= 65 && c <= 70)

private fun digitValue(c: Int): Int {
    if (isDigit(c)) return c - 48
    if (c >= 97 && c <= 102) return c - 97 + 10
    return c - 65 + 10
}

private fun keywordKind(s: String): Tk {
    val n = s.length
    if (n < 2 || n > 9) return Tk.Ident
    return when (s.byteAt(0).toInt()) {
        97 -> if (s == "as") Tk.KwAs else Tk.Ident
        98 -> if (s == "break") Tk.KwBreak else Tk.Ident
        99 -> if (s == "class") Tk.KwClass else if (s == "continue") Tk.KwContinue else Tk.Ident
        100 -> if (s == "do") Tk.KwDo else Tk.Ident
        101 -> if (s == "else") Tk.KwElse else Tk.Ident
        102 -> if (s == "fun") Tk.KwFun else if (s == "for") Tk.KwFor else if (s == "false") Tk.KwFalse else Tk.Ident
        105 -> if (s == "if") Tk.KwIf else if (s == "in") Tk.KwIn else if (s == "is") Tk.KwIs else if (s == "interface") Tk.KwInterface else Tk.Ident
        110 -> if (s == "null") Tk.KwNull else Tk.Ident
        111 -> if (s == "object") Tk.KwObject else Tk.Ident
        112 -> if (s == "package") Tk.KwPackage else Tk.Ident
        114 -> if (s == "return") Tk.KwReturn else Tk.Ident
        115 -> if (s == "super") Tk.KwSuper else Tk.Ident
        116 -> if (s == "true") Tk.KwTrue else if (s == "this") Tk.KwThis else if (s == "throw") Tk.KwThrow else if (s == "try") Tk.KwTry else if (s == "typealias") Tk.KwTypealias else if (s == "typeof") Tk.KwTypeof else Tk.Ident
        118 -> if (s == "val") Tk.KwVal else if (s == "var") Tk.KwVar else Tk.Ident
        119 -> if (s == "while") Tk.KwWhile else if (s == "when") Tk.KwWhen else Tk.Ident
        else -> Tk.Ident
    }
}

class Lexer(val src: String, val diags: Diagnostics, val fileId: Int) {
    private val bytes: ByteArray = src.toByteArray()
    private val len: Int = bytes.size
    private var pos: Int = 0
    private var line: Int = 1
    private var col: Int = 1
    private var nlBefore: Boolean = false

    private fun peek(ahead: Int): Int {
        val i = pos + ahead
        if (i >= len) return 0
        return bytes[i].toInt() and 0xFF
    }

    private fun atEnd(): Boolean = pos >= len

    private fun advance() {
        if (atEnd()) return
        if ((bytes[pos].toInt() and 0xFF) == 10) {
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
            if (c == 10) {
                nlBefore = true
                advance()
            } else if (c == 32 || c == 9 || c == 13 || c == 12) {
                advance()
            } else if (c == 47 && peek(1) == 47) {
                while (!atEnd() && peek(0) != 10) advance()
            } else if (c == 47 && peek(1) == 42) {
                val start = loc()
                advance()
                advance()
                var depth = 1
                while (depth > 0 && !atEnd()) {
                    if (peek(0) == 47 && peek(1) == 42) {
                        advance()
                        advance()
                        depth++
                    } else if (peek(0) == 42 && peek(1) == 47) {
                        advance()
                        advance()
                        depth--
                    } else {
                        if (peek(0) == 10) nlBefore = true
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
        makeToken(kind, src.substring(start, pos), at)

    private fun errTok(start: Int, at: SourceLoc, msg: String): Token {
        diags.error(at, msg)
        if (pos == start) advance()
        return make(Tk.Error, start, at)
    }

    private fun opTok(kind: Tk, count: Int, start: Int, at: SourceLoc): Token {
        for (i in 0 until count) advance()
        return make(kind, start, at)
    }

    private fun readHex4(at: SourceLoc): Int {
        var v = 0
        for (i in 0 until 4) {
            val c = peek(0)
            if (!isHex(c)) {
                diags.error(at, "invalid unicode escape")
                return -1
            }
            v = (v shl 4) or digitValue(c)
            advance()
        }
        return v
    }

    private fun readEscape(at: SourceLoc): Int {
        // backslash already consumed
        if (atEnd()) {
            diags.error(at, "unterminated escape sequence")
            return -1
        }
        val c = peek(0)
        advance()
        return when (c) {
            110 -> 10   // \n
            116 -> 9    // \t
            114 -> 13   // \r
            98 -> 8     // \b
            39 -> 39    // \'
            34 -> 34    // \"
            92 -> 92    // \\
            36 -> 36    // \$
            117 -> {    // \uXXXX
                val hi = readHex4(at)
                if (hi < 0) return -1
                if (hi >= 0xD800 && hi <= 0xDBFF && peek(0) == 92 && peek(1) == 117) {
                    advance()
                    advance()
                    val lo = readHex4(at)
                    if (lo < 0) return -1
                    if (lo >= 0xDC00 && lo <= 0xDFFF) {
                        return 0x10000 + ((hi - 0xD800) shl 10) + (lo - 0xDC00)
                    }
                    diags.error(at, "invalid unicode surrogate pair")
                    return -1
                }
                if (hi >= 0xD800 && hi <= 0xDFFF) {
                    diags.error(at, "invalid unicode surrogate")
                    return -1
                }
                hi
            }
            else -> {
                diags.error(at, "unknown escape sequence")
                -1
            }
        }
    }

    private fun readUtf8Char(at: SourceLoc): Int {
        val b0 = peek(0)
        advance()
        if (b0 < 0x80) return b0
        if ((b0 and 0xE0) == 0xC0) {
            val b1 = peek(0)
            advance()
            return ((b0 and 0x1F) shl 6) or (b1 and 0x3F)
        }
        if ((b0 and 0xF0) == 0xE0) {
            val b1 = peek(0)
            advance()
            val b2 = peek(0)
            advance()
            return ((b0 and 0x0F) shl 12) or ((b1 and 0x3F) shl 6) or (b2 and 0x3F)
        }
        if ((b0 and 0xF8) == 0xF0) {
            val b1 = peek(0)
            advance()
            val b2 = peek(0)
            advance()
            val b3 = peek(0)
            advance()
            return ((b0 and 0x07) shl 18) or ((b1 and 0x3F) shl 12) or ((b2 and 0x3F) shl 6) or (b3 and 0x3F)
        }
        diags.error(at, "invalid UTF-8 byte")
        return -1
    }

    private fun lexString(start: Int, at: SourceLoc): Token {
        advance() // '"'
        if (peek(0) == 34 && peek(1) == 34) {
            return errTok(start, at, "raw strings are not supported yet")
        }
        val sb = StringBuilder()
        var ok = true
        while (!atEnd() && peek(0) != 34 && peek(0) != 10) {
            val c = peek(0)
            if (c == 92) {
                val escLoc = loc()
                advance()
                val cp = readEscape(escLoc)
                if (cp < 0) ok = false
                else sb.appendChar(cp.toChar())
            } else if (c == 36 && (isIdentStart(peek(1)) || peek(1) == 123)) {
                diags.error(loc(), "string templates are not supported yet")
                ok = false
                advance()
            } else {
                sb.appendByte(c.toByte())
                advance()
            }
        }
        if (atEnd() || peek(0) != 34) {
            diags.error(at, "unterminated string literal")
            return make(Tk.Error, start, at)
        }
        advance() // closing '"'
        if (!ok) return make(Tk.Error, start, at)
        val tok = make(Tk.StringLit, start, at)
        tok.strValue = sb.toString()
        return tok
    }

    private fun lexChar(start: Int, at: SourceLoc): Token {
        advance() // '\''
        if (atEnd() || peek(0) == 10 || peek(0) == 39) {
            if (peek(0) == 39) advance()
            return errTok(start, at, "empty character literal")
        }
        var cp = 0
        if (peek(0) == 92) {
            val escLoc = loc()
            advance()
            cp = readEscape(escLoc)
        } else {
            cp = readUtf8Char(at)
        }
        if (atEnd() || peek(0) != 39) {
            while (!atEnd() && peek(0) != 39 && peek(0) != 10) advance()
            if (peek(0) == 39) advance()
            return errTok(start, at, "unterminated character literal")
        }
        advance() // '\''
        if (cp < 0) return make(Tk.Error, start, at)
        val tok = make(Tk.CharLit, start, at)
        tok.charValue = cp
        return tok
    }

    private fun lexNumber(start: Int, at: SourceLoc): Token {
        val c0 = peek(0)
        val c1 = peek(1)
        if (c0 == 48 && (c1 == 120 || c1 == 88 || c1 == 98 || c1 == 66)) {
            val isHexRadix = c1 == 120 || c1 == 88
            val radix = if (isHexRadix) 16L else 2L
            advance()
            advance()
            var acc = 0L
            var digits = 0
            var overflow = false
            while (!atEnd()) {
                val c = peek(0)
                if (c == 95) {
                    advance()
                    continue
                }
                val valid = if (isHexRadix) isHex(c) else (c == 48 || c == 49)
                if (!valid) break
                val d = digitValue(c).toLong()
                // unsigned-like check for 64-bit magnitude
                val shifted = acc ushr (if (isHexRadix) 60 else 63)
                if (shifted != 0L) overflow = true
                acc = acc * radix + d
                digits++
                advance()
            }
            if (digits == 0) return errTok(start, at, "expected digits in integer literal")
            var isLong = false
            if (peek(0) == 76) {
                isLong = true
                advance()
            }
            val tok = make(Tk.IntLit, start, at)
            tok.longSuffix = isLong
            tok.intValue = acc
            tok.intOverflow = overflow
            return tok
        }

        // Decimal integer or double.
        val clean = StringBuilder()
        var isDouble = false
        while (!atEnd()) {
            val c = peek(0)
            if (isDigit(c)) {
                clean.appendByte(c.toByte())
                advance()
            } else if (c == 95) {
                advance()
            } else {
                break
            }
        }
        if (peek(0) == 46 && isDigit(peek(1))) {
            isDouble = true
            clean.appendByte(46.toByte())
            advance()
            while (!atEnd()) {
                val c = peek(0)
                if (isDigit(c)) {
                    clean.appendByte(c.toByte())
                    advance()
                } else if (c == 95) {
                    advance()
                } else {
                    break
                }
            }
        }
        if (peek(0) == 101 || peek(0) == 69) {
            isDouble = true
            clean.appendByte(peek(0).toByte())
            advance()
            if (peek(0) == 43 || peek(0) == 45) {
                clean.appendByte(peek(0).toByte())
                advance()
            }
            var expDigits = 0
            while (!atEnd()) {
                val c = peek(0)
                if (isDigit(c)) {
                    clean.appendByte(c.toByte())
                    expDigits++
                    advance()
                } else if (c == 95) {
                    advance()
                } else {
                    break
                }
            }
            if (expDigits == 0) return errTok(start, at, "expected exponent digits")
        }

        if (isDouble) {
            val tok = make(Tk.DoubleLit, start, at)
            tok.doubleValue = parseDouble(clean.toString())
            return tok
        }

        var isLong = false
        if (peek(0) == 76) {
            isLong = true
            advance()
        }
        // Parse unsigned 64-bit magnitude from clean decimal string.
        val s = clean.toString()
        var acc = 0L
        var overflow = false
        // 9223372036854775808 = Long.MIN_VALUE magnitude (max allowed if negated)
        for (i in 0 until s.length) {
            val d = (s.byteAt(i).toInt() and 0xFF) - 48
            if (acc > 922337203685477580L || acc < 0L) {
                overflow = true
            } else if (acc == 922337203685477580L && d > 8) {
                overflow = true
            }
            acc = acc * 10L + d.toLong()
        }
        val tok = make(Tk.IntLit, start, at)
        tok.longSuffix = isLong
        tok.intValue = acc
        tok.intOverflow = overflow
        return tok
    }

    private fun nextTok(): Token {
        val start = pos
        val at = loc()
        if (atEnd()) return make(Tk.Eof, start, at)
        val c = peek(0)

        if (isIdentStart(c)) {
            while (isIdentChar(peek(0))) advance()
            val text = src.substring(start, pos)
            return makeToken(keywordKind(text), text, at)
        }
        if (isDigit(c) || (c == 46 && isDigit(peek(1)))) return lexNumber(start, at)
        if (c == 34) return lexString(start, at)
        if (c == 39) return lexChar(start, at)

        val c1 = peek(1)
        val c2 = peek(2)
        return when (c) {
            40 -> opTok(Tk.LParen, 1, start, at)
            41 -> opTok(Tk.RParen, 1, start, at)
            123 -> opTok(Tk.LBrace, 1, start, at)
            125 -> opTok(Tk.RBrace, 1, start, at)
            91 -> opTok(Tk.LBracket, 1, start, at)
            93 -> opTok(Tk.RBracket, 1, start, at)
            44 -> opTok(Tk.Comma, 1, start, at)
            59 -> opTok(Tk.Semi, 1, start, at)
            64 -> opTok(Tk.At, 1, start, at)
            58 -> if (c1 == 58) opTok(Tk.ColonColon, 2, start, at) else opTok(Tk.Colon, 1, start, at)
            46 -> if (c1 == 46) {
                if (c2 == 60) opTok(Tk.DotDotLt, 3, start, at) else opTok(Tk.DotDot, 2, start, at)
            } else opTok(Tk.Dot, 1, start, at)
            63 -> if (c1 == 46) opTok(Tk.QuestionDot, 2, start, at)
                  else if (c1 == 58) opTok(Tk.Elvis, 2, start, at)
                  else opTok(Tk.Question, 1, start, at)
            43 -> if (c1 == 43) opTok(Tk.PlusPlus, 2, start, at)
                  else if (c1 == 61) opTok(Tk.PlusAssign, 2, start, at)
                  else opTok(Tk.Plus, 1, start, at)
            45 -> if (c1 == 45) opTok(Tk.MinusMinus, 2, start, at)
                  else if (c1 == 61) opTok(Tk.MinusAssign, 2, start, at)
                  else if (c1 == 62) opTok(Tk.Arrow, 2, start, at)
                  else opTok(Tk.Minus, 1, start, at)
            42 -> if (c1 == 61) opTok(Tk.StarAssign, 2, start, at) else opTok(Tk.Star, 1, start, at)
            47 -> if (c1 == 61) opTok(Tk.SlashAssign, 2, start, at) else opTok(Tk.Slash, 1, start, at)
            37 -> if (c1 == 61) opTok(Tk.PercentAssign, 2, start, at) else opTok(Tk.Percent, 1, start, at)
            61 -> if (c1 == 61) {
                if (c2 == 61) opTok(Tk.EqEqEq, 3, start, at) else opTok(Tk.EqEq, 2, start, at)
            } else opTok(Tk.Assign, 1, start, at)
            33 -> if (c1 == 61) {
                if (c2 == 61) opTok(Tk.NotEqEq, 3, start, at) else opTok(Tk.NotEq, 2, start, at)
            } else opTok(Tk.Bang, 1, start, at)
            60 -> if (c1 == 61) opTok(Tk.Le, 2, start, at) else opTok(Tk.Lt, 1, start, at)
            62 -> if (c1 == 61) opTok(Tk.Ge, 2, start, at) else opTok(Tk.Gt, 1, start, at)
            38 -> if (c1 == 38) opTok(Tk.AndAnd, 2, start, at) else errTok(start, at, "unexpected '&'")
            124 -> if (c1 == 124) opTok(Tk.OrOr, 2, start, at) else errTok(start, at, "unexpected '|'")
            else -> errTok(start, at, "unexpected character")
        }
    }

    fun run(): ArrayList<Token> {
        val out = ArrayList<Token>()
        while (true) {
            skipTrivia()
            val t = nextTok()
            t.nlBefore = nlBefore
            nlBefore = false
            out.add(t)
            if (t.kind == Tk.Eof) break
        }
        return out
    }
}

fun lex(src: String, diags: Diagnostics, fileId: Int): ArrayList<Token> =
    Lexer(src, diags, fileId).run()
