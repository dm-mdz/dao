---
id: fa-ti-flow-bootstrap
layer: 法
title: 新领域开流法：权威调研、全目取神、新势三区、3×3 继承与种子卡闭环
parent: [dao-ti-01]
uses: [dao-ti-03, fa-ti-build, fa-ti-orchestrate, shu-ti-wave-foreman, qi-ti-dao-engine]
gates: [G-research-digest, G-source-verified]
use_when: 全新专业领域在 yong/ 尚无匹配业务流，需完成权威一手调研、搭建新势层骨架与最小种子卡集时
not_when: yong/ 已有匹配流仅需补卡或修规（走 fa-ti-build / fa-ti-revise）；一次性问答无需沉淀流程时
problem_types: ["凭记忆硬编流程", "摘要假调研或凭简介弃仓", "未全目深挖冒充终极版", "漏画时序图与岗位书", "体用不分污染体层", "堆空壳卡久拖或跳门禁"]
preconditions:
  - 已与用户对齐新领域目标、产出形态与底线
  - 已扫描 yong/ 确认无现成可复用的业务流
  - 具备查阅权威一手资料的条件，且框架已解锁允许执行 dao init-flow
lifecycle: 在用
version: 10
derived_from: fa-ti-flow-bootstrap v8；v9（DAO-073）去复读降压至 ~74% 守 <85%，同步 G-research-digest 磁盘非空校验，硬核 0 蒸发；v10（DAO-149/S1228-211256）开局接入补齐 AGENTS.md 三栏 AI 融合整理
---
# fa-ti-flow-bootstrap 新领域业务流冷启动与开流法

## 原则

1. **开流核心是搭好「势」**：画清领域流水线（分清「想/做」与关键锁点）、四维岗位边界（继承 `shi-ti-base-roles`）及 L0 公共默认包，而非建空目录。
2. **三梯队一手调研 + 全目取神硬闸门（先晒《调研来源与取舍单》，再写种子卡）**：禁凭记忆硬编或拿摘要充数。必在非开源隔离区 **`yong/<flow>/lib/bootstrap-research.md`** 落盘调研台账，写清一梯队（权威标准/官方文档/顶尖公开方案）、二梯队（教材/成熟开源/一线复盘）、三梯队（社区交叉印证）的精确锚点、**证据身份（`实读原文 / 二级摘要 / [未核实]`）**、领域关键维度覆盖及取舍表：
   - **全目覆盖率**：重磅外部参考仓必先列全目录树（含 `references/`、`designs/`、`scripts/`）并报已读覆盖率（`已读/总文件`）；
   - **弃仓器/神分离**：拟舍弃/降级的仓严禁凭 1 句简介判死刑，必实读正文并把「装不装工具（器）」与「借不借机制（法/术）」分开裁决；
   - 交账由 `gates: [G-research-digest, G-source-verified]` 硬拦（`G-research-digest` 引擎硬验磁盘文件存在且非空）。
3. **统一新势层与 3×3 继承（告别旧 `agent/bot/common`）**：
   - 资产 100% 落 `yong/<flow>/`，严禁写脏 `ti/`；命名 `<layer>-<flow>-<slug>`；
   - `shi/{public,protected,private}/` 只认 **`workflow/`（含 `workflow/roles/`）、`pack/`、`tmp/`**（`tmp/` 仅 `protected/private`，禁根目录散卡）；
   - **3×3 继承**：纵轴 `L2 → L1 → L0` 最多 2 跳（`shi/public/pack/shi-<flow>-pack-default.md` 为 L0 默认包，严禁 L3），横轴 `private → protected → public`；
   - **三段图文 + 势库解耦**：正式势卡按 **① 时序图（带体层独立泳道）→ ② 流程图 → ③ 大白话** 排版；阴类写死精确卡号，阳类写稳定入口道卡 + 目的锚点。
4. **必调 `dao init-flow` 一键建骨架**：解锁框架后原子生成三档、`lib/`、`config.toml`、`SKILL.md` 与 `README.md`，严禁手搓。
5. **最小种子卡（6–10 张）+ `v1/v2` 边界 + 1 轮 `A/B/C` + 3 道硬验收**：过调研闸先建 6–10 张卡，明标 `v1 种子骨架` / `v2 得神版`（未全目深挖诚实标 `v1 骨架`，不冒充终极版；全目取神并过实战升 `v2 得神版`）；压 1 轮 `A/B/C` 拍板，过 3 道验收即入实战。
6. **开局接入 `AGENTS.md` 三栏 AI 融合整理（`S1228-211256`）**：首次在新仓/本机接入 `dao` 只要目标已有块外非空用户规则——**无论 `scripts/install.{ps1,sh}` 是否输出 `[ACTION_REQUIRED: AGENTS_RECONCILE]`（如既有未纳管用户规则 `updated=0` 不触发安装横幅）**——AI 都须**主动独立**逐条审阅块内外规则（严禁静默删用户规则或机械追加致大脑割裂），输出三栏对照表（`明确重复 / 冲突或拿不准 / 用户独有保留`）呈用户确认，经拍板后更新块外并跑 `dao inject-agents --sync-hosts` 同步全部宿主正本。

## 执行清单

1. 扫 `$DAO_ROOT/yong/` 确认无匹配流，对齐目标、产出与底线
2. 确认框架解锁，跑 `dao init-flow` 建骨架（见做法·一）
3. 按原则 2 完三梯队调研，落 `yong/<flow>/lib/bootstrap-research.md` 并晒《调研来源与取舍单》
4. 继承 `shi-ti-base-roles` 写总流程势、四维岗位势与 L0 默认包（三段图文）
5. 起草 6–10 张种子卡（定级 `v1/v2`，守做法·二），压 1 轮 `A/B/C` 拍板
6. 过 3 道硬验收：`dao --flow <flow> check`、`dao oss-check` 与模拟闭环（见做法·一）
7. 开局接入只要存在块外非空用户规则（无论是否触发 `[ACTION_REQUIRED: AGENTS_RECONCILE]`，含未纳管既有规则 `updated=0`），AI 均须主动独立按原则 6 出三栏融合对照表（`明确重复 / 冲突或拿不准 / 用户独有保留`）请用户确认，更新块外后跑 `dao inject-agents --sync-hosts`（`S1228-211256`）
8. 全绿即入实战，靠真实轨迹对账长卡演进

## AI 做不到的

解锁框架、核认《调研来源与取舍单》（含弃仓器/神与 `v1/v2` 定级）、拍板底线与 1 轮 `A/B/C` 种子卡清单、定公/私边界及真实验收，须用户拍板。

## 做法

### 一、标准建流与 3 道硬验收命令

```bash
# 1. 一键建三档骨架（含 lib/ 与 workflow/roles、pack、tmp）
dao --root "$DAO_ROOT" init-flow <flow> --title "<领域中文名>" --roles "<设计岗>,<执行岗>,测试,质检"
# 2. 门禁 1 & 2：卡库、目录、Mermaid 卡号与开源体检（0 错 0 悬空 0 发现）
dao --root "$DAO_ROOT" --flow <flow> check
dao --root "$DAO_ROOT" oss-check
# 3. 门禁 3：模拟闭环（start-task → select-chain → finish 附双门禁证据 → 独立 review）
```

### 二、最小种子卡配比与质量门槛

- **配比（6–10 张）**：道 `1–2`、法 `2–3`、术 `1–2`、器 `0–1`、势 `2–3`（`workflow/` 总流程 + `workflow/roles/` 岗位总纲 + L0 公共默认包）。
- **单卡硬门槛**：`preconditions` 2–6 条、`## 执行清单` 3–8 条、`<layer>-<flow>-<slug>`、守 `ti/config.toml` 按层体积（4 层级联 `≤ 48 KB`）、8 节齐全，势卡顶部配时序图与流程图。

## 做到什么算好

- `yong/<flow>/lib/bootstrap-research.md` 磁盘非空落盘并晒《调研来源与取舍单》，过 `G-research-digest` / `G-source-verified`。
- 100% 守 `workflow/roles / pack / tmp` 与 3×3 继承，`ti/` 零污染，`lib/` 零外泄。
- 6–10 张种子卡诚实定级 `v1/v2`，1 轮 `A/B/C` 且 3 道验收全绿后入实战。

## 为什么成立

浅扫或凭 1 句简介弃仓会丢真机制，未深挖冒充终极版又误导演进；全目覆盖、弃仓器/神分离、磁盘硬验与最小种子卡闭环兼顾学透与快进实战。

## 什么现象说明它可能错了

- 缺 `bootstrap-research.md`、摘要充数或凭简介弃仓未分器/神：立打回补实读。
- 建旧 `common/bot/agent`、散卡、L3 包或悬空 Mermaid 卡号：违 `dao-ti-03`，立归位修正。
- 未深挖冒充终极版或贪大久拖不进实战：标回 `v1 骨架` 并收口 6–10 张进实战。

## 来源与继承

- 挂 `dao-ti-01` 下，引用 `dao-ti-03`、`fa-ti-build`、`fa-ti-orchestrate`、`shu-ti-wave-foreman`、`qi-ti-dao-engine`。
- v7（`dao 0.2.1`）定新势三区与 3×3 继承；v8（`DAO-071`）补全目覆盖率、弃仓器/神分离与 `v1/v2` 边界；v9（`DAO-073`）去复读降压并同步 `G-research-digest` 磁盘校验。
