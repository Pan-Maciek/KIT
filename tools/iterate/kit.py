"""Wrappers that run kit commands with timing and SHA-keyed caching."""

from __future__ import annotations

import json
import os
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from .common import CACHE_FORMAT, NO_CACHE_ENV, _completed, _run_subprocess, format_ms, repo_root, state_dir
from .hashing import _hash_entries, _project_entries, file_sha, repo_snapshot_hash, sha256_text
from .history import expected_ms, record_run
from .store import (
    _copy_blob_to,
    _executable_path_for,
    _read_result,
    _write_result,
    blob_path,
    cache_entry,
    image_path_for,
    store_blob,
)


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
        elif (files[0].endswith(".kit") and a.endswith(".kit")) or (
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
    if path.is_file() and path.suffix == ".kit":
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
