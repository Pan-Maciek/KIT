# kit modules: goals and design direction

Status: module system shipped (packages, `kit.toml` projects, part images, `.klib` bundles, linking, tree
shaking, structured linking). Open items are under [Remaining](#7-remaining).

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
  compilation units (Go forbids them even between packages, which is where it hurts).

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
  freely. This gives a build order and parallel, separate compilation.
- **Tests** are top-level functions annotated `@Test`, checked with fluent, AssertJ-like
  assertions (`assertThat(x).isEqualTo(y)`) from a test library (see
  [reference.md](../language/reference.md#13-tests-kit-test)).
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
  (like Kotlin's per-file facade classes). A cyclic initialization (`val a = b` in one file,
  `val b = a` in another) throws a runtime exception; code never sees an uninitialized value.
- **Symbol names in textual KIR** follow ILAsm (C#'s IL assembler):
  `[module]package.path.Name::member`. `[module]` names the module (it may contain `-`), `.` only
  separates the package path from the declaration name, `::` separates a class from its members
  (methods, `init`, properties, enum entries). In a `.kir` file the module is declared once
  (`module metrics-core`) and unprefixed names mean that module. [Structured linking](#structured-linking)
  gives each declaration an explicit open signature in the image. `main`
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
kind = "library"                 # "library" (bundle) or "app" (has `main`)
sources = ["src"]                # default ["src"]
tests = ["test"]                 # default ["test"]; compiled into the module for testing only

[dependencies]
micrometer-core = { path = "../micrometer-core" }   # key must equal the dependency's own name
```

## 4. Library bundle (`.klib`, initial format, chosen by Claude; may change)

A bundle is a plain **zip archive**, like a jar, so any zip tool can list it or extract the
sources. kit's writer stores entries uncompressed (deflate can be added later); the reader accepts
stored entries only and rejects unsafe names, duplicates and checksum mismatches.

```
micrometer-prometheus-0.1.0.klib
├── META/module.toml     [bundle] format = 2; [module] name, version, kind;
│                        [dependencies] name = { version = "..." }
├── module.kimg          the module's compiled part (a part image, docs/internals/image.md), all of its
│                        declarations, referring to other modules by name
└── src/...              the module's sources (never the tests), paths relative to their
                         source directory
```

- `kit build <library project> -o X.klib` writes a bundle after checking that the module links
  with its dependencies. The writer is deterministic (fixed timestamps, sorted sources).
- A `[dependencies]` path may name a `.klib` file. Its module brings its precompiled part; dependents
  type-check against the bundled `src/` for now (see [Remaining](#7-remaining)).
- A bundle names its dependencies without paths; another module of the project must provide
  each one (the app lists it in its own `[dependencies]`), otherwise the build fails. Versions are
  recorded only.
- Building an app never copies `src/` entries into the executable (it contains only the image).

## 5. Shipped

- **Packages and imports** in kitc: `package`, `import a.b.C [as D]`, `import a.b.*`, package-qualified
  names (also in the IR), qualified names in code, and `internal` enforced by module. Std is in explicit
  `kit.*` packages.
- **Modules and projects:** a named module sees only itself, `std` and its dependencies; unknown
  dependencies and cycles are rejected. `kit run` / `kit check` / `kit build` accept a `kit.toml` project
  and follow `path` dependencies transitively. `--with-tests` compiles the root module's tests into it, so
  they see its `internal` declarations. Example projects: `tests/data/projects/`.
- **Names in the IR:** `[module]pkg.Name::member`; `entry` names a module-qualified `main`;
  `kit run --entry pkg.f` also finds `[mod]pkg.f`.
- **Lazy initializers:** each global names its own initializer; the runtime runs it on first access and
  reports cycles. kitc no longer emits one eager `__kit_init`. The name stays reserved in sema, and tree
  shaking keeps a `__kit_init` if a module has one.
- **Separate compilation:** `kitc --emit-module NAME` lowers one module into a part image (generics stay
  generic, so parts never duplicate instantiations). The linker merges parts by name and rejects
  duplicates. Projects compile std once into a part (embedded in `kit`), then each module with its
  dependencies' sources.
- **Bundles:** `.klib` written by `kit build` and read for `[dependencies]` paths; `module.kimg` is
  included (bundle format 2).
- **Self-hosting:** kitc compiles std and the compiler as separate parts, linked into `kitc.kimg`; the
  fixed-point bootstrap check builds every stage the same way.
- **Tree shaking (`kit build`):** after linking and verification, reachability follows direct calls,
  closures and global references across modules, including std. Live trait methods keep their overloads,
  defaults and implementations. Trait membership, `Any` methods and generated property accessors are kept.

### Structured linking

kitc chooses each overload once, from static types. The image identifies every declaration by module,
package, optional declaring type, name, generic arity and **declared** parameter types (excluding the
receiver), so the linker never reruns overload selection and the runtime never searches by name.
Overloads that differ only in parameter types share a source name; the image stores signatures, not
mangled names. The image stores module lines and metadata with one shared reference table; the linker
resolves references by name and signature, checks dependencies and visibility, and the verifier checks
the types the parts expect of each other. Open signatures identify generic parameters by
position, so a library can rename one without invalidating existing callers.

- **Dispatch slots** are assigned by the linker, not kitc. kitc records virtual declarations, overrides and
  interface entries; the linker gives overrides their base slot, new overloads new slots, and fills the
  entries a class inherits from the interface's default. Dispatch uses `call.iface` with the exact
  instantiated interface ([ir.md](../internals/ir.md) "Trait (interface) dispatch").
- **Exact bodies:** for a closed program `kit build` enumerates reachable instantiations and compiles each
  one. Instantiations that run identical code share a body, decided by comparing compiled code
  ([jit.md](../internals/jit.md#shared-generic-code)). Two unrelated overloads are never shared merely
  because both take references.
- Neither slot numbers nor body IDs are a `.klib` ABI. A consumer compiled against an older library keeps
  working after relinking as long as its contracts are compatible.
- Image layout: [image.md](../internals/image.md#structured-linking-metadata). Module and metadata
  semantics: [ir.md](../internals/ir.md) "Modules and metadata".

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

## 7. Remaining

- **Interface metadata from `module.kimg`.** Dependents still read dependency interfaces from `src/`.
  The image already has every declaration's signature and visibility; what is missing is the
  source-level type information kitc needs.
- **Interface hash and dev-mode IR cache.** An interface hash over the public declarations in
  `META/module.toml`, so a dependent is recompiled only when it changes ([design.md](design.md) §6).
- **`import ... from <module>`.** Not parsed yet; needed to resolve ambiguous names across modules
  (see §2).
- **DCE for types and overloads.** Tree shaking keeps all types, and dispatch reachability does not
  yet distinguish overloads.
