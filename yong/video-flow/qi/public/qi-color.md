---
id: qi-color
layer: 器
mode: 固定
title: 达芬奇调色：逐镜 CDL + 跨源色彩桥接 + 真 Resolve GPU 4 节点与 DCTL 门禁
parent: [shu-color]
uses: [qi-timeline-assembly, qi-qa]
roles: [剪辑包装]
use_when: 锁剪后给实拍/主持人调色、给 AE 宣纸图形与 AI 动画做轻量跨源色彩桥接，或做局部二级调色时
not_when: 锁剪前（不做风格调色）；禁止给纯文字或宣纸图形套重度电影风格 LUT
problem_types: ["多源色彩过渡生硬", "同亮度跨源冷暖硬跳", "暗场黑洞或过提起噪", "纸墨叠压变暗黄", "离线脚本冒充达芬奇调色", "切点亮度大跳超标"]
preconditions:
  - 已完成 S6 锁剪，剪辑表与取源补帧素材就绪
  - 本机 DaVinci Resolve Studio 与脚本接口（resolve_modules/resolve_dll）及风格 LUT 可用
lifecycle: 在用
version: 8
derived_from: qi-color v7；沉淀单画幅隔离 Resolve 项目、局部缓存回读、外部 .drp 备份与已调色母片快速重对时复用契约
---
# qi-color 达芬奇调色（真 GPU 4 节点与跨源桥接）

## 原则

1. **锁剪后动色、主机作锚点**：锁剪前不做风格调色；以已审定主持人镜头风格作为全片曝光与色温锚点。
2. **区分禁套重 LUT 与轻量跨源桥接**：实拍与主持人走完整 CDL + 风格 LUT；AE 宣纸/原文卡与 AI 叙事动画**禁套重度偏色 LUT**，但必须纳入轻量跨源色彩桥接（宣纸高光控在 ~85–88% 温润暖调防 95%+ 惨白硬撞；暗夜 AI 动画微提暗部细节呼应暖光）。
3. **严禁离线均值脚本冒充达芬奇**：正式调色必须经 Resolve 官方 API/MCP 驱动真实 GPU 4 节点渲染并输出 `resolve_run_log.json`，以导出实片对比图验收（不只看软件内预览）。
4. **多片源混剪禁沿用单源微调 Slope**：多来源混剪严禁仅做象征性微调（如 `1.004/0.996`），必跑两阶段真逐镜色温/色偏/饱和度归中与相邻实拍切点双向收敛。
5. **单画幅隔离、局部缓存回读与已调母片复用**：每个 Resolve 项目严守**单一画幅/比例**（零混排横竖时间线），仅设项目级 `perfCacheClipsLocation` 并立即 `GetSetting` 回读核验（**禁改全局偏好 `SetSettings`、`SetCurrentDatabase` 或 `DeleteProject`**）；关工程前必先 `SaveProject` + `ExportProject` 留外部 `.drp` 备份；仅改旁白/时序且底片已调色时，直接复用已调色 ProRes 母片重对时，**零重启 Resolve**。

## 执行清单

1. 跑 `xmlgrade.py` 计算逐镜 B2/B3 与跨源桥接 CDL（有本期规则则挂 `plan_v1.json` 的 `grade_rules`）
2. 在真 DaVinci Resolve GPU 上落地 4 节点链路（N1 逐镜 RGB 归中 CDL → N2 相邻实拍切点 2 轮双向靠拢/跨源桥接 CDL → N3 分级预混 LUT [纸墨严格 OFF] → N4 GPU DCTL 椭圆柔光主背分离 + 压艳红），核验每段 `GetNumNodes() >= 4` 与 N4 生效实证
3. 导出分幕前后对比图与 `resolve_run_log.json`，实跑 `cinematic_gate.py`（G4）核验全片 `|ΔL|>25` 占比 `≤ 15%` 及相邻实拍切点 `dWB ≤ 22 / dTint ≤ 10 / dSat ≤ 30%`（`> 22%` 复核）、纸墨均亮锚定 `74–78%`、8-bit 极暗安全提亮 `≤ 18–21%`（100% 裁图验噪）
4. 按需对问题实拍镜头做局部二级跟踪调色（区分自动脚本静态柔光与达芬奇 GUI 动态 Power Window + Tracker / Qualifier 精修，禁伪造日志冒充）并看对比图；渲染结束优雅退出 Resolve 确认进程清零

## AI 做不到的

最终颜色氛围、跨源过渡顺不顺眼由用户看 1–2 分钟综合样片与成片定调，示波器与机器门禁只负责客观报警与防偷懒。

## 做法

### 一、一级计算 `xmlgrade.py` 与规则钩子

```bash
gpu_python tools_root/hfz45/xmlgrade.py <工程> <ver> <序列名>   # 输出 review/v1/b3_<ver>.json
```

- **五类分块**：按剪辑表分主持人 / 现代图库 / 古代纪录片 / AI 叙事动画 / 宣纸图形五类，跨类切点纳入跨块过渡计算（不再因图形打断跳过衔接）。
- **B2（中性与同块靠拢）**：每镜取 6 帧低饱和中间调估白平衡向略暖中性拉（增益 `1 + 0.6×(目标/现值 − 1)`，限 `0.85–1.18`）；黑白位取 `1% / 99.5%` 分位（斜率 `0.85–1.35`）；同块亮度向块中位拉半（gamma `0.8–1.25`，保留有意暗场层次）。
- **B3（饱和/冷暖/跨块/暗场/高光）**：饱和向 `0.5 块中位 + 0.5 全片中位` 拉（限 `0.85–1.18`）；冷暖 `0.96–1.04`；跨块亮度差 `> 0.15` 两边各收 `25%`（图形/动画用轻系数）；高光 `> 3%` 且蓝红比 `> 1.08` 收回白平衡；套 LUT 后均亮 `< 0.12` 先去偏蓝再降 gamma 至 `≥ 0.14` 记 `dark_lift`。
- **规则钩子**：`plan_v1.json` 配 `"grade_rules": "production/<规则>.json"` 由 `graderules.py` 自动覆写（缺失或未套成非 0 退出拦停），绝不手跑被冲掉。
- **套用与二级**：`dv_build.py` 为老版**单节点** XML+CDL+LUT 套用脚本（`NodeIndex:'1'`，写 `dv_<ver>.json`），不构建 G1 所需的 4 节点 GPU 链与 `resolve_run_log.json`；正式 4 节点 GPU 调色与 DCTL 必须经 Resolve MCP `run_script` + `update_dctl`（或专用 4 节点脚本）执行并落盘 `resolve_run_log.json`。LUT 仅认 `lut_dir` 下**相对路径**（放入子目录后 `RefreshLUTList()` 再套，导出复核）；二级调色（`sec_shots.py` + `secondary.py`）只做问题实拍（艳红/青蓝亮部/离群肤色），主持人与图形不做。

### 二、真 Resolve Studio 21.1 GPU 4 节点架构与 4 个必避硬坑

- **4 节点链路**：N1 一级 CDL → N2 跨源桥接 CDL → N3 分级预混风格 LUT（纸墨段严格 OFF）→ N4 GPU DCTL 椭圆柔光 Power Window + Hue-vs-Sat 压艳红；输出 `resolve_run_log.json`（含 `resolve_version`、`GetNumNodes>=4`、`RenderJob` 完成态、N4 `MAD>0`），由 `cinematic_gate.py` 强拦。
- **单画幅隔离与外置配置（`${RUNTIME_ROOT}/tools/vtools_v1/resolve_single_format.py`）**：① 严格 1 项目 = 1 画幅，核对活动时间线 `width/height/fps/square PAR/outputResMatchTimelineRes`；② 仅写项目级 `perfCacheClipsLocation` 并立做 `GetSetting` 回读，用无外部依赖的服务端诊断包装执行，禁碰全局库设置与删库操作；③ 频道 LUT、DCTL 与模板路径全由频道 JSON 配置注入（零硬编码）；④ `CloseProject` 前必导外部 `.drp` 备份。
- **Resolve 21.1 四大实踩坑**：
  1. `Graph.ApplyGradeFromDRX()` 在 Studio 21.1.0.14 界面态会崩溃弹窗，改用原生节点/菜单建 4 串行节点（仅经同版主机实测通过 `-nogui` 无崩时才可启用验证版 DRX 模板）；
  2. `AppendToTimeline` 的 `endFrame` 存在闭开区间 off-by-one，入轨后必回读每段 `GetDuration()` 校验总帧零误差；
  3. Graph API 无法直接设 Power Window 坐标，改用 GPU DCTL（`update_dctl`）实现椭圆柔光与压艳红，以预混 `.cube` LUT 控混合度；
  4. N1+N2+N4 三层叠压易把浅色纸墨压暗发黄（`< 72%`），必须把纸墨均亮锚定 **`74–78%`**；8-bit 极暗源安全提亮上限 **`18–21%`** 并 100% 裁图验噪；跨源亮差悬崖用「尾段缓降 + 桥接 CDL + 6f 柔桥」削平。
- 逐帧取帧在 Windows ffmpeg 用 `-fps_mode passthrough`；渲染后按 `qi-render-and-review` 优雅关闭 Resolve。

### 三、多片源两阶段 CDL 解算规范（Node 1 归中 + Node 2 切点收敛）

1. **安全 ROI 采样**：每镜取首/中/尾 3 帧中心安全 ROI（`y 12%–80%, x 10%–90%`，自动避开上下字幕条与黑边），测 `WB = R − B`、`Tint = G − 0.5×(R + B)`、`Sat%`、`Luma`。
2. **Node 1（逐镜 RGB 归中）**：按分组目标锚点（历史暖中性、现代洁净中性、主机锚点）经等亮度加权 RGB Slope 拉回 `65%–82%` 偏差（Slope 限 `0.78–1.24`，绿通道限 `0.86–1.14`，超饱和压回目标上限）。
3. **Node 2（相邻实拍切点 2 轮双向靠拢）**：模拟过 Node 1 后的前镜尾帧与后镜首帧差值，跳过闪白转场与 EDL 显式 `color_bridge_note` 豁免切点，对 `|dWB| > 8 / |dTint| > 3.5 / |dSat| > 12%` 施加 2 轮双向收敛（普通实拍权重 `0.45`、主机锚点轻权 `0.18` 保稳），收敛至 G4 硬线（`dWB ≤ 22 / dTint ≤ 10 / dSat ≤ 30%`，`> 22%` 复核）以内。
4. **反一刀切豁免**：全序列相邻配对，自动排除宣纸卡/标题卡/动漫 A-roll/闪白转场；有意古今时空冷暖对比在 EDL 入镜写 `color_bridge_note`（≥ 4 字）留痕豁免。

### 四、脚本自动化基线 vs 二级局部动态跟踪界线

- **自动脚本能稳做的（全片默认跑）**：Node 1 逐镜归中（Shot Matching）、Node 2 相邻实拍切点 2 轮双向靠拢过渡色（Color Bridging）、Node 3 分级预混 LUT（纸墨/UI 严格 OFF）、Node 4 静态椭圆柔光与压红 DCTL。
- **必须按需真实二级精修的（不靠静态脚本冒充）**：受 Resolve Graph API 限制，涉及**移动人脸/主体塑光（Power Window + Tracker 动态跟踪）**或**局部肤色/单色抠选（Qualifier）**的问题实拍镜，按需在达芬奇 GUI 或官方支持入口完成并留存局部前后对比帧与整段播放核验；普通无问题镜头与 `≤3` 镜纯错字微调免走手工跟踪。

- **防冒充判据（正反例）**：正例——重点逆光人脸镜在达芬奇 GUI 建 Power Window + Tracker 跟踪头部并用 Qualifier 仅校正肤色，留存**跟踪曲线/动态蒙版截图、局部前后对比帧与整段原速无闪烁核验**（0 个符合条件镜头则如实记「未触发/未测」）；反例——仅改全局 RGB Slope 或套静态中心椭圆 DCTL 就把该镜标为“已完成二级局部动态跟踪”。

## 做到什么算好

- 4 节点 GPU 链路目标镜头 100% 命中无漏且 `resolve_run_log.json` 齐全（老版单节点 `dv_build` 仅限轻配对照）；同块相邻镜肤色冷暖连贯，跨源切点柔顺，全片 `|ΔL|>25` 切点占比 `≤ 15%` 且相邻实拍切点 `dWB ≤ 22 / dTint ≤ 10 / dSat ≤ 30%`；无黑洞暗镜、无发蓝高光、无纸墨发黄，二级调色不闪不露边。

## 为什么成立

以主机为锚点叠加真 GPU 4 节点与跨源轻量桥接，既保住图形与 AI 动画原生质感，又根治多源混剪的一刀亮一刀黑断层。

## 什么现象说明它可能错了

- 仍觉色彩过渡硬或一刀黑：查图形高光是否未压、暗夜段是否缺桥接 CDL/柔桥或 `|ΔL|>25` 超标；图形/动画发灰失色：误套了重风格 LUT，立即关掉 N3 LUT。

## 来源与继承

- 挂在 `shu-color` 下，引用 `qi-timeline-assembly`、`qi-qa`。
- v5（`dao 0.2.1`）：压缩重复段落并规范 8 段顺序至 `< 8.5 KB`，补 `roles: [剪辑包装]`，完整保留 4 节点、DCTL 与 B2/B3 精确参数；v6（`DAO-072`）：补多片源两阶段 CDL 解算与 G4 四维跳色门禁；v7（`DAO-135`）：明晰自动脚本基线与真实二级局部动态跟踪（Power Window + Tracker + Qualifier）执行界线；v8：沉淀 `resolve_single_format.py` 单画幅隔离、局部缓存回读、外部 `.drp` 备份与已调色母片快速重对时复用契约。
