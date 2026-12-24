# Developer & Agent Tooling (`kit fmt`, `kit lsp`, `kit doc`, `kit query`, `kit refactor`, VS Code)

Status: mostly shipped; open items are listed under [Remaining](#remaining).
Companion to [observability.md](observability.md) (runtime profiling, JIT inspection, `kit debug`).
Relates to [architecture.md](../architecture.md), [modules.md](modules.md), and [errors.md](errors.md).

## Status

| Area | State |
|---|---|
| Foundations: source spans, lexer trivia, diagnostic severity and codes, stdin/flush natives, `std/kit/json`, declaration/statement sync in the parser | Shipped (recovery that keeps partial AST nodes for incomplete code is not confirmed) |
| `kit fmt`, `kit fmt --fix` (shared semantic fix engine) | Shipped |
| `kit lsp` v1 and v2 | Shipped |
| `kit lsp` v3 (highlight, folding, call/type hierarchy, code actions, CodeLens, workspace symbols, and the rest) | Shipped, except incremental/cached module analysis |
| `kit doc`, `kit query`, `kit refactor`, `kit todos`, `kit version`, `--json` on `check`/`test` | Shipped |
| VS Code extension with Test Explorer; Zed wiring | Shipped; Marketplace publishing open |

The command list and flags are owned by [AGENTS.md](../../AGENTS.md) and `./build/kit --help`.

## 1. Principles

1. **Single binary, zero drift.** `kit fmt`, `kit lsp`, `kit doc`, `kit query`, and `kit refactor` live in
   `kit` and share the compiler's own lexer, parser, sema, and `kit.project.loadProject`. Language changes stay in
   sync without a second parser.
2. **Humans and agents.** Every tool serves interactive editors and non-interactive agent workflows:
   token-efficient formatting, `--json` output, symbol lookup, and compiler-checked edits from the CLI.
3. **Zero cost on normal builds.** Trivia capture and analysis indexing are opt-in. `kit build`, `kit run`,
   and `kit test` skip them.
4. **Bootstrap invariant.** Tooling under `compiler/` stays valid under `bootstrap/kit.kimg`
   and keeps the fixed-point bootstrap check passing.

## 2. Formatter (`kit fmt`)

Inspired by `gofmt`: strictly opinionated, no configuration. Output is meant to be crisp for humans and
cheap in tokens for LLMs, so the formatter removes vertical bloat, redundant syntax, and formatting variance.

- **Style:** 4-space indent (a single constant, so 2 spaces is a one-line change if ever wanted); 100-column
  target so ordinary calls and signatures do not wrap; concise one-line forms when they fit (expression-body
  functions, short `when` branches, short lambdas); no column alignment; at most one blank line in a row;
  trailing whitespace stripped; single final newline.
- **Canonical ordering:** sorted, deduplicated imports; fixed modifier order.
- **Architecture:** AST plus comment attachment plus a Wadler-Lindig doc printer. The compiler's own AST is
  reused rather than a separate CST parser, because the syntax is still changing. Literal text (`0xFF`,
  `1_000`, raw strings, escapes) is sliced from the source, so formatting never changes literal spelling.
  Comments are attached as leading, trailing, or dangling (inside empty blocks) by byte offset.
- **Safety:** files with syntax errors are refused with a non-zero exit and left unchanged.
- **Two tiers.** Plain `kit fmt` is pure AST and needs no sema, so it works on a standalone file even when a
  sibling has type errors. `kit fmt --fix` runs sema and applies safe mechanical fixes (unused imports,
  redundant `?.`/`!!`/identity casts, `_`-prefixing unused locals). The same fix engine backs LSP code actions.
- **Verification:** idempotency (`fmt(fmt(x)) == fmt(x)`), AST equivalence after reparse (modulo spans,
  parens, semicolons), comment preservation in order, and a repo corpus gate (`kit fmt --check` over
  `compiler/`, `std/`, `examples/`).

## 3. Language server (`kit lsp`)

- **Transport:** LSP JSON-RPC 2.0 over stdio with `Content-Length` framing, built on `std/kit/json` and the
  stdin/flush natives.
- **Workspace and overlays.** Open documents live in an in-memory map (`didOpen`/`didChange`/`didClose`).
  Project context comes from [compiler/tooling/project/Project.kit](../../compiler/tooling/project/Project.kit) (enclosing `kit.toml`,
  compiled with `--with-tests`). Scratch files fall back to a standalone file plus bundled `std`.
- **Cost model.** Each edit re-lexes, re-parses, and re-checks the project plus `std` (about 80 ms for a
  scratch file, about 700 ms for `compiler/`). The checker annotates the AST in place, so a tree cannot be
  reused between runs. The server avoids rebuilds instead: unchanged text is a no-op; edits drop only the
  snapshots that contain the document; diagnostics are deferred while input is buffered, so a burst of
  keystrokes costs one rebuild. `tools/lsp_bench.py` measures this.
- **Analysis index.** Populated only when the checker runs in analysis mode: declaration sites, resolved
  reference sites (names, members, calls and overloads, types, imports, trait implementations), expression
  types for hover and inlay hints, and a scope/expected-type query for completion.
- **Diagnostics** map severity, codes, and related notes; `unused-variable` and `unused-import` carry the
  Unnecessary tag so editors fade them.

## Remaining

- **Incremental and cached module analysis.** Needs per-module interface metadata (see
  [modules.md](modules.md#7-remaining)); the current server re-checks the whole project on each rebuild.
- **VS Code Marketplace publishing.** The packaging and release checklist is in
  [editors/vscode/README.md](../../editors/vscode/README.md#packaging-and-publishing). Timing is independent of the
  architecture.
