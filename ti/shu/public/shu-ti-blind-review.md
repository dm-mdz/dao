---
id: shu-ti-blind-review
layer: 术
mode: 固定
title: 独立冷盲终审术：整车次唯一 1 次、P0 填表定级与按等级分轨裁决
parent: [fa-ti-judge]
uses: [dao-ti-02, shu-ti-acceptance-terms]
gates: [G-blind-review-evidence]
use_when: 整车次完工且测试（QC）全绿后，由全新 0 压缩只读质检（QA）执行唯一 1 次独立终审时
not_when: 三类零行为变更免审（原则 1）；草稿/半截/中途（禁乱审）；测试岗跑实景；开工前拆前提（fa-ti-adversarial-doubt）
problem_types: ["中途乱审", "越权改无基准审美", "漏P0或淡化阻断", "低层充实景", "空心卡或丢原话灵魂", "拿P2或1%特例卡停", "超2轮震荡", "报错当0发现"]
preconditions:
  - 整车次完工且测试岗（QC）实景全绿
  - 未参与本车次的独立 0 压缩只读质检（按原则 1 路径 A/B 隔离）
  - 备齐规格、既定事实卡、改动差异与轨迹卡
lifecycle: 在用
version: 24
derived_from: shu-ti-blind-review v24（DAO-143 两级 QA 与实证探针）
---
# shu-ti-blind-review 独立冷盲终审术

## 原则

1. **禁跳审、3 类免审、冷盲 Clean 与反乱审（全仓唯一正本）**：
   - **禁 0 审**：U0 归设计（`fa-ti-adversarial-doubt`）；**QA 严守定稿合一审（U1/锁点，禁草稿）**与 QC 全绿后唯一 1 次终审（大批拆 2–3 域）；**小型**（`≤ 2` 文件/`≤ 1` 章/`≤ 3` 镜）= 1 次前置轻审+收尾审。
   - **唯一免审**：仅①纯只读问答/巡检、②纯注释/格式、③单行错别字三类零行为变更；草稿/半截/中途禁乱审。
   - **冷盲隔离与两级 QA 分工**：守「0 压缩/只读/无辩解/留红线」——**路径 A（首选）**常驻 QA R1 前 **`Clean Fresh Session`**（**同单 R1→R2 禁重清**）；**路径 B** 忙且零交集弹性即退。**两级分工（模型中立，宿主绑定见全局 `settled`）**：① 日常 QA 担 `U1`/单车次 `S5a` 敏捷审；② 唯一待命波尾异构终审员日常 **IDLE（0 调用）**，仅满 3/5 车次封箱 `S5b`/发版前召 1 次，专盯全链回归与双红线 A/B（不重审 routine 细节与审美）。
   - **两段式冷盲（正本）**：① **Stage 1** 核实物、diff、`dao trace` 与 QC 包（Gate B 盲叙防奉承，禁辩解/《反哺指令单》）；② **Stage 2** 核 1 号槽 `boss_context_and_intent`（`≤ 30` 行，0 辩解，`shu-ti-handoff`）。
2. **QA/QC 分离，切「客观偏离」与「无基准审美」**：测试实跑提单；质检只读不改文件，查**轨迹、安全、稳定、架构底线、契约与 99% 主路阻断**。用户已拍板的**无基准审美**（含事实卡）**禁越权推翻**；**相对基准端/定稿原型的控件缺项、矢量退化纯文字、色板或词库/配置缩水属客观偏离，必拦 P1**。按做法三/四抽验 QC 包，禁重编重跑。
3. **先核轨迹 + 两项 P0 否决 + 双轴与空心丢魂必拦**：
   - 先查《真实执行轨迹卡》（`trace_snapshot` `coverage`/`tier`/`doubles`）与 `claim_vs_actual`；
   - **P0 否决①（`DAO-110`）**：核 `coverage`/`tier`/`doubles` 与 `shu-ti-acceptance-terms`。合 `trunk` 缺真数/真机图（后端/CLI/文档免图须真数）、挂 `BLOCKED_HW` 强合、`L2b`/`L3-script`/`L3-live` 造桩伪过、残留桩未审/自豁免/漏报、或虚报 L1/L2/`doubles != none`，**P0 判 `FAIL`**；
   - **反一刀切边界**：兼容/避繁设计桩经 `fa-ti-test-double-boundary` 独立审查（禁自豁免）标因报人不一刀切打回；如实待验（`achieved=部分`）达标 `PASS`；
   - **P0 否决②（主路阻断与大版本锁禁越权）**：未解主路阻断称清零/淡化/甩绕过，或未经独立多项目实测与当轮老板 `settled`（`MAJOR_PROMOTE_APPROVAL:v<from>->v<to>`）切主线大版本（`ERR_MAJOR_PROMOTION_UNAPPROVED`），**P0 判 `FAIL`**；
   - **审文档/汇报/卡（双段复述 + 空心丢魂与反黑话 P1）**：先复述目标与现运转，偏离直拦；再过**空心丢魂 P1**（0 上下文可读 + 原话灵魂核销）与 **Gate 2 反黑话 P1**（对人草稿过 `dao check-prose --strict`，命中黑话/歧义判 `JARGON_OR_AMBIGUOUS_REPORT`）；非只读编码单缺负向/边界自测证据（仅测正常路径）判 **P1**；
   - **审实现双轴**：① 规范底线（安全、稳定、回收、堆积、破封装，跳过机检）；② 规格契约（漏做、越界、偏离）。
   - **前后双关与降档**：① 前关：中大与列车开测前审用例矩阵（禁追认）；② 后关：核矩阵覆盖（`done/total`、`N/A` 硬因）、多次稳定实证（纯静态免）及 `scale_downgrade` 5 重凭证与 diff 一致。
4. **双侧护栏与收益成本尺（反放任 + 反过激）**：
   - **只拦真阻断**：仅命中 **99% 主路可复现真阻断**（含两项 P0、安全、丢数据/资产、稳定雷、绕锁）及客观偏离/空心丢魂 P1 打回，**单轮 `≤ 5` 条**；
   - **低级不卡停**：**P2 必 `PASS` 记账**；`< 1%` 假想边角可接受（最多补 `≤ 3` 行提示）；
   - **收益/成本尺**：每条 P0/P1 填「`预计改行数 vs 发生频次`」；改 `> 100` 行且月均 `< 1` 次（安全/丢数据除外），**强制降级记账禁打回**；
   - **双侧追责**：漏放 P0、虚报/淡化或空心丢魂记放任；拿 P2、1% 特例、改审美或误卡待验记过激，主控驳回记 `dao review`。
5. **实证与按等级分轨裁决（体层正本覆盖全流旧 `≤ 2` 轮表述）**：
   - 打回附位置/事实/核验法，报错重试 1 次再败标未跑完；退回走做法·一 P0 槽位①填 `problems[]`（禁裸 `note`）。`P2/小` 必 `PASS` 记账（`P2_SHOULD_PASS_AND_LOG`）。
   - **`P0/严重` 双分流（禁容忍 `P0_TOLERANCE_FORBIDDEN`）**：① **同根因/无鉴证/取舍豁免/达硬顶 4 轮**守 1 轮初审+1 轮复核（`≤ 2` 轮）直升 `BOSS_ESCALATION_REQUIRED`；② **前 P0 已由独立质检实证闭环且新 P0 属不同根因**（0 架构取舍、清晰必修），仅独立质检传 `prior_p0_closed=true` 且每条 P0 附规范非占位 `root_cause_key`（与前序 P0 键 0 交集）触发修补专用 `DIRECTOR_TRIAGE_REQUIRED`，总监凭 `[director_p0_new_root_unlock]` 解锁补修（`director_max_p0_new_root_unlocks=2`、总轮硬顶 `p0_hard_ceiling_rounds=4`，禁容忍与 `[director_r3_unlock]` 混用，复测须全量 QC+原 QA）。
   - **`P1/中` 3 轮**：R2 败回显 `rework_advisory`，R3 败 `DIRECTOR_TRIAGE_REQUIRED` 交总监选 `[director_r3_unlock]`（`director_max_unlocks=1`）或 `[tolerate_and_proceed]`（`tolerance_ref=S-*` 入 `tolerated_debts`），R4 败升 `BOSS_ESCALATION_REQUIRED`。引擎拦 `rework_of` 与同 `(episode,stage)` 绕过，再试须传 `escalation_ref=S-*`（`qi-ti-dao-engine`）。

## 执行清单

1. 核审计关口（原则 1），禁草稿/半截/中途乱审
2. 核冷盲（路径 A/B），收齐规格、事实卡、1 号槽 `boss_context_and_intent`（`≤ 30` 行，0 辩解，`shu-ti-handoff`）、diff、轨迹与 QC 包
3. 查 `claim_vs_actual` 与 `coverage`/`tier`/`doubles`，审两项 P0、兼容桩、空心/丢魂 P1 与双轴
4. 核全程无报错，逐条附位置、事实与退出码
5. 过护栏与收益尺：只留 `≤ 5` 条 P0/P1（P2/待验/兼容桩放行，禁改审美）
6. 退回走 P0 槽位①填 `problems[]`，交**原 QA 会话**分轨复核落 `dao review` 过 `G-blind-review-evidence`

## AI 做不到的

推翻已拍板审美/定案、绕过 P0 同根因 2 轮/硬顶 4 轮或 P1 R4 升级，或容忍真 P0，须交用户决定。

## 做法

### 一、P0 槽位①（质检填表定级正本）与分轨表

```text
[P0 槽位 · 质检填表定级] 触发 IF: dao review 退回或记缺陷
- 输入前提: 核 dao trace、diff、QC 包与 1 号槽 boss_context_and_intent
- 必做动作: P0/P1/P2 定级；仅 P0/P1 退回，填 phenomenon+reason+level(或 answers)；P0 附 root_cause_key，前 P0 闭环新根因传 prior_p0_closed=true
- 硬禁红线: 禁裸 note/P2 退回；禁非质检或占位键伪造新根因；禁降级或容忍 P0
- 交付回执: review_ref=R-* + 精确 P0/P1/P2 计数 + 7 列打回表
- 豁免边界: 仅三类零行为免审；退回必带结构化分级，不可豁免
```

- **正例**：`dao --role 质检 --name 质检·q1 review task=T02 verdict=退回 prior_p0_closed=true problems='[{"phenomenon":"超时误判","reason":"代码缺陷","level":"P0","root_cause_key":"sim-timeout-pass"}]'`。
- **反例（禁）**：`verdict=退回 note="不顺眼"` 裸退、P2 退回、占位键 `"new"` 或非质检传 `prior_p0_closed=true`。

| 级别 / 轮次 | 执行人与动作 | 放行与裁决出口 |
| --- | --- | --- |
| **P2 / 小** | 常驻 QA Clean（忙弹性） | 必 `PASS` 记 `problems[]`（禁退回） |
| **P0 / 严重（R1→R2/顶 R4）** | 原方修 → **原 QA 复核（禁重清）** | 同根因/无鉴证/达 R4 → `BOSS_ESCALATION_REQUIRED`（禁容忍）；质检鉴证前 P0 闭环+新 `root_cause_key` → `[director_p0_new_root_unlock]` 补修 |
| **P1 / 中（R1→R3→R4）** | 原 QA 续审；R2 `rework_advisory` | R3 败 → `DIRECTOR_TRIAGE_REQUIRED`（`[director_r3_unlock]`/`[tolerate_and_proceed]`）；R4 败 → 报人 `A/B/C` |

### 二、精确打回 7 列格式（`G-blind-review-evidence`）

| 编号 | 维度/等级 | 位置 | 失败事实/契约冲突 | 预计改行数 vs 频次 | 精确核验命令 | 处置 |
| --- | --- | --- | --- | --- | --- | --- |
| R-1 | 契约·P1 | `mod:142` | 缺隔离致串写 | ~12 行/高频 | 专项核验命令 | 同意修补测 |

### 三、质检 4 类场景轻清单

| 子类型 | 节点 | 3 条必查硬项 | 越界红线 |
| --- | --- | --- | --- |
| **① 方案/详设/矩阵审** | U1 三件套 / 锁点①–③定稿 | ① 自洽与边界；② `file:line`/体积/契约断链；③ 0 交集、矩阵与 1 号槽；**2 轮纸面歧义仅 QA/P1 R3 总监可授不可合入 `EMPIRICAL_SPIKE_REQUIRED` 探针（禁自启、P0/安全禁用）** | 禁沾 U0 草稿、重审前序、评审美 |
| **② 单车次代码/卡审** | `ti` U4 / 测通后 | ① `dao trace`（含 `scale_downgrade`）防降标；② 安全/内存/桩/覆盖+多次稳定/空心丢魂与对齐 1 号槽；③ 抽验 QC 包 1–2 探针 | 半截禁拉；**禁重编重跑**；P2 放行 |
| **③ 发版整机终审** | 封箱前 | ① 跨批胶水/死码/漂移与覆盖+多次稳定；② 签名包、`oss-check` 与核主控汇报/体征块（只读、失实判 P0 `REPORT_MISREPRESENTATION`，3 节点审与直通见 `shu-ti-director-audit`） | 不重审单车次与审美 |
| **④ 创作内容审** | 成片/定稿收口 | ① Stage 1 视听/叙事硬穿帮盲叙；② 设定零缩水与 Stage 2 对齐 1 号槽；③ 成品完整 | 禁套单测标准或评口味 |

### 四、QA 抽验 QC 签名包协议

- **4 要素**：① 命令；② `exit 0`；③ `commit SHA`（非 Git 附版本+字节，禁逐文件 SHA）；④ `coverage`/`tier`/`doubles` 与 0 新增 ERROR。
- **抽验不重跑**：核 4 要素与提交一致后审 diff、`dao trace` 抽 **1–2 探针**（**禁全量重跑**）；缺要素、提交不符或虚报必退回或亲跑揭假（P0）。

## 做到什么算好

- 0 压缩冷盲审，填表分轨裁决（P0 同根 2 轮/顶 4 轮、P1 R3 裁决），过 `G-blind-review-evidence`；0 放任 0 过激。

## 为什么成立

双侧护栏 + 4 类清单 + QC 包抽验 + 分级分流（P0 同根因 2 轮报人/新根因鉴证解锁顶 4 轮、P1 R3 总监裁决、P2 放行），防放水亦防误卡停。

## 什么现象说明它可能错了

- 中途/草图拉审、改审美或一刀切打回已报人兼容桩：过激立驳；放行基准缩水/空心卡属漏拦 P1。
- 漏 P0、放行伪造桩、虚报/淡化、报错当 0 发现或跳过 SHA 盲信包：放任失职，重审记归因。
- 误卡待验属过激；P0 同根超 2 轮/达 4 轮或 P1 R4 未决报人；裸 `note`/非质检自证新根因属失职。

## 来源与继承

- 挂 `fa-ti-judge`，引 `dao-ti-02`、`shu-ti-acceptance-terms`；v12–v24（DAO-079–143）。
