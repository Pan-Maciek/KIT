# kit modules: goals and design direction

Status: M1–M4, M5 steps 1–8 and structured-linking L1–L4 implemented. Projects compile
separate parts and link declarations by name plus open signature, checking modules,
dependencies and visibility.

## 1. Lessons we take from other languages

- **Java before 9:** no unit of encapsulation above the package (everything `public` was public to
  the world), dependencies found at runtime on a flat classpath (first match wins, failures show up
  as `NoClassDefFoundError`), no version identity. JPMS fixed encapsulation 20 years later, at a
  high migration cost. Lesson: have the module from day one and resolve everything at build time.
- **C#:** the assembly is the one unit of deployment, `internal` visibility and version identity.
  Namespaces are open, but a type's runtime identity includes its assembly, so equal names from
  two assemblies never clash; source ambiguity is a compile error fixed with `extern alias`.
  kit copies this model.
- **Kotlin:** `internal` = module, `private` = file; `package` declarations not tied to directories.
- **Go / Rust:** reproducible builds, static linking of the whole program, no cycles between
  compilation units (Go forbids them even between packages, which is where it hurts). Rust's
  editions let the language evolve per crate.

## 2. Decided

- **Module** is the single unit of encapsulation, compilation and distribution. A program is a
  graph of modules; `internal` means "visible inside this module".
- **Visibility:** `private` (file or class), `internal` (module), `public`. A module's **tests
  are part of that module** and see its `internal` declarations; they are compiled with it for
  testing and never shipped in its bundle.
- **Dependencies are resolved at build time**, never through a runtime search path. A missing or
  conflicting dependency is a build error, in `kit run` (dev mode) as well as `kit build`.
- **Reproducible builds:** the same inputs give the same program.
- **One version of a library per program.**
- **No cycles between modules.** Files and packages inside one module may reference each other
  freely (as today). This gives a build order and parallel, separate compilation.
- **Tests** are top-level functions annotated `@Test`, checked with fluent, AssertJ-like
  assertions (`assertThat(x).isEqualTo(y)`) from a test library (decided 2026-12-11; see
  [language.md](../language/language.md#tests)).
- **Manifest:** `kit.toml` (format in §3). Dependencies come from **local paths only**; no
  remote dependencies for now.
- **No renaming of dependencies.** A dependency is always referred to by its own module name
  (in `kit.toml` and in `import ... from <module>`).
- **Versions** do not drive resolution yet (local paths only), but every module has a version
  that is recorded in its bundle, so version selection and lockfiles can be added later without
  changing the format. Two different modules with the same name in one program are a build error.
- **Libraries ship as compiled IR bundles** (plus metadata, packaged as one file, jar-like) with
  the **source code packaged alongside** so a library can be inspected. The source is stripped
  when an application is built. Because IR v2 is high-level, generic and uses symbolic references,
  a library bundle keeps generics working, and layouts are computed at load/build time, so adding a
  private field does not break dependents.
- **Separate compilation:** each module exports an interface (its public signatures);
  dependents are recompiled only when the interface hash changes. This is also the key of the
  dev-mode IR cache ([design.md](design.md) §6).
- **Top-level `val`/`var` are initialized lazily by the runtime, when first needed** (like Java's
  class initialization), not eagerly in a fixed order before `main`. The unit is **one source
  file**: the first use of any of a file's top-level properties runs that file's initializer
  (like Kotlin's per-file facade classes). A cyclic initialization (`val a = b` in one file, `val b = a` in another) throws a runtime
  exception; code never sees an uninitialized value.
- **Symbol names in textual KIR** follow ILAsm (C#'s IL assembler):
  `[module]package.path.Name::member`. `[module]` names the module (it may contain `-`), `.` only
  separates the package path from the declaration name, `::` separates a class from its members
  (methods, `init`, properties, enum entries). In a `.kir` file the module is declared once
  (`module metrics-core`) and unprefixed names mean that module. Today's images store
  canonical strings including overload suffixes. [Structured linking](#structured-linking)
  replaces those strings with indexed declarations and explicit signatures. `main`
  keeps its plain name in source; in the IR it is `[app-module]main`, and the image records which
  module is the app.

  ```
  module demo-app
  fun main()
    %r = call [metrics-core]metrics.Registry::init[]()
    %s = call [metrics-prometheus]metrics.prometheus.scrape[ref<[metrics-core]metrics.Registry>](%r)
  ```
- **Generic instantiations are not part of a library.** A library's IR holds only generic
  definitions; instantiations (`List<metrics.Counter>`) are made when the final program is built,
  or by the runtime/JIT, so two libraries can never ship clashing copies of one instantiation.
- **std is an ordinary library** split into packages (`kit.core`, `kit.collection`, `kit.text`,
  `kit.io`, `kit.json`, and `kit.test` for test builds). There is no implicit std prelude:
  every package is imported explicitly.
- **Entry point:** a top-level `main` keeps its plain name in any package (also in the IR).
- **Editions:** each module can choose its language version.

### Namespaces and identity

- Files declare a Kotlin/C#-style **`package a.b.c`**. Packages are **open**: any module may put
  declarations in any package, and several modules of one family can share a root
  (`micrometer.core` from `micrometer-core`, `micrometer.prometheus` from `micrometer-prometheus`).
  There is no namespace claiming.
- **Identity is `(module, package, name)`** for types. For functions this identifies an
  overload set; [structured linking](#structured-linking) identifies each declaration. Two modules
  that both define `json.Value` produce two distinct types that never clash at runtime. The image,
  reflection and serializers see the whole triple; the module part is the module's own name, and
  it is unique in a program because there is one version per library.
- **Ambiguity is a source error, resolved with a module qualifier.** Normally a file just writes
  `import micrometer.Registry`. Only when two imported modules both provide that name is it an
  error, and the file then names the module:

  ```kotlin
  import micrometer.Registry from micrometer-core
  ```

- **Import forms:** single names, `import a.b.*`, rename on import (`import a.b.Foo as Bar`),
  import a whole module (all its public packages, like Java's `import module`), and C#-style
  global imports so files are not cluttered with the same imports.

## 3. `kit.toml` (initial format, chosen by Claude; may change)

```toml
[module]
name = "micrometer-prometheus"   # module identity; unique in a program
version = "0.1.0"                # recorded in the bundle; not used for resolution yet
edition = "2026"                 # language edition of this module; default: the current one
kind = "library"                 # "library" (bundle) or "app" (has `main`)
sources = ["src"]                # default ["src"]
tests = ["test"]                 # default ["test"]; compiled into the module for testing only

[dependencies]
micrometer-core = { path = "../micrometer-core" }   # key must equal the dependency's own name
```

**Editions.** `"2026"` is current and `"2025"` the only older one; other values are
rejected. The edition is per module, so dependencies of both can be in one program.
In edition 2025, `Byte` and `toByte()` were signed: each use is an error that
[`kit refactor signed-bytes`](../language/reference.md#editions-and-the-signed-byte-migration)
fixes. A bundle always records its edition, and one without it counts as 2025.

## 4. Library bundle (`.klib`, initial format, chosen by Claude; may change)

A bundle is a plain **zip archive**, like a jar, so any zip tool can list it or extract the
sources. kit's writer stores entries uncompressed at first (no compression code needed); the
reader accepts stored entries, and deflate can be added later.

```
micrometer-prometheus-0.1.0.klib
├── META/module.toml     [bundle] format = 2; [module] name, version, edition, kind;
│                        [dependencies] name = { version = "..." }
├── module.kimg          the module's compiled part (a part image, docs/internals/image.md), all of its
│                        declarations, referring to other modules by name
└── src/...              the module's sources (never the tests), paths relative to their
                         source directory
```

Today (M5 step 4):

- `kit build <library project> -o X.klib` writes a bundle after checking that the module links
  with its dependencies. The writer is deterministic (fixed timestamps, sorted sources).
- A `[dependencies]` path may name a `.klib` file. Its module brings its precompiled part, and
  dependents type-check against the bundled sources (separate compilation still reads
  dependency interfaces from source, M5 step 3), so its declarations' visibility comes from there.
- A bundle names its dependencies without paths; another module of the project must provide
  each one (the app lists it in its own `[dependencies]`), otherwise the build fails. Versions are
  recorded only.
- Building an app never copies `src/` entries into the executable (it contains only the image).
- The reader accepts stored entries only and rejects unsafe names, duplicates and checksum
  mismatches.

Planned:

- Reading dependency interfaces from `module.kimg` instead of `src/` (the image has every
  declaration's signature but not yet visibility or the source-level types kitc needs).
- An interface hash over the public declarations in `META/module.toml`, so a dependent is
  recompiled only when that changes (the cache).

## 5. Implementation plan

Each step keeps the toolchain working; the compiler's own sources (the `compiler/` and `driver/` projects) only adopt new
syntax after a bootstrap seed that supports it has been promoted.

- **M1 — packages inside one compilation (done).** `package`, `import a.b.C [as D]`, `import a.b.*`
  in kitc; package-qualified top-level names (also in the IR); resolution order: explicit import,
  own package, star imports, root package (std is in explicit `kit.*` packages); `internal` parsed (enforced since M3). See
  [language.md](../language/language.md).
- **M2 — qualified names in code (done).** `a.b.Foo()` / `a.b.Foo` / `a.b.x = 1` / `a.b.E.Entry` as
  types and expressions, so a name can be used without importing it.
- **M3 — modules in the compiler (done).** kitc takes `--module NAME [--deps A,B] FILES...` groups
  (`--std` files are the module `std`; files before any `--module` form the implicit module `app`,
  which sees every module). A named module sees only itself, `std` and its dependencies; unknown
  dependencies and dependency cycles are rejected; `internal` declarations and members are
  usable only inside their module (its tests included). Still one compilation of all sources.
  Not yet: the same qualified name in two modules (rejected for now), and module identity in the
  IR and image; both come with M5's symbolic cross-module references.
- **M4 — `kit.toml` projects (done).** `kit run` / `kit check` / `kit build` accept a directory with a
  `kit.toml` (or the file itself): the manifest is read (§3; a small TOML subset in
  `driver/src/`), `path` dependencies are followed transitively, renamed dependencies, two
  different modules with one name and dependency cycles are rejected, and every module's `.kit`
  files (recursively, sorted) are compiled together with kitc's `--module` groups.
  `--with-tests` also compiles the root module's test directories into it (tests then see its
  `internal` declarations). Example projects: `tests/data/projects/`.
- **M5 step 1 — IR names (done).** IR identifiers `[module]pkg.Name::member`; kitc prefixes std
  and named modules and uses `::` for members; `entry NAME` in the IR and the image (v8) names a
  module-qualified `main`; `kit run --entry pkg.f` also finds `[mod]pkg.f`. Names are still one
  canonical string in memory (unambiguous by construction: `[...]` and `::` cannot occur inside a
  package or declaration name); splitting them into parts is left for later.
- **M5 step 2 — lazy initialization (done).** Globals name their initializer (`global x: T init F`,
  image v9); the runtime runs it on first access and reports cycles; the JIT waits until a
  function's globals are initialized. kitc emits one initializer per file and per enum class
  instead of one eager `__kit_init`.
- **M5 step 3 — separate compilation (done).** `kitc --emit-module NAME` type-checks every
  given module but lowers only NAME (all of its declarations are roots, so a library part is
  complete; generics stay generic in IR, so parts never duplicate instantiations). Projects
  compile std alone, then each module with the sources of its transitive dependencies, and
  `link_ir` merges the parts (duplicate names are `error: link: ...`; at most one `entry`).
  Dependency interfaces are still re-read from source; reading them from compiled output comes
  with the cache.
- **M5 step 4 — bundles (done).** `.klib` writing and reading (§4, `driver/src/Zip.kit`: stored entries);
  `kit build` of a library writes one; projects depend on bundles by path.
- **M5 step 5 — part images (done).** Separately compiled modules are kept as unlinked
  `Module`s (`parse_module` with `resolve = false`, or a part image with header flag 1) and
  merged by the linker (now `compiler/image/Linker.kit`), which rejects duplicate names and then links by name; bundles carry
  `module.kimg` (bundle format 2).
- **M5 step 6 — std as a module (done).** The kit build compiles std once into a part image
  (`build/std.kimg`, embedded in `kit`); every `.kit` program is compiled with `kitc --external
  std` (std is checked and drives reachability, but is not lowered) and linked with that part,
  projects link it too. With `KIT_KITC` the part is compiled once by that kitc instead, so the
  two always match. Linking needed: identical `extern fun` declarations from two
  hand-written parts are merged; a type parameter may share a class's name unless the generic refers to that class;
  generic methods are roots of a part.
- **M5 step 7 — kitc uses the std module (done).** The seed (promoted with `--emit-module` /
  `--external`) compiles std and the compiler as separate parts, linked into `kitc.kimg`
  (`cmake/build_kitc.cmake`); the fixed-point test (`tests/bootstrap.cmake`) and
  `tools/kitc-gen.sh` build every stage the same way, and `bootstrap/kitc.kir` is such a linked
  build.
- **M5 step 8 — executable tree shaking (done).** After linking and verification, `kit build`
  traces direct calls, closures and global references across modules, including std. A live
  global keeps its lazy initializer, which may reference other globals from the same file.
  A live trait method keeps its overloads, defaults and implementations. The linker retains
  trait membership for casts, `Any` methods for runtime dispatch and generated property
  accessors for field layout. It also keeps `__kit_init`, immortal initializers and struct
  equality/hash helpers. Libraries and debug images keep their alternate entry points.
- **M5 — next.** Pruning unused types and distinguishing overloads in dispatch reachability;
  the interface hash and the dev-mode cache; `import ... from <module>` for ambiguities across
  modules.

### Structured linking

**Done (P3.5, 2026-12-13–14).** Replaced the name-based contract between
[kitc](../../compiler/sema/Sema.kit) and the [linker](../../compiler/image/Linker.kit).
KIR keeps readable names without encoding overloads, generic arguments, dispatch
slots or compiler-generated declaration kinds in identifier strings.

#### L1. Identify declarations by their open signatures (done, 2026-12-13)

kitc chooses an [overload](../language/overloading.md) once, using static types. A reference
records the module, package, optional declaring type, original name, method generic
arity and **declared** parameter types, excluding the receiver. Include nested type
arguments and nullability. Identify class and method parameters by scope and ordinal,
not spelling. Check return type, bounds, visibility and calling convention as contracts,
not overload discriminators. This does not relax source-level duplicate checks.

Declarations keep their ordinary parameter lists. Canonical call sites print
`[parameter types]` even for a single overload, `[]` for zero parameters, `<...>`
for generic arguments and `(...)` for actual registers:

```text
; Declaration header
fun [std]StringBuilder::append(%this: ref<[std]StringBuilder>, %v: i32): ref<[std]StringBuilder>

; Example call sites
%s = call [std]stringOf[i32](%value)
call.iface [io]Writer::append[ref<String>](%writer, %text)
call.iface [io]Writer::flush[](%writer)
%item = call.iface [std]List<String>::get[i32](%list, %index)
```

Bind the open declaration **before** substitution. `Box<T>::put(T)` and
`Box<T>::put(i32)` are different declarations even on `Box<i32>`. An already bound
call must round-trip without ambiguity; a new ambiguous source call is still an error.
Likewise `forward<U>` calling `process<T>(T)` must not switch to `process(i32)` when
`U = i32`. Specify a scope-qualified spelling for open parameter slots in signature
brackets before switching the printer; never infer the overload from argument registers.

The image encoder, linker and verifier (Kit, under `compiler/image/` and `compiler/verify/`), the native
reader and kitc emission use this representation. Overload declarations
share their source name; calls, closure allocations, entry points, global initializers, struct
helpers and implementation references carry signatures. kitc preserves `Char` as IR `char` so
`Int`/`Char` overloads and arrays keep distinct identities. Declarations that differ only in
generic arity are conflicting overloads, so (name, signature) is enough to identify one.

#### L2. Make modules and references first-class in the image (done, 2026-12-13)

kitc writes a `module` line per part and `meta` / `native` lines on declarations
([ir.md](../internals/ir.md) "Modules and metadata"); [images](../internals/image.md#structured-linking-metadata)
store them, with one reference table shared by the call sites. The linker resolves
references by name and signature, rejects duplicate and missing declarations and modules,
checks dependencies and visibility, and remaps to program indices; the verifier then
checks the types the parts expect of each other. Generated kinds and owners are data (tuple
classes are deduplicated by kind, not by prefix), and a native binding is separate from the
declaration's name.

Module identity stays the `[module]` prefix of a name. Signatures are stored as canonical
strings, not type-table lists, and module versions are recorded but not checked. An
incompatible change of a member's type is found by the verifier, with its wording.

#### L3. Let the linker assign dispatch slots (done, 2026-12-13)

kitc records virtual declarations, overrides and interface implementation entries, not
slot numbers ([ir.md](../internals/ir.md) "Trait (interface) dispatch"). The linker validates each relationship
in the substituted declaring context, gives overrides their base slot and new overloads
new slots, and fills the interface entries a class leaves out from its superclass or the
interface's default. MethodTables of generic instantiations are still built lazily from
the linked tables.

- `call` binds a specific implementation, including a direct base call.
- `call.virt` bound a class declaration's slot. It was removed with class vtables (stage 2E-2); the
  opcode slot is retired and the image reader rejects it. Trait dispatch uses `call.iface`.
- `call.iface` binds an interface and slot. Dispatch uses the exact instantiated
  interface, including for default methods. For generic virtual methods keep method
  arguments separate from the receiver's declaring arguments (IR v2 D8).

Neither slot numbers nor dense body IDs are a `.klib` ABI. The linker never reruns
overload selection. The runtime never searches for an overload by name or by shape.

A generic class can implement one interface twice after substitution (`C<T> : I<T>, I<Int>`
with `T = Int`); instantiating it fails unless both entries dispatch alike.

#### L4. Hand exact implementations to the build and JIT (done, 2026-12-14)

For a closed program `kit build` enumerates the reachable instantiations
(`Vm::load_reachable`), builds their layouts and compiles each one. Which of them run the same
code is decided per method without profile data, by comparing what was compiled
([jit.md](../internals/jit.md#shared-generic-code)). A MethodTable slot selects an exact body ID;
only the code behind that ID is shared. Two unrelated `append` overloads are
not interchangeable merely because both accept references.

MethodTables are still built at run time, not prebaked into the image.

**Migration and exit tests:** stage the reader, linker and verifier before switching
kitc emission. Regenerate std, the bootstrap seed and embedded images; verify the
self-host fixed point. Retire mangled lookups in direct calls, overrides, entry points,
closures, global initializers and struct helpers. Test a previously compiled consumer
against a library that adds its first overload or reorders virtual declarations:
relinking must keep the old target without recompiling the consumer, provided its
contract remains compatible. Recompiling source may select a new overload. Also test
same-named types from different modules, renamed type parameters, generic signature
collisions after substitution, stale contracts and independent override dispatch.

## 6. To specify later

Recorded so they are not forgotten; none of these is decided.

- **std's namespace:** currently the `kit.*` packages (`kit.core`, `kit.collection`, `kit.text`,
  `kit.io`, `kit.json`, `kit.test`); `kit` is fine to reserve as the library namespace.
- **Remote dependencies, version selection, lockfiles** (versions are already recorded in bundles).
- **Global imports:** where they are declared (in source like C#'s `global using`, or in
  `kit.toml`) and whether they are per module.
- **Whole-module import syntax** (`import module micrometer-core`?) and how it interacts with
  packages split across modules.
- **Root package:** std declarations now live in `kit.*` packages and no longer leak into the
  root package; whether user code may stay in the root package, and whether root-package
  declarations stay visible from every file, is still deferred.
- **Importing members** (enum entries, nested declarations): `import a.Color.Red`.
- **Bundle details:** deflate support, signing/integrity hash, where bundles are found besides
  explicit paths, and what to do when two bundles record different versions of a dependency.
- **How `kit run file.kit` (no `kit.toml`) maps onto modules:** today an implicit module `app` that
  sees every module.
- **Test runner:** a basic `kit test` exists. Open: running dependencies' tests, parallel runs,
  setup/teardown, expected failures and richer assertions.
