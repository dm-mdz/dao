/**
 ******************************************************************************
 * @file    test_code_audit_drift.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   纯 C11 audit-check 与 drift-check 单元测试（覆盖全部规则、退出码 0/1/2 与 SLUB 零泄漏）。
 ******************************************************************************
 */

#include "dc_internal.h"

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

static bool_t dc__run_cmd(dm_in const char *const *ppcArgv, dm_in uint32 u32TimeoutMs,
                          dm_out dc_spawn_res_st *pstRes)
{
  dc_spawn_cfg_st stCfg;

  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = ppcArgv[0];
  stCfg.ppcArgv = ppcArgv;
  stCfg.u32TimeoutMs = u32TimeoutMs;
  stCfg.uMaxOutBytes = 1024u * 1024u;
  return (DM_OK == dc_plat_spawn_sync(&stCfg, pstRes)) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__arr_has_rule(dm_in const dc_json_st *pstReport, dm_in const char *pcArrKey,
                               dm_in const char *pcRule)
{
  const dc_json_st *pstArr = dc_json_obj_get(pstReport, pcArrKey);
  size_t uI = 0u;

  if ((NULL == pstArr) || (DC_JSON_ARR != pstArr->eType))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
  {
    const char *pcR = dc_jget_str(pstArr->u.stArr.ppstItems[uI], "rule");
    if ((NULL != pcR) && (0 == strcmp(pcR, pcRule)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

/* ==========================================================================
 * 1. audit-check 测试（8 态覆盖账本 + 三态发现 + 交叉校验 + exit 0/1/2）
 * ========================================================================== */

static void test_audit_check(dm_in const char *pcBin, dm_in const char *pcTmp)
{
  dc_sb_st stValidLedger;
  dc_sb_st stStrictLedger;
  dc_sb_st stBadLedger;
  dc_sb_st stValidFindings;
  dc_sb_st stBadFindings;
  dc_sb_st stBrokenJson;
  dc_spawn_res_st stRes;
  dc_json_st *pstDoc = NULL;
  dc_error_st stErr;

  dc_sb_init(&stValidLedger);
  dc_sb_init(&stStrictLedger);
  dc_sb_init(&stBadLedger);
  dc_sb_init(&stValidFindings);
  dc_sb_init(&stBadFindings);
  dc_sb_init(&stBrokenJson);
  (void)dc_plat_path_join(&stValidLedger, pcTmp, "ledger_valid.json");
  (void)dc_plat_path_join(&stStrictLedger, pcTmp, "ledger_strict_ok.json");
  (void)dc_plat_path_join(&stBadLedger, pcTmp, "ledger_bad.json");
  (void)dc_plat_path_join(&stValidFindings, pcTmp, "findings_valid.json");
  (void)dc_plat_path_join(&stBadFindings, pcTmp, "findings_bad.json");
  (void)dc_plat_path_join(&stBrokenJson, pcTmp, "broken.json");

  /* 1a. 合法账本（含 not_applicable/out_of_scope/deferred/blocked/covered/candidate）+ 合法三态发现 */
  dc__write_text(
      pcTmp, "ledger_valid.json",
      "{\"units\":["
      "{\"coverage_id\":\"U-1\",\"status\":\"not_applicable\",\"reason\":\"no auth module\"},"
      "{\"coverage_id\":\"U-2\",\"status\":\"out_of_scope\",\"unresolved\":[\"third-party\"]},"
      "{\"coverage_id\":\"U-3\",\"status\":\"deferred\",\"unresolved\":[\"next wave\"]},"
      "{\"coverage_id\":\"U-4\",\"status\":\"blocked\",\"agent_id\":\"auditor-1\",\"unresolved\":[\"needs staging key\"]},"
      "{\"coverage_id\":\"U-5\",\"status\":\"covered\",\"agent_id\":\"auditor-1\",\"reviewed_paths\":[\"src/auth.c\"]},"
      "{\"coverage_id\":\"U-6\",\"status\":\"candidate\",\"agent_id\":\"auditor-2\",\"reviewed_paths\":[\"src/sql.c\"],\"result_fingerprints\":[\"FP-CONF-1\",\"FP-NV-1\"]}"
      "]}");

  dc__write_text(
      pcTmp, "ledger_strict_ok.json",
      "["
      "{\"coverage_id\":\"U-1\",\"status\":\"not_applicable\",\"reason\":\"no auth module\"},"
      "{\"coverage_id\":\"U-2\",\"status\":\"out_of_scope\",\"unresolved\":[\"third-party\"]},"
      "{\"coverage_id\":\"U-5\",\"status\":\"covered\",\"agent_id\":\"auditor-1\",\"reviewed_paths\":[\"src/auth.c\"]},"
      "{\"coverage_id\":\"U-6\",\"status\":\"candidate\",\"agent_id\":\"auditor-2\",\"reviewed_paths\":[\"src/sql.c\"],\"result_fingerprints\":[\"FP-CONF-1\"]}"
      "]");

  dc__write_text(
      pcTmp, "findings_valid.json",
      "{\"findings\":["
      "{\"fingerprint\":\"FP-CONF-1\",\"title\":\"SQLi in query\",\"verdict\":\"confirmed\","
      " \"trace\":[{\"file\":\"src/sql.c\",\"line\":42}],\"evidence\":\"poc output\","
      " \"root_cause\":\"string concat\",\"execution\":{\"observed_result\":\"dumped 3 rows\"},"
      " \"remediation\":\"use bound params\","
      " \"severity\":{\"likelihood\":{\"score\":\"high\"},\"impact\":{\"score\":\"high\"},\"overall_severity\":\"medium\"}},"
      "{\"fingerprint\":\"FP-NV-1\",\"title\":\"Possible SSRF\",\"verdict\":\"needs_validation\","
      " \"trace\":[{\"file\":\"src/http.c\",\"line\":18}],\"evidence\":\"unvalidated host\","
      " \"claimed_root_cause\":\"missing allowlist\",\"blockers\":[\"egress blocked\"],"
      " \"validation_plan\":{\"local\":\"run with mock metadata server\"}},"
      "{\"fingerprint\":\"FP-REJ-1\",\"title\":\"False alarm XSS\",\"verdict\":\"rejected\","
      " \"trace\":[{\"file\":\"src/ui.ts\",\"line\":9}],\"evidence\":\"auto-escaped\","
      " \"claimed_root_cause\":\"raw html\",\"reason\":\"template engine escapes output by default\"}"
      "]}");

  /* 默认模式：合法账本+合法三态发现 exit 0 */
  {
    const char *apcOk[] = {pcBin,      "audit-check",          "--ledger", stValidLedger.pcData,
                           "--findings", stValidFindings.pcData, "--json",   NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcOk, 10000u, &stRes), "audit1a: valid ledger+findings spawned");
    CHECK(0 == stRes.i64ExitCode, "audit1a: valid ledger+findings exits 0");
    dc_err_clear(&stErr);
    if ((NULL != stRes.stStdout.pcData) &&
        (DC_ERR_OK == dc_json_parse(stRes.stStdout.pcData, stRes.stStdout.uLen, &pstDoc, &stErr)))
    {
      CHECK(DM_TRUE == dc_jget_bool(pstDoc, "ok", DM_FALSE), "audit1a: ok==true");
      CHECK(DM_TRUE == dc_jget_bool(pstDoc, "pass", DM_FALSE), "audit1a: pass==true");
      CHECK(0 == dc_jget_int(pstDoc, "error_count", -1), "audit1a: error_count==0");
      CHECK(6 == dc_jget_int(pstDoc, "ledger_units", -1), "audit1a: ledger_units==6");
      CHECK(3 == dc_jget_int(pstDoc, "findings_checked", -1), "audit1a: findings_checked==3");
      dc_json_free(pstDoc);
      pstDoc = NULL;
    }
    else
    {
      CHECK(DM_FALSE, "audit1a: produced valid JSON");
    }
    dc_spawn_res_free(&stRes);
  }

  /* --strict 下 deferred/blocked 拦截（exit 1），纯净账本 --strict 放行（exit 0） */
  {
    const char *apcStrictFail[] = {pcBin,   "--json",     "audit-check",          "--ledger",
                                   stValidLedger.pcData, "--strict",             NULL};
    const char *apcStrictPass[] = {pcBin,      "audit-check",          "--ledger",
                                   stStrictLedger.pcData, "--findings", stValidFindings.pcData,
                                   "--strict", "--json",               NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcStrictFail, 10000u, &stRes), "audit1b: strict fail spawned");
    CHECK(1 == stRes.i64ExitCode, "audit1b: --strict rejects deferred/blocked (exit 1)");
    dc_spawn_res_free(&stRes);

    CHECK(DM_TRUE == dc__run_cmd(apcStrictPass, 10000u, &stRes), "audit1b: strict pass spawned");
    CHECK(0 == stRes.i64ExitCode, "audit1b: --strict passes clean ledger+findings (exit 0)");
    dc_spawn_res_free(&stRes);
  }

  /* 1c. 账本与三态发现全量红样本（直接跑 C API 验 SLUB 零泄漏 + CLI 验 exit 1） */
  dc__write_text(
      pcTmp, "ledger_bad.json",
      "["
      "{\"coverage_id\":\"DUP-1\",\"status\":\"planned\"},"
      "{\"coverage_id\":\"DUP-1\",\"status\":\"in_progress\"},"
      "{\"coverage_id\":\"BAD-STAT\",\"status\":\"unknown_state\"},"
      "{\"coverage_id\":\"NA-EMPTY\",\"status\":\"not_applicable\"},"
      "{\"coverage_id\":\"COV-NOEV\",\"status\":\"covered\",\"agent_id\":\"a1\",\"reviewed_paths\":[]},"
      "{\"coverage_id\":\"CAND-NOFP\",\"status\":\"candidate\",\"agent_id\":\"a1\",\"reviewed_paths\":[\"a.c\"]},"
      "{\"coverage_id\":\"CAND-DANGLE\",\"status\":\"candidate\",\"agent_id\":\"a1\",\"reviewed_paths\":[\"a.c\"],\"result_fingerprints\":[\"FP-NONEXISTENT\"]}"
      "]");

  dc__write_text(
      pcTmp, "findings_bad.json",
      "["
      "{\"fingerprint\":\"FP-OVER\",\"title\":\"Over-scored\",\"verdict\":\"confirmed\","
      " \"trace\":[{\"file\":\"a.c\",\"line\":1}],\"evidence\":\"ev\",\"root_cause\":\"rc\","
      " \"execution\":{\"observed_result\":\"ok\"},\"remediation\":\"fix\","
      " \"severity\":{\"likelihood\":{\"score\":\"high\"},\"impact\":{\"score\":\"medium\"},\"overall_severity\":\"critical\"}},"
      "{\"fingerprint\":\"FP-NV-SEV\",\"title\":\"NV with null sev\",\"verdict\":\"needs_validation\","
      " \"trace\":[{\"file\":\"a.c\",\"line\":2}],\"evidence\":\"ev\",\"claimed_root_cause\":\"rc\","
      " \"blockers\":[\"b1\"],\"validation_plan\":{\"deployment\":\"run\"},\"severity\":null,"
      " \"remediation\":\"forbidden\"},"
      "{\"fingerprint\":\"FP-REJ-BAD\",\"title\":\"Rej bad\",\"verdict\":\"rejected\","
      " \"trace\":[],\"evidence\":\"\",\"claimed_root_cause\":\"rc\",\"severity\":{\"x\":1}},"
      "{\"fingerprint\":\"FP-OVER\",\"title\":\"Dup fp\",\"verdict\":\"bogus\","
      " \"trace\":[{\"file\":\"a.c\",\"line\":3}],\"evidence\":\"ev\"}"
      "]");

  {
    dc_audit_opt_st stOpt;
    dc_audit_res_st stAuRes;
    memset(&stOpt, 0, sizeof(stOpt));
    stOpt.pcLedgerPath = stBadLedger.pcData;
    stOpt.pcFindingsPath = stBadFindings.pcData;
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_audit_check_run(&stOpt, &stAuRes, &stErr), "audit1c: C API scan ok");
    CHECK(DM_FALSE == stAuRes.bPass, "audit1c: bad ledger+findings fails");
    CHECK(DM_TRUE == dc__arr_has_rule(stAuRes.pstReport, "violations", "duplicate-coverage-id"),
          "audit1c: catches duplicate-coverage-id");
    CHECK(DM_TRUE == dc__arr_has_rule(stAuRes.pstReport, "violations", "uncovered-unit"),
          "audit1c: catches planned/in_progress uncovered-unit");
    CHECK(DM_TRUE == dc__arr_has_rule(stAuRes.pstReport, "violations", "invalid-ledger-status"),
          "audit1c: catches invalid-ledger-status");
    CHECK(DM_TRUE == dc__arr_has_rule(stAuRes.pstReport, "violations", "missing-unresolved-reason"),
          "audit1c: catches missing-unresolved-reason");
    CHECK(DM_TRUE == dc__arr_has_rule(stAuRes.pstReport, "violations", "covered-without-evidence"),
          "audit1c: catches covered-without-evidence");
    CHECK(DM_TRUE ==
              dc__arr_has_rule(stAuRes.pstReport, "violations", "candidate-without-fingerprint"),
          "audit1c: catches candidate-without-fingerprint");
    CHECK(DM_TRUE ==
              dc__arr_has_rule(stAuRes.pstReport, "violations", "dangling-candidate-fingerprint"),
          "audit1c: catches cross-check dangling-candidate-fingerprint");
    CHECK(DM_TRUE == dc__arr_has_rule(stAuRes.pstReport, "violations", "overall-exceeds-impact"),
          "audit1c: catches confirmed overall_severity > impact.score");
    CHECK(DM_TRUE ==
              dc__arr_has_rule(stAuRes.pstReport, "violations", "needs-validation-has-severity"),
          "audit1c: catches needs_validation with severity:null");
    CHECK(DM_TRUE == dc__arr_has_rule(stAuRes.pstReport, "violations", "rejected-has-severity"),
          "audit1c: catches rejected with severity");
    CHECK(DM_TRUE == dc__arr_has_rule(stAuRes.pstReport, "violations", "rejected-missing-reason"),
          "audit1c: catches rejected missing reason");
    CHECK(DM_TRUE == dc__arr_has_rule(stAuRes.pstReport, "violations", "duplicate-fingerprint"),
          "audit1c: catches duplicate-fingerprint");
    CHECK(DM_TRUE == dc__arr_has_rule(stAuRes.pstReport, "violations", "invalid-verdict"),
          "audit1c: catches invalid-verdict");
    CHECK(DM_TRUE == dc__arr_has_rule(stAuRes.pstReport, "violations", "missing-trace-or-evidence"),
          "audit1c: catches missing-trace-or-evidence");
    CHECK(DM_TRUE ==
              dc__arr_has_rule(stAuRes.pstReport, "violations", "forbidden-field-for-verdict"),
          "audit1c: catches forbidden-field-for-verdict");
    dc_audit_res_free(&stAuRes);
  }

  /* 1d. CLI 错误输入与损坏 JSON 返 exit 2，--help 返 exit 0 */
  dc__write_text(pcTmp, "broken.json", "{not valid json");
  {
    const char *apcNoArgs[] = {pcBin, "audit-check", NULL};
    const char *apcMissing[] = {pcBin, "audit-check", "--ledger", "/nonexistent/ledger.json", NULL};
    const char *apcBroken[] = {pcBin, "audit-check", "--findings", stBrokenJson.pcData, "--json",
                               NULL};
    const char *apcHelp[] = {pcBin, "audit-check", "--help", NULL};

    CHECK(DM_TRUE == dc__run_cmd(apcNoArgs, 5000u, &stRes) && (2 == stRes.i64ExitCode),
          "audit1d: missing --ledger/--findings exits 2");
    dc_spawn_res_free(&stRes);
    CHECK(DM_TRUE == dc__run_cmd(apcMissing, 5000u, &stRes) && (2 == stRes.i64ExitCode),
          "audit1d: missing file exits 2");
    dc_spawn_res_free(&stRes);
    CHECK(DM_TRUE == dc__run_cmd(apcBroken, 5000u, &stRes) && (2 == stRes.i64ExitCode),
          "audit1d: broken JSON exits 2");
    dc_spawn_res_free(&stRes);
    CHECK(DM_TRUE == dc__run_cmd(apcHelp, 5000u, &stRes) && (0 == stRes.i64ExitCode),
          "audit1d: --help exits 0");
    dc_spawn_res_free(&stRes);
  }

  dc_sb_free(&stBrokenJson);
  dc_sb_free(&stBadFindings);
  dc_sb_free(&stValidFindings);
  dc_sb_free(&stBadLedger);
  dc_sb_free(&stStrictLedger);
  dc_sb_free(&stValidLedger);
  return;
}

/* ==========================================================================
 * 2. drift-check 测试（绿样本 / 3 类漂移 / fenced code 免误报 / exit 0/1/2）
 * ========================================================================== */

static void test_drift_check(dm_in const char *pcBin, dm_in const char *pcTmp)
{
  dc_sb_st stRepo;
  dc_sb_st stSrcAbs;
  dc_sb_st stGoodDoc;
  dc_sb_st stBadDoc;
  dc_sb_st stGoodBody;
  dc_sb_st stDocsDir;
  dc_spawn_res_st stRes;
  dc_json_st *pstDoc = NULL;
  dc_error_st stErr;

  dc_sb_init(&stRepo);
  dc_sb_init(&stSrcAbs);
  dc_sb_init(&stGoodDoc);
  dc_sb_init(&stBadDoc);
  dc_sb_init(&stGoodBody);
  dc_sb_init(&stDocsDir);
  (void)dc_plat_path_join(&stRepo, pcTmp, "drift_repo");
  (void)dc_plat_path_join(&stSrcAbs, stRepo.pcData, "src/app.c");
  (void)dc_plat_path_join(&stGoodDoc, stRepo.pcData, "docs/good.md");
  (void)dc_plat_path_join(&stBadDoc, stRepo.pcData, "docs/bad.md");
  (void)dc_plat_path_join(&stDocsDir, stRepo.pcData, "docs");

  dc__write_text(stRepo.pcData, "src/app.c",
                 "/* line 1 */\n"
                 "int handle_auth(int x)\n"
                 "{\n"
                 "  return x + 1;\n"
                 "}\n");

  /* 2a. 绿样本：含相对链接、file:// 绝对链接、行内行号与符号、HTML drift-symbol 注释 + fenced 假路径 */
  (void)dc_sb_appendf(
      &stGoodBody,
      "# Architecture\n"
      "See [app](src/app.c#L1-L5) and [abs](file://%s#L2-4) and [sym](src/app.c#handle_auth).\n"
      "Inline ref `src/app.c:2-5`, `src/app.c::handle_auth`, `src/app.c#handle_auth`.\n"
      "<!-- drift-symbol: src/app.c :: handle_auth -->\n"
      "Ignore web [docs](https://example.com/fake.c#L999), [mail](mailto:a@b.c), [sec](#intro).\n"
      "Ignore image ![diagram](missing_img.png).\n"
      "```c\n"
      "// Inside fenced code block: must NOT trigger drift\n"
      "See [ghost](src/ghost.c#L999) and `src/nonexistent.c:999` and `src/app.c::renamed_sym`.\n"
      "```\n",
      stSrcAbs.pcData);
  dc__write_text(stRepo.pcData, "docs/good.md", stGoodBody.pcData);

  {
    const char *apcOk[] = {pcBin,   "drift-check", "--doc", stGoodDoc.pcData,
                           "--repo", stRepo.pcData, "--json", NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcOk, 10000u, &stRes), "drift2a: clean doc CLI spawned");
    CHECK(0 == stRes.i64ExitCode, "drift2a: clean doc exits 0 (fenced fakes ignored)");
    dc_err_clear(&stErr);
    if ((NULL != stRes.stStdout.pcData) &&
        (DC_ERR_OK == dc_json_parse(stRes.stStdout.pcData, stRes.stStdout.uLen, &pstDoc, &stErr)))
    {
      CHECK(DM_TRUE == dc_jget_bool(pstDoc, "ok", DM_FALSE), "drift2a: ok==true");
      CHECK(DM_TRUE == dc_jget_bool(pstDoc, "pass", DM_FALSE), "drift2a: pass==true");
      CHECK(1 == dc_jget_int(pstDoc, "docs_scanned", -1), "drift2a: docs_scanned==1");
      CHECK(7 == dc_jget_int(pstDoc, "anchors_checked", -1), "drift2a: 7 valid anchors checked");
      CHECK(0 == dc_jget_int(pstDoc, "drift_count", -1), "drift2a: drift_count==0");
      dc_json_free(pstDoc);
      pstDoc = NULL;
    }
    else
    {
      CHECK(DM_FALSE, "drift2a: produced valid JSON");
    }
    dc_spawn_res_free(&stRes);
  }

  /* 2b. 红样本：3 类漂移（missing-file / line-out-of-range / missing-symbol）+ 目录递归扫描 */
  dc__write_text(
      stRepo.pcData, "docs/bad.md",
      "# Drifted Doc\n"
      "Missing file: [gone](src/deleted_mod.c#L1).\n"
      "Line overflow: `src/app.c:10-20`.\n"
      "Renamed symbol: `src/app.c::old_auth_fn`.\n"
      "Comment symbol: <!-- drift-symbol: src/app.c :: vanished_sym -->\n");

  {
    dc_sv_st stDocArg;
    dc_drift_opt_st stOpt;
    dc_drift_res_st stDrRes;

    dc_sv_init(&stDocArg);
    (void)dc_sv_push(&stDocArg, stDocsDir.pcData);
    memset(&stOpt, 0, sizeof(stOpt));
    stOpt.pstDocPaths = &stDocArg;
    stOpt.pcRepoDir = stRepo.pcData;
    dc_err_clear(&stErr);
    CHECK(DC_ERR_OK == dc_drift_check_run(&stOpt, &stDrRes, &stErr), "drift2b: C API dir scan ok");
    CHECK(DM_FALSE == stDrRes.bPass, "drift2b: drifted dir fails");
    CHECK(2 == stDrRes.i64DocsScanned, "drift2b: recursively scanned 2 markdown docs");
    CHECK(4 == stDrRes.i64DriftCount, "drift2b: caught all 4 drifts across rules");
    CHECK(DM_TRUE == dc__arr_has_rule(stDrRes.pstReport, "drifts", "missing-file"),
          "drift2b: catches missing-file");
    CHECK(DM_TRUE == dc__arr_has_rule(stDrRes.pstReport, "drifts", "line-out-of-range"),
          "drift2b: catches line-out-of-range");
    CHECK(DM_TRUE == dc__arr_has_rule(stDrRes.pstReport, "drifts", "missing-symbol"),
          "drift2b: catches missing-symbol");
    dc_drift_res_free(&stDrRes);
    dc_sv_free(&stDocArg);
  }

  {
    const char *apcBad[] = {pcBin,   "--json",      "drift-check", "--doc",
                            stBadDoc.pcData, "--repo", stRepo.pcData, NULL};
    CHECK(DM_TRUE == dc__run_cmd(apcBad, 10000u, &stRes), "drift2b: CLI bad doc spawned");
    CHECK(1 == stRes.i64ExitCode, "drift2b: CLI bad doc exits 1");
    CHECK((NULL != stRes.stStdout.pcData) &&
              (NULL != strstr(stRes.stStdout.pcData, "\"missing-file\"")) &&
              (NULL != strstr(stRes.stStdout.pcData, "\"line-out-of-range\"")) &&
              (NULL != strstr(stRes.stStdout.pcData, "\"missing-symbol\"")),
          "drift2b: JSON output contains all 3 drift rules");
    dc_spawn_res_free(&stRes);
  }

  /* 2c. 非法参数 / 不存在 --doc 或 --repo 返 exit 2，--help 返 exit 0 */
  {
    const char *apcNoDoc[] = {pcBin, "drift-check", "--repo", stRepo.pcData, NULL};
    const char *apcBadDocPath[] = {pcBin,   "drift-check", "--doc", "/nonexistent/doc.md",
                                   "--repo", stRepo.pcData, NULL};
    const char *apcBadRepo[] = {pcBin,   "drift-check", "--doc", stGoodDoc.pcData,
                                "--repo", "/nonexistent/repo_dir", NULL};
    const char *apcHelp[] = {pcBin, "drift-check", "-h", NULL};

    CHECK(DM_TRUE == dc__run_cmd(apcNoDoc, 5000u, &stRes) && (2 == stRes.i64ExitCode),
          "drift2c: missing --doc exits 2");
    dc_spawn_res_free(&stRes);
    CHECK(DM_TRUE == dc__run_cmd(apcBadDocPath, 5000u, &stRes) && (2 == stRes.i64ExitCode),
          "drift2c: nonexistent --doc exits 2");
    dc_spawn_res_free(&stRes);
    CHECK(DM_TRUE == dc__run_cmd(apcBadRepo, 5000u, &stRes) && (2 == stRes.i64ExitCode),
          "drift2c: nonexistent --repo exits 2");
    dc_spawn_res_free(&stRes);
    CHECK(DM_TRUE == dc__run_cmd(apcHelp, 5000u, &stRes) && (0 == stRes.i64ExitCode),
          "drift2c: -h exits 0");
    dc_spawn_res_free(&stRes);
  }

  dc_sb_free(&stDocsDir);
  dc_sb_free(&stGoodBody);
  dc_sb_free(&stBadDoc);
  dc_sb_free(&stGoodDoc);
  dc_sb_free(&stSrcAbs);
  dc_sb_free(&stRepo);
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
  dc_sb_init(&stTmp);
  CHECK(DM_TRUE == dc__make_tmp("dc_au_dr_test", &stTmp), "created temp test directory");
  if (stTmp.uLen > 0u)
  {
    test_audit_check(acBin, stTmp.pcData);
    test_drift_check(acBin, stTmp.pcData);
    (void)dm_fs_rm_rf(stTmp.pcData);
  }
  dc_sb_free(&stTmp);
  check_slub_zero_leaks();
  (void)printf("test_code_audit_drift: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
