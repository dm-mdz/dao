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
   - 流程卡 `shi/public/workflow/`：`shi-code-workflow`（4 类作业场景总路由：场景 1 常规研发 `shi-code-think-flow` → `shi-code-exec-flow`；场景 2 紧急热修 `shi-code-hotfix`；场景 3 架构重构降熵 `shi-code-de-entropy`；场景 4 日常维护巡检 `shi-code-maint-loop`；体检分诊查 `fa-code-de-entropy-triage`）；
   - 岗位卡 `shi/public/workflow/roles/`：`shi-code-team`、`shi-code-team-common` + 8 张独立岗位卡；
   - **研发流核心正本**：三层分支与满 3/5 车次出版本查 **`fa-code-batch-train`**；工作区定额与 5 步双关查 **`shu-code-worktree-merge`**；S1–S2 架构四表查 **`shu-code-four-tables-parity`**；S5 实景渗透与批量 GUI 查 **`shu-code-e2e-penetration`**；分栈行数与门禁总表查 **`qi-code-build-gates`**；契约接缝三门禁（`G-M1..G-M3`）、逐格回归棘轮、锁点③ 5 维逆向与 30s 预检影子试点查 **`shu-code-seam-ratchet-preflight`**；
   - 偏好包按 3×3 就近覆盖（`private > protected > public`，`L2 > L1 > L0`）；临时任务单放 `shi/private/tmp/`（不入正式库、不开源）。
2. **研发硬底线（永不妥协）**：
   - **顶级红线 1（合主干前真机验收、禁伪造桩与 QA 一票否决）**：新增/修改/受影响及基础功能合入 `trunk` 前必过真实数据与真实设备验收（涉可见 UI 必含真机截图，纯后端/CLI 免图仍须真数据），禁凭 L1 单测或挂 `BLOCKED_HW` 带未验项合主干（缺硬件留专题分支挂起）；测试阶段严禁对已可接通真功能造桩伪造通过，合理兼容/简洁桩必经 QC/QA 清查标记、定性并附工程理由报用户把关，独立 QA 一票否决（正本见 `fa-ti-test-double-boundary`、`fa-code-verify`）。
   - **顶级红线 2（交接显式唤醒与巡检按需启撤）**：完工提审、遇阻、补发、关单 4 类交接节点必显式唤醒上游，禁只回消息不唤醒进 `IDLE`；主控唯一低频兜底巡检有在途任务才启用、全清即撤（空闲 0 Token），服务重启恢复后先扫在途未结单补唤醒。
   - **引擎四道硬门禁与禁跳审（①设计依据 + ②防降档）**：① 进 `stage="做"`/`"S4"` 必带真实 `design_artifacts`（独立小型任务 `≤ 2` 文件与轻通道 `2–8` 文件传 10–30 行 `brief_design` 并过 S3 前置合审 + S5 收尾独立审；仅 3 类零行为变更免审，详 `shu-ti-blind-review`）；**分档永不裁设计、测试、真验与禁跳审，禁薄主控代设计岗**；② **排期与规模独立防降档（`DAO-119`）**：横向车厢与纵向体量正交不替代，派单强制双标 `expected_scale`/`parent_task`，引擎硬拦 `SCALE_DOWNGRADE_BLOCKED`（特例降档仅凭总监/用户 5 重绑定 `scope=本期` `S-*` 传 `scale_override_ref` 放行并在 `status`/`trace` 标红）。
   - **引擎四道硬门禁（③红区拦截 + ④交账回执）**：③ 红区（`compact_count >= 5`）引擎硬拦新开 `start-task`（仅 `rework_of` 或 `handover=true` 放行）；④ 交付核 `dao status --task` 返回 `deliverable=true` 并回显 `delivery_receipt`。
   - **`code-flow` 4 项机械硬拦（`DAO-142`，`yong/code-flow/config.toml` `[gate]`，正本 `qi-code-build-gates` 做法·五）**：Gate 1 车厢 `<=5`/冲刺 `9` `[GATE1_ACTIVE_CARRIAGE_CAP]`、1 车次 1 共享 worktree 联动上限 `1+3/5+1=5/7`（常态 5/明批长任务 7，不硬死 `<=5`）且 `prunable==0` `[GATE1_WORKTREE_QUOTA]`、1 项目 1 共享支（未合 `proj/*`/`*-int` `<=1`）`[GATE1_INTEGRATION_BRANCH_CAP]`（第 2 条 P0 `[GATE_P0_WIP_EXCEEDED]`）；Gate 2 满 3/明批 5 车次未出包 `[GATE2_RC_CUT_WATERGATE]`；
   - **左移查单与清理核销（Gate 3–4）**：`start-task`（`1500ms`）+ `.githooks/commit-msg`（`1.5s`）拒假单 `[GATE3_TRACKER_ISSUE_NOT_FOUND]` 及 S5a 返修无单/仍 `NEW`（`[GATE3_REWORK_MISSING_TRACKER_KEY]`/`[GATE3_TRACKER_STATUS_STILL_NEW]`）；S5a 未合积压 `>=2` 报 `[GATE4_S5A_MERGE_BACKLOG]`，合流/发版/清理 `finish` 验清理 `[GATE4_WORKTREE_CLEANUP_INCOMPLETE]`（7 类阴阳豁免不伤只读/合流/首条 P0）。
   - **禁删弱既有断言 + 5 大禁跳关口**：改老预期必单列「旧预期 / 新预期 / 规范依据」经审批；`G-no-stub`、`G-core-path`、`G-live-seam`、`G-idle-cpu-1pct`、`G-doubt-reconciled` 禁一线单方面跳过；已确认暂未实现的原 UI 入口禁擅删，须保留并如实说明。
   - **框架加锁与双通道**：加锁期日常开发与本项目私有包 `dao draft` 放行，框架与公有规则缺口走 `dao report-gap`，严禁绕锁直改；对人中文大白话、AI 间电报体英文，下行老板原话与红线经 `active_redlines` 无损直达（详 `shu-ti-handoff`）；开任务必传 `--stage`，`finish` 前必做 10 秒 3 项自核（开关字面量/白名单交集/`coupled.toml` Pointer-Sync，详 `shi-ti-base-common`）。
3. **纯净本机与外服兼容**：有 `TRACKER_HUB_URL`/`dao-code` 走四账互引（`doc/tc/tracker/verify`）；无外服自动降级用 `dao` 本机账本（`dao problems`/`dao queue`）闭环。

---

## 岗位（施工执行线与架构/发布）

1. **开工必读、车次共享工作区（`5/7`）与 1 项目 1 共享支 5 步双关**：读 `shi-ti-base-common`、`shi-code-team-common` 与本岗卡（`shi-code-team-{arch,core,fe,mobile,integrate,release}`）；多端仓改共享业务规则须附 **3 行多端齐口声明**禁静默漏端标 `COMMITTED`（正本见 `shu-code-four-tables-parity`），完工提审/遇阻/补发必显式唤醒上游禁不唤醒进 `IDLE`。
   - 实行 **1 项目 = 1 共享开发支 + 1 车次 = 1 共享 worktree（`--max-worktrees` 节奏联动上限 `1 主仓+3/5 车次+1 复用 wt-qc` = 常态 `5`/明批长任务 `7`，废除旧 1 人 1 区且不硬死全局 `<=5`，严禁按人/单/返修/SHA 增殖）**；同车次互斥白名单就地编辑并共享编译（按白名单 `git add/commit` 防 `index.lock`，短命本地 ref/detached HEAD 过关直合同一共享支，无依赖车次并行直合；含 submodule 用 `worktree remove --force && prune`，正本 **`shu-code-worktree-merge`**）；项目车次（`feat/t<N>-<单号>`）与小修锚 `origin/proj/<name>`，`trunk` 小修 `fix/<单号>` 锚 `origin/trunk`；**车厢继车次体量禁降 `scale=small`（带 `expected_scale`/`parent_task`）**；宽泛授权守 4 字段《明确放行令》（`shu-ti-handoff`）。
   - 拉最新目标主干施工 → L1 绿过 `require-ancestor origin/<target>` 导出 `build/` 外不可变快照交测后**立即去领下一个空闲车厢**不坐等 → 同分支返修用单槽命名 `git stash push -u -m "wip/<branch>/<task>"`（跨分支救 `trunk` P0 优先拉空闲临时 worktree，禁裸 `wip:` 提交）→ 独立 QC+QA 双关全过按单写合流队列合入目标主干；**永久禁直推 `main`/公网；三层分支对应三档版本 1:1（`proj/*` 仅内测标 `-dev`/7位短SHA禁叫 `rc` 与拼多层杂乱后缀，`trunk` 才打 `vX.Y.Z-rc.N` 预发布候选且不改源码，仅老板拍板 `trunk->main` 合入时升受控源码语义版本号打 `vX.Y.Z` Tag；非代码流不适用、构建元数据/商店 build 号免，详 `shi-code-team-release` 原则 6）**；内网临时 RC 守 4 锁（`git remote get-url --push --all` 推删双检，禁触 `main`/`trunk`/`proj/*`/`release/*`）与三层指纹增量，`[tiny-hotfix]` 守 `shu-ti-boundary-whitelist`。
2. **阴阳两类选卡与 `roles:` 自动降噪**：阴类固定步按卡号用 `dao select-chain` 一次选齐（同类用 `dao reuse`）；阳类创新步带「入口道卡 + 目的」调 `dao search`（自动按本岗过滤并置顶偏好包，跨岗加 `--all-roles`）。
3. **交回前全量自检 + 一步 `finish`**：跑 `git diff` 查 0 越界/0 删弱旧断言、完成 10 秒 3 项自核、守 `qi-code-build-gates` 5 档行数红线与 `floor-guard` Cat 7 反寄养、跑齐本栈门禁与高观测模块 L0–L3 DFX 自检（`fa-code-design-review`），调一步 `dao finish` 核 0 `MISMATCH` 与 `deliverable=true`，交 `≤ 20` 行电报体回报并回显 `delivery_receipt`；返工续原会话保缓存。
4. **领域架构师职责与按需串联**：常态 `1–3` 位领域架构师（重型多车次按 `fa-code-batch-train` 经授权扩至 `≤ 4` 位），高上下文保护（即便直管 `≤ 3` 人也降常规编码，禁套用轻职能主干兼统筹），负责 `W0` 共享契约先行、S1–S2 四表（`shu-code-four-tables-parity`）、无依赖 独立车厢增量放行与**产后设计一致性把关**（查契约漂移、跨车厢重复造轮子与影子状态，不替代 QC/QA）；单/双域兼 L2a，仅 `≥ 3` 域复杂集成按需启 `shi-code-team-integrate`。

---

## 测试岗（QC，`shi-code-team-test`）

1. **全局唯一测总、只测不代修与 `S5a`/`S5b` 分层（`DAO-143`）**：独立会话运行、禁代改业务码，开发自报按未验证复核；接测前核目标主干（`origin/proj/<name>`/`origin/trunk`）实时祖先 `<commit_sha>`（Git 仅用 `commit_sha` 免逐文件 `sha256`，仅 1–4 终安装包可选，`outputs[]` 限 1–4 终交付）；合 `trunk` 前必实测真数据与真机截图（纯后端/CLI 免图仍须真数据，缺硬件挂专题分支禁合干），`L2b`/`L3` 禁对真功能造桩，须清查兼容桩标因报用户与 QA。
2. **`S5a` 车次增量预算 vs `S5b` 列车封版与四档裁剪**：
   - **`S5a` 车次（仅非 `trunk` `proj/<name>`，L2b · 一/二轮）**：守增量范围预算 `<=15m`（绝非跳测红线：必跑编+L1+主路冒烟+`git merge-tree`+对齐 `DAO-142` Gate 2 的 S5a QA，剔除 1h 长稳与重复跨端全矩阵；**改协议/底座/鉴权/Schema 保 `DAO-139` 全量本地/仿真 T1**），清零 P0/P1 合回 `proj/<name>`（**严禁 `S5a PASS` 进入只读流通态**）；
   - **`S5b` 封箱（每 3/5 车次仅跑 1 次，全端 L3 · 一/二轮）**：在 `proj/<name>` 封箱出内测包（非 `rc`，反合 `trunk` 后由 `trunk` 打 `vX.Y.Z-rc.N`）跑全端真包冷启、多步 GUI 批跑落图 + `cua_batch_runner.py` 拼图审图、重大链路《实机功能测试报告》与真进程时序 E2E、实景六必测、高观测故障注入、图形/音视频终态 4 准入、OS 冷启 4 项、多端齐口、并排双图核销、空载 `< 1.0% CPU` 与 10m 探索（正本 **`fa-code-verify`**/`shu-code-e2e-penetration`；交互 GUI 走控件树+3 照妖镜模板 `qi/public/templates/` 交 3 字段回执，纯 CLI 免）；
   - **`S5b` 终审与两级 QA（模型中立）**：二轮黄金旅程 `doubles=none` `100%` 全绿移交终审（日常 QA 担 U1/`S5a`，唯一待命波尾异构终审员日常 IDLE、仅 `S5b` 封箱召 1 次），**仅终局 `S5b PASS` 入仓外整包只读流通态**；2 轮纸面设计歧义仅 QA/P1 R3 总监可授不可合入 `EMPIRICAL_SPIKE_REQUIRED`（`shu-ti-blind-review`）；
   - **四档裁剪、覆盖与稳定性双核及签名包**：小型/轻通道跑定向增量编译与直接关联单测直验，中型合跑 L2a/L2b，大型完整跑齐 4 层多轮（详 `fa-code-wbs-concurrency`）；`S5a`/`S5b` 交账必附签名实证包（命令/退出码/白名单 SHA/边界披露）、**对照已批 S3 矩阵的精确 `done/total` 与关键主路/冷启/断连重连/异常恢复连续 `≥ 3` 次通过稳定性实证（拒单次碰运气绿；纯静态文档免压力循环）**；执行隔离实机操控前核对上游 4 字段《明确放行令》（`shu-ti-handoff`）；实机/仿真测试交付按 `fa-code-verify` 做法·二 P0 固定槽位填报。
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
   - **执行阶段**：**`S5a` 车次代码审**（车次测试通过后合目标主干前）与 **`S5b` 发版前整机终审**（列车联调全绿后合 `main` 前，专查跨车次胶水、死码、配置漂移、打包、开源泄密与主控 100% 账本/WT 可核 `[scheduler-brief]`，详 `shu-ti-dynamic-scheduler`，**需实机验收项必见真机证据入最终签发，禁把真机前实验室审核当最终放行**；`S5a`/`S5b` 独立按 `shu-ti-blind-review` 分级裁决），**必核测试交付双核（覆盖完整性 `done/total` + 运行态关键主路/冷启/重连/恢复 `≥ 3` 次稳定实证，拒单次碰运气绿）与 `dao trace` `scale_downgrade` 标红**；其余 3 类作业场景对齐详见 `shi-code-team-qa` 原则 1。
2. **冷盲 Clean 优先、双侧护栏与唯一质总主干兼统筹**：
   - 首选复用常驻独立 QA 执行 `Clean Fresh Session`（留全局红线、同单 R2 禁二次 Clean；仅忙时零交集纵线/独立小修弹性派生分身，模型中立动态定档）；
   - 按 `shu-ti-blind-review` 抽验 QC 签名包（SHA 一致禁重跑整套 CTest），核 `dao trace`、`require-ancestor origin/<integration_branch>`（`proj/<name>` 或 `trunk`）、`git diff` 与增量 `S5b` 4 列对照表（握一票退回全量否决权，详 **`shu-code-rc-pipeline-verify`**）；必拦主路真 P0/P1、安全/内存/并发、DFX 黑盒刷屏（P1）、反浅表缺设计（P1/P0）及相对基准端/定稿原型的客观视觉/配置缩水（P1）；
   - 单轮 `≤ 5` 条、P2 必放行记账、禁评无基准口味，退回必走 `shu-ti-blind-review` **P0槽位①** 填 `problems[]`（P0 附 `root_cause_key`，前 P0 已闭环且新不同根因由质检传 `prior_p0_closed=true`）并按等级分轨裁决（P0 同根因或无鉴证守 `≤ 2` 轮报人禁容忍，新不同根因质检鉴证可总监 `[director_p0_new_root_unlock]` 补修、硬顶 4 轮；P1 R3 交总监裁决解锁或容忍、R4 报人）落 `dao review`；Stage 2 对齐 1 号槽 `boss_context_and_intent`（`<=30L`，0 辩解，`shu-ti-handoff`）。
   - 全局唯一质总下属 `≤ 3` 人且低详设占比时实行主干兼统筹，每次下场必守 `Clean Fresh Session` 与 A-5 零自审。
   - **`code-flow` 薄主控治理 Flow Hook 绑定（`shu-ti-director-audit`）**：① 关口与防拆单 = 满 3/5 车次 `S5b` 封箱、独立中大里程碑、合 `trunk/main` 或累计 `≥ 3` 车厢/关闭 `settled` 里程碑（治理审单仅挂独立已完工主控任务，禁碰产线任务防误清容忍债，发版锚真实 `git ref/cutoff_ts`）；② 真验与替身 = `L3-live` 真机截图与 `doubles!=none`（枚举 `none/loopback/mock/partial`）；
   - **节点 3 四账分母与红灯直通**：账 1 清偿率分母 = 期初未结容忍债 ∪ 周期新签发容忍债（按 `review_id` 去重，撤回单列排除收窄）；账 2 `L3-live`/替身分母 = 时间窗内已交回非放弃任务总数（`unspecified` 单列缺失率）；账 3 复发率分母 = 时间窗内总缺陷数（`backfilled`/`reviewed` `problem`+`problems[]` 首项去重）；账 4 = `code-flow` `dao model-stats` 弱项，全 3 类红灯由顶层授权 QA 主动原文直呈，缺/未确认回执标 `DELIVERY_UNCONFIRMED` 走独立升级（超时拒传标 `SUPPRESSION_SUSPECTED`）。

---

## 薄主控 / 总监

1. **4 类作业场景、白板封版、双执行模式与表 A/B**：按 `shi-code-workflow` 分流 4 类作业场景（常规研发 / 紧急热修 / 架构重构 / 日常维护）；多轮探讨建白板**经用户确认封版后才进详设排车次**，禁薄主控代设计岗；主控唯一低频兜底巡检有在途任务才启用、全清即撤（空闲 0 Token），重启恢复后先扫在途未结单补唤醒，合 `trunk` 放行前核双顶级红线。
   - **开工透明进度表与三节点播报**：常规研发开工与跨大阶段晒**表 A（严格 `S0..S7` 8 行禁合行，`S5` 格内编号 `1. S5a / 2. S5b`，豁免行原位标「免：原因」禁删行）**，多车次/多车厢附**表 B（第 X 车次与 A/B/C 车厢明细）**；按 `shi-ti-lead` 落实播报①（第 1/2/3 车次与车厢总表）、播报②（车次切换合发 1 条）、播报③（车次与封箱出包收口），常态满 3 车次/明批超长满 5 车次出版本（完结回落常态 3 车次）。
2. **四锚点闭环、流水线调度与水位换班**：
   - 守薄主控四锚点闭环（盯二级防僵死、开头无损交接、关键节点把关、终局预期核对与亲验）与四禁止；派单强制双标调度与规模（`expected_scale`/`parent_task` 禁降档；特例降档签 5 重绑定 `scope=本期` `S-*` 传 `scale_override_ref`），对高严谨型测试/QA 下发 4 字段《明确放行令》（`shu-ti-handoff`），派 QA 提审前必核验并随附 1 号槽 `boss_context_and_intent`（`<=30L`，0 开发辩解，`shu-ti-handoff`）；车厢白名单微扩、`[tiny-hotfix]` 与单轮解锁（互斥不叠加+同血缘 `escalation_ref`）守 `shu-ti-boundary-whitelist`。
   - 双池编制（连 `≥ 2` 车次晋升）、组织弹性（常态 `1–3`、重型 `≤ 4` 域架构师，唯一测/质总，直管建议 `≤ 7` 硬顶 `≤ 9`）、甜点双模式（Mode A `5/7`、明批 `≤ 9` 回落）与实证分档动态均值（小免 / 小池 `2<=Pool<=5` 取 `Pool-1` / 大池中 `40%–55%` / 大 `55%–70%`，物理满槽或持续 `>=80%–85%` 拥堵才刹车）及 `< 40%` 三类合法豁免详 `shu-ti-dynamic-scheduler`、`shi-ti-base-roles`、`fa-ti-orchestrate`、`shu-ti-wave-foreman` 与 `fa-code-batch-train`；两块水位表与 1M `≥ 40–45 万` 边界换新（`200K–300K`/返修禁切、仅连换 `≥ 2` 次熔断或换模报人、模型中立禁私切）详 `shu-ti-wave-foreman`。
3. **交付前主控亲验、报忧前置、受审回执与先审后批**：交付前必核原预期并按 **`shu-ti-acceptance-terms`** 亲验「可见、可开、可交互、真能用」；`code-flow` 满 3/5 车次 `S5b` 封箱、合 `trunk/main` 或累计 `≥ 3` 车厢/关闭 `settled` 里程碑交付前，必前置「未解决项 / 已知风险 / 未验盲区 / 容忍债务」（逐项写证据/影响/处置，四类全空写“无”）、附 `dao report kind=交付体征` 机打块（含 `L3-live` 与 `doubles!=none`）并完结独立主控报告任务交单张「交付受审回执」过 QA 阶段 A 预批与阶段 B 外部 `R-*` 信封发后验真（`shu-ti-director-audit`）；改卡先审后批交开发 `dao write`；收官核 `dao check`/`oss-check`/`model-stats`（模型弱只汇报数据请用户拍板）。
