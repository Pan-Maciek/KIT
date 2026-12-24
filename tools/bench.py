#!/usr/bin/env python3
"""Time the JIT benchmarks as built executables: bench.py [NAME_FRAGMENT...] [--kit PATH] [--runs N] [--json].

Three modes, in CPU milliseconds (user + system), the best of --runs:
  tier0  the Kit JIT's plain code, nothing tiering up
  opt    built with KIT_AOT_OPT=1, nothing tiering up
  tiers  plain code, with the C++ JIT's higher tiers (the default run)
Every mode must print what tier0 prints and exit as it does; a difference fails the run.
Use a release build, and an otherwise idle machine: differences under 10% are noise."""

import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]

BENCHMARKS = [
    ("sort", "examples/sort.kit", ["20000"]),
    ("collatz", "examples/collatz.kit", ["1000000"]),
    ("primes", "examples/primes.kit", ["2000000"]),
    ("binary_trees", "examples/binary_trees.kit", ["16"]),
    ("collections", "tests/benchmarks/collections.kit", ["100000000"]),
    ("licm", "tests/benchmarks/licm.kit", ["200000000"]),
    ("ssa", "tests/benchmarks/ssa.kit", ["100000000"]),
    ("strings", "tests/benchmarks/strings.kit", ["100000", "0"]),
    # A large program with few hot loops: the compiler formats sources, which mostly are not formatted so.
    ("compiler_fmt", "compiler", ["fmt", "--check", *(str(REPO / d) for d in ("compiler", "jit", "std"))]),
]

NEVER = {"KIT_TIER_CALLS": "1000000000", "KIT_TIER_LOOPS": "1000000000"}
# name: (environment of the build, environment of the run)
MODES = {
    "tier0": ({}, NEVER),
    "opt": ({"KIT_AOT_OPT": "1"}, NEVER),
    "tiers": ({}, {}),
}
# Settings that would change what a mode measures.
CLEARED = ["KIT_AOT_OPT", "KIT_TIER_CALLS", "KIT_TIER_LOOPS", "KIT_T1_CALLS", "KIT_T1_LOOPS", "KIT_SSA",
           "KIT_GC_STRESS", "KIT_GC_VERIFY", "KIT_LOG"]


def environment(extra):
    env = {k: v for k, v in os.environ.items() if k not in CLEARED}
    env.update(extra)
    return env


def timed(command, env):
    """Run once: (CPU ms, exit status, stdout)."""
    with tempfile.TemporaryFile() as out:
        process = subprocess.Popen(command, env=env, stdout=out)
        _, status, usage = os.wait4(process.pid, 0)
        process.returncode = os.waitstatus_to_exitcode(status)
        out.seek(0)
        return (usage.ru_utime + usage.ru_stime) * 1000, process.returncode, out.read()


def measure(kit, source, args, runs, work):
    """CPU ms of each mode, or raise RuntimeError."""
    exes = {}
    for mode, (build_env, _) in MODES.items():
        exes[mode] = work / f"{Path(source).stem}-{mode}"
        built = subprocess.run([kit, "build", str(REPO / source), "-o", str(exes[mode])],
                               env=environment(build_env), capture_output=True, text=True)
        if built.returncode != 0:
            raise RuntimeError(f"{mode}: cannot build {source}:\n{built.stdout}{built.stderr}")
    best = {}
    expected = None
    # One run of each mode per round, so that a busy moment does not fall on one mode alone.
    for _ in range(runs):
        for mode, (_, run_env) in MODES.items():
            ms, code, output = timed([str(exes[mode]), *args], environment(run_env))
            if expected is None:
                expected = (code, output)
            elif (code, output) != expected:
                raise RuntimeError(f"{mode}: {source} differs from tier0: exit {code}, output {output!r}; "
                                   f"expected exit {expected[0]}, output {expected[1]!r}")
            best[mode] = min(ms, best.get(mode, ms))
    return best


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("names", nargs="*", help="run the benchmarks whose name contains one of these")
    parser.add_argument("--kit", default=str(REPO / "build/release/kit"))
    parser.add_argument("--runs", type=int, default=7)
    parser.add_argument("--json", action="store_true")
    options = parser.parse_args()

    chosen = [b for b in BENCHMARKS if not options.names or any(n in b[0] for n in options.names)]
    if not chosen:
        parser.error("no such benchmark; there are " + ", ".join(b[0] for b in BENCHMARKS))
    if not Path(options.kit).is_file():
        parser.error(f"no {options.kit}; build it with `make release`, or name one with --kit")
    if options.runs < 1:
        parser.error("--runs must be at least 1")

    results = {}
    failed = False
    if not options.json:
        print(f"{'CPU ms':<14}" + "".join(f"{m:>8}" for m in MODES) + f"{'opt/tiers':>11}")
    with tempfile.TemporaryDirectory() as work:
        for name, source, args in chosen:
            try:
                best = measure(options.kit, source, args, options.runs, Path(work))
            except RuntimeError as error:
                print(f"{name}: {error}", file=sys.stderr)
                failed = True
                continue
            results[name] = best
            if not options.json:
                ratio = best["opt"] / max(best["tiers"], 0.001)
                print(f"{name:<14}" + "".join(f"{best[m]:>8.0f}" for m in MODES) + f"{ratio:>11.2f}", flush=True)
    if options.json:
        print(json.dumps(results, indent=2))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
