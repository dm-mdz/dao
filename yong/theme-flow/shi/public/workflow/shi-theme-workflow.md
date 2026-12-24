---
id: shi-theme-workflow
layer: 势
mode: 固定
title: 全设备视觉皮肤与主题生产通用工作流（S0–S6：白板封版自洽审、透明拆层、全单层目检与按端封装）
parent: []
uses: [shi-ti-lead, shi-ti-base-roles, dao-theme-01, fa-theme-layer-qa, fa-theme-store-compliance, shu-theme-native-layering, shu-theme-ui-hud, qi-theme-mac-psd, qi-theme-review-page]
use_when: 任何穿戴手环/手表表盘、手机/平板主题与图标包、桌面主题与壁纸或跨端视觉皮肤全家桶项目的端到端生产与交付
not_when: 软件工程开发（走 code-flow）；长篇小说写作（走 novel-flow）；长视频剪辑配音成片（走 video-flow）
problem_types: ["未锁设备安全区就盲目批量生图", "只看合图跳过全单层棋盘格目检", "拿单端规范一刀切强加给纯桌面壁纸", "白板未做自洽核验导致多端返工", "提审才发现第三方原标或色域偏灰"]
preconditions:
  - 已明确本次目标设备清单、套系数量与生效偏好包（一次性小型任务走 L0 公共默认包；固定 IP 系列走 L1/L2 偏好包）
  - 已加载 yong/theme-flow/skill/theme-flow/SKILL.md 与体层通用规则
lifecycle: 在用
version: 4
derived_from: shi-theme-workflow v2；v3（DAO-088）补 DAO-087 交付前主控亲验可见可用与 DAO-088 并发（默认 <=5 / 看板 <=7，生图批产仍守 <=5）及 AI 间电报体指针；v4（DAO-131）清零自造黑话、统一第X车次与A/B/C车厢命名、对齐三层分支与按分级裁决
---
# shi-theme-workflow 全设备视觉皮肤与主题生产通用工作流（S0–S6）

## 交互时序图

```mermaid
sequenceDiagram
    participant U as 用户
    participant L as 薄主控
    participant Art as 策划主美（设计线）
    participant Layer as 分层制图（执行线A）
    participant Pkg as 工程封装（执行线B）
    participant QC as 质检合规（0压缩只读）
    participant DAO as 体层 dao 工具与规则库

    U->>L: 提出设备清单、套系目标与风格意图（S0）
    L->>DAO: 加载 shi-theme-pack-default 或专属包并建项目白板
    L->>Art: 直连共创母稿、四端安全区与规格矩阵（S1）
    Art->>DAO: 查 fa-theme-store-compliance 与 shu-theme-ui-hud 定设计白板
    Art-->>L: 提交母稿定调与设备规格白板（未封版）
    L->>QC: S1 白板封版前触发唯一 1 次 0 压缩只读自洽审
    QC-->>L: 核验规格无冲突、无越界一刀切后返回结论
    L->>U: 呈交母稿与白板请拍板锁正本（锁点 1）
    U-->>L: 拍板锁定进入做阶段
    L->>Layer: 附白板文件开工（S2，过 require_artifacts_stages）
    Layer->>DAO: 入口 dao-theme-01 + shu-theme-native-layering 分车厢产图拆层
    Layer-->>L: 交付全量单层 PNG / 无洞底图与精确分母
    L->>QC: 整车次产出后独立冷盲全单层目检（S3，按分级裁决：P0限2轮/P1第3轮交总监）
    QC->>DAO: 走 fa-theme-layer-qa 与 shu-ti-blind-review 落 dao review
    QC-->>L: 核销 Contact Sheet 与精确分母 done/total
    L->>Art: 按所选设备重排构图与昼夜 HUD/AOD（S4）
    Art->>DAO: 走 shu-theme-ui-hud 与 fa-theme-store-compliance 输出端上预览
    L->>Pkg: 按端封装工程并启纯白验收台（S5）
    Pkg->>DAO: 按需跑 qi-theme-mac-psd 与 qi-theme-review-page
    Pkg-->>L: 交付验收台链接、sRGB 产物与目标格式包
    L->>QC: 终审商店合规、0裂图与双门禁证据（S6）
    L->>U: 呈交纯白验收台与合规包结案，沉淀规则进 DAO
```

## 执行流程图

```mermaid
flowchart TD
    S0["S0 立项选端选包：勾选四类设备 + 选 L0/L1/L2 包 + 建白板【阴】"] --> S1["S1 母稿与安全区设计：标杆母稿 + fa-theme-store-compliance 规格矩阵【阳】"]
    S1 --> S1C["S1 封版前唯一自洽审：0压缩只读核验设备规格与反一刀切【阴】"]
    S1C --> G1{"用户是否拍板锁母稿与白板？"}
    G1 -->|"未拍板"| S1
    G1 -->|"已拍板（锁点1）"| S2B{"本车次是否需透明分层/景深/表盘组件？"}
    S2B -->|"需要分层"| S2A["S2 分车厢拆层：入口 dao-theme-01 + shu-theme-native-layering（生图批产<=5/管并发见fa-ti-orchestrate）【阳】"]
    S2B -->|"纯单层静态壁纸"| S2S["S2 静态批产：同模态参考分车次产高分母稿（不强行拆层）【阳】"]
    S2A --> S3["S3 独立全量目检：fa-theme-layer-qa（棋盘格全单层 或 静态成品网格 + done/total）【阴】"]
    S2S --> S3
    S3 --> G2{"客观硬伤是否清零（按分级裁决：P0限2轮/P1第3轮交总监）？"}
    G2 -->|"有硬伤"| S2A
    G2 -->|"清零通过"| S4["S4 跨端重排与昼夜HUD：shu-theme-ui-hud（Art Direction + WCAG AA + 无商标图标）【阳】"]
    S4 --> S5B{"目标端是否要求交付多图层PSD？"}
    S5B -->|"需真PSD（商店/表盘等）"| S5P["S5A 真PS无弹窗封装：qi-theme-mac-psd（sRGB强转）+ 目标格式打包【阴】"]
    S5B -->|"纯桌面静态或动态壁纸等"| S5D["S5B 按端直出：sRGB导出 + Win/Mac/WE原生格式打包（不强加PSD）【阴】"]
    S5P --> S5R["S5C 纯白交互验收台：qi-theme-review-page 本地HTTP与0裂图核验【阴】"]
    S5D --> S5R
    S5R --> S6["S6 合规终审与结案：fa-theme-store-compliance 全红线核验 + 交付归档【阴】"]
```

## 原则

1. **先想后做、S1 封版自洽审、禁止跳审与 `S0–S6` 开工双联表**：
   - S0–S1 属「想」阶段，薄主控直连 `策划主美` 维护项目白板，锁清目标设备矩阵、标杆母稿、昼夜 HUD 与交付形态；**白板封版请用户拍板前，安排唯一 1 次全新 0 压缩只读 `质检合规` 做规格自洽审**（只查四端安全区冲突、未核实上限、错配一刀切与漏项，不评主观审美），过审后请用户拍板锁点 1，凭落盘白板开工（满足 `[gate].require_artifacts_stages = ["做", "S2"]`）。
   - **禁止跳过独立审核**：单套微调或少量纯静态壁纸不启用车次统筹，但仍严禁跳审——须过 **S1 规格要点前置轻量核**，纯静态壁纸在 **S6 合并目检与合规终审**（若含透明拆层则 **S3 独立目检 + S6 合规终审**）。
   - 开工与跨大阶段晒**表 A（按 `S0–S6` 逐行 7 行禁合行，格内 `1. 2. 3.` 编号写清动作与固定审计位；纯静态壁纸 S4 原位标免禁删行）**，中大型多套任务紧随附**表 B（`S2` A 车厢多图层拆层含动态壁纸 / `S2` B 车厢纯单层静态壁纸 / `S5` C 车厢按端封装）**。
2. **一源多端按需分流，严禁跨端一刀切**：
   - S2/S3 区分「多图层透明元件类（含表盘/手机景深/动态壁纸，全单层棋盘格 Contact Sheet 目检）」与「纯单层静态壁纸类（全成品网格 + 安全区叠框，不强拆层）」；
   - **S5 真 Photoshop 多图层 PSD 封装（`qi-theme-mac-psd`）仅适用于商店/表盘等明确要求交付多图层 PSD 的目标**，绝不强加给纯桌面静态壁纸或无需 PSD 的动态壁纸（动态壁纸在 S2/S3 仍须拆层目检，仅在 S5 免 PSD 直出 `.deskthemepack`、`.heic` 或 Wallpaper Engine 资产）；
   - 四类设备合规红线严格按 `fa-theme-store-compliance` 勾选端查表生效。
3. **阴阳解耦与四大不可豁免门禁**：全单层目检（`G-layer-contact-sheet`）、精确分母（`G-exact-denominator`）、零第三方商标原标（`G-no-third-party-trademark`）与 `sRGB` 导出（`G-srgb-export`）归阴类硬门禁兜底；母稿画风、透明拆层构图与昼夜 HUD 美术归阳类，从入口锚点 `dao-theme-01` 动态选卡发挥创意。
4. **整车次收口冷盲质检（按 `shu-ti-blind-review` 分级裁决：P0 限 2 轮，P1 第 3 轮交总监，P2 放行）、并发与交付前亲验**：制作方完成整车次自检后由全新 0 压缩 `质检合规` 独立验真，只拦客观硬伤与合规红线，严禁推翻用户已拍板的美术审美；管理者并发遵循 `fa-ti-orchestrate`（默认 `≤ 5`、事件看板跨车次可至 `≤ 7`，生图单次批产上限仍守 `shu-theme-native-layering`），AI 间内部协作用电报体英文、对人中文大白话（`DAO-088`）；交付前主控必按 `DAO-087` 亲看验收台截图核 0 裂图与保存/批注闭环并确认在用户可见桌面浏览器/直显入口呈现。

## 执行清单

1. **S0 立项选端选包**：对齐目标设备、套系体量与版权红线，加载 `shi-theme-pack-default`（L0）或专属 L1/L2 包并建项目白板
2. **S1 母稿与安全区锁点**：产出标杆母稿与设备规格矩阵，过唯一 1 次 0 压缩只读自洽审后交用户拍板锁正本
3. **S2 批产与透明拆层**：携带白板正本开工，按需走 `shu-theme-native-layering` 分车厢（生图单次批产 `≤ 5`，管并发守 `fa-ti-orchestrate` 默认 `≤ 5`/看板 `≤ 7`）产出真 32 位透明元件与无洞底图（纯静态壁纸不强拆层）
4. **S3 全单层目检与分母对账**：走 `fa-theme-layer-qa` 核验棋盘格 Contact Sheet（或静态成品网格）与精确 `done/total`，按 `shu-ti-blind-review` 分级裁决清零硬伤（P0 限 2 轮/P1 第 3 轮交总监，P2 记账放行）
5. **S4 跨端重排与昼夜 HUD**：走 `shu-theme-ui-hud` 按端执行 Art Direction 重排、WCAG AA 对比度适配与无商标图标制作
6. **S5 按端封装与纯白验收台**：需 PSD 端跑 `qi-theme-mac-psd`（不适用端直出原生格式），统一启 `qi-theme-review-page` 按 `DAO-087` 在用户可见桌面浏览器/直显入口实机核验 0 裂图与保存/批注闭环
7. **S6 商店合规终审与结案**：按 `fa-theme-store-compliance` 核清四大严格门禁证据交付用户，按需沉淀规则进 `dao`

## AI 做不到的

拍板标杆母稿审美定调、确认品牌/IP 版权归属与营业执照等原创资质、决定主观视觉取舍，以及登录各厂商主题商店后台完成实名提交，必须由用户本人决定或操作。

## 做法

### S0–S6 阶段与阴阳门禁速查表

| 阶段 | 主责岗位 | 阴/阳 | 精确卡号或阳类锚点 | 放行硬门禁 |
| --- | --- | --- | --- | --- |
| **S0 立项选包** | 薄主控 + 策划主美 | 阴 | `shi-theme-pack-default`（或 L1/L2 包） | 设备清单与白板就位 |
| **S1 母稿白板 + 自洽审** | 策划主美 → 质检合规 | 阳+阴 | `fa-theme-store-compliance`、`shu-theme-ui-hud` | 0 压缩自洽审 + 用户拍板 |
| **S2 批产拆层** | 分层制图（大型任务加车次统筹） | 阳 | 入口 `dao-theme-01`（目的：拆层补底）+ `shu-theme-native-layering` | 白板正本入参 + 生图批产 `≤ 5` / 管并发见 `fa-ti-orchestrate` |
| **S3 全单层目检** | 质检合规（纯只读） | 阴 | `fa-theme-layer-qa`、`shu-ti-blind-review` | `G-layer-contact-sheet`、`G-exact-denominator` |
| **S4 跨端重排 HUD** | 策划主美 + 分层制图 | 阳 | 入口 `dao-theme-01`（目的：跨端 HUD）+ `shu-theme-ui-hud` | WCAG AA + 无商标原标 |
| **S5 按端封装验收台** | 工程封装 | 阴 | 按需 `qi-theme-mac-psd` + `qi-theme-review-page` | `G-srgb-export` + 0 裂图 |
| **S6 合规终审结案** | 质检合规 + 薄主控 | 阴 | `fa-theme-store-compliance` | `G-no-third-party-trademark` + 四门禁全绿 |

## 做到什么算好

- 从 S0 到 S6 一次跑通，无未锁白板盲生图、无跨端一刀切内耗、无单层穿帮漏网，四大严格门禁全附真实一手证据。
- 主控按 `DAO-087` 亲验纯白交互验收台桌面可见呈现与交互落盘无异常后，用户在验收台直观确认全部 `done/total` 资产，对应端工程与合规包即可直接进入提审或装机使用。

## 为什么成立

视觉皮肤生产跨美术与工程两界：S1 封版前加唯一一次 0 压缩自洽审能把规格打架拦在批产前，S3 全单层棋盘格目检堵死透明废层，S5 按需分流避免给桌面壁纸硬套 PSD 负担，全链路低摩擦且稳交付。

## 什么现象说明它可能错了

- 未锁白板或未过 S1 自洽审就开始大批量生图：违背先想后做与 `require_artifacts_stages`，立即停产补齐。
- 做纯桌面动态/静态壁纸也被强制拉起 Photoshop 出多图层 PSD：违背 S5 按需分流，立即纠偏。
- 跳过全单层棋盘格检查直接封装提审：违背 `G-layer-contact-sheet`，立即打回补检。

## 来源与继承

- 全设备视觉皮肤与主题流总流程根势（`parent: []`），下挂 `shi-theme-team` 与 `shi-theme-pack-default`（L0）。
- 承接体层 `shi-ti-lead`、`shi-ti-base-roles`，串联本流全部道/法/术/器种子卡，落位 `yong/theme-flow/shi/public/workflow/`；v3（`DAO-088`）补 `DAO-087` 主控亲验可见可用与 `DAO-088` 并发/电报体指针。
