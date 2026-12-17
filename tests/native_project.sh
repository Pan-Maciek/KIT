# Exercise the public CLI from outside the manifest directory.
set -eu
kit=$1
cc=$2
ar=$3
work=$(mktemp -d "$4.XXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/src" "$work/test" "$work/lib dir"
cat > "$work/kit.toml" <<'TOML'
[module]
name = "native-demo"
kind = "app"
[native]
static_libs = ["lib dir/first.a", "second.a"]
TOML
cat > "$work/src/main.k" <<'KIT'
import kit.io.*
import kit.native.*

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

@C("native_add")
external fun add(a: Int, b: Int): Int

fun main(args: Array<String>) {
    if (args.size != 0) println(args[0])
    if (mix(add(2, 3), 0.5) != 10.5) exitProcess(9)
    val bytes = NativeBuffer.fromCString("A")
    if (firstByte(null) != -1 || firstByte(bytes) != 65) exitProcess(10)
    bytes.close()
    val tag = projectLookup(1)
    if (tag == null) exitProcess(11)
    // Keep the original wrapper live across repeated allocating C results.
    for (i in 0 until 4096) {
        if (projectOptional(projectLookup(1)) != 42) exitProcess(17)
    }
    if (projectRead(tag!!) != 42) exitProcess(12)
    if (projectOptional(tag) != 42) exitProcess(13)
    val missing = projectLookup(0)
    if (missing != null) exitProcess(14)
    if (projectOptional(missing) != -1) exitProcess(15)
    if (projectOptional(null) != -1) exitProcess(16)
    println("native passed")
}
KIT
cat > "$work/test/test.k" <<'KIT'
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
echo 'int twice(int x) { return 2*x; }' > "$work/b.c"
"$cc" -c "$work/a.c" -o "$work/a.o"
"$cc" -c "$work/b.c" -o "$work/b.o"
"$ar" rcs "$work/lib dir/first.a" "$work/a.o"
"$ar" rcs "$work/second.a"
reject twice
echo invalid > "$work/second.a"
reject 'invalid static archive'
rm "$work/second.a"
"$ar" rcs "$work/second.a" "$work/b.o"

(export CC=kit-missing-cc; reject kit-missing-cc)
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
resume run "$work" -- 'a "quoted" argument' > "$work/run"
grep -Fx 'a "quoted" argument' "$work/run"
grep -Fx 'native passed' "$work/run"
resume test "$work" --filter mixed --json > "$work/selected"
grep -F 'mixed' "$work/selected"
grep -F 'test.k' "$work/selected"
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
