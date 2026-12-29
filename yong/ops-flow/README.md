# 全域运营与情报流（ops-flow）

`ops-flow` 是 `dao 0.2.1` 下的全域运营与情报业务流（13 张正式卡），由两大按需独立进出、亦可全链串联的引擎组成：**引擎一（常驻雷达/定向扫雷、动态实机竞品证伪与 ROI 立项裁决，O1–O3）**与**引擎二（全域 SEO/GEO/双搜增长、微工具裂变与激励视频、人话文案与社媒反哺搜一搜、国内中小电商与社群团购、渠道合规风控及脚本化同口径复盘反哺，O4–O6）**。跨业务通用的「想 / 做 / 自我进化」三要素、双正交 3×3 继承、三档体量阵型与两块表水位换班规矩，统一以仓顶 [README.md](../../README.md) 与 [ti/skill/dao/SKILL.md](../../ti/skill/dao/SKILL.md) 为正本。

技能入口：[skill/ops-flow/SKILL.md](skill/ops-flow/SKILL.md)。

## 目录结构（3×3 继承与新势层布局）

| 路径 | 用途 |
| --- | --- |
| `dao/{public,protected,private}/` | 道层卡片（全域运营与情报流根道：`dao-ops-01`） |
| `fa/{public,protected,private}/` | 法层卡片（`fa-ops-intel-roi`、`fa-ops-channel-compliance`、`fa-ops-data-feedback`，承接 2 项不可豁免门禁与 4 项条件门禁） |
| `shu/{public,protected,private}/` | 术层卡片（5 张垂直实战卡：`shu-ops-search-geo` 全域搜索与 GEO/ASO、`shu-ops-launch-cro` 五阶段发布/ORB/高转化四件套 CRO、`shu-ops-free-tool-loop` 免费微工具评分/非付费裂变与小程序激励视频四件套、`shu-ops-copy-social` 人话文案/多平台种草与反哺搜一搜、`shu-ops-ecom-daily` 国内中小电商与社群私域团购日周月高频 SOP） |
| `qi/{public,protected,private}/` | 器层卡片与本流配置（`qi-ops-recon-tools` 只读扫雷、0-LLM 轻适配器、`intel/` 三层活库与安全器及变量派生样例） |
| `shi/public/workflow/` | 正式双引擎总流程势与三段 Mermaid 图（`shi-ops-workflow.md`，串联 O0 + O1 双态–O3 / O4–O6） |
| `shi/public/workflow/roles/` | 正式岗位编制总纲（`shi-ops-team.md`，单主父卡挂 `shi-ops-workflow`，固化 5 互斥专业岗与 `intel/` 活库写边界） |
| `shi/public/pack/` | L0 品牌中性公共默认偏好包（`shi-ops-pack-default.md`，含提词人控护栏、伯乐原则 `Learnings` 与 3×3 承接映射） |
| `shi/protected/{workflow/roles,pack,tmp}/` | 团队级受保护流程、L1 品牌/产品线偏好包与临时任务单（开源导出自动排除） |
| `shi/private/{workflow/roles,pack,tmp}/` | 个人专属 L1/L2 单产品/店铺/小程序偏好包（含伯乐原则 `Learnings` 防重测表，深度硬锁 ≤ 2 层）与临时任务单（开源导出自动排除） |
| `skill/ops-flow/SKILL.md` | 本业务流技能正本（按角色按需注入（全员/岗位/质检/车次统筹/总监）） |
| `config.toml` | 本业务流覆盖配置（叠加在 `ti/config.toml` 之上，含 12 组同义词、`strict_no_waive` 与 `require_artifacts_stages`） |
| `lib/` | 外部调研原料与取舍台账（非开源隔离区，开源导出永久排除） |
| `data/records/` | 本业务流只追加账本（不纳入开源导出） |

## 双引擎核心工作法（大白话速览）

1. **双引擎独立进出 + O1 常驻自动雷达巡航与 `intel/` 三层活库**：引擎一（O1–O3）支持独立轻量环境 0-LLM 适配器定时巡航（SQLite WAL 游标 + 三层去重/三分流降本 + 跨周升温检测 + 失败观测账本，按周输出极简《待拍板机会简报》）与人工定向深挖双态；O2 升级为“静态实机快照 + 5 项免费隐藏信号与 6 周 Cluster/Lift 动态逆向拆解 + Wayback 验伪空白”；O3 双轨一等商业模型（免费胶水+激励视频换日额度与轻付费平级），否决入 `rejected_verified` 防重扫黑名单。
2. **全渠道 5 术卡精准出招（引擎二直入 O4–O6）**：已有产品直入 O4，按战场精准匹配 `shu-ops-search-geo`（Information-Gain Gate / pSEO 6 打法 / Bing-Brave AI 索引 / 微信搜一搜）、`shu-ops-launch-cro`（五阶段发布 / 价值方程 / MPTV≤3 / Paywall Aha 后触发与 Paste Test）、`shu-ops-free-tool-loop`（40 分微工具评分 / 零诱导内嵌裂变 / 小程序激励视频四件套）、`shu-ops-copy-social`（Swap Test / No AI Tells / 独占短品牌词全网同名零违规反哺搜一搜）与 `shu-ops-ecom-daily`（淘宝/拼多多/抖店日周月 SOP / 体验分与 PXI 首次品退率三级熔断 / 社群团购 10-60-30 复购）。
3. **按渠道查表合规、禁跳审、错价五道锁、`draft_sha256/epoch` 与两态异步承接**：按勾选渠道精确核销红线（含小红书阶梯处罚与禁复制模板秒回、电商禁好评返现改合规售后保障卡），交易类必过错价五道锁；引擎二单渠道小优化亦严禁跳过独立审核，须过 **O4 简白板前置轻量核 + O5 上线前合规错价只读终审（P0 限 2 轮/P1 第 3 轮交总监）+ O6 独立复盘质检**；开工晒 **`O0–O6` 7 行表 A**（多车次附 O5 5 术卡表 B）；对外动作永久保留 `<1MB` `draft_sha256 + epoch` 双确认（改 1 字作废），仅终局 **`O5C PASS`** 后整包进入仓外文件级只读流通态（`0444`/`+R`，清理先解锁），跨队承接上游封存包走非阻塞两步异步交接（遇 `ENOENT` 反唤 `BLOCKED_HANDOFF`）。
4. **脚本化真算账归因 + 6 要素循环 + 一页纸跨流反哺飞轮**：发前走 4 步复盘；上线后用确定性脚本在封闭观察窗下并列核算 CVR 与 RPV，以单一后端 Truth Ledger 校准并辅以自报归因，国内电商体验分黄灯享立即停投例外；72h 回收三类原声，出 1 页纸《反哺指令单》异步回流生产流与 O1（禁喂冷盲终审），按伯乐原则沉淀 L2 `Learnings`。

## 岗位编制表

| 岗位角色 | 所属维度 | `dao` 身份前缀示例 | 核心职责 |
| --- | --- | --- | --- |
| **薄主控 / 总监** | 薄主控 | `--role 总监 --name "总监·<名字>"` | 选引擎选包、维护白板、转交雷达简报、串联立项单与反哺单、复核双确认与证据 |
| **情报扫雷** | 执行线（引擎一） | `--role 岗位 --name "情报扫雷·<名字>"` | 五大象限常驻自动雷达巡航/定向深挖、维护 `intel/` 三层活库、出《待拍板机会简报》 |
| **实机研判** | 设计线（引擎一） | `--role 岗位 --name "实机研判·<名字>"` | 动态逆向拆解、真机快照、L0–L3 证伪、微工具 40 分评分与 1 页纸《立项机会单》 |
| **搜索增长** | 设计/执行线（引擎二） | `--role 岗位 --name "搜索增长·<名字>"` | Web SEO/GEO/pSEO、微信搜一搜、工具-模板自循环、人话标题同名与 ASO/CRO |
| **渠道宣发** | 执行线（引擎二） | `--role 岗位 --name "渠道宣发·<名字>"` | 五阶段发布、激励视频四件套、社媒种草反哺、中小电商日周月与社群团购、错价锁与 72h 回收 |
| **合规复盘质检** | 监督线（纯只读） | `--role 质检 --name "合规复盘质检·<名字>"` | O3/O4 封版前自洽审、上线前合规/错价锁/`draft_sha256` 终审、同口径数据复盘核查 |

## 快速验证与日常命令

```bash
# 环境体检、卡库校验（含体积与正文审计）及开源隔离检查
dao --root "$DAO_ROOT" --flow ops-flow config
dao --root "$DAO_ROOT" --flow ops-flow check --prose-audit
dao --root "$DAO_ROOT" oss-check

# 高效一步选卡链示例（引擎一 O1 雷达巡航 / 引擎二 O5 微工具或社媒文案）
dao --root "$DAO_ROOT" --flow ops-flow --role 岗位 --name "情报扫雷·demo" \
  select-chain task=<T> cards='["dao-ops-01","fa-ops-intel-roi","qi-ops-recon-tools"]' reason="常驻雷达巡航与原生痛点落intel三层活库"
```
