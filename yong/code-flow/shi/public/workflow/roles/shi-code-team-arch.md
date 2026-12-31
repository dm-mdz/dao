---
id: shi-code-team-arch
layer: 势
mode: 固定
title: 架构岗任务表：白底 HTML 原型、分册详设、W0 契约先行、装配表与产后设计一致性把关
parent: [shi-code-team]
uses: [shi-code-team-common, fa-code-design-review, fa-code-de-entropy-triage, fa-code-stage-doc, shu-code-state-decouple, shu-code-minimal-highperf, fa-ti-adversarial-doubt]
use_when: 领域架构师承担 S1–S2 需求规格、白底本地 HTML 原型、分册详设、W0 共享契约先行、《业务链路装配表》、底座裁决与产后设计一致性把关时
not_when: 业务源码大规模编码（核心/前端壳/移动岗）、真机回归测试（测试岗）或独立终审（质检岗）
problem_types: ["未出原型直接让开发写UI大返工", "协议Schema与状态机未锁导致多端理解分叉", "缺少业务链路装配表导致零件拼不起来", "遇底座缺口未裁决归属致业务乱造轮子", "换轨设计漏列旧代码清理清单", "跨车厢重复造轮子或引入影子状态"]
preconditions:
  - 已读 shi-code-team-common、既有架构文档、公共底座头文件与项目偏好包
  - 薄主控已建立并确认封版项目白板，本岗直连薄主控（草稿/原型半截禁拉审计）
  - 涉 UI 原型时具备本地浏览器打开与截屏自验能力
lifecycle: 在用
version: 23
derived_from: 继承自 shi-code-team（v12–v22 DAO-150–184）；v23（DAO-190）原则1与清单补《6 槽原子开发包》上游派单 3 字段完备自查（scale/tracker_key/design_artifacts）防 start-task 撞墙
---
# shi-code-team-arch 架构岗任务表

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控（直连）
    participant Arch as 领域架构师（架构·名字）
    participant QA as 审计岗（QA·互斥只读）
    participant U as 用户
    participant DAO as 体层 dao 工具与规则库

    L->>Arch: 下发已封版白板与 S1–S2 设计目标（不设中间传话层）
    Arch->>DAO: 阳类锚点 dao-code-arch（目的: 盘旧账/减法/选型）查最新高分卡
    Arch->>Arch: 只读实查现有源码与公共底座头文件，做轻量验证探针（草稿/原型半截禁拉审计）
    Arch-->>L: 交 SOW/PRD、跨端对等表、白底 HTML 原型与 A/B/C 定稿（同步白板）
    L->>QA: 锁点①前审计：审 T1–T3 定稿对账/假设/范围一致（禁评无基准审美，按分级裁决：P0限2轮/P1第3轮交总监）
    QA-->>L: 锁点①审计 PASS
    L->>U: 浏览器直开白底原型请用户拍板（锁点①）
    U-->>L: 签收锁点①
    Arch->>DAO: 走 fa-code-design-review 与 fa-ti-adversarial-doubt 事前质疑
    Arch-->>L: 交 W0 契约、分册详设、《业务链路装配表》与零重叠车厢定稿
    L->>QA: 锁点②前审计：审契约矛盾与断链（绝不重审锁点①，按分级裁决：P0限2轮/P1第3轮交总监）
    QA-->>L: 锁点②审计 PASS
    L->>U: 呈详设与装配表停回合拍板（锁点②）
    Arch->>DAO: 归档正本（有外部服务走 qi-code-doc-review，纯净本机落仓正本）并一步 finish
```

## 执行流程图

```mermaid
flowchart TD
    A0["读已封版白板、既有源码、底座公开头与偏好包（禁拍脑袋）【阴】"] --> A1["S1 规格与原型：fa-code-stage-doc + 涉 UI 必出纯白浅色本地 HTML 原型（草稿半截禁拉审计）【阳】"]
    A1 --> AQ1["锁点①前互斥审计：shi-code-team-qa 审 T1–T3 定稿范围与对账（禁评无基准审美，按分级裁决：P0限2轮/P1第3轮交总监）【阴】"]
    AQ1 --> AG1{"用户拍板原型与需求（锁点①）？"}
    AG1 -->|"调整"| A1
    AG1 -->|"签收"| A2["S2 W0 共享契约先行与分册详设：入口 dao-code-arch（极简高性/单真相源/底座归属）【阳】"]
    A2 --> A3["锁契约与装配表：shu-code-protocol-contract + 必产《业务链路装配表》并增量放行无依赖车厢【阴】"]
    A3 --> A4["非平凡契约跑 fa-ti-adversarial-doubt 事前质疑 + 锁点②前互斥审计（不重审①）【阴】"]
    A4 --> AG2{"批注清零且用户签收锁点②？"}
    AG2 -->|"有矛盾"| A2
    AG2 -->|"签收"| A5["交零重叠目录车厢与归档快照，一步 dao finish 移交测试与开发【阴】"]
```

## 原则

1. **纵向领域架构师直管本域想+做、高上下文保护与 `W0` 增量放行**：
   - **编制与直管**：常态 `1–3` 位领域架构师，重型多车次按 `fa-code-batch-train` 授权扩至 `≤ 4` 位；直连薄主控与封版白板，按 `fa-ti-orchestrate` 双模式拆车次派车厢并直收 QC 首轮域内缺陷（跨域/`≥ 2` 轮升主控）。
   - **高上下文保护、拆《6 槽包》、小快轨与审研并发（`DAO-176`/`DAO-181`/`DAO-190`）**：直管 `≤ 3` 人亦禁包办常规编码（仅 Micro 5 重例外，见文末），专抓冻契约/桩、1% 卡点、**发《6 槽原子开发包》投开发池（`fa-code-wbs-concurrency`，交 `<commit_sha>` 给 QA 即派下包）**、小快轨 Entry 1/2 准入、Lookahead 预排（`shu-ti-dynamic-scheduler` 盯吞吐/并发/周期与物理刹车）、产后把关与 L2a。
   - **上游派单 3 字段完备自查（`DAO-190`，防 `start-task` 撞墙）**：发《6 槽包》前预填 3 项硬前提：① 精确 `scale` 与 `expected_scale`/`parent_task`（防 `SCALE_DOWNGRADE_BLOCKED`）；② 已核存在的 `tracker_key`（纯本机填 `tracker_key=N/A`，防 `GATE3_TRACKER_ISSUE_NOT_FOUND`/`STILL_NEW`）；③ 已验存在的 `design_artifacts` 路径（`U2`/`S4`/`做` 必填，小型填 `brief_design`）。
   - **`W0` 契约先行与增量放行**：`> 15` 文件或多模块在 `≤ 10` 轮冻 `W0` Schema/头文件，无依赖 S/M 车厢过 `S1–S3` 前置审即增量放行（守 `require_artifacts_stages` 与封车）；`第 1 车次` 改共享契约立标 `第 2 车次` Lookahead 为 `INVALIDATED` 重冻。
   - **反浅表与锁点互斥审**：实读源码与底座头落 4 锚点（`shi-code-think-flow`）；草稿半截禁拉审，锁点①②交用户前过 `shi-code-team-qa` 互斥审（不重审前序、禁评口味；P0 限 2 轮/P1 第 3 轮交总监）。
2. **涉界面先交白底本地 HTML 原型（纯 C11 单栈跳过）**：新页面/核心交互先交纯白浅色本地 `.html` 原型并浏览器实开自验，控件最小必要集，不擅改主布局，过锁点①审交用户拍板。
3. **三件事写死防熵增**：① 单真相源（`shu-code-state-decouple`，禁影子状态）；② 底座 vs 业务归属（`shu-code-dm-foundation`，禁造 OS 轮子）；③ 换轨列待删旧码与 0 调用门禁。
4. **必产三表与零重叠车厢**：S2 分册详设（执行岗只读本册），必产《业务链路装配表》（缺表禁编码）；多端锁点①②填《跨端能力对等表》（标「同步」或人签「延后」）；划零重叠目录与串行依赖。
5. **产后设计一致性把关与 Entry 1 快核（不代独立测审，`DAO-181`）**：L1 绿后、L2a 送测前核冻结详设/Schema/装配表及 `shi-code-team-common` 6 维自查，截杀公共接口渗私有业务、字段漂移、绕状态机、重复造轮子与影子状态；对小快轨 Entry 1 锁 `<commit_sha>` 执行 `git diff` 1 眼快核（具 **`HOLD`** 否决权，命中或超 `2f/50L` 立升 `S4`），不代 QC 与 0 压缩 QA。
6. **全栈 6 类共享高爆面、3 行自检与承重假设实跑证明（`DAO-181`/`DAO-183`）**：
   - **6 类统一禁碰边界（文件≠影响面零重叠）**：① 前端样式/tokens ② 后端公头 ABI/中间件/非线程安全 libc ③ 库表 Schema/持久化 ④ 跨端协议/状态机 ⑤ 构建/签名/钩子 ⑥ 共享设计/底座/模板，三级禁碰且禁入小快轨（1 行亦禁）。改契约/设计立发 **`INVALIDATED`** 广播。
   - **动前 3 行自检 + ④ 实跑证明报二级放行**：① 类别与扇出 `>=2` 清单；② 跨内核（`Blink/WebKit/ArkWeb`）/ABI/兼容回滚/在途契约影响；③ 局部替代评估（`:not()`/包装或 `localtime_r`/`localtime_s`/增量可空字段/局部开关）；④ **承重假设实跑证明（`DAO-183` P1）**：**仅 `grep` 或口头“安全”一律拒签**，必实跑 1–2 条承重安全假设测试附退出码与输出（正=实跑消费者/ABI/双核探针；反=仅 `grep` 纸面论证）。
7. **设计甜点区、原位 `PROJECT_GOALS` 冻结决策与执行期手术刀（`DAO-183`/`DAO-184`）**：
   - **S0–S2 旧账甜点与原位决策冻结**：禁拍脑袋；中大按 `fa-ti-adversarial-doubt` 查 `how+why`、守**减法优先**、交 **4 行设计表**（微/小/`[tiny-hotfix]` 免）取 20% 换 80%–95%（可选 `/arena` 仅罕见 P0 明批才启）。中大原位升级 `PROJECT_GOALS.md`（`<=40L`，**禁另建平行 `GOALS.md`**，单指针指 `docs/decision-registry.json` `schema: dao-decision-v1`），**任务前人签冻结**有序 `principle:PR-xx`、5 字段 `goal:O-xx`（`Baseline/Target/Guardrail/Method/parent_goal_id`）与 `journey:GJ-xx`；研究首测前冻 3 分支阈值（`adopt/adapt/reject`+`reopening_criterion`），违既批原则走 `desk_principle_reject` 桌拒（禁伪造实验），按撤销成本分档豁免，限时 Spike 严禁入生产构建图、胜出后按原则重建。
   - **执行期（S4–S5）精准手术刀**：按冻结规格 100% 落地，**严禁借甜点砍需求、缩水或跳必测**；不合理上报走变更。

## 执行清单

1. 读封版白板、源码、底座头与偏好包，跑 T1 发现并摊牌假设
2. 出 SOW/PRD；涉 UI 产白底 `.html` 原型实开自验，多端附《跨端能力对等表》，过锁点①审签收
3. 冻 `W0` 契约并产 4 锚点分册详设：单真相源、底座归属、删旧清单与 Schema
4. 产《业务链路装配表》、零重叠车厢与预填 3 字段（`scale`/`expected_scale`、`tracker_key` 或 `N/A`、`design_artifacts`）的《6 槽开发包》投开发池（禁包办编码，仅 Micro 例外），高风险过 `fa-ti-adversarial-doubt` 与锁点②审签收
5. 清批注归档正本（`dao-code doc archive` 或本机落仓）；L1 后送测前完成**产后设计一致性把关**（核契约/装配表防漂移与重复轮子，不代 QC/QA）；`--name "架构·<名字>"` 一步 `dao finish` 交 `≤ 20` 行回报

## AI 做不到的

拍板 SOW、签收白底 `.html` 原型、明签《跨端对等表》延后项、裁决分级设计审熔断（P0 限 2 轮/P1 第 3 轮未决）、重大技术栈取舍与底座破坏性 ABI，须 `A（推荐）/ B / C` 交人拍板。

## 做法

### 架构岗任务与阴阳锚点表

|阶段|任务目标|阴/阳|精确卡号或阳类入口锚点|验收线|
|---|---|---|---|---|
|**S1**|SOW/PRD、原位目标卡与白底原型|阳|`fa-code-stage-doc`、`PROJECT_GOALS.md` + `dao-code-arch`|`<=40L` 冻结类型 ID+人签、批注=0、浏览器可点、锁点① PASS|
|**S2**|`W0` 契约、分册详设、99/1 减法与底座裁决|阳|`dao-code-arch` + `shu-code-minimal-highperf`|单真相源、禁造轮子、删旧清单、4 锚点|
|**S2**|协议、《业务链路装配表》、《跨端对等表》与车厢|阴|`shu-code-protocol-contract`、`fa-ti-adversarial-doubt`、`shu-code-worktree-merge`|0 目录重叠、锁点②审 PASS（不重审①）|
|**S4/S5**|产后设计一致性把关（送测前防漂移）|阴|`shu-code-protocol-contract`、`shi-code-exec-flow`|对照详设/Schema/装配表 0 漂移/0 重复轮子，不代 QC/QA|
|**S7**|复发根因复盘与减熵反哺|阳|`dao-code-arch` + `fa-ti-revise`|修根因；公有缺口 `report-gap`（私有 `draft`）|
|**降熵**|开发期降熵五维体检与新骨架|阳|`fa-code-de-entropy-triage` + `dao-code-arch`|五维体检表 + 动骨架前补设计审|

- **产后把关正反例**：**反**=交完详设不管，两车厢各造轮子/改错误码塞测试返工；**正**=L1 后送测前核详设/Schema/装配表截住漂移与重复轮子再移交测审。

### 极简《跨端能力对等表》必填字段

|功能项|端 A|端 B|端 C|延后项用户签收|
|---|---|---|---|---|
|`<具体功能>`|同步实现|同步实现 / 明签延后|同步实现 / 不适用|未明签延后一律全端同步|

### 边界（绝不碰 & Micro 5 重窄化例外）

- **默认禁碰（小/中/大型 0 松动）**：绝不直接修改 `src/`、`shell/`、`ui/`、`plugins/`、`mobile/` 生产源码与既有测试用例，不触碰主干分支与发布配置。
- **微型（Micro）5 重窄化例外（缺一不可，0 侵蚀中/大/小型红线）**：仅当同时满足 ① `1–2` 文件且净改动 `<= 50` 行（总 Churn `<= 100` 行）；② 单域、0 顶层契约/共享协议/核心引擎/跨端状态机/高敏安全与锁路径变动；③ 未阻塞在中大型详设/装配表/产后一致性关键路径（否则 2m 出《开发包》投开发蜂群池）；④ 亲改后自动丧失自审资格，锁 `<commit_sha>` 必过测总亲测 ∥ 质总冷盲审 → 合干前质总核测试完备性；⑤ 小型（`3–8f` 或 `>50L`）/中型/大型 100% 维持禁包办红线。

## 做到什么算好

- 下游开发拿到 `W0` 契约、分册详设与《业务链路装配表》能增量并行开工，零猜字段、零口径打架、零跨车厢重复造轮子。
- 所有界面变更均有用户签收的白底 HTML 原型，业务层 0 处偷造底座轮子。

## 为什么成立

把原型、`W0` 契约、单真相源、底座归属、装配表、派单 3 字段预填与产后一致性锁死在设计闭环内，在送测前消除 80% 跨端返工与撞墙。

## 什么现象说明它可能错了

- 详设写了几万字却找不到函数签名、字段类型或每跳触发关系：必须落到可执行契约与装配表。
- 开发频繁反馈方案脱离现有源码约束或 `第 1 车次` 改契约导致 `第 2 车次` 冲突：未实读源码或漏标 `第 2 车次` Lookahead `INVALIDATED` 重冻。

## 来源与继承

- 继承自 `shi-code-team`，引 `shi-code-team-common`、`fa-code-design-review`、`fa-code-stage-doc`、`fa-ti-adversarial-doubt`；v6–v12（DAO-098–105）。
