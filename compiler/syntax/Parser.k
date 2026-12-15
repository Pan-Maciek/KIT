// Recursive-descent + Pratt parser for .k source files. `Parser` wires together one
// cursor, which owns all position and error state, and the parsers that share it:
// ParserDecl.k, ParserClass.k, ParserStmt.k, ParserExpr.k and ParserType.k.

class Parser(toks: ArrayList<Token>, diags: Diagnostics) {
    internal val cursor: ParserCursor = ParserCursor(toks, diags)
    internal val types: TypeParser = TypeParser(cursor)
    internal val exprs: ExprParser = ExprParser(this)
    internal val stmts: StmtParser = StmtParser(this)
    internal val classes: ClassParser = ClassParser(this)
    internal val decls: DeclParser = DeclParser(this)
    // The name of the class or struct whose `constructor fun` is being parsed, else "": `Name { ... }` there is an
    // object literal, not a call with a trailing lambda.
    internal var ctorClass: String = ""

    fun parseFile(): AstFile = decls.parseFile()
}

fun parse(tokens: ArrayList<Token>, diags: Diagnostics): AstFile =
    Parser(tokens, diags).parseFile()
