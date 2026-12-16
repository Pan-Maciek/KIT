// Read-only scans over the token list that decide between two parses.

// The index of the '>' that closes the `<...>` starting at `toks[startIdx]` if what is between can be type
// arguments, else -1.

import kit.collection.*

import kit.core.*

private fun typeArgsEndAt(toks: ArrayList<Token>, startIdx: Int): Int {
    var depth = 0
    var i = startIdx
    var steps = 0
    var braces = 0  // inside an error set, `{ A, B }`
    while (steps < 256 && i < toks.size()) {
        val k = toks[i].kind
        if (k == Tk.Lt) {
            depth++
        } else if (k == Tk.Gt) {
            depth--
            if (depth == 0) return i
        } else if (k == Tk.LBrace && opensErrorSet(toks[i - 1].kind)) {
            braces++
        } else if (k == Tk.RBrace && braces > 0) {
            braces--
        } else if (k == Tk.Bang && braces == 0 && i + 1 < toks.size() &&
                   (toks[i - 1].kind == Tk.Ident || toks[i - 1].kind == Tk.RBrace) &&
                   (toks[i + 1].kind == Tk.Ident || toks[i + 1].kind == Tk.LParen)) {
            // `E!T` in a function type.
        } else if (k != Tk.Ident && k != Tk.Comma && k != Tk.Question && k != Tk.Dot &&
                   k != Tk.LParen && k != Tk.RParen && k != Tk.Arrow && k != Tk.Colon) {
            return -1
        }
        i++
        steps++
    }
    return -1
}

// Whether `<...>` starting at `toks[startIdx]` are type arguments of a call: a '('
// or '{' follows the closing '>' on the same line.
internal fun typeArgsThenCallAt(toks: ArrayList<Token>, startIdx: Int): Boolean {
    val end = typeArgsEndAt(toks, startIdx)
    if (end < 0 || end + 1 >= toks.size()) return false
    val nxt = toks[end + 1]
    return !nxt.nlBefore && (nxt.kind == Tk.LParen || nxt.kind == Tk.LBrace)
}

// Whether `<...>` starting at `toks[startIdx]` are the type arguments of a type that a static call is made on,
// `Box<Int>.of(1)`: '>' is followed by '.', a name, and '(' or '<', all on one line.
internal fun typeArgsThenDotCallAt(toks: ArrayList<Token>, startIdx: Int): Boolean {
    val end = typeArgsEndAt(toks, startIdx)
    if (end < 0 || end + 3 >= toks.size()) return false
    val dot = toks[end + 1]
    val name = toks[end + 2]
    val open = toks[end + 3]
    return dot.kind == Tk.Dot && !dot.nlBefore && name.kind == Tk.Ident && !name.nlBefore &&
        (open.kind == Tk.LParen || open.kind == Tk.Lt) && !open.nlBefore
}

// Whether a '{' after a token of kind `before` can open an error set in a type.
private fun opensErrorSet(before: Tk): Boolean =
    before == Tk.Lt || before == Tk.Comma || before == Tk.Arrow || before == Tk.LParen || before == Tk.Colon

// The index after the result type `T`, `E!T` or `{ A }!T` at `toks[start]`, or -1.
private fun skipResultTypeAt(toks: ArrayList<Token>, start: Int, depth: Int): Int {
    var i = skipTypeAt(toks, start, depth)
    if (i >= 0 && i < toks.size() && toks[i].kind == Tk.Bang) i = skipTypeAt(toks, i + 1, depth)
    return i
}

// The index after the type starting at `toks[start]`, or -1 if none does.
private fun skipTypeAt(toks: ArrayList<Token>, start: Int, depth: Int): Int {
    if (depth > 64 || start >= toks.size()) return -1
    var i = start
    if (toks[i].kind == Tk.LBrace) {
        i++
        while (i < toks.size() && (toks[i].kind == Tk.Ident || toks[i].kind == Tk.Comma || toks[i].kind == Tk.Dot)) i++
        if (i >= toks.size() || toks[i].kind != Tk.RBrace) return -1
        i++
        while (i < toks.size() && toks[i].kind == Tk.Question && !toks[i].nlBefore) i++
        return i
    }
    if (toks[i].kind == Tk.LParen) {
        i++
        if (i < toks.size() && toks[i].kind == Tk.RParen) {
            i++
        } else {
            while (true) {
                if (i + 1 < toks.size() && toks[i].kind == Tk.Ident && toks[i + 1].kind == Tk.Colon) {
                    i += 2
                }
                i = skipTypeAt(toks, i, depth + 1)
                if (i < 0) return -1
                if (i < toks.size() && toks[i].kind == Tk.Comma) {
                    i++
                    continue
                }
                break
            }
            if (i >= toks.size() || toks[i].kind != Tk.RParen) return -1
            i++
        }
        if (i < toks.size() && toks[i].kind == Tk.Arrow) {
            return skipResultTypeAt(toks, i + 1, depth + 1)
        }
        while (i < toks.size() && toks[i].kind == Tk.Question) i++
        return i
    }
    if (toks[i].kind == Tk.Ident) {
        i++
        if (i < toks.size() && toks[i].kind == Tk.Lt && !toks[i].nlBefore) {
            i++
            while (true) {
                i = skipTypeAt(toks, i, depth + 1)
                if (i < 0) return -1
                if (i < toks.size() && toks[i].kind == Tk.Comma) {
                    i++
                    continue
                }
                break
            }
            if (i >= toks.size() || toks[i].kind != Tk.Gt) return -1
            i++
        }
        if (i < toks.size() && toks[i].kind == Tk.Question && !toks[i].nlBefore) i++
        return i
    }
    return -1
}

// Whether a lambda body starting at `toks[start]` begins with a parameter list
// and '->'.
internal fun lambdaArrowAt(toks: ArrayList<Token>, start: Int): Boolean {
    var i = start
    if (i >= toks.size()) return false
    if (toks[i].kind == Tk.Arrow) return true
    while (i < toks.size()) {
        if (toks[i].kind != Tk.Ident) return false
        i++
        if (i < toks.size() && toks[i].kind == Tk.Colon) {
            i = skipTypeAt(toks, i + 1, 0)
            if (i < 0) return false
        }
        if (i < toks.size() && toks[i].kind == Tk.Comma) {
            i++
            continue
        }
        return i < toks.size() && toks[i].kind == Tk.Arrow
    }
    return false
}
