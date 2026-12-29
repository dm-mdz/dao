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
version: 28
derived_from: dao 0.2.1 C11 引擎规范；v24–v28(DAO-127–147)分级裁决、去猜词、[judge_hook]、外部 oss-check、打分校准、card=none、批清与卡库体检
---
# qi-ti-dao-engine dao 0.2.1 跨平台 C11 核心引擎

## 原则

1. **一引擎统管多流，装系统盘稳态运行**：各流与 `--flow ti` 共用纯 C11 单文件 `dao`（DM 静态链接，零外依），经 `scripts/install.{sh,ps1}` 核 `yong/code-flow` 后原子装入 `~/.local/bin/dao`（含侧车）。
2. **根目录硬校验与外部 `oss-check`**：常规命令须 `--root <DAO_ROOT>`/`DAO_ROOT` 且含 `ti/config.toml`（缺即退出 1 零写入）；仅 `oss-check` 支持 `--target`/`--terms-file`/`--exclude`/`--include` 扫描外部源码仓（`oss-export` 仍限 dao 仓）。
3. **稳态全量 MCP 与单进程切流**：`dao mcp` 含 `SIGPIPE`/`EINTR` 防护，按角色开放 **44 治理工具**（含 `dao_resolve_gap`、禁自解锁），以 `target_flow`（非 `start_task` 兼容 `flow`）切 `code-flow`/`video-flow`/`novel-flow`/`ops-flow`/`theme-flow`/`ti`。**常驻 MCP 仅限薄主控单身份**，并发子体走 CLI `--name "<岗·名>"`。
4. **低摩擦用卡、门禁硬拦、自动轨迹与两块水位表**：
   - `search` 支持 `--anchor`/`--pack`/岗位过滤（`--all-roles` 全库）；`view --expand-must` 看配套卡；`select-chain` 一条过四层，`dao select` 同层追加；
   - `start-task` 守 `[gate].require_artifacts_stages`（体默认 `["U2", "做"]`，`scale="small"` 须 `design_artifacts` 或 `≥ 12` 字 `brief_design`，`rework_of` 可继承）、`require_design_review_stages`（`lane`/`design_review_ref`）、`[gate].max_rework_rounds`/`p0_max_rework_rounds`/`p0_hard_ceiling_rounds`/`director_max_unlocks`/`director_max_p0_new_root_unlocks`/`rework_overlap_threshold`（`3`/`2`/`4`/`1`/`2`/`0.50`）显隐双检与 `escalation_ref=S-*` 单轮放行，及 `[context_health].block_red_start=true`（`compact_count ≥ 5` 报 `RED_ZONE_HANDOFF_REQUIRED`，仅 `rework_of`/`handover=true` 放行）。
   - **体量防降档（`DAO-119`/`DAO-144`）**：`start-task` 按 `small(1)<medium(2)<large(3)` 校 `expected_scale`/`parent_task`/`rework_of` 与同 `episode` 最高体量，降档拦 `SCALE_DOWNGRADE_BLOCKED`；特例 `scale_override_ref=S-*` 5 重绑定（`scope=本期`）仅认 `content` 精确标记 `[SCALE_OVERRIDE=GRANTED]`（替旧 `scale_override`/`降档` 子串，并在 `dao status`/`dao trace` 标红 `scale_downgrade=true`/`scale_downgrade_alert`，非法报 `SCALE_OVERRIDE_REF_INVALID`/`FORBIDDEN`/`UNBOUND`）。
   - **去猜词确定性入参与 `[judge_hook]`（`DAO-144`）**：`start-task` 增 `work_class=coding|readonly|closure|rc_cut|p0_hotfix`（未识别 `stage` 默认 `coding` 走全门禁）与 `actor_tier=director|foreman|worker`；`finish` 认 `[L3-LIVE=VERIFIED]`（配 `tier=L3-live`）与 `[DOUBLES_AUDIT=VERIFIED_NONE]`（禁绕 `127.0.0.1`）；`review` 增 `bottom_line_hit=true|false`；`ti/config.toml` 增可选 `[judge_hook]`（默认 `enabled=false` 零外依，走纯通用 `BOTFLOW_EVAL_URL` / `POST /api/v1/ai/eval` `{prompt,input,schema,timeout_ms}`，0 dao 私有字段，`BF-868`）。
   - `finish`/`status`/`trace` 验 `coverage`/`tier`/`doubles`、outputs、透出 `not_applicable`/`delivery_receipt`/`deliverable`/`delivery_blockers`/`redline_footer` 与 `claim_vs_actual`（`checklist`/`select-chain`）；`review` 守 A-5 零自审（`--work-cwd` 且 `git_diff_probed=true` 只读 `role=质检`：`git_diff_files` 空或同 HEAD 且 `XY:SHA-256` 一致，`<=128` 项/`<=32MB`，支持 `160000` gitlink 核验 `<=16` 脏文件；起止探针失败于 `start-task` 早报 `A5_START_PROBE_UNVERIFIED` 并对称回传 `fail_reason`/`path`，未知目录仍 fail-closed），兼容 `problems[]` 与 `rework_circuit_breaker`（`dao-c/README.md`）。
   - **分级裁决、P0 根因鉴证与显式容忍（`DAO-127/136`）**：`review` 启 `require_structured_problem_on_fail=true`/`block_p2_only_fail=true`（3 要素含 `P0/P1/P2` 或 `answers`，纯 P2 拦 `P2_SHOULD_PASS_AND_LOG`）；P1 R2 吐 `rework_advisory`、R3 吐 `DIRECTOR_TRIAGE_REQUIRED`（`[director_r3_unlock]`/`[tolerate_and_proceed]`）、R4 吐 `BOSS_ESCALATION_REQUIRED`（`[boss_escalation_approved]`/`[boss_tolerate_and_proceed]`）；P0 同根因/无鉴证/占位键/非质检/达硬顶 4 轮均 fail-closed 升 Boss，仅独立质检传 `prior_p0_closed=true` 且全部 P0 项具与前序 0 交集的规范 `root_cause_key` 时路由修补专用 `DIRECTOR_TRIAGE_REQUIRED`（仅 `[director_p0_new_root_unlock]`，禁容忍）；`tolerance_ref=S-*` 守 A-5/A-10/全链 P0 与中立评分，`trace`/`status`/`queue`/`report` 透出 `tolerated_debts[]`。
   - **打分校准与未用卡（`DAO-147`）**：`ti/config.toml` 校准 `[score]`（`self=0.15`/`self_min=0.05`/`clean=0.15`/`doubt=50.0`/`require_ext_for_good=true`、`na_penalty_below=0.0` 使阳类创意流默认只读不扣分）；未用卡整层豁免 `DAO_LAYER_SHI`，需流完工 `>=20` 且满 `21天||60任务`。
   - **确定性归因、批清与防死体检（`DAO-147`）**：`review` `problem.card` 填 `<card_id>`（卡缺陷）或 `"none"`（纯实现/代码 Bug：0 卡扣分、0 待判断、0 `bInflate`，`finish`/`backfill` 低分同放行）；`judge batch_filter=unmatched_attr` 仅总监/用户可用，默认 `dry_run=true` 零写入预览，落账须 `dry_run=false` + `verdict=none`（或 `answer`）+ `note`（`>=4` 字），禁碰 `source_chat` 提案；`report kind=卡库体检`（`card_health`，`<3` 项 `CLEAN_SKIP`）直挂 `doctor` `#12`（非阻断 `ok`/`warn`）与 `queue`（摘要/`--all-flows`，质检 `section=gaps` 不附加）。
   - **两块水位表与用量归属**：表 1 按 `pre_compact_warn_ratio`（`0.70`，兜底 `40 万`）亮 `PRE_COMPACT_SYNC_ADVISED` 不换人；表 2 累计 `compact_count`（永不清零）0–2 绿 / 3–4 黄 / `≥ 5` 红，刚压缩吐 `≤ 2 KB STATE.md` 胶囊并前嵌双顶级红线锚点；`usage` 显式传已结案/废弃/非本人/不存在 `task` 直接返 `recorded=false`（`EXPLICIT_TASK_*`）零落账禁回落他单，省略 `task` 保自动选单；`dao model-stats` 仅记绿区，只报不自切模。
5. **框架加锁、提案销账、批写分离与锚点注入**：
   - `lock` / `unlock`（仅 CLI）存 `ti/data/dao.lock` 不脏 Git，硬拦框架写入，放行查卡/交账与 `dao report-gap`；加锁期 `dao draft`/`dao batch-draft` 仅放行项目私有包（`yong/<flow>` `visibility=private`），改体/公/受保护一律返 `DAO_ERR_GATE` 走 `dao report-gap`（新增 `user_quotes` `≤1500` 字 + 防密钥硬拦 + 缺原话软 `warning`，`queue` 透出 `user_quotes`/`missing_user_quotes`）；
   - **`dao resolve-gap`**（CLI + MCP `dao_resolve_gap`，权限 `R_D | R_U`）跨流销账已落地/已合并/不采纳/重复提案，留审计字段并防复写；带 `source_chat` 且 `resolution=已落地` 硬验 `--u4b <PASS|SKIP_CLOSED|SKIP_USER>` 与 `--u4b-note <≥ 2 UTF-8 字符>`，缺/非法返 `DAO_ERR_GATE`（无 `source_chat` 或非落地豁免）；**`dao judge` 硬拦带 `source_chat` 提案返 `DAO_ERR_GATE` 堵 U4b 旁路**（无 `source_chat` 旧提案兼容）；
   - `approve` 强记 `review_ref`，`write` 仅放行非本人批准凭证（多卡走 `batch-draft → approve → write`）；`inject-agents` 无损写入托管防跑偏锚点块（受 Guard 7b `<= 18 KB` 校验）。
   - **可选 LAN Hub（DAO-107/115）**：`serve` 默认 `127.0.0.1`；非回环 `--bind` 验 `--hub-token-file`/`DAO_HUB_TOKEN`（`≥24` 字符，禁 `--hub-token`）、`Host`（`--allow-host` 禁 `*`）与白名单（提案 3 工具+看板，`DAO_HUB_PROPOSE_TOKEN` 仅 `report-gap`/`whoami`/`lock-status`，写/批/侧车 `403`），单写 `<HUB_DEVICE>.jsonl`（`actor`/`origin_device`）。客户端按 `--no-hub`>`DAO_HUB_URL`>`<local_dir>/hub.json` 热读（拒明文 `token`、Fail-Fast），`doctor`/`queue --all-flows` 报 `local_unpushed_gaps`。
6. **全维体检、Harness 门禁与关联防漏改**：
   - 并发必带 `--name "<岗·名>"`；`dao check [--all-flows] [--prose-audit]`（`--all-flows` 忽略 `DAO_FLOW` 确定性扫 `ti` 与全部 `yong/*` 流及各流 `SKILL.md` 预算）检三档目录（含 `ti/shi/<vis>/harness/` 走 `shi_pack`、免 Mermaid、继承 `≤ 2` 跳）、体层禁 `roles:`、3×3 最多 2 跳、Mermaid 防断链，以及门禁 M1（`[harness.*].card` 存在且在 `harness/`，支持 `optional` 兼容开源导出）、门禁 M2（体层非 harness 卡禁 `botflow_*`）与**门禁 M3（体层公开卡模型/厂商中立：`ti/*/public/` 禁硬编码具体 LLM 模型 SKU，含新代模型 SKU，跳过围栏代码块，命中报 `DAO_LVL_ERROR`）**；
   - **按层体积正本**：`dao 9/11 KB`、`fa 11/13 KB`、`shu 12/14 KB`、`qi 14/16 KB`、`shi_flow 15/18 KB`（纯正文 `<= 10 KB`）、`shi_pack 10/12 KB`，4 层级联 `<= 48 KB`（`49152 B`），常态 `size_exempt = 0`（特例人批出 `[INFO]`、不免 `48 KB`）；`--prose-audit` 附 `[LONG_LINE=...,max=...B]` 只读诊断；`dao couple-check` 查 `LINT.IfChange/ThenChange` 与 `ti/coupled.toml`（`--diff-fidelity` 附 `.md` 只读雷达）。`scripts/install.{sh,ps1}` 同装 `ti/qi/public/tools/cua_batch_runner.py` 至 `~/.local/bin/`（`shu-ti-handoff`）。

## 执行清单

1. 跑 `scripts/install.{sh,ps1}` 装 `~/.local/bin/dao` 并过 `dao --root "$DAO_ROOT" doctor`
2. 常态 `dao lock`；升级由人 `dao unlock`，收口 `dao resolve-gap` 后重锁
3. 并发会话带 `--root`、`--flow` 与 `--name "<岗位·名字>"`
4. 改卡跑全流 `dao check`（0 错、0 悬空图卡号、合 6 层体积）与 `dao couple-check`
5. 收口查 `dao queue`（含 `include_quiet=true`）、`dao model-stats`、`dao report` 并回收临时 `serve`

## AI 做不到的

开关 `dao unlock`/`dao lock`、批准特例卡打 `size_exempt` 豁免戳、审批体层/高阶改卡、据 `model-stats` 换模及推送远端，须用户本人决定或执行。

## 做法

参数见 `dao --help` / `dao help <subcmd>`：

| 类别 | 代表命令 | 核心作用与注意点 |
| --- | --- | --- |
| **装检注入** | `install.{sh,ps1}`/`doctor`/`sync`/`inject-agents` | 装盘（CTest 空 `DAO_LOCAL_DIR`）、体检（`#10 hub_connectivity`/`#11 local_unpushed_gaps`/`#12 card_health`）、`--flow ti sync`、`AGENTS.md`（`<=18 KB`，原则 1/5） |
| **加锁体检** | `lock`/`unlock`/`lock-status`/`check --all-flows`/`couple-check [--diff-fidelity]` | 加锁仅 CLI；全流校验（6 层/级联 `≤ 48 KB`/`>900B`）与关联守卫（原则 5/6） |
| **用卡交账** | `start-task`/`search`/`select-chain`/`finish`/`status --task`/`review` | 阳搜阴链；`["U2","做"]`/防降档/`card=<id|none>`/`inherited_dirty_unchanged`/回执（原则 4） |
| **提案进化** | `report-gap`/`resolve-gap`/`judge`/`queue`/`model-stats`/`report`/`batch-draft→approve→write` | 批清/销账/`card_health`（原则 4/5）；`report kind=交付体征`（`delivery_brief`，`R_Q|R_D|R_U`）含 `rev`/替身/容忍债/`weak_alerts`/16 位 `brief_digest` |
| **服务开源** | `mcp`/`serve`/`oss-check`/`oss-export`/`init-flow` | MCP/Hub/外部 `oss-check`（原则 2/3/5）；`serve` 治理页/跨流审（拦 `dao_write`/`dao_user_edit`）/`dao-code`/`dao-video` 侧车（`--no-auto-sidecar`）；`init-flow` |

### 双层适配与三宿主水位探针

| 宿主工具 | 探针实现 | 定位与边界 |
| --- | --- | --- |
| **Antigravity** | C11 直读 JSONL（`CHECKPOINT`+`PLANNER_RESPONSE`） | 读 `ANTIGRAVITY_CONVERSATION_ID`+`ANTIGRAVITY_APP_DATA_DIR`；MCP 透传 `conversation_id` |
| **Codex CLI** | C11 读 rollout JSONL（`compacted`/`context_compacted`+`last_token_usage`） | 优先 `conversation_id`/`transcript`，否则按目录匹配 |
| **OpenCode** | 只读 `ti/qi/public/tools/dao_probe_opencode.py`（SQLite `?mode=ro`） | 装 `~/.local/bin/`，零外依，按 `session_id` 或目录采 |

- **双层适配与窗口**：4 级探 `orchestrator`（`--orchestrator`>`DAO_ORCHESTRATOR`>`BOTFLOW_*`>`ANTIGRAVITY_APP_DATA_DIR`）+ `runtime`（兼容 `host`），读 `[harness.*]` 于 `start-task`/`status`/`doctor`/`usage-probe`/`usage` 输出 `active_harness`；压前阈值按 `[context_health.model_windows]`×`pre_compact_warn_ratio`，外层不覆写窗口。

## 做到什么算好

- `~/.local/bin/dao` 0 崩溃、MCP 切流顺畅；无 `--root` 与加锁写框架 100% 硬拦；全流 `dao check` 0 错、`dao doctor` 全绿、`dao oss-check` 0 发现。

## 为什么成立

将根校验、选卡、门禁、轨迹、水位、加锁、销账与体检沉入单文件 C11，零外依治理。

## 什么现象说明它可能错了

- MCP `EOF`：重装并核路径指向 `~/.local/bin/dao`。
- 选卡/交账频拒：核 `select-chain`、一步 `finish` 与 `coverage`/`tier`/`doubles`。

## 来源与继承

- 挂 `shu-ti-handoff`，引 `dao-ti-01`；v9–v28（DAO-065–147，`[LONG_LINE=]`/`delivery_brief`/去猜词/`[judge_hook]`/外部 `oss-check`/打分校准/`card=none`/批清/`card_health`）。
