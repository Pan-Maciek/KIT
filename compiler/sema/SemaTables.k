// State of the semantic checker: declaration tables, instances and the
// nullable type parameter bookkeeping.

// An instantiation of type parameter `tp` with primitive `arg` at `loc`: an
// error if `tp` turns out to be used as `tp?` (checked at the end).

import kit.collection.*

import kit.core.*

private type PrimInst = (tp: TypeParamSym, arg: SemType, loc: SourceLoc)

// Cache and set keys, compared by contents.
type ClassInstKey = (template: ClassDecl, args: ArrayList<SemType>)

private type PrimInstSite = (tp: TypeParamSym, loc: SourceLoc)
private type MemberKey = (owner: String, member: String)

// `target` is instantiated with type parameter `arg` (in generic code): if
// `target` is used nullable, so is `arg`.
private type ParamEdge = (target: TypeParamSym, arg: TypeParamSym)

class ModRef(val m: Int)

// Generic function or method `decl` (of `owner`) with type arguments `args`.
type FunInstKey = (decl: FunDecl, owner: ClassSym?, args: ArrayList<SemType>)

class AliasSym(val decl: TypeAliasDecl) {
    var state: CheckState = CheckState.Pending
    var type: SemType? = null
}

// The instances made so far, by template and type arguments (interned types,
// so equal lists are the same instantiation), and the depth of the
// instantiation in progress.
class InstanceTable {
    val classCache: HashMap<ClassInstKey, ClassSym> = HashMap<ClassInstKey, ClassSym>()
    val funCache: HashMap<FunInstKey, FunSym> = HashMap<FunInstKey, FunSym>()
    // Instances in creation order (their members are checked after the definitions).
    val classes: ArrayList<ClassSym> = ArrayList<ClassSym>()
    val funs: ArrayList<FunSym> = ArrayList<FunSym>()
    var depth: Int = 0
    private val nestSites: HashSet<SourceLoc> = HashSet<SourceLoc>()

    // Reported even inside instances (their expansion is what nests), once per site.
    fun nestsTooDeeply(diags: Diagnostics, loc: SourceLoc, name: String) {
        if (!nestSites.add(loc)) return
        diags.error(loc, "generic instantiation of '$name' nests too deeply")
    }
}

// The top-level declarations of the program, by qualified name (a simple name
// is qualified by Checker.topKey). Filled while declaring; read after.
class TopLevelNames {
    val aliases: HashMap<String, AliasSym> = HashMap<String, AliasSym>()
    val funs: HashMap<String, FunSym> = HashMap<String, FunSym>()
    val classes: HashMap<String, ClassSym> = HashMap<String, ClassSym>()
    val globals: HashMap<String, GlobalSym> = HashMap<String, GlobalSym>()
    val genericClasses: HashMap<String, ClassDecl> = HashMap<String, ClassDecl>()
    val genericFuns: HashMap<String, FunDecl> = HashMap<String, FunDecl>()
    // Every top-level function of a name (generic ones as their definitions).
    val overloads: HashMap<String, ArrayList<FunSym>> = HashMap<String, ArrayList<FunSym>>()
}

// Packages, imports and visibility: every fully qualified top-level name,
// every package, and per file the explicit imports (simple name or alias ->
// qualified name); the module of each qualified top-level name, `internal`
// top-level names, and `internal` members as "Class#member".
class PackageScope {
    val declaredNames: HashSet<String> = HashSet<String>()
    val packageNames: HashSet<String> = HashSet<String>()
    val importAliases: ArrayList<HashMap<String, String>> = ArrayList<HashMap<String, String>>()
    val declModule: HashMap<String, ModRef> = HashMap<String, ModRef>()
    val internalNames: HashSet<String> = HashSet<String>()
    val internalMembers: HashSet<MemberKey> = HashSet<MemberKey>()
}
