---
id: shi-code-team-common
layer: 势
mode: 固定
title: 研发岗位通用施工基线：单岗干活流程、阴阳查库、禁削弱测试与一步交账
parent: [shi-code-team]
uses: [shi-ti-base-common, fa-ti-orchestrate, shu-ti-handoff, qi-code-build-gates]
use_when: 软件研发流各岗位开工、查卡、编写与联调、自检或向薄主控交回一手证据时
not_when: 薄主控全局排阵职责（见 shi-code-team）；视频或小说流岗位规范
problem_types: ["派活缺边界与可执行验收命令", "需求有歧义不问清盲猜、过度抽象或日常改码夹带顺手重构污染 diff", "为凑绿私自删改或弱化既有断言", "漏跑编译门禁或内存检带病交回", "未按阴阳双轨查库反复选错卡", "上下文折叠后拿旧记忆顶替本回合验证"]
preconditions:
  - 已读体层一线干活基线（shi-ti-base-common）与交接术（shu-ti-handoff）
  - 已收到明确边界、可执行 Done means 与零重叠白名单目录的派活单
  - 已加载 code-flow 技能，且可用本岗身份访问 dao CLI 或 MCP
lifecycle: 在用
version: 13
derived_from: 继承 shi-code-team 与 shi-ti-base-common；v4–v12（DAO-089/100）定降熵、最小 diff、DFX、切片卡、固定工作区与 5 步双关；v13（DAO-101）补不可变快照清单交接即释放与返修优先抢占
---
# shi-code-team-common 研发岗位通用施工基线

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控/工头
    participant P as 研发执行岗
    participant DAO as 体层 dao 工具与规则库
    participant Tool as 本机编译器与门禁工具

    L->>P: 下发四段式派活单（目标/省略项、白名单、验收命令）
    P->>DAO: 带 --flow code-flow --name 岗位·名字调 dao start-task
    alt 阴类固定步
        P->>DAO: 用 dao select-chain 一次选齐精确卡号（或 dao reuse）
    else 阳类创新步
        P->>DAO: 带入口道卡与本步目的调 dao search（自动按 roles 过滤与偏好包置顶）
    end
    P->>Tool: 先亮假设定简案并列步骤→验证项，在独立 Worktree 的 fix/* 分支守最小 diff 并跑齐本栈门禁
    Tool-->>P: 返回真实退出码、diff 统计与内存/实图证据
    P->>DAO: 调一步 dao finish 提交产出路径、门禁证据与自查结论
    DAO-->>P: 自动采集实时对话量、累计压缩次数、真实轨迹与言行对账（核查无 MISMATCH）
    P-->>L: 落盘交接单并交 ≤ 20 行三栏回报
```

## 执行流程图

```mermaid
flowchart TD
    C0["核对派活单：白名单、刻意省略项、禁削弱测试、Done means；有歧义先亮假设与选项问清【阴】"] --> C1["开 dao 任务：阴类用 select-chain 写死卡链 / 阳类带入口锚点 search【阴】"]
    C1 --> C2["在专属 Worktree 本地 fix/* 分支按极简方案施工：多步列步骤→验证项，日常改码守最小 diff【阴】"]
    C2 --> C3["跑 git diff 专项自查：0 越界、0 删弱旧断言、日常任务每行可追溯本次需求且 0 顺手重构【阴】"]
    C3 --> C4["跑齐本栈 qi-code-build-gates：-Werror、单测、内存检、格式与静态门禁【阴】"]
    C4 --> C5{"门禁与真实运行证据是否 100% 绿灯？"}
    C5 -->|"有红灯"| C6["立即按 fa-code-bug-diagnosis 根因修复，绝不硬绕或凑绿"]
    C6 --> C3
    C5 -->|"全绿"| C7["调一步 dao finish（核心关口禁自跳）并核对无 MISMATCH 与红区告警【阴】"]
    C7 --> C8["按 shu-ti-handoff 落盘交接单，交 ≤ 20 行三栏回报（做了/挂了/待拍板）"]
```

## 原则

1. **派活缺要素先补齐，严守固定工作区与白名单**：开工前核切片卡含「`≤ 60` 行契约+`file:line` 锚点、目标/省略项、零重叠白名单、可执行 `Done means`、回报三栏」（禁喂全本白板）；涉 `> 15` 文件/`≥ 2` 无耦合子目录走 `fa-code-wbs-concurrency` 同岗复制分槽并发；编码岗 **1 人 1 固定命名工作区（`≤ 活跃研发数 N`，禁按单无限新开；弹性槽退役即删）**，仅改白名单文件。获项目授权开启 `dev_branch_ci_push` 时守 **5 步双关与不可变快照交接即释放**：① 开干前拉最新 `<dev-branch>`（非 `main`）进固定工作区 → ② 工作区内开发编过，**禁提前合 `<dev-branch>`** → ③ 二次拉最新解冲突、编过+L1 绿，提交 `<commit_sha>` 过 `dao-code verify --require-ancestor origin/<dev-branch> --max-worktrees <K>` 导出 `build/` 外不可变快照清单（`<commit_sha>` + 产物 `sha256` + 回执）后，**立刻原地 `git switch -C fix/<next_id> origin/<dev-branch>` 接 Lookahead 下一无耦合模块（禁坐等测审）** → ④ **独立 QC（实时 `merge-base <commit_sha>` + 验 `sha256`）PASS + 独立 QA（审 `diff ...<commit_sha>`）PASS** 双关缺一不可（打回 `git stash push -u` 切回原分支原会话修） → ⑤ 双关全过后真快进直推 `<commit_sha>:<dev-branch>`，非快进 `stash→switch→rebase` 重验推再恢复新棒；未授权仅本地 commit；**永久禁直推 `main`/公网或擅改受控底座**（详 `shu-code-worktree-merge`）。
2. **阴阳双轨查卡 + 高效减负**：
   - **阴类固定步**按精确卡号用 `dao select-chain` 一次选齐四层（重复同类用 `dao reuse`）；
   - **阳类创新步**带「入口道卡 + 具体目的 + 本岗身份」调 `dao search`，自动过滤无关岗位并置顶偏好包；
   - 阳类真缺卡走三步法（核前 3 候选不适用 → `dao nocard` 登记先实干 → 测通后提缺口），禁因此卡死；阴类底线写错立停上报。
3. **动手前亮假设、轻扫日志、极简与按基准端清单施工**：
   - **亮假设与极简**：需求有歧义先亮假设与选项问清，有更简路径敢反驳；不为单次逻辑强抽抽象、不加未要求配置、不为不可能场景堆防御（写到 200 行发现 50 行可搞定立即重写）；多步改码先列 `[步骤] -> 验证：[检查项]`。
   - **改前轻扫日志暗病**：升级或修 Bug 前轻扫目标模块近期运行日志与总账异常（ERROR/高频 WARN/丢包/欠载/饿死/Flush 失败），有暗病先亮出处理或建单；禁塞全机无关第三方日志或以翻日志代实测（纯文档、静态工具或首次冷启无历史日志跳过并明标）。
   - **按基准端逐控件/配置清单施工**：派活附参考端或定稿原型时，严格按逐控件清单（数量/顺序/矢量或文字形态）、主色板与运行态配置/词库规格施工，禁擅自缩水或矢量变纯文字。
4. **外科手术式最小 diff（范围最小而非层级最浅 + 分轨防打架）**：日常需求/修 Bug 在正确源头层只改必须改的行（禁借最小 diff 表层打补丁、加延时或兜底盖底层缺陷），不顺手改邻近未坏代码/注释/格式，只清自造孤儿、无关死码只报不删，每行 `git diff` 可溯本次需求；降熵/换轨（`shi-code-de-entropy` / `dao-code-arch` / `shu-code-state-decouple`）按先骨后肉三阶清旧不留双轨，运维轻轨（`shi-code-maint-loop`）守 `fa-code-de-entropy-triage` 5 条红线。
5. **禁删改/弱化既有测试（一票打回红线）**：严禁删、注、跳旧断言或消音盖告警；规格变化改老预期必单列「旧预期 / 新预期 / 规范依据」经薄主控审批并交测试/质检复核。
6. **降轮次全量自检 + DFX 自检 + 一步 `finish` + 言行对账**：机械检索/校验合成批量脚本 1 轮出结果；调试期仅跑对应 1 个定向单测，收口再跑齐 `qi-code-build-gates` 全量回归；**高观测模块（状态机/驱动/编解码/跨进程跨机协议/音视频管线/守护进程）补过 L0–L3 DFX 自检**（L0 编译剥离、L1 热路径无锁原子计数、L2 控制面跃迁+限流告警+停会话总账、L3 `debugging` 默认关带超时关，零凭据落盘与零热路径文本刷屏；纯算法/工具免强塞 INFO，见 `fa-code-design-review`）；5 大核心关口（`G-no-stub`、`G-core-path`、`G-live-seam`、`G-idle-cpu-1pct`、`G-doubt-reconciled`）**禁一线自跳**，附一手证据并核无 `MISMATCH`。
7. **两块表换班 + 框架加锁（MPSC）**：压后核 `≤ 2 KB STATE.md`；水位遵 `ti/skill/dao/SKILL.md` 与 `shu-ti-wave-foreman`（实时达模型窗口 `70%`，未配兜底 `40` 万，只落盘不换人；累计压缩 `≥ 5` 次红区收口保 `git status` 干净，写 `≤ 2 KB` 交接单不抢写 `STATE.md`，由管理者自主换同模型 0 压缩新 Bot 继 Worktree/分支；仅连换 `≥ 2` 次卡死或需换模报人）。`dao lock` 加锁期日常开发与**本项目私有包（`visibility=private`）`dao draft` 放行，框架与公有规则缺口走 `dao report-gap`**（附 `source_chat`/`evidence`/`boundary`），禁绕锁直改 `ti/` 或 `yong/*/public/`。

## 执行清单

1. 核派活单（白名单、省略项、禁削弱测试、`Done means`、基准端清单）；有歧义亮假设问清；升级/修 Bug 前轻扫目标模块日志暗病（豁免明标）
2. 调 `dao start-task`（阴类 `select-chain` / 阳类 `search`）；多步改码先列 `[步骤] -> 验证：[检查项]`
3. 在固定命名工作区基于 `origin/<dev-branch>` 切 `fix/*` 分轨施工（日常守最小 diff、降熵清旧、有参考端 1:1 守清单；禁按单无限新开工作区）
4. 交回前跑 `git diff` 自查（0 越界/删弱旧断言、每行可溯）与高观测 L0–L3 DFX 自检
5. 机械检索/校验合成批量脚本 1 轮出结果；调试期仅跑对应 1 个定向单测，交测/收口合并最新 `origin/<dev-branch>` 过 `dao-code verify --cwd . --require-ancestor origin/<dev-branch> --max-worktrees <K>` 与本栈 `qi-code-build-gates`（`-Werror`、全量回归、内存检、格式与静态检查）留退出码与输出
6. 调一步 `dao finish`（附真实门禁证据与不可变快照清单），按 `shu-ti-handoff` 落盘交接单，交 `≤ 20` 行三栏回报并立刻接领 Lookahead 下一独立模块（遇返修优先抢占切回原分支原会话）

## AI 做不到的

批准变更既有测试老预期、豁免 5 大禁跳关口、授权越界改受控底座、解锁框架 `dao unlock`、以及批推 `main` 或公网远端，须整理 `A（推荐）/ B / C` 报用户拍板。

## 做法

### 一、各栈交回前自检底线速查

- **C11 / 底座**：`-Wall -Wextra -Werror` 0 告警、受影响 `ctest` 全绿、涉内存/并发必过 SLUB/ASan 0 泄漏、`clang-format` 与静态检查全绿。
- **前端壳 / Web**：协议对账、typecheck、lint、test 全 `exit 0` + 真实浏览器双主题截图肉眼核验。
- **移动端**：`check-mobile`、`dart analyze --fatal-infos`、`flutter test` 全绿 + 实体真机冷启留证。
- **分技术栈行数红线**：按 `qi-code-build-gates` 5 档上限核单文件/单函数（老文件守棘轮只降不涨，禁硬劈碎文件）。
- **纯净本机账本适配**：有 `dao-code` 外服同步 `doc/tc/tracker/verify`；纯净本机模式用 `dao` 内置本机账本留证。

## 做到什么算好

- 100% 交付零越界、零偷改旧断言、每行 diff 可溯、高观测达标 DFX、改前已扫日志、有参考端 1:1 守清单、门禁全绿、0 `MISMATCH`；换会话读本卡 + 本岗卡 + `STATE.md` 与交接单零失忆续工。

## 为什么成立

将开单、查卡、极简、改前扫日志、DFX 自检、1:1 清单、禁削弱测试与门禁收口收进基线卡，下游各岗轻装上阵、零漂移。

## 什么现象说明它可能错了

- 交回被抓告警/越界/删旧断言或高观测黑盒刷屏：漏 `git diff`、DFX 或自检门禁。
- 小需求越写越绕、夹带顺手重构或无视基准端清单缩水：违原则 3–4；言行对账亮 `MISMATCH`：未看先选或空话证据，立纠。

## 来源与继承

- 继承自 `shi-code-team`，承接体层 `shi-ti-base-common`，下挂 4 张施工执行岗卡（`shi-code-team-{core,fe,mobile,integrate}`）。
- 落位 `yong/code-flow/shi/public/workflow/roles/`。
