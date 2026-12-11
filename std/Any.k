// The parent of every class; arrays and function values are `Any` too.
open class Any {
    // Identity. A class with `operator fun equals(other: ItsName)` gets a
    // generated override that calls it.
    open fun equals(other: Any): Boolean = this === other

    open fun hashCode(): Int = identityHash(this)
}

// `==` on references whose class is not known statically (looked up by name by
// the front end).
fun anyEquals(a: Any?, b: Any?): Boolean =
    if (a === b) true else if (a == null || b == null) false else a.equals(b)
