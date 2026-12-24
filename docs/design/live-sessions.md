# Live sessions: branches, experiments and training runs

**Status:** proposal from a brainstorm (2026-12-22). Only [slice 1](#slice-1-as-built) of the daemon is implemented. Directions the user chose are
marked **agreed**; everything else is a suggestion. Command names are illustrative.

## Goal

The compiler becomes a long-lived process that holds a program and lets a person or an agent explore it:
ask questions, try a change, run it, look inside, then keep or discard the result. The main use cases:

- **Review:** what does this change do? Show old and new behavior on the same input.
- **Understand:** build a realistic object and see what happens to it.
- **Bug hunt:** this output is wrong; find where the value went bad.
- **Compare:** try several versions, then compare tests, cost and diff.

Keeping a running program's state alive across edits (hot reload) is **not** a goal of the first version.

## Model

- **Experiment = branch (agreed).** A branch is a set of edits and scratch scripts on top of a parent branch.
  It sees the whole program, and branches can stack. It holds code, not live objects: a script reruns when
  code it uses changes.
- **Files are the storage, definitions are the working unit (agreed).** A branch holds changed copies of files,
  which keeps comments and formatting. Commands address definitions ("replace `User.rename`"). Text patches
  should work too. Git stays in charge of history.
- **Apply** writes changed definitions back to the files they came from. A new top-level declaration goes to the
  file being explored unless another is named. Scratch scripts are never written unless promoted to a test.
- **A branch may be partly broken (agreed).** Anything that does not reach broken code still runs. A call into a
  broken definition fails with its compile error. Apply lists what is left to fix.
- **Branches are saved on disk (agreed)**, so they survive a restart or a crash. Keep them out of git's view.
- **A branch stays on the version it started from until told to update (agreed).** Editing files or switching the
  git checkout never changes its results; the session only reports that the files have moved on. Updating merges
  the current code into the branch. Work outside a branch always sees the latest files.
- **Edits name their base.** An edit made against an older version is merged or rejected, never applied silently.
- **Replies state what is missing:** "8 passed, 4 not run because they do not compile".

## Running code

- **A closed world per version.** Each evaluation links an image and runs it in a fresh VM, so the
  [closed-world assumptions](design.md#1-what-the-jit-is-for) (dispatch colors, sole implementors, inlining, tree
  shaking) hold and the JIT does not change. `kit build` output is unaffected.
- **A separate process** runs user code, with time and memory limits and real cancellation. A crash or an
  infinite loop must not stop the session from answering.
- **Automatic when safe, ask otherwise (agreed).** Code without outside effects reruns on every edit, and its
  result is reused while its dependencies are unchanged. Printing is captured. Files, network and other native
  effects wait for the user, or for an explicit flag from an agent. The same rule applies to related tests.
- **Gap:** [effects](../internals/effects.md) has one `external` bit for I/O and every native call, so it cannot
  tell printing from deleting a file, or either from a harmless native. Natives need a declared category first.

- **Related tests come from recordings (agreed).** Each test run records which definitions it reached, and a
  change selects the tests that reached it. New tests, and tests without a recording, count as related until
  they have run once. The static call graph is only a fallback, since trait calls make it broad.

## Looking inside

- **Values (agreed):** each script line shows its result as an expandable tree; agents get JSON with bounded
  depth and size.
- **Probes and pauses (agreed):** a probe records an expression every time it runs (`total: 0, 15, 42`). A pause
  shows the locals and waits, optionally on a condition. Both could be code the compiler inserts into the
  branch, so neither needs a full debugger. Limits: locals are visible only in methods compiled with
  pause points, and an edit while paused restarts the script. A probe must copy what it records, with a limit.
- The general debugger is [`kit debug`](observability.md#6-agent-capable-debugger-kit-debug). Decide whether
  pauses share its engine or stay a separate, simpler mechanism.

## Comparing branches

Run one scenario on two branches and compare what it did, not only how long it took:

- **Counts:** allocations by type and function, calls per function, trait-call receiver types. These should be
  nearly identical between runs of one input, so a test could assert on them ("does not allocate").
- **JIT events:** inlining, deoptimization, tiers. These vary more, but help explain a time difference.
- **Time:** alternate the versions, each in its own process without probes. Report cold and warmed-up results
  with their uncertainty, or "no measurable difference". Run only on request.

Both micro benchmarks and whole scenarios matter. Counts and profiles should use the
[`.kprof`](observability.md#2-unified-profile-artifact-kprof--query-cli-kit-prof) format, not a second one.

## Training mode

**Agreed:** while training mode is on, every run records its profile automatically and the profiles are merged.
`kit build --pgo` uses the result to ship hot functions already optimized. The JIT stays: a wrong assumption
deoptimizes and relearns as it does today.

- Only runs marked as training shape a build. Tests and benchmarks exercise unrepresentative paths.
- Merging must stop one long run from drowning out the short ones.
- When a function changes, drop its stale data and keep the rest.
- Startup savings [measured small](../internals/jit-optimizations.md), so judge this by steady-state speed.

## Clients

One session, several clients, so a person can open an agent's branch and the reverse:

- a dedicated UI for people (**agreed**), with small edits only and "open in editor" for the rest;
- a CLI with `--json` for agents and other languages (**agreed**);
- scripts written in Kit against the program model (**agreed**).

## Evidence from Unison

On 2026-12-22 a Sonnet 5.6 agent worked through six use cases in Unison 2.0.2, which keeps code in a database.
This was one agent and one small program (about 35 definitions, 12 tests), so these are hints.

| Observed | Consequence here |
|---|---|
| After one function changed, 3 tests reran and 9 were cached | Track dependencies per definition |
| Three branches took 0.07 s; a merge conflict named one definition | Cheap branches, merge by definition |
| Checking one definition took about 0.2 s in a running session; a fresh process loading the whole file took 1.5 s | A long-lived session |
| An infinite loop froze the session and cancelling was ignored | Separate process with limits |
| "8 tests passing" did not mention 4 that could not run | Replies state what is missing |
| Loading an old file offered to undo a rename, without a warning | Edits name their base |
| Comments were lost on update | Files are the storage |
| Crashes had no useful location; branch diffs showed only names | Source positions; diffs with bodies |

## Main risk: speed

On a release build, `kit run` of hello world takes about 0.7 s and `kit check compiler` about 7.5 s. A session
feels live only if a small edit is rechecked in roughly 100 ms. **Before building anything, measure where that
time goes and what incremental checking needs.** The [typed tree](typed-tree.md) is a prerequisite for
reusing checker results, since results stored on a mutable syntax tree are hard to share between branches.

## Order of work

**Start small (agreed):** a daemon with simple incremental compilation that ordinary `kit` commands talk to.
Branches, scripts, probes and the UI come after it. The aim is a faster everyday loop. Suggested slices:

1. **Daemon.** `kit query`, `kit refactor` and `kit check` ask a running process, which keeps the checked program
   in memory. While no file has changed, the answer needs no parsing or checking. `LspWorkspace`
   ([Workspace.kit](../../compiler/tooling/lsp/Workspace.kit)) already caches one snapshot per project; the daemon could
   share it. `std` has no socket API yet, so the connection needs a native.
2. **Related tests (agreed to come before finer incremental checking).** Record which functions each test
   reaches and run only the tests a change can affect. Test runs take minutes, while the compiler compiles
   itself in seconds, so this saves the most. A change to a central function will still select many tests.
3. **Reuse unchanged files.** Today an edit drops the project's snapshot and rebuilds all of it, `std`
   included. Keep the parsed files, and the checked `std` and dependency modules.
4. **Recheck only what changed.** An edit inside a body rechecks that body. A changed signature also rechecks
   its users.

A command must give the same answer with and without the daemon, and falls back to running without one.

**One daemon process per worktree (agreed).** Kit has no threads, so a shared daemon would make agents in
different worktrees wait for each other. A daemon serves one project root and only the exact `kit` binary that
started it. It exits when idle, when its worktree disappears or when that binary is replaced. A cap on running
daemons bounds memory. An on-disk cache keyed by file content could share work between worktrees later.

**Working on the compiler itself.** The `kit` that answers questions and the `kit` being changed are different
programs. An already built, stable `kit` can check and query the edited compiler sources without a restart,
because `compiler/` must already compile with an older `kit` (the bootstrap seed). Only running the new compiler
needs a build. So a daemon should use a stable binary, not the `build/kit` that every build replaces, and tests
of a new compiler must never use a daemon.

**Refactoring tools grow from use (agreed).** An agent that keeps repeating a mechanical edit should consider making
it a `kit refactor` command. Such a command makes the mechanical edits and lists the places that need a
decision. For example, adding a field updates every construction with a given value; removing one drops its
arguments, but reports remaining reads and arguments with side effects.

Later, in a suggested order: branches over the CLI; scripts with live values and a first simple UI; automatic
reruns, after native effect categories; probes, then pauses; counts, branch comparison and benchmarks;
training mode and `kit build --pgo`.

### Slice 1, as built

Opt-in with `KIT_DAEMON=1` ([compiler/daemon](../../compiler/daemon/)). How it differs from the plan above:

- **A child per command.** The daemon `fork`s after verifying the inputs; the child runs the ordinary command
  code on the snapshot it inherits, with stdout and stderr captured. Commands run in parallel and cannot change
  the cache, and a crash is retried by the client without the daemon.
- **The daemon writes nothing.** A refactoring returns its planned edits and the client writes them.
- **`LspWorkspace` is not shared.** Its cache is invalidated by editor events, not by content, and is keyed by
  URI; command output shows paths relative to the caller's directory.
- **`kit check` keeps outcomes, not programs.** It compiles differently from the query snapshot (bundled std,
  lowering, linking), so only its last answers are reused; the first one costs a full check.
- **Every request reads every input** (manifests, sources, std) and compares 64-bit hashes; `mtime` is not used.
- **Out of the daemon:** loose `.kit` files without a project, `kit doc`, `fmt`, `build`, `run` and `test`.

Measured on a release build for `compiler/` (12 cores, wall time, 3 runs):

| Command | Direct | Cold daemon | Warm daemon |
|---|---|---|---|
| `kit query def` | 6.4–6.5 s | 6.7–7.5 s | 0.48–0.52 s |
| `kit check` | 7.7–8.0 s | 7.9–8.3 s | 0.33–0.35 s |

`kit version` alone takes 0.32–0.36 s, so starting the client process now dominates a warm command; verifying
the inputs takes 4–7 ms, and the forked query 0.12–0.14 s. The daemon held about 420 MB after loading the
compiler for queries, about 150 MB for `check` alone and 460 MB for both. The same measurements on a swapping
machine were two to three times slower.

For slices 3 and 4: the snapshot is rebuilt whole, `std` included, on any change.

## Open questions

- What is the unit of incremental checking: a file, a declaration or a body? How do generic instantiations and
  inferred effects take part?
- Where are saved branches kept, and when is an old one offered for cleanup?
- How does a script reach `private` members of the class it explores?
- What does a stacked branch do when its parent is updated, applied or discarded?
- Should ordinary session runs record cheap counts, given the cost and the rule that profiling is
  [free when off](observability.md#1-principles)?
- Later: can state survive an edit? Swapping code between evaluations is feasible, but objects whose class
  changed need migration.
