---
id: shu-code-security-audit-playbook
layer: 术
mode: 固定
title: 确定性安全审计覆盖台账、三态裁决、沙箱提级与五大攻击面手册术
parent: [fa-code-redteam]
uses: [shu-code-agent-sandbox, shu-code-protocol-contract, qi-code-build-gates]
gates: [G-sec-coverage-ledger, G-sec-verdict-schema]
roles: [质检, 红队, 核心]
use_when: 对代码库、核心模块或发版产物开展系统化安全审计、STRIDE 威胁建模、供应链安装脚本审查或深水区漏洞狩猎时
not_when: 纯静态样式/文案调整、无信任边界跨越的内部重构或常规单元测试编写
problem_types: ["口头宣称已审auth实则漏掉核心边界", "把未实证猜测标成高危或给needs_validation硬贴严重度", "Hunter吃光预算致盲区Critic与反驳Verifier被跳过", "审阅者执行目标代码污染宿主或经符号链接反噬提级目录", "漏查C11内存FFI/Local IPC凭证/取消孤儿/衍生副本ACL漂移/依赖postinstall脚本"]
preconditions:
  - 已明确目标仓库绝对路径、待审 commit ref（含是否 dirty）、运行档位（quick/standard/deep）与作用域
  - 具备 OS 级只读隔离沙箱（无外网、空 allowlist env、只读目标/工具链、仅写独立 scratch/）与 `dao-code audit-check`
  - 已读取历次 `coverage-ledger.json` 与 `findings.json`（如有）并核实当前源码变化
lifecycle: 在用
version: 1
derived_from: 继承自 fa-code-redteam；融合 cloudflare/security-audit-skill（覆盖台账/三态裁决/独立反驳验证器/沙箱父控提级/5大深水区攻击面）与 addyosmani security-checklist（STRIDE/破坏性路径/Install-Script Gate/OWASP 2025 & LLM），直连纯 C11 `dao-code audit-check`
---
# shu-code-security-audit-playbook 安全审计覆盖台账、三态裁决与五大攻击面术

## 原则

1. **先建确定性覆盖台账 + 预算先留 Critic/Verifier（绑定 `G-sec-coverage-ledger`）**：按 `surface::boundary::subsystem::attack_class`（可选 `lifecycle`）建立确定性 `coverage-ledger.json`（状态机严守 `planned / not_applicable / out_of_scope / deferred / in_progress / blocked / covered / candidate`，重派只追加 `attempts` 归档，跨次保留 `prior_status`）。预算扣除铁律：**先扣侦察 + 每波后 Post-Wave Critic + 独立 Final-Clean Critic + Verifier 预留（约余额 30%），Hunter 绝不侵占验证与盲区审计额度**；无足够预算立即停跑标 `incomplete`，绝不把口头“已审 auth”或静默截断当完整覆盖。
2. **三态严格互斥裁决 + 独立反驳验证器（绑定 `G-sec-verdict-schema`）**：每条发现按稳定 `fingerprint` 归入三态之一并由**未参与狩猎的独立 Verifier 专司反驳**：
   - **`confirmed`**：源码链完整 + 沙箱最小本地实证 + `overall_severity <= impact.score`；
   - **`needs_validation`**：决定性事实在仓外（如部署策略/缺失沙箱能力），**严禁标任何 `severity` 字段**，必填 `blockers` 与可执行非破坏性 `validation_plan.{local,deployment}`；
   - **`rejected`**：源码或控制已反驳，**保留 `fingerprint` 与 `reason`** 防复跑重踩。
   终审阶段（Phase 5）若将记录实质升级或改根因/严重度，须交第三独立验证器复核；落盘后以纯 C11 **`dao-code audit-check --ledger <file> --findings <file> --json`** 硬校验 0 违规。
3. **OS 沙箱隔离 + 父进程 FD `no-follow` 提级**：只读审源码；凡运行目标构建/测试/解析，必在无外网、空 allowlist env、只读目标、仅写独立 `scratch/` 且限 CPU/内存/时长沙箱内执行，用哑主体与假凭据，绝不触碰线上或共享环境。父进程预先持有非继承目录 FD，待沙箱退出后逐项校路径（拒 `..`/绝对路径/符号链接）→ `no-follow` 打开 → `fstat` 验常规文件且 `nlink==1` 且不超字节上限 → 拷贝后再 `fstat` 防 TOCTOU 替换，严禁通配或递归拷贝 `scratch/`。
4. **覆盖五大深水区攻击面 + STRIDE / Install-Script Gate / OWASP 2025 & LLM**：开工 5 分钟先按信任边界画 STRIDE 与 Abuse Cases；依赖引入先执行 **Install-Script Gate**（首装必 `--ignore-scripts` 或 `strictDepBuilds: true` 审清脚本源码与单锁文件边界再放行）；破坏性路径操作必 `realpath` + `relative`（区分 `..` 与合法目录 `..cache`）+ `MIN_DEPTH` + 所有权与 TOCTOU 防护。

## 执行清单

1. 明确档位（`quick`/`standard`/`deep`）、作用域与预算预留（先锁 Critic 与 Verifier 额度），读历次账本并初始化 `coverage-ledger.json`
2. 按信任边界做 STRIDE + Abuse Cases，对照下方五大深水区攻击面分配独立 Hunter 单元，每波后跑 Post-Wave Critic 与收官 Final-Clean Critic
3. 将全部候选按稳定 `fingerprint` 交独立反驳 Verifier 在 OS 沙箱最小实证，严格按 `confirmed` / `needs_validation`（禁标严重度）/ `rejected`（留指纹与反证）归类；实质升级交第三验证器
4. 运行 `dao-code audit-check --ledger <ledger.json> --findings <findings.json> --json` 校验 0 违规（通过 `G-sec-coverage-ledger` 与 `G-sec-verdict-schema`）
5. 核验依赖 **Install-Script Gate**（单锁文件、先禁脚本审源码）与 OWASP Top 10:2025 / LLM Top 10（模型输出视不可信、权限强制在代码而非 Prompt）
6. 仅基于校验通过的最终 JSON 生成报告（禁在文字中篡改裁决或给 `needs_validation` 贴严重度），给出最小有效源码修复方案

## AI 做不到的

确认仓外部署控制（代理头/云 IAM/网络拓扑）、授权接受中低危风险或批准第三方依赖生命周期脚本放行，以及拍板架构级重构修复，须由用户决定；AI 负责建台账、沙箱最小实证与结构化校验。

## 做法

### 一、五大全栈深水区攻击面速查表（直击 C11/Electron/Flutter/RPC/SQLite）

| 攻击面 | 高危必查核弹点（逐项对照源码） |
| --- | --- |
| **1. C11 / FFI / Binary** | 越界读写（OOB）、整数溢出/截断、单位混淆（字节 vs 元素数）、UAF/观察者排干、FFI 长度与所有权跨界错配或异常 unwind、动态库搜索路径与验证-映射 TOCTOU |
| **2. RPC / Messaging** | “内网/Internal ≠ 鉴权”、Schema 合法 ≠ 资源权属合法（IDOR）、信封主体与载荷主体冲突、流式连接仅首包鉴权漏逐条鉴权、乱序过期消息覆写新状态、Ack 与落盘错序 |
| **3. Desktop / Mobile / Local IPC** | Deep-link / 自定义协议劫持、Webview 导航跨 Origin 后 Bridge 越权、Unix Socket/命名管道缺 OS 对端凭证鉴权（`SO_PEERCRED`/UID）、提权 Helper 混淆代理人、登出/切号后本地缓存与 DB 残留 |
| **4. Resource Exhaustion / DoS** | 认证前重开销计算/分配、压缩炸弹与正则回溯放大、客户端取消后服务端孤儿任务不停、批量聚合绕过单对象限额、毒消息导致队列队头阻塞 |
| **5. Data Isolation & Lifecycle** | 仅含 `tenant_id` 字段 ≠ 隔离、复合键/缓存键漏租户、搜索索引/缓存/日志/导出**衍生副本 ACL 漂移**、软删除查询绕过、恢复备份重现已删数据或已撤权限 |

### 二、`dao-code audit-check` 硬校验入口

```bash
dao-code audit-check --ledger coverage-ledger.json --findings findings.json --strict --json
```

## 做到什么算好

- 覆盖台账 0 未覆盲区、Critic 与 Verifier 预算全额落实，经 `dao-code audit-check` 0 违规（`G-sec-coverage-ledger`、`G-sec-verdict-schema`）。
- 每条 `confirmed` 均有最小本地实证且 `overall <= impact`，`needs_validation` 0 严重度且带精确阻断与计划，`rejected` 留指纹防复跑。
- 五大攻击面、Install-Script Gate 与 OWASP 2025/LLM 关键项全量扫清，报告与 JSON 100% 一致。

## 为什么成立

传统安全审查常陷入“挑几个显眼漏洞就宣称安全、拿猜测当高危、忽视 C11/IPC/衍生副本与依赖脚本”的误区；确定性覆盖台账 + 独立反驳验证 + 沙箱父控提级 + 纯 C11 `audit-check` 机检，才能把安全审计变成可复现、可防漏、不反噬宿主的工程闭环。

## 什么现象说明它可能错了

- 报告出现大量“缺少某最佳实践”却无真实信任边界与受损主体：违背边界实害原则，立即降为硬化建议或驳回。
- 审计漏掉未扫描模块却宣称全库安全：未跑 Post-Wave/Final-Clean Critic 或未用 `dao-code audit-check --strict` 拦停 `planned` 单元。

## 来源与继承

- 挂 `fa-code-redteam` 下，联动 `shu-code-agent-sandbox`、`shu-code-protocol-contract`、`qi-code-build-gates`。
- v1（Wave C）：融合 `cloudflare/security-audit-skill`（10 份原文）与 `addyosmani/agent-skills` `security-checklist.md`，并接入纯 C11 `dao-code audit-check`。
