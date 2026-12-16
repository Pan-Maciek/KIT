import kit.collection.*
import kit.core.*

// Standalone executables have one entry. Trace lazy initializers and trait
// dispatch along with direct calls, preserving class identity and field layout.
private class LiveFunctions(val img: ImgImage) {
    val index: VerifyContext = VerifyContext(img)
    val live: Array<Boolean> = Array<Boolean>(img.functions.size())
    val queue: ArrayList<Int> = ArrayList<Int>()

    val globals = HashMap<String, ImgGlobal>()
    val liveGlobals = HashSet<String>()
    val targets = HashMap<String, ArrayList<Int>>()
    val slots = HashSet<String>()

    // Keep overloads together. A call may omit the signature, and a generic
    // implementation can spell its parameters differently from the trait.
    fun key(iface: String, name: String): String = "${iface.length}:$iface$name"

    fun addTarget(iface: String, name: String, impl: String) {
        val slot = key(iface, name)
        // Arrays and closures use Any's defaults. Generated accessors also
        // determine the prefix field order in TypeTable::trait_prefix_fields.
        if (iface == "Any") slots.add(slot)
        if (impl.isEmpty()) return
        val i = index.resolveFn(impl)
        if (i < 0) return
        val kind = img.functions[i].meta.kind
        if (kind == GeneratedKind.TraitGetter || kind == GeneratedKind.TraitSetter) slots.add(slot)
        val list = targets[slot]
        if (list != null) list.add(i)
        else {
            val first = ArrayList<Int>()
            first.add(i)
            targets[slot] = first
        }
    }

    fun markSlot(slot: String) {
        val impls = targets[slot] ?: return
        for (i in impls) markIndex(i)
    }

    fun mark(ref: String) {
        if (ref.isEmpty()) return
        markIndex(index.resolveFn(ref))
    }

    fun markIndex(i: Int) {
        if (i < 0 || live[i]) return
        live[i] = true
        queue.add(i)
    }

    fun trace(entry: String) {
        index.indexFunctions()
        mark(entry)
        for (f in img.functions) {
            if (f.name == "__kit_init") mark(f.name + verifyFnSig(f))
        }
        for (g in img.globals) globals[g.name] = g
        for (st in img.structs) {
            mark(st.equalsFn)
            mark(st.hashFn)
        }
        for (c in img.classes) {
            mark(c.immortalInit)
            for (v in c.vdecls) addTarget(c.name, v.name, v.impl)
            for (ov in c.overrides) mark(ov.impl)
            for (ii in c.ifaceImpls) {
                for (e in ii.entries) addTarget(ii.iface, e.name, e.impl)
            }
        }

        for (slot in slots.toList()) markSlot(slot)

        // Direct calls and closure creation use the same call table. Each
        // newly reached trait method adds every possible implementation.
        var next = 0
        while (next < queue.size()) {
            val f = img.functions[queue[next]]
            next++
            for (name in f.globals) {
                val g = globals[name] ?: continue
                if (liveGlobals.add(name)) mark(g.init)
            }
            for (call in f.calls) {
                if (call.method.isEmpty()) {
                    if (!call.callee.isEmpty()) mark(call.callee + call.sig)
                } else {
                    val slot = key(call.callee, call.method)
                    if (slots.add(slot)) markSlot(slot)
                }
            }
        }
    }
}

// Compact a verified image in declaration order before encoding fresh tables.
fun pruneExecutableFunctions(img: ImgImage, entry: String) {
    val reachable = LiveFunctions(img)
    reachable.trace(entry)
    // Remove declarations and corresponding implementation entries together.
    // Keep the interface membership itself for casts and type tests.
    for (c in img.classes) {
        var i = c.vdecls.size()
        while (i > 0) {
            i--
            if (reachable.key(c.name, c.vdecls[i].name) !in reachable.slots) c.vdecls.removeAt(i)
        }
        for (ii in c.ifaceImpls) {
            var j = ii.entries.size()
            while (j > 0) {
                j--
                if (reachable.key(ii.iface, ii.entries[j].name) !in reachable.slots) ii.entries.removeAt(j)
            }
        }
    }
    var g = img.globals.size()
    while (g > 0) {
        g--
        if (img.globals[g].name !in reachable.liveGlobals) img.globals.removeAt(g)
    }
    val functions = img.functions
    var kept = 0
    for (i in 0 until functions.size()) {
        if (!reachable.live[i]) continue
        functions[kept] = functions[i]
        kept++
    }
    while (functions.size() > kept) functions.removeAt(functions.size() - 1)
}
