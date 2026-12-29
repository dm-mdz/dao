# FEATURE_MAP — <Feature Area> (4-H2 Behavior Verification Contract)

> On-demand per-feature living map for `medium`/`large` S3/S5b interactive GUI QC (`small`/`tiny-hotfix` & pure CLI/backend exempt from map while keeping real GUI proof on UI changes). Keep behavior-level & runnable without reading source.

**Baseline Guardrails (Pre-flight):**
- Isolated worktree MUST pass explicit isolated target/port/user-data-dir (refuse driving main session from worktree).
- Run fresh build health check (`doctor`) before proof; stale bundle captures do NOT count.
- Verify observable side-effects (DOM/RPC/file/reload round-trip), NEVER "look, it opens".

## Sub-features
- `<SF-01>`: <User-visible capability & modes/gated variants>
- `<SF-02>`: <Success / cancel / error / empty / persistence paths>

## How to get to it (User POV)
- Entry path: `<Menu / Rail / Registered Shortcut Chord>`
- Preconditions: `<Signed-in state / fixture / flag>`

## Driving & Observable Side-Effects
- Stable selectors: prefer ARIA role/label, `data-testid`, `data-component` (avoid brittle CSS classes).
- Wait on observable settle state (NO fixed `sleep` loops).
- Assert: `<RPC/DB/file/clipboard/reload persistence proof + gui_3mirror_receipt>`

## Gotchas
- `<Known timing/async quirk or manual OS boundary (native file drop / OS permission dialog)>`
- Cross-surface regressions: link `multi-surface-journeys.md` (multi-thread isolation, shortcut sweep, optimistic queue).
