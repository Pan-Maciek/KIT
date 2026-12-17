"""Local iteration accelerator for the kit repository.

Public API for scripts and agents (CLI: `tools/iterate.py`, or `python -m iterate.cli`).

* timing history: `record_run`, `expected_ms`, `expected_map`, `report`
* SHA-keyed caching: `kit_command`, `run_timed`, `store_blob`, `blob_path`,
  `cache_entry`, `image_path_for`
* verified compiler receipts: `archive_compiler`, `verified_receipt`,
  `restore_compiler`, `list_receipts`
* hashing and locations: `repo_root`, `state_dir`, `file_sha`,
  `repo_snapshot_hash`, `compiler_sources_hash`, `build_config_hash`,
  `compiler_build_key`
* maintenance: `cache_stats`, `prune_blobs`

State lives under the git common dir in `kit-iterate/` (override with
`KIT_ITERATE_DIR`). Use `KIT_ITERATE_NO_CACHE=1` to bypass cache reads.
"""

from .common import connect, format_ms, repo_root, state_dir
from .compiler import (
    archive_compiler,
    cache_stats,
    list_receipts,
    prune_blobs,
    restore_compiler,
    verified_receipt,
)
from .hashing import (
    build_config_hash,
    compiler_build_key,
    compiler_sources_hash,
    file_sha,
    repo_snapshot_hash,
)
from .history import expected_map, expected_ms, record_run, report
from .kit import kit_command, run_timed
from .store import blob_path, cache_entry, image_path_for, store_blob
from .cli import main

__version__ = "1"

__all__ = [
    "repo_root",
    "state_dir",
    "connect",
    "format_ms",
    "file_sha",
    "repo_snapshot_hash",
    "compiler_sources_hash",
    "build_config_hash",
    "compiler_build_key",
    "record_run",
    "expected_ms",
    "expected_map",
    "report",
    "store_blob",
    "blob_path",
    "cache_entry",
    "image_path_for",
    "kit_command",
    "run_timed",
    "archive_compiler",
    "verified_receipt",
    "restore_compiler",
    "list_receipts",
    "cache_stats",
    "prune_blobs",
    "main",
]
