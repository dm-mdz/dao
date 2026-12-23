---
id: shu-code-e2e-penetration
layer: 术
mode: 固定
title: 默认实景六必测、高观测故障注入、批量 GUI 审图与空载 <1% CPU 验收术
parent: [fa-code-deep-analysis]
uses: [fa-code-verify, shu-code-four-tables-parity, shu-code-state-decouple, fa-code-design-review]
roles: [架构, 串联集成, 测试, 质检]
gates: [G-idle-cpu-1pct]
use_when: 跨端改版、高观测/常驻/跨机模块 L2b/L3 韧性验收或封版前，跑默认实景六必测、故障注入、批量 GUI 拼图审图、重大链路时序 E2E、空载 <1.0% CPU 与 10m 探索时
not_when: 纯离线算法库、无状态单次 CLI 工具或单行文案微调；S1–S2 架构四表与有对标双扫请走 shu-code-four-tables-parity
problem_types: ["自定义端口掩盖默认P0", "空转致高CPU", "只跑脚本漏交互Bug", "重大链路改造以静态图或Mock充数漏真实进程时序竞态", "写后/导入丢数据", "洁净室掩盖脏升级与宿主故障", "高观测故障死锁或日志风暴", "jsdom/mock充真UI漏死钮吞错"]
preconditions:
  - 已按 shu-code-four-tables-parity 完成 S1–S2 四表与 OS 差异前置核对（涉跨端/多入口时）
  - 具备真实客户端与后端活进程可观测 CPU、网络与交互
  - 具备隔离真机环境与默认开关可达验证路径
lifecycle: 在用
version: 10
derived_from: 继承 fa-code-deep-analysis；v9（DAO-105）将 S1–S2 四表与双扫无损拆出至 shu-code-four-tables-parity，本卡专载 S5 实景六必测/故障注入/批量GUI/空载与 10m 探索正本；v10（DAO-109）增交互式 GUI 控件树、3 照妖镜与器层模板指针
---
# shu-code-e2e-penetration 默认实景六必测、故障注入与空载验收术

## 原则

1. **前置四表与双扫指针**：S1–S2 架构 4 张硬思考表、有对标双扫与跨平台 OS 差异前置核对唯一正本见 `shu-code-four-tables-parity`；本卡负责 S5 实景真验闭环。
2. **生命周期与空载 `< 1.0%` CPU（`G-idle-cpu-1pct`）**：实测 6 类资源终态/离屏回收，静置 10 秒进程组总 CPU 必须 `< 1.0%`，超标即回查表 4 根治。
3. **批量 GUI 单次串完 + 重大链路 L3 交互实图/时序 E2E + 10m 探索（60s 止损）**：
   - 多步 GUI 用 `run_script`/`run_steps` 一次串完、每步落图、终局由 `cua_batch_runner.py` 机检非黑/非空并拼 Contact Sheet 一次交审（禁步步回传；单步只读/人工停点/纯 CLI 豁免；单工具卡超 **60s** 或连败 2 次止损换招或标 `BLOCKED`）；
   - 重大链路改造（消息流/状态同步/滚动/UI 交互重构）必交实操《实机功能测试报告》+ 自动化真进程时序 E2E（纯 CLI 免截屏仍须跑真进程时序 E2E），并叠加 10m 活人探索（做法·三）。
4. **默认实景六必测（4 基础 + 2 条件必测）**：真实默认跑通 4 基础 + 2 条件必测（持久化 / 桌面驱动输入法，做法·一），禁洁净室/单机桩，并逐功能留证核默认开关可达。
5. **高观测故障注入（条件必测：L2b/L3 韧性，对齐 `fa-code-design-review` DFX）**：不改六必测口径；仅对**高观测/常驻/跨机模块**（状态机/驱动/编解码/跨进程跨机协议/音视频/守护进程）必跑做法·二 4 项并核 DFX 总账。*纯算法/格式转换/静态页/无状态工具豁免。*
6. **交互式 GUI 控件树与 3 照妖镜（纯 CLI/无界面库/纯后端/3 类零行为豁免）**：禁 `jsdom`/mock、静态窗图或猜坐标充真 UI；走真进程控件树（Playwright `_electron.launch`/`data-testid`；Flutter `integration_test`/`Key`/`Semantics`），`cua_batch_runner.py` 仅审视觉；过做法·四交 3 字段回执（缺项 QA 拒收）。

## 执行清单

1. 核对已签收的 `shu-code-four-tables-parity` 四表与 OS 差异清单（适用时），逐功能留证核默认开关可达
2. 采静置 10s 进程组总 CPU `< 1.0%`（`G-idle-cpu-1pct`）留证
3. 跑**默认实景六必测**（4 基础 + 2 条件必测），重大链路改造补交互实图《实机功能测试报告》+ 自动化真进程时序 E2E（纯 CLI 免截屏仍须时序 E2E）；交互式 GUI 过控件树+3 照妖镜交回执（豁免 `EXEMPT`）
4. **（高观测/常驻/跨机）**：跑 L2b/L3 故障注入 4 项并核 DFX 总账（纯算法/静态/无状态豁免）
5. 封版前过 **10m 活人探索**（批量 GUI 走 `cua_batch_runner.py`、守 60s 止损与终态 4 准入），留轨迹与清零单据

## AI 做不到的

真机物理切换、高危不可逆点击及 10m 活人探索手感与视觉终验签收归用户；AI 负责六必测、故障注入、批量 GUI 拼图、时序 E2E 与空载实证。

## 做法

### 一、默认实景 6 必测（4 基础 + 2 条件必测）

| 必测项 | 真实默认做法 | 专拦盲区 |
| --- | --- | --- |
| **1. 默认端口** | 默认端口与发现路径联调，禁全程自定义端口 | 端口冲突与发现错位 |
| **2. 脏库+强杀重启** | 非空旧库升级并强杀重启，验僵尸态收敛 | 仅测空库漏迁移与僵尸态 |
| **3. 真双物理机配对** | 两台物理机实测同账号互认同步，禁单机桩 | 设备 ID 碰撞与跨机断路 |
| **4. 真上游触发器** | 真上游生产者（回调/子进程鉴权）触发，禁假状态 | 跳过鉴权与回调接缝 |
| **5. 持久化闭环（涉持久化必测）** | 数据/CRUD/备份：新建/改名/编辑/克隆/分叉/恢复跑 Round-Trip「写→刷新/冷重启→查真库与回显」；导出→空白实例导入逐表行数强断言 | RPC 200 掩盖写后丢数据与导出丢表 |
| **6. 脏升级与三类宿主（涉桌面/驱动/输入法必测）** | 旧目录/旧驱动脏升级（核 `DriverVer` 递增、非管理员句柄、单实例自启、签发后 Team ID/TCC）；Win 验 WinForms + Chromium/Electron + AppContainer/UWP（信任路径） | 洁净室掩盖覆盖失败、多重自启与沙盒失灵 |

### 二、高观测模块故障注入 4 项（条件必测：L2b/L3 韧性专项）

| 注入项 | 注入做法（仅高观测/常驻/跨机模块） | 恢复与 DFX 日志总账判据（`fa-code-design-review`） |
| --- | --- | --- |
| **1. 断网/上游超时** | 运行态断链、丢包或上游超时 | 有限退避重连/降级不死锁；L2 时间窗限流告警无风暴 |
| **2. 守护进程强杀** | 运行态 `SIGKILL`/强杀守护或子服务 | 单实例自恢复、锁/句柄回收 0 僵尸；跃迁日志 1 分钟定界 |
| **3. 外设/锁屏/音频热切** | 外设插拔、锁屏解锁或音频热切（依模块能力） | 重绑定/降级不崩不卡；缺真外设按 `fa-code-verify` 标 `BLOCKED_HW` |
| **4. 畸形包/超时不崩不漏** | 喂截断/越界/乱序/半包超时输入 | 边界拒收、0 崩溃/泄漏自愈；停会话单行总账记错且零凭据落盘 |

### 三、空载 `< 1.0% CPU`、重大链路 L3 实图报告与 10 分钟探索

1. **空载 CPU（`G-idle-cpu-1pct`）**：静置 10s，采进程组总 CPU（`ps -eo pid,ppid,%cpu,comm` 5 次均值）留证；`≥ 1.0%` 判红回查表 4。
2. **批量 GUI、终态 4 准入与 10m 探索**：多步 GUI 用 `run_script`/`run_steps` 串完（每步落图 + `cua_batch_runner.py` 机检拼图终局一次审；图形/音视频/长连过**终态 4 准入**：非黑屏、跨心跳稳跑 `≥ 15–30s`、真关窗零死锁零残留、双端 `0 ERROR/超时`；卡超 **60s**/连败 2 次止损）；10m 探索真操验屏（守高危禁点与 `BLOCKED`），覆切页/连点/传大图与坏文件/取消重发/断网重连/主题/缩放/待机 CPU，异常建单禁豁免。
3. **重大链路改造 L3 交互实图报告与自动化真进程时序 E2E**：涉**消息流/状态同步/滚动/UI 交互重构**必交两项：① **《实机功能测试报告》**：真实输入发消息/滚屏/弹窗实操（配 `run_script`/`run_steps`+`cua_batch_runner.py` 每步实图），**严禁静态空闲窗图或纯 Mock 过关**；② **自动化真进程时序 E2E**：固化核心跨进程时序/乱序断言（早到状态帧先于回执、真 IPC/SSE/WS 交错、0 重复气泡/空白断层）为真实进程 E2E（0 跨进程 Mock）。*纯 CLI/无 GUI 免桌面点击截屏，仍须跑自动化真进程时序 E2E。*
4. **用例映射**：签收后对接 `fa-code-testcase-issue` 拆真机 TC 附证据路径。

### 四、交互式 GUI 3 照妖镜与交付回执（纯 CLI/后端豁免）

- `[ ]` **1. 零死钮（`dead_buttons=0`）**：控件树点击 `<=500ms`（慢 I/O 传 `effectTimeoutMs>0`）必有 DOM/Widget/路由/Toast/IPC/HTTP/下载副作用，无反应即 FAIL；
- `[ ]` **2. 零吞错（`console_rpc_errors=0`）**：监听 `console.error`/`pageerror`/HTTP `>=400`/RPC `ok:false`（Flutter：`FlutterError`+`PlatformDispatcher`+API 钩子），非负向出现即 FAIL；
- `[ ]` **3. 刷新落盘（`reload_roundtrip=<done>/<total>`）**：写后验服务端 ID 非空，强制 `reload()`（移动冷重启/重拉真库）核落盘与删除生效。
<!-- LINT.IfChange(gui_3mirror_receipt) -->
- **回执（缺项 QA 拒收）**：`gui_3mirror_receipt: dead_buttons=0 | console_rpc_errors=0 | reload_roundtrip=<done>/<total> | runner=<playwright|flutter> | artifact=<path:sha12>`（豁免 `EXEMPT(<reason>)`）。
<!-- LINT.ThenChange(yong/code-flow/qi/public/templates/gui_e2e_mirrors.mjs:gui_3mirror_receipt, yong/code-flow/qi/public/templates/gui_e2e_mirrors_flutter.dart:gui_3mirror_receipt) -->
- **反例**：「`jsdom` 全绿+静态窗图报过」——脱真壳真库，漏死钮、吞 `ok:false`、刷新丢数据。
- **正例**：「走控件树引 `yong/code-flow/qi/public/templates/`（`gui_e2e_mirrors.mjs`/`gui_e2e_mirrors_flutter.dart`/`README.md`）交 `dead_buttons=0 | console_rpc_errors=0 | reload_roundtrip=3/3`，附图仅核排版。」

## 做到什么算好

- 默认实景六必测、重大链路《实机功能测试报告》+ 真进程时序 E2E、交互式 GUI 3 照妖镜回执、故障注入 4 项（含 DFX 总账）与默认开关 100% 留证，0 丢表/洁净室或静态图充数；空载 `< 1.0%`、10m 探索 0 阻断。

## 为什么成立

真机翻车多出在写后丢数据、死钮/吞错、洁净室盲区、高观测无总账、静态图掩盖时序竞态与后台空转；将 S5 实景验收沉淀为独立正本，与 S1–S2 四表术前后闭环。

## 什么现象说明它可能错了

- 封版后仍爆丢表、脏升级失败、时序乱序、故障死锁/日志风暴或找不到默认入口：漏条件必测、真进程时序 E2E 或默认开关核验，立补测。
- 纯 CLI 强套桌面截屏（重大链路仍须真进程时序 E2E）、无持久化跑导入导出、或纯算法/静态页/无状态工具套故障注入：违条件触发与 `not_when`。
- 以 `jsdom`/mock 充真 UI 放行死钮/吞错，或纯后端/CLI 硬套 GUI 控件树均属违规。

## 来源与继承

- 挂 `fa-code-deep-analysis`，前置衔接 `shu-code-four-tables-parity`，联动 `fa-code-verify`/`shu-code-state-decouple`/`fa-code-design-review`/`fa-code-testcase-issue`；v9（DAO-105）拆出 S1–S2 四表与双扫，聚焦 S5 实景验收正本；v10（DAO-109）增 GUI 3 照妖镜与器层模板指针。
