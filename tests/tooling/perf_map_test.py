#!/usr/bin/env python3
"""KIT_PERF_MAP=1 names compiled code in /tmp/perf-<pid>.map, for precompiled code and code made in the run."""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

KIT = sys.argv[1]
PROGRAM = """fun spin(n: Int): Int = if (n == 0) 0 else 1 + spin(n - 1)
fun main() = println(spin(3))
"""

with tempfile.TemporaryDirectory() as work:
    source, program = Path(work) / "p.kit", Path(work) / "p"
    source.write_text(PROGRAM)
    subprocess.run([KIT, "build", str(source), "-o", str(program)], check=True)
    for command in ([str(program)], [KIT, "run", str(source)]):
        run = subprocess.Popen(command, stdout=subprocess.PIPE, env={**os.environ, "KIT_PERF_MAP": "1"})
        out = run.communicate()[0]
        listing = Path(f"/tmp/perf-{run.pid}.map")
        assert run.returncode == 0 and out == b"3\n", (command, run.returncode, out)
        entries = [line.split(" ", 2) for line in listing.read_text().splitlines()]
        listing.unlink()
        assert any(name.endswith("spin") for _, _, name in entries), (command, entries[:5])
        assert all(int(start, 16) and int(size, 16) for start, size, _ in entries), command
