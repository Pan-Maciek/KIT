// Type syntax: type names, function and tuple types, type parameters. Also owns
// the tuple shapes of the file, which tuple expressions add to.

import kit.collection.*
import kit.core.*

class TypeParser(private val c: ParserCursor) {
    private var tupleShapes: ArrayList<TupleShape> = ArrayList<TupleShape>()

    // Tuple shapes met from now on are collected into `shapes`.
    internal fun recordTuplesInto(shapes: ArrayList<TupleShape>) {
        tupleShapes = shapes
    }

    // Checks the field names of a tuple and records its shape (`names` empty:
    // unnamed, of `size` fields); the name of its class.
    internal fun tupleShape(names: ArrayList<String>, size: Int, loc: SourceLoc): String {
        val fields = ArrayList<String>()
        val seen = HashSet<String>()
        for (n in names) {
            if (n == "_") c.fail("'_' cannot be a tuple field name")
            else if (!seen.add(n)) c.fail("duplicate tuple field '$n'")
            fields.add(n)
        }
        if (names.isEmpty()) for (i in 0 until size) fields.add("_$i")
        if (size < 2) c.fail("a tuple needs at least two fields")
        val shape = TupleShape(fields, !names.isEmpty(), loc)
        if (!c.failed()) tupleShapes.add(shape)
        return shape.className()
    }

    internal fun parseTypeParams(): ArrayList<TypeParam> {
        val params = ArrayList<TypeParam>()
        c.expect(Tk.Lt, "")
        c.pushNl(true)
        if (c.at(Tk.Gt)) {
            c.popNl()
            c.fail("expected a type parameter name")
            return params
        }
        while (!c.failed()) {
            if (c.at(Tk.KwIn) || (c.at(Tk.Ident) && (c.cur().text == "out" || c.cur().text == "reified") && c.peek(1).kind == Tk.Ident)) {
                c.popNl()
                c.fail("type parameter modifier '${c.cur().text}' is not supported yet")
                return params
            }
            // `error` is a keyword only before a name.
            val isError = c.at(Tk.Ident) && c.cur().text == "error" && c.peek(1).kind == Tk.Ident
            if (isError) c.advance()
            val t = c.expect(Tk.Ident, "(type parameter name)")
            if (c.failed()) {
                c.popNl()
                return params
            }
            var bound: TypeNode? = null
            if (c.at(Tk.Colon)) {
                if (isError) c.fail("an error type parameter cannot have a bound")
                c.advance()
                bound = parseType()
            }
            val tp = TypeParam(t.text, t.loc, bound)
            tp.isError = isError
            if (c.at(Tk.Assign) && !c.failed()) parseEmptyDefault(tp)
            params.add(tp)
            if (!c.at(Tk.Comma)) break
            c.advance()
            if (c.typeListEnds("(type parameter name)") || c.at(Tk.LParen) || c.at(Tk.LBrace)) break
        }
        c.expect(Tk.Gt, "to close the type parameter list")
        c.popNl()
        return params
    }

    // `= {}` after an error type parameter.
    private fun parseEmptyDefault(tp: TypeParam) {
        if (!tp.isError) {
            c.fail("only an error type parameter ('error E') can have a default")
            return
        }
        c.advance()  // '='
        c.expect(Tk.LBrace, "(the default of an error type parameter is '{}')")
        if (c.failed()) return
        if (!c.at(Tk.RBrace)) {
            c.fail("the default of an error type parameter can only be '{}'")
            return
        }
        c.advance()
        tp.emptyDefault = true
    }

    internal fun parseType(): TypeNode {
        if (c.at(Tk.LBrace)) return parseErrorSetType()
        if (c.at(Tk.LParen)) return parseParenOrFuncType()
        val t = c.expect(Tk.Ident, "(type name)")
        if (c.failed()) return c.dummyType()
        val tname = qualifiedRest(t.text)
        val args = ArrayList<TypeNode>()
        if (c.at(Tk.Lt) && !c.nl()) {
            if (!c.enter(1)) return c.dummyType()
            c.advance()
            c.pushNl(true)
            while (!c.failed()) {
                if (c.at(Tk.Star)) {
                    c.popNl()
                    c.leave(1)
                    c.fail("star projections are not supported")
                    return c.dummyType()
                }
                args.add(parseType())
                if (!c.at(Tk.Comma)) break
                c.advance()
                if (c.typeListEnds("(type name)")) break
            }
            c.expect(Tk.Gt, "to close the type arguments")
            c.popNl()
            c.leave(1)
        }
        var nullable = false
        if (c.at(Tk.Question) && !c.nl()) {
            nullable = true
            c.advance()
        }
        return TypeNode(tname, t.loc, args, nullable)
    }

    // A return type: `T`, `E!T`, `{ A, B }!T` or `!T`. The result is the node of
    // `T`, which carries the error side.
    internal fun parseReturnType(): TypeNode {
        if (c.at(Tk.Bang)) {
            c.advance()
            val ok = parseType()
            ok.inferredErrors = true
            return ok
        }
        if (c.at(Tk.LBrace)) {
            val set = parseErrorSet()
            c.expect(Tk.Bang, "after the error set of a return type")
            if (c.failed()) return set
            return withErrors(parseType(), set)
        }
        val t = parseType()
        if (c.at(Tk.Bang) && !c.nl() && c.peek(1).kind != Tk.Bang && !c.failed()) {
            c.advance()
            return withErrors(parseType(), t)
        }
        return t
    }

    private fun withErrors(ok: TypeNode, errors: TypeNode): TypeNode {
        // An empty set collapses: `{}!T` is `T`.
        if (!errors.isErrorSet || !errors.args.isEmpty()) ok.errors = errors
        return ok
    }

    // An error set as a type, e.g. a type argument: `{}`, `{ A, B }?`.
    private fun parseErrorSetType(): TypeNode {
        if (!c.enter(1)) return c.dummyType()
        val set = parseErrorSet()
        c.leave(1)
        if (c.at(Tk.Question) && !c.nl()) {
            set.nullable = true
            c.advance()
        }
        return set
    }

    // `{ A, B, ... }`
    internal fun parseErrorSet(): TypeNode {
        val loc = c.cur().loc
        val members = ArrayList<TypeNode>()
        val set = TypeNode("", loc, members, false)
        set.isErrorSet = true
        c.expect(Tk.LBrace, "to open an error set")
        if (c.failed()) return set
        c.pushNl(true)
        while (!c.failed() && !c.at(Tk.RBrace)) {
            members.add(parseType())
            if (!c.at(Tk.Comma)) break
            c.advance()
        }
        c.expect(Tk.RBrace, "to close the error set")
        c.popNl()
        return set
    }

    private fun parseParenOrFuncType(): TypeNode {
        if (!c.enter(1)) return c.dummyType()
        val r = parseParenOrFuncTypeInner()
        c.leave(1)
        return r
    }

    private fun parseParenOrFuncTypeInner(): TypeNode {
        val loc = c.cur().loc
        c.advance()  // '('
        c.pushNl(true)
        val params = ArrayList<TypeNode>()
        val names = ArrayList<String>()
        var mustBeFunc = false
        if (c.at(Tk.RParen)) {
            c.advance()
            mustBeFunc = true
        } else {
            while (!c.failed()) {
                if (c.at(Tk.Ident) && c.peek(1).kind == Tk.Colon) {
                    names.add(c.cur().text)
                    c.advance()
                    c.advance()
                }
                params.add(parseType())
                if (!c.at(Tk.Comma)) break
                c.advance()
                if (params.size() > 1 && c.at(Tk.RParen)) break
            }
            c.expect(Tk.RParen, "to close the parameter type list")
            mustBeFunc = params.size() > 1 || !names.isEmpty()
        }
        c.popNl()
        if (c.failed()) return c.dummyType()
        if (c.at(Tk.Arrow) && (!c.nl() || mustBeFunc)) {
            c.advance()
            val ret = parseReturnType()
            val fn = TypeNode("", loc, params, false)
            fn.isFunc = true
            fn.retType = ret
            return fn
        }
        // `(x: A, y: B)`: a tuple type.
        if (!names.isEmpty() && names.size() == params.size()) {
            val tuple = TypeNode(tupleShape(names, params.size(), loc), loc, params, false)
            if (c.at(Tk.Question) && !c.nl()) {
                c.advance()
                tuple.nullable = true
            }
            return if (c.failed()) c.dummyType() else tuple
        }
        if (mustBeFunc) {
            c.expect(Tk.Arrow, "in function type")
            return c.dummyType()
        }
        val inner = params[0]
        if (c.at(Tk.Question) && !c.nl()) {
            c.advance()
            inner.nullable = true
        }
        return inner
    }

    // After a type name `first`: the rest of a qualified name (`.b.Foo`), on the same line.
    internal fun qualifiedRest(first: String): String {
        if (!(c.at(Tk.Dot) && !c.nl() && c.peek(1).kind == Tk.Ident)) return first
        val sb = StringBuilder()
        sb.append(first)
        while (c.at(Tk.Dot) && !c.nl() && c.peek(1).kind == Tk.Ident) {
            c.advance()
            sb.append(".")
            sb.append(c.cur().text)
            c.advance()
        }
        return sb.toString()
    }
}
