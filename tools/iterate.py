#!/usr/bin/env python3
"""Local iteration accelerator for the kit repository.

The module is both a small library (agents and scripts can `import iterate`)
and a CLI:

* timing history: every recorded step/command is kept in a local SQLite file so
  `expected` durations and slowdowns are visible (`report`, `expected`).
* SHA-256 keyed caches: compiled `.kimg` images, built executables, and the
  output of pure commands (`kit check`, passing `kit test`) are cached under
  the repository's git common dir. Reuse is keyed by the exact compiler binary,
  inputs, arguments, working directory and relevant environment.
* compiler verification receipts: a verified `kit`/`kit.kimg`/`std.kimg`/`kitrt`
  set is archived by content hash together with the commit and source/config
  hashes it was verified for, so an old compiler can be restored instantly and
  `check.sh` can skip rebuilding a compiler whose exact sources are verified.

State lives in `$(git rev-parse --git-common-dir)/kit-iterate` (override with
`KIT_ITERATE_DIR`), never inside tracked files.

Examples:
    tools/iterate.py report
    tools/iterate.py expected --kind kit --name "kit run examples/fib.k"
    tools/iterate.py kit run examples/fib.k 20
    tools/iterate.py kit check compiler
    tools/iterate.py verified
    tools/iterate.py restore-compiler --build-dir build
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import time
from pathlib import Path

CACHE_FORMAT = 1
STATE_ENV = "KIT_ITERATE_DIR"
NO_CACHE_ENV = "KIT_ITERATE_NO_CACHE"

# ---------------------------------------------------------------------------
# locations


def repo_root(start: str | os.PathLike[str] | None = None) -> Path:
    """The kit repository root (the parent of tools/, or a git toplevel)."""
    if start is not None:
        p = Path(start).resolve()
        if p.is_file():
            p = p.parent
    else:
        p = Path(__file__).resolve().parent.parent
    for cand in (p, *p.parents):
        if (cand / "CMakeLists.txt").is_file() and (cand / "compiler").is_dir():
            return cand
    try:
        out = subprocess.check_output(
            ["git", "rev-parse", "--show-toplevel"], cwd=p, text=True, stderr=subprocess.DEVNULL
        ).strip()
        if out:
            return Path(out)
    except (OSError, subprocess.CalledProcessError):
        pass
    return p


def state_dir(root: str | os.PathLike[str] | None = None) -> Path:
    """Directory holding timing DB, caches and archived compiler binaries."""
    env = os.environ.get(STATE_ENV)
    if env:
        path = Path(env)
    else:
        root = repo_root(root)
        try:
            common = subprocess.check_output(
                ["git", "rev-parse", "--git-common-dir"],
                cwd=root,
                text=True,
                stderr=subprocess.DEVNULL,
            ).strip()
        except (OSError, subprocess.CalledProcessError):
            common = ""
        if common:
            path = Path(common)
            if not path.is_absolute():
                path = root / path
            path = path / "kit-iterate"
        else:
            path = root / ".cache" / "iterate"
    path.mkdir(parents=True, exist_ok=True)
    return path


_connections: dict[str, sqlite3.Connection] = {}

SCHEMA = """
CREATE TABLE IF NOT EXISTS runs (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  ts REAL NOT NULL,
  kind TEXT NOT NULL,
  name TEXT NOT NULL,
  cache_key TEXT NOT NULL DEFAULT '',
  status TEXT NOT NULL DEFAULT 'ok',
  duration_ms INTEGER NOT NULL,
  cached INTEGER NOT NULL DEFAULT 0,
  commit_hash TEXT NOT NULL DEFAULT '',
  dirty INTEGER NOT NULL DEFAULT 0,
  argv TEXT NOT NULL DEFAULT '',
  meta TEXT NOT NULL DEFAULT '{}'
);
CREATE INDEX IF NOT EXISTS runs_kind_name_ts ON runs(kind, name, ts);
CREATE INDEX IF NOT EXISTS runs_ts ON runs(ts);

CREATE TABLE IF NOT EXISTS file_hashes (
  path TEXT PRIMARY KEY,
  size INTEGER NOT NULL,
  mtime_ns INTEGER NOT NULL,
  sha TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS blobs (
  sha TEXT PRIMARY KEY,
  kind TEXT NOT NULL,
  size INTEGER NOT NULL,
  mode INTEGER NOT NULL DEFAULT 420,
  created REAL NOT NULL,
  meta TEXT NOT NULL DEFAULT '{}'
);

CREATE TABLE IF NOT EXISTS cache_entries (
  kind TEXT PRIMARY KEY,
  sha TEXT NOT NULL,
  created REAL NOT NULL,
  meta TEXT NOT NULL DEFAULT '{}'
);
CREATE INDEX IF NOT EXISTS cache_entries_sha ON cache_entries(sha);

CREATE TABLE IF NOT EXISTS compiler_receipts (
  cache_key TEXT PRIMARY KEY,
  commit_hash TEXT NOT NULL DEFAULT '',
  source_hash TEXT NOT NULL,
  config_hash TEXT NOT NULL,
  verified_at REAL NOT NULL,
  status TEXT NOT NULL DEFAULT 'verified',
  kit_sha TEXT NOT NULL DEFAULT '',
  kimg_sha TEXT NOT NULL DEFAULT '',
  std_sha TEXT NOT NULL DEFAULT '',
  rt_sha TEXT NOT NULL DEFAULT '',
  build_dir TEXT NOT NULL DEFAULT '',
  meta TEXT NOT NULL DEFAULT '{}'
);
CREATE INDEX IF NOT EXISTS receipts_commit ON compiler_receipts(commit_hash);
"""


def connect(root: str | os.PathLike[str] | None = None) -> sqlite3.Connection:
    """The persistent timing/cache database for this repository."""
    path = state_dir(root) / "iterate.sqlite3"
    key = str(path)
    conn = _connections.get(key)
    if conn is not None:
        return conn
    conn = sqlite3.connect(key, timeout=10.0)
    conn.execute("PRAGMA journal_mode=WAL")
    conn.execute("PRAGMA synchronous=NORMAL")
    conn.execute("PRAGMA busy_timeout=10000")
    conn.executescript(SCHEMA)
    conn.commit()
    _connections[key] = conn
    return conn


# ---------------------------------------------------------------------------
# hashing


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_text(text: str) -> str:
    return sha256_bytes(text.encode("utf-8", "surrogateescape"))


def _hash_file_stream(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(1 << 20)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def file_sha(path: str | os.PathLike[str], root: str | os.PathLike[str] | None = None) -> str:
    """SHA-256 of a file's bytes, cached by (size, mtime) in the local DB."""
    p = Path(path)
    try:
        st = p.stat()
    except OSError:
        return "MISSING"
    if not p.is_file():
        return "NOTFILE"
    abs_path = str(p.resolve())
    conn = connect(root)
    row = conn.execute(
        "SELECT size, mtime_ns, sha FROM file_hashes WHERE path = ?", (abs_path,)
    ).fetchone()
    if row is not None and row[0] == st.st_size and row[1] == st.st_mtime_ns:
        return row[2]
    try:
        sha = _hash_file_stream(p)
    except OSError:
        return "MISSING"
    conn.execute(
        "INSERT INTO file_hashes(path, size, mtime_ns, sha) VALUES(?,?,?,?) "
        "ON CONFLICT(path) DO UPDATE SET size=excluded.size, mtime_ns=excluded.mtime_ns, sha=excluded.sha",
        (abs_path, st.st_size, st.st_mtime_ns, sha),
    )
    conn.commit()
    return sha


def _hash_entries(entries: list[tuple[str, object]], root) -> str:
    """Deterministic hash over labelled files, preserving the given order.

    A path of None is a label-only marker (for example a project boundary)."""
    h = hashlib.sha256()
    for label, path in entries:
        h.update(b"entry\0")
        h.update(label.encode("utf-8", "surrogateescape"))
        h.update(b"\0")
        if path is None:
            h.update(b"MARK\0")
        else:
            h.update(file_sha(path, root).encode("ascii"))
            h.update(b"\0")
    return h.hexdigest()


def _walk_files(directory: Path, *, skip_hidden: bool = True) -> list[Path]:
    out: list[Path] = []
    if not directory.is_dir():
        return out
    for base, dirs, files in os.walk(directory):
        dirs[:] = sorted(
            d
            for d in dirs
            if d not in (".git", "__pycache__", ".cache")
            and not d.startswith("build-")
            and d != "build"
        )
        for name in sorted(files):
            if skip_hidden and name.startswith("."):
                continue
            p = Path(base) / name
            if p.is_file():
                out.append(p)
    return out


def _project_entries(root: Path, project: Path) -> list[tuple[str, Path]]:
    """Files of a kit project plus its local path dependencies."""
    seen_dirs: set[Path] = set()
    entries: list[tuple[str, Path]] = []
    queue: list[Path] = []

    def add_project(p: Path) -> None:
        if p.is_file():
            p = p.parent
        try:
            p = p.resolve()
        except OSError:
            return
        if p in seen_dirs:
            return
        seen_dirs.add(p)
        queue.append(p)

    add_project(project)
    while queue:
        d = queue.pop()
        toml = d / "kit.toml"
        if toml.is_file():
            entries.append((_label(root, toml), toml))
            try:
                text = toml.read_text(encoding="utf-8", errors="replace")
            except OSError:
                text = ""
            for m in re.finditer(r'path\s*=\s*"([^"]+)"', text):
                dep = (d / m.group(1)).resolve()
                if dep.is_file():
                    entries.append((_label(root, dep), dep))
                elif dep.is_dir():
                    add_project(dep)
            # Native static archives and source directories may live outside
            # the project directory (relative `..` paths or other names).
            for key in ("static_libs", "sources", "tests"):
                for m in re.finditer(key + r'\s*=\s*\[([^\]]*)\]', text):
                    for sm in re.finditer(r'"([^"]+)"', m.group(1)):
                        p2 = (d / sm.group(1)).resolve()
                        if p2.is_file():
                            entries.append((_label(root, p2), p2))
                        elif p2.is_dir() and p2 not in seen_dirs:
                            entries.append((f"dir:{_label(root, p2)}", None))
                            for fp in _walk_files(p2):
                                entries.append((_label(root, fp), fp))
        for p in _walk_files(d):
            if p.name == "kit.toml":
                continue
            entries.append((_label(root, p), p))
    # deterministic order by label
    entries.sort(key=lambda e: e[0])
    return entries


def _label(root: Path, path: Path) -> str:
    try:
        return str(path.resolve().relative_to(root.resolve())).replace(os.sep, "/")
    except (ValueError, OSError):
        return str(path.resolve())


def _git_files(root: Path, prefixes: tuple[str, ...] | None = None) -> list[str]:
    try:
        out = subprocess.check_output(
            ["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
            cwd=root,
            stderr=subprocess.DEVNULL,
        )
        paths = [p.decode("utf-8", "surrogateescape") for p in out.split(b"\0") if p]
    except (OSError, subprocess.CalledProcessError):
        paths = []
        for p in _walk_files(root):
            paths.append(str(p.relative_to(root)).replace(os.sep, "/"))
    if prefixes is not None:
        paths = [p for p in paths if any(p == pre or p.startswith(pre) for pre in prefixes)]
    return sorted(set(paths))


def _is_doc_or_build(path: str) -> bool:
    parts = path.split("/")
    if parts and (parts[0].startswith("build") or parts[0] in ("stage", ".cache", ".git")):
        return True
    if path.startswith("docs/") or path.endswith(".md"):
        return True
    if path.startswith("editors/"):
        return True
    return False


def repo_snapshot_hash(root: str | os.PathLike[str] | None = None) -> str:
    """Hash of every tracked/untracked non-doc, non-build file in the repo."""
    root = repo_root(root)
    entries = []
    for rel in _git_files(root):
        if _is_doc_or_build(rel):
            continue
        entries.append((rel, root / rel))
    return "repo:" + _hash_entries(entries, root)


def compiler_sources_hash(root: str | os.PathLike[str] | None = None) -> str:
    """Hash of everything that determines the built compiler/runtime binaries."""
    root = repo_root(root)
    prefixes = (
        "compiler/",
        "driver/",
        "std/",
        "std-test/",
        "templates/",
        "bootstrap/",
        "src/",
        "cmake/",
    )
    entries: list[tuple[str, Path]] = []
    for rel in _git_files(root, prefixes):
        entries.append((rel, root / rel))
    for extra in ("CMakeLists.txt", "compiler/kit.toml", "driver/kit.toml"):
        p = root / extra
        if p.is_file():
            entries.append((extra, p))
    entries.sort(key=lambda e: e[0])
    return "src:" + _hash_entries(entries, root)


def build_config_hash(build_dir: str | os.PathLike[str] | None = None, root=None) -> str:
    """Hash of the CMake build configuration (flags, compiler, sanitizer mode)."""
    root = repo_root(root)
    bd = Path(build_dir) if build_dir is not None else root / "build"
    if not bd.is_absolute():
        bd = root / bd
    cache = bd / "CMakeCache.txt"
    wanted = (
        "CMAKE_BUILD_TYPE:",
        "KIT_SANITIZE:",
        "KIT_WERROR:",
        "KIT_DEBUG_OPTIMIZE:",
        "KIT_TEST_SHARDS:",
        "KIT_STATIC_RUNTIME:",
        "KIT_BUNDLE_LLVM:",
        "KIT_FULL_DEBUG_INFO:",
        "KIT_PREBUILT_KIMG_DIR:",
        "KIT_FAST_BUILD:",
        "CMAKE_CXX_COMPILER:",
        "CMAKE_CXX_FLAGS",
    )
    flags: list[str] = []
    cxx = os.environ.get("CXX", "c++")
    root_str = str(root.resolve())
    if cache.is_file():
        for line in cache.read_text(encoding="utf-8", errors="replace").splitlines():
            if "=" in line:
                # Normalize absolute paths inside this checkout so receipts are
                # reusable across worktrees at different paths.
                line = line.replace(root_str, "<repo>")
            if line.startswith("CMAKE_CXX_COMPILER:") and "=" in line:
                val = line.split("=", 1)[1].strip()
                if val:
                    cxx = val
            if line.startswith(wanted):
                flags.append(line)
    flags.sort()
    try:
        ver = subprocess.check_output(
            [cxx, "--version"], stderr=subprocess.STDOUT, text=True
        ).splitlines()[0]
    except (OSError, subprocess.CalledProcessError, IndexError):
        ver = "unknown"
    payload = json.dumps(
        {"format": CACHE_FORMAT, "flags": flags, "cxx": cxx, "cxx_version": ver},
        sort_keys=True,
    )
    return "cfg:" + sha256_text(payload)


def compiler_build_key(
    build_dir: str | os.PathLike[str] | None = None,
    root: str | os.PathLike[str] | None = None,
) -> str:
    """Key (source state + build config) under which a verified compiler is remembered."""
    root = repo_root(root)
    return sha256_text(
        json.dumps(
            {
                "format": CACHE_FORMAT,
                "source": compiler_sources_hash(root),
                "config": build_config_hash(build_dir, root),
            },
            sort_keys=True,
        )
    )


# ---------------------------------------------------------------------------
# timing history


def git_state(root: str | os.PathLike[str] | None = None) -> tuple[str, int]:
    root = repo_root(root)
    try:
        commit = subprocess.check_output(
            ["git", "rev-parse", "HEAD"], cwd=root, text=True, stderr=subprocess.DEVNULL
        ).strip()
        dirty = subprocess.call(
            ["git", "diff", "--quiet", "HEAD"], cwd=root, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
        )
        return commit, 0 if dirty == 0 else 1
    except (OSError, subprocess.CalledProcessError):
        return "", 0


def record_run(
    kind: str,
    name: str,
    duration_ms: int,
    *,
    status: str = "ok",
    cache_key: str = "",
    cached: bool = False,
    argv: list[str] | str | None = None,
    meta: dict | None = None,
    root: str | os.PathLike[str] | None = None,
) -> None:
    """Append one timing observation to the local history."""
    conn = connect(root)
    commit, dirty = git_state(root)
    if isinstance(argv, list):
        argv_s = json.dumps(argv)
    else:
        argv_s = argv or ""
    conn.execute(
        "INSERT INTO runs(ts, kind, name, cache_key, status, duration_ms, cached, commit_hash, dirty, argv, meta) "
        "VALUES(?,?,?,?,?,?,?,?,?,?,?)",
        (
            time.time(),
            kind,
            name,
            cache_key,
            status,
            int(max(0, duration_ms)),
            1 if cached else 0,
            commit,
            dirty,
            argv_s,
            json.dumps(meta or {}, sort_keys=True),
        ),
    )
    conn.commit()


def _recent_durations(
    conn: sqlite3.Connection, kind: str, name: str, limit: int = 10, include_cached: bool = False
) -> list[int]:
    if include_cached:
        rows = conn.execute(
            "SELECT duration_ms FROM runs WHERE kind=? AND name=? AND status='ok' ORDER BY ts DESC LIMIT ?",
            (kind, name, limit),
        ).fetchall()
    else:
        rows = conn.execute(
            "SELECT duration_ms FROM runs WHERE kind=? AND name=? AND status='ok' AND cached=0 "
            "ORDER BY ts DESC LIMIT ?",
            (kind, name, limit),
        ).fetchall()
    return [int(r[0]) for r in rows]


def _median(values: list[int]) -> int | None:
    if not values:
        return None
    vals = sorted(values)
    n = len(vals)
    if n % 2:
        return vals[n // 2]
    return (vals[n // 2 - 1] + vals[n // 2]) // 2


def _percentile(values: list[int], pct: float) -> int | None:
    if not values:
        return None
    vals = sorted(values)
    idx = min(len(vals) - 1, max(0, int(round((pct / 100.0) * (len(vals) - 1)))))
    return vals[idx]


def expected_ms(
    kind: str, name: str, *, limit: int = 10, root: str | os.PathLike[str] | None = None
) -> int | None:
    """Median duration of the last `limit` successful uncached runs, or None."""
    conn = connect(root)
    return _median(_recent_durations(conn, kind, name, limit))


def expected_map(
    kind: str | None = None, *, limit: int = 10, root: str | os.PathLike[str] | None = None
) -> dict[str, int]:
    """Mapping of run name -> expected duration in ms."""
    conn = connect(root)
    if kind is None:
        rows = conn.execute("SELECT DISTINCT kind, name FROM runs").fetchall()
    else:
        rows = conn.execute("SELECT DISTINCT kind, name FROM runs WHERE kind=?", (kind,)).fetchall()
    out: dict[str, int] = {}
    for k, n in rows:
        med = _median(_recent_durations(conn, k, n, limit))
        if med is not None:
            out[n] = med
    return out


def report(
    *,
    kind: str | None = None,
    name_prefix: str | None = None,
    days: float = 30.0,
    limit: int = 50,
    min_ms: int = 0,
    root: str | os.PathLike[str] | None = None,
) -> list[dict]:
    """Timing summary per (kind, name) from recent history."""
    conn = connect(root)
    since = time.time() - days * 86400.0
    q = "SELECT kind, name, ts, duration_ms, cached, status FROM runs WHERE ts >= ?"
    params: list = [since]
    if kind:
        q += " AND kind = ?"
        params.append(kind)
    if name_prefix:
        q += " AND name LIKE ?"
        params.append(name_prefix + "%")
    q += " ORDER BY ts ASC"
    groups: dict[tuple[str, str], list[sqlite3.Row]] = {}
    for row in conn.execute(q, params).fetchall():
        key = (row[0], row[1])
        groups.setdefault(key, []).append(row)
    out: list[dict] = []
    for (k, n), rows in groups.items():
        ok_uncached = [int(r[3]) for r in rows if r[4] == 0 and r[5] == "ok"]
        if not ok_uncached:
            continue
        last_row = rows[-1]
        recent = ok_uncached[-10:]
        med = _median(recent)
        p90 = _percentile(recent, 90)
        last_ms = int(last_row[3])
        last_ok = int(last_row[5] == "ok")
        expected = _median(recent[:-1]) if len(recent) > 1 else med
        if expected is None:
            expected = med
        regression = bool(
            len(recent) >= 3
            and med is not None
            and expected is not None
            and last_ms > max(expected * 1.5, expected + 100)
        )
        if last_ms < min_ms and (med or 0) < min_ms:
            continue
        out.append(
            {
                "kind": k,
                "name": n,
                "runs": len(rows),
                "ok_runs": len(ok_uncached),
                "cached_runs": sum(1 for r in rows if r[4]),
                "last_ms": last_ms,
                "last_status": last_row[5],
                "last_cached": bool(last_row[4]),
                "median_ms": med,
                "p90_ms": p90,
                "min_ms": min(ok_uncached),
                "max_ms": max(ok_uncached),
                "expected_ms": expected,
                "regression": regression,
                "last_ts": float(last_row[2]),
            }
        )
    out.sort(key=lambda r: (r["median_ms"] or 0), reverse=True)
    return out[:limit]


def format_ms(ms: int | None) -> str:
    if ms is None:
        return "-"
    if ms < 1000:
        return f"{ms}ms"
    sec = ms / 1000.0
    if sec < 60:
        return f"{sec:.2f}s"
    mins = int(sec // 60)
    return f"{mins}m{sec - mins * 60:04.1f}s"


# ---------------------------------------------------------------------------
# content-addressed blob store


def _blob_path(sha: str, root=None) -> Path:
    d = state_dir(root) / "blobs"
    return d / sha[:2] / sha


def store_blob(
    src: str | os.PathLike[str],
    *,
    kind: str,
    mode: int | None = None,
    meta: dict | None = None,
    root: str | os.PathLike[str] | None = None,
) -> str:
    """Copy the file at `src` into the content-addressed blob store; returns its SHA."""
    src_p = Path(src)
    sha = _hash_file_stream(src_p)
    dest = _blob_path(sha, root)
    if mode is None:
        mode = src_p.stat().st_mode & 0o777
    # Keep executable blobs executable so symlinked cached executables can run.
    file_mode = 0o755 if (mode & 0o111) else 0o644
    if not dest.exists():
        dest.parent.mkdir(parents=True, exist_ok=True)
        tmp = dest.with_name(f".{dest.name}.{os.getpid()}.tmp")
        shutil.copyfile(src_p, tmp)
        os.chmod(tmp, file_mode)
        os.replace(tmp, dest)
    else:
        os.chmod(dest, 0o755 if (dest.stat().st_mode & 0o111) else file_mode)
    conn = connect(root)
    conn.execute(
        "INSERT INTO blobs(sha, kind, size, mode, created, meta) VALUES(?,?,?,?,?,?) "
        "ON CONFLICT(sha) DO UPDATE SET size=excluded.size, "
        "mode=CASE WHEN (blobs.mode & 73) != 0 OR (excluded.mode & 73) != 0 THEN 493 ELSE 420 END",
        (sha, kind, src_p.stat().st_size, int(file_mode), time.time(), json.dumps(meta or {}, sort_keys=True)),
    )
    conn.execute(
        "INSERT INTO cache_entries(kind, sha, created, meta) VALUES(?,?,?,?) "
        "ON CONFLICT(kind) DO UPDATE SET sha=excluded.sha, created=excluded.created, meta=excluded.meta",
        (kind, sha, time.time(), json.dumps(meta or {}, sort_keys=True)),
    )
    conn.commit()
    return sha


def blob_path(sha: str, root=None) -> Path | None:
    p = _blob_path(sha, root)
    return p if p.is_file() else None


def cache_entry(kind: str, root=None) -> str | None:
    """The blob SHA stored for a cache kind (for example `kit:<key>`), if present."""
    conn = connect(root)
    row = conn.execute("SELECT sha FROM cache_entries WHERE kind=?", (kind,)).fetchone()
    if row is None:
        return None
    if blob_path(row[0], root) is None:
        return None
    return row[0]


def blob_mode(sha: str, root=None) -> int:
    conn = connect(root)
    row = conn.execute("SELECT mode FROM blobs WHERE sha=?", (sha,)).fetchone()
    return int(row[0]) if row else 0o644


def image_path_for(sha: str, root=None) -> Path | None:
    """A path with a `.kimg` suffix that resolves to the cached blob `sha`."""
    src = blob_path(sha, root)
    if src is None:
        return None
    d = state_dir(root) / "images"
    d.mkdir(parents=True, exist_ok=True)
    link = d / f"{sha}.kimg"
    try:
        if not link.exists():
            rel = os.path.relpath(src, d)
            tmp = link.with_name(f".{link.name}.{os.getpid()}.tmp")
            try:
                tmp.unlink()
            except OSError:
                pass
            os.symlink(rel, tmp)
            os.replace(tmp, link)
    except OSError:
        # fall back to a direct copy
        _copy_blob_to(sha, link, root)
    return link if link.exists() else None


def _copy_blob_to(sha: str, dest: str | os.PathLike[str], root=None) -> bool:
    src = blob_path(sha, root)
    if src is None:
        return False
    dest_p = Path(dest)
    dest_p.parent.mkdir(parents=True, exist_ok=True)
    mode = blob_mode(sha, root)
    # Skip copying when the destination is already the same content.
    if dest_p.is_file() and dest_p.stat().st_size == src.stat().st_size:
        try:
            if _hash_file_stream(dest_p) == sha:
                os.chmod(dest_p, mode)
                return True
        except OSError:
            pass
    tmp = dest_p.with_name(f".{dest_p.name}.{os.getpid()}.tmp")
    shutil.copyfile(src, tmp)
    os.chmod(tmp, mode)
    os.replace(tmp, dest_p)
    return True


# ---------------------------------------------------------------------------
# command helpers


def _relevant_env(env: dict[str, str] | None = None) -> dict[str, str]:
    source = os.environ if env is None else env
    # Only KIT_* variables can change kit's behaviour; ignore the rest so a
    # changed TERM or PWD does not invalidate a cache.
    ignore = {
        NO_CACHE_ENV,
        "KIT_ITERATE_DIR",
        "KIT_BIN",
        "KIT_BUILD_DIR",
        "KIT_JOBS",
        "KIT_NICE",
    }
    keys = sorted(k for k in source if k.startswith("KIT_"))
    return {k: source[k] for k in keys if k not in ignore}


def _kit_exe(root: Path, build_dir: str | os.PathLike[str] | None = None) -> Path:
    env = os.environ.get("KIT_BIN")
    if env:
        return Path(env)
    if build_dir is None:
        bd = os.environ.get("KIT_BUILD_DIR", "build")
        bd_p = Path(bd)
        if not bd_p.is_absolute():
            bd_p = root / bd_p
        return bd_p / "kit"
    bd = Path(build_dir)
    if not bd.is_absolute():
        bd = root / bd
    return bd / "kit"


def _cache_enabled(use_cache: bool | None) -> bool:
    if use_cache is False:
        return False
    if os.environ.get(NO_CACHE_ENV) not in (None, "", "0"):
        return False
    return True


def _result_cache_paths(root: Path) -> Path:
    d = state_dir(root) / "results"
    d.mkdir(parents=True, exist_ok=True)
    return d


def _read_result(key: str, root: Path) -> dict | None:
    p = _result_cache_paths(root) / f"{key}.json"
    if not p.is_file():
        return None
    try:
        return json.loads(p.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None


def _write_result(key: str, root: Path, result: dict) -> None:
    p = _result_cache_paths(root) / f"{key}.json"
    tmp = p.with_name(f".{p.name}.{os.getpid()}.tmp")
    try:
        tmp.write_text(json.dumps(result, sort_keys=True), encoding="utf-8")
        os.replace(tmp, p)
    except OSError:
        try:
            tmp.unlink()
        except OSError:
            pass


def _completed(argv: list[str], rc: int, out: str, err: str) -> subprocess.CompletedProcess:
    return subprocess.CompletedProcess(argv, rc, out, err)


def _run_subprocess(
    argv: list[str] | tuple[str, ...],
    *,
    cwd: str | os.PathLike[str] | None = None,
    env: dict[str, str] | None = None,
    input_text: str | None = None,
) -> tuple[subprocess.CompletedProcess, int]:
    start = time.perf_counter()
    try:
        proc = subprocess.run(
            list(argv),
            cwd=cwd,
            env=env,
            input=input_text,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
    except OSError as e:
        proc = subprocess.CompletedProcess(list(argv), 127, "", f"{argv[0]}: {e}\n")
    ms = int(round((time.perf_counter() - start) * 1000))
    return proc, ms


# ---------------------------------------------------------------------------
# kit argument parsing (mirrors compiler/cli/Commands.k)


def _parse_run_args(args: list[str]) -> dict:
    files: list[str] = []
    entry = ""
    with_tests = False
    taking_args = False
    i = 0
    while i < len(args):
        a = args[i]
        if taking_args:
            i += 1
            continue
        if a == "--":
            taking_args = True
            i += 1
        elif a == "--entry" and i + 1 < len(args):
            entry = args[i + 1]
            i += 2
        elif a == "--with-tests" and not files:
            with_tests = True
            i += 1
        elif a in ("--gc-stress", "--gc-stats"):
            i += 1
        elif (a == "--log" or a.startswith("--log=")) and (a != "--log" or i + 1 < len(args)):
            i += 2 if a == "--log" else 1
        elif a in ("--heap-size", "--max-heap") and i + 1 < len(args):
            i += 2
        elif not files:
            files.append(a)
            i += 1
        elif (files[0].endswith(".k") and a.endswith(".k")) or (
            files[0].endswith(".kimg") and a.endswith(".kimg")
        ):
            files.append(a)
            i += 1
        else:
            taking_args = True
            i += 1
    return {"files": files, "entry": entry, "with_tests": with_tests}


def _parse_build_args(args: list[str]) -> dict:
    files: list[str] = []
    out = ""
    image_only = False
    i = 0
    while i < len(args):
        a = args[i]
        if a == "-o" and i + 1 < len(args):
            out = args[i + 1]
            i += 2
        elif a == "--image-only":
            image_only = True
            i += 1
        elif not a.startswith("-"):
            files.append(a)
            i += 1
        else:
            i += 1
    return {"files": files, "out": out, "image_only": image_only}


def _parse_check_args(args: list[str], cwd: Path | None = None) -> dict:
    files = [a for a in args if not a.startswith("-")]
    flags = [a for a in args if a.startswith("-")]
    base = cwd if cwd is not None else Path.cwd()
    if not files and (base / "kit.toml").is_file():
        files = ["."]
    return {"files": files, "flags": flags}


def _parse_test_args(args: list[str]) -> dict:
    files: list[str] = []
    i = 0
    while i < len(args):
        a = args[i]
        if a == "--filter" and i + 1 < len(args):
            i += 2
        elif a in ("--gc-stress", "--list", "--json"):
            i += 1
        elif not a.startswith("-"):
            files.append(a)
            i += 1
        else:
            i += 1
    if not files:
        files = ["."]
    return {"files": files}


def _input_kind(path: Path) -> str:
    if path.is_dir() and (path / "kit.toml").is_file():
        return "project"
    if path.name == "kit.toml" and path.is_file():
        return "project"
    if path.is_file() and path.suffix == ".k":
        return "file"
    if path.is_file() and path.suffix == ".kimg":
        return "kimg"
    if path.is_file() and path.suffix == ".klib":
        return "lib"
    return "unknown"


def _has_static_libs_project(root: Path, project: Path) -> bool:
    seen: set[Path] = set()
    queue = [project if project.is_dir() else project.parent]
    while queue:
        d = queue.pop()
        try:
            d = d.resolve()
        except OSError:
            continue
        if d in seen:
            continue
        seen.add(d)
        toml = d / "kit.toml"
        if not toml.is_file():
            continue
        try:
            text = toml.read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        if "static_libs" in text:
            return True
        for m in re.finditer(r'path\s*=\s*"([^"]+)"', text):
            dep = (d / m.group(1)).resolve()
            if dep.is_dir():
                queue.append(dep)
    return False


def _project_kind(root: Path, project: Path) -> str:
    d = project if project.is_dir() else project.parent
    toml = d / "kit.toml"
    try:
        text = toml.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return "app"
    m = re.search(r'kind\s*=\s*"([^"]+)"', text)
    return m.group(1) if m else "app"


def _inputs_hash(root: Path, files: list[str], cwd: Path) -> tuple[str, list[tuple[str, str]]]:
    """Hash the files/projects given on the command line, in order."""
    entries: list[tuple[str, object]] = []
    for raw in files:
        p = Path(raw)
        if not p.is_absolute():
            p = cwd / p
        kind = _input_kind(p)
        if kind == "project":
            proj_entries = _project_entries(root, p)
            entries.append((f"project:{raw}", None))
            for label, fp in proj_entries:
                entries.append((label, fp))
        elif kind == "file":
            entries.append((f"file:{raw}", p))
        elif kind in ("kimg", "lib"):
            entries.append((f"blob:{raw}", p))
        else:
            entries.append((f"other:{raw}", p))
    obj_entries = [(label, path) for label, path in entries]
    return _hash_entries(obj_entries, root), obj_entries


def _has_native_input(root: Path, files: list[str], cwd: Path) -> bool:
    """Whether any input is a project using host static C archives (CC/ar dependent)."""
    for f in files:
        p = Path(f)
        if not p.is_absolute():
            p = cwd / p
        if _input_kind(p) == "project" and _has_static_libs_project(root, p):
            return True
    return False


def _kit_key(
    root: Path,
    kit_exe: Path,
    mode: str,
    args: list[str],
    files: list[str],
    cwd: Path,
    env: dict[str, str] | None = None,
    extra: dict | None = None,
) -> str:
    inputs, _ = _inputs_hash(root, files, cwd)
    payload = {
        "format": CACHE_FORMAT,
        "mode": mode,
        "kit_sha": file_sha(kit_exe, root),
        "args": args,
        "inputs": inputs,
        "cwd": str(cwd.resolve()),
        "env": _relevant_env(env),
        "extra": extra or {},
    }
    return sha256_text(json.dumps(payload, sort_keys=True))


def _kit_cmd_name(sub: str, files: list[str], extra: str = "") -> str:
    target = files[0] if files else ""
    name = f"kit {sub}"
    if target:
        name += f" {target}"
    if extra:
        name += f" {extra}"
    if len(name) > 110:
        name = name[:105] + "..."
    return name


# ---------------------------------------------------------------------------
# public kit wrappers with SHA-keyed caches


def kit_command(
    args: list[str],
    *,
    root: str | os.PathLike[str] | None = None,
    cwd: str | os.PathLike[str] | None = None,
    env: dict[str, str] | None = None,
    build_dir: str | os.PathLike[str] | None = None,
    kit_exe: str | os.PathLike[str] | None = None,
    use_cache: bool = True,
    record: bool = True,
    name: str | None = None,
) -> subprocess.CompletedProcess:
    """Run `kit ARGS` with timing records and SHA-keyed caching.

    `kit run` caches the compiled `.kimg` and executes it (program output is
    never cached); `kit build` caches the produced image/executable; `kit check`
    and successful `kit test` runs cache their complete output. Other
    subcommands run directly and are only timed.
    """
    root_p = repo_root(root)
    cwd_p = Path(cwd).resolve() if cwd is not None else Path.cwd().resolve()
    if kit_exe is None:
        if build_dir is not None:
            bd = Path(build_dir)
            if not bd.is_absolute():
                bd = root_p / bd
            kit_exe = bd / "kit"
        else:
            kit_exe = _kit_exe(root_p, build_dir)
    kit_p = Path(kit_exe)
    if not kit_p.is_absolute():
        kit_p = root_p / kit_p
    env_full = os.environ.copy()
    if env:
        env_full.update(env)
    if not args:
        return _completed([str(kit_p)], 2, "", "usage: kit ...\n")
    sub = args[0]
    rest = args[1:]
    cache_on = _cache_enabled(use_cache)
    start = time.perf_counter()

    def finish(proc: subprocess.CompletedProcess, *, cached: bool, kind: str, nm: str, key: str, meta: dict | None = None, duration_ms: int | None = None):
        ms = duration_ms if duration_ms is not None else int(round((time.perf_counter() - start) * 1000))
        if record:
            record_run(kind, nm, ms, status="ok" if proc.returncode == 0 else "failed", cache_key=key, cached=cached, argv=[str(kit_p), *args], meta=meta, root=root_p)
        return proc

    def finish_cached(proc: subprocess.CompletedProcess, *, kind: str, nm: str, key: str, meta: dict | None = None):
        # Record the actual (fast) wall time; `report` compares it with the
        # uncached median and shows the expected duration separately.
        return finish(proc, cached=True, kind=kind, nm=nm, key=key, meta=meta)

    if sub == "run":
        return _kit_run(root_p, kit_p, rest, cwd_p, env_full, cache_on, record, name, finish, finish_cached)
    if sub == "build":
        return _kit_build(root_p, kit_p, rest, cwd_p, env_full, cache_on, record, name, finish, finish_cached)
    if sub == "check":
        return _kit_check(root_p, kit_p, rest, cwd_p, env_full, cache_on, record, name, finish, finish_cached)
    if sub == "test":
        return _kit_test(root_p, kit_p, rest, cwd_p, env_full, cache_on, record, name, finish, finish_cached)

    proc, _ = _run_subprocess([str(kit_p), *args], cwd=cwd_p, env=env_full)
    nm = name or _kit_cmd_name(sub, [], "")
    return finish(proc, cached=False, kind="kit", nm=nm, key="", meta={"sub": sub})


def _kit_check(root, kit_p, rest, cwd_p, env_full, cache_on, record, name, finish, finish_cached):
    parsed = _parse_check_args(rest, cwd_p)
    nm = name or _kit_cmd_name("check", parsed["files"])
    if _has_native_input(root, parsed["files"], cwd_p):
        proc, _ = _run_subprocess([str(kit_p), "check", *rest], cwd=cwd_p, env=env_full)
        return finish(proc, cached=False, kind="kit", nm=nm, key="", meta={"sub": "check", "native": True})
    key = _kit_key(root, kit_p, "check", rest, parsed["files"], cwd_p, env_full)
    if cache_on:
        hit = _read_result(key, root)
        if hit is not None:
            proc = _completed([str(kit_p), "check", *rest], hit["rc"], hit["stdout"], hit["stderr"])
            return finish_cached(proc, kind="kit", nm=nm, key=key, meta={"cache": "result"})
    proc, _ = _run_subprocess([str(kit_p), "check", *rest], cwd=cwd_p, env=env_full)
    if cache_on and len(proc.stdout) + len(proc.stderr) < 8_000_000:
        _write_result(key, root, {"rc": proc.returncode, "stdout": proc.stdout, "stderr": proc.stderr})
    return finish(proc, cached=False, kind="kit", nm=nm, key=key, meta={"cache": "result"})


def _kit_test(root, kit_p, rest, cwd_p, env_full, cache_on, record, name, finish, finish_cached):
    parsed = _parse_test_args(rest)
    nm = name or _kit_cmd_name("test", [",".join(parsed["files"][:2])])
    if _has_native_input(root, parsed["files"], cwd_p):
        proc, _ = _run_subprocess([str(kit_p), "test", *rest], cwd=cwd_p, env=env_full)
        return finish(proc, cached=False, kind="kit", nm=nm, key="", meta={"sub": "test", "native": True})
    # Tests may read any repository fixture; key the whole working snapshot plus
    # any project/files named on the command line (which may live outside the repo).
    input_key, _ = _inputs_hash(root, parsed["files"], cwd_p)
    key = sha256_text(
        json.dumps(
            {
                "format": CACHE_FORMAT,
                "mode": "test",
                "kit_sha": file_sha(kit_p, root),
                "args": rest,
                "cwd": str(cwd_p),
                "inputs": input_key,
                "snapshot": repo_snapshot_hash(root),
                "env": _relevant_env(env_full),
            },
            sort_keys=True,
        )
    )
    if cache_on:
        hit = _read_result(key, root)
        if hit is not None:
            proc = _completed([str(kit_p), "test", *rest], hit["rc"], hit["stdout"], hit["stderr"])
            return finish_cached(proc, kind="kit", nm=nm, key=key, meta={"cache": "result"})
    proc, _ = _run_subprocess([str(kit_p), "test", *rest], cwd=cwd_p, env=env_full)
    # Cache only successful runs; a failure should always be re-executed.
    if cache_on and proc.returncode == 0 and len(proc.stdout) + len(proc.stderr) < 8_000_000:
        _write_result(key, root, {"rc": proc.returncode, "stdout": proc.stdout, "stderr": proc.stderr})
    return finish(proc, cached=False, kind="kit", nm=nm, key=key, meta={"cache": "result"})


def _project_output_name(root: Path, project: Path) -> tuple[str, str]:
    """(module name, kind) from a project's kit.toml."""
    d = project if project.is_dir() else project.parent
    toml = d / "kit.toml"
    name = ""
    kind = "app"
    try:
        text = toml.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return "", "app"
    m = re.search(r'^\s*name\s*=\s*"([^"]+)"', text, re.MULTILINE)
    if m:
        name = m.group(1)
    k = re.search(r'^\s*kind\s*=\s*"([^"]+)"', text, re.MULTILINE)
    if k:
        kind = k.group(1)
    return name, kind


def _kit_build(root, kit_p, rest, cwd_p, env_full, cache_on, record, name, finish, finish_cached):
    parsed = _parse_build_args(rest)
    files = parsed["files"] or (["."] if (cwd_p / "kit.toml").is_file() else [])
    out = parsed["out"]
    nm = name or _kit_cmd_name("build", files, "--image-only" if parsed["image_only"] else "")
    # A project without -o names its output after the module in the cwd.
    if not out and len(files) == 1:
        inp = Path(files[0])
        if not inp.is_absolute():
            inp = cwd_p / inp
        if _input_kind(inp) == "project":
            pname, pkind = _project_output_name(root, inp)
            if pname:
                if pkind == "library" and not parsed["image_only"]:
                    out = pname + ".klib"
                else:
                    out = pname + (".kimg" if parsed["image_only"] else "")
    if not out or not files:
        proc, _ = _run_subprocess([str(kit_p), "build", *rest], cwd=cwd_p, env=env_full)
        return finish(proc, cached=False, kind="kit", nm=nm, key="", meta={"sub": "build"})
    # Normalize the arguments without the output path, which does not change the bytes.
    norm_rest: list[str] = []
    i = 0
    while i < len(rest):
        if rest[i] == "-o" and i + 1 < len(rest):
            i += 2
            continue
        norm_rest.append(rest[i])
        i += 1
    out_p = Path(out)
    if not out_p.is_absolute():
        out_p = cwd_p / out_p
    if _has_native_input(root, files, cwd_p):
        proc, _ = _run_subprocess([str(kit_p), "build", *rest], cwd=cwd_p, env=env_full)
        return finish(proc, cached=False, kind="kit", nm=nm, key="", meta={"sub": "build", "native": True})
    # Library projects with --image-only are an error; don't cache them.
    if len(files) == 1:
        inp = Path(files[0])
        if not inp.is_absolute():
            inp = cwd_p / inp
        if _input_kind(inp) == "project" and _project_kind(root, inp) == "library" and parsed["image_only"]:
            proc, _ = _run_subprocess([str(kit_p), "build", *rest], cwd=cwd_p, env=env_full)
            return finish(proc, cached=False, kind="kit", nm=nm, key="", meta={"sub": "build"})
    key = _kit_key(
        root,
        kit_p,
        "build-image" if parsed["image_only"] else "build-exe",
        norm_rest,
        files,
        cwd_p,
        env_full,
    )
    if cache_on:
        sha = cache_entry(f"kit:{key}", root)
        if sha is not None and _copy_blob_to(sha, out_p, root):
            proc = _completed([str(kit_p), "build", *rest], 0, "", "")
            return finish_cached(proc, kind="kit", nm=nm, key=key, meta={"cache": "blob", "blob": sha})
    proc, _ = _run_subprocess([str(kit_p), "build", *rest], cwd=cwd_p, env=env_full)
    if cache_on and proc.returncode == 0 and out_p.is_file():
        sha = store_blob(out_p, kind=f"kit:{key}", root=root)
        return finish(proc, cached=False, kind="kit", nm=nm, key=key, meta={"cache": "blob", "blob": sha})
    return finish(proc, cached=False, kind="kit", nm=nm, key=key, meta={"cache": "blob"})


def _executable_path_for(sha: str, root=None) -> Path | None:
    """A cached executable path whose basename is `kit` (runtime diagnostics use argv[0])."""
    src = blob_path(sha, root)
    if src is None:
        return None
    d = state_dir(root) / "exe" / sha[:16]
    d.mkdir(parents=True, exist_ok=True)
    link = d / "kit"
    try:
        if not link.exists() or file_sha(link, root) != sha:
            try:
                link.unlink()
            except OSError:
                pass
            rel = os.path.relpath(src, d)
            tmp = link.with_name(f".kit.{os.getpid()}.tmp")
            try:
                tmp.unlink()
            except OSError:
                pass
            os.symlink(rel, tmp)
            os.replace(tmp, link)
    except OSError:
        _copy_blob_to(sha, link, root)
    return link if link.is_file() else None


def _split_run_rest(rest: list[str], files: list[str]) -> dict:
    """Parse `kit run` arguments in one pass: file inputs, option groups and program args."""
    opts: list[str] = []
    entry = ""
    with_tests = False
    prog_args: list[str] = []
    seen = 0
    i = 0
    n = len(rest)
    while i < n:
        a = rest[i]
        # An input file is consumed the first time its spelling appears.
        if seen < len(files) and a == files[seen]:
            seen += 1
            i += 1
            continue
        if a == "--entry" and i + 1 < n:
            entry = rest[i + 1]
            opts.extend([a, rest[i + 1]])
            i += 2
        elif a == "--with-tests" and seen == 0:
            with_tests = True
            opts.append(a)
            i += 1
        elif a in ("--gc-stress", "--gc-stats"):
            opts.append(a)
            i += 1
        elif (a == "--log" or a.startswith("--log=")) and (a != "--log" or i + 1 < n):
            if a == "--log":
                opts.extend([a, rest[i + 1]])
                i += 2
            else:
                opts.append(a)
                i += 1
        elif a in ("--heap-size", "--max-heap") and i + 1 < n:
            opts.extend([a, rest[i + 1]])
            i += 2
        elif a == "--":
            prog_args.extend(rest[i + 1:])
            break
        else:
            prog_args.append(a)
            i += 1
    return {
        "opts": opts,
        "entry": entry,
        "with_tests": with_tests,
        "prog_args": prog_args,
    }


def _run_env_from_options(opts: list[str]) -> dict[str, str]:
    """The KIT_* environment variables equivalent to `kit run`'s flag options."""
    env: dict[str, str] = {}
    i = 0
    while i < len(opts):
        a = opts[i]
        if a == "--gc-stress":
            env["KIT_GC_STRESS"] = "1"
            i += 1
        elif a == "--gc-stats":
            env["KIT_GC_STATS"] = "1"
            i += 1
        elif a == "--max-heap" and i + 1 < len(opts):
            env["KIT_MAX_HEAP"] = opts[i + 1]
            i += 2
        elif a == "--heap-size" and i + 1 < len(opts):
            env["KIT_HEAP_SIZE"] = opts[i + 1]
            i += 2
        elif a == "--log" and i + 1 < len(opts):
            env["KIT_LOG"] = opts[i + 1]
            i += 2
        elif a.startswith("--log="):
            env["KIT_LOG"] = a[6:]
            i += 1
        else:
            i += 1
    return env


def _kit_run(root, kit_p, rest, cwd_p, env_full, cache_on, record, name, finish, finish_cached):
    parsed = _parse_run_args(rest)
    split = _split_run_rest(rest, parsed["files"])
    files = parsed["files"] or (["."] if (cwd_p / "kit.toml").is_file() else [])
    nm = name or _kit_cmd_name("run", files)

    kpaths: list[tuple[Path, str]] = []
    for f in files:
        p = Path(f)
        if not p.is_absolute():
            p = cwd_p / p
        kpaths.append((p, _input_kind(p)))
    if not files and (cwd_p / "kit.toml").is_file():
        files = ["."]
        kpaths = [(cwd_p, "project")]
    cacheable = (
        cache_on
        and not split["with_tests"]
        and not split["entry"]
        and bool(files)
        and all(k in ("file", "project") for _, k in kpaths)
        and not any(
            k == "project" and (_has_static_libs_project(root, p) or _project_kind(root, p) == "library")
            for p, k in kpaths
        )
    )
    if not cacheable:
        proc, _ = _run_subprocess([str(kit_p), "run", *rest], cwd=cwd_p, env=env_full)
        return finish(proc, cached=False, kind="kit", nm=nm, key="", meta={"sub": "run"})

    exe_key = _kit_key(root, kit_p, "build-exe", ["build", *files], files, cwd_p, env_full)
    exe_path: Path | None = None
    exe_cached = False
    cached_sha = cache_entry(f"kit:{exe_key}", root)
    if cached_sha is not None:
        exe_path = _executable_path_for(cached_sha, root)
        exe_cached = exe_path is not None
    compile_ms = 0
    if exe_path is None:
        tmp_dir = state_dir(root) / "tmp"
        tmp_dir.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(prefix="exe-", suffix=".kimg", dir=tmp_dir, delete=False) as tf:
            tmp_out = Path(tf.name)
        try:
            tmp_out.unlink()
        except OSError:
            pass
        build_cmd = [str(kit_p), "build", *files, "-o", str(tmp_out)]
        bstart = time.perf_counter()
        bproc, _ = _run_subprocess(build_cmd, cwd=cwd_p, env=env_full)
        compile_ms = int(round((time.perf_counter() - bstart) * 1000))
        if bproc.returncode != 0 or not tmp_out.is_file():
            try:
                tmp_out.unlink()
            except OSError:
                pass
            # Not executable (for example a compile error or no main): let
            # `kit run` produce the exact diagnostics.
            proc, _ = _run_subprocess([str(kit_p), "run", *rest], cwd=cwd_p, env=env_full)
            return finish(proc, cached=False, kind="kit", nm=nm, key=exe_key, meta={"sub": "run", "compile_ms": compile_ms})
        sha = store_blob(tmp_out, kind=f"kit:{exe_key}", mode=0o755, root=root)
        try:
            tmp_out.unlink()
        except OSError:
            pass
        exe_path = _executable_path_for(sha, root)
    if exe_path is None:
        proc, _ = _run_subprocess([str(kit_p), "run", *rest], cwd=cwd_p, env=env_full)
        return finish(proc, cached=False, kind="kit", nm=nm, key="", meta={"sub": "run"})

    env_exec = env_full.copy()
    env_exec.update(_run_env_from_options(split["opts"]))
    run_proc, _ = _run_subprocess([str(exe_path), *split["prog_args"]], cwd=cwd_p, env=env_exec)
    out = _rewrite_image_path(run_proc.stdout, str(exe_path), files[0])
    err = _rewrite_image_path(run_proc.stderr, str(exe_path), files[0])
    run_proc = _completed([str(kit_p), "run", *rest], run_proc.returncode, out, err)
    meta = {
        "sub": "run",
        "compile_ms": 0 if exe_cached else compile_ms,
        "exe": "cached" if exe_cached else "built",
    }
    if exe_cached:
        return finish_cached(run_proc, kind="kit", nm=nm, key=exe_key, meta=meta)
    return finish(run_proc, cached=False, kind="kit", nm=nm, key=exe_key, meta=meta)


def _rewrite_image_path(text: str, image_path: str, original: str) -> str:
    if image_path in text:
        text = text.replace(image_path, original)
    return text


def run_timed(
    argv: list[str],
    *,
    kind: str = "cmd",
    name: str | None = None,
    cwd: str | os.PathLike[str] | None = None,
    env: dict[str, str] | None = None,
    root: str | os.PathLike[str] | None = None,
    print_time: bool = True,
) -> subprocess.CompletedProcess:
    """Run a command and record its duration; optionally print timing to stderr."""
    proc, ms = _run_subprocess(argv, cwd=cwd, env=env)
    nm = name or " ".join(argv)
    record_run(kind, nm, ms, status="ok" if proc.returncode == 0 else "failed", argv=argv, root=root)
    if print_time:
        exp = expected_ms(kind, nm, root=root)
        suffix = f", expected {format_ms(exp)}" if exp else ""
        sys.stderr.write(f"[iterate] {nm}: {format_ms(ms)}{suffix}\n")
    return proc


# ---------------------------------------------------------------------------
# compiler verification receipts and archived binaries


def _artifact_name(path: Path) -> str:
    name = path.name
    return name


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
        for rel in _git_files(root, ("compiler/", "driver/", "std/", "std-test/", "templates/", "bootstrap/", "src/", "cmake/")):
            try:
                newest = max(newest, (root / rel).stat().st_mtime)
            except OSError:
                pass
        # Keep the dependency order (kitrt -> kit.kimg/std.kimg -> kit) by giving
        # each restored output a slightly newer timestamp than its inputs.
        order = ["kitrt", "kit.kimg", "std.kimg", "kit"]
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
        "SELECT kit_sha, kimg_sha, std_sha, rt_sha FROM compiler_receipts"
    ).fetchall():
        for s in row:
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


# ---------------------------------------------------------------------------
# CLI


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


if __name__ == "__main__":
    sys.exit(main())
