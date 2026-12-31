---
name: code-flow
description: 软件研发流 dao 0.2.1 技能，按全员、岗位、测试（QC）、质检（QA）、薄主控分岗注入。对齐三层分支（main/trunk/proj）、第X车次与A/B/C车厢并发、满3/5车次出版本、3问缺陷分流、5步测审双关与S5a/S5b终审。
---

# code-flow 软件研发流技能（dao 0.2.1）

> 跨业务通用的三要素、3×3 继承、框架加锁、两块水位表、双通道语言与模型中立规则，统一以仓顶 `README.md` 与 `ti/skill/dao/SKILL.md` 为正本；本文件是 `code-flow` 专属按岗指针索引。

本技能驱动 `yong/code-flow/` 研发流（自动合并加载 `ti/` 体层），支持纯 C11 单栈与跨端多栈项目，无外部问题单服务时自动按 `shi-code-pack-default` 走**纯净本机模式**完整运行。

---

## 0. 环境初始化与身份前缀

严禁在命令或卡片里写死绝对路径，路径统一由 `DAO_ROOT` 与本机变量文件派生：

- **身份前缀（与 `roles:` 过滤和 `model-stats` 严格对齐）**：
  - 薄主控 / 总监（老板助理）：`--role 总监 --name "总监·<名字>"`
  - 纵向领域架构师（本域想+做，兼容单域别名 `工头·<名字>`）：`--role 岗位 --name "架构·<名字>"` / `"领域·<名字>"`
  - 执行线开发与发布：`--role 岗位 --name "核心·<名字>"` / `"前端壳·<名字>"` / `"移动·<名字>"` / `"串联集成·<名字>"`（`≥ 3` 域按需）/ `"发布·<名字>"`
  - 监督线（彻底分离，全局各唯一 1 位负责人）：测试岗 `--role 岗位 --name "测试·<名字>"` ｜ 质检岗 `--role 质检 --name "质检·<名字>"`（兼容 `红队·<名字>`）

```bash
# 卡库体检与开源隔离检查（MCP 支持单进程用 target_flow="code-flow" 动态切流）
dao --root "$DAO_ROOT" doctor
dao --root "$DAO_ROOT" --flow code-flow check --prose-audit
dao --root "$DAO_ROOT" oss-check

# 高效用卡闭环：必显式传 --stage S0..S7(或 S5a/S5b) + select-chain 选齐 + 提审 10s 自核 + 一步 finish
dao --root "$DAO_ROOT" --flow code-flow --role 岗位 --name "核心·sub" start-task episode=<EP> subtask="<子任务>" goal="<目标>" kind=固定 stage=S4
dao --root "$DAO_ROOT" --flow code-flow --role 岗位 --name "核心·sub" select-chain --cards dao-code-truth,fa-code-verify,qi-code-build-gates ...
dao --root "$DAO_ROOT" --flow code-flow --role 岗位 --name "核心·sub" finish --result "..." --outputs "..." --achieved 达到 --effect 5
```

---

## 全员

1. **目录与核心正本入口**：
   - 流程卡 `shi/public/workflow/`：`shi-code-workflow`（4 类场景总路由：常规研发 `shi-code-think-flow`→`shi-code-exec-flow`；热修 `shi-code-hotfix`；降熵 `shi-code-de-entropy`；维护 `shi-code-maint-loop`；体检分诊 `fa-code-de-entropy-triage`；项目代码健康只读自检 **`shu-code-project-health-audit`** / `dao-code project-audit`）；
   - 岗位卡 `shi/public/workflow/roles/`：`shi-code-team`、`shi-code-team-common` + 8 张独立岗位卡；
   - **研发流核心正本**：三层分支与满 3/5 车出版本查 **`fa-code-batch-train`**；工作区与 5 步双关查 **`shu-code-worktree-merge`**；设备租借与 A/B 轨查 **`shu-code-device-lease`**；S1–S2 四表查 **`shu-code-four-tables-parity`**；S5 渗透与批量 GUI 查 **`shu-code-e2e-penetration`**；分栈行数与门禁查 **`qi-code-build-gates`**；接缝门禁（`G-M1..G-M3`）、逐格棘轮、锁点③ 5 维与 30s 预检查 **`shu-code-seam-ratchet-preflight`**；
   - 偏好包按 3×3 就近覆盖（`private > protected > public`，`L2 > L1 > L0`）；临时任务单放 `shi/private/tmp/`（不入正式库、不开源）。
2. **研发硬底线（永不妥协）**：
   - **顶级红线 1（合主干前真机验收、禁伪造桩与 QA 一票否决）**：新增/修改/受影响及基础功能合入 `trunk` 前必过真实数据与真实设备验收（涉可见 UI 必含真机截图，纯后端/CLI 免图仍须真数据），禁凭 L1 单测或挂 `BLOCKED_HW` 带未验项合主干（缺硬件留专题分支挂起）；测试阶段严禁对已可接通真功能造桩伪造通过，合理兼容/简洁桩必经 QC/QA 清查标记、定性并附工程理由报用户把关，独立 QA 一票否决（正本见 `fa-ti-test-double-boundary`、`fa-code-verify`）。
   - **顶级红线 2（交接显式唤醒与巡检按需启撤）**：完工提审、遇阻、补发、关单 4 类交接节点必显式唤醒上游，禁只回消息不唤醒进 `IDLE`；主控唯一低频兜底巡检有在途任务才启用、全清即撤（空闲 0 Token），服务重启恢复后先扫在途未结单补唤醒。
   - **引擎四道硬门禁、四档体量与三池独立边界（`S1230-010827`）**：① 进 `stage="做"`/`"S4"` 必带 `design_artifacts`——**四档体量**为微型 Micro（`1–2f && <=50L` 单域 0 核心，`scale=small lane=standard`+`brief_design`）、小型 Small（`3–8f` 或 `>50L` 单域 0 核心，`scale=small lane=light`+`brief_design`）、中型（`scale=medium`）、大型（`scale=large`）；**第三层严分开发/测试/只读 QA 三池清晰边界（天然零自测零自审，绝不混池）**，**分档永不裁设计、测试、真验与禁跳审，禁主控代设计**；
   - **防降档 + 项目内小快轨与审研并发（`DAO-119`/`DAO-181`）**：② 主厢双标 `expected_scale`/`parent_task` 拦 `SCALE_DOWNGRADE_BLOCKED`；**项目内双入口小快轨**（归 `proj/<项目名>`、`counts_toward_seal=false`、禁塞 `ACTIVE`、5 反滥用）：Entry 1（QC `<=2f/<=50L`）与 Entry 2（1 号槽原话 `<=8f` Sidecar Event F），`dao-v5` 方式 A（`<EP>-fl-<id>`+`scale=small`+`lane=standard|light`+`brief_design`，**省中大 `expected_scale`/`parent_task`**）或方式 B（`scale_override_ref`）；
   - **审研并发与重启自检（`DAO-181`）**：交不可变 `<commit_sha>` 进 QA 不干等，开发凭单号推下一 0 重叠单、构建预热缓存（禁未过 QA 合旧波），R1 折入 R2 收敛；重启主控自动 1 趟自检补唤（`fa-code-batch-train`/`shu-ti-dynamic-scheduler`）。
   - **P0 全栈 6 类共享高爆面防线（`DAO-181`/`DAO-183`）**：文件≠影响面零重叠；6 类（前端样式/tokens、后端公头 ABI/中间件/非线程安全 libc、库表 Schema/持久化、跨端协议/状态机、构建/签名/钩子、共享设计/底座/模板）三级禁碰且禁入小快轨（哪怕 1 行），需改交 3 行自检+**第 ④ 项 1–2 条承重安全假设实跑输出（禁仅 `grep`/口头安全）**报二级放行（改契约发 `INVALIDATED`），配 4 组全栈静态门禁（`fa-code-verify`）与 QA `UNAPPROVED_BLAST_RADIUS` 否决（`shi-code-team-qa`）。
   - **引擎四道硬门禁（③红区拦截 + ④交账回执）**：③ 红区（`compact_count >= 5`）引擎硬拦新开 `start-task`（仅 `rework_of` 或 `handover=true` 放行）；④ 交付核 `dao status --task` 返回 `deliverable=true` 并回显 `delivery_receipt`。
   - **`code-flow` 4 项机械硬拦（`DAO-142`，`yong/code-flow/config.toml` `[gate]`，正本 `qi-code-build-gates` 做法·五）**：Gate 1 车厢 `<=5`/冲刺 `9` `[GATE1_ACTIVE_CARRIAGE_CAP]`、1 车次 1 共享 worktree 联动上限 `1+3/5+1=5/7`（常态 5/明批长任务 7，不硬死 `<=5`）且 `prunable==0` `[GATE1_WORKTREE_QUOTA]`、1 项目 1 共享支（未合 `proj/*`/`*-int` `<=1`）`[GATE1_INTEGRATION_BRANCH_CAP]`（第 2 条 P0 `[GATE_P0_WIP_EXCEEDED]`）；Gate 2 满 3/明批 5 车次未出包 `[GATE2_RC_CUT_WATERGATE]`；
   - **左移查单与清理核销（Gate 3–4）**：`start-task`（`1500ms`）+ `.githooks/commit-msg`（`1.5s`）拒假单 `[GATE3_TRACKER_ISSUE_NOT_FOUND]` 及 S5a 返修无单/仍 `NEW`（`[GATE3_REWORK_MISSING_TRACKER_KEY]`/`[GATE3_TRACKER_STATUS_STILL_NEW]`）；S5a 未合积压 `>=2` 报 `[GATE4_S5A_MERGE_BACKLOG]`，合流/发版/清理 `finish` 验清理 `[GATE4_WORKTREE_CLEANUP_INCOMPLETE]`（7 类阴阳豁免不伤只读/合流/首条 P0）。
   - **禁删弱既有断言 + 5 大禁跳关口**：改老预期必单列「旧预期 / 新预期 / 规范依据」经审批；`G-no-stub`、`G-core-path`、`G-live-seam`、`G-idle-cpu-1pct`、`G-doubt-reconciled` 禁一线单方面跳过；已确认暂未实现的原 UI 入口禁擅删，须保留并如实说明。
   - **框架加锁、原话穿透与禁画蛇添足（`DAO-180`）**：加锁期日常开发与私有包 `dao draft` 放行，框架/公有缺口走 `dao report-gap`，禁绕锁直改；AI 间电报体仅限运营元数据/回执，人类需求/红线全链带中文逐字原话（1 号槽，缺原话立停反追）；严守 **P0 严禁画蛇添足**（详 `shu-ti-handoff`）。
   - **三道前置/发布硬门禁（`DAO-189`）**：① 跨主版本升迁/覆盖须独立多项目实测+老板当轮 `settled` 含 `MAJOR_PROMOTE_APPROVAL:v<from>->v<to>`，由 `dao major-gate-check` 拦 `ERR_MAJOR_PROMOTION_UNAPPROVED`（详 `dao-ti-01`/`shi-code-team-release`）；② 对人说大白话、禁预览称上线/返修称微修/生僻黑话与正文代号墙（`JARGON_OR_AMBIGUOUS_REPORT`，`dao check-prose`，详 `shu-ti-agent-doc-craft`）；③ 开任务必传 `--stage`，`finish` 前先跑 `dao preflight` 并附 `>=1` 条负向/边界自测证据（拒仅跑正常路径，`shi-ti-base-common`）。
3. **纯净本机与外服兼容**：有 `TRACKER_HUB_URL`/`dao-code` 走四账互引（`doc/tc/tracker/verify`）；无外服自动降级用 `dao` 本机账本（`dao problems`/`dao queue`）闭环。

---

## 岗位（施工执行线与架构/发布）

1. **开工必读、车次共享工作区（`5/7`）与 1 项目 1 共享支 5 步双关**：读 `shi-ti-base-common`、`shi-code-team-common` 与本岗卡（`shi-code-team-{arch,core,fe,mobile,integrate,release}`）；多端仓改共享业务规则须附 **3 行多端齐口声明**禁静默漏端标 `COMMITTED`（正本见 `shu-code-four-tables-parity`），完工提审/遇阻/补发必显式唤醒上游禁不唤醒进 `IDLE`。
   - 实行 **1 项目 = 1 共享开发支 + 1 车次 = 1 共享 worktree（`--max-worktrees` 节奏联动上限 `1 主仓+3/5 车次+1 复用 wt-qc` = 常态 `5`/明批长任务 `7`，废除旧 1 人 1 区且不硬死全局 `<=5`，严禁按人/单/返修/SHA 增殖）**；同车次互斥白名单就地编辑并共享编译（按白名单 `git add/commit` 防 `index.lock`，短命本地 ref/detached HEAD 过关直合同一共享支，无依赖车次并行直合；含 submodule 用 `worktree remove --force && prune`，正本 **`shu-code-worktree-merge`**）；项目车次（`feat/t<N>-<单号>`）与小修锚 `origin/proj/<name>`，`trunk` 小修 `fix/<单号>` 锚 `origin/trunk`；**车厢继车次体量禁降 `scale=small`（带 `expected_scale`/`parent_task`）**；宽泛授权守 4 字段《明确放行令》（`shu-ti-handoff`）。
   - 拉最新目标主干施工 → L1 绿过 `require-ancestor origin/<target>` 导出 `build/` 外不可变快照交测后**立即去领下一个空闲车厢**不坐等 → 同分支返修用路径隔离命名 `git stash push -m "wip/<branch>/<task>" -- <独占路径>` 并按精确 `'stash@{n}'` 恢复（含未跟踪文件走仓外临时 patch，禁裸 `-u`/`stash pop`/`wip:` 提交；跨分支救 `trunk` P0 优先拉空闲临时 worktree）→ 独立 QC+QA 双关全过按单写合流队列合入目标主干；
   - **永久禁直推 `main`/公网、三层版本 1:1 与跨主版本硬门禁**：`proj/*` 仅内测标 `-dev`/7位短SHA禁叫 `rc`，`trunk` 打 `vX.Y.Z-rc.N` 不改源码，仅老板拍板 `trunk->main` 升源码版本打 `vX.Y.Z`；跨主版本切主线/覆盖安装必过 `dao major-gate-check`（`-BossMajorApproval`/`-SkipHostSync`，无 `MAJOR_PROMOTE_APPROVAL:v<from>->v<to>` 拒 `ERR_MAJOR_PROMOTION_UNAPPROVED`，详 `shi-code-team-release`）；内网临时 RC 守 4 锁与三层指纹，`[tiny-hotfix]` 守 `shu-ti-boundary-whitelist`。
2. **阴阳两类选卡与 `roles:` 自动降噪**：阴类按卡号用 `dao select-chain` 一次选齐（同类 `dao reuse`）；阳类带「入口道卡+目的」调 `dao search`（自动按岗过滤并置顶偏好包，跨岗 `--all-roles`）。
3. **交回前 `dao preflight` + 负向自测 + 净源 + `<=1500B` 交卷帽（`DAO-183`/`DAO-189`）**：跑 `git diff` 查 0 越界/删断言，先跑 `dao preflight` 并附 `>=1` 条真实负向/边界自测证据（拒仅 happy-path，纯只读/文档/错字免），过 10 秒硬自检（`/deslop` 净源、减法优先、原则决策证明，详 `shi-code-team-common`）、`qi-code-build-gates` 5 档行数与高观测 DFX；同类缺陷 `>=2` 次禁纯堆文字，按架构→门禁→行为测试→文档四级升维；交卷与 `dm_bot` 回执 `<=1,500 B` 且 `<=20` 行（仅传 `#seq`/`task_id`/SHA 指针并 `@` 下一行动岗禁 CC，1 号槽原话原文穿透），一步 `dao finish` 核 0 `MISMATCH` 与 `deliverable=true`；返工续原会话保缓存。
4. **领域架构师职责与按需串联**：常态 `1–3` 位领域架构师（重型多车次按 `fa-code-batch-train` 经授权扩至 `≤ 4` 位），高上下文保护（即便直管 `≤ 3` 人也降常规编码，禁套用轻职能主干兼统筹），负责 `W0` 共享契约先行、S1–S2 四表（`shu-code-four-tables-parity`）、无依赖 独立车厢增量放行与**产后设计一致性把关**（查契约漂移、跨车厢重复造轮子与影子状态，不替代 QC/QA）；单/双域兼 L2a，仅 `≥ 3` 域复杂集成按需启 `shi-code-team-integrate`；中大原位升级 `PROJECT_GOALS.md`（`<=40L` 冻结类型 ID+人签，禁平行 `GOALS.md`）并隔离限时 Spike 禁入生产构建图（`DAO-184`）。

---

## 测试岗（QC，`shi-code-team-test`）

1. **全局唯一测总、只测不代修、下游反查与 `1:2–4` 提前并行（`DAO-143`/`DAO-183`）**：独立会话运行、禁代改业务码，开发自报按未验证复核；**严禁只照作者测试清单复跑**——独立反查每改动文件全部下游调用方/消费者并测跨切片接缝，多蜂列车（`>=2` 开发蜂）按 `1:2–4`（QC:开发）提前并行介入预读契约备检（详 `shi-code-team-test`）；接测前核目标主干实时祖先 `<commit_sha>`（Git 用 `commit_sha`，1–4 终安装包可选 `sha256`）；合 `trunk` 前必实测真数据与真机截图（纯后端/CLI 免图仍须真数据，缺硬件挂专题分支禁合干），`L2b`/`L3` 禁对真功能造桩，清查兼容桩标因报用户与 QA。
2. **`S5a` 车次增量预算 vs `S5b` 列车封版与四档裁剪**：
   - **`S5a` 车次（仅非 `trunk` `proj/<name>`，L2b · 一/二轮）**：守增量预算 `<=15m`（非跳测：编+L1+主路冒烟+`git merge-tree`+对齐 `DAO-142` Gate 2 的 S5a QA，去 1h 长稳与重复跨端矩阵；**改协议/底座/鉴权/Schema 保 `DAO-139` 本地/仿真 T1**），清 P0/P1 合 `proj/<name>`（**禁 `S5a PASS` 入只读流通态**）；
   - **`S5b` 封箱（每 3/5 车次仅跑 1 次，全端 L3 · 一/二轮）**：在 `proj/<name>` 封箱出内测包（非 `rc`，反合 `trunk` 后由 `trunk` 打 `vX.Y.Z-rc.N`）跑全端真包冷启、多步 GUI 批跑落图 + `cua_batch_runner.py` 拼图审图、重大链路《实机功能测试报告》与真进程时序 E2E、实景六必测、高观测故障注入、图形/音视频终态 4 准入、OS 冷启 4 项、多端齐口、并排双图核销、空载 `< 1.0% CPU` 与 10m 探索（正本 **`fa-code-verify`**/`shu-code-e2e-penetration`；交互 GUI 走控件树+3 照妖镜模板 `qi/public/templates/` 交 3 字段回执，纯 CLI 免）；
   - **`S5b` 终审与两级 QA（模型中立）**：二轮黄金旅程 `doubles=none` `100%` 全绿移交终审（日常 QA 担 U1/`S5a`，唯一待命波尾异构终审员日常 IDLE、仅 `S5b` 封箱召 1 次），**仅终局 `S5b PASS` 入仓外整包只读流通态**；2 轮纸面设计歧义仅 QA/P1 R3 总监可授不可合入 `EMPIRICAL_SPIKE_REQUIRED`（`shu-ti-blind-review`）；
   - **四档裁剪、覆盖稳定双核与签名包**：小/轻通道跑定向编与关联单测直验，中合跑 L2a/L2b，大跑齐 4 层多轮（详 `fa-code-wbs-concurrency`）；`S5a`/`S5b` 附签名实证包（命令/退出码/白名单 SHA/边界）、**对照 S3 矩阵的 `done/total` 与主路/冷启/重连/恢复连 `≥ 3` 次通过实证（拒单次绿；纯文档免）**；隔离实机操控前核 4 字段《明确放行令》（`shu-ti-handoff`）；交付按 `fa-code-verify` 做法·二 P0 槽位填报。
   - **5 维台账与目标-护栏复测（`DAO-178`/`DAO-184`）**：涉 UI `S5a`/`S5b` 必附过 fail-closed 校验的 5 维 `ux_audit_ledger.json`（绑 `screenshot`+`interaction_path`，防空填 `PASS`；后端/CLI/库/文档显式 `waive`，SSOT 见 `shu-code-ui-render-gate`）；中大改 `goal:O-xx` 按冻结方法/数据集独立成对复测目标+护栏及旧 `journey:GJ-*`，越界或退步判未完成升级裁决（微/小免）。
   - **Gate A/B1/B2**：UI 同屏/横竖屏、探索全量禁打勾报 0 败与 `leak_attribution` 详 `shu-code-ui-render-gate` 原则 9–10。
3. **前置用例（中大型与全 `S5b` 封箱必过 QA 锁点③）、主干兼统筹、域内直通与单机隔离**：S3 前置 99% 核心用例，**中大型与全 `S5b` 封箱必过独立 QA 锁点③ 4 项审（未经 `PASS` 禁开测追认）**；常规上机自主推进；下属 `≤ 3` 人且低详设占比实行主干兼统筹（`30%–40%/50%–60%`）；单工具卡超 60s 或连败 2 次止损；多物理机按设备并发分片、测完即释（`shu-code-cli-multidevice-qa`），合入 RC 前加挂 `<10–30s` 老坑门禁棘轮（`shu-code-floor-guard-ratchet`，不替代 `L3-live`）；跨机多端遇单台锁屏/超时立即单机隔离并主动报阻不拖死整趟列车；`FAIL` 一题一单打回——第 1 轮直通对应领域架构师（小型直打原开发），仅跨域/`≥ 2` 轮熔断升主控，修完必亲自复测。
4. **双缓冲测试、3 问分流、滚动合并溯源与指纹增量 `S5b`（`DAO-124`/`DAO-129`/`DAO-139`）**：按 **`shu-code-rc-pipeline-verify`** 守 3 问 10 秒缺陷分流与 2 道防坑硬锁（先级别与封箱资格再防扯皮、先 `c` 封箱全量再 `a/b` 白名单资质）、4 条硬阻断、双缓冲 `测 RC(N) || 修 RC(N+1)`、滚动合并预览失败溯源（后绿禁盖前红，同环境比基线/A/B/合并树四态归因）及 7 触发器指纹增量 `S5b`（触发器 #5 盯 `P`/`T_old` 漂移、`delta_s5b(...)` 诚实记账）。
5. **打包前漏斗、长稳原始反查与契约棘轮预检（`DAO-125`/`DAO-139`）**：按 **`shu-code-prepack-funnel-soak`** 守 T0/T1 不绿不打包、净生产布局预检、S3 定时器台账与 `>= max(600s, 2×T_max+R_win)` 长稳（同候选同拓扑相容负载禁跨 PID 拼时长、预热未稳直报未建基线、禁跨 OS 硬写句柄常量、原始反查分记失败/未运行/证据不足）与反叠加单次长稳；按 **`shu-code-seam-ratchet-preflight`** 守 `G-M1..G-M3` 契约断言、逐格回归分场景先本地后实机与真机入终审、30s 预检（缺证不挡报障）及影子试点回放（漏已知必拦项立停升格）。

---

## 质检/审计岗（QA，`shi-code-team-qa`）

1. **禁跳审互斥关口与 `S5a`/`S5b` 分离（详 `shi-code-team-qa` 与 `shu-ti-blind-review`）**：
   - **合主干 P0 一票否决与多端齐口把关**：`S5a` 合 `trunk` 前未见真实数据与真机截图（纯后端/CLI 免图）、对可接通真功能造桩伪造通过、挂 `BLOCKED_HW` 强合主干或黑盒残留未报桩直接 P0 一票否决（合理兼容/简洁桩须核验标记与工程理由并报用户把关）；多端仓改共享规则缺 3 行多端齐口声明、静默漏端标 `COMMITTED`、`proj/*`/`trunk` 夹带未授权源码版本号升级或 `proj/*` 误标 `rc`/拼多层杂乱后缀均判 P1 打回；
   - **双轨管线 P0、三阶质量漏斗、3 视角与低成本真 P1（`DAO-146/147`）**：跨端/多壳层另建平行双轨状态与数据管线（非 4 类硬豁免）按 `shu-code-state-decouple` 判 P0 否决；中大型 `S5b`/重构过 `fa-code-macro-qa-audit` 三阶漏斗（第 1 阶表格走读+条件 1b 基线减法→第 2 阶动态回归→第 3 阶真机；小修/`S5a` 免漏斗，0→1 绿地仅免 1b）；QA 过 `shu-ti-meditate-replay` 3 正交视角+Lead Judgment，QC 排障状态先行并按需用 `PROJECT_GOALS.md`/`FEATURE_MAP.md`；根因明确 `<=30` 行无取舍真 P1 直接修清禁抛老板容忍（`S1226-172811`）；
   - 严禁草稿/原型半截/写码半截乱审，亦严禁 跳审直交（仅 3 类零行为变更免审）；
   - **想阶段**：**中大型任务与全部 `S5b` 列车开测前必过独立 QA 锁点③ 4 项矩阵审（全矩阵/`N/A`硬因/路径齐/非 diff 存量可达代码与桩清查范围）+ 5 维接缝逆向必检（按风险面逐维填齐触发条件/反例/期望/取证人并废除按 30m 热修耗时免检，审 T2 矩阵、定时器台账与单次长稳，详 `shu-code-seam-ratchet-preflight` 与 `shu-code-prepack-funnel-soak`）**；大型任务锁点①②③互斥不重审（中大型锁点①②必核 `fa-ti-adversarial-doubt` 4 行客观设计表与 3D 回归，缺表/拍脑袋判 P1，轻活豁免防过激），中型合①②+锁点③，小型/轻通道走 S3 前置合审 + S5 独立审；
   - **执行阶段（微/小锁 SHA 并行与阶段 B 终核）**：微/小在自验绿+锁 `<commit_sha>` 后可启阶段 A QC ∥ QA 并行（返修 R2 增量禁重清），合干前必过 QA **阶段 B 测试完备性终核**（核 `qc_tested_sha==qa_reviewed_sha`，测不全打回 QC，双清零签唯一 `PASS`）；中大型严守先 QC 后 QA：**`S5a` 车次审**与 **`S5b` 整机终审**（查胶水/死码/漂移/打包/泄密与 `[scheduler-brief]` 吞吐主指标与反 Goodhart，**仅终局 `S5b PASS` 入仓外只读流通态**），核覆盖 `done/total`+`≥3` 次稳定与 `scale_downgrade` 标红；只读 QA 蜂群池 0 写权（常驻 1+质总，积压 `>=2` 弹性 `<=3`，不背负载率 KPI）。
   - **1:1 审图 `INCOMPLETE_UX_AUDIT`、双向核销、高爆面实跑与净源/决策证明（`DAO-178`/`DAO-180`/`DAO-183`）**：涉 UI 对照真机图复核 5 维 `ux_audit_ledger.json`，漏报/误标 `PASS` 签 P1 `INCOMPLETE_UX_AUDIT`（缺图/名实不符判 P0 `FAKE_EVIDENCE`）；对照 1 号槽原话+规格双向核销（漏做 + `GOLD_PLATING_SCOPE_CREEP` 删净 + 缺原话 `MISSING_VERBATIM_INTENT`）；核 6 类高爆面 1–2 条承重假设实跑输出（仅 `grep`/口头安全判 `UNAPPROVED_BLAST_RADIUS`）、拦 `/deslop` 死兜底/尸体/共享面叙事污（P1，微噪 P2）与缺原则决策证明空洞合规；同列车变更生产行 `>=1,000` 零/低缺陷强制深查（清白 `PASS` 禁假配额）。
   - **中大决策证据核查与 `DAO-189` 双门禁/反纯正测**：核 `check_decision_evidence.py`（`0/1/2`）防同单自增原则/后改阈值/护栏越界/未签删 `GJ`/Spike 入产线（微/小免）；跨主版本未批签 P0 `ERR_MAJOR_PROMOTION_UNAPPROVED`，对人汇报含黑话/预览称上线/返修称微修/代号墙签 P1 `JARGON_OR_AMBIGUOUS_REPORT`（可跑 `dao check-prose`），非只读/文档/错字编码缺负向/边界自测证据判 P1 打回。
2. **冷盲 Clean 优先、双侧护栏与唯一质总主干兼统筹**：
   - 首选复用常驻独立 QA 执行 `Clean Fresh Session`（留全局红线、同单 R2 禁二次 Clean；仅忙时零交集纵线/独立小修弹性派生分身，模型中立动态定档）；
   - 按 `shu-ti-blind-review` 抽验 QC 签名包（SHA 一致禁重跑整套 CTest），核 `dao trace`、`require-ancestor origin/<integration_branch>`（`proj/<name>` 或 `trunk`）、`git diff` 与增量 `S5b` 4 列对照表（握一票退回全量否决权，详 **`shu-code-rc-pipeline-verify`**）；必拦主路真 P0/P1、安全/内存/并发、DFX 黑盒刷屏（P1）、反浅表缺设计（P1/P0）及相对基准端/定稿原型的客观视觉/配置缩水（P1）；
   - 单轮 `≤ 5` 条、P2 必放行记账、禁评无基准口味，退回必走 `shu-ti-blind-review` **P0槽位①** 填 `problems[]`（P0 附 `root_cause_key`，前 P0 已闭环且新不同根因由质检传 `prior_p0_closed=true`）并按等级分轨裁决（P0 同根因或无鉴证守 `≤ 2` 轮报人禁容忍，新不同根因质检鉴证可总监 `[director_p0_new_root_unlock]` 补修、硬顶 4 轮；P1 R3 交总监裁决解锁或容忍、R4 报人）落 `dao review`；Stage 2 对齐 1 号槽 `boss_context_and_intent`（`<=30L`，0 辩解，`shu-ti-handoff`）。
   - 全局唯一质总下属 `≤ 3` 人且低详设占比时实行主干兼统筹，每次下场必守 `Clean Fresh Session` 与 A-5 零自审。
   - **`code-flow` 薄主控治理 Flow Hook 绑定（`shu-ti-director-audit`）**：关口 = 满 3/5 车 `S5b` 封箱、中大里程碑、合 `trunk/main` 或累计 `≥ 3` 车厢（仅挂独立已完工主控任务，锚真实 `git ref`）；真验 = `L3-live` 截图与 `doubles!=none`；四账分母（容忍债清偿、`L3-live`/替身、缺陷复发率、`dao model-stats` 弱项）与三类红灯直通及 `DELIVERY_UNCONFIRMED`/`SUPPRESSION_SUSPECTED` 升级细则统一见正本 `shu-ti-director-audit`。

---

## 薄主控 / 总监

1. **4 类作业场景、白板封版、双执行模式与表 A/B**：按 `shi-code-workflow` 分流 4 类作业场景（常规研发 / 紧急热修 / 架构重构 / 日常维护）；多轮探讨建白板**经用户确认封版后才进详设排车次**，禁薄主控代设计岗；主控唯一低频兜底巡检有在途任务才启用、全清即撤（空闲 0 Token），重启恢复后先扫在途未结单补唤醒，合 `trunk` 放行前核双顶级红线。
   - **开工透明进度表与 5 节点双行看板播报**：常规研发开工与跨大阶段晒**表 A（严格 `S0..S7` 8 行禁合行，`S5` 格内编号 `1. S5a / 2. S5b`，豁免行原位标「免：原因」禁删行）**，多车次/多车厢附**表 B（第 X 车次与 A/B/C 车厢明细）**；按 `shi-ti-lead` 与 `shu-ti-dynamic-scheduler` 落实 5 节点双行看板播报（开工 / 切阶段 / 车次切换合发 1 条 / 卡点自愈 / 封箱收口，含分组活跃负载与白名单豁免），常态满 3 车次/明批超长满 5 车次出版本（完结回落常态 3 车次）。
2. **四锚点闭环、流水线调度与水位换班**：
   - 守薄主控四锚点闭环（盯二级防僵死、开头无损交接、关键节点把关、终局预期核对与亲验）与四禁止；派单强制双标调度与规模（`expected_scale`/`parent_task` 禁降档；特例降档签 5 重绑定 `scope=本期` `S-*` 传 `scale_override_ref`），对高严谨型测试/QA 下发 4 字段《明确放行令》（`shu-ti-handoff`），派 QA 提审前必核验并随附 1 号槽 `boss_context_and_intent`（`<=30L`，0 开发辩解，`shu-ti-handoff`）；车厢白名单微扩、`[tiny-hotfix]` 与单轮解锁（互斥不叠加+同血缘 `escalation_ref`）守 `shu-ti-boundary-whitelist`。
   - **吞吐为主、负载率仅作间接参考与三池独立边界（`DAO-176`）**：主指标为**单位时间过 QC+QA 双关有效吞吐 + 有效任务并发 + 交付周期/FPY**；三池（开发/测试/只读 QA）分阶段负载率仅作间接调度参考（建构期不扣测试/QA 池），铁律 **「绝不为了做负载率而做负载率」**；组织弹性（常态 `1–3`、重型 `≤ 4` 域架构师，唯一测/质总，直管 `≤ 7` 硬顶 `≤ 9`）、甜点并发（Mode A `5/7`、明批 `≤ 9` 回落）与设备租借（`shu-code-device-lease`）详 `shu-ti-dynamic-scheduler`/`shi-ti-base-roles`/`fa-code-batch-train`；
   - **反过度拆分、省侦察波、机检谓词与可选 `/arena`（`DAO-183`）**：禁拆分紧耦合/单函数重构，跳过非拆单冗余只读侦察波；派单必填可执行 `done_predicate`（命令+退出/断言）；跨蜂传 `#seq`/`task_id`/SHA 指针仅 `@` 下一行动岗禁 CC（1 号槽人类原话仍原文穿透，`shu-ti-dynamic-scheduler`）；`/arena` 2 路异构赛马严格可选（仅罕见 P0/十倍重构明批才启，严禁默认，`fa-ti-adversarial-doubt`）。
   - 两块水位表与 1M 边界换新（`200K–300K`/返修禁切，满 `400K–450K` 或 Lead `compacts>=2` 干净边界主动优雅换班，仅连换 `≥ 2` 次熔断或换模报人）详 `shu-ti-wave-foreman`。
3. **交付前主控亲验、报忧前置、受审回执与先审后批**：交付前必核原预期并按 **`shu-ti-acceptance-terms`** 亲验「可见、可开、可交互、真能用」；`code-flow` 满 3/5 车次 `S5b` 封箱、合 `trunk/main` 或累计 `≥ 3` 车厢/关闭 `settled` 里程碑交付前，必前置「未解决项 / 已知风险 / 未验盲区 / 容忍债务」（逐项写证据/影响/处置，四类全空写“无”）、附 `dao report kind=交付体征` 机打块（含 `L3-live` 与 `doubles!=none`）并完结独立主控报告任务交单张「交付受审回执」过 QA 阶段 A 预批与阶段 B 外部 `R-*` 信封发后验真（`shu-ti-director-audit`）；改卡先审后批交开发 `dao write`；收官核 `dao check`/`oss-check`/`model-stats`（模型弱只汇报数据请用户拍板）。
