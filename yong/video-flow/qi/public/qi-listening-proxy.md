---
id: qi-listening-proxy
layer: 器
mode: 固定
title: 读音检查与听检代理：原生直听为主，ASR、拼音与声学手段作为精确辅助门禁与纯文本模型降级代理
parent: [shu-pronunciation-erhua]
uses: [qi-qa, qi-voice-edit, fa-pronunciation-review]
roles: [声音]
use_when: 旁白生成后查错字、漏字、多音字、古名读音、错误儿化、声调与电音底噪；返工候选客观比较；决定疑点由 AI 定还是交用户时
not_when: 最终情绪与音效审美拍板（随整片交用户）
problem_types: ["儿化误读", "多音字", "漏读", "声调", "读音疑点交用户"]
preconditions: 
  - 旁白已生成：narration_<ver>.wav、narr_timing_<ver>.json 就绪
  - 原稿 drafts/读音/tts_lines.json 就绪
  - 具备分段 .m4a 原生直听能力，且读音环境 pron_python 可用（FunASR、parselmouth）
  - 交用户的条数上限已按 fa-pronunciation-review 定
lifecycle: 在用
version: 4
derived_from: qi-listening-proxy v3；v4 补 mode: 固定、将 S3 script_reading.py 归入做法阶段表消除 high_na，并补读工具 >5MB 原片 MP4 禁直读防内置盘临时缓存膨胀硬规
---
# qi-listening-proxy 读音检查与听检代理

## 执行清单

1. 按当前阶段执行做法阶段表（S3 写稿走 `script_reading.py` + `--verify-table --strict`；S5/S7 听检将音轨转 `≤1.5 MB` `64k` `.m4a` 按 `1.5–2` 分钟切段落 `${LOCAL_WORK_ROOT}` 100% 原生直听，严禁对 `>5 MB` 原片 `.mp4` 直接调视觉读工具）
2. S5/S7 听检跑 `asr.py` 出逐字时间与 `check_<ver>.json`（插值字不当精确锚点，卡在上面先直听核对；返工候选按做法用 `pickredo.py` 比较）
3. 每类疑点用「原生直听 + 客观手段」（或纯文本降级用两种独立客观手段）交叉验证，均判没问题才由 AI 定
4. 每条疑点写清结论（改了 / 误报及手段 / 交用户）并在证据记录记本期命中率

## 做法

**原则**：优先以全模态原生直听为主，叠加独立客观手段作精确硬门禁（无原生听看能力的纯文本模型降级为两种独立客观手段交叉），都判“没问题”才由 AI 定；一种手段漏判过，就降分并补一种手段。交给用户的条数和时机见 [fa-pronunciation-review](../../fa/public/fa-pronunciation-review.md)。转写结果和原稿相同，不能单独当读音正确的证据。

**手段与选型**（按实测命中率持续校准）

| 手段 | 入口 | 什么时候选它 |
| --- | --- | --- |
| **全模态原生直听**（轻量 `.m4a` 每 `1.5–2` 分钟切段 100% 听完） | 全模态模型直听（首选） | 查人声质感、电音底噪、多音字与古名读音、语气节奏、BGM 抢词、音效对拍；纯文本模型无此能力时降级走下方代理 |
| qa 测量（接缝、电平、响度、静音） | 自建（现用） | 可测量硬底线，作精确辅助门禁直接定 |
| 会写出“儿”的中文转写（FunASR paraformer-zh），逐句对原稿 | 脚本（现用） | 错字、漏字、儿化的第一种客观手段 |
| 声学：目标字韵尾 F3 是否明显下降（Praat / parselmouth） | 脚本（现用） | 儿化的第二种客观手段。门槛：F3 相对下降 ≥22% 且字尾 F3 ≤2000 Hz。**介音 u 开头的字（对、睡、追）字头 F3 已低，相对下降看不出，会漏** |
| 同字比较：同一字多次出现时比韵母段 F3 低谷 | 脚本（候选，默认关） | 有准确逐字时间时打开；整轨转写字边界不准时误报多 |
| 原稿文本风险：数词 /“每”+ 可作量词的字（每对、一点…） | 脚本（现用） | 生成前看语义；不该儿化的，合成文本换同音字（对→队），字幕不变 |
| 拼音级比对：原稿按上下文取拼音，和转写拼音逐字比 | 脚本（现用） | 多音字的第二种客观手段 |
| Whisper 转写 | 脚本（现用） | 只作参考：常把儿化和口语规范掉，不能单独判通过 |
| 声调走向（F0 前 30% 对后 30%） | 脚本（现用） | 某几个字声调可疑时 |
| 用户终审听辨 | — | 只在直听与客观手段冲突、改两次仍不行、或最终审美拍板时 |

**脚本（hfz45，跨平台 Python 入口）**

| 脚本 | 做什么 | 命令 | 输出 |
|---|---|---|---|
| `asr.py` | 整条旁白按段转写（FunASR）→ ①逐字时间（原稿逐字对齐，对不上的插值）②读音检查 | `pron_python tools_root/hfz45/asr.py <工程>/review/v1 <ver> <工程>/drafts/读音/tts_lines.json`（重定向日志至 `review/v1/asr_<ver>.log`） | `words_<ver>.json`、`check_<ver>.json`（输入还要同目录的 `narration_<ver>.wav`、`narr_timing_<ver>.json`，见 qi-voice） |
| `hear.py` | 单个或几个 wav 转写，核对候选 | `pron_python tools_root/hfz45/hear.py a.wav b.wav` | 打印文本 |
| `tone_check.py` | 某几个字的声调走向（转写拿字时间 → Praat 基频，比字前 30% 和后 30% 的半音） | `pron_python tools_root/hfz45/tone_check.py <字> <wav…>` | 打印“前 / 后 / 降几半音” |
| `pickredo.py` | 返工候选比较 | 见 [qi-voice-edit](qi-voice-edit.md) | `pick.json` |

`check_<ver>.json` 的四类：**P** 拼音不同（按上下文取原稿拼音对转写字拼音，同音字不报；含漏读、多读）；**A** 转写多出原稿没有的“儿”；**A2** 原稿写了“儿”没听到；**C** 同字 F3 比较（风险字“对会头事门货点块边样玩活花味好空”，出现 ≥3 次时，字段后 60% 的 F3 低谷比该字中位数低 15% 以上且 <2100 Hz）。

**阶段路由表**

| 阶段 | 必做工序 |
| --- | --- |
| **S3 写稿定读音** | 用 `pron_python` 跑 `script_reading.py` 列读音候选，交审前跑 `--verify-table --strict` 过 6 项门禁 |
| **S5/S7 配音与成片听检** | 音轨切 `≤1.5 MB` `64k` `.m4a`（每 `1.5–2` 分钟）落 `${LOCAL_WORK_ROOT}` 100% 原生直听（纯文本降级标明）+ `asr.py` 客观交叉；返工走 `pickredo.py` |

**媒体直读体积硬红线**：严禁直接对 `>5 MB` 原始 `.mp4` 调用视觉/文件读工具（防止内置盘临时媒体缓存失控膨胀）；视频抽看一律改用 `${LOCAL_WORK_ROOT}` 下 `≤2–3 MB` 的 `360p/480p` 代理窗或 JPG 关键帧/联系表，听检一律用 `≤1.5 MB` `64k` `.m4a` 分段。

**引擎工具（engine_root/tools/qa）**
- `script_reading.py`（需 `pron_python` 的 `pypinyin`；缺失默认 `exit 2` 防静默漏查，离线表校验可显式 `--no-pypinyin`）：
  `script_reading.py --script 稿.md [--verify-table 读音表.md] [--table-section 正则] [--prev-json 上版.json | --expect-script-sha 指纹] [--allow-latin 词表] [--fail-on all|...] [--strict] [--md 报告.md] [--json 报告.json]`
  覆盖写稿候选扫描（含同稿双读提升与高危多音构式）+ 6 项确定性门禁（`GHOST_TERM`/`WRONG_PARAGRAPH`/`MISSING_PARAGRAPH`/`UNCOVERED_MULTI_READING`/`NON_ZH_TTS_LEAK`/`STALE_SCRIPT_HASH`，违规 `exit 1`）。
- `pronunciation_check.py --script 稿.txt --audio 旁白.wav`（用 `pron_python`）：FunASR 逐字转写对原稿、按上下文比拼音；儿化用转写多出的“儿”加 F3 声学；文本风险组合；读音候选再用 Whisper 第二次转写交叉。首次约 2 分钟（含下载模型 1.1 GB），之后约 40 秒 / 15 秒旁白。

**已知坑**
- 长文本一次对齐会漂移：`pronunciation_check.py` 跑 6 分钟整条旁白时 9 条“多读”全是误报。待改：按段或 60 s 窗分块。`asr.py` 已经按段切再转写，没有这个问题。
- faster-whisper 直接传文件路径时 `av.open` 不认 `metadata_errors` 参数，先用 soundfile 读成数组。
- `asr.py` 的逐字时间对不上的字是**插值**出来的；2026-10-28 起每段插值字的序号写进 `review/v1/words_<ver>_interp.json`，这些字不当精确锚点（关键词、切点、图形动作卡在上面时先直听核对）。
- 006/007：疑点一条没交用户，007 的 7:13 读错进了成片。这是执行问题，不是工具问题。
- 路径（2026-10-27 起）：统一由跨平台 `pron_python` 直接运行 `asr.py` 并落盘日志，不再依赖平台专属脚本；其他脚本只用工程内目录（`review/v1/`、`drafts/读音/`）。儿化、děi/dé 的测量用 `f3scan.py`、`f2scan2.py`、`f2file.py`；带时间的转写 `asr_ts.py`；配音读不对时换一个音节用 `syl_swap.py`。

**每期命中率**：在下面证据记录记一行（交给用户几条、用户确认几条、AI 判过但用户听出几条）。AI 判过、用户却听出问题的记 `−`，写明是哪种手段漏的。

## 做到什么算好

- 每条疑点都有结论：改了 / 误报（写所用手段）/ 交用户。
- 交给用户的条数不超过 fa-pronunciation-review 定的上限，且用户确认有问题的占多数。
- 成片里没有用户听出、而直听与客观工具都没报的错误读音。

## 为什么成立

全模态原生直听能捕捉多音字、古名读音、电音底噪与语气异常，而单一转写会把儿化“规范掉”、单一声学门槛会漏 u 介音字；以原生直听叠独立客观门禁交叉（纯文本模型降级走双客观代理），才能既少交给用户、又少漏判。

## 什么现象说明它可能错了

- 交给用户的疑点大多是误报：门槛太松（002 早期交了约 30 条）。
- 用户又听出直听与工具都没报的错读：直听漏段或某种手段失效，按“降分 + 补一种手段”处理。

## 来源与继承

- 2.0 `qi/public/tool-cards/listening-proxy.md`（v3）：继承手段表、门槛数字、u 介音漏判、同字比较默认关、文本风险与同音字替换、Whisper 只作参考、用户终审条件与命中率表；合并 `engine/tools/qa` 与 hfz45 `asr.py`/`hear.py`/`tone_check.py`。
- v2（DAO-067）：升级全模态分段 `.m4a` 原生直听为主、客观门禁作辅助与纯文本模型降级代理，切跨平台 Python 入口。

## 原则

优先全模态分段 `.m4a` 原生直听并叠加独立客观手段交叉（纯文本模型降级用两种客观手段），都判“没问题”才由 AI 定；一种手段漏判过就降分并补一种手段；转写结果和原稿相同，不能单独当读音正确的证据；严禁对 `>5 MB` 原始 `.mp4` 直接调视觉读工具，一律使用 `${LOCAL_WORK_ROOT}` 下轻量代理窗/JPG 联系表与 `≤1.5 MB` `64k` `.m4a` 分段。

## AI 做不到的

最终读音终裁与情绪语气审美归用户：直听与客观手段冲突、改两次仍不行、或涉及主观审美分歧时交用户拍板（纯文本模型无原生听看能力时降级走客观双手段代理）。
