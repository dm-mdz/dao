/**
 ******************************************************************************
 * @file    test_dao_role_drift.c
 * @author  dao
 * @version 0.2.0
 * @brief   防薄主控惯性退化成大工头（[ROLE_DRIFT: MAIN_ACTING_AS_FOREMAN]）机械门禁单元测试。
 ******************************************************************************
 */

#include "dao_internal.h"
#include "engine/dao_engine_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>  /* fprintf / printf / snprintf */
#include <string.h> /* memset / strcmp / strlen / strstr */

static int g_iPass = 0;
static int g_iFail = 0;

#define CHECK(cond, msg)                                                                           \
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

static void dao__rd_mk_tmp(dm_in const char *pcTag, dm_out dao_sb_st *pstOut)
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
  (void)dm_random(NULL, NULL, &u32Rand, sizeof(u32Rand), 0u, NULL);
  (void)dao_sb_appendf(pstOut, "%s/dao_rd_%s_%d_%u", acTmp, pcTag, (int)iPid, (unsigned)u32Rand);
  (void)dm_fs_mkdir_p(pstOut->pcData, 0755);
  return;
}

static void dao__rd_write_file(dm_in const char *pcRoot, dm_in const char *pcRel,
                               dm_in const char *pcData)
{
  dao_sb_st stFull;
  dao_sb_st stDir;
  const char *pcSl = NULL;

  dao_sb_init(&stFull);
  dao_sb_init(&stDir);
  (void)dao_plat_path_join(&stFull, pcRoot, pcRel);
  pcSl = dao_path_last_sep(stFull.pcData);
  if ((NULL != pcSl) && (pcSl > stFull.pcData))
  {
    (void)dao_sb_append_n(&stDir, stFull.pcData, (size_t)(pcSl - stFull.pcData));
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
  }
  (void)dm_fs_write_atomic(stFull.pcData, pcData, strlen(pcData), 0644);
  dao_sb_free(&stDir);
  dao_sb_free(&stFull);
  return;
}

static void dao__rd_write_card(dm_in const char *pcRoot, dm_in const char *pcRel,
                               dm_in const char *pcFm)
{
  dao_sb_st stBody;

  dao_sb_init(&stBody);
  (void)dao_sb_appendf(
      &stBody,
      "---\n%s\n---\n# Card\n\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\n1. rule one\n\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
      "1. step one\n2. step two\n\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nnone\n\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nfollow steps\n\n"
      "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\nok\n\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nok\n\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nnone\n\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\nunit test\n",
      pcFm);
  dao__rd_write_file(pcRoot, pcRel, stBody.pcData);
  dao_sb_free(&stBody);
  return;
}

static dao_err_code_et dao__rd_call(dm_io dao_ctx_st *pstCtx, dm_in const char *pcRole,
                                    dm_in const char *pcName, dm_in const char *pcTool,
                                    dm_in const char *pcArgs, dm_out dao_json_st **ppstOut,
                                    dm_out dao_error_st *pstErr)
{
  dao_actor_st stAct;
  dao_call_req_st stReq;
  dao_sb_st stOut;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL != ppstOut)
  {
    *ppstOut = NULL;
  }
  dao_err_clear(pstErr);
  eRc = dao_actor_from(pcRole, pcName, "cli", &stAct, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  dao_sb_init(&stOut);
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = &stAct;
  stReq.pcTool = pcTool;
  stReq.pcArgsJson = (NULL != pcArgs) ? pcArgs : "{}";
  eRc = dao_call(&stReq, &stOut, pstErr);
  if ((DAO_ERR_OK == eRc) && (NULL != ppstOut))
  {
    dao_error_st stIgn;
    dao_err_clear(&stIgn);
    (void)dao_json_parse((NULL != stOut.pcData) ? stOut.pcData : "{}", ppstOut, &stIgn);
  }
  dao_sb_free(&stOut);
  dao_actor_free(&stAct);
  return eRc;
}

static bool_t dao__has_role_drift(dm_in const dao_json_st *pstRes)
{
  const char *pcWarn = NULL;

  if (NULL == pstRes)
  {
    return DM_FALSE;
  }
  pcWarn = dao_st_jstr(pstRes, "role_drift_warning");
  return ((NULL != pcWarn) && (NULL != strstr(pcWarn, "[ROLE_DRIFT: MAIN_ACTING_AS_FOREMAN]")))
             ? DM_TRUE
             : DM_FALSE;
}

static void test_role_drift_gate(dm_in const char *pcRoot)
{
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_json_st *pstRes = NULL;
  dao_sb_st stTask1;
  dao_sb_st stTaskF;
  dao_sb_st stArgs;

  dao__rd_write_file(pcRoot, "ti/config.toml", "[limits]\nwarn_bytes = 10240\n");
  dao__rd_write_file(pcRoot, "yong/code-flow/config.toml", "synonyms = []\n");
  dao__rd_write_card(
      pcRoot, "yong/code-flow/dao/public/dao-code-arch.md",
      "id: dao-code-arch\nlayer: \xe9\x81\x93\ntitle: Arch\nparent: []\nuses: []\n"
      "use_when: arch\nnot_when: none\nproblem_types: [\"a\"]\npreconditions: [\"p1\"]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__rd_write_card(
      pcRoot, "yong/code-flow/fa/public/fa-code-design.md",
      "id: fa-code-design\nlayer: \xe6\xb3\x95\ntitle: Design\nparent: [dao-code-arch]\nuses: []\n"
      "use_when: design\nnot_when: none\nproblem_types: [\"a\"]\npreconditions: [\"p1\"]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__rd_write_card(
      pcRoot, "yong/code-flow/shu/public/shu-code-impl-a.md",
      "id: shu-code-impl-a\nlayer: \xe6\x9c\xaf\ntitle: ImplA\nparent: [fa-code-design]\nuses: []\n"
      "use_when: impl a\nnot_when: none\nproblem_types: [\"a\"]\npreconditions: [\"p1\"]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__rd_write_card(
      pcRoot, "yong/code-flow/shu/public/shu-code-impl-b.md",
      "id: shu-code-impl-b\nlayer: \xe6\x9c\xaf\ntitle: ImplB\nparent: [fa-code-design]\nuses: []\n"
      "use_when: impl b\nnot_when: none\nproblem_types: [\"a\"]\npreconditions: [\"p1\"]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(pcRoot, "code-flow", &pstCtx, &stErr), "open ctx");
  if (NULL == pstCtx)
  {
    return;
  }

  dao_sb_init(&stTask1);
  dao_sb_init(&stTaskF);
  dao_sb_init(&stArgs);

  /* 1) 主控开第 1 个任务：不触发并发告警 */
  CHECK(DAO_ERR_OK ==
            dao__rd_call(pstCtx, "director", "\xe4\xb8\xbb\xe6\x8e\xa7\xc2\xb7" "agent",
                         "dao_start_task",
                         "{\"episode\":\"P1\",\"subtask\":\"design\",\"goal\":\"plan\","
                         "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                         &pstRes, &stErr),
        "main start task 1 ok");
  CHECK(DM_FALSE == dao__has_role_drift(pstRes), "main 1st task no role_drift warning");
  (void)dao_sb_append(&stTask1, dao_st_jstr(pstRes, "task"));
  dao_json_free(pstRes);

  /* 2) 主控选道/法不触发，选 shu-code-impl-a 一线施工术卡触发 ROLE_DRIFT */
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"card\":\"dao-code-arch\",\"preconditions\":[1],"
                       "\"reason\":\"arch goal\",\"expected\":\"aligned\"}",
                       stTask1.pcData);
  CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director", "\xe4\xb8\xbb\xe6\x8e\xa7\xc2\xb7" "agent",
                                   "dao_select", stArgs.pcData, &pstRes, &stErr),
        "main select dao ok");
  CHECK(DM_FALSE == dao__has_role_drift(pstRes), "main select dao no drift");
  dao_json_free(pstRes);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"card\":\"fa-code-design\",\"preconditions\":[1],"
                       "\"reason\":\"design\",\"expected\":\"aligned\"}",
                       stTask1.pcData);
  CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director", "\xe4\xb8\xbb\xe6\x8e\xa7\xc2\xb7" "agent",
                                   "dao_select", stArgs.pcData, &pstRes, &stErr),
        "main select fa ok");
  CHECK(DM_FALSE == dao__has_role_drift(pstRes), "main select fa no drift");
  dao_json_free(pstRes);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"card\":\"shu-code-impl-a\",\"preconditions\":[1],"
                       "\"reason\":\"coding\",\"expected\":\"done\"}",
                       stTask1.pcData);
  CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director", "\xe4\xb8\xbb\xe6\x8e\xa7\xc2\xb7" "agent",
                                   "dao_select", stArgs.pcData, &pstRes, &stErr),
        "main select shu-code-impl-a ok");
  CHECK(DM_TRUE == dao__has_role_drift(pstRes),
        "main select shu-code-* triggers ROLE_DRIFT warning");
  dao_json_free(pstRes);

  /* 3) 主控再开第 2 个活跃未关闭任务：触发 active_open_tasks>=2 告警 */
  CHECK(DAO_ERR_OK ==
            dao__rd_call(pstCtx, "director", "\xe4\xb8\xbb\xe6\x8e\xa7\xc2\xb7" "agent",
                         "dao_start_task",
                         "{\"episode\":\"P1\",\"subtask\":\"coding2\",\"goal\":\"more work\","
                         "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                         &pstRes, &stErr),
        "main start task 2 ok");
  CHECK(DM_TRUE == dao__has_role_drift(pstRes),
        "main 2nd active task triggers ROLE_DRIFT warning");
  dao_json_free(pstRes);

  /* 4) 独立波次工头（含“工头”）选 shu-code-impl-a 与多张术卡：绝不误报 */
  CHECK(DAO_ERR_OK ==
            dao__rd_call(pstCtx, "post", "\xe5\xb7\xa5\xe5\xa4\xb4\xc2\xb7wave7",
                         "dao_start_task",
                         "{\"episode\":\"P1\",\"subtask\":\"wave7a\",\"goal\":\"ship wave7 feature\","
                         "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                         &pstRes, &stErr),
        "foreman start task 1 ok");
  CHECK(DM_FALSE == dao__has_role_drift(pstRes), "foreman task 1 no drift");
  (void)dao_sb_append(&stTaskF, dao_st_jstr(pstRes, "task"));
  dao_json_free(pstRes);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"card\":\"dao-code-arch\",\"preconditions\":[1],"
                       "\"reason\":\"match arch rule\",\"expected\":\"arch ok\"}",
                       stTaskF.pcData);
  CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "post", "\xe5\xb7\xa5\xe5\xa4\xb4\xc2\xb7wave7",
                                   "dao_select", stArgs.pcData, &pstRes, &stErr),
        "foreman select dao ok");
  dao_json_free(pstRes);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"card\":\"fa-code-design\",\"preconditions\":[1],"
                       "\"reason\":\"match design rule\",\"expected\":\"design ok\"}",
                       stTaskF.pcData);
  CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "post", "\xe5\xb7\xa5\xe5\xa4\xb4\xc2\xb7wave7",
                                   "dao_select", stArgs.pcData, &pstRes, &stErr),
        "foreman select fa ok");
  dao_json_free(pstRes);
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs,
                       "{\"task\":\"%s\",\"cards\":[\"shu-code-impl-a\",\"shu-code-impl-b\"],"
                       "\"preconditions\":[1],\"reason\":\"implement modules\",\"expected\":\"tests pass\"}",
                       stTaskF.pcData);
  CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "post", "\xe5\xb7\xa5\xe5\xa4\xb4\xc2\xb7wave7",
                                   "dao_select", stArgs.pcData, &pstRes, &stErr),
        "foreman select multi shu-code ok");
  CHECK(DM_FALSE == dao__has_role_drift(pstRes),
        "foreman select shu-code-* & multi shu no false positive");
  dao_json_free(pstRes);

  /* 5) 英文 coordinator 名称同样受检 */
  CHECK(DAO_ERR_OK ==
            dao__rd_call(pstCtx, "director", "Coordinator-Alpha", "dao_start_task",
                         "{\"episode\":\"P1\",\"subtask\":\"coord1\",\"goal\":\"plan milestone one\","
                         "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                         &pstRes, &stErr),
        "coordinator task 1 ok");
  CHECK(DM_FALSE == dao__has_role_drift(pstRes), "coordinator task 1 no drift");
  dao_json_free(pstRes);
  CHECK(DAO_ERR_OK ==
            dao__rd_call(pstCtx, "director", "Coordinator-Alpha", "dao_start_task",
                         "{\"episode\":\"P1\",\"subtask\":\"coord2\",\"goal\":\"plan milestone two\","
                         "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                         &pstRes, &stErr),
        "coordinator task 2 ok");
  CHECK(DM_TRUE == dao__has_role_drift(pstRes), "coordinator 2nd task triggers ROLE_DRIFT");
  dao_json_free(pstRes);

  dao_sb_free(&stArgs);
  dao_sb_free(&stTaskF);
  dao_sb_free(&stTask1);
  dao_ctx_free(pstCtx);
  return;
}

static void dao__rd_setup_fixture(dm_in const char *pcRoot)
{
  dao__rd_write_file(pcRoot, "ti/config.toml", "[limits]\nwarn_bytes = 10240\n");
  dao__rd_write_file(pcRoot, "yong/code-flow/config.toml", "synonyms = []\n");
  dao__rd_write_card(
      pcRoot, "yong/code-flow/dao/public/dao-code-arch.md",
      "id: dao-code-arch\nlayer: \xe9\x81\x93\ntitle: Arch\nparent: []\nuses: []\n"
      "use_when: arch\nnot_when: none\nproblem_types: [\"a\"]\npreconditions: [\"p1\"]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__rd_write_card(
      pcRoot, "yong/code-flow/fa/public/fa-code-design.md",
      "id: fa-code-design\nlayer: \xe6\xb3\x95\ntitle: Design\nparent: [dao-code-arch]\nuses: []\n"
      "use_when: design\nnot_when: none\nproblem_types: [\"a\"]\npreconditions: [\"p1\"]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__rd_write_card(
      pcRoot, "yong/code-flow/shu/public/shu-code-impl-a.md",
      "id: shu-code-impl-a\nlayer: \xe6\x9c\xaf\ntitle: ImplA\nparent: [fa-code-design]\nuses: []\n"
      "use_when: impl a\nnot_when: none\nproblem_types: [\"a\"]\npreconditions: [\"p1\"]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  dao__rd_write_card(
      pcRoot, "yong/code-flow/shu/public/shu-code-impl-b.md",
      "id: shu-code-impl-b\nlayer: \xe6\x9c\xaf\ntitle: ImplB\nparent: [fa-code-design]\nuses: []\n"
      "use_when: impl b\nnot_when: none\nproblem_types: [\"a\"]\npreconditions: [\"p1\"]\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1");
  return;
}

static void test_domain_architect_exemption(dm_in const char *pcRoot)
{
  static const char *const s_apcExemptNames[] = {
      "\xe6\x9e\xb6\xe6\x9e\x84\xc2\xb7\xe5\x90\x8e\xe7\xab\xaf",
      "\xe9\xa2\x86\xe5\x9f\x9f\xe4\xb8\xbb\xe6\x8e\xa7\xc2\xb7\xe5\xae\xa2\xe6\x88\xb7\xe7\xab\xaf",
      "\xe4\xb8\xbb\xe5\x88\x9b\xc2\xb7\xe6\xa0\xb8\xe5\xbf\x83",
      "domain-lead-core",
      "architect-client",
      "foreman-wave8"};
  static const char *const s_apcMainNames[] = {
      "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7\xe7\xbb\x9f\xe7\xad\xb9", "main-director"};
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_json_st *pstRes = NULL;
  dao_sb_st stTask;
  dao_sb_st stArgs;
  size_t uI = 0u;

  dao__rd_setup_fixture(pcRoot);
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(pcRoot, "code-flow", &pstCtx, &stErr), "exempt open ctx");
  if (NULL == pstCtx)
  {
    return;
  }

  dao_sb_init(&stTask);
  dao_sb_init(&stArgs);

  /* 1) DAO-144 A-4: 显式 actor_tier=foreman 豁免领域架构师 + role=post 含“主控/main”字样 0 误报 */
  for (uI = 0u; uI < (sizeof(s_apcExemptNames) / sizeof(s_apcExemptNames[0])); uI++)
  {
    const char *pcName = s_apcExemptNames[uI];
    dao_sb_clear(&stTask);
    CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director", pcName, "dao_start_task",
                                     "{\"episode\":\"P2\",\"subtask\":\"dom1\","
                                     "\"goal\":\"domain arch task 1\","
                                     "\"actor_tier\":\"foreman\","
                                     "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                     &pstRes, &stErr),
          "exempt actor start task 1 ok");
    CHECK(DM_FALSE == dao__has_role_drift(pstRes), "exempt actor task 1 no ROLE_DRIFT");
    (void)dao_sb_append(&stTask, dao_st_jstr(pstRes, "task"));
    dao_json_free(pstRes);

    CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director", pcName, "dao_start_task",
                                     "{\"episode\":\"P2\",\"subtask\":\"dom2\","
                                     "\"goal\":\"domain arch task 2\","
                                     "\"actor_tier\":\"foreman\","
                                     "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                     &pstRes, &stErr),
          "exempt actor start task 2 ok");
    CHECK(DM_FALSE == dao__has_role_drift(pstRes), "exempt actor 2nd open task no ROLE_DRIFT");
    dao_json_free(pstRes);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"dao-code-arch\",\"preconditions\":[1],"
                         "\"reason\":\"arch\",\"expected\":\"ok\"}",
                         stTask.pcData);
    CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director", pcName, "dao_select", stArgs.pcData,
                                     &pstRes, &stErr),
          "exempt actor select dao ok");
    dao_json_free(pstRes);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"card\":\"fa-code-design\",\"preconditions\":[1],"
                         "\"reason\":\"design\",\"expected\":\"ok\"}",
                         stTask.pcData);
    CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director", pcName, "dao_select", stArgs.pcData,
                                     &pstRes, &stErr),
          "exempt actor select fa ok");
    dao_json_free(pstRes);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs,
                         "{\"task\":\"%s\",\"cards\":[\"shu-code-impl-a\",\"shu-code-impl-b\"],"
                         "\"preconditions\":[1],\"reason\":\"impl\",\"expected\":\"ok\"}",
                         stTask.pcData);
    CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director", pcName, "dao_select", stArgs.pcData,
                                     &pstRes, &stErr),
          "exempt actor select shu-code-* ok");
    CHECK(DM_FALSE == dao__has_role_drift(pstRes), "exempt actor select impl cards no ROLE_DRIFT");
    dao_json_free(pstRes);
  }

  /* 2) 薄主控/总监/main-director 仍准确触发 ROLE_DRIFT */
  for (uI = 0u; uI < (sizeof(s_apcMainNames) / sizeof(s_apcMainNames[0])); uI++)
  {
    const char *pcName = s_apcMainNames[uI];
    CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director", pcName, "dao_start_task",
                                     "{\"episode\":\"P2\",\"subtask\":\"m1\","
                                     "\"goal\":\"main task 1\","
                                     "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                     &pstRes, &stErr),
          "main actor start task 1 ok");
    CHECK(DM_FALSE == dao__has_role_drift(pstRes), "main actor 1st task no ROLE_DRIFT");
    dao_json_free(pstRes);

    CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director", pcName, "dao_start_task",
                                     "{\"episode\":\"P2\",\"subtask\":\"m2\","
                                     "\"goal\":\"main task 2\","
                                     "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                     &pstRes, &stErr),
          "main actor start task 2 ok");
    CHECK(DM_TRUE == dao__has_role_drift(pstRes), "main actor 2nd task triggers ROLE_DRIFT");
    dao_json_free(pstRes);
  }

  /* 3) DAO-144 V-04: role=post 且名称含“主控/main”字样（如“核心主控台研发”）0 误报；非法 actor_tier 报 DAO_ERR_ARGS；显式 actor_tier=director 生效 */
  {
    const char *pcSubstrName = "\xe6\xa0\xb8\xe5\xbf\x83\xe4\xb8\xbb\xe6\x8e\xa7\xe5\x8f\xb0\xe7\xa0\x94\xe5\x8f\x91";
    CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "post", pcSubstrName, "dao_start_task",
                                     "{\"episode\":\"P2-w1\",\"subtask\":\"w1\","
                                     "\"goal\":\"worker task 1\","
                                     "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                     &pstRes, &stErr),
          "V-04 post with substring 主控 task 1 ok");
    CHECK(DM_FALSE == dao__has_role_drift(pstRes), "V-04 post substring task 1 no ROLE_DRIFT");
    dao_json_free(pstRes);
    CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "post", pcSubstrName, "dao_start_task",
                                     "{\"episode\":\"P2-w2\",\"subtask\":\"w2\","
                                     "\"goal\":\"worker task 2\","
                                     "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                     &pstRes, &stErr),
          "V-04 post with substring 主控 task 2 ok");
    CHECK(DM_FALSE == dao__has_role_drift(pstRes),
          "V-04 post with substring 主控 2nd task has 0 false ROLE_DRIFT");
    dao_json_free(pstRes);

    CHECK(DAO_ERR_ARGS == dao__rd_call(pstCtx, "post", "dev-bad-tier", "dao_start_task",
                                       "{\"episode\":\"P2\",\"subtask\":\"badt\","
                                       "\"goal\":\"invalid tier\","
                                       "\"actor_tier\":\"boss\","
                                       "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                       &pstRes, &stErr),
          "V-04 invalid actor_tier rejected with DAO_ERR_ARGS");
    dao_json_free(pstRes);

    CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "post", "dev-explicit-dir", "dao_start_task",
                                     "{\"episode\":\"P2-ed1\",\"subtask\":\"ed1\","
                                     "\"goal\":\"explicit director 1\","
                                     "\"actor_tier\":\"director\","
                                     "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                     &pstRes, &stErr),
          "V-04 post with explicit actor_tier=director task 1 ok");
    dao_json_free(pstRes);
    CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "post", "dev-explicit-dir", "dao_start_task",
                                     "{\"episode\":\"P2-ed2\",\"subtask\":\"ed2\","
                                     "\"goal\":\"explicit director 2\","
                                     "\"actor_tier\":\"director\","
                                     "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                     &pstRes, &stErr),
          "V-04 post with explicit actor_tier=director task 2 ok");
    CHECK(DM_TRUE == dao__has_role_drift(pstRes),
          "V-04 post with explicit actor_tier=director 2nd task triggers ROLE_DRIFT");
    dao_json_free(pstRes);
  }

  dao_sb_free(&stArgs);
  dao_sb_free(&stTask);
  dao_ctx_free(pstCtx);
  return;
}

static void test_active_redlines_gate(dm_in const char *pcRoot)
{
  static const char s_acLongQuote[] =
      "\xe5\xaf\xb9\xe5\xa4\x96\xe6\x8e\xa5\xe5\x8f\xa3\xe9\x94\x99\xe8\xaf\xaf\xe5\x93\x8d"
      "\xe5\xba\x94\xe5\xbf\x85\xe9\xa1\xbb\xe6\x90\xba\xe5\xb8\xa6 request_id "
      "\xe4\xb8\x8e\xe9\x94\x99\xe8\xaf\xaf\xe7\xa0\x81\xef\xbc\x8c\xe4\xb8\xa5\xe7\xa6\x81"
      "\xe9\x9d\x99\xe9\xbb\x98\xe5\x90\x9e\xe9\x94\x99\xef\xbc\x9b\xe5\x90\x8c\xe6\x97\xb6"
      "\xe4\xbf\x9d\xe7\x95\x99\xe5\x8e\x9f\xe5\xa7\x8b\xe4\xb8\x8a\xe6\xb8\xb8\xe9\x93\xbe"
      "\xe8\xb7\xaf\xe8\xbf\xbd\xe8\xb8\xaa\xe6\xa0\x87\xe8\xaf\x86\xe4\xbb\xa5\xe4\xbe\xbf"
      "\xe8\xb7\xa8\xe6\x9c\x8d\xe5\x8a\xa1\xe6\x8e\x92\xe9\x9a\x9c\xe4\xb8\x8e\xe5\xae\xa1"
      "\xe8\xae\xa1\xe6\xa0\xb8\xe5\xaf\xb9";
  static const char *const s_apcAllRoles[] = {
      "\xe6\x9e\xb6\xe6\x9e\x84\xc2\xb7\xe5\x90\x8e\xe7\xab\xaf",
      "domain-lead-core",
      "\xe5\xbc\x80\xe5\x8f\x91\xc2\xb7\xe5\x89\x8d\xe7\xab\xaf",
      "\xe4\xb8\xbb\xe6\x8e\xa7\xc2\xb7\xe7\xbb\x9f\xe7\xad\xb9"};
  dao_ctx_st *pstCtx = NULL;
  dao_error_st stErr;
  dao_json_st *pstRes = NULL;
  dao_sb_st stArgs;
  dao_sb_st stRevokeId;
  size_t uI = 0u;
  uint64 u64Total = 0u;

  /* 3) 空 pstState 防空指针守卫直接调用测试（0 崩溃、0 字段输出） */
  {
    dao_call_ctx_st stNullCtx;
    dao_actor_st stFakeAct;
    dao_json_st *pstOut = dao_json_new_obj();

    memset(&stNullCtx, 0, sizeof(stNullCtx));
    memset(&stFakeAct, 0, sizeof(stFakeAct));
    stFakeAct.eRole = DAO_ROLE_POST;
    stFakeAct.pcName = "domain-lead-core";
    stNullCtx.pstActor = &stFakeAct;
    stNullCtx.pstState = NULL;
    dao_gate_attach_role_drift_start(&stNullCtx, NULL, pstOut);
    CHECK(NULL == dao_json_obj_get(pstOut, "active_redlines"),
          "null pstState emits no active_redlines");
    CHECK(NULL == dao_json_obj_get(pstOut, "redline_total"),
          "null pstState emits no redline_total");
    CHECK(NULL == dao_json_obj_get(pstOut, "redline_truncated"),
          "null pstState emits no redline_truncated");
    dao_json_free(pstOut);
  }

  dao__rd_setup_fixture(pcRoot);
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_ctx_open(pcRoot, "code-flow", &pstCtx, &stErr), "redlines open ctx");
  if (NULL == pstCtx)
  {
    return;
  }

  dao_sb_init(&stArgs);
  dao_sb_init(&stRevokeId);

  /* 3b) 0 条全局红线时 start-task 不输出红线字段 */
  CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "post", "domain-zero-check", "dao_start_task",
                                   "{\"episode\":\"P3\",\"subtask\":\"zero\","
                                   "\"goal\":\"check zero redlines\","
                                   "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                   &pstRes, &stErr),
        "zero redlines start-task ok");
  CHECK(NULL == dao_json_obj_get(pstRes, "active_redlines"),
        "0 redlines omits active_redlines");
  CHECK(NULL == dao_json_obj_get(pstRes, "redline_total"), "0 redlines omits redline_total");
  CHECK(NULL == dao_json_obj_get(pstRes, "redline_truncated"),
        "0 redlines omits redline_truncated");
  dao_json_free(pstRes);

  /* 4) 记录 1 条有效全局红线 + 1 条本期既定 + 1 条已撤回全局红线，验证过滤与全文零截断 */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\","
      "\"content\":\"\xe5\xaf\xb9\xe5\xa4\x96\xe9\x94\x99\xe8\xaf\xaf\xe7\xa0\x81\xe5\xa5\x91"
      "\xe7\xba\xa6\","
      "\"quote\":\"%s\","
      "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\"}",
      s_acLongQuote);
  CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director",
                                   "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7\xe7\xbb\x9f\xe7\xad\xb9",
                                   "dao_settled", stArgs.pcData, &pstRes, &stErr),
        "record active global redline ok");
  dao_json_free(pstRes);

  CHECK(DAO_ERR_OK ==
            dao__rd_call(
                pstCtx, "director", "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7\xe7\xbb\x9f\xe7\xad\xb9",
                "dao_settled",
                "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\","
                "\"content\":\"\xe6\x9c\xac\xe6\x9c\x9f\xe6\x9e\x84\xe5\xbb\xba\xe7\xbc\x93"
                "\xe5\xad\x98\xe7\xad\x96\xe7\x95\xa5\","
                "\"quote\":\"\xe6\x9c\xac\xe6\x9c\x9f\xe6\xb5\x8b\xe8\xaf\x95\xe7\x9b\xae\xe5\xbd"
                "\x95\xe7\xbb\x9f\xe4\xb8\x80\xe6\x94\xbe\xe4\xb8\xb4\xe6\x97\xb6\xe7\x9b\xae"
                "\xe5\xbd\x95\","
                "\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"P3\"}",
                &pstRes, &stErr),
        "record episode-scoped settled P3 ok");
  dao_json_free(pstRes);

  CHECK(DAO_ERR_OK ==
            dao__rd_call(
                pstCtx, "director", "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7\xe7\xbb\x9f\xe7\xad\xb9",
                "dao_settled",
                "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\","
                "\"content\":\"other episode rule\","
                "\"quote\":\"P99-OTHER episode rule must not leak to P3\","
                "\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"P99-OTHER\"}",
                &pstRes, &stErr),
        "record other-episode settled P99-OTHER ok");
  dao_json_free(pstRes);

  /* 记录并撤回一条同 episode=P3 本期红线，验证撤回过滤 */
  CHECK(DAO_ERR_OK ==
            dao__rd_call(
                pstCtx, "director", "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7\xe7\xbb\x9f\xe7\xad\xb9",
                "dao_settled",
                "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\","
                "\"content\":\"to-be-revoked P3 episode rule\","
                "\"quote\":\"revoked P3 episode rule should be filtered\","
                "\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\",\"scope_value\":\"P3\"}",
                &pstRes, &stErr),
        "record to-be-revoked P3 episode redline ok");
  dao_sb_clear(&stRevokeId);
  (void)dao_sb_append(&stRevokeId, dao_st_jstr(pstRes, "settled"));
  dao_json_free(pstRes);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe6\x92\xa4\xe5\x9b\x9e\",\"settled\":\"%s\","
      "\"note\":\"\xe6\x9c\xac\xe6\x9c\x9f\xe4\xb8\xb4\xe6\x97\xb6\xe5\xba\x9f\xe6\xad\xa2\","
      "\"as_user\":true,\"quote\":\"\xe6\x9c\xac\xe6\x9c\x9f\xe4\xb8\xb4\xe6\x97\xb6\xe5\xba\x9f"
      "\xe6\xad\xa2\"}",
      stRevokeId.pcData);
  CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director",
                                   "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7\xe7\xbb\x9f\xe7\xad\xb9",
                                   "dao_settled", stArgs.pcData, &pstRes, &stErr),
        "revoke P3 episode redline as user ok");
  dao_json_free(pstRes);

  CHECK(DAO_ERR_OK ==
            dao__rd_call(
                pstCtx, "director", "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7\xe7\xbb\x9f\xe7\xad\xb9",
                "dao_settled",
                "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\","
                "\"content\":\"\xe5\xbe\x85\xe6\x92\xa4\xe5\x9b\x9e\xe6\x97\xa7\xe8\xa7\x84"
                "\xe5\x88\x99\","
                "\"quote\":\"\xe4\xb8\xb4\xe6\x97\xb6\xe6\x97\xa7\xe7\xba\xa6\xe5\xae\x9a"
                "\xe5\xbe\x85\xe6\x92\xa4\xe5\x9b\x9e\","
                "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\"}",
                &pstRes, &stErr),
        "record to-be-revoked global redline ok");
  dao_sb_clear(&stRevokeId);
  (void)dao_sb_append(&stRevokeId, dao_st_jstr(pstRes, "settled"));
  dao_json_free(pstRes);

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"\xe6\x92\xa4\xe5\x9b\x9e\",\"settled\":\"%s\","
      "\"note\":\"\xe4\xb8\x8d\xe5\x86\x8d\xe9\x80\x82\xe7\x94\xa8\","
      "\"as_user\":true,\"quote\":\"\xe4\xb8\x8d\xe5\x86\x8d\xe9\x80\x82\xe7\x94\xa8\"}",
      stRevokeId.pcData);
  CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director",
                                   "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7\xe7\xbb\x9f\xe7\xad\xb9",
                                   "dao_settled", stArgs.pcData, &pstRes, &stErr),
        "revoke global redline as user ok");
  dao_json_free(pstRes);

  /* 验证全岗位（含非主控/领域架构师/一线开发/主控）在 episode=P3 均收到 [P3 本期置顶, 全局] 共 2 条 */
  for (uI = 0u; uI < (sizeof(s_apcAllRoles) / sizeof(s_apcAllRoles[0])); uI++)
  {
    const char *pcName = s_apcAllRoles[uI];
    const char *pcRole = (uI == 3u) ? "director" : "post";
    const dao_json_st *pstArr = NULL;
    const dao_json_st *pstFirst = NULL;
    const dao_json_st *pstSecond = NULL;

    CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, pcRole, pcName, "dao_start_task",
                                     "{\"episode\":\"P3\",\"subtask\":\"rl_chk\","
                                     "\"goal\":\"verify lossless active_redlines\","
                                     "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                     &pstRes, &stErr),
          "all-roles start-task with P3 episode + 1 global redline ok");
    if (uI < 3u)
    {
      CHECK(DM_FALSE == dao__has_role_drift(pstRes), "non-main role no ROLE_DRIFT");
    }
    pstArr = dao_json_obj_get(pstRes, "active_redlines");
    CHECK((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (2u == pstArr->u.stArr.uLen),
          "active_redlines len == 2 (P3 episode first + global, filtered P99-OTHER & revoked)");
    if ((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (2u == pstArr->u.stArr.uLen))
    {
      pstFirst = pstArr->u.stArr.ppstItems[0];
      pstSecond = pstArr->u.stArr.ppstItems[1];
      CHECK(0 == strcmp(dao_st_jstr(pstFirst, "scope"), "\xe6\x9c\xac\xe6\x9c\x9f"),
            "active_redlines[0].scope == episode (priority)");
      CHECK(0 == strcmp(dao_st_jstr(pstFirst, "scope_value"), "P3"),
            "active_redlines[0].scope_value == P3");
      CHECK(0 == strcmp(dao_st_jstr(pstFirst, "quote"),
                        "\xe6\x9c\xac\xe6\x9c\x9f\xe6\xb5\x8b\xe8\xaf\x95\xe7\x9b\xae\xe5\xbd\x95"
                        "\xe7\xbb\x9f\xe4\xb8\x80\xe6\x94\xbe\xe4\xb8\xb4\xe6\x97\xb6\xe7\x9b\xae"
                        "\xe5\xbd\x95"),
            "active_redlines[0].quote verbatim");
      CHECK(0 == strcmp(dao_st_jstr(pstSecond, "quote"), s_acLongQuote),
            "active_redlines[1].quote byte-exact lossless");
      CHECK(0 == strcmp(dao_st_jstr(pstSecond, "scope"), "\xe5\x85\xa8\xe5\xb1\x80"),
            "active_redlines[1].scope == global");
      CHECK(NULL == dao_json_obj_get(pstSecond, "scope_value"),
            "global row omits scope_value key (100% backward compatible)");
      CHECK('\0' != dao_st_jstr(pstSecond, "id")[0], "active_redlines[1].id non-empty");
      CHECK('\0' != dao_st_jstr(pstSecond, "date")[0], "active_redlines[1].date non-empty");
      CHECK('\0' != dao_st_jstr(pstSecond, "content")[0], "active_redlines[1].content non-empty");
    }
    u64Total = 0u;
    CHECK((DM_TRUE == dao_st_ju64(pstRes, "redline_total", &u64Total)) && (2u == u64Total),
          "redline_total == 2");
    CHECK(DM_FALSE == dao_st_jbool(pstRes, "redline_truncated", DM_TRUE),
          "redline_truncated == false");
    dao_json_free(pstRes);
  }

  /* 4b) 无匹配本期红线的 episode=P4：仅收到全局红线 1 条 */
  CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "post", "dev-worker", "dao_start_task",
                                   "{\"episode\":\"P4\",\"subtask\":\"rl_p4\","
                                   "\"goal\":\"verify P4 global-only active_redlines\","
                                   "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                   &pstRes, &stErr),
        "P4 start-task global-only ok");
  {
    const dao_json_st *pstArr = dao_json_obj_get(pstRes, "active_redlines");
    CHECK((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (1u == pstArr->u.stArr.uLen),
          "P4 active_redlines len == 1 (global only)");
    if ((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (1u == pstArr->u.stArr.uLen))
    {
      CHECK(0 == strcmp(dao_st_jstr(pstArr->u.stArr.ppstItems[0], "scope"),
                        "\xe5\x85\xa8\xe5\xb1\x80"),
            "P4 active_redlines[0].scope == global");
    }
    u64Total = 0u;
    CHECK((DM_TRUE == dao_st_ju64(pstRes, "redline_total", &u64Total)) && (1u == u64Total),
          "P4 redline_total == 1");
  }
  dao_json_free(pstRes);

  /* 5) 再补 11 条全局红线（累计 12 全局 + 1 条 P3 本期 = 13）：本期必置顶防挤出，redline_total=13, truncated=true */
  for (uI = 2u; uI <= 12u; uI++)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"action\":\"\xe8\xae\xb0\xe5\xbd\x95\","
        "\"content\":\"global contract item %02u\","
        "\"quote\":\"RL-%02u must preserve structured trace id and status code\","
        "\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\"}",
        (unsigned)uI, (unsigned)uI);
    CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "director",
                                     "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7\xe7\xbb\x9f\xe7\xad\xb9",
                                     "dao_settled", stArgs.pcData, &pstRes, &stErr),
          "record extra global redline ok");
    dao_json_free(pstRes);
  }

  CHECK(DAO_ERR_OK == dao__rd_call(pstCtx, "post", "architect-client", "dao_start_task",
                                   "{\"episode\":\"P3\",\"subtask\":\"rl_cap\","
                                   "\"goal\":\"verify 12 global + 1 P3 priority cap\","
                                   "\"kind\":\"\xe5\x88\x9b\xe6\x96\xb0\"}",
                                   &pstRes, &stErr),
        "architect-client start-task with 12 global + 1 P3 redlines ok");
  CHECK(DM_FALSE == dao__has_role_drift(pstRes), "architect-client no ROLE_DRIFT");
  {
    const dao_json_st *pstArr = dao_json_obj_get(pstRes, "active_redlines");
    CHECK((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (10u == pstArr->u.stArr.uLen),
          "active_redlines capped at 10 when 13 active (12 global + 1 P3)");
    if ((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (10u == pstArr->u.stArr.uLen))
    {
      CHECK(0 == strcmp(dao_st_jstr(pstArr->u.stArr.ppstItems[0], "scope"),
                        "\xe6\x9c\xac\xe6\x9c\x9f"),
            "active_redlines[0] is P3 episode redline (not crowded out by 12 globals)");
      CHECK(0 == strcmp(dao_st_jstr(pstArr->u.stArr.ppstItems[0], "scope_value"), "P3"),
            "active_redlines[0].scope_value == P3");
      CHECK(NULL != strstr(dao_st_jstr(pstArr->u.stArr.ppstItems[1], "quote"), "RL-12"),
            "active_redlines[1] is newest global RL-12");
      CHECK(NULL != strstr(dao_st_jstr(pstArr->u.stArr.ppstItems[9], "quote"), "RL-04"),
            "active_redlines[9] is 9th newest global RL-04");
    }
    u64Total = 0u;
    CHECK((DM_TRUE == dao_st_ju64(pstRes, "redline_total", &u64Total)) && (13u == u64Total),
          "redline_total == 13");
    CHECK(DM_TRUE == dao_st_jbool(pstRes, "redline_truncated", DM_FALSE),
          "redline_truncated == true");
  }
  dao_json_free(pstRes);

  /* 6) 直接单测同 id 去重与 pcEpisode=NULL 守卫（零内存泄漏） */
  {
    dao_settled_st astDup[3];
    dao_state_st stFakeState;
    dao_call_ctx_st stFakeCall;
    dao_json_st *pstOut = NULL;
    const dao_json_st *pstArr = NULL;

    memset(astDup, 0, sizeof(astDup));
    memset(&stFakeState, 0, sizeof(stFakeState));
    memset(&stFakeCall, 0, sizeof(stFakeCall));

    astDup[0].pcId = (char *)"S-GLB-002";
    astDup[0].pcDate = (char *)"2026-12-28";
    astDup[0].pcScope = (char *)"\xe5\x85\xa8\xe5\xb1\x80";
    astDup[0].pcQuote = (char *)"global distinct quote";
    astDup[0].pcContent = (char *)"global distinct";

    astDup[1].pcId = (char *)"S-DUP-001";
    astDup[1].pcDate = (char *)"2026-12-28";
    astDup[1].pcScope = (char *)"\xe5\x85\xa8\xe5\xb1\x80";
    astDup[1].pcQuote = (char *)"dup global quote";
    astDup[1].pcContent = (char *)"dup global";

    astDup[2].pcId = (char *)"S-DUP-001";
    astDup[2].pcDate = (char *)"2026-12-28";
    astDup[2].pcScope = (char *)"\xe6\x9c\xac\xe6\x9c\x9f";
    astDup[2].pcScopeValue = (char *)"EP-DUP";
    astDup[2].pcQuote = (char *)"dup episode quote";
    astDup[2].pcContent = (char *)"dup episode";

    stFakeState.pstSettled = astDup;
    stFakeState.uSettledLen = 3u;
    stFakeCall.pstState = &stFakeState;

    pstOut = dao_json_new_obj();
    dao_gate_attach_role_drift_start_ex(&stFakeCall, "post", "EP-DUP", pstOut);
    pstArr = dao_json_obj_get(pstOut, "active_redlines");
    CHECK((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (2u == pstArr->u.stArr.uLen),
          "dedup by id: S-DUP-001 emitted once + S-GLB-002 == 2");
    if ((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (2u == pstArr->u.stArr.uLen))
    {
      CHECK(0 == strcmp(dao_st_jstr(pstArr->u.stArr.ppstItems[0], "id"), "S-DUP-001"),
            "dedup keeps pass-1 episode S-DUP-001 first");
      CHECK(0 == strcmp(dao_st_jstr(pstArr->u.stArr.ppstItems[1], "id"), "S-GLB-002"),
            "dedup skips duplicate global S-DUP-001 and emits S-GLB-002");
    }
    u64Total = 0u;
    CHECK((DM_TRUE == dao_st_ju64(pstOut, "redline_total", &u64Total)) && (2u == u64Total),
          "dedup redline_total == 2");
    dao_json_free(pstOut);

    /* pcEpisode=NULL via 3-arg wrapper: emits ONLY global rows, skips episode rows */
    pstOut = dao_json_new_obj();
    dao_gate_attach_role_drift_start(&stFakeCall, "post", pstOut);
    pstArr = dao_json_obj_get(pstOut, "active_redlines");
    CHECK((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (2u == pstArr->u.stArr.uLen),
          "NULL episode guard emits global rows only (len == 2)");
    if ((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (2u == pstArr->u.stArr.uLen))
    {
      CHECK(0 == strcmp(dao_st_jstr(pstArr->u.stArr.ppstItems[0], "scope"),
                        "\xe5\x85\xa8\xe5\xb1\x80"),
            "NULL episode [0] is global");
      CHECK(0 == strcmp(dao_st_jstr(pstArr->u.stArr.ppstItems[1], "scope"),
                        "\xe5\x85\xa8\xe5\xb1\x80"),
            "NULL episode [1] is global");
    }
    dao_json_free(pstOut);

    dao_gate_attach_role_drift_start_ex(NULL, NULL, NULL, NULL);
  }

  dao_sb_free(&stRevokeId);
  dao_sb_free(&stArgs);
  dao_ctx_free(pstCtx);
  return;
}

int main(void)
{
  dao_sb_st stTmp;

  dao_mem_init();
  dao_sb_init(&stTmp);

  dao__rd_mk_tmp("role_drift", &stTmp);
  test_role_drift_gate(stTmp.pcData);
  (void)dm_fs_rm_rf(stTmp.pcData);

  dao__rd_mk_tmp("domain_exempt", &stTmp);
  test_domain_architect_exemption(stTmp.pcData);
  (void)dm_fs_rm_rf(stTmp.pcData);

  dao__rd_mk_tmp("active_redlines", &stTmp);
  test_active_redlines_gate(stTmp.pcData);
  (void)dm_fs_rm_rf(stTmp.pcData);

  dao_sb_free(&stTmp);

  printf("test_dao_role_drift: pass=%d fail=%d\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
