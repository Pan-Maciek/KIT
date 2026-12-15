// The parser's position in the token list and everything that moves with it:
// newline sensitivity, error recovery and the nesting depth.

// Bound on the nesting depth of the AST, so later recursive passes (and the
// parser itself) cannot overflow the stack. Same limit as src/front/parser.cpp.
private val kMaxDepth = 256

class ParserCursor(private val toks: ArrayList<Token>, private val diags: Diagnostics) {
    private var pos: Int = 0
    private val nlIgnored: ArrayList<Boolean> = ArrayList<Boolean>()
    private var failed: Boolean = false
    private var depth: Int = 0
    // Set when nesting is too deep: parsing stops (the rest of the file is skipped).
    private var fatal: Boolean = false

    init {
        nlIgnored.add(false)
    }

    internal fun cur(): Token = toks[pos]

    internal fun peek(ahead: Int): Token {
        val i = pos + ahead
        return if (i < toks.size()) toks[i] else toks.last()
    }

    internal fun at(k: Tk): Boolean = cur().kind == k

    internal fun advance() {
        if (pos + 1 < toks.size()) pos++
    }

    internal fun pushNl(ignore: Boolean) {
        nlIgnored.add(ignore)
    }

    internal fun popNl() {
        nlIgnored.pop()
    }

    internal fun nl(): Boolean = cur().nlBefore && !nlIgnored.last()

    internal fun describe(t: Token): String = when (t.kind) {
        Tk.Ident -> "identifier '${t.text}'"
        Tk.IntLit, Tk.DoubleLit -> "number '${t.text}'"
        Tk.Eof -> "end of file"
        else -> tkName(t.kind)
    }

    // Adds `add` to the nesting depth; on overflow reports an error, stops
    // parsing and returns false. Pair with `leave(add)` when it returns true.
    internal fun enter(add: Int): Boolean {
        depth += add
        if (depth <= kMaxDepth) return true
        depth -= add
        if (!fatal) diags.error(cur().loc, "expression or block is nested too deeply")
        fatal = true
        failed = true
        pos = toks.size() - 1  // Eof
        return false
    }

    internal fun fail(loc: SourceLoc, msg: String) {
        if (!failed) {
            diags.error(loc, msg)
            failed = true
        }
    }

    internal fun fail(msg: String) {
        if (!failed) {
            if (!at(Tk.Error)) diags.error(cur().loc, msg)
            failed = true
        }
    }

    internal fun expect(k: Tk, ctx: String): Token {
        val t = cur()
        if (!at(k)) {
            if (ctx.isEmpty()) fail("expected ${tkName(k)}, found ${describe(t)}")
            else fail("expected ${tkName(k)} $ctx, found ${describe(t)}")
            return t
        }
        advance()
        return t
    }

    internal fun dummyExpr(): Expr = NullLitExpr(cur().loc)
    internal fun dummyType(): TypeNode = TypeNode("<error>", cur().loc, ArrayList<TypeNode>(), false)

    internal fun leave(amount: Int) {
        depth -= amount
    }

    // An error was reported in the construct being parsed.
    internal fun failed(): Boolean = failed

    // Parsing stopped for good.
    internal fun isFatal(): Boolean = fatal

    // Starts the next recoverable construct (a declaration, member or statement).
    internal fun clearFailure() {
        failed = fatal
    }

    // The current position, for `syncTop`/`syncStmt` to tell whether it moved.
    internal fun mark(): Int = pos

    // Token scans that look past the current one (ParserLookahead.k).
    internal fun typeArgsThenCall(ahead: Int): Boolean = typeArgsThenCallAt(toks, pos + ahead)
    internal fun typeArgsThenDotCall(ahead: Int): Boolean = typeArgsThenDotCallAt(toks, pos + ahead)
    internal fun hasLambdaArrow(): Boolean = lambdaArrowAt(toks, pos)

    internal fun syncTop(start: Int) {
        failed = fatal
        if (pos == start && !at(Tk.Eof)) advance()
        while (!at(Tk.Eof)) {
            val k = cur().kind
            if ((k == Tk.KwFun || k == Tk.KwClass || k == Tk.KwInterface ||
                 k == Tk.KwVal || k == Tk.KwVar || k == Tk.At) && (cur().nlBefore || pos == 0)) {
                return
            }
            advance()
        }
    }

    internal fun syncStmt(start: Int) {
        failed = fatal
        if (pos == start && !at(Tk.RBrace) && !at(Tk.Eof)) advance()
        var depth = 0
        while (!at(Tk.Eof)) {
            if (depth == 0) {
                if (at(Tk.RBrace)) return
                if (at(Tk.Semi)) {
                    advance()
                    return
                }
                if (cur().nlBefore && pos != start) return
            }
            if (at(Tk.LBrace)) depth++
            if (at(Tk.RBrace)) depth--
            advance()
        }
    }
}
