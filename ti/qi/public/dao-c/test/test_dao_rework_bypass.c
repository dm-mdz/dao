/**
 ******************************************************************************
 * @file    test_dao_rework_bypass.c
 * @author  dao
 * @version 0.2.1
 * @brief   DAO-097 引擎层防绕过 max_rework_rounds=2 完整 16 项自动化单测矩阵：
 *          TC-097-01..16 覆盖关口 1(start-task 显隐双检) / 关口 2(finish.outputs 全员硬拦) /
 *          关口 3(review 即时熔断信号) / S-* 四重防伪单轮放行 / 跨 worktree 路径边界与零误杀。
 ******************************************************************************
 */

#include "dao_internal.h"
#include "engine/dao_engine_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_iPass = 0;
static int g_iFail = 0;

#define RW_CHECK(cond, msg)                                                                        \
  do                                                                                               \
  {                                                                                                \
    if (cond)                                                                                      \
    {                                                                                              \
      g_iPass++;                                                                                   \
    }                                                                                              \
    else                                                                                           \
    {                                                                                              \
      g_iFail++;                                                                                   \
      fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg));                            \
    }                                                                                              \
  } while (0)

static void rw__unset_probe_env(void)
{
  (void)dm_os_unsetenv("DAO_TRANSCRIPT_PATH");
  (void)dm_os_unsetenv("DAO_CONVERSATION_ID");
  (void)dm_os_unsetenv("ANTIGRAVITY_CONVERSATION_ID");
  (void)dm_os_unsetenv("ANTIGRAVITY_APP_DATA_DIR");
  (void)dm_os_unsetenv("AGY_CONVERSATION_ID");
  (void)dm_os_unsetenv("CODEX_HOME");
  (void)dm_os_unsetenv("CODEX_SESSION_ID");
  (void)dm_os_unsetenv("CODEX_THREAD_ID");
  (void)dm_os_unsetenv("OPENCODE");
  (void)dm_os_unsetenv("OPENCODE_SESSION_ID");
  (void)dm_os_unsetenv("DAO_HOST");
  (void)dm_os_unsetenv("DAO_ORCHESTRATOR");
  return;
}

static void rw__make_tmp_dir(dm_in const char *pcTag, dm_out dao_sb_st *pstOut)
{
  char acTmp[512];
  size_t uSz = sizeof(acTmp);
  uint32 u32Rand = 0u;
  dm_pid_t iPid = dm_os_getpid();

  dao_sb_clear(pstOut);
  if (0 != dm_os_tmpdir(acTmp, &uSz))
  {
    (void)snprintf(acTmp, sizeof(acTmp), "/tmp");
  }
  dao_path_norm_slashes(acTmp);
  (void)dm_random(NULL, NULL, &u32Rand, sizeof(u32Rand), 0u, NULL);
  (void)dao_sb_appendf(pstOut, "%s/dao_rw_%s_%d_%u", acTmp, pcTag, (int)iPid, (unsigned)u32Rand);
  dao_path_norm_slashes(pstOut->pcData);
  (void)dm_fs_mkdir_p(pstOut->pcData, 0755);
  return;
}

static void rw__write_file(dm_in const char *pcRoot, dm_in const char *pcRel,
                           dm_in const char *pcContent)
{
  dao_sb_st stPath;
  dao_sb_st stDir;
  const char *pcSlash = NULL;

  dao_sb_init(&stPath);
  if ((NULL != pcRoot) && ('\0' != pcRoot[0]))
  {
    (void)dao_sb_appendf(&stPath, "%s/%s", pcRoot, pcRel);
  }
  else
  {
    (void)dao_sb_append(&stPath, pcRel);
  }
  dao_path_norm_slashes(stPath.pcData);
  pcSlash = strrchr(stPath.pcData, '/');
  if (NULL != pcSlash)
  {
    dao_sb_init(&stDir);
    (void)dao_sb_append_n(&stDir, stPath.pcData, (size_t)(pcSlash - stPath.pcData));
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
    dao_sb_free(&stDir);
  }
  {
    FILE *pf = fopen(stPath.pcData, "wb");
    if (NULL != pf)
    {
      (void)fwrite(pcContent, 1u, strlen(pcContent), pf);
      (void)fclose(pf);
    }
  }
  dao_sb_free(&stPath);
  return;
}

static void rw__seed_repo(dm_in const char *pcRoot, dm_in uint32 u32MaxRounds,
                          dm_in double dOverlapThr)
{
  dao_sb_st stCfg;

  dao_sb_init(&stCfg);
  (void)dao_sb_appendf(&stCfg,
                       "[gate]\n"
                       "max_rework_rounds = %u\n"
                       "rework_overlap_threshold = %.2f\n",
                       (unsigned)u32MaxRounds, dOverlapThr);
  rw__write_file(pcRoot, "ti/config.toml", stCfg.pcData);
  dao_sb_free(&stCfg);

  rw__write_file(pcRoot, "yong/demo/config.toml", "[flow]\nname = \"demo\"\n");
  rw__write_file(pcRoot, "yong/demo/dao/public/dao-demo-1.md",
                 "---\n"
                 "id: dao-demo-1\n"
                 "layer: 道\n"
                 "mode: 固定\n"
                 "title: Demo Dao\n"
                 "parent: []\n"
                 "use_when: always\n"
                 "not_when: never\n"
                 "lifecycle: 在用\n"
                 "version: 1\n"
                 "---\n"
                 "# Demo Dao\n\n## 原则\n1. Keep clean\n\n## 执行清单\n1. Check output\n");
  rw__write_file(pcRoot, "yong/demo/fa/public/fa-demo-1.md",
                 "---\n"
                 "id: fa-demo-1\n"
                 "layer: 法\n"
                 "mode: 固定\n"
                 "title: Demo Fa\n"
                 "parent: [dao-demo-1]\n"
                 "use_when: always\n"
                 "not_when: never\n"
                 "lifecycle: 在用\n"
                 "version: 1\n"
                 "---\n"
                 "# Demo Fa\n\n## 原则\n1. Keep clean\n\n## 执行清单\n1. Check plan\n");
  rw__write_file(pcRoot, "yong/demo/shu/public/shu-demo-1.md",
                 "---\n"
                 "id: shu-demo-1\n"
                 "layer: 术\n"
                 "mode: 固定\n"
                 "title: Demo Shu\n"
                 "parent: [fa-demo-1]\n"
                 "use_when: always\n"
                 "not_when: never\n"
                 "lifecycle: 在用\n"
                 "version: 1\n"
                 "---\n"
                 "# Demo Shu\n\n## 原则\n1. Keep clean\n\n## 执行清单\n1. Execute step\n");
  rw__write_file(pcRoot, "yong/demo/qi/public/qi-demo-1.md",
                 "---\n"
                 "id: qi-demo-1\n"
                 "layer: 器\n"
                 "mode: 固定\n"
                 "title: Demo Qi\n"
                 "parent: [shu-demo-1]\n"
                 "use_when: always\n"
                 "not_when: never\n"
                 "lifecycle: 在用\n"
                 "version: 1\n"
                 "---\n"
                 "# Demo Qi\n\n## 原则\n1. Keep clean\n\n## 执行清单\n1. Run tool\n");
  return;
}

static dao_actor_st rw__actor(dm_in dao_role_et eRole, dm_in const char *pcName)
{
  dao_actor_st stA;
  memset(&stA, 0, sizeof(stA));
  stA.eRole = eRole;
  stA.pcName = (char *)pcName;
  stA.pcPlatform = "cli";
  return stA;
}

static dao_err_code_et rw__call(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstActor,
                                dm_in const char *pcTool, dm_in const char *pcArgsJson,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  dao_call_req_st stReq;
  dao_sb_st stOutJson;
  dao_err_code_et eRc = DAO_ERR_OK;

  *ppstOut = NULL;
  dao_err_clear(pstErr);
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = pstActor;
  stReq.pcTool = pcTool;
  stReq.pcArgsJson = pcArgsJson;
  dao_sb_init(&stOutJson);
  eRc = dao_call(&stReq, &stOutJson, pstErr);
  if ((DAO_ERR_OK == eRc) && (stOutJson.uLen > 0u))
  {
    dao_error_st stParseErr;
    dao_err_clear(&stParseErr);
    (void)dao_json_parse(stOutJson.pcData, ppstOut, &stParseErr);
  }
  dao_sb_free(&stOutJson);
  return eRc;
}

static const char *rw__jstr(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  const char *pcVal = (NULL != pstObj) ? dao_st_jstr(pstObj, pcKey) : NULL;
  return (NULL != pcVal) ? pcVal : "";
}

static void rw__select_chain(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstActor,
                             dm_in const char *pcTaskId)
{
  dao_sb_st stArgs;
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;
  const char *apcCards[4] = {"dao-demo-1", "fa-demo-1", "shu-demo-1", "qi-demo-1"};
  size_t uI = 0u;

  dao_sb_init(&stArgs);
  for (uI = 0u; uI < 4u; uI++)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"card\":\"%s\"}", pcTaskId, apcCards[uI]);
    (void)rw__call(pstCtx, pstActor, "dao_view", stArgs.pcData, &pstOut, &stErr);
    dao_json_free(pstOut);
  }
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"cards\":[\"dao-demo-1\",\"fa-demo-1\",\"shu-demo-1\",\"qi-demo-1\"],"
      "\"reason\":\"test chain\"}",
      pcTaskId);
  (void)rw__call(pstCtx, pstActor, "dao_select_chain", stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  dao_sb_free(&stArgs);
  return;
}

static void rw__start_finish_fail(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstActor,
                                  dm_in const dao_actor_st *pstQc, dm_in const char *pcStartJson,
                                  dm_in const char *pcOutputsJson, dm_out char *pcTaskIdOut,
                                  dm_in size_t uIdCap, dm_out dao_json_st **ppstRevOut)
{
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;
  dao_sb_st stArgs;
  dao_err_code_et eRc = DAO_ERR_OK;
  bool_t bHasRework = (NULL != strstr(pcStartJson, "\"rework_of\"")) ? DM_TRUE : DM_FALSE;

  eRc = rw__call(pstCtx, pstActor, "dao_start_task", pcStartJson, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "helper start_task ok");
  (void)snprintf(pcTaskIdOut, uIdCap, "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  if (DM_FALSE == bHasRework)
  {
    rw__select_chain(pstCtx, pstActor, pcTaskIdOut);
  }
  dao_sb_init(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":%s,\"quick\":true}", pcTaskIdOut,
                       pcOutputsJson);
  eRc = rw__call(pstCtx, pstActor, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "helper finish ok");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"verdict\":\"退回\",\"rating\":3,\"note\":\"defect\"}",
                       pcTaskIdOut);
  eRc = rw__call(pstCtx, pstQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "helper review fail ok");
  if (NULL != ppstRevOut)
  {
    *ppstRevOut = pstOut;
  }
  else
  {
    dao_json_free(pstOut);
  }
  dao_sb_free(&stArgs);
  return;
}

/* ==========================================================================
 * TC-097-01 & TC-097-02: V1 相对路径绕过 + V2 双空绕过 + 关口 3 熔断信号
 * ========================================================================== */
static void test_tc01_tc02_v1_v2_bypass(void)
{
  dao_sb_st stRoot;
  dao_sb_st stWt;
  dao_sb_st stOutArr;
  dao_sb_st stStart;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stArch = rw__actor(DAO_ROLE_POST, "arch-01");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-01");
  char acT1[64], acT2[64], acT3[64];
  dao_json_st *pstRev2 = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stWt);
  rw__make_tmp_dir("tc01", &stRoot);
  rw__make_tmp_dir("tc01_wt", &stWt);
  rw__seed_repo(stRoot.pcData, 2u, 0.50);
  rw__write_file(stWt.pcData, "docs/spec/00.md", "spec 00\n");
  rw__write_file(stWt.pcData, "docs/spec/01.md", "spec 01\n");
  rw__write_file(stWt.pcData, "docs/spec/02.md", "spec 02\n");

  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);
  RW_CHECK(NULL != pstCtx, "TC01 open ctx");

  dao_sb_init(&stOutArr);
  (void)dao_sb_appendf(&stOutArr, "[\"%s/docs/spec/00.md\",\"%s/docs/spec/01.md\",\"%s/docs/spec/02.md\"]",
                       stWt.pcData, stWt.pcData, stWt.pcData);

  rw__start_finish_fail(
      pstCtx, &stArch, &stQc,
      "{\"episode\":\"ep-01\",\"subtask\":\"design\",\"goal\":\"draft spec v1\",\"kind\":\"固定\","
      "\"stage\":\"S2\"}",
      stOutArr.pcData, acT1, sizeof(acT1), NULL);

  dao_sb_init(&stStart);
  (void)dao_sb_appendf(
      &stStart,
      "{\"episode\":\"ep-01\",\"subtask\":\"design\",\"goal\":\"draft spec v2\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail(pstCtx, &stArch, &stQc, stStart.pcData, stOutArr.pcData, acT2, sizeof(acT2),
                        &pstRev2);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstRev2, "rework_circuit_breaker");
    RW_CHECK(NULL != pstBrk, "TC01 R2 emits rework_circuit_breaker");
    RW_CHECK(DM_TRUE == dao_st_jbool(pstBrk, "tripped", DM_FALSE), "TC01 R2 breaker tripped=true");
    RW_CHECK(0 == strcmp(rw__jstr(pstBrk, "action_required"), "STOP_AND_ESCALATE_ABC"),
             "TC01 R2 breaker action_required");
  }
  dao_json_free(pstRev2);

  /* TC-097-01 (V1): rework_of=null + relative design_artifacts -> start-task hard-blocked */
  eRc = rw__call(pstCtx, &stArch, "dao_start_task",
                 "{\"episode\":\"ep-01\",\"subtask\":\"design\",\"goal\":\"bypass with rel arts\","
                 "\"kind\":\"固定\",\"stage\":\"S2\","
                 "\"design_artifacts\":[\"docs/spec/00.md\",\"docs/spec/01.md\",\"docs/spec/02.md\"]}",
                 &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_BYPASS")),
           "TC01 V1 start-task hard-blocks rel design_artifacts bypass");
  dao_json_free(pstOut);

  /* TC-097-02 (V2): rework_of=null + design_artifacts=null -> start warns, finish hard-blocks */
  eRc = rw__call(pstCtx, &stArch, "dao_start_task",
                 "{\"episode\":\"ep-01\",\"subtask\":\"design\",\"goal\":\"bypass with null arts\","
                 "\"kind\":\"固定\",\"stage\":\"S2\"}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC02 V2 start-task with null arts allowed with warning");
  {
    const dao_json_st *pstW = dao_json_obj_get(pstOut, "rework_warning");
    RW_CHECK((NULL != pstW) && (DM_TRUE == dao_st_jbool(pstW, "circuit_breaker_active", DM_FALSE)),
             "TC02 V2 start-task attaches circuit_breaker_active rework_warning");
  }
  (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stArch, acT3);

  dao_sb_clear(&stStart);
  (void)dao_sb_appendf(&stStart,
                       "{\"task\":\"%s\",\"outputs\":[\"%s/docs/spec/00.md\",\"%s/docs/spec/01.md\"],"
                       "\"quick\":true}",
                       acT3, stWt.pcData, stWt.pcData);
  eRc = rw__call(pstCtx, &stArch, "dao_finish", stStart.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_BYPASS")),
           "TC02 V2 finish hard-blocks overlapping outputs");
  dao_json_free(pstOut);

  /* Confirm zero finished event persisted for T3 */
  {
    dao_sb_st stTrArgs;
    dao_json_st *pstTr = NULL;
    const dao_json_st *pstTaskObj = NULL;
    dao_sb_init(&stTrArgs);
    (void)dao_sb_appendf(&stTrArgs, "{\"task\":\"%s\"}", acT3);
    eRc = rw__call(pstCtx, &stQc, "dao_trace", stTrArgs.pcData, &pstTr, &stErr);
    pstTaskObj = (NULL != pstTr) ? dao_json_obj_get(pstTr, "task") : NULL;
    RW_CHECK((DAO_ERR_OK == eRc) && (NULL != pstTaskObj) &&
                 (0 != strcmp(rw__jstr(pstTaskObj, "status"), "\xe5\xb7\xb2\xe5\xae\x8c\xe6\x88\x90")),
             "TC02 V2 blocked finish persists 0 finished events");
    dao_json_free(pstTr);
    dao_sb_free(&stTrArgs);
  }

  dao_ctx_free(pstCtx);
  dao_sb_free(&stStart);
  dao_sb_free(&stOutArr);
  (void)dm_fs_rm_rf(stWt.pcData);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stWt);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-097-03 / 04 / 05: 双无 rework_of / 混合 null+rework_of / 星型拓扑
 * ========================================================================== */
static void test_tc03_04_05_topology_bypasses(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-01");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-01");
  char acT1[64], acT2[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc03", &stRoot);
  rw__seed_repo(stRoot.pcData, 2u, 0.50);
  rw__write_file(stRoot.pcData, "src/a.c", "int a;\n");
  rw__write_file(stRoot.pcData, "src/b.c", "int b;\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* TC-097-03: 2 rounds both rework_of=null */
  rw__start_finish_fail(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-03\",\"subtask\":\"impl\",\"goal\":\"round1\",\"kind\":\"固定\","
      "\"stage\":\"S4\"}",
      "[\"src/a.c\",\"src/b.c\"]", acT1, sizeof(acT1), NULL);

  eRc = rw__call(pstCtx, &stDev, "dao_start_task",
                 "{\"episode\":\"ep-03\",\"subtask\":\"impl\",\"goal\":\"round2 null rework\","
                 "\"kind\":\"固定\",\"stage\":\"S4\",\"design_artifacts\":[\"src/a.c\",\"src/b.c\"]}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC03 R2 null rework allowed with warning");
  {
    const dao_json_st *pstW = dao_json_obj_get(pstOut, "rework_warning");
    RW_CHECK((NULL != pstW) && (DM_FALSE == dao_st_jbool(pstW, "circuit_breaker_active", DM_TRUE)),
             "TC03 R2 emits non-blocking rework_warning");
  }
  (void)snprintf(acT2, sizeof(acT2), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDev, acT2);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"outputs\":[\"src/a.c\",\"src/b.c\"],\"quick\":true}",
                       acT2);
  eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC03 T2 finish ok");
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"verdict\":\"退回\",\"rating\":3,\"note\":\"r2 fail\"}",
                       acT2);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC03 R2 review ok");
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDev, "dao_start_task",
                 "{\"episode\":\"ep-03\",\"subtask\":\"impl\",\"goal\":\"round3 null bypass\","
                 "\"kind\":\"固定\",\"stage\":\"S4\",\"design_artifacts\":[\"src/a.c\",\"src/b.c\"]}",
                 &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_BYPASS")),
           "TC03 R3 null rework hard-blocked");
  dao_json_free(pstOut);

  /* TC-097-04 (V3a): mixed null + rework_of=T2 -> hard-blocked */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-03\",\"subtask\":\"impl\",\"goal\":\"round3 mixed rework_of\","
      "\"kind\":\"固定\",\"stage\":\"S4\",\"rework_of\":\"%s\"}",
      acT2);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_REACHED")),
           "TC04 V3a mixed null+rework_of hard-blocked");
  dao_json_free(pstOut);

  /* TC-097-05 (V3b): star topology T1 <- T2(T1) <- T3(T1) -> hard-blocked */
  rw__start_finish_fail(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-05\",\"subtask\":\"star\",\"goal\":\"star r1\",\"kind\":\"固定\","
      "\"stage\":\"S4\"}",
      "[\"src/a.c\"]", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-05\",\"subtask\":\"star\",\"goal\":\"star r2\",\"kind\":\"固定\","
      "\"stage\":\"S4\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"src/a.c\"]", acT2, sizeof(acT2),
                        NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-05\",\"subtask\":\"star\",\"goal\":\"star r3 pointing T1\","
      "\"kind\":\"固定\",\"stage\":\"S4\",\"rework_of\":\"%s\"}",
      acT1);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_REACHED")),
           "TC05 V3b star topology rework_of=T1 hard-blocked");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-097-06 / 07 / 08 / 09: 换名绕过拦截 + 共享spec/全新文档/跨阶段 0 误杀
 * ========================================================================== */
static void test_tc06_07_08_09_actors_and_exemptions(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDevA = rw__actor(DAO_ROLE_POST, "dev-a");
  dao_actor_st stDevB = rw__actor(DAO_ROLE_POST, "dev-b");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-01");
  char acT1[64], acT2[64], acT3[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc06", &stRoot);
  rw__seed_repo(stRoot.pcData, 2u, 0.50);
  rw__write_file(stRoot.pcData, "docs/spec.md", "spec\n");
  rw__write_file(stRoot.pcData, "docs/redlines.md", "redlines\n");
  rw__write_file(stRoot.pcData, "src/mod_a.c", "int a;\n");
  rw__write_file(stRoot.pcData, "src/mod_b.c", "int b;\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* TC-097-06: dev-a fails 2 rounds on [mod_a.c, mod_b.c]; dev-b tries to finish same outputs */
  rw__start_finish_fail(
      pstCtx, &stDevA, &stQc,
      "{\"episode\":\"ep-06\",\"subtask\":\"impl\",\"goal\":\"round 1\",\"kind\":\"固定\","
      "\"stage\":\"S4\"}",
      "[\"src/mod_a.c\",\"src/mod_b.c\"]", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-06\",\"subtask\":\"impl\",\"goal\":\"round 2\",\"kind\":\"固定\","
      "\"stage\":\"S4\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail(pstCtx, &stDevA, &stQc, stArgs.pcData, "[\"src/mod_a.c\",\"src/mod_b.c\"]",
                        acT2, sizeof(acT2), NULL);

  eRc = rw__call(
      pstCtx, &stDevB, "dao_start_task",
      "{\"episode\":\"ep-06\",\"subtask\":\"impl\",\"goal\":\"renamed actor\",\"kind\":\"固定\","
      "\"stage\":\"S4\",\"design_artifacts\":[\"src/mod_a.c\",\"src/mod_b.c\"]}",
      &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC06 cross-actor start-task not blocked");
  {
    const dao_json_st *pstW = dao_json_obj_get(pstOut, "rework_warning");
    RW_CHECK((NULL != pstW) && (DM_TRUE == dao_st_jbool(pstW, "circuit_breaker_active", DM_FALSE)),
             "TC06 cross-actor start-task attaches circuit_breaker_active warning");
  }
  (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDevB, acT3);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"task\":\"%s\",\"outputs\":[\"src/mod_a.c\",\"src/mod_b.c\"],\"quick\":true}",
      acT3);
  eRc = rw__call(pstCtx, &stDevB, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_BYPASS")),
           "TC06 cross-actor finish hard-blocked on overlapping outputs");
  dao_json_free(pstOut);

  /* TC-097-07: cross-actor shared S4 spec.md with disjoint outputs -> 0 false positive */
  rw__start_finish_fail(
      pstCtx, &stDevA, &stQc,
      "{\"episode\":\"ep-07\",\"subtask\":\"mod-a\",\"goal\":\"round 1\",\"kind\":\"固定\","
      "\"stage\":\"S4\",\"design_artifacts\":[\"docs/spec.md\"]}",
      "[\"src/mod_a.c\"]", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-07\",\"subtask\":\"mod-a\",\"goal\":\"round 2\",\"kind\":\"固定\","
      "\"stage\":\"S4\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail(pstCtx, &stDevA, &stQc, stArgs.pcData, "[\"src/mod_a.c\"]", acT2,
                        sizeof(acT2), NULL);

  eRc = rw__call(pstCtx, &stDevB, "dao_start_task",
                 "{\"episode\":\"ep-07\",\"subtask\":\"mod-b\",\"goal\":\"parallel mod b\","
                 "\"kind\":\"固定\",\"stage\":\"S4\",\"design_artifacts\":[\"docs/spec.md\"]}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC07 cross-actor shared spec start-task OK");
  (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDevB, acT3);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"src/mod_b.c\"],\"quick\":true}",
                       acT3);
  eRc = rw__call(pstCtx, &stDevB, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC07 cross-actor disjoint output finish OK");
  dao_json_free(pstOut);

  /* TC-097-08: same actor brand new unrelated doc -> 0 false positive */
  rw__start_finish_fail(
      pstCtx, &stDevA, &stQc,
      "{\"episode\":\"ep-08\",\"subtask\":\"doc\",\"goal\":\"round 1\",\"kind\":\"固定\","
      "\"stage\":\"S2\"}",
      "[\"docs/spec.md\"]", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-08\",\"subtask\":\"doc\",\"goal\":\"round 2\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail(pstCtx, &stDevA, &stQc, stArgs.pcData, "[\"docs/spec.md\"]", acT2,
                        sizeof(acT2), NULL);
  eRc = rw__call(pstCtx, &stDevA, "dao_start_task",
                 "{\"episode\":\"ep-08\",\"subtask\":\"newdoc\",\"goal\":\"unrelated redlines\","
                 "\"kind\":\"固定\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/redlines.md\"]}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC08 same-actor unrelated doc start-task OK");
  (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDevA, acT3);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"outputs\":[\"docs/redlines.md\"],\"quick\":true}", acT3);
  eRc = rw__call(pstCtx, &stDevA, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC08 same-actor unrelated doc finish OK");
  dao_json_free(pstOut);

  /* TC-097-09: cross-stage S2 -> S4 referencing same docs/spec.md -> 0 false positive */
  eRc = rw__call(pstCtx, &stDevA, "dao_start_task",
                 "{\"episode\":\"ep-08\",\"subtask\":\"impl\",\"goal\":\"cross stage s4\","
                 "\"kind\":\"固定\",\"stage\":\"S4\",\"design_artifacts\":[\"docs/spec.md\"]}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC09 cross-stage S4 start-task OK");
  (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDevA, acT3);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/spec.md\"],\"quick\":true}",
                       acT3);
  eRc = rw__call(pstCtx, &stDevA, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC09 cross-stage S4 finish OK");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-097-10 / 11 / 12: 并行双审 + pass=true 复位 + P2 不阻断与 problems[] max
 * ========================================================================== */
static void test_tc10_11_12_causal_reset_severity(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev1 = rw__actor(DAO_ROLE_POST, "dev-p1");
  dao_actor_st stDev2 = rw__actor(DAO_ROLE_POST, "dev-p2");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-01");
  char acT1[64], acT2[64], acT3[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc10", &stRoot);
  rw__seed_repo(stRoot.pcData, 2u, 0.50);
  rw__write_file(stRoot.pcData, "docs/doc.md", "doc\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* TC-097-10: parallel double-review folds to 1 causal round (R1b MUST NOT trip breaker) */
  eRc = rw__call(pstCtx, &stDev1, "dao_start_task",
                 "{\"episode\":\"ep-10\",\"subtask\":\"par-a\",\"goal\":\"parallel a\","
                 "\"kind\":\"固定\",\"stage\":\"S2\"}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC10 T1a start ok");
  (void)snprintf(acT1, sizeof(acT1), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDev1, acT1);

  eRc = rw__call(pstCtx, &stDev2, "dao_start_task",
                 "{\"episode\":\"ep-10\",\"subtask\":\"par-b\",\"goal\":\"parallel b\","
                 "\"kind\":\"固定\",\"stage\":\"S2\"}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC10 T1b start ok");
  (void)snprintf(acT2, sizeof(acT2), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDev2, acT2);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/doc.md\"],\"quick\":true}",
                       acT1);
  eRc = rw__call(pstCtx, &stDev1, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC10 T1a finish ok");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/doc.md\"],\"quick\":true}",
                       acT2);
  eRc = rw__call(pstCtx, &stDev2, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC10 T1b finish ok");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"退回\",\"rating\":3,\"note\":\"r1a\"}",
                       acT1);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_OK == eRc) && (NULL == dao_json_obj_get(pstOut, "rework_circuit_breaker")),
           "TC10 R1a does not trip breaker");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"退回\",\"rating\":3,\"note\":\"r1b\"}",
                       acT2);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_OK == eRc) && (NULL == dao_json_obj_get(pstOut, "rework_circuit_breaker")),
           "TC10 R1b parallel review does NOT falsely trip rework_circuit_breaker");
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDev1, "dao_start_task",
                 "{\"episode\":\"ep-10\",\"subtask\":\"par-fix\",\"goal\":\"round 2 after par\","
                 "\"kind\":\"固定\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/doc.md\"]}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC10 T2 allowed after parallel double-review (1 causal round)");
  {
    const dao_json_st *pstW = dao_json_obj_get(pstOut, "rework_warning");
    RW_CHECK((NULL != pstW) && (DM_FALSE == dao_st_jbool(pstW, "circuit_breaker_active", DM_TRUE)),
             "TC10 T2 emits round-1 warning without breaker");
  }
  dao_json_free(pstOut);

  /* TC-097-11 (a) implicit chain pass=true reset */
  rw__start_finish_fail(
      pstCtx, &stDev1, &stQc,
      "{\"episode\":\"ep-11a\",\"subtask\":\"doc\",\"goal\":\"round 1\",\"kind\":\"固定\","
      "\"stage\":\"S2\"}",
      "[\"docs/doc.md\"]", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-11a\",\"subtask\":\"doc\",\"goal\":\"r2 pass\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  eRc = rw__call(pstCtx, &stDev1, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC11a T2 start ok");
  (void)snprintf(acT2, sizeof(acT2), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/doc.md\"],\"quick\":true}",
                       acT2);
  eRc = rw__call(pstCtx, &stDev1, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC11a T2 finish ok");
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"rating\":5,\"note\":\"ok\"}",
                       acT2);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC11a T2 pass=true review ok");
  dao_json_free(pstOut);

  rw__start_finish_fail(
      pstCtx, &stDev1, &stQc,
      "{\"episode\":\"ep-11a\",\"subtask\":\"doc\",\"goal\":\"r3 new fail\",\"kind\":\"固定\","
      "\"stage\":\"S2\"}",
      "[\"docs/doc.md\"]", acT3, sizeof(acT3), NULL);
  eRc = rw__call(pstCtx, &stDev1, "dao_start_task",
                 "{\"episode\":\"ep-11a\",\"subtask\":\"doc\",\"goal\":\"r4 after reset\","
                 "\"kind\":\"固定\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/doc.md\"]}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC11a implicit chain T4 allowed after pass=true reset");
  dao_json_free(pstOut);

  /* TC-097-11 (b) explicit rework_of chain pass=true reset */
  rw__start_finish_fail(
      pstCtx, &stDev1, &stQc,
      "{\"episode\":\"ep-11b\",\"subtask\":\"doc\",\"goal\":\"round 1\",\"kind\":\"固定\","
      "\"stage\":\"S2\"}",
      "[\"docs/doc.md\"]", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-11b\",\"subtask\":\"doc\",\"goal\":\"r2 pass\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  eRc = rw__call(pstCtx, &stDev1, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC11b T2 start ok");
  (void)snprintf(acT2, sizeof(acT2), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/doc.md\"],\"quick\":true}",
                       acT2);
  eRc = rw__call(pstCtx, &stDev1, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC11b T2 finish ok");
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"通过\",\"rating\":5,\"note\":\"ok\"}",
                       acT2);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC11b T2 pass=true ok");
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-11b\",\"subtask\":\"doc\",\"goal\":\"r3 fail\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  rw__start_finish_fail(pstCtx, &stDev1, &stQc, stArgs.pcData, "[\"docs/doc.md\"]", acT3,
                        sizeof(acT3), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-11b\",\"subtask\":\"doc\",\"goal\":\"r4 explicit after reset\","
      "\"kind\":\"固定\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT3);
  eRc = rw__call(pstCtx, &stDev1, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC11b explicit chain T4 allowed after pass=true reset");
  dao_json_free(pstOut);

  /* TC-097-12 (a) implicit P2(SMALL) x2 does not block */
  {
    int iRound = 0;
    for (iRound = 0; iRound < 2; iRound++)
    {
      eRc = rw__call(pstCtx, &stDev1, "dao_start_task",
                     "{\"episode\":\"ep-12a\",\"subtask\":\"p2\",\"goal\":\"p2 polish\","
                     "\"kind\":\"固定\",\"stage\":\"S2\"}",
                     &pstOut, &stErr);
      RW_CHECK(DAO_ERR_OK == eRc, "TC12a start ok");
      (void)snprintf(acT1, sizeof(acT1), "%s", rw__jstr(pstOut, "task"));
      dao_json_free(pstOut);
      rw__select_chain(pstCtx, &stDev1, acT1);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/doc.md\"],\"quick\":true}",
                           acT1);
      eRc = rw__call(pstCtx, &stDev1, "dao_finish", stArgs.pcData, &pstOut, &stErr);
      RW_CHECK(DAO_ERR_OK == eRc, "TC12a finish ok");
      dao_json_free(pstOut);
      dao_sb_clear(&stArgs);
      (void)dao_sb_appendf(
          &stArgs,
          "{\"task\":\"%s\",\"verdict\":\"退回\",\"rating\":4,\"note\":\"minor p2\","
          "\"problem\":{\"phenomenon\":\"typo\",\"reason\":\"没照卡做\","
          "\"answers\":{\"visible\":\"隐蔽\",\"scope\":\"局部\",\"bottom_line\":\"无\"}}}",
          acT1);
      eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
      RW_CHECK((DAO_ERR_OK == eRc) && (NULL == dao_json_obj_get(pstOut, "rework_circuit_breaker")),
               "TC12a SMALL review does not trip breaker");
      dao_json_free(pstOut);
    }
    eRc = rw__call(pstCtx, &stDev1, "dao_start_task",
                   "{\"episode\":\"ep-12a\",\"subtask\":\"p2\",\"goal\":\"r3 after p2\","
                   "\"kind\":\"固定\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/doc.md\"]}",
                   &pstOut, &stErr);
    RW_CHECK(DAO_ERR_OK == eRc, "TC12a T3 start-task allowed after 2 SMALL fails");
    (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
    dao_json_free(pstOut);
    rw__select_chain(pstCtx, &stDev1, acT3);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/doc.md\"],\"quick\":true}",
                         acT3);
    eRc = rw__call(pstCtx, &stDev1, "dao_finish", stArgs.pcData, &pstOut, &stErr);
    RW_CHECK(DAO_ERR_OK == eRc, "TC12a T3 finish allowed after 2 SMALL fails");
    dao_json_free(pstOut);
  }

  /* TC-097-12 (b) explicit T1(MEDIUM) -> T2(rework_of=T1, SMALL) -> T3(rework_of=T2) allowed */
  rw__start_finish_fail(
      pstCtx, &stDev1, &stQc,
      "{\"episode\":\"ep-12b\",\"subtask\":\"p2\",\"goal\":\"r1 med\",\"kind\":\"固定\","
      "\"stage\":\"S2\"}",
      "[\"docs/doc.md\"]", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-12b\",\"subtask\":\"p2\",\"goal\":\"r2 small\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  eRc = rw__call(pstCtx, &stDev1, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC12b T2 start ok");
  (void)snprintf(acT2, sizeof(acT2), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/doc.md\"],\"quick\":true}",
                       acT2);
  eRc = rw__call(pstCtx, &stDev1, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC12b T2 finish ok");
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"退回\",\"rating\":4,\"note\":\"p2 only\","
      "\"problem\":{\"phenomenon\":\"nit\",\"reason\":\"没照卡做\","
      "\"answers\":{\"visible\":\"隐蔽\",\"scope\":\"局部\",\"bottom_line\":\"无\"}}}",
      acT2);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC12b T2 SMALL review ok");
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-12b\",\"subtask\":\"p2\",\"goal\":\"r3 explicit\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  eRc = rw__call(pstCtx, &stDev1, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC12b T3 explicit rework allowed after SMALL review");
  (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/doc.md\"],\"quick\":true}",
                       acT3);
  eRc = rw__call(pstCtx, &stDev1, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC12b T3 finish ok");
  dao_json_free(pstOut);

  /* TC-097-12 (c) problems=[P2(SMALL), P1(MEDIUM)] takes max -> MEDIUM -> trips breaker on R2 */
  rw__start_finish_fail(
      pstCtx, &stDev1, &stQc,
      "{\"episode\":\"ep-12c\",\"subtask\":\"mix\",\"goal\":\"r1 med\",\"kind\":\"固定\","
      "\"stage\":\"S2\"}",
      "[\"docs/doc.md\"]", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-12c\",\"subtask\":\"mix\",\"goal\":\"r2 mixed probs\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  eRc = rw__call(pstCtx, &stDev1, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC12c T2 start ok");
  (void)snprintf(acT2, sizeof(acT2), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/doc.md\"],\"quick\":true}",
                       acT2);
  eRc = rw__call(pstCtx, &stDev1, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC12c T2 finish ok");
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"退回\",\"rating\":3,\"note\":\"p2+p1\","
      "\"problems\":["
      "{\"phenomenon\":\"nit\",\"reason\":\"没照卡做\","
      "\"answers\":{\"visible\":\"隐蔽\",\"scope\":\"局部\",\"bottom_line\":\"无\"}},"
      "{\"phenomenon\":\"contract break\",\"reason\":\"没照卡做\","
      "\"answers\":{\"visible\":\"阻断\",\"scope\":\"模块\",\"bottom_line\":\"无\"}}]}",
      acT2);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_OK == eRc) && (NULL != dao_json_obj_get(pstOut, "rework_circuit_breaker")),
           "TC12c mixed problems=[SMALL,MEDIUM] evaluates to MEDIUM and trips breaker");
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-12c\",\"subtask\":\"mix\",\"goal\":\"r3 blocked\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  eRc = rw__call(pstCtx, &stDev1, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_GATE == eRc, "TC12c T3 blocked because R2 max severity >= MEDIUM");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-097-13 & TC-097-14: escalation_ref (S-*) 单轮放行、自动复臂与四重防伪
 * ========================================================================== */
static void test_tc13_tc14_escalation_ref(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-01");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-01");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-01");
  dao_actor_st stUser = rw__actor(DAO_ROLE_USER, "user-01");
  stUser.bVerified = DM_TRUE;
  char acT1[64], acT2[64], acT3[64];
  char acSOld[64], acSGlobal[64], acSRevoked[64], acSValid[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc13", &stRoot);
  rw__seed_repo(stRoot.pcData, 2u, 0.50);
  rw__write_file(stRoot.pcData, "docs/spec.md", "spec\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* Record an old S-* BEFORE R2 fail */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-13\","
                 "\"content\":\"old pre-fail decision\",\"quote\":\"旧拍板\"}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC14 record S_old ok");
  (void)snprintf(acSOld, sizeof(acSOld), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  /* 2 failed rounds -> circuit breaker active */
  rw__start_finish_fail(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-13\",\"subtask\":\"spec\",\"goal\":\"round 1\",\"kind\":\"固定\","
      "\"stage\":\"S2\"}",
      "[\"docs/spec.md\"]", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-13\",\"subtask\":\"spec\",\"goal\":\"round 2\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/spec.md\"]", acT2,
                        sizeof(acT2), NULL);

  /* TC-097-14: Post role cannot forge dao_settled */
  eRc = rw__call(pstCtx, &stDev, "dao_settled",
                 "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-13\","
                 "\"content\":\"forged decision\",\"quote\":\"自批\"}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_PERMISSION == eRc, "TC14 post role denied dao_settled");
  dao_json_free(pstOut);

  /* Record global S_global and revoked S_revoked */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"记录\",\"scope\":\"全局\","
                 "\"content\":\"global style preference\",\"quote\":\"全局偏好\"}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC14 record S_global ok");
  (void)snprintf(acSGlobal, sizeof(acSGlobal), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-13\","
                 "\"content\":\"temp approval to revoke\",\"quote\":\"临时准\"}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC14 record S_revoked ok");
  (void)snprintf(acSRevoked, sizeof(acSRevoked), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"action\":\"撤回\",\"settled\":\"%s\",\"note\":\"cancelled\"}",
                       acSRevoked);
  eRc = rw__call(pstCtx, &stUser, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC14 revoke S_revoked ok");
  dao_json_free(pstOut);

  /* Test 4 invalid escalation_ref cases */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-13\",\"subtask\":\"spec\",\"goal\":\"try global\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSGlobal);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_INVALID")),
           "TC14 rejects scope=全局 S_global");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-13\",\"subtask\":\"spec\",\"goal\":\"try revoked\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSRevoked);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_INVALID")),
           "TC14 rejects revoked S_revoked");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-13\",\"subtask\":\"spec\",\"goal\":\"try fake\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"S-FAKE-999\"}",
      acT2);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_INVALID")),
           "TC14 rejects forged S-FAKE-999");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-13\",\"subtask\":\"spec\",\"goal\":\"try stale\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSOld);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_STALE")),
           "TC14 rejects stale S_old predating R2");
  dao_json_free(pstOut);

  /* TC-097-13: Record valid post-R2 S_valid -> T3 allowed -> R3 fails -> T4 reusing S_valid blocked */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-13\","
                 "\"content\":\"User approved option A targeted round 3 fix\",\"quote\":\"按A修\"}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC13 record valid S_valid ok");
  (void)snprintf(acSValid, sizeof(acSValid), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-13\",\"subtask\":\"spec\",\"goal\":\"r3 authorized\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSValid);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_OK == eRc) && (0 == strcmp(rw__jstr(pstOut, "escalation_ref"), acSValid)),
           "TC13 T3 allowed with valid escalation_ref and echoed in output");
  (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);

  /* T3 finishes (inherits escalation_ref from start_task!) and fails R3 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/spec.md\"],\"quick\":true}",
                       acT3);
  eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC13 T3 finish inherits valid escalation_ref");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"verdict\":\"退回\",\"rating\":3,\"note\":\"r3 fail\"}",
                       acT3);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC13 R3 fail recorded");
  dao_json_free(pstOut);

  /* Reusing S_valid on T4 MUST fail with ESCALATION_REF_STALE (single-round auto re-arm!) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-13\",\"subtask\":\"spec\",\"goal\":\"r4 reuse stale\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT3, acSValid);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_STALE")),
           "TC13 T4 reusing S_valid after R3 fail blocked with ESCALATION_REF_STALE");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-097-15: 跨 worktree 路径匹配边界 (P3 >=3 段匹配 / 2 段不误撞 / Win \ 与 ./)
 * ========================================================================== */
static void test_tc15_path_matching_boundaries(void)
{
  dao_sb_st stRoot;
  dao_sb_st stBase;
  dao_sb_st stArgs;
  dao_sb_st stOuts;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-01");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-01");
  char acT1[64], acT2[64], acT3[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stBase);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOuts);
  rw__make_tmp_dir("tc15", &stRoot);
  rw__make_tmp_dir("tc15_fs", &stBase);
  rw__seed_repo(stRoot.pcData, 2u, 0.50);
  rw__write_file(stBase.pcData, "wt1/docs/ep/00.md", "v1\n");
  rw__write_file(stBase.pcData, "wt2/docs/ep/00.md", "v2\n");
  rw__write_file(stBase.pcData, "repo/pkgA/src/index.ts", "a\n");
  rw__write_file(stBase.pcData, "repo/pkgB/src/index.ts", "b\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* (1) /wt1/docs/ep/00.md fails 2 rounds -> /wt2/docs/ep/00.md (3 segs) matches & blocks */
  (void)dao_sb_appendf(&stOuts, "[\"%s/wt1/docs/ep/00.md\"]", stBase.pcData);
  rw__start_finish_fail(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-15a\",\"subtask\":\"p3\",\"goal\":\"round 1\",\"kind\":\"固定\","
      "\"stage\":\"S2\"}",
      stOuts.pcData, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-15a\",\"subtask\":\"p3\",\"goal\":\"round 2\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail(pstCtx, &stDev, &stQc, stArgs.pcData, stOuts.pcData, acT2, sizeof(acT2),
                        NULL);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-15a\",\"subtask\":\"p3\",\"goal\":\"cross wt 3-seg\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"design_artifacts\":[\"%s/wt2/docs/ep/00.md\"]}",
      stBase.pcData);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_BYPASS")),
           "TC15 P3 3-segment cross-worktree abs path matches and blocks");
  dao_json_free(pstOut);

  /* (3) Windows backslashes + leading ./ matches /wt1/docs/ep/00.md via P2 */
  eRc = rw__call(
      pstCtx, &stDev, "dao_start_task",
      "{\"episode\":\"ep-15a\",\"subtask\":\"p2\",\"goal\":\"win slash\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"design_artifacts\":[\".\\\\docs\\\\ep\\\\00.md\"]}",
      &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_BYPASS")),
           "TC15 Win backslash + ./ normalizes and matches via P2");
  dao_json_free(pstOut);

  /* (2) /repo/pkgA/src/index.ts fails 2 rounds -> /repo/pkgB/src/index.ts (2 segs) MUST NOT match */
  dao_sb_clear(&stOuts);
  (void)dao_sb_appendf(&stOuts, "[\"%s/repo/pkgA/src/index.ts\"]", stBase.pcData);
  rw__start_finish_fail(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-15b\",\"subtask\":\"p3\",\"goal\":\"round 1\",\"kind\":\"固定\","
      "\"stage\":\"S4\"}",
      stOuts.pcData, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-15b\",\"subtask\":\"p3\",\"goal\":\"round 2\",\"kind\":\"固定\","
      "\"stage\":\"S4\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail(pstCtx, &stDev, &stQc, stArgs.pcData, stOuts.pcData, acT2, sizeof(acT2),
                        NULL);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-15b\",\"subtask\":\"p3\",\"goal\":\"pkgB 2-seg\",\"kind\":\"固定\","
      "\"stage\":\"S4\",\"design_artifacts\":[\"%s/repo/pkgB/src/index.ts\"]}",
      stBase.pcData);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC15 P3 2-segment pkgA vs pkgB does NOT collide on start-task");
  (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDev, acT3);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"outputs\":[\"%s/repo/pkgB/src/index.ts\"],\"quick\":true}",
                       acT3, stBase.pcData);
  eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC15 P3 2-segment pkgA vs pkgB does NOT collide on finish");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stOuts);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stBase.pcData);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stBase);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-097-16: max_rework_rounds=0 关闭开关 + rework_overlap_threshold=0.80 自定义阈值
 * ========================================================================== */
static void test_tc16_config_switches(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-01");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-01");
  char acT1[64], acT2[64], acT3[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);

  /* (1) max_rework_rounds = 0 disables all 3 gates */
  rw__make_tmp_dir("tc16_zero", &stRoot);
  rw__seed_repo(stRoot.pcData, 0u, 0.50);
  rw__write_file(stRoot.pcData, "docs/f1.md", "1\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  rw__start_finish_fail(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-16z\",\"subtask\":\"off\",\"goal\":\"round 1\",\"kind\":\"固定\","
      "\"stage\":\"S2\"}",
      "[\"docs/f1.md\"]", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-16z\",\"subtask\":\"off\",\"goal\":\"round 2\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f1.md\"]", acT2,
                        sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-16z\",\"subtask\":\"off\",\"goal\":\"r3 allowed when 0\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  rw__start_finish_fail(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f1.md\"]", acT3,
                        sizeof(acT3), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-16z\",\"subtask\":\"off\",\"goal\":\"r4 allowed when 0\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT3);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC16 max_rework_rounds=0 allows 4th round after 3 fails");
  dao_json_free(pstOut);
  dao_ctx_free(pstCtx);
  (void)dm_fs_rm_rf(stRoot.pcData);

  /* (2) rework_overlap_threshold = 0.80: 1/2=0.50 allowed, 4/5=0.80 blocked */
  rw__make_tmp_dir("tc16_thr", &stRoot);
  rw__seed_repo(stRoot.pcData, 2u, 0.80);
  rw__write_file(stRoot.pcData, "docs/f1.md", "1\n");
  rw__write_file(stRoot.pcData, "docs/f2.md", "2\n");
  rw__write_file(stRoot.pcData, "docs/f3.md", "3\n");
  rw__write_file(stRoot.pcData, "docs/f4.md", "4\n");
  rw__write_file(stRoot.pcData, "docs/f5.md", "5\n");
  rw__write_file(stRoot.pcData, "docs/f6.md", "6\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  rw__start_finish_fail(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-16t\",\"subtask\":\"thr\",\"goal\":\"round 1\",\"kind\":\"固定\","
      "\"stage\":\"S2\"}",
      "[\"docs/f1.md\",\"docs/f2.md\",\"docs/f3.md\",\"docs/f4.md\",\"docs/f5.md\"]", acT1,
      sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-16t\",\"subtask\":\"thr\",\"goal\":\"round 2\",\"kind\":\"固定\","
      "\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail(
      pstCtx, &stDev, &stQc, stArgs.pcData,
      "[\"docs/f1.md\",\"docs/f2.md\",\"docs/f3.md\",\"docs/f4.md\",\"docs/f5.md\"]", acT2,
      sizeof(acT2), NULL);

  /* 1/2 = 0.50 < 0.80 -> allowed */
  eRc = rw__call(pstCtx, &stDev, "dao_start_task",
                 "{\"episode\":\"ep-16t\",\"subtask\":\"thr\",\"goal\":\"0.50 below 0.80\","
                 "\"kind\":\"固定\",\"stage\":\"S2\","
                 "\"design_artifacts\":[\"docs/f1.md\",\"docs/f6.md\"]}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC16 threshold=0.80 allows 1/2=0.50 overlap");
  (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"cleanup\"}", acT3);
  (void)rw__call(pstCtx, &stDev, "dao_abandon", stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);

  /* 4/5 = 0.80 >= 0.80 -> hard-blocked */
  eRc = rw__call(
      pstCtx, &stDev, "dao_start_task",
      "{\"episode\":\"ep-16t\",\"subtask\":\"thr\",\"goal\":\"0.80 hits 0.80\","
      "\"kind\":\"固定\",\"stage\":\"S2\","
      "\"design_artifacts\":[\"docs/f1.md\",\"docs/f2.md\",\"docs/f3.md\",\"docs/f4.md\","
      "\"docs/f6.md\"]}",
      &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_BYPASS")),
           "TC16 threshold=0.80 blocks 4/5=0.80 overlap");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * DAO-127 Helpers: Production [gate] (3/2/1/true/true) & leveled fail helper
 * ========================================================================== */
static void rw__seed_repo_dao127(dm_in const char *pcRoot)
{
  rw__seed_repo(pcRoot, 3u, 0.50);
  rw__write_file(pcRoot, "ti/config.toml",
                 "[gate]\n"
                 "max_rework_rounds = 3\n"
                 "p0_max_rework_rounds = 2\n"
                 "director_max_unlocks = 1\n"
                 "require_structured_problem_on_fail = true\n"
                 "block_p2_only_fail = true\n"
                 "rework_overlap_threshold = 0.50\n");
  return;
}

static void rw__start_finish_fail_lv(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstActor,
                                     dm_in const dao_actor_st *pstQc,
                                     dm_in const char *pcStartJson,
                                     dm_in const char *pcOutputsJson, dm_in const char *pcLevel,
                                     dm_out char *pcTaskIdOut, dm_in size_t uIdCap,
                                     dm_out dao_json_st **ppstRevOut)
{
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;
  dao_sb_st stArgs;
  dao_err_code_et eRc = DAO_ERR_OK;
  bool_t bHasRework = (NULL != strstr(pcStartJson, "\"rework_of\"")) ? DM_TRUE : DM_FALSE;

  eRc = rw__call(pstCtx, pstActor, "dao_start_task", pcStartJson, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "dao127 helper start_task ok");
  (void)snprintf(pcTaskIdOut, uIdCap, "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  if (DM_FALSE == bHasRework)
  {
    rw__select_chain(pstCtx, pstActor, pcTaskIdOut);
  }
  dao_sb_init(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":%s,\"quick\":true}", pcTaskIdOut,
                       pcOutputsJson);
  eRc = rw__call(pstCtx, pstActor, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "dao127 helper finish ok");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":2,\"note\":\"defect\","
      "\"problem\":{\"phenomenon\":\"defect item\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\","
      "\"level\":\"%s\",\"card\":\"shu-demo-1\"}}",
      pcTaskIdOut, pcLevel);
  eRc = rw__call(pstCtx, pstQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "dao127 helper leveled review fail ok");
  if (NULL != ppstRevOut)
  {
    *ppstRevOut = pstOut;
  }
  else
  {
    dao_json_free(pstOut);
  }
  dao_sb_free(&stArgs);
  return;
}

/* ==========================================================================
 * TC-127-01: Production [gate] (3/2/1/true/true) P1 R1/R2 advisory + R3 DIRECTOR_TRIAGE_REQUIRED
 * ========================================================================== */
static void test_tc127_01_r1_r2_advisory_r3_director_triage(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-127-1");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-127-1");
  char acT1[64], acT2[64], acT3[64];
  dao_json_st *pstRev = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc127_01", &stRoot);
  rw__seed_repo_dao127(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/f1.md", "v1\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* R1 P1 fail: no breaker, no advisory */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-1\",\"subtask\":\"s1\",\"goal\":\"round 1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f1.md\"]", "P1", acT1, sizeof(acT1), &pstRev);
  RW_CHECK((NULL == dao_json_obj_get(pstRev, "rework_circuit_breaker")) &&
               (NULL == dao_json_obj_get(pstRev, "rework_advisory")),
           "TC-127-01 R1 P1 fail emits neither breaker nor advisory");
  dao_json_free(pstRev);

  /* R2 P1 fail: no breaker, emits non-blocking rework_advisory */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-1\",\"subtask\":\"s1\",\"goal\":\"round 2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f1.md\"]", "P1", acT2,
                           sizeof(acT2), &pstRev);
  RW_CHECK(NULL == dao_json_obj_get(pstRev, "rework_circuit_breaker"),
           "TC-127-01 R2 P1 fail does not trip breaker when max_rework_rounds=3");
  {
    const dao_json_st *pstAdv = dao_json_obj_get(pstRev, "rework_advisory");
    const dao_json_st *pstRnd = (NULL != pstAdv) ? dao_json_obj_get(pstAdv, "rounds") : NULL;
    const dao_json_st *pstTri =
        (NULL != pstAdv) ? dao_json_obj_get(pstAdv, "director_triage_at") : NULL;
    RW_CHECK((NULL != pstAdv) && (NULL != pstRnd) && (2 == pstRnd->u.i64Val) && (NULL != pstTri) &&
                 (3 == pstTri->u.i64Val),
             "TC-127-01 R2 P1 fail emits rework_advisory(rounds=2, director_triage_at=3)");
  }
  dao_json_free(pstRev);

  /* R3 auto-allowed without escalation_ref -> R3 P1 fail emits DIRECTOR_TRIAGE_REQUIRED */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-1\",\"subtask\":\"s1\",\"goal\":\"round 3\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f1.md\"]", "P1", acT3,
                           sizeof(acT3), &pstRev);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstRev, "rework_circuit_breaker");
    RW_CHECK((NULL != pstBrk) &&
                 (0 == strcmp(rw__jstr(pstBrk, "action_required"), "DIRECTOR_TRIAGE_REQUIRED")),
             "TC-127-01 R3 P1 fail emits DIRECTOR_TRIAGE_REQUIRED");
  }
  dao_json_free(pstRev);

  /* Un-unlocked R4 hard-blocked with REWORK_LIMIT_REACHED */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-1\",\"subtask\":\"s1\",\"goal\":\"r4 blocked\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT3);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_REACHED")),
           "TC-127-01 un-unlocked R4 blocked with REWORK_LIMIT_REACHED");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-127-02: Director [director_r3_unlock] -> R4 fail BOSS_ESCALATION_REQUIRED + anti-forgery
 * ========================================================================== */
static void test_tc127_02_director_unlock_boss_escalation_antiforgery(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-127-2");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-127-2");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-127-2");
  dao_actor_st stUser = rw__actor(DAO_ROLE_USER, "boss-127-2");
  char acT1[64], acT2[64], acT3[64], acT4[64], acT5[64];
  char acSDir1[64], acSDir2[64], acSMix[64], acSPlaceholder[64], acSBossQ[64], acSUser[64];
  dao_json_st *pstRev = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  stUser.bVerified = DM_TRUE;
  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc127_02", &stRoot);
  rw__seed_repo_dao127(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/f2.md", "v1\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* R1 -> R2 -> R3 P1 fail */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-2\",\"subtask\":\"s1\",\"goal\":\"round 1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f2.md\"]", "P1", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-2\",\"subtask\":\"s1\",\"goal\":\"round 2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f2.md\"]", "P1", acT2,
                           sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-2\",\"subtask\":\"s1\",\"goal\":\"round 3\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f2.md\"]", "P1", acT3,
                           sizeof(acT3), NULL);

  /* Director [director_r3_unlock] unlocks R4 */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-2\","
                 "\"content\":\"[director_r3_unlock] targeted R4 fix\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe8\xa3\x81\xe5\x86\xb3\"}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-02 record S_dir1 ok");
  (void)snprintf(acSDir1, sizeof(acSDir1), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-2\",\"subtask\":\"s1\",\"goal\":\"round 4\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT3, acSDir1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f2.md\"]", "P1", acT4,
                           sizeof(acT4), &pstRev);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstRev, "rework_circuit_breaker");
    RW_CHECK((NULL != pstBrk) &&
                 (0 == strcmp(rw__jstr(pstBrk, "action_required"), "BOSS_ESCALATION_REQUIRED")),
             "TC-127-02 R4 P1 fail escalates to BOSS_ESCALATION_REQUIRED");
  }
  dao_json_free(pstRev);

  /* 2nd Director [director_r3_unlock] MUST be rejected (ESCALATION_REF_FORBIDDEN) */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-2\","
                 "\"content\":\"[director_r3_unlock] 2nd unlock attempt\",\"quote\":\"\xe5\x86\x8d\xe6\x94\xbe\xe4\xb8\x80\xe8\xbd\xae\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir2, sizeof(acSDir2), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-2\",\"subtask\":\"s1\",\"goal\":\"r5 dir2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT4, acSDir2);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_FORBIDDEN")),
           "TC-127-02 2nd [director_r3_unlock] rejected with ESCALATION_REF_FORBIDDEN");
  dao_json_free(pstOut);

  /* Mixed tag [director_r3_unlock]+[boss_escalation_approved] rejected */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-2\","
                 "\"content\":\"[director_r3_unlock] [boss_escalation_approved] mixed\",\"quote\":\"\xe8\x80\x81\xe6\x9d\xbf\xe5\x90\x8c\xe6\x84\x8f\xe7\xbb\xa7\xe7\xbb\xad\xe4\xbf\xae\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSMix, sizeof(acSMix), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-2\",\"subtask\":\"s1\",\"goal\":\"r5 mix\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT4, acSMix);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_FORBIDDEN")),
           "TC-127-02 mixed tag rejected with ESCALATION_REF_FORBIDDEN");
  dao_json_free(pstOut);

  /* Director [boss_escalation_approved] with placeholder quote "总监" rejected */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-2\","
                 "\"content\":\"[boss_escalation_approved] placeholder\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSPlaceholder, sizeof(acSPlaceholder), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-2\",\"subtask\":\"s1\",\"goal\":\"r5 ph\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT4, acSPlaceholder);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_FORBIDDEN")),
           "TC-127-02 placeholder quote rejected with ESCALATION_REF_FORBIDDEN");
  dao_json_free(pstOut);

  /* Director [boss_escalation_approved] with substantive quote >= 4 chars accepted */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-2\","
                 "\"content\":\"[boss_escalation_approved] approved round 5\",\"quote\":\"\xe8\x80\x81\xe6\x9d\xbf\xe6\x8b\x8d\xe6\x9d\xbf\xe6\x94\xbe\xe8\xa1\x8c\xe7\xac\xac\xe4\xba\x94\xe8\xbd\xae\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSBossQ, sizeof(acSBossQ), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-2\",\"subtask\":\"s1\",\"goal\":\"r5 bossq\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT4, acSBossQ);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f2.md\"]", "P1", acT5,
                           sizeof(acT5), NULL);

  /* USER direct settled unlocks R6 cleanly */
  eRc = rw__call(pstCtx, &stUser, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-2\","
                 "\"content\":\"user direct unlock round 6\",\"quote\":\"\xe7\x9b\xb4\xe6\x8e\xa5\xe6\x94\xbe\xe8\xa1\x8c\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSUser, sizeof(acSUser), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-2\",\"subtask\":\"s1\",\"goal\":\"r6 user\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT5, acSUser);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-02 USER role settled unlocks R6 cleanly");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-127-03: P0 dual-track 2-round BOSS_ESCALATION_REQUIRED + mixed chains
 * ========================================================================== */
static void test_tc127_03_p0_dual_track_and_mixed_chains(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-127-3");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-127-3");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-127-3");
  char acT1[64], acT2[64], acT3[64];
  char acSDir[64];
  dao_json_st *pstRev = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc127_03", &stRoot);
  rw__seed_repo_dao127(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/f3a.md", "a\n");
  rw__write_file(stRoot.pcData, "docs/f3b.md", "b\n");
  rw__write_file(stRoot.pcData, "docs/f3c.md", "c\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* (a) Pure P0: R1(P0) -> R2(P0) trips BOSS_ESCALATION_REQUIRED at R2, rejects [director_r3_unlock] */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-3a\",\"subtask\":\"p0\",\"goal\":\"r1 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f3a.md\"]", "P0", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-3a\",\"subtask\":\"p0\",\"goal\":\"r2 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f3a.md\"]", "P0", acT2,
                           sizeof(acT2), &pstRev);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstRev, "rework_circuit_breaker");
    RW_CHECK((NULL != pstBrk) &&
                 (0 == strcmp(rw__jstr(pstBrk, "action_required"), "BOSS_ESCALATION_REQUIRED")),
             "TC-127-03a P0 2-round fail immediately trips BOSS_ESCALATION_REQUIRED");
  }
  dao_json_free(pstRev);
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-3a\","
                 "\"content\":\"[director_r3_unlock] try p0\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe8\xa7\xa3\xe9\x94\x81\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir, sizeof(acSDir), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-3a\",\"subtask\":\"p0\",\"goal\":\"r3 p0 dir\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSDir);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_FORBIDDEN")),
           "TC-127-03a P0 2-round rejects [director_r3_unlock]");
  dao_json_free(pstOut);

  /* (b) Mixed R1=P0 -> R2=P1: no false Boss lock at R2, R3=P1 -> DIRECTOR_TRIAGE_REQUIRED */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-3b\",\"subtask\":\"m1\",\"goal\":\"r1 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f3b.md\"]", "P0", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-3b\",\"subtask\":\"m1\",\"goal\":\"r2 p1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f3b.md\"]", "P1", acT2,
                           sizeof(acT2), &pstRev);
  RW_CHECK((NULL == dao_json_obj_get(pstRev, "rework_circuit_breaker")) &&
               (NULL != dao_json_obj_get(pstRev, "rework_advisory")),
           "TC-127-03b R1=P0 -> R2=P1 does not false-lock Boss and emits advisory");
  dao_json_free(pstRev);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-3b\",\"subtask\":\"m1\",\"goal\":\"r3 p1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f3b.md\"]", "P1", acT3,
                           sizeof(acT3), &pstRev);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstRev, "rework_circuit_breaker");
    RW_CHECK((NULL != pstBrk) &&
                 (0 == strcmp(rw__jstr(pstBrk, "action_required"), "DIRECTOR_TRIAGE_REQUIRED")),
             "TC-127-03b R1=P0->R2=P1->R3=P1 routes to DIRECTOR_TRIAGE_REQUIRED");
  }
  dao_json_free(pstRev);

  /* (c) Mixed R1=P1 -> R2=P1 -> R3=P0 -> BOSS_ESCALATION_REQUIRED (rejects director unlock) */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-3c\",\"subtask\":\"m2\",\"goal\":\"r1 p1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f3c.md\"]", "P1", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-3c\",\"subtask\":\"m2\",\"goal\":\"r2 p1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f3c.md\"]", "P1", acT2,
                           sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-3c\",\"subtask\":\"m2\",\"goal\":\"r3 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f3c.md\"]", "P0", acT3,
                           sizeof(acT3), &pstRev);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstRev, "rework_circuit_breaker");
    RW_CHECK((NULL != pstBrk) &&
                 (0 == strcmp(rw__jstr(pstBrk, "action_required"), "BOSS_ESCALATION_REQUIRED")),
             "TC-127-03c R1=P1->R2=P1->R3=P0 escalates directly to BOSS_ESCALATION_REQUIRED");
  }
  dao_json_free(pstRev);
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-3c\","
                 "\"content\":\"[director_r3_unlock] try r3 p0\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe8\xa7\xa3\xe9\x94\x81\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir, sizeof(acSDir), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-3c\",\"subtask\":\"m2\",\"goal\":\"r4 dir\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT3, acSDir);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_FORBIDDEN")),
           "TC-127-03c R3=P0 rejects [director_r3_unlock]");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-127-04: finish-only escalation_ref cannot bypass director_max_unlocks=1
 * ========================================================================== */
static void test_tc127_04_finish_only_escalation_ref_bypass_blocked(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-127-4");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-127-4");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-127-4");
  char acT1[64], acT2[64], acT3[64], acT4[64], acT5[64];
  char acSDir1[64], acSDir2[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc127_04", &stRoot);
  rw__seed_repo_dao127(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/f4.md", "v1\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* R1, R2, R3 P1 fail with empty design_artifacts (implicit overlap via finish outputs) */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-4\",\"subtask\":\"s1\",\"goal\":\"round 1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f4.md\"]", "P1", acT1, sizeof(acT1), NULL);
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-4\",\"subtask\":\"s1\",\"goal\":\"round 2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f4.md\"]", "P1", acT2, sizeof(acT2), NULL);
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-4\",\"subtask\":\"s1\",\"goal\":\"round 3\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f4.md\"]", "P1", acT3, sizeof(acT3), NULL);

  /* Record 1st director unlock -> T4 starts clean (no design_artifacts) & finishes with escalation_ref */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-4\","
                 "\"content\":\"[director_r3_unlock] finish-only r4\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe6\x94\xbe\xe8\xa1\x8c\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir1, sizeof(acSDir1), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDev, "dao_start_task",
                 "{\"episode\":\"ep-127-4\",\"subtask\":\"s1\",\"goal\":\"r4 implicit\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-04 T4 start without design_artifacts ok");
  (void)snprintf(acT4, sizeof(acT4), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDev, acT4);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"outputs\":[\"docs/f4.md\"],\"quick\":true,\"escalation_ref\":\"%s\"}",
      acT4, acSDir1);
  eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-04 T4 finish-only with 1st director unlock ok");
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":2,\"note\":\"r4 fail\","
      "\"problem\":{\"phenomenon\":\"fail\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P1\",\"card\":\"shu-demo-1\"}}",
      acT4);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-04 R4 fail recorded");
  dao_json_free(pstOut);

  /* T5 starts with empty design_artifacts and tries finish-only with 2nd director unlock -> BLOCKED */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-4\","
                 "\"content\":\"[director_r3_unlock] finish-only r5 bypass\",\"quote\":\"\xe5\x86\x8d\xe6\x94\xbe\xe8\xa1\x8c\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir2, sizeof(acSDir2), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDev, "dao_start_task",
                 "{\"episode\":\"ep-127-4\",\"subtask\":\"s1\",\"goal\":\"r5 implicit\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-04 T5 start without design_artifacts ok");
  (void)snprintf(acT5, sizeof(acT5), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDev, acT5);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"outputs\":[\"docs/f4.md\"],\"quick\":true,\"escalation_ref\":\"%s\"}",
      acT5, acSDir2);
  eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_FORBIDDEN")),
           "TC-127-04 finish-only 2nd director unlock blocked with ESCALATION_REF_FORBIDDEN");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-127-05: tolerance_ref full-chain P0 scan + R2/R3 director vs R4 Boss gate
 * ========================================================================== */
static void test_tc127_05_tolerance_ref_p0_scan_and_r4_boss_gate(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-127-5");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-127-5");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-127-5");
  dao_actor_st stUser = rw__actor(DAO_ROLE_USER, "boss-127-5");
  char acT1[64], acT2[64], acT3[64], acT4[64];
  char acSTol[64], acSBossTol[64], acSUnlock[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  stUser.bVerified = DM_TRUE;
  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc127_05", &stRoot);
  rw__seed_repo_dao127(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/f5a.md", "a\n");
  rw__write_file(stRoot.pcData, "docs/f5b.md", "b\n");
  rw__write_file(stRoot.pcData, "docs/f5c.md", "c\n");
  rw__write_file(stRoot.pcData, "docs/f5d.md", "d\n");
  rw__write_file(stRoot.pcData, "docs/f5e.md", "e\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* (i-a) Cross-task rework_of P0-1: T1(P0) -> T2(rework_of=T1, P1) tolerance DENIED until clean pass */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-5a\",\"subtask\":\"s1\",\"goal\":\"r1 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f5a.md\"]", "P0", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-5a\",\"subtask\":\"s1\",\"goal\":\"r2 p1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f5a.md\"]", "P1", acT2,
                           sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-5a\","
      "\"content\":\"[tolerate_and_proceed] task=%s accept p1\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe5\xae\xb9\xe5\xbf\x8d\"}",
      acT2);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSTol, sizeof(acSTol), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"tolerate\","
      "\"tolerance_ref\":\"%s\"}",
      acT2, acSTol);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "P0_TOLERANCE_FORBIDDEN")),
           "TC-127-05(i-a) cross-task rework_of unreset P0 blocks tolerance (P0_TOLERANCE_FORBIDDEN)");
  dao_json_free(pstOut);

  /* Clean non-tolerated pass on T3 resets unreset P0 -> later T4(P1) can be tolerated */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-5a\",\"subtask\":\"s1\",\"goal\":\"r3 clean\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/f5a.md\"],\"quick\":true}",
                       acT3);
  (void)rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":5,\"note\":\"clean pass\"}",
      acT3);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-05(i-a) clean pass resets chain");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-5a\",\"subtask\":\"s1\",\"goal\":\"r4 new p1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT3);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f5a.md\"]", "P1", acT4,
                           sizeof(acT4), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-5a\","
      "\"content\":\"[tolerate_and_proceed] task=%s post-reset\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe5\xae\xb9\xe5\xbf\x8d\"}",
      acT4);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSTol, sizeof(acSTol), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"ok post-reset\","
      "\"tolerance_ref\":\"%s\"}",
      acT4, acSTol);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-05(i-a) tolerance allowed after clean pass reset P0");
  dao_json_free(pstOut);

  /* (i-b) Overlap (no rework_of) P0-1: T1(P0) + T2(overlap, P1) -> P0_TOLERANCE_FORBIDDEN */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-5b\",\"subtask\":\"ov\",\"goal\":\"r1 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f5b.md\"]", "P0", acT1, sizeof(acT1), NULL);
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-5b\",\"subtask\":\"ov\",\"goal\":\"r2 ov p1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f5b.md\"]", "P1", acT2, sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-5b\","
      "\"content\":\"[tolerate_and_proceed] task=%s ov\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe5\xae\xb9\xe5\xbf\x8d\"}",
      acT2);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSTol, sizeof(acSTol), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"tolerate ov\","
      "\"tolerance_ref\":\"%s\"}",
      acT2, acSTol);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "P0_TOLERANCE_FORBIDDEN")),
           "TC-127-05(i-b) overlap chain unreset P0 blocks tolerance");
  dao_json_free(pstOut);

  /* (ii) Same-task multi-review P0-1: T1 gets R-a(P0) then R-b(P1) -> P0_TOLERANCE_FORBIDDEN */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-5c\",\"subtask\":\"mr\",\"goal\":\"multi rev\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f5c.md\"]", "P0", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":2,\"note\":\"later p1\","
      "\"problem\":{\"phenomenon\":\"p1\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P1\",\"card\":\"shu-demo-1\"}}",
      acT1);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-05(ii) 2nd P1 review on same task ok");
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-5c\","
      "\"content\":\"[tolerate_and_proceed] task=%s multi\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe5\xae\xb9\xe5\xbf\x8d\"}",
      acT1);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSTol, sizeof(acSTol), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"try multi\","
      "\"tolerance_ref\":\"%s\"}",
      acT1, acSTol);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "P0_TOLERANCE_FORBIDDEN")),
           "TC-127-05(ii) same-task earlier P0 blocks tolerance even after later P1 review");
  dao_json_free(pstOut);

  /* (iii) R3 P1 Director [tolerate_and_proceed] accepted & unblocks downstream */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-5d\",\"subtask\":\"s1\",\"goal\":\"round 1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f5d.md\"]", "P1", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-5d\",\"subtask\":\"s1\",\"goal\":\"round 2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f5d.md\"]", "P1", acT2,
                           sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-5d\",\"subtask\":\"s1\",\"goal\":\"round 3\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f5d.md\"]", "P1", acT3,
                           sizeof(acT3), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-5d\","
      "\"content\":\"[tolerate_and_proceed] task=%s r3 p1 debt\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe5\xae\xb9\xe5\xbf\x8d\"}",
      acT3);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSTol, sizeof(acSTol), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"accept r3 debt\","
      "\"tolerance_ref\":\"%s\"}",
      acT3, acSTol);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_OK == eRc) && (0 == strcmp(rw__jstr(pstOut, "tolerance_ref"), acSTol)),
           "TC-127-05(iii) R3 P1 director [tolerate_and_proceed] accepted");
  dao_json_free(pstOut);
  /* Downstream task on same path now unblocked without escalation_ref */
  eRc = rw__call(pstCtx, &stDev, "dao_start_task",
                 "{\"episode\":\"ep-127-5d\",\"subtask\":\"s1\",\"goal\":\"post-tolerate\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/f5d.md\"]}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-05(iii) tolerated R3 unblocks downstream task");
  dao_json_free(pstOut);

  /* (iv) R4 P1 (BOSS_ESCALATION_REQUIRED): director-only [tolerate_and_proceed] DENIED; Boss [boss_tolerate_and_proceed] ACCEPTED */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-5e\",\"subtask\":\"s1\",\"goal\":\"round 1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f5e.md\"]", "P1", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-5e\",\"subtask\":\"s1\",\"goal\":\"round 2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f5e.md\"]", "P1", acT2,
                           sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-5e\",\"subtask\":\"s1\",\"goal\":\"round 3\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f5e.md\"]", "P1", acT3,
                           sizeof(acT3), NULL);
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-5e\","
                 "\"content\":\"[director_r3_unlock] r4\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe6\x94\xbe\xe8\xa1\x8c\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSUnlock, sizeof(acSUnlock), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-5e\",\"subtask\":\"s1\",\"goal\":\"round 4\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT3, acSUnlock);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f5e.md\"]", "P1", acT4,
                           sizeof(acT4), NULL);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-5e\","
      "\"content\":\"[tolerate_and_proceed] task=%s dir r4\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe5\xae\xb9\xe5\xbf\x8d\"}",
      acT4);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSTol, sizeof(acSTol), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"dir r4 tol\","
      "\"tolerance_ref\":\"%s\"}",
      acT4, acSTol);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) &&
               (NULL != strstr(stErr.acMessage, "BOSS_ESCALATION_REQUIRED")),
           "TC-127-05(iv) R4 P1 blocks director-only [tolerate_and_proceed] (BOSS_ESCALATION_REQUIRED)");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-5e\","
      "\"content\":\"[boss_tolerate_and_proceed] task=%s boss r4\",\"quote\":\"\xe8\x80\x81\xe6\x9d\xbf\xe6\x89\xb9\xe5\x87\x86\xe5\xae\xb9\xe5\xbf\x8d\"}",
      acT4);
  eRc = rw__call(pstCtx, &stUser, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSBossTol, sizeof(acSBossTol), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"boss r4 tol\","
      "\"tolerance_ref\":\"%s\"}",
      acT4, acSBossTol);
  eRc = rw__call(pstCtx, &stUser, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_OK == eRc) && (0 == strcmp(rw__jstr(pstOut, "tolerance_ref"), acSBossTol)),
           "TC-127-05(iv) R4 P1 accepts Boss [boss_tolerate_and_proceed]");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-127-06: tolerance_ref anti-forgery, A-5 USER/DIR self-tolerance, neutral score & 4 surfacing
 * ========================================================================== */
static void test_tc127_06_tolerance_antiforgery_a5_score_and_surfacing(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-127-6");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-127-6");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-127-6");
  dao_actor_st stUser = rw__actor(DAO_ROLE_USER, "boss-127-6");
  char acT1[64], acT2[64], acTDirOwn[64], acTUserOwn[64], acR1[64];
  char acSMix[64], acSMulti1[64], acSMulti2[64], acSGood[64], acSGood2[64], acSOwn[64];
  dao_json_st *pstRev = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  stUser.bVerified = DM_TRUE;
  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc127_06", &stRoot);
  rw__seed_repo_dao127(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/f6.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/f6b.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/f6dir.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/f6usr.md", "v1\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* T1 (dev) & T2 (dev) fail P1; also Director authors TDirOwn in same (ep,stage) to test A-5 L673 exempt */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-6\",\"subtask\":\"s1\",\"goal\":\"task 1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f6.md\"]", "P1", acT1, sizeof(acT1), &pstRev);
  (void)snprintf(acR1, sizeof(acR1), "%s", rw__jstr(pstRev, "review"));
  dao_json_free(pstRev);
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-6\",\"subtask\":\"s2\",\"goal\":\"task 2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f6b.md\"]", "P1", acT2, sizeof(acT2), NULL);

  /* Director authored another task in same (ep,stage) -> self-tolerance on OWN task MUST fail, on dev T1 MUST pass */
  rw__start_finish_fail_lv(
      pstCtx, &stDir, &stQc,
      "{\"episode\":\"ep-127-6\",\"subtask\":\"dir-own\",\"goal\":\"own task\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f6dir.md\"]", "P1", acTDirOwn, sizeof(acTDirOwn), NULL);
  rw__start_finish_fail_lv(
      pstCtx, &stUser, &stQc,
      "{\"episode\":\"ep-127-6\",\"subtask\":\"usr-own\",\"goal\":\"own task\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f6usr.md\"]", "P1", acTUserOwn, sizeof(acTUserOwn), NULL);

  /* (i) Mixed tag rejected */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-6\","
      "\"content\":\"[tolerate_and_proceed] [director_r3_unlock] task=%s\",\"quote\":\"\xe6\xb7\xb7\xe6\xa0\x87\xe7\xad\xbe\"}",
      acT1);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSMix, sizeof(acSMix), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"mixed tag\",\"tolerance_ref\":\"%s\"}",
      acT1, acSMix);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "TOLERANCE_REF_FORBIDDEN")),
           "TC-127-06(i) mixed tag rejected with TOLERANCE_REF_FORBIDDEN");
  dao_json_free(pstOut);

  /* (ii) 2 IDs in S-* content (target=T1,T2 AND task=T1 review=R1) rejected */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-6\","
      "\"content\":\"[tolerate_and_proceed] target=%s,%s\",\"quote\":\"\xe5\xa4\x9a\xe7\x9b\xae\xe6\xa0\x87\"}",
      acT1, acT2);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSMulti1, sizeof(acSMulti1), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"multi id 1\",\"tolerance_ref\":\"%s\"}",
      acT1, acSMulti1);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) &&
               (NULL != strstr(stErr.acMessage, "TOLERANCE_REF_AMBIGUOUS_TARGET")),
           "TC-127-06(ii-a) two task IDs rejected (TOLERANCE_REF_AMBIGUOUS_TARGET)");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-6\","
      "\"content\":\"[tolerate_and_proceed] task=%s review=%s\",\"quote\":\"\xe5\x8f\x8cID\"}",
      acT1, acR1);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSMulti2, sizeof(acSMulti2), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"multi id 2\",\"tolerance_ref\":\"%s\"}",
      acT1, acSMulti2);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) &&
               (NULL != strstr(stErr.acMessage, "TOLERANCE_REF_AMBIGUOUS_TARGET")),
           "TC-127-06(ii-b) task+review two IDs rejected (TOLERANCE_REF_AMBIGUOUS_TARGET)");
  dao_json_free(pstOut);

  /* (iv) A-5 self-tolerance forbidden for DIRECTOR AND verified USER on own task */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-6\","
      "\"content\":\"[tolerate_and_proceed] task=%s\",\"quote\":\"\xe8\x87\xaa\xe5\xae\xb9\xe5\xbf\x8d\"}",
      acTDirOwn);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSOwn, sizeof(acSOwn), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"dir own\",\"tolerance_ref\":\"%s\"}",
      acTDirOwn, acSOwn);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_PERMISSION == eRc, "TC-127-06(iv-a) DIRECTOR self-tolerance denied (A-5)");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-6\","
      "\"content\":\"[boss_tolerate_and_proceed] task=%s\",\"quote\":\"\xe8\x80\x81\xe6\x9d\xbf\xe8\x87\xaa\xe5\xae\xb9\xe5\xbf\x8d\"}",
      acTUserOwn);
  eRc = rw__call(pstCtx, &stUser, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSOwn, sizeof(acSOwn), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"usr own\",\"tolerance_ref\":\"%s\"}",
      acTUserOwn, acSOwn);
  eRc = rw__call(pstCtx, &stUser, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_PERMISSION == eRc, "TC-127-06(iv-b) USER self-tolerance denied (A-5)");
  dao_json_free(pstOut);

  /* Valid single-target S_good for T1: Director (who authored TDirOwn in same ep/stage) passes L673 exempt */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-6\","
      "\"content\":\"[tolerate_and_proceed] task=%s known p1 debt\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe6\x8e\x88\xe6\x9d\x83\"}",
      acT1);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSGood, sizeof(acSGood), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":5,\"note\":\"tolerate t1\",\"tolerance_ref\":\"%s\"}",
      acT1, acSGood);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc,
           "TC-127-06(iv-c) Director tolerating other dev task in same ep/stage allowed");
  dao_json_free(pstOut);

  /* (iii) Cross-task replay of S_good on T2 rejected */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"replay\",\"tolerance_ref\":\"%s\"}",
      acT2, acSGood);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) &&
               (NULL != strstr(stErr.acMessage, "TOLERANCE_REF_AMBIGUOUS_TARGET")),
           "TC-127-06(iii) cross-task replay of S_good rejected");
  dao_json_free(pstOut);

  /* (v) Score neutrality: dao-demo-1 has no clean pass, only tolerated pass -> NOT boosted > 75.0 */
  {
    dao_config_st stCfg;
    dao_lib_st stLib;
    dao_record_store_st stStore;
    dao_event_list_st stEvs;
    dao_load_report_st stLRep;
    dao_state_st stSt;
    dao_scores_st stSc;
    dao_sb_st stRecDir;
    const dao_card_score_st *pstDaoSc = NULL;
    dao_sb_init(&stRecDir);
    (void)dao_plat_path_join(&stRecDir, stRoot.pcData, "yong/demo/data/records");
    (void)dao_config_load(stRoot.pcData, "demo", &stCfg, &stErr);
    (void)dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr);
    (void)dao_records_store_init(stRecDir.pcData, "dev", &stStore);
    (void)dao_records_load(&stStore, &stEvs, &stLRep, &stErr);
    dao_state_fold(&stEvs, &stSt);
    (void)dao_score_compute(&stLib, &stSt, &stCfg, &stSc);
    pstDaoSc = dao_scores_find(&stSc, "dao-demo-1");
    RW_CHECK((NULL != pstDaoSc) && (pstDaoSc->dScore <= 75.0),
             "TC-127-06(v) tolerated pass gives 0 positive score boost (<= 75.0)");
    dao_scores_free(&stSc);
    dao_state_free(&stSt);
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stLRep);
    dao_records_store_free(&stStore);
    dao_lib_free(&stLib);
    dao_config_free(&stCfg);
    dao_sb_free(&stRecDir);
  }

  /* (vi) 4-tool surfacing: trace / status / status --brief / queue / report kind=总账 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acT1);
  eRc = rw__call(pstCtx, &stDir, "dao_trace", stArgs.pcData, &pstOut, &stErr);
  {
    const dao_json_st *pstTd = (NULL != pstOut) ? dao_json_obj_get(pstOut, "tolerated_debts") : NULL;
    RW_CHECK((DAO_ERR_OK == eRc) && (NULL != pstTd) && (DAO_JSON_ARR == pstTd->eType) &&
                 (1u == pstTd->u.stArr.uLen),
             "TC-127-06(vi) dao_trace surfaces 1 tolerated_debt");
  }
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDir, "dao_status", "{}", &pstOut, &stErr);
  {
    const dao_json_st *pstTd = (NULL != pstOut) ? dao_json_obj_get(pstOut, "tolerated_debts") : NULL;
    RW_CHECK((DAO_ERR_OK == eRc) && (NULL != pstTd) && (DAO_JSON_ARR == pstTd->eType) &&
                 (1u == pstTd->u.stArr.uLen),
             "TC-127-06(vi) dao_status surfaces 1 tolerated_debt");
  }
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDir, "dao_status", "{\"brief\":true}", &pstOut, &stErr);
  {
    const dao_json_st *pstAl = (NULL != pstOut) ? dao_json_obj_get(pstOut, "alerts") : NULL;
    const dao_json_st *pstCnt = (NULL != pstAl) ? dao_json_obj_get(pstAl, "tolerated_debts") : NULL;
    const dao_json_st *pstTd = (NULL != pstOut) ? dao_json_obj_get(pstOut, "tolerated_debts") : NULL;
    RW_CHECK((DAO_ERR_OK == eRc) && (NULL != pstCnt) && (1 == pstCnt->u.i64Val) &&
                 (NULL != pstTd) && (1u == pstTd->u.stArr.uLen),
             "TC-127-06(vi) dao_status(brief=true) alerts.tolerated_debts==1");
  }
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDir, "dao_queue", "{}", &pstOut, &stErr);
  {
    const dao_json_st *pstCnt =
        (NULL != pstOut) ? dao_json_obj_get(pstOut, "tolerated_debts_count") : NULL;
    const dao_json_st *pstTop =
        (NULL != pstOut) ? dao_json_obj_get(pstOut, "tolerated_debts_top") : NULL;
    RW_CHECK((DAO_ERR_OK == eRc) && (NULL != pstCnt) && (1 == pstCnt->u.i64Val) &&
                 (NULL != pstTop) && (DAO_JSON_ARR == pstTop->eType) &&
                 (1u == pstTop->u.stArr.uLen),
             "TC-127-06(vi) dao_queue surfaces tolerated_debts_count=1 & top");
  }
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDir, "dao_report",
                 "{\"kind\":\"\xe6\x80\xbb\xe8\xb4\xa6\",\"episode\":\"ep-127-6\"}", &pstOut,
                 &stErr);
  {
    const dao_json_st *pstCnt =
        (NULL != pstOut) ? dao_json_obj_get(pstOut, "tolerated_debts_count") : NULL;
    const dao_json_st *pstTd =
        (NULL != pstOut) ? dao_json_obj_get(pstOut, "tolerated_debts") : NULL;
    RW_CHECK((DAO_ERR_OK == eRc) && (NULL != pstCnt) && (1 == pstCnt->u.i64Val) &&
                 (NULL != pstTd) && (DAO_JSON_ARR == pstTd->eType) && (1u == pstTd->u.stArr.uLen),
             "TC-127-06(vi) dao_report(总账) surfaces tolerated_debts=1");
  }
  dao_json_free(pstOut);

  /* Clearance A: subsequent clean non-tolerated pass on T1 clears tolerated_debts to 0 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":5,\"note\":\"real fix pass\"}",
      acT1);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-06(vi) clean pass on T1 ok");
  dao_json_free(pstOut);
  eRc = rw__call(pstCtx, &stDir, "dao_queue", "{}", &pstOut, &stErr);
  {
    const dao_json_st *pstCnt =
        (NULL != pstOut) ? dao_json_obj_get(pstOut, "tolerated_debts_count") : NULL;
    RW_CHECK((DAO_ERR_OK == eRc) && (NULL != pstCnt) && (0 == pstCnt->u.i64Val),
             "TC-127-06(vi) clean non-tolerated pass clears tolerated_debts to 0");
  }
  dao_json_free(pstOut);

  /* Clearance B: tolerate T2 then revoke S_good2 -> clears tolerated_debts to 0 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-6\","
      "\"content\":\"[tolerate_and_proceed] task=%s debt2\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe5\xae\xb9\xe5\xbf\x8d\"}",
      acT2);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSGood2, sizeof(acSGood2), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"tolerate 2\",\"tolerance_ref\":\"%s\"}",
      acT2, acSGood2);
  (void)rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"action\":\"\xe6\x92\xa4\xe5\x9b\x9e\",\"settled\":\"%s\",\"note\":\"settled\"}",
      acSGood2);
  (void)rw__call(pstCtx, &stUser, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  eRc = rw__call(pstCtx, &stDir, "dao_queue", "{}", &pstOut, &stErr);
  {
    const dao_json_st *pstCnt =
        (NULL != pstOut) ? dao_json_obj_get(pstOut, "tolerated_debts_count") : NULL;
    RW_CHECK((DAO_ERR_OK == eRc) && (NULL != pstCnt) && (0 == pstCnt->u.i64Val),
             "TC-127-06(vi) revoking S_tol clears tolerated_debts to 0");
  }
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-127-07: A-10 answers-only SEVERE blocked on single & array, normal & tolerance_ref
 * ========================================================================== */
static void test_tc127_07_a10_answers_only_severe_all_paths(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-127-7");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-127-7");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-127-7");
  char acT1[64], acSTol[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc127_07", &stRoot);
  rw__seed_repo_dao127(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/f7.md", "v1\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-7\",\"subtask\":\"a10\",\"goal\":\"goal 1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f7.md\"]", "P1", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-7\","
      "\"content\":\"[tolerate_and_proceed] task=%s a10\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe5\xae\xb9\xe5\xbf\x8d\"}",
      acT1);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSTol, sizeof(acSTol), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  /* 1. Single problem + normal pass */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"normal single\","
      "\"problem\":{\"phenomenon\":\"crash\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\","
      "\"answers\":{\"visible\":\"\xe9\x98\xbb\xe6\x96\xad\",\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\",\"bottom_line\":\"\xe6\x97\xa0\"}}}",
      acT1);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_GATE == eRc, "TC-127-07(1) normal pass + single answers-SEVERE blocked (A-10)");
  dao_json_free(pstOut);

  /* 2. Array problems[] + normal pass */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"normal arr\","
      "\"problems\":[{\"phenomenon\":\"crash\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\","
      "\"answers\":{\"visible\":\"\xe9\x98\xbb\xe6\x96\xad\",\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\",\"bottom_line\":\"\xe6\x97\xa0\"}}]}",
      acT1);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_GATE == eRc, "TC-127-07(2) normal pass + array answers-SEVERE blocked (A-10)");
  dao_json_free(pstOut);

  /* 3. Single problem + tolerance_ref */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"tol single\","
      "\"tolerance_ref\":\"%s\","
      "\"problem\":{\"phenomenon\":\"crash\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\","
      "\"answers\":{\"visible\":\"\xe9\x98\xbb\xe6\x96\xad\",\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\",\"bottom_line\":\"\xe6\x97\xa0\"}}}",
      acT1, acSTol);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_GATE == eRc, "TC-127-07(3) tolerance_ref + single answers-SEVERE blocked (A-10)");
  dao_json_free(pstOut);

  /* 4. Array problems[] + tolerance_ref */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":4,\"note\":\"tol arr\","
      "\"tolerance_ref\":\"%s\","
      "\"problems\":[{\"phenomenon\":\"crash\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\","
      "\"answers\":{\"visible\":\"\xe9\x98\xbb\xe6\x96\xad\",\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\",\"bottom_line\":\"\xe6\x97\xa0\"}}]}",
      acT1, acSTol);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_GATE == eRc, "TC-127-07(4) tolerance_ref + array answers-SEVERE blocked (A-10)");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-127-08: SSOT dao_problem_effective_level + LEVEL_DOWNGRADE_CONFLICT + legacy bare JSONL
 * ========================================================================== */
static void test_tc127_08_ssot_level_downgrade_conflict_and_legacy_jsonl(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-127-8");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-127-8");
  char acT1[64], acT2[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;
  bool_t bExp = DM_FALSE;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc127_08", &stRoot);
  rw__seed_repo_dao127(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/f8a.md", "a\n");
  rw__write_file(stRoot.pcData, "docs/f8b.md", "b\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* Direct SSOT unit checks: level="P2" -> SMALL(explicit), bare -> MEDIUM(legacy fallback) */
  {
    dao_config_st stCfg;
    dao_problem_report_st stRep;
    (void)dao_config_load(stRoot.pcData, "demo", &stCfg, &stErr);
    memset(&stRep, 0, sizeof(stRep));
    stRep.pcLevel = "P2";
    RW_CHECK((DAO_PROB_SMALL == dao_problem_effective_level(&stRep, DM_FALSE, &stCfg, &bExp)) &&
                 (DM_TRUE == bExp),
             "TC-127-08 SSOT level='P2' without answers -> DAO_PROB_SMALL (explicit=true)");

    memset(&stRep, 0, sizeof(stRep));
    RW_CHECK((DAO_PROB_MEDIUM == dao_problem_effective_level(&stRep, DM_FALSE, &stCfg, &bExp)) &&
                 (DM_FALSE == bExp),
             "TC-127-08 SSOT bare legacy report -> DAO_PROB_MEDIUM (explicit=false)");
    dao_config_free(&stCfg);
  }

  /* answers=SEVERE + level="P1" -> LEVEL_DOWNGRADE_CONFLICT */
  eRc = rw__call(
      pstCtx, &stDev, "dao_start_task",
      "{\"episode\":\"ep-127-8\",\"subtask\":\"s1\",\"goal\":\"goal 1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      &pstOut, &stErr);
  (void)snprintf(acT1, sizeof(acT1), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDev, acT1);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/f8a.md\"],\"quick\":true}",
                       acT1);
  (void)rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":2,\"note\":\"conflict\","
      "\"problem\":{\"phenomenon\":\"bad\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\","
      "\"level\":\"P1\",\"answers\":{\"visible\":\"\xe9\x98\xbb\xe6\x96\xad\",\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\",\"bottom_line\":\"\xe6\x97\xa0\"}}}",
      acT1);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) &&
               (NULL != strstr(stErr.acMessage, "LEVEL_DOWNGRADE_CONFLICT")),
           "TC-127-08 answers=SEVERE + level=P1 blocked with LEVEL_DOWNGRADE_CONFLICT");
  dao_json_free(pstOut);

  /* Compare P2 (SMALL weight 0.5) vs P1 (MEDIUM weight 1.0) in dao_prob_compute & dao_score_compute
   * via a single failed review carrying problems=[P2(shu-demo-1), P1(qi-demo-1)] (allowed under block_p2_only_fail=true) */
  eRc = rw__call(
      pstCtx, &stDev, "dao_start_task",
      "{\"episode\":\"ep-127-8\",\"subtask\":\"s2\",\"goal\":\"goal 2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      &pstOut, &stErr);
  (void)snprintf(acT2, sizeof(acT2), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDev, acT2);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/f8b.md\"],\"quick\":true}",
                       acT2);
  (void)rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":2,\"note\":\"mixed p2 and p1\","
      "\"problems\":["
      "{\"phenomenon\":\"nit-p2\",\"reason\":\"\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86\",\"level\":\"P2\",\"card\":\"shu-demo-1\"},"
      "{\"phenomenon\":\"bug-p1\",\"reason\":\"\xe5\x8d\xa1\xe5\x86\x99\xe9\x94\x99\xe4\xba\x86\",\"level\":\"P1\",\"card\":\"qi-demo-1\"}"
      "]}",
      acT2);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-08 fail with problems=[P2(shu-demo-1),P1(qi-demo-1)] ok");
  dao_json_free(pstOut);

  {
    dao_config_st stCfg;
    dao_lib_st stLib;
    dao_record_store_st stStore;
    dao_event_list_st stEvs;
    dao_load_report_st stLRep;
    dao_state_st stSt;
    dao_problem_list_st stProbs;
    dao_scores_st stSc;
    dao_sb_st stRecDir;
    const dao_card_score_st *pstShuSc = NULL;
    const dao_card_score_st *pstQiSc = NULL;
    size_t uI = 0u;
    bool_t bSawSmallShu = DM_FALSE;
    bool_t bSawMedQi = DM_FALSE;
    dao_sb_init(&stRecDir);
    (void)dao_plat_path_join(&stRecDir, stRoot.pcData, "yong/demo/data/records");
    (void)dao_config_load(stRoot.pcData, "demo", &stCfg, &stErr);
    (void)dao_lib_load(stRoot.pcData, "demo", &stLib, &stErr);
    (void)dao_records_store_init(stRecDir.pcData, "dev", &stStore);
    (void)dao_records_load(&stStore, &stEvs, &stLRep, &stErr);
    dao_state_fold(&stEvs, &stSt);
    dao_prob_compute(&stLib, &stSt, &stCfg, &stProbs);
    for (uI = 0u; uI < stProbs.uLen; uI++)
    {
      if ((NULL != stProbs.pstItems[uI].pcCard) &&
          (0 == strcmp(stProbs.pstItems[uI].pcCard, "shu-demo-1")) &&
          (DAO_PROB_SMALL == stProbs.pstItems[uI].eLevel))
      {
        bSawSmallShu = DM_TRUE;
      }
      if ((NULL != stProbs.pstItems[uI].pcCard) &&
          (0 == strcmp(stProbs.pstItems[uI].pcCard, "qi-demo-1")) &&
          (DAO_PROB_MEDIUM == stProbs.pstItems[uI].eLevel))
      {
        bSawMedQi = DM_TRUE;
      }
    }
    RW_CHECK(DM_TRUE == bSawSmallShu,
             "TC-127-08 dao_prob_compute evaluates level='P2' without answers as SMALL");
    RW_CHECK(DM_TRUE == bSawMedQi,
             "TC-127-08 dao_prob_compute evaluates level='P1' without answers as MEDIUM");
    (void)dao_score_compute(&stLib, &stSt, &stCfg, &stSc);
    pstShuSc = dao_scores_find(&stSc, "shu-demo-1");
    pstQiSc = dao_scores_find(&stSc, "qi-demo-1");
    RW_CHECK((NULL != pstShuSc) && (NULL != pstQiSc) && (pstShuSc->dScore > pstQiSc->dScore),
             "TC-127-08 dao_score_compute penalizes level='P2' (SMALL 0.5) less than 'P1' (MEDIUM 1.0)");
    dao_scores_free(&stSc);
    dao_prob_list_free(&stProbs);
    dao_state_free(&stSt);
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stLRep);
    dao_records_store_free(&stStore);
    dao_lib_free(&stLib);
    dao_config_free(&stCfg);
    dao_sb_free(&stRecDir);
  }

  /* Legacy bare JSONL compatibility: fold reviewed fail with no level/answers/severe -> MEDIUM */
  {
    dao_sb_st stLegRoot;
    dao_sb_st stLegRecDir;
    dao_config_st stLegCfg;
    dao_record_store_st stLegStore;
    dao_event_list_st stLegEvs;
    dao_load_report_st stLegRep;
    dao_state_st stLegSt;
    dao_sb_init(&stLegRoot);
    dao_sb_init(&stLegRecDir);
    rw__make_tmp_dir("tc127_08_leg", &stLegRoot);
    rw__seed_repo_dao127(stLegRoot.pcData);
    rw__write_file(
        stLegRoot.pcData, "yong/demo/data/records/legacy_dev.jsonl",
        "{\"id\":\"leg-1\",\"ts\":1700000001000,\"device\":\"leg\",\"actor\":{\"role\":\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"dev-leg\",\"platform\":\"cli\"},\"kind\":\"task_started\",\"task\":\"T-LEG-1\",\"data\":{\"episode\":\"ep-leg\",\"subtask\":\"s1\",\"goal\":\"goal 1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}}\n"
        "{\"id\":\"leg-2\",\"ts\":1700000002000,\"device\":\"leg\",\"actor\":{\"role\":\"\xe8\xb4\xa8\xe6\xa3\x80\",\"name\":\"qc-leg\",\"platform\":\"cli\"},\"kind\":\"reviewed\",\"task\":\"T-LEG-1\",\"data\":{\"review\":\"R-LEG-1\",\"pass\":false,\"rating\":2,\"note\":\"old bare fail\",\"problem\":{\"phenomenon\":\"old\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"card\":\"shu-demo-1\"}}}\n");
    (void)dao_plat_path_join(&stLegRecDir, stLegRoot.pcData, "yong/demo/data/records");
    (void)dao_config_load(stLegRoot.pcData, "demo", &stLegCfg, &stErr);
    (void)dao_records_store_init(stLegRecDir.pcData, "leg", &stLegStore);
    eRc = dao_records_load(&stLegStore, &stLegEvs, &stLegRep, &stErr);
    dao_state_fold(&stLegEvs, &stLegSt);
    RW_CHECK((DAO_ERR_OK == eRc) && (1u == stLegSt.uReviewsLen),
             "TC-127-08 legacy bare JSONL folds cleanly");
    if (1u == stLegSt.uReviewsLen)
    {
      dao_prob_level_et eLv = dao_problem_effective_level(
          &stLegSt.pstReviews[0].stProblem, stLegSt.pstReviews[0].bSevere, &stLegCfg, &bExp);
      RW_CHECK((DAO_PROB_MEDIUM == eLv) && (DM_FALSE == bExp),
               "TC-127-08 legacy bare fail evaluates to MEDIUM (explicit=false)");
    }
    dao_state_free(&stLegSt);
    dao_event_list_free(&stLegEvs);
    dao_load_report_free(&stLegRep);
    dao_records_store_free(&stLegStore);
    dao_config_free(&stLegCfg);
    (void)dm_fs_rm_rf(stLegRoot.pcData);
    dao_sb_free(&stLegRecDir);
    dao_sb_free(&stLegRoot);
  }

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-127-09: Multi-review causal chronology, freshness & full-chain reset (R1-1)
 * ========================================================================== */
static void test_tc127_09_multireview_chronology_freshness_and_reset(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-127-9");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-127-9");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-127-9");
  char acT1[64], acT2[64], acT3[64];
  char acSDir[64], acSEarlyBoss[64], acSFreshBoss[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc127_09", &stRoot);
  rw__seed_repo_dao127(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/f9a.md", "a\n");
  rw__write_file(stRoot.pcData, "docs/f9b.md", "b\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* (a) T1(P0) -> T2(rework_of=T1, P0) -> T1(additional P1) preserves 2 P0 rounds + freshness */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-9a\",\"subtask\":\"s1\",\"goal\":\"r1 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f9a.md\"]", "P0", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-9a\",\"subtask\":\"s1\",\"goal\":\"r2 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f9a.md\"]", "P0", acT2,
                           sizeof(acT2), NULL);

  /* Record an early Boss settled BEFORE T1 gets its late extra P1 review */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-9a\","
                 "\"content\":\"[boss_escalation_approved] early\",\"quote\":\"\xe8\x80\x81\xe6\x9d\xbf\xe5\x90\x8c\xe6\x84\x8f\xe6\x94\xbe\xe8\xa1\x8c\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSEarlyBoss, sizeof(acSEarlyBoss), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  /* Late additional P1 review on T1 (newer seq than T2's P0 review) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":2,\"note\":\"late p1 on t1\","
      "\"problem\":{\"phenomenon\":\"late p1\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P1\",\"card\":\"shu-demo-1\"}}",
      acT1);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-09a late extra P1 review on T1 recorded");
  dao_json_free(pstOut);

  /* T3(rework_of=T2) without ref must STILL require BOSS_ESCALATION_REQUIRED (2 P0 rounds kept) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-9a\",\"subtask\":\"s1\",\"goal\":\"r3 bare\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) &&
               (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_REACHED")) &&
               (NULL != strstr(stErr.acMessage, "BOSS_ESCALATION_REQUIRED")),
           "TC-127-09a late P1 on T1 does NOT merge T1+T2 P0 rounds (BOSS_ESCALATION_REQUIRED)");
  dao_json_free(pstOut);

  /* Director-only unlock must still be rejected */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-9a\","
                 "\"content\":\"[director_r3_unlock] try\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe8\xa7\xa3\xe9\x94\x81\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir, sizeof(acSDir), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-9a\",\"subtask\":\"s1\",\"goal\":\"r3 dir\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSDir);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_FORBIDDEN")),
           "TC-127-09a [director_r3_unlock] still rejected after late P1 on T1");
  dao_json_free(pstOut);

  /* Early Boss settled predating T1's late P1 review must fail freshness (ESCALATION_REF_STALE) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-9a\",\"subtask\":\"s1\",\"goal\":\"r3 stale\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSEarlyBoss);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_STALE")),
           "TC-127-09a Boss settled predating late T1 review rejected with ESCALATION_REF_STALE");
  dao_json_free(pstOut);

  /* Fresh Boss settled after late P1 review succeeds */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-9a\","
                 "\"content\":\"[boss_escalation_approved] fresh\",\"quote\":\"\xe8\x80\x81\xe6\x9d\xbf\xe6\x8b\x8d\xe6\x9d\xbf\xe6\x94\xbe\xe8\xa1\x8c\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSFreshBoss, sizeof(acSFreshBoss), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-9a\",\"subtask\":\"s1\",\"goal\":\"r3 fresh\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSFreshBoss);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-09a fresh Boss settled unlocks R3 cleanly");
  dao_json_free(pstOut);

  /* (b) T1(P0) -> T2(rework_of=T1, clean pass) -> T2(new P0): T1 NOT revived on review or next start */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-9b\",\"subtask\":\"s2\",\"goal\":\"r1 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f9b.md\"]", "P0", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-9b\",\"subtask\":\"s2\",\"goal\":\"r2 pass then p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acT2, sizeof(acT2), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/f9b.md\"],\"quick\":true}",
                       acT2);
  (void)rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs, "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"rating\":5,\"note\":\"clean pass\"}",
      acT2);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-09b T2 clean pass recorded");
  dao_json_free(pstOut);

  /* Now T2 receives a new P0 failure after its clean pass -> must count as 1st new P0 (no breaker) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":1,\"note\":\"new p0 after pass\","
      "\"problem\":{\"phenomenon\":\"new p0\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P0\",\"card\":\"shu-demo-1\"}}",
      acT2);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_OK == eRc) && (NULL == dao_json_obj_get(pstOut, "rework_circuit_breaker")),
           "TC-127-09b T2 new P0 after T2 clean pass does NOT revive T1 (no breaker)");
  dao_json_free(pstOut);

  /* Next rework T3(rework_of=T2) without escalation_ref must succeed (1/2 P0 rounds) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-9b\",\"subtask\":\"s2\",\"goal\":\"r3 after reset\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f9b.md\"]", "P0", acT3,
                           sizeof(acT3), &pstOut);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstOut, "rework_circuit_breaker");
    RW_CHECK((NULL != pstBrk) &&
                 (0 == strcmp(rw__jstr(pstBrk, "action_required"), "BOSS_ESCALATION_REQUIRED")),
             "TC-127-09b T3 start allowed after reset; 2nd post-reset P0 trips BOSS_ESCALATION_REQUIRED");
  }
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-127-10: Action-derived message + runnable hint across all 3 entries (R1-2)
 * ========================================================================== */
static void test_tc127_10_action_derived_recovery_all_3_entries(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-127-10");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-127-10");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-127-10");
  char acT1[64], acT2[64], acT3[64], acT4[64];
  char acSDir[64], acSBoss[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc127_10", &stRoot);
  rw__seed_repo_dao127(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/f10a.md", "a\n");
  rw__write_file(stRoot.pcData, "docs/f10b.md", "b\n");
  rw__write_file(stRoot.pcData, "docs/f10c.md", "c\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* (a) Explicit start-task at R3 P1 -> DIRECTOR_TRIAGE_REQUIRED + runnable [director_r3_unlock] hint */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-10a\",\"subtask\":\"s1\",\"goal\":\"round 1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f10a.md\"]", "P1", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-10a\",\"subtask\":\"s1\",\"goal\":\"round 2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f10a.md\"]", "P1", acT2,
                           sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-10a\",\"subtask\":\"s1\",\"goal\":\"round 3\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f10a.md\"]", "P1", acT3,
                           sizeof(acT3), NULL);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-10a\",\"subtask\":\"s1\",\"goal\":\"r4 bare\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT3);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) &&
               (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_REACHED")) &&
               (NULL != strstr(stErr.acMessage, "DIRECTOR_TRIAGE_REQUIRED")) &&
               (NULL == strstr(stErr.acMessage, "A/B/C")) &&
               (NULL != strstr(stErr.acHint, "[director_r3_unlock]")) &&
               (NULL != strstr(stErr.acHint, "start-task")),
           "TC-127-10a explicit start R3 P1 message+hint match DIRECTOR_TRIAGE_REQUIRED");
  dao_json_free(pstOut);

  /* Retry explicit start following hint literally -> succeeds */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-10a\","
                 "\"content\":\"[director_r3_unlock] retry explicit\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe6\x94\xbe\xe8\xa1\x8c\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir, sizeof(acSDir), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-10a\",\"subtask\":\"s1\",\"goal\":\"r4 ok\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT3, acSDir);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/f10a.md\"]", "P1", acT4,
                           sizeof(acT4), NULL);

  /* At R4 P1 fail -> explicit start R5 without ref directs BOSS_ESCALATION_REQUIRED + [boss_escalation_approved] */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-10a\",\"subtask\":\"s1\",\"goal\":\"r5 bare\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT4);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) &&
               (NULL != strstr(stErr.acMessage, "BOSS_ESCALATION_REQUIRED")) &&
               (NULL != strstr(stErr.acHint, "[boss_escalation_approved]")),
           "TC-127-10a explicit start R5 directs BOSS_ESCALATION_REQUIRED + [boss_escalation_approved]");
  dao_json_free(pstOut);
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-10a\","
                 "\"content\":\"[boss_escalation_approved] r5\",\"quote\":\"\xe8\x80\x81\xe6\x9d\xbf\xe6\x8b\x8d\xe6\x9d\xbf\xe6\x94\xbe\xe8\xa1\x8c\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSBoss, sizeof(acSBoss), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-10a\",\"subtask\":\"s1\",\"goal\":\"r5 ok\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT4, acSBoss);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-10a R5 retry with [boss_escalation_approved] succeeds");
  dao_json_free(pstOut);

  /* (b) Implicit start-task (design_artifacts overlap) at R3 P1 */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-10b\",\"subtask\":\"s1\",\"goal\":\"round 1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/f10b.md\"]}",
      "[\"docs/f10b.md\"]", "P1", acT1, sizeof(acT1), NULL);
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-10b\",\"subtask\":\"s1\",\"goal\":\"round 2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/f10b.md\"]}",
      "[\"docs/f10b.md\"]", "P1", acT2, sizeof(acT2), NULL);
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-10b\",\"subtask\":\"s1\",\"goal\":\"round 3\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/f10b.md\"]}",
      "[\"docs/f10b.md\"]", "P1", acT3, sizeof(acT3), NULL);

  eRc = rw__call(pstCtx, &stDev, "dao_start_task",
                 "{\"episode\":\"ep-127-10b\",\"subtask\":\"s1\",\"goal\":\"r4 imp bare\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/f10b.md\"]}",
                 &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) &&
               (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_BYPASS")) &&
               (NULL != strstr(stErr.acMessage, "DIRECTOR_TRIAGE_REQUIRED")) &&
               (NULL == strstr(stErr.acMessage, "A/B/C")) &&
               (NULL != strstr(stErr.acHint, "[director_r3_unlock]")) &&
               (NULL != strstr(stErr.acHint, "start-task")),
           "TC-127-10b implicit start R3 P1 message+hint match DIRECTOR_TRIAGE_REQUIRED");
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-10b\","
                 "\"content\":\"[director_r3_unlock] retry implicit\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe6\x94\xbe\xe8\xa1\x8c\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir, sizeof(acSDir), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-127-10b\",\"subtask\":\"s1\",\"goal\":\"r4 imp ok\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/f10b.md\"],\"escalation_ref\":\"%s\"}",
      acSDir);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-10b implicit start retry with [director_r3_unlock] succeeds");
  dao_json_free(pstOut);

  /* (c) finish (outputs overlap) at R3 P1 */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-10c\",\"subtask\":\"s1\",\"goal\":\"round 1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f10c.md\"]", "P1", acT1, sizeof(acT1), NULL);
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-10c\",\"subtask\":\"s1\",\"goal\":\"round 2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f10c.md\"]", "P1", acT2, sizeof(acT2), NULL);
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-127-10c\",\"subtask\":\"s1\",\"goal\":\"round 3\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/f10c.md\"]", "P1", acT3, sizeof(acT3), NULL);

  eRc = rw__call(pstCtx, &stDev, "dao_start_task",
                 "{\"episode\":\"ep-127-10c\",\"subtask\":\"s1\",\"goal\":\"r4 fin\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
                 &pstOut, &stErr);
  (void)snprintf(acT4, sizeof(acT4), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDev, acT4);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/f10c.md\"],\"quick\":true}",
                       acT4);
  eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) &&
               (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_BYPASS")) &&
               (NULL != strstr(stErr.acMessage, "DIRECTOR_TRIAGE_REQUIRED")) &&
               (NULL == strstr(stErr.acMessage, "A/B/C")) &&
               (NULL != strstr(stErr.acHint, "[director_r3_unlock]")) &&
               (NULL != strstr(stErr.acHint, "finish")),
           "TC-127-10c finish R3 P1 message+hint match DIRECTOR_TRIAGE_REQUIRED");
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-127-10c\","
                 "\"content\":\"[director_r3_unlock] retry finish\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe6\x94\xbe\xe8\xa1\x8c\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir, sizeof(acSDir), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"outputs\":[\"docs/f10c.md\"],\"quick\":true,\"escalation_ref\":\"%s\"}",
      acT4, acSDir);
  eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-127-10c finish retry with [director_r3_unlock] succeeds");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * DAO-136 Helpers & Tests: QA Root-Cause Attestation for P0 Rework Breaker
 * ========================================================================== */
static void rw__seed_repo_dao136(dm_in const char *pcRoot)
{
  rw__seed_repo(pcRoot, 3u, 0.50);
  rw__write_file(pcRoot, "ti/config.toml",
                 "[gate]\n"
                 "max_rework_rounds = 3\n"
                 "p0_max_rework_rounds = 2\n"
                 "p0_hard_ceiling_rounds = 4\n"
                 "director_max_unlocks = 1\n"
                 "director_max_p0_new_root_unlocks = 2\n"
                 "require_structured_problem_on_fail = true\n"
                 "block_p2_only_fail = true\n"
                 "rework_overlap_threshold = 0.50\n");
  return;
}

static void rw__start_finish_fail_p0_key(dm_io dao_ctx_st *pstCtx,
                                         dm_in const dao_actor_st *pstActor,
                                         dm_in const dao_actor_st *pstQc,
                                         dm_in const char *pcStartJson,
                                         dm_in const char *pcOutputsJson,
                                         dm_in const char *pcRootCauseKey,
                                         dm_in bool_t bPriorClosed, dm_out char *pcTaskIdOut,
                                         dm_in size_t uIdCap, dm_out dao_json_st **ppstRevOut)
{
  dao_json_st *pstOut = NULL;
  dao_error_st stErr;
  dao_sb_st stArgs;
  dao_err_code_et eRc = DAO_ERR_OK;
  bool_t bHasRework = (NULL != strstr(pcStartJson, "\"rework_of\"")) ? DM_TRUE : DM_FALSE;

  eRc = rw__call(pstCtx, pstActor, "dao_start_task", pcStartJson, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "dao136 helper start_task ok");
  (void)snprintf(pcTaskIdOut, uIdCap, "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  if (DM_FALSE == bHasRework)
  {
    rw__select_chain(pstCtx, pstActor, pcTaskIdOut);
  }
  dao_sb_init(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":%s,\"quick\":true}", pcTaskIdOut,
                       pcOutputsJson);
  eRc = rw__call(pstCtx, pstActor, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "dao136 helper finish ok");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":1,\"note\":\"p0\","
      "%s\"problem\":{\"phenomenon\":\"p0 item\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\","
      "\"level\":\"P0\",\"card\":\"shu-demo-1\"%s%s%s}}",
      pcTaskIdOut, (DM_TRUE == bPriorClosed) ? "\"prior_p0_closed\":true," : "",
      (NULL != pcRootCauseKey) ? ",\"root_cause_key\":\"" : "",
      (NULL != pcRootCauseKey) ? pcRootCauseKey : "", (NULL != pcRootCauseKey) ? "\"" : "");
  eRc = rw__call(pstCtx, pstQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "dao136 helper p0 review fail ok");
  if (NULL != ppstRevOut)
  {
    *ppstRevOut = pstOut;
  }
  else
  {
    dao_json_free(pstOut);
  }
  dao_sb_free(&stArgs);
  return;
}

static bool_t rw__json_arr_has_str(dm_in const dao_json_st *pstArr, dm_in const char *pcVal)
{
  size_t uI = 0u;

  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType) || (NULL == pcVal))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
  {
    const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uI];
    if ((NULL != pstIt) && (DAO_JSON_STR == pstIt->eType) && (0 == strcmp(pstIt->u.pcStr, pcVal)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

/* TC-136-01: Distinct-root P0 happy path R1->R2->R3->R4 hard ceiling */
static void test_tc136_01_distinct_root_p0_director_unlock_and_hard_ceiling(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-136-1");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-136-1");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-136-1");
  char acT1[64], acT2[64], acT3[64], acT4[64];
  char acSDir1[64], acSDir2[64], acSDir3[64], acSBoss[64];
  dao_json_st *pstRev = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc136_01", &stRoot);
  rw__seed_repo_dao136(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/p0_1.md", "v1\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* R1: P0(clock-fake) -> allow R2 */
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-1\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_1.md\"]", "clock-fake", DM_FALSE, acT1, sizeof(acT1), &pstRev);
  RW_CHECK(NULL == dao_json_obj_get(pstRev, "rework_circuit_breaker"),
           "TC-136-01 R1 P0 does not trip breaker");
  dao_json_free(pstRev);

  /* R2: QC attests prior_p0_closed=true + distinct P0(sim-timeout-pass) -> DIRECTOR_TRIAGE_REQUIRED (repair-only) */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-1\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_1.md\"]",
                               "sim-timeout-pass", DM_TRUE, acT2, sizeof(acT2), &pstRev);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstRev, "rework_circuit_breaker");
    const dao_json_st *pstAllow =
        (NULL != pstBrk) ? dao_json_obj_get(pstBrk, "allowed_actions") : NULL;
    RW_CHECK((NULL != pstBrk) &&
                 (0 == strcmp(rw__jstr(pstBrk, "action_required"), "DIRECTOR_TRIAGE_REQUIRED")) &&
                 (0 == strcmp(rw__jstr(pstBrk, "triage_reason"), "P0_DISTINCT_ROOT_CAUSE")) &&
                 (DM_TRUE == rw__json_arr_has_str(pstAllow, "director_p0_new_root_unlock")) &&
                 (DM_FALSE == rw__json_arr_has_str(pstAllow, "tolerate_and_proceed")) &&
                 (DM_FALSE == rw__json_arr_has_str(pstAllow, "director_r3_unlock")),
             "TC-136-01 R2 distinct P0 routes to repair-only DIRECTOR_TRIAGE_REQUIRED");
  }
  dao_json_free(pstRev);

  /* Bare R3 start without escalation_ref must block with DIRECTOR_TRIAGE_REQUIRED + P0_TOLERANCE_FORBIDDEN */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-1\",\"subtask\":\"s1\",\"goal\":\"r3 bare\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) &&
               (NULL != strstr(stErr.acMessage, "DIRECTOR_TRIAGE_REQUIRED")) &&
               (NULL != strstr(stErr.acMessage, "P0_DISTINCT_ROOT_CAUSE")) &&
               (NULL != strstr(stErr.acHint, "[director_p0_new_root_unlock]")) &&
               (NULL == strstr(stErr.acHint, "[tolerate_and_proceed]")),
           "TC-136-01 bare R3 start blocked with repair-only P0 distinct-root hint");
  dao_json_free(pstOut);

  /* Director 1st [director_p0_new_root_unlock] -> R3 succeeds and fails with 3rd distinct key */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-1\","
                 "\"content\":\"[director_p0_new_root_unlock] fix sim-timeout-pass\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe8\xa7\xa3\xe9\x94\x81\xe6\x96\xb0\xe6\xa0\xb9\xe5\x9b\xa0\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir1, sizeof(acSDir1), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-1\",\"subtask\":\"s1\",\"goal\":\"round r3\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSDir1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_1.md\"]",
                               "portrait-approval-id", DM_TRUE, acT3, sizeof(acT3), &pstRev);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstRev, "rework_circuit_breaker");
    RW_CHECK((NULL != pstBrk) &&
                 (0 == strcmp(rw__jstr(pstBrk, "action_required"), "DIRECTOR_TRIAGE_REQUIRED")) &&
                 (0 == strcmp(rw__jstr(pstBrk, "triage_reason"), "P0_DISTINCT_ROOT_CAUSE")),
             "TC-136-01 R3 distinct P0 allows 2nd director unlock before ceiling 4");
  }
  dao_json_free(pstRev);

  /* Director 2nd [director_p0_new_root_unlock] -> R4 starts and fails with 4th distinct key -> HARD CEILING 4! */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-1\","
                 "\"content\":\"[director_p0_new_root_unlock] fix portrait-approval-id\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe4\xba\x8c\xe6\xac\xa1\xe8\xa7\xa3\xe9\x94\x81\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir2, sizeof(acSDir2), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-1\",\"subtask\":\"s1\",\"goal\":\"round r4\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT3, acSDir2);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_1.md\"]",
                               "fourth-distinct-key", DM_TRUE, acT4, sizeof(acT4), &pstRev);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstRev, "rework_circuit_breaker");
    RW_CHECK((NULL != pstBrk) &&
                 (0 == strcmp(rw__jstr(pstBrk, "action_required"), "BOSS_ESCALATION_REQUIRED")) &&
                 (0 == strcmp(rw__jstr(pstBrk, "breaker_reason"), "P0_HARD_CEILING_REACHED")),
             "TC-136-01 R4 hits hard ceiling 4 -> BOSS_ESCALATION_REQUIRED");
  }
  dao_json_free(pstRev);

  /* 3rd director unlock at R4 MUST be rejected; Boss approval unlocks R5 */
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-1\","
                 "\"content\":\"[director_p0_new_root_unlock] try r5\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe8\xb6\x85\xe9\xa1\xb6\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir3, sizeof(acSDir3), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-1\",\"subtask\":\"s1\",\"goal\":\"r5 dir\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT4, acSDir3);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_FORBIDDEN")),
           "TC-136-01 R4 ceiling rejects director P0 unlock");
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-1\","
                 "\"content\":\"[boss_escalation_approved] boss approves r5\",\"quote\":\"\xe8\x80\x81\xe6\x9d\xbf\xe6\x89\xb9\xe5\x87\x86\xe7\xbb\xa7\xe7\xbb\xad\xe4\xbf\xae\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSBoss, sizeof(acSBoss), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-1\",\"subtask\":\"s1\",\"goal\":\"r5 boss\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT4, acSBoss);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-136-01 R5 with [boss_escalation_approved] succeeds");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* TC-136-02: Same root cause (case-insensitive) & R3 regression to R1 key fail closed to Boss */
static void test_tc136_02_same_root_and_regression_fail_closed(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-136-2");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-136-2");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-136-2");
  char acT1[64], acT2[64], acT3[64], acSDir[64];
  dao_json_st *pstRev = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc136_02", &stRoot);
  rw__seed_repo_dao136(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/p0_2a.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/p0_2b.md", "v1\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* (a) Same key with uppercase/ASCII/U+3000/U+00A0 spaces -> immediate BOSS_ESCALATION_REQUIRED */
  rw__write_file(stRoot.pcData, "docs/p0_2c.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/p0_2d.md", "v1\n");
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-2a\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_2a.md\"]", "clock-fake", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-2a\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_2a.md\"]",
                               "  Clock-Fake  ", DM_TRUE, acT2, sizeof(acT2), &pstRev);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstRev, "rework_circuit_breaker");
    RW_CHECK((NULL != pstBrk) &&
                 (0 == strcmp(rw__jstr(pstBrk, "action_required"), "BOSS_ESCALATION_REQUIRED")) &&
                 (0 == strcmp(rw__jstr(pstBrk, "breaker_reason"), "P0_SAME_OR_UNATTESTED_ROOT_CAUSE")),
             "TC-136-02a case/space duplicate root_cause_key fails closed to Boss");
  }
  dao_json_free(pstRev);

  /* (a2) U+3000 ideographic full-width space padded repeat -> normalized identical -> Boss */
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-2c\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_2c.md\"]", "clock-fake", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-2c\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_2c.md\"]",
                               "\xe3\x80\x80" "Clock-Fake" "\xe3\x80\x80", DM_TRUE, acT2,
                               sizeof(acT2), &pstRev);
  RW_CHECK(0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                       "BOSS_ESCALATION_REQUIRED"),
           "TC-136-02a2 U+3000 full-width space padded repeat fails closed to Boss");
  dao_json_free(pstRev);

  /* (a3) U+00A0 NBSP padded repeat -> normalized identical -> Boss */
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-2d\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_2d.md\"]", "clock-fake", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-2d\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_2d.md\"]",
                               "\xc2\xa0" "clock-fake" "\xc2\xa0", DM_TRUE, acT2, sizeof(acT2),
                               &pstRev);
  RW_CHECK(0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                       "BOSS_ESCALATION_REQUIRED"),
           "TC-136-02a3 U+00A0 NBSP padded repeat fails closed to Boss");
  dao_json_free(pstRev);

  /* (b) R1(key-alpha) -> R2(key-beta) -> unlock -> R3(key-alpha) regression -> immediate BOSS_ESCALATION_REQUIRED */
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-2b\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_2b.md\"]", "key-alpha", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-2b\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_2b.md\"]",
                               "key-beta", DM_TRUE, acT2, sizeof(acT2), NULL);
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-2b\","
                 "\"content\":\"[director_p0_new_root_unlock] fix key-beta\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\xe8\xa7\xa3\xe9\x94\x81\"}",
                 &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-136-02b settled ok");
  (void)snprintf(acSDir, sizeof(acSDir), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-2b\",\"subtask\":\"s1\",\"goal\":\"round r3\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSDir);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_2b.md\"]",
                               "key-alpha", DM_TRUE, acT3, sizeof(acT3), &pstRev);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstRev, "rework_circuit_breaker");
    RW_CHECK((NULL != pstBrk) &&
                 (0 == strcmp(rw__jstr(pstBrk, "action_required"), "BOSS_ESCALATION_REQUIRED")),
             "TC-136-02b R3 regressing to R1 key-alpha fails closed to Boss");
  }
  dao_json_free(pstRev);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* TC-136-03: Attestation anti-gaming (non-QC, pass=true, omitted, placeholder, unkeyed item, unkeyed legacy R1) */
static void test_tc136_03_attestation_antigaming_fail_closed(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-136-3");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-136-3");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-136-3");
  char acT1[64], acT2[64];
  dao_json_st *pstRev = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc136_03", &stRoot);
  rw__seed_repo_dao136(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/p0_3a.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/p0_3b.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/p0_3c.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/p0_3d.md", "v1\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* (a) Non-QC (Director) passing prior_p0_closed=true -> PRIOR_P0_CLOSED_QC_ONLY; QC passing on pass=true -> ERR_ARGS */
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-3a\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_3a.md\"]", "key-one", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"prior_p0_closed\":true,"
      "\"problem\":{\"phenomenon\":\"x\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P0\",\"root_cause_key\":\"key-two\"}}",
      acT1);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_PERMISSION == eRc) && (NULL != strstr(stErr.acMessage, "PRIOR_P0_CLOSED_QC_ONLY")),
           "TC-136-03a Director cannot attest prior_p0_closed=true");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"prior_p0_closed\":true}",
                       acT1);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_ARGS == eRc, "TC-136-03a QC cannot pass prior_p0_closed=true on verdict=通过");
  dao_json_free(pstOut);

  /* Missing prior_p0_closed on R2 -> fail closed to Boss */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-3a\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_3a.md\"]",
                               "key-two", DM_FALSE, acT2, sizeof(acT2), &pstRev);
  RW_CHECK(0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                       "BOSS_ESCALATION_REQUIRED"),
           "TC-136-03a omitted prior_p0_closed fails closed to Boss");
  dao_json_free(pstRev);

  /* (b) Placeholder root_cause_key ("new", U+3000-padded "new", U+00A0-padded "ab") -> fail closed to Boss */
  rw__write_file(stRoot.pcData, "docs/p0_3b2.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/p0_3b3.md", "v1\n");
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-3b\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_3b.md\"]", "real-key-1", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-3b\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_3b.md\"]",
                               "new", DM_TRUE, acT2, sizeof(acT2), &pstRev);
  RW_CHECK(0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                       "BOSS_ESCALATION_REQUIRED"),
           "TC-136-03b placeholder root_cause_key 'new' fails closed to Boss");
  dao_json_free(pstRev);

  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-3b2\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_3b2.md\"]", "real-key-1", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-3b2\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_3b2.md\"]",
                               "\xe3\x80\x80new\xe3\x80\x80", DM_TRUE, acT2, sizeof(acT2), &pstRev);
  RW_CHECK(0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                       "BOSS_ESCALATION_REQUIRED"),
           "TC-136-03b2 U+3000-padded placeholder 'new' fails closed to Boss");
  dao_json_free(pstRev);

  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-3b3\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_3b3.md\"]", "real-key-1", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-3b3\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_3b3.md\"]",
                               "\xc2\xa0" "ab" "\xc2\xa0", DM_TRUE, acT2, sizeof(acT2), &pstRev);
  RW_CHECK(0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                       "BOSS_ESCALATION_REQUIRED"),
           "TC-136-03b3 U+00A0-padded short key 'ab' fails closed to Boss");
  dao_json_free(pstRev);

  /* (c) Legacy unkeyed R1 + keyed R2 -> fail closed to Boss */
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-3c\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_3c.md\"]", NULL, DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-3c\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_3c.md\"]",
                               "brand-new-key", DM_TRUE, acT2, sizeof(acT2), &pstRev);
  RW_CHECK(0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                       "BOSS_ESCALATION_REQUIRED"),
           "TC-136-03c unkeyed legacy R1 + keyed R2 fails closed to Boss");
  dao_json_free(pstRev);

  /* (d) Multi-problem R2 where 2nd P0 item lacks root_cause_key -> fail closed to Boss */
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-3d\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_3d.md\"]", "real-key-d1", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-3d\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acT2, sizeof(acT2), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/p0_3d.md\"],\"quick\":true}", acT2);
  eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"prior_p0_closed\":true,"
      "\"problems\":[{\"phenomenon\":\"p0a\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P0\",\"root_cause_key\":\"real-key-d2\"},"
      "{\"phenomenon\":\"p0b\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P0\"}]}",
      acT2);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstRev, &stErr);
  RW_CHECK((DAO_ERR_OK == eRc) &&
               (0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                            "BOSS_ESCALATION_REQUIRED")),
           "TC-136-03d partial unkeyed P0 in problems[] fails closed to Boss");
  dao_json_free(pstRev);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* TC-136-04: Strict tag isolation + P0_TOLERANCE_FORBIDDEN stays absolute */
static void test_tc136_04_tag_isolation_and_zero_p0_tolerance(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-136-4");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-136-4");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-136-4");
  char acT1[64], acT2[64], acT3[64];
  char acSR3[64], acSP0[64], acSBoth[64], acSTol[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc136_04", &stRoot);
  rw__seed_repo_dao136(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/p0_4a.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/p0_4b.md", "v1\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* (a) P0 distinct-root rejects [director_r3_unlock], tag-conflict, and [tolerate_and_proceed] */
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-4a\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_4a.md\"]", "key-4a-1", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-4a\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_4a.md\"]",
                               "key-4a-2", DM_TRUE, acT2, sizeof(acT2), NULL);

  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-4a\","
                 "\"content\":\"[director_r3_unlock] wrong tag\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSR3, sizeof(acSR3), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-4a\","
                 "\"content\":\"[director_r3_unlock] [director_p0_new_root_unlock] conflict\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSBoth, sizeof(acSBoth), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-4a\","
      "\"content\":\"[tolerate_and_proceed] task=%s try skip p0\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
      acT2);
  eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acSTol, sizeof(acSTol), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-4a\",\"subtask\":\"s1\",\"goal\":\"r3 wrong\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSR3);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_INVALID")),
           "TC-136-04a P0 distinct-root rejects [director_r3_unlock]");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-4a\",\"subtask\":\"s1\",\"goal\":\"r3 both\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSBoth);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "SETTLED_TAG_CONFLICT")),
           "TC-136-04a dual-tag settled rejected with SETTLED_TAG_CONFLICT");
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"tolerance_ref\":\"%s\"}",
      acT2, acSTol);
  eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "P0_TOLERANCE_FORBIDDEN")),
           "TC-136-04a P0 distinct-root STILL enforces P0_TOLERANCE_FORBIDDEN");
  dao_json_free(pstOut);

  /* (b) P1 R3 rejects [director_p0_new_root_unlock] (prevents P0 budget laundering onto P1!) */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-4b\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_4b.md\"]", "P1", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-4b\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_4b.md\"]", "P1", acT2,
                           sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-4b\",\"subtask\":\"s1\",\"goal\":\"round r3\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_4b.md\"]", "P1", acT3,
                           sizeof(acT3), NULL);

  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-4b\","
                 "\"content\":\"[director_p0_new_root_unlock] abuse on p1\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSP0, sizeof(acSP0), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-4b\",\"subtask\":\"s1\",\"goal\":\"r4 p1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT3, acSP0);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_INVALID")),
           "TC-136-04b P1 R3 rejects [director_p0_new_root_unlock]");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* TC-136-05: Implicit overlap (start & finish) + multi-review R2 + mixed chains + raw JSONL spoofing */
static void test_tc136_05_implicit_multireview_mixed_and_jsonl_spoof(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-136-5");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-136-5");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-136-5");
  char acT1[64], acT2[64], acT3[64], acSDir[64];
  dao_json_st *pstRev = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc136_05", &stRoot);
  rw__seed_repo_dao136(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/p0_5a.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/p0_5b.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/p0_5c.md", "v1\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* (a) Implicit overlap (no rework_of) on BOTH design_artifacts start & finish uses [director_p0_new_root_unlock] */
  rw__write_file(stRoot.pcData, "docs/p0_5a_art.md", "v1\n");
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-5a-art\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/p0_5a_art.md\"]}",
      "[\"docs/p0_5a_art.md\"]", "imp-art-1", DM_FALSE, acT1, sizeof(acT1), NULL);
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-5a-art\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/p0_5a_art.md\"]}",
      "[\"docs/p0_5a_art.md\"]", "imp-art-2", DM_TRUE, acT2, sizeof(acT2), NULL);
  eRc = rw__call(
      pstCtx, &stDev, "dao_start_task",
      "{\"episode\":\"ep-136-5a-art\",\"subtask\":\"s1\",\"goal\":\"r3 bare art\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/p0_5a_art.md\"]}",
      &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "REWORK_LIMIT_BYPASS")) &&
               (NULL != strstr(stErr.acMessage, "DIRECTOR_TRIAGE_REQUIRED")) &&
               (NULL != strstr(stErr.acMessage, "P0_DISTINCT_ROOT_CAUSE")),
           "TC-136-05a0 bare implicit design_artifacts start trips P0 distinct-root triage");
  dao_json_free(pstOut);
  {
    char acSWrong[64], acSGood[64];
    eRc = rw__call(pstCtx, &stDir, "dao_settled",
                   "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-5a-art\","
                   "\"content\":\"[director_r3_unlock] wrong art tag\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
                   &pstOut, &stErr);
    (void)snprintf(acSWrong, sizeof(acSWrong), "%s", rw__jstr(pstOut, "settled"));
    dao_json_free(pstOut);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-136-5a-art\",\"subtask\":\"s1\",\"goal\":\"r3 wrong art\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/p0_5a_art.md\"],\"escalation_ref\":\"%s\"}",
        acSWrong);
    eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
    RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_INVALID")),
             "TC-136-05a0 implicit design_artifacts start rejects mismatched [director_r3_unlock]");
    dao_json_free(pstOut);
    eRc = rw__call(pstCtx, &stDir, "dao_settled",
                   "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-5a-art\","
                   "\"content\":\"[director_p0_new_root_unlock] ok art tag\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
                   &pstOut, &stErr);
    (void)snprintf(acSGood, sizeof(acSGood), "%s", rw__jstr(pstOut, "settled"));
    dao_json_free(pstOut);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-136-5a-art\",\"subtask\":\"s1\",\"goal\":\"r3 good art\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/p0_5a_art.md\"],\"escalation_ref\":\"%s\"}",
        acSGood);
    eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
    RW_CHECK(DAO_ERR_OK == eRc,
             "TC-136-05a0 implicit design_artifacts start with [director_p0_new_root_unlock] succeeds");
    dao_json_free(pstOut);
  }

  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-5a\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_5a.md\"]", "imp-key-1", DM_FALSE, acT1, sizeof(acT1), NULL);
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-5a\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_5a.md\"]", "imp-key-2", DM_TRUE, acT2, sizeof(acT2), NULL);

  eRc = rw__call(pstCtx, &stDev, "dao_start_task",
                 "{\"episode\":\"ep-136-5a\",\"subtask\":\"s1\",\"goal\":\"r3 imp\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
                 &pstOut, &stErr);
  (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  rw__select_chain(pstCtx, &stDev, acT3);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/p0_5a.md\"],\"quick\":true}", acT3);
  eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) &&
               (NULL != strstr(stErr.acMessage, "DIRECTOR_TRIAGE_REQUIRED")) &&
               (NULL != strstr(stErr.acMessage, "P0_DISTINCT_ROOT_CAUSE")),
           "TC-136-05a implicit finish overlap trips P0 distinct-root triage");
  dao_json_free(pstOut);

  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-5a\","
                 "\"content\":\"[director_p0_new_root_unlock] imp finish\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir, sizeof(acSDir), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"outputs\":[\"docs/p0_5a.md\"],\"quick\":true,\"escalation_ref\":\"%s\"}",
      acT3, acSDir);
  eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-136-05a implicit finish with [director_p0_new_root_unlock] succeeds");
  dao_json_free(pstOut);

  /* (b) Multi-review on same R2 task: R2a has repeated key -> R2b adds new key + prior_p0_closed -> STILL Boss! */
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-5b\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_5b.md\"]", "multi-key-1", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-5b\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_5b.md\"]",
                               "multi-key-1", DM_FALSE, acT2, sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"prior_p0_closed\":true,"
      "\"problem\":{\"phenomenon\":\"r2b\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P0\",\"root_cause_key\":\"multi-key-2\"}}",
      acT2);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstRev, &stErr);
  RW_CHECK((DAO_ERR_OK == eRc) &&
               (0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                            "BOSS_ESCALATION_REQUIRED")),
           "TC-136-05b second review on R2 cannot launder earlier same-key R2a review");
  dao_json_free(pstRev);

  /* (c) Mixed R1=P1 -> R2=P0(k1) -> R3=P0(k2, distinct): allows 1 unlock to R4, R4 hits ceiling 4 */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-5c\",\"subtask\":\"s1\",\"goal\":\"r1 p1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_5c.md\"]", "P1", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-5c\",\"subtask\":\"s1\",\"goal\":\"r2 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_5c.md\"]",
                               "mix-key-1", DM_FALSE, acT2, sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-5c\",\"subtask\":\"s1\",\"goal\":\"r3 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_5c.md\"]",
                               "mix-key-2", DM_TRUE, acT3, sizeof(acT3), &pstRev);
  RW_CHECK(0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                       "DIRECTOR_TRIAGE_REQUIRED"),
           "TC-136-05c mixed R1=P1->R2=P0(k1)->R3=P0(k2,distinct) routes to DIRECTOR_TRIAGE_REQUIRED");
  dao_json_free(pstRev);

  /* (d) Mixed R1=P0(k1)->R2=P0(k2,distinct)->[unlock]->R3=P1(prior_p0_closed=true): repair-only unlock OK, tolerance STILL blocked! */
  rw__write_file(stRoot.pcData, "docs/p0_5d.md", "v1\n");
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-5d\",\"subtask\":\"s1\",\"goal\":\"r1 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_5d.md\"]", "mixd-key-1", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-5d\",\"subtask\":\"s1\",\"goal\":\"r2 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_5d.md\"]",
                               "mixd-key-2", DM_TRUE, acT2, sizeof(acT2), NULL);
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-5d\","
                 "\"content\":\"[director_p0_new_root_unlock] fix mixd-key-2\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir, sizeof(acSDir), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-5d\",\"subtask\":\"s1\",\"goal\":\"r3 p1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSDir);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK(DAO_ERR_OK == eRc, "TC-136-05d R3 start ok");
  (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/p0_5d.md\"],\"quick\":true}", acT3);
  eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"prior_p0_closed\":true,"
      "\"problem\":{\"phenomenon\":\"minor p1\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P1\"}}",
      acT3);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstRev, &stErr);
  RW_CHECK((DAO_ERR_OK == eRc) &&
               (0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                            "DIRECTOR_TRIAGE_REQUIRED")) &&
               (0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "triage_reason"),
                            "P0_DISTINCT_ROOT_CAUSE")),
           "TC-136-05d R1=P0->R2=P0->R3=P1(prior_p0_closed=true) allows repair-only P0 unlock");
  dao_json_free(pstRev);
  /* Verify tolerance_ref STILL rejected with P0_TOLERANCE_FORBIDDEN on R3 */
  {
    char acSTol[64];
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-5d\","
        "\"content\":\"[tolerate_and_proceed] task=%s try bypass p0\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
        acT3);
    eRc = rw__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &pstOut, &stErr);
    (void)snprintf(acSTol, sizeof(acSTol), "%s", rw__jstr(pstOut, "settled"));
    dao_json_free(pstOut);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x9a\xe8\xbf\x87\",\"tolerance_ref\":\"%s\"}",
        acT3, acSTol);
    eRc = rw__call(pstCtx, &stDir, "dao_review", stArgs.pcData, &pstOut, &stErr);
    RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "P0_TOLERANCE_FORBIDDEN")),
             "TC-136-05d R3=P1 after unreset P0 STILL enforces P0_TOLERANCE_FORBIDDEN");
    dao_json_free(pstOut);
  }
  /* Negative twin of 05d: R1=P0(k1)->R2=P0(k2,distinct)->[unlock]->R3=P1 WITHOUT prior_p0_closed -> Boss! */
  rw__write_file(stRoot.pcData, "docs/p0_5d2.md", "v1\n");
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-5d2\",\"subtask\":\"s1\",\"goal\":\"r1 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_5d2.md\"]", "mixd2-key-1", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-5d2\",\"subtask\":\"s1\",\"goal\":\"r2 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_5d2.md\"]",
                               "mixd2-key-2", DM_TRUE, acT2, sizeof(acT2), NULL);
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-5d2\","
                 "\"content\":\"[director_p0_new_root_unlock] fix mixd2-key-2\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir, sizeof(acSDir), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-5d2\",\"subtask\":\"s1\",\"goal\":\"r3 p1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSDir);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/p0_5d2.md\"],\"quick\":true}", acT3);
  eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\","
      "\"problem\":{\"phenomenon\":\"p1 no attest\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P1\"}}",
      acT3);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstRev, &stErr);
  RW_CHECK((DAO_ERR_OK == eRc) &&
               (0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                            "BOSS_ESCALATION_REQUIRED")),
           "TC-136-05d2 R3=P1 without prior_p0_closed fails closed to Boss");
  dao_json_free(pstRev);
  /* Mixed P0->P1->P1 advertised action omits tolerate_and_proceed when unreset P0 exists */
  rw__write_file(stRoot.pcData, "docs/p0_5e.md", "v1\n");
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-5e\",\"subtask\":\"s1\",\"goal\":\"r1 p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_5e.md\"]", "mixe-key-1", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-5e\",\"subtask\":\"s1\",\"goal\":\"r2 p1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_5e.md\"]", "P1", acT2,
                           sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-5e\",\"subtask\":\"s1\",\"goal\":\"r3 p1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_5e.md\"]", "P1", acT3,
                           sizeof(acT3), &pstRev);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstRev, "rework_circuit_breaker");
    const dao_json_st *pstAllow = (NULL != pstBrk) ? dao_json_obj_get(pstBrk, "allowed_actions") : NULL;
    RW_CHECK((NULL != pstBrk) &&
                 (0 == strcmp(rw__jstr(pstBrk, "action_required"), "DIRECTOR_TRIAGE_REQUIRED")) &&
                 (DM_TRUE == rw__json_arr_has_str(pstAllow, "director_r3_unlock")) &&
                 (DM_FALSE == rw__json_arr_has_str(pstAllow, "tolerate_and_proceed")),
             "TC-136-05e mixed P0->P1->P1 omits tolerate_and_proceed due to unreset P0");
  }
  dao_json_free(pstRev);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* TC-136-06: Raw JSONL spoofed non-QC prior_p0_closed=true fails closed on reload */
static void test_tc136_06_raw_jsonl_spoof_non_qc_fails_closed(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-136-6");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-136-6");
  dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-136-6");
  char acT1[64], acT2[64], acSDir[64];
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc136_06", &stRoot);
  rw__seed_repo_dao136(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/p0_6.md", "v1\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-6\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_6.md\"]", "spoof-key-1", DM_FALSE, acT1, sizeof(acT1), NULL);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-6\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  (void)snprintf(acT2, sizeof(acT2), "%s", rw__jstr(pstOut, "task"));
  dao_json_free(pstOut);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/p0_6.md\"],\"quick\":true}", acT2);
  eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
  dao_json_free(pstOut);
  dao_ctx_free(pstCtx);
  pstCtx = NULL;

  /* Write raw spoofed JSONL reviewed event with src="down" + actor role="总监" + prior_p0_closed=true */
  {
    dao_sb_st stLine;
    int64 i64AfterT2 = dao_plat_now_ms();
    int64 i64SpoofTs = i64AfterT2;
    while (i64SpoofTs <= i64AfterT2)
    {
      i64SpoofTs = dao_plat_now_ms();
    }
    dao_sb_init(&stLine);
    (void)dao_sb_appendf(
        &stLine,
        "{\"id\":\"spoof-ev-1\",\"ts\":%lld,\"device\":\"spoof\",\"kind\":\"reviewed\","
        "\"task\":\"%s\",\"actor\":{\"role\":\"\xe6\x80\xbb\xe7\x9b\x91\",\"name\":\"dir-136-6\",\"platform\":\"cli\"},"
        "\"data\":{\"id\":\"R-spoof-1\",\"src\":\"down\",\"task\":\"%s\",\"pass\":false,"
        "\"severe\":false,\"prior_p0_closed\":true,\"note\":\"spoof\","
        "\"problem\":{\"phenomenon\":\"p0\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"\xe4\xb8\xa5\xe9\x87\x8d\",\"root_cause_key\":\"spoof-key-2\"}}}\n",
        (long long)i64SpoofTs, acT2, acT2);
    rw__write_file(stRoot.pcData, "yong/demo/data/records/spoof_dev.jsonl", stLine.pcData);
    dao_sb_free(&stLine);
    while (dao_plat_now_ms() <= i64SpoofTs)
    {
    }
  }

  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);
  eRc = rw__call(pstCtx, &stDir, "dao_settled",
                 "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-6\","
                 "\"content\":\"[director_p0_new_root_unlock] try spoof\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
                 &pstOut, &stErr);
  (void)snprintf(acSDir, sizeof(acSDir), "%s", rw__jstr(pstOut, "settled"));
  dao_json_free(pstOut);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-6\",\"subtask\":\"s1\",\"goal\":\"r3 spoof\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
      acT2, acSDir);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_FORBIDDEN")),
           "TC-136-06 spoofed non-QC JSONL prior_p0_closed=true fails closed to Boss");
  dao_json_free(pstOut);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* TC-136-07: Deterministic OOM fail-closed across key insert, prior merge, and fails realloc */
static void test_tc136_07_oom_fail_closed_all_3_paths(void)
{
  static const dao_rw_oom_point_et s_aePts[3] = {
      DAO_RW_OOM_KEY_INSERT,
      DAO_RW_OOM_PRIOR_MERGE,
      DAO_RW_OOM_FAILS_REALLOC,
  };
  size_t uI = 0u;

  for (uI = 0u; uI < 3u; uI++)
  {
    dao_sb_st stRoot;
    dao_sb_st stArgs;
    dao_ctx_st *pstCtx = NULL;
    dao_error_st stErr;
    dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-136-7");
    dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-136-7");
    dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-136-7");
    char acT1[64], acT2[64], acSDir[64];
    dao_json_st *pstRev = NULL;
    dao_json_st *pstOut = NULL;
    dao_err_code_et eRc = DAO_ERR_OK;

    dao_sb_init(&stRoot);
    dao_sb_init(&stArgs);
    rw__make_tmp_dir("tc136_07", &stRoot);
    rw__seed_repo_dao136(stRoot.pcData);
    rw__write_file(stRoot.pcData, "docs/p0_7.md", "v1\n");
    (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

    rw__start_finish_fail_p0_key(
        pstCtx, &stDev, &stQc,
        "{\"episode\":\"ep-136-7\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
        "[\"docs/p0_7.md\"]", "oom-key-1", DM_FALSE, acT1, sizeof(acT1), NULL);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-136-7\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
        acT1);
    eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
    (void)snprintf(acT2, sizeof(acT2), "%s", rw__jstr(pstOut, "task"));
    dao_json_free(pstOut);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/p0_7.md\"],\"quick\":true}", acT2);
    eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
    dao_json_free(pstOut);

    /* Inject OOM during live dao_review -> must fail closed to BOSS_ESCALATION_REQUIRED */
    dao_rework_test_set_oom_point(s_aePts[uI]);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"prior_p0_closed\":true,"
        "\"problem\":{\"phenomenon\":\"p0\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P0\",\"root_cause_key\":\"oom-key-2\"}}",
        acT2);
    eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstRev, &stErr);
    dao_rework_test_set_oom_point(DAO_RW_OOM_NONE);
    {
      const dao_json_st *pstBrk = dao_json_obj_get(pstRev, "rework_circuit_breaker");
      RW_CHECK((DAO_ERR_OK == eRc) && (NULL != pstBrk) &&
                   (0 == strcmp(rw__jstr(pstBrk, "action_required"), "BOSS_ESCALATION_REQUIRED")) &&
                   (0 == strcmp(rw__jstr(pstBrk, "breaker_reason"), "OOM_FAIL_CLOSED")),
               "TC-136-07 live review OOM fails closed to BOSS_ESCALATION_REQUIRED");
    }
    dao_json_free(pstRev);

    /* Record [director_p0_new_root_unlock] and inject OOM on replay dao_start_task -> must fail closed! */
    eRc = rw__call(pstCtx, &stDir, "dao_settled",
                   "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-7\","
                   "\"content\":\"[director_p0_new_root_unlock] oom replay\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
                   &pstOut, &stErr);
    (void)snprintf(acSDir, sizeof(acSDir), "%s", rw__jstr(pstOut, "settled"));
    dao_json_free(pstOut);

    dao_rework_test_set_oom_point(s_aePts[uI]);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-136-7\",\"subtask\":\"s1\",\"goal\":\"r3 oom\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
        acT2, acSDir);
    eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
    dao_rework_test_set_oom_point(DAO_RW_OOM_NONE);
    RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "ESCALATION_REF_FORBIDDEN")),
             "TC-136-07 replay start_task OOM fails closed rejecting director P0 unlock");
    dao_json_free(pstOut);

    dao_ctx_free(pstCtx);
    dao_sb_free(&stArgs);
    (void)dm_fs_rm_rf(stRoot.pcData);
    dao_sb_free(&stRoot);
  }

  /* (d) Multi-P0 fold extra-problems OOM (R1 [alpha,beta] vs R2 [beta]): dropping R1's beta must
   * fail closed rather than falsely qualifying R2 [beta] as distinct; also verify review-grow OOM,
   * sole-path overlap collection OOM (start design_artifacts + finish outputs), and pre-emit
   * review problem-array build OOM. */
  {
    dao_sb_st stRoot;
    dao_sb_st stArgs;
    dao_ctx_st *pstCtx = NULL;
    dao_error_st stErr;
    dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-136-7d");
    dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-136-7d");
    dao_actor_st stDir = rw__actor(DAO_ROLE_DIRECTOR, "dir-136-7d");
    char acT1[64], acT2[64], acT3[64], acSDir[64];
    dao_json_st *pstOut = NULL;
    dao_err_code_et eRc = DAO_ERR_OK;

    dao_sb_init(&stRoot);
    dao_sb_init(&stArgs);
    rw__make_tmp_dir("tc136_07d", &stRoot);
    rw__seed_repo_dao136(stRoot.pcData);
    rw__write_file(stRoot.pcData, "docs/p0_7d.md", "v1\n");
    (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

    /* R1: two P0 problems [alpha-root, beta-root] */
    eRc = rw__call(
        pstCtx, &stDev, "dao_start_task",
        "{\"episode\":\"ep-136-7d\",\"subtask\":\"s1\",\"goal\":\"r1 multi p0\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
        &pstOut, &stErr);
    (void)snprintf(acT1, sizeof(acT1), "%s", rw__jstr(pstOut, "task"));
    dao_json_free(pstOut);
    rw__select_chain(pstCtx, &stDev, acT1);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/p0_7d.md\"],\"quick\":true}", acT1);
    eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
    dao_json_free(pstOut);

    /* Pre-emit review build OOM must return DAO_ERR_IO without emitting a partial review */
    dao_rework_test_set_oom_point(DAO_RW_OOM_REVIEW_BUILD);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":1,\"note\":\"p0\","
        "\"problems\":[{\"phenomenon\":\"p0a\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P0\",\"card\":\"shu-demo-1\",\"root_cause_key\":\"alpha-root\"},"
        "{\"phenomenon\":\"p0b\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P0\",\"card\":\"shu-demo-1\",\"root_cause_key\":\"beta-root\"}]}",
        acT1);
    eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
    dao_rework_test_set_oom_point(DAO_RW_OOM_NONE);
    RW_CHECK(DAO_ERR_IO == eRc,
             "TC-136-07d0 pre-emit review problems build OOM returns DAO_ERR_IO without emitting");
    dao_json_free(pstOut);
    {
      dao_sb_st stTraceArgs;
      dao_json_st *pstTr = NULL;
      dao_sb_init(&stTraceArgs);
      (void)dao_sb_appendf(&stTraceArgs, "{\"task\":\"%s\"}", acT1);
      eRc = rw__call(pstCtx, &stQc, "dao_trace", stTraceArgs.pcData, &pstTr, &stErr);
      {
        const dao_json_st *pstRevs = dao_json_obj_get(pstTr, "reviews");
        RW_CHECK((DAO_ERR_OK == eRc) && (NULL != pstRevs) && (DAO_JSON_ARR == pstRevs->eType) &&
                     (0u == pstRevs->u.stArr.uLen),
                 "TC-136-07d0 failed pre-emit review leaves 0 reviews on task");
      }
      dao_json_free(pstTr);
      dao_sb_free(&stTraceArgs);
    }

    /* Pre-emit final problems[] array clone OOM must return DAO_ERR_IO without emitting */
    dao_rework_test_set_oom_point(DAO_RW_OOM_REVIEW_CLONE);
    eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
    dao_rework_test_set_oom_point(DAO_RW_OOM_NONE);
    RW_CHECK(DAO_ERR_IO == eRc,
             "TC-136-07d0b pre-emit final problems[] array clone OOM returns DAO_ERR_IO");
    dao_json_free(pstOut);
    {
      dao_sb_st stTraceArgs;
      dao_json_st *pstTr = NULL;
      dao_sb_init(&stTraceArgs);
      (void)dao_sb_appendf(&stTraceArgs, "{\"task\":\"%s\"}", acT1);
      eRc = rw__call(pstCtx, &stQc, "dao_trace", stTraceArgs.pcData, &pstTr, &stErr);
      {
        const dao_json_st *pstRevs = dao_json_obj_get(pstTr, "reviews");
        RW_CHECK((DAO_ERR_OK == eRc) && (NULL != pstRevs) && (DAO_JSON_ARR == pstRevs->eType) &&
                     (0u == pstRevs->u.stArr.uLen),
                 "TC-136-07d0b failed final array clone review leaves 0 reviews on task");
      }
      dao_json_free(pstTr);
      dao_sb_free(&stTraceArgs);
    }

    /* Emit clean R1 [alpha-root, beta-root] */
    eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
    RW_CHECK(DAO_ERR_OK == eRc, "TC-136-07d R1 multi-P0 review emitted cleanly");
    dao_json_free(pstOut);

    /* R2: prior_p0_closed=true + [beta-root] (actually duplicates R1's 2nd P0!) */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-136-7d\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
        acT1);
    eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
    RW_CHECK(DAO_ERR_OK == eRc, "TC-136-07d R2 start_task ok");
    (void)snprintf(acT2, sizeof(acT2), "%s", rw__jstr(pstOut, "task"));
    dao_json_free(pstOut);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/p0_7d.md\"],\"quick\":true}", acT2);
    eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
    RW_CHECK(DAO_ERR_OK == eRc, "TC-136-07d R2 finish ok");
    dao_json_free(pstOut);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"rating\":1,\"note\":\"p0\",\"prior_p0_closed\":true,"
        "\"problem\":{\"phenomenon\":\"p0b\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P0\",\"card\":\"shu-demo-1\",\"root_cause_key\":\"beta-root\"}}",
        acT2);
    eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstOut, &stErr);
    RW_CHECK((DAO_ERR_OK == eRc) &&
                 (0 == strcmp(rw__jstr(dao_json_obj_get(pstOut, "rework_circuit_breaker"),
                                       "action_required"),
                              "BOSS_ESCALATION_REQUIRED")),
             "TC-136-07d R2 beta-root duplicates R1 2nd P0 -> Boss");
    dao_json_free(pstOut);

    /* Record [director_p0_new_root_unlock] to try sneaking past fold OOM */
    eRc = rw__call(pstCtx, &stDir, "dao_settled",
                   "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"ep-136-7d\","
                   "\"content\":\"[director_p0_new_root_unlock] try fold oom\",\"quote\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
                   &pstOut, &stErr);
    (void)snprintf(acSDir, sizeof(acSDir), "%s", rw__jstr(pstOut, "settled"));
    dao_json_free(pstOut);
    dao_ctx_free(pstCtx);
    pstCtx = NULL;

    /* (d1) Reopen & inject DAO_RW_OOM_FOLD_EXTRA_PROBS during state fold on first call (drops R1's beta-root!) */
    (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-136-7d\",\"subtask\":\"s1\",\"goal\":\"r3 fold oom\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\",\"escalation_ref\":\"%s\"}",
        acT2, acSDir);
    dao_rework_test_set_oom_point(DAO_RW_OOM_FOLD_EXTRA_PROBS);
    eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
    dao_rework_test_set_oom_point(DAO_RW_OOM_NONE);
    RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "OOM_FAIL_CLOSED")),
             "TC-136-07d1 fold extra-problems OOM fails closed even with director P0 unlock");
    dao_json_free(pstOut);
    dao_ctx_free(pstCtx);
    pstCtx = NULL;

    /* (d2) Reopen & inject DAO_RW_OOM_FOLD_REVIEW_GROW during state fold on first call (discards reviews!) */
    (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-136-7d\",\"subtask\":\"s1\",\"goal\":\"r3 grow oom\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
        acT2);
    dao_rework_test_set_oom_point(DAO_RW_OOM_FOLD_REVIEW_GROW);
    eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
    dao_rework_test_set_oom_point(DAO_RW_OOM_NONE);
    RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "OOM_FAIL_CLOSED")),
             "TC-136-07d2 fold review-grow OOM fails closed on start_task");
    dao_json_free(pstOut);
    dao_ctx_free(pstCtx);
    pstCtx = NULL;

    /* (d3) Clean reopen, then sole-path overlap collection & path-norm OOM on implicit start & finish */
    (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);
    dao_rework_test_set_oom_point(DAO_RW_OOM_OVERLAP_PUSH);
    eRc = rw__call(
        pstCtx, &stDev, "dao_start_task",
        "{\"episode\":\"ep-136-7d\",\"subtask\":\"s1\",\"goal\":\"implicit sole art oom\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/p0_7d.md\"]}",
        &pstOut, &stErr);
    dao_rework_test_set_oom_point(DAO_RW_OOM_NONE);
    RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "BOSS_ESCALATION_REQUIRED")) &&
                 (NULL != strstr(stErr.acMessage, "OOM_FAIL_CLOSED")),
             "TC-136-07d3a sole-path design_artifacts overlap OOM fails closed instead of OK");
    dao_json_free(pstOut);

    dao_rework_test_set_oom_point(DAO_RW_OOM_PATH_NORM);
    eRc = rw__call(
        pstCtx, &stDev, "dao_start_task",
        "{\"episode\":\"ep-136-7d\",\"subtask\":\"s1\",\"goal\":\"implicit sole art norm oom\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"design_artifacts\":[\"docs/p0_7d.md\"]}",
        &pstOut, &stErr);
    dao_rework_test_set_oom_point(DAO_RW_OOM_NONE);
    RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "BOSS_ESCALATION_REQUIRED")) &&
                 (NULL != strstr(stErr.acMessage, "OOM_FAIL_CLOSED")),
             "TC-136-07d3c sole-path design_artifacts norm append OOM fails closed instead of OK");
    dao_json_free(pstOut);

    eRc = rw__call(
        pstCtx, &stDev, "dao_start_task",
        "{\"episode\":\"ep-136-7d\",\"subtask\":\"s1\",\"goal\":\"clean start before finish oom\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
        &pstOut, &stErr);
    (void)snprintf(acT3, sizeof(acT3), "%s", rw__jstr(pstOut, "task"));
    dao_json_free(pstOut);
    rw__select_chain(pstCtx, &stDev, acT3);

    dao_rework_test_set_oom_point(DAO_RW_OOM_OVERLAP_PUSH);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/p0_7d.md\"],\"quick\":true}", acT3);
    eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
    dao_rework_test_set_oom_point(DAO_RW_OOM_NONE);
    RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "BOSS_ESCALATION_REQUIRED")) &&
                 (NULL != strstr(stErr.acMessage, "OOM_FAIL_CLOSED")),
             "TC-136-07d3b sole-path finish outputs overlap OOM fails closed instead of OK");
    dao_json_free(pstOut);

    dao_rework_test_set_oom_point(DAO_RW_OOM_PATH_NORM);
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"outputs\":[\"docs/p0_7d.md\"],\"quick\":true}", acT3);
    eRc = rw__call(pstCtx, &stDev, "dao_finish", stArgs.pcData, &pstOut, &stErr);
    dao_rework_test_set_oom_point(DAO_RW_OOM_NONE);
    RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "BOSS_ESCALATION_REQUIRED")) &&
                 (NULL != strstr(stErr.acMessage, "OOM_FAIL_CLOSED")),
             "TC-136-07d3d sole-path finish outputs norm append OOM fails closed instead of OK");
    dao_json_free(pstOut);

    dao_ctx_free(pstCtx);
    dao_sb_free(&stArgs);
    (void)dm_fs_rm_rf(stRoot.pcData);
    dao_sb_free(&stRoot);
  }
  return;
}

/* TC-136-08: Live vs replay parity on late ancestor review (TC-127-09a pattern: keyed distinct, keyed repeat, unkeyed) */
static void test_tc136_08_late_ancestor_review_live_equals_replay(void)
{
  dao_sb_st stRoot;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_actor_st stDev = rw__actor(DAO_ROLE_POST, "dev-136-8");
  dao_actor_st stQc = rw__actor(DAO_ROLE_QC, "qc-136-8");
  char acT1[64], acT2[64];
  dao_json_st *pstRev = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stRoot);
  dao_sb_init(&stArgs);
  rw__make_tmp_dir("tc136_08", &stRoot);
  rw__seed_repo_dao136(stRoot.pcData);
  rw__write_file(stRoot.pcData, "docs/p0_8a.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/p0_8b.md", "v1\n");
  rw__write_file(stRoot.pcData, "docs/p0_8c.md", "v1\n");
  (void)dao_ctx_open(stRoot.pcData, "demo", &pstCtx, &stErr);

  /* (a) Keyed distinct: T1(P0,k1) -> T2(P0,k2,prior_p0_closed=true) -> late P1 on T1 -> BOTH live & replay = DIRECTOR_TRIAGE_REQUIRED */
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-8a\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_8a.md\"]", "anc-key-1", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-8a\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_8a.md\"]",
                               "anc-key-2", DM_TRUE, acT2, sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"note\":\"late p1 on t1\","
      "\"problem\":{\"phenomenon\":\"late p1\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P1\"}}",
      acT1);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstRev, &stErr);
  {
    const dao_json_st *pstBrk = dao_json_obj_get(pstRev, "rework_circuit_breaker");
    RW_CHECK((DAO_ERR_OK == eRc) && (NULL != pstBrk) &&
                 (0 == strcmp(rw__jstr(pstBrk, "action_required"), "DIRECTOR_TRIAGE_REQUIRED")) &&
                 (0 == strcmp(rw__jstr(pstBrk, "triage_reason"), "P0_DISTINCT_ROOT_CAUSE")),
             "TC-136-08a live late P1 on T1 matches keyed distinct DIRECTOR_TRIAGE_REQUIRED");
  }
  dao_json_free(pstRev);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-8a\",\"subtask\":\"s1\",\"goal\":\"r3 bare\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "DIRECTOR_TRIAGE_REQUIRED")) &&
               (NULL != strstr(stErr.acMessage, "P0_DISTINCT_ROOT_CAUSE")),
           "TC-136-08a replay matches live DIRECTOR_TRIAGE_REQUIRED");
  dao_json_free(pstOut);

  /* (b) Keyed repeated: T1(P0,k1) -> T2(P0,k1,prior_p0_closed=true) -> late P1 on T1 -> BOTH live & replay = BOSS_ESCALATION_REQUIRED */
  rw__start_finish_fail_p0_key(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-8b\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_8b.md\"]", "anc-dup-1", DM_FALSE, acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-8b\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_p0_key(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_8b.md\"]",
                               "anc-dup-1", DM_TRUE, acT2, sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"note\":\"late p1 on t1\","
      "\"problem\":{\"phenomenon\":\"late p1\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P1\"}}",
      acT1);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstRev, &stErr);
  RW_CHECK((DAO_ERR_OK == eRc) &&
               (0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                            "BOSS_ESCALATION_REQUIRED")),
           "TC-136-08b live late P1 on T1 matches repeated-key BOSS_ESCALATION_REQUIRED");
  dao_json_free(pstRev);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-8b\",\"subtask\":\"s1\",\"goal\":\"r3 bare\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT2);
  eRc = rw__call(pstCtx, &stDev, "dao_start_task", stArgs.pcData, &pstOut, &stErr);
  RW_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "BOSS_ESCALATION_REQUIRED")),
           "TC-136-08b replay matches live BOSS_ESCALATION_REQUIRED");
  dao_json_free(pstOut);

  /* (c) Unkeyed TC-127-09a pattern: T1(P0) -> T2(P0) -> late P1 on T1 -> BOTH live & replay = BOSS_ESCALATION_REQUIRED */
  rw__start_finish_fail_lv(
      pstCtx, &stDev, &stQc,
      "{\"episode\":\"ep-136-8c\",\"subtask\":\"s1\",\"goal\":\"round r1\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\"}",
      "[\"docs/p0_8c.md\"]", "P0", acT1, sizeof(acT1), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-136-8c\",\"subtask\":\"s1\",\"goal\":\"round r2\",\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\",\"stage\":\"S2\",\"rework_of\":\"%s\"}",
      acT1);
  rw__start_finish_fail_lv(pstCtx, &stDev, &stQc, stArgs.pcData, "[\"docs/p0_8c.md\"]", "P0", acT2,
                           sizeof(acT2), NULL);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"verdict\":\"\xe9\x80\x80\xe5\x9b\x9e\",\"note\":\"late p1 on t1\","
      "\"problem\":{\"phenomenon\":\"late p1\",\"reason\":\"\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\",\"level\":\"P1\"}}",
      acT1);
  eRc = rw__call(pstCtx, &stQc, "dao_review", stArgs.pcData, &pstRev, &stErr);
  RW_CHECK((DAO_ERR_OK == eRc) &&
               (0 == strcmp(rw__jstr(dao_json_obj_get(pstRev, "rework_circuit_breaker"), "action_required"),
                            "BOSS_ESCALATION_REQUIRED")),
           "TC-136-08c live late P1 on unkeyed T1 matches TC-127-09a BOSS_ESCALATION_REQUIRED");
  dao_json_free(pstRev);

  dao_ctx_free(pstCtx);
  dao_sb_free(&stArgs);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

int main(void)
{
  rw__unset_probe_env();
  test_tc01_tc02_v1_v2_bypass();
  test_tc03_04_05_topology_bypasses();
  test_tc06_07_08_09_actors_and_exemptions();
  test_tc10_11_12_causal_reset_severity();
  test_tc13_tc14_escalation_ref();
  test_tc15_path_matching_boundaries();
  test_tc16_config_switches();
  test_tc127_01_r1_r2_advisory_r3_director_triage();
  test_tc127_02_director_unlock_boss_escalation_antiforgery();
  test_tc127_03_p0_dual_track_and_mixed_chains();
  test_tc127_04_finish_only_escalation_ref_bypass_blocked();
  test_tc127_05_tolerance_ref_p0_scan_and_r4_boss_gate();
  test_tc127_06_tolerance_antiforgery_a5_score_and_surfacing();
  test_tc127_07_a10_answers_only_severe_all_paths();
  test_tc127_08_ssot_level_downgrade_conflict_and_legacy_jsonl();
  test_tc127_09_multireview_chronology_freshness_and_reset();
  test_tc127_10_action_derived_recovery_all_3_entries();
  test_tc136_01_distinct_root_p0_director_unlock_and_hard_ceiling();
  test_tc136_02_same_root_and_regression_fail_closed();
  test_tc136_03_attestation_antigaming_fail_closed();
  test_tc136_04_tag_isolation_and_zero_p0_tolerance();
  test_tc136_05_implicit_multireview_mixed_and_jsonl_spoof();
  test_tc136_06_raw_jsonl_spoof_non_qc_fails_closed();
  test_tc136_07_oom_fail_closed_all_3_paths();
  test_tc136_08_late_ancestor_review_live_equals_replay();
  printf("test_dao_rework_bypass: %d passed, %d failed\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
