#!/bin/sh
# Rootless LLVM inputs for Ubuntu 26.04 amd64. No changes to system packages.
set -eu
if [ "$#" -ne 1 ]; then
    echo "usage: $0 OUTPUT_DIRECTORY" >&2
    exit 2
fi
mkdir -p "$1"
cd "$1"
if [ -e llvm-21-input ]; then
    echo "Already extracted: $PWD/llvm-21-input; choose a fresh directory" >&2
    exit 1
fi
version=21.1.8-6ubuntu1
mkdir -p debs
root=$(mktemp -d ./llvm.XXXXXX)
trap 'rm -rf "$root"' EXIT

# Pin the package bytes too: apt metadata and mirrors can change. Keep the
# downloads separate so a cached set works offline without an apt index.
while read -r hash package; do
    deb="debs/${package}_1%3a${version}_amd64.deb"
    if [ ! -f "$deb" ]; then
        (cd debs && apt-get download "$package:amd64=1:$version") </dev/null
    fi
    echo "$hash  $deb" | sha256sum -c -
    dpkg-deb -x "$deb" "$root"
done <<'PACKAGES'
792701d9c82e5f237879cc0bda552d8a127ea24b0c7d520e815aff14bd314b03 clang-21
eb4f4208329364938c91d958fcdc3226db032c88ae3529adce13c4f3983c0603 lld-21
c7188f593d77017a4ebb6fea76bb4b5180a3e5a1e7b9f0e3dbd5f5abf7e7183e libclang-common-21-dev
53687c45a0a4d9eac7dc1f70b2c098a9b4994f2c12d66518b26fc7f7a09bba49 libclang-cpp21
9e758998dcb4aa27abbe64f2dee7bc490d9eb0721afa334a82a2b1bf6c7648f9 libllvm21
PACKAGES

# Both tools search $ORIGIN/../lib. Ubuntu only supplies the clang-cpp
# symlink there; resolve LLVM locally too, even if the host has the same SONAME.
prefix=usr/lib/llvm-21
ln -s ../../x86_64-linux-gnu/libLLVM.so.21.1 "$root/$prefix/lib/"
"$root/$prefix/bin/clang" --version
"$root/$prefix/bin/ld.lld" --version
# Never overwrite an existing extraction.
mv -T "$root" llvm-21-input
echo "LLVM tools: $PWD/llvm-21-input/$prefix/bin"
