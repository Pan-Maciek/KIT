"""Local timing history: recording runs, expected durations, reports and slowdown flags."""

from __future__ import annotations

import json
import sqlite3
import time

from .common import connect, format_ms, git_state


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
