---
id: shu-code-rc-pipeline-verify
layer: 术
mode: 固定
title: 双缓冲测试、3 问 10 秒缺陷分流与 2 道防坑锁及指纹增量 S5b 复测术
parent: [fa-code-batch-train]
uses: [dao-code-truth, fa-code-verify, shu-code-worktree-merge, shu-code-cli-multidevice-qa, shu-code-floor-guard-ratchet, shu-ti-tier-dispatch, shu-ti-boundary-whitelist, shu-ti-acceptance-terms]
roles: [测试, 质检, 架构, 薄主控, 发布]
use_when: 多端列车 S5b 验收、RC 多轮收口、判定硬阻断或非阻断扫完、双缓冲修 RC(N+1) 或指纹增量 S5b 复测时
not_when: 单人单文件微修、纯文档变更，或非研发流（video/novel/ops/theme 严禁套用）
problem_types: ["局部P1断批致串行重打包", "测RC(N)时开发空等或偷渡新需求", "改UI跳过Core/跨端接缝", "漏检配置/锁文件/签名漂移", "拿缺陷版当基线或链式洗白", "dao finish虚报全量重跑"]
preconditions:
  - 已切出不可变快照 RC(N)（commit_sha + 完整包与配置清单 SHA-256）
  - 已区分测试机与编译宿主机（禁同机并跑重编译与空载压测）
  - 启用增量 S5b 须有同列车同祖先 <=24h 内独立全绿完整 S5b 基线（如 RC0）
lifecycle: 在用
version: 2
derived_from: 挂 fa-code-batch-train（协同 fa-code-verify）；v1（DAO-124）；v2（DAO-129）3问分流与2道硬锁正本、触发器#5
---
# shu-code-rc-pipeline-verify 双缓冲流水线测试、非阻断整批扫完与指纹增量 S5b 复测术

## 原则

1. **非阻断整批扫完 vs 4 条硬阻断止损**：QC 扫 `RC(N)` 仅命中以下 **4 条 P0 之一**即中止本轮并升一级总监：① 目标包安装失败、启动崩溃或反复退出；② 核心通信/鉴权/主连接全断致后续用例无法进入被测路径；③ 触发 P0a/P0b（毁数据、未授权公网外联、失控 CPU/内存飙升）；④ 同一前置依赖损坏致 `>= 3` 个不相关用例连续级联失败。其余局部功能/UI/边缘缺陷须**记单扫完全批**。
2. **双缓冲 `测 RC(N) || 修 RC(N+1)`（隔离 + `DAO-123` 不越级 + 白名单）**：
   - `RC(N)` 冻结只读（`<rc_n_sha>` + 完整包清单 `SHA-256`），禁碰在测分支与在测机；**禁在正跑 `RC(N)` `<1.0% CPU` 空载或 `600s` 压测的物理机起 `RC(N+1)` 重编译**（全项目守 `sum(heavy_build_quota) <= 2`）。
   - 非阻断 R1 由 QC 负责人（`parent_bot_id == 0`）直通二级架构师（`shi-code-team-test` §5），二级在 `quota=<N> heavy_build_quota=<M>` 内同回合批派三级隔离修 `RC(N+1)`（合规可走 `shu-ti-boundary-whitelist` `[tiny-hotfix]`），**一级严禁越级直拉 `parent_bot_id != 0` 三级**；硬阻断/跨域/同缺陷连败 `>= 2` 轮/切版窗口升一级统筹二级。
   - `RC(N+1)` **仅收本轮 `RC(N)` 缺陷 ID 修补与回归**（0 新功能/0 顺手重构/0 跨期 P2）；切版前过复核+`<10–30s` `shu-code-floor-guard-ratchet`+L1，守三层分支（`proj/<name>` 合入、验完三档反合 `trunk`）与内网 RC 4 锁；QC 轮次与 QA 按等级分轨（P0 2 轮/P1 R3 总监裁决）隔离。
3. **指纹增量 S5b（独立全绿锚点 + 双核清单 + 接缝永不跳 + 7 触发器）**：
   - 唯一锚点：同项目同 `origin/<integration_branch>` 祖先上**独立全绿（`achieved=达到`, `doubles=none`, `0 FAIL/BLOCKED`）的完整 S5b 基线 `<base_rc_sha>`（如 `RC0`；无则跑全量）**，附 `base_dao_task_id`；`24h` 与 `<= 2` 轮自其起算，**禁链式延寿或复用 `BLOCKED`/`部分`/缺陷版**。
   - 全层核当前清单 `SHA-256`，复用层再比 `<base_rc_sha>`；仅复用**未改层单机长耗项**（Mobile 3 连冷启/横竖屏、pure headless 600s 压测）且核无 `RC(N)` 脏态；**永不跳过**：① 变更层回归与 `>= 3` 次稳定；② **变更端↔交互未改端接缝**（新 UI↔Core 10s `<1.0%`/RPC、Desktop↔Mobile 同步）；③ 主路冒烟；④ 独立 QA 抽验与**一票退回全量权**。7 触发器见做法二。
4. **`dao finish` 三场景诚实记账（对齐 `dao_session_gates.c`/`dao_session_ops.c` 与 `shu-ti-acceptance-terms` #4）**：见做法三，强制披露 `delta_s5b(...)` 与 4 列对照表，绝不谎称 N/N 全重跑。

## 执行清单

1. 锁 `RC(N)` 快照与包清单 `SHA-256`，分片扫全批；仅命中 4 条硬阻断中止，余者记单扫完
2. 非阻断 R1 直通二级架构师在 `quota=<N>` 内派三级隔离修 `RC(N+1)`（避压测机、禁越级）
3. `RC(N)` 扫完核 `RC(N+1)` 缺陷 ID 白名单，过复核+`<10–30s` 棘轮+L1 并守三层分支（`proj/<name>` 合入、三档反合 `trunk`）后切版
4. S5b 前核 7 触发器与全绿 `<base_rc_sha>`；全层核当前清单、复用层再比基线，变更层与跨层/跨端接缝 100% `L3-live` 实跑
5. 填 4 列对照表按三场景口径 `dao finish`（`达到/部分/没达到`），交独立 QA 核验（握一票退回全量权）

## AI 做不到的

拍板带 P0 强扫、特批超 `24h` 或 `> 2` 轮免全量 S5b，或放行 `BLOCKED` 端上线，须用户决定。

## 做法

### 一、双缓冲流水线 × 两级不越级协同表

| 阶段/事件 | 责任路由（对齐 `DAO-123`） | 硬纪律与防滑坡边界 |
| --- | --- | --- |
| **`RC(N)` 非阻断（R1）** | QC 负责人（`parent_bot_id==0`）→ 二级架构师 → 三级开发 | QC 记单扫完 `RC(N)`；二级同回合按 `quota=<N>` 派三级隔离修 `RC(N+1)`，一级零越级 |
| **硬阻断/跨域/`>=2` 轮** | QC 负责人 → 一级总监 → 统筹二级工头 | 命中 4 叫停线立刻中止 `RC(N)`；禁在跑 `RC(N)` 空载/600s 压测机起重编译 |
| **单次攒包切 `RC(N+1)`** | 二级架构师 + 发布岗（一级定窗口） | 仅收 `RC(N)` 缺陷 ID；过复核+`<10–30s` 棘轮+L1；与 QA 分轨（P0 2 轮/P1 R3 总监裁决）隔离 |

### 二、7 条自动回退全量 S5b 触发器（命中任 1 条即 0 复用）

1. 触碰公共头文件、共享 Schema、RPC/线缆协议或数据库结构；
2. 触碰构建/打包签名脚本、版本号、底座依赖（如 `libdm`）、**外置运行配置/默认偏好、特性开关、i18n 词库、依赖锁文件（`*.lock`）、签名 entitlements/manifest、内置资源或 TLS SPKI 钉扎**；
3. 触碰鉴权、会话状态机、跨端同步协议或网络传输层；
4. 自 `<base_rc_sha>` 起连续增量复测 **`> 2` 轮**（第 3 轮强制跑全量 S5b）；
5. `<base_rc_sha>` 超 **`24h`**；或项目期 `origin/proj/<name>` 入非本轮提交；或反合 `trunk` 锁已验 `P=<s5b_tested_sha>` 与分类基线 `T_old` 后，`P` 变动或 `origin/trunk` 在 `T_old` 后再新增提交（已分类且 0 高危的 `$P..$T_old` 本身不触发 #5）；
6. 任一层**可安装完整包 + 随包配置清单 `SHA-256`** 缺失、不匹配当前清单（或复用层不匹配全绿基线清单）或无法复核；
7. 目标物理测试机残留 `RC(N)` 旧进程或脏状态污染。

### 三、4 列《指纹增量复测对照表》与 `dao finish` 三场景口径

| 层/端 | diff 与完整包清单 `SHA-256` | 本轮动作（实测或锚定全绿基线复用） | 跨层/跨端接缝与回归实证 |
| --- | --- | --- | --- |
| `<layer_or_device>` | `0f` 或 `<N>f` + `<pkg_sha256>` | `[L3-live:<curr_sha>]` 或 `[delta-reused:<base_sha>·<base_task>·<age_h>h]` | 改动回归 + 新 UI↔未改 Core 10s `<1%` + 新端↔未改端互联实证 |

- **场景 A（增量 S5b 全过，0 `BLOCKED`）**：`coverage=<N>/<N> tier=L3-live doubles=none achieved=达到`，`result` 与 `evidence.G-core-path` 强制附 `delta_s5b(live=<K>/<N>, reused=<N-K>/<N>, base=<base_rc_sha>, base_task=<T-...>, round=<1|2>/2)` + 上表（QA 握一票退回全量权）。
- **场景 B（中间轮 `RC(N)` 扫完有缺陷或硬阻断中止）**：`coverage=<swept>/<N> tier=L3-live achieved=部分`（硬阻断中止填 `没达到`）`effect<=4`，附缺陷清单。
- **场景 C（任一端 `BLOCKED`/`BLOCKED_HW`、兼容桩或校验失败）**：`coverage=<verified>/<N>`（`<N`）`achieved=部分` `effect<=4`（兼容桩 `doubles=partial`），禁借复用掩盖未过端。

### 四、2 组最短中性正反例

- **正例 1**：`<proj_x>` 3h 前全绿 `RC0`（`<rc_0_sha>`, `T000`, `achieved=达到, doubles=none`）；`RC1` 扫出 3 UI 缺陷 → QC 直通架构师按 `quota=2` 派 `<dev_a>` 独立机修 `RC2`（避 `<host_soak>`），过复核+`<10–30s` 棘轮切 `RC2`；7 触发器全 0 后 `L3-live` 跑 UI + 新 UI↔Core 10s `<1%` + Desktop↔Mobile，复用 `RC0` Mobile 冷启与 headless 600s，填 `coverage=8/8 tier=L3-live doubles=none achieved=达到` 附 `delta_s5b(live=3/8, reused=5/8, base=<rc_0_sha>, base_task=T000, round=1/2)`。
- **反例 1（禁）**：1 个按钮错位即停测重打 `RC1b/RC1c`；越级直派在 `<host_soak>` 编译顺塞需求；或改 UI 跳接缝。
- **正例 2**：`RC2` 改 `default_prefs.json`/`pubspec.lock` → 命中 #2 回退 8/8 全量；锁屏填 `coverage=7/8 achieved=部分`。
- **反例 2（禁）**：拿缺陷 `RC1` 锚 `RC2`、`RC3` 复用 `RC2` 刷 `24h`、洗白 `BLOCKED` 或报 `8/8 achieved=达到` 隐瞒复用。

### 五、新问题 3 问分流与 2 道防坑硬锁（全仓正本）

| 顺位 | 二元问题（严格 1→2→3 先定级别与资格） | “是”的执行动作 | 否 |
| :-: | --- | --- | :-: |
| **1 问** | **真 P0？**（泄密/毁数据/主路崩/假桩/死循环/P0c） | **立刻插队（`P0 WIP ≤ 1`）**：同支命名 `stash`，跨支救 `trunk` 优先空闲 worktree；**常车/封箱均禁容忍** | 2 问 |
| **2 问** | **合资格本车 P1？**（先排全部 P2 与封箱非核心 P1，再核属本车改动或主路） | **留本车闭环**：双缓冲扫 `RC(N)` 修 `RC(N+1)`；守 `DAO-127`（R1/R2 修，R3 总监选再改 1 轮或 `[tolerate_and_proceed]` 转 3 问） | 3 问 |
| **3 问** | 其余全部（**全部 P2**、封箱非核心 P1、无关老问题、新想法、R3 容忍、**已关旧车新缺陷**） | **建单或挂 `tolerated_debts[]` 滚下车次/下版第 1 车次**（不重开旧车；封箱非核心 P1 呈老板确认，禁塞已封车） | — |

- **封箱核心 P1 3 标尺**：① PRD/S0 主路径；② 安装/升级/启停/鉴权/持久化/跨端同步回归；③ 冻结 S3 必过项。
- **防坑锁①（防扯皮锁，仅限已过级别与封箱资格校验的合资格 P1）**：先判级别（**全部 P2 先进 3 问**）与封箱 3 标尺（**封箱非核心 P1 进 3 问**），仅合资格 P1 落本车改动文件或主路归 2 问，未碰无关模块老问题归 3 问；**已关闭旧车次新缺陷一律记下车次技术债，严禁重开已关闭车次**。
- **防坑锁②（防越界撞车锁，严格按 `c → a/b` 顺位）**：修 Bug 需动白名单外共享核心文件立即停手——`c)` **`S5b` 封箱期最先拦截（无视占写）**：改共享头/协议/配置由总监批按缺陷 ID 串行修并**强制触发 #1–#3 升全量 S5b**；`a)` **仅限 `S4/S5a` 未占写**：**先核 `shu-ti-boundary-whitelist` 准入资质（禁触公共契约/架构/安全红线，禁仅凭 `≤ 2` 文件放行）**，合资质方签 `slice_scope_micro_expand`（`≤ 2` 相邻文件），不合资质共享契约一律升级；`b)` **仅限 `S4/S5a` 已占写**：车次号小者优先串行，后行 `stash` 后 `rebase`（超 2 共享文件或改契约拆单滚下车并标预研 `INVALIDATED`）。

## 做到什么算好

- 0 非阻断断批、0 越级、0 压测机污染、0 新需求偷渡、0 跳过接缝、0 缺陷基线/链式洗白或虚报全量。

## 为什么成立

构建增量（`DAO-122`）+ 双缓冲 + 3 问分流 + 2 锁 + 指纹增量以 4 叫停线、不越级、全绿锚点与 7 触发器封死滑坡，提速零降质。

## 什么现象说明它可能错了

- 崩仍硬扫违 4 叫停线；改配置/锁文件、缺陷当基线或跳接缝报全绿：QA 一票退回全量。

## 来源与继承

- 挂 `fa-code-batch-train`，引 `uses` 各卡（含 `fa-code-verify`）；v1–v2（DAO-124/129）。
