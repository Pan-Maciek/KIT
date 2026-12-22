#!/usr/bin/env python3
"""Land the current branch on main: rebase, run the related tests, fast-forward main.

  tools/land.py                  land the commits of this branch
  tools/land.py --dry-run        show the areas and suites of the changes and stop
  tools/land.py --test-only      rebase and test, but leave main alone
  tools/land.py --also SUITE     run another suite too (repeatable; see tools/land_suites.toml)
  tools/land.py --approved WHY   the user approved a change that needs it (such as a new bootstrap seed)

Run it in a worktree with a clean, committed branch; it never pushes. tools/land_suites.toml maps the
changed paths to suites. The full suite is not part of a landing. Tests that passed are not repeated when
the same change lands later, unless main has since changed one of the areas it touches.
"""

from __future__ import annotations

import argparse
import contextlib
import fcntl
import json
import os
import subprocess
import sys
import time
import tomllib
from pathlib import Path

MAIN = "main"
ROOT = Path(__file__).resolve().parent.parent
RACES_BEFORE_LOCKING = 3


class Stop(Exception):
    """A landing that cannot continue; the message says what to do."""


def git(*args: str, cwd: Path = ROOT) -> str:
    done = subprocess.run(["git", *args], cwd=cwd, capture_output=True, text=True)
    if done.returncode != 0:
        raise Stop(f"git {' '.join(args)} failed:\n{(done.stderr or done.stdout).strip()}")
    return done.stdout.strip()


def say(text: str) -> None:
    print(text, flush=True)


class Table:
    """tools/land_suites.toml."""

    def __init__(self) -> None:
        data = tomllib.loads((ROOT / "tools" / "land_suites.toml").read_text(encoding="utf-8"))
        self.build: list[str] = data["build"]
        self.test: list[str] = data["test"]
        self.default: list[str] = data["default"]
        self.needs_approval: list[str] = data.get("needs_approval", [])
        self.reminders: dict[str, str] = data.get("reminders", {})
        self.suites: dict[str, str] = data["suites"]
        self.areas: dict[str, dict[str, list[str]]] = data["area"]
        used = [(f"area {name}", suite) for name, area in self.areas.items() for suite in area["suites"]]
        for where, suite in used + [("default", suite) for suite in self.default]:
            self.require_suite(suite, where)

    def require_suite(self, suite: str, where: str) -> None:
        if suite not in self.suites:
            raise Stop(f"{where}: unknown suite '{suite}' (tools/land_suites.toml has: {', '.join(self.suites)})")

    def area_of(self, path: str) -> str:
        """The area with the longest prefix of `path`, or "other"."""
        found = [(len(p), name) for name, area in self.areas.items() for p in area["paths"] if path.startswith(p)]
        return max(found)[1] if found else "other"

    def areas_of(self, paths: list[str]) -> dict[str, list[str]]:
        areas: dict[str, list[str]] = {}
        for path in paths:
            areas.setdefault(self.area_of(path), []).append(path)
        return areas

    def suites_of(self, areas: dict[str, list[str]]) -> list[str]:
        wanted = {s for area in areas for s in (self.areas[area]["suites"] if area in self.areas else self.default)}
        return [suite for suite in self.suites if suite in wanted]


def changed(old: str, new: str) -> list[str]:
    # Without rename detection a moved file counts for both areas.
    return [p for p in git("diff", "--name-only", "--no-renames", "-z", old, new).split("\0") if p]


def state_dir() -> Path:
    common = Path(git("rev-parse", "--path-format=absolute", "--git-common-dir"))
    path = common / "kit-land"
    path.mkdir(exist_ok=True)
    return path


def patch_id() -> str:
    """Names the change itself, whatever it is based on."""
    diff = subprocess.run(["git", "diff", "--binary", f"{MAIN}...HEAD"], cwd=ROOT, capture_output=True, check=True)
    named = subprocess.run(["git", "patch-id", "--verbatim"], cwd=ROOT, input=diff.stdout, capture_output=True, check=True)
    return named.stdout.decode().split(" ")[0] or "empty"


def passed_before(table: Table, areas: dict[str, list[str]], suites: list[str]) -> bool:
    """Whether these suites passed for this change on a main that has the same content in its areas."""
    receipt = state_dir() / f"{patch_id()}.json"
    if not receipt.is_file():
        return False
    data = json.loads(receipt.read_text())
    if not set(suites) <= set(data["suites"]):
        return False
    known = subprocess.run(["git", "merge-base", "--is-ancestor", data["base"], MAIN], cwd=ROOT, capture_output=True)
    return known.returncode == 0 and not set(table.areas_of(changed(data["base"], MAIN))) & set(areas)


def rebase() -> None:
    if git("merge-base", MAIN, "HEAD") == git("rev-parse", MAIN):
        return
    say(f"rebasing onto {MAIN} ({git('log', '-1', '--format=%h %s', MAIN)})")
    if subprocess.run(["git", "rebase", "--quiet", MAIN], cwd=ROOT, capture_output=True).returncode == 0:
        return
    files = git("diff", "--name-only", "--diff-filter=U")
    git("rebase", "--abort")
    raise Stop(f"the rebase onto {MAIN} conflicts; the branch is unchanged. Run `git rebase {MAIN}`, resolve these "
               f"files and land again:\n{files}")


def jobs() -> str:
    script = ". tools/limits.sh; echo $JOBS"
    done = subprocess.run(["bash", "-c", script], cwd=ROOT, capture_output=True, text=True)
    return done.stdout.strip() or "4"


def check_docs() -> None:
    done = subprocess.run([sys.executable, "tools/check_docs.py"], cwd=ROOT, capture_output=True, text=True)
    if done.returncode != 0:
        raise Stop(f"tools/check_docs.py failed:\n{done.stderr.strip()}")


def run_tests(table: Table, suites: list[str]) -> None:
    start = time.monotonic()
    if subprocess.run(table.build, cwd=ROOT).returncode != 0:
        raise Stop("the build failed")
    built = time.monotonic()
    log = ROOT / "build" / "logs" / "land-test.log"
    log.parent.mkdir(parents=True, exist_ok=True)
    regex = "^(" + "|".join(table.suites[s] for s in suites) + ")$"
    with log.open("w") as out:
        done = subprocess.run([*table.test, "-j", jobs(), "-R", regex], cwd=ROOT, stdout=out, stderr=subprocess.STDOUT)
    say(f"build {built - start:.0f}s, tests {time.monotonic() - built:.0f}s: {', '.join(suites)}")
    if done.returncode != 0:
        lines = log.read_text(errors="replace").splitlines()
        summary = next((i for i, line in enumerate(lines) if "The following tests FAILED" in line), max(0, len(lines) - 30))
        raise Stop("\n".join(lines[summary:]) + f"\nlog: {log}")


@contextlib.contextmanager
def landing_lock(directory: Path):
    with (directory / "lock").open("w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        yield


def main_checkout() -> Path | None:
    """The worktree that has main checked out, if any."""
    for entry in git("worktree", "list", "--porcelain").split("\n\n"):
        lines = entry.splitlines()
        if f"branch refs/heads/{MAIN}" in lines:
            return Path(lines[0].removeprefix("worktree "))
    return None


def require_free_checkout(paths: list[str]) -> None:
    """Git refuses to move main over uncommitted edits to the files that change; they are someone's work."""
    checkout = main_checkout()
    if checkout is None:
        return
    edited = git("diff", "--name-only", "--no-renames", "-z", "HEAD", cwd=checkout).split("\0")
    new = git("ls-files", "--others", "--exclude-standard", "-z", cwd=checkout).split("\0")
    busy = sorted({*edited, *new} & set(paths))
    if busy:
        raise Stop(f"{checkout} has uncommitted changes to files of this landing: {', '.join(busy)}\n"
                   f"They belong to whoever works there. Land after they are committed; --test-only works meanwhile.")


def move_main() -> None:
    """Fast-forwards main to HEAD, in the worktree that has it checked out if there is one."""
    old, new = git("rev-parse", MAIN), git("rev-parse", "HEAD")
    checkout = main_checkout()
    if checkout is None:
        git("update-ref", "-m", "land", f"refs/heads/{MAIN}", new, old)
    else:
        git("merge", "--ff-only", "--quiet", new, cwd=checkout)


def require_landable() -> None:
    branch = git("branch", "--show-current")
    if branch == MAIN:
        raise Stop(f"this checkout is on {MAIN}; land from a worktree with its own branch")
    if not branch:
        raise Stop("HEAD is detached; create a branch first: git switch -c NAME")
    dirty = git("status", "--porcelain", "--untracked-files=no")
    if dirty:
        raise Stop(f"commit or discard these changes first:\n{dirty}")
    untracked = git("ls-files", "--others", "--exclude-standard")
    if untracked:
        # The build picks up new files by itself, so tests could pass only because of them.
        raise Stop(f"commit, move or ignore these untracked files first:\n{untracked}")
    if git("rev-list", "--count", f"{MAIN}..HEAD") == "0":
        raise Stop(f"nothing to land: {MAIN} has every commit of this branch")


def require_approval(table: Table, paths: list[str], approved: str | None) -> None:
    needing = [p for p in paths if p.startswith(tuple(table.needs_approval))] if table.needs_approval else []
    if needing and not approved:
        raise Stop(f"needs the user's approval: {', '.join(needing)}\nAfter they agree: tools/land.py --approved WHY")
    for prefix, text in table.reminders.items():
        if any(p.startswith(prefix) for p in paths) and not approved:
            say(f"note: {prefix} changed; {text}")


def land(options: argparse.Namespace) -> None:
    start = time.monotonic()
    require_landable()
    if not options.dry_run:
        rebase()
    directory = state_dir()

    def prepare() -> tuple[Table, dict[str, list[str]], list[str]]:
        # The table can change in a rebase, so it is read again.
        table = Table()
        paths = changed(git("merge-base", MAIN, "HEAD"), "HEAD")
        areas = table.areas_of(paths)
        for suite in options.also:
            table.require_suite(suite, "--also")
        return table, areas, [s for s in table.suites if s in {*table.suites_of(areas), *options.also}]

    table, areas, suites = prepare()
    for area, paths in areas.items():
        say(f"{area}: {len(paths)} file(s), such as {paths[0]}")
    say(f"suites: {', '.join(suites) or 'none'}")
    if options.dry_run:
        return
    changes = [p for paths in areas.values() for p in paths]
    require_approval(table, changes, options.approved)
    if not options.test_only:
        require_free_checkout(changes)

    def test() -> None:
        check_docs()
        if not suites:
            return
        if passed_before(table, areas, suites):
            say("tests: passed before for this change, and main has not changed its areas since")
            return
        # Read these first: another landing may move main during the tests.
        name, base = patch_id(), git("merge-base", MAIN, "HEAD")
        run_tests(table, suites)
        (directory / f"{name}.json").write_text(json.dumps({"base": base, "suites": suites}))

    for attempt in range(RACES_BEFORE_LOCKING + 1):
        # Tests run without the lock, so that landings do not wait for each other. After losing that
        # race a few times, keep the others out.
        last = attempt == RACES_BEFORE_LOCKING
        if not last:
            test()
            if options.test_only:
                say("result: ok (not landed)")
                return
        with landing_lock(directory):
            rebase()
            table, areas, suites = prepare()
            if last:
                test()
            elif suites and not passed_before(table, areas, suites):
                say(f"{MAIN} changed the same areas meanwhile; testing again")
                continue
            check_docs()
            count = git("rev-list", "--count", f"{MAIN}..HEAD")
            move_main()
        head = git("log", "-1", "--format=%h %s")
        entry = {"time": time.strftime("%Y-%m-%dT%H:%M:%S%z"), "commit": git("rev-parse", "HEAD"),
                 "branch": git("branch", "--show-current"), "areas": list(areas), "suites": suites,
                 "seconds": round(time.monotonic() - start), "approved": options.approved}
        with (directory / "log.jsonl").open("a") as out:
            out.write(json.dumps(entry) + "\n")
        say(f"result: ok, landed {count} commit(s) on {MAIN} in {entry['seconds']}s: {head}")
        return


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--dry-run", action="store_true", help="show the areas and suites and stop")
    parser.add_argument("--test-only", action="store_true", help="rebase and test, but leave main alone")
    parser.add_argument("--also", action="append", default=[], metavar="SUITE", help="run another suite too")
    parser.add_argument("--approved", metavar="WHY", help="the user approved a change that needs it")
    options = parser.parse_args()
    os.nice(10)
    try:
        land(options)
    except Stop as stop:
        print(stop, file=sys.stderr)
        print("result: FAILED, nothing landed", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
