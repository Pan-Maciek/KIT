package kit.collection

import kit.core.*

/// A fixed-size rectangular grid indexed by row and column.
///
/// Rows are numbered `0 ..< height` from top to bottom and columns
/// `0 ..< width` from left to right. Access is bounds-checked.
class Grid<T> {
    /// The number of columns.
    val width: Int

    /// The number of rows.
    val height: Int

    private val cells: Array<T>

    /// Creates a `width` by `height` grid with every cell set to `fill`.
    /// Fails with IllegalArgumentException when a dimension is negative.
    constructor fun new(width: Int, height: Int, fill: T): Grid<T> {
        require(width >= 0 && height >= 0, "negative grid dimension")
        val data = allocArray<T>(width * height)
        for (i in 0 until data.size) data[i] = fill
        return Grid { width = width, height = height, cells = data }
    }

    /// The total number of cells.
    fun size(): Int = cells.size

    /// Whether `(row, col)` lies inside the grid.
    fun inBounds(row: Int, col: Int): Boolean = row in 0..<height && col in 0..<width

    private fun check(row: Int, col: Int) {
        if (!inBounds(row, col)) {
            outOfBounds(
                "cell (" + stringOf(row) + ", " + stringOf(col) + ") out of bounds for " +
                    stringOf(width) + "x" + stringOf(height) + " grid"
            )
        }
    }

    /// The cell at `row`, `col`. Fails with IndexOutOfBoundsException when out of range.
    operator fun get(row: Int, col: Int): T {
        check(row, col)
        return cells[row * width + col]
    }

    /// Replaces the cell at `row`, `col`. Fails with IndexOutOfBoundsException when out of range.
    operator fun set(row: Int, col: Int, value: T) {
        check(row, col)
        cells[row * width + col] = value
    }

    /// Replaces every cell with `value`.
    fun fill(value: T) {
        for (i in 0 until cells.size) cells[i] = value
    }
}
