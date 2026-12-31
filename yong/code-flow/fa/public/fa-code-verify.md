---
id: fa-code-verify
layer: 法
mode: 固定
title: 分层验证、测试岗(QC)四铁律、多端齐口、跨端实景核验与缺陷密度异常兜底法
parent: [dao-code-truth]
uses: [shu-code-tdd-vertical-slice, shu-code-e2e-penetration, shu-code-floor-guard-ratchet, shu-code-ui-render-gate, shu-code-electron-runtime, shu-code-cross-device-net, shu-code-presence-lease, shu-code-cli-multidevice-qa, shu-code-rc-pipeline-verify, shu-code-prepack-funnel-soak, shu-code-seam-ratchet-preflight, fa-ti-test-double-boundary]
gates: [G-no-stub, G-core-path, G-live-seam, G-idle-cpu-1pct]
use_when: 测试岗（QC）前置用例、跑 L1–L3 与硬件探真、多端配置齐口、实景/UI 直证、空载 <1% CPU、大变更缺陷密度异常兜底或防降标核验时
not_when: 质检岗（QA）规范审计（shu-ti-blind-review）；纯离线局部单测（shu-code-tdd-vertical-slice）
problem_types: ["QC与QA混岗", "临测搭重框架或死磕晾主路", "单测绿真机崩或接缝断", "降级报PASS或删断言", "多端词库配置开关离线未齐口", "单图自嗨未与基准端并排核销", "滥用waive", "进程充视觉实证", "硬件靠回环交差", "千行大改零缺陷假绿无双钥匙证明"]
preconditions:
  - 明确变更域（Core/Shell/UI/Plugin/Mobile/Driver）与 DoD 基准
  - 具真实运行时（真包/真引擎/双机或真机）且数据隔离不污宿主
lifecycle: 在用
version: 34
---
# fa-code-verify 分层验证、QC四铁律、多端齐口与缺陷密度兜底法

## 原则

1. **QC/QA 分离**：**测试岗（`测试·<名>`）**管实物（用例/L2b/L3 实测）；**质检岗（`质检·<名>`）**管独立审计（`shu-ti-blind-review`），不混岗。
2. **前置与务实四铁律 + 小改定向快验**：
   - ① 动码前出用例，轻适配直跑；② 直观直测、多轮脚本，99% 测透；③ 80%+ 砸主路（`shu-code-e2e-penetration` 六必测）；④ 单探针卡 **60s（或连败 2 次）** 熔断换直测或标 `BLOCKED`/`BLOCKED_HW`；
   - ⑤ **`S5a`/`S5b` 预算与棘轮**：`S5a` `<=15m` 限 `proj/<name>`（禁跳编+L1+冒烟+`git merge-tree`+`DAO-142` S5a QA，去 1h 长稳/重复矩阵；**改协议/底座/鉴权/Schema 保 `DAO-139` 本地/仿真 T1 与 `G-M1..G-M3`**）；小修 `fix/<单号>` 合 `trunk` 守 `DAO-110`；`S5b` 满 3/5 车 1 次（全端+真机图+长稳，仅 `S5b PASS` 入只读流通态；中大先过 `fa-code-macro-qa-audit` 1/2 阶）。详 `worktree-merge`/`rc-pipeline-verify`/`prepack-funnel-soak`/`seam-ratchet-preflight`。
3. **硬件探真 + 反过度 Mock + 真负载**：涉 USB/驱动/GPU/UAC/Secure Boot/物理网络动码前跑**真机只读探针**（60s 熔断，缺条件 `BLOCKED_HW`）；守 **`Real > Fake > Mock`**；性能/串流用**真分辨率与真后台时钟**。
4. **四层阶梯、`L3-live`、多端齐口与并排核销（`G-no-stub`）**：
   - **四层与四档裁剪**：严分 **L1 单测（开发）→ L2a 联调（开发+串联）→ L2b 集成（QC 炸接缝/清 P0–P1）→ L3 验收（QC 真包+`doubles=none`）**，按微/小/中/大四档裁剪（详 `fa-code-wbs-concurrency`）；桌面/托盘/交互 L3 必跑 **`L3-live`**（实操验屏/控件树，禁 CLI/进程充数）；
   - **合 `trunk` 前门禁与禁伪桩（`DAO-110`）**：新增/修改/基础功能合 `trunk` 前必过真数据+真机验（UI 含真机图，后端/CLI/文档免图仍须真数据），**禁凭 L1 或 `BLOCKED_HW` 合干**（缺硬件挂专题支）；`L2b`/`L3-script`/`L3-live` 禁对真功能造桩（缺条件 `BLOCKED`）；兼容/简洁桩由 QC 清查标因报人与 QA（`fa-ti-test-double-boundary`）。
   - **重大链路与源端对齐**：重大链路（消息流/状态同步/滚动/UI 重构）禁静图/Mock，交《实机功能测试报告》+ 真进程时序 E2E；改跨端核心/编码必比源端真机基线；多端齐口词库/默认配置/开关/离线路径/模型；交互 GUI 禁 `jsdom`/mock，走控件树 + 3 照妖镜（`qi/public/templates/`）交 3 字段回执（纯 CLI/后端免；中大 S3/S5b 按需配 `docs/FEATURE_MAP.md`，`small`/`tiny-hotfix` 免地图仍须真 GUI，`shu-code-e2e-penetration`）；涉 UI `S5a`/`S5b` 附 5 维 `ux_audit_ledger.json`（`shu-code-ui-render-gate`，非 UI `waive`）；按做法·二 P0 槽位交付。
   - **禁“单图自嗨”与内聚门禁**：有基准端/原型必并排逐控件/色值/配置核销，缩水禁报对齐（后端/CLI、首创、纯性能重构免）；过 `dao-code floor-guard` 与内聚白名单（`qi-code-build-gates`），合 RC 前挂 `<10–30s` 老坑棘轮（`shu-code-floor-guard-ratchet`，不替 `L3-live`），替身遵 `fa-ti-test-double-boundary`。
   - **4 组全栈 P0 左移静态门禁（Lint/CI/pre-commit 配齐，`DAO-181`）**：① 前端拦全局/壳层 CSS 裸覆盖（如 `.shell button`）；② 后端拦非线程安全 libc（`localtime`/`gmtime`/`strtok`）与未授权公头/ABI 破坏变；③ 数据拦破坏性 Schema/迁移删改列或非兼容序列化；④ 基建拦未授权 `.githooks`/全局编译标志/签名权限清单。
   - **Gate A/B1/B2**：UI 同屏/横竖屏（`ui_visible`/`device_hw`）、反假全量及 3 字段 `leak_attribution`（`docs_rules`/纯新需求免）详 `shu-code-ui-render-gate` 原则 9–10。
5. **活进程接缝、孤儿与空载（`G-live-seam`/`G-idle-cpu-1pct`）**：过① **生产孤儿**（排 `test/`/`tests/`/`*_test.*`，新接主入口、存量只减）与② **链路集成**（活进程验装配/停机 0 漏/双机重连/持久化）；插件用真 Electron（`ELECTRON_RUN_AS_NODE=1`），移动 3 连冷启；守 5 铁律、CDP、4 表 TC、10s 空载 `< 1.0%` 与 10m 探索。
6. **UI/桌面只读梯度、分轮修测节奏与高危禁点**：
   - 仅可见桌面/托盘/交互触发（纯后端/CLI 免）；进程/端口/注册表禁充直证；锁屏/无 GUI 禁错操，60s 标 `BLOCKED`。三级只读（不动键鼠）：L0 文本枚举 → L1 单窗 → L2 截屏（落 `scratch/`，禁入仓外传或读敏感窗）。
   - 多步 GUI 批量拼图与终态 4 准入见 `shu-code-e2e-penetration`；分轮修测与 3 问分流见 `shu-code-rc-pipeline-verify`（返修仅召回 1 名对应开发回原 WT，余闲开发继续下车）；测完复原；**高危控件（删数据/清配置/付费/推送/权限弹窗/口令）必停交人**。
7. **IPD 缺陷密度异常兜底与双钥匙清白证明**：
   - **触发口径**：`git diff -M --numstat <frozen-train-base> <candidate>` 计**变更生产行**（含替换删改，排测试/文档/生成/lock/vendor）；**变更行与 QC/QA 实测缺陷均按同列车累计窗口算（含 R2 不重置）**，累计 **`>= 1000` 行**即触发。
   - **4 项双钥匙清白放行**：大变更实测缺陷 `0` 或偏低须暂缓，齐备：① 非空/溢出夹具（UI `>= 3x` 视口种子或脏库）；② 多视口/真机实跑；③ 全量 `zero-skip`；④ 独立 QA 深查覆盖与 `ux_audit_ledger.json` 签字（清白 `PASS`）。
   - **禁机械配额**：绝不造假缺陷或凑数单（违者 `FAKE_EVIDENCE`）；仅防漏测。
8. **四门禁收尾与 `waive` 边界**：`dao finish` 交齐 4 门禁 `evidence.<gate>`（`coverage`/`tier`/`doubles`）或 `waive.<gate>`；**仅物理不适用可自 `waive`，禁跳适用或难测项**。

## 执行清单

1. 动码前出用例框架；涉硬件/驱动/OS 跑只读探针（60s 熔断/缺条件 `BLOCKED_HW`）
2. 过 L1（`Real > Fake > Mock`）、`floor-guard` 与零桩（`G-no-stub`），再过 L2 生产孤儿与活进程链路集成（`G-live-seam`）
3. 过 `L3-live` 六必测、4 表 TC、CDP、真负载、多端齐口与并排核销（`G-core-path`）；重大链路交实图报告+时序 E2E（纯 CLI 免图），核源端基线、GUI 3 照妖镜回执及残留桩标报
4. UI/桌面守原则 6（L0–L2 直证/实操/高危禁点/受限 `BLOCKED`/复原）并交 `ux_audit_ledger.json`（非 UI `waive`）；`>= 1000` 行零/低缺陷按原则 7 交 4 项清白证（禁假单）
5. 测 10s 空载 `< 1.0%`（`G-idle-cpu-1pct`）+ 10m 探索；`dao finish` 交 4 门禁（`tier=L3-live`/`doubles=none`），缺陷入 tracker

## AI 做不到的

真机解锁、系统权限弹窗、高危不可逆点击、弱网物理切换、原生输入法/拖拽体感及 10m 探索终验，须用户确认。

## 做法

### 分层验证路由表

|变更域|L1 测试|L2 联调与集成|L3 验收与齐口红线|术卡|
|---|---|---|---|---|
|C11 / DM|`ctest`+ASan/UBSan+`floor-guard`|隔离 `--data-dir` 启活核|默认端口/脏库重启/双机 0 租约过期|`shu-code-dm-foundation` / `shu-code-presence-lease`|
|Electron/插件|`fe:typecheck`/`test`/`floor-guard`|真 Electron HMAC 握手|最小 `PATH`+真上游+齐口/并排核销+时序E2E+`<1% CPU`|`shu-code-electron-runtime` / `shu-code-e2e-penetration`|
|Web/跨端 UI|`fe:check`/`lint`/反自证|活进程前后端联调|4 表+六必测+并排核销+实图报告/时序E2E+CDP+10m|`shu-code-ui-render-gate` / `shu-code-e2e-penetration`|
|Flutter/跨网|`dart analyze`/`flutter test`|LAN SPKI TLS 对账|3 连冷启+重连+多端齐口/并排核销+空载|`shu-code-cross-device-net` / `shu-code-mobile-flutter-release`|
|安装包/驱动/输入法|协议/内存 0 漏+`floor-guard`|真机只读探针/ACL|脏升级+非管句柄+三类真宿主+签发实查|`shu-code-e2e-penetration`|

### 二、实机/仿真测试交付 P0 槽位

```text
[P0 槽位 · 实机/仿真测试交付] IF: S5a/S5b/验收涉可运行代码、服务/GUI
- 时机: 过 require-ancestor 且本地/仿真绿，普通定向看命中、改协议/底座与冻结S5b看全量后上真机
- 实操: GUI 交控件树与拼图，服务验活进程 >=3次重连；真机证据须入最终 QA
- 禁替: 禁 L1/L2、jsdom、进程存活、造桩充 L3-live，禁拿真机前审代终审
- 回执: coverage=<done>/<total> tier=L3-live doubles=none achieved=达到；受限改部分附表
- 豁免: 仅纯文档/纯注释/静态配置免运行态，仍过静态门禁
```

- **正例**：真包控件树+3 次冷启重连交 QA，填 `coverage=12/12 tier=L3-live doubles=none achieved=达到` 附拼图；留兼容桩或阻塞填 `coverage=10/12 tier=L2 doubles=partial achieved=部分` 附清查表，禁谎报 `达到`。
- **反例（禁）**：L1/L2 或 `jsdom` 填 `tier=L3-live achieved=达到`，或传非法枚举（`coverage=全量`/`tier=L2b`/`doubles=已审标`）。

## 做到什么算好

- 先探真、0 死磕 >60s；`L3-live` 含 L0–L2 直证/0 触高危/复原；齐口并排 0 缩水、重大链路实图+时序 E2E、千行具 4 项清白证、4 组静态门禁与 4 门禁全绿（`floor-guard` 0 ERROR、`waive` 0 滥用）。

## 为什么成立

回环充硬件、进程充画面、单图自嗨、千行假绿与滥用 `waive` 皆高发坑；分层实测+实操+左移+双钥匙才快而真。

## 什么现象说明它可能错了

- 超 60s 换直测；漏探真/齐口/核销/复原、凑假单或滥用 `waive` 立补；纯后端/CLI 或首创硬套截屏属误用。

## 来源与继承

- 挂 `dao-code-truth`，联 `uses`。
