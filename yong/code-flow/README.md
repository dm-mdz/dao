# code-flow（软件研发流）

`code-flow` 是 `dao 0.2.1` 下的软件研发业务流（与 `video-flow`、`novel-flow`、`ops-flow`、`theme-flow` 五流并行，共用 `ti/` 体层与 C11 `dao` 引擎）。跨业务通用的「想 / 做 / 自我进化」三要素、双正交 3×3 继承、框架加锁保护、双指标防失忆、并发甜点双模式（常态 `≤ 5` / 看板 `≤ 7`，用户明批冲刺 `≤ 9` 自动回落）与非对称双通道规矩，统一以仓顶 [README.md](../../README.md) 与 [ti/skill/dao/SKILL.md](../../ti/skill/dao/SKILL.md) 为正本。

- **技能入口**：[skill/code-flow/SKILL.md](skill/code-flow/SKILL.md)。
- **零外依纯净本机可用**：没有外部问题单服务器或私有项目包时，自动按 L0 公共默认包（`shi-code-pack-default`）降级使用 `dao` 内置本机账本跑通研发全链路。

---

## 核心工作法（大白话速览）

1. **想阶段（S0–S3）建白板 + 防 0 审计互斥设计审**：多轮探讨自动维护项目专属白板去重归位共识；常规由薄主控直连 `架构` 出白底 `.html` 原型、分册详设与《业务链路装配表》（严禁薄主控自写浅表大纲代设计岗）。**聊草稿、画原型半截绝不拉审计，且无论大中小活均严禁 0 审计裸奔**：大活在三道锁点（①原型范围、②分册详设与装配表、③零重叠分工与前置用例）定稿交用户前各过 **1 次互斥独立审计**（绝不重审前序、禁评无基准审美口味）；中型合①②为 1 次独立 QA 审、锁点③由主控与测试自核；`≤ 2` 文件小活与 `2–8` 文件轻通道（遇改引擎/顶层契约/跨端状态机禁走轻通道）均须先出 10–30 行简要设计并在 **S3 过 1 次前置三合一/轻量合审**（合审改点/边界/验证法），实测后再过 **S5 收尾 1 轮独立 0 压缩审**（仅纯只读问答、纯注释/格式、单行错别字折叠三类零行为变更免审）。
2. **做阶段（S4–S7）双池编制、甜点 `5/7/9`、固定工作区定额、绿 `<dev-branch>` 5 步测审双关合入与 4 层分轮测试**：实行**双池编制**（跨波复用岗固化进常驻核心池、峰值/专项用弹性临时池用完即退，同职能弹性分身连 `≥ 2` 波或同周期跨 `≥ 2` 次提议晋升常驻）；中/大活设 1–3 位纵向领域架构师直管本域想+做（废纯传话工头，跨域先冻契约）；并发归 `dao`（`fa-ti-orchestrate`/`fa-code-wbs-concurrency`：Mode A 常态 `≤ 5`/看板 `≤ 7`，明批冲刺 `≤ 9` 里程碑回落，重构建 `≤ 2`，反碎拆 `< 3` 文件/`< 200` 行/`< 8` 轮）；**实行 1 人 1 固定工作区定额复用（`≤ 活跃研发数 N`，禁按单无限新开）、文件/模块零重叠边界准入、Lookahead `70%–80%` 健康负载（`< 40%` 气泡预警，池空不造活）、调度者反倒挂红线与两分支 5 步双关不可变快照交接即释放——获项目授权开启 `dev_branch_ci_push` 时：① 开干前拉最新 `origin/<dev-branch>` 非 `main` 进固定工作区 → ② 工作区内开发编过、严禁提前合 `<dev-branch>` → ③ 二次拉最新解冲突编过，提交 `<commit_sha>` 过 `dao-code verify --cwd . --require-ancestor origin/<dev-branch> --max-worktrees <K>` 导出 `build/` 外不可变快照清单交测后立刻切下一独立模块 → ④ 独立 QC（只读实时 `merge-base <commit_sha>` + 验 `sha256`）PASS + 独立 QA（审 `diff ...<commit_sha>`）PASS 双关缺一不可 → ⑤ 双关全过后真快进直推或 `stash→switch→rebase` 重验推（`main` 门禁与逐次授权推送零降标，`shu-code-worktree-merge`）**；按 **L1 单测（开发，小修 DAO-085 定向快验）→ L2a 联调（领域架构师 / `≥ 3` 域按需 `shi-code-team-integrate`）→ L2b 集成（QC 炸缺陷直通对应架构师/二轮回归防修 A 坏 B）→ L3 验收（QC 一轮多步 GUI 脚本批跑+`cua_batch_runner.py` 拼图审图 + 实景六必测（4 基础 + 2 条件必测：涉持久化 / 涉桌面驱动输入法）+ 故障注入 4 项 + OS 冷启 4 项 + 空载 `<1% CPU` + 10m 探索/二轮 `doubles=none` 复测）** 逐层推进，**冷盲审首选常驻独立 QA 执行 `Clean Fresh Session`（保留全局红线、同单 R2 禁二次 Clean；仅忙时零交集纵线弹性并发 QA 分身，同单终审 `N=1`、总封版补跨波终审）**；**分档永不裁设计、测试、真验与防 0 审计**。引擎三道硬门禁：进 `做`/`S4` 验 `design_artifacts`（或小活 `scale="small"`+`brief_design`）、红区满 5 次拦新开 `start-task`（仅 `rework_of`/`handover=true` 放行）、交账核 `dao status --task` `deliverable=true` 并回显 `dao finish` 的 `delivery_receipt`。
3. **测试（QC）与审计/质检（QA）彻底分离**：
   - **测试岗（`shi-code-team-test`）**：S3 开发前前置核心用例与轻框架，S5 接包与真机装机前强制过 `dao-code verify --require-ancestor origin/<dev-branch>` 防旧包回滚（禁平行未合入分支互盖同一真机），主责 L2b 集成一/二轮回归与 L3 验收一/二轮零替身封版（不改业务码），缺陷一题一单打回原开发修完亲自复测；
   - **审计/质检岗（`shi-code-team-qa`）**：全程严禁草稿/原型半截/写码半截乱审；想阶段按档位执行小活/轻通道 S3 前置三合一/轻量合审、中型 S1+S2 合审①或大活三锁点互斥审①②③，执行阶段等**每波开发与测试全绿后**由**常驻独立 QA 执行 `Clean Fresh Session`（0 上下文/0 压缩/只读/保留全局红线，同单 R2 续聊禁二次 Clean；仅忙时零交集纵线弹性派生 QA 分身，模型按复杂度/风险/配额动态定档）**做 1 次独立代码审计（小活/轻通道实测后做收尾 1 轮独立审），**多波大项目总封版前**再补 1 次跨波次整机终审（每道均 `≤ 2` 轮封口、只拦真 P0/P1、P2 记账放行、相对基准端/定稿原型的控件/矢量/色板/配置缩水属客观规格偏离必拦 P1，严禁越权推翻无基准既定审美）。
4. **四条清晰车道，审计对齐且零污染常规开发**：总入口 `shi-code-workflow` 按场景分流 4 条车道——常规新功能（`shi-code-think-flow` → `shi-code-exec-flow`）、30 分钟紧急热修（`shi-code-hotfix`，**仅 30m P0 止血延后前置审，强制保留 H5 实证后 1 轮轻量独立核对，严格非 0 审**）、开发期架构降熵重轨（`shi-code-de-entropy`，动骨架/协议/主界面进白板定稿前补 1 次设计审计 + 全绿后代码终审）、上线后运维巡检清扫轻轨（`shi-code-maint-loop`，真信号触发、轻升重阀门、涉逻辑改动测通后必补轻量终审、纯死码/格式免审、汇总 1 次勾选）。
5. **开工双联透明进度表（S0–S7 8 行禁合行 + 表 B 波次明细）**：车道 1 多步任务开工与跨大阶段晒**表 A（严格逐行 `S0 / S1 / S2 / S3 / S4 / S5 / S6 / S7` 8 行禁合行，格内 `1. 2. 3.` 编号写清动作与固定审计位，豁免行原位标「免（原因）」禁删行）**，轻通道并行/中型/大型多波紧随附**表 B（按 `W0..Wn` 展开互斥白名单、依赖与审位，格内编号；小活单路 `N=1` 免表 B）**，状态纯中文词零 emoji，禁刷屏。
6. **交付前主控亲验（DAO-087）、双通道语言（DAO-088）与阴阳解耦**：面向用户的网页原型、热更/安装包或交互功能交付前，薄主控必按 `shu-ti-handoff` 第 9 条亲验「用户视角可见、可打开、可交互、真能用」（仅后台 `browser` 子体访问不算用户已看见）；对外对人保持中文大白话，AI 间内部协作（派单/交卷/交接单/`dm_bot`）禁客套与展开长文改用高密度电报体英文；固定规矩写死精确卡号并用 `dao select-chain` 一次选齐，创新选型只写入口道卡 + 目的，由引擎结合 `roles:` 过滤与 3×3 偏好包置顶自动挑出最新高分卡。

---

## 目录与卡库全景

| 目录 | 定位与核心卡片 |
| --- | --- |
| `dao/{public,protected,private}/` | 4 张研发根道：`dao-code-truth`、`dao-code-lifecycle`、`dao-code-hygiene`、`dao-code-arch` |
| `fa/{public,protected,private}/` | 14 张阶段方法卡（深析、评审、降熵体检与轻重分诊 `fa-code-de-entropy-triage`、拆波、提单钩子、排障、验证、冷盲红队、宏观质检、洁净发布、公网开源发布 `fa-code-oss-release` 等） |
| `shu/{public,protected,private}/` | 25 张工程技法卡（C11 底座、单真相源、4 表穿透、防降标、协议契约、Electron、Flutter、签名打包、可观测/运维等；强专业卡带 `roles:` 过滤） |
| `qi/{public,protected,private}/` | 4 张工具卡（`qi-code-build-gates`、`qi-code-doc-review`、`qi-code-testcases`、`qi-code-tracker`）与 `dao-code` 工程服务 |
| `shi/public/workflow/` | 6 张标准流程卡（内嵌「时序图 → 流程图 → 文字」）：`shi-code-workflow`（4 车道总路由）、`shi-code-think-flow`、`shi-code-exec-flow`、`shi-code-hotfix`、`shi-code-de-entropy`（开发重轨降熵）、`shi-code-maint-loop`（上线轻轨巡检） |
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
