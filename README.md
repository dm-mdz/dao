# dao（0.2.1）

> **把人类专业团队的做事方法，一键搬进 AI 工作流里的规则与自我进化框架**  
> **先想清楚，再做扎实，最后靠真实结果自我纠错、越用越强**  
> [English](README.en.md) | **简体中文**

---

## 一、`dao` 到底解决什么问题？（道的三个核心要素）

直接让 AI 干大事，通常会踩进三个死坑：**想得太草率、干久了就失忆乱来、踩过的坑下次照样踩**。  
`dao` 不靠玄学提示词，而是用一套可查、可检、会自己进化的工程框架，系统解决这三件事：

1. **想的问题（规划、白板沉淀与防走样）**  
   - **项目专属白板 / 记事本**：进入多轮沟通与设计阶段时，AI 自动为当前项目建一份持续整理的白板文档——边聊边把拍板的共识、改动点和待定项去重归位，聊完那一刻整份结构化底稿就同步成型，不怕长对话遗忘或折叠丢细节；  
   - 干活前先画清流程图、岗位分工和模块对接清单，把模糊的大需求拆成大小刚刚好的步骤；  
   - 重要方案先给出一页纸结论、白底交互预览和 `A（推荐）/ B / C` 选择题，让你 10 秒就能像老手一样精准拍板，再锁成正式文档。
2. **做的问题（稳态执行、硬检查与防失忆）**  
   - **能写成自动检查程序的，绝不靠文字嘴上提醒**：把红线做成工具自动验收，核心关口禁止 AI 擅自跳过；支持配置 `[gate].require_artifacts_stages` 在进执行阶段前硬验设计依据（体层 `ti/config.toml` 默认 `["U2", "做"]`，`code-flow` 覆写为 `["做", "S4"]`，硬验非空 `design_artifacts` 或小活 `scale="small"` 配 `brief_design`），结案时 `dao finish` 与 `dao status --task` 输出 `delivery_receipt` 与 `deliverable` 交付就绪校验；  
   - **自动盯紧 AI 上下文水位**：同时监测「对话折叠次数」和「单次上下文窗口大小」，快发晕前提醒落盘，红区满 5 次按 `[context_health].block_red_start=true` 硬拦新开车次（仅合法返工 `rework_of` 或交接 `handover=true` 放行）；刚发生折叠时自动塞回不超过 2 KB 的硬事实备忘，防止「去 3 号货架买某款咖啡」被压成「去买咖啡」；
   - **防乱审与防越权**：整车次开发和真机实测全部跑通后，才拉没参与干活的独立质检**统一查 1 次**（最多 2 轮封口），只拦真阻断和安全底线，严禁越权推翻你已经拍板的审美决定；引擎层同时按 `[gate].max_rework_rounds` 与 `rework_overlap_threshold`（默认 `2` / `0.50`）对显式 `rework_of` 和隐式重叠产物双关口硬拦防绕过（`review` 即时熔断提示），拍板后再修须凭总监/用户记录的 `escalation_ref=S-*` 单轮放行。
3. **自我进化纠错的问题（真实轨迹对账、改卡闭环与模型体检）**  
   - **工具自动记账 + 言行自动对账**：AI 干活时，引擎自动记下它真实看过哪些卡、跑过哪些检查、改了哪些文件，交账时和 AI 自己汇报的清单自动核对——**对不上立刻亮灯报「言行偏差」**；  
   - **四维精准追责（连 AI 模型本身也打分）**：出了问题不瞎甩锅，先看是①规矩卡写错了、②对话太长发晕了、③工具环境坏了，还是④在绿区清醒、规矩清晰、工具正常下依然胡说八道——若是第 4 种，**系统把「模型 × 岗位能力体检表」的真实数据汇报给使用者，由你来拍板是否换更强的模型（AI 绝不私自切换已定好的模型）**！

---

## 二、3 分钟零门槛开箱（纯净本机运行，零外部服务器依赖）

无论你是老手还是第一次接触 `dao`，**不需要任何外部数据库、不需要内部服务器、不需要手改配置文件**，3 步直接开用：

### 第 1 步：一键编译安装（装在本机系统盘，稳定不掉线）

**macOS / Linux：**
```bash
bash scripts/install.sh
```
> 脚本会自动核验默认必装基准研发流 `yong/code-flow` 就绪（框架自升级 `ti/update` 也直接复用 `code-flow`，只留框架差异）、检查编译工具、在缺少本地底座时自动拉取公开的 DM v3.5.4 C11 底座（`https://github.com/dm-mdz/dm.git`）、编译并用原子替换安装到 `~/.local/bin/dao`（同时原子安装 OpenCode 只读探针 `dao_probe_opencode.py` 与批量 GUI 审图工具 `cua_batch_runner.py` 到同目录），并自动生成本机基础路径配置。

**Windows（PowerShell）：**
```powershell
powershell -ExecutionPolicy Bypass -File scripts/install.ps1
```
> 现已完整支持 Windows 原生 C11 + CMake + Ninja 一键编译、原子安装到 `%USERPROFILE%\.local\bin\dao.exe`（同步 `dao_probe_opencode.py`、`cua_batch_runner.py` 与宿主 `SKILL.md`，有 `dao-code`/`dao-video` 时一并构建安装），自动跑通 CTest 单测与卡库体检。

### 第 2 步：一键环境体检
```bash
dao --root "$PWD" doctor
```
体检会逐项确认仓库目录、本机二进制、卡库健康度、AI 宿主技能挂接状态以及「纯净本机模式」是否就绪，并直接输出一句可复制的开场语。

### 第 3 步：挂载技能（或一键注入托管 `AGENTS.md`），用一句大白话直接开工
将 `ti/skill/dao/SKILL.md` 挂进你的 AI 工具（或跑一条 `dao --root "$PWD" inject-agents` 自动向 `AGENTS.md` 安全注入托管防跑偏锚点块，受 Guard 7b `<= 18 KB` 校验，绝不覆盖你原有的个人规则），然后直接用大白话告诉 AI 你想干什么：

> **你**：「请严格按照 dao 技能，帮我做一个桌面效率小工具」  
> **AI（薄主控）**：用 2 句大白话讲清协作方式，并在同一轮顺便确认 2–3 个关键问题（绝不堆术语念经）。  
> - **一次性小活**：自动套用内置公共默认包（直接白嫖全部公共避坑规则），零配置立刻开干；  
> - **长期项目 / 新栏目 / 新书**：AI 主动问 3 个选择题，帮你一键生成专属私有偏好包，越用越懂你的习惯与红线；  
> - **全新领域（如播客、论文、教研）**：AI 自动走开新流向导（先做权威一手调研 → 搭流程、岗位与最小种子卡 → 给你 1 轮 `A/B/C` 拍板 → 过 3 道自动检查立刻开干）。

### 常见 AI 宿主一键接入（OpenCode / Codex / DeepSeek）

> **身份防串台铁律**：常驻 `dao mcp` 进程**仅给薄主控单身份使用**；所有并发子智能体统一在终端走 CLI 并显式传 `--name "<岗·名>"`（如 `--name "核心·alpha"`），杜绝共享 MCP 进程造成身份串台。

1. **OpenCode（技能挂接 + 只读 SQLite 探针自动对接）**
   - 将技能软链到 OpenCode 技能目录（把 `<DAO_ROOT>` 换成你的本机仓库路径）：
     ```bash
     mkdir -p ~/.config/opencode/skills
     ln -sfn "<DAO_ROOT>/ti/skill/dao" ~/.config/opencode/skills/dao
     ```
   - 在 `~/.config/opencode/opencode.json` 中为薄主控配置常驻 MCP（并发子体仍走 CLI `--name`）：
     ```json
     {
       "mcp": {
         "dao": {
           "type": "local",
           "command": ["dao", "--root", "<DAO_ROOT>", "--flow", "code-flow", "--name", "总监·main", "mcp"]
         }
       }
     }
     ```
   - **自动水位探针**：运行 `bash scripts/install.sh` 会顺手把 `dao_probe_opencode.py` 原子安装到 `~/.local/bin/`（与 `dao` 同目录），仓内外执行 `dao usage-probe` / `dao finish` 时自动以 `?mode=ro` 只读查询 `~/.local/share/opencode/opencode.db`（零写入、零外部依赖）。

2. **OpenAI Codex（技能软链 + MCP 配置 + 无子会话退化）**
   - 软链技能到 `~/.codex/skills/dao`：
     ```bash
     mkdir -p ~/.codex/skills
     ln -sfn "<DAO_ROOT>/ti/skill/dao" ~/.codex/skills/dao
     ```
   - 在 `~/.codex/config.toml` 中添加薄主控 MCP（仅薄主控单身份，并发子体走 CLI `--name`）：
     ```toml
     [mcp_servers.dao]
     command = "dao"
     args = ["--root", "<DAO_ROOT>", "--flow", "code-flow", "--name", "总监·main", "mcp"]
     ```
   - C11 引擎原生直读 Codex rollout JSONL 采集两块水位表；若当前 CLI 场景不支持派生或续聊常驻子会话，统一退化为**文件交接（白板 / 独立交接单 / `STATE.md`）+ 阶段边界新开独立会话**，严禁把多岗长任务硬塞进同一老会话。

3. **DeepSeek 等 128K 窗口模型自适应与双层 Harness 适配（`[harness.*]`）**
   - 在 `ti/config.toml` 中通过 `pre_compact_warn_ratio` 与 `[context_health.model_windows]` 按模型窗口比例自动计算压前整理提醒阈值（无需硬套 40 万 token 固定阈值）：
     ```toml
     [context_health]
     pre_compact_warn_ratio = 0.70

     [context_health.model_windows]
     "deepseek-chat" = 128000
     "deepseek-reasoner" = 128000
     ```
   - 128K 窗口模型达到约 70%（~90K token）时即自动亮 `PRE_COMPACT_SYNC_ADVISED` 提醒落盘白板与 `STATE.md`，与长窗口模型共用同一套红/黄/绿换班机制。
   - **双层 Harness 适配底座**：通过 `ti/config.toml` `[harness.<id>]` 注册外层编排器（`orchestrator`，如 `botflow`）与内层执行器（`runtime`，如 `antigravity_cli`/`codex`/`opencode`）；`dao start-task`、`status`、`doctor`、`usage-probe` 自动探测并输出 `active_harness`（激活适配卡列表与事件唤醒/延迟热切/角色切片能力开关），无外层编排时零报错回落 `ti/shi/public/harness/shi-ti-harness-default.md`。
   - **W3 降噪对账、锁稿门禁、R3 分级裁决与跨机账本回流**：支持 `[gate].require_design_review_stages`（`lane="light"`/`design_review_ref`）与 `dao review` 结构化 `problems[]` 复发聚类/扣分；`finish` 对账确定性过滤 `.dao/`、账本与纯 CRLF 噪声并保持全部防造假硬拦；`dao --flow ti sync` 与 `dao doctor` `cross_host_records` 只读提醒支撑多机账本无损回流（详 `ti/qi/public/dao-c/README.md`）。
   - **生产 `[gate]` R3 分级裁决与 P0 根因鉴证**：默认 `max_rework_rounds=3`/`p0_max_rework_rounds=2`/`p0_hard_ceiling_rounds=4`/`director_max_unlocks=1`/`director_max_p0_new_root_unlocks=2`、`require_structured_problem_on_fail=true` 与 `block_p2_only_fail=true`（纯 P2 退回拦 `P2_SHOULD_PASS_AND_LOG`；P1 R3 吐 `DIRECTOR_TRIAGE_REQUIRED`，P0 同根因/无鉴证/达硬顶 4 轮及 P1 R4 吐 `BOSS_ESCALATION_REQUIRED`，仅独立质检 `prior_p0_closed=true` 且全部 P0 项带与前序无交集的规范 `root_cause_key` 时路由修补专用 `[director_p0_new_root_unlock]` 并保持 `P0_TOLERANCE_FORBIDDEN`）；支持 `tolerance_ref=S-*` 显式容忍并在 `trace`/`status`/`queue`/`report` 透出活跃 `tolerated_debts`。
   - **确定性去猜词、`[judge_hook]`、外部仓 `oss-check` 与 gitlink A-5 早报（`DAO-144`）**：C11 引擎移除自然语言猜词表，统一认确定性标记与入参（`[SCALE_OVERRIDE=GRANTED]`、`[SPRINT_AUTH=GRANTED]`、`[L3-LIVE=VERIFIED]`、`[DOUBLES_AUDIT=VERIFIED_NONE]` 不绕过 `127.0.0.1`、`work_class`、`actor_tier`、`bottom_line_hit`）；`ti/config.toml` 预留可选 `[judge_hook]`（默认 `enabled=false` 零外依，支持 `DAO_JUDGE_HOOK_URL` 及纯通用 `BOTFLOW_EVAL_URL` `POST /api/v1/ai/eval` `{prompt, input, schema, timeout_ms}`，零 dao 私有字段）；`dao oss-check` 新增 `--target`/`--terms-file`/`--exclude`/`--include` 支持全树扫描外部源码仓（空树硬拦，`oss-export` 仍限 `dao` 仓）；`start-task`/`review` 对称早报 `A5_START_PROBE_UNVERIFIED` 并严格核验 `160000` gitlink 子模块。
   - **打分校准、双战线自查体检与模态槽（`DAO-147`/`190`/`191`）**：`ti/config.toml` 校准 `[score]` 防自评注水（`require_ext_for_good=true`、`self=0.15`、`doubt=50.0`、`na_penalty_below=0.0`、`long_unused_task_window=300` 配 `7d` 防突击误报下限，未用卡检测整层豁免 `势` 层）；`review`/`finish` 支持 `problem.card="none"` 隔离纯实现 Bug，`dao judge batch_filter=unmatched_attr`（默认 `dry_run=true`）支持批量清账；新增只读 **`dao self-audit`**（及 `dao report kind=self_audit`，保 MCP 44 工具不变）监测 `R1..R6_OVERDUE_OPEN_TASKS`（含 `UPSTREAM_CONVERGENCE_ALERT`）与 `L7..L8` 双战线异常，输出 `sparrow_samples[]`、`thinking_router_ptr`（指向按需 0 常驻膨胀卡 `shu-ti-thinking-router`）与 `observable_outcome_target`；`select-chain` 返回 **`upfront_self_check`** 驱动开发回合前置自查证；`[gate].modality_slots`（体层默认 `["general"]`，各业务流配置 `≤5` 个天然物理验证大类，超限/非法由 `dao check` 报 `MODALITY_SLOTS_OVERFLOW`/`MODALITY_SLOT_INVALID`）与默认提示先行 `[gate].strict_gate_proposal_check=false` 兼顾统一不变式与跨流防过拟合。

### 可选：可信局域网中心提案服（`dao serve --bind` + `DAO_HUB_URL` / `hub.json`）

> 默认仍保持 **100% 纯净本机模式**：不传 `--bind` 时 `dao serve` 仅监听 `127.0.0.1`；当 **`DAO_HUB_URL` 未设置且本机不存在 `~/.dao-local/hub.json`（`$DAO_LOCAL_DIR/hub.json`）** 时，CLI 与 MCP 执行 **0 网络 I/O**。

多台电脑协同研发时，可选在中心机启动局域网提案服，让各外机的框架缺口提案即时汇入中心机并一键销账，无需等待 `git push` 或手工 `dao sync`：

- **中心机安全启动**：生成仅当前用户可读的 0600 口令文件（`≥ 24` 字符，严禁命令行明文传口令），运行 `dao --root "<DAO_ROOT>" --flow ti serve --bind <LAN_IP> --port 8765 --hub-token-file "<TOKEN_FILE>"`（无口令拒绝监听；内置 `Host` 防 DNS 重绑定校验，可选 `--allow-host` 且禁 `*`）；跨公网或不可信网络时中心机保持默认 `127.0.0.1`，远端改用 SSH 隧道或 VPN。
- **远端机零脑裂接入**：用户显式配置 `DAO_HUB_URL="http://<LAN_IP>:8765"`（配 `DAO_HUB_TOKEN_FILE` 或 `DAO_HUB_TOKEN`）或本机 `~/.dao-local/hub.json`（`$DAO_LOCAL_DIR/hub.json`）后，CLI / MCP **仅转发提案闭环 3 工具**（`report-gap` / `queue` / `resolve-gap`）且 `dao doctor` 第 10 项 `hub_connectivity` 会探活该用户自配 Hub（其余 41 个本地执行、测审与写卡工具全留本机）；转发请求仅向该自配局域网 Hub 发送调用者请求头（角色/名字/平台/设备）与提案正文。不可达或鉴权失败直接报错退出（严禁静默落本地防脑裂，单次调用可显式加 `--no-hub` 绕过）。
- **最小权限与 0 Git 冲突**：`DAO_HUB_TOKEN` 仅放行提案 3 工具与局域网只读 Web 看板（可选 `DAO_HUB_PROPOSE_TOKEN` 进一步锁死仅可提缺口与查锁态），所有写卡、审批、侧车代理、上传与宿主机审计一律返回 `403`；Hub 仅写自有 `<HUB_DEVICE>.jsonl`（0 Git 冲突）并完整保留原调用者与来源设备（详 `ti/qi/public/dao-c/README.md`）。

---

## 三、核心架构：一眼看懂 `dao` 是怎么运转的

### 1. 哲学底座与「势库解耦」（为什么既灵活又不乱？）

`dao` 借用中国传统思想里的**「道法术器势」「一阴一阳」「体与用」**来整理成百上千条实战经验：

- **道、法、术、器 = 可查询的模块化规则库**：
  - **道（根本目的与底线）**：到底要做成什么？哪些红线绝不能碰？
  - **法（达成目的的方法）**：用什么方法路线去做？
  - **术（具体技术与实战套路）**：方法下沉淀出的具体手艺和避坑招数；
  - **器（自动化工具与硬检查）**：把固定做法直接做成程序和自动门禁。
  - 上层生出下层，下层撑起上层；出了问题精准定位到单张卡动小手术，绝不牵一发动全身。配合「钟表三针」进化节奏（器/术快迭代、法稳演进、道最重最稳），规则越用越准。
- **势（`shi/`）= 把静态规则库真正驱动起来的工作流与岗位说明书**：
  - 光有一堆规矩卡摆在库里，AI 干活还是会跳步；势层负责把“分几个阶段、配哪些岗位、哪步调体层什么工具、谁交什么给谁”写清画透。
  - **每份流程与岗位 `.md` 统一按三段顺序组织（图和文字同一份正本，永不脱节）**：① **时序图在前**（一眼看清各岗位与体层 `dao` 工具/规则库怎么交互）；② **流程图居中**（看清步骤主线与分支）；③ **大白话文字描述在后**（讲清规则边界、必读卡与异常退路）。
- **阴类写死、阳类动态查库（彻底告别流程和卡库不同步）**：
  - **阴类（固定规矩 / 硬底线 / 确定性工具步）**：流程里直接写死精确卡号与顺序，极少改动；`dao check` 自动校验防断链；
  - **阳类（创意 / 分析 / 审美 / 多方案择优步）**：流程里绝不硬抄动态方案清单，只写**「入口道卡 + 本步目的」**；干活时 AI 带着目的和本岗位身份调 `dao search`，引擎自动从最新卡库里按岗位过滤、按历史真实得分排序（高分优先、低分隐藏）并叠加项目偏好包置顶，**卡库怎么增删改，流程文档一行不用改**！
  - **阳类缺卡不卡死**：搜完确认真缺卡，登记原因先实干 → 测试与质检验真确实好用 → 工具基于真实轨迹半自动生成试用草稿，审批准入。
- **正式复用与临时变通分开**：长期复用的标准流程放在正式目录；临时一次性、反复变动的活由管理者在 `tmp/` 临时目录现写临时流程，用完即止，不污染正式规则库、不进开源导出。

### 2. 双正交「3×3 继承模型」

系统同时支持两套互相独立的三层继承，改差异不用抄全文：

| 继承维度 | 三层优先级（由高到低） | 作用说明 |
| --- | --- | --- |
| **纵轴：业务特化层** | **`L2 具体系列/子端/分卷` → `L1 项目/栏目/风格包` → `L0 通用默认包`** | 最多 2 跳继承（严禁第 4 层 L3 防套娃），一次性小活直走 L0，正式项目建 L1/L2 |
| **横轴：可见性范围** | **`private`（个人/本机私有）→ `protected`（团队受保护，不开源）→ `public`（公共开源基线）** | 决定谁能看、开源导出拦什么，同名配置按私压公覆盖 |

- **冲突覆盖口诀**：先按业务由细到粗（`L2 → L1 → L0`），同一层内再按可见性由私到公（`private → protected → public`）。

### 3. 四大角色维度 + 四级调度术语（流水线 / 出版本 / 车次 / 车厢）+ 弹性阵型

所有业务流与框架自身升级，统一按四大角色维度协作（不再区分 Agent 与 Bot），**层级最多 3 级，调度策略归 `dao` 规则（外层软件保持自由）**。全仓统一采用四级调度术语：**流水线（Pipeline，通道层，常态单线多车次错峰接力，重型多车次可扩至 `≤ 4` 位领域架构师） → 出版本（Release Train，出包层，常态满 3 车次封箱出 1 版并过发版前整机终审） → 车次（Train，范围冻结与验收单元，开工后仅 P0a/P0b/P0c `WIP ≤ 1` 或合法 `pre-S5a` 置换前移 Event B 可插队，排车前按 P1+小 P2 配比防饥饿，详 `shu-ti-dynamic-scheduler`） → 车厢（Carriage，同车次零重叠并行施工单元，`≤ 15` 文件）**。同时实行双池编制（跨车次高频复用岗固化进常驻核心池吃热缓存、严禁退场；突发峰值或一次专项用弹性临时池用完即退，同职能分身连续 `≥ 2` 车次或同周期跨 `≥ 2` 次拉起提议晋升常驻，单车次兄弟峰值豁免）与模型按需动态定档（框架 100% 厂商/档位中立，由 C11 门禁 M3 硬拦 `ti/*/public/` 模型 SKU 硬编码，运行态严禁 AI 私切模型）；分 Mode A 常态甜点（默认并发 `≤ 5`、事件看板跨车次与弹性分身 `≤ 7`）与经用户明批记白板的 Mode B 冲刺模式（白名单可放宽至 `≤ 9`，里程碑收口自动回落常态）；两模式均硬锁反过度碎拆下限（`< 3` 文件/`< 200` 行/`< 8` 轮禁拆）、单机重构建 `≤ 2`、4 类 `N=1` 串行兜底（含同单/同车次终审 `N=1`；冷盲终审首选复用常驻独立 QA 执行 `Clean Fresh Session` 重建并保留全局红线、同单 R2 续聊禁二次 Clean，仅常驻忙且目录零交集多纵线/独立小修按需弹性并发 QA 分身），以及非对称双通道（上行电报体英文、下行老板核心原话与红线经 `dao settled(scope=全局)` → `active_redlines` 无损穿透）与事件优先/低频兜底防僵死机制（详 `fa-ti-orchestrate` / `shi-ti-harness-default`）：

1. **薄主控（唯一顶层 · 用户助理）**：听懂需求、分流定档、维护白板、5 节点双行看板透明播报（详 `shu-ti-dynamic-scheduler`）、跨域契约仲裁与**先审后批做拍板（不亲自下场改卡写盘、不做问题单中转瓶颈，但须守四锚点闭环防沦为纯对话路由器）**；
2. **纵向领域架构师 / 主创（管本域「想 + 做」）**：中/大活按业务或技术域切 1–3 条纵线（重型多车次可扩至 `≤ 4` 位领域架构师，测试总/质检总全局各唯一 1 人，单二级直管建议 `≤ 7` 硬顶 `≤ 9`），各领域架构师直管本域详设、产后设计一致性把关、通过 Lookahead 预排队列（每常驻执行线常备 `≥ 1` 项已冻契约独立待办）以有效过审吞吐为唯一导向、按队列准入与物理硬闸动态调度（微/小单豁免、0 百分比占用目标、按三池清晰分工与白名单记账，排空期只盯验核积压，池空或合法栅栏不造假活，详 `shu-ti-dynamic-scheduler`）并直收测试第 1 轮域内缺陷闭环；严守**双条件分流与反倒挂红线**（高上下文架构师即便直管 `≤ 3` 人也控常规执行保纯净；轻职能 `≤ 3` 人组长实行 `30%–40%` 统筹 + `50%–60%` 下场主干兼统筹）；
3. **执行池（管「做」）**：按**独立边界即准入 + 交接即释放无缝接力**（同车次并行车厢零交集直入并发、交出不可变产物/快照即刻接下一独立棒禁坐等，遇打回按返修优先抢占切回原会话吃热缓存）与独立小修并行推进（内嵌小修基于常绿主干拉独立 Worktree 快修、先绿先合、后合负责 `rebase` 解冲突并重验）；仅跨 `≥ 3` 条纵线且存在复杂运行时集成时按需启用**独立「串联集成岗」**；
4. **监督线（管「验」，绝对独立）**：拆清**测试岗（QC）**（自主跑真机实测、域内缺陷直通对应领域架构师）与**质检岗（QA）**（同单/同车次测通后由独立 0 压缩只读视角**统一查 1 次**，最多 2 轮封口——**首选复用常驻独立 QA 执行 `Clean Fresh Session` 重建并留全局红线、同单 R2 续聊禁二次 Clean**，仅忙时零交集纵线/独立小修按需弹性派生 QA 分身，出版本封箱前统一过**发版前整机终审**）。

**干活前按客观体量自动匹配阵型（反过度设计与反碎拆）：**

| 体量档位 | 客观判定条件 | 启用阵型（常态 Mode A / 明批冲刺 Mode B） |
| --- | --- | --- |
| **小活（微型）** | 仅 1 个岗位/模块 + 改 `≤ 2` 个文件（或 `≤ 1` 章 / `≤ 3` 镜）+ 无跨模块对接 | 严格 `N=1`：薄主控直派 **1 个执行 AI** 出 10–30 行简设 → 过 1 次「前置三合一轻量审」→ 实测 → 收尾 1 轮独立审（禁 0 审计；仅纯只读/纯注释格式/单行错别字免审），严禁拆多子体 |
| **内嵌独立小修** | 活跃车次进行中出现与主线解耦的局部缺陷或微调 | 基于**常绿主干**拉独立 Worktree 快修，跑通真 `dao` + 测试 + 独立 0 压缩 QA（首选常驻 QA Clean 重建）后**先绿先合**直入主干；后续大分支遇冲突由后合入方 `rebase` 解冲突并重验 |
| **中型（单域/常规车次）** | 涉及 2–3 个岗位/模块，或并行 2–3 个执行 AI，单一领域可一眼看清 | **1 位纵向领域架构师 / 域负责人**直管本域想+做并按反碎拆下限派车厢（常态 `≤ 5`）；QC 域内缺陷直通该负责人；测通后首选常驻 QA Clean 重建统一 1 次独立质检 |
| **大项目 / 多车次流水线** | 涉及 `≥ 4` 个模块/端，或 `≥ 2` 条纵线并发，或 `≥ 3` 处跨模块对接点 | 2–3 位（重型可扩至 `≤ 4` 位）纵向领域架构师冻结跨域契约按**单线多车次错峰接力**推进（双池编制 + 常态 `≤ 5` / 看板 `≤ 7`，老板明批冲刺可放宽至 `≤ 9` 收口自动回落）+ 按需启用串联集成岗（`≥ 3` 域复杂集成）+ 首选常驻 QA Clean 重建（忙时弹性分身）+ 出版本封箱**发版前整机终审** |

> **反裁剪与防 0 审计铁律**：三档分流只裁人手与重型文档，无论大中小**永不裁设计、测试、真验与防 0 审计**（仅纯只读/纯注释格式/单行错别字三类零行为变更免审），严禁因质疑流程过重而迎合砍底线。

### 4. 改卡规矩与顶层宏观维护工具：都有哪些工具、分别由谁操控？

除了干具体业务时一线 AI 用的查卡/选卡/交账工具外，维护整个 `dao` 框架本身的**顶层宏观工具**严格按角色分权触发，绝不乱伸手：

| 工具类别 | 具体工具（命令） | 谁来触发操控 | 什么时机触发 |
| --- | --- | --- | --- |
| **1. 安装、体检与锚点注入** | `install.sh` / `install.ps1`（装到系统盘）、`dao doctor`（一键体检）、`dao check-vars`（变量检查）、`dao inject-agents`（注入托管 `AGENTS.md` 锚点，Guard 7b `<= 18 KB`） | **用户**（首次装机） / **体·开发**（升级后同步） | 首次安装、换电脑、或框架升级后刷新 |
| **2. 框架加锁与既定事项** | `dao lock` / `dao unlock`（`ti/data/dao.lock` 框架加锁/解锁防菜 AI 改毁）、`dao settled`（登记/撤回已拍板既定事项） | **仅用户**（或薄主控附用户原话转达） | 平时跑业务保持加锁；仅进入框架升级时临时解锁，落盘后立刻重锁 |
| **3. 宏观巡检、归因与体检** | `dao queue`（查积压信号/触发器/待批项）、`dao self-audit`（双战线自查体检）、`dao judge`（裁决归因/关问题单）、`dao report`（变更汇报与体卡统计）、`dao export`（汇出分期大表）、`dao model-stats`（模型×岗位体检打分表）、`dao replay`（历史回放调参） | **薄主控**（车次收口必查并汇报用户） / **体·设计**（做升级分析） | 每个车次或发版列车收口巡检、排查共性坑、或评估模型能力时 |
| **4. 建流、提案销账、审批与落盘** | `dao init-flow`（开新业务流）、`dao report-gap` / `resolve-gap`（MPSC 跨流提案上报与 U5 销账）、`dao draft` / `batch-draft`、`dao approve`（先审后批签发凭证）、`dao write`（凭凭证原子落盘） | 业务仅 `report-gap`（私有包 `draft`）；**体·开发**起草与凭批落盘；**薄主控 / 用户**按分级表 `approve` 并 `resolve-gap` | 进入框架自升级流程（`update/`）；严格**先审后批、拍板不写盘**（框架自身/合并删卡/新建结构/道法中重改必报用户拍板） |
| **5. 全仓体检、关联守卫与开源导出** | `dao check`（卡库+目录+Mermaid 卡号+校准 6 层体积门禁与 48 KB 级联硬顶+`--prose-audit` 只读 `>900B` 长行诊断）、`dao couple-check`（`LINT.IfChange/ThenChange` + `ti/coupled.toml` 关联防漏改）、`dao oss-check` / `dao oss-export`（三档开源白名单体检与导出）、`dao sync`（跨机账本同步）、`dao serve`（本地离线网页大屏）、`dao mcp`（多流工具服务） | **体·开发 / 体·测试 / 体·质检**（每次改完必跑检查）；**用户**（看网页大屏或准备发开源版） | 每次改卡/改引擎后必检、跨机同步、查看看板或导出开源版前 |

- **加锁保护底线**：加锁只锁框架规则、源码与配置本身，**完全不影响日常查卡干活、自动记轨迹、交账和提改进提案（框架规则与能力缺口统一走 `dao report-gap`，仅项目私有偏好包走 `dao draft`）**；加锁期间不仅工具层硬拦截框架写入（且不对 AI 开放自解锁），`AGENTS.md` 规则同样禁止 AI 用普通文件编辑工具绕过工具直改框架，一切修改一律上报给人决定，未获授权严禁推送远端仓库。

---

## 四、工程底座与目录结构

### 1. 纯 C11 单二进制引擎（零外部运行时依赖）

核心引擎基于自有跨平台 C11 底座 **[DM v3.5.4](https://github.com/dm-mdz/dm.git)** 构建（直接复用 `public/ext` 的 `json`/`proc`/`http`/`crypto` 扩展），单文件静态链接，支持 macOS / Linux / Windows 原生编译：

| 工具 | 源码位置 | 职责简述 |
| --- | --- | --- |
| **`dao`（体层核心引擎）** | `ti/qi/public/dao-c/` | 卡库与 Mermaid 卡号体检（校准 6 层体积阈值：`dao 9/11 KB`、`fa 11/13 KB`、`shu 12/14 KB`、`qi 14/16 KB`、`shi_flow 15/18 KB` 纯正文不含 Frontmatter 与 Mermaid `<= 10 KB`、`shi_pack 10/12 KB`、4 层级联 `<= 48 KB` 硬顶、`size_exempt = 0` 常态基线）、`40+` 全量治理工具、CLI / 稳态多流 MCP / 本地离线网页（`dao serve`）与可选可信局域网中心提案服（`--bind` + `DAO_HUB_URL`）、设计依据入场门禁（`require_artifacts_stages`）、红区新开车次硬拦（`block_red_start`）、R3 总监分级裁决与 `tolerance_ref` 显式容忍债汇总（`tolerated_debts`）、交付回执与就绪校验（`delivery_receipt` / `deliverable`）、一步选卡链（`select-chain`）、多卡打包同步（`batch-draft` → `approve` → `write`）、框架加锁与托管 `AGENTS.md` 注入（`lock` / `inject-agents`）、自动水位双指标预警与折后胶囊、真实轨迹与言行自动对账、「模型 × 岗位」打分表、三档开源白名单导出（`oss-check` / `oss-export`）、一键环境体检（`doctor`）与开新流脚手架（`init-flow`） |
| **`dao-code`（软件研发器）** | `yong/code-flow/qi/public/dao-code/` | 可选研发增强服务：文档审阅归档、用例与问题单全生命周期管理、外部门禁调度（纯净本机模式下无需启动即可完整跑通 `code-flow`） |
| **`dao-video`（视听制作器）** | `yong/video-flow/qi/public/dao-video/` | 视听确定性检查工具：画面规则、素材黑名单、字幕字级核对、交接核验、费用对账与成片总门禁 |

### 2. 仓库目录一览（体用分离 + 三档隔离）

```text
dao/
├── README.md / README.en.md                             # 中英文总纲（100% 大白话）
├── scripts/install.{sh,ps1}                               # macOS/Linux 与 Windows 一键编译、原子装系统盘与初始化变量
├── .githooks/                                           # 提交规范与推送检查钩子（纯净本机模式自动优雅降级）
├── ti/                                                  # 体层（跨领域通用，100% 行业中立）
│   ├── config.toml                                      # 全局统一配置正本
│   ├── coupled.toml                                     # 强关联文件防漏改配置（配合 dao couple-check）
│   ├── skill/dao/SKILL.md                               # 体层通用 AI 技能正本
│   ├── {dao, fa, shu, qi}/{public, protected, private}/ # 通用原则、方法、做法与 C11 引擎源码
│   ├── data/records/                                    # 体层自身升级账本（--flow ti）
│   └── shi/{public, protected, private}/                # 体层流程与通用角色骨架
│       ├── shi-ti-lead.md                               # 薄主控总入口（位于 public/ 顶层）
│       ├── entry/                                       # 刚打开怎么分流（冷启路由）
│       ├── base/                                        # 通用四维角色与一线干活基线（供全流继承）
│       ├── harness/                                     # 多 Harness 宿主适配包（L0 默认兜底 + L1 平台包，≤2 跳）
│       └── update/{shi-ti-update-flow.md, roles/}       # 框架自升级差异流程（复用默认必装 code-flow，只留 5 项框架硬差异）
└── yong/                                                # 用层（五流并行，按行业隔离）
    ├── code-flow/                                       # 软件研发流（默认必装基准研发流）
    ├── video-flow/                                      # 视频制作流
    ├── novel-flow/                                      # 长篇小说创作流
    ├── ops-flow/                                        # 全域运营与情报流
    └── theme-flow/                                      # 全设备视觉皮肤与主题流
        ├── README.md / config.toml / skill/<flow>/SKILL.md
        ├── {dao, fa, shu, qi}/{public, protected, private}/
        ├── data/records/                                # 本业务流内置本机账本（JSONL）
        └── shi/{public, protected, private}/
            ├── workflow/{shi-<flow>-workflow.md, roles/}# 正式流程图、时序图与岗位说明书
            ├── pack/                                    # 3×3 偏好包（L0 公共默认 → L1 项目 → L2 子项）
            └── tmp/                                     # 一次性临时流程（仅放 protected/private，绝不开源）
```

> **三档开源铁律**：`public` 100% 项目与品牌中性、直接对外开源；`protected`（团队内部/外部原料 `lib/`）与 `private`（本机配置/私有项目包/`tmp/`/真实账本 `data/records/`/`ti/data/dao.lock`）只留私有仓，由 `dao oss-check` 与 `dao oss-export` 自动强拦，绝不外泄。

---

## 五、高频实用命令速查

```bash
# 1. 一键安装、环境体检、框架加锁与极简 AGENTS.md 注入
bash scripts/install.sh          # Windows: powershell -ExecutionPolicy Bypass -File scripts/install.ps1
dao --root "$DAO_ROOT" doctor
dao --root "$DAO_ROOT" inject-agents --target ./AGENTS.md
dao --root "$DAO_ROOT" lock     # 解锁用 unlock（防菜 AI 乱改框架）

# 2. 卡库、目录、Mermaid 卡号、大卡体积与关联防漏改体检（要求 0 错误；全五流+体层一键 check --all-flows）
dao --root "$DAO_ROOT" check --all-flows
dao --root "$DAO_ROOT" --flow code-flow check --prose-audit
dao --root "$DAO_ROOT" --flow video-flow check
dao --root "$DAO_ROOT" --flow novel-flow check
dao --root "$DAO_ROOT" --flow ops-flow check
dao --root "$DAO_ROOT" --flow theme-flow check
dao --root "$DAO_ROOT" couple-check   # 检查 LINT.IfChange/ThenChange 锚点与 ti/coupled.toml 关联组防漏改

# 3. 岗位查卡、看卡（自动按岗位过滤；--all-roles 看全库；--expand-must 打包看必读卡）
dao --root "$DAO_ROOT" --flow code-flow --name "核心·alpha" search "内存安全"
dao --root "$DAO_ROOT" --flow code-flow --name "核心·alpha" view dao-code-truth --expand-must

# 4. 低摩擦用卡闭环（一条命令选齐四层链 + 一步交账 + 自动轨迹与水位采集）
dao --root "$DAO_ROOT" --flow code-flow --name "核心·alpha" select-chain cards='["dao-code-truth","fa-code-verify","qi-code-build-gates"]' reason="核心模块实测验证"
dao --root "$DAO_ROOT" --flow code-flow --name "核心·alpha" finish achieved=达到 effect=5 result="单测与真机验证全过" outputs='["src/foo.c"]'

# 5. 查看待处理队列（含静默信号）、模型×岗位能力体检表、多卡打包同步
dao --root "$DAO_ROOT" --flow code-flow --role 总监 queue section=triggers include_quiet=true
dao --root "$DAO_ROOT" --flow code-flow model-stats
dao --root "$DAO_ROOT" --flow ti batch-draft --from-git dao-v5 --what "0.2.1 升级" --root-cause "补齐实证缺口" --level 中 --episode dao-021

# 6. 启动本地离线网页大屏（127.0.0.1，含流程图渲染、卡片墙与模型打分看板）、可选局域网提案中心服或全量多流 MCP
dao --root "$DAO_ROOT" --flow code-flow serve
dao --root "$DAO_ROOT" --flow ti serve --bind <LAN_IP> --port 8765 --hub-token-file "<TOKEN_FILE>"
dao --root "$DAO_ROOT" --flow code-flow --name "总监·mac" mcp

# 7. 三档开源白名单体检、干净导出与一键开新业务流
dao --root "$DAO_ROOT" oss-check
dao --root "$DAO_ROOT" oss-export /tmp/dao_oss_release
dao --root "$DAO_ROOT" init-flow podcast-flow --title "播客制作流" --roles "策划,录制剪辑,测试,质检"
```

### 关联防漏改极简用法（`LINT.IfChange/ThenChange` + `ti/coupled.toml`）

- **文件级分组**：在 `ti/coupled.toml` 用 `[couple.<id>]` 声明必须同步评估的文件组（如 `ti/config.toml` 与 `README.md` / `README.en.md`）。
- **段落级锚点**：在强耦合段落前后加 Google 式注释，改了一侧却漏改另一侧时 `dao couple-check` 自动提醒：
  ```markdown
  <!-- LINT.IfChange(code_qa_gates) -->
  ...需要与配套文件保持同步的核心条款...
  <!-- LINT.ThenChange(yong/code-flow/shi/public/workflow/roles/shi-code-team.md:code_qa_gates) -->
  ```

- **五大业务流详细入口**：[软件研发流 `code-flow`（默认必装）](yong/code-flow/README.md) ｜ [长篇小说创作流 `novel-flow`](yong/novel-flow/README.md) ｜ [视频制作流 `video-flow`](yong/video-flow/README.md) ｜ [全域运营与情报流 `ops-flow`](yong/ops-flow/README.md) ｜ [视觉皮肤与主题流 `theme-flow`](yong/theme-flow/README.md)
