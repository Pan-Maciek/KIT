// Semantic analysis, type checking, generic monomorphization, and smart casts.

// Declarations, types and generics of a program. This class owns the declaration
// tables, the type environment and error suppression, and runs the passes; each
// concern below is a collaborator, and the operations the rest of sema needs are
// forwarded to them. Bodies are BodyChecker's.

import kit.collection.*
import kit.core.*

class Checker(val prog: Program, val diags: Diagnostics) {
    var analysis: AnalysisCollector? = null
    val topLevel: TopLevelNames = TopLevelNames()
    val packageScope: PackageScope = PackageScope()
    private val tc: TypeContext = prog.types
    private val instances: InstanceTable = InstanceTable()
    var typeEnv: HashMap<String, SemType> = HashMap<String, SemType>()
    // > 0 while declaring or resolving an instance of a generic class: its
    // errors are those of the definition, reported there.
    var suppress: Int = 0
    internal val packages: PackageResolver = PackageResolver(this)
    internal val typeRes: TypeResolution = TypeResolution(this)
    internal val instantiation: Instantiation = Instantiation(this, instances)
    internal val relations: TypeRelations = TypeRelations(this)
    internal val members: MemberLookup = MemberLookup(this)
    internal val decls: Declarations = Declarations(this, instances)
    internal val layout: StructLayout = StructLayout(this)
    internal val inheritance: Inheritance = Inheritance(this, instances)
    internal val overrides: OverrideRules = OverrideRules(this)
    internal val errorChecks: ErrorChecker = ErrorChecker(this)
    private lateinit var body: BodyChecker  // set by run

    fun run(): Boolean {
        body = BodyChecker(this)
        val errsBefore = diags.count()
        packages.collectNames()
        decls.declareAll()
        // After every declaration: a struct's layout needs those of its fields. Instances of
        // generic structs made later are laid out as they are made.
        instantiation.startLayout()
        for (c in prog.classes) if (c.isStruct()) layout.layoutStruct(c)
        var ii = 0
        while (ii < instances.classes.size()) {
            if (instances.classes[ii].isStruct()) layout.layoutStruct(instances.classes[ii])
            ii++
        }
        instantiation.startHierarchy()
        inheritance.resolveHierarchy()
        body.checkEnumEntries()
        var gi = 0
        while (gi < prog.globals.size()) {
            val g = prog.globals[gi]
            if (g.state == CheckState.Pending) body.checkGlobal(g)
            gi++
        }
        var fi = 0
        while (fi < prog.funs.size()) {
            val fn = prog.funs[fi]
            if (fn.state == CheckState.Pending) body.checkFunction(fn)
            fi++
        }
        for (c in prog.classes) if (c.decl.hasConstructorFuns && !c.isInstance()) body.checkDefaults(c)
        inheritance.verifyInferredOverrideReturns()
        finishInstances()
        errorChecks.finish()
        body.checkOverloadReturns()
        return diags.count() == errsBefore
    }

    fun error(loc: SourceLoc, msg: String) {
        if (suppress == 0) diags.error(loc, msg)
    }

    // Instances' inferred member types come from their definitions, which
    // are all checked now; lowering needs them all.
    private fun finishInstances() {
        var i = 0
        while (i < instances.funs.size()) {
            val fn = instances.funs[i]
            if (fn.ret == null) body.ensureReturnType(fn, fn.definition().decl!!.loc)
            i++
        }
        for (c in prog.classes) for (p in c.props) if (p.type == null) body.ensureType(p, p.loc)  // delegated ones
        i = 0
        while (i < instances.classes.size()) {
            val c = instances.classes[i]
            for (p in c.props) if (p.type == null) body.ensureType(p, p.loc)
            for (vs in c.vtable) if (vs.decl.ret == null) body.ensureReturnType(vs.decl,
                vs.decl.definition().decl!!.loc)
            i++
        }
    }

    fun classOf(base: SemType): ClassSym? {
        if (base is ClassType) return base.cls
        if (base is StructType) return base.cls
        if (base.isKind(SemTypeKind.String)) return prog.stringClass
        if (base.isKind(SemTypeKind.Any)) return prog.anyClass
        if (base is ParamType) {
            val b = base.tp.bound
            if (b != null) return classOf(b)
        }
        return null
    }

    fun newVar(name: String, type: SemType, isVal: Boolean, loc: SourceLoc): VarSym =
        VarSym(prog.allocId(), name, type, isVal, loc)

    // --- Names and visibility ---

    fun checkTopAccess(declFile: Int, isPrivate: Boolean, name: String, loc: SourceLoc) {
        packages.checkTopAccess(declFile, isPrivate, name, loc)
    }

    fun topKey(name: String, loc: SourceLoc): String = packages.topKey(name, loc)

    // --- Types ---

    fun resolveType(tn: TypeNode): SemType = typeRes.resolveType(tn)

    fun resolveErrorType(tn: TypeNode): SemType = typeRes.resolveErrorType(tn)

    fun resolveTestType(tn: TypeNode, subject: SemType?): SemType = typeRes.resolveTestType(tn, subject)

    fun bindFromSupertypes(pat: ClassSym, act: ClassSym, binds: HashMap<TypeParamSym, SemType>): Boolean =
        typeRes.bindFromSupertypes(pat, act, binds)

    // --- Generics ---

    fun checkTypeArgValid(t: SemType, loc: SourceLoc): Boolean = instantiation.checkTypeArgValid(t, loc)

    fun instantiateClass(tpl: ClassDecl, args: ArrayList<SemType>, useLoc: SourceLoc): ClassSym? =
        instantiation.instantiateClass(tpl, args, useLoc)

    fun instantiateFun(tpl: FunDecl, owner: ClassSym?, args: ArrayList<SemType>, useLoc: SourceLoc): FunSym? =
        instantiation.instantiateFun(tpl, owner, args, useLoc)

    fun substFor(c: ClassSym, t: SemType, loc: SourceLoc): SemType = instantiation.substFor(c, t, loc)

    fun substFor(fn: FunSym, t: SemType, loc: SourceLoc): SemType = instantiation.substFor(fn, t, loc)

    // --- Type relations ---

    fun boxes(from: SemType, to: SemType): Boolean = relations.boxes(from, to)

    fun assignable(from: SemType, to: SemType): Boolean = relations.assignable(from, to)

    fun join(aIn: SemType, bIn: SemType): SemType? = relations.join(aIn, bIn)

    fun adapts(from: SemType, to: SemType): Boolean = relations.adapts(from, to)

    fun narrowFact(f: Facts, v: VarSym, narrowed: SemType) {
        relations.narrowFact(f, v, narrowed)
    }

    fun narrowNonNull(f: Facts, v: VarSym) {
        relations.narrowNonNull(f, v)
    }

    fun intersectFacts(a: Facts, b: Facts): Facts = relations.intersectFacts(a, b)

    // --- Members ---

    fun findProp(c: ClassSym, name: String): PropSym? = members.findProp(c, name)

    fun findMethod(c: ClassSym, name: String): FunSym? = members.findMethod(c, name)

    fun findGenericMethodOwner(c: ClassSym, name: String): ClassSym? = members.findGenericMethodOwner(c, name)

    fun primitiveClassWith(t: SemType, name: String): ClassSym? = members.primitiveClassWith(t, name)

    fun paramTypes(fn: FunSym): ArrayList<SemType> = members.paramTypes(fn)

    fun findByArity(c: ClassSym, name: String, arity: Int): FunSym? = members.findByArity(c, name, arity)

    fun methodsNamed(c: ClassSym, name: String): ArrayList<Overload> = members.methodsNamed(c, name)
    fun hasMethodNamed(c: ClassSym, name: String): Boolean = members.hasMethodNamed(c, name)

    fun superClasses(c: ClassSym): ArrayList<ClassSym> = members.superClasses(c)

    // --- Equality ---

    fun equalityOf(lb: SemType, rb: SemType): Equality? = overrides.equalityOf(lb, rb)
}

fun checkProgram(program: Program, diags: Diagnostics): Boolean =
    Checker(program, diags).run()
