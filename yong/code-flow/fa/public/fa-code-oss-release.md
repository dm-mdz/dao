---
id: fa-code-oss-release
layer: 法
mode: 固定
title: 跨平台开源发布、双许可防套皮、确定性脱敏与 R1 零证书 CI/草稿发版法
parent: [dao-code-hygiene]
uses: [fa-ti-oss-export, qi-ti-oss-gate, qi-code-build-gates]
roles: [发布, 架构]
use_when: 双仓跨平台软件项目设计双许可与商标边界、编写白名单脱敏导出脚本、配置零证书 CI/草稿发版或执行公网开源发版时
not_when: 纯闭源内部项目（无公网仓）；或仅做内部四端正式签名打包与真机交付（见 fa-code-release-clean）
problem_types: ["改完直推公仓未先私仓狗食", "宽松开源客户端被闭源套壳上架商店", "团队号包名图标单号或三方测试私钥泄露", "把签名证书传上云CI或放弃自动化", "频繁撤审重提触发商店风控"]
preconditions:
  - 已明确私有主仓与公网开源仓边界及当前发版节奏
  - 具备单向白名单导出脚本、dao oss-check 与仓外独立编译环境
  - 许可策略、商标保留与公网推送放行权已与用户对齐
lifecycle: 在用
version: 3
derived_from: 基于跨平台双仓开源实战闭环；v2（DAO-145）补入仓第三方依赖许可防传染与锁文件精确哈希固定规则
---
# fa-code-oss-release 跨平台开源发布、双许可防套皮、确定性脱敏与 R1 零证书 CI/草稿发版法

## 原则

1. **双仓节奏与商店解耦**：日常改动仅推私仓并先本机热更狗食，**未经用户显式放行严禁直推公网开源仓**；开源发版与应用商店提审按需解耦（防频繁撤审重提触发风控），版本号互不绑死。
2. **私仓零破坏 + 导出期确定性脱敏与独立编译**：私仓原样留官方签名、包名与品牌图标（不破日常 Archive/热更）；单向白名单导出脚本自动完成 4 项脱敏：① 剥官方 Team ID/Bundle ID 并附 `Local.xcconfig.example`（`.gitignore` 排真实配置）；② 纯脚本产同尺寸**无 Alpha（Opaque RGB）中性占位图标**并验与官方图标 **SHA-256 零重叠**；③ 剥注释内内部单号并刷新冻结校验哈希；④ 剔三方子模块 `tests/`/`example/`/`NEWS` 中测试私钥与本机路径；导出树必附离线依赖脚本，确保 0 私有依赖可独立编通。
3. **双许可防套皮 + 商标物理隔离**：宿主/驱动/协议用宽松许可（如 `Apache-2.0`），商店客户端目录单置完整官方 `FSF GPL-3.0` 全文（禁删节），主机构建脚本导出时剥离客户端块防许可污染；第三方可审计、提 PR 与个人账号自编自用，禁未经版权方书面许可闭源套壳上架商店（版权方保留官方商店独立分发权）；`NOTICE`/`README` 明确商标与官方图标保留所有权利并列三方组件。
4. **日常 CI 与发版解耦 + R1 零证书草稿发版**：① `ci.yml` 全程 `permissions: contents: read`、**全文 0 `secrets.`、0 `pull_request_target`、仅用官方核心 Actions（0 三方 Marketplace Action）**；`ctest` 按 `test/` 存在性门控兼容公私仓；跨版 SDK 托管机运行时动态自适应部署目标不改仓库正本；无头 VM 排强硬件编解码用例并清桌面环境变量；② `release.yml` 仅 `v*` tag 或 `workflow_dispatch` 触发，建 `--draft` 草稿 Release，**上传前强验 `isDraft == true` 拒改已发版**，用 `${{ github.token }}` 鉴权（保持 0 `secrets.`）；云端只出无证书/无驱动产物（Linux `.deb`、标 `-no-vdd`/无驱动 Win 包），**苹果与正式代码签名私钥物理永留本机，本机签 DMG/完整包补传草稿由人点 Publish**。
5. **导出门禁封闭白名单硬校验**：导出脚本（配 `dao oss-check`）内置 4 道硬拦：① 仓外临时目录导出树独立编译 `exit 0`；② 全树 0 隐私/硬路径/内网 IP/Team ID/官方包名/官方图标（SHA-256 校验）；③ `.github/workflows/*.yml` 封闭扫描（硬拦 `\bsecrets\.`、`\bpull_request_target\b`、非 `actions/(checkout|upload-artifact|download-artifact)@v\d+`、签名证书参数、缺 `--draft` 或 `isDraft` 守卫）；④ 拦遗留测试私钥文件（仅放行非行首 PEM 解析器常量）。
6. **导出收口与交付留证**：推公前核 `dao oss-check`（`0 findings`）、导出脚本全部门禁 `exit 0` 与独立编译证；汇总导出树 commit、校验指纹与草稿 Release 链接呈用户拍板，**绝不越权公网 `git push` 或点 Publish**。
7. **入仓第三方依赖许可合规与锁文件固定（`M-5`，零外部依赖纯仓 `N/A`）**：① **许可证白名单防传染**：非 GPL 的商业/MIT/Apache 主干**严禁**引入 `GPL`/`AGPL` 强传染组件（独立双许可客户端目录须经用户书面批准）；② **精确哈希/Commit 锁定**：包管理器锁文件与 Git 子模块必须锁定精确 commit SHA 或完整校验哈希，严禁浮动版本/分支；③ **入仓前置核查**：新增依赖前先过 `shu-code-security-audit-playbook` `Install-Script Gate`，并核查包体积与上游维护活跃度。

## 执行清单

1. 核改动已私仓闭环与本机狗食，与用户对齐公网版本与商店错峰节奏
2. `[仅公网开源发版/双许可适用]` 核双许可物理分界（宿主宽松许可 + 客户端完整 `GPL-3.0` + `NOTICE` 商标保留，按裁剪表豁免）
3. `[仅公网开源发版适用]` 跑导出脚本完成 4 项确定性脱敏（Team/Bundle ID 模板、无 Alpha 占位图标零重叠、清内部单号重算哈希、剔三方测试私钥）
4. 跑导出封闭门禁（仓外独立编译、全树零隐私、workflow 封闭白名单、0 测试私钥）与 `dao oss-check`（`0 findings`）
5. `[仅 GA 正式签发适用]` 核 `release.yml` 仅产云端无证书草稿包，正式苹果/驱动签名包由本机签后补传草稿
6. 核新增第三方入仓依赖均过许可白名单、精确锁文件/commit 哈希与 `Install-Script Gate`（无新增填 N/A）
7. `[仅公网开源发版适用]` 汇总导出 commit、退出码、`sha256` 与草稿链接交用户拍板（禁越权推公或点 Publish）

## AI 做不到的

拍板许可与商标策略、决定商店与开源错峰时机、输入本机签名/Keychain 口令、执行公网 `git push` 与点击 Release Publish，须用户本人操作或批准。

## 做法

### 一、双仓与 R1 零证书分责速查

| 关注面 | 私仓 / 本机 | 导出树 / 云端 CI | 硬底线 |
| --- | --- | --- | --- |
| 签名与图标 | 留官方 Team/Bundle ID 与图标 | 附 `Local.xcconfig.example` + 无 Alpha 占位图标 | 官方/占位 SHA-256 交集 = 0 |
| 许可与商标 | 全量源码与内部文档 | 宿主宽松 + 客户端完整 `GPL-3.0` + `NOTICE` | 禁删节 `GPL-3.0`/混主机构建 |
| 日常 CI | 公私共用（`test/` 门控 + SDK 自适应） | `contents: read`，仅官方 Actions，排硬编解码 | 0 `secrets.`、0 `pull_request_target` |
| 正式发版 | 本机签 DMG/完整包补传草稿 | `release.yml` tag/手动 `--draft` + `github.token` | `isDraft == true`、私钥不上云 |

### 二、反一刀切裁剪与豁免边界

| 项目形态 | 适用策略 | 精确裁剪项 |
| --- | --- | --- |
| 跨平台双仓软件（含桌面/移动客户端） | 完整适用 6 条防线 | 无裁剪 |
| 无 UI / 无商店纯基础库 | 适用防线 1/2/4/5/6 | 裁「客户端 `GPL-3.0`」「占位图标」「商店解耦」3 项 |
| 单仓开源项目（无私仓） | 复用防线 3/4/5/6 | 豁免双仓导出脱敏，仍守许可、零证书 CI 与草稿防改 |
| 纯闭源内部项目 | 完全豁免 | 不触发本卡，仅走 `fa-code-release-clean` |

## 做到什么算好

- 私仓 0 破坏；导出树 0 隐私/团队号/包名/单号/测试私钥/官方图标重叠且离线可独立编通。
- workflow 0 `secrets.`/0 `pull_request_target`/0 三方 Action、强验 `isDraft == true`，正式私钥 100% 留本机。

## 为什么成立

混淆私仓与公仓、协议与客户端许可、日常 CI 与签名发版极易引发泄密、闭源套壳或证书暴露；将脱敏、双许可、零证书草稿与白名单下沉为确定性门禁方可长治久安。

## 什么现象说明它可能错了

- 导出前需手改私仓签名/图标：违背私仓零破坏，应收入单向导出脚本；给纯无 UI 基础库硬塞 `GPL-3.0`/占位图标：属一刀切误用，应按裁剪表豁免。

## 来源与继承

- 挂 `dao-code-hygiene` 下，与 `fa-code-release-clean` 并列互补，引 `fa-ti-oss-export`、`qi-ti-oss-gate`、`qi-code-build-gates`；v1（`DAO-076`）提炼自跨平台双仓 4 波开源实战闭环。
