---
id: shi-code-team-fe
layer: 势
mode: 固定
title: 前端壳岗任务表：桌面壳主进程、现代 Web UI、托管插件与实图渲染门禁
parent: [shi-code-team-common]
uses: [shu-code-ui-render-gate, shu-code-ui-taste-devtools, shu-code-electron-runtime, shu-code-protocol-contract, shu-code-worktree-merge, qi-code-build-gates]
use_when: 跨端/桌面/Web 项目中，前端壳岗在固定工作区承担 Electron 主进程、Svelte/Web 界面、协议 TS 生成或托管插件研发时（纯 C11 单栈跳过）
not_when: 纯 C11 单栈项目、C11 核心开发（核心岗）、移动端开发（移动岗）、测试执行（测试岗）或独立终审（质检岗）
problem_types: ["生产UI残留Emoji或内联样式触发CSP", "托管插件缺目标Node版本降级崩溃", "本地代理无条件注Token引发CSRF", "只跑单测不看真实浏览器截图遗漏空白卡片", "擅自改版既有主页面、堆多余开关或借零假控件擅删未实现原入口"]
preconditions:
  - 已读 shi-code-team-common、用户签收的白底 HTML 原型与已锁协议 Schema
  - 具备固定工作区、Node/pnpm、真实目标 Electron 运行时与浏览器截屏工具
lifecycle: 在用
version: 10
derived_from: 继承自 shi-code-team-common（v7–v9 DAO-147 前端极薄与 UI 零自作主张）；v10（DAO-151）对齐共享工作树 Event A 路径隔离命名 stash 与精确 'stash@{n}' 恢复
---
# shi-code-team-fe 前端壳岗任务表

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控/领域架构师
    participant FE as 前端壳岗（前端壳·名字）
    participant Int as 串联集成/测试岗
    participant DAO as 体层 dao 工具与规则库

    L->>FE: 下发白名单目录、签收原型与协议 Schema
    FE->>DAO: 阴类用 select-chain 选 shu-code-ui-render-gate 与 shu-code-electron-runtime
    FE->>DAO: 阳类交互/视觉细化带入口 dao-code-arch（目的: 界面渲染与交互体验）查库
    FE->>FE: 跑协议生成对账 → 固定工作区车厢分支编码 → 前端五件套全绿
    FE->>FE: 真浏览器明暗双主题截屏肉眼核验 + 真实 Electron 握手验签
    FE->>DAO: 调一步 dao finish 提交不可变快照、实图路径与门禁证据
    DAO-->>FE: 确认言行对账无 MISMATCH 与水位正常
    FE-->>Int: 交付不可变快照（<commit_sha>，Git 免逐文件 sha256）与双主题实图供串联与测试
```

## 执行流程图

```mermaid
flowchart TD
    F0["切固定工作区车厢分支（feat/t<N>-<单号> 或 fix/<单号>），核对签收原型、Schema 与白名单【阴】"] --> F1["涉协议变更先跑协议生成与 fe:proto:check 对账【阴】"]
    F1 --> F2["编码实现：守 0 Emoji、纯 path SVG、严格 CSP、双主题、禁擅改既有主布局【阴+阳】"]
    F2 --> F3["插件与代理加固：目标 Node JSON 降级 + HMAC 握手 + 同源防 CSRF + path.relative【阴】"]
    F3 --> F4["跑 git diff 自查（0 越界、0 删弱旧测试）+ 前端五件套（typecheck/check/lint/test）【阴】"]
    F4 --> F5["真浏览器双主题截屏肉眼核验（0 空白/0 报错）+ 真实目标 Electron 握手实跑【阴】"]
    F5 --> FG{"门禁、实图与真实运行时是否 100% 绿灯？"}
    FG -->|"有问题"| F2
    FG -->|"全绿"| F6["导出不可变快照清单，一步 dao finish 交三栏汇报转串联/测试【阴】"]
```

## 原则

1. **前端极薄、UI 零自作主张与主界面克制（`S1228-184942`/`S1228-190042`）**：**前端/壳层仅负责视图展示、交互采集与命令派发，严禁编写业务规则判定、状态裁决与数据拼装（默认归后端/核心层，违者 QA 判 P1 打回；纯前端无后端项目或确属前端承载且经老板明批豁免除外，禁硬塞后端或私自绕门，须报老板拍板放行）**；严格照用户签收的白底 `.html` 原型与规格实现，**严禁自作主张新增老板/规格外按钮、面板、设置页签或新页面（发现即由 QC/QA 判 P1 打回并删净）**；不擅改既有主布局，生产 UI 0 Emoji、纯 `<path>` SVG、严格 CSP（0 内联 `style=`/`<script>`）、明暗双主题联动。
2. **协议生成驱动，零假控件与保留原入口**：改协议先跑生成与对账（`fe:proto:check`），已实现按钮 100% 逐字段核对后端真 Schema，string 主键绝不隐式转数字，安全锁与业务态正交解耦；**已确认但后端暂未实现的原 UI 入口严禁擅删或模拟成功，须保留并在原流程内如实说明未实现**（对齐 `dao-code-truth`、`dao-code-arch`）。
3. **插件双模自包含 + 真实目标运行时实跑**：兼顾目标 Electron 内置 Node 版本的原子 JSON 降级、相对 `API_BASE`、`stdin` 初始化与 HMAC 验签；本地代理严守同源防 CSRF、`path.relative` 防穿越与子进程树 2 秒回收。
4. **实图肉眼看完才算完工 + 守行数红线 + 不可变快照交接**：单测通过只是起点，UI 改动必用真浏览器截屏亲眼核对（0 Console Error、0 空白字段），插件必用真实目标 Electron 跑通握手；现代 Web/Electron 与原生桌面壳单文件/单函数行数红线与存量棘轮统一守 `qi-code-build-gates`（禁硬劈碎文件）；按 `shu-code-worktree-merge` 在固定工作区用 `feat/t<N>-<单号>` 或 `fix/<单号>` 导出不可变快照交测，返修抢占用路径隔离命名 `git stash push -m "wip/<branch>/<task>" -- <独占路径>` 并按精确 `'stash@{n}'` 恢复（含未跟踪文件走仓外临时 patch，禁裸 `-u`/`stash pop`/`wip:` 提交）；严禁私自删改/弱化既有单测与 lint 规则。

## 执行清单

1. 在固定工作区基于目标干线 `origin/$B` 切 `feat/t<N>-<单号>`（项目车次为 `origin/proj/<项目名>`）或 `fix/<单号>`（`trunk` 日常小修为 `origin/trunk`），核对派单白名单、签收原型与协议 Schema
2. 涉协议改动先跑协议生成与对账检查，确保字段 100% 同步
3. 完成桌面壳/Web UI/插件实现，守零 Emoji、严格 CSP、同源防 CSRF、目标 Node 降级与未实现原入口保留说明
4. 核查 `git diff`（0 越界、0 删弱旧测试、守 `qi-code-build-gates` 行数红线且禁硬劈碎文件），跑齐前端全套门禁全部 `exit 0`
5. 真浏览器双主题截屏肉眼核验；插件用真实 Electron 跑通握手与 HMAC 验签
6. 按 `shu-code-worktree-merge` 过 `require-ancestor origin/$B`（项目车次为 `origin/proj/<项目名>`，仅 `trunk` 日常小修为 `origin/trunk`） 并导出不可变快照清单，用 `--name "前端壳·<名字>"` 一步 `dao finish` 交三栏 `≤ 20` 行回报

## AI 做不到的

拍板主界面改版授权与视觉审美偏好、点击桌面端插件首次信任/系统权限弹窗、以及批准修改既有测试老预期，必须由用户本人操作或决定。

## 做法

### 前端壳岗任务与阴阳锚点表

| 阶段 | 任务目标 | 阴/阳 | 精确卡号或阳类入口锚点 | 验收线 |
| --- | --- | --- | --- | --- |
| **S4** | 协议 TS 生成与 RPC 字段接线 | 阴 | `shu-code-protocol-contract`、`qi-code-build-gates` | `fe:proto:check` 绿、已实现按钮 100% 接真接口（未实现原入口保留说明禁擅删） |
| **S4** | Web / Svelte 界面与视觉交互研发 | 阳 | `shu-code-ui-render-gate`、`shu-code-ui-taste-devtools` + 入口 `dao-code-arch` | 0 Emoji、严格 CSP、反 AI 审美与 WCAG AA、双主题实图无空白、守 `qi-code-build-gates` 行数线 |
| **S4** | 桌面壳主进程与安全锁状态管理 | 阴 | `shu-code-electron-runtime`、`shu-code-state-decouple` | 窗口材质不闪、安全锁恒优先于业务态、守 `qi-code-build-gates` 原生壳行数线 |
| **S4** | 托管插件与代理安全加固 | 阴 | `shu-code-electron-runtime`、`shu-code-agent-sandbox` | 真实 Electron 握手通过、防 CSRF 与穿越 |
| **S5** | 响应测试/质检打回返修 | 阴 | `fa-code-bug-diagnosis`、`shu-code-tc-tracker` | 原会话命名 `stash` 续修、附新实图与门禁绿证 |

### 边界（绝不碰）

- 绝不碰 `src/`、`include/`、受控底座、`mobile/` 目录与未批 `schema/` 源契约；绝不擅改既有主布局、禁擅删已确认未实现原入口、禁私自放宽 eslint/CSP/旧测试、禁直推 `main`/公网分支。

## 做到什么算好

- 前端全套门禁 0 错 0 警告，真实截图全部肉眼验过无空白无错位，插件真实 Electron 握手 100% 通过。
- 独立终审中 0 处代理 CSRF、0 处路径穿越、0 处内联 CSP 违规、0 处擅删原入口或模拟成功假控件。

## 为什么成立

桌面壳与 Web UI 直面用户眼睛与浏览器安全边界，单测拦不住空白卡片、CSP 拦截和目标 Node 崩盘；把实图肉眼核验与真实 Electron 握手做成岗位硬门禁，问题当场拦截。

## 什么现象说明它可能错了

- 交付宣称修好但测试一开真桌面端就卡片空白或插件启动崩：偷懒用 Mock 代替了真图和真 Electron 握手，立刻打回补测。

## 来源与继承

- 继承自 `shi-code-team-common`，引 `shu-code-ui-render-gate`、`shu-code-ui-taste-devtools`、`shu-code-electron-runtime`、`shu-code-protocol-contract`、`shu-code-worktree-merge`、`qi-code-build-gates`；v3–v7（DAO-068–105）。
