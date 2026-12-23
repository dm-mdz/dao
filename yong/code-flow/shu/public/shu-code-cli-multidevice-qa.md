---
id: shu-code-cli-multidevice-qa
layer: 术
mode: 固定
title: Agent-First CLI 验收、多形态真机编排与远控/CUA 防肉鸡安全术
parent: [fa-code-verify]
uses: [qi-code-testcases, qi-code-build-gates, shu-code-security-audit-playbook]
roles: [测试, 串联集成]
use_when: 跨端软件执行双入口验收（入口 1 Agent-First CLI 自动化 + 入口 2 注入与多形态多系统真机实测）、评估 CLI 自动化准入，或上线桌面远控/CUA 安装包前
not_when: 纯内部数学算法库且不对外提供 CLI、不涉及多端界面真机、也不含远控/屏幕操控能力时
problem_types: ["CLI日志混入stdout或色彩码破坏JSON解析", "CLI把空结果与执行错误混同退出码致静默吞错", "未做preflight硬依赖可选工具崩溃", "拿第一关注入冒充真机用户验收", "跨六大系统三形态顺序混乱漏测平板宽屏或鸿蒙桥接", "远控或CUA默认连公网遥测上传截图成肉鸡隐患"]
preconditions:
  - 已锁死唯一接口定义（如 rpc_api.json）并生成 CLI 与 UI 调用代码
  - 已备齐本分期全量细粒度测试用例（分 CLI、注入冒烟、多真机三表）与正式签名安装包
  - 目标测试真机清单与网络出站抓包/监控核查工具已就绪
lifecycle: 在用
version: 4
derived_from: 继承自 fa-code-verify；融合 clig.dev、agent-first-clis 6 项准入与多真机零公网实战；v3（DAO-078，承接 G1216-054054）补齐 Windows PowerShell→SSH 114KB 死锁与 NTFS 0x400/SMB 防卡死护栏；v4（DAO-122）升级同层多物理机按设备分片并发与跨机互联集中快跑
---
# shu-code-cli-multidevice-qa Agent-First CLI、多真机与 CUA 防肉鸡术

## 原则

1. **入口 1 严守 Agent-First CLI 六准入 + 同源 `rpc_api.json`**：CLI 与 UI 消费同一份接口定义，并作为第一验收入口在无 `DISPLAY` 服务器全量跑通。任何默认依赖或交付的 CLI 必满足 6 项准入：
   - **① 非交互**：无 TTY、无交互提示、禁用 pager（如 `--no-pager`）即可走完；
   - **② 可解析且去装饰**：`--json`（或稳定 porcelain）独占 `stdout`，日志/告警全走 `stderr`，可禁用色彩与进度条（`--no-color`）；
   - **③ 显式区分成功 / 空结果 / 执行错误退出码**：严禁把工具执行失败伪装为空结果（如 `rg` 0=命中 / 1=无命中 / 2=错误；业务 CLI 用 `0`=成功、`2`=参数错、`3`=网络错、`4`=鉴权错、`5`=业务失败）；
   - **④ 确定性输出**：同输入输出稳定字段与排序；
   - **⑤ 写前安全探活**：提供只读/dry-run/幂等探测，变更前先只读探活且不越权自动写；
   - **⑥ 可选工具 `preflight + portable fallback`**：凡非必装增强工具先 `command -v <tool> && <tool> --version` 探活，缺失时无缝回退至标准可移植命令，绝不为了美化输出乱加依赖。
2. **入口 2 严守两关界线：注入冒烟绝不冒充真机**：第一关（注入/组件冒烟 + 全平台打包防漏打）拦掉 90% 字段、空态与打包坑，报告必醒目标注「仅第一关，非真机终验」；第二关必须在真实物理设备上安装正式包跑真实交互、系统权限弹窗与 4 表细粒度用例。
3. **三形态 × 六大 OS 依存推进 + 同层按物理设备并发分片**：按「**① 计算节点电脑与无界面服务器（Windows / macOS / Linux）→ ② 手机端（Android / iOS / 鸿蒙 HarmonyOS，必测鸿蒙 ArkTS 原生桥接）→ ③ 平板端（宽屏分栏与横竖屏切换）**」先稳底座再验控制端；**同层多台物理真机按物理设备切分验收切片（1 机 1 路并发推进本机全用例），跨机双端互联场景单列集中快跑；单波按需临时独占，波次结束立即释放，严禁永久锁死一机一岗**（互斥正本见 `fa-code-wbs-concurrency`）。
4. **远控与 CUA 组件执行「防肉鸡」零公网安全底线**：打包验收前硬性关闭全部遥测、崩溃上报、自动更新探针与第三方截图上传，并通过运行时网络出站断言确认 **0 条未授权公网连接**（系统化安全审计与供应链扫描联动 `shu-code-security-audit-playbook`）。
5. **Windows 跨机 SSH 与文件系统防卡死护栏**：经 Windows PowerShell 调远程 `ssh` 严禁裸引号多层拼接或经 OpenSSH stdin 一次灌入超 `114KB` 载荷（易触发管道死锁，须改 base64 编码、`scp` 或落盘临时脚本执行）；在 Windows 执行目录递归扫描或清理时，必须显式跳过 NTFS `ReparsePoint`（属性 `0x400`）与 SMB 网络映射盘，防止符号链接环或离线网络盘导致进程无限挂起。

## 执行清单

1. 核对 CLI 与 UI 同源于唯一 `rpc_api.json`，逐项验收 Agent-First CLI 6 准入（非交互、`--json` 纯净 `stdout` + 禁色彩/pager、空结果 vs 错误退出码区分、稳定排序、只读探活、可选工具 preflight+fallback）
2. 在本机与无 `DISPLAY` 服务器跑完入口 1 全量 CLI 回归（Windows 跨机 SSH 守 base64/scp/临时脚本防 `114KB` 死锁，遍历显式跳过 NTFS `0x400` 与 SMB 盘），留存命令与退出码证据
3. 执行入口 2 第一关（注入冒烟）与全平台打包二进制清单校验（防漏打、防夹带未知外联程序）
4. 执行远控/CUA 防肉鸡四步核查：静态禁遥测配置 → 二进制清单核对 → 运行时 0 未授权公网出站断言 → 本地一键急停与子进程清理
5. 按「计算节点 → 手机端（含鸿蒙 ArkTS 桥接）→ 平板宽屏」逐台执行入口 2 第二关真机实测并留证
6. 锁屏或人工权限步骤按用户最小路径准备就绪请用户操作，未实测项如实标 `BLOCKED` 缺口

## AI 做不到的

物理真机解锁与生物认证、首次系统级录屏/辅助功能/隐私弹窗放行、物理拔网线或切蜂窝弱网、以及平板宽屏与手机触控手感终签，须由用户配合或亲自验收。

## 做法

### 一、入口 1：Agent-First CLI 校验与 Preflight 速查表

| 校验项 | 硬性标准 | 自动化校验示例 |
| --- | --- | --- |
| 同源与无头 | 与 UI 共用 `rpc_api.json`；无 `DISPLAY` 100% 跑通 | `env -u DISPLAY app-cli status --json \| jq -e '.ok == true'` |
| 去装饰与分流 | `stdout` 纯净 JSON/porcelain，日志进 `stderr`，禁色彩与 pager | `git --no-pager status --porcelain=v1`；检查 0 ANSI 转义码 |
| 区分空结果与错 | 区分 0 成功 / 空结果 / 非 0 工具执行错（永不把错吞成空） | 非法参数/断连/越权/空查分别断言 `$?` |
| Preflight 回退 | 可选 CLI 先探活与版本，缺则回退可移植命令 | `command -v rg >/dev/null && rg --version >/dev/null \|\| grep -rn ...` |
| Win SSH 防死锁 | PowerShell→SSH 禁裸引号拼接与 stdin `> 114KB` 直灌 | 大载荷先 `scp` 或 base64 落远程临时脚本再执行，加 `</dev/null` |
| NTFS/SMB 防挂 | Windows 递归遍历显式跳过 NTFS `0x400` 与 SMB 网络盘 | 过滤 `ReparsePoint (0x400)` 与 `DriveType=Network`，禁盲扫离线映射盘 |

### 二、入口 2：「三形态 × 六大 OS」顺序与 CUA 防肉鸡要点

| 阶段/顺序 | 目标形态与 OS | 必验核心点 | 留证要求 |
| --- | --- | --- | --- |
| 第一关（前置） | 无头/注入环境 | 渲染、绑定、双主题、0 Console Error、打包防漏打 | 注入报告（标「非真机终验」） |
| 第二关 · 1 站 | 计算节点（Win/macOS/Linux） | 安装卸载、无界面守护、集群发现与路由 | 安装包 SHA-256 + 运行日志 |
| 第二关 · 2 站 | 手机端（Android/iOS/鸿蒙） | 3 连杀冷启连回、**鸿蒙 ArkTS 原生桥接** | 实机截图 + 冷启耗时 + 桥接记录 |
| 第二关 · 3 站 | 平板端（iPadOS/Android/鸿蒙） | 宽屏分栏控制平面、多面板同步、横竖屏无裁切 | 宽屏实机截图 + 旋转日志 |

- **同层按物理设备并发分片正反例**：
  - **正例**：同层 3 台物理真机（如 Win/macOS/Linux 或 3 部手机）按设备分 3 路切片各自并发跑完本机全用例，再集中快跑 1 轮跨机互联用例，波次结束立即释放设备池。
  - **反例（禁）**：多台可用物理机硬排单路串行空等，或把某台真机永久绑定锁死给单一岗位导致其他验收波次阻塞。
- **CUA 防肉鸡四步**：① 静态确认遥测/上报/外链探针默认强关；② 核对产物二进制与动态库防夹带；③ 受控网络抓包断言非授权公网 TCP/UDP/DNS `= 0`；④ 实测一键急停毫秒级撤权且 0 残余进程与监听端口（深度安全审计见 `shu-code-security-audit-playbook`）。

## 做到什么算好

- CLI 满足 Agent-First 6 准入，在无界面 Linux 服务器 100% 自动化回归，0 把执行错吞成空结果。
- 第一关拦掉绝大多数页面与打包坑，第二关按三形态六系统真机一次清零；远控/CUA 交出 0 非授权公网连接实测证据。

## 为什么成立

缺少 Agent-First 退出码与分流纪律的 CLI 无法稳定接入自动化管道；拿注入冒充真机必在真权限与宽屏桥接翻车；远控/CUA 只要漏一条外联遥测即成高危事故。双入口分级加零公网硬断言一次性守住自动化、跨端与隐私安全。

## 什么现象说明它可能错了

- 自动化脚本解析 CLI 频繁被色彩码、交互提示或把工具报错当“0 命中”坑害：违背 Agent-First 6 准入，立即整改退出码与 `--json`/`--no-color`。
- 真机总表勾 PASS 却只有模拟器或第一关截图：属严重造假，作废重测。

## 来源与继承

- 挂 `fa-code-verify` 下，联动 `qi-code-testcases`、`qi-code-build-gates`、`shu-code-security-audit-playbook`。
- v2（Wave C）：补齐 `addyosmani/agent-skills` `agent-first-clis.md` 6 项准入并收拢深度安全至 `shu-code-security-audit-playbook`；v3（DAO-078）：承接 `G1216-054054` 补齐 Windows PowerShell→SSH `114KB` 管道死锁与 NTFS `0x400`/SMB 防挂护栏；v4（DAO-122）：补同层按物理设备分片并发、跨机互联集中快跑与波完即释防永锁。
