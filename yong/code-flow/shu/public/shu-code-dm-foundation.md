---
id: shu-code-dm-foundation
layer: 术
title: DM C11 跨平台底座研发、消费与 libuv/SQLite 安全术
parent: [fa-code-design-review]
uses: [qi-code-build-gates]
roles: [核心, 架构]
use_when: 在 DM 底座仓库研发公共原语，或在下游 C11 项目（多端桌面/嵌入式业务仓库）中消费 DM 静态库、处理 libuv 句柄与 SQLite 并发时
not_when: 纯 Svelte 前端或 Node/Electron 胶水脚本修改（不涉及 C11 与 libdm）
problem_types: ["公共头泄露uv.h或OS原生头", "C++20下in/out宏污染std::ios", "uv_close前释放句柄导致UAF", "跨线程碰libuv循环或SQLite锁库", "下游私改libdm与上游VENDOR.txt脱节"]
preconditions:
  - 目标仓库为 DM 底座或其下游消费仓（含 public/core/libdm/ 与 VENDOR.txt）
  - 具备 Python 3 + GNU make / CMake + C11 工具链（及 WSL2/Linux ASan/UBSan 环境）
  - 明确受控目录边界与底座缺口评审机制（DM-GAP-*）
lifecycle: 在用
version: 4
derived_from: DM v2.1.0 底座规范与 DM-GAP-211 实战；v3（DAO-145）；v4（DAO-147/S1228-184942）立业务仓自建公共接口主动向底座组提排查单制度
---
# shu-code-dm-foundation DM C11 跨平台底座研发、消费与 libuv/SQLite 安全术

## 原则

1. **8 库无环静态链接，严禁 `--start-group`**：DM 底座由 8 个单向无环静态库构成（`libdm_core`、`libdm_json`、`libdm_db`、`libdm_child`、`libdm_net`、`libdm_secret`、`libdm_httpc`、`libdm_crypto`），其中 `libdm_crypto.a` 零 `libdm_core`/`libuv` 依赖；单遍静态链接必须无循环依赖。
2. **零 `<uv.h>` / 13 类 OS 原生头泄露 + C++20 头文件卫生**：`public/core/libdm/include/` 下 100% 禁止出现 `<uv.h>`、`uv_*`/`UV_*`、`uv_adapter.h`、`dm_internal.h` 及 13 类 OS 原生头（如 `<windows.h>`、`<pthread.h>`、`<unistd.h>` 等）；公共头参数方向宏一律使用 `dm_in` / `dm_out` / `dm_io`（杜绝污染 C++20 `std::ios::in`/`out`），通用宏带 `#ifndef` 保护，所有公共函数参数 `<= 5`。
3. **主循环免锁与 `DM_LANE_DB` 线程亲和**：主事件循环上的业务状态保持单线程免锁，所有阻塞型 SQLite 持久化操作必须严格在初始化或 `DM_LANE_DB` 泳道执行（遵循 `before` 仅校验 → `work(DM_LANE_DB)` 落盘 → `after` 成功才改内存缓存）；`uv_handle_t` 必须等 `uv_close` 回调触发后才可 `free`，跨线程唤醒一律经 `dm_async_st` / `uv_async_send`。
4. **18 项静态门禁 + `DM_MEM_DEBUG` 零容忍**：底座及核心变更必须跑通 `python3 build.py check`（18 项静态门禁 + 门禁自测）、`python3 build.py test dmlib mem`（全量 `DM_MEM_DEBUG` 护栏零泄漏）以及高危内存/并发路径的 ASan/UBSan。
5. **下游 `VENDOR.txt` SHA-256 锁、缺口回流与自建公共接口主动报审（`S1228-184942`）**：下游业务仓对 `public/core/libdm/` 以 `VENDOR.txt` 记录上游版本号与 SHA-256 校验锁；遇能力缺口严禁在业务层私写 `#ifdef _WIN32` 造轮子或未经审批私改本地副本，必须提 `DM-GAP-*` 缺口走四步评审合入上游 DM 再同步回下游。**当业务仓自行编写了新的跨平台/公共原语或共享 API 时，必须主动向底座组（如 DM）提交排查单，评审接口设计合理性并裁定是否应上浮沉淀进共享底座。**
6. **C11 公共边界卫生与安全编码确定性红线（全 C/C++ 仓适用）**：
   - **公共边界四守则**：① 只读入参指针一律标 `const`；② 缓冲区接口强制显式 `(ptr, len)` 长度对（禁裸指针假设 `\0`）；③ **严禁在 `.c` 文件写顶层函数 `extern` 声明绕过 `.h` 破坏模块封装**；④ 公共 API 非法入参一律返分层错误码，**严禁 `ASSERT` 崩进程**（内部不可达不变量断言仅限私有路径）。
   - **安全编码基线**：① 严禁新增 `gets`/`strcpy`/`sprintf`/`strcat`（改用带上限 `snprintf`/`memcpy` + 长度校验）；② `malloc`/`calloc` 计算 `count * elem_size` 前必做 `size_t` 乘法溢出前检（`count > SIZE_MAX / elem_size`）；③ 口令/密钥/令牌缓冲区释放或返回前必须显式防优化擦零；④ 新增 C/C++ diff 纳入确定性静态扫描拦截（存量棘轮不炸旧码）。

## 执行清单

1. 核对新增或修改的公共头与 C11 边界：零 `<uv.h>`/OS 头泄露、`dm_in/dm_out/dm_io`、参数 ≤ 5、`const` + `(ptr, len)`、0 `.c` `extern`、0 公共 `ASSERT`、0 `gets/strcpy/sprintf/strcat`、溢出前检与敏感擦零
2. 核对所有写库 RPC 均遵循 `before 校验 → work(DM_LANE_DB) 落盘 → after 更新缓存`，SQLite 启 WAL + `busy_timeout` 且所有错误分支均 `finalize`
3. 核对全部异步句柄释放点均在关闭回调（`close_cb`）内，零跨线程裸碰事件循环
4. 运行 `python3 build.py check`（18 项全绿）与 `python3 build.py test dmlib mem`（内存零泄漏）
5. 高危指针与多线程并发改动在 Linux/WSL2 下加跑 ASan/UBSan 复核
6. 下游遇底座缺口按 `DM-GAP-*` 上报审批，合入上游 DM 后更新下游 `VENDOR.txt` 校验锁

## AI 做不到的

决定是否新增 DM 公开 API、调整 8 库静态链接拓扑或放宽下游临时修改审批，必须经架构师/用户审批拍板；跨仓同步上游 DM 版本号与发布标签需用户确认。

## 做法

### 一、DM 8 库分层与依赖约束表

| 静态库 / CMake 目标 | 核心职责 | 关键依赖与隔离红线 |
| --- | --- | --- |
| `libdm_core.a` (`dm::core`) | 微内核、`<dm/thread.h>`、`<dm/loop.h>`、`<dm/os.h>`、`<dm/fs.h>`、日志、内存审计 | 屏蔽 `<uv.h>` 于内部 `uv_adapter.h`，绝不外露 |
| `libdm_json.a` (`dm::json`) | JSON 封装（内置 `yyjson` 0.13.0，含敏感擦零分配器） | 敏感字段使用擦零分配器，用后归零 |
| `libdm_db.a` (`dm::db`) | SQLite 3.54.1 持久化与每线程句柄回收 | 强约束在 init 或 `DM_LANE_DB` 工作泳道运行 |
| `libdm_child.a` (`dm::child`) | 托管子进程 + Unix PTY / Windows ConPTY + 同步 PIPE 捕获 | 统一线程安全入口；Windows 隐藏控制台防黑窗（`DM-GAP-211-01`） |
| `libdm_net.a` (`dm::net`) | 纯 C `<dm/sock.h>` TCP/UDP/DNS + 本地控制面 WS/HTTP/SSE/RawStream/RPC | 内置 `llhttp` 9.4.4；支持 `DM_IFACE_SENSITIVE` |
| `libdm_secret.a` (`dm::secret`) | 系统密钥库（macOS Keychain / Windows Credential Manager / Mock） | 凭证内存传递零落盘 |
| `libdm_httpc.a` (`dm::httpc`) | 非阻塞异步 HTTP/HTTPS + SSE 流式客户端（内置 `mbedTLS` 3.6.8） | 流式取消与断连清理无 UAF |
| `libdm_crypto.a` (`dm::crypto`) | RFC 8032 Ed25519 / X25519 / HKDF / ChaCha20-Poly1305 / SHA-256 | **零 `libdm_core`/`libuv` 依赖**，可被任意轻量端独立链接 |

### 二、高频踩坑与真实施工命令

```bash
# DM 底座仓库标准验证四件套
python3 build.py check             # 18 项静态规范门禁 + 门禁自测
python3 build.py                   # Debug 构建 8 库 + dmc + dm_main + dmcmd
python3 build.py test              # 全量 DM 单元测试
python3 build.py test dmlib mem    # 全量 DM_MEM_DEBUG 内存护栏与泄漏零容忍
```

- **真实教训 1（子进程管道收敛）**：早期业务层各自手写 `popen`/管道探活导致 Windows 与 macOS 行为割裂、线程不安全；经评审统一沉淀进 `<dm/child.h>` 线程安全同步 PIPE 捕获、stdio 探测与取消原语后，全端彻底收敛。
- **真实教训 2（`DM-GAP-211-01/02/03`）**：某多端 C11+Electron 项目迭代期发现冻结底座 `child.c` 缺 `UV_PROCESS_WINDOWS_HIDE_CONSOLE`（无黑窗）、缺事件汇聚 `dm_join` 及旧 Win10 UTF-8 兜底；严守不私改业务仓冻结副本，统一立 `DM-GAP-211-*` 工单走上游 DM v2.1.1 闭环。
- **真实教训 3（跨泳道并发关闭）**：跨泳道并发与关闭时序缺陷导致红队二轮才彻底清零；所有涉及 `DM_LANE_DB` 与异步取消的代码必须同步核对关闭守卫（`DM_SHUTTING_DOWN`）与 `close_cb` 生命周期。
- **真实教训 4（Win32 `libuv` 命名管道双坑）**：① 无控制台守护进程（CRT `fd 0/1/2` 空闲）经 `_open_osfhandle()` + `uv_pipe_open()` 接管管道句柄时，若 `fd <= 2`，`libuv` 会 `DuplicateHandle()` 并将内部 `u.fd` 置 `-1`（永不关闭原 `fd`），导致前 3 条连接句柄永久泄漏且对端收不到 `ERROR_BROKEN_PIPE` EOF——**必须在 `dm_pipe_open()` 成功返回后立即判断 `if (iFd <= 2) { (void)_close(iFd); }`**；② Win32 Overlapped 管道 accept 循环遇瞬时断连错误时，**严禁先 `CloseHandle()` 关闭最后一个服务端实例**（否则 NPFS 立即销毁管道与 DACL，产生抢注劫持窗）——必须先 `DisconnectNamedPipe()` 原地复用，失败时也须**先 `CreateNamedPipeW()` 建新实例再关闭旧句柄**；且监听期仅用事件 `OVERLAPPED` 绝不提前绑私有 IOCP。

## 做到什么算好

- `python3 build.py check` 18 项全绿、`test dmlib mem` 0 泄漏、ASan/UBSan 0 告警。
- 业务仓 `public/core/libdm/` 与 `VENDOR.txt` SHA-256 100% 一致，业务 `src/` 0 处私写 OS 底层轮子。
- 下游项目通过 `find_package(DM 2.1 REQUIRED COMPONENTS ...)` 或静态库单遍链接零 `--start-group` 一次通过。

## 为什么成立

C11 跨三端（Win11 / macOS / Linux）+ 移动端 FFI 的最大杀手是头文件污染、ABI 混用、跨线程 UAF 与各业务仓各自魔改底座。把 8 库无环、18 项门禁、`DM_LANE_DB` 泳道模型与 `VENDOR.txt` 锁固化为术卡，才能让多项目安全共享同一份 C11 底座。

## 什么现象说明它可能错了

- 下游为了一个小功能等上游底座评审卡住两周：区分「跨项目通用底层能力（必须走 `DM-GAP`）」与「纯单业务协议逻辑（直接写业务层）」，避免把业务代码强塞进底座。
- 为满足参数 `<= 5` 强行把毫不相干的字段塞进一个万能大结构体：应按语义设计内聚的 `*_cfg_st` 或 `*_req_st` 配置结构体。

## 来源与继承

- 挂在 `fa-code-design-review` 之下，引用 `qi-code-build-gates`。
- 融合 `DM` v2.1.0 正式规范、多端桌面/移动研发项目与 `DM-GAP-211` 实战经验，并吸收整合原 `shu-code-c11-libuv-sqlite` 的全部有效安全防线。
