# Privacy Policy

`dao` is a local-first engineering workflow framework, card library, and C11 CLI/MCP engine.

## No Telemetry or Tracking

- `dao` collects **zero** telemetry, usage analytics, crash reports, or behavioral tracking data.
- `dao` performs **no** automatic background network calls or phone-home checks.
- The local web UI (`dao serve`) bundles its static assets (including the Inter font in `web/inter.css`) offline and makes no third-party CDN requests.

## Local Storage Model

All operational state and private configuration remain strictly on your local machine and are gitignored and excluded from open-source exports:

- **Execution records and runtime state**: `ti/data/records/`, `yong/*/data/`, `.dao/`
- **Private machine configuration and term guardrails**: `ti/qi/private/`, `yong/*/qi/private/`
- **Read-only host probes**: Optional local probes (such as `dao_probe_opencode.py` or Codex rollout JSONL readers) inspect local session logs in read-only mode on your own machine to compute context health metrics and never transmit data externally.

## Third-Party AI / Media Endpoints (BYO)

Any LLM, image, audio, or external API endpoint used alongside `dao` workflows is strictly Bring-Your-Own (BYO) and explicitly configured by you. Data sent to those endpoints is governed by the privacy terms of the provider you choose.
