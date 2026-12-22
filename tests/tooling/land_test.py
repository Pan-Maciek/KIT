#!/usr/bin/env python3
"""tools/land.py: land_test.py [CTEST_BUILD_DIR]. Lands in a throwaway repository whose build and tests are
shell commands; with a build directory, also checks that every suite of the real table selects tests."""

import json
import re
import shutil
import subprocess
import sys
import tempfile
import tomllib
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
TABLE = """
build = ["true"]
test = ["sh", "-c", 'echo "$@" >> ../runs; test ! -e broken', "test"]
default = ["all"]
needs_approval = ["seed/"]
[suites]
all = "all"
a = "a_.*"
b = "b_.*"
[area.a]
paths = ["a/"]
suites = ["a"]
[area.a_inner]
paths = ["a/inner/"]
suites = ["b"]
[area.b]
paths = ["b/"]
suites = ["b"]
[area.docs]
paths = ["docs/"]
suites = []
[area.seed]
paths = ["seed/"]
suites = ["a"]
"""


class Sandbox:
    def __init__(self, tmp: Path) -> None:
        self.main, self.work, self.runs = tmp / "main", tmp / "work", tmp / "runs"
        (self.main / "tools").mkdir(parents=True)
        shutil.copy(REPO / "tools" / "land.py", self.main / "tools")
        (self.main / "tools" / "check_docs.py").write_text("")
        (self.main / "tools" / "limits.sh").write_text("JOBS=1\n")
        (self.main / "tools" / "land_suites.toml").write_text(TABLE)
        (self.main / ".gitignore").write_text("build/\n")
        self.git(self.main, "init", "-b", "main")
        self.commit(self.main, "a/one")
        self.git(self.main, "worktree", "add", "-b", "work", str(self.work))

    def git(self, where: Path, *args: str) -> str:
        identity = ["-c", "user.name=test", "-c", "user.email=test@example.invalid", "-c", "commit.gpgsign=false"]
        return subprocess.run(["git", *identity, *args], cwd=where, check=True, capture_output=True, text=True).stdout.strip()

    def commit(self, where: Path, path: str, text: str = "x\n") -> None:
        (where / path).parent.mkdir(parents=True, exist_ok=True)
        (where / path).write_text(text)
        self.git(where, "add", "-A")
        self.git(where, "commit", "-m", path)

    def land(self, *args: str) -> tuple[int, str]:
        self.runs.write_text("")
        env = {"PATH": "/usr/bin:/bin:/usr/local/bin", "HOME": str(self.main.parent), "GIT_COMMITTER_NAME": "test",
               "GIT_COMMITTER_EMAIL": "test@example.invalid"}
        done = subprocess.run([sys.executable, "tools/land.py", *args], cwd=self.work, capture_output=True, text=True, env=env)
        return done.returncode, done.stdout + done.stderr

    def landed(self) -> bool:
        return self.git(self.main, "rev-parse", "main") == self.git(self.work, "rev-parse", "HEAD")


def check(sandbox: Sandbox) -> None:
    main, work = sandbox.main, sandbox.work

    code, out = sandbox.land()
    assert code == 1 and "nothing to land" in out, out

    (work / "a" / "new").write_text("x")
    code, out = sandbox.land()
    assert code == 1 and "untracked files first:\na/new" in out, out

    # The longest prefix decides, and a dry run runs nothing.
    sandbox.commit(work, "a/inner/x")
    code, out = sandbox.land("--dry-run")
    assert code == 0 and "a_inner: 1 file(s)" in out and "suites: a, b" in out and not sandbox.landed(), out
    assert sandbox.runs.read_text() == ""

    # Main moved elsewhere: the branch is rebased, and the main checkout gets the files.
    sandbox.commit(main, "b/other")
    code, out = sandbox.land()
    assert code == 0 and sandbox.landed() and (main / "a" / "inner" / "x").is_file(), out
    assert "^(a_.*|b_.*)$" in sandbox.runs.read_text()

    # Someone's uncommitted work in the main checkout is reported before the tests, and only if it overlaps.
    sandbox.commit(work, "a/one", "mine\n")
    (main / "a" / "one").write_text("theirs\n")
    code, out = sandbox.land()
    assert code == 1 and "files of this landing: a/one" in out and sandbox.runs.read_text() == "", out
    assert (main / "a" / "one").read_text() == "theirs\n"
    sandbox.git(work, "reset", "--hard", "main")
    sandbox.git(main, "checkout", "a/one")

    # A pass is reused after main changed other areas, but not after it changed the same one.
    sandbox.commit(work, "b/two")
    assert sandbox.land("--test-only")[0] == 0 and not sandbox.landed()
    sandbox.commit(main, "a/two")
    code, out = sandbox.land("--test-only")
    assert code == 0 and "passed before" in out and sandbox.runs.read_text() == "", out
    sandbox.commit(main, "b/three")
    code, out = sandbox.land()
    assert code == 0 and sandbox.landed() and "b_.*" in sandbox.runs.read_text(), out

    # Failing tests and conflicts leave both branches alone.
    sandbox.commit(work, "broken")
    code, out = sandbox.land()
    assert code == 1 and "nothing landed" in out and not sandbox.landed(), out
    assert "^(all)$" in sandbox.runs.read_text(), "a path without an area runs the default suites"
    sandbox.git(work, "reset", "--hard", "main")
    sandbox.commit(work, "a/one", "work\n")
    sandbox.commit(main, "a/one", "main\n")
    before = sandbox.git(work, "rev-parse", "HEAD")
    code, out = sandbox.land()
    assert code == 1 and "conflicts" in out and "\na/one" in out, out
    assert sandbox.git(work, "rev-parse", "HEAD") == before and sandbox.git(work, "status", "--porcelain") == ""
    sandbox.git(work, "reset", "--hard", "main")

    # Documentation needs no tests; a seed needs approval.
    sandbox.commit(work, "docs/x.md")
    code, out = sandbox.land()
    assert code == 0 and sandbox.landed() and sandbox.runs.read_text() == "", out
    sandbox.commit(work, "seed/x")
    code, out = sandbox.land()
    assert code == 1 and "approval: seed/x" in out and not sandbox.landed(), out
    code, out = sandbox.land("--approved", "asked")
    assert code == 0 and sandbox.landed(), out
    log = (main / ".git" / "kit-land" / "log.jsonl").read_text().splitlines()
    assert len(log) == 4 and json.loads(log[-1])["approved"] == "asked"

    code, out = subprocess.getstatusoutput(f"cd {main} && {sys.executable} tools/land.py")
    assert code == 1 and "this checkout is on main" in out, out


def check_table(build: str) -> None:
    table = tomllib.loads((REPO / "tools" / "land_suites.toml").read_text())
    listed = subprocess.run(["ctest", "--test-dir", build, "-N"], capture_output=True, text=True, check=True).stdout
    names = re.findall(r"^\s*Test\s+#\d+: (\S+)$", listed, re.MULTILINE)
    empty = [name for name, regex in table["suites"].items() if not any(re.fullmatch(regex, n) for n in names)]
    assert not empty, f"suites without tests: {empty}"
    gone = [path for area in table["area"].values() for path in area["paths"]
            if not any(REPO.glob(path.rstrip("/") + "*"))]
    assert not gone, f"areas name paths that do not exist: {gone}"


def main() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        check(Sandbox(Path(tmp).resolve()))
    if len(sys.argv) > 1:
        check_table(sys.argv[1])
    print("land: ok")


if __name__ == "__main__":
    main()
