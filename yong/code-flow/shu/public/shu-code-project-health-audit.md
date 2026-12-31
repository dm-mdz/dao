---
id: shu-code-project-health-audit
layer: 术
mode: 固定
title: 项目代码库健康只读自检术：4 模态防噪、5 类腐化探测、有界反假绿抽查与 4 桶分流
parent: [fa-code-de-entropy-triage]
uses: [qi-code-build-gates, shu-code-floor-guard-ratchet, shu-code-security-audit-playbook]
roles: [架构, 核心, 前端壳, 移动, 串联集成, 测试, 质检]
use_when: 满 3/5 车次 S5b 封箱发版前、上线稳态巡检 M1 采真信号、重型降熵前基线摸底，或架构师/总监明令执行目标代码库只读健康体检时
not_when: 单车次日常 S4 编码、紧急热修 [tiny-hotfix]、纯聊天讨论，或需要检查 dao 流程账本健康（流程体检走 dao self-audit）
problem_types: ["跨车次累积零调用死线/孤儿桥接漏出单次 QC", "跨层不安全 libc/主键泄漏/切号未清状态/非对称守卫漂移", "静默吞错或打包/防火墙/权限开环放行", "无作用域 CSS/空载 60fps 发热或 Debug 与 Release 构建分叉", "Mock 掩盖假绿测试或行数棘轮余量耗尽", "体检时误改源码、滥开 worktree 或用格式/覆盖率指标制造噪音"]
preconditions:
  - 目标软件仓库已定位，本机可执行 dao-code project-audit（或零编译回退 python3 -I -B yong/code-flow/qi/public/tools/project_health_audit.py）
  - 目标仓库工作区干净（WT_DIRTY=0；若已有未提交改动须显式传 --allow-dirty-baseline 锁零增量）
  - 已核实与流程自检边界：本卡仅查软件项目源码/构建/设备/文档，不改 ti/ 与 dao 治理账本
lifecycle: 在用
version: 1
derived_from: 挂 fa-code-de-entropy-triage（DAO-192）；与 DAO-191 4 规范 modality_slots 1:1 对齐，复用 qi-code-build-gates/shu-code-floor-guard-ratchet/shu-code-security-audit-playbook 零抄写
---
# shu-code-project-health-audit 项目代码库健康只读自检术

## 原则

1. **硬边界与 100% 只读不变量（`WT_DIRTY=0`）**：
   - **治理体检 vs 项目体检**：`dao self-audit`（DAO-191）查跨流治理账本；本术 **`dao-code project-audit`**（DAO-192）仅属 `code-flow`，只查目标软件代码库（源码、三方/自带库、打包与权限清单、测试、实机与仓内文档），**0 触碰 `ti/` 或 `dao` 引擎 MCP**。
   - **只读铁律**：前后均用 `git -C <repo> -c core.quotepath=false status --porcelain=v1 -z -uall` 核 `wt_dirty_before`/`wt_dirty_after`/`readonly_verified`。默认脏区退出码 `2` 中止（`WT_DIRTY_BEFORE_AUDIT`）；`--allow-dirty-baseline` 仍锁 `post_status == pre_status`（漂移报 `WT_DIRTY_AFTER_AUDIT` 退 `2`）；`--json-out`/`--md-out` 落 `--repo` 内报 `ERR_OUTPUT_INSIDE_TARGET_REPO` 退 `2`。**体检期禁改、格式化或提交 `--repo`**。退出码：`0` 干净（`Act on==0`），`1` 含 `Act on>=1`（`--strict` 含 `Consider>=1`），`2` 工具/脏区失败。
2. **4 规范模态防噪门控（对齐 `yong/code-flow/config.toml`）**：
   - 全部探针严格绑定 4 个规范 `modality_slots`：**`backend_cli`、`ui_visible`（别名 `ui`）、`device_hw`（别名 `hw_device`）、`docs_rules`**（所有 JSON 输出归一为 4 个规范键名）。默认 `--modality auto` 按仓内实体目录/配置自动启用并把未命中模态记入 `modalities_skipped[]`，严禁跨模态误报或造第 5/6 碎模态；缺真机硬件标 `BLOCKED_HW`，禁伪造通过。
   - 仓级差异（自定义接缝清单、状态清理注册表、防火墙/签名清单、真机探针命令）通过可选仓内适配器 `.dao-project-audit.toml` 声明，保持公有规则卡 100% 项目中立。
3. **5 类真实代码腐化（`ROT1..ROT5`）+ 有界反假绿与注释矛盾扫描**：
   - 专捕跨车次累积病灶：`ROT1_DEAD_WIRE_ORPHAN`（零生产调用方导出/桥接孤儿）、`ROT2_BOUNDARY_STATE_DRIFT`（含自带库非线程安全 libc、自增主键泄漏、漏切号清理钩子、非对称守卫）、`ROT3_SILENT_SWALLOW_FAIL_OPEN`（静默吞错、开环打包/缺防火墙或权限清单、`pipefail` `SIGPIPE`）、`ROT4_UI_THERMAL_BUILD_DIVERGENCE`（无作用域 CSS、空载 60fps 发热、Debug/Release 分叉）、`ROT5_FAKE_GREEN_RATCHET_EXHAUST`（Mock 假绿测试、棘轮余量 `<10L` 或 `>95%`）。
   - **P0 有界故意破坏抽查（`--seams-budget 5..10`，默认 `8`）**：默认 `--spot-check-mode plan-only` 零改码输出排序 `spot_check.plan[]`；按需显式 `--spot-check-mode sandbox` 将目标快照拷贝至 `--repo` 外的**外部 `mkdtemp`（`tempfile.TemporaryDirectory()`）沙箱（消耗 `0` 个 `git worktree` 配额、单接缝超时 `<=30s`、`finally` 必清理）**逐接缝注入 1 行语义破坏并跑声明单测——破坏后测试仍绿即报 P0 **`FAKE_GREEN_MOCK_MASKED`**。
   - **P1 注释矛盾扫描（`comment-sicko`）与 P2 可选桌面探索**：P1 扫描与紧邻源码矛盾的断言注释（如宣称 `thread-safe`/`locked`/`never null` 却未加锁或未判空）报 **`COMMENT_CODE_CONTRADICTION`**；P2 `--enable-bombadil` **默认关闭**，仅桌面 `ui_visible` 显式启用做有界 CDP 探索（明示不覆盖原生移动端与多机集群）。
4. **强制 4 桶分流与 5 项硬排除（防放任也防画蛇添足）**：
   - 每条发现须归入唯一 1 桶再行动：**`Act on`**（真病灶，按活跃期进 `S0` 待排池禁塞 `ACTIVE` 在途车、稳态期进 `shi-code-maint-loop` M3/M4、触 5 红线升 `shi-code-de-entropy`）、**`Consider`**（设计权衡记 `PROJECT_GOALS.md`/白板，0 自动改码）、**`Noted`**（低影响观察项仅留报告账本）、**`Dismissed`**（误报或有意不变量记 `.dao-project-audit-dismissed.json` 消噪）。
   - **5 项硬排除（输出至 `exclusions_enforced[]`，永不违背）**：① `EX1_NO_STYLE_FORMAT_LINT`（禁做格式/空白/导包排序）；② `EX2_NO_ARBITRARY_COVERAGE_PCT`（禁设任意行覆盖率配额）；③ `EX3_NO_UNTOUCHED_DRY_REFACTOR`（禁对未触及稳定代码提推测性 DRY 重构）；④ `EX4_NO_UNBOUNDED_MUTATION_FUZZ`（禁全仓无界变异/长时模糊测试，深模糊留 `shu-code-security-audit-playbook`）；⑤ `EX5_NO_WRITES_DURING_AUDIT`（禁体检期写目标工作区）。

## 执行清单

1. 核对触发场景（S5b 封箱前 / 稳态 M1 / 降熵基线 / 明令体检）与 `--repo` 工作区干净（`WT_DIRTY=0`），输出路径必须置于 `--repo` 之外
2. 运行 `dao-code project-audit --repo <dir> --modality auto --seams-budget 8 --spot-check-mode plan-only --json --json-out <tmp>/audit.json`（需实跑反假绿时改 `--spot-check-mode sandbox`，严禁私建 `git worktree`）
3. 核查返回 `schema_version=="dao-code-project-audit-v1"`、`readonly_verified==true`、`wt_dirty_after==false` 与 `exclusions_enforced` 含全部 `EX1..EX5`
4. 逐条按 4 桶（`Act on / Consider / Noted / Dismissed`）完成定性分流：活跃多车期 `Act on` 仅入 `S0` 待排池禁塞 `ACTIVE`；稳态期进 `shi-code-maint-loop` M3/M4；触 5 红线转 `shi-code-de-entropy`
5. 遇 P0 `FAKE_GREEN_MOCK_MASKED` 或 `ROT1..ROT5` 实锤，留存 `{fingerprint, file, line, repro_cmd}` 证据交下游建单，误报登记 `.dao-project-audit-dismissed.json`

## AI 做不到的

在体检期绕过只读守卫修改目标仓、替用户裁决 `Consider` 桶架构权衡、在缺真机时将 `device_hw` 标为通过，或把 `Act on` 项偷塞进 `ACTIVE` 在途车，须报架构师或用户拍板。

## 做法

### 一、标准命令与 JSON 信封（`dao-code-project-audit-v1`）

```bash
# 默认只读体检（plan-only 反假绿，零写盘、零 worktree 占用）
dao-code project-audit --repo <dir> --modality auto --seams-budget 8 --spot-check-mode plan-only --json --json-out <outside>/audit.json

# 按需启外部 mkdtemp 沙箱实跑 5-10 条关键接缝反假绿（零编译回退同等支持 python3 -I -B yong/code-flow/qi/public/tools/project_health_audit.py）
dao-code project-audit --repo <dir> --modality all --seams-budget 8 --spot-check-mode sandbox --json --json-out <outside>/audit.json --md-out <outside>/audit.md
```

- **信封键**：`{ok, schema_version, repo, head_sha, wt_dirty_before, wt_dirty_after, readonly_verified, modalities_run[], modalities_skipped[], modality_detection_evidence{}, exclusions_enforced[], summary:{p0,p1,p2,fake_green_seams,comment_sicko_hits,ratchet_near_cap}, findings[], buckets:{"Act on":[],"Consider":[],"Noted":[],"Dismissed":[]}, spot_check:{mode,budget,tested,plan[],fake_green[]}, triage_counts:{act_on,consider,noted,dismissed}}`。

### 二、4 规范模态探针速查表

| 模态槽位 | 覆盖腐化类 | 核心只读探针 |
| --- | --- | --- |
| **`backend_cli`** | `ROT1/2/3/5` | 零生产调用方导出/IPC 孤儿；源码+自带库非重入 libc；自增主键泄漏与守卫对称；静默吞错/开环打包/防火墙签名/`pipefail` SIGPIPE；棘轮 `<10L`/`>95%`；`comment-sicko` |
| **`ui_visible`** | `ROT1/2/4` | 零调用状态仓与零监听跨端事件桥；100% 切号状态清理钩子登记；无作用域 CSS、`z-index` 与空载 60fps 发热动画；i18n 对齐与 `title` 冲突；`comment-sicko`；可选 `--enable-bombadil` |
| **`device_hw`** | `ROT3/4` | 真机空载/忙时 CPU/帧率/温升（缺硬件 `BLOCKED_HW`）；原生表面/解码器销毁与系统权限/防火墙预检；Debug vs Release 构建分叉；退出后 0 孤儿进程/陈旧锁 |
| **`docs_rules`** | `ROT2` | `README`/`CONSTRAINTS`/ADR 失效 `file:line` 与符号引用；文档阈值与实时门禁脚本冲突；失效 CLI 参数说明 |

## 做到什么算好

- 每次体检 `readonly_verified=true`、`WT_DIRTY=0`、`0` `git worktree` 消耗、5 项硬排除齐全，全部发现完成 4 桶分流且 0 偷塞在途车。

## 为什么成立

单车次测试只盯局部改动，跨车次死线、边界漂移、假绿测试与构建分叉会悄悄累积；用 4 模态只读体检配合有界沙箱抽查与 4 桶分流，能早发现真病灶且不制造噪音。

## 什么现象说明它可能错了

- 体检修改了目标仓文件、在 `--repo` 内写报告、对无 UI/无设备仓报无关噪声，或把 `Noted`/`Consider` 项直接改码提交：立即中止并按原则 1–4 纠偏。

## 来源与继承

- 挂 `fa-code-de-entropy-triage`，复用 `qi-code-build-gates`、`shu-code-floor-guard-ratchet`、`shu-code-security-audit-playbook`；v1（DAO-192）。
