---
id: shi-ti-update-qa
layer: 势
mode: 固定
title: 体·质检岗位卡：复用 code-flow 护栏，聚焦大改 U1 详设前质检与 U4 地基终审
parent: [shi-ti-update-roles]
uses: [shi-ti-update-common, fa-ti-judge, fa-ti-revise, shu-ti-blind-review, qi-ti-oss-gate]
use_when: 实质框架升级进入 U1 前置审（大型升级/封版白板完整只读审，或中小实质升级前置三合一轻量审，合一不重审），或整车次体·开发与体·测试全绿后进入 U4 唯一独立终审时
not_when: shu-ti-blind-review 定义的三类零行为变更免审（纯只读/纯注释格式/单行错别字）；白板草稿迭代期或开发中途（严禁乱审）；代替体·测试跑功能用例；修改源码或卡片
problem_types: ["借中小升级跳过全部前置审或收尾审导致 0 审计裸奔", "草稿期或开发中途频繁乱审", "漏放锁绕过、自批自写、兼容破坏或开源泄密", "拿 P2 或 1% 假想特例卡停交付超过 2 轮"]
preconditions:
  - 已达规定关口前提：实质升级 U1 定稿/封版白板/前置三合一轻量审前，或 U3 体·测试已交齐全部绿灯实测证据
  - 本会话为未参与本车次设计与开发的全新 0 压缩只读会话
  - 已读 shi-ti-update-common 与默认必装 code-flow 审计护栏基线
lifecycle: 在用
version: 15
derived_from: dao 0.2.1 体·质检岗位势卡；v11–v14（DAO-128/147/149/150）；v15（DAO-151/S1228-233202）规则取代型升级U4接入STALE_CONFLICT/DIAGRAM_DRIFT P1门禁（纯新增/错字/私包/修Bug豁免）
---
# shi-ti-update-qa 体·质检岗位卡

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控
    participant Q as 体·质检（全新0压缩只读）
    participant Owner as 体·设计 / 体·开发
    participant DAO as 体层 dao 工具与规则库

    alt 关口 1：实质升级 U1 前置审（合一不重审，防 0 审计）
        L->>Q: 大型/封版白板交详设与矩阵；中小实质升级交改点/边界/验证法三合一轻量审
        Q->>Q: 核口径一致、契约边界、兼容、锁与开源边界（禁翻盘方向与审美）
    else 关口 2：U4 整车次测试全绿后唯一独立终审
        L->>Q: 交详设、diff 与体·测试全绿一手报告
        Q->>DAO: 查 dao trace 言行对账并核 5 大常驻地基命门、改卡有损压缩与规则取代 STALE_CONFLICT/DIAGRAM_DRIFT P1
    end
    Q->>Q: 复用 shu-ti-blind-review 与 code-flow 双侧护栏（只拦真 P0/P1、P2 放行）
    opt 发现真 P0/P1（≤ 5 条）
        Q-->>L: 按 P0 槽位① 填表打回，原会话复核（按 shu-ti-blind-review 分轨裁决）
    end
    Q->>DAO: 落账 dao review 输出 review_ref 供 U5 approve 使用
```

## 执行流程图

```mermaid
flowchart TD
    UQ0["核入场硬前提：全新 0 压缩只读 + 绝非草稿/开发中途乱审【阴】"] --> UQM{"进入哪道关口？"}
    UQM -->|"实质升级 U1（大型完整/中小三合一轻量）"| UQD["审口径一致、改点/契约边界、兼容、锁与验证法（合一不重审）【阴】"]
    UQM -->|"U4 测试全绿后"| UQF["查 dao trace + 核锁/批写/内存并发/兼容/同步关联/开源防泄 + 有损压缩 + 规则取代 STALE_CONFLICT/DIAGRAM_DRIFT【阴】"]
    UQD --> UQ3["复用 code-flow 与 shu-ti-blind-review 双侧护栏自检【阴】"]
    UQF --> UQ3
    UQ3 --> UQ4{"存在真 P0/P1？"}
    UQ4 -->|"无（仅 P2）"| UQ5["PASS 放行（P2 记账不卡停），落 dao review 输出 review_ref"]
    UQ4 -->|"有（≤5 条）"| UQ6["按 P0 槽位① 填表送修 → 原会话复核（P0 同根因2轮/新根因鉴证硬顶4轮 / P1 R3总监/R4报人）"]
```

## 原则

1. **通用双侧护栏、反过度工程双向把关与封口纪律**：
   - 通用盲审纪律（全新 0 压缩只读、先核 `dao trace`、双侧护栏、单轮 `≤ 5` 条真 P0/P1、P2 放行、退回走 P0 槽位① 与分轨裁决、禁翻盘已拍板决策）全按 `shi-code-team-qa` 与 `shu-ti-blind-review` 执行。
   - **规模档位与 3D 甜点双向护栏（`S1228-210817`/`212158`）**：`small` 按**核心逻辑复杂度**判定（单一规则/命名修复即便触发 `> 3` 个同步文件仍归轻流程 `small`，免重 U1、QC+QA 合一趟）；既拦违规降档也拦小改强拉重仪式。U1 核 `fa-ti-adversarial-doubt` 4 行设计表与 3D 回归（缺表/削门禁判 P1，轻活免）。
2. **防 0 审计与唯二合法关口（3 类免审见 `shu-ti-blind-review`）**：
   - **关口 1 · U1 三件套合一审（禁沾 U0 草稿）**：U0 白板归独立只读 `体·设计`，`体·质检` **仅守 U1 三件套合一审与 U4 终审**；实质多逻辑 `≥ 5` 文件/新接口/改道法/跨流/封版白板走完整只读审，其余中小实质升级走前置三合一轻量审；《明确放行令》无权推翻草稿禁审；
   - **关口 2 · U4 测试全绿后唯一终审**：定向实测全绿后唯一终审，核 `dao trace` 与 `scale_downgrade` 标红项；U1/U4 严守两段式冷盲，定级前对照 1 号槽 `boss_context_and_intent`（`≤ 30` 行，0 辩解，`shu-ti-handoff`）。
3. **结构化填表落账 `dao review`**：退回必按 `shu-ti-blind-review` P0 槽位① 填 `problems[]` 分级（禁裸 `note` 退回，禁 P2 判退回）；评价号直接作为 U5 `dao approve` 的 `review_ref`。

## 执行清单

1. 核验全新 0 压缩只读，且属「U1 三件套齐备合一审/中小三合一轻量审」或「U4 测试全绿后」（绝非 U0 草稿，拒收越权放行令）
2. U1 核口径一致、4 行客观设计表/3D 回归（轻活免）、契约边界与验收矩阵；U4 先核 `dao trace` 言行对账（含 `scale_downgrade` 标红项）、体·测试一手实测日志与封箱可核 `[scheduler-brief]`（`shu-ti-dynamic-scheduler`，小单免），定级裁决前对照薄主控交接的 1 号槽 `boss_context_and_intent` 对齐老板原意与项目语境
3. 逐项排查 5 大常驻地基命门（锁与批写、内存并发、向后兼容、同步与关联守卫、开源防泄）及「设计独立性与反浅表倒查」，改卡/瘦身车次加核有损压缩；规则取代型升级加核 `STALE_CONFLICT / DIAGRAM_DRIFT` P1（纯新增/修错字/私包/修 Bug 豁免）
4. 过双侧护栏清掉 P2（必 `PASS` 记账）；真 P0/P1 按 P0 槽位① 填 `problems[]` 退回（≤ 5 条，P0 附 `root_cause_key`，前 P0 闭环新根因传 `prior_p0_closed=true`），原会话按 `shu-ti-blind-review` 分轨复核落账 `dao review`

## AI 做不到的

推翻用户已拍板架构/规则决策、绕过 P0 同根因 2 轮/硬顶 4 轮或 P1 R4 升级，或私自放行/容忍真 P0，必须交用户拍板。

## 做法

### 一、体·质检 5 大常驻地基命门 + 改卡车次有损压缩核对表

| 核查面 | 一眼必查的框架硬问题 |
| --- | --- |
| **锁与批写分离** | `dao lock` 能否被 MCP/工具绕过？`approve`/`write` 是否防住自批自写与主控越界写盘？ |
| **内存与并发** | C11 分配释放是否配对？文件锁、原子安装与多流句柄释放是否干净？ |
| **向后兼容** | 既有历史账本、配置与 CLI 参数是否 100% 兼容不崩？ |
| **同步与关联** | 全流 `check`、`test_dao_sync_guard`、`dao couple-check` 与 Mermaid 卡号是否零漏改？ |
| **开源防泄** | `public` 是否 100% 领域中性，导出树原地复检是否 0 错 0 泄密？ |
| **有损压缩与冷读零歧义核对**（改卡/瘦身/合并车次必触发，`S1228-184139`） | 先跑 `dao couple-check --diff-fidelity` + 核 U2 四选一处置码 + **抽 1–2 条最重瘦身并逐条做陌生 AI 冷读零歧义检验**：凡为凑字节删减触发前提、豁免边界、精确字段/命令名、正反例或致全新无前情 AI 可读出第二种理解、或蒸发 `fa-ti-revise` 6 类硬核，一律判 **P1 退回**（要求补全细节或拆卡，绝不以歧义换字节）。**反过激护栏**：仅删纯废话、卡内重复表或已下沉 C11 说明且冷读零歧义的放行；体积门禁详 `qi-ti-dao-engine`，禁拿 P2 卡停。 |
| **设计独立性、4 行设计表与 `[scheduler-brief]` 逆向核查**（U1/U4 必查） | U1 动引擎/配置/顶层道法/实质多逻辑跨层大改，倒查独立 `体·设计` 详设（禁主控代写）、`shi-ti-update-design` 4 项硬锚点与 `fa-ti-adversarial-doubt` 4 行设计表/3D 回归（缺独立设计、无旧账或削门禁判 **P1**，道法/引擎无独立设计判 **P0**；`S1228-210817` 单逻辑同步 `> 3` 文件属轻流程 `small` 免 4 行表与重详设，纯 `≤ 2` 卡走 `shi-ti-update-flow` 轻通道）。封箱倒查可核 `[scheduler-brief]`（`shu-ti-dynamic-scheduler`，小单免）：**仅凭确凿账本/WT 造假判 P0 `REPORT_MISREPRESENTATION`**；实证挂死未救或有待办 0 预派无刹车/豁免判 **P1**。 |
| **规则取代防脑裂与 Mermaid 一致性核查**（`DAO-151` / `S1228-233202`） | 仅在升级**取代**既有规则、数字阈值、权限条款或工作流步骤时触发（**纯新增独立卡、修错字、私有包更新、单点 Bug 修复 100% 豁免防过激**）：核对 U1 《旧口径与流程图清账表》并抽验全仓 `git grep`，凡检出未显式豁免跟踪的旧口径/旧数字残留，或改了流程/阶段正文却未在同提交同步更新同卡 Mermaid 时序/流程图，直接判 **P1（`STALE_CONFLICT / DIAGRAM_DRIFT`）** 退回补齐。 |
| **双硬门禁与负向自测核查**（`DAO-189`） | ① **Gate 1（P0 一票否决 `ERR_MAJOR_PROMOTION_UNAPPROVED`）**：未经独立多项目实测且无当轮老板 `settled`（含 `MAJOR_PROMOTE_APPROVAL:v<from>->v<to>`）试图切主线大版本或覆盖生产主线二进制直判 P0；② **Gate 2（P1 `JARGON_OR_AMBIGUOUS_REPORT`）**：对人汇报草稿跑 `dao check-prose --strict`，命中黑话/未发版称上线/返修称微修/代号墙退改；③ **负向自测证伪（P1）**：非只读编码单须含 `≥1` 条真实负向/边界自测证据，仅测正常路径即退补。 |

## 做到什么算好

- 大型升级在 U1 提前排雷、纯文档轻量通道轻装直通、0 例 0 审计裸奔；U4 测通后唯一终审结构化填表并按 `shu-ti-blind-review` 分轨裁决（P0 同根因 2 轮/新根因鉴证硬顶 4 轮、P1 R3 总监裁决），0 漏放地基雷、0 裸退、0 乱卡 P2，输出清晰 `review_ref`。

## 为什么成立

把通用盲审护栏与 3 类免审统一收敛到 `code-flow` 与 `shu-ti-blind-review`，本卡只锚定「U1 前置 + U4 框架 5 大常驻地基命门与改卡车次有损压缩核对」，既不重不漏又零口径漂移。

## 什么现象说明它可能错了

- 动引擎大架构跳过 U1 质检导致 U2 大返工，中小实质升级 0 审计直出，或草稿/写码半截乱拉质检：未按唯二关口与 `shu-ti-blind-review` 分流。

## 来源与继承

- 挂在 `shi-ti-update-roles` 下，引用 `shi-ti-update-common`、`fa-ti-judge`、`fa-ti-revise`、`shu-ti-blind-review`、`qi-ti-oss-gate`，通用审计护栏复用默认必装 `code-flow`（`shi-code-team-qa`）；v8–v10（DAO-105–120）。
