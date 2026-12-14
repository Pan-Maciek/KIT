// Source locations and diagnostic collection for the self-hosted kit compiler.

class SourceLoc(val line: Int, val col: Int, val file: Int) {
    operator fun equals(other: SourceLoc): Boolean =
        line == other.line && col == other.col && file == other.file
    override fun hashCode(): ULong = ((file * 31 + line) * 31 + col).toULong()
}

class Diagnostic(val loc: SourceLoc, val message: String)

class Diagnostics {
    val files: ArrayList<String> = ArrayList<String>()
    val errors: ArrayList<Diagnostic> = ArrayList<Diagnostic>()

    fun addFile(name: String): Int {
        val id = files.size()
        files.add(name)
        return id
    }

    // Passes that look at the same declaration may both find what is wrong
    // with it: each message is kept once per location.
    fun error(loc: SourceLoc, msg: String) {
        for (d in errors) if (d.loc == loc && d.message == msg) return
        errors.add(Diagnostic(loc, msg))
    }

    fun hasErrors(): Boolean = !errors.isEmpty()
    fun count(): Int = errors.size()

    fun formatAll(): String {
        val sb = StringBuilder()
        for (i in 0 until errors.size()) {
            if (i > 0) sb.append('\n')
            val d = errors[i]
            if (d.loc.file >= 0 && d.loc.file < files.size() && d.loc.line > 0) {
                sb.append(files[d.loc.file])
                sb.append(":")
                sb.append(d.loc.line)
                sb.append(":")
                sb.append(d.loc.col)
                sb.append(": error: ")
            } else {
                sb.append("error: ")
            }
            sb.append(d.message)
        }
        return sb.toString()
    }
}
