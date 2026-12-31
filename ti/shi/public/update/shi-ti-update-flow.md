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
version: 25
derived_from: dao 0.2.1 框架自升级总流程（v19–24）；v25（DAO-151）同步轻流程/单编复用/2跳二级diff快核HOLD与永久扫雷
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
    L->>Des: U1 复用 code-flow 出设计（规则取代跑 2s 全仓 git grep 清账表+图文同步）
    Des-->>L: 交详设定稿、清账表与验收矩阵
    alt 实质框架升级 U1 定稿前（单逻辑机械同步走 small 轻流程免重 U1；禁跳审，合一不重审）
        L->>Q: 大型/封版白板走完整只读审；中小实质升级走前置三合一轻量审
        Q-->>L: 出具 U1 结论（P0槽位①填表，按等级分轨裁决，禁翻盘方向与审美）
    end
    L->>U: 呈 A/B/C 拍板并请 dao unlock
    L->>Dev: U2 改码/卡（增一删一+单编1次SHA复用+10s自检）起草 draft/batch-draft
    Dev-->>L: 自测、couple-check 与 10s 自检绿灯
    L->>T: U3 复用 U2 同 SHA 0s 重编跑单测+守卫/check/导出树/装机验证（轻流程 QC+QA 合一趟）
    T-->>L: 实测 100% 全绿
    L->>Q: U4 唯一 1 次 0 压缩冷盲审（核 STALE_CONFLICT/DIAGRAM_DRIFT P1）
    Q->>DAO: 按 P0 槽位① 填表落 dao review（按等级分轨）输出 review_ref
    opt <=3f/<=50L 零设计漂移定点微修（2 跳）
        L->>Dev: 2 跳直派原开发并抄送 Des
        Dev-->>Des: 并行/合干前交真实 git diff 快核（Des 具 HOLD 否决）
        L->>T: 改动后必经 U3 实测复绿（禁跳 QC）
        T-->>Q: 复测全绿后再交 U4 复审签发 PASS
    end
    opt 源自业务提案
        L->>Biz: U4b 发变更回执做 ≤1 轮 3 问业务回审（跨机/受阻出10行回执交用户禁静默跳过）
        Biz-->>L: 核痛点/防一刀切/顺手（分歧直呈用户 A/B/C）
    end
    L->>U: 呈审终批 → approve → write（机械 U5 可 2 跳回传 SHA）→ resolve-gap(--u4b) → 同 SHA 装机重锁（U5）
    L->>Biz: 通知已重锁，提醒接班或显式 read_file 重读新版规则
```

## 执行流程图

```mermaid
flowchart TD
    U0["U0 收敛与立项：report-gap→queue --all-flows + 独立WT + --flow ti"] --> U1["U1 独立只读体·设计（规则取代 2s git grep 清账表+图文同步）"]
    U1 --> U1L{"逻辑复杂度？"}
    U1L -->|"多逻辑≥5f/接口/道法/跨流/白板"| U1Q["U1 完整只读审（合一不重审）"]
    U1L -->|"中小实质"| U1S["U1 前置三合一轻量审"]
    U1L -->|"单逻辑 small 轻流程"| U1G{"拍板并 dao unlock？"}
    U1Q --> U1G
    U1S --> U1G
    U1G -->|"未批"| U1
    U1G -->|"已批"| U2["U2 体·开发：增一删一+单编1次SHA+10s自检+couple-check+draft"]
    U2 --> U3["U3 体·测试：同SHA 0s重编跑单测/守卫/check/导出树/装机验证（轻流程QC+QA合一）"]
    U3 --> U3G{"全绿？"}
    U3G -->|"缺陷"| U2
    U3G -->|"全绿"| U4["U4 体·质检：0压缩冷盲审（核 STALE_CONFLICT/DIAGRAM_DRIFT P1）落 review"]
    U4 --> U4G{"PASS？"}
    U4G -->|"大修/涉设计"| U2
    U4G -->|"<=3f/<=50L 2跳"| U2F["2跳直派原开发抄送体·设计→并行/合干前真实git diff快核(HOLD否决)→必回U3复测禁跳QC"]
    U2F --> U3
    U4G -->|"PASS"| U4B{"业务提案？"}
    U4B -->|"否"| U5["U5：approve→write(机械U5可2跳回SHA)→resolve-gap→同SHA装机重锁"]
    U4B -->|"是"| U4R["U4b ≤1轮3问回审（受阻10行回执交人）"]
    U4R --> U4RG{"PASS？"}
    U4RG -->|"翻偏交人A/B/C"| U2
    U4RG -->|"PASS"| U5
```

## 原则

1. **直接复用必装 `code-flow`**：`ti/update` 不抄通用工程、4 层测试、diff 防降标与 QA 护栏，直接复用 `shi-code-think-flow`/`shi-code-exec-flow`/`shi-code-team-test`/`shi-code-team-qa`，本目录只留 5 项框架硬差异。
2. **框架升级 5 项硬差异与「增一删一」**：
   - **① 加锁保护**：日常 `dao lock`；升级前用户 `dao unlock`，收口必重锁；
   - **② 定向体检、同步守卫与体积门禁**：动引擎/配置全跑全流 `dao check`（体层禁 `roles:`）、`test_dao_sync_guard`、CTest 与 `dao couple-check --diff-fidelity`；**纯改卡/文档（`0` 行 C 改动）禁重跑无关 CTest**，仅跑受影响流 `check`+`couple-check --diff-fidelity`+`oss-check`；优先「增一删一」并**守 `qi-ti-dao-engine` 体积门禁与 48 KB 级联**（禁 AI 擅打 `size_exempt`）；高危 P0 节点守 `shu-ti-agent-doc-craft` `≤ 8` 行/`≤ 600 B` SSOT 填空槽位护栏；
   - **③ 导出树复检**：涉公开目录结构/多卡或发版前跑 `dao oss-check` 0 发现并 `dao oss-export` 至仓外临时目录复跑 `check`；纯单卡小改仅需 `oss-check` 0 发现；
   - **④ 单编 SHA-256 复用与大版本锁装机（`S1228-210817`/`DAO-189`）**：同 OS 仅 U2 编译 1 次 `dao` Release 并落路径+SHA-256+HEAD；U3 测该产物（0s 重编）；U5 传 `-PrebuiltBin`/`-PrebuiltSha256`（`--prebuilt-bin`/`--prebuilt-sha256`）给 `scripts/install.{sh,ps1}` 装 `~/.local/bin/`（跨主版本覆写须 `-BossMajorApproval <S-ID>` 过 `dao major-gate-check`，隔离预装用 `-SkipHostSync`）；更新后重读 `SKILL.md`/`AGENTS.md`。
   - **④b `AGENTS.md` 三栏融合（`S1228-211256`）**：命中 `[ACTION_REQUIRED: AGENTS_RECONCILE]` 禁静默删或机械追加，出三栏表（`明确重复 / 冲突或拿不准 / 用户独有保留`）确认后跑 `dao inject-agents --sync-hosts`。
   - **④c 推后通知一级主管与 `trunk` 合 `main`（`S1230-184037`）**：U5 推 `dao-v5`/`trunk` 装机后，跑 `git diff --name-only <prev>..<new>` 调宿主主管清单工具（见 `shi-ti-harness-botflow`），按目录合并发 1 条摘要：`ti/`、`scripts/install.*`、`.githooks/*` 任一改动（含纯安装脚本/纯钩子）→全在役外部项目一级主管；`yong/<flow>/`（`code-flow`/`video-flow`/`ops-flow`/`novel-flow`/`theme-flow`）→对应流一级主管（私包仅所属）。载荷含 SHA/变动流摘要/`action_required=true|false`/`action_steps`（无动作 `wake=false`、需同步/红线 `wake=true`）；常态落 `dao-v5`/`trunk` 禁动 `main` 与版本号，全项实测+终审+`oss-check` 0f+`oss-export` 洁净盒复检拍板后合 `main` 对齐本地公网。
   - **⑤ 批写分离与 `resolve-gap` 销账**：显式 `--flow ti`，严守 `batch-draft → approve(含 review_ref 与 quote) → 体·开发 write`，U5 必跑 **`dao resolve-gap`** 销账（带 `source_chat` 已落地硬验 `--u4b <PASS|SKIP_CLOSED|SKIP_USER>` 与 `--u4b-note <≥2字>`）。
3. **反浅表独立 `体·设计`、U0/U1 审位对齐、轻量通道与禁跳审**：
   - 动引擎/配置/顶层道法/实质多逻辑跨层多卡（`> 2` 文件，单逻辑机械同步除外）必派独立只读 `体·设计` 落盘详设（`ti/config.toml` `require_artifacts_stages=["U2","做"]` 硬拦，详 `shi-ti-update-design`），禁主控代写浅表大纲；**U0 白板归独立只读 `体·设计`（`fa-ti-adversarial-doubt`），U1 三件套齐备交 `体·质检` 做唯一合一审（草稿禁审）；《明确放行令》（`shu-ti-handoff`）禁豁免草稿禁审与加锁禁写**。
   - **逻辑复杂度判轻流程（`S1228-210817`）**：`small` 按**核心逻辑复杂度**判、非盲看文件数——单规则/命名改含 `> 3` 文档/模板/SHA 机械同步仍走 `small`（免重 U1、QC+QA 合一）；纯 `≤ 2` 卡改语义写 1 页简设、免重 WT 或 5 轮冷启、定向校验后 1 次冷盲审；纯注释/格式/错字附 3 行改点走 `--scale small --brief-design` 免审。**禁迎合砍真验与终审。**
4. **隔离施工、0 重叠并开与常驻 WT 原地复用**：动引擎/配置/多卡用独立工作树，**0 文件重叠新任务直接并开工作树禁等落锁/同步（`S1228-210817`/`S1230-175605`）：规划常态 WT `≤ 5`（冲刺 `≤ 7`），临时加塞 `≤ 3`（含主仓）；`≤ 5` 常态槽合完切最新主线+`git clean -fd`+删已合临时分支原地复用护 SSD，仅冲刺 `7->5` 缩容或退废弃分支才 `remove && prune`**；纯 `≤ 2` 卡免重 WT；开工晒表 A/B；可机检下沉 `ti/coupled.toml`/单测；S2 守 `shi-ti-harness-default`。
5. **MPSC 单写者与技术加业务两道审核**：
   - **提案收口与源头保真（U0，`DAO-114`）**：业务对话只读禁自改，加锁期 `dao report-gap` 交四要素提案（`evidence`/`goal`/`layer`/`boundary` + `source_chat`；私包 `dao draft`）并必传 **`user_quotes`**（逐字原话 `<= 1500` 字、口令/Token 脱敏 `[REDACTED]`；纯技术填 `N/A`）；专职「道维护」用 `dao queue --all-flows` 收敛解锁施工，遇 `missing_user_quotes=true` **必先查源对话核原话再起白板**。
     - **正/反例**：正 = 原话+`source_chat`+`[REDACTED]`；反（禁）= 凭二手摘要起白板或粘明文 token。
   - **两道审核互补**：U4 守技术/内存/锁/体积/跨流/防泄及反浅表倒查；U4 `PASS` 后仅业务提单触发 U4b（`≤ 1` 轮 3 问回审：痛点解没解/有没翻偏/顺不顺手，分歧交用户 `A/B/C`）；**跨机/受阻主控出 10 行 3 问回执交人转交或直认，禁静默跳过**；两道均过进 U5 销账重锁。
6. **永久扫雷与 2 跳把关（`DAO-151`）**：仅取代旧规则/阈值/步骤触发（纯新增/错字/私包/修 Bug 豁免）：U1 2s `git grep` 清账表+图文同步，U2 入 10s 自检，U4 判 P1 `STALE_CONFLICT/DIAGRAM_DRIFT`；2 跳微修抄送二级并过合干前 `git diff` `HOLD` 快核（详 `shu-ti-dynamic-scheduler`）。

## 执行清单

1. **U0 收敛与周期静修**：业务 `report-gap`（附 `user_quotes`）；维护跑 `queue --all-flows` 收敛并核 `user_quotes`（缺原话先查源），每 1–2 版跑 `dao report kind=卡库体检` 走 `shu-ti-meditate-replay`（`<3` 早退）+5 法（**禁中途清 settled，`S1228-210006`**）；0 重叠并开 WT（规划 `≤5`/冲刺 `≤7`/加塞 `≤3` 含主仓，常态槽原地复用护 SSD，仅缩容/废弃才 `remove && prune`），核 `lock-status`/`--flow ti`/表 A·B；U0 白板交独立 `体·设计`（禁拉 QA 碰草稿）
2. **U1 设计**：中大先溯 `source_chat`；按核心逻辑定档（单逻辑机械同步 `> 3` 文件走 `small` 免重 U1，`S1228-210817`），实质升级派独立 `体·设计` 过 `fa-ti-adversarial-doubt`（附 4 行客观设计表，小单免）落详设矩阵，三件套齐交 QA 过 U1 审（2 轮运行态歧义仅 QA/P1 R3 总监授 `EMPIRICAL_SPIKE_REQUIRED`）；报拍板并 `dao unlock`
3. **U2 开发**：按 `shi-code-exec-flow` 互斥施工，守「增一删一」/6 类硬核/U2 处置码，交卷前跑 `dao preflight`+`≥1` 条负向自测+`couple-check --diff-fidelity`，起草 `draft`/`batch-draft`；动 C 引擎同 OS 仅编 1 次 Release 落 SHA-256（`S1228-210817`）
4. **U3 实测**：动引擎复用 U2 同 SHA-256 产物（0s 重编）跑 4 铁项；纯改卡跑受影响流 `check`+`couple-check`+`oss-check`（`small` 与 QA 合一趟）标证据类型
5. **U4 技术终审**：U3 全绿后 0 压缩质检按 `shi-code-team-qa`/`shu-ti-blind-review` 审 5 命门、双硬门禁（`dao major-gate-check`/`dao check-prose`）、负向自测与 `[scheduler-brief]`（附 1 号槽 `boss_context_and_intent`）落 `dao review`
6. **U4b 业务回审**：仅业务提单触发，U4 `PASS` 后 `≤ 1` 轮 3 问回审（受阻出 10 行回执交用户禁静默跳过，分歧交 `A/B/C`）
7. **U5 收口**：两道过 → `approve` → `write` → `resolve-gap` 销账 → 动引擎按④同 SHA 装机 → 命中 `AGENTS_RECONCILE` 走④b → 重锁 `dao lock` → 清毕业旧 settled 报 `本次自动清理 X 条、当前保留活跃 Y 条`（`S1228-210006`）+ 报忧前置与 `交付体征`（`shu-ti-director-audit`）→ 按 `git diff` 通知受影响一级主管（④c）；常态落 `trunk`，合 `main` 必过 `oss-check`/`oss-export` 与拍板

## AI 做不到的

开关 `dao unlock`/`dao lock`、拍板体层规则与大架构、裁决 U4b 分歧、批准合入主线及 `git push`，须用户操作或授权。

## 做法

### 一、U0–U5 与 `code-flow` 复用对照

|阶段|复用基线|专属加码|
|-|-|-|
|**U0–U1**|WT/`shi-code-think-flow`|`report-gap`/`queue --all-flows`/`--flow ti`/表A·B/`source_chat`/独立设计/扫雷清账/U1审/`unlock`|
|**U2**|`shi-code-exec-flow`|增一删一/6类硬核/10s自检/`couple-check --diff-fidelity`/`draft`/`batch-draft`|
|**U3**|`shi-code-team-test`|同SHA 4铁项（0泄漏/守卫/`check`/`oss-export`/装机）；纯改卡定向校验|
|**U4–U4b**|`shi-code-team-qa`|U4冷盲+反浅表+扫雷P1落`review`；2跳`HOLD`快核；业务提单U4b 3问回审|
|**U5**|合入封板|`approve`→`write`（机械2跳回SHA）→`resolve-gap --u4b/--u4b-note`→同SHA装机重锁|

## 做到什么算好

- 与 `code-flow` 零重复；MPSC 零竞态；U4/U4b 闭环；守通道/体积门禁；U5 100% `resolve-gap` 重锁。

## 为什么成立

复用 `code-flow` 只守框架差异，兼顾安全、轻快与防膨胀。

## 什么现象说明它可能错了

- 他流 `check` 爆红/守卫失配/导出断链：U3 漏跑；砍 U1/测试：违反裁剪；提案积灰：漏 `resolve-gap`；破 48 KB 或擅 `size_exempt`：违体积守卫。

## 来源与继承

- 挂在 `shi-ti-lead` 下，下挂 `shi-ti-update-roles`；v10–v17（DAO-068–120）；v18（DAO-136）对齐 P0 质检鉴证新根因分级裁决指针。
