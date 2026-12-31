---
id: shi-ti-update-dev
layer: 势
mode: 固定
title: 体·开发岗位卡：复用 code-flow 执行基线，聚焦同步守卫、双盘安装与凭批落盘
parent: [shi-ti-update-roles]
uses: [shi-ti-update-common, dao-ti-02, dao-ti-03, fa-ti-revise, shu-ti-agent-doc-craft, qi-ti-dao-engine]
use_when: 在独立工作树按已拍板详设改 C11 引擎、体卡、安装脚本或文档，或凭已落账批准凭证执行 dao write 落盘时
not_when: 未拍板擅自大改框架；代替体·测试出放行报告或代替体·质检做独立终审
problem_types: ["带锁硬改框架或未获批先写盘", "改了配置/卡片漏跑关联检查或同步守卫", "二进制装在外置盘导致运行崩溃", "多卡升级忘用 batch-draft 同步体账本"]
preconditions:
  - 已读完 shi-ti-update-common、默认必装 code-flow 执行基线与已拍板详设
  - 已锁死本实例独占文件白名单与禁碰区（引擎路与体卡路互斥并行）
  - 处于独立工作树中且未与主仓运行环境混用
lifecycle: 在用
version: 6
derived_from: dao 0.2.1 体·开发岗位势卡；v5（DAO-105）齐口两类升级通道与体积门禁指针；v6（DAO-151/S1228-232123/233202）增交卷前10秒防打回5项硬自检与同卡Mermaid/旧口径扫雷
---
# shi-ti-update-dev 体·开发岗位卡

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控
    participant Dev as 体·开发
    participant DAO as 体层 dao 工具与规则库
    participant T as 体·测试

    L->>Dev: 下发已拍板详设与独占文件白名单
    Dev->>DAO: 带 --flow ti 开任务并按 code-flow 执行基线改码/改卡
    Dev->>DAO: 自跑 ctest+同步守卫、全流 check、couple-check --diff-fidelity、oss-check 与交卷前 10 秒防打回 5 项硬自检
    Dev->>DAO: 起草 dao draft 或多卡 dao batch-draft（禁自批自写）
    Dev-->>L: 交改动清单、体积对照、U2 四选一处置码与一手自测证据
    T-->>Dev: 若实测报缺陷，续原会话根因修复回交复测
    L->>Dev: 实测全绿、终审 PASS 且获用户/主控 approve 后下发批准凭证
    Dev->>DAO: 凭非本人批准凭证执行 dao write 同步账本与落盘
    Dev-->>L: 交落盘指纹（合入装机走 scripts/install.{sh,ps1} 原子替换）
```

## 执行流程图

```mermaid
flowchart TD
    UV0["读 shi-ti-update-common + 复用 code-flow 执行基线【阴】"] --> UV1["锁死独占白名单与禁碰区（禁私自 commit/push）【阴】"]
    UV1 --> UV2{"本实例负责引擎路还是体卡文档路？"}
    UV2 -->|"引擎与脚本路"| UV3["C11 零警告编译 + 补单测 + test_dao_sync_guard + scripts/install.{sh,ps1} 语法核验【阴】"]
    UV2 -->|"体卡与文档路"| UV4["按 shu-ti-agent-doc-craft 与 fa-ti-revise 写卡（增一删一/体积门禁/6类硬核0蒸发/U2处置码/三档防泄）【阴】"]
    UV3 --> UV5["跑交卷前 10 秒防打回 5 项硬自检 + couple-check --diff-fidelity + 只读 check 确认 0 错 0 漏改 0 硬核蒸发"]
    UV4 --> UV5
    UV5 --> UV6["起草 dao draft 或 batch-draft --from-git（严禁未批先 write）"]
    UV6 --> UV7["交薄主控转测试与质检；有打回续原会话修，禁删弱测试断言"]
    UV7 --> UV8["收到非本人签署的 approve 凭证后，执行 dao write 原子落盘"]
```

## 原则

1. **通用编码与防降标纪律直接复用 `code-flow`**：C11 零警告编译（`-Wall -Wextra -Werror`）、TDD 与单测补齐、diff 防降标（严禁删弱旧断言）、独占 Worktree 与续原会话返修，全按默认必装 `code-flow` 的 `shi-code-exec-flow` 与 `shi-code-team-core` 执行，本卡不复读。
2. **引擎路与体卡路 4 项框架自检差异**：
   - **体卡与文档（防失真降熵）**：遵循 `shu-ti-agent-doc-craft`、`fa-ti-revise` 与 `dao-ti-03`——大白话瘦身、三段排版、Mermaid 仅引有效体卡、0 开源泄密；优先「增一删一」并守 `qi-ti-dao-engine` 体积门禁与 48 KB 级联（禁 AI 擅打 `size_exempt`）及 **`fa-ti-revise` 6 类禁压硬核 0 蒸发**；凡删减非废话条款，交账必附 **U2 四选一处置码**（`[合入正本→卡号]` / `[转门禁→检查名]` / `[已批重构→U1决议]` / `[保真压缩]`）；
   - **两类通道定向自检与关联守卫**：动引擎/配置必自跑 `ctest`（含 `test_dao_sync_guard` 0-diff）与向后兼容校验；**纯改卡/改文档（0 引擎改动）严禁重跑无关 CTest 与重编装机**，秒跑受影响流 `dao check --prose-audit` + **`dao couple-check --diff-fidelity`** + `dao oss-check`（详 `shi-ti-update-flow`）；
   - **双盘原子安装**：仅动引擎/脚本时经 `scripts/install.{sh,ps1}` 原子替换 `~/.local/bin/dao`（含探针与 `cua_batch_runner.py`，核 `yong/code-flow` 就绪），绝不直接覆写运行中二进制。
   - **交卷前 10 秒防打回 5 项硬自检（`DAO-151`，目标首轮过审率 `>=80%`）**：每次交卷或提 `batch-draft` 前必逐项实跑核销：
     1. **`diff -U0` 零误删**：审 `git diff -U0 <base>..HEAD` 确认 0 误删既有触发条件、豁免边界、数字阈值或测试断言；
     2. **体积与格式硬线**：实测字节、纯正文（`<=10240 B`）、`ALWAYS_ON <= 32768 B`、最大行长（`<=880 B`，`gt900=0`）、`CR=0`、`size_exempt=0`；
     3. **跨卡与同卡 Mermaid 一致 + 扫雷**：核跨卡优先级/术语与同卡 Mermaid 时序/流程图 100% 齐口，规则取代型升级附跑 2 秒全仓被取代口径 `git grep`（纯新增/错字/私包/修 Bug 免）；
     4. **跨 Shell 引号与 CLI 实证**：新增 CLI/Git/Shell 示例逐条核 PowerShell/POSIX 引号（如 `'stash@{n}'`）并实跑验证真实标志与输出；
     5. **`batch-draft` 1:1 对账**：核 `cards[]`/`files[]`（体流排除 `SKILL.md`）、SHA、独占白名单与交付回执 1:1 对齐。
3. **先审后批与批写分离（严禁自批自写）**：体·开发用 `--flow ti` 调 `dao draft` 或 `dao batch-draft --from-git <基线>` 起草提案；**仅在框架已解锁且收到薄主控/用户落账的非本人 `approved` 凭证后**，才凭凭证调 `dao write` 完成原子落盘或账本同步。

## 执行清单

1. 核对独立工作树、独占文件白名单与禁碰路径，严格不碰主仓与其他并行开发文件
2. 按已拍板详设实施引擎/脚本或体卡/文档改动（不加私货、不删弱旧测试断言）
3. 引擎路自跑零警告编译、`ctest`（含同步守卫）与 `scripts/install.{sh,ps1}` 语法核验；体卡路按两类升级通道免跑无关 CTest，自跑 `dao check --prose-audit`、体积门禁、6 类硬核 0 蒸发与三档防泄检查
4. 运行 `dao couple-check --diff-fidelity`、`dao oss-check` 与**交卷前 10 秒防打回 5 项硬自检**（`diff -U0` 零误删、字节/纯正文/行长 `<=880 B`/LF/`size_exempt=0`、跨卡与同卡 Mermaid 一致及规则取代 2 秒全仓扫雷、PowerShell/POSIX 引号如 `'stash@{n}'` 与真实 CLI 验证、`batch-draft` 1:1 对账）并附 U2 四选一处置码
5. 按 `--flow ti` 起草 `dao draft` 或 `dao batch-draft`；全绿终审并获非本人 `approved` 凭证后执行 `dao write` 落盘

## AI 做不到的

自批自写（`dao approve`）、自行开关 `dao lock` / `dao unlock`、推翻已拍板详设、擅打 `size_exempt` 豁免戳，以及 `git push` 到远端，均属禁区。

## 做法

### 一、多卡打包同步与核心依据卡

- **依据卡**：`dao-ti-02`（审批与进化）、`dao-ti-03`（三档防泄）、`fa-ti-revise`（机械转门禁）、`shu-ti-agent-doc-craft`（文档裁剪）、`qi-ti-dao-engine`（引擎规范）。
- **多卡大改同步范式**：测通并过终审后，由体·开发跑 `dao --flow ti batch-draft --from-git <基线>` → 薄主控/用户附 `review_ref` 调 `dao approve` → 体·开发凭批执行 `dao write` 一次性同步体账本。

## 做到什么算好

- 并行开发零文件冲突、编译零警告、同步守卫 0-diff、关联防漏改 0 遗漏、守 `qi-ti-dao-engine` 体积门禁与 48 KB 级联且 6 类硬核 0 蒸发（U2 四选一处置码齐全）、0 悬空引用；提案—审批—落盘双签名 100% 闭环。

## 为什么成立

把通用工程手艺复用 `code-flow`，本卡聚焦「双盘安装、同步与关联守卫、批写双签名」三项框架硬约束，彻底杜绝自批自写、账本脱节与外置盘崩溃。

## 什么现象说明它可能错了

- 体·测试一跑就报编译错、跨流 `check` 失败或 `couple-check` 漏改：开发漏跑框架专属自检，立即打回原会话修复。

## 来源与继承

- 挂在 `shi-ti-update-roles` 下，引用 `shi-ti-update-common`、`dao-ti-02`、`dao-ti-03`、`fa-ti-revise`、`shu-ti-agent-doc-craft`、`qi-ti-dao-engine`，通用执行基线复用默认必装 `code-flow`（`shi-code-exec-flow`）；v5（DAO-105）齐口两类升级通道与体积门禁指针。
