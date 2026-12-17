"""Locations, SQLite connection and shared process helpers for the iteration harness."""

from __future__ import annotations

import os
import sqlite3
import subprocess
import time
from pathlib import Path


CACHE_FORMAT = 1


STATE_ENV = "KIT_ITERATE_DIR"


NO_CACHE_ENV = "KIT_ITERATE_NO_CACHE"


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
