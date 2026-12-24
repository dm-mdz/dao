---
id: shi-ti-update-flow
layer: 势
mode: 固定
title: 体层自我升级总流程（U0–U5）：MPSC 单写者治理、复用 code-flow 基线与技术加业务两道审核
parent: [shi-ti-lead]
uses: [dao-ti-01, dao-ti-02, dao-ti-03, fa-ti-revise, fa-ti-oss-export, shu-ti-blind-review, qi-ti-dao-engine, qi-ti-oss-gate]
use_when: 升级 dao 框架自身（体层卡片、C11 引擎、全局配置、安装脚本、技能模板或跨流治理）时
not_when: 执行具体业务流（软件、视频、小说）的日常项目生产任务
problem_types: ["带锁硬改框架或业务对话竞态直改框架", "抄写重复软件工程规矩导致体用口径打架", "大型框架升级详设未先过质检直接施工返工", "薄主控既拍板又亲自写盘", "特例翻偏成一刀切或改完漏检同步与导出树"]
preconditions:
  - 动引擎/配置/跨层多卡已拉独立分支与隔离工作树（纯 ≤2 卡文档走两类升级通道的轻量通道隔离）
  - 默认必装基准研发流 yong/code-flow 已就绪，通用工程规矩直接复用
  - 全部体层维护操作显式带 --flow ti 独立体账本
lifecycle: 在用
version: 19
derived_from: dao 0.2.1 框架自升级总流程（v24–v25 DAO-122/128；v26 DAO-130 零黑话净中性置换）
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
    U1 --> U1L{"≥5文件/新模块接口/改道法/跨流/封版白板？"}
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
   - **④ 原子装机与重读**：仅改 C 引擎/脚本时经 `scripts/install.{sh,ps1}` 装 `~/.local/bin/`，纯改卡免重编装机；更新后提醒老会话接班或 `read_file` 重读新版 `SKILL.md`/`AGENTS.md`；
   - **⑤ 批写分离与 `resolve-gap` 销账**：显式 `--flow ti`，严守 `batch-draft → approve(含 review_ref 与 quote) → 体·开发 write`，U5 必跑 **`dao resolve-gap`** 销账（带 `source_chat` 已落地硬验 `--u4b <PASS|SKIP_CLOSED|SKIP_USER>` 与 `--u4b-note <≥2字>`）。
3. **反浅表独立 `体·设计`、U0/U1 审位对齐、轻量通道与禁跳审**：
   - 动引擎/配置/顶层道法/跨层多卡（`> 2` 文件）必派独立只读 `体·设计` 落盘详设（`ti/config.toml` `require_artifacts_stages=["U2","做"]` 硬拦，详 `shi-ti-update-design`），禁主控代写浅表大纲；**U0 白板写清前提边界归独立只读 `体·设计`（`fa-ti-adversarial-doubt`），U1 三件套（封版白板+详设+验收矩阵）齐备后再一次性交 `体·质检` 做唯一 U1 合一冷盲审（草稿禁审）；《明确放行令》（`shu-ti-handoff`）绝不可越权豁免草稿期禁审与加锁禁写框架红线**。
   - **纯 `≤ 2` 卡文档改语义（0 引擎/0 配置）走轻量通道**：写 1 页核心改动与边界、禁检出重 worktree 或 5 轮冷启、定向校验后过 1 次 0 压缩只读质检即落盘重锁（仍守禁跳审）。纯注释/格式/单行错别字附 3 行改点走 `--scale small --brief-design` 免审。**禁迎合质疑砍真验与终审底线。**
4. **隔离施工、开工双联表与 S2 防僵死**：动引擎/配置/多卡用独立工作树，纯 `≤ 2` 卡轻量通道禁检出重 worktree；开工与跨大阶段按 `shi-ti-lead` 晒 `U0–U5` 表 A（U2 多车次配表 B）；可机检项按 `fa-ti-revise` 下沉门禁/单测/`ti/coupled.toml`；S2 防僵死按 **`shi-ti-harness-default`** 执行（硬超时、事件优先唤醒、遇阻显式反醒与单项目兜底巡检，禁 `< 3m` 轮询）；实测明标证据类型。
5. **MPSC 单写者与技术加业务两道审核**：
   - **提案收口与源头保真（U0，`DAO-114`）**：业务对话只读禁自改，加锁期 `dao report-gap` 交四要素提案（`evidence`/`goal`/`layer`/`boundary` + `source_chat`；仅私有包走 `dao draft`）并必传 **`user_quotes`**（逐字原话 `<= 1500` 字、口令/Token 必脱敏 `[REDACTED]`；纯单测/巡检自发现填 `N/A（纯技术实测自发现，无人类对话）`）；专职「道维护」用 `dao queue --all-flows` 收敛攒批解锁施工，遇 `missing_user_quotes=true` 或无原话提案，**必先只读查源对话核对用户原话再起白板**。
     - **正例**：`user_quotes` 分栏附用户原话 + `source_chat=conv_id:seq` + 凭证替换 `[REDACTED]`；
     - **反例（禁）**：仅凭二手摘要起白板，或在 `user_quotes` 粘贴明文 token。
   - **两道审核互补**：U4 守技术/内存/锁/体积/跨流/防泄及反浅表倒查；U4 `PASS` 后仅业务提单触发 U4b（`≤ 1` 轮 3 问回审：痛点解没解/有没翻偏/顺不顺手，分歧交用户 `A/B/C`）；**跨机或受阻时主控出 10 行精简 3 问回执交用户转交或直认，禁静默跳过**；两道均过进 U5 销账重锁。

## 执行清单

1. **U0 收敛**：业务 `report-gap`（附 `user_quotes`）；维护 `queue --all-flows` 收敛并核 `user_quotes`（缺原话先只读查源），拉独立工作树，核 `lock-status`，锁 `--flow ti`，晒 `U0–U5` 表 A（多车次配表 B）；U0 白板写清前提边界交独立只读 `体·设计`（禁拉 `体·质检` 沾手草稿）
2. **U1 设计**：中大提案先溯源 `source_chat`（目的重构声明取代点）；实质升级派独立只读 `体·设计` 过 `fa-ti-adversarial-doubt` 并落盘详设与验收矩阵（仅零行为小改折叠走 `--scale small --brief-design`）；U1 三件套齐备后一次性交 `体·质检` 过 U1 合一审或前置三合一轻量审（禁 0 审计）；报用户拍板并 `dao unlock`
3. **U2 开发**：按 `shi-code-exec-flow` 互斥施工，守「增一删一」与 `qi-ti-dao-engine` 体积门禁、6 类硬核 0 蒸发与 U2 四选一处置码，跑 `couple-check --diff-fidelity`，起草 `draft`/`batch-draft`
4. **U3 实测**：按改动域定向实跑（动引擎/配置全跑 4 铁项 CTest+同步守卫+全流 `check`+`oss-export`+装机；纯改卡秒跑受影响流 `check`+`couple-check`+`oss-check` 禁无关全跑 CTest）并标证据类型
5. **U4 技术终审**：U3 全绿后全新 0 压缩体·质检按 `shi-code-team-qa` 与 `shu-ti-blind-review`（P0槽位①/R3分轨，旧 `≤ 2` 轮由体层正本覆盖）冷盲审+反浅表倒查（U1/U4 附 1 号槽 `boss_context_and_intent`）落 `dao review`
6. **U4b 业务回审**：仅业务提单触发，U4 `PASS` 后 `≤ 1` 轮 3 问回审（受阻出 10 行回执交用户禁静默跳过，分歧交 `A/B/C`）
7. **U5 收口**：两道过 → 附 `review_ref` 落 `approve` → 体·开发 `write` → `dao resolve-gap`（带 `source_chat` 必附 `--u4b`/`--u4b-note`）销账 → 装机必重锁 `dao lock` → 通知重读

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

- 与 `code-flow` 零重复；MPSC 单写者零竞态；U4/U4b 两道审核闭环；守两类升级通道与 `qi-ti-dao-engine` 体积门禁；U5 已落地提案 100% `resolve-gap` 销账且必重锁。

## 为什么成立

以 `code-flow` 为底座只守框架 5 项差异防漂移；MPSC + 两道审核 + `resolve-gap` 销账 + 增一删一预算，才能防竞态、防一刀切、防提案积灰与卡片膨胀。

## 什么现象说明它可能错了

- 他流 `check` 爆红、同步守卫失配或导出树断链：U3 漏跑；借轻量通道/迎合砍 U1 设计或测试：违背反裁剪底线；已落地提案仍挂 `queue` 积灰：U5 漏跑 `dao resolve-gap`；无故突破 48 KB 级联或擅打 `size_exempt`：违体积守卫。

## 来源与继承

- 挂在 `shi-ti-lead` 下，下挂 `shi-ti-update-roles`；v10–v14（DAO-068–105）；v15（DAO-114）；v16（DAO-119）；v17（DAO-120）补 P0 槽位护栏与 QA 1 号槽两段式冷盲指针。
