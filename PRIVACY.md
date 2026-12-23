# Privacy Policy

`dao` is a local-first engineering workflow framework, card library, and C11 CLI/MCP engine.

## No Telemetry or Tracking

- `dao` collects **zero** telemetry, usage analytics, crash reports, or behavioral tracking data.
- `dao` performs **no** automatic background network calls or phone-home checks.
- Pure local mode (**zero network I/O**) holds by default when **both** `DAO_HUB_URL` is unset **and** no local `~/.dao-local/hub.json` (`$DAO_LOCAL_DIR/hub.json`) is configured.
- The local web UI (`dao serve`) bundles its static assets (including the Inter font in `web/inter.css`) offline and makes no third-party CDN requests.

## Optional Trusted-LAN Hub (User-Configured)

- When you explicitly configure a trusted LAN Hub via `DAO_HUB_URL` or `~/.dao-local/hub.json` (`$DAO_LOCAL_DIR/hub.json`), CLI and MCP forward **only** the 3 proposal-loop tools (`report-gap`, `queue`, `resolve-gap`), and `dao doctor` probes hub connectivity (`GET /api/lock-status` and unpushed-gap diff check).
- Forwarded calls transmit caller headers (`X-Dao-Caller-Role`, `X-Dao-Caller-Name`, `X-Dao-Caller-Platform`, `X-Dao-Caller-Device`) and the proposal payload solely to that user-configured LAN hub, which stores caller identity and `origin_device` in its own local ledger. Pass `--no-hub` to bypass hub forwarding per call.

## Local Storage Model

All operational state and private configuration remain strictly on your local machine and are gitignored and excluded from open-source exports:

- **Execution records and runtime state**: `ti/data/records/`, `yong/*/data/`, `.dao/`
- **Private machine configuration and term guardrails**: `ti/qi/private/`, `yong/*/qi/private/`
- **Read-only host probes**: Optional local probes (such as `dao_probe_opencode.py` or Codex rollout JSONL readers) inspect local session logs in read-only mode on your own machine to compute context health metrics and never transmit data externally.

## Third-Party AI / Media Endpoints (BYO)

Any LLM, image, audio, or external API endpoint used alongside `dao` workflows is strictly Bring-Your-Own (BYO) and explicitly configured by you. Data sent to those endpoints is governed by the privacy terms of the provider you choose.
