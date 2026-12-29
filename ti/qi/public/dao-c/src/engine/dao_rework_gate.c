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

static dao_rw_oom_point_et s_eRwTestOomPoint = DAO_RW_OOM_NONE;

static bool_t dao__rw_norm_raw(dm_in const char *pcPath, dm_io dao_sb_st *pstOut)
{
  dao_sb_st stTmp;
  size_t uIdx = 0u;
  size_t uStart = 0u;
  bool_t bPrevSlash = DM_FALSE;

  dao_sb_clear(pstOut);
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DM_TRUE;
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
    if ((DAO_RW_OOM_PATH_NORM == s_eRwTestOomPoint) ||
        (DAO_ERR_OK != dao_sb_append_ch(&stTmp, cCh)))
    {
      dao_sb_free(&stTmp);
      dao_sb_clear(pstOut);
      return DM_FALSE;
    }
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
      if ((DAO_RW_OOM_PATH_NORM == s_eRwTestOomPoint) ||
          (DAO_ERR_OK != dao_sb_append_n(pstOut, stTmp.pcData + uStart, uEnd - uStart)))
      {
        dao_sb_free(&stTmp);
        dao_sb_clear(pstOut);
        return DM_FALSE;
      }
    }
  }
  dao_sb_free(&stTmp);
  return DM_TRUE;
}

static bool_t dao__rw_strip_base(dm_io dao_sb_st *pstPath, dm_in const char *pcBase)
{
  dao_sb_st stBase;

  if ((NULL == pcBase) || ('\0' == pcBase[0]) || (0u == pstPath->uLen))
  {
    return DM_TRUE;
  }
  dao_sb_init(&stBase);
  if (DM_FALSE == dao__rw_norm_raw(pcBase, &stBase))
  {
    dao_sb_free(&stBase);
    dao_sb_clear(pstPath);
    return DM_FALSE;
  }
  if ((stBase.uLen > 0u) && (pstPath->uLen > stBase.uLen + 1u) &&
      (0 == dao__rw_path_ncmp(pstPath->pcData, stBase.pcData, stBase.uLen)) &&
      ('/' == pstPath->pcData[stBase.uLen]))
  {
    dao_sb_st stRel;
    dao_sb_init(&stRel);
    if (DM_FALSE == dao__rw_norm_raw(pstPath->pcData + stBase.uLen + 1u, &stRel))
    {
      dao_sb_free(&stRel);
      dao_sb_free(&stBase);
      dao_sb_clear(pstPath);
      return DM_FALSE;
    }
    dao_sb_clear(pstPath);
    if ((DAO_RW_OOM_PATH_NORM == s_eRwTestOomPoint) ||
        (DAO_ERR_OK != dao_sb_append_n(pstPath, stRel.pcData, stRel.uLen)))
    {
      dao_sb_free(&stRel);
      dao_sb_free(&stBase);
      dao_sb_clear(pstPath);
      return DM_FALSE;
    }
    dao_sb_free(&stRel);
  }
  dao_sb_free(&stBase);
  return DM_TRUE;
}

static bool_t dao__rw_norm_path(dm_in const char *pcPath, dm_in const char *pcRoot,
                                dm_in const char *pcWorkCwd, dm_io dao_sb_st *pstOut)
{
  if (DM_FALSE == dao__rw_norm_raw(pcPath, pstOut))
  {
    return DM_FALSE;
  }
  if ((NULL != pcWorkCwd) && ('\0' != pcWorkCwd[0]))
  {
    if (DM_FALSE == dao__rw_strip_base(pstOut, pcWorkCwd))
    {
      return DM_FALSE;
    }
  }
  if ((NULL != pcRoot) && ('\0' != pcRoot[0]))
  {
    if (DM_FALSE == dao__rw_strip_base(pstOut, pcRoot))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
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

void dao_rework_test_set_oom_point(dm_in dao_rw_oom_point_et ePoint)
{
  s_eRwTestOomPoint = ePoint;
  return;
}

dao_rw_oom_point_et dao_rework_test_get_oom_point(void)
{
  return s_eRwTestOomPoint;
}

static dao_err_code_et dao__rw_sv_push_checked(dm_io dao_sv_st *pstSv, dm_in const char *pcVal,
                                               dm_in dao_rw_oom_point_et ePoint)
{
  if ((DAO_RW_OOM_NONE != ePoint) && (ePoint == s_eRwTestOomPoint))
  {
    return DAO_ERR_IO;
  }
  return dao_sv_push(pstSv, pcVal);
}

static bool_t dao__rw_sv_push_norm_uniq(dm_io dao_sv_st *pstSv, dm_in const char *pcRaw,
                                        dm_in const char *pcRoot, dm_in const char *pcWorkCwd)
{
  dao_sb_st stNorm;
  size_t uIdx = 0u;
  bool_t bOk = DM_TRUE;

  if ((NULL == pcRaw) || ('\0' == pcRaw[0]))
  {
    return DM_TRUE;
  }
  dao_sb_init(&stNorm);
  if (DM_FALSE == dao__rw_norm_path(pcRaw, pcRoot, pcWorkCwd, &stNorm))
  {
    dao_sb_free(&stNorm);
    return DM_FALSE;
  }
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
    if ((DM_FALSE == bDup) &&
        (DAO_ERR_OK != dao__rw_sv_push_checked(pstSv, stNorm.pcData, DAO_RW_OOM_OVERLAP_PUSH)))
    {
      bOk = DM_FALSE;
    }
  }
  dao_sb_free(&stNorm);
  return bOk;
}

static bool_t dao__rw_collect_sv(dm_in const dao_sv_st *pstSrc, dm_in const char *pcRoot,
                                 dm_in const char *pcWorkCwd, dm_io dao_sv_st *pstDst)
{
  size_t uIdx = 0u;
  bool_t bOk = DM_TRUE;

  if (NULL == pstSrc)
  {
    return DM_TRUE;
  }
  for (uIdx = 0u; uIdx < pstSrc->uLen; uIdx++)
  {
    if (DM_FALSE == dao__rw_sv_push_norm_uniq(pstDst, pstSrc->ppcItems[uIdx], pcRoot, pcWorkCwd))
    {
      bOk = DM_FALSE;
    }
  }
  return bOk;
}

static bool_t dao__rw_collect_task_paths(dm_in const dao_task_st *pstTask, dm_in bool_t bArts,
                                         dm_in bool_t bOuts, dm_in const char *pcRoot,
                                         dm_io dao_sv_st *pstDst)
{
  size_t uIdx = 0u;
  bool_t bOk = DM_TRUE;

  if (NULL == pstTask)
  {
    return DM_TRUE;
  }
  if (DM_TRUE == bArts)
  {
    for (uIdx = 0u; uIdx < pstTask->stDesignArtifacts.uLen; uIdx++)
    {
      if (DM_FALSE ==
          dao__rw_sv_push_norm_uniq(pstDst, pstTask->stDesignArtifacts.ppcItems[uIdx], pcRoot, NULL))
      {
        bOk = DM_FALSE;
      }
    }
  }
  if ((DM_TRUE == bOuts) && (DM_TRUE == pstTask->bHasFinish))
  {
    for (uIdx = 0u; uIdx < pstTask->stFinish.uOutputsLen; uIdx++)
    {
      if (DM_FALSE == dao__rw_sv_push_norm_uniq(pstDst, pstTask->stFinish.pstOutputs[uIdx].pcPath,
                                                pcRoot, NULL))
      {
        bOk = DM_FALSE;
      }
    }
  }
  return bOk;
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
  dao_prob_level_et eMax = DAO_PROB_SMALL;
  bool_t bHad = DM_FALSE;
  size_t uIdx = 0u;

  if (NULL == pstR)
  {
    return DAO_PROB_NONE;
  }
  if (DM_TRUE == pstR->bSevere)
  {
    return DAO_PROB_SEVERE;
  }
  if (DM_TRUE == pstR->bHasProblem)
  {
    eMax = dao_problem_effective_level(&pstR->stProblem, DM_FALSE, pstCfg, NULL);
    bHad = DM_TRUE;
  }
  for (uIdx = 0u; uIdx < pstR->uExtraProblemsLen; uIdx++)
  {
    dao_prob_level_et eLv =
        dao_problem_effective_level(&pstR->pstExtraProblems[uIdx], DM_FALSE, pstCfg, NULL);
    if ((DM_FALSE == bHad) || (eLv > eMax))
    {
      eMax = eLv;
      bHad = DM_TRUE;
    }
  }
  return (DM_TRUE == bHad) ? eMax : DAO_PROB_MEDIUM;
}

static dao_prob_level_et dao__rw_task_unreset_max_severity(dm_in const dao_state_st *pstState,
                                                           dm_in const char *pcTaskId,
                                                           dm_in uint64 u64AfterSeq,
                                                           dm_in uint64 u64BeforeSeq,
                                                           dm_in const dao_config_st *pstCfg)
{
  uint64 u64TaskPassSeq = u64AfterSeq;
  dao_prob_level_et eMax = DAO_PROB_NONE;
  size_t uIdx = 0u;

  if ((NULL == pstState) || (NULL == pcTaskId) || ('\0' == pcTaskId[0]))
  {
    return DAO_PROB_NONE;
  }
  for (uIdx = 0u; uIdx < pstState->uReviewsLen; uIdx++)
  {
    const dao_review_st *pstR = &pstState->pstReviews[uIdx];
    if ((NULL != pstR->pcTask) && (0 == strcmp(pstR->pcTask, pcTaskId)) &&
        (pstR->u64ReviewSeq > u64AfterSeq) && (pstR->u64ReviewSeq <= u64BeforeSeq) &&
        (DM_TRUE == pstR->bPass) && (pstR->u64ReviewSeq > u64TaskPassSeq))
    {
      u64TaskPassSeq = pstR->u64ReviewSeq;
    }
  }
  for (uIdx = 0u; uIdx < pstState->uReviewsLen; uIdx++)
  {
    const dao_review_st *pstR = &pstState->pstReviews[uIdx];
    if ((NULL != pstR->pcTask) && (0 == strcmp(pstR->pcTask, pcTaskId)) &&
        (pstR->u64ReviewSeq > u64TaskPassSeq) && (pstR->u64ReviewSeq <= u64BeforeSeq) &&
        (DM_FALSE == pstR->bPass))
    {
      dao_prob_level_et eLv = dao__rw_review_severity(pstR, pstCfg);
      if (eLv > eMax)
      {
        eMax = eLv;
      }
    }
  }
  return eMax;
}

static size_t dao__rw_count_substr(dm_in const char *pcHay, dm_in const char *pcNeedle)
{
  size_t uCnt = 0u;
  size_t uNLen = 0u;
  const char *pcP = pcHay;

  if ((NULL == pcHay) || (NULL == pcNeedle) || ('\0' == pcNeedle[0]))
  {
    return 0u;
  }
  uNLen = strlen(pcNeedle);
  while (NULL != (pcP = strstr(pcP, pcNeedle)))
  {
    uCnt++;
    pcP += uNLen;
  }
  return uCnt;
}

void dao_rework_parse_settled_tag(dm_in const char *pcContent,
                                  dm_out dao_settled_tag_et *peOutTag,
                                  dm_out size_t *puOutTotalCount)
{
  size_t uDirUnlock = 0u;
  size_t uDirP0Unlock = 0u;
  size_t uBossUnlock = 0u;
  size_t uDirTol = 0u;
  size_t uBossTol = 0u;
  size_t uTotal = 0u;
  dao_settled_tag_et eTag = DAO_TAG_NONE;

  if (NULL != pcContent)
  {
    uDirUnlock = dao__rw_count_substr(pcContent, "[director_r3_unlock]");
    uDirP0Unlock = dao__rw_count_substr(pcContent, "[director_p0_new_root_unlock]");
    uBossUnlock = dao__rw_count_substr(pcContent, "[boss_escalation_approved]");
    uDirTol = dao__rw_count_substr(pcContent, "[tolerate_and_proceed]");
    uBossTol = dao__rw_count_substr(pcContent, "[boss_tolerate_and_proceed]");
  }
  uTotal = uDirUnlock + uDirP0Unlock + uBossUnlock + uDirTol + uBossTol;
  if (1u == uTotal)
  {
    if (1u == uDirUnlock)
    {
      eTag = DAO_TAG_DIR_UNLOCK;
    }
    else if (1u == uDirP0Unlock)
    {
      eTag = DAO_TAG_DIR_P0_NEW_ROOT_UNLOCK;
    }
    else if (1u == uBossUnlock)
    {
      eTag = DAO_TAG_BOSS_UNLOCK;
    }
    else if (1u == uDirTol)
    {
      eTag = DAO_TAG_DIR_TOLERATE;
    }
    else if (1u == uBossTol)
    {
      eTag = DAO_TAG_BOSS_TOLERATE;
    }
  }
  if (NULL != peOutTag)
  {
    *peOutTag = eTag;
  }
  if (NULL != puOutTotalCount)
  {
    *puOutTotalCount = uTotal;
  }
  return;
}

bool_t dao_rework_boss_auth_ok(dm_in const dao_settled_st *pstS)
{
  static const char *const apcPlaceholders[] = {
      "N/A",
      "\xe6\x97\xa0",
      "none",
      "\xe6\x80\xbb\xe7\x9b\x91",
      "director",
      "\xe8\x87\xaa\xe7\xad\xbe",
      "\xe8\x87\xaa\xe4\xb8\xbb\xe8\xa3\x81\xe5\x86\xb3",
  };
  const char *pcStart = NULL;
  const char *pcEnd = NULL;
  size_t uLen = 0u;
  size_t uIdx = 0u;
  char acTrim[128];

  if ((NULL == pstS) || (DM_FALSE == pstS->bHasActor))
  {
    return DM_FALSE;
  }
  if (DAO_ROLE_USER == pstS->stActor.eRole)
  {
    return DM_TRUE;
  }
  if (DAO_ROLE_DIRECTOR != pstS->stActor.eRole)
  {
    return DM_FALSE;
  }
  if ((NULL == pstS->pcQuote) || (dao_utf8_trimmed_char_count(pstS->pcQuote) < 4u))
  {
    return DM_FALSE;
  }
  pcStart = pstS->pcQuote;
  while ((' ' == *pcStart) || ('\t' == *pcStart) || ('\r' == *pcStart) || ('\n' == *pcStart))
  {
    pcStart++;
  }
  pcEnd = pcStart + strlen(pcStart);
  while ((pcEnd > pcStart) && ((' ' == pcEnd[-1]) || ('\t' == pcEnd[-1]) || ('\r' == pcEnd[-1]) ||
                               ('\n' == pcEnd[-1])))
  {
    pcEnd--;
  }
  uLen = (size_t)(pcEnd - pcStart);
  if (uLen < sizeof(acTrim))
  {
    memcpy(acTrim, pcStart, uLen);
    acTrim[uLen] = '\0';
    for (uIdx = 0u; uIdx < (sizeof(apcPlaceholders) / sizeof(apcPlaceholders[0])); uIdx++)
    {
      if (0 == dao_strcasecmp(acTrim, apcPlaceholders[uIdx]))
      {
        return DM_FALSE;
      }
    }
  }
  return DM_TRUE;
}

static void *dao__rw_realloc_fails_checked(dm_in void *pOld, dm_in size_t uBytes)
{
  if (DAO_RW_OOM_FAILS_REALLOC == s_eRwTestOomPoint)
  {
    return NULL;
  }
  return dao_mem_realloc(pOld, uBytes, DAO_MEM_TAG_SERVICE);
}

static bool_t dao__rw_cp_is_space(dm_in uint32 u32Cp)
{
  return ((' ' == u32Cp) || ('\t' == u32Cp) || ('\r' == u32Cp) || ('\n' == u32Cp) ||
          ('\v' == u32Cp) || ('\f' == u32Cp) || (0x00A0u == u32Cp) || (0x3000u == u32Cp))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__rw_valid_root_cause_key(dm_in const char *pcRaw, dm_io dao_sb_st *pstNorm)
{
  static const char *const s_apcBan[] = {
      "new",
      "other",
      "misc",
      "bug",
      "error",
      "fail",
      "issue",
      "defect",
      "unknown",
      "none",
      "n/a",
      "na",
      "null",
      "tbd",
      "todo",
      "same",
      "diff",
      "different",
      "distinct",
      "p0",
      "severe",
      "\xe4\xb8\xa5\xe9\x87\x8d",
      "\xe6\x96\xb0\xe9\x97\xae\xe9\xa2\x98",
      "\xe6\x96\xb0\xe6\xa0\xb9\xe5\x9b\xa0",
      "\xe4\xb8\x8d\xe5\x90\x8c",
      "\xe5\x85\xb6\xe4\xbb\x96",
      "\xe6\x9c\xaa\xe7\x9f\xa5",
      "\xe6\x97\xa0",
  };
  size_t uRawLen = 0u;
  size_t uPos = 0u;
  size_t uSpanStart = 0u;
  size_t uSpanEnd = 0u;
  size_t uTrimmedCps = 0u;
  size_t uPendingSpaceCps = 0u;
  bool_t bHasNonSpace = DM_FALSE;
  size_t uSpanLen = 0u;
  size_t uIdx = 0u;

  dao_sb_clear(pstNorm);
  if ((NULL == pcRaw) || ('\0' == pcRaw[0]))
  {
    return DM_FALSE;
  }
  uRawLen = strlen(pcRaw);
  while (uPos < uRawLen)
  {
    uint32 u32Cp = 0u;
    size_t uStep = dao_utf8_decode(pcRaw + uPos, uRawLen - uPos, &u32Cp);
    size_t uAdv = (uStep > 0u) ? uStep : 1u;
    if (DM_TRUE == dao__rw_cp_is_space(u32Cp))
    {
      if (DM_TRUE == bHasNonSpace)
      {
        uPendingSpaceCps++;
      }
    }
    else
    {
      if (DM_FALSE == bHasNonSpace)
      {
        bHasNonSpace = DM_TRUE;
        uSpanStart = uPos;
      }
      uTrimmedCps += uPendingSpaceCps + 1u;
      uPendingSpaceCps = 0u;
      uSpanEnd = uPos + uAdv;
    }
    uPos += uAdv;
  }
  if ((DM_FALSE == bHasNonSpace) || (uSpanEnd <= uSpanStart))
  {
    return DM_FALSE;
  }
  uSpanLen = uSpanEnd - uSpanStart;
  if ((uSpanLen > 128u) || (uTrimmedCps < 3u))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uSpanLen; uIdx++)
  {
    unsigned char ucCh = (unsigned char)pcRaw[uSpanStart + uIdx];
    char cOut = ((ucCh >= 'A') && (ucCh <= 'Z')) ? (char)(ucCh + ('a' - 'A')) : (char)ucCh;
    if (DAO_ERR_OK != dao_sb_append_ch(pstNorm, cOut))
    {
      dao_sb_clear(pstNorm);
      return DM_FALSE;
    }
  }
  for (uIdx = 0u; uIdx < (sizeof(s_apcBan) / sizeof(s_apcBan[0])); uIdx++)
  {
    if (0 == strcmp(pstNorm->pcData, s_apcBan[uIdx]))
    {
      dao_sb_clear(pstNorm);
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dao__rw_review_is_qc(dm_in const dao_review_st *pstRev)
{
  if ((NULL == pstRev) || (NULL == pstRev->pcSrc) || (0 != strcmp(pstRev->pcSrc, "qc")))
  {
    return DM_FALSE;
  }
  if ((DM_TRUE == pstRev->bHasActor) && (DAO_ROLE_QC != pstRev->stActor.eRole))
  {
    return DM_FALSE;
  }
  return DM_TRUE;
}

typedef struct dao__rw_task_p0_attest
{
  bool_t bHasP0Rev;
  bool_t bAllP0RevQcPriorClosed;
  bool_t bAllP0ItemsKeyed;
  bool_t bAllFailRevQcPriorClosed;
  bool_t bAllocFailed;
  dao_sv_st stKeys;
} dao__rw_task_p0_attest_st;

static void dao__rw_task_p0_attest_init(dm_out dao__rw_task_p0_attest_st *pstA)
{
  memset(pstA, 0, sizeof(*pstA));
  pstA->bAllP0RevQcPriorClosed = DM_TRUE;
  pstA->bAllP0ItemsKeyed = DM_TRUE;
  pstA->bAllFailRevQcPriorClosed = DM_TRUE;
  dao_sv_init(&pstA->stKeys);
  return;
}

static void dao__rw_task_p0_attest_free(dm_io dao__rw_task_p0_attest_st *pstA)
{
  dao_sv_free(&pstA->stKeys);
  memset(pstA, 0, sizeof(*pstA));
  return;
}

static void dao__rw_collect_task_p0_attest(dm_in const dao_call_ctx_st *pstC,
                                           dm_in const char *pcTaskId, dm_in uint64 u64AfterSeq,
                                           dm_in uint64 u64BeforeSeq,
                                           dm_out dao__rw_task_p0_attest_st *pstOut)
{
  size_t uR = 0u;
  dao_sb_st stNorm;

  dao__rw_task_p0_attest_init(pstOut);
  if ((NULL == pstC) || (NULL == pcTaskId) || ('\0' == pcTaskId[0]))
  {
    pstOut->bAllP0RevQcPriorClosed = DM_FALSE;
    pstOut->bAllP0ItemsKeyed = DM_FALSE;
    pstOut->bAllFailRevQcPriorClosed = DM_FALSE;
    return;
  }
  dao_sb_init(&stNorm);
  for (uR = 0u; uR < pstC->pstState->uReviewsLen; uR++)
  {
    const dao_review_st *pstRev = &pstC->pstState->pstReviews[uR];
    dao_prob_level_et eLv = DAO_PROB_NONE;
    bool_t bQcAttest = DM_FALSE;
    size_t uP0Items = 0u;

    if ((NULL == pstRev->pcTask) || (0 != strcmp(pstRev->pcTask, pcTaskId)) ||
        (DM_TRUE == pstRev->bPass) || (pstRev->u64ReviewSeq <= u64AfterSeq) ||
        (pstRev->u64ReviewSeq > u64BeforeSeq))
    {
      continue;
    }
    eLv = dao__rw_review_severity(pstRev, pstC->pstCfg);
    if (eLv < DAO_PROB_MEDIUM)
    {
      continue;
    }
    if (DM_TRUE == pstRev->bExtraProblemsTruncated)
    {
      pstOut->bAllP0ItemsKeyed = DM_FALSE;
      pstOut->bAllocFailed = DM_TRUE;
    }
    bQcAttest = ((DM_TRUE == pstRev->bPriorP0Closed) && (DM_TRUE == dao__rw_review_is_qc(pstRev)))
                    ? DM_TRUE
                    : DM_FALSE;
    if (DM_FALSE == bQcAttest)
    {
      pstOut->bAllFailRevQcPriorClosed = DM_FALSE;
    }
    if (DAO_PROB_SEVERE != eLv)
    {
      continue;
    }
    pstOut->bHasP0Rev = DM_TRUE;
    if (DM_FALSE == bQcAttest)
    {
      pstOut->bAllP0RevQcPriorClosed = DM_FALSE;
    }
    if (DM_TRUE == pstRev->bHasProblem)
    {
      dao_prob_level_et eItemLv =
          dao_problem_effective_level(&pstRev->stProblem, pstRev->bSevere, pstC->pstCfg, NULL);
      if (DAO_PROB_SEVERE == eItemLv)
      {
        uP0Items++;
        if (DM_TRUE == dao__rw_valid_root_cause_key(pstRev->stProblem.pcRootCauseKey, &stNorm))
        {
          if ((DM_FALSE == dao_sv_contains(&pstOut->stKeys, stNorm.pcData)) &&
              (DAO_ERR_OK !=
               dao__rw_sv_push_checked(&pstOut->stKeys, stNorm.pcData, DAO_RW_OOM_KEY_INSERT)))
          {
            pstOut->bAllP0ItemsKeyed = DM_FALSE;
            pstOut->bAllocFailed = DM_TRUE;
          }
        }
        else
        {
          pstOut->bAllP0ItemsKeyed = DM_FALSE;
        }
      }
    }
    {
      size_t uE = 0u;
      for (uE = 0u; uE < pstRev->uExtraProblemsLen; uE++)
      {
        dao_prob_level_et eItemLv = dao_problem_effective_level(&pstRev->pstExtraProblems[uE],
                                                                pstRev->bSevere, pstC->pstCfg, NULL);
        if (DAO_PROB_SEVERE == eItemLv)
        {
          uP0Items++;
          if (DM_TRUE ==
              dao__rw_valid_root_cause_key(pstRev->pstExtraProblems[uE].pcRootCauseKey, &stNorm))
          {
            if ((DM_FALSE == dao_sv_contains(&pstOut->stKeys, stNorm.pcData)) &&
                (DAO_ERR_OK !=
                 dao__rw_sv_push_checked(&pstOut->stKeys, stNorm.pcData, DAO_RW_OOM_KEY_INSERT)))
            {
              pstOut->bAllP0ItemsKeyed = DM_FALSE;
              pstOut->bAllocFailed = DM_TRUE;
            }
          }
          else
          {
            pstOut->bAllP0ItemsKeyed = DM_FALSE;
          }
        }
      }
    }
    if (0u == uP0Items)
    {
      pstOut->bAllP0ItemsKeyed = DM_FALSE;
    }
  }
  dao_sb_free(&stNorm);
  return;
}

static void dao__rw_merge_current_review_attest(dm_in const dao_call_ctx_st *pstC,
                                                dm_in dao_prob_level_et eCurLv,
                                                dm_in bool_t bCurSevere,
                                                dm_in bool_t bCurPriorP0Closed,
                                                dm_in const dao_json_st *pstCurNormProbs,
                                                dm_io dao__rw_task_p0_attest_st *pstAtt)
{
  bool_t bQcAttest = DM_FALSE;
  size_t uP0Items = 0u;
  size_t uP = 0u;
  size_t uCnt = ((NULL != pstCurNormProbs) && (DAO_JSON_ARR == pstCurNormProbs->eType))
                    ? pstCurNormProbs->u.stArr.uLen
                    : 0u;
  dao_sb_st stNorm;

  if ((NULL == pstC) || (NULL == pstAtt) || (eCurLv < DAO_PROB_MEDIUM))
  {
    return;
  }
  bQcAttest =
      ((DM_TRUE == bCurPriorP0Closed) && (NULL != pstC->pstActor) &&
       (DAO_ROLE_QC == pstC->pstActor->eRole))
          ? DM_TRUE
          : DM_FALSE;
  if (DM_FALSE == bQcAttest)
  {
    pstAtt->bAllFailRevQcPriorClosed = DM_FALSE;
  }
  if (DAO_PROB_SEVERE != eCurLv)
  {
    return;
  }
  pstAtt->bHasP0Rev = DM_TRUE;
  if (DM_FALSE == bQcAttest)
  {
    pstAtt->bAllP0RevQcPriorClosed = DM_FALSE;
  }
  dao_sb_init(&stNorm);
  for (uP = 0u; uP < uCnt; uP++)
  {
    const dao_json_st *pstProb = pstCurNormProbs->u.stArr.ppstItems[uP];
    dao_problem_report_st stTmp;
    dao_prob_level_et eItemLv = DAO_PROB_NONE;
    const dao_json_st *pstAns = NULL;

    if ((NULL == pstProb) || (DAO_JSON_OBJ != pstProb->eType))
    {
      continue;
    }
    memset(&stTmp, 0, sizeof(stTmp));
    stTmp.pcPhenomenon = (char *)dao_st_jstr(pstProb, "phenomenon");
    stTmp.pcReason = (char *)dao_st_jstr(pstProb, "reason");
    stTmp.pcLevel = (char *)dao_st_jstr(pstProb, "level");
    stTmp.pcRootCauseKey = (char *)dao_st_jstr(pstProb, "root_cause_key");
    pstAns = dao_json_obj_get(pstProb, "answers");
    if ((NULL != pstAns) && (DAO_JSON_OBJ == pstAns->eType))
    {
      stTmp.bHasAnswers = DM_TRUE;
      stTmp.stAns.pcVisible = (char *)dao_st_jstr(pstAns, "visible");
      stTmp.stAns.pcScope = (char *)dao_st_jstr(pstAns, "scope");
      stTmp.stAns.pcBottomLine = (char *)dao_st_jstr(pstAns, "bottom_line");
      stTmp.stAns.bCardItself = dao_st_jbool(pstAns, "card_itself", DM_TRUE);
    }
    eItemLv = dao_problem_effective_level(&stTmp, bCurSevere, pstC->pstCfg, NULL);
    if (DAO_PROB_SEVERE == eItemLv)
    {
      uP0Items++;
      if (DM_TRUE == dao__rw_valid_root_cause_key(stTmp.pcRootCauseKey, &stNorm))
      {
        if ((DM_FALSE == dao_sv_contains(&pstAtt->stKeys, stNorm.pcData)) &&
            (DAO_ERR_OK !=
             dao__rw_sv_push_checked(&pstAtt->stKeys, stNorm.pcData, DAO_RW_OOM_KEY_INSERT)))
        {
          pstAtt->bAllP0ItemsKeyed = DM_FALSE;
          pstAtt->bAllocFailed = DM_TRUE;
        }
      }
      else
      {
        pstAtt->bAllP0ItemsKeyed = DM_FALSE;
      }
    }
  }
  if (0u == uP0Items)
  {
    pstAtt->bAllP0ItemsKeyed = DM_FALSE;
  }
  dao_sb_free(&stNorm);
  return;
}

static dao_rw_act_et dao__rw_tier_action(dm_in const dao_config_st *pstCfg, dm_in uint32 u32Rounds,
                                         dm_in uint32 u32P0Rounds,
                                         dm_in dao_prob_level_et eLatestSev,
                                         dm_in uint32 u32UnlocksUsed,
                                         dm_in uint32 u32P0UnlocksUsed,
                                         dm_in bool_t bP0DistinctRootQualified,
                                         dm_in bool_t bAllocFailed)
{
  uint32 u32Max = 0u;
  uint32 u32P0Max = 0u;
  uint32 u32P0Ceil = 0u;
  uint32 u32DirMax = 0u;
  uint32 u32DirP0Max = 0u;

  if (NULL == pstCfg)
  {
    return DAO_RW_ACT_ALLOW;
  }
  u32Max = pstCfg->stGate.u32MaxReworkRounds;
  if (0u == u32Max)
  {
    return DAO_RW_ACT_ALLOW;
  }
  if (DM_TRUE == bAllocFailed)
  {
    return DAO_RW_ACT_BOSS_ESCALATE;
  }
  u32P0Max = (pstCfg->stGate.u32P0MaxReworkRounds > 0u) ? pstCfg->stGate.u32P0MaxReworkRounds
                                                        : u32Max;
  u32P0Ceil = (pstCfg->stGate.u32P0HardCeilingRounds > u32P0Max)
                  ? pstCfg->stGate.u32P0HardCeilingRounds
                  : u32P0Max;
  u32DirMax = pstCfg->stGate.u32DirectorMaxUnlocks;
  u32DirP0Max = pstCfg->stGate.u32DirectorMaxP0NewRootUnlocks;
  if (u32P0Rounds >= u32P0Max)
  {
    uint32 u32P0Consumed = (u32P0Rounds > u32P0Max) ? (u32P0Rounds - u32P0Max) : 0u;
    uint32 u32EffP0Unlocks =
        (u32P0Consumed > u32P0UnlocksUsed) ? u32P0Consumed : u32P0UnlocksUsed;
    if ((DM_TRUE == bP0DistinctRootQualified) && (u32DirP0Max > 0u) && (u32P0Ceil > u32P0Max) &&
        (u32P0Rounds < u32P0Ceil) && (u32Rounds < u32P0Ceil) && (u32EffP0Unlocks < u32DirP0Max))
    {
      return DAO_RW_ACT_DIRECTOR_P0_UNLOCK;
    }
    return DAO_RW_ACT_BOSS_ESCALATE;
  }
  if (u32Rounds >= u32Max)
  {
    uint32 u32Consumed = (u32Rounds > u32Max) ? (u32Rounds - u32Max) : 0u;
    uint32 u32EffUnlocks = (u32Consumed > u32UnlocksUsed) ? u32Consumed : u32UnlocksUsed;
    if (0u == u32DirMax)
    {
      return DAO_RW_ACT_BOSS_ESCALATE;
    }
    if (DAO_PROB_SEVERE == eLatestSev)
    {
      return DAO_RW_ACT_BOSS_ESCALATE;
    }
    if (u32EffUnlocks >= u32DirMax)
    {
      return DAO_RW_ACT_BOSS_ESCALATE;
    }
    return DAO_RW_ACT_DIRECTOR_TRIAGE;
  }
  return DAO_RW_ACT_ALLOW;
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
  uint64 u64CausalFailSeq;
  uint64 u64CausalP0Seq;
  uint64 u64LatestFailSeq;
  dao_prob_level_et eSev;
} dao__rw_fail_item_st;

typedef struct dao__rw_pending_rev
{
  const char *pcTaskId;
  uint64 u64ReviewSeq;
  dao_prob_level_et eLv;
  bool_t bSevere;
  bool_t bPriorP0Closed;
  const dao_json_st *pstNormProbs;
} dao__rw_pending_rev_st;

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
  uint64 u64ExternalResetSeq;
  const dao__rw_pending_rev_st *pstPendingRev;
} dao__rw_filter_st;

typedef struct dao__rw_causal_res
{
  uint32 u32Rounds;
  uint32 u32P0Rounds;
  uint32 u32DirectorUnlocksUsed;
  uint32 u32DirectorP0UnlocksUsed;
  dao_prob_level_et eLatestSev;
  dao_prob_level_et eMaxSev;
  uint64 u64ResetSeq;
  uint64 u64LastRoundFailSeq;
  uint64 u64LastP0RoundFailSeq;
  uint64 u64LatestFailSeq;
  bool_t bPriorP0AllKeyed;
  bool_t bCurRoundP0AllKeyed;
  bool_t bCurRoundPriorClosed;
  bool_t bCurRoundDisjoint;
  bool_t bLatestNonP0PriorClosed;
  bool_t bP0DistinctRootQualified;
  bool_t bAllocFailed;
  dao_sv_st stFailedTasks;
  dao_sv_st stLockedOutputs;
  dao_sv_st stDirUnlockRefs;
  dao_sv_st stDirP0UnlockRefs;
  dao_sv_st stPriorP0Keys;
  dao_sv_st stCurRoundP0Keys;
} dao__rw_causal_res_st;

static void dao__rw_causal_res_init(dm_out dao__rw_causal_res_st *pstR)
{
  memset(pstR, 0, sizeof(*pstR));
  pstR->bPriorP0AllKeyed = DM_TRUE;
  pstR->bCurRoundP0AllKeyed = DM_TRUE;
  pstR->bCurRoundPriorClosed = DM_TRUE;
  pstR->bCurRoundDisjoint = DM_TRUE;
  pstR->bLatestNonP0PriorClosed = DM_TRUE;
  dao_sv_init(&pstR->stFailedTasks);
  dao_sv_init(&pstR->stLockedOutputs);
  dao_sv_init(&pstR->stDirUnlockRefs);
  dao_sv_init(&pstR->stDirP0UnlockRefs);
  dao_sv_init(&pstR->stPriorP0Keys);
  dao_sv_init(&pstR->stCurRoundP0Keys);
  return;
}

static void dao__rw_causal_res_free(dm_io dao__rw_causal_res_st *pstR)
{
  dao_sv_free(&pstR->stFailedTasks);
  dao_sv_free(&pstR->stLockedOutputs);
  dao_sv_free(&pstR->stDirUnlockRefs);
  dao_sv_free(&pstR->stDirP0UnlockRefs);
  dao_sv_free(&pstR->stPriorP0Keys);
  dao_sv_free(&pstR->stCurRoundP0Keys);
  memset(pstR, 0, sizeof(*pstR));
  return;
}

static int dao__rw_cmp_fail_item(dm_in const void *pA, dm_in const void *pB)
{
  const dao__rw_fail_item_st *pstA = (const dao__rw_fail_item_st *)pA;
  const dao__rw_fail_item_st *pstB = (const dao__rw_fail_item_st *)pB;
  const char *pcIdA = (NULL != pstA->pstTask->pcId) ? pstA->pstTask->pcId : "";
  const char *pcIdB = (NULL != pstB->pstTask->pcId) ? pstB->pstTask->pcId : "";
  if (pstA->u64CausalFailSeq < pstB->u64CausalFailSeq)
  {
    return -1;
  }
  if (pstA->u64CausalFailSeq > pstB->u64CausalFailSeq)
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
  return strcmp(pcIdA, pcIdB);
}

static bool_t dao__rw_task_matches_filter(dm_in const dao_call_ctx_st *pstC,
                                          dm_in const dao_task_st *pstT,
                                          dm_in const dao__rw_filter_st *pstF,
                                          dm_io bool_t *pbAllocFailed)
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
      if (DM_FALSE ==
          dao__rw_collect_task_paths(pstT, pstF->bOldArts, pstF->bOldOuts, pstC->pcRoot, &stOldPaths))
      {
        if (NULL != pbAllocFailed)
        {
          *pbAllocFailed = DM_TRUE;
        }
      }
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
  if (DM_TRUE == pstC->pstState->bReviewFoldTruncated)
  {
    pstOut->bAllocFailed = DM_TRUE;
  }
  /* Pass 0: full-chain pass reset scan across ALL reviews of ALL matched tasks */
  u64ResetSeq = pstF->u64ExternalResetSeq;
  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    size_t uR = 0u;

    if (DM_FALSE == dao__rw_task_matches_filter(pstC, pstT, pstF, &pstOut->bAllocFailed))
    {
      continue;
    }
    for (uR = 0u; uR < pstC->pstState->uReviewsLen; uR++)
    {
      const dao_review_st *pstRev = &pstC->pstState->pstReviews[uR];
      if ((NULL != pstRev->pcTask) && (0 == strcmp(pstRev->pcTask, pstT->pcId)) &&
          (DM_TRUE == pstRev->bPass) && (pstRev->u64ReviewSeq <= pstF->u64BeforeSeq) &&
          (pstRev->u64ReviewSeq > u64ResetSeq))
      {
        u64ResetSeq = pstRev->u64ReviewSeq;
      }
    }
  }
  pstOut->u64ResetSeq = u64ResetSeq;
  /* Pass 1: collect unreset failures separating first causal seq vs latest freshness seq */
  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    dao_prob_level_et eTaskSev = DAO_PROB_NONE;
    uint64 u64CausalSeq = 0u;
    uint64 u64CausalP0Seq = 0u;
    uint64 u64LatestSeq = 0u;
    size_t uR = 0u;

    if (DM_FALSE == dao__rw_task_matches_filter(pstC, pstT, pstF, &pstOut->bAllocFailed))
    {
      continue;
    }
    for (uR = 0u; uR < pstC->pstState->uReviewsLen; uR++)
    {
      const dao_review_st *pstRev = &pstC->pstState->pstReviews[uR];
      dao_prob_level_et eLv = DAO_PROB_NONE;
      if ((NULL == pstRev->pcTask) || (0 != strcmp(pstRev->pcTask, pstT->pcId)) ||
          (DM_TRUE == pstRev->bPass) || (pstRev->u64ReviewSeq <= u64ResetSeq) ||
          (pstRev->u64ReviewSeq > pstF->u64BeforeSeq))
      {
        continue;
      }
      eLv = dao__rw_review_severity(pstRev, pstC->pstCfg);
      if (eLv > eTaskSev)
      {
        eTaskSev = eLv;
      }
      if (pstRev->u64ReviewSeq > u64LatestSeq)
      {
        u64LatestSeq = pstRev->u64ReviewSeq;
      }
      if ((eLv >= DAO_PROB_MEDIUM) &&
          ((0u == u64CausalSeq) || (pstRev->u64ReviewSeq < u64CausalSeq)))
      {
        u64CausalSeq = pstRev->u64ReviewSeq;
      }
      if ((DAO_PROB_SEVERE == eLv) &&
          ((0u == u64CausalP0Seq) || (pstRev->u64ReviewSeq < u64CausalP0Seq)))
      {
        u64CausalP0Seq = pstRev->u64ReviewSeq;
      }
    }
    if ((NULL != pstF->pstPendingRev) && (NULL != pstF->pstPendingRev->pcTaskId) &&
        (NULL != pstT->pcId) && (0 == strcmp(pstF->pstPendingRev->pcTaskId, pstT->pcId)) &&
        (pstF->pstPendingRev->u64ReviewSeq > u64ResetSeq) &&
        (pstF->pstPendingRev->u64ReviewSeq <= pstF->u64BeforeSeq))
    {
      dao_prob_level_et eLv = pstF->pstPendingRev->eLv;
      uint64 u64PSeq = pstF->pstPendingRev->u64ReviewSeq;
      if (eLv > eTaskSev)
      {
        eTaskSev = eLv;
      }
      if (u64PSeq > u64LatestSeq)
      {
        u64LatestSeq = u64PSeq;
      }
      if ((eLv >= DAO_PROB_MEDIUM) && ((0u == u64CausalSeq) || (u64PSeq < u64CausalSeq)))
      {
        u64CausalSeq = u64PSeq;
      }
      if ((DAO_PROB_SEVERE == eLv) && ((0u == u64CausalP0Seq) || (u64PSeq < u64CausalP0Seq)))
      {
        u64CausalP0Seq = u64PSeq;
      }
    }
    if (eTaskSev < DAO_PROB_MEDIUM)
    {
      continue;
    }
    if (uFailsLen == uFailsCap)
    {
      size_t uNewCap = (0u == uFailsCap) ? 8u : (uFailsCap * 2u);
      dao__rw_fail_item_st *pstNew = (dao__rw_fail_item_st *)dao__rw_realloc_fails_checked(
          pstFails, uNewCap * sizeof(dao__rw_fail_item_st));
      if (NULL == pstNew)
      {
        pstOut->bAllocFailed = DM_TRUE;
        break;
      }
      pstFails = pstNew;
      uFailsCap = uNewCap;
    }
    pstFails[uFailsLen].pstTask = pstT;
    pstFails[uFailsLen].u64CausalFailSeq = u64CausalSeq;
    pstFails[uFailsLen].u64CausalP0Seq = u64CausalP0Seq;
    pstFails[uFailsLen].u64LatestFailSeq = u64LatestSeq;
    pstFails[uFailsLen].eSev = eTaskSev;
    uFailsLen++;
  }
  if (0u == uFailsLen)
  {
    if (DM_TRUE == pstOut->bAllocFailed)
    {
      pstOut->bPriorP0AllKeyed = DM_FALSE;
      pstOut->bCurRoundP0AllKeyed = DM_FALSE;
      pstOut->bP0DistinctRootQualified = DM_FALSE;
    }
    dao_mem_free(pstFails);
    return;
  }
  qsort(pstFails, uFailsLen, sizeof(dao__rw_fail_item_st), dao__rw_cmp_fail_item);
  for (uIdx = 0u; uIdx < uFailsLen; uIdx++)
  {
    const dao_task_st *pstT = pstFails[uIdx].pstTask;
    uint64 u64CSeq = pstFails[uIdx].u64CausalFailSeq;
    uint64 u64P0Seq = pstFails[uIdx].u64CausalP0Seq;
    uint64 u64LSeq = pstFails[uIdx].u64LatestFailSeq;
    dao_prob_level_et eSev = pstFails[uIdx].eSev;
    bool_t bReworkEarlier = dao__rw_rework_in_earlier(pstFails, uIdx, pstT->pcReworkOf);

    dao__rw_task_p0_attest_st stAtt;
    dao__rw_collect_task_p0_attest(pstC, pstT->pcId, u64ResetSeq, pstF->u64BeforeSeq, &stAtt);
    if ((NULL != pstF->pstPendingRev) && (NULL != pstF->pstPendingRev->pcTaskId) &&
        (NULL != pstT->pcId) && (0 == strcmp(pstF->pstPendingRev->pcTaskId, pstT->pcId)) &&
        (pstF->pstPendingRev->u64ReviewSeq > u64ResetSeq) &&
        (pstF->pstPendingRev->u64ReviewSeq <= pstF->u64BeforeSeq))
    {
      dao__rw_merge_current_review_attest(pstC, pstF->pstPendingRev->eLv,
                                          pstF->pstPendingRev->bSevere,
                                          pstF->pstPendingRev->bPriorP0Closed,
                                          pstF->pstPendingRev->pstNormProbs, &stAtt);
    }
    if (DM_TRUE == stAtt.bAllocFailed)
    {
      pstOut->bAllocFailed = DM_TRUE;
    }

    if (0u == pstOut->u32Rounds)
    {
      pstOut->u32Rounds = 1u;
      pstOut->u64LastRoundFailSeq = u64CSeq;
      pstOut->eLatestSev = eSev;
      pstOut->bLatestNonP0PriorClosed = stAtt.bAllFailRevQcPriorClosed;
    }
    else if ((pstT->u64StartSeq > pstOut->u64LastRoundFailSeq) || (DM_TRUE == bReworkEarlier))
    {
      pstOut->u32Rounds++;
      pstOut->u64LastRoundFailSeq = u64CSeq;
      pstOut->eLatestSev = eSev;
      pstOut->bLatestNonP0PriorClosed = stAtt.bAllFailRevQcPriorClosed;
    }
    else
    {
      if (u64CSeq > pstOut->u64LastRoundFailSeq)
      {
        pstOut->u64LastRoundFailSeq = u64CSeq;
      }
      if (eSev > pstOut->eLatestSev)
      {
        pstOut->eLatestSev = eSev;
      }
      if (DM_FALSE == stAtt.bAllFailRevQcPriorClosed)
      {
        pstOut->bLatestNonP0PriorClosed = DM_FALSE;
      }
    }
    if (eSev > pstOut->eMaxSev)
    {
      pstOut->eMaxSev = eSev;
    }
    if (DAO_PROB_SEVERE == eSev)
    {
      uint64 u64EffP0Seq = (u64P0Seq > 0u) ? u64P0Seq : u64CSeq;
      size_t uK = 0u;
      if (0u == pstOut->u32P0Rounds)
      {
        pstOut->u32P0Rounds = 1u;
        pstOut->u64LastP0RoundFailSeq = u64EffP0Seq;
        pstOut->bCurRoundP0AllKeyed = DM_TRUE;
        pstOut->bCurRoundPriorClosed = DM_TRUE;
        pstOut->bCurRoundDisjoint = DM_TRUE;
      }
      else if ((pstT->u64StartSeq > pstOut->u64LastP0RoundFailSeq) || (DM_TRUE == bReworkEarlier))
      {
        for (uK = 0u; uK < pstOut->stCurRoundP0Keys.uLen; uK++)
        {
          if ((DM_FALSE == dao_sv_contains(&pstOut->stPriorP0Keys,
                                           pstOut->stCurRoundP0Keys.ppcItems[uK])) &&
              (DAO_ERR_OK != dao__rw_sv_push_checked(&pstOut->stPriorP0Keys,
                                                     pstOut->stCurRoundP0Keys.ppcItems[uK],
                                                     DAO_RW_OOM_PRIOR_MERGE)))
          {
            pstOut->bAllocFailed = DM_TRUE;
            pstOut->bPriorP0AllKeyed = DM_FALSE;
            pstOut->bCurRoundDisjoint = DM_FALSE;
          }
        }
        dao_sv_free(&pstOut->stCurRoundP0Keys);
        dao_sv_init(&pstOut->stCurRoundP0Keys);
        if (DM_FALSE == pstOut->bCurRoundP0AllKeyed)
        {
          pstOut->bPriorP0AllKeyed = DM_FALSE;
        }
        pstOut->u32P0Rounds++;
        pstOut->u64LastP0RoundFailSeq = u64EffP0Seq;
        pstOut->bCurRoundP0AllKeyed = DM_TRUE;
        pstOut->bCurRoundPriorClosed = DM_TRUE;
        pstOut->bCurRoundDisjoint = DM_TRUE;
      }
      else if (u64EffP0Seq > pstOut->u64LastP0RoundFailSeq)
      {
        pstOut->u64LastP0RoundFailSeq = u64EffP0Seq;
      }
      if ((DM_FALSE == stAtt.bHasP0Rev) || (DM_FALSE == stAtt.bAllP0ItemsKeyed))
      {
        pstOut->bCurRoundP0AllKeyed = DM_FALSE;
      }
      if (DM_FALSE == stAtt.bAllP0RevQcPriorClosed)
      {
        pstOut->bCurRoundPriorClosed = DM_FALSE;
      }
      for (uK = 0u; uK < stAtt.stKeys.uLen; uK++)
      {
        if (DM_TRUE == dao_sv_contains(&pstOut->stPriorP0Keys, stAtt.stKeys.ppcItems[uK]))
        {
          pstOut->bCurRoundDisjoint = DM_FALSE;
        }
        if ((DM_FALSE == dao_sv_contains(&pstOut->stCurRoundP0Keys, stAtt.stKeys.ppcItems[uK])) &&
            (DAO_ERR_OK != dao__rw_sv_push_checked(&pstOut->stCurRoundP0Keys,
                                                   stAtt.stKeys.ppcItems[uK],
                                                   DAO_RW_OOM_KEY_INSERT)))
        {
          pstOut->bAllocFailed = DM_TRUE;
          pstOut->bCurRoundP0AllKeyed = DM_FALSE;
        }
      }
    }
    dao__rw_task_p0_attest_free(&stAtt);
    if ((NULL != pstT->pcEscalationRef) && ('\0' != pstT->pcEscalationRef[0]))
    {
      const dao_settled_st *pstS = dao_state_find_settled(pstC->pstState, pstT->pcEscalationRef);
      if (NULL != pstS)
      {
        dao_settled_tag_et eTag = DAO_TAG_NONE;
        size_t uTagCnt = 0u;
        dao_rework_parse_settled_tag(pstS->pcContent, &eTag, &uTagCnt);
        if ((1u == uTagCnt) && (DAO_TAG_DIR_UNLOCK == eTag) &&
            (DM_FALSE == dao_sv_contains(&pstOut->stDirUnlockRefs, pstT->pcEscalationRef)))
        {
          if (DAO_ERR_OK != dao_sv_push(&pstOut->stDirUnlockRefs, pstT->pcEscalationRef))
          {
            pstOut->bAllocFailed = DM_TRUE;
          }
          pstOut->u32DirectorUnlocksUsed = (uint32)pstOut->stDirUnlockRefs.uLen;
        }
        else if ((1u == uTagCnt) && (DAO_TAG_DIR_P0_NEW_ROOT_UNLOCK == eTag) &&
                 (DM_FALSE == dao_sv_contains(&pstOut->stDirP0UnlockRefs, pstT->pcEscalationRef)))
        {
          if (DAO_ERR_OK != dao_sv_push(&pstOut->stDirP0UnlockRefs, pstT->pcEscalationRef))
          {
            pstOut->bAllocFailed = DM_TRUE;
          }
          pstOut->u32DirectorP0UnlocksUsed = (uint32)pstOut->stDirP0UnlockRefs.uLen;
        }
      }
    }
    if (u64LSeq > pstOut->u64LatestFailSeq)
    {
      pstOut->u64LatestFailSeq = u64LSeq;
    }
    if ((NULL != pstT->pcId) && (DM_FALSE == dao_sv_contains(&pstOut->stFailedTasks, pstT->pcId)))
    {
      if (DAO_ERR_OK != dao_sv_push(&pstOut->stFailedTasks, pstT->pcId))
      {
        pstOut->bAllocFailed = DM_TRUE;
      }
    }
    if (DM_TRUE == pstT->bHasFinish)
    {
      size_t uO = 0u;
      for (uO = 0u; uO < pstT->stFinish.uOutputsLen; uO++)
      {
        if (DM_FALSE == dao__rw_sv_push_norm_uniq(&pstOut->stLockedOutputs,
                                                  pstT->stFinish.pstOutputs[uO].pcPath,
                                                  pstC->pcRoot, NULL))
        {
          pstOut->bAllocFailed = DM_TRUE;
        }
      }
    }
  }
  if (DM_TRUE == pstOut->bAllocFailed)
  {
    pstOut->bPriorP0AllKeyed = DM_FALSE;
    pstOut->bCurRoundP0AllKeyed = DM_FALSE;
    pstOut->bP0DistinctRootQualified = DM_FALSE;
  }
  else if (DAO_PROB_SEVERE == pstOut->eLatestSev)
  {
    pstOut->bP0DistinctRootQualified =
        ((pstOut->u32P0Rounds >= 2u) && (DM_TRUE == pstOut->bPriorP0AllKeyed) &&
         (DM_TRUE == pstOut->bCurRoundP0AllKeyed) && (DM_TRUE == pstOut->bCurRoundPriorClosed) &&
         (DM_TRUE == pstOut->bCurRoundDisjoint))
            ? DM_TRUE
            : DM_FALSE;
  }
  else if (pstOut->u32P0Rounds >= 2u)
  {
    pstOut->bP0DistinctRootQualified =
        ((DM_TRUE == pstOut->bPriorP0AllKeyed) && (DM_TRUE == pstOut->bCurRoundP0AllKeyed) &&
         (DM_TRUE == pstOut->bLatestNonP0PriorClosed))
            ? DM_TRUE
            : DM_FALSE;
  }
  dao_mem_free(pstFails);
  return;
}

/* ==========================================================================
 * escalation_ref (S-*) 四重防伪 + 4 选 1 互斥单标签校验（DAO-097/127）
 * ========================================================================== */

static dao_err_code_et dao__rw_validate_escalation_ref(dm_in const dao_call_ctx_st *pstC,
                                                       dm_in const char *pcEscRef,
                                                       dm_in const char *pcEpisode,
                                                       dm_in uint64 u64LatestFailSeq,
                                                       dm_in dao_rw_act_et eNeededAct,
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
                     "record a decision via: dao --role 总监 settled action=记录 scope=本期 "
                     "scope_value=<episode> content='...' quote='<quote>'");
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
        "token expired); record a new decision before retrying",
        pcEscRef);
    dao_err_set_hint(pstErr,
                     "record a fresh settled S-* with action=记录 scope=本期 after latest failure");
    return DAO_ERR_GATE;
  }
  if ((DM_FALSE == pstS->bHasActor) || ((DAO_ROLE_DIRECTOR != pstS->stActor.eRole) &&
                                        (DAO_ROLE_USER != pstS->stActor.eRole)))
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "ESCALATION_REF_FORBIDDEN: settled '%s' must be recorded by director/user",
                      pcEscRef);
    return DAO_ERR_GATE;
  }
  if ((pstC->pstCfg->stGate.u32DirectorMaxUnlocks > 0u) ||
      (pstC->pstCfg->stGate.u32DirectorMaxP0NewRootUnlocks > 0u))
  {
    dao_settled_tag_et eTag = DAO_TAG_NONE;
    size_t uTagCnt = 0u;
    dao_rework_parse_settled_tag(pstS->pcContent, &eTag, &uTagCnt);
    if (uTagCnt > 1u)
    {
      (void)dao_err_set(pstErr, DAO_ERR_GATE,
                        "ESCALATION_REF_FORBIDDEN: SETTLED_TAG_CONFLICT: settled '%s' contains "
                        "multiple tags (%zu)",
                        pcEscRef, uTagCnt);
      return DAO_ERR_GATE;
    }
    if ((DAO_TAG_DIR_TOLERATE == eTag) || (DAO_TAG_BOSS_TOLERATE == eTag))
    {
      (void)dao_err_set(pstErr, DAO_ERR_GATE,
                        "ESCALATION_REF_FORBIDDEN: tolerance tag in settled '%s' cannot be used "
                        "as escalation_ref",
                        pcEscRef);
      return DAO_ERR_GATE;
    }
    if (DAO_RW_ACT_DIRECTOR_TRIAGE == eNeededAct)
    {
      if (DAO_TAG_DIR_UNLOCK == eTag)
      {
        return DAO_ERR_OK;
      }
      if ((DAO_TAG_BOSS_UNLOCK == eTag) && (DM_TRUE == dao_rework_boss_auth_ok(pstS)))
      {
        return DAO_ERR_OK;
      }
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "ESCALATION_REF_INVALID: DIRECTOR_TRIAGE_REQUIRED needs [director_r3_unlock] or "
          "[boss_escalation_approved] with user approval in settled '%s'",
          pcEscRef);
      return DAO_ERR_GATE;
    }
    if (DAO_RW_ACT_DIRECTOR_P0_UNLOCK == eNeededAct)
    {
      if (DAO_TAG_DIR_P0_NEW_ROOT_UNLOCK == eTag)
      {
        return DAO_ERR_OK;
      }
      if ((DAO_TAG_BOSS_UNLOCK == eTag) && (DM_TRUE == dao_rework_boss_auth_ok(pstS)))
      {
        return DAO_ERR_OK;
      }
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "ESCALATION_REF_INVALID: DIRECTOR_TRIAGE_REQUIRED (P0 distinct root cause) needs "
          "[director_p0_new_root_unlock] or [boss_escalation_approved] with user approval in "
          "settled '%s'",
          pcEscRef);
      return DAO_ERR_GATE;
    }
    if (DAO_RW_ACT_BOSS_ESCALATE == eNeededAct)
    {
      if ((DAO_TAG_DIR_UNLOCK == eTag) || (DAO_TAG_DIR_P0_NEW_ROOT_UNLOCK == eTag))
      {
        (void)dao_err_set(pstErr, DAO_ERR_GATE,
                          "ESCALATION_REF_FORBIDDEN: BOSS_ESCALATION_REQUIRED rejects "
                          "director-only unlock tag in settled '%s'",
                          pcEscRef);
        return DAO_ERR_GATE;
      }
      if (DAO_ROLE_USER == pstS->stActor.eRole)
      {
        return DAO_ERR_OK;
      }
      if ((DAO_TAG_BOSS_UNLOCK == eTag) && (DM_TRUE == dao_rework_boss_auth_ok(pstS)))
      {
        return DAO_ERR_OK;
      }
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "ESCALATION_REF_FORBIDDEN: BOSS_ESCALATION_REQUIRED needs user role or "
          "[boss_escalation_approved] with substantive user quote in settled '%s'",
          pcEscRef);
      return DAO_ERR_GATE;
    }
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

static void dao__rw_set_limit_err(dm_in const dao_call_ctx_st *pstC, dm_in dao_rw_act_et eAct,
                                  dm_in bool_t bIsExplicitStart, dm_in bool_t bIsFinish,
                                  dm_in const char *pcReworkOf,
                                  dm_in const dao__rw_causal_res_st *pstRes,
                                  dm_out dao_error_st *pstErr)
{
  uint32 u32Max = pstC->pstCfg->stGate.u32MaxReworkRounds;
  uint32 u32P0Max = (pstC->pstCfg->stGate.u32P0MaxReworkRounds > 0u)
                        ? pstC->pstCfg->stGate.u32P0MaxReworkRounds
                        : u32Max;
  uint32 u32P0Ceil = (pstC->pstCfg->stGate.u32P0HardCeilingRounds > u32P0Max)
                         ? pstC->pstCfg->stGate.u32P0HardCeilingRounds
                         : u32P0Max;
  uint32 u32DirMax = pstC->pstCfg->stGate.u32DirectorMaxUnlocks;
  uint32 u32DirP0Max = pstC->pstCfg->stGate.u32DirectorMaxP0NewRootUnlocks;
  bool_t bHasDirMode = ((u32DirMax > 0u) || (u32DirP0Max > 0u)) ? DM_TRUE : DM_FALSE;
  const char *pcRetryVerb = (DM_TRUE == bIsFinish) ? "finish" : "start-task";
  dao_sb_st stIds;
  dao_sb_st stHint;

  dao_sb_init(&stIds);
  dao_sb_init(&stHint);
  dao__rw_join_sv(&pstRes->stFailedTasks, &stIds);

  if ((DAO_RW_ACT_DIRECTOR_P0_UNLOCK == eAct) && (u32DirP0Max > 0u))
  {
    if (DM_TRUE == bIsExplicitStart)
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "[REWORK_LIMIT_REACHED] DIRECTOR_TRIAGE_REQUIRED (P0_DISTINCT_ROOT_CAUSE): reached "
          "%u/%u P0 rounds (hard ceiling %u, rework_of=%s, failed=%s); prior P0 verified closed "
          "by QA — Director may issue [director_p0_new_root_unlock] to repair (P0_TOLERANCE_FORBIDDEN)",
          (unsigned)pstRes->u32P0Rounds, (unsigned)u32P0Max, (unsigned)u32P0Ceil,
          (NULL != pcReworkOf) ? pcReworkOf : "", stIds.pcData);
    }
    else if (DM_TRUE == bIsFinish)
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "REWORK_LIMIT_BYPASS: DIRECTOR_TRIAGE_REQUIRED (P0_DISTINCT_ROOT_CAUSE): finish outputs "
          "overlap circuit-broken chain (%u/%u P0 rounds, hard ceiling %u, failed=%s); Director "
          "may issue [director_p0_new_root_unlock] to repair (P0_TOLERANCE_FORBIDDEN)",
          (unsigned)pstRes->u32P0Rounds, (unsigned)u32P0Max, (unsigned)u32P0Ceil, stIds.pcData);
    }
    else
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "REWORK_LIMIT_BYPASS: DIRECTOR_TRIAGE_REQUIRED (P0_DISTINCT_ROOT_CAUSE, %u/%u P0 rounds, "
          "hard ceiling %u, same-actor design_artifacts overlap failed chain %s without "
          "rework_of); Director may issue [director_p0_new_root_unlock] to repair "
          "(P0_TOLERANCE_FORBIDDEN)",
          (unsigned)pstRes->u32P0Rounds, (unsigned)u32P0Max, (unsigned)u32P0Ceil, stIds.pcData);
    }
    (void)dao_sb_appendf(
        &stHint,
        "DIRECTOR_TRIAGE_REQUIRED (P0 distinct root cause, repair-only): run: dao --role "
        "\xe6\x80\xbb\xe7\x9b\x91 settled action=\xe8\xae\xb0\xe5\xbd\x95 scope=\xe6\x9c\xac\xe6\x9c\x9f "
        "scope_value=<ep> content='[director_p0_new_root_unlock] <reason>' quote='<reason>' and "
        "retry %s with escalation_ref=<S-id> (P0 tolerance is forbidden)",
        pcRetryVerb);
    dao_err_set_hint(pstErr, stHint.pcData);
  }
  else if ((DAO_RW_ACT_DIRECTOR_TRIAGE == eAct) && (u32DirMax > 0u))
  {
    bool_t bNoTol = (DAO_PROB_SEVERE == pstRes->eMaxSev) ? DM_TRUE : DM_FALSE;
    const char *pcActDesc = (DM_TRUE == bNoTol)
                                ? "[director_r3_unlock] (unreset P0 on chain: P0_TOLERANCE_FORBIDDEN)"
                                : "[director_r3_unlock] or [tolerate_and_proceed]";
    if (DM_TRUE == bIsExplicitStart)
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "[REWORK_LIMIT_REACHED] DIRECTOR_TRIAGE_REQUIRED: reached %u/%u rounds "
          "(rework_of=%s, failed=%s); Director must issue %s",
          (unsigned)pstRes->u32Rounds, (unsigned)u32Max,
          (NULL != pcReworkOf) ? pcReworkOf : "", stIds.pcData, pcActDesc);
    }
    else if (DM_TRUE == bIsFinish)
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "REWORK_LIMIT_BYPASS: DIRECTOR_TRIAGE_REQUIRED: finish outputs overlap circuit-broken "
          "chain (%u/%u rounds, failed=%s); Director must issue %s",
          (unsigned)pstRes->u32Rounds, (unsigned)u32Max, stIds.pcData, pcActDesc);
    }
    else
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "REWORK_LIMIT_BYPASS: DIRECTOR_TRIAGE_REQUIRED (%u/%u rounds, same-actor "
          "design_artifacts overlap failed chain %s without rework_of); Director must issue %s",
          (unsigned)pstRes->u32Rounds, (unsigned)u32Max, stIds.pcData, pcActDesc);
    }
    if (DM_TRUE == bNoTol)
    {
      (void)dao_sb_appendf(
          &stHint,
          "DIRECTOR_TRIAGE_REQUIRED (repair-only, unreset P0 on chain): run: dao --role "
          "\xe6\x80\xbb\xe7\x9b\x91 settled action=\xe8\xae\xb0\xe5\xbd\x95 scope=\xe6\x9c\xac\xe6\x9c\x9f "
          "scope_value=<ep> content='[director_r3_unlock] <reason>' quote='<reason>' and retry %s "
          "with escalation_ref=<S-id> (P0 tolerance is forbidden)",
          pcRetryVerb);
    }
    else
    {
      (void)dao_sb_appendf(
          &stHint,
          "DIRECTOR_TRIAGE_REQUIRED: run: dao --role \xe6\x80\xbb\xe7\x9b\x91 settled "
          "action=\xe8\xae\xb0\xe5\xbd\x95 scope=\xe6\x9c\xac\xe6\x9c\x9f scope_value=<ep> "
          "content='[director_r3_unlock] <reason>' quote='<reason>' and retry %s with "
          "escalation_ref=<S-id> (or record '[tolerate_and_proceed] task=<T> <reason>' and run "
          "review tolerance_ref=<S-id>)",
          pcRetryVerb);
    }
    dao_err_set_hint(pstErr, stHint.pcData);
  }
  else if (DM_TRUE == bHasDirMode)
  {
    const char *pcOomTag = (DM_TRUE == pstRes->bAllocFailed) ? " [OOM_FAIL_CLOSED]" : "";
    if (DM_TRUE == bIsExplicitStart)
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "[REWORK_LIMIT_REACHED] BOSS_ESCALATION_REQUIRED%s: reached %u/%u rounds "
          "(rework_of=%s, failed=%s); present A/B/C decision to user",
          pcOomTag, (unsigned)pstRes->u32Rounds, (unsigned)u32Max,
          (NULL != pcReworkOf) ? pcReworkOf : "", stIds.pcData);
    }
    else if (DM_TRUE == bIsFinish)
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "REWORK_LIMIT_BYPASS: BOSS_ESCALATION_REQUIRED%s: finish outputs overlap circuit-broken "
          "chain (%u/%u rounds, failed=%s); present A/B/C decision to user",
          pcOomTag, (unsigned)pstRes->u32Rounds, (unsigned)u32Max, stIds.pcData);
    }
    else
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "REWORK_LIMIT_BYPASS: BOSS_ESCALATION_REQUIRED%s (%u/%u rounds, same-actor "
          "design_artifacts overlap failed chain %s without rework_of); present A/B/C decision to "
          "user",
          pcOomTag, (unsigned)pstRes->u32Rounds, (unsigned)u32Max, stIds.pcData);
    }
    (void)dao_sb_appendf(
        &stHint,
        "BOSS_ESCALATION_REQUIRED: present A/B/C decision to user; after approval run: dao "
        "--role \xe6\x80\xbb\xe7\x9b\x91 settled action=\xe8\xae\xb0\xe5\xbd\x95 "
        "scope=\xe6\x9c\xac\xe6\x9c\x9f scope_value=<ep> content='[boss_escalation_approved] "
        "<reason>' quote='<substantive user quote>' (or --role \xe7\x94\xa8\xe6\x88\xb7) and "
        "retry %s with escalation_ref=<S-id>",
        pcRetryVerb);
    dao_err_set_hint(pstErr, stHint.pcData);
  }
  else
  {
    if (DM_TRUE == bIsExplicitStart)
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "\xe5\xb7\xb2\xe8\xbe\xbe %u \xe8\xbd\xae\xe9\x97\xad\xe7\x8e\xaf\xe4\xb8\x8a\xe9\x99"
          "\x90\xef\xbc\x8c\xe9\xa1\xbb\xe4\xb8\x8a\xe6\x8a\xa5\xe7\x94\xa8\xe6\x88\xb7 A/B/C "
          "[REWORK_LIMIT_REACHED]\xef\xbc\x88rework_of=%s, rounds=%u, failed=%s\xef\xbc\x89",
          (unsigned)u32Max, (NULL != pcReworkOf) ? pcReworkOf : "", (unsigned)pstRes->u32Rounds,
          stIds.pcData);
    }
    else if (DM_TRUE == bIsFinish)
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "REWORK_LIMIT_BYPASS: finish outputs overlap circuit-broken chain (%u/%u rounds, "
          "failed=%s); present A/B/C decision to user and provide escalation_ref=S-*",
          (unsigned)pstRes->u32Rounds, (unsigned)u32Max, stIds.pcData);
    }
    else
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "REWORK_LIMIT_BYPASS: \xe5\xb7\xb2\xe8\xbe\xbe %u \xe8\xbd\xae\xe9\x97\xad\xe7\x8e\xaf"
          "\xe4\xb8\x8a\xe9\x99\x90\xef\xbc\x8c\xe9\xa1\xbb\xe4\xb8\x8a\xe6\x8a\xa5\xe7\x94\xa8"
          "\xe6\x88\xb7 A/B/C\xef\xbc\x88same-actor design_artifacts overlap failed chain %s "
          "without rework_of\xef\xbc\x89",
          (unsigned)u32Max, stIds.pcData);
    }
    (void)dao_sb_appendf(
        &stHint,
        "present A/B/C decision to user; after approval run: dao --role "
        "\xe6\x80\xbb\xe7\x9b\x91 settled action=\xe8\xae\xb0\xe5\xbd\x95 "
        "scope=\xe6\x9c\xac\xe6\x9c\x9f scope_value=<ep> content='...' quote='<user quote>' "
        "and retry %s with escalation_ref=<S-id>",
        pcRetryVerb);
    dao_err_set_hint(pstErr, stHint.pcData);
  }
  dao_sb_free(&stIds);
  dao_sb_free(&stHint);
  return;
}

static dao_err_code_et dao__rw_check_start_explicit(dm_in const dao_call_ctx_st *pstC,
                                                    dm_in const dao_rework_start_req_st *pstReq,
                                                    dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstFrom = pstReq->pstReworkFrom;
  const dao_review_st *pstFromLatest = NULL;
  dao_sv_st stFromPaths;
  dao__rw_filter_st stF;
  dao__rw_causal_res_st stRes;
  dao_rw_act_et eAct = DAO_RW_ACT_ALLOW;
  dao_err_code_et eRc = DAO_ERR_OK;

  pstFromLatest = dao__rw_latest_review(pstC->pstState, pstFrom->pcId, UINT64_MAX);
  if ((NULL == pstFromLatest) || (DM_TRUE == pstFromLatest->bPass) ||
      (dao__rw_task_unreset_max_severity(pstC->pstState, pstFrom->pcId, 0u, UINT64_MAX,
                                         pstC->pstCfg) < DAO_PROB_MEDIUM))
  {
    return DAO_ERR_OK;
  }
  {
    bool_t bCollectOom = DM_FALSE;
    dao_sv_init(&stFromPaths);
    if (DM_FALSE ==
        dao__rw_collect_task_paths(pstFrom, DM_TRUE, DM_TRUE, pstC->pcRoot, &stFromPaths))
    {
      bCollectOom = DM_TRUE;
    }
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
    if (DM_TRUE == bCollectOom)
    {
      stRes.bAllocFailed = DM_TRUE;
    }
    dao_sv_free(&stFromPaths);
  }

  eAct = dao__rw_tier_action(pstC->pstCfg, stRes.u32Rounds, stRes.u32P0Rounds, stRes.eLatestSev,
                             stRes.u32DirectorUnlocksUsed, stRes.u32DirectorP0UnlocksUsed,
                             stRes.bP0DistinctRootQualified, stRes.bAllocFailed);
  if (DAO_RW_ACT_ALLOW != eAct)
  {
    if ((NULL != pstReq->pcEscalationRef) && ('\0' != pstReq->pcEscalationRef[0]))
    {
      eRc = dao__rw_validate_escalation_ref(pstC, pstReq->pcEscalationRef, pstReq->pcEpisode,
                                            stRes.u64LatestFailSeq, eAct, pstErr);
    }
    else
    {
      dao__rw_set_limit_err(pstC, eAct, DM_TRUE, DM_FALSE, pstFrom->pcId, &stRes, pstErr);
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
  dao_rw_act_et eSameAct = DAO_RW_ACT_ALLOW;
  dao_rw_act_et eCrossAct = DAO_RW_ACT_ALLOW;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sv_init(&stNewArts);
  if (DM_FALSE ==
      dao__rw_collect_sv(pstReq->pstDesignArtifacts, pstC->pcRoot, pstReq->pcWorkCwd, &stNewArts))
  {
    dao_sv_free(&stNewArts);
    dao__rw_causal_res_init(&stSame);
    stSame.bAllocFailed = DM_TRUE;
    dao__rw_set_limit_err(pstC, DAO_RW_ACT_BOSS_ESCALATE, DM_FALSE, DM_FALSE, NULL, &stSame,
                          pstErr);
    dao__rw_causal_res_free(&stSame);
    return DAO_ERR_GATE;
  }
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

  eSameAct = dao__rw_tier_action(pstC->pstCfg, stSame.u32Rounds, stSame.u32P0Rounds,
                                 stSame.eLatestSev, stSame.u32DirectorUnlocksUsed,
                                 stSame.u32DirectorP0UnlocksUsed, stSame.bP0DistinctRootQualified,
                                 stSame.bAllocFailed);
  if (DAO_RW_ACT_ALLOW != eSameAct)
  {
    if ((NULL != pstReq->pcEscalationRef) && ('\0' != pstReq->pcEscalationRef[0]))
    {
      eRc = dao__rw_validate_escalation_ref(pstC, pstReq->pcEscalationRef, pstReq->pcEpisode,
                                            stSame.u64LatestFailSeq, eSameAct, pstErr);
    }
    else
    {
      dao__rw_set_limit_err(pstC, eSameAct, DM_FALSE, DM_FALSE, NULL, &stSame, pstErr);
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
  eCrossAct = dao__rw_tier_action(pstC->pstCfg, stCross.u32Rounds, stCross.u32P0Rounds,
                                  stCross.eLatestSev, stCross.u32DirectorUnlocksUsed,
                                  stCross.u32DirectorP0UnlocksUsed,
                                  stCross.bP0DistinctRootQualified, stCross.bAllocFailed);
  if (DAO_RW_ACT_ALLOW != eCrossAct)
  {
    bool_t bEscOk = DM_FALSE;
    if ((NULL != pstReq->pcEscalationRef) && ('\0' != pstReq->pcEscalationRef[0]))
    {
      dao_error_st stTmpErr;
      dao_err_clear(&stTmpErr);
      if (DAO_ERR_OK == dao__rw_validate_escalation_ref(pstC, pstReq->pcEscalationRef,
                                                        pstReq->pcEpisode,
                                                        stCross.u64LatestFailSeq, eCrossAct,
                                                        &stTmpErr))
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
    dao_rw_act_et eAct = DAO_RW_ACT_ALLOW;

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
        (dao__rw_task_unreset_max_severity(pstC->pstState, pstSeed->pcId, 0u, UINT64_MAX,
                                           pstC->pstCfg) < DAO_PROB_MEDIUM))
    {
      continue;
    }
    {
      bool_t bSeedOom = DM_FALSE;
      dao_sv_init(&stSeedOuts);
      if (DM_FALSE ==
          dao__rw_collect_task_paths(pstSeed, DM_FALSE, DM_TRUE, pstC->pcRoot, &stSeedOuts))
      {
        bSeedOom = DM_TRUE;
      }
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
      if (DM_TRUE == bSeedOom)
      {
        stRes.bAllocFailed = DM_TRUE;
      }
      dao_sv_free(&stSeedOuts);
    }

    eAct = dao__rw_tier_action(pstC->pstCfg, stRes.u32Rounds, stRes.u32P0Rounds, stRes.eLatestSev,
                               stRes.u32DirectorUnlocksUsed, stRes.u32DirectorP0UnlocksUsed,
                               stRes.bP0DistinctRootQualified, stRes.bAllocFailed);
    if (DAO_RW_ACT_ALLOW != eAct)
    {
      bool_t bEscOk = DM_FALSE;
      if ((NULL != pstReq->pcEscalationRef) && ('\0' != pstReq->pcEscalationRef[0]))
      {
        dao_error_st stTmpErr;
        dao_err_clear(&stTmpErr);
        if (DAO_ERR_OK == dao__rw_validate_escalation_ref(pstC, pstReq->pcEscalationRef,
                                                          pstReq->pcEpisode,
                                                          stRes.u64LatestFailSeq, eAct, &stTmpErr))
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
  if (DM_TRUE == pstC->pstState->bReviewFoldTruncated)
  {
    dao__rw_causal_res_st stOomRes;
    dao__rw_causal_res_init(&stOomRes);
    stOomRes.bAllocFailed = DM_TRUE;
    dao__rw_set_limit_err(pstC, DAO_RW_ACT_BOSS_ESCALATE,
                          (NULL != pstReq->pstReworkFrom) ? DM_TRUE : DM_FALSE, DM_FALSE,
                          (NULL != pstReq->pstReworkFrom) ? pstReq->pstReworkFrom->pcId : NULL,
                          &stOomRes, pstErr);
    dao__rw_causal_res_free(&stOomRes);
    return DAO_ERR_GATE;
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
  if (DM_TRUE == pstC->pstState->bReviewFoldTruncated)
  {
    dao__rw_causal_res_init(&stRes);
    stRes.bAllocFailed = DM_TRUE;
    dao__rw_set_limit_err(pstC, DAO_RW_ACT_BOSS_ESCALATE, DM_FALSE, DM_TRUE, NULL, &stRes, pstErr);
    dao__rw_causal_res_free(&stRes);
    return DAO_ERR_GATE;
  }
  pcEffEsc = ((NULL != pcEscalationRef) && ('\0' != pcEscalationRef[0])) ? pcEscalationRef
                                                                         : pstTask->pcEscalationRef;
  dao_sv_init(&stNewOuts);
  if (DM_FALSE == dao__rw_collect_sv(pstOutPaths, pstC->pcRoot, NULL, &stNewOuts))
  {
    dao_sv_free(&stNewOuts);
    dao__rw_causal_res_init(&stRes);
    stRes.bAllocFailed = DM_TRUE;
    dao__rw_set_limit_err(pstC, DAO_RW_ACT_BOSS_ESCALATE, DM_FALSE, DM_TRUE, NULL, &stRes, pstErr);
    dao__rw_causal_res_free(&stRes);
    return DAO_ERR_GATE;
  }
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

  {
    dao_rw_act_et eAct = dao__rw_tier_action(pstC->pstCfg, stRes.u32Rounds, stRes.u32P0Rounds,
                                             stRes.eLatestSev, stRes.u32DirectorUnlocksUsed,
                                             stRes.u32DirectorP0UnlocksUsed,
                                             stRes.bP0DistinctRootQualified, stRes.bAllocFailed);
    if (DAO_RW_ACT_ALLOW != eAct)
    {
      if ((NULL != pcEffEsc) && ('\0' != pcEffEsc[0]))
      {
        eRc = dao__rw_validate_escalation_ref(pstC, pcEffEsc, pstTask->pcEpisode,
                                              stRes.u64LatestFailSeq, eAct, pstErr);
      }
      else
      {
        dao__rw_set_limit_err(pstC, eAct, DM_FALSE, DM_TRUE, NULL, &stRes, pstErr);
        eRc = DAO_ERR_GATE;
      }
    }
  }
  dao__rw_causal_res_free(&stRes);
  return eRc;
}

void dao_rework_eval_task_action(dm_in const dao_call_ctx_st *pstC,
                                 dm_in const dao_task_st *pstTask,
                                 dm_out dao_rw_act_et *peOutAct,
                                 dm_out uint32 *pu32OutRounds,
                                 dm_out bool_t *pbOutHasUnresetP0)
{
  dao_sv_st stCurPaths;
  dao__rw_filter_st stF;
  dao__rw_causal_res_st stRes;
  uint64 u64CleanResetSeq = 0u;
  bool_t bHasP0 = DM_FALSE;
  size_t uT = 0u;
  size_t uR = 0u;

  if (NULL != peOutAct)
  {
    *peOutAct = DAO_RW_ACT_ALLOW;
  }
  if (NULL != pu32OutRounds)
  {
    *pu32OutRounds = 0u;
  }
  if (NULL != pbOutHasUnresetP0)
  {
    *pbOutHasUnresetP0 = DM_FALSE;
  }
  if ((NULL == pstC) || (NULL == pstTask))
  {
    return;
  }
  {
    bool_t bCollectOom = DM_FALSE;
    dao_sv_init(&stCurPaths);
    if (DM_FALSE ==
        dao__rw_collect_task_paths(pstTask, DM_TRUE, DM_TRUE, pstC->pcRoot, &stCurPaths))
    {
      bCollectOom = DM_TRUE;
    }
    memset(&stF, 0, sizeof(stF));
    stF.pcEpisode = pstTask->pcEpisode;
    stF.pcStage = pstTask->pcStage;
    stF.pcRootId = dao__rw_root_id(pstC->pstState, pstTask);
    stF.bMatchOverlap = (stCurPaths.uLen > 0u) ? DM_TRUE : DM_FALSE;
    stF.bUnionRootOrOverlap = DM_TRUE;
    stF.bOldArts = DM_TRUE;
    stF.bOldOuts = DM_TRUE;
    stF.pstTargetPaths = &stCurPaths;
    stF.pcExcludeTaskId = NULL;
    stF.u64BeforeSeq = UINT64_MAX;

    dao__rw_causal_res_init(&stRes);
    dao__rw_eval_causal(pstC, &stF, &stRes);
    if (DM_TRUE == bCollectOom)
    {
      stRes.bAllocFailed = DM_TRUE;
    }
  }

  /* Pass 1: find latest clean non-tolerated pass=true across all matched tasks */
  for (uT = 0u; uT < pstC->pstState->uTasksLen; uT++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uT];
    if (DM_FALSE == dao__rw_task_matches_filter(pstC, pstT, &stF, &stRes.bAllocFailed))
    {
      continue;
    }
    for (uR = 0u; uR < pstC->pstState->uReviewsLen; uR++)
    {
      const dao_review_st *pstRev = &pstC->pstState->pstReviews[uR];
      if ((NULL != pstRev->pcTask) && (0 == strcmp(pstRev->pcTask, pstT->pcId)) &&
          (DM_TRUE == pstRev->bPass) && (DM_FALSE == pstRev->bTolerated) &&
          (pstRev->u64ReviewSeq > u64CleanResetSeq))
      {
        u64CleanResetSeq = pstRev->u64ReviewSeq;
      }
    }
  }
  /* Pass 2: scan ALL failing reviews of ALL matched tasks after u64CleanResetSeq for any P0 */
  for (uT = 0u; (DM_FALSE == bHasP0) && (uT < pstC->pstState->uTasksLen); uT++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uT];
    if (DM_FALSE == dao__rw_task_matches_filter(pstC, pstT, &stF, &stRes.bAllocFailed))
    {
      continue;
    }
    for (uR = 0u; uR < pstC->pstState->uReviewsLen; uR++)
    {
      const dao_review_st *pstRev = &pstC->pstState->pstReviews[uR];
      if ((NULL != pstRev->pcTask) && (0 == strcmp(pstRev->pcTask, pstT->pcId)) &&
          (DM_FALSE == pstRev->bPass) && (pstRev->u64ReviewSeq > u64CleanResetSeq) &&
          (DAO_PROB_SEVERE == dao__rw_review_severity(pstRev, pstC->pstCfg)))
      {
        bHasP0 = DM_TRUE;
        break;
      }
    }
  }
  if (DM_TRUE == stRes.bAllocFailed)
  {
    bHasP0 = DM_TRUE;
  }
  if (NULL != peOutAct)
  {
    *peOutAct = dao__rw_tier_action(pstC->pstCfg, stRes.u32Rounds, stRes.u32P0Rounds,
                                    stRes.eLatestSev, stRes.u32DirectorUnlocksUsed,
                                    stRes.u32DirectorP0UnlocksUsed,
                                    stRes.bP0DistinctRootQualified, stRes.bAllocFailed);
  }
  if (NULL != pu32OutRounds)
  {
    *pu32OutRounds = stRes.u32Rounds;
  }
  if (NULL != pbOutHasUnresetP0)
  {
    *pbOutHasUnresetP0 = bHasP0;
  }
  dao__rw_causal_res_free(&stRes);
  dao_sv_free(&stCurPaths);
  return;
}

static bool_t dao__rw_is_ancestor(dm_in const dao_state_st *pstState,
                                  dm_in const char *pcAncTaskId,
                                  dm_in const dao_task_st *pstDesc)
{
  const dao_task_st *pstCur = pstDesc;
  size_t uHops = 0u;

  if ((NULL == pstState) || (NULL == pcAncTaskId) || (NULL == pstCur))
  {
    return DM_FALSE;
  }
  while ((NULL != pstCur->pcReworkOf) && ('\0' != pstCur->pcReworkOf[0]) && (uHops < 64u))
  {
    if (0 == strcmp(pstCur->pcReworkOf, pcAncTaskId))
    {
      return DM_TRUE;
    }
    pstCur = dao_state_find_task(pstState, pstCur->pcReworkOf);
    if (NULL == pstCur)
    {
      break;
    }
    uHops++;
  }
  return DM_FALSE;
}

dao_json_st *dao_rework_collect_tolerated_debts_json(dm_in const dao_state_st *pstState,
                                                     dm_in const char *pcEpisodeOpt,
                                                     dm_in const char *pcTaskOpt)
{
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (NULL == pstState))
  {
    return pstArr;
  }
  for (uIdx = 0u; uIdx < pstState->uReviewsLen; uIdx++)
  {
    const dao_review_st *pstR = &pstState->pstReviews[uIdx];
    const dao_task_st *pstT = NULL;
    const dao_settled_st *pstS = NULL;
    const char *pcEp = NULL;
    bool_t bCleared = DM_FALSE;
    size_t uK = 0u;
    dao_json_st *pstItem = NULL;
    char acRt[32];

    if ((DM_FALSE == pstR->bPass) || (DM_FALSE == pstR->bTolerated))
    {
      continue;
    }
    pstT = dao_state_find_task(pstState, pstR->pcTask);
    pcEp = ((NULL != pstT) && (NULL != pstT->pcEpisode)) ? pstT->pcEpisode : pstR->pcEpisode;
    if ((NULL != pcEpisodeOpt) && ('\0' != pcEpisodeOpt[0]) &&
        ((NULL == pcEp) || (0 != strcmp(pcEp, pcEpisodeOpt))))
    {
      continue;
    }
    if ((NULL != pcTaskOpt) && ('\0' != pcTaskOpt[0]) &&
        ((NULL == pstR->pcTask) || (0 != strcmp(pstR->pcTask, pcTaskOpt))))
    {
      continue;
    }
    /* Clearance 1: S-* missing or revoked */
    pstS = (NULL != pstR->pcToleranceRef)
               ? dao_state_find_settled(pstState, pstR->pcToleranceRef)
               : NULL;
    if ((NULL == pstS) || ((NULL != pstS->pcRevoked) && ('\0' != pstS->pcRevoked[0])))
    {
      continue;
    }
    /* Clearance 2 & 3: later clean non-tolerated pass on same task or descendant task */
    for (uK = 0u; uK < pstState->uReviewsLen; uK++)
    {
      const dao_review_st *pstLater = &pstState->pstReviews[uK];
      if ((DM_FALSE == pstLater->bPass) || (DM_TRUE == pstLater->bTolerated) ||
          (pstLater->u64ReviewSeq <= pstR->u64ReviewSeq) || (NULL == pstLater->pcTask))
      {
        continue;
      }
      if ((NULL != pstR->pcTask) && (0 == strcmp(pstLater->pcTask, pstR->pcTask)))
      {
        bCleared = DM_TRUE;
        break;
      }
      {
        const dao_task_st *pstLaterT = dao_state_find_task(pstState, pstLater->pcTask);
        if ((NULL != pstLaterT) && (DM_TRUE == dao__rw_is_ancestor(pstState, pstR->pcTask, pstLaterT)))
        {
          bCleared = DM_TRUE;
          break;
        }
      }
    }
    if (DM_TRUE == bCleared)
    {
      continue;
    }
    dao_plat_format_local_time(pstR->i64At, acRt, sizeof(acRt));
    pstItem = dao_json_new_obj();
    if ((NULL == pstItem) ||
        (DAO_ERR_OK != dao_brief_set_str(pstItem, "task", (NULL != pstR->pcTask) ? pstR->pcTask : "")) ||
        (DAO_ERR_OK != dao_brief_set_str(pstItem, "episode", (NULL != pcEp) ? pcEp : "")) ||
        (DAO_ERR_OK != dao_brief_set_str(pstItem, "stage",
                                         ((NULL != pstT) && (NULL != pstT->pcStage)) ? pstT->pcStage : "")) ||
        (DAO_ERR_OK != dao_brief_set_str(pstItem, "review", (NULL != pstR->pcId) ? pstR->pcId : "")) ||
        (DAO_ERR_OK != dao_brief_set_str(pstItem, "orig_review",
                                         (NULL != pstR->pcToleratedOrigReview) ? pstR->pcToleratedOrigReview : "")) ||
        (DAO_ERR_OK != dao_brief_set_str(pstItem, "tolerance_ref",
                                         (NULL != pstR->pcToleranceRef) ? pstR->pcToleranceRef : "")) ||
        (DAO_ERR_OK != dao_brief_set_str(pstItem, "defect",
                                         ((NULL != pstS->pcContent) && ('\0' != pstS->pcContent[0]))
                                             ? pstS->pcContent
                                             : ((NULL != pstR->pcNote) ? pstR->pcNote : ""))) ||
        (DAO_ERR_OK != dao_brief_set_str(pstItem, "by",
                                         ((DM_TRUE == pstR->bHasActor) && (NULL != pstR->stActor.pcName) &&
                                          ('\0' != pstR->stActor.pcName[0]))
                                             ? pstR->stActor.pcName
                                             : ((NULL != pstR->pcSrc) ? pstR->pcSrc : ""))) ||
        (DAO_ERR_OK != dao_brief_set_str(pstItem, "time", acRt)))
    {
      dao_json_free(pstItem);
      dao_json_free(pstArr);
      return NULL;
    }
    if (DAO_ERR_OK != dao_brief_attach_arr(pstArr, pstItem))
    {
      dao_json_free(pstArr);
      return NULL;
    }
  }
  return pstArr;
}

void dao_rework_attach_review_breaker(dm_in const dao_call_ctx_st *pstC,
                                      dm_in const dao_task_st *pstTask,
                                      dm_in dao_prob_level_et eCurLv, dm_in bool_t bCurSevere,
                                      dm_in bool_t bCurPriorP0Closed,
                                      dm_in const dao_json_st *pstCurNormProbs,
                                      dm_io dao_json_st *pstOut)
{
  uint32 u32Max = 0u;
  dao_sv_st stCurPaths;
  dao__rw_filter_st stF;
  dao__rw_pending_rev_st stPending;
  dao__rw_causal_res_st stRes;
  dao_rw_act_et eAct = DAO_RW_ACT_ALLOW;

  if ((NULL == pstC) || (NULL == pstTask) || (NULL == pstOut) || (eCurLv < DAO_PROB_MEDIUM))
  {
    return;
  }
  u32Max = pstC->pstCfg->stGate.u32MaxReworkRounds;
  if (0u == u32Max)
  {
    return;
  }
  {
    bool_t bCollectOom = DM_FALSE;
    dao_sv_init(&stCurPaths);
    if (DM_FALSE ==
        dao__rw_collect_task_paths(pstTask, DM_TRUE, DM_TRUE, pstC->pcRoot, &stCurPaths))
    {
      bCollectOom = DM_TRUE;
    }
    memset(&stPending, 0, sizeof(stPending));
    stPending.pcTaskId = pstTask->pcId;
    stPending.u64ReviewSeq = (uint64)pstC->pstState->uEvents + 1u;
    stPending.eLv = eCurLv;
    stPending.bSevere = bCurSevere;
    stPending.bPriorP0Closed = bCurPriorP0Closed;
    stPending.pstNormProbs = pstCurNormProbs;

    memset(&stF, 0, sizeof(stF));
    stF.pcEpisode = pstTask->pcEpisode;
    stF.pcStage = pstTask->pcStage;
    stF.pcRootId = dao__rw_root_id(pstC->pstState, pstTask);
    stF.bMatchOverlap = (stCurPaths.uLen > 0u) ? DM_TRUE : DM_FALSE;
    stF.bUnionRootOrOverlap = DM_TRUE;
    stF.bOldArts = DM_TRUE;
    stF.bOldOuts = DM_TRUE;
    stF.pstTargetPaths = &stCurPaths;
    stF.pcExcludeTaskId = NULL;
    stF.u64BeforeSeq = UINT64_MAX;
    stF.pstPendingRev = &stPending;

    dao__rw_causal_res_init(&stRes);
    dao__rw_eval_causal(pstC, &stF, &stRes);
    if (DM_TRUE == bCollectOom)
    {
      stRes.bAllocFailed = DM_TRUE;
    }
    dao_sv_free(&stCurPaths);
  }

  eAct = dao__rw_tier_action(pstC->pstCfg, stRes.u32Rounds, stRes.u32P0Rounds, stRes.eLatestSev,
                             stRes.u32DirectorUnlocksUsed, stRes.u32DirectorP0UnlocksUsed,
                             stRes.bP0DistinctRootQualified, stRes.bAllocFailed);
  if (DAO_RW_ACT_ALLOW == eAct)
  {
    if ((2u == stRes.u32Rounds) && (u32Max >= 3u))
    {
      dao_json_st *pstAdv = dao_json_new_obj();
      dao_jset_int(pstAdv, "rounds", 2);
      dao_jset_int(pstAdv, "max_rounds", (int64)u32Max);
      dao_jset_int(pstAdv, "director_triage_at", (int64)u32Max);
      dao_jset_str(pstAdv, "severity", dao_prob_level_zh(stRes.eLatestSev));
      dao_jset_str(
          pstAdv, "hint",
          (DAO_PROB_SEVERE == stRes.eMaxSev)
              ? "R2 failed; R3 rework allowed (unreset P0 on chain: P0_TOLERANCE_FORBIDDEN)"
              : "R2 failed; R3 rework allowed, or Director may issue [tolerate_and_proceed] "
                "early if non-P0");
      (void)dao_json_obj_set(pstOut, "rework_advisory", pstAdv);
    }
  }
  else
  {
    dao_json_st *pstBrk = dao_json_new_obj();
    uint32 u32P0Max = (pstC->pstCfg->stGate.u32P0MaxReworkRounds > 0u)
                          ? pstC->pstCfg->stGate.u32P0MaxReworkRounds
                          : u32Max;
    uint32 u32P0Ceil = (pstC->pstCfg->stGate.u32P0HardCeilingRounds > u32P0Max)
                           ? pstC->pstCfg->stGate.u32P0HardCeilingRounds
                           : u32P0Max;
    if ((NULL != pstTask->pcId) &&
        (DM_FALSE == dao_sv_contains(&stRes.stFailedTasks, pstTask->pcId)))
    {
      (void)dao_sv_push(&stRes.stFailedTasks, pstTask->pcId);
    }
    dao_jset_bool(pstBrk, "tripped", DM_TRUE);
    dao_jset_int(pstBrk, "rounds", (int64)stRes.u32Rounds);
    dao_jset_int(pstBrk, "max_rounds", (int64)u32Max);
    if (stRes.u32P0Rounds > 0u)
    {
      dao_jset_int(pstBrk, "p0_rounds", (int64)stRes.u32P0Rounds);
      dao_jset_int(pstBrk, "p0_hard_ceiling_rounds", (int64)u32P0Ceil);
    }
    dao_jset_opt_str(pstBrk, "episode", pstTask->pcEpisode);
    dao_jset_opt_str(pstBrk, "stage", pstTask->pcStage);
    dao_jset_sv(pstBrk, "failed_tasks", &stRes.stFailedTasks);
    if (DAO_RW_ACT_DIRECTOR_P0_UNLOCK == eAct)
    {
      dao_json_st *pstAllow = dao_json_new_arr();
      (void)dao_json_arr_push(pstAllow, dao_json_new_str("director_p0_new_root_unlock"));
      dao_jset_str(pstBrk, "action_required", "DIRECTOR_TRIAGE_REQUIRED");
      dao_jset_str(pstBrk, "triage_reason", "P0_DISTINCT_ROOT_CAUSE");
      dao_jset_bool(pstBrk, "prior_p0_closed", DM_TRUE);
      dao_jset_bool(pstBrk, "tolerance_forbidden", DM_TRUE);
      (void)dao_json_obj_set(pstBrk, "allowed_actions", pstAllow);
    }
    else if (DAO_RW_ACT_DIRECTOR_TRIAGE == eAct)
    {
      dao_json_st *pstAllow = dao_json_new_arr();
      (void)dao_json_arr_push(pstAllow, dao_json_new_str("director_r3_unlock"));
      if (DAO_PROB_SEVERE != stRes.eMaxSev)
      {
        (void)dao_json_arr_push(pstAllow, dao_json_new_str("tolerate_and_proceed"));
      }
      else
      {
        dao_jset_bool(pstBrk, "tolerance_forbidden", DM_TRUE);
      }
      dao_jset_str(pstBrk, "action_required", "DIRECTOR_TRIAGE_REQUIRED");
      (void)dao_json_obj_set(pstBrk, "allowed_actions", pstAllow);
    }
    else
    {
      bool_t bLegacyMode = ((0u == pstC->pstCfg->stGate.u32DirectorMaxUnlocks) &&
                            (0u == pstC->pstCfg->stGate.u32DirectorMaxP0NewRootUnlocks))
                               ? DM_TRUE
                               : DM_FALSE;
      dao_jset_str(pstBrk, "action_required",
                   (DM_TRUE == bLegacyMode) ? "STOP_AND_ESCALATE_ABC"
                                            : "BOSS_ESCALATION_REQUIRED");
      if (DM_TRUE == stRes.bAllocFailed)
      {
        dao_jset_str(pstBrk, "breaker_reason", "OOM_FAIL_CLOSED");
        dao_jset_bool(pstBrk, "tolerance_forbidden", DM_TRUE);
      }
      else if (stRes.u32P0Rounds >= u32P0Max)
      {
        const char *pcReason = "P0_SAME_OR_UNATTESTED_ROOT_CAUSE";
        if ((u32P0Ceil > u32P0Max) &&
            ((stRes.u32P0Rounds >= u32P0Ceil) || (stRes.u32Rounds >= u32P0Ceil)))
        {
          pcReason = "P0_HARD_CEILING_REACHED";
        }
        else if ((DM_TRUE == stRes.bP0DistinctRootQualified) &&
                 (pstC->pstCfg->stGate.u32DirectorMaxP0NewRootUnlocks > 0u))
        {
          pcReason = "P0_UNLOCK_BUDGET_EXHAUSTED";
        }
        dao_jset_str(pstBrk, "breaker_reason", pcReason);
        dao_jset_bool(pstBrk, "tolerance_forbidden", DM_TRUE);
      }
    }
    (void)dao_json_obj_set(pstOut, "rework_circuit_breaker", pstBrk);
  }
  dao__rw_causal_res_free(&stRes);
  return;
}
