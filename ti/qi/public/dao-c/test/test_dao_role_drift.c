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

int main(void)
{
  dao_sb_st stTmp;

  dao_mem_init();
  dao_sb_init(&stTmp);
  dao__rd_mk_tmp("role_drift", &stTmp);
  test_role_drift_gate(stTmp.pcData);
  (void)dm_fs_rm_rf(stTmp.pcData);
  dao_sb_free(&stTmp);

  printf("test_dao_role_drift: pass=%d fail=%d\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
