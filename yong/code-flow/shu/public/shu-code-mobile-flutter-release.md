---
id: shu-code-mobile-flutter-release
layer: 术
title: Flutter + C11 FFI Android/iOS 构建、真机签名与隔离验收术
parent: [fa-code-release-clean]
uses: [qi-code-build-gates]
roles: [移动, 发布]
use_when: 构建、签名、真机安装或验收基于 Flutter 与纯 C11 FFI（如 libapp_mob_ffi）的 Android APK 与 iOS App 时
not_when: 纯桌面 Electron / Svelte 或纯服务端无移动端协议影响的改动
problem_types: ["残留Flutter默认蓝标图标", "在Win主机越界编iOS失败", "C11 FFI与Dart协议签名漂移引发运行时崩", "Android安全守护安装弹窗被绕过或漏提示", "只用模拟器跑通却未真机3连冷启验收"]
preconditions:
  - Android 构建机具备 Flutter SDK、NDK 与 ADB 真机连接；iOS 必须交由绑定 Mac 宿主机（Xcode）
  - 仓库已同步 C11 FFI 头文件、Dart 绑定与正式产品图标资源
  - 具备实体 Android / iPhone 真机供隔离安装与冷启验收
lifecycle: 在用
version: 2
derived_from: 多端桌面/移动研发项目真机 iOS 与真机 Android 验收实战；v1 充实重建；v2（DAO-100）补真机装机前防旧包回滚机械门禁（dao-code verify --require-ancestor）、禁平行未合入分支互盖同一实体机及跨端联调两端祖先一致核验
---
# shu-code-mobile-flutter-release Flutter + C11 FFI Android/iOS 构建、真机签名与隔离验收术

## 原则

1. **宿主机物理分工与装机前防旧包祖先硬门禁**：iOS 的 C11 FFI 交叉编译、Xcode Archive、描述文件签名与 iPhone 真机部署一律交由绑定 **Mac 宿主机**执行；Android release APK（含 arm64-v8a / 16KB 页对齐核验）在具备 NDK/Flutter SDK 的宿主机完成。**装机前必过防旧包回滚门禁**：安装 APK 或 iOS 真机包前，构建/安装脚本必须先过 `git fetch origin <dev-branch>`（联机）与 `dao-code verify --cwd . --require-ancestor origin/<dev-branch>`，非 0 物理拒装，严禁把切自老基线的旧包刷上真机。
2. **C11 FFI 与协议对账先行**：任何触及移动端 C11 FFI（`libapp_mob_ffi`）或 RPC 协议的改动，构建前必须先跑通 `build.py check-mobile`、`dart analyze --fatal-infos` 与 `flutter test`，防止 FFI 符号/结构体对齐漂移在真机上直接闪退。
3. **工业级外观与按端裁剪**：正式包必须嵌入完整尺寸的真实产品图标（严禁残留 Flutter 默认蓝标），启动屏与主题一致，且严格裁剪移动端不支持的桌面专属控件（如隐藏「设为主设备」按钮）。
4. **尊重真机系统安全弹窗，绝不绕过**：部分 Android 厂商系统安全安装守护或 iOS 安装时触发的系统安全确认、信任开发者证书弹窗，必须如实提示用户点击放行，严禁尝试脚本绕过或关闭系统安全守护。
5. **实体真机 3 连杀进程冷启必测 + 禁平行未合分支互盖真机**：模拟器网络栈与真机差异极大；交付前必须在实体 Android 与 iPhone 上完成安装、图标确认、连续 3 次强杀进程冷启 5 秒内在线与跨端实发收消息截屏验收。严禁多个平行未合入开发分支交替向同一实体真机刷包互相覆盖；跨端/跨机联调前必核主从两端 HEAD 同含最新 `origin/<dev-branch>` 祖先。

## 执行清单

1. 在 `mobile/` 目录运行 `dart analyze --fatal-infos`（0 告警）与 `flutter test`（全绿），并在仓库根运行 `build.py check-mobile`
2. 核对 Android / iOS 应用图标资源均为正式产品图标（0 默认 Flutter 蓝标），界面已裁剪桌面专属无效按钮
3. Android 端编译 release APK 并校验原生 `.so` 架构与 16KB 页对齐；iOS 端交由 Mac 宿主机完成签名与 Archive/安装
4. 装机前必过 `git fetch origin <dev-branch> && dao-code verify --cwd . --require-ancestor origin/<dev-branch>`（非 0 物理拒装，禁平行未合分支互盖真机；多端联调核两端祖先一致），再在实体机安装正式包（遇系统安全安装弹窗提示用户确认），保留独立隔离配置不污染生产数据
5. 执行实体机连续 3 次强杀进程冷启与跨端收发消息实测，确认 5 秒内稳定在线并留存真机截屏证据

## AI 做不到的

手机解锁亮屏、信任 USB 调试授权、点击 Android 厂商安全守护 / iOS 系统安全安装确认弹窗、以及 App Store / TestFlight 正式分发审批，必须由用户本人操作。

## 做法

### 一、双端构建与验收命令对照表

| 阶段 | Android（Win11 / Mac 均可） | iOS（仅限 Mac 宿主机） | 通过判据 |
| --- | --- | --- | --- |
| 静态与协议对账 | `python3 build.py check-mobile` + `cd mobile && dart analyze --fatal-infos && flutter test` | 同左 | `No issues found!`，测试 0 失败 |
| 原生 FFI + 打包 | 编译 Android NDK `libapp_mob_ffi.so` → `flutter build apk --release` | Mac 编译 iOS FFI 静态库 → `flutter build ios --release` / `xcodebuild` | 产物产出完整，Android `.so` 页对齐核验通过 |
| 真机安装与冷启 | 先过 `dao-code verify --cwd . --require-ancestor origin/<dev-branch>` → `adb install -r <apk>`（遇弹窗请用户点确认）→ 3 连强杀冷启 | 先过 `dao-code verify --cwd . --require-ancestor origin/<dev-branch>` → Xcode / `devicectl` 装机 → iPhone 3 连强杀冷启 | 祖先门禁 `exit 0`、真实产品图标、5s 内在线、0 次 `-100018`、实图留证 |

### 二、移动端核心回归必查 4 项

1. **冷启重连**：杀进程 3 连冷启均按 `shu-code-cross-device-net` 走 LAN SPKI TLS 优先，5s 内在线。
2. **原生键盘与直触交互**：输入框弹出不遮挡消息区、直触与终端手势正常（防软键盘与触控回归）。
3. **控件裁剪**：不显示「设为主设备」等桌面专属无效入口。
4. **跨端实收发**：与 Win11 / Mac 主设备互发消息与附件真实落盘可见，非演示数据。

## 做到什么算好

- `dart analyze --fatal-infos`、`flutter test`、`build.py check-mobile` 全部 0 错误 0 告警。
- Android 与 iOS 实体真机均已完成安装、真实产品图标核对、3 连杀进程冷启 5 秒内在线与跨端实测截屏。
- 全程无跨主机越界编 iOS 尝试，无绕过手机系统安全拦截行为。

## 为什么成立

某多端 C11+Electron 项目移动端底层挂载纯 C11 FFI（`libapp_mob_ffi`）并运行在真机 iOS 与真机 Android 设备上，FFI 符号错配、16KB 页对齐、iOS 透明代理假接通与部分 Android 厂商系统安全安装守护只有在真机全链路构建验收中才会真实暴露，模拟器无法替代。

## 什么现象说明它可能错了

- 仅修改纯 Dart 工具函数或单测文件时，每次小提交都重编双端 NDK/Xcode 装实体机耗时 20 分钟：开发期先跑 `dart analyze` + `flutter test`，待波次合入交付前集中执行双端实体真机全量验收。

## 来源与继承

- 挂在 `fa-code-release-clean` 之下，引用 `qi-code-build-gates`。
- 充实重建自原 `shu-code-mobile-flutter-release` v1，补齐 C11 FFI 对账、`dart analyze --fatal-infos`、Android 16KB 页对齐与真机四项回归重点。
