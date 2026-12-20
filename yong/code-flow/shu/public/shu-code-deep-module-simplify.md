---
id: shu-code-deep-module-simplify
layer: 术
mode: 创新
title: 深模块接口双设计（Design It Twice）与保行为代码简化术
parent: [fa-code-design-review]
uses: [shu-code-minimal-highperf, shu-code-tdd-vertical-slice]
roles: [架构, 核心, 前端壳, 移动]
gates: [G-behavior-preserved]
use_when: 设计或深化跨语言模块接口、并行探索多种替代接口方案（Design It Twice）、或在不改变外部行为的前提下重构简化复杂代码时
not_when: 代码已清晰可读且无改接口/降复杂需求、尚未读懂原代码、或性能关键路径简化后实测变慢时
problem_types: ["堆砌透传浅模块导致改一处牵十处", "只有一个适配器却强行引入抽象层增加跳转", "第一版接口拍脑袋定稿从未对比替代设计", "为了省行数写出难懂三元链或过度内联破坏可读性", "重构造势把结构调整与改业务逻辑混在同一次提交"]
preconditions:
  - 已通读目标代码、调用方、边界与 `git blame`/`git log` 历史上下文（先懂 Chesterton 篱笆再动手）
  - 已备齐覆盖现有外部行为的自动化测试套件（简化前后行为必须 100% 等价）
  - 已对照 `GLOSSARY.md`（如有）统一领域词汇
lifecycle: 在用
version: 1
derived_from: 继承自 fa-code-design-review；融合 mattpocock/skills codebase-design（SKILL/DEEPENING/DESIGN-IT-TWICE）与 addyosmani/agent-skills code-simplification（5 原则/反过简 4 陷阱/Chesterton 6 问/3 类信号表/Rule of 500）
---
# shu-code-deep-module-simplify 深模块双设计与保行为代码简化术

## 原则

1. **深模块（Deep Module）以杠杆与局部性为准，而非行数比**：模块深度 = 背后隐藏的复杂度 ÷ 调用方需学习的接口表面（含签名、不变量、顺序约束、错误模式与性能特征）。好设计给出高 **Leverage**（极简入口承载大能力）与高 **Locality**（改一处即改全处，不向调用方散播）。用四条硬试金石裁决：
   - **Deletion Test（删除测试）**：设想删掉该模块——若复杂度随之消失，它是无用透传浅模块；若复杂度在 N 个调用方重新炸开，它就立得住；
   - **Interface is Test Surface**：测试与调用方穿越同一外部接缝（Seam），若总想绕过接口测内部说明模块切歪了；
   - **1 Adapter = 假想接缝，2 Adapters = 真接缝**：无真实变化（至少生产+测试或双后端）不引入抽象端口；
   - **Replace, Don't Layer**：浅模块群深化合并后，在深接口上写新行为测试并**删除旧浅测**，绝不叠两层测试。
2. **按 4 类依赖决定深化方式，接口拿不准必跑 Design It Twice**：深化前将依赖分为 ① **In-process**（纯内存直接合并，免适配器）、② **Local-substitutable**（本地替身如内存 FS/测试库，接缝留内部不外露）、③ **Remote but owned**（自有跨网服务，接缝建 Port + 生产/内存双 Adapter）、④ **True external**（第三方不可控，依赖注入 Port + Mock Adapter）。对关键新接口，派 **3+ 零上下文视角并行给极端差异设计**（极简 1–3 入口 / 极强扩展 / 极简默认调用方 / 端口适配器），按深度、局部性与接缝位置对比后给鲜明推荐或融合方案。
3. **保行为简化五原则 + 反过度简化 4 陷阱**：① **行为 100% 等价**（输出/错误/副作用/顺序不变，**既有测试零修改全绿**，绑定 `G-behavior-preserved`）；② **遵循项目既有风格**（不强加个人偏好制造 churn）；③ **清晰胜炫技**（易懂优先于行数少）；④ **避开过简 4 陷阱**（禁过度内联吞掉概念命名、禁强合不相关逻辑成大函数、禁删承担测试/扩展职责的真抽象、禁为省行数堆嵌套三元或链式 reduce）；⑤ **严控变更范围**（只简本次改动面，纯重构与新功能严格分 PR）。
4. **Chesterton's Fence 六问先行 + Rule of 500 自动化**：动刀前必答 6 问（职责 / 调用方与被调方 / 边界错误路径 / 护航测试 / 历史或平台性能缘由 / `git blame` 上下文）；每改 1 处即跑 1 次测试（失败即回滚）；**机械性重构超过 500 行一律改写脚本/codemod/AST 变换执行**，杜绝人工手改出错。

## 执行清单

1. **先答 Chesterton 6 问**：查 `git blame`、调用链与测试，按热点频率聚焦（YAGNI，不碰冷门无痛老代码）
2. **模块深化评估**：对浅模块群跑 Deletion Test、1 vs 2 Adapter 检验并按 4 类依赖定接缝位置；关键新接口跑 **Design It Twice**（3+ 约束并行对比深度与局部性）
3. **按 3 类具体信号表逐项保行为简化**：每次只做 1 处小简化，遵循项目风格，严守反过简 4 陷阱
4. **超 500 行机械改走自动化（Rule of 500）**：改用脚本/codemod 执行，并与业务功能改动严格分单
5. **行为等价收口（`G-behavior-preserved`）**：既有测试套件零修改全绿、0 新编译/Lint 告警，且新读者理解速度高于原版（否则回滚）

## AI 做不到的

在极简入口与未来扩展性之间做长期架构押注、决定是否批准跨团队公共接口形态变更，以及判定某历史篱笆的业务前提是否已彻底失效，须由用户决定；AI 负责并行产出 Design It Twice 方案、执行渐进保行为简化并跑全测守绿。

## 做法

### 一、Design It Twice 三约束对比与保行为简化 3 类信号速查表

| 类别 | 具体信号（出现即评估简化） | 推荐动作 | 禁止的过简陷阱 |
| --- | --- | --- | --- |
| **结构复杂度** | 嵌套 `≥ 3` 层；函数 `> 50` 行混多责；嵌套三元；多布尔参数 `fn(true,false,true)` | 守卫早返回；按责拆分；改表驱动/options 对象；抽命名谓词 | 为凑短行数强行把两段无关逻辑硬揉成一个大函数 |
| **命名与可读** | 泛名 `data/temp/val`；非通用缩写 `usr/cfg`；`get` 却暗改状态；解释“做什么”的废话注释 | 按业务内容直命名；全词；名实相符；只留解释“为什么”的注释 | 删掉承载重要概念命名的短辅助函数导致调用处难懂 |
| **冗余与透传** | 5+ 行重复逻辑；死代码；过不了 Deletion Test 的透传壳；单策略工厂；多余类型强转 | 抽共享深模块；删真死码；内联透传壳并按 Replace-don't-layer 删旧浅测 | 盲删承担 2+ 适配器的真测试/扩展接缝或删错误处理 |

## 做到什么算好

- 新增/深化模块均通过 Deletion Test 与 1 vs 2 Adapter 检视，高 Leverage、高 Locality，核心接口经 Design It Twice 择优落盘。
- 全部简化提交做到既有行为测试零修改 100% 通过（`G-behavior-preserved`）、0 告警、0 混装业务变更，且肉眼可读性净提升。

## 为什么成立

浅模块透传把复杂度推给每个调用方与测试，盲目省行数的“假简化”则毁掉可读性并引入回归；用 Deletion Test + Design It Twice 把接口做深，再用 Chesterton 6 问、3 类信号表、步步单测与 Rule of 500 守住行为等价，才能实现真正降熵。

## 什么现象说明它可能错了

- 简化后调用方代码更长、diff 更难评审，或不得不改原有行为测试才能绿：属于过简或误改行为，立即 `git revert`。
- 模块合并后内部膨胀成无法单测的巨石却对外暴露 20 个配置参数：这是假深模块（大接口+乱实现），须重做 Design It Twice。

## 来源与继承

- 挂 `fa-code-design-review` 下，联动 `shu-code-minimal-highperf`、`shu-code-tdd-vertical-slice`。
- v1（Wave C）：融合 `mattpocock/skills` `codebase-design`（Deepening / Design It Twice）与 `addyosmani/agent-skills` `code-simplification` 原文机制。
