---
id: shu-code-mac-signing
layer: 术
title: macOS Developer ID 正式签名、防 TCC 弹窗与 Keychain 防阻塞术
parent: [fa-code-release-clean]
uses: []
roles: [发布]
use_when: 在 macOS 宿主机上编译、热替换或正式打包核心二进制、桌面 .app 或 .dmg 安装包时
not_when: Windows / Linux 平台构建，或 Xcode 本地调试 iOS 真机（iOS 调试需用 Apple Development）
problem_types: ["误用Apple Development签生产核心导致Keychain弹窗卡死", "漏加entitlements导致本地网络或子进程被沙盒拦截", "把Keychain解锁密码写进脚本或日志", "热替换后签名失效触发反复TCC权限弹窗"]
preconditions:
  - 当前操作宿主机为真实 macOS 机器且已安装合法 Developer ID Application 证书
  - 仓库内具备完整的权限清单（如 build-res/entitlements.mac.plist）
  - 明确 Keychain 解锁口令绝不落盘、仅经 stdin 或用户交互传递
lifecycle: 在用
version: 1
derived_from: 多端桌面/移动研发项目 Mac 端热替换 Keychain 卡死排障实战；原 shu-code-mac-signing 充实重建
---
# shu-code-mac-signing macOS Developer ID 正式签名、防 TCC 弹窗与 Keychain 防阻塞术

## 原则

1. **生产二进制固定使用 `Developer ID Application`**：macOS 桌面应用（`.app`）、侧车与原生核心二进制（如 `app-core`）一律使用 `Developer ID Application` 证书 + `--options runtime`（Hardened Runtime）+ `--entitlements` 签名，**严禁**使用临时 `Apple Development` 或 ad-hoc（`-`）签名替换生产二进制。
2. **稳定身份防 TCC 权限雪崩**：macOS TCC（本地网络、屏幕录制、辅助功能、Keychain 访问控制表）按代码签名 Designated Requirement（Team ID + Bundle/Identifier）绑定授权；每次重编若签名身份漂移或退化为 ad-hoc，会立刻触发系统权限弹窗重问甚至后台服务静默挂死。
3. **Keychain 解锁口令零落盘**：远程或自动化签名需要解锁登录钥匙串时，口令只允许经 `stdin` 内存传入或由用户亲自输入，严禁把口令拼在命令行 `-p <密码>` 参数里（会被 `ps` 与 shell history 记录），更严禁写入脚本、环境变量文件或日志。
4. **先签内层后签外层，签完必验冷启**：打包 `.app` 时遵循由内向外签名顺序（动态库/侧车二进制 → Helper → 主 `.app`）；热替换或出包后必须实测 `codesign -dvvv`、`codesign --verify --deep --strict` 以及核心冷启 5 秒内输出 `DM-READY` 且无 Keychain 挂起。

## 执行清单

1. 核对目标为 macOS 生产核心或桌面应用，选定合法 `Developer ID Application` 身份与完整 `entitlements.mac.plist`
2. 按由内向外顺序执行带 `--force --options runtime --timestamp --entitlements` 的正式签名
3. 运行 `codesign -dvvv` 与 `codesign --verify --deep --strict` 核验签名身份、Hardened Runtime 与权限清单全部正确
4. 核对整个过程 0 处明文口令出现在脚本、命令行参数、终端日志或 Git 变更中
5. 冷启重启服务，确认 5 秒内输出 `DM-READY`、无 Keychain/TCC 弹窗阻塞且局域网对端连通正常

## AI 做不到的

输入用户登录钥匙串（Keychain）解锁口令、Apple Developer 账号与证书续期、以及首次授予系统 TCC 隐私权限（屏幕录制/辅助功能/完全磁盘访问），必须由用户本人亲自操作。

## 做法

### 一、标准签名与双校验命令模板

```bash
# 1. 单个原生二进制（如核心或侧车）正式签名
codesign --force --options runtime --timestamp \
  --entitlements build-res/entitlements.mac.plist \
  --sign "Developer ID Application: <Team Name (TEAMID)>" \
  "<binary_path>"

# 2. 核验签名身份、TeamIdentifier、Runtime 标志与 entitlements
codesign -dvvv --entitlements :- "<binary_path>"
codesign --verify --deep --strict --verbose=2 "<app_or_binary_path>"

# 3. 检查是否误用了 Apple Development 或 ad-hoc（Authority 必须为 Developer ID Application）
```

### 二、常见 macOS 签名故障速诊表

| 现象 | 根因 | 立即修法 |
| --- | --- | --- |
| `app-core` 启动卡死在 `dev_init` 不出 `DM-READY` | 误用 `Apple Development` 或 ad-hoc 重签，Keychain ACL 弹无头确认框阻塞后台进程 | 用原 `Developer ID Application` + `entitlements` 重签后冷启 |
| 每次热替换后系统重复弹窗索要本地网络/辅助功能权限 | 签名身份变化或未固定 Bundle/Identifier 导致 TCC 记录失效 | 保持同一正式证书与稳定签名标识符 |
| 运行时拉起子进程或加载动态库报 `SIGKILL (Code Signature Invalid)` | 启用了 Hardened Runtime 但 `entitlements` 缺对应允许项或子二进制未签 | 补齐 `entitlements.mac.plist` 并由内向外全量重签 |

## 做到什么算好

- `codesign -dvvv` 明确显示 `Authority=Developer ID Application: ...` 与 `flags=...runtime`，`codesign --verify --deep --strict` 退出码为 `0`。
- 冷启 `app-core` 或 `.app` 在 5 秒内完成 `DM-READY` 且零 Keychain 卡死、零重复 TCC 授权弹窗。
- 全流程日志与仓库历史中 0 处口令/证书私钥泄漏。

## 为什么成立

某多端 C11+Electron 项目 Mac 热替换实战中，一次误用 `Apple Development` 且漏带 `entitlements` 重签 `app-core`，直接导致后台启动时 `dev_init` 读 Keychain 永久卡死且无前台提示，排查成本极高。把签名身份、由内向外顺序、双重 `codesign` 核验与 5 秒冷启探活固化为术卡，可彻底杜绝此类隐蔽故障。

## 什么现象说明它可能错了

- Xcode 本地调试 iOS 真机应用被误套本卡强切 `Developer ID` 导致无法装机：本卡明确仅约束 macOS 桌面应用与原生核心二进制，iOS 调试仍遵循 Xcode Apple Development 流程。

## 来源与继承

- 挂在 `fa-code-release-clean` 之下。
- 充实重建自原 `shu-code-mac-signing` v1，补充由内向外签名顺序、TCC 防雪崩原理、stdin 口令防泄漏与三类故障速诊表。
