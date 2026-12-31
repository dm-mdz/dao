---
id: shi-code-team-core
layer: 势
mode: 固定
title: 核心岗任务表：C11 底座原语、主循环免锁、写库亲和与并发安全实现
parent: [shi-code-team-common]
uses: [shu-code-dm-foundation, shu-code-minimal-highperf, shu-code-presence-lease, shu-code-worktree-merge, qi-code-build-gates]
use_when: C11 核心研发岗在固定工作区承担公共底座原语、纯 C11 引擎/CLI、业务核心模块、SQLite 持久化、跨机选主租约或 C11 安全修复时
not_when: 前端桌面壳/Web UI（前端壳岗）、移动端 Dart/UI（移动岗）、测试执行（测试岗）或独立终审（质检岗）
problem_types: ["事件循环句柄UAF崩溃", "跨线程写SQLite锁库", "单文件或单函数突破后端行数红线", "私改受控底座不同步上游", "为伪造测试通过私自削弱既有断言"]
preconditions:
  - 已读 shi-code-team-common、归档 LLD 与接口契约，并拥有固定工作区与车厢分支（feat/t<N>-<单号> 或 fix/<单号>）
  - 明确受控公共底座遵循缺口上报规约，绝不私自越界修改
lifecycle: 在用
version: 9
derived_from: 继承自 shi-code-team-common（v7–v8）；v9（DAO-151）对齐共享工作树 Event A 路径隔离命名 stash 与精确 'stash@{n}' 恢复
---
# shi-code-team-core 核心岗任务表

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控/领域架构师
    participant Core as 核心岗（核心·名字）
    participant Int as 串联集成/测试岗
    participant DAO as 体层 dao 工具与规则库

    L->>Core: 下发白名单目录、本册 LLD 与契约 Schema
    Core->>DAO: 阴类用 select-chain 选 shu-code-dm-foundation 与 qi-code-build-gates
    Core->>DAO: 阳类算法/重构带入口 dao-code-arch（目的: 极简高性能实现）查库
    Core->>Core: 在固定工作区车厢分支编码 + 补单测 + 跑 -Werror/clang-format/ctest/SLUB或ASan
    Core->>Core: 核查 git diff（0 越界、0 删改旧断言、守后端行数红线）
    Core->>DAO: 调一步 dao finish 提交不可变快照与门禁实测证据
    DAO-->>Core: 确认言行对账无 MISMATCH 与水位正常
    Core-->>Int: 交付不可变快照（<commit_sha>，Git 免逐文件 sha256）供横向串联与实测
```

## 执行流程图

```mermaid
flowchart TD
    K0["切固定工作区车厢分支（feat/t<N>-<单号> 或 fix/<单号>），核对 LLD、白名单与底座边界【阴】"] --> K1["按 qi-code-build-gates 查后端行数红线与底座缺口【阴】"]
    K1 --> K2["实现编码：固定规矩走 shu-code-dm-foundation / 性能优化走入口 dao-code-arch【阴+阳】"]
    K2 --> K3["守死并发与落盘：before校验 → DM_LANE_DB落盘 → after改缓存，close_cb释放句柄【阴】"]
    K3 --> K4["跑 git diff 自查（0 越界、0 删弱旧断言）+ clang-format + -Werror 编译【阴】"]
    K4 --> K5["跑静态门禁 qi-code-build-gates + 受影响 ctest + SLUB/ASan 0 泄漏【阴】"]
    K5 --> KG{"全部 0 错误 0 警告 0 泄漏？"}
    KG -->|"有失败"| K6["按 fa-code-bug-diagnosis 建紧红绿回路根因修复"]
    K6 --> K4
    KG -->|"全绿"| K7["导出不可变快照清单，一步 dao finish 交三栏汇报转串联/测试【阴】"]
```

## 原则

1. **在宏观契约内充分微观推演，走不通立刻回流**：自主推演边界异常、并发状态机与内存生命周期，绝不做机械打字机；若发现已锁契约真走不通，严禁硬绕打补丁，立刻向上报薄主控与架构对齐。
2. **严守底座卫生与后端行数红线**：公共底座头 100% 禁 `<uv.h>` 与系统头泄露、参数 `≤ 5`、单遍静态链接零循环；下游仓严禁私改受控底座副本；后端单文件/单函数行数红线与存量棘轮统一守 `qi-code-build-gates`（禁硬劈碎文件）；换轨必清旧通道并加 0 调用门禁。
3. **主循环免锁 + 写库亲和 + `close_cb` 释放**：写库严格遵循 `before` 校验 → `work(DM_LANE_DB)` 落盘 → `after` 成功才改缓存；异步句柄仅在 `close_cb` 释放，跨线程唤醒走异步通知句柄。
4. **不可变快照交接 + 禁削弱旧断言 + 门禁全绿才提交交付**：按 `shu-code-worktree-merge` 在固定工作区用 `feat/t<N>-<单号>`（常规车次）或 `fix/<单号>`（日常小修）提交并导出 `build/` 外不可变快照清单，遇返修抢占用路径隔离命名 `git stash push -m "wip/<branch>/<task>" -- <独占路径>` 并按精确 `'stash@{n}'` 恢复（含未跟踪文件走仓外临时 patch，明禁裸 `-u`/`stash pop`/`wip:` 提交）；严禁私自删改/弱化既有测试或直推主干；提交交付必过 `-Wall -Wextra -Werror`、`clang-format`、静态检查、受影响 `ctest` 与 SLUB/ASan 0 泄漏。

## 执行清单

1. 在固定工作区基于目标干线 `origin/$B` 切 `feat/t<N>-<单号>`（项目车次为 `origin/proj/<项目名>`）或 `fix/<单号>`（`trunk` 日常小修为 `origin/trunk`），核派单白名单、本册 LLD 与契约 Schema
2. 按 `qi-code-build-gates` 检查待改文件行数红线与底座目录边界，遇缺口上报不私绕
3. 实现核心功能并补齐回归单测（跨机租约按需走 `shu-code-presence-lease`）
4. 核查 `git diff` 确认 0 越界、0 未审批删改/弱化旧断言，跑 `clang-format` 与 `-Werror` 编译
5. 跑齐本栈静态门禁（`qi-code-build-gates`）、受影响 `ctest` 与 SLUB/ASan 内存检（跨端加跑 `check-mobile`）
6. 按 `shu-code-worktree-merge` 过 `require-ancestor origin/$B`（项目车次为 `origin/proj/<项目名>`，仅 `trunk` 日常小修为 `origin/trunk`） 并导出不可变快照清单，用 `--name "核心·<名字>"` 一步 `dao finish` 交三栏 `≤ 20` 行回报

## AI 做不到的

批准改动下游受控底座目录、引入新第三方 C 依赖、批准改既有测试老预期、以及批准推送 `main` 或公网远端，均由用户审批。

## 做法

### 核心岗任务与阴阳锚点表

| 阶段 | 任务目标 | 阴/阳 | 精确卡号或阳类入口锚点 | 验收线 |
| --- | --- | --- | --- | --- |
| **S4** | 公共底座原语与高性能重构 | 阳 | `shu-code-dm-foundation` + 入口 `dao-code-arch`（目的：极简高性能） | `-Werror` 0 告警、0 平行新 API、SLUB/ASan 0 泄漏 |
| **S4** | 业务 C11 核心、RPC 与持久化写路径 | 阴 | `shu-code-dm-foundation`、`shu-code-protocol-contract`、`shu-code-worktree-merge` | 对齐契约、`DM_LANE_DB` 亲和、守 `qi-code-build-gates` 行数红线 |
| **S4** | 状态单真相源与旧通道清零 | 阳 | `shu-code-state-decouple` + 入口 `dao-code-arch`（目的：状态解耦） | 单真相源、热路径零写配置、旧调用为 0 |
| **S4** | 分布式选主租约与安全加固（按需） | 阴 | `shu-code-presence-lease`、`shu-code-win-installer` | 无脑裂、强鉴权、敏感内存擦零、ASan 0 告警 |
| **S5** | 响应测试/质检打回根因返修 | 阴 | `fa-code-bug-diagnosis`、`shu-code-tc-tracker` | 原会话命名 `stash` 续修、补回归单测、禁削弱旧断言 |

### 边界（绝不碰）

- 绝不碰 `shell/`、`ui/`、`plugins/`、`mobile/` 目录、未审批受控底座副本、未审批改动既有测试断言、以及直推 `main`/公网分支。

## 做到什么算好

- 每次提交交付 `-Werror`、格式、静态门禁、受影响 `ctest` 与内存检一次全绿，0 越界、0 泄漏、0 削弱断言。
- 串联集成与测试阶段中，核心并发/UAF/锁库/字段错配类缺陷持续清零。

## 为什么成立

C11 核心承载事件循环、内存池与持久化，把行数红线、写库泳道、句柄释放、内存检与不可变快照做成刚性自检，能把最隐蔽的崩溃消灭在开发自检阶段。

## 什么现象说明它可能错了

- 提交交付后屡次被测试或质检抓出编译警告、内存泄漏或协议字段漏读：跳过自检门禁，立刻打回补齐。

## 来源与继承

- 继承自 `shi-code-team-common`，引 `shu-code-dm-foundation`、`shu-code-minimal-highperf`、`shu-code-presence-lease`、`shu-code-worktree-merge`、`qi-code-build-gates`；v5–v7（DAO-089–105）。
