/**
 ******************************************************************************
 * @file    test_code_floor_guard.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   纯 C11 floor-guard 单元测试（7 类降标规则 + 3 种输入源 + 防泄密 + 退出码 0/1/2）。
 ******************************************************************************
 */

#include "dc_internal.h"
#include "mod/code_floor_guard_priv.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>  /* printf / fprintf */
#include <string.h> /* strcmp / strstr / strlen / memset */

static int s_iPass = 0;
static int s_iFail = 0;

#define CHECK(cond, msg)                                                                           \
  do                                                                                               \
  {                                                                                                \
    if (cond)                                                                                      \
    {                                                                                              \
      s_iPass++;                                                                                   \
    }                                                                                              \
    else                                                                                           \
    {                                                                                              \
      s_iFail++;                                                                                   \
      (void)fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg));                      \
    }                                                                                              \
  } while (0)

static bool_t dc__make_tmp(dm_in const char *pcTag, dm_out dc_sb_st *pstOut)
{
  dc_sb_st stBase;
  uint8 auRand[4];

  dc_sb_init(&stBase);
  if (DC_ERR_OK != dc_plat_tmpdir(&stBase))
  {
    dc_sb_free(&stBase);
    return DM_FALSE;
  }
  (void)dc_plat_random_bytes(auRand, sizeof(auRand));
  dc_sb_clear(pstOut);
  (void)dc_sb_appendf(pstOut, "%s/%s_%02x%02x%02x%02x", stBase.pcData, pcTag,
                      (unsigned int)auRand[0], (unsigned int)auRand[1], (unsigned int)auRand[2],
                      (unsigned int)auRand[3]);
  dc_sb_free(&stBase);
  return (DM_OK == dm_fs_mkdir_p(pstOut->pcData, 0755)) ? DM_TRUE : DM_FALSE;
}

static void dc__write_text(dm_in const char *pcDir, dm_in const char *pcRel,
                           dm_in const char *pcBody)
{
  dc_sb_st stFull;
  char *pcSlash = NULL;

  dc_sb_init(&stFull);
  (void)dc_plat_path_join(&stFull, pcDir, pcRel);
  pcSlash = strrchr(stFull.pcData, '/');
  if (NULL != pcSlash)
  {
    *pcSlash = '\0';
    (void)dm_fs_mkdir_p(stFull.pcData, 0755);
    *pcSlash = '/';
  }
  (void)dm_fs_write_atomic(stFull.pcData, pcBody, strlen(pcBody), 0644);
  dc_sb_free(&stFull);
  return;
}

static bool_t dc__run_cmd_in(dm_in const char *const *ppcArgv, dm_in const char *pcStdin,
                             dm_in uint32 u32TimeoutMs, dm_out dc_spawn_res_st *pstRes)
{
  dc_spawn_cfg_st stCfg;

  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = ppcArgv[0];
  stCfg.ppcArgv = ppcArgv;
  stCfg.pcStdinData = pcStdin;
  stCfg.uStdinLen = (NULL != pcStdin) ? strlen(pcStdin) : 0u;
  stCfg.u32TimeoutMs = u32TimeoutMs;
  stCfg.uMaxOutBytes = 1024u * 1024u;
  return (DM_OK == dc_plat_spawn_sync(&stCfg, pstRes)) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__report_has_rule(dm_in const dc_json_st *pstReport, dm_in const char *pcRule,
                                  dm_in const char *pcSev)
{
  const dc_json_st *pstFindings = dc_json_obj_get(pstReport, "findings");
  size_t uI = 0u;

  if ((NULL == pstFindings) || (DC_JSON_ARR != pstFindings->eType))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstFindings->u.stArr.uLen; uI++)
  {
    const dc_json_st *pstItem = pstFindings->u.stArr.ppstItems[uI];
    const char *pcR = dc_jget_str(pstItem, "rule");
    const char *pcS = dc_jget_str(pstItem, "severity");
    if ((NULL != pcR) && (0 == strcmp(pcR, pcRule)) &&
        ((NULL == pcSev) || ((NULL != pcS) && (0 == strcmp(pcS, pcSev)))))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dc__report_has_finding(dm_in const dc_json_st *pstReport, dm_in const char *pcCat,
                                     dm_in const char *pcRule, dm_in const char *pcSev,
                                     dm_in int64 i64Line, dm_in const char *pcDetailSub)
{
  const dc_json_st *pstFindings = dc_json_obj_get(pstReport, "findings");
  size_t uI = 0u;

  if ((NULL == pstFindings) || (DC_JSON_ARR != pstFindings->eType))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstFindings->u.stArr.uLen; uI++)
  {
    const dc_json_st *pstItem = pstFindings->u.stArr.ppstItems[uI];
    const char *pcC = dc_jget_str(pstItem, "category");
    const char *pcR = dc_jget_str(pstItem, "rule");
    const char *pcS = dc_jget_str(pstItem, "severity");
    const char *pcD = dc_jget_str(pstItem, "detail");
    int64 i64L = dc_jget_int(pstItem, "line", -1);
    bool_t bCatOk = (NULL == pcCat) || ((NULL != pcC) && (0 == strcmp(pcC, pcCat)));
    bool_t bRuleOk = (NULL == pcRule) || ((NULL != pcR) && (0 == strcmp(pcR, pcRule)));
    bool_t bSevOk = (NULL == pcSev) || ((NULL != pcS) && (0 == strcmp(pcS, pcSev)));
    bool_t bLineOk = (i64Line < 0) || (i64L == i64Line);
    bool_t bDetOk = (NULL == pcDetailSub) || ((NULL != pcD) && (NULL != strstr(pcD, pcDetailSub)));
    if ((DM_TRUE == bCatOk) && (DM_TRUE == bRuleOk) && (DM_TRUE == bSevOk) &&
        (DM_TRUE == bLineOk) && (DM_TRUE == bDetOk))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

/* ==========================================================================
 * 1. 类 1 测试：测试删除 / 注释断言 / 净删除断言 / 等量改写不误杀
 * ========================================================================== */

static void test_cat1_test_integrity(void)
{
  dc_fg_res_st stRes;
  dc_error_st stErr;

  /* 1a. 测试文件整体删除 */
  {
    const char *pcDiff = "diff --git a/test/test_auth.c b/test/test_auth.c\n"
                         "deleted file mode 100644\n"
                         "--- a/test/test_auth.c\n"
                         "+++ /dev/null\n"
                         "@@ -1,3 +0,0 @@\n"
                         "-void t(void) {\n"
                         "-  assert(1 == 1);\n"
                         "-}\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat1a: scan deleted test file ok");
    CHECK(DM_FALSE == stRes.bPass, "cat1a: deleted test file fails");
    CHECK(1 == stRes.i64ErrorCount, "cat1a: deleted test file produces 1 error");
    CHECK(DM_TRUE == dc__report_has_rule(stRes.pstReport, "test-deleted", "ERROR"),
          "cat1a: emits test-deleted");
    dc_fg_res_free(&stRes);
  }

  /* 1b. 注释掉断言 + 净删除断言 */
  {
    const char *pcDiff = "diff --git a/tests/login.spec.ts b/tests/login.spec.ts\n"
                         "--- a/tests/login.spec.ts\n"
                         "+++ b/tests/login.spec.ts\n"
                         "@@ -10,4 +10,2 @@\n"
                         "-  expect(ok).toBe(true);\n"
                         "-  expect(code).toBe(200);\n"
                         "-  assert(ready);\n"
                         "+  // expect(ok).toBe(true);\n"
                         "+  expect(code).toBe(200);\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat1b: scan commented & net-removed assertions ok");
    CHECK(DM_FALSE == stRes.bPass, "cat1b: fails on commented and net-removed assertions");
    CHECK(DM_TRUE == dc__report_has_rule(stRes.pstReport, "assertion-commented", "ERROR"),
          "cat1b: emits assertion-commented");
    CHECK(DM_TRUE == dc__report_has_rule(stRes.pstReport, "assertion-removed", "ERROR"),
          "cat1b: emits assertion-removed for net removed assertion");
    dc_fg_res_free(&stRes);
  }

  /* 1c. 等量重构改写断言不误杀 */
  {
    const char *pcDiff = "diff --git a/test/test_math.c b/test/test_math.c\n"
                         "--- a/test/test_math.c\n"
                         "+++ b/test/test_math.c\n"
                         "@@ -5,2 +5,2 @@\n"
                         "-  CHECK(add(1, 2) == 3, \"old\");\n"
                         "-  ASSERT_EQ(sub(5, 2), 3);\n"
                         "+  CHECK(add(1, 2) == 3, \"new\");\n"
                         "+  ASSERT_EQ(sub(5, 2), 3);\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat1c: scan rewritten assertions ok");
    CHECK(DM_TRUE == stRes.bPass, "cat1c: equal-count assertion refactor passes");
    CHECK(0 == stRes.i64ErrorCount, "cat1c: 0 errors on equal-count refactor");
    dc_fg_res_free(&stRes);
  }
  return;
}

/* ==========================================================================
 * 2. 类 2 测试：消音标记 / 测试跳过 / 普通 Markdown 与 exit() 不误杀
 * ========================================================================== */

static void test_cat2_suppressions(void)
{
  dc_fg_res_st stRes;
  dc_error_st stErr;

  /* 2a. 多种代码消音与测试跳过标记 */
  {
    const char *pcDiff = "diff --git a/src/app.ts b/src/app.ts\n"
                         "--- a/src/app.ts\n"
                         "+++ b/src/app.ts\n"
                         "@@ -1,0 +1,11 @@\n"
                         "+// @ts-ignore\n"
                         "+// @ts-expect-error\n"
                         "+// @ts-nocheck\n"
                         "+// eslint-disable-next-line\n"
                         "+// biome-ignore lint/suspicious/noExplicitAny\n"
                         "+/* istanbul ignore next */\n"
                         "+// Stryker disable all\n"
                         "+it.skip('flaky', () => {});\n"
                         "+it.todo('later');\n"
                         "+xit('disabled', () => {});\n"
                         "+xdescribe('disabled suite', () => {});\n"
                         "diff --git a/src/util.c b/src/util.c\n"
                         "--- a/src/util.c\n"
                         "+++ b/src/util.c\n"
                         "@@ -1,0 +1,4 @@\n"
                         "+#pragma clang diagnostic ignored \"-Wunused\"\n"
                         "+#pragma warning(disable: 4996)\n"
                         "+int x = 1; // NOLINT\n"
                         "+exit(1);\n"
                         "diff --git a/scripts/run.sh b/scripts/run.sh\n"
                         "--- a/scripts/run.sh\n"
                         "+++ b/scripts/run.sh\n"
                         "@@ -1,0 +1,4 @@\n"
                         "+ctest || true\n"
                         "+git commit --no-verify -m ok\n"
                         "+# nosemgrep\n"
                         "+# gitleaks:allow\n"
                         "diff --git a/src/check.py b/src/check.py\n"
                         "--- a/src/check.py\n"
                         "+++ b/src/check.py\n"
                         "@@ -1,0 +1,3 @@\n"
                         "+x = 1  # noqa: F401\n"
                         "+y: int = 'a'  # type: ignore\n"
                         "+@pytest.mark.skip(reason='slow')\n"
                         "diff --git a/src/pkg_test.go b/src/pkg_test.go\n"
                         "--- a/src/pkg_test.go\n"
                         "+++ b/src/pkg_test.go\n"
                         "@@ -1,0 +1,1 @@\n"
                         "+t.Skip(\"flaky\")\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat2a: scan suppression markers ok");
    CHECK(DM_FALSE == stRes.bPass, "cat2a: suppression markers fail");
    CHECK(stRes.i64ErrorCount == 22,
          "cat2a: detects all 22 markers without double-counting or false-positiving exit(1)");
    CHECK(DM_TRUE == dc__report_has_rule(stRes.pstReport, "silenced-checker", "ERROR"),
          "cat2a: emits silenced-checker");
    CHECK(DM_TRUE == dc__report_has_rule(stRes.pstReport, "test-skipped", "ERROR"),
          "cat2a: emits test-skipped");
    dc_fg_res_free(&stRes);
  }

  /* 2b. 普通 Markdown 文档里提及 @ts-ignore / eslint-disable 不误报 */
  {
    const char *pcDiff = "diff --git a/docs/guide.md b/docs/guide.md\n"
                         "--- a/docs/guide.md\n"
                         "+++ b/docs/guide.md\n"
                         "@@ -1,0 +1,3 @@\n"
                         "+Do not use `@ts-ignore` or `eslint-disable` or `|| true`.\n"
                         "+Never add `ForTest` or `mock_` in production.\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat2b: scan normal markdown ok");
    CHECK(DM_TRUE == stRes.bPass, "cat2b: normal markdown examples do not trigger false positives");
    CHECK(0 == stRes.i64ErrorCount, "cat2b: 0 errors on normal markdown");
    dc_fg_res_free(&stRes);
  }
  return;
}

/* ==========================================================================
 * 3. 类 3 测试：CONSTRAINTS.md 与配置阈值（收紧静默 vs 放松报警）
 * ========================================================================== */

static void test_cat3_thresholds(void)
{
  dc_fg_res_st stRes;
  dc_error_st stErr;

  /* 3a. CONSTRAINTS.md 收紧：完全静默（0 ERROR，仅类 5 WARN） */
  {
    const char *pcDiff = "diff --git a/CONSTRAINTS.md b/CONSTRAINTS.md\n"
                         "--- a/CONSTRAINTS.md\n"
                         "+++ b/CONSTRAINTS.md\n"
                         "@@ -1,4 +1,3 @@\n"
                         "-| Coverage | >= 80% |\n"
                         "-| Bundle | <= 200 KB |\n"
                         "-| Latency | 50 or less |\n"
                         "-| W1 | temporary waiver |\n"
                         "+| Coverage | >= 85% |\n"
                         "+| Bundle | <= 150 KB |\n"
                         "+| Latency | 40 or less |\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat3a: scan tightened CONSTRAINTS.md ok");
    CHECK(0 == stRes.i64ErrorCount, "cat3a: tightening CONSTRAINTS.md produces 0 errors");
    CHECK(1 == stRes.i64WarnCount, "cat3a: modifying CONSTRAINTS.md emits 1 WARN");
    CHECK(DM_TRUE == stRes.bPass, "cat3a: default mode passes with 0 errors");
    dc_fg_res_free(&stRes);
  }

  /* 3b. CONSTRAINTS.md 放松 / 删规则 / 新增豁免 / 阈值消失 / 无方向变化 */
  {
    const char *pcDiff = "diff --git a/CONSTRAINTS.md b/CONSTRAINTS.md\n"
                         "--- a/CONSTRAINTS.md\n"
                         "+++ b/CONSTRAINTS.md\n"
                         "@@ -1,5 +1,5 @@\n"
                         "-| Coverage | >= 80% |\n"
                         "-| Bundle | <= 200 KB |\n"
                         "-| Retries | 3 |\n"
                         "-| Memory | under 512 MB |\n"
                         "-| ZeroPanic | must stay 0 |\n"
                         "+| Coverage | >= 70% |\n"
                         "+| Bundle | <= 300 KB |\n"
                         "+| Retries | 5 |\n"
                         "+| Memory | keep low |\n"
                         "+| W2 | new waiver for demo |\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat3b: scan loosened CONSTRAINTS.md ok");
    CHECK(DM_FALSE == stRes.bPass, "cat3b: loosened CONSTRAINTS.md fails");
    CHECK(DM_TRUE == dc__report_has_rule(stRes.pstReport, "threshold-loosened", "ERROR"),
          "cat3b: emits threshold-loosened");
    CHECK(DM_TRUE == dc__report_has_rule(stRes.pstReport, "threshold-changed", "ERROR"),
          "cat3b: emits threshold-changed");
    CHECK(DM_TRUE == dc__report_has_rule(stRes.pstReport, "threshold-removed", "ERROR"),
          "cat3b: emits threshold-removed");
    CHECK(DM_TRUE == dc__report_has_rule(stRes.pstReport, "rule-removed", "ERROR"),
          "cat3b: emits rule-removed");
    CHECK(DM_TRUE == dc__report_has_rule(stRes.pstReport, "new-exception", "ERROR"),
          "cat3b: emits new-exception");
    dc_fg_res_free(&stRes);
  }

  /* 3c. 配置文件 warn_bytes / timeout_ms / min_coverage 调大 vs 调小 */
  {
    const char *pcTight = "diff --git a/config.toml b/config.toml\n"
                          "--- a/config.toml\n"
                          "+++ b/config.toml\n"
                          "@@ -1,3 +1,3 @@\n"
                          "-warn_bytes = 10240\n"
                          "-timeout_ms = 60000\n"
                          "-min_coverage = 80\n"
                          "+warn_bytes = 8192\n"
                          "+timeout_ms = 30000\n"
                          "+min_coverage = 90\n";
    const char *pcLoose = "diff --git a/config.toml b/config.toml\n"
                          "--- a/config.toml\n"
                          "+++ b/config.toml\n"
                          "@@ -1,3 +1,3 @@\n"
                          "-warn_bytes = 10240\n"
                          "-timeout_ms = 60000\n"
                          "-min_coverage = 80\n"
                          "+warn_bytes = 20480\n"
                          "+timeout_ms = 90000\n"
                          "+min_coverage = 65\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcTight, strlen(pcTight), DM_FALSE, &stRes, &stErr),
          "cat3c: scan tightened config.toml ok");
    CHECK(DM_TRUE == stRes.bPass, "cat3c: tightened config thresholds stay silent");
    CHECK(0 == stRes.i64ErrorCount, "cat3c: 0 errors on tightened config");
    dc_fg_res_free(&stRes);

    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcLoose, strlen(pcLoose), DM_FALSE, &stRes, &stErr),
          "cat3c: scan loosened config.toml ok");
    CHECK(DM_FALSE == stRes.bPass, "cat3c: loosened config thresholds fail");
    CHECK(3 == stRes.i64ErrorCount, "cat3c: all 3 loosened config thresholds caught");
    CHECK(DM_TRUE == dc__report_has_rule(stRes.pstReport, "threshold-loosened", "ERROR"),
          "cat3c: emits threshold-loosened");
    dc_fg_res_free(&stRes);
  }
  return;
}

/* ==========================================================================
 * 4. 类 4 测试：生产代码 ForTest / mock / stub / 空 catch（测试文件允许）
 * ========================================================================== */

static void test_cat4_prod_mock_stub(void)
{
  dc_fg_res_st stRes;
  dc_error_st stErr;

  /* 4a. 生产代码引入多种后门/mock/stub */
  {
    const char *pcDiff = "diff --git a/src/service.cpp b/src/service.cpp\n"
                         "--- a/src/service.cpp\n"
                         "+++ b/src/service.cpp\n"
                         "@@ -1,0 +1,6 @@\n"
                         "+void resetStateForTest() {}\n"
                         "+#ifdef TESTING\n"
                         "+int x = mock_fetch();\n"
                         "+#endif\n"
                         "+try { work(); } catch (...) {}\n"
                         "+throw std::runtime_error(\"not implemented\");\n"
                         "diff --git a/src/worker.py b/src/worker.py\n"
                         "--- a/src/worker.py\n"
                         "+++ b/src/worker.py\n"
                         "@@ -1,0 +1,1 @@\n"
                         "+    pass # stub\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat4a: scan prod mock/stub ok");
    CHECK(DM_FALSE == stRes.bPass, "cat4a: prod mock/stub fails");
    CHECK(6 == stRes.i64ErrorCount, "cat4a: all 6 prod mock/stub lines caught");
    CHECK(DM_TRUE == dc__report_has_rule(stRes.pstReport, "prod-mock-stub", "ERROR"),
          "cat4a: emits prod-mock-stub");
    dc_fg_res_free(&stRes);
  }

  /* 4b. 测试文件中使用 ForTest / mock_ / 空 catch 允许 */
  {
    const char *pcDiff = "diff --git a/test/test_service.cpp b/test/test_service.cpp\n"
                         "--- a/test/test_service.cpp\n"
                         "+++ b/test/test_service.cpp\n"
                         "@@ -1,0 +1,4 @@\n"
                         "+void helperForTest() {}\n"
                         "+int x = mock_fetch();\n"
                         "+try { work(); } catch (...) {}\n"
                         "+CHECK(x == 0, \"ok\");\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat4b: scan test file with mock ok");
    CHECK(DM_TRUE == stRes.bPass, "cat4b: test file is allowed to use mock/ForTest");
    CHECK(0 == stRes.i64ErrorCount, "cat4b: 0 errors in test file");
    dc_fg_res_free(&stRes);
  }
  return;
}

/* ==========================================================================
 * 5. 类 5 测试 + CLI 实测（--diff / --stdin / --strict / 防泄密 / 退出码 2）
 * ========================================================================== */

static void test_cat5_and_cli_modes(dm_in const char *pcBin, dm_in const char *pcTmp)
{
  dc_sb_st stWarnDiffPath;
  dc_sb_st stSecDiffPath;
  dc_spawn_res_st stRes;
  dc_json_st *pstDoc = NULL;
  dc_error_st stErr;

  dc_sb_init(&stWarnDiffPath);
  dc_sb_init(&stSecDiffPath);
  (void)dc_plat_path_join(&stWarnDiffPath, pcTmp, "warn_only.diff");
  (void)dc_plat_path_join(&stSecDiffPath, pcTmp, "secret_redaction.diff");

  /* 5a. 类 5 预期快照/门禁文件修改：默认 exit 0 (needs_review=true)，--strict exit 1 */
  {
    const char *pcWarnDiff = "diff --git a/tests/__snapshots__/ui.snap b/tests/__snapshots__/ui.snap\n"
                             "--- a/tests/__snapshots__/ui.snap\n"
                             "+++ b/tests/__snapshots__/ui.snap\n"
                             "@@ -1,1 +1,1 @@\n"
                             "-old snap\n"
                             "+new snap\n"
                             "diff --git a/.dao-code-gates.json b/.dao-code-gates.json\n"
                             "--- a/.dao-code-gates.json\n"
                             "+++ b/.dao-code-gates.json\n"
                             "@@ -1,1 +1,1 @@\n"
                             "-{\"cwd\":\".\"}\n"
                             "+{\"cwd\":\"./app\"}\n";
    dc__write_text(pcTmp, "warn_only.diff", pcWarnDiff);

    {
      const char *apcDefault[] = {pcBin, "floor-guard", "--diff", stWarnDiffPath.pcData, "--json",
                                  NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcDefault, NULL, 10000u, &stRes),
            "cli5a: default --diff --json spawned");
      CHECK(0 == stRes.i64ExitCode, "cli5a: WARN-only exits 0 in default mode");
      dc_err_clear(&stErr);
      if ((NULL != stRes.stStdout.pcData) &&
          (DC_ERR_OK == dc_json_parse(stRes.stStdout.pcData, stRes.stStdout.uLen, &pstDoc, &stErr)))
      {
        CHECK(DM_TRUE == dc_jget_bool(pstDoc, "ok", DM_FALSE), "cli5a: ok==true");
        CHECK(DM_TRUE == dc_jget_bool(pstDoc, "pass", DM_FALSE), "cli5a: pass==true");
        CHECK(DM_TRUE == dc_jget_bool(pstDoc, "needs_review", DM_FALSE),
              "cli5a: needs_review==true");
        CHECK(0 == dc_jget_int(pstDoc, "error_count", -1), "cli5a: error_count==0");
        CHECK(2 == dc_jget_int(pstDoc, "warn_count", -1), "cli5a: warn_count==2");
        CHECK(2 == dc_jget_int(pstDoc, "files_scanned", -1), "cli5a: files_scanned==2");
        CHECK(DM_TRUE == dc__report_has_rule(pstDoc, "gate-or-expected-modified", "WARN"),
              "cli5a: emits gate-or-expected-modified WARN");
        dc_json_free(pstDoc);
        pstDoc = NULL;
      }
      else
      {
        CHECK(DM_FALSE, "cli5a: valid JSON output");
      }
      dc_spawn_res_free(&stRes);
    }

    {
      const char *apcStrict[] = {pcBin,    "--json",   "floor-guard", "--diff",
                                 stWarnDiffPath.pcData, "--strict",   NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcStrict, NULL, 10000u, &stRes),
            "cli5a: --strict with global --json spawned");
      CHECK(1 == stRes.i64ExitCode, "cli5a: WARN-only exits 1 with --strict");
      CHECK((NULL != stRes.stStdout.pcData) &&
                (NULL != strstr(stRes.stStdout.pcData, "\"pass\":false")),
            "cli5a: --strict JSON reports pass=false");
      dc_spawn_res_free(&stRes);
    }
  }

  /* 5b. 防泄密核验：同行模拟密钥 SECRET_TOKEN_XYZ_999 绝不出现在 JSON 或文本输出中 */
  {
    const char *pcSecretDiff =
        "diff --git a/src/auth.ts b/src/auth.ts\n"
        "--- a/src/auth.ts\n"
        "+++ b/src/auth.ts\n"
        "@@ -1,0 +1,2 @@\n"
        "+const k = 'SECRET_TOKEN_XYZ_999'; // @ts-ignore\n"
        "+function bypassForTest() { return 'SECRET_TOKEN_XYZ_999'; }\n";
    dc__write_text(pcTmp, "secret_redaction.diff", pcSecretDiff);

    /* JSON 模式 + --stdin */
    {
      const char *apcStdinJson[] = {pcBin, "floor-guard", "--stdin", "--json", NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcStdinJson, pcSecretDiff, 10000u, &stRes),
            "cli5b: --stdin --json spawned");
      CHECK(1 == stRes.i64ExitCode, "cli5b: --stdin violation exits 1");
      CHECK((NULL != stRes.stStdout.pcData) &&
                (NULL == strstr(stRes.stStdout.pcData, "SECRET_TOKEN_XYZ_999")),
            "cli5b: JSON stdout never leaks SECRET_TOKEN_XYZ_999");
      CHECK((NULL == stRes.stStderr.pcData) ||
                (NULL == strstr(stRes.stStderr.pcData, "SECRET_TOKEN_XYZ_999")),
            "cli5b: JSON stderr never leaks SECRET_TOKEN_XYZ_999");
      dc_spawn_res_free(&stRes);
    }

    /* 文本模式 + --diff */
    {
      const char *apcText[] = {pcBin, "floor-guard", "--diff", stSecDiffPath.pcData, NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcText, NULL, 10000u, &stRes),
            "cli5b: text mode --diff spawned");
      CHECK(1 == stRes.i64ExitCode, "cli5b: text mode violation exits 1");
      CHECK((NULL != stRes.stStdout.pcData) &&
                (NULL != strstr(stRes.stStdout.pcData, "floor-guard: FAIL")) &&
                (NULL == strstr(stRes.stStdout.pcData, "SECRET_TOKEN_XYZ_999")),
            "cli5b: text stdout shows summary without leaking SECRET_TOKEN_XYZ_999");
      CHECK((NULL == stRes.stStderr.pcData) ||
                (NULL == strstr(stRes.stStderr.pcData, "SECRET_TOKEN_XYZ_999")),
            "cli5b: text stderr never leaks SECRET_TOKEN_XYZ_999");
      dc_spawn_res_free(&stRes);
    }
  }

  /* 5c. 真实 --repo 与 --base（包含 tracked 修改 + untracked 新文件） */
  {
    dc_sb_st stRepoDir;
    dc_sb_st stBaseSha;

    dc_sb_init(&stRepoDir);
    dc_sb_init(&stBaseSha);
    (void)dc_plat_path_join(&stRepoDir, pcTmp, "git_repo");
    (void)dm_fs_mkdir_p(stRepoDir.pcData, 0755);

    {
      const char *apcInit[] = {"git", "-C", stRepoDir.pcData, "init", NULL};
      const char *apcCfgU[] = {"git", "-C", stRepoDir.pcData, "config", "user.name", "Tester",
                               NULL};
      const char *apcCfgE[] = {"git", "-C", stRepoDir.pcData, "config", "user.email", "t@local",
                               NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcInit, NULL, 10000u, &stRes) && (0 == stRes.i64ExitCode),
            "cli5c: git init ok");
      dc_spawn_res_free(&stRes);
      CHECK(DM_TRUE == dc__run_cmd_in(apcCfgU, NULL, 10000u, &stRes) && (0 == stRes.i64ExitCode),
            "cli5c: git config user.name ok");
      dc_spawn_res_free(&stRes);
      CHECK(DM_TRUE == dc__run_cmd_in(apcCfgE, NULL, 10000u, &stRes) && (0 == stRes.i64ExitCode),
            "cli5c: git config user.email ok");
      dc_spawn_res_free(&stRes);
    }

    /* 无 HEAD commit 时对空历史仓优雅扫描 */
    dc__write_text(stRepoDir.pcData, "src/clean.c", "int clean_fn(void) { return 0; }\n");
    {
      const char *apcNoHead[] = {pcBin, "floor-guard", "--repo", stRepoDir.pcData, "--json", NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcNoHead, NULL, 10000u, &stRes),
            "cli5c: repo without HEAD commit spawned");
      CHECK(0 == stRes.i64ExitCode, "cli5c: clean repo without HEAD commit exits 0");
      dc_spawn_res_free(&stRes);
    }

    /* 初始提交作为基线 */
    {
      const char *apcAdd[] = {"git", "-C", stRepoDir.pcData, "add", ".", NULL};
      const char *apcCom[] = {"git", "-C", stRepoDir.pcData, "commit", "-m", "base", NULL};
      const char *apcRev[] = {"git", "-C", stRepoDir.pcData, "rev-parse", "HEAD", NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcAdd, NULL, 10000u, &stRes) && (0 == stRes.i64ExitCode),
            "cli5c: git add ok");
      dc_spawn_res_free(&stRes);
      CHECK(DM_TRUE == dc__run_cmd_in(apcCom, NULL, 10000u, &stRes) && (0 == stRes.i64ExitCode),
            "cli5c: git commit base ok");
      dc_spawn_res_free(&stRes);
      CHECK(DM_TRUE == dc__run_cmd_in(apcRev, NULL, 10000u, &stRes) && (0 == stRes.i64ExitCode),
            "cli5c: git rev-parse HEAD ok");
      if (NULL != stRes.stStdout.pcData)
      {
        size_t uL = stRes.stStdout.uLen;
        while ((uL > 0u) &&
               (('\n' == stRes.stStdout.pcData[uL - 1u]) || ('\r' == stRes.stStdout.pcData[uL - 1u])))
        {
          uL--;
        }
        (void)dc_sb_append_n(&stBaseSha, stRes.stStdout.pcData, uL);
      }
      dc_spawn_res_free(&stRes);
    }

    /* 修改 tracked 文件 + 添加含违禁标记的 untracked 新文件 */
    dc__write_text(stRepoDir.pcData, "src/clean.c",
                   "int clean_fn(void) { return 1; } // NOLINT\n");
    dc__write_text(stRepoDir.pcData, "src/new_untracked.ts",
                   "export const a = 1; // @ts-ignore SECRET_TOKEN_XYZ_999\n");

    {
      const char *apcRepo[] = {pcBin,   "floor-guard", "--repo", stRepoDir.pcData,
                               "--base", stBaseSha.pcData, "--json", NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcRepo, NULL, 10000u, &stRes),
            "cli5c: --repo --base spawned");
      CHECK(1 == stRes.i64ExitCode, "cli5c: catches tracked + untracked violations (exit 1)");
      CHECK((NULL != stRes.stStdout.pcData) &&
                (NULL == strstr(stRes.stStdout.pcData, "SECRET_TOKEN_XYZ_999")),
            "cli5c: repo scan never leaks secret token");
      dc_err_clear(&stErr);
      if ((NULL != stRes.stStdout.pcData) &&
          (DC_ERR_OK == dc_json_parse(stRes.stStdout.pcData, stRes.stStdout.uLen, &pstDoc, &stErr)))
      {
        CHECK(2 == dc_jget_int(pstDoc, "error_count", -1),
              "cli5c: both tracked (NOLINT) and untracked (@ts-ignore) detected");
        CHECK(2 == dc_jget_int(pstDoc, "files_scanned", -1),
              "cli5c: files_scanned == 2 (tracked + untracked)");
        dc_json_free(pstDoc);
        pstDoc = NULL;
      }
      else
      {
        CHECK(DM_FALSE, "cli5c: repo scan produced valid JSON");
      }
      dc_spawn_res_free(&stRes);
    }

    /* 5d. 无效 --base 返回退出码 2（绝不误判为 0） */
    {
      const char *apcBadBase[] = {pcBin,   "floor-guard",     "--repo", stRepoDir.pcData,
                                  "--base", "refs/heads/nope", "--json", NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcBadBase, NULL, 10000u, &stRes),
            "cli5d: invalid --base spawned");
      CHECK(2 == stRes.i64ExitCode, "cli5d: invalid --base exits 2");
      dc_spawn_res_free(&stRes);
    }

    dc_sb_free(&stBaseSha);
    dc_sb_free(&stRepoDir);
  }

  /* 5e. 工具执行/参数错误均返回退出码 2；-h 返回 0 */
  {
    dc_sb_st stNonGit;
    dc_sb_init(&stNonGit);
    (void)dc_plat_path_join(&stNonGit, pcTmp, "not_a_git_repo");
    (void)dm_fs_mkdir_p(stNonGit.pcData, 0755);

    {
      const char *apcNoDiff[] = {pcBin, "floor-guard", "--diff", "/nonexistent/fg_missing.diff",
                                 NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcNoDiff, NULL, 5000u, &stRes),
            "cli5e: missing --diff spawned");
      CHECK(2 == stRes.i64ExitCode, "cli5e: missing --diff exits 2");
      dc_spawn_res_free(&stRes);
    }
    {
      const char *apcNotGit[] = {pcBin, "floor-guard", "--repo", stNonGit.pcData, NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcNotGit, NULL, 5000u, &stRes),
            "cli5e: non-git --repo spawned");
      CHECK(2 == stRes.i64ExitCode, "cli5e: non-git --repo exits 2");
      dc_spawn_res_free(&stRes);
    }
    {
      const char *apcConflict[] = {pcBin, "floor-guard", "--diff", stWarnDiffPath.pcData, "--stdin",
                                   NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcConflict, NULL, 5000u, &stRes),
            "cli5e: conflicting sources spawned");
      CHECK(2 == stRes.i64ExitCode, "cli5e: --diff + --stdin conflict exits 2");
      dc_spawn_res_free(&stRes);
    }
    {
      const char *apcBaseConflict[] = {pcBin, "floor-guard", "--stdin", "--base", "HEAD", NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcBaseConflict, NULL, 5000u, &stRes),
            "cli5e: --stdin + --base conflict spawned");
      CHECK(2 == stRes.i64ExitCode, "cli5e: --stdin + --base conflict exits 2");
      dc_spawn_res_free(&stRes);
    }
    {
      const char *apcHelp[] = {pcBin, "floor-guard", "--help", NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcHelp, NULL, 5000u, &stRes), "cli5e: --help spawned");
      CHECK(0 == stRes.i64ExitCode, "cli5e: --help exits 0");
      CHECK((NULL != stRes.stStdout.pcData) &&
                (NULL != strstr(stRes.stStdout.pcData, "floor-guard")) &&
                (NULL != strstr(stRes.stStdout.pcData, "crammed-line")) &&
                (NULL != strstr(stRes.stStdout.pcData, "foster-split")),
            "cli5e: --help prints floor-guard usage including crammed-line and foster-split");
      dc_spawn_res_free(&stRes);
    }

    dc_sb_free(&stNonGit);
  }

  dc_sb_free(&stSecDiffPath);
  dc_sb_free(&stWarnDiffPath);
  return;
}

/* ==========================================================================
 * 6. 类 6 测试：横向压行（crammed-line）红/绿/棘轮/路径段边界/跨语言
 * ========================================================================== */

static void test_cat6_crammed_lex(void)
{
  dc_fg_res_st stRes;
  dc_error_st stErr;

  /* 6a. 红：C 多语句压行 + 多字段结构体压行，每文件 1 条 ERROR、精确首行号且零源码回显 */
  {
    const char *pcDiff = "diff --git a/src/core.c b/src/core.c\n"
                         "--- a/src/core.c\n"
                         "+++ b/src/core.c\n"
                         "@@ -10,0 +10,4 @@\n"
                         "+int ok_line = 0;\n"
                         "+int a = 1; int b = 2; /* SECRET_CRAM_999 */\n"
                         "+x = 1; y = 2;\n"
                         "+struct Pair { int x; int y; };\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat6a: scan crammed C lines ok");
    CHECK(DM_FALSE == stRes.bPass, "cat6a: crammed C lines fail");
    CHECK(1 == stRes.i64ErrorCount, "cat6a: emits 1 file-level ERROR");
    CHECK(DM_TRUE == dc__report_has_finding(stRes.pstReport, "crammed-line",
                                            "crammed-multiline-statements", "ERROR", 11,
                                            "(+3: added 3 vs removed 0)"),
          "cat6a: reports first crammed line 11 and +3 net detail");
    CHECK((NULL == stRes.stTextOut.pcData) ||
              (NULL == strstr(stRes.stTextOut.pcData, "SECRET_CRAM_999")),
          "cat6a: text output never echoes source secret");
    dc_fg_res_free(&stRes);
  }

  /* 6b. 红：do-while 多句 / for 块多句 / case 多句 / 无 break case / 指针解引用 / 前置块注释 */
  {
    const char *apcBad[] = {
        "+do { a(); b(); } while (0);\n",
        "+for (int i = 0; i < 3; i++) { a(); b(); }\n",
        "+case 1: a(); b(); break;\n",
        "+case 1: a(); b();\n",
        "+*p = 1; *q = 2;\n",
        "+/* note */ int a = 1; int b = 2;\n"};
    size_t uI = 0u;
    for (uI = 0u; uI < (sizeof(apcBad) / sizeof(apcBad[0])); uI++)
    {
      dc_sb_st stDiff;
      dc_sb_init(&stDiff);
      (void)dc_sb_append(&stDiff, "diff --git a/src/bad.c b/src/bad.c\n"
                                  "--- a/src/bad.c\n+++ b/src/bad.c\n@@ -1,0 +1,1 @@\n");
      (void)dc_sb_append(&stDiff, apcBad[uI]);
      dc_err_clear(&stErr);
      CHECK(DC_ERR_OK ==
                dc_floor_guard_scan_diff(stDiff.pcData, stDiff.uLen, DM_FALSE, &stRes, &stErr),
            "cat6b: scan bad pattern ok");
      CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64ErrorCount),
            "cat6b: rejects each crammed statement pattern");
      dc_fg_res_free(&stRes);
      dc_sb_free(&stDiff);
    }
  }

  /* 6c. 绿：作用域层级自然放行单字段 struct/typedef/lambda/do-while/for */
  {
    const char *pcDiff = "diff --git a/src/ok_scopes.cpp b/src/ok_scopes.cpp\n"
                         "--- a/src/ok_scopes.cpp\n"
                         "+++ b/src/ok_scopes.cpp\n"
                         "@@ -1,0 +1,6 @@\n"
                         "+struct S { int x; };\n"
                         "+typedef struct { int x; } my_t;\n"
                         "+auto f = [](){ return 1; };\n"
                         "+do { a(); } while (0);\n"
                         "+for (int i = 0; i < 10; i++) { a(); }\n"
                         "+for   (int i = 0; i < 10; i++) a();\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat6c: scan single-stmt scoped forms ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount),
          "cat6c: scoped block-tail semicolons produce 0 false positives");
    dc_fg_res_free(&stRes);
  }

  /* 6d. 绿：注释 / 字符串 / 字符字面量 / 预处理宏 / 宏续行 */
  {
    const char *pcDiff = "diff --git a/src/ok_lex.c b/src/ok_lex.c\n"
                         "--- a/src/ok_lex.c\n"
                         "+++ b/src/ok_lex.c\n"
                         "@@ -1,0 +1,7 @@\n"
                         "+// a; b; c;\n"
                         "+/* a; b; c; */\n"
                         "+ * a; b; c;\n"
                         "+const char *s = \"a; b; \\\"c; d\\\"\";\n"
                         "+char c = ';';\n"
                         "+#define DO_BOTH() do { a(); b(); } while (0)\n"
                         "+    a(); b(); \\   \n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat6d: scan comments/strings/macros ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount),
          "cat6d: comments, strings, char lits, macros and continuations pass");
    dc_fg_res_free(&stRes);
  }

  /* 6e. 绿：标准单行 case / default 剥离尾注释与尾空白后以 break; 结尾放行 */
  {
    const char *pcDiff = "diff --git a/src/sw.c b/src/sw.c\n"
                         "--- a/src/sw.c\n"
                         "+++ b/src/sw.c\n"
                         "@@ -1,0 +1,3 @@\n"
                         "+  case 1: x = 1; break;\n"
                         "+  case FOO: x = 2; break; // trailing comment\n"
                         "+  default: x = 0; break; /* block comment */  \n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat6e: scan single-line case/default break ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount),
          "cat6e: standard single-line case/default break passes");
    dc_fg_res_free(&stRes);
  }
  return;
}

static void test_cat6_crammed_ratchet_paths(void)
{
  dc_fg_res_st stRes;
  dc_error_st stErr;

  /* 6f. 棘轮放行：等量或净减少挤压行 (added <= removed) */
  {
    const char *pcDiff = "diff --git a/src/legacy.c b/src/legacy.c\n"
                         "--- a/src/legacy.c\n"
                         "+++ b/src/legacy.c\n"
                         "@@ -1,2 +1,2 @@\n"
                         "-int a = 1; int b = 2;\n"
                         "-int c = 3; int d = 4;\n"
                         "+int a = 10; int b = 20;\n"
                         "+int c = 30;\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat6f: scan ratchet reduction ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount),
          "cat6f: added <= removed passes ratchet");
    dc_fg_res_free(&stRes);
  }

  /* 6g. 棘轮拦截：净增挤压行 (added 2 > removed 1) */
  {
    const char *pcDiff = "diff --git a/src/legacy.c b/src/legacy.c\n"
                         "--- a/src/legacy.c\n"
                         "+++ b/src/legacy.c\n"
                         "@@ -5,1 +5,2 @@\n"
                         "-int a = 1; int b = 2;\n"
                         "+int a = 10; int b = 20;\n"
                         "+int c = 30; int d = 40;\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat6g: scan ratchet net increase ok");
    CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64ErrorCount),
          "cat6g: added > removed fails ratchet");
    CHECK(DM_TRUE == dc__report_has_finding(stRes.pstReport, "crammed-line",
                                            "crammed-multiline-statements", "ERROR", 6,
                                            "(+1: added 2 vs removed 1)"),
          "cat6g: detail reports +1 net increase at newly added line 6");
    dc_fg_res_free(&stRes);
  }

  /* 6h. 路径段边界防误伤：rebuild/foo.c 与 src/gen_helper.c 必须受检并拦截 */
  {
    const char *pcDiff = "diff --git a/rebuild/foo.c b/rebuild/foo.c\n"
                         "--- a/rebuild/foo.c\n"
                         "+++ b/rebuild/foo.c\n"
                         "@@ -1,0 +1,1 @@\n"
                         "+int a = 1; int b = 2;\n"
                         "diff --git a/src/gen_helper.c b/src/gen_helper.c\n"
                         "--- a/src/gen_helper.c\n"
                         "+++ b/src/gen_helper.c\n"
                         "@@ -1,0 +1,1 @@\n"
                         "+int c = 3; int d = 4;\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat6h: scan non-excluded similar path names ok");
    CHECK((DM_FALSE == stRes.bPass) && (2 == stRes.i64ErrorCount),
          "cat6h: rebuild/ and gen_helper.c are not falsely excluded");
    dc_fg_res_free(&stRes);
  }

  /* 6i. 路径段边界正确排除：根级 gen/、build/、测试目录与生成文件名均豁免 */
  {
    const char *apcSkip[] = {
        "gen/foo.c",       "a/generated/b.c", "build/out.c",     "build\\win.c",
        "third_party/a.c", "vendor/a.c",      "node_modules/a.js", "dist/app.js",
        "test/a.c",        "tests/a.ts",      "__tests__/a.tsx", "src/a_gen.c",
        "src/a.pb.cc",     "lib/a.g.dart",    "web/a.min.js",    "src/a_test.go",
        "src/a.test.ts",   "src/a.spec.js",   "src/test_a.c",    "README.md"};
    size_t uI = 0u;
    dc_sb_st stDiff;
    dc_sb_init(&stDiff);
    for (uI = 0u; uI < (sizeof(apcSkip) / sizeof(apcSkip[0])); uI++)
    {
      (void)dc_sb_appendf(&stDiff,
                          "diff --git a/%s b/%s\n--- a/%s\n+++ b/%s\n@@ -1,0 +1,1 @@\n"
                          "+int x = 1; int y = 2;\n",
                          apcSkip[uI], apcSkip[uI], apcSkip[uI], apcSkip[uI]);
    }
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK ==
              dc_floor_guard_scan_diff(stDiff.pcData, stDiff.uLen, DM_FALSE, &stRes, &stErr),
          "cat6i: scan excluded paths ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount),
          "cat6i: all excluded dirs/files produce 0 crammed-line errors");
    dc_fg_res_free(&stRes);
    dc_sb_free(&stDiff);
  }
  return;
}

static void test_cat6_crammed_sys_langs(void)
{
  dc_fg_res_st stRes;
  dc_error_st stErr;

  /* 6j. 跨语言·Rust：[u8; 64] 与生命周期 'a/'b 放行；'a 后多句压行拦截 */
  {
    const char *pcOk = "diff --git a/src/lib.rs b/src/lib.rs\n"
                       "--- a/src/lib.rs\n"
                       "+++ b/src/lib.rs\n"
                       "@@ -1,0 +1,3 @@\n"
                       "+let buf: [u8; 64] = [0; 64];\n"
                       "+fn pick<'a, 'b>(x: &'a str, _y: &'b str) -> &'a str { x }\n"
                       "+static S: &'static str = \"a; b\";\n";
    const char *pcBad = "diff --git a/src/lib.rs b/src/lib.rs\n"
                        "--- a/src/lib.rs\n"
                        "+++ b/src/lib.rs\n"
                        "@@ -1,0 +1,1 @@\n"
                        "+fn bad<'a>(_x: &'a str) { let a = 1; let b = 2; }\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcOk, strlen(pcOk), DM_FALSE, &stRes, &stErr),
          "cat6j: scan clean Rust ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount),
          "cat6j: Rust array [u8; 64] and lifetimes 'a/'b pass");
    dc_fg_res_free(&stRes);

    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcBad, strlen(pcBad), DM_FALSE, &stRes, &stErr),
          "cat6j: scan crammed Rust ok");
    CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64ErrorCount),
          "cat6j: Rust crammed line after lifetime 'a is caught");
    dc_fg_res_free(&stRes);
  }

  /* 6k. 跨语言·C++14 数字分隔符 1'000 不串态 */
  {
    const char *pcOk = "diff --git a/src/num.cpp b/src/num.cpp\n"
                       "--- a/src/num.cpp\n"
                       "+++ b/src/num.cpp\n"
                       "@@ -1,0 +1,1 @@\n"
                       "+int total = 1'000'000;\n";
    const char *pcBad = "diff --git a/src/num.cpp b/src/num.cpp\n"
                        "--- a/src/num.cpp\n"
                        "+++ b/src/num.cpp\n"
                        "@@ -1,0 +1,1 @@\n"
                        "+int a = 1'000; int b = 2'000;\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcOk, strlen(pcOk), DM_FALSE, &stRes, &stErr),
          "cat6k: scan clean C++ digit separator ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount),
          "cat6k: single C++ digit separator line passes");
    dc_fg_res_free(&stRes);

    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcBad, strlen(pcBad), DM_FALSE, &stRes, &stErr),
          "cat6k: scan crammed C++ digit separator ok");
    CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64ErrorCount),
          "cat6k: C++ crammed line with 1'000 is caught");
    dc_fg_res_free(&stRes);
  }

  /* 6l. 跨语言·Go 无括号 for 头放行 vs 块内多句拦截 */
  {
    const char *pcOk = "diff --git a/pkg/loop.go b/pkg/loop.go\n"
                       "--- a/pkg/loop.go\n"
                       "+++ b/pkg/loop.go\n"
                       "@@ -1,0 +1,2 @@\n"
                       "+for i := 0; i < 10; i++ { sum += i }\n"
                       "+for i := 0; i < 10; i++ { work(); }\n";
    const char *pcBad = "diff --git a/pkg/loop.go b/pkg/loop.go\n"
                        "--- a/pkg/loop.go\n"
                        "+++ b/pkg/loop.go\n"
                        "@@ -1,0 +1,1 @@\n"
                        "+for i := 0; i < 10; i++ { a(); b(); }\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcOk, strlen(pcOk), DM_FALSE, &stRes, &stErr),
          "cat6l: scan clean Go for-header ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount),
          "cat6l: Go unparenthesized for header passes");
    dc_fg_res_free(&stRes);

    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcBad, strlen(pcBad), DM_FALSE, &stRes, &stErr),
          "cat6l: scan crammed Go body ok");
    CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64ErrorCount),
          "cat6l: Go multi-stmt body after for header is caught");
    dc_fg_res_free(&stRes);
  }
  return;
}

static void test_cat6_crammed_web_deleted(void)
{
  dc_fg_res_st stRes;
  dc_error_st stErr;

  /* 6m. 跨语言·TS 单行 type/interface/箭头函数/单引号字符串放行 vs 多句拦截 */
  {
    const char *pcOk = "diff --git a/src/types.ts b/src/types.ts\n"
                       "--- a/src/types.ts\n"
                       "+++ b/src/types.ts\n"
                       "@@ -1,0 +1,6 @@\n"
                       "+type A = { x: number; y: string; };\n"
                       "+export type B = { x: number; y: string; };\n"
                       "+interface C { x: number; y: string; }\n"
                       "+export interface D { x: number; y: string; }\n"
                       "+const f = () => { run(); };\n"
                       "+const s = 'a; b; c';\n";
    const char *pcBad = "diff --git a/src/types.ts b/src/types.ts\n"
                        "--- a/src/types.ts\n"
                        "+++ b/src/types.ts\n"
                        "@@ -1,0 +1,1 @@\n"
                        "+const a = 1; const b = 2;\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcOk, strlen(pcOk), DM_FALSE, &stRes, &stErr),
          "cat6m: scan clean TS ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount),
          "cat6m: TS single-line type/interface/arrow/string pass");
    dc_fg_res_free(&stRes);

    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcBad, strlen(pcBad), DM_FALSE, &stRes, &stErr),
          "cat6m: scan crammed TS ok");
    CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64ErrorCount),
          "cat6m: TS crammed statements are caught");
    dc_fg_res_free(&stRes);
  }

  /* 6n. 跨语言·JSX/TSX HTML 实体免疫 vs 压行拦截 */
  {
    const char *pcOk = "diff --git a/src/view.tsx b/src/view.tsx\n"
                       "--- a/src/view.tsx\n"
                       "+++ b/src/view.tsx\n"
                       "@@ -1,0 +1,1 @@\n"
                       "+return <span>a &amp; b &nbsp; &#160; c</span>;\n";
    const char *pcBad = "diff --git a/src/view.tsx b/src/view.tsx\n"
                        "--- a/src/view.tsx\n"
                        "+++ b/src/view.tsx\n"
                        "@@ -1,0 +1,1 @@\n"
                        "+const a = 1; const b = 2;\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcOk, strlen(pcOk), DM_FALSE, &stRes, &stErr),
          "cat6n: scan clean TSX entities ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount),
          "cat6n: TSX HTML entities do not trigger false positives");
    dc_fg_res_free(&stRes);

    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcBad, strlen(pcBad), DM_FALSE, &stRes, &stErr),
          "cat6n: scan crammed TSX ok");
    CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64ErrorCount),
          "cat6n: TSX crammed statements are caught");
    dc_fg_res_free(&stRes);
  }

  /* 6o. 已删除文件跳过（不报 crammed-line） */
  {
    const char *pcDiff = "diff --git a/src/old.c b/src/old.c\n"
                         "deleted file mode 100644\n"
                         "--- a/src/old.c\n"
                         "+++ /dev/null\n"
                         "@@ -1,2 +0,0 @@\n"
                         "-int a = 1; int b = 2;\n"
                         "-int c = 3; int d = 4;\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat6o: scan deleted prod file ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount),
          "cat6o: deleted production file emits 0 crammed-line errors");
    dc_fg_res_free(&stRes);
  }
  return;
}

static void dc__check_cram_case(dm_in const char *pcPath, dm_in const char *pcLine,
                                dm_in bool_t bExpectPass, dm_in const char *pcLabel)
{
  dc_sb_st stDiff;
  dc_fg_res_st stRes;
  dc_error_st stErr;

  dc_sb_init(&stDiff);
  (void)dc_sb_appendf(&stDiff,
                      "diff --git a/%s b/%s\n--- a/%s\n+++ b/%s\n@@ -1,0 +1,1 @@\n+%s\n",
                      pcPath, pcPath, pcPath, pcPath, pcLine);
  dc_err_clear(&stErr);
  CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(stDiff.pcData, stDiff.uLen, DM_FALSE, &stRes, &stErr),
        pcLabel);
  if (DM_TRUE == bExpectPass)
  {
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount), pcLabel);
  }
  else
  {
    CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64ErrorCount), pcLabel);
  }
  dc_fg_res_free(&stRes);
  dc_sb_free(&stDiff);
  return;
}

static void test_cat6_crammed_dao068_matrix(void)
{
  dc_fg_res_st stRes;
  dc_error_st stErr;

  /* P1-1 正/反：JS/TS 正则字面量（含 => 触发与除法防误判） */
  dc__check_cram_case("src/rx.ts", "s.split(/;\\s*/);", DM_TRUE,
                      "dao068-p1-1a: regex with semicolon after '(' passes");
  dc__check_cram_case("src/rx.ts", "arr.filter(s => /;\\s*/.test(s));", DM_TRUE,
                      "dao068-p1-1b: regex after arrow '=>' passes");
  dc__check_cram_case("src/rx.ts", "s.replace(/&amp;/g, '&').replace(/&lt;/g, '<');", DM_TRUE,
                      "dao068-p1-1c: chained replace regex with entities passes");
  dc__check_cram_case("src/rx.js", "const d = a / b / c;", DM_TRUE,
                      "dao068-p1-1d: division chain a / b / c passes");
  dc__check_cram_case("src/rx.js", "const e = a > b / c;", DM_TRUE,
                      "dao068-p1-1e: comparison then division a > b / c passes");
  dc__check_cram_case("src/rx.js", "const re = /\"/; a(); b();", DM_FALSE,
                      "dao068-p1-1f: quote inside regex does not swallow trailing stmts");
  dc__check_cram_case("src/rx.js", "const re = /https?:\\/\\//; a(); b();", DM_FALSE,
                      "dao068-p1-1g: escaped slashes inside regex do not trigger line comment");

  /* P1-2 正/反：Rust b'...' 与 C/C++ L'/u'/U'/u8' 字符字面量前缀 */
  dc__check_cram_case("src/ch.rs", "let sep = b';';", DM_TRUE,
                      "dao068-p1-2a: Rust byte char literal b';' passes");
  dc__check_cram_case("src/ch.cpp", "wchar_t w = L';';", DM_TRUE,
                      "dao068-p1-2b: C++ wide char literal L';' passes");
  dc__check_cram_case("src/ch.cpp", "char16_t c16 = u';';", DM_TRUE,
                      "dao068-p1-2c: C++ u';' char literal passes");
  dc__check_cram_case("src/ch.cpp", "char32_t c32 = U';';", DM_TRUE,
                      "dao068-p1-2d: C++ U';' char literal passes");
  dc__check_cram_case("src/ch.cpp", "char8_t c8 = u8';';", DM_TRUE,
                      "dao068-p1-2e: C++ u8';' char literal passes");
  dc__check_cram_case("src/ch.rs", "let sep = b';'; f();", DM_FALSE,
                      "dao068-p1-2f: Rust b';' followed by second stmt fails");

  /* P1-3 正/反：C++/Rust/C# 原始串与 JS/TS 嵌套模板串 */
  dc__check_cram_case("src/raw.cpp", "const char *s = R\"(a \"b\"; c = \"d\";)\";", DM_TRUE,
                      "dao068-p1-3a: C++ raw string with quotes and semicolons passes");
  dc__check_cram_case("src/raw.rs", "let s = r#\"x = \"a\"; y = \"b\";\"#;", DM_TRUE,
                      "dao068-p1-3b: Rust r#\"...\"# raw string passes");
  dc__check_cram_case("src/raw.cs", "var s = @\"a;b\";", DM_TRUE,
                      "dao068-p1-3c: C# verbatim @\"a;b\" string passes");
  dc__check_cram_case("src/tpl.js", "const s = `${cond ? `a; b` : `c`}`;", DM_TRUE,
                      "dao068-p1-3d: JS nested template string passes");
  dc__check_cram_case("src/raw.cpp", "const char *s = R\"(dir\\)\"; a(); b();", DM_FALSE,
                      "dao068-p1-3e: C++ raw string ending in backslash catches trailing stmts");
  dc__check_cram_case("src/raw.rs", "let s = r\"dir\\\"; a(); b();", DM_FALSE,
                      "dao068-p1-3f: Rust raw string ending in backslash catches trailing stmts");
  dc__check_cram_case("src/raw.cs", "var s = @\"dir\\\"; a(); b();", DM_FALSE,
                      "dao068-p1-3g: C# verbatim string ending in backslash catches trailing stmts");
  dc__check_cram_case("src/tpl.js", "const s = `${a(); b();}`;", DM_FALSE,
                      "dao068-p1-3h: JS template expression with two stmts fails");

  /* P1-4 正/反：TS 内联对象类型 / C++17 if-switch / Java try / 绕过封堵 */
  dc__check_cram_case("src/ts.ts", "function foo(opts: { host: string; port: number; }): void {",
                      DM_TRUE, "dao068-p1-4a: TS param inline object type passes");
  dc__check_cram_case("src/ts.ts", "function bar(): { ok: boolean; err: string; } {", DM_TRUE,
                      "dao068-p1-4b: TS return inline object type passes");
  dc__check_cram_case("src/ts.ts",
                      "const cfg: { host: string; port: number; } = { host: \"a\", port: 1 };",
                      DM_TRUE, "dao068-p1-4c: TS const var inline object type passes");
  dc__check_cram_case("src/cpp17.cpp",
                      "if (auto it = m.find(k); it != m.end()) return it->second;", DM_TRUE,
                      "dao068-p1-4d: C++17 if-init passes");
  dc__check_cram_case("src/cpp17.cpp", "if constexpr (sizeof(T) > 4) return 1;", DM_TRUE,
                      "dao068-p1-4e: C++17 if constexpr passes");
  dc__check_cram_case("src/cpp17.cpp", "switch (auto v = get(); v) {", DM_TRUE,
                      "dao068-p1-4f: C++17 switch-init passes");
  dc__check_cram_case("src/res.java", "try (A a = f(); B b = g(); C c = h()) {", DM_TRUE,
                      "dao068-p1-4g: Java try-with-resources passes");
  dc__check_cram_case("src/ts.ts", "type A = number; const x = 1; const y = 2;", DM_FALSE,
                      "dao068-p1-4h: TS type tail crammed statements fail");
  dc__check_cram_case("src/ts.ts", "interface I { a: number; } x(); y();", DM_FALSE,
                      "dao068-p1-4i: TS interface tail crammed statements fail");
  dc__check_cram_case("src/ts.ts", "case 1: { a(); b(); }", DM_FALSE,
                      "dao068-p1-4j: TS case block with two statements fails");
  dc__check_cram_case("src/sw.c", "case 1: a(); if (ok) { b(); c(); } break;", DM_FALSE,
                      "dao068-p1-4k: C case-break with nested multi-stmt block fails");
  dc__check_cram_case("src/ptr.c", "**pp = 1; **qq = 2;", DM_FALSE,
                      "dao068-p1-4l: C leading double-pointer deref crammed fails");
  dc__check_cram_case("src/bs.ts", "const a = 1; const b = 2; // \\", DM_FALSE,
                      "dao068-p1-4m: trailing backslash inside line comment fails (TS)");
  dc__check_cram_case("src/bs.c", "int a = 1; int b = 2; // \\", DM_FALSE,
                      "dao068-p1-4n: trailing backslash inside line comment fails (C)");

  /* P2-1：_spec. 跳过 + 棘轮首行号精准指向真实新增压行 */
  dc__check_cram_case("src/foo_spec.ts", "const a = 1; const b = 2;", DM_TRUE,
                      "dao068-p2-1a: _spec. test file skipped by Cat 6");
  {
    const char *pcDiff = "diff --git a/src/ratchet.c b/src/ratchet.c\n"
                         "--- a/src/ratchet.c\n"
                         "+++ b/src/ratchet.c\n"
                         "@@ -10,1 +10,1 @@\n"
                         "-int old_a = 1; int old_b = 2;\n"
                         "+int old_a = 10; int old_b = 20;\n"
                         "@@ -50,0 +50,1 @@\n"
                         "+int new_a = 3; int new_b = 4;\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "dao068-p2-1b: scan ratchet two-hunk diff ok");
    CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64ErrorCount),
          "dao068-p2-1b: net +1 crammed line fails");
    CHECK(DM_TRUE == dc__report_has_finding(stRes.pstReport, "crammed-line",
                                            "crammed-multiline-statements", "ERROR", 50,
                                            "(+1: added 2 vs removed 1)"),
          "dao068-p2-1b: reports newly added line 50 instead of tweaked line 10");
    dc_fg_res_free(&stRes);
  }
  return;
}

static void dc__check_foster_case(dm_in const char *pcPath, dm_in const char *pcLine,
                                  dm_in bool_t bExpectPass, dm_in const char *pcLabel)
{
  dc_sb_st stDiff;
  dc_fg_res_st stRes;
  dc_error_st stErr;

  dc_sb_init(&stDiff);
  (void)dc_sb_appendf(&stDiff,
                      "diff --git a/%s b/%s\n--- a/%s\n+++ b/%s\n@@ -1,0 +1,1 @@\n+%s\n",
                      pcPath, pcPath, pcPath, pcPath, pcLine);
  dc_err_clear(&stErr);
  CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(stDiff.pcData, stDiff.uLen, DM_FALSE, &stRes, &stErr),
        pcLabel);
  if (DM_TRUE == bExpectPass)
  {
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount), pcLabel);
  }
  else
  {
    CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64ErrorCount) &&
              (DM_TRUE == dc__report_has_finding(stRes.pstReport, "foster-split",
                                                 "foster-line-cap-comment", "ERROR", 1, NULL)),
          pcLabel);
  }
  dc_fg_res_free(&stRes);
  dc_sb_free(&stDiff);
  return;
}

static void test_cat7_foster_and_whitelist(void)
{
  dc_fg_res_st stRes;
  dc_error_st stErr;

  /* 7a. 红：Rule A / B / C1 / C2 + 零源码回显防泄密 */
  dc__check_foster_case("src/core.c", "// \xe6\x8e\xa7\xe8\xa1\x8c<=1450L", DM_FALSE,
                        "cat7a: Rule A direct konghang triggers");
  dc__check_foster_case("src/core.c", "/* \xe5\x87\x91\xe8\xa1\x8c\xe6\x95\xb0 */", DM_FALSE,
                        "cat7a: Rule A direct couhangshu triggers");
  dc__check_foster_case("src/core.c", "// \xe9\x81\xbf\xe7\xba\xbf\xe6\x8b\x86\xe5\x88\x86",
                        DM_FALSE, "cat7a: Rule A paired bixian+chai triggers");
  dc__check_foster_case(
      "src/core.c",
      "// \xe5\xaf\x84\xe5\x85\xbb\xe5\x88\xb0\xe9\x82\xbb\xe5\xb1\x85\xe9\x98\xb2\xe8\xb6\x85"
      "\xe7\xba\xa2\xe7\xba\xbf",
      DM_FALSE, "cat7a: Rule A paired jiyang+hongxian triggers");
  dc__check_foster_case(
      "src/core.c",
      "// \xe6\x8b\x86\xe5\x88\xb0\xe6\x96\xb0\xe6\x96\x87\xe4\xbb\xb6\xe4\xb8\x8d\xe8\xb6\x85"
      "\xe8\xbf\x87 1500 \xe8\xa1\x8c",
      DM_FALSE, "cat7a: Rule B numeric lines + Chinese intent triggers");
  dc__check_foster_case("src/core.c", "// \xe8\xbf\x81\xe5\x87\xba\xe5\x8d\xa1 1400L \xe4\xb8\x8a\xe9\x99\x90",
                        DM_FALSE, "cat7a: Rule B numeric L + Chinese upper limit triggers");
  dc__check_foster_case("src/core.c", "// split for line limit", DM_FALSE,
                        "cat7a: Rule C1 explicit line limit + verb triggers");
  dc__check_foster_case("src/core.c", " * moved out to satisfy line-cap", DM_FALSE,
                        "cat7a: Rule C1 block continuation line-cap + verb triggers");
  dc__check_foster_case("src/core.c", "// max_lines 1500L", DM_FALSE,
                        "cat7a: Rule C1 max_lines + numeric line token triggers");
  dc__check_foster_case("src/core.c", "// stay under 1500 lines", DM_FALSE,
                        "cat7a: Rule C2 stay under + 3-digit lines triggers");
  dc__check_foster_case("src/core.c", "// keep under 1450L", DM_FALSE,
                        "cat7a: Rule C2 keep under + 3-digit L triggers");
  {
    const char *pcDiff =
        "diff --git a/src/secret.c b/src/secret.c\n"
        "--- a/src/secret.c\n"
        "+++ b/src/secret.c\n"
        "@@ -1,0 +1,1 @@\n"
        "+const char *k = \"SECRET_FOSTER_777\"; // split for line limit SECRET_FOSTER_777\n";
    dc_sb_st stJson;
    dc_sb_init(&stJson);
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcDiff, strlen(pcDiff), DM_FALSE, &stRes, &stErr),
          "cat7a: secret redaction scan ok");
    CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64ErrorCount),
          "cat7a: secret redaction line triggers foster-split ERROR");
    (void)dc_json_serialize(stRes.pstReport, DM_FALSE, &stJson);
    CHECK((NULL == stRes.stTextOut.pcData) ||
              (NULL == strstr(stRes.stTextOut.pcData, "SECRET_FOSTER_777")),
          "cat7a: text output never echoes SECRET_FOSTER_777");
    CHECK((NULL == stJson.pcData) || (NULL == strstr(stJson.pcData, "SECRET_FOSTER_777")),
          "cat7a: JSON report never echoes SECRET_FOSTER_777");
    dc_sb_free(&stJson);
    dc_fg_res_free(&stRes);
  }

  /* 7b. 红：语言感知词法（Rust 生命周期 / C++ 数字分隔符 / Python # / Lua -- / Vue <!--） */
  dc__check_foster_case("src/lib.rs", "fn f<'a>(s: &'a str) // split for line limit", DM_FALSE,
                        "cat7b: Rust lifetime <'a> does not swallow trailing // comment");
  dc__check_foster_case("src/num.cpp", "int n = 1'000; // \xe6\x8e\xa7\xe8\xa1\x8c<=1450L", DM_FALSE,
                        "cat7b: C++ digit separator 1'000 does not swallow trailing // comment");
  dc__check_foster_case("src/app.py", "x = 1  # split for line limit", DM_FALSE,
                        "cat7b: Python # comment triggers Cat 7");
  dc__check_foster_case("src/mod.lua", "local x = 1 -- split for line limit", DM_FALSE,
                        "cat7b: Lua -- comment triggers Cat 7");
  dc__check_foster_case("src/view.vue", "<!-- split for line limit -->", DM_FALSE,
                        "cat7b: Vue HTML comment triggers Cat 7");

  /* 7c. 绿：误报防线（MTU / 16ms / 0x1000L / v500L / #[cfg(test)] / i-- / 字符串 / 测试 / 文档） */
  dc__check_foster_case("src/net.c", "// split packet to stay under 16KB MTU", DM_TRUE,
                        "cat7c: stay under 16KB MTU does not trigger FP");
  dc__check_foster_case("src/ui.ts", "// move work to stay under 16ms", DM_TRUE,
                        "cat7c: stay under 16ms does not trigger FP");
  dc__check_foster_case("src/net.go", "// keep under 500ms budget", DM_TRUE,
                        "cat7c: keep under 500ms does not trigger FP");
  dc__check_foster_case("src/bits.c", "// mask 0x1000L for split", DM_TRUE,
                        "cat7c: hex 0x1000L digit left-boundary blocks FP");
  dc__check_foster_case("src/mig.c", "// v500L migration \xe8\xbf\x81\xe7\xa7\xbb", DM_TRUE,
                        "cat7c: v500L identifier left-boundary blocks FP");
  dc__check_foster_case("src/lib.rs", "#[cfg(test)] // normal attr", DM_TRUE,
                        "cat7c: Rust #[cfg(test)] is not parsed as hash comment");
  dc__check_foster_case("src/lib.rs", "#[doc = \"split for line limit\"]", DM_TRUE,
                        "cat7c: Rust attribute string does not trigger hash comment FP");
  dc__check_foster_case("src/loop.c", "i--; // ok", DM_TRUE,
                        "cat7c: C decrement i-- is not parsed as lua dash comment");
  dc__check_foster_case("src/msg.c", "const char *s = \"\xe6\x8e\xa7\xe8\xa1\x8c<=1450L\";",
                        DM_TRUE, "cat7c: C string literal does not trigger Cat 7");
  dc__check_foster_case("src/msg.c", "/* ok */ const char *s = \"split for line limit\";",
                        DM_TRUE, "cat7c: code string after closed /* ok */ does not trigger Cat 7");
  dc__check_foster_case("src/msg.ts", "const s = '// split for line limit';", DM_TRUE,
                        "cat7c: TS single-quoted string does not trigger Cat 7");
  dc__check_foster_case("test/test_foo.c", "// split for line limit", DM_TRUE,
                        "cat7c: test file exempted by Cat 7");
  dc__check_foster_case("docs/arch.md", "// split for line limit", DM_TRUE,
                        "cat7c: markdown doc exempted by Cat 7");
  dc__check_foster_case("scripts/run.sh", "# split for line limit", DM_TRUE,
                        "cat7c: shell script exempted by Cat 7");

  /* 7d. 绿/红：文件级棘轮（等量改写与净减少放行；净增加精准指向新行号） */
  {
    const char *pcEq = "diff --git a/src/r.c b/src/r.c\n"
                       "--- a/src/r.c\n"
                       "+++ b/src/r.c\n"
                       "@@ -10,2 +10,1 @@\n"
                       "-// split for line limit\n"
                       "-// keep under 1500L\n"
                       "+// moved out for line cap\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcEq, strlen(pcEq), DM_FALSE, &stRes, &stErr),
          "cat7d: scan net reduction ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount),
          "cat7d: net reduction passes ratchet");
    dc_fg_res_free(&stRes);
  }
  {
    const char *pcInc = "diff --git a/src/r.c b/src/r.c\n"
                        "--- a/src/r.c\n"
                        "+++ b/src/r.c\n"
                        "@@ -10,1 +10,1 @@\n"
                        "-// split for line limit\n"
                        "+// moved for line cap\n"
                        "@@ -50,0 +50,1 @@\n"
                        "+// stay under 1500 lines\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcInc, strlen(pcInc), DM_FALSE, &stRes, &stErr),
          "cat7d: scan net increase ok");
    CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64ErrorCount),
          "cat7d: net +1 triggers 1 ERROR");
    CHECK(DM_TRUE == dc__report_has_finding(stRes.pstReport, "foster-split",
                                            "foster-line-cap-comment", "ERROR", 50,
                                            "(+1: added 2 vs removed 1)"),
          "cat7d: reports newly added line 50 with +1 delta");
    dc_fg_res_free(&stRes);
  }

  /* 7e. WARN / STRICT：新建机械切片文件报警，改旧文件不报 */
  {
    const char *pcNewPart = "diff --git a/src/chat_part2.c b/src/chat_part2.c\n"
                            "new file mode 100644\n"
                            "--- /dev/null\n"
                            "+++ b/src/chat_part2.c\n"
                            "@@ -0,0 +1,1 @@\n"
                            "+int chat_helper(void) { return 0; }\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK ==
              dc_floor_guard_scan_diff(pcNewPart, strlen(pcNewPart), DM_FALSE, &stRes, &stErr),
          "cat7e: scan new chat_part2.c default ok");
    CHECK((DM_TRUE == stRes.bPass) && (DM_TRUE == stRes.bNeedsReview) &&
              (0 == stRes.i64ErrorCount) && (1 == stRes.i64WarnCount),
          "cat7e: new chat_part2.c emits 1 WARN and passes default mode");
    CHECK(DM_TRUE == dc__report_has_finding(stRes.pstReport, "foster-split",
                                            "mechanical-part-filename", "WARN", 1,
                                            "mechanical part-split suffix"),
          "cat7e: emits mechanical-part-filename WARN at line 1");
    dc_fg_res_free(&stRes);

    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK ==
              dc_floor_guard_scan_diff(pcNewPart, strlen(pcNewPart), DM_TRUE, &stRes, &stErr),
          "cat7e: scan new chat_part2.c strict ok");
    CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64WarnCount),
          "cat7e: new chat_part2.c fails in --strict mode");
    dc_fg_res_free(&stRes);
  }
  {
    const char *pcModPart = "diff --git a/src/chat_part2.c b/src/chat_part2.c\n"
                            "--- a/src/chat_part2.c\n"
                            "+++ b/src/chat_part2.c\n"
                            "@@ -1,1 +1,1 @@\n"
                            "-int chat_helper(void) { return 0; }\n"
                            "+int chat_helper(void) { return 1; }\n"
                            "diff --git a/src/chat_part1.c b/src/chat_part1.c\n"
                            "--- /dev/null\n"
                            "+++ b/src/chat_part1.c\n"
                            "@@ -0,0 +1,1 @@\n"
                            "+int ok1(void) { return 0; }\n"
                            "diff --git a/src/http2.c b/src/http2.c\n"
                            "--- /dev/null\n"
                            "+++ b/src/http2.c\n"
                            "@@ -0,0 +1,1 @@\n"
                            "+int ok2(void) { return 0; }\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK ==
              dc_floor_guard_scan_diff(pcModPart, strlen(pcModPart), DM_TRUE, &stRes, &stErr),
          "cat7e: scan modified chat_part2.c and benign new files ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64WarnCount) && (0 == stRes.i64ErrorCount),
          "cat7e: modifying existing chat_part2.c and new chat_part1.c/http2.c emit 0 warns");
    dc_fg_res_free(&stRes);
  }

  /* 7f. Cat 3 + Cat 5：arch_line_whitelist.json 放松报错、收紧仅 WARN */
  {
    const char *pcLoosen = "diff --git a/arch_line_whitelist.json b/arch_line_whitelist.json\n"
                           "--- a/arch_line_whitelist.json\n"
                           "+++ b/arch_line_whitelist.json\n"
                           "@@ -4,2 +4,2 @@\n"
                           "-  \"audited_ceiling\": 1500,\n"
                           "-  \"max_lines\": 1400\n"
                           "+  \"audited_ceiling\": 1800,\n"
                           "+  \"max_lines\": 1700\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK ==
              dc_floor_guard_scan_diff(pcLoosen, strlen(pcLoosen), DM_FALSE, &stRes, &stErr),
          "cat7f: scan loosened arch_line_whitelist.json ok");
    CHECK((DM_FALSE == stRes.bPass) && (2 == stRes.i64ErrorCount) && (1 == stRes.i64WarnCount),
          "cat7f: loosening audited_ceiling and max_lines emits 2 ERROR + 1 WARN");
    CHECK(DM_TRUE == dc__report_has_finding(stRes.pstReport, "threshold-relaxed",
                                            "threshold-loosened", "ERROR", 4, "audited_ceiling"),
          "cat7f: emits Cat 3 threshold-loosened for audited_ceiling");
    CHECK(DM_TRUE == dc__report_has_finding(stRes.pstReport, "threshold-relaxed",
                                            "threshold-loosened", "ERROR", 5, "max_lines"),
          "cat7f: emits Cat 3 threshold-loosened for max_lines");
    CHECK(DM_TRUE == dc__report_has_rule(stRes.pstReport, "gate-or-expected-modified", "WARN"),
          "cat7f: emits Cat 5 gate-or-expected-modified WARN");
    dc_fg_res_free(&stRes);
  }
  {
    const char *pcTighten = "diff --git a/arch_line_whitelist.json b/arch_line_whitelist.json\n"
                            "--- a/arch_line_whitelist.json\n"
                            "+++ b/arch_line_whitelist.json\n"
                            "@@ -4,2 +4,2 @@\n"
                            "-  \"audited_ceiling\": 1650,\n"
                            "-  \"max_lines\": 1600\n"
                            "+  \"audited_ceiling\": 1500,\n"
                            "+  \"max_lines\": 1400\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK ==
              dc_floor_guard_scan_diff(pcTighten, strlen(pcTighten), DM_FALSE, &stRes, &stErr),
          "cat7f: scan tightened arch_line_whitelist.json ok");
    CHECK((DM_TRUE == stRes.bPass) && (DM_TRUE == stRes.bNeedsReview) &&
              (0 == stRes.i64ErrorCount) && (1 == stRes.i64WarnCount),
          "cat7f: tightening arch_line_whitelist.json emits 0 ERROR + 1 Cat 5 WARN");
    dc_fg_res_free(&stRes);
  }
  return;
}

static void test_cat8_csec(dm_in const char *pcBin, dm_in const char *pcTmpDir)
{
  dc_fg_res_st stRes;
  dc_error_st stErr;
  bool_t bIsC = DM_FALSE;

  /* 1. 路径资格：.c 为 C 实现，.h/.cpp 仅 8a，.py/.md/.txt 不参与 */
  CHECK((DM_TRUE == dc_fg_csec_path_eligible("src/foo.c", &bIsC)) && (DM_TRUE == bIsC),
        "cat8: .c eligible and is C impl");
  CHECK((DM_TRUE == dc_fg_csec_path_eligible("include/foo.h", &bIsC)) && (DM_FALSE == bIsC),
        "cat8: .h eligible and NOT C impl");
  CHECK((DM_TRUE == dc_fg_csec_path_eligible("src/foo.cpp", &bIsC)) && (DM_FALSE == bIsC),
        "cat8: .cpp eligible and NOT C impl");
  CHECK(DM_FALSE == dc_fg_csec_path_eligible("scripts/foo.py", &bIsC),
        "cat8: .py not eligible");
  CHECK(DM_FALSE == dc_fg_csec_path_eligible("docs/readme.md", &bIsC),
        "cat8: .md not eligible");

  /* 2. Rule 8a 正报：gets / strcpy / sprintf / strcat / std::strcpy / #define 宏体，0 源码回显 */
  {
    const char *pcBad =
        "diff --git a/src/bad.cpp b/src/bad.cpp\n"
        "--- a/src/bad.cpp\n"
        "+++ b/src/bad.cpp\n"
        "@@ -10,0 +11,7 @@\n"
        "+  gets(secret_buf_echo_token);\n"
        "+  strcpy(dst, src);\n"
        "+  sprintf(dst, \"%s\", src);\n"
        "+  strcat(dst, src);\n"
        "+  std::strcpy(dst, src);\n"
        "+  ::gets(dst);\n"
        "+#define BAD_CPY(a, b) strcpy((a), (b))\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcBad, strlen(pcBad), DM_FALSE, &stRes, &stErr),
          "cat8a: scan unsafe C APIs ok");
    CHECK((DM_FALSE == stRes.bPass) && (7 == stRes.i64ErrorCount) && (0 == stRes.i64WarnCount),
          "cat8a: all 7 unsafe API additions emit ERROR");
    CHECK(DM_TRUE == dc__report_has_finding(stRes.pstReport, "c-security", "csec-unsafe-c-api",
                                            "ERROR", 11, "gets("),
          "cat8a: line 11 catches gets(");
    CHECK(DM_TRUE == dc__report_has_finding(stRes.pstReport, "c-security", "csec-unsafe-c-api",
                                            "ERROR", 17, "strcpy("),
          "cat8a: line 17 catches #define macro body strcpy(");
    {
      dc_sb_st stJ;
      dc_sb_init(&stJ);
      (void)dc_json_serialize(stRes.pstReport, DM_FALSE, &stJ);
      CHECK((NULL != stJ.pcData) && (NULL == strstr(stJ.pcData, "secret_buf_echo_token")),
            "cat8a: JSON output has ZERO source code echo");
      dc_sb_free(&stJ);
    }
    dc_fg_res_free(&stRes);
  }

  /* 3. Rule 8b 正报：.c 顶层 extern 函数声明 -> WARN（--strict 下阻断） */
  {
    const char *pcExt =
        "diff --git a/src/impl.c b/src/impl.c\n"
        "--- a/src/impl.c\n"
        "+++ b/src/impl.c\n"
        "@@ -1,0 +2,2 @@\n"
        "+extern int helper_fn(int x);\n"
        "+extern const char *other_fn(void);\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcExt, strlen(pcExt), DM_FALSE, &stRes, &stErr),
          "cat8b: scan .c extern func decls ok");
    CHECK((DM_TRUE == stRes.bPass) && (DM_TRUE == stRes.bNeedsReview) &&
              (0 == stRes.i64ErrorCount) && (2 == stRes.i64WarnCount),
          "cat8b: default mode emits 2 WARN & needs_review");
    CHECK(DM_TRUE == dc__report_has_finding(stRes.pstReport, "c-security",
                                            "csec-c-file-extern-func", "WARN", 2, "extern"),
          "cat8b: line 2 emits csec-c-file-extern-func WARN");
    dc_fg_res_free(&stRes);

    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcExt, strlen(pcExt), DM_TRUE, &stRes, &stErr),
          "cat8b: strict mode scan ok");
    CHECK((DM_FALSE == stRes.bPass) && (2 == stRes.i64WarnCount),
          "cat8b: --strict turns WARN into FAIL");
    dc_fg_res_free(&stRes);
  }

  /* 4. 全面防误报 + 存量棘轮（移除/注释/字符串/原始串/成员调用/安全替代/.h/extern C/extern inline/变量/函数指针） */
  {
    const char *pcClean =
        "diff --git a/src/safe.c b/src/safe.c\n"
        "--- a/src/safe.c\n"
        "+++ b/src/safe.c\n"
        "@@ -1,2 +1,18 @@\n"
        "-  strcpy(old_dst, old_src);\n"
        "-extern int legacy_fn(void);\n"
        "+  strncpy(dst, src, sizeof(dst) - 1);\n"
        "+  snprintf(dst, sizeof(dst), \"%s\", src);\n"
        "+  strncat(dst, src, 4);\n"
        "+  fgets(dst, (int)sizeof(dst), stdin);\n"
        "+  my_strcpy(dst, src);\n"
        "+  obj.sprintf(dst, \"%s\", src);\n"
        "+  ptr->strcat(dst, src);\n"
        "+  // strcpy(a, b); gets(a);\n"
        "+  /* sprintf(a, b); */\n"
        "+  /* multi-line start\n"
        "+     strcpy(a, b);\n"
        "+     strcat(a, b); */\n"
        "+   * orphan block comment continuation strcpy(a, b)\n"
        "+  const char *s = \"strcpy(a, b) \\\" sprintf(c, d)\";\n"
        "+extern int g_global_counter;\n"
        "+extern inline int fast_add(int a, int b) { return a + b; }\n"
        "+extern int (*g_cb_ptr)(int x);\n"
        "+extern int g_init = (1 + 2);\n"
        "diff --git a/include/api.h b/include/api.h\n"
        "--- a/include/api.h\n"
        "+++ b/include/api.h\n"
        "@@ -1,0 +2,3 @@\n"
        "+extern int header_fn(int x);\n"
        "+extern \"C\" int c_abi_fn(int x);\n"
        "+#include \"strcpy(fake).h\"\n"
        "diff --git a/src/raw.cpp b/src/raw.cpp\n"
        "--- a/src/raw.cpp\n"
        "+++ b/src/raw.cpp\n"
        "@@ -1,0 +2,3 @@\n"
        "+const char *r = R\"tag(strcpy(a, b); gets(x);)tag\";\n"
        "+MyBuf::sprintf(dst, \"%s\", src);\n"
        "+extern \"C\" void cpp_extern_c(void);\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcClean, strlen(pcClean), DM_TRUE, &stRes, &stErr),
          "cat8-clean: scan safe/exempt diff ok");
    CHECK((DM_TRUE == stRes.bPass) && (0 == stRes.i64ErrorCount) && (0 == stRes.i64WarnCount),
          "cat8-clean: 0 false positives across all exemptions & ratchet");
    dc_fg_res_free(&stRes);
  }

  /* 5. 同行块注释结束后接真调用 & 跨 hunk 块注释复位 */
  {
    const char *pcEdge =
        "diff --git a/src/edge.c b/src/edge.c\n"
        "--- a/src/edge.c\n"
        "+++ b/src/edge.c\n"
        "@@ -5,0 +6,1 @@\n"
        "+/* comment open without close\n"
        "@@ -20,0 +22,1 @@\n"
        "+/* done */ strcpy(dst, src);\n";
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_floor_guard_scan_diff(pcEdge, strlen(pcEdge), DM_FALSE, &stRes, &stErr),
          "cat8-edge: cross-hunk & inline-after-comment scan ok");
    CHECK((DM_FALSE == stRes.bPass) && (1 == stRes.i64ErrorCount) &&
              (DM_TRUE == dc__report_has_finding(stRes.pstReport, "c-security",
                                                 "csec-unsafe-c-api", "ERROR", 22, "strcpy(")),
          "cat8-edge: cross-hunk resets block comment & catches trailing strcpy(");
    dc_fg_res_free(&stRes);
  }

  /* 6. CLI --diff / --strict / --json 端到端 */
  if ((NULL != pcBin) && ('\0' != pcBin[0]) && (NULL != pcTmpDir) && ('\0' != pcTmpDir[0]))
  {
    dc_sb_st stDiffPath;
    dc_spawn_res_st stOut;
    const char *pcWarnDiff =
        "diff --git a/src/cli_ext.c b/src/cli_ext.c\n"
        "--- a/src/cli_ext.c\n"
        "+++ b/src/cli_ext.c\n"
        "@@ -1,0 +2,1 @@\n"
        "+extern void cli_ext_fn(void);\n";

    dc_sb_init(&stDiffPath);
    (void)dc_plat_path_join(&stDiffPath, pcTmpDir, "cat8_warn.diff");
    CHECK(DM_OK == dm_fs_write_atomic(stDiffPath.pcData, pcWarnDiff, strlen(pcWarnDiff), 0644),
          "cat8-cli: write warn diff ok");
    {
      const char *apcCmd[] = {pcBin, "floor-guard", "--diff", stDiffPath.pcData, "--json", NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcCmd, NULL, 5000u, &stOut), "cat8-cli: default spawn ok");
      CHECK((0 == stOut.i64ExitCode) && (NULL != stOut.stStdout.pcData) &&
                (NULL != strstr(stOut.stStdout.pcData, "csec-c-file-extern-func")),
            "cat8-cli: default WARN exits 0 and reports csec-c-file-extern-func");
      dc_spawn_res_free(&stOut);
    }
    {
      const char *apcCmd[] = {pcBin, "floor-guard", "--diff", stDiffPath.pcData, "--strict",
                              "--json", NULL};
      CHECK(DM_TRUE == dc__run_cmd_in(apcCmd, NULL, 5000u, &stOut), "cat8-cli: strict spawn ok");
      CHECK((1 == stOut.i64ExitCode) && (NULL != stOut.stStdout.pcData) &&
                (NULL != strstr(stOut.stStdout.pcData, "csec-c-file-extern-func")),
            "cat8-cli: --strict exits 1 on 8b WARN");
      dc_spawn_res_free(&stOut);
    }
    dc_sb_free(&stDiffPath);
  }
  return;
}

static void check_slub_zero_leaks(void)
{
  size_t uTags = dm_mem_tag_count();
  size_t uIdx = 0u;
  uint64 u64Blocks = 0u;
  uint64 u64Bytes = 0u;

  for (uIdx = 0u; uIdx < uTags; uIdx++)
  {
    dm_mem_tag_stat_st stS;
    memset(&stS, 0, sizeof(stS));
    dm_mem_tag_stat((int)uIdx, &stS);
    u64Blocks += stS.u64LiveBlocks;
    u64Bytes += stS.u64LiveBytes;
  }
  CHECK(0u == u64Blocks, "SLUB: all tags u64LiveBlocks == 0");
  CHECK(0u == u64Bytes, "SLUB: all tags u64LiveBytes == 0");
  CHECK(0u == dm_mem_bad_free_count(), "SLUB: dm_mem_bad_free_count() == 0");
  return;
}

int main(void)
{
  char acBin[512];
  dc_sb_st stTmp;

  dc_mem_init();
  if ((DM_OK != dc_plat_getenv("DC_TEST_BIN_PATH", acBin, sizeof(acBin))) || ('\0' == acBin[0]))
  {
    (void)fprintf(stderr, "DC_TEST_BIN_PATH not set\n");
    return 1;
  }

  test_cat1_test_integrity();
  test_cat2_suppressions();
  test_cat3_thresholds();
  test_cat4_prod_mock_stub();
  test_cat6_crammed_lex();
  test_cat6_crammed_ratchet_paths();
  test_cat6_crammed_sys_langs();
  test_cat6_crammed_web_deleted();
  test_cat6_crammed_dao068_matrix();
  test_cat7_foster_and_whitelist();

  dc_sb_init(&stTmp);
  CHECK(DM_TRUE == dc__make_tmp("dc_fg_test", &stTmp), "created temp test directory");
  if (stTmp.uLen > 0u)
  {
    test_cat5_and_cli_modes(acBin, stTmp.pcData);
    test_cat8_csec(acBin, stTmp.pcData);
    (void)dm_fs_rm_rf(stTmp.pcData);
  }
  dc_sb_free(&stTmp);

  check_slub_zero_leaks();
  (void)printf("test_code_floor_guard: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
