# kit modules: goals and design direction

Status: **design; steps M1–M4 implemented (packages, imports, qualified names, modules with `internal` and dependency visibility, `kit.toml` projects; everything still compiled as one program).** Today `kitc` compiles every `.k` file it is given
(plus `--std` files) into one flat module with a single global namespace; the only access control
is file-`private`. This document records what the user decided (2026-12-10) for sharing code
between programs. Anything not listed as decided is open.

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
  [language.md](language.md#tests)).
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
- **Symbol names in the IR and image** follow ILAsm (C#'s IL assembler):
  `[module]package.path.Name::member`. `[module]` names the module (it may contain `-`), `.` only
  separates the package path from the declaration name, `::` separates a class from its members
  (methods, `init`, properties, enum entries). In a `.kir` file the module is declared once
  (`module metrics-core`) and unprefixed names mean that module. In memory and in images a name
  is meant to be stored as (module, qualified name, member); today it is one canonical string,
  which is equivalent because `[...]` and `::` cannot occur inside the other parts; kitc, the IR verifier and
  the linker reject a second definition of the same name, so duplicates cannot exist. `main`
  keeps its plain name in source; in the IR it is `[app-module]main`, and the image records which
  module is the app.

  ```
  module demo-app
  fun main()
    %r = call [metrics-core]metrics.Registry::init()
    %s = call [metrics-prometheus]metrics.prometheus.scrape(%r)
  ```
- **Generic instantiations are not part of a library.** A library's IR holds only generic
  definitions; instantiations (`List<metrics.Counter>`) are made when the final program is built,
  or by the runtime/JIT, so two libraries can never ship clashing copies of one instantiation.
- **std is an ordinary library**, plus a small implicit prelude.
- **Entry point:** a top-level `main` keeps its plain name in any package (also in the IR).
- **Editions:** each module can choose its language version.

### Namespaces and identity

- Files declare a Kotlin/C#-style **`package a.b.c`**. Packages are **open**: any module may put
  declarations in any package, and several modules of one family can share a root
  (`micrometer.core` from `micrometer-core`, `micrometer.prometheus` from `micrometer-prometheus`).
  There is no namespace claiming.
- **Identity is `(module, package, name)`** for types and functions, as in the CLR. Two modules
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
edition = "2026"                 # language edition of this module
kind = "library"                 # "library" (bundle) or "app" (has `main`)
sources = ["src"]                # default ["src"]
tests = ["test"]                 # default ["test"]; compiled into the module for testing only

[dependencies]
micrometer-core = { path = "../micrometer-core" }   # key must equal the dependency's own name
```

## 4. Library bundle (`.klib`, initial format, chosen by Claude; may change)

A bundle is a plain **zip archive**, like a jar, so any zip tool can list it or extract the
sources. kit's writer stores entries uncompressed at first (no compression code needed); the
reader accepts stored entries, and deflate can be added later.

```
micrometer-prometheus-0.1.0.klib
├── META/module.toml     [bundle] format = 2; [module] name, version, edition, kind;
│                        [dependencies] name = { version = "..." }
├── module.kimg          the module's compiled part (a part image, docs/image.md), all of its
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

Each step keeps the toolchain working; the compiler's own sources (`compiler/*.k`) only adopt new
syntax after a bootstrap seed that supports it has been promoted.

- **M1 — packages inside one compilation (done).** `package`, `import a.b.C [as D]`, `import a.b.*`
  in kitc; package-qualified top-level names (also in the IR); resolution order: explicit import,
  own package, star imports, root package; `internal` parsed (enforced since M3). See
  [language.md](language.md).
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
  different modules with one name and dependency cycles are rejected, and every module's `.k`
  files (recursively, sorted) are compiled together with kitc's `--module` groups.
  `--with-tests` also compiles the root module's test directories into it (tests then see its
  `internal` declarations). Example projects: `tests/data/projects/`.
- **M5 step 1 — IR names (done).** IR identifiers `[module]pkg.Name::member`; kitc prefixes std
  and named modules and uses `::` for members; `entry NAME` in the IR and the image (v8) names a
  module-qualified `main`; `kit run --entry pkg.f` also finds `[mod]pkg.f`. Names are still one
  canonical string in memory (unambiguous by construction: `[...]` and `::` cannot occur inside a
  package or declaration name); splitting them into parts is left for later.
- **M5 step 2 — lazy initialization (done).** Globals name their initializer (`global x: T init F`,
  image v9); the interpreter runs it on first access and reports cycles; the JIT waits until a
  function's globals are initialized. kitc emits one initializer per file and per enum class
  instead of one eager `__kit_init`.
- **M5 step 3 — separate compilation (done).** `kitc --emit-module NAME` type-checks every
  given module but lowers only NAME (all of its declarations are roots, so a library part is
  complete; generics stay generic in IR, so parts never duplicate instantiations). Projects
  compile std alone, then each module with the sources of its transitive dependencies, and
  `link_ir` merges the parts (duplicate names are `error: link: ...`; at most one `entry`).
  Dependency interfaces are still re-read from source; reading them from compiled output comes
  with the cache.
- **M5 step 4 — bundles (done).** `.klib` writing and reading (§4, `driver/src/Zip.k`: stored entries);
  `kit build` of a library writes one; projects depend on bundles by path.
- **M5 step 5 — part images (done).** Separately compiled modules are kept as unlinked
  `Module`s (`parse_module` with `resolve = false`, or a part image with header flag 1) and
  merged by `link_modules`, which rejects duplicate names and then links by name; bundles carry
  `module.kimg` (bundle format 2).
- **M5 step 6 — std as a module (done).** The kit build compiles std once into a part image
  (`build/std.kimg`, embedded in `kit`); every `.k` program is compiled with `kitc --external
  std` (std is checked and drives reachability, but is not lowered) and linked with that part,
  projects link it too. With `KIT_KITC` the part is compiled once by that kitc instead, so the
  two always match. Linking needed: identical `extern fun` declarations from two parts are
  merged; a type parameter may share a class's name unless the generic refers to that class;
  generic methods are roots of a part.
- **M5 step 7 — kitc uses the std module (done).** The seed (promoted with `--emit-module` /
  `--external`) compiles std and the compiler as separate parts, linked into `kitc.kimg`
  (`cmake/build_kitc.cmake`); the fixed-point test (`tests/bootstrap.cmake`) and
  `tools/kitc-gen.sh` build every stage the same way, and `bootstrap/kitc.kir` is such a linked
  build.
- **M5 — next.** Link-time removal of unused code (std is now linked whole);
  the interface hash and the dev-mode cache; `import ... from <module>` for ambiguities across
  modules.

## 6. To specify later

Recorded so they are not forgotten; none of these is decided.

- **std's namespace:** reserved or not (deferred; std will probably be renamed).
- **Remote dependencies, version selection, lockfiles** (versions are already recorded in bundles).
- **Global imports:** where they are declared (in source like C#'s `global using`, or in
  `kit.toml`) and whether they are per module.
- **Whole-module import syntax** (`import module micrometer-core`?) and how it interacts with
  packages split across modules.
- **Root package:** whether user code may stay in the root package once std moves to a package,
  and whether root-package declarations stay visible from every file.
- **Importing members** (enum entries, nested declarations): `import a.Color.Red`.
- **Visibility in the IR/image:** how `private`/`internal` are recorded so a linker can reject
  illegal cross-module references in hand-written or stale IR.
- **Bundle details:** deflate support, signing/integrity hash, where bundles are found besides
  explicit paths, and what to do when two bundles record different versions of a dependency.
- **How `kit run file.k` (no `kit.toml`) maps onto modules:** today an implicit module `app` that
  sees every module.
- **Test runner:** a basic `kit test` exists. Open: running dependencies' tests, parallel runs,
  setup/teardown, expected failures and richer assertions.
