/**
 ******************************************************************************
 * @file    dao_attr.c
 * @author  dao
 * @version 0.2.0
 * @brief   跨层逐句自动归因引擎（对齐规范.md §四 94-101 行）：
 *          同义词扩展、中文相邻两字 bigram 覆盖比与短词折半、4 类正文句打分、
 *          近分/低把握/不扣卡原因待判断触发及「卡里没写」非器卡范围找卡。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <ctype.h>  /* isalnum / isdigit / isspace / tolower */
#include <math.h>   /* fabs */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* qsort */
#include <string.h> /* memcmp / memcpy / memset / strcmp / strlen / strstr */

#define DAO__ATTR_MAX_HAN 256u
#define DAO__ATTR_CAND_MAX 12u

/* ==========================================================================
 * 1. 文本分词、同义词扩展与 bigram 覆盖比（规范.md:94）
 * ========================================================================== */

typedef struct dao__han_seq
{
  uint32 au32Cp[DAO__ATTR_MAX_HAN];
  uint32 au32Seg[DAO__ATTR_MAX_HAN];
  size_t uHanLen;
  dao_sv_st stAscii;
} dao__han_seq_st;

static bool_t dao__is_cjk_cp(dm_in uint32 u32Cp)
{
  return (((u32Cp >= 0x3400u) && (u32Cp <= 0x9FFFu)) || ((u32Cp >= 0xF900u) && (u32Cp <= 0xFAFFu)))
             ? DM_TRUE
             : DM_FALSE;
}

static void dao__extract_seq(dm_in const char *pcText, dm_out dao__han_seq_st *pstOut)
{
  size_t uLen = 0u;
  size_t uPos = 0u;
  uint32 u32Seg = 1u;
  bool_t bInHan = DM_FALSE;
  dao_sb_st stWord;

  memset(pstOut, 0, sizeof(*pstOut));
  dao_sv_init(&pstOut->stAscii);
  if ((NULL == pcText) || ('\0' == pcText[0]))
  {
    return;
  }
  uLen = strlen(pcText);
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
    if (DM_TRUE == dao__is_cjk_cp(u32Cp))
    {
      if (stWord.uLen >= 2u)
      {
        if (DM_FALSE == dao_sv_contains(&pstOut->stAscii, stWord.pcData))
        {
          (void)dao_sv_push(&pstOut->stAscii, stWord.pcData);
        }
      }
      dao_sb_clear(&stWord);
      if (DM_FALSE == bInHan)
      {
        u32Seg++;
        bInHan = DM_TRUE;
      }
      if (pstOut->uHanLen < DAO__ATTR_MAX_HAN)
      {
        pstOut->au32Cp[pstOut->uHanLen] = u32Cp;
        pstOut->au32Seg[pstOut->uHanLen] = u32Seg;
        pstOut->uHanLen++;
      }
    }
    else if ((u32Cp < 128u) && (0 != isalnum((unsigned char)u32Cp)))
    {
      bInHan = DM_FALSE;
      (void)dao_sb_append_ch(&stWord, (char)tolower((unsigned char)u32Cp));
    }
    else
    {
      bInHan = DM_FALSE;
      if (stWord.uLen >= 2u)
      {
        if (DM_FALSE == dao_sv_contains(&pstOut->stAscii, stWord.pcData))
        {
          (void)dao_sv_push(&pstOut->stAscii, stWord.pcData);
        }
      }
      dao_sb_clear(&stWord);
    }
    uPos += uStep;
  }
  if ((stWord.uLen >= 2u) && (DM_FALSE == dao_sv_contains(&pstOut->stAscii, stWord.pcData)))
  {
    (void)dao_sv_push(&pstOut->stAscii, stWord.pcData);
  }
  dao_sb_free(&stWord);
  return;
}

static void dao__seq_free(dm_io dao__han_seq_st *pstSeq)
{
  dao_sv_free(&pstSeq->stAscii);
  memset(pstSeq, 0, sizeof(*pstSeq));
  return;
}

static void dao__expand_synonyms(dm_in const char *pcText, dm_in const dao_config_st *pstCfg,
                                 dm_out dao_sb_st *pstOut)
{
  size_t uG = 0u;

  dao_sb_init(pstOut);
  if ((NULL == pcText) || ('\0' == pcText[0]))
  {
    return;
  }
  (void)dao_sb_append(pstOut, pcText);
  if (NULL == pstCfg)
  {
    return;
  }
  for (uG = 0u; uG < pstCfg->stSearch.uSynonymGroups; uG++)
  {
    const dao_sv_st *pstGrp = &pstCfg->stSearch.pstSynonyms[uG];
    bool_t bHit = DM_FALSE;
    size_t uK = 0u;

    for (uK = 0u; uK < pstGrp->uLen; uK++)
    {
      if (('\0' != pstGrp->ppcItems[uK][0]) && (NULL != strstr(pcText, pstGrp->ppcItems[uK])))
      {
        bHit = DM_TRUE;
        break;
      }
    }
    if (DM_FALSE == bHit)
    {
      continue;
    }
    for (uK = 0u; uK < pstGrp->uLen; uK++)
    {
      if (('\0' != pstGrp->ppcItems[uK][0]) &&
          (NULL == strstr(pstOut->pcData, pstGrp->ppcItems[uK])))
      {
        (void)dao_sb_append_ch(pstOut, ' ');
        (void)dao_sb_append(pstOut, pstGrp->ppcItems[uK]);
      }
    }
  }
  return;
}

static bool_t dao__seq_has_bigram(dm_in const dao__han_seq_st *pstSeq, dm_in uint32 u32A,
                                  dm_in uint32 u32B)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx + 1u < pstSeq->uHanLen; uIdx++)
  {
    if ((pstSeq->au32Seg[uIdx] == pstSeq->au32Seg[uIdx + 1u]) && (pstSeq->au32Cp[uIdx] == u32A) &&
        (pstSeq->au32Cp[uIdx + 1u] == u32B))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dao__mark_term_seq(dm_in const dao__han_seq_st *pstSeq,
                               dm_in const dao__han_seq_st *pstTerm,
                               dm_io bool_t abCov[DAO__ATTR_MAX_HAN])
{
  size_t uI = 0u;

  if (0u == pstTerm->uHanLen)
  {
    return;
  }
  for (uI = 0u; uI + pstTerm->uHanLen <= pstSeq->uHanLen; uI++)
  {
    size_t uJ = 0u;
    bool_t bMatch = DM_TRUE;

    for (uJ = 0u; uJ < pstTerm->uHanLen; uJ++)
    {
      if (pstSeq->au32Cp[uI + uJ] != pstTerm->au32Cp[uJ])
      {
        bMatch = DM_FALSE;
        break;
      }
    }
    if (DM_FALSE == bMatch)
    {
      continue;
    }
    for (uJ = 0u; uJ < pstTerm->uHanLen; uJ++)
    {
      abCov[uI + uJ] = DM_TRUE;
    }
  }
  return;
}

static void dao__mark_syn_hits(dm_in const char *pcText, dm_in const char *pcOtherExp,
                               dm_in const dao_config_st *pstCfg,
                               dm_in const dao__han_seq_st *pstSeq,
                               dm_io bool_t abCov[DAO__ATTR_MAX_HAN])
{
  size_t uG = 0u;

  if ((NULL == pstCfg) || (NULL == pcText) || (NULL == pcOtherExp))
  {
    return;
  }
  for (uG = 0u; uG < pstCfg->stSearch.uSynonymGroups; uG++)
  {
    const dao_sv_st *pstGrp = &pstCfg->stSearch.pstSynonyms[uG];
    bool_t bOtherHit = DM_FALSE;
    size_t uK = 0u;

    for (uK = 0u; uK < pstGrp->uLen; uK++)
    {
      if (('\0' != pstGrp->ppcItems[uK][0]) && (NULL != strstr(pcOtherExp, pstGrp->ppcItems[uK])))
      {
        bOtherHit = DM_TRUE;
        break;
      }
    }
    if (DM_FALSE == bOtherHit)
    {
      continue;
    }
    for (uK = 0u; uK < pstGrp->uLen; uK++)
    {
      const char *pcTerm = pstGrp->ppcItems[uK];
      dao__han_seq_st stTerm;

      if (('\0' == pcTerm[0]) || (NULL == strstr(pcText, pcTerm)))
      {
        continue;
      }
      dao__extract_seq(pcTerm, &stTerm);
      dao__mark_term_seq(pstSeq, &stTerm, abCov);
      dao__seq_free(&stTerm);
    }
  }
  return;
}

static double dao__directed_coverage(dm_in const char *pcSrcText,
                                     dm_in const dao__han_seq_st *pstSrc,
                                     dm_in const char *pcDstExp,
                                     dm_in const dao__han_seq_st *pstDstExp,
                                     dm_in const dao_config_st *pstCfg)
{
  bool_t abCov[DAO__ATTR_MAX_HAN];
  size_t uIdx = 0u;
  size_t uCovHan = 0u;
  size_t uCovAscii = 0u;
  size_t uRuns = 0u;
  bool_t bPrevCov = DM_FALSE;
  size_t uTotal = 0u;
  double dRatio = 0.0;

  uTotal = pstSrc->uHanLen + pstSrc->stAscii.uLen;
  if (0u == uTotal)
  {
    return 0.0;
  }
  memset(abCov, 0, sizeof(abCov));
  for (uIdx = 0u; uIdx + 1u < pstSrc->uHanLen; uIdx++)
  {
    if ((pstSrc->au32Seg[uIdx] == pstSrc->au32Seg[uIdx + 1u]) &&
        (DM_TRUE ==
         dao__seq_has_bigram(pstDstExp, pstSrc->au32Cp[uIdx], pstSrc->au32Cp[uIdx + 1u])))
    {
      abCov[uIdx] = DM_TRUE;
      abCov[uIdx + 1u] = DM_TRUE;
    }
  }
  dao__mark_syn_hits(pcSrcText, pcDstExp, pstCfg, pstSrc, abCov);
  for (uIdx = 0u; uIdx < pstSrc->uHanLen; uIdx++)
  {
    if (DM_TRUE == abCov[uIdx])
    {
      uCovHan++;
      if ((DM_FALSE == bPrevCov) ||
          ((uIdx > 0u) && (pstSrc->au32Seg[uIdx] != pstSrc->au32Seg[uIdx - 1u])))
      {
        uRuns++;
      }
      bPrevCov = DM_TRUE;
    }
    else
    {
      bPrevCov = DM_FALSE;
    }
  }
  for (uIdx = 0u; uIdx < pstSrc->stAscii.uLen; uIdx++)
  {
    if (DM_TRUE == dao_sv_contains(&pstDstExp->stAscii, pstSrc->stAscii.ppcItems[uIdx]))
    {
      uCovAscii++;
      uRuns++;
    }
  }
  dRatio = (double)(uCovHan + uCovAscii) / (double)uTotal;
  if ((1u == uRuns) && (0u == uCovAscii) &&
      ((uCovHan < 3u) || ((3u == uCovHan) && ((uCovHan * 2u) < pstSrc->uHanLen))))
  {
    dRatio *= 0.5;
  }
  return dRatio;
}

double dao_attr_sentence_rel(dm_in const char *pcPhen, dm_in const char *pcSent,
                             dm_in const dao_config_st *pstCfg)
{
  dao_sb_st stPhenExp;
  dao_sb_st stSentExp;
  dao__han_seq_st stPhenSeq;
  dao__han_seq_st stSentSeq;
  dao__han_seq_st stPhenExpSeq;
  dao__han_seq_st stSentExpSeq;
  double dCovPhen = 0.0;
  double dCovSent = 0.0;

  if ((NULL == pcPhen) || ('\0' == pcPhen[0]) || (NULL == pcSent) || ('\0' == pcSent[0]))
  {
    return 0.0;
  }
  dao__expand_synonyms(pcPhen, pstCfg, &stPhenExp);
  dao__expand_synonyms(pcSent, pstCfg, &stSentExp);
  dao__extract_seq(pcPhen, &stPhenSeq);
  dao__extract_seq(pcSent, &stSentSeq);
  dao__extract_seq(stPhenExp.pcData, &stPhenExpSeq);
  dao__extract_seq(stSentExp.pcData, &stSentExpSeq);

  dCovPhen = dao__directed_coverage(pcPhen, &stPhenSeq, stSentExp.pcData, &stSentExpSeq, pstCfg);
  dCovSent = dao__directed_coverage(pcSent, &stSentSeq, stPhenExp.pcData, &stPhenExpSeq, pstCfg);

  dao__seq_free(&stPhenSeq);
  dao__seq_free(&stSentSeq);
  dao__seq_free(&stPhenExpSeq);
  dao__seq_free(&stSentExpSeq);
  dao_sb_free(&stPhenExp);
  dao_sb_free(&stSentExp);

  dCovSent *= 0.7;
  return (dCovPhen >= dCovSent) ? dCovPhen : dCovSent;
}

/* ==========================================================================
 * 2. 正文分句、链上卡扫描与候选排序
 * ========================================================================== */

static const char *dao__strip_list_prefix(dm_in const char *pcStr)
{
  const char *pcP = pcStr;

  while (('\0' != *pcP) && (0 != isspace((unsigned char)*pcP)))
  {
    pcP++;
  }
  if (('-' == *pcP) || ('*' == *pcP))
  {
    pcP++;
    while (('\0' != *pcP) && (0 != isspace((unsigned char)*pcP)))
    {
      pcP++;
    }
    return pcP;
  }
  if (0 != isdigit((unsigned char)*pcP))
  {
    const char *pcNum = pcP;
    while (0 != isdigit((unsigned char)*pcNum))
    {
      pcNum++;
    }
    if (('.' == *pcNum) || (')' == *pcNum))
    {
      pcNum++;
      while (('\0' != *pcNum) && (0 != isspace((unsigned char)*pcNum)))
      {
        pcNum++;
      }
      return pcNum;
    }
    if ((0 == strncmp(pcNum, "\xe3\x80\x81", 3u)) || (0 == strncmp(pcNum, "\xef\xbc\x8e", 3u)))
    {
      pcNum += 3;
      while (('\0' != *pcNum) && (0 != isspace((unsigned char)*pcNum)))
      {
        pcNum++;
      }
      return pcNum;
    }
  }
  return pcP;
}

static bool_t dao__is_sent_delim(dm_in const char *pcCur, dm_out size_t *puAdv)
{
  if (('\n' == pcCur[0]) || ('\r' == pcCur[0]) || (';' == pcCur[0]))
  {
    *puAdv = 1u;
    return DM_TRUE;
  }
  if ((0 == strncmp(pcCur, "\xe3\x80\x82", 3u)) || (0 == strncmp(pcCur, "\xef\xbc\x9b", 3u)) ||
      (0 == strncmp(pcCur, "\xef\xbc\x81", 3u)) || (0 == strncmp(pcCur, "\xef\xbc\x9f", 3u)))
  {
    *puAdv = 3u;
    return DM_TRUE;
  }
  *puAdv = 0u;
  return DM_FALSE;
}

static void dao__split_sentences(dm_in const char *pcText, dm_out dao_sv_st *pstOut)
{
  const char *pcCur = pcText;
  dao_sb_st stBuf;

  dao_sv_init(pstOut);
  if ((NULL == pcText) || ('\0' == pcText[0]))
  {
    return;
  }
  dao_sb_init(&stBuf);
  while ('\0' != *pcCur)
  {
    size_t uAdv = 0u;
    if (DM_TRUE == dao__is_sent_delim(pcCur, &uAdv))
    {
      if (stBuf.uLen > 0u)
      {
        const char *pcClean = dao__strip_list_prefix(stBuf.pcData);
        if (('\0' != pcClean[0]) && (DM_FALSE == dao_card_is_placeholder(pcClean)))
        {
          (void)dao_sv_push(pstOut, pcClean);
        }
        dao_sb_clear(&stBuf);
      }
      pcCur += uAdv;
      continue;
    }
    (void)dao_sb_append_ch(&stBuf, *pcCur);
    pcCur++;
  }
  if (stBuf.uLen > 0u)
  {
    const char *pcClean = dao__strip_list_prefix(stBuf.pcData);
    if (('\0' != pcClean[0]) && (DM_FALSE == dao_card_is_placeholder(pcClean)))
    {
      (void)dao_sv_push(pstOut, pcClean);
    }
  }
  dao_sb_free(&stBuf);
  return;
}

static int dao__layer_depth(dm_in dao_layer_et eL)
{
  switch (eL)
  {
  case DAO_LAYER_DAO:
    return 0;
  case DAO_LAYER_FA:
    return 1;
  case DAO_LAYER_SHI:
    return 2;
  case DAO_LAYER_SHU:
    return 3;
  case DAO_LAYER_QI:
    return 4;
  default:
    return -1;
  }
}

static bool_t dao__marks_has(dm_in const dao_card_marks_st *pstArr, dm_in size_t uLen,
                             dm_in const char *pcCardId, dm_in size_t uNo)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    if ((NULL != pstArr[uIdx].pcCardId) && (0 == strcmp(pstArr[uIdx].pcCardId, pcCardId)))
    {
      size_t uK = 0u;
      for (uK = 0u; uK < pstArr[uIdx].uLen; uK++)
      {
        if (pstArr[uIdx].puItems[uK] == uNo)
        {
          return DM_TRUE;
        }
      }
      return DM_FALSE;
    }
  }
  return DM_FALSE;
}

static void dao__cand_free(dm_io dao_attr_cand_st *pstC)
{
  dao_mem_free(pstC->pcCard);
  dao_mem_free(pstC->pcWhere);
  dao_mem_free(pstC->pcSnippet);
  dao_mem_free(pstC->pcStep);
  memset(pstC, 0, sizeof(*pstC));
  return;
}

static void dao__update_card_best(dm_io dao_attr_cand_st *pstBest, dm_in double dRel,
                                  dm_in dao_reason_et eReason, dm_in const char *pcWhere,
                                  dm_in const char *pcSnip)
{
  if (dRel <= pstBest->dRel)
  {
    return;
  }
  pstBest->dRel = dRel;
  pstBest->eReason = eReason;
  dao_mem_free(pstBest->pcWhere);
  pstBest->pcWhere = dao_strdup_tag(pcWhere, DAO_MEM_TAG_SERVICE);
  dao_mem_free(pstBest->pcSnippet);
  pstBest->pcSnippet = dao_strdup_tag((NULL != pcSnip) ? pcSnip : "", DAO_MEM_TAG_SERVICE);
  dao_mem_free(pstBest->pcStep);
  pstBest->pcStep = (DAO_REASON_AI_CANNOT == eReason)
                        ? dao_strdup_tag((NULL != pcSnip) ? pcSnip : "", DAO_MEM_TAG_SERVICE)
                        : NULL;
  return;
}

static void dao__score_section_sents(dm_in const char *pcPhen, dm_in const dao_card_st *pstCard,
                                     dm_in const char *pcHeading, dm_in const dao_config_st *pstCfg,
                                     dm_io dao_attr_cand_st *pstBest)
{
  dao_sb_st stSec;
  dao_sv_st stSents;
  size_t uIdx = 0u;
  double dMult =
      (0 == strcmp(pcHeading,
                   "\xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd"))
          ? 0.8
          : 1.0;
  dao_reason_et eR = (0 == strcmp(pcHeading, "AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84"))
                         ? DAO_REASON_AI_CANNOT
                         : DAO_REASON_CARD_WRONG;

  dao_card_section_text(pstCard, pcHeading, &stSec);
  dao__split_sentences(stSec.pcData, &stSents);
  for (uIdx = 0u; uIdx < stSents.uLen; uIdx++)
  {
    double dRel = dao_attr_sentence_rel(pcPhen, stSents.ppcItems[uIdx], pstCfg) * dMult;
    dao__update_card_best(pstBest, dRel, eR, pcHeading, stSents.ppcItems[uIdx]);
  }
  dao_sv_free(&stSents);
  dao_sb_free(&stSec);
  return;
}

static void dao__score_card_normal(dm_in const dao_attr_eval_req_st *pstReq,
                                   dm_in const char *pcPhen, dm_in const dao_card_st *pstCard,
                                   dm_in bool_t bAuto, dm_out dao_attr_cand_st *pstBest)
{
  size_t uIdx = 0u;
  const dao_task_st *pstT = pstReq->pstTask;

  memset(pstBest, 0, sizeof(*pstBest));
  pstBest->pcCard = dao_strdup_tag(pstCard->pcId, DAO_MEM_TAG_SERVICE);
  pstBest->eLayer = pstCard->eLayer;

  /* 1. 执行清单逐条比对（已勾 / 未勾 / 不适用 / 自动带出上级按×0.8判卡的问题） */
  for (uIdx = 0u; uIdx < pstCard->stChecklist.uLen; uIdx++)
  {
    const char *pcItem = pstCard->stChecklist.ppcItems[uIdx];
    size_t uNo = uIdx + 1u;
    double dRel = 0.0;
    dao_reason_et eR = DAO_REASON_CARD_WRONG;
    char acWhere[48];

    if (DM_TRUE == dao_card_is_placeholder(pcItem))
    {
      continue;
    }
    dRel = dao_attr_sentence_rel(pcPhen, pcItem, pstReq->pstCfg);
    if (DM_TRUE == bAuto)
    {
      dRel *= 0.8;
      eR = DAO_REASON_CARD_WRONG;
      (void)snprintf(acWhere, sizeof(acWhere), "auto_checklist#%zu", uNo);
    }
    else if (DM_TRUE == pstT->bHasBackfill)
    {
      bool_t bTicked = dao__marks_has(pstT->stBackfill.pstChecklist, pstT->stBackfill.uChecklistLen,
                                      pstCard->pcId, uNo);
      bool_t bNa = dao__marks_has(pstT->stBackfill.pstNotApp, pstT->stBackfill.uNotAppLen,
                                  pstCard->pcId, uNo);
      if (DM_TRUE == bTicked)
      {
        eR = DAO_REASON_CARD_WRONG;
        (void)snprintf(acWhere, sizeof(acWhere), "checklist#%zu(ticked)", uNo);
      }
      else if (DM_TRUE == bNa)
      {
        eR = DAO_REASON_OFF_SCRIPT;
        (void)snprintf(acWhere, sizeof(acWhere), "checklist#%zu(not_applicable)", uNo);
      }
      else
      {
        eR = DAO_REASON_OFF_SCRIPT;
        (void)snprintf(acWhere, sizeof(acWhere), "checklist#%zu(unticked)", uNo);
      }
    }
    else
    {
      dRel *= 0.8;
      eR = DAO_REASON_CARD_WRONG;
      (void)snprintf(acWhere, sizeof(acWhere), "checklist#%zu", uNo);
    }
    dao__update_card_best(pstBest, dRel, eR, acWhere, pcItem);
  }
  /* 2. 做到什么算好 (×0.8) */
  dao__score_section_sents(
      pcPhen, pstCard, "\xe5\x81\x9a\xe5\x88\xb0\xe4\xbb\x80\xe4\xb9\x88\xe7\xae\x97\xe5\xa5\xbd",
      pstReq->pstCfg, pstBest);
  /* 3. 什么现象说明它可能错了 (×1.0) */
  dao__score_section_sents(
      pcPhen, pstCard,
      "\xe4\xbb\x80\xe4\xb9\x88\xe7\x8e\xb0\xe8\xb1\xa1\xe8\xaf\xb4\xe6\x98\x8e\xe5\xae\x83"
      "\xe5\x8f\xaf\xe8\x83\xbd\xe9\x94\x99\xe4\xba\x86",
      pstReq->pstCfg, pstBest);
  /* 4. AI 做不到的 (×1.0) */
  dao__score_section_sents(pcPhen, pstCard, "AI \xe5\x81\x9a\xe4\xb8\x8d\xe5\x88\xb0\xe7\x9a\x84",
                           pstReq->pstCfg, pstBest);
  return;
}

static void dao__score_card_not_written(dm_in const dao_attr_eval_req_st *pstReq,
                                        dm_in const char *pcPhen, dm_in const dao_card_st *pstCard,
                                        dm_out dao_attr_cand_st *pstBest)
{
  size_t uIdx = 0u;
  dao_sb_st stSec;
  dao_sv_st stSents;

  memset(pstBest, 0, sizeof(*pstBest));
  pstBest->pcCard = dao_strdup_tag(pstCard->pcId, DAO_MEM_TAG_SERVICE);
  pstBest->eLayer = pstCard->eLayer;

  if (NULL != pstCard->pcTitle)
  {
    dao__update_card_best(pstBest, dao_attr_sentence_rel(pcPhen, pstCard->pcTitle, pstReq->pstCfg),
                          DAO_REASON_NOT_WRITTEN, "title", pstCard->pcTitle);
  }
  if (NULL != pstCard->pcUseWhen)
  {
    dao__update_card_best(pstBest,
                          dao_attr_sentence_rel(pcPhen, pstCard->pcUseWhen, pstReq->pstCfg),
                          DAO_REASON_NOT_WRITTEN, "use_when", pstCard->pcUseWhen);
  }
  for (uIdx = 0u; uIdx < pstCard->stProblemTypes.uLen; uIdx++)
  {
    const char *pcPt = pstCard->stProblemTypes.ppcItems[uIdx];
    dao__update_card_best(pstBest, dao_attr_sentence_rel(pcPhen, pcPt, pstReq->pstCfg),
                          DAO_REASON_NOT_WRITTEN, "problem_types", pcPt);
  }
  dao_card_section_text(pstCard, "\xe5\x81\x9a\xe6\xb3\x95", &stSec);
  dao__split_sentences(stSec.pcData, &stSents);
  for (uIdx = 0u; uIdx < stSents.uLen; uIdx++)
  {
    dao__update_card_best(
        pstBest, dao_attr_sentence_rel(pcPhen, stSents.ppcItems[uIdx], pstReq->pstCfg),
        DAO_REASON_NOT_WRITTEN, "\xe5\x81\x9a\xe6\xb3\x95", stSents.ppcItems[uIdx]);
  }
  dao_sv_free(&stSents);
  dao_sb_free(&stSec);
  return;
}

static int dao__cmp_cand(dm_in const void *pvA, dm_in const void *pvB)
{
  const dao_attr_cand_st *pstA = (const dao_attr_cand_st *)pvA;
  const dao_attr_cand_st *pstB = (const dao_attr_cand_st *)pvB;
  int iDA = 0;
  int iDB = 0;

  if (fabs(pstA->dRel - pstB->dRel) > 1e-9)
  {
    return (pstB->dRel > pstA->dRel) ? 1 : -1;
  }
  iDA = dao__layer_depth(pstA->eLayer);
  iDB = dao__layer_depth(pstB->eLayer);
  if (iDA != iDB)
  {
    return (iDB > iDA) ? 1 : -1;
  }
  return strcmp((NULL != pstA->pcCard) ? pstA->pcCard : "",
                (NULL != pstB->pcCard) ? pstB->pcCard : "");
}

typedef struct dao__chain_item
{
  const dao_card_st *pstCard;
  bool_t bAuto;
} dao__chain_item_st;

static void dao__add_chain_card(dm_in const dao_card_st *pstCard, dm_in bool_t bAuto,
                                dm_io dao__chain_item_st astOut[32], dm_io size_t *puLen)
{
  size_t uK = 0u;

  for (uK = 0u; uK < *puLen; uK++)
  {
    if (0 == strcmp(astOut[uK].pstCard->pcId, pstCard->pcId))
    {
      if (DM_FALSE == bAuto)
      {
        astOut[uK].bAuto = DM_FALSE;
      }
      return;
    }
  }
  if (*puLen < 32u)
  {
    astOut[*puLen].pstCard = pstCard;
    astOut[*puLen].bAuto = bAuto;
    (*puLen)++;
  }
  return;
}

static size_t dao__collect_chain_cards(dm_in const dao_lib_st *pstLib,
                                       dm_in const dao_task_st *pstT, dm_in bool_t bSkipQi,
                                       dm_out dao__chain_item_st astOut[32])
{
  size_t uLen = 0u;
  size_t uPass = 0u;

  for (uPass = 0u; uPass < 2u; uPass++)
  {
    const dao_step_st *pstArr = (0u == uPass) ? pstT->pstSteps : pstT->pstSide;
    size_t uN = (0u == uPass) ? pstT->uStepsLen : pstT->uSideLen;
    size_t uIdx = 0u;

    for (uIdx = 0u; uIdx < uN; uIdx++)
    {
      const dao_step_st *pstS = &pstArr[uIdx];
      const dao_card_st *pstCard = NULL;
      bool_t bAuto = (NULL != pstS->pcAutoBy) ? DM_TRUE : DM_FALSE;

      if ((DAO_STEP_SELECTED != pstS->eHow) || (NULL == pstS->pcCard))
      {
        continue;
      }
      pstCard = dao_lib_get(pstLib, pstS->pcCard);
      if ((NULL == pstCard) || ((DM_TRUE == bSkipQi) && (DAO_LAYER_QI == pstCard->eLayer)))
      {
        continue;
      }
      dao__add_chain_card(pstCard, bAuto, astOut, &uLen);
    }
  }
  return uLen;
}

static void dao__push_cand(dm_io dao_attr_eval_res_st *pstRes, dm_in const dao_attr_cand_st *pstC)
{
  dao_attr_cand_st *pstDst = NULL;

  if (pstRes->uCandLen >= DAO__ATTR_CAND_MAX)
  {
    return;
  }
  if (pstRes->uCandLen == pstRes->uCandCap)
  {
    size_t uNew = (0u != pstRes->uCandCap) ? (pstRes->uCandCap * 2u) : 8u;
    dao_attr_cand_st *pstN = (dao_attr_cand_st *)dao_mem_realloc(
        pstRes->pstCands, uNew * sizeof(dao_attr_cand_st), DAO_MEM_TAG_SERVICE);
    if (NULL == pstN)
    {
      return;
    }
    pstRes->pstCands = pstN;
    pstRes->uCandCap = uNew;
  }
  pstDst = &pstRes->pstCands[pstRes->uCandLen++];
  pstDst->pcCard = dao_strdup_tag(pstC->pcCard, DAO_MEM_TAG_SERVICE);
  pstDst->eLayer = pstC->eLayer;
  pstDst->pcWhere =
      dao_strdup_tag((NULL != pstC->pcWhere) ? pstC->pcWhere : "", DAO_MEM_TAG_SERVICE);
  pstDst->pcSnippet =
      dao_strdup_tag((NULL != pstC->pcSnippet) ? pstC->pcSnippet : "", DAO_MEM_TAG_SERVICE);
  pstDst->eReason = pstC->eReason;
  pstDst->pcStep =
      (NULL != pstC->pcStep) ? dao_strdup_tag(pstC->pcStep, DAO_MEM_TAG_SERVICE) : NULL;
  pstDst->dRel = pstC->dRel;
  return;
}

static char *dao__find_task_shi_card(dm_in const dao_lib_st *pstLib, dm_in const dao_task_st *pstT)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstT->uSideLen; uIdx++)
  {
    const char *pcCid = pstT->pstSide[uIdx].pcCard;
    const dao_card_st *pstC = (NULL != pcCid) ? dao_lib_get(pstLib, pcCid) : NULL;
    if ((NULL != pstC) && (DAO_LAYER_SHI == pstC->eLayer))
    {
      return dao_strdup_tag(pcCid, DAO_MEM_TAG_SERVICE);
    }
  }
  return NULL;
}

/* ==========================================================================
 * 3. 跨层自动归因主入口
 * ========================================================================== */

bool_t dao_attr_is_explicit_none(dm_in const char *pcCard)
{
  if ((NULL == pcCard) || ('\0' == pcCard[0]))
  {
    return DM_FALSE;
  }
  if ((0 == dao_strcasecmp(pcCard, "none")) || (0 == dao_strcasecmp(pcCard, "impl")) ||
      (0 == dao_strcasecmp(pcCard, "impl_bug")) || (0 == dao_strcasecmp(pcCard, "no_card")) ||
      (0 == strcmp(pcCard, "\xe6\x97\xa0\xe5\x8d\xa1\xe8\xb4\xa3\xe4\xbb\xbb")) ||
      (0 == strcmp(pcCard, "\xe6\x97\xa0")))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static void dao__eval_from_cands(dm_in const dao_attr_eval_req_st *pstReq,
                                 dm_in dao_reason_et eGivenR, dm_in bool_t bNotWrittenMode,
                                 dm_io dao_attr_eval_res_st *pstOut)
{
  const dao_cfg_problems_st *pstP = &pstReq->pstCfg->stProblems;
  bool_t bSelf =
      ((NULL != pstReq->pcSrc) && (0 == strcmp(pstReq->pcSrc, "self"))) ? DM_TRUE : DM_FALSE;

  if ((0u == pstOut->uCandLen) || (pstOut->pstCands[0].dRel < pstP->dAttrMatch))
  {
    pstOut->pcCard = NULL;
    pstOut->eReason = (DAO_REASON_NONE != eGivenR) ? eGivenR : DAO_REASON_UNKNOWN;
    pstOut->dConfidence = (DAO_REASON_NONE != eGivenR) ? 0.3 : 0.2;
    pstOut->bNeedJudgment = DM_TRUE;
    pstOut->pcNote = dao_strdup_tag(
        (DM_TRUE == bNotWrittenMode)
            ? "not-written reason matched no non-qi card"
            : "phenomenon matched no chain sentence above attr_match; pass "
              "problem.card=<card_id> or card=\"none\" for pure impl bug",
        DAO_MEM_TAG_SERVICE);
    return;
  }

  pstOut->pcCard = dao_strdup_tag(pstOut->pstCands[0].pcCard, DAO_MEM_TAG_SERVICE);
  pstOut->eReason = (DAO_REASON_NONE != eGivenR) ? eGivenR : pstOut->pstCands[0].eReason;
  if ((DAO_REASON_AI_CANNOT == pstOut->eReason) && (NULL == pstOut->pcStep) &&
      (NULL != pstOut->pstCands[0].pcStep))
  {
    pstOut->pcStep = dao_strdup_tag(pstOut->pstCands[0].pcStep, DAO_MEM_TAG_SERVICE);
  }
  pstOut->dConfidence = 0.5 + pstOut->pstCands[0].dRel * 0.5;
  if (pstOut->dConfidence > 0.95)
  {
    pstOut->dConfidence = 0.95;
  }
  if ((pstOut->uCandLen >= 2u) &&
      ((pstOut->pstCands[0].dRel - pstOut->pstCands[1].dRel) < pstP->dAttrMargin))
  {
    if (pstOut->dConfidence >= 0.6)
    {
      pstOut->dConfidence = 0.55;
    }
    pstOut->bNeedJudgment = DM_TRUE;
    pstOut->pcNote =
        dao_strdup_tag("top two candidate cards within attr_margin", DAO_MEM_TAG_SERVICE);
  }
  if (DM_TRUE == bNotWrittenMode)
  {
    pstOut->bAutoNotWrittenGap = DM_TRUE;
  }
  if (pstOut->dConfidence < pstP->dConfidence)
  {
    pstOut->bNeedJudgment = DM_TRUE;
    if (NULL == pstOut->pcNote)
    {
      pstOut->pcNote =
          dao_strdup_tag("attribution confidence below threshold", DAO_MEM_TAG_SERVICE);
    }
  }
  if ((DM_TRUE == bSelf) && (DM_FALSE == dao_reason_deducts(pstOut->eReason)))
  {
    pstOut->bNeedJudgment = DM_TRUE;
    if (NULL == pstOut->pcNote)
    {
      pstOut->pcNote =
          dao_strdup_tag("self-selected non-deducting reason requires review", DAO_MEM_TAG_SERVICE);
    }
  }
  return;
}

void dao_attr_evaluate(dm_in const dao_attr_eval_req_st *pstReq,
                       dm_out dao_attr_eval_res_st *pstOut)
{
  const dao_problem_report_st *pstRep = NULL;
  dao_reason_et eGivenR = DAO_REASON_NONE;
  const char *pcGivenCard = NULL;
  bool_t bSelf = DM_FALSE;
  bool_t bNotWrittenMode = DM_FALSE;
  dao_sb_st stPhen;
  dao__chain_item_st astChain[32];
  size_t uChainN = 0u;
  dao_attr_cand_st astRaw[32];
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  if ((NULL == pstReq) || (NULL == pstReq->pstLib) || (NULL == pstReq->pstCfg) ||
      (NULL == pstReq->pstTask))
  {
    pstOut->eReason = DAO_REASON_UNKNOWN;
    pstOut->eLevel = DAO_PROB_MEDIUM;
    return;
  }
  pstRep = pstReq->pstRep;
  bSelf = ((NULL != pstReq->pcSrc) && (0 == strcmp(pstReq->pcSrc, "self"))) ? DM_TRUE : DM_FALSE;
  if (NULL != pstRep)
  {
    eGivenR = (NULL != pstRep->pcReason) ? dao_reason_parse(pstRep->pcReason) : DAO_REASON_NONE;
    pcGivenCard = ((NULL != pstRep->pcCard) && ('\0' != pstRep->pcCard[0])) ? pstRep->pcCard : NULL;
    if ((NULL != pstRep->pcStep) && ('\0' != pstRep->pcStep[0]))
    {
      pstOut->pcStep = dao_strdup_tag(pstRep->pcStep, DAO_MEM_TAG_SERVICE);
    }
  }
  pstOut->eLevel = dao_problem_effective_level(pstRep, pstReq->bSevereFlag, pstReq->pstCfg, NULL);

  /* 显式声明 card="none"/"impl"/"impl_bug"/"no_card"/"无卡责任"/"无" -> 确定性零卡责（0 扣分、0 judgment、0 bigram） */
  if (DM_TRUE == dao_attr_is_explicit_none(pcGivenCard))
  {
    pstOut->pcCard = NULL;
    pstOut->eReason = (DAO_REASON_NONE != eGivenR) ? eGivenR : DAO_REASON_OFF_SCRIPT;
    pstOut->dConfidence = 1.0;
    pstOut->bNeedJudgment = DM_FALSE;
    pstOut->pcNote =
        dao_strdup_tag("explicit card=none (pure implementation defect)", DAO_MEM_TAG_SERVICE);
    return;
  }

  /* 风格问题固定归到势卡 */
  if (DAO_REASON_STYLE == eGivenR)
  {
    pstOut->eReason = DAO_REASON_STYLE;
    pstOut->pcCard = dao__find_task_shi_card(pstReq->pstLib, pstReq->pstTask);
    pstOut->dConfidence = (NULL != pstOut->pcCard) ? 0.85 : 0.3;
    pstOut->bNeedJudgment = (NULL == pstOut->pcCard) ? DM_TRUE : DM_FALSE;
    return;
  }

  /* 同时显式给出原因和卡时直接采纳，仅核查把握度 / 岗位自选不扣卡 / 卡里没写缺口 */
  if ((DAO_REASON_NONE != eGivenR) && (NULL != pcGivenCard))
  {
    pstOut->eReason = eGivenR;
    pstOut->pcCard = dao_strdup_tag(pcGivenCard, DAO_MEM_TAG_SERVICE);
    pstOut->dConfidence =
        ((NULL != pstRep) && (DM_TRUE == pstRep->bHasConfidence)) ? pstRep->dConfidence : 0.85;
    if (DAO_REASON_NOT_WRITTEN == eGivenR)
    {
      pstOut->bAutoNotWrittenGap = DM_TRUE;
    }
    if ((pstOut->dConfidence < pstReq->pstCfg->stProblems.dConfidence) ||
        ((DM_TRUE == bSelf) && (DM_FALSE == dao_reason_deducts(eGivenR))))
    {
      pstOut->bNeedJudgment = DM_TRUE;
      pstOut->pcNote = dao_strdup_tag("self-selected non-deducting reason or low confidence",
                                      DAO_MEM_TAG_SERVICE);
    }
    return;
  }

  /* R-2: 显式给出卡但省略 reason 时，按清单勾选态确定性判别（0 bigram 猜词，防空指针与误判 OFF_SCRIPT） */
  if ((NULL != pcGivenCard) && (DAO_REASON_NONE == eGivenR))
  {
    const dao_card_st *pstGiven = dao_lib_get(pstReq->pstLib, pcGivenCard);
    bool_t bHasExplicitSel = DM_FALSE;
    bool_t bHasAutoSel = DM_FALSE;
    bool_t bAuto = DM_FALSE;
    size_t uPass = 0u;
    size_t uS = 0u;

    for (uPass = 0u; uPass < 2u; uPass++)
    {
      const dao_step_st *pstArr =
          (0u == uPass) ? pstReq->pstTask->pstSteps : pstReq->pstTask->pstSide;
      size_t uLen = (0u == uPass) ? pstReq->pstTask->uStepsLen : pstReq->pstTask->uSideLen;
      for (uS = 0u; uS < uLen; uS++)
      {
        if ((DAO_STEP_SELECTED == pstArr[uS].eHow) && (NULL != pstArr[uS].pcCard) &&
            (0 == strcmp(pstArr[uS].pcCard, pcGivenCard)))
        {
          if (NULL != pstArr[uS].pcAutoBy)
          {
            bHasAutoSel = DM_TRUE;
          }
          else
          {
            bHasExplicitSel = DM_TRUE;
          }
        }
      }
    }
    bAuto = ((DM_TRUE == bHasAutoSel) && (DM_FALSE == bHasExplicitSel)) ? DM_TRUE : DM_FALSE;

    pstOut->pcCard = dao_strdup_tag(pcGivenCard, DAO_MEM_TAG_SERVICE);
    pstOut->eReason = DAO_REASON_CARD_WRONG;
    if ((NULL != pstGiven) && (DM_TRUE == pstReq->pstTask->bHasBackfill) && (DM_FALSE == bAuto))
    {
      dao_marks_stat_st stMs;
      memset(&stMs, 0, sizeof(stMs));
      dao_prob_marks_stat(pstGiven, &pstReq->pstTask->stBackfill, &stMs);
      if (((stMs.uTicked > 0u) || (stMs.uNotApp > 0u)) && (stMs.uApplicable > 0u) &&
          (stMs.uTicked < stMs.uApplicable))
      {
        pstOut->eReason = DAO_REASON_OFF_SCRIPT;
      }
    }
    pstOut->dConfidence =
        ((NULL != pstRep) && (DM_TRUE == pstRep->bHasConfidence)) ? pstRep->dConfidence : 0.85;
    if ((pstOut->dConfidence < pstReq->pstCfg->stProblems.dConfidence) ||
        ((DM_TRUE == bSelf) && (DM_FALSE == dao_reason_deducts(pstOut->eReason))))
    {
      pstOut->bNeedJudgment = DM_TRUE;
      pstOut->pcNote = dao_strdup_tag("self-selected non-deducting reason or low confidence",
                                      DAO_MEM_TAG_SERVICE);
    }
    return;
  }

  /* 构造 现象 + 问题类型 文本，逐层逐句打分 */
  dao_sb_init(&stPhen);
  if ((NULL != pstRep) && (NULL != pstRep->pcPhenomenon))
  {
    (void)dao_sb_append(&stPhen, pstRep->pcPhenomenon);
  }
  if ((NULL != pstRep) && (NULL != pstRep->pcProblemType) && ('\0' != pstRep->pcProblemType[0]))
  {
    if (stPhen.uLen > 0u)
    {
      (void)dao_sb_append_ch(&stPhen, ' ');
    }
    (void)dao_sb_append(&stPhen, pstRep->pcProblemType);
  }

  bNotWrittenMode =
      ((DAO_REASON_NOT_WRITTEN == eGivenR) && (NULL == pcGivenCard)) ? DM_TRUE : DM_FALSE;
  uChainN = dao__collect_chain_cards(pstReq->pstLib, pstReq->pstTask, bNotWrittenMode, astChain);
  for (uIdx = 0u; uIdx < uChainN; uIdx++)
  {
    if (DM_TRUE == bNotWrittenMode)
    {
      dao__score_card_not_written(pstReq, stPhen.pcData, astChain[uIdx].pstCard, &astRaw[uIdx]);
    }
    else
    {
      dao__score_card_normal(pstReq, stPhen.pcData, astChain[uIdx].pstCard, astChain[uIdx].bAuto,
                             &astRaw[uIdx]);
    }
  }
  if (uChainN > 1u)
  {
    qsort(astRaw, uChainN, sizeof(dao_attr_cand_st), dao__cmp_cand);
  }
  for (uIdx = 0u; uIdx < uChainN; uIdx++)
  {
    if (astRaw[uIdx].dRel >= pstReq->pstCfg->stProblems.dAttrListMin)
    {
      dao__push_cand(pstOut, &astRaw[uIdx]);
    }
    dao__cand_free(&astRaw[uIdx]);
  }
  dao_sb_free(&stPhen);

  dao__eval_from_cands(pstReq, eGivenR, bNotWrittenMode, pstOut);
  if ((NULL != pcGivenCard) && (NULL == pstOut->pcCard))
  {
    pstOut->pcCard = dao_strdup_tag(pcGivenCard, DAO_MEM_TAG_SERVICE);
  }
  if ((NULL != pstRep) && (DM_TRUE == pstRep->bHasConfidence))
  {
    pstOut->dConfidence = pstRep->dConfidence;
    if (pstOut->dConfidence < pstReq->pstCfg->stProblems.dConfidence)
    {
      pstOut->bNeedJudgment = DM_TRUE;
    }
  }
  return;
}

void dao_attr_eval_res_free(dm_io dao_attr_eval_res_st *pstRes)
{
  size_t uIdx = 0u;

  if (NULL == pstRes)
  {
    return;
  }
  dao_mem_free(pstRes->pcCard);
  dao_mem_free(pstRes->pcStep);
  dao_mem_free(pstRes->pcNote);
  for (uIdx = 0u; uIdx < pstRes->uCandLen; uIdx++)
  {
    dao__cand_free(&pstRes->pstCands[uIdx]);
  }
  dao_mem_free(pstRes->pstCands);
  memset(pstRes, 0, sizeof(*pstRes));
  return;
}

dao_json_st *dao_attr_cands_json(dm_in const dao_attr_eval_res_st *pstRes)
{
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (NULL == pstRes))
  {
    return pstArr;
  }
  for (uIdx = 0u; uIdx < pstRes->uCandLen; uIdx++)
  {
    const dao_attr_cand_st *pstC = &pstRes->pstCands[uIdx];
    dao_json_st *pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "card", pstC->pcCard);
    dao_jset_str(pstRow, "layer", dao_layer_zh(pstC->eLayer));
    dao_jset_str(pstRow, "where", (NULL != pstC->pcWhere) ? pstC->pcWhere : "");
    dao_jset_str(pstRow, "snippet", (NULL != pstC->pcSnippet) ? pstC->pcSnippet : "");
    dao_jset_str(pstRow, "reason", dao_reason_zh(pstC->eReason));
    dao_jset_num(pstRow, "relevance", pstC->dRel);
    (void)dao_json_arr_push(pstArr, pstRow);
  }
  return pstArr;
}
