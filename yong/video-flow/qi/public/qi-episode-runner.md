---
id: qi-episode-runner
layer: 器
mode: 固定
title: 整链出片编排与音频快出：run_episode.py、开工自检、达芬奇守卫、出错分级与 audfast
parent: [shu-cutting]
uses: [qi-timeline-assembly, qi-audio-mix, qi-render-and-review, qi-qa]
use_when: 一条命令串联整期出片（断点续跑 --from/--to）、做开工环境自检、自动拉起并守卫达芬奇弹窗，或只改声音走 audfast 3 分钟快出时
not_when: 单步调试剪辑表排法、XML 轨道结构或达芬奇导入读回本身（见 qi-timeline-assembly）
problem_types: ["整链编排中断", "重跑重复对拍", "达芬奇弹窗卡死", "改声音整片重出太慢", "命令行引号转义坏JSON"]
preconditions:
  - 工程目录与本期脚本（events<期>.py、aud<期>.py）已就绪，AE 图形工程 fx/G_v1/图形_v1.aep 已在界面建好
  - 跨平台编排脚本 run_episode.py、preflight.py、resolve_guard.py、_xplat.py（内置 send_notify()）、timing_same.py 可用
lifecycle: 在用
version: 4
derived_from: qi-episode-runner v3；新增机制与频道策略解耦的外置 JSON 配置契约（profile.py）
---
# qi-episode-runner 整链出片编排与音频快出

## 原则

1. **出错按严重程度分级，不一刀切**：后面步骤强依赖其产物的核心环节出错立刻停下；非阻断辅助检查记入 `run_issues` 继续跑完再逐条裁决。
2. **只改声音走 `audfast`，不重编码画面**：先校验逐段旁白时间零偏移（容差 1 帧），再混音套回上版画面；时间一变立刻切整片重出。
3. **改输入必过生效闸，禁命令行引号转义毁 JSON**：改读音/关键词后用脚本实测生效；链脚本改 JSON 必须用独立 `.py` 文件（UTF-8 无 BOM）。
4. **机制与频道策略解耦**：跨频道通用底层工具统一通过 `${RUNTIME_ROOT}/tools/vtools_v1/profile.py` 读取外置频道 JSON 配置（`canvas`、`color`、`motion.push_pct`、`matte`、`fonts`、`delivery`）并展开环境变量占位符；代码模块严禁硬编码具体频道风格、字体、LUT 或本机路径，且保持版本目录隔离。

## 执行清单

1. 用 `python3 run_episode.py` 串联或 `--from`/`--to` 断点续跑；已对拍旁白重跑必加 `--no-beat`
2. 确认自动执行的 `preflight.py` 开工自检与 `resolve_guard.py` 达芬奇守卫无未知弹窗阻断
3. 跑完逐条审阅 `tmp/run_issues_<ver>.md` 并决策是否返修
4. 对拍前后各跑一次 `asr` 对比异常数，变多则先听新增段或用 `narr_cfg_<ver>_对拍前.json` 回退
5. 只改声音（读音/音量/音效）走 `--from audfast --to audfast`，确保 `timing_same.py` 1 帧容差通过
6. 核对 `tmp/run_episode_<ver>.txt` 各步耗时与 `_xplat.py` `send_notify()` 通知

## AI 做不到的

达芬奇弹“软件更新”是否升级、以及 `resolve_guard.py` 识别不出的陌生弹窗如何处理，必须停下交用户决定（AI 只点跳过，不乱点）。

## 做法

### 一、一条命令跑整链：`python3 tools_root/hfz45/run_episode.py`

```bash
python3 tools_root/hfz45/run_episode.py --root <工程根> --ver v3 --deliv <期次>_整片_v1.2.mp4 [--project <工程名>] [--from kwsub] [--to post] [--no-beat]
```
（工程根规范主参为 `--root`，兼容短参 `-P` 与旧工程目录别名。）

- **完整步骤序**：`narr → beat → asr → events → edl → gfxrender → gfxpad → fetch → conform → ocr → kwsub → subcheck → hints → aud → stems → xml → sec → dv → post → bridges → pass2 → sheets`
  - `events` 跑本期 `production/scripts/events*.py`；`gfxrender` 调跨平台 `render_gfx.py`（`fx/G_v1/图形_v1.aep` 须先在开着界面的 AE 建好）；`hints` 跑参考提示（见 `qi-qa`，不停）；`pass2` 为桥接后重跑 `aud → stems → xml → sec → 出片`；`--from`/`--to` 断点续跑。
- **工程名锁定与耗时记录**：首次跑将达芬奇工程名写入 `production/resolve_project.txt`（未传 `--project` 取工程目录名），后续必一致否则停下；时间线与母版名 = `工程名_版本`；分轨目录、`aud<期>.py`、`picks` 按工程目录自动推导；每步起止时间记入 `tmp/run_episode_<ver>.txt`。
- **重跑防二次对拍**：已对过拍的旁白（`narr` 配置含 `moves`）重跑必加 `--no-beat`，防止在已挪旁白上二次挪动。
- **自动配套工具（跨平台 Python 入口）**：
  - `preflight.py`：开工自检磁盘、显存、离线审片工具（`--tts` 查配音服务、`--resolve` 查达芬奇）。
  - `resolve_guard.py`：达芬奇未开自动拉起；弹窗只点“跳过 / 稍后 / Skip / Later”，认不出即停下通知，确认脚本接口连通才出片。
  - `_xplat.py`（内置 `send_notify()`）：仅在出错与整链完成时向 `notify_dir/events.txt` 写一行并触发通知（含“记下的问题 N 条”）。
- **增量取源与关键词防错**：`conform.py` 仅补改动镜头（同源同入点已有更长补帧则 ProRes `-c copy` 截前 n 帧）；`kwsub.py` 关键词以 `plan` 为准、按稿中锚点位置配对（数目不符或疑似对调即停下，当场报留读不足与左右字数差 `>1`，默认 C 做法）。

### 二、出错分级（停下 vs 记下继续）

| 级别 | 触发步骤 | 动作 |
| --- | --- | --- |
| **立即停下** | `narr`、`edl`（段落缺镜）、`events`/`gfxrender`（缺脚本/缺 aep/渲失败）、`fetch`、`conform`、`kwsub`、`aud`、`stems`、`xml`、`dv`、出交付 mp4 | 停链报错（下游全依赖其产物，硬跑必白跑） |
| **记下继续** | `preflight` 其他项（如配音服务占显存但无碍旁白转写、审片工具未开）、`beat` 失败（自动回退对拍前 `narr` 配置继续）、`asr`、`ocr`、`subcheck` 报错、`sec` 失败（`dv_build` 用默认 `look_v2`）、QA 工具缺失/报错、`bridges` 失败（交付无桥接版）、`sheets` | 写入 `tmp/run_issues_<ver>.md`（问题 / 判断 / 处理），跑完逐条裁决 |

- 对拍前后各跑一次 `asr` 对比异常处数：增多则记下并先听新增段，需撤回换 `tmp/narr_cfg_<ver>_对拍前.json` 从 `narr` 重跑。

### 三、纯改声音快出：`audfast` + `timing_same.py`

```bash
python3 tools_root/hfz45/run_episode.py --root <工程根> --ver <ver> --from audfast --to audfast --deliv <新文件名>.mp4 --base <上一版.mp4>
```

- **适用**：只改读音、音量、音效且不改旁白时长的返工（约 **3 分钟**，整片重出约 **17 分钟**）。
- **门禁**：先用 `timing_same.py` 核对每段起止、总长、停顿挪动与上次整片出片存档 `narr_timing_<ver>_出片时.json` 一致（**容差 1 帧**）；通过后重做混音与 5 条分轨、直接相加套回上版画面（画面不重编码，依据：实测母版声 = 5 条分轨相加，残差 `−89 dB`）并核帧数；**时间只要变化立即停下**，改走 `--from aud` 整片重出。
- **改输入生效闸**：换读音字在 `asr` 后量 F3/F2，改关键词由 `subcheck` 对 `plan`；链脚本改 JSON 一律用独立 `.py` 文件（UTF-8 无 BOM），**严禁把带中文弯引号的文字硬塞进命令行双引号**（防引号转义坏 JSON 白跑整链）。

## 做到什么算好

- 整链可跨平台断点续跑且每步耗时记入 `run_episode_<ver>.txt`；`run_issues_<ver>.md` 每条均有明确判断与处理；纯改声音走 `audfast` 1 帧校验零误判；无引号转义坏 JSON 或重复对拍返工。

## 为什么成立

全链 20+ 步骤人工手敲易漏步、小错一刀切太慢、大错硬跑白费 GPU；分级容错 + 达芬奇守卫 + 3 分钟 `audfast` 在保证零静默坏片前提下把单次音频迭代成本降到原来的 1/5。

## 什么现象说明它可能错了

- 多次因漏加 `--no-beat` 导致旁白二次错位：在脚本内检测 `moves` 自动跳过对拍；`run_issues` 长期无人看：把高频问题升为阻断或修根因。

## 来源与继承

- 挂 `shu-cutting` 下，从 `qi-timeline-assembly` v2 整链编排（`run_episode`/`preflight`/`resolve_guard`/`_xplat.py` `send_notify()`/出错分级/`audfast`/`timing_same.py`）正交拆出；v2（`DAO-067`）统一切跨平台 Python 入口并清私有审片工具名；v3（`DAO-069`）修正通知入口为 `_xplat.py` `send_notify()` 并统一 `--root` 主参；v4 新增跨频道外置配置（`profile.py`）机制与策略解耦契约。
