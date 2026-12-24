# Many agents, one repository

**Status:** partly built (2026-12-22). The landing command and its table exist; the background checker and recorded
related tests do not. [AGENTS.md](../../AGENTS.md) holds the rules in force. Directions the user chose are marked
**agreed**.

## Why

On 2026-12-22 `main` took 76 commits with no CI. Four tests broke there and other agents ran into them. `main`
moved twice while one change was landing, and each rebase cost a 2-3 minute rebuild. Of 18 worktrees, 8 were
400-600 commits behind with one or two commits that never landed. A full Debug run takes 4-5 minutes, so running it
for every landing would cost over six hours a day.

## The loop

1. **Start.** One agent, one task, one worktree, created from the last fully tested commit. Nobody edits in the main
   checkout. A short claim names the goal and the areas it will touch, so overlaps show early.
2. **Work.** Questions and refactorings go to a stable `kit` with the [daemon](live-sessions.md#slice-1-as-built).
   Run only the tests of the area being changed.
3. **Land** often, in small commits, with one command. It rebases, runs the related tests (target: under a minute)
   and moves `main` forward. If the new commits on `main` touch other areas, nothing is rerun. **The full suite is
   not part of landing (agreed).**
4. **Finish.** Remove the worktree and the claim. Work that has not landed after a few days is listed for the user to
   keep or drop.

## Kit tools first

**Agreed:** agents work through the `kit` tools and extend them when they fall short.

- **Use them.** `kit query` finds definitions, uses, callers and implementations, `kit refactor` makes checked edits
  across files, and `kit fmt --fix` applies safe fixes. Prefer them to text search and hand edits. The full list is in
  [AGENTS.md](../../AGENTS.md#tooling).
- **Extend them.** An agent that makes the same mechanical edit or search by hand for the third time should consider a
  new command, such as adding or removing a field, changing a function's parameters or moving a declaration.
- **Fix and improve them.** A tool that gives a wrong answer, an unclear error, too much output or too little is a
  problem to fix, not to work around silently. Fix it when the cause is clear and the change is small, with a
  regression test for a bug. Otherwise finish the task another way and report what was hard, with the exact command
  and output.
- **Keep it separate.** A new command or a tool fix lands on its own, with tests, so that other agents get it early. If a new command is
  too big for the task at hand, the agent describes the idea in its final report: what was repeated, how often, and
  what the command would do.

### The landing command

[tools/land.py](../../tools/land.py) does step 3. Tests run without a lock, so landings do not wait for each other;
only the final rebase and fast-forward are exclusive. A pass is recorded per change (its patch id) with the `main` it
ran on, and stays valid until `main` changes a file in one of the same areas. After losing the race three times, a
landing keeps the lock while it tests. `$(git rev-parse --git-common-dir)/kit-land/log.jsonl` records each landing
and how long it took.

**Agreed:** an agent may land by itself once its related tests pass, except for language changes, a new bootstrap
seed and breaking APIs, which need the user's approval. The command enforces this for `bootstrap/` only.

## Related tests

For now [tools/land_suites.toml](../../tools/land_suites.toml) maps folders to suites (`compiler/tooling/lsp/` to `tooling`, `src/jit/` to the JIT cases). A path without an
entry selects a broad default. Docs-only changes run only `tools/check_docs.py`. Recorded
[related tests](live-sessions.md#running-code) replace the table later.

## The background checker

One process runs the full Debug suite on the newest `main`, again and again. Commits that land during a run share the
next one. After a green run it marks that commit as the last fully tested one.

On a failure it reruns only the failing tests on the commits in between to find the one that broke them. Then:

- **Tell the author, and revert if it is not fixed within 15 minutes (agreed).** The author's session may have ended,
  so the notice goes to a shared status that the landing command shows to every agent. Anyone may take the fix,
  and says so there.
- Until then the failing tests are listed as known, so that nobody else investigates them. Other landings continue.
- If the revert conflicts with later commits, it stops and asks the user.
- A test that passes when repeated on the same commit is reported as flaky and causes no revert.

## Faster builds

A rebuild after a rebase takes longer than most related tests. Worktrees now share ccache results, including those
built with the precompiled header, as long as the header is built in a fresh build directory. (GCC includes an old
`.gch` when it rebuilds one, so after a change to `src/pch.h` each worktree misses once.) Next: the image tests
compile the whole compiler for each use, which is most of the CPU time of the unit suite.

## Fewer conflicts

`docs/changes.md` was touched 95 times in a week and `CMakeLists.txt` 65 times. Split the first by area, and move the
test lists out of the second.

## Order of work

1. The folder table and the landing command. **Done.**
2. The background checker.
3. Faster rebuilds.
4. Recorded related tests.

## Open questions

- Who starts the checker, and how much of the machine may it use while agents work?
- When do ASan and GC stress run, if not for a landing?
