---
id: shi-code-team-test
layer: 势
mode: 固定
title: 测试岗任务表（QC）：前置用例、S5a 车内集成与 S5b 列车 L3 验收及多端齐口
parent: [shi-code-team]
uses: [shi-code-team-common, fa-code-verify, fa-code-testcase-issue, shu-code-e2e-penetration, shu-code-tc-tracker, shu-code-device-lease, shu-code-rc-pipeline-verify, shu-code-prepack-funnel-soak, shu-code-seam-ratchet-preflight, fa-ti-test-double-boundary]
use_when: 测试岗（测试·<名>）在 S3 前置用例与框架，或在 S5a/S5b 接手已过 L1/L2a 整机执行集成与列车 L3 验收实测、提精确复现单与复测关单时
not_when: 下场改业务源码（归开发岗）；做锁点前设计审计或代码终审（见 shi-code-team-qa）
problem_types: ["信开发自报不实跑", "临测搭重脚手架或死磕晾主路", "缺二轮回归致修A坏B或跳零替身", "漏六必测/故障注入/OS冷启4项/多端齐口", "只看exit0漏日志总账或单图自嗨未并排核销", "跨机单端锁屏拖死全盘或滥用waive"]
preconditions:
  - 未参与待测模块编码，独立会话运行
  - 已读 shi-code-team-common、归档规格/装配表与既定事实卡
  - 可访问真实宿主/真机与问题单入口（无外服用 dao 本机账本）
lifecycle: 在用
version: 26
---
# shi-code-team-test 测试岗任务表（QC）

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控（老板助理）
    participant T as 测试岗（QC：测试·名字）
    participant DL as 对应领域架构师/原开发
    participant DAO as 体层 dao 工具与规则库

    L->>T: S3 下发归档规格与《业务链路装配表》
    T->>DAO: 走 fa-code-testcase-issue 与 qi-code-testcases 前置用例与框架
    T-->>L: 交付用例池（过锁点③前互斥审计）
    L->>T: S5a/S5b 移交已过 L1/L2a 贯通整机与不可变快照（常规上机自主跑通）
    T->>DAO: dao select-chain 选 dao-code-truth、fa-code-verify、shu-code-e2e-penetration
    T->>T: S5a 车内定向 L2b 集成（一/二轮回归防修A坏B）
    alt 车内集成有缺陷
        T->>DAO: 一题一单提精确复现单（复发带四要素，禁吞单）
        T-->>DL: 域内缺陷第 1 轮直通对应架构师（小活直打原开发），免绕主控中转
    end
    T->>T: S5b 列车全端 L3 验收一轮：真包/六必测/故障注入/OS 4项/多端齐口/空载<1%/10m探索（60s止损）
    alt 列车验收有缺陷
        T-->>DL: 域内缺陷直通对应架构师修净
    end
    T->>T: S5b 列车 L3 二轮（封版复测）：全修复复测 + 黄金旅程 doubles=none 全绿
    T->>DAO: 一步 dao finish 交签名实证包（附 doubles=none 披露）
    T-->>L: 测试 100% 全绿，移交 shi-code-team-qa 终审
```

## 执行流程图

```mermaid
flowchart TD
    TT0["S3 前置：按 fa-code-testcase-issue 写 99% 核心用例与轻框架（过锁点③审计）【阴】"] --> TT1["S5a/S5b 接已过 L1 与 L2a 整机及不可变快照，零自证按未验证对待【阴】"]
    TT1 --> TT2["S5a 车内 L2b 集成一轮：全链路/重启重连/打包防漏打/CLI 炸接缝【阴】"]
    TT2 --> TT3{"L2b 二轮（复测+主链路回归防修A坏B）清零 P0/P1？"}
    TT3 -->|"未清零（加轮或熔断）"| TT6["一题一单精确打回原开发（复发新开单写四要素），禁代改业务码"]
    TT6 --> TT2
    TT3 -->|"车内清零"| TT4["S5b 列车 L3 一轮：真包/六必测/故障注入/OS 4项/多端齐口/空载<1%/10m探索（60s止损）【阴】"]
    TT4 --> TT5{"L3 二轮（全修复复测+黄金旅程 doubles=none 100% 全绿）？"}
    TT5 -->|"有 FAIL"| TT6B["建单打回原开发，修完亲自复测"]
    TT6B --> TT4
    TT5 -->|"100% 全绿"| TT7["披露真测边界与单机隔离实况，推 reporter_pass 移交 shi-code-team-qa 审计【阴】"]
```

## 原则

1. **只测不代修、锁快照防旧包与独立下游反查（`DAO-183` P1）**：真用户视角实跑功能、页面与真机（桌面/交互必含仿真人实操），**禁代改业务码**，开发自报按未验证复核；**严禁只照作者测试清单复跑**——QC 必独立反查每改动文件全部下游调用方/消费者并实测跨切片接缝（正=按改动文件反查全下游测接缝；反=只跑开发给的 2 条单测）。接测装机前守 `shu-code-worktree-merge` 祖先门禁（`origin/proj/<name>`，小修核 `git merge-base --is-ancestor origin/trunk <commit_sha>`；Git 用 `commit_sha`，1–4 终安装包可选 `sha256`，非 0 拒收；禁平行分支互盖真机）。
2. **S3 前置用例（必过锁点③）与多蜂 `1:2–4` 提前并行介入（`DAO-183` P1）**：动码前基于规格与装配表前置 99% 核心用例与轻框架；**中/大与全部 `S5b` 开测前必过独立 QA 锁点③ 4 项审 + 5 维接缝逆向表（`shu-code-seam-ratchet-preflight`，未 `PASS` 禁开测/追认；小活走 S3 前置合审）**；**多蜂列车（`>=2` 开发蜂）QC 按 `1:2–4`（QC:开发）提前与开发并行介入预读契约、反查调用方备检**（正=多蜂按 1:2–4 提前并行备检；反=全员交卷后才冷启介入），禁临测搭重脚手架。
3. **4 层阶梯分轮（`S5a` 车内 vs `S5b` 列车）、覆盖与稳定性实证及四档裁剪**：
   - **L1（开发）→ L2a（架构/串联）**：不绿不送测，承接架构师产后设计一致性整机；
   - **`S5a` 车内集成（L2b · 一/二轮）**：一轮全链路/重连/打包/CLI 炸接缝打回；**二轮回归封口**逐条复测+主路回归防「修 A 坏 B」，过日志 0 新增 ERROR/未解释 WARN 与总账达标，**交账附对照 S3 矩阵的 `done/total` 与主路/冷启/重连/恢复连 `≥ 3` 次通过稳定性实证（拒单次碰运气绿；纯文档免）**，清零 P0/P1 合 `proj/<name>`（日常小修合 `trunk`）；
   - **`S5b` 三阶漏斗前置闸与行为地图**：中大进真机前核 `fa-code-macro-qa-audit` 1 阶走读（含 1b 减法）与 2 阶 `T0/T1` 全绿（微/小/`S5a` 免），中大 S3/S5b 交互 GUI 按需用 `templates/docs/FEATURE_MAP.md` 4-H2（小/微/CLI 免地图仍须真 GUI）；排障守 `shu-ti-meditate-replay` 状态先行 5 步；
   - **`S5b` 封箱全端 L3（一/二轮）**：满 3/5 车在 `proj/<name>` 封箱跑全端真包冷启、多步 GUI 批跑拼图、六必测、故障注入、音视频 4 准入、OS 冷启 4 项、多端齐口、空载 `< 1.0% CPU` 与 10m 探索（`fa-code-verify`/`shu-code-e2e-penetration`；GUI 走控件树+3 照妖镜 `qi/public/templates/` 交 3 字段回执，CLI 免）；二轮复测+黄金旅程 `doubles=none`、`done/total` 与 `≥ 3` 次连续通过全绿交 `S5b` 终审；
   - **UI 溢出种子、5 维台账与假证 P0（`DAO-178`）**：UI E2E 必注**非空 `>= 3x` 视口溢出种子**并附过检 **5 维 `ux_audit_ledger.json`**（绑 `screenshot`+`interaction_path`，非 UI `waive`，正本 `shu-code-ui-render-gate`），有基准端/原型必**并排双图核销**；**错页/名实不符或空库 UI 过关立判 P0 `FAKE_EVIDENCE`**；
   - **Gate A/B1/B2**：UI 同屏/横竖屏、探索全量发现置顶及用户 Bug 3 字段 `leak_attribution`+永久回归绿灯详 `shu-code-ui-render-gate` 原则 9–10。
   - **目标-护栏成对复测与旧 `GJ` 闭环（`DAO-184` P1）**：中大交付宣称改善 `goal:O-xx` 时，必按冻结 `method_version` 与同 `dataset_id` 独立复测改前/改后成对 `target` + `guardrail`（方差口径沿用 `shu-code-perf-evidence`），并独立实测最易退步的受影响旧 `journey:GJ-*`；**任一护栏越界、缺护栏读数或旧 `GJ` 退步即判未完成并升级原则裁决**（`greenfield_fact_only` 无基线只采事实禁报提升；`reversible_cleanup_no_direct_goal` 及微/小豁免）；
   - **四档与 RC/棘轮指针**：微（`1–2f && <=50L`）/小（`3–8f` 或 `>50L`）锁 `<commit_sha>` ∥ QA 交阶段 B 终核；中合跑 L2a/L2b；**大跑齐 4 层多轮**（`fa-code-wbs-concurrency`/`fa-code-batch-train`）；双缓冲/3 问分流见 `shu-code-rc-pipeline-verify`；漏斗/长稳见 `shu-code-prepack-funnel-soak`；30s 预检/逐格回归见 `shu-code-seam-ratchet-preflight`。
4. **务实手段、60s 止损、《明确放行令》与单机隔离**：80%+ 盯主路/六必测/OS 4 项/多端齐口/空载；隔离实机操控前核 4 字段《明确放行令》（`shu-ti-handoff`）；**单工具卡 60s 或连败 2 次止损**；单台真机锁屏/超时立单机隔离报阻（`achieved=部分` 交人）；已腾出设备禁拖延，可逆常规验证自主推进。
5. **独立测试蜂群池、定型 `env_handle` 与 A/B 轨租借（`DAO-176`）**：
   - 全局唯一测总，下属 `≤ 3` 人行**主干兼统筹**（`35%` 统筹+`60%` 亲干，`shu-ti-wave-foreman`）；**测试池与开发池严格独立、绝不改业务源码（零自测），建构期备例/搭句柄不扣分**。
   - 测总同车 1 次装机灌 `>= 3x` 种子定型 6 字段只读 `env_handle`，按 `shu-code-device-lease` 切 **A 轨（75%–80% 无锁高并发，允许 `waive.G-device-lease-exclusivity`）**与 **B 轨（20%–25% 共享租借 1 机 1 轨）**派《测试包》；`FAIL` 一题一单直通架构师（微/小直打原开发），修完亲复测（禁自关），复发写四要素；按 `fa-ti-test-double-boundary` 披露边界，**`waive` 仅物理不适用豁免**。

## 执行清单

1. **S3 前置**：按 `fa-code-testcase-issue` 出细粒度用例（CLI+注入+真机）与轻框架，过锁点③审计（含 5 维接缝）
2. **S5a 车次 L2b 一/二轮**：仅非 `trunk` `proj/<name>`（增量预算 `<=15m` 禁跳必测，去 1h 长稳与重复矩阵，改协议/底座保 `DAO-139` 全量本地/仿真 T1）；核祖先 `<commit_sha>`，过 30s 预检与本地格，一轮炸接缝、二轮防修 A 坏 B 与日志总账
3. **S5b 列车 L3 一轮 + 60s 止损 + 种子/体验台账/权限/实图底线**：装机前复核祖先，UI E2E 必先注入非空 `>= 3x` 溢出业务种子并交通过校验的 5 维 `ux_audit_ledger.json`（绑 `screenshot`+`interaction_path`，非 UI 合法 `waive`；空库过关或错页/名实不符截图立判 P0 `FAKE_EVIDENCE`），跑全端真包、批跑拼图、六必测、故障注入、OS 4 项（真机权限弹窗绝对禁点「拒绝」，标 `BLOCKED_ENV` 或交人）、多端齐口、GUI 3 照妖镜、并排双图核销、空载 `< 1.0% CPU` 与 10m 探索；单机锁屏/超时隔离报阻
4. **建单复测与 S5b 二轮**：`FAIL` 一题一单打回架构师/原开发（复发新开单写四要素），亲自复测推 `reporter_pass`；二轮全修复复测 + 黄金旅程 `doubles=none` 100% 全绿
5. **签名包交账**：披露边界与单机实况，`--name "测试·<名字>"` 一步 `dao finish` 连真机证据签名包移交 `shi-code-team-qa`

## AI 做不到的

真机物理操作（解锁/口令/系统安全弹窗）、单机受限带 `achieved=部分` 放行、带已知主路缺陷上线、或替审计岗签发终审 `PASS`，须用户或对应岗位处理。

## 做法

### 一、4 层阶梯 × 四档裁剪与卡号锚点

|层级|主责|核心验收与分轮封口|微 / 小 / 中 / 大四档|卡号锚点|
|---|---|---|---|---|
|**S3 前置**|**测试 QC**|前置细粒度用例与轻框架，过锁点③审（未 `PASS` 禁开测/追认）|简设 / 前置合审 / 必过QA锁点③ / 必过QA锁点③|`fa-code-testcase-issue`、`qi-code-testcases`|
|**L1 单测**|开发蜂群|0 警告、单测、0 漏、`floor-guard`|必跑 / 必跑 / 必跑 / 必跑|`qi-code-build-gates`|
|**L2a 联调**|架构/串联|两两对接、协议对账、拼整机、0 孤儿|略 / 略 / 架构兼 / 独立必跑|`shi-code-team-integrate`|
|**S5a L2b 集成**|**测试蜂群**|一轮炸接缝→二轮回归防修 A 坏 B+日志总账；微/小锁 SHA ∥ QA|直验∥QA / 定向∥QA / 1–2 轮 / **完整一/二轮**|`fa-code-verify`、`shu-code-device-lease`、`shu-code-tc-tracker`|
|**S5b L3 验收**|**测试蜂群**|测总定型 `env_handle` 切 A/B 轨全端验收→二轮 `doubles=none`|直验 / 定向直验 / 必跑 / **完整一/二轮**|`dao-code-truth`、`shu-code-e2e-penetration`、`fa-ti-test-double-boundary`|

### 二、OS 原生冷启 4 项必测（桌面/移动/系统级应用封版必过）

1. **高分屏 DPI 缩放**：100%–200% 或外接多屏切换冷启，核界面清晰无裁切重叠。
2. **重启持久化生效**：改开关/偏好后强杀或重启系统，核自动读回生效不回退默认。
3. **系统权限弹窗入表（真机禁点拒绝）**：麦克风/相机/辅助功能/网络/文件等 OS 授权首次触发与二次放行实测留证；**真机测试设备严禁点击系统权限弹窗「拒绝/不允许」（遇弹窗立即标 `BLOCKED_ENV` 或交人类处理）；权限拒绝降级路径仅限隔离仿真器或用户本人手动点击验证**。
4. **原生注册与唤起**：冷启核开机自启、守护进程注册、全局热键/协议/输入法可直接唤起。

## 做到什么算好

- S3 用例框架就位、0 死磕超 60s；S5a 二轮清接缝与修 A 坏 B，S5b 二轮零替身清主路/六必测/故障注入/OS 4 项/齐口/并排/空载缺陷，单机受限即隔离不拖全列。

## 为什么成立

单轮放行易致「修 A 坏 B」，单机锁屏会阻塞全列；四层分轮+S5a/S5b 解耦+单机隔离+日志总账与并排核销，守住质量与吞吐。

## 什么现象说明它可能错了

- 花 10 分钟写重框架未跑主路，或单机锁屏等超 60s：违止损与隔离，即熔断报阻。
- 跳二轮回归/齐口/日志总账/并排核销、滥用 `waive`、代改码或放任自关单：即叫停。

## 来源与继承

- 继承自 `shi-code-team`，与 `shi-code-team-qa` 物理分离，与体层 `shi-ti-update-test` 同构；v2–v18（DAO-098–139）。
