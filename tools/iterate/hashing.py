"""Content hashing for files, repository snapshots, compiler sources and build configs."""

from __future__ import annotations

import hashlib
import json
import os
import re
import stat
import subprocess
from pathlib import Path

from .common import CACHE_FORMAT, connect, repo_root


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
