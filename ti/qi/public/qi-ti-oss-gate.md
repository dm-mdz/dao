---
id: qi-ti-oss-gate
layer: 器
title: 三档开源白名单校验与导出工具（dao oss-check / oss-export）
parent: [shu-ti-blind-review]
uses: [fa-ti-oss-export]
use_when: 推送开源仓库前校验三档边界、扫描路径与密钥泄漏，或导出纯 public 开源镜像目录并原地复检时
not_when: 日常只推私有内部仓库且不涉及对外开源导出的局部开发迭代
problem_types: ["private或protected或tmp文件被误推公网", "卡片或脚本残留硬编码路径或内网IP", "开源导出树缺config.toml或install.sh导致陌生人跑不通", "public卡反引private卡导致开源树断链"]
preconditions:
  - 本机已安装内置 dao oss-check 与 dao oss-export 的 C11 单文件 dao 引擎（零外部脚本依赖）
  - 仓库已按 public / protected / private 三档目录管理，私有敏感词表仅放各流 qi/private/private_terms.toml
  - 导出目标目录位于仓库外独立路径（避免覆盖源仓）
lifecycle: 在用
version: 4
derived_from: 继承自 qi-ti-oss-gate v2–v3；v4（DAO-147）为清单 #3–#6 标注 [仅 oss-export 开源导出时适用] 消除日常 oss-check 高不适用噪声
---
# qi-ti-oss-gate 三档开源白名单校验与导出工具

## 原则

1. **只信白名单，不信黑名单**：`dao oss-check` / `dao oss-export` 采用严格白名单放行策略，默认拒绝一切未明确允许的路径；任何新建的内部目录、受限资料、临时流程或本地状态文件都不会被意外带出。
2. **先源仓体检再导出，导出后再原地复检**：执行 `dao --root <REPO_ROOT> oss-export <DEST_DIR>` 时引擎先对源仓跑通 `oss-check`（不通过直接非零阻断），导出后自动二次复检；导出完成还必须在导出树内原地跑通全部业务流 `dao check` 与陌生人纯净本机开箱验证，确保无断链、无缺文件。
3. **只读源仓、安全防误删**：导出绝不修改源仓原件；目标目录若已存在且非空，仅当目录内含 `.dao-oss-export` 标记或显式传 `--force` 才允许重建，防止误清工作目录。

## 执行清单

1. 在源仓运行 `dao --root "$DAO_ROOT" oss-check` 做全量三档、路径、密钥、私有词与跨档反引扫描
2. 若有任何报错，先在源仓归位修正直至返回码 `0`（`findings=0`）
3. `[仅 oss-export 开源导出时适用]` 运行 `dao --root "$DAO_ROOT" oss-export <仓外导出目录>` 生成干净开源镜像树
4. `[仅 oss-export 开源导出时适用]` 核对导出目录包含 `ti/config.toml`、`scripts/install.sh`、`README.md`、`README.en.md`，且 `0` 个 `private/`、`protected/`、`tmp/`、`lib/`、`data/records/`、`dao.lock`
5. `[仅 oss-export 开源导出时适用]` 在导出目录原地执行全部业务流 `dao check`（要求 0 错误）并验证纯净本机模式可运行
6. `[仅 oss-export 开源导出时适用]` 将检验报告与导出文件清单交用户确认，由用户决定是否推送公网仓库

## AI 做不到的

决定是否把原属 `protected/` 或 `private/` 的文件降级公开、变更开源协议条款，以及执行最终面向公网开源仓库的 `git push`，均必须由用户本人拍板。

## 做法

### 一、标准执行与导出树原地复检命令

```bash
# 1. 源仓三档合规预检（要求 0 findings）
dao --root "$DAO_ROOT" oss-check

# 2. 白名单导出到仓外独立目录
dao --root "$DAO_ROOT" oss-export <oss_export_dir>

# 3. 在导出树原地复跑全流 check（确保纯 public 树 0 断链、0 缺文件）
dao --root <oss_export_dir> --flow code-flow check
dao --root <oss_export_dir> --flow video-flow check
dao --root <oss_export_dir> --flow novel-flow check
```

### 二、0.2.1 白名单放行与强拦对照表

| 类别 | 处理策略 | 覆盖清单 |
| --- | --- | --- |
| **强放行白名单** | 允许进入开源导出树 | 根 `README.md`、`README.en.md`、`LICENSE`、`PRIVACY.md`、`SECURITY.md`；`ti/config.toml`、`scripts/install.sh`、`.githooks/`；`ti/**/public/**`、`ti/skill/**`；`yong/*/{README*.md,config.toml,skill/**}` 与 `yong/*/**/public/**` |
| **强拦截目录/文件** | 无论内容一律排除 | 所有 `**/private/**`、`**/protected/**`、`**/tmp/**`、`ti/data/dao.lock`、`tests/fixtures/**`、`docx/`、`lib/`、`project/`、`.dao/`、`data/records/`、`.git/`、`build*/`、`target/`、`node_modules/` |
| **静态红线扫描** | 命中即非零阻断 | 盘符/家目录/UNC 绝对路径、内网 IP、`private_terms.toml` 私有词、`public` 正文/卡头/Mermaid 反向引用 `protected`/`private` 卡号、高危密钥前缀与私钥头 |

## 做到什么算好

- `dao oss-check` 与 `dao oss-export` 退出码均为 `0`，导出树 0 私有/受限/临时/锁文件、0 密钥告警。
- 导出后的纯 `public` 目录在全新纯净环境里直接跑通 `scripts/install.sh` → `dao doctor` → 全流 `dao check` 0 错误。
- 源私有主仓在导出前后 `git status` 零改动。

## 为什么成立

黑名单极易在新增内部目录或临时文件时漏网；只查源仓不查导出树又无法发现漏导核心配置文件或 `public` 偷引 `private` 卡导致的断链。把白名单扫描与导出内置进 C11 核心引擎，配合导出树原地复检，既零外部依赖又双保险零泄密。

## 什么现象说明它可能错了

- 开源导出树缺关键文件导致陌生人执行 `install.sh` 或 `dao check` 报错：白名单漏放行公共文件，立即补齐并重跑纯净箱实测。
- 误拦合法开源文档中的 `<PLACEHOLDER>` 占位符：收紧扫描规则，区分真实凭证与示例占位符。

## 来源与继承

- 挂在 `shu-ti-blind-review` 之下，引用 `fa-ti-oss-export`。
- 对应 `ti/qi/public/dao-c/`（`dao_oss.c` / `dao_scan.c`）内建命令；v3（`dao 0.2.1`）补齐 `ti/config.toml`、`scripts/install.sh` 白名单与 `tmp/`、`dao.lock` 强拦。
