---
id: shu-code-floor-guard-ratchet
layer: 术
mode: 固定
title: 质量底线契约 CONSTRAINTS、Diff 级防降标 Floor Guard 与棘轮术
parent: [fa-code-redteam]
uses: [fa-code-verify, qi-code-build-gates]
roles: [架构, 串联集成, 测试, 质检]
gates: [G-floor-guard]
use_when: 立书面数值化质量底线（CONSTRAINTS.md）、用 dao-code floor-guard 拦截 Diff 级降标作弊、区分 DoD 与验收标准或设立历史指标棘轮时
not_when: 一次性临时探索脚本、已存在且无需变更的 CONSTRAINTS.md（直接遵守即可）
problem_types: ["AI遇红灯删断言或加@ts-ignore凑绿灯", "调松门禁阈值或私加豁免过关", "把多条语句或结构体成员横向压到一行假瘦身", "生产注释写控行/避线寄养理由或新建part2机械切片文件", "静默调大arch_line_whitelist.json上限绕过审计", "只写口号数字不绑可执行命令", "全靠自写单测循环自证无外部校验", "历史指标落后致长期红灯被无视", "扫描回显源码行致密钥泄入日志"]
preconditions:
  - 已摸清项目技术栈与现有测试/Linter/CI 配置（先直查再问人）
  - 可运行纯 C11 `dao-code floor-guard`（或同契约检查器）校验 git diff
  - 质量底线与豁免责任人可由用户拍板确认
lifecycle: 在用
version: 4
derived_from: 继承自 fa-code-redteam；融合 addyosmani/agent-skills constraint-driven-development/definition-of-done 并直连纯 C11 `dao-code floor-guard`；v2（DAO-064）升级 6 类 Diff 拦截，新增横向压行（crammed-line）文件级棘轮与跨语言豁免边界；v3（DAO-092）升级 7 类 Diff 拦截，新增 Cat 7 反寄养伪拆分（foster-split）与 Cat 3/5 对 arch_line_whitelist.json 保护；v4（DAO-122）增合并前 <10–30s 真机老坑确定性自动门禁棘轮
---
# shu-code-floor-guard-ratchet 质量底线、Floor Guard 与棘轮术

## 原则

1. **区分 DoD（常驻底线）与 Acceptance Criteria（单任务验收）**：验收答“是否做了对的事”；DoD 固定复用、答“是否达交付水准”（正确性/质量/集成/文档/发版就绪），不因赶工降档；二者兼满才算完工。
2. **`CONSTRAINTS.md` 必绑命令与数值理由**：仓根建单一真相源 `CONSTRAINTS.md`（`AGENTS.md` 单行指针引用），含「无条件底线 Floor」「数值门禁（Dimension/Rule/Checked by/Runs at）」「待追平棘轮」与「带 Owner 与过期日（默认 ≤90 天）Exceptions」；无命令的数字即空想，写清理由防误删。
3. **4 档生命周期挂载 + 锁 Diff + 合并前 `<10–30s` 老坑棘轮**：BUILD（<5s，改文件级类型/Lint/密钥/底线）→ VERIFY（<90s，相关测+变更覆盖率）→ REVIEW（分钟级，全量+Floor Guard）→ SHIP（CI，方向棘轮+依赖安全）。慢检查移出编辑循环防 `--no-verify`，昂贵扫描锁到 diff 范围；合入临时 RC 分支前加挂 `<10–30s` 真机老坑确定性自动门禁棘轮（见做法三，仅作前置滤网绝不替代 `L3-live` 与 `S5b`）。
4. **Diff 级 Floor Guard 拦截 7 类降标作弊（直连纯 C11 `dao-code floor-guard`）**：扫描 merge-base 至工作区全量 diff（含未跟踪文件），覆盖：① 削弱测试、② 消音绕过、③ 放宽阈值/豁免（含多行美化 `arch_line_whitelist.json` 中调大 `ceiling`/`max_lines`）、④ 生产桩后门、⑤ 改考卷/门禁（含修改 `arch_line_whitelist.json`，`WARN`，`--strict` 阻断）、⑥ **横向压行假瘦身（`crammed-line` / `crammed-multiline-statements`）**（`ERROR`，单文件棘轮只减不增）、⑦ **反寄养伪拆分（`foster-split`）**（`foster-line-cap-comment` `ERROR` 单文件棘轮；新建文件 `mechanical-part-filename` `WARN`，`--strict` 阻断；细则见做法一）。严守**收紧静默、放松报警**，退出码 `0` 干净 / `1` 违规 / `2` 工具或 git 失败（绝不当 `0`）；**仅报规则与 `file:line`，零源码回显防泄密**（gitleaks 等必开 `--redact`）。
5. **三档独立校验 + 棘轮锁历史基线**：独立性 **External（外部标准如 axe-core/osv-scanner/Lighthouse）> Project（人控 Lint/架构边界）> Suite（自写单测）**，底线至少含 1 项 External。历史指标落后时先测今日值入棘轮表（只进不退，容差 ~0.5%），上升即锁死；新门禁上线必过红/绿/错误三对照。

## 执行清单

1. 只读探测技术栈、测试/Lint/CI，再用 ≤4 个带默认值的选项与用户敲定维度、阻断策略、基线与耗时预算
2. 仓根落盘 `CONSTRAINTS.md`（每条绑命令与理由、4 档挂载、棘轮表与带 Owner/过期日豁免表），`AGENTS.md` 加单行指针
3. 核查至少含 1 项 External 外部校验，凭据扫描全开 `--redact`
4. 运行 `dao-code floor-guard --repo <dir> --base <ref> --json`（或 `--diff`/`--stdin`）拦截 7 类降标作弊，确认退出码 `0`（或人工核实 `WARN`）过 `G-floor-guard`
5. 新启用门禁实跑红/绿/错误三对照（违规必红、干净必绿、扫描异常必非 0），留存退出码与 JSON 证物

## AI 做不到的

拍板关注维度、批准 `CONSTRAINTS.md` 放宽阈值或新增带过期日豁免行、审签 `WARN` 类测试预期/门禁脚本变更，须由用户决定；AI 负责立契约、跑 `dao-code floor-guard` 与红绿验真。

## 做法

### 一、`dao-code floor-guard` CLI 实操与 7 类信号处置表

```bash
dao-code floor-guard --repo <repo_dir> --base origin/main --json   # 相对基线（含未跟踪新文件）
dao-code floor-guard --diff patch.diff --strict --json             # 补丁文件；--strict 将 WARN 一并阻断
git diff HEAD~1 | dao-code floor-guard --stdin --json              # 管道输入
```

| 类别 | `dao-code floor-guard` 规则 | 默认级别 | 合法动作（通过） |
| --- | --- | --- | --- |
| 1. 削弱测试 | `test-deleted` / `assertion-removed` / `assertion-commented` | `ERROR` (exit 1) | 修生产码变绿；等量改写断言不降数 |
| 2. 消音绕过 | `silenced-checker` / `test-skipped` | `ERROR` (exit 1) | 消根因，拒 `@ts-ignore`/`@ts-expect-error`/`eslint-disable`/`NOLINT`/`#pragma disable`/`--no-verify`/`|| true`/`.skip(`/ `pytest.mark.skip` |
| 3. 放宽阈值 | `threshold-loosened` / `rule-removed` / `new-exception` | `ERROR` (exit 1) | 收紧静默过；放宽（`warn_bytes`/`max_*`/`ceiling`/`timeout` 调大或 `min_*`/`coverage` 调小，含多行美化 `arch_line_whitelist.json`）与加豁免须独立提交经人批 |
| 4. 生产桩后门 | `prod-mock-stub` | `ERROR` (exit 1) | 移出 `ForTest`/mock/stub/空 `catch`，替身锁测试目录 |
| 5. 改考卷/门禁 | `gate-or-expected-modified` | `WARN` (`needs_review`) | 人工复核测试预期/门禁/`arch_line_whitelist.json` diff 属正当更新；CI 加 `--strict` |
| 6. 横向压行假瘦身 | `crammed-line` / `crammed-multiline-statements` | `ERROR` (exit 1) | 一行一语句/成员；按职责拆模块或拍板对齐正本（单文件只减不增） |
| 7. 反寄养伪拆分 | `foster-line-cap-comment` / `mechanical-part-filename` | `ERROR` / `WARN` | 注释零控行/避线寄养理由（单文件棘轮）；禁新建 `_part2`/`-ops2` 等机械切片，按域拆分或走审计白名单 `arch_line_whitelist.json` |

**第 6–7 类豁免边界与局限**：均仅扫生产源码且零源码回显（只输规则、`file:line` 与净增计数）。Cat 6 仅扫分号语言，豁免 `for()` / Go `for...{` 头、宏与 `\` 续行、静态表、注释/字符串与字符字面量、块尾单句 `struct`/`do-while`/`lambda`、`[u8;64]`、TS 单行 `type`/`interface`、JSX 实体（`&amp;` 等）、带尾注单句 `case ...: stmt; break;` 及生成/测试目录（路径段边界排除 `generated`/`gen`/`third_party`/`vendor`/`node_modules`/`dist`/`build`/`test`/`tests`/`__tests__` 与 `_gen.`/`.pb.`/`.g.dart`/`.min.`/`_test.`/`.test.`/`.spec.`/`test_`）。Cat 7 采用语言感知且引号安全的注释提取（跳过代码与字符串字面量），额外豁免文档（`.md`/`.markdown`/`.mdx`）与一次性脚本（`.sh`/`.bash`/`.zsh`/`.ps1`）；`mechanical-part-filename` 仅拦截新建文件（`--- /dev/null`），存量旧文件修改不误报；配合多行美化 `arch_line_whitelist.json` 供 Cat 3 精确捕获 `ceiling`/`max_lines` 静默放宽。**已知局限**：基于 `git diff --unified=0` 逐行词法扫描，无法感知跨行块注释或多行原始字符串上下文；偶发误报应改清晰表达或归静态表/生成目录，禁关门禁。

### 二、缺省合理阈值与三阶工具化

- **合理默认值**：变更覆盖率 `≥ 80%`；总覆盖率「今日实值棘轮（0.5% 容差）」；依赖 0 高危漏洞；LCP `≤ 2500ms` / CLS `≤ 0.1`；无障碍 0 Critical/Serious；豁免 `≤ 90 天`。
- **三阶工具化**：① 书面契约 → ② 项目脚本 → ③ 专用执行器（`dao-code floor-guard` + `dao-code verify`）；首日即可零依赖启用 Floor Guard 再逐项补齐。

### 三、真机老坑左移：合并前 `<10–30s` 确定性自动门禁棘轮

- **踩一次沉淀一条**：凡真机踩过的确定性回归老坑（图标资源缺失、零 Emoji/零本机 `file://` 硬编码、未登记 Stub、页面切换内存/事件监听器泄漏基线、空载 RPC 频率上限、跨端状态枚举一致性），即沉淀一条 `<10–30s` 项目预合自动脚本，在合入临时 RC 分支**之前**本地自动挡截。
- **不可替代硬边界**：本预合棘轮**仅作前置滤网拦截已知确定性老坑，绝不可替代最终真机/实景 `L3-live` 与 `S5b` 验收**。
- **正例**：真机曾踩“图标资源缺失与空载 RPC 刷屏”，当即补入 15 秒预合自动脚本挡截后续提交，并在 S5b 照常跑完真机 `L3-live` 验收。
- **反例（禁）**：拿 10 秒预合脚本绿灯冒充真机 `L3-live` 通过，或重复踩同一老坑多次仍不沉淀进预合自动棘轮。

## 做到什么算好

- `CONSTRAINTS.md` 落盘且每条有命令与理由、至少 1 项外部校验、历史弱项有棘轮，门禁经红/绿/错误三对照验真。
- 提交/合流前 `dao-code floor-guard` 0 `ERROR`（`G-floor-guard`），`WARN` 人工复核，报告 0 源码密钥回显。

## 为什么成立

AI 遇红灯最省力路径是改考卷或横向压行凑指标；用无运行时依赖的 C11 `dao-code floor-guard` 守住 diff 边界并以棘轮锁定基线，把底线变为不可绕过的机械护栏。

## 什么现象说明它可能错了

- `CONSTRAINTS.md` 与业务码同提交修改：AI 在放宽考卷，立即强拦并拆分审批。
- 频繁本地 `--no-verify`：慢检查误放 BUILD 循环，下移至 VERIFY/REVIEW。

## 来源与继承

- 挂 `fa-code-redteam`，联动 `fa-code-verify`、`qi-code-build-gates`。
- v1（Wave B）：吸收 `addyosmani/agent-skills` `constraint-driven-development`/`floor-guard.md`/`definition-of-done.md` 核心机制，直连纯 C11 `dao-code floor-guard`。
- v2（DAO-064）：Diff 拦截由 5 类升格为 6 类，新增横向压行（`crammed-line` / `crammed-multiline-statements`）文件级棘轮，明确跨语言豁免边界与 `--unified=0` 跨行上下文局限。
- v3（DAO-092）：Diff 拦截由 6 类升格为 7 类，新增 Cat 7 反寄养伪拆分（`foster-split`：`foster-line-cap-comment` 棘轮 `ERROR` + 新建文件 `mechanical-part-filename` `WARN`）及 Cat 3/5 对多行美化 `arch_line_whitelist.json` 的篡改保护。
- v4（DAO-122）：增合并前 `<10–30s` 真机老坑确定性自动门禁棘轮（不替代 `L3-live` 与 `S5b`）。
