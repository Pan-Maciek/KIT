#!/bin/sh
# Stage a relocatable toolchain for the generated scalar bindings on glibc x86-64.
# Only the build machine needs the development packages.
set -eu
dest=$1
case "$dest" in
    */kit-native/llvm) ;;
    *) echo "Unexpected LLVM staging directory: $dest" >&2; exit 1 ;;
esac
clang=$2
lld=$3
cxx=$4
tmp=$(mktemp -d "$dest.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/lib" "$tmp/include" "$tmp/sysroot"
cp -L "$clang" "$tmp/clang"
cp -L "$lld" "$tmp/ld.lld"
# Freestanding stdint.h uses only Clang's predefined types.
cp "$("$clang" -print-resource-dir)/include/stdint.h" "$tmp/include/"
# Keep the loader and glibc matched to the running host. Other tool dependencies
# (including shared LLVM in distro builds) travel with the tools.
for tool in "$clang" "$lld"; do
    # Local LLVM package paths may contain spaces. Strip the load address,
    # not everything after the first path component containing whitespace.
    LC_ALL=C ldd "$tool" > "$tmp/dependencies"
    if grep -F '=> not found' "$tmp/dependencies" >&2; then
        echo "Missing dependencies for $tool" >&2
        exit 1
    fi
    sed -nE 's/^[[:space:]]*([^ ]+) => (\/.*) \(0x[[:xdigit:]]+\)$/\1 \2/p' "$tmp/dependencies" |
    while read -r name path; do
        case "$name" in
            libc.so.*|libm.so.*|libdl.so.*|libpthread.so.*|librt.so.*) continue ;;
        esac
        cp -L "$path" "$tmp/lib/$name"
    done
done
rm "$tmp/dependencies"
# Preserve linker order around the project objects. Stage the very same
# files the CLI will pass to LLD, including its position-sensitive flags.
cat > "$tmp/link.inputs" <<'INPUTS'
Scrt1.o
crti.o
crtbeginS.o
@project
libstdc++.a
libm.so.6
libgcc.a
libgcc_eh.a
libc.so.6
libc_nonshared.a
--as-needed
ld-linux-x86-64.so.2
crtendS.o
crtn.o
INPUTS
while read -r name; do
    case "$name" in @project|-*) continue ;; esac
    path=$("$cxx" -print-file-name="$name")
    if [ "$path" = "$name" ]; then
        echo "Cannot locate $name using $cxx" >&2
        exit 1
    fi
    cp -L "$path" "$tmp/sysroot/$name"
done < "$tmp/link.inputs"
touch "$tmp/ready"
rm -rf "$dest"
mv "$tmp" "$dest"
