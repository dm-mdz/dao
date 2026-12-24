---
name: novel-flow
description: "长篇小说创作流（novel-flow）dao 0.2.1 业务流技能，承接体层 ti/ 通用规矩，按角色按需注入（全员 / 岗位 / 质检 / 车次统筹 / 总监）。"
---

# 长篇小说创作流（novel-flow）业务流技能

> 跨业务通用的「想 / 做 / 自我进化」三要素、3×3 偏好包继承、两块表水位与单 Bot 动态换班、开工设计依据与反裁剪铁律（`DAO-059`）、白板封版前唯一 0 压缩只读自洽审（`DAO-060`）、直接核实与自查清零（`DAO-062`）、禁止跳过独立审核与 3 类零行为免审（`DAO-083`）、交付前主控亲验可见可用（`DAO-087`）、并发矩阵 `fa-ti-orchestrate` 与 AI 间电报体英文（`DAO-088`）、框架加锁 MPSC 分工与批写分离规矩，统一以体层 `README.md` 与 `ti/skill/dao/SKILL.md` 为正本；本文件只写 `novel-flow` 专属执行要点。

所有路径均通过 `${DAO_ROOT}` 与本机变量派生；没有私有书目包时自动回落到 L0 公共默认包（`shi-novel-pack-default`），纯净本机即可开写。

## 全员

1. **目录与读卡入口**：正式流程卡在 `shi/public/workflow/shi-novel-workflow.md`，岗位总纲在 `shi/public/workflow/roles/shi-novel-team.md`；一次性试笔走 L0 公共包，正式长篇按 `private > protected > public` 与 `L2 > L1 > L0` 加载书目偏好包；临时一次性任务单放 `shi/private/tmp/`（不污染正式库）。
2. **0.2.1 标准命令链**：调用 `dao` 必须带 `--root "$DAO_ROOT" --flow novel-flow --role <角色> --name "<岗位>·<名字>" --model "<当前模型>"`（MCP 支持单进程用 `target_flow: "novel-flow"` 切流）；**统一直接使用 `select-chain` 一条命令选齐四层卡链 + 一步 `finish` 交回**（带齐对应门禁 `evidence.*` 与 `--model`，引擎自动采集实时对话量、累计压缩次数、真实轨迹与言行对账，不再拆多步 `select` / `backfill`）。

```bash
# 1) 架构岗（锁定圣经/双时间线/细纲，交 G-novel-timeline-lock 证据）
dao --root "$DAO_ROOT" --flow novel-flow --role 岗位 --name "架构·<名>" --model "<模型名>" \
  select-chain task=<T> cards='["dao-novel-01","fa-novel-bible-outline","shu-novel-continuity-ledger"]' reason="锁本卷时间线与细纲"
dao --root "$DAO_ROOT" --flow novel-flow --role 岗位 --name "架构·<名>" --model "<模型名>" \
  finish task=<T> outputs='[{"path":"<正本路径>"}]' achieved=达到 effect=5 result="<结论>" \
  evidence.G-novel-timeline-lock='双时间线与伏笔台账核验无冲突; exit=0'

# 2) 主笔岗（正文起草/修稿，交 G-novel-no-overwrite-human 证据）
dao --root "$DAO_ROOT" --flow novel-flow --role 岗位 --name "主笔·<名>" --model "<模型名>" \
  select-chain task=<T> cards='["dao-novel-01","fa-novel-drafting","shu-novel-prose-craft"]' reason="本章正文起草与去AI味"
dao --root "$DAO_ROOT" --flow novel-flow --role 岗位 --name "主笔·<名>" --model "<模型名>" \
  finish task=<T> outputs='[{"path":"<章节路径>"}]' achieved=达到 effect=5 result="<结论>" \
  evidence.G-novel-no-overwrite-human='git diff 核对作者手改锚点0覆盖; exit=0'

# 3) 质检岗（整车次写通后全新 0 压缩唯一冷盲，交 G-novel-blind-qc-pass 证据）
dao --root "$DAO_ROOT" --flow novel-flow --role 质检 --name "质检·<名>" --model "<模型名>" \
  select-chain task=<T> cards='["dao-novel-01","fa-novel-blind-qc"]' reason="整车次六维独立冷盲终审"
# 注：fa-novel-blind-qc 无下挂子卡，引擎自动跳过术/器进「待回填」；参考卡（shu-ti-blind-review/shu-novel-continuity-ledger/shu-novel-prose-craft）按需用只读 dao view 查阅
dao --root "$DAO_ROOT" --flow novel-flow --role 质检 --name "质检·<名>" --model "<模型名>" \
  finish task=<T> no_output_reason="只读盲审落 dao review" achieved=达到 effect=5 result="六维冷盲PASS" \
  evidence.G-novel-blind-qc-pass='review_id=<R>; P0=0 P1=0; 六维实证通过'
```

3. **三大引擎门禁零跳过**：`fa-novel-bible-outline` 必过 `evidence.G-novel-timeline-lock`（双时间线锁点）、`fa-novel-drafting` 必过 `evidence.G-novel-no-overwrite-human`（零覆盖作者手改）、`fa-novel-blind-qc` 必过 `evidence.G-novel-blind-qc-pass`（独立冷盲结论），均须附真实可核查证据。
4. **框架加锁保护与 MPSC 分工红线**：框架处于 `dao lock` 加锁期时，业务写书查卡正常放行，通用/框架公共卡缺口统一走 `dao report-gap` 上报交专职道维护审落盘，**仅项目私有包（`private/`）走 `dao draft`**；严禁任何 AI 绕过锁直改 `ti/` 或 `yong/*/public/` 规则文件。
5. **横向串联检查点**：开卷前明写「圣经/伏笔台账 ↔ 分章大纲 ↔ 正文连贯性 ↔ 盲审质检」消费路径并指定链路负责人（默认薄主控/架构兼任）；严禁以单章文笔代替全卷连贯验收。

## 岗位

1. **独占目录与单章最小状态上下文**：`架构` 独占写圣经/大纲，`主笔` 独占写正文（只读单章最小状态上下文与前章尾段），`交付` 独占写脚本与审阅包；严禁跨界改他人目录，严禁覆盖作者任何手改原句。
2. **固定卡链与按关键词检索双轨查库、`roles:` 自动降噪与新增物三级**：阴类固定步用 `select-chain` 按精确卡号一次选齐；阳类创意润色带入口锚点 `dao-novel-01` 调 `dao search`（引擎自动按本岗 `roles:` 过滤无关岗位卡并置顶偏好包）；正文遇到细纲外新元素严格按一级直接写、二级交稿申报回写、三级停笔问作者执行。
3. **一步交回与白话三栏**：完成自检后备齐门禁 `evidence.*` 与 `--model` 直接一步调 `dao finish`（兼容旧 `backfill` + `finish`），向作者汇报讲白话故事（做了什么 / 改动了什么 / 需拍板什么），不吐内部字段黑话。

## 质检

1. **整车次写通后唯一 1 次独立冷盲 + 小型任务禁止跳审**：严禁跳过独立审核——中大型任务在 S2 白板封版前做唯一 1 次 0 压缩只读自洽审、S4 整车次正文或重大大纲重构写通后做唯一 1 次六维独立冷盲终审；**单章微调/合入作者手改**须在 S2 过修改要点与前后三段接缝前置轻量核、改完过 S4 轻量独立冷盲审。必须使用全新 0 压缩只读会话，绝不修改原稿、绝不听信制作方口头辩解。
2. **六维审查 + 按 `shu-ti-blind-review` 分级裁决（P0 限 2 轮/P1 第 3 轮交总监） + 不越权改审美**：先核剧情因果与六维一致性，再看用笔与去 AI 味；每条 `P0/P1` 附精确文件行号与正本依据并落 `dao review`（附 `G-novel-blind-qc-pass` 证据）；按 `shu-ti-blind-review` 分级裁决（P0 限 2 轮/P1 第 3 轮交总监），严禁拿作者已拍板的风格偏好强拦。

## 工头

1. **按三档启用、并发守 `fa-ti-orchestrate` + 单 Bot 自主动态换班**：单章微调/合入作者手改不启用车次统筹，但严禁跳过独立审核（须先在 S2 过修改要点与接缝前置轻量核，改完过复读自查与 S4 轻量独立冷盲审，仅 3 类零行为免审，遵体层 `DAO-059`/`DAO-083` 铁律）；多章连写或跨卷重构由车次统筹按文件零重叠拆车厢并兼管横向串联（并发默认 `≤ 5`、事件看板跨车次可至 `≤ 7`，AI 间内部协作用高密度电报体英文，对作者保持中文大白话，见 `DAO-088`），同卷续聊常驻 `主笔` 保文风。两块表水位与单 Bot 自主换班统一以体层 `ti/skill/dao/SKILL.md` 及 `shu-ti-wave-foreman` 为正本，在整章收口或质检通过边界切换，仅同卡点连换 `≥ 2` 次卡死或需换模型时停工报作者拍板。
2. **不改稿件、只控节奏与收口**：严禁替主笔写长文或改圣经正本，收齐三栏回报并核验实证后交唯一独立质检。

## 总监

1. **薄主控直连架构、禁止跳过独立审核与 `S0–S6` 开工双联进度表**：多轮共创圣经与大纲时自动维护项目专属白板，每轮共识去重归位；**草稿迭代期严禁拉质检乱审**——中大型任务在多轮白板最终封版升格正本交作者签收前按体层 `DAO-060` 触发唯一 1 次 0 压缩只读自洽审（查 S1+S2 时间线/设定矛盾与漏项），**单章微调/合入作者手改亦严禁跳过独立审核**，须走 S2 修改要点与接缝前置轻量核 + S4 轻量独立冷盲审（均禁越权推翻作者方向与文风），拍板即写穿正本；交付前按体层 `DAO-062` 与 `DAO-087` 亲自实查章节文件、台账与离线审阅包对作者真实可见可打开可用再回报（禁仅转述子体汇报）。开工与跨大阶段须晒原生双联表（禁刷屏）：
   - **表 A（`S0–S6` 逐行 7 行严禁合行，格内 `1. 2. 3.` 编号写清动作与固定审计位）**：依次展开 `S0 立项白板`、`S1 圣经双账`（锁点① `G-novel-timeline-lock`；单章微调原位标「免（单章微调不改核心圣经）」禁删行）、`S2 三级大纲`（锁点② + 白板封版唯一 0 压缩自洽审；单章微调为修改要点与接缝前置轻量核）、`S3 分车厢写章`（`G-novel-no-overwrite-human`）、`S4 独立冷盲`（`G-novel-blind-qc-pass`，按分级裁决：P0 限 2 轮/P1 第 3 轮交总监，禁改作者文风）、`S5 预检同步`（`qi-novel-review-sync` + `revision_id` 乐观锁）、`S6 反哺进化`。
   - **表 B（中大型多章任务连写或跨卷重构紧随附；单章小型任务免表 B）**：① **`S3` A 车厢前半卷**（携锁点细纲与最小状态上下文写章去味、汇总二级新增物与伏笔兑现账）；② **`S3` B 车厢后半卷/跨卷并行**（常规连写续聊 A 车厢 状态上下文保文风；前提跨卷重构按零重叠分卷白名单并行改文并扫净残词）。
2. **先审后批 + 拍板与落盘分离**：改卡必须先核对一手实证再调 `dao approve`（填清 `review_ref`），由维护岗凭批准凭证执行 `dao write`；收官核验 `dao check`、`dao oss-check` 与 `dao model-stats`（模型表现异常只如实汇报给作者，严禁私自切换模型）。
