---
id: qi-code-build-gates
layer: 器
title: 跨栈静态门禁、泄密扫描与交付一键复核工具集
parent: [shu-code-dm-foundation]
uses: [qi-ti-oss-gate]
use_when: 提交前自检、独立 QA 交叉复核、发包前泄密扫描或验收 C11 / Electron / Svelte / Flutter 跨栈代码变更时
not_when: 纯聊天需求讨论或尚未产出任何代码/脚本改动时
problem_types: ["漏跑某端静态门禁带病合入", "单文件或单函数突破对应技术栈红线或泄露OS头未检出", "门禁被入口外溢擦线劈裂、跨层裸读或横向压行钻空子", "跨文件寄养无关函数或机械切出part2伪拆分", "发布包混入测试密钥或假数据fixture", "开发自报全绿但复核发现脏区或无提交"]
preconditions:
  - 本机已安装目标栈工具链（Python 3、Node/pnpm、C11 编译器、Flutter/Dart）
  - 当前目录为目标业务或底座仓库根目录，本机配置已指明工具路径
  - 测试运行目录与用户真实配置目录已物理隔离
lifecycle: 在用
version: 13
derived_from: 跨栈门禁与复核正本；v11–v13（DAO-105/142/144）祖先门禁、4 项硬拦与 [SPRINT_AUTH=GRANTED] 确定性判定
---
# qi-code-build-gates 跨栈静态门禁、泄密扫描与交付一键复核工具集

## 原则

1. **机器能查的绝不靠肉眼**：头文件卫生、5 类技术栈分级软告警（~85%）与单文件/单函数上限（高内聚单域凭审计白名单 `arch_line_whitelist.json` 放行总行但不豁免函数级红线，详做法二）、C11/TS/Dart 规范、协议一致性、Emoji/CSP、泄密与假数据扫描，全部门禁自动一票否决。
2. **降轮次提速：批量脚本 1 轮、调试 1 个定向单测、收口唯一 1 次全量**：机械检索/打包/校验合成**单条批量脚本 1 轮出结果**（禁碎片多轮命令）；开发调试期按端精准跑（改前端跑前端五件套，改 C11 跑 `build.py check`）且**仅跑对应 1 个定向单测（如 `ctest` 单用例）**；批次收口、合入或封版前再跑**唯一 1 次全量回归**与独立 `verify_claims` 复核。
3. **退出码为王，0 告警即红线**：`dart analyze --fatal-infos`、`eslint --max-warnings 0`、`gcc/clang -Wall -Wextra -Werror`、`scan_release.mjs`（`0 findings`）均以 0 错 0 告警为唯一判据，禁注释静音真缺陷。
4. **门禁防钻空子与降熵闭环**：架构门禁必配五防线（做法四），并定期联跑 `--report-bloat`、零生产引用死文件/级联孤儿扫描与反寄养硬拦，杜绝指标绿而结构外溢、死码残留或寄养压行。

## 执行清单

1. 按变更栈从对照表挑出必跑门禁命令，并先核对项目本地旧门禁脚本是否与做法二 5 档行数正本倒挂（倒挂须先报架构师拍板对齐；存量超标文件守棘轮只降不涨）
2. C11/DM 跑 `python3 build.py check`（18 项全绿）与受影响单测（底座加跑 `test dmlib mem`）
3. 协议或跨端改动跑 `pnpm run fe:proto:check` 与 `python3 build.py check-mobile`
4. 前端/壳跑齐 `fe:typecheck`、`fe:check`、`fe:lint`、`fe:test` 与真实 Chrome 截图（`verify_html.mjs`）
5. 移动端跑 `dart analyze --fatal-infos` 与 `flutter test`
6. 发包前跑 `node tool/scan_release.mjs`（`0 findings`）及独立 QA `verify_claims` 拿到 `RESULT: PASS`
7. 门禁迭代或定期降熵时核验做法四五防线与 `arch_line_whitelist.json` 合规，联跑 `--report-bloat` 与零引用死文件/级联孤儿扫描形成反寄养闭环

## AI 做不到的

豁免特定告警规则、调整门禁红线参数（如提高行数上限）及替代人工审视 UI 体验，须由用户拍板。

## 做法

### 一、跨栈静态门禁与构建测试工具对照表

| 范围 | 工具 / 命令 | 覆盖内容 | 唯一判据 |
| --- | --- | --- | --- |
| DM/C11 静态 | `python3 build.py check`（Win 用 `msys_python`） | 18 项门禁（0 `<uv.h>`/OS 头泄露、`dm_in/out/io`、参数 ≤ 5、单文件 ≤ 2200 行 `T-RULE-01`）+ 自测 | `exit 0`（`18 passed`） |
| DM 内存护栏 | `python3 build.py test dmlib mem` | `DM_MEM_DEBUG` 内存护栏与 0 泄漏测试 | `exit 0`，0 泄漏 |
| C11/移动对账 | `python3 build.py check-mobile` | RPC 协议、C11 FFI 与 Flutter 绑定对账 | `exit 0` |
| 协议 TS 对账 | `pnpm run fe:proto:check` / `fe:schema:verify` | `schema/protocol/rpc/*.json` 与 TS 生成物及活 Schema 校验 | `exit 0` |
| 前端类型规范 | `pnpm run fe:typecheck` / `fe:check` / `fe:lint` | `dm-protocol`+`ui`+`shell` 类型、零 Emoji/CSP、ESLint 0 警告 | 全部 `exit 0` |
| 前端单测实图 | `pnpm run fe:test`、`node tool/verify/verify_html.mjs` | Vitest 单测；真实 Chrome 点击截图 + 0 JS 报错 | 全绿 + 0 Error |
| Flutter 强检 | `cd mobile && dart analyze --fatal-infos && flutter test` | Dart 静态强检（含 info）与移动端单测 | `No issues found!` + 全绿 |
| 泄密与假数据 | `node tool/scan_release.mjs` | 密钥、凭证、个人配置、生产目录 fixture 与路径泄漏 | `PASS: 0 findings` |
| 独立 QA 复核 | `dao-code verify --cwd . --require-ancestor origin/trunk --max-worktrees <5|7> --cmd "<命令>" --out <产物> --report-out <json>` | 防旧包回滚与工作区超额/僵尸、验 commit/净区、重跑门禁、算 SHA-256 | `exit 0` / `RESULT: PASS` |
| `dao` 开源门禁 | `dao --root "$DAO_ROOT" oss-check` / `oss-export <dest>` | 三档边界、零硬编码路径与密钥扫描（见 `qi-ti-oss-gate`） | `findings=0` |
| 架构打包门禁 | `python3 tools/check_arch.py --all` / `--check-packaging <os>` | 分层依赖、表读写隔离、敏感帧、零业务缓存、双阶段 SHA-256 打包与白名单 diff | `exit 0` |
| 降熵死码闭环 | `check_arch.py --report-bloat` + 零引用/级联扫描 | 膨胀报表、动态导入/barrel/路由零生产引用死文件与级联探测 + 反寄养硬拦（详做法四.5） | `exit 0`（0 死码/0 寄养） |
| 业务开源隔离 | `python3 tools/export_oss.py --dry-run --verify` | 白名单导出、拒 `docx/` 与 symlink、禁闭源依赖与明文密钥 | `exit 0`（`violations=0`） |

### 二、分技术栈单文件与单函数行数标准（唯一正本）

| 技术栈类别 | 推荐健康区间 | 软告警线（~85%） | 单文件硬红线 | 单函数（推荐 / 硬红线） |
| --- | --- | --- | --- | --- |
| **1. 现代 Web / Electron 前端**（Svelte/React/Vue/TS/JS） | 200～500 行 | ~680 行 | **≤ 800 行**（纯 `.css` ≤ 1,200 行） | 60 行 / **≤ 150 行** |
| **2. 声明式跨端/原生 UI**（Flutter/SwiftUI/Compose） | 300～600 行 | ~850 行 | **≤ 1,000 行** | 60 行 / **≤ 150 行** |
| **3. 命令式原生桌面壳**（AppKit ObjC/Win32 C/Qt） | 600～1,400 行 | ~1,700 行 | **≤ 2,000 行** | 80 行 / **≤ 200 行** |
| **4. 高级语言业务后端**（Python/Node-TS/Go/Java） | 300～700 行 | ~850 行 | **≤ 1,000 行** | 60 行 / **≤ 120 行** |
| **5. C/C++ 系统底层后端**（C11/C++ 核心、底座、状态机） | 500～1,500 行 | ~1,870 行 | **≤ 2,200 行** | 80 行 / **≤ 150 行** |

**统一配套规则（7 条）**：
1. **嵌套深度**：推荐 ≤ 3 层，硬红线 ≤ 4 层。
2. **三类豁免**：自动生成代码、纯静态配置/数据表、自动化测试文件（及一次性单文件脚本、纯文档）。
3. **存量超标老文件**：禁凑数乱拆，以**棘轮门禁锁死“只降不涨”**，修改重构时顺手按职责拆清。
4. **防硬劈碎文件**：禁为凑行数把高内聚模块硬劈成 `xxx-ops` / `xxx-part2` 碎块或寄养无关函数到邻居文件（配做法四 `>95%` 擦线集群告警与反寄养伪拆分交宏观 QA 穿刺审查）。
5. **项目偏好包覆盖**：私有偏好包有更严格子集时以项目包为准，配一行一语句校验，禁横向压行。
6. **本地旧门禁倒挂对账**：想阶段与降熵开工前核本地门禁脚本是否与本 5 档正本倒挂；倒挂先报架构师对齐正本或落私有包，禁在倒挂红线上继续压行。
7. **高内聚审计白名单（`arch_line_whitelist.json`）**：单域高内聚状态机确需超项目收紧上限须登记于 `arch_line_whitelist.json`（必填：`path`、`domain`、`cohesion_rationale`、`audited_ceiling` 或 `max_lines` 如 `≤ 1,650 行`、`reviewer`、`reviewed_at`）。**硬不变量**：仅放宽经审单文件总行上限，**永不豁免单函数长度（`≤ 150 行`/对应栈红线）、嵌套 `≤ 4` 层、圈复杂度与零泄漏门禁**。**防篡改排版**：须多行美化 JSON（每 `"key": value` 独立成行，禁压单行），供 `dao-code floor-guard` Cat 3 拦截静默调大 `ceiling`/`max_lines`（`ERROR: threshold-loosened`）且 Cat 5 标改（`WARN`/`--strict` `ERROR`）。豁免自动生成码、一次性单文件脚本与纯文档。

### 三、Linux/WSL2 内存深度复核

- 涉指针生命周期、事件循环关闭回调、线程同步或 FFI 内存边界时，在 Linux/WSL2 独立 Sanitizer 目录启用 `-fsanitize=address,undefined` 复跑相关测试，ASan/UBSan 0 报错后再合入。

### 四、门禁设计五防线（防古德哈特钻空子）

1. **聚合预算**：对薄入口与核心目录同时设单文件与同前缀/目录聚合棘轮上限（如同时约束 `main.c` 与 `main*.c` 合计行数），防外溢拆分绕过。
2. **读写对称**：数据/表边界隔离同时覆盖写侧与跨层裸读（`SELECT`）；历史存量用只减不增棘轮，新增直写或裸读一律拦截。
3. **擦线集群告警**：多文件集体卡在 `>95%` 行数上限时输出健康告警，直供 `fa-code-macro-qa-audit` 宏观 QA 人眼穿刺审查。
4. **横向压行拦截**：拦截单行多声明/多语句、结构体多成员挤一行或删空行凑行数的假瘦身，配合 `clang-format` 一致性检查与 `dao-code floor-guard` `crammed-line` 文件级棘轮阻断。
5. **反寄养与降熵闭环拦截**：① diff 级由 `dao-code floor-guard` Cat 7 拦避线寄养注释（`foster-line-cap-comment`，`ERROR` 棘轮）与机械切片名（`mechanical-part-filename`，`WARN`/`--strict` `ERROR`）；② 仓级由 `tools/check_arch.py` 扫跨文件高耦合寄养函数，按域/复杂度拆；③ 降熵闭环（仅适用多轮迭代中大型工程定期联跑）：`--report-bloat` 膨胀报表 + 零生产引用死文件扫描（动态导入/barrel/路由+级联孤儿二次探测；删只测死码陈旧测试前必先迁唯一安全/生命周期断言至活测试，见 `fa-code-de-entropy-triage`）+ 反寄养硬拦；*豁免一次性原型与显式公共 SDK 导出入口*。

### 五、研发流引擎 4 项机械硬拦与阴阳豁免（`DAO-142` 正本）

仅 `yong/code-flow/config.toml` `[gate]` 启用（非研发流全关 `0/false`）：`max_active_carriages=5`（`max_active_carriages_sprint=9`）、`max_worktrees=5`（`max_worktrees_sprint=7`，`1+3/5+1 wt-qc`，禁按人放宽）、`max_integration_branches=1`、`rc_cut_train_limit=3`（`rc_cut_train_limit_sprint=5`）、`tracker_check_on_start=true`（`tracker_timeout_ms=1500`）、`s5a_merge_backlog_limit=2`、`verify_worktree_cleanup_on_finish=true`。

| 门禁 | 机械判定 | 错误码（`DAO_ERR_GATE`）与告警 |
| --- | --- | --- |
| **G1 车厢/区/支** | `start-task` 施工态：车厢 `>5`（Boss `S-*` 升 `9`）；`worktree` `prunable>0` 或非裸 `>K`（`K=5|7`，1 车次 1 共享区、禁按人/单/返修/SHA）；未合 `proj/*`/`*-int` `>1` | `[GATE1_ACTIVE_CARRIAGE_CAP]` / `[GATE1_WORKTREE_QUOTA]` / `[GATE1_INTEGRATION_BRANCH_CAP]`；第 2 条 P0 `[GATE_P0_WIP_EXCEEDED]` |
| **G2 3/5 车闸** | `start-task` 计发版后外部过 S5a 未出包 `episode` `>=3`（Boss `S-*` 升 `5`，满 5 仍拦）；同 `episode` 加车厢不拦 | `[GATE2_RC_CUT_WATERGATE]`（放行合流/发版/清理、`rework_of`、首条 P0） |
| **G3 左移查单** | `start-task`（`1500ms`）+`commit-msg`（`1.5s`，详 `fa-code-branch-issue-merge`）：`404`/`ok:false`、S5a 返修无单或仍 `NEW` 拒 | `[GATE3_REWORK_MISSING_TRACKER_KEY]` / `[GATE3_TRACKER_ISSUE_NOT_FOUND]` / `[GATE3_TRACKER_STATUS_STILL_NEW]`；离线 `TRACKER_UNREACHABLE`（`DAO_STRICT_TRACKER=1` 报 `[GATE3_TRACKER_UNREACHABLE]`） |
| **G4 积压与清区** | `start-task` 同 `episode` S5a 未合 `>=2` 拦；`finish` 合流/发版/清理验 `prunable==0` 且 `<=K`（`5|7`，submodule 用 `remove --force && prune`） | `[GATE4_S5A_MERGE_BACKLOG]` / `[GATE4_WORKTREE_CLEANUP_INCOMPLETE]`；普通编码仅 `WORKTREE_HYGIENE_WARN` |

- **7 类阴阳豁免**：① 非 Git 跳 1b/1c/4b；② 只读/设计/测审（`S0..S3`/`U0`/`U1`/`U3`/`U4`/`U4b`/`S5a`/`QA`/`QC`/`role=质检`）免；③ 合流/发版/清理（`S5b`/`S6`/`S7`/`U5`）免 G1/G2/G4a、验 G4b；④ `rework_of` 免 G1/G2/G4a、检 G3；⑤ 首条 P0（`WIP<=1`）免 G1/G2/G4a、第 2 条报 `[GATE_P0_WIP_EXCEEDED]`；⑥ Boss `S-*` 经 AI 判带 `[SPRINT_AUTH=GRANTED]` 升 `5->9`/`3->5`/`5->7`（满拦、不免 G3/G4b；C11 禁猜词，模糊语义走提示词或 `BF-868`，详 `fa-ti-revise`）；⑦ 非 `code-flow` 关。

## 做到什么算好

- 合入主干前涉及门禁全部 `exit 0`，独立 QA `verify_claims` 输出 `RESULT: PASS`。
- 0 次因漏跑对账/泄密/行数、残留死文件/级联孤儿、未迁唯一断言删旧测，或借外溢/擦线/裸读/压行/寄养钻空子返工。

## 为什么成立

多栈跨端规则繁多，靠人脑必漏；把自动化门禁与防钻空子五防线收进一张器卡，开发与 QA 共用退出码与健康告警判据，消灭「指标绿但结构烂」的盲区。

## 什么现象说明它可能错了

- 门禁频繁误报致开发者加 ignore 绕过：立刻修正门禁规则本身，禁在业务代码乱贴豁免。
- 同类缺陷复发两次仍无门禁拦住：按 `dao-ti-02` 升级沉淀为新自动门禁条款。

## 来源与继承

- 挂 `shu-code-dm-foundation` / `shu-code-worktree-merge` / `shu-code-protocol-contract` / `shu-code-ui-render-gate` / `shu-code-cli-multidevice-qa` / `shu-code-mobile-flutter-release` 下，引用 `qi-ti-oss-gate`。
- v3–v13（`DAO-089`/`092`/`DAO-094`/`100`/`142`/`144`）补 5 档行数、五防线、`verify`、4 项硬拦与 `[SPRINT_AUTH=GRANTED]`。
