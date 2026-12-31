---
id: shu-code-ui-render-gate
layer: 术
mode: 固定
title: 桌面/插件/移动端 UI 零 Emoji、真矢量 SVG、左移溢出/多形态一致与 5 维体验台账术
parent: [fa-code-verify]
uses: [qi-code-build-gates]
roles: [前端壳, 架构]
use_when: 开发或修改桌面 Web/壳层 UI、插件页面、侧边栏/工具栏图标、跨平台窗口材质或移动端界面时
not_when: 纯后端 C11 逻辑或无任何界面输出的 CLI 脚本改动
problem_types: ["生产UI残留Emoji或默认蓝标", "SVG含text标签或手写占位仿造品牌假SVG图标", "内联style或script触发严格CSP拦截", "暗亮双主题对比度失效或卡片空白", "重复堆叠功能入口或残留设备无效按钮", "UI-LAYOUT-BLINDSPOT零像素单测/欠载种子/单轴溢出漏检致挤压重叠", "空库截屏名实不符假图或体验台账敷衍空填", "多形态客户端私自岔写业务/传输/同步逻辑致功能降级或需重进才刷新"]
preconditions:
  - 已具备真实浏览器（Chrome/Edge + 真实渲染校验脚本）或真机截屏手段
  - 已明确产品暗/亮双主题设计令牌与图标白名单（如 icon-paths.ts）
  - 涉及新页面或核心交互改造时已取得用户确认的本地 HTML 原型
lifecycle: 在用
version: 6
---
# shu-code-ui-render-gate 桌面/插件/移动端 UI 零 Emoji、真矢量 SVG、左移溢出与 5 维体验台账术

## 原则

1. **零 Emoji、纯 `<path>` 矢量与禁假品牌 SVG（`DAO-178`）**：生产 UI 与导航禁 Emoji 与默认蓝标；**禁手写占位或仿造第三方/系统/产品品牌假 SVG**（品牌图标须用经审定权威矢量并入白名单，功能图标纯 `<path>` 禁 `<text>`，配本地静态左移扫拦）。
2. **严格 CSP 与明暗双主题**：禁用内联 `style="..."` 与 `<script>`，样式收口外部表与 CSS 变量；插件监听宿主主题事件同步明暗主题，双主题对比度清晰可读。
3. **设备裁剪、禁增重复功能入口与 UI 零自作主张（`DAO-178`）**：不支持能力直接移除不留假按钮；**严禁在主界面、底栏、设置页或相邻高频入口重复堆叠同一功能的冗余入口（新增/重构前核导航树，旧入口连根收敛，配本地静态左移扫拦）**；**禁擅增规格外按钮/面板/页签/页面（QC/QA 判 P1 删净）**，不擅改既有主布局。
4. **窗口材质稳定无闪烁**：Win11 窗口最大化/还原/全屏切换同步维护 Mica/实底材质，减少重 GPU 模糊叠加，禁黑边或背景狂闪。
5. **统一缺陷类 `UI-LAYOUT-BLINDSPOT` 与 4 项左移门禁**：
   - **缺陷类定义**：三类盲区放过的布局/溢出故障统归 **`UI-LAYOUT-BLINDSPOT`**——(a) 零像素 `jsdom`/单测盲区；(b) `< 1x` 视口欠载种子盲区；(c) 仅验 `scrollWidth` 漏检控件 `< 24px`/重叠/安全区碰撞的单轴盲区。
   - **4 项左移硬标准**（具体规则与脚本落项目本地）：① **静态布局不变式 Lint**（防缺 `min-width: 0`/flex 挤压/固定宽高裁切）；② **`>= 3x` 视口高度溢出种子**（混长无断点串与 CJK，替代空库/浅库）；③ **真引擎多视口几何核验**（桌面+窄屏/竖屏：0 水平溢出、可见交互控件 `>= 24px`、0 重叠与安全区碰撞、非白屏）；④ **条件首帧 PNG 自检**（仅改启动/开屏/全局布局触发，纯后端/局部逻辑 0 开销）。
6. **竖屏/移动端实图 1:1 核验（禁假图/空库）**：过静态门禁与真引擎几何后必亲眼核业务字段并注数据来源；**禁空库过关或提交错页/名实不符截图**（首页充开屏/列表充详情/空表充满表一律 P0 `FAKE_EVIDENCE` 否决）。
7. **多形态/同平台逻辑一致左移门禁（Form-Factor Parity Gate）**：
   - **差异仅限呈现层**：同平台多形态（手机/平板、窄屏/宽屏）仅允许布局、视口与安全区差异；**业务层 100% 共享禁静默分叉**（传输、推送/流式、重连、实时状态同步、RPC 与核心交互禁按形态分叉或降级）。
   - **双层门禁**：(a) **项目本地静态左移门禁**扫形态分支仅含呈现层；(b) **S3/S5 双形态真机实时同步核验**（手机+平板同开同一活跃会话，免退出重进即实时同步）。
8. **结构化 5 维真人体验台账 `ux_audit_ledger.json` 与反敷衍校验（`DAO-178` SSOT）**：
   - **5 项固定维度（覆受影响页 + 相邻高频页）**：涉 UI/交互的 `S5a`/`S5b` QC 实证包必附通过校验的 `ux_audit_ledger.json`：① `duplicate_entry_points`（重复入口）；② `tap_feedback_debounce`（点击反馈/触感/防抖防重提）；③ `icon_authenticity_theme`（图标真实性/零假品牌手绘 SVG/双主题对比度）；④ `sheet_scroll_safe_area`（弹层/滚动/安全区手势零遮挡）；⑤ `orientation_cross_device_parity`（横竖屏旋转与多形态/跨设备一致）。
   - **反敷衍 Fail-Closed**：每条必绑真实截图文件名（`screenshot`）与可复现交互路径（`interaction_path`）；缺失/空维/缺图/无路径一律校验失败（`exit != 0`），禁空填 `PASS`。
   - **非 UI 合法 `waive`**：纯后端/CLI/库/文档（`ui_touched == false`）显式填 `waive.ux_audit_ledger="non_ui_only: backend/CLI/library/doc-only, 0 UI touched"` 放行。
9. **同屏兄弟与横竖屏对照（Gate A，仅 `ui_visible`/`device_hw`）**：改 UI/CSS/动画/布局/主题/渲染性能必交：①改前改后同屏视觉+交互证（覆目标及相邻兄弟控件/动画，防降 CPU/调动画致兄弟卡死/裁切/退化）；②响应式/移动/多布局交成对竖横屏或宽窄屏图（控件一致、0 裁切重叠、交互态一致）。缺项阻 `S5a`/`S5b`（P1 `REGRESSION_PARITY_MISSING`）；`backend_cli`/`docs_rules` 100% 免。
10. **反假全量与用户 Bug `leak_attribution`（Gate B1/B2）**：①**B1**：禁凭打勾、单测数或 CPU 读数报「全量通过/0 失败」；`ui_visible`/`device_hw` 全量并跑「清单+无脚本探索（附图/录屏）」且**发现置顶**（`backend_cli` 真 IO/注入免图，`docs_rules` 静态校验）；②**B2**：用户每报 1 实机 Bug（`ui_visible`/`device_hw`/`backend_cli`；`docs_rules` 错字/纯新需求免），关单前记 3 字段 `leak_attribution`（`missed_stage`: S3/S5a/S5b、`root_gap`: `missing_case|mock_masked|unchecked_viewport|metric_only_check|env_diff`、`new_regression_case`: 永久用例 ID）并实跑绿灯。

## 执行清单

1. 跑前端门禁（`fe:check`/`fe:lint`/`fe:typecheck`）与本地布局/重复入口/假品牌 SVG 左移 Lint（0 Emoji、0 内联样式脚本）
2. 核官方/品牌图标用权威矢量、功能图标纯 `<path>`（无 `<text>`）入白名单；核设备裁剪、0 重复入口与 0 自作主张
3. 注 **`>= 3x` 视口 + 长无断点/CJK** 溢出种子（禁空库），真引擎跑多视口几何（0 水平溢出、交互控件 `>= 24px`、0 重叠安全区碰撞、非白屏）
4. 改动触及开屏/启动/全局布局跑条件首帧 PNG 自检（纯后端/逻辑免）
5. 1:1 核验明暗/窄屏实图业务字段与文件名一致（禁空库/错页，违者 P0 `FAKE_EVIDENCE`），注路径与数据来源
6. 多形态改动过本地静态多形态左移门禁（仅呈现差异）并在 S3/S5 做双形态真机同活跃会话免退出重进实时同步核验
7. 涉 UI `S5a`/`S5b` 附通过 fail-closed 校验的 5 维 `ux_audit_ledger.json`（每项绑 `screenshot`+`interaction_path`；非 UI 显式 `waive`）
8. 改 UI/动画/性能交同屏+横竖屏对照（Gate A，非 UI 免）；全量探索发现置顶，用户 Bug 关单前补 `leak_attribution`+新用例绿灯（Gate B1/B2）

## AI 做不到的

视觉布局审美定稿、配色微调偏好、按钮文案措辞拍板、以及是否接受主界面风格大改，必须由用户亲自看图拍板。

## 做法

### 一、UI 质量门禁检查项与反例对照表

|检查维度|硬标准|真实踩坑案例|验证手段|
|---|---|---|---|
|图标与零 Emoji|生产 UI 0 Emoji；自定义图标纯 `<path>` SVG|SVG 含 `<text>` 跨 OS 渲染基线错位|`fe:check` + 图标白名单核对|
|严格 CSP 与双主题|0 内联 `style=`/`<script>`；响应宿主主题事件|内联事件被 CSP 静默拦截致按钮死钮|Console 0 CSP 报错 + 明暗对比截图|
|左移防 `UI-LAYOUT-BLINDSPOT`|本地布局 Lint + `>=3x` 溢出种子 + 真引擎多视口（控件 `>=24px`/0 重叠/0 安全区碰撞）|零像素单测全绿、浅库永不溢出、仅查 `scrollWidth` 漏压扁按钮|项目本地 lint + 真浏览器/真引擎几何测试|
|条件首帧与 1:1 实图|仅改开屏/全局布局跑首帧 PNG；业务字段非空；图名与画面 1:1 匹配（禁空库/错页，违者 P0 `FAKE_EVIDENCE`）|空库页面报过；首页充开屏、列表充详情假图|条件首帧自检 + 逐张人工/多模态 1:1 核验|
|设备裁剪与材质|手机隐藏桌面专属钮；Win11 全屏切换不闪|手机端残留无效钮；Win11 Mica 切换闪烁|真机截屏 + Win11 全屏往返 5 次实测|
|多形态逻辑一致（Form-Factor Parity）|手机/平板、窄屏/宽屏仅布局/视口/安全区差异；传输/推送流式/重连/实时状态同步/RPC/核心交互业务层 100% 共享|宽屏正常但窄屏静默分叉同步管线，导致必须退出重进才看到新消息|项目本地静态多形态左移门禁 + S3/S5 双形态真机同活跃会话实时同步实测|
|5 维体验台账与禁重复入口/假图标|禁重复入口与手绘假品牌 SVG；涉 UI `S5a`/`S5b` 交 `ux_audit_ledger.json`（5 维均绑 `screenshot`+`interaction_path`，非 UI 合法 `waive`）|底栏与顶栏堆叠重复入口、手搓山寨品牌图标、台账空填 `PASS`|本地静态左移扫拦 + fail-closed 校验 + QA 1:1 审图|
|Gate A/B1/B2 防回归与反假全量|同屏+横竖屏（`REGRESSION_PARITY_MISSING`）；探索全量发现置顶；3 字段 `leak_attribution`+新用例绿灯|降 CPU 致兄弟动画卡死；打勾报 0 败却用户撞 Bug|改前改后双图/录屏+`leak_attribution`|

### 二、标准前端验收命令

```bash
pnpm run fe:proto:check
pnpm run fe:typecheck
pnpm run fe:check
pnpm run fe:lint
pnpm run fe:test
node tool/verify/verify_html.mjs <目标页面或测试入口>
```

### 三、5 维真人体验台账最小 Schema（`ux_audit_ledger.json`）

```json
{
  "schema_version": 1,
  "commit_sha": "<40hex>",
  "ui_touched": true,
  "screens_covered": ["main_workspace", "adjacent_settings"],
  "dimensions": [
    {
      "dim_id": "duplicate_entry_points",
      "screen": "main_workspace",
      "interaction_path": "open nav -> inspect header & bottom actions",
      "screenshot": "evidence/s5a_main_workspace_light.png",
      "result": "PASS",
      "note": "0 duplicate entries"
    }
  ]
}
```

## 做到什么算好

- 前端门禁与项目静态布局/重复入口/假图标 Lint 全绿、Console 报错数为 `0`。
- `>= 3x` 溢出压力种子下真引擎多视口几何全过（0 水平溢出、交互控件 `>= 24px`、0 重叠/安全区碰撞），条件首帧与明暗/窄屏实图 1:1 核销无空库/错页/假图，涉 UI 交付通过校验的 5 维 `ux_audit_ledger.json`（非 UI 显式 `waive`）。
- 多形态/同平台客户端（手机/平板、窄屏/宽屏）通过静态多形态左移门禁且 S3/S5 双形态真机同活跃会话免退出重进实时同步全绿，业务/传输/流式/重连/RPC 零静默分叉或降级。

## 为什么成立

UI 故障集中在真实排版引擎下才暴露的挤压、重叠、溢出与空库/假图盲区；仅靠 `jsdom` 单测与浅种子永远抓不出 `UI-LAYOUT-BLINDSPOT`，必须靠「本地静态 Lint + `>=3x` 溢出种子 + 多视口全几何 + 1:1 实图」左移闭环。

## 什么现象说明它可能错了

- 纯后端 C11 算法修改（零前端变更）被强制跑首帧 PNG 或截多页实图：应按 `git diff` 是否触及界面/开屏/全局布局精准触发。
- 用空库或离屏假数据 mock 截图冒充真端到端验收：必须使用非空 `>=3x` 业务种子与真后端联动实图。

## 来源与继承

- 挂在 `fa-code-verify` 之下，引用 `qi-code-build-gates`。
