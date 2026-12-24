---
id: shi-novel-workflow
layer: 势
mode: 固定
title: 长篇小说创作通用工作流（S0–S6：想阶段白板、三档阵型、阴阳解耦与整车次唯一终审）
parent: []
uses: [shi-ti-lead, dao-novel-01, fa-novel-bible-outline, fa-novel-drafting, fa-novel-blind-qc, qi-novel-review-sync]
use_when: 任何中长篇或系列小说的立项、圣经搭建、三级大纲、分章写作、独立冷盲审校、跨卷重构与交付同步
not_when: 软件研发（走 code-flow）；视频制作（走 video-flow）；一次性几百字随笔问答
problem_types: ["没定大纲盲写崩盘", "多轮探讨忘掉前面共识", "改前提不联动全卷", "商业网文模板污染严肃长篇", "跳过冷盲把硬伤甩给作者", "覆盖作者云端手改"]
preconditions:
  - 已明确作品题材与底线，并选定生效偏好包（试笔走 L0 公共默认包；正式书目走 L1/L2 偏好包）
  - 已加载 yong/novel-flow/skill/novel-flow/SKILL.md 与体层通用规则
lifecycle: 在用
version: 5
derived_from: dao 0.2.1 长篇小说总流程势，承接 shi-ti-lead 与 shi-ti-base-roles；v3（DAO-065）对齐自洽审；v4（DAO-083）落禁止跳过独立审核（单章微调补 S2 前置轻量核+S4 轻量冷盲审）与 S0–S6 开工双联进度表；v5（DAO-131）清零自造黑话、统一第X车次与A/B/C车厢命名、对齐三层分支与按分级裁决
---
# shi-novel-workflow 长篇小说创作通用工作流（S0–S6）

## 交互时序图

```mermaid
sequenceDiagram
    participant U as 作者
    participant L as 薄主控
    participant Arch as 架构（设计线）
    participant F as 工头与主笔（执行线）
    participant Q as 质检（纯只读）
    participant Del as 交付（按需）
    participant DAO as 体层 dao 工具与规则库

    U->>L: 提出书目/分卷/单章目标（S0）
    L->>DAO: 核对 shi-novel-pack-default 或私有包并建项目专属白板
    L->>Arch: 常规直连架构共创圣经与大纲（S1–S2，草稿期不审，白板封版前可 1 次自洽审）
    Arch->>DAO: 走 fa-novel-bible-outline 与 shu-novel-continuity-ledger 锁双时间线
    Arch-->>L: 每轮共识归位白板，交 1 页结论请作者拍板
    L->>U: 呈现白话选项 A/B/C 拍板并锁正本（锁点 1/2）
    U-->>L: 拍板定案
    L->>F: 按小/中/大三档派单并交单章最小状态上下文（S3）
    F->>DAO: 阳类锚点 dao-novel-01（目的: 写章润色）+ fa-novel-drafting 查库
    F-->>L: 交付单章正文、自查与二级新增物清单
    L->>Q: 整车次或本卷写通后拉全新 0 压缩独立质检（S4，唯一 1 次）
    Q->>DAO: 按 fa-novel-blind-qc 与 shu-ti-blind-review 终审落 dao review
    Q-->>L: 出具白话审校单（按分级裁决：P0限2轮/P1第3轮交总监，不改作者既定审美）
    L->>Del: 跑 qi-novel-review-sync 四合一预检与版本锁同步（S5）
    Del-->>L: 交付离线审阅包与同步版本号
    L->>DAO: 回写正本并跑 dao queue 沉淀规则（S6）
```

## 执行流程图

```mermaid
flowchart TD
    S0["S0 立项选包：对齐红线 + 选 L0/L1/L2 偏好包 + 建想阶段白板【阴】"] --> S1["S1 圣经双账（锁点1）：fa-novel-bible-outline + shu-novel-continuity-ledger【阴】"]
    S1 --> S2["S2 三级大纲（锁点2）：总纲/分部/细纲 + 横向串联消费清单【阴】"]
    S2 --> G1{"作者是否拍板锁定正本？"}
    G1 -->|"未拍板"| S1
    G1 -->|"已拍板"| SZ{"按三档判定本车次体量"}
    SZ -->|"小型任务：单章微调/合入作者手改"| S3A["S2修改要点与接缝前置轻量核→直派常驻主笔修改复读接缝【阳】"]
    SZ -->|"中大型任务：连写多章或跨卷重构"| S3B["车次统筹拆车厢派常驻主笔：入口 dao-novel-01（目的: 写章去味）+ fa-novel-drafting【阳】"]
    S3A --> S4["S4 独立冷盲质检：fa-novel-blind-qc + shu-ti-blind-review（唯一 1 次，按分级裁决：P0限2轮/P1第3轮交总监）【阴】"]
    S3B --> S4
    S4 --> G2{"是否清零 P0/P1 硬伤？"}
    G2 -->|"有硬伤"| S3B
    G2 -->|"通过"| S5["S5 静态预检与版本锁同步：qi-novel-review-sync 零覆盖作者手改【阴】"]
    S5 --> S6["S6 设定反哺与进化：二级新增物回写正本 + dao queue 巡检沉淀【阴】"]
```

## 原则

1. **紧扣体层闭环、3×3 继承与 `S0–S6` 开工双联表**：判流命中 `novel-flow` 后，读本流程势、`shi-novel-team` 与偏好包（横轴 `private > protected > public`，纵轴 `L2 > L1 > L0` 就近覆盖，防商业套路污染严肃作品），自上而下按 `道 → 法 → 术 → 器` 干活。开工与跨大阶段晒**表 A（按 `S0/S1/S2/S3/S4/S5/S6` 逐行 7 行严禁合行，格内 `1. 2. 3.` 编号写清动作与固定审计位；单章微调 S1 原位标「免（单章微调不改核心圣经）」禁删行）**，多章连写/跨卷重构紧随附**表 B（`S3` 分车厢：A 车厢前半卷写章去味 / B 车厢后半卷续聊或跨卷零重叠并行）**，单章小型任务免表 B。
2. **想阶段（S0–S2）白板直连架构 + 封版自洽审 + 小型任务禁止跳审**：多轮探讨世界观与大纲时，薄主控维护持久化**项目专属白板 / 记事本**，每轮立即去重归位；薄主控直连 `架构` 共创，**不设中间传话层、草稿迭代期严禁拉质检乱审**——中大型任务在多轮白板最终封版升格正本交作者签收前触发**唯一 1 次 0 压缩只读自洽审**（查 S1+S2 时间线/设定矛盾与漏项）；**单章微调/合入作者手改亦严禁跳过独立审核**，必在 S2 写清本章修改要点、前后三段接缝与禁碰红线过 **1 次前置轻量核**，改完再过 S4 轻量独立冷盲审（均禁越权推翻作者既定方向与文风）。作者拍板即写穿唯一真值正本。
3. **做阶段（S3–S5）三档阵型 + 阴阳解耦**：
   - **阴类**写死精确卡号：`fa-novel-bible-outline`、`shu-novel-continuity-ledger`、`fa-novel-blind-qc`、`qi-novel-review-sync`，并用三大引擎门禁兜底；
   - **阳类**只写稳定入口锚点（`入口: dao-novel-01｜目的: 写章与去 AI 味润色`），运行时由引擎结合打分与偏好包动态挑卡；
   - 单章微调或合入作者手改属小型任务，薄主控直派常驻 `主笔`；多章连写或跨卷重构属中大型任务，启车次统筹控水位并发（`≤ 5`），**严禁无人值守盲写整本**。
4. **整车次写通后唯一 1 次独立冷盲质检**：由全新 0 压缩只读 `质检` 执行唯一 1 次六维审校，按 `shu-ti-blind-review` 分级裁决（P0 限 2 轮/P1 第 3 轮交总监）；只拦客观硬伤与明显 AI 腔，**严禁越权推翻作者已拍板的文风审美**。
5. **白话汇报与零覆盖作者手改**：向作者汇报讲白话故事与直观后果；云端同步必查 `revision_id` 乐观锁，100% 保留作者手改。

## 执行清单

1. **S0 立项与白板**：对齐题材红线，选 `shi-novel-pack-default`（L0）或 L1/L2 书目包，建想阶段专属白板
2. **S1 圣经双账（锁点 1）**：走 `fa-novel-bible-outline` 与 `shu-novel-continuity-ledger` 锁双时间线（过 `G-novel-timeline-lock`）
3. **S2 三级大纲（锁点 2）**：出总纲/分部/细纲与横向串联清单，作者拍板写穿正本
4. **S3 分章正文**：按三档直派或车次统筹派常驻 `主笔`，带单章最小状态上下文走 `fa-novel-drafting`（过 `G-novel-no-overwrite-human`）
5. **S4 唯一冷盲**：全新 0 压缩 `质检` 走 `fa-novel-blind-qc`（过 `G-novel-blind-qc-pass`），按 `shu-ti-blind-review` 分级裁决清零 P0/P1（P0 限 2 轮/P1 第 3 轮交总监，P2 记账放行）
6. **S5 预检同步**：跑 `qi-novel-review-sync` 扫雷、建离线审阅包并走乐观锁同步
7. **S6 反哺进化**：二级新增物回写正本，跑 `dao queue` 巡检沉淀规则

## AI 做不到的

拍板作品母题与风格基调、决定角色命运与情感留白、授权三级新增物主线改动，以及云端首次登录与冲突改稿二选一，必须由作者亲自裁决。

## 做法

### S0–S6 阶段与阴阳速查表

| 阶段 | 主责岗位 | 阴/阳 | 精确卡号或阳类锚点 | 放行硬门禁 |
| --- | --- | --- | --- | --- |
| **S0 立项白板** | 薄主控 + 架构 | 阴 | `shi-novel-pack-default`（或 L1/L2 包） | 题材红线与白板就位 |
| **S1 圣经双账** | 架构 | 阴 | `fa-novel-bible-outline`、`shu-novel-continuity-ledger` | `G-novel-timeline-lock` |
| **S2 三级大纲** | 架构 | 阴 | `fa-novel-bible-outline` | 串联清单 + 作者拍板 |
| **S3 分章正文** | 主笔（大型任务加车次统筹） | 阳 | 入口 `dao-novel-01`（目的：写章润色）+ `fa-novel-drafting` | `G-novel-no-overwrite-human` |
| **S4 独立冷盲** | 质检（纯只读） | 阴 | `fa-novel-blind-qc`、`shu-ti-blind-review` | `G-novel-blind-qc-pass` |
| **S5 预检同步** | 交付（按需） | 阴 | `qi-novel-review-sync` | 0 阻断扫描 + 乐观锁 |
| **S6 反哺进化** | 薄主控 + 架构 | 阴 | 正本回写 + `dao queue` | 无未回填硬事实 |

### 两条快车道

- **前提跨卷重构**：全仓旧词扫描与前提裁决 → 零重叠并行改卷与正文（附 S3 表 B）→ S4 唯一冷盲（含残词归零）→ S5 同步。
- **单章微调 / 合入作者手改**：不启用车次统筹、表 A 中 S1 原位标免，但**严禁跳过独立审核**——S2 修改要点与前后三段接缝前置轻量核 → 直派常驻 `主笔` 修改并复读前后三段接缝（过 `G-novel-no-overwrite-human`）→ S4 轻量独立冷盲审（过 `G-novel-blind-qc-pass`，禁改作者既定文风）→ S5 乐观锁同步。

## 做到什么算好

- 作品沿 S0→S6 稳健推进，无未锁大纲盲写、无旧案回流、无作者手改丢失。
- 公共流程与书目偏好彻底解耦，开源导出零泄漏。

## 为什么成立

想阶段白板 + 唯一真值层 + 引擎门禁 + 单章最小状态上下文 + 收口唯一冷盲，既挡住长篇中后期崩盘，又保护作者独有文风。

## 什么现象说明它可能错了

- 小修小改也启用车次统筹、跳过 S2 前置轻量核/S4 冷盲审核直接放行，或中途反复拉质检：未按三档配阵或违背禁止跳过独立审核与唯一终审。
- 正文沾染商业套路或跨卷吃书：偏好包未生效或跳过全仓扫描与引擎门禁。

## 来源与继承

- 长篇小说创作流总流程根势（`parent: []`），与 `shi-novel-team` 双根并行，下挂 `shi-novel-pack-default`（L0）。
- 承接 `shi-ti-lead` 与 `shi-ti-base-roles`，落位 `yong/novel-flow/shi/public/workflow/`。
