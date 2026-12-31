# dao (0.2.1)

> **Bring the working methods of real human specialist teams straight into AI workflows—with verifiable rules and self-evolution**  
> **Think clearly first, build reliably, and self-correct from real evidence so the system gets stronger every run**  
> **English** | [简体中文](README.md)

---

## 1. What Problems Does `dao` Solve? (The Three Core Elements)

Handing big projects straight to AI usually falls into three traps: **shallow planning, losing context halfway through, and repeating the exact same mistakes next time**.
Instead of vague prompt magic, `dao` uses a inspectable, machine-checked, self-evolving engineering framework to solve all three systematically:

1. **Thinking (Planning, Whiteboard Synthesis & Alignment)**
   - **Project Whiteboard / Notebook**: As soon as a project enters multi-round discussion or design, AI automatically creates and maintains a persistent whiteboard document—deduplicating and filing locked decisions, edits, and open items after every turn. The moment discussion ends, a clean structured draft is ready with zero amnesia across long chats or compactions.
   - Draw clear workflow diagrams, role boundaries, and cross-module integration checklists before writing code or content, breaking big vague goals into right-sized chunks.
   - Present key decisions as one-page summaries, clean light-mode interactive previews, and `A (Recommended) / B / C` choices so you can make expert-level calls in 10 seconds and lock canonical docs.
2. **Executing (Steady Delivery, Hard Gates & Anti-Amnesia)**
   - **Anything checkable by code becomes a deterministic gate instead of prose reminders**: Hard red lines run as automated checks, and core gates cannot be waived unilaterally by execution agents. `[gate].require_artifacts_stages` enforces real design artifacts (or `scale="small"` with `brief_design`) before entering build stages (defaulting to `["U2", "做"]` in `ti/config.toml` and overridden to `["做", "S4"]` in `code-flow`), while `dao finish` and `dao status --task` emit `delivery_receipt` and machine-checked `deliverable` readiness.
   - **Dual-Metric Context Health Monitoring**: Tracks both **compaction count** and **peak single-turn context tokens** automatically—warning before compaction and hard-blocking new trains in the red zone (`>= 5` compacts via `[context_health].block_red_start=true`, unless valid `rework_of` or `handover=true`), and injecting a `<= 2 KB` hard-fact `STATE.md` capsule right after any compaction so *"go to aisle 3 and buy Brand Y coffee"* never collapses into *"buy coffee"*.
   - **No Mid-Build Review Spam or Aesthetic Overreach**: Only after an entire train finishes building *and* passes all hands-on tests does a fresh zero-context independent QA reviewer run **one single final review** (hard-capped at `<= 2` rounds), focused strictly on real blockers and safety/concurrency/memory/architecture baselines—never overruling visual or aesthetic choices you already approved. The C11 engine enforces `[gate].max_rework_rounds` and `rework_overlap_threshold` (default `2` / `0.50`) across both explicit `rework_of` and implicit overlapping artifacts/outputs at `start-task` and `finish` (with immediate `rework_circuit_breaker` signals on `review`), requiring a user/director-recorded single-round `escalation_ref=S-*` to authorize any post-escalation rework.
3. **Self-Evolution & Error Correction (Execution Trace Reconciliation, Rule Loop & Model Health)**
   - **Automated Trace Recording + Claim-vs-Actual Reconciliation**: While AI works, the engine records which cards it actually viewed and selected, which gates ran, and which files changed on disk—then reconciles that trace against what the AI claims at handoff, immediately flagging any mismatch (`claim_vs_actual: MISMATCH`).
   - **4-Dimensional Attribution (Including Model Capability Scoring)**: When something breaks, trace it across four axes instead of guessing: (1) the rule card is wrong/unclear, (2) context grew too long or compacted, (3) tools/environment broke, or (4) the model still drifted in a fresh green-zone session with clear rules and healthy tools. For case (4), **the engine surfaces objective `model × role` scorecard data for you to decide whether to switch models—AI never silently swaps an assigned model on its own**.

---

## 2. 3-Minute Zero-Friction Setup (Pure Local Mode, Zero External Servers)

Whether you are an experienced user or trying `dao` for the first time, **no external database, no internal server, and no hand-edited config files are required**—get running in 3 steps:

### Step 1: One-Command Build & Install (Installed on Local System Disk for Stability)

**macOS / Linux:**
```bash
bash scripts/install.sh
```
> The script verifies the mandatory default baseline flow `yong/code-flow` is present (which `ti/update` framework self-upgrades also reuse directly, keeping only framework-specific differences), checks build tools, fetches the public DM v3.5.4 C11 foundation (`https://github.com/dm-mdz/dm.git`) automatically if not present locally, compiles `dao`, atomically installs it to `~/.local/bin/dao` (alongside the read-only OpenCode probe adapter `dao_probe_opencode.py` and batch GUI reviewer `cua_batch_runner.py`), and initializes local machine path variables.

**Windows (PowerShell):**
```powershell
powershell -ExecutionPolicy Bypass -File scripts/install.ps1
```
> Full native Windows support (C11 + CMake + Ninja): compiles and atomically installs `%USERPROFILE%\.local\bin\dao.exe`, syncs `dao_probe_opencode.py`, `cua_batch_runner.py`, and host `SKILL.md`, builds `dao-code`/`dao-video` when present, and runs CTest and card-library checks automatically.

### Step 2: One-Command Environment Check
```bash
dao --root "$PWD" doctor
```
Checks the repo layout, local binary location and version, card library health, AI host skill/MCP hooks, and confirms **Pure Local Mode** is ready—finishing with a copy-paste starter prompt.

### Step 3: Attach the Skill (or Inject Managed `AGENTS.md` Guardrails) and Start in Plain Language
Attach `ti/skill/dao/SKILL.md` to your AI host (or run `dao --root "$PWD" inject-agents` to safely inject a managed anti-drift block checked by Guard 7b `<= 18 KB` into `AGENTS.md` without touching any of your existing rules), then tell AI what you want in plain language:

> **You**: *"Strictly follow the dao skill and help me build a lightweight desktop utility."*  
> **AI (Thin Lead)**: Explains how the team works in 2 plain sentences and asks 2–3 key clarifying questions in the same turn (no jargon lectures).  
> - **One-off small task**: Automatically uses the built-in L0 public default pack (inheriting all shared pitfalls and guardrails) and starts immediately with zero config.  
> - **Long-term project / channel / book**: Asks 3 plain multiple-choice questions and generates your private L1 preference pack automatically so it learns your habits and red lines.  
> - **Brand-new domain (e.g., podcasting, research papers, curriculum design)**: Launches the domain bootstrap wizard (primary research → workflow, roles & minimal seed cards → 1 `A/B/C` approval round → 3 automated checks → straight into real work).

### Quick Setup for Common AI Hosts (OpenCode / Codex / DeepSeek)

> **Identity Isolation Rule**: A persistent `dao mcp` server is **strictly for the single Thin Lead identity**. All concurrent subagents must invoke the CLI with an explicit `--name "<role·id>"` (e.g. `--name "核心·alpha"`) to prevent identity cross-talk.

1. **OpenCode (Skill Symlink + Auto Read-Only SQLite Context Probe)**
   - Link the core skill into OpenCode's skills directory (replace `<DAO_ROOT>` with your local clone path):
     ```bash
     mkdir -p ~/.config/opencode/skills
     ln -sfn "<DAO_ROOT>/ti/skill/dao" ~/.config/opencode/skills/dao
     ```
   - Register the Thin Lead persistent MCP server in `~/.config/opencode/opencode.json` (concurrent workers still use CLI `--name`):
     ```json
     {
       "mcp": {
         "dao": {
           "type": "local",
           "command": ["dao", "--root", "<DAO_ROOT>", "--flow", "code-flow", "--name", "总监·main", "mcp"]
         }
       }
     }
     ```
   - **Automatic Context Probe**: `bash scripts/install.sh` atomically installs `dao_probe_opencode.py` alongside `dao` in `~/.local/bin/`. Running `dao usage-probe` or `dao finish` from any directory automatically queries `~/.local/share/opencode/opencode.db` strictly in read-only mode (`?mode=ro`, zero writes, zero external dependencies).

2. **OpenAI Codex (Skill Symlink + MCP Snippet + Session-Handoff Fallback)**
   - Link the skill into `~/.codex/skills/dao`:
     ```bash
     mkdir -p ~/.codex/skills
     ln -sfn "<DAO_ROOT>/ti/skill/dao" ~/.codex/skills/dao
     ```
   - Add the Thin Lead MCP server to `~/.codex/config.toml` (single Thin Lead identity only; concurrent workers use CLI `--name`):
     ```toml
     [mcp_servers.dao]
     command = "dao"
     args = ["--root", "<DAO_ROOT>", "--flow", "code-flow", "--name", "总监·main", "mcp"]
     ```
   - The C11 engine natively reads Codex rollout JSONL for dual-metric context health. In CLI setups where spawning or resuming persistent sub-sessions is unavailable, degrade cleanly to **file handoffs (whiteboard / standalone handoff note / `STATE.md`) + fresh sessions at stage boundaries**—never cram multi-role long tasks into one aging session.

3. **DeepSeek / 128K-Window Models & Dual-Layer Harness Adaptation (`[harness.*]`)**
   - Configure `pre_compact_warn_ratio` and `[context_health.model_windows]` in `ti/config.toml` so pre-compaction sync reminders scale automatically to each model's context window instead of relying on a hardcoded 400K threshold:
     ```toml
     [context_health]
     pre_compact_warn_ratio = 0.70

     [context_health.model_windows]
     "deepseek-chat" = 128000
     "deepseek-reasoner" = 128000
     ```
   - A 128K-window model automatically triggers `PRE_COMPACT_SYNC_ADVISED` at 70% (~90K tokens) to flush the whiteboard and `STATE.md`, sharing the exact same green/yellow/red handoff lifecycle as larger-window models.
   - **Dual-Layer Harness Registry**: Register outer orchestrators (`orchestrator`, e.g., `botflow`) and inner runtimes (`runtime`, e.g., `antigravity_cli`/`codex`/`opencode`) under `[harness.<id>]` in `ti/config.toml`. `dao start-task`, `status`, `doctor`, and `usage-probe` automatically emit `active_harness` (active harness card list and capability flags), falling back seamlessly to `ti/shi/public/harness/shi-ti-harness-default.md` when running standalone.
   - **W3 Denoised Reconciliation, Design-Review Gate & Cross-Host Sync**: Supports optional `[gate].require_design_review_stages` (`lane="light"` / `design_review_ref`) and structured `dao review` `problems[]` for recurrence clustering and scoring; `finish` reconciliation deterministically filters `.dao/`, record logs, and CRLF-only noise while keeping all anti-fabrication gates strict; `dao --flow ti sync` and read-only `cross_host_records` in `dao doctor` keep multi-host ledgers in sync (see `ti/qi/public/dao-c/README.md`).
   - **Production `[gate]` R3 Level Triage & P0 Root-Cause Attestation**: Enforces `max_rework_rounds=3`, `p0_max_rework_rounds=2`, `p0_hard_ceiling_rounds=4`, `director_max_unlocks=1`, `director_max_p0_new_root_unlocks=2`, `require_structured_problem_on_fail=true`, and `block_p2_only_fail=true` (P2-only rejections blocked with `P2_SHOULD_PASS_AND_LOG`; P1 R3 emits `DIRECTOR_TRIAGE_REQUIRED`; same-root/unattested/4-round-ceiling P0 and P1 R4 emit `BOSS_ESCALATION_REQUIRED`; independent QA `prior_p0_closed=true` with disjoint valid `root_cause_key` values routes to repair-only `[director_p0_new_root_unlock]` keeping `P0_TOLERANCE_FORBIDDEN` absolute); explicit `tolerance_ref=S-*` tolerance surfaces active `tolerated_debts` across `trace`/`status`/`queue`/`report`.
   - **Deterministic Gate Tokens, `[judge_hook]`, External-Repo `oss-check` & Gitlink A-5 Early Notice (`DAO-144`)**: Replaces C11 NL keyword guessing with deterministic markers & params (`[SCALE_OVERRIDE=GRANTED]`, `[SPRINT_AUTH=GRANTED]`, `[L3-LIVE=VERIFIED]`, `[DOUBLES_AUDIT=VERIFIED_NONE]` never bypassing `127.0.0.1`, `work_class`, `actor_tier`, `bottom_line_hit`); adds optional `[judge_hook]` in `ti/config.toml` (`enabled=false` default, zero external deps, `DAO_JUDGE_HOOK_URL` and generic `BOTFLOW_EVAL_URL` `POST /api/v1/ai/eval` `{prompt, input, schema, timeout_ms}` with zero dao-private fields); extends `dao oss-check` with `--target`/`--terms-file`/`--exclude`/`--include` for full-tree external repos (empty fail-closed; `oss-export` stays dao-repo only); adds symmetric `A5_START_PROBE_UNVERIFIED` early notice and strict `160000` gitlink submodule verification.
   - **Scoring Calibration, Dual-Front Self-Audit & Modality Slots (`DAO-147`/`190`/`191`)**: Calibrates `[score]` in `ti/config.toml` against self-rating inflation (`require_ext_for_good=true`, `self=0.15`, `doubt=50.0`, `na_penalty_below=0.0`, `long_unused_task_window=300` with a `7d` anti-burst floor and full `DAO_LAYER_SHI` exemption); supports `problem.card="none"` for pure code bugs and `dao judge batch_filter=unmatched_attr` (`dry_run=true` default); adds read-only **`dao self-audit`** (and `dao report kind=self_audit`, keeping MCP at 44 tools) tracking `R1..R6_OVERDUE_OPEN_TASKS` (incl. `UPSTREAM_CONVERGENCE_ALERT`) and `L7..L8` with `sparrow_samples[]`, `thinking_router_ptr` (pointing to zero-Turn-0-bloat on-demand `shu-ti-thinking-router`), and `observable_outcome_target`; `select-chain` emits **`upfront_self_check`** for own-turn dev self-verification; `[gate].modality_slots` (body default `["general"]`, `<=5` natural physical-verification classes per flow validated via `MODALITY_SLOTS_OVERFLOW`/`MODALITY_SLOT_INVALID`) and advisory-first `[gate].strict_gate_proposal_check=false` prevent both one-size-fits-all overfitting and unbounded taxonomy sprawl.

### Optional: Trusted-LAN Proposal Hub (`dao serve --bind` + `DAO_HUB_URL` / `hub.json`)

> **Pure Local Mode stays 100% default**: without `--bind`, `dao serve` listens strictly on `127.0.0.1`; when **both** `DAO_HUB_URL` is unset **and** no local `~/.dao-local/hub.json` (`$DAO_LOCAL_DIR/hub.json`) is configured, CLI and MCP perform **zero network I/O**.

For multi-machine setups, you can optionally run a central proposal hub on a trusted LAN so remote machines file and resolve framework gaps immediately without waiting for `git push` or manual `dao sync`:

- **Fail-Closed Hub Startup**: Generate a 0600 token file (`>= 24` printable ASCII chars; plaintext CLI `--hub-token` is intentionally unsupported) and run `dao --root "<DAO_ROOT>" --flow ti serve --bind <LAN_IP> --port 8765 --hub-token-file "<TOKEN_FILE>"` (refuses to bind non-loopback without a valid token; enforces `Host` anti-DNS-rebinding with optional `--allow-host` and no `*`). On untrusted networks, keep the hub on `127.0.0.1` and connect over an SSH tunnel or VPN.
- **Zero-Split-Brain Remote Forwarding**: When you explicitly configure `DAO_HUB_URL="http://<LAN_IP>:8765"` (with `DAO_HUB_TOKEN_FILE` or `DAO_HUB_TOKEN`) or local `~/.dao-local/hub.json` (`$DAO_LOCAL_DIR/hub.json`), CLI and MCP forward **only the 3 proposal-loop tools** (`report-gap`, `queue`, `resolve-gap`) and `dao doctor` probes hub connectivity (`hub_connectivity`) while all other 41 execution, review, and write tools stay local; forwarded requests transmit caller headers (role/name/platform/device) and the proposal body solely to that user-configured LAN hub. Network or auth failures fail fast with zero silent local fallback (pass `--no-hub` to bypass per call).
- **Least Privilege & Zero Git Conflicts**: `DAO_HUB_TOKEN` allows only the 3 proposal tools plus read-only LAN dashboard views (optional `DAO_HUB_PROPOSE_TOKEN` further restricts remote nodes to `report-gap`, `whoami`, and `lock-status`); all card writes, approvals, sidecar proxies, uploads, and host audits return `403`. The Hub writes solely to its own `<HUB_DEVICE>.jsonl` (zero Git merge conflicts) while preserving original caller identity and `origin_device` (see `ti/qi/public/dao-c/README.md`).

---

## 3. Core Architecture: How `dao` Works at a Glance

### 1. Philosophy & Decoupling Workflows (`shi`) from the Rule Library

`dao` organizes practical experience using classical first-principles layering—**`dao / fa / shu / qi / shi`**, **Yin / Yang (Fixed vs. Open-Ended)**, and **Core (`ti`) vs. Domain (`yong`)**:

- **`dao`, `fa`, `shu`, `qi` = Queryable Modular Rule Library**:
  - **Dao (`dao`)**: Fundamental goals and non-negotiable bottom lines.
  - **Fa (`fa`)**: Methodology chosen to reach those goals.
  - **Shu (`shu`)**: Concrete techniques and battle-tested patterns.
  - **Qi (`qi`)**: Deterministic tools, scripts, and automated gates.
  - Upper layers govern lower layers; lower layers support upper layers. When something goes wrong, pinpoint and fix a single card instead of rewriting everything. Combined with a clock-hands evolution pace (`qi`/`shu` iterate fast, `fa` evolves steadily, `dao` stays heaviest and most stable), rules get sharper over time.
- **`shi/` = Workflows & Role Manuals That Drive the Library**:
  - Static rules alone won't stop AI from skipping steps; `shi/` defines the stages, roles, exact core tool calls, and handoffs.
  - **Unified 3-Part Layout for Every Workflow & Role `.md` (Diagrams + Prose in One Canonical File)**: (1) **Sequence Diagram First** (showing how roles interact with the dedicated `Core dao Engine & Library` swimlane); (2) **Flowchart Second** (main steps, branches, and fallbacks); (3) **Plain-Language Rules Third** (boundaries, checklists, and escape hatches).
- **Yin Pinned by ID, Yang Queried Dynamically (Zero Drift Between Workflows and Cards)**:
  - **Yin (fixed rules / hard baselines / deterministic tool steps)**: Workflows pin exact card IDs and order; `dao check` validates every reference (including inside Mermaid blocks) to prevent broken links.
  - **Yang (creative / analytical / aesthetic / multi-option steps)**: Workflows never hardcode fragile option lists—they only record a **stable anchor (`entry dao card ID + step goal`)**. At runtime, AI queries `dao search` with that anchor and its role; the engine filters by `roles:`, ranks by Bayesian real-run scores (hiding weak cards), and boosts project-pinned cards from preference packs. **Add or update Yang cards freely—workflow docs never go stale.**
  - **Missing Yang Cards Never Stall Work**: After reviewing the top 3 candidates and confirming none fit, log why via `dao nocard` and execute → prove it works via testing and final QA → semi-automatically draft a trial card from the real execution trace and submit for review and approval.
- **Formal Reusable Flows vs. `tmp/` One-Off Flows**: Standard reusable workflows live in formal directories; rapidly changing one-off tasks go into `protected/tmp/` or `private/tmp/`—used once and discarded without polluting the formal library or leaking into open-source exports.

### 2. Dual-Orthogonal 3×3 Inheritance Model

Two independent 3-tier inheritance axes work together so you only specify differences without duplicating rules:

| Inheritance Axis | Priority Order (Highest → Lowest) | Purpose |
| --- | --- | --- |
| **Vertical: Business Specialization** | **`L2 Series / Sub-Client / Volume` → `L1 Project / Channel / Style Pack` → `L0 Default Public Pack`** | Hard-capped at 2 `parent:` hops (L3 forbidden to prevent nesting bloat); one-off work uses L0 directly, long-term projects create L1/L2 |
| **Horizontal: Visibility Scope** | **`private` (personal / local) → `protected` (team / internal, non-OSS) → `public` (open-source baseline)** | Controls access and OSS export boundaries; more private scopes override more public ones |

- **Conflict Resolution Rule**: Resolve vertically from most specific to most general (`L2 → L1 → L0`), and within the same tier horizontally from most private to most public (`private → protected → public`).

### 3. Four Role Dimensions + 4-Level Scheduling Terms (Pipeline / Release / Train / Carriage) + Elastic Formation

All domain flows and core self-upgrades share the same four role dimensions (merging the old Agent vs. Bot split), with **at most 3 hierarchy levels**. **Scheduling policy belongs in `dao` rules while outer orchestration software stays unopinionated**. The entire repository standardizes on four scheduling levels: **Pipeline** (execution lane; steady single-pipeline staggered multi-train relay, expandable up to `<= 4` domain architects on heavy multi-train work) → **Release** (release packaging unit; 3 trains sealed per release—or 5 under approved sprint—with a consolidated pre-release final QA) → **Train** (scope-frozen acceptance unit; freeze on start where only P0a/P0b/P0c `WIP <= 1` or valid `pre-S5a` Event B swap-forward may preempt, and P1 + small-P2 anti-starvation mix before dispatch; see `shu-ti-dynamic-scheduler`) → **Carriage** (disjoint parallel build unit inside a train, `<= 15` files). Teams operate a **dual-pool staffing model** (cross-train reused roles live in the **resident core pool** for warm cache and are never retired; burst spikes or one-off tasks use the **elastic ephemeral pool** and retire cleanly on close, while any ephemeral role repeatedly spawned `>= 2` consecutive trains or `>= 2` independent tasks/trains in a cycle triggers a promotion-to-resident proposal, exempting single-train parallel sibling bursts) and **model/vendor-neutral dynamic selection** (models are chosen per complexity, risk, heterogeneity, and quota/`dao model-stats`—enforced by C11 gate **M3** blocking hardcoded model SKUs in `ti/*/public/`—while runtime unauthorized model switching remains forbidden). **Mode A (steady cost sweet spot)** caps concurrency at `<= 5` (`<= 7` on event boards), while **Mode B (user-approved sprint)**—explicitly approved in the whiteboard—relaxes the whitelist up to `<= 9` and automatically falls back to Mode A at milestone close. Both modes enforce an **anti-over-splitting floor** (`< 3` files / `< 200` lines / `< 8` turns stay unsplit), single-host heavy builds `<= 2`, 4 `N=1` serial fallbacks (scoped to **same-task/same-train final QA `N=1`**, where cold-blind review prefers a **`Clean Fresh Session`** on the resident independent QA while preserving global redlines and forbidding a second clean on R1→R2 rework, falling back to elastic zero-compact QA clones only when the resident QA is busy on disjoint vertical domains or standalone small fixes), an **asymmetric dual channel** (telegraphic English upward/peer vs. verbatim downward user redlines via `dao settled(scope=全局)` → `active_redlines`), and event-first anti-stall guardrails (see `fa-ti-orchestrate` / `shi-ti-harness-default`):

1. **Thin Lead (Single Top Interface · User Assistant)**: Aligns user intent, routes tasks, maintains the whiteboard, broadcasts 5-checkpoint two-line dashboard progress (see `shu-ti-dynamic-scheduler`), arbitrates cross-domain contracts, and **reviews before approving (`dao approve`) without personally running `dao write` or acting as a bug-relay bottleneck, while owning the 4-anchor loop so it never degrades into a passive chat router**.
2. **Vertical Domain Architect / Lead ("Think + Build" per Domain)**: For medium/large work, splits 1–3 vertical domains (expandable up to `<= 4` domain architects on heavy multi-train flows; 1 unique Test Lead and 1 unique QA Lead globally; direct reports `<= 7` recommended / `<= 9` hard cap) where each architect owns domain design, runs a **post-build design-consistency gate**, maintains a **Lookahead pre-scheduled queue** (`>= 1` contract-frozen independent task buffered per resident lane) driven strictly by verified throughput, queue admission, and physical backpressure brakes (small exempt, zero percentage utilization target bands, clean 3-pool separation & whitelist accounting, drain verify-only, zero fake work on empty queues; see `shu-ti-dynamic-scheduler`), and handles Round-1 in-domain QC rework directly; strictly obeys the **dual-condition split & anti-inversion redline** (high-context architects stay out of routine execution even with `<= 3` reports; light-function `<= 3`-report leads operate `30%–40%` orchestration + `50%–60%` hands-on player-coach).
3. **Execution Pool ("Build")**: Operates under **independent-boundary admission + handoff-immediate-release** (disjoint carriages enter the pipeline directly; handing off an immutable artifact/snapshot immediately frees the worker to pick up the next Lookahead task without sitting idle for downstream review, while rejections trigger rework priority preemption back to the warm original session) alongside standalone small fixes (embedded small fixes branch off evergreen `trunk` in an isolated worktree, merge first once verified, and later mergers rebase/resolve conflicts and re-verify). A **dedicated Integration Role** is spun up on demand only when `>= 3` vertical domains require complex runtime integration.
4. **Oversight Line ("Verify", Strictly Independent)**: Cleanly separates **Testing (QC)** (autonomous live verification with in-domain defects routed straight to the owning domain architect) from **QA** (one single independent zero-compact review per task/train, capped at `<= 2` rounds—preferring **`Clean Fresh Session`** on resident independent QA with global redlines preserved and no second clean on R1→R2 rework, using elastic zero-compact QA clones only when resident QA is busy on disjoint domains or standalone small fixes, followed by a consolidated **pre-release final QA** per Release).

**Objective 4-Tier Task Sizing (Anti-Over-Engineering & Anti-Over-Splitting):**

| Size Tier | Objective Criteria | Active Formation (Mode A Steady / Mode B Approved Sprint) |
| --- | --- | --- |
| **Small (Micro)** | Only 1 role/module + `<= 2` files (or `<= 1` chapter / `<= 3` shots) + no cross-module handoff | Strictly `N=1`: Thin Lead dispatches **1 execution AI** for a 10–30 line brief design → 1 upfront 3-in-1 light audit → build & test → 1 closing independent review (zero-audit shipping forbidden; only pure read-only, comments/formatting, or 1-line typo fixes are exempt); never split across workers |
| **Embedded Standalone Small Fix** | Localized defect or tweak decoupled from an in-flight train | Branch an isolated worktree from evergreen **`trunk`**, pass real `dao` + QC + independent zero-compact QA (preferring resident QA Clean Fresh Session), and **merge first** into `trunk`; later-merging larger branches `rebase`, resolve conflicts, and re-verify |
| **Medium (Single-Domain / Standard Train)** | 2–3 roles/modules, or 2–3 parallel execution AIs within one cohesive domain | **1 Vertical Domain Architect / Domain Lead** owns think+build and dispatches disjoint carriages under the anti-over-splitting floor (steady `<= 5`); QC routes in-domain defects straight to the lead; 1 independent QA pass after testing is green (preferring resident QA Clean Fresh Session) |
| **Large Project / Multi-Train Pipeline** | `>= 4` modules/clients, or `>= 2` vertical domains, or `>= 3` cross-module seams | 2–3 (up to `<= 4` on heavy flows) Vertical Domain Architects freeze cross-domain contracts under **single-pipeline staggered multi-train relay** (dual-pool staffing + Mode A `<= 5` / board `<= 7`; user-approved Mode B sprint `<= 9` with automatic fallback) + conditional Integration Role (`>= 3` domains) + resident QA Clean Fresh Session (elastic clones only when busy) + Release **pre-release consolidated final QA** |

> **Anti-Trimming & Anti-Zero-Audit Iron Rule**: Sizing only trims headcount and heavy documentation—**never design, testing, live verification, or independent audit** (only pure read-only Q&A/checks, pure comments/formatting, and 1-line typos are exempt), and never cut baselines just because process weight is questioned.

### 4. Rule-Change Discipline & Top-Level Macro Maintenance Tools

Beyond day-to-day card lookup and task handoff, **top-level macro tools** that govern the `dao` framework itself are strictly separated by role and trigger:

| Tool Category | Commands | Who Operates | When Triggered |
| --- | --- | --- | --- |
| **1. Install, Health & Anchor Injection** | `install.sh` / `install.ps1` (system-disk atomic install), `dao doctor` (environment check), `dao check-vars`, `dao inject-agents` (managed `AGENTS.md` block, Guard 7b `<= 18 KB`) | **User** (first setup) / **Core Dev** (post-upgrade refresh) | First install, machine migration, or after framework upgrades |
| **2. Framework Lock & Settled Decisions** | `dao lock` / `dao unlock` (`ti/data/dao.lock` lock/unlock to protect framework from accidental edits), `dao settled` (record/revoke locked user decisions) | **User only** (or Thin Lead quoting user verbatim) | Stay locked during normal business runs; unlock temporarily for framework upgrades, then re-lock immediately |
| **3. Macro Inspection, Attribution & Model Health** | `dao queue` (signals/triggers/pending approvals), `dao self-audit` (dual-front radar), `dao judge` (attribution & closing issues), `dao report` (change logs & core stats), `dao export` (episode ledger), `dao model-stats` (`model × role` scorecard), `dao replay` | **Thin Lead** (mandatory at train/release close) / **Core Design** (upgrade analysis) | Train/Release closeouts, recurring-pitfall audits, or model capability reviews |
| **4. Flow Bootstrap, Gap Resolution, Approval & Write** | `dao init-flow`, `dao report-gap` / `resolve-gap` (MPSC cross-flow gap filing & U5 closure), `dao draft` / `batch-draft`, `dao approve` (review-before-approve credential), `dao write` (atomic write using credential) | Business chats only `report-gap` (`draft` for private packs); **Core Dev** drafts & writes with approved credential; **Thin Lead / User** approves & closes via `resolve-gap` | Framework self-upgrades (`update/`); strict **review-before-approve and approve/write separation** (core, merges/retirements, new structures, and medium+ `dao`/`fa` changes require user approval) |
| **5. Library Validation, Coupled Guard & OSS Export** | `dao check` (cards + layout + Mermaid card IDs + calibrated 6-layer size caps & 48 KB cascade ceiling + `--prose-audit` read-only `>900B` long-line telemetry), `dao couple-check` (`LINT.IfChange/ThenChange` + `ti/coupled.toml` coupled-file guard), `dao oss-check` / `dao oss-export` (3-tier whitelist gate), `dao sync`, `dao serve` (offline Web UI), `dao mcp` (multi-flow MCP server) | **Core Dev / Core Test / Core QA** (every change); **User** (Web dashboard or OSS releases) | After any card/engine change, cross-machine sync, dashboard viewing, or before OSS export |

- **Framework Lock Red Line**: Locking only protects framework rules, source code, and config—**it never blocks daily card searches, automatic trace logging, task handoffs, or submitting proposals (use `dao report-gap` for framework rule/capability gaps; use `dao draft` only for project private preference packs)**. While locked, engine write paths hard-block mutations (and self-unlock is intentionally omitted from MCP), while `AGENTS.md` guardrails also forbid bypassing the tool via raw file editors. All framework changes are escalated to the user, and remote pushes require explicit authorization.

---

## 4. Engineering Foundation & Repository Layout

### 1. Pure C11 Single-Binary Tooling (Zero External Runtime Dependencies)

Built on the cross-platform **[`DM v3.5.4`](https://github.com/dm-mdz/dm.git)** C11 foundation (reusing `public/ext` `json`/`proc`/`http`/`crypto` extensions) as statically linked single binaries for macOS, Linux, and Windows:

| Tool | Source Path | Summary |
| --- | --- | --- |
| **`dao` (Core Engine)** | `ti/qi/public/dao-c/` | Card & Mermaid ID validator (calibrated 6-layer caps: `dao 9/11 KB`, `fa 11/13 KB`, `shu 12/14 KB`, `qi 14/16 KB`, `shi_flow 15/18 KB` with `<= 10 KB` pure body excl. Frontmatter & Mermaid, `shi_pack 10/12 KB`, `<= 48 KB` 4-layer cascade ceiling, `size_exempt = 0` baseline), `40+` full governance tools, CLI / resilient multi-flow MCP / offline Web UI (`dao serve`) with optional trusted-LAN proposal hub (`--bind` + `DAO_HUB_URL`), design-artifact entry gate (`require_artifacts_stages`), red-zone start hard-block (`block_red_start`), R3 Director triage & explicit `tolerance_ref` debt tracking (`tolerated_debts`), delivery receipt & readiness gate (`delivery_receipt` / `deliverable`), one-command chain selection (`select-chain`), multi-card batch sync (`batch-draft` → `approve` → `write`), framework lock & managed `AGENTS.md` injection (`lock` / `inject-agents`), dual-metric context alerts & post-compaction `STATE.md` capsule, execution trace & claim-vs-actual reconciliation, `model × role` scorecard (`model-stats`), 3-tier OSS whitelist gate (`oss-check` / `oss-export`), environment diagnostics (`doctor`), and domain scaffolding (`init-flow`) |
| **`dao-code` (Software Tooling)** | `yong/code-flow/qi/public/dao-code/` | Optional engineering service: document review archiving, test-case & issue lifecycle tracking, external build-gate orchestration (Pure Local Mode runs `code-flow` end-to-end without starting this service) |
| **`dao-video` (Video Tooling)** | `yong/video-flow/qi/public/dao-video/` | Deterministic audiovisual gates: framing rules, asset blacklist, character-level subtitle diffing, handoff validation, spend ledger, and unified final gate |

### 2. Repository Layout (Core vs. Domain + 3-Tier Isolation)

```text
dao/
├── README.md / README.en.md                             # Bilingual overview (100% plain language)
├── scripts/install.{sh,ps1}                             # macOS/Linux & Windows one-command build, atomic system-disk install & var init
├── .githooks/                                           # Commit & push hooks (graceful Pure Local Mode fallback)
├── ti/                                                  # Core (100% domain-neutral)
│   ├── config.toml                                      # Single global config source of truth
│   ├── coupled.toml                                     # Coupled-file guard rules (used by dao couple-check)
│   ├── skill/dao/SKILL.md                               # Canonical core AI skill
│   ├── {dao, fa, shu, qi}/{public, protected, private}/ # Core principles, methods, techniques & C11 engine
│   ├── data/records/                                    # Core self-upgrade ledger (--flow ti)
│   └── shi/{public, protected, private}/                # Core workflows & role baselines
│       ├── shi-ti-lead.md                               # Top Thin Lead entry (under public/)
│       ├── entry/                                       # Cold-start routing flow
│       ├── base/                                        # L0 4-dimension roles & common execution baseline
│       ├── harness/                                     # Multi-harness host adaptation packs (L0 default + L1 platform, <=2 hops)
│       └── update/{shi-ti-update-flow.md, roles/}       # Core self-upgrade delta flow (reuses mandatory code-flow, keeps 5 core differences)
└── yong/                                                # Domain flows (five isolated domain flows)
    ├── code-flow/                                       # Software engineering flow (mandatory default baseline flow)
    ├── video-flow/                                      # Video production flow
    ├── novel-flow/                                      # Long-form novel writing flow
    ├── ops-flow/                                        # Omni-channel operations & intelligence flow
    └── theme-flow/                                      # Cross-device visual theme & skin flow
        ├── README.md / config.toml / skill/<flow>/SKILL.md
        ├── {dao, fa, shu, qi}/{public, protected, private}/
        ├── data/records/                                # Built-in local JSONL ledger
        └── shi/{public, protected, private}/
            ├── workflow/{shi-<flow>-workflow.md, roles/}# Formal workflows, sequence/flow diagrams & role manuals
            ├── pack/                                    # 3×3 preference packs (L0 public → L1 project → L2 sub-item)
            └── tmp/                                     # One-off temporary flows (protected/private only, never OSS)
```

> **3-Tier OSS Iron Rule**: `public` is 100% project- and brand-neutral for open-source export; `protected` (team rules & external research `lib/`) and `private` (local configs, private packs, `tmp/`, real ledgers `data/records/`, `dao.lock`) stay strictly internal and are hard-blocked by `dao oss-check` and `dao oss-export`.

---

## 5. High-Frequency Command Cheat Sheet

```bash
# 1. Install, run diagnostics, lock framework & inject minimal AGENTS.md guardrails
bash scripts/install.sh          # Windows: powershell -ExecutionPolicy Bypass -File scripts/install.ps1
dao --root "$DAO_ROOT" doctor
dao --root "$DAO_ROOT" inject-agents --target ./AGENTS.md
dao --root "$DAO_ROOT" lock     # unlock with: dao --root "$DAO_ROOT" unlock

# 2. Full library, layout, Mermaid card-ID, card-size & coupled-file audit (0 errors expected; all 5 flows + ti via check --all-flows)
dao --root "$DAO_ROOT" check --all-flows
dao --root "$DAO_ROOT" --flow code-flow check --prose-audit
dao --root "$DAO_ROOT" --flow video-flow check
dao --root "$DAO_ROOT" --flow novel-flow check
dao --root "$DAO_ROOT" --flow ops-flow check
dao --root "$DAO_ROOT" --flow theme-flow check
dao --root "$DAO_ROOT" couple-check   # Check LINT.IfChange/ThenChange anchors & ti/coupled.toml groups

# 3. Role-filtered search & view (--all-roles for full library; --expand-must for required companions)
dao --root "$DAO_ROOT" --flow code-flow --name "核心·alpha" search "内存安全"
dao --root "$DAO_ROOT" --flow code-flow --name "核心·alpha" view dao-code-truth --expand-must

# 4. Low-friction execution loop (one-command chain select + one-step finish with auto trace & health probe)
dao --root "$DAO_ROOT" --flow code-flow --name "核心·alpha" select-chain cards='["dao-code-truth","fa-code-verify","qi-code-build-gates"]' reason="core module verification"
dao --root "$DAO_ROOT" --flow code-flow --name "核心·alpha" finish achieved=达到 effect=5 result="unit tests and live run passed" outputs='["src/foo.c"]'

# 5. Pending queues (including quiet signals), model×role scorecard & multi-card batch sync
dao --root "$DAO_ROOT" --flow code-flow --role 总监 queue section=triggers include_quiet=true
dao --root "$DAO_ROOT" --flow code-flow model-stats
dao --root "$DAO_ROOT" --flow ti batch-draft --from-git dao-v5 --what "0.2.1 upgrade" --root-cause "close empirical gaps" --level 中 --episode dao-021

# 6. Offline local Web dashboard (127.0.0.1, Mermaid rendering + model scorecard), optional trusted-LAN hub, or full multi-flow MCP
dao --root "$DAO_ROOT" --flow code-flow serve
dao --root "$DAO_ROOT" --flow ti serve --bind <LAN_IP> --port 8765 --hub-token-file "<TOKEN_FILE>"
dao --root "$DAO_ROOT" --flow code-flow --name "总监·mac" mcp

# 7. 3-tier OSS whitelist audit, clean export & one-command new domain flow scaffold
dao --root "$DAO_ROOT" oss-check
dao --root "$DAO_ROOT" oss-export /tmp/dao_oss_release
dao --root "$DAO_ROOT" init-flow podcast-flow --title "播客制作流" --roles "策划,录制剪辑,测试,质检"
```

### Coupled-File Guard Quick Usage (`LINT.IfChange/ThenChange` + `ti/coupled.toml`)

- **File-level groups**: Declare files that must stay in sync under `[couple.<id>]` in `ti/coupled.toml` (e.g., `ti/config.toml` ↔ `README.md` / `README.en.md`).
- **Block-level anchors**: Wrap tightly coupled sections with Google-style comment pairs so `dao couple-check` flags forgotten companion edits:
  ```markdown
  <!-- LINT.IfChange(code_qa_gates) -->
  ...core rule section that must stay in sync with its companion file...
  <!-- LINT.ThenChange(yong/code-flow/shi/public/workflow/roles/shi-code-team.md:code_qa_gates) -->
  ```

- **Five Domain Flow Entry Points**: [Software Engineering `code-flow` (Mandatory Default)](yong/code-flow/README.md) | [Long-Form Novel `novel-flow`](yong/novel-flow/README.md) | [Video Production `video-flow`](yong/video-flow/README.md) | [Operations & Intelligence `ops-flow`](yong/ops-flow/README.md) | [Visual Theme & Skin `theme-flow`](yong/theme-flow/README.md)
