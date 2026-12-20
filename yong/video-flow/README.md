# video-flow（dao 0.2.1 视频制作业务流）

本目录是 `dao 0.2.1` 框架下的**视频制作业务流（用层）**，与跨行业共享的体层 `ti/`（通用原则、C11 引擎、全局配置）物理分离，通过 `--flow video-flow`（或 `DAO_FLOW=video-flow`）独立运行并自动叠加体层规矩。

## 1. 这条流怎么带你把视频做稳（想 → 做 → 验 → 进化）

彻底取消旧版 Agent 与 Bot 两套分裂写法，全流共用体层四维角色骨架（`shi-ti-base-roles`）与 S0–S9 统一工作流（`shi-workflow-general`）：

- **想清楚（S1–S4）**：中/大期由薄主控建立持久化**项目白板**（`≤ 3` 镜局部小修免建白板与 `STATE.md`），每轮沟通拍板立刻去重归位；S3 文案定稿前允许做 **1 次独立冷盲核查**（拦史实错、年代穿帮、读音坑），经用户审定后**锁稿 ①**；S4 薄主控直连**编导**（不加中间传话层），产出编导脚本、三张表、验证性风格板、站位方向图与《S4→S8 横向串联清单》，拍板后直接落盘正本。
- **做扎实（S5–S7）**：按小/中/大三档客观表自动伸缩——单镜或小修（`≤ 3` 镜）由薄主控直派 1 个视频岗快修；常规整期和大项目由工头统筹并行（单管理者手里并发 `≤ 5`），按串联清单与构建依赖边排程（画面或 AE 时间轴一旦变动，自动作废旧混音缓存），AE/达芬奇/本地配音等重软件启前必查 `pgrep = 0` 严格错峰；S6 粗剪本岗自审通过后**锁剪 ②**冻结 EDL；S7 补齐字幕、调色与 5 轨混音并跑绿全部确定性机器门禁。
- **收口唯一终审与发前复盘发布（S8–S9）**：进入制作期后靠本岗自检与机器门禁截错，严禁中途碎片化乱审；**等整波制作与机器门禁全部测通后**，在 S8 拉没参与制作、0 上下文的全新**独立质检**做**唯一 1 次**冷盲终审（双闸门隔离 + Sev-0 跨镜穿帮一票否决，最多 2 轮封口，严禁越权推翻用户已拍板审美）。S9 由**运营岗（`shi-team-ops`）**先执行「每日发前必复盘」4 步闭环，严守「对内全自动、对外双确认」（成片/封面/文案与四平台定时排期须用户亲眼审片并亲口确认），24/72h 复盘经验回流升级卡库。

## 2. 0.2.1 全新目录结构（三档可见性 + 3×3 继承）

- `dao/public/`、`fa/public/`、`shu/public/`、`qi/public/`：开源视频制作道/法/术/器规则卡与工具链（`qi/public/tools/`、`qi/public/dao-video/` 等）。
- `shi/`（按可见性分 `public / protected / private` 三档，每档分三区）：
  - `shi/public/workflow/`：正式视频总流程（`shi-workflow-general.md`）与题材子流程（`shi-workflow-knowledge-talk.md`），全部按 **① 时序图（含体层独立泳道）→ ② 流程图 → ③ 大白话正文** 排版；
  - `shi/public/workflow/roles/`：统一岗位总纲（`shi-team.md`）、全员通用补充（`shi-team-common.md`）与 7 张专业岗位任务表（编导、画面、声音、剪辑包装、质检、开发、运营 `shi-team-ops`）；
  - `shi/public/pack/`：L0 公共默认偏好包（`shi-video-pack-default.md`，开箱即用，供一次性短视频直用或私有频道包继承）；
  - `shi/protected/{workflow/roles,pack,tmp}/`：团队受保护流程、偏好包与临时执行单（不开源）；
  - `shi/private/{workflow/roles,pack,tmp}/`：个人频道/栏目 L1/L2 私有偏好包（`parent:` 继承严格 `≤ 2` 跳，大包拆同层 `uses:` 附属卡）与一次性临时流程 `tmp/`（不进正式卡库、不开源）。
- `skill/video-flow/SKILL.md`：视频流按角色切片技能正本。
- `data/records/`：视频流只追加事件账本；`lib/` 与 `project/`：非开源调研与历史归档。

## 3. 核心机器硬门禁（`gates:`）与岗位过滤（`roles:`）

| 挂接卡片 | 引擎级门禁 ID | 必须提交的一手实证 |
| --- | --- | --- |
| `fa-direction-design` | `G-vid-direction-pack` | S4 音画设计四件套路径 + 用户拍板确认记录 |
| `shu-material-selection` | `G-vid-no-watermark`、`G-vid-material-blacklist` | 去水印与黑名单检查退出码 `0` + 抽帧核验图与命中清零记录 |
| `qi-subtitles` | `G-vid-subtitle-diff` | 字级对稿与越界检查退出码 `0` 与报告路径 |
| `qi-audio-mix` | `G-vid-loudness-lufs` | 实测响度（LUFS）与真峰值（dBTP）测量日志 |
| `qi-qa` | `G-vid-s4s8-gate`、`G-vid-blind-continuity` | 总门禁退出码 `0` + 零上下文跨镜盲审报告与异常集锦 |

- 强专业专属卡已标记轻标签 `roles:`（`编导` / `画面` / `声音` / `剪辑包装` / `质检` / `运营`），一线岗位调 `dao search --anchor <道卡>` 时自动过滤无关岗位噪声并按当前 3×3 偏好包置顶；跨岗通规不标 `roles:` 保持全岗可见。

## 4. 常用命令与无硬编码路径

```bash
# 1. 体检视频流全量卡片（含 Mermaid 断链与超 10 KB 大卡审计）
dao --root "$DAO_ROOT" --flow video-flow check --prose-audit

# 2. 校验开源隔离边界（必须 findings=0）
dao --root "$DAO_ROOT" oss-check

# 3. 开任务与阴类一步选齐 / 阳类按入口道卡带岗位过滤检索
dao --root "$DAO_ROOT" --flow video-flow --role 岗位 --name "声音·小乐" start-task episode=<期次> subtask=S7混音 goal="按冻结EDL对帧混音" kind=固定 stage=S7
dao --root "$DAO_ROOT" --flow video-flow --role 岗位 --name "声音·小乐" select-chain task=<任务ID> cards='["dao-15","fa-sound-making","qi-audio-mix"]' reason="S7 对帧混音"
dao --root "$DAO_ROOT" --flow video-flow --role 岗位 --name "编导·星火" search "段落叙事节奏" --anchor dao-13 --limit 5

# 4. 一步交账（附对应门禁一手实证，自动采轨迹、水位并做言行对账）
dao --root "$DAO_ROOT" --flow video-flow --role 岗位 --name "声音·小乐" finish task=<任务ID> achieved=达到 effect=5 result="5轨混音与响度门禁全绿" outputs='["<产物路径>"]' evidence.G-vid-loudness-lufs="loudness=-13.2 LUFS; true_peak=-1.8 dBTP"
```

- 全局根路径变量单点定义在 `ti/qi/private/config/<电脑名>.vars.json`（`${DAO_ROOT}`、`${MEDIA_ROOT}`、`${LOCAL_WORK_ROOT}` 等），严禁在任何公卡或脚本写死本机路径。
