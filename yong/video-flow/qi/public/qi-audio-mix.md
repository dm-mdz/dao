---
id: qi-audio-mix
layer: 器
mode: 固定
title: 混音与分轨：两阶段冻结依赖、声学黄金配方、戏眼豁免与响度硬门禁
parent: [shu-sound-design]
uses: [qi-asset-library, qi-timeline-assembly, qi-qa]
gates: [G-vid-loudness-lufs]
roles: [声音]
use_when: 按声音设计表做配乐剪接、微闪避、戏眼音效突出、5 轨预混、响度统一，或改声音原地换分轨重渲时
not_when: 旁白本身的生成与精剪（见 qi-voice、qi-voice-edit）
problem_types: ["音乐太平或忽大忽小过山车", "戏眼音效被削平没突出", "用旧EDL混音致音画不对帧", "响度或真峰值不达标", "AAC帧0瞬态削波"]
preconditions:
  - 阶段 1 旁白已装配（压缩前原位去呼吸全气口 ≤ -55 dBFS 且 FunASR 0 吞字，句间相邻 RMS 跳变 ≤ 1.5 dB）
  - 阶段 2 终版混音前：edl.json 与 AE 关键帧（fx/G_v1/ae/events.json）已冻结并算出 edl_sha256
  - 本期 aud<期>.py 与声音设计表、素材路径及 production/本期决定.json 就绪
lifecycle: 在用
version: 11
derived_from: qi-audio-mix v10；v11（DAO-069）升级全模态分段 .m4a 原生直听+响度/G10 客观硬门禁双证
---
# qi-audio-mix 混音与分轨

## 原则

1. **两阶段音频顺序（防脏缓存与过山车）**：
   - **阶段 1（旁白稳态）**：遵循声学黄金配方——**压缩前原位去呼吸（全气口 `≤ -55 dBFS` 且独立 FunASR 0 吞字）**、硬锁**句间相邻 RMS 跳变 `≤ 1.5 dB`（`p05–p95 ≤ 2.2 dB`）**；**严禁为凑旧 `LRA ≥ 3.0 LU` 阈值人为加减 `±3 dB` 分段增益**。
   - **阶段 2（SFX 与终版混音强后置）**：必须在 `edl.json` + AE 关键帧冻结之后执行；EDL/AE 只要改动，旧混音缓存立刻失效。
2. **依赖指纹与双硬门禁**：终版 `mix_*_qa.json` 与 `sfx_sync_audit_*.json` 必写 `edl_sha256` 并过 `cinematic_gate.py` **G10**（AE 卡片与视觉锚点 0 静音、`max_dt ≤ 0.05 s`、高出 BGM `≥ +4 dB`、`--stems-dir` 实读 PCM）与 `G-vid-loudness-lufs`（实测响度与真峰值 `≤ -1.5 dBTP`）。
3. **原地换轨与微闪避护栏**：改声音只改脚本并 `ReplaceClip` 原地换分轨重渲，不重建时间线；分轨相加 = 成片；BGM 平滑微闪避（`-1.8 ~ -2.5 dB`，release `280–350ms`）；安全限幅不抹平戏眼瞬态。

## 执行清单

1. 核对前置冻结：旁白过压缩前去呼吸（`≤ -55 dBFS`/FunASR 0 吞字）与句间 RMS 跳变 `≤ 1.5 dB`，`edl.json` + AE 关键帧冻结并记 `edl_sha256`
2. 跑 `aud<期>.py` 生成 5 分轨（对拍先跑 `beat.py`，`clarity > 1.5` 才对拍），设 BGM 平滑微闪避与 `hero_sfx`/`no_duck` 标记
3. 跑 `stems_final.py` 统一至 `本期决定.json` 的 `channel.lufs` 并保护声标与戏眼，核分轨相加等于成片、`dv_build.py` 进达芬奇仅做总线交付
4. 跑 `mix_levels.py` 与 `cinematic_gate.py` **G10**（含 `--stems-dir --require-av-sync`），提交 `G-vid-loudness-lufs` 实测响度与真峰值日志（`≤ -1.5 dBTP`），并将成片音轨转轻量 `.m4a`（每 `1.5–2` 分钟切段）100% 原生直听复核 BGM 抢词、戏眼打透与音画对拍（纯文本模型降级走测量代理并标待人工听审）

## AI 做不到的

最终情绪起伏带不带感、戏眼冲击力与 Fairlight 主观听感精修由用户拍板：具备全模态能力须先完成分段 `.m4a`（`1.5–2` 分钟）100% 原生直听叠加 G10/`G-vid-loudness-lufs` 测量双证（纯文本模型降级走客观测量代理并标「待人工听审」，没听过禁写“已听过”）；仍拿不准的主观分歧进 S8「要你定的」给 `A（推荐）/ B / C`。

## 做法

### 一、生成 5 分轨：`production/scripts/aud<期>.py`

```bash
gpu_python <工程>/production/scripts/aud<期>.py <工程> <ver>   # 产 review/v1/stems_<ver>/{narration,music,fx,bg,des,mix_check}.wav
```

- **配乐回接与微闪避**：块间 `2 s` 等功率交叉；超曲长在可用尾前 `2 s` 回接，**禁播到曲尾静音**；情绪分段推进（铺垫 `−16～−19 dB` / 推进 `−11～−13 dB` / 高潮 `−5～−8 dB`，关键转折骤停 `0.5–0.8 s`）；人声入时 BGM 平滑微闪避 **`-1.8 ~ -2.5 dB`（release `280–350ms`）**。
- **开场与戏眼**：开场强段第 0 帧满电平再落回（见风格包）；动作音效早 `1–2` 帧（点状相对讲话 `−6～−12 dB`，铺底 `−18～−22 dB`，闪白早 `0.12 s`）；关键戏眼在 `aud_log.json` 标 `hero_sfx: true` / `no_duck: true`，于气口高出铺底 `8–12 dB` 打透。

### 二、统一增益与戏眼豁免：`stems_final.py`

```bash
python tools_root/hfz45/stems_final.py <工程> [输入分轨目录，默认 stems] [输出目录，默认 stems_final]
```

- 5 条分轨（`narration / music / fx / bg / des`，兼 3 轨）对齐等长 → 整体至 `本期决定.json` 的 `channel.lufs`（缺即停）→ 仅旁白 `−4 dBFS` 限幅 → 各轨和超 `−2.8 dBFS` 处局部压配乐与音效（最多 4 轮、`0.12 s` 平滑；避 `−3.3` 过压与 `−2.5` 贴红线）→ 真峰值 `> −1.5 dBTP` 整体回收；输出 `24 bit / 48 kHz` WAV（另写 `qa_sfx_sum.wav`）。
- **戏眼豁免**：`no_duck` / `hero_sfx` 窗不进全局局部压限削平；`hero_sfx` 窗内（含前 `0.15 s` 预备窗）自动闪避 `bg` 环境床 `4–6 dB`（平滑恢复 `0.35 s`）。

### 三、对拍、总线交付与编码红线

- **对拍**：`gpu_python tools_root/hfz45/beat.py <工程> <ver> <曲名> <原件> [拍长秒]`（`clarity > 1.5` 才对拍）。
- **达芬奇总线与封装**：`dv_build.py` 置立体声轨仅做总线与交付；改声音 `ReplaceClip` 原地换轨（2 秒重渲不伤调色）；**macOS 封装 MP4 / `.m4a` 必用 `-c:a aac_at -b:a 320k`**（禁 FFmpeg 内置 `aac`，防帧 0 瞬态 `+2.2 dB` 削波过冲；进达芬奇主片一律吃 24-bit/48kHz 无损 WAV）。

## 做到什么算好

- 旁白去呼吸与句间 RMS 跳变达标；终版混音绑定冻结 `edl_sha256` 且 **G10 = PASS**；`G-vid-loudness-lufs` 实测响度合标且真峰值 `≤ -1.5 dBTP`；5 轨相加等于成片，戏眼打透不削平；分段 `.m4a` 100% 原生直听无电音底噪/抢词/错拍（纯文本模型降级标待听），直听与测量双证齐全。

## 为什么成立

脚本预混 + `ReplaceClip` 原地换轨兼顾可复现与极速返工；硬锁句间 RMS 稳态与微闪避彻底消除旧 LRA 机械推增益导致的音量过山车。

## 什么现象说明它可能错了

- 听感忽大忽小：查是否误加分段增益凑 LRA；配乐盖词或戏眼闷：查 BGM 微闪避与 `bg` 闪避窗口；音画错帧：查 `edl_sha256` 是否用了旧混音。

## 来源与继承

- 挂在 `shu-sound-design` 等声音术卡下，引用 `qi-asset-library`、`qi-timeline-assembly`、`qi-qa`。
- v10（`dao 0.2.1`）：挂接 `G-vid-loudness-lufs` 硬门禁与 `roles: [声音]`，压至 `< 8.5 KB`；v11（`DAO-069`）：补齐分段 `.m4a` 原生直听+客观门禁双证。
