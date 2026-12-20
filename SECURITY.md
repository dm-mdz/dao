# Security Policy

## Supported Versions

| Version / Branch | Supported |
| --- | --- |
| `0.2.x` (`dao-v5` / `main`) | Yes |
| Earlier versions | No |

## Reporting a Vulnerability

Please **do not** open a public GitHub issue for security vulnerabilities.

Instead, report vulnerabilities privately through **GitHub Security Advisories** ("Security" tab -> "Report a vulnerability" in this repository). Include:

1. A clear description of the vulnerability and affected component (`dao-c`, `dao-code`, `dao-video`, CLI, MCP, or local web server).
2. Minimal reproduction steps or proof-of-concept input.
3. Expected security impact and any suggested mitigation.

We aim to acknowledge reports promptly and coordinate a fix before public disclosure.

## Security Posture

- **Local-First Binding**: `dao serve` and companion HTTP/MCP adapters bind strictly to `127.0.0.1` (loopback) by default and do not expose network services externally unless explicitly configured by the user.
- **No Outbound Telemetry**: `dao` emits zero telemetry, analytics, or background phone-home traffic.
- **Mandatory OSS Export Gate**: `dao oss-check` and `dao oss-export` enforce three-tier visibility isolation (`public/`, `protected/`, `private/`), secret/token detection, hardcoded local-path detection, non-public card reference checks, and local `private_terms.toml` scanning before any open-source export.
- **Credential Hygiene**: Secrets, API keys, and tokens must never be committed to the repository; store credentials outside the repository (e.g., under `RUNTIME_ROOT/secrets` or OS keychains) and reference them via environment variables or local gitignored configuration.
