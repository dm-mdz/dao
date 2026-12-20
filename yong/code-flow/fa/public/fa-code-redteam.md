---
id: fa-code-redteam
layer: 法
mode: 固定
title: 独立冷盲红队、覆盖台账三态裁决、防降标与设计漂移审计法
parent: [dao-code-truth]
uses: [shu-code-security-audit-playbook, shu-code-floor-guard-ratchet, shu-code-protocol-contract, shu-code-agent-sandbox, shu-ti-blind-review]
gates: [G-redteam-verdict, G-floor-guard]
roles: [质检, 红队]
use_when: 分期收官封版前、核心状态机/并发/安全边界/代理鉴权/RPC 协议大改后，需要独立深水区排雷、校验安全覆盖与三态裁决、拦 Diff 降标及审设计-代码漂移时
not_when: 纯静态文案拼写修改或无逻辑变动的配色微调
problem_types: ["施工工头缩窄验收范围导致核心链路漏测", "口头宣称已审但漏面且无覆盖台账", "把未实证猜测硬标高危或给needs_validation贴严重度", "开发偷删断言加消音注释绕过门禁", "实现偏离设计正本却无双向漂移巡检", "红队与开发多轮拉锯死循环"]
preconditions:
  - 制作方已完成自查与基础单测，且待审分支已过 `dao-code floor-guard`
  - 总控已从 PRD / 用户核心价值直接推导出独立验收清单并下发
  - 已启动与制作方物理隔离的零上下文只读红队会话（条件允许优先异构模型）
  - 待审源码、设计正本、协议 Schema 与活运行态日志均可直接读取
lifecycle: 在用
version: 5
derived_from: 继承自 dao-code-truth；在 v4 基础上融合 cloudflare/security-audit-skill（覆盖台账/三态裁决/独立反驳验证器）、addyosmani floor-guard 与 google/egm egm-drift-report，接入纯 C11 `dao-code audit-check` / `drift-check` / `floor-guard`
---
# fa-code-redteam 独立冷盲红队、覆盖台账与设计漂移审计法

## 原则

1. **真冷盲 + 独立验收清单 + 异构优先（建议级）**：零上下文独立只读会话，只读源码、Schema、设计正本、Git diff 与真实运行态，拒收开发辩解；验收清单由总控自 PRD 直接推导下发，条件允许优先异构模型。
2. **Diff 防降标前置拦截（`G-floor-guard`）**：准入前必跑 `dao-code floor-guard --repo <dir> --base <ref> --json`（详 `shu-code-floor-guard-ratchet`），0 `ERROR` 拦停删断言/消音注释/放宽阈值/生产桩后门，`WARN` 逐条人工过目。
3. **覆盖台账 + 三态互斥裁决 + 独立反驳验证器（`G-redteam-verdict`）**：按 `shu-code-security-audit-playbook` 建 8 态覆盖台账并交独立 Verifier 裁定互斥三态——**`confirmed`**（本地实证 PoC 且 `overall <= impact`）、**`needs_validation`**（**严禁标严重度**，必列 `blockers` 与 `validation_plan`）、**`rejected`**（留 `fingerprint` 与 `reason`）；收口跑 `dao-code audit-check` 0 违规。
4. **设计-代码双向漂移审计**：封版前跑 `dao-code drift-check --doc <doc> --repo <dir> --json` 校验路径/行号/符号锚点，并人工核查 4 类语义漂移（Missing Features / Incomplete Models / Logic Shortcuts / Arch Divergence）与反向漂移，仅报差异落 `{YYYY-MM-DD}_DRIFT_REPORT.md`。
5. **严守 `≤ 2` 轮闭环 + P1 未决升级**：遵 `shu-ti-blind-review`——R1 去重缺陷表 → 原开发根因修并固化 PoC 回归测 → **交回原红队**用同 PoC 复跑归零完成 R2；R2 后低级入尾项，未决 P0/P1 或改架构停推报用户 `A/B/C`。

## 执行清单

1. 总控从 PRD/核心价值推导下发独立验收清单，新开零上下文只读红队（优先异构模型，建议级）
2. 跑 `dao-code floor-guard --repo <dir> --base <ref> --json` 核验 0 `ERROR` 且逐条复核 `WARN`（通过 `G-floor-guard`）
3. 按 `shu-code-security-audit-playbook` 建覆盖台账、扫五大攻击面与 5 类高危实害（契约线缆/身份越权/双状态锁/本地代理路径/C11 并发），交独立反驳 Verifier 落三态裁决并跑 `dao-code audit-check` 0 违规（通过 `G-redteam-verdict`）
4. 跑 `dao-code drift-check --doc <design.md> --repo <dir> --json` 并按 4 类语义漂移审完设计正本 vs 源码，仅报差异落盘漂移报告
5. 将确认 P0/P1 入台账交原开发根因修复并固化 PoC 回归测，交回**原红队**执行 R2 同 PoC 归零复核
6. R2 后 0 P0/0 P1 签发 `PASS`；低级入报告收口，未决 P0/P1 或架构分歧立刻停推报用户 `A/B/C`

## AI 做不到的

决定豁免未闭 P1 风险、裁定设计-代码漂移以改代码还是改文档为准、拍板推翻既有架构重构，以及批准推送主干，须由用户决定。

## 做法

### 一、红队三工具机检与 5 类深水区攻击面速查

```bash
dao-code floor-guard --repo <dir> --base <ref> --json
dao-code audit-check --ledger coverage-ledger.json --findings findings.json --strict --json
dao-code drift-check --doc <design_doc.md> --repo <dir> --json
```

| 攻击面 | 必查要点 | 对应术卡 |
| --- | --- | --- |
| 1. RPC 契约与真线缆 | 实发路由、字段名、单层错误信封、敏感帧（`0x04`）与 string ID 类型 | `shu-code-protocol-contract` |
| 2. 身份归属与双状态锁 | `conv_id` 属主越权；安全锁与业务态正交且安全锁恒优先 | `shu-code-protocol-contract` |
| 3. 本地代理与沙箱隔离 | Origin/CSRF 令牌、`realpath`+`relative` 防穿越、Install-Script Gate | `shu-code-agent-sandbox` / `shu-code-security-audit-playbook` |
| 4. C11/FFI/IPC/DoS/数据 | OOB/UAF/FFI 跨界、Local IPC 对端凭证、取消孤儿、衍生副本 ACL 漂移 | `shu-code-security-audit-playbook` / `shu-code-dm-foundation` |
| 5. 设计-代码双向漂移 | `drift-check` 路径/行号/符号 + Missing/Incomplete/Shortcut/Divergence 4 类语义 | 本法 + `egm-drift-report` |

## 做到什么算好

- 重大分期 100% 过独立清单 + `dao-code floor-guard`（`G-floor-guard`）+ `dao-code audit-check`（`G-redteam-verdict`）+ `dao-code drift-check` 四重硬核验。
- P0/P1 缺陷全部在合入主干前以真实 PoC 拦截、根因修复并固化回归测，严格 ≤2 轮收口或升级。

## 为什么成立

物理隔离若缺覆盖台账会漏面、缺三态硬检会误报、缺 `floor-guard` 会放过改考卷、缺 `drift-check` 会让设计与源码越走越远；将冷盲红队与三道纯 C11 机检门禁绑定，才能稳定刺破制作方盲区。

## 什么现象说明它可能错了

- 红队通篇报命名风格或照搬施工简报过关：未锚定总控独立清单与覆盖台账，立即纠偏。
- R2 同一批 P1 仍未归零：开发仅做表层补丁，立即停推升级用户审视架构。

## 来源与继承

- 挂 `dao-code-truth` 下，联动 `shu-code-security-audit-playbook`、`shu-code-floor-guard-ratchet`、`shu-code-protocol-contract`、`shu-code-agent-sandbox`、`shu-ti-blind-review`。
- v5（Wave C）：接入确定性覆盖台账、三态裁决与独立反驳验证器（`dao-code audit-check`）、Diff 防降标（`dao-code floor-guard`）、设计-代码双向漂移审计（`dao-code drift-check`）与反合理化表。
