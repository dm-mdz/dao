---
id: shu-ti-thinking-router
layer: 术
mode: 创新
title: 按需思考路由术：6 症候思想镜、双极端预判检与 4 件套可观测结果契约
parent: [fa-ti-revise]
uses: [dao-ti-02, shu-ti-meditate-replay]
use_when: 遇真实僵局（连败>=2轮）、dao self-audit 标红、同根因/trg:反复没照卡做复发>=2次、或拟新立全局硬门禁/实质道法规则时按需调用
not_when: 日常常规编码/视频/小说/运营/主题执行、scale=small、[tiny-hotfix]、change=措辞 错字优化（0B 常驻加载）
problem_types: ["靠计数器盲猜根因不看原始对话", "多告警乱打补丁抓不住主要矛盾", "规则在过拟合一刀切与无限切碎膨胀间摇摆", "只喊口号不绑可观测执行结果", "预判在三档臆测硬编码与一二档短视补丁间跑偏"]
preconditions:
  - 命中 4 类触发之一（真实僵局 / self-audit 标红 / >=2 次复发 / 新立全局硬规或道法改规）
  - 具备一手原始证据（task_id、sparrow_samples[]、原始对话记录或失败退出码）
  - 明确所属工作流与 config.toml [gate].modality_slots 枚举
lifecycle: 在用
version: 1
derived_from: dao 0.2.1 体层按需思考路由正本（DAO-191 / S1230-164449 / S1230-165533 / S1230-170055）
---
# shu-ti-thinking-router 按需思考路由术

> **0 B 首轮膨胀**：阳类（`mode: 创新`）按需元思考卡，**禁在常规任务默认加载或作阴类打卡清单**；仅命中 4 类触发时按症候单行拉取，必产可机检目标。

## 原则

1. **4 类触发与常规豁免**：仅在 ① **真实僵局**（连败 `≥2` 轮/空转震荡）；② **雷达标红**（`dao self-audit` `R1..R6`/`L7..L8` 附 `thinking_router_ptr: "shu-ti-thinking-router"`）；③ **复发 `≥2` 次**（同根因或 `trg:反复没照卡做`）；④ **立新硬规/改道法**（`anti_overfit_advisory`）启用。日常业务、`scale=small`、`[tiny-hotfix]`、`change=措辞` 100% 豁免。
2. **一手样本先行**：禁凭计数器盲猜；按 `sparrow_samples[]` 抽读 `≤3` 条 `dao trace` 与宿主原始对话历史（见 `shi-ti-harness-botflow`），单选 1 行症候镜（`#row1..#row6`）。
3. **强制 4 件套结果契约（`HOLLOW_SLOGAN_REJECTED`）**：必输出 `≤12` 行/`≤800 B` `[THINKING_ROUTER_OUTCOME]`，`observable_outcome_target` 填齐 `{metric, baseline, target, verify_cmd}`；缺任一项或填不可度量空话判 `HOLLOW_SLOGAN_REJECTED` 退回。
4. **双战线与三档预判（`S1230-170055`）**：对照 `bias_balance.diagnosis`（`BALANCED | RIGHT_DRIFT_DOMINANT | LEFT_OVERFIT_DOMINANT | DUAL_TENSION`）与 `dao-ti-02` 三档预判律，同步左检（禁三档 0 样本硬编码）与右检（禁一/二档短视补丁）。
5. **渐进少人介入**：自查、读麻雀样本、选镜、可逆收敛修复与隔离试点由 AI 自治并按次期 `verify_cmd` 核销；仅新 `道`/`法` 公共规、强阻断门禁、跨主版本升级、不可逆操作、连换 `≥2` 班卡死与换模交人拍板。

## 执行清单

1. 核是否命中 4 类触发（常规单直接退出）
2. 抽读 `≤3` 条 `sparrow_samples[]` 轨迹与原始对话，锁定一手根因
3. 查做法·一 6 行表仅拉最匹配 1 行（新困境走 `#row6`）
4. 填齐 4 件套 `[THINKING_ROUTER_OUTCOME]`（含双极端预判检与 `{metric, baseline, target, verify_cmd}`）
5. 执行最小可逆试点并在下窗口跑 `verify_cmd` 核销收敛

## AI 做不到的

拍板新公共 `道`/`法` 规则或强阻断门禁、批跨主版本升级、不可逆外操作、连换 `≥2` 班卡死与换模，须报用户。

## 做法

### 一、6 行症候 → 按需思想镜速查表（单行拉取 `#row1..#row6`）

| 锚点 | 现场症候 | 思想镜（《毛选》/ 第一性原理） | AI 必答唯一逼问 |
| :-: | :--- | :--- | :--- |
| **`#row1`** | 计数尖峰/盲猜（`R1..R6`、`L7`、`100% N/A`） | 《反对本本主义》没有调查没有发言权 + 解剖麻雀 | 亲读了哪 `≤3` 条 `sparrow_samples[]` 原始对话与 `dao trace`？哪跳上游回合引发？ |
| **`#row2`** | 多告警乱修（同时 `≥3` 处问题） | 《矛盾论》抓主要矛盾与主要方面 | 按 `严重度×频次` 哪 1 个头号矛盾爆炸半径最大？哪些次要项明确延后？ |
| **`#row3`** | 一刀切误伤或无限细分膨胀（`L8`/条目炸裂） | 《矛盾论》共性与个性的统一 | 跨流唯一粗颗粒不变式（共性）是什么？按本流 `≤5` `modality_slots`（个性）如何适配？ |
| **`#row4`** | 硬拦 vs 放行争执（阴阳摩擦） | 《正确处理人民内部矛盾》区分两类矛盾 | 属一类底线红线（造假/未批升主线/松无误门禁/泄密→P0 硬拦）还是二类方法取舍（软引导+试点，禁阴锁阳）？ |
| **`#row5`** | 左右摇摆或预判边界（`DUAL_TENSION`/连败/立规） | 《实践论》两条战线纠偏 + 《领导方法》试点 + `S1230-170055` **三档与双极端预判检** | 左检：是否对 0 样本三档细节写死硬规则？右检：是否对一档骨架或二档槽位打短视补丁？最小试点过 3 类真例？ |
| **`#row6`** | `#row1..#row5` 未覆盖新困境 | **开放逃生口（未见新困境 → 按需自研新镜）** | 命名新矛盾、选匹配思想并绑 4 件套；**满 `≥2` 次实证复发前不固化为静态规则**。 |

### 二、强制 4 件套结果契约（缺项判 `HOLLOW_SLOGAN_REJECTED`）

```yaml
[THINKING_ROUTER_OUTCOME]
1. raw_evidence: "<task_id / sparrow_samples[] ts / 原始对话摘录 / file:line / exit>"
2. thinking_lens_applied: "<#row1..#row5|novel:<镜>> -> <1-2 句基于证据的因果定位>"
3. minimal_pilot_action: "<最小可逆动作 + 范围 + 档位(1/2/3) + 双极端检 + 延后项>"
4. observable_outcome_target:
     metric: "<可机检指标，如 R1_finish_refusals_168h | 100pct_na_count>"
     baseline: "<当前实测基线，如 19/168h | 17>"
     target: "<验收阈值，如 <=3/168h | 0>"
     verify_cmd: "<复验命令，如 dao self-audit --flow code-flow --json>"
```

- **正例**：`#row1` 抽读 3 条 `sparrow_samples[]` 确认 `docs_rules` 误选 `shu-code-dm-foundation` 致 4 条 `100% N/A` → 二档绑 `modality_slot: backend_cli` → `target: 100pct_na_count 17->0`，`verify_cmd: dao report kind=卡库体检 --json`。
- **反例（`HOLLOW_SLOGAN_REJECTED`）**：只写「运用矛盾论提升质量」，无 `sparrow_samples[]`、无 `baseline/target` 与 `verify_cmd`。

## 做到什么算好

- 常规单 0 加载；触发调用 100% 附原始样本、过双极端预判检并绑 4 字段目标，0 例 `HOLLOW_SLOGAN_REJECTED`。

## 为什么成立

按需症候表配可机检结果契约，既零污染日常上下文，又防思想沦为空口号。

## 什么现象说明它可能错了

- 日常小单被迫填表：违原则 1，回归豁免；产出缺 `metric/baseline/target/verify_cmd`：判 `HOLLOW_SLOGAN_REJECTED` 重做。

## 来源与继承

- 挂 `fa-ti-revise`，联 `dao-ti-02`、`shu-ti-meditate-replay`；全流体层单正本，0 跨流复制。
