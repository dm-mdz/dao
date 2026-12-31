---
id: qi-cut-and-transition
layer: 器
mode: 固定
title: 剪切、转场、变速：切点放在停顿处，亮度大跳的切点加漏光桥接
parent: [shu-cutting]
uses: [qi-timeline-assembly, qi-qa, qi-audio-mix]
roles: [剪辑包装]
use_when: 要定切点、做转场、给镜头变速，或质检报出切点亮度大跳、要做过渡时
not_when: 转场本身是一段特效（形状擦除、粒子过渡）时按特效段落进 AE（qi-cards-and-charts）
problem_types: ["切点", "转场", "亮度跳变", "变速", "视线接力"]
preconditions: 
  - 剪辑表已出（切点由 edl.py 自动定）
  - 人工指定的切点已写进 plan_v1.json 的 bcut
  - 第一次出片已完成，continuity.json 已跑出
  - 漏光素材 bridge_flash.mov 在 column_assets/包装/ 下
lifecycle: 在用
version: 6
derived_from: qi-cut-and-transition v5；v6 补 mode: 固定，将 25–45 亮度跳与带音 audio_seams.py 条件项下沉至做法条件表，清单留 5 条全场景转场核
---
# qi-cut-and-transition 剪切、转场、变速

## 原则

默认留在主线工具里做，默认硬切，转场要讲动机；漏光闪白严守克制，具体上限与优先柔桥方式以目标风格偏好包为准，禁见 `dL≥45` 一刀切拍闪白；暗场↔亮主持优先焦点虚实衔接或调色过渡。

## 执行清单

1. 核对切点落在停顿或动作拐点处，没有切在字中间
2. 变速守底线：B-roll 不慢于 0.85 倍，主持人不低于 0.9 倍
3. 按路线与风格偏好包处理大跳切点（Track 1 跑 `bridges.py` v2 配 `add`/`skip`/`focus`，主持人接主持人不桥，25–45 亮度跳按做法条件表处理）
4. 桥接/转场落位后重跑装配出片（如 `xmlgrade.py` + `dv_build.py`）确认生效
5. 用 `focus_trace.py`、`continuity_audit.py` 与切点对照图逐刀查视线和焦点接力（带音合轨按做法条件表加跑 `audio_seams.py`）

## AI 做不到的

衔接顺不顺的审美判断以用户看片为准：AI 只报警，拿不准的进 S8 交付报告「要你定的」，给 A（推荐）/ B / C（带时间点）；亮度跳变、闪白门槛这些扫描结果不是审美结论。（出处：上级 `shu-cut-continuity`、`shu-cutting`「AI 做不到的」）

## 做法

**工具选择**（2.0 打分）

| 工具 | 入口 | 什么时候选它 |
| --- | --- | --- |
| 达芬奇自带 | 导入时间线文件（现用）；官方接口 | 复杂片，主线在达芬奇 |
| PR 自带 | 脚本（待确认）；Higgsfield | PR 备用线 |
| 轻量离线剪辑/审片台 | 桌面离线工具（具体选型见私有包） | 简单片 |
| AE | Higgsfield / jsx | 转场本身是一段特效 |

**默认**：留在主线工具里做，不为普通转场切到 AE。默认硬切；转场要讲动机（规则在 shu-transitions）。

**切点**：由剪辑表自动定（[qi-timeline-assembly](qi-timeline-assembly.md)）：主持人块和 B-roll 都切在目标位置附近、停顿最长的句读处；人工指定的切点写在 `plan_v1.json` 的 `bcut`（例如画面要跟着旁白换）。
**变速**：B-roll 源片不够长时放慢，最慢 0.85 倍；主持人建议不低于 0.9 倍。补帧在取源时做（[qi-source-conform](qi-source-conform.md)）。

**漏光桥接与焦点虚实衔接：`tools_root/hfz45/bridges.py`（v2）**
```bash
python3 tools_root/hfz45/bridges.py <工程> <ver> <工程>/tmp/qa_<ver>/continuity.json [最小亮度跳，默认 45]
```
- 输入：第一次出片后 `post.py` 跑出的 `continuity.json`（每个切点的亮度跳 `dL`）、剪辑表与可选 `production/plan_v1.json`。
- 桥接范围：同时支持「图形 ↔ 实拍」与「实拍 ↔ 实拍（补充画面 ↔ 补充画面、补充画面 ↔ 主持人）」的亮度大跳切点；**主持人接主持人（同一次出镜里的剪口）与图形接图形（AE 自带转场）默认不闪白**。每处漏光闪白 16 帧（切点前后各 8 帧），素材 `bridge_flash.mov`。
- `plan_v1.json` 的 `bridges` 可选字段：`add`（指定切点秒数强制加闪白）、`skip`（跳过不加）、`focus`（实拍/主持人之间改用**焦点虚实衔接**：前镜末 6 帧由实到虚、后镜首 7 帧由虚到实，输出虚实版素材到 `source/conform_fz/` 并写 `pkg_<ver>/focus.json`，用了焦点衔接不再叠闪白；工具自动列出「一侧主持人且 `dL≥25`」候选）。
- 输出 `pkg_<ver>/bridges.json`（与可选 `pkg_<ver>/focus.json`）；`xmlgrade.py` 读 `bridges.json` 放 V4 并按 `focus.json` 替换虚实素材；声音脚本在闪白处比切点早 0.12 s 加一个轻声（[qi-audio-mix](qi-audio-mix.md)）。之后重跑 `xmlgrade.py` + `dv_build.py` 二次出片。
- **闪白克制原则**：严守克制，具体闪白上限与优先柔桥方式以目标风格偏好包为准，**严禁见 `dL≥45` 一刀切全拍闪白**；25–45 之间的跳变写进报警结论，由调色的切点亮度过渡（[qi-color](qi-color.md)）或焦点虚实衔接处理。

**按条件触发必查表**

| 触发条件 | 必做动作 |
| --- | --- |
| **存在 25–45 亮度跳切点** | 写入报警结论，交调色切点过渡（`qi-color`）或 `bridges.focus` 焦点虚实衔接，不盲拍闪白 |
| **带音合轨（非无声粗剪）** | 跑 `audio_seams.py` 查切口声音接缝；闪白处比切点早 0.12 s 叠轻声（`qi-audio-mix`） |

**检查**
- `engine_root/tools/qa/video_motion.py` 看切点和运动突变；`audio_seams.py` 查切口的声音接缝。
- `engine_root/tools/qa/focus_trace.py`（切点视觉焦点重心接力，`dist > 0.35` 自动标红并出对照拼图）与 `continuity_audit.py`（跨镜 CV 预筛，见 `qi-qa-blind-continuity`）联合 `continuity.py --video 成片 --pairs-sheet 切点对照.jpg`（前一镜末帧和后一镜首帧并排、圈出亮区中心），**逐刀查视线和焦点接力**（上一镜视线落点 → 下一镜主体）。

**配乐对拍的切点**：剪辑表默认不看音乐拍子；有清楚拍子的配乐用已上线的 `tools_root/hfz45/beat.py` 对拍（输出 `beatplan_<ver>.json`，详见 [qi-audio-mix](qi-audio-mix.md)），画面需跟拍时把强拍时刻写成 `bcut`。

**路径**（2026-10-27 起）：`bridges.py` 的漏光闪白取 `column_assets` 下 `包装/bridge_flash.mov`（由本机配置 `column_assets/<栏目>` 注入）。

## 做到什么算好

- 没有落在字中间的切点；切点处没有可闻接缝（`audio_seams.py` 不报）。
- 亮度大跳的切点：要么桥接/焦点虚实衔接了、要么调色过渡了、要么写明是有意的。
- 已过 `focus_trace.py` / `continuity_audit.py` 与切点对照图逐刀核验，视线和焦点接得上（或记了缺口）。
- 闪白数量严守目标风格偏好包上限，不成为花活，未见 `dL≥45` 一刀切拍闪白。

## 为什么成立

切在停顿处，声音和画面一起换，最不刺耳；图形与实拍或明暗反差大的实拍之间硬切会闪眼，按动机分级选用漏光闪白、焦点虚实衔接或调色过渡最自然。

## 什么现象说明它可能错了

- 用户说“闪得太多 / 太少”：按目标风格偏好包调门槛或用 `bridges.skip`/`focus` 替换。
- 用户仍指出视线、焦点接不上：复核 `focus_trace.py`（`dist > 0.35`）与 `continuity_audit.py` 报告，必要时改切点或加焦点虚实衔接。

## 来源与继承

- 2.0 `qi/public/tool-cards/cut-and-transition.md`（v2）；`engine/tools/qa/README.md` 与 hfz45 `bridges.py`、`beat.py`；history 01 号问题 26，09 号。
- v3（`DAO-067`）：切跨平台 `post.py` 指针并清私有审片工具名；v4（`DAO-069`）：同步 `bridges.py` v2（实拍桥接与 `add`/`skip`/`focus` 6+7 帧焦点虚实衔接）、接通 `focus_trace.py`/`continuity_audit.py` 与 `beat.py`、去私有栏目路径并恢复标准 8 段顺序；v5：明确清单第 5/7 条条件适用范围。
