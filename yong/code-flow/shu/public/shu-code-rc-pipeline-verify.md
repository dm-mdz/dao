---
id: shu-code-rc-pipeline-verify
layer: 术
mode: 固定
title: 双缓冲流水线测试、非阻断整批扫完与指纹增量 S5b 复测术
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
version: 1
derived_from: 继承 fa-code-batch-train（协同 fa-code-verify）；承接 DAO-124（G1223-202626 老板核心意图转述：不阻塞的缺陷整批扫完，测一批时开发并行修下一版，对齐构建增量降多轮 RC 耗时）
---
# shu-code-rc-pipeline-verify 双缓冲流水线测试、非阻断整批扫完与指纹增量 S5b 复测术

## 原则

1. **非阻断整批扫完 vs 4 条硬阻断止损**：QC 扫 `RC(N)` 仅命中以下 **4 条 P0 之一**即中止本轮并升一级总监：① 目标包安装失败、启动崩溃或反复退出；② 核心通信/鉴权/主连接全断致后续用例无法进入被测路径；③ 触发 P0a/P0b（毁数据、未授权公网外联、失控 CPU/内存飙升）；④ 同一前置依赖损坏致 `>= 3` 个不相关用例连续级联失败。其余局部功能/UI/边缘缺陷须**记单扫完全批**。
2. **双缓冲 `测 RC(N) || 修 RC(N+1)`（隔离 + `DAO-123` 不越级 + 白名单）**：
   - `RC(N)` 冻结只读（`<rc_n_sha>` + 完整包清单 `SHA-256`），禁碰在测分支与在测机；**禁在正跑 `RC(N)` `<1.0% CPU` 空载或 `600s` 压测的物理机起 `RC(N+1)` 重编译**（全项目守 `sum(heavy_build_quota) <= 2`）。
   - 非阻断 R1 由 QC 负责人（`parent_bot_id == 0`）直通二级架构师（`shi-code-team-test` §5），二级在 `quota=<N> heavy_build_quota=<M>` 内同回合批派三级隔离修 `RC(N+1)`（合规可走 `shu-ti-boundary-whitelist` `[tiny-hotfix]`），**一级严禁越级直拉 `parent_bot_id != 0` 三级**；硬阻断/跨域/同缺陷连败 `>= 2` 轮/切版窗口升一级统筹二级。
   - `RC(N+1)` **仅收本轮 `RC(N)` 缺陷单 ID 定向修复与回归用例**（0 新功能/0 顺手重构/0 跨期 P2）；扫完切版前过整合复核 + `<10–30s` `shu-code-floor-guard-ratchet` + L1，守 `fa-code-batch-train` §4 `trunk <-> release/*` 双向同步与内网 RC 4 锁；QC 轮次与测绿后 QA `S5b` `max_rework_rounds = 2` 隔离。
3. **指纹增量 S5b（独立全绿锚点 + 双核清单 + 接缝永不跳 + 7 触发器）**：
   - 唯一锚点：同列车、同 `origin/trunk` 祖先上**独立全绿通过（`achieved=达到`, `doubles=none`, `0 FAIL/BLOCKED`）的完整 S5b 基线 `<base_rc_sha>`（如 `RC0`；无全绿基线必跑全量 S5b，禁拿含缺陷版当基线）**，附 `base_dao_task_id` 与报告；`24h` 与 `<= 2` 轮自 `<base_rc_sha>` 起算，**禁链式延寿、禁复用 `BLOCKED`/`achieved=部分` 或缺陷版**。
   - 全层先核各自当前包与当前清单 `SHA-256`，复用层再逐字节核对匹配 `<base_rc_sha>`；仅限复用**单机物理独立未改层长耗项**（未改 Mobile 3 连冷启/横竖屏、无 UI 依赖纯 headless 600s 压测）且核无 `RC(N)` 脏态；**永不跳过**：① 变更层回归与 `>= 3` 次稳定；② **变更端 ↔ 全部直接交互未改端的跨层/跨设备接缝**（新 UI↔未改 Core 10s `<1.0%`/RPC 频次，及新 Desktop↔未改 Mobile 同步）；③ 主路冒烟；④ 独立 QA 冷盲抽验与**一票退回全量否决权**。7 触发器见做法二。
4. **`dao finish` 三场景诚实记账（对齐 `dao_session_gates.c`/`dao_session_ops.c` 与 `shu-ti-acceptance-terms` #4）**：见做法三，强制披露 `delta_s5b(...)` 与 4 列对照表，绝不谎称 N/N 全重跑。

## 执行清单

1. 锁 `RC(N)` 快照与包清单 `SHA-256`，分片扫全批；仅命中 4 条硬阻断中止，余者记单扫完
2. 非阻断 R1 直通二级架构师在 `quota=<N>` 内派三级隔离修 `RC(N+1)`（避压测机、禁越级）
3. `RC(N)` 扫完核 `RC(N+1)` 缺陷 ID 白名单，过整合复核+`<10–30s` 棘轮+L1 及 `trunk<->release/*` 同步后单次切版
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
| **单次攒包切 `RC(N+1)`** | 二级架构师 + 发布岗（一级定窗口） | 仅收 `RC(N)` 缺陷 ID；过整合复核+`<10–30s` 棘轮+L1+`trunk<->release/*` 同步；隔离 QA `max_rework_rounds=2` |

### 二、7 条自动回退全量 S5b 触发器（命中任 1 条即 0 复用）

1. 触碰公共头文件、共享 Schema、RPC/线缆协议或数据库结构；
2. 触碰构建/打包签名脚本、版本号、底座依赖（如 `libdm`）、**外置运行配置/默认偏好、特性开关、i18n 词库、依赖锁文件（`*.lock`）、签名 entitlements/manifest、内置资源或 TLS SPKI 钉扎**；
3. 触碰鉴权、会话状态机、跨端同步协议或网络传输层；
4. 自 `<base_rc_sha>` 起连续增量复测 **`> 2` 轮**（第 3 轮强制跑全量 S5b）；
5. 基线 `<base_rc_sha>` 超 **`24h`**，或 `origin/trunk` 合入非本批新提交；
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

- **正例 1**：`<proj_x>` 3h 前有独立全绿 `RC0`（`<rc_0_sha>`, `T000`, `achieved=达到, doubles=none`）；后 `RC1` 扫批遇 3 个非阻断 UI 缺陷 → QC 直通二级架构师按 `quota=2` 派 `<dev_a>` 于独立机修 `RC2`（避 `<host_soak>`），扫完过整合复核+`<10–30s` 棘轮单次切 `RC2`；7 触发器全 0，全层核当前清单，未改 Mobile/Core 再核匹配 `RC0` → `L3-live` 跑 UI 回归 + 新 UI↔未改 Core 10s `<1%` + 新 Desktop↔未改 Mobile 同步，复用 `RC0` Mobile 冷启与 headless 600s 压测，回执 `coverage=8/8 tier=L3-live doubles=none achieved=达到` 附 `delta_s5b(live=3/8, reused=5/8, base=<rc_0_sha>, base_task=T000, round=1/2)`（无全绿 `RC0` 必跑全量）。
- **反例 1（禁）**：遇 1 个按钮错位即停测重打 `RC1b/RC1c`；一级越级直派 `<dev_a>` 在 `<host_soak>` 编译 `RC2` 顺塞新需求；或改 UI 跳过新 UI↔未改 Core 空载与跨端同步。
- **正例 2**：`RC2` 改了 `default_prefs.json` 或 `pubspec.lock` → 命中触发器 #2 自动回退 8/8 全量 S5b；单机锁屏如实填 `coverage=7/8 achieved=部分`。
- **反例 2（禁）**：拿含 3 缺陷的 `RC1` 锚定 `RC2`，或 `RC3` 复用 `RC2` 刷新 `24h`；把基线中 `BLOCKED` 7 号机洗白；或报 `8/8 achieved=达到` 隐瞒 5 台复用。

## 做到什么算好

- 0 非阻断断批、0 越级、0 压测机污染、0 新需求偷渡、0 跳过接缝、0 缺陷基线/链式洗白或虚报全量。

## 为什么成立

构建增量（`DAO-122`）配双缓冲与指纹增量 S5b，以 4 叫停线 + `DAO-123` 不越级 + 全绿单锚点 + 7 触发器 + 接缝永不跳 + 透明记账封死滑坡，提速零降质。

## 什么现象说明它可能错了

- 守护崩仍硬扫：违 4 叫停线；改配置/锁文件、拿缺陷版当基线或新 UI 引 Core 风暴报增量全绿：QA 一票退回全量。

## 来源与继承

- 挂 `fa-code-batch-train`，引 `uses` 各卡（含 `fa-code-verify`）；v1（DAO-124，承接 `G1223-202626`）。
