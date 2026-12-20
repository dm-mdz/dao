# dao-video

`dao-video` is a cross-platform C11 deterministic production gate engine built on top of `DM v3.5.4` (`https://github.com/dm-mdz/dm.git`, using `dm_ext_json`, `dm_ext_proc`, and `dm_ext_http` with `DM_ENABLE_TLS=OFF`, zero external runtime dependencies).

## Modules

- **`vid_aroll`**: Deterministic A-roll EDL validation (5 hard rules, block merging, stable sorting, source-length checks, and byte-exact `edl_sha` fingerprinting).
- **`vid_blacklist`**: Intrusive DM red-black tree (`<dm/rbtree.h>`) blocked source/action blacklist enforcement with zero tolerance.
- **`vid_sub_diff`**: Lock-script / `tts_lines.json` / `.srt` / `.ass` / JSON subtitle punctuation-stripped bounded Myers diff, Resolve pure-numeric image stem rejection, and stay-duration formula checks.
- **`vid_handoff`**: Cross-post handoff linter (naming rules, vague-word zero tolerance, canonical `base_dir` path-escape prevention, and lock-free `sha256` verification).
- **`vid_ledger`**: Overflow-proof integer micro-unit `spend-ledger/1` reconciliation and S8 6-piece release-pack completeness checks.
- **`vid_gate`**: Unified S4–S8 stage gate orchestrator with streaming WAV header duration checks, strict independent-review conclusion verification, `--warn-only` + `--user-quote` audit logging, and Markdown/JSON report emission.

## Build & Test

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Pass `-DDM_ROOT=/path/to/dm` or `-DDM_FETCH_GIT=ON` (fetches `https://github.com/dm-mdz/dm.git` tag `v3.5.4`) if `DM` is not at the default relative path (`../DM`, `../dm`, or `../DM_simple`).
