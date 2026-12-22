"""Verified compiler receipts, archived compiler binaries and cache maintenance."""

from __future__ import annotations

import json
import os
import subprocess
import time
from pathlib import Path

from .common import connect, repo_root, state_dir
from .hashing import (
    _git_files,
    build_config_hash,
    compiler_build_key,
    compiler_sources_hash,
    file_sha,
)
from .history import record_run
from .store import _blob_path, _copy_blob_to, blob_path, store_blob


# Build outputs beyond the receipt's columns.
JIT_OUTPUTS = ("kitrt-jit", "kitrt-jit.kimg")

def archive_compiler(
    *,
    build_dir: str | os.PathLike[str] | None = None,
    root: str | os.PathLike[str] | None = None,
    kit_file: str | os.PathLike[str] | None = None,
    kimg_file: str | os.PathLike[str] | None = None,
    std_file: str | os.PathLike[str] | None = None,
    rt_file: str | os.PathLike[str] | None = None,
    commit: str | None = None,
    status: str = "verified",
    meta: dict | None = None,
) -> dict | None:
    """Archive the compiler binaries for the current source/config state.

    The binaries are stored content-addressed (so old verified compilers are
    kept and identical binaries are not duplicated) and a receipt records the
    commit, source hash and config hash they were verified for.
    """
    root = repo_root(root)
    if build_dir is None and kit_file is None:
        build_dir = root / "build"
    bd = Path(build_dir) if build_dir is not None else None
    if bd is not None and not bd.is_absolute():
        bd = root / bd

    def pick(explicit, default_name):
        if explicit is not None:
            p = Path(explicit)
            return p if p.is_absolute() else root / p
        return (bd / default_name) if bd is not None else None

    paths = {
        "kit": pick(kit_file, "kit"),
        "kit.kimg": pick(kimg_file, "kit.kimg"),
        "std.kimg": pick(std_file, "std.kimg"),
        "kitrt": pick(rt_file, "kitrt"),
    }
    present = {n: p for n, p in paths.items() if p is not None and p.is_file()}
    if "kit" not in present or "kit.kimg" not in present:
        return None
    shas: dict[str, str] = {}
    for n, p in present.items():
        mode = p.stat().st_mode & 0o777
        sha = store_blob(p, kind=f"compiler:{n}", mode=mode, root=root)
        shas[n] = sha
    # The runtime that carries the Kit JIT, kept beside the receipt's four columns (cmake/build_kit.cmake).
    extra: dict[str, str] = {}
    for n in JIT_OUTPUTS:
        p = pick(None, n)
        if p is not None and p.is_file():
            extra[n] = store_blob(p, kind=f"compiler:{n}", mode=p.stat().st_mode & 0o777, root=root)
    key = compiler_build_key(bd if bd is not None else root / "build", root)
    commit_hash = commit
    if commit_hash is None:
        try:
            commit_hash = subprocess.check_output(
                ["git", "rev-parse", "HEAD"], cwd=root, text=True, stderr=subprocess.DEVNULL
            ).strip()
        except (OSError, subprocess.CalledProcessError):
            commit_hash = ""
    conn = connect(root)
    prev = conn.execute("SELECT * FROM compiler_receipts WHERE cache_key=?", (key,)).fetchone()
    meta_full = dict(meta or {})
    meta_full["extra_shas"] = extra
    try:
        meta_full.setdefault("dirty", int(subprocess.call(
            ["git", "diff", "--quiet", "HEAD"], cwd=root,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) != 0))
    except OSError:
        pass
    if prev is not None and prev[7] == shas.get("kit") and prev[8] == shas.get("kit.kimg"):
        # Same verified binaries; keep the receipt but remember the latest time.
        pass
    conn.execute(
        "INSERT INTO compiler_receipts(cache_key, commit_hash, source_hash, config_hash, verified_at, status, "
        "kit_sha, kimg_sha, std_sha, rt_sha, build_dir, meta) VALUES(?,?,?,?,?,?,?,?,?,?,?,?) "
        "ON CONFLICT(cache_key) DO UPDATE SET commit_hash=excluded.commit_hash, verified_at=excluded.verified_at, "
        "status=excluded.status, kit_sha=excluded.kit_sha, kimg_sha=excluded.kimg_sha, "
        "std_sha=excluded.std_sha, rt_sha=excluded.rt_sha, build_dir=excluded.build_dir, meta=excluded.meta",
        (
            key,
            commit_hash,
            compiler_sources_hash(root),
            build_config_hash(bd if bd is not None else root / "build", root),
            time.time(),
            status,
            shas.get("kit", ""),
            shas.get("kit.kimg", ""),
            shas.get("std.kimg", ""),
            shas.get("kitrt", ""),
            str(bd) if bd is not None else "",
            json.dumps(meta_full, sort_keys=True),
        ),
    )
    conn.commit()
    return {
        "key": key,
        "commit": commit_hash,
        "source_hash": compiler_sources_hash(root),
        "config_hash": build_config_hash(bd if bd is not None else root / "build", root),
        "shas": shas,
        "build_dir": str(bd) if bd is not None else "",
    }


def verified_receipt(
    *, build_dir: str | os.PathLike[str] | None = None, root: str | os.PathLike[str] | None = None
) -> dict | None:
    """The verified compiler receipt for the current source tree and build config."""
    root = repo_root(root)
    bd = Path(build_dir) if build_dir is not None else root / "build"
    if not bd.is_absolute():
        bd = root / bd
    key = compiler_build_key(bd, root)
    conn = connect(root)
    row = conn.execute(
        "SELECT cache_key, commit_hash, source_hash, config_hash, verified_at, status, kit_sha, kimg_sha, "
        "std_sha, rt_sha, build_dir, meta FROM compiler_receipts WHERE cache_key=?",
        (key,),
    ).fetchone()
    if row is None:
        return None
    if row[5] != "verified":
        return None
    shas = {"kit": row[6], "kit.kimg": row[7], "std.kimg": row[8], "kitrt": row[9]}
    shas.update(json.loads(row[11] or "{}").get("extra_shas", {}))
    for name, sha in shas.items():
        if sha and blob_path(sha, root) is None:
            return None
    return {
        "key": row[0],
        "commit": row[1],
        "source_hash": row[2],
        "config_hash": row[3],
        "verified_at": row[4],
        "status": row[5],
        "shas": {k: v for k, v in shas.items() if v},
        "build_dir": row[10],
        "meta": json.loads(row[11] or "{}"),
    }


def restore_compiler(
    *,
    build_dir: str | os.PathLike[str] | None = None,
    root: str | os.PathLike[str] | None = None,
    dry_run: bool = False,
) -> dict | None:
    """Restore the archived verified compiler into `build_dir` if its sources match.

    The build directory must be configured (a CMakeCache.txt is present) so the
    sanitizer/debug/link configuration is part of the receipt lookup.
    """
    root = repo_root(root)
    bd = Path(build_dir) if build_dir is not None else root / "build"
    if not bd.is_absolute():
        bd = root / bd
    receipt = verified_receipt(build_dir=bd, root=root)
    if receipt is None:
        return None
    targets = {
        "kit": bd / "kit",
        "kit.kimg": bd / "kit.kimg",
        "std.kimg": bd / "std.kimg",
        "kitrt": bd / "kitrt",
    }
    targets.update({n: bd / n for n in JIT_OUTPUTS})
    restored: list[str] = []
    for name, dest in targets.items():
        sha = receipt["shas"].get(name)
        if not sha:
            continue
        if not (dest.is_file() and file_sha(dest, root) == sha):
            if dry_run:
                restored.append(name)
                continue
            if not _copy_blob_to(sha, dest, root):
                return None
        restored.append(name)
    if not dry_run:
        bd.mkdir(parents=True, exist_ok=True)
        # Make restored files newer than every compiler input so CMake skips
        # rebuilding them after a checkout.
        newest = 0.0
        for rel in _git_files(root, ("compiler/", "std/", "jit/", "templates/", "bootstrap/", "src/", "cmake/")):
            try:
                newest = max(newest, (root / rel).stat().st_mtime)
            except OSError:
                pass
        # Keep the dependency order (kitrt -> kit.kimg/std.kimg -> kit) by giving
        # each restored output a slightly newer timestamp than its inputs.
        order = ["kitrt", "kit.kimg", "std.kimg", *JIT_OUTPUTS, "kit"]
        for idx, name in enumerate(order):
            dest = targets.get(name)
            if dest is not None and dest.is_file():
                try:
                    if dest.stat().st_mtime < newest:
                        ts = newest + 0.001 * (idx + 1)
                        os.utime(dest, (ts, ts))
                except OSError:
                    pass
    record_run(
        "compiler",
        "restore",
        0,
        status="ok",
        cache_key=receipt["key"],
        cached=True,
        meta={"commit": receipt["commit"], "files": restored},
        root=root,
    )
    return {"receipt": receipt, "restored": restored, "build_dir": str(bd)}


def list_receipts(*, limit: int = 20, root=None) -> list[dict]:
    conn = connect(root)
    rows = conn.execute(
        "SELECT cache_key, commit_hash, source_hash, config_hash, verified_at, status, kit_sha, kimg_sha, "
        "std_sha, rt_sha, build_dir, meta FROM compiler_receipts ORDER BY verified_at DESC LIMIT ?",
        (limit,),
    ).fetchall()
    out = []
    for r in rows:
        out.append(
            {
                "key": r[0],
                "commit": r[1],
                "source_hash": r[2],
                "config_hash": r[3],
                "verified_at": r[4],
                "status": r[5],
                "shas": {k: v for k, v in zip(("kit", "kit.kimg", "std.kimg", "kitrt"), r[6:10]) if v},
                "build_dir": r[10],
                "meta": json.loads(r[11] or "{}"),
            }
        )
    return out


def cache_stats(root=None) -> dict:
    conn = connect(root)
    d = state_dir(root)
    blobs = conn.execute("SELECT COUNT(*), COALESCE(SUM(size),0) FROM blobs").fetchone()
    runs = conn.execute("SELECT COUNT(*), MIN(ts), MAX(ts) FROM runs").fetchone()
    receipts = conn.execute("SELECT COUNT(*) FROM compiler_receipts").fetchone()[0]
    files = sum(1 for _ in (d / "results").glob("*.json")) if (d / "results").is_dir() else 0
    return {
        "state_dir": str(d),
        "runs": runs[0],
        "first_run": runs[1],
        "last_run": runs[2],
        "blobs": blobs[0],
        "blob_bytes": blobs[1],
        "result_entries": files,
        "compiler_receipts": receipts,
    }


def prune_blobs(*, keep_days: float = 30.0, root=None) -> dict:
    """Delete cached result entries and blobs older than `keep_days` (verified compiler blobs are kept)."""
    conn = connect(root)
    d = state_dir(root)
    protected: set[str] = set()
    for row in conn.execute(
        "SELECT kit_sha, kimg_sha, std_sha, rt_sha, meta FROM compiler_receipts"
    ).fetchall():
        for s in (*row[:4], *json.loads(row[4] or "{}").get("extra_shas", {}).values()):
            if s:
                protected.add(s)
    cutoff = time.time() - keep_days * 86400.0
    removed = 0
    for row in conn.execute("SELECT sha, created FROM blobs").fetchall():
        sha, created = row
        if sha in protected or created >= cutoff:
            continue
        p = _blob_path(sha, root)
        try:
            p.unlink()
        except OSError:
            pass
        conn.execute("DELETE FROM blobs WHERE sha=?", (sha,))
        removed += 1
    removed_results = 0
    rdir = d / "results"
    if rdir.is_dir():
        for p in rdir.glob("*.json"):
            try:
                if p.stat().st_mtime < cutoff:
                    p.unlink()
                    removed_results += 1
            except OSError:
                pass
    conn.commit()
    return {"removed_blobs": removed, "removed_results": removed_results}
