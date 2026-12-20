---
id: shu-code-tdd-vertical-slice
layer: 术
mode: 固定
title: TDD 垂直切片、预商定接缝与反自证/反实现耦合单测术
parent: [fa-code-verify]
uses: [fa-ti-test-double-boundary]
roles: [核心, 前端壳, 移动, 测试]
gates: [G-no-tautology]
use_when: 按测试驱动开发新功能、编写高信噪比 L1/L2 行为测试与回归测试，或审查单测是否自证（Tautological）与耦合实现细节时
not_when: 真机打包黄金旅程端到端验收（走 fa-code-verify / shu-code-e2e-penetration）或纯只读调研分析
problem_types: ["水平切片批量预写测试脱离真实反馈", "自证测试用同公式算期望永远恒绿", "实现耦合单测一重构就大片爆红", "Mock内部协作者或绕接口查DB造假信心", "未先对齐测试接缝导致狂测边角漏测主干"]
preconditions:
  - 已阅读本模块规格、GLOSSARY.md（如有）与相关 ADR，明确公开接口行为
  - 已明确外部系统边界（外链 API、时间/随机、外部 IO）与自控内部模块分界
  - 具备秒级可运行的本地测试命令
lifecycle: 在用
version: 1
derived_from: 继承自 fa-code-verify；完整吸收 mattpocock/skills tdd（SKILL.md / mocking.md / tests.md）原文核心：Pre-agreed Seams、Vertical Slicing、反 Implementation-coupled、反 Tautological 与边界 SDK Mock
---
# shu-code-tdd-vertical-slice TDD 垂直切片、预商定接缝与反自证单测术

## 原则

1. **先商定公开接缝（Pre-agreed Seams），再写第一行测试**：接缝（Seam）是无需伸手探入内部即可观测行为的公开边界。动笔写测试前，先书面列出拟测接缝并经用户确认，每条附一行说明「**能抓什么缺陷 / 会漏什么盲区**」；优先选用既有最高层公开接缝，测试全驻公开接缝，测试命名与词汇对齐 `GLOSSARY.md`。
2. **严守垂直切片（Vertical Slicing），以 Tracer Bullet 推进**：每轮循环只切 **1 条接缝 → 1 个失败红测 → 1 个最小绿实现**，让上一片暴露的真实反馈指导下一片；拒绝水平切片（先一口气把所有测试写完再写实现——只验证了想象中的形状、过早锁定易碎结构）。先红后绿，不预写未来测试或投机功能；结构重构留给 Review 阶段，不在红绿循环中途混做。
3. **只测可观测行为（WHAT），彻底根除实现耦合（Implementation-coupled）**：好测试读起来像规格说明书，内部实现全换仍稳绿。严格通过公开接口发起动作并验证结果；剔除一切内部耦合信号——Mock 自有协作者、测私有函数、断言内部调用次数或顺序、绕过公开接口直接查 DB 断言行存在（应改调公开查询接口验可取回）。
4. **反自证（Tautological）铁律（绑定 `G-no-tautology`）**：断言预期值必须源自**独立真相源**（人工验算字面量、规格示例、已知外部标准），严禁在测试里用与生产代码相同的逻辑重算 `expected`、把常量断言等于自身或手算派生恒真快照；每条测试须能真实与错误实现唱反调。
5. **仅在系统边界 Mock，采用依赖注入 + SDK 风格独立接口**：只对外部 API、时间/随机数、必要文件系统等**不可控系统边界**使用测试替身（数据库优先测试库，详见 `fa-ti-test-double-boundary`），自有模块与内部协作者一律跑真实现；外部依赖通过参数注入，按具体业务操作拆成独立 SDK 方法（如 `getUser`/`createOrder`），取代需在 Mock 里写条件分支的泛用 `fetch(endpoint, opts)`。

## 执行清单

1. 读规格与 `GLOSSARY.md`/ADR，列出拟测公开接缝清单（每条标明「能抓什么 / 会漏什么」）并确认
2. 按垂直切片循环推进：单条接缝写 1 个行为红测 → 运行看红 → 写最小实现 → 运行看绿 → 进入下一切片
3. 逐条自检非实现耦合：0 Mock 内部协作者、0 测私有方法、0 断言调用次数/顺序、0 绕公开接口直查 DB
4. 逐条自检非自证（`G-no-tautology`）：每条断言预期均为独立字面量或规格真值，留存首红后绿实跑记录
5. 核验系统边界替身均采用依赖注入与 SDK 风格独立函数，并在交付报告披露 `doubles=<清单或none>`

## AI 做不到的

在测试投入与风险之间拍板哪些公开接缝必须覆盖、哪些边界可接受盲区，以及确认存在模糊行为时的规格真值，须由用户决定；AI 负责提出接缝清单、按垂直切片落红绿单测并拦截自证与实现耦合测试。

## 做法

### 一、好测试 vs 三类反模式速查对照表

| 维度 | 合格行为测试（直接照做） | 反模式（立即重写） | 判定信号（Tell） |
| --- | --- | --- | --- |
| 切片方式 | **垂直切片**：1 红测 → 1 最小实现 → 复盘下一切片 | **水平切片**：先写满 30 个测试再一起写实现 | 测试未受前片真实设计反馈，净测静态骨架 |
| 验证视角 | `user = createUser(...); expect(getUser(user.id).name).toBe("Alice")` | `await createUser(...); expect(db.query("SELECT...")).toBeDefined()` | 绕过公开接口走侧信道，或断言 `toHaveBeenCalledWith` |
| 预期来源 | `expect(calcTotal([{price:10},{price:5}])).toBe(15)`（独立字面量） | `expected = items.reduce(...); expect(calcTotal(items)).toBe(expected)` | **自证（Tautological）**：代码与测试同公式，改错同错 |
| 替身接口 | 注入 SDK 风格 `{ getUser, createOrder }` 仅在外部边界 Mock | Mock 内部服务或泛用 `api.fetch(url)` 并在 Mock 里写 `if/else` | 内部重构未改行为，测试却大面积爆红 |

### 二、`G-no-tautology` 门禁自检与过闸

- **先红见证**：每个切片须留存修改前测试真实变红的断言报错（证明测试能抓住缺陷，不是空转恒绿）。
- **独立真值核查**：审阅新增测试 diff，确认预期值来自手算字面量/规格例表而非复用被测函数或同构推导；将系统边界替身按 `fa-ti-test-double-boundary` 写入 `doubles=`。

## 做到什么算好

- 全部测试建立在预先确认的公开接缝上，覆盖重点路径且清晰写明盲区。
- 单测全部经垂直切片先红后绿产出，内部重构时 0 误报爆红，0 自证断言（`G-no-tautology`）。
- 仅在系统边界经依赖注入 + SDK 风格接口做最小替身，自有逻辑全跑真实现。

## 为什么成立

测试的价值在于充当可长期存活的行为规格与回归防线：水平切片批量预写会产生脱离实际的脆测试，实现耦合会让每次重构变成修测试地狱，自证断言则制造 100% 覆盖却 0 防护的幻觉。预商定接缝 + 垂直切片 + 独立真值 + 边界 SDK Mock，才能把单测信噪比拉满。

## 什么现象说明它可能错了

- 未改任何外部行为仅重构内部结构，单测却大片失败：测试已退化为实现耦合，立即迁回公开接缝。
- 被测逻辑明显改错但单测依然全绿：命中自证断言或 Mock 掉了核心逻辑，立即按 `G-no-tautology` 重写。

## 来源与继承

- 挂 `fa-code-verify` 下，联动 `fa-ti-test-double-boundary`。
- v1（Wave B）：完整吸收 `mattpocock/skills` `tdd/{SKILL.md,mocking.md,tests.md}` 原文核心，补齐 `code-flow` L1/L2 行为单测与垂直切片硬标准。
