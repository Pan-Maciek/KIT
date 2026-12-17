#!/usr/bin/env python3
"""Executable wrapper for the tools/iterate package (see tools/iterate/__init__.py)."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from iterate.cli import main

if __name__ == "__main__":
    sys.exit(main())
