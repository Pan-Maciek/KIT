package kit.native

import kit.core.*

// Clear both references together so a closed handle cannot retain captured state.
private class OwnedPointer<T>(val pointer: NativePtr<T>, val destroy: (NativePtr<T>) -> Unit)

/// Owns one C resource. Call `use`, `close` or `release` explicitly.
/// The collector does not run cleanup functions.
class NativeHandle<T> {
    private var owned: OwnedPointer<T>?

    /// Takes exclusive ownership. Never adopt a borrowed or already owned pointer.
    constructor fun adopt(
        pointer: NativePtr<T>, destroy: (NativePtr<T>) -> Unit
    ): NativeHandle<T> = NativeHandle { owned = OwnedPointer<T>(pointer, destroy) }

    val isClosed: Boolean get() = owned == null

    /// Borrows the pointer until the handle is closed or released.
    val ptr: NativePtr<T>
        get() {
            val current = owned ?: throw IllegalStateException("native handle is closed")
            return current.pointer
        }

    /// Disarms all aliases before invoking cleanup, even if cleanup throws.
    fun close() {
        val current = owned ?: return
        owned = null
        current.destroy(current.pointer)
    }

    /// Transfers cleanup responsibility to the caller without running cleanup.
    fun release(): NativePtr<T> {
        val result = ptr
        owned = null
        return result
    }

    /// Runs a block with the borrowed pointer and closes on return or exception.
    fun <R> use(block: (NativePtr<T>) -> R): R {
        val pointer = ptr
        val result = try {
            block(pointer)
        } catch (failure: Exception) {
            try {
                close()
            } catch (cleanup: Exception) {
                if (cleanup !== failure && cleanup.cause == null) cleanup.cause = failure
                throw cleanup
            }
            throw failure
        }
        close()
        return result
    }
}
