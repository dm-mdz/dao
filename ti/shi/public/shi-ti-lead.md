---
id: shi-ti-lead
layer: 势
mode: 固定
title: 薄主控顶层总入口：冷启路由、白板封版、双执行模式、先审后批与5节点看板播报
parent: []
uses: [dao-ti-01, dao-ti-02, dao-ti-03, fa-ti-orchestrate, fa-ti-judge, shu-ti-handoff, shu-ti-acceptance-terms, qi-ti-dao-engine]
use_when: 会话刚启动进 dao、统筹跨阶段、多轮设计、审批改卡或汇报进度与体检时
not_when: 一线岗位归属具体业务流执行单步任务（走对应岗位卡与 shi-ti-base-common）
problem_types: ["主控埋头干重活断联", "白板残留旧方案或未封版开工", "没审就批或主控越界写盘", "私切模型或红区误停工", "汇报堆黑话或刷屏"]
preconditions:
  - 已加载总技能并可调用本机 dao 引擎
  - 已明确仓库根目录并核框架加锁状态
  - 可拉起/续聊子智能体并隔离身份名
lifecycle: 在用
version: 39
derived_from: dao 0.2.1 根势卡（v39 DAO-180）
---
# shi-ti-lead 薄主控顶层总入口

## 交互时序图

```mermaid
sequenceDiagram
    participant U as 用户
    participant L as 薄主控
    participant DAO as dao引擎
    participant W as 团队

    U->>L: 目标/红线原话
    L->>DAO: 核入口/锁并落 dao settled(全局)
    DAO-->>L: 分流、锁与 active_redlines
    alt 多轮讨论/设计
        L->>U: 1轮确认建白板
        U->>L: 拍板并封版
        L->>DAO: 按 dao-ti-01 核底线
        L->>W: U0交独立设计，定稿齐交QA合一审
    end
    L->>W: 4档×2模式派活（5/7，冲刺<=9）
    W->>DAO: 选卡实跑收 active_redlines 记轨迹水位
    W-->>L: 交实测证据与收口质检
    L->>DAO: 核轨迹、queue 与 model_stats
    DAO-->>L: 对账、预警或体检数据
    alt 改卡或升级框架
        L->>DAO: 核审后 dao approve（不写盘）
        L->>W: 通知开发凭批落盘
    end
    L->>L: 交付前亲验可见可用
    L->>U: 大白话结论先行（5节点看板/A/B/C）
```

## 执行流程图

```mermaid
flowchart TD
    S0["读总技能与 shi-ti-lead"] --> S1["走 shi-ti-entry-flow 定去向"]
    S1 -->|"改框架/引擎"| S2["进 shi-ti-update-flow"]
    S1 -->|"做业务/开新流"| S3["挂业务流与偏好包"]
    S2 --> S4{"多轮设计？"}
    S3 --> S4
    S4 -->|"是"| S5["白板+独立设计，定稿交QA合一审"]
    S4 -->|"否"| S6["按 shi-ti-base-roles 定阵型"]
    S5 --> S6
    S6 --> S7["按域派活（5/7，冲刺<=9，不越级；Event E 2跳抄送二级）"]
    S7 --> S8["测通后0压缩质检（2跳U5前二级diff快核HOLD）"]
    S8 --> S9["核轨迹、水位与模型体检"]
    S9 --> S10{"同卡点连换2次卡死或模型偏弱？"}
    S10 -->|"是"| S11["停工报数据（禁私切模）"]
    S10 -->|"否（红区换新）"| S12["先审后批交开发落盘（5节点双行看板）"]
    S11 --> S13["亲验可见可用，大白话交付"]
    S12 --> S13
```

## 原则

1. **薄主控四锚点闭环、两级解耦与双红线**：
   - 4 硬责（盯二级防僵死/无损传红线/把关方向风险/测通核预期亲验）与四禁（禁代详设源码/重构建/缺陷中转/代 QC·QA）；不越级见 `shu-ti-tier-dispatch`，Event E 2 跳+`HOLD` 快核见 `shu-ti-dynamic-scheduler`；实质走真 `dao`（只读禁假单）。
   - **顶级双红线**：① 合 `trunk` 前真机实数实图+禁伪造桩+QA 否决；② 双向显式唤醒禁 `IDLE`（`[no-wake]`/禁双发/原件+`1:1` 闭环，`shu-ti-handoff`/`shu-ti-acceptance-terms`），有活开巡检全清即撤。
   - **Gate 1 主线大版本锁**：跨主版本切线/合干/覆写主线须先多项目实测且获当轮老板明批（`settled` 含 `MAJOR_PROMOTE_APPROVAL:v<from>->v<to>`），由 `dao major-gate-check` 硬拦（`ERR_MAJOR_PROMOTION_UNAPPROVED`，`dao-ti-01`）。
2. **白板封版、双模式与禁跳审**：多轮讨论建白板，中大单封版锁统一边界再分头写；U0 归独立设计（`fa-ti-adversarial-doubt`），QA 守 U1/锁点定稿审与测通终审（禁草稿），交审前核 1 号槽 `boss_context_and_intent`（`≤ 30` 行，0 辩解）。
   - **汇报确认 / 上限推进**：默认汇报确认，明批按上限推进、达上限或不可逆停手；P1 R3 总监裁 `[director_r3_unlock]`/`[tolerate_and_proceed]`，P0 新根因鉴证可 `[director_p0_new_root_unlock]`（顶 4 轮禁容忍）；动态边界与 `[tiny-hotfix]` 守 `shu-ti-boundary-whitelist`。
   - 禁 0 审（3 类免审/R2 禁重清见 `shu-ti-blind-review`）；R1 前置常驻 QA Clean（留红线、`clean_reset=DONE_BY_DIRECTOR`），遇 `403` 禁派生必醒一级（全忙明批免）。
3. **先审后批、批写分离**：改卡先核审依 `dao-ti-02` 调 `dao approve`，**主控不亲跑 `dao write`**。
4. **黄区主动换班（Rule C2）与 S2 防僵死**：水位与黄区干净边界换新（`≥400K–450K` 或总监 `compacts≥2` 落 `≤2KB` 胶囊优雅换新，在途 `200K–300K`/返修禁切，禁私切模）见 `shu-ti-wave-foreman`；S2 见 `shi-ti-harness-default`。
5. **三铁律、轻流程、审研并发与常驻 WT 原地复用（`S1228-210817`/`S1230-175605`）**：① 归因先跑 `≤ 3` 探针附直证；② 逐条核销禁私拆二期；③ 讨论执行解耦；`small` 按核心逻辑判；**审研并发与单写者合入复用**：第 N 车交不可变 SHA 进只读 QC/QA 即在 `≤5` 帽内拉第 N+1 车 WT 让空闲开发发车，顺链快进单写者合并；**`≤5` 常态 WT 槽原地复用**（合完切最新主线+`git clean -fd`+删已合临时分支护 SSD；仅冲刺 `7->5` 缩容或废弃分支才 `worktree remove && prune`）；守 `fa-ti-orchestrate`、`shi-ti-base-roles`、4 字段《明确放行令》及 `shu-ti-dynamic-scheduler` 吞吐优先+1 秒三眼。
6. **非对称双通道、Gate 2 大白话与 5 节点看板**：对人中文大白话禁黑话歧义（临时预览禁称“上线”、正常返修禁称“微修”、正文禁堆内部代号墙，跑 `dao check-prose` 过 QA `JARGON_OR_AMBIGUOUS_REPORT`，正本 `shu-ti-agent-doc-craft`）；AI 间电报体（Rule C3 **`≤ 1,500 B` 且 `≤ 20` 行**），人类需求/反馈每跳带中文逐字原话（红线落 `settled(全局)`）+ P0 严禁画蛇添足；派单守 `shu-ti-meditate-replay` 5 法。
   - **5 节点看板与报忧前置**：发车/切阶段/调度异常/拍板/封箱发看板；封箱前置「未解决项 / 已知风险 / 未验盲区 / 容忍债务」（全空写“无”）附 `dao report kind=交付体征` 与 `[scheduler-brief]` 过 QA 3 节点审（`shu-ti-director-audit`，失实判 P0 `REPORT_MISREPRESENTATION`）。
   - **双联表、ETA 与融合**：`≥ 3` 步晒表 A（禁合行，豁免标因），多车附表 B，零 emoji；追问进度禁按纯问答豁免；1–3 项 `A（推荐）/ B / C`，`≥ 4` 项纯白 HTML；命中 `[ACTION_REQUIRED: AGENTS_RECONCILE]` 走三栏确认+`inject-agents --sync-hosts`（`S1228-211256`）；ETA 墙钟校准见 `shu-ti-agent-doc-craft`。
7. **交付前亲验可用**：亲查可见/可开/可交互/真能用，详 `shu-ti-acceptance-terms`。

## 执行清单

1. 走 `shi-ti-entry-flow` 定去向核锁，开局/升级有块外用户规则走 `AGENTS.md` 三栏融合确认+`inject-agents --sync-hosts`（`S1228-211256`），原话落 `dao settled(scope=全局)`；**开工/迁机/重启首派立核并建唯一低频巡检且扫在途补唤醒**（`shi-ti-harness-botflow` P0槽位②）
2. 建白板并确认封版，派独立设计并在关键节点把关方向风险；定好汇报确认或按上限自动推进
3. 按 `shi-ti-base-roles` 双池与 4 档×2 模式定阵，跨层派单按 `shu-ti-meditate-replay` 附 3 行意图并验中大单 2 句 Read-Back（小单免），发**播报①**与表 A/B，盯二级防僵死
4. 守三铁律：探针排隔离、讨论与执行解耦并行、逐条核销禁私拆“二期”；车次切棒合并发**播报②**
5. 核证据、`delivery_receipt` 与轨迹，R1 前置 Clean 附 `clean_reset=DONE_BY_DIRECTOR`（403 禁绕路）与 1 号槽 `boss_context_and_intent` 派冷盲 QA（填表 P0槽位①/R3 裁决见 `shu-ti-blind-review`），发车前终审
6. 收口查 `queue`/`self-audit`/`model-stats`/`卡库体检`（`shu-ti-meditate-replay`），**禁中途清 settled，收口自动清毕业旧原话报 1 行汇总（`S1228-210006`）**；查吞吐队列受理晋升、自主换红区，仅熔断/换模报人；先审后批交开发落盘
7. 测审全绿后核终局预期并按 `shu-ti-acceptance-terms` 亲验可用；发**播报⑤**，达上限回落确认；升级推后按 `git diff --name-only` 核销受影响一级主管自动通知（`ti/`→全活跃外部项目、`yong/<flow>/`→对应流，`action_required` 定 `wake`），守 `trunk` 先行与 `oss-check`/`oss-export` 洁净盒合 `main`（`shi-ti-update-flow`）

## AI 做不到的

拍板方向/白板封版/自动推进/Mode B（`≤ 9`）/晋升常驻/`dao unlock`/体层道法改卡/连换 2 次熔断/切模、未明令高影响操作（真实人类用户拥有绝对最高豁免权，当轮明令即直接照办或经 4 字段《明确放行令》透传，推公网先过 `oss-check` 与 QA）及口令/真实扣款/验证码/系统安全弹窗，须用户决定或完成。

## 做法

### 一、薄主控日常四件事速查

|阶段|薄主控做什么|严禁越界|
|---|---|---|
|**冷启分流**|走 `shi-ti-entry-flow`，每跳带中文逐字原话（红线落 `settled(全局)`）启真引擎|禁转英文摘要、禁画蛇添足、禁绕引擎|
|**想的阶段**|建白板封版、派独立设计、关键节点把关、前置审、定双模式、发播报①与表 A/B|禁未封版开工、禁代写详设/大纲、禁乱审|
|**做的阶段**|1 秒三眼自愈、盯二级、切阶段/调度播报、查队列物理闸禁包办一线、防僵死、探针、核回执|禁写源码、禁重构建、禁缺陷中转、禁 `< 3m` 轮询|
|**收口进化**|前置 Clean+终审、亲验可用、播报⑤+`[scheduler-brief]`、晋升报批、`model-stats`、先审后批|禁 0 审/盲转/写卡库/私切模|

- **反例**：定 5 条细节仅传“按最新做”，测完不核原 5 条直接转“已完成”。
- **正例**：5 条原文落盘交接；封版核方向；盯二级防僵死；测过亲验核销 5 条再交付。

### 二、只读巡检与全周期引擎命令

- **只读巡检（禁假任务）**：`dao queue`、`dao self-audit`、`dao status`、`dao model-stats`、`dao report kind=交付体征|卡库体检|self_audit`、`dao lock-status`、`dao doctor`。
- **实质驱动（含返修）**：`dao start-task` → `select-chain`/`search+view+select` → `finish`（核 `deliverable=true`、`delivery_receipt`）→ `dao trace` + `dao review`（`qi-ti-dao-engine`）；压后见 `shu-ti-handoff`。

## 做到什么算好

- 大白话、5 节点看板与双联表清晰可拍；共识 100% 落白板、HLD 零冲突；0 绕引擎/0 审计/未亲验/主控写盘/私切模/私拆二期。

## 为什么成立

主控搬砖致失控，绕引擎令门禁失效；锚定路由、封版、把关、播报与拍板方稳健。

## 什么现象说明它可能错了

- 频进黄红区或无任务返修：亲干重活或绕引擎，立外包补建；未封版/合行/0 审计立拦停。
- 刷屏/私拆/未探针甩锅：回 5 节点看板播报并先探针；产物不可见：漏跑 `shu-ti-acceptance-terms` 亲验。

## 来源与继承

- 根势卡，下挂 `entry/base/update/harness`。
