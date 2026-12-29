---
id: qi-code-doc-review
layer: 器
title: 文档划词评审与不可变基线归档工具（dao-code doc）
parent: [fa-code-stage-doc]
uses: []
roles: [架构]
use_when: 注册项目受控文档、为 9 类工程文档（SOW/PRD/HLD/LLD/ICD/STP/STR/RN/OTHER）分类打分期、划词建批注、清零未闭批注或执行不可变 SHA-256 归档快照时
not_when: 编辑源代码或流转缺陷问题单（缺陷用 qi-code-tracker，测试用例用 qi-code-testcases）
problem_types: ["评审批注散落群聊遗漏", "带着未闭批注强行定稿", "历史归档被覆写难回查", "文档修订后批注锚点丢失"]
preconditions:
  - 本机已安装统一 C11 单二进制 dao-code，并已配置 --data-dir（或环境变量 DAO_CODE_DATA_DIR）
  - 已通过 dao-code scope 建立目标项目（project_code，可选 repo_root）与分期（stage_id，状态 ACTIVE）
  - 受控文档位于项目仓库相对路径（rel_path，不含绝对路径与 ..）
lifecycle: 在用
version: 4
derived_from: 统一 C11 器层应用 dao-code（src/mod/code_doc.c、code_doc_anchor.c、code_scope.c 与 code_http.c）；v3（DAO-145）补全 9 类文档白名单、ARCHIVED 升版变更影响门禁与可选 req_ids
---
# qi-code-doc-review 文档划词评审与不可变基线归档工具（dao-code doc）

## 原则

1. **工具固化 409 未闭批注门禁**：`dao-code doc archive`（HTTP `POST /api/docs/archive`）在文档存在任意 `OPEN` 批注或尚未进入 `APPROVED` 状态时，直接返回冲突错误（HTTP `409`）硬拦，不靠人工自觉记忆。
2. **先建立 `Project → Stage` 作用域，再操作文档**：文档、批注与归档物理隔离在 `projects/<project_code>/stages/<stage_id>/` 下，写入前强制校验目标分期处于 `ACTIVE` 状态，且通过 `dm_flock` 分期锁保障并发安全。
3. **快照只读不可变，归档后升版必带变更影响**：归档后原子落盘 `archives/<doc_id>-v<ver>-<sha12>.md` 并记录 64 位 `sha256` 指纹，已归档文档只读不可改写；后续改动须先调 `dao-code doc revise` 升版回 `DRAFT` 并填齐 4 项结构化 `change_impact`（`modules`/`code`/`tcs`/`compat`，缺项 HTTP `400` 拦回；绿地/未上线项目 `compat="N/A"` 合法豁免；`DRAFT` 态日常修改零约束）。
4. **本地 HTTP 壳严守鉴权**：使用 `dao-code serve --port <p>` 暴露本机回环接口时，除 `GET /api/health` 外所有请求均需携带 `X-Dao-Token`（通过 `dao-code serve-token --port <p>` 读取）与 `X-Dao-Actor`。

## 执行清单

1. 核对或建立目标项目与分期：`dao-code scope project_create` / `stage_create`（确保 `stage_id` 为 `ACTIVE`）
2. 调用 `dao-code doc register` 注册受控文档并指定 9 类合法 `doc_type`（`SOW`/`PRD`/`HLD`/`LLD`/`ICD`/`STP`/`STR`/`RN`/`OTHER`）、`rel_path`、`title` 与可选 `req_ids`（如 `["SR-01"]`）
3. 调用 `dao-code doc lifecycle` 推进至 `IN_REVIEW`，逐段调用 `thread_open` 提交划词批注
4. 作者修改正文后逐条调用 `thread_reply` 回复，锚点偏移时用 `anchor_rebind` 重绑，确认改妥后用 `thread_status status=RESOLVED` 关闭
5. 调用 `dao-code doc thread_list status=OPEN` 核对未闭批注清零，推进至 `APPROVED` 后调用 `dao-code doc archive` 生成不可变 SHA-256 快照

## AI 做不到的

决定是否批准 SOW 范围、替用户把用户提出的质疑批注标为 `RESOLVED`，以及正式业务签字，必须由用户本人确认。

## 做法

完整子动作、必填参数与 HTTP 路径一律以 `dao-code doc -h` / `dao-code scope -h` / `dao-code serve -h` / `dao-code sync -h` 为唯一真相源（不在此抄写 `--help`）。本卡只保留工具路由与不可推知的门禁暗坑：

| 入口 | 适用场景 | 核心门禁与暗坑 |
| --- | --- | --- |
| `dao-code doc`（默认 CLI） | Agent / 脚本注册、分类、生命周期、划词批注、归档核账 | 支持 9 类 `doc_type` 白名单与可选 `req_ids[]`；`doc archive` 遇 `OPEN` 批注或非 `APPROVED` 直接 **409 拦回**；已归档文档升版走 `doc revise` 且必填 4 项 `change_impact`（缺项 **400 拦回**，`compat="N/A"` 合法，`DRAFT` 零约束） |
| `dao-code serve`（本机回环） | 桌面端 Web UI 可视化评审与快照对比 | 仅绑 `127.0.0.1`；除 `GET /api/health` 外必带 `X-Dao-Token`（`dao-code serve-token --port <p>`）与 `X-Dao-Actor` |
| `dao-code sync` / `sync-serve` | 双机 mTLS 同步文档账本与归档快照 | 证书放仓外安全目录；同步前确认目标 `stage_id` 为 `ACTIVE` |
| 独立本地 `.html` 原型 | S1–S2 界面交互与布局评审 | 原型拍板后把结论写入受控 PRD 再走 `doc archive` |

```bash
dao-code doc -h   # 查全量子动作、必填字段与示例
```

## 做到什么算好

- 当期核心 SOW/PRD/HLD/LLD 全部可通过 `dao-code doc archives` 查到只读归档快照与 64 位 `sha256`，且 `open_threads == 0`。
- 曾尝试带未闭批注或未 `APPROVED` 归档时，门禁准确返回冲突（`409`）拦下，无绕过行为。

## 为什么成立

把「未闭批注不得归档」「必须先 APPROVED 再归档」与「SHA-256 只读快照不可覆写」写进零依赖 C11 单二进制 `dao-code`，彻底消除了人工遗漏某条评审意见或覆写定稿基线的可能。

## 什么现象说明它可能错了

- 商务合同需要对外导出带公章的 PDF/Word 富文本排版：本工具专注工程 Markdown 评审与不可变归档，外部商务排版另用专业文档工具，定稿摘要回填本库即可。

## 来源与继承

- 挂在 `fa-code-stage-doc` 之下（原 `shu-code-doc-archive` 已合并至 `fa-code-stage-doc`）。
- v2 全面对齐已投产的统一 C11 器层应用 `dao-code`（`yong/code-flow/qi/public/dao-code/`），统一 CLI、本地 HTTP 壳与 mTLS 同步口径。
- v3（DAO-145）补全 9 类文档白名单（含 `ICD`/`STP`/`STR`/`RN` 及 `doc scan` 自动识别）、`ARCHIVED` 后 `doc revise` 必填 4 项 `change_impact` 门禁（`compat="N/A"` 按需豁免、`DRAFT` 零约束）与可选 `req_ids[]`。
