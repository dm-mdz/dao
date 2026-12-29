# HLD — <Project> <Stage>

- **Doc ID / Version**: `HLD-<PROJ>-<STAGE> v1` | **Source SRS**: `<SRS ID>` | **Exempt**: `small`/`hotfix` N/A

## 1. Architecture & Layer Ownership

- **Layering & Base Ownership**: <Reuse `DM` / `DM-GAP-*` / Business layer; 0 OS wheels in biz>
- **Public API Isolation**: <Confirm 0 caller-private scenes/enums/verdicts in shared platform APIs>
- **State SSOT & Concurrency Lanes**: <Single source of truth; UI/main loop vs DB lane>

## 2. Full DFX Design Check (`medium`/`large` S2; pure algo exempt)

| DFX | Design Decision | Verification / Exit |
| --- | --- | --- |
| **DFM** | L0-L3 logs, 1-min fault isolation, 0 log storm, 0 secret on disk | Read-only diag cmd |
| **DFR** | Bounded queues, backpressure, explicit timeouts, reconnect/degrade | Fault injection TC |
| **DFS** | Trust boundaries, authz ownership checks, input schema validation | S2 review / Redteam |
| **DFT** | Injectable seams & read-only probes (0 fake stubs in QC) | L1/L2 testability |
| **DFU** | **Opt-In per project**: `N/A (greenfield)` OR `N-1->N` migration + rollback | Real `N-1` test if opt-in |

## 3. Cross-Platform Parity & Delete-Old Plan

| Feature | Platform A | Platform B | Platform C | Deferred Sign-Off |
| --- | --- | --- | --- | --- |
| `<SR-01>` | Sync | Sync / Signed Defer | Sync / N/A | <Boss ref or N/A> |

- **Delete-Old List**: <deprecated paths/dead code to remove with 0-caller gate>
