# ICD (Interface Control Document) — <Interface / Service>

- **Doc ID / Version**: `ICD-<NAME> v1` | **API Version**: `/v1` | **Owner**: `<Architect>`

## 1. Generic Capability & Zero Caller-Business Leakage Declaration

- **Multi-Caller Capability Scope**: <what generic platform/framework capability this interface provides>
- **Zero Caller-Private Leakage**: Confirmed ZERO single-caller private scenes, private enums, or private verdicts embedded in request/response schemas or error codes.

## 2. Contract Schema & Layered Error Envelope

| Endpoint / Symbol | Method / Sig | Request (typed + bounds) | Response (typed) | Layered Error Codes (0 `ASSERT` / 0 stack) |
| --- | --- | --- | --- | --- |
| `<endpoint>` | `POST /v1/...` | `<fields, types, max len>` | `<fields, types>` | `400/401/403/404/409/422/500` |

## 3. Idempotency, Security & Opt-In Compatibility

- **Write Idempotency**: `Idempotency-Key` / `N/A (read-only)` + atomic unique constraint + `422` hash check + `409/202` in-flight policy.
- **Authz & Bounds**: Caller identity/ownership check; third-party responses validated as untrusted.
- **`N-1 -> N` Compatibility (Strictly Per-Project Opt-In)**: `N/A (early/greenfield project)` OR `<additive optional fields only; rollback boundary>`.
