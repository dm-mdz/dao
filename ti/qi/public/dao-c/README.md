# dao-c

`dao-c` 是 `dao 0.2.1` 体层纯 C11 核心引擎（基于跨平台底座 **DM v3.5.4+** [`dm-mdz/dm`](https://github.com/dm-mdz/dm.git) `dm_static` 与 `public/ext/{json,proc_ext,proto_http}`，零外部运行时依赖），同时提供 CLI、稳态多流 MCP（`dao mcp`）与本地离线网页看板（`dao serve`）。

- **总纲与四流全量命令速查**：见仓顶 [README.md](../../../../README.md) / [README.en.md](../../../../README.en.md)
- **引擎能力与工具契约正本**：见 [qi-ti-dao-engine.md](../qi-ti-dao-engine.md)

## 一键安装（推荐）

- **macOS / Linux**：`bash scripts/install.sh`（见 [scripts/install.sh](../../../../scripts/install.sh)）
- **Windows (PowerShell)**：`powershell -ExecutionPolicy Bypass -File scripts/install.ps1`（见 [scripts/install.ps1](../../../../scripts/install.ps1)）

安装脚本会自动拉取/定位 DM 底座、以 CMake + Ninja 原生编译并原子安装到 `~/.local/bin/dao`（Windows 为 `%USERPROFILE%\.local\bin\dao.exe`），同步 `dao_probe_opencode.py` 与宿主 `SKILL.md`，并执行 CTest 全套单测与 `dao check --all-flows`。

## 源码结构

```text
ti/qi/public/dao-c/
├── CMakeLists.txt    CMake + Ninja + CTest 构建（-DDM_ROOT, -DDAO_ENABLE_ASAN=ON）
├── include/dao.h     公共 C11/C++20 契约头（零 OS 头、零 <uv.h>、<= 5 参数）
├── src/
│   ├── core/         DM 平台适配、容器、JSON/TOML、配置合并与变量展开
│   ├── lib/          卡库扫描、结构/体积/Mermaid/护栏校验、开源白名单导出与开新流
│   ├── engine/       TF-IDF 搜卡、事件溯源状态折叠、任务/审批/进化队列、轨迹对账与水位探针
│   └── shell/        CLI 入口、多流 MCP 服务、本地离线 Web 看板、AGENTS 注入与加锁守卫
└── test/             CTest 回归测试套件（含核心、引擎、MCP、进化、防漂移守卫等）
```

## 手动构建与单测

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

## W3 门禁与降噪配置速查（DAO-080）

本节承接 `qi-ti-dao-engine.md` 指向的 W3 引擎门禁、降噪与跨机回流完整规格（全部默认 100% 向后兼容，防造假底线 1 字节不松）：

| 配置 / 参数 / 能力 | 位置与默认值 | 确定性行为与防放水红线 |
| --- | --- | --- |
| `[gate].require_design_review_stages` | `ti/config.toml` 默认 `[]` | 阶段命中且非 `scale="small"` / `lane="light"` 时，`start-task` 强验 `design_review_ref` 必须匹配 `pass=true` 的 `R-*` ID 或真实存在的非空审阅报告文件（拒 `"ok"`/`"pass"` 文本，合法 `rework_of` 可继承），否则报 `DESIGN_REVIEW_REF_REQUIRED`；`scale="large"` 禁止与 `lane="light"` 联用（报 `DAO_ERR_ARGS`） |
| `[gate].require_structured_problem_on_fail` | `ti/config.toml` 默认 `false` | 开启后 `dao review` `pass=false` 强制要求至少 1 条含 `phenomenon` + (`reason` 或 `problem_type`) 的结构化问题，否则报 `STRUCTURED_PROBLEM_REQUIRED`；`pass=true && rating < 5` 永不硬拦，未传结构化问题仅返软提示 `structured_problem_hint` |
| `dao review` `problems[]` 数组 | 兼容单数 `problem` + 数组 `problems[]` | 归一化写入 `problem`（首项）与 `problems`（全数组），按 `review:<id>` 与 `review:<id>#2..#N` 逐项贯穿 `dao_state_fold`、`dao_problems` 复发聚类与 `dao_score` 卡片扣分 |
| `checklist` 范围写法与 1 行模板 | `dao backfill` / `dao finish` | 兼容数组 `[1,2]`、对象 `{"1":true}` 与显式范围 `"1-5"`/`"1,3-5"`（拒倒序/0/越界，**严禁 `checklist_all_ok: true` 一键盲勾**），落盘前统一归一化为升序整型数组；缺 `checklist` 报错动态附 1 行可复制模板；`FINISH_STRICT_CHECKLIST_CONFLICT` 与 `CHECKLIST_VS_GATE_CONFLICT` 100% 不松 |
| `select-chain` 幂等跳过 | `dao select-chain` | 兼查 `pstSteps` 与 `pstSide`（势卡），已选卡幂等跳过并回显 `skipped_existing[]`；`top-down selection incomplete` 附一步修复命令提示 |
| `MISMATCH` 确定性降噪 | `dao_probe_reconcile_finish` | `OUTPUT_DIFF_MISMATCH` 忽略 `.dao/`、`*/data/records/*.jsonl`、`" M"` 态在 `<toplevel>` 判纯 CRLF 零差异及全产出在仓外的合法跨仓，**任意 1 个未申报受控改动（含子目录 `work_cwd` 与暂存态）100% 硬报**；`SELECTED_WITHOUT_VIEW` 仅认服务端单次加载的 24h 非空 `actor.name` `viewed` 历史或同 `session_id` 任务记录（禁信自报），首次陌生卡 100% 硬报 |
| `--flow ti sync` 与 `cross_host_records` | `dao_sync.c` / `dao_doctor.c` | `dao --flow ti sync --from <dir>` 复用 `dao_resolve_records_dir` 正确写入 `<root>/ti/data/records/`（0 生成 `yong/ti/` 幽灵目录）；`dao doctor` 第 8 项 `cross_host_records` 纯本地只读扫描外机 `.jsonl` 超 7 天未更新提醒并附 `dao sync` 建议命令（0 网络、禁 `git push`） |
| `[gate].max_rework_rounds` 与 `rework_overlap_threshold` 双关口防绕过 | `ti/config.toml` 默认 `2` / `0.50`（`dao_rework_gate.c`） | 基于折叠期单调序号计算因果连续失败轮次（`pass=true` 复位、P2 `SMALL` 不计、同批并行折叠、`0` 关闭）：① `start-task` 显式 `rework_of` 联算同根树+文件重合（防星型/混合绕过），隐式未传 `rework_of` 时同执行者 `design_artifacts` 路径归一化（P1/P2/P3）重合达上限硬拦 `REWORK_LIMIT_BYPASS`（第 1→2 轮或跨执行者/空参仅吐 `rework_warning` 防误杀）；② `finish` 按 `outputs[]` 全执行者兜底硬拦（防空参/换名分身，0 脏事件落账） |
| `escalation_ref=S-*` 单轮放行与 `rework_circuit_breaker` | `start-task` / `finish` / `review`（零新增工具，稳守 44 工具） | 达上限后总监/用户跑 `dao --role 总监 settled action=记录 scope=本期 scope_value=<ep> content=... quote=...` 取得 `S-*` 凭 `escalation_ref=S-*` 放行，四重防伪校验（存在/未撤回/`scope=本期` 覆盖期次/晚于最新失败评价，单轮自动复臂）；`dao review` `pass=false`（`>= MEDIUM`）因果达上限时即时回传 `rework_circuit_breaker` (`tripped=true`, `STOP_AND_ESCALATE_ABC`) |
