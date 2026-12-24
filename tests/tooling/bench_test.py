#!/usr/bin/env python3
"""tools/bench.py, with a `kit` that is a shell script: what it times, and that a mode which prints
something else fails."""

import json
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]

# `kit build SOURCE -o EXE`: the program says its argument, or what $FAKE_OPT says if built optimized.
KIT = """#!/bin/sh
if [ -n "$KIT_AOT_OPT" ] && [ -n "$FAKE_OPT" ]; then say="$FAKE_OPT"; else say='$1'; fi
printf '#!/bin/sh\\necho %s\\n' "$say" > "$4"
chmod +x "$4"
"""


def bench(kit, *args, **env):
    return subprocess.run([sys.executable, str(REPO / "tools/bench.py"), "--kit", str(kit), "--runs", "2", *args],
                          capture_output=True, text=True, env={"PATH": "/usr/bin:/bin", **env})


with tempfile.TemporaryDirectory() as work:
    kit = Path(work) / "kit"
    kit.write_text(KIT)
    kit.chmod(0o755)

    done = bench(kit, "--json", "sort", "licm")
    assert done.returncode == 0, done.stderr
    results = json.loads(done.stdout)
    assert sorted(results) == ["licm", "sort"], results
    assert sorted(results["sort"]) == ["opt", "tier0", "tiers"], results

    done = bench(kit, "sort", FAKE_OPT="wrong")
    assert done.returncode == 1 and "opt: examples/sort.kit differs from tier0" in done.stderr, done.stderr

    done = bench(kit, "nothing")
    assert done.returncode == 2 and "no such benchmark" in done.stderr, done.stderr
