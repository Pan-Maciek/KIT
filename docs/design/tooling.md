# Developer & Agent Tooling (`kit fmt`, `kit lsp`, `kit doc`, Semantic CLI, VS Code, `kit debug`)

**Status: design draft (2026-12-15).** Design #7 in [roadmap.md](../roadmap.md#design-track).
Relates to [architecture.md](../architecture.md), [modules.md](modules.md),
[errors.md](errors.md), and [ir-v2.md](ir-v2.md) (P6 source positions).

## 1. Goals & Architectural Principles

Kit's compiler, linker, verifier, project driver, and CLI are already self-hosted in a single `kit`
executable (`compiler/` + `driver/` + `kitrt`). Developer tooling builds directly on that same
foundation:

1. **Single binary, zero drift.** `kit fmt`, `kit lsp`, `kit doc`, semantic search/edit commands,
   and `kit debug` all live inside `kit` and share the compiler's own `Lexer`, `Parser`, `Sema`,
   and `driver.loadProject`. Language changes (traits, structs, error sets, constraints) stay in
   sync automatically.
2. **First-class for both humans and AI coding agents.** Every tool serves interactive editors
   (VS Code, Zed, Neovim) *and* non-interactive agent workflows: LLM-token-efficient formatting,
   `--json` machine-readable outputs, `kit doc` symbol lookup, semantic search & safe code
   modification from the CLI, and a deterministic, scriptable debugger.
3. **Zero cost on normal builds.** Trivia capture and semantic analysis indexing are opt-in modes.
   `kit build`, `kit run`, and `kit test` skip them completely.
4. **Respect the bootstrap invariant.** All tooling under `compiler/` and `driver/` stays valid
   under `bootstrap/kit.kimg` and preserves the 2-stage fixed-point bootstrap check.

---

## 2. Phase 0 — Shared Compiler & Runtime Foundations

Every downstream tool depends on four small, orthogonal upgrades to the compiler and runtime.

### 2.1 Zero-copy source slices (`SourceText`, `Span`, `TextSlice`)

Today [SourceLoc](../../compiler/Diag.k) stores only `(line, col, file)` with no end offset, and
[Lexer.textOf](../../compiler/syntax/Lexer.k) allocates a `StringBuilder` + `String` for every
token (including punctuation and keywords).

- **`SourceText`:** holds `(fileId: Int, path: String, bytes: ImmutableArray<UByte>, lineStarts: Array<Int>)`,
  populated via a regular file read (or an in-memory UTF-8 buffer for LSP `didChange` overlays).
  - *Why regular `read` instead of `mmap` for `.k` sources:* `mmap` on mutable workspace files
    risks `SIGBUS` when an editor, `git checkout`, or `kit fmt` truncates a file, and LSP open
    buffers do not live on disk anyway. For typical 1–50 KB `.k` files, a single read into
    `ImmutableArray<UByte>` is simple, GC-safe, and fast. Keeping `SourceText` behind a thin
    abstraction allows `StringView` / `ReadOnlySpan<UByte>` (Roadmap Wave 4) to drop in later.
- **`struct Span(val fileId: Int, val start: Int, val len: Int)`:** a 12-byte value struct with
  **zero GC references**, stored on tokens and AST nodes. `SourceText` maps byte offsets to
  `(line, col)` and LSP UTF-16 code-unit columns on demand via binary search over `lineStarts`.
- **`struct TextSlice(val src: SourceText, val start: Int, val len: Int)`:** a zero-allocation
  view over `SourceText.bytes` for comparing, hashing, and emitting token text without allocating
  a `String` per token. Full `String`s are materialized only where needed (decoded string escapes,
  interned identifiers).

### 2.2 Opt-in lexer trivia & doc comments

[Lexer.skipTrivia](../../compiler/syntax/Lexer.k) currently discards comments and blank lines.

- Add an opt-in trivia mode (`collectTrivia: Boolean`, off for normal builds) that records
  `Trivia(kind: TriviaKind, span: Span)` entries in source order:
  - `LineComment`
  - `BlockComment`
  - `DocComment`
  - `BlankLine`
- Isolate the `DocComment` recognizer in a single small helper in `Lexer.k` so the exact doc
  comment syntax (e.g. `/** ... */`, `///`, or both) can be settled or adjusted later without
  touching the formatter, LSP, or `kit doc`.

### 2.3 Minimal runtime I/O & `std/Json.k`

[std/IO.k](../../std/IO.k) and [src/vm/natives.cpp](../../src/vm/natives.cpp) currently expose
stdout/stderr write and filesystem helpers, but no stdin or stdout flushing.

- **Runtime natives (`src/vm/natives.cpp` + `std/IO.k`):**
  - `kit.rt.stdinRead(buf, maxLen): Int` (blocking read; 0 on EOF)
  - `kit.rt.stdoutFlush()` (required for framed JSON-RPC over stdio)
  - `kit.rt.currentDir(): Array<UByte>?` (for resolving project paths and LSP roots)
- **JSON (`std/Json.k`):** a compact, dependency-free JSON parser and serializer in `std/` (using
  Kit's error values for parse errors). Reused across `kit lsp`, `kit check --json`,
  `kit test --json`, `kit doc --json`, semantic CLI tools, and `kit debug`.

### 2.4 Parser resilience & structured diagnostics

- **Targeted parser recovery:** [ParserCursor](../../compiler/syntax/ParserCursor.k) already has
  `syncTop`/`syncStmt`. Extend it to preserve partial AST nodes on common in-progress edits so
  LSP completion works on incomplete code:
  - Trailing member access (`expr.` and `expr?.`) → `MemberAccessExpr` with empty member name
  - Incomplete call / type argument lists and missing closing delimiters
  - Incomplete `import` paths and top-level declarations
- **Diagnostics:** upgrade [Diagnostics](../../compiler/Diag.k) to carry `Span`,
  `Severity` (`Error` | `Warning`), an optional diagnostic code (e.g. `unused-import`), and
  optional related-location notes.

---

## 3. Phase 1 — `kit fmt` (Opinionated Formatter & Autofixer)

### 3.1 Philosophy

Inspired by `gofmt`: **strictly opinionated, zero configuration**, designed to be both crisp for
human readers and **token-efficient for LLMs**.

What saves LLM tokens in modern BPE tokenizers without sacrificing readability is eliminating
vertical bloat, redundant syntax, and high-entropy formatting variance:

- **Indentation:** start with **4 spaces** (matching existing `compiler/` and `std/`). Keep the
  indent string as a single internal constant so switching to 2 spaces later is trivial if
  benchmarks/experience favor it.
- **Generous line width (100–120 columns, starting at 100):** avoids splitting ordinary calls and
  signatures across 5+ lines of newline + indent tokens.
- **Concise single-line forms when they fit:** expression-body functions
  (`fun add(a: Int, b: Int): Int = a + b`), compact class/struct headers, single-line `when`
  branches, and short lambdas stay on one line instead of expanding vertically.
- **No decorative padding or visual noise:** no column-aligned `=`/`val` spacing, collapse
  consecutive blank lines to at most 1, strip trailing whitespace, always end with a single `\n`.
- **Canonical ordering:** sorted & deduplicated `import` statements, fixed modifier order
  (`public`/`internal`/`private` → `open`/`sealed`/`abstract` → `inline`/`override`/`operator`/`external`).

### 3.2 Architecture

- **AST + Comment Attachment + Wadler-Lindig Doc Printer** (`Group`, `Indent`, `Line`,
  `SoftLine`, `HardLine`). Reuses the compiler's own AST rather than maintaining a separate CST
  parser while the language syntax is still evolving.
- Raw literal text (`0xFF`, `1_000`, raw strings, escape sequences) is sliced directly from
  `SourceText` via token `Span`s so formatting never alters literal representation unintentionally.
- Comments from the trivia list are attached as leading, trailing (same-line), or dangling
  (inside empty blocks) using byte offsets.
- **Safety:** like `gofmt` / `zig fmt`, `kit fmt` refuses to rewrite files with syntax errors and
  exits non-zero without modifying the file.

### 3.3 Two-tier rewrites (`kit fmt` vs `kit fmt --fix`)

1. **Always-on safe syntax rewrites (`kit fmt`, pure AST, no sema):**
   - Strip redundant semicolons `;`
   - Strip redundant outer parentheses (e.g. `return (x)` → `return x`, `((a + b))` → `(a + b)`)
   - Sort and deduplicate `import` lines
   - Normalize modifier order
   - Canonicalize unambiguous equivalent syntax where one form is preferred
2. **Semantic autofixes (`kit fmt --fix`, runs sema):**
   - Remove unused imports
   - Simplify redundant `?.`, `!!`, or identity casts
   - Prefix unused locals/parameters with `_` (or apply other safe mechanical fixes)
   - Keeping syntax-only `kit fmt` separate from sema-backed `--fix` ensures default formatting is
     instant and works on standalone files even when a sibling file has type errors. The exact same
     semantic fix engine powers LSP Code Actions.

### 3.4 CLI & Testing

```sh
kit fmt [paths...]          # format .k files in place (default: current project / dir)
kit fmt --check [paths...]  # exit non-zero if any file would change (CI gate)
kit fmt --diff [paths...]   # print unified diff without modifying files
kit fmt --stdin             # read stdin, print formatted output to stdout
kit fmt --stdout FILE.k     # print formatted output without writing
kit fmt --fix [paths...]    # format + apply safe sema-backed autofixes
```

Verification suite:
- **Idempotency:** `fmt(fmt(x)) == fmt(x)` across all fixtures.
- **AST equivalence:** re-parsing `fmt(x)` produces an identical AST (modulo spans/parens/semis).
- **Comment preservation:** every comment token in the input appears in the output in order.
- **Repo corpus gate:** run `kit fmt --check` over `compiler/`, `driver/`, `std/`, `std-test/`,
  and `examples/`.

---

## 4. Phase 2 — `kit lsp` & Machine-Readable CLI Plumbing

### 4.1 CLI plumbing (small prerequisites for editors & CI)

- `kit version` / `kit --version` — prints compiler version and target info so editor extensions
  can check compatibility.
- `kit check --json` — emits diagnostics as JSON (`file`, `span`, `line`, `col`, `severity`,
  `code`, `message`).
- `kit test --list` and `kit test --json` — lists discovered `@Test` functions (with file/line)
  and reports structured pass/fail results for native editor Test Explorers and CI.

### 4.2 LSP server architecture (`kit lsp`)

- **Transport:** standard LSP JSON-RPC 2.0 over stdio (`Content-Length` framing), built on
  `std/Json.k` + `stdinRead`/`stdoutFlush`.
- **Workspace & overlay model:**
  - Maintains an in-memory map of open editor documents (`didOpen`/`didChange`/`didClose`).
  - Resolves project context via [driver/src/Project.k](../../driver/src/Project.k) (locating the
    enclosing `kit.toml` and compiling with `--with-tests` so test files see `std-test`), with
    fallback to standalone `.k` file + bundled `std` for scratch files.
  - Because `kit lsp` is a long-lived process (warm JIT, `std` kept parsed, skipping lowering,
    encoding, and IR verification), full-project lex+parse+sema is fast enough for interactive use
    out of the box.
- **Opt-in Sema Analysis Index (`AnalysisIndex`):** populated only when `Checker` runs in analysis
  mode:
  - `DefSite(span, symbol, docSpan)` for every declaration
  - `RefSite(span, symbol)` for every resolved name, member, call/overload, type reference,
    import, and trait implementation
  - `ExprType(span, SemType)` for hover and inlay hints
  - Cursor scope / expected-type query helper for completion

### 4.3 Staged LSP capabilities

| Milestone | Capabilities |
|---|---|
| **LSP v1 (Core)** | Live diagnostics (syntax + sema, exact ranges, errors & warnings), Hover (resolved type, `E!T` error set, signature, doc comment), Go-to-definition, Document symbols (outline & breadcrumbs), Document formatting (in-process `kit fmt`), Semantic tokens (types, structs, traits, error types, mutable `var` vs `val`) |
| **LSP v2 (Interactive)** | Autocomplete (locals, top-levels, imports, `expr.` / `expr?.` members, error-set members), Signature help (parameter names/types & overloads), Find all references, Rename symbol, Inlay hints (inferred `val`/`var` types, inferred `!T` error sets, lambda param types) |
| **LSP v3 (Polish & Scale)** | Quick fixes / Code actions (shared with `kit fmt --fix`: add missing import, insert `try`/`?.`/`!!`, stub missing trait members, fix unused vars), CodeLens (`Run` on `main`, `Run Test` on `@Test`), Go-to-type-definition / Go-to-implementation, Workspace symbols, incremental/cached module analysis (pairs with Roadmap Wave 2 #6 `.kimg` interface metadata) |

---

## 5. Phase 3 — `kit doc`, Semantic Search/Refactor CLI & VS Code Extension

### 5.1 `kit doc` (Symbol-level documentation lookup)

Inspired by `go doc`, designed for both humans and coding agents to inspect APIs without grepping
source trees (exact query syntax to be finalized during implementation):

- Inspect a module, package, class, struct, trait, error type, function, or member across the
  current project, its dependencies, and bundled `std` (e.g. `kit doc std.List`,
  `kit doc std.List.map`, `kit doc MyTrait`).
- Output: compact, token-efficient summary showing exact signature (generics, bounds, `E!T` error
  set), cleaned doc comment, and member overview for types.
- Flags: `--all` (include `internal`/`private`), `--json` (structured output for tools/agents).
- Shares doc-comment extraction and signature formatting directly with `kit lsp` hover.

### 5.2 Semantic code search & modification CLI

Rather than locking semantic navigation and refactoring inside LSP, expose the same
`AnalysisIndex` + span-based edit engine directly through CLI subcommands (exact command/flag
naming TBD — e.g. `kit query` / `kit search` / `kit refactor`, or focused verbs):

- **Semantic search & inspection (read-only, text + `--json`):**
  - List outline/symbols of a file, module, or project
  - Find definition, all references, callers, and trait implementors of a symbol
  - Query the inferred type and error set (`E!T`) at a symbol or `file:line:col`
- **Safe semantic code modification (with `--check` / `--diff` preview):**
  - Project-wide semantic rename of a symbol (updates declarations, references, imports; refuses
    on name collisions)
  - Apply mechanical autofixes (`kit fmt --fix`) and targeted code actions (organize imports,
    stub missing trait members)
  - Every modification validates cleanly against the parser/sema before writing.

This gives coding agents and terminal workflows exact, compiler-verified code navigation and
edits without fragile regex search-and-replace.

### 5.3 VS Code Extension (`editors/vscode/`) & Zed (`editors/zed/`)

Upgrade the existing TextMate-only [editors/vscode/](../../editors/vscode/) scaffold for
Marketplace publication:

- **Thin TypeScript client (`vscode-languageclient`):** spawns `kit lsp` over stdio.
- **Binary discovery:** users install `kit` independently; the extension resolves `kit` via
  `kit.path` setting or `PATH`, showing a clear, actionable setup notice if missing (no bundled
  binaries or auto-downloader).
- **Syntax & highlighting:** update `syntaxes/kit.tmLanguage.json` to match current Kit syntax
  (`trait`, `struct`, `error object`/`class`/`set`, `try?`/`try!`, tuples, unsigned literals),
  layered with LSP semantic tokens.
- **Formatting:** format-on-save and format-document wired directly through `kit lsp` (`kit fmt`).
- **Testing & tasks:**
  - Native VS Code Test Explorer (`vscode.tests.createTestController`) backed by
    `kit test --list` and `kit test --json`, plus CodeLens Run/Test actions.
  - Built-in tasks & problem matchers for `kit build`, `kit run`, `kit test`, `kit check`.
  - `kit.toml` manifest schema/snippets and optional `.kir` syntax highlighting.
- **Marketplace polish:** publisher metadata, icon, README, changelog, `vsce` packaging & release
  checklist.
- **Zed:** wire [editors/zed/](../../editors/zed/) to launch `kit lsp` so Zed gets diagnostics,
  hover, completion, go-to-definition, and formatting from the same server.

---

## 6. Phase 4 — Agent-Capable Debugger (`kit debug`)

Normal native debuggers (`gdb`/`lldb`) are poorly suited to Kit (they do not understand the moving
GC, unboxed optionals, or the `rdx` error channel) and poorly suited to AI coding agents (stateful
interactive TTY sessions with noisy output).

### 6.1 Prerequisites & runtime engine

- **Depends on Roadmap Wave 1 #2:** source positions in IR & `.kimg` ([ir-v2.md P6](ir-v2.md#phases)),
  extended with a compact local-variable name/type debug table per function.
- **Debug-mode execution:** baseline JIT with debug hooks at line/safepoint boundaries (sharing
  safepoint infrastructure with Wave 3 #11 green threads) and optimizations disabled so every local
  variable slot stays live and inspectable across GC collections.
- **Kit-aware inspection:** pretty-prints Kit values natively (`String`, structs, `Array`/`List`/
  `Map`, `T?`, `error object`/`error class`, call frames with `.k` file:line) rather than raw heap
  addresses.

### 6.2 Dual frontends over one engine

1. **VS Code / Editor frontend (`kit debug --dap`):**
   - Standard Debug Adapter Protocol over stdio: line & function breakpoints, exception & error
     breakpoints, step in/over/out, stack frames, scopes/locals, watch expressions.
2. **Agent-native frontend (scriptable CLI / JSON session):**
   - Deterministic, non-TTY interface emitting compact structured JSON:
     - Break on `file:line`, function entry, uncaught exception, or **error-channel return**
       (`--break-on-error` — tailored to Kit's `E!T` model).
     - Bounded execution (`--max-steps`, breakpoint hit limits) so an agent can never hang on an
       infinite loop.
     - Single-command or JSON-RPC trace/snapshot dumping call stack + typed locals + expression
       evaluation at each stop.

---

## 7. Implementation Order & Open Decisions

### Dependency order

```text
Phase 0 (SourceText/Span + Trivia + stdin/flush + std/Json + Parser recovery)
  ├─▶ Phase 1 (kit fmt + syntax rewrites)
  └─▶ Phase 2 (kit version/check --json/test --json + AnalysisIndex + kit lsp v1 → v2 → v3)
        ├─▶ kit fmt --fix (shares sema fix engine with LSP v3)
        ├─▶ Phase 3a (kit doc + semantic search/modify CLI)
        └─▶ Phase 3b (VS Code extension polish + Zed LSP wiring)

Wave 1 #2 (IR/.kimg source positions) + Wave 3 #11 (safepoints)
  └─▶ Phase 4 (kit debug: DAP + agent JSON mode)
```

### Deferred / open decisions (intentionally light to revisit)

| Topic | Initial default | Easy to change later? |
|---|---|---|
| Indentation width in `kit fmt` | 4 spaces (100-col width) | Yes — single constant + one repo reformat |
| Doc-comment syntax | Isolated in one `Lexer.k` helper | Yes — minimal lexer & formatter tweak |
| Exact CLI verb names for `kit doc` / search / modify | TBD when Phase 3 starts | Yes — CLI dispatch layer only |
| VS Code Marketplace publish timing | Publish whenever v1 or v2 feels ready | Independent of architecture |
| REPL (`kit repl`) | Deferred (out of scope for now) | Can be added later if wanted |
