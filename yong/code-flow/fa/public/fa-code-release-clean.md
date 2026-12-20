---
id: fa-code-release-clean
layer: 法
title: 跨 Win11/macOS/iOS/Android 正式签名打包与零宿主污染交付法
parent: [dao-code-hygiene]
uses: [shu-code-mac-signing, shu-code-win-installer, shu-code-mobile-flutter-release]
roles: [发布]
use_when: 执行 Win11 / macOS / iOS / Android 正式打包、签名、二进制热替换、跨机覆盖部署或实机安装验收时
not_when: 单机单仓开发分支日常本地增量调试编译（不对外交付安装包，也不涉跨机覆盖）；或双仓公网开源双许可脱敏导出与 R1 零证书云端草稿发版（见 fa-code-oss-release）
problem_types: ["macOS错证书签核心触发Keychain弹窗卡死", "Win安装包默认塞桌面快捷方式或弹黑框", "拉起GUI被JobObject回收不可见", "移动端留Flutter蓝标或越界编iOS", "发布包混入私有配置或残留", "跨机覆盖未核目标机HEAD致静默回退", "跳过结案未验交付回执就报完工"]
preconditions:
  - 待打包分支已通过全量门禁、单测与独立冷盲红队 PASS
  - 具备各目标平台合法正式签名证书、权限清单与原生构建宿主机（Mac 编 macOS/iOS）
  - 具备干净隔离或受控真机安装验收环境
lifecycle: 在用
version: 4
derived_from: 多端桌面/移动研发项目出包与真机核验手册；项目级工程协作规范；v2（DAO-057）补跨机祖先核验；v3（DAO-059）补 deliverable 与 delivery_receipt；v4（DAO-076）与 fa-code-oss-release 边界互指
---
# fa-code-release-clean 跨 Win11/macOS/iOS/Android 正式签名打包与零宿主污染交付法

## 原则

1. **原生宿主机不越界构建**：macOS/iOS 由 Mac 主机构建签名，Win 安装包与 Android APK 在对应宿主机产出，禁跨机拼半成品。
2. **正式签名零妥协**：macOS 生产桌面与核心二进制必用 `Developer ID Application` + `--options runtime` + 完整 `entitlements`，禁用 `Apple Development` 签生产物。
3. **安装包洁净铁律**：桌面快捷方式默认**不勾选**、无黑框、零默认蓝标，卸载/更新不毁用户数据目录。
4. **拉起即验收 + 发前泄密扫描**：安装或热部署重启后必验前台截屏、进程存活与核心健康（如 `DM-READY`），临时残留为 0；发包前过 `scan_release.mjs`（0 findings）与白名单。
5. **跨机覆盖强制祖先核验**：跨机同步/传 bundle/远程覆盖前，必查目标机 `HEAD`/工作区并跑 `git merge-base --is-ancestor <目标HEAD> <待部署SHA>`；有未并入提交严禁 `checkout -f`/`reset --hard` 或旧基线覆盖，先合并再编（单机开发免检）。
6. **交付回执硬核验**：交账/发包前核 `dao status --task` 返回 `deliverable=true`，回复必回显 `dao finish` 输出的 `delivery_receipt`；跳过结案视作未完工。

## 执行清单

1. 核待打包 commit 已过静态门禁、单测、`scan_release.mjs`（0 findings）及冷盲红队 `PASS`
2. 跨机同步/覆盖前查目标机 `HEAD` 与工作区并过 `git merge-base --is-ancestor`（有未并提交先合并；单机本地免检）
3. 在各原生宿主机完成正式打包与签名（Win11 NSIS / macOS dmg / Android APK / iOS Archive）
4. 核 macOS `codesign -dvvv`（Developer ID + hardened runtime + entitlements）与 Win 快捷方式默认未勾选/无黑框/脱离 Job Object
5. 核移动端真机图标非蓝标、无桌面无效按钮，完成真机 3 连冷启与零残留，汇总产物路径与 `sha256`
6. 交账前核 `dao status --task` 为 `deliverable=true`，回复必回显 `delivery_receipt`

## AI 做不到的

证书续期、Apple 公证凭据、Keychain 解锁口令输入、手机系统安全安装确认弹窗、以及最终对外发布放行，必须由用户本人操作或批准。

## 做法

### 一、四端正式打包与核心验收线对照表

| 目标平台 | 构建宿主机与主命令 | 签名与洁净红线 | 实机拉起验收线 | 下挂术卡 |
| --- | --- | --- | --- | --- |
| Windows 11 | Win11 宿主机：`pnpm run fe:pack:win`（Electron + `build-res/installer.nsi`） | 默认不勾桌面快捷方式（`Section /o` / `unchecked`）、GUI 无黑框、真实 `.ico` | 脱离 Job Object 交互桌面拉起，3s 后截屏确认前台窗口与任务栏可见 + 核心健康 | `shu-code-win-installer` |
| macOS (arm64) | Mac 宿主机：`pnpm run fe:pack:mac`（dmg） | `Developer ID Application` + `--options runtime` + `entitlements.mac.plist`；口令仅 stdin 内存传 | `codesign -dvvv` 核验通过；`app-core` 5s 内 `DM-READY` 且无 Keychain 弹窗阻塞 | `shu-code-mac-signing` |
| Android | 具备 Flutter SDK + ADB 的宿主机（release APK） | 真实产品图标（禁默认蓝标）、遵循系统安装确认弹窗不绕过安全校验 | 真机覆盖/干净安装成功，连续 3 次杀进程冷启 5s 内在线截屏 | `shu-code-mobile-flutter-release` |
| iOS | **必须 Mac 宿主机**（Xcode / `xcodebuild`） | 合法描述文件与团队签名、真实图标、按设备裁剪桌面专属控件 | iPhone 真机安装后连续 3 次杀进程冷启 5s 内在线且 0 次 `-100018` | `shu-code-mobile-flutter-release` |

### 二、跨机覆盖祖先核验与热替换区分

- **祖先核验（仅跨机同步/传 bundle/远程覆盖触发）**：① 查目标机 `git rev-parse HEAD` 与 `git status --short`；② 跑 `git merge-base --is-ancestor <目标HEAD> <待部署SHA>`；③ 非零或脏工作区即停手合并，禁 `checkout -f`/`reset --hard`（独立建仓无共同历史时改核近期提交与关键目录防漏合）。
- **热替换 vs 正式包**：开发期单二进制热替换可免 dmg/公证，但**绝不豁免正式签名、拉起验收与跨机祖先核验**；RC/正式包按波次集中打包，禁小修频繁出四端包。
- **公网开源发布边界**：双仓公网开源发版、双许可防套皮、导出期确定性脱敏与 R1 零证书 CI/草稿发版统一走 `fa-code-oss-release`，与本卡并列互补。

## 做到什么算好

- 四端干净真机安装拉起 100% 通过，0 黑框/弹窗卡死/默认蓝标/擅塞桌面图标/跨机回退；交付附版本、SHA、`sha256`、真机截屏及 `deliverable=true` 后的 `delivery_receipt`。

## 为什么成立

四端末公里最易在平台签名/Job Object/快捷方式、跨机旧基线覆写及跳过结案口头交账上翻车；统一发包法统筹平台术卡、祖先核验与交付回执方可闭环。

## 什么现象说明它可能错了

- 未收敛波次频繁打四端包：改按波次集中打包；只靠 CI 报完或漏 `deliverable=true`/`delivery_receipt`：视作未完工；单机开发硬卡跨机核验则属一刀切误用。

## 来源与继承

- 挂 `dao-code-hygiene`，下挂 `shu-code-mac-signing`、`shu-code-win-installer`、`shu-code-mobile-flutter-release`；v2（`DAO-057`）补跨机祖先核验，v3（`DAO-059`）补 `deliverable`/`delivery_receipt`，v4（`DAO-076`）明确与 `fa-code-oss-release` 边界互指。
