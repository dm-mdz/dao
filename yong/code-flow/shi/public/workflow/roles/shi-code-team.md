---
id: shi-code-team
layer: 势
mode: 固定
title: 软件研发团队分工总纲：四维角色、独立串联集成、4 层分轮测试与全关口独立审计
parent: []
uses: [shi-code-workflow, fa-code-table-map, shi-ti-base-roles, shi-ti-base-common, shu-ti-wave-foreman]
use_when: 软件研发项目开期定阵型、划定目录写边界、启用独立串联集成岗、组织波次合入与收口验收时
not_when: 视频制作团队分工（走 video-flow）；长篇小说分工（走 novel-flow）
problem_types: ["小活配重管理层或大活缺横向串联", "多岗位改同一分支互相覆盖", "测试与审计混岗导致规则打架", "草稿原型或写码半截乱拉审计内耗", "跨主机越界编iOS或总控埋头写码断联"]
preconditions:
  - 已读体层四维基线（shi-ti-base-roles / shi-ti-base-common）与研发施工通规（shi-code-team-common）
  - 已明确项目形态（纯 C11 单栈或跨端多栈）、分期与 Worktree 目录边界
lifecycle: 在用
version: 8
derived_from: dao 0.2.1 研发团队总纲，承接 shi-ti-base-roles；v4–v7 定锁点互斥审、4 层测、反浅表与视觉基准 P1；v8（DAO-083）同步防 0 审计、热修 H5 边界与 LINT(code_qa_gates)
---
# shi-code-team 软件研发团队分工总纲

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控
    participant Arch as 架构（设计线）
    participant Exec as 工头与开发池（L1单测）
    participant Int as 串联集成岗（L2a联调）
    participant Test as 测试岗（QC：L2b集成+L3验收）
    participant QA as 审计/质检岗（QA：互斥只读）
    participant Rel as 发布岗
    participant DAO as 体层 dao 工具与规则库

    L->>DAO: 核对 shi-ti-base-roles 三档判定表（任意管理者并发不超 5）
    L->>Arch: 想阶段直连架构出原型、详设与《业务链路装配表》（草稿/原型半截不审）
    Arch->>QA: 锁点①②定稿交用户前各过 1 次互斥设计审计（不重审前序、禁评无基准审美）
    L->>Test: S3 前置细粒度用例与复跑框架（shi-code-team-test）
    Test->>QA: 锁点③前审 T5 任务书与 T6 用例（不重审锁点②）
    L->>Exec: 下发四段式派活单（TASK/SPLIT/MODELS/DONE，写码半截禁拉审计）
    Exec->>DAO: 按 shi-code-team-common 独占 Worktree 跑 L1 单测并用 select-chain 选卡
    Exec-->>Int: L1 全绿交付本地 fix/* commit 与交接指纹
    Int->>Int: 走 shi-code-team-integrate 跑 L2a 横向联调、协议对账与 0 孤儿贯通
    Int-->>L: 端到端整机贯通 + floor-guard 0 ERROR
    L->>Test: 跑 L2b 集成（一/二轮回归防修A坏B）→ L3 验收（一/二轮零替身封版）
    Test-->>Exec: 缺陷一题一单打回原开发修完亲自复测
    Test-->>L: 本波测试 100% 全绿
    L->>QA: 每波全绿后 1 次 0 压缩独立代码审计（多波大项目总封版前补跨波整机终审）
    QA->>DAO: 按 shu-ti-blind-review 落 dao review（≤2 轮封口、禁改无基准审美）
    QA-->>L: 签发审计 PASS
    L->>Rel: 走 shi-code-team-release 波次合入、签名打包、oss-check 与封板签收
```

## 执行流程图

```mermaid
flowchart TD
    G0["薄主控拿到已确认研发目标与项目偏好包【阴】"] --> G1{"按客观三档表定阵型与测试裁剪"}
    G1 -->|"小活：1岗 + ≤2文件"| G2["直派 1 人：10–30 行简设 → S3 前置三合一轻量审 → L1 单测+真验 → S5 收尾 1 轮独立审"]
    G1 -->|"轻通道：2–8文件"| G2B["轻通道（禁引擎/顶层契约/跨端状态机）：简设 → S3 前置轻量合审 → 续聊开发单测直验 → S5 唯一代码审"]
    G1 -->|"中型常规：2–3岗/动核心"| G3["锁点①②合审 + S3 自核 + 1工头兼串联 L2a + 独立 QC(L2b+L3) → S5 唯一代码审"]
    G1 -->|"大活：≥4模块/多波/≥3对接"| G4["锁点①②③互斥审计 + 独立 shi-code-team-integrate + 完整 4 层多轮测试"]
    G3 --> G5["开工前必落盘《业务链路装配表》，各岗独占目录零重叠（并发≤5）"]
    G4 --> G5
    G5 --> G6["L1 单测 → L2a 联调贯通 → L2b 集成一/二轮 → L3 验收一/二轮全绿【阴】"]
    G6 --> G7["每波全绿后 0 压缩 shi-code-team-qa 代码审计（≤2轮）；多波总封版前补跨波终审【阴】"]
    G7 --> G8["shi-code-team-release 波次合入、oss-check、正式出包与封板签收【阴】"]
    G2 --> G9["按 shu-ti-handoff 硬口径交账"]
    G2B --> G9
    G8 --> G9
```

## 原则

1. **统一四维骨架 + 防 0 审计四档裁剪与反浅表铁律**：共用四维（薄主控/设计/执行/监督），管理最多 3 级、**任意管理者并发 `≤ 5`**，同岗返修续聊。**无论大中小活均禁 0 审计裸奔**：小活（`≤ 2` 文件）与轻通道（`2–8` 文件，**禁引擎/顶层契约/跨端状态机，须派独立架构**）均先落 10–30 行简要设计 → **S3 前置三合一/轻量合审** → 单测+真验 → **S5 收尾 1 轮独立 0 压缩审**（仅纯只读问答、纯注释/格式、单行错别字免审）；中型合锁点①②审、S3 主控与测试自核、1 工头兼串联 L2a + 独立 QC（L2b+L3）+ 唯一代码审；大活跑齐三锁点审、独立串联集成与 4 层多轮测。**分档只裁人手与重型文档，永不裁设计、测试、真验与防 0 审计，禁薄主控浅表大纲代设计岗、禁迎合质疑砍底线。**
2. **8 个清晰专业岗位，按四档与技术栈启用**：设计线 `架构`（`shi-code-team-arch`）；执行线 `核心`（`shi-code-team-core`）、跨端 `前端壳`（`shi-code-team-fe`）与 `移动`（`shi-code-team-mobile`）、大活独立 **`串联集成`**（`shi-code-team-integrate`，下挂 `≤ 5`）及 `发布`（`shi-code-team-release`）；监督线物理分离 **`测试（QC）`**（`shi-code-team-test`）与 **`审计/质检（QA）`**（`shi-code-team-qa`）。纯 C11 单栈启 `架构/核心/测试/质检/发布`。
3. **四段式派活 + 目录物理隔离**：派活写清四段——① 目标与刻意省略项；② 零重叠目录白名单（独占 Worktree 与 `fix/*`，共享 Schema 串行）；③ 模型分工（只上报不私自切换）；④ 可实跑验收命令与 `≤ 20` 行三栏回报。
<!-- LINT.IfChange(code_qa_gates) -->
4. **4 层分轮测试 + 防 0 审计互斥关口与客观基准切割**：守 **L1 单测（开发）→ L2a 联调（开发+串联）→ L2b 集成（QC 一/二轮回归防修 A 坏 B）→ L3 验收（QC 一轮真包实景+OS 4 项+空载/10m 探索/二轮 `doubles=none`）**。严禁草稿/原型/写码半截乱审且**严禁 0 审计裸奔**：大活锁点①②③前各 1 次互斥审，中型合①②为 1 次审+③自核，小活（`≤ 2` 文件）与轻通道（`2–8` 文件）走 S3 前置三合一/轻量合审+S5 收尾 1 轮独立 0 压缩审（仅纯只读问答、纯注释/格式、单行错别字免审）；多波总封版前补跨波终审（均 `≤ 2` 轮、只拦真 P0/P1、P2 放行）；**必拦相对既有基准端/定稿原型的控件缺项、矢量退化为纯文字、色板或词库/配置缩水（客观规格偏离 P1）、高观测 DFX 黑盒/吞错/热路径刷屏（P1）及超极小活缺独立设计岗正本/浅表大纲直入施工（P1，涉引擎/顶层大改 P0）；「禁评审美」仅限无基准主观口味**；车道 2 `shi-code-hotfix` 仅 30m P0 止血延后前置审并强保 H5 收尾独立核对（非 0 审）；车道 4 涉逻辑/分支/资源/安全测通补轻量终审（纯死码/格式免审）。
<!-- LINT.ThenChange(yong/code-flow/shi/public/workflow/roles/shi-code-team-qa.md:code_qa_gates) -->
5. **跨主机各守原生边界**：macOS 签名与 iOS 真机部署固定派绑定 Mac 的宿主机；重构建错峰执行。

## 执行清单

1. 开期按三档表与技术栈定启用岗位及测试/审计裁剪档位，核查任意管理者并发严格 `≤ 5`
2. 想阶段直连架构（草稿不审），锁点①②③定稿前各 1 次互斥审；开工前落齐《业务链路装配表》与四段式派活单
3. 核查开发岗均在独立 Worktree 本地 `fix/*` 跑绿 L1 单测，未直推主干、未私改受控底座与既有测试
4. 先经工头或独立 `shi-code-team-integrate` 完成 L2a 跨端联调贯通，再交 `shi-code-team-test` 跑齐 L2b 一/二轮与 L3 一/二轮全绿
5. 每波全绿后拉全新 0 压缩 `shi-code-team-qa` 做 1 次代码审计（`≤ 2` 轮；多波总封版前补跨波终审），凭 PASS 派 `shi-code-team-release` 合入打包封板
6. 收官核对四账（纯净本机模式核 `dao` 内置账本）与 `dao model-stats`，交用户拍板

## AI 做不到的

增设长期新岗位、推翻已锁架构与无基准审美、批准改既有测试老预期、批准推 `main` 或公网远端、2 轮审计后中级以上分歧裁决、以及决定是否切换 AI 模型，均须用户本人决定。

## 做法

### 软件研发岗位全景与目录边界表

| 岗位 | 所属维度 | 适用形态 | 核心职责与独占目录边界 | 对应岗位卡 |
| --- | --- | --- | --- | --- |
| **架构** | 设计线 | 必选 | 规格文档、白底 `.html` 原型、契约 Schema、《业务链路装配表》 | `shi-code-team-arch` |
| **核心** | 执行线 | 必选 | `src/`、`include/`、L1 核心单测与经批上游底座 | `shi-code-team-core` |
| **前端壳** | 执行线 | 跨端项目 | `shell/`、`ui/`、协议 TS 包、`plugins/` 与 L1 单测 | `shi-code-team-fe` |
| **移动** | 执行线 | 移动项目 | `mobile/`、FFI 胶水、Android/iOS 工程与 L1 单测 | `shi-code-team-mobile` |
| **串联集成** | 执行线 | 大活独立 | L2a 横向拼通跨端/跨模块契约、联调接缝与 0 孤儿端到端链路（下挂 `≤ 5`） | `shi-code-team-integrate` |
| **测试（QC）** | 监督线 | 必选 | S3 前置用例/框架、L2b 集成一/二轮回归与 L3 验收一/二轮封版（不改业务码） | `shi-code-team-test` |
| **审计/质检（QA）** | 监督线 | 必选 | 小活/轻通道前置轻量+收尾审、锁点①②③互斥设计审、单波代码审与跨波终审（0 压缩只读、`≤ 2` 轮、禁评无基准审美） | `shi-code-team-qa` |
| **发布** | 执行线 | 必选 | 凭双证波次合入、全量门禁、签名打包、开源白名单导出与封板签收 | `shi-code-team-release` |

## 做到什么算好

- 小活轻快不堆管理层，大活横向拼通零断链，多岗并行 0 文件冲突、0 削弱测试，草稿与写码半截 0 乱审。
- 100% 合入提交均经「L1 → L2a → L2b 一/二轮 → L3 一/二轮全绿 → 独立代码审计 `PASS`」，多波封版前经跨波终审扫净残留。

## 为什么成立

把 Agent/Bot 合为四维结构，补齐大项目横向串联短板，并把 4 层阶梯实测（QC）与互斥/单波/跨波只读审计（QA）拆清，兼顾吞吐、连贯与客观把关。

## 什么现象说明它可能错了

- 单文件微调拆给 4 岗流转：未按小活直派降级；借“小活/轻通道”0 审计裸奔或砍设计/单测/真验，或引擎/顶层契约走轻通道/薄主控代设计：违反防 0 审计与反浅表铁律，立停补齐。
- 草稿/半截拉审、审计越权翻盘无基准审美，或两岗撞改同文件：违审计红线或 `SPLIT` 白名单未划清。

## 来源与继承

- 软件研发团队分工根势（`parent: []`），直挂 `shi-code-team-common`、`shi-code-team-arch`、`shi-code-team-test`、`shi-code-team-qa`、`shi-code-team-release`（5 张）；施工执行岗 `core/fe/mobile/integrate` 挂在 `shi-code-team-common` 下（4 张）。
- 落位 `yong/code-flow/shi/public/workflow/roles/`。
