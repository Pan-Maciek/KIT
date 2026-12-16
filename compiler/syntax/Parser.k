// Recursive-descent + Pratt parser for .k source files. `Parser` wires together one
// cursor, which owns all position and error state, and the parsers that share it:
// ParserDecl.k, ParserClass.k, ParserStmt.k, ParserExpr.k and ParserType.k.

import kit.collection.*

import kit.core.*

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
    parse(tokens, null, diags)

// `source`: the text `tokens` were lexed from, if at hand.
fun parse(tokens: ArrayList<Token>, source: SourceText?, diags: Diagnostics): AstFile {
    val parser = Parser(tokens, diags)
    parser.cursor.source = source
    return parser.parseFile()
}

// For tools: the file keeps its source, comments and blank lines.
fun parseSourceWithTrivia(source: SourceText, diags: Diagnostics): AstFile {
    val lexed = lexSourceWithTrivia(source, diags)
    val file = parse(lexed.tokens, source, diags)
    file.source = source
    file.trivia = lexed.trivia
    return file
}
