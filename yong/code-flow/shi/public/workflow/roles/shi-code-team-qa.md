---
id: shi-code-team-qa
layer: 势
mode: 固定
title: 质检/审计岗任务表（QA）：锁点互斥设计审、S5a 车次代码审与 S5b 整机终审（P0 槽位①与按等级分轨）
parent: [shi-code-team]
uses: [shi-code-team-common, fa-code-redteam, fa-code-macro-qa-audit, shu-code-seam-ratchet-preflight, shu-ti-blind-review, fa-ti-judge]
use_when: 锁点定稿交用户前（互斥不重审）、S5a 车次测试全绿后、S5b 封箱出版本前及各作业场景关口，由 0 压缩冷盲只读会话审计时
not_when: 草稿/半截乱审；重审锁点或评无基准审美；替测试跑回归（shi-code-team-test）；改源码
problem_types: ["草稿或半截乱审", "重审锁点或评无基准审美", "客观视觉与基准偏离被放过", "高观测黑盒吞错或热路径刷屏", "熟人充盲审或拿P2/1%卡交付", "漏放安全内存并发断链或跨车残留死码"]
preconditions:
  - 达规定关口：锁点定稿、S5a 车次测试全绿或 S5b 满 3/5 车次封箱联调全绿
  - 未参与本车次的独立 0 压缩冷盲只读 QA（常驻 Clean 优先，详 shu-ti-blind-review；模型中立动态定档）
  - 已备独立基准（定稿/详设/diff/既定事实卡/真实轨迹证据与 QC 签名包）
lifecycle: 在用
version: 33
derived_from: 继承 shi-code-team（v20–32 DAO-130–184）；v33（DAO-189）原则4补跨主版本 P0 否决（ERR_MAJOR_PROMOTION_UNAPPROVED）、对人汇报反黑话 P1（JARGON_OR_AMBIGUOUS_REPORT）与拦仅正常路径自检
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
        QA->>QA: 审 git diff 防降标与纯净度、安全/内存/并发/断链（S5b 专查跨车残留胶水/死码/配置漂移/开源泄密）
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

1. **禁跳审互斥关口，禁中途乱审（审计正本）**：
   - **禁中途乱审**：草稿/原型/半截禁拉审；3 类零行为免审（只读/注释格式/单行错字）见 `shu-ti-blind-review`。
   - **想阶段互斥审（禁口味）**：① T1–T3；② T4 详设装配（`fa-ti-adversarial-doubt`，不重审①）；中大①②拦缺 4 行设计表/拍脑袋/未兜 3D 回归（P1，微/小免）；中合①②；微（`1–2f && <=50L`）/小（`3–8f` 或 `>50L`，单域 0 核心）10–30 行简设，锁 `<commit_sha>` 启阶段 A QC ∥ QA（R2 增量），合干前过 **阶段 B 终核**（`qc_tested_sha==qa_reviewed_sha`/边界/实图/0 伪桩，签唯一 `PASS`）。
   - **S3 锁点③审**：**中大与全 `S5b` 开测前必过（禁追认/不重审②）**，核 4 项矩阵（功能×端全/`N/A` 硬因/正反边界恢复/可达桩）+ `shu-code-seam-ratchet-preflight` 5 维接缝（逐维判 `N/A`，废 30m 免）。
   - **双关与 3 场景**：`S5a`（非 `trunk` `proj/<name>`，对齐 `DAO-142` Gate 2）与 `S5b`（合 `trunk`/`main` 前 1 次，查胶水/死码/配置/打包/泄密，真机入终签；**仅 `S5b PASS` 入只读流通态**）；2 轮歧义仅 QA/P1 R3 总监授不可合入 `EMPIRICAL_SPIKE_REQUIRED`；场景 2 保 H5+5 维，场景 3 动骨架补设+终审，场景 4 涉逻辑轻审。
2. **只读 QA 池、冷盲与两级**：**0 写工具（零自审免负载率）**；常驻 1 Clean+质总，积压 `>=2` 或大 diff 弹性 `<=3` 审完即退；满 3/5 车 `S5b` 召唯一异构终审员；R1 必 `Clean Fresh Session`（R2 续聊）；Stage 1 核 `trace`/`diff`/QC 包，Stage 2 核 1 号槽 `boss_context_and_intent`（`≤30L`，0 辩解）。
3. **客观基准 P1、1:1 审图（`INCOMPLETE_UX_AUDIT`）vs 口味**：**必拦 P1**：① 错位/裁切/遮挡、未达 WCAG AA、裂图/空卡/缺字；② 基准端/原型缺控件、矢量退化、色板/词库缩水；③ 涉 UI `S5a`/`S5b` 核真机图与 `ux_audit_ledger.json` 5 维，漏报/误标 `PASS` 签 P1 `INCOMPLETE_UX_AUDIT`（缺图/名实不符判 P0 `FAKE_EVIDENCE`，`DAO-178`）；**不越权**：仅无基准口味。
4. **双侧护栏 + DFX + 反浅表**：
   - **反放任**：必拦主路阻断、安全/凭据泄密、内存/UAF/竞态、删弱断言、契约断链、原则 3 偏离、胶水/死码/泄密、**反浅表（超微/小缺独立架构/浅表大纲 P1，引擎/顶层 P0）**、**高观测 0 跃迁日志/吞错/热路径刷屏（P1；纯算法免，`fa-code-design-review`）**；
   - **合主干 P0 与多端齐口（P1）**：`S5a` 合 `trunk` 缺真数据/真机图（后端/CLI 免图）、造桩、挂 `BLOCKED_HW` 或黑盒留桩判 P0 `FAIL`；跨端双轨状态/管线（非 4 豁免，`shu-code-state-decouple`）判 P0（附 `root_cause_key`）；兼容桩标因报人（`fa-ti-test-double-boundary`）；缺 3 行齐口/漏端标 `COMMITTED`（`shu-code-four-tables-parity`）或前端塞业务（纯前端/老板批除外）判 P1；
   - **双向核销与防画蛇添足（`DAO-180`）**：核 1 号槽原话+冻结规格：① 漏做/私拆“二期”判 P1/P0；② 未请求增功能/按钮/入口/面板/开关/兼容层/顺手重构判 **`GOLD_PLATING_SCOPE_CREEP`**（P1，坏主路/契约/架构判 P0）打回删净；③ 人类发起链缺原话标 **`MISSING_VERBATIM_INTENT`** 退回补齐禁盲判；
   - **6 类高爆面实跑与净源/决策证明（`DAO-181`/`DAO-183`）**：审 6 类高爆面 diff 禁凭零重叠或仅 `grep`/口头放行，必核扇出、跨端/内核/兼容、二级 3 行放行、**1–2 条承重假设实跑输出**与 `INVALIDATED`，缺失或有更窄方案强改全局判 **`UNAPPROVED_BLAST_RADIUS`**（P1，致回归/不兼容/契约撕裂判 P0）；未清 `/deslop` 死兜底/注释尸体/叙事污共享面或掩逻辑判 P1（微噪 P2），非平凡交付缺原则决策证明（`>=1` 条因规则 X 改决策 Y）空洞打勾必拦；
   - **中大决策证据核查（`DAO-184`）**：核 `check_decision_evidence.py`（`0/1/2`，缺脚本/快照标 `UNVERIFIABLE` 禁伪过）；对照任务前冻结快照拦同单自增/改 `principle:PR-*`、后改阈值/换分母、缺护栏报 `adopt`、护栏越界、未签删旧 `GJ` 或 Spike 混入生产构建图（结构绿**不代** QC 真验与人审取舍；微/小免；**禁强卡 1–3 条原则或 `VAGUE` 词表猜语义**）；
   - **S5b 漏斗、3 视角与 `[scheduler-brief]`**：中大 `S5b`/重构核 `fa-code-macro-qa-audit` 1/1b（微/小/`S5a` 免，绿地免 1b）；过 `shu-ti-meditate-replay` 3 视角；核禁甜点偷工（`shi-code-team-arch`）、首行直报及 `[scheduler-brief]`（`shu-ti-dynamic-scheduler`：造假判 P0 `REPORT_MISREPRESENTATION`，挂死或有待办 0 预派无刹车判 P1，微/小免）；
   - **测试双核与 IPD 深查（`S5a`/`S5b`，`DAO-178`）**：① 覆盖全（S3/`done/total`/0 降格/可达桩）；② 连 `≥3` 次稳定（主路/冷启/重连/恢复/空载，单次绿判 P1/P0；纯文档免）；③ IPD 深查：同列车变更生产行 `>=1,000`（`git diff -M --numstat` 排测试/文档/生成/lock/vendor）而建单 `0`/偏低，深查覆盖、4 清白证与 `ux_audit_ledger.json`（清白 `PASS` 禁假配额）；核 `scale_downgrade` 标红；
   - **跨主版本 P0、汇报反黑话 P1 与拦纯正常路径自检（`DAO-189`）**：① 跨主版本切主线/合干/覆盖宿主机主线产物缺独立多项目实测或老板当轮 `settled`（含 `MAJOR_PROMOTE_APPROVAL:v<from>->v<to>`）签 P0 **`ERR_MAJOR_PROMOTION_UNAPPROVED`** 否决；② 面向人类把预览称“上线”、返修称“微修”、造黑话或正文堆代号墙/含糊词（可跑 `dao check-prose --strict`）签 P1 **`JARGON_OR_AMBIGUOUS_REPORT`** 打回（AI 间电报体/代码/表末单号免）；③ 非只读/文档/错字交付缺 `>=1` 条负向/边界自测（仅 happy-path）或同类复发 `>=2` 次不升维判 P1。
   - **反乱审与低成本真 P1**：单轮 `≤5` 条，填改行数与月频（`>100` 行月 `<1` 次禁退）；**P2 必 `PASS` 记账**，`<1%` 假想放行；根因明 `<=30` 行无取舍真 P1 直修禁容忍（`S1226-172811`）。
5. **P0槽位①与分轨（`shu-ti-blind-review`）**：按槽填 `problems[]`（禁裸 `note`/P2 判退，P0 附 `root_cause_key`）；P0 同根因/无鉴证 `≤2` 轮报人禁容忍，前 P0 闭环新根因传 `prior_p0_closed=true` 走 `[director_p0_new_root_unlock]`（硬顶 4 轮）；P1 R3 总监裁 `[director_r3_unlock]`/`[tolerate_and_proceed]`，R4 报人；混合链含未重置 P0 禁容忍，R3 仅余 P1 时 1 轮前 P0 走 `[director_r3_unlock]`，≥2 轮传 `prior_p0_closed=true` 走 `[director_p0_new_root_unlock]`（缺报人）。
6. **质总主干兼统筹**：唯一质总；`≤3` 人 `35%/60%` 兼统筹，切只读切片、把关阶段 B 并汇总唯一 `dao review`，亲审守 Clean 与 A-5（`shu-ti-wave-foreman`）。

## 执行清单

1. 核入场：0 压缩冷盲只读、规定关口（禁草稿/半截）、齐 1 号槽 `boss_context_and_intent`（`≤30L`，0 辩解）；质总亲审核 Clean 与 A-5
2. 锁点/新骨架/小轻前置：互斥审定稿（不重审前序、禁口味）
3. S5a 审：抽验 QC 包（禁重跑 CTest），核双关/`require-ancestor`/`dao trace`（0 `MISMATCH`+降档）/`git diff`（0 越界/删断言/高爆面/Spike）、中大决策证据 `0/1/2`、UI 台账（`INCOMPLETE_UX_AUDIT`）及原则 3–4
4. S5b 终审：查胶水/死码/漂移/打包/覆盖稳定/泄密、IPD 深查（禁假配额）与主控回执/`交付体征`（`shu-ti-director-audit`）
5. 双侧护栏清 P2/`<1%`/口味；P0/P1 按槽位①填表退回（`≤5` 条），原会话分轨复核；`--name "质检·<名字>"` 落 `dao review` 放行

## AI 做不到的

推翻无基准审美/定案、绕过 P0 同根因 2 轮/硬顶 4 轮或 P1 4 轮升级、容忍真 P0 或替测跑真机，交人或测试岗。

## 做法

### 一、审计关口与底线速查表

|关口/面|必查硬点|依据卡|
|---|---|---|
|**锁点①②③/微/小**|① T1–T3；② T4 详设；③ 中大/`S5b` S3 4 项+5 维接缝（不重审）；微/小锁 SHA+阶段 B|`shi-code-think-flow`、`shu-code-seam-ratchet-preflight`|
|**S5a/轨迹言行**|`dao trace` 0 `MISMATCH`/`scale_downgrade`、`require-ancestor`、真数据/图、0 伪桩、`≥3` 次稳定、负向自测、UI 台账与 IPD 深查；禁重跑 CTest|`dao-code-truth`、`shu-code-worktree-merge`、`fa-code-verify`|
|**Diff/高爆/决策**|1 号槽核销（`GOLD_PLATING_SCOPE_CREEP`/`MISSING_VERBATIM_INTENT`）、6 类高爆实跑（`UNAPPROVED_BLAST_RADIUS`）、`/deslop`、决策/`0/1/2`、0 Spike/越界/删断言、安全并发|`shu-code-floor-guard-ratchet`、`fa-code-redteam`、`shu-code-security-audit-playbook`|
|**契约/DFX/视觉**|装配/多端 3 行齐口；高观测 0 吞错/刷屏；原则 3 硬伤与 `INCOMPLETE_UX_AUDIT`（禁口味）|`shu-code-four-tables-parity`、`fa-code-design-review`、`shu-code-ui-render-gate`|
|**S5b/发版/汇报**|胶水/死码/漂移/泄密、跨主版本 P0 `ERR_MAJOR_PROMOTION_UNAPPROVED`、汇报 `JARGON_OR_AMBIGUOUS_REPORT`、主控 `REPORT_MISREPRESENTATION`；场景 2 保 H5；只拦 P0/P1（`≤5`），P2 放行|`shu-ti-blind-review`、`shi-code-hotfix`、`shu-ti-director-audit`、`shi-code-team-release`|

## 做到什么算好

- 0 乱审/跳审/重审/越权/漏硬伤，0 拿 P2/1% 卡交付，冷盲分轨裁决。

## 为什么成立

测证「跑对」，审证设计/契约/安全/DFX/diff/发版与汇报洁净；互斥+P0槽位①+分轨守底线。

## 什么现象说明它可能错了

- 草稿乱审、重审锁点、评口味或纯算法逼 INFO：立停；签 `PASS` 爆硬伤/伪证/未批跨主版本/黑话汇报记失职。

## 来源与继承

- 承 `shi-code-team`（与 `shi-code-team-test` 分离，同构 `shi-ti-update-qa`）；v5–v22（DAO-083–139）。
