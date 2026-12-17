"""Content-addressed blob store, cache entries and cached result files."""

from __future__ import annotations

import json
import os
import shutil
import time
from pathlib import Path

from .common import connect, state_dir
from .hashing import _hash_file_stream, file_sha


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
