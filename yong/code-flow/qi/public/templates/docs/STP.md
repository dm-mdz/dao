# STP (Test Strategy & Plan) — <Project> <Stage>

- **Doc ID / Version**: `STP-<PROJ>-<STAGE> v1` | **Baselines**: `<SRS/HLD/LLD/ICD IDs>` | **Exempt**: `small`/`hotfix` (>=1 pos + 1 neg/boundary only)

## 1. Scope & 5 Black-Box Design Methods Coverage

| Method | Planned Test Targets (`SR/AR`) | Example Cases |
| --- | --- | --- |
| Equivalence Partitioning | <valid + null/overflow/type/format invalid> | `TC-EP-01` |
| Boundary Value (`min-1..max+1`) | <length, numeric, quota, timeout edges> | `TC-BV-01` |
| Decision Table | <orthogonal locks / multi-flag rules> | `TC-DT-01` |
| Orthogonal Array | <OS x client x network reduction> | `TC-OA-01` |
| Scenario (Happy + Alt/Cancel) | <end-to-end flow + cancel/disconnect/recovery> | `TC-SC-01` |

## 2. Ratio Floor & Real-Device Entry Criteria

- **Negative / Boundary / Fault Floor**: `test_kind in {negative, boundary, fault}` >= `40%` of total TCs (pure enum count).
- **Entry Criteria**: Arch post-impl check PASS, L1 green, real target devices & real data ready (0 fake QC stubs).

## 3. TR5 / S5b Go/No-Go Exit Checklist

- [ ] P0/P1 `SR -> TC` coverage = `100%` & all TCs `APPROVED`
- [ ] Negative + boundary + fault TC ratio >= `40%`
- [ ] Open P0/P1 defects = `0`; every `PASS` has firsthand evidence; every `FAIL` linked to tracker issue
