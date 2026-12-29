# STR (Test Summary Report) — <Project> <Stage / RC>

- **Build / Commit SHA**: `<sha>` | **STP Ref**: `<STP ID>` | **Tier**: `[L2联调]` / `[L3真机]`

## 1. Execution & `test_kind` Coverage Summary

| Metric | Result | Gate Threshold | Status |
| --- | --- | --- | --- |
| Total / Pass / Fail / Blocked | `<done>/<total>` (`P/F/B`) | `Fail=0, Blocked=0` (for trunk) | PASS / FAIL |
| `negative+boundary+fault` Ratio | `<pct>%` (`<n>/<total>`) | `>= 40%` (pure enum count) | PASS / EXEMPT |
| P0/P1 `SR -> TC` Coverage | `<pct>%` | `100%` | PASS / FAIL |

## 2. Defect & Escape Attribution (`injected_stage`) Summary

| Issue Key | Severity (`fa-ti-judge`) | Status | `injected_stage` (`S1/S2/S4/S5a/ENV`) | Linked TC / Fix SHA |
| --- | :-: | --- | :-: | --- |
| `<PROJ-xxx>` | P1 | CLOSED | `S4` | `TC-xx` / `<sha>` |

## 3. Real-Device Evidence & Release Recommendation

- **Evidence Index**: <commands, real-device screenshots/contact sheet, `gui_3mirror_receipt`, idle CPU `<1.0%`>
- **Known Risks / Unverified Blind Spots / Tolerated Debts**: <explicit list or "无">
- **Verdict**: `GO` / `NO-GO`
