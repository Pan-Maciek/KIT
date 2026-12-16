// kit run tests/data/programs/hello.k
// The compiler checks that every kind of audience has a greeting.
import kit.core.*
sealed trait Audience {}
class Guest(val name: String) : Audience
class Group(val size: Int) : Audience

fun greet(who: Audience): String = when (who) {
    is Guest -> "Hello, ${who.name}!"
    is Group -> "Hello, all ${who.size} of you!"
}

fun main() {
    println(greet(Guest("kit")))
}
