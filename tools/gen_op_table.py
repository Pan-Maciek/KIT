#!/usr/bin/env python3
"""Generate compiler/common/OpTable.kit from src/ir/ops.def.

The binary encoder in compiler/image/ is written in Kit and turns the
lowering's textual mnemonics (`add.i32`, `ref.load.t`, ...) into the bytes the
native writer (`src/image/image.cpp`) stores. That needs, per mnemonic, the
base opcode byte, the type modifier and the operand shape, all of which are
declared in src/ir/ops.def. This script copies them into a checked-in Kit
table so ops.def stays the single source of truth.

Run it after changing ops.def, or the TypeKind / Shape enums it uses:

    tools/gen_op_table.py            # rewrite compiler/common/OpTable.kit
    tools/gen_op_table.py --check    # exit 1 if the checked-in file is stale

tests/compiler/image_optable.cpp compares every row of the table with the C++
lookup (op_from_name + op_info), and the op_table_generated test runs --check.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OPS_DEF = ROOT / "src/ir/ops.def"
TYPE_H = ROOT / "src/ir/type.h"
OP_H = ROOT / "src/ir/op.h"
OUT = ROOT / "compiler/common/OpTable.kit"

CALL_RE = re.compile(r"^\s*(OPCODE|ONE|SPELLING)\s*\(")
IDENT_RE = re.compile(r"[A-Za-z_][A-Za-z0-9_]*$")


def strip_comment(line: str) -> str:
    """Drop a trailing `//` comment (no spelling contains `//`)."""
    at = line.find("//")
    return line if at < 0 else line[:at]


def split_args(text: str) -> list[str]:
    """Split a C macro argument list on top-level commas."""
    args: list[str] = []
    cur: list[str] = []
    in_str = False
    esc = False
    for ch in text:
        if in_str:
            cur.append(ch)
            if esc:
                esc = False
            elif ch == "\\":
                esc = True
            elif ch == '"':
                in_str = False
        elif ch == '"':
            in_str = True
            cur.append(ch)
        elif ch == ",":
            args.append("".join(cur).strip())
            cur = []
        else:
            cur.append(ch)
    args.append("".join(cur).strip())
    return args


def unquote(text: str) -> str:
    if len(text) < 2 or not text.startswith('"') or not text.endswith('"'):
        raise SystemExit(f"ops.def: expected a string literal, found {text!r}")
    return text[1:-1]


def parse_ops(path: Path) -> tuple[list[str], list[dict[str, str]]]:
    """The base opcodes in OPCODE order and the spellings in file order."""
    bases: list[str] = []
    rows: list[dict[str, str]] = []
    for raw in path.read_text().splitlines():
        line = strip_comment(raw)
        m = CALL_RE.match(line)
        if not m:
            continue
        kind = m.group(1)
        rest = line[m.end():]
        end = rest.rfind(")")
        if end < 0:
            raise SystemExit(f"ops.def: unterminated {kind}: {raw}")
        args = [unquote(a) if a.startswith('"') else a for a in split_args(rest[:end])]
        if kind == "OPCODE":
            if len(args) != 1:
                raise SystemExit(f"ops.def: OPCODE takes one argument: {raw}")
            bases.append(args[0])
            continue
        if kind == "ONE":
            if len(args) != 9:
                raise SystemExit(f"ops.def: ONE takes nine arguments: {raw}")
            name, *fields = args
            bases.append(name)
            base = name
        else:
            if len(args) != 9:
                raise SystemExit(f"ops.def: SPELLING takes nine arguments: {raw}")
            base, *fields = args
        text, family, type_, shape, result, a, b, c = fields
        rows.append(
            {
                "base": base,
                "text": text,
                "family": family,
                "type": type_,
                "shape": shape,
                "result": result,
                "a": a,
                "b": b,
                "c": c,
            }
        )
    for row in rows:
        if row["base"] not in bases:
            raise SystemExit(f"ops.def: spelling {row['text']} names unknown base {row['base']}")
    if len(bases) != len(set(bases)):
        raise SystemExit("ops.def: a base opcode is declared more than once")
    return bases, rows


def enum_values(path: Path, name: str) -> list[str]:
    """The enumerators of `enum class name : uint8_t { ... }` in order."""
    text = re.sub(r"//[^\n]*", "", path.read_text())
    at = text.find("enum class " + name)
    if at < 0:
        raise SystemExit(f"{path.name}: no enum class {name}")
    body = text[text.index("{", at) + 1:text.index("}", at)]
    values = [v.strip() for v in body.split(",") if v.strip()]
    for v in values:
        if not IDENT_RE.match(v):
            raise SystemExit(f"{path.name}: cannot parse {name} enumerator {v!r}")
    return values


def kit_string(text: str) -> str:
    """The Kit source literal for `text` (also escapes `$`, the template marker)."""
    out = ['"']
    for ch in text:
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "$":
            out.append("\\$")
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\t":
            out.append("\\t")
        elif ch < " " or ch == "\x7f":
            out.append(f"\\x{ord(ch):02x}")
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def generate() -> str:
    bases, rows = parse_ops(OPS_DEF)
    type_kinds = enum_values(TYPE_H, "TypeKind")
    shapes = enum_values(OP_H, "Shape")

    tk = {name: i for i, name in enumerate(type_kinds)}
    shape_index = {name: i for i, name in enumerate(shapes)}
    base_index = {name: i for i, name in enumerate(bases)}

    def check_type(where: str, kind: str) -> None:
        if kind not in tk:
            raise SystemExit(f"ops.def: {where} names unknown TypeKind {kind}")

    spellings_of: dict[str, int] = {name: 0 for name in bases}
    for row in rows:
        for column in ("type", "result", "a", "b", "c"):
            check_type(f"{row['text']} {column}", row[column])
        if row["shape"] not in shape_index:
            raise SystemExit(f"ops.def: {row['text']} names unknown Shape {row['shape']}")
        spellings_of[row["base"]] += 1
    for name in bases:
        if spellings_of[name] == 0:
            raise SystemExit(f"ops.def: base opcode {name} has no spelling")
    if len(rows) != len({row["text"] for row in rows}):
        raise SystemExit("ops.def: a mnemonic is declared twice")

    lines: list[str] = []
    add = lines.append
    add("// GENERATED by tools/gen_op_table.py from src/ir/ops.def, src/ir/type.h and src/ir/op.h.")
    add("// Do not edit by hand: change ops.def and rerun the script (the")
    add("// op_table_generated test checks this file is up to date).")
    add("//")
    add("// The binary encoder reads mnemonics from the lowering, so this table gives")
    add("// each one the base opcode byte, the `mod` spelling and the operand shape the")
    add("// native writer stores (src/image/image.cpp `write_instr`).")
    add("")
    add("import kit.collection.*")
    add("import kit.core.*")
    add("")
    def enum_lines(header: str, entries: list[str], per_line: int = 6) -> None:
        add(header)
        for at in range(0, len(entries), per_line):
            end = at + per_line
            add("    " + ", ".join(entries[at:end]) + ("," if end < len(entries) else ""))

    # TypeKind values the verifier spells in words; the rest are the lowercased name.
    words = {"Param": "type parameter", "Opt": "optional value"}

    def type_kind_entry(name: str) -> str:
        integer = re.fullmatch(r"([IU])([0-9]+)", name)
        bits = integer.group(2) if integer else "0"
        unsigned = "true" if integer and integer.group(1) == "U" else "false"
        return f"{name}({kit_string(words.get(name, name.lower()))}, {bits}, {unsigned})"

    add("// The kind of a type (src/ir/type.h TypeKind; the ordinal is the byte in the")
    add("// image): a modifier or an operand type. `Opt` is the verifier's own, for")
    add("// optional values, and is never stored. `integerBits` is zero for what is not an integer.")
    enum_lines("enum class TypeKind(val text: String, val integerBits: Int, val unsigned: Boolean) {",
               [type_kind_entry(name) for name in [*type_kinds, "Opt"]], per_line=4)
    lines[-1] += ";"
    add("")
    add("    // Has values of its own, which `text` spells as a type: an integer, `f64`, `bool` or `char`.")
    add("    fun isPrimitive(): Boolean =")
    add("        integerBits != 0 || this == TypeKind.F64 || this == TypeKind.Bool || this == TypeKind.Char")
    add("}")
    add("")
    add("private val primitiveTypeKinds: HashMap<String, TypeKind> = buildPrimitiveTypeKinds()")
    add("")
    add("private fun buildPrimitiveTypeKinds(): HashMap<String, TypeKind> {")
    add("    val out = HashMap<String, TypeKind>()")
    add("    for (kind in TypeKind.entries) if (kind.isPrimitive()) out[kind.text] = kind")
    add("    return out")
    add("}")
    add("")
    add("// The kind of a primitive spelling (`i32`, `char`, ...); null for any other name.")
    add("fun primitiveTypeKind(text: String): TypeKind? = primitiveTypeKinds[text]")
    add("")
    add("// Operand shapes (src/ir/op.h), the layout `write_instr` switches on.")
    enum_lines("enum class Shape {", shapes)
    add("}")
    add("")
    add("// Base opcodes (src/ir/op.h): the ordinal is the opcode byte before the modifier bit.")
    enum_lines("enum class Opcode {", bases)
    add("}")
    add("")
    add("// One text spelling of an opcode (a row of src/ir/ops.def): the base opcode,")
    add("// the type modifier stored in the image (TypeKind.Void for an unparameterized base),")
    add("// the operand shape and the result / operand types.")
    add("class IrOpInfo(")
    add("    val name: String,")
    add("    val op: Opcode,")
    add("    val mod: TypeKind,")
    add("    val shape: Shape,")
    add("    val result: TypeKind,")
    add("    val a: TypeKind,")
    add("    val b: TypeKind,")
    add("    val c: TypeKind")
    add(")")
    add("")
    add("// Every spelling, in ops.def order.")
    add("private fun buildIrOpTable(): HashMap<String, IrOpInfo> {")
    add("    val t = HashMap<String, IrOpInfo>()")
    current = None
    for row in rows:
        if row["base"] != current:
            current = row["base"]
            add("")
            add(f"    // {current}")
        mod = "TypeKind.Void" if spellings_of[current] == 1 else f"TypeKind.{row['type']}"
        add(
            "    t[{}] = IrOpInfo({}, {}, {}, {}, {}, {}, {}, {})".format(
                kit_string(row["text"]),
                kit_string(row["text"]),
                f"Opcode.{row['base']}",
                mod,
                f"Shape.{row['shape']}",
                f"TypeKind.{row['result']}",
                f"TypeKind.{row['a']}",
                f"TypeKind.{row['b']}",
                f"TypeKind.{row['c']}",
            )
        )
    add("    return t")
    add("}")
    add("")
    add("private val irOpTable: HashMap<String, IrOpInfo> = buildIrOpTable()")
    add("")
    add("private fun buildIrOpCodeTable(): HashMap<Int, IrOpInfo> {")
    add("    val t = HashMap<Int, IrOpInfo>()")
    add("    for (k in irOpTable.keys()) {")
    add("        val info = irOpTable[k]")
    add("        if (info != null) t[(info.op.ordinal shl 8) or info.mod.ordinal] = info")
    add("    }")
    add("    return t")
    add("}")
    add("")
    add("private val irOpCodeTable: HashMap<Int, IrOpInfo> = buildIrOpCodeTable()")
    add("")
    add("// The opcode metadata of a `.kir` mnemonic. Only spellings from ops.def are")
    add("// valid (the native parser rejects the rest), so an unknown one is a compiler")
    add("// bug in the lowering and stops the compiler.")
    add("fun irOpInfo(name: String): IrOpInfo {")
    add("    val info = irOpTable[name]")
    add("    if (info == null) panic(\"unknown opcode mnemonic '$name'\")")
    add("    return info")
    add("}")
    add("")
    add("// Reverse lookup from decoded `(op, mod)` bytes; null if invalid.")
    add("fun irOpLookup(op: Opcode, mod: TypeKind): IrOpInfo? = irOpCodeTable[(op.ordinal shl 8) or mod.ordinal]")
    add("")
    add("// VM-internal opcodes (quickened forms): invalid in images (op.h is_internal_op).")
    add("fun isInternalOp(op: Opcode): Boolean = when (op) {")
    add("    Opcode.EqVirt, Opcode.HashVirt, Opcode.EqF64Same, Opcode.EqStruct, Opcode.HashStruct -> true")
    add("    else -> false")
    add("}")
    add("")
    add("// The calls of fallible functions: terminators with an ok edge and an error edge (op.h is_try_call).")
    add("fun isTryCall(op: Opcode): Boolean = when (op) {")
    add("    Opcode.CallTry, Opcode.CallIfaceTry, Opcode.ClosureCallTry -> true")
    add("    else -> false")
    add("}")
    add("")
    add("// What a `.try` call calls, as the plain opcode; any other opcode is returned as is (op.h plain_call).")
    add("fun plainCall(op: Opcode): Opcode = when (op) {")
    add("    Opcode.CallTry -> Opcode.Call")
    add("    Opcode.CallIfaceTry -> Opcode.CallIface")
    add("    Opcode.ClosureCallTry -> Opcode.ClosureCall")
    add("    else -> op")
    add("}")
    add("")
    add("// The number of spellings; the tests compare it with ops.def.")
    add("fun irOpCount(): Int = irOpTable.size()")
    return "\n".join(lines) + "\n"


def main(argv: list[str]) -> int:
    check = False
    for arg in argv[1:]:
        if arg == "--check":
            check = True
        else:
            print(f"usage: {argv[0]} [--check]", file=sys.stderr)
            return 2
    text = generate()
    if check:
        if not OUT.exists():
            print(f"{OUT.relative_to(ROOT)} is missing; run {argv[0]}", file=sys.stderr)
            return 1
        if OUT.read_text() != text:
            print(
                f"{OUT.relative_to(ROOT)} is stale; run {argv[0]}",
                file=sys.stderr,
            )
            return 1
        return 0
    OUT.write_text(text)
    print(f"wrote {OUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
