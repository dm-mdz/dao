---
id: dao-12
layer: 道
mode: 固定
title: 文案：用户必审，读音写稿时定，只查逻辑不管写法
parent: []
uses: [fa-pronunciation-review, shu-narrative-structure, shu-narrative-techniques, shu-reference-analysis, shu-script-logic-check, shu-pronunciation-erhua]
use_when: 阶段 3：写稿、改稿、定读音时
not_when: —
problem_types: ["读音错误复发", "逻辑讲 A 说 B", "AI 擅加写法规则"]
preconditions: 
  - 资料卡和出处表已有，事实能核
  - 有本栏目的写法对标（写法由用户和栏目对标定）
  - 能用 shu-pronunciation-erhua 定多音字和儿化
lifecycle: 在用
version: 3
derived_from: 3.0 dao-12 v1
---
# dao-12 文案：用户必审，读音写稿时定，只查逻辑不管写法

## 原则

1. **文案必须用户审**，审定后锁稿；锁稿后再改要写原因，并标出影响到哪些下游。
2. **dao 不放文案写法规则**：写法由用户和栏目的对标定，道层只管逻辑、事实和读音。
3. **逻辑自洽**：故事撑得住观点，因果每一步接得上，原意和评论分开。
4. **读音在写稿阶段定**：多音字、儿化写进稿子；儿化只去读错的，不全去。主稿是配音和字幕的唯一依据。

## 执行清单

1. 不加文案写法规则，写法按用户和栏目对标走
2. 逻辑自查：故事撑得住观点、因果接得上、原意和评论分开
3. （有对白/旁白时）写稿定读音并送用户审定锁稿；配音和字幕以主稿为唯一依据
4. 命中锁稿后变更时，按 `## 做法` 写明变更原因与受影响下游

## AI 做不到的

文案必须用户审定，AI 不能代审；写法好坏由用户和栏目对标定，AI 不自己加写法规则。

## 做法

- 逻辑核对见 `shu-script-logic-check`；结构和叙事见 `shu-narrative-structure`、`shu-narrative-techniques`；学参考见 `shu-reference-analysis`。
- **条件项（有对白/旁白时）**：写稿时标注多音字，儿化只去读错的（见 `shu-pronunciation-erhua`）；稿件交用户审（审稿处按频道约定）并审定锁稿；配音后核读音见 `fa-pronunciation-review`。无对白/无旁白短剧免读音标注与口播锁稿步骤。
- **条件项（锁稿后再改）**：必须写清改动原因并标出受影响的下游环节（配音、字幕、编导脚本、时间线）。

## 做到什么算好

稿件经用户审定并锁稿；逻辑自洽；多音字、儿化已写进稿；配音和字幕都以主稿为准。

## 为什么成立

2.0 时期读音问题连续三期复发，逻辑问题被用户指出 9 次；用户 10-23 决定 dao 不带文案写法规则（history 2026-10-26 01 号）。

## 什么现象说明它可能错了

- 同类读音、逻辑问题仍然复发：要往检查或工具推（dao-ti-02）。
- 用户觉得稿子有 AI 味：有人在道法术层加了写法规则，要删。

## 来源与继承

v1（2026-10-26）初稿，来自 2.0 的 pronunciation-erhua、script-logic-check 和用户 10-23 的决定（dao 不带文案写法规则）。
