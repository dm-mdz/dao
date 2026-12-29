---
id: shi-code-team
layer: 势
mode: 固定
title: 软件研发团队分工总纲：三层四维角色、独立串联集成、4 层分轮测试与全关口独立审计
parent: []
uses: [shi-code-workflow, fa-code-table-map, shi-ti-base-roles, shi-ti-base-common, shu-ti-wave-foreman, shu-ti-acceptance-terms]
use_when: 软件研发项目开期定阵型、划定目录写边界、启用独立串联集成岗、组织车次合入与列车发版收口验收时
not_when: 视频制作团队分工（走 video-flow）；长篇小说分工（走 novel-flow）
problem_types: ["小型任务配重管理层或大型任务缺横向串联", "多岗位改同一分支互相覆盖", "测试与审计混岗导致规则打架", "草稿原型或写码半截乱拉审计内耗", "跨主机越界编iOS或总控埋头写码断联"]
preconditions:
  - 已读体层四维基线（shi-ti-base-roles / shi-ti-base-common）与研发施工通规（shi-code-team-common）
  - 已明确项目形态（纯 C11 单栈或跨端多栈）、车次规划与固定工作区目录边界
lifecycle: 在用
version: 20
derived_from: dao 0.2.1 研发分工总纲（v15–v20 DAO-122–148 10s 老坑棘轮、4 项硬拦与三档版本 1:1）
---
# shi-code-team 软件研发团队分工总纲

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控（老板助理）
    participant Arch as 领域架构师（本域想+做）
    participant Exec as 开发池（L1单测）
    participant Int as 串联集成岗（≥3域按需L2a）
    participant Test as 测试岗（QC：L2b集成+L3验收）
    participant QA as 审计/质检岗（QA：互斥只读）
    participant Rel as 发布岗
    participant DAO as 体层 dao 工具与规则库

    L->>DAO: 核 shi-ti-base-roles 4 档甜点表（常态≤5/7，明批冲刺≤9）
    L->>Arch: 按域直连领域架构师出原型、详设与《业务链路装配表》（草稿半截不审）
    Arch->>QA: 锁点①②定稿交用户前各过 1 次互斥设计审计（不重审前序、禁评无基准审美）
    L->>Test: S3 前置细粒度用例与复跑框架（shi-code-team-test）
    Test->>QA: 锁点③前审 T5 任务书与 T6 用例（不重审锁点②）
    Arch->>Exec: 冻结跨域契约后下发四段式车厢派单（写码半截禁拉审计）
    Exec->>DAO: 按 shi-code-team-common 固定工作区跑 L1 单测并用 select-chain 选卡
    Exec-->>Int: L1 全绿交付不可变快照清单与指纹（单/双域由架构师兼 L2a）
    Int->>Int: ≥3 域复杂集成走 shi-code-team-integrate 跑 L2a 联调与 0 孤儿贯通
    Int-->>L: 端到端整机贯通 + floor-guard 0 ERROR
    L->>Test: 跑 S5a 车次定向 L2b → S5b 列车全端 L3 验收（一/二轮零替身封版）
    Test-->>Arch: 域内缺陷第 1 轮直通对应领域架构师闭环（小型任务直打原开发）
    Test-->>L: 本车次/封箱测试 100% 全绿
    L->>QA: 同单/同批 1 次 0 压缩审（常驻 Clean 优先；列车发车前补发版前整机终审）
    QA->>DAO: 按 shu-ti-blind-review 落 dao review（按 `shu-ti-blind-review` 分级裁决、禁改无基准审美）
    QA-->>L: 签发审计 PASS
    L->>Rel: 走 shi-code-team-release 合 proj/trunk/main、签名打包、oss-check 与封板签收
```

## 执行流程图

```mermaid
flowchart TD
    G0["薄主控拿到已确认研发目标与项目偏好包【阴】"] --> G1{"按 4 档甜点表定阵型与测试裁剪"}
    G1 -->|"小型任务：1岗 + ≤2文件"| G2["直派 1 人：10–30 行简设 → S3 前置三合一轻量审 → L1 单测+真验 → S5 收尾 1 轮独立审"]
    G1 -->|"轻通道：2–8文件"| G2B["轻通道（禁引擎/顶层契约/跨端状态机）：简设 → S3 前置轻量合审 → 续聊开发单测直验 → S5 唯一代码审"]
    G1 -->|"中型常规：2–3岗/动核心"| G3["锁点①②合审 + S3 独立QA锁点③审 + 1–2位领域架构师直管想+做(兼L2a) + 独立 QC(L2b+L3) → S5 唯一代码审"]
    G1 -->|"大型任务：≥4模块/多车次/≥3对接"| G4["锁点①②③互斥审计 + 常态2–3位(重型≤4位)领域架构师+冻结契约（≥3域按需串联） + 完整 4 层多轮测试"]
    G3 --> G5["落盘《业务链路装配表》，常驻并发≤5/7（明批冲刺≤9），大型任务小修走独立小修直合 trunk"]
    G4 --> G5
    G5 --> G6["L1 单测 → L2a 联调贯通 → S5a 车次 L2b → S5b 列车 L3 验收一/二轮全绿【阴】"]
    G6 --> G7["每车次全绿 0 压缩 shi-code-team-qa 审（常驻 Clean 优先，分级裁决）；列车发车前补发版前整机终审【阴】"]
    G7 --> G8["shi-code-team-release 满3/5车封箱验完反合 trunk，老板拍板合 main 打 Tag 出包【阴】"]
    G2 --> G9["按 shu-ti-acceptance-terms 硬口径交账"]
    G2B --> G9
    G8 --> G9
```

## 原则

1. **三层四维治理、组织弹性上限与双池双条件分工**：承接体层三层四维骨架、双池编制（常驻禁退/弹性用完即退/连 `≥ 2` 批晋升）与二级双条件分流（高上下文架构师降常规编码并做产后设计一致性把关、轻职能 `≤ 3` 人组长主干兼统筹，详 `shi-ti-base-roles`、`shu-ti-wave-foreman`）。
   - **研发流组织弹性上限**：常态设 `1–3` 位领域架构师；重型多车次峰值按 `fa-code-batch-train` 经授权可扩展至 **`≤ 4` 位领域架构师**各管己线，**测试负责人与质检负责人全局各唯一 1 人**（忙时仅扩下属执行员），每位二级负责人直管建议 `≤ 7` 人、硬上限 `≤ 9` 人；动态活跃并发仍受 `fa-ti-orchestrate` 甜点双模式（Mode A `5/7`、明批冲刺 `≤ 9`、重构建 `≤ 2`）约束。
   - **全档禁 0 审计**：小型任务（`≤ 2` 文件）与轻通道（`2–8` 文件，禁引擎/顶层契约/跨端状态机）均须 10–30 行简设 → S3 前置合审 → 单测真验 → S5 收尾独立审；**分档永不裁设计、测试、真验与禁跳审，禁薄主控代设计岗**。
2. **8 个清晰岗位**：**`领域架构师`**（`shi-code-team-arch`，本域详设契约、产后设计一致性把关与带队）；执行线 `核心`（`shi-code-team-core`）、`前端壳`（`shi-code-team-fe`）、`移动`（`shi-code-team-mobile`）、`≥ 3` 域按需 **`串联集成`**（`shi-code-team-integrate`）与 `发布`（`shi-code-team-release`）；监督线 **`测试（QC）`**（`shi-code-team-test`，唯一测总领队、域内缺陷直通架构师）与 **`审计/质检（QA）`**（`shi-code-team-qa`，唯一质总领队、首选常驻 Clean）。纯 C11 启 `架构/核心/测试/质检/发布`。
3. **四段式派活、按车次共享工作区（`5/7`）与模型中立**：① 目标、刻意省略项与**双标调度与规模（`expected_scale`/`parent_task`，第 X 车次与 A/B/C 车厢继承真实体量禁降档，详 `fa-code-batch-train`）**；② 零重叠白名单、**1 项目 1 共享开发支 + 1 车次 1 共享 worktree（联动上限 `1+3/5+1=5/7`，不硬死 `<=5`，禁按人/单/返修/SHA 增殖）**、三层分支（`main`/`trunk`/`proj/<name>`）5 步双关与单写合流队列、两类小修锚点及内网 RC 4 锁（详 `shu-code-worktree-merge`，永久禁直推 `main`/公网）；③ 在途 `[tiny-hotfix]` 守 `shu-ti-boundary-whitelist`（工头亲改零自审），模型按配额动态定档禁私切，宽泛授权附 4 字段《明确放行令》（`shu-ti-handoff`）；④ 验收命令与 `≤ 20` 行电报体回报。
   - **引擎 4 项机械硬拦（`DAO-142`）**：研发流由 `yong/code-flow/config.toml` `[gate]` 与 `.githooks/commit-msg` 1.5s 左移查单机械护栏（`GATE1`..`GATE4`，含合流/发布交账 `prunable==0` 核销，正本见 `qi-code-build-gates` 做法·五与 `fa-code-branch-issue-merge`）。
4. **4 层分轮测试与全关口独立审计（唯一正本指针）**：
   - 测试守 **L1 单测（开发）→ L2a 联调（架构/按需串联）→ S5a 车次定向 L2b（QC）→ S5b 列车全端 L3 验收与 `doubles=none` 封版（QC）**（细则见 `shi-code-team-test` 与 `fa-code-verify`）；多物理机按设备并发分片、测完即释（`shu-code-cli-multidevice-qa`），合入 RC 前加挂 `<10–30s` 真机老坑门禁棘轮（`shu-code-floor-guard-ratchet`，绝不替代 `L3-live`）；
   - 全部审计关口（禁跳审、3 类免审、锁点①②③互斥审、S5a 车次代码审、S5b 发版前整机终审、4 类作业场景对齐、常驻 QA Clean 解耦、双侧护栏、客观规格偏离与 DFX/反浅表 P1 必拦、分级裁决）以 **`shi-code-team-qa`** 与 **`shu-ti-blind-review`** 为唯一正本，严禁在本卡重复抄写。
5. **跨主机各守原生边界**：macOS 签名与 iOS 真机部署固定派绑定 Mac 的宿主机；重构建错峰执行。

## 执行清单

1. 按 4 档甜点表与 `fa-code-batch-train` 车次规则定岗位阵型（常态 `1–3` 域架构师，重型经授权 `≤ 4` 位；唯一测/质总；常态并发 `≤ 5/7`、明批冲刺 `≤ 9`）
2. 直连领域架构师（草稿不审）过锁点①②③审；开工前冻契约、落《业务链路装配表》与四段派活单
3. 核开发在车次共享工作区（`5/7`）严守 `shu-code-worktree-merge` 5 步双关与不可变快照交接（禁未过双关提前合 `trunk`、禁直推 `main`/公网、禁私改受控底座与既有测试）
4. 领域架构师（完成产后设计一致性把关）或 `≥ 3` 域按需 `shi-code-team-integrate` 过 L2a，交 `shi-code-team-test` 跑 S5a/S5b 实测（域内缺陷直通对应架构师）
5. 全绿后由 `shi-code-team-qa` 冷盲审（常驻 Clean 优先，核 0 未授权源码升版并按分级裁决：P0 连败 2 轮报老板、P1 第 3 轮交总监/第 4 轮报老板、P2 放行；满 3/5 车次封箱补整机终审），凭 PASS 派 `shi-code-team-release` 合入 `proj/<name>`（内测非 `rc`，日常小修合 `trunk`）、封箱反合 `trunk` 打 `vX.Y.Z-rc.N` 并仅在用户批准合 `main` 打 `vX.Y.Z` Tag 时升源码版本号封板
6. 收官核四账与 `dao model-stats` 交用户拍板

## AI 做不到的

增设长期岗位、授权扩至 4 位领域架构师、推翻已锁架构与无基准审美、改老测试预期、推 `main`/公网、2 轮审计分歧、特批冲刺 `≤ 9` 与切模型，须用户决定。

## 做法

### 软件研发岗位全景与目录边界表

| 岗位 | 维度 | 形态 | 核心职责与独占目录边界 | 岗位卡 |
| --- | --- | --- | --- | --- |
| **领域架构师** | 设计+带队 | 必选（常态 `1–3`，重型 `≤ 4`） | 本域详设、白底 `.html` 原型、契约/装配表、产后设计一致性把关、派活与直收 QC 域内缺陷 | `shi-code-team-arch` |
| **核心** | 执行线 | 必选 | `src/`、`include/`、L1 单测与经批上游底座 | `shi-code-team-core` |
| **前端壳** | 执行线 | 跨端 | `shell/`、`ui/`、协议 TS 包、`plugins/` 与 L1 单测 | `shi-code-team-fe` |
| **移动** | 执行线 | 移动 | `mobile/`、FFI、Android/iOS 工程与 L1 单测 | `shi-code-team-mobile` |
| **串联集成** | 执行线 | `≥ 3` 域按需 | L2a 跨端联调、协议对账与 0 孤儿端到端链路 | `shi-code-team-integrate` |
| **测试（QC）** | 监督线 | 必选（全局唯一测总） | S3 用例、S5a/S5b 实测（不改码；`≤ 3` 人组长主干兼统筹，缺陷直通架构师） | `shi-code-team-test` |
| **质检（QA）** | 监督线 | 必选（全局唯一质总） | 前置/锁点/S5a 代码审与 S5b 发版前整机终审（常驻 Clean 优先；组长下场守 Clean+零自审；P0 连败 2 轮报老板、P1 R3 总监裁决/R4 报老板、P2 放行） | `shi-code-team-qa` |
| **发布** | 执行线 | 必选 | 凭双证合 `proj`/`trunk`、满 3/5 车封箱出包与反合、老板拍板合 `main` 打 Tag、开源导出与封板 | `shi-code-team-release` |

## 做到什么算好

- 小型任务轻快、大型任务纵切无代理、0 文件冲突/0 削弱测试/0 乱审；100% 合入经 L1→L2a→S5a/S5b 全绿→独立 QA `PASS`（列车发车前过发版前整机终审）。

## 为什么成立

纵切领域架构师去传话损耗，把 4 层实测（QC）与互斥只读审计（QA）归位唯一正本，兼顾多车次吞吐、架构连贯与把关刚性。

## 什么现象说明它可能错了

- 单文件拆 4 岗或借小型/轻通道 0 审计、砍设计/真验、核心走轻通道、薄主控代设计：违反禁跳审与反浅表铁律，立停补齐。
- 草稿/半截拉审、审计翻盘无基准审美或两岗撞改同文件：违审计红线或车厢白名单未划清。

## 来源与继承

- 研发团队根势（`parent: []`），直挂 `common/arch/test/qa/release`（5 张）；`core/fe/mobile/integrate` 挂 `shi-code-team-common` 下（4 张）；v4–v18（DAO-098–142）。
