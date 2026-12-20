---
id: dao-ti-03
layer: 道
title: 分类与存放：体用分离、双正交 3×3 继承、新势层落位与路径单点配置
parent: []
uses: [dao-ti-01]
use_when: 决定一条经验、一张势卡、一份临时流程、外部资料或配置文件放在哪里、归哪一档，或引用本机路径时
not_when: 仅在单一任务内部执行临时计算且不产生任何沉淀资产或路径配置时
problem_types: ["规则存了多份", "路径写死在卡里", "私有信息进了public", "漏掉protected档位或继承超3层", "在shi根目录散放势卡或把临时流程混进正式库"]
preconditions:
  - 能访问 ti/ 与目标 yong/<flow>/ 下各层的 public / protected / private 文件夹
  - 理解双正交 3×3 继承优先级与三档开源隔离边界
  - 已绑定目标工作库或项目仓库且可访问（失联即停）
lifecycle: 在用
version: 8
derived_from: dao 0.2.1 分类与存放总道；v8（DAO-078）补充 ti/shi/<vis>/harness/ 宿主适配包落位、shi_pack 档位、免 Mermaid 与 <=2 跳门禁
---
# dao-ti-03 分类与存放

## 原则

1. **体用分离**：跨领域通用放 `ti/`（自升级用 `--flow ti`，账本在 `ti/data/records/`）；行业专属放 `yong/<flow>/`（`--flow <flow>` 隔离）；单次任务产物留项目工作区。
2. **双正交「3×3 继承」与公私隔离**：
   - **横轴（可见性）**：`private`（个人不开源） > `protected`（团队不开源） > `public`（公共开源，100% 品牌中性）；
   - **纵轴（业务层）**：`L2`（系列/子端/分卷） > `L1`（项目/栏目/风格包） > `L0`（默认包），`parent:` 最多 **2 跳**（禁 L3，同层拆卡用 `uses:`）；
   - **覆盖顺序**：先业务细到粗（`L2 → L1 → L0`），同层再可见性私到公（`private → protected → public`）；**禁 `public` 反引 `protected`/`private` 卡号或私密值**。
3. **新势层（`shi/`）统一目录（废除旧 `agent/`/`bot/`/`common/`）**：
   - **体层 `ti/shi/<vis>/`**：`public/` 根目录仅放 `shi-ti-lead.md`，其余归 `entry/`、`base/`、`update/`（含 `update/roles/`）、`harness/`（跨宿主适配包，统一命名 `shi-ti-harness-<name>`，走 `shi_pack` 体积档位、免 Mermaid、继承 `≤ 2` 跳且守三档隔离），三档对称；
   - **业务流 `yong/<flow>/shi/<vis>/`**：禁根目录散卡，只认三目录——**`workflow/`**（含 `workflow/roles/` 正式流程与岗位）、**`pack/`**（3×3 偏好包：L0 放 `public/pack/`，L1/L2 放 `protected/pack/` 或 `private/pack/`）、**`tmp/`**（仅 `protected/private`，一次性临时单，**引擎忽略、不入库、绝不开源**）。
4. **势库解耦与图文三段**：阴类写死精确卡号（`dao check` 检断链），阳类只写「入口道卡 + 目的」（强指定阳卡写 `pack/` 的 `pin_cards:`）；正式势卡统一 **① 时序图（含体层独立泳道）→ ② 流程图 → ③ 大白话文字**，体积符合 `ti/config.toml` 按层标准（4 层级联 `≤ 48 KB`）。
5. **路径单点、密钥与锁隔离**：卡片脚本只写逻辑路径，唯一根路径变量定义于 **`ti/qi/private/config/<电脑名>.vars.json`**（开源样例 `ti/qi/public/config/machine.vars.example.json`），各处 `${VAR}` 派生；密钥/Token 绝不进仓；`ti/data/dao.lock` 进 `.gitignore` 绝不开源。
6. **原料库 `lib/` 与必要资产**：外部资料与台账放 `yong/<flow>/lib/`（不开源），入卡后标「已入卡」不删原件；大媒体留工作库不进 Git，失联即停不另建野生副本。

## 执行清单

1. 定范围：跨领域放 `ti/`、单行业放 `yong/<flow>/`、一次性临时流程放 `protected/private` 下 `tmp/`
2. 核 3×3 深度与边界：`parent:` 最多 2 跳（禁 L3），`public` 零反引 `protected`/`private`
3. 核势卡落位：`ti/shi/` 归 `shi-ti-lead.md` 或 `entry/base/update/harness`，业务流归 `workflow(/roles)`/`pack`/`tmp`，禁散卡
4. 核正式势卡「时序图 → 流程图 → 文字」与 `ti/config.toml` 按层体积标准
5. 核 0 硬编码绝对路径、0 密钥，本机路径由 `.vars.json` 的 `${VAR}` 派生
6. 核外部资料入 `lib/` 且大体积产物与 `dao.lock` 不进 Git 或开源导出

## AI 做不到的

第三方版权/开源许可范围、内部文档降级开源及高风险删文件决策，须由用户确认；点名删文件移入回收站不清空。

## 做法

- **布局与配置**：目录树见顶层 `README.md`；体层默认放 `ti/config.toml`（含 `[harness.*]` 注册表），流覆盖放 `yong/<flow>/config.toml`。
- **纯净兜底**：开源环境缺 `protected/` 或 `private/` 时自动平滑回落 `public/pack/` 的 L0 默认包，零报错可用。
- **开源门禁**：统一跑 `dao oss-check` 与 `dao oss-export`（详 `fa-ti-oss-export` / `qi-ti-oss-gate`）。

## 做到什么算好

- 单正本、符合按层体积（4 层级联 `≤ 48 KB`）、0 硬编码路径、0 密钥、0 散卡、0 L3 越深继承。
- `public` 100% 品牌中性，`oss-check` 0 发现，导出树 `check` 0 错误；换盘只改 `.vars.json` 一处。

## 为什么成立

多份规则必漂移，缺 `protected/` 团队规范无处放，临时流程混正式库会弄脏卡库；3×3 继承、新势层三区与 `${VAR}` 兼顾私定、团队与干净开源。

## 什么现象说明它可能错了

- `oss-check` 报 `public` 含私词、硬编码路径或反引私有卡：三档边界被击穿，立即归位。
- `dao check` 报超 2 跳、散卡或悬空图卡号：按同层 `uses:` 拆或修正落位与卡号。
- 一次性活动进了 `workflow/`：迁入 `tmp/`。

## 来源与继承

- 体层根道卡（`parent: []`），下挂 `fa-ti-oss-export`；v8（DAO-078）补充 `ti/shi/<vis>/harness/` 落位与三档隔离口径。
