/**
 ******************************************************************************
 * @file    dao_model_eval.c
 * @author  dao
 * @version 0.2.1
 * @brief   「模型 × 岗位」能力体检打分表（DAO-031 + 共识 #15/#16）。
 *          仅产出可核验体检数据供用户拍板，差模型标 REPORT_MODEL_WEAK_TO_USER，
 *          严禁引擎或 AI 私自切换模型。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <ctype.h>  /* isspace / tolower */
#include <stdio.h>  /* snprintf */
#include <string.h> /* strcmp / memset / memcpy / memcmp / strlen */

void dao_model_name_normalize(dm_in const char *pcRaw, dm_out char *pcOut, dm_in size_t uCap)
{
  const char *pcStart = pcRaw;
  const char *pcEnd = NULL;
  const char *pcSlash = NULL;
  const char *pcCur = NULL;
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if ((NULL == pcOut) || (0u == uCap))
  {
    return;
  }
  pcOut[0] = '\0';
  if (NULL == pcStart)
  {
    (void)snprintf(pcOut, uCap, "unknown");
    return;
  }
  while (('\0' != *pcStart) && (0 != isspace((unsigned char)*pcStart)))
  {
    pcStart++;
  }
  pcEnd = pcStart + strlen(pcStart);
  while ((pcEnd > pcStart) && (0 != isspace((unsigned char)pcEnd[-1])))
  {
    pcEnd--;
  }
  for (pcCur = pcStart; pcCur < pcEnd; pcCur++)
  {
    if ('/' == *pcCur)
    {
      pcSlash = pcCur;
    }
  }
  if (NULL != pcSlash)
  {
    pcStart = pcSlash + 1;
    while ((pcStart < pcEnd) && (0 != isspace((unsigned char)*pcStart)))
    {
      pcStart++;
    }
  }
  uLen = (pcEnd > pcStart) ? (size_t)(pcEnd - pcStart) : 0u;
  if (0u == uLen)
  {
    (void)snprintf(pcOut, uCap, "unknown");
    return;
  }
  if (uLen >= uCap)
  {
    uLen = uCap - 1u;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char u8Ch = (unsigned char)pcStart[uIdx];
    pcOut[uIdx] = (char)((u8Ch >= 'A' && u8Ch <= 'Z') ? (u8Ch + ('a' - 'A')) : u8Ch);
  }
  pcOut[uLen] = '\0';
  return;
}

typedef struct dao__model_row
{
  char acModel[64];
  char acRole[64];
  size_t uTotalTasks;
  size_t uFinishedTasks;
  size_t uGreenTasks;
  size_t uGreenPassed;
  size_t uMismatches;
  size_t uReworkTotal;
  double dGreenScoreSum;
  double dAllScoreSum;
} dao__model_row_st;

static const dao_trace_snapshot_st *dao__find_task_trace(dm_in const dao_state_st *pstSt,
                                                         dm_in const char *pcTaskId)
{
  const dao_trace_snapshot_st *pstBest = NULL;
  size_t uIdx = 0u;

  if ((NULL == pstSt) || (NULL == pcTaskId))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstSt->uTracesLen; uIdx++)
  {
    const dao_trace_snapshot_st *pstTr = &pstSt->pstTraces[uIdx];
    if ((NULL != pstTr->pcTask) && (0 == strcmp(pstTr->pcTask, pcTaskId)))
    {
      pstBest = pstTr;
    }
  }
  return pstBest;
}

static bool_t dao__task_passed(dm_in const dao_state_st *pstSt, dm_in const dao_task_st *pstT)
{
  size_t uIdx = 0u;
  bool_t bHasRev = DM_FALSE;

  for (uIdx = 0u; uIdx < pstSt->uReviewsLen; uIdx++)
  {
    const dao_review_st *pstR = &pstSt->pstReviews[uIdx];
    if ((NULL != pstR->pcTask) && (0 == strcmp(pstR->pcTask, pstT->pcId)))
    {
      bHasRev = DM_TRUE;
      if (DM_FALSE == pstR->bPass)
      {
        return DM_FALSE;
      }
    }
  }
  if (DM_TRUE == bHasRev)
  {
    return DM_TRUE;
  }
  if (DM_TRUE == pstT->bHasBackfill)
  {
    if ((NULL != pstT->stBackfill.pcAchieved) &&
        (0 == strcmp(pstT->stBackfill.pcAchieved, "\xe6\xb2\xa1\xe8\xbe\xbe\xe5\x88\xb0")))
    {
      return DM_FALSE;
    }
    if ((pstT->stBackfill.u8Effect > 0u) && (pstT->stBackfill.u8Effect <= 3u))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static size_t dao__count_reworks_of(dm_in const dao_state_st *pstSt, dm_in const char *pcTaskId)
{
  size_t uCnt = 0u;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstSt->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstSt->pstTasks[uIdx];
    if ((NULL != pstT->pcReworkOf) && (0 == strcmp(pstT->pcReworkOf, pcTaskId)))
    {
      uCnt++;
    }
  }
  return uCnt;
}

static dao__model_row_st *dao__find_or_add_row(dm_io dao__model_row_st **ppstRows,
                                               dm_io size_t *puLen, dm_io size_t *puCap,
                                               dm_in const char *pcModel, dm_in const char *pcRole)
{
  size_t uIdx = 0u;
  dao__model_row_st *pstRow = NULL;

  for (uIdx = 0u; uIdx < *puLen; uIdx++)
  {
    if ((0 == strcmp((*ppstRows)[uIdx].acModel, pcModel)) &&
        (0 == strcmp((*ppstRows)[uIdx].acRole, pcRole)))
    {
      return &(*ppstRows)[uIdx];
    }
  }
  if ((*puLen == *puCap) &&
      (DM_FALSE == dao_st_grow_array((void **)ppstRows, puCap, sizeof(dao__model_row_st))))
  {
    return NULL;
  }
  pstRow = &(*ppstRows)[(*puLen)++];
  memset(pstRow, 0, sizeof(*pstRow));
  (void)snprintf(pstRow->acModel, sizeof(pstRow->acModel), "%s", pcModel);
  (void)snprintf(pstRow->acRole, sizeof(pstRow->acRole), "%s", pcRole);
  return pstRow;
}

static bool_t dao__is_utf8_ideographic_space(dm_in const char *pcStr)
{
  return ((0xE3u == (unsigned char)pcStr[0]) && (0x80u == (unsigned char)pcStr[1]) &&
          (0x80u == (unsigned char)pcStr[2]))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__is_role_delim(dm_in const char *pcStr)
{
  unsigned char u8Ch = (unsigned char)pcStr[0];

  if (('\0' == pcStr[0]) || ('.' == pcStr[0]) || ('/' == pcStr[0]) || ('(' == pcStr[0]) ||
      (0 != isspace(u8Ch)))
  {
    return DM_TRUE;
  }
  if ((0xC2u == u8Ch) && (0xB7u == (unsigned char)pcStr[1])) /* UTF-8 '·' */
  {
    return DM_TRUE;
  }
  if ((0xEFu == u8Ch) && (0xBCu == (unsigned char)pcStr[1]) &&
      (0x88u == (unsigned char)pcStr[2])) /* UTF-8 '（' */
  {
    return DM_TRUE;
  }
  if (DM_TRUE == dao__is_utf8_ideographic_space(pcStr))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static void dao__normalize_role_class(dm_in const char *pcRaw, dm_out char *pcOut,
                                      dm_in size_t uCap)
{
  const char *pcCur = pcRaw;
  const char *pcStart = NULL;
  const char *pcEnd = NULL;
  size_t uLen = 0u;

  if ((NULL == pcOut) || (0u == uCap))
  {
    return;
  }
  pcOut[0] = '\0';
  if (NULL == pcCur)
  {
    (void)snprintf(pcOut, uCap, "unknown");
    return;
  }
  while ('\0' != *pcCur)
  {
    if (0 != isspace((unsigned char)*pcCur))
    {
      pcCur++;
    }
    else if (DM_TRUE == dao__is_utf8_ideographic_space(pcCur))
    {
      pcCur += 3;
    }
    else
    {
      break;
    }
  }
  pcStart = pcCur;
  pcEnd = pcStart;
  while (('\0' != *pcEnd) && (DM_FALSE == dao__is_role_delim(pcEnd)))
  {
    pcEnd++;
  }
  while ((pcEnd > pcStart) && (0 != isspace((unsigned char)pcEnd[-1])))
  {
    pcEnd--;
  }
  uLen = (size_t)(pcEnd - pcStart);
  if (0u == uLen)
  {
    (void)snprintf(pcOut, uCap, "unknown");
    return;
  }
  if (uLen >= uCap)
  {
    uLen = uCap - 1u;
  }
  memcpy(pcOut, pcStart, uLen);
  pcOut[uLen] = '\0';
  dao_utf8_trim_tail(pcOut);
  if ('\0' == pcOut[0])
  {
    (void)snprintf(pcOut, uCap, "unknown");
  }
  return;
}

static bool_t dao__role_filter_match(dm_in const char *pcRole, dm_in const char *pcFilter)
{
  size_t uFLen = 0u;

  if ((NULL == pcFilter) || ('\0' == pcFilter[0]))
  {
    return DM_TRUE;
  }
  if (NULL == pcRole)
  {
    return DM_FALSE;
  }
  if (0 == strcmp(pcRole, pcFilter))
  {
    return DM_TRUE;
  }
  uFLen = strlen(pcFilter);
  if ((0 == strncmp(pcRole, pcFilter, uFLen)) &&
      ((DM_TRUE == dao__is_role_delim(pcRole + uFLen)) || ('-' == pcRole[uFLen])))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

dao_err_code_et dao_model_stats_build_json(dm_io dao_call_ctx_st *pstC,
                                           dm_in const char *pcFilterModel,
                                           dm_in const char *pcFilterRole,
                                           dm_out dao_json_st **ppstOut,
                                           dm_out dao_error_st *pstErr)
{
  char acFilterModel[64];
  bool_t bHasFilterModel = ((NULL != pcFilterModel) && ('\0' != pcFilterModel[0])) ? DM_TRUE
                                                                                   : DM_FALSE;
  const dao_cfg_model_eval_st *pstMe = &pstC->pstCfg->stModelEval;
  dao__model_row_st *pstRows = NULL;
  size_t uRowsLen = 0u;
  size_t uRowsCap = 0u;
  size_t uIdx = 0u;
  size_t uWeakAlerts = 0u;
  dao_json_st *pstOut = dao_json_new_obj();
  dao_json_st *pstItems = dao_json_new_arr();
  double dPrior = (pstMe->dPrior > 0.0) ? pstMe->dPrior : 75.0;
  uint32 u32MinGreen = (pstMe->u32MinGreenTasks > 0u) ? pstMe->u32MinGreenTasks : 3u;
  double dWeakPass = (pstMe->dWeakPassRate > 0.0) ? pstMe->dWeakPassRate : 0.60;
  double dWeakMis = (pstMe->dWeakMismatchRate > 0.0) ? pstMe->dWeakMismatchRate : 0.35;
  double dWeakScore = (pstMe->dWeakScore > 0.0) ? pstMe->dWeakScore : 55.0;

  *ppstOut = NULL;
  if ((NULL == pstOut) || (NULL == pstItems))
  {
    dao_json_free(pstOut);
    dao_json_free(pstItems);
    return dao_err_set(pstErr, DAO_ERR_IO, "out of memory building model_stats");
  }
  acFilterModel[0] = '\0';
  if (DM_TRUE == bHasFilterModel)
  {
    dao_model_name_normalize(pcFilterModel, acFilterModel, sizeof(acFilterModel));
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    const dao_trace_snapshot_st *pstTr = dao__find_task_trace(pstC->pstState, pstT->pcId);
    const char *pcModel = NULL;
    char acNormModel[64];
    const char *pcRawRole = NULL;
    char acRoleClass[64];
    dao__model_row_st *pstRow = NULL;
    uint32 u32Comp = pstT->stUsage.u32CompactCount;
    uint64 u64Peak = pstT->stUsage.u64PeakContext;
    dao_ctx_zone_et eZone = DAO_ZONE_GREEN;

    if (NULL != pstT->pcAbandoned)
    {
      continue;
    }
    if ((NULL != pstT->pcModel) && ('\0' != pstT->pcModel[0]))
    {
      pcModel = pstT->pcModel;
    }
    else if ('\0' != pstT->stUsage.acModel[0])
    {
      pcModel = pstT->stUsage.acModel;
    }
    else if ((NULL != pstTr) && (NULL != pstTr->pcModel) && ('\0' != pstTr->pcModel[0]))
    {
      pcModel = pstTr->pcModel;
    }
    else
    {
      pcModel = "unknown";
    }
    dao_model_name_normalize(pcModel, acNormModel, sizeof(acNormModel));
    pcRawRole = ((NULL != pstT->pcPost) && ('\0' != pstT->pcPost[0])) ? pstT->pcPost : "unknown";
    dao__normalize_role_class(pcRawRole, acRoleClass, sizeof(acRoleClass));
    if ((DM_TRUE == bHasFilterModel) && (0 != strcmp(acNormModel, acFilterModel)))
    {
      continue;
    }
    if ((DM_FALSE == dao__role_filter_match(pcRawRole, pcFilterRole)) &&
        (DM_FALSE == dao__role_filter_match(acRoleClass, pcFilterRole)))
    {
      continue;
    }
    pstRow = dao__find_or_add_row(&pstRows, &uRowsLen, &uRowsCap, acNormModel, acRoleClass);
    if (NULL == pstRow)
    {
      dao_mem_free(pstRows);
      dao_json_free(pstItems);
      dao_json_free(pstOut);
      return dao_err_set(pstErr, DAO_ERR_IO, "out of memory growing model_stats rows");
    }
    pstRow->uTotalTasks++;
    if (DM_FALSE == pstT->bHasFinish)
    {
      continue;
    }
    if (NULL != pstTr)
    {
      if (pstTr->u32CompactCount > u32Comp)
      {
        u32Comp = pstTr->u32CompactCount;
      }
      if (pstTr->u64PeakContext > u64Peak)
      {
        u64Peak = pstTr->u64PeakContext;
      }
    }
    eZone = dao_probe_eval_zone(u32Comp, u64Peak, &pstC->pstCfg->stCtxHealth);
    {
      bool_t bPass = dao__task_passed(pstC->pstState, pstT);
      bool_t bMis = ((NULL != pstTr) && (DM_TRUE == pstTr->bMismatch)) ? DM_TRUE : DM_FALSE;
      size_t uRew = dao__count_reworks_of(pstC->pstState, pstT->pcId);
      double dTaskScore = (DM_TRUE == bPass) ? 100.0 : 20.0;
      double dRewPen = (double)uRew * 15.0;

      if (DM_TRUE == bMis)
      {
        dTaskScore -= 30.0;
        pstRow->uMismatches++;
      }
      if (dRewPen > 30.0)
      {
        dRewPen = 30.0;
      }
      dTaskScore -= dRewPen;
      if (dTaskScore < 0.0)
      {
        dTaskScore = 0.0;
      }
      pstRow->uFinishedTasks++;
      pstRow->uReworkTotal += uRew;
      pstRow->dAllScoreSum += dTaskScore;
      if (DAO_ZONE_GREEN == eZone)
      {
        pstRow->uGreenTasks++;
        if (DM_TRUE == bPass)
        {
          pstRow->uGreenPassed++;
        }
        pstRow->dGreenScoreSum += dTaskScore;
      }
    }
  }

  for (uIdx = 0u; uIdx < uRowsLen; uIdx++)
  {
    const dao__model_row_st *pstR = &pstRows[uIdx];
    double dGreenPass = (pstR->uGreenTasks > 0u)
                            ? ((double)pstR->uGreenPassed / (double)pstR->uGreenTasks)
                            : 1.0;
    double dMisRate = (pstR->uFinishedTasks > 0u)
                          ? ((double)pstR->uMismatches / (double)pstR->uFinishedTasks)
                          : 0.0;
    double dAvgRew = (pstR->uFinishedTasks > 0u)
                         ? ((double)pstR->uReworkTotal / (double)pstR->uFinishedTasks)
                         : 0.0;
    double dScore = dPrior;
    const char *pcStatus = "\xe9\x9c\x80\xe8\xa7\x82\xe5\xaf\x9f"; /* 需观察 */
    const char *pcFlag = NULL;
    const char *pcAction = "observe";
    dao_json_st *pstItem = dao_json_new_obj();
    if (NULL == pstItem)
    {
      dao_mem_free(pstRows);
      dao_json_free(pstItems);
      dao_json_free(pstOut);
      return dao_err_set(pstErr, DAO_ERR_IO, "out of memory building model_stats item");
    }

    if (pstR->uGreenTasks > 0u)
    {
      dScore = (3.0 * dPrior + pstR->dGreenScoreSum) / (3.0 + (double)pstR->uGreenTasks);
    }
    else if (pstR->uFinishedTasks > 0u)
    {
      dScore = (3.0 * dPrior + pstR->dAllScoreSum) / (3.0 + (double)pstR->uFinishedTasks);
    }
    if (pstR->uGreenTasks >= (size_t)u32MinGreen)
    {
      if ((dGreenPass < dWeakPass) || (dMisRate > dWeakMis) || (dScore < dWeakScore))
      {
        pcStatus = "\xe5\xbb\xba\xe8\xae\xae\xe4\xb8\x8a\xe6\x8a\xa5\xe7\x94\xa8\xe6\x88\xb7"
                   "\xe8\xaf\x84\xe4\xbc\xb0\xe6\x8d\xa2\xe6\xa8\xa1";
        pcFlag = "REPORT_MODEL_WEAK_TO_USER";
        pcAction = "report_to_user_only";
        uWeakAlerts++;
      }
      else
      {
        pcStatus = "\xe8\xa1\xa8\xe7\x8e\xb0\xe7\xa8\xb3\xe5\xae\x9a"; /* 表现稳定 */
        pcAction = "keep";
      }
    }
    if ((DAO_ERR_OK != dao_brief_set_str(pstItem, "model", pstR->acModel)) ||
        (DAO_ERR_OK != dao_brief_set_str(pstItem, "role", pstR->acRole)) ||
        (DAO_ERR_OK != dao_brief_set_int(pstItem, "total_tasks", (int64)pstR->uTotalTasks)) ||
        (DAO_ERR_OK != dao_brief_set_int(pstItem, "finished_tasks", (int64)pstR->uFinishedTasks)) ||
        (DAO_ERR_OK != dao_brief_set_int(pstItem, "green_zone_tasks", (int64)pstR->uGreenTasks)) ||
        (DAO_ERR_OK != dao_brief_set_num(pstItem, "green_pass_rate", dGreenPass)) ||
        (DAO_ERR_OK != dao_brief_set_num(pstItem, "mismatch_rate", dMisRate)) ||
        (DAO_ERR_OK != dao_brief_set_num(pstItem, "avg_rework_rounds", dAvgRew)) ||
        (DAO_ERR_OK != dao_brief_set_num(pstItem, "score", dScore)) ||
        (DAO_ERR_OK != dao_brief_set_str(pstItem, "status", pcStatus)) ||
        (DAO_ERR_OK != dao_brief_set_opt_str(pstItem, "flag", pcFlag)) ||
        (DAO_ERR_OK != dao_brief_set_str(pstItem, "action", pcAction)))
    {
      dao_json_free(pstItem);
      dao_mem_free(pstRows);
      dao_json_free(pstItems);
      dao_json_free(pstOut);
      return dao_err_set(pstErr, DAO_ERR_IO, "failed populating model_stats item");
    }
    if (DAO_ERR_OK != dao_brief_attach_arr(pstItems, pstItem))
    {
      dao_mem_free(pstRows);
      dao_json_free(pstItems);
      dao_json_free(pstOut);
      return dao_err_set(pstErr, DAO_ERR_IO, "failed appending model_stats item");
    }
  }
  dao_mem_free(pstRows);

  if ((DAO_ERR_OK != dao_brief_set_str(pstOut, "policy", "report_to_user_only_never_auto_switch")) ||
      (DAO_ERR_OK != dao_brief_set_int(pstOut, "total_pairs", (int64)uRowsLen)) ||
      (DAO_ERR_OK != dao_brief_set_int(pstOut, "weak_alerts", (int64)uWeakAlerts)))
  {
    dao_json_free(pstItems);
    dao_json_free(pstOut);
    return dao_err_set(pstErr, DAO_ERR_IO, "failed populating model_stats root fields");
  }
  if (DAO_ERR_OK != dao_brief_attach_obj(pstOut, "items", pstItems))
  {
    dao_json_free(pstOut);
    return dao_err_set(pstErr, DAO_ERR_IO, "failed attaching model_stats items");
  }
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_model_stats(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                    dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcFilterModel = dao_arg_opt_str(pstArgs, "model");
  const char *pcFilterRole = dao_arg_opt_str(pstArgs, "role");
  return dao_model_stats_build_json(pstC, pcFilterModel, pcFilterRole, ppstOut, pstErr);
}
