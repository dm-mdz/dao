# Contributing to `dao`

Thank you for your interest in contributing to `dao`.

## License for Contributions

This project is licensed under the **Apache License, Version 2.0** (see `LICENSE`).
By submitting a pull request or patch, you agree that your contribution is licensed under the Apache License, Version 2.0 (inbound = outbound), without any additional terms or conditions.

## Coding Standards (C11 & `DM`)

All C11 components (`ti/qi/public/dao-c`, `yong/code-flow/qi/public/dao-code`, `yong/video-flow/qi/public/dao-video`) follow the `DM` C11 coding standard:

- **Compiler warnings**: Clean builds under C11 with `-Wall -Wextra -Werror` (GCC/Clang) and `/W4 /WX` (MSVC).
- **Control flow & scope**: No `goto` in new code; keep file-local helpers `static` with internal naming prefixes.
- **Parameter annotations**: Use `dm_in`, `dm_out`, and `dm_io` consistently on function parameters.
- **Dependencies**: Do not modify vendored `DM` / `libuv` sources directly inside `dao`; target `DM v3.5.4+` via `-DDM_ROOT=<path>` or `-DDM_FETCH_GIT=ON`.

## Three-Tier Visibility Discipline

`dao` separates artifacts into three visibility tiers:

- `public/` — Generic rules, tools, templates, and C11 engines eligible for open-source distribution.
- `protected/` — Team-shared internal material (isolated from OSS exports).
- `private/` — Local machine configuration, secrets, and private term guardrails (gitignored and isolated from OSS exports).

Never place personal hostnames, absolute local filesystem paths, credentials/tokens, or private project IDs inside any `public/` card, test, script, or top-level document.

## Pre-PR Verification Gates

Before opening a pull request, run and verify all applicable checks:

1. **C11 Unit Tests**:
   ```bash
   ctest --test-dir <build_dir> --output-on-failure
   ```
2. **Card Library & Prose Audit**:
   ```bash
   dao check --all-flows --prose-audit
   ```
3. **Open-Source Readiness Gate**:
   ```bash
   dao oss-check
   ```
4. **Coupled File Consistency Gate**:
   ```bash
   dao couple-check
   ```
