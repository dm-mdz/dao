#!/usr/bin/env bash
# Install dao code-flow standard Git hooks (pre-commit, commit-msg, pre-push) into a target repository.
# Usage: bash install-hooks.sh [target_repo_dir]
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TARGET_DIR="${1:-.}"

if [ ! -d "$TARGET_DIR" ]; then
  echo "[dao install-hooks] ERROR: target directory does not exist: $TARGET_DIR" >&2
  exit 1
fi

REPO_ROOT="$(git -C "$TARGET_DIR" rev-parse --show-toplevel 2>/dev/null || true)"
if [ -z "$REPO_ROOT" ]; then
  echo "[dao install-hooks] ERROR: not a git repository: $TARGET_DIR" >&2
  exit 1
fi

HOOKS_DIR="$REPO_ROOT/.githooks"
mkdir -p "$HOOKS_DIR"

for hook in pre-commit commit-msg pre-push; do
  if [ ! -f "$SCRIPT_DIR/$hook" ]; then
    echo "[dao install-hooks] ERROR: missing template hook: $SCRIPT_DIR/$hook" >&2
    exit 1
  fi
  cp "$SCRIPT_DIR/$hook" "$HOOKS_DIR/$hook"
  chmod +x "$HOOKS_DIR/$hook"
done

git -C "$REPO_ROOT" config core.hooksPath .githooks

DETECTED_DAO_ROOT="$(cd "$SCRIPT_DIR/../../../../.." 2>/dev/null && pwd || true)"
if [ -n "$DETECTED_DAO_ROOT" ] && [ -d "$DETECTED_DAO_ROOT/ti" ] && [ -d "$DETECTED_DAO_ROOT/yong" ]; then
  git -C "$REPO_ROOT" config dao.root "$DETECTED_DAO_ROOT"
fi

ACTIVE_PATH="$(git -C "$REPO_ROOT" config --get core.hooksPath)"
echo "[dao install-hooks] Installed pre-commit, commit-msg and pre-push into: $HOOKS_DIR"
echo "[dao install-hooks] Configured core.hooksPath=$ACTIVE_PATH (repo: $REPO_ROOT)"
