---
id: qi-qa-blind-continuity
layer: 器
mode: 固定
title: 跨镜连续性 CV 预筛、零上下文盲审包与 QA 回归基准门禁
parent: [shu-cut-continuity]
uses: [qi-qa, shi-team-qc, fa-diagnosis]
roles: [质检]
use_when: S6/S7/S8 排查跨镜角色/车马/道具/场景变形与物理动作穿帮、打包零上下文盲审输入、做实体账本 Diff，或修改任何 QA 脚本与盲审提示词前跑真实穿帮回归门禁时
not_when: 基础音画响度/帧率/静止/接缝测量、post.py 封装与常规抽帧拼图（见 qi-qa）
problem_types: ["跨镜连续性断裂", "实体变形瞬移", "动作挥空", "VLM视觉奉承漏报", "QA工具回归降级"]
preconditions:
  - 待审成片/样片 MP4 与剪辑表 edl_<ver>.json（可选）已就绪
  - gpu_python（含 cv2/torch/transformers/离线 Chinese-CLIP ViT-L/14 与 YuNet 模型，模型缓存于外置盘 HF_HOME/models）可用
  - engine_root/tools/qa/ 下 continuity_audit.py 与 blind_review_kit.py 可执行
lifecycle: 在用
version: 3
derived_from: qi-qa-blind-continuity v2；v3 补 mode: 固定，将改码回归门禁下沉至做法·三条件触发并合并盲审准备/Diff 条，清单收敛为 3 条 S8 审片通用核
---
# qi-qa-blind-continuity 跨镜连续性 CV 预筛、零上下文盲审包与回归基准

## 原则

1. **确定性 CV 预筛 + 去溯源盲审双层合围**：先用离线视觉模型定量标红高危切点并生成 `30–60s` `exception_reel.mp4`，再剥离脚本/制作史上下文交给零上下文盲审员做“先盲叙、后填 4 列实体账本 JSON”，以确定性 `diff` 消灭 VLM 视觉奉承。
2. **先回归、再上线**：修改任何 QA 脚本阈值、特征算法或盲审提示词前，必须通过单元测试与历史真实穿帮回归基准（**100% Sev-0 检出率且零误降级**）。
3. **离线模型不污染系统盘**：Chinese-CLIP 与 YuNet 离线权重置于外置盘 `HF_HOME` / `models/`。

## 执行清单

1. 跑 `continuity_audit.py` 做 Layer 1 跨镜连续性 CV 预筛，产出 `continuity_audit.json`、`pairwise_diff.jpg` 与 `30–60s` `exception_reel.mp4`
2. 跑 `blind_review_kit.py prepare` 生成去溯源盲审窗（`15–30s` + 高危切点 `4–6 FPS`），派零上下文冷盲质检产出 4 列实体状态账本 JSON 并跑 `blind_review_kit.py diff` 产出 Sev-0 硬报警
3. 所有红标切点与 Sev-0 项逐条闭环修复或交用户结合 `exception_reel.mp4` 终审（仅改动 QA 脚本或盲审提示词前须先过做法·三 `unittest discover` + 真实穿帮回归基准）

## AI 做不到的

工具与盲审 Diff 负责拦住 Sev-0 穿帮与实体突变，最终情绪取舍与是否接受修复结果，交用户结合 `30–60s` `exception_reel.mp4` 与样片拍板。

## 做法

### 一、Layer 1：跨镜视觉与物理连续性 CV 预筛（`continuity_audit.py`）

```bash
gpu_python engine_root/tools/qa/continuity_audit.py --video <成片或样片.mp4> [--edl <edl.json>] --out <输出目录>
```

- **检测机制**：优先按 `--edl` 对齐镜号（无 `--edl` 自动视觉切点检测），提取前镜末 3 帧与后镜首 3 帧，计算 4 维指标：
  1. 本机离线 **Chinese-CLIP ViT-L/14** 视觉语义余弦相似度；
  2. 分区 **HSV/Lab** 色彩与结构相关性；
  3. **YuNet** 人脸出现/位置/裁剪特征变化；
  4. 切点前后与镜内局部稠密光流运动突变。
- **产出 3 份核心证物**：
  - `continuity_audit.json`：每刀分值与 Sev-0 / Sev-1 风险等级；
  - `pairwise_diff.jpg`：高危切点并排大字标分对照图；
  - **`exception_reel.mp4`**：每处高危切点前后各取约 `2.5 s` 并烧录切点编号、时间戳与报警原因，总长控在 `30–60 s`，兼供盲审优先排查与用户 1 分钟终审。

### 二、Layer 2/3：零上下文盲审工具包（`blind_review_kit.py`）

```bash
gpu_python engine_root/tools/qa/blind_review_kit.py prepare --video <成片.mp4> --audit <continuity_audit.json> --out <盲审包目录>
gpu_python engine_root/tools/qa/blind_review_kit.py diff --ledger <盲审员输出_entity_ledger.json> --out <sev0_diff.json>
```

- **`prepare`**：将成片切成匿名编号的 `15–30 s` 重叠连续视频窗（默认 `25 s` 窗、`5 s` 重叠）+ CV 标红切点 `4–6 FPS` 局部复核切片；彻底剥离项目名、剧本、返工史、素材来源等诱发视觉奉承的上下文；生成标准「先盲叙、后填 4 列实体账本 JSON」提示词文件。
- **`diff`**：对盲审员输出的 4 列实体状态账本做确定性相邻镜成对核对，凡同场景出现以下任一异常即标 **Sev-0** 并以非 0 退出码阻断：
  - 角色脸/衣/画风改变；
  - 车马或核心道具形制/颜色改变；
  - 群演人数无离场骤减；
  - 建筑门墙结构改变；
  - 人物位置瞬间跳变；
  - 动作接触目标为 `none` / `thin_air`（挥空打空气）。

### 三、内部 QA 回归基准门禁（仅修改 QA 脚本或盲审提示词前条件触发）

- 任何修改 QA 脚本阈值、特征算法或盲审提示词前，必须先跑单元测试（`unittest discover`）及**真实穿帮回归基准**（首批基准取自历史 008 期实测样片 `sample1_0020_0115_v16.mp4` 与 `sample2_0510_0555_v16.mp4` 内的 4 处真实 Sev-0 穿帮：`mm01→mm02` 车马变形、`mm05→mm06` 主角换脸换画风、`mm08` 挥杖打空气及 `mm08→mm09` 马匹消失车变形、`mm14→mm15` 侍从消失角色瞬移门墙突变）。
- **上线红线**：仅当回归基准达到 **100% Sev-0 检出率且零误降级**，新脚本或新提示词才允许上线使用。

## 做到什么算好

- `continuity_audit.py` 与 `blind_review_kit.py prepare/diff` 全通，产出 `continuity_audit.json`、`pairwise_diff.jpg`、`30–60s` `exception_reel.mp4` 及 `sev0_diff.json`，Sev-0 穿帮为 `0`。
- 所有 QA 脚本/提示词变更均通过 `unittest discover` 与真实穿帮回归基准 100% Sev-0 检出验证。

## 为什么成立

单靠全片描述或带脚本上下文审片，VLM 极易因视觉奉承把换车、换脸、挥空说成“连贯”；确定性离线 CV 预筛 + 去溯源滑窗盲审 + 结构化实体账本 Diff 把主观漏看变成硬门禁。

## 什么现象说明它可能错了

- 误报过多成负担：调降噪阈值前必须在回归基准上守住 `100%` Sev-0 召回率；用户仍指出本应检出的 Sev-0 穿帮：立刻把该片段纳入回归基准库，定位是 Layer 1 漏标还是 Layer 2/3 漏叙并修补。

## 来源与继承

- 挂 `shu-cut-continuity` 下，从 `qi-qa` v6 正交拆出；v2（`DAO-067`）同步跨平台 `post.py` 封装入口指针，0 命令/规则丢失。
