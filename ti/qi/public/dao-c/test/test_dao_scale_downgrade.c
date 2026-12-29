/**
 ******************************************************************************
 * @file    test_dao_scale_downgrade.c
 * @author  dao
 * @version 0.2.1
 * @brief   DAO-119 C11 引擎防降档门禁、5 重防伪凭证、CLI/MCP/HTTP 路由与 M3 回归测试：
 *          TC-119-01..12 全量自动化验收矩阵。
 ******************************************************************************
 */

#include "dao_internal.h"
#include "engine/dao_engine_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <signal.h> /* SIGTERM */
#include <stdio.h>  /* fprintf / printf / snprintf */
#include <stdlib.h> /* strtol */
#include <string.h> /* memcpy / memset / strchr / strcmp / strlen / strstr */

static int g_iPass = 0;
static int g_iFail = 0;

#define SD_CHECK(cond, msg)                                                                        \
  do                                                                                               \
  {                                                                                                \
    if (cond)                                                                                      \
    {                                                                                              \
      g_iPass++;                                                                                   \
    }                                                                                              \
    else                                                                                           \
    {                                                                                              \
      g_iFail++;                                                                                   \
      (void)fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg));                      \
    }                                                                                              \
  } while (0)

/* ==========================================================================
 * 通用测试夹具与环境清理
 * ========================================================================== */

static void sd__unset_probe_env(void)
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

static bool_t sd__find_bin(dm_in const char *pcSelf, dm_out dao_sb_st *pstOut)
{
  char acEnv[1024];
  const char *pcSep = NULL;

  dao_sb_clear(pstOut);
  if ((DM_OK == dao_plat_getenv("DAO_TEST_BIN_PATH", acEnv, sizeof(acEnv))) &&
      (DM_TRUE == dao_plat_path_is_file(acEnv)))
  {
    (void)dao_sb_append(pstOut, acEnv);
    return DM_TRUE;
  }
  if (NULL != pcSelf)
  {
    pcSep = dao_path_last_sep(pcSelf);
    if ((NULL != pcSep) && (pcSep > pcSelf))
    {
      (void)dao_sb_append_n(pstOut, pcSelf, (size_t)(pcSep - pcSelf));
      (void)dao_sb_append(pstOut, "/dao.exe");
      if (DM_TRUE == dao_plat_path_is_file(pstOut->pcData))
      {
        return DM_TRUE;
      }
      dao_sb_clear(pstOut);
      (void)dao_sb_append_n(pstOut, pcSelf, (size_t)(pcSep - pcSelf));
      (void)dao_sb_append(pstOut, "/dao");
      if (DM_TRUE == dao_plat_path_is_file(pstOut->pcData))
      {
        return DM_TRUE;
      }
      dao_sb_clear(pstOut);
    }
  }
  return DM_FALSE;
}

static void sd__make_tmp_dir(dm_in const char *pcTag, dm_out dao_sb_st *pstOut)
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
  (void)dao_sb_appendf(pstOut, "%s/dao_sd_%s_%d_%u", acTmp, pcTag, (int)iPid, (unsigned)u32Rand);
  dao_path_norm_slashes(pstOut->pcData);
  (void)dm_fs_mkdir_p(pstOut->pcData, 0755);
  return;
}

static void sd__write_file(dm_in const char *pcRoot, dm_in const char *pcRel,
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
  (void)dm_fs_write_atomic(stPath.pcData, pcContent, strlen(pcContent), 0644);
  dao_sb_free(&stPath);
  return;
}

static void sd__append_line(dm_in const char *pcPath, dm_in const char *pcLine)
{
  FILE *pf = fopen(pcPath, "ab");
  if (NULL != pf)
  {
    (void)fwrite(pcLine, 1u, strlen(pcLine), pf);
    (void)fwrite("\n", 1u, 1u, pf);
    (void)fclose(pf);
  }
  return;
}

static void sd__seed_repo(dm_in const char *pcRoot)
{
  sd__write_file(pcRoot, "ti/config.toml",
                 "schema = 1\n"
                 "[storage]\n"
                 "git_commit = false\n"
                 "[gate]\n"
                 "episode_pattern = \"\"\n"
                 "require_artifacts_stages = [\"S4\", \"U2\", \"\xe5\x81\x9a\"]\n"
                 "[context_health]\n"
                 "block_red_start = false\n");

  sd__write_file(pcRoot, "ti/dao/public/dao-ti-base.md",
                 "---\n"
                 "id: dao-ti-base\n"
                 "layer: \xe9\x81\x93\n"
                 "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
                 "title: \xe5\x9f\xba\xe7\xa1\x80\xe9\x81\x93\xe5\x8d\xa1\n"
                 "parent: []\n"
                 "uses: []\n"
                 "use_when: \xe9\x80\x9a\xe7\x94\xa8\n"
                 "not_when: \xe6\x97\xa0\n"
                 "problem_types: [\xe6\xb5\x8b\xe8\xaf\x95]\n"
                 "preconditions:\n"
                 "  - \xe5\xb0\xb1\xe7\xbb\xaa\n"
                 "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
                 "version: 1\n"
                 "---\n"
                 "# \xe5\x9f\xba\xe7\xa1\x80\xe9\x81\x93\xe5\x8d\xa1\n\n"
                 "## \xe5\x8e\x9f\xe5\x88\x99\n\n\xe7\xae\x80\xe6\x98\x8e\xe3\x80\x82\n\n"
                 "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n\n1. \xe7\xa1\xae\xe8\xae\xa4\n");

  sd__write_file(pcRoot, "yong/code-flow/config.toml",
                 "schema = 1\n"
                 "[gate]\n"
                 "episode_pattern = \"\"\n"
                 "require_artifacts_stages = [\"S4\", \"\xe5\x81\x9a\"]\n"
                 "[context_health]\n"
                 "block_red_start = false\n");

  sd__write_file(pcRoot, "yong/code-flow/dao/public/dao-sd.md",
                 "---\n"
                 "id: dao-sd\n"
                 "layer: \xe9\x81\x93\n"
                 "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
                 "title: \xe7\xa0\x94\xe5\x8f\x91\xe9\x81\x93\xe5\x8d\xa1\n"
                 "parent: []\n"
                 "uses: []\n"
                 "use_when: \xe9\x80\x9a\xe7\x94\xa8\n"
                 "not_when: \xe6\x97\xa0\n"
                 "problem_types: [\xe6\xb5\x8b\xe8\xaf\x95]\n"
                 "preconditions:\n"
                 "  - \xe5\xb0\xb1\xe7\xbb\xaa\n"
                 "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
                 "version: 1\n"
                 "---\n"
                 "# \xe7\xa0\x94\xe5\x8f\x91\xe9\x81\x93\xe5\x8d\xa1\n\n"
                 "## \xe5\x8e\x9f\xe5\x88\x99\n\n\xe7\xae\x80\xe6\x98\x8e\xe3\x80\x82\n\n"
                 "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n\n1. \xe7\xa1\xae\xe8\xae\xa4\n");

  sd__write_file(pcRoot, "yong/code-flow/fa/public/fa-sd.md",
                 "---\n"
                 "id: fa-sd\n"
                 "layer: \xe6\xb3\x95\n"
                 "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
                 "title: \xe7\xa0\x94\xe5\x8f\x91\xe6\xb3\x95\xe5\x8d\xa1\n"
                 "parent: [dao-sd]\n"
                 "uses: []\n"
                 "use_when: \xe9\x80\x9a\xe7\x94\xa8\n"
                 "not_when: \xe6\x97\xa0\n"
                 "problem_types: [\xe6\xb5\x8b\xe8\xaf\x95]\n"
                 "preconditions:\n"
                 "  - \xe5\xb0\xb1\xe7\xbb\xaa\n"
                 "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
                 "version: 1\n"
                 "---\n"
                 "# \xe7\xa0\x94\xe5\x8f\x91\xe6\xb3\x95\xe5\x8d\xa1\n\n"
                 "## \xe5\x8e\x9f\xe5\x88\x99\n\n\xe7\xae\x80\xe6\x98\x8e\xe3\x80\x82\n\n"
                 "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n\n1. \xe7\xa1\xae\xe8\xae\xa4\n");

  sd__write_file(pcRoot, "yong/code-flow/shu/public/shu-sd.md",
                 "---\n"
                 "id: shu-sd\n"
                 "layer: \xe6\x9c\xaf\n"
                 "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
                 "title: \xe7\xa0\x94\xe5\x8f\x91\xe6\x9c\xaf\xe5\x8d\xa1\n"
                 "parent: [fa-sd]\n"
                 "uses: []\n"
                 "use_when: \xe9\x80\x9a\xe7\x94\xa8\n"
                 "not_when: \xe6\x97\xa0\n"
                 "problem_types: [\xe6\xb5\x8b\xe8\xaf\x95]\n"
                 "preconditions:\n"
                 "  - \xe5\xb0\xb1\xe7\xbb\xaa\n"
                 "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
                 "version: 1\n"
                 "---\n"
                 "# \xe7\xa0\x94\xe5\x8f\x91\xe6\x9c\xaf\xe5\x8d\xa1\n\n"
                 "## \xe5\x8e\x9f\xe5\x88\x99\n\n\xe7\xae\x80\xe6\x98\x8e\xe3\x80\x82\n\n"
                 "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n\n1. \xe7\xa1\xae\xe8\xae\xa4\n");

  sd__write_file(pcRoot, "yong/code-flow/qi/public/qi-sd.md",
                 "---\n"
                 "id: qi-sd\n"
                 "layer: \xe5\x99\xa8\n"
                 "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
                 "title: \xe7\xa0\x94\xe5\x8f\x91\xe5\x99\xa8\xe5\x8d\xa1\n"
                 "parent: [shu-sd]\n"
                 "uses: []\n"
                 "use_when: \xe9\x80\x9a\xe7\x94\xa8\n"
                 "not_when: \xe6\x97\xa0\n"
                 "problem_types: [\xe6\xb5\x8b\xe8\xaf\x95]\n"
                 "preconditions:\n"
                 "  - \xe5\xb0\xb1\xe7\xbb\xaa\n"
                 "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
                 "version: 1\n"
                 "---\n"
                 "# \xe7\xa0\x94\xe5\x8f\x91\xe5\x99\xa8\xe5\x8d\xa1\n\n"
                 "## \xe5\x8e\x9f\xe5\x88\x99\n\n\xe7\xae\x80\xe6\x98\x8e\xe3\x80\x82\n\n"
                 "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n\n1. \xe7\xa1\xae\xe8\xae\xa4\n");

  sd__write_file(pcRoot, "docs/lld.md", "# Frozen LLD\nDesign specification content.\n");
  sd__write_file(pcRoot, "out/result.txt", "verified output artifact\n");
  return;
}

static dao_actor_st sd__actor(dm_in dao_role_et eRole, dm_in const char *pcName)
{
  dao_actor_st stA;
  memset(&stA, 0, sizeof(stA));
  stA.eRole = eRole;
  stA.pcName = (char *)pcName;
  stA.pcPlatform = "cli";
  return stA;
}

static dao_err_code_et sd__call(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstActor,
                                dm_in const char *pcTool, dm_in const char *pcArgsJson,
                                dm_out dao_sb_st *pstOut, dm_out dao_error_st *pstErr)
{
  dao_call_req_st stReq;

  dao_sb_clear(pstOut);
  dao_err_clear(pstErr);
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = pstActor;
  stReq.pcTool = pcTool;
  stReq.pcArgsJson = pcArgsJson;
  return dao_call(&stReq, pstOut, pstErr);
}

static bool_t sd__json_get_str(dm_in const char *pcJson, dm_in const char *pcKey,
                               dm_out char *pcBuf, dm_in size_t uBufSz)
{
  dao_json_st *pstJ = NULL;
  dao_error_st stErr;
  const dao_json_st *pstV = NULL;

  pcBuf[0] = '\0';
  dao_err_clear(&stErr);
  if (DAO_ERR_OK != dao_json_parse(pcJson, &pstJ, &stErr))
  {
    return DM_FALSE;
  }
  pstV = dao_json_obj_get(pstJ, pcKey);
  if (NULL == pstV)
  {
    const dao_json_st *pstData = dao_json_obj_get(pstJ, "data");
    if (NULL != pstData)
    {
      pstV = dao_json_obj_get(pstData, pcKey);
    }
  }
  if (NULL == pstV)
  {
    const dao_json_st *pstRes = dao_json_obj_get(pstJ, "result");
    if (NULL != pstRes)
    {
      pstV = dao_json_obj_get(pstRes, pcKey);
    }
  }
  if ((NULL != pstV) && (DAO_JSON_STR == pstV->eType) && (NULL != pstV->u.pcStr))
  {
    (void)snprintf(pcBuf, uBufSz, "%s", pstV->u.pcStr);
    dao_json_free(pstJ);
    return DM_TRUE;
  }
  dao_json_free(pstJ);
  return DM_FALSE;
}

static void sd__finish_task(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstActor,
                            dm_in const char *pcTaskId, dm_in const char *pcOutPath)
{
  static const char *const s_apcCards[4] = {"dao-sd", "fa-sd", "shu-sd", "qi-sd"};
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uI = 0u;

  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);

  for (uI = 0u; uI < 4u; uI++)
  {
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"id\":\"%s\"}", pcTaskId, s_apcCards[uI]);
    (void)sd__call(pstCtx, pstActor, "dao_view", stArgs.pcData, &stOut, &stErr);
  }
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"cards\":[\"dao-sd\",\"fa-sd\",\"shu-sd\",\"qi-sd\"],"
      "\"reason\":\"test chain\"}",
      pcTaskId);
  eRc = sd__call(pstCtx, pstActor, "dao_select_chain", stArgs.pcData, &stOut, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    (void)fprintf(stderr, "  helper select_chain err: %s\n", stErr.acMessage);
  }
  SD_CHECK(DAO_ERR_OK == eRc, "helper select_chain ok");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"result\":\"completed implementation cleanly\",\"effect\":5,"
      "\"achieved\":\"\xe8\xbe\xbe\xe5\x88\xb0\",\"evidence\":[\"%s\"],"
      "\"checklist\":{\"dao-sd\":[1],\"fa-sd\":[1],\"shu-sd\":[1],\"qi-sd\":[1]}}",
      pcTaskId, pcOutPath);
  eRc = sd__call(pstCtx, pstActor, "dao_backfill", stArgs.pcData, &stOut, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    (void)fprintf(stderr, "  helper backfill err: %s\n", stErr.acMessage);
  }
  SD_CHECK(DAO_ERR_OK == eRc, "helper backfill ok");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"task\":\"%s\",\"outputs\":[\"%s\"],\"coverage\":\"1/1\","
      "\"tier\":\"L1\",\"doubles\":\"none\"}",
      pcTaskId, pcOutPath);
  eRc = sd__call(pstCtx, pstActor, "dao_finish", stArgs.pcData, &stOut, &stErr);
  if (DAO_ERR_OK != eRc)
  {
    (void)fprintf(stderr, "  helper finish err: %s\n", stErr.acMessage);
  }
  SD_CHECK(DAO_ERR_OK == eRc, "helper finish ok");

  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  return;
}

/* ==========================================================================
 * TC-119-01 ~ TC-119-07: 核心 C11 引擎防降档门禁、自动继承、5 重防伪与轨迹对账
 * ========================================================================== */

static void sd__test_tc01_to_tc07(void)
{
  dao_sb_st stRoot;
  dao_sb_st stLld;
  dao_sb_st stOutFile;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_error_st stErr;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stPostA;
  dao_actor_st stPostB;
  dao_actor_st stDir;
  dao_actor_st stUser;
  dao_actor_st stQc;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acMedTask[96];
  char acLargeTask[96];
  char acOvTask[96];
  char acRevokedS[96];
  char acWrongEpS[96];
  char acGlobalS[96];
  char acNoMarkS[96];
  char acWrongAnchorS[96];
  char acValidS[96];
  char acValidZhS[96];

  dao_sb_init(&stRoot);
  dao_sb_init(&stLld);
  dao_sb_init(&stOutFile);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  dao_err_clear(&stErr);

  sd__make_tmp_dir("core", &stRoot);
  sd__seed_repo(stRoot.pcData);
  (void)dao_sb_appendf(&stLld, "%s/docs/lld.md", stRoot.pcData);
  (void)dao_sb_appendf(&stOutFile, "%s/out/result.txt", stRoot.pcData);

  stPostA = sd__actor(DAO_ROLE_POST, "dev-a");
  stPostB = sd__actor(DAO_ROLE_POST, "dev-b");
  stDir = sd__actor(DAO_ROLE_DIRECTOR, "director-1");
  stUser = sd__actor(DAO_ROLE_USER, "boss");
  stUser.bVerified = DM_TRUE;
  stQc = sd__actor(DAO_ROLE_QC, "qa-1");

  eRc = dao_ctx_open(stRoot.pcData, "code-flow", &pstCtx, &stErr);
  SD_CHECK((DAO_ERR_OK == eRc) && (NULL != pstCtx), "TC-119 ctx opened");
  if (NULL == pstCtx)
  {
    goto cleanup;
  }

  /* ---- TC-119-01: 真独立小活 0 误伤 ---- */
  eRc = sd__call(
      pstCtx, &stPostA, "dao_start_task",
      "{\"episode\":\"fix-701\",\"subtask\":\"tiny-fix\","
      "\"goal\":\"Fix a single typo in helper function\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"scale\":\"small\","
      "\"brief_design\":\"修改单处拼写错误并跑全量单测验证无回归\"}",
      &stOut, &stErr);
  SD_CHECK(DAO_ERR_OK == eRc, "TC-119-01 independent small task passes");
  SD_CHECK((NULL != stOut.pcData) && (NULL != strstr(stOut.pcData, "\"scale_downgrade\":false")),
           "TC-119-01 returns scale_downgrade=false");

  /* ---- TC-119-02: expected_scale=medium + scale=small 硬拦 ---- */
  eRc = sd__call(
      pstCtx, &stPostB, "dao_start_task",
      "{\"episode\":\"ep-exp-02\",\"subtask\":\"slice-exp\","
      "\"goal\":\"Attempt downgrade against expected_scale\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"expected_scale\":\"medium\",\"scale\":\"small\","
      "\"brief_design\":\"尝试绕过派单契约体量降为小活\"}",
      &stOut, &stErr);
  SD_CHECK(DAO_ERR_GATE == eRc, "TC-119-02 expected_scale downgrade returns DAO_ERR_GATE");
  SD_CHECK(NULL != strstr(stErr.acMessage, "SCALE_DOWNGRADE_BLOCKED"),
           "TC-119-02 error contains SCALE_DOWNGRADE_BLOCKED");
  SD_CHECK(NULL != strstr(stErr.acMessage, "source=expected_scale"),
           "TC-119-02 error contains source=expected_scale");
  SD_CHECK(NULL != strstr(stErr.acHint, "[SCALE_OVERRIDE=GRANTED]"),
           "TC-119-02 hint contains [SCALE_OVERRIDE=GRANTED]");
  SD_CHECK(NULL == strstr(stErr.acHint, "scale_override:"),
           "TC-119-02 hint does not contain stale scale_override:");

  /* invalid expected_scale -> DAO_ERR_ARGS */
  eRc = sd__call(
      pstCtx, &stPostB, "dao_start_task",
      "{\"episode\":\"ep-exp-02\",\"subtask\":\"slice-bad\","
      "\"goal\":\"Invalid expected_scale value\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"expected_scale\":\"huge\",\"scale\":\"small\","
      "\"brief_design\":\"非法体量字符串参数测试校验\"}",
      &stOut, &stErr);
  SD_CHECK(DAO_ERR_ARGS == eRc, "TC-119-02 invalid expected_scale returns DAO_ERR_ARGS");

  /* ---- TC-119-03: parent_task=<medium_T> + scale=small 硬拦 & 不存在 parent_task ---- */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-par-03\",\"subtask\":\"parent-med\","
      "\"goal\":\"Parent medium task for TC-119-03\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"scale\":\"medium\",\"design_artifacts\":[\"%s\"]}",
      stLld.pcData);
  eRc = sd__call(pstCtx, &stPostA, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK(DAO_ERR_OK == eRc, "TC-119-03 create parent medium task ok");
  SD_CHECK(DM_TRUE == sd__json_get_str(stOut.pcData, "task", acMedTask, sizeof(acMedTask)),
           "TC-119-03 extract parent task id");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-par-child\",\"subtask\":\"child-small\","
      "\"goal\":\"Child tries downgrade against parent_task\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"parent_task\":\"%s\",\"scale\":\"small\","
      "\"brief_design\":\"子切片尝试无凭证降档为小活测试\"}",
      acMedTask);
  eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK(DAO_ERR_GATE == eRc, "TC-119-03 parent_task downgrade blocked");
  SD_CHECK(NULL != strstr(stErr.acMessage, "SCALE_DOWNGRADE_BLOCKED"),
           "TC-119-03 error contains SCALE_DOWNGRADE_BLOCKED");
  SD_CHECK(NULL != strstr(stErr.acMessage, "source=parent_task"),
           "TC-119-03 error contains source=parent_task");

  eRc = sd__call(
      pstCtx, &stPostB, "dao_start_task",
      "{\"episode\":\"ep-par-child\",\"subtask\":\"child-missing-parent\","
      "\"goal\":\"Nonexistent parent_task check\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"parent_task\":\"T-NONEXISTENT-999\",\"scale\":\"small\","
      "\"brief_design\":\"不存在的父任务应当返回未找到\"}",
      &stOut, &stErr);
  SD_CHECK(DAO_ERR_NOT_FOUND == eRc, "TC-119-03 nonexistent parent_task returns DAO_ERR_NOT_FOUND");

  /* ---- TC-119-04: rework_of=<large_T> 降 small/medium 均拦 & 省 scale 继承 large ---- */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-rw-04\",\"subtask\":\"root-large\","
      "\"goal\":\"Large task root for rework check\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"scale\":\"large\",\"design_artifacts\":[\"%s\"]}",
      stLld.pcData);
  eRc = sd__call(pstCtx, &stPostA, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK(DAO_ERR_OK == eRc, "TC-119-04 create large task ok");
  SD_CHECK(DM_TRUE == sd__json_get_str(stOut.pcData, "task", acLargeTask, sizeof(acLargeTask)),
           "TC-119-04 extract large task id");
  sd__finish_task(pstCtx, &stPostA, acLargeTask, stOutFile.pcData);

  /* 4.1 rework_of=<large_T> + scale=small -> blocked */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-rw-04\",\"subtask\":\"rw-small\","
      "\"goal\":\"Rework large as small\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"rework_of\":\"%s\",\"scale\":\"small\","
      "\"brief_design\":\"大任务返工偷降小活应当被拦截\"}",
      acLargeTask);
  eRc = sd__call(pstCtx, &stPostA, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "SCALE_DOWNGRADE_BLOCKED")) &&
               (NULL != strstr(stErr.acMessage, "source=rework_of")),
           "TC-119-04 rework_of large->small blocked (source=rework_of)");

  /* 4.2 rework_of=<large_T> + scale=medium -> blocked */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-rw-04\",\"subtask\":\"rw-med\","
      "\"goal\":\"Rework large as medium\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"rework_of\":\"%s\",\"scale\":\"medium\"}",
      acLargeTask);
  eRc = sd__call(pstCtx, &stPostA, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "SCALE_DOWNGRADE_BLOCKED")) &&
               (NULL != strstr(stErr.acMessage, "source=rework_of")),
           "TC-119-04 rework_of large->medium blocked (source=rework_of)");

  /* 4.3 rework_of=<large_T> omit scale + lane=light -> inherits large -> DAO_ERR_ARGS */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-rw-04\",\"subtask\":\"rw-omit-light\","
      "\"goal\":\"Rework large omit scale with light lane\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"rework_of\":\"%s\",\"lane\":\"light\"}",
      acLargeTask);
  eRc = sd__call(pstCtx, &stPostA, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_ARGS == eRc) && (NULL != strstr(stErr.acMessage, "scale=large")),
           "TC-119-04 rework_of large omit scale + lane=light triggers DAO_ERR_ARGS");

  /* 4.4 rework_of=<large_T> omit scale (standard lane) -> inherits scale=large */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-rw-04\",\"subtask\":\"rw-omit-ok\","
      "\"goal\":\"Rework large omit scale standard lane\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"rework_of\":\"%s\"}",
      acLargeTask);
  eRc = sd__call(pstCtx, &stPostA, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"scale\":\"large\"")),
           "TC-119-04 rework_of large omit scale auto-inherits scale=large");

  /* ---- TC-119-05: 同 episode 全门禁历史最高体量扫描 ---- */
  /* 5.1 ep-hist-med has default-scale (medium) task -> S4 scale=small blocked */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-hist-med\",\"subtask\":\"hist-m1\","
      "\"goal\":\"Default medium task in episode\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"design_artifacts\":[\"%s\"]}",
      stLld.pcData);
  eRc = sd__call(pstCtx, &stPostA, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK(DAO_ERR_OK == eRc, "TC-119-05 seed default-medium task ok");

  eRc = sd__call(
      pstCtx, &stPostB, "dao_start_task",
      "{\"episode\":\"ep-hist-med\",\"subtask\":\"hist-s1\","
      "\"goal\":\"Same episode small downgrade\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"scale\":\"small\",\"brief_design\":\"同目录期次已有中活偷降小活\"}",
      &stOut, &stErr);
  SD_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "SCALE_DOWNGRADE_BLOCKED")) &&
               (NULL != strstr(stErr.acMessage, "source=episode_history")),
           "TC-119-05 episode_history medium->small blocked");

  /* 5.2 ep-hist-large has large task -> S4 scale=medium blocked, omit scale + light blocked */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-hist-large\",\"subtask\":\"hist-l1\","
      "\"goal\":\"Large task in episode\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"scale\":\"large\",\"design_artifacts\":[\"%s\"]}",
      stLld.pcData);
  eRc = sd__call(pstCtx, &stPostA, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK(DAO_ERR_OK == eRc, "TC-119-05 seed large task ok");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-hist-large\",\"subtask\":\"hist-l-to-m\","
      "\"goal\":\"Same episode large->medium downgrade\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"scale\":\"medium\",\"design_artifacts\":[\"%s\"]}",
      stLld.pcData);
  eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "SCALE_DOWNGRADE_BLOCKED")) &&
               (NULL != strstr(stErr.acMessage, "source=episode_history")),
           "TC-119-05 episode_history large->medium blocked");

  /* 5.3 omit scale + lane=light -> inherits large -> DAO_ERR_ARGS */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-hist-large\",\"subtask\":\"hist-l-omit-light\","
      "\"goal\":\"Same episode omit scale + light\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"lane\":\"light\",\"design_artifacts\":[\"%s\"]}",
      stLld.pcData);
  eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_ARGS == eRc) && (NULL != strstr(stErr.acMessage, "scale=large")),
           "TC-119-05 episode_history large omit scale + lane=light triggers DAO_ERR_ARGS");

  /* 5.3b omit scale + standard lane -> auto-inherits large */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-hist-large\",\"subtask\":\"hist-l-omit-ok\","
      "\"goal\":\"Same episode omit scale inherits large\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"design_artifacts\":[\"%s\"]}",
      stLld.pcData);
  eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"scale\":\"large\"")),
           "TC-119-05 episode_history large omit scale auto-inherits scale=large");

  /* 5.4 non-gated stage S3 in large episode passes + abandoned prior medium task ignored */
  eRc = sd__call(
      pstCtx, &stQc, "dao_start_task",
      "{\"episode\":\"ep-hist-large\",\"subtask\":\"s3-readonly\","
      "\"goal\":\"Non-gated S3 review in large episode\",\"kind\":\"固定\",\"stage\":\"S3\","
      "\"scale\":\"small\"}",
      &stOut, &stErr);
  SD_CHECK(DAO_ERR_OK == eRc, "TC-119-05 non-gated stage S3 passes without episode_history block");

  {
    char acAbTask[96];
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-hist-ab\",\"subtask\":\"ab-med\","
        "\"goal\":\"Task to be abandoned\",\"kind\":\"固定\",\"stage\":\"S4\","
        "\"scale\":\"medium\",\"design_artifacts\":[\"%s\"]}",
        stLld.pcData);
    eRc = sd__call(pstCtx, &stPostA, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    SD_CHECK(DAO_ERR_OK == eRc, "TC-119-05 seed task for abandon ok");
    SD_CHECK(DM_TRUE == sd__json_get_str(stOut.pcData, "task", acAbTask, sizeof(acAbTask)),
             "TC-119-05 extract ab task id");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\",\"reason\":\"superseded\"}", acAbTask);
    eRc = sd__call(pstCtx, &stPostA, "dao_abandon", stArgs.pcData, &stOut, &stErr);
    SD_CHECK(DAO_ERR_OK == eRc, "TC-119-05 abandon medium task ok");

    eRc = sd__call(
        pstCtx, &stPostB, "dao_start_task",
        "{\"episode\":\"ep-hist-ab\",\"subtask\":\"after-ab-small\","
        "\"goal\":\"Small task after abandoned medium\",\"kind\":\"固定\",\"stage\":\"S4\","
        "\"scale\":\"small\",\"brief_design\":\"前序已废弃不影响新开小活放行\"}",
        &stOut, &stErr);
    SD_CHECK(DAO_ERR_OK == eRc, "TC-119-05 abandoned medium task does not block small task");
  }

  /* ---- TC-119-06: scale_override_ref 五重防伪与绑定负例 (①..⑦) ---- */
  /* 6.1 nonexistent S-FAKE -> SCALE_OVERRIDE_REF_INVALID */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-ov-06\",\"subtask\":\"ov-fake\","
      "\"goal\":\"Fake override ref\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"parent_task\":\"%s\",\"scale\":\"small\",\"scale_override_ref\":\"S-FAKE-999\","
      "\"brief_design\":\"不存在的降档凭证必须被拒绝\"}",
      acMedTask);
  eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "SCALE_OVERRIDE_REF_INVALID")),
           "TC-119-06(1) nonexistent S-* -> SCALE_OVERRIDE_REF_INVALID");

  /* 6.2 revoked S-* -> SCALE_OVERRIDE_REF_INVALID */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-ov-06\","
      "\"content\":\"scale_override: %s -> small (will revoke)\","
      "\"quote\":\"先批准后撤回\"}",
      acMedTask);
  eRc = sd__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_OK == eRc) &&
               (DM_TRUE == sd__json_get_str(stOut.pcData, "settled", acRevokedS,
                                            sizeof(acRevokedS))),
           "TC-119-06(2) record settled for revoke ok");
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(&stArgs, "{\"action\":\"撤回\",\"settled\":\"%s\",\"note\":\"changed\"}",
                       acRevokedS);
  eRc = sd__call(pstCtx, &stUser, "dao_settled", stArgs.pcData, &stOut, &stErr);
  SD_CHECK(DAO_ERR_OK == eRc, "TC-119-06(2) revoke settled ok");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-ov-06\",\"subtask\":\"ov-revoked\","
      "\"goal\":\"Revoked override ref\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"parent_task\":\"%s\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
      "\"brief_design\":\"已撤回的降档凭证必须被拒绝\"}",
      acMedTask, acRevokedS);
  eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "SCALE_OVERRIDE_REF_INVALID")),
           "TC-119-06(2) revoked S-* -> SCALE_OVERRIDE_REF_INVALID");

  /* 6.3 cross-episode scope=本期 mismatch -> SCALE_OVERRIDE_REF_INVALID */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-other-99\","
      "\"content\":\"scale_override: %s -> small (other episode)\","
      "\"quote\":\"跨期既定\"}",
      acMedTask);
  eRc = sd__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_OK == eRc) &&
               (DM_TRUE == sd__json_get_str(stOut.pcData, "settled", acWrongEpS,
                                            sizeof(acWrongEpS))),
           "TC-119-06(3) record cross-episode settled ok");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-ov-06\",\"subtask\":\"ov-cross-ep\","
      "\"goal\":\"Cross-episode override ref\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"parent_task\":\"%s\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
      "\"brief_design\":\"跨期次凭证不可用于当前期次降档\"}",
      acMedTask, acWrongEpS);
  eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "SCALE_OVERRIDE_REF_INVALID")),
           "TC-119-06(3) cross-episode scope=本期 -> SCALE_OVERRIDE_REF_INVALID");

  /* 6.4 DAO_ROLE_POST forged settled_recorded in JSONL -> SCALE_OVERRIDE_REF_FORBIDDEN */
  {
    dao_sb_st stRecFile;
    dao_sb_st stForgeLine;
    dao_sb_init(&stRecFile);
    dao_sb_init(&stForgeLine);
    (void)dao_sb_appendf(&stRecFile, "%s/yong/code-flow/data/records/forged_post.jsonl",
                         stRoot.pcData);
    (void)dao_sb_appendf(
        &stForgeLine,
        "{\"id\":\"E-FORGED-01\",\"ts\":1797999999000,\"device\":\"forged_post\","
        "\"kind\":\"settled_recorded\","
        "\"actor\":{\"role\":\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"dev-forger\",\"platform\":\"cli\"},"
        "\"data\":{\"id\":\"S-POST-FORGED\",\"content\":\"scale_override: %s -> small\","
        "\"quote\":\"self forged\",\"scope\":\"\xe6\x9c\xac\xe6\x9c\x9f\","
        "\"scope_value\":\"ep-ov-06\",\"date\":\"2026-12-22\"}}",
        acMedTask);
    sd__append_line(stRecFile.pcData, stForgeLine.pcData);
    dao_sb_free(&stForgeLine);
    dao_sb_free(&stRecFile);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-ov-06\",\"subtask\":\"ov-post-forged\","
        "\"goal\":\"POST self-signed settled\",\"kind\":\"固定\",\"stage\":\"S4\","
        "\"parent_task\":\"%s\",\"scale\":\"small\",\"scale_override_ref\":\"S-POST-FORGED\","
        "\"brief_design\":\"一线自签降档凭证必须被权限硬拦\"}",
        acMedTask);
    eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    SD_CHECK((DAO_ERR_GATE == eRc) &&
                 (NULL != strstr(stErr.acMessage, "SCALE_OVERRIDE_REF_FORBIDDEN")),
             "TC-119-06(4) POST self-signed S-* -> SCALE_OVERRIDE_REF_FORBIDDEN");
  }

  /* 6.5 global director S-* -> SCALE_OVERRIDE_REF_INVALID */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"记录\",\"scope\":\"全局\","
      "\"content\":\"scale_override: %s -> small (global rule)\","
      "\"quote\":\"全局规矩不可冒充降档令\"}",
      acMedTask);
  eRc = sd__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_OK == eRc) &&
               (DM_TRUE == sd__json_get_str(stOut.pcData, "settled", acGlobalS, sizeof(acGlobalS))),
           "TC-119-06(5) record global settled ok");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-ov-06\",\"subtask\":\"ov-global\","
      "\"goal\":\"Global settled misuse\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"parent_task\":\"%s\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
      "\"brief_design\":\"全局既定事项严禁冒充当期降档令\"}",
      acMedTask, acGlobalS);
  eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "SCALE_OVERRIDE_REF_INVALID")),
           "TC-119-06(5) global director S-* rejected with SCALE_OVERRIDE_REF_INVALID");

  /* 6.6 same-episode director S-* missing scale_override/降档 marker -> SCALE_OVERRIDE_REF_UNBOUND */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-ov-06\","
      "\"content\":\"rework escalation approved for %s\","
      "\"quote\":\"批准返工但未提及降档\"}",
      acMedTask);
  eRc = sd__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_OK == eRc) &&
               (DM_TRUE == sd__json_get_str(stOut.pcData, "settled", acNoMarkS, sizeof(acNoMarkS))),
           "TC-119-06(6) record settled without marker ok");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-ov-06\",\"subtask\":\"ov-nomark\","
      "\"goal\":\"Settled missing downgrade marker\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"parent_task\":\"%s\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
      "\"brief_design\":\"缺少降档标记的同期凭证必须拒收\"}",
      acMedTask, acNoMarkS);
  eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "SCALE_OVERRIDE_REF_UNBOUND")),
           "TC-119-06(6) missing scale_override/降档 marker -> SCALE_OVERRIDE_REF_UNBOUND");

  /* 6.7 same-episode director S-* with scale_override but wrong target anchor -> UNBOUND */
  eRc = sd__call(
      pstCtx, &stDir, "dao_settled",
      "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-ov-06\","
      "\"content\":\"scale_override: T-OTHER-TASK-123 -> small (wrong target)\","
      "\"quote\":\"只批准另一个任务\"}",
      &stOut, &stErr);
  SD_CHECK((DAO_ERR_OK == eRc) &&
               (DM_TRUE == sd__json_get_str(stOut.pcData, "settled", acWrongAnchorS,
                                            sizeof(acWrongAnchorS))),
           "TC-119-06(7) record settled with wrong anchor ok");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-ov-06\",\"subtask\":\"ov-wrong-anchor\","
      "\"goal\":\"Settled wrong target anchor\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"parent_task\":\"%s\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
      "\"brief_design\":\"目标锚点不匹配的降档凭证必须拒收\"}",
      acMedTask, acWrongAnchorS);
  eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_GATE == eRc) && (NULL != strstr(stErr.acMessage, "SCALE_OVERRIDE_REF_UNBOUND")),
           "TC-119-06(7) mismatched target anchor -> SCALE_OVERRIDE_REF_UNBOUND");

  /* 6.7b sibling task-ID prefix collision (<acMedTask>-2 vs <acMedTask>) -> UNBOUND (R1-1) */
  {
    char acSibTaskS[96];
    char acSibEpS[96];
    char acExactPunctS[96];
    char acExactEosS[96];

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-ov-06\","
        "\"content\":\"scale_override: %s-2 -> small (sibling task only)\","
        "\"quote\":\"仅批准兄弟任务-2降档\"}",
        acMedTask);
    eRc = sd__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &stOut, &stErr);
    SD_CHECK((DAO_ERR_OK == eRc) &&
                 (DM_TRUE ==
                  sd__json_get_str(stOut.pcData, "settled", acSibTaskS, sizeof(acSibTaskS))),
             "TC-119-06(7b) record sibling task-ID settled ok");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-ov-06\",\"subtask\":\"ov-sib-task\","
        "\"goal\":\"Sibling task-ID prefix collision must fail\",\"kind\":\"固定\",\"stage\":\"S4\","
        "\"parent_task\":\"%s\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
        "\"brief_design\":\"兄弟任务ID前缀碰撞必须拒收测试\"}",
        acMedTask, acSibTaskS);
    eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    SD_CHECK((DAO_ERR_GATE == eRc) &&
                 (NULL != strstr(stErr.acMessage, "SCALE_OVERRIDE_REF_UNBOUND")),
             "TC-119-06(7b) sibling task-ID prefix collision (<T>-2 vs <T>) -> UNBOUND");

    /* 6.7c sibling episode-ID prefix collision (DAO-1190 vs DAO-119) -> UNBOUND (R1-1) */
    eRc = sd__call(
        pstCtx, &stDir, "dao_settled",
        "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"DAO-119\","
        "\"content\":\"scale_override: DAO-1190 -> small (other episode id)\","
        "\"quote\":\"期次ID前缀碰撞\"}",
        &stOut, &stErr);
    SD_CHECK((DAO_ERR_OK == eRc) &&
                 (DM_TRUE == sd__json_get_str(stOut.pcData, "settled", acSibEpS, sizeof(acSibEpS))),
             "TC-119-06(7c) record sibling episode-ID settled ok");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"DAO-119\",\"subtask\":\"ov-sib-ep\","
        "\"goal\":\"Sibling episode-ID prefix collision must fail\",\"kind\":\"固定\","
        "\"stage\":\"S4\",\"expected_scale\":\"medium\",\"scale\":\"small\","
        "\"scale_override_ref\":\"%s\","
        "\"brief_design\":\"期次ID前缀DAO-1190碰撞DAO-119必须拒收\"}",
        acSibEpS);
    eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    SD_CHECK((DAO_ERR_GATE == eRc) &&
                 (NULL != strstr(stErr.acMessage, "SCALE_OVERRIDE_REF_UNBOUND")),
             "TC-119-06(7c) sibling episode-ID prefix collision (DAO-1190 vs DAO-119) -> UNBOUND");

    /* 6.7d exact-target positive: sibling prefix followed by exact ID in punctuation -> PASS */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-ov-exact-punct\","
        "\"content\":\"[SCALE_OVERRIDE=GRANTED] ignore %s-2; allow (%s)!\","
        "\"quote\":\"精确词界标点包裹放行\"}",
        acMedTask, acMedTask);
    eRc = sd__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &stOut, &stErr);
    SD_CHECK((DAO_ERR_OK == eRc) &&
                 (DM_TRUE == sd__json_get_str(stOut.pcData, "settled", acExactPunctS,
                                              sizeof(acExactPunctS))),
             "TC-119-06(7d) record exact punctuation-bounded settled ok");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-ov-exact-punct\",\"subtask\":\"ov-exact-punct\","
        "\"goal\":\"Exact ID wrapped in punctuation passes\",\"kind\":\"固定\",\"stage\":\"S4\","
        "\"parent_task\":\"%s\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
        "\"brief_design\":\"标点包裹精确目标任务ID应放行\"}",
        acMedTask, acExactPunctS);
    eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    SD_CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"scale_downgrade\":true")),
             "TC-119-06(7d) exact task-ID after sibling prefix & in punctuation -> PASS");

    /* 6.7e exact-target positive: episode ID at exact end-of-string -> PASS */
    eRc = sd__call(
        pstCtx, &stDir, "dao_settled",
        "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"DAO-119\","
        "\"content\":\"[SCALE_OVERRIDE=GRANTED] approved for DAO-119\","
        "\"quote\":\"精确期次ID位于字符串末尾放行\"}",
        &stOut, &stErr);
    SD_CHECK((DAO_ERR_OK == eRc) &&
                 (DM_TRUE ==
                  sd__json_get_str(stOut.pcData, "settled", acExactEosS, sizeof(acExactEosS))),
             "TC-119-06(7e) record exact EOS episode settled ok");

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"DAO-119\",\"subtask\":\"ov-exact-eos\","
        "\"goal\":\"Exact episode ID at EOS passes\",\"kind\":\"固定\",\"stage\":\"S4\","
        "\"expected_scale\":\"medium\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
        "\"brief_design\":\"精确期次ID位于串尾应合法放行\"}",
        acExactEosS);
    eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    SD_CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"scale_downgrade\":true")),
             "TC-119-06(7e) exact episode-ID at end-of-string -> PASS");
  }

  /* ---- TC-119-07: 合法 5 重绑定 S-* 放行 + status/trace/trace_snapshot 全口径一致性 ---- */
  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-ov-07\","
      "\"content\":\"[SCALE_OVERRIDE=GRANTED] %s -> small (director approved isolated fix)\","
      "\"quote\":\"总监特批本期小修降档\"}",
      acMedTask);
  eRc = sd__call(pstCtx, &stDir, "dao_settled", stArgs.pcData, &stOut, &stErr);
  SD_CHECK((DAO_ERR_OK == eRc) &&
               (DM_TRUE == sd__json_get_str(stOut.pcData, "settled", acValidS, sizeof(acValidS))),
           "TC-119-07 record valid 5-check settled ok");

  dao_sb_clear(&stArgs);
  (void)dao_sb_appendf(
      &stArgs,
      "{\"episode\":\"ep-ov-07\",\"subtask\":\"ov-valid\","
      "\"goal\":\"Authorized scale downgrade\",\"kind\":\"固定\",\"stage\":\"S4\","
      "\"parent_task\":\"%s\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
      "\"brief_design\":\"已获总监本期降档特批凭证执行单点修\"}",
      acMedTask, acValidS);
  eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
  SD_CHECK(DAO_ERR_OK == eRc, "TC-119-07 authorized downgrade start_task passes");
  SD_CHECK(DM_TRUE == sd__json_get_str(stOut.pcData, "task", acOvTask, sizeof(acOvTask)),
           "TC-119-07 extract authorized downgrade task id");
  {
    dao_sb_st stExpectAlert;
    dao_sb_init(&stExpectAlert);
    (void)dao_sb_appendf(&stExpectAlert, "[SCALE_DOWNGRADE] medium->small via %s (source=parent_task)",
                         acValidS);

    SD_CHECK((NULL != strstr(stOut.pcData, "\"scale_downgrade\":true")) &&
                 (NULL != strstr(stOut.pcData, "\"scale_downgrade_warning\"")) &&
                 (NULL != strstr(stOut.pcData, stExpectAlert.pcData)),
             "TC-119-07 start_task returns scale_downgrade=true + scale_downgrade_warning");

    /* dao_status BEFORE finish -> task carries scale_downgrade + scale_downgrade_alert */
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acOvTask);
    eRc = sd__call(pstCtx, &stPostB, "dao_status", stArgs.pcData, &stOut, &stErr);
    SD_CHECK(DAO_ERR_OK == eRc, "TC-119-07 dao_status ok");
    SD_CHECK((NULL != strstr(stOut.pcData, "\"scale_downgrade\":true")) &&
                 (NULL != strstr(stOut.pcData, "\"scale_downgrade_alert\"")) &&
                 (NULL != strstr(stOut.pcData, stExpectAlert.pcData)),
             "TC-119-07 dao_status exposes scale_downgrade + matching scale_downgrade_alert");

    /* dao_trace BEFORE finish -> top-level & task both carry scale_downgrade_alert */
    eRc = sd__call(pstCtx, &stQc, "dao_trace", stArgs.pcData, &stOut, &stErr);
    SD_CHECK(DAO_ERR_OK == eRc, "TC-119-07 dao_trace before finish ok");
    {
      dao_json_st *pstJ = NULL;
      dao_error_st stPErr;
      dao_err_clear(&stPErr);
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stPErr))
      {
        const dao_json_st *pstTopFlag = dao_json_obj_get(pstJ, "scale_downgrade");
        const dao_json_st *pstTopAlert = dao_json_obj_get(pstJ, "scale_downgrade_alert");
        const dao_json_st *pstTaskObj = dao_json_obj_get(pstJ, "task");
        const dao_json_st *pstTaskAlert =
            (NULL != pstTaskObj) ? dao_json_obj_get(pstTaskObj, "scale_downgrade_alert") : NULL;
        SD_CHECK((NULL != pstTopFlag) && (DAO_JSON_BOOL == pstTopFlag->eType) &&
                     (DM_TRUE == pstTopFlag->u.bVal),
                 "TC-119-07 dao_trace top-level scale_downgrade=true before finish");
        SD_CHECK((NULL != pstTopAlert) && (DAO_JSON_STR == pstTopAlert->eType) &&
                     (0 == strcmp(pstTopAlert->u.pcStr, stExpectAlert.pcData)),
                 "TC-119-07 dao_trace top-level scale_downgrade_alert exact match");
        SD_CHECK((NULL != pstTaskAlert) && (DAO_JSON_STR == pstTaskAlert->eType) &&
                     (0 == strcmp(pstTaskAlert->u.pcStr, stExpectAlert.pcData)),
                 "TC-119-07 dao_trace task.scale_downgrade_alert matches top-level");
        dao_json_free(pstJ);
      }
      else
      {
        SD_CHECK(DM_FALSE, "TC-119-07 parse dao_trace before finish json");
      }
    }

    /* finish task and verify trace_snapshot + claim_vs_actual=MATCH */
    sd__finish_task(pstCtx, &stPostB, acOvTask, stOutFile.pcData);

    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(&stArgs, "{\"task\":\"%s\"}", acOvTask);
    eRc = sd__call(pstCtx, &stQc, "dao_trace", stArgs.pcData, &stOut, &stErr);
    SD_CHECK(DAO_ERR_OK == eRc, "TC-119-07 dao_trace after finish ok");
    {
      dao_json_st *pstJ = NULL;
      dao_error_st stPErr;
      dao_err_clear(&stPErr);
      if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stPErr))
      {
        const dao_json_st *pstSnap = dao_json_obj_get(pstJ, "trace_snapshot");
        const dao_json_st *pstScale =
            (NULL != pstSnap) ? dao_json_obj_get(pstSnap, "scale") : NULL;
        const dao_json_st *pstFlag =
            (NULL != pstSnap) ? dao_json_obj_get(pstSnap, "scale_downgrade") : NULL;
        const dao_json_st *pstFrom =
            (NULL != pstSnap) ? dao_json_obj_get(pstSnap, "scale_downgrade_from") : NULL;
        const dao_json_st *pstRef =
            (NULL != pstSnap) ? dao_json_obj_get(pstSnap, "scale_override_ref") : NULL;
        const dao_json_st *pstClaim =
            (NULL != pstSnap) ? dao_json_obj_get(pstSnap, "claim_vs_actual") : NULL;
        SD_CHECK((NULL != pstScale) && (DAO_JSON_STR == pstScale->eType) &&
                     (0 == strcmp(pstScale->u.pcStr, "small")),
                 "TC-119-07 trace_snapshot.scale == small");
        SD_CHECK((NULL != pstFlag) && (DAO_JSON_BOOL == pstFlag->eType) &&
                     (DM_TRUE == pstFlag->u.bVal),
                 "TC-119-07 trace_snapshot.scale_downgrade == true");
        SD_CHECK((NULL != pstFrom) && (DAO_JSON_STR == pstFrom->eType) &&
                     (0 == strcmp(pstFrom->u.pcStr, "medium")),
                 "TC-119-07 trace_snapshot.scale_downgrade_from == medium");
        SD_CHECK((NULL != pstRef) && (DAO_JSON_STR == pstRef->eType) &&
                     (0 == strcmp(pstRef->u.pcStr, acValidS)),
                 "TC-119-07 trace_snapshot.scale_override_ref matches S-*");
        SD_CHECK((NULL != pstClaim) && (DAO_JSON_STR == pstClaim->eType) &&
                     (0 == strcmp(pstClaim->u.pcStr, "MATCH")),
                 "TC-119-07 trace_snapshot.claim_vs_actual == MATCH");
        dao_json_free(pstJ);
      }
      else
      {
        SD_CHECK(DM_FALSE, "TC-119-07 parse dao_trace after finish json");
      }
    }
    dao_sb_free(&stExpectAlert);
  }

  /* DAO-144 A-3 (V-03): Chinese 降档 / bare scale_override / quote-only tag MUST fail; exact [SCALE_OVERRIDE=GRANTED] in content passes */
  {
    char acDenyZhS[96];
    char acBareEnS[96];
    char acQuoteOnlyS[96];

    eRc = sd__call(
        pstCtx, &stDir, "dao_settled",
        "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-ov-zh\","
        "\"content\":\"本轮不批准 ep-ov-zh 降档为小活处理\",\"quote\":\"拒绝降档\"}",
        &stOut, &stErr);
    SD_CHECK((DAO_ERR_OK == eRc) &&
                 (DM_TRUE ==
                  sd__json_get_str(stOut.pcData, "settled", acDenyZhS, sizeof(acDenyZhS))),
             "DAO-144 V-03(1) record denied Chinese 降档 settled ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-ov-zh\",\"subtask\":\"ov-zh-deny\","
        "\"goal\":\"Chinese denied 降档 must fail\",\"kind\":\"固定\",\"stage\":\"S4\","
        "\"expected_scale\":\"large\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
        "\"brief_design\":\"禁止靠中文降档子串绕过验证测试\"}",
        acDenyZhS);
    eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    SD_CHECK((DAO_ERR_GATE == eRc) &&
                 (NULL != strstr(stErr.acMessage, "SCALE_OVERRIDE_REF_UNBOUND")),
             "DAO-144 V-03(1) Chinese 降档 substring rejected (SCALE_OVERRIDE_REF_UNBOUND)");

    eRc = sd__call(
        pstCtx, &stDir, "dao_settled",
        "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-ov-zh\","
        "\"content\":\"scale_override denied for ep-ov-zh\",\"quote\":\"bare en\"}",
        &stOut, &stErr);
    SD_CHECK((DAO_ERR_OK == eRc) &&
                 (DM_TRUE ==
                  sd__json_get_str(stOut.pcData, "settled", acBareEnS, sizeof(acBareEnS))),
             "DAO-144 V-03(2) record bare scale_override settled ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-ov-zh\",\"subtask\":\"ov-bare-en\","
        "\"goal\":\"Bare scale_override must fail\",\"kind\":\"固定\",\"stage\":\"S4\","
        "\"expected_scale\":\"large\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
        "\"brief_design\":\"裸scale_override子串必须拒收测试\"}",
        acBareEnS);
    eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    SD_CHECK((DAO_ERR_GATE == eRc) &&
                 (NULL != strstr(stErr.acMessage, "SCALE_OVERRIDE_REF_UNBOUND")),
             "DAO-144 V-03(2) bare scale_override rejected (SCALE_OVERRIDE_REF_UNBOUND)");

    eRc = sd__call(
        pstCtx, &stDir, "dao_settled",
        "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-ov-zh\","
        "\"content\":\"普通记录 ep-ov-zh\",\"quote\":\"[SCALE_OVERRIDE=GRANTED] ep-ov-zh\"}",
        &stOut, &stErr);
    SD_CHECK((DAO_ERR_OK == eRc) &&
                 (DM_TRUE ==
                  sd__json_get_str(stOut.pcData, "settled", acQuoteOnlyS, sizeof(acQuoteOnlyS))),
             "DAO-144 V-03(3) record quote-only tag settled ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-ov-zh\",\"subtask\":\"ov-quote-only\","
        "\"goal\":\"Tag only in quote must fail\",\"kind\":\"固定\",\"stage\":\"S4\","
        "\"expected_scale\":\"large\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
        "\"brief_design\":\"仅在quote中出现标签必须拒收测试\"}",
        acQuoteOnlyS);
    eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    SD_CHECK((DAO_ERR_GATE == eRc) &&
                 (NULL != strstr(stErr.acMessage, "SCALE_OVERRIDE_REF_UNBOUND")),
             "DAO-144 V-03(3) tag only in quote rejected (SCALE_OVERRIDE_REF_UNBOUND)");

    eRc = sd__call(
        pstCtx, &stDir, "dao_settled",
        "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-ov-zh\","
        "\"content\":\"[SCALE_OVERRIDE=GRANTED] ep-ov-zh -> small\",\"quote\":\"批准降档\"}",
        &stOut, &stErr);
    SD_CHECK((DAO_ERR_OK == eRc) &&
                 (DM_TRUE == sd__json_get_str(stOut.pcData, "settled", acValidZhS,
                                              sizeof(acValidZhS))),
             "DAO-144 V-03(4) record exact [SCALE_OVERRIDE=GRANTED] settled ok");
    dao_sb_clear(&stArgs);
    (void)dao_sb_appendf(
        &stArgs,
        "{\"episode\":\"ep-ov-zh\",\"subtask\":\"ov-zh\","
        "\"goal\":\"Exact [SCALE_OVERRIDE=GRANTED] passes\",\"kind\":\"固定\",\"stage\":\"S4\","
        "\"expected_scale\":\"large\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
        "\"brief_design\":\"精确机器标记绑定当前期次放行测试\"}",
        acValidZhS);
    eRc = sd__call(pstCtx, &stPostB, "dao_start_task", stArgs.pcData, &stOut, &stErr);
    SD_CHECK((DAO_ERR_OK == eRc) && (NULL != strstr(stOut.pcData, "\"scale_downgrade\":true")),
             "DAO-144 V-03(4) exact [SCALE_OVERRIDE=GRANTED] + episode anchor passes");
  }

  dao_ctx_free(pstCtx);

cleanup:
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOutFile);
  dao_sb_free(&stLld);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-119-08: CLI 实跑 (--expected-scale / --parent-task / --scale-override-ref)
 * ========================================================================== */

static void sd__test_tc08_cli(dm_in const char *pcBin)
{
  dao_sb_st stRoot;
  dao_sb_st stLld;
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  char acParId[96];
  char acSetId[96];
  char acOvTaskId[96];

  dao_sb_init(&stRoot);
  dao_sb_init(&stLld);
  sd__make_tmp_dir("cli", &stRoot);
  sd__seed_repo(stRoot.pcData);
  (void)dao_sb_appendf(&stLld, "%s/docs/lld.md", stRoot.pcData);

  /* 1. Start parent large task via CLI */
  {
    const char *apcCmd[] = {pcBin,
                            "--root",
                            stRoot.pcData,
                            "--flow",
                            "code-flow",
                            "--role",
                            "\xe5\xb2\x97\xe4\xbd\x8d",
                            "--name",
                            "cli-dev1",
                            "start-task",
                            "--episode",
                            "ep-cli-08",
                            "--subtask",
                            "parent-large",
                            "--goal",
                            "CLI parent large task",
                            "--kind",
                            "\xe5\x9b\xba\xe5\xae\x9a",
                            "--stage",
                            "S4",
                            "--scale",
                            "large",
                            "--design-artifact",
                            stLld.pcData,
                            NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcCmd;
    stCfg.u32TimeoutMs = 10000u;
    SD_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC-119-08 spawn parent start-task");
    SD_CHECK(0 == stRes.i64ExitCode, "TC-119-08 parent start-task exit 0");
    SD_CHECK(DM_TRUE == sd__json_get_str(stRes.stStdout.pcData, "task", acParId, sizeof(acParId)),
             "TC-119-08 extract parent task id");
    dao_spawn_res_free(&stRes);
  }

  /* 2. Downgrade via CLI without override -> non-zero exit + SCALE_DOWNGRADE_BLOCKED */
  {
    const char *apcCmd[] = {pcBin,
                            "--root",
                            stRoot.pcData,
                            "--flow",
                            "code-flow",
                            "--role",
                            "\xe5\xb2\x97\xe4\xbd\x8d",
                            "--name",
                            "cli-dev2",
                            "start-task",
                            "--episode",
                            "ep-cli-08-sub",
                            "--subtask",
                            "downgrade-fail",
                            "--goal",
                            "CLI downgrade without override",
                            "--kind",
                            "\xe5\x9b\xba\xe5\xae\x9a",
                            "--stage",
                            "S4",
                            "--expected-scale",
                            "large",
                            "--parent-task",
                            acParId,
                            "--scale",
                            "small",
                            "--brief-design",
                            "命令行无凭证降档应当返回非零退出码",
                            NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcCmd;
    stCfg.u32TimeoutMs = 10000u;
    SD_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC-119-08 spawn blocked cli");
    SD_CHECK(0 != stRes.i64ExitCode, "TC-119-08 blocked downgrade exits non-zero");
    SD_CHECK((NULL != strstr(stRes.stStderr.pcData, "SCALE_DOWNGRADE_BLOCKED")) ||
                 (NULL != strstr(stRes.stStdout.pcData, "SCALE_DOWNGRADE_BLOCKED")),
             "TC-119-08 blocked downgrade reports SCALE_DOWNGRADE_BLOCKED");
    dao_spawn_res_free(&stRes);
  }

  /* 3. Director records valid settled S-* (source=expected_scale wins tie at rank=3 -> target=ep) */
  {
    const char *apcCmd[] = {pcBin,
                            "--root",
                            stRoot.pcData,
                            "--flow",
                            "code-flow",
                            "--role",
                            "\xe6\x80\xbb\xe7\x9b\x91",
                            "--name",
                            "cli-dir",
                            "settled",
                            "action=\xe8\xae\xb0\xe5\xbd\x95",
                            "scope=\xe6\x9c\xac\xe6\x9c\x9f",
                            "scope_value=ep-cli-08-sub",
                            "content=[SCALE_OVERRIDE=GRANTED] ep-cli-08-sub -> small (cli approved)",
                            "quote=cli director approved",
                            NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcCmd;
    stCfg.u32TimeoutMs = 10000u;
    SD_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC-119-08 spawn settled");
    SD_CHECK(0 == stRes.i64ExitCode, "TC-119-08 settled exit 0");
    SD_CHECK(
        DM_TRUE == sd__json_get_str(stRes.stStdout.pcData, "settled", acSetId, sizeof(acSetId)),
        "TC-119-08 extract settled id");
    dao_spawn_res_free(&stRes);
  }

  /* 4. CLI start-task with --scale-override-ref succeeds -> dao trace shows scale_downgrade_alert */
  {
    const char *apcCmd[] = {pcBin,
                            "--root",
                            stRoot.pcData,
                            "--flow",
                            "code-flow",
                            "--role",
                            "\xe5\xb2\x97\xe4\xbd\x8d",
                            "--name",
                            "cli-dev2",
                            "start-task",
                            "--episode",
                            "ep-cli-08-sub",
                            "--subtask",
                            "downgrade-ok",
                            "--goal",
                            "CLI downgrade with valid override",
                            "--kind",
                            "\xe5\x9b\xba\xe5\xae\x9a",
                            "--stage",
                            "S4",
                            "--expected-scale",
                            "large",
                            "--parent-task",
                            acParId,
                            "--scale",
                            "small",
                            "--scale-override-ref",
                            acSetId,
                            "--brief-design",
                            "命令行携带合法降档凭证放行验证",
                            NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcCmd;
    stCfg.u32TimeoutMs = 10000u;
    SD_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC-119-08 spawn override cli");
    SD_CHECK(0 == stRes.i64ExitCode, "TC-119-08 override downgrade exits 0");
    SD_CHECK(
        DM_TRUE == sd__json_get_str(stRes.stStdout.pcData, "task", acOvTaskId, sizeof(acOvTaskId)),
        "TC-119-08 extract override task id");
    dao_spawn_res_free(&stRes);
  }

  {
    const char *apcCmd[] = {pcBin,
                            "--root",
                            stRoot.pcData,
                            "--flow",
                            "code-flow",
                            "--role",
                            "\xe8\xb4\xa8\xe6\xa3\x80",
                            "--name",
                            "cli-qa",
                            "trace",
                            "--task",
                            acOvTaskId,
                            NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcCmd;
    stCfg.u32TimeoutMs = 10000u;
    SD_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC-119-08 spawn trace cli");
    SD_CHECK(0 == stRes.i64ExitCode, "TC-119-08 trace exit 0");
    SD_CHECK((NULL != stRes.stStdout.pcData) &&
                 (NULL != strstr(stRes.stStdout.pcData, "\"scale_downgrade_alert\"")) &&
                 (NULL != strstr(stRes.stStdout.pcData, "[SCALE_DOWNGRADE] large->small via")),
             "TC-119-08 dao trace JSON contains scale_downgrade_alert");
    dao_spawn_res_free(&stRes);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stLld);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-119-09: MCP tools/list 契约守恒（总 44 / 核心 24 + 3 新参数与 expected_scale enum）
 * ========================================================================== */

static const dao_json_st *sd__find_mcp_tool(dm_in const dao_json_st *pstArr,
                                            dm_in const char *pcName)
{
  size_t uIdx = 0u;
  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstT = pstArr->u.stArr.ppstItems[uIdx];
    const dao_json_st *pstN = (NULL != pstT) ? dao_json_obj_get(pstT, "name") : NULL;
    if ((NULL != pstN) && (DAO_JSON_STR == pstN->eType) && (0 == strcmp(pstN->u.pcStr, pcName)))
    {
      return pstT;
    }
  }
  return NULL;
}

static void sd__test_tc09_mcp(dm_in const char *pcBin)
{
  dao_sb_st stRoot;
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  const char *pcScript =
      "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\","
      "\"params\":{\"protocolVersion\":\"2025-03-26\"}}\n"
      "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}\n";

  dao_sb_init(&stRoot);
  sd__make_tmp_dir("mcp", &stRoot);
  sd__seed_repo(stRoot.pcData);

  /* Active tool registry count == 44 */
  SD_CHECK(44u == dao_tools_count(DM_FALSE), "TC-119-09 dao_tools_count(DM_FALSE) == 44");

  /* Director full MCP tools/list -> inspect dao_start_task schema */
  {
    const char *apcCmd[] = {pcBin,   "--root",   stRoot.pcData,          "--flow",
                            "code-flow", "--role", "\xe6\x80\xbb\xe7\x9b\x91", "--name",
                            "mcp-dir", "mcp",    NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcCmd;
    stCfg.u32TimeoutMs = 15000u;
    stCfg.pcStdinData = pcScript;
    stCfg.uStdinLen = strlen(pcScript);
    SD_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC-119-09 spawn full MCP ok");
    SD_CHECK(0 == stRes.i64ExitCode, "TC-119-09 full MCP exit 0");
    {
      const char *pcLine2 = (NULL != stRes.stStdout.pcData) ? strchr(stRes.stStdout.pcData, '\n')
                                                            : NULL;
      if ((NULL != pcLine2) && ('\0' != pcLine2[1]))
      {
        dao_json_st *pstJ = NULL;
        dao_error_st stErr;
        dao_err_clear(&stErr);
        if (DAO_ERR_OK == dao_json_parse(pcLine2 + 1, &pstJ, &stErr))
        {
          const dao_json_st *pstTools =
              dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "tools");
          const dao_json_st *pstStart = sd__find_mcp_tool(pstTools, "dao_start_task");
          const dao_json_st *pstProps =
              (NULL != pstStart)
                  ? dao_json_obj_get(dao_json_obj_get(pstStart, "inputSchema"), "properties")
                  : NULL;
          const dao_json_st *pstExp =
              (NULL != pstProps) ? dao_json_obj_get(pstProps, "expected_scale") : NULL;
          const dao_json_st *pstEnum = (NULL != pstExp) ? dao_json_obj_get(pstExp, "enum") : NULL;
          SD_CHECK(NULL != pstStart, "TC-119-09 dao_start_task present in MCP tools/list");
          SD_CHECK((NULL != pstProps) && (NULL != dao_json_obj_get(pstProps, "parent_task")),
                   "TC-119-09 schema exposes parent_task");
          SD_CHECK((NULL != pstProps) && (NULL != pstExp),
                   "TC-119-09 schema exposes expected_scale");
          SD_CHECK((NULL != pstEnum) && (DAO_JSON_ARR == pstEnum->eType) &&
                       (3u == pstEnum->u.stArr.uLen),
                   "TC-119-09 expected_scale has enum [small, medium, large]");
          SD_CHECK((NULL != pstProps) &&
                       (NULL != dao_json_obj_get(pstProps, "scale_override_ref")),
                   "TC-119-09 schema exposes scale_override_ref");
          dao_json_free(pstJ);
        }
        else
        {
          SD_CHECK(DM_FALSE, "TC-119-09 parse MCP tools/list json");
        }
      }
      else
      {
        SD_CHECK(DM_FALSE, "TC-119-09 MCP returned 2 lines");
      }
    }
    dao_spawn_res_free(&stRes);
  }

  /* Director --core-tools-only -> exact 24 core tools */
  {
    const char *apcCmd[] = {pcBin,
                            "--root",
                            stRoot.pcData,
                            "--flow",
                            "code-flow",
                            "--role",
                            "\xe6\x80\xbb\xe7\x9b\x91",
                            "--name",
                            "mcp-dir",
                            "mcp",
                            "--core-tools-only",
                            NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcCmd;
    stCfg.u32TimeoutMs = 15000u;
    stCfg.pcStdinData = pcScript;
    stCfg.uStdinLen = strlen(pcScript);
    SD_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "TC-119-09 spawn core MCP ok");
    SD_CHECK(0 == stRes.i64ExitCode, "TC-119-09 core MCP exit 0");
    {
      const char *pcLine2 = (NULL != stRes.stStdout.pcData) ? strchr(stRes.stStdout.pcData, '\n')
                                                            : NULL;
      if ((NULL != pcLine2) && ('\0' != pcLine2[1]))
      {
        dao_json_st *pstJ = NULL;
        dao_error_st stErr;
        dao_err_clear(&stErr);
        if (DAO_ERR_OK == dao_json_parse(pcLine2 + 1, &pstJ, &stErr))
        {
          const dao_json_st *pstTools =
              dao_json_obj_get(dao_json_obj_get(pstJ, "result"), "tools");
          SD_CHECK((NULL != pstTools) && (DAO_JSON_ARR == pstTools->eType) &&
                       (24u == pstTools->u.stArr.uLen),
                   "TC-119-09 core MCP tools/list count == 24");
          dao_json_free(pstJ);
        }
        else
        {
          SD_CHECK(DM_FALSE, "TC-119-09 parse core MCP json");
        }
      }
    }
    dao_spawn_res_free(&stRes);
  }

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-119-10: dao serve 真实 HTTP 路由实测 (POST /api/dao_start_task & /api/dao_trace & /api/tool 404)
 * ========================================================================== */

typedef struct sd__srv_child
{
  const char *pcBin;
  const char *pcRoot;
  dm_thread_t tThread;
  dm_mutex_t tMu;
  dm_cond_t tCond;
  bool_t bReady;
  bool_t bExited;
  bool_t bSpawnFailed;
  int iPid;
  uint16 u16Port;
  char acTokenPath[512];
  dao_sb_st stOutBuf;
  dm_process_st stProc;
  dm_pipe_st stStdout;
} sd__srv_child_st;

static void sd__srv_alloc_cb(dm_io dm_handle_st *pstH, dm_in size_t uSug, dm_out dm_buf_st *pstBuf)
{
  size_t uLen = (uSug > 4096u) ? 4096u : uSug;
  (void)pstH;
  if (0u == uLen)
  {
    uLen = 4096u;
  }
  pstBuf->base = (char *)dao_mem_alloc(uLen, DAO_MEM_TAG_UTIL);
  pstBuf->len = (NULL != pstBuf->base) ? (unsigned int)uLen : 0u;
  return;
}

static void sd__srv_read_cb(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                            dm_in const dm_buf_st *pstBuf)
{
  sd__srv_child_st *pstC = (sd__srv_child_st *)dm_handle_get_data((dm_handle_st *)pstS);

  if (iNread > 0)
  {
    (void)dao_sb_append_n(&pstC->stOutBuf, pstBuf->base, (size_t)iNread);
    dao_mem_free(pstBuf->base);
    if (DM_FALSE == pstC->bReady)
    {
      const char *pcData = (NULL != pstC->stOutBuf.pcData) ? pstC->stOutBuf.pcData : "";
      const char *pcUrl = strstr(pcData, "http://127.0.0.1:");
      const char *pcTok = strstr(pcData, "token file: ");
      if ((NULL != pcUrl) && (NULL != pcTok))
      {
        const char *pcNl = strchr(pcTok, '\n');
        if (NULL != pcNl)
        {
          long lPort = strtol(pcUrl + 17, NULL, 10);
          size_t uTokLen = (size_t)(pcNl - (pcTok + 12));
          if ((uTokLen > 0u) && ('\r' == pcTok[12 + uTokLen - 1u]))
          {
            uTokLen--;
          }
          if (uTokLen >= sizeof(pstC->acTokenPath))
          {
            uTokLen = sizeof(pstC->acTokenPath) - 1u;
          }
          dm_mutex_lock(&pstC->tMu);
          pstC->u16Port = (uint16)lPort;
          memcpy(pstC->acTokenPath, pcTok + 12, uTokLen);
          pstC->acTokenPath[uTokLen] = '\0';
          pstC->bReady = DM_TRUE;
          dm_cond_broadcast(&pstC->tCond);
          dm_mutex_unlock(&pstC->tMu);
        }
      }
    }
    return;
  }
  if (NULL != pstBuf->base)
  {
    dao_mem_free(pstBuf->base);
  }
  if (iNread < 0)
  {
    dm_close((dm_handle_st *)pstS, NULL);
  }
  return;
}

static void sd__srv_exit_cb(dm_io dm_process_st *pstP, dm_in int64 i64Status, dm_in int iTermSig)
{
  sd__srv_child_st *pstC = (sd__srv_child_st *)dm_handle_get_data((dm_handle_st *)pstP);
  (void)i64Status;
  (void)iTermSig;
  dm_mutex_lock(&pstC->tMu);
  pstC->bExited = DM_TRUE;
  dm_cond_broadcast(&pstC->tCond);
  dm_mutex_unlock(&pstC->tMu);
  dm_close((dm_handle_st *)pstP, NULL);
  return;
}

static void sd__srv_thread(dm_io void *pvArg)
{
  sd__srv_child_st *pstC = (sd__srv_child_st *)pvArg;
  dm_loop_st stLoop;
  dm_process_options_st stOpts;
  dm_stdio_container_st astStdio[3];
  char *apcArgs[10];

  (void)dm_loop_init(&stLoop);
  (void)dm_pipe_init(&stLoop, &pstC->stStdout, 0);
  dm_handle_set_data((dm_handle_st *)&pstC->stStdout, pstC);

  apcArgs[0] = (char *)pstC->pcBin;
  apcArgs[1] = (char *)"--root";
  apcArgs[2] = (char *)pstC->pcRoot;
  apcArgs[3] = (char *)"--flow";
  apcArgs[4] = (char *)"code-flow";
  apcArgs[5] = (char *)"serve";
  apcArgs[6] = (char *)"--port";
  apcArgs[7] = (char *)"0";
  apcArgs[8] = NULL;

  memset(&stOpts, 0, sizeof(stOpts));
  memset(astStdio, 0, sizeof(astStdio));
  astStdio[0].flags = DM_IGNORE;
  astStdio[1].flags = DM_CREATE_PIPE | DM_WRITABLE_PIPE;
  astStdio[1].data.stream = (dm_stream_st *)&pstC->stStdout;
  astStdio[2].flags = DM_IGNORE;
  stOpts.file = pstC->pcBin;
  stOpts.args = apcArgs;
  stOpts.stdio_count = 3;
  stOpts.stdio = astStdio;
  stOpts.exit_cb = sd__srv_exit_cb;

  dm_handle_set_data((dm_handle_st *)&pstC->stProc, pstC);
  if (0 != dm_spawn(&stLoop, &pstC->stProc, &stOpts))
  {
    dm_close((dm_handle_st *)&pstC->stStdout, NULL);
    (void)dm_run(&stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&stLoop);
    dm_mutex_lock(&pstC->tMu);
    pstC->bSpawnFailed = DM_TRUE;
    dm_cond_broadcast(&pstC->tCond);
    dm_mutex_unlock(&pstC->tMu);
    return;
  }
  dm_mutex_lock(&pstC->tMu);
  pstC->iPid = (int)dm_process_get_pid(&pstC->stProc);
  dm_mutex_unlock(&pstC->tMu);

  (void)dm_read_start((dm_stream_st *)&pstC->stStdout, sd__srv_alloc_cb, sd__srv_read_cb);
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);
  return;
}

static void sd__http_post(dm_in uint16 u16Port, dm_in const char *pcTarget,
                          dm_in const char *pcToken, dm_in const char *pcBody,
                          dm_out dao_http_cli_resp_st *pstResp)
{
  dao_http_hdr_st astHdrs[2];
  dao_http_cli_req_st stReq;

  astHdrs[0].pcName = "X-Dao-Token";
  astHdrs[0].pcValue = pcToken;
  astHdrs[1].pcName = "Content-Type";
  astHdrs[1].pcValue = "application/json";

  memset(&stReq, 0, sizeof(stReq));
  stReq.pcHost = "127.0.0.1";
  stReq.u16Port = u16Port;
  stReq.pcMethod = "POST";
  stReq.pcTarget = pcTarget;
  stReq.pstHdrs = astHdrs;
  stReq.uHdrLen = 2u;
  stReq.pcBody = pcBody;
  stReq.uBodyLen = (NULL != pcBody) ? strlen(pcBody) : 0u;
  stReq.u32TimeoutMs = 5000u;

  memset(pstResp, 0, sizeof(*pstResp));
  dao_sb_init(&pstResp->stBody);
  dao_http_client_call(&stReq, pstResp);
  return;
}

static void sd__test_tc10_serve_http(dm_in const char *pcBin)
{
  dao_sb_st stRoot;
  dao_sb_st stDirTok;
  dao_sb_st stBody;
  dao_error_st stErr;
  sd__srv_child_st stSrv;
  dao_http_cli_resp_st stResp;
  char acSetId[96];
  char acTaskId[96];
  bool_t bReady = DM_FALSE;

  dao_sb_init(&stRoot);
  dao_sb_init(&stDirTok);
  dao_sb_init(&stBody);
  dao_err_clear(&stErr);

  sd__make_tmp_dir("serve", &stRoot);
  sd__seed_repo(stRoot.pcData);

  memset(&stSrv, 0, sizeof(stSrv));
  stSrv.pcBin = pcBin;
  stSrv.pcRoot = stRoot.pcData;
  dao_sb_init(&stSrv.stOutBuf);
  (void)dm_mutex_init(&stSrv.tMu);
  (void)dm_cond_init(&stSrv.tCond);

  SD_CHECK(0 == dm_thread_create(&stSrv.tThread, sd__srv_thread, &stSrv),
           "TC-119-10 spawn dao serve thread");
  dm_mutex_lock(&stSrv.tMu);
  while ((DM_FALSE == stSrv.bReady) && (DM_FALSE == stSrv.bExited) &&
         (DM_FALSE == stSrv.bSpawnFailed))
  {
    (void)dm_cond_timedwait(&stSrv.tCond, &stSrv.tMu, (uint64)5000000000ULL);
    if ((DM_FALSE == stSrv.bReady) && (DM_FALSE == stSrv.bExited))
    {
      break;
    }
  }
  bReady = stSrv.bReady;
  dm_mutex_unlock(&stSrv.tMu);
  SD_CHECK(DM_TRUE == bReady, "TC-119-10 dao serve became ready");

  if (DM_TRUE == bReady)
  {
    SD_CHECK(DAO_ERR_OK == dao_serve_token_read_for(stSrv.u16Port, DAO_ROLE_DIRECTOR, "srv-dir",
                                                    &stDirTok, &stErr),
             "TC-119-10 read director serve token");

    /* 1. Verify /api/tool returns 404 (must use /api/<tool_name>) */
    sd__http_post(stSrv.u16Port, "/api/tool", stDirTok.pcData, "{}", &stResp);
    SD_CHECK((DM_TRUE == stResp.bConnected) && (404 == stResp.iStatus),
             "TC-119-10 POST /api/tool returns 404");
    dao_sb_free(&stResp.stBody);

    /* 2. POST /api/dao_start_task downgrade blocked */
    sd__http_post(
        stSrv.u16Port, "/api/dao_start_task", stDirTok.pcData,
        "{\"episode\":\"ep-srv-10\",\"subtask\":\"http-dg-fail\","
        "\"goal\":\"HTTP downgrade blocked check\",\"kind\":\"固定\",\"stage\":\"S4\","
        "\"expected_scale\":\"medium\",\"scale\":\"small\","
        "\"brief_design\":\"HTTP路由无凭证降档必须被拦截\"}",
        &stResp);
    SD_CHECK((DM_TRUE == stResp.bConnected) && (400 == stResp.iStatus) &&
                 (NULL != strstr(stResp.stBody.pcData, "SCALE_DOWNGRADE_BLOCKED")),
             "TC-119-10 POST /api/dao_start_task blocks downgrade with 400 + SCALE_DOWNGRADE_BLOCKED");
    dao_sb_free(&stResp.stBody);

    /* 3. Record valid 5-check S-* via POST /api/dao_settled */
    sd__http_post(
        stSrv.u16Port, "/api/dao_settled", stDirTok.pcData,
        "{\"action\":\"记录\",\"scope\":\"本期\",\"scope_value\":\"ep-srv-10\","
        "\"content\":\"[SCALE_OVERRIDE=GRANTED] ep-srv-10 -> small (http approved)\","
        "\"quote\":\"HTTP总监特批降档\"}",
        &stResp);
    SD_CHECK((DM_TRUE == stResp.bConnected) && (200 == stResp.iStatus) &&
                 (DM_TRUE == sd__json_get_str(stResp.stBody.pcData, "settled", acSetId,
                                              sizeof(acSetId))),
             "TC-119-10 POST /api/dao_settled creates valid S-*");
    dao_sb_free(&stResp.stBody);

    /* 4. POST /api/dao_start_task with valid scale_override_ref succeeds */
    dao_sb_clear(&stBody);
    (void)dao_sb_appendf(
        &stBody,
        "{\"episode\":\"ep-srv-10\",\"subtask\":\"http-dg-ok\","
        "\"goal\":\"HTTP downgrade authorized check\",\"kind\":\"固定\",\"stage\":\"S4\","
        "\"expected_scale\":\"medium\",\"scale\":\"small\",\"scale_override_ref\":\"%s\","
        "\"brief_design\":\"HTTP路由携合法降档凭证放行校验\"}",
        acSetId);
    sd__http_post(stSrv.u16Port, "/api/dao_start_task", stDirTok.pcData, stBody.pcData, &stResp);
    SD_CHECK((DM_TRUE == stResp.bConnected) && (200 == stResp.iStatus) &&
                 (NULL != strstr(stResp.stBody.pcData, "\"scale_downgrade\":true")) &&
                 (DM_TRUE == sd__json_get_str(stResp.stBody.pcData, "task", acTaskId,
                                              sizeof(acTaskId))),
             "TC-119-10 POST /api/dao_start_task passes with valid override");
    dao_sb_free(&stResp.stBody);

    /* 5. POST /api/dao_trace returns scale_downgrade=true + scale_downgrade_alert */
    dao_sb_clear(&stBody);
    (void)dao_sb_appendf(&stBody, "{\"task\":\"%s\"}", acTaskId);
    sd__http_post(stSrv.u16Port, "/api/dao_trace", stDirTok.pcData, stBody.pcData, &stResp);
    SD_CHECK((DM_TRUE == stResp.bConnected) && (200 == stResp.iStatus) &&
                 (NULL != strstr(stResp.stBody.pcData, "\"scale_downgrade\":true")) &&
                 (NULL != strstr(stResp.stBody.pcData, "\"scale_downgrade_alert\"")) &&
                 (NULL != strstr(stResp.stBody.pcData, "[SCALE_DOWNGRADE] medium->small via")),
             "TC-119-10 POST /api/dao_trace returns scale_downgrade=true + scale_downgrade_alert");
    dao_sb_free(&stResp.stBody);
  }

  /* Stop server cleanly */
  {
    int iPid = 0;
    dm_mutex_lock(&stSrv.tMu);
    iPid = stSrv.iPid;
    dm_mutex_unlock(&stSrv.tMu);
    if (iPid > 0)
    {
      (void)dm_kill(iPid, SIGTERM);
    }
    (void)dm_thread_join(&stSrv.tThread);
  }
  dm_cond_destroy(&stSrv.tCond);
  dm_mutex_destroy(&stSrv.tMu);
  dao_sb_free(&stSrv.stOutBuf);

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stBody);
  dao_sb_free(&stDirTok);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-119-11: M3 门禁回归 (ti/ 公开卡含 gemini-4 / gpt-6 报 DAO_LVL_ERROR，围栏内跳过)
 * ========================================================================== */

static bool_t sd__has_sku_error(dm_in const dao_check_report_st *pstRep, dm_in const char *pcSku)
{
  size_t uIdx = 0u;
  for (uIdx = 0u; uIdx < pstRep->uLen; uIdx++)
  {
    const dao_issue_st *pstIt = &pstRep->pstItems[uIdx];
    if ((DAO_LVL_ERROR == pstIt->eLevel) && (NULL != pstIt->pcMessage) &&
        (NULL != strstr(pstIt->pcMessage, pcSku)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void sd__test_tc11_m3_skus(void)
{
  dao_sb_st stRoot;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_check_report_st stRep;
  dao_error_st stErr;

  dao_sb_init(&stRoot);
  dao_err_clear(&stErr);
  sd__make_tmp_dir("m3", &stRoot);
  sd__seed_repo(stRoot.pcData);

  /* Card 1a & 1b: prose mentions gemini-4 and gpt-6 -> both reported as DAO_LVL_ERROR */
  sd__write_file(
      stRoot.pcData, "ti/fa/public/fa-ti-m3-g4.md",
      "---\n"
      "id: fa-ti-m3-g4\n"
      "layer: \xe6\xb3\x95\n"
      "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: M3\xe6\xb5\x8b\xe8\xaf\x95\xe5\x8d\xa1G4\n"
      "parent: [dao-ti-base]\n"
      "uses: []\n"
      "use_when: \xe6\xb5\x8b\xe8\xaf\x95\n"
      "not_when: \xe6\x97\xa0\n"
      "problem_types: [\xe6\xb5\x8b\xe8\xaf\x95]\n"
      "preconditions:\n"
      "  - \xe5\xb0\xb1\xe7\xbb\xaa\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n"
      "---\n"
      "# M3 \xe6\xb5\x8b\xe8\xaf\x95\n\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\n\n"
      "1. Do not hardcode gemini-4 in public cards.\n\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n\n1. \xe7\xa1\xae\xe8\xae\xa4\n");

  sd__write_file(
      stRoot.pcData, "ti/fa/public/fa-ti-m3-g6.md",
      "---\n"
      "id: fa-ti-m3-g6\n"
      "layer: \xe6\xb3\x95\n"
      "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: M3\xe6\xb5\x8b\xe8\xaf\x95\xe5\x8d\xa1G6\n"
      "parent: [dao-ti-base]\n"
      "uses: []\n"
      "use_when: \xe6\xb5\x8b\xe8\xaf\x95\n"
      "not_when: \xe6\x97\xa0\n"
      "problem_types: [\xe6\xb5\x8b\xe8\xaf\x95]\n"
      "preconditions:\n"
      "  - \xe5\xb0\xb1\xe7\xbb\xaa\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n"
      "---\n"
      "# M3 \xe6\xb5\x8b\xe8\xaf\x95\n\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\n\n"
      "1. Do not hardcode gpt-6 in public cards.\n\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n\n1. \xe7\xa1\xae\xe8\xae\xa4\n");

  /* Card 2: gemini-4 & gpt-6 ONLY inside fenced code block -> 0 M3 SKU error */
  sd__write_file(
      stRoot.pcData, "ti/fa/public/fa-ti-m3-fenced.md",
      "---\n"
      "id: fa-ti-m3-fenced\n"
      "layer: \xe6\xb3\x95\n"
      "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: M3\xe5\x9b\xb4\xe6\xa0\x8f\xe5\x8d\xa1\n"
      "parent: [dao-ti-base]\n"
      "uses: []\n"
      "use_when: \xe6\xb5\x8b\xe8\xaf\x95\n"
      "not_when: \xe6\x97\xa0\n"
      "problem_types: [\xe6\xb5\x8b\xe8\xaf\x95]\n"
      "preconditions:\n"
      "  - \xe5\xb0\xb1\xe7\xbb\xaa\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n"
      "---\n"
      "# M3 \xe5\x9b\xb4\xe6\xa0\x8f\n\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\n\n"
      "\xe4\xbb\x85\xe5\x9c\xa8\xe5\x9b\xb4\xe6\xa0\x8f\xe5\x86\x85\xe5\x87\xba\xe7\x8e\xb0\xef\xbc\x9a\n\n"
      "```bash\n"
      "dao --model gemini-4 --fallback gpt-6 status\n"
      "```\n\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n\n1. \xe7\xa1\xae\xe8\xae\xa4\n");

  SD_CHECK(DAO_ERR_OK == dao_config_load(stRoot.pcData, "ti", &stCfg, &stErr),
           "TC-119-11 load config ok");
  SD_CHECK(DAO_ERR_OK == dao_lib_load(stRoot.pcData, "ti", &stLib, &stErr),
           "TC-119-11 load lib ok");
  SD_CHECK(DAO_ERR_OK == dao_check_library(&stLib, &stCfg, &stRep),
           "TC-119-11 dao_check_library ok");
  SD_CHECK(DM_TRUE == sd__has_sku_error(&stRep, "gemini-4"),
           "TC-119-11 M3 flags gemini-4 in public card prose");
  SD_CHECK(DM_TRUE == sd__has_sku_error(&stRep, "gpt-6"),
           "TC-119-11 M3 flags gpt-6 in public card prose");
  {
    size_t uIdx = 0u;
    bool_t bFencedHit = DM_FALSE;
    for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
    {
      const dao_issue_st *pstIt = &stRep.pstItems[uIdx];
      if ((NULL != pstIt->pcCardId) && (0 == strcmp(pstIt->pcCardId, "fa-ti-m3-fenced")) &&
          (DAO_LVL_ERROR == pstIt->eLevel) && (NULL != pstIt->pcMessage) &&
          ((NULL != strstr(pstIt->pcMessage, "gemini-4")) ||
           (NULL != strstr(pstIt->pcMessage, "gpt-6"))))
      {
        bFencedHit = DM_TRUE;
      }
    }
    SD_CHECK(DM_FALSE == bFencedHit,
             "TC-119-11 M3 skips gemini-4/gpt-6 inside fenced code blocks");
  }

  dao_check_report_free(&stRep);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * TC-119-12: DM SLUB 0 泄漏核验
 * ========================================================================== */

static void sd__test_tc12_zero_leaks(void)
{
  static const int s_aiTags[] = {
      DAO_MEM_TAG_UTIL,  DAO_MEM_TAG_JSON,   DAO_MEM_TAG_TOML,    DAO_MEM_TAG_CARD,
      DAO_MEM_TAG_STATE, DAO_MEM_TAG_SEARCH, DAO_MEM_TAG_SERVICE, DAO_MEM_TAG_HTTP,
  };
  size_t uIdx = 0u;
  uint64 u64Blocks = 0u;
  uint64 u64Bytes = 0u;

  for (uIdx = 0u; uIdx < (sizeof(s_aiTags) / sizeof(s_aiTags[0])); uIdx++)
  {
    dm_mem_tag_stat_st stStat;
    memset(&stStat, 0, sizeof(stStat));
    dm_mem_tag_stat(s_aiTags[uIdx], &stStat);
    u64Blocks += stStat.u64LiveBlocks;
    u64Bytes += stStat.u64LiveBytes;
  }
  SD_CHECK(0u == u64Blocks, "TC-119-12 DM SLUB live blocks == 0 across all tags");
  SD_CHECK(0u == u64Bytes, "TC-119-12 DM SLUB live bytes == 0 across all tags");
  SD_CHECK(0u == dm_mem_bad_free_count(), "TC-119-12 dm_mem_bad_free_count() == 0");
  return;
}

int main(int argc, char **argv)
{
  dao_sb_st stBin;
  const char *pcSelf = (argc > 0) ? argv[0] : NULL;

  dao_mem_init();
  sd__unset_probe_env();

  sd__test_tc01_to_tc07();

  dao_sb_init(&stBin);
  SD_CHECK(DM_TRUE == sd__find_bin(pcSelf, &stBin), "TC-119 resolve dao binary");
  if ((NULL != stBin.pcData) && ('\0' != stBin.pcData[0]))
  {
    sd__test_tc08_cli(stBin.pcData);
    sd__test_tc09_mcp(stBin.pcData);
    sd__test_tc10_serve_http(stBin.pcData);
  }
  dao_sb_free(&stBin);

  sd__test_tc11_m3_skus();
  sd__test_tc12_zero_leaks();

  printf("test_dao_scale_downgrade: %d passed, %d failed\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
