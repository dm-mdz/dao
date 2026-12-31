# code-flow（软件研发流）

`code-flow` 是 `dao 0.2.1` 下的软件研发业务流（与 `video-flow`、`novel-flow`、`ops-flow`、`theme-flow` 五流并行，共用 `ti/` 体层与 C11 `dao` 引擎）。跨业务通用的三要素、3×3 继承、框架加锁、两块水位表、甜点双模式并发（常态 `≤ 5`/看板 `≤ 7`，明批冲刺 `≤ 9` 自动回落）与双通道规矩，以仓顶 [README.md](../../README.md) 与 [ti/skill/dao/SKILL.md](../../ti/skill/dao/SKILL.md) 为正本。

- **技能入口**：[skill/code-flow/SKILL.md](skill/code-flow/SKILL.md)。
- **零外依纯净本机可用**：无外部问题单服务器或私有项目包时，自动按 `shi-code-pack-default` 降级使用 `dao` 内置本机账本跑通全链路。

---

## 核心工作法（大白话速览）

1. **想阶段（S0–S3）：白板封版 + 架构四表 + 禁跳审互斥设计审**
   - 多轮探讨建项目专属白板去重归位，**经用户确认封版后**才派独立 `领域架构师` 出白底 `.html` 原型、S1–S2 架构四表与跨端对等表（`shu-code-four-tables-parity`）、`W0` 共享契约与《业务链路装配表》（禁薄主控自写浅表大纲代设计岗）。
   - **禁草稿/半截乱审，更禁 跳审直交**：大型任务在锁点①②③定稿交用户前各过 1 次互斥独立审；中型合①②审，**中大型任务与全部 `S5b` 列车均须过 S3 独立 QA 锁点③ 4 项矩阵审（禁开测前跳过、禁事后追认）**；小型任务（`≤ 2` 文件）与轻通道（`2–8` 文件，禁引擎/顶层契约/跨端状态机）均须 10–30 行简设并过 S3 前置合审 + S5 收尾独立审（仅 3 类零行为变更免审，详 `shu-ti-blind-review`）。
2. **做阶段（S4–S7）：出版本 × 第 X 车次 × A/B/C 车厢（唯一正本 `fa-code-batch-train`）**
   - **三层正式分支 ↔ 三档版本 1:1 与 5 步双关**：`main`（唯一源码升版窗口，老板拍板 `trunk` 合入升源码打 `vX.Y.Z` Tag，禁 `proj`/`trunk` 擅升，详 `shi-code-team-release`）← `trunk`（唯一预发布候选打 `vX.Y.Z-rc.N`，接 `fix/<单号>` 小修与已过 `S5b` 反合）← `proj/<name>`（**1 项目 1 共享开发支**，仅内测标 `-dev`/7位SHA，禁叫 `rc`/拼多层后缀，共享 `git worktree` 不算分支层）。**1 车次 = 1 共享区（短命 ref 直合，上限 `5/7`，禁按人/单/返修/SHA）**，白名单共享编译、0 车内微支，过祖先与 QC+QA 双关单写合干（`shu-code-worktree-merge`）；内网 RC 守 4 锁，`[tiny-hotfix]` 守 `shu-ti-boundary-whitelist`。
   - **满 3/5 车次出版本、项目内并发小快轨与审研流水线并发（`DAO-181`）**：单车次 `≤ 25` 文件（`1–3` 核心 P1 + `0–3` 待办 P2，无待办不造任务），开工封车（仅 P0 `WIP ≤ 1`、`pre-S5a` Event B 前移或同 `proj/<name>` 独立 Sidecar 小快轨 Event F 旁路，含 Entry 1 QC 小单直通与 Entry 2 在途老板小需求，`counts_toward_seal=false` 零跳审，详 `fa-code-batch-train`/`shu-ti-dynamic-scheduler`）；`proj/<name>` 常态满 `3` 车次（明批超长 `5` 车次自动回落）封箱出 1 版，无耦合车次直并发；交不可变 `<commit_sha>` 进只读 QA 后不干等（凭单号推下波次+预热缓存、R1 折入 R2 收敛）且服务重启主控自动 1 趟自检补唤；新问题按 `shu-code-rc-pipeline-verify` 3 问分流。
   - **三层治理、四档体量、三池独立边界、吞吐为主与常驻 WT 原地复用（`DAO-176`/`191`/`S1230-175605`/`S1230-180343`）**：薄主控守四锚点闭环禁纯路由；四档体量按微型（`1–2f && <=50L`）、小型（`3–8f` 或 `>50L`）、中型、大型精准分流（微/小锁 `<commit_sha>` 后可 QC ∥ QA 并行并经合干前 QA 阶段 B 测试完备性终核）；第三层严分**开发蜂群池 / 测试蜂群池 / 只读 QA 蜂群池**三池边界独立（天然零自测零自审，绝不混池）；**以单位时间过 QC+QA 双关有效吞吐 + 有效任务并发 + 交付周期为主指标、按队列准入与物理硬闸调度（0 百分比占用目标、绝不造假活；第 N 车进只读 QC/QA 即在 `≤5` 帽内开第 N+1 车 WT 让空闲开发发车，常态槽合完切最新主线+`git clean -fd`+删已合临时分支原地复用护 SSD，仅冲刺 `7->5` 缩容或退废弃分支才 `remove && prune`）**；支持 `dao self-audit` 与按流 `modality_slots`（`["ui_visible","backend_cli","docs_rules","device_hw"]`）。
   - **引擎四道硬门禁与 S5 双核验收**：进 `做`/`S4` 验 `design_artifacts`（或独立小型任务 `brief_design`）、排期与规模独立防降档（`expected_scale`/`parent_task`/`rework_of`/同 `episode` 门禁历史最高体量硬拦 `SCALE_DOWNGRADE_BLOCKED`，特例降档凭 5 重绑定 `scale_override_ref=S-*` 并在 `status`/`trace` 标红）、红区满 5 次拦新开 `start-task`、交付核 `deliverable=true` 并回显 `delivery_receipt`；`S5a`/`S5b` 终审增核测试交付**覆盖完整性（对齐 S3 矩阵 `done/total`）与多次运行稳定性（关键路径 `≥ 3` 次连续通过）**双核硬项。
   - **`code-flow` 4 项机械硬拦（`DAO-142`）**：在 `yong/code-flow/config.toml` `[gate]` 启用 Gate 1（活跃车厢/worktree/唯一未合集成分支）、Gate 2（满 3/5 车次未出包水位闸）、Gate 3（`start-task`+`commit-msg` 1.5s 左移实时 Tracker 核验）与 Gate 4（S5a 未合积压与合流后工作区清理核销），配 7 类阴阳防误杀豁免表（正本见 `qi-code-build-gates` 做法·五与 `fa-code-branch-issue-merge`）。
3. **测试（QC）与审计/质检（QA）彻底分离**
   - **测试岗（`shi-code-team-test`）**：S3 前置核心用例，S5 承接产后一致性整机，按 `S5a` 车次定向 L2b 集成与 `S5b` 列车全端 L3 验收（多步 GUI 批跑拼图审图、实景六必测、高观测故障注入、OS 冷启 4 项、基准端并排双图核销、空载 `< 1%`、`doubles=none` 封版，详 `fa-code-verify`、`shu-code-e2e-penetration`）推进，多物理机按设备并发分片、测完即释（`shu-code-cli-multidevice-qa`），合入 RC 前加挂 `<10–30s` 真机老坑门禁棘轮（`shu-code-floor-guard-ratchet`，绝不替代 `L3-live`），跨机单机受限即时隔离报阻，域内缺陷第 1 轮直通对应架构师。
   - **审计/质检岗（`shi-code-team-qa`）**：首选常驻独立 QA 执行 `Clean Fresh Session`（留全局红线、同单 R2 禁二次 Clean；质总下场同守 Clean 与 A-5 零自审）；执行 `S5a` 车次代码审与 `S5b` 发版前整机终审（专查跨车次胶水/死码/配置漂移/打包与开源泄密），均按 `shu-ti-blind-review` 分级裁决、只拦真 P0/P1、P2 放行、禁评无基准口味。
4. **4 类作业场景统一挂载**：总入口 `shi-code-workflow` 按场景分流——① 常规研发（`think-flow` → `exec-flow`）；② 紧急热修（`shi-code-hotfix`，唯一 P0 插队 `WIP ≤ 1`，保留 H5 独立核对）；③ 架构重构降熵（`shi-code-de-entropy`，独占 `XL` 写栅栏不冻无冲突测试）；④ 日常维护巡检（`shi-code-maint-loop`，活跃多车次期产出回流 S0 池，稳态期自治清扫）。
5. **表 A/B 透明进度与 5 节点双行看板播报**：常规研发开工与跨大阶段晒**表 A（严格 `S0..S7` 8 行禁合行，`S5` 格内标 `1. S5a / 2. S5b`，豁免行原位标「免：原因」）**与**表 B（第 X 车次与 A/B/C 车厢明细）**，配合薄主控 5 节点双行看板播报（`shu-ti-dynamic-scheduler`）与汇报确认/按上限自动推进双模式（达到约定上限或遇不可逆操作即停手请示）。
6. **交付亲验、原话穿透、双向核销与 6 类高爆面防线（`DAO-180`/`DAO-181`）**：交付前主控按 `shu-ti-acceptance-terms` 亲验；AI 电报体英文仅限元数据/回执，人类原话按三包 1 号槽全链中文透传（缺停），守 P0 禁画蛇添足与 QA 双向核销（`GOLD_PLATING_SCOPE_CREEP`/`MISSING_VERBATIM_INTENT`）；**文件+全栈影响面双零重叠**，6 类共享高爆面（前/后/数/协/建/设）禁入小快轨、二级 3 行自检、全栈静态门禁与 QA `UNAPPROVED_BLAST_RADIUS` 否决；选卡固定 `select-chain`、创新 `search`。

---

## 目录与卡库全景

| 目录 | 定位与核心卡片 |
| --- | --- |
| `dao/{public,protected,private}/` | 4 张研发根道：`dao-code-truth`、`dao-code-lifecycle`、`dao-code-hygiene`、`dao-code-arch` |
| `fa/{public,protected,private}/` | 15 张阶段方法卡（含流水线与出版本流程 `fa-code-batch-train`、深析、评审、降熵分诊 `fa-code-de-entropy-triage`、并发拆车厢、提单钩子、排障、验证、冷盲红队、宏观质检、洁净发布、开源发布 `fa-code-oss-release` 等） |
| `shu/{public,protected,private}/` | 27 张工程技法卡（含跨项目设备租借 `shu-code-device-lease`、架构四表 `shu-code-four-tables-parity`、实景渗透 `shu-code-e2e-penetration`、固定工作区与 5 步双关 `shu-code-worktree-merge`、C11 底座、单真相源、防降标、协议契约、Electron、Flutter、签名打包等） |
| `qi/{public,protected,private}/` | 4 张工具卡（`qi-code-build-gates`、`qi-code-doc-review`、`qi-code-testcases`、`qi-code-tracker`）与 `dao-code` 工程服务 |
| `shi/public/workflow/` | 6 张标准流程卡（内嵌「时序图 → 流程图 → 文字」）：`shi-code-workflow`（4 类作业场景总路由）、`shi-code-think-flow`、`shi-code-exec-flow`、`shi-code-hotfix`、`shi-code-de-entropy`、`shi-code-maint-loop` |
| `shi/public/workflow/roles/` | 10 张岗位卡：`shi-code-team`（总纲）+ `shi-code-team-common`（施工基线）+ 8 张独立专业岗（`arch` / `core` / `fe` / `mobile` / `integrate` / `test` / `qa` / `release`） |
| `shi/public/pack/` | L0 公共默认偏好包 `shi-code-pack-default`（含纯净本机零外依降级规约） |
| `shi/protected/{workflow/roles,pack,tmp}/` | 团队受保护流程、偏好包与临时任务单（绝不开源） |
| `shi/private/{workflow/roles,pack,tmp}/` | 个人项目偏好包（L1/L2）与临时一次性任务单（绝不开源、不污染检查） |

---

## 快速起步与高频命令

```bash
# 1. 环境体检与卡库健康检查（系统盘 ~/.local/bin/dao）
dao --root "$DAO_ROOT" doctor
dao --root "$DAO_ROOT" --flow code-flow check --prose-audit
dao --root "$DAO_ROOT" oss-check

# 2. 高效选卡与一步交回（显式带 stage=S4，单任务 1 次选齐四层，自动采水位与言行对账）
dao --root "$DAO_ROOT" --flow code-flow --role 岗位 --name "核心·alpha" start-task episode=<EP> subtask="<子任务>" goal="<目标>" kind=固定 stage=S4
dao --root "$DAO_ROOT" --flow code-flow --role 岗位 --name "核心·alpha" select-chain --cards dao-code-truth,fa-code-verify,qi-code-build-gates ...
dao --root "$DAO_ROOT" --flow code-flow --role 岗位 --name "核心·alpha" finish --result "..." --outputs "..." --achieved 达到 --effect 5

# 3. 查模型×岗位能力体检（只汇报数据给用户，严禁私自切换模型）
dao --root "$DAO_ROOT" --flow code-flow model-stats
```
