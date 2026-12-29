# Code-Flow Reusable Templates (`yong/code-flow/qi/public/templates/`)

This directory separates two independent open-source-neutral template sets: (1) executable GUI 3-Mirror E2E harnesses at the directory root, and (2) concise `<=40L` on-demand IPD Markdown document skeletons under `docs/`.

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
| `docs/PROJECT_GOALS.md` | S0–S1 (Project Goal) | `<= 40`L north-star outcomes, golden user journeys, anti-goals/out-of-scope & milestone pointers |
| `docs/FEATURE_MAP.md` | S3 / S5b (QC Map) | 4-H2 living behavior verification map (`Sub-features`/`User POV`/`Driving & Side-Effects`/`Gotchas`) |

> **Opt-In Compatibility & Rollback Rule**: All `N-1 -> N` compatibility, migration, and rollback sections (`HLD.md` DFU, `ICD.md`, `RELEASE_NOTES.md`) are **strictly per-project opt-in** — activated ONLY when Boss or a project explicitly declares an existing released/live baseline; early/greenfield/unlaunched projects explicitly mark them `N/A`.
