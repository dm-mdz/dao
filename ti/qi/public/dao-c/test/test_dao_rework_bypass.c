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
  printf("test_dao_rework_bypass: %d passed, %d failed\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
