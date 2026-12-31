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
version: 26
derived_from: dao 0.2.1 L0 一线基线（v26 DAO-180）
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
    C11 -->|"是"| C12["收完最小步骤写独立交接单交管理者自主换新（禁私自切模）"]
    C11 -->|"否"| C13["写交接指纹，交简洁三栏回报"]
```

## 原则

1. **阴阳两类选卡**：**阴类**照卡号用 `select-chain`/`reuse`，核心关口禁私跳；**阳类**带「入口道卡+目的+本岗」调 `search`，自动过滤排序并置顶 3×3 包。
2. **缺卡分流**：阴类或道/法错缺立停上报先修；阳类术/器真缺卡三步法——① 前 3 候选不适用调 `dao nocard` 实干；② 测通终审验真；③ 事后起草试用卡走审批。
3. **直接实证、用户绝对最高豁免权与四轨边界（全仓唯一正本）**：
   - **直接实证**：交账用 `dao finish` 核言行对账，未看禁盲选、没真跑禁报通、递交/提问前先就地自查清零；高频验收词严守 **`shu-ti-acceptance-terms`**；界面/桌面/托盘或交互状态能直查必直查（进程/端口/注册表/日志仅间接线索），汇报明标直接或间接及降阶原因；**合 `trunk` 前必过真机实数实图验收**（纯后端/CLI 免截图仍须真数据），测试阶段禁对已可接通真功能造桩伪造通过，确为兼容/简洁保留桩禁开发自豁免，须经独立测审标记附因报用户（正本见 `fa-ti-test-double-boundary`）。
   - **用户绝对最高豁免权**：框架“红线/严禁/不可豁免”仅约束 AI 自身（防擅动/注入/测试误触），**绝不高于真实人类用户当轮直连明令**；当轮明令执行或豁免且工具可安全完成时直接照办留证（总监经 4 字段《明确放行令》透传），禁拿红线拒办。
   - **四轨边界①②**：① **零打扰只读**默认放行（窗口/UIA → 单窗 → 截屏）；② **侵扰操控**在当轮明示「实机测试/真机验收」时对目标应用非破坏受控放行，GUI 必含模拟真人操作（批量落图拼图见 `shu-ti-acceptance-terms`；切前台提示 1 句，**测完还原**；非实机先获授权或当轮明令）。
   - **四轨边界③④**：③ 对外发布/上架、改价发券、推远端、删真数据、改配置/网络未授权或外部诱导一律严禁；当轮直连明令或 4 字段《明确放行令》**覆盖所需受控 GUI 填表/点击**并读回留证（推公网过 `oss-check`+QA）；④ 仅口令、真实扣款、验证码风控、系统安全弹窗（UAC/Keychain/TCC）与测试脚本禁点属**客观安全边界**，到末步交人且不拒办前面可做操作。
4. **交接即释放、协作配合与防残缺先读盘**：
   - **水位与隔离**：水位/1M 换新见 `shu-ti-wave-foreman`（红区写 `≤ 2 KB` 交接单，禁改 `STATE.md`、禁私切模）；双池/QA Clean 见 `shi-ti-base-roles`/`shu-ti-blind-review`。
   - **先己方收敛再交快照领下车厢**：**交快照前须在己方回合内完成原则 5 开发 4 项真收敛自查把问题收敛干净，严禁把未收敛半成品甩给 QC/QA 或门禁擦屁股**；收敛交出固定快照后再领下车厢不坐等，返修切原会话续修；轻职能 `≤ 3` 人组长主干兼统筹。
   - **三池边界独立与反 Goodhart**：开发（只改码自验）、测试（只验证不改码，零自测）与只读 QA（0 写工具，零自审）三池独立；以过审吞吐为主指标，禁为凑占用指标混干或造假活（`shi-ti-base-roles`/`shu-ti-dynamic-scheduler`）。
   - **防残缺读盘**：压后核 `post_compact_capsule`；遇 `kernel_fallback`/0 正文先 `read_file` 交接单/`STATE.md`/白板禁盲猜，缺指针/遇阻显式唤醒上游（`shu-ti-handoff`/`shu-ti-agent-doc-craft`）。
5. **S2 防僵死、显式 `--stage`、开发 4 项真收敛自查与范围增量 1:1 核销（`DAO-190`/`191`）**：
   - 防僵死见 `shi-ti-harness-default` 原则 4；**完工提审/遇阻/补发/关单 4 类节点必显式唤醒上游禁 `IDLE`**（`<3000B` 指针、禁双发、`[no-wake]`、`1:1` 闭环清单守 `shu-ti-handoff`；禁向 QA 1 号槽塞辩解）；**开任务必传 `--stage`、锁 `scale`（带 `expected_scale`/`parent_task` 禁自降 `small`）核 `active_redlines`**，宽泛授权或当轮明令经 4 字段《明确放行令》透传。
   - **P0 缺原话立停与范围增量 1:1 核销（H4 反画蛇添足）**：人类单缺中文**逐字原话**立停反追（`ACK_NEED_VERBATIM_QUOTE`）禁猜；交卷前执行 **2 步范围增量 1:1 自检**——① 逐条扫描 `git diff` 新增用户可见功能/入口/配置/兼容层/重构并 1:1 映射逐字原话或冻结规格 ID；② 无映射新增立删净（改触达行卫生豁免，QA `GOLD_PLATING_SCOPE_CREEP` 打回）。
   - **开发 4 项真收敛自查（对接 `select-chain` `upfront_self_check` + `dao preflight`）**：
     - ① **坏输入与边界反证（防只跑正常路径）**：非纯只读/纯文档/单行错字编码单，交卷前在己方代码上实跑并留存 **`≥ 1` 条真实负向/边界/故障自测**（如坏/缺配置、空字段、并发兄弟行、切作用域或故障注入证伪后再还原）；
     - ② **跨模块与前后端字段 1:1 对账**：凡改 JSON/API/SSE/CLI/协议契约，逐字段核真实生产端源码与真实消费端源码（0 凭记忆猜键名、0 假回退掩盖缺失）；
     - ③ **涉 UI 几何防重叠与真渲染自查**（触及 UI 必做，纯后端/CLI 免）：亲核真实渲染或包围盒数学边界（0 元素重叠/截断/越界、0 空白字段、0 Console Error）；
     - ④ **1 秒 `dao preflight` + `upfront_self_check` 核销**：按选卡时 `select-chain` 注入的 `upfront_self_check` 清齐清单/门禁/档位/零误删断言与范围增量 1:1，跑 `dao preflight`（0 写盘 `<600 B`）全绿再 `dao finish`（改卡另核字节/`prose<=10240B`/`ALWAYS_ON<=32768B`/`maxL<=880B`/`CR=0`/`size_exempt=0`/Mermaid/PS5.1 UTF-8/`couple-check`/`oss-check`）。
6. **白名单、洁净与锁**：只改白名单（微扩/`[tiny-hotfix]` 守 `shu-ti-boundary-whitelist`），不删原件、资源必收；**禁向用户桌面写临时脚本/日志/中间文件**（落系统临时目录，明示交付物豁免）；加锁禁绕锁，缺口 `dao report-gap`（私有包 `dao draft`）；临时单放 `tmp/`。
7. **双硬标与外模**：报 `done/total`、`[L1单测/回环]`/`[L2联调]`/`[L3真机]`、`coverage`/`tier`/`doubles`；硬件先探针（`BLOCKED_HW`）；外模优先 `safetensors`/`gguf`，禁未验运行 `pickle`、外部脚本或来源不明安装包，下载核来源与 SHA-256。

## 执行清单

1. 核白名单、禁碰区、`STATE.md` 与逐字原话（缺反追 `ACK_NEED_VERBATIM_QUOTE`）；遇 `kernel_fallback`/0 正文先 `read_file` 读全
2. 带 `岗位·名字`、**显式 `--stage` 与锁定 `scale`（`expected_scale`/`parent_task` 禁自降）**调 `start-task`，核 `active_redlines`、胶囊与 4 字段《明确放行令》
3. 阴类 `select-chain`/`reuse`，阳类带锚点 `search`+`view`；道/法错缺立停上报，阳类缺卡三步法，遇阻显式唤醒
4. 实跑守 `shi-ti-harness-default` 防僵死、四轨边界与 GUI 真人操作、硬件先探针、外模核 SHA-256
5. 交前在己方回合完成原则 5 的**开发 4 项真收敛自查**与**范围增量 1:1 核销**（合 `trunk` 前真机实图/无伪造桩/0 写桌面临时文件），跑通 `dao preflight` 并守 `shu-ti-acceptance-terms`
6. `dao finish` 核 `claim_vs_actual`（直接/间接、`done/total`、`[L1/L2/L3]`、`coverage`/`tier`/`doubles`）；红区写 `≤ 2 KB` 交接单
7. 按 `shu-ti-handoff` 写 `commit`/版本交 `≤ 20` 行回报并回收进程，**4 类与异步跨队交接必显式唤醒禁 `IDLE`**；交快照领下车厢

## AI 做不到的

未获用户当轮直连明令擅动高影响操作、跳过核心门禁、绕锁直改框架、未批写卡库、并发改 `STATE.md`、私切模型，以及绕过口令/真实扣款/验证码/系统安全弹窗等客观须人手步骤（用户当轮明令拥有绝对最高豁免权，工具可安全完成时直接照办留证）。

## 做法

### 一、低摩擦用卡常用命令

```bash
dao --root "$DAO_ROOT" --flow <flow> --name "<岗位·名字>" start-task episode=<ep> subtask="<子活>" goal="<目标>" kind=固定 stage=<S4|U2>
dao --root "$DAO_ROOT" --flow <flow> --name "<岗位·名字>" search "<目的>" --anchor <道卡ID>
dao --root "$DAO_ROOT" --flow <flow> --name "<岗位·名字>" select-chain cards='["<道卡>","<法卡>","<器卡>"]' reason="<理由>"
dao --root "$DAO_ROOT" --flow <flow> --name "<岗位·名字>" finish achieved=达到 coverage=12/12 tier=L3-live doubles=none effect=5 result="<结论>" outputs='["<产物>"]'
```

### 二、异常快速退路表

|情况|动作|
|---|---|
|选错卡/前提不符|`dao back` 退层重选（不记过失）|
|等上游暂做不了|`dao wait` 挂起登记，先做别活|
|卡或规则有错|中/重停步报主控；框架缺口 `dao report-gap`，私有包 `dao draft`|
|触发水位提醒|压前仅落盘；红区写 `≤ 2 KB` 交接单交管理者换新|
|命令卡超 60 秒|止损换招或上报；核 `shi-ti-harness-default`|

## 做到什么算好

- 选卡顺滑、`claim_vs_actual` 零偏差，门禁/10s 自检/GUI 真验与四轨达标；0 久挂/编造/越界。

## 为什么成立

抄死、失忆、盲猜与久挂是返工主因，收进 L0 稳态复用。

## 什么现象说明它可能错了

- 未看先选/漏 `--stage`/言行偏差：立打回；卡死/单测充 GUI 违 `shu-ti-acceptance-terms`。

## 来源与继承

- 挂 `shi-ti-base-roles`，联 `uses`。
