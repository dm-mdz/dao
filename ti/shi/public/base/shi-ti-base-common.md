---
id: shi-ti-base-common
layer: 势
mode: 固定
title: L0 一线干活公共基线：阴阳两类选卡、缺卡三步法、低摩擦交账与压后胶囊
parent: [shi-ti-base-roles]
uses: [dao-ti-01, dao-ti-02, dao-ti-03, shu-ti-handoff, shu-ti-acceptance-terms, shu-ti-external-ai-prompt, qi-ti-dao-engine]
use_when: 任何业务流或体层升级的一线执行、设计、测试或质检岗位开工干活、查卡选卡、遇缺卡或交账回填时
not_when: 薄主控做全局路由、分档排期或审批裁决（见 shi-ti-lead 与 shi-ti-base-roles）
problem_types: ["阴类底线漏做或擅自跳过核心检查", "阳类流程抄死方案与最新卡库脱节", "阳类缺卡就原地卡死停工", "没真跑实测就编造通过结果", "压缩后靠模糊记忆继续乱改", "越界绕过框架锁直改规则文件"]
preconditions:
  - 已收到清晰派活单（含目标、改动白名单、禁碰范围与验收判据）
  - 已明确本岗身份标识（格式为「岗位·名字」）与所属业务流
  - 能通过工具或命令行调用本机 dao 引擎
lifecycle: 在用
version: 18
derived_from: dao 0.2.1 L0 一线公共基线（v18，DAO-122 补 shu-ti-boundary-whitelist 指针并修 L107 coverage 示例）
---
# shi-ti-base-common L0 一线干活公共基线

## 交互时序图

```mermaid
sequenceDiagram
    participant M as 薄主控或领域架构师/主创
    participant P as 一线岗位
    participant DAO as 体层 dao 工具与规则库

    M->>P: 下发纯指针派活单（目标、白名单、验收判据）
    P->>DAO: 带身份与显式 --stage 调 dao start-task 开任务（自动探水位）
    DAO-->>P: 返回任务号、active_redlines；刚压缩则自动吐出 STATE 胶囊
    alt 阴类固定步（写死精确卡号）
        P->>DAO: 用 dao select-chain 一步选齐或 dao reuse 沿用
    else 阳类分析创意步（入口道卡 + 目的）
        P->>DAO: 带着入口道卡与本岗身份调 dao search 查最新高分卡
        DAO-->>P: 返回岗位过滤 + 3x3 偏好包置顶的候选卡
    end
    P->>P: 按卡实跑、核查真实结果、不编造任何实测输出
    P->>DAO: 调 dao finish 一步交账（自动采轨迹与言行对账）
    DAO-->>P: 返回对账结果与是否触发红区预警
    P-->>M: 写交接文件并附指纹，交不超 20 行简洁回报
```

## 执行流程图

```mermaid
flowchart TD
    C0["收派活单，核对白名单与禁碰区"] --> C1["核对实时环境与 STATE 备忘（不重做已完成项）"]
    C1 --> C2["带身份开任务 dao start-task"]
    C2 --> C3{"步骤属于阴类还是阳类？"}
    C3 -->|"阴类（固定规矩/工具步）"| C4["按流程精确卡号用 select-chain 一步选齐"]
    C3 -->|"阳类（分析/审美/多方案）"| C5["带入口道卡+目的+本岗查最新高分卡"]
    C5 --> C6{"前 3 候选是否真缺合适做法？"}
    C6 -->|"有合适卡"| C7["先 view 核对前提再选卡实跑"]
    C6 -->|"阳类真缺卡"| C8["走缺卡三步法：登记先实干→验真→半自动转草稿"]
    C4 --> C9["按卡实跑，核心门禁禁擅自跳过"]
    C7 --> C9
    C8 --> C9
    C9 --> C10["调 dao finish 一步交账，核对言行自动对账"]
    C10 --> C11{"触发红区告警或严重偏差？"}
    C11 -->|"是"| C12["收口最小活写独立交接单交管理者自主换新（禁私自切模）"]
    C11 -->|"否"| C13["写交接指纹，交简洁三栏回报"]
```

## 原则

1. **阴阳两类选卡，势库解耦**：**阴类**照写死卡号顺序执行，优先工具，选卡用 `select-chain` / `reuse`，核心关口禁私跳；**阳类**带「入口道卡 + 目的 + 本岗身份」调 `search`，引擎自动按岗位过滤、高分排序并置顶 3×3 偏好包。
2. **缺卡分流与阳类三步法**：阴类或道/法原则错缺立停上报先修；阳类术/器真缺卡不卡死——① 看完前 3 候选均不适用调 `dao nocard` 先实干；② 过测试与终审验真；③ 事后基于轨迹起草试用卡走审批准入。
3. **直接实证、术语硬口径与桌面三轨授权（全仓桌面授权唯一正本）**：
   - **直接实证**：交账用 `dao finish` 核言行对账，未看禁盲选、没真跑禁报通、递交/提问前先就地自查清零；高频验收词严守 **`shu-ti-acceptance-terms`**；界面/桌面/托盘或交互状态能直查必直查（进程/端口/注册表/日志仅间接线索），汇报明标直接或间接及降阶原因；**合 `trunk` 前必过真机实数实图验收**（纯后端/CLI 免截图仍须真数据），测试阶段禁对已可接通真功能造桩伪造通过，确为兼容/简洁保留桩禁开发自豁免，须经独立测审标记附因报用户（正本见 `fa-ti-test-double-boundary`）。
   - **桌面三轨授权**：① **零打扰只读**默认放行（窗口/UIA 文本 → 单窗状态 → 兜底截屏）；② **侵扰操控**（点/输/拖/热键/切焦点）仅在用户当轮明示「实机测试/真机验收」时对目标应用非破坏受控放行，涉 GUI/托盘/交互且具自动化能力**必含模拟真人操作真实界面**（多步批量 GUI 优先脚本连跑并每步本地落图 + 自动拼图终局一次交审，详 `shu-ti-acceptance-terms` 第 1 行；切前台前提示 1 句，**测完必还原关闭开关**；非实机测试须先获授权）；③ 删真实数据/付费/发布/系统权限弹窗/口令等**高危绝对禁点**。
4. **交接即释放、协作配合与防残缺先读盘**：
   - **水位与隔离**：两块水位表与 1M 热切见 `shu-ti-wave-foreman`（红区一线只写 `≤ 2 KB` 独立交接单，禁改 `STATE.md`、模型中立禁私切）；双池与常驻 QA Clean 见 `shi-ti-base-roles` / `shu-ti-blind-review`。
   - **交接即释放与配合把关**：交出不可变产物快照给下道后**即刻接领下一独立切片**禁坐等，打回按**返修优先抢占**在最小安全点暂存新活、切原会话吃热缓存修净再续；交付后配合领域架构师完成产后设计一致性核验，轻职能 `≤ 3` 人组长按双条件主干兼统筹分担积压。
   - **防残缺读盘**：刚压缩先核 `post_compact_capsule`；首轮遇 `kernel_fallback` 或 0 正文派单必先 `read_file` 交接单/`STATE.md`/白板禁盲猜，缺指针或遇阻显式唤醒上游（详 `shu-ti-handoff`）；汇报正反样例见 `shu-ti-agent-doc-craft`。
5. **S2 防僵死、显式 `--stage`/体量锁定与提审前 10 秒自检**：
   - 命令硬超时、60 秒止损与防僵死唤醒守恒见 `shi-ti-harness-default` 原则 4；**完工提审/遇阻/补发/关单 4 类关键交接节点必显式唤醒上游，严禁裸回静默进 `IDLE`**（双向防裸回与纯终态 `[no-wake]` 止乒乓守 `shu-ti-handoff`；向 QA 交卷仅交硬证据指针与 `dao` 任务号，严禁向 1 号槽塞开发辩解）；**开任务必显式传 `--stage <S0..S7|U1..U5>`、严格遵照派单锁定 `scale`（带 `expected_scale`/`parent_task` 禁自降 `scale=small`）并核 `active_redlines`**，执行宽泛授权实机动作必遵守上游 4 字段《明确放行令》（`shu-ti-handoff`，禁越权豁免卡库硬禁与安全红线）。
   - **`dao finish` 前 10 秒核 3 项**：① 开关/选项/枚举字面量已实核源码/帮助；② 并行切片与兄弟切片白名单已核交集；③ 命中的 `ti/coupled.toml` 触发组下游已按 Pointer-Sync 核齐；PowerShell 5.1 非 ASCII JSON 用显式 UTF-8 字节或 `python -X utf8`。
6. **白名单、洁净与框架锁**：只改白名单文件（边缘微扩与 `[tiny-hotfix]` 守 `shu-ti-boundary-whitelist`）、不删原件、绝不永久删文件、自启资源用完必收；**严禁往用户桌面写任何临时脚本、日志或中间文件**（统一落系统临时目录，用户明示最终交付物存桌面豁免）；加锁期禁绕锁直改框架，框架缺口走 **`dao report-gap`**（仅项目私有包走 `dao draft`）；临时单放 `tmp/`，多轮共识归白板。
7. **汇报双硬标、硬件探针与入机毒检**：批量报 `done/total`；实测带 `[L1单测/回环]`/`[L2联调]`/`[L3真机]` 并填 `coverage`/`tier`/`doubles`；涉硬件先只读探针、缺条件标 `BLOCKED_HW` 禁回环冒充真机；外模优先 `safetensors`/`gguf`，禁盲跑未验 `pickle` 或不明安装包并核 SHA-256。

## 执行清单

1. 核白名单、禁碰区与 `STATE.md`；遇 `kernel_fallback`/0 正文单先 `read_file`（缺指针显式唤醒反查），见截断读全
2. 带 `岗位·名字`、**显式 `--stage` 与派单锁定 `scale`（带 `expected_scale`/`parent_task` 禁自降）**调 `start-task`，核 `active_redlines`、压后胶囊与 4 字段《明确放行令》边界（`shu-ti-handoff`）
3. 阴类 `select-chain`/`reuse`，阳类带锚点 `search` + `view`；道/法错缺立停上报，阳类缺卡走三步法，遇阻塞显式唤醒上游
4. 实跑守 `shi-ti-harness-default` 防僵死、桌面三轨与 GUI 真人操作、硬件先探针、外模核 SHA-256
5. 交付前就地自查清零，核合 `trunk` 前真数据真机实图、无黑盒伪造桩且 0 写桌面临时文件，**`finish` 前 10 秒核 3 项（开关字面量/白名单交集/`coupled.toml`）**，严守 `shu-ti-acceptance-terms`
6. `dao finish` 核 `claim_vs_actual`（标直接/间接、`done/total`、`[L1/L2/L3]` 与 `coverage`/`tier`/`doubles`）；红区写 `≤ 2 KB` 独立交接单
7. 按 `shu-ti-handoff` 写不可变快照/交接指纹，交 `≤ 20` 行电报体英文回报并回收自启进程，**4 类交接节点（完工提审/遇阻/补发/关单）必显式唤醒上游禁裸回 `IDLE`**；交接即释放切入下一独立切片（返修优先抢占）

## AI 做不到的

跳过核心门禁、绕锁直改框架、未批写卡库、并发改 `STATE.md`、私切模型，以及点击高危/登录/密码/验证码/付费/系统权限弹窗，均非一线权限。

## 做法

### 一、低摩擦用卡常用命令

```bash
dao --root "$DAO_ROOT" --flow <flow> --name "<岗位·名字>" start-task episode=<ep> subtask="<子活>" goal="<目标>" kind=固定 stage=<S4|U2>
dao --root "$DAO_ROOT" --flow <flow> --name "<岗位·名字>" search "<目的>" --anchor <道卡ID>
dao --root "$DAO_ROOT" --flow <flow> --name "<岗位·名字>" select-chain cards='["<道卡>","<法卡>","<器卡>"]' reason="<理由>"
dao --root "$DAO_ROOT" --flow <flow> --name "<岗位·名字>" finish achieved=达到 coverage=12/12 tier=L3-live doubles=none effect=5 result="<结论>" outputs='["<产物>"]'
```

### 二、异常快速退路表

| 情况 | 正确动作 |
| --- | --- |
| 选错卡或前提不符 | `dao back` 退层重选（不记过失） |
| 等上游暂做不了 | `dao wait` 挂起登记，先做别活 |
| 卡或规则有错 | 中/重停步报主控；框架缺口 `dao report-gap`，私有包 `dao draft` |
| 触发水位提醒 | 压前仅落盘不换人；红区收口核净写 `≤ 2 KB` 独立交接单交管理者换新 |
| 命令/远程卡超 60 秒 | 止损换招或上报；复核 `shi-ti-harness-default` 防卡参数 |

## 做到什么算好

- 选卡顺滑、`claim_vs_actual` 零偏差，核心门禁、10 秒自检、GUI 真人操作与 `shu-ti-acceptance-terms` 100% 达标；0 久挂、0 编造、0 越界、0 写花 `STATE.md`。

## 为什么成立

流程抄死、压缩失忆、残缺派单盲猜、间接充直证与久挂是返工五大根因；收进 L0 基线才能全流稳态复用。

## 什么现象说明它可能错了

- 未看先选、漏 `--stage` 或言行偏差：未先 `view` 或未做 10s 自检，立刻打回。
- 阳类硬写方案卡号：改入口道卡锚点；卡死/红区硬撑/拿单测充 GUI 真验：违本基线与 `shu-ti-acceptance-terms`。

## 来源与继承

- 挂 `shi-ti-base-roles` 下，引 `dao-ti-01`、`dao-ti-02`、`dao-ti-03`、`shu-ti-handoff`、`shu-ti-acceptance-terms`、`shu-ti-external-ai-prompt`、`qi-ti-dao-engine`；v4–v18（DAO-065–122）。
