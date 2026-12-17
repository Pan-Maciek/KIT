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

@C("project_mix")
external fun mix(x: Int, y: Double): Double

@C("native_add")
external fun add(a: Int, b: Int): Int

fun main() {
    if (mix(add(2, 3), 0.5) != 10.5) exitProcess(9)
    println("native passed")
}
KIT
cat > "$work/test/test.k" <<'KIT'
import kit.test.*

@Test
fun mixed() {
    assertThat(mix(-3, 0.5)).isEqualTo(-5.5)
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
echo 'extern int twice(int); double project_mix(int x, double y) { return twice(x) + y; }' > "$work/a.c"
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
