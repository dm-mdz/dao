# 长篇小说创作流（novel-flow）

`novel-flow` 是 `dao 0.2.1` 下的长篇小说创作业务流。跨业务通用的「想 / 做 / 自我进化」三要素、双正交 3×3 继承、三档体量阵型与整车次唯一终审规矩，统一以仓顶 [README.md](../../README.md) 与 [ti/skill/dao/SKILL.md](../../ti/skill/dao/SKILL.md) 为正本。

技能入口：[skill/novel-flow/SKILL.md](skill/novel-flow/SKILL.md)。

## 目录结构（3×3 继承与新势层布局）

| 路径 | 用途 |
| --- | --- |
| `dao/{public,protected,private}/` | 道层卡片（长篇创作根本原则：`dao-novel-01`） |
| `fa/{public,protected,private}/` | 法层卡片（已挂引擎门禁 `G-novel-timeline-lock`、`G-novel-no-overwrite-human`、`G-novel-blind-qc-pass`） |
| `shu/{public,protected,private}/` | 术层卡片（双时间线连续性台账、三层去 AI 味护文风技法） |
| `qi/{public,protected,private}/` | 器层卡片与本流配置（确定性预检、离线审阅包与 `revision_id` 乐观锁同步） |
| `shi/public/workflow/` | 正式标准流程与内嵌三段 Mermaid 图（`shi-novel-workflow.md`） |
| `shi/public/workflow/roles/` | 正式岗位总纲与分工卡（`shi-novel-team.md`） |
| `shi/public/pack/` | L0 书目中性公共默认偏好包（`shi-novel-pack-default.md`，一次性试笔直接开写） |
| `shi/protected/{workflow/roles,pack,tmp}/` | 团队级受保护流程、偏好包与临时一次性任务单（绝不开源） |
| `shi/private/{workflow/roles,pack,tmp}/` | 个人具体书目偏好包（L1/L2）与临时一次性任务单（绝不开源、不污染检查） |
| `skill/novel-flow/SKILL.md` | 本业务流技能正本（按角色按需注入） |
| `config.toml` | 本业务流覆盖配置（叠加在 `ti/config.toml` 之上） |
| `lib/` | 外部调研原料与取舍记录（非开源隔离区） |
| `data/records/` | 本业务流只追加账本（不纳入开源导出） |

## 核心工作法（大白话速览）

1. **想阶段先建专属白板、封版自洽审与小型任务禁止跳审**：多轮讨论世界观、人物与三级大纲时，薄主控维护项目专属白板去重归位共识，直连 `架构` 共创；草稿迭代期不拉质检，仅在多轮白板最终封版升格正本交作者签收前触发唯一 1 次 0 压缩只读自洽审（只查前后矛盾与漏项，禁改作者方向与文风），单章小修亦严禁跳过独立审核（必过 S2 修改要点与接缝前置轻量核 + S4 轻量冷盲审，仅 3 类零行为变更免审，见 `DAO-083`），作者拍板立刻写穿唯一真值正本（过 `G-novel-timeline-lock`；进入做阶段/S3 凭落盘正本满足 `require_artifacts_stages`）。
2. **三档阵型 + 4 个物理互斥专业岗**：取消 Agent/Bot 割裂，统一继承体层 `shi-ti-base-roles`——单章小修直派常驻 `主笔`；多章连写或跨卷重构由车次统筹控水位并发（遵循 `fa-ti-orchestrate`：默认 `≤ 5`、事件看板跨车次可至 `≤ 7`），写目录物理互斥零覆盖；AI 间内部协作用高密度电报体英文，面向作者保持中文大白话（`DAO-088`）。
3. **阴阳解耦 + 三大引擎门禁 + MPSC 加锁分工**：圣经双时间线、作者手改保护、六维冷盲与静态扫雷为阴类固定步，挂死精确卡号与引擎门禁；分章写作与去 AI 味润色为阳类，走入口锚点 `dao-novel-01` 动态查库并自动置顶当前书目偏好包；框架加锁期通用公共卡缺口统一走 `dao report-gap`、仅私有书目包走 `dao draft`。
4. **整车次唯一 1 次冷盲终审 + 交付前主控亲验**：等本车次写完自查全通过，再拉全新 0 压缩只读 `质检` 做唯一 1 次六维审校（按 `shu-ti-blind-review` 分级裁决（P0 限 2 轮/P1 第 3 轮交总监），严禁越权改作者已拍板的文风与审美）；交付前薄主控按 `DAO-087` 亲验章节文件、台账与离线审阅包对作者真实可见可打开可用。

## 岗位编制表

| 岗位角色 | 所属维度 | `dao` 身份前缀示例 | 核心职责 |
| --- | --- | --- | --- |
| **薄主控 / 总监** | 薄主控 | `--role 总监 --name "总监·<名字>"` | 对齐作者意图、维护想阶段白板、直连架构、先审后批（不亲自写盘） |
| **架构** | 设计线（管想） | `--role 岗位 --name "架构·<名字>"` | 世界观三支柱、双时间线、器物链、三级大纲与跨卷前提重构 |
| **主笔** | 执行线（管做） | `--role 岗位 --name "主笔·<名字>"` | 按单章最小状态上下文与偏好包写正文、守新增物三级、保全作者手改 |
| **质检** | 监督线（唯一终审） | `--role 质检 --name "质检·<名字>"` | 全新 0 压缩只读六维一致性审查与三层去味诊断（按 `shu-ti-blind-review` 分级裁决：P0 限 2 轮，P1 第 3 轮交总监，P2 放行） |
| **交付** *(按需)* | 执行线（器/同步） | `--role 岗位 --name "交付·<名字>"` | 字数/红线/残词预检、离线审阅包构建与 `revision_id` 乐观锁同步 |

## 快速验证与日常命令

```bash
# 环境体检与卡库检查（纯净本机无私有包也可直接开跑）
dao --root "$DAO_ROOT" doctor
dao --root "$DAO_ROOT" --flow novel-flow check --prose-audit
dao --root "$DAO_ROOT" oss-check

# 高效选卡与一步交回（单任务 1 次选齐四层）
dao --root "$DAO_ROOT" --flow novel-flow --role 岗位 --name "主笔·demo" start-task ...
dao --root "$DAO_ROOT" --flow novel-flow --role 岗位 --name "主笔·demo" select-chain --cards dao-novel-01,fa-novel-drafting,shu-novel-prose-craft ...
dao --root "$DAO_ROOT" --flow novel-flow --role 岗位 --name "主笔·demo" finish --result "..." --outputs "..." --achieved 达到 --effect 5
```
