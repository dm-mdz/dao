---
id: qi-planning
layer: 器
title: Planning tool
version: 1
status: 可用
checked: 2026-10-16
supports: [fa-production, dao-6]
use_when: 开工规划、制作记录、制作门禁与时间线检查时
---
# Planning tool

Two small read-only checks sit beside the gate: `render_check.py <project.json>` lists timeline candidates the offline review editor itself allows (stretches with no picture, sound after the last picture, same-track overlaps) before a render, and `spend_ledger.py <spend-ledger.json>` checks paid requests against the user's authorization, quotes and actual charges. Neither approves, submits or fixes anything; see [timeline assembly](../../../qi-timeline-assembly.md) and [workflow](../../../../../shi/public/workflow/shi-workflow-general.md).

Full-production handoff now defaults to `production_gate.py derive/check/deliver`.
See [episode runner & production gates](../../../qi-episode-runner.md). This reuses
`linked-review/1` and `revision-assets/1`, derives one visual/audio event clock,
checks actual execution receipts and review closure, and produces the readable
pyramid record. Existing low-level archives remain readable; new bound plans
also run the gate through `review_bundle.py`. No automatic subjective approval.

`plan.py` validates the v1 editing-plan contract, derives deterministic frame
boundaries, and filters recipe cards. It uses only the Python standard library
and does not generate, render, install, or delete media.

Library API:

```python
from plan import derive_plan, select_recipes, validate_plan
```

CLI examples:

```bash
TOOL=./plan.py
MEDIA=./fixtures/media
PROTECTED=../../..
OUTPUT="${TMPDIR:-/tmp}/new-derived-plan"

python3 "$TOOL" validate ./example-plan.json
python3 "$TOOL" validate ./example-plan.json --catalog ./catalog.json --asset-root "$MEDIA"
python3 "$TOOL" derive ./example-plan.json --asset-root "$MEDIA" --output-dir "$OUTPUT" --protected-root "$PROTECTED"
python3 "$TOOL" select ./catalog.json --intent compare --input-type diagram --engine remotion
```

Media is never opened unless `--asset-root` (or the matching library argument)
is supplied. Ready assets are then required to stay below that real directory,
avoid symlinks and junctions, and match their declared SHA256 exactly.

`derive` requires measured alignment and atomically creates one explicitly named,
previously absent output directory outside this candidate and the source
repository. Its result is planning data, not a renderer manifest. The tool always
returns `production_ready: false` and `production_validated: false`; missing or
planned materials can still be represented in a derived draft, where
`planning_ready` remains false.

Derived output keeps a compact link back to its source: `source_plan_sha256`
is SHA256 over the input document serialized as UTF-8 JSON with
`sort_keys=True`, `ensure_ascii=False`, and `separators=(",", ":")`. It is an
identity for the parsed plan content, not a hash of the original JSON file
bytes. The output also copies the narration declaration and keeps each scene's
`phrase_ids`; the complete source plan remains a separate external record.

`--protected-root` may be repeated. The tool also discovers and protects the
repository containing `plan.py`; it does not depend on a machine-specific source
repository path.

Complete v1 input example (the empty asset list still requires an explicit,
existing `--asset-root` before `planning_ready` can become true):

```json
{
  "schema_version": 1,
  "fps": 30,
  "duration_ms": 6000,
  "narration": {
    "source_sha256": "0000000000000000000000000000000000000000000000000000000000000000",
    "alignment_status": "measured"
  },
  "phrases": [
    {"id": "p1", "text": "比较两个选择", "start_ms": 500, "end_ms": 2000}
  ],
  "scenes": [
    {
      "id": "s1",
      "start_ms": 0,
      "end_ms": 6000,
      "phrase_ids": ["p1"],
      "intent": "compare",
      "visual_type": "diagram",
      "purpose": "比较两个选择",
      "final_state": "同时显示比较结果",
      "hold_reason": "",
      "recipe_id": null,
      "events": [
        {"id": "e1", "at_ms": 1000, "phase": "change", "action": "并列显示", "target": "options"}
      ],
      "asset_ids": []
    }
  ],
  "assets": [],
  "audio_cues": []
}
```

Run tests with:

```bash
python3 -m unittest discover -s tests -v
```

## 执行前预演

`production_gate.py preview --contract ... --plan ... --root ... --assets ... [--services service-capabilities.json] [--prices private-prices.json]` 只读实际输入和输出摘要，列出复用、重做、外部请求、缺失/过期输入；不生成、不付款、不代表批准。`steps[].request` 可声明 `{service_id,input}`。服务快照以服务ID为键，`limits` 支持时长、参考图数、提示词长度及分辨率。价目表也以服务ID为键，带 `basis`（free/per-request/per-second/unknown）、`unitPrice/currency/source/asOf`；真实单价与地址保存在 private 或本期外部工程。未知价格单列，不算0。最终提交仍由服务端按当时配置复查，不静默修改超限参数。GUI 单条与批量面板使用同类只读清单，保持原授权范围。


预演复用必须同时满足文件摘要、资产 `inputs` 中记录的输入摘要及其全部传递依赖仍有效；输入过期或缺失会传递到消费者，不能只因旧输出文件还在就复用。旧扁平资产可省略 `inputs`，视为无已声明依赖。步骤 `depends_on` 必须引用本清单内唯一 ID，缺失节点、环或非法列表直接拒绝；清单展示顺序保持原输入顺序。

费用 `knownTotals` 始终是有限数值的已知部分小计。单项或累计溢出标为未知；累计溢出的当前行返回 `estimate.reason: "price total overflow"`，已有有限小计保留，`unknownPriceRows` 列出未计入行，`totalIncomplete: true` 表示小计不完整，`overflowCurrencies` 列出累计溢出的币种。未知费用不等于输入缺失，不改变 `ready`，不新增批准步骤。

## 证据记录

| 日期 | 期次 | 信号 | 说明 |
|---|---|---|---|
