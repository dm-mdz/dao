# 全设备视觉皮肤与主题流（theme-flow）

`theme-flow` 是 `dao 0.2.1` 下的全设备视觉皮肤与主题生产业务流，覆盖穿戴手环/手表表盘、移动手机/平板主题与图标包、桌面主题与壁纸以及一源多端视觉全家桶。跨业务通用的「想 / 做 / 自我进化」三要素、双正交 3×3 继承、三档体量阵型与两块表水位换班规矩，统一以仓顶 [README.md](../../README.md) 与 [ti/skill/dao/SKILL.md](../../ti/skill/dao/SKILL.md) 为正本。

技能入口：[skill/theme-flow/SKILL.md](skill/theme-flow/SKILL.md)。

## 目录结构（3×3 继承与新势层布局）

| 路径 | 用途 |
| --- | --- |
| `dao/{public,protected,private}/` | 道层卡片（视觉皮肤总原则：`dao-theme-01`） |
| `fa/{public,protected,private}/` | 法层卡片（`fa-theme-layer-qa`、`fa-theme-store-compliance`，挂四大不可豁免严格门禁） |
| `shu/{public,protected,private}/` | 术层卡片（`shu-theme-native-layering` 真 32 位透明拆层补底、`shu-theme-ui-hud` 跨端安全区与昼夜 HUD） |
| `qi/{public,protected,private}/` | 器层卡片与本流配置（`qi-theme-mac-psd`、`qi-theme-review-page` 及本机变量派生样例） |
| `shi/public/workflow/` | 正式标准流程势与三段 Mermaid 图（`shi-theme-workflow.md`，串联 S0–S6） |
| `shi/public/workflow/roles/` | 正式岗位编制总纲（`shi-theme-team.md`，单主父卡挂 `shi-theme-workflow`） |
| `shi/public/pack/` | L0 品牌中性公共默认偏好包（`shi-theme-pack-default.md`，一次性任务开箱直用） |
| `shi/protected/{workflow/roles,pack,tmp}/` | 团队级受保护流程、偏好包与临时任务单（开源导出自动排除） |
| `shi/private/{workflow/roles,pack,tmp}/` | 个人专属品牌/IP 偏好包（L1/L2，深度硬锁 ≤ 2 层）与临时任务单（开源导出自动排除） |
| `skill/theme-flow/SKILL.md` | 本业务流技能正本（按角色按需注入） |
| `config.toml` | 本业务流覆盖配置（叠加在 `ti/config.toml` 之上，声明四大严格门禁与 `require_artifacts_stages`） |
| `lib/` | 外部调研原料与取舍台账（非开源隔离区，开源导出永久排除） |
| `data/records/` | 本业务流只追加账本（不纳入开源导出） |

## 核心工作法（大白话速览）

1. **先锁母稿与白板、禁止跳过独立审核与 `S0–S6` 双联进度表**：S0–S1 由薄主控直连 `策划主美` 维护项目白板并锁定目标设备矩阵与标杆母稿；封版请用户拍板前过唯一 1 次 0 压缩只读自洽审（单套轻修/纯静态壁纸亦严禁跳过独立审核，须过 **S1 规格要点前置轻量核 + S6 合并目检合规终审**，含拆层则 **S3 独立目检 + S6 合规终审**），确认无规格打架与越界一刀切后凭落盘白板开工（满足 `require_artifacts_stages = ["做", "S2"]`）；开工按原生 **`S0–S6` 7 行表 A** 逐行不合并晒进度（纯静态壁纸 S4 原位标免禁删行，中大型任务附 `S2` A/B 车厢 与 `S5` C 车厢 表 B）。
2. **真 32 位透明拆层 + 跨端按需分流 + 并发与双通道语言**：需景深、视差、表盘组件或动态壁纸的项目在 S2/S3 用原生内置生图工具分批（生图单次批产 `≤ 5`；管理者并发遵循 `fa-ti-orchestrate` 默认 `≤ 5`、事件看板跨车次可至 `≤ 7`）产出真透明元件与无洞底图并做全单层目检（动态壁纸仅在 S5 免 PSD 直出原生格式）；纯单层静态桌面壁纸走全成品网格对照，**不强行拆层、不强加 Photoshop 多图层 PSD 封装**；AI 间内部协作用高密度电报体英文，对人保持中文大白话（`DAO-088`）。
3. **四大不可豁免严格门禁 + MPSC 加锁分工**：全单层棋盘格目检（`G-layer-contact-sheet`）、精确分母对账（`G-exact-denominator`）、零第三方商标原标（`G-no-third-party-trademark`）与 `sRGB` 色彩导出（`G-srgb-export`），严禁只看合图或拿抽样冒充全量；框架加锁期通用公共卡缺口统一走 `dao report-gap`，仅项目私有包走 `dao draft`。
4. **纯白交互验收台 `DAO-087` 主控亲验**：多套资产统一通过纯白浅色底本地 HTTP 验收台交付（PS 图层眼睛模拟、棋盘格拆检、分组筛选、批注自动落盘 `review_state.json`），交付前主控必亲看页面截图核 0 裂图与保存/批注闭环并确认在用户可见桌面浏览器或前端直显入口呈现（仅后台 `browser` 子体访问不算用户已看见）。

## 岗位编制表

| 岗位角色 | 所属维度 | `dao` 身份前缀示例 | 核心职责 |
| --- | --- | --- | --- |
| **薄主控 / 总监** | 薄主控 | `--role 总监 --name "总监·<名字>"` | 对齐设备与审美、维护白板、直连策划主美、复核门禁证据与改卡审批 |
| **策划主美** | 设计线（管想） | `--role 岗位 --name "策划主美·<名字>"` | 标杆母稿定调、四端安全区矩阵、一源多端 Art Direction 重排与昼夜 HUD |
| **分层制图** | 执行线 A（管做） | `--role 岗位 --name "分层制图·<名字>"` | 同模态批产、真 32 位透明拆层、无洞底图补绘与续聊定点返修 |
| **工程封装** | 执行线 B（管做） | `--role 岗位 --name "工程封装·<名字>"` | 按需 Mac 真 PS 无弹窗出 PSD、`sRGB` 强转、端格式封装与纯白验收台 |
| **质检合规** | 监督线（只读） | `--role 质检 --name "质检合规·<名字>"` | S1 白板自洽审、全单层棋盘格/静态网格目检、精确分母与商店红线终审 |

## 快速验证与日常命令

```bash
# 环境体检、卡库校验（含体积与正文审计）及开源隔离检查
dao --root "$DAO_ROOT" --flow theme-flow config
dao --root "$DAO_ROOT" --flow theme-flow check --prose-audit
dao --root "$DAO_ROOT" oss-check

# 高效一步选卡链与交回（以分层制图岗为例）
dao --root "$DAO_ROOT" --flow theme-flow --role 岗位 --name "分层制图·demo" \
  select-chain task=<T> cards='["dao-theme-01","fa-theme-layer-qa","shu-theme-native-layering"]' reason="透明元件拆层与底图补绘"
```
