---
id: qi-theme-mac-psd
layer: 器
mode: 固定
title: Mac真Photoshop无弹窗批产PSD器（open -a、Place Embedded、sRGB强转与状态文件）
parent: [shu-theme-native-layering]
uses: [fa-theme-store-compliance]
roles: [工程封装]
gates: [G-srgb-export]
use_when: 目标商店、表盘提审或母稿交付明确要求输出真实Adobe Photoshop多图层PSD工程及工作区截图证明时
not_when: 仅交付纯单层静态桌面壁纸、无需多图层PSD的轻量化包，或当前宿主机无Photoshop环境时
problem_types: ["用osascript触发PS报-1712超时", "脚本弹窗alert卡死无人值守流水线", "直接粘贴导致透明图层像素偏移", "未强转sRGB引发跨端偏色", "伪造假分层PSD被商店识破退审"]
preconditions:
  - 目标设备或分发渠道明确需要真多图层 PSD 工程（非纯静态桌面壁纸免跑）
  - 目标 macOS 机器已安装 Adobe Photoshop（路径经变量 ${PHOTOSHOP_APP} 派生），且全量单层已通过 fa-theme-layer-qa 质检
lifecycle: 在用
version: 1
derived_from: 继承自 shu-theme-native-layering，协同 fa-theme-store-compliance；融合 Adobe 官方脚本/色彩管理规范与 Mac Photoshop 自动化出 PSD 实战
---
# qi-theme-mac-psd Mac真Photoshop无弹窗批产PSD器

## 原则

1. **按需启用，严禁一刀切**：本器仅服务于需要交付真实多图层 `.psd` 工程（如穿戴表盘商店提审、手机主题分层母稿、原创版权多图层工作区证明）的项目；纯桌面静态壁纸或无需 PSD 的动态壁纸直接跳过本器。
2. **用 `open -a` 触发 JSX，规避 AppleEvent 超时**：在 macOS 上通过 `open -a "${PHOTOSHOP_APP}" "${SCRIPT_PATH}"` 拉起并执行 `.jsx` 脚本，比 `osascript` 发送 AppleEvent 更稳定，彻底避免长批量操作触发 `-1712` 超时报错。
3. **全程无弹窗 + 状态文件回报（严禁 `alert()`）**：JSX 脚本开头必须设置 `app.displayDialogs = DialogModes.NO;`，执行结果、图层清单与异常堆栈一律写入 `${THEME_WORK_DIR}/psd_build_status.json`，严禁调用 `alert()` 或 `confirm()` 卡死流水线。
4. **`Place Embedded` 零偏移锚定三大规范图层组**：严禁通过剪贴板粘贴或手工估算坐标；统一调用 Photoshop 原生 `Place Embedded`（`Plc ` ActionDescriptor）将同尺寸透明 PNG 智能对象零偏移锚定进三大规范组：
   - `01_息屏AOD层`（仅穿戴需 AOD 时置入，非穿戴按需省略或留说明）
   - `02_表盘UI组件层`（非表盘端对应命名为 `02_UI组件层`）
   - `03_插画分层原稿`（底图在下、主体居中、前景在上，保留精确中文语义图层名）
5. **保存前强制转换 `sRGB IEC61966-2.1`（门禁 `G-srgb-export`）**：写盘前在脚本中显式调用 `doc.convertProfile("sRGB IEC61966-2.1", Intent.RELATIVECOLORIMETRIC, true, false)`，并开启最大化兼容性（`MaximizeCompatibility = QueryStateType.ALWAYS`），保证跨设备与跨系统预览零色差。

## 执行清单

1. 核对本批次单层清单已通过 `fa-theme-layer-qa`（精确分母 `done/total` 清零、命名实图一致、全透明 32 位）
2. 从本机配置派生 `${PHOTOSHOP_APP}` 与 `${THEME_WORK_DIR}`，生成待装入清单 `manifest.json`（含画布尺寸、三大组与顺序）
3. 编写或参数化执行无弹窗 `.jsx`（设 `DialogModes.NO`、`Place Embedded` 零偏移入组、强转 `sRGB IEC61966-2.1`、写状态文件禁 `alert`）
4. 通过 `open -a "${PHOTOSHOP_APP}" "${SCRIPT_PATH}"` 批量出 PSD，轮询状态文件确认全部 `status=OK` 且无异常退出
5. 在真实 Photoshop 中核验图层树、图层可见性与色彩配置文件，按提审需要截取展开全部规范组的真实工作区全屏证明图

## AI 做不到的

在未授权环境下接管用户桌面鼠标键盘、代用户完成 Adobe 账号激活登录，以及在 Photoshop 发生宿主机弹窗授权（如 macOS 辅助功能/文件访问系统权限）时点击允许，须由用户本人授权或操作。

## 做法

### 一、无弹窗触发与核心 JSX 骨架

```bash
# macOS 通过 open -a 稳定触发 Photoshop 执行 JSX（所有路径由本机变量派生）
open -a "${PHOTOSHOP_APP}" "${THEME_WORK_DIR}/scripts/build_psd.jsx"
```

```javascript
// 核心无弹窗、Place Embedded 零偏移与 sRGB 强转骨架
app.displayDialogs = DialogModes.NO;
function placeEmbeddedZeroOffset(filePath) {
    var desc = new ActionDescriptor();
    desc.putPath(charIDToTypeID("null"), new File(filePath));
    desc.putEnumerated(charIDToTypeID("FTcs"), charIDToTypeID("QCSt"), charIDToTypeID("Qcsa"));
    var offset = new ActionDescriptor();
    offset.putUnitDouble(charIDToTypeID("Hrzn"), charIDToTypeID("#Pxl"), 0.0);
    offset.putUnitDouble(charIDToTypeID("Vrtc"), charIDToTypeID("#Pxl"), 0.0);
    desc.putObject(charIDToTypeID("Ofst"), charIDToTypeID("Ofst"), offset);
    executeAction(charIDToTypeID("Plc "), desc, DialogModes.NO);
}
// 保存前统一 sRGB IEC61966-2.1 色彩转换（满足 G-srgb-export）
doc.convertProfile("sRGB IEC61966-2.1", Intent.RELATIVECOLORIMETRIC, true, false);
// 写 JSON 状态文件回报，严禁 alert()
```

### 二、三大规范图层组与验证口径

| 规范图层组名 | 组内层级顺序（自底向上） | 适用说明 |
| --- | --- | --- |
| `01_息屏AOD层` | 纯黑底 → AOD 极简指针/数字与线条 | 仅穿戴设备带 AOD 时启用；默认可设隐藏便于看亮屏 |
| `02_表盘UI组件层` | 柔影/磨砂圆托 → 抽象无商标图标 → 主时钟与数据字 | 非表盘端命名为 `02_UI组件层`；确保零第三方原标 |
| `03_插画分层原稿` | 无洞底图 → 主体完整层 → 前景遮挡层 → 点缀层 | 图层名与质检通过的中文语义名 100% 一致 |

### 三、长期演进备注（UXP `.psjs` 路线）

- Adobe 官方正逐步以 UXP Scripting（`.psjs` + `imaging` / `batchPlay`）取代传统 ExtendScript（`.jsx`）。当前版本优先以稳定无依赖的 `.jsx` + `open -a` 跑通批量封装；未来若 Photoshop 移除 ExtendScript 引擎或需更高吞吐异步流水线，按同等无弹窗、`Place Embedded` 与 `sRGB` 契约平滑迁移至 UXP `.psjs`。

## 做到什么算好

- 批量生成的每一个 `.psd` 在真实 Adobe Photoshop 中打开均无报错弹窗，三大规范组结构整齐，每个图层像素 0 偏移对齐，色彩配置显示 `sRGB IEC61966-2.1`。
- 状态文件记录全部 `done/total` 清零，版权证明截图真实展现完整展开图层树。

## 为什么成立

商店审核与专业设计交付认的是真实可控的多图层 Photoshop 工程。用 `open -a` + `DialogModes.NO` + `Place Embedded` + `sRGB` 强转把易错的手工拼层做成可重复的确定性流水线，彻底消除手抖偏移、漏转色域和弹窗死锁。

## 什么现象说明它可能错了

- 脚本跑到一半无响应卡死或报 `-1712`：说明误用了 `osascript` 或脚本内残留 `alert()` / 缺失 `DialogModes.NO`。
- 打开 PSD 后主体歪斜或尺寸缩放失真：说明未使用同画布零偏移 `Place Embedded`（`Plc `）或单层原图尺寸不统一。
- 导出合图发灰或偏绿：说明遗漏 `convertProfile("sRGB IEC61966-2.1", ...)` 步骤。

## 来源与继承

- 挂在 `shu-theme-native-layering` 下，协同 `fa-theme-store-compliance` 落地 `G-srgb-export`。
- 结合 Adobe Photoshop 官方脚本/色彩管理指南与 Mac 自动化出 PSD 实战沉淀。
