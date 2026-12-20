/**
 ******************************************************************************
 * @file    test_dao_golden.c
 * @author  dao
 * @version 0.2.0
 * @brief   TC-DAO-29 真仓历史记录端到端黄金对拍测试（全动态读取，零私有字面量）。
 *
 * 在真实仓库（通过 DAO_TEST_REPO_ROOT 传入，只读调用）上通过 dao_call 执行：
 *   dao_status / dao_cards / dao_problems / dao_report / dao_export / dao_settled_query
 * 动态选取记录中任务数最多的期次（或由 DAO_GOLDEN_EPISODE 指定），核验全量卡片评分、
 * 问题聚类、既定事项、期次大表与离线 HTML 零外链，以及 DM SLUB 全 Tag 0 泄漏。
 ******************************************************************************
 */

#include "dao_internal.h"
#include "engine/dao_engine_internal.h"

#include <dm.h>
#include <dm/mem.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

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

static dao_err_code_et dao__call(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstAct,
                                 dm_in const char *pcTool, dm_in const char *pcArgs,
                                 dm_out dao_sb_st *pstOut, dm_out dao_error_st *pstErr)
{
  dao_call_req_st stReq;

  dao_sb_clear(pstOut);
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pstActor = pstAct;
  stReq.pcTool = pcTool;
  stReq.pcArgsJson = pcArgs;
  return dao_call(&stReq, pstOut, pstErr);
}

static const dao_json_st *dao__find_card(dm_in const dao_json_st *pstArr, dm_in const char *pcId)
{
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstC = pstArr->u.stArr.ppstItems[uIdx];
    const dao_json_st *pstId = (NULL != pstC) ? dao_json_obj_get(pstC, "id") : NULL;
    if ((NULL != pstId) && (DAO_JSON_STR == pstId->eType) && (0 == strcmp(pstId->u.pcStr, pcId)))
    {
      return pstC;
    }
  }
  return NULL;
}

typedef struct dao__ep_stats
{
  dao_sb_st stEpisode;
  size_t uTasks;
  size_t uFinished;
  size_t uOpen;
  size_t uAbandoned;
} dao__ep_stats_st;

static void dao__pick_target_episode(dm_in const dao_state_st *pstState,
                                     dm_out dao__ep_stats_st *pstOut)
{
  char acEnvEp[256];
  const char *pcTarget = NULL;
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  dao_sb_init(&pstOut->stEpisode);
  if ((DM_OK == dao_plat_getenv("DAO_GOLDEN_EPISODE", acEnvEp, sizeof(acEnvEp))) &&
      ('\0' != acEnvEp[0]))
  {
    pcTarget = acEnvEp;
  }
  else
  {
    size_t uBestCnt = 0u;
    for (uIdx = 0u; uIdx < pstState->uTasksLen; uIdx++)
    {
      const char *pcEp = pstState->pstTasks[uIdx].pcEpisode;
      size_t uK = 0u;
      size_t uCnt = 0u;
      if ((NULL == pcEp) || ('\0' == pcEp[0]))
      {
        continue;
      }
      for (uK = 0u; uK < pstState->uTasksLen; uK++)
      {
        if ((NULL != pstState->pstTasks[uK].pcEpisode) &&
            (0 == strcmp(pstState->pstTasks[uK].pcEpisode, pcEp)))
        {
          uCnt++;
        }
      }
      if (uCnt > uBestCnt)
      {
        uBestCnt = uCnt;
        pcTarget = pcEp;
      }
    }
  }
  if (NULL == pcTarget)
  {
    return;
  }
  (void)dao_sb_append(&pstOut->stEpisode, pcTarget);
  for (uIdx = 0u; uIdx < pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstState->pstTasks[uIdx];
    if ((NULL == pstT->pcEpisode) || (0 != strcmp(pstT->pcEpisode, pcTarget)))
    {
      continue;
    }
    pstOut->uTasks++;
    if (DM_TRUE == pstT->bHasFinish)
    {
      pstOut->uFinished++;
    }
    else if (NULL != pstT->pcAbandoned)
    {
      pstOut->uAbandoned++;
    }
    else
    {
      pstOut->uOpen++;
    }
  }
  return;
}

static void dao__verify_all_cards(dm_in const dao_json_st *pstCardsArr,
                                  dm_in const dao_scores_st *pstScores)
{
  size_t uIdx = 0u;
  size_t uMatches = 0u;

  for (uIdx = 0u; uIdx < pstScores->uLen; uIdx++)
  {
    const dao_card_score_st *pstS = &pstScores->pstItems[uIdx];
    const dao_json_st *pstC = dao__find_card(pstCardsArr, pstS->pcId);
    const dao_json_st *pstUses = (NULL != pstC) ? dao_json_obj_get(pstC, "uses") : NULL;
    const dao_json_st *pstScore = (NULL != pstC) ? dao_json_obj_get(pstC, "score") : NULL;
    const dao_json_st *pstState = (NULL != pstC) ? dao_json_obj_get(pstC, "state") : NULL;
    double dGot = 0.0;
    if ((NULL == pstUses) || (NULL == pstScore) || (NULL == pstState))
    {
      continue;
    }
    dGot = (DAO_JSON_NUM == pstScore->eType) ? pstScore->u.dVal : (double)pstScore->u.i64Val;
    if ((pstUses->u.i64Val == (int64)pstS->u32Uses) && (fabs(dGot - pstS->dScore) < 0.051) &&
        (DAO_JSON_STR == pstState->eType) &&
        (0 == strcmp(pstState->u.pcStr, dao_card_grade_zh(pstS->eState))))
    {
      uMatches++;
    }
  }
  CHECK(uMatches == pstScores->uLen, "TC-DAO-29 all cards uses/score/state match engine 100%");
  return;
}

static void dao__check_slub_zero_leak(void)
{
  int iCount = dm_mem_tag_count();
  int iIdx = 0;
  uint64 u64LiveBlocks = 0u;
  uint64 u64LiveBytes = 0u;
  uint64 u64BadFree = dm_mem_bad_free_count();

  for (iIdx = 0; iIdx < iCount; iIdx++)
  {
    dm_mem_tag_stat_st stStat;
    memset(&stStat, 0, sizeof(stStat));
    dm_mem_tag_stat(iIdx, &stStat);
    u64LiveBlocks += stStat.u64LiveBlocks;
    u64LiveBytes += stStat.u64LiveBytes;
  }
  CHECK(0u == u64BadFree, "DM SLUB bad_free_count == 0");
  CHECK((0u == u64LiveBlocks) && (0u == u64LiveBytes), "DM SLUB all-tag zero leak");
  return;
}

static void dao__run_golden_suite(dm_in const char *pcRepo, dm_in const char *pcFlow)
{
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_record_store_st stStore;
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_state_st stState;
  dao_scores_st stScores;
  dao_problem_list_st stProbs;
  dao__ep_stats_st stEp;
  dao_sb_st stRecDir;
  dao_sb_st stOut;
  dao_sb_st stArgs;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stDir;
  dao_error_st stErr;
  dao_json_st *pstJ = NULL;
  size_t uActiveSettled = 0u;
  size_t uIdx = 0u;

  dao_sb_init(&stRecDir);
  (void)dao_sb_appendf(&stRecDir, "%s/yong/%s/data/records", pcRepo, pcFlow);
  if (DM_FALSE == dao_plat_path_is_dir(stRecDir.pcData))
  {
    dao_sb_free(&stRecDir);
    return;
  }
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_config_load(pcRepo, pcFlow, &stCfg, &stErr), "golden config load");
  CHECK(DAO_ERR_OK == dao_lib_load(pcRepo, pcFlow, &stLib, &stErr), "golden lib load");
  CHECK(DAO_ERR_OK == dao_records_store_init(stRecDir.pcData, NULL, &stStore), "golden store");
  CHECK(DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stRep, &stErr), "golden records load");
  CHECK(DAO_ERR_OK == dao_state_fold(&stEvs, &stState), "golden state fold");
  CHECK((stRep.uEvents > 0u) && (0u == stRep.stBadLines.uLen),
        "TC-DAO-29 real records loaded with 0 bad lines");
  CHECK(DAO_ERR_OK == dao_score_compute(&stLib, &stState, &stCfg, &stScores), "golden scores");
  dao_prob_compute(&stLib, &stState, &stCfg, &stProbs);
  dao__pick_target_episode(&stState, &stEp);
  CHECK((stEp.stEpisode.uLen > 0u) && (stEp.uTasks > 0u), "TC-DAO-29 picked non-empty episode");
  for (uIdx = 0u; uIdx < stState.uSettledLen; uIdx++)
  {
    if (NULL == stState.pstSettled[uIdx].pcRevoked)
    {
      uActiveSettled++;
    }
  }

  memset(&stDir, 0, sizeof(stDir));
  stDir.eRole = DAO_ROLE_DIRECTOR;
  stDir.pcName = dao_strdup_tag("", DAO_MEM_TAG_SERVICE);
  stDir.pcPlatform = dao_strdup_tag("golden", DAO_MEM_TAG_SERVICE);
  dao_sb_init(&stOut);
  dao_sb_init(&stArgs);

  CHECK(DAO_ERR_OK == dao_ctx_open(pcRepo, pcFlow, &pstCtx, &stErr), "golden ctx open");
  if (NULL != pstCtx)
  {
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_cards", "{}", &stOut, &stErr),
          "TC-DAO-29 dao_cards succeeds");
    if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
    {
      const dao_json_st *pstCnt = dao_json_obj_get(pstJ, "count");
      const dao_json_st *pstCards = dao_json_obj_get(pstJ, "cards");
      CHECK((NULL != pstCnt) && ((size_t)pstCnt->u.i64Val == stLib.uLen),
            "TC-DAO-29 cards count matches loaded library");
      dao__verify_all_cards(pstCards, &stScores);
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    CHECK((DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_status", "{}", &stOut, &stErr)) &&
              (NULL != strstr(stOut.pcData, "\"open_tasks\"")),
          "TC-DAO-29 dao_status succeeds");

    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_problems", "{}", &stOut, &stErr),
          "TC-DAO-29 dao_problems succeeds");
    if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
    {
      const dao_json_st *pstCnt = dao_json_obj_get(pstJ, "count");
      CHECK((NULL != pstCnt) && ((size_t)pstCnt->u.i64Val == stProbs.uLen),
            "TC-DAO-29 problems count matches engine");
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_settled_query", "{}", &stOut, &stErr),
          "TC-DAO-29 dao_settled_query succeeds");
    if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
    {
      const dao_json_st *pstArr = dao_json_obj_get(pstJ, "settled");
      CHECK((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) &&
                (pstArr->u.stArr.uLen == uActiveSettled),
            "TC-DAO-29 settled count matches folded state");
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    dao_sb_clear(&stArgs);
    (void)dao_sb_append(&stArgs, "{\"kind\":\"\xe6\x80\xbb\xe8\xb4\xa6\",\"episode\":");
    (void)dao_json_append_str(&stArgs, stEp.stEpisode.pcData);
    (void)dao_sb_append_ch(&stArgs, '}');
    CHECK((DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_report", stArgs.pcData, &stOut, &stErr)) &&
              (NULL != strstr(stOut.pcData, "markdown")),
          "TC-DAO-29 dao_report ledger on top episode succeeds");

    CHECK((DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_report",
                                   "{\"kind\":\"\xe5\x8f\x98\xe6\x9b\xb4\"}", &stOut, &stErr)) &&
              (NULL != strstr(stOut.pcData, "rows")),
          "TC-DAO-29 dao_report changes succeeds");

    dao_sb_clear(&stArgs);
    (void)dao_sb_append(&stArgs, "{\"episode\":");
    (void)dao_json_append_str(&stArgs, stEp.stEpisode.pcData);
    (void)dao_sb_append(&stArgs, ",\"format\":\"md\"}");
    CHECK(DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_export", stArgs.pcData, &stOut, &stErr),
          "TC-DAO-29 dao_export MD succeeds");
    if (DAO_ERR_OK == dao_json_parse(stOut.pcData, &pstJ, &stErr))
    {
      const dao_json_st *pstSum = dao_json_obj_get(pstJ, "summary");
      const dao_json_st *pstT = (NULL != pstSum) ? dao_json_obj_get(pstSum, "tasks") : NULL;
      const dao_json_st *pstF = (NULL != pstSum) ? dao_json_obj_get(pstSum, "finished") : NULL;
      const dao_json_st *pstO = (NULL != pstSum) ? dao_json_obj_get(pstSum, "open") : NULL;
      const dao_json_st *pstA = (NULL != pstSum) ? dao_json_obj_get(pstSum, "abandoned") : NULL;
      CHECK((NULL != pstT) && ((size_t)pstT->u.i64Val == stEp.uTasks) && (NULL != pstF) &&
                ((size_t)pstF->u.i64Val == stEp.uFinished) && (NULL != pstO) &&
                ((size_t)pstO->u.i64Val == stEp.uOpen) && (NULL != pstA) &&
                ((size_t)pstA->u.i64Val == stEp.uAbandoned),
            "TC-DAO-29 dao_export MD summary matches folded episode stats");
      dao_json_free(pstJ);
      pstJ = NULL;
    }

    dao_sb_clear(&stArgs);
    (void)dao_sb_append(&stArgs, "{\"episode\":");
    (void)dao_json_append_str(&stArgs, stEp.stEpisode.pcData);
    (void)dao_sb_append(&stArgs, ",\"format\":\"html\"}");
    CHECK((DAO_ERR_OK == dao__call(pstCtx, &stDir, "dao_export", stArgs.pcData, &stOut, &stErr)) &&
              (NULL != strstr(stOut.pcData, "<!-- dao-export -->")) &&
              (NULL == strstr(stOut.pcData, "http://")) &&
              (NULL == strstr(stOut.pcData, "https://")),
          "TC-DAO-29 dao_export HTML is offline zero-external-link");

    dao_ctx_free(pstCtx);
  }

  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  dao_actor_free(&stDir);
  dao_sb_free(&stEp.stEpisode);
  dao_prob_list_free(&stProbs);
  dao_scores_free(&stScores);
  dao_state_free(&stState);
  dao_event_list_free(&stEvs);
  dao_load_report_free(&stRep);
  dao_records_store_free(&stStore);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  dao_sb_free(&stRecDir);
  return;
}

int main(void)
{
  char acRepo[1024];
  char acFlow[128];
  const char *pcFlow = "video-flow";

  dao_mem_init();
  /* 隔离宿主机会话环境变量，防止只读黄金对拍受宿主机环境干扰 */
  (void)dm_os_unsetenv("DAO_TRANSCRIPT_PATH");
  (void)dm_os_unsetenv("DAO_CONVERSATION_ID");
  (void)dm_os_unsetenv("ANTIGRAVITY_CONVERSATION_ID");
  (void)dm_os_unsetenv("ANTIGRAVITY_APP_DATA_DIR");
  (void)dm_os_unsetenv("AGY_CONVERSATION_ID");
  (void)dm_os_unsetenv("CODEX_HOME");
  (void)dm_os_unsetenv("CODEX_SESSION_ID");
  (void)dm_os_unsetenv("CODEX_THREAD_ID");
  (void)dm_os_unsetenv("AI_AGENT");
  (void)dm_os_unsetenv("OPENCODE");
  (void)dm_os_unsetenv("OPENCODE_SESSION_ID");
  (void)dm_os_unsetenv("OPENCODE_DB");
  (void)dm_os_unsetenv("DAO_OPENCODE_PROBE_SCRIPT");
  (void)dm_os_unsetenv("DAO_HOST");
  (void)dm_os_unsetenv("DAO_ORCHESTRATOR");
  {
    dao_kvlist_st stBf;
    dao_sb_st stEnvKey;
    size_t uBi = 0u;
    dao_kv_init(&stBf);
    dao_sb_init(&stEnvKey);
    if (DAO_ERR_OK == dao_plat_collect_env_prefix("BOTFLOW_", &stBf))
    {
      for (uBi = 0u; uBi < stBf.uLen; uBi++)
      {
        if (NULL != stBf.pstItems[uBi].pcKey)
        {
          dao_sb_clear(&stEnvKey);
          (void)dao_sb_appendf(&stEnvKey, "BOTFLOW_%s", stBf.pstItems[uBi].pcKey);
          (void)dm_os_unsetenv(stEnvKey.pcData);
        }
      }
    }
    dao_sb_free(&stEnvKey);
    dao_kv_free(&stBf);
  }
  if (DM_OK != dao_plat_getenv("DAO_TEST_REPO_ROOT", acRepo, sizeof(acRepo)))
  {
    (void)printf("test_dao_golden: skipped (DAO_TEST_REPO_ROOT not set)\n");
    return 0;
  }
  if (DM_FALSE == dao_plat_path_is_dir(acRepo))
  {
    (void)printf("test_dao_golden: skipped (repo dir absent)\n");
    return 0;
  }
  if ((DM_OK == dao_plat_getenv("DAO_GOLDEN_FLOW", acFlow, sizeof(acFlow))) && ('\0' != acFlow[0]))
  {
    pcFlow = acFlow;
  }

  dao__run_golden_suite(acRepo, pcFlow);
  dao__check_slub_zero_leak();
  (void)printf("test_dao_golden: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
