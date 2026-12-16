// Arrays, element types, indexing, and GC churn.

// A ref aliases the inline array element. An ordinary local would be a copy.
struct Sample(var value: Int)

fun main(): Int {
    val samples = Array<Sample>(10)
    for (i in samples.indices) {
        ref var sample = samples[i]
        sample.value = i * i
    }
    var sum = 0
    for (sample in samples) sum += sample.value
    println(sum)

    val ds = Array<Double>(3)
    ds[0] = 0.5
    ds[1] = 1.0
    ds[2] = 1.5
    println(ds[0] + ds[1] + ds[2])

    val bs = Array<UByte>(4)
    bs[0] = 255.toUByte()
    println(bs[0].toInt())
    println(bs[1].toInt())

    val big = Array<Int>(1000)
    for (i in 0 until big.size) big[i] = 11
    println(big[0] + big[999] + big[0] + big[999])

    for (round in 0 until 20) {
        val junk = Array<Int>(200)
        junk[0] = round
    }
    println(ds.size)
    println(samples[6].value)
    return ds.size
}
