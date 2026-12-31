---
id: shu-code-device-lease
layer: 术
mode: 固定
title: 跨项目共享设备租借表、真假冲突分级、env_handle 与独立测试蜂群 A/B 轨术
parent: [fa-code-wbs-concurrency]
uses: [fa-code-verify, shu-code-cli-multidevice-qa, shu-code-worktree-merge]
gates: [G-device-lease-exclusivity]
roles: [测试, 架构, 核心, 前端壳, 移动, 质检]
use_when: 跨项目或同项目多任务争用物理真机、桌面交互前台、独占外设或重 GPU，或测试组长定型只读 env_handle 并向独立测试蜂群池切分 A/B 轨并发实测时
not_when: 纯静态文档评审、无独占硬件争用的离线单测（可按原则 5 显式 waive.G-device-lease-exclusivity）
problem_types: ["多项目争抢同一物理真机互盖状态", "设备锁写进Git污染提交或泄露私有设备名", "异常中断后僵尸设备锁永久死锁", "把编译或无头模拟器误当真冲突致开发干等真机", "开发测试混池引发自测漏洞或反复装机浪费"]
preconditions:
  - 已明确物理测试槽位并配置非 Git 运行时租借账本路径
  - 已按三池清晰边界分离开发蜂群池、测试蜂群池与只读 QA 蜂群池
lifecycle: 在用
version: 1
---
# shu-code-device-lease 跨项目共享设备租借表、真假冲突与测试蜂群 A/B 轨术

## 原则

1. **跨项目非 Git 运行时共享账本与 0 私有词**：设备租借状态严禁写入任何 Git 仓库，统一落宿主机运行时文件（`$DAO_DEVICE_LEASE_FILE` → `$DAO_RUNTIME_DIR/device_leases.json` → `~/.dao/runtime/device_leases.json`）。公有规则与模板仅使用抽象槽位（`host-a/mobile-01`、`host-a/desktop-gui`、`host-a/gpu-0`），0 私有主机名、设备品牌、项目名或内网地址。
2. **真冲突（`exclusive`）vs 假冲突（`shared`）硬分级**：
   - **真冲突（`exclusive`，必须抢锁）**：物理手机/平板前台触控、桌面 GUI 前台键鼠/截屏/托盘、独占音视频外设或重 GPU 满载；同一时刻仅 1 个持有者，先到先得、禁抢占覆盖。
   - **假冲突（`shared`，0 锁并发直跑）**：后台编译/L1 单测（守同机重构建 `<= 2`）、无头 API/CLI/远端只读探针、**多开独立模拟器与无头浏览器**；测试蜂群占真机跑 B 轨时，开发蜂群秒切独立模拟器自验，绝不傻等。
3. **原子锁写入、15m TTL 防死锁与超时回收**：所有读写通过同目录 `.lock` 互斥 + 写 `.tmp` 原子 `rename` 更新；单次默认 `TTL = 15m`（最多续租 2 次、硬顶 `45m`）。申请前自动驱逐 `now > expires_at` 僵尸锁；`dao finish`/`dao abandon`/60s 止损立即释放；`IDLE`/`ERROR` 超 `5m` 无心跳由测总或主控强制回收并留痕。
4. **三池边界独立 + 测总唯一 1 次定型 `env_handle` + A/B 轨切分（`S1230-010827`）**：
   - **三池独立天然零自测**：开发蜂群只写码自验绝不测试；测试蜂群只写例、消费只读 `env_handle` 并跑 A/B 轨验收，**绝不改任何受追踪业务源码**；只读 QA 蜂群物理 0 写权。绝不为凑负载率而混池。
   - **一次定型 `env_handle` 与 A/B 轨**：测总接 `<commit_sha>` 后同车**只做 1 次**装机并灌非空 `>= 3x` 溢出种子，定型 **6 字段只读 `env_handle`** 投喂独立测试蜂群——**A 轨（75%–80%）**为无状态/API/CLI/多开模拟器高并发（0 锁）；**B 轨（20%–25%）**按本表 1 机 1 轨跑真机与前台 GUI，测总亲干最重主轨。
5. **`G-device-lease-exclusivity` 门禁与 A 轨/CLI 合法 `waive` 准入**：
   - 触及 B 轨物理真机/前台 GUI/重 GPU（`exclusive_devices_touched > 0`）**严禁 `waive`**，`dao finish` 必交 `evidence.G-device-lease-exclusivity`（槽位 `device_id`、起止时间与 0 残留校验）。
   - 仅当任务属 A 轨无状态/API/CLI/纯单测/纯文档/多开模拟器/无头浏览器且 `exclusive_devices_touched == 0` 时，允许填 `waive.G-device-lease-exclusivity="shared_only: A-track/CLI/headless/emulator, 0 exclusive physical devices"` 自动放行防摩擦。

## 执行清单

1. 判定是否触及 `exclusive` 设备：纯 A 轨/CLI/无头/多开模拟器走 `shared` 0 锁并发并准备合法 `waive`；涉 B 轨真机/前台 GUI 走本卡租借
2. 申请前扫 `$DAO_DEVICE_LEASE_FILE`（兜底 `~/.dao/runtime/device_leases.json`），先驱逐超 `expires_at` 僵尸锁，再原子加锁写 `15m TTL`
3. 测总唯一 1 次装机灌种子定型 6 字段只读 `env_handle`，按 A 轨（75%–80% 无锁）与 B 轨（20%–25% 1 机 1 轨）向独立测试蜂群派发《测试包》
4. 运行期更新 `heartbeat_at`（最多续 2 次、硬顶 `45m`）；真机被占时开发蜂群秒切模拟器自验、禁覆盖真机
5. 验收结束、`abandon` 或 60s 止损立原子释放锁，确认槽位清空并在 `dao finish` 交 `evidence.G-device-lease-exclusivity` 或合法 `waive`

## AI 做不到的

物理插拔设备、解锁锁屏、点击系统安全弹窗或裁决跨项目人工抢占优先级，须用户本人处理。

## 做法

### 一、共享设备租借表最小 JSON Schema（运行时非 Git 文件）

```json
{
  "schema_version": 1,
  "updated_at": "2026-12-30T01:10:00Z",
  "leases": [
    {
      "device_id": "host-a/mobile-01",
      "conflict_class": "exclusive",
      "holder_bot_id": "test-bee-mac-01",
      "project_id": "proj-alpha",
      "task_id": "T1230-011000-HOSTA",
      "purpose": "qc_b_track",
      "acquired_at": "2026-12-30T01:05:00Z",
      "heartbeat_at": "2026-12-30T01:09:00Z",
      "expires_at": "2026-12-30T01:20:00Z",
      "renew_count": 0
    }
  ]
}
```

### 二、测试组长 6 字段只读 `env_handle` 与 A/B 轨分流表

|轨道|冲突分级|并发与锁策略|典型载体|门禁口径|
|---|---|---|---|---|
|**A 轨（75%–80%）**|`shared`|0 设备锁高并发，消费只读 `env_handle`|API/CLI、状态机回放、无头浏览器、多开独立模拟器|允许 `waive.G-device-lease-exclusivity`（`exclusive_devices_touched=0`）|
|**B 轨（20%–25%）**|`exclusive`|按 `device_leases.json` 1 机 1 轨，15m TTL/硬顶 45m|物理手机/平板触控、桌面 GUI 前台 CUA/截屏、重 GPU|严禁 `waive`，必交 `evidence.G-device-lease-exclusivity`|

- **6 字段只读 `env_handle`**：`{commit_sha, build_artifact_ref, endpoint_url, seed_profile, lease_device_ids[], expires_at}`，由测总一次定型下发，测试蜂群只读消费、禁重复装机。

## 做到什么算好

- 跨项目真机 0 互盖、0 僵尸锁、0 私有设备名入仓；A 轨无锁拉满吞吐、B 轨有序排队、开发零傻等；门禁举证与 A 轨 `waive` 边界 100% 清晰。

## 为什么成立

物理真机与前台 GUI 属稀缺真冲突，后台编译与多开模拟器属假冲突；非 Git 原子锁 + 15m TTL + 一次定型 `env_handle` + 三池边界独立，既杜绝互踩自测又拉升吞吐。

## 什么现象说明它可能错了

- `device_leases.json` 入 Git 或公有卡出现真实主机/品牌名：立清并改抽象槽位；A 轨被逼抢锁或 B 轨滥用 `waive`：立纠偏。

## 来源与继承

- 挂 `fa-code-wbs-concurrency`，联 `fa-code-verify`/`shu-code-cli-multidevice-qa`/`shu-code-worktree-merge`；守 `S1230-010827`。
