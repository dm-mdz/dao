---
id: qi-qa
layer: 器
mode: 固定
title: 技术质检：确定性音画测量、post.py 封装、拼图抽查与总门禁出证
parent: [shu-quality-floor]
uses: [qi-qa-blind-continuity, qi-render-and-review, fa-diagnosis, shi-team-qc]
gates: [G-vid-s4s8-gate, G-vid-blind-continuity]
roles: [剪辑包装, 质检]
use_when: 出片后、送审前或局部返修后，执行确定性音画基础测量、封装转码、逐镜/切点拼图抽查与总门禁出证时
not_when: 代替全模态直听直看或用户审美终审；Layer 1–3 跨镜 CV 与盲审细则命令（见 qi-qa-blind-continuity）
problem_types: ["长静止段", "帧率或重复帧异常", "GOP过大或moov后置致播放卡顿", "AI或图库源片四边角暗藏微小角标", "切点亮度或焦点大跳", "同亮度跨源跳色或源片抽帧插帧后帧速震荡", "混音电平或响度异常", "过暗或报警漏写结论"]
preconditions:
  - 达芬奇母版 tmp/<渲染名>.mov 或待审 MP4、分轨目录、剪辑表 edl_<ver>.json 已就绪
  - 已开 dao 任务，ffmpeg/ffprobe 与 gpu_python 可用
lifecycle: 在用
version: 14
derived_from: qi-qa v13；v14 补严禁对 >5MB 原始 MP4 直接调视觉读工具（改用外置盘轻量代理窗/JPG 关键帧 + <=1.5MB 64k m4a 分段防内置盘临时媒体缓存膨胀）硬红线
---
# qi-qa 技术质检与总门禁出证

## 原则

1. **读真实导出、给确定性测量**：工具只测实际导出的音视频，所有阈值写入报告，改参数写理由绝不改测量结果。
2. **三审分家**：基础机器测量（本卡）、零上下文跨镜盲审（`qi-qa-blind-continuity` / `shi-team-qc`）与创意自审（`fa-diagnosis`）物理分开，互不替代。
3. **报警逐条有结论，门禁是底线不是刷分靶**：机器无报错不等于满分，须配合全模态分段直听与短段直看，有报警逐条写清「已修 / 有意设计 / 误报及理由」落盘 `production/报警逐条结论_v<N>.md`。**G4/G11 仅为防穿帮的客观卫生底线，绝非创作目标**——严禁为凑指标在成片硬塞无动机压黑、机械淡化或变速削平人声情绪与戏剧反差；确属有意冷暖/节奏反差的切点，走 `color_bridge_note` / `motion_exempt_note` 显式留痕豁免。
4. **严禁直接读 `>5 MB` 原始 `.mp4`（防内置盘缓存膨胀）**：视觉/听觉核验严禁对 `>5 MB` 原始 `.mp4` 直接调用读文件工具；一律先在 `${LOCAL_WORK_ROOT}` 生成 `≤2–3 MB` 的 `360p/480p` 代理窗或 JPG 关键帧/联系表，叠加 `≤1.5 MB` `64k` `.m4a` 分段直听。

## 执行清单

1. 跑 `cinematic_gate.py` 总门禁 `v1.5.0`（含 **G4 亮+色温/色偏/饱和度四维门禁**与 **G11 `--require-smooth` 100% 全片逐帧流畅度硬门禁**，并对高风险 AI/图库源片启用 `--corner-zoom-times` / `--corner-zoom-out` 导出四边角 1:1 放大拼图目检）与全套确定性音画基础测量，核对 `qa_exit.json` 无工具报错
2. 抽看 `review_sheets.py`、`frame_sheets.py cuts`、`ymean.py` 逐镜与切点首尾帧，将全部报警逐条结论写入 `production/报警逐条结论_v<N>.md`
3. 按 `qi-qa-blind-continuity` 跑完跨镜 CV 预筛与零上下文盲审，确认 Sev-0 穿帮为 `0`
4. 提交双硬门禁一手证据：`G-vid-s4s8-gate`（总门禁退出码 `0` 与报告路径）与 `G-vid-blind-continuity`（独立跨镜抽帧/盲审报告与 `exception_reel.mp4` 路径）

## AI 做不到的

确定性机器测量只作全模态四件套的客观硬门禁，须配合分段 `.m4a`（每 `1.5–2` 分钟）100% 原生直听与 `540p/720p` 关键短段（`20–60` 秒）直看预检（纯文本模型降级走代理）；最终情绪与审美终审交用户结合 `exception_reel.mp4` 与成片拍板。

## 做法

### 一、确定性测量工具表（`engine_root/tools/qa/`）

| 工具 | 测量内容 | 典型报警 |
| --- | --- | --- |
| `audio_seams.py 旁白.wav` | 旁白短残片、硬切静音、句内断音 | `80 ms −26 dB 孤立残片` |
| `video_motion.py 成片.mp4` | 连续静止段、剪切、镜内突跳 | `连续 12 秒几乎不动` |
| `video_cadence.py 成片.mp4 --expect-fps 30` | 声明帧率、VFR、运动重复帧比 | `25% 运动帧重复(24→30)` |
| `continuity.py --video 成片 [--mix 成片] [--pairs-sheet cuts.jpg]` | 切点亮度/颜色跳变、短镜、声床掉空 | `切点亮度大跳 / 停顿掉空` |
| `focus_trace.py --video 成片 --edl edl.json --out 目录` | 切点前后显著性/焦点重心跳变 | `焦点跳变 0.419 超 0.35` |
| `mix_levels.py --narration … --music … --sfx … --mix … [--sfx-plan …]` | `under_speech`、配乐起伏、`lra_lu`、点状音效相对讲话、响度与真峰值 | 电平过低/过平/真峰值超标 |
| `review_package.py review/ [--review-project …]` | 送审包齐全、时长一致、无静音旧轨（主参 `--review-project`，兼容旧别名） | `music.wav 来自旧版` |
| `frame_sheets.py grid / crop / cuts` | `grid` 逐帧不去重、`crop` 原尺寸看穿模、`cuts` 前末3帧+后首3帧标 `ΔL≥45` | `后镜虚焦 / 接触穿模` |
| `script_reading.py` / `pronunciation_check.py` / `review_repeats.py` | 读音检查（`qi-listening-proxy`）与历史重复意见统计 | 某类问题第 3 次复发 |
| `continuity_audit.py` / `blind_review_kit.py` | Layer 1–3 跨镜 CV 预筛、零上下文盲审与回归门禁 | 见 `qi-qa-blind-continuity` |
| `cinematic_gate.py`（`qi/public/tools/`） | 总门禁 G1–G11（调色/闪白/G4 四维亮色/焦点/AE/去重/接触表/AV 同步 + G11 全片逐帧流畅度 + 四边角 1:1 放大） | 任一硬门禁 FAIL 退出码 `1` |

- 共同约定：`--json 文件` 存完整报告，`--fail-on` 有问题返回码 `1`；`mix_levels` 合并 `< 150 ms` 碎片，点状音效 `−18 dB` 为报警线（常用 `−6～−12 dB`），目标响度读 `本期决定.json` 的 `channel.lufs`（缺即停），真峰值 `≤ −1.5 dBTP`。

### 二、总门禁脚本 `cinematic_gate.py`（v1.5.0）

位于 `yong/video-flow/qi/public/tools/cinematic_gate.py`（纯 stdlib + `ffmpeg`/`ffprobe`，失败即红灯阻断，覆 G1–G11 调色/对比图/闪白/四维亮色/焦点/Resolve 退出/AE 母版/非卡去重与真动/审片拼图/AV 同步指纹/全片逐帧流畅度）：

- **G4 跨源跳色硬门禁（`v1.5.0` 升级）**：在原 `|ΔL|>25` 占比 `≤ 15%` 基础上，对相邻实拍/叙事切点检验 **`dWB ≤ 22.0`**（`--max-cut-dwb`）、**`dTint ≤ 10.0`**（`--max-cut-dtint`）、**`dSat ≤ 30.0%`**（`--max-cut-dsat`，`> 22.0%` 记提醒不阻断）；全序列相邻配对，自动排除宣纸卡/标题卡/动漫 A-roll/闪白转场（支持 `--include-aroll-color` 与 `--require-cut-color`），有意古今冷暖对比在 EDL 入镜写 `color_bridge_note`（≥ 4 字）显式豁免。
- **G11 播放流畅度硬门禁（`--require-smooth`，`v1.5.0` 升级）**：对交付成片校验三项硬指标，任一不达标即 FAIL（退出码 `1`）：
  1. **关键帧间隔 `max_gop ≤ 60`**（`--max-gop-frames`，默认 `60`，30fps 下 `≤ 2 s`，禁 250 帧超大 GOP 拖动卡顿）；
  2. **容器起播头 `moov` 前置**（MP4 顶层 `moov` 早于 `mdat`，即 `+faststart` 确保秒开起播）；
  3. **100% 全片逐帧流式扫描**（裁底 25% 字幕区）：除全片非静态区机械复帧 **`dup < 2.0%`**（`--max-dup-ratio`）外，同步强拦运动粗糙度 **`rough ≤ 0.65`**（`--max-roughness`）、周期锯齿抽搐 **`zig ≤ 3.0%`**（`--max-zig-pct`）、镜内意外硬切 **`int_cuts == 0`**（`--max-int-cuts`，EDL 逐镜模式）与非豁免 A-roll 局部冻结 **`frz ≤ 12.0%`**（`--max-aroll-freeze-pct`，其余动态镜 `> 10%` 提醒）；自动排除静态文字卡，艺术慢镜或刻意定格在 EDL 写 `motion_exempt_note`（≥ 4 字）显式豁免。
- **四边角 1:1 原像素放大核验（G9 扩展 `--corner-zoom-times` / `--corner-zoom-out`）**：按指定时间点抽帧并拼接四角 `1:1` 原像素（`240×180` 色框）放大拼图供目检，专防 AI/图库源片暗藏的微小角标、水印或残留编号。

### 三、跨平台出片封装 `post.py`、参考提示与拼图抽查

1. **封装与批测**：`python3 tools_root/hfz45/post.py --project <工程> --ver <ver> --outn <渲染名> --stems <分轨> --deliv <交付.mp4>`
   - ProRes 母版转 `deliver/<交付名>`（`x264 crf 17`、`-g 60 -keyint_min 60`、macOS 用 `aac_at` / 其他平台用 `aac` `320k`、`+faststart`、去元数据）+ `review/<ver>/picture.mp4`（无声 `crf 20`、`-g 60 -keyint_min 60`），连跑基础测量存 `tmp/qa_<ver>/`（退出码 `1` 转码失败必停，`2` QA 工具缺/错查 `qa_exit.json`，`0` 全绿）。
2. **参考提示与拼图**：`refhints.py <工程> <ver>` 仅提示不停链（主持间隔 `60–90 s`、单次 `3–8 s`、关键词约 `30`）；`review_sheets.py` 出 `6×5=30` 格逐镜拼图；`ymean.py` 测 `0–255` 均亮查过暗。
3. **条件守则与已知坑**：修改任何 QA 脚本前须按 `qi-qa-blind-continuity` 跑 100% 穿帮回归基准门禁；`continuity.py` 只看亮区中心，焦点看 `focus_trace.py`；跨平台 Python 脚本与配置一律存 **UTF-8（无 BOM）**；`mix_levels.py` 读中文路径用 UTF-8 解码。

## 做到什么算好

- `G-vid-s4s8-gate` 与 `G-vid-blind-continuity` 双门禁证据齐全；G4 相邻实拍切点 `dWB ≤ 22.0 / dTint ≤ 10.0 / dSat ≤ 30.0%` 与 `|ΔL|>25 ≤ 15%` 全绿；G11 全片逐帧流畅度（`max_gop ≤ 60`、`moov` 前置、`dup < 2.0%`、`rough ≤ 0.65`、`zig ≤ 3.0%`、`int_cuts == 0`、非豁免 A-roll `frz ≤ 12.0%`）全绿；高风险源片四边角 1:1 放大目检 0 隐蔽角标；无未说明 `> 2 s` 静止、真峰值 `≤ −1.5 dBTP`、跨镜 Sev-0 为 `0`、报警逐条落结论。

## 为什么成立

把所有能算的客观硬伤交给确定性机器工具与总门禁，叠加全模态直听直看，把用户注意力留给真正需要审美的终审环节。

## 什么现象说明它可能错了

- 误报过多需在守住 100% Sev-0 召回前提下降噪；漏放本应机器检出的硬伤立即补入回归测试集并修脚本。

## 来源与继承

- 挂在 `shu-quality-floor`、`shu-audio-fine-edit`、`shu-cut-continuity` 下，引用 `qi-qa-blind-continuity`、`qi-render-and-review`、`fa-diagnosis`、`shi-team-qc`。
- v9–v11（`DAO-044/067/069`）：补 `cinematic_gate.py` G11 流畅度与四角放大，统一切跨平台 `post.py` 封装与 `-g 60` / `aac_at` 契约。
- v12–v14（`DAO-072` 起）：升级 `cinematic_gate.py` v1.5.0（G4 四维跳色 + G11 全片逐帧流畅度）、明晰门禁为卫生底线，并补 `>5 MB` 原片 MP4 禁直读防内置盘缓存膨胀硬规。
