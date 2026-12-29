---
id: fa-code-design-review
layer: 法
mode: 固定
title: 架构、本地 HTML 原型、底座归属与事前对抗质疑评审法（S1–S2）
parent: [dao-code-arch]
uses: [fa-ti-adversarial-doubt, shu-code-dm-foundation, shu-code-state-decouple, shu-code-worktree-merge, shu-code-minimal-highperf]
gates: [G-doubt-reconciled]
roles: [架构]
use_when: 任何新应用/新模块进入 S1–S2 概设与详设、界面新增交互、或遇到底座能力缺口与状态机/协议重构拍板前
not_when: 仅修复单一函数局部计算错误且不改变接口、状态机、UI 结构、跨模块契约或底座边界时
problem_types: ["跳HTML原型写UI返工", "补丁盖设计缺陷", "私改libdm或手写OS轮子", "契约未审并行", "1%边角建平行API", "1%重模块挤占99%主路", "漏盘兄弟仓造假壳", "事前质疑缺剥离推理", "高观测黑盒或热路径刷屏"]
preconditions:
  - 通读本分期 SOW/PRD、既有架构与 ADR/GLOSSARY
  - 明确目标项目与公共底座（如 DM）仓库边界
  - 评审覆盖架构/主控、受影响模块视角与决策用户
lifecycle: 在用
version: 11
derived_from: 继承 dao-code-arch；v8–v10（DAO-105–145）；v11（DAO-147）零损合入原 shu-code-deep-module-simplify 深模块 4 试金石与双设计
---
# fa-code-design-review 架构、本地 HTML 原型与底座归属评审法

## 原则

1. **先本地 `.html` 原型再写 UI**：新页或核心交互先交单文件 `.html`（双主题、关键态、最小控件集）并真浏览器截屏自验拍板，禁直堆前端码。
2. **底座 vs 业务四步裁决**：不私改底座、不手写 OS 轮子；按四步闭环沉淀进底座（如 `DM`）或归业务层。
3. **单真相源、契约先行与向上反思**：HLD/LLD 锁唯一状态源、线程亲和、协议 Schema 与删旧清单；叠补丁、双轨或堆开关退回重构。
4. **100× 质变 + 99/1 剪枝与双轴行数/内聚预算**：开篇给百倍质变根因思路，锁最小接口、99/1 砍掉清单、双轴行数与内聚预算及零依赖定位；拆文件仅按业务域/复杂度解耦，严禁跨文件寄养或机械硬切 `part2`，5 档行数标准与 `arch_line_whitelist.json` 审计红线（永不豁免函数级门禁）统一见 `qi-code-build-gates`。
5. **非平凡决策过 `fa-ti-adversarial-doubt`（`G-doubt-reconciled`）**：涉公共 ABI、跨模块协议、并发幂等或不可逆变更，动码前跑 `CLAIM → EXTRACT（剥推理）→ DOUBT（零上下文复述+跨模型征询）→ RECONCILE（禁 Contest 理解缺口）→ STOP（≤3 轮）` 留台账。
6. **99% 主路径排批 + 跨仓盘点**：99% 主路径真机可用前禁把 1% 重子系统排前批（核心延期须拍板）；新增工作台/插件/协议/工具先盘同工作区兄弟仓与现成工具链，有真产物禁另起炉灶或造假壳。
7. **DFX 可维可测分级（华为 VRP / 华三 Comware）**：仅严卡高观测模块（状态机/硬件驱动/编解码/跨进程跨机协议/音视频管线/守护进程），摒弃按代码行数百分比一刀切；纯算法/格式转换/无状态工具严禁强塞 INFO，仅返精确错误码由上层限流记账；极小文案/配色改单免设计期 DFX 评审。
8. **多端仓日常小中单 3 行多端齐口声明（`DAO-116`）**：多端仓（`≥ 2` 套独立端侧代码库）改动共享业务规则、过滤口径、状态机或共用交互的常规小中单，S2 详设必附 **3 行多端齐口声明**，严禁静默漏端标 `COMMITTED`（正本见 `shu-code-four-tables-parity`；纯后端或单端专属 OS 壳层 1 句标「单端专属」豁免）。
9. **公共平台/框架接口层隔离与零调用方业务泄漏红线**：平台、框架或底座对外公开的 API/Schema/CLI 必须按**通用能力**抽象建模，**严禁嵌入单一调用方的私有业务场景、私有枚举或私有裁决字段**（单模块内部私有函数豁免）。正例 = 平台暴露通用 `POST /api/v1/ai/eval`（`{prompt,input,schema,timeout_ms}`）供多业务复用；反例 = 通用框架 API 写死某调用方专属审核枚举。
10. **深模块 4 试金石、4 类依赖接缝与双设计（合入 `shu-code-deep-module-simplify`；保行为简化见 `fa-code-de-entropy-triage`）**：
    - **4 试金石与 4 类依赖定接缝**：① **Deletion Test**（删后复杂度消失→透传壳内联；在多调用方炸开→保留深化）；② **Interface is Test Surface**（测试与调用方穿越同一外部接缝，总绕过接口测内部即切歪）；③ **1 vs 2 Adapter**（至少 2 个适配器如生产+测试/双后端才建抽象端口）；④ **Replace, Don't Layer**（深化合并后在深接口写行为测并删旧浅测）。深化按 4 类依赖选接缝：**In-process**（纯内存直合免适配）、**Local-substitutable**（本地替身如内存 FS/测试库，接缝留内部不外露）、**Remote but owned**（自有跨网，建 Port + 生产/内存双 Adapter）、**True external**（第三方不可控，依赖注入 Port + Mock）。
    - **Design It Twice**：关键新接口必派 **`3+` 个独立零上下文视角并行**给极端差异设计（极简 1–3 入口 / 强扩展 / 极简默认调用方 / 端口适配器，禁单人随手写 2 变体凑数），按深度、局部性与调用/测试共缝位置对比择优或融合。

## 执行清单

1. 通读前置文档与 ADR，盘点同工作区兄弟仓与现成工具链
2. 锁 99% 主路径排批序；涉界面先交 `.html` 原型并双主题截屏自验
3. 裁决底座 vs 业务（属底座建 `DM-GAP-*`）；审状态机、删旧（优先删死码与废弃兼容分支，禁删入口留旧骨头）、Schema、双轴行数预算与 `arch_line_whitelist.json` 候选；多端仓改共享规则附 3 行多端齐口声明（`shu-code-four-tables-parity`）
4. 高观测模块过第 9 项 DFX 最小清单（纯算法与极小文案/配色免审）
5. 非平凡决策跑 5 步对抗台账（`G-doubt-reconciled`），交 `A（推荐）/ B / C` 锁定放行 S4

## AI 做不到的

视觉定稿、改既有主页面、重大架构取舍、底座公开 ABI、批 99% 核心延期或弃用既有资产、裁决 `Valid trade-off`/`ESCALATE` 与跨模型 CLI 授权，须用户决定。

## 做法

### 一、S1–S2 设计评审九项必审清单

| 评审维度 | 必须交付物 | 拦回条件（任一命中即退回） |
| --- | --- | --- |
| 1. UI 与原型 | 单文件 `.html` 原型 + 双主题真浏览器截图 | 擅改既有主页面、堆手动开关、含 Emoji 或未签写 UI |
| 2. 底座归属 | 归属表（复用 `DM`/`DM-GAP-*`/业务层） | 业务手写 `#ifdef _WIN32` OS 轮子，或私改 `public/core/libdm/` |
| 3. 状态与并发 | 状态转换图 + 唯一真相源 + 线程泳道；多端仓改共享规则附 3 行齐口声明（`shu-code-four-tables-parity`） | 并行双状态源、热路径耦合写配置、跨线程裸碰事件循环，或多端仓改共享规则缺 3 行齐口声明 |
| 4. 换轨减熵 | 待删旧模块/死码与废弃兼容分支清单 + 0 旧调用门禁 | 引入新通道却无限期留旧轨，或只删入口留死码骨架未清 |
| 5. 协议并行 | `schema/protocol/rpc/*.json` + 按域 Worktree 切分 + `arch_line_whitelist.json` 候选审定（路径/内聚理由/上限） | 两并行岗位同改核心头文件未串行，或唯行数跨文件寄养/硬切 `part2`、借白名单豁免单函数 `≤150L`/嵌套 `≤4`/复杂度/零泄漏 |
| 6. 事前质疑 | `fa-ti-adversarial-doubt` 5 步台账（`G-doubt-reconciled`） | 传 `CLAIM`/推理、跳复述、`Contest` 理解缺口或 `Doubt Theater` |
| 7. 99% 排批 | 99% 高频主路径清单 + 批次顺序表 | 99% 主路径未端到端真机可用即排 1% 重子系统或未批核心延期 |
| 8. 跨仓复用 | 同工作区兄弟仓与现成工具链盘点表 | 漏盘现成真产物另起炉灶或造静态假壳占位 |
| 9. 公共接口与完整 DFX | 零调用方私活声明 + 高观测 L0–L3 与 DFR/DFS/DFT/DFU 4 行表 | 公共 API 渗单一调用方私活、黑盒/热路径刷屏/凭据落盘、缺背压超时或 S2 信任边界 |

### 二、DFX 硬尺子（华为 VRP / 华三 Comware）与底座闭环

- **唯一尺子（一次定界 + 两无红线）**：现网免重编凭运行日志 + 1 条只读诊断口 **1 分钟定界**到具体子模块与状态；**无日志风暴**（热路径严禁文本刷屏，异常走时间窗限流告警 + 停会话单行总账）与**零凭据落盘**。
- **横向 L0–L3 性能成本分层**：**L0** 编译期剥离（`DEBUG_ASSERT`/`DM_MEM_DEBUG`/ASan/逐帧 `TRACE`，Release 零开销）；**L1** 热路径无锁原子计数（`atomic_fetch_add relaxed` 约 `1ns`/次，零锁零 I/O，停流总账或诊断口读）；**L2** 控制面状态跃迁 + 时间窗限流异常告警 + 停会话单行总账；**L3** 动态按需开关（`debugging`/`dynamic_debug`，默认关近似零开销且带自动超时关保护）。
- **纵向命令双视图与退坡**：**常驻最小只读运维集**（`display`/`status`/`dump`，终身保留只读无副作用）与**导入期临时诊断口**（`diagnose`/`probe`，必须声明退出条件）分离。
- **完整 DFX 4 行扩展（`medium`/`large` S2 必核，纯算法/极小文案改单免）**：① **DFR 可靠性**：有界队列、背压、显式超时、断连恢复与优雅降级；② **DFS 设计期安全**：S2 锁定信任边界、鉴权点与威胁模型（不拖到 S5b 红队返工）；③ **DFT 可测性**：S2 预埋可测接缝与只读探针，避免测试期被迫造假桩；④ **DFU 可升级性（按项目按需启用）**：仅存量线上项目声明升级迁移与回滚边界，全新/未上线项目标 `N/A`（见 `shu-code-protocol-contract`）。
- **底座缺口四步闭环**：1. 需求评估（DM 三铁律：不碰托管面、三 OS 一致、不透明句柄）→ 2. 头文件契约（`.h` 参数 `≤ 5`、错误码完备）→ 3. 测试先行（跨平台单测 + `DM_MEM_DEBUG` 0 泄漏）→ 4. 审计后按 `VENDOR.txt` SHA-256 同步下游。
- **向下路由**：质疑 `fa-ti-adversarial-doubt`；极简 `shu-code-minimal-highperf`；底座 `shu-code-dm-foundation`；单真源 `shu-code-state-decouple`；行数/白名单 `qi-code-build-gates`；Worktree `shu-code-worktree-merge`。

## 做到什么算好

- 界面签 `.html` 原型、契约过 `G-doubt-reconciled`、底座走 `DM-GAP-*`、双轴行数与 `arch_line_whitelist.json` 候选过审（0 跨文件寄养、减熵先删死码）、99% 排批与跨仓盘点全过闸，高观测模块达标 DFX 唯一尺子与 L0–L3 分层。

## 为什么成立

写码远廉于返工与现网盲排；前置原型、对抗质疑、99% 排批与 DFX 建眼，以极小设计成本杜绝大返工与线上难定界。

## 什么现象说明它可能错了

- 改 3 行文案强跑原型/3 轮对抗或对纯算法硬塞 INFO 刷屏：违 `not_when` 与分层豁免；原型脱离 Schema 致落地缩水：原型期同步对账 Schema。

## 来源与继承

- 挂 `dao-code-arch`，联动 `uses:` 全卡（`shu-code-worktree-merge` 已重挂 `fa-code-wbs-concurrency`）。
