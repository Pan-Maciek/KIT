#!/usr/bin/env python3
"""Check local documentation links and compiler manifest sources.

Scans every Markdown file git tracks or has staged (skipping generated/vendored trees; all of
them outside a git checkout, but never someone's untracked notes in one) for
relative links and images, verifies that targets exist, and checks heading anchors.
Also verifies that every `.kit` source under `compiler/` is covered by the `sources`
roots of `compiler/kit.toml` or of a path dependency, and that dependencies have manifests.
"""

from __future__ import annotations

import os
import re
import subprocess
import sys
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

SKIP_DIRS = {
    ".git",
    ".cache",
    "stage",
    "node_modules",
    "target",
    "out",
    "bootstrap",
    "editors/zed/grammars",
}
SKIP_PREFIXES = ("build",)
# Package manager trees, at any depth (`editors/vscode/node_modules`, a `.pnpm-store`).
SKIP_NAMES = {"node_modules", ".pnpm-store"}

LINK_RE = re.compile(r"!?\[[^\]]*\]\(([^)]+)\)")
INLINE_CODE_RE = re.compile(r"`+[^`]*`+")
HEADING_RE = re.compile(r"^(#{1,6})\s+(.*?)\s*#*\s*$")
HEADING_LINK_RE = re.compile(r"\[([^\]]+)\]\([^)]*\)")
HTML_TAG_RE = re.compile(r"<[^>]+>")
EXPLICIT_ANCHOR_RE = re.compile(r'<a\s+(?:id|name)=["\']([^"\']+)["\']', re.IGNORECASE)


def is_skipped(path: Path) -> bool:
    rel = path.relative_to(ROOT).as_posix()
    if path.name in SKIP_NAMES:
        return True
    if any(rel == d or rel.startswith(d + "/") for d in SKIP_DIRS):
        return True
    first = rel.split("/", 1)[0]
    return any(first == p or first.startswith(p) for p in SKIP_PREFIXES)


def tracked_files() -> set[Path] | None:
    """The files in git's index, or None outside a git checkout of this repository."""
    if not (ROOT / ".git").exists():
        return None
    try:
        listed = subprocess.run(["git", "ls-files", "-z"], cwd=ROOT, capture_output=True, check=True)
    except (OSError, subprocess.CalledProcessError):
        return None
    return {ROOT / os.fsdecode(name) for name in listed.stdout.split(b"\0") if name}


def markdown_files() -> list[Path]:
    tracked = tracked_files()
    files: list[Path] = []
    for dirpath, dirs, names in os.walk(ROOT):
        current = Path(dirpath)
        dirs[:] = sorted(
            d for d in dirs if not is_skipped(current / d) and not d.startswith("build")
        )
        for name in sorted(names):
            if name.endswith(".md") and (tracked is None or current / name in tracked):
                files.append(current / name)
    return files


def slugify(heading: str) -> str:
    text = HEADING_LINK_RE.sub(r"\1", heading)
    text = HTML_TAG_RE.sub("", text).strip().lower()
    out = []
    for ch in text:
        if ch.isalnum() or ch in "-_":
            out.append(ch)
        elif ch.isspace():
            out.append("-")
    return "".join(out)


def anchors_of(path: Path) -> set[str]:
    text = path.read_text(encoding="utf-8", errors="replace")
    anchors: set[str] = set()
    seen: dict[str, int] = {}
    in_fence = False
    fence_marker = ""
    for line in text.splitlines():
        stripped = line.lstrip()
        if stripped.startswith(("```", "~~~")):
            marker = stripped[:3]
            if not in_fence:
                in_fence = True
                fence_marker = marker
            elif marker == fence_marker:
                in_fence = False
            continue
        if in_fence:
            continue
        for match in EXPLICIT_ANCHOR_RE.finditer(line):
            anchors.add(match.group(1))
        heading = HEADING_RE.match(line)
        if not heading:
            continue
        slug = slugify(heading.group(2))
        count = seen.get(slug, 0)
        seen[slug] = count + 1
        anchors.add(slug if count == 0 else f"{slug}-{count}")
    return anchors


def strip_code(text: str) -> str:
    lines = []
    in_fence = False
    fence_marker = ""
    for line in text.splitlines():
        stripped = line.lstrip()
        if stripped.startswith(("```", "~~~")):
            marker = stripped[:3]
            if not in_fence:
                in_fence = True
                fence_marker = marker
            elif marker == fence_marker:
                in_fence = False
            lines.append("")
            continue
        if in_fence:
            lines.append("")
            continue
        lines.append(INLINE_CODE_RE.sub("", line))
    return "\n".join(lines)


def link_targets(text: str) -> list[str]:
    return [m.group(1).strip() for m in LINK_RE.finditer(strip_code(text))]


def link_destination(raw: str) -> str:
    dest = raw.strip()
    if dest.startswith("<") and ">" in dest:
        return dest[1 : dest.index(">")]
    # Drop an optional markdown title: path "title" or path 'title'.
    match = re.match(r"(\S+)(?:\s+.*)?$", dest)
    return match.group(1) if match else dest


def check_markdown() -> list[str]:
    errors: list[str] = []
    anchor_cache: dict[Path, set[str]] = {}

    for md in markdown_files():
        text = md.read_text(encoding="utf-8", errors="replace")
        for raw in link_targets(text):
            dest = link_destination(raw)
            if not dest or dest.startswith(("http://", "https://", "mailto:", "tel:", "data:")):
                continue
            path_part, _, fragment = dest.partition("#")
            path_part = path_part.split("?", 1)[0]
            if not path_part:
                target = md
            else:
                target = (md.parent / path_part).resolve()
            rel = md.relative_to(ROOT).as_posix()
            try:
                target.relative_to(ROOT.resolve())
            except ValueError:
                errors.append(f"{rel}: link escapes repository: {dest}")
                continue
            if not target.exists():
                errors.append(f"{rel}: broken local link: {dest}")
                continue
            if fragment and target.is_file() and target.suffix == ".md":
                anchors = anchor_cache.get(target)
                if anchors is None:
                    anchors = anchors_of(target)
                    anchor_cache[target] = anchors
                key = fragment.lower()
                if key not in anchors and fragment not in anchors:
                    errors.append(f"{rel}: missing heading anchor: {dest}")
    return errors


def compiler_manifest_errors() -> list[str]:
    """The compiler's projects: its root manifest and the path dependencies reached from it."""
    errors: list[str] = []
    roots: list[Path] = []
    pending = [ROOT / "compiler"]
    seen: set[Path] = set()
    while pending:
        project = pending.pop().resolve()
        if project in seen:
            continue
        seen.add(project)
        manifest = project / "kit.toml"
        name = manifest.relative_to(ROOT)
        data = tomllib.loads(manifest.read_text(encoding="utf-8"))
        sources = data.get("module", {}).get("sources", ["."])
        if not isinstance(sources, list) or not sources:
            errors.append(f"{name}: [module] sources must be a non-empty list")
            continue
        for src in sources:
            root = (project / src).resolve()
            if root.is_dir():
                roots.append(root)
            else:
                errors.append(f"{name}: source root does not exist: {src}")
        for dep, spec in data.get("dependencies", {}).items():
            if not isinstance(spec, dict) or "path" not in spec:
                continue
            target = project / spec["path"]
            if (target / "kit.toml").is_file():
                pending.append(target)
            else:
                errors.append(f"{name}: dependency '{dep}' has no kit.toml at {spec['path']}")

    for kfile in sorted((ROOT / "compiler").rglob("*.kit")):
        path = kfile.resolve()
        if not any(root == path or root in path.parents for root in roots):
            errors.append(f"compiler/kit.toml: source not covered by any project: {kfile.relative_to(ROOT)}")
    return errors


def main() -> int:
    errors = check_markdown() + compiler_manifest_errors()
    if errors:
        for err in errors:
            print(err, file=sys.stderr)
        print(f"{len(errors)} documentation/manifest error(s)", file=sys.stderr)
        return 1
    print("docs and compiler manifest: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
