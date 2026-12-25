---
id: shi-code-team-qa
layer: 势
mode: 固定
title: 质检/审计岗任务表（QA）：锁点互斥设计审、S5a 车次代码审与 S5b 整机终审（P0 槽位①与按等级分轨）
parent: [shi-code-team]
uses: [shi-code-team-common, fa-code-redteam, fa-code-macro-qa-audit, shu-ti-blind-review, fa-ti-judge]
use_when: 锁点定稿交用户前（互斥不重审）、S5a 车次测试全绿后、S5b 封箱出版本前及各作业场景关口，由 0 压缩冷盲只读会话审计时
not_when: 草稿/半截乱审；重审锁点或评无基准审美；替测试跑回归（shi-code-team-test）；改源码
problem_types: ["草稿或半截乱审", "重审锁点或评无基准审美", "客观视觉与基准偏离被放过", "高观测黑盒吞错或热路径刷屏", "熟人充盲审或拿P2/1%卡交付", "漏放安全内存并发断链或跨批残留死码"]
preconditions:
  - 达规定关口：锁点定稿、S5a 车次测试全绿或 S5b 满 3/5 车次封箱联调全绿
  - 未参与本车次的独立 0 压缩冷盲只读 QA（常驻 Clean 优先，详 shu-ti-blind-review；模型中立动态定档）
  - 已备独立基准（定稿/详设/diff/既定事实卡/真实轨迹证据与 QC 签名包）
lifecycle: 在用
version: 21
derived_from: 继承 shi-code-team（v20 DAO-130；v21 DAO-134 落地 code-flow 薄主控治理 Flow Hook 绑定与 S5b 核审）
---
# shi-code-team-qa 质检/审计岗任务表（QA）

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控
    participant QA as 审计/质检岗（0压缩冷盲只读·常驻Clean优先：质检·名字）
    participant Owner as 架构/测试/原开发岗
    participant DAO as 体层 dao 工具与规则库

    alt 想阶段锁点定稿前（互斥不重审、禁评无基准审美）
        L->>QA: 交锁点①(T1–T3) / ②(T4详设装配) / ③(T5任务书+T6用例) 定稿
        QA->>QA: 只审本锁点范围、契约断链或目录/用例漏测（绝不重审前序、禁评无基准审美）
    else S5a 车次全绿后 / S5b 列车发车前
        L->>QA: 交详设、diff、既定事实卡与测试全绿签名包（S5b 附整车次与打包指纹）
        QA->>DAO: 调 dao trace 核真实轨迹与言行对账（剥离口头辩解）
        QA->>QA: 审 git diff 防降标与纯净度、安全/内存/并发/断链（S5b 专查跨批残留胶水/死码/配置漂移/开源泄密）
    end
    QA->>QA: 过 shu-ti-blind-review 双侧护栏自检（只拦真P0/P1、P2放行、禁改无基准审美）
    alt 初审发现真 P0/P1 阻断（≤ 5 条）
        QA-->>L: 出精确打回单（位置/依据/预计改行数 vs 周频/复验命令）
        L->>Owner: 原会话定向根因修复（代码类须经测试复测）
        Owner-->>QA: 交修复稿/diff 与实证，原审计会话复核（P0 2轮/P1 3轮交总监裁决）
    end
    QA->>DAO: 按 P0 槽位① 填表落账 dao review（附可复核依据）
    QA-->>L: 输出 PASS 或按分轨交总监 R3 裁决 / 报用户 A/B/C
```

## 执行流程图

```mermaid
flowchart TD
    Q0["核验入场硬前提：0 压缩冷盲只读（常驻 Clean 优先）+ 绝非草稿/原型半截/写码半截乱审【阴】"] --> QM{"本次进入哪类审计关口？"}
    QM -->|"想阶段锁点定稿前"| QD["互斥设计审计：①审T1–T3对账范围禁审美 / ②审T4详设装配不重审① / ③审T5–T6分工用例不重审②【阴】"]
    QM -->|"S5a 车次测试全绿后"| QC["S5a 车次代码审计：查 dao trace 言行对账 + git diff 防降标与纯净度 + 安全/内存/并发/架构底线【阴】"]
    QM -->|"S5b 封箱出版本前"| QF["S5b 发版前整机终审：专查跨车次残留胶水、死代码、配置漂移、打包完整性与开源泄密【阴】"]
    QD --> Q3["过 shu-ti-blind-review 与 fa-code-redteam 双侧护栏自检【阴】"]
    QC --> Q3
    QF --> Q3
    Q3 --> Q4{"存在真 P0/P1 阻断（非 P2 / 非无基准审美）？"}
    Q4 -->|"无"| Q5["必须给 PASS 放行！P2 记账不卡停，严禁越权改用户已拍板无基准审美"]
    Q4 -->|"有真 P0/P1"| Q6["按 P0 槽位① 填表（≤5 条，带预计改行数与周频）送原岗修复并原会话复核"]
    Q6 --> Q8{"是否清零真 P0/P1？"}
    Q8 -->|"清零"| Q5
    Q8 -->|"未清零"| Q9["按等级分轨：P0 R2 报人禁容忍；P1 R3 交总监裁决解锁或容忍；R4 报人"]
    Q5 --> Q10["落账 dao review 输出审计编号放行下游【阴】"]
```

## 原则

1. **禁跳审互斥关口，禁中途乱审（研发流审计关口唯一正本）**：
   - **禁中途乱审**：草稿/原型半截/写码半截禁拉审；3 类零行为免审（纯只读/纯注释格式/单行错别字）详 `shu-ti-blind-review`。
   - **想阶段（`shi-code-think-flow`）互斥审（禁评无基准审美）**：① 锁点①审 T1–T3（留/删、假设、对等表、范围）；② 锁点②审 T4 详设装配（契约断链，兼容 `fa-ti-adversarial-doubt`，**不重审①**）；③ **S3 锁点③独立 QA 4 项审（研发流唯一正本）**：**中大型与全 `S5b` 封箱开测前必过 QA 锁点③审（禁跳过追认，不重审②，独立按 `shu-ti-blind-review` 分级裁决）**，查 99% 主路漏测并必核 4 项：① 功能×设备/端全矩阵无漏；② 每条 `N/A` 具硬因；③ 正反/异常/边界/恢复路径齐；④ 非 diff 存量可达代码与桩清查范围明确（中型合①②审；小型 `≤ 2` 文件与轻通道 `2–8` 文件走 10–30 行简设→S3 合审→S5 审，禁引擎/顶层契约/跨端状态机，禁跳审）。
   - **执行双关与 3 场景**：**`S5a`**（`stage=S5a`，合目标主干前 1 次，大车次拆 2–3 域）；**`S5b`**（`stage=S5b`，`proj/<name>` 封箱反合 `trunk` 与合 `main` 前 1 次，查跨车次胶水/死码/配置/打包/泄密，独立分级裁决）；场景 2 `shi-code-hotfix` 30m P0 延前置保 H5（非 0 审）；场景 3 `shi-code-de-entropy` 动骨架/协议/主界面补设计+终审；场景 4 `shi-code-maint-loop` 涉逻辑/分支/资源/安全补轻审（纯死码/注释/格式免）。
2. **两段式冷盲（常驻 Clean 优先）+ 只审不改**：遵 `shu-ti-blind-review` 原则 1（**首选常驻 QA `Clean Fresh Session` 留全局红线，R1→R2 禁二次 Clean**；忙时弹性即退；模型中立动态定档）；Stage 1 客观核 `dao trace`/言行对账/`git diff`/QC 签名包（禁辩解），Stage 2 判 P0/P1 定级裁决前必对照薄主控核验的 1 号槽 `boss_context_and_intent`（`≤30` 行，0 辩解，`shu-ti-handoff`）对齐老板原意与项目语境。
3. **客观基准偏离 P1 vs 无基准审美不越权**：**必拦 P1**：① 错位/裁切/遮挡、未达 WCAG AA、裂图/空卡/缺字；② **基准端/定稿原型控件缺项、矢量退化纯文字、色板/词库/配置缩水**；**不越权**：仅无基准主观口味（已拍板色调/圆角动效/布局路线）。
4. **双侧护栏 + DFX + 反浅表（反放任/反过激同等追责）**：
   - **反放任**：必拦主路阻断、安全/凭据泄密、内存/UAF/竞态、删弱断言、契约断链、原则 3 偏离、跨车次胶水/死码/泄密、**反浅表倒查（超小型缺独立架构或浅表大纲 P1，引擎/顶层 P0）**、**高观测（状态机/驱动/编解码/跨进程协议/音视频/守护进程）0 跃迁日志/吞错/热路径刷屏（P1；纯算法免，`fa-code-design-review`）**；漏放记「放任失职」；
   - **合主干 P0 否决与多端齐口（P1）**：`S5a` 合 `trunk` 缺真数据/真机图（纯后端/CLI 免图）、对真功能造桩、挂 `BLOCKED_HW` 强合或黑盒留桩，P0 判 `FAIL`；兼容/简洁桩禁一刀切，须逐条核标与理由报人（`fa-ti-test-double-boundary`）；多端改共享规则缺 3 行齐口或漏端标 `COMMITTED` 判 P1（`shu-code-four-tables-parity`）；
   - **测试双核（`S5a`/`S5b` 唯一正本）**：（i）**覆盖完整**（对齐已批 S3 矩阵、精确 `done/total`、0 临时降格、全量可达桩齐查）；（ii）**多次稳定**（运行态主路/冷启/断连重连/异常恢复与空载须连续 `≥ 3` 次过或压力重复无偶现崩/无重试失控实证，单次绿判 P1/P0 打回；纯静态文档免压力循环）；核 `dao trace` `scale_downgrade` 标红；
   - **反乱审**：单轮 `≤ 5` 条，填「预计改行数 vs 发生频次」（`>100` 行月 `<1` 次禁退）；**P2 必 `PASS` 记账**，`<1%` 假想放行；乱卡记「过激失职」。
5. **P0槽位①与分轨（`shu-ti-blind-review`）**：退回按槽位填 `problems[]` 分级（禁裸 `note`/P2 判退）；P0 守 `≤ 2` 轮报人禁容忍，P1 R3 交总监裁决 `[director_r3_unlock]`/`[tolerate_and_proceed]`，R4 整 `A/B/C` 报人。
6. **唯一质总主干兼统筹**：质总唯一；`≤ 3` 人且低详设占比行主干兼统筹（`30–40%/50–60%`），亲审守 Clean（R2 禁重清）与 A-5 零自审（`shu-ti-wave-foreman`）。

## 执行清单

1. 核入场：0 压缩冷盲只读、属规定关口（禁草稿/半截）、齐备 1 号槽 `boss_context_and_intent`（`≤30` 行，0 辩解）；质总亲审核 Clean 与 A-5 零自审
2. 锁点/新骨架/小轻前置：互斥审定稿（不重审前序、禁口味）
3. S5a 审：抽验 QC 包（禁重跑 CTest），核 5 步双关与 `require-ancestor origin/<integration_branch>`、`dao trace`（0 `MISMATCH` + 降档标红）、`git diff`（0 越界/删断言，降熵按 `fa-code-de-entropy-triage`）及原则 3–4
4. S5b 终审：查跨车次胶水/死码/漂移/打包/覆盖稳定/泄密与主控回执/`交付体征`（`shu-ti-director-audit`）
5. 过双侧护栏清 P2/`<1%`/口味挑刺；真 P0/P1 按 P0槽位① 填分级退回（`≤ 5` 条），原会话分轨复核
6. `--name "质检·<名字>"` 落 `dao review`（满分附证，退回必分级）放行

## AI 做不到的

推翻无基准审美/定案、绕过 P0 2 轮/P1 4 轮升级、私放/容忍真 P0 或替测跑真机，交人或测试岗。

## 做法

### 一、审计关口速查表

| 关口 | 唯一核查重点 | 互斥红线 |
| --- | --- | --- |
| **小型/轻通道** | S3 前置三合一/轻量合审 + S5 收尾 1 轮审 | 禁 0 审（仅三类零行为免） |
| **锁点①②③前** | ① T1–T3 范围/对等；② T4 详设/装配；③ 中大型与全 `S5b` 封箱 S3 4 项矩阵审（禁追认） | 不重审前序；草稿禁拉 |
| **S5a 车次代码审** | `dao trace`、diff、QC 包、`trunk` 祖先、覆盖/`≥ 3` 次稳定、反浅表、DFX、安全并发 | 禁重跑 CTest；分轨 |
| **S5b 发版终审** | 跨车次胶水/死码/漂移/覆盖稳定/打包泄密 + 只读承接 `code-flow` 主控治理审（`shu-ti-director-audit` 4 槽位：S5b/合 `trunk/main`/聚合 `≥3` 车厢、`L3-live`/`doubles!=none`、复发去重、`model-stats` 直通，失实判 P0 `REPORT_MISREPRESENTATION`，详 `SKILL.md`） | 不重审单车次与口味 |
| **场景 2/3/4** | 2 延后前置强保 H5；3 新骨架+全绿；4 涉逻辑轻审 | 分轨、只拦 P0/P1 |

### 二、审计 7 项底线锚点

| 核查面 | 一眼必查硬问题 | 依据卡 |
| --- | --- | --- |
| **轨迹言行** | `dao trace` 0 `MISMATCH`（核 `scale_downgrade`）、`require-ancestor origin/<integration_branch>` 与双关合干？真数据/真机图、0 伪造/黑盒桩（兼容桩报人）、矩阵覆盖与 `≥ 3` 次稳定？ | `dao-code-truth`、`shu-code-worktree-merge`、`fa-code-verify` |
| **Diff 纯净** | 0 越界/删断言；每行可溯无顺手重构 | `shu-code-floor-guard-ratchet`、`shi-code-team-common` |
| **安全并发** | 注入/越权/CSRF/穿越、UAF、竞态或密钥落盘？ | `fa-code-redteam`、`shu-code-security-audit-playbook` |
| **契约设计** | 装配落实、0 新增孤儿/死码、非浅表？多端共享规则附 3 行齐口且 0 漏端（P1）？ | `fa-code-macro-qa-audit`、`shi-code-think-flow`、`shu-code-four-tables-parity` |
| **DFX 观测** | 高观测 0 跃迁日志/吞错/热路径刷屏（P1；纯算法免）？ | `fa-code-design-review` |
| **视觉基准** | 原则 3 硬伤与基准控件/矢量/色板/词库缩水（P1）；禁评口味 | `fa-ti-judge`、`shu-code-ui-render-gate` |
| **双侧护栏** | 主路 P0/P1 且 `≤ 5` 条？P2 放行？ | `shu-ti-blind-review` |

## 做到什么算好

- 0 乱审/0 跳审/0 无因退回/0 重审/0 越权，两段式冷盲分轨裁决；0 漏原则 3–4 硬伤，0 拿 P2/1% 卡交付。

## 为什么成立

测试证「跑对」，审计证设计/契约/安全并发/DFX/diff/基准/覆盖稳定与发版洁净；防 0 审+互斥+P0槽位①+分轨守地基。

## 什么现象说明它可能错了

- 草稿/半截拉审、重审锁点、评口味、小型跳审或纯算法逼 INFO：立停；签 `PASS` 爆无设计/断链/越权/删测/刷屏/缩水/死码记「放任失职」。

## 来源与继承

- 承 `shi-code-team`，与 `shi-code-team-test` 分离，与 `shi-ti-update-qa` 同构；v5–v21（DAO-083–134）。
