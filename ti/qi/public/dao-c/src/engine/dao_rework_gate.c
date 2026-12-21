/**
 ******************************************************************************
 * @file    dao_rework_gate.c
 * @author  dao
 * @version 0.2.1
 * @brief   DAO-097 引擎层防绕过 max_rework_rounds 双关口、熔断信号与 S-* 单轮升级放行。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <ctype.h>  /* isalpha */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* qsort */
#include <string.h> /* strcmp / strncmp / strlen / memset */

/* ==========================================================================
 * 路径归一化与 3 级等价匹配（P1 精确 / P2 abs-vs-rel 后缀 / P3 abs-vs-abs >=3 段）
 * ========================================================================== */

static int dao__rw_path_cmp(dm_in const char *pcA, dm_in const char *pcB)
{
#ifdef _WIN32
  return dao_strcasecmp(pcA, pcB);
#else
  return strcmp(pcA, pcB);
#endif
}

static int dao__rw_path_ncmp(dm_in const char *pcA, dm_in const char *pcB, dm_in size_t uLen)
{
#ifdef _WIN32
  return dao_strncasecmp(pcA, pcB, uLen);
#else
  return strncmp(pcA, pcB, uLen);
#endif
}

static bool_t dao__rw_path_is_abs(dm_in const char *pcP)
{
  if ((NULL == pcP) || ('\0' == pcP[0]))
  {
    return DM_FALSE;
  }
  if ('/' == pcP[0])
  {
    return DM_TRUE;
  }
  if ((0 != isalpha((unsigned char)pcP[0])) && (':' == pcP[1]) && ('/' == pcP[2]))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static void dao__rw_norm_raw(dm_in const char *pcPath, dm_io dao_sb_st *pstOut)
{
  dao_sb_st stTmp;
  size_t uIdx = 0u;
  size_t uStart = 0u;
  bool_t bPrevSlash = DM_FALSE;

  dao_sb_clear(pstOut);
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return;
  }
  dao_sb_init(&stTmp);
  for (uIdx = 0u; '\0' != pcPath[uIdx]; uIdx++)
  {
    char cCh = ('\\' == pcPath[uIdx]) ? '/' : pcPath[uIdx];
    if ('/' == cCh)
    {
      if (DM_TRUE == bPrevSlash)
      {
        continue;
      }
      bPrevSlash = DM_TRUE;
    }
    else
    {
      bPrevSlash = DM_FALSE;
    }
    (void)dao_sb_append_ch(&stTmp, cCh);
  }
  while ((uStart + 2u <= stTmp.uLen) && ('.' == stTmp.pcData[uStart]) &&
         ('/' == stTmp.pcData[uStart + 1u]))
  {
    uStart += 2u;
  }
  {
    size_t uEnd = stTmp.uLen;
    while ((uEnd > uStart + 1u) && ('/' == stTmp.pcData[uEnd - 1u]))
    {
      if ((uEnd - uStart == 3u) && (0 != isalpha((unsigned char)stTmp.pcData[uStart])) &&
          (':' == stTmp.pcData[uStart + 1u]))
      {
        break;
      }
      uEnd--;
    }
    if (uEnd > uStart)
    {
      (void)dao_sb_append_n(pstOut, stTmp.pcData + uStart, uEnd - uStart);
    }
  }
  dao_sb_free(&stTmp);
  return;
}

static void dao__rw_strip_base(dm_io dao_sb_st *pstPath, dm_in const char *pcBase)
{
  dao_sb_st stBase;

  if ((NULL == pcBase) || ('\0' == pcBase[0]) || (0u == pstPath->uLen))
  {
    return;
  }
  dao_sb_init(&stBase);
  dao__rw_norm_raw(pcBase, &stBase);
  if ((stBase.uLen > 0u) && (pstPath->uLen > stBase.uLen + 1u) &&
      (0 == dao__rw_path_ncmp(pstPath->pcData, stBase.pcData, stBase.uLen)) &&
      ('/' == pstPath->pcData[stBase.uLen]))
  {
    dao_sb_st stRel;
    dao_sb_init(&stRel);
    dao__rw_norm_raw(pstPath->pcData + stBase.uLen + 1u, &stRel);
    dao_sb_clear(pstPath);
    (void)dao_sb_append_n(pstPath, stRel.pcData, stRel.uLen);
    dao_sb_free(&stRel);
  }
  dao_sb_free(&stBase);
  return;
}

static void dao__rw_norm_path(dm_in const char *pcPath, dm_in const char *pcRoot,
                              dm_in const char *pcWorkCwd, dm_io dao_sb_st *pstOut)
{
  dao__rw_norm_raw(pcPath, pstOut);
  if ((NULL != pcWorkCwd) && ('\0' != pcWorkCwd[0]))
  {
    dao__rw_strip_base(pstOut, pcWorkCwd);
  }
  if ((NULL != pcRoot) && ('\0' != pcRoot[0]))
  {
    dao__rw_strip_base(pstOut, pcRoot);
  }
  return;
}

static bool_t dao__rw_path_equal(dm_in const char *pcA, dm_in const char *pcB)
{
  bool_t bAbsA = DM_FALSE;
  bool_t bAbsB = DM_FALSE;

  if ((NULL == pcA) || (NULL == pcB) || ('\0' == pcA[0]) || ('\0' == pcB[0]))
  {
    return DM_FALSE;
  }
  /* Rule P1: exact match */
  if (0 == dao__rw_path_cmp(pcA, pcB))
  {
    return DM_TRUE;
  }
  bAbsA = dao__rw_path_is_abs(pcA);
  bAbsB = dao__rw_path_is_abs(pcB);
  /* Rule P2: abs vs rel slash-boundary suffix */
  if (bAbsA != bAbsB)
  {
    const char *pcAbs = (DM_TRUE == bAbsA) ? pcA : pcB;
    const char *pcRel = (DM_TRUE == bAbsA) ? pcB : pcA;
    size_t uAbsLen = strlen(pcAbs);
    size_t uRelLen = strlen(pcRel);
    if ((uRelLen > 0u) && (uAbsLen > uRelLen) && ('/' == pcAbs[uAbsLen - uRelLen - 1u]) &&
        (0 == dao__rw_path_cmp(pcAbs + (uAbsLen - uRelLen), pcRel)))
    {
      return DM_TRUE;
    }
    return DM_FALSE;
  }
  /* Rule P3: abs vs abs trailing >= 3 identical path segments */
  if ((DM_TRUE == bAbsA) && (DM_TRUE == bAbsB))
  {
    size_t uEndA = strlen(pcA);
    size_t uEndB = strlen(pcB);
    size_t uMatchSegs = 0u;
    while ((uEndA > 0u) && (uEndB > 0u))
    {
      size_t uStartA = uEndA;
      size_t uStartB = uEndB;
      size_t uLenA = 0u;
      size_t uLenB = 0u;
      while ((uStartA > 0u) && ('/' != pcA[uStartA - 1u]))
      {
        uStartA--;
      }
      while ((uStartB > 0u) && ('/' != pcB[uStartB - 1u]))
      {
        uStartB--;
      }
      uLenA = uEndA - uStartA;
      uLenB = uEndB - uStartB;
      if ((0u == uLenA) || (0u == uLenB))
      {
        break;
      }
      if (((2u == uLenA) && (':' == pcA[uStartA + 1u])) ||
          ((2u == uLenB) && (':' == pcB[uStartB + 1u])))
      {
        break;
      }
      if ((uLenA != uLenB) || (0 != dao__rw_path_ncmp(pcA + uStartA, pcB + uStartB, uLenA)))
      {
        break;
      }
      uMatchSegs++;
      if (uMatchSegs >= 3u)
      {
        return DM_TRUE;
      }
      if ((0u == uStartA) || (0u == uStartB))
      {
        break;
      }
      uEndA = uStartA - 1u;
      uEndB = uStartB - 1u;
    }
  }
  return DM_FALSE;
}

static void dao__rw_sv_push_norm_uniq(dm_io dao_sv_st *pstSv, dm_in const char *pcRaw,
                                      dm_in const char *pcRoot, dm_in const char *pcWorkCwd)
{
  dao_sb_st stNorm;
  size_t uIdx = 0u;

  if ((NULL == pcRaw) || ('\0' == pcRaw[0]))
  {
    return;
  }
  dao_sb_init(&stNorm);
  dao__rw_norm_path(pcRaw, pcRoot, pcWorkCwd, &stNorm);
  if (stNorm.uLen > 0u)
  {
    bool_t bDup = DM_FALSE;
    for (uIdx = 0u; uIdx < pstSv->uLen; uIdx++)
    {
      if (DM_TRUE == dao__rw_path_equal(pstSv->ppcItems[uIdx], stNorm.pcData))
      {
        bDup = DM_TRUE;
        break;
      }
    }
    if (DM_FALSE == bDup)
    {
      (void)dao_sv_push(pstSv, stNorm.pcData);
    }
  }
  dao_sb_free(&stNorm);
  return;
}

static void dao__rw_collect_sv(dm_in const dao_sv_st *pstSrc, dm_in const char *pcRoot,
                               dm_in const char *pcWorkCwd, dm_io dao_sv_st *pstDst)
{
  size_t uIdx = 0u;

  if (NULL == pstSrc)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstSrc->uLen; uIdx++)
  {
    dao__rw_sv_push_norm_uniq(pstDst, pstSrc->ppcItems[uIdx], pcRoot, pcWorkCwd);
  }
  return;
}

static void dao__rw_collect_task_paths(dm_in const dao_task_st *pstTask, dm_in bool_t bArts,
                                       dm_in bool_t bOuts, dm_in const char *pcRoot,
                                       dm_io dao_sv_st *pstDst)
{
  size_t uIdx = 0u;

  if (NULL == pstTask)
  {
    return;
  }
  if (DM_TRUE == bArts)
  {
    for (uIdx = 0u; uIdx < pstTask->stDesignArtifacts.uLen; uIdx++)
    {
      dao__rw_sv_push_norm_uniq(pstDst, pstTask->stDesignArtifacts.ppcItems[uIdx], pcRoot, NULL);
    }
  }
  if ((DM_TRUE == bOuts) && (DM_TRUE == pstTask->bHasFinish))
  {
    for (uIdx = 0u; uIdx < pstTask->stFinish.uOutputsLen; uIdx++)
    {
      dao__rw_sv_push_norm_uniq(pstDst, pstTask->stFinish.pstOutputs[uIdx].pcPath, pcRoot, NULL);
    }
  }
  return;
}

static double dao__rw_overlap_coeff(dm_in const dao_sv_st *pstA, dm_in const dao_sv_st *pstB)
{
  size_t uI = 0u;
  size_t uJ = 0u;
  size_t uMatch = 0u;
  size_t uMin = 0u;

  if ((NULL == pstA) || (NULL == pstB) || (0u == pstA->uLen) || (0u == pstB->uLen))
  {
    return 0.0;
  }
  for (uI = 0u; uI < pstA->uLen; uI++)
  {
    for (uJ = 0u; uJ < pstB->uLen; uJ++)
    {
      if (DM_TRUE == dao__rw_path_equal(pstA->ppcItems[uI], pstB->ppcItems[uJ]))
      {
        uMatch++;
        break;
      }
    }
  }
  uMin = (pstA->uLen < pstB->uLen) ? pstA->uLen : pstB->uLen;
  if (uMatch > uMin)
  {
    uMatch = uMin;
  }
  return (double)uMatch / (double)uMin;
}

/* ==========================================================================
 * 辅助：期次/阶段匹配、同根树、评价严重度与最新评价查询
 * ========================================================================== */

static bool_t dao__rw_str_eq_opt(dm_in const char *pcA, dm_in const char *pcB)
{
  const char *pcNa = ((NULL != pcA) && ('\0' != pcA[0])) ? pcA : "";
  const char *pcNb = ((NULL != pcB) && ('\0' != pcB[0])) ? pcB : "";
  return (0 == strcmp(pcNa, pcNb)) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__rw_task_same_ep_stage(dm_in const dao_task_st *pstT, dm_in const char *pcEp,
                                         dm_in const char *pcStage)
{
  if (NULL == pstT)
  {
    return DM_FALSE;
  }
  return ((DM_TRUE == dao__rw_str_eq_opt(pstT->pcEpisode, pcEp)) &&
          (DM_TRUE == dao__rw_str_eq_opt(pstT->pcStage, pcStage)))
             ? DM_TRUE
             : DM_FALSE;
}

static const char *dao__rw_root_id(dm_in const dao_state_st *pstState,
                                   dm_in const dao_task_st *pstTask)
{
  const dao_task_st *pstCur = pstTask;
  size_t uHops = 0u;

  if (NULL == pstCur)
  {
    return NULL;
  }
  while ((NULL != pstCur->pcReworkOf) && ('\0' != pstCur->pcReworkOf[0]) && (uHops < 64u))
  {
    const dao_task_st *pstPar = dao_state_find_task(pstState, pstCur->pcReworkOf);
    if ((NULL == pstPar) || (pstPar == pstCur))
    {
      break;
    }
    pstCur = pstPar;
    uHops++;
  }
  return pstCur->pcId;
}

static dao_prob_level_et dao__rw_review_severity(dm_in const dao_review_st *pstR,
                                                 dm_in const dao_config_st *pstCfg)
{
  bool_t bFoundAns = DM_FALSE;
  dao_prob_level_et eMax = DAO_PROB_SMALL;
  size_t uIdx = 0u;

  if (NULL == pstR)
  {
    return DAO_PROB_NONE;
  }
  if (DM_TRUE == pstR->bSevere)
  {
    return DAO_PROB_SEVERE;
  }
  if ((DM_TRUE == pstR->bHasProblem) && (DM_TRUE == pstR->stProblem.bHasAnswers))
  {
    eMax = dao_prob_level_of(&pstR->stProblem.stAns, pstCfg);
    bFoundAns = DM_TRUE;
  }
  for (uIdx = 0u; uIdx < pstR->uExtraProblemsLen; uIdx++)
  {
    if (DM_TRUE == pstR->pstExtraProblems[uIdx].bHasAnswers)
    {
      dao_prob_level_et eLv = dao_prob_level_of(&pstR->pstExtraProblems[uIdx].stAns, pstCfg);
      if ((DM_FALSE == bFoundAns) || (eLv > eMax))
      {
        eMax = eLv;
        bFoundAns = DM_TRUE;
      }
    }
  }
  return (DM_TRUE == bFoundAns) ? eMax : DAO_PROB_MEDIUM;
}

static const dao_review_st *dao__rw_latest_review(dm_in const dao_state_st *pstState,
                                                  dm_in const char *pcTaskId,
                                                  dm_in uint64 u64BeforeSeq)
{
  const dao_review_st *pstBest = NULL;
  size_t uIdx = 0u;

  if ((NULL == pstState) || (NULL == pcTaskId) || ('\0' == pcTaskId[0]))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstState->uReviewsLen; uIdx++)
  {
    const dao_review_st *pstR = &pstState->pstReviews[uIdx];
    if ((NULL != pstR->pcTask) && (0 == strcmp(pstR->pcTask, pcTaskId)) &&
        (pstR->u64ReviewSeq <= u64BeforeSeq))
    {
      if ((NULL == pstBest) || (pstR->u64ReviewSeq >= pstBest->u64ReviewSeq))
      {
        pstBest = pstR;
      }
    }
  }
  return pstBest;
}

/* ==========================================================================
 * 因果连续失败轮次引擎（§3.3）
 * ========================================================================== */

typedef struct dao__rw_fail_item
{
  const dao_task_st *pstTask;
  uint64 u64FailSeq;
} dao__rw_fail_item_st;

typedef struct dao__rw_filter
{
  const char *pcEpisode;
  const char *pcStage;
  const char *pcActorName;
  bool_t bSameActorOnly;
  bool_t bCrossActorOnly;
  const char *pcRootId;
  bool_t bMatchOverlap;
  bool_t bUnionRootOrOverlap;
  bool_t bOldArts;
  bool_t bOldOuts;
  const dao_sv_st *pstTargetPaths;
  const char *pcExcludeTaskId;
  uint64 u64BeforeSeq;
} dao__rw_filter_st;

typedef struct dao__rw_causal_res
{
  uint32 u32Rounds;
  uint64 u64LastRoundFailSeq;
  uint64 u64LatestFailSeq;
  dao_sv_st stFailedTasks;
  dao_sv_st stLockedOutputs;
} dao__rw_causal_res_st;

static void dao__rw_causal_res_init(dm_out dao__rw_causal_res_st *pstR)
{
  memset(pstR, 0, sizeof(*pstR));
  dao_sv_init(&pstR->stFailedTasks);
  dao_sv_init(&pstR->stLockedOutputs);
  return;
}

static void dao__rw_causal_res_free(dm_io dao__rw_causal_res_st *pstR)
{
  dao_sv_free(&pstR->stFailedTasks);
  dao_sv_free(&pstR->stLockedOutputs);
  memset(pstR, 0, sizeof(*pstR));
  return;
}

static int dao__rw_cmp_fail_item(dm_in const void *pA, dm_in const void *pB)
{
  const dao__rw_fail_item_st *pstA = (const dao__rw_fail_item_st *)pA;
  const dao__rw_fail_item_st *pstB = (const dao__rw_fail_item_st *)pB;
  if (pstA->u64FailSeq < pstB->u64FailSeq)
  {
    return -1;
  }
  if (pstA->u64FailSeq > pstB->u64FailSeq)
  {
    return 1;
  }
  if (pstA->pstTask->u64StartSeq < pstB->pstTask->u64StartSeq)
  {
    return -1;
  }
  if (pstA->pstTask->u64StartSeq > pstB->pstTask->u64StartSeq)
  {
    return 1;
  }
  return 0;
}

static bool_t dao__rw_task_matches_filter(dm_in const dao_call_ctx_st *pstC,
                                          dm_in const dao_task_st *pstT,
                                          dm_in const dao__rw_filter_st *pstF)
{
  bool_t bRootHit = DM_FALSE;
  bool_t bOvHit = DM_FALSE;

  if ((NULL == pstT) || (NULL != pstT->pcAbandoned))
  {
    return DM_FALSE;
  }
  if ((NULL != pstF->pcExcludeTaskId) && (NULL != pstT->pcId) &&
      (0 == strcmp(pstT->pcId, pstF->pcExcludeTaskId)))
  {
    return DM_FALSE;
  }
  if ((NULL != pstF->pcRootId) && ('\0' != pstF->pcRootId[0]))
  {
    const char *pcTRoot = dao__rw_root_id(pstC->pstState, pstT);
    if ((NULL != pcTRoot) && (0 == strcmp(pcTRoot, pstF->pcRootId)))
    {
      bRootHit = DM_TRUE;
    }
    if (DM_FALSE == pstF->bUnionRootOrOverlap)
    {
      return bRootHit;
    }
  }
  if (DM_TRUE == bRootHit)
  {
    return DM_TRUE;
  }
  if (DM_TRUE == pstF->bMatchOverlap)
  {
    if (DM_FALSE == dao__rw_task_same_ep_stage(pstT, pstF->pcEpisode, pstF->pcStage))
    {
      return DM_FALSE;
    }
    if ((DM_TRUE == pstF->bSameActorOnly) &&
        (DM_FALSE == dao__rw_str_eq_opt(pstT->pcPost, pstF->pcActorName)))
    {
      return DM_FALSE;
    }
    if ((DM_TRUE == pstF->bCrossActorOnly) &&
        (DM_TRUE == dao__rw_str_eq_opt(pstT->pcPost, pstF->pcActorName)))
    {
      return DM_FALSE;
    }
    if ((NULL != pstF->pstTargetPaths) && (pstF->pstTargetPaths->uLen > 0u))
    {
      dao_sv_st stOldPaths;
      double dOv = 0.0;
      dao_sv_init(&stOldPaths);
      dao__rw_collect_task_paths(pstT, pstF->bOldArts, pstF->bOldOuts, pstC->pcRoot, &stOldPaths);
      dOv = dao__rw_overlap_coeff(pstF->pstTargetPaths, &stOldPaths);
      dao_sv_free(&stOldPaths);
      if (dOv >= (pstC->pstCfg->stGate.dReworkOverlapThreshold - 1e-9))
      {
        bOvHit = DM_TRUE;
      }
    }
  }
  return bOvHit;
}

static bool_t dao__rw_rework_in_earlier(dm_in const dao__rw_fail_item_st *pstItems,
                                        dm_in size_t uCurIdx, dm_in const char *pcReworkOf)
{
  size_t uJ = 0u;

  if ((NULL == pcReworkOf) || ('\0' == pcReworkOf[0]))
  {
    return DM_FALSE;
  }
  for (uJ = 0u; uJ < uCurIdx; uJ++)
  {
    if ((NULL != pstItems[uJ].pstTask->pcId) &&
        (0 == strcmp(pstItems[uJ].pstTask->pcId, pcReworkOf)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dao__rw_eval_causal(dm_in const dao_call_ctx_st *pstC,
                                dm_in const dao__rw_filter_st *pstF,
                                dm_io dao__rw_causal_res_st *pstOut)
{
  dao__rw_fail_item_st *pstFails = NULL;
  size_t uFailsLen = 0u;
  size_t uFailsCap = 0u;
  uint64 u64ResetSeq = 0u;
  size_t uIdx = 0u;

  dao__rw_causal_res_free(pstOut);
  dao__rw_causal_res_init(pstOut);
  if ((NULL == pstC) || (0u == pstC->pstCfg->stGate.u32MaxReworkRounds))
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    const dao_review_st *pstLatestR = NULL;

    if (DM_FALSE == dao__rw_task_matches_filter(pstC, pstT, pstF))
    {
      continue;
    }
    pstLatestR = dao__rw_latest_review(pstC->pstState, pstT->pcId, pstF->u64BeforeSeq);
    if (NULL == pstLatestR)
    {
      continue;
    }
    if (DM_TRUE == pstLatestR->bPass)
    {
      if (pstLatestR->u64ReviewSeq > u64ResetSeq)
      {
        u64ResetSeq = pstLatestR->u64ReviewSeq;
      }
      continue;
    }
    if (dao__rw_review_severity(pstLatestR, pstC->pstCfg) < DAO_PROB_MEDIUM)
    {
      continue;
    }
    if (uFailsLen == uFailsCap)
    {
      size_t uNewCap = (0u == uFailsCap) ? 8u : (uFailsCap * 2u);
      dao__rw_fail_item_st *pstNew = (dao__rw_fail_item_st *)dao_mem_realloc(
          pstFails, uNewCap * sizeof(dao__rw_fail_item_st), DAO_MEM_TAG_SERVICE);
      if (NULL == pstNew)
      {
        break;
      }
      pstFails = pstNew;
      uFailsCap = uNewCap;
    }
    pstFails[uFailsLen].pstTask = pstT;
    pstFails[uFailsLen].u64FailSeq = pstLatestR->u64ReviewSeq;
    uFailsLen++;
  }
  /* Filter out failures reset by a newer pass=true review */
  {
    size_t uKeep = 0u;
    for (uIdx = 0u; uIdx < uFailsLen; uIdx++)
    {
      if (pstFails[uIdx].u64FailSeq > u64ResetSeq)
      {
        pstFails[uKeep++] = pstFails[uIdx];
      }
    }
    uFailsLen = uKeep;
  }
  if (0u == uFailsLen)
  {
    dao_mem_free(pstFails);
    return;
  }
  qsort(pstFails, uFailsLen, sizeof(dao__rw_fail_item_st), dao__rw_cmp_fail_item);
  for (uIdx = 0u; uIdx < uFailsLen; uIdx++)
  {
    const dao_task_st *pstT = pstFails[uIdx].pstTask;
    uint64 u64FSeq = pstFails[uIdx].u64FailSeq;

    if (0u == pstOut->u32Rounds)
    {
      pstOut->u32Rounds = 1u;
      pstOut->u64LastRoundFailSeq = u64FSeq;
    }
    else if ((pstT->u64StartSeq > pstOut->u64LastRoundFailSeq) ||
             (DM_TRUE == dao__rw_rework_in_earlier(pstFails, uIdx, pstT->pcReworkOf)))
    {
      pstOut->u32Rounds++;
      pstOut->u64LastRoundFailSeq = u64FSeq;
    }
    else if (u64FSeq > pstOut->u64LastRoundFailSeq)
    {
      pstOut->u64LastRoundFailSeq = u64FSeq;
    }
    if (u64FSeq > pstOut->u64LatestFailSeq)
    {
      pstOut->u64LatestFailSeq = u64FSeq;
    }
    if ((NULL != pstT->pcId) && (DM_FALSE == dao_sv_contains(&pstOut->stFailedTasks, pstT->pcId)))
    {
      (void)dao_sv_push(&pstOut->stFailedTasks, pstT->pcId);
    }
    if (DM_TRUE == pstT->bHasFinish)
    {
      size_t uO = 0u;
      for (uO = 0u; uO < pstT->stFinish.uOutputsLen; uO++)
      {
        dao__rw_sv_push_norm_uniq(&pstOut->stLockedOutputs, pstT->stFinish.pstOutputs[uO].pcPath,
                                  pstC->pcRoot, NULL);
      }
    }
  }
  dao_mem_free(pstFails);
  return;
}

/* ==========================================================================
 * escalation_ref (S-*) 四重防伪单轮放行校验
 * ========================================================================== */

static dao_err_code_et dao__rw_validate_escalation_ref(dm_in const dao_call_ctx_st *pstC,
                                                       dm_in const char *pcEscRef,
                                                       dm_in const char *pcEpisode,
                                                       dm_in uint64 u64LatestFailSeq,
                                                       dm_out dao_error_st *pstErr)
{
  const dao_settled_st *pstS = NULL;

  if ((NULL == pcEscRef) || ('\0' == pcEscRef[0]))
  {
    return DAO_ERR_GATE;
  }
  pstS = dao_state_find_settled(pstC->pstState, pcEscRef);
  if (NULL == pstS)
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "ESCALATION_REF_INVALID: settled decision '%s' not found", pcEscRef);
    dao_err_set_hint(pstErr,
                     "record a user decision via: dao --role 总监 settled action=记录 scope=本期 "
                     "scope_value=<episode> content='...' quote='<user quote>'");
    return DAO_ERR_GATE;
  }
  if ((NULL != pstS->pcRevoked) && ('\0' != pstS->pcRevoked[0]))
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "ESCALATION_REF_INVALID: settled decision '%s' has been revoked", pcEscRef);
    return DAO_ERR_GATE;
  }
  if ((NULL == pstS->pcScope) || (0 != strcmp(pstS->pcScope, "\xe6\x9c\xac\xe6\x9c\x9f")) ||
      (DM_FALSE == dao_settled_covers(pstS, pcEpisode)))
  {
    (void)dao_err_set(
        pstErr, DAO_ERR_GATE,
        "ESCALATION_REF_INVALID: settled decision '%s' must have scope=本期 covering episode '%s'",
        pcEscRef, (NULL != pcEpisode) ? pcEpisode : "");
    return DAO_ERR_GATE;
  }
  if (pstS->u64RecordedSeq <= u64LatestFailSeq)
  {
    (void)dao_err_set(
        pstErr, DAO_ERR_GATE,
        "ESCALATION_REF_STALE: settled decision '%s' predates latest failed review (single-round "
        "token expired); record a new user decision before retrying",
        pcEscRef);
    dao_err_set_hint(pstErr,
                     "present A/B/C decision to user and record a fresh settled S-* with "
                     "action=记录 scope=本期");
    return DAO_ERR_GATE;
  }
  return DAO_ERR_OK;
}

static void dao__rw_join_sv(dm_in const dao_sv_st *pstSv, dm_io dao_sb_st *pstOut)
{
  size_t uIdx = 0u;

  dao_sb_clear(pstOut);
  for (uIdx = 0u; uIdx < pstSv->uLen; uIdx++)
  {
    if (uIdx > 0u)
    {
      (void)dao_sb_append(pstOut, ",");
    }
    (void)dao_sb_append(pstOut, pstSv->ppcItems[uIdx]);
  }
  return;
}

static void dao__rw_fill_eval_warn(dm_in const dao__rw_causal_res_st *pstRes, dm_in uint32 u32Max,
                                   dm_in bool_t bBreakerActive, dm_in const char *pcMsg,
                                   dm_io dao_rework_eval_st *pstEval)
{
  size_t uIdx = 0u;
  bool_t bUpgraded = ((DM_TRUE == bBreakerActive) && (DM_FALSE == pstEval->bCircuitBreakerActive))
                         ? DM_TRUE
                         : DM_FALSE;

  pstEval->bHasWarning = DM_TRUE;
  if (DM_TRUE == bBreakerActive)
  {
    pstEval->bCircuitBreakerActive = DM_TRUE;
  }
  if (pstRes->u32Rounds > pstEval->u32Rounds)
  {
    pstEval->u32Rounds = pstRes->u32Rounds;
  }
  pstEval->u32MaxRounds = u32Max;
  for (uIdx = 0u; uIdx < pstRes->stFailedTasks.uLen; uIdx++)
  {
    if (DM_FALSE == dao_sv_contains(&pstEval->stFailedTasks, pstRes->stFailedTasks.ppcItems[uIdx]))
    {
      (void)dao_sv_push(&pstEval->stFailedTasks, pstRes->stFailedTasks.ppcItems[uIdx]);
    }
  }
  for (uIdx = 0u; uIdx < pstRes->stLockedOutputs.uLen; uIdx++)
  {
    if (DM_FALSE ==
        dao_sv_contains(&pstEval->stLockedOutputs, pstRes->stLockedOutputs.ppcItems[uIdx]))
    {
      (void)dao_sv_push(&pstEval->stLockedOutputs, pstRes->stLockedOutputs.ppcItems[uIdx]);
    }
  }
  if ((NULL != pcMsg) && ('\0' != pcMsg[0]) &&
      ((0u == pstEval->stMessage.uLen) || (DM_TRUE == bUpgraded)))
  {
    dao_sb_clear(&pstEval->stMessage);
    (void)dao_sb_append(&pstEval->stMessage, pcMsg);
  }
  return;
}

/* ==========================================================================
 * 对外接口：释放 / 关口 1 (start-task) / 关口 2 (finish) / 关口 3 (review)
 * ========================================================================== */

void dao_rework_eval_free(dm_io dao_rework_eval_st *pstEval)
{
  if (NULL == pstEval)
  {
    return;
  }
  dao_sv_free(&pstEval->stFailedTasks);
  dao_sv_free(&pstEval->stLockedOutputs);
  dao_sb_free(&pstEval->stMessage);
  memset(pstEval, 0, sizeof(*pstEval));
  return;
}

static dao_err_code_et dao__rw_check_start_explicit(dm_in const dao_call_ctx_st *pstC,
                                                    dm_in const dao_rework_start_req_st *pstReq,
                                                    dm_out dao_error_st *pstErr)
{
  uint32 u32Max = pstC->pstCfg->stGate.u32MaxReworkRounds;
  const dao_task_st *pstFrom = pstReq->pstReworkFrom;
  const dao_review_st *pstFromLatest = NULL;
  dao_sv_st stFromPaths;
  dao__rw_filter_st stF;
  dao__rw_causal_res_st stRes;
  dao_err_code_et eRc = DAO_ERR_OK;

  pstFromLatest = dao__rw_latest_review(pstC->pstState, pstFrom->pcId, UINT64_MAX);
  if ((NULL == pstFromLatest) || (DM_TRUE == pstFromLatest->bPass) ||
      (dao__rw_review_severity(pstFromLatest, pstC->pstCfg) < DAO_PROB_MEDIUM))
  {
    return DAO_ERR_OK;
  }
  dao_sv_init(&stFromPaths);
  dao__rw_collect_task_paths(pstFrom, DM_TRUE, DM_TRUE, pstC->pcRoot, &stFromPaths);
  memset(&stF, 0, sizeof(stF));
  stF.pcEpisode = pstFrom->pcEpisode;
  stF.pcStage = pstFrom->pcStage;
  stF.pcRootId = dao__rw_root_id(pstC->pstState, pstFrom);
  stF.bMatchOverlap = (stFromPaths.uLen > 0u) ? DM_TRUE : DM_FALSE;
  stF.bUnionRootOrOverlap = DM_TRUE;
  stF.bOldArts = DM_TRUE;
  stF.bOldOuts = DM_TRUE;
  stF.pstTargetPaths = &stFromPaths;
  stF.u64BeforeSeq = UINT64_MAX;
  dao__rw_causal_res_init(&stRes);
  dao__rw_eval_causal(pstC, &stF, &stRes);
  dao_sv_free(&stFromPaths);

  if (stRes.u32Rounds >= u32Max)
  {
    if ((NULL != pstReq->pcEscalationRef) && ('\0' != pstReq->pcEscalationRef[0]))
    {
      eRc = dao__rw_validate_escalation_ref(pstC, pstReq->pcEscalationRef, pstReq->pcEpisode,
                                            stRes.u64LatestFailSeq, pstErr);
    }
    else
    {
      dao_sb_st stIds;
      dao_sb_init(&stIds);
      dao__rw_join_sv(&stRes.stFailedTasks, &stIds);
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "\xe5\xb7\xb2\xe8\xbe\xbe %u \xe8\xbd\xae\xe9\x97\xad\xe7\x8e\xaf\xe4\xb8\x8a\xe9\x99"
          "\x90\xef\xbc\x8c\xe9\xa1\xbb\xe4\xb8\x8a\xe6\x8a\xa5\xe7\x94\xa8\xe6\x88\xb7 A/B/C "
          "[REWORK_LIMIT_REACHED]\xef\xbc\x88rework_of=%s, rounds=%u, failed=%s\xef\xbc\x89",
          (unsigned)u32Max, pstFrom->pcId, (unsigned)stRes.u32Rounds, stIds.pcData);
      dao_err_set_hint(pstErr,
                       "present A/B/C decision to user; after approval run: dao --role 总监 "
                       "settled action=记录 scope=本期 scope_value=<ep> content='...' "
                       "quote='<user quote>' and retry with escalation_ref=<S-id>");
      dao_sb_free(&stIds);
      eRc = DAO_ERR_GATE;
    }
  }
  dao__rw_causal_res_free(&stRes);
  return eRc;
}

static dao_err_code_et dao__rw_check_start_implicit_arts(
    dm_in const dao_call_ctx_st *pstC, dm_in const dao_rework_start_req_st *pstReq,
    dm_io dao_rework_eval_st *pstEval, dm_out dao_error_st *pstErr)
{
  uint32 u32Max = pstC->pstCfg->stGate.u32MaxReworkRounds;
  dao_sv_st stNewArts;
  dao__rw_filter_st stF;
  dao__rw_causal_res_st stSame;
  dao__rw_causal_res_st stCross;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sv_init(&stNewArts);
  dao__rw_collect_sv(pstReq->pstDesignArtifacts, pstC->pcRoot, pstReq->pcWorkCwd, &stNewArts);
  if (0u == stNewArts.uLen)
  {
    dao_sv_free(&stNewArts);
    return DAO_ERR_OK;
  }
  /* 1B-same: same actor, ov(new.arts, old.outputs U old.arts) >= thr */
  memset(&stF, 0, sizeof(stF));
  stF.pcEpisode = pstReq->pcEpisode;
  stF.pcStage = pstReq->pcEffStage;
  stF.pcActorName = pstC->pstActor->pcName;
  stF.bSameActorOnly = DM_TRUE;
  stF.bMatchOverlap = DM_TRUE;
  stF.bOldArts = DM_TRUE;
  stF.bOldOuts = DM_TRUE;
  stF.pstTargetPaths = &stNewArts;
  stF.u64BeforeSeq = UINT64_MAX;
  dao__rw_causal_res_init(&stSame);
  dao__rw_eval_causal(pstC, &stF, &stSame);

  if (stSame.u32Rounds >= u32Max)
  {
    if ((NULL != pstReq->pcEscalationRef) && ('\0' != pstReq->pcEscalationRef[0]))
    {
      eRc = dao__rw_validate_escalation_ref(pstC, pstReq->pcEscalationRef, pstReq->pcEpisode,
                                            stSame.u64LatestFailSeq, pstErr);
    }
    else
    {
      dao_sb_st stIds;
      dao_sb_init(&stIds);
      dao__rw_join_sv(&stSame.stFailedTasks, &stIds);
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "REWORK_LIMIT_BYPASS: \xe5\xb7\xb2\xe8\xbe\xbe %u \xe8\xbd\xae\xe9\x97\xad\xe7\x8e\xaf"
          "\xe4\xb8\x8a\xe9\x99\x90\xef\xbc\x8c\xe9\xa1\xbb\xe4\xb8\x8a\xe6\x8a\xa5\xe7\x94\xa8"
          "\xe6\x88\xb7 A/B/C\xef\xbc\x88same-actor design_artifacts overlap failed chain %s "
          "without rework_of\xef\xbc\x89",
          (unsigned)u32Max, stIds.pcData);
      dao_err_set_hint(pstErr,
                       "present A/B/C decision to user; after approval run: dao --role 总监 "
                       "settled action=记录 scope=本期 scope_value=<ep> content='...' "
                       "quote='<user quote>' and retry with escalation_ref=<S-id>");
      dao_sb_free(&stIds);
      eRc = DAO_ERR_GATE;
    }
    dao__rw_causal_res_free(&stSame);
    dao_sv_free(&stNewArts);
    return eRc;
  }
  if (stSame.u32Rounds >= 1u)
  {
    dao_sb_st stMsg;
    const char *pcLast =
        (stSame.stFailedTasks.uLen > 0u)
            ? stSame.stFailedTasks.ppcItems[stSame.stFailedTasks.uLen - 1u]
            : "";
    dao_sb_init(&stMsg);
    (void)dao_sb_appendf(
        &stMsg,
        "design_artifacts overlap prior failed task (%s) in same (episode,stage); pass "
        "rework_of=%s next time (round %u/%u)",
        pcLast, pcLast, (unsigned)stSame.u32Rounds, (unsigned)u32Max);
    dao__rw_fill_eval_warn(&stSame, u32Max, DM_FALSE, stMsg.pcData, pstEval);
    dao_sb_free(&stMsg);
  }
  dao__rw_causal_res_free(&stSame);

  /* 1B-cross: cross actor, ov(new.arts, old.outputs) >= thr -> warn only, never block start */
  memset(&stF, 0, sizeof(stF));
  stF.pcEpisode = pstReq->pcEpisode;
  stF.pcStage = pstReq->pcEffStage;
  stF.pcActorName = pstC->pstActor->pcName;
  stF.bCrossActorOnly = DM_TRUE;
  stF.bMatchOverlap = DM_TRUE;
  stF.bOldArts = DM_FALSE;
  stF.bOldOuts = DM_TRUE;
  stF.pstTargetPaths = &stNewArts;
  stF.u64BeforeSeq = UINT64_MAX;
  dao__rw_causal_res_init(&stCross);
  dao__rw_eval_causal(pstC, &stF, &stCross);
  if (stCross.u32Rounds >= u32Max)
  {
    bool_t bEscOk = DM_FALSE;
    if ((NULL != pstReq->pcEscalationRef) && ('\0' != pstReq->pcEscalationRef[0]))
    {
      dao_error_st stTmpErr;
      dao_err_clear(&stTmpErr);
      if (DAO_ERR_OK == dao__rw_validate_escalation_ref(pstC, pstReq->pcEscalationRef,
                                                        pstReq->pcEpisode,
                                                        stCross.u64LatestFailSeq, &stTmpErr))
      {
        bEscOk = DM_TRUE;
      }
    }
    if (DM_FALSE == bEscOk)
    {
      dao__rw_fill_eval_warn(
          &stCross, u32Max, DM_TRUE,
          "circuit breaker active on overlapping outputs from another actor; finish will be "
          "hard-blocked if outputs[] overlap without escalation_ref=S-*",
          pstEval);
    }
  }
  dao__rw_causal_res_free(&stCross);
  dao_sv_free(&stNewArts);
  return DAO_ERR_OK;
}

static void dao__rw_check_start_implicit_empty(dm_in const dao_call_ctx_st *pstC,
                                               dm_in const dao_rework_start_req_st *pstReq,
                                               dm_io dao_rework_eval_st *pstEval)
{
  uint32 u32Max = pstC->pstCfg->stGate.u32MaxReworkRounds;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstSeed = &pstC->pstState->pstTasks[uIdx];
    const dao_review_st *pstR = NULL;
    dao_sv_st stSeedOuts;
    dao__rw_filter_st stF;
    dao__rw_causal_res_st stRes;

    if ((NULL != pstSeed->pcAbandoned) || (DM_FALSE == pstSeed->bHasFinish) ||
        (0u == pstSeed->stFinish.uOutputsLen))
    {
      continue;
    }
    if ((DM_FALSE == dao__rw_task_same_ep_stage(pstSeed, pstReq->pcEpisode, pstReq->pcEffStage)) ||
        (DM_FALSE == dao__rw_str_eq_opt(pstSeed->pcPost, pstC->pstActor->pcName)))
    {
      continue;
    }
    pstR = dao__rw_latest_review(pstC->pstState, pstSeed->pcId, UINT64_MAX);
    if ((NULL == pstR) || (DM_TRUE == pstR->bPass) ||
        (dao__rw_review_severity(pstR, pstC->pstCfg) < DAO_PROB_MEDIUM))
    {
      continue;
    }
    dao_sv_init(&stSeedOuts);
    dao__rw_collect_task_paths(pstSeed, DM_FALSE, DM_TRUE, pstC->pcRoot, &stSeedOuts);
    memset(&stF, 0, sizeof(stF));
    stF.pcEpisode = pstReq->pcEpisode;
    stF.pcStage = pstReq->pcEffStage;
    stF.pcActorName = pstC->pstActor->pcName;
    stF.bSameActorOnly = DM_TRUE;
    stF.bMatchOverlap = DM_TRUE;
    stF.bOldArts = DM_FALSE;
    stF.bOldOuts = DM_TRUE;
    stF.pstTargetPaths = &stSeedOuts;
    stF.u64BeforeSeq = UINT64_MAX;
    dao__rw_causal_res_init(&stRes);
    dao__rw_eval_causal(pstC, &stF, &stRes);
    dao_sv_free(&stSeedOuts);

    if (stRes.u32Rounds >= u32Max)
    {
      bool_t bEscOk = DM_FALSE;
      if ((NULL != pstReq->pcEscalationRef) && ('\0' != pstReq->pcEscalationRef[0]))
      {
        dao_error_st stTmpErr;
        dao_err_clear(&stTmpErr);
        if (DAO_ERR_OK == dao__rw_validate_escalation_ref(pstC, pstReq->pcEscalationRef,
                                                          pstReq->pcEpisode,
                                                          stRes.u64LatestFailSeq, &stTmpErr))
        {
          bEscOk = DM_TRUE;
        }
      }
      if (DM_FALSE == bEscOk)
      {
        dao__rw_fill_eval_warn(
            &stRes, u32Max, DM_TRUE,
            "circuit breaker active on prior failed outputs in this (episode,stage); finish "
            "overlapping locked_outputs will be hard-blocked without escalation_ref=S-*",
            pstEval);
      }
    }
    dao__rw_causal_res_free(&stRes);
  }
  return;
}

dao_err_code_et dao_rework_check_start(dm_in const dao_call_ctx_st *pstC,
                                       dm_in const dao_rework_start_req_st *pstReq,
                                       dm_io dao_rework_eval_st *pstEval,
                                       dm_out dao_error_st *pstErr)
{
  dao_rework_eval_free(pstEval);
  dao_sv_init(&pstEval->stFailedTasks);
  dao_sv_init(&pstEval->stLockedOutputs);
  dao_sb_init(&pstEval->stMessage);

  if ((NULL == pstC) || (NULL == pstReq) || (0u == pstC->pstCfg->stGate.u32MaxReworkRounds))
  {
    return DAO_ERR_OK;
  }
  if (NULL != pstReq->pstReworkFrom)
  {
    return dao__rw_check_start_explicit(pstC, pstReq, pstErr);
  }
  if ((NULL != pstReq->pstDesignArtifacts) && (pstReq->pstDesignArtifacts->uLen > 0u))
  {
    return dao__rw_check_start_implicit_arts(pstC, pstReq, pstEval, pstErr);
  }
  dao__rw_check_start_implicit_empty(pstC, pstReq, pstEval);
  return DAO_ERR_OK;
}

void dao_rework_attach_start_warning(dm_in const dao_rework_eval_st *pstEval,
                                     dm_io dao_json_st *pstOut)
{
  dao_json_st *pstWarn = NULL;

  if ((NULL == pstEval) || (NULL == pstOut) || (DM_FALSE == pstEval->bHasWarning))
  {
    return;
  }
  pstWarn = dao_json_new_obj();
  dao_jset_bool(pstWarn, "circuit_breaker_active", pstEval->bCircuitBreakerActive);
  dao_jset_int(pstWarn, "rounds", (int64)pstEval->u32Rounds);
  dao_jset_int(pstWarn, "max_rounds", (int64)pstEval->u32MaxRounds);
  dao_jset_sv(pstWarn, "failed_tasks", &pstEval->stFailedTasks);
  if (pstEval->stLockedOutputs.uLen > 0u)
  {
    dao_jset_sv(pstWarn, "locked_outputs", &pstEval->stLockedOutputs);
  }
  if (pstEval->stMessage.uLen > 0u)
  {
    dao_jset_str(pstWarn, "message", pstEval->stMessage.pcData);
  }
  (void)dao_json_obj_set(pstOut, "rework_warning", pstWarn);
  return;
}

dao_err_code_et dao_rework_check_finish(dm_in const dao_call_ctx_st *pstC,
                                        dm_in const dao_task_st *pstTask,
                                        dm_in const dao_sv_st *pstOutPaths,
                                        dm_in const char *pcEscalationRef,
                                        dm_out dao_error_st *pstErr)
{
  uint32 u32Max = 0u;
  const char *pcEffEsc = NULL;
  dao_sv_st stNewOuts;
  dao__rw_filter_st stF;
  dao__rw_causal_res_st stRes;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pstC) || (NULL == pstTask) || (NULL == pstOutPaths) || (0u == pstOutPaths->uLen))
  {
    return DAO_ERR_OK;
  }
  u32Max = pstC->pstCfg->stGate.u32MaxReworkRounds;
  if (0u == u32Max)
  {
    return DAO_ERR_OK;
  }
  pcEffEsc = ((NULL != pcEscalationRef) && ('\0' != pcEscalationRef[0])) ? pcEscalationRef
                                                                         : pstTask->pcEscalationRef;
  dao_sv_init(&stNewOuts);
  dao__rw_collect_sv(pstOutPaths, pstC->pcRoot, NULL, &stNewOuts);
  if (0u == stNewOuts.uLen)
  {
    dao_sv_free(&stNewOuts);
    return DAO_ERR_OK;
  }
  memset(&stF, 0, sizeof(stF));
  stF.pcEpisode = pstTask->pcEpisode;
  stF.pcStage = pstTask->pcStage;
  stF.bMatchOverlap = DM_TRUE;
  stF.bOldArts = DM_FALSE;
  stF.bOldOuts = DM_TRUE;
  stF.pstTargetPaths = &stNewOuts;
  stF.pcExcludeTaskId = pstTask->pcId;
  stF.u64BeforeSeq = (pstTask->u64StartSeq > 0u) ? (pstTask->u64StartSeq - 1u) : 0u;

  dao__rw_causal_res_init(&stRes);
  dao__rw_eval_causal(pstC, &stF, &stRes);
  dao_sv_free(&stNewOuts);

  if (stRes.u32Rounds >= u32Max)
  {
    if ((NULL != pcEffEsc) && ('\0' != pcEffEsc[0]))
    {
      eRc = dao__rw_validate_escalation_ref(pstC, pcEffEsc, pstTask->pcEpisode,
                                            stRes.u64LatestFailSeq, pstErr);
    }
    else
    {
      dao_sb_st stIds;
      dao_sb_init(&stIds);
      dao__rw_join_sv(&stRes.stFailedTasks, &stIds);
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "REWORK_LIMIT_BYPASS: finish outputs overlap circuit-broken chain (%u/%u rounds, "
          "failed=%s); present A/B/C decision to user and provide escalation_ref=S-*",
          (unsigned)stRes.u32Rounds, (unsigned)u32Max, stIds.pcData);
      dao_err_set_hint(pstErr,
                       "present A/B/C decision to user; after approval run: dao --role 总监 "
                       "settled action=记录 scope=本期 scope_value=<ep> content='...' "
                       "quote='<user quote>' and retry finish with escalation_ref=<S-id>");
      dao_sb_free(&stIds);
      eRc = DAO_ERR_GATE;
    }
  }
  dao__rw_causal_res_free(&stRes);
  return eRc;
}

void dao_rework_attach_review_breaker(dm_in const dao_call_ctx_st *pstC,
                                      dm_in const dao_task_st *pstTask,
                                      dm_in dao_prob_level_et eCurLv,
                                      dm_io dao_json_st *pstOut)
{
  uint32 u32Max = 0u;
  dao_sv_st stCurPaths;
  dao__rw_filter_st stF;
  dao__rw_causal_res_st stPrior;
  uint32 u32Rounds = 0u;
  bool_t bReworkInPrior = DM_FALSE;

  if ((NULL == pstC) || (NULL == pstTask) || (NULL == pstOut) || (eCurLv < DAO_PROB_MEDIUM))
  {
    return;
  }
  u32Max = pstC->pstCfg->stGate.u32MaxReworkRounds;
  if (0u == u32Max)
  {
    return;
  }
  dao_sv_init(&stCurPaths);
  dao__rw_collect_task_paths(pstTask, DM_TRUE, DM_TRUE, pstC->pcRoot, &stCurPaths);
  memset(&stF, 0, sizeof(stF));
  stF.pcEpisode = pstTask->pcEpisode;
  stF.pcStage = pstTask->pcStage;
  stF.pcRootId = dao__rw_root_id(pstC->pstState, pstTask);
  stF.bMatchOverlap = (stCurPaths.uLen > 0u) ? DM_TRUE : DM_FALSE;
  stF.bUnionRootOrOverlap = DM_TRUE;
  stF.bOldArts = DM_TRUE;
  stF.bOldOuts = DM_TRUE;
  stF.pstTargetPaths = &stCurPaths;
  stF.pcExcludeTaskId = pstTask->pcId;
  stF.u64BeforeSeq = UINT64_MAX;

  dao__rw_causal_res_init(&stPrior);
  dao__rw_eval_causal(pstC, &stF, &stPrior);
  dao_sv_free(&stCurPaths);

  if ((NULL != pstTask->pcReworkOf) && ('\0' != pstTask->pcReworkOf[0]))
  {
    bReworkInPrior = dao_sv_contains(&stPrior.stFailedTasks, pstTask->pcReworkOf);
  }
  if ((0u == stPrior.u32Rounds) || (pstTask->u64StartSeq > stPrior.u64LastRoundFailSeq) ||
      (DM_TRUE == bReworkInPrior))
  {
    u32Rounds = stPrior.u32Rounds + 1u;
  }
  else
  {
    u32Rounds = stPrior.u32Rounds;
  }
  if (u32Rounds >= u32Max)
  {
    dao_json_st *pstBrk = dao_json_new_obj();
    if ((NULL != pstTask->pcId) &&
        (DM_FALSE == dao_sv_contains(&stPrior.stFailedTasks, pstTask->pcId)))
    {
      (void)dao_sv_push(&stPrior.stFailedTasks, pstTask->pcId);
    }
    dao_jset_bool(pstBrk, "tripped", DM_TRUE);
    dao_jset_int(pstBrk, "rounds", (int64)u32Rounds);
    dao_jset_int(pstBrk, "max_rounds", (int64)u32Max);
    dao_jset_opt_str(pstBrk, "episode", pstTask->pcEpisode);
    dao_jset_opt_str(pstBrk, "stage", pstTask->pcStage);
    dao_jset_sv(pstBrk, "failed_tasks", &stPrior.stFailedTasks);
    dao_jset_str(pstBrk, "action_required", "STOP_AND_ESCALATE_ABC");
    (void)dao_json_obj_set(pstOut, "rework_circuit_breaker", pstBrk);
  }
  dao__rw_causal_res_free(&stPrior);
  return;
}
