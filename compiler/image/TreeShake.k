import kit.collection.*
import kit.core.*

// Only a standalone executable has a fixed entry. Keep all type and global
// metadata, so every function named by that metadata is also a root.
private class LiveFunctions(val img: ImgImage) {
    val index: VerifyContext = VerifyContext(img)
    val live: Array<Boolean> = Array<Boolean>(img.functions.size())
    val queue: ArrayList<Int> = ArrayList<Int>()

    fun mark(ref: String) {
        if (ref.isEmpty()) return
        val i = index.resolveFn(ref)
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
        for (g in img.globals) mark(g.init)
        for (st in img.structs) {
            mark(st.equalsFn)
            mark(st.hashFn)
        }
        for (c in img.classes) {
            mark(c.immortalInit)
            for (v in c.vdecls) mark(v.impl)
            for (ov in c.overrides) mark(ov.impl)
            for (ii in c.ifaceImpls) {
                for (e in ii.entries) mark(e.impl)
            }
        }

        // Direct calls and closure creation use the same call table. Interface
        // targets are already rooted above, and indirect calls have no callee.
        var next = 0
        while (next < queue.size()) {
            val f = img.functions[queue[next]]
            next++
            for (call in f.calls) {
                if (call.method.isEmpty() && !call.callee.isEmpty()) mark(call.callee + call.sig)
            }
        }
    }
}

// Compact a verified image in declaration order before encoding fresh tables.
fun pruneExecutableFunctions(img: ImgImage, entry: String) {
    val reachable = LiveFunctions(img)
    reachable.trace(entry)
    val functions = img.functions
    var kept = 0
    for (i in 0 until functions.size()) {
        if (!reachable.live[i]) continue
        functions[kept] = functions[i]
        kept++
    }
    while (functions.size() > kept) functions.removeAt(functions.size() - 1)
}
