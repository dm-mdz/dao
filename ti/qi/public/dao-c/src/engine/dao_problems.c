/**
 ******************************************************************************
 * @file    dao_problems.c
 * @author  dao
 * @version 0.2.0
 * @brief   问题归因、等级四问、去重评价、问题聚类与升级阶梯（对齐 problems.rs）。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <ctype.h>  /* isalnum / tolower */
#include <math.h>   /* fabs */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtol */
#include <string.h> /* strcmp / strlen / memset / memcpy */

/* ==========================================================================
 * 原因属性与等级四问校验
 * ========================================================================== */

bool_t dao_reason_deducts(dm_in dao_reason_et eR)
{
  return ((DAO_REASON_CARD_WRONG == eR) || (DAO_REASON_NOT_WRITTEN == eR) ||
          (DAO_REASON_STYLE == eR))
             ? DM_TRUE
             : DM_FALSE;
}

bool_t dao_reason_period_only(dm_in dao_reason_et eR)
{
  return ((DAO_REASON_TASTE == eR) || (DAO_REASON_TOLERATE == eR) || (DAO_REASON_UNKNOWN == eR))
             ? DM_TRUE
             : DM_FALSE;
}

const char *dao_prob_ladder(dm_in size_t uTimes)
{
  if (uTimes <= 1u)
  {
    return "\xe6\x9c\xac\xe6\x9c\x9f\xe4\xbf\xae\xe6\xad\xa3";
  }
  if (2u == uTimes)
  {
    return "\xe5\x86\x99\xe8\xbf\x9b\xe5\x8d\xa1";
  }
  if (3u == uTimes)
  {
    return "\xe6\x9c\x89\xe5\x8d\xa1\xe8\xbf\x98\xe7\x8a\xaf\xe4\xb8\x94\xe8\x83\xbd\xe6\xb5\x8b"
           "\xef\xbc\x9a\xe5\x8a\xa0\xe8\x87\xaa\xe5\x8a\xa8\xe6\xa3\x80\xe6\x9f\xa5";
  }
  return "\xe6\xa3\x80\xe6\x9f\xa5\xe5\xb1\xa1\xe6\xac\xa1\xe4\xb8\x8d\xe8\xbf\x87\xef\xbc\x9a"
         "\xe5\x81\x9a\xe6\x88\x90\xe5\xb7\xa5\xe5\x85\xb7";
}

static bool_t dao__sv_contains(dm_in const dao_sv_st *pstSv, dm_in const char *pcVal)
{
  size_t uIdx = 0u;

  if ((NULL == pstSv) || (NULL == pcVal))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstSv->uLen; uIdx++)
  {
    if (0 == strcmp(pstSv->ppcItems[uIdx], pcVal))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

dao_err_code_et dao_prob_check_answers(dm_in const dao_answers_st *pstAns,
                                       dm_in const dao_config_st *pstCfg,
                                       dm_out dao_error_st *pstErr)
{
  const char *pcBl = NULL;

  if ((NULL == pstAns) || (NULL == pstCfg))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing answers");
  }
  if ((NULL == pstAns->pcVisible) ||
      (DM_FALSE == dao__sv_contains(&pstCfg->stProblems.stVisible, pstAns->pcVisible)))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "answers.visible not in configured options");
  }
  if ((NULL == pstAns->pcScope) ||
      (DM_FALSE == dao__sv_contains(&pstCfg->stProblems.stScope, pstAns->pcScope)))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "answers.scope not in configured options");
  }
  pcBl = (NULL != pstAns->pcBottomLine) ? pstAns->pcBottomLine : "";
  if (('\0' != pcBl[0]) && (0 != strcmp(pcBl, "\xe6\x97\xa0")) &&
      (pstCfg->stBottomLine.uLen > 0u) &&
      (DM_FALSE == dao__sv_contains(&pstCfg->stBottomLine, pcBl)))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "answers.bottom_line must be '无' or a configured bottom_line item");
  }
  return DAO_ERR_OK;
}

static uint32 dao__sv_index_of(dm_in const dao_sv_st *pstSv, dm_in const char *pcVal)
{
  size_t uIdx = 0u;

  if ((NULL == pstSv) || (NULL == pcVal))
  {
    return 0u;
  }
  for (uIdx = 0u; uIdx < pstSv->uLen; uIdx++)
  {
    if (0 == strcmp(pstSv->ppcItems[uIdx], pcVal))
    {
      return (uint32)uIdx;
    }
  }
  return 0u;
}

dao_prob_level_et dao_prob_level_of(dm_in const dao_answers_st *pstAns,
                                    dm_in const dao_config_st *pstCfg)
{
  const char *pcBl = NULL;
  uint32 u32Pts = 0u;

  if ((NULL == pstAns) || (NULL == pstCfg))
  {
    return DAO_PROB_MEDIUM;
  }
  pcBl = (NULL != pstAns->pcBottomLine) ? pstAns->pcBottomLine : "";
  if (('\0' != pcBl[0]) && (0 != strcmp(pcBl, "\xe6\x97\xa0")))
  {
    return DAO_PROB_SEVERE;
  }
  u32Pts = dao__sv_index_of(&pstCfg->stProblems.stVisible, pstAns->pcVisible) +
           dao__sv_index_of(&pstCfg->stProblems.stScope, pstAns->pcScope);
  if (u32Pts >= pstCfg->stProblems.u32SevereAt)
  {
    return DAO_PROB_SEVERE;
  }
  if (u32Pts >= pstCfg->stProblems.u32MediumAt)
  {
    return DAO_PROB_MEDIUM;
  }
  return DAO_PROB_SMALL;
}

/* ==========================================================================
 * CJK bigram + ASCII 词元提取与重合度计算
 * ========================================================================== */

static bool_t dao__is_cjk(dm_in uint32 u32Cp)
{
  return (((u32Cp >= 0x3400u) && (u32Cp <= 0x9FFFu)) || ((u32Cp >= 0xF900u) && (u32Cp <= 0xFAFFu)))
             ? DM_TRUE
             : DM_FALSE;
}

static void dao__sv_push_unique(dm_io dao_sv_st *pstSv, dm_in const char *pcTok)
{
  if ((NULL == pcTok) || ('\0' == pcTok[0]) || (DM_TRUE == dao__sv_contains(pstSv, pcTok)))
  {
    return;
  }
  (void)dao_sv_push(pstSv, pcTok);
  return;
}

static void dao__tokenize(dm_in const char *pcText, dm_out dao_sv_st *pstOut)
{
  size_t uLen = 0u;
  size_t uPos = 0u;
  char acPrevHan[8];
  bool_t bHasPrevHan = DM_FALSE;
  dao_sb_st stWord;

  dao_sv_init(pstOut);
  if ((NULL == pcText) || ('\0' == pcText[0]))
  {
    return;
  }
  uLen = strlen(pcText);
  acPrevHan[0] = '\0';
  dao_sb_init(&stWord);

  while (uPos < uLen)
  {
    uint32 u32Cp = 0u;
    size_t uStep = dao_utf8_decode(pcText + uPos, uLen - uPos, &u32Cp);
    if (0u == uStep)
    {
      uPos++;
      continue;
    }
    if (DM_TRUE == dao__is_cjk(u32Cp))
    {
      if (stWord.uLen > 0u)
      {
        dao__sv_push_unique(pstOut, stWord.pcData);
        dao_sb_clear(&stWord);
      }
      if ((DM_TRUE == bHasPrevHan) && (uStep < sizeof(acPrevHan)))
      {
        char acBigram[16];
        (void)snprintf(acBigram, sizeof(acBigram), "%s%.*s", acPrevHan, (int)uStep, pcText + uPos);
        dao__sv_push_unique(pstOut, acBigram);
      }
      if (uStep < sizeof(acPrevHan))
      {
        memcpy(acPrevHan, pcText + uPos, uStep);
        acPrevHan[uStep] = '\0';
        bHasPrevHan = DM_TRUE;
      }
    }
    else if ((u32Cp < 128u) && (0 != isalnum((unsigned char)u32Cp)))
    {
      bHasPrevHan = DM_FALSE;
      (void)dao_sb_append_ch(&stWord, (char)tolower((unsigned char)u32Cp));
    }
    else
    {
      bHasPrevHan = DM_FALSE;
      if (stWord.uLen > 0u)
      {
        dao__sv_push_unique(pstOut, stWord.pcData);
        dao_sb_clear(&stWord);
      }
    }
    uPos += uStep;
  }
  if (stWord.uLen > 0u)
  {
    dao__sv_push_unique(pstOut, stWord.pcData);
  }
  dao_sb_free(&stWord);
  return;
}

static double dao__tokens_overlap(dm_in const dao_sv_st *pstA, dm_in const dao_sv_st *pstB)
{
  size_t uInter = 0u;
  size_t uIdx = 0u;
  size_t uMin = 0u;

  if ((0u == pstA->uLen) || (0u == pstB->uLen))
  {
    return 0.0;
  }
  for (uIdx = 0u; uIdx < pstA->uLen; uIdx++)
  {
    if (DM_TRUE == dao__sv_contains(pstB, pstA->ppcItems[uIdx]))
    {
      uInter++;
    }
  }
  uMin = (pstA->uLen < pstB->uLen) ? pstA->uLen : pstB->uLen;
  return (double)uInter / (double)uMin;
}

static double dao__tokens_jaccard(dm_in const dao_sv_st *pstA, dm_in const dao_sv_st *pstB)
{
  size_t uInter = 0u;
  size_t uIdx = 0u;
  size_t uUnion = 0u;

  if ((0u == pstA->uLen) && (0u == pstB->uLen))
  {
    return 0.0;
  }
  for (uIdx = 0u; uIdx < pstA->uLen; uIdx++)
  {
    if (DM_TRUE == dao__sv_contains(pstB, pstA->ppcItems[uIdx]))
    {
      uInter++;
    }
  }
  uUnion = pstA->uLen + pstB->uLen - uInter;
  return (uUnion > 0u) ? ((double)uInter / (double)uUnion) : 0.0;
}

double dao_text_overlap_sim(dm_in const char *pcA, dm_in const char *pcB)
{
  dao_sv_st stA;
  dao_sv_st stB;
  double dSim = 0.0;

  dao__tokenize(pcA, &stA);
  dao__tokenize(pcB, &stB);
  dSim = dao__tokens_overlap(&stA, &stB);
  dao_sv_free(&stA);
  dao_sv_free(&stB);
  return dSim;
}

double dao_method_card_sim(dm_in const char *pcMethod, dm_in const dao_card_st *pstCard)
{
  dao_sv_st stM;
  dao_sv_st stC;
  dao_sb_st stText;
  dao_sb_st stSec;
  double dTextSim = 0.0;
  double dCheckSim = 0.0;
  size_t uIdx = 0u;

  if ((NULL == pcMethod) || (NULL == pstCard))
  {
    return 0.0;
  }
  dao__tokenize(pcMethod, &stM);
  dao_sb_init(&stText);
  dao_sb_init(&stSec);
  dao_card_section_text(pstCard, "\xe5\x81\x9a\xe6\xb3\x95", &stSec);
  (void)dao_sb_appendf(&stText, "%s %s %s", (NULL != pstCard->pcTitle) ? pstCard->pcTitle : "",
                       (NULL != pstCard->pcUseWhen) ? pstCard->pcUseWhen : "", stSec.pcData);
  for (uIdx = 0u; uIdx < pstCard->stChecklist.uLen; uIdx++)
  {
    (void)dao_sb_appendf(&stText, " %s", pstCard->stChecklist.ppcItems[uIdx]);
  }
  dao__tokenize(stText.pcData, &stC);
  dTextSim = dao__tokens_overlap(&stM, &stC) * 0.5 + dao__tokens_jaccard(&stM, &stC) * 0.5;
  if (0u == pstCard->stChecklist.uLen)
  {
    dCheckSim = dTextSim;
  }
  else
  {
    size_t uHit = 0u;
    for (uIdx = 0u; uIdx < pstCard->stChecklist.uLen; uIdx++)
    {
      dao_sv_st stItem;
      dao__tokenize(pstCard->stChecklist.ppcItems[uIdx], &stItem);
      if (dao__tokens_overlap(&stItem, &stM) >= 0.5)
      {
        uHit++;
      }
      dao_sv_free(&stItem);
    }
    dCheckSim = (double)uHit / (double)pstCard->stChecklist.uLen;
  }
  dao_sb_free(&stSec);
  dao_sb_free(&stText);
  dao_sv_free(&stM);
  dao_sv_free(&stC);
  return 0.5 * dTextSim + 0.5 * dCheckSim;
}

/* ==========================================================================
 * 执行清单统计与去重评价
 * ========================================================================== */

static const dao_card_marks_st *dao__find_marks(dm_in const dao_card_marks_st *pstArr,
                                                dm_in size_t uLen, dm_in const char *pcCardId)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    if ((NULL != pstArr[uIdx].pcCardId) && (0 == strcmp(pstArr[uIdx].pcCardId, pcCardId)))
    {
      return &pstArr[uIdx];
    }
  }
  return NULL;
}

static bool_t dao__uarr_has(dm_in const size_t *puArr, dm_in size_t uLen, dm_in size_t uVal)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    if (puArr[uIdx] == uVal)
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

void dao_prob_marks_stat(dm_in const dao_card_st *pstCard, dm_in const dao_backfill_st *pstBf,
                         dm_out dao_marks_stat_st *pstOut)
{
  const char *pcItemsCnt = NULL;
  size_t uRealN = 0u;
  const dao_card_marks_st *pstTick = NULL;
  const dao_card_marks_st *pstNa = NULL;
  size_t uLoopEnd = 0u;
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  if ((NULL == pstCard) || (NULL == pstBf))
  {
    return;
  }
  pcItemsCnt = dao_kv_get(&pstBf->stItemsCount, pstCard->pcId);
  if (NULL != pcItemsCnt)
  {
    long lN = strtol(pcItemsCnt, NULL, 10);
    uRealN = (lN > 0) ? (size_t)lN : 0u;
  }
  else
  {
    for (uIdx = 0u; uIdx < pstCard->stChecklist.uLen; uIdx++)
    {
      if (DM_FALSE == dao_card_is_placeholder(pstCard->stChecklist.ppcItems[uIdx]))
      {
        uRealN++;
      }
    }
  }
  pstOut->uReal = uRealN;
  pstTick = dao__find_marks(pstBf->pstChecklist, pstBf->uChecklistLen, pstCard->pcId);
  pstNa = dao__find_marks(pstBf->pstNotApp, pstBf->uNotAppLen, pstCard->pcId);
  uLoopEnd = (NULL != pcItemsCnt) ? uRealN : pstCard->stChecklist.uLen;

  for (uIdx = 1u; uIdx <= uLoopEnd; uIdx++)
  {
    bool_t bIsNa = DM_FALSE;
    if ((NULL == pcItemsCnt) &&
        (DM_TRUE == dao_card_is_placeholder(pstCard->stChecklist.ppcItems[uIdx - 1u])))
    {
      continue;
    }
    bIsNa = ((NULL != pstNa) && (DM_TRUE == dao__uarr_has(pstNa->puItems, pstNa->uLen, uIdx)))
                ? DM_TRUE
                : DM_FALSE;
    if (DM_TRUE == bIsNa)
    {
      pstOut->uNotApp++;
    }
    else
    {
      pstOut->uApplicable++;
      if ((NULL != pstTick) && (DM_TRUE == dao__uarr_has(pstTick->puItems, pstTick->uLen, uIdx)))
      {
        pstOut->uTicked++;
      }
    }
  }
  return;
}

static void dao__review_dedup_key(dm_in const dao_review_st *pstR, dm_out dao_sb_st *pstKey)
{
  const char *pcRole = (DM_TRUE == pstR->bHasActor) ? dao_role_zh(pstR->stActor.eRole) : "";
  const char *pcName = ((DM_TRUE == pstR->bHasActor) && (NULL != pstR->stActor.pcName))
                           ? pstR->stActor.pcName
                           : pstR->pcSrc;

  dao_sb_init(pstKey);
  if (DM_TRUE == pstR->bPass)
  {
    (void)dao_sb_appendf(pstKey, "%s|%s|%s|pass", pcRole, (NULL != pcName) ? pcName : "",
                         (NULL != pstR->pcTask) ? pstR->pcTask : "");
  }
  else if (DM_TRUE == pstR->bHasTime)
  {
    (void)dao_sb_appendf(pstKey, "%s|%s|%s|fail|%.0f", pcRole, (NULL != pcName) ? pcName : "",
                         (NULL != pstR->pcTask) ? pstR->pcTask : "", pstR->dTime);
  }
  else
  {
    const char *pcPh = ((DM_TRUE == pstR->bHasProblem) && (NULL != pstR->stProblem.pcPhenomenon))
                           ? pstR->stProblem.pcPhenomenon
                           : ((NULL != pstR->pcNote) ? pstR->pcNote : "");
    (void)dao_sb_appendf(pstKey, "%s|%s|%s|fail|%s", pcRole, (NULL != pcName) ? pcName : "",
                         (NULL != pstR->pcTask) ? pstR->pcTask : "", pcPh);
  }
  return;
}

bool_t dao_prob_review_is_counted(dm_in const dao_state_st *pstState, dm_in size_t uReviewIdx)
{
  dao_sb_st stTarget;
  size_t uIdx = 0u;
  bool_t bUnique = DM_TRUE;

  if ((NULL == pstState) || (uReviewIdx >= pstState->uReviewsLen))
  {
    return DM_FALSE;
  }
  dao__review_dedup_key(&pstState->pstReviews[uReviewIdx], &stTarget);
  for (uIdx = 0u; uIdx < uReviewIdx; uIdx++)
  {
    dao_sb_st stPrev;
    dao__review_dedup_key(&pstState->pstReviews[uIdx], &stPrev);
    if (0 == strcmp(stPrev.pcData, stTarget.pcData))
    {
      bUnique = DM_FALSE;
      dao_sb_free(&stPrev);
      break;
    }
    dao_sb_free(&stPrev);
  }
  dao_sb_free(&stTarget);
  return bUnique;
}

/* ==========================================================================
 * 归因计算与问题聚类（严格对齐 problems.rs）
 * ========================================================================== */

static const dao_judgment_st *dao__find_judg_by_source(dm_in const dao_state_st *pstState,
                                                       dm_in const char *pcKind,
                                                       dm_in const char *pcSource)
{
  size_t uIdx = 0u;
  const dao_judgment_st *pstFound = NULL;

  for (uIdx = 0u; uIdx < pstState->uJudgsLen; uIdx++)
  {
    const dao_judgment_st *pstJ = &pstState->pstJudgs[uIdx];
    const char *pcSrc = NULL;
    if ((NULL == pstJ->pcKind) || (0 != strcmp(pstJ->pcKind, pcKind)))
    {
      continue;
    }
    pcSrc = dao_st_jstr(pstJ->pstSubject, "source");
    if ((NULL != pcSrc) && (0 == strcmp(pcSrc, pcSource)))
    {
      pstFound = pstJ;
    }
  }
  return pstFound;
}

static void dao__apply_judg_override(dm_in const dao_judgment_st *pstJ,
                                     dm_io dao_attribution_st *pstAttr)
{
  const dao_json_st *pstAns = dao_judgment_answer(pstJ);
  const char *pcR = NULL;
  const dao_json_st *pstCard = NULL;
  const char *pcLv = NULL;
  const char *pcStep = NULL;

  if ((NULL == pstAns) || (DAO_JSON_OBJ != pstAns->eType))
  {
    return;
  }
  pcR = dao_st_jstr(pstAns, "reason");
  if ((NULL != pcR) && (DAO_REASON_NONE != dao_reason_parse(pcR)))
  {
    pstAttr->eReason = dao_reason_parse(pcR);
  }
  pstCard = dao_json_obj_get(pstAns, "card");
  if (NULL != pstCard)
  {
    dao_mem_free(pstAttr->pcCard);
    pstAttr->pcCard = ((DAO_JSON_STR == pstCard->eType) && ('\0' != pstCard->u.pcStr[0]))
                          ? dao_strdup_tag(pstCard->u.pcStr, DAO_MEM_TAG_SERVICE)
                          : NULL;
  }
  pcLv = dao_st_jstr(pstAns, "level");
  if ((NULL != pcLv) && (DAO_PROB_NONE != dao_prob_level_parse(pcLv)))
  {
    pstAttr->eLevel = dao_prob_level_parse(pcLv);
  }
  pcStep = dao_st_jstr(pstAns, "step");
  if ((NULL != pcStep) && ('\0' != pcStep[0]))
  {
    dao_mem_free(pstAttr->pcStep);
    pstAttr->pcStep = dao_strdup_tag(pcStep, DAO_MEM_TAG_SERVICE);
  }
  if (pstJ->uResLen > 0u)
  {
    pstAttr->dConfidence = 1.0;
  }
  pstAttr->pcJudgment = dao_strdup_tag(pstJ->pcId, DAO_MEM_TAG_SERVICE);
  return;
}

typedef struct dao__attr_in
{
  const dao_task_st *pstTask;
  const dao_problem_report_st *pstRep;
  const char *pcSource;
  const char *pcSrc;
  int64 i64At;
  bool_t bSevereFlag;
} dao__attr_in_st;

static void dao__build_attr(dm_in const dao_lib_st *pstLib, dm_in const dao_state_st *pstState,
                            dm_in const dao_config_st *pstCfg, dm_in const dao__attr_in_st *pstIn,
                            dm_out dao_attribution_st *pstOut)
{
  dao_attr_eval_req_st stReq;
  dao_attr_eval_res_st stRes;
  const dao_judgment_st *pstJ = NULL;

  memset(pstOut, 0, sizeof(*pstOut));
  pstOut->pcSource = dao_strdup_tag(pstIn->pcSource, DAO_MEM_TAG_SERVICE);
  pstOut->pcTask = dao_strdup_tag(pstIn->pstTask->pcId, DAO_MEM_TAG_SERVICE);
  pstOut->i64At = pstIn->i64At;
  pstOut->pcPhenomenon =
      dao_strdup_tag((NULL != pstIn->pstRep->pcPhenomenon) ? pstIn->pstRep->pcPhenomenon : "",
                     DAO_MEM_TAG_SERVICE);
  pstOut->pcProblemType = (NULL != pstIn->pstRep->pcProblemType)
                              ? dao_strdup_tag(pstIn->pstRep->pcProblemType, DAO_MEM_TAG_SERVICE)
                              : NULL;
  pstOut->pcSrc = dao_strdup_tag(pstIn->pcSrc, DAO_MEM_TAG_SERVICE);

  memset(&stReq, 0, sizeof(stReq));
  stReq.pstLib = pstLib;
  stReq.pstCfg = pstCfg;
  stReq.pstTask = pstIn->pstTask;
  stReq.pstRep = pstIn->pstRep;
  stReq.pcSrc = pstIn->pcSrc;
  stReq.bSevereFlag = pstIn->bSevereFlag;
  dao_attr_evaluate(&stReq, &stRes);

  pstOut->eReason = stRes.eReason;
  pstOut->eLevel = stRes.eLevel;
  pstOut->dConfidence = stRes.dConfidence;
  if (NULL != stRes.pcCard)
  {
    pstOut->pcCard = dao_strdup_tag(stRes.pcCard, DAO_MEM_TAG_SERVICE);
  }
  if (NULL != stRes.pcStep)
  {
    pstOut->pcStep = dao_strdup_tag(stRes.pcStep, DAO_MEM_TAG_SERVICE);
  }
  dao_attr_eval_res_free(&stRes);

  pstJ = dao__find_judg_by_source(pstState, "\xe5\xbd\x92\xe5\x9b\xa0", pstIn->pcSource);
  if (NULL != pstJ)
  {
    dao__apply_judg_override(pstJ, pstOut);
  }
  return;
}

static bool_t dao__attr_push(dm_io dao_attr_list_st *pstList,
                             dm_in const dao_attribution_st *pstItem)
{
  if (pstList->uLen == pstList->uCap)
  {
    size_t uNew = (0u != pstList->uCap) ? (pstList->uCap * 2u) : 16u;
    dao_attribution_st *pstN = (dao_attribution_st *)dao_mem_realloc(
        pstList->pstItems, uNew * sizeof(dao_attribution_st), DAO_MEM_TAG_SERVICE);
    if (NULL == pstN)
    {
      return DM_FALSE;
    }
    pstList->pstItems = pstN;
    pstList->uCap = uNew;
  }
  pstList->pstItems[pstList->uLen++] = *pstItem;
  return DM_TRUE;
}

static int dao__cmp_attr_ts(dm_in const void *pvA, dm_in const void *pvB)
{
  const dao_attribution_st *pstA = (const dao_attribution_st *)pvA;
  const dao_attribution_st *pstB = (const dao_attribution_st *)pvB;

  if (pstA->i64At < pstB->i64At)
  {
    return -1;
  }
  return (pstA->i64At > pstB->i64At) ? 1 : 0;
}

void dao_prob_all_attributions(dm_in const dao_lib_st *pstLib, dm_in const dao_state_st *pstState,
                               dm_in const dao_config_st *pstCfg, dm_out dao_attr_list_st *pstOut)
{
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  if ((NULL == pstLib) || (NULL == pstState) || (NULL == pstCfg))
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstState->pstTasks[uIdx];
    dao_sb_st stSrc;
    dao__attr_in_st stIn;
    dao_attribution_st stA;
    if ((DM_FALSE == pstT->bHasFinish) || (DM_FALSE == pstT->bHasBackfill) ||
        (DM_FALSE == pstT->stBackfill.bHasProblem))
    {
      continue;
    }
    dao_sb_init(&stSrc);
    (void)dao_sb_appendf(&stSrc, "backfill:%s", pstT->pcId);
    memset(&stIn, 0, sizeof(stIn));
    stIn.pstTask = pstT;
    stIn.pstRep = &pstT->stBackfill.stProblem;
    stIn.pcSource = stSrc.pcData;
    stIn.pcSrc = "self";
    stIn.i64At = pstT->stFinish.i64At;
    dao__build_attr(pstLib, pstState, pstCfg, &stIn, &stA);
    (void)dao__attr_push(pstOut, &stA);
    {
      size_t uE = 0u;
      for (uE = 0u; uE < pstT->stBackfill.uExtraProbsLen; uE++)
      {
        dao_attribution_st stExtraA;
        dao_sb_clear(&stSrc);
        (void)dao_sb_appendf(&stSrc, "backfill:%s#%zu", pstT->pcId, uE + 2u);
        stIn.pstRep = &pstT->stBackfill.pstExtraProbs[uE];
        stIn.pcSource = stSrc.pcData;
        dao__build_attr(pstLib, pstState, pstCfg, &stIn, &stExtraA);
        (void)dao__attr_push(pstOut, &stExtraA);
      }
    }
    dao_sb_free(&stSrc);
  }
  for (uIdx = 0u; uIdx < pstState->uReviewsLen; uIdx++)
  {
    const dao_review_st *pstR = &pstState->pstReviews[uIdx];
    const dao_task_st *pstT = NULL;
    dao_problem_report_st stFallback;
    dao_sb_st stSrc;
    dao__attr_in_st stIn;
    dao_attribution_st stA;
    if ((DM_TRUE == pstR->bPass) || (DM_FALSE == dao_prob_review_is_counted(pstState, uIdx)))
    {
      continue;
    }
    pstT = dao_state_find_task(pstState, pstR->pcTask);
    if (NULL == pstT)
    {
      continue;
    }
    memset(&stFallback, 0, sizeof(stFallback));
    stFallback.pcPhenomenon = pstR->pcNote;
    dao_sb_init(&stSrc);
    (void)dao_sb_appendf(&stSrc, "review:%s", pstR->pcId);
    memset(&stIn, 0, sizeof(stIn));
    stIn.pstTask = pstT;
    stIn.pstRep = (DM_TRUE == pstR->bHasProblem) ? &pstR->stProblem : &stFallback;
    stIn.pcSource = stSrc.pcData;
    stIn.pcSrc = (NULL != pstR->pcSrc) ? pstR->pcSrc : "qc";
    stIn.i64At = pstR->i64At;
    stIn.bSevereFlag = pstR->bSevere;
    dao__build_attr(pstLib, pstState, pstCfg, &stIn, &stA);
    (void)dao__attr_push(pstOut, &stA);
    {
      size_t uE = 0u;
      for (uE = 0u; uE < pstR->uExtraProblemsLen; uE++)
      {
        dao_attribution_st stExtraA;
        dao_sb_clear(&stSrc);
        (void)dao_sb_appendf(&stSrc, "review:%s#%zu", pstR->pcId, uE + 2u);
        stIn.pstRep = &pstR->pstExtraProblems[uE];
        stIn.pcSource = stSrc.pcData;
        dao__build_attr(pstLib, pstState, pstCfg, &stIn, &stExtraA);
        (void)dao__attr_push(pstOut, &stExtraA);
      }
    }
    dao_sb_free(&stSrc);
  }
  if (pstOut->uLen > 1u)
  {
    qsort(pstOut->pstItems, pstOut->uLen, sizeof(dao_attribution_st), dao__cmp_attr_ts);
  }
  return;
}

void dao_prob_attr_list_free(dm_io dao_attr_list_st *pstList)
{
  size_t uIdx = 0u;

  if (NULL == pstList)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstList->uLen; uIdx++)
  {
    dao_attribution_st *pstA = &pstList->pstItems[uIdx];
    dao_mem_free(pstA->pcSource);
    dao_mem_free(pstA->pcTask);
    dao_mem_free(pstA->pcPhenomenon);
    dao_mem_free(pstA->pcProblemType);
    dao_mem_free(pstA->pcCard);
    dao_mem_free(pstA->pcStep);
    dao_mem_free(pstA->pcJudgment);
    dao_mem_free(pstA->pcSrc);
  }
  dao_mem_free(pstList->pstItems);
  memset(pstList, 0, sizeof(*pstList));
  return;
}

static bool_t dao__str_opt_eq(dm_in const char *pcA, dm_in const char *pcB)
{
  if ((NULL == pcA) && (NULL == pcB))
  {
    return DM_TRUE;
  }
  if ((NULL == pcA) || (NULL == pcB))
  {
    return DM_FALSE;
  }
  return (0 == strcmp(pcA, pcB)) ? DM_TRUE : DM_FALSE;
}

static double dao__cluster_pair_sim(dm_in const dao_problem_cluster_st *pstP,
                                    dm_in const dao_attribution_st *pstA,
                                    dm_in const dao_sv_st *pstMine)
{
  dao_sv_st stToks;
  double dJ = 0.0;
  double dO = 0.0;
  double dSim = 0.0;

  dao__tokenize(pstP->pcPhenomenon, &stToks);
  dJ = dao__tokens_jaccard(pstMine, &stToks);
  dO = dao__tokens_overlap(pstMine, &stToks) * 0.8;
  dSim = (dJ > dO) ? dJ : dO;
  if ((NULL != pstP->pcProblemType) && (NULL != pstA->pcProblemType) &&
      (0 == strcmp(pstP->pcProblemType, pstA->pcProblemType)) && (dSim < 0.65))
  {
    dSim = 0.65;
  }
  dao_sv_free(&stToks);
  return dSim;
}

static dao_problem_cluster_st *dao__find_similar_cluster(dm_io dao_problem_list_st *pstList,
                                                         dm_in const dao_attribution_st *pstA,
                                                         dm_in double dMinSim)
{
  size_t uIdx = 0u;
  dao_problem_cluster_st *pstBest = NULL;
  double dBestSim = 0.0;
  dao_sv_st stMine;

  dao__tokenize(pstA->pcPhenomenon, &stMine);
  for (uIdx = 0u; uIdx < pstList->uLen; uIdx++)
  {
    dao_problem_cluster_st *pstP = &pstList->pstItems[uIdx];
    double dSim = 0.0;
    if (DM_FALSE == dao__str_opt_eq(pstP->pcCard, pstA->pcCard))
    {
      continue;
    }
    dSim = dao__cluster_pair_sim(pstP, pstA, &stMine);
    if ((dSim >= dMinSim) && (dSim > dBestSim))
    {
      dBestSim = dSim;
      pstBest = pstP;
    }
  }
  dao_sv_free(&stMine);
  return pstBest;
}

static bool_t dao__cluster_has_source(dm_in const dao_problem_cluster_st *pstP,
                                      dm_in const char *pcSource)
{
  size_t uK = 0u;

  if (NULL == pcSource)
  {
    return DM_FALSE;
  }
  for (uK = 0u; uK < pstP->uOccLen; uK++)
  {
    if ((NULL != pstP->pstOccs[uK].pcSource) && (0 == strcmp(pstP->pstOccs[uK].pcSource, pcSource)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

void dao_prob_find_same_grey(dm_in const dao_lib_st *pstLib, dm_in const dao_state_st *pstState,
                             dm_in const dao_config_st *pstCfg,
                             dm_in const dao_attribution_st *pstProbe,
                             dm_out dao_same_grey_st *pstOut)
{
  dao_problem_list_st stProbs;
  dao_sv_st stMine;
  size_t uIdx = 0u;
  double dBestSim = 0.0;
  const dao_problem_cluster_st *pstBest = NULL;

  memset(pstOut, 0, sizeof(*pstOut));
  if ((NULL == pstLib) || (NULL == pstState) || (NULL == pstCfg) || (NULL == pstProbe) ||
      (NULL == pstProbe->pcCard) || ('\0' == pstProbe->pcCard[0]) ||
      (DM_TRUE == dao_reason_period_only(pstProbe->eReason)))
  {
    return;
  }
  dao_prob_compute(pstLib, pstState, pstCfg, &stProbs);
  dao__tokenize(pstProbe->pcPhenomenon, &stMine);
  for (uIdx = 0u; uIdx < stProbs.uLen; uIdx++)
  {
    const dao_problem_cluster_st *pstP = &stProbs.pstItems[uIdx];
    double dSim = 0.0;
    if ((DM_FALSE == dao__str_opt_eq(pstP->pcCard, pstProbe->pcCard)) ||
        (DM_TRUE == dao__cluster_has_source(pstP, pstProbe->pcSource)))
    {
      continue;
    }
    dSim = dao__cluster_pair_sim(pstP, pstProbe, &stMine);
    if (dSim > dBestSim)
    {
      dBestSim = dSim;
      pstBest = pstP;
    }
  }
  dao_sv_free(&stMine);
  if ((NULL != pstBest) && (dBestSim >= pstCfg->stProblems.dSameLow) &&
      (dBestSim < pstCfg->stProblems.dSameHigh))
  {
    pstOut->bFound = DM_TRUE;
    pstOut->pcProblemId = dao_strdup_tag(pstBest->pcId, DAO_MEM_TAG_SERVICE);
    pstOut->pcPhenomenon = dao_strdup_tag(pstBest->pcPhenomenon, DAO_MEM_TAG_SERVICE);
    pstOut->dSim = dBestSim;
  }
  dao_prob_list_free(&stProbs);
  return;
}

void dao_same_grey_free(dm_io dao_same_grey_st *pstG)
{
  if (NULL == pstG)
  {
    return;
  }
  dao_mem_free(pstG->pcProblemId);
  dao_mem_free(pstG->pcPhenomenon);
  memset(pstG, 0, sizeof(*pstG));
  return;
}

static void dao__cluster_push_occ(dm_io dao_problem_cluster_st *pstP,
                                  dm_in const dao_attribution_st *pstA, dm_in const char *pcEp)
{
  dao_problem_occ_st *pstO = NULL;

  if (pstP->uOccLen == pstP->uOccCap)
  {
    size_t uNew = (0u != pstP->uOccCap) ? (pstP->uOccCap * 2u) : 4u;
    dao_problem_occ_st *pstN = (dao_problem_occ_st *)dao_mem_realloc(
        pstP->pstOccs, uNew * sizeof(dao_problem_occ_st), DAO_MEM_TAG_SERVICE);
    if (NULL == pstN)
    {
      return;
    }
    pstP->pstOccs = pstN;
    pstP->uOccCap = uNew;
  }
  pstO = &pstP->pstOccs[pstP->uOccLen++];
  memset(pstO, 0, sizeof(*pstO));
  pstO->pcSource = dao_strdup_tag(pstA->pcSource, DAO_MEM_TAG_SERVICE);
  pstO->pcTask = dao_strdup_tag(pstA->pcTask, DAO_MEM_TAG_SERVICE);
  pstO->pcEpisode = dao_strdup_tag((NULL != pcEp) ? pcEp : "", DAO_MEM_TAG_SERVICE);
  pstO->i64At = pstA->i64At;
  pstO->eLevel = pstA->eLevel;
  pstO->pcPhenomenon = dao_strdup_tag(pstA->pcPhenomenon, DAO_MEM_TAG_SERVICE);
  if ((NULL != pcEp) && ('\0' != pcEp[0]) &&
      (DM_FALSE == dao__sv_contains(&pstP->stEpisodes, pcEp)))
  {
    (void)dao_sv_push(&pstP->stEpisodes, pcEp);
  }
  if (pstA->eLevel > pstP->eLevel)
  {
    pstP->eLevel = pstA->eLevel;
  }
  return;
}

static dao_problem_cluster_st *dao__find_cluster_id(dm_io dao_problem_list_st *pstList,
                                                    dm_in const char *pcId)
{
  size_t uIdx = 0u;

  if (NULL == pcId)
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstList->uLen; uIdx++)
  {
    if (0 == strcmp(pstList->pstItems[uIdx].pcId, pcId))
    {
      return &pstList->pstItems[uIdx];
    }
  }
  return NULL;
}

static void dao__apply_problem_statuses(dm_in const dao_state_st *pstState,
                                        dm_io dao_problem_list_st *pstList)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstState->uWritesLen; uIdx++)
  {
    const dao_draft_st *pstD = dao_state_find_draft(pstState, pstState->pstWrites[uIdx].pcDraft);
    size_t uK = 0u;
    if (NULL == pstD)
    {
      continue;
    }
    for (uK = 0u; uK < pstD->stProblems.uLen; uK++)
    {
      dao_problem_cluster_st *pstP = dao__find_cluster_id(pstList, pstD->stProblems.ppcItems[uK]);
      if (NULL != pstP)
      {
        dao_mem_free(pstP->pcStatus);
        pstP->pcStatus =
            dao_strdup_tag("\xe5\xb7\xb2\xe6\x94\xb9\xe5\x8d\xa1", DAO_MEM_TAG_SERVICE);
      }
    }
  }
  for (uIdx = 0u; uIdx < pstState->uJudgsLen; uIdx++)
  {
    const dao_judgment_st *pstJ = &pstState->pstJudgs[uIdx];
    const dao_json_st *pstAns = NULL;
    const char *pcPid = NULL;
    const char *pcSt = NULL;
    const char *pcReason = NULL;
    const char *pcCard = NULL;
    dao_problem_cluster_st *pstP = NULL;
    if ((NULL == pstJ->pcKind) ||
        (0 != strcmp(pstJ->pcKind, "\xe9\x97\xae\xe9\xa2\x98\xe7\x8a\xb6\xe6\x80\x81")))
    {
      continue;
    }
    pcPid = dao_st_jstr(pstJ->pstSubject, "problem");
    pstAns = dao_judgment_answer(pstJ);
    pcSt = dao_st_jstr(pstAns, "status");
    pcReason = dao_st_jstr(pstAns, "reason");
    pcCard = dao_st_jstr(pstAns, "card");
    pstP = dao__find_cluster_id(pstList, pcPid);
    if (NULL == pstP)
    {
      continue;
    }
    if ((NULL != pcSt) && ('\0' != pcSt[0]))
    {
      dao_mem_free(pstP->pcStatus);
      pstP->pcStatus = dao_strdup_tag(pcSt, DAO_MEM_TAG_SERVICE);
    }
    if ((NULL != pcReason) && ('\0' != pcReason[0]))
    {
      dao_reason_et eNewR = dao_reason_parse(pcReason);
      if (DAO_REASON_NONE != eNewR)
      {
        pstP->eReason = eNewR;
      }
    }
    if ((NULL != pcCard) && ('\0' != pcCard[0]))
    {
      dao_mem_free(pstP->pcCard);
      pstP->pcCard = dao_strdup_tag(pcCard, DAO_MEM_TAG_SERVICE);
    }
  }
  return;
}

void dao_prob_compute(dm_in const dao_lib_st *pstLib, dm_in const dao_state_st *pstState,
                      dm_in const dao_config_st *pstCfg, dm_out dao_problem_list_st *pstOut)
{
  dao_attr_list_st stAtts;
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  dao_prob_all_attributions(pstLib, pstState, pstCfg, &stAtts);

  for (uIdx = 0u; uIdx < stAtts.uLen; uIdx++)
  {
    const dao_attribution_st *pstA = &stAtts.pstItems[uIdx];
    const dao_task_st *pstT = dao_state_find_task(pstState, pstA->pcTask);
    const char *pcEp = (NULL != pstT) ? pstT->pcEpisode : "";
    const dao_judgment_st *pstSame = NULL;
    dao_problem_cluster_st *pstTarget = NULL;

    if (DM_TRUE == dao_reason_period_only(pstA->eReason))
    {
      continue;
    }
    pstSame = dao__find_judg_by_source(pstState, "\xe8\xae\xa4\xe5\x90\x8c\xe9\x97\xae\xe9\xa2\x98",
                                       pstA->pcSource);
    if (NULL != pstSame)
    {
      const char *pcSameAs = dao_st_jstr(dao_judgment_answer(pstSame), "same_as");
      if ((NULL != pcSameAs) && ('\0' != pcSameAs[0]) && (0 != strcmp(pcSameAs, "\xe6\x96\xb0")))
      {
        pstTarget = dao__find_cluster_id(pstOut, pcSameAs);
      }
    }
    else
    {
      pstTarget = dao__find_similar_cluster(pstOut, pstA, pstCfg->stProblems.dSameHigh);
    }
    if (NULL != pstTarget)
    {
      dao__cluster_push_occ(pstTarget, pstA, pcEp);
      continue;
    }
    if (pstOut->uLen == pstOut->uCap)
    {
      size_t uNew = (0u != pstOut->uCap) ? (pstOut->uCap * 2u) : 8u;
      dao_problem_cluster_st *pstN = (dao_problem_cluster_st *)dao_mem_realloc(
          pstOut->pstItems, uNew * sizeof(dao_problem_cluster_st), DAO_MEM_TAG_SERVICE);
      if (NULL == pstN)
      {
        break;
      }
      pstOut->pstItems = pstN;
      pstOut->uCap = uNew;
    }
    {
      dao_problem_cluster_st *pstP = &pstOut->pstItems[pstOut->uLen++];
      dao_sb_st stPid;
      size_t uK = 0u;
      memset(pstP, 0, sizeof(*pstP));
      dao_sb_init(&stPid);
      (void)dao_sb_append(&stPid, "P-");
      for (uK = 0u; '\0' != pstA->pcSource[uK]; uK++)
      {
        (void)dao_sb_append_ch(&stPid, (':' == pstA->pcSource[uK]) ? '-' : pstA->pcSource[uK]);
      }
      pstP->pcId = dao_strdup_tag(stPid.pcData, DAO_MEM_TAG_SERVICE);
      dao_sb_free(&stPid);
      pstP->pcCard =
          (NULL != pstA->pcCard) ? dao_strdup_tag(pstA->pcCard, DAO_MEM_TAG_SERVICE) : NULL;
      pstP->pcPhenomenon = dao_strdup_tag(pstA->pcPhenomenon, DAO_MEM_TAG_SERVICE);
      pstP->pcProblemType = (NULL != pstA->pcProblemType)
                                ? dao_strdup_tag(pstA->pcProblemType, DAO_MEM_TAG_SERVICE)
                                : NULL;
      pstP->eLevel = pstA->eLevel;
      pstP->eReason = pstA->eReason;
      pstP->pcStatus = dao_strdup_tag("\xe5\xbe\x85\xe5\xa4\x84\xe7\x90\x86", DAO_MEM_TAG_SERVICE);
      dao_sv_init(&pstP->stEpisodes);
      dao__cluster_push_occ(pstP, pstA, pcEp);
    }
  }
  dao_prob_attr_list_free(&stAtts);
  dao__apply_problem_statuses(pstState, pstOut);
  return;
}

void dao_prob_list_free(dm_io dao_problem_list_st *pstList)
{
  size_t uIdx = 0u;

  if (NULL == pstList)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstList->uLen; uIdx++)
  {
    dao_problem_cluster_st *pstP = &pstList->pstItems[uIdx];
    size_t uK = 0u;
    dao_mem_free(pstP->pcId);
    dao_mem_free(pstP->pcCard);
    dao_mem_free(pstP->pcPhenomenon);
    dao_mem_free(pstP->pcProblemType);
    dao_mem_free(pstP->pcStatus);
    for (uK = 0u; uK < pstP->uOccLen; uK++)
    {
      dao_mem_free(pstP->pstOccs[uK].pcSource);
      dao_mem_free(pstP->pstOccs[uK].pcTask);
      dao_mem_free(pstP->pstOccs[uK].pcEpisode);
      dao_mem_free(pstP->pstOccs[uK].pcPhenomenon);
    }
    dao_mem_free(pstP->pstOccs);
    dao_sv_free(&pstP->stEpisodes);
  }
  dao_mem_free(pstList->pstItems);
  memset(pstList, 0, sizeof(*pstList));
  return;
}

dao_json_st *dao_prob_qc_checklist_json(dm_in const dao_lib_st *pstLib,
                                        dm_in const dao_task_st *pstTask)
{
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (NULL == pstLib) || (NULL == pstTask))
  {
    return pstArr;
  }
  for (uIdx = 0u; uIdx < pstTask->uStepsLen + pstTask->uSideLen; uIdx++)
  {
    const dao_step_st *pstS = (uIdx < pstTask->uStepsLen)
                                  ? &pstTask->pstSteps[uIdx]
                                  : &pstTask->pstSide[uIdx - pstTask->uStepsLen];
    const dao_card_st *pstC = NULL;
    dao_json_st *pstRow = NULL;
    dao_sb_st stStd;
    dao_sb_st stAi;

    if ((DAO_STEP_SELECTED != pstS->eHow) || (NULL == pstS->pcCard))
    {
      continue;
    }
    pstC = dao_lib_get(pstLib, pstS->pcCard);
    if (NULL == pstC)
    {
      continue;
    }
    pstRow = dao_json_new_obj();
    dao_sb_init(&stStd);
    dao_sb_init(&stAi);
    dao_card_section_text(
        pstC, "\xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd", &stStd);
    dao_card_section_text(pstC, "AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84", &stAi);
    dao_jset_str(pstRow, "card", pstC->pcId);
    dao_jset_str(pstRow, "layer", dao_layer_zh(pstC->eLayer));
    if (DM_TRUE == pstS->bHasVersion)
    {
      dao_jset_int(pstRow, "version", (int64)pstS->u32Version);
    }
    dao_jset_str(pstRow, "title", pstC->pcTitle);
    dao_jset_str(pstRow, "standard", stStd.pcData);
    dao_jset_opt_str(pstRow, "expected", pstS->pcExpected);
    dao_jset_str(pstRow, "ai_cannot", stAi.pcData);
    dao_sb_free(&stStd);
    dao_sb_free(&stAi);
    (void)dao_json_arr_push(pstArr, pstRow);
  }
  return pstArr;
}

/* ==========================================================================
 * dao_problems 工具入口
 * ========================================================================== */

dao_err_code_et dao_eng_problems(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                 dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcCard = dao_arg_opt_str(pstArgs, "card");
  const char *pcStatus = dao_arg_opt_str(pstArgs, "status");
  dao_problem_list_st stProbs;
  dao_json_st *pstRoot = NULL;
  dao_json_st *pstArr = NULL;
  size_t uIdx = 0u;

  (void)pstErr;
  dao_prob_compute(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stProbs);
  pstRoot = dao_json_new_obj();
  pstArr = dao_json_new_arr();
  for (uIdx = 0u; uIdx < stProbs.uLen; uIdx++)
  {
    const dao_problem_cluster_st *pstP = &stProbs.pstItems[uIdx];
    dao_json_st *pstRow = NULL;
    dao_json_st *pstOccs = NULL;
    size_t uK = 0u;

    if ((NULL != pcCard) && ((NULL == pstP->pcCard) || (0 != strcmp(pstP->pcCard, pcCard))))
    {
      continue;
    }
    if ((NULL != pcStatus) && (0 != strcmp(pstP->pcStatus, pcStatus)))
    {
      continue;
    }
    pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "id", pstP->pcId);
    dao_jset_opt_str(pstRow, "card", pstP->pcCard);
    dao_jset_str(pstRow, "phenomenon", pstP->pcPhenomenon);
    dao_jset_opt_str(pstRow, "problem_type", pstP->pcProblemType);
    dao_jset_str(pstRow, "level", dao_prob_level_zh(pstP->eLevel));
    dao_jset_str(pstRow, "reason", dao_reason_zh(pstP->eReason));
    dao_jset_str(pstRow, "status", pstP->pcStatus);
    dao_jset_sv(pstRow, "episodes", &pstP->stEpisodes);
    dao_jset_int(pstRow, "times", (int64)pstP->uOccLen);
    dao_jset_str(pstRow, "ladder", dao_prob_ladder(pstP->uOccLen));
    pstOccs = dao_json_new_arr();
    for (uK = 0u; uK < pstP->uOccLen; uK++)
    {
      dao_json_st *pstO = dao_json_new_obj();
      dao_jset_str(pstO, "source", pstP->pstOccs[uK].pcSource);
      dao_jset_str(pstO, "task", pstP->pstOccs[uK].pcTask);
      dao_jset_str(pstO, "episode", pstP->pstOccs[uK].pcEpisode);
      dao_jset_int(pstO, "at", pstP->pstOccs[uK].i64At);
      dao_jset_str(pstO, "level", dao_prob_level_zh(pstP->pstOccs[uK].eLevel));
      dao_jset_str(pstO, "phenomenon", pstP->pstOccs[uK].pcPhenomenon);
      (void)dao_json_arr_push(pstOccs, pstO);
    }
    (void)dao_json_obj_set(pstRow, "occurrences", pstOccs);
    (void)dao_json_arr_push(pstArr, pstRow);
  }
  dao_jset_int(pstRoot, "count", (int64)pstArr->u.stArr.uLen);
  (void)dao_json_obj_set(pstRoot, "problems", pstArr);
  dao_prob_list_free(&stProbs);
  *ppstOut = pstRoot;
  return DAO_ERR_OK;
}

void dao_prob_collect_repeat_offscript_triggers(dm_in const dao_problem_list_st *pstProbs,
                                                dm_in const dao_state_st *pstState,
                                                dm_io dao_json_st *pstLoudArr)
{
  dao_kvlist_st stCardCnt;
  size_t uIdx = 0u;

  if ((NULL == pstProbs) || (NULL == pstState) || (NULL == pstLoudArr))
  {
    return;
  }
  dao_kv_init(&stCardCnt);
  for (uIdx = 0u; uIdx < pstProbs->uLen; uIdx++)
  {
    const dao_problem_cluster_st *pstP = &pstProbs->pstItems[uIdx];
    const char *pcPrev = NULL;
    size_t uCur = 0u;
    char acNum[32];

    if ((NULL == pstP->pcCard) || ('\0' == pstP->pcCard[0]) || (NULL == pstP->pcStatus) ||
        (0 != strcmp(pstP->pcStatus, "\xe5\xbe\x85\xe5\xa4\x84\xe7\x90\x86")) ||
        (DAO_REASON_OFF_SCRIPT != pstP->eReason) || (0u == pstP->uOccLen))
    {
      continue;
    }
    pcPrev = dao_kv_get(&stCardCnt, pstP->pcCard);
    uCur = ((NULL != pcPrev) ? (size_t)strtoul(pcPrev, NULL, 10) : 0u) + pstP->uOccLen;
    (void)snprintf(acNum, sizeof(acNum), "%zu", uCur);
    (void)dao_kv_set(&stCardCnt, pstP->pcCard, acNum);
  }
  for (uIdx = 0u; uIdx < stCardCnt.uLen; uIdx++)
  {
    const char *pcCard = stCardCnt.pstItems[uIdx].pcKey;
    size_t uCnt = (size_t)strtoul(stCardCnt.pstItems[uIdx].pcVal, NULL, 10);
    char acKey[224];
    char acTxt[256];
    dao_json_st *pstT = NULL;

    if (uCnt < 2u)
    {
      continue;
    }
    (void)snprintf(acKey, sizeof(acKey), "trg:\xe5\x8f\x8d\xe5\xa4\x8d\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a:%s",
                   pcCard);
    dao_utf8_trim_tail(acKey);
    if (NULL != dao_kv_get(&pstState->stClosedTrigs, acKey))
    {
      continue;
    }
    (void)snprintf(
        acTxt, sizeof(acTxt),
        "%s \xe7\xb4\xaf\xe8\xae\xa1 %zu \xe6\xac\xa1\xe3\x80\x8c\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a\xe3\x80\x8d\xef\xbc\x8c\xe8\x87\xaa\xe5\x8a\xa8\xe5\x8d\x87\xe7\xba\xa7\xe4\xb8\xba\xe3\x80\x8c\xe5\x8d\xa1\xe4\xb8\x8d\xe5\xa5\xbd\xe6\x89\xa7\xe8\xa1\x8c\xe3\x80\x8d\xef\xbc\x9a\xe8\xaf\xb7\xe8\xa1\xa5\xe6\x9c\xba\xe5\x99\xa8\xe9\x97\xa8\xe7\xa6\x81\xe6\x88\x96\xe6\x8b\x86\xe7\xbb\x86\xe6\xad\xa5\xe9\xaa\xa4",
        pcCard, uCnt);
    dao_utf8_trim_tail(acTxt);
    pstT = dao_json_new_obj();
    dao_jset_str(pstT, "key", acKey);
    dao_jset_str(pstT, "kind", "\xe5\x8f\x8d\xe5\xa4\x8d\xe6\xb2\xa1\xe7\x85\xa7\xe5\x8d\xa1\xe5\x81\x9a");
    dao_jset_str(pstT, "text", acTxt);
    (void)dao_json_arr_push(pstLoudArr, pstT);
  }
  dao_kv_free(&stCardCnt);
  return;
}
