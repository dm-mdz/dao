# `code-flow` 项目代码库只读健康体检工具（DAO-192）

本目录提供零第三方依赖（Python `>= 3.9` 标准库）的跨栈项目代码库只读健康体检执行器，配合 `dao-code project-audit` 子命令与术卡 `shu-code-project-health-audit` 使用。

## 边界说明

- **`dao self-audit`（DAO-191）**：检查 `dao` 多流治理账本与流程健康。
- **`dao-code project-audit`（DAO-192）**：仅属 `code-flow`，只读扫描目标软件项目源码、自带库、打包/权限清单、UI、设备与文档，不触碰 `ti/` 或 `dao` 引擎 MCP。

## 两种调用方式（参数、JSON 结构与退出码完全一致）

```bash
# 方式 1：通过 dao-code CLI 薄转发入口
dao-code project-audit --repo <目标仓> --modality auto --seams-budget 8 --spot-check-mode plan-only --json --json-out /tmp/audit.json --md-out /tmp/audit.md

# 方式 2：零编译直接调用 Python 脚本
python3 -I -B yong/code-flow/qi/public/tools/project_health_audit.py --repo <目标仓> --modality auto --json
```

## 4 个规范模态槽位与别名

- `backend_cli`：零调用生产死线、源码+自带库不安全 C API、开环打包与 `pipefail` SIGPIPE、静默吞错、同步载荷主键泄漏。
- `ui_visible`（别名 `ui`）：0-listener 桥接事件、切号状态清理钩子、无作用域 CSS 与超高 `z-index`、空载 60fps 无限动画、多语言键对齐、可选 `--enable-bombadil`（默认关闭）。
- `device_hw`（别名 `hw_device`）：Debug/Release 构建分叉、原生媒体/表面句柄释放与权限清单、`--device-probe` 实机探针（缺硬件诚实报 `BLOCKED_HW`）。
- `docs_rules`：文档失效 `file:line`（优先只读委托 `dao-code drift-check`）与过期 CLI 参数/行数上限冲突。

## 只读守卫与退出码

- 执行前后核验 `git status --porcelain=v1 -z -uall`：默认脏区退出码 `2`（`WT_DIRTY_BEFORE_AUDIT`），传 `--allow-dirty-baseline` 仍强制零增量；体检后脏区漂移报 `WT_DIRTY_AFTER_AUDIT` 退 `2`；输出路径落在 `--repo` 内报 `ERR_OUTPUT_INSIDE_TARGET_REPO` 退 `2`。
- `--spot-check-mode sandbox` 仅在 `--repo` 外的临时 `mkdtemp` 目录执行 5–10 条接缝破坏抽查，消耗 `0` 个 `git worktree` 配额。
- 退出码：`0` 干净（`Act on == 0`）；`1` 存在 `Act on >= 1`（`--strict` 含 `Consider >= 1`）；`2` 工具/参数/配置/脏区错误。

## 可选仓库适配器（`.dao-project-audit.toml` / `.json`）

```toml
schema = "dao-project-audit-config-v1"
modalities = ["backend_cli", "ui_visible", "docs_rules"]
vendored_paths = ["libs/shared_core"]
public_api_globs = ["include/*.h"]
purge_registry_file = "ui/src/stores/sessionPurge.ts"
sidecar_binaries = ["helper-daemon"]
ratchet_headroom_lines = 10
```

## 4 桶分流与 5 项硬排除

- **4 桶**：`Act on`（活跃多车期进 `S0` 禁塞在途车；稳态期进 `shi-code-maint-loop` M3/M4；触 5 红线转 `shi-code-de-entropy`）、`Consider`（记白板/目标卡）、`Noted`（留报告账本）、`Dismissed`（须在 `.dao-project-audit-dismissed.json` 填 `fingerprint`/`reason`/`owner`/`expires_on`，TTL `<= 90` 天）。
- **5 项硬排除**：`EX1_NO_STYLE_FORMAT_LINT`、`EX2_NO_ARBITRARY_COVERAGE_PCT`、`EX3_NO_UNTOUCHED_DRY_REFACTOR`、`EX4_NO_UNBOUNDED_MUTATION_FUZZ`、`EX5_NO_WRITES_DURING_AUDIT`。

## 自测命令

```bash
python3 -I -B -m unittest -v yong/code-flow/qi/public/tools/test_project_health_audit.py
```
