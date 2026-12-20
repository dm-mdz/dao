---
id: qi-voice-edit
layer: 器
title: 旁白精剪：返工段挑候选并压回原长，精剪证据门槛，接缝检查
parent: [shu-audio-fine-edit]
uses: [qi-listening-proxy, qi-voice, qi-qa]
roles: [声音]
use_when: 某几段读错要重做、在多遍候选里挑一遍、整理气口停顿和接缝、出可交付精剪旁白时
not_when: 纯主观情绪/语气审美终裁（先做分段 .m4a 原生直听自查，最终拍板归用户）；整片重配（回 qi-voice）
problem_types: ["读错返工", "候选挑选", "时间轴错位", "接缝咔嗒", "停顿切字"]
preconditions:
  - narr_timing、tts_lines、check_<ver>.json 与返工候选遍就绪
  - pron_python（FunASR）可用，关注.json 已写好（段、关注字、期望拼音）
lifecycle: 在用
version: 3
derived_from: qi-voice-edit v2；v3（DAO-069）升级全模态分段 .m4a 原生直听+客观测量双证，并修复 review/v1/ 路径控制字符
---
# qi-voice-edit 旁白精剪

## 原则

返工换段压回原长、不动全片时间轴；退出码 0 不等于验收，`accepted` 才能说完成；报“漏读”必逐条核，禁整批当误报关闭。

## 执行清单

1. 跑 `pickredo.py` 比候选并看 `pick.json`
2. 改 `narr` 配置 `take` 与 `tempo`，重跑 `narr.py`
3. 段内仅一句错用 `splice.py` 只换那一句
4. 换后量段长，核对字图形有无错位
5. 跑 `audio_seams.py --fail-on audible`
6. 核整片 `END` 与他段 `t0/t1` 不变（差 `≤1` 帧）
7. 漏读报告逐条核；输出旁白转轻量 `.m4a`（每 `1.5–2` 分钟切段）100% 原生直听复核接缝、气口与语气（纯文本模型降级走测量代理并标待人工听审），未解读音疑点 `≤ 5` 条附 1–2 秒试听样交用户，其余分歧进 S8「要你定的」

## AI 做不到的

最终情绪、语气审美与版本接受归用户：具备全模态能力须先完成分段 `.m4a`（`1.5–2` 分钟）100% 原生直听叠加 FunASR/F3/`audio_seams.py` 客观测量双证；纯文本模型降级走客观测量代理并标「待人工听审」（没听过禁写“已听过”）；门槛 `ready_for_listening` 须经用户确认才算 `accepted`。

## 做法

### 工具选择

| 工具 | 入口 | 什么时候选 |
| --- | --- | --- |
| 本库语音工具（`pickredo`/`narr`/精剪门槛/对齐） | 自建脚本（默认） | 常规返工与精剪 |
| PR 音频剪辑 | Higgsfield | 本库不支持的个别修补 |
| 达芬奇 Fairlight | 界面 | 一般不用 |

### 1. 返工段挑候选：`tools_root/hfz45/pickredo.py`

```bash
pron_python tools_root/hfz45/pickredo.py <工程> <ver> <候选目录> <关注.json>
```

- 读候选目录 `<段>_*.wav`（含原 `<段>_a.wav`）、`关注.json`（`{段: [[字串, 期望拼音或"", 查F3 1/0], …]}`）、`narr_timing_<ver>.json`、`tts_lines.json`、`check_<ver>.json`（同字 F3 中位数）。
- 按 `narr.py` 同去静音/封顶规则算 `tempo = 候选长 / 原段长`、FunASR 差异块、关注字听写、韵母段 F3 低谷（15 百分位）对全片中位数、多出“儿”数，写 `<候选目录>/pick.json`。
- 选定后改 `narr` 配置 `take{段:遍}`、`tempo{段:倍数}` 重跑 `narr.py`，**全片时间轴不变**（重做文本手段见 `qi-listening-proxy`）。

### 2. 段内只换一句：`tools_root/hfz45/splice.py`

```bash
pron_python tools_root/hfz45/splice.py <旧遍.wav> <新遍.wav> <输出.wav> <原稿整段> head|tail <分界短语> [free]
```

- `head` 换段首、`tail` 换段尾；FunASR（`paraformer-zh`）找分界短语末字，在“字尾 `−0.08 s` 至下字头 `+0.08 s`”最低能量处下刀、`10 ms` 交叉；按 `narr_core.py` 封顶停顿后 `atempo` 保音高对齐旧截长（加 `free` 不变速，仅本段及后续无对字图形时用）。输出 24 bit `<输出.wav>` 与 `<输出>.json`（变速比超 `0.9–1.1` 打印提示）。
- 换上后重跑 `narr.py` 复核转写/F3、量段长并查对字图形（注意输出为旧遍封顶长，可能差 0.1–0.2 s）；分界短语须两遍皆能转写且在明显停顿处；依赖 `narr_core.py` 与系统 `ffmpeg`；接缝跑 `audio_seams.py` 并分段 `.m4a` 原生直听复核自然度（纯文本模型降级标待人工听审），最终语气接受归用户。

### 3. 精剪证据门槛（引擎 AUDIO-FINE-EDIT-GATE v2）与证据落点

- 登记 `script/original/edited/source_asr/output_asr/edit_map` 及其 SHA256；每句 `decision`（`matched/variant/approved_omission/pending`），稿外入 `extras`，问题入 `issues`；`edit_map` 仅 `source/silence/room_tone`（`room_tone` 取同录音非语音区、增益 `≤0 dB`，切口记 `fade_in/out_samples` 与曲线）。
- 仅完成基础排查（`≥3` 条记录）的 `kind:hearing, severity:P2` 可标 `needs_listening`，P0/P1 禁直交人听；结论：`blocked`（rc=1）禁交、`ready_for_listening`（rc=0，`can_claim_complete:false`）待听、`accepted` 才算完；改哈希/假 pass/改名禁通过。
- `pronunciation-review.json` 绑 `script_sha256`、`audio_sha256`、`scan_complete:true`、`reviewer`、`sentences`（`sentence_id, checks:[{text, expected_reading, context_reason, handling}]`）；`correction_asset` 含 `input_audio_sha256/output_audio_sha256/expected_reading/context_reason/method`（仅 `phonetic_resynthesis/verified_alternate_take/manual_phoneme_edit`），拒只改字幕/旧音频换标/ASR 关闭错音。
- 三条命令（`engine_root/tools/voice/`，语音装视频同样受检）：
  - `python …/fine_edit_gate.py --record <本期>/audio-audit.json`
  - `python …/deliver.py --record … --output <新文件.wav>`
  - `python …/preflight.py --record … --audio <实际旁白.wav> [--subtitles <字幕列表.json>]`
- 气口排查证据（可并表）：衔接/候选清单、排查图与切点记录、新版对稿与继承记录。

### 4. 接缝检查、交接与已知坑

- **接缝检查**：`python engine_root/tools/qa/audio_seams.py <旁白.wav> --fail-on audible`。
- **交接主线**：`narration.wav`（`48 kHz / 24 bit`）+ 对齐映射；改稿先核对齐与时长再进达芬奇。
- **已知坑**：
  - **收紧停顿切字头**：禁用旧公式 `c0=a+(L−tgt)/2`；正确公式 **`c0=a+tgt/2`、`c1=b−tgt/2`**，仅在**底噪 `+8 dB` 以内**下刀且**离下字 `≥0.06 s`**（`narr.py` 从空隙正中切，自写脚本须守此式）。
  - 报“漏读”逐条核禁整批关；`pickredo.py` 写死工程内 `review/v1/` 路径并依赖同目录 `narr_core.py`。

## 做到什么算好

- 返工段换上后整片 `END` 与他段 `t0/t1` 差 `≤1` 帧；`audio_seams.py --fail-on audible` 退出 0；关注字转写正且 F3 不明显偏低；分段 `.m4a` 100% 原生直听（纯文本模型降级标待听）与客观测量双证齐全；用门槛时非 `blocked`；`splice` 记段长差并核对字图形。

## 为什么成立

压回原长保住下游时间轴，转写 + F3 声学双手段交叉挑候选比单一指标可靠，只读门槛杜绝假通过。

## 什么现象说明它可能错了

- 压回后听出变快/变慢：语速偏离 `0.95–1.05` 过多须重生成；门槛常年 `blocked` 无人填：与用户重定启用范围。

## 来源与继承

- 挂 `shu-audio-fine-edit` 下；承 2.0 `voice-edit`、`AUDIO-FINE-EDIT-GATE`、`TOOL-GAPS` 与 `pickredo.py`/`splice.py`；v2 精炼历史回放并排齐 8 段顺序；v3（`DAO-069`）升级全模态分段 `.m4a` 原生直听+测量双证并清除 `review/v1/` 路径控制字符。
