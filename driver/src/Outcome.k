package driver

// A value or an error message, until kit has exceptions.
sealed class Outcome<T>

class Ok<T>(val value: T) : Outcome<T>()
class Fail<T>(val message: String) : Outcome<T>()
