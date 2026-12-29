# LLD — <Module> (<Project> <Stage>)

- **Doc ID / Version**: `LLD-<MOD> v1` | **Parent HLD**: `<HLD ID>` | **Req IDs**: `AR-01..AR-xx`

## 1. Data Structures, State Machine & Error Codes

- **State SSOT & Transitions**: <explicit states, valid edges, invalid-transition error code>
- **C11 / Boundary Hygiene** (if C/C++): `const` read-only ptrs, `(ptr, len)` pairs, 0 `.c` `extern`, layered error codes (no public `ASSERT`), 0 unsafe str funcs, mul-overflow pre-check, secret zeroing.

## 2. Business Chain Assembly Table (Mandatory before S4)

| Chain ID | Hop | Caller (`file:fn`) | Callee (`file:fn`) | Trigger / Timer | Observable Assertion |
| --- | :-: | --- | --- | --- | --- |
| `CH-01` | 1 | <caller> | <callee> | <event/RPC/timer> | <DB/UI/RPC verifiable outcome> |

## 3. Worktree Whitelist, Delete-Old & L1 Unit Test Plan

- **Owned Paths (0 overlap)**: `<dir/files>`
- **Delete-Old Targets**: `<legacy files/symbols to delete>`
- **L1 Unit Tests**: <positive + negative/boundary cases covering `AR-01..AR-xx`>
