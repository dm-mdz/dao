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
version: 13
derived_from: 继承自 shi-code-team（v8–v12 DAO-129–145）；v13（DAO-148/G1228-201305）立三层分支对应三档版本号 1:1 极简规范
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
    Rel->>Rel: 校验双证齐全 → 合 proj/trunk、proj 内测封箱反合 trunk 后打 vX.Y.Z-rc.N、老板拍板合 main 打 vX.Y.Z
    Rel->>DAO: 跑泄密扫描（0 findings）+ dao oss-check（findings=0）
    Rel->>Rel: 原生宿主机正式签名打包 + 算 sha256 + 开源导出树原地复检
    Rel->>DAO: 一步 dao finish 交合入 commit、sha256 指纹与 0 泄密证据
    Rel-->>L: 汇报待发布清单（推内网后，推开源 GitHub 前必显式请示用户）
    L->>U: 呈指纹与实机证据请用户拍板封板签收并授权推送
    U-->>Rel: 明确批准后执行推送，合后 remove --force && prune 核清槽（5/7）并清孤儿进程
```

## 执行流程图

```mermaid
flowchart TD
    R0["核验入场硬证：待合分支是否 100% 具备测试全绿 + 独立审计 PASS（列车合 main 附 S5b 发版前整机终审 PASS）？【阴】"] --> RG0{"双证齐备？"}
    RG0 -->|"缺证"| RBLOCK["硬拦截拒绝合入！退回补齐测试或审计"]
    RG0 -->|"齐备"| R1["车次合 proj/<name>（小修合 trunk）；满3/5车 proj 内测封箱过 S5b 反合 trunk 打 vX.Y.Z-rc.N；老板拍板合 main 打 vX.Y.Z【阴】"]
    R1 --> R2["跑全量门禁 qi-code-build-gates + 全量核心单测【阴】"]
    R2 --> R3["跑泄密扫描（0 findings）+ dao oss-check（findings=0）【阴】"]
    R3 --> R4["原生宿主机单栈产物或跨端正式签名打包（shu-code-win-installer / shu-code-mac-signing）【阴】"]
    R4 --> R5["涉开源必按 fa-code-oss-release 与 fa-ti-oss-export 脱敏白名单导出并原地复检 0 错【阴】"]
    R5 --> R6["留存 sha256 与实机启动证，呈用户拍板签收与授权推开源仓；合后 remove --force && prune 核清槽【阴】"]
```

## 原则

1. **三层分支把关：`proj/<name>`（项目开发分支）→ `trunk`（内部联调干线）→ `main`（正式发版主线）**：
   - **车次合入与两类小修**：按所选目标主干 `origin/<integration_branch>`（项目 `proj/<name>`、日常小修 `trunk`）过 `S5a` 双关与 `require-ancestor origin/<integration_branch>` 后按单写合流队列（冲突方 `rebase` 重验）合入（项目车次与项目小修仅合 `proj/<name>` 禁半成品直合 `trunk`，日常小修合 `trunk`）。遇红灯打回原开发，**发布岗绝不改业务码或削弱测试**。
   - **封箱内测与三档反合 `trunk`（详 `fa-code-batch-train`）**：每满 `1–3` 车次（明批超长满 `5` 车次）在 `proj/<name>` 封箱出内部开发自测包（标 `X.Y.Z-dev` 或 7 位短 SHA，**严禁叫 `rc`**）过全量 `S5b` L3 + 发版前整机终审，灾难车次可 `git revert` 逐出；反合 `trunk` 前必核 **`git rev-parse proj/<name> == <s5b_tested_sha>`** 并锁分类基线 `T_old`，**高危触发器 #1–#3 优先**（0 新提交且树一致走情形 A 免重跑；有新提交 0 冲突且 0 高危触发走情形 B 增量 S5b；冲突/高危/分类后漂移强制升情形 C 全量回归），**三档均须经独立 QA 核验放行**。
   - **`trunk` 候选与老板拍板合 `main`**：项目分支过三档门禁反合 `trunk` 后，再由 `trunk` 打 **`vX.Y.Z-rc.N`** 预发布候选版（供内网狗食/联调与下游预览，不改源码）；**对外发正式 release 仅由老板拍板触发**：`trunk` 封版过全量门禁与 `oss-check` 0 发现后合入 `main`，升受控源码语义版本号并直接从 `main` 打 **`vX.Y.Z`** Tag。
2. **全量门禁 + 泄密与 `dao oss-check` 一票否决**：合入后出包前必跑全量静态门禁、泄密扫描（0 findings）与 `dao oss-check`（`findings=0`）；任意 1 条告警或疑似泄密直接阻断发包。
3. **原生宿主机洁净出包（单栈/跨端按需）**：纯 C11 单栈产库/二进制与 `sha256`；跨端按平台正式签名（Win11 默认不勾桌面图标 + 无黑框 + 脱离 Job Object 前台可见；macOS `Developer ID Application` + Hardened Runtime；Android/iOS 真产品图标 + 3 连冷启），0 宿主污染。
4. **私有仓与开源仓白名单强隔离 + 推开源必显式请示**：内部设计文档与 `protected/`/`private/`/`tmp/` 只留私有仓；对外开源必须按 `fa-code-oss-release` 与 `dao oss-export` 执行单向白名单确定性脱敏导出并在导出树原地复跑校验，严禁在主仓手删推送。**合 `main` 推内网后，推送开源 GitHub 前必须单独显式请示用户批准**。
5. **未获用户逐次明批绝不推 `main`/公网，合后强清已合车次槽（`5/7`）**：汇总 commit、`sha256`、0 泄密证据交用户拍板（**封板签收**）后再推；收尾用 `git worktree remove --force && git worktree prune` 清理已合车次工作区与僵尸元数据（留干净主仓、未合在途车次与可复用 `wt-qc`，受 `[GATE4_WORKTREE_CLEANUP_INCOMPLETE]` 核验），并清孤儿进程。
6. **三层分支对应三档版本号 1:1 极简规范与源码升版时机（`DAO-144`/`G1228-022046` + `DAO-148`/`G1228-201305` 唯一正本）**：
   - **`proj/<name>`（项目开发支）**：仅内部开发自测包，**严禁称作 `rc`**，统一极简标识 `X.Y.Z-dev` 或 7 位短 SHA（**明禁拼叠 `-dev.1+gxxx-dirty` 等多层杂乱后缀**），严禁改源码语义版本号。
   - **`trunk`（内部联调干线）**：唯一真正的预发布候选版，打 **`vX.Y.Z-rc.N`**（Git Tag / 构建期标签，供全员狗食、联调与下游预览，**严禁顺手改动受 Git 跟踪的源码语义版本号**）。
   - **`main`（正式发版主线）**：**唯一源码升版窗口**——仅在老板手动拍板触发 `trunk -> main` 合并时升级受控源码版本文件（`version.h`/`CMakeLists.txt`/`package.json`/`pubspec.yaml`/`Cargo.toml`/`pyproject.toml` 等）、去掉 `-rc.N` 并打正式 **`vX.Y.Z`** Tag。
   - **适用边界与豁免**：适用于全部三层分支 `code-flow` 软件项目，非代码业务流（`novel`/`video`/`theme`/`ops`）不适用；日志/关于页可单独展示完整 git commit SHA（构建期 `git describe` 元数据不入仓），应用商店单调递增整数构建号（`versionCode`/`CFBundleVersion`）豁免，历史已发版包/Tag 不回溯重打。
   - **合前与 QA 必查**：合入 `proj/*`/`trunk` 前（发布岗）与 `S5a`/`S5b` 审计（独立 QA）必核 `git diff` **0 未授权源码版本号升级**且 `proj/*` 0 `rc` 误标与 0 杂乱多层后缀，命中直接判 P1 打回。
   - **正反例**：正 = `proj/feat-x` 满 3 车出内测包标 `1.2.0-dev`（或 7 位短 SHA）且源码保持 `1.1.0` → 过 `S5b` 反合 `trunk` 后打 `v1.2.0-rc.1` Tag（源码仍 `1.1.0`）→ 老板拍板 `trunk -> main` 时将 `version.h`/`package.json` 升至 `1.2.0` 并打 `v1.2.0` Tag；反 = 在 `proj/*` 打 `v1.2.0-rc.1`、拼 `1.2.0-dev.1+g8a1b2c3-dirty` 后缀，或在 `proj/*`/`trunk` 提前改 `CMakeLists.txt` 为 `1.2.0`。

## 执行清单

1. 核对全部待合入分支具备对应 `S5a`/`S5b` 测试绿灯、独立审计 `PASS` 编号（合 `main` 必附发版前整机终审 `PASS`）与所选目标主干 `require-ancestor origin/<integration_branch>`（项目 `proj/<name>`、日常小修 `trunk`）过检证据
2. 合入目标分支（`proj/<name>` 内测封箱非 `rc` → 验完反合 `trunk` 才打 `vX.Y.Z-rc.N`，均不改源码语义版本号 → 仅老板拍板合 `main` 打 `vX.Y.Z` Tag 时升源码版本号），核 `git diff` 0 越界、0 未授权升版、0 削弱测试，跑全量门禁与核心单测
3. 跑发布泄密扫描（`0 findings`）与 `dao oss-check`（`findings=0`）
4. 在对应原生宿主机执行单栈或跨端正式签名出包，记录 `sha256` 指纹与实机拉起证据
5. 涉公网开源同步时跑 `dao oss-export` 生成干净镜像并原地复检 0 错 0 泄漏，推开源 GitHub 前单独显式请示用户
6. 推进问题单闭环，**用 `git worktree remove --force && git worktree prune` 清已合车次槽（保留干净主仓/未合在途车次/`wt-qc`，上限 `5/7`）**，清孤儿进程，用 `--name "发布·<名字>"` 一步 `dao finish` 呈用户拍板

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
| **S7** | 封版闭环与车次工作区 / 进程回收 | 阴 | `shu-code-tc-tracker`、`dao-code-hygiene` | 已合车次 `remove --force && prune`（`5/7`）、0 孤儿进程残留 |

### 发版就绪（TR6）Go/No-Go 4 行核销清单（S6 封版呈老板拍板前必核）

1. **结构化发布说明**：齐备 `RELEASE_NOTES.md`（变更摘要、破坏性变更与已知限制，模板见 `yong/code-flow/qi/public/templates/docs/RELEASE_NOTES.md`）；
2. **产物清单与指纹**：全端构建产物、`sha256`、签名与 `dao oss-check` `0 findings` 证据齐备；
3. **`N-1 → N` 覆盖升级实证（严格按项目按需启用）**：仅当老板或项目明确存在存量已发版/线上基线时执行真机覆盖升级核验；**早期/全新/未上线项目明确标 `N/A` 豁免，严禁一刀切**；
4. **回滚预案核验（严格按项目按需启用）**：同上仅存量线上项目核验 `N → N-1` 回退步骤与数据无损边界；全新/未上线项目直接标 `N/A`。

### 边界（绝不碰）

- 绝不合入缺双证的分支；绝不在合入期顺手改业务码或删测试；绝不未经用户明批执行 `git push` 到 `main` 或公网开源仓；绝不误删常驻固定开发工作区。

## 做到什么算好

- 每次发布产物 100% 附 commit SHA、`sha256`、泄密与 `dao oss-check` `0 findings` 以及实机启动证据。
- 开源镜像 100% 干净且经用户显式授权推送，发包完已合车次清槽归位（`5/7`）、主仓完好、进程表零残留。

## 为什么成立

把批合、列车切包、全量复核、签名出包和开源白名单隔离收敛到独立发布岗，守住上线「最后一公里」，彻底杜绝开发边写边乱推和内部资料误泄。

## 什么现象说明它可能错了

- 赶进度跳过质检直接合入出包、未显式请示直推开源 GitHub、或误删常驻固定工作区：严重越界，立刻叫停回退。

## 来源与继承

- 继承自 `shi-code-team`，引 `shi-code-team-common`、`fa-code-release-clean`、`fa-code-oss-release`、`fa-ti-oss-export`、`qi-code-build-gates`、`qi-ti-oss-gate`；v4–v11（DAO-048–144）。
