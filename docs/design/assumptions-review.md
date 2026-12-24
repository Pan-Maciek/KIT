# Kit design review — which assumptions hold?

24 December 2026. Independent assessment of revision `0191e1d1` for maintainers deciding where to invest next.

## Executive judgment

**Kit's strongest idea is that a program can keep its precise meaning across several different representations.** A generic collection can share machine code with another collection while still distinguishing nullable elements at runtime. A library callback can propagate the caller's exact set of failures without requiring a second API for infallible calls. A trait property can compile to a field access while retaining its public abstraction. These are concrete reasons to design a language and runtime together.

The largest risk is that programmers have to understand the implementation to predict which abstractions compose. A helper that builds a tree in its caller's arena cannot simply become fallible. A map can distinguish two types at runtime yet lose a distinction the caller cares about on lookup. A storage optimization can change which compiler tiers are available. Each rule has a rationale. Their intersections are where Kit will earn or lose trust.

**My recommendation is to use developer tools as the first demanding application domain.** A formatter, parser, indexer and long-lived analysis process exercise different parts of the runtime on the same inputs. They give Kit a reason to care about both startup and steady-state throughput. The self-hosted compiler supplies a realistic workload today. Add an independent application with malformed input and a native dependency before generalizing from the compiler. This is a proposed research focus, not a claim about market demand.

For a language laboratory, implementing both sides of the compiler/runtime boundary is a strength. For a general-purpose platform, the same scope creates a maintenance obligation across platforms, library compatibility, debugging and deployment. I would keep the laboratory broad and make the first public support promise narrow.

### Evidence and limits

I read the [execution principles](design.md), [language reference](../language/reference.md), [roadmap](../roadmap.md), selected implementation paths and regression cases, then built a release compiler and measured its execution modes. The [existing comparison](language-runtime-comparison.md) covers individual languages in breadth. This review tests design assumptions across subsystem boundaries. External links document precedents, not a survey of adoption. The performance experiment compares Kit with itself. No exhaustive correctness, security or usability audit was performed.

Status matters. The roadmap calls scoped types and arenas a draft and live sessions a proposal. [Arena tests](../../tests/language/ArenaTest.kit), [JIT body state](../../jit/core/src/BodyState.kit) and [daemon integration checks](../../tests/tooling/daemon.sh) show working subsets. Full live sessions remain a separate ambition. For planning, give each design a short list of implemented guarantees, exclusions and executable examples.

## 1. What exact types buy the programmer

### A type test should work on an empty collection

Imagine a decoder receiving an empty list through `Any`. Can it safely treat the element type as non-null? Inspecting every element proves nothing. Kit can ask the instantiated type. An `ArrayList<String?>` matches `List<String?>` and fails the `List<String>` test. The reverse mismatch fails too. That second rule follows from invariance, even when a read-only use would be safe. Widening the outer reference to nullable leaves the object unchanged.

The [nullability contract](../language/nullability.md) and [bidirectional cast tests](../../tests/compiler/exact_nullability.cpp) make this unusually easy to explain. [Kotlin](https://kotlinlang.org/docs/generics.html#type-erasure) generally erases arguments, including nested arguments that an inline reified parameter alone cannot recover. [Dart](https://dart.dev/language/generics) already combines runtime generic information with [sound null safety](https://dart.dev/null-safety). The interesting decision in Kit is how strictly to preserve those distinctions while sharing code.

[.NET generics](https://learn.microsoft.com/en-us/dotnet/csharp/programming-guide/generics/generics-in-the-run-time) established the practicality of sharing code for reference instantiations and specializing for value types. [C# nullable references](https://learn.microsoft.com/en-us/dotnet/csharp/nullable-references) add static analysis without a distinct runtime reference type. Kit separates machine-code equivalence from semantic type identity. Its [sharing tests](../../tests/jit/sharing.cpp) compare outcomes with sharing disabled and enabled. Keep this differential test as a condition of every new sharing rule. Also count generated bodies and metadata bytes separately. Saving code can still leave an expensive type table.

### Exact identity does not establish initialization

A correctly typed array can still have unused storage. [ArrayList](../../std/kit/collection/List.kit) allocates spare capacity and clears removed entries with `defaultValue<T>()`. With a struct containing a required reference, the significant question is whether any read can observe a cleared field as a valid value. The roadmap identifies this audit. I found a proof obligation, not a demonstrated invalid read.

Keep checked reads until construction, native returns and collection storage each establish validity. Exercise growth, removal, copying and reuse with nested reference-bearing structs, collecting between operations. Test the live prefix for valid values and the unused tail for unintended retention. A successful cast cannot discharge either obligation.

### Absence has more states than a nullable result

[Map.get](../../std/kit/collection/Map.kit) returns `V?`. With `V = String?`, a missing key and a stored null both return null because optionality flattens. `containsKey` preserves the distinction through a second query. [Rust's HashMap](https://doc.rust-lang.org/std/collections/struct.HashMap.html#method.get) returns an outer option, so a present optional payload can represent a separate inner absence.

I built a small release-mode probe. The empty nullable list matched only the nullable element test. After inserting a null under one key in a `HashMap<String, String?>`, both that lookup and a missing lookup compared equal to null. Only the inserted key passed `containsKey`. This is the documented behavior and illustrates why exact types alone cannot repair a lossy API.

Keep the convenient lookup. Before excluding nullable values across the library, prototype a single-lookup API that distinguishes presence. Compare a configuration overlay where null explicitly clears a default against a frequency counter where absence simply means zero. The first exposes information loss. The second exposes ceremony. The right default should be judged on both.

## 2. The most revealing API is List.map

The [standard library](../../std/kit/collection/List.kit) expresses three independent promises in one signature.

```kotlin
fun <R, error E = {}> map(scoped transform: (T) -> E!R): E!List<R>
```

The transformation chooses the result type. Its expected failures pass through the collection operation. An empty error set removes the fallible wrapper. The callback cannot outlive this call. A programmer can replace a pure conversion with a parser and keep the same traversal API. This is a better demonstration of Kit than a syntax tour.

[Zig](https://ziglang.org/documentation/master/#Errors) provides error sets, widening and error unions. [Swift's typed throws proposal](https://github.com/swiftlang/swift-evolution/blob/main/proposals/0413-typed-throws.md) shows how a generic thrown type can become `Never` for an infallible function. Kit pairs structural error sets with payload-bearing error classes and a separate exception mechanism. The ability to carry precise failures through ordinary higher-order code is worth protecting.

**The cost appears at API boundaries.** Adding a new inferred error can break an exhaustive caller. `try?` deliberately discards the reason and can merge failure with a successful null. `try!` converts a checked failure into an exception. An empty error set says nothing about bounds faults, mutation or termination. For exported APIs, favor named, documented error sets and test a downstream caller when a set grows. Reserve lossy conversion for cases where a user would take exactly the same action.

A second question is cleanup. A native resource acquired before a fallible callback needs a release policy on success, error propagation and exception unwinding. The [roadmap](../roadmap.md) leaves general cleanup syntax open. Write one canonical resource-owning library example and verify exactly-once release on each exit before adding more ways to propagate failure. The example will clarify whether a library convention suffices.

## 3. Where memory control stops composing

Kit's [collector](../internals/memory.md) copies young objects and compacts old ones in stop-the-world collections. Parallel collection can shorten a pause while application work still stops. Inline structs and the inline byte storage of strings reduce indirection without introducing an explicit lifetime into every API. These are valuable defaults because the representation decision stays local.

Scoped classes go further. A frame can hold an object with identity. An arena can hold a linked graph and release it together. [Tofte and Talpin's 1997 work](https://ropas.snu.ac.kr/lib/dock/ToTa1997.pdf) explored inferred regions in the ML Kit implementation of Standard ML. [C# scoped references](https://learn.microsoft.com/en-us/dotnet/csharp/language-reference/statements/declarations#scoped-ref) constrain escape. Kit borrows both ideas selectively, with a managed heap for ordinary programs and an explicit fixed-capacity arena for bounded work.

### Try writing a fallible tree parser

1. Build nodes recursively. Kit can infer that the helper needs the caller's arena and check that linked nodes share a region.
2. Return an expected syntax error as well as a root. The [current rules](../language/reference.md#arenas) exclude fallible functions from taking the implicit caller arena. Generic and trait methods face a similar restriction. The straightforward combination of two useful features is unavailable.
3. Store token text in each node. Arena objects restrict managed references, so an input offset and an externally retained source buffer may be more appropriate. This moves a lifetime obligation into the parser's API.
4. Feed the parser unusually large input. A full arena panics. A syntax error and an exhausted memory budget now have different recovery paths.

I ran `build/release/kit check build/plain.kit` and `build/release/kit check build/tree.kit` on temporary probes using `scoped class Node(var next: Node?)`. The plain `fun parse(n: Int): Node` returning `Node(null)` passed. Changing the result to `Bad!Node`, adding an error branch and consuming the call with `try?` inside the arena produced “'Node' is scoped: it can only be the type of a parameter or a local”. That message obscures the working plain return case. A more useful diagnostic would identify the fallible return and explain the caller-arena restriction. Ordinary `try` inside an arena remains available.

This example identifies a design priority without presupposing new syntax. Compare a heap tree, an index-based representation and an arena tree on the same corpus. Include invalid input, deep nesting and capacity exhaustion. Record peak bytes, allocation volume, end-to-end time, diagnostic quality and the number of signatures changed by extracting a helper. If the arena design wins only on valid, bounded inputs, document that domain explicitly.

There is also a compiler interaction. The reference limits functions holding scoped structs or constructing frame-local scoped objects to baseline compilation. This restriction does not apply indiscriminately to every arena use. Measure generated tiers alongside allocation counts. A reduction in garbage can coincide with a loss of inlining. The [confinement verifier](../../compiler/image/verify/VerifyConfinement.kit) and [arena allocation checks](../../compiler/image/verify/VerifyFunction.kit) deserve negative tests whenever a new escape route is admitted.

## 4. A closed world is useful even with a JIT

Two kinds of information arrive at different times. The linker knows which classes could implement a method. Only a running program knows which receiver dominates at one busy call site. Kit can benefit from both. The important design question is which decisions require runtime evidence.

### A particularly good optimization needs no profile

Consider a trait with a read-only integer property. If every implementation uses the same backing-field offset, the loader and JIT can turn access through the trait into a direct load. The loader can even arrange fields to make the offsets agree. A computed getter invalidates that argument, so dispatch remains available. [Selector coloring](traits-and-composition.md) lets unrelated method slots reuse a table index where they cannot conflict on a receiver.

This gives final classes and stateless traits a practical payoff. It also makes performance sensitive to distant changes. Adding one implementation can alter code generated for existing callers. Show the reason for a lost direct access in a compiler report. Compare the same program with `KIT_UNIFORM=0` before extending layout heuristics. Count table bytes and retained methods as well as dispatch time.

The [linker's reachability analysis](../../compiler/image/TreeShake.kit) keeps overloads together and follows lazy initialization and trait calls. That conservatism is understandable. Reflection, plugins and metadata-driven frameworks would create additional roots. Require a concrete example and a retention rule for each before promising general discovery at runtime. A generated registry is a useful control case.

### A shared frame is a simplifying constraint with a price

The [register IR](../internals/ir.md) uses mutable, typed slots. The optimizing compiler can build single static assignment form internally, giving each computed value one definition for analysis. The serialized program stays close to the baseline execution model. [Shared frame layouts](../internals/jit.md) let a running loop enter optimized code and let failed speculative guards resume in less optimized code without translating the entire stack frame.

That simplicity has a cost. Values must be available where a fallback expects them. A slot known to contain a reference can keep a dead object alive. Type precision and liveness precision answer different questions. Measure stores around safepoints and retained bytes after a large temporary's last use before changing frame conventions. Test a guard failure immediately after an observable write to catch accidental replay.

### Self-hosting changes the engineering economics

The [Kit JIT](../internals/jit-porting.md) supplies baseline compilation inside its own VM. Higher runtime tiers still involve C++. Porting a backend exercises Kit's low-level facilities in production use within the project. It also creates multiple implementations of calling, root and error conventions. The [bootstrap test](../../tests/bootstrap.cmake) checks that successive compiler images agree byte for byte and exercises examples. A stable miscompilation could reproduce itself across generations.

Keep independent expected outcomes, cross-backend tests and hand-calculated cases for arithmetic, error returns and object layout. Use the C++ baseline as a differential reference while the port changes rapidly. Before retiring duplicate paths, require a corpus that compares results, errors and relevant side effects across tiers, including failures during optimization transitions.

## 5. Does runtime optimization pay for itself?

**The tests support optimizing hot code. They give a mixed answer about when to optimize it.** On the collection indexing loop, optimized precompilation used about half the CPU time of normal tiering. On the repeated-expression and adjacent-index workload (`ssa`), normal tiering used about 30% less than optimized precompilation. The compiler formatting workload showed little separation between the two optimized modes.

### Best process CPU time in milliseconds, lower is better

| Workload | Plain baseline | Optimized at build | Normal tiering |
|---|---:|---:|---:|
| sort | 374.1 | 214.1 | 233.2 |
| collatz | 669.8 | 404.8 | 366.4 |
| primes | 547.3 | 449.8 | 473.4 |
| binary_trees | 428.2 | 447.8 | 422.8 |
| collections | 712.0 | 190.5 | 377.7 |
| licm | 454.6 | 109.9 | 109.3 |
| ssa | 620.1 | 348.6 | 242.6 |
| strings | 315.8 | 216.3 | 216.5 |
| compiler_fmt | 2,055.5 | 1,756.3 | 1,705.5 |

I built revision `0191e1d1` on Linux x86-64, Intel Core i7-8700K, with `tools/build.sh release --target kit_exe`, then ran `python3 tools/bench.py --kit build/release/kit --runs 5 --json`. The [harness](../../tools/bench.py) interleaves modes in fixed order and takes the best of five fresh processes per mode, adding user and system CPU time. The first two modes raise promotion thresholds to one billion. The second enables `KIT_AOT_OPT=1` at build time. The third starts with the plain build and uses normal promotion. All 135 executions agreed within each workload on exit status and standard output. That check does not compare internal state or establish an independent correct answer.

The host was shared and other compilation was active during part of the run. Treat differences under 10% as unresolved and larger ones as hypotheses for replication. These minima exclude build cost and say little about variability, elapsed latency, peak memory or startup in isolation. No comparison here establishes why one optimizer won. The modes change both optimization strategy and timing.

### What would change the decision?

- [Collections](../../tests/benchmarks/collections.kit) repeatedly indexes a 256-element list. Repeat at several iteration counts and collect promotion times, generated code and residual checks. A gap that disappears with longer runs suggests warm-up. A persistent gap warrants inspecting generated loops.
- [Binary trees](../../examples/binary_trees.kit) barely separates the modes. Measure allocation and GC time before attributing the result to the collector. Compare equivalent tree representations while keeping the work observable.
- For `compiler_fmt`, separate startup, parsing, formatting and output. Compare a one-file invocation and a full project, then repeated edits against a resident process. Publish medians, tail latency, build time and image size on an idle host. A combined optimized-baseline-plus-tiering configuration would be an informative fourth arm.

Keep both execution paths for now. Raise the bar for another tier or speculative transformation by asking which real application gets faster after compilation time and memory are included.

## 6. Tooling may be Kit's best route to adoption

[Roslyn](https://learn.microsoft.com/en-us/dotnet/csharp/roslyn-sdk/compiler-api-model) established a strong precedent for exposing syntax and semantics to tools. Kit makes many of those operations available through one executable, with JSON for automation. A human can inspect a symbol, an editor can offer a rename and a script can preview the edit against the same language rules. This matters when an agent must explain what it changed and why.

The [daemon](../../compiler/daemon/Server.kit) validates inputs and forks commands from cached snapshots. This buys reuse and isolates mutations in a child process. It also brings platform dependence, snapshot memory and invalidation rules. The [test harness](../../tests/tooling/daemon.sh) compares direct and daemon answers, including failure behavior. Extend this principle to long edit sequences, dependency changes and interrupted writes. Measure the 95th percentile from edit to correct diagnostic, peak resident memory and stale answers. A fast stale answer should count as a failed request.

**One underused idea is explaining effects before optimizing with them.** The [effects analysis](../internals/effects.md) tracks possible writes, mutable reads, identity-visible allocations, external actions, traps and divergence. It treats unfamiliar operations conservatively. A read-only view can alias mutable storage, so its reads differ from immutable-array reads. A getter that writes is useful feedback even if no machine instruction changes.

Expose a short witness path from a query to the operation responsible. Distinguish an observed store from a conservative native-call assumption. The absence of identity-visible allocation is weaker than a promise of zero managed bytes. Keep those claims separate before using effects to certify a JIT helper or remove a call.

## 7. Where language development is heading

These are recurring design directions across the cited projects. They describe engineering choices, not popularity or forecasts of a single winning model.

| Direction and precedent | Where Kit fits | Pressure on the design |
|---|---|---|
| Move common failures into signatures. Dart makes non-null the default, Swift can type thrown errors and Zig composes error sets. | Exact generic nullability and error-polymorphic callbacks are unusually compatible. | Public error evolution, nullable success and resource cleanup need examples as good as the happy path. |
| Give managed code local control of allocation. C# limits reference escape, and region inference predates modern ownership syntax by decades. | A collected heap coexists with inline values, scoped identity and bulk lifetimes. | Keep ordinary code independent of region reasoning. Measure the cost of moving a helper across an API boundary. |
| Shift work out of startup. [OpenJDK's work on ahead-of-time loading and linking](https://cr.openjdk.org/~heidinga/leyden/JVMLS-2025.pdf) moves selected work earlier. [.NET Native AOT](https://learn.microsoft.com/en-us/dotnet/core/deploying/native-aot/) goes further and restricts dynamic loading and runtime code generation. | Kit can ship precompiled baseline code and still adapt at runtime. | A single executable says little about warm-up, executable-memory requirements or its platform dependencies. |
| Reuse compiler knowledge in editors and automation, as in Roslyn. | Queries, validated refactors and effect summaries offer a coherent command-line interface. | Version the machine-readable output and test compatibility with real clients. |
| Make sharing rules explicit in concurrent programs. [Swift's isolation model](https://docs.swift.org/swift-book/LanguageGuide/Concurrency.html) addresses access to mutable state across concurrency domains. | Kit's roadmap starts with green threads on one OS thread. Parallel GC workers solve a different problem. | Define suspension, cancellation, ownership of mutable captures and lifetime across suspension before promising parallel execution. |

A deployment caveat deserves emphasis. [Kit's executable format](../internals/image.md) bundles the runtime and program, while the usual Linux x86-64 build still depends on system libraries including glibc. The small collection probe above was 5,721,864 bytes and `ldd` showed libc, libm and the system loader. This is one artifact, not a minimum size. A command-line tool can be easy to copy between compatible hosts without being portable across CPUs or operating systems. Publish a tested host matrix and measure the smallest application alongside the full compiler. For library distribution, the roadmap's open lockfile and remote dependency work matters more to reproducible third-party builds than another optimizer pass.

## 8. Priorities and decisions to defer

| Order | Work to fund | Evidence that would justify moving on |
|---|---|---|
| 1. Protect value validity | Audit generic collection storage, construction and native returns. Keep exact type and code-sharing tests paired. | No invalid read or unintended retained reference in growth, removal, copying and collection tests across execution modes. |
| 2. Make features work together | Build the fallible parser and a resource-owning callback example. Record rejected helper extractions and cleanup paths. | A library author can explain failure, lifetime and cleanup without consulting the backend. Any prohibited case has a diagnostic that names the relevant restriction. |
| 3. Establish performance evidence | Run the compiler, an independent parser and a long-lived indexer on stable inputs. Separate build, cold execution, repeated work, memory and pauses. | A release comparison can identify which change helped which workload and its cost elsewhere. |
| 4. Test the distribution promise | Build on one supported host, run on another clean compatible host, consume a versioned library and repeat after an upgrade. | Documented dependencies, reproducible inputs and actionable compatibility diagnostics. |
| 5. Specify concurrency boundaries | Walk a suspended callback through cancellation, arena exit, native blocking and collection. | A written account of which references remain live, who owns cleanup and what may cross a task boundary. |

Defer a concurrent moving collector until pause distributions show a user-visible problem. Defer a general runtime plugin model until a real application cannot use explicit registration. Defer broader implicit lifetime inference until the tree-parser exercise shows which rules users can predict. These choices preserve room for experimentation without making every prototype a permanent compatibility commitment.

**The test of Kit's design is what happens when a small program changes.** Can a pure transformation become fallible, a local allocation become a helper, or a command become a persistent tool while preserving the programmer's understanding of types, cost and failure? Kit already handles the first transition well. The other two give the project a concrete research agenda.
