#!/usr/bin/env bash
# 幂等配置当前仓库/工作树的 Git 钩子路径（.githooks）与可执行权限
set -euo pipefail

REPO_TOP="$(git rev-parse --show-toplevel 2>/dev/null || true)"
if [ -z "${REPO_TOP}" ]; then
  echo "[dao hooks] 错误: 当前目录不是 Git 仓库" >&2
  exit 1
fi

HOOKS_DIR="${REPO_TOP}/.githooks"
if [ ! -d "${HOOKS_DIR}" ]; then
  echo "[dao hooks] 错误: 未找到 ${HOOKS_DIR}" >&2
  exit 1
fi

git -C "${REPO_TOP}" config core.hooksPath .githooks
for f in commit-msg pre-commit pre-push setup_hooks.sh; do
  if [ -f "${HOOKS_DIR}/${f}" ]; then
    chmod +x "${HOOKS_DIR}/${f}"
  fi
done

echo "[dao hooks] 已启用 core.hooksPath=.githooks (repo: ${REPO_TOP})"
