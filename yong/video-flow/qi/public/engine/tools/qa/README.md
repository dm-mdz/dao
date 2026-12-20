---
id: qi-qa
layer: 器
title: qa：直接测量成片
version: 1
status: 可用
checked: 2026-10-11
supports: [shu-quality-floor]
use_when: 送审前、局部修改后测量实际导出的音视频时
---
# qa：直接测量成片

这些工具读**实际导出的音频/视频**，给出可复现的测量结果和带时间点的候选问题。它们回答“片子里实际发生了什么”，不检查记录文件是否填全，也不代替人的听感和审美判断。质量底线的数值与用法见 [质量底线](../../../../../shu/public/shu-quality-floor.md)。

| 工具 | 测什么 | 典型发现 |
|---|---|---|
| `audio_seams.py 旁白.wav` | 旁白接缝：被静音夹住的短残片、直接掉进静音的硬切、句内极短断音 | “3:20.4 有 80ms、-26dB 的孤立残片” |
| `video_motion.py 成片.mp4` | 画面实际运动：连续静止段、剪切、镜头内突跳 | “5:22–5:35 连续 12 秒几乎不动” |
| `video_cadence.py 成片.mp4 --expect-fps 30` | 帧率与重复帧：声明帧率、可变帧率、运动中的重复帧比例 | “25% 运动帧重复，24→30 转换” |
| `review_package.py review/ [--review-project 工程.json]` | 送审包：只有画面 + 三条分轨、时长一致、分轨不静音；离线审片工程里没有静音片段和包外旧音频（兼容旧别名 `--cutbuddy-project`） | “music.wav 来自 audio/r7/，是旧版本” |
| `mix_levels.py --narration 旁白 --music 配乐 --sfx 音效 --mix 成片 [--sfx-plan 音效清单.json]` | 配乐压在旁白下多少、配乐全片起伏、每个音效相对**附近讲话**的电平（点状量 10 ms 峰值，铺底量 RMS，分开报）、点状音效之间多长时间没有音效、0.5 秒内叠在一起的设计声（需清单）、讲话时高过旁白的音效、整体响度/真峰值。测量口径 v2：相隔不到 150 ms 的碎片算一个声音；给了清单（`[{"t": 秒, "kind": "point"或"bed", "end": 可选, "name": 可选}]`）就逐条量，没给就按时长粗分并在铺底上找起音 | “9/65 个点状音效比附近讲话低 18 dB 以上：用耳朵确认”“0:23.0 有 5 个设计声在 0.5 秒内” |
| `continuity.py --video 成片 [--mix 成片] [--pairs-sheet 切点对照.jpg]` | 切点衔接：每刀前后亮度/颜色跳变、亮区移动、0.4–1.5 秒短镜头；`--pairs-sheet` 出切点对照图（前一镜末帧和后一镜首帧并排，圈出亮区中心），用眼睛逐刀查焦点接力，圈只标亮区、不等于人脸或主体；声音床：停顿处整片最安静十分之一与 60–400Hz 低频相对讲话的电平、整片掉空的位置 | “33% 的切点亮度大跳”“停顿掉到讲话下 20dB” |
| `frame_sheets.py grid / crop / cuts`（需 Pillow；候选，2026-11-03） | **逐帧拼图**（grid）：给定时间段/帧段/剪辑表镜号/一类镜头（`--kind gfx`），每帧一格铺开，不做相似帧去重，`--rows --cols --cell` 设每张几行几列、格子多宽；帧号、时间、相对前帧的变化写在格上，单帧突变和不在切点上的突跳框红（只是提示）。**原尺寸裁图**（crop）：按帧号出原尺寸整帧或 `--box x,y,w,h` 裁图（`--zoom` 放大），几帧同一框时另拼一条。**切点首尾帧对照**（cuts）：按剪辑表 `edl_<ver>.json` 每刀一行“前镜末 3 帧 + 后镜首 3 帧”（`--before/--after` 可改），带帧号、时间、镜头名，批量出图，每刀给提示：暗、空、虚、由虚到实、后镜比前镜虚得多、前镜没停稳就切、亮度跳 ΔL≥45、最大变化不在切点 | “cage f4259 跳：老鼠一帧整只出现”“#027 后镜开头比前镜虚得多（S91 对 S536）” |
| `script_reading.py --script 稿.md [--verify-table 表.md] [--table-section 正则] [--prev-json 上版.json \| --expect-script-sha 指纹] [--allow-latin 词] [--fail-on all\|...] [--strict] [--no-pypinyin] [--md 报告.md] [--json 报告.json]`（需 `pron_python` / `pypinyin`，缺失 `exit 2`） | 写稿读音候选（多音字、同稿双读提升、高危构式、儿化风险、文言引句、稿件指纹）+ 6 项机械门禁（`GHOST_TERM`/`WRONG_PARAGRAPH`/`MISSING_PARAGRAPH`/`UNCOVERED_MULTI_READING`/`NON_ZH_TTS_LEAK`/`STALE_SCRIPT_HASH`，违规 `exit 1`） | “`[GHOST_TERM]` 就会 0 命中；`[UNCOVERED_MULTI_READING]` 救不了(liao3)/得见未入表；`[NON_ZH_TTS_LEAK]` 裸写 NASA” |
| `pronunciation_check.py --script 稿.txt --audio 旁白.wav`（用 runtime 的 pron 环境运行） | 读音与儿化：FunASR 逐字转写对原稿、按上下文比拼音；儿化用转写多出的“儿”加 F3 声学；原稿里“每对、一点”这类组合列为儿化风险（生成前看语义）；读音候选再用 Whisper 第二次转写交叉核对 | “4.05 漏读‘假’——误报（Whisper 听到的是原稿）” |

共同约定：

- 依赖 `ffmpeg/ffprobe`；有 numpy 时更快，没有也能运行。
- `--json 文件` 保存完整报告；`--fail-on` 让脚本在发现问题时退出码为 1，可接入交付前检查。
- 所有阈值都写进报告。阈值是起点：某段录音或某种风格需要不同数值时，改参数并在制作记录里写明理由，不要改报告结果。
- 候选是“该去看的位置”。每条都要有处理结论（修了 / 是有意设计 / 误报及理由）；“有意的静止”“有意的停顿”应在编导脚本里事先写明。

测试（合成媒体，不含任何作品素材）：裸 `python3` 可跑无第三方依赖子集（`test_script_reading.py`、`test_dao069_contracts.py`、`test_qa_tools.py`、`test_continuity.py`），`pron_python` 跑 `test_script_reading.py` 全量含 `pypinyin` 集成用例，`python3 -m unittest discover -s tests -v` 在装齐依赖环境跑全套（含 `test_frame_sheets.py`）。

## 证据记录

| 日期 | 期次 | 信号 | 说明 |
|---|---|---|---|
| 2026-11-03 | 样片008 v1.3 | 测 | 新增 frame_sheets.py（候选）：cuts 108 刀 14 张图、44 s（Linux）；质检衔接专项判“接不上/亮度跳没桥”的 9 刀全部在提示里（共 30 刀有提示）；grid 对 cage 段 351 帧逐帧，f4259 老鼠一帧整只出现被框红（质检人工逐帧发现的 #6）；Windows（本机配置 Python 3 + ffmpeg 9）和 Linux（ffmpeg 4.4）出的提示一致 |
| 2026-10-24 | 样片005 v1.4 | 测 | mix_levels 测量口径 v2（提案 v2 第 2 项，试行）：旧口径报“58/122 个音效可能听不见、6 段无音效”，逐条核对后真正偏低的只有 3 处；新口径不给清单报 9 个点状偏低（都落在这 3 处），给清单报 9 个（另指出笑声、出鞘两处待听）。旧口径的问题：起音/尾音碎片单算、长铺底把点状音效并掉、参照全片中位数 |
| 2026-10-14 | 样片003 | 测 | 新增 continuity.py：画面衔接第 2 次、声音第 3 次被指出后按升级阶梯加的自动检查；R4→R5 亮度大跳 27%→5%、停顿底子 -20.2→-16.4dB |
