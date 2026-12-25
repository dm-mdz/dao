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
version: 25
derived_from: dao 0.2.1 C11 引擎规范；v24(DAO-127)补 R3 分级裁决；v25(DAO-134)补 dao report kind=交付体征 机打体征块
---
# qi-ti-dao-engine dao 0.2.1 跨平台 C11 核心引擎

## 原则

1. **一引擎统管多流，装在系统盘稳态运行**：各业务流与体层自升级（`--flow ti`）共用纯 C11 单文件 `dao`（基于 DM 静态链接，零外部依赖）。经 `scripts/install.{sh,ps1}` 核验 `yong/code-flow` 后原子装入 `~/.local/bin/dao`（及可选侧车），根治外置盘休眠断连与覆写崩溃。
2. **根目录硬校验，零仓外写脏**：须显式传 `--root <DAO_ROOT>`、设 `DAO_ROOT` 或在合法仓内运行；缺合法 `ti/config.toml` **直接退出码 1、零文件写入**。
3. **稳态全量 MCP 与单进程动态切流**：`dao mcp` 内置 `SIGPIPE`/`EINTR` 防护，按角色**全量开放 44 个治理工具**（含 `dao_resolve_gap`，不暴露自解锁），以 `target_flow`（非 `start_task` 兼容 `flow`）动态切 `code-flow`/`video-flow`/`novel-flow`/`ops-flow`/`theme-flow`/`ti`。**常驻 MCP 仅用于薄主控单身份**，并发子体走 CLI `--name "<岗·名>"`。
4. **低摩擦用卡、门禁硬拦、自动轨迹与两块水位表**：
   - `search` 支持 `--anchor`/`--pack`/岗位过滤（`--all-roles` 全库）；`view --expand-must` 看配套卡；`select-chain` 一条过四层，`dao select` 可同层追加；
   - `start-task` 守 `[gate].require_artifacts_stages`（体默认 `["U2", "做"]`，`scale="small"` 须 `design_artifacts` 或 `≥ 12` 字 `brief_design`，`rework_of` 可继承）、`require_design_review_stages`（`lane`/`design_review_ref`）、`[gate].max_rework_rounds`/`p0_max_rework_rounds`/`director_max_unlocks`/`rework_overlap_threshold`（`3`/`2`/`1`/`0.50`）显隐双检防绕过与 `escalation_ref=S-*` 单轮放行，及 `[context_health].block_red_start=true`（`compact_count ≥ 5` 报 `RED_ZONE_HANDOFF_REQUIRED`，仅 `rework_of`/`handover=true` 放行）。
   - **体量防降档门禁（`DAO-119`）**：`start-task` 按 `small(1)<medium(2)<large(3)` 校验 `expected_scale`/`parent_task`/`rework_of` 及同 `episode` 历史最高体量，省略 `scale` 自动向上继承，降档拦 `SCALE_DOWNGRADE_BLOCKED`；特例凭总监/用户 5 重绑定（存在/未撤回/`scope=本期` 匹配 `episode`/签发者为总监或用户/`content` 含 `scale_override`/`降档` 与目标锚点）的 `scale_override_ref=S-*` 放行，并在 `dao status`/`dao trace` 标红 `scale_downgrade=true` 与 `scale_downgrade_alert`（非法/自签/未绑定报 `SCALE_OVERRIDE_REF_INVALID`/`FORBIDDEN`/`UNBOUND`）。
   - `finish`/`status`/`trace` 验 `coverage`/`tier`/`doubles`、outputs 硬拦、透出 `not_applicable`（`--help`/MCP 同步，0 重门禁）、出 `delivery_receipt`/`deliverable`/`delivery_blockers`、`redline_footer` 双红线尾注与降噪 `claim_vs_actual`（`checklist`/`select-chain`）；`review` 守 A-5 零自审隔离（仅豁免 git 仓/`--work-cwd` 且 `git_diff_probed=true` 的只读 `role=质检`：`git_diff_files` 空或起止同仓同 HEAD 且 `XY:SHA-256` 一致的继承脏输入，`<=128` 项/`<=32MB`，缺证 fail-closed）、兼容 `problems[]` 并在达上限吐 `rework_circuit_breaker`（详 `dao-c/README.md`）。
   - **分级裁决与显式容忍（`DAO-127`）**：`review` 启 `require_structured_problem_on_fail=true`/`block_p2_only_fail=true`（3 要素含 `P0/P1/P2` 或 `answers`，纯 P2 拦 `P2_SHOULD_PASS_AND_LOG`）；R2 吐 `rework_advisory`，R3 吐 `DIRECTOR_TRIAGE_REQUIRED`（`[director_r3_unlock]`/`[tolerate_and_proceed]`），R4/P0 吐 `BOSS_ESCALATION_REQUIRED`（`[boss_escalation_approved]`/`[boss_tolerate_and_proceed]`）；`tolerance_ref=S-*` 守 A-5/A-10/全链 P0 与中立评分，`trace`/`status`/`queue`/`report` 透出 `tolerated_debts[]`。
   - **两块水位表**：表 1 按 `pre_compact_warn_ratio`（`0.70`，兜底 `40 万`）亮 `PRE_COMPACT_SYNC_ADVISED` 不换人；表 2 累计 `compact_count`（永不清零）0–2 绿 / 3–4 黄 / `≥ 5` 红，刚压缩吐 `≤ 2 KB STATE.md` 胶囊并在前部固定嵌入双顶级红线防忘锚点；`dao model-stats` 仅记绿区，只报不自切模。
5. **框架加锁、提案销账、批写分离与锚点注入**：
   - `lock` / `unlock`（仅 CLI）存 `ti/data/dao.lock` 不脏 Git，硬拦框架写入，放行查卡/交账与 `dao report-gap`；加锁期 `dao draft`/`dao batch-draft` 仅放行项目私有包（`yong/<flow>` `visibility=private`），改体/公/受保护一律返 `DAO_ERR_GATE` 走 `dao report-gap`（新增 `user_quotes` `≤1500` 字 + 防密钥硬拦 + 缺原话软 `warning`，`queue` 透出 `user_quotes`/`missing_user_quotes`）；
   - **`dao resolve-gap`**（CLI + MCP `dao_resolve_gap`，权限 `R_D | R_U`）跨流销账已落地/已合并/不采纳/重复提案，留审计字段并防复写；带 `source_chat` 且 `resolution=已落地` 硬验 `--u4b <PASS|SKIP_CLOSED|SKIP_USER>` 与 `--u4b-note <≥ 2 UTF-8 字符>`，缺/非法返 `DAO_ERR_GATE`（无 `source_chat` 或非落地豁免）；**`dao judge` 硬拦带 `source_chat` 提案返 `DAO_ERR_GATE` 堵 U4b 旁路**（无 `source_chat` 旧提案兼容）；
   - `approve` 强记 `review_ref`，`write` 仅放行非本人批准凭证（多卡走 `batch-draft → approve → write`）；`inject-agents` 无损写入托管防跑偏锚点块（受 Guard 7b `<= 18 KB` 校验）。
   - **可选 LAN Hub（DAO-107/115）**：`serve` 默认 `127.0.0.1`；非回环 `--bind` 强验 `--hub-token-file`/`DAO_HUB_TOKEN`（`≥24` 字符，禁 `--hub-token`），守 `Host` 防重绑定（`--allow-host` 禁 `*`）与白名单（Full 提案 3 工具+只读看板，可选 `DAO_HUB_PROPOSE_TOKEN` 仅 `report-gap`/`whoami`/`lock-status`，写/审批/侧车 `403`）；Hub 单写 `<HUB_DEVICE>.jsonl` 留 `actor`/`origin_device`。客户端按 `--no-hub`>`DAO_HUB_URL`>`<local_dir>/hub.json` 零重启热读（硬拒明文 `token`、不可达 Fail-Fast），转发提案 3 工具且 `doctor`/`queue --all-flows` 差集报 `local_unpushed_gaps`（详 `dao-c/README.md`）。
6. **全维体检、Harness 门禁与关联防漏改**：
   - 并发必带 `--name "<岗·名>"`；`dao check [--all-flows] [--prose-audit]`（`--all-flows` 忽略 `DAO_FLOW` 确定性扫 `ti` 与全部 `yong/*` 流及各流 `SKILL.md` 预算）检三档目录（含 `ti/shi/<vis>/harness/` 走 `shi_pack`、免 Mermaid、继承 `≤ 2` 跳）、体层禁 `roles:`、3×3 最多 2 跳、Mermaid 防断链，以及门禁 M1（`[harness.*].card` 存在且在 `harness/`，支持 `optional` 兼容开源导出）、门禁 M2（体层非 harness 卡禁 `botflow_*`）与**门禁 M3（体层公开卡模型/厂商中立：`ti/*/public/` 禁硬编码具体 LLM 模型 SKU，含新代模型 SKU，跳过围栏代码块，命中报 `DAO_LVL_ERROR`）**；
   - **按层体积唯一正本**：`dao 9/11 KB`、`fa 11/13 KB`、`shu 12/14 KB`、`qi 14/16 KB`、`shi_flow 15/18 KB`（纯正文 `<= 10 KB`，不含 YAML Frontmatter 与 Mermaid）、`shi_pack 10/12 KB`，4 层级联硬顶 `<= 48 KB`（`49152 B`），全仓常态 `size_exempt = 0`（特例须人批并出 `[INFO]`，禁 AI 擅打且绝不豁免 `48 KB` 级联）；`--prose-audit` 附只读 `[LONG_LINE=...,max=...B]` 密文巨段诊断（跳过围栏与表格，0 改告警与退出码）；`dao couple-check` 查 `LINT.IfChange/ThenChange` 与 `ti/coupled.toml` 防漏改，传 `--diff-fidelity` 时附 `.md` 只读风险雷达（不改退出码）。`scripts/install.{sh,ps1}` 同步原子装入批量 GUI 审图工具 `ti/qi/public/tools/cua_batch_runner.py` 至 `~/.local/bin/`（详 `shu-ti-handoff`）。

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
| **装检与注入** | `scripts/install.{sh,ps1}`、`doctor`、`sync`、`inject-agents` | 原子装系统盘（含 `dao_probe_opencode.py`/`cua_batch_runner.py`，CTest 三层清 Hub 变量并绑空 `DAO_LOCAL_DIR` 防 `hub.json` 泄漏）、一键体检（`#10 hub_connectivity`/`#11 local_unpushed_gaps`）、`--flow ti sync` 回流、`AGENTS.md` 注入（Guard 7b `<=18 KB`） |
| **加锁与体检** | `lock`/`unlock`/`lock-status`、`check [--all-flows] [--prose-audit]`、`couple-check [--diff-fidelity]` | 加锁仅 CLI；`check --all-flows` 忽略 `DAO_FLOW` 扫全流（含校准后 6 层阈值、纯正文剔 Frontmatter、M1/M2/M3、级联 `≤ 48 KB`、`--prose-audit` 只读 `>900B` 长行遥测）；`couple-check` 查锚点与关联组 |
| **用卡与交账** | `start-task`、`search`、`select-chain`、`finish`、`status --task`、`review` | 阳类动态搜；阴类一步四层；`start-task` 守设计依据（体默认 `["U2","做"]`）、质检起点哈希、防降档（`parent_task`/`expected_scale`/`scale_override_ref` 与 `status`/`trace` 标红 `scale_downgrade_alert`）与红区；`finish`/`status`/`trace` 验 `coverage`/`tier`/`doubles`、透出 `not_applicable`/`inherited_dirty_unchanged`/`tolerated_debts[]` 并出 `delivery_receipt` |
| **提案与进化** | `report-gap`、`resolve-gap`、`queue --all-flows`、`model-stats`、`report kind=交付体征`、`batch-draft→approve→write` | 加锁期缺口 `report-gap`、`draft` 仅 `private` 包；`judge` 禁关带 `source_chat` 提案；U5 必 `resolve-gap`；`report kind=交付体征`（别名 `delivery_brief`，`R_Q|R_D|R_U`，仍 44 MCP 工具）绑定账本水位 `rev`、任务/层级/替身/退回/容忍债、全流 `weak_alerts`（含全精度率分）与 16 位 SHA-256 `brief_digest`；换模报人拍板 |
| **服务与开源** | `mcp`、`serve`、`oss-check`/`oss-export`、`init-flow` | MCP 全量 44 工具动态切流+体层（支持 `DAO_HUB_URL` 转发提案 3 工具）；`serve` 默认 `127.0.0.1` 含 BotFlow 只读治理视图、跨流审批（硬拦 `dao_write`/`dao_user_edit`）、`dao-code`/`dao-video` 侧车按需自起与 0 孤儿回收（`--no-auto-sidecar`）及可选 `--bind`/`--hub-token-file` LAN Hub；`init-flow` 建三档新流 |

### 双层宿主探测与三宿主水位探针（共用两块仪表盘）

| 宿主工具 | 探针实现 | 定位与边界 |
| --- | --- | --- |
| **Antigravity** | C11 直读 JSONL（`CHECKPOINT`+`PLANNER_RESPONSE`） | 读 `ANTIGRAVITY_CONVERSATION_ID`+`ANTIGRAVITY_APP_DATA_DIR`；MCP 透传 `conversation_id` |
| **Codex CLI** | C11 直读 rollout JSONL（`compacted`/`context_compacted`+`last_token_usage`） | 优先 `conversation_id`/`transcript`，缺省按目录匹配活跃会话 |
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

- 挂在 `shu-ti-handoff` 下，引用 `dao-ti-01`；v9–v21（DAO-065..115，`[LONG_LINE=]`）；v22（DAO-119）补防降档门禁、`status`/`trace` 标红、M3 新代 SKU 及宿主表去厂商前缀；v23（DAO-121）补 `not_applicable`、A-5 起止哈希豁免与三层 Hub 隔离；v24（DAO-127）补 R3 分级裁决与 `tolerance_ref`；v25（DAO-134）补 `report kind=交付体征` 机打体征块、`rev` 水位与 `brief_digest`。
