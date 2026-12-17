"""Command-line interface for the iteration harness."""

from __future__ import annotations

import argparse
import json
import sys
import time
from pathlib import Path

from .common import repo_root
from .compiler import (
    archive_compiler,
    cache_stats,
    list_receipts,
    prune_blobs,
    restore_compiler,
    verified_receipt,
)
from .hashing import build_config_hash, compiler_build_key, compiler_sources_hash, repo_snapshot_hash
from .history import expected_map, expected_ms, format_ms, record_run, report
from .kit import kit_command, run_timed


def _print_report(rows: list[dict], *, as_json: bool, show_regressions: bool = True) -> None:
    if as_json:
        print(json.dumps(rows, indent=2, sort_keys=True))
        return
    if not rows:
        print("no timing history yet")
        return
    print(f"{'kind':8} {'name':52} {'runs':>5} {'last':>8} {'median':>8} {'p90':>8} {'expected':>8}  status")
    for r in rows:
        name = r["name"] if len(r["name"]) <= 52 else r["name"][:49] + "..."
        flag = "  SLOWER!" if r["regression"] else ""
        st = r["last_status"]
        if r["last_cached"]:
            st += " (cached)"
        exp = r["expected_ms"]
        print(
            f"{r['kind']:8} {name:52} {r['ok_runs']:>5} {format_ms(r['last_ms']):>8} "
            f"{format_ms(r['median_ms']):>8} {format_ms(r['p90_ms']):>8} {format_ms(exp):>8}  {st}{flag}"
        )


def _cmd_kit_cli(argv: list[str]) -> int:
    # Small manual parser so kit's own flags are passed through untouched.
    use_cache = True
    name = None
    kit_exe = None
    build_dir = None
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--":
            i += 1
            break
        if a == "--no-cache":
            use_cache = False
            i += 1
        elif a == "--name" and i + 1 < len(argv):
            name = argv[i + 1]
            i += 2
        elif a == "--kit" and i + 1 < len(argv):
            kit_exe = argv[i + 1]
            i += 2
        elif a == "--build-dir" and i + 1 < len(argv):
            build_dir = argv[i + 1]
            i += 2
        else:
            break
    proc = kit_command(
        argv[i:],
        use_cache=use_cache,
        name=name,
        kit_exe=kit_exe,
        build_dir=build_dir,
    )
    sys.stdout.write(proc.stdout)
    sys.stderr.write(proc.stderr)
    return proc.returncode


def main(argv: list[str] | None = None) -> int:
    argv = list(sys.argv[1:] if argv is None else argv)
    if argv and argv[0] == "kit":
        return _cmd_kit_cli(argv[1:])
    parser = argparse.ArgumentParser(
        prog="iterate.py",
        description=__doc__.splitlines()[0],
        epilog="Also: tools/iterate.py kit [--no-cache] [--name NAME] [--build-dir DIR] run|build|check|test ... "
        "runs a kit command with timing and SHA-keyed caching.",
    )
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_rec = sub.add_parser("record", help="record one timing observation")
    p_rec.add_argument("--kind", required=True)
    p_rec.add_argument("--name", required=True)
    p_rec.add_argument("--duration-ms", type=int, required=True)
    p_rec.add_argument("--status", default="ok")
    p_rec.add_argument("--key", default="")
    p_rec.add_argument("--cached", action="store_true")
    p_rec.add_argument("--argv", default="")

    p_exp = sub.add_parser("expected", help="print the expected duration of a step")
    p_exp.add_argument("--kind")
    p_exp.add_argument("--name")
    p_exp.add_argument("--limit", type=int, default=10)
    p_exp.add_argument("--json", action="store_true")

    p_map = sub.add_parser("expected-map", help="print name<TAB>expected_ms for a kind")
    p_map.add_argument("--kind")
    p_map.add_argument("--limit", type=int, default=10)

    p_rep = sub.add_parser("report", help="show timing history and slowdowns")
    p_rep.add_argument("--kind")
    p_rep.add_argument("--prefix")
    p_rep.add_argument("--days", type=float, default=30.0)
    p_rep.add_argument("--limit", type=int, default=50)
    p_rep.add_argument("--min-ms", type=int, default=0)
    p_rep.add_argument("--json", action="store_true")

    p_run = sub.add_parser("run", help="run a command, record its time and print expected duration")
    p_run.add_argument("--kind", default="cmd")
    p_run.add_argument("--name")
    p_run.add_argument("--quiet", action="store_true")
    p_run.add_argument("cmdline", nargs=argparse.REMAINDER)

    p_stats = sub.add_parser("cache-stats", help="show cache sizes")
    p_stats.add_argument("--json", action="store_true")

    p_prune = sub.add_parser("prune", help="remove old cached results/blobs (keeps verified compilers)")
    p_prune.add_argument("--days", type=float, default=30.0)
    p_prune.add_argument("--json", action="store_true")

    p_ver = sub.add_parser("verified", help="show compiler verification receipts")
    p_ver.add_argument("--limit", type=int, default=20)
    p_ver.add_argument("--current", action="store_true")
    p_ver.add_argument("--build-dir")
    p_ver.add_argument("--json", action="store_true")

    p_arch = sub.add_parser("archive-compiler", help="archive the build's compiler binaries with a receipt")
    p_arch.add_argument("--build-dir", default="build")
    p_arch.add_argument("--kit")
    p_arch.add_argument("--kimg")
    p_arch.add_argument("--std")
    p_arch.add_argument("--rt")
    p_arch.add_argument("--commit")
    p_arch.add_argument("--meta", default="")
    p_arch.add_argument("--json", action="store_true")

    p_rest = sub.add_parser("restore-compiler", help="restore the verified compiler for these sources")
    p_rest.add_argument("--build-dir", default="build")
    p_rest.add_argument("--quiet", action="store_true")
    p_rest.add_argument("--dry-run", action="store_true")
    p_rest.add_argument("--json", action="store_true")

    p_sub = sub.add_parser("snapshot", help="print current source/config hashes")
    p_sub.add_argument("--build-dir", default="build")
    p_sub.add_argument("--json", action="store_true")

    args = parser.parse_args(argv)

    if args.cmd == "record":
        meta = {}
        if args.argv:
            meta["argv"] = args.argv
        record_run(
            args.kind,
            args.name,
            args.duration_ms,
            status=args.status,
            cache_key=args.key,
            cached=args.cached,
            meta=meta,
        )
        return 0
    if args.cmd == "expected":
        if args.name:
            ms = expected_ms(args.kind or "", args.name, limit=args.limit)
            if args.json:
                print(json.dumps({"kind": args.kind, "name": args.name, "expected_ms": ms}))
            elif ms is not None:
                print(format_ms(ms))
            return 0
        data = expected_map(args.kind, limit=args.limit)
        if args.json:
            print(json.dumps(data, indent=2, sort_keys=True))
        else:
            for n in sorted(data):
                print(f"{n}\t{data[n]}")
        return 0
    if args.cmd == "expected-map":
        data = expected_map(args.kind, limit=args.limit)
        for n in sorted(data):
            print(f"{n}\t{data[n]}")
        return 0
    if args.cmd == "report":
        rows = report(
            kind=args.kind,
            name_prefix=args.prefix,
            days=args.days,
            limit=args.limit,
            min_ms=args.min_ms,
        )
        _print_report(rows, as_json=args.json)
        return 0
    if args.cmd == "run":
        cmd = args.cmdline
        if cmd and cmd[0] == "--":
            cmd = cmd[1:]
        if not cmd:
            parser.error("run needs a command")
        proc = run_timed(cmd, kind=args.kind, name=args.name, print_time=not args.quiet)
        sys.stdout.write(proc.stdout)
        sys.stderr.write(proc.stderr)
        return proc.returncode
    if args.cmd == "cache-stats":
        data = cache_stats()
        if args.json:
            print(json.dumps(data, indent=2, sort_keys=True))
        else:
            print(f"state dir: {data['state_dir']}")
            print(f"timing runs: {data['runs']}, cache entries: {data['result_entries']}, receipts: {data['compiler_receipts']}")
            print(f"blobs: {data['blobs']} ({data['blob_bytes'] / (1024 * 1024):.1f} MiB)")
        return 0
    if args.cmd == "prune":
        data = prune_blobs(keep_days=args.days)
        if args.json:
            print(json.dumps(data, indent=2))
        else:
            print(f"removed {data['removed_blobs']} blobs and {data['removed_results']} cached results")
        return 0
    if args.cmd == "verified":
        if args.current:
            rec = verified_receipt(build_dir=args.build_dir)
            if args.json:
                print(json.dumps(rec, indent=2, sort_keys=True))
            elif rec is None:
                print("not verified for current sources/config")
            else:
                print(f"verified commit {rec['commit']} key {rec['key'][:12]} at {time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(rec['verified_at']))}")
                print("  kit      ", rec["shas"].get("kit", "-")[:16])
                print("  kit.kimg ", rec["shas"].get("kit.kimg", "-")[:16])
            return 0 if rec is not None else 1
        recs = list_receipts(limit=args.limit)
        if args.json:
            print(json.dumps(recs, indent=2, sort_keys=True))
        else:
            if not recs:
                print("no verified compiler receipts")
            for r in recs:
                when = time.strftime("%Y-%m-%d %H:%M", time.localtime(r["verified_at"]))
                print(
                    f"{when}  {r['commit'][:12] or '(no commit)':12}  key {r['key'][:12]}  "
                    f"kit {r['shas'].get('kit', '-')[:12]}  {r['status']}"
                )
        return 0
    if args.cmd == "archive-compiler":
        meta = json.loads(args.meta) if args.meta else {}
        res = archive_compiler(
            build_dir=args.build_dir,
            kit_file=args.kit,
            kimg_file=args.kimg,
            std_file=args.std,
            rt_file=args.rt,
            commit=args.commit,
            meta=meta,
        )
        if res is None:
            if args.json:
                print(json.dumps({"archived": False}))
            else:
                sys.stderr.write("iterate: archive-compiler: missing kit/kit.kimg\n")
            return 1
        if args.json:
            print(json.dumps(res, indent=2, sort_keys=True))
        else:
            print(f"archived compiler for commit {res['commit'][:12] or '(none)'} key {res['key'][:12]}")
        return 0
    if args.cmd == "restore-compiler":
        res = restore_compiler(build_dir=args.build_dir, dry_run=args.dry_run)
        if args.json:
            print(json.dumps(res, indent=2, sort_keys=True))
        elif res is None:
            if not args.quiet:
                print("no verified compiler for current sources/config", file=sys.stderr)
        elif not args.quiet:
            what = "restored" if not args.dry_run else "would restore"
            print(f"{what} verified compiler {res['receipt']['commit'][:12]} key {res['receipt']['key'][:12]} into {res['build_dir']}")
        return 0 if res is not None else 1
    if args.cmd == "snapshot":
        root = repo_root()
        bd = Path(args.build_dir)
        data = {
            "source_hash": compiler_sources_hash(root),
            "config_hash": build_config_hash(bd, root),
            "build_key": compiler_build_key(bd, root),
            "repo_hash": repo_snapshot_hash(root),
        }
        if args.json:
            print(json.dumps(data, indent=2, sort_keys=True))
        else:
            for k, v in data.items():
                print(f"{k}: {v}")
        return 0
    return 2
