---
id: qi-netdisk
layer: 器
mode: 固定
title: 网盘取素材：百度网盘官方接口查找、多连接下载、只取用到的一段
parent: [shu-material-selection]
uses: []
roles: [画面]
use_when: 要从百度网盘找纪录片等长片、把整集或其中一段拉到本期，或剪辑表里的源片不在本机缓存时
not_when: 素材库里已有的素材（直接读文件）；别人分享链接里的文件（先由用户转存到自己网盘）
problem_types: ["找片", "下载慢", "源片不在本机", "取段不准"]
preconditions: 
  - 网盘已授权、令牌有效（失效要 auth-start / auth-poll）
  - 本机 netdisk 配置（secrets_dir、data_dir 等）已写好
  - ffmpeg 可用（clip、fetch_src 要用）
  - 本地盘留够空间（下载控制在约 200–300 GB 以内）
  - 用 fetch_src 时：剪辑表 edl_<ver>.json 已出
lifecycle: 在用
version: 2
derived_from: 3.0 qi-netdisk v2；v2（DAO-069）去除 Windows 专属运行环境口径、统一跨平台 Python 3 并恢复标准 8 段顺序
---
# qi-netdisk 网盘取素材

## 原则

整部、大批量走网盘桌面客户端，只取一段走接口；密钥和令牌不打印、不写进日志和制作记录；删除由用户决定。

## 执行清单

1. 整部大批量走网盘客户端，只取一段走接口或 fetch_src
2. 用 find 查片，索引查不到自动走实时搜索
3. 长时间下载用 --limit-mbps 限速
4. 跑 fetch_src.py 补取剪辑表里本机没有的源片
5. 看 fetch 日志：失败数 0，或失败的已换镜
6. 取段用重编码版，不用 clip 的流拷贝
7. 确认日志和记录里没有密钥和令牌
8. 处理完清理本地下载

## AI 做不到的

首次或令牌失效时要用户在授权页点“允许”；网盘里删除文件由用户决定。

## 做法

**工具**：`engine_root/tools/netdisk/netdisk.py`（2.0 引擎）；运行时实际 import 的模块在 `netdisk_module`。走百度网盘开放平台官方接口（个人开发者应用、设备码授权），不点网页、不经客户端、没有弹窗。只用 Python 标准库；`clip` 要 ffmpeg。

**整部还是一段，走哪条路**（用户原话（记忆），2026-10）：整部、大批量下载走百度网盘桌面客户端（SVIP 极速，比接口快得多）；只取一段时走接口或 fetch_src；本地下载控制在约 200–300 GB 以内，处理完清理，别让盘满。

| 命令 | 做什么 |
|---|---|
| `netdisk.py find <词1> [词2 …] [--ext mp4] [--live]` | 先查本地目录索引（所有词都命中才列出）；索引里没有自动改用网盘实时搜索；索引超过 7 天提示刷新 |
| `netdisk.py pull <本地目录> <网盘路径或关键词> […]` | 批量下到工程目录；关键词必须唯一命中，否则列候选不下；本地已有同大小文件跳过 |
| `netdisk.py get <网盘路径> <本地目录或文件> [--conns 8] [--bytes N] [--limit-mbps 0]` | 下载单个文件；8 MB 以上分段多连接，每段失败重试 5 次；中断后重跑只补缺的段（段内也续传）；`--limit-mbps` 限总速度（0 = 不限）。不限速时 8 连接会占满家里宽带、整个局域网变卡，长时间下载要限速。程序里调用 `download(..., limiter=Limiter(取每秒字节数), stop=叫停判断, progress=测速回调)` |
| `netdisk.py clip <网盘路径> <开始> <结束> <输出.mp4>` | ffmpeg 读下载链接只取一段（流拷贝，**起点落在前一个关键帧**，不准） |
| `netdisk.py index [网盘根目录] [--name 名]` | 建目录索引（路径、大小、md5、类型）；`--name all` 另存整盘索引 |
| `netdisk.py dupes [--name 名] [--min-mb 100] [--json 输出]` | 找重复文件（md5 + 大小相同），只读 |
| `netdisk.py ls / search / meta / whoami` | 列目录、网盘原生搜索、查单个文件、查账号 |
| `netdisk.py auth-start` → `auth-poll` | 首次或令牌失效时授权：把网址和验证码交给用户，用户点“允许”后再 `auth-poll` |

**本机配置**：私人配置里的 `netdisk` 一段（`secrets_dir`、`data_dir`、`default_root`、`python`），也可用环境变量 `NETDISK_SECRETS`、`NETDISK_DATA` 覆盖。应用密钥和令牌只在 `secrets_dir`。访问令牌 30 天，到期前 1 天自动续；刷新令牌失效才要重新授权。**密钥和令牌不打印、不写进日志和制作记录。**

**素材更新**：网盘新加素材后，`find` 在索引里查不到会自动走实时搜索，不会漏；要让新素材也能按多个词组合查，跑一次 `index` 重建（几分钟，只读）。不做增量扫描：全量扫描够快，结果也最可靠。

**剪辑表的源片补取：`tools_root/hfz45/fetch_src.py`**
```
python tools_root/hfz45/fetch_src.py <工程> <ver>
```
- 读 `review/v1/edl_<ver>.json`，对本机找不到源片的 B-roll 镜头：从镜头库的 `netdisk` 字段拿网盘路径 → 用 netdisk 模块的 `file_by_path` / `dlink` 拿直链 → ffmpeg 精确定位、重编码（x264 crf 12，前后各留 1.5 s）→ 放到 `broll_cache` 的 `clips/` 下。
- 改写剪辑表：该镜 `src` 指向这一段，`st0/st1/inn` 减去偏移，记 `src_orig` 和 `clip_off`；原表先存一份 `edl_<ver>_fetch前.json`。以前取过、但那段文件坏了或不在的，先还原到原片坐标再重取。
- 日志 `tmp/fetch_<ver>.log`（ok / FAIL / NO NETDISK）；打印取到几个、失败几个。
- 凭证由 netdisk 模块自己读，本脚本不碰。

**已知坑**
- 下载链接 8 小时有效；请求必须带 `User-Agent: pan.baidu.com`。
- 10-26 出现过 ffmpeg 返回 0 但输出只有 321 字节的空文件：`fetch_src.py` 已加大小检查（>50 KB 才算成功，否则改名 `.bad`）。
- 官方接口能读写整个网盘（文档说只能访问应用目录，不准）。`index` 用按文件类型递归列文件的接口（categorylist，1–7 类，每次 1000 个）：视频素材 5933 个文件 22 秒，整盘 10 万文件约 4 分钟。`listall` 只允许 `/apps`（errno 20020），逐层 list 慢 10 倍，都不用。
- 网盘原生搜索只按文件名且不全；按内容找片段用纪录片的解说词或转写稿。
- 删除、移动：**删除由用户决定**；一次只交一个大文件夹、同步模式（`async=0`），批量异步删多个大文件夹会整体失败（task_errno 4）；删除进网盘回收站；删前逐个内容核对“至少保留一份”。
- 路径（2026-10-27 起）：`fetch_src.py` 用 `broll_db`、`netdisk_module`、`broll_cache`，从本机配置读；用本机配置指定的 Python 3 环境运行。网盘服务代码在 `engine_root/tools/netdisk`。

## 做到什么算好

- 剪辑表里所有 B-roll 源片都在本机可读（`fetch_src.py` 失败数 0，或失败的已换镜）。
- 取段起点准确（重编码版，不是 `clip` 的流拷贝）。
- 日志、记录里没有密钥和令牌。

## 为什么成立

素材在网盘有 1.6 TB，全下不现实；只取用到的一段、多连接下载，既快又不占盘。官方接口没有网页和客户端的弹窗、重复下载问题。

## 什么现象说明它可能错了

- 取段文件经常是空的或时长不对：直链过期、网络问题，或 ffmpeg 定位方式要改。
- 授权频繁失效：刷新令牌被取消，或令牌文件位置不对。

## 来源与继承

- 2.0 `qi/public/engine/tools/netdisk/README.md`（卡头 id qi-netdisk，v1，试行）：全部继承（命令表、本机配置、素材更新、实测与限制、证据）。去掉：无。
- hfz45 `fetch_src.py`。
- 2.0 证据统计：用 4。
- v2（`DAO-069`）：改用本机配置指定的 Python 3 环境运行并恢复标准 8 段顺序。

