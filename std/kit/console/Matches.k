package kit.console

import kit.collection.*
import kit.core.*

/// The raw outcome of parsing: the text of every matched argument, the matched command path
/// and the trailing arguments. Read values with `get(arg)`. Flags are stored as one `"1"`
/// per occurrence.
class Matches {
    private val raw: HashMap<Int, ArrayList<String>> = HashMap<Int, ArrayList<String>>()
    private val path: ArrayList<String> = ArrayList<String>()
    private val rest: ArrayList<String> = ArrayList<String>()

    /// Records one occurrence of the argument `id` with raw `text` (parser use).
    fun addValue(id: Int, text: String) {
        val existing = raw.get(id)
        if (existing == null) {
            val list = ArrayList<String>()
            list.add(text)
            raw.put(id, list)
        } else {
            existing.add(text)
        }
    }

    /// Replaces the matched command path, e.g. `["kit", "check"]` (parser use).
    fun setPath(names: List<String>) {
        path.clear()
        for (i in 0..names.size() - 1) path.add(names[i])
    }

    /// Appends one argument collected after `--` (parser use).
    fun addTrailing(text: String) {
        rest.add(text)
    }

    /// The raw texts recorded for `id` in order; empty when absent.
    fun values(id: Int): List<String> {
        val v = raw.get(id)
        if (v == null) return ArrayList<String>()
        return v
    }

    /// Whether `id` occurred at least once.
    fun has(id: Int): Boolean = count(id) > 0

    /// How many times `id` occurred.
    fun count(id: Int): Int {
        val v = raw.get(id)
        if (v == null) return 0
        return v.size()
    }

    /// The matched command path, root name first.
    fun path(): List<String> = path

    /// The arguments collected after `--`.
    fun trailing(): List<String> = rest

    /// The typed value of `a`: `Boolean` for a flag, `T?` for an option, `T` for a required
    /// or defaulted one and `List<T>` for `many`.
    fun <T> get(a: Arg<T>): T = a.read(this)
}
