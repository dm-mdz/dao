---
id: fa-code-verify
layer: 法
mode: 固定
title: 分层验证、测试岗(QC)四铁律、多端齐口与跨端实景核验法
parent: [dao-code-truth]
uses: [shu-code-tdd-vertical-slice, shu-code-e2e-penetration, shu-code-floor-guard-ratchet, shu-code-ui-render-gate, shu-code-electron-runtime, shu-code-cross-device-net, shu-code-presence-lease, shu-code-cli-multidevice-qa, fa-ti-test-double-boundary]
gates: [G-no-stub, G-core-path, G-live-seam, G-idle-cpu-1pct]
use_when: 测试岗（QC）前置用例、跑 L1–L3 与硬件探真、多端配置齐口、实景/UI 直证、空载 <1% CPU 或防降标核验时
not_when: 质检岗（QA）规范审计（shu-ti-blind-review）；纯离线局部单测（shu-code-tdd-vertical-slice）
problem_types: ["QC与QA混岗", "临测搭重框架或死磕晾主路", "单测绿真机崩或接缝断", "降级报PASS或删断言", "多端词库配置开关离线未齐口", "单图自嗨未与基准端并排核销", "滥用waive", "进程充视觉实证", "硬件靠回环交差"]
preconditions:
  - 明确变更域（Core/Shell/UI/Plugin/Mobile/Driver）与 DoD 基准
  - 具真实运行时（真包/真引擎/双机或真机）且数据隔离不污宿主
lifecycle: 在用
version: 17
derived_from: 继承 dao-code-truth；v9–v16 定 QC/QA、四铁律、四层、探真、L3-live、三级只读、多端齐口与并排核销；v17（DAO-092）补双轴内聚白名单与重大链路改造 L3 实图报告/真进程时序 E2E
---
# fa-code-verify 分层验证、测试岗(QC)四铁律、多端齐口与跨端实景核验法

## 原则

1. **QC/QA 分离**：**测试岗（`测试·<名>`）**管实物（前置用例/框架、L2b/L3 实测复测）；**质检岗（`质检·<名>`）**管独立审计（`shu-ti-blind-review`），不混岗。
2. **前置与务实四铁律 + 小改定向快验**：① 动码前出核心用例与复用框架，开测轻适配直跑；② 直观直测、多轮配脚本，99% 核心测透；③ 80%+ 精力砸主路，守默认实景六必测（`shu-code-e2e-penetration`）；④ 单工具/探针卡超 **60s（或连败 2 次）** 熔断换直测或标 `BLOCKED`/`BLOCKED_HW`；⑤ **小改定向验证优先**：限 1–2 模块且零协议/底座大改的单点修，只增量编目标、跑直接关联单测并在真机直验该题（纯后端禁重打整包或盲跑无关前端/全量 CTest）；全量回归留大波合流、改底座/协议或发版前跑。
3. **硬件探真 + 反过度 Mock + 真负载**：涉 USB/驱动/GPU/UAC/Secure Boot/物理网络动码前跑**真机只读探针**（60s 熔断，缺条件标 `BLOCKED_HW`）；守 **`Real > Fake > Mock`**；性能/串流用**真生产分辨率与真后台时钟**。
4. **四层阶梯、`L3-live`、多端齐口与并排核销（`G-no-stub`）**：严分 **L1 单测（开发）→ L2a 联调（开发+串联）→ L2b 集成（QC 炸接缝/清 P0–P1）→ L3 验收（QC 真包+`doubles=none`）**，按三档裁剪；桌面/托盘/交互 L3 必跑 **`L3-live`**（仿真人实操验屏/控件树，禁 CLI/进程充数）；**重大链路改造（消息流/状态同步/滚动/UI 交互重构）禁静态窗图或纯 Mock 过关**——必实操真实输入/发消息/滚屏/弹窗并交带逐项实图的**《实机功能测试报告》**，同时固化核心**真实进程时序断言**（跨进程早到/乱序竞态等）为自动化 E2E（纯后端 CLI/无 GUI 免桌面截屏，**仍须跑真进程时序 E2E**）；改跨端核心/编码必比**源端真机基线**；多端交付逐项齐口词库、默认配置、开关与离线路径/模型；**禁“单图自嗨”——有既有基准端/定稿原型必并排逐控件（数/序/矢量态）、色值与配置核销，矢量退化/漏项/缩水禁报对齐（纯后端/CLI、无参考首创探索、纯性能/内存重构豁免）**；合流过 `dao-code floor-guard` 与双轴内聚门禁（`dao-code-arch`/`qi-code-build-gates`）：高内聚单域凭 `arch_line_whitelist.json` 放行总行但**永不豁免单函数/复杂度与零泄漏门禁**，禁跨文件寄养避线，减熵先删死码与废分支（禁删入口留旧骨头）；替身遵 `fa-ti-test-double-boundary`。
5. **活进程接缝、孤儿与空载（`G-live-seam`/`G-idle-cpu-1pct`）**：准出必过① **生产孤儿**（排 `test/`/`tests/`/`*_test.*`，新模块接主入口、存量只减不增）与② **链路集成**（活进程验装配表、停机 0 漏、双机重启重连与持久化开关）；托管插件用真 Electron（`ELECTRON_RUN_AS_NODE=1`），移动 3 连冷启；守 5 铁律、CDP、4 表 TC、10s 空载 `< 1.0%` 与 10m 探索。
6. **UI/桌面只读梯度、脚本落图、波次批修与必还原**：仅可见桌面/托盘/交互触发（纯后端/CLI 与单步只读豁免）；进程/端口/注册表仅间接线索禁充直证，降阶写因；无 GUI/直连/锁屏受限禁错操无关窗，60s 标 `BLOCKED` 写因。三级只读（不动键鼠）：L0 文本枚举 → L1 目标单窗 → L2 截屏（仅落 `scratch/`，禁入仓外传或读敏感窗）。**多步仿真人实操强制脚本批跑**：默认 `run_script`/`run_steps` 单次连跑且**每步本地落图**，终局用 `ti/qi/public/tools/cua_batch_runner.py` 像素非黑/非空机检 + 拼 1 张 Contact Sheet + 扫双端日志**一次交大模型审**（禁逐点击回传或仅失败处落图）；**波次批修**：Wave 1 跑完攒单根治，Wave 2 复测；**图形/音视频/长连终态 4 准入**：非黑屏 + 跨心跳稳跑（`≥ 15–30s`）+ 真关窗零死锁零残留 + 两端日志 `0 ERROR/超时`。测完复原开关与桌面；**高危控件（删真实数据、清配置、付费、发版推送、系统权限/安全弹窗、口令输入）脚本必停交用户，绝对禁点**。
7. **四门禁收尾与 `waive` 边界**：`dao finish` 对 4 门禁交齐 `evidence.<gate>`（`coverage`/`tier`/`doubles`）或 `waive.<gate>`；**`waive.<gate>` 仅物理不适用对象可自豁免（如纯后端/CLI 对桌面 UI/空载），禁借 `waive` 跳适用项或难测项**。

## 执行清单

1. 动码前出用例与框架；涉硬件/驱动/OS 跑真机只读探针（60s 熔断/缺条件标 `BLOCKED_HW`）
2. 过 L1 单测（`Real > Fake > Mock`）、`floor-guard` 与零桩（`G-no-stub`）
3. 过 L2 排测生产孤儿与活进程链路集成（重启重连与持久化，`G-live-seam`）
4. 过 `L3-live` 六必测、4 表 TC、CDP、真负载、多端齐口与并排核销（`G-core-path`）；重大链路改造交实图《实机功能测试报告》+ 自动化真进程时序 E2E（纯 CLI 免截屏仍须真进程时序 E2E）；跨端核心核源端基线
5. 可见 UI/桌面遵原则 6（L0–L2 直证、受控实操、高危禁点、受限标 `BLOCKED`、测完复原）
6. 测 10s 空载 `< 1.0%`（`G-idle-cpu-1pct`）+ 10m 探索；`dao finish` 交 4 门禁（`tier=L3-live`/`doubles=none`），缺陷入 tracker

## AI 做不到的

真机解锁、系统权限弹窗、高危不可逆点击、弱网物理切换、原生输入法/拖拽体感及 10m 探索终验，须用户确认。

## 做法

### 按变更域分层验证路由表

| 变更域 | L1 测试 | L2 联调与集成 | L3 验收与齐口红线 | 术卡 |
| --- | --- | --- | --- | --- |
| C11 / DM | `ctest`+ASan/UBSan+`floor-guard` | 隔离 `--data-dir` 启活核 | 默认端口/脏库重启/双机 0 租约过期 | `shu-code-dm-foundation` / `shu-code-presence-lease` |
| Electron/插件 | `fe:typecheck`/`test`/`floor-guard` | 真 Electron HMAC 握手 | 最小 `PATH`+真上游+齐口/并排核销+时序E2E+`<1% CPU` | `shu-code-electron-runtime` / `shu-code-e2e-penetration` |
| Svelte/跨端 UI | `fe:check`/`lint`/反自证 | 活进程前后端联调 | 4 表+六必测+并排核销+交互实图报告/时序E2E+CDP+10m | `shu-code-ui-render-gate` / `shu-code-e2e-penetration` |
| Flutter/跨网 | `dart analyze`/`flutter test` | LAN SPKI TLS 对账 | 3 连冷启+重连+多端齐口/并排核销+空载 | `shu-code-cross-device-net` / `shu-code-mobile-flutter-release` |
| 安装包/驱动/输入法 | 协议/内存 0 漏+`floor-guard` | 真机只读探针/ACL | 脏升级+非管句柄+三类真宿主+签发实查 | `shu-code-e2e-penetration` |

## 做到什么算好

- 先探真、例框架前置、0 死磕超 60s；桌面 `L3-live` 含真人模拟与 L0–L2 直证、0 触高危、测完复原。
- 多端齐口与基准端并排核销 0 缩水；重大链路实图报告与真进程时序 E2E 齐备；4 门禁全绿（`floor-guard` 0 ERROR、`waive` 零滥用）、真负载无水、源端 0 退化。

## 为什么成立

回环充硬件、进程充画面、单图自嗨、滥用 `waive` 或漏多端齐口皆假绿重灾区；分层实测+真人实操+并排核销+测完复原才又快又真。

## 什么现象说明它可能错了

- 开测现搭框架或死磕超 60s：即换直测；漏探真/多端齐口/并排核销/实景/复原或滥用 `waive`：立回补；对纯后端/CLI 或无参考端首创探索硬套截屏/并排核销属一刀切误用。

## 来源与继承

- 挂 `dao-code-truth`，联动 `uses`。
