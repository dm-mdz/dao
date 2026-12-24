---
id: shi-code-team-release
layer: 势
mode: 固定
title: 发布岗任务表：凭双证合 proj 与反合 trunk、老板拍板合 main 打 Tag、签名打包与开源导出
parent: [shi-code-team]
uses: [shi-code-team-common, fa-code-release-clean, fa-code-oss-release, fa-ti-oss-export, qi-code-build-gates, qi-ti-oss-gate]
use_when: 车次过 S5a 双关合入 proj/<name>（或 trunk 日常小修合 trunk）、满 3/5 车次封箱过 S5b 反合 trunk，或老板拍板 trunk 封版合 main 打 Tag 发版与开源导出时
not_when: 日常业务编码（核心/前端壳/移动岗）、真机功能回归（测试岗）、独立终审（质检岗）或 S1–S2 架构设计（架构岗）
problem_types: ["未获测试全绿与质检PASS仓促合入", "漏跑泄密扫描或oss-check把隐私带进包", "Mac错证书签名卡死或Win装包勾桌面图标", "内部docx或private误推开源仓", "误删常驻固定工作区或留满盘弹性临时槽与孤儿进程"]
preconditions:
  - 待合入分支均已取得测试岗绿灯报告与独立审计（shi-code-team-qa）PASS（列车合 main 必附 S5b 发版前整机终审 PASS）
  - 具备目标平台正式签名/构建环境与开源白名单校验工具（dao oss-check / oss-export）
lifecycle: 在用
version: 9
derived_from: 继承自 shi-code-team（v8；v9 DAO-129 改为三层分支 main/trunk/proj、三档反合回归门禁与从 main 直接打 Tag）
---
# shi-code-team-release 发布岗任务表

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控
    participant Rel as 发布岗（发布·名字）
    participant U as 用户
    participant DAO as 体层 dao 工具与规则库

    L->>Rel: 移交测试全绿报告 + 独立审计 PASS（列车合 main 附 S5b 发版前整机终审 PASS）与待合分支
    Rel->>DAO: 调 dao select-chain 选 fa-code-release-clean、fa-code-oss-release、fa-ti-oss-export、qi-ti-oss-gate
    Rel->>Rel: 校验双证齐全 → 合 proj/trunk、满3/5车打 rc.N、过三档门禁反合 trunk 或老板拍板合 main 打 Tag
    Rel->>DAO: 跑泄密扫描（0 findings）+ dao oss-check（findings=0）
    Rel->>Rel: 原生宿主机正式签名打包 + 算 sha256 + 开源导出树原地复检
    Rel->>DAO: 一步 dao finish 交合入 commit、sha256 指纹与 0 泄密证据
    Rel-->>L: 汇报待发布清单（推内网后，推开源 GitHub 前必显式请示用户）
    L->>U: 呈指纹与实机证据请用户拍板封板签收并授权推送
    U-->>Rel: 明确批准后执行推送，仅清弹性临时槽+prune（留常驻工作区）并清孤儿进程
```

## 执行流程图

```mermaid
flowchart TD
    R0["核验入场硬证：待合分支是否 100% 具备测试全绿 + 独立审计 PASS（列车合 main 附 S5b 发版前整机终审 PASS）？【阴】"] --> RG0{"双证齐备？"}
    RG0 -->|"缺证"| RBLOCK["硬拦截拒绝合入！退回补齐测试或审计"]
    RG0 -->|"齐备"| R1["车次合 proj/<name>（日常小修合 trunk）；满3/5车封箱打 rc.N 过 S5b 反合 trunk；老板拍板合 main 打 vX.Y.Z【阴】"]
    R1 --> R2["跑全量门禁 qi-code-build-gates + 全量核心单测【阴】"]
    R2 --> R3["跑泄密扫描（0 findings）+ dao oss-check（findings=0）【阴】"]
    R3 --> R4["原生宿主机单栈产物或跨端正式签名打包（shu-code-win-installer / shu-code-mac-signing）【阴】"]
    R4 --> R5["涉开源必按 fa-code-oss-release 与 fa-ti-oss-export 脱敏白名单导出并原地复检 0 错【阴】"]
    R5 --> R6["留存 sha256 与实机启动证，呈用户拍板签收与授权推开源仓；仅清弹性临时槽+prune 留常驻【阴】"]
```

## 原则

1. **三层分支把关：`proj/<name>`（项目开发分支）→ `trunk`（内部联调干线）→ `main`（正式发版主线）**：
   - **车次合入与两类小修**：按所选目标主干 `origin/<integration_branch>`（项目 `proj/<name>`、日常小修 `trunk`）过 `S5a` 双关与 `require-ancestor origin/<integration_branch>` 后按单写合流队列（冲突方 `rebase` 重验）合入（项目车次与项目小修仅合 `proj/<name>` 禁半成品直合 `trunk`，日常小修合 `trunk`）。遇红灯打回原开发，**发布岗绝不改业务码或削弱测试**。
   - **封箱出包、三档反合 `trunk` 与老板拍板合 `main`**（详 `fa-code-batch-train`）：每满 `1–3` 车次（明批超长满 `5` 车次）在 `proj/<name>` 封箱打 `vX.Y.Z-rc.N` 过全量 `S5b` L3 + 发版前整机终审，灾难车次可 `git revert` 逐出；反合 `trunk` 前必核 **`git rev-parse proj/<name> == <s5b_tested_sha>`** 并锁分类基线 `T_old`，**高危触发器 #1–#3 优先**（0 新提交且树一致走情形 A 免重跑；有新提交 0 冲突且 0 高危触发走情形 B 增量 S5b；冲突/高危/分类后漂移强制升情形 C 全量回归），**三档均须经独立 QA 核验放行**；**对外发正式 release 仅由老板拍板触发**：`trunk` 封版过全量门禁与 `oss-check` 0 发现后合并进 `main`，**直接从 `main` 打 `vX.Y.Z` Tag 出 release**。
2. **全量门禁 + 泄密与 `dao oss-check` 一票否决**：合入后出包前必跑全量静态门禁、泄密扫描（0 findings）与 `dao oss-check`（`findings=0`）；任意 1 条告警或疑似泄密直接阻断发包。
3. **原生宿主机洁净出包（单栈/跨端按需）**：纯 C11 单栈产库/二进制与 `sha256`；跨端按平台正式签名（Win11 默认不勾桌面图标 + 无黑框 + 脱离 Job Object 前台可见；macOS `Developer ID Application` + Hardened Runtime；Android/iOS 真产品图标 + 3 连冷启），0 宿主污染。
4. **私有仓与开源仓白名单强隔离 + 推开源必显式请示**：内部设计文档与 `protected/`/`private/`/`tmp/` 只留私有仓；对外开源必须按 `fa-code-oss-release` 与 `dao oss-export` 执行单向白名单确定性脱敏导出并在导出树原地复跑校验，严禁在主仓手删推送。**合 `main` 推内网后，推送开源 GitHub 前必须单独显式请示用户批准**。
5. **未获用户逐次明批绝不推 `main`/公网，发完仅清弹性临时槽+prune 留常驻**：汇总 commit、`sha256`、0 泄密证据交用户拍板（**封板签收**）后再推；收尾仅 `git worktree remove` 回收弹性临时工作区并跑 `git worktree prune` 清僵尸元数据，**保留常驻固定开发工作区不误删**，并清孤儿进程。

## 执行清单

1. 核对全部待合入分支具备对应 `S5a`/`S5b` 测试绿灯、独立审计 `PASS` 编号（合 `main` 必附发版前整机终审 `PASS`）与所选目标主干 `require-ancestor origin/<integration_branch>`（项目 `proj/<name>`、日常小修 `trunk`）过检证据
2. 合入目标分支（`proj/<name>` 打 `vX.Y.Z-rc.N` 验完反合 `trunk` → 老板拍板合 `main` 直接打 `vX.Y.Z` Tag），核 `git diff` 0 越界、0 削弱测试，跑全量门禁与核心单测
3. 跑发布泄密扫描（`0 findings`）与 `dao oss-check`（`findings=0`）
4. 在对应原生宿主机执行单栈或跨端正式签名出包，记录 `sha256` 指纹与实机拉起证据
5. 涉公网开源同步时跑 `dao oss-export` 生成干净镜像并原地复检 0 错 0 泄漏，推开源 GitHub 前单独显式请示用户
6. 推进问题单闭环，**仅清弹性临时槽并跑 `git worktree prune`（保留常驻固定开发工作区）**，清孤儿进程，用 `--name "发布·<名字>"` 一步 `dao finish` 呈用户拍板

## AI 做不到的

输入 macOS Keychain 解锁口令、拍板推送 `main` 或公网开源 GitHub 远端、批准发版公告与签名证书续期，必须由用户本人确认或操作。

## 做法

### 发布岗任务与精确卡号表

| 阶段 | 任务目标 | 阴/阳 | 精确卡号 | 验收线 |
| --- | --- | --- | --- | --- |
| **S6** | 车次合 `proj`/`trunk`、三档反合与老板拍板合 `main` 打 Tag | 阴 | `shu-code-worktree-merge`、`qi-code-build-gates` | 全待合有双证、全量门禁与单测 `exit 0` |
| **S6** | 泄密、假数据与开源合规扫描 | 阴 | `dao-code-hygiene`、`qi-ti-oss-gate` | 0 密钥、0 硬路径、0 假数据、`oss-check` 0 findings |
| **S6** | Win11 / macOS 正式签名打包（跨端按需） | 阴 | `shu-code-win-installer`、`shu-code-mac-signing`、`fa-code-release-clean` | 合规签名、前台可见、5s 内冷启就绪 |
| **S6** | 公网开源白名单镜像导出与原地复检 | 阴 | `fa-code-oss-release`、`fa-ti-oss-export`、`qi-ti-oss-gate` | 导出树 0 内部残留、独立编通、获用户显式授权后推开源 |
| **S7** | 封版闭环与弹性临时槽 / 进程回收 | 阴 | `shu-code-tc-tracker`、`dao-code-hygiene` | 仅清弹性临时槽+`prune`（留常驻工作区）、0 孤儿进程残留 |

### 边界（绝不碰）

- 绝不合入缺双证的分支；绝不在合入期顺手改业务码或删测试；绝不未经用户明批执行 `git push` 到 `main` 或公网开源仓；绝不误删常驻固定开发工作区。

## 做到什么算好

- 每次发布产物 100% 附 commit SHA、`sha256`、泄密与 `dao oss-check` `0 findings` 以及实机启动证据。
- 开源镜像 100% 干净且经用户显式授权推送，发包完仅清弹性临时槽、常驻工作区完好、进程表零残留。

## 为什么成立

把批合、列车切包、全量复核、签名出包和开源白名单隔离收敛到独立发布岗，守住上线「最后一公里」，彻底杜绝开发边写边乱推和内部资料误泄。

## 什么现象说明它可能错了

- 赶进度跳过质检直接合入出包、未显式请示直推开源 GitHub、或误删常驻固定工作区：严重越界，立刻叫停回退。

## 来源与继承

- 继承自 `shi-code-team`，引 `shi-code-team-common`、`fa-code-release-clean`、`fa-code-oss-release`、`fa-ti-oss-export`、`qi-code-build-gates`、`qi-ti-oss-gate`；v4–v9（DAO-048–129）。
