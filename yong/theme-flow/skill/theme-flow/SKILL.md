---
name: theme-flow
description: "全设备视觉皮肤与主题流（theme-flow）dao 0.2.1 业务流技能，承接体层 ti/ 通用规矩，覆盖穿戴手环/手表、移动手机/平板与桌面主题壁纸，按角色按需注入（全员 / 岗位 / 质检 / 车次统筹 / 总监）。"
---

# 全设备视觉皮肤与主题流（theme-flow）业务流技能

> 跨业务通用的「想 / 做 / 自我进化」三要素、3×3 偏好包继承、两块表水位与单 Bot 动态换班、开工设计依据与反裁剪铁律（`DAO-059`）、白板封版前唯一 0 压缩只读自洽审（`DAO-060`）、直接核实视觉/产物与自查清零（`DAO-062`）、禁止跳过独立审核与 3 类零行为免审（`DAO-083`）、交付前主控亲验可见可用（`DAO-087`）、并发矩阵 `fa-ti-orchestrate` 与 AI 间电报体英文（`DAO-088`）、框架加锁 MPSC 分工与批写分离规矩，统一以体层 `README.md` 与 `ti/skill/dao/SKILL.md` 为正本；本文件仅记录 `theme-flow` 专属执行要点。

所有路径均通过 `${DAO_ROOT}` 与本机配置变量（如 `${THEME_WORK_DIR}`、`${PHOTOSHOP_APP}`）派生，严禁硬编码本机绝对路径或写入密钥；无私有 IP 偏好包时自动回落至 L0 公共默认包（`shi-theme-pack-default`），纯净本机即可开工。

## 全员

1. **目录与读卡入口**：总流程势在 `shi/public/workflow/shi-theme-workflow.md`，岗位总纲在 `shi/public/workflow/roles/shi-theme-team.md`；一次性项目直走 L0 公共默认包（`shi-theme-pack-default`），长期品牌/IP 系列按 `private > protected > public` 与 `L2 > L1 > L0` 加载偏好包；临时任务单放 `shi/private/tmp/`。
2. **标准命令链与四大不可豁免门禁**：调用 `dao` 必须带 `--root "$DAO_ROOT" --flow theme-flow --role <角色> --name "<岗位>·<名字>" --model "<当前模型>"`，优先用 `select-chain` 一次选齐四层卡链、`finish` 一步带实证交回。本流 `[gate].strict_no_waive` 硬拦四项门禁：
   - `G-layer-contact-sheet`（多图层走全单层棋盘格 Contact Sheet 目检；纯静态单层壁纸走全成品网格分流）
   - `G-exact-denominator`（按磁盘实存文件核对精确分母 `done/total`，严禁抽样冒充全量）
   - `G-no-third-party-trademark`（预览图与工程零第三方注册商标原标、免费商用字体、禁违规能耗词）
   - `G-srgb-export`（跨端成片与多图层 PSD 统一转为 `sRGB IEC61966-2.1`）
3. **开工设计文件门禁与反一刀切**：`[gate].require_artifacts_stages = ["做", "S2"]`，进入做阶段/S2 必附已拍板的视觉与设备规格白板正本；所有四端合规规则严格按勾选目标设备查表生效，真 Photoshop 多图层 PSD（`qi-theme-mac-psd`）仅用于需交付多图层 PSD 的商店/表盘目标，绝不强加给纯桌面壁纸。

```bash
# 1) 策划主美（S1 锁母稿与四端安全区白板）
dao --root "$DAO_ROOT" --flow theme-flow --role 岗位 --name "策划主美·<名>" --model "<模型>" \
  select-chain task=<T> cards='["dao-theme-01","fa-theme-store-compliance","shu-theme-ui-hud"]' reason="锁定母稿与设备安全区白板"

# 2) 分层制图（S2 同模态批产与真32位透明拆层）
dao --root "$DAO_ROOT" --flow theme-flow --role 岗位 --name "分层制图·<名>" --model "<模型>" \
  select-chain task=<T> cards='["dao-theme-01","fa-theme-layer-qa","shu-theme-native-layering"]' reason="分车厢产出透明元件与无洞底图"

# 3a) 工程封装（S5 跨端 sRGB 封装 + 纯白交互验收台）
dao --root "$DAO_ROOT" --flow theme-flow --role 岗位 --name "工程封装·<名>" --model "<模型>" \
  select-chain task=<T> cards='["dao-theme-01","fa-theme-store-compliance","shu-theme-ui-hud","qi-theme-review-page"]' reason="sRGB封装与纯白验收台"

# 3b) 工程封装（仅当目标商店/表盘需交付真多图层 PSD 时按需选用）
dao --root "$DAO_ROOT" --flow theme-flow --role 岗位 --name "工程封装·<名>" --model "<模型>" \
  select-chain task=<T> cards='["dao-theme-01","fa-theme-layer-qa","shu-theme-native-layering","qi-theme-mac-psd"]' reason="Mac真Photoshop批产规范PSD"

# 4) 质检合规（独立 0 压缩只读全单层与合规终审）
dao --root "$DAO_ROOT" --flow theme-flow --role 质检 --name "质检合规·<名>" --model "<模型>" \
  select-chain task=<T> cards='["dao-theme-01","fa-theme-layer-qa","fa-theme-store-compliance"]' reason="全单层目检与商店红线终审"
```

## 岗位

1. **物理目录独占与同套续聊返修**：`策划主美` 独占写白板与设计规范、`分层制图` 独占写原图与单层素材、`工程封装` 独占写脚本/PSD/端包与验收台；同套补产与质检打回返修必须续聊原制图会话并投喂标杆母稿作同模态参考，严禁盲生偏风或越界改他人目录。
2. **原生透明分层优先、遇风控即停**：批量拆层优先原生内置生图工具（单次生图并发 `≤ 5`）产出真 `32-bit ARGB` 透明 PNG 与无洞底图；网页工具遇反机器人风控立即停手上报，绝不绕过或硬闯。
3. **一步交回带精确分母**：交付前核清像素占比（拦截 `< 0.3%` 碎点废层）、中文实图语义命名、`sRGB` 配置、验收台 0 裂图与精确 `done/total`，备齐门禁 `evidence.*` 调 `dao finish` 回报清晰三栏（做了什么 / 挂了什么 / 需拍板什么）。

## 质检

1. **物理只读不改图 + 禁止跳审与分档质检**：`质检合规` 严禁修改任何图片、PSD 或配置文件，且**单套微调/纯静态壁纸亦严禁跳过独立审核**——① **中大型任务三道独立审**：S1 白板封版前唯一 1 次 0 压缩只读规格自洽审 → S3 全单层冷盲目检 → S6 商店合规终审；② **小型任务（单套轻修/少量纯静态壁纸）**：S1 规格要点前置轻量核 + S6 合并目检与合规终审（若小型任务含透明拆层，则 S3 独立目检 + S6 合规终审），均按 `shu-ti-blind-review` 分级裁决（P0 限 2 轮/P1 第 3 轮交总监）。
2. **全单层目检 + 合规红线零放松标准**：多图层项目（含表盘/手机景深/动态壁纸）必查全单层棋盘格 Contact Sheet（拦 `< 0.3%` 碎点、盲命名、半截腰斩、前景断绳穿帮、未补洞底图），纯静态壁纸查全成品网格与安全区叠框；逐条核销精确 `done/total`、WCAG AA、零第三方原标与 `sRGB` 实证，落 `dao review`；严禁推翻用户已拍板的主观画风审美。

## 工头

1. **仅大型任务启用车次统筹、并发守 `fa-ti-orchestrate` + 单 Bot 自主换班**：
   - 单套轻修或少量静态壁纸不启用车次统筹，但严禁跳过独立审核（须过 S1 规格要点前置轻量核 + S6 合并目检合规终审，含拆层则 S3+S6，仅 3 类零行为变更免审，遵体层 `DAO-059`/`DAO-083` 要求）。
   - 多套全家桶或大批量透明拆层由车次统筹按套系与场景零重叠拆车厢（管理者并发遵循 `fa-ti-orchestrate`：默认 `≤ 5`、事件看板跨车次可至 `≤ 7`，生图单次批产上限 `≤ 5` 仍守 `shu-theme-native-layering`；AI 间内部协作用高密度电报体英文，对人保持中文大白话，见 `DAO-088`；动态壁纸在 S2/S3 仍须拆层目检、仅在 S5 免 PSD）。
   - 两块表水位与单 Bot 自主动态换班统一以体层 `ti/skill/dao/SKILL.md` 及 `shu-ti-wave-foreman` 为正本，在整套自然边界切换会话，仅同卡点连换 `≥ 2` 次卡死或需换模型时停工上报。
2. **不改资产、严守门禁收口**：严禁替制图岗改图或改设计白板，收齐精确分母与三栏回报后交独立 `质检合规` 验收。

## 总监

1. **直连策划主美、维护白板、`S0–S6` 开工双联进度表与独立核验**：想阶段直连 `策划主美` 维护项目白板，按体层 `DAO-060` 触发 S1 封版前唯一 0 压缩只读自洽审（小型任务为 S1 规格要点前置轻量核）后呈用户拍板锁正本；交付前按体层 `DAO-062` 与 `DAO-087` 亲自实查精确分母 `done/total`、纯白验收台在用户可见桌面浏览器/直显入口实际呈现且 0 裂图、保存/批注闭环可用（仅后台 `browser` 子体访问不算用户已看见）与四大门禁证据。开工与跨大阶段须晒原生双联表（禁刷屏）：
   - **表 A（`S0–S6` 逐行 7 行严禁合行，格内 `1. 2. 3.` 编号写清动作与固定审计位）**：依次展开 `S0 立项选端`、`S1 母稿白板`（锁点① + 0 压缩自洽审；小型任务为规格要点前置轻量核）、`S2 分车厢批产拆层`（`require_artifacts_stages=S2`）、`S3 全单层目检`（`G-layer-contact-sheet` + `G-exact-denominator`；纯静态小型任务归入 S6 合并审，含拆层则在 S3 独立目检）、`S4 跨端重排 HUD`（WCAG AA + 无原标；纯静态壁纸原位标「免」禁删行）、`S5 按端封装验收台`（`G-srgb-export` + `qi-theme-review-page` 0 裂图）、`S6 合规终审结案`（`G-no-third-party-trademark` + 四门禁全绿，纯静态小型任务合并目检与合规终审）。
   - **表 B（中大型多套任务或全家桶紧随附；单套微调/少量静态壁纸免表 B）**：① **`S2` A 车厢多图层透明拆层（含动态壁纸）**（表盘/手机景深/动态壁纸拆 32 位透明元件与无洞底图）；② **`S2` B 车厢纯单层静态壁纸**（不强拆层，叠安全区框出全成品网格，与 A 车厢并行）；③ **`S5` C 车厢按端工程封装**（商店/表盘需 PSD 端走 `qi-theme-mac-psd` 强转 sRGB，纯桌面静态与动态壁纸端免 PSD 直出 `.deskthemepack`/`.heic`/WE 原生资产并汇总纯白验收台）。
2. **先审后批与开源红线**：框架加锁期通用公共卡缺口统一走 `dao report-gap`、仅项目私有包走 `dao draft`，绝不直改规则；收官核验 `dao check --prose-audit`（0 错 0 警）与 `dao oss-check`（`findings=0`），绝不私自切换模型。
