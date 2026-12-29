---
id: shu-code-ui-render-gate
layer: 术
title: 桌面/插件/移动端 UI 零 Emoji、线性 SVG、严格 CSP、双主题与实图验收术
parent: [fa-code-verify]
uses: [qi-code-build-gates]
roles: [前端壳, 架构]
use_when: 开发或修改桌面 Svelte UI、插件 Web 页面、侧边栏/工具栏图标、跨平台窗口材质或移动端界面时
not_when: 纯后端 C11 逻辑或无任何界面输出的 CLI 脚本改动
problem_types: ["生产UI残留Emoji或默认蓝标", "SVG含text标签跨系统字体偏移", "内联style或script触发严格CSP拦截", "暗亮双主题对比度失效或卡片空白", "手机端残留桌面专属无效按钮"]
preconditions:
  - 已具备真实浏览器（Chrome/Edge + verify_html.mjs）或真机截屏手段
  - 已明确产品暗/亮双主题设计令牌与图标白名单（如 icon-paths.ts）
  - 涉及新页面或核心交互改造时已取得用户确认的本地 HTML 原型
lifecycle: 在用
version: 2
derived_from: 原 shu-code-ui-render-gate v1；v2（DAO-147/S1228-184942）立 UI 零自作主张禁擅增按钮/面板/页签/页面硬门禁
---
# shu-code-ui-render-gate 桌面/插件/移动端 UI 零 Emoji、线性 SVG、严格 CSP、双主题与实图验收术

## 原则

1. **零 Emoji、纯 `<path>` 线性矢量图标**：生产 UI 与侧边栏导航严禁使用 Emoji 当按钮或状态图标，也严禁保留框架默认蓝标；定制图标（如 `dao-code`、`dao-video`）必须写成纯 `<path>` SVG 并注册进白名单（`icon-paths.ts`），**禁止在 SVG 内写 `<text>`**，彻底杜绝 Windows / macOS / Linux 字体漂移导致的裁切错位。
2. **严格 CSP 与明暗双主题联动**：插件与桌面 Web 页面强制遵守严格 CSP——禁用内联 `style="..."` 属性与内联 `<script>`，全部样式收口进外部样式表与 CSS 变量；插件监听 `bf:context:update` 实时同步宿主明暗主题，双主题下文字与边框对比度均须清晰可读。
3. **按设备能力裁剪、绝不留假控件与 UI 零自作主张（`S1228-184942`）**：当前设备不支持的能力（如手机端无「设为主设备」能力）直接从界面移除控件，不留点不动或报错的假按钮；**严禁自作主张新增老板或已批规格范围之外的按钮、面板、设置页签或新页面（QC/QA 发现即判 P1 打回并当场删净）**，同时不擅改既有主页面布局或堆多余手动开关。
4. **窗口材质稳定无闪烁**：Win11 桌面窗口在最大化、还原、全屏切换时必须同步维护 Mica/实底材质，减少重 GPU 模糊叠加开销，严禁出现黑边或背景狂闪。
5. **实图肉眼逐字段验收，不信纯 DOM 断言**：UI 改动先过静态门禁与单测，再运行 `tool/verify/verify_html.mjs`（真实浏览器点击 + 截图 + 0 JS Console Error）或真机截屏，必须亲眼核对每个业务字段绑定（防字段名写错渲染出空白卡片），并说明截图是否使用演示数据。

## 执行清单

1. 运行前端静态门禁（`fe:check`、`fe:lint`、`fe:typecheck`）确认零 Emoji、零内联样式/脚本、零类型错误
2. 核对新增图标均为纯 `<path>` SVG（无 `<text>`）且已注册进宿主/前端图标白名单
3. 核对按设备能力正确裁剪不支持控件，且未擅自改版既有主页面或新增非必要手动开关
4. 运行 `node tool/verify/verify_html.mjs` 或真机实跑捕获明暗双主题与窄屏真实截图，确认 Console Error = 0
5. 亲眼审阅截图中的标题、状态标签、数据字段、对齐与对比度，并在汇报中写明实图路径与数据来源

## AI 做不到的

视觉布局审美定稿、配色微调偏好、按钮文案措辞拍板、以及是否接受主界面风格大改，必须由用户亲自看图拍板。

## 做法

### 一、UI 质量门禁检查项与反例对照表

| 检查维度 | 硬标准 | 真实踩坑案例 | 验证手段 |
| --- | --- | --- | --- |
| 图标与零 Emoji | 生产 UI 0 Emoji；自定义图标纯 `<path>` SVG | 早期 SVG 含 `<text>` 在 Win11 与 macOS 渲染基线错位 | `fe:check` 扫描 + 查看 `ui/src/view/common/icon-paths.ts` |
| 严格 CSP 与双主题 | 0 内联 `style=` / `<script>`；响应 `bf:context:update` | 内联事件被 Electron CSP 静默拦截导致按钮点不动 | 浏览器 Console 0 CSP 报错 + 明暗两张对比截图 |
| 业务字段实图核对 | 每个卡片字段真实有值，无 `undefined` / 空白 | 单测全绿但因字段名大小写错配导致整列空白卡片 | `verify_html.mjs` 截实图肉眼逐栏核验 |
| 设备裁剪与材质 | 手机隐藏主设备按钮；Win11 全屏切换不闪 | 手机端残留无效主设备按钮；Win11 Mica 切换闪烁 | 真机截屏 + Win11 最大化/全屏往返 5 次实测 |

### 二、标准前端验收命令

```bash
pnpm run fe:proto:check
pnpm run fe:typecheck
pnpm run fe:check
pnpm run fe:lint
pnpm run fe:test
node tool/verify/verify_html.mjs <目标页面或测试入口>
```

## 做到什么算好

- 前端 5 项门禁全绿、浏览器 Console 报错数为 `0`。
- 明暗双主题与目标设备窄屏真实截图全部经过肉眼逐字段核验，零空白卡片、零错位、零闪烁、零多余控件。

## 为什么成立

UI 缺陷具有强视觉与运行时特征——样式错位、CSP 拦截、字段名拼错导致的空白列表、跨系统字体漂移与 Win11 Mica 闪烁，靠纯逻辑单元测试完全抓不出来，必须靠「静态禁令 + 真实浏览器/真机截图肉眼看」双保险拦住。

## 什么现象说明它可能错了

- 纯后端 C11 算法修改（零前端文件变更）也被强制要求截 10 张无关页面图：应按 `git diff` 是否触及 `ui/`、`shell/`、`plugins/` 或 `mobile/` 界面精准触发。
- 用离屏假数据 mock 截图冒充真实端到端联调：离屏截图仅证样式，真实数据绑定必须附带真实后端联动实图。

## 来源与继承

- 挂在 `fa-code-verify` 之下，引用 `qi-code-build-gates`。
- 充实重建自原 `shu-code-ui-render-gate` v1，融合多端桌面/移动研发项目 UI 材质、图标与裁剪实案及 `verify_html.mjs` 实图核验规约。
