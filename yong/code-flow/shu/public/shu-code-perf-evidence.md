---
id: shu-code-perf-evidence
layer: 术
mode: 固定
title: 实测驱动性能优化、方差裁决、Neutral=Revert 与废弃尝试台账术
parent: [fa-code-verify]
uses: [shu-code-minimal-highperf]
roles: [核心, 前端壳, 移动, 测试]
gates: [G-perf-measured]
use_when: 针对性能指标不达标、页面卡顿、慢查询、连接池打满或内存增长开展实测优化、基准对比与防回归护栏建设时
not_when: 日常功能开发、缺陷修复或尚未出现性能指标超标/真实慢卡瓶颈证据的常规任务（非专项性能调优闭环严禁选入卡链）
problem_types: ["未测基线凭感觉盲目优化引入复杂代码", "把处于运行方差内的微小波动当成优化成功", "改动没带来明显提升却因沉没成本舍不得回滚", "未记录失败并回滚的优化点导致下季度重复踩坑", "不看EXPLAIN ANALYZE盲目加索引或调大连接池掩盖持锁根因", "缓存键漏租户视角导致串数据或无防击穿/负缓存打崩源库"]
preconditions:
  - 已存在明确的性能 SLA/预算缺口或真实慢/卡/涨内存症状
  - 具备可在相同条件下重复执行的基线度量命令或 Profiler（合成 + RUM 视角）
  - 已有完整行为测试套件，确保优化不以牺牲正确性换速度
lifecycle: 在用
version: 2
derived_from: 继承自 fa-code-verify；完整吸收 addyosmani/agent-skills performance-optimization 与 performance-checklist（5 步流/方差裁决/Neutral=Revert/废弃尝试台账/CWV/scheduler.yield/EXPLAIN ANALYZE/连接池/缓存防击穿与负缓存）
---
# shu-code-perf-evidence 实测驱动性能优化、Neutral=Revert 与尝试台账术

## 原则

1. **严格走 `MEASURE → IDENTIFY → FIX → VERIFY → GUARD` 5 步，无基线不动码**：优化前必在可控同条件下采实测基线（合成压测/Lighthouse/查询计划 + RUM 真实用户指标），用 Profile 定位**真实第一瓶颈**而非臆测；每次只改**单一变量**（多改捆绑无法归因）。
2. **击败运行方差 + `Neutral = Revert` 铁律 + 正确性压倒指标（绑定 `G-perf-measured`）**：复测必须沿用与基线完全一致的命令、冷/热缓存态与样本数；多次重复对比变化量与运行方差（±5% 方差内涨 3% 是噪音而非收益）。裁决零含糊：
   - **显著超方差且全测全绿 → Keep**（commit 写明前后实测数）；
   - **在方差内无显著提升（Neutral）→ 立即 Revert**（沉没成本不算理由，未买到性能的代码只会永增维护债）；
   - **变慢或任何测试变红 → 立即 Revert**（靠删校验、缓强一致数据或去关键 `await` 换来的速度是 Bug 不是优化）。
3. **强制维护「废弃尝试台账（含 Kept 与 Reverted）」**：被回滚的尝试不会留在 git 历史里，下个季度或下一个 Agent 极易重踩同一死路。无论保留还是回滚，全部记入 `PERF.md` 或 PR 台账（`Idea | Baseline → Result | Verdict | Why`）。
4. **前后端高频雷区硬核排查（按据出刀）**：
   - **前端 CWV & 主线程**：目标 `LCP ≤ 2.5s`、`INP ≤ 200ms`、`CLS ≤ 0.1`；用 `scheduler.yield()` / `yieldToMain` 切分 `> 50ms` 长任务；图片声明宽高、`fetchpriority="high"` 与懒加载；路由级代码分割；先 Profile 再用 `memo`，避免滥用反伤性能；
   - **数据库 `EXPLAIN ANALYZE` 前后对账**：加索引前先抓 `EXPLAIN ANALYZE`（`rows=` 估算偏离量级先跑 `ANALYZE` 刷统计而非乱加索引；复合索引等值列在前、范围/排序列在后；低选择度稀疏值用部分索引、函数查询用表达式索引）；加完必复跑计划，**计划未变一律回滚**并权衡写入税；消灭 N+1 与无分页全表查；
   - **连接池总账**：单进程单池，严控 `instances × pool_max < db_max_connections`；设 `connectionTimeoutMillis` 快失败；耗尽时先查长事务/漏释放，弹性扩缩容用代理多路复用（pgbouncer/RDS Proxy）而非盲调大池；
   - **缓存四铁律**：仅缓“生成贵且读远多于写”的数据（绝不缓余额/权限/结账库存）；**缓存键必含全部影响结果的维度（租户/查看者/权限/语言/开关）防跨用户串数据**；明写可接受陈旧窗口、单一失效策略、淘汰策略与内存上限；热点防击穿（Request Coalescing 单飞或 `stale-while-revalidate`）+ **负缓存**（给不存在的 key 设短 TTL 防穿透，**绝不缓存源站报错**）。
5. **加防护回归（GUARD）**：为真实用户感知指标设合成 CI 预算（取中位数抗抖动）与现场 p75 告警，一旦告警回到 Step 1 重采基线。

## 执行清单

1. **MEASURE**：固定命令、环境与冷/热态采多次基线样本并记均值与方差；未达标才继续
2. **IDENTIFY**：用 Profiler / DevTools Trace / `EXPLAIN ANALYZE` 锁死单一真瓶颈（确认非猜想）
3. **FIX**：只施加 1 个针对性改动（数据库改前存计划，缓存明写键维度/陈旧窗/防击穿/负缓存/上限）
4. **VERIFY（`G-perf-measured`）**：同条件复测对比方差并跑全量行为测试——**显著超越方差且全绿则 Keep，Neutral / 变慢 / 破测一律 Revert**
5. **LOG & GUARD**：把本次（含 Revert）写入尝试台账 `PERF.md`/PR；为 Keep 项配 CI 预算或现场监控防回归

## AI 做不到的

拍板性能 SLA 目标值、权衡“缓存可接受陈旧窗口”对业务正确性的影响，以及决定是否投入数据库代理/硬件扩容成本，须由用户决定；AI 负责同条件基准采样、单变量实验、严格执行 Neutral=Revert 与维护尝试台账。

## 做法

### 一、验证裁决与尝试台账模板（`PERF.md`）

| Idea（单变量改动） | Baseline → Result（同条件+方差） | Verdict | Why（核心归因，供后来者避坑） |
| --- | --- | --- | --- |
| 列表行加 `memo` | INP `240ms → 235ms`（方差 `±15ms`） | **reverted** | 落在噪音内（Neutral=Revert），瓶颈不在行重渲 |
| 长列表虚拟化 + `scheduler.yield()` | INP `240ms → 88ms`（方差 `±8ms`） | **kept** | 消除 `>50ms` 长任务，全测全绿 |
| `orders(status)` 普通索引 | `EXPLAIN ANALYZE` 仍 `Seq Scan` | **reverted** | 支配值选择度低且拖慢写入；改部分索引 `WHERE status='failed'` 后命中 |

## 做到什么算好

- 每项合入主干的性能改动均附同条件前后实测数、超方差证明与全量测试全绿（`G-perf-measured`）。
- 零中性/未验证复杂度残留，所有保留与回滚尝试均记入台账防复试死路，关键指标配合成预算或现场监控。

## 为什么成立

未经测量的优化多半打偏真瓶颈，而舍不得回滚中性改动则是代码库永久腐化的温床；用 5 步实测、方差裁决、`Neutral = Revert` 与尝试台账，把性能优化变成可归因、可复现的科学实验。

## 什么现象说明它可能错了

- 优化合入后线上 p95 没降反升或偶发跨用户数据错乱：未测真实硬件/冷热态，或缓存键漏了租户/查看者维度，立即回滚排查。
- 团队反复提出半年前试过无效的同一优化点：缺失或未读废弃尝试台账 `PERF.md`。

## 来源与继承

- 挂 `fa-code-verify` 下，联动 `shu-code-minimal-highperf`。
- v1（Wave C）：融合 `addyosmani/agent-skills` `performance-optimization` 与 `performance-checklist` 全文核心机制。
