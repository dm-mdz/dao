---
id: shu-code-electron-runtime
layer: 术
title: Electron 插件双模宿主、Node 20 JSON 降级、签名握手与缩放渲染节流术
parent: [fa-code-verify]
uses: []
roles: [前端壳]
use_when: 开发、升级、调试或验收运行在 Electron 桌面宿主内的本地/远端双模托管插件或壳层窗口渲染时
not_when: 仅在独立服务器 Docker 或纯静态网页中运行且不接入 Electron 宿主时
problem_types: ["Electron内置Node20缺node:sqlite启动即崩", "健康检查头不认X-BF-Challenge报spoof拒收", "stdin未听bf:host:init拿不到nonce", "整页缩放未持久化或错位", "流式高频重绘卡死渲染进程"]
preconditions:
  - 插件由桌面宿主以 ELECTRON_RUN_AS_NODE=1（本地模式）或远端代理（远端模式）托管
  - 本机存在目标版本真实 Electron 桌面二进制供运行时实测
  - 具备独立自包含部署目录（不依赖外部源码仓相对路径）
lifecycle: 在用
version: 1
derived_from: 多端桌面/移动研发项目 Electron 33 插件排雷实战；原 shu-code-electron-runtime 充实重建
---
# shu-code-electron-runtime Electron 插件双模宿主、Node 20 JSON 降级、签名握手与缩放渲染节流术

## 原则

1. **禁硬依赖 Node 22+ 专属内置模块，强制 JSON 降级等价**：Electron 33 内置 Node 20.18 不含 `node:sqlite`；所有托管插件必须动态 `import('node:sqlite')` 并在捕获失败时无缝降级为等价 JSON 文件存储（字段、校验、原子写语义 100% 对齐），且降级路径必须纳入自动化单测覆盖。
2. **双模宿主自包含（local / remote），零外部仓相对路径依赖**：托管插件必须支持本地独立子进程启动与单端口反向代理聚合（如 `dao-code-flow` 聚合四页签），所有前端请求使用相对根路径（`API_BASE = new URL('.', window.location.href).pathname.replace(/\/$/, '')`）兼容代理前缀，部署包自包含无 `../../../` 外部源码依赖。
3. **凭证走 `stdin` 协议 + `X-BF-Challenge` HMAC 签名握手**：启动后立即监听 `stdin` 接收 `bf:host:init`（获取 `nonce`、`hostSecret`、`projId`、`projRoot`），绝不硬依赖环境变量；`/api/health` 必须读取请求头 `X-BF-Challenge` 并按 `HMAC-SHA256(nonce, challenge + "|" + pluginId)` 返回 `proof`，防止伪造或端口抢占。
4. **整页缩放与流式渲染节流**：Electron 桌面壳提供整页 `zoomFactor` 缩放并持久化（含内嵌插件/webview 联动一致）；聊天流式 chunk 与高频日志更新必须通过 `requestAnimationFrame` 或时间窗批量节流合帧，严禁每来 1 个字节就触发全列表 DOM 重排卡死渲染线程。
5. **真实 `ELECTRON_RUN_AS_NODE=1` 必测**：Node 22 单测绿绝不代表能在 Electron 里启动，发布前必须用目标版本真实桌面二进制实跑 stdin 握手与健康校验。

## 执行清单

1. 检查插件源码 0 处顶层静态 `import ... from 'node:sqlite'`，且 JSON 降级存储实现与 SQLite 语义完全一致并有单测
2. 检查前端接口请求全部采用相对 `API_BASE`，适配单端口反向代理前缀与双模（local/remote）切换
3. 用真实目标 Electron 二进制（`ELECTRON_RUN_AS_NODE=1`）拉起已部署插件，验证 `stdin` `bf:host:init` 接收
4. 带随机 `X-BF-Challenge` 请求 `/api/health`，验证返回的 `HMAC-SHA256(nonce, challenge + "|" + pluginId)` 签名完全匹配
5. 验证整页缩放（快捷键/重置/重启持久化）与高频流式输出下渲染帧率稳定、无主线程假死

## AI 做不到的

桌面端首次安装插件或插件内容哈希变更后弹出的「插件信任放行」安全确认，必须由用户本人在桌面窗口中亲自点击确认，严禁任何脚本篡改信任哈希绕过。

## 做法

### 一、真实 Electron 宿主握手实测流程（零替身验证）

```bash
# 1. 以目标 Electron 真实内置 Node 20 运行时拉起插件（绝对不用系统 Node 22 冒充）
ELECTRON_RUN_AS_NODE=1 "<electron_bin>" "<deployed_plugin_entry.mjs>" --port 0

# 2. 向子进程 stdin 写入一行 bf:host:init JSON（含 nonce、hostSecret、projId、projRoot）
# 3. 捕获监听端口后，发 GET /api/health 带自定义头 X-BF-Challenge: <rand_hex>
# 4. 校验响应体 proof === HMAC-SHA256(nonce, "<rand_hex>|<pluginId>") 且 status 200
```

### 二、Electron 常见四类隐蔽坑位速查表

| 坑位 | 表面现象 | 根因 | 根治措施 |
| --- | --- | --- | --- |
| 运行时版本差 | 系统 Node 22 单测全绿，装进桌面端秒崩 | Electron 33 内置 Node 20.18 缺 `node:sqlite` | 动态 import + 等价原子 JSON 降级 + 真实 `ELECTRON_RUN_AS_NODE=1` 冒烟 |
| 健康握手被拒 | 宿主日志报 plugin spoof / health timeout | 请求头写错或漏听 `stdin` 下发的 `nonce` | 统一读 `X-BF-Challenge` + 监听 `bf:host:init` 计算 HMAC proof |
| 代理路径 404 | 独立开插件正常，嵌进统一聚合代理全 404 | 前端写死 `fetch('/api/...')` 丢了前缀 | 全站改用 `new URL('.', window.location.href)` 相对 `API_BASE` |
| 流式卡顿与缩放失调 | 长输出窗口掉帧；Ctrl+加号只放大外框不放大插件 | 未节流 DOM 更新；未同步 `webFrame/webContents` zoomFactor | rAF/50ms 批刷流式状态；统一壳层整页缩放并持久化 |

## 做到什么算好

- 所有托管插件在真实目标版本 Electron（Node 20）下 100% 通过 `bf:host:init` + `X-BF-Challenge` HMAC 握手，SQLite 与 JSON 降级两套路径单测与实跑全绿。
- 插件在本地直连模式与聚合反向代理模式下均 0 个 404、0 个 CSP 报错。
- 整页缩放与高频流式输出实测流畅无卡顿、无内存持续爬升。

## 为什么成立

某多端 C11+Electron 项目实战中，曾因系统 Node 22 单测全绿便上线桌面端，结果四款插件因缺 `node:sqlite`、请求头不匹配、未听 stdin nonce 与代理绝对路径 404 全部翻车。把 Electron 运行时实测与双模规范固化成术卡后，同类故障彻底归零。

## 什么现象说明它可能错了

- 未来 Electron 主线升级到内置 Node 22+ 且全平台稳定提供 `node:sqlite` 后，应按「为道日损」评审是否淘汰 JSON 降级分支，避免长期维护双份存储代码。

## 来源与继承

- 挂在 `fa-code-verify` 之下。
- 充实重建自原 `shu-code-electron-runtime` v1，融合双模宿主、整页缩放持久化与流式渲染节流规范。
