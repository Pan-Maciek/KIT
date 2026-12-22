#!/usr/bin/env python3
"""Guard the JIT porting boundary.

The portable JIT files (the public facade, SSA, inliner, precompiled format and
everything under src/jit/share/) must not include asmjit, CPU/OS/CPU-specific
headers, or the compiler frontend/tooling. Only src/jit/cpu/, src/jit/os/ and
src/jit/os_cpu/ may talk to the target assembler or operating system.
"""

from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
JIT = ROOT / "src" / "jit"

PORTABLE_ROOTS = [
    JIT / "jit.h",
    JIT / "jit.cpp",
    JIT / "ssa.h",
    JIT / "ssa.cpp",
    JIT / "inliner.h",
    JIT / "inliner.cpp",
    JIT / "precompiled.h",
    JIT / "precompiled.cpp",
    *sorted((JIT / "share").glob("*.h")),
    *sorted((JIT / "share").glob("*.cpp")),
]

INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]', re.MULTILINE)
FORBIDDEN_PREFIXES = ("jit/cpu/", "jit/os/", "jit/os_cpu/")
FORBIDDEN_COMPONENTS = ("asmjit/", "compiler/", "lsp/", "fmt/", "cli/", "project/")


def check(path: Path) -> list[str]:
    errors: list[str] = []
    text = path.read_text(encoding="utf-8")
    for match in INCLUDE_RE.finditer(text):
        inc = match.group(1)
        line = text.count("\n", 0, match.start()) + 1
        if inc.startswith(FORBIDDEN_PREFIXES) or any(inc.startswith(p) or f"/{p}" in inc for p in FORBIDDEN_COMPONENTS):
            errors.append(f"{path.relative_to(ROOT)}:{line}: portable JIT file includes '{inc}'")
    return errors


def enum_entries(path: Path, start: str) -> list[str]:
    """The entry names of the enum that begins with `start`."""
    body = path.read_text(encoding="utf-8").split(start, 1)[1].split("{", 1)[1].split("}", 1)[0]
    body = re.sub(r"//.*", "", body)
    return [name.strip() for name in body.split(",") if name.strip()]


def check_value_kinds() -> list[str]:
    """The Kit assembler writes ValueKind numbers that the C++ runtime reads."""
    cpp = enum_entries(JIT / "precompiled.h", "enum class ValueKind")
    kit = enum_entries(ROOT / "jit" / "asm-x64" / "src" / "TableRefs.kit", "enum ValueKind")
    return [] if cpp == kit else ["jit/asm-x64/src/TableRefs.kit: ValueKind differs from src/jit/precompiled.h"]


def main() -> int:
    errors = check_value_kinds()
    if subprocess.run([sys.executable, ROOT / "tools" / "gen_jit_ops.py", "--check"]).returncode:
        errors.append("jit/core/src/Ops.kit: regenerate it")
    for path in PORTABLE_ROOTS:
        if not path.exists():
            errors.append(f"missing portable JIT file: {path.relative_to(ROOT)}")
            continue
        errors.extend(check(path))
    if errors:
        for err in errors:
            print(err, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
