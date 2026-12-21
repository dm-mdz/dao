---
id: qi-ti-dao-engine
layer: 器
title: dao 0.2.1 跨平台 C11 核心引擎（CLI / 稳态多流 MCP / 本地网页）
parent: [shu-ti-handoff]
uses: [dao-ti-01]
use_when: 装检 dao 引擎、校验卡库与图卡号、选卡交账、多流 MCP、加锁、注入或看模型体检表时
not_when: 业务项目代码编译、缺陷单流转或视听渲染（用各流专用工具）
problem_types: ["二进制放外置盘休眠断连或覆盖崩溃", "漏传--root悄悄写脏仓外", "MCP工具被阉割或锁死单流", "选卡多轮高频被拒", "菜AI乱改框架无锁拦截", "缺乏真实轨迹言行对账与模型体检"]
preconditions:
  - 已用 scripts/install.{sh,ps1} 将 C11 单文件 dao 原子装入本机系统盘 ~/.local/bin/dao（Win 为 dao.exe）
  - 已用 --root 或 DAO_ROOT 指定合法 dao 仓库根目录（含 ti/config.toml）
  - 具备终端命令行或支持 MCP stdio 的 AI 宿主环境
lifecycle: 在用
version: 18
derived_from: dao 0.2.1 跨平台 C11 引擎规范；v16–v17（DAO-088/097）；v18（DAO-099）新增门禁 M3（ti/*/public/ 模型/厂商中立，禁硬编码具体 LLM 模型 SKU，报 DAO_LVL_ERROR）
---
# qi-ti-dao-engine dao 0.2.1 跨平台 C11 核心引擎

## 原则

1. **一引擎统管多流，装在系统盘稳态运行**：各业务流与体层自升级（`--flow ti`）共用纯 C11 单文件 `dao`（基于 DM 静态链接，零外部依赖）。经 `scripts/install.{sh,ps1}` 核验 `yong/code-flow` 后原子装入 `~/.local/bin/dao`（及可选侧车），根治外置盘休眠断连与覆写崩溃。
2. **根目录硬校验，零仓外写脏**：须显式传 `--root <DAO_ROOT>`、设 `DAO_ROOT` 或在合法仓内运行；缺合法 `ti/config.toml` **直接退出码 1、零文件写入**。
3. **稳态全量 MCP 与单进程动态切流**：`dao mcp` 内置 `SIGPIPE`/`EINTR` 防护，按角色**全量开放 44 个治理工具**（含 `dao_resolve_gap`，不暴露自解锁），以 `target_flow`（非 `start_task` 兼容 `flow`）动态切 `code-flow`/`video-flow`/`novel-flow`/`ops-flow`/`theme-flow`/`ti`。**常驻 MCP 仅用于薄主控单身份**，并发子体走 CLI `--name "<岗·名>"`。
4. **低摩擦用卡、门禁硬拦、自动轨迹与两块水位表**：
   - `search` 支持 `--anchor`/`--pack`/岗位过滤（`--all-roles` 全库）；`view --expand-must` 看配套卡；`select-chain` 一条过四层，`dao select` 可同层追加；
   - `start-task` 守 `[gate].require_artifacts_stages`（体默认 `["U2", "做"]`，`scale="small"` 须 `design_artifacts` 或 `≥ 12` 字 `brief_design`，`rework_of` 可继承）、`require_design_review_stages`（`lane`/`design_review_ref`）、`[gate].max_rework_rounds`/`rework_overlap_threshold`（`2`/`0.50`）显隐双检防绕过与 `escalation_ref=S-*` 单轮放行，及 `[context_health].block_red_start=true`（`compact_count ≥ 5` 报 `RED_ZONE_HANDOFF_REQUIRED`，仅 `rework_of`/`handover=true` 放行）。
   - `finish`/`status` 验 `coverage`/`tier`/`doubles`、outputs 防绕过硬拦、出 `delivery_receipt`/`deliverable`/`delivery_blockers` 与降噪 `claim_vs_actual`（范围 `checklist`/幂等 `select-chain`）；`review` 守 A-5 零自审隔离（仅豁免 git 仓或 `--work-cwd` 交账且 `git_diff_probed=true`、`git_diff_files` 空只读 `role=质检`）、兼容 `problems[]` 并在达上限时吐 `rework_circuit_breaker`（详 `dao-c/README.md`）。
   - **两块水位表**：表 1 按 `pre_compact_warn_ratio`（`0.70`，兜底 `40 万`）亮 `PRE_COMPACT_SYNC_ADVISED` 不换人；表 2 累计 `compact_count`（永不清零）0–2 绿 / 3–4 黄 / `≥ 5` 红，刚压缩吐 `≤ 2 KB STATE.md` 胶囊；`dao model-stats` 仅记绿区，只报不自切模。
5. **框架加锁、提案销账、批写分离与锚点注入**：
   - `lock` / `unlock`（仅 CLI，MCP 不暴露）存 `ti/data/dao.lock` 不脏 Git，硬拦框架写入，放行查卡/交账与 `dao report-gap`；加锁期 `dao draft` / `dao batch-draft` 仅放行项目私有包（`yong/<flow>` `visibility=private`），改体层/公有/受保护或配置一律返 `DAO_ERR_GATE` 改走 `dao report-gap`；
   - **`dao resolve-gap`**（CLI + MCP `dao_resolve_gap`，权限 `R_D | R_U`）跨流销账已落地/已合并/不采纳/重复提案，留审计字段并防复写；带 `source_chat` 且 `resolution=已落地` 硬验 `--u4b <PASS|SKIP_CLOSED|SKIP_USER>` 与 `--u4b-note <≥ 2 UTF-8 字符>`，缺/非法返 `DAO_ERR_GATE`（无 `source_chat` 或非落地豁免）；**`dao judge` 硬拦带 `source_chat` 提案返 `DAO_ERR_GATE` 堵 U4b 旁路**（无 `source_chat` 旧提案兼容）；
   - `approve` 强记 `review_ref`，`write` 仅放行非本人批准凭证（多卡走 `batch-draft → approve → write`）；`inject-agents` 无损写入约 5.3 KB 托管防跑偏锚点块。
6. **全维体检、Harness 门禁与关联防漏改**：并发必带 `--name "<岗·名>"`；`dao check [--all-flows] [--prose-audit]`（`--all-flows` 忽略 `DAO_FLOW` 确定性扫 `ti` 与全部 `yong/*` 流及各流 `SKILL.md` 预算）检三档目录（含 `ti/shi/<vis>/harness/` 走 `shi_pack`、免 Mermaid、继承 `≤ 2` 跳）、体层禁 `roles:`、3×3 最多 2 跳、Mermaid 防断链、门禁 M1（`[harness.*].card` 存在且在 `harness/`，支持 `optional` 兼容开源导出）、门禁 M2（体层非 harness 卡禁 `botflow_*`）、**门禁 M3（体层公开卡模型/厂商中立：`ti/*/public/` 禁硬编码具体 LLM 模型 SKU，跳过围栏代码块，命中报 `DAO_LVL_ERROR`）**及按层体积（4 层级联 `≤ 48 KB`；**85% 仅作预警提醒而非死红线**，卡片确需写透时直接亮出体积请用户批 `size_exempt` 特批，仅豁免单卡告警/拆卡并出 `[INFO]`，**不豁免 `48 KB` 级联硬错**，禁 AI 擅打，也严禁为抠百来字节空耗时间）；`dao couple-check` 查 `LINT.IfChange/ThenChange` 与 `ti/coupled.toml` 防漏改，传 `--diff-fidelity` 时附 `.md` 只读风险雷达（不改退出码）。`scripts/install.{sh,ps1}` 同步原子装入批量 GUI 审图工具 `ti/qi/public/tools/cua_batch_runner.py` 至 `~/.local/bin/`（详 `shu-ti-handoff`）。

## 执行清单

1. 装机/升级跑 `scripts/install.{sh,ps1}` 原子装入 `~/.local/bin/dao` 并过 `dao --root "$DAO_ROOT" doctor`
2. 日常守 `dao lock`；升级由用户 `dao unlock`，收口 `dao resolve-gap` 销账后必重锁
3. 并发会话带 `--root`、`--flow` 与 `--name "<岗位·名字>"`
4. 改卡/结构跑全流 `dao check`（0 错 0 悬空图卡号、合按层体积）与 `dao couple-check`
5. 收口查 `dao queue`（含 `include_quiet=true`）、`dao model-stats`、`dao report` 并回收临时 `serve`

## AI 做不到的

开关 `dao unlock`/`dao lock`、批准特例卡打 `size_exempt` 豁免戳、审批体层/高阶改卡、据 `model-stats` 换模及推送远端，须用户本人决定或执行。

## 做法

完整参数以 `dao --help` / `dao help <subcmd>` 为唯一真相源，以下为 0.2.1 核心速查：

| 类别 | 代表命令 | 核心作用与注意点 |
| --- | --- | --- |
| **装检与注入** | `scripts/install.{sh,ps1}`、`doctor`、`sync`、`inject-agents` | 原子装系统盘（含 `dao_probe_opencode.py`/`cua_batch_runner.py`）、8 项体检、`--flow ti sync` 回流、约 5.3 KB `AGENTS.md` 锚点注入 |
| **加锁与体检** | `lock`/`unlock`/`lock-status`、`check [--all-flows] [--prose-audit]`、`couple-check [--diff-fidelity]` | 加锁仅 CLI；`check --all-flows` 忽略 `DAO_FLOW` 扫全流（含 `SKILL.md`、体层禁 `roles:`、Mermaid、M1/M2/M3、级联 `≤ 48 KB`）；`couple-check` 查锚点与关联组 |
| **用卡与交账** | `start-task`、`search`、`select-chain`、`finish`、`status --task` | 阳类锚点+过滤+置顶；阴类一步四层；`start-task` 守设计依据（体层默认 `["U2","做"]`）与红区；`finish`/`status` 验 `coverage`/`tier`/`doubles` 并出 `delivery_receipt` |
| **提案与进化** | `report-gap`、`resolve-gap`、`queue --all-flows`、`model-stats`、`batch-draft→approve→write` | 加锁期框架缺口 `report-gap`、`draft` 仅放行 `private` 私有包；`judge` 禁关带 `source_chat` 提案；U5 必 `resolve-gap`（硬验 `--u4b`/`--u4b-note`）；换模只报人拍板 |
| **服务与开源** | `mcp`、`serve`、`oss-check`/`oss-export`、`init-flow` | MCP 全量 44 工具动态切流+体层；`serve` 含 BotFlow 只读治理视图、跨流审批（硬拦 `dao_write`/`dao_user_edit`）及 `dao-code`/`dao-video` 侧车按需自起与 0 孤儿回收（`--no-auto-sidecar`）；`init-flow` 建三档新流 |

### 双层宿主探测与三宿主水位探针（共用两块仪表盘）

| 宿主工具 | 探针实现 | 定位与边界 |
| --- | --- | --- |
| **Antigravity** | C11 直读 JSONL（`CHECKPOINT`+`PLANNER_RESPONSE`） | 读 `ANTIGRAVITY_CONVERSATION_ID`+`ANTIGRAVITY_APP_DATA_DIR`；MCP 透传 `conversation_id` |
| **OpenAI Codex** | C11 直读 rollout JSONL（`compacted`/`context_compacted`+`last_token_usage`） | 优先 `conversation_id`/`transcript`，缺省按目录匹配活跃会话 |
| **OpenCode** | 只读 `ti/qi/public/tools/dao_probe_opencode.py`（SQLite `?mode=ro`） | 原子装入 `~/.local/bin/`，零 SQLite 依赖，按 `session_id` 或目录采样 |

- **双层适配与动态窗口**：4 级探测外层 `orchestrator`（`--orchestrator`>`DAO_ORCHESTRATOR`>`BOTFLOW_*`>`ANTIGRAVITY_APP_DATA_DIR` 特征）+ 内层 `runtime`（兼容 `host`），消费 `ti/config.toml` `[harness.*]` 于 `start-task`/`status`/`doctor`/`usage-probe`/`usage` 输出 `active_harness`（仍 44 工具）；压前阈值按 `pre_compact_warn_ratio`（`0.70`）与 `[context_health.model_windows]` 计算（兜底 40 万），外层不覆写窗口。

## 做到什么算好

- `~/.local/bin/dao` 0 崩溃、MCP 切流顺畅；无 `--root` 与加锁写框架 100% 硬拦；全流 `dao check` 0 错、`dao doctor` 全绿、`dao oss-check` 0 发现。

## 为什么成立

将根校验、选卡、门禁、轨迹、水位、加锁、销账与体检沉进单文件 C11 引擎，才能零依赖确定性治理。

## 什么现象说明它可能错了

- MCP `EOF`：重装并核路径指向 `~/.local/bin/dao`。
- 选卡/交账频拒：核 `select-chain`、一步 `finish` 与 `coverage`/`tier`/`doubles`。

## 来源与继承

- 挂在 `shu-ti-handoff` 下，引用 `dao-ti-01`；v9–v17（DAO-065/078/080/088/097，含 `dao check --all-flows`）；v18（DAO-099）新增门禁 M3（体层公开卡模型/厂商中立硬拦，仍 44 工具）。
