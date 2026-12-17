import kit.collection.*
import kit.core.*
import kit.text.*

internal fun isBuiltinTypeName(n: String): Boolean = when (n) {
    "Int", "Long", "Double", "Boolean", "Byte", "Char", "Unit", "Nothing", "String",
    "Array", "ImmutableArray", "ReadOnlyArray",
    "Any", "Short", "Float", "UByte", "UShort", "UInt", "ULong" -> true
    else -> false
}

private fun isReservedIrTypeName(n: String): Boolean = when (n) {
    "i32", "i64", "f64", "bool", "u8", "i8", "i16", "u16", "u32", "u64", "char",
    "ref", "void", "String", "fn", "__kit_cell" -> true
    else -> false
}

private fun locLess(a: SourceLoc, b: SourceLoc): Boolean {
    if (a.fileId != b.fileId) return a.fileId < b.fileId
    return a.start < b.start
}

private type DeclItem = (loc: SourceLoc, cls: ClassDecl?, fn: FunDecl?)

// The declaration pass: symbols for classes, aliases, properties and functions,
// and the members of each class.

class Declarations(val checker: Checker, private val instances: InstanceTable) {
    private val prog: Program = checker.prog
    private val tc: TypeContext = checker.prog.types

    private fun primitiveNamed(name: String): SemType? = when (name) {
        "Byte" -> tc.byteT
        "UByte" -> tc.ubyteT
        "Short" -> tc.shortT
        "UShort" -> tc.ushortT
        "Int" -> tc.intT
        "UInt" -> tc.uintT
        "Long" -> tc.longT
        "ULong" -> tc.ulongT
        "Char" -> tc.charT
        "Boolean" -> tc.boolT
        "Double" -> tc.doubleT
        else -> null
    }

    // std's `class Int { fun ... }`: the methods of the primitive, as functions
    // taking the value as `this`. The class is in no list of classes: it has no
    // constructor, fields or supertypes, and its box is generated.
    private fun declarePrimitive(decl: ClassDecl, type: SemType) {
        val simple = simpleNameOf(decl.name)
        val c = ClassSym(
            prog.allocId(), simple, "", decl, null, ArrayList<SemType>(),
            false, false, false, false, decl.loc.fileId
        )
        c.type = type
        decl.sym = c
        prog.primitiveClasses[simple] = c
        prog.primitiveClassList.add(c)
    }

    private fun declarePrimitiveMethods(c: ClassSym) {
        for (m in c.decl.members) {
            val fn = declareFun(m.method!!, c, "", false)
            c.methods.add(fn)
            c.methodsByName[fn.name] = fn
        }
    }

    // std's `Error`, made first: the types of error parameters are sets under it.
    private fun declareErrorRoot() {
        for (decl in prog.file.classes) {
            if (simpleNameOf(decl.name) != "Error" || !prog.isStdlib(decl.loc.fileId) || !decl.typeParams.isEmpty())
                continue
            val c = ClassSym(
                prog.allocId(), decl.name, "", decl, null, ArrayList<SemType>(),
                decl.isPrivate, decl.isTrait, decl.isSealed, decl.isEnum, decl.loc.fileId
            )
            c.type = tc.classType(c)
            c.isErrorRoot = true
            c.irBaseName = stdIrClassName(decl.name)
            prog.errorClass = c
        }
    }

    private fun noteExceptionClass(c: ClassSym) {
        when (simpleNameOf(c.name)) {
            "Exception" -> prog.exceptionClass = c
            "UnhandledErrorException" -> prog.unhandledErrorClass = c
            "NullPointerException", "IndexOutOfBoundsException", "ClassCastException", "ArithmeticException",
            "IllegalStateException", "PanicException" -> prog.faultClasses.add(c)
            else -> {}
        }
    }

    internal fun declareAll() {
        declareErrorRoot()
        for (decl in prog.file.classes) {
            val simple = simpleNameOf(decl.name)
            val stdString = simple == "String" && prog.isStdlib(decl.loc.fileId)
            val stdAny = simple == "Any" && prog.isStdlib(decl.loc.fileId)
            val primitive = if (prog.isStdlib(decl.loc.fileId)) primitiveNamed(simple) else null
            if (primitive != null) {
                declarePrimitive(decl, primitive)
                continue
            }
            if (!stdString && !stdAny && (isBuiltinTypeName(simple) || isReservedIrTypeName(simple))) {
                checker.error(decl.loc, "'${decl.name}' cannot be used as a class name")
                continue
            }
            if (!decl.typeParams.isEmpty()) {
                checker.instantiation.validateTypeParams(decl.typeParams)
                if (decl.name in checker.topLevel.classes ||
                    decl.name in checker.topLevel.genericClasses) {
                    checker.error(decl.loc, "class '${decl.name}' is already declared")
                    continue
                }
                checker.topLevel.genericClasses[decl.name] = decl
                // The definition: checked and lowered once, with its
                // parameters as opaque types.
                val tps = ArrayList<TypeParamSym>()
                val targs = ArrayList<SemType>()
                checker.instantiation.newTypeParams(decl.typeParams, tps, targs, HashMap<String, SemType>())
                val def = ClassSym(
                    prog.allocId(), decl.name, checker.instantiation.displayName(decl, targs), decl, decl, targs,
                    decl.isPrivate, decl.isTrait, decl.isSealed, decl.isEnum, decl.loc.fileId
                )
                def.genericDef = def
                if (decl.tuple == null) def.irPrefix = prog.irPrefixOfFile(decl.loc.fileId)
                if (prog.isStdlib(decl.loc.fileId)) def.irBaseName = stdIrClassName(decl.name)
                for (i in 0 until tps.size()) {
                    def.typeParams.add(tps[i])
                    def.typeEnv[tps[i].name] = targs[i]
                }
                def.type = if (decl.isStruct) tc.structType(def) else tc.classType(def)
                decl.sym = def
                prog.classes.add(def)
                instances.classCache[(decl, targs)] = def
                continue
            }
            val root = prog.errorClass
            val c = if (root != null && root.decl === decl) root else ClassSym(
                prog.allocId(), decl.name, "", decl, null, ArrayList<SemType>(),
                decl.isPrivate, decl.isTrait, decl.isSealed, decl.isEnum, decl.loc.fileId
            )
            if (!stdString && !stdAny) c.irPrefix = prog.irPrefixOfFile(decl.loc.fileId)
            if (prog.isStdlib(decl.loc.fileId)) c.irBaseName = stdIrClassName(decl.name)
            decl.sym = c
            if (c !== root) {
                c.type = if (stdString) tc.stringT else if (stdAny) tc.anyT else if (decl.isStruct) tc.structType(c)
                         else tc.classType(c)
            }
            if (stdString) prog.stringClass = c
            if (stdAny) prog.anyClass = c
            if (simple == "ValueType" && prog.isStdlib(decl.loc.fileId)) prog.valueTypeClass = c
            if (prog.isStdlib(decl.loc.fileId)) noteExceptionClass(c)
            prog.classes.add(c)
            if (c.name in checker.topLevel.classes || c.name in checker.topLevel.genericClasses) {
                checker.error(decl.loc, "class '${c.name}' is already declared")
            } else {
                checker.topLevel.classes[c.name] = c
            }
        }

        for (c in prog.classes) {
            if (!c.isGenericDef()) continue
            val savedEnv = checker.typeEnv
            checker.typeEnv = c.typeEnv
            checker.instantiation.resolveBounds(c.typeParams)
            checker.typeEnv = savedEnv
        }

        for (a in prog.file.aliases) {
            if (isBuiltinTypeName(simpleNameOf(a.name)) || isReservedIrTypeName(simpleNameOf(a.name))) {
                checker.error(a.loc, "'${a.name}' cannot be used as a type name")
            } else if (a.name in checker.topLevel.classes ||
                a.name in checker.topLevel.genericClasses ||
                a.name in checker.topLevel.aliases) {
                checker.error(a.loc, "type '${a.name}' is already declared")
            } else {
                checker.topLevel.aliases[a.name] = AliasSym(a)
            }
        }
        // Resolve unused aliases too, to report their errors.
        for (a in prog.file.aliases) {
            val sym = checker.topLevel.aliases[a.name]
            if (sym != null) checker.typeRes.aliasType(sym, a.loc)
        }

        // Sort globals by (file, line, col) via insertion sort (stable).
        val gDecls = ArrayList<GlobalDecl>()
        gDecls.addAll(prog.file.globals)
        for (i in 1 until gDecls.size()) {
            val key = gDecls[i]
            var j = i - 1
            while (j >= 0 && locLess(key.loc, gDecls[j].loc)) {
                gDecls[j + 1] = gDecls[j]
                j--
            }
            gDecls[j + 1] = key
        }
        for (gd in gDecls) {
            var gt: SemType? = null
            val tn = gd.typeNode
            if (tn != null) {
                val rt = checker.resolveType(tn)
                if (rt.isUnit() || rt.isNothing()) {
                    checker.error(tn.loc, "properties of type ${rt.name()} are not supported")
                    gt = tc.errorT
                } else {
                    gt = rt
                }
            }
            val g = GlobalSym(
                prog.allocId(), gd.name, gt, gd.isVal, gd.isPrivate, gd.loc,
                prog.globals.size(), gd
            )
            val gSimple = if (prog.isStdlib(gd.loc.fileId)) simpleNameOf(gd.name) else gd.name
            g.irName = prog.irPrefixOfFile(gd.loc.fileId) + gSimple
            gd.sym = g
            prog.globals.add(g)
            if (g.name in checker.topLevel.globals) checker.error(gd.loc,
                "top-level property '${g.name}' is already " +
                "declared")
            else checker.topLevel.globals[g.name] = g
        }

        // Names declared by more than one top-level function.
        val funNames = HashSet<String>()
        val repeated = HashSet<String>()
        for (f in prog.file.funs) if (!funNames.add(f.name)) repeated.add(f.name)

        // Sort classes and functions together in source order.
        val items = ArrayList<DeclItem>()
        for (c in prog.file.classes) items.add((c.loc, c, null))
        for (f in prog.file.funs) items.add((f.loc, null, f))
        for (i in 1 until items.size()) {
            val key = items[i]
            var j = i - 1
            while (j >= 0 && locLess(key.loc, items[j].loc)) {
                items[j + 1] = items[j]
                j--
            }
            items[j + 1] = key
        }
        for (item in items) {
            val cd = item.cls
            if (cd != null) {
                val cs = cd.sym
                if (cs != null) declareClass(cs)
            } else {
                val fd = item.fn!!
                val generic = !fd.typeParams.isEmpty()
                if (generic) {
                    checker.instantiation.validateTypeParams(fd.typeParams)
                    if (fd.isExternal) checker.error(fd.loc, "'external' functions cannot have type parameters")
                }
                if (simpleNameOf(fd.name) == "__kit_init") checker.error(fd.loc,
                    "function name '__kit_init' is reserved for module initialization")
                if (fd.name in checker.topLevel.classes ||
                    fd.name in checker.topLevel.genericClasses) {
                    checker.error(fd.loc, "function '${fd.name}' conflicts with the constructor of class '${fd.name}'")
                }
                declareTopFun(fd, generic, fd.name in repeated)
            }
        }

        prog.anyEqualsFn = stdTopFun("anyEquals")
        prog.stringEqualsFn = stdTopFun("stringEquals")
        val sc = prog.stringClass
        if (sc != null) prog.stringPlusFn = sc.methodsByName["plus"]
    }

    // A std top-level function, in `kit.core` or the root package for older sources.
    private fun stdTopFun(name: String): FunSym? {
        for (key in arrayOf("kit.core.$name", name)) {
            val fn = checker.topLevel.funs[key]
            if (fn != null && prog.isStdlib(fn.fileId)) return fn
        }
        return null
    }

    private fun declareTopFun(fd: FunDecl, generic: Boolean, overloaded: Boolean) {
        val fn = if (generic) checker.instantiation.declareGenericDef(fd, null) else declareFun(fd, null, "", false)
        var set = checker.topLevel.overloads[fd.name]
        if (set == null) {
            set = ArrayList<FunSym>()
            checker.topLevel.overloads[fd.name] = set
        }
        if (overloaded) {
            if (simpleNameOf(fd.name) == "main") checker.error(fd.loc, "conflicting overloads: 'main' cannot be overloaded")
            val key = checker.members.sigKey(checker.paramTypes(fn), fn.ownTypeParams)
            for (other in set) {
                // Overloads are in one module; `collectNames` reports the others.
                if (prog.moduleOf(other.fileId) != prog.moduleOf(fn.fileId)) return
                if (checker.members.sigKey(checker.paramTypes(other), other.ownTypeParams) == key) {
                    checker.error(fd.loc,
                        "conflicting overloads: function '${fd.name}' is already declared with these " +
                        "parameter types")
                    return
                }
            }
            if (fd.bindingName.isEmpty() && fd.isExternal) {
                checker.error(fd.loc, "overloaded 'external' functions need explicit binding annotations")
            }
        }
        set.add(fn)
        if (generic) {
            if (fd.name !in checker.topLevel.genericFuns) checker.topLevel.genericFuns[fd.name] = fd
        } else if (fd.name !in checker.topLevel.funs) {
            checker.topLevel.funs[fd.name] = fn
        }
    }

    private val cSymbols = HashMap<String, FunSym>()

    private fun sameCSignature(a: FunSym, b: FunSym): Boolean {
        if (a.ret !== b.ret || a.params.size() != b.params.size()) return false
        for (i in 0 until a.params.size()) if (a.params[i].type !== b.params[i].type) return false
        return true
    }

    // `inst`: a member of an instance (or an instance of a generic function):
    // signature only, not checked or lowered, and not `decl.sym`.
    internal fun declareFun(decl: FunDecl, owner: ClassSym?, explicitIrName: String, inst: Boolean): FunSym {
        if (decl.isOperator) checkOperatorDecl(checker, decl, owner)
        val irName = if (!explicitIrName.isEmpty()) explicitIrName
                     else if (owner != null) "${owner.irBase()}::${decl.name}"
                     else prog.irPrefixOfFile(decl.loc.fileId) +
                         (if (prog.isStdlib(decl.loc.fileId)) simpleNameOf(decl.name) else decl.name)
        val fn = FunSym(
            prog.allocId(), decl.name, irName, decl, owner,
            false, decl.isExternal, decl.isPrivate,
            decl.isAbstract, decl.isOverride, decl.isFinal, decl.loc.fileId
        )
        if (!decl.bindingName.isEmpty() && !validIrIdent(decl.bindingName))
            checker.error(decl.loc, "invalid @${decl.bindingKind.annotation} symbol name '${decl.bindingName}'")
        fn.isProtected = decl.isProtected
        if (inst) {
            fn.isInstance = true
            instances.funs.add(fn)
        } else {
            decl.sym = fn
        }
        if (owner != null) {
            fn.thisVar = checker.newVar("this", owner.type, true, decl.loc)
            fn.typeEnv = owner.typeEnv
        }
        for (p in decl.params) {
            var t = if (p.inferred) tc.errorT else checker.resolveType(p.typeNode)  // inferred: set when it is known
            if (t.isUnit() || t.isNothing()) {
                checker.error(p.typeNode.loc, "parameters of type ${t.name()} are not supported")
                t = tc.errorT
            }
            fn.params.add(checker.newVar(p.name, t, true, p.loc))
        }
        val rt = decl.retType
        if (rt != null) {
            fn.ret = checker.resolveType(rt)
            if (rt.isFallible() && !inst) checker.errorChecks.declare(fn, decl, rt)
        }
        else if (!decl.exprBody || decl.isExternal || decl.isAbstract) fn.ret = tc.unitT
        if (decl.bindingKind == BindingKind.C) {
            for (p in fn.params) if (!p.type.isNumeric() && !p.type.isBorrowedBuffer() && !p.type.isNativePointer())
                checker.error(decl.loc, "unsupported @C parameter type ${p.type.name()}")
            if (fn.ret !== tc.unitT && !fn.ret!!.isNumeric() && !(fn.ret!!.nullable && fn.ret!!.isNativePointer()))
                checker.error(decl.loc, "unsupported @C result type ${fn.ret!!.name()}")
            val prior = cSymbols[decl.bindingName]
            if (prior != null && !sameCSignature(fn, prior))
                checker.error(decl.loc, "conflicting signatures for C symbol '${decl.bindingName}'")
            else cSymbols[decl.bindingName] = fn
        } else if (decl.bindingKind == BindingKind.Intrinsic) {
            when (lookupIntrinsic(decl.bindingName)) {
                null -> checker.error(decl.loc, "unknown intrinsic '${decl.bindingName}'")
                Intrinsic.Exit -> if (fn.params.size() != 1 || fn.params[0].type !== tc.intT || fn.ret !== tc.nothingT)
                    checker.error(decl.loc, "intrinsic 'exit' requires (Int): Nothing")
            }
        }
        if (decl.isExternal || decl.isAbstract || inst) fn.state = CheckState.Done
        if (!inst) prog.funs.add(fn)
        return fn
    }

    private fun addProp(
        c: ClassSym, name: String, type: SemType?, isVal: Boolean,
        isPrivate: Boolean, loc: SourceLoc, decl: PropertyDecl?
    ): PropSym {
        val p = PropSym(name, type, isVal, isPrivate, loc, c, c.props.size(), decl)
        c.props.add(p)
        if (name in c.propsByName) {
            checker.error(loc, "property '$name' is already declared in class '${c.name}'")
        } else {
            c.propsByName[name] = p
        }
        return p
    }

    // What a class with an `inline` property must be: a plain final class, the flat array being its tail.
    private fun checkInlineClass(c: ClassSym, pd: PropertyDecl) {
        val what = if (c.isInterface) "a trait" else if (c.decl.isStruct) "a struct" else if (c.isEnum) "an enum"
                   else if (c.isObject()) "an object"
                   else if (!c.decl.typeParams.isEmpty()) "a generic class" else null
        if (what != null) {
            checker.error(pd.loc, "an 'inline' property cannot be declared in $what")
            return
        }
        var count = 0
        for (p in c.props) if (p.isInline()) count++
        if (count > 1) checker.error(pd.loc, "a class can have only one 'inline' property")
        val ptn = pd.typeNode
        if (ptn != null) {
            val ps = c.propsByName[pd.name]
            if (ps != null && ps.decl === pd) {
                val t = ps.type
                if (t != null) checkInlineType(t, ptn.loc)
            }
        }
    }

    // The type of an `inline` property: a non-null Array or ImmutableArray of a primitive.
    internal fun checkInlineType(t: SemType, loc: SourceLoc): Boolean {
        if (t.isError()) return false
        if (t !is ArrayType || t.nullable || t.arrayKind == ArrayKind.ReadOnly || !t.elem.isPrimitiveKind() ||
            t.elem.nullable) {
            checker.error(loc, "an 'inline' property must be an 'Array' or 'ImmutableArray' of a primitive type " +
                "(not ${t.name()})")
            return false
        }
        return true
    }

    internal fun declareClass(c: ClassSym) {
        val savedEnv = checker.typeEnv
        val savedSuppress = checker.suppress
        checker.typeEnv = c.typeEnv
        checker.suppress = if (c.isInstance()) 1 else 0
        declareClassInner(c)
        checker.typeEnv = savedEnv
        checker.suppress = savedSuppress
    }

    private fun checkStructMembers(c: ClassSym) {
        for (m in c.decl.members) {
            if (m.kind == ClassMemberKind.Property && isComputed(m.prop!!)) continue  // `val size: Int get() = ...`
            if (m.kind != ClassMemberKind.Method) {
                val pd = m.prop
                val loc = if (pd != null) pd.loc else m.initBlock!!.loc
                checker.error(loc, if (pd != null && pd.isDelegateField) "a struct cannot have a delegated property"
                           else if (pd != null) "a struct's fields are declared in its constructor"
                           else "a struct cannot have 'init' blocks")
                continue
            }
            val md = m.method!!
            // As for classes, custom equality is `operator fun equals(S)` with `hashCode()`.
            val inherited = md.name == "hashCode" || md.name == "toString"
            if (inherited && !md.isOverride)
                checker.error(md.loc, "'${md.name}' overrides 'ValueType.${md.name}' and needs 'override'")
            if (md.isAbstract || (md.isOverride && !inherited) || md.isFinal || md.isExternal)
                checker.error(md.loc, "a struct method cannot be 'abstract', 'override' or 'final'")
            if (!md.typeParams.isEmpty()) checker.error(md.loc, "struct methods cannot declare type parameters yet")
        }
    }

    // A trait's parameters, and the functions that store the initial values of its fields (`$fields`) and run its
    // `init` blocks (`$init`) for each class that implements it.
    private fun declareTraitParts(c: ClassSym) {
        val decl = c.decl
        val generic = !decl.typeParams.isEmpty()
        val pnames = HashSet<String>()
        for (param in decl.params) {
            var t = checker.resolveType(param.typeNode)
            if (t.isUnit() || t.isNothing()) {
                checker.error(param.typeNode.loc, "parameters of type ${t.name()} are not supported")
                t = tc.errorT
            }
            if (!pnames.add(param.name)) checker.error(param.loc, "conflicting declarations: parameter " +
                "'${param.name}' is already declared")
            c.traitParams.add(checker.newVar(param.name, t, true, param.loc))
        }
        var fields = false
        var inits = false
        for (m in decl.members) {
            val pd = m.prop
            if (pd != null && pd.init != null) fields = true
            if (m.kind == ClassMemberKind.Init) inits = true
        }
        if (generic && (fields || inits || !decl.params.isEmpty())) {
            checker.error(decl.loc, "a generic trait cannot have parameters, field initializers or 'init' blocks yet")
            return
        }
        if (fields) c.traitFields = traitFun(c, "\$fields", 1)
        if (inits) c.traitInit = traitFun(c, "\$init", 2)
    }

    private fun traitFun(c: ClassSym, name: String, role: Int): FunSym {
        val fn = FunSym(
            prog.allocId(), name, "${c.irBase()}::$name", null, c,
            false, false, false, false, false, false, c.fileId
        )
        fn.traitRole = role
        fn.ret = tc.unitT
        fn.thisVar = checker.newVar("this", c.type, true, c.decl.loc)
        fn.typeEnv = c.typeEnv
        fn.params.addAll(c.traitParams)
        prog.funs.add(fn)
        return fn
    }

    // A property made of `get()` (and `set(v)`) only: it has no field.
    private fun isComputed(pd: PropertyDecl): Boolean = pd.getter != null && pd.init == null && !pd.isLateinit

    private fun declareClassInner(c: ClassSym) {
        val decl = c.decl
        if (c.type.isPrimitiveKind()) {
            declarePrimitiveMethods(c)
            return
        }
        val inst = c.isInstance()
        if (decl.isStruct) checkStructMembers(c)
        if (c.isInterface && !inst) declareTraitParts(c)
        if (!c.isInterface) {
            // A class or struct with `constructor fun`s has no primary constructor (an enum's are an error).
            var ctor: FunSym? = null
            if (!decl.hasConstructorFuns || c.isEnum) {
                val pc = FunSym(
                    prog.allocId(), c.name, "${c.irBase()}::init", null, c,
                    true, false, c.isPrivate, false, false, false, c.fileId
                )
                pc.ret = c.type
                pc.thisVar = checker.newVar("this", c.type, true, decl.loc)
                pc.typeEnv = c.typeEnv
                c.ctor = pc
                if (inst) {
                    pc.isInstance = true
                    pc.state = CheckState.Done
                } else {
                    prog.funs.add(pc)
                }
                ctor = pc
            }
            if (c.isEnum) {
                addProp(c, "name", tc.stringT, true, false, decl.loc, null)
                addProp(c, "ordinal", tc.intT, true, false, decl.loc, null)
            }
            val pnames = HashSet<String>()
            for (param in decl.params) {
                var t = checker.resolveType(param.typeNode)
                if (t.isUnit() || t.isNothing()) {
                    checker.error(param.typeNode.loc, "parameters of type ${t.name()} are not supported")
                    t = tc.errorT
                }
                if (param.name in pnames) checker.error(param.loc, "conflicting declarations: parameter " +
                    "'${param.name}' is already declared")
                else pnames.add(param.name)
                if (ctor != null) ctor.params.add(checker.newVar(param.name, t, true, param.loc))
                if (param.kind != CtorParamKind.Plain) {
                    addProp(c, param.name, t, param.kind == CtorParamKind.Val, param.isPrivate, param.loc, null)
                }
            }
        }
        if (decl.isObject) addObjectMethods(c)
        val declaredSigs = HashSet<String>()  // name and parameter types of each method
        for (m in decl.members) {
            if (decl.isStruct && (if (m.kind == ClassMemberKind.Property) !isComputed(m.prop!!) else
                    m.kind != ClassMemberKind.Method || !m.method!!.typeParams.isEmpty())) continue
            if (m.kind == ClassMemberKind.Property) {
                val pd = m.prop!!
                var t: SemType? = null
                val ptn = pd.typeNode
                if (ptn != null) {
                    val rt = checker.resolveType(ptn)
                    if (rt.isUnit() || rt.isNothing()) {
                        checker.error(ptn.loc, "properties of type ${rt.name()} are not supported")
                        t = tc.errorT
                    } else {
                        t = rt
                        if (pd.isLateinit && !rt.isError() && (!rt.isRef() || rt.nullable)) {
                            checker.error(ptn.loc, "'lateinit' needs a non-null reference type, not ${rt.name()}")
                            t = tc.errorT
                        } else if (pd.isLateinit) {
                            val target = if (rt is ClassType) rt.cls else null
                            if (target != null && target.immortalCount() == 1) {
                                checker.error(ptn.loc, "'lateinit' cannot hold '${rt.name()}': it has one instance, " +
                                    "which needs no storage")
                                t = tc.errorT
                            }
                        }
                    }
                }
                val ps = addProp(c, pd.name, t, pd.isVal, pd.isPrivate, pd.loc, pd)
                ps.isProtected = pd.isProtected
                val storedHere = pd.init != null || pd.isLateinit
                if (c.isInterface && storedHere) {
                    ps.isTraitField = true
                    if (!decl.typeParams.isEmpty() && !inst) checker.error(pd.loc, "a generic trait cannot declare stored " +
                        "fields yet ('${pd.name}'): put the field in the classes that implement it")
                }
                if (pd.isInline) checkInlineClass(c, pd)
                if (pd.isLiteralField && !decl.hasConstructorFuns) {
                    checker.error(pd.loc, "property '${pd.name}' must be initialized")
                }
            } else if (m.kind == ClassMemberKind.Method) {
                val md = m.method!!
                if (md.isConstructor) {
                    declareConstructorFun(c, md, inst, declaredSigs)
                    continue
                }
                if (!md.typeParams.isEmpty()) {
                    checker.instantiation.validateTypeParams(md.typeParams)
                    val virtual = c.isInterface || md.isOverride
                    if (md.name == "init") checker.error(md.loc,
                        "a method cannot be named 'init' in kit (the name is used by the constructor)")
                    if (md.name !in c.genericMethods) c.genericMethods[md.name] = md
                    if (!inst) {
                        val def = checker.instantiation.declareGenericDef(md, c)
                        if (declaredSigs.add("${md.name}(${checker.members.sigKey(checker.paramTypes(def), def.ownTypeParams)}")) {
                            c.genericDefs.add(def)
                            if (virtual) c.virtualGenerics.add(def)
                        } else duplicateMethod(md, c)
                    }
                    continue
                }
                val fn = declareFun(md, c, if (inst) "${c.irBase()}::${md.name}" else "", inst)
                c.declaredFuns.add(fn)
                if (fn.name == "init") checker.error(md.loc,
                    "a method cannot be named 'init' in kit (the name is used by the constructor)")
                // Substitution may make an instance's overloads equal; calls report that.
                if (!declaredSigs.add("${fn.name}(${checker.members.sigKey(checker.paramTypes(fn), fn.ownTypeParams)}") && !inst) {
                    duplicateMethod(md, c)
                } else {
                    c.methods.add(fn)
                    if (fn.name !in c.methodsByName) c.methodsByName[fn.name] = fn
                }
            }
        }
        // The accessors of the properties that are not stored by their own class.
        for (m in decl.members) {
            if (m.kind != ClassMemberKind.Property) continue
            val pd = m.prop!!
            val ps = c.propsByName[pd.name]
            if (ps == null || ps.decl !== pd) continue
            val g = pd.getter
            if (g != null) ps.getter = c.methodsByName[g.name]
            val st = pd.setter
            if (st != null) ps.setter = c.methodsByName[st.name]
        }
        if (decl.isStruct) addValueTypeMethods(c)
        if (decl.isObject && c.name in checker.topLevel.globals) checker.error(decl.loc, "'${c.name}' is already declared")
        if (c.isEnum) {
            for (i in 0 until decl.enumEntries.size()) {
                val entry = decl.enumEntries[i]
                if (entry.name == "entries") {
                    checker.error(entry.loc, "enum entry cannot be named 'entries' (reserved for the entries array)")
                    continue
                }
                val ref = EnumRef(c, i, entry.loc)
                c.enumEntries.add(ref)
                if (entry.name in c.enumEntriesByName) {
                    checker.error(entry.loc, "enum entry '${entry.name}' is already declared in enum class '${c.name}'")
                } else {
                    c.enumEntriesByName[entry.name] = ref
                }
            }
        }
    }

    // An object's own `toString()` prints its name, and its `hashCode()` hashes the module-qualified name
    // (FNV-1a, the same in every run), unless it declares them.
    private fun addObjectMethods(c: ClassSym) {
        val decl = c.decl
        val loc = decl.loc
        if (!declaresNullary(decl, "toString")) {
            val name = StringLitExpr(loc, simpleNameOf(c.name))
            addSynthetic(decl, "toString", "String", name)
        }
        if (!declaresNullary(decl, "hashCode")) {
            val text = c.irBase()
            var h = 14695981039346656037uL
            for (i in 0 until text.length) h = (h xor text.byteAt(i).toULong()) * 1099511628211uL
            addSynthetic(decl, "hashCode", "ULong", IntLitExpr(loc, h.toLong(), false, true, true))
        }
    }

    private fun declaresNullary(decl: ClassDecl, name: String): Boolean {
        for (m in decl.members) {
            val f = m.method
            if (f != null && f.name == name && f.params.isEmpty()) return true
        }
        return false
    }

    private fun addSynthetic(decl: ClassDecl, name: String, ret: String, body: Expr) {
        val fd = FunDecl(name, decl.loc, ArrayList<TypeParam>(), ArrayList<ParamDecl>(),
            TypeNode(ret, decl.loc, ArrayList<TypeNode>(), false), body, true, false, false, false, true, false, "")
        fd.isSynthetic = true
        decl.members.add(ClassMember(ClassMemberKind.Method, null, null, fd))
    }

    // The methods a struct inherits from ValueType and does not declare.
    // `equals` here is the typed one: `a == b` and generic code use it too.
    private fun addValueTypeMethods(c: ClassSym) {
        addValueTypeMethod(c, "equals", tc.boolT, c.type)
        addValueTypeMethod(c, "hashCode", tc.ulongT, null)
        addValueTypeMethod(c, "toString", tc.stringT, null)
    }

    private fun addValueTypeMethod(c: ClassSym, name: String, ret: SemType, param: SemType?) {
        if (name in c.methodsByName) return
        val loc = c.decl.loc
        val fn = FunSym(
            prog.allocId(), name, "${c.irBase()}::$name", null, c,
            false, false, false, false, false, true, c.fileId
        )
        fn.synthetic = true
        fn.isInstance = c.isInstance()  // its definition is the generic struct's (FunSym.definition)
        fn.ret = ret
        fn.thisVar = checker.newVar("this", c.type, true, loc)
        if (param != null) fn.params.add(checker.newVar("other", param, true, loc))
        fn.state = CheckState.Done
        c.methods.add(fn)
        c.methodsByName[name] = fn
    }

    // `constructor fun name(...)`: a function of the class without `this`, called on the type (`Name.name(...)`,
    // or `Name(...)` for `new`). It returns the class, `C?`, or `E!C`.
    private fun declareConstructorFun(c: ClassSym, md: FunDecl, inst: Boolean, declaredSigs: HashSet<String>) {
        if (c.isEnum) {
            checker.error(md.loc, "an enum class cannot have 'constructor fun's: its entries are its instances")
            return
        }
        if (!inst) {
            if (md.isOverride || md.isFinal || md.isAbstract || md.isExternal || md.isOperator || md.isProtected)
                checker.error(md.loc, "a constructor function cannot be 'override', 'final', 'abstract', 'external', " +
                    "'operator' or 'protected'")
            if (!md.typeParams.isEmpty())
                checker.error(md.loc, "a constructor function cannot declare type parameters yet; it uses its " +
                    "class's")
            if (md.retType == null) checker.error(md.loc, "a constructor function must declare its return type")
        }
        val fn = declareFun(md, c, if (inst) "${c.irBase()}::${md.name}" else "", inst)
        fn.thisVar = null
        fn.isConstructorFun = true
        val rtn = md.retType
        val rt = fn.ret
        if (rtn == null || rt == null) {
            fn.ret = c.type
        } else if (!inst && !rt.isError() && tc.nonNull(rt) !== c.type) {
            checker.error(rtn.loc, "a constructor function of '${c.prettyName()}' returns '${c.prettyName()}', " +
                "'${c.prettyName()}?' or 'E!${c.prettyName()}', not ${rt.name()}")
        }
        if (!declaredSigs.add("constructor ${fn.name}(${checker.members.sigKey(checker.paramTypes(fn), fn.ownTypeParams)}") && !inst) {
            checker.error(md.loc, "conflicting overloads: constructor function '${md.name}' is already declared in " +
                "'${c.prettyName()}' with these parameter types")
            return
        }
        c.ctorFuns.add(fn)
        var set = c.ctorFunsByName[fn.name]
        if (set == null) {
            set = ArrayList<FunSym>()
            c.ctorFunsByName[fn.name] = set
        }
        set.add(fn)
    }

    private fun duplicateMethod(md: FunDecl, c: ClassSym) {
        checker.error(md.loc, "conflicting overloads: method '${md.name}' is already declared in class " +
            "'${c.prettyName()}' with these parameter types")
    }
}

// Whether `s` can be used as an IR function name: [A-Za-z_][A-Za-z0-9_.]*.
private fun validIrIdent(s: String): Boolean {
    if (s.isEmpty()) return false
    for (i in 0 until s.length) {
        val c = s.byteAt(i).toInt()
        val start = isAsciiLetter(c) || c == '_'.code
        if (!start && (i == 0 || !(isAsciiDigit(c) || c == '.'.code))) return false
    }
    return true
}
