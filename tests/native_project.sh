# Exercise the public CLI from outside the manifest directory.
set -eu
kit=$1
cc=$2
ar=$3
work=$(mktemp -d "$4.XXXXXX")
trap 'rm -rf "$work"' EXIT
# Match NativeLink.kit / the kit binary: Apple builds are x86_64 (Rosetta on arm64 hosts).
cc_arch=()
case "$(uname -s)" in
Darwin) cc_arch=(-arch x86_64) ;;
esac
mkdir -p "$work/src" "$work/test" "$work/lib dir"
cat > "$work/kit.toml" <<'TOML'
[module]
name = "native-demo"
kind = "app"
[native]
static_libs = ["lib dir/first.a", "second.a"]
TOML
cat > "$work/src/main.kit" <<'KIT'
import kit.core.*
import kit.io.*
import kit.native.*

// Exercise every ABI code across these bindings. The VM independently
// reconstructs and checks the signatures emitted by the Kit compiler.
@C("project_scalars")
external fun scalars(a: UInt, b: Long, c: ULong, bytes: NativeBuffer): ULong

@C("project_first")
external fun firstByte(buffer: NativeBuffer?): Int

@C("project_mix")
external fun mix(x: Int, y: Double): Double

class Tag

@C("project_lookup")
external fun projectLookup(present: Int): NativePtr<Tag>?

@C("project_read")
external fun projectRead(tag: NativePtr<Tag>): Int

@C("project_optional")
external fun projectOptional(tag: NativePtr<Tag>?): Int

@C("project_create")
external fun projectCreate(): NativePtr<Tag>?

@C("project_destroy")
external fun projectDestroy(tag: NativePtr<Tag>)

@C("project_cleanup_count")
external fun projectCleanupCount(): Int

@C("native_add")
external fun add(a: Int, b: Int): Int

fun scopedHandles() {
    val base = projectCleanupCount()
    val handle = NativeHandle<Tag>.adopt(projectCreate()!!, { p -> projectDestroy(p) })
    val value = handle.use { p -> projectRead(p) }
    if (value != 42 || !handle.isClosed || projectCleanupCount() != base + 1) exitProcess(30)
    val failing = NativeHandle<Tag>.adopt(projectCreate()!!, { p -> projectDestroy(p) })
    val caught = try {
        failing.use<Int> { p -> throw IllegalArgumentException("operation failed") }
        false
    } catch (e: IllegalArgumentException) {
        e.message == "operation failed"
    }
    if (!caught || !failing.isClosed || projectCleanupCount() != base + 2) exitProcess(31)
    val throwing = NativeHandle<Tag>.adopt(projectCreate()!!, { p ->
        projectDestroy(p)
        throw IllegalStateException("cleanup failed")
    })
    val chained = try {
        throwing.use<Int> { p -> throw IllegalArgumentException("operation failed") }
        false
    } catch (e: IllegalStateException) {
        e.message == "cleanup failed" && e.cause?.message == "operation failed"
    }
    throwing.close()
    if (!chained || !throwing.isClosed || projectCleanupCount() != base + 3) exitProcess(33)
}

fun main(args: Array<String>) {
    scopedHandles()
    if (args.size != 0) {
        if (args.size != 3 || args[1] != "" || args[2] != "") exitProcess(34)
        println(args[0])
    }
    if (mix(add(2, 3), 0.5) != 10.5) exitProcess(9)
    val bytes = NativeBuffer.fromCString("A")
    if (scalars(0xffffffffu, -2L, 0x100000000uL, bytes) != 0x20000003euL) exitProcess(35)
    if (firstByte(null) != -1 || firstByte(bytes) != 65) exitProcess(10)
    bytes.close()
    val tag = projectLookup(1)
    if (tag == null) exitProcess(11)
    // Keep the original wrapper live across repeated allocating C results.
    for (i in 0..<4096) {
        if (projectOptional(projectLookup(1)) != 42) exitProcess(17)
    }
    if (projectRead(tag!!) != 42) exitProcess(12)
    if (projectOptional(tag) != 42) exitProcess(13)
    val missing = projectLookup(0)
    if (missing != null) exitProcess(14)
    if (projectOptional(missing) != -1) exitProcess(15)
    if (projectOptional(null) != -1) exitProcess(16)
    val baseCleanups = projectCleanupCount()
    val created = projectCreate()
    if (created == null) exitProcess(18)
    val handle = NativeHandle<Tag>.adopt(created!!, { p -> projectDestroy(p) })
    if (handle.isClosed) exitProcess(19)
    if (projectRead(handle.ptr) != 42) exitProcess(20)
    val alias = handle
    handle.close()
    alias.close()
    if (!alias.isClosed || projectCleanupCount() != baseCleanups + 1) exitProcess(21)
    val invalidated = try {
        alias.ptr
        false
    } catch (e: IllegalStateException) {
        true
    }
    if (!invalidated) exitProcess(26)
    val held = NativeHandle<Tag>.adopt(projectCreate()!!, { p -> projectDestroy(p) })
    val released = held.release()
    if (!held.isClosed || projectCleanupCount() != baseCleanups + 1) exitProcess(22)
    held.close()
    if (projectCleanupCount() != baseCleanups + 1) exitProcess(23)
    val rejected = try {
        held.release()
        false
    } catch (e: IllegalStateException) {
        true
    }
    if (!rejected || projectRead(released) != 42) exitProcess(25)
    projectDestroy(released)
    if (projectCleanupCount() != baseCleanups + 2) exitProcess(24)
    println("native passed")
}
KIT
cat > "$work/test/test.kit" <<'KIT'
import kit.test.*

@Test
fun mixed() {
    assertThat(mix(-3, 0.5)).isEqualTo(-5.5)
}

@Test
fun other() {
    assertThat(mix(0, 0.5)).isEqualTo(0.5)
}
KIT

reject() {
    if "$kit" build "$work" -o "$work/demo" > "$work/log" 2>&1; then
        echo "unexpected successful build"
        exit 1
    fi
    grep -F "$1" "$work/log" || { cat "$work/log"; exit 1; }
}

"$kit" check "$work"
"$kit" test "$work" --list --json | grep -F mixed
reject first.a
echo '#include <stddef.h>' > "$work/a.c"
echo 'extern int twice(int); double project_mix(int x, double y) { return twice(x) + y; }' >> "$work/a.c"
echo 'int project_first(unsigned char *p) { return p ? *p : -1; }' >> "$work/a.c"
echo 'static int project_value = 42;' >> "$work/a.c"
echo 'void *project_lookup(int present) { return present ? &project_value : NULL; }' >> "$work/a.c"
echo 'int project_read(void *p) { return *(int *)p; }' >> "$work/a.c"
echo 'int project_optional(void *p) { return p ? *(int *)p : -1; }' >> "$work/a.c"
cat >> "$work/a.c" <<'C'
#include <stdlib.h>
#include <stdint.h>
uint64_t project_scalars(uint32_t a, int64_t b, uint64_t c, uint8_t *bytes) {
    return a + b + c + *bytes;
}
static int project_cleanups;
void *project_create(void) {
    int *p = malloc(sizeof *p);
    if (p) *p = 42;
    return p;
}
void project_destroy(void *p) {
    free(p);
    project_cleanups++;
}
int project_cleanup_count(void) { return project_cleanups; }
C
echo 'int twice(int x) { return 2*x; }' > "$work/b.c"
"$cc" "${cc_arch[@]}" -c "$work/a.c" -o "$work/a.o"
"$cc" "${cc_arch[@]}" -c "$work/b.c" -o "$work/b.o"
"$ar" rcs "$work/lib dir/first.a" "$work/a.o"
# An archive with no `twice` (macOS `ar` rejects a member-less create).
echo 'static int kit_empty_archive;' > "$work/empty.c"
"$cc" "${cc_arch[@]}" -c "$work/empty.c" -o "$work/empty.o"
"$ar" rcs "$work/second.a" "$work/empty.o"
reject twice
echo invalid > "$work/second.a"
reject 'invalid static archive'
rm "$work/second.a"
"$ar" rcs "$work/second.a" "$work/b.o"

mkdir "$work/temp"
(export TMPDIR="$work/temp" CC=kit-missing-cc; reject kit-missing-cc)
test -z "$(ls -A "$work/temp")"
(export CXX=kit-missing-cxx; reject kit-missing-cxx)
# Hide the manifest after the parent compiled the project. The linked child
# must use the exact same image, including pruned functions and selected tests.
cat > "$work/hide-manifest" <<'SH'
#!/bin/sh
set -eu
mv "$PROJECT/kit.toml" "$PROJECT/hidden"
exec "$REAL_CC" "$@"
SH
chmod +x "$work/hide-manifest"
resume() {
    CC="$work/hide-manifest" PROJECT="$work" REAL_CC="$cc" "$kit" "$@"
    mv "$work/hidden" "$work/kit.toml"
}
resume run "$work" -- 'a "quoted" argument' '' '' > "$work/run"
grep -Fx 'a "quoted" argument' "$work/run"
grep -Fx 'native passed' "$work/run"
resume test "$work" --filter mixed --json > "$work/selected"
grep -F 'mixed' "$work/selected"
grep -F 'test.kit' "$work/selected"
if grep -F other "$work/selected"; then exit 1; fi
(cd "$work" && resume build)
test "$("$work/native-demo")" = 'native passed'

# Move the compiler and link kit together. No compiler, linker or other
# subprocess can be found through PATH in the bundled configuration.
if [ "$(cat "${kit%/*}/kit-native/toolchain")" = llvm ]; then
    mkdir "$work/relocated kit"
    cp -a "${kit%/*}/kit-native" "$kit" "$work/relocated kit/"
    kit="$work/relocated kit/kit"
    unset CC CXX
    tool_path="$work/empty"
else
    tool_path=$PATH
fi
result=$(PATH="$tool_path" "$kit" run "$work")
test "$result" = 'native passed'
PATH="$tool_path" "$kit" test "$work" --json > "$work/results"
PATH="$tool_path" "$kit" build "$work" -o "$work/demo"
grep -F mixed "$work/results"
rm "$work/lib dir/first.a" "$work/second.a"
result=$("$work/demo")
test "$result" = 'native passed'
# The linked runtime was given the Kit JIT that kit carries, and built programs keep it.
grep -q 'KITJIT' "$work/demo"
