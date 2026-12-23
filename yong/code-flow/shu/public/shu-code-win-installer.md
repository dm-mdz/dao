---
id: shu-code-win-installer
layer: 术
title: Win11 洁净安装包（默认不勾快捷方式）、无黑窗与进程脱离拉起术
parent: [fa-code-release-clean]
uses: []
roles: [发布, 核心]
use_when: 制作 Windows 10/11 安装包（NSIS / Inno Setup）、编写子进程无黑窗拉起、部署重启桌面应用或自动化截屏核验时
not_when: macOS / Linux / 移动端构建与部署
problem_types: ["安装包默认勾选桌面快捷方式强塞图标", "后台子进程闪出cmd黑窗", "命令行Start-Process拉起GUI被JobObject误杀", "explorer拉起落入后台不可见", "同进程execFileSync截屏锁死本地HTTP服务", "PowerShell默认UTF8带BOM写JSON致解析崩"]
preconditions:
  - 目标运行与构建平台为 Windows 10/11
  - 具备安装包脚本（如 build-res/installer.nsi）与真实交互式桌面会话
  - 具备正式产品 .ico 图标文件（多尺寸嵌入）
lifecycle: 在用
version: 2
derived_from: 多端桌面/移动研发项目 Win11 安装包规范、无黑窗审计（DM-GAP-211-01）及桌面部署排障实战；v2（DAO-113）新增 Windows JSON/发布清单禁 UTF-8 BOM 读写双保险
---
# shu-code-win-installer Win11 洁净安装包、无黑窗与进程脱离拉起术

## 原则

1. **安装包默认不勾桌面快捷方式（用户主权）**：工业级 Windows 安装包必须让桌面快捷方式默认处于**未勾选**状态——NSIS 用 `Section /o "创建桌面快捷方式"`，Inno Setup 用 `Flags: unchecked`；安装完成页提供可选「立即启动」，嵌入多尺寸真实 `.ico` 产品图标，绝不私自强塞桌面图标或捆绑项。
2. **GUI 与全部托管子进程零黑窗**：桌面主程序使用 Windows GUI 子系统编译；所有后台拉起的原生子进程（C11/libuv、Node `child_process`、Go 侧车）在 Windows 下必须显式传递 `CREATE_NO_WINDOW`（`0x08000000`）/ `UV_PROCESS_WINDOWS_HIDE_CONSOLE` / `windowsHide: true`，彻底杜绝运行时一闪而过的 cmd 黑框。
3. **GUI 应用拉起必须脱离终端 Job Object**：从自动化 shell、CI Agent 或 PowerShell 直接 `Start-Process` 启动桌面 GUI 应用时，常因绑定父终端 Job Object 在命令结束瞬间被系统强杀，或经 `explorer.exe` 落入后台不可见态；必须通过真实交互式桌面会话（或脱离 Job Object 的受控拉起方式）启动，并在 3 秒后截屏核实前台主窗口与任务栏图标可见。
4. **同进程 HTTP + 截屏严禁 `execFileSync` 死锁**：Node 脚本同时提供本地 HTTP 服务并调用无头 Edge/Chrome 截图访问自身端口时，**严禁**使用同步 `execFileSync` 阻塞单线程事件循环导致死锁，必须使用异步 `execFile` + `finally` 清理临时目录。
5. **`.ps1` 与 `.json` 双向编码纪律（`DAO-113`）**：所有 Windows PowerShell `.ps1` 源码仍统一保存为 **UTF-8 with BOM**，正文严禁使用中文弯引号（改用「」或 ASCII 引号），防止 PowerShell 5.1 解析乱码或语法报错；**Windows `.json` / 发布清单禁 UTF-8 BOM 双保险**：① **写端**：PowerShell 5.1 写 `.json`/发布清单/配置文件严禁默认 `-Encoding UTF8`，强制 `[System.IO.File]::WriteAllText($p, $json, [System.Text.UTF8Encoding]::new($false))`（无 BOM）；② **读端**：Node/V8/C11 JSON 解析入口读取前显式剥离前导 `\uFEFF`（`0xEF 0xBB 0xBF`）并配带 BOM 回归单测；③ **豁免**：纯二进制文件与明确要求带 BOM 的旧版 CSV/Excel 导出文件不适用。

## 执行清单

1. 检查安装脚本（`installer.nsi` / `.iss`）确认桌面快捷方式默认未勾选（`Section /o` / `unchecked`）且嵌入真实 `.ico` 图标
2. 检查全部 Windows 子进程拉起代码（C11/Node/侧车）均设置 `CREATE_NO_WINDOW` / `UV_PROCESS_WINDOWS_HIDE_CONSOLE` / `windowsHide: true`
3. 构建正式安装包并在隔离环境走一遍安装向导，核对界面选项与零黑窗行为
4. 重启部署桌面应用后通过真实交互式桌面会话拉起，3 秒后截屏确认主窗口前台可见、任务栏图标亮起且核心常驻健康
5. 检查自动化截图与验证脚本均使用异步 `execFile` 并在 `finally` 回收子进程与临时目录
6. 检查发布与配置写入脚本对 `.json`/发布清单强制无 BOM 写入，且解析读入口剥离前导 `\uFEFF` 并附带 BOM 回归单测

## AI 做不到的

接管用户正在操作的 Windows 桌面焦点与鼠标键盘、点击 UAC 管理员提权弹窗、以及购买/续期 Windows 代码签名证书，必须由用户本人确认或操作。

## 做法

### 一、Windows 打包与拉起四大硬标准速查表

| 维度 | 错误做法（已踩真实坑） | 强制正确做法 | 验收判据 |
| --- | --- | --- | --- |
| 桌面快捷方式 | NSIS `Section` 默认勾选强制塞桌面 | NSIS `Section /o`；Inno `Flags: unchecked` | 安装向导截图清晰可见默认未勾选 |
| 后台无黑窗 | 仅设 `SW_HIDE` 漏设 `CREATE_NO_WINDOW` / `UV_PROCESS_WINDOWS_HIDE_CONSOLE` | 全栈统一加 `CREATE_NO_WINDOW` + `windowsHide: true`（底座缺口走 `DM-GAP-211-01`） | 启动主程序及全部插件/侧车全程 0 黑框闪现 |
| 脱离 Job Object | 在短命 shell 里直接启动 GUI 随命令退出被杀 | 经交互桌面会话拉起并脱离父进程树，拉起后等待 3s 检查进程与窗口句柄 | 终端退出 10s 后主程序仍存活且截屏前台可见 |
| 同进程无头截图 | `http.createServer()` 同进程调 `execFileSync('msedge', ...)` 死锁 | 使用 `util.promisify(execFile)` 异步调用 + 超时控制 + `finally` 清理 | 截图 100% 在超时内返回且无残留 `msedge` 进程 |
| JSON/清单无 BOM | PS 5.1 用默认 `-Encoding UTF8` 带 BOM 写回 `release-manifest.json` 致 `JSON.parse` 崩 | 写端强制 `[System.IO.File]::WriteAllText($p, $json, [System.Text.UTF8Encoding]::new($false))` + 读端剥前导 `\uFEFF` 并配带 BOM 回归单测 | 首字节非 `EF BB BF` 且带 BOM 输入回归单测绿 |

- **反例（禁）**：发布脚本在 PowerShell 5.1 中用 `Set-Content -Encoding UTF8` 回写 `release-manifest.json`，静默写入 `0xEF 0xBB 0xBF`，正式版启动 `JSON.parse` 直接抛错离线。
- **正例**：发布脚本改用 `WriteAllText(..., UTF8Encoding($false))` 输出无 BOM JSON，读入口先剥前导 `\uFEFF` 并固化带 BOM 回归单测，读写双端闭环。

### 二、构建命令参考

```bash
# 在 Windows 宿主机仓库根目录执行（经 stage 校验 Release 二进制后打 NSIS 安装包）
pnpm run fe:pack:win
```

## 做到什么算好

- 安装包向导截图确认默认不勾桌面快捷方式、真实产品图标完整；安装启动全程无一闪而过的 cmd 黑窗。
- 实机重启后，命令结束 10 秒以上主窗口与任务栏图标依然可见且核心健康接口返回 200。
- 自动化验证脚本零死锁、零残留临时目录与孤儿进程。

## 为什么成立

某多端 C11+Electron 项目 Win11 实战连续踩中五个典型 Windows 特有陷阱：NSIS 默认勾快捷方式、`libdm` `child.c` 缺 `UV_PROCESS_WINDOWS_HIDE_CONSOLE` 闪黑窗、命令行拉起 GUI 被 Job Object 回收、`explorer.exe` 拉起不见窗口、以及 `execFileSync` 锁死同进程本地 HTTP 截屏服务。一次固化进术卡后，全部可机械规避。

## 什么现象说明它可能错了

- 纯后台无界面的守护进程或 CLI 工具被机械套用「必须截屏看到前台窗口」：应只对桌面 GUI 主应用执行前台窗口核验，后台服务核验健康端口与进程存活即可。

## 来源与继承

- 挂在 `fa-code-release-clean` 之下。
- 充实重建自原 `shu-code-win-installer` v1，融合无黑窗审计（`DM-GAP-211-01`）、NSIS/Inno 洁净条款与 `.ps1` UTF-8 BOM 规范。
