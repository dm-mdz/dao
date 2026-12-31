# video-flow（dao 0.2.1 视频制作业务流）

本目录是 `dao 0.2.1` 框架下的**视频制作业务流（用层）**，与跨行业共享的体层 `ti/`（通用原则、C11 引擎、全局配置）物理分离，通过 `--flow video-flow`（或 `DAO_FLOW=video-flow`）独立运行并自动叠加体层规矩。

## 1. 这条流怎么带你把视频做稳（想 → 做 → 验 → 进化）

彻底取消旧版 Agent 与 Bot 两套分裂写法，全流共用体层四维角色骨架（`shi-ti-base-roles`）与 S0–S9 统一工作流（`shi-workflow-general`）：

- **想清楚（S1–S4）**：中/大期由薄主控建立持久化**项目白板**（`≤ 3` 镜局部小修免建白板与 `STATE.md`），每轮沟通拍板立刻去重归位；S3 文案定稿前允许做 **1 次独立冷盲核查**（拦史实错、年代穿帮、读音坑），经用户审定后**锁稿 ①**；S4 薄主控直连**编导**（不加中间传话层），产出编导脚本、三张表、验证性风格板、站位方向图与《S4→S8 横向串联清单》，拍板后直接落盘正本。
- **做扎实（S5–S7）**：按栏目独立排班（6 制作岗不合大池、豁免研发流大池负载率 KPI，以单栏目 S8 过审集数吞吐 / 端到端周期 / S8 FPY 为主指标，详 `shi-team`）；重算力接入跨项目非 Git `device_leases.json`（15m TTL 独占槽）+ `pgrep = 0` 双核，轻任务 0 锁并发。
  - 动效走**双轨路由**：古风/文献精装强制锁定 **Track 1 真 AE 电影四件套**（`qi-cards-and-charts`）；现代科技/数据图解/1:1 UI 演示与竖屏像素/拆件短剧走 **Track 2 代码动效与透明拆件/绿幕编排**（`qi-code-mg`，零占重槽）。
  - S6 粗剪自审与 1× 连看后**锁剪 ②**冻结 EDL；S7 跑绿机器门禁并接入本地纯白像素+帧框选审片台（`qi/public/tools/review_desk/`）。
- **收口终审与复盘发布（S8–S9）**：制作期靠自检与机器门禁截错，禁中途乱审；整车次测通后在 S8 跑**唯一 1 次独立冷盲终审**（Gate A/B 硬阻断，Gate C 7 维创意与 `wow_factor` 严格 `P2 Advisory` 永不阻断）。S9 由 `shi-team-ops` 执行发前复盘与双确认发布，24/72h 经验回流卡库。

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
