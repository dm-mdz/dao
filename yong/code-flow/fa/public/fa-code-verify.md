---
id: fa-code-verify
layer: 法
mode: 固定
title: 分层验证、测试岗(QC)四铁律、多端齐口与跨端实景核验法
parent: [dao-code-truth]
uses: [shu-code-tdd-vertical-slice, shu-code-e2e-penetration, shu-code-floor-guard-ratchet, shu-code-ui-render-gate, shu-code-electron-runtime, shu-code-cross-device-net, shu-code-presence-lease, shu-code-cli-multidevice-qa, shu-code-rc-pipeline-verify, shu-code-prepack-funnel-soak, shu-code-seam-ratchet-preflight, fa-ti-test-double-boundary]
gates: [G-no-stub, G-core-path, G-live-seam, G-idle-cpu-1pct]
use_when: 测试岗（QC）前置用例、跑 L1–L3 与硬件探真、多端配置齐口、实景/UI 直证、空载 <1% CPU 或防降标核验时
not_when: 质检岗（QA）规范审计（shu-ti-blind-review）；纯离线局部单测（shu-code-tdd-vertical-slice）
problem_types: ["QC与QA混岗", "临测搭重框架或死磕晾主路", "单测绿真机崩或接缝断", "降级报PASS或删断言", "多端词库配置开关离线未齐口", "单图自嗨未与基准端并排核销", "滥用waive", "进程充视觉实证", "硬件靠回环交差"]
preconditions:
  - 明确变更域（Core/Shell/UI/Plugin/Mobile/Driver）与 DoD 基准
  - 具真实运行时（真包/真引擎/双机或真机）且数据隔离不污宿主
lifecycle: 在用
version: 30
derived_from: 继承 dao-code-truth；v26–v30（DAO-139–147）棘轮/漏斗与 FEATURE_MAP 齐口
---
# fa-code-verify 分层验证、测试岗(QC)四铁律、多端齐口与跨端实景核验法

## 原则

1. **QC/QA 分离**：**测试岗（`测试·<名>`）**管实物（前置用例/框架、L2b/L3 实测复测）；**质检岗（`质检·<名>`）**管独立审计（`shu-ti-blind-review`），不混岗。
2. **前置与务实四铁律 + 小改定向快验**：
   - ① 动码前出核心用例与复用框架，开测轻适配直跑；② 直观直测、多轮配脚本，99% 核心测透；③ 80%+ 精力砸主路，守默认实景六必测（`shu-code-e2e-penetration`）；④ 单工具/探针卡超 **60s（或连败 2 次）** 熔断换直测或标 `BLOCKED`/`BLOCKED_HW`；
   - ⑤ **小改定向、`S5a`/`S5b` 预算与逐格棘轮**：`S5a` 增量预算 `<=15m` 仅限非 `trunk` `proj/<name>` 车次合流（禁跳必测：编+L1+冒烟+`git merge-tree`+`DAO-142` Gate 2 S5a QA，去 1h 长稳与重复矩阵；**保 `DAO-139` 例外：改协议/底座/鉴权/Schema 必跑 `100%` 本地/仿真 T1 与 `G-M1..G-M3`**）；独立日常小修 `fix/<单号>` 合 `trunk` 须按 `DAO-110` 过真数据与真机验收不降标（详 `fa-code-batch-train`/`shi-code-team-release`）；`S5b` 每 3/5 车次仅 1 次（全端+真机图+长稳，终局 `S5b PASS` 入仓外只读流通态；中大型先过 `fa-code-macro-qa-audit` 三阶漏斗第 1/2 阶）。详 `shu-code-worktree-merge`/`rc-pipeline-verify`/`prepack-funnel-soak`/`seam-ratchet-preflight`。
3. **硬件探真 + 反过度 Mock + 真负载**：涉 USB/驱动/GPU/UAC/Secure Boot/物理网络动码前跑**真机只读探针**（60s 熔断，缺条件标 `BLOCKED_HW`）；守 **`Real > Fake > Mock`**；性能/串流用**真生产分辨率与真后台时钟**。
4. **四层阶梯、`L3-live`、多端齐口与并排核销（`G-no-stub`）**：
   - **四层与四档裁剪**：严分 **L1 单测（开发）→ L2a 联调（开发+串联）→ L2b 集成（QC 炸接缝/清 P0–P1）→ L3 验收（QC 真包+`doubles=none`）**，按**四档裁剪**（小活/轻量通道/中型/大与多批，详 `fa-code-wbs-concurrency`）；桌面/托盘/交互 L3 必跑 **`L3-live`**（仿真人实操验屏/控件树，禁 CLI/进程充数）；
   - **合 `trunk` 前硬门禁与禁伪造桩（`DAO-110`）**：新增/修改/基础功能合入 `trunk` 前必过真数据+真机验收（可见 UI 含真机截图，纯后端/CLI/文档免图仍须真数据），**禁凭 L1 或挂 `BLOCKED_HW` 合干**（缺硬件留专题分支挂起）；`L2b`/`L3-script`/`L3-live` 禁对可接通真功能造桩伪造通过（缺条件判 `BLOCKED`）；兼容/简洁桩禁一刀切，由 QC 全版本清查标因报人与 QA（正本 `fa-ti-test-double-boundary`）。
   - **重大链路与源端对齐**：重大链路（消息流/状态同步/滚动/UI 重构）禁静图/Mock，必交《实机功能测试报告》+ 真进程时序 E2E；改跨端核心/编码必比源端真机基线；多端交付逐项齐口词库、默认配置、开关与离线路径/模型；交互 GUI 禁以 `jsdom`/mock 充数，必走控件树直操 + 3 照妖镜（`qi/public/templates/`）交 3 字段回执（纯 CLI/后端豁免；中大型 S3/S5b 按需配 `docs/FEATURE_MAP.md`，`small`/`tiny-hotfix` 免地图仍须真 GUI 实证；正本 `shu-code-e2e-penetration`）；实机/仿真按做法·二 P0 槽位交付，禁跳过。
   - **禁“单图自嗨”与内聚门禁**：有既有基准端/定稿原型必并排逐控件（数/序/矢量态）、色值与配置核销，矢量退化/漏项/缩水禁报对齐（纯后端/CLI、无参考首创探索、纯性能/内存重构豁免）；合流过 `dao-code floor-guard` 与双轴内聚/白名单（`qi-code-build-gates`），合入 RC 前加挂 `<10–30s` 老坑门禁棘轮（`shu-code-floor-guard-ratchet`，绝不替代 `L3-live`），替身遵 `fa-ti-test-double-boundary`。
5. **活进程接缝、孤儿与空载（`G-live-seam`/`G-idle-cpu-1pct`）**：过① **生产孤儿**（排 `test/`/`tests/`/`*_test.*`，新接主入口、存量只减）与② **链路集成**（活进程验装配/停机 0 漏/双机重连/持久化）；插件用真 Electron（`ELECTRON_RUN_AS_NODE=1`），移动 3 连冷启；守 5 铁律、CDP、4 表 TC、10s 空载 `< 1.0%` 与 10m 探索。
6. **UI/桌面只读梯度、批修节奏与高危禁点**：
   - 仅可见桌面/托盘/交互触发（纯后端/CLI 与单步只读豁免）；进程/端口/注册表仅间接线索禁充直证，降阶写因；无 GUI/直连/锁屏受限禁错操无关窗，60s 标 `BLOCKED` 写因。三级只读（不动键鼠）：L0 文本枚举 → L1 目标单窗 → L2 截屏（仅落 `scratch/`，禁入仓外传或读敏感窗）。
   - 多步 GUI 脚本批跑（`run_script`/`run_steps` + `cua_batch_runner.py` 拼图终局一次审）与终态 4 准入正本见 **`shu-code-e2e-penetration`**；**车次分轮批修与 3 问分流**（扫完攒单、第 2 轮复测，详 **`shu-code-rc-pipeline-verify`**）；测完复原开关与桌面；**高危控件（删真实数据、清配置、付费、发版推送、系统权限/安全弹窗、口令输入）脚本必停交用户，绝对禁点**。
7. **四门禁收尾与 `waive` 边界**：`dao finish` 对 4 门禁交齐 `evidence.<gate>`（`coverage`/`tier`/`doubles`）或 `waive.<gate>`；**`waive.<gate>` 仅物理不适用对象可自豁免（如纯后端/CLI 对桌面 UI/空载），禁借 `waive` 跳适用项或难测项**。

## 执行清单

1. 动码前出用例与框架；涉硬件/驱动/OS 跑真机只读探针（60s 熔断/缺条件标 `BLOCKED_HW`）
2. 过 L1 单测（`Real > Fake > Mock`）、`floor-guard` 与零桩（`G-no-stub`）
3. 过 L2 排测生产孤儿与活进程链路集成（重启重连与持久化，`G-live-seam`）
4. 过 `L3-live` 六必测、4 表 TC、CDP、真负载、多端齐口与并排核销（`G-core-path`）；重大链路交实图报告+真进程时序 E2E（纯 CLI 免图）；核源端基线、GUI 3 照妖镜回执（纯 CLI/后端豁免）及清查残留桩标记报人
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

### 二、实机/仿真测试交付 P0 固定槽位（按 `shu-ti-agent-doc-craft` 工艺）

```text
[P0 槽位 · 实机/仿真测试交付] IF: S5a/S5b/验收涉可运行代码、服务/GUI
- 时机: 过 require-ancestor 且本地/仿真绿，普通定向看命中、改协议/底座与冻结S5b看全量后上真机
- 实操: GUI 交控件树与拼图，服务验活进程 >=3次重连；真机证据须入最终 QA
- 禁替: 禁 L1/L2、jsdom、进程存活、造桩充 L3-live，禁拿真机前审代终审
- 回执: coverage=<done>/<total> tier=L3-live doubles=none achieved=达到；受限改部分附表
- 豁免: 仅纯文档/纯注释/静态配置免运行态，仍过静态门禁
```

- **正例（全量通过 GUI/实机）**：合 `trunk` 前按槽实跑真包控件树与 3 次冷启重连并交最终 QA，填 `coverage=12/12 tier=L3-live doubles=none achieved=达到` 附真机拼图；留审标兼容桩或阻塞时填 `coverage=10/12 tier=L2 doubles=partial achieved=部分`，在 `result`/QC 包附清查表与阻塞项，不谎报 `achieved=达到`。
- **反例（禁）**：仅跑完 L1/L2 单测或 `jsdom` 就填 `tier=L3-live achieved=达到`，或向 `dao finish` 传非法枚举（如 `coverage=全量`/`tier=L2b`/`doubles=已审标`）被引擎拒收。

## 做到什么算好

- 先探真、例框架前置、0 死磕超 60s；桌面 `L3-live` 含真人模拟与 L0–L2 直证、0 触高危、测完复原。
- 多端齐口与基准端并排核销 0 缩水；重大链路实图报告与真进程时序 E2E 齐备；4 门禁全绿（`floor-guard` 0 ERROR、`waive` 零滥用）、真负载无水、源端 0 退化。

## 为什么成立

回环充硬件、进程充画面、单图自嗨、滥用 `waive` 或漏多端齐口皆假绿重灾区；分层实测+真人实操+并排核销+测完复原才又快又真。

## 什么现象说明它可能错了

- 开测现搭框架或死磕超 60s：即换直测；漏探真/多端齐口/并排核销/实景/复原或滥用 `waive`：立回补；对纯后端/CLI 或无参考端首创探索硬套截屏/并排核销属一刀切误用。

## 来源与继承

- 挂 `dao-code-truth`，联动 `uses`。
