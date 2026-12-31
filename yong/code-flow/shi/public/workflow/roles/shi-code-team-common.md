---
id: shi-code-team-common
layer: 势
mode: 固定
title: 研发岗位通用施工基线：单岗干活流程、阴阳两类选卡、禁削弱测试与一步交账
parent: [shi-code-team]
uses: [shi-ti-base-common, fa-ti-orchestrate, shu-ti-handoff, qi-code-build-gates]
use_when: 软件研发流各岗位开工、查卡、编写与联调、自检或向薄主控交回一手证据时
not_when: 薄主控全局排阵职责（见 shi-code-team）；视频或小说流岗位规范
problem_types: ["派单缺边界与可执行验收命令", "需求有歧义不问清盲猜、过度抽象或日常改码夹带顺手重构污染 diff", "为伪造测试通过私自删改或弱化既有断言", "漏跑编译门禁或内存检带着未通过门禁或内存泄漏交回", "未按阴阳两类选卡反复选错卡", "上下文折叠后拿旧记忆顶替本回合验证"]
preconditions:
  - 已读体层一线干活基线（shi-ti-base-common）与交接术（shu-ti-handoff）
  - 已收到明确边界、可执行 Done means 与零重叠白名单目录的派单
  - 已加载 code-flow 技能，且可用本岗身份访问 dao CLI 或 MCP
lifecycle: 在用
version: 21
derived_from: 继承 shi-code-team 与 shi-ti-base-common（v14–v20 DAO-151–189）；v21（DAO-190/191）升级开发 4 项真收敛自查（接 upfront_self_check）、剥离甩锅措辞并补范围增量 1:1 核销
---
# shi-code-team-common 研发岗位通用施工基线

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控/领域架构师
    participant P as 研发执行岗
    participant DAO as 体层 dao 工具与规则库
    participant Tool as 本机编译器与门禁工具

    L->>P: 下发四段式派单（目标/省略项、白名单、验收命令）
    P->>DAO: 带 --flow code-flow --name 岗位·名字调 dao start-task
    alt 阴类固定步
        P->>DAO: 用 dao select-chain 一次选齐精确卡号（或 dao reuse）
    else 阳类创新步
        P->>DAO: 带入口道卡与本步目的调 dao search（自动按 roles 过滤与偏好包置顶）
    end
    P->>Tool: 先亮假设定简案并列步骤→验证项，在车次共享工作区守最小 diff 并跑齐本栈门禁
    Tool-->>P: 返回真实退出码、diff 统计与内存/实图证据
    P->>DAO: 调一步 dao finish 提交不可变快照路径、门禁证据与自查结论
    DAO-->>P: 自动采集实时对话量、累计压缩次数、真实轨迹与言行对账（核查无 MISMATCH）
    P-->>L: 落盘交接单并交 ≤ 20 行三栏回报
```

## 执行流程图

```mermaid
flowchart TD
    C0["核对派单：白名单、刻意省略项、禁削弱测试、Done means；有歧义先亮假设与选项问清【阴】"] --> C1["开 dao 任务：阴类用 select-chain 写死卡链 / 阳类带入口锚点 search【阴】"]
    C1 --> C2["在车次共享工作区（上限 5/7）按极简方案施工：多步列步骤→验证项，日常改码守最小 diff【阴】"]
    C2 --> C3["跑 git diff 专项自查：0 越界、0 删弱旧断言、日常任务每行可追溯本次需求且 0 顺手重构【阴】"]
    C3 --> C4["跑齐本栈 qi-code-build-gates：-Werror、单测、内存检、格式与静态门禁【阴】"]
    C4 --> C5{"门禁与真实运行证据是否 100% 绿灯？"}
    C5 -->|"有红灯"| C6["立即按 fa-code-bug-diagnosis 根因修复，绝不硬绕或伪造测试通过"]
    C6 --> C3
    C5 -->|"全绿"| C7["调一步 dao finish（核心关口禁自跳）并核对无 MISMATCH 与红区告警【阴】"]
    C7 --> C8["按 shu-ti-handoff 落盘交接单，交 ≤ 20 行三栏回报（做了/挂了/待拍板）"]
```

## 原则

1. **派单含机检 `Done Predicate`、1 项目 1 共享支 + 车次共享区（`5/7`）、5 步双关与安全点抢占**：
   - 开工核派单含「`≤ 60` 行契约+`file:line`、目标/省略项、零重叠白名单、**机检 `Done Predicate`（可执行命令+退出/断言，禁“看起来好了”，`DAO-183`）**、三栏回报」（禁喂全本白板）；`> 15f`/`≥ 2` 无耦合子目录走 `fa-code-wbs-concurrency` 同岗复制。
   - **1 项目 1 共享支 + 1 车次 1 共享区**（上限 `5/7 = 1+3/5+1 wt-qc`，禁按人/单/返修/SHA 增殖，`[GATE1_WORKTREE_QUOTA]`）；白名单共享编译、序列化 `git add/commit` 防 `.git/index.lock`，短命 ref（`feat/t<N>-<单号>`）/detached HEAD 直合唯一共享支（小修 `fix/<单号>`，`[GATE1_INTEGRATION_BRANCH_CAP]`）。
   - **5 步双关与己方回合收敛交接**（`shu-code-worktree-merge`/`fa-code-batch-train`）：拉 `origin/$B` 施工 → 编过+L1 过 `require-ancestor origin/$B` 并**在己方回合完成 4 项真自查收敛干净再导仓外快照切下厢（禁甩半成品给 QC/QA 或门禁擦屁股）** → 返修用路径隔离 `git stash push -m "wip/<branch>/<task>" -- <独占路径>`（未跟踪改仓外 patch，**禁 `-u`/`wip:`**）切原会话修净 `'stash@{n}'` 恢复 → QC+QA 双过合 `$B`；**禁直推 `main`/公网或擅改底座**。
2. **阴阳两类选卡 + 高效减负**：阴类用 `dao select-chain` 一次选齐（同类 `dao reuse`）；阳类带「入口道卡+目的+本岗」调 `dao search` 自动过滤置顶偏好包；真缺卡走三步法（核前 3→`dao nocard` 先干→测通提缺口），阴类写错立停上报。
3. **改前 `how+why` 核查、减法优先、轻扫日志与基准清单（`DAO-183`）**：
   - **亮假设、`how+why` 与减法优先**：歧义先亮假设问清；重构/升级前先查清现行行为 **`how`** 与历史提交/ADR/不变量意图 **`why`**，**减法优先**（先删死码/冗余分支再考新增，不为单次逻辑强抽抽象/加未要求配置）；多步列 `[步骤] -> 验证：[检查项]`。
   - **改前轻扫日志与基准清单**：升级/修 Bug 前扫近期日志与总账暗病（文档/首次冷启明标跳过）；附参考端/原型时严格 1:1 守逐控件、色板与配置/词库规格，禁缩水。
4. **最小 diff + 提审前 `/deslop` 与 `comment-sicko` 净源门禁（`DAO-183` P1）**：日常需求/修 Bug 在正确源头层只改必需行（禁表层补丁/延时盖底层缺陷），不顺手改邻近未坏代码；**提审前必跑 `/deslop`+`comment-sicko` 净源**——清净 AI 叙事注释（`// fix X`/`// updated for Y`）、注释掉的代码尸体、权宜说教、死兜底分支与无关 diff 噪声，仅留许可证头、公开 API 文档与非显而易见的外部约束（正=仅留许可证与外部约束；反=diff 塞满 `// fix` 自我解说、死兜底与注释尸体）；降熵（`shi-code-de-entropy`）清旧不留双轨，维护（`shi-code-maint-loop`）守 `fa-code-de-entropy-triage` 5 红线。
5. **禁删改/弱化既有测试（一票打回）**：严禁删/注/跳旧断言或消音告警；规格变改老预期单列「旧/新预期/规范依据」审批并交测审复核。
6. **开发主责收敛：4 项真自查（接 `upfront_self_check`）+ 范围增量 1:1 + 一步 `finish`**：批量脚本 1 轮出果；调试跑定向单测，收口跑齐 `qi-code-build-gates` 全回归；高观测模块过 L0–L3 DFX（`fa-code-design-review`，纯算法免 INFO）；5 大关口（`G-no-stub`/`G-core-path`/`G-live-seam`/`G-idle-cpu-1pct`/`G-doubt-reconciled`）**禁自跳**，附实证核 0 `MISMATCH`。
   - **开发 4 项真收敛自查（Rule C1，`DAO-189`/`DAO-190`）**：① **坏输入/边界反证**（非只读/文档/错字编码必实跑并留 `>=1` 条坏配置、缺字段、并发兄弟行、切域或故障注入反证，**仅跑正常路径直接打回**）；② **跨模块/前后端字段 1:1 对账**（逐字段核真实生产端与消费端源码，0 猜字段/0 假回退）；③ **涉 UI 几何与真渲染自查**（触及 UI/SVG/布局核真实渲染或包围盒 0 重叠/截断/空白与 0 Console Error，后端/CLI 免）。
   - **前置预检与正反例**：④ **1 秒 `dao preflight` + `select-chain` `upfront_self_check` 核销**（0 写盘，1 次清零缺门禁/清单/档位错、`git diff -U0 <base>..HEAD` 0 误删前提/阈值/旧断言 + `/deslop` 净源 + 原则决策证明）。正=先做 4 项真自查再 `dao preflight` 交收敛成品；反=只跑正常路径交卷把边界/遮挡/字段错甩给测审或门禁返工。
   - **范围增量 1:1 核销（H4 防画蛇添足）+ 改卡洁净与四级升维**：核 `git diff` 每项新增可见功能/入口/配置/重构 1:1 映射 1 号槽原话或冻结规格 ID，无映射立删（触及行微洁净免）；改卡另核字节/正文帽、行长（`<=880B`/`gt900=0`）、LF（`CR=0`）、2 秒 `git grep` 跨卡一致、引号验参、快照/`batch-draft` 对账及 `couple-check`/`oss-check`/`check`。同类复发 `>=2` 次按「架构→门禁→行为测试→文档」四级升维（`fa-ti-judge`/`fa-ti-revise`）。
   - **交卷回报硬帽与指针门铃（Rule C3）**：异步交卷回报与内部完工回执严控 **`<=1,500 B` 且 `<=20` 行**，禁复贴长报告，仅传 `#seq`/`task_id`/路径+SHA12（1 号槽原话原文穿透）并仅 `@` 下一行动岗禁 CC（`shu-ti-handoff`/`shu-ti-dynamic-scheduler`）。
   - **跨组弹性支援（Event E）**：本域 `ready_backlog==0` 而兄弟积压 `>=6` 零重叠文件且无刹车，同 WT 支援（序列化提交、继 `parent_task`/`expected_scale`、完归池）。
7. **两块水位表换班（MPSC）+ `dao lock`**：压后核 `≤ 2 KB STATE.md`；两块水位表、1M 边界换新与红区自主换班（写 `≤ 2 KB` 独立交接单、禁抢写 `STATE.md`、模型中立禁私切）详 `shu-ti-wave-foreman`/`shu-ti-handoff`。`dao lock` 期日常开发与私有包 `dao draft` 放行，框架/公有缺口走 `dao report-gap`，禁绕锁直改 `ti/` 或 `yong/*/public/`。

## 执行清单

1. 核派单（白名单/省略项/禁削弱测试/`Done means`/基准清单）；歧义先问清；改前轻扫日志暗病（豁免明标）
2. 调 `dao start-task`（阴类 `select-chain`/阳类 `search`）；多步先列 `[步骤] -> 验证：[检查项]`
3. 在车次共享区（`5/7`）基于 `origin/$B` 短命 ref 施工，序列化 `git add/commit`（最小 diff、降熵清旧、1:1 守清单）
4. 交回前在己方回合过 **4 项真自查**（坏输入/字段 1:1/UI 渲染/`dao preflight`+`upfront_self_check`）、范围增量 1:1 与 DFX
5. 批量脚本 1 轮出果；收口过 `dao-code verify --cwd . --require-ancestor origin/$B --max-worktrees <5|7>` 与 `qi-code-build-gates`（`≤5` 常态槽合完切回最新主线+`git clean -fd`+删已合临时分支原地复用护 SSD，仅冲刺 `7->5` 缩容或退废弃实验分支才 `git worktree remove --force && git worktree prune` 防 `[GATE4_WORKTREE_CLEANUP_INCOMPLETE]`，`S1230-180343`）
6. 一步 `dao finish`（附门禁实证与收敛快照），交 `<=1,500 B`/`<=20` 行三栏回报后再切下厢（返修用路径隔离 `stash` 切原会话）

## AI 做不到的

改既有测试老预期、豁免 5 大关口、越界改底座、解锁 `dao unlock` 及推 `main`/公网，整理 `A（推荐）/ B / C` 报人拍板。

## 做法

### 一、各栈自检底线速查

- **C11/底座**：`-Wall -Wextra -Werror` 0 告警、受影响 `ctest` 全绿、内存/并发过 SLUB/ASan 0 泄漏、`clang-format` 与静态检查全绿。
- **前端/Web**：协议对账、typecheck、lint、test 全 `exit 0` + 双主题实图核验。
- **移动端**：`check-mobile`、`dart analyze --fatal-infos`、`flutter test` 全绿 + 真机冷启留证。
- **行数与账本**：守 `qi-code-build-gates` 5 档上限（老文件只降不涨）；有 `dao-code` 同步 `doc/tc/tracker/verify`，纯本机用 `dao` 账本留证。

### 二、6 维代码评审指针自查表（全研发流唯一正本，供开发自检与架构产后复核，禁跨卡抄写）

|评审维度|必查要点|规范正本指针|
|---|---|---|
|1. 设计与需求对齐|忠实实现冻结详设、`AR-xx` 与装配表，0 字段漂移与影子状态|`fa-code-stage-doc`、`shu-code-state-decouple`|
|2. 公共接口与安全|公共 API **零调用方私有业务泄漏**、边界验参、分层错误码（禁 `ASSERT`）|`fa-code-design-review`、`shu-code-api-idempotency`|
|3. 错误与资源清理|全分支释放句柄/内存、`DM_LANE_DB`、`close_cb` 防 UAF、C11 安全编码红线|`shu-code-dm-foundation`、`shu-code-security-audit-playbook`|
|4. 热路径性能|0 主线程阻塞 I/O、0 热路径日志风暴、有界队列与超时背压|`shu-code-minimal-highperf`、`fa-code-design-review`|
|5. 可读性与复杂度|守 5 档行数/单函数 `≤150L`/嵌套 `≤4`，0 横向压行与跨文件寄养|`qi-code-build-gates`、`fa-code-macro-qa-audit`|
|6. 单测与边界覆盖|0 删弱旧断言，补齐负向/边界单测并可独立重放|`fa-code-testcase-issue`、`shu-code-tc-tracker`|

## 做到什么算好

- 0 越界、0 删弱断言、0 `MISMATCH`，过 `dao preflight`+负向自测、DFX 与门禁全绿，换会话读本卡+本岗卡+`STATE.md` 零失忆续工。

## 为什么成立

把开单、查卡、前置自检、DFX、1:1 清单与快照交接收进基线卡，下游各岗零漂移。

## 什么现象说明它可能错了

- 交回被抓越界/删断言/黑盒刷屏或仅正常路径自测：漏前置自检或 DFX；小需求写绕/顺手重构或 `MISMATCH`：违原则 3–6，立纠。

## 来源与继承

- 承 `shi-code-team`/`shi-ti-base-common`，下挂 `shi-code-team-{core,fe,mobile,integrate}`；v4–v20（DAO-089–189）。
