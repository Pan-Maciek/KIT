// The classic binary-trees benchmark (Computer Language Benchmarks Game),
// the same program as binary_trees.kir.
//   kit run examples/binary_trees.k 10
// prints, one value per line:
//   "stretch", depth, check         a short-lived tree of depth max+1
//   iterations, depth, check        for depth = 4, 6, ..., max
//   "long lived", depth, check      a tree that survives all of the above
// and returns the sum of all checks. A tree of depth d has 2^(d+1)-1 nodes.

class TreeNode(val left: TreeNode?, val right: TreeNode?)

fun bottomUpTree(depth: Int): TreeNode =
    if (depth > 0) TreeNode(bottomUpTree(depth - 1), bottomUpTree(depth - 1))
    else TreeNode(null, null)

fun itemCheck(node: TreeNode): Int {
    val left = node.left ?: return 1
    return 1 + itemCheck(left) + itemCheck(node.right!!)
}

fun main(n: Int): Long {
    val minDepth = 4
    val maxDepth = if (n > minDepth + 2) n else minDepth + 2
    var total = 0L

    val stretchDepth = maxDepth + 1
    val stretch = itemCheck(bottomUpTree(stretchDepth))
    println("stretch")
    println(stretchDepth)
    println(stretch)
    total += stretch.toLong()

    val longLived = bottomUpTree(maxDepth)
    for (depth in minDepth..maxDepth step 2) {
        val iterations = 1 shl (maxDepth - depth + minDepth)
        var check = 0
        for (i in 1..iterations) check += itemCheck(bottomUpTree(depth))
        println(iterations)
        println(depth)
        println(check)
        total += check.toLong()
    }

    val longCheck = itemCheck(longLived)
    println("long lived")
    println(maxDepth)
    println(longCheck)
    total += longCheck.toLong()
    return total
}
