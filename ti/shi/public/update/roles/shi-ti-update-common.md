---
id: shi-ti-update-common
layer: 势
mode: 固定
title: 体层升级全员必读：复用通用基线，聚焦锁红线、三档防泄与关联守卫
parent: [shi-ti-update-roles]
uses: [shi-ti-base-common, dao-ti-01, dao-ti-02, dao-ti-03, fa-ti-oss-export, shu-ti-handoff]
use_when: 任何参与体层框架升级的岗位（体·设计、体·开发、体·测试、体·质检）开工前必读
not_when: 执行具体业务流日常生产任务（见对应业务流通用卡与 shi-ti-base-common）
problem_types: ["带锁绕过工具直改主仓框架", "体层 public 混入业务私词或本机绝对路径", "改了配置或流程却漏改关联文档", "体卡写超按层体积线或 Mermaid 引用悬空卡号"]
preconditions:
  - 已读完 shi-ti-base-common 与默认必装 code-flow 的通用施工纪律
  - 动引擎/配置/跨层多卡处于独立工作树与独立分支；纯 ≤2 卡文档快轨按两档升级轨走轻量隔离（详 shi-ti-update-flow）
  - 已收到独占文件白名单、禁碰区与 --flow ti 身份前缀
lifecycle: 在用
version: 3
derived_from: dao 0.2.1 体层升级全员必读基线；v2（DAO-049）；v3（DAO-088）齐口两档升级轨（纯文档快轨免重 worktree/无关 CTest）与 85% 提醒线
---
# shi-ti-update-common 体层升级全员必读

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控
    participant P as 体层升级岗位
    participant DAO as 体层 dao 工具与规则库

    L->>P: 下发独立工作树、独占白名单与禁碰区
    P->>P: 核 pwd 与分支（严禁碰主仓、禁私自 commit/push）
    P->>DAO: 带 --flow ti 与 --name 开任务并核锁状态
    P->>DAO: 核 dao-ti-03 三档防泄与 fa-ti-oss-export 边界
    P->>P: 按本岗专卡干活，改完跑只读校验与关联防漏改核对
    P->>DAO: 调 dao finish 自动轨迹对账
    P-->>L: 按 shu-ti-handoff 交不超 20 行带指纹回报
```

## 执行流程图

```mermaid
flowchart TD
    UC0["核对独立工作树 + 独占白名单 + --flow ti【阴】"] --> UC1["核框架锁：dao lock 期间严禁任何方式直改主仓框架【阴】"]
    UC1 --> UC2["通用工作树/实证/红区换班纪律复用 shi-ti-base-common 与 code-flow"]
    UC2 --> UC3["逐项过体层 4 条专属底线：中立防泄 / 势卡三段与0悬空 / 按层体积 / 关联防漏改"]
    UC3 --> UC4["交一手可复核证据，按 shu-ti-handoff 简洁回报薄主控"]
```

## 原则

1. **通用施工与换班纪律直接复用**：独立工作树操作、零编造实证、两块水位表红区自主换班（≤ 2 KB 独立交接单、换模必报用户不自切）与 `shu-ti-handoff` 回报格式，全按 `shi-ti-base-common` 与默认必装 `code-flow`（`shi-code-team-common`）执行，本卡不复读。
2. **框架加锁与两档隔离铁律**：`dao lock` 加锁期间严禁通过任何编辑工具绕锁直改主仓框架；动引擎/配置/跨层多卡限独立工作树白名单，纯 `≤ 2` 卡改文档快轨免检出重 worktree 与盲跑无关 CTest（详 `shi-ti-update-flow`）；并行禁私自 `git commit` 抢锁，未授权严禁 `git push`。
3. **体层 100% 领域中立与三档防泄**：`ti/*/public/` 及对外脚本、技能、`README` 严禁出现具体业务项目名、私人频道、本机绝对路径、密钥或反引 `protected`/`private` 卡号（遵循 `dao-ti-03` 与 `fa-ti-oss-export`）。
4. **体卡体积（85% 仅提醒线）、三段排版与 Mermaid 零悬空**：一律大白话写清，遵循 `ti/config.toml` 按层体积与 4 层级联 `≤ 48 KB`（85% 仅作预警提醒而非死红线，确需写透请用户批 `size_exempt`，禁 AI 擅打，详 `qi-ti-dao-engine`）；正式势卡固定「时序图 → 流程图 → 文字」，Mermaid 内严禁引用不存在、已退役或仅属单一业务流的卡号（防跨流 `check` 报错）。
5. **关联防漏改纪律**：触碰 `ti/coupled.toml` 登记的关联文件组或含 `LINT.IfChange / LINT.ThenChange` 锚点的段落时，必须同步评估配套文件并用 `dao couple-check` 核验。

## 执行清单

1. 开工先核独立工作树、独占白名单、框架锁状态与 `--flow ti` 身份
2. 改动体层任何文件均核：0 领域私词、0 本机绝对路径、0 密钥、0 跨档反引
3. 改动势卡核：三段排版顺序、按层体积线、Mermaid 内仅含有效体层卡号（0 悬空）
4. 改动关联文件组后跑 `dao couple-check` 与只读 `dao check` 确认 0 遗漏
5. 按 `shu-ti-handoff` 交不超 20 行、附一手核查证据的清晰回报

## AI 做不到的

开关 `dao lock` / `dao unlock`、将受限内容降级开源、批准 `size_exempt` 特例豁免、合入主线与远端 `git push`，必须由用户决定。

## 做法

### 一、体层升级 4 条专属底线速检表

| 检查项 | 合格标准 | 违规即停 |
| --- | --- | --- |
| **锁与两档隔离** | 严守 `dao lock` 与白名单；动引擎/多卡走独立工作树，纯 `≤ 2` 卡文档走快轨（禁无关 CTest） | 碰主仓、绕锁直改、越界改他人文件或盲跑无关重构建 |
| **中立与防泄** | `public` 100% 领域中性，0 绝对路径、0 私有词、0 密钥 | 混入业务项目名、家目录路径或反引私卡 |
| **图与体积** | 势卡三段顺序；Mermaid 仅引有效体卡；守 48 KB 级联（85% 仅提醒线，详 `qi-ti-dao-engine`） | 悬空卡号、跨流引错卡或超体积擅加 `size_exempt` |
| **关联同步** | 命中 `ti/coupled.toml` 或 `LINT.IfChange` 时同步配套文件 | 改了配置/流程/探针却漏改 README 或安装脚本 |

## 做到什么算好

- 升级全程主仓业务零中断、零脏文件；任意岗位产出 0 越界、0 泄密、0 悬空卡号、0 漏改关联项。

## 为什么成立

把通用施工规矩留给 `shi-ti-base-common` 与 `code-flow`，本卡只守框架地基独有的 4 条红线，进场一眼看完绝不漏项。

## 什么现象说明它可能错了

- 跨流跑 `dao --flow video-flow check` 报体卡 Mermaid 悬空卡号：在体卡 Mermaid 里写了业务流专属卡号，立刻改为体层卡号或大白话描述。
- 改完才在 `oss-check` 或 `couple-check` 爆红：开工与收口未按本表自检。

## 来源与继承

- 挂在 `shi-ti-update-roles` 下，继承 `shi-ti-base-common`，通用工程纪律复用默认必装 `code-flow`（`shi-code-team-common`）；v3（DAO-088）齐口两档升级轨与 85% 提醒线。
