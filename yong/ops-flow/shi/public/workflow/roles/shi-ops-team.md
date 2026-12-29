---
id: shi-ops-team
layer: 势
mode: 固定
title: 全域运营与情报流岗位编制总纲：5个互斥专业岗、三档阵型、intel/活库边界与只读质检隔离
parent: [shi-ops-workflow]
uses: [shi-ti-base-roles, shi-ti-base-common]
use_when: 全域运营与情报流编制岗位、划定 intel/ 与 ops/ 物理写目录边界、按小/中/大三档排阵型、调度双引擎与常驻雷达协同及返修时
not_when: 纯软件工程开发（走 code-flow）；长篇小说创作（走 novel-flow）；长视频剪辑配音成片（走 video-flow）；全设备视觉皮肤主题制图（走 theme-flow）；一次性极轻咨询问答
problem_types: ["多岗同时覆盖同一intel活库或发布包目录", "情报扫雷擅自修改人控watchlists开启监控开关", "质检人员直接修改文案价格破坏制审分离", "单渠道小优化也拉重型工头增加内耗", "并发超上限失控导致多渠道口径打架", "把历史反哺指令单喂给冷盲终审污染客观性"]
preconditions:
  - 已选定全域运营与情报流（ops-flow）及生效偏好包（L0 或 L1/L2）
  - 项目工作区已划清 intel/ 三层活库、竞品核验、搜索方案、宣发电商与审阅报告的物理目录边界
lifecycle: 在用
version: 7
derived_from: shi-ops-team v3–v6（DAO-088/120/131 并发、冷盲 1 号槽与分级裁决）；v7（DAO-143）保 draft_sha256+epoch，补 O5C PASS 整包只读流通态与非阻塞两步异步跨队承接（ENOENT 反唤 BLOCKED_HANDOFF）
---
# shi-ops-team 全域运营与情报流岗位编制与协同总纲

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控（总监）
    participant F as 车次统筹（仅大型任务）
    participant Recon as 情报扫雷（引擎一/雷达）
    participant Judge as 实机研判（引擎一）
    participant SEO as 搜索增长（引擎二）
    participant Mkt as 渠道宣发（引擎二）
    participant QA as 合规复盘质检（0压缩只读）
    participant DAO as 体层 dao 工具与规则库

    L->>DAO: 核对 shi-ti-base-roles 三档阵型、独占目录与 fa-ti-orchestrate 并发上限
    alt 引擎一：常驻雷达巡航 / 定向扫雷与立项研判
        L->>Recon: 常驻心跳或定向扫雷，独占写 intel/events、health、observations、pages、views
        Recon->>DAO: 走 fa-ops-intel-roi + qi-ops-recon-tools（禁改 _config/watchlists.yaml）
        Recon-->>L: 呈交《待拍板机会简报》转用户拍板进 O2
        L->>Judge: 附 O1 白板做动态实机与微工具评分，独占写 intel/verify 与 intel/proposals
        Judge-->>L: 提交 1 页纸《立项机会单》草案
        L->>QA: O3 封版前唯一 1 次 0 压缩只读自洽审
        QA-->>L: 返回证据与逻辑核验结论
    else 引擎二：日常增长与合规复盘（5 术卡按岗分工）
        alt 小型 / 中型任务（薄主控直派，不启用车次统筹）
            L->>SEO: 独占写 ops/seo 与 ops/cro（搜索/微工具SEO/人话标题）
            L->>Mkt: 独占写 ops/campaigns、ops/pricing 与 ops/feedback（发布/激励视频/种草/电商）
        else 大型任务（多产品矩阵或多大促战役）
            L->>F: 派车次统筹按产品/渠道零重叠分车厢调度（默认不超5/看板跨车次不超7）
            F->>SEO: 派发搜索与 CRO 车厢（禁碰宣发目录）
            F->>Mkt: 派发宣发、电商日常与回收车厢（禁碰搜索目录）
            F-->>L: 汇总整车次产出并核查两块表压缩水位
        end
        L->>QA: O4 白板自洽审 / O5 上线前冷盲终审（按分级裁决：P0限2轮/P1第3轮交总监，不喂反哺单）
        QA->>DAO: 查 fa-ops-channel-compliance / fa-ops-data-feedback 落 dao review
        QA-->>L: 缺口打回原岗续聊定修，绿灯后交用户双确认放行
    end
```

## 执行流程图

```mermaid
flowchart TD
    T0["薄主控拿到入口模式（引擎一双态/引擎二/全链）、渠道清单与偏好包【阴】"] --> T1{"按客观体量判定阵型档位"}
    T1 -->|"小型任务：单渠道小优化 / 轻扫雷"| T2["薄主控直派1岗出简白板过前置轻量核再执行自查（不启用车次统筹，禁止跳审）"]
    T1 -->|"中型：单引擎闭环 / 2-3 渠道增长"| T3["想段直连实机研判或搜索增长锁白板；做段直派 2-3 岗（并发按 fa-ti-orchestrate）"]
    T1 -->|"大型任务：双引擎并行 / 多产品 / 大促"| T4["启用 1 个车次统筹按产品与渠道零重叠拆车厢调度（默认不超5/看板跨车次不超7）"]
    T3 --> T5["5 岗严格在独占目录写盘，统一 select-chain 一次选齐卡链【阴】"]
    T4 --> T5
    T2 --> T6["独立 0 压缩只读合规复盘质检核验（不喂反哺单，按分级裁决：P0限2轮/P1第3轮交总监）【阴】"]
    T5 --> T6
    T6 --> T7{"客观证据、合规红线与错价锁是否全绿？"}
    T7 -->|"有缺口/风险"| T8["续聊原专业岗定点返修，保持同产品口径一致"]
    T8 --> T6
    T7 -->|"全绿通过"| T9["薄主控核验预览与 draft_sha256/epoch，交用户亲口双确认放行【阴】"]
```

## 原则

1. **四维骨架 + 5 个物理互斥专业岗**：承接 `shi-ti-base-roles` 与 `shi-ti-base-common`，设 **5 个物理互斥专业岗（`情报扫雷`、`实机研判`、`搜索增长`、`渠道宣发`、`合规复盘质检`）**，加体层 `薄主控（总监）` 与仅大型任务启用的 `车次统筹`；并发默认 `≤ 5`（事件看板跨车次可至 `≤ 7`，见 `fa-ti-orchestrate`）；AI 间内部协作用电报体英文，对人保持中文大白话（`DAO-088`）。
2. **物理目录独占写权限 + 人控配置红线**：5 岗写盘目录物理隔离，并发写集 0 重叠；`情报扫雷` 独占写 `intel/` Product 层，**严禁擅自修改或开启人控 `intel/_config/watchlists.yaml` 监控开关（仅可提议）**；`合规复盘质检` **纯只读**，严禁改文案、价格、配置或线索原件。
3. **常驻雷达独立环境协同线**：常驻雷达心跳在独立轻量运营环境定时运行，不抢研发主机构建资源；只写 `intel/` 活库并按周呈交《待拍板机会简报》给薄主控转交用户拍板，绝不擅自拉起 O2 或生产流。
4. **小 / 中 / 大三档配阵、禁止跳过独立审核与双联进度表**：**小型任务**（单渠道单篇优化或 `≤ 1` 象限轻扫雷）直派 1 岗不启用车次统筹，但**严禁跳过独立审核**（必过 O4 简白板前置轻量核 + O5 上线前合规错价终审 + O6 独立复盘质检）；**中型**（单引擎闭环或 2–3 渠道）直连锁白板后派 2–3 岗；**大型任务**（双引擎/多产品/大促）启 1 个 `车次统筹` 互斥拆车厢（并发默认 `≤ 5` / 看板跨车次 `≤ 7`）。开工按 `shi-ops-workflow` 晒 `O0–O6` 表 A，多车次配 O5 5 术卡表 B。
5. **同产品续聊返修 + 纯只读冷盲质检**：返修优先续聊原专业岗保口径一致，单 Bot 换班遵体层 `ti/skill/dao/SKILL.md`；`合规复盘质检` 保持全新 0 压缩只读，严禁改资产、严禁喂入《反哺指令单》、严禁推翻用户已拍板定调；薄主控交质检必附 1 号槽 `boss_context_and_intent`（`≤30` 行，含老板立项目标、商业定调与拍板取舍，0 执行辩解）供两段式冷盲裁决前对齐（`shu-ti-handoff`/`shu-ti-blind-review`），严明区分 `boss_context_and_intent`（必交）≠ 历史《反哺指令单》/过程辩解（仍严禁喂入）。

## 执行清单

1. 开工按三档判阵型并晒 `O0–O6` 表 A（多车次配表 B），核清 5 岗 `dao` 身份前缀、5 术卡分工与独占写目录
2. 派单必传四要素：引擎与渠道、独占写目录与禁碰区（含禁改 `intel/_config/watchlists.yaml`）、偏好包与锁定白板、门禁证据清单
3. 核查并发守 `fa-ti-orchestrate`（默认 `≤ 5` / 看板跨车次 `≤ 7`），常驻雷达归独立运营环境只呈《待拍板机会简报》；返修续聊原会话，换班遵体层水位表
4. `合规复盘质检` 严格物理只读 0 压缩隔离，小型任务亦过前置轻量核与终审，严禁改资产与喂入《反哺指令单》
5. 对外发布/改价前由薄主控按 `DAO-087` 亲验门禁实证、预览截图/Explainer 页面可见可用与 `draft_sha256/epoch`，交用户亲口双确认

## AI 做不到的

替代用户拍板立项投研与商业定调、点亮 `watchlists.yaml` 新监控词、授权越过渠道合规底线、对价格亏损兜底，以及在分级质检触熔断（P0 连败 2 轮或 P1 第 3 轮总监未决）、连换 `≥ 2` 次卡死或需换模型时做最终拍板，必须由用户本人定夺。

## 做法

### 一、5 个互斥专业岗物理目录、术卡分工与权限总表

| 岗位 | 所属维度 | `dao` 身份前缀 | 核心职责与 5 术卡分工 | 独占写目录 / 权限 |
| --- | --- | --- | --- | --- |
| **薄主控（总监）** | 薄主控 | `--role 总监 --name "总监·<名>"` | 选引擎选包、晒双联表、转交简报、串联立项/反哺单、核双确认 | 不替写素材与线索；批写分离 |
| **车次统筹** *(仅大型任务)* | 执行线 | `--role 岗位 --name "工头·<名>"` | 多车次多渠道/多象限零重叠拆车厢（默认 `≤ 5` / 看板 `≤ 7`）、管水位换班与收口 | **禁改白板、线索原件与发布包** |
| **情报扫雷** | 执行线（引擎一） | `--role 岗位 --name "情报扫雷·<名>"` | 五大象限常驻巡航/定向深挖、维护 `intel/` 三层活库、出《待拍板机会简报》 | 独占写 `intel/events/`、`intel/health/`、`intel/observations/`、`intel/pages/`、`intel/views/`（**禁改 `intel/_config/watchlists.yaml`，仅提议**） |
| **实机研判** | 设计线（引擎一） | `--role 岗位 --name "实机研判·<名>"` | 动态逆向、真机快照、L0–L3 证伪、双轨 ROI 与《立项机会单》；配 **`shu-ops-free-tool-loop`**（40 分评分） | 独占写 `intel/verify/`、`intel/proposals/` |
| **搜索增长** | 设计/执行线（引擎二） | `--role 岗位 --name "搜索增长·<名>"` | 主责 **`shu-ops-search-geo`** 与 CRO；配 **`shu-ops-free-tool-loop`**（工具 SEO）、**`shu-ops-copy-social`**（人话标题） | 独占写 `ops/seo/`、`ops/cro/` |
| **渠道宣发** | 执行线（引擎二） | `--role 岗位 --name "渠道宣发·<名>"` | 主责 **`shu-ops-launch-cro`**、错价五道锁与 72h 回收；配 **`shu-ops-free-tool-loop`**、**`shu-ops-copy-social`**、**`shu-ops-ecom-daily`** | 独占写 `ops/campaigns/`、`ops/pricing/`、`ops/feedback/` |
| **合规复盘质检** | 监督线（纯只读） | `--role 质检 --name "合规复盘质检·<名>"` | O3/O4 自洽审（小型任务轻量核）、O5 合规/错价/`draft_sha256` 终审、O6 同口径复盘核查 | **纯只读**（仅写报告与 `dao review`，**严禁改资产/文案/配置**） |

### 二、跨岗硬交接契约

- **情报扫雷 → 实机研判**：交「过 `quotes_check.py` 验真的 `intel/observations/` + `intel/events/` 原始快照 + `intel/health/runs.jsonl` 异常源清单 + 《待拍板机会简报》」，不带拍脑袋否决结论。
- **搜索增长 / 渠道宣发 → 合规复盘质检**：交「发布包/配置页 + 预览裁切与末步配置截图 + 错价五道锁单（交易类）+ `draft_sha256/epoch`（永久保留 `<1MB` 防篡改锁，免批量介质哈希，`outputs[]` 限 1–4 终交付）+ 门禁证据」，零口头找补、零夹带《反哺指令单》；薄主控随附 1 号槽 `boss_context_and_intent`（`≤30` 行，0 辩解，`shu-ti-handoff`/`shu-ti-blind-review`）。
- **跨队异步承接上游封存包（`DAO-143`）**：接收视频/研发等上游经终局 QA 封存的只读包（仓外版本目录+`0444`/`+R`）时，上游仅做 1s `stat`+`wake=true` 即诚实收口（不代写本流清单、不阻塞等回执）；本流独立跑全套 O5C + `draft_sha256+epoch`，若遇路径/挂载 `ENOENT` 立即反向唤醒上游报 `BLOCKED_HANDOFF`；仅 `O5C PASS` 后整包进入流通态（改任一配套文件退回生产态）。

## 做到什么算好

- 任意任务 5 秒定位阵型档位、归属岗位、匹配术卡与独占目录，并发 0 覆盖冲突、返修 0 口径漂移、常驻雷达 0 越权改配置。
- 制审物理彻底分离，所有证据缺口、错价风险与合规红线在双确认前按分级裁决（P0 限 2 轮/P1 第 3 轮交总监）封口。

## 为什么成立

运营与情报横跨采集、证伪、搜索、微工具、社媒、电商与风控。切清 `intel/` 与 `ops/` 写边界、明确 5 术卡归属并坚持只读冷盲质检，既防越界覆盖又避免小型任务被重阵型拖慢。

## 什么现象说明它可能错了

- `情报扫雷` 擅自改 `intel/_config/watchlists.yaml` 开启新词或越权否决线索：目录与权限失守，立刻回滚。
- `合规复盘质检` 直接动手改文案或调券参数：破坏制审分离，立刻回滚交原岗修改。
- 单篇标题优化也启用车次统筹和 4 个并发子 AI：阵型过重，降回小型任务单岗模式。

## 来源与继承

- 单主父卡挂在 `shi-ops-workflow` 下（`parent: [shi-ops-workflow]`），引用 `shi-ti-base-roles`、`shi-ti-base-common`。
- 落位 `yong/ops-flow/shi/public/workflow/roles/`；v4（`DAO-088`）对齐 `fa-ti-orchestrate` 并发上限、`DAO-087` 主控亲验及 `DAO-088` AI 间电报体指针；v5（`DAO-120`）补两段式冷盲、1 号槽 `boss_context_and_intent` 及显式切割历史《反哺指令单》。
