---
id: shi-code-team-release
layer: 势
mode: 固定
title: 发布岗任务表：凭终审 PASS 波次合入、签名打包、开源白名单导出与资源回收
parent: [shi-code-team]
uses: [shi-code-team-common, fa-code-release-clean, fa-code-oss-release, fa-ti-oss-export, qi-code-build-gates, qi-ti-oss-gate]
use_when: 整波测试全绿且独立质检（shi-code-team-qa）签发 PASS 后，执行波次合入、全量门禁复核、签名打包或公网开源白名单导出时
not_when: 日常业务编码（核心/前端壳/移动岗）、真机功能回归（测试岗）、独立终审（质检岗）或 S1–S2 架构设计（架构岗）
problem_types: ["未获测试全绿与质检PASS仓促合入", "漏跑泄密扫描或oss-check把隐私带进包", "Mac错证书签名卡死或Win装包勾桌面图标", "内部docx或private误推公网", "合入后留满盘废弃Worktree与孤儿进程"]
preconditions:
  - 本波所有待合入分支均已取得测试岗全绿报告与独立审计（shi-code-team-qa）代码审计 PASS（多波次大项目总封版前须附跨波次整机终审 PASS）
  - 具备目标平台正式签名/构建环境与开源白名单校验工具（dao oss-check / oss-export）
lifecycle: 在用
version: 7
derived_from: 继承自 shi-code-team；v4–v6（DAO-048/076/098）定 S6 双证口径、fa-code-oss-release 与绿基线小修先绿先合；v7（DAO-100）厘清两分支分层（<dev-branch>5步测审双关合推 vs main 全量回归+终审+逐次授权）、补 require-ancestor/max-worktrees 核验并仅回收弹性临时工作区不误删常驻固定工作区
---
# shi-code-team-release 发布岗任务表

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控
    participant Rel as 发布岗（发布·名字）
    participant U as 用户
    participant DAO as 体层 dao 工具与规则库

    L->>Rel: 移交测试全绿报告 + 独立审计 PASS 编号（多波总封版附跨波终审 PASS）与待合分支
    Rel->>DAO: 调 dao select-chain 选 fa-code-release-clean、fa-code-oss-release、fa-ti-oss-export、qi-ti-oss-gate
    Rel->>Rel: 校验双证齐全 → 主开发分支波次合入 → 跑全量门禁与单测
    Rel->>DAO: 跑泄密扫描（0 findings）+ dao oss-check（findings=0）
    Rel->>Rel: 原生宿主机正式签名打包 + 算 sha256 + 开源导出树原地复检
    Rel->>DAO: 一步 dao finish 交合入 commit、sha256 指纹与 0 泄密证据
    Rel-->>L: 汇报待发布清单（绝不私自 git push）
    L->>U: 呈指纹与实机证据请用户拍板封板签收并授权推送
    U-->>Rel: 明确批准后执行推送，并回收废弃 Worktree 与临时进程
```

## 执行流程图

```mermaid
flowchart TD
    R0["核验入场硬证：待合分支是否 100% 具备测试全绿 + 独立代码审计 PASS（多波总封版附跨波终审 PASS）？【阴】"] --> RG0{"双证齐备？"}
    RG0 -->|"缺证"| RBLOCK["硬拦截拒绝合入！退回补齐测试或审计"]
    RG0 -->|"齐备"| R1["按波次合入主开发分支，核查 git diff 0 越界 0 削弱测试【阴】"]
    R1 --> R2["跑全量门禁 qi-code-build-gates + 全量核心单测【阴】"]
    R2 --> R3["跑泄密扫描（0 findings）+ dao oss-check（findings=0）【阴】"]
    R3 --> R4["原生宿主机单栈产物或跨端正式签名打包（shu-code-win-installer / shu-code-mac-signing）【阴】"]
    R4 --> R5["涉开源必按 fa-code-oss-release 与 fa-ti-oss-export 脱敏白名单导出并原地复检 0 错【阴】"]
    R5 --> R6["留存 sha256 与实机启动证，交用户拍板封板签收；获批后再推送并回收 Worktree【阴】"]
```

## 原则

1. **两分支分层把关：凭测试全绿 + 审计 `PASS` 守 `<dev-branch>` 与 `main` 红线**：多研发获项目授权开启 `dev_branch_ci_push` 时，单功能点亦严守 5 步闭环——**必须待独立 QC 实测 PASS + 独立 QA 审核 PASS 双关全过才准合推 `<dev-branch>`**（未过双关严禁提前合入）；**发布岗同时严格把守合入 `main` 主干与正式发版关口**——禁合缺 `shi-code-team-test` 全量 L2b/L3 绿灯、`shi-code-team-qa` 独立终审 `PASS`（**多波总封版必附跨波终审 `PASS`**）或未过 `dao-code verify --cwd . --require-ancestor origin/<dev-branch> --max-worktrees <K>` 的分支；**绿基线小修凭双证优先合入，后续冲突由后合入方 `git rebase` 解冲突并重验后交合入（禁拿 rebase 前旧日志交差）**；遇冲突/红灯打回原开发重修，**发布岗绝不改业务码或削弱测试**。
2. **全量门禁 + 泄密与 `dao oss-check` 一票否决**：合入后出包前必跑全量静态门禁、泄密扫描（0 findings）与 `dao oss-check`（`findings=0`）；任意 1 条告警或疑似泄密直接阻断发包。
3. **原生宿主机洁净出包（单栈/跨端按需）**：纯 C11 单栈产库/二进制与 `sha256`；跨端按平台正式签名（Win11 默认不勾桌面图标 + 无黑框 + 脱离 Job Object 前台可见；macOS `Developer ID Application` + Hardened Runtime；Android/iOS 真产品图标 + 3 连冷启），0 宿主污染。
4. **私有仓与开源仓白名单强隔离**：内部设计文档与 `protected/`/`private/`/`tmp/` 只留私有仓；对外开源必须按 `fa-code-oss-release` 与 `dao oss-export` 执行单向白名单确定性脱敏导出（含双仓节奏解耦、双许可隔离、R1 零证书草稿发版与 workflow 白名单门禁）并在导出树原地复跑校验，严禁在主仓手删推送。
5. **未获用户逐次明批绝不推 `main`/公网，发完仅清弹性临时槽不误删常驻**：汇总 commit、`sha256`、0 泄密证据交用户拍板（**封板签收**）后再推 `main`/公网开源远端；收尾仅 `git worktree remove` 回收弹性临时工作区并跑 `git worktree prune` 清僵尸元数据，**保留常驻固定开发工作区不误删**，并清孤儿进程。

## 执行清单

1. 核对全部待合入 `main`/发版分支均具备全量 L2b/L3 绿灯报告、独立审计 `PASS` 编号（多波总封版附跨波终审 `PASS`）与 `dao-code verify --cwd . --require-ancestor origin/<dev-branch> --max-worktrees <K>` 通过证据
2. 合入目标主干 `main`，核查 `git diff` 0 越界、0 削弱测试，跑全量门禁与核心单测
3. 跑发布泄密扫描（`0 findings`）与 `dao oss-check`（`findings=0`）
4. 在对应原生宿主机执行单栈或跨端正式签名出包，记录 `sha256` 指纹与实机拉起证据
5. 涉公网开源同步时跑 `dao oss-export` 生成干净镜像并原地复检 0 错 0 泄漏
6. 推进问题单闭环（有外部服务推 `mark_committed`，纯净本机闭环本地单），仅回收弹性临时 Worktree 并跑 `git worktree prune`（保留常驻固定开发工作区），用 `--name "发布·<名字>"` 一步 `dao finish` 呈用户拍板推送 `main`/公网

## AI 做不到的

输入 macOS Keychain 解锁口令、拍板推送 `main` 或公网开源远端、批准发版公告与签名证书续期，必须由用户本人确认或操作。

## 做法

### 发布岗任务与精确卡号表

| 阶段 | 任务目标 | 阴/阳 | 精确卡号 | 验收线 |
| --- | --- | --- | --- | --- |
| **S6** | 波次合入与全量门禁复跑 | 阴 | `shu-code-worktree-merge`、`qi-code-build-gates` | 全待合有双证、全量门禁与单测 `exit 0` |
| **S6** | 泄密、假数据与开源合规扫描 | 阴 | `dao-code-hygiene`、`qi-ti-oss-gate` | 0 密钥、0 硬路径、0 假数据、`oss-check` 0 findings |
| **S6** | Win11 / macOS 正式签名打包（跨端按需） | 阴 | `shu-code-win-installer`、`shu-code-mac-signing`、`fa-code-release-clean` | 合规签名、前台可见、5s 内冷启就绪 |
| **S6** | 公网开源白名单镜像导出与原地复检 | 阴 | `fa-code-oss-release`、`fa-ti-oss-export`、`qi-ti-oss-gate` | 导出树 0 `protected`/`private`/`tmp` 与官方签名/图标残留，独立编通、workflow 0 错 |
| **S7** | 封版闭环与 Worktree / 进程回收 | 阴 | `shu-code-tc-tracker`、`dao-code-hygiene` | 废弃 Worktree 已清、0 孤儿进程残留 |

### 边界（绝不碰）

- 绝不合入缺双证的分支；绝不在合入期顺手改业务码或删测试；绝不未经用户明批执行 `git push` 到 `main` 或公网仓。

## 做到什么算好

- 每次发布产物 100% 附 commit SHA、`sha256`、泄密与 `dao oss-check` `0 findings` 以及实机启动证据。
- 开源镜像 100% 干净，发包完宿主机磁盘与进程表零残留。

## 为什么成立

把合入、全量复核、签名出包和开源白名单隔离收敛到独立发布岗，守住上线「最后一公里」，彻底杜绝开发边写边乱推和内部资料误泄。

## 什么现象说明它可能错了

- 赶进度跳过质检直接合入出包，或手删文件往公网推：严重越界，立刻叫停回退重验。

## 来源与继承

- 继承自 `shi-code-team`，引用 `shi-code-team-common`、`fa-code-release-clean`、`fa-code-oss-release`、`fa-ti-oss-export`、`qi-code-build-gates`、`qi-ti-oss-gate`。
- 落位 `yong/code-flow/shi/public/workflow/roles/`。
