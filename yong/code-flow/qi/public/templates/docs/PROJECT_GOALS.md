# PROJECT_GOALS — <Project Name> (<=40L Outcome & Decision Card)

> On-demand for `medium`/`large` projects (`small`/`micro`/`hotfix` 100% exempt). Store in project repo `docs/project-goals.md` or flow `shi/private/`. Never create a parallel `GOALS.md`. Typed IDs (`principle:PR-01`, `goal:O-01`, `journey:GJ-01`, 2–4 digits) are unique per project and NEVER recycled.

## 0. Frozen Registry Pointer & Human Approval (Pre-Task Freeze, 0 Dual Entry)
- Machine SSOT (`schema: dao-decision-v1`): `docs/decision-registry.json` (or optional fenced `dao-decision-v1` JSON block for single-file micro-projects; zero manual dual entry)
- `project`: `<project_slug>` | `registry_version`: `<int>` | `registry_sha256`: `<64-hex>` | `approved_by`: `<human_approver>` | `approved_at`: `<YYYY-MM-DD>` | `approval_ref`: `<ticket/settled_id>`

## 1. Ordered Decision Principles (Priority Order Governs Trade-Offs)
- `principle:PR-01` (`status: active|retired|superseded`, `ver: 1`): **Rule**: Prefer `<A>` over `<B>` when `<condition>`. **Because**: `<rationale>`. **Rejects**: `<plausible alternative ruled out>`.
- `principle:PR-02` (`status: active|retired|superseded`, `ver: 1`): **Rule**: Prefer `<A>` over `<B>` when `<condition>`. **Because**: `<rationale>`. **Rejects**: `<plausible alternative ruled out>`.

## 2. North-Star Outcomes & Guardrails (5-Field Measurable End States)
- `goal:O-01` (`status: active|baseline_pending|met|retired|superseded`, `parent_goal_id: null`, `direction: up|down`): **Baseline**: `<val @ YYYY-MM-DD, sample>` -> **Target**: `<val + unit + milestone>` | **Guardrail**: `<metric, direction: up|down, limit>` | **Method**: `<cmd/dataset/env pointer>`
- `goal:O-02` (`status: active`, `parent_goal_id: goal:O-01`, `direction: up|down`): **Baseline**: `<val @ YYYY-MM-DD, sample>` -> **Target**: `<val + unit + milestone>` | **Guardrail**: `<metric, direction: up|down, limit>` | **Method**: `<cmd/dataset/env pointer>`

## 3. Golden User Journeys (Non-Negotiable Regressions)
1. `journey:GJ-01` (`status: active|retired_approved`, `owner: <role>`): `<Trigger -> Core Path -> Observable Side-Effect & Persistence>` | `approved_by: none` | `retirement_reason: none`
2. `journey:GJ-02` (`status: active|retired_approved`, `owner: <role>`): `<Trigger -> Core Path -> Observable Side-Effect & Persistence>` | `approved_by: none` | `retirement_reason: none`
3. `journey:GJ-03` (`status: active|retired_approved`, `owner: <role>`): `<Trigger -> Core Path -> Observable Side-Effect & Persistence>` | `approved_by: none` | `retirement_reason: none`

## 4. Out of Scope / Anti-Goals (Do Not Build This Cycle)
- <Explicitly excluded feature or 1% edge case + deferred reason>
- <Explicitly excluded architectural over-engineering>

## 5. Milestone, Research & Checker Pointers
- Current Milestone / Stage: `<P1/P2 | S0..S7>` | Primary Release Baseline (`N-1` Opt-In): `<Tag/Commit | N/A greenfield>`
- Behavior Feature Map: `docs/features/README.md` (see `FEATURE_MAP.md`)
- External Research & Paired Measurement Ledger: `docs/research/` (pre-register `thresholds: {adopt, adapt, reject}` + `reopening_criterion` + `task_start_seq`; pick ONE mutually-exclusive `check_decision_evidence.py` mode, exit `0/1/2`):
  - Mode A: `python3 check_decision_evidence.py --registry docs/decision-registry.json --pre-task <pre_task.json> --evidence <evidence.json>`
  - Mode B: `python3 check_decision_evidence.py --doc docs/project-goals.md`
  - Mode C: `python3 check_decision_evidence.py --bundle <bundle.json>` (alias `--record <research_record.json>`)
