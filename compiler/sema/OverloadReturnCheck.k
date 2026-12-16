// Overloads return the same type, or the same shape of one parameter.
// Compare return types first (position -1), then replace each candidate
// parameter type with "_" and compare the remaining shapes.

import kit.collection.*
import kit.core.*

class OverloadReturnCheck(val checker: Checker, val overloads: OverloadResolution) {
    private val tc: TypeContext = checker.prog.types
    private val prog: Program = checker.prog

    fun checkProgram(body: BodyChecker) {
        for (name in checker.topLevel.overloads.keys()) {
            val set = checker.topLevel.overloads[name]!!
            if (set.size() < 2) continue
            val os = ArrayList<Overload>()
            for (f in set) os.add(Overload(f, checker.paramTypes(f), null))
            checkReturnsOf(body, name, os)
        }
        for (c in prog.classes) {
            val names = HashSet<String>()
            val own = ArrayList<FunSym>()
            own.addAll(c.declaredFuns)
            own.addAll(c.genericDefs)
            for (fn in own) {
                if (!names.add(fn.name)) continue
                val os = checker.methodsNamed(c, fn.name)
                if (os.size() > 1) checkReturnsOf(body, fn.name, os)
            }
        }
    }

    private fun checkReturnsOf(body: BodyChecker, name: String, os: ArrayList<Overload>) {
        val rets = ArrayList<SemType>()
        for (o in os) {
            val r = body.ensureReturnType(o.fn, o.fn.decl!!.loc)
            if (r.isError()) return
            rets.add(r)
        }
        var minParams = os[0].params.size()
        for (o in os) if (o.params.size() < minParams) minParams = o.params.size()
        var failedAt = 0
        var shared = ""
        for (pos in -1 until minParams) {
            var common: ArrayList<String>? = null
            var k = 0
            while (k < os.size()) {
                if (rets[k].isNothing()) {
                    k++
                    continue
                }
                val shapes = shapesOf(rets[k], if (pos < 0) null else os[k].params[pos])
                var next = shapes
                if (common != null) {
                    next = ArrayList<String>()
                    for (s in common) for (t in shapes) if (s == t) {
                        next.add(s)
                        break
                    }
                }
                if (next.isEmpty()) break
                common = next
                k++
            }
            if (k == os.size()) return
            if (k >= failedAt) {
                failedAt = k
                shared = common!![0]
            }
        }
        val o = os[failedAt]
        checker.error(o.fn.decl!!.loc, "'$name' overloads return $shared, but ${overloads.signatureText(o)} returns " +
            "${rets[failedAt].name()}")
    }

    private fun shapeText(t: SemType, hole: SemType?): String {
        if (t === hole) return "_"
        val mark = if (t.nullable) "?" else ""
        if (t is ParamType) return "${t.tp.name}$mark"
        if (t is ArrayType) return "${t.arrayKind.typeName}<${shapeText(t.elem, hole)}>$mark"
        if (t is ClassType && !t.cls.typeArgs.isEmpty()) {
            val sb = StringBuilder()
            sb.append(t.cls.decl.name)
            sb.append("<")
            for (i in 0 until t.cls.typeArgs.size()) {
                if (i > 0) sb.append(", ")
                sb.append(shapeText(t.cls.typeArgs[i], hole))
            }
            sb.append(">$mark")
            return sb.toString()
        }
        return t.name()
    }

    private fun shapesOf(ret: SemType, hole: SemType?): ArrayList<String> {
        val out = ArrayList<String>()
        out.add(shapeText(ret, hole))
        val c = checker.classOf(tc.nonNull(ret))
        if (c != null) {
            for (s in checker.superClasses(c)) {
                if (s === c || s === prog.anyClass) continue
                out.add(shapeText(if (ret.nullable) tc.nullable(s.type) else s.type, hole))
            }
        }
        return out
    }
}
