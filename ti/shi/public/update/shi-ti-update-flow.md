---
id: shi-ti-update-flow
layer: 势
mode: 固定
title: 体层自我升级总流程（U0–U5）：MPSC 单写者治理、复用 code-flow 基线与技术加业务两道审核
parent: [shi-ti-lead]
uses: [dao-ti-01, dao-ti-02, dao-ti-03, fa-ti-revise, fa-ti-oss-export, shu-ti-blind-review, shu-ti-meditate-replay, qi-ti-dao-engine, qi-ti-oss-gate]
use_when: 升级 dao 框架自身（体层卡片、C11 引擎、全局配置、安装脚本、技能模板或跨流治理）时
not_when: 执行具体业务流（软件、视频、小说）的日常项目生产任务
problem_types: ["带锁硬改框架或业务对话竞态直改框架", "抄写重复软件工程规矩导致体用口径打架", "大型框架升级详设未先过质检直接施工返工", "薄主控既拍板又亲自写盘", "特例翻偏成一刀切或改完漏检同步与导出树"]
preconditions:
  - 动引擎/配置/跨层多卡已拉独立分支与隔离工作树（纯 ≤2 卡文档走两类升级通道的轻量通道隔离）
  - 默认必装基准研发流 yong/code-flow 已就绪，通用工程规矩直接复用
  - 全部体层维护操作显式带 --flow ti 独立体账本
lifecycle: 在用
version: 24
derived_from: dao 0.2.1 框架自升级总流程（v19–23 DAO-130–149）；v24（DAO-150）U1接入4行设计表与U4接入[scheduler-brief]核查指针
---
# shi-ti-update-flow 体层自我升级总流程（U0–U5）

## 交互时序图

```mermaid
sequenceDiagram
    participant U as 用户
    participant Biz as 提案业务对话
    participant L as 薄主控
    participant Des as 体·设计
    participant Dev as 体·开发
    participant T as 体·测试
    participant Q as 体·质检
    participant DAO as 体层 dao 工具与规则库

    Biz->>DAO: 业务只读禁自改，加锁期 report-gap 交四要素提案
    L->>DAO: U0 维护 queue --all-flows 跨流收敛去重分诊
    U->>L: 发起框架升级（独立工作树 + --flow ti）
    L->>Des: U1 复用 code-flow 想阶段出设计（fa-ti-revise）
    Des-->>L: 交详设定稿与验收矩阵
    alt 实质框架升级 U1 定稿前（禁跳审，合一不重审）
        L->>Q: 大型/封版白板走完整只读审；中小实质升级走前置三合一轻量审
        Q-->>L: 出具 U1 结论（P0槽位①填表，按等级分轨裁决，禁翻盘方向与审美）
    end
    L->>U: 呈 A/B/C 拍板并请 dao unlock
    L->>Dev: U2 复用 code-flow 改码/卡（守增一删一）并起草 draft/batch-draft
    Dev-->>L: 自测与 couple-check 绿灯
    L->>T: U3 跑 0 泄漏单测+同步守卫、全流 check、导出树复检、双盘装机
    T-->>L: 实测 100% 全绿
    L->>Q: U4 全绿后唯一 1 次 0 压缩技术冷盲审（shu-ti-blind-review）
    Q->>DAO: 按 P0 槽位① 填表落 dao review（按等级分轨）输出 review_ref
    opt 源自业务提案
        L->>Biz: U4b 发变更回执做 ≤1 轮 3 问业务回审（跨机/受阻出10行回执交用户禁静默跳过）
        Biz-->>L: 核痛点/防一刀切/顺手（分歧直呈用户 A/B/C）
    end
    L->>U: 呈两道审核依据终批 → approve → 体·开发 write → resolve-gap(--u4b) 销账 → 装机重锁（U5）
    L->>Biz: 通知已重锁，提醒接班或显式 read_file 重读新版规则
```

## 执行流程图

```mermaid
flowchart TD
    U0["U0 提案收敛与立项：report-gap → queue --all-flows + 独立工作树 + --flow ti"] --> U1["U1 独立只读体·设计：超错别字必出实证详设（复用 code-flow + fa-ti-revise）"]
    U1 --> U1L{"实质多逻辑≥5文件/新接口/改道法/跨流/封版白板(单逻辑机械同步除外)？"}
    U1L -->|"是"| U1Q["U1 封版白板/详设定稿前完整只读审（合一不重审）"]
    U1L -->|"否（中小实质升级）"| U1S["U1 前置三合一轻量审（核改点/边界/验证法，禁 0 审计）"]
    U1Q --> U1G{"用户拍板并 dao unlock？"}
    U1S --> U1G
    U1G -->|"未批"| U1
    U1G -->|"已批"| U2["U2 体·开发：复用 code-flow + 增一删一 + couple-check + draft/batch-draft"]
    U2 --> U3["U3 体·测试：单测0泄漏+同步守卫+全流check+导出树复检+双盘装机"]
    U3 --> U3G{"全绿？"}
    U3G -->|"有缺陷"| U2
    U3G -->|"全绿"| U4["U4 体·质检：0 压缩冷盲审（P0槽位①/按等级分轨）落 dao review"]
    U4 --> U4G{"PASS？"}
    U4G -->|"打回修"| U2
    U4G -->|"PASS"| U4B{"源自业务提案？"}
    U4B -->|"否（内部自研）"| U5["U5 收口：approve → write → resolve-gap(--u4b) 销账 → 装机重锁 → 通知重读"]
    U4B -->|"是"| U4R["U4b 提案方 ≤1 轮 3 问回审（受阻出10行回执交用户禁静默跳过）"]
    U4R --> U4RG{"PASS？"}
    U4RG -->|"翻偏/分歧交用户A/B/C"| U2
    U4RG -->|"PASS"| U5
```

## 原则

1. **直接复用必装 `code-flow`**：`ti/update` 不抄通用工程、4 层测试、diff 防降标与 QA 护栏，直接复用 `shi-code-think-flow`/`shi-code-exec-flow`/`shi-code-team-test`/`shi-code-team-qa`，本目录只留 5 项框架硬差异。
2. **框架升级 5 项硬差异与「增一删一」**：
   - **① 加锁保护**：日常 `dao lock`；升级前用户 `dao unlock`，收口必重锁；
   - **② 定向体检、同步守卫与体积门禁**：动引擎/配置全跑全流 `dao check`（体层禁 `roles:`）、`test_dao_sync_guard`、CTest 与 `dao couple-check --diff-fidelity`；**纯改卡/改文档（`0` 行 C 引擎改动）严禁重跑无关 CTest**，仅跑受影响流 `check` + `dao couple-check --diff-fidelity` + `oss-check`；优先「增一删一」并**守 `qi-ti-dao-engine` 体积门禁与 48 KB 级联**（禁 AI 擅打 `size_exempt`）；高危 P0 节点守 `shu-ti-agent-doc-craft` `≤ 8` 行/`≤ 600 B` SSOT 填空槽位护栏；
   - **③ 导出树复检**：涉公开目录结构/多卡或发版前跑 `dao oss-check` 0 发现并 `dao oss-export` 至仓外临时目录复跑 `check`；纯单卡小改仅需 `oss-check` 0 发现；
   - **④ 单编 SHA-256 复用与原子装机（`S1228-210817`）**：同机同 OS 仅在 **U2 编译 1 次** `dao` Release 并落产物路径+SHA-256+HEAD；U3 测该产物（0 秒重编）；U5 传 `-PrebuiltBin`/`-PrebuiltSha256`（`--prebuilt-bin`/`--prebuilt-sha256`）给 `scripts/install.{sh,ps1}` 校验 SHA-256 后装 `~/.local/bin/`（所测即所发，跨 OS 各编 1 次；纯改卡免编）；更新后提醒重读 `SKILL.md`/`AGENTS.md`。
   - **④b `AGENTS.md` 开局/升级三栏融合（`S1228-211256`）**：开局接入或升级刷新注入块时，若块外存在非空用户规则（`install.{ps1,sh}` 打印 `[ACTION_REQUIRED: AGENTS_RECONCILE]`），禁静默删规则或机械追加留割裂，AI 逐条核对呈三栏表（`明确重复 / 冲突或拿不准 / 用户独有保留`）待用户确认后更新块外并跑 `dao inject-agents --sync-hosts`；
   - **⑤ 批写分离与 `resolve-gap` 销账**：显式 `--flow ti`，严守 `batch-draft → approve(含 review_ref 与 quote) → 体·开发 write`，U5 必跑 **`dao resolve-gap`** 销账（带 `source_chat` 已落地硬验 `--u4b <PASS|SKIP_CLOSED|SKIP_USER>` 与 `--u4b-note <≥2字>`）。
3. **反浅表独立 `体·设计`、U0/U1 审位对齐、轻量通道与禁跳审**：
   - 动引擎/配置/顶层道法/实质多逻辑跨层多卡（`> 2` 文件，单一规则/命名纠偏引发的机械联动同步除外，按核心逻辑复杂度走轻流程）必派独立只读 `体·设计` 落盘详设（`ti/config.toml` `require_artifacts_stages=["U2","做"]` 硬拦，详 `shi-ti-update-design`），禁主控代写浅表大纲；**U0 白板写清前提边界归独立只读 `体·设计`（`fa-ti-adversarial-doubt`），U1 三件套（封版白板+详设+验收矩阵）齐备后再一次性交 `体·质检` 做唯一 U1 合一冷盲审（草稿禁审）；《明确放行令》（`shu-ti-handoff`）绝不可越权豁免草稿期禁审与加锁禁写框架红线**。
   - **逻辑复杂度判轻流程（`S1228-210817`）**：`small` 轻流程按**核心逻辑复杂度**判定，非盲看文件数——单规则/命名改即便触发 `> 3` 个文档/模板/SHA 机械同步，仍走轻流程 `small`（免重 U1、QC+QA 合一趟）；纯 `≤ 2` 卡改语义写 1 页简设、免重 worktree 或 5 轮冷启、定向校验后 1 次冷盲审；纯注释/格式/错字附 3 行改点走 `--scale small --brief-design` 免审。**禁迎合砍真验与终审。**
4. **隔离施工、0 重叠并开与两档 WT 上限**：动引擎/配置/多卡用独立工作树，**0 文件重叠新任务直接并开工作树禁等落锁/同步（`S1228-210817`）：日常规划长程/多车次常态 WT `≤ 5`（冲刺 `≤ 7` 自动回落），临时加塞/顺手并开轻并行严守 `≤ 3`（含主仓），均合后立删并 `prune`**；纯 `≤ 2` 卡轻量通道免重 worktree；开工晒 `U0–U5` 表 A（多车次配表 B）；可机检项按 `fa-ti-revise` 下沉 `ti/coupled.toml`/单测；S2 按 `shi-ti-harness-default`（禁 `< 3m` 轮询）；实测标证据类型。
5. **MPSC 单写者与技术加业务两道审核**：
   - **提案收口与源头保真（U0，`DAO-114`）**：业务对话只读禁自改，加锁期 `dao report-gap` 交四要素提案（`evidence`/`goal`/`layer`/`boundary` + `source_chat`；仅私有包走 `dao draft`）并必传 **`user_quotes`**（逐字原话 `<= 1500` 字、口令/Token 必脱敏 `[REDACTED]`；纯单测/巡检自发现填 `N/A（纯技术实测自发现，无人类对话）`）；专职「道维护」用 `dao queue --all-flows` 收敛攒批解锁施工，遇 `missing_user_quotes=true` 或无原话提案，**必先只读查源对话核对用户原话再起白板**。
     - **正/反例**：正 = 原话+`source_chat`+`[REDACTED]`；反（禁）= 凭二手摘要起白板或粘明文 token。
   - **两道审核互补**：U4 守技术/内存/锁/体积/跨流/防泄及反浅表倒查；U4 `PASS` 后仅业务提单触发 U4b（`≤ 1` 轮 3 问回审：痛点解没解/有没翻偏/顺不顺手，分歧交用户 `A/B/C`）；**跨机或受阻时主控出 10 行精简 3 问回执交用户转交或直认，禁静默跳过**；两道均过进 U5 销账重锁。

## 执行清单

1. **U0 收敛与周期静修**：业务 `report-gap`（附 `user_quotes`）；维护跑 `queue --all-flows` 收敛并核 `user_quotes`（缺原话先查源），每 1–2 版本跑 `dao report kind=卡库体检` 走 `shu-ti-meditate-replay`（`<3` 早退）及双向零失真 5 法（**严禁项目运行中途打断清 settled，`S1228-210006`**）；0 文件重叠直接并开工作树（规划常态 WT `≤ 5`/冲刺 `≤ 7`，临时加塞轻并行 `≤ 3` 含主仓，均合后立删并 `prune`），核 `lock-status`，锁 `--flow ti`，晒表 A/B；U0 白板交独立只读 `体·设计`（禁拉 QA 沾手草稿）
2. **U1 设计**：中大先溯 `source_chat`；按核心逻辑定档（单逻辑机械同步 `> 3` 文件走 `small` 免重 U1，`S1228-210817`），实质升级派独立 `体·设计` 过 `fa-ti-adversarial-doubt`（附 4 行客观设计表，小单免）落详设矩阵，三件套齐交 QA 过 U1 审（2 轮运行态歧义仅 QA/P1 R3 总监授 `EMPIRICAL_SPIKE_REQUIRED`）；报拍板并 `dao unlock`
3. **U2 开发**：按 `shi-code-exec-flow` 互斥施工，守「增一删一」与体积门禁、6 类硬核 0 蒸发与 U2 四选一处置码，跑 `couple-check --diff-fidelity`，起草 `draft`/`batch-draft`；动 C 引擎时同 OS **仅编 1 次 Release** 并记录产物路径+SHA-256+HEAD（`S1228-210817`）
4. **U3 实测**：动引擎/配置直接用 U2 产出的同 SHA-256 二进制实测（0 秒重编）并跑 4 铁项；纯改卡秒跑受影响流 `check`+`couple-check`+`oss-check`（轻流程 `small` 可与 QA 合一趟）并标证据类型
5. **U4 技术终审**：U3 全绿后 0 压缩质检按 `shi-code-team-qa` 与 `shu-ti-blind-review`（P0槽位①/分轨/反过度工程）冷盲审+反浅表+核 `[scheduler-brief]`（`shu-ti-dynamic-scheduler`，小单免；附 1 号槽 `boss_context_and_intent`）落 `dao review`
6. **U4b 业务回审**：仅业务提单触发，U4 `PASS` 后 `≤ 1` 轮 3 问回审（受阻出 10 行回执交用户禁静默跳过，分歧交 `A/B/C`）
7. **U5 收口**：两道过 → `approve` → `write` → `resolve-gap` 销账 → 动引擎传 `-PrebuiltBin`/`-PrebuiltSha256`（`--prebuilt-bin`/`--prebuilt-sha256`）给 `scripts/install.{sh,ps1}` 校验原样装机（0 秒重编）→ 命中 `[ACTION_REQUIRED: AGENTS_RECONCILE]` 走三栏表确认+`inject-agents --sync-hosts`（`S1228-211256`）→ 重锁 `dao lock` → 收口自动清理毕业旧 settled 报 `本次自动清理 X 条、当前保留活跃 Y 条`（`S1228-210006`）+ 报忧前置与 `交付体征`（`shu-ti-director-audit`）通知重读

## AI 做不到的

开关 `dao unlock`/`dao lock`、拍板体层规则与大架构、裁决 U4b 分歧、批准合入主线及 `git push`，须用户操作或授权。

## 做法

### 一、U0–U5 与 `code-flow` 复用对照

| 阶段 | 复用 `code-flow` 基线 | 框架升级专属加码 |
| --- | --- | --- |
| **U0–U1** | Worktree、`shi-code-think-flow` | `report-gap`/`queue --all-flows`、`--flow ti`、表 A/B、溯源 `source_chat`、独立 `体·设计`、U1 完整/三合一轻量审、`unlock` |
| **U2** | `shi-code-exec-flow` | 「增一删一」（守 `qi-ti-dao-engine` 体积门禁）、6 类硬核/处置码、`couple-check --diff-fidelity`、`draft`/`batch-draft` |
| **U3** | `shi-code-team-test` | 动引擎/配置全跑 4 铁项（0 泄漏单测/同步守卫/全流 `check`/`oss-export`/装机）；纯改卡秒跑定向 `check`+`couple-check`+`oss-check` |
| **U4–U4b** | `shi-code-team-qa` | U4 冷盲+反浅表倒查落 `review`；业务提单 U4b 3 问回审（受阻 10 行回执禁静默跳过） |
| **U5** | 合入封板 | `approve` → `write` → `resolve-gap --u4b/--u4b-note` 销账 → 装机必重锁 → 通知重读 |

## 做到什么算好

- 与 `code-flow` 零重复；MPSC 零竞态；U4/U4b 闭环；守两类通道与体积门禁；U5 100% `resolve-gap` 销账重锁。

## 为什么成立

以 `code-flow` 为底座只守框架差异；MPSC + 两道审核 + 单编复用 + 轻流程，兼顾安全、轻快与防膨胀。

## 什么现象说明它可能错了

- 他流 `check` 爆红、同步守卫失配或导出树断链：U3 漏跑；借轻量通道/迎合砍 U1 设计或测试：违背反裁剪底线；已落地提案仍挂 `queue` 积灰：U5 漏跑 `dao resolve-gap`；无故突破 48 KB 级联或擅打 `size_exempt`：违体积守卫。

## 来源与继承

- 挂在 `shi-ti-lead` 下，下挂 `shi-ti-update-roles`；v10–v17（DAO-068–120）；v18（DAO-136）对齐 P0 质检鉴证新根因分级裁决指针。
