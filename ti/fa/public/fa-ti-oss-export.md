---
id: fa-ti-oss-export
layer: 法
title: 开源与内部三档隔离法：public 白名单开源、protected 留内、private 留本机
parent: [dao-ti-03]
uses: [dao-ti-01]
use_when: 向 GitHub 等公网开源仓库导出或推送前；决定新文档、新卡片、临时流程或配置放 public / protected / private 哪一档时
not_when: 仅在私有内部仓库做日常开发提交且不涉及对外开源导出时
problem_types: ["内部设计文档或调研原料误推公网", "本机路径或内网地址泄漏到开源库", "tmp临时流程或dao.lock锁文件混进开源树", "开源导出树缺配置文件导致陌生人跑不起来"]
preconditions:
  - 已明确私有主仓与公网开源镜像的双仓边界
  - 仓库按 public / protected / private 三档目录管理卡片、流程与配置
  - 本机已安装内置 dao oss-check 与 dao oss-export 的 C11 dao 引擎（qi-ti-oss-gate）
lifecycle: 在用
version: 3
derived_from: fa-ti-oss-export v2；v3（DAO-088）SSOT #9 删重复三档白名单详表改指针至 qi-ti-oss-gate，对齐 check --all-flows
---
# fa-ti-oss-export 开源与内部三档隔离法

## 原则

1. **三档物理分仓、单仓同源维护**：日常开发与全量内部资产统一留在私有主仓，按 `public` / `protected` / `private` 三档目录管理；公网开源仓只是从私有主仓经白名单自动导出后的干净镜像，严禁在开源仓逆向提交私有业务内容。
2. **只信白名单，内置 C11 引擎强拦**：对外导出统一使用 `dao oss-check` 与 `dao oss-export`（零脚本依赖、严禁手工 `cp` 后凭记忆删文件）。只放行显式声明的 `public` 目录、顶层 `README.md` / `README.en.md` / `LICENSE`、`ti/config.toml`、`scripts/install.sh`、`.githooks/` 与各流对外说明和技能；所有 **`protected/`、`private/`、`tmp/`、`lib/`、`docx/`、`project/`、`tests/fixtures/`、`data/records/`、`ti/data/dao.lock`** 一律强拦绝不带出。
3. **路径、密钥与私密标识零泄漏底线**：任何卡片正文严禁硬编码盘符、用户家目录绝对路径、共享网络路径或真实密钥；`public` 文件必须 100% 品牌中性，严禁出现私人主机名、私有组织/项目名、内网地址或反向引用 `protected`/`private` 卡片 ID。
4. **导出树必须原地复检且支持纯净本机开箱**：导出完成后必须在导出目录内**原地跑通全部业务流 `dao check` 与陌生人纯净本机闭环**，确认缺少 `protected/`、`private/` 和外部服务时依然 0 错误开箱可用；放错档位直接挪走不留双份。

## 执行清单

1. 新增卡片、流程或配置前先按三档表落位（`public` / `protected` / `private`），一次性临时流程只放 `tmp/`
2. 核对所有 `public` 卡片的 `parent`、`uses` 与 Mermaid 图只引 `public` 卡，零反引 `protected`/`private`
3. 在源仓运行 `dao --root "$DAO_ROOT" oss-check`，确认 0 发现、0 硬编码路径、0 密钥、0 私有词
4. 运行 `dao --root "$DAO_ROOT" oss-export <仓外导出目录>` 生成干净开源镜像
5. 核对导出树 0 个 `private/`、`protected/`、`tmp/`、`lib/`、`data/records/`、`dao.lock` 文件，且包含 `ti/config.toml` 与 `scripts/install.sh`
6. 在导出树原地跑通全部业务流 `dao check` 与纯净本机开箱检验，结果交用户确认后再由用户决定是否推送公网

## AI 做不到的

第三方资料的版权与开源许可范围、把受限内部规范降级公开，以及执行面向公网开源仓库的最终 `git push`，均必须由用户本人最终拍板。

## 做法

- **三档归属与白名单拦截详表（唯一正本）**：见 `qi-ti-oss-gate`（`public` 白名单放行，`protected`/`private`/`tmp/`/`lib/`/`docx/`/`data/records/`/`dao.lock` 强制拦截），本卡不重复抄表。

### 一、开源发布四步硬闭环命令

```bash
# 1. 源仓三档合规扫描（要求 0 findings）
dao --root "$DAO_ROOT" oss-check

# 2. 白名单导出到仓外独立目录（内置先复跑 oss-check，不通过直接阻断）
dao --root "$DAO_ROOT" oss-export <仓外导出目录>

# 3. 导出树原地复跑全流 check（确保纯 public 树 0 断链、0 缺文件）
dao --root <仓外导出目录> check --all-flows
```

## 做到什么算好

- `dao oss-check` 与 `dao oss-export` 100% 退出码 `0`，导出树内 `private/`、`protected/`、`tmp/`、`lib/`、`data/records/`、`dao.lock` 全部为 `0`。
- 导出后的纯开源树无需任何私有配置或外部服务器，原地跑 `scripts/install.sh`、`dao doctor` 与全流 `dao check` 全部 0 错误。
- 私有主仓与公网开源仓同源演进，从未发生内部文档、私有路径或项目信息误推公网事故。

## 为什么成立

靠人工挑文件删减必然漏网，只查源仓不查导出树又查不出「漏导核心配置文件」或「public 偷引 private 卡」的断链。用 C11 引擎内置白名单导出加导出树原地复检，才能同时守住「零泄密」和「陌生人拿去就能跑」。

## 什么现象说明它可能错了

- 导出树里缺 `ti/config.toml`、`scripts/install.sh` 或公共样例导致陌生人跑不通：白名单漏项，立即补入引擎白名单并补测导出树实跑。
- 每次准备开源都要手工删几个导出目录文件：源仓分档放错或白名单过松，立即修源仓归属与拦截规则。

## 来源与继承

- 挂在 `dao-ti-03` 之下，实现器卡见 `qi-ti-oss-gate`。
- v2（`dao 0.2.1`）切换至 C11 内置 `oss-check`/`oss-export`；v3（DAO-088）SSOT #9 删重复三档白名单表改指针至 `qi-ti-oss-gate`，并同步 `check --all-flows`。
