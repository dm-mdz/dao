# dao-code

`dao-code` is a standalone C11 engineering gate and three-ledger engine (document review & immutable archives, staged test-case execution with SHA-256 evidence, and issue tracking with non-swallowing recurrence enforcement) built on top of `DM v3.5.4` (`https://github.com/dm-mdz/dm.git`).

## Build

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

To build with AddressSanitizer + UndefinedBehaviorSanitizer:

```bash
cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DDC_ENABLE_ASAN=ON
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
```

If `DM` is installed outside the default relative workspace path, pass `-DDM_ROOT=/path/to/dm` or enable `-DDM_FETCH_GIT=ON`.

## Legacy Data Migration

Use `tools/migrate_legacy.py` (Python 3 standard library only, idempotent, supports `--dry-run`) to migrate legacy SQLite `.db` or JSON `.db.json` review/testcase/tracker stores:

```bash
python3 tools/migrate_legacy.py \
  --data-dir /path/to/dao-code-data \
  --doc-review /path/to/legacy-doc.db \
  --testcases /path/to/legacy-tc.db \
  --tracker /path/to/legacy-tracker.db
```
