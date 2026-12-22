#!/usr/bin/env python3
"""tools/check_docs.py checks the Markdown files git knows: committed or staged, not untracked notes."""

import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[2] / "tools" / "check_docs.py"


def main() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp).resolve()
        (root / "tools").mkdir()
        (root / "compiler").mkdir()
        shutil.copy(SCRIPT, root / "tools")
        (root / "compiler" / "kit.toml").write_text("[module]\n")
        (root / "notes.md").write_text("[gone](missing.md)\n")

        def check() -> subprocess.CompletedProcess[str]:
            return subprocess.run([sys.executable, root / "tools" / "check_docs.py"], capture_output=True, text=True)

        def git(*args: str) -> None:
            subprocess.run(["git", *args], cwd=root, check=True, capture_output=True)

        assert "missing.md" in check().stderr, "outside git every file is checked"
        git("init")
        result = check()
        assert result.returncode == 0, f"an untracked file was checked:\n{result.stderr}"
        git("add", "notes.md")
        result = check()
        assert result.returncode == 1 and "missing.md" in result.stderr, "a staged file was not checked"
    print("check_docs: ok")


if __name__ == "__main__":
    main()
