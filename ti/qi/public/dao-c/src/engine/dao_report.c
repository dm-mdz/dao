/**
 ******************************************************************************
 * @file    dao_report.c
 * @author  dao
 * @version 0.2.0
 * @brief   汇报（dao_report 含 OVERWEIGHT）、离线大表汇出（dao_export MD/HTML
 *          与 --out 防误覆校验）、配置回放（dao_replay）与卡库体检（dao_check）。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>
#include <dm/sha256.h>

#include <math.h>   /* fabs */
#include <stdio.h>  /* snprintf */
#include <string.h> /* strcmp / strstr / strlen */

#define DAO__EXPORT_MARKER "<!-- dao-export -->"

/* ==========================================================================
 * 漏填与停工清单（原属 dao_evolve，汇报与队列共用）
 * ========================================================================== */

dao_json_st *dao_evolve_missing_json(dm_in const dao_call_ctx_st *pstC)
{
  dao_json_st *pstArr = dao_json_new_arr();
  int64 i64Now = dao_cctx_now(pstC);
  int64 i64Lim = (int64)pstC->pstCfg->stSession.u64OverdueHours * 3600000LL;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    const char *pcWhat = NULL;
    dao_json_st *pstRow = NULL;
    char acStart[32];
    if (DM_FALSE == dao_state_task_is_open(pstT))
    {
      continue;
    }
    if (NULL != pstT->pcWaiting)
    {
      pcWhat = "\xe7\xad\x89\xe4\xb8\x8a\xe6\xb8\xb8";
    }
    else if (DM_TRUE == pstT->bHasBackfill)
    {
      pcWhat = "\xe5\x9b\x9e\xe5\xa1\xab\xe4\xba\x86\xe6\xb2\xa1\xe4\xba\xa4\xe5\x9b\x9e";
    }
    else if ((i64Now - pstT->i64Started) > i64Lim)
    {
      pcWhat =
          "\xe5\xbc\x80\xe4\xba\x86\xe5\xbe\x88\xe4\xb9\x85\xe6\xb2\xa1\xe5\x9b\x9e\xe5\xa1\xab";
    }
    else
    {
      continue;
    }
    dao_plat_format_local_time(pstT->i64Started, acStart, sizeof(acStart));
    pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "task", pstT->pcId);
    dao_jset_str(pstRow, "post", pstT->pcPost);
    dao_jset_str(pstRow, "subtask", pstT->pcSubtask);
    dao_jset_str(pstRow, "started", acStart);
    dao_jset_str(pstRow, "what", pcWhat);
    dao_jset_opt_str(pstRow, "waiting", pstT->pcWaiting);
    (void)dao_json_arr_push(pstArr, pstRow);
  }
  return pstArr;
}

dao_json_st *dao_evolve_stop_items_json(dm_in const dao_call_ctx_st *pstC)
{
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstC->pstState->uDraftsLen; uIdx++)
  {
    const dao_draft_st *pstD = &pstC->pstState->pstDrafts[uIdx];
    dao_draft_status_st stSt;
    dao_evolve_draft_status(pstC, pstD, &stSt);
    if ((DAO_DST_AWAIT_USER == stSt.eKind) && (DM_TRUE == stSt.bStop))
    {
      dao_json_st *pstRow = dao_json_new_obj();
      dao_jset_str(pstRow, "id", pstD->pcId);
      dao_jset_opt_str(pstRow, "card", pstD->pcCard);
      dao_jset_str(pstRow, "why", "await user approval (stop work)");
      (void)dao_json_arr_push(pstArr, pstRow);
    }
  }
  return pstArr;
}

/* ==========================================================================
 * 汇报：变更 / 总账 / 漏填 / 不再过问 / 自动处理 + OVERWEIGHT 预警
 * ========================================================================== */

static dao_json_st *dao__overweight_tasks_json(dm_in const dao_state_st *pstState,
                                               dm_in const char *pcEpisode)
{
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstState->pstTasks[uIdx];
    dao_json_st *pstRow = NULL;
    if (pstT->stUsage.u32CompactCount < 1u)
    {
      continue;
    }
    if ((NULL != pcEpisode) &&
        ((NULL == pstT->pcEpisode) || (0 != strcmp(pstT->pcEpisode, pcEpisode))))
    {
      continue;
    }
    pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "task", pstT->pcId);
    dao_jset_str(pstRow, "post", pstT->pcPost);
    dao_jset_str(pstRow, "subtask", pstT->pcSubtask);
    dao_jset_int(pstRow, "compact_count", (int64)pstT->stUsage.u32CompactCount);
    dao_jset_int(pstRow, "peak_context", (int64)pstT->stUsage.u64PeakContext);
    dao_jset_str(pstRow, "warning", "OVERWEIGHT");
    (void)dao_json_arr_push(pstArr, pstRow);
  }
  return pstArr;
}

static dao_json_st *dao__report_changes(dm_io dao_call_ctx_st *pstC, dm_in const char *pcEp)
{
  dao_json_st *pstOut = dao_json_new_obj();
  dao_json_st *pstRows = dao_json_new_arr();
  dao_json_st *pstVoided = dao_json_new_arr();
  dao_json_st *pstLoud = NULL;
  dao_json_st *pstQuiet = NULL;
  dao_sb_st stMd;
  size_t uIdx = 0u;

  dao_sb_init(&stMd);
  (void)dao_sb_append(&stMd,
                      "| 时间 | 卡 | 改动 | 版本 | 改了什么 |\n| --- | --- | --- | --- | --- |\n");
  for (uIdx = 0u; uIdx < pstC->pstState->uWritesLen; uIdx++)
  {
    const dao_written_st *pstW = &pstC->pstState->pstWrites[uIdx];
    const dao_draft_st *pstD = dao_state_find_draft(pstC->pstState, pstW->pcDraft);
    const char *pcWhat = (NULL != pstD) ? dao_kv_get(&pstD->stFields, "what") : "";
    const char *pcDep = (NULL != pstD) ? dao_kv_get(&pstD->stFields, "episode") : NULL;
    char acTime[32];
    dao_json_st *pstRow = NULL;
    if ((NULL != pcEp) && ((NULL == pcDep) || (0 != strcmp(pcDep, pcEp))))
    {
      continue;
    }
    dao_plat_format_local_time(pstW->i64At, acTime, sizeof(acTime));
    pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "time", acTime);
    dao_jset_str(pstRow, "card", pstW->pcCard);
    dao_jset_str(pstRow, "change", pstW->pcChange);
    dao_jset_int(pstRow, "from", (int64)pstW->u32FromVer);
    dao_jset_int(pstRow, "to", (int64)pstW->u32ToVer);
    dao_jset_str(pstRow, "what", (NULL != pcWhat) ? pcWhat : "");
    dao_jset_opt_str(pstRow, "commit", pstW->pcCommit);
    (void)dao_json_arr_push(pstRows, pstRow);
    (void)dao_sb_appendf(&stMd, "| %s | %s | %s | v%u->v%u | %s |\n", acTime, pstW->pcCard,
                         pstW->pcChange, (unsigned)pstW->u32FromVer, (unsigned)pstW->u32ToVer,
                         (NULL != pcWhat) ? pcWhat : "");
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uDraftsLen; uIdx++)
  {
    const dao_draft_st *pstD = &pstC->pstState->pstDrafts[uIdx];
    const char *pcDep = dao_kv_get(&pstD->stFields, "episode");
    char acTime[32];
    dao_json_st *pstRow = NULL;
    if ((NULL == pstD->pcVoided) || (NULL == pstD->pcVoidedWas) ||
        (0 != strcmp(pstD->pcVoidedWas, "\xe7\xad\x89\xe7\x94\xa8\xe6\x88\xb7\xe6\x89\xb9")) ||
        (DM_FALSE == pstD->bHasVoidedBy) || (DAO_ROLE_DIRECTOR != pstD->stVoidedBy.eRole))
    {
      continue;
    }
    if ((NULL != pcEp) && ((NULL == pcDep) || (0 != strcmp(pcDep, pcEp))))
    {
      continue;
    }
    dao_plat_format_local_time((DM_TRUE == pstD->bHasVoidedAt) ? pstD->i64VoidedAt : pstD->i64At,
                               acTime, sizeof(acTime));
    pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "draft", pstD->pcId);
    dao_jset_opt_str(pstRow, "card", pstD->pcCard);
    dao_jset_str(pstRow, "kind", pstD->pcKind);
    dao_jset_str(pstRow, "reason", pstD->pcVoided);
    dao_jset_opt_str(pstRow, "by", pstD->stVoidedBy.pcName);
    dao_jset_str(pstRow, "time", acTime);
    (void)dao_json_arr_push(pstVoided, pstRow);
  }
  if (pstVoided->u.stArr.uLen > 0u)
  {
    (void)dao_sb_append(&stMd, "\n### \xe4\xbd\x9c\xe5\xba\x9f\xef\xbc\x88\xe7\xad\x89\xe4\xbd\xa0"
                               "\xe6\x89\xb9\xe7\x9a\x84\xef\xbc\x89\n");
    for (uIdx = 0u; uIdx < pstVoided->u.stArr.uLen; uIdx++)
    {
      const dao_json_st *pstV = pstVoided->u.stArr.ppstItems[uIdx];
      (void)dao_sb_appendf(&stMd, "- %s (%s) by %s: %s\n", dao_st_jstr(pstV, "draft"),
                           (NULL != dao_st_jstr(pstV, "card")) ? dao_st_jstr(pstV, "card") : "-",
                           (NULL != dao_st_jstr(pstV, "by")) ? dao_st_jstr(pstV, "by") : "director",
                           dao_st_jstr(pstV, "reason"));
    }
  }
  dao_evolve_triggers_split(pstC, &pstLoud, &pstQuiet);
  dao_json_free(pstLoud);
  dao_jset_str(pstOut, "title", "dao \xe5\x8f\x98\xe6\x9b\xb4\xe6\xb1\x87\xe6\x8a\xa5");
  (void)dao_json_obj_set(pstOut, "rows", pstRows);
  (void)dao_json_obj_set(pstOut, "voided_await_user", pstVoided);
  (void)dao_json_obj_set(pstOut, "quiet_triggers", pstQuiet);
  (void)dao_json_obj_set(pstOut, "overweight", dao__overweight_tasks_json(pstC->pstState, pcEp));
  {
    dao_problem_list_st stProbs;
    dao_sv_st stTopIds;
    size_t uOpenProbs = 0u;
    size_t uP = 0u;
    dao_prob_compute(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stProbs);
    dao_sv_init(&stTopIds);
    for (uP = 0u; uP < stProbs.uLen; uP++)
    {
      if ((NULL != stProbs.pstItems[uP].pcStatus) &&
          (0 != strcmp(stProbs.pstItems[uP].pcStatus, "\xe5\xb7\xb2\xe8\xa7\xa3\xe5\x86\xb3")))
      {
        uOpenProbs++;
        if (stTopIds.uLen < 5u)
        {
          (void)dao_sv_push(&stTopIds, stProbs.pstItems[uP].pcId);
        }
      }
    }
    dao_jset_int(pstOut, "open_problems_count", (int64)uOpenProbs);
    dao_jset_sv(pstOut, "open_problems_top", &stTopIds);
    dao_sv_free(&stTopIds);
    dao_prob_list_free(&stProbs);
  }
  dao_jset_str(pstOut, "markdown", stMd.pcData);
  dao_sb_free(&stMd);
  return pstOut;
}

static void dao__ledger_overturn_stats(dm_in const dao_state_st *pstSt, dm_in const char *pcEp,
                                       dm_out size_t *puJudged, dm_out size_t *puOverturned)
{
  size_t uIdx = 0u;

  *puJudged = 0u;
  *puOverturned = 0u;
  for (uIdx = 0u; uIdx < pstSt->uJudgsLen; uIdx++)
  {
    const dao_judgment_st *pstJ = &pstSt->pstJudgs[uIdx];
    const dao_task_st *pstT =
        (NULL != pstJ->pcTask) ? dao_state_find_task(pstSt, pstJ->pcTask) : NULL;
    const char *pcJep = (NULL != pstT) ? pstT->pcEpisode : dao_st_jstr(pstJ->pstSubject, "episode");
    bool_t bNonUserPrev = DM_FALSE;
    size_t uR = 0u;
    if ((0u == pstJ->uResLen) || ((NULL != pcJep) && (0 != strcmp(pcJep, pcEp))) ||
        ((NULL != pstJ->pcTask) && (NULL == pstT)))
    {
      continue;
    }
    (*puJudged)++;
    if ((pstJ->uResLen < 2u) || (DM_FALSE == pstJ->pstResList[pstJ->uResLen - 1u].bHasActor) ||
        (DAO_ROLE_USER != pstJ->pstResList[pstJ->uResLen - 1u].stActor.eRole))
    {
      continue;
    }
    for (uR = 0u; uR + 1u < pstJ->uResLen; uR++)
    {
      if ((DM_FALSE == pstJ->pstResList[uR].bHasActor) ||
          (DAO_ROLE_USER != pstJ->pstResList[uR].stActor.eRole))
      {
        bNonUserPrev = DM_TRUE;
        break;
      }
    }
    if (DM_TRUE == bNonUserPrev)
    {
      (*puOverturned)++;
    }
  }
  return;
}

static dao_json_st *dao__report_ledger(dm_io dao_call_ctx_st *pstC, dm_in const char *pcEp)
{
  dao_json_st *pstOut = dao_json_new_obj();
  dao_json_st *pstData = dao_json_new_obj();
  dao_json_st *pstOver = dao__overweight_tasks_json(pstC->pstState, pcEp);
  size_t uTasks = 0u;
  size_t uFin = 0u;
  size_t uAband = 0u;
  size_t uBacks = 0u;
  size_t uRet = 0u;
  size_t uAuto = 0u;
  size_t uJudged = 0u;
  size_t uOverturned = 0u;
  double dOverturnRate = 0.0;
  size_t uIdx = 0u;
  dao_sb_st stConc;

  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    if ((NULL == pstT->pcEpisode) || (0 != strcmp(pstT->pcEpisode, pcEp)))
    {
      continue;
    }
    uTasks++;
    if (DM_TRUE == pstT->bHasFinish)
    {
      uFin++;
    }
    if (NULL != pstT->pcAbandoned)
    {
      uAband++;
    }
    uBacks += pstT->uVoidedLen;
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uReviewsLen; uIdx++)
  {
    const dao_review_st *pstR = &pstC->pstState->pstReviews[uIdx];
    const dao_task_st *pstT = dao_state_find_task(pstC->pstState, pstR->pcTask);
    if ((NULL != pstT) && (NULL != pstT->pcEpisode) && (0 == strcmp(pstT->pcEpisode, pcEp)) &&
        (DM_FALSE == pstR->bPass))
    {
      uRet++;
    }
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uSettledLen; uIdx++)
  {
    size_t uK = 0u;
    for (uK = 0u; uK < pstC->pstState->pstSettled[uIdx].uAppliedLen; uK++)
    {
      const char *pcAep = pstC->pstState->pstSettled[uIdx].pstApplied[uK].pcEpisode;
      if ((NULL != pcAep) && (0 == strcmp(pcAep, pcEp)))
      {
        uAuto++;
      }
    }
  }
  dao__ledger_overturn_stats(pstC->pstState, pcEp, &uJudged, &uOverturned);
  dOverturnRate = (uJudged > 0u) ? ((double)uOverturned / (double)uJudged) : 0.0;
  dao_sb_init(&stConc);
  (void)dao_sb_appendf(&stConc,
                       "%s: tasks=%zu (finished=%zu, abandoned=%zu), returned=%zu, "
                       "overweight=%zu, user_overturn=%zu/%zu (%.1f%%)",
                       pcEp, uTasks, uFin, uAband, uRet, pstOver->u.stArr.uLen, uOverturned,
                       uJudged, dOverturnRate * 100.0);
  dao_jset_str(pstOut, "title", "\xe6\xaf\x8f\xe6\x9c\x9f\xe6\x80\xbb\xe8\xb4\xa6");
  dao_jset_str(pstOut, "conclusion", stConc.pcData);
  dao_jset_int(pstData, "tasks", (int64)uTasks);
  dao_jset_int(pstData, "finished", (int64)uFin);
  dao_jset_int(pstData, "abandoned", (int64)uAband);
  dao_jset_int(pstData, "returned", (int64)uRet);
  dao_jset_int(pstData, "backs", (int64)uBacks);
  dao_jset_int(pstData, "auto_handled", (int64)uAuto);
  dao_jset_int(pstData, "overweight_count", (int64)pstOver->u.stArr.uLen);
  dao_jset_int(pstData, "judged_total", (int64)uJudged);
  dao_jset_int(pstData, "user_overturned", (int64)uOverturned);
  dao_jset_num(pstData, "user_overturn_rate", dOverturnRate);
  {
    dao_problem_list_st stProbs;
    size_t uOpenProbs = 0u;
    size_t uP = 0u;
    dao_prob_compute(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stProbs);
    for (uP = 0u; uP < stProbs.uLen; uP++)
    {
      if ((NULL != stProbs.pstItems[uP].pcStatus) &&
          (0 != strcmp(stProbs.pstItems[uP].pcStatus, "\xe5\xb7\xb2\xe8\xa7\xa3\xe5\x86\xb3")))
      {
        uOpenProbs++;
      }
    }
    dao_jset_int(pstData, "open_problems_count", (int64)uOpenProbs);
    dao_jset_int(pstOut, "open_problems_count", (int64)uOpenProbs);
    dao_prob_list_free(&stProbs);
  }
  {
    dao_json_st *pstTolDebts =
        dao_rework_collect_tolerated_debts_json(pstC->pstState, pcEp, NULL);
    size_t uTolCnt = (NULL != pstTolDebts) ? pstTolDebts->u.stArr.uLen : 0u;
    dao_jset_int(pstData, "tolerated_debts_count", (int64)uTolCnt);
    dao_jset_int(pstOut, "tolerated_debts_count", (int64)uTolCnt);
    (void)dao_json_obj_set(pstOut, "tolerated_debts", pstTolDebts);
  }
  (void)dao_json_obj_set(pstOut, "data", pstData);
  (void)dao_json_obj_set(pstOut, "overweight", pstOver);
  dao_jset_str(pstOut, "markdown", stConc.pcData);
  dao_sb_free(&stConc);
  dao_upfront_attach_collision_alerts(pstC, NULL, pstOut);
  return pstOut;
}

static dao_err_code_et dao__eng_report_extra(dm_io dao_call_ctx_st *pstC, dm_in const char *pcKind,
                                             dm_in const char *pcEp,
                                             dm_in const dao_json_st *pstArgs,
                                             dm_out dao_json_st **ppstOut,
                                             dm_out dao_error_st *pstErr);

dao_err_code_et dao_eng_report(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcKind = NULL;
  const char *pcEp = dao_arg_opt_str(pstArgs, "episode");
  dao_err_code_et eRc = dao_arg_req_str(pstArgs, "kind", "report kind", &pcKind, pstErr);

  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (0 == strcmp(pcKind, "\xe5\x8f\x98\xe6\x9b\xb4"))
  {
    *ppstOut = dao__report_changes(pstC, pcEp);
    return DAO_ERR_OK;
  }
  if (0 == strcmp(pcKind, "\xe6\x80\xbb\xe8\xb4\xa6"))
  {
    if (NULL == pcEp)
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "ledger report requires episode");
    }
    *ppstOut = dao__report_ledger(pstC, pcEp);
    return DAO_ERR_OK;
  }
  if (0 == strcmp(pcKind, "\xe6\xbc\x8f\xe5\xa1\xab"))
  {
    dao_json_st *pstOut = dao_json_new_obj();
    dao_jset_str(pstOut, "title", "\xe6\xbc\x8f\xe5\xa1\xab\xe6\xb8\x85\xe5\x8d\x95");
    (void)dao_json_obj_set(pstOut, "rows", dao_evolve_missing_json(pstC));
    (void)dao_json_obj_set(pstOut, "overweight", dao__overweight_tasks_json(pstC->pstState, pcEp));
    *ppstOut = pstOut;
    return DAO_ERR_OK;
  }
  if (0 == strcmp(pcKind, "\xe4\xb8\x8d\xe5\x86\x8d\xe8\xbf\x87\xe9\x97\xae"))
  {
    dao_json_st *pstOut = dao_json_new_obj();
    dao_json_st *pstRows = dao_json_new_arr();
    size_t uIdx = 0u;
    for (uIdx = 0u; uIdx < pstC->pstState->uSettledLen; uIdx++)
    {
      const dao_settled_st *pstS = &pstC->pstState->pstSettled[uIdx];
      dao_json_st *pstRow = NULL;
      if (NULL != pstS->pcRevoked)
      {
        continue;
      }
      pstRow = dao_json_new_obj();
      dao_jset_str(pstRow, "id", pstS->pcId);
      dao_jset_str(pstRow, "content", pstS->pcContent);
      dao_jset_str(pstRow, "quote", pstS->pcQuote);
      dao_jset_str(pstRow, "scope", pstS->pcScope);
      dao_jset_str(pstRow, "scope_value", pstS->pcScopeValue);
      dao_jset_int(pstRow, "applied", (int64)pstS->uAppliedLen);
      (void)dao_json_arr_push(pstRows, pstRow);
    }
    dao_jset_str(pstOut, "title",
                 "\xe4\xb8\x8d\xe5\x86\x8d\xe8\xbf\x87\xe9\x97\xae\xe6\xb8\x85\xe5\x8d\x95");
    (void)dao_json_obj_set(pstOut, "rows", pstRows);
    *ppstOut = pstOut;
    return DAO_ERR_OK;
  }
  if (0 == strcmp(pcKind, "\xe8\x87\xaa\xe5\x8a\xa8\xe5\xa4\x84\xe7\x90\x86"))
  {
    dao_json_st *pstOut = dao_json_new_obj();
    dao_json_st *pstRows = dao_json_new_arr();
    size_t uIdx = 0u;
    if (NULL == pcEp)
    {
      dao_json_free(pstOut);
      dao_json_free(pstRows);
      return dao_err_set(pstErr, DAO_ERR_ARGS, "auto-handled report requires episode");
    }
    for (uIdx = 0u; uIdx < pstC->pstState->uSettledLen; uIdx++)
    {
      const dao_settled_st *pstS = &pstC->pstState->pstSettled[uIdx];
      size_t uK = 0u;
      for (uK = 0u; uK < pstS->uAppliedLen; uK++)
      {
        const dao_settled_apply_st *pstA = &pstS->pstApplied[uK];
        dao_json_st *pstRow = NULL;
        if ((NULL == pstA->pcEpisode) || (0 != strcmp(pstA->pcEpisode, pcEp)))
        {
          continue;
        }
        pstRow = dao_json_new_obj();
        dao_jset_str(pstRow, "settled", pstS->pcId);
        dao_jset_str(pstRow, "what", pstA->pcWhat);
        dao_jset_opt_str(pstRow, "by", pstA->pcBy);
        (void)dao_json_arr_push(pstRows, pstRow);
      }
    }
    dao_jset_str(pstOut, "title",
                 "\xe6\x9c\xac\xe6\x9c\x9f\xe8\x87\xaa\xe5\x8a\xa8\xe5\xa4\x84\xe7\x90\x86\xe8\xae"
                 "\xb0\xe5\xbd\x95");
    (void)dao_json_obj_set(pstOut, "rows", pstRows);
    *ppstOut = pstOut;
    return DAO_ERR_OK;
  }
  return dao__eng_report_extra(pstC, pcKind, pcEp, pstArgs, ppstOut, pstErr);
}

/* ==========================================================================
 * 汇出大表（MD 与零外链离线 HTML）+ --out 防误覆非 dao 汇出文件校验
 * ========================================================================== */

static int dao__rep_collect_flows_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  if ((DAO_DIRENT_DIR == iType) && ('.' != pcName[0]))
  {
    (void)dao_sv_push((dao_sv_st *)pvUser, pcName);
  }
  return 0;
}

typedef struct dao__ti_stat
{
  const dao_card_st *pstCard;
  uint32 u32Hits;
  uint32 u32Problems;
  dao_sv_st stFlows;
} dao__ti_stat_st;

static void dao__ti_tally_dir(dm_in const char *pcRecDir, dm_in const char *pcFlowName,
                              dm_io dao__ti_stat_st *pstStats, dm_in size_t uStatLen)
{
  dao_record_store_st stStore;
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_state_st stState;
  dao_error_st stIgn;
  size_t uT = 0u;
  size_t uR = 0u;

  if (DM_FALSE == dao_plat_path_is_dir(pcRecDir))
  {
    return;
  }
  dao_err_clear(&stIgn);
  if (DAO_ERR_OK != dao_records_store_init(pcRecDir, "local", &stStore))
  {
    return;
  }
  if (DAO_ERR_OK != dao_records_load(&stStore, &stEvs, &stRep, &stIgn))
  {
    dao_records_store_free(&stStore);
    return;
  }
  memset(&stState, 0, sizeof(stState));
  if (DAO_ERR_OK == dao_state_fold(&stEvs, &stState))
  {
    for (uT = 0u; uT < stState.uTasksLen; uT++)
    {
      dao_sv_st stChosen;
      size_t uC = 0u;
      dao_sv_init(&stChosen);
      (void)dao_state_task_chosen_cards(&stState.pstTasks[uT], &stChosen);
      for (uC = 0u; uC < stChosen.uLen; uC++)
      {
        size_t uS = 0u;
        for (uS = 0u; uS < uStatLen; uS++)
        {
          if (0 == strcmp(pstStats[uS].pstCard->pcId, stChosen.ppcItems[uC]))
          {
            pstStats[uS].u32Hits++;
            if (DM_FALSE == dao_sv_contains(&pstStats[uS].stFlows, pcFlowName))
            {
              (void)dao_sv_push(&pstStats[uS].stFlows, pcFlowName);
            }
            break;
          }
        }
      }
      dao_sv_free(&stChosen);
    }
    for (uR = 0u; uR < stState.uReviewsLen; uR++)
    {
      const dao_review_st *pstRev = &stState.pstReviews[uR];
      if ((DM_FALSE == pstRev->bPass) && (DM_TRUE == pstRev->bHasProblem) &&
          (NULL != pstRev->stProblem.pcCard))
      {
        size_t uS = 0u;
        for (uS = 0u; uS < uStatLen; uS++)
        {
          if (0 == strcmp(pstStats[uS].pstCard->pcId, pstRev->stProblem.pcCard))
          {
            pstStats[uS].u32Problems++;
            break;
          }
        }
      }
    }
    dao_state_free(&stState);
  }
  dao_event_list_free(&stEvs);
  dao_load_report_free(&stRep);
  dao_records_store_free(&stStore);
  return;
}

static dao_json_st *dao__report_ti_rollup(dm_io dao_call_ctx_st *pstC)
{
  dao_json_st *pstOut = dao_json_new_obj();
  dao_json_st *pstRows = dao_json_new_arr();
  dao__ti_stat_st *pstStats = NULL;
  size_t uStatLen = 0u;
  dao_sv_st stFlows;
  dao_sb_st stDir;
  size_t uIdx = 0u;

  pstStats = (dao__ti_stat_st *)dao_mem_calloc(pstC->pstLib->uLen + 1u, sizeof(dao__ti_stat_st),
                                               DAO_MEM_TAG_SERVICE);
  if (NULL != pstStats)
  {
    for (uIdx = 0u; uIdx < pstC->pstLib->uLen; uIdx++)
    {
      if (DAO_DOMAIN_TI == pstC->pstLib->pstCards[uIdx].u8Domain)
      {
        pstStats[uStatLen].pstCard = &pstC->pstLib->pstCards[uIdx];
        dao_sv_init(&pstStats[uStatLen].stFlows);
        uStatLen++;
      }
    }
  }
  dao_sb_init(&stDir);
  dao_sv_init(&stFlows);
  (void)dao_sb_appendf(&stDir, "%s/ti/data/records", pstC->pcRoot);
  dao__ti_tally_dir(stDir.pcData, "ti", pstStats, uStatLen);
  dao_sb_clear(&stDir);
  (void)dao_sb_appendf(&stDir, "%s/yong", pstC->pcRoot);
  if (DM_TRUE == dao_plat_path_is_dir(stDir.pcData))
  {
    (void)dao_plat_scandir(stDir.pcData, dao__rep_collect_flows_cb, &stFlows);
    dao_sv_sort(&stFlows);
    for (uIdx = 0u; uIdx < stFlows.uLen; uIdx++)
    {
      dao_sb_clear(&stDir);
      (void)dao_sb_appendf(&stDir, "%s/yong/%s/data/records", pstC->pcRoot,
                           stFlows.ppcItems[uIdx]);
      dao__ti_tally_dir(stDir.pcData, stFlows.ppcItems[uIdx], pstStats, uStatLen);
    }
  }
  for (uIdx = 0u; uIdx < uStatLen; uIdx++)
  {
    const dao_card_score_st *pstSc =
        dao_scores_find(dao_cctx_scores(pstC), pstStats[uIdx].pstCard->pcId);
    dao_json_st *pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "id", pstStats[uIdx].pstCard->pcId);
    dao_jset_str(pstRow, "layer", dao_layer_zh(pstStats[uIdx].pstCard->eLayer));
    dao_jset_str(pstRow, "title", pstStats[uIdx].pstCard->pcTitle);
    dao_jset_int(pstRow, "cross_flow_hits", (int64)pstStats[uIdx].u32Hits);
    dao_jset_int(pstRow, "cross_flow_problems", (int64)pstStats[uIdx].u32Problems);
    dao_jset_sv(pstRow, "flows_seen", &pstStats[uIdx].stFlows);
    if (NULL != pstSc)
    {
      dao_jset_num(pstRow, "score", pstSc->dScore);
      dao_jset_str(pstRow, "state", dao_card_grade_zh(pstSc->eState));
    }
    (void)dao_json_arr_push(pstRows, pstRow);
    dao_sv_free(&pstStats[uIdx].stFlows);
  }
  dao_mem_free(pstStats);
  dao_sv_free(&stFlows);
  dao_sb_free(&stDir);
  dao_jset_str(pstOut, "title",
               "dao \xe4\xbd\x93\xe5\x8d\xa1\xe8\xb7\xa8\xe6\xb5\x81\xe7\xbb\x9f\xe8\xae\xa1");
  dao_jset_int(pstOut, "ti_cards_count", (int64)uStatLen);
  (void)dao_json_obj_set(pstOut, "rows", pstRows);
  return pstOut;
}

dao_err_code_et dao_brief_attach_obj(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                     dm_in dao_json_st *pstVal)
{
  dao_err_code_et eRc = DAO_ERR_IO;

  if ((NULL == pstObj) || (NULL == pcKey) || (NULL == pstVal))
  {
    dao_json_free(pstVal);
    return (NULL == pstVal) ? DAO_ERR_IO : DAO_ERR_ARGS;
  }
  eRc = dao_json_obj_set(pstObj, pcKey, pstVal);
  if (DAO_ERR_OK != eRc)
  {
    dao_json_free(pstVal);
  }
  return eRc;
}

dao_err_code_et dao_brief_attach_arr(dm_io dao_json_st *pstArr, dm_in dao_json_st *pstItem)
{
  dao_err_code_et eRc = DAO_ERR_IO;

  if ((NULL == pstArr) || (NULL == pstItem))
  {
    dao_json_free(pstItem);
    return (NULL == pstItem) ? DAO_ERR_IO : DAO_ERR_ARGS;
  }
  eRc = dao_json_arr_push(pstArr, pstItem);
  if (DAO_ERR_OK != eRc)
  {
    dao_json_free(pstItem);
  }
  return eRc;
}

dao_err_code_et dao_brief_set_str(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                  dm_in const char *pcVal)
{
  return dao_brief_attach_obj(pstObj, pcKey, dao_json_new_str((NULL != pcVal) ? pcVal : ""));
}

dao_err_code_et dao_brief_set_opt_str(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                      dm_in const char *pcVal)
{
  return dao_brief_attach_obj(pstObj, pcKey,
                              (NULL != pcVal) ? dao_json_new_str(pcVal) : dao_json_new_null());
}

dao_err_code_et dao_brief_set_int(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                  dm_in int64 i64Val)
{
  return dao_brief_attach_obj(pstObj, pcKey, dao_json_new_int(i64Val));
}

dao_err_code_et dao_brief_set_num(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                  dm_in double dVal)
{
  return dao_brief_attach_obj(pstObj, pcKey, dao_json_new_num(dVal));
}

typedef struct dao__brief_counts
{
  size_t uLedgerEvents;
  int64 i64LedgerLastTs;
  size_t uTasksTotal;
  size_t uTasksOpen;
  size_t uTasksFinished;
  size_t uTasksAbandoned;
  size_t uTasksOverweight;
  size_t uTierL1;
  size_t uTierL2;
  size_t uTierL3;
  size_t uTierL3Script;
  size_t uTierL3Live;
  size_t uTierUnspec;
  size_t uDoublesNone;
  size_t uDoublesNonNone;
  size_t uDoublesUnspec;
  size_t uRevTotal;
  size_t uRevPassed;
  size_t uRevRejected;
  size_t uRevTolerated;
  size_t uOpenProbs;
  size_t uGapsOpen;
  size_t uGapsTotal;
  size_t uTolScoped;
  size_t uTolFlow;
  size_t uModelPairs;
  size_t uWeakAlerts;
} dao__brief_counts_st;

static bool_t dao__brief_ep_match(dm_in const char *pcVal, dm_in const char *pcEp)
{
  if ((NULL == pcEp) || ('\0' == pcEp[0]) || (0 == strcmp(pcEp, "*")))
  {
    return DM_TRUE;
  }
  return ((NULL != pcVal) && (0 == strcmp(pcVal, pcEp))) ? DM_TRUE : DM_FALSE;
}

static void dao__brief_tally_tasks_and_reviews(dm_in const dao_state_st *pstSt,
                                               dm_in const char *pcEp,
                                               dm_io dao__brief_counts_st *pstCnt)
{
  size_t uIdx = 0u;

  pstCnt->uLedgerEvents = pstSt->uEvents;
  pstCnt->i64LedgerLastTs = (DM_TRUE == pstSt->bHasLastTs) ? pstSt->i64LastTs : 0LL;
  for (uIdx = 0u; uIdx < pstSt->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstSt->pstTasks[uIdx];
    if (DM_FALSE == dao__brief_ep_match(pstT->pcEpisode, pcEp))
    {
      continue;
    }
    pstCnt->uTasksTotal++;
    if (DM_TRUE == dao_state_task_is_open(pstT))
    {
      pstCnt->uTasksOpen++;
    }
    if (DM_TRUE == pstT->bHasFinish)
    {
      pstCnt->uTasksFinished++;
    }
    if (NULL != pstT->pcAbandoned)
    {
      pstCnt->uTasksAbandoned++;
    }
    if (pstT->stUsage.u32CompactCount >= 1u)
    {
      pstCnt->uTasksOverweight++;
    }
    if ((DM_TRUE == pstT->bHasFinish) && (NULL == pstT->pcAbandoned))
    {
      const char *pcTier = pstT->stFinish.pcTier;
      const char *pcDbl = pstT->stFinish.pcDoubles;
      if ((NULL == pcTier) || ('\0' == pcTier[0]))
      {
        pstCnt->uTierUnspec++;
      }
      else if (0 == dao_strcasecmp(pcTier, "L1"))
      {
        pstCnt->uTierL1++;
      }
      else if (0 == dao_strcasecmp(pcTier, "L2"))
      {
        pstCnt->uTierL2++;
      }
      else if (0 == dao_strcasecmp(pcTier, "L3-live"))
      {
        pstCnt->uTierL3Live++;
      }
      else if (0 == dao_strcasecmp(pcTier, "L3-script"))
      {
        pstCnt->uTierL3Script++;
      }
      else if (0 == dao_strcasecmp(pcTier, "L3"))
      {
        pstCnt->uTierL3++;
      }
      else
      {
        pstCnt->uTierUnspec++;
      }
      if ((NULL == pcDbl) || ('\0' == pcDbl[0]))
      {
        pstCnt->uDoublesUnspec++;
      }
      else if (0 == dao_strcasecmp(pcDbl, "none"))
      {
        pstCnt->uDoublesNone++;
      }
      else
      {
        pstCnt->uDoublesNonNone++;
      }
    }
  }
  for (uIdx = 0u; uIdx < pstSt->uReviewsLen; uIdx++)
  {
    const dao_review_st *pstR = &pstSt->pstReviews[uIdx];
    const dao_task_st *pstT =
        (NULL != pstR->pcTask) ? dao_state_find_task(pstSt, pstR->pcTask) : NULL;
    const char *pcRevEp = (NULL != pstT) ? pstT->pcEpisode : pstR->pcEpisode;
    if (DM_FALSE == dao__brief_ep_match(pcRevEp, pcEp))
    {
      continue;
    }
    pstCnt->uRevTotal++;
    if (DM_TRUE == pstR->bPass)
    {
      pstCnt->uRevPassed++;
    }
    else
    {
      pstCnt->uRevRejected++;
    }
    if (DM_TRUE == pstR->bTolerated)
    {
      pstCnt->uRevTolerated++;
    }
  }
  for (uIdx = 0u; uIdx < pstSt->uGapsLen; uIdx++)
  {
    pstCnt->uGapsTotal++;
    if (NULL == pstSt->pstGaps[uIdx].pcResolved)
    {
      pstCnt->uGapsOpen++;
    }
  }
  return;
}

typedef struct dao__brief_weak_out
{
  dao__brief_counts_st *pstCnt;
  dao_sb_st *pstWeakMd;
  dao_sb_st *pstWeakCanon;
  dao_json_st **ppstWeakArr;
} dao__brief_weak_out_st;

static dao_err_code_et dao__brief_extract_weak_items(dm_io dao_call_ctx_st *pstC,
                                                     dm_io dao__brief_weak_out_st *pstOut,
                                                     dm_out dao_error_st *pstErr)
{
  dao_json_st *pstMs = NULL;
  dao_json_st *pstWeak = NULL;
  const dao_json_st *pstPairs = NULL;
  const dao_json_st *pstAlerts = NULL;
  const dao_json_st *pstItems = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  *pstOut->ppstWeakArr = NULL;
  eRc = dao_model_stats_build_json(pstC, NULL, NULL, &pstMs, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstWeak = dao_json_new_arr();
  if (NULL == pstWeak)
  {
    dao_json_free(pstMs);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory allocating weak_items");
  }
  pstPairs = dao_json_obj_get(pstMs, "total_pairs");
  pstAlerts = dao_json_obj_get(pstMs, "weak_alerts");
  pstItems = dao_json_obj_get(pstMs, "items");
  if ((NULL == pstPairs) || (DAO_JSON_INT != pstPairs->eType) || (pstPairs->u.i64Val < 0) ||
      (NULL == pstAlerts) || (DAO_JSON_INT != pstAlerts->eType) || (pstAlerts->u.i64Val < 0) ||
      (NULL == pstItems) || (DAO_JSON_ARR != pstItems->eType))
  {
    dao_json_free(pstWeak);
    dao_json_free(pstMs);
    return dao_err_set(pstErr, DAO_ERR_IO, "incomplete model_stats payload for delivery_brief");
  }
  pstOut->pstCnt->uModelPairs = (size_t)pstPairs->u.i64Val;
  pstOut->pstCnt->uWeakAlerts = (size_t)pstAlerts->u.i64Val;
  for (uIdx = 0u; uIdx < pstItems->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstIt = pstItems->u.stArr.ppstItems[uIdx];
    const dao_json_st *pstFlag = dao_json_obj_get(pstIt, "flag");
    const dao_json_st *pstMod = dao_json_obj_get(pstIt, "model");
    const dao_json_st *pstRole = dao_json_obj_get(pstIt, "role");
    const dao_json_st *pstSc = dao_json_obj_get(pstIt, "score");
    const dao_json_st *pstGp = dao_json_obj_get(pstIt, "green_pass_rate");
    const dao_json_st *pstMm = dao_json_obj_get(pstIt, "mismatch_rate");
    dao_json_st *pstRow = NULL;
    const char *pcMod = NULL;
    const char *pcRole = NULL;
    double dSc = 0.0;
    double dGp = 0.0;
    double dMm = 0.0;

    if ((NULL == pstFlag) || (DAO_JSON_STR != pstFlag->eType) ||
        ('\0' == pstFlag->u.pcStr[0]))
    {
      continue;
    }
    if ((NULL == pstMod) || (DAO_JSON_STR != pstMod->eType) || (NULL == pstRole) ||
        (DAO_JSON_STR != pstRole->eType) || (NULL == pstSc) || (DAO_JSON_NUM != pstSc->eType) ||
        (NULL == pstGp) || (DAO_JSON_NUM != pstGp->eType) || (NULL == pstMm) ||
        (DAO_JSON_NUM != pstMm->eType))
    {
      eRc = DAO_ERR_IO;
      break;
    }
    pcMod = pstMod->u.pcStr;
    pcRole = pstRole->u.pcStr;
    dSc = pstSc->u.dVal;
    dGp = pstGp->u.dVal;
    dMm = pstMm->u.dVal;
    pstRow = dao_json_new_obj();
    if (NULL == pstRow)
    {
      eRc = DAO_ERR_IO;
      break;
    }
    if ((DAO_ERR_OK != dao_brief_set_str(pstRow, "model", pcMod)) ||
        (DAO_ERR_OK != dao_brief_set_str(pstRow, "role", pcRole)) ||
        (DAO_ERR_OK != dao_brief_set_num(pstRow, "score", dSc)) ||
        (DAO_ERR_OK != dao_brief_set_num(pstRow, "green_pass_rate", dGp)) ||
        (DAO_ERR_OK != dao_brief_set_num(pstRow, "mismatch_rate", dMm)) ||
        (DAO_ERR_OK != dao_brief_set_str(pstRow, "flag", pstFlag->u.pcStr)))
    {
      dao_json_free(pstRow);
      eRc = DAO_ERR_IO;
      break;
    }
    eRc = dao_brief_attach_arr(pstWeak, pstRow);
    if (DAO_ERR_OK != eRc)
    {
      break;
    }
    if (pstOut->pstWeakMd->uLen > 0u)
    {
      eRc = dao_sb_append(pstOut->pstWeakMd, "; ");
      if (DAO_ERR_OK != eRc)
      {
        break;
      }
    }
    eRc = dao_sb_appendf(pstOut->pstWeakMd, "%s/%s=%.1f(gp=%.2f,mm=%.2f)", pcMod, pcRole, dSc,
                         dGp, dMm);
    if (DAO_ERR_OK != eRc)
    {
      break;
    }
    eRc = dao_sb_appendf(pstOut->pstWeakCanon, "|wi=%s:%s:%.6f:%.6f:%.6f:%s", pcMod, pcRole, dSc,
                         dGp, dMm, pstFlag->u.pcStr);
    if (DAO_ERR_OK != eRc)
    {
      break;
    }
  }
  dao_json_free(pstMs);
  if (DAO_ERR_OK != eRc)
  {
    dao_json_free(pstWeak);
    return dao_err_set(pstErr, eRc, "failed extracting weak_items for delivery_brief");
  }
  *pstOut->ppstWeakArr = pstWeak;
  return DAO_ERR_OK;
}

static dao_err_code_et dao__report_delivery_brief(dm_io dao_call_ctx_st *pstC,
                                                  dm_in const char *pcEp,
                                                  dm_out dao_json_st **ppstOut,
                                                  dm_out dao_error_st *pstErr)
{
  dao__brief_counts_st stCnt;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstTasks = NULL;
  dao_json_st *pstTiers = NULL;
  dao_json_st *pstDbls = NULL;
  dao_json_st *pstRevs = NULL;
  dao_json_st *pstGaps = NULL;
  dao_json_st *pstMsObj = NULL;
  dao_json_st *pstAlerts = NULL;
  dao_json_st *pstTolDebts = NULL;
  dao_json_st *pstTolFlow = NULL;
  dao_json_st *pstWeakItems = NULL;
  const char *pcFlow = (NULL != pstC->pcFlow) ? pstC->pcFlow : "";
  const char *pcEpNorm =
      ((NULL != pcEp) && ('\0' != pcEp[0]) && (0 != strcmp(pcEp, "*"))) ? pcEp : NULL;
  const char *pcEpLabel = (NULL != pcEpNorm) ? pcEpNorm : "*";
  dao_sb_st stWeakMd;
  dao_sb_st stWeakCanon;
  dao_sb_st stCanon;
  dao_sb_st stMd;
  char acTime[32];
  char acFullHex[DM_SHA256_HEX_SIZE];
  char acDigest[17];
  uint8 auDig[DM_SHA256_DIGEST_SIZE];
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  *ppstOut = NULL;
  memset(&stCnt, 0, sizeof(stCnt));
  dao_sb_init(&stWeakMd);
  dao_sb_init(&stWeakCanon);
  dao_sb_init(&stCanon);
  dao_sb_init(&stMd);

  pstOut = dao_json_new_obj();
  pstTasks = dao_json_new_obj();
  pstTiers = dao_json_new_obj();
  pstDbls = dao_json_new_obj();
  pstRevs = dao_json_new_obj();
  pstGaps = dao_json_new_obj();
  pstMsObj = dao_json_new_obj();
  pstAlerts = dao_json_new_arr();
  if ((NULL == pstOut) || (NULL == pstTasks) || (NULL == pstTiers) || (NULL == pstDbls) ||
      (NULL == pstRevs) || (NULL == pstGaps) || (NULL == pstMsObj) || (NULL == pstAlerts))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_IO, "out of memory constructing delivery_brief");
    goto cleanup;
  }

  dao__brief_tally_tasks_and_reviews(pstC->pstState, pcEpNorm, &stCnt);
  {
    dao_problem_list_st stProbs;
    dao_prob_compute(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stProbs);
    for (uIdx = 0u; uIdx < stProbs.uLen; uIdx++)
    {
      if ((NULL != stProbs.pstItems[uIdx].pcStatus) &&
          (0 != strcmp(stProbs.pstItems[uIdx].pcStatus, "\xe5\xb7\xb2\xe8\xa7\xa3\xe5\x86\xb3")))
      {
        stCnt.uOpenProbs++;
      }
    }
    dao_prob_list_free(&stProbs);
  }
  pstTolDebts = dao_rework_collect_tolerated_debts_json(pstC->pstState, pcEpNorm, NULL);
  if (NULL == pstTolDebts)
  {
    eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed collecting tolerated_debts");
    goto cleanup;
  }
  stCnt.uTolScoped = pstTolDebts->u.stArr.uLen;
  if (NULL != pcEpNorm)
  {
    pstTolFlow = dao_rework_collect_tolerated_debts_json(pstC->pstState, NULL, NULL);
    if (NULL == pstTolFlow)
    {
      eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed collecting flow tolerated_debts");
      goto cleanup;
    }
    stCnt.uTolFlow = pstTolFlow->u.stArr.uLen;
    dao_json_free(pstTolFlow);
    pstTolFlow = NULL;
  }
  else
  {
    stCnt.uTolFlow = stCnt.uTolScoped;
  }

  {
    dao__brief_weak_out_st stWOut;
    stWOut.pstCnt = &stCnt;
    stWOut.pstWeakMd = &stWeakMd;
    stWOut.pstWeakCanon = &stWeakCanon;
    stWOut.ppstWeakArr = &pstWeakItems;
    eRc = dao__brief_extract_weak_items(pstC, &stWOut, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      goto cleanup;
    }
  }

  eRc = dao_sb_appendf(
      &stCanon,
      "dao-delivery-brief-v1|flow=%s|ep=%s|rev=%zu@%lld|tasks=%zu,%zu,%zu,%zu,%zu|"
      "tiers=%zu,%zu,%zu,%zu,%zu,%zu|doubles=%zu,%zu,%zu|reviews=%zu,%zu,%zu,%zu|"
      "tol=%zu/%zu|probs=%zu|gaps=%zu/%zu|weak=%zu/%zu",
      pcFlow, pcEpLabel, stCnt.uLedgerEvents, (long long)stCnt.i64LedgerLastTs, stCnt.uTasksTotal,
      stCnt.uTasksOpen, stCnt.uTasksFinished, stCnt.uTasksAbandoned, stCnt.uTasksOverweight,
      stCnt.uTierL1, stCnt.uTierL2, stCnt.uTierL3, stCnt.uTierL3Script, stCnt.uTierL3Live,
      stCnt.uTierUnspec, stCnt.uDoublesNone, stCnt.uDoublesNonNone, stCnt.uDoublesUnspec,
      stCnt.uRevTotal, stCnt.uRevPassed, stCnt.uRevRejected, stCnt.uRevTolerated, stCnt.uTolScoped,
      stCnt.uTolFlow, stCnt.uOpenProbs, stCnt.uGapsOpen, stCnt.uGapsTotal, stCnt.uWeakAlerts,
      stCnt.uModelPairs);
  if (DAO_ERR_OK != eRc)
  {
    (void)dao_err_set(pstErr, eRc, "failed formatting canonical delivery_brief");
    goto cleanup;
  }
  if (DAO_JSON_ARR == pstTolDebts->eType)
  {
    for (uIdx = 0u; uIdx < pstTolDebts->u.stArr.uLen; uIdx++)
    {
      const dao_json_st *pstTd = pstTolDebts->u.stArr.ppstItems[uIdx];
      const dao_json_st *pstTk = dao_json_obj_get(pstTd, "task");
      const dao_json_st *pstRef = dao_json_obj_get(pstTd, "tolerance_ref");
      eRc = dao_sb_appendf(&stCanon, "|td=%s:%s",
                           ((NULL != pstTk) && (DAO_JSON_STR == pstTk->eType)) ? pstTk->u.pcStr
                                                                                : "",
                           ((NULL != pstRef) && (DAO_JSON_STR == pstRef->eType)) ? pstRef->u.pcStr
                                                                                  : "");
      if (DAO_ERR_OK != eRc)
      {
        (void)dao_err_set(pstErr, eRc, "failed appending tolerated_debt to canonical brief");
        goto cleanup;
      }
    }
  }
  if (stWeakCanon.uLen > 0u)
  {
    eRc = dao_sb_append_n(&stCanon, stWeakCanon.pcData, stWeakCanon.uLen);
    if (DAO_ERR_OK != eRc)
    {
      (void)dao_err_set(pstErr, eRc, "failed appending weak_items to canonical brief");
      goto cleanup;
    }
  }
  if ((DM_OK != dm_sha256_buf((NULL != stCanon.pcData) ? stCanon.pcData : "", stCanon.uLen, auDig)) ||
      (DM_OK != dm_sha256_to_hex(auDig, acFullHex, sizeof(acFullHex))))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed hashing delivery_brief digest");
    goto cleanup;
  }
  memcpy(acDigest, acFullHex, 16u);
  acDigest[16] = '\0';

  if (((stCnt.uTasksOpen > 0u) &&
       (DAO_ERR_OK != dao_brief_attach_arr(pstAlerts, dao_json_new_str("OPEN_TASKS_REMAINING")))) ||
      ((stCnt.uDoublesNonNone > 0u) &&
       (DAO_ERR_OK !=
        dao_brief_attach_arr(pstAlerts, dao_json_new_str("DOUBLES_NON_NONE_PRESENT")))) ||
      (((stCnt.uTolScoped > 0u) || (stCnt.uTolFlow > 0u)) &&
       (DAO_ERR_OK !=
        dao_brief_attach_arr(pstAlerts, dao_json_new_str("TOLERATED_DEBTS_PRESENT")))) ||
      ((stCnt.uRevRejected > 0u) &&
       (DAO_ERR_OK !=
        dao_brief_attach_arr(pstAlerts, dao_json_new_str("REJECTED_REVIEWS_PRESENT")))) ||
      ((stCnt.uWeakAlerts > 0u) &&
       (DAO_ERR_OK !=
        dao_brief_attach_arr(pstAlerts, dao_json_new_str("MODEL_WEAK_ALERTS_PRESENT")))) ||
      ((stCnt.uGapsOpen > 0u) &&
       (DAO_ERR_OK != dao_brief_attach_arr(pstAlerts, dao_json_new_str("OPEN_GAPS_PRESENT")))) ||
      ((stCnt.uOpenProbs > 0u) &&
       (DAO_ERR_OK != dao_brief_attach_arr(pstAlerts, dao_json_new_str("OPEN_PROBLEMS_PRESENT")))))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed appending delivery_brief alerts");
    goto cleanup;
  }

  dao_plat_format_local_time(dao_cctx_now(pstC), acTime, sizeof(acTime));
  eRc = dao_sb_appendf(
      &stMd,
      "[dao-delivery-brief flow=%s ep=%s rev=%zu@%lld digest=%s at=%s]\n"
      "tasks: total=%zu open=%zu finished=%zu abandoned=%zu overweight=%zu\n"
      "tiers: L1=%zu L2=%zu L3=%zu L3-script=%zu L3-live=%zu unspec=%zu | "
      "doubles: none=%zu non_none=%zu unspec=%zu\n"
      "reviews: total=%zu passed=%zu rejected=%zu tolerated=%zu | "
      "tolerated_debts: %zu(flow=%zu) | open_problems: %zu | gaps: open=%zu/total=%zu\n"
      "model_weak_alerts: %zu (pairs=%zu)%s%s%s",
      pcFlow, pcEpLabel, stCnt.uLedgerEvents, (long long)stCnt.i64LedgerLastTs, acDigest, acTime,
      stCnt.uTasksTotal, stCnt.uTasksOpen, stCnt.uTasksFinished, stCnt.uTasksAbandoned,
      stCnt.uTasksOverweight, stCnt.uTierL1, stCnt.uTierL2, stCnt.uTierL3, stCnt.uTierL3Script,
      stCnt.uTierL3Live, stCnt.uTierUnspec, stCnt.uDoublesNone, stCnt.uDoublesNonNone,
      stCnt.uDoublesUnspec, stCnt.uRevTotal, stCnt.uRevPassed, stCnt.uRevRejected,
      stCnt.uRevTolerated, stCnt.uTolScoped, stCnt.uTolFlow, stCnt.uOpenProbs, stCnt.uGapsOpen,
      stCnt.uGapsTotal, stCnt.uWeakAlerts, stCnt.uModelPairs, (stWeakMd.uLen > 0u) ? " [" : "",
      (stWeakMd.uLen > 0u) ? stWeakMd.pcData : "", (stWeakMd.uLen > 0u) ? "]" : "");
  if (DAO_ERR_OK != eRc)
  {
    (void)dao_err_set(pstErr, eRc, "failed formatting delivery_brief markdown");
    goto cleanup;
  }

  dao_upfront_attach_collision_alerts(pstC, pstAlerts, pstOut);
  {
    const dao_json_st *pstGc = dao_json_obj_get(pstOut, "gate_collisions");
    const dao_json_st *pstTr = (NULL != pstGc) ? dao_json_obj_get(pstGc, "triggered") : NULL;
    const dao_json_st *pstHs = (NULL != pstGc) ? dao_json_obj_get(pstGc, "hotspots") : NULL;
    if ((NULL != pstTr) && (DAO_JSON_BOOL == pstTr->eType) && (DM_TRUE == pstTr->u.bVal) &&
        (NULL != pstHs) && (DAO_JSON_ARR == pstHs->eType) && (pstHs->u.stArr.uLen > 0u))
    {
      const dao_json_st *pstTop = pstHs->u.stArr.ppstItems[0];
      const char *pcTc = dao_st_jstr(pstTop, "code");
      const dao_json_st *pstTn = dao_json_obj_get(pstTop, "count");
      (void)dao_sb_appendf(
          &stMd,
          "\nUPSTREAM_CONVERGENCE_ALERT: top=%s(%lld) — judge gate soundness first; "
          "if sound fix upstream prompt/dispatch/selfcheck (NEVER loosen gate)",
          (NULL != pcTc) ? pcTc : "OTHER",
          (long long)((NULL != pstTn) ? pstTn->u.i64Val : 0));
    }
  }

  if ((DAO_ERR_OK != dao_brief_set_int(pstTasks, "total", (int64)stCnt.uTasksTotal)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstTasks, "open", (int64)stCnt.uTasksOpen)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstTasks, "finished", (int64)stCnt.uTasksFinished)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstTasks, "abandoned", (int64)stCnt.uTasksAbandoned)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstTasks, "overweight", (int64)stCnt.uTasksOverweight)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstTiers, "L1", (int64)stCnt.uTierL1)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstTiers, "L2", (int64)stCnt.uTierL2)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstTiers, "L3", (int64)stCnt.uTierL3)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstTiers, "L3-script", (int64)stCnt.uTierL3Script)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstTiers, "L3-live", (int64)stCnt.uTierL3Live)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstTiers, "unspecified", (int64)stCnt.uTierUnspec)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstDbls, "none", (int64)stCnt.uDoublesNone)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstDbls, "non_none", (int64)stCnt.uDoublesNonNone)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstDbls, "unspecified", (int64)stCnt.uDoublesUnspec)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstRevs, "total", (int64)stCnt.uRevTotal)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstRevs, "passed", (int64)stCnt.uRevPassed)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstRevs, "rejected", (int64)stCnt.uRevRejected)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstRevs, "tolerated", (int64)stCnt.uRevTolerated)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstGaps, "open", (int64)stCnt.uGapsOpen)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstGaps, "total", (int64)stCnt.uGapsTotal)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstMsObj, "total_pairs", (int64)stCnt.uModelPairs)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstMsObj, "weak_alerts", (int64)stCnt.uWeakAlerts)))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed populating delivery_brief sub-objects");
    goto cleanup;
  }
  eRc = dao_brief_attach_obj(pstMsObj, "weak_items", pstWeakItems);
  pstWeakItems = NULL;
  if (DAO_ERR_OK != eRc)
  {
    (void)dao_err_set(pstErr, eRc, "failed attaching weak_items");
    goto cleanup;
  }

  if ((DAO_ERR_OK !=
       dao_brief_set_str(pstOut, "title",
                         "\xe4\xba\xa4\xe4\xbb\x98\xe4\xbd\x93\xe5\xbe\x81\xe7\xae\x80\xe6\x8a\xa5")) ||
      (DAO_ERR_OK != dao_brief_set_str(pstOut, "kind", "delivery_brief")) ||
      (DAO_ERR_OK != dao_brief_set_str(pstOut, "flow", pcFlow)) ||
      (DAO_ERR_OK != dao_brief_set_str(pstOut, "episode", pcEpLabel)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstOut, "ledger_events", (int64)stCnt.uLedgerEvents)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstOut, "ledger_last_ts", stCnt.i64LedgerLastTs)) ||
      (DAO_ERR_OK != dao_brief_set_str(pstOut, "generated_at", acTime)) ||
      (DAO_ERR_OK != dao_brief_set_str(pstOut, "brief_digest", acDigest)) ||
      (DAO_ERR_OK !=
       dao_brief_set_str(pstOut, "scope_note",
                         "tasks/reviews/tolerated_debts scoped to episode (or all); "
                         "flow_tolerated_debts/weak_alerts/gaps/open_problems always flow-wide")) ||
      (DAO_ERR_OK != dao_brief_set_int(pstOut, "tolerated_debts_count", (int64)stCnt.uTolScoped)) ||
      (DAO_ERR_OK !=
       dao_brief_set_int(pstOut, "flow_tolerated_debts_count", (int64)stCnt.uTolFlow)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstOut, "open_problems_count", (int64)stCnt.uOpenProbs)) ||
      (DAO_ERR_OK !=
       dao_brief_set_str(pstOut, "markdown", (NULL != stMd.pcData) ? stMd.pcData : "")))
  {
    eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed populating delivery_brief root fields");
    goto cleanup;
  }

  eRc = dao_brief_attach_obj(pstOut, "tasks", pstTasks);
  pstTasks = NULL;
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_brief_attach_obj(pstOut, "tiers", pstTiers);
    pstTiers = NULL;
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_brief_attach_obj(pstOut, "doubles", pstDbls);
    pstDbls = NULL;
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_brief_attach_obj(pstOut, "reviews", pstRevs);
    pstRevs = NULL;
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_brief_attach_obj(pstOut, "tolerated_debts", pstTolDebts);
    pstTolDebts = NULL;
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_brief_attach_obj(pstOut, "gaps", pstGaps);
    pstGaps = NULL;
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_brief_attach_obj(pstOut, "model_stats", pstMsObj);
    pstMsObj = NULL;
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_brief_attach_obj(pstOut, "alerts", pstAlerts);
    pstAlerts = NULL;
  }
  if (DAO_ERR_OK != eRc)
  {
    (void)dao_err_set(pstErr, eRc, "failed attaching delivery_brief child nodes");
    goto cleanup;
  }

  *ppstOut = pstOut;
  pstOut = NULL;

cleanup:
  dao_json_free(pstWeakItems);
  dao_json_free(pstTolFlow);
  dao_json_free(pstTolDebts);
  dao_json_free(pstAlerts);
  dao_json_free(pstMsObj);
  dao_json_free(pstGaps);
  dao_json_free(pstRevs);
  dao_json_free(pstDbls);
  dao_json_free(pstTiers);
  dao_json_free(pstTasks);
  dao_json_free(pstOut);
  dao_sb_free(&stMd);
  dao_sb_free(&stCanon);
  dao_sb_free(&stWeakCanon);
  dao_sb_free(&stWeakMd);
  return eRc;
}

static bool_t dao__health_flow_owns_card(dm_in const dao_card_st *pstCard,
                                         dm_in const char *pcFlow)
{
  if ((NULL == pstCard) || (DAO_LIFE_RETIRED == pstCard->u32Lifecycle))
  {
    return DM_FALSE;
  }
  if ((NULL != pcFlow) && ('\0' != pcFlow[0]))
  {
    uint8 u8ExpectedDom = (0 == strcmp(pcFlow, "ti")) ? DAO_DOMAIN_TI : DAO_DOMAIN_YONG;
    if (pstCard->u8Domain != u8ExpectedDom)
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static void dao__health_eval_core(dm_in const dao_lib_st *pstLib,
                                  dm_in const dao_state_st *pstState,
                                  dm_in const dao_config_st *pstCfg,
                                  dm_in const dao_scores_st *pstScores, dm_in const char *pcFlow,
                                  dm_out dao_card_health_summary_st *pstSummary,
                                  dm_out dao_json_st **ppstFullObj)
{
  dao_json_st *pstWeakArr = (NULL != ppstFullObj) ? dao_json_new_arr() : NULL;
  dao_json_st *pstNaArr = (NULL != ppstFullObj) ? dao_json_new_arr() : NULL;
  dao_json_st *pstUnusedArr = (NULL != ppstFullObj) ? dao_json_new_arr() : NULL;
  dao_json_st *pstTrialArr = (NULL != ppstFullObj) ? dao_json_new_arr() : NULL;
  dao_sv_st stStaleSamples;
  const char *pcFlowLabel = ((NULL != pcFlow) && ('\0' != pcFlow[0])) ? pcFlow : "default";
  size_t uIdx = 0u;

  memset(pstSummary, 0, sizeof(*pstSummary));
  dao_sv_init(&stStaleSamples);

  /* Bucket 1 (weak_or_declining), Bucket 3 (unused_active), Bucket 4 (trial_ready) */
  for (uIdx = 0u; (NULL != pstScores) && (uIdx < pstScores->uLen); uIdx++)
  {
    const dao_card_score_st *pstS = &pstScores->pstItems[uIdx];
    const dao_card_st *pstCard = (NULL != pstLib) ? dao_lib_get(pstLib, pstS->pcId) : NULL;
    bool_t bOwned = dao__health_flow_owns_card(pstCard, pcFlow);

    if ((DM_TRUE == bOwned) &&
        ((DAO_GRADE_WEAK == pstS->eState) || (DAO_GRADE_DOUBT == pstS->eState)))
    {
      pstSummary->uWeakOrDeclining++;
      if (NULL != pstWeakArr)
      {
        dao_json_st *pstRow = dao_json_new_obj();
        dao_jset_str(pstRow, "card", pstS->pcId);
        dao_jset_str(pstRow, "layer", dao_layer_zh(pstS->eLayer));
        dao_jset_str(pstRow, "state", dao_card_grade_zh(pstS->eState));
        dao_jset_num(pstRow, "score", pstS->dScore);
        dao_jset_int(pstRow, "uses", (int64)pstS->u32Uses);
        if (DAO_ERR_OK != dao_json_arr_push(pstWeakArr, pstRow))
        {
          dao_json_free(pstRow);
        }
      }
    }

    if (DM_TRUE == pstS->bLongUnused)
    {
      pstSummary->uUnusedActive++;
      if (NULL != pstUnusedArr)
      {
        dao_json_st *pstRow = dao_json_new_obj();
        char acLast[32];
        acLast[0] = '\0';
        if (DM_TRUE == pstS->bHasLastUsed)
        {
          dao_plat_format_local_time(pstS->i64LastUsed, acLast, sizeof(acLast));
        }
        dao_jset_str(pstRow, "card", pstS->pcId);
        dao_jset_str(pstRow, "layer", dao_layer_zh(pstS->eLayer));
        dao_jset_int(pstRow, "uses", (int64)pstS->u32Uses);
        dao_jset_str(pstRow, "last_used", ('\0' != acLast[0]) ? acLast : "never");
        if (DAO_ERR_OK != dao_json_arr_push(pstUnusedArr, pstRow))
        {
          dao_json_free(pstRow);
        }
      }
    }

    /* R-3: trial_ready 严格过滤非退役且流归属域匹配，防止 yong/<flow> 重复计数 ti/ 卡 */
    if ((DM_TRUE == bOwned) && (NULL != pstCfg))
    {
      double dMinU =
          ((int)pstS->eLayer < 5) ? pstCfg->stScore.adMinUses[(int)pstS->eLayer] : 3.0;
      if ((DAO_GRADE_TRIAL == pstS->eState) && (pstS->u32Uses > 0u) &&
          ((double)pstS->u32Uses >= dMinU))
      {
        pstSummary->uTrialReady++;
        if (NULL != pstTrialArr)
        {
          dao_json_st *pstRow = dao_json_new_obj();
          dao_jset_str(pstRow, "card", pstS->pcId);
          dao_jset_str(pstRow, "layer", dao_layer_zh(pstS->eLayer));
          dao_jset_int(pstRow, "uses", (int64)pstS->u32Uses);
          dao_jset_num(pstRow, "min_uses", dMinU);
          if (DAO_ERR_OK != dao_json_arr_push(pstTrialArr, pstRow))
          {
            dao_json_free(pstRow);
          }
        }
      }
    }
  }

  /* Bucket 2 (high_na_clauses): 复用 na_window / na_min_uses 统计非退役流内超半数 N/A 条款 */
  if ((NULL != pstLib) && (NULL != pstState) && (NULL != pstCfg))
  {
    size_t uNaWin = (pstCfg->stEvolve.uNaWindow > 0u) ? pstCfg->stEvolve.uNaWindow : 5u;
    size_t uNaMin = (pstCfg->stEvolve.uNaMinUses > 0u) ? pstCfg->stEvolve.uNaMinUses : 2u;
    for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
    {
      const dao_card_st *pstCard = &pstLib->pstCards[uIdx];
      size_t auNaCnt[32];
      size_t uNaUses = 0u;
      size_t uT = 0u;
      size_t uItem = 0u;
      if (DM_FALSE == dao__health_flow_owns_card(pstCard, pcFlow))
      {
        continue;
      }
      memset(auNaCnt, 0, sizeof(auNaCnt));
      for (uT = pstState->uTasksLen; (uT > 0u) && (uNaUses < uNaWin); uT--)
      {
        const dao_task_st *pstTk = &pstState->pstTasks[uT - 1u];
        dao_sv_st stCh;
        bool_t bUsed = DM_FALSE;
        size_t uM = 0u;
        if (DM_FALSE == pstTk->bHasBackfill)
        {
          continue;
        }
        dao_sv_init(&stCh);
        (void)dao_state_task_chosen_cards(pstTk, &stCh);
        bUsed = dao_sv_contains(&stCh, pstCard->pcId);
        dao_sv_free(&stCh);
        if (DM_FALSE == bUsed)
        {
          continue;
        }
        uNaUses++;
        for (uM = 0u; uM < pstTk->stBackfill.uNotAppLen; uM++)
        {
          size_t uIt = 0u;
          if (0 != strcmp(pstTk->stBackfill.pstNotApp[uM].pcCardId, pstCard->pcId))
          {
            continue;
          }
          for (uIt = 0u; uIt < pstTk->stBackfill.pstNotApp[uM].uLen; uIt++)
          {
            size_t uNo = pstTk->stBackfill.pstNotApp[uM].puItems[uIt];
            if ((uNo >= 1u) && (uNo < 32u))
            {
              auNaCnt[uNo]++;
            }
          }
        }
      }
      if (uNaUses < uNaMin)
      {
        continue;
      }
      for (uItem = 1u; uItem < 32u; uItem++)
      {
        if ((auNaCnt[uItem] * 2u) > uNaUses)
        {
          pstSummary->uHighNaClauses++;
          if (NULL != pstNaArr)
          {
            dao_json_st *pstRow = dao_json_new_obj();
            dao_jset_str(pstRow, "card", pstCard->pcId);
            dao_jset_int(pstRow, "clause", (int64)uItem);
            dao_jset_int(pstRow, "na_count", (int64)auNaCnt[uItem]);
            dao_jset_int(pstRow, "uses", (int64)uNaUses);
            if (DAO_ERR_OK != dao_json_arr_push(pstNaArr, pstRow))
            {
              dao_json_free(pstRow);
            }
          }
        }
      }
    }
  }

  /* Bucket 5 (stale_judgments): 未决 unmatched_attr 归因积压 */
  for (uIdx = 0u; (NULL != pstState) && (uIdx < pstState->uJudgsLen); uIdx++)
  {
    const dao_judgment_st *pstJ = &pstState->pstJudgs[uIdx];
    if ((pstJ->uResLen > 0u) || (DM_TRUE == dao_review_judg_moot(pstState, pstJ)))
    {
      continue;
    }
    if ((NULL == pstJ->pcKind) || (0 != strcmp(pstJ->pcKind, "\xe5\xbd\x92\xe5\x9b\xa0")))
    {
      continue;
    }
    if ((NULL == pstJ->pcNote) ||
        (NULL == strstr(pstJ->pcNote, "matched no chain sentence above attr_match")))
    {
      continue;
    }
    pstSummary->uStaleJudgments++;
    if (stStaleSamples.uLen < 5u)
    {
      (void)dao_sv_push(&stStaleSamples, pstJ->pcId);
    }
  }

  pstSummary->uActionableTotal = pstSummary->uWeakOrDeclining + pstSummary->uHighNaClauses +
                                 pstSummary->uUnusedActive + pstSummary->uTrialReady +
                                 pstSummary->uStaleJudgments;
  pstSummary->bEarlyExit = (pstSummary->uActionableTotal < 3u) ? DM_TRUE : DM_FALSE;
  (void)snprintf(pstSummary->acVerdict, sizeof(pstSummary->acVerdict), "%s",
                 (DM_TRUE == pstSummary->bEarlyExit) ? "CLEAN_SKIP" : "ACTION_NEEDED");
  if (DM_TRUE == pstSummary->bEarlyExit)
  {
    (void)snprintf(pstSummary->acOneLiner, sizeof(pstSummary->acOneLiner),
                   "CLEAN_SKIP (actionable=%zu < 3)", pstSummary->uActionableTotal);
  }
  else
  {
    (void)snprintf(pstSummary->acOneLiner, sizeof(pstSummary->acOneLiner),
                   "ACTION_NEEDED (total=%zu: weak=%zu, na=%zu, unused=%zu, trial=%zu, judg=%zu)",
                   pstSummary->uActionableTotal, pstSummary->uWeakOrDeclining,
                   pstSummary->uHighNaClauses, pstSummary->uUnusedActive, pstSummary->uTrialReady,
                   pstSummary->uStaleJudgments);
  }

  if (NULL != ppstFullObj)
  {
    dao_json_st *pstOut = dao_json_new_obj();
    dao_json_st *pstCounts = dao_json_new_obj();
    dao_json_st *pstStaleObj = dao_json_new_obj();
    dao_sb_st stHint;
    dao_sb_st stMd;

    dao_sb_init(&stHint);
    dao_sb_init(&stMd);
    (void)dao_sb_appendf(&stHint,
                         "dao --flow %s --role \xe6\x80\xbb\xe7\x9b\x91 judge "
                         "batch_filter=unmatched_attr verdict=none dry_run=true",
                         pcFlowLabel);

    dao_jset_str(pstOut, "kind", "\xe5\x8d\xa1\xe5\xba\x93\xe4\xbd\x93\xe6\xa3\x80");
    dao_jset_str(pstOut, "flow", pcFlowLabel);
    dao_jset_str(pstOut, "verdict", pstSummary->acVerdict);
    dao_jset_bool(pstOut, "early_exit_recommended", pstSummary->bEarlyExit);
    dao_jset_int(pstOut, "actionable_total", (int64)pstSummary->uActionableTotal);
    dao_jset_str(pstOut, "summary_line", pstSummary->acOneLiner);

    dao_jset_int(pstCounts, "weak_or_declining", (int64)pstSummary->uWeakOrDeclining);
    dao_jset_int(pstCounts, "high_na_clauses", (int64)pstSummary->uHighNaClauses);
    dao_jset_int(pstCounts, "unused_active", (int64)pstSummary->uUnusedActive);
    dao_jset_int(pstCounts, "trial_ready", (int64)pstSummary->uTrialReady);
    dao_jset_int(pstCounts, "stale_judgments", (int64)pstSummary->uStaleJudgments);
    (void)dao_json_obj_set(pstOut, "counts", pstCounts);
    (void)dao_json_obj_set(pstOut, "weak_or_declining", pstWeakArr);
    (void)dao_json_obj_set(pstOut, "high_na_clauses", pstNaArr);
    (void)dao_json_obj_set(pstOut, "unused_active", pstUnusedArr);
    (void)dao_json_obj_set(pstOut, "trial_ready", pstTrialArr);

    dao_jset_int(pstStaleObj, "count", (int64)pstSummary->uStaleJudgments);
    dao_jset_sv(pstStaleObj, "sample_ids", &stStaleSamples);
    dao_jset_str(pstStaleObj, "cleanup_hint", stHint.pcData);
    (void)dao_json_obj_set(pstOut, "stale_judgments", pstStaleObj);

    (void)dao_sb_appendf(&stMd,
                         "# \xe5\x8d\xa1\xe5\xba\x93\xe4\xbd\x93\xe6\xa3\x80 (%s)\n\n"
                         "- verdict: %s (%s)\n"
                         "- weak_or_declining: %zu\n"
                         "- high_na_clauses: %zu\n"
                         "- unused_active: %zu\n"
                         "- trial_ready: %zu\n"
                         "- stale_judgments: %zu\n",
                         pcFlowLabel, pstSummary->acVerdict, pstSummary->acOneLiner,
                         pstSummary->uWeakOrDeclining, pstSummary->uHighNaClauses,
                         pstSummary->uUnusedActive, pstSummary->uTrialReady,
                         pstSummary->uStaleJudgments);
    if (pstSummary->uStaleJudgments > 0u)
    {
      (void)dao_sb_appendf(&stMd, "- cleanup_hint: `%s`\n", stHint.pcData);
    }
    dao_jset_str(pstOut, "markdown", stMd.pcData);
    dao_sb_free(&stMd);
    dao_sb_free(&stHint);
    *ppstFullObj = pstOut;
  }
  dao_sv_free(&stStaleSamples);
  return;
}

void dao_card_health_summary_from_state(dm_in const dao_lib_st *pstLib,
                                        dm_in const dao_state_st *pstState,
                                        dm_in const dao_config_st *pstCfg,
                                        dm_in const dao_scores_st *pstScores,
                                        dm_in const char *pcFlow,
                                        dm_out dao_card_health_summary_st *pstOut)
{
  if (NULL == pstOut)
  {
    return;
  }
  dao__health_eval_core(pstLib, pstState, pstCfg, pstScores, pcFlow, pstOut, NULL);
  return;
}

dao_err_code_et dao_card_health_probe(dm_in const char *pcRoot, dm_in const char *pcFlow,
                                      dm_out dao_card_health_summary_st *pstOut,
                                      dm_out dao_error_st *pstErr)
{
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_record_store_st stStore;
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_state_st stState;
  dao_scores_st stScores;
  dao_sb_st stRecDir;
  dao_err_code_et eRc = DAO_ERR_OK;
  bool_t bCfgOk = DM_FALSE;
  bool_t bLibOk = DM_FALSE;
  bool_t bStoreOk = DM_FALSE;
  bool_t bEvsOk = DM_FALSE;
  bool_t bStateOk = DM_FALSE;
  bool_t bScoresOk = DM_FALSE;

  if ((NULL == pcRoot) || (NULL == pstOut))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "card_health_probe requires root and output");
  }
  memset(pstOut, 0, sizeof(*pstOut));
  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stLib, 0, sizeof(stLib));
  memset(&stStore, 0, sizeof(stStore));
  memset(&stEvs, 0, sizeof(stEvs));
  memset(&stRep, 0, sizeof(stRep));
  memset(&stState, 0, sizeof(stState));
  memset(&stScores, 0, sizeof(stScores));
  dao_sb_init(&stRecDir);

  eRc = dao_config_load(pcRoot, pcFlow, &stCfg, pstErr);
  if (DAO_ERR_OK == eRc)
  {
    bCfgOk = DM_TRUE;
    dao_resolve_records_dir(pcRoot, &stCfg, pcFlow, &stRecDir);
    eRc = dao_lib_load(pcRoot, pcFlow, &stLib, pstErr);
  }
  if (DAO_ERR_OK == eRc)
  {
    bLibOk = DM_TRUE;
    eRc = dao_records_store_init(stRecDir.pcData, "probe", &stStore);
  }
  if (DAO_ERR_OK == eRc)
  {
    bStoreOk = DM_TRUE;
    eRc = dao_records_load(&stStore, &stEvs, &stRep, pstErr);
    bEvsOk = DM_TRUE;
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_state_fold(&stEvs, &stState);
    if (DAO_ERR_OK == eRc)
    {
      bStateOk = DM_TRUE;
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_score_compute(&stLib, &stState, &stCfg, &stScores);
    if (DAO_ERR_OK == eRc)
    {
      bScoresOk = DM_TRUE;
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    dao_card_health_summary_from_state(&stLib, &stState, &stCfg, &stScores, pcFlow, pstOut);
  }

  if (DM_TRUE == bScoresOk)
  {
    dao_scores_free(&stScores);
  }
  if (DM_TRUE == bStateOk)
  {
    dao_state_free(&stState);
  }
  if (DM_TRUE == bEvsOk)
  {
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stRep);
  }
  if (DM_TRUE == bStoreOk)
  {
    dao_records_store_free(&stStore);
  }
  if (DM_TRUE == bLibOk)
  {
    dao_lib_free(&stLib);
  }
  if (DM_TRUE == bCfgOk)
  {
    dao_config_free(&stCfg);
  }
  dao_sb_free(&stRecDir);
  return eRc;
}

static dao_json_st *dao__report_card_health(dm_io dao_call_ctx_st *pstC)
{
  dao_card_health_summary_st stSummary;
  dao_json_st *pstOut = NULL;
  const dao_scores_st *pstScores = dao_cctx_scores(pstC);

  dao__health_eval_core(pstC->pstLib, pstC->pstState, pstC->pstCfg, pstScores, pstC->pcFlow,
                        &stSummary, &pstOut);
  return pstOut;
}

static dao_err_code_et dao__eng_report_extra(dm_io dao_call_ctx_st *pstC, dm_in const char *pcKind,
                                             dm_in const char *pcEp,
                                             dm_in const dao_json_st *pstArgs,
                                             dm_out dao_json_st **ppstOut,
                                             dm_out dao_error_st *pstErr)
{
  if ((0 == strcmp(pcKind, "\xe4\xbd\x93\xe5\x8d\xa1\xe7\xbb\x9f\xe8\xae\xa1")) ||
      (0 == dao_strcasecmp(pcKind, "ti_cards")))
  {
    *ppstOut = dao__report_ti_rollup(pstC);
    return DAO_ERR_OK;
  }
  if ((0 == strcmp(pcKind, "\xe4\xba\xa4\xe4\xbb\x98\xe4\xbd\x93\xe5\xbe\x81")) ||
      (0 == dao_strcasecmp(pcKind, "delivery_brief")))
  {
    return dao__report_delivery_brief(pstC, pcEp, ppstOut, pstErr);
  }
  if ((0 == strcmp(pcKind, "\xe5\x8d\xa1\xe5\xba\x93\xe4\xbd\x93\xe6\xa3\x80")) ||
      (0 == dao_strcasecmp(pcKind, "card_health")) || (0 == dao_strcasecmp(pcKind, "meditate")))
  {
    *ppstOut = dao__report_card_health(pstC);
    return DAO_ERR_OK;
  }
  if ((0 == strcmp(pcKind, "\xe8\x87\xaa\xe6\x9f\xa5\xe4\xbd\x93\xe6\xa3\x80")) ||
      (0 == dao_strcasecmp(pcKind, "self_audit")) || (0 == dao_strcasecmp(pcKind, "self-audit")))
  {
    return dao_self_audit_report(pstC, pcEp, pstArgs, ppstOut, pstErr);
  }
  return dao_err_set(pstErr, DAO_ERR_ARGS, "unknown report kind: %s", pcKind);
}

static bool_t dao__path_has_seg(dm_in const char *pcNorm, dm_in const char *pcSeg)
{
  size_t uSLen = strlen(pcSeg);
  const char *pcCur = pcNorm;

  while ('\0' != *pcCur)
  {
    const char *pcSl = strchr(pcCur, '/');
    size_t uPart = (NULL != pcSl) ? (size_t)(pcSl - pcCur) : strlen(pcCur);
    if ((uPart == uSLen) && (0 == strncmp(pcCur, pcSeg, uSLen)))
    {
      return DM_TRUE;
    }
    if (NULL == pcSl)
    {
      break;
    }
    pcCur = pcSl + 1;
  }
  return DM_FALSE;
}

static void dao__canon_path(dm_in const char *pcPath, dm_out dao_sb_st *pstOut)
{
  dao_sb_st stAbs;
  size_t uEnd = 0u;

  dao_sb_init(pstOut);
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return;
  }
  dao_sb_init(&stAbs);
  if (('/' == pcPath[0]) || ('\\' == pcPath[0]) || (('\0' != pcPath[1]) && (':' == pcPath[1])))
  {
    (void)dao_sb_append(&stAbs, pcPath);
  }
  else
  {
    dao_sb_st stCwd;
    dao_sb_init(&stCwd);
    if (DAO_ERR_OK == dao_plat_path_getcwd(&stCwd))
    {
      (void)dao_plat_path_join(&stAbs, stCwd.pcData, pcPath);
    }
    else
    {
      (void)dao_sb_append(&stAbs, pcPath);
    }
    dao_sb_free(&stCwd);
  }
  dao_path_norm_slashes(stAbs.pcData);
  while ((stAbs.uLen > 1u) && ('/' == stAbs.pcData[stAbs.uLen - 1u]))
  {
    stAbs.pcData[--stAbs.uLen] = '\0';
  }
  if ((DM_TRUE == dao_plat_path_exists(stAbs.pcData)) &&
      (DAO_ERR_OK == dao_plat_path_realpath(stAbs.pcData, pstOut)) && (pstOut->uLen > 0u))
  {
    dao_path_norm_slashes(pstOut->pcData);
    dao_sb_free(&stAbs);
    return;
  }
  uEnd = stAbs.uLen;
  while (uEnd > 1u)
  {
    dao_sb_st stPrefix;
    dao_sb_st stReal;
    size_t uSlash = uEnd - 1u;

    while ((uSlash > 0u) && ('/' != stAbs.pcData[uSlash]))
    {
      uSlash--;
    }
    if ((0u == uSlash) && ('/' != stAbs.pcData[0]))
    {
      break;
    }
    dao_sb_init(&stPrefix);
    (void)dao_sb_append_n(&stPrefix, stAbs.pcData, (0u == uSlash) ? 1u : uSlash);
    dao_sb_init(&stReal);
    if ((DM_TRUE == dao_plat_path_exists(stPrefix.pcData)) &&
        (DAO_ERR_OK == dao_plat_path_realpath(stPrefix.pcData, &stReal)) && (stReal.uLen > 0u))
    {
      dao_path_norm_slashes(stReal.pcData);
      while ((stReal.uLen > 1u) && ('/' == stReal.pcData[stReal.uLen - 1u]))
      {
        stReal.pcData[--stReal.uLen] = '\0';
      }
      (void)dao_sb_append(pstOut, stReal.pcData);
      (void)dao_sb_append(pstOut, stAbs.pcData + uSlash);
      dao_sb_free(&stReal);
      dao_sb_free(&stPrefix);
      dao_sb_free(&stAbs);
      return;
    }
    dao_sb_free(&stReal);
    dao_sb_free(&stPrefix);
    uEnd = uSlash;
  }
  (void)dao_sb_append(pstOut, stAbs.pcData);
  dao_sb_free(&stAbs);
  return;
}

dao_err_code_et dao_export_check_out_path(dm_in const char *pcRoot, dm_in const char *pcOutPath,
                                          dm_out dao_error_st *pstErr)
{
  static const char *const apcBlock[5] = {"src", "ti", "yong", "data", ".dao"};
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dao_sb_st stNorm;
  dao_sb_st stRealOut;
  const char *pcDot = NULL;

  if ((NULL == pcOutPath) || ('\0' == pcOutPath[0]))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing export out path");
  }
  dao_sb_init(&stNorm);
  (void)dao_sb_append(&stNorm, pcOutPath);
  dao_path_norm_slashes(stNorm.pcData);
  if (DM_TRUE == dao__path_has_seg(stNorm.pcData, ".."))
  {
    dao_sb_free(&stNorm);
    return dao_err_set(pstErr, DAO_ERR_GATE, "export --out path cannot contain '..': %s",
                       pcOutPath);
  }
  pcDot = strrchr(stNorm.pcData, '.');
  if ((NULL == pcDot) ||
      ((0 != dao_strcasecmp(pcDot, ".md")) && (0 != dao_strcasecmp(pcDot, ".html"))))
  {
    dao_sb_free(&stNorm);
    return dao_err_set(pstErr, DAO_ERR_ARGS, "export --out must end with .md or .html: %s",
                       pcOutPath);
  }
  dao_sb_free(&stNorm);
  dao__canon_path(pcOutPath, &stRealOut);
  if ((NULL != pcRoot) && ('\0' != pcRoot[0]))
  {
    dao_sb_st stRealRoot;
    size_t uIdx = 0u;

    dao__canon_path(pcRoot, &stRealRoot);
    for (uIdx = 0u; uIdx < 5u; uIdx++)
    {
      dao_sb_st stBlk;
      dao_sb_init(&stBlk);
      (void)dao_plat_path_join(&stBlk, stRealRoot.pcData, apcBlock[uIdx]);
      dao_path_norm_slashes(stBlk.pcData);
      if (DM_TRUE == dao_path_inside_dir(stBlk.pcData, stRealOut.pcData))
      {
        dao_sb_free(&stBlk);
        dao_sb_free(&stRealRoot);
        dao_sb_free(&stRealOut);
        return dao_err_set(pstErr, DAO_ERR_GATE, "export --out cannot write inside '%s/': %s",
                           apcBlock[uIdx], pcOutPath);
      }
      dao_sb_free(&stBlk);
    }
    dao_sb_free(&stRealRoot);
  }
  if (DM_FALSE == dao_plat_path_exists(stRealOut.pcData))
  {
    dao_sb_free(&stRealOut);
    return DAO_ERR_OK;
  }
  if (DM_TRUE == dao_plat_path_is_dir(stRealOut.pcData))
  {
    dao_sb_free(&stRealOut);
    return dao_err_set(pstErr, DAO_ERR_GATE, "export --out target is a directory: %s", pcOutPath);
  }
  if (DM_OK != dm_fs_read_file(stRealOut.pcData, 0u, &pcRaw, &uLen))
  {
    dao_sb_free(&stRealOut);
    return dao_err_set(pstErr, DAO_ERR_IO, "cannot inspect existing file: %s", pcOutPath);
  }
  dao_sb_free(&stRealOut);
  if (NULL == strstr(pcRaw, DAO__EXPORT_MARKER))
  {
    dm_free(pcRaw);
    return dao_err_set(pstErr, DAO_ERR_GATE, "refusing to overwrite non-dao export file: %s",
                       pcOutPath);
  }
  dm_free(pcRaw);
  return DAO_ERR_OK;
}

static void dao__html_esc_append(dm_io dao_sb_st *pstSb, dm_in const char *pcStr)
{
  size_t uIdx = 0u;

  if (NULL == pcStr)
  {
    return;
  }
  for (uIdx = 0u; '\0' != pcStr[uIdx]; uIdx++)
  {
    char cCh = pcStr[uIdx];
    if ('&' == cCh)
    {
      (void)dao_sb_append(pstSb, "&amp;");
    }
    else if ('<' == cCh)
    {
      (void)dao_sb_append(pstSb, "&lt;");
    }
    else if ('>' == cCh)
    {
      (void)dao_sb_append(pstSb, "&gt;");
    }
    else if ('"' == cCh)
    {
      (void)dao_sb_append(pstSb, "&quot;");
    }
    else if ('\'' == cCh)
    {
      (void)dao_sb_append(pstSb, "&#39;");
    }
    else
    {
      (void)dao_sb_append_ch(pstSb, cCh);
    }
  }
  return;
}

static void dao__md_cell_append(dm_io dao_sb_st *pstSb, dm_in const char *pcStr)
{
  size_t uIdx = 0u;

  if ((NULL == pcStr) || ('\0' == pcStr[0]))
  {
    (void)dao_sb_append_ch(pstSb, '-');
    return;
  }
  for (uIdx = 0u; '\0' != pcStr[uIdx]; uIdx++)
  {
    char cCh = pcStr[uIdx];
    if ('|' == cCh)
    {
      (void)dao_sb_append(pstSb, "\\|");
    }
    else if (('\n' == cCh) || ('\r' == cCh))
    {
      (void)dao_sb_append_ch(pstSb, ' ');
    }
    else
    {
      (void)dao_sb_append_ch(pstSb, cCh);
    }
  }
  return;
}

static void dao__export_append_refs(dm_in const dao_file_ref_st *pstRefs, dm_in size_t uLen,
                                    dm_io dao_sb_st *pstCol)
{
  size_t uK = 0u;

  for (uK = 0u; uK < uLen; uK++)
  {
    if (pstCol->uLen > 0u)
    {
      (void)dao_sb_append(pstCol, "; ");
    }
    (void)dao_sb_append(pstCol, (NULL != pstRefs[uK].pcPath) ? pstRefs[uK].pcPath : "");
    if ((NULL != pstRefs[uK].pcSha) && ('\0' != pstRefs[uK].pcSha[0]))
    {
      (void)dao_sb_appendf(pstCol, "(%.12s)", pstRefs[uK].pcSha);
    }
  }
  return;
}

static void dao__export_build_cols(dm_in const dao_call_ctx_st *pstC, dm_in const dao_task_st *pstT,
                                   dm_in const dao_attr_list_st *pstAtts,
                                   dm_out dao_sb_st astCols[6])
{
  size_t uK = 0u;

  /* 0: 选卡理由与预期摘要 */
  for (uK = 0u; uK < pstT->uStepsLen; uK++)
  {
    const dao_step_st *pstS = &pstT->pstSteps[uK];
    if ((DAO_STEP_SELECTED != pstS->eHow) || (NULL != pstS->pcAutoBy))
    {
      continue;
    }
    if (astCols[0].uLen > 0u)
    {
      (void)dao_sb_append(&astCols[0], "; ");
    }
    (void)dao_sb_appendf(&astCols[0], "%s:%s", (NULL != pstS->pcCard) ? pstS->pcCard : "",
                         (NULL != pstS->pcReason) ? pstS->pcReason : "");
    if ((NULL != pstS->pcExpected) && ('\0' != pstS->pcExpected[0]))
    {
      (void)dao_sb_appendf(&astCols[0], " -> %s", pstS->pcExpected);
    }
  }
  /* 1: 回填结果、效果分与执行清单勾选比 */
  if (DM_TRUE == pstT->bHasBackfill)
  {
    size_t uTick = 0u;
    size_t uApp = 0u;
    (void)dao_sb_appendf(&astCols[1], "%s(%u/5)",
                         (NULL != pstT->stBackfill.pcAchieved) ? pstT->stBackfill.pcAchieved : "-",
                         (unsigned)pstT->stBackfill.u8Effect);
    for (uK = 0u; uK < pstT->uStepsLen; uK++)
    {
      const dao_step_st *pstS = &pstT->pstSteps[uK];
      const dao_card_st *pstCard = NULL;
      dao_marks_stat_st stMs;
      if ((DAO_STEP_SELECTED != pstS->eHow) || (NULL != pstS->pcAutoBy) || (NULL == pstS->pcCard))
      {
        continue;
      }
      pstCard = dao_lib_get(pstC->pstLib, pstS->pcCard);
      if (NULL != pstCard)
      {
        dao_prob_marks_stat(pstCard, &pstT->stBackfill, &stMs);
        uTick += stMs.uTicked;
        uApp += stMs.uApplicable;
      }
    }
    if (uApp > 0u)
    {
      (void)dao_sb_appendf(&astCols[1], " \xe6\xb8\x85\xe5\x8d\x95%zu/%zu", uTick, uApp);
    }
    if ((NULL != pstT->stBackfill.pcResult) && ('\0' != pstT->stBackfill.pcResult[0]))
    {
      (void)dao_sb_appendf(&astCols[1], " %s", pstT->stBackfill.pcResult);
    }
  }
  /* 2: 证据/产出路径（含 sha12） */
  if (DM_TRUE == pstT->bHasBackfill)
  {
    dao__export_append_refs(pstT->stBackfill.pstEvidence, pstT->stBackfill.uEvidenceLen,
                            &astCols[2]);
  }
  if (DM_TRUE == pstT->bHasFinish)
  {
    dao__export_append_refs(pstT->stFinish.pstOutputs, pstT->stFinish.uOutputsLen, &astCols[2]);
  }
  /* 3: 质检/用户评价 */
  for (uK = 0u; uK < pstC->pstState->uReviewsLen; uK++)
  {
    const dao_review_st *pstR = &pstC->pstState->pstReviews[uK];
    if ((NULL == pstR->pcTask) || (0 != strcmp(pstR->pcTask, pstT->pcId)))
    {
      continue;
    }
    if (astCols[3].uLen > 0u)
    {
      (void)dao_sb_append(&astCols[3], "; ");
    }
    (void)dao_sb_appendf(&astCols[3], "%s:%s", (NULL != pstR->pcSrc) ? pstR->pcSrc : "qc",
                         (DM_TRUE == pstR->bPass) ? "\xe9\x80\x9a\xe8\xbf\x87"
                                                  : "\xe9\x80\x80\xe5\x9b\x9e");
    if (DM_TRUE == pstR->bHasRating)
    {
      (void)dao_sb_appendf(&astCols[3], "(%u)", (unsigned)pstR->u8Rating);
    }
    if ((NULL != pstR->pcNote) && ('\0' != pstR->pcNote[0]))
    {
      (void)dao_sb_appendf(&astCols[3], " %s", pstR->pcNote);
    }
  }
  /* 4: 问题归因与等级 + 本任务待判断 */
  for (uK = 0u; uK < pstAtts->uLen; uK++)
  {
    const dao_attribution_st *pstA = &pstAtts->pstItems[uK];
    if ((NULL == pstA->pcTask) || (0 != strcmp(pstA->pcTask, pstT->pcId)))
    {
      continue;
    }
    if (astCols[4].uLen > 0u)
    {
      (void)dao_sb_append(&astCols[4], "; ");
    }
    (void)dao_sb_appendf(&astCols[4], "[%s]%s:%s", dao_prob_level_zh(pstA->eLevel),
                         dao_reason_zh(pstA->eReason),
                         (NULL != pstA->pcPhenomenon) ? pstA->pcPhenomenon : "");
    if ((NULL != pstA->pcCard) && ('\0' != pstA->pcCard[0]))
    {
      (void)dao_sb_appendf(&astCols[4], "(%s)", pstA->pcCard);
    }
  }
  for (uK = 0u; uK < pstC->pstState->uJudgsLen; uK++)
  {
    const dao_judgment_st *pstJ = &pstC->pstState->pstJudgs[uK];
    if ((NULL == pstJ->pcTask) || (0 != strcmp(pstJ->pcTask, pstT->pcId)) || (pstJ->uResLen > 0u) ||
        (DM_TRUE == dao_review_judg_moot(pstC->pstState, pstJ)))
    {
      continue;
    }
    if (astCols[4].uLen > 0u)
    {
      (void)dao_sb_append(&astCols[4], "; ");
    }
    (void)dao_sb_appendf(&astCols[4], "[\xe5\xbe\x85\xe5\x88\xa4:%s:%s]", pstJ->pcId,
                         (NULL != pstJ->pcKind) ? pstJ->pcKind : "");
  }
  /* 5: 上下文状态（OVERWEIGHT / peak_context / compact_count） */
  (void)dao_sb_appendf(&astCols[5], "%s (peak=%llu, compact=%u)",
                       (pstT->stUsage.u32CompactCount >= 1u) ? "OVERWEIGHT" : "OK",
                       (unsigned long long)pstT->stUsage.u64PeakContext,
                       (unsigned)pstT->stUsage.u32CompactCount);
  return;
}

typedef struct dao__exp_row
{
  const dao_task_st *pstTask;
  int iStageRank;
  int iRoleRank;
  char acStage[64];
  char acRole[64];
} dao__exp_row_st;

typedef struct dao__exp_ctx
{
  const dao_call_ctx_st *pstC;
  const dao_attr_list_st *pstAtts;
  const dao__exp_row_st *pstRows;
  size_t uRowsLen;
  bool_t bHtml;
} dao__exp_ctx_st;

static int dao__export_role_rank(dm_in const dao_config_st *pstCfg, dm_in const char *pcRole)
{
  size_t uIdx = 0u;

  if ((NULL == pstCfg) || (NULL == pcRole))
  {
    return 999;
  }
  for (uIdx = 0u; uIdx < pstCfg->stRoleOrder.uLen; uIdx++)
  {
    if (0 == strcmp(pstCfg->stRoleOrder.ppcItems[uIdx], pcRole))
    {
      return (int)uIdx;
    }
  }
  return 999;
}

static int64 dao__export_net_ms(dm_in const dao_call_ctx_st *pstC, dm_in const dao_task_st *pstT,
                                dm_out int64 *pi64OutHoldMs)
{
  int64 i64End = 0;
  int64 i64Raw = 0;
  int64 i64Hold = 0;
  size_t uIdx = 0u;

  *pi64OutHoldMs = 0;
  if (pstT->i64Started <= 0)
  {
    return 0;
  }
  if ((DM_TRUE == pstT->bHasEnded) && (pstT->i64Ended >= pstT->i64Started))
  {
    i64End = pstT->i64Ended;
  }
  else if (pstT->i64LastActivity >= pstT->i64Started)
  {
    i64End = pstT->i64LastActivity;
  }
  else
  {
    i64End = dao_cctx_now(pstC);
  }
  i64Raw = (i64End > pstT->i64Started) ? (i64End - pstT->i64Started) : 0;
  for (uIdx = 0u; uIdx < pstT->uHoldsLen; uIdx++)
  {
    int64 i64From = pstT->pstHolds[uIdx].i64From;
    int64 i64To = (DM_TRUE == pstT->pstHolds[uIdx].bClosed) ? pstT->pstHolds[uIdx].i64To : i64End;
    if (i64From < pstT->i64Started)
    {
      i64From = pstT->i64Started;
    }
    if (i64To > i64End)
    {
      i64To = i64End;
    }
    if (i64To > i64From)
    {
      i64Hold += (i64To - i64From);
    }
  }
  *pi64OutHoldMs = i64Hold;
  return (i64Raw > i64Hold) ? (i64Raw - i64Hold) : 0;
}

static void dao__export_fmt_dur(dm_in int64 i64Ms, dm_io dao_sb_st *pstOut)
{
  int64 i64Sec = i64Ms / 1000;

  if (i64Sec < 60)
  {
    (void)dao_sb_appendf(pstOut, "%llds", (long long)i64Sec);
  }
  else if (i64Sec < 3600)
  {
    (void)dao_sb_appendf(pstOut, "%lldm%llds", (long long)(i64Sec / 60), (long long)(i64Sec % 60));
  }
  else
  {
    (void)dao_sb_appendf(pstOut, "%lldh%lldm", (long long)(i64Sec / 3600),
                         (long long)((i64Sec % 3600) / 60));
  }
  return;
}

static int dao__export_row_cmp(dm_in const dao__exp_row_st *pstA, dm_in const dao__exp_row_st *pstB)
{
  int iCmp = 0;

  if (pstA->iStageRank != pstB->iStageRank)
  {
    return (pstA->iStageRank < pstB->iStageRank) ? -1 : 1;
  }
  iCmp = strcmp(pstA->acStage, pstB->acStage);
  if (0 != iCmp)
  {
    return iCmp;
  }
  if (pstA->iRoleRank != pstB->iRoleRank)
  {
    return (pstA->iRoleRank < pstB->iRoleRank) ? -1 : 1;
  }
  iCmp = strcmp(pstA->acRole, pstB->acRole);
  if (0 != iCmp)
  {
    return iCmp;
  }
  if (pstA->pstTask->i64Started != pstB->pstTask->i64Started)
  {
    return (pstA->pstTask->i64Started < pstB->pstTask->i64Started) ? -1 : 1;
  }
  return 0;
}

static void dao__export_sort_rows(dm_io dao__exp_row_st *pstRows, dm_in size_t uLen)
{
  size_t uI = 1u;

  for (uI = 1u; uI < uLen; uI++)
  {
    dao__exp_row_st stKey = pstRows[uI];
    size_t uJ = uI;
    while ((uJ > 0u) && (dao__export_row_cmp(&pstRows[uJ - 1u], &stKey) > 0))
    {
      pstRows[uJ] = pstRows[uJ - 1u];
      uJ--;
    }
    pstRows[uJ] = stKey;
  }
  return;
}

static void dao__export_append_table_open(dm_in bool_t bHtml, dm_in const char *pcStage,
                                          dm_in const char *pcRole, dm_in size_t uCount,
                                          dm_io dao_sb_st *pstDoc)
{
  if (DM_TRUE == bHtml)
  {
    if (NULL != pcStage)
    {
      (void)dao_sb_append(pstDoc, "<h2>");
      dao__html_esc_append(pstDoc, pcStage);
      (void)dao_sb_append(pstDoc, " \xc2\xb7 ");
      dao__html_esc_append(pstDoc, (NULL != pcRole) ? pcRole : "-");
      (void)dao_sb_appendf(pstDoc, " (%zu)</h2>\n", uCount);
    }
    (void)dao_sb_append(pstDoc,
                        "<table><thead><tr><th>任务</th><th>岗位</th><th>阶段</th>"
                        "<th>状态</th><th>选卡</th><th>选卡理由与预期</th><th>回填与效果</th>"
                        "<th>证据(sha12)</th><th>质检/用户评价</th><th>问题归因与等级</th>"
                        "<th>上下文状态</th></tr></thead><tbody>\n");
  }
  else
  {
    if (NULL != pcStage)
    {
      (void)dao_sb_appendf(pstDoc, "\n## %s \xc2\xb7 %s (%zu)\n\n", pcStage,
                           (NULL != pcRole) ? pcRole : "-", uCount);
    }
    (void)dao_sb_append(pstDoc,
                        "| 任务 | 岗位 | 阶段 | 状态 | 选卡 | 选卡理由与预期 | "
                        "回填与效果 | 证据(sha12) | 质检/用户评价 | 问题归因与等级 | 上下文状态 |\n"
                        "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |\n");
  }
  return;
}

static void dao__export_append_chain(dm_in const dao_lib_st *pstLib, dm_in const dao_task_st *pstT,
                                     dm_io dao_sb_st *pstChain)
{
  size_t uK = 0u;

  for (uK = 0u; uK < pstT->uStepsLen; uK++)
  {
    const dao_step_st *pstS = &pstT->pstSteps[uK];
    if (pstChain->uLen > 0u)
    {
      (void)dao_sb_append(pstChain, ", ");
    }
    if ((DAO_STEP_SELECTED == pstS->eHow) && (NULL != pstS->pcCard))
    {
      const dao_card_st *pstCur = dao_lib_get(pstLib, pstS->pcCard);
      (void)dao_sb_append(pstChain, pstS->pcCard);
      if (DM_TRUE == pstS->bHasVersion)
      {
        (void)dao_sb_appendf(pstChain, " v%u", (unsigned)pstS->u32Version);
        if ((NULL != pstCur) && (DM_TRUE == pstCur->bHasVersion) &&
            (pstCur->u32Version != pstS->u32Version))
        {
          (void)dao_sb_appendf(pstChain, "(\xe7\x8e\xb0v%u)", (unsigned)pstCur->u32Version);
        }
      }
    }
    else if (DAO_STEP_SKIPPED == pstS->eHow)
    {
      (void)dao_sb_appendf(pstChain, "[\xe8\xb7\xb3:%s]", dao_layer_zh(pstS->eLayer));
    }
    else if (DAO_STEP_NOCARD == pstS->eHow)
    {
      (void)dao_sb_appendf(pstChain, "[\xe6\x97\xa0\xe5\x8d\xa1:%s]", dao_layer_zh(pstS->eLayer));
    }
  }
  return;
}

static void dao__export_append_row(dm_in const dao_call_ctx_st *pstC, dm_in const dao_task_st *pstT,
                                   dm_in const dao_attr_list_st *pstAtts, dm_in bool_t bHtml,
                                   dm_io dao_sb_st *pstDoc)
{
  dao_sb_st stChain;
  dao_sb_st stStatus;
  dao_sb_st astCols[6];
  int64 i64HoldMs = 0;
  int64 i64NetMs = 0;
  size_t uK = 0u;
  const char *apcCells[11];

  dao_sb_init(&stChain);
  dao__export_append_chain(pstC->pstLib, pstT, &stChain);
  dao_sb_init(&stStatus);
  (void)dao_sb_append(&stStatus, dao_session_phase_zh(pstC, pstT));
  if (pstT->i64Started > 0)
  {
    i64NetMs = dao__export_net_ms(pstC, pstT, &i64HoldMs);
    (void)dao_sb_append(&stStatus, " (\xe5\x87\x80\xe8\x80\x97\xe6\x97\xb6 ");
    dao__export_fmt_dur(i64NetMs, &stStatus);
    if (i64HoldMs > 0)
    {
      (void)dao_sb_append(&stStatus, ", \xe6\x89\xa3\xe6\x8c\x82\xe8\xb5\xb7 ");
      dao__export_fmt_dur(i64HoldMs, &stStatus);
    }
    (void)dao_sb_append_ch(&stStatus, ')');
  }
  for (uK = 0u; uK < 6u; uK++)
  {
    dao_sb_init(&astCols[uK]);
  }
  dao__export_build_cols(pstC, pstT, pstAtts, astCols);
  apcCells[0] = pstT->pcId;
  apcCells[1] = pstT->pcPost;
  apcCells[2] = (NULL != pstT->pcStage) ? pstT->pcStage : "-";
  apcCells[3] = stStatus.pcData;
  apcCells[4] = (stChain.uLen > 0u) ? stChain.pcData : "-";
  apcCells[5] = (astCols[0].uLen > 0u) ? astCols[0].pcData : "-";
  apcCells[6] = (astCols[1].uLen > 0u) ? astCols[1].pcData : "-";
  apcCells[7] = (astCols[2].uLen > 0u) ? astCols[2].pcData : "-";
  apcCells[8] = (astCols[3].uLen > 0u) ? astCols[3].pcData : "-";
  apcCells[9] = (astCols[4].uLen > 0u) ? astCols[4].pcData : "-";
  apcCells[10] = astCols[5].pcData;

  if (DM_TRUE == bHtml)
  {
    (void)dao_sb_append(pstDoc, "<tr>");
    for (uK = 0u; uK < 11u; uK++)
    {
      if ((10u == uK) && (pstT->stUsage.u32CompactCount >= 1u))
      {
        (void)dao_sb_append(pstDoc, "<td class=\"ow\">");
      }
      else
      {
        (void)dao_sb_append(pstDoc, "<td>");
      }
      dao__html_esc_append(pstDoc, apcCells[uK]);
      (void)dao_sb_append(pstDoc, "</td>");
    }
    (void)dao_sb_append(pstDoc, "</tr>\n");
  }
  else
  {
    (void)dao_sb_append_ch(pstDoc, '|');
    for (uK = 0u; uK < 11u; uK++)
    {
      (void)dao_sb_append_ch(pstDoc, ' ');
      dao__md_cell_append(pstDoc, apcCells[uK]);
      (void)dao_sb_append(pstDoc, " |");
    }
    (void)dao_sb_append_ch(pstDoc, '\n');
  }
  for (uK = 0u; uK < 6u; uK++)
  {
    dao_sb_free(&astCols[uK]);
  }
  dao_sb_free(&stStatus);
  dao_sb_free(&stChain);
  return;
}

static void dao__export_append_rework(dm_in const dao__exp_ctx_st *pstExp, dm_io dao_sb_st *pstDoc)
{
  dao_sv_st stItems;
  size_t uI = 0u;
  size_t uK = 0u;

  dao_sv_init(&stItems);
  for (uI = 0u; uI < pstExp->uRowsLen; uI++)
  {
    const dao_task_st *pstT = pstExp->pstRows[uI].pstTask;
    dao_sb_st stLine;
    if (NULL != pstT->pcReworkOf)
    {
      dao_sb_init(&stLine);
      (void)dao_sb_appendf(&stLine, "\xe8\xbf\x94\xe5\xb7\xa5 %s (<- %s) [%s/%s] %s", pstT->pcId,
                           pstT->pcReworkOf, pstExp->pstRows[uI].acStage,
                           pstExp->pstRows[uI].acRole,
                           (NULL != pstT->pcSubtask) ? pstT->pcSubtask : "");
      (void)dao_sv_push(&stItems, stLine.pcData);
      dao_sb_free(&stLine);
    }
    if ((DM_TRUE == pstT->bHasBackfill) &&
        (pstT->stBackfill.u8Effect <= pstExp->pstC->pstCfg->stSession.u8EffectProblemMax))
    {
      dao_sb_init(&stLine);
      (void)dao_sb_appendf(&stLine, "\xe4\xbd\x8e\xe6\x95\x88\xe5\xbe\x85\xe6\x94\xb9 %s (%u/5) %s",
                           pstT->pcId, (unsigned)pstT->stBackfill.u8Effect,
                           (NULL != pstT->stBackfill.pcResult) ? pstT->stBackfill.pcResult : "");
      (void)dao_sv_push(&stItems, stLine.pcData);
      dao_sb_free(&stLine);
    }
    for (uK = 0u; uK < pstExp->pstAtts->uLen; uK++)
    {
      const dao_attribution_st *pstA = &pstExp->pstAtts->pstItems[uK];
      if ((NULL != pstA->pcTask) && (0 == strcmp(pstA->pcTask, pstT->pcId)) &&
          (NULL != pstA->pcCard) && (DM_TRUE == dao_reason_deducts(pstA->eReason)))
      {
        dao_sb_init(&stLine);
        (void)dao_sb_appendf(&stLine,
                             "\xe5\x8e\x9f\xe5\x9c\xb0\xe6\x94\xb9\xe5\x8d\xa1 %s "
                             "[%s/%s] (%s): %s",
                             pstA->pcCard, dao_prob_level_zh(pstA->eLevel),
                             dao_reason_zh(pstA->eReason), pstT->pcId,
                             (NULL != pstA->pcPhenomenon) ? pstA->pcPhenomenon : "");
        (void)dao_sv_push(&stItems, stLine.pcData);
        dao_sb_free(&stLine);
      }
    }
  }
  if (0u == stItems.uLen)
  {
    dao_sv_free(&stItems);
    return;
  }
  if (DM_TRUE == pstExp->bHtml)
  {
    (void)dao_sb_append(pstDoc, "<section class=\"rework\"><h2>"
                                "\xe6\x9c\xac\xe6\x9c\x9f\xe5\x8e\x9f\xe5\x9c\xb0\xe6\x94\xb9\xe5"
                                "\x8d\xa1 / \xe8\xbf\x94\xe5\xb7\xa5\xe5\x80\x99\xe9\x80\x89"
                                "</h2><ul>\n");
    for (uI = 0u; uI < stItems.uLen; uI++)
    {
      (void)dao_sb_append(pstDoc, "<li>");
      dao__html_esc_append(pstDoc, stItems.ppcItems[uI]);
      (void)dao_sb_append(pstDoc, "</li>\n");
    }
    (void)dao_sb_append(pstDoc, "</ul></section>\n");
  }
  else
  {
    (void)dao_sb_append(pstDoc, "\n## \xe6\x9c\xac\xe6\x9c\x9f\xe5\x8e\x9f\xe5\x9c\xb0\xe6\x94\xb9"
                                "\xe5\x8d\xa1 / \xe8\xbf\x94\xe5\xb7\xa5\xe5\x80\x99\xe9\x80\x89"
                                "\n\n");
    for (uI = 0u; uI < stItems.uLen; uI++)
    {
      (void)dao_sb_appendf(pstDoc, "- %s\n", stItems.ppcItems[uI]);
    }
  }
  dao_sv_free(&stItems);
  return;
}

static void dao__export_render_groups(dm_in const dao__exp_ctx_st *pstExp, dm_io dao_sb_st *pstDoc)
{
  size_t uI = 0u;

  if (0u == pstExp->uRowsLen)
  {
    dao__export_append_table_open(pstExp->bHtml, NULL, NULL, 0u, pstDoc);
    if (DM_TRUE == pstExp->bHtml)
    {
      (void)dao_sb_append(pstDoc, "</tbody></table>\n");
    }
    return;
  }
  while (uI < pstExp->uRowsLen)
  {
    size_t uEnd = uI + 1u;
    size_t uK = 0u;
    while ((uEnd < pstExp->uRowsLen) &&
           (0 == strcmp(pstExp->pstRows[uEnd].acStage, pstExp->pstRows[uI].acStage)) &&
           (0 == strcmp(pstExp->pstRows[uEnd].acRole, pstExp->pstRows[uI].acRole)))
    {
      uEnd++;
    }
    dao__export_append_table_open(pstExp->bHtml, pstExp->pstRows[uI].acStage,
                                  pstExp->pstRows[uI].acRole, uEnd - uI, pstDoc);
    for (uK = uI; uK < uEnd; uK++)
    {
      dao__export_append_row(pstExp->pstC, pstExp->pstRows[uK].pstTask, pstExp->pstAtts,
                             pstExp->bHtml, pstDoc);
    }
    if (DM_TRUE == pstExp->bHtml)
    {
      (void)dao_sb_append(pstDoc, "</tbody></table>\n");
    }
    uI = uEnd;
  }
  dao__export_append_rework(pstExp, pstDoc);
  return;
}

dao_err_code_et dao_eng_export(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcEp = NULL;
  const char *pcRole = dao_arg_opt_str(pstArgs, "role");
  const char *pcFmt = dao_arg_opt_str(pstArgs, "format");
  bool_t bHtml = DM_FALSE;
  dao_sb_st stDoc;
  dao_sb_st stWantRole;
  dao_attr_list_st stAtts;
  dao__exp_row_st *pstRows = NULL;
  dao__exp_ctx_st stExp;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstSum = NULL;
  size_t uRows = 0u;
  size_t uFinished = 0u;
  size_t uOpen = 0u;
  size_t uAbandoned = 0u;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  eRc = dao_arg_req_str(pstArgs, "episode", "episode", &pcEp, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_TRUE == dao_arg_has(pstArgs, "out"))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "dao_export is read-only; use CLI --out <.md|.html> to write file");
  }
  if ((NULL != pcFmt) && (0 != dao_strcasecmp(pcFmt, "md")) &&
      (0 != dao_strcasecmp(pcFmt, "markdown")) && (0 != dao_strcasecmp(pcFmt, "html")))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "format must be md or html");
  }
  bHtml = ((NULL != pcFmt) && (0 == dao_strcasecmp(pcFmt, "html"))) ? DM_TRUE : DM_FALSE;
  dao_sb_init(&stWantRole);
  if (NULL != pcRole)
  {
    (void)dao_actor_post(pcRole, &stWantRole);
  }
  if (pstC->pstState->uTasksLen > 0u)
  {
    pstRows = (dao__exp_row_st *)dao_mem_calloc(pstC->pstState->uTasksLen, sizeof(dao__exp_row_st),
                                                DAO_MEM_TAG_SERVICE);
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    dao_sb_st stTr;
    const char *pcStg =
        ((NULL != pstT->pcStage) && ('\0' != pstT->pcStage[0])) ? pstT->pcStage : "-";
    if ((NULL == pstT->pcEpisode) || (0 != strcmp(pstT->pcEpisode, pcEp)))
    {
      continue;
    }
    dao_sb_init(&stTr);
    (void)dao_actor_post(pstT->pcPost, &stTr);
    if ((stWantRole.uLen > 0u) && (0 != strcmp(stTr.pcData, stWantRole.pcData)))
    {
      dao_sb_free(&stTr);
      continue;
    }
    if (NULL != pstRows)
    {
      pstRows[uRows].pstTask = pstT;
      pstRows[uRows].iStageRank = dao_stage_rank(pcStg);
      pstRows[uRows].iRoleRank = dao__export_role_rank(pstC->pstCfg, stTr.pcData);
      (void)snprintf(pstRows[uRows].acStage, sizeof(pstRows[uRows].acStage), "%s", pcStg);
      (void)snprintf(pstRows[uRows].acRole, sizeof(pstRows[uRows].acRole), "%s",
                     (stTr.uLen > 0u) ? stTr.pcData : "-");
    }
    dao_sb_free(&stTr);
    if (DM_TRUE == pstT->bHasFinish)
    {
      uFinished++;
    }
    else if (NULL != pstT->pcAbandoned)
    {
      uAbandoned++;
    }
    else
    {
      uOpen++;
    }
    uRows++;
  }
  if ((NULL != pstRows) && (uRows > 1u))
  {
    dao__export_sort_rows(pstRows, uRows);
  }
  dao_prob_all_attributions(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stAtts);
  dao_sb_init(&stDoc);
  if (DM_TRUE == bHtml)
  {
    (void)dao_sb_appendf(&stDoc,
                         "%s\n<!doctype html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">"
                         "<title>",
                         DAO__EXPORT_MARKER);
    dao__html_esc_append(&stDoc, pcEp);
    (void)dao_sb_append(
        &stDoc, "</title><style>body{font-family:system-ui,sans-serif;margin:20px}"
                "h2{margin:20px 0 8px;font-size:15px}"
                "table{border-collapse:collapse;width:100%;font-size:13px;margin-bottom:12px}"
                "th,td{border:1px solid #ccc;padding:6px;text-align:left;vertical-align:top}"
                ".ow{color:#b00020;font-weight:700}"
                ".rework{margin-top:20px;padding:12px;border:1px solid #e0c290;background:#fffaf0}"
                "@media (prefers-color-scheme:dark){body{background:#121212;color:#e6e6e6}"
                "th,td{border-color:#444}th{background:#1e1e1e}.ow{color:#ff6b6b}"
                ".rework{background:#2a2214;border-color:#665028}}</style></head><body><h1>");
    dao__html_esc_append(&stDoc, pcEp);
    (void)dao_sb_append(&stDoc, "</h1>\n");
  }
  else
  {
    (void)dao_sb_appendf(&stDoc, "%s\n# %s\n", DAO__EXPORT_MARKER, pcEp);
  }
  stExp.pstC = pstC;
  stExp.pstAtts = &stAtts;
  stExp.pstRows = pstRows;
  stExp.uRowsLen = (NULL != pstRows) ? uRows : 0u;
  stExp.bHtml = bHtml;
  dao__export_render_groups(&stExp, &stDoc);
  dao_mem_free(pstRows);
  dao_prob_attr_list_free(&stAtts);
  if (DM_TRUE == bHtml)
  {
    (void)dao_sb_append(&stDoc, "</body></html>\n");
  }
  dao_sb_free(&stWantRole);
  pstSum = dao_json_new_obj();
  dao_jset_int(pstSum, "tasks", (int64)uRows);
  dao_jset_int(pstSum, "finished", (int64)uFinished);
  dao_jset_int(pstSum, "open", (int64)uOpen);
  dao_jset_int(pstSum, "abandoned", (int64)uAbandoned);
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "episode", pcEp);
  dao_jset_str(pstOut, "format", (DM_TRUE == bHtml) ? "html" : "md");
  dao_jset_int(pstOut, "rows", (int64)uRows);
  (void)dao_json_obj_set(pstOut, "summary", pstSum);
  dao_jset_str(pstOut, "content", stDoc.pcData);
  dao_sb_free(&stDoc);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

/* ==========================================================================
 * dao_replay（配置重算对比）与 dao_check（卡库体检）
 * ========================================================================== */

dao_err_code_et dao_eng_replay(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcCfgArg = NULL;
  char *pcFileText = NULL;
  size_t uFileLen = 0u;
  const char *pcToml = NULL;
  dao_config_st stProposed;
  dao_scores_st stAfter;
  const dao_scores_st *pstBefore = dao_cctx_scores(pstC);
  dao_json_st *pstOut = NULL;
  dao_json_st *pstRows = NULL;
  size_t uStateChanges = 0u;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  eRc = dao_arg_req_str(pstArgs, "config", "config TOML or path", &pcCfgArg, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((NULL != strchr(pcCfgArg, '=')) || (NULL != strchr(pcCfgArg, '[')))
  {
    pcToml = pcCfgArg;
  }
  else
  {
    dao_sb_st stAbs;
    dao_sb_init(&stAbs);
    (void)dao_cctx_resolve(pstC, pcCfgArg, &stAbs);
    if (DM_OK != dm_fs_read_file(stAbs.pcData, 0u, &pcFileText, &uFileLen))
    {
      dao_sb_free(&stAbs);
      return dao_err_set(pstErr, DAO_ERR_IO, "cannot read replay config: %s", pcCfgArg);
    }
    dao_sb_free(&stAbs);
    pcToml = pcFileText;
  }
  eRc = dao_config_parse_text(pcToml, &stProposed, pstErr);
  if (NULL != pcFileText)
  {
    dm_free(pcFileText);
  }
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_score_compute(pstC->pstLib, pstC->pstState, &stProposed, &stAfter);
  dao_config_free(&stProposed);
  if (DAO_ERR_OK != eRc)
  {
    return dao_err_set(pstErr, eRc, "replay score compute failed");
  }
  pstOut = dao_json_new_obj();
  pstRows = dao_json_new_arr();
  for (uIdx = 0u; uIdx < stAfter.uLen; uIdx++)
  {
    const dao_card_score_st *pstA = &stAfter.pstItems[uIdx];
    const dao_card_score_st *pstB = dao_scores_find(pstBefore, pstA->pcId);
    if ((NULL != pstB) &&
        ((fabs(pstA->dScore - pstB->dScore) >= 0.1) || (pstA->eState != pstB->eState)))
    {
      dao_json_st *pstRow = dao_json_new_obj();
      dao_jset_str(pstRow, "card", pstA->pcId);
      dao_jset_num(pstRow, "before", pstB->dScore);
      dao_jset_num(pstRow, "after", pstA->dScore);
      dao_jset_str(pstRow, "state_before", dao_card_grade_zh(pstB->eState));
      dao_jset_str(pstRow, "state_after", dao_card_grade_zh(pstA->eState));
      if (pstA->eState != pstB->eState)
      {
        uStateChanges++;
      }
      (void)dao_json_arr_push(pstRows, pstRow);
    }
  }
  dao_jset_int(pstOut, "changed", (int64)pstRows->u.stArr.uLen);
  dao_jset_int(pstOut, "state_changes", (int64)uStateChanges);
  (void)dao_json_obj_set(pstOut, "rows", pstRows);
  dao_scores_free(&stAfter);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_check(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  dao_check_report_st stRep;
  bool_t bAll = dao_arg_bool(pstArgs, "all");
  dao_json_st *pstOut = NULL;
  dao_json_st *pstIssues = NULL;
  size_t uIdx = 0u;

  (void)pstErr;
  (void)dao_check_library(pstC->pstLib, pstC->pstCfg, &stRep);
  pstOut = dao_json_new_obj();
  pstIssues = dao_json_new_arr();
  for (uIdx = 0u; uIdx < stRep.uLen; uIdx++)
  {
    const dao_issue_st *pstIt = &stRep.pstItems[uIdx];
    dao_json_st *pstRow = NULL;
    if ((DM_FALSE == bAll) && (DAO_LVL_IMPORT == pstIt->eLevel))
    {
      continue;
    }
    pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "level",
                 (DAO_LVL_ERROR == pstIt->eLevel)
                     ? "ERROR"
                     : ((DAO_LVL_WARN == pstIt->eLevel)
                            ? "WARN"
                            : ((DAO_LVL_INFO == pstIt->eLevel) ? "INFO" : "IMPORT")));
    dao_jset_opt_str(pstRow, "card", pstIt->pcCardId);
    dao_jset_opt_str(pstRow, "path", pstIt->pcPath);
    dao_jset_str(pstRow, "message", pstIt->pcMessage);
    (void)dao_json_arr_push(pstIssues, pstRow);
  }
  dao_jset_bool(pstOut, "ok", (0u == stRep.uErrors) ? DM_TRUE : DM_FALSE);
  dao_jset_int(pstOut, "files", (int64)stRep.uFiles);
  dao_jset_int(pstOut, "cards", (int64)stRep.uCards);
  dao_jset_int(pstOut, "legacy_cards", (int64)stRep.uLegacyCards);
  dao_jset_int(pstOut, "errors", (int64)stRep.uErrors);
  dao_jset_int(pstOut, "warnings", (int64)stRep.uWarns);
  dao_jset_int(pstOut, "import_todo", (int64)stRep.uImports);
  dao_jset_int(pstOut, "infos", (int64)stRep.uInfos);
  dao_jset_int(pstOut, "missed", (int64)stRep.uMissed);
  (void)dao_json_obj_set(pstOut, "issues", pstIssues);
  dao_jset_sv(pstOut, "records_bad_lines", &pstC->pstState->stBadLines);
  dao_check_report_free(&stRep);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}
