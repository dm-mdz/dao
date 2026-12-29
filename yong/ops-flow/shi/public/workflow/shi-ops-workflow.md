---
id: shi-ops-workflow
layer: 势
mode: 固定
title: 全域运营与情报流双引擎总流程势（O0 + 引擎一 O1–O3 双态扫雷研判 / 引擎二 O4–O6 五术增长复盘）
parent: []
uses: [shi-ti-lead, shi-ti-base-roles, dao-ops-01, fa-ops-intel-roi, fa-ops-channel-compliance, fa-ops-data-feedback, shu-ops-search-geo, shu-ops-launch-cro, shu-ops-free-tool-loop, shu-ops-copy-social, shu-ops-ecom-daily, qi-ops-recon-tools]
use_when: 任何需求情报扫雷（常驻自动巡航或人工定向深挖）、竞品动态实机证伪、ROI立项评估、已有产品全域SEO/GEO/微工具/社媒种草/电商日常运营、渠道合规核验与上线复盘反哺任务的端到端编排
not_when: 纯软件工程开发（走 code-flow）；长篇小说创作（走 novel-flow）；长视频剪辑配音成片（走 video-flow）；全设备视觉皮肤主题制图（走 theme-flow）
problem_types: ["把已有产品日常增长强塞回扫雷流程内耗", "O1扫雷拿SaaS偏见提前砍掉零散小卖家轻工具痛点", "未做真机竞品快照凭口头赞美立项", "未经用户亲口双确认擅自对外发布改价或批A发B", "把历史反哺指令单喂进独立冷盲终审污染质检"]
preconditions:
  - 已明确本次进入模式（引擎一常驻巡航或定向深挖 / 引擎二已有产品日常增长 / 全链串联）与生效偏好包（L0 或 L1/L2）
  - 已加载 yong/ops-flow/skill/ops-flow/SKILL.md 与体层通用规则
lifecycle: 在用
version: 5
derived_from: dao 0.2.1 全域运营与情报流总流程势；v3–v4（DAO-083/131）禁跳审与分级裁决；v5（DAO-143）保 <1MB draft_sha256+epoch 锁，补 O5C PASS 整包只读流通态与非阻塞两步异步跨队承接
---
# shi-ops-workflow 全域运营与情报流双引擎总流程势（O0–O6）

## 交互时序图

```mermaid
sequenceDiagram
    participant U as 用户
    participant L as 薄主控
    participant Recon as 情报扫雷
    participant Judge as 实机研判
    participant Growth as 搜索/渠道
    participant QA as 合规复盘质检
    participant DAO as 体层 dao 与规则库

    U->>L: 定入口模式（引擎一/引擎二/全链）(O0)
    L->>DAO: 选 shi-ops-pack-default 或 L1/L2 包并建白板
    opt 引擎一（O1–O3，可独立结案）
        L->>Recon: O1 常驻巡航出周报 / 人工定向深挖
        Recon->>DAO: fa-ops-intel-roi + qi-ops-recon-tools 落 intel/ 活库
        Recon-->>L: 交简报或线索池（G-source-verified）
        L->>Judge: 附 O1 白板做实机证伪(O2，过 require_artifacts)
        Judge->>DAO: fa-ops-intel-roi + shu-ops-free-tool-loop 算双轨 ROI(O3)
        Judge-->>L: 交 1 页《立项机会单》草案
        L->>QA: 封版前唯一 0 压缩只读自洽审
        QA-->>L: 核验结论
        L->>U: 拍板（立项转生产流 / 观察 / 否决入黑名单）
    end
    opt 引擎二（O4–O6，已有产品直入）
        L->>Growth: 发前 4 步复盘拟增长白板(O4)
        Growth->>DAO: fa-ops-data-feedback + fa-ops-channel-compliance
        Growth-->>L: 交白板草案（小优化出简白板）
        L->>QA: O4 封版唯一 0 压缩自洽审（小型任务轻量核）
        QA-->>L: 合规自洽结论
        L->>U: 拍板锁白板进入 O5
        L->>Growth: 附白板按战场选 5 术卡执行(O5)
        Growth->>DAO: dao-ops-01 + 5 术卡 + fa-ops-channel-compliance
        Growth-->>L: 交发布包、预览、五道锁与 draft_sha256/epoch
        L->>QA: 上线前只读终审（按分级裁决：P0限2轮/P1第3轮交总监）落 dao review
        L->>U: 呈预览与底价单亲口双确认（G-external-double-confirm）
        U-->>L: 双确认放行上线
        L->>QA: 核脚本化同口径归因与 72h 回收(O6，禁喂反哺单)
        L->>DAO: 1 页《反哺指令单》回流生产流，新痛点回 O1，伯乐入 L2
    end
```

## 执行流程图

```mermaid
flowchart TD
    O0["O0 选引擎选包+建白板【阴】"] --> M{"入口模式？"}
    M -->|"引擎一"| O1["O1 双态扫雷：常驻巡航/定向深挖(fa-ops-intel-roi+qi-ops-recon-tools)【阴】"]
    O1 --> O2["O2 动态实机证伪：附O1白板+逆向+真机快照+L0-L3【阴】"]
    O2 --> O3["O3 ROI裁决：双轨RICE+shu-ops-free-tool-loop+自洽审→《立项机会单》【阴】"]
    O3 --> G1{"用户裁决？"}
    G1 -->|"观察/否决"| END1["入 rejected_verified 黑名单结案"]
    G1 -->|"立项"| PROD["移交生产流，成品后进 O4"]
    M -->|"引擎二"| O4["O4 增长白板：发前4步+fa-ops-channel-compliance+自洽审(小型任务轻量核)【阴】"]
    PROD --> O4
    O4 --> G2{"锁白板？"}
    G2 -->|"否"| O4
    G2 -->|"是"| O5["O5 增长执行：dao-ops-01 + 5 术卡分车厢落地【阳】"]
    O5 --> O5C["五道锁+预览+draft_sha256/epoch+0压缩只读终审（按分级裁决：P0限2轮/P1第3轮交总监）【阴】"]
    O5C --> G3{"亲口双确认？"}
    G3 -->|"改"| O5
    G3 -->|"放行"| LIVE["对外发布/调价生效"]
    LIVE --> O6["O6 同口径复盘与72h回收(fa-ops-data-feedback)→1页《反哺指令单》【阴】"]
    O6 -->|"缺陷"| PROD
    O6 -->|"新痛点"| O1
```

## 原则

1. **双引擎独立进出 + O1 双态 + `O0–O6` 开工双联表**：引擎一（O1–O3）专攻扫雷立项，于 O3 独立结案；引擎二（O4–O6）专攻已有产品增长，直入 O4。O1 双态并行：① **常驻自动雷达巡航态**（独立运营环境 0-LLM 适配器 + 三层去重 + 跨周升温检测，异常源首行显报、新词人控点亮，按周出极简《待拍板机会简报》，候选 `≥ 4` 项同步纯白离线 Explainer HTML）；② **人工定向深挖态**（指定赛道即时宽进采原生痛点）。开工与跨大阶段晒**表 A（按 `O0–O6` 逐行 7 行严禁合行，格内 `1. 2. 3.` 编号写动作与固定审计位；引擎一 `O4–O6` 原位标「免（O3 结案）」、引擎二 `O1–O3` 原位标「免（直入引擎二）」禁删行）**，多赛道或多渠道战役紧随附**表 B（`O5` 按 5 术卡分车厢）**。
2. **禁止跳过独立审核、封版自洽审与入场硬门禁**：严禁跳过独立审核——O3《立项机会单》与 O4 增长白板封版前各做唯一 1 次全新 0 压缩只读自洽审；**引擎二单渠道小优化/轻扫雷**不启用车次统筹，但必过 **O4 简白板前置轻量核 + O5 上线前合规错价只读终审（按分级裁决：P0 限 2 轮/P1 第 3 轮交总监）+ O6 独立复盘质检**；常规进 O2 必附 O1 线索白板、进 O5 必附锁定 O4 白板（小型任务按体层传 `scale="small" brief_design="..."` 放行）。
3. **两项不可豁免门禁 + 四项条件门禁唯一合法 `waive` 边界**：`G-source-verified` 与 `G-channel-compliance` 严禁 waive；条件门禁仅在唯一边界允许规范 waive（`G-empirical-proof` 仅 O1 纯扫雷移交 O2 与 O4 内部微工具纯草案移交 O5；`G-price-floor-lock` 仅非交易/无调价发券；`G-external-double-confirm` 仅 O4 内部白板/只读体检；`G-same-cohort-review` 仅冷启首期建基线）。
4. **防漂移双确认、两态流通封存与非阻塞异步承接**：
   - 对外动作永久保留 `<1MB`（`<1ms`）预览截存与 `draft_sha256 + epoch` 亲口双确认锁（改 1 字作废重审）；国内电商体验分/PXI 亮黄灯享立即停投例外；O6《反哺指令单》**严禁喂入任何冷盲终审**。
   - **两态流通与非阻塞异步承接（`DAO-143`）**：**仅终局 `O5C PASS`**（严禁 `S5a`/L1/草稿自封）后整包（正文+封面+素材+配置）入**流通态**（仓外版本目录+文件级只读 `0444`/`+R`，改任一配套文件退回生产态，清理先 `chmod -R u+w`/`attrib -R /S /D`，仅允 4 项 O(1) 操作，免批量介质哈希且 `outputs[]` 限 1–4 终交付）；上游 1s `stat`+`wake=true` 交封存包后即诚实收口，本流独立跑 O5C + `draft_sha256+epoch`，遇 `ENOENT` 反唤 `BLOCKED_HANDOFF`。

## 执行清单

1. **O0 选引擎选包**：判别入口模式（引擎一双态 / 引擎二增长 / 全链），加载 `shi-ops-pack-default`（L0）或专属 L1/L2 包并建/读项目白板
2. **O1 双态扫雷（引擎一）**：以常驻自动雷达巡航（按周交《待拍板机会简报》）或人工定向深挖，用 `qi-ops-recon-tools` 落 `intel/` 三层活库，保 `G-source-verified` 且禁 SaaS 偏见提前砍胶水痛点
3. **O2 动态实机核验（引擎一）**：附 O1 白板开工，执行真机竞品快照 + 5 项免费隐藏信号与 6 周 Cluster/Lift 动态逆向拆解 + Wayback 验伪空白，按 L0–L3 阶梯证伪（过 `G-empirical-proof`）
4. **O3 ROI 裁决（引擎一）**：按双轨商业模型算改良 RICE（微工具协同 `shu-ops-free-tool-loop` 过 40 分评分），过 0 压缩自洽审后出 1 页纸《立项机会单》交用户拍板，否决入 `rejected_verified` 黑名单
5. **O4 增长白板与发前复盘（引擎二入口）**：已有产品直入；非首期先跑发前 4 步复盘，按勾选渠道核查合规底线拟白板，过封版前唯一 0 压缩自洽审请用户锁正本
6. **O5 增长执行与防漂移双确认（引擎二）**：附锁点白板按目标战场选 5 术卡之一落地，核销 `fa-ops-channel-compliance` 红线、错价五道锁、预览截存与 `draft_sha256/epoch`，经只读终审（按分级裁决：P0 限 2 轮/P1 第 3 轮交总监）与用户亲口双确认生效
7. **O6 独立复盘质检与跨流反哺（引擎二收口）**：核验脚本算同口径漏斗（CVR+RPV）与 72h 三类回收，出 1 页纸《反哺指令单》回流生产流并把新痛点回灌 O1，按伯乐原则审批毕业入 L2 包

## AI 做不到的

拍板《待拍板机会简报》与《立项机会单》、点亮新监控词、锁签 O4 增长预算、对 `draft_sha256/epoch` 终稿与底价表执行亲口双确认，以及登录高敏账号过人机校验与提审，必须由用户本人定夺或操作。

## 做法

### O0–O6 阶段、主责岗位与 5 术卡分流速查表

| 阶段 | 主责岗位 | 阴/阳 | 精确卡号或 5 术卡分流 | 放行硬门禁（`waive` 详原则 3） |
| --- | --- | --- | --- | --- |
| **O0 选引擎选包** | 薄主控 | 阴 | `shi-ops-pack-default`（或 L1/L2 包） | 入口模式、渠道、白板与表 A/B |
| **O1 双态扫雷** | 情报扫雷 | 阴 | `fa-ops-intel-roi`、`qi-ops-recon-tools` | `G-source-verified`（`G-empirical-proof` 移 O2） |
| **O2 动态实机** | 实机研判 | 阴 | `fa-ops-intel-roi`、`qi-ops-recon-tools` | 附 O1 白板 + `G-source-verified` + `G-empirical-proof` |
| **O3 ROI 裁决** | 实机研判 → 质检 | 阴 | `fa-ops-intel-roi`、`shu-ops-free-tool-loop` | 0 压缩自洽审 + 1 页《立项机会单》拍板 |
| **O4 增长白板** | 搜索/渠道 → 质检 | 阴 | `fa-ops-data-feedback`、`fa-ops-channel-compliance` | 发前 4 步 + 自洽审（小型任务轻量核）+ 锁白板 |
| **O5 增长执行** | 搜索/渠道 → 质检 | 阳+阴 | 入口 `dao-ops-01` + 5 术卡分车厢：`shu-ops-search-geo`、`shu-ops-launch-cro`、`shu-ops-free-tool-loop`、`shu-ops-copy-social`、`shu-ops-ecom-daily` | 附 O4 白板 + `G-channel-compliance` + `G-price-floor-lock` + `G-external-double-confirm`（`draft_sha256/epoch`） |
| **O6 复盘反哺** | 渠道宣发 → 质检 | 阴 | `fa-ops-data-feedback` | `G-same-cohort-review` + 1 页《反哺指令单》 |

## 做到什么算好

- 引擎一沿 O1–O3 干净出《立项机会单》；引擎二直入 O4–O6 按 5 术卡精准出招，小优化亦零 0 审计，0 合规事故、0 错价穿底、0 批 A 发 B 漂移。

## 为什么成立

双引擎解耦、O1 自动巡航+定向深挖、O5 5 张实战术卡分车厢与 `O0–O6` 双联表加禁止跳过独立审核，既消内耗又堵死违规与漏审。

## 什么现象说明它可能错了

- 已有产品优化被迫重走 O1–O3，或小优化跳过 O4 轻量核/O5 终审、表 A 合行：违背双引擎独立、禁止跳过独立审核与双联表契约。
- 双确认后微调未递增 `epoch` 重审就强发，或将《反哺指令单》塞进冷盲终审：立即停手回滚或重置质检会话。

## 来源与继承

- 全域运营与情报流总流程根势（`parent: []`），下挂 `shi-ops-team` 与 `shi-ops-pack-default`（L0）。
- 承接体层 `shi-ti-lead`、`shi-ti-base-roles`，串联本流全部 13 张正式卡，落位 `yong/ops-flow/shi/public/workflow/`。
