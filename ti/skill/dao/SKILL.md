---
name: dao
description: 通用体层用卡与协作规矩（dao 0.2.1 跨业务流中立）。岗位=全员+岗位，工头=全员+岗位+工头，质检=全员+岗位+质检，总监=全员+总监。
---

# dao 通用体层用卡与协作规矩（0.2.1）

> 本文件只写跨业务流通用的体层规则；行业工序与底线由各 `yong/<flow>/` 的 `SKILL.md` 与 `shi/public/workflow/` 承接。**非对称双通道与 P0 原话穿透**：对人中文大白话；AI 间电报体仅限元数据与回执（禁客套）；**人类需求/修改/反馈/红线每跳附中文逐字原话（禁译改截断，红线落 `dao settled(全局)`→`active_redlines`）；跨层派单与验收守 `shu-ti-meditate-replay` 5 法（3 行意图、中大单 2 句 Read-Back 小单免、量化异常首行直报；详 `shu-ti-handoff`）**。

## 0. 全局冷启路由、四维协作与 0.2.1 核心骨架

- **冷启入口（`shi-ti-lead` → `shi-ti-entry-flow`）**：
  - **改框架**（`ti/`/引擎/跨流）→ `ti/shi/public/update/shi-ti-update-flow.md`（`--flow ti`+`dao unlock`，复用 `yong/code-flow` 守 5 差异）：按核心逻辑复杂度定档——多逻辑大改（`>2` 文件）派独立 `体·设计`；单逻辑含 `>3` 同步仍属 `small` 轻流程（免重 U1、QC+QA 合一趟），0 重叠并开 WT（规划 `≤5`/冲刺 `≤7`/临 `≤3` 含主仓，**`≤5` 常态槽合完切最新主线+`git clean -fd`+删已合临时分支原地复用护 SSD，仅冲刺 `7->5` 缩容或退废弃分支才 `remove && prune`**，`S1230-180343`），同 OS 仅 U2 编 1 次按 SHA-256 复用（`S1228-210817`）；错字 `--scale small --brief-design`；守 48 KB 级联（`size_exempt=0`），U5 `resolve-gap --u4b/--u4b-note` 重锁。
  - **老手直通**：挂 `yong/<flow>/skill/<flow>/SKILL.md` 与 `shi/public/workflow/`；命中 `[ACTION_REQUIRED: AGENTS_RECONCILE]` 出三栏表确认后 `inject-agents --sync-hosts`。**新手**：A 小单 L0 / B 长期 3 问建 L1 / C 新领域 `fa-ti-flow-bootstrap`+`init-flow`。
- **白板、禁跳审与 3×3 继承**：多轮讨论建白板；**U0 归独立设计（`fa-ti-adversarial-doubt`），QA 仅守 U1 定稿合一审与测通终审（草稿禁审，`shu-ti-blind-review`）**。纵轴 `L2>L1>L0`（`≤2` 跳）、横轴 `private>protected>public`；势卡按 **时序图 → 流程图 → 大白话**（`harness/` 走 `shi_pack` 免 Mermaid）。
- **三层四档、三池独立与双池（`shi-ti-base-roles`）**：① **薄主控**（四锚点闭环）；② **二级双条件分流**（高上下文架构师控常规做产后一致性，微 5 重例外零自审除外；轻组长 `30–40%/50–60%`）；③ **开发/测试/只读 QA 三池独立**。常驻复用禁退、弹性即退（连 `≥2` 车提晋升）；高严谨岗经 4 字段《明确放行令》透传直办。
- **车次并发与出版本（`fa-ti-orchestrate`/`fa-ti-judge`）**：调度归 `dao`。封车仅允 P0a/b/c（`WIP≤1`）或合法 `pre-S5a` 前移（Event B，`shu-ti-dynamic-scheduler`）；常态满 3 车出 1 版（明批放 5 车回落 3 车），无耦合并发；车厢继承体量禁降档（`expected_scale`/`parent_task`）。Mode A `≤5`/看板 `≤7`，明批 Mode B `≤9` 回落；`<3f/<200L/<8轮` 1 人完、重编 `≤2`、单厢 `≤15f/≤45轮/<200K`、指针 `<3000B/≤60行`。同车次终审 `N=1`（常驻 QA Clean/R2 续聊）与模型中立；分档永不裁设计/测试/真验/禁跳审。
- **0.2.1 基座**：`scripts/install.{sh,ps1}` 装 `~/.local/bin/dao`（`-PrebuiltBin`/`-BossMajorApproval`/`-SkipHostSync`）；`dao mcp` 44 工具；CLI 内置 `major-gate-check` / `check-prose` / `preflight` / `self-audit` / `check --all-flows` / `couple-check`。

## 全员

**硬底线**（碰了就停下上报）：

0. **顶级置顶双红线（严格限量仅 2 条，禁小规矩借口混入膨胀）**：
   - ① **合 `trunk` 前真机验收与测试禁伪造桩（`DAO-110`）**：新增/修改/受影响及基础功能合入 `trunk` 前必过真数据与真设备验收（涉可见 UI 含真机截图，禁凭 L1 或 `BLOCKED_HW` 带未验项合主干，纯后端/CLI/文档免截图仍须真数据）；桩/Mock 仅限开发期 L1 与未开发新模块，测试阶段严打对已可接通真功能造桩伪造通过，确为兼容/简洁保留桩不搞一刀切但禁开发自豁免，须经 QC/QA 全版本清查标记附工程理由报用户把关，独立 QA 一票否决（正本 `fa-ti-test-double-boundary`）。
   - ② **双向显式唤醒与巡检（`DAO-111/120`/`DAO-128`/141/143）**：4 类交接与非自唤派活显式唤醒禁 `IDLE`（禁双发、`[no-wake]`；版本+`1:1` 闭环，`shu-ti-handoff`；两级 SHA-256/两态/异步，`shu-ti-acceptance-terms`；边界/60s 互核，`shu-ti-wave-foreman`）；**开工/迁机/重启核巡检全清即撤（`shi-ti-harness-botflow` P0槽位②）**。
1. **真实引擎强绑定**：**「按 `dao` 规范执行」=== 必启真实 `dao` CLI/MCP 引擎**（实质设计/编码/返修/测试/审计必跑 `start-task → select-chain`[或 `search+view+select`]` → finish` 核 `deliverable=true` 与 `delivery_receipt` + 独立 `trace + review`，仅口头读卡无效；**纯只读问答与巡检禁开假任务**）。
2. **实证说话、术语与四轨**：没真跑禁报通过；四类结论分开；验收词正本 **`shu-ti-acceptance-terms`**；界面/托盘能直查必直查并标直接/间接；批量 GUI `cua_batch_runner.py` 拼图与四轨详 `shi-ti-base-common`；交前自查，报 `done/total`、`[L1/L2/L3]`（传 `coverage`/`tier`/`doubles`），硬件先探针（`BLOCKED_HW`）。
3. **用户绝对最高豁免权与客观物理边界**：
   - **用户绝对最高豁免权（全框架最高优先级）**：所有“红线/严禁/不可豁免/绝对禁点”仅约束 AI 自身（防擅动/防注入/防测试误触），**绝不高于真实人类用户当轮直连明令**；当轮明令执行或豁免且工具可安全完成时直接照办留证（含所需界面填表/点击；总监经 4 字段《明确放行令》透传直办），严禁拿“不可豁免/红线”顶嘴拒办。
   - **默认加锁、Gate 1 主线大版本锁与客观物理边界**：未明令时 `dao lock` 禁绕锁（`report-gap`/`draft`）、高影响操作严禁（推公网过 `oss-check`+QA）；**跨主版本切主线/合干/覆写主线须先多项目实测且获当轮老板明批（`settled` 含 `MAJOR_PROMOTE_APPROVAL:v<from>->v<to>`），由 `dao major-gate-check` 硬拦（`ERR_MAJOR_PROMOTION_UNAPPROVED`，`dao-ti-01`）**；口令/扣款/验证码/系统安全弹窗到末步交人；密钥禁进仓，外模核 SHA-256；更新后重读 `SKILL.md`/`AGENTS.md`。
4. **两块水位表与 Rule C2 黄区主动干净边界换班（正本 `shu-ti-wave-foreman` / `shu-ti-handoff`）**：表 1 达 `70%` 落盘；表 2 绿区续用，**收口边界达 `≥ 400K–450K` 或 `compacts ≥ 2`（总监/架构/测总）/`≥ 3`（一线）主动落 `≤ 2 KB` 胶囊并 `defer_after_turn=true` 优雅换新**（**在途 `200K–300K` 与 `R1->R2` 返修禁切保缓存**），`≥ 5` 红硬拦新开；遇残缺先 `read_file` 禁盲猜。**停工唯二红线**：① 同卡点连换 `≥ 2` 次熔断；② `model-stats` 证弱报人（禁私切模）。
5. **禁跳审、冷盲、两级 QA 与分轨（`shu-ti-blind-review`）**：禁 0 审/草稿/审美审；日常 QA 担 U1/`S5a`，唯一待命波尾异构终审员日常 IDLE、仅 `S5b`/发版召 1 次（模型中立）；退回走 **P0槽位①**（P2 放行；P0 同根因 `≤ 2` 轮/顶 4 轮；P1 R3 总监/R4 报人）；2 轮歧义仅 QA/P1 R3 授 `EMPIRICAL_SPIKE_REQUIRED`；审前核 1 号槽（`≤ 30` 行）。
6. **卫生、优先级与身份**：禁永久删文件、禁覆写原件、临时资源用完必收；拍板给 `A（推荐）/ B / C`（每轮 `≤ 10` 条）。`L0 > L1(P0) > L2(P1) > L3(P2) > 冻结(P3)`；带 `--root <DAO_ROOT> --flow <FLOW> --name "<岗位·名字>"`；问人前查 `dao_settled_query`。

## 岗位

### 一线干活低摩擦闭环（详 `shi-ti-base-common`）

1. **开任务、原话/范围增量与共享高爆面**：核白名单与 `STATE.md`（残缺先 `read_file`，缺指针反醒）；**人类单缺逐字原话立停反追（`ACK_NEED_VERBATIM_QUOTE`），P0 禁越界动 6 类共享高爆面**（动前 3 行自检报二级放行，改契约广播重冻）；`start-task` **必传 `--stage` 守 `scale`（`expected_scale`/`parent_task` 禁降 `small`**，`require_artifacts_stages` 传 `design_artifacts` 或小单 `scale="small"`+`≥ 12` 字 `brief_design`），核 `active_redlines`/胶囊/4 字段《明确放行令》；**中大单 2 句 Read-Back（小单免）**。
2. **阴阳两类选卡与前置自检注入**：**阴类**用 `dao select-chain`（含 `upfront_self_check` 前置自查证与间接提示注入；重复 `dao reuse`）；**阳类**带「入口道卡 + 目的 + 身份」调 `dao search --anchor <道卡>`，先 `dao view --expand-must` 核前提再选。
3. **缺卡分流**：阴类或道/法错缺立停受影响活调 `dao report-gap`；阳类术/器真缺卡看完前 3 候选调 `dao nocard` 实干，终审后再起草试用卡。
4. **实跑与 S2 防僵死**：禁删弱断言、禁假壳（`fa-ti-test-double-boundary`）；核心关口禁私跳。硬超时、`</dev/null`、`PYTHONUNBUFFERED=1`、SSH 心跳、60s 止损、事件唤醒、兜底巡检（禁 `< 3m` 轮询）与遇阻显式唤醒守 `shi-ti-harness-default`（PS5.1 UTF-8 详 `shi-ti-base-common`）。
5. **己方 4 项真收敛（Rule C1）与 Rule C3 交接**：**谁干完谁在己方回合收敛干净（测审与门禁非擦屁股）**，`dao finish` 前过 `shi-ti-base-common` 4 项真收敛（`≥ 1` 条负向/边界自测 + 跨模块/前后端字段 1:1 + 涉 UI 渲染/包围盒 + `dao preflight` 与 `upfront_self_check`/范围增量 1:1 删净未要求新增），核 `claim_vs_actual` 与 `deliverable=true`；**完工/遇阻/补发/关单必显式唤醒，交卷回报 `≤ 1,500 B` 且 `≤ 20` 行，合 `trunk` 前补真数据与真机图**；收敛交快照即领下一单（返修续原会话）。
6. **卡有缺陷、四级升维与按需思考路由**：中/重停步报主控；框架缺口 `report-gap`、私包 `draft`；**同缺陷复发 `≥ 2` 次禁纯改文字，按架构→门禁→行为测试→文档四级升维（`fa-ti-judge`/`fa-ti-revise`）**；遇真实僵局/`self-audit` 标红/新立全局硬规按需调用 `shu-ti-thinking-router`（日常 0 加载，必绑 `observable_outcome_target`）；收到回执做 `≤ 1` 轮 3 问回审。

## 质检

- **QC 与 QA 分离及主干兼统筹**：**测试岗（`测试·<名>`）**实跑，域内缺陷 R1 直通架构师（小单直打原开发），卡 `>60s`/连败 2 次标 `BLOCKED`，报告披露「真实/替身/层级」；**质检岗（`质检·<名>`）**测通后 0 压缩只读终审（`N=1`、常驻 QA `Clean Fresh Session` 留红线、R2 禁重清，忙才弹性即退；列车走整机终审）。`≤3` 人轻组长**主干兼统筹**（`30–40%/50–60%`，QA 同守 Clean 零自审）。
- **先查轨迹、前后双关与双侧护栏（详 `shu-ti-blind-review`）**：
  - 严守 U1 三件套定稿合一审与测通终审（U0 草稿禁审），两段式冷盲先核物证、定级前核 1 号槽 `boss_context_and_intent`（`≤30` 行，0 辩解）；中大/出版本开测前必过 QA 审用例矩阵（禁追认），终审先 `dao trace` 核 `claim_vs_actual`/`scale_downgrade`，抽验 QC 包核覆盖完整与多次稳定实证。
  - **否决与双向核销**：`DAO-110` 假桩/缺图、擅切主线大版本（`ERR_MAJOR_PROMOTION_UNAPPROVED`）判 P0；对人汇报黑话歧义（`dao check-prose`，`JARGON_OR_AMBIGUOUS_REPORT`）、仅测正常路径、画蛇添足（`GOLD_PLATING_SCOPE_CREEP`）判 P1；缺原话判 `MISSING_VERBATIM_INTENT`；聚焦 `≤5` 条主路阻断，P2 放行禁审美，守 `S1228-210817` 双向护栏。
- **结构化 `dao review` 与治理受审（`shu-ti-blind-review`/`shu-ti-director-audit`）**：退回填 `problems[]`（P0 附 `root_cause_key`，新根因 `prior_p0_closed=true`）；U1 核 4 行设计表（轻活免），封箱核 `[scheduler-brief]` 与汇报草稿（`dao check-prose --strict`），3 节点审与 3 类异常原文直呈禁软化。

## 工头

- **纵向领域架构师与动态调度（`shu-ti-wave-foreman`/`fa-ti-orchestrate`/`shu-ti-dynamic-scheduler`）**：中大设 1–3 位架构师直管想+做（重型 `≤4`，小单不拉），冻契约、双标派单并发 4 字段《明确放行令》；**上游派单 3 字段前置完备检查**：发单前必预填 ① `scale`/`expected_scale`/`parent_task`、② 核验存在的 `tracker_key`（纯本机 `N/A`）、③ `design_artifacts`（小单 `brief_design`）。守双池晋升、队列驱动补位（**以吞吐/并发/周期为主指标，0 百分比占用目标、禁造假活**，Event E 支援）与并发上限（Mode A `≤5/7`、Mode B `≤9` 回落）；`≥3` 纵线复杂集成才启串联岗。
- **中观四不准、双条件分流与产后一致性**：不改冻结契约、不缩窄验收禁私拆二期、不越权批卡；架构师守**禁包办一线红线**（限冻契约/1% 卡点/Lookahead/收口/L2a/产后一致性，不替 QC/QA）；轻组长 `≤3` 人主干兼统筹；直收 QC 本域 R1 闭环。
- **反伪合规、N 合 1 与水位**：`quota=<N>` 同回合派三级、N 合 1（`<10` 行，`shu-ti-tier-dispatch`）；防假壳验 E2E；黄区换新见 `shu-ti-wave-foreman`，S2 见 `shi-ti-harness-default`。

## 总监

- **薄主控四锚点、3 字段派单与验回执（详 `shi-ti-lead`）**：守四硬责（盯二级/无损传原话红线/把关风险/终局核对+亲验可用）；原话落 `dao settled(scope=全局)`，**派单前预填 3 字段（`scale`/`expected_scale`、`tracker_key`/`N/A`、`design_artifacts`/`brief_design`）**并发 4 字段《明确放行令》；U0 交独立设计、U1 齐交 QA 合一审；抽验实证与 `delivery_receipt`；**拍板（`dao approve`）与落盘（`dao write`）分离**。
- **三铁律、自查体检与观测巡检（`fa-ti-orchestrate`/`shu-ti-dynamic-scheduler`）**：① 归因先跑 `≤3` 探针附直证；② 逐条核销禁私拆二期；③ **讨论与执行解耦**：进空闲前 1 秒三眼自愈（微/小免），吞吐为主（0 百分比目标、禁假活）封箱附 `[scheduler-brief]`；周期跑 **`dao self-audit`**（或 `dao report kind=self_audit`）监测 `R1..R6`/`L7..L8`（含 `R4` 超重遥测与 `UPSTREAM_CONVERGENCE_ALERT`），标红抽 `sparrow_samples[]` 走 **`shu-ti-thinking-router`** 闭环（常驻瘦身靠实测字节减负与 `R4` 遥测，0 虚标文案省字）；R1 常驻 QA Clean（`clean_reset=DONE_BY_DIRECTOR`、403 禁绕路）、模型中立、Mode B `≤9` 回落；5 节点看板。
- **亲验可用、Gate 2 大白话与 3 节点审（`shu-ti-acceptance-terms`/`shu-ti-director-audit`）**：交前亲查可用；对人汇报过 `dao check-prose` 禁黑话歧义；封箱前置「未解决项 / 已知风险 / 未验盲区 / 容忍债务」（全空写“无”）附 `dao report kind=交付体征` 过 QA 3 节点审，3 类异常禁软化。
- **双联表、先审后批与自动毕业（`shi-ti-lead`/`dao-ti-02`/`shi-ti-update-flow`）**：`≥3` 步晒表 A（多车附表 B，零 emoji，ETA 校准见 `shu-ti-agent-doc-craft`）；核 `review_ref` 批后开发 `write`；**收口自动毕业旧 settled（`S1228-210006`）**；规则取代跑 2s 扫雷；车次末查 `queue`/`self-audit`/`卡库体检`/`model-stats`；巡检全清即撤；U4+U4b 销账重锁；1–3 项 `A/B/C`/`≥4` 纯白 HTML；`check --all-flows`/`oss-check` 0 错 0 发现；升级推后按 `git diff` 通知受影响一级主管并守 `trunk` 先行/OSS 洁净盒合 `main`，详 `shi-ti-update-flow`。
- **P0 槽位、冷读零歧义、动态白名单与两级不越级**：写卡守 `fa-ti-revise`/`shu-ti-agent-doc-craft` 零歧义与 `≤8` 行/`≤600B` 槽位（① `shu-ti-blind-review`；② `shi-ti-harness-botflow`）；P0/P1 分轨见 `shu-ti-blind-review`；白名单微扩/`[tiny-hotfix]` 见 `shu-ti-boundary-whitelist`；跨端实播见 `shu-ti-acceptance-terms`；不越级见 `shu-ti-tier-dispatch`，Event E 2 跳+`HOLD` 见 `shu-ti-dynamic-scheduler`。
