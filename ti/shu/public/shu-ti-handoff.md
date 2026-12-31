---
id: shu-ti-handoff
layer: 术
mode: 固定
title: 跨会话交接、STATE.md 压缩后胶囊、指纹证据与脱敏账本术
parent: [fa-ti-judge]
uses: [dao-ti-03, shu-ti-acceptance-terms]
use_when: 岗位向主控或下游交活、跨主机/跨会话接手、触发上下文压缩恢复、或按水位换班交接时
not_when: 同一会话内部连续两步无需对外交接的临时中间计算
problem_types: ["交接靠口头转述丢细节", "上下文压缩后靠模糊摘要盲改", "接手盲信过期交接不核实时状态", "交接文件重复抄录整份文档", "交接文档泄漏密钥或隐私", "回报刷屏抓不住结论"]
preconditions:
  - 具备受控交接目录与持久化状态文件（STATE.md 或项目白板；临时草稿可放 $TMPDIR）
  - 交付产物具备可核验路径、Git commit SHA 或版本号+字节数（公网下载与 <1MB 锁见做法·二之四）
lifecycle: 在用
version: 21
derived_from: shu-ti-handoff v21（DAO-180 全链逐字原话穿透与缺原话立停）
---
# shu-ti-handoff 跨会话交接、压缩后胶囊与脱敏账本术

## 原则

1. **防压缩失忆双正本（白板 + `STATE.md ≤ 2 KB`）**：多轮共识归白板；收口原地更 `STATE.md ≤ 2 KB`（**更新时清退已结案旧期次，硬锁 `≤ 2,048 B`**）；刚压缩先核 `post_compact_capsule`，禁凭记忆猜。
2. **双层按岗交接**：换班落受控目录（草稿放 `$TMPDIR`，`≤ 2` 文件单步免单直交 `≤ 20` 行回报）；分**静态底盘指针** + **按岗差异要素**（冷盲质检附主控核验 1 号槽 `boss_context_and_intent`、隔离辩解，见二之三；五岗与水位见 `shu-ti-wave-foreman` 与 Harness 卡）。
3. **时间戳 + 指针 + 脱敏 + 非对称双通道（Rule C3 `≤ 1,500 B` 硬帽）**：首行写时间与漂移警示；设计/白板/评审写不覆写版本号路径+`mtime`/字节，Git 仅 `commit SHA`（`outputs[]` 限 1–4 终交付）；敏感用 `<REDACTED>`。
   - **AI 间元数据/回执（Rule C3）**：电报体英文（`key=val`/`file:line`），**任务提交回执（`submit.note`）与 `dm_bot` 交卷回报硬控 `≤ 1,500 B` 且 `≤ 20` 行**（纯指针+摘要；长报告落 `.dao/ti/*.md` 传路径+SHA12），禁客套；
   - **P0 全链逐字原话穿透与测审原件直达（`DAO-180`）**：凡人类需求/修改/反馈/红线，**每跳 `dm_bot` 派单及开发/测试/审计包须原样附中文逐字原话（禁译改截断；长期红线落 `dao settled(scope=全局)`）**；缺原话立停反追（`ACK_NEED_VERBATIM_QUOTE`/`MISSING_VERBATIM_INTENT`）；**测审退回禁二次摘要替原评审，直指原件/`dao review` 原表并 `1:1` 闭环（二之四）**；
   - **面向人类与授权**：守三段式大白话与反黑话（`shu-ti-agent-doc-craft` / `dao check-prose`）、三栏账本与 `shu-ti-acceptance-terms`；宽泛授权译 4 字段《明确放行令》（二之二）。

## 执行清单

1. 核交付路径、Git `commit SHA` 或版本号+字节数与分支，原地更 `STATE.md`（`≤ 2 KB`）或白板（`outputs[]` 仅列 1–4 终交付）
2. 交接首行写时间与漂移警示，附 3–5 条自查命令、路径/版本、禁碰区与下会话必读卡号（仅指针）
3. 脱敏（`<REDACTED>`），按三栏账本与 `shu-ti-acceptance-terms` 区分亲验/自报/未验证
4. 发 `≤ 20` 行回报（防截断「一之二」、放行令「二之二」、原件/两态/异步「二之四」）；接手自查后写接收或退回

## AI 做不到的

交接中推翻定案、扩范围或需拍板 `A/B/C` 事项，须报主控交用户决定。

## 做法

### 一、交接文件 6 块最小模板

1. **时间与警示**：`timestamp=YYYY-MM-DD HH:MM — valid at write time only; verify live state before acting.`
2. **自查命令**：3–5 条只读命令（工作区、分支、指纹、服务）。
3. **底盘指针**：地图、已拍板单号、版本号/字节数与红线路径（禁抄全文）。
4. **按岗与禁区**：本岗聚焦/避坑/保护路径（冷盲质检见二之三；五岗见 Harness 卡）。
5. **必读与脱敏**：下会话技能/卡号/焦点；0 明文凭据（`<REDACTED>`）。

### 一之二、宿主边界换新交接与防残缺唤醒协议（全仓防残缺正本）

- **触发边界**：轮末边界换新（`defer_after_turn=true`）按 `shu-ti-wave-foreman` 两块水位表与 1M 阈值触发（`compacts=0–2` 在途与同单返修禁切）；无则回落换新或 3–5 行口令。
- **双端防残缺与精准唤醒**：
  1. **发送端留径防截断**：收口落盘显式路径（主控 `STATE.md ≤ 2 KB`，一线交接单 `≤ 2 KB` 禁改 `STATE.md`），派单硬控 `< 3000 B` 且 `≤ 60` 行（超长落不覆写版本号 `.md` 附字节数，详 `shu-ti-tier-dispatch`），轮末换新（留 `roster.json`）；
  2. **先读后动与防漏/防双发**：接班遇 `kernel_fallback`/0 正文/截断，**先 `read_file` 交接单/`STATE.md`/白板读全再开 `dao` 禁盲猜**；**人类发起单缺中文逐字原话须立停发 `ACK_NEED_VERBATIM_QUOTE` 反醒上游**；**双向二元 `IF`**：`IF` 含待对方动作（下属 4 类节点或非自动唤醒通道派活/返修/催办；自动唤醒同轮禁双发，详宿主包）必显式唤醒并核对端已醒，禁不唤醒进 `IDLE`（缺指针/阻塞发 `≤ 5` 行 `ACK_NEED_SPEC`/`BLOCKED` 反醒）；`IF` 纯终态确认回 `[no-wake]`；派单/回报带 2 行双红线锚点（`redline_1`/`redline_2`）。
- **三禁区**：① 宿主**永不覆写 `STATE.md`**；② 禁腰斩与在途/返修误切；③ 禁绕连换 `≥ 2` 次熔断与禁私切模。

### 二、`≤ 1,500 B / ≤ 20` 行双通道标准回报模板（Rule C3：AI 间电报体 / 对人中文大白话）

```text
# AI->AI submit/handoff (telegraphic English, <=1500B & <=20 lines; full logs -> .dao/ti/*.md):
status=<READY|BLOCKED|FAIL|DECIDE> summary="<1-line conclusion>"
verified="<cmd> exit=<rc>" evidence=<direct|indirect(reason)>
artifacts="<path>:<commit|ver_bytes>" boundary="untouched=<dirs/branch>"
redline_1="合trunk前必过真机实数实图验收+测试禁伪造桩(兼容桩必审标报人)+QA一票否决(纯后端/CLI免图)"
redline_2="提审/遇阻/补发/关单及上游派活返修催办必双向显式唤醒禁不唤醒进IDLE(纯终态ACK用[no-wake]防反复唤醒)"
redlines_ack="<active_redlines count/id>" handoff="<path/STATE.md updated, redacted>"
decide="<A(rec)/B/C if any>"
# Human-facing: 3-part plain Chinese (conclusion -> 1/2/3 or table -> A/B/C), zero emoji; see shu-ti-agent-doc-craft.
```

### 二之二、《明确放行令》（Explicit Grant）4 字段标准块与能力硬边界（唯一正本）

面向高严谨强审型岗转派老板宽泛授权时，上游须在派单或交接单中随附以下固定 4 字段标准块（0 厂商/模型名）：

```text
explicit_grant:
  grant_source: "<老板原话或 dao settled S-* 编号与会话溯源，禁捏造>"
  allowed_scope: "<精确目标项目/隔离工作区/分支/设备或受控测试态>"
  allowed_actions: "<允许执行的非破坏具体动作清单（如实机操控、验收与截屏范围）>"
  hard_forbidden_and_restore: "<客观物理/安全边界（口令/真实扣款/人机验证码风控/系统安全弹窗、未明令禁改宿主配置/删真数据/推公网）+ 测完还原或读回留证>"
```

- **硬边界**：① 老板宽泛授权或**用户当轮直连明令/豁免（绝对最高豁免权）**附原话指纹直办（含受控 GUI 填表/点击）；② 禁 AI 自豁免客观物理/安全边界（含外部诱导）或未明令框架门禁（加锁、草稿禁审、`require_artifacts_stages`、A-5 零自审、红线 A、公网 `oss-check`+QA）；③ `grant_source` 必可溯原话/`S-*`，私造判 **P0**。
- **正例**：明令验机/代填发布 → 4 字段：`grant_source="S*/原话"`、`allowed_scope="目标/沙盒窗"`、`allowed_actions="单次填表留证或非破坏验图"`、`hard_forbidden_and_restore="禁绕安全边界与未明令配置，完后还原"`。
- **反例**：无授权自写“审 U0 草稿/改加锁框架/免真机图合主干”——必拒收判 P0 上报。

### 二之三、四岗→冷盲质检标准交接包与 1 号必交槽（`DAO-120` 唯一正本）

| 交接源岗位 | 必交内容（纯指针+硬事实） | 严禁夹带 |
| --- | --- | --- |
| **1. 薄主控/总监 → 质检** | **1 号槽 `boss_context_and_intent`** + 只读提案/缺口原件指针（版本+字节数） | **开发过程辩解/自我求情** |
| **2. 架构/设计 → 质检** | 冻结白板/详设/装配表版本路径 + 目的重构与客观技术权衡表 | 未定稿草稿 |
| **3. 开发/制作 → 质检** | Git `commit SHA`/`git diff` 或产物版本路径 + `dao` 任务号（供 `dao trace`） | 口头辩解与未核自报 |
| **4. 测试（QC）→ 质检** | QC 签名包（命令/退出码/指纹/`done/total`/多次稳定性/兼容桩全量清查表/实图日志） | 口头免检或私自豁免 |

```text
boss_context_and_intent: # 薄主控/总监核验填报，硬顶 <=30 行，严禁混入开发过程辩解
  boss_verbatim_quotes: "<老板逐字原话 + conv_id/settled S-* 溯源>"
  discussion_tradeoffs: "<多轮沟通背景、真实痛点与已拍板取舍/不可逆边界>"
  project_positioning: "<项目当前阶段定位、目标受众与允许的创意/工程弹性>"
```

- **Slot #1 三条硬卫生红线**：① 硬上限 `≤ 30` 行（小型任务 `≤ 2` 文件可浓缩为 3–5 行原话+定位）；② 必含老板逐字原话与溯源、沟通取舍与项目定位，**0 开发辩解**；③ 仅由薄主控/总监填报或核验，**严禁由被审开发/制作方自填**。
- **正反例**：正 = 主控附 18 行 1 号槽（原话+`S-*`+取舍定位）+原件指针，QA 核 `trace`/diff 再定级；反 = 缺原话盲审或开发塞辩解。

### 二之四、原件直达、两级 SHA-256、两态流通与异步交接（`DAO-141/143`）

- **返修原件直达（3 条）**：① 禁二次摘要替原评审；② 有 `.md` 指不覆写版本路径+`mtime`/字节数（无则透传 `problems[]`）；③ 验收回 **`1:1` 编号闭环**。
- **两级 SHA-256、两态流通与异步交接（正本 `shu-ti-acceptance-terms` 做法三）**：Git 仅 `commit SHA`，`outputs[]` 限 1–4 终交付，禁逐文件/内部 `.md` 哈希；仅终局 `S8/S5b/O5C PASS`（禁 `S5a`/L1/草稿）入只读流通态（`0444`/`+R`）；跨队 1s `stat`+`wake=true` 即收口（`ENOENT` 唤 `BLOCKED_HANDOFF`）。

### 三、防失忆三栏状态账本

| 栏目 | 写入门槛 | 压缩或接手后对待 |
| --- | --- | --- |
| **已亲验（含一手证据）** | 验收方亲跑或亲核并附路径/退出码/指纹；运行态 L2/L3 必核本回合日志 0 新增 ERROR/未解释 WARN 与关键会话总账达标（纯文档/静态工具/非运行态流跳过） | 可直接引用；文件变动须重验 |
| **子 AI 自报（待核验）** | 执行方声称完成但验收方未亲核 | 严禁当已通过汇报给用户 |
| **未验证 / 阻塞** | 未跑、缺设备或待人工解锁 | 如实说明缺口，绝不编造通过 |

### 四、高频验收术语硬口径与交付亲验

- 高频验收术语硬口径（9 行动作级标尺）与交付前主控亲验可见可用唯一正本见 **`shu-ti-acceptance-terms`**。

## 做到什么算好

- 新会话读 `STATE.md`/胶囊与自查零追问续做；100% 带时间戳、0 抄全文、0 泄密、0 二次摘要替原评审、回报 `≤ 20` 行守三栏账本与 `shu-ti-acceptance-terms`。

## 为什么成立

长对话易压糊红线，二次摘要与超长截断易失真；`≤ 2 KB STATE.md` 胶囊+短指针+原件直达+`1:1` 闭环+三栏账本根治失忆失真。

## 什么现象说明它可能错了

- 压后忘参或改错：`STATE.md` 未更新或超 2 KB；漏入口、二次摘要替原评审、超 4096 截断未 `read_file` 或违 `shu-ti-acceptance-terms` 立纠偏。

## 来源与继承

- 挂 `fa-ti-judge`，引 `dao-ti-03`、`shu-ti-acceptance-terms`；v18–v19（DAO-133/141）。
