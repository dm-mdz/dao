---
id: qi-voice
layer: 器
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
version: 9
derived_from: qi-voice v8；v9 清理旧引擎与低采样率对比残留，收口为纯参数化 48 kHz 本地 TTS 契约
---
# qi-voice 配音与装配（通用本地 TTS / 音色克隆契约）

## 原则

1. **一期只用一台配音服务器、一套绑定（画音严格隔离）**：中文原声配音与音色克隆一律走独立本地 TTS 链路（不与视频生成模型混产）；服务地址（`services.tts`，主机、端口与脚本入口参数化传入，只写本机私配 `qi/private/config/<电脑名>.json`）、模型与微调/LoRA 权重（由频道私有包指定）、参考音频 SHA256 与推理参数，首批生成前写进 `production/voice_binding.json`，补录重做一律沿用。
2. **短句双锁、声学稳态与统一倍率**：按标点自然切 **`14–38` 字短句**，以 **`ref_continuation` 双锁**（音色/节奏参考与精确 `prompt_text`）配基线（如 `cfg_value=2.0`、`inference_timesteps=15`、`normalize=false`、`denoise=false`、`retry_badcase=true`，按绑定参数）生成后按气口（逗 `0.12s`/分冒破折 `0.14s`/句 `0.23s`/问 `0.25s`）拼回；全片统一基准倍率（`keep_gap` 护气口）；**压缩前原位去呼吸（全气口 ≤ `-55 dBFS`、独立 FunASR 0 吞字），硬锁句间相邻 RMS 跳变 ≤ `1.5 dB`（`p05–p95 ≤ 2.2 dB`），禁为凑 `LRA ≥ 3.0 LU` 人为 `±3 dB` 分段硬推**；分段直听必查**句首/句尾气口 TTS 偶发幻觉废字（多余虚词）**，命中即以短窗余弦淡出静音原位清除或重配。
3. **重软件独占与状态可恢复**：启本地配音服务前必核 `pgrep = 0`（镜头库已 release、无 AE/Resolve/重 FFmpeg 补帧）；同配置串行提交，先写 `.job.json` 再请求，响应不明不盲目重交；批次结束核对全部调用者空闲后按需停服务落账。

## 执行清单

1. 跑 `make_annotated.py` 出读音标注稿与 `tts_lines.json`，按配置核对本地 TTS 服务健康、模型/权重与参考音频 SHA256 并锁 `voice_binding.json`
2. 核重软件独占（`pgrep = 0`）后调用配置指定的参数化 `<tts_gen_script>` 按段生成 48 kHz 原音（先写 `.job.json`，状态不明禁盲目重交）
3. 配齐 `tempo`/`keep_gap`/`group_end`/`gap` 跑 `narr.py` 装配 `narration_<ver>.wav` 与 `narr_timing_<ver>.json`
4. 核对 `END` 等于旁白时长、压缩前原位去呼吸（全气口 `≤ -55 dBFS`/FunASR 0 吞字）、句间 RMS 跳变 `≤ 1.5 dB`（`p05–p95 ≤ 2.2 dB`）与响度达标（−16 LUFS / TP `≤ −1.5 dBTP`）
5. 跑 `qi-listening-proxy` 分段直听（重点查读音及句首/句尾气口 TTS 偶发幻觉废字，命中以短窗余弦淡出静音原位清除或重配）并记选用遍号，收尾确认全调用者空闲后记资源状态

## AI 做不到的

必须换服务器或换声音时决定是否整片重配、审定风格倍率与最终听感是否自然（绑定一致不等于听感过关）、以及用户原声录音的保留与替换，必须由用户本人拍板。

## 做法

### 一、主流程与工具链（`make_annotated.py` → `<tts_gen_script>` → `narr.py` → 读音检查）

| 步 | 工具 | 输入 | 输出 | 环境 |
| --- | --- | --- | --- | --- |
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
- **语速与停顿硬规矩**（倍率具体取值见对应栏目私有风格版本势卡「声音」节）：
  1. 按段落生成，不按句拆开；不逐句凑语速；
  2. 全片按风格基准在 `tempo` 逐段写同一总倍率（仅开头钩子按需单独写），不再每期重出原速让用户反复听；
  3. `keep_gap` 列全段以防旧默认压扁段内停顿，段间停顿按编导脚本写 `group_end` / `gap`；配置漏写这两项会回退旧默认，故每期必须写全。
- **`narr.py` 处理链与声学黄金配方**：① 去首尾静音（−48 dB，前留 0.06 s / 后留 0.12 s，8 ms 淡入淡出）→ ② **压缩前原位去呼吸**（全气口压至 `≤ −55 dBFS`，并经独立 FunASR 复核 `0` 吞字）→ ③ 段内空隙保护（`keep_gap`）+ `atempo` 保音高微调 → ④ 按 `group_end`/`gap` 拼接（片尾多留 1.5 s）→ ⑤ 人声处理链 + 0.45 s 轻混响（湿声约低 17 dB）→ ⑥ 稳态响度控制至 `−16 LUFS / TP ≤ −1.5 dBTP`（48 kHz / 24 bit），**硬锁句间相邻 RMS 跳变 ≤ `1.5 dB`（`p05–p95 ≤ 2.2 dB`），严禁为凑 `LRA ≥ 3.0 LU` 人为加减 `±3 dB` 分段增益** → ⑦ 写 `narr_timing_<ver>.json`。

### 三、本地 TTS 服务规范、串行留证与批次收尾

- **主机路由与绑定冻结**：主力服务机与备机（Apple Silicon MPS 或本地 GPU，原生 48 kHz）的地址、端口、模型及 LoRA 权重仅放本机私配与私有频道包，并冻结进本期 `voice_binding.json`；严禁拆机混配或异常自动换音色。
- **安全上传与断点续收**：`<tts_gen_script>` 对参考音频核对 SHA256 一致才生成；每段每遍提交前写 `raw/<段>_<遍>.job.json`（`submitting → submitted / submit_unknown`），重跑优先续收已有 `event_id`，状态不明跳过并列出（显式 `--retry` 才重交），原输出存在拒绝覆盖。
- **读音投影、同音替写与气口幻觉清除**：生成前复核多音字，可读主稿与字幕不变，同音替字仅写入 `spoken`；ASR 转写一致不能单证读音正确。原生分段直听（`qi-listening-proxy`）须重点抽查**句首/句尾气口处 TTS 偶发幻觉单字（废字/多余虚词）**，命中即以短窗余弦淡出静音原位清除或重配。
- **批次收尾与显存独占**：启本地配音前确认 `pgrep = 0`（无 AE/Resolve/重 FFmpeg/补帧且镜头库已 `release`）；收尾核对**全部调用者**空闲再按需停服务（不放 `finally`、不逐句启停、密钥只放 `secrets_dir`），记录最终资源状态。
- **已知维护注意**：`narr.py` 临时文件走系统临时目录；`narr_core.py` 供 `pickredo.py` 复用，改 `narr.py` 同步核对它；本地引擎须原生输出 48 kHz（禁低采样率升频混用）。

## 做到什么算好

- 全期来自同一台本地 48 kHz TTS 服务与 `voice_binding.json`（音色频宽连贯）；`narr_timing` 的 `END` 对齐成音时长；全气口 `≤ -55 dBFS` 且 FunASR 0 吞字；句间 RMS 跳变 `≤ 1.5 dB`（`p05–p95 ≤ 2.2 dB`）；响度 −16 LUFS、TP `≤ −1.5 dBTP`；`keep_gap` 覆盖到位且资源状态已落账。

## 为什么成立

旁白是全片总时钟（剪辑表、字幕、图形均由 `words_<ver>.json` 推导），锁定单机绑定、48 kHz 稳态与显存独占才能杜绝整期返工；把引擎型号、LoRA 与端口抽离为参数契约，公卡即可跨机器跨频道复用。

## 什么现象说明它可能错了

- 某段过赶/过拖回原音重生成（禁逐句硬调速）；段间音色频宽跳变核查是否混机或权重/参考指纹漂移；显存卡死查重软件独占前置检查。

## 来源与继承

- 挂 `shu-narration` 下，引用 `qi-listening-proxy`、`qi-voice-edit`；v5–v7 固化 48 kHz 黄金配方、`pgrep=0` 独占与参数化契约；v8 补句界气口幻觉废字直听清除；v9 清理旧引擎与低采样率对比残留，收口纯参数化 48 kHz 契约。
