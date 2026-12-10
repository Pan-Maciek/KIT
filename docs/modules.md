# kit modules: goals and design direction

Status: **design only, nothing implemented.** Today `kitc` compiles every `.k` file it is given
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
- **Visibility:** `private` (file or class), `internal` (module), `public`. There must be a
  first-class way for tests to reach a module's internals (mechanism open).
- **Dependencies are resolved at build time**, never through a runtime search path. A missing or
  conflicting dependency is a build error, in `kit run` (dev mode) as well as `kit build`.
- **Reproducible builds:** the same inputs give the same program.
- **One version of a library per program.**
- **No cycles between modules.** Files and packages inside one module may reference each other
  freely (as today). This gives a build order, parallel and separate compilation, and a defined
  initialization order.
- **Manifest:** `kit.toml`. Dependencies come from **local paths only** for now.
- **Libraries ship as compiled IR bundles** (plus metadata, packaged as one file, jar-like) with
  the **source code packaged alongside** so a library can be inspected. The source is stripped
  when an application is built. Because IR v2 is high-level, generic and uses symbolic references,
  a library bundle keeps generics working, and layouts are computed at load/build time, so adding a
  private field does not break dependents.
- **Separate compilation:** each module exports an interface (its public signatures);
  dependents are recompiled only when the interface hash changes. This is also the key of the
  dev-mode IR cache ([design.md](design.md) §6).
- **Cross-module initialization order** of top-level `val`/`var` is defined (following the module
  dependency order); the exact rule is open.
- **std is an ordinary library**, plus a small implicit prelude.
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

## 3. Open

- Whether std's namespace is reserved (deferred; std will probably be renamed).
- How tests reach `internal` declarations.
- The `kit.toml` format, the bundle file format and its metadata.
- The exact cross-module initialization rule (eager in dependency order vs lazy).
- Whether a consumer may rename a dependency in `kit.toml` (the name used in `from`; runtime
  identity keeps the module's own name either way).
- Remote dependencies, version selection and lockfiles (after local paths).
