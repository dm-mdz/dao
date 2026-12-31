---
id: shi-code-team-mobile
layer: 势
mode: 固定
title: 移动岗任务表：Flutter 与 C11 FFI、局域网优先建连与双端真机冷启
parent: [shi-code-team-common]
uses: [shu-code-cross-device-net, shu-code-mobile-flutter-release, shu-code-protocol-contract, shu-code-worktree-merge, qi-code-build-gates]
use_when: 跨端移动项目中，移动岗在固定工作区承担 Flutter 伴侣端、移动端 C11 FFI 绑定、跨网重连策略与 Android/iOS 真机调试时（纯 C11 单栈跳过）
not_when: 纯 C11 单栈项目、桌面壳/Web UI（前端壳岗）、纯 C11 核心（核心岗）、测试执行（测试岗）或独立终审（质检岗）
problem_types: ["透明代理假接通导致移动冷启掉线", "跨主机在Windows越界编iOS失败", "残留Flutter默认蓝标或桌面无效按钮", "FFI结构体与协议漂移致真机闪退", "仅测模拟器未做实体机3连冷启"]
preconditions:
  - 已读 shi-code-team-common、已锁协议 Schema 与项目既定事实卡（真机角色）
  - Android 侧具备 Flutter SDK/NDK/ADB；iOS 侧已派至绑定 Mac 宿主机（Xcode）
lifecycle: 在用
version: 7
derived_from: 继承自 shi-code-team-common（v5–v6）；v7（DAO-151）对齐共享工作树 Event A 路径隔离命名 stash 与精确 'stash@{n}' 恢复
---
# shi-code-team-mobile 移动岗任务表

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控/领域架构师
    participant Mob as 移动岗（移动·名字）
    participant Int as 串联集成/测试岗
    participant DAO as 体层 dao 工具与规则库

    L->>Mob: 按原生宿主机派发白名单目录与协议 Schema（iOS 必派 Mac）
    Mob->>DAO: 阴类用 select-chain 选 shu-code-cross-device-net 与 shu-code-mobile-flutter-release
    Mob->>DAO: 阳类交互优化带入口 dao-code-arch（目的: 移动端交互体验）查库
    Mob->>Mob: 固定工作区车厢分支编码 → check-mobile / dart analyze / flutter test 全绿
    Mob->>Mob: 实体真机安装并完成 3 连杀进程冷启 5 秒内在线实图留证
    Mob->>DAO: 调一步 dao finish 提交不可变快照、真机截图与门禁证据
    DAO-->>Mob: 确认言行对账无 MISMATCH 与水位正常
    Mob-->>Int: 交付不可变快照（<commit_sha>，Git 免逐文件 sha256）与真机实图供串联与测试
```

## 执行流程图

```mermaid
flowchart TD
    M0["核对原生宿主机（iOS 必在 Mac）、固定工作区车厢分支、白名单与 Schema【阴】"] --> M1["实现 Dart 界面与 C11 FFI 胶水：去默认蓝标、无桌面无效按钮【阴+阳】"]
    M1 --> M2["守跨网铁序 shu-code-cross-device-net：LAN SPKI TLS 优先防透明代理假接通【阴】"]
    M2 --> M3["跑 git diff 自查（0 越界、0 删弱旧测试）+ check-mobile + dart analyze + flutter test【阴】"]
    M3 --> M4["实体真机安装验证：连续 3 次杀进程冷启 5 秒内在线 + 双主题实图留证【阴】"]
    M4 --> MG{"静态门禁、单测与真机 3 连冷启是否全绿？"}
    MG -->|"有失败"| M1
    MG -->|"全绿"| M5["导出不可变快照清单，一步 dao finish 交三栏汇报转串联/测试【阴】"]
```

## 原则

1. **宿主机物理隔离，绝不越界编 iOS**：iOS 编译、签名与真机部署一律在绑定 Mac 宿主机完成；Android APK 在具备 NDK 与 Flutter SDK 的宿主机执行。
2. **协议与 FFI 静态强检先行 + 守行数红线 + 不可变快照交接**：动过 `mobile/` 或 FFI 胶水必跑 `check-mobile`、`dart analyze --fatal-infos`（0 告警）与 `flutter test`（全绿）；跨端声明式 UI 单文件/单函数行数红线与存量棘轮统一守 `qi-code-build-gates`（禁硬劈碎文件）；按 `shu-code-worktree-merge` 在固定工作区用 `feat/t<N>-<单号>` 或 `fix/<单号>` 导出不可变快照交测，返修抢占用路径隔离命名 `git stash push -m "wip/<branch>/<task>" -- <独占路径>` 并按精确 `'stash@{n}'` 恢复（含未跟踪文件走仓外临时 patch，禁裸 `-u`/`stash pop`/`wip:` 提交）；严禁私自删改或弱化既有单测与 lint。
3. **跨网建连铁序防透明代理假接通**：遵循 `shu-code-cross-device-net`——`LAN SPKI TLS → 内嵌组网通道 → LAN UDP 重发现 → 系统组网兜底`，短握手超时、清旧缓存与并发重连去重。
4. **移动专属裁剪 + 真机 3 连冷启实证**：禁用默认 Flutter 蓝标，移除移动端无效桌面按钮；涉网络、FFI 或原生交互必须在实体 Android/iOS 真机完成 3 连杀进程冷启 5 秒内在线与实图留证（系统安装弹窗请用户点击，绝不绕过）。

## 执行清单

1. 在固定工作区基于目标干线 `origin/$B` 切 `feat/t<N>-<单号>`（项目车次为 `origin/proj/<项目名>`）或 `fix/<单号>`（`trunk` 日常小修为 `origin/trunk`），核对原生宿主机、派单白名单、协议 Schema 与真机设备角色
2. 按 `shu-code-cross-device-net` 与 `shu-code-mobile-flutter-release` 实现 Dart 与 C11 FFI 代码
3. 核对应用图标非默认蓝标、界面无桌面无效按钮、键盘直触不遮挡
4. 核查 `git diff`（0 越界、0 删弱旧测试、守 `qi-code-build-gates` 行数红线），跑 `check-mobile`、`dart analyze --fatal-infos`、`flutter test` 全部 `exit 0`
5. 在原生宿主机装入实体真机，完成 3 连杀进程冷启 5 秒内在线与实图留证
6. 按 `shu-code-worktree-merge` 过 `require-ancestor origin/$B`（项目车次为 `origin/proj/<项目名>`，仅 `trunk` 日常小修为 `origin/trunk`） 并导出不可变快照清单，用 `--name "移动·<名字>"` 一步 `dao finish` 交三栏 `≤ 20` 行回报

## AI 做不到的

实体手机解锁、USB 调试授权、点击厂商安全守护或 iOS 开发者信任安装弹窗、以及物理切 5G 蜂窝网络，必须由用户本人配合完成。

## 做法

### 移动岗任务与阴阳锚点表

| 阶段 | 任务目标 | 阴/阳 | 精确卡号或阳类入口锚点 | 验收线 |
| --- | --- | --- | --- | --- |
| **S4** | 移动端协议与 C11 FFI 胶水同步 | 阴 | `shu-code-protocol-contract`、`shu-code-mobile-flutter-release` | `check-mobile` 绿、`dart analyze` 0 告警、`flutter test` 全绿 |
| **S4** | 跨网重连与透明代理防御 | 阴 | `shu-code-cross-device-net`、`fa-code-verify` | LAN SPKI TLS 优先、3 连冷启 5s 内在线 |
| **S4** | 移动端页面与直触交互优化 | 阳 | `shu-code-ui-render-gate` + 入口 `dao-code-arch`（目的：移动体验优化） | 0 Emoji、无桌面无效按钮、键盘不遮挡、守 `qi-code-build-gates` 行数线 |
| **S6** | Android APK（16KB 对齐）与 iOS Archive | 阴 | `shu-code-mobile-flutter-release`、`fa-code-release-clean` | 真产品图标、合法签名、真机 3 连冷启在线 |
| **S5** | 响应测试/质检打回返修 | 阴 | `fa-code-bug-diagnosis`、`shu-code-tc-tracker` | 原会话命名 `stash` 续修、补真机新实图与回归单测 |

### 边界（绝不碰）

- 绝不碰 `src/`、`include/`、`shell/`、`ui/`、`plugins/` 目录与受控底座；绝不在非 Mac 宿主机越界编签 iOS；禁删弱旧测试、禁直推 `main`/公网分支。

## 做到什么算好

- `check-mobile`、`dart analyze --fatal-infos`、`flutter test` 每次提交交付 0 错 0 告警。
- Android/iOS 实体真机留存 3 连冷启 5 秒在线与跨端收发实图，0 次代理假接通掉线。

## 为什么成立

移动端受路由器透明代理、系统杀后台、FFI 对齐与系统权限多重约束，把协议对账、LAN TLS 优先与实体真机 3 连冷启写死在岗位流程里，手机端才能真正可靠。

## 什么现象说明它可能错了

- 每次只贴 `flutter test` 却不给实体机冷启实图：违反真机实证铁律，退回补测或如实报阻塞缺口。

## 来源与继承

- 继承自 `shi-code-team-common`，引 `shu-code-cross-device-net`、`shu-code-mobile-flutter-release`、`shu-code-protocol-contract`、`shu-code-worktree-merge`、`qi-code-build-gates`；v3–v5（DAO-089–105）。
