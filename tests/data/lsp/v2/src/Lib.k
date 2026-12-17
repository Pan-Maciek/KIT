package fixtures

trait Source {
    fun read(): Int
}

class Widget(val value: Int) : Source {
    override fun read(): Int = value
}
