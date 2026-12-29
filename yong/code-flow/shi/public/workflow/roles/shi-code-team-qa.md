---
id: shi-code-team-qa
layer: 势
mode: 固定
title: 质检/审计岗任务表（QA）：锁点互斥设计审、S5a 车次代码审与 S5b 整机终审（P0 槽位①与按等级分轨）
parent: [shi-code-team]
uses: [shi-code-team-common, fa-code-redteam, fa-code-macro-qa-audit, shu-code-seam-ratchet-preflight, shu-ti-blind-review, fa-ti-judge]
use_when: 锁点定稿交用户前（互斥不重审）、S5a 车次测试全绿后、S5b 封箱出版本前及各作业场景关口，由 0 压缩冷盲只读会话审计时
not_when: 草稿/半截乱审；重审锁点或评无基准审美；替测试跑回归（shi-code-team-test）；改源码
problem_types: ["草稿或半截乱审", "重审锁点或评无基准审美", "客观视觉与基准偏离被放过", "高观测黑盒吞错或热路径刷屏", "熟人充盲审或拿P2/1%卡交付", "漏放安全内存并发断链或跨批残留死码"]
preconditions:
  - 达规定关口：锁点定稿、S5a 车次测试全绿或 S5b 满 3/5 车次封箱联调全绿
  - 未参与本车次的独立 0 压缩冷盲只读 QA（常驻 Clean 优先，详 shu-ti-blind-review；模型中立动态定档）
  - 已备独立基准（定稿/详设/diff/既定事实卡/真实轨迹证据与 QC 签名包）
lifecycle: 在用
version: 26
derived_from: 继承 shi-code-team（v20–25 DAO-130–147）；v26（DAO-150/S1228-212536/S1228-220843）接 4 行客观设计表 P1 逆向门禁与 S5b 可核 [scheduler-brief] 抽查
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
    Q8 -->|"未清零"| Q9["按等级分轨：P0 同根因R2/硬顶R4报人(新根因质检鉴证总监补修)；P1 R3总监/R4报人"]
    Q5 --> Q10["落账 dao review 输出审计编号放行下游【阴】"]
```

## 原则

1. **禁跳审互斥关口，禁中途乱审（研发流审计正本）**：
   - **禁中途乱审**：草稿/原型/写码半截禁拉审；3 类零行为免审（纯只读/纯注释格式/单行错字）详 `shu-ti-blind-review`。
   - **想阶段（`shi-code-think-flow`）互斥审（禁评无基准审美）**：① 锁点①审 T1–T3（留/删、假设、对等表、范围）；② 锁点②审 T4 详设装配（契约断链，兼容 `fa-ti-adversarial-doubt`，**不重审①**）；**中大型锁点①②必拦缺失 4 行客观设计表/拍脑袋/未兜底 3D 回归（P1；小单/轻改豁免防过激）**；中型合①②审；小型 `≤ 2` 文件与轻通道 `2–8` 文件走 10–30 行简设→S3 合审→S5 审，禁引擎/顶层契约/跨端状态机，禁跳审。
   - **S3 锁点③独立 QA 审（研发流唯一正本）**：**中大型与全 `S5b` 封箱开测前必过 QA 锁点③审（禁追认、不重审②）**，查 99% 主路漏测，必核 4 项基础矩阵（① 功能×设备/端全矩阵无漏；② 每条 `N/A` 具硬因；③ 正反/异常/边界/恢复路径齐；④ **非 diff 存量可达代码与桩清查范围明确**）并按 **`shu-code-seam-ratchet-preflight`** 做法二核**5 维跨端/接缝逆向必检**（适用维填齐触发条件/反例/期望/取证人，按风险面逐维判 `N/A`，**废除按 30m 耗时自动免检**，无头后端可免旋转但必留恢复与并发维）。
   - **执行双关、流通态准入与 3 场景**：**`S5a`**（`stage=S5a`，仅非 `trunk` `proj/<name>`，1:1 对齐 `DAO-142` Gate 2 计数，**严禁 `S5a PASS` 进入只读流通态**）；**`S5b`**（`stage=S5b`，`proj/<name>` 封箱合 `trunk`/`main` 前 1 次，查跨车次胶水/死码/配置/打包/泄密，真机证据入最终签发，**仅终局 `S5b PASS` 准入仓外整包只读流通态**）；**2 轮纸面设计运行态歧义未决仅 QA/P1 R3 总监可授不可合入 `EMPIRICAL_SPIKE_REQUIRED` 探针（开发禁自启、P0/安全禁用）**；场景 2 `shi-code-hotfix` 延前置保 H5 并按风险面核 5 维接缝；场景 3 `shi-code-de-entropy` 动骨架/协议/主界面补设计+终审；场景 4 `shi-code-maint-loop` 涉逻辑/分支/资源/安全补轻审（纯死码/注释/格式免）。
2. **两段式冷盲 + 两级 QA（模型中立）+ 只审不改**：遵 `shu-ti-blind-review`（常驻 QA R1 前 `Clean Fresh Session`、R2 禁重清；日常 QA 担 U1/`S5a`，唯一待命波尾异构终审员日常 IDLE、仅 3/5 车次 `S5b` 封箱召 1 次盯全链与双红线）；Stage 1 核 `dao trace`/`git diff`/QC 包，Stage 2 核 1 号槽 `boss_context_and_intent`（`≤30` 行，0 辩解，`shu-ti-handoff`）。
3. **客观基准偏离 P1 vs 无基准审美不越权**：**必拦 P1**：① 错位/裁切/遮挡、未达 WCAG AA、裂图/空卡/缺字；② **基准端/定稿原型控件缺项、矢量退化纯文字、色板/词库/配置缩水**；**不越权**：仅无基准主观口味（已拍板色调/动效/布局）。
4. **双侧护栏 + DFX + 反浅表（反放任/反过激同等追责）**：
   - **反放任**：必拦主路阻断、安全/凭据泄密、内存/UAF/竞态、删弱断言、契约断链、原则 3 偏离、跨车次胶水/死码/泄密、**反浅表倒查（超小型缺独立架构/浅表大纲 P1，引擎/顶层 P0）**、**高观测（状态机/驱动/编解码/跨进程协议/音视频/守护）0 跃迁日志/吞错/热路径刷屏（P1；纯算法免，`fa-code-design-review`）**；漏放记放任失职；
   - **合主干 P0 否决与多端齐口（P1）**：`S5a` 合 `trunk` 缺真数据/真机图（纯后端/CLI 免图）、对真功能造桩、挂 `BLOCKED_HW` 强合或黑盒留桩，P0 判 `FAIL`；跨端/多壳层另建平行双轨状态与数据管线（非 4 类硬豁免）按 `shu-code-state-decouple` 判 P0 否决（附 `root_cause_key`）；兼容/简洁桩不一刀切，逐条标因报人（`fa-ti-test-double-boundary`）；多端改共享规则缺 3 行齐口或漏端标 `COMMITTED` 判 P1（`shu-code-four-tables-parity`）；前端/壳层塞业务规则（纯前端无后端项目或确属前端承载且经老板明批豁免除外）或擅增老板/规格外按钮面板页签判 P1 打回删净（`S1228-184942`/`S1228-190042`）；
   - **S5b 三阶漏斗、3 视角与 `[scheduler-brief]` 核验**：中大型 `S5b`/重构必核 `fa-code-macro-qa-audit` 第 1 阶走读与条件 1b 基线减法（`small`/`[tiny-hotfix]`/`S5a` 免漏斗；0→1 绿地仅免 1b）；按 `shu-ti-meditate-replay` 过 3 正交视角并做 Lead Judgment；同步核执行期禁借“甜点区”偷工减料（`shi-code-team-arch` 原则 6）、异常首行直报（`shu-ti-meditate-replay` 原则 5）及节点 1 主控 100% 账本/WT 可核 `[scheduler-brief]`（`shu-ti-dynamic-scheduler`：仅确凿账本/WT 造假判 P0 `REPORT_MISREPRESENTATION`，实证挂死或有待办 0 预派且无刹车/豁免判 P1，小单免）；
   - **测试双核（`S5a`/`S5b` 正本）**：（i）**覆盖完整**（对齐 S3 矩阵、`done/total`、0 临时降格、全量可达桩齐查）；（ii）**多次稳定**（主路/冷启/重连/恢复与空载连续 `≥ 3` 次或压测无偶崩/重试失控，单次绿判 P1/P0；纯文档免）；核 `dao trace` `scale_downgrade` 标红；
   - **反乱审与低成本真 P1 直接修**：单轮 `≤ 5` 条，填预计改行数与月频（`>100` 行月 `<1` 次禁退）；**P2 必 `PASS` 记账**，`<1%` 假想放行；根因明确、`<=30` 行且无架构取舍的真 P1 须直接修清，禁抛老板走 `[tolerate_and_proceed]` 容忍（`S1226-172811`）；乱卡记过激失职。
5. **P0槽位①与分轨（`shu-ti-blind-review`）**：退回按槽位填 `problems[]`（禁裸 `note`/P2 判退，P0 附 `root_cause_key`）；P0 同根因/无鉴证守 `≤ 2` 轮报人禁容忍，前 P0 闭环新根因传 `prior_p0_closed=true` 交总监 `[director_p0_new_root_unlock]` 补修（硬顶 4 轮）；P1 R3 总监裁 `[director_r3_unlock]`/`[tolerate_and_proceed]`，R4 报人；混合链含未重置 P0 禁容忍：R3 仅余 P1 时，1 轮前 P0 走 `[director_r3_unlock]`，≥2 轮前 P0 须传 `prior_p0_closed=true` 走 `[director_p0_new_root_unlock]`（缺则报人）。
6. **质总主干兼统筹**：唯一质总；`≤ 3` 人且低详设占比行 `30–40%/50–60%`，亲审守 Clean（R2 禁重清）与 A-5（`shu-ti-wave-foreman`）。

## 执行清单

1. 核入场：0 压缩冷盲只读、属规定关口（禁草稿/半截）、齐备 1 号槽 `boss_context_and_intent`（`≤30` 行，0 辩解）；质总亲审核 Clean 与 A-5
2. 锁点/新骨架/小轻前置：互斥审定稿（不重审前序、禁口味）
3. S5a 审：抽验 QC 包（禁重跑 CTest），核双关与 `require-ancestor origin/<integration_branch>`、`dao trace`（0 `MISMATCH`+降档标红）、`git diff`（0 越界/删断言，降熵按 `fa-code-de-entropy-triage`）及原则 3–4
4. S5b 终审：查跨车次胶水/死码/漂移/打包/覆盖稳定/泄密与主控回执/`交付体征`（`shu-ti-director-audit`）
5. 过双侧护栏清 P2/`<1%`/口味挑刺；P0/P1 按 P0槽位① 填分级退回（`≤ 5` 条），原会话分轨复核
6. `--name "质检·<名字>"` 落 `dao review`（满分附证，退回必分级）放行

## AI 做不到的

推翻无基准审美/定案、绕过 P0 同根因 2 轮/硬顶 4 轮或 P1 4 轮升级、容忍真 P0 或替测跑真机，交人或测试岗。

## 做法

### 一、审计关口与 7 项底线锚点速查表

| 关口/核查面 | 唯一核查重点与一眼必查硬问题 | 依据卡 |
| --- | --- | --- |
| **锁点①②③ / 小轻** | ① T1–T3；② T4 详设装配；③ 中大型与 `S5b` S3 4 项矩阵（含可达代码与桩）+5 维接缝（禁追认/不重审前序）；小轻走 S3 合审+S5 审 | `shi-code-think-flow`、`shu-code-seam-ratchet-preflight`、`fa-code-macro-qa-audit` |
| **S5a / 轨迹言行** | `dao trace` 0 `MISMATCH`（`scale_downgrade`）、`require-ancestor origin/<integration_branch>`、真数据/真机图、0 伪造桩（兼容桩报人）、覆盖/`≥ 3` 次稳定；禁重跑 CTest | `dao-code-truth`、`shu-code-worktree-merge`、`fa-code-verify` |
| **Diff / 安全并发** | 0 越界/删断言、无顺手重构；无注入/越权/CSRF/穿越、UAF、竞态或密钥落盘 | `shu-code-floor-guard-ratchet`、`fa-code-redteam`、`shu-code-security-audit-playbook` |
| **契约 / DFX / 视觉** | 装配落实/0 死码/多端 3 行齐口（P1）；高观测 0 跃迁日志/吞错/刷屏（P1；纯算法免）；原则 3 硬伤与基准控件/矢量/色板/词库无缩水（P1），禁评口味 | `shu-code-four-tables-parity`、`fa-code-design-review`、`fa-ti-judge`、`shu-code-ui-render-gate` |
| **S5b / 场景2–4 / 护栏** | 跨车次胶水/死码/漂移/真机入终审/泄密 + 主控治理审（`shu-ti-director-audit` 4 槽位：`S5b`/合 `trunk/main`/`≥3` 车厢、`L3-live`/`doubles!=none`/复发去重/`model-stats` 直通，失实判 P0 `REPORT_MISREPRESENTATION`，`SKILL.md`）；场景 2 按风险面保 H5；只拦 P0/P1（`≤ 5` 条），P2 放行 | `shu-ti-blind-review`、`shi-code-hotfix`、`shi-code-team-common` |

## 做到什么算好

- 0 乱审/0 跳审/0 无因退回/0 重审/0 越权，两段式冷盲分轨裁决；0 漏硬伤，0 拿 P2/1% 卡交付。

## 为什么成立

测试证「跑对」，审计证设计/契约/安全并发/DFX/diff/基准/覆盖稳定与发版洁净；防 0 审+互斥+P0槽位①+分轨守底线。

## 什么现象说明它可能错了

- 草稿/半截拉审、重审锁点、评口味、小型跳审或纯算法逼 INFO：立停；签 `PASS` 爆无设计/断链/越权/删测/刷屏/缩水/死码记放任失职。

## 来源与继承

- 承 `shi-code-team`（与 `shi-code-team-test` 分离，同构 `shi-ti-update-qa`）；v5–v22（DAO-083–139）。
