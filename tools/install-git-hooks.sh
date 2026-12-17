#!/bin/sh
# Install the tracked git hooks (docs/manifest pre-commit check + git-lfs hooks)
# for this clone and all its worktrees. Safe to rerun.
set -eu
cd "$(dirname "$0")/.."
git config core.hooksPath .githooks
echo "git hooks installed: core.hooksPath=.githooks"
