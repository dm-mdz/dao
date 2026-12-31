/**
 ******************************************************************************
 * @file    test_dao_sync_guard.c
 * @author  dao
 * @version 0.2.0
 * @brief   W-SYNC 全仓防漂移自动守卫单测：
 *          1. 废弃词 0 命中扫描（README / README.en / SKILL / dao_init_flow.c / 各流文档）
 *          2. 工具数自洽校验（dao_tools_count / dao --help / README / README.en）
 *          3. dao view <card> task=<T> 位置+键值混写回归（含 --brief/--full/--raw 与 card=）
 *          4. 插件 SKILL.md 与 ti/skill/dao/SKILL.md 0-diff 校验（不存在时优雅跳过）
 *          5. ti/shi/public/ 及 yong/星号/shi/public/ 根目录无散卡校验
 *          6. CLI dao check 端到端偏好包 <= 2 层硬门禁（L2 通过、L3 硬拦截）
 *          7. agents_inject_template.md 与 dao_inject.c 内嵌模板 0-diff 逐字节同步守卫
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>  /* fprintf / printf / snprintf */
#include <string.h> /* memcmp / memset / strcmp / strlen / strstr */

static int g_iPass = 0;
static int g_iFail = 0;

#define SG_CHECK(cond, msg)                                                                        \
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

static bool_t dao__sg_find_repo_root(dm_out dao_sb_st *pstOut)
{
  char acEnv[1024];

  dao_sb_clear(pstOut);
  if ((DM_OK == dao_plat_getenv("DAO_TEST_REPO_ROOT", acEnv, sizeof(acEnv))) &&
      (DM_TRUE == dao_plat_path_is_dir(acEnv)))
  {
    (void)dao_sb_append(pstOut, acEnv);
    return DM_TRUE;
  }
  if (DAO_ERR_OK == dao_find_repo_root(NULL, pstOut))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dao__sg_find_bin(dm_in const char *pcSelfBin, dm_out dao_sb_st *pstOut)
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
  if (NULL != pcSelfBin)
  {
    pcSep = dao_path_last_sep(pcSelfBin);
    if ((NULL != pcSep) && (pcSep > pcSelfBin))
    {
      (void)dao_sb_append_n(pstOut, pcSelfBin, (size_t)(pcSep - pcSelfBin));
      (void)dao_sb_append(pstOut, "/dao.exe");
      if (DM_TRUE == dao_plat_path_is_file(pstOut->pcData))
      {
        return DM_TRUE;
      }
      dao_sb_clear(pstOut);
      (void)dao_sb_append_n(pstOut, pcSelfBin, (size_t)(pcSep - pcSelfBin));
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

static void dao__sg_mk_tmp(dm_in const char *pcTag, dm_out dao_sb_st *pstOut)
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
  (void)dao_sb_appendf(pstOut, "%s/dao_sg_%s_%d_%u", acTmp, pcTag, (int)iPid, (unsigned)u32Rand);
  (void)dm_fs_mkdir_p(pstOut->pcData, 0755);
  return;
}

static void dao__sg_write_file(dm_in const char *pcRoot, dm_in const char *pcRel,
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

/* ==========================================================================
 * Guard 1: 废弃词 0 命中扫描
 * ========================================================================== */

static void dao__sg_scan_file_no_deprecated(dm_in const char *pcRepoRoot, dm_in const char *pcRel,
                                            dm_in bool_t bRequired)
{
  static const char *const s_apcBanned[] = {
      "4 \xe5\xb1\x82\xe8\x81\x8c\xe8\xb4\xa3",
      "4 \xe5\xb1\x82\xe9\x98\xb5\xe5\x9e\x8b",
      "\xe5\x9b\x9b\xe5\xb1\x82\xe5\x8d\x8f\xe4\xbd\x9c",
      "\xe4\xb8\xa5\xe7\xa6\x81\xe8\xb6\x8a\xe4\xbd\x8d",
      "\xe7\xbb\x9d\xe4\xb8\x8d\xe6\x9b\xbf\xe4\xba\xba\xe6\xb7\xb1\xe6\x83\xb3",
      "\xe8\xae\xbe\xe8\xae\xa1\xe5\xb7\xa5\xe5\xa4\xb4",
      "\xe8\x96\x84\xe4\xb8\xbb\xe6\x8e\xa7 + \xe6\xb3\xa2\xe6\xac\xa1\xe5\xb7\xa5\xe5\xa4\xb4",
      "\xe4\xbb\x85\xe8\x90\xbd\xe5\x9c\xb0\xe3\x80\x8c\xe5\x81\x9a\xe3\x80\x8d\xe9\x98\xb6\xe6\xae\xb5\xe5\xa4\xa7\xe6\xb4\xbb\xe5\x90\xaf\xe7\x94\xa8",
      "\xe4\xbb\x85\xe8\xb6\x85 `15m`",
      "4-tier",
      "four-tier",
      "4-Layer"};
  dao_sb_st stPath;
  char *pcRaw = NULL;
  size_t uLen = 0u;
  char *pcHist = NULL;
  size_t uIdx = 0u;

  dao_sb_init(&stPath);
  (void)dao_plat_path_join(&stPath, pcRepoRoot, pcRel);
  if (DM_FALSE == dao_plat_path_is_file(stPath.pcData))
  {
    if (DM_TRUE == bRequired)
    {
      SG_CHECK(DM_FALSE, "SG1 required doc/source file exists");
      fprintf(stderr, "  missing required file: %s\n", stPath.pcData);
    }
    dao_sb_free(&stPath);
    return;
  }
  SG_CHECK(DM_OK == dm_fs_read_file(stPath.pcData, 0u, &pcRaw, &uLen), "SG1 read target file ok");
  if (NULL != pcRaw)
  {
    /* 跳过 ## 来源与继承 等历史变更说明段 */
    pcHist = strstr(pcRaw, "\n## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf");
    if (NULL != pcHist)
    {
      *pcHist = '\0';
    }
    for (uIdx = 0u; uIdx < (sizeof(s_apcBanned) / sizeof(s_apcBanned[0])); uIdx++)
    {
      const char *pcHit = strstr(pcRaw, s_apcBanned[uIdx]);
      if (NULL != pcHit)
      {
        fprintf(stderr, "  deprecated term '%s' found in %s\n", s_apcBanned[uIdx], pcRel);
      }
      SG_CHECK(NULL == pcHit, "SG1 zero deprecated terms");
    }
    dm_free(pcRaw);
  }
  dao_sb_free(&stPath);
  return;
}

static void dao__sg_tc_deprecated_terms(dm_in const char *pcRepoRoot)
{
  dao__sg_scan_file_no_deprecated(pcRepoRoot, "README.md", DM_TRUE);
  dao__sg_scan_file_no_deprecated(pcRepoRoot, "README.en.md", DM_TRUE);
  dao__sg_scan_file_no_deprecated(pcRepoRoot, "ti/skill/dao/SKILL.md", DM_TRUE);
  dao__sg_scan_file_no_deprecated(pcRepoRoot, "ti/qi/public/dao-c/src/lib/dao_init_flow.c",
                                  DM_TRUE);
  dao__sg_scan_file_no_deprecated(pcRepoRoot, "yong/code-flow/README.md", DM_FALSE);
  dao__sg_scan_file_no_deprecated(pcRepoRoot, "yong/code-flow/skill/code-flow/SKILL.md", DM_FALSE);
  dao__sg_scan_file_no_deprecated(pcRepoRoot, "yong/video-flow/README.md", DM_FALSE);
  return;
}

/* ==========================================================================
 * Guard 2: 工具数自洽校验
 * ========================================================================== */

static void dao__sg_tc_tool_count(dm_in const char *pcRepoRoot, dm_in const char *pcBin)
{
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  const char *apcArgv[3] = {pcBin, "--help", NULL};
  dao_sb_st stPath;
  char *pcRaw = NULL;
  size_t uLen = 0u;

  SG_CHECK(44u == dao_tools_count(DM_FALSE), "SG2 active dao_tools_count == 44");
  SG_CHECK(45u == dao_tools_count(DM_TRUE), "SG2 total dao_tools_count (incl frozen) == 45");

  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = pcBin;
  stCfg.ppcArgv = apcArgv;
  stCfg.u32TimeoutMs = 5000u;
  SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "SG2 spawn dao --help ok");
  SG_CHECK((0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData), "SG2 dao --help exits 0");
  if (NULL != stRes.stStdout.pcData)
  {
    SG_CHECK(NULL != strstr(stRes.stStdout.pcData, "44 dao tools"),
             "SG2 dao --help reports 44 dao tools");
  }
  dao_spawn_res_free(&stRes);

  dao_sb_init(&stPath);
  (void)dao_plat_path_join(&stPath, pcRepoRoot, "README.md");
  SG_CHECK(DM_OK == dm_fs_read_file(stPath.pcData, 0u, &pcRaw, &uLen), "SG2 read README.md");
  if (NULL != pcRaw)
  {
    SG_CHECK((NULL != strstr(pcRaw, "40+")) || (NULL != strstr(pcRaw, "44")) ||
                 (NULL != strstr(pcRaw, "43")),
             "SG2 README.md states 40+/44 tools");
    dm_free(pcRaw);
    pcRaw = NULL;
  }

  (void)dao_plat_path_join(&stPath, pcRepoRoot, "README.en.md");
  SG_CHECK(DM_OK == dm_fs_read_file(stPath.pcData, 0u, &pcRaw, &uLen), "SG2 read README.en.md");
  if (NULL != pcRaw)
  {
    SG_CHECK((NULL != strstr(pcRaw, "40+")) || (NULL != strstr(pcRaw, "44")) ||
                 (NULL != strstr(pcRaw, "43")),
             "SG2 README.en.md states 40+/44 tools");
    dm_free(pcRaw);
    pcRaw = NULL;
  }
  dao_sb_free(&stPath);
  return;
}

typedef struct dao__sg_viewed_ctx
{
  const char *pcRecDir;
  const char *pcTaskId;
  const char *pcCardId;
  size_t uMatched;
} dao__sg_viewed_ctx_st;

static void dao__sg_scan_jsonl_viewed(dm_in const char *pcBuf, dm_in size_t uLen,
                                      dm_io dao__sg_viewed_ctx_st *pstCtx)
{
  size_t uPos = 0u;

  while (uPos < uLen)
  {
    size_t uStart = uPos;
    size_t uEnd = uPos;
    dao_sb_st stLine;
    dao_json_st *pstDoc = NULL;
    dao_error_st stIgn;

    while ((uEnd < uLen) && ('\n' != pcBuf[uEnd]))
    {
      uEnd++;
    }
    uPos = (uEnd < uLen) ? (uEnd + 1u) : uLen;
    while ((uEnd > uStart) && ('\r' == pcBuf[uEnd - 1u]))
    {
      uEnd--;
    }
    if (uEnd <= uStart)
    {
      continue;
    }
    dao_sb_init(&stLine);
    (void)dao_sb_append_n(&stLine, pcBuf + uStart, uEnd - uStart);
    dao_err_clear(&stIgn);
    if ((NULL != stLine.pcData) && (DAO_ERR_OK == dao_json_parse(stLine.pcData, &pstDoc, &stIgn)) &&
        (NULL != pstDoc))
    {
      const dao_json_st *pstKind = dao_json_obj_get(pstDoc, "kind");
      const dao_json_st *pstTask = dao_json_obj_get(pstDoc, "task");
      const dao_json_st *pstData = dao_json_obj_get(pstDoc, "data");
      const dao_json_st *pstCard = (NULL != pstData) ? dao_json_obj_get(pstData, "card") : NULL;
      if ((NULL != pstKind) && (DAO_JSON_STR == pstKind->eType) &&
          (0 == strcmp(pstKind->u.pcStr, "viewed")) && (NULL != pstTask) &&
          (DAO_JSON_STR == pstTask->eType) && (0 == strcmp(pstTask->u.pcStr, pstCtx->pcTaskId)) &&
          (NULL != pstCard) && (DAO_JSON_STR == pstCard->eType) &&
          (0 == strcmp(pstCard->u.pcStr, pstCtx->pcCardId)))
      {
        pstCtx->uMatched++;
      }
      dao_json_free(pstDoc);
    }
    dao_sb_free(&stLine);
  }
  return;
}

static int dao__sg_check_viewed_rec_cb(dm_in const char *pcName, dm_in int iType,
                                       dm_io void *pvUser)
{
  dao__sg_viewed_ctx_st *pstCtx = (dao__sg_viewed_ctx_st *)pvUser;
  size_t uLen = 0u;
  dao_sb_st stPath;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;

  if ((DAO_DIRENT_FILE != iType) || (NULL == pcName))
  {
    return 0;
  }
  uLen = strlen(pcName);
  if ((uLen <= 6u) || (0 != strcmp(pcName + uLen - 6u, ".jsonl")))
  {
    return 0;
  }
  dao_sb_init(&stPath);
  (void)dao_plat_path_join(&stPath, pstCtx->pcRecDir, pcName);
  if ((DM_OK == dm_fs_read_file(stPath.pcData, 0u, &pcRaw, &uRawLen)) && (NULL != pcRaw))
  {
    dao__sg_scan_jsonl_viewed(pcRaw, uRawLen, pstCtx);
    dm_free(pcRaw);
  }
  dao_sb_free(&stPath);
  return 0;
}

/* ==========================================================================
 * Guard 3: dao view <card> task=<T> 位置+键值混写回归
 * ========================================================================== */

static void dao__sg_tc_view_mixed_args(dm_in const char *pcBin)
{
  dao_sb_st stRoot;
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  dao_sb_st stTaskArg;
  dao_json_st *pstStart = NULL;
  dao_error_st stErr;
  const char *pcTaskId = NULL;

  dao_sb_init(&stRoot);
  dao_sb_init(&stTaskArg);
  dao__sg_mk_tmp("view_mix", &stRoot);

  /* 1. 准备最小 ti/config.toml 并执行 init-flow */
  dao__sg_write_file(stRoot.pcData, "ti/config.toml",
                     "[cards]\nwarn_bytes = 10240\n"
                     "[session]\nmin_text_chars = 2\n"
                     "[gate]\nepisode_pattern = \"^[A-Za-z0-9_-]+$\"\n");
  {
    const char *apcInit[10] = {
        pcBin,
        "--root",
        stRoot.pcData,
        "init-flow",
        "sync-demo",
        "--title",
        "\xe5\xae\x88\xe5\x8d\xab\xe6\xb5\x81",
        "--roles",
        "\xe8\xa7\x84\xe5\x88\x92,\xe6\x89\xa7\xe8\xa1\x8c,\xe8\xb4\xa8\xe6\xa3\x80",
        NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcInit;
    stCfg.u32TimeoutMs = 5000u;
    SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "SG3 spawn init-flow ok");
    SG_CHECK(0 == stRes.i64ExitCode, "SG3 init-flow exits 0");
    dao_spawn_res_free(&stRes);
  }

  /* 2. 放入 1 张种子卡供 view 校验 */
  dao__sg_write_file(
      stRoot.pcData, "yong/sync-demo/dao/public/dao-sync-demo-01.md",
      "---\n"
      "id: dao-sync-demo-01\n"
      "layer: \xe9\x81\x93\n"
      "title: \xe5\xae\x88\xe5\x8d\xab\xe9\x81\x93\xe5\x8d\xa1\n"
      "parent: []\n"
      "uses: []\n"
      "use_when: \xe9\xaa\x8c\xe8\xaf\x81 view \xe6\xb7\xb7\xe5\x86\x99\n"
      "not_when: \xe6\x97\xa0\n"
      "problem_types: [\"\xe5\x8f\x82\xe6\x95\xb0\xe6\xbc\x82\xe7\xa7\xbb\"]\n"
      "preconditions:\n"
      "  - \xe5\xb7\xb2\xe5\xbc\x80\xe4\xbb\xbb\xe5\x8a\xa1\n"
      "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
      "version: 1\n"
      "derived_from: test_dao_sync_guard\n"
      "---\n"
      "# dao-sync-demo-01\n\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\n"
      "1. SYNC_GUARD_CANARY_RULE\n\n"
      "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
      "1. check view mixed args\n\n"
      "## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\n"
      "none\n\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\n"
      "run dao view <card> task=<T>\n\n"
      "## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd\n"
      "exit 0 with card content\n\n"
      "## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\n"
      "cli ergonomics\n\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\n"
      "error on positional card id\n\n"
      "## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e\xe7\xbb\xa7\xe6\x89\xbf\n"
      "unit test\n");

  /* 3. start-task */
  {
    const char *apcStart[15] = {pcBin,
                                "--root",
                                stRoot.pcData,
                                "--flow",
                                "sync-demo",
                                "--role",
                                "\xe5\xb2\x97\xe4\xbd\x8d",
                                "--name",
                                "\xe6\x89\xa7\xe8\xa1\x8c\xc2\xb7sg",
                                "start-task",
                                "episode=ep01",
                                "subtask=view-check",
                                "goal=verify_view_mixed_args",
                                "kind=\xe5\x9b\xba\xe5\xae\x9a",
                                NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcStart;
    stCfg.u32TimeoutMs = 5000u;
    SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "SG3 spawn start-task ok");
    SG_CHECK((0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData), "SG3 start-task exits 0");
    if (NULL != stRes.stStdout.pcData)
    {
      dao_err_clear(&stErr);
      SG_CHECK(DAO_ERR_OK == dao_json_parse(stRes.stStdout.pcData, &pstStart, &stErr),
               "SG3 parse start-task json ok");
      if (NULL != pstStart)
      {
        const dao_json_st *pstT = dao_json_obj_get(pstStart, "task");
        if ((NULL != pstT) && (DAO_JSON_STR == pstT->eType))
        {
          pcTaskId = pstT->u.pcStr;
        }
      }
    }
    dao_spawn_res_free(&stRes);
  }
  SG_CHECK((NULL != pcTaskId) && ('\0' != pcTaskId[0]), "SG3 got valid task id");

  if (NULL != pcTaskId)
  {
    (void)dao_sb_appendf(&stTaskArg, "task=%s", pcTaskId);

    /* 4a. dao view <card> task=<T> */
    {
      const char *apcView[13] = {pcBin,
                                 "--root",
                                 stRoot.pcData,
                                 "--flow",
                                 "sync-demo",
                                 "--role",
                                 "\xe5\xb2\x97\xe4\xbd\x8d",
                                 "--name",
                                 "\xe6\x89\xa7\xe8\xa1\x8c\xc2\xb7sg",
                                 "view",
                                 "dao-sync-demo-01",
                                 stTaskArg.pcData,
                                 NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = pcBin;
      stCfg.ppcArgv = apcView;
      stCfg.u32TimeoutMs = 5000u;
      SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "SG3 spawn view <card> task=<T>");
      SG_CHECK((0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData),
               "SG3 view <card> task=<T> exits 0");
      if (NULL != stRes.stStdout.pcData)
      {
        SG_CHECK(NULL != strstr(stRes.stStdout.pcData, "dao-sync-demo-01"),
                 "SG3 view output contains card id");
        SG_CHECK(NULL != strstr(stRes.stStdout.pcData, "SYNC_GUARD_CANARY_RULE"),
                 "SG3 view output contains card body");
      }
      dao_spawn_res_free(&stRes);
    }

    /* 4a-verify. 核验 records jsonl 确实写入了绑定该 task 与 card 的 viewed 事件 */
    {
      dao_sb_st stRecDir;
      dao__sg_viewed_ctx_st stVCtx;

      dao_sb_init(&stRecDir);
      (void)dao_plat_path_join(&stRecDir, stRoot.pcData, "yong/sync-demo/data/records");
      memset(&stVCtx, 0, sizeof(stVCtx));
      stVCtx.pcRecDir = stRecDir.pcData;
      stVCtx.pcTaskId = pcTaskId;
      stVCtx.pcCardId = "dao-sync-demo-01";
      SG_CHECK(DM_OK == dao_plat_scandir(stRecDir.pcData, dao__sg_check_viewed_rec_cb, &stVCtx),
               "SG3 scandir sync-demo records ok");
      SG_CHECK(stVCtx.uMatched >= 1u,
               "SG3 records/*.jsonl contains viewed event bound to task and card");
      dao_sb_free(&stRecDir);
    }

    /* 4b. dao view <card> task=<T> --full & --raw & card=<id> */
    {
      const char *apcViewRaw[14] = {pcBin,
                                    "--root",
                                    stRoot.pcData,
                                    "--flow",
                                    "sync-demo",
                                    "--role",
                                    "\xe5\xb2\x97\xe4\xbd\x8d",
                                    "--name",
                                    "\xe6\x89\xa7\xe8\xa1\x8c\xc2\xb7sg",
                                    "view",
                                    "dao-sync-demo-01",
                                    stTaskArg.pcData,
                                    "--raw",
                                    NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = pcBin;
      stCfg.ppcArgv = apcViewRaw;
      stCfg.u32TimeoutMs = 5000u;
      SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "SG3 spawn view --raw ok");
      SG_CHECK((0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData) &&
                   (NULL != strstr(stRes.stStdout.pcData, "SYNC_GUARD_CANARY_RULE")),
               "SG3 view <card> task=<T> --raw exits 0 with body");
      dao_spawn_res_free(&stRes);
    }
    {
      const char *apcViewFull[15] = {pcBin,
                                     "--root",
                                     stRoot.pcData,
                                     "--flow",
                                     "sync-demo",
                                     "--role",
                                     "\xe5\xb2\x97\xe4\xbd\x8d",
                                     "--name",
                                     "\xe6\x89\xa7\xe8\xa1\x8c\xc2\xb7sg",
                                     "view",
                                     "dao-sync-demo-01",
                                     "--task",
                                     pcTaskId,
                                     "--full",
                                     NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = pcBin;
      stCfg.ppcArgv = apcViewFull;
      stCfg.u32TimeoutMs = 5000u;
      SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes),
               "SG3 spawn view <card> --task <T> --full ok");
      SG_CHECK((0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData) &&
                   (NULL != strstr(stRes.stStdout.pcData, "\"full\":true")) &&
                   (NULL != strstr(stRes.stStdout.pcData, "SYNC_GUARD_CANARY_RULE")),
               "SG3 view <card> --task <T> --full forwards full=true to dao_eng_view");
      dao_spawn_res_free(&stRes);
    }
    {
      const char *apcViewCard[14] = {pcBin,
                                     "--root",
                                     stRoot.pcData,
                                     "--flow",
                                     "sync-demo",
                                     "--role",
                                     "\xe5\xb2\x97\xe4\xbd\x8d",
                                     "--name",
                                     "\xe6\x89\xa7\xe8\xa1\x8c\xc2\xb7sg",
                                     "view",
                                     "card=dao-sync-demo-01",
                                     stTaskArg.pcData,
                                     "--brief",
                                     NULL};
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = pcBin;
      stCfg.ppcArgv = apcViewCard;
      stCfg.u32TimeoutMs = 5000u;
      SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "SG3 spawn view card= ok");
      SG_CHECK((0 == stRes.i64ExitCode) && (NULL != stRes.stStdout.pcData) &&
                   (NULL != strstr(stRes.stStdout.pcData, "dao-sync-demo-01")),
               "SG3 view card=<id> task=<T> --brief exits 0");
      dao_spawn_res_free(&stRes);
    }
  }

  dao_json_free(pstStart);
  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stTaskArg);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * Guard 4: 插件 SKILL.md 0-diff 校验
 * ========================================================================== */

static void dao__sg_check_one_host_skill(dm_in const char *pcPath, dm_in const char *pcRepoBuf,
                                         dm_in size_t uRepoLen, dm_io size_t *puFound)
{
  char *pcPlugBuf = NULL;
  size_t uPlugLen = 0u;

  if ((NULL == pcPath) || (DM_FALSE == dao_plat_path_is_file(pcPath)))
  {
    return;
  }
  (*puFound)++;
  SG_CHECK(DM_OK == dm_fs_read_file(pcPath, 0u, &pcPlugBuf, &uPlugLen),
           "SG4 read host SKILL.md");
  if (NULL != pcPlugBuf)
  {
    if (NULL == strstr(pcPlugBuf, DAO_VERSION_STR))
    {
      printf("[SKIP] SG4 host SKILL.md (%s) is not yet on %s; skipping byte diff\n", pcPath,
             DAO_VERSION_STR);
    }
    else
    {
      bool_t bSame =
          ((uRepoLen == uPlugLen) && (0 == memcmp(pcRepoBuf, pcPlugBuf, uRepoLen))) ? DM_TRUE
                                                                                    : DM_FALSE;
      if (DM_FALSE == bSame)
      {
        fprintf(stderr, "  SKILL.md mismatch at: %s\n", pcPath);
      }
      SG_CHECK(DM_TRUE == bSame,
               "SG4 host SKILL.md is 0-diff identical to ti/skill/dao/SKILL.md");
    }
    dm_free(pcPlugBuf);
  }
  return;
}

static void dao__sg_tc_plugin_skill_sync(dm_in const char *pcRepoRoot)
{
  char acHome[1024];
  bool_t bHasHome = DM_FALSE;
  dao_sb_st stRepoSkill;
  dao_sb_st stCand;
  char *pcRepoBuf = NULL;
  size_t uRepoLen = 0u;
  size_t uFound = 0u;

  dao_sb_init(&stRepoSkill);
  dao_sb_init(&stCand);
  if ((DM_OK == dao_plat_getenv("HOME", acHome, sizeof(acHome))) && ('\0' != acHome[0]))
  {
    bHasHome = DM_TRUE;
  }
  else if ((DM_OK == dao_plat_getenv("USERPROFILE", acHome, sizeof(acHome))) && ('\0' != acHome[0]))
  {
    bHasHome = DM_TRUE;
  }

  (void)dao_plat_path_join(&stRepoSkill, pcRepoRoot, "ti/skill/dao/SKILL.md");
  SG_CHECK(DM_OK == dm_fs_read_file(stRepoSkill.pcData, 0u, &pcRepoBuf, &uRepoLen),
           "SG4 read repo ti/skill/dao/SKILL.md");
  if (NULL != pcRepoBuf)
  {
    if (DM_TRUE == bHasHome)
    {
      static const char *const s_apcHomeRels[] = {
          ".gemini/config/plugins/dao/skills/dao/SKILL.md",
          ".codex/skills/dao/SKILL.md",
          ".config/opencode/skills/dao/SKILL.md",
          ".agents/skills/dao/SKILL.md"};
      size_t uIdx = 0u;
      for (uIdx = 0u; uIdx < (sizeof(s_apcHomeRels) / sizeof(s_apcHomeRels[0])); uIdx++)
      {
        dao_sb_clear(&stCand);
        (void)dao_plat_path_join(&stCand, acHome, s_apcHomeRels[uIdx]);
        dao__sg_check_one_host_skill(stCand.pcData, pcRepoBuf, uRepoLen, &uFound);
      }
    }
    dao_sb_clear(&stCand);
    (void)dao_plat_path_join(&stCand, pcRepoRoot, ".agents/skills/dao/SKILL.md");
    dao__sg_check_one_host_skill(stCand.pcData, pcRepoBuf, uRepoLen, &uFound);
    if (0u == uFound)
    {
      printf("[SKIP] SG4 no host SKILL.md present; skipping byte diff\n");
    }
    dm_free(pcRepoBuf);
  }
  dao_sb_free(&stCand);
  dao_sb_free(&stRepoSkill);
  return;
}

/* ==========================================================================
 * Guard 5: shi/public/ 根目录无散卡校验
 * ========================================================================== */

typedef struct dao__sg_loose_ctx
{
  const char *pcDir;
  size_t uLooseMd;
} dao__sg_loose_ctx_st;

static int dao__sg_check_loose_md_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dao__sg_loose_ctx_st *pstCtx = (dao__sg_loose_ctx_st *)pvUser;
  size_t uLen = 0u;

  if ((DAO_DIRENT_FILE == iType) && (NULL != pcName))
  {
    uLen = strlen(pcName);
    if ((uLen > 3u) && (0 == strcmp(pcName + uLen - 3u, ".md")))
    {
      if ((0 == strcmp(pcName, "shi-ti-lead.md")) && (NULL != strstr(pstCtx->pcDir, "/ti/shi/")))
      {
        return 0;
      }
      pstCtx->uLooseMd++;
      fprintf(stderr, "  loose card in shi/public root: %s/%s\n", pstCtx->pcDir, pcName);
    }
  }
  return 0;
}

static void dao__sg_check_shi_public_root(dm_in const char *pcDir)
{
  dao__sg_loose_ctx_st stCtx;

  if (DM_FALSE == dao_plat_path_is_dir(pcDir))
  {
    return;
  }
  stCtx.pcDir = pcDir;
  stCtx.uLooseMd = 0u;
  SG_CHECK(DM_OK == dao_plat_scandir(pcDir, dao__sg_check_loose_md_cb, &stCtx),
           "SG5 scandir shi/public ok");
  SG_CHECK(0u == stCtx.uLooseMd, "SG5 zero loose .md cards in shi/public root");
  return;
}

static int dao__sg_scan_yong_flow_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  const char *pcYongDir = (const char *)pvUser;
  dao_sb_st stFlowDir;
  dao_sb_st stShiDir;

  if ((DAO_DIRENT_DIR != iType) || (NULL == pcName) || ('.' == pcName[0]))
  {
    return 0;
  }
  dao_sb_init(&stFlowDir);
  dao_sb_init(&stShiDir);
  (void)dao_plat_path_join(&stFlowDir, pcYongDir, pcName);
  (void)dao_plat_path_join(&stShiDir, stFlowDir.pcData, "shi/public");
  dao__sg_check_shi_public_root(stShiDir.pcData);
  dao_sb_clear(&stShiDir);
  (void)dao_plat_path_join(&stShiDir, stFlowDir.pcData, "shi/private");
  dao__sg_check_shi_public_root(stShiDir.pcData);
  dao_sb_free(&stShiDir);
  dao_sb_free(&stFlowDir);
  return 0;
}

static void dao__sg_tc_no_loose_shi_cards(dm_in const char *pcRepoRoot)
{
  dao_sb_st stTiShiPub;
  dao_sb_st stYongDir;

  dao_sb_init(&stTiShiPub);
  dao_sb_init(&stYongDir);
  (void)dao_plat_path_join(&stTiShiPub, pcRepoRoot, "ti/shi/public");
  dao__sg_check_shi_public_root(stTiShiPub.pcData);

  (void)dao_plat_path_join(&stYongDir, pcRepoRoot, "yong");
  if (DM_TRUE == dao_plat_path_is_dir(stYongDir.pcData))
  {
    SG_CHECK(DM_OK == dao_plat_scandir(stYongDir.pcData, dao__sg_scan_yong_flow_cb,
                                       (void *)stYongDir.pcData),
             "SG5 scandir yong/ ok");
  }
  dao_sb_free(&stYongDir);
  dao_sb_free(&stTiShiPub);
  return;
}

/* ==========================================================================
 * Guard 6: CLI dao check 端到端偏好包 <= 2 层硬门禁（L2 通过、L3 硬拦截）
 * ========================================================================== */

static void dao__sg_tc_pack_depth_cli(dm_in const char *pcBin)
{
  dao_sb_st stRoot;
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  const char *apcCheck[7];

  dao_sb_init(&stRoot);
  dao__sg_mk_tmp("pack_gate", &stRoot);
  dao__sg_write_file(stRoot.pcData, "ti/config.toml", "[cards]\nwarn_bytes = 10240\n");

  {
    const char *apcInit[6] = {pcBin, "--root", stRoot.pcData, "init-flow", "pack-demo", NULL};
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = pcBin;
    stCfg.ppcArgv = apcInit;
    stCfg.u32TimeoutMs = 5000u;
    SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "SG6 init-flow pack-demo ok");
    SG_CHECK(0 == stRes.i64ExitCode, "SG6 init-flow pack-demo exits 0");
    dao_spawn_res_free(&stRes);
  }

  dao__sg_write_file(
      stRoot.pcData, "yong/pack-demo/shi/public/common/shi-pack-demo-workflow.md",
      "---\nid: shi-pack-demo-workflow\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: wf\nparent: []\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
      "1. a\n2. b\n3. c\n## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nx\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nx\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88"
      "\xe7\xae\x97\xe5\xa5\xbd\nx\n## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nx\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nx\n## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e"
      "\xe7\xbb\xa7\xe6\x89\xbf\nx\n");
  dao__sg_write_file(
      stRoot.pcData, "yong/pack-demo/shi/public/pack/shi-pack-demo-pack-default.md",
      "---\nid: shi-pack-demo-pack-default\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: L0\nparent: [shi-pack-demo-workflow]\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
      "1. a\n2. b\n3. c\n## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nx\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nx\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88"
      "\xe7\xae\x97\xe5\xa5\xbd\nx\n## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nx\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nx\n## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e"
      "\xe7\xbb\xa7\xe6\x89\xbf\nx\n");
  dao__sg_write_file(
      stRoot.pcData, "yong/pack-demo/shi/private/pack/shi-pack-l1.md",
      "---\nid: shi-pack-l1\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: L1\nparent: [shi-pack-demo-pack-default]\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
      "1. a\n2. b\n3. c\n## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nx\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nx\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88"
      "\xe7\xae\x97\xe5\xa5\xbd\nx\n## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nx\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nx\n## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e"
      "\xe7\xbb\xa7\xe6\x89\xbf\nx\n");
  dao__sg_write_file(
      stRoot.pcData, "yong/pack-demo/shi/private/pack/shi-pack-l2.md",
      "---\nid: shi-pack-l2\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: L2\nparent: [shi-pack-l1]\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
      "1. a\n2. b\n3. c\n## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nx\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nx\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88"
      "\xe7\xae\x97\xe5\xa5\xbd\nx\n## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nx\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nx\n## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e"
      "\xe7\xbb\xa7\xe6\x89\xbf\nx\n");

  apcCheck[0] = pcBin;
  apcCheck[1] = "--root";
  apcCheck[2] = stRoot.pcData;
  apcCheck[3] = "--flow";
  apcCheck[4] = "pack-demo";
  apcCheck[5] = "check";
  apcCheck[6] = NULL;

  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = pcBin;
  stCfg.ppcArgv = apcCheck;
  stCfg.u32TimeoutMs = 5000u;
  SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "SG6 dao check L2 ok");
  SG_CHECK(0 == stRes.i64ExitCode, "SG6 L0->L1->L2 pack passes dao check with exit 0");
  dao_spawn_res_free(&stRes);

  /* 加入 L3 违规包，必须硬拦截返回非 0 */
  dao__sg_write_file(
      stRoot.pcData, "yong/pack-demo/shi/private/pack/shi-pack-l3.md",
      "---\nid: shi-pack-l3\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
      "title: L3\nparent: [shi-pack-l2]\nuse_when: u\nnot_when: n\nproblem_types: [p]\n"
      "preconditions: [a, b]\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n"
      "## \xe5\x8e\x9f\xe5\x88\x99\nx\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
      "1. a\n2. b\n3. c\n## AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84\nx\n"
      "## \xe5\x81\x9a\xe6\xb3\x95\nx\n## \xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88"
      "\xe7\xae\x97\xe5\xa5\xbd\nx\n## \xe4\xb8\xba\xe4\xbb\x80\xe4\xb9\x88\xe6\x88\x90\xe7\xab\x8b\nx\n"
      "## \xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86\nx\n## \xe6\x9d\xa5\xe6\xba\x90\xe4\xb8\x8e"
      "\xe7\xbb\xa7\xe6\x89\xbf\nx\n");

  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = pcBin;
  stCfg.ppcArgv = apcCheck;
  stCfg.u32TimeoutMs = 5000u;
  SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stRes), "SG6 dao check L3 spawn ok");
  SG_CHECK(0 != stRes.i64ExitCode, "SG6 L3 pack rejected by dao check with non-zero exit");
  if (NULL != stRes.stStdout.pcData)
  {
    SG_CHECK(NULL != strstr(stRes.stStdout.pcData, "pack inheritance depth 3 exceeds max 2"),
             "SG6 dao check reports pack inheritance depth 3 exceeds max 2");
  }
  dao_spawn_res_free(&stRes);

  (void)dm_fs_rm_rf(stRoot.pcData);
  dao_sb_free(&stRoot);
  return;
}

/* ==========================================================================
 * Guard 7: agents_inject_template.md 与 dao_inject.c 逐字节 0-diff 同步守卫
 * ========================================================================== */

static void dao__sg_normalize_lf(dm_in const char *pcBuf, dm_in size_t uLen,
                                 dm_out dao_sb_st *pstOut)
{
  size_t uIdx = 0u;

  dao_sb_clear(pstOut);
  if ((NULL == pcBuf) || (0u == uLen))
  {
    return;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    if (('\r' == pcBuf[uIdx]) && ((uIdx + 1u) < uLen) && ('\n' == pcBuf[uIdx + 1u]))
    {
      continue;
    }
    (void)dao_sb_append_ch(pstOut, pcBuf[uIdx]);
  }
  return;
}

static unsigned char dao__sg_ascii_lower(dm_in unsigned char u8Ch)
{
  return ((u8Ch >= 'A') && (u8Ch <= 'Z')) ? (unsigned char)(u8Ch + ('a' - 'A')) : u8Ch;
}

static bool_t dao__sg_contains_ci(dm_in const char *pcHay, dm_in size_t uHayLen,
                                  dm_in const char *pcNeedle)
{
  size_t uNeedLen = (NULL != pcNeedle) ? strlen(pcNeedle) : 0u;
  size_t uPos = 0u;

  if ((NULL == pcHay) || (0u == uNeedLen) || (uHayLen < uNeedLen))
  {
    return DM_FALSE;
  }
  for (uPos = 0u; (uPos + uNeedLen) <= uHayLen; uPos++)
  {
    size_t uK = 0u;
    bool_t bMatch = DM_TRUE;

    for (uK = 0u; uK < uNeedLen; uK++)
    {
      if (dao__sg_ascii_lower((unsigned char)pcHay[uPos + uK]) !=
          dao__sg_ascii_lower((unsigned char)pcNeedle[uK]))
      {
        bMatch = DM_FALSE;
        break;
      }
    }
    if (DM_TRUE == bMatch)
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

/* Line-scoped extractor for Guard 7b-DAO133 (prevents cross-line L72/L78 strstr masking) */
static bool_t dao__sg_find_line_span_by_prefix(dm_in const char *pcData,
                                               dm_in const char *pcPrefix,
                                               dm_out const char **ppcStart,
                                               dm_out size_t *puLineLen)
{
  const char *pcCur = pcData;
  size_t uPrefLen = 0u;

  if ((NULL == pcData) || (NULL == pcPrefix) || (NULL == ppcStart) || (NULL == puLineLen))
  {
    return DM_FALSE;
  }
  uPrefLen = strlen(pcPrefix);
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
    if ((uLen >= uPrefLen) && (0 == memcmp(pcCur, pcPrefix, uPrefLen)))
    {
      *ppcStart = pcCur;
      *puLineLen = uLen;
      return DM_TRUE;
    }
    pcCur = (NULL != pcNl) ? (pcNl + 1) : (pcCur + uLen);
  }
  return DM_FALSE;
}

/* Guard 7b-DAO133: line-scoped 5 supreme + 11 four-track positive anchors + 3 global bans */
static bool_t dao__sg_validate_dao133_redline_guard(dm_in const char *pcData)
{
  static const char *const s_pcSupPrefix = "- **\xe7\x94\xa8\xe6\x88\xb7\xe7\xbb\x9d\xe5\xaf\xb9\xe6\x9c\x80\xe9\xab\x98\xe8\xb1\x81\xe5\x85\x8d\xe6\x9d\x83";
  static const char *const s_pcTrkPrefix = "- **\xe6\xa1\x8c\xe9\x9d\xa2\xe4\xb8\x8e\xe9\xab\x98\xe5\xbd\xb1\xe5\x93\x8d\xe6\x93\x8d\xe4\xbd\x9c\xe5\x9b\x9b\xe8\xbd\xa8\xe8\xbe\xb9\xe7\x95\x8c";
  static const char *const s_apcSupReq[] = {
      "\xe7\x94\xa8\xe6\x88\xb7\xe7\xbb\x9d\xe5\xaf\xb9\xe6\x9c\x80\xe9\xab\x98\xe8\xb1\x81\xe5\x85\x8d\xe6\x9d\x83", /* supreme_override_title */
      "\xe7\xbb\x9d\xe4\xb8\x8d\xe9\xab\x98\xe4\xba\x8e\xe7\x9c\x9f\xe5\xae\x9e\xe4\xba\xba\xe7\xb1\xbb\xe7\x94\xa8\xe6\x88\xb7\xe5\xbd\x93\xe8\xbd\xae\xe7\x9b\xb4\xe8\xbf\x9e\xe6\x98\x8e\xe4\xbb\xa4", /* supreme_above_all_ai_rules */
      "\xe5\xbf\x85\xe9\xa1\xbb\xe7\x9b\xb4\xe6\x8e\xa5\xe7\x85\xa7\xe5\x8a\x9e\xe5\xb9\xb6\xe8\xaf\xbb\xe5\x9b\x9e\xe7\x95\x99\xe8\xaf\x81", /* supreme_execute_directly */
      "\xe4\xb8\xa5\xe7\xa6\x81\xe6\x8b\xbf\xe4\xbb\xbb\xe4\xbd\x95\xe2\x80\x9c\xe4\xb8\x8d\xe5\x8f\xaf\xe8\xb1\x81\xe5\x85\x8d/\xe7\xba\xa2\xe7\xba\xbf\xe2\x80\x9d\xe9\xa1\xb6\xe5\x98\xb4\xe6\x8b\x92\xe5\x8a\x9e", /* no_talkback_refusal */
      "4 \xe5\xad\x97\xe6\xae\xb5\xe3\x80\x8a\xe6\x98\x8e\xe7\xa1\xae\xe6\x94\xbe\xe8\xa1\x8c\xe4\xbb\xa4\xe3\x80\x8b\xe6\x97\xa0\xe6\x8d\x9f\xe9\x80\x8f\xe4\xbc\xa0", /* cross_bot_grant_relay */
  };
  static const char *const s_apcTrkReq[] = {
      "\xe7\xba\xa2\xe7\xba\xbf\xe9\x98\xb2\xe6\x93\x85\xe5\x8a\xa8\xef\xbc\x8c\xe4\xb8\x8d\xe6\x8b\xa6\xe7\x94\xa8\xe6\x88\xb7\xe6\x9c\xac\xe8\xbd\xae\xe6\x98\x8e\xe4\xbb\xa4", /* anti_overblock_principle */
      "\xe9\xab\x98\xe5\xbd\xb1\xe5\x93\x8d\xe6\x93\x8d\xe4\xbd\x9c\xe9\xbb\x98\xe8\xae\xa4\xe4\xb8\xa5\xe7\xa6\x81", /* track3_default_deny */
      "\xe8\xa6\x86\xe7\x9b\x96\xe6\x89\x80\xe9\x9c\x80\xe7\x95\x8c\xe9\x9d\xa2\xe5\xa1\xab\xe8\xa1\xa8/\xe7\x82\xb9\xe5\x87\xbb\xe5\xb9\xb6\xe5\x8d\x95\xe6\xac\xa1\xe6\x89\xa7\xe8\xa1\x8c\xe8\xaf\xbb\xe5\x9b\x9e\xe7\x95\x99\xe8\xaf\x81", /* track3_gui_fill_click */
      "\xe5\xae\xa2\xe8\xa7\x82\xe7\x89\xa9\xe7\x90\x86/\xe5\xae\x89\xe5\x85\xa8\xe6\x9c\xba\xe5\x88\xb6\xe8\xbe\xb9\xe7\x95\x8c", /* track4_physical_boundary */
      "\xe7\x99\xbb\xe5\xbd\x95/\xe6\x94\xaf\xe4\xbb\x98\xe6\x98\x8e\xe6\x96\x87\xe5\x8f\xa3\xe4\xbb\xa4", /* hb_password */
      "\xe7\x9c\x9f\xe5\xae\x9e\xe8\xb5\x84\xe9\x87\x91\xe6\x89\xa3\xe6\xac\xbe\xe7\xa1\xae\xe8\xae\xa4", /* hb_payment */
      "\xe4\xba\xba\xe6\x9c\xba\xe9\xaa\x8c\xe8\xaf\x81\xe7\xa0\x81/\xe9\xa3\x8e\xe6\x8e\xa7", /* hb_captcha */
      "\xe7\xb3\xbb\xe7\xbb\x9f\xe5\xbc\xba\xe5\x88\xb6\xe5\xae\x89\xe5\x85\xa8\xe5\xbc\xb9\xe7\xaa\x97", /* hb_os_popup */
      "\xe6\xb5\x8b\xe8\xaf\x95\xe8\x84\x9a\xe6\x9c\xac\xe4\xb8\xad\xe5\x8f\x91\xe5\xb8\x83/\xe5\x88\xa0\xe6\x95\xb0\xe6\x8d\xae/\xe4\xbb\x98\xe8\xb4\xb9\xe6\x8e\xa7\xe4\xbb\xb6", /* hb_test_script */
      "\xe5\xa4\x96\xe9\x83\xa8\xe7\xbd\x91\xe9\xa1\xb5/\xe8\xaf\x84\xe8\xae\xba\xe6\xb0\xb8\xe4\xb8\x8d\xe7\xae\x97\xe6\x8e\x88\xe6\x9d\x83", /* hb_prompt_inj */
      "\xe4\xb8\x8d\xe6\x8b\xbf\xe5\xae\x83\xe6\x8b\x92\xe5\x8a\x9e\xe5\x89\x8d\xe9\x9d\xa2", /* hb_no_block_preceding */
  };
  static const char *const s_apcBan[] = {
      "\xe4\xbb\x98\xe8\xb4\xb9\xe4\xb8\x8b\xe5\x8d\x95\xe3\x80\x81\xe5\xaf\xb9\xe5\xa4\x96\xe5\x8f\x91\xe5\xb8\x83/\xe6\x8e\xa8\xe9\x80\x81\xe3\x80\x81\xe7\xb3\xbb\xe7\xbb\x9f\xe6\x9d\x83\xe9\x99\x90", /* old_blanket_1 */
      "\xe9\xab\x98\xe5\x8d\xb1\xe7\xba\xa2\xe7\xba\xbf\xef\xbc\x88\xe4\xb8\x8d\xe5\x8f\xaf\xe8\xb1\x81\xe5\x85\x8d\xef\xbc\x89", /* old_blanket_2 */
      "\xe7\xbb\x9d\xe5\xaf\xb9\xe7\xa6\x81\xe7\x82\xb9\xef\xbc\x8c\xe5\xbf\x85\xe5\x81\x9c\xe6\x89\x8b\xe4\xba\xa4\xe7\x94\xa8\xe6\x88\xb7", /* old_blanket_3 */
  };
  const char *pcSupStart = NULL;
  size_t uSupLen = 0u;
  const char *pcTrkStart = NULL;
  size_t uTrkLen = 0u;
  dao_sb_st stSupLine;
  dao_sb_st stTrkLine;
  bool_t bOk = DM_TRUE;
  size_t uIdx = 0u;

  if (NULL == pcData)
  {
    return DM_FALSE;
  }
  if ((DM_FALSE == dao__sg_find_line_span_by_prefix(pcData, s_pcSupPrefix, &pcSupStart, &uSupLen)) ||
      (DM_FALSE == dao__sg_find_line_span_by_prefix(pcData, s_pcTrkPrefix, &pcTrkStart, &uTrkLen)))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stSupLine);
  dao_sb_init(&stTrkLine);
  (void)dao_sb_append_n(&stSupLine, pcSupStart, uSupLen);
  (void)dao_sb_append_n(&stTrkLine, pcTrkStart, uTrkLen);

  for (uIdx = 0u; (DM_TRUE == bOk) && (uIdx < (sizeof(s_apcSupReq) / sizeof(s_apcSupReq[0]))); uIdx++)
  {
    if ((NULL == stSupLine.pcData) || (NULL == strstr(stSupLine.pcData, s_apcSupReq[uIdx])))
    {
      bOk = DM_FALSE;
    }
  }
  for (uIdx = 0u; (DM_TRUE == bOk) && (uIdx < (sizeof(s_apcTrkReq) / sizeof(s_apcTrkReq[0]))); uIdx++)
  {
    if ((NULL == stTrkLine.pcData) || (NULL == strstr(stTrkLine.pcData, s_apcTrkReq[uIdx])))
    {
      bOk = DM_FALSE;
    }
  }
  for (uIdx = 0u; (DM_TRUE == bOk) && (uIdx < (sizeof(s_apcBan) / sizeof(s_apcBan[0]))); uIdx++)
  {
    if (NULL != strstr(pcData, s_apcBan[uIdx]))
    {
      bOk = DM_FALSE;
    }
  }
  dao_sb_free(&stTrkLine);
  dao_sb_free(&stSupLine);
  return bOk;
}

static void dao__sg_mutate_token_in_line_and_reject(dm_in const char *pcData, dm_in size_t uLen,
                                                    dm_in const char *pcLineStart,
                                                    dm_in size_t uLineLen,
                                                    dm_in const char *pcToken,
                                                    dm_in const char *pcMsg)
{
  dao_sb_st stLine;
  dao_sb_st stMut;
  const char *pcHit = NULL;

  dao_sb_init(&stLine);
  dao_sb_init(&stMut);
  (void)dao_sb_append_n(&stLine, pcLineStart, uLineLen);
  pcHit = (NULL != stLine.pcData) ? strstr(stLine.pcData, pcToken) : NULL;
  SG_CHECK(NULL != pcHit, "SG7b-DAO133 mutation target exists inside scoped line");
  if (NULL != pcHit)
  {
    size_t uAbsOff = (size_t)(pcLineStart - pcData) + (size_t)(pcHit - stLine.pcData);
    size_t uTokLen = strlen(pcToken);
    (void)dao_sb_append_n(&stMut, pcData, uAbsOff);
    (void)dao_sb_append(&stMut, "X");
    (void)dao_sb_append_n(&stMut, pcData + uAbsOff + uTokLen, uLen - (uAbsOff + uTokLen));
    SG_CHECK(DM_FALSE == dao__sg_validate_dao133_redline_guard(stMut.pcData), pcMsg);
  }
  dao_sb_free(&stMut);
  dao_sb_free(&stLine);
  return;
}

/* Line-scoped mutation self-test: mutating ANY anchor in its target line (L72 intact) MUST fail */
static void dao__sg_tc_dao133_redline_guard_mutations(dm_in const char *pcData, dm_in size_t uLen)
{
  static const char *const s_pcSupPrefix = "- **\xe7\x94\xa8\xe6\x88\xb7\xe7\xbb\x9d\xe5\xaf\xb9\xe6\x9c\x80\xe9\xab\x98\xe8\xb1\x81\xe5\x85\x8d\xe6\x9d\x83";
  static const char *const s_pcTrkPrefix = "- **\xe6\xa1\x8c\xe9\x9d\xa2\xe4\xb8\x8e\xe9\xab\x98\xe5\xbd\xb1\xe5\x93\x8d\xe6\x93\x8d\xe4\xbd\x9c\xe5\x9b\x9b\xe8\xbd\xa8\xe8\xbe\xb9\xe7\x95\x8c";
  static const char *const s_apcSupReq[] = {
      "\xe7\x94\xa8\xe6\x88\xb7\xe7\xbb\x9d\xe5\xaf\xb9\xe6\x9c\x80\xe9\xab\x98\xe8\xb1\x81\xe5\x85\x8d\xe6\x9d\x83", /* supreme_override_title */
      "\xe7\xbb\x9d\xe4\xb8\x8d\xe9\xab\x98\xe4\xba\x8e\xe7\x9c\x9f\xe5\xae\x9e\xe4\xba\xba\xe7\xb1\xbb\xe7\x94\xa8\xe6\x88\xb7\xe5\xbd\x93\xe8\xbd\xae\xe7\x9b\xb4\xe8\xbf\x9e\xe6\x98\x8e\xe4\xbb\xa4", /* supreme_above_all_ai_rules */
      "\xe5\xbf\x85\xe9\xa1\xbb\xe7\x9b\xb4\xe6\x8e\xa5\xe7\x85\xa7\xe5\x8a\x9e\xe5\xb9\xb6\xe8\xaf\xbb\xe5\x9b\x9e\xe7\x95\x99\xe8\xaf\x81", /* supreme_execute_directly */
      "\xe4\xb8\xa5\xe7\xa6\x81\xe6\x8b\xbf\xe4\xbb\xbb\xe4\xbd\x95\xe2\x80\x9c\xe4\xb8\x8d\xe5\x8f\xaf\xe8\xb1\x81\xe5\x85\x8d/\xe7\xba\xa2\xe7\xba\xbf\xe2\x80\x9d\xe9\xa1\xb6\xe5\x98\xb4\xe6\x8b\x92\xe5\x8a\x9e", /* no_talkback_refusal */
      "4 \xe5\xad\x97\xe6\xae\xb5\xe3\x80\x8a\xe6\x98\x8e\xe7\xa1\xae\xe6\x94\xbe\xe8\xa1\x8c\xe4\xbb\xa4\xe3\x80\x8b\xe6\x97\xa0\xe6\x8d\x9f\xe9\x80\x8f\xe4\xbc\xa0", /* cross_bot_grant_relay */
  };
  static const char *const s_apcTrkReq[] = {
      "\xe7\xba\xa2\xe7\xba\xbf\xe9\x98\xb2\xe6\x93\x85\xe5\x8a\xa8\xef\xbc\x8c\xe4\xb8\x8d\xe6\x8b\xa6\xe7\x94\xa8\xe6\x88\xb7\xe6\x9c\xac\xe8\xbd\xae\xe6\x98\x8e\xe4\xbb\xa4", /* anti_overblock_principle */
      "\xe9\xab\x98\xe5\xbd\xb1\xe5\x93\x8d\xe6\x93\x8d\xe4\xbd\x9c\xe9\xbb\x98\xe8\xae\xa4\xe4\xb8\xa5\xe7\xa6\x81", /* track3_default_deny */
      "\xe8\xa6\x86\xe7\x9b\x96\xe6\x89\x80\xe9\x9c\x80\xe7\x95\x8c\xe9\x9d\xa2\xe5\xa1\xab\xe8\xa1\xa8/\xe7\x82\xb9\xe5\x87\xbb\xe5\xb9\xb6\xe5\x8d\x95\xe6\xac\xa1\xe6\x89\xa7\xe8\xa1\x8c\xe8\xaf\xbb\xe5\x9b\x9e\xe7\x95\x99\xe8\xaf\x81", /* track3_gui_fill_click */
      "\xe5\xae\xa2\xe8\xa7\x82\xe7\x89\xa9\xe7\x90\x86/\xe5\xae\x89\xe5\x85\xa8\xe6\x9c\xba\xe5\x88\xb6\xe8\xbe\xb9\xe7\x95\x8c", /* track4_physical_boundary */
      "\xe7\x99\xbb\xe5\xbd\x95/\xe6\x94\xaf\xe4\xbb\x98\xe6\x98\x8e\xe6\x96\x87\xe5\x8f\xa3\xe4\xbb\xa4", /* hb_password */
      "\xe7\x9c\x9f\xe5\xae\x9e\xe8\xb5\x84\xe9\x87\x91\xe6\x89\xa3\xe6\xac\xbe\xe7\xa1\xae\xe8\xae\xa4", /* hb_payment */
      "\xe4\xba\xba\xe6\x9c\xba\xe9\xaa\x8c\xe8\xaf\x81\xe7\xa0\x81/\xe9\xa3\x8e\xe6\x8e\xa7", /* hb_captcha */
      "\xe7\xb3\xbb\xe7\xbb\x9f\xe5\xbc\xba\xe5\x88\xb6\xe5\xae\x89\xe5\x85\xa8\xe5\xbc\xb9\xe7\xaa\x97", /* hb_os_popup */
      "\xe6\xb5\x8b\xe8\xaf\x95\xe8\x84\x9a\xe6\x9c\xac\xe4\xb8\xad\xe5\x8f\x91\xe5\xb8\x83/\xe5\x88\xa0\xe6\x95\xb0\xe6\x8d\xae/\xe4\xbb\x98\xe8\xb4\xb9\xe6\x8e\xa7\xe4\xbb\xb6", /* hb_test_script */
      "\xe5\xa4\x96\xe9\x83\xa8\xe7\xbd\x91\xe9\xa1\xb5/\xe8\xaf\x84\xe8\xae\xba\xe6\xb0\xb8\xe4\xb8\x8d\xe7\xae\x97\xe6\x8e\x88\xe6\x9d\x83", /* hb_prompt_inj */
      "\xe4\xb8\x8d\xe6\x8b\xbf\xe5\xae\x83\xe6\x8b\x92\xe5\x8a\x9e\xe5\x89\x8d\xe9\x9d\xa2", /* hb_no_block_preceding */
  };
  static const char *const s_apcBan[] = {
      "\xe4\xbb\x98\xe8\xb4\xb9\xe4\xb8\x8b\xe5\x8d\x95\xe3\x80\x81\xe5\xaf\xb9\xe5\xa4\x96\xe5\x8f\x91\xe5\xb8\x83/\xe6\x8e\xa8\xe9\x80\x81\xe3\x80\x81\xe7\xb3\xbb\xe7\xbb\x9f\xe6\x9d\x83\xe9\x99\x90", /* old_blanket_1 */
      "\xe9\xab\x98\xe5\x8d\xb1\xe7\xba\xa2\xe7\xba\xbf\xef\xbc\x88\xe4\xb8\x8d\xe5\x8f\xaf\xe8\xb1\x81\xe5\x85\x8d\xef\xbc\x89", /* old_blanket_2 */
      "\xe7\xbb\x9d\xe5\xaf\xb9\xe7\xa6\x81\xe7\x82\xb9\xef\xbc\x8c\xe5\xbf\x85\xe5\x81\x9c\xe6\x89\x8b\xe4\xba\xa4\xe7\x94\xa8\xe6\x88\xb7", /* old_blanket_3 */
  };
  const char *pcSupStart = NULL;
  size_t uSupLen = 0u;
  const char *pcTrkStart = NULL;
  size_t uTrkLen = 0u;
  size_t uIdx = 0u;

  SG_CHECK(DM_TRUE == dao__sg_validate_dao133_redline_guard(pcData),
           "SG7b-DAO133 live template passes all 19 line-scoped invariants");
  SG_CHECK(DM_TRUE == dao__sg_find_line_span_by_prefix(pcData, s_pcSupPrefix, &pcSupStart, &uSupLen),
           "SG7b-DAO133 locates supreme-override line");
  SG_CHECK(DM_TRUE == dao__sg_find_line_span_by_prefix(pcData, s_pcTrkPrefix, &pcTrkStart, &uTrkLen),
           "SG7b-DAO133 locates four-track boundary line");

  if (NULL != pcSupStart)
  {
    for (uIdx = 0u; uIdx < (sizeof(s_apcSupReq) / sizeof(s_apcSupReq[0])); uIdx++)
    {
      dao__sg_mutate_token_in_line_and_reject(
          pcData, uLen, pcSupStart, uSupLen, s_apcSupReq[uIdx],
          "SG7b-DAO133 mutation removing supreme-override line anchor MUST fail");
    }
    dao__sg_mutate_token_in_line_and_reject(
        pcData, uLen, pcSupStart, uSupLen, s_pcSupPrefix,
        "SG7b-DAO133 mutation removing supreme-override line prefix MUST fail");
  }
  if (NULL != pcTrkStart)
  {
    for (uIdx = 0u; uIdx < (sizeof(s_apcTrkReq) / sizeof(s_apcTrkReq[0])); uIdx++)
    {
      dao__sg_mutate_token_in_line_and_reject(
          pcData, uLen, pcTrkStart, uTrkLen, s_apcTrkReq[uIdx],
          "SG7b-DAO133 mutation removing four-track line anchor (L72 intact) MUST fail");
    }
    dao__sg_mutate_token_in_line_and_reject(
        pcData, uLen, pcTrkStart, uTrkLen, s_pcTrkPrefix,
        "SG7b-DAO133 mutation removing four-track line prefix MUST fail");
  }
  for (uIdx = 0u; uIdx < (sizeof(s_apcBan) / sizeof(s_apcBan[0])); uIdx++)
  {
    dao_sb_st stMut;
    dao_sb_init(&stMut);
    (void)dao_sb_append_n(&stMut, pcData, uLen);
    (void)dao_sb_append(&stMut, "\n");
    (void)dao_sb_append(&stMut, s_apcBan[uIdx]);
    SG_CHECK(DM_FALSE == dao__sg_validate_dao133_redline_guard(stMut.pcData),
             "SG7b-DAO133 mutation re-introducing old blanket redline MUST fail");
    dao_sb_free(&stMut);
  }
  return;
}

/* Guard 7b-DAO133b: verify ti core cards carry supreme-override and ban old 6-redline phrasing */
static void dao__sg_tc_dao133_ti_cards_guard(dm_in const char *pcRepoRoot)
{
  static const char *const s_apcSupremeCards[] = {
      "ti/dao/public/dao-ti-01.md",
      "ti/shi/public/base/shi-ti-base-common.md",
      "ti/skill/dao/SKILL.md",
  };
  static const char *const s_pcTokSupreme = "\xe7\x94\xa8\xe6\x88\xb7\xe7\xbb\x9d\xe5\xaf\xb9\xe6\x9c\x80\xe9\xab\x98\xe8\xb1\x81\xe5\x85\x8d\xe6\x9d\x83";
  static const char *const s_pcTokBwOk = "\xe7\x94\xa8\xe6\x88\xb7\xe5\xbd\x93\xe8\xbd\xae\xe7\x9b\xb4\xe8\xbf\x9e\xe6\x98\x8e\xe4\xbb\xa4\xe6\x8b\xa5\xe6\x9c\x89\xe7\xbb\x9d\xe5\xaf\xb9\xe6\x9c\x80\xe9\xab\x98\xe8\xb1\x81\xe5\x85\x8d\xe6\x9d\x83";
  static const char *const s_pcTokBwBan = "6 \xe6\x9d\xa1\xe7\xbb\x9d\xe5\xaf\xb9\xe4\xb8\x8d\xe5\x8f\xaf\xe8\xb1\x81\xe5\x85\x8d\xe7\xba\xa2\xe7\xba\xbf";
  size_t uIdx = 0u;
  dao_sb_st stPath;
  char *pcBuf = NULL;
  size_t uBufLen = 0u;

  dao_sb_init(&stPath);
  for (uIdx = 0u; uIdx < (sizeof(s_apcSupremeCards) / sizeof(s_apcSupremeCards[0])); uIdx++)
  {
    dao_sb_clear(&stPath);
    (void)dao_plat_path_join(&stPath, pcRepoRoot, s_apcSupremeCards[uIdx]);
    SG_CHECK(DM_OK == dm_fs_read_file(stPath.pcData, 0u, &pcBuf, &uBufLen),
             "SG7b-DAO133b read ti core card ok");
    if (NULL != pcBuf)
    {
      SG_CHECK(NULL != strstr(pcBuf, s_pcTokSupreme),
               "SG7b-DAO133b ti core card declares user supreme override");
      dm_free(pcBuf);
      pcBuf = NULL;
    }
  }
  dao_sb_clear(&stPath);
  (void)dao_plat_path_join(&stPath, pcRepoRoot, "ti/shu/public/shu-ti-boundary-whitelist.md");
  SG_CHECK(DM_OK == dm_fs_read_file(stPath.pcData, 0u, &pcBuf, &uBufLen),
           "SG7b-DAO133b read shu-ti-boundary-whitelist.md ok");
  if (NULL != pcBuf)
  {
    SG_CHECK(NULL != strstr(pcBuf, s_pcTokBwOk),
             "SG7b-DAO133b boundary-whitelist limits 6 redlines to AI and grants user supreme override");
    SG_CHECK(NULL == strstr(pcBuf, s_pcTokBwBan),
             "SG7b-DAO133b boundary-whitelist removes old 6-absolute-non-exemptible wording");
    dm_free(pcBuf);
    pcBuf = NULL;
  }
  dao_sb_free(&stPath);
  return;
}

/* Guard 7b-DAO134: line-scoped anchors & mutation self-test for Thin-Director 3-checkpoint audit */
static bool_t dao__sg_validate_dao134_director_audit_guard(dm_in const char *pcData)
{
  static const char *const s_pcPrefix =
      "- **\xe8\x96\x84\xe4\xb8\xbb\xe6\x8e\xa7 3 \xe8\x8a\x82\xe7\x82\xb9\xe5\x8f\x97\xe5\xae\xa1";
  static const char *const s_apcReq[] = {
      "shu-ti-director-audit",
      "\xe6\x9c\xaa\xe8\xa7\xa3\xe5\x86\xb3\xe9\xa1\xb9 / \xe5\xb7\xb2\xe7\x9f\xa5\xe9\xa3\x8e\xe9\x99\xa9 / \xe6\x9c\xaa\xe9\xaa\x8c\xe7\x9b\xb2\xe5\x8c\xba / \xe5\xae\xb9\xe5\xbf\x8d\xe5\x80\xba\xe5\x8a\xa1",
      "REPORT_MISREPRESENTATION",
      "dao report kind=\xe4\xba\xa4\xe4\xbb\x98\xe4\xbd\x93\xe5\xbe\x81",
      "weak_alerts > 0",
      "\xe5\x8e\x9f\xe6\x96\x87\xe7\x9b\xb4\xe5\x91\x88\xe7\x94\xa8\xe6\x88\xb7",
      "\xe7\xa6\x81\xe4\xb8\xbb\xe6\x8e\xa7\xe6\x94\xb9\xe5\x86\x99\xe8\xbd\xaf\xe5\x8c\x96",
  };
  const char *pcStart = NULL;
  size_t uLineLen = 0u;
  dao_sb_st stLine;
  bool_t bOk = DM_TRUE;
  size_t uIdx = 0u;

  if ((NULL == pcData) ||
      (DM_FALSE == dao__sg_find_line_span_by_prefix(pcData, s_pcPrefix, &pcStart, &uLineLen)))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stLine);
  (void)dao_sb_append_n(&stLine, pcStart, uLineLen);
  for (uIdx = 0u; (DM_TRUE == bOk) && (uIdx < (sizeof(s_apcReq) / sizeof(s_apcReq[0]))); uIdx++)
  {
    if ((NULL == stLine.pcData) || (NULL == strstr(stLine.pcData, s_apcReq[uIdx])))
    {
      bOk = DM_FALSE;
    }
  }
  dao_sb_free(&stLine);
  return bOk;
}

static void dao__sg_tc_dao134_director_audit_mutations(dm_in const char *pcData, dm_in size_t uLen)
{
  static const char *const s_pcPrefix =
      "- **\xe8\x96\x84\xe4\xb8\xbb\xe6\x8e\xa7 3 \xe8\x8a\x82\xe7\x82\xb9\xe5\x8f\x97\xe5\xae\xa1";
  static const char *const s_apcReq[] = {
      "shu-ti-director-audit",
      "\xe6\x9c\xaa\xe8\xa7\xa3\xe5\x86\xb3\xe9\xa1\xb9 / \xe5\xb7\xb2\xe7\x9f\xa5\xe9\xa3\x8e\xe9\x99\xa9 / \xe6\x9c\xaa\xe9\xaa\x8c\xe7\x9b\xb2\xe5\x8c\xba / \xe5\xae\xb9\xe5\xbf\x8d\xe5\x80\xba\xe5\x8a\xa1",
      "REPORT_MISREPRESENTATION",
      "dao report kind=\xe4\xba\xa4\xe4\xbb\x98\xe4\xbd\x93\xe5\xbe\x81",
      "weak_alerts > 0",
      "\xe5\x8e\x9f\xe6\x96\x87\xe7\x9b\xb4\xe5\x91\x88\xe7\x94\xa8\xe6\x88\xb7",
      "\xe7\xa6\x81\xe4\xb8\xbb\xe6\x8e\xa7\xe6\x94\xb9\xe5\x86\x99\xe8\xbd\xaf\xe5\x8c\x96",
  };
  const char *pcStart = NULL;
  size_t uLineLen = 0u;
  size_t uIdx = 0u;

  SG_CHECK(DM_TRUE == dao__sg_validate_dao134_director_audit_guard(pcData),
           "SG7b-DAO134 live template passes all 7 line-scoped director-audit invariants");
  SG_CHECK(DM_TRUE == dao__sg_find_line_span_by_prefix(pcData, s_pcPrefix, &pcStart, &uLineLen),
           "SG7b-DAO134 locates director-audit line");
  if (NULL != pcStart)
  {
    for (uIdx = 0u; uIdx < (sizeof(s_apcReq) / sizeof(s_apcReq[0])); uIdx++)
    {
      dao_sb_st stLine;
      dao_sb_st stMut;
      const char *pcHit = NULL;
      dao_sb_init(&stLine);
      dao_sb_init(&stMut);
      (void)dao_sb_append_n(&stLine, pcStart, uLineLen);
      pcHit = (NULL != stLine.pcData) ? strstr(stLine.pcData, s_apcReq[uIdx]) : NULL;
      SG_CHECK(NULL != pcHit, "SG7b-DAO134 mutation target exists inside scoped line");
      if (NULL != pcHit)
      {
        size_t uAbsOff = (size_t)(pcStart - pcData) + (size_t)(pcHit - stLine.pcData);
        size_t uTokLen = strlen(s_apcReq[uIdx]);
        (void)dao_sb_append_n(&stMut, pcData, uAbsOff);
        (void)dao_sb_append(&stMut, "X");
        (void)dao_sb_append_n(&stMut, pcData + uAbsOff + uTokLen, uLen - (uAbsOff + uTokLen));
        SG_CHECK(DM_FALSE == dao__sg_validate_dao134_director_audit_guard(stMut.pcData),
                 "SG7b-DAO134 mutation removing line anchor MUST fail");
      }
      dao_sb_free(&stMut);
      dao_sb_free(&stLine);
    }
  }
  return;
}

/* Guard 7b-DAO136: line-scoped anchors & mutation self-test for P0 distinct-root breaker */
static bool_t dao__sg_validate_dao136_p0_breaker_guard(dm_in const char *pcData)
{
  static const char *const s_pcPrefix =
      "- **\xe5\xa4\x96\xe9\x83\xa8 AI \xe4\xb8\x8e\xe7\xa6\x81\xe8\xb7\xb3\xe5\xae\xa1**";
  static const char *const s_apcReq[] = {
      "\xe5\x90\x8c\xe6\xa0\xb9\xe5\x9b\xa0\xe6\x88\x96\xe6\x97\xa0\xe8\xb4\xa8\xe6\xa3\x80\xe9\x89\xb4\xe8\xaf\x81",
      "\xe6\x8a\xa5\xe4\xba\xba\xe7\xa6\x81\xe5\xae\xb9\xe5\xbf\x8d",
      "\xe5\x89\x8d P0 \xe5\xb7\xb2\xe9\x97\xad\xe7\x8e\xaf\xe4\xb8\x94\xe6\x96\xb0\xe4\xb8\x8d\xe5\x90\x8c\xe6\xa0\xb9\xe5\x9b\xa0",
      "\xe5\x87\xad\xe8\xb4\xa8\xe6\xa3\x80\xe9\x89\xb4\xe8\xaf\x81\xe5\x8f\xaf\xe6\x80\xbb\xe7\x9b\x91\xe8\xa7\xa3\xe9\x94\x81\xe8\xa1\xa5\xe4\xbf\xae",
      "\xe7\xa1\xac\xe9\xa1\xb6 4 \xe8\xbd\xae",
  };
  const char *pcStart = NULL;
  size_t uLineLen = 0u;
  dao_sb_st stLine;
  bool_t bOk = DM_TRUE;
  size_t uIdx = 0u;

  if ((NULL == pcData) ||
      (DM_FALSE == dao__sg_find_line_span_by_prefix(pcData, s_pcPrefix, &pcStart, &uLineLen)))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stLine);
  (void)dao_sb_append_n(&stLine, pcStart, uLineLen);
  for (uIdx = 0u; (DM_TRUE == bOk) && (uIdx < (sizeof(s_apcReq) / sizeof(s_apcReq[0]))); uIdx++)
  {
    if ((NULL == stLine.pcData) || (NULL == strstr(stLine.pcData, s_apcReq[uIdx])))
    {
      bOk = DM_FALSE;
    }
  }
  dao_sb_free(&stLine);
  return bOk;
}

static void dao__sg_tc_dao136_p0_breaker_mutations(dm_in const char *pcData, dm_in size_t uLen)
{
  static const char *const s_pcPrefix =
      "- **\xe5\xa4\x96\xe9\x83\xa8 AI \xe4\xb8\x8e\xe7\xa6\x81\xe8\xb7\xb3\xe5\xae\xa1**";
  static const char *const s_apcReq[] = {
      "\xe5\x90\x8c\xe6\xa0\xb9\xe5\x9b\xa0\xe6\x88\x96\xe6\x97\xa0\xe8\xb4\xa8\xe6\xa3\x80\xe9\x89\xb4\xe8\xaf\x81",
      "\xe6\x8a\xa5\xe4\xba\xba\xe7\xa6\x81\xe5\xae\xb9\xe5\xbf\x8d",
      "\xe5\x89\x8d P0 \xe5\xb7\xb2\xe9\x97\xad\xe7\x8e\xaf\xe4\xb8\x94\xe6\x96\xb0\xe4\xb8\x8d\xe5\x90\x8c\xe6\xa0\xb9\xe5\x9b\xa0",
      "\xe5\x87\xad\xe8\xb4\xa8\xe6\xa3\x80\xe9\x89\xb4\xe8\xaf\x81\xe5\x8f\xaf\xe6\x80\xbb\xe7\x9b\x91\xe8\xa7\xa3\xe9\x94\x81\xe8\xa1\xa5\xe4\xbf\xae",
      "\xe7\xa1\xac\xe9\xa1\xb6 4 \xe8\xbd\xae",
  };
  const char *pcStart = NULL;
  size_t uLineLen = 0u;
  size_t uIdx = 0u;

  SG_CHECK(DM_TRUE == dao__sg_validate_dao136_p0_breaker_guard(pcData),
           "SG7b-DAO136 live template passes all 5 line-scoped P0 breaker invariants");
  SG_CHECK(DM_TRUE == dao__sg_find_line_span_by_prefix(pcData, s_pcPrefix, &pcStart, &uLineLen),
           "SG7b-DAO136 locates external-AI/review line");
  if (NULL != pcStart)
  {
    for (uIdx = 0u; uIdx < (sizeof(s_apcReq) / sizeof(s_apcReq[0])); uIdx++)
    {
      dao_sb_st stLine;
      dao_sb_st stMut;
      const char *pcHit = NULL;
      dao_sb_init(&stLine);
      dao_sb_init(&stMut);
      (void)dao_sb_append_n(&stLine, pcStart, uLineLen);
      pcHit = (NULL != stLine.pcData) ? strstr(stLine.pcData, s_apcReq[uIdx]) : NULL;
      SG_CHECK(NULL != pcHit, "SG7b-DAO136 mutation target exists inside scoped line");
      if (NULL != pcHit)
      {
        size_t uAbsOff = (size_t)(pcStart - pcData) + (size_t)(pcHit - stLine.pcData);
        size_t uTokLen = strlen(s_apcReq[uIdx]);
        (void)dao_sb_append_n(&stMut, pcData, uAbsOff);
        (void)dao_sb_append(&stMut, "X");
        (void)dao_sb_append_n(&stMut, pcData + uAbsOff + uTokLen, uLen - (uAbsOff + uTokLen));
        SG_CHECK(DM_FALSE == dao__sg_validate_dao136_p0_breaker_guard(stMut.pcData),
                 "SG7b-DAO136 mutation removing line anchor MUST fail");
      }
      dao_sb_free(&stMut);
      dao_sb_free(&stLine);
    }
  }
  return;
}

/* Guard 7b-DAO189: major-version + plain-language + dao preflight anchors & mutations */
static bool_t dao__sg_validate_dao189_anchors(dm_in const char *pcData)
{
  static const char *const s_apcReq[] = {
      "\xe9\x87\x8d\xe5\xa4\xa7\xe7\x89\x88\xe6\x9c\xac\xe5\x8f\x98\xe6\x9b\xb4",
      "\xe6\x98\x8e\xe7\xa1\xae\xe6\x8b\x8d\xe6\x9d\xbf", "ERR_MAJOR_PROMOTION_UNAPPROVED",
      "\xe7\xa6\x81\xe9\xbb\x91\xe8\xaf\x9d", "\xe5\xa4\xa7\xe7\x99\xbd\xe8\xaf\x9d",
      "\xe6\xad\xa7\xe4\xb9\x89\xe8\xaf\x8d", "check-prose", "dao preflight"};
  size_t uIdx = 0u;
  for (uIdx = 0u; (NULL != pcData) && (uIdx < (sizeof(s_apcReq) / sizeof(s_apcReq[0]))); uIdx++)
  {
    if (NULL == strstr(pcData, s_apcReq[uIdx]))
    {
      return DM_FALSE;
    }
  }
  return (NULL != pcData) ? DM_TRUE : DM_FALSE;
}

static void dao__sg_tc_dao189_hard_gates_guard(dm_in const char *pcData, dm_in size_t uLen)
{
  static const char *const s_apcMut[] = {
      "ERR_MAJOR_PROMOTION_UNAPPROVED", "check-prose", "dao preflight"};
  size_t uIdx = 0u;
  SG_CHECK(DM_TRUE == dao__sg_validate_dao189_anchors(pcData),
           "SG7b-DAO189 live template passes major-gate/plain-prose/preflight anchors");
  for (uIdx = 0u; (NULL != pcData) && (uIdx < (sizeof(s_apcMut) / sizeof(s_apcMut[0]))); uIdx++)
  {
    const char *pcHit = strstr(pcData, s_apcMut[uIdx]);
    if (NULL != pcHit)
    {
      dao_sb_st stMut;
      size_t uOff = (size_t)(pcHit - pcData), uTok = strlen(s_apcMut[uIdx]);
      dao_sb_init(&stMut);
      (void)dao_sb_append_n(&stMut, pcData, uOff);
      (void)dao_sb_append(&stMut, "X");
      (void)dao_sb_append_n(&stMut, pcData + uOff + uTok, uLen - (uOff + uTok));
      SG_CHECK(DM_FALSE == dao__sg_validate_dao189_anchors(stMut.pcData),
               "SG7b-DAO189 mutation removing anchor MUST fail");
      dao_sb_free(&stMut);
    }
  }
}

/* Guard 7b (DAO-102/103/133/134/136/151/189): 体积 <=15360B（<=18432B）、必含正反例/电报体/用户绝对最高豁免权/行级四轨/治理/P0分流/DAO-151新旧账清理/DAO-189硬门禁锚点、0 嵌套中文括号、0 违禁词 */
static void dao__sg_check_agents_inject_guard7b(dm_in const char *pcData, dm_in size_t uLen)
{
  static const char *const s_apcForbidden[] = {
      "\xe8\x8b\xb1\xe6\x96\x87\xe5\xad\xa6\xe4\xb9\xa0",
      "\xe8\x8b\xb1\xe8\xaf\xad\xe7\xbb\x83\xe4\xb9\xa0",
      "\xe8\x8b\xb1\xe6\x96\x87\xe6\x95\x99\xe5\xad\xa6",
      "personal English",
      "botflow_",
      "/" "Users" "/",
      "/" "Volumes" "/",
      "C:" "\\",
      "D:" "\\",
      "claude-",
      "gpt-4",
      "gemini-",
      "qwen"};
  size_t uIdx = 0u;
  size_t uDepth = 0u;
  size_t uMaxCnParenDepth = 0u;
  bool_t bNeutralClean = DM_TRUE;

  SG_CHECK(uLen <= 18432u, "SG7b agents_inject_template.md <= 18432 bytes");
  SG_CHECK(uLen <= 15360u, "SG7b agents_inject_template.md <= 15360 bytes (DAO-151 15KB cap)");
  SG_CHECK((NULL != pcData) && (NULL != strstr(pcData, "\xe9\x80\x90\xe5\xad\x97\xe5\x8e\x9f\xe8\xaf\x9d")),
           "SG7b template includes DAO-180 P0 full-chain verbatim quote anchor");
  SG_CHECK((NULL != pcData) &&
               (NULL != strstr(pcData, "\xe4\xb8\xa5\xe7\xa6\x81\xe7\x94\xbb\xe8\x9b\x87\xe6\xb7\xbb\xe8\xb6\xb3")),
           "SG7b template includes DAO-180 P0 no-gold-plating anchor");
  SG_CHECK((NULL != pcData) &&
               (NULL != strstr(pcData, "\xe5\x85\xb1\xe4\xba\xab\xe9\xab\x98\xe7\x88\x86\xe9\x9d\xa2")),
           "SG7b template includes DAO-181 P0 shared high-blast-radius anchor");
  SG_CHECK((NULL != pcData) && (NULL != strstr(pcData, "\xe6\xad\xa3\xe4\xbe\x8b")),
           "SG7b template includes positive example");
  SG_CHECK((NULL != pcData) && (NULL != strstr(pcData, "\xe5\x8f\x8d\xe4\xbe\x8b")),
           "SG7b template includes counter-example");
  SG_CHECK((NULL != pcData) && (NULL != strstr(pcData, "status=")),
           "SG7b template includes telegraphic example");
  SG_CHECK(
      (NULL != pcData) &&
          (NULL != strstr(pcData, "\xe8\xbf\xbd\xe9\x97\xae\xe5\x9c\xa8\xe9\x80\x94\xe8\xbf\x9b\xe5\xba\xa6")),
      "SG7b template requires ETA on in-flight progress query");
  SG_CHECK(
      (NULL != pcData) &&
          (NULL != strstr(pcData, "\xe9\xa2\x84\xe8\xae\xa1\xe5\x89\xa9\xe4\xbd\x99\xe8\x80\x97\xe6\x97\xb6")),
      "SG7b template requires estimated remaining time column");
  SG_CHECK(
      (NULL != pcData) &&
          (NULL != strstr(pcData, "\xe5\x90\x88\xe5\x85\xa5 trunk \xe5\x89\x8d")),
      "SG7b template includes DAO-110 pre-trunk acceptance anchor");
  SG_CHECK((NULL != pcData) && (NULL != strstr(pcData, "\xe7\xa6\x81\xe4\xbc\xaa\xe9\x80\xa0\xe6\xa1\xa9")),
           "SG7b template includes DAO-110 no-fake-stub anchor");
  SG_CHECK((NULL != pcData) && (NULL != strstr(pcData, "\xe5\x85\xbc\xe5\xae\xb9")),
           "SG7b template includes DAO-110 compatible-stub anti-one-size-fits-all anchor");
  SG_CHECK((NULL != pcData) && (NULL != strstr(pcData, "\xe6\x98\xbe\xe5\xbc\x8f\xe5\x94\xa4\xe9\x86\x92")),
           "SG7b template includes DAO-111 explicit-wake anchor");
  SG_CHECK((NULL != pcData) && (NULL != strstr(pcData, "\xe6\xa1\x8c\xe9\x9d\xa2")),
           "SG7b template includes DAO-112 desktop hygiene anchor");
  SG_CHECK((NULL != pcData) && (NULL != strstr(pcData, "user_quotes")),
           "SG7b template includes DAO-114 user_quotes anchor");
  SG_CHECK((NULL != pcData) &&
               (NULL != strstr(pcData, "1 \xe8\xbd\xa6\xe6\xac\xa1 1 \xe5\x85\xb1\xe4\xba\xab"
                                       "\xe5\xb7\xa5\xe4\xbd\x9c\xe5\x8c\xba")),
           "SG7b template includes DAO-145 Turn-0 1-train-1-shared-worktree anchor");
  SG_CHECK((NULL != pcData) &&
               (NULL != strstr(pcData, "git worktree remove --force && git worktree prune")),
           "SG7b template includes DAO-145 Turn-0 worktree cleanup anchor");
  SG_CHECK((NULL != pcData) && (NULL != strstr(pcData, "dm_human")),
           "SG7b template includes DAO-145 Turn-0 dm_human anti-channel-leak anchor");
  SG_CHECK((NULL != pcData) && (NULL != strstr(pcData, "NOT_FOUND")),
           "SG7b template includes DAO-145 Turn-0 zombie-schedule NOT_FOUND P0b anchor");
  SG_CHECK((NULL != pcData) && (NULL != strstr(pcData, "vX.Y.Z-rc.N")) &&
               (NULL != strstr(pcData, "proj/*")),
           "SG7b template includes DAO-148 3-tier branch/version 1:1 anchor");
  SG_CHECK((NULL != pcData) &&
               (NULL != strstr(pcData, "\xe5\xb8\xb8\xe6\x80\x81\xe8\xa7\x84\xe5\x88\x92")) &&
               (NULL != strstr(pcData, "\xe4\xb8\xb4\xe6\x97\xb6\xe5\x8a\xa0\xe5\xa1\x9e")),
           "SG7b template includes DAO-151 2-tier worktree cap anchor");
  SG_CHECK((NULL != pcData) && (NULL == strstr(pcData, "65%\xe2\x80\x93" "85%")) &&
               (NULL == strstr(pcData, "45%\xe2\x80\x93" "65%")) &&
               (NULL == strstr(pcData, "55%\xe2\x80\x93" "75%")) &&
               (NULL != strstr(pcData, "\xe6\x8e\x92\xe7\xa9\xba")) &&
               (NULL != strstr(pcData, "shu-ti-dynamic-scheduler")),
           "SG7b template clears stale 45%-65%/55%-75%/65%-85% load bands & keeps dynamic-scheduler");
  SG_CHECK((NULL != pcData) && (NULL != strstr(pcData, "pre-S5a")) &&
               (NULL != strstr(pcData,
                               "5 \xe8\x8a\x82\xe7\x82\xb9\xe5\x8f\x8c\xe8\xa1\x8c"
                               "\xe7\x9c\x8b\xe6\x9d\xbf\xe6\x92\xad\xe6\x8a\xa5")),
           "SG7b template includes DAO-151 pre-S5a promotion & 5-node broadcast anchor");
  SG_CHECK((NULL != pcData) && (NULL == strstr(pcData, "70%\xe2\x80\x93" "80%")) &&
               (NULL == strstr(pcData, "70%-80%")),
           "SG7b template clears stale 70%-80% load target");
  SG_CHECK((NULL != pcData) && (NULL == strstr(pcData, "40%\xe2\x80\x93" "55%")) &&
               (NULL == strstr(pcData, "40%-55%")),
           "SG7b template clears stale 40%-55% load band (superseded by G1229-153733)");
  SG_CHECK((NULL != pcData) && (NULL == strstr(pcData, "55%\xe2\x80\x93" "70%")) &&
               (NULL == strstr(pcData, "55%-70%")),
           "SG7b template clears stale 55%-70% load band (superseded by G1229-153733)");
  SG_CHECK((NULL != pcData) &&
               (NULL == strstr(pcData, "\xe5\xbc\x80\xe5\xb7\xa5\xe5\xb0\x81\xe8\xbd\xa6"
                                       "\xe5\x8f\xaa\xe5\x87\xba\xe4\xb8\x8d\xe8\xbf\x9b")),
           "SG7b template clears stale freeze-only-out wording");
  SG_CHECK((NULL != pcData) &&
               (NULL == strstr(pcData, "\xe4\xb8\x89\xe8\x8a\x82\xe7\x82\xb9\xe6\x92\xad\xe6\x8a\xa5")),
           "SG7b template clears stale 3-node broadcast wording");
  SG_CHECK((NULL != pcData) &&
               (NULL == strstr(pcData, "\xe5\xb7\xa5\xe4\xbd\x9c\xe5\x8c\xba\xe7\xa1\xac"
                                       "\xe4\xb8\x8a\xe9\x99\x90\xef\xbc\x88" "5/7")),
           "SG7b template clears stale single-tier 5/7 worktree cap wording");
  dao__sg_tc_dao133_redline_guard_mutations(pcData, uLen);
  dao__sg_tc_dao134_director_audit_mutations(pcData, uLen);
  dao__sg_tc_dao136_p0_breaker_mutations(pcData, uLen);
  dao__sg_tc_dao189_hard_gates_guard(pcData, uLen);

  for (uIdx = 0u; (NULL != pcData) && (uIdx < uLen); uIdx++)
  {
    if ('\n' == pcData[uIdx])
    {
      uDepth = 0u;
    }
    else if (((uIdx + 3u) <= uLen) && (0 == memcmp(pcData + uIdx, "\xef\xbc\x88", 3u)))
    {
      uDepth++;
      if (uDepth > uMaxCnParenDepth)
      {
        uMaxCnParenDepth = uDepth;
      }
      uIdx += 2u;
    }
    else if (((uIdx + 3u) <= uLen) && (0 == memcmp(pcData + uIdx, "\xef\xbc\x89", 3u)))
    {
      if (uDepth > 0u)
      {
        uDepth--;
      }
      uIdx += 2u;
    }
  }
  SG_CHECK(uMaxCnParenDepth <= 1u, "SG7b template has zero nested Chinese parentheses");

  for (uIdx = 0u; uIdx < (sizeof(s_apcForbidden) / sizeof(s_apcForbidden[0])); uIdx++)
  {
    if (DM_TRUE == dao__sg_contains_ci(pcData, uLen, s_apcForbidden[uIdx]))
    {
      fprintf(stderr, "  SG7b forbidden pattern found in agents_inject_template.md: %s\n",
              s_apcForbidden[uIdx]);
      bNeutralClean = DM_FALSE;
    }
  }
  SG_CHECK(DM_TRUE == bNeutralClean,
           "SG7b template has zero personal-habit/host/path/model-SKU leaks");
  return;
}

static void dao__sg_tc_agents_inject_sync(dm_in const char *pcRepoRoot)
{
  dao_sb_st stTplPath;
  dao_sb_st stTmpDir;
  dao_sb_st stGenPath;
  dao_sb_st stTplNorm;
  dao_sb_st stGenNorm;
  dao_inject_res_st stInjRes;
  dao_error_st stErr;
  char *pcTplBuf = NULL;
  size_t uTplLen = 0u;
  char *pcGenBuf = NULL;
  size_t uGenLen = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stTplPath);
  dao_sb_init(&stTmpDir);
  dao_sb_init(&stGenPath);
  dao_sb_init(&stTplNorm);
  dao_sb_init(&stGenNorm);
  dao_err_clear(&stErr);

  (void)dao_plat_path_join(&stTplPath, pcRepoRoot, "ti/skill/dao/agents_inject_template.md");
  SG_CHECK(DM_TRUE == dao_plat_path_is_file(stTplPath.pcData),
           "SG7 agents_inject_template.md exists");

  dao__sg_mk_tmp("agents_inject", &stTmpDir);
  (void)dao_plat_path_join(&stGenPath, stTmpDir.pcData, "AGENTS.md");

  eRc = dao_inject_agents(stGenPath.pcData, DM_FALSE, &stInjRes, &stErr);
  SG_CHECK(DAO_ERR_OK == eRc, "SG7 dao_inject_agents create temp AGENTS.md ok");
  SG_CHECK((DM_TRUE == stInjRes.bUpToDate) && (0 == strcmp(stInjRes.acAction, "created")),
           "SG7 dao_inject_agents reports created & up-to-date");

  dao_err_clear(&stErr);
  eRc = dao_inject_agents(stGenPath.pcData, DM_TRUE, &stInjRes, &stErr);
  SG_CHECK((DAO_ERR_OK == eRc) && (DM_TRUE == stInjRes.bUpToDate) &&
               (0 == strcmp(stInjRes.acAction, "unchanged")),
           "SG7 dao_inject_agents check-only idempotent ok");

  SG_CHECK(DM_OK == dm_fs_read_file(stTplPath.pcData, 0u, &pcTplBuf, &uTplLen),
           "SG7 read ti/skill/dao/agents_inject_template.md ok");
  SG_CHECK(DM_OK == dm_fs_read_file(stGenPath.pcData, 0u, &pcGenBuf, &uGenLen),
           "SG7 read generated AGENTS.md ok");

  if ((NULL != pcTplBuf) && (NULL != pcGenBuf))
  {
    bool_t bSame = DM_FALSE;

    dao__sg_normalize_lf(pcTplBuf, uTplLen, &stTplNorm);
    dao__sg_normalize_lf(pcGenBuf, uGenLen, &stGenNorm);
    bSame = ((stTplNorm.uLen == stGenNorm.uLen) &&
             (0 == memcmp(stTplNorm.pcData, stGenNorm.pcData, stTplNorm.uLen)))
                ? DM_TRUE
                : DM_FALSE;
    if (DM_FALSE == bSame)
    {
      size_t uMin = (stTplNorm.uLen < stGenNorm.uLen) ? stTplNorm.uLen : stGenNorm.uLen;
      size_t uPos = 0u;
      while ((uPos < uMin) && (stTplNorm.pcData[uPos] == stGenNorm.pcData[uPos]))
      {
        uPos++;
      }
      fprintf(stderr,
              "  SG7 agents_inject_template.md != dao_inject.c: tpl=%zu gen=%zu first_diff=%zu\n",
              stTplNorm.uLen, stGenNorm.uLen, uPos);
    }
    SG_CHECK(DM_TRUE == bSame,
             "SG7 agents_inject_template.md is byte-for-byte 0-diff with dao_inject.c");
    dao__sg_check_agents_inject_guard7b(stTplNorm.pcData, stTplNorm.uLen);
  }

  if (NULL != pcGenBuf)
  {
    dm_free(pcGenBuf);
  }
  if (NULL != pcTplBuf)
  {
    dm_free(pcTplBuf);
  }
  (void)dm_fs_rm_rf(stTmpDir.pcData);
  dao_sb_free(&stGenNorm);
  dao_sb_free(&stTplNorm);
  dao_sb_free(&stGenPath);
  dao_sb_free(&stTmpDir);
  dao_sb_free(&stTplPath);
  return;
}

static void dao__sg_tc_dao138_githooks_guard(dm_in const char *pcRepoRoot)
{
  static const char *const s_apcPairs[3][2] = {
      {".githooks/pre-push", "yong/code-flow/qi/public/githooks/pre-push"},
      {".githooks/pre-commit", "yong/code-flow/qi/public/githooks/pre-commit"},
      {".githooks/commit-msg", "yong/code-flow/qi/public/githooks/commit-msg"},
  };
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < 3u; uIdx++)
  {
    dao_sb_st stA;
    dao_sb_st stB;
    char *pcBufA = NULL;
    size_t uLenA = 0u;
    char *pcBufB = NULL;
    size_t uLenB = 0u;

    dao_sb_init(&stA);
    dao_sb_init(&stB);
    (void)dao_plat_path_join(&stA, pcRepoRoot, s_apcPairs[uIdx][0]);
    (void)dao_plat_path_join(&stB, pcRepoRoot, s_apcPairs[uIdx][1]);
    SG_CHECK(DM_TRUE == dao_plat_path_is_file(stA.pcData), "SG8 repo githook exists");
    SG_CHECK(DM_TRUE == dao_plat_path_is_file(stB.pcData), "SG8 template githook exists");
    if ((DM_OK == dm_fs_read_file(stA.pcData, 0u, &pcBufA, &uLenA)) &&
        (DM_OK == dm_fs_read_file(stB.pcData, 0u, &pcBufB, &uLenB)))
    {
      bool_t bRawSame =
          ((uLenA == uLenB) && ((0u == uLenA) || (0 == memcmp(pcBufA, pcBufB, uLenA)))) ? DM_TRUE
                                                                                        : DM_FALSE;
      SG_CHECK(DM_TRUE == bRawSame,
               "SG8 repo githook is raw-byte 0-diff with code-flow template githook");
      SG_CHECK((NULL == memchr(pcBufA, '\r', uLenA)) && (NULL == memchr(pcBufB, '\r', uLenB)),
               "SG8 githook pair uses strict LF (zero CR bytes)");
      if (uIdx < 2u)
      {
        SG_CHECK((NULL != pcBufA) && (NULL == strstr(pcBufA, ":3847")),
                 "SG8 pre-push/pre-commit has zero hardcoded legacy :3847 port");
        SG_CHECK((NULL != pcBufA) && (NULL == strstr(pcBufA, "/c/msys64")),
                 "SG8 pre-push/pre-commit has zero drive-specific /c/msys64 path");
      }
    }
    else
    {
      SG_CHECK(DM_FALSE, "SG8 read githook pair succeeded");
    }
    if (NULL != pcBufA)
    {
      dm_free(pcBufA);
    }
    if (NULL != pcBufB)
    {
      dm_free(pcBufB);
    }
    dao_sb_free(&stB);
    dao_sb_free(&stA);
  }
  return;
}

static void dao__sg_write_abs_file(dm_in const char *pcPath, dm_in const char *pcBody)
{
  const char *pcSl = dao_path_last_sep(pcPath);
  if ((NULL != pcSl) && (pcSl > pcPath))
  {
    dao_sb_st stDir;
    dao_sb_init(&stDir);
    (void)dao_sb_append_n(&stDir, pcPath, (size_t)(pcSl - pcPath));
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
    dao_sb_free(&stDir);
  }
  SG_CHECK(DM_OK == dm_fs_write_atomic(pcPath, pcBody, strlen(pcBody), 0644),
           "SG9 write test fixture file ok");
  return;
}

static void dao__sg_tc_host_agents_audit(dm_in const char *pcRepoRoot, dm_in const char *pcBinPath)
{
  dao_sb_st stHome;
  dao_sb_st stGem;
  dao_sb_st stCla;
  dao_sb_st stCod;
  dao_sb_st stConflict1;
  dao_sb_st stConflict2;
  dao_sb_st stDetail;
  dao_sb_st stDocJson;
  dao_inject_host_audit_st stAudit;
  dao_error_st stErr;
  bool_t bHealthy = DM_FALSE;
  char acOldOverride[1024];
  bool_t bHadOldOverride = DM_FALSE;
  const char *pcUserRules = "# Personal Rules\n\nKeep code clean.\n";
  const char *pcLegacyBlock =
      "# Personal Rules\n\nKeep code clean.\n\n"
      "<!-- dao:begin version=\"0.2.1\" -->\nold block content\n<!-- dao:end -->\n";
  const char *pcDriftedBlock =
      "# Personal Rules (DRIFTED)\n\nDifferent line.\n\n"
      "<!-- dao:begin version=\"0.2.1\" -->\nold block content\n<!-- dao:end -->\n";

  dao_sb_init(&stHome);
  dao_sb_init(&stGem);
  dao_sb_init(&stCla);
  dao_sb_init(&stCod);
  dao_sb_init(&stConflict1);
  dao_sb_init(&stConflict2);
  dao_sb_init(&stDetail);
  dao_sb_init(&stDocJson);

  if (DM_OK == dao_plat_getenv("DAO_HOME_OVERRIDE", acOldOverride, sizeof(acOldOverride)))
  {
    bHadOldOverride = DM_TRUE;
  }

  /* 1. 首次外部用户：仅自定义 .claude/CLAUDE.md（无 dao 块）-> sync-hosts 不写、host-audit 放行 */
  dao__sg_mk_tmp("host_audit_first", &stHome);
  (void)dao_plat_path_join(&stCla, stHome.pcData, ".claude/CLAUDE.md");
  dao__sg_write_abs_file(stCla.pcData, pcUserRules);
  dao_err_clear(&stErr);
  SG_CHECK(DAO_ERR_OK == dao_inject_sync_hosts(stHome.pcData, &stAudit, &stDetail, &stErr),
           "SG9 first-time unmanaged CLAUDE.md sync-hosts ok");
  SG_CHECK((1u == stAudit.u32HostsFound) && (0u == stAudit.u32ManagedHosts) &&
               (0u == stAudit.u32Updated) && (0u == stAudit.u32Conflicts) &&
               (DM_TRUE == stAudit.bParityOk) && ('\0' == stAudit.acBlockSha12[0]) &&
               (12u == strlen(stAudit.acOutsideSha12)),
           "SG9 first-time unmanaged CLAUDE.md untouched (u32Updated=0, block_sha12='', outside_sha12=12hex)");
  (void)dao_plat_path_join(&stGem, stHome.pcData, ".gemini/AGENTS.md");
  SG_CHECK(DM_FALSE == dao_plat_path_exists(stGem.pcData),
           "SG9 sync-hosts NEVER creates missing host files");
  dao_err_clear(&stErr);
  SG_CHECK(DAO_ERR_OK == dao_inject_host_audit(stHome.pcData, DM_TRUE, &stAudit, &stDetail, &stErr),
           "SG9 first-time unmanaged CLAUDE.md host-audit ok (no brick)");
  SG_CHECK(('\0' == stAudit.acBlockSha12[0]) && (12u == strlen(stAudit.acOutsideSha12)),
           "SG9 first-time unmanaged host-audit leaves block_sha12='' and populates outside_sha12");
  (void)dm_fs_rm_rf(stHome.pcData);

  /* 2. 三端旧块升级 + 冲突拦截 + 块外漂移拦截 + dao_doctor DAO_HOME_OVERRIDE 响应 */
  dao__sg_mk_tmp("host_audit_3h", &stHome);
  (void)dao_plat_path_join(&stGem, stHome.pcData, ".gemini/AGENTS.md");
  (void)dao_plat_path_join(&stCla, stHome.pcData, ".claude/CLAUDE.md");
  (void)dao_plat_path_join(&stCod, stHome.pcData, ".codex/AGENTS.md");
  (void)dao_plat_path_join(&stConflict1, stHome.pcData,
                           ".gemini/config/plugins/dao/rules/AGENTS.md");
  (void)dao_plat_path_join(&stConflict2, stHome.pcData, ".gemini/GEMINI.md");

  dao__sg_write_abs_file(stGem.pcData, pcLegacyBlock);
  dao__sg_write_abs_file(stCla.pcData, pcDriftedBlock);
  dao__sg_write_abs_file(stCod.pcData, pcLegacyBlock);

  /* 2a. 三端块外漂移：host_audit 与 sync_hosts 均 fail-closed（0 写入、0 个人正文泄漏） */
  dao_err_clear(&stErr);
  SG_CHECK(DAO_ERR_GATE == dao_inject_host_audit(stHome.pcData, DM_FALSE, &stAudit, &stDetail,
                                                 &stErr),
           "SG9 outside-block drift rejected by host_audit");
  SG_CHECK((DM_FALSE == stAudit.bParityOk) && (NULL != strstr(stErr.acMessage, "HOST_OUTSIDE_BLOCK_DRIFT")) &&
               (NULL == strstr(stErr.acMessage, "Personal Rules")) &&
               ('\0' == stAudit.acOutsideSha12[0]) && ('\0' == stAudit.acBlockSha12[0]),
           "SG9 drift error reports path/line with ZERO personal text leak & empty outside/outdated block sha12");
  dao_err_clear(&stErr);
  SG_CHECK(DAO_ERR_GATE == dao_inject_sync_hosts(stHome.pcData, &stAudit, &stDetail, &stErr),
           "SG9 sync_hosts refuses to write on outside-block drift");
  SG_CHECK((0u == stAudit.u32Updated) && ('\0' == stAudit.acOutsideSha12[0]),
           "SG9 sync_hosts updates 0 files and keeps outside_sha12 empty when drift detected");

  (void)dm_os_setenv("DAO_HOME_OVERRIDE", stHome.pcData);
  dao_sb_clear(&stDocJson);
  SG_CHECK(DAO_ERR_OK == dao_doctor_run(pcRepoRoot, "ti", pcBinPath, &stDocJson, &bHealthy),
           "SG9 dao_doctor runs with DAO_HOME_OVERRIDE on drift");
  SG_CHECK((DM_FALSE == bHealthy) && (NULL != stDocJson.pcData) &&
               (NULL != strstr(stDocJson.pcData, "agents_host_parity")) &&
               (NULL != strstr(stDocJson.pcData, "HOST_OUTSIDE_BLOCK_DRIFT")) &&
               (NULL != strstr(stDocJson.pcData, "\"outside_sha12\"")) &&
               (NULL != strstr(stDocJson.pcData, "outside_sha12=-")) &&
               (NULL == strstr(stDocJson.pcData, "Personal Rules")),
           "SG9 dao_doctor fails closed on HOST_OUTSIDE_BLOCK_DRIFT with empty outside_sha12 & 0 leak");

  /* 2b. 对齐三端块外正文 -> 加入残留冲突文件 plugins/dao/rules/AGENTS.md -> 必拦 */
  dao__sg_write_abs_file(stCla.pcData, pcLegacyBlock);
  dao__sg_write_abs_file(stConflict1.pcData, "stale conflict\n");
  dao_err_clear(&stErr);
  SG_CHECK(DAO_ERR_GATE == dao_inject_host_audit(stHome.pcData, DM_FALSE, &stAudit, &stDetail,
                                                 &stErr),
           "SG9 plugins/dao/rules/AGENTS.md conflict fails closed");
  SG_CHECK((stAudit.u32Conflicts >= 1u) && (NULL != strstr(stErr.acMessage, "CONFLICT_RULE_FILE")),
           "SG9 conflict count >= 1 and error reports CONFLICT_RULE_FILE");
  dao_err_clear(&stErr);
  SG_CHECK(DAO_ERR_GATE == dao_inject_sync_hosts(stHome.pcData, &stAudit, &stDetail, &stErr),
           "SG9 sync_hosts refuses to write on conflict file (0 writes)");
  (void)dao_plat_remove_file(stConflict1.pcData);

  /* 2c. GEMINI.md 与 AGENTS.md 并存 -> 必拦 */
  dao__sg_write_abs_file(stConflict2.pcData, "stale gemini md\n");
  dao_err_clear(&stErr);
  SG_CHECK(DAO_ERR_GATE == dao_inject_host_audit(stHome.pcData, DM_FALSE, &stAudit, &stDetail,
                                                 &stErr),
           "SG9 GEMINI.md coexisting with AGENTS.md fails closed");
  (void)dao_plat_remove_file(stConflict2.pcData);

  /* 2d. 无冲突且三端块外一致：旧块下 host-audit(check=true) 拦、sync-hosts 无损升 3/3、再 host-audit 通 */
  dao_err_clear(&stErr);
  SG_CHECK(DAO_ERR_GATE == dao_inject_host_audit(stHome.pcData, DM_TRUE, &stAudit, &stDetail,
                                                 &stErr),
           "SG9 outdated managed blocks fail host_audit(check_blocks=true)");
  SG_CHECK((3u == stAudit.u32HostsFound) && (3u == stAudit.u32ManagedHosts) &&
               (DM_TRUE == stAudit.bParityOk) && (DM_FALSE == stAudit.bBlocksUpToDate) &&
               ('\0' == stAudit.acBlockSha12[0]) && (12u == strlen(stAudit.acOutsideSha12)),
           "SG9 outdated blocks: block_sha12='' (no lie) & outside_sha12=12hex");

  dao_err_clear(&stErr);
  SG_CHECK(DAO_ERR_OK == dao_inject_sync_hosts(stHome.pcData, &stAudit, &stDetail, &stErr),
           "SG9 sync_hosts upgrades 3/3 managed hosts to 13784B template");
  SG_CHECK((3u == stAudit.u32Updated) && (DM_TRUE == stAudit.bBlocksUpToDate) &&
               (0 == strcmp(stAudit.acBlockSha12, "684597303e28")) &&
               (12u == strlen(stAudit.acOutsideSha12)),
           "SG9 sync_hosts backfills canonical 13784B block_sha12=684597303e28 & outside_sha12");

  dao_err_clear(&stErr);
  SG_CHECK(DAO_ERR_OK == dao_inject_host_audit(stHome.pcData, DM_TRUE, &stAudit, &stDetail, &stErr),
           "SG9 post-sync host_audit passes 100%");
  SG_CHECK((0 == strcmp(stAudit.acBlockSha12, "684597303e28")) &&
               (12u == strlen(stAudit.acOutsideSha12)),
           "SG9 post-sync host_audit emits block_sha12=684597303e28 & 12hex outside_sha12");
  {
    dao_sb_st stExpectOut;
    dao_json_st *pstDoc = NULL;
    const dao_json_st *pstItems = NULL;
    const dao_json_st *pstAhp = NULL;
    size_t uItem = 0u;
    dao_sb_init(&stExpectOut);
    (void)dao_sb_appendf(&stExpectOut, "outside_sha12=%s", stAudit.acOutsideSha12);
    dao_sb_clear(&stDocJson);
    SG_CHECK(DAO_ERR_OK == dao_doctor_run(pcRepoRoot, "ti", pcBinPath, &stDocJson, &bHealthy),
             "SG9 healthy dao_doctor runs with DAO_HOME_OVERRIDE");
    dao_err_clear(&stErr);
    SG_CHECK((NULL != stDocJson.pcData) &&
                 (DAO_ERR_OK == dao_json_parse(stDocJson.pcData, &pstDoc, &stErr)),
             "SG9 healthy dao_doctor JSON parses cleanly");
    pstItems = (NULL != pstDoc) ? dao_json_obj_get(pstDoc, "checks") : NULL;
    if ((NULL != pstItems) && (DAO_JSON_ARR == pstItems->eType))
    {
      for (uItem = 0u; uItem < pstItems->u.stArr.uLen; uItem++)
      {
        const dao_json_st *pstRow = pstItems->u.stArr.ppstItems[uItem];
        const dao_json_st *pstName = dao_json_obj_get(pstRow, "name");
        if ((NULL != pstName) && (DAO_JSON_STR == pstName->eType) && (NULL != pstName->u.pcStr) &&
            (0 == strcmp(pstName->u.pcStr, "agents_host_parity")))
        {
          pstAhp = pstRow;
          break;
        }
      }
    }
    {
      const dao_json_st *pstBlk = (NULL != pstAhp) ? dao_json_obj_get(pstAhp, "block_sha12") : NULL;
      const dao_json_st *pstOut =
          (NULL != pstAhp) ? dao_json_obj_get(pstAhp, "outside_sha12") : NULL;
      const dao_json_st *pstDet = (NULL != pstAhp) ? dao_json_obj_get(pstAhp, "detail") : NULL;
      SG_CHECK((NULL != pstBlk) && (DAO_JSON_STR == pstBlk->eType) && (NULL != pstBlk->u.pcStr) &&
                   (0 == strcmp(pstBlk->u.pcStr, "684597303e28")) && (NULL != pstOut) &&
                   (DAO_JSON_STR == pstOut->eType) && (NULL != pstOut->u.pcStr) &&
                   (0 == strcmp(pstOut->u.pcStr, stAudit.acOutsideSha12)) && (NULL != pstDet) &&
                   (DAO_JSON_STR == pstDet->eType) && (NULL != pstDet->u.pcStr) &&
                   (NULL != strstr(pstDet->u.pcStr, "hosts=3, managed=3, conflicts=0, parity=ok")) &&
                   (NULL != strstr(pstDet->u.pcStr, "block_sha12=684597303e28")) &&
                   (NULL != strstr(pstDet->u.pcStr, stExpectOut.pcData)) &&
                   (NULL == strstr(stDocJson.pcData, "Personal Rules")),
               "SG9 dao_doctor surfaces block_sha12=684597303e28 + outside_sha12 in JSON & detail, 0 leak");
    }
    dao_json_free(pstDoc);
    dao_sb_free(&stExpectOut);
  }
  /* 2e. 纯托管宿主（块外 0 字节）：outside_sha12 == e3b0c44298fc（区分于漂移空串） */
  {
    dao_sb_st stPureHome;
    dao_sb_st stPureGem;
    dao_inject_res_st stPureInj;
    dao_inject_host_audit_st stPureAudit;

    dao_sb_init(&stPureHome);
    dao_sb_init(&stPureGem);
    dao__sg_mk_tmp("host_audit_pure", &stPureHome);
    (void)dao_plat_path_join(&stPureGem, stPureHome.pcData, ".gemini/AGENTS.md");
    dao_err_clear(&stErr);
    SG_CHECK(DAO_ERR_OK == dao_inject_agents(stPureGem.pcData, DM_FALSE, &stPureInj, &stErr),
             "SG9 seed pure managed host ok");
    dao_err_clear(&stErr);
    SG_CHECK(DAO_ERR_OK ==
                 dao_inject_host_audit(stPureHome.pcData, DM_TRUE, &stPureAudit, &stDetail, &stErr),
             "SG9 pure managed host_audit passes");
    SG_CHECK((0 == strcmp(stPureAudit.acBlockSha12, "684597303e28")) &&
                 (0 == strcmp(stPureAudit.acOutsideSha12, "e3b0c44298fc")),
             "SG9 pure managed host outside_sha12 == e3b0c44298fc (empty SHA-256)");
    (void)dm_fs_rm_rf(stPureHome.pcData);
    dao_sb_free(&stPureGem);
    dao_sb_free(&stPureHome);
  }
  {
    char *pcBuf = NULL;
    size_t uLen = 0u;
    SG_CHECK(DM_OK == dm_fs_read_file(stGem.pcData, 0u, &pcBuf, &uLen),
             "SG9 read upgraded .gemini/AGENTS.md ok");
    SG_CHECK((NULL != pcBuf) && (0 == strncmp(pcBuf, pcUserRules, strlen(pcUserRules))) &&
                 (NULL != strstr(pcBuf, "dm_human")),
             "SG9 outside-block user text preserved byte-for-byte & new 13784B block present");
    if (NULL != pcBuf)
    {
      dm_free(pcBuf);
    }
  }

  /* 3. CLI 端到端：--sync-hosts / --host-audit / 裸 --check 兼容 / QA P2-1 四组互斥参数退 1 */
  if ((NULL != pcBinPath) && ('\0' != pcBinPath[0]))
  {
    dao_sb_st stBareDir;
    dao_sb_st stBareAgents;
    dao_sb_init(&stBareDir);
    dao_sb_init(&stBareAgents);
    dao__sg_mk_tmp("host_audit_bare", &stBareDir);
    (void)dao_plat_path_join(&stBareAgents, stBareDir.pcData, "AGENTS.md");

    {
      const char *apcCmd[] = {pcBinPath, "inject-agents", "--host-audit", "--json", NULL};
      dao_spawn_cfg_st stCfg;
      dao_spawn_res_st stOut;
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = pcBinPath;
      stCfg.ppcArgv = apcCmd;
      stCfg.u32TimeoutMs = 5000u;
      SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stOut), "SG9 cli --host-audit spawn ok");
      SG_CHECK((0 == stOut.i64ExitCode) && (NULL != stOut.stStdout.pcData) &&
                   (NULL != strstr(stOut.stStdout.pcData, "\"mode\": \"host-audit\"")) &&
                   (NULL != strstr(stOut.stStdout.pcData, "\"hosts_found\": 3")) &&
                   (NULL != strstr(stOut.stStdout.pcData, "\"blocks_up_to_date\": true")) &&
                   (NULL != strstr(stOut.stStdout.pcData, "\"block_sha12\": \"684597303e28\"")) &&
                   (NULL != strstr(stOut.stStdout.pcData, "\"outside_sha12\": \"")) &&
                   (NULL == strstr(stOut.stStdout.pcData, "Personal Rules")),
               "SG9 cli --host-audit --json emits block_sha12=684597303e28 + outside_sha12, 0 leak");
      dao_spawn_res_free(&stOut);
    }
    {
      const char *apcCmd[] = {pcBinPath, "inject-agents", "--host-audit", NULL};
      dao_spawn_cfg_st stCfg;
      dao_spawn_res_st stOut;
      memset(&stCfg, 0, sizeof(stCfg));
      stCfg.pcFile = pcBinPath;
      stCfg.ppcArgv = apcCmd;
      stCfg.u32TimeoutMs = 5000u;
      SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stOut), "SG9 cli --host-audit text spawn ok");
      SG_CHECK((0 == stOut.i64ExitCode) && (NULL != stOut.stStdout.pcData) &&
                   (NULL != strstr(stOut.stStdout.pcData, "block_sha12=684597303e28")) &&
                   (NULL != strstr(stOut.stStdout.pcData, "outside_sha12=")) &&
                   (NULL == strstr(stOut.stStdout.pcData, "Personal Rules")),
               "SG9 cli --host-audit text emits block_sha12=684597303e28 + outside_sha12, 0 leak");
      dao_spawn_res_free(&stOut);
    }
    /* 裸 dao inject-agents --check（向后兼容原 JSON Schema） */
    {
      dao_inject_res_st stBareRes;
      dao_err_clear(&stErr);
      SG_CHECK(DAO_ERR_OK == dao_inject_agents(stBareAgents.pcData, DM_FALSE, &stBareRes, &stErr),
               "SG9 seed bare AGENTS.md ok");
      {
        const char *apcCmd[] = {pcBinPath, "inject-agents", "--check", "--json", NULL};
        dao_spawn_cfg_st stCfg;
        dao_spawn_res_st stOut;
        memset(&stCfg, 0, sizeof(stCfg));
        stCfg.pcFile = pcBinPath;
        stCfg.ppcArgv = apcCmd;
        stCfg.pcCwd = stBareDir.pcData;
        stCfg.u32TimeoutMs = 5000u;
        SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stOut), "SG9 cli bare --check spawn ok");
        SG_CHECK((0 == stOut.i64ExitCode) && (NULL != stOut.stStdout.pcData) &&
                     (NULL != strstr(stOut.stStdout.pcData, "\"action\": \"unchanged\"")) &&
                     (NULL != strstr(stOut.stStdout.pcData, "\"target\": \"AGENTS.md\"")) &&
                     (NULL != strstr(stOut.stStdout.pcData, "\"up_to_date\": true")),
                 "SG9 bare `dao inject-agents --check --json` preserves legacy schema & ./AGENTS.md");
        dao_spawn_res_free(&stOut);
      }
    }
    /* QA P2-1：4 组互斥参数组合全部退 1 */
    {
      const char *apcBad1[] = {pcBinPath, "inject-agents", "--target", "x.md", "--host-audit", NULL};
      const char *apcBad2[] = {pcBinPath, "inject-agents", "--target", "x.md", "--sync-hosts", NULL};
      const char *apcBad3[] = {pcBinPath, "inject-agents", "--check", "--sync-hosts", NULL};
      const char *apcBad4[] = {pcBinPath, "inject-agents", "--host-audit", "--sync-hosts", NULL};
      const char *apcBad5[] = {pcBinPath, "inject-agents", "--host-audit", "--check", NULL};
      const char *const *aapcBads[5] = {apcBad1, apcBad2, apcBad3, apcBad4, apcBad5};
      size_t uB = 0u;
      for (uB = 0u; uB < 5u; uB++)
      {
        dao_spawn_cfg_st stCfg;
        dao_spawn_res_st stOut;
        memset(&stCfg, 0, sizeof(stCfg));
        stCfg.pcFile = pcBinPath;
        stCfg.ppcArgv = aapcBads[uB];
        stCfg.u32TimeoutMs = 5000u;
        SG_CHECK(DM_OK == dao_plat_spawn_sync(&stCfg, &stOut), "SG9 cli mutex flags spawn ok");
        SG_CHECK(1 == stOut.i64ExitCode, "SG9 QA P2-1 mutually exclusive flags rejected exit=1");
        dao_spawn_res_free(&stOut);
      }
    }

    (void)dm_fs_rm_rf(stBareDir.pcData);
    dao_sb_free(&stBareAgents);
    dao_sb_free(&stBareDir);
  }

  if (DM_TRUE == bHadOldOverride)
  {
    (void)dm_os_setenv("DAO_HOME_OVERRIDE", acOldOverride);
  }
  else
  {
    (void)dm_os_unsetenv("DAO_HOME_OVERRIDE");
  }
  (void)dm_fs_rm_rf(stHome.pcData);
  dao_sb_free(&stDocJson);
  dao_sb_free(&stDetail);
  dao_sb_free(&stConflict2);
  dao_sb_free(&stConflict1);
  dao_sb_free(&stCod);
  dao_sb_free(&stCla);
  dao_sb_free(&stGem);
  dao_sb_free(&stHome);
  return;
}

int main(int argc, char **argv)
{
  dao_sb_st stRepo;
  dao_sb_st stBin;
  const char *pcSelf = (argc > 0) ? argv[0] : NULL;

  dao_mem_init();
  dao_sb_init(&stRepo);
  dao_sb_init(&stBin);

  SG_CHECK(DM_TRUE == dao__sg_find_repo_root(&stRepo), "SG0 resolve repo root");
  SG_CHECK(DM_TRUE == dao__sg_find_bin(pcSelf, &stBin), "SG0 resolve dao binary");

  if ((NULL != stRepo.pcData) && ('\0' != stRepo.pcData[0]))
  {
    dao__sg_tc_deprecated_terms(stRepo.pcData);
    dao__sg_tc_plugin_skill_sync(stRepo.pcData);
    dao__sg_tc_no_loose_shi_cards(stRepo.pcData);
    dao__sg_tc_agents_inject_sync(stRepo.pcData);
    dao__sg_tc_dao133_ti_cards_guard(stRepo.pcData);
    dao__sg_tc_dao138_githooks_guard(stRepo.pcData);
    if ((NULL != stBin.pcData) && ('\0' != stBin.pcData[0]))
    {
      dao__sg_tc_host_agents_audit(stRepo.pcData, stBin.pcData);
      dao__sg_tc_tool_count(stRepo.pcData, stBin.pcData);
      dao__sg_tc_view_mixed_args(stBin.pcData);
      dao__sg_tc_pack_depth_cli(stBin.pcData);
    }
  }

  dao_sb_free(&stBin);
  dao_sb_free(&stRepo);

  printf("test_dao_sync_guard: %d passed, %d failed\n", g_iPass, g_iFail);
  return (0 == g_iFail) ? 0 : 1;
}
