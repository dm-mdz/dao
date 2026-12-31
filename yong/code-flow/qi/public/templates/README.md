# Code-Flow Reusable Templates (`yong/code-flow/qi/public/templates/`)

This directory separates three independent open-source-neutral template sets: (1) executable GUI 3-Mirror E2E harnesses at the directory root, (2) concise `<=40L` on-demand IPD Markdown document skeletons under `docs/`, and (3) the zero-dependency offline decision-evidence structural checker (`check_decision_evidence.py`).

## Part A — GUI 3-Mirror E2E Templates

Executable, open-source-neutral templates implementing the 3 interactive GUI verification mirrors defined in `yong/code-flow/shu/public/shu-code-e2e-penetration.md`.

## 1. Division of Labor

- **This directory (`qi/public/templates/`)**: Deterministic **accessibility-tree interaction** (`data-testid` / ARIA roles / Flutter `Key` & `Semantics`) and **3-mirror functional truth** (no dead buttons, no swallowed errors, full reload persistence). Never guess coordinates from screenshots to click controls.
- **`ti/qi/public/tools/cua_batch_runner.py`**: Visual layout review, pixel checks, and Contact Sheet stitching after functional assertions pass.

## 2. Included Templates & Quick Start

| File | Stack | Quick Start |
| --- | --- | --- |
| `gui_e2e_mirrors.mjs` | Web / Electron (Playwright ESM) | Copy or `import` into `e2e/`. Set `APP_URL=http://127.0.0.1:3000` (Web) or `ELECTRON_APP_ENTRY=./dist/main.js` (Electron), wire your `getByTestId`/`getByRole` steps, and emit the receipt. |
| `gui_e2e_mirrors_flutter.dart` | Flutter Desktop / Mobile / Tablet (`integration_test` / `flutter_test`) | Copy into `integration_test/`, instantiate `GuiThreeMirrorHarness`, wrap `find.byKey`/`find.bySemanticsLabel` taps and cold-reload persistence checks, and print the receipt. |

Optional auth tokens or custom targets must come from environment variables (for example `APP_URL`, `ELECTRON_APP_ENTRY`, `E2E_TOKEN`) rather than hard-coded hosts or secrets.

### Zero-Dependency Self-Test (Node)

Verify all 3 negative-injection mirrors and receipt formatting without installing a browser:

```bash
node --check yong/code-flow/qi/public/templates/gui_e2e_mirrors.mjs
node yong/code-flow/qi/public/templates/gui_e2e_mirrors.mjs --self-test
```

## 3. Mandatory 3-Field Delivery Receipt

Every interactive GUI acceptance report MUST include the 3-field receipt (QA rejects missing or failing fields):

```text
gui_3mirror_receipt: dead_buttons=0 | console_rpc_errors=0 | reload_roundtrip=<done>/<total> | runner=<playwright|flutter> | artifact=<path:sha12>
```

- `dead_buttons=0`: Every clicked control produces an observable side-effect within `500 ms` (slow I/O controls may pass explicit `effectTimeoutMs > 0`, never `0`).
- `console_rpc_errors=0`: Zero unexempted `console.error`, `pageerror`, HTTP `>= 400`, RPC `ok:false`, or unhandled Flutter/Platform errors.
- `reload_roundtrip=<done>/<total>`: Every mutation returns a non-empty server ID and survives a full `reload()` (or mobile cold restart / real-store reload).

## 4. Scope & Exemptions

- **Applies to**: Interactive GUI changes on Desktop, Electron, Web, Mobile, and Tablet.
- **Exempt**: Pure CLI tools, headless libraries, pure backend/C11 logic, and the 3 zero-behavior change classes (read-only Q&A/patrol, comment/format-only, single-line typo). Report `gui_3mirror_receipt: EXEMPT(<reason>)`.

---

## Part B — On-Demand IPD Document Skeletons (`docs/`)

Concise `<= 40`-line Markdown templates referenced by `fa-code-stage-doc.md` for `medium`/`large` projects (`small` and `hotfix` are **100% exempt**). Never copy template bodies into rule cards.

| Template | Stage / Lockpoint | Core Purpose |
| --- | --- | --- |
| `docs/SRS.md` | S1 / Lockpoint ① | Goal, Assumptions, Deferred Scope, `SR-xx`/`AR-xx` 3-level table, Given-When-Then ACs |
| `docs/HLD.md` | S2 / Lockpoint ② | Layer/base ownership, public API isolation, full DFX (`DFM/DFR/DFS/DFT/DFU`), cross-platform parity |
| `docs/LLD.md` | S2 / Lockpoint ② | State SSOT, C11 boundary hygiene, mandatory `业务链路装配表`, whitelist & delete-old targets |
| `docs/ICD.md` | S2 / Lockpoint ② | Public API contract, **zero caller-business leakage declaration**, layered error codes, idempotency |
| `docs/STP.md` | S3 / Lockpoint ③ | 5 black-box test methods plan, `>= 40%` negative/boundary/fault floor, TR5/S5b Go/No-Go exit |
| `docs/STR.md` | S5b | Execution summary, `test_kind` ratio, P0/P1 `injected_stage` escape attribution, real-device evidence |
| `docs/RELEASE_NOTES.md` | S6 (GA `main` tag) | Highlights, breaking changes/known limits, artifact `sha256` manifest, opt-in `N-1 -> N` upgrade/rollback |
| `docs/PROJECT_GOALS.md` | S0–S1 (Project Goal) | `<= 40`L ordered principles, 5-field goals, golden journeys & single pointer to `docs/decision-registry.json` (`schema: dao-decision-v1`, zero parallel `GOALS.md`) |
| `docs/FEATURE_MAP.md` | S3 / S5b (QC Map) | 4-H2 living behavior verification map (`Sub-features`/`User POV`/`Driving & Side-Effects`/`Gotchas`) |

> **Opt-In Compatibility & Rollback Rule**: All `N-1 -> N` compatibility, migration, and rollback sections (`HLD.md` DFU, `ICD.md`, `RELEASE_NOTES.md`) are **strictly per-project opt-in** — activated ONLY when Boss or a project explicitly declares an existing released/live baseline; early/greenfield/unlaunched projects explicitly mark them `N/A`.

---

## Part C — Offline Decision Evidence Structural Checker (`check_decision_evidence.py`)

Zero-dependency Python 3 stdlib deterministic checker for `"schema": "dao-decision-v1"` decision ledgers (`medium`/`large` on-demand; `small`/`micro`/`[tiny-hotfix]` 100% exempt).

```bash
# Pick ONE mutually-exclusive registry source mode (never combine --registry, --doc, and --bundle/--record):
# Mode A (standalone JSON registry + pre-task/evidence snapshots):
python3 -I -B yong/code-flow/qi/public/templates/check_decision_evidence.py \
  --registry docs/decision-registry.json --pre-task <pre_task.json> --evidence <evidence.json>
# Mode B (single-file Markdown with one fenced dao-decision-v1 block):
python3 -I -B yong/code-flow/qi/public/templates/check_decision_evidence.py \
  --doc docs/project-goals.md
# Mode C (self-contained bundle/record JSON; --record is an exact CLI alias for --bundle):
python3 -I -B yong/code-flow/qi/public/templates/check_decision_evidence.py \
  --bundle <bundle.json>
# Alias: `--record <research_record.json>` == `--bundle`; optional flags: `--as-of YYYY-MM-DD`, `--strict`, `--require-decided`, `--allow-external-ref`, `--json`.
python3 -I -B -m unittest yong/code-flow/qi/public/templates/test_check_decision_evidence.py
```

- **Single Machine SSOT & Typed IDs**: `PROJECT_GOALS.md` points to `docs/decision-registry.json` (or optional single fenced `dao-decision-v1` JSON block; multi-source/conflict -> `exit 1`). IDs match `(?<![A-Za-z0-9_])(principle:PR-[0-9]{2,4}|goal:O-[0-9]{2,4}|journey:GJ-[0-9]{2,4})(?![A-Za-z0-9_-])`, unique per `(project, entity_type, id)`, never recycled, and never scraped from bare `P1`/`G1` prose.
- **Frozen Enums & Hierarchy**: `principle.status` (`active | retired | superseded`), `goal.status` (`active | baseline_pending | met | retired | superseded`), `journey.status` (`active | retired_approved`, where `retired_approved` requires `approved_by` + `retirement_reason`), `parent_goal_id` (`null | "goal:O-XX"`, broken link/cycle -> `exit 1`), `direction` (`up | down`), `exemption_mode` (`none | greenfield_fact_only | desk_principle_reject | reversible_cleanup_no_direct_goal`).
- **Pre-Task Freeze, 3-Branch Thresholds & Paired Re-Measurement**: Checks `registry_version` / `registry_sha256` / `task_start_seq` against pre-task frozen snapshots (same-commit self-added/edited `principle:PR-*` or post-hoc threshold/denominator swap -> `exit 1`), `thresholds: {adopt, adapt, reject}` (`reject` requires `reopening_criterion`), single `verdict: adopt|adapt|reject|ask` (`ask` is never `PASS`), paired before/after `target` + `guardrail` under same `method_version` + `dataset_id` + old `journey:GJ-*` retest, and baseline freshness (`<=90d` OK, `>90d` warn, invalid date or future date supporting `adopt` -> `exit 1`).
- **Exit Codes & Hard Safety Bans**: **`0 = PASS`** (structural only; never replaces QC real-device tests or QA/human trade-off judgment), **`1 = VIOLATION`** (`{project, file, record_id, field, expected, actual}`), **`2 = UNVERIFIABLE`** (missing input/snapshot/bad CLI/unavailable tool; never fake `PASS`). **Strictly banned**: `VAGUE` word-list semantic guessing, `1–3` principle hard caps, parallel scoring, and executing embedded `Method` commands (read-only pointers only).
