---
id: qi-voice
layer: 器
mode: 固定
title: 配音与装配：读音标注稿 → 独立本地 TTS/音色克隆（48 kHz）生成 → 旁白装配成一条带时间的 narration
parent: [shu-narration]
uses: [qi-listening-proxy, qi-voice-edit]
roles: [声音]
use_when: 文案锁稿、读音定稿后，要走独立音频链路生成 TTS/音色克隆旁白、补录某几段、或重新装配旁白时
not_when: 用户本人录音、已验收的录音（不换声音）；只改字幕不改声音时；用视频生成模型替代主旁白原声
problem_types: ["配音生成", "声音绑定漂移", "显卡抢占", "旁白停顿", "旁白时间轴"]
preconditions:
  - 文案已锁稿，读音规则表已定
  - 本期本地 TTS/音色克隆服务与声音绑定已定（具体引擎、模型/LoRA 权重与端口读本机私有配置与私有频道包），写进 voice_binding.json
  - 配音服务健康检查通过，模型/权重与参考音频指纹核对一致
  - 显卡/统一内存空出：镜头库已 release、不跑补帧、AE 已关
lifecycle: 在用
version: 13
---
# qi-voice 配音与装配（通用本地 TTS / 音色克隆契约）

## 原则

1. **一期只用一台配音服务器、一套绑定（画音严格隔离）**：中文原声配音与音色克隆一律走独立本地 TTS 链路（不与视频生成模型混产）；服务地址（`services.tts`，主机、端口与脚本入口参数化传入，只写本机私配 `qi/private/config/<电脑名>.json`）、模型与微调/LoRA 权重（由频道私有包指定）、参考音频 SHA256 与推理参数，首批生成前写进 `production/voice_binding.json`，补录重做一律沿用。
2. **频道配方外置与样音三规（V1–V3）**：推理模式、分句长度带、参考音频 SHA、基准倍率与人声后处理链**唯一读取频道/风格私有包并冻结进 `voice_binding.json`**，公卡严禁写死具体模式、分句字数或倍率。
   - **V1 样音必挂后处理链与金样对标**：批量合成前须先跑 2–3 段高情绪样音（开头钩子 + 冲突峰值），**必先套目标风格完整人声后处理链（EQ + 压缩 + 轻混响 + 交付响度）**，并与最新过审金样同响度 A/B 直听核 5 轴（意群断句、读音、冲突/动作重音、口语自然流、跨段情绪语速一致），**严禁拿未加链干声送审**；
   - **V2 样音连败 2 次立停**：首次样音不合则改断句/参数复试；**连续 2 次样音自然度或情绪失败立即停工**，标语音路线不匹配并上报统筹/用户给 `A/B/C` 方案，禁带疑音硬冲全片；
   - **V3 情绪意群与模型分句分布带优先**：语义气口与冲突重音优先于机械等长切分，且**单次推理分句长度须严守微调模型后训练分句长度分布带内（严禁超分布长句外推致塌速/失真）**；长句仅于自然意群界（`；/——/。`）切分，禁机械碎切或绑平铺科普续写句压扁情绪；**强制逐句纯说话语速稳态门禁**（偏离本集基准中位数超私有风格包阈值即自动重抽 `≤3` 次，仍超界立停上报）。
3. **48 kHz 声学稳态与气口清理**：统一 48 kHz / 24 bit 输出；**压缩前原位去呼吸（全气口 `≤ -55 dBFS`、独立 FunASR 0 吞字），硬锁句间相邻 RMS 跳变 `≤ 1.5 dB`（`p05–p95 ≤ 2.2 dB`），禁为凑 `LRA ≥ 3.0 LU` 人为 `±3 dB` 分段硬推**；分段直听必查**句首/句尾气口 TTS 偶发幻觉废字**，命中即以短窗余弦淡出静音原位清除或重配。
4. **重软件独占与状态可恢复（`DAO-179`）**：启本地 TTS 服务前必先按跨项目非 Git 运行时租借表（`$DAO_DEVICE_LEASE_FILE` / `device_leases.json`，15m TTL 独占槽，详 `shi-team`）抢锁并叠加 `pgrep = 0` 物理复核（镜头库已 release、无 AE/Resolve/重 FFmpeg 补帧）；同配置串行提交，先写 `.job.json` 再请求，响应不明不盲目重交；批次结束核对全部调用者空闲后释放租借锁并按需停服务落账。

## 执行清单

1. 跑 `make_annotated.py` 出读音标注稿与 `tts_lines.json`（含非中文缩写/专名语音投影），按私有频道/风格包核对本地 TTS 服务、模型/权重与参考音频 SHA256 并锁 `voice_binding.json`
2. 核跨项目非 Git `device_leases.json`（15m TTL 独占槽）+ `pgrep = 0` 双核后先跑 2–3 段高情绪样音并套完整风格后处理链与过审金样同响度 A/B 直听（禁干声送审；连败 2 次立停上报），过关再批量调用 `<tts_gen_script>` 生成 48 kHz 原音（先写 `.job.json`，分句须落入微调模型后训练分布带并过逐句纯说话语速稳态门禁、超界自动重抽 `≤3` 次，状态不明禁盲目重交）
3. 按定稿分段装配 48 kHz WAV 与逐字时间轴 JSON（配齐 `tempo`/`keep_gap`/`group_end`/`gap`，Track 1 `narr.py` 命令与字段见做法·二），确认首批高情绪样音已过完整后处理链对标金样
4. 核对 `END` 等于旁白时长、压缩前原位去呼吸（全气口 `≤ -55 dBFS`/FunASR 0 吞字）、句间 RMS 跳变 `≤ 1.5 dB`（`p05–p95 ≤ 2.2 dB`）与 S5 旁白分轨响度达标（`−16 LUFS` / TP `≤ −1.5 dBTP`；S7 整片混音响度见 `qi-audio-mix` 与风格包）
5. 跑 `qi-listening-proxy` 分段直听（重点查读音及句首/句尾气口 TTS 偶发幻觉废字，命中以短窗余弦淡出静音原位清除或重配）并记选用遍号，收尾确认全调用者空闲后记资源状态

## AI 做不到的

必须换服务器或换声音时决定是否整片重配、审定风格倍率与最终听感是否自然（绑定一致不等于听感过关）、以及用户原声录音的保留与替换，必须由用户本人拍板。

## 做法

### 一、主流程与工具链（`make_annotated.py` → `<tts_gen_script>` → `narr.py` → 读音检查）

|步|工具|输入|输出|环境|
|---|---|---|---|---|
| 1 读音标注稿 | `make_annotated.py`（见本机工具目录） | `drafts/文案.md`（行首 `P01 ` 段号）、`drafts/读音/读音规则.json`（`p`/`word`/`char`/`spoken`） | `drafts/读音/文案_供应端标注稿.md`（`〔字｜拼音〕`）、`tts_lines.json`、`读音规则_展开.json` | 跨平台 Python 3 |
| 2 生成（48 kHz） | 参数化 `<tts_gen_script>`（对应 `${RUNTIME_ROOT}/<tts>-local/` 本机 48 kHz 本地 TTS 脚本；声音绑定见 `channel_assets/<频道>/声音/`，服务地址与端口读本机配置） | `tts_lines.json` 的 `spoken`、本期 `voice_binding.json` | `raw/<段>_<遍>.wav`（48 kHz，遍号 `a/b/c…`）+ 每条 JSON 日志 | 跨平台 Python 3，连本机或配置指定的 TTS 服务 |
| 3 装配 | `narr.py`（见本机工具目录） | 配置 JSON（字段见下） | `narration_<ver>.wav`（48 kHz / 24 bit）、`narr_timing_<ver>.json` | `gpu_python`（numpy、ffmpeg） |
| 4 逐字对齐与读音检查 | 见 [qi-listening-proxy](qi-listening-proxy.md) | `narration_<ver>.wav` + 标注稿 | `words_<ver>.json`（下游剪辑表、字幕、图形时钟源） | `pron_python` + 全模态直听 |

命令样例（路径与端口均由配置/参数注入，不写死）：

```bash
python3 <tools_dir>/make_annotated.py <projects_root 下本期工程>
python3 <tts_gen_script> --endpoint <services.tts> --binding <voice_binding.json> <工程>/drafts/读音/tts_lines.json <raw 目录> a [P03,P07]
gpu_python <tools_dir>/narr.py <工程>/review/v1/narr_cfg_v1.json
```

### 二、`narr.py` 配置字段、语速停顿与音频处理链

- **必填字段**：`raw_dir`、`out_dir`、`ver`、`ids[]`（段顺序）、`take{段:遍}`（默认 `a`）、`group_end{段:秒}`、`gap{段:秒}`、`default_gap`（`0.5`）、`lead`（片头 `0.4 s`）、`slow[]`、`host[]`、`keep_gap[]`、`tempo{段:倍数}`。
- **语速与停顿硬规矩**（合成模式、分句带与倍率唯一以目标频道/风格私有包和 `voice_binding.json` 为准）：
  1. 严守情绪与意群连贯及微调模型后训练分句长度分布带（禁超分布长句外推、禁机械碎切压扁情绪），不逐句硬凑语速；长句仅在自然意群界切分，并通过逐句纯说话语速稳态门禁（越界自动重抽 `≤3` 次，仍超界立停上报）；
  2. 全片按风格基准在 `tempo` 逐段写同一总倍率（仅开头钩子按需单独写），不再每期重出原速让用户反复听；
  3. `keep_gap` 列全段以防旧默认压扁段内停顿，段间停顿按编导脚本写 `group_end` / `gap`；配置漏写这两项会回退旧默认，故每期必须写全。
- **`narr.py` 处理链与声学黄金配方**：① 去首尾静音（−48 dB，前留 0.06 s / 后留 0.12 s，8 ms 淡入淡出）→ ② **压缩前原位去呼吸**（全气口压至 `≤ −55 dBFS`，并经独立 FunASR 复核 `0` 吞字）→ ③ 段内空隙保护（`keep_gap`）+ `atempo` 保音高微调（**`atempo` 仅用于风格包统一倍率，明令禁止逐句自适应 `atempo` 拉扯凑语速；异常句仅走种子重抽 `≤3` 次**）→ ④ 按 `group_end`/`gap` 拼接（片尾多留 1.5 s）→ ⑤ 套目标风格人声后处理链 + 轻混响。
- **分轨响度与 RMS 稳态**：⑥ **S5 旁白分轨**稳态响度控制至 `−16 LUFS / TP ≤ −1.5 dBTP`（48 kHz / 24 bit；S7 整片混音终版响度由 `qi-audio-mix` 按默认 `-14 LUFS` 或私有风格包覆写统一，两者分层不冲突），**硬锁句间相邻 RMS 跳变 `≤ 1.5 dB`（`p05–p95 ≤ 2.2 dB`），禁为凑 `LRA ≥ 3.0 LU` 人为加减 `±3 dB` 分段增益** → ⑦ 写 `narr_timing_<ver>.json`。

### 三、本地 TTS 服务规范、串行留证与批次收尾

- **主机路由与绑定冻结**：主力服务机与备机（Apple Silicon MPS 或本地 GPU，原生 48 kHz）的地址、端口、模型及 LoRA 权重仅放本机私配与私有频道包，并冻结进本期 `voice_binding.json`；严禁拆机混配或异常自动换音色。
- **安全上传与断点续收**：`<tts_gen_script>` 对参考音频核对 SHA256 一致才生成；每段每遍提交前写 `raw/<段>_<遍>.job.json`（`submitting → submitted / submit_unknown`），重跑优先续收已有 `event_id`，状态不明跳过并列出（显式 `--retry` 才重交），原输出存在拒绝覆盖。
- **读音投影、非中文缩写转写与气口幻觉清除**：生成前复核多音字及英文缩写/外文专名（仅在 `spoken` 写入中文近音或规范读法，可读主稿与字幕保持原样不变）；ASR 转写一致不能单证读音正确。原生分段直听（`qi-listening-proxy`）须重点抽查**句首/句尾气口处 TTS 偶发幻觉单字（废字/多余虚词）**，命中即以短窗余弦淡出静音原位清除或重配。
- **批次收尾与显存独占**：启本地配音前确认跨项目非 Git `device_leases.json`（15m TTL 独占槽）已获锁且 `pgrep = 0`（无 AE/Resolve/重 FFmpeg/补帧且镜头库已 `release`）；收尾核对**全部调用者**空闲后释放租借锁并按需停服务（不放 `finally`、不逐句启停、密钥只放 `secrets_dir`），记录最终资源状态。
- **已知维护注意**：`narr.py` 临时文件走系统临时目录；`narr_core.py` 供 `pickredo.py` 复用，改 `narr.py` 同步核对它；本地引擎须原生输出 48 kHz（禁低采样率升频混用）。

## 做到什么算好

- 全期来自同一台本地 48 kHz TTS 服务与 `voice_binding.json`（音色频宽连贯）；`narr_timing` 的 `END` 对齐成音时长；全气口 `≤ -55 dBFS` 且 FunASR 0 吞字；句间 RMS 跳变 `≤ 1.5 dB`（`p05–p95 ≤ 2.2 dB`）；响度 −16 LUFS、TP `≤ −1.5 dBTP`；`keep_gap` 覆盖到位且资源状态已落账。

## 为什么成立

旁白是全片总时钟（剪辑表、字幕、图形均由 `words_<ver>.json` 推导），锁定单机绑定、48 kHz 稳态与显存独占才能杜绝整期返工；把引擎型号、LoRA 与端口抽离为参数契约，公卡即可跨机器跨频道复用。

## 什么现象说明它可能错了

- 某段过赶/过拖回原音重生成（禁逐句硬调速）；段间音色频宽跳变核查是否混机或权重/参考指纹漂移；显存卡死查重软件独占前置检查。

## 来源与继承

- 挂 `shu-narration` 下，引用 `qi-listening-proxy`、`qi-voice-edit`；v5–v12 固化 48 kHz 黄金配方、`pgrep=0`、参数化契约、V1–V3 样音链与气口幻觉清除；v13（`DAO-179`）澄清 `atempo` 仅限风格包统一倍率并禁逐句自适应拉扯（异常句仅走种子重抽 `≤3` 次），补充跨项目非 Git `device_leases.json`（15m TTL）+ `pgrep=0` 双核指针。
