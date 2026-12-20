---
id: shu-code-agent-sandbox
layer: 术
title: Agent / MCP 子进程隔离、防路径穿越、同源/CSP 与凭证零落盘术
parent: [fa-code-redteam]
uses: [qi-ti-dao-engine]
roles: [核心, 前端壳, 质检]
use_when: 实现或审计插件反向代理、静态文件服务、本地进程/工具拉起接口、MCP 接入或凭证/OAuth 鉴权边界时
not_when: 纯静态前端样式排版调整且不涉及代理、文件读写、子进程或鉴权
problem_types: ["本地代理无条件注入Token引发CSRF", "startsWith判路径被兄弟目录前缀穿越", "无Origin校验接口被跨站POST拉起本机进程", "子进程孤儿残留或keep-alive阻塞退出", "凭证落盘或违规反代第三方OAuth"]
preconditions:
  - 接口涉及本地代理转发、静态文件读取、子进程拉起或敏感 Token 传递
  - 已明确允许访问的精确同源 Origin 列表与受控根目录边界
  - 具备跨源请求、路径穿越与进程退出回收的自动化测试手段
lifecycle: 在用
version: 1
derived_from: 多端桌面/移动研发项目深研冷盲安全审计；原 shu-code-agent-sandbox 充实重建
---
# shu-code-agent-sandbox Agent / MCP 子进程隔离、防路径穿越、同源/CSP 与凭证零落盘术

## 原则

1. **代理鉴权绑定会话与精确同源，严禁无条件注 Token**：本地反向代理（如插件内嵌代理）绝不可对任意 `127.0.0.1` 请求自动注入真实后端 Token；必须同时校验精确同源 `Origin`、`Sec-Fetch-Site` 与每启动随机代理令牌，并剥离上游宽泛 `Access-Control-Allow-Origin: *`，防范本地浏览器 CSRF 窃权。
2. **写操作与本机拉起接口双防线**：任何签发高权限会话票据或拉起本机子进程（如 `dao serve`、托管插件）的接口，必须强制同源校验 + 非简单请求防护 + 在线/冷却去重，绝不暴露无鉴权 `POST` 拉起口子。
3. **路径防穿越只认 `path.relative` + `realpath`**：严禁仅用 `resolved.startsWith(baseDir)` 判断路径归属（兄弟目录如 `baseDir_evil` 可直接前缀绕过！）；必须先规范化路径，再校验 `path.relative(baseDir, target)` 不以 `..` 开头且 `path.isAbsolute(rel)` 为假，同时拦截符号链接跳出基目录。
4. **凭证零落盘与防 OAuth 反代红线**：Token、口令、私钥仅走 `stdin` 内存传递、系统密钥库或进程内 `sessionStorage` 代理托管，严禁写入配置文件、命令行参数、日志或提交记录；严禁搭建第三方账号 OAuth 反代、伪造插件信任哈希或绕过认证/人机门禁。
5. **优雅关闭先杀进程树、再断 keep-alive 设硬超时**：服务退出时必须先清理托管子进程树（Windows 用 `taskkill /PID <pid> /T /F`，Unix 向进程组发 `SIGTERM` 后兜底 `SIGKILL`），调用 HTTP `server.closeAllConnections()` 防止 keep-alive 连接阻塞退出，并设 2–3 秒硬超时兜底确保零孤儿进程残留。

## 执行清单

1. 逐一检查所有本地代理、票据签发与进程拉起接口，确认强制校验精确 `Origin`、`Sec-Fetch-Site` 与随机令牌，且剥离宽泛 `ACAO`
2. 全局扫描静态文件读取与上传下载逻辑，确认全部使用 `path.relative`（非 `startsWith`）且拦截符号链接越界
3. 核对前端页面与代理响应头启用严格 CSP（禁内联脚本与 `eval`），确认无凭证写入文件、日志或 CLI 参数
4. 核对不存在任何伪造信任哈希、绕过安全门禁或违规反代第三方 OAuth 的实现
5. 核对服务关闭路径包含跨平台子进程树清理、`closeAllConnections()` 与 2 秒硬退出兜底，并补齐自动化单测

## AI 做不到的

开放跨局域网外部访问权限、放宽同源白名单策略、或决定第三方认证集成的合规授权模式，必须经用户明确批准。

## 做法

### 一、高危漏洞模式与标准安全写法对照表

| 安全域 | 脆弱写法（严禁出现） | 强制安全写法 | 对应回归单测断言 |
| --- | --- | --- | --- |
| 路径防穿越 | `fullPath.startsWith(baseDir)` | `const rel = path.relative(baseReal, targetReal); if (rel.startsWith('..') \|\| path.isAbsolute(rel)) return 403;` | 访问 `../<baseDir>_sibling/secret` 返回 `403` |
| 本地代理 CSRF | 收到 `/api/*` 直接加 `Authorization: Bearer <HOST_TOKEN>` | 校验精确同源 `Origin` + `Sec-Fetch-Site: same-origin` + 随机代理令牌；删上游 `ACAO: *` | 带第三方 `Origin: https://evil.example` 请求返回 `403` |
| 进程拉起保护 | 无校验 `POST /api/start-tool` 直接 `spawn` | 同源强校验 + 单实例在途锁 + 冷却去重，不把密钥拼进 `args` | 跨源 `POST` 返回 `403`，并发请求只起 1 进程 |
| 服务退出回收 | 只调 `server.close()` 等自然退出 | 先杀子进程树（Win `taskkill /T /F` / Unix 进程组），再 `server.closeAllConnections()` + 2s 硬超时 | 关闭后 2s 内退出码 0 且进程表 0 孤儿残留 |

### 二、真实审计案例回顾

- 一次深研冷盲安全审计集中抓出 4 个高危实害：`daoProxyServer` 对任意 localhost 请求无条件注入真实 Token、`dao-bot` 拉起接口缺 CSRF 校验、`serveFileSafe` 用 `startsWith` 可被兄弟目录前缀穿越、HTTP keep-alive 导致退出挂死遗留孤儿进程；全部按上表固化修复并写进自动化单测。

## 做到什么算好

- 跨源伪造请求 100% 返回 `403`；兄弟目录与符号链接穿越 100% 返回 `403`。
- 进程关闭后 2 秒内宿主零孤儿进程、零残留监听端口。
- 静态扫描与红队审计确认 0 处明文凭证落盘、0 处违规绕过门禁或 OAuth 反代。

## 为什么成立

开发机上的 `127.0.0.1` 服务只要对浏览器开放，就会暴露在任意网页的跨站请求攻击面下；而一旦本地服务持有拉起进程、读写文件和代理高权限 Token 的能力，一个小小的 CSRF 或 `startsWith` 前缀漏洞就等价于本机远程代码执行。

## 什么现象说明它可能错了

- 合法的同源内嵌页签或 CLI 票据兑换被同源校验误杀：核对 `Origin` 精确白名单（区分 `127.0.0.1` 与 `localhost`、带上精确端口）及单次票据兑换流程，用自动化单测覆盖合法路径与攻击路径。

## 来源与继承

- 挂在 `fa-code-redteam` 之下，引用体层 `qi-ti-dao-engine`。
- 充实重建自原 `shu-code-agent-sandbox` v1，融合多端桌面/移动研发项目深研冷盲安全审计全部加固成果。
