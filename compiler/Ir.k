// IR data structures, reachability tree-shaking, and canonical .kir printer.

// IR type of a value of type `t`. Nullability is precise: `Foo?` is
// `ref<Foo?>`, `Foo` is `ref<Foo>`, `Array<Foo?>` is `ref<Foo?[]>`.
fun irTypeOf(t: SemType): String {
    if (t.irCache.isEmpty()) t.irCache = computeIrType(t)
    return t.irCache
}

private fun computeIrType(t: SemType): String = when (t.kind) {
    SemTypeKind.Int, SemTypeKind.Byte, SemTypeKind.Char -> "i32"
    SemTypeKind.Long -> "i64"
    SemTypeKind.Double -> "f64"
    SemTypeKind.Boolean -> "bool"
    SemTypeKind.String, SemTypeKind.Class, SemTypeKind.Array, SemTypeKind.Func,
    SemTypeKind.Any -> "ref<${irArrayInner(t)}>"
    SemTypeKind.Null -> "ref?"
    SemTypeKind.Param -> if (t.nullable) "${t.baseName()}?" else t.baseName()
    else -> "void"
}

// The IR spelling of class `c` in operands and types: `Box`, `Box<T>`, `Map<String, i32>`.
fun classIrRef(c: ClassSym): String {
    if (!c.irRefCache.isEmpty()) return c.irRefCache
    val gt = c.genericTemplate
    if (gt == null) {
        c.irRefCache = c.irBase()
        return c.irRefCache
    }
    val sb = StringBuilder()
    sb.append(c.irBase())
    sb.append(irTypeArgs(c.typeArgs))
    c.irRefCache = sb.toString()
    return c.irRefCache
}

// `<a, b>` for IR type arguments (empty for none). Byte and Char are i32 in
// registers, so they are i32 as type arguments.
fun irTypeArgs(args: ArrayList<SemType>): String {
    if (args.isEmpty()) return ""
    val sb = StringBuilder()
    sb.append("<")
    for (i in 0 until args.size()) {
        if (i > 0) sb.append(", ")
        val a = args[i]
        if (a.isKind(SemTypeKind.Byte)) sb.append("i32") else sb.append(irArrayInner(a))
    }
    sb.append(">")
    return sb.toString()
}

private fun irRegElem(t: SemType): String = when (t.kind) {
    SemTypeKind.Byte -> "i32"
    SemTypeKind.Unit, SemTypeKind.Nothing -> "void"
    else -> irArrayInner(t)
}

// Spelling of `t` inside ref<...> (with its `?`), e.g. "Foo?", "u8[]", "String?[]".
fun irArrayInner(t: SemType): String {
    val base = when (t) {
        is ClassType -> classIrRef(t.cls)
        is ParamType -> t.tp.name
        is ArrayType -> "${irArrayInner(t.elem)}[]"
        is FuncType -> {
            val sb = StringBuilder()
            sb.append("fn<(")
            for (i in 0 until t.params.size()) {
                if (i > 0) sb.append(", ")
                sb.append(irRegElem(t.params[i]))
            }
            sb.append(") -> ")
            sb.append(irRegElem(t.ret))
            sb.append(">")
            sb.toString()
        }
        is RangeType -> "void"
        is SimpleType -> when (t.kind) {
            SemTypeKind.Int, SemTypeKind.Char -> "i32"
            SemTypeKind.Byte -> "u8"
            SemTypeKind.Long -> "i64"
            SemTypeKind.Double -> "f64"
            SemTypeKind.Boolean -> "bool"
            SemTypeKind.String -> "String"
            SemTypeKind.Any -> "Any"
            SemTypeKind.Null -> return "ref?"
            else -> "void"
        }
    }
    return if (t.nullable && t.isRef()) "$base?" else base
}

// True for the nullable types `ref?`, `ref<...?>` and `T?`.
fun irIsNullable(t: String): Boolean =
    t.length >= 2 && (t.endsWith("?") || (t.length >= 4 && t.endsWith("?>")))

// True for an IR type parameter name (not a primitive or ref type).
fun irIsParam(t: String): Boolean =
    !t.isEmpty() && t != "i32" && t != "i64" && t != "f64" && t != "bool" && t != "u8" && t != "void" &&
    !t.startsWith("ref")

// True for the non-null ref types `ref` and `ref<...>` without a trailing `?`,
// and non-null type parameters (`T`: a `T?` value goes into it with `nonnull`).
fun irIsNonNullRef(t: String): Boolean = (t == "ref" || t.startsWith("ref<") || irIsParam(t)) && !irIsNullable(t)

// The non-null twin of an IR type: ref<Foo?> -> ref<Foo>, ref? -> ref, T? -> T; others unchanged.
fun irNonNull(t: String): String {
    if (t == "ref?") return "ref"
    if (t.endsWith("?>")) return "${t.substring(0, t.length - 2)}>"
    if (t.endsWith("?") && irIsParam(t)) return t.substring(0, t.length - 1)
    return t
}

fun storageTypeOf(t: SemType): String =
    if (t.isKind(SemTypeKind.Byte)) "u8" else irTypeOf(t)

fun storageSuffix(storageType: String): String = when (storageType) {
    "i32" -> "i32"
    "i64" -> "i64"
    "f64" -> "f64"
    "bool" -> "bool"
    "u8" -> "u8"
    else -> "ref"
}

fun irArrayElemStorage(t: SemType): String {
    val e = (t as ArrayType).elem
    return storageTypeOf(e)
}

// The op suffix for storage of type `t`: `.t` for an unbounded type
// parameter (its width depends on the instantiation), `.ref` for `T?` and a
// bounded `T`.
fun storageSuffixOf(t: SemType): String {
    if (t.isParam()) return if (t.isOpaqueParam()) "t" else "ref"
    return storageSuffix(storageTypeOf(t))
}

fun encodeIrString(s: String): String {
    val sb = StringBuilder()
    sb.appendChar('"')
    val hex = "0123456789abcdef"
    for (i in 0 until s.length) {
        val u = s.byteAt(i).toInt() and 0xFF
        if (u == '"'.code) sb.append("\\\"")
        else if (u == '\\'.code) sb.append("\\\\")
        else if (u == '\n'.code) sb.append("\\n")
        else if (u == '\t'.code) sb.append("\\t")
        else if (u < ' '.code || u == 127) {
            sb.append("\\x")
            sb.appendByte(hex.byteAt((u ushr 4) and 0xF))
            sb.appendByte(hex.byteAt(u and 0xF))
        } else {
            sb.appendByte(u.toByte())
        }
    }
    sb.appendChar('"')
    return sb.toString()
}

// `init`: the function that initializes the global lazily ("" for none).
class IrGlobal(val name: String, val type: String, val init: String)

class IrField(val name: String, val type: String)

class IrVMethod(
    val name: String,
    val params: ArrayList<String>,
    val ret: String,
    val impl: String
)

class IrIfaceImpl(
    val iface: String,
    val impls: ArrayList<String>
)

// `name` and `parent` include type parameters / arguments (`Box<T>`,
// `Box<i32>`), as do the super-interface and iface entries.
class IrClass(
    val name: String,
    val isInterface: Boolean,
    val isAbstract: Boolean,
    val parent: String
) {
    var equalsFn: String = ""
    var hashFn: String = ""
    val superInterfaces: ArrayList<String> = ArrayList<String>()
    val fields: ArrayList<IrField> = ArrayList<IrField>()
    val vtable: ArrayList<IrVMethod> = ArrayList<IrVMethod>()
    val ifaceImpls: ArrayList<IrIfaceImpl> = ArrayList<IrIfaceImpl>()
}

// `<this T, U: ref<Foo>>` (empty for none) for a function header.
fun irTypeParamsText(tps: ArrayList<TypeParamSym>, numThis: Int): String {
    if (tps.isEmpty()) return ""
    val sb = StringBuilder()
    sb.append("<")
    for (i in 0 until tps.size()) {
        if (i > 0) sb.append(", ")
        if (i < numThis) sb.append("this ")
        sb.append(tps[i].name)
        val b = tps[i].bound
        if (b != null) {
            sb.append(": ")
            sb.append(irTypeOf(b))
        }
    }
    sb.append(">")
    return sb.toString()
}

class IrReg(val name: String, val type: String)

class IrBlock(val label: String) {
    val instrs: ArrayList<String> = ArrayList<String>()
    var terminated: Boolean = false
}

class IrFunction(
    val name: String,
    val ret: String,
    val isExtern: Boolean
) {
    var typeParams: String = ""  // `<this T, U>` or empty
    val params: ArrayList<IrReg> = ArrayList<IrReg>()
    val captures: ArrayList<String> = ArrayList<String>()
    val locals: ArrayList<IrReg> = ArrayList<IrReg>()
    val blocks: ArrayList<IrBlock> = ArrayList<IrBlock>()
    val entryPrefix: ArrayList<String> = ArrayList<String>()
}

class IrModule {
    var entry: String = ""
    val globals: ArrayList<IrGlobal> = ArrayList<IrGlobal>()
    val classes: ArrayList<IrClass> = ArrayList<IrClass>()
    val functions: ArrayList<IrFunction> = ArrayList<IrFunction>()

    fun printToString(): String {
        val sb = StringBuilder()
        var first = true
        if (!entry.isEmpty()) {
            sb.append("entry ")
            sb.appendLine(entry)
            first = false
        }
        if (!globals.isEmpty()) {
            for (g in globals) {
                sb.append("global ")
                sb.append(g.name)
                sb.append(": ")
                if (g.init.isEmpty()) {
                    sb.appendLine(g.type)
                } else {
                    sb.append(g.type)
                    sb.append(" init ")
                    sb.appendLine(g.init)
                }
            }
            first = false
        }
        for (c in classes) {
            if (!first) sb.appendChar('\n')
            first = false
            printClass(sb, c)
        }
        for (fn in functions) {
            if (!first) sb.appendChar('\n')
            first = false
            printFunction(sb, fn)
        }
        return sb.toString()
    }

    private fun printClass(sb: StringBuilder, c: IrClass) {
        if (c.isInterface) {
            sb.append("interface ")
            sb.append(c.name)
            if (!c.superInterfaces.isEmpty()) {
                sb.append(" extends ")
                sb.appendJoined(c.superInterfaces, ", ")
            }
        } else {
            if (c.isAbstract) sb.append("abstract class ")
            else sb.append("class ")
            sb.append(c.name)
            if (!c.parent.isEmpty()) {
                sb.append(" extends ")
                sb.append(c.parent)
            }
        }
        sb.appendChar('\n')
        for (f in c.fields) {
            sb.append("  field ")
            sb.append(f.name)
            sb.append(": ")
            sb.appendLine(f.type)
        }
        for (vm in c.vtable) {
            sb.append("  vmethod ")
            sb.append(vm.name)
            sb.append("(")
            sb.appendJoined(vm.params, ", ")
            sb.append(")")
            if (vm.ret != "void") {
                sb.append(": ")
                sb.append(vm.ret)
            }
            if (!vm.impl.isEmpty()) {
                sb.append(" = ")
                sb.append(vm.impl)
            }
            sb.appendChar('\n')
        }
        for (ii in c.ifaceImpls) {
            sb.append("  iface ")
            sb.append(ii.iface)
            sb.append(" = [")
            for (i in 0 until ii.impls.size()) {
                if (i > 0) sb.append(", ")
                val im = ii.impls[i]
                sb.append(if (im.isEmpty()) "_" else im)
            }
            sb.appendLine("]")
        }
        if (!c.equalsFn.isEmpty()) {
            sb.append("  equals = ")
            sb.appendLine(c.equalsFn)
        }
        if (!c.hashFn.isEmpty()) {
            sb.append("  hash = ")
            sb.appendLine(c.hashFn)
        }
        sb.appendLine("end")
    }

    private fun printFunction(sb: StringBuilder, fn: IrFunction) {
        if (fn.isExtern) sb.append("extern fun ")
        else sb.append("fun ")
        sb.append(fn.name)
        sb.append(fn.typeParams)
        sb.append("(")
        for (i in 0 until fn.params.size()) {
            if (i > 0) sb.append(", ")
            sb.append("%")
            sb.append(fn.params[i].name)
            sb.append(": ")
            sb.append(fn.params[i].type)
        }
        sb.append(")")
        if (fn.ret != "void") {
            sb.append(": ")
            sb.append(fn.ret)
        }
        if (!fn.captures.isEmpty()) {
            sb.append(" captures ")
            sb.appendJoined(fn.captures, ", ")
        }
        sb.appendChar('\n')
        if (fn.isExtern) return
        if (!fn.locals.isEmpty()) {
            sb.append("  regs ")
            for (i in 0 until fn.locals.size()) {
                if (i > 0) sb.append(", ")
                sb.append("%")
                sb.append(fn.locals[i].name)
                sb.append(": ")
                sb.append(fn.locals[i].type)
            }
            sb.appendChar('\n')
        }
        for (bi in 0 until fn.blocks.size()) {
            val b = fn.blocks[bi]
            sb.append(b.label)
            sb.appendLine(":")
            if (bi == 0) {
                for (ins in fn.entryPrefix) {
                    sb.append("  ")
                    sb.appendLine(ins)
                }
            }
            for (ins in b.instrs) {
                sb.append("  ")
                sb.appendLine(ins)
            }
        }
        sb.appendLine("end")
    }
}

// --- Reachability analysis for stdlib tree-shaking ---

fun findIfaceImpl(c: ClassSym, iface: ClassSym, ivs: VSlotSym): FunSym? {
    var cur: ClassSym? = c
    while (cur != null) {
        val m = cur.methodsByName[ivs.name]
        if (m != null) return m
        cur = cur.parent
    }
    if (!ivs.impl.isAbstract) return ivs.impl
    for (si in c.allInterfaces) {
        if (si === iface) continue
        val m = si.methodsByName[ivs.name]
        if (m != null && !m.isAbstract) return m
    }
    return null
}

class Reachability(val prog: Program) {
    private val classes: HashSet<ClassSym> = HashSet<ClassSym>()
    private val funs: HashSet<FunSym> = HashSet<FunSym>()
    private val globals: HashSet<GlobalSym> = HashSet<GlobalSym>()
    private val funQueue: ArrayList<FunSym> = ArrayList<FunSym>()
    private val globalQueue: ArrayList<GlobalSym> = ArrayList<GlobalSym>()

    // Reachable generic code compares / hashes type-parameter values
    // (eq.t / hash.t): classes then need equals / hash hooks.
    var needEq: Boolean = false
    var needHash: Boolean = false
    var usesCell: Boolean = false

    fun hasClass(c: ClassSym): Boolean = classes.contains(c)
    fun hasFun(f: FunSym): Boolean = funs.contains(f)
    fun hasGlobal(g: GlobalSym): Boolean = globals.contains(g)

    fun run() {
        if (prog.emitModule >= 0) {
            // One module of a separate compilation: every declaration is a
            // root, and its classes get equality / hash hooks in case a user
            // hashes them.
            needEq = true
            needHash = true
            for (g in prog.globals) if (prog.emits(g.loc.file)) markGlobal(g)
            for (c in prog.classes) {
                if (c.isInstance() || !prog.emits(c.fileId)) continue
                markClass(c)
                val ct = c.ctor
                if (ct != null) markFun(ct)
                for (m in c.methods) markFun(m)
            }
            // Functions, and generic methods' definitions (not in `methods`).
            for (fn in prog.funs) {
                val own = fn.owner
                if (fn.isInstance || !prog.emits(fn.fileId)) continue
                if (own == null || !own.isInstance()) markFun(fn)
            }
        }
        for (g in prog.globals) {
            if (prog.emitModule < 0 && !prog.isStdlib(g.loc.file)) markGlobal(g)
        }
        for (c in prog.classes) {
            if (prog.emitModule < 0 && !prog.isStdlib(c.fileId)) {
                markClass(c)
                val ct = c.ctor
                if (ct != null) markFun(ct)
                for (m in c.methods) markFun(m)
            }
        }
        for (fn in prog.funs) {
            if (prog.emitModule < 0 && fn.owner == null && !prog.isStdlib(fn.fileId)) markFun(fn)
        }
        drain()
        // Hook functions of the reachable classes (which may reach more).
        var hooked = -1
        var hookedEq = false
        var hookedHash = false
        while (needEq || needHash) {
            val cs = ArrayList<ClassSym>()
            for (c in prog.classes) if (classes.contains(c)) cs.add(c)
            if (cs.size() == hooked && hookedEq == needEq && hookedHash == needHash) break
            hooked = cs.size()
            hookedEq = needEq
            hookedHash = needHash
            for (c in cs) {
                if (needHash) {
                    val h = c.hashCodeFn
                    if (h != null) markFun(h)
                }
                if (needEq) {
                    val e = if (c === prog.stringClass) c.methodsByName["equals"] ?: c.equality else c.equality
                    if (e != null && !e.isAbstract) markFun(e)
                }
            }
            drain()
        }
    }

    private fun drain() {
        while (!funQueue.isEmpty() || !globalQueue.isEmpty()) {
            while (!globalQueue.isEmpty()) {
                val g = globalQueue.pop()
                markType(g.type)
                val gd = g.decl
                val eo = g.enumOwner
                if (gd != null) {
                    walkExpr(gd.init)
                } else if (eo != null) {
                    markClass(eo)
                    val ct = eo.ctor
                    if (ct != null) markFun(ct)
                    if (g.isEnumEntriesArray) {
                        for (e in eo.enumEntries) markGlobal(e)
                    } else {
                        for (a in eo.decl.enumEntries[g.enumOrdinal].args) walkExpr(a)
                    }
                }
            }
            while (!funQueue.isEmpty()) {
                val fn = funQueue.pop()
                markType(fn.ret)
                for (p in fn.params) markType(p.type)
                val own = fn.owner
                if (own != null) markClass(own)
                if (fn.isCtor || fn.isInitBody) {
                    val o = own!!
                    val par = o.parent
                    val sargs = o.superArgs
                    if (par != null && sargs != null) {
                        val ib = par.initBody
                        if (ib != null) markFun(ib)
                        for (a in sargs) walkExpr(a)
                    }
                    for (m in o.decl.members) {
                        val pd = m.prop
                        val init = if (pd != null) pd.init else null
                        if (init != null) walkExpr(init)
                        if (m.kind == ClassMemberKind.Init) walkExpr(m.initBlock!!)
                    }
                } else if (!fn.isExternal && !fn.isAbstract) {
                    val decl = fn.decl
                    val body = if (decl != null) decl.body else null
                    if (body != null) walkExpr(body)
                }
            }
        }
    }

    private fun markEquality(q: Equality?) {
        if (q == null) return
        val fn = q.fn ?: prog.anyEqualsFn!!
        if (!fn.isAbstract) markFun(fn)
    }

    private fun markClass(c: ClassSym) {
        if (!classes.add(c)) return
        if (c.isInstance()) {  // emitted as its definition
            markClass(c.genericDef!!)
            for (a in c.typeArgs) markType(a)
            return
        }
        val par = c.parent
        if (par != null) markClass(par)
        // Called by the generated equals(Any).
        val q = c.equality
        if (prog.anyClass != null && !c.isInterface && q != null) {
            markType(q.params[0].type)
            if (!q.isAbstract) markFun(q)
        }
        val ib = c.initBody
        if (ib != null) markFun(ib)
        for (iface in c.interfaces) markClass(iface)
        for (iface in c.allInterfaces) markClass(iface)
        for (p in c.props) markType(p.type)
        for (vs in c.vtable) {
            markType(vs.decl.ret)
            for (p in vs.decl.params) markType(p.type)
            if (!c.isInterface && !vs.impl.isAbstract) markFun(vs.impl)
        }
        if (!c.isInterface) {
            for (iface in c.allInterfaces) {
                for (ivs in iface.vtable) {
                    val imp = findIfaceImpl(c, iface, ivs)
                    if (imp != null && !imp.isAbstract) markFun(imp)
                }
            }
        }
    }

    private fun markFun(f: FunSym) {
        if (!funs.add(f)) return
        if (f.isInstance) {  // a call of its definition
            markFun(f.definition())
            val own = f.owner
            if (own != null) markClass(own)
            for (a in f.ownTypeArgs) markType(a)
            return
        }
        funQueue.add(f)
    }

    private fun markGlobal(g: GlobalSym) {
        if (!globals.add(g)) return
        globalQueue.add(g)
    }

    private fun markType(tIn: SemType?) {
        val t = tIn ?: return
        when (t) {
            is ArrayType -> markType(t.elem)
            is ClassType -> markClass(t.cls)
            is FuncType -> {
                for (p in t.params) markType(p)
                markType(t.ret)
            }
            is SimpleType -> {
                val sc = prog.stringClass
                if (sc != null && t.isKind(SemTypeKind.String)) markClass(sc)
            }
            is RangeType, is ParamType -> {}
        }
    }

    private fun walkStmt(s: Stmt) {
        when (s) {
            is ExprStmt -> walkExpr(s.expr)
            is VarDeclStmt -> {
                val sym = s.sym
                if (sym != null) {
                    markType(sym.type)
                    if (sym.boxed) usesCell = true
                }
                walkExpr(s.init)
            }
            is AssignStmt -> {
                walkExpr(s.target)
                walkExpr(s.value)
            }
            is WhileStmt -> {
                walkExpr(s.cond)
                walkExpr(s.body)
            }
            is DoWhileStmt -> {
                walkExpr(s.body)
                walkExpr(s.cond)
            }
            is ForStmt -> {
                val sym = s.sym
                if (sym != null) markType(sym.type)
                val sz = s.iterSizeFn
                if (sz != null && !sz.isAbstract) markFun(sz)
                val gt = s.iterGetFn
                if (gt != null && !gt.isAbstract) markFun(gt)
                val io = s.iterOwner
                if (io != null) markClass(io)
                walkExpr(s.iterable)
                walkExpr(s.body)
            }
        }
    }

    private fun walkExpr(e: Expr) {
        markType(e.type)
        when (e) {
            is NameExpr -> {
                val g = e.global
                if (g != null) markGlobal(g)
                val p = e.prop
                if (p != null) markClass(p.owner)
            }
            is TemplateExpr -> walkExpr(e.concat!!)
            is UnaryExpr -> walkExpr(e.operand)
            is BinaryExpr -> {
                walkExpr(e.lhs)
                walkExpr(e.rhs)
                if (e.op == BinaryOp.Add && e.lhs.type.isKind(SemTypeKind.String)) {
                    val sp = prog.stringPlusFn
                    if (sp != null) markFun(sp)
                }
                if ((e.op == BinaryOp.Eq || e.op == BinaryOp.Ne) &&
                    e.lhs.type.isKind(SemTypeKind.String) && e.rhs.type.isKind(SemTypeKind.String)) {
                    val se = prog.stringEqualsFn
                    if (se != null) markFun(se)
                }
                if ((e.op == BinaryOp.Eq || e.op == BinaryOp.Ne) && e.lhs.type.isParam() && e.rhs.type.isParam())
                    needEq = true
                markEquality(e.equality)
            }
            is IncDecExpr -> walkExpr(e.target)
            is CallExpr -> {
                val fn = e.fn
                if (fn != null && !fn.isAbstract) markFun(fn)
                val cp = e.closureProp
                if (cp != null) markClass(cp.owner)
                val cg = e.closureGlobal
                if (cg != null) markGlobal(cg)
                val ho = e.hashOwner
                if (ho != null) markClass(ho)
                if (e.builtin == Builtin.HashOf && e.args.size() == 1 && e.args[0].type.isParam()) needHash = true
                for (a in e.args) walkExpr(a)
            }
            is LambdaExpr -> {
                for (p in e.paramSyms) markType(p.type)
                for (c in e.captures) {
                    markType(c.type)
                    if (c.boxed) usesCell = true
                }
                walkExpr(e.body)
            }
            is InvokeExpr -> {
                walkExpr(e.target)
                for (a in e.args) walkExpr(a)
            }
            is MemberCallExpr -> {
                val q = e.qualified
                if (q != null) {
                    walkExpr(q)
                    return
                }
                if (!e.isSuperCall) walkExpr(e.receiver)
                val fn = e.fn
                if (fn != null && !fn.isAbstract) markFun(fn)
                val cp = e.prop
                if (cp != null) markClass(cp.owner)
                val d = e.dispatchOwner
                if (d != null) markClass(d)
                for (a in e.args) walkExpr(a)
            }
            is MemberExpr -> {
                val q = e.qualified
                val eg = e.enumGlobal
                if (q != null) {
                    walkExpr(q)
                } else if (eg != null) {
                    markGlobal(eg)
                } else {
                    walkExpr(e.receiver)
                    val p = e.prop
                    if (p != null) markClass(p.owner)
                }
            }
            is IndexExpr -> {
                walkExpr(e.target)
                walkExpr(e.index)
                val gf = e.getFn
                if (gf != null && !gf.isAbstract) markFun(gf)
                val sf = e.setFn
                if (sf != null && !sf.isAbstract) markFun(sf)
                val d = e.dispatchOwner
                if (d != null) markClass(d)
            }
            is NotNullExpr -> walkExpr(e.operand)
            is ElvisExpr -> {
                walkExpr(e.lhs)
                walkExpr(e.rhs)
            }
            is IsExpr -> {
                walkExpr(e.operand)
                markType(e.targetType)
            }
            is CastExpr -> {
                walkExpr(e.operand)
                markType(e.targetType)
            }
            is RangeExpr -> {
                walkExpr(e.start)
                walkExpr(e.end)
                val st = e.step
                if (st != null) walkExpr(st)
            }
            is IfExpr -> {
                walkExpr(e.cond)
                walkExpr(e.thenBranch)
                val eb = e.elseBranch
                if (eb != null) walkExpr(eb)
            }
            is WhenExpr -> {
                var st: SemType? = null
                val sub = e.subject
                if (sub != null) {
                    walkExpr(sub)
                    st = sub.type
                }
                val sv = e.subjectVar
                if (sv != null) {
                    walkStmt(sv)
                    val vs = sv.sym
                    if (vs != null) st = vs.type
                }
                if (st != null && st.isKind(SemTypeKind.String)) {
                    val se = prog.stringEqualsFn
                    if (se != null) markFun(se)
                }
                for (br in e.branches) {
                    for (c in br.conds) {
                        if (c.kind == WhenCondKind.Is || c.kind == WhenCondKind.NotIs) markType(c.resolvedType)
                        else {
                            val ce = c.expr
                            if (ce != null) walkExpr(ce)
                        }
                        markEquality(c.equality)
                    }
                    walkExpr(br.body)
                }
            }
            is BlockExpr -> for (s in e.stmts) walkStmt(s)
            is ReturnExpr -> {
                val rv = e.value
                if (rv != null) walkExpr(rv)
            }
            else -> {}
        }
    }
}
