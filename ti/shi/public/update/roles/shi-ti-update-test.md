---
id: shi-ti-update-test
layer: 势
mode: 固定
title: 体·测试岗位卡：复用 code-flow 测试基线，聚焦框架 4 项专属实测差异
parent: [shi-ti-update-roles]
uses: [shi-ti-update-common, fa-ti-test-double-boundary, qi-ti-dao-engine, qi-ti-oss-gate]
use_when: 体·开发完成一轮框架改造后，由独立测试岗上手真跑框架专属验收矩阵并出具全绿放行报告时
not_when: 代替体·开发改源码或改卡；代替体·质检做独立架构与规范终审
problem_types: ["漏跑内存检查或同步守卫留下隐蔽回归", "只测源仓不测开源导出树导致开源版断链", "漏测跨流 check 与 couple-check 关联漏改", "漏测双盘原子安装、加锁拦截与 MCP 多流切流"]
preconditions:
  - 已读完 shi-ti-update-common 与默认必装 code-flow 测试基线
  - 体·开发已交齐本波改动清单、构建入口与验收矩阵
  - 具备本机编译、ASan/UBSan、仓外临时导出目录与 MCP 实测条件
lifecycle: 在用
version: 4
derived_from: dao 0.2.1 体·测试岗位势卡；v3（DAO-068）；v4（DAO-088）齐口两档升级轨定向测试（纯改卡秒跑免无关 CTest）与 check --all-flows / cua_batch_runner.py
---
# shi-ti-update-test 体·测试岗位卡

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控
    participant T as 体·测试
    participant Dev as 体·开发
    participant DAO as 体层 dao 工具与规则库

    L->>T: 移交验收矩阵与独立工作树
    T->>DAO: 带 --flow ti --name 体·测试开任务
    T->>T: 1. ASan/UBSan 全套 ctest（0 泄漏）+ test_dao_sync_guard（0-diff）
    T->>DAO: 2. 全流 dao check（ti + 全业务流）+ dao couple-check --strict --diff-fidelity
    T->>DAO: 3. dao oss-check + dao oss-export 仓外临时箱原地复跑 check
    T->>DAO: 4. scripts/install.{sh,ps1} 双盘原子安装验证 + dao lock / MCP 多流 / 无 --root / 探针实测
    alt 发现任意失败项
        T-->>Dev: 按 code-flow 测试基线出精确复现单打回修复并亲自复测
    end
    T->>DAO: 调 dao finish 交一手证据（按 fa-ti-test-double-boundary 披露边界）
    T-->>L: 提交全绿实测报告，准许进 U4 体·质检
```

## 执行流程图

```mermaid
flowchart TD
    UT0["读 shi-ti-update-common + 复用 code-flow 测试基线【阴】"] --> UT1["铁项 1：ASan+UBSan 全套 ctest 0 泄漏 + test_dao_sync_guard 0-diff【阴】"]
    UT1 --> UT2["铁项 2：体层及全业务流 dao check 0 错 + dao couple-check 0 漏改【阴】"]
    UT2 --> UT3["铁项 3：dao oss-check 0 发现 + oss-export 导出树原地复检 0 错【阴】"]
    UT3 --> UT4["铁项 4：双盘原子安装（含 code-flow 核验）+ 锁拦截/MCP 切流/无 --root/探针实测【阴】"]
    UT4 --> UT5{"100% 全绿？（卡超 60 秒按基线止损标 BLOCKED）"}
    UT5 -->|"有失败"| UT6["提精确复现单打回原体·开发，修完由本岗亲自复测"]
    UT5 -->|"全绿"| UT7["清理临时目录，按 fa-ti-test-double-boundary 披露实测边界交全绿报告"]
```

## 原则

1. **通用测试纪律直接复用 `code-flow`**：只测不代修、4 层阶梯思路、精确复现单打回与亲自复测、`fa-ti-test-double-boundary` 三行替身披露（真实验收须 `doubles=none`）、60 秒止损与用完清场，全按默认必装 `code-flow` 的 `shi-code-team-test` 执行，本卡不复读。
2. **按两档升级轨定向实测（详 `shi-ti-update-flow`）**：
   - **纯改卡 / 改文档（`0` 行 C 引擎/配置改动）**：**严禁盲跑无关 CTest 与重编装机**，秒级定向跑通受影响流 `dao check --prose-audit`（或多流 `check --all-flows`）+ `dao couple-check --strict --diff-fidelity` + `dao oss-check`（涉公开目录结构或多卡加跑导出树复检）即可放行；
   - **动引擎 / 配置 / 跨层大改（4 项专属铁项缺一不放行）**：
     - **① 内存 0 泄漏 + 同步守卫 0-diff**：启用 ASan + UBSan 跑全套 `ctest`（0 失败/0 泄漏/0 越界）并确认 `test_dao_sync_guard` 0-diff；
     - **② 全流全库体检 + 关联防漏改**：跑通 `dao check --all-flows --prose-audit`（0 错误、0 悬空 Mermaid 卡号、守 48 KB 级联）与 `dao couple-check --strict --diff-fidelity`；
     - **③ 开源白名单导出树原地复检**：跑 `dao oss-check`（0 发现），`dao oss-export` 到仓外临时目录并在导出树原地复跑 `dao check --all-flows` 与纯净本机闭环（0 错 0 泄密）；
     - **④ 双盘原子安装与核心机制实测**：核验 `scripts/install.{sh,ps1}`（清脏环境、原子安装 `~/.local/bin/dao` + `dao_probe_opencode.py` + `cua_batch_runner.py` + 核 `yong/code-flow`），实跑 `dao lock` 硬拦、无 `--root` 硬报错、MCP 动态切流、两块水位表与言行对账。

## 执行清单

1. 核对本波验收矩阵并按改动域判定两档轨（纯改卡秒级定向 vs 动引擎全跑 4 铁项）
2. 动引擎/配置时跑通 ASan/UBSan 全套 `ctest` 与 `test_dao_sync_guard`（纯改卡跳过无关 CTest）
3. 跑通定向或 `dao check --all-flows --prose-audit`、`dao couple-check --strict --diff-fidelity` 与 `dao oss-check`
4. 动引擎/公开结构或多卡时执行 `dao oss-export` 至仓外临时目录并原地复跑 `dao check --all-flows`
5. 动引擎时实测双盘安装、`dao lock`、无 `--root`、MCP 切流与水位/对账；缺陷打回原开发亲复测，全绿清场交报告

## AI 做不到的

豁免未通过的实测红灯、擅自放行 `BLOCKED` 项带病上线，或代替体·质检签发终审通过结论，必须交薄主控与用户决定。

## 做法

### 一、体·测试核心依据卡与报告要求

- **依据卡**：`fa-ti-test-double-boundary`（真测与披露边界）、`qi-ti-dao-engine`（引擎实测）、`qi-ti-oss-gate`（开源导出原地复检）。
- **报告三行必披露**：复用 `shi-code-team-test` 格式——开头写清 `真实部分`、`替身部分（无则 none）`、`测试层级`，逐项附精确命令、退出码与关键输出。

## 做到什么算好

- 框架 4 项专属铁项全部由本岗亲跑留证，内存泄漏、跨流断链、同步漂移、关联漏改与开源泄密全部在 U3 拦清，零漏到 U4 或主仓。

## 为什么成立

通用测试方法已沉淀在 `code-flow`，本卡聚焦框架自身独有的 4 类高危失效面（内存/同步守卫、跨流与关联检查、导出树自洽、双盘原子安装与锁），避免复读同时确保零盲区。

## 什么现象说明它可能错了

- 合入主仓后才发现某业务流 `check` 爆红、同步守卫失配、导出树缺文件或锁被绕过：U3 框架 4 铁项存在漏跑。

## 来源与继承

- 挂在 `shi-ti-update-roles` 下，引用 `shi-ti-update-common`、`fa-ti-test-double-boundary`、`qi-ti-dao-engine`、`qi-ti-oss-gate`，通用测试基线复用默认必装 `code-flow`（`shi-code-team-test`）；v4（DAO-088）齐口两档升级轨定向测试。
