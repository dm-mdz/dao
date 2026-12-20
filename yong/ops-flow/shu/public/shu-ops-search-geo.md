---
id: shu-ops-search-geo
layer: 术
mode: 创新
title: 全域搜索与自然流量增长术（Web SEO/pSEO、GEO、微信搜一搜、内容站内搜与ASO）
parent: [fa-ops-channel-compliance]
uses: [dao-ops-01]
roles: [搜索增长]
use_when: 面向出海Web站点、AI搜索（GEO）、微信小程序、国内内容平台或应用商店搭建自然搜索获客体系与技术体检时
not_when: 仅需付费买量投放、线下渠道合作或尚未确定任何具体产品与目标平台时
problem_types: ["迷信meta keywords或LLMS.txt等伪SEO浪费工时", "没过Information-Gain Gate批量生产同质化薄页被降权", "忽略2026-05 FAQ富结果退场或用子域名拆散主域权重", "漏交Bing/Brave索引导致ChatGPT和Claude无法收录引用", "用curl漏测JS动态渲染或小程序前置登录阻断mpcrawler", "出海目录提交一稿群发或Product Hunt违规拉upvote"]
preconditions:
  - 已通过目标产品的偏好包或白板锁清核心用户痛点、目标市场（出海Web / 应用商店 / 微信生态 / 国内内容平台）与主攻关键词意图
  - 已完成目标站点/小程序/商店页的只读技术基线体检（索引状态、渲染一致性或收录开关）
  - 明确遵循 fa-ops-channel-compliance 各平台反垃圾与防导流底线
lifecycle: 在用
version: 2
derived_from: 继承自 fa-ops-channel-compliance 并复用 dao-ops-01；融合 Google Search Central 官方基准、Information-Gain Gate、pSEO 6 打法、2026 GEO 索引映射、出海目录 3 铁律、微信搜一搜与 ASO 实战
---
# shu-ops-search-geo 全域搜索与自然流量增长术

## 原则

1. **先破 7 大伪 SEO 迷思 + 过 `Information-Gain Gate` 才准动笔**：坚决不为以下伪优化耗工时——`meta keywords`、凑“魔法字数”、靠 `LLMS.txt` 冲 Google 排名、为 AI 写割裂切块页、无实质更新伪改日期、把 E-E-A-T 当单一排名开关、对正常参数重复盲目恐慌（合理用 `canonical` 即可）。**硬门禁（Information-Gain Gate）**：撰写任何 SEO/GEO 页前必先查 SERP Top 5，**若写不出一句竞品没有的独家信息增量（一手实测数 / 真实交互工具 / 反常识对比），一律不准开写**。
2. **站点架构 3-Click 无孤页 + pSEO 子目录严优子域名**：核心转化与微工具页距首页点击深度 **`≤ 3`**，全站零无内链孤页；微工具与 pSEO 页面一律放**主域子目录（`/tools/*`）**集中权威，**严格优于子域名（`tools.*`）**。
3. **所见即所得渲染验真 + 2026-05 FAQ 富结果退场更新**：体检 Web DOM 与 Schema 必用真实渲染浏览器（严禁单凭 `curl` 源码下结论）；**2026-05 硬变更：Google 已正式退场 FAQ 富媒体结果**，不再为抢 FAQ 富展示投入工时，聚焦 `SoftwareApplication`/`HowTo`/`Product` 等真实可验证 Schema。
4. **按目标生态选段执行，零付费 SaaS 强绑定**：优先免费官方基线（Google Search Console、Bing Webmaster、微信搜索配置、内容创作者后台与商店后台）；未公开平台系数一律明标 `[未核实]`。
5. **高外链杠杆与护城河优先**：内容排期优先高外链实证倍率格式（**数据合集/原创研究 `4.25x` > 专业术语表 `1.47x` > 交互微工具 `1.38x`**）；pSEO 严守 5 级护城河，低质薄页主动 `noindex`。

## 执行清单

1. **排伪 SEO 并过 `Information-Gain Gate`**：查 SERP Top 5 锁定独家信息增量，无增量不开写；优先排期数据合集（`4.25x`）/ 术语表（`1.47x`）/ 交互微工具（`1.38x`）
2. **落地 Web SEO 5 级优先序、3-Click 架构与 pSEO 6 打法**：按「抓取索引 → 技术底座 → On-Page → 内容/微工具 → 权威外链」提权排名 `8–20` 位页；保点击深度 `≤ 3` 零孤页、走 `/tools/*` 子目录；选配 pSEO 6 打法与 5 级护城河，渲染浏览器验 `SoftwareApplication`/`HowTo`/`Product` Schema（弃投 FAQ 富结果）
3. **部署 GEO / AI 索引映射与 3 类 Bot 策略**：出海站双交 Google 与 **Bing Webmaster**（Bing 喂 ChatGPT，Brave Search 喂 Claude）；`robots.txt` 精准区分搜索发现/用户实时触发/模型训练 3 类 Bot；按 Princeton GEO 排序写正文并 `n=3–5` 抽样测引用率
4. **执行出海目录提交 3 铁律**（出海适用）：先建 `/alternatives/*` 与 `/templates/*` 承接页 → 按目录受众重写定位（禁一稿群发）→ Product Hunt 类抢前 2 小时冷启、重评论质量、只求真实 `feedback` 禁拉 `upvote`
5. **落地微信小程序「微信搜一搜」五铁律与命名标签**（小程序适用）：名称 = **核心功能词 + 独占短品牌词**，后台配官方“服务”类目与标签；`sitemap.json` 放行公开页 → 禁首页前置登录阻 `mpcrawler` → 用原生 `<navigator>` → 禁核心收录页塞 `web-view` → 动态 `wx.setNavigationBarTitle` + `submitPages` 主动推送
6. **执行国内内容站内搜六位埋词与商店 ASO**（按需适用）：封面 OCR / 标题 / 前 100 字 / 场景长尾 / 细分 Tag / 置顶评自然埋词（互动系数 `[未核实]`）；App 按 Challenger 6 维评分卡区分 Apple 与 Google Play 机制

## AI 做不到的

登录用户私有 Search Console、Bing Webmaster、微信小程序或应用商店后台修改线上配置、签署第三方外链合作，以及在关键词方向冲突时拍板商业优先级，必须由用户本人操作或拍板。

## 做法

### 一、pSEO 6 大微工具高频打法与 5 级护城河

- **6 大高频打法**：① `Templates`（可直接套用模板页）；② `[X] to [Y]`（跨平台格式转换页）；③ `[X] vs [Y]`（客观竞品/方案对比页）；④ `[X] for [Y]`（细分职业场景页）；⑤ `Glossary`（专业术语/色号表）；⑥ `Directory`（可筛选资源库）。配合 Hub-and-Spoke 主题簇内链与 `/tools/*` 子目录集中权重。
- **5 级护城河（由强到弱）**：`1. 自有独家数据 > 2. 产品衍生数据 > 3. 众包实测数据 > 4. 多源聚合计算 > 5. 纯 AI 改写（禁做，直接触发 Scaled Content Abuse）`。

### 二、GEO / AI 搜索底层索引、Bot 分流与实证排序

| 维度 | 硬核实操规则 | 避坑提醒 |
| --- | --- | --- |
| **AI 索引映射** | **Bing 索引喂 ChatGPT，Brave Search 喂 Claude**；出海站必同时提交 Google + Bing Webmaster 与完整 Sitemap | 只看 Google 忽略 Bing 会让 ChatGPT 搜索完全失明 |
| **3 类 Bot 精确分流（`robots.txt`）** | ① 搜索发现（`OAI-SearchBot`/`PerplexityBot`，建议放行）；② 用户实时触发（`ChatGPT-User`/`Claude-User`，建议放行）；③ 模型训练（`GPTBot`/`ClaudeBot`，按版权策略管控） | 一刀切屏蔽全部 AI Bot 会同时切断实时搜索引用流量 |
| **Princeton GEO 实证排序** | **引专家观点 `+41%`**、**实数统计 `+31%`**、清晰结论前置段落与对比表；**关键词堆砌 `-8%`（负收益）** | 盲堆关键词与写 `LLMS.txt` 无效且反伤引用；核心词按 `n=3–5` 多次抽样验引用率 |

### 三、四大搜索生态杠杆、出海目录 3 铁律与 ASO 双端红线

- **微信搜一搜五铁律 + 命名标签**：① 名称用「核心功能词 + 独占短品牌词」，后台配官方“服务”类目与精准标签；② `sitemap.json` 放行公开页；③ 严禁首页前置登录拦死 `mpcrawler`；④ 跳转用原生 `<navigator>` 且禁把核心收录页塞进 `web-view`；⑤ 动态调 `wx.setNavigationBarTitle` + `submitPages` 主动推送。
- **出海目录提交 3 铁律**：① 先备齐 `/alternatives/*` 与 `/templates/*` 承接页再交目录；② 按不同目录受众重写标题与定位，**严禁一稿群发**；③ Product Hunt 类发布抢上线前 2 小时冷启，**评论质量权重大于点赞数**，只求真实 `feedback` 严禁拉 `upvote`。
- **内容站内搜**：封面 OCR / 标题 / 前 100 字 / 场景长尾 / 细分 Tag / 置顶评自然埋词，配深度评论与收藏完读。
- **ASO 双端差异**：**Apple** 仅索引 `Title(30)` + `Subtitle(30)` + 隐藏 `Keyword(100 字符英文逗号无空格不重复)` + 截图大字（长描不索引）；**Google Play** 索引 `Title(30)` + `短描(80)` + `长描(4000，核心词 2%–3%)` 且 **Android Vitals 硬门槛**（崩溃 `> 1.09%` 或 ANR `> 0.47%` 拖垮曝光）；按 Challenger 6 维评分卡（视觉 25%、标题副标题 20%、评分评论 20%、描述 15%、新鲜度 10%、转化 10%）执行。

## 做到什么算好

- 目标生态抓取与索引 100% 畅通、点击深度 `≤ 3` 零孤页、0 伪 SEO 浪费、0 反垃圾处罚；核心长尾词在 Google / AI 搜索 / 微信搜一搜 / 内容站内搜曝光与点击持续同口径上升。

## 为什么成立

各搜索生态底层机制截然不同（Bing/Brave 喂主流 AI、`mpcrawler` 怕登录墙、Google 已退场 FAQ 富结果且严打无增量薄页）。守住信息增量、子目录权重与精确索引映射，才能把工时沉淀成长期被动流量。

## 什么现象说明它可能错了

- 上线数周 GSC/Bing 或微信搜一搜收录为 0：查是否误加 `noindex`、登录墙挡 `mpcrawler`、`web-view` 包核心页或漏交 Bing Sitemap。
- pSEO 铺页后全站流量反跌：未过 `Information-Gain Gate` 触发反垃圾降权，立即 `noindex` 薄页补独家数据或真工具。
- 还在给 FAQ 富结果堆 Schema 或一稿群发出海目录零转化：未按 2026 硬更新与目录 3 铁律整改。

## 来源与继承

- 挂在 `fa-ops-channel-compliance` 下，复用 `dao-ops-01`，由 `搜索增长` 岗按生态选段执行。
- 与 `shu-ops-free-tool-loop`（微工具母版）及 `shu-ops-copy-social`（独占短品牌词全网同名）协同闭环。
