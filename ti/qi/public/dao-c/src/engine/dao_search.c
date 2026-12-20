/**
 ******************************************************************************
 * @file    dao_search.c
 * @author  dao
 * @version 0.2.0
 * @brief   CJK bigram + ASCII TF-IDF 检索（动态 synonyms/favorites + mode 分流）与岗位挑卡。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <ctype.h>  /* isalnum / isalpha / isspace / tolower */
#include <math.h>   /* floor / log */
#include <stdlib.h> /* qsort */
#include <string.h> /* memchr / memcpy / memset / strcmp / strlen / strstr */

/* ==========================================================================
 * UTF-8 分词（CJK bigram + 小写 ASCII 词元）
 * ========================================================================== */

static bool_t dao__is_han(dm_in uint32 u32Cp)
{
  return (((u32Cp >= 0x4E00u) && (u32Cp <= 0x9FFFu)) ||
          ((u32Cp >= 0x3400u) && (u32Cp <= 0x4DBFu)) || ((u32Cp >= 0xF900u) && (u32Cp <= 0xFAFFu)))
             ? DM_TRUE
             : DM_FALSE;
}

static void dao__push_unique(dm_io dao_sv_st *pstSv, dm_in const char *pcStr, dm_in size_t uLen)
{
  char *pcTmp = dao_strndup(pcStr, uLen);
  if (NULL == pcTmp)
  {
    return;
  }
  if (DM_FALSE == dao_sv_contains(pstSv, pcTmp))
  {
    (void)dao_sv_push(pstSv, pcTmp);
  }
  dao_mem_free(pcTmp);
  return;
}

static void dao__flush_han(dm_in const char **ppcStarts, dm_in const size_t *puLens,
                           dm_in size_t uCount, dm_io dao_sv_st *pstOut)
{
  if (1u == uCount)
  {
    dao__push_unique(pstOut, ppcStarts[0], puLens[0]);
  }
  else if (uCount >= 2u)
  {
    char acBuf[16];
    size_t uIdx = 0u;
    for (uIdx = 0u; uIdx + 1u < uCount; uIdx++)
    {
      size_t uTot = puLens[uIdx] + puLens[uIdx + 1u];
      if (uTot < sizeof(acBuf))
      {
        memcpy(acBuf, ppcStarts[uIdx], puLens[uIdx]);
        memcpy(acBuf + puLens[uIdx], ppcStarts[uIdx + 1u], puLens[uIdx + 1u]);
        dao__push_unique(pstOut, acBuf, uTot);
      }
    }
  }
  return;
}

static void dao__tokenize(dm_in const char *pcText, dm_out dao_sv_st *pstOut)
{
  size_t uLen = 0u;
  dao_sb_st stWord;
  const char *apcHanPtr[256];
  size_t auHanLen[256];
  size_t uHanN = 0u;
  size_t uIdx = 0u;

  dao_sv_init(pstOut);
  if ((NULL == pcText) || ('\0' == pcText[0]))
  {
    return;
  }
  uLen = strlen(pcText);
  dao_sb_init(&stWord);

  while (uIdx < uLen)
  {
    uint32 u32Cp = 0u;
    size_t uAdv = dao_utf8_decode(pcText + uIdx, uLen - uIdx, &u32Cp);
    if (0u == uAdv)
    {
      uIdx++;
      continue;
    }
    if (DM_TRUE == dao__is_han(u32Cp))
    {
      if (stWord.uLen > 1u)
      {
        dao__push_unique(pstOut, stWord.pcData, stWord.uLen);
      }
      dao_sb_clear(&stWord);
      if (256u == uHanN)
      {
        dao__flush_han(apcHanPtr, auHanLen, uHanN, pstOut);
        apcHanPtr[0] = apcHanPtr[255];
        auHanLen[0] = auHanLen[255];
        uHanN = 1u;
      }
      apcHanPtr[uHanN] = pcText + uIdx;
      auHanLen[uHanN] = uAdv;
      uHanN++;
    }
    else if ((u32Cp < 128u) && (0 != isalnum((int)u32Cp)))
    {
      if (uHanN > 0u)
      {
        dao__flush_han(apcHanPtr, auHanLen, uHanN, pstOut);
        uHanN = 0u;
      }
      (void)dao_sb_append_ch(&stWord, (char)tolower((int)u32Cp));
    }
    else if (('-' == u32Cp) && (stWord.uLen > 0u) && (uIdx + 1u < uLen) &&
             (0 != isalpha((unsigned char)pcText[uIdx + 1u])))
    {
      /* B-roll -> broll */
    }
    else
    {
      if (uHanN > 0u)
      {
        dao__flush_han(apcHanPtr, auHanLen, uHanN, pstOut);
        uHanN = 0u;
      }
      if (stWord.uLen > 1u)
      {
        dao__push_unique(pstOut, stWord.pcData, stWord.uLen);
      }
      dao_sb_clear(&stWord);
    }
    uIdx += uAdv;
  }
  if (uHanN > 0u)
  {
    dao__flush_han(apcHanPtr, auHanLen, uHanN, pstOut);
  }
  if (stWord.uLen > 1u)
  {
    dao__push_unique(pstOut, stWord.pcData, stWord.uLen);
  }
  dao_sb_free(&stWord);
  return;
}

/* ==========================================================================
 * 同义词扩展（优先动态 config.toml synonyms，缺省回退内置 12 组）
 * ========================================================================== */

static bool_t dao__contains_ci(dm_in const char *pcHay, dm_in const char *pcNeedle)
{
  size_t uHl = 0u;
  size_t uNl = 0u;
  size_t uIdx = 0u;

  if ((NULL == pcHay) || (NULL == pcNeedle) || ('\0' == pcNeedle[0]))
  {
    return DM_FALSE;
  }
  uHl = strlen(pcHay);
  uNl = strlen(pcNeedle);
  if (uNl > uHl)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx + uNl <= uHl; uIdx++)
  {
    if (0 == dao_strncasecmp(pcHay + uIdx, pcNeedle, uNl))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dao__append_syn_group(dm_in const char *pcQuery, dm_in const dao_sv_st *pstGrp,
                                  dm_io dao_sb_st *pstExtra)
{
  bool_t bHit = DM_FALSE;
  size_t uK = 0u;

  for (uK = 0u; uK < pstGrp->uLen; uK++)
  {
    if (DM_TRUE == dao__contains_ci(pcQuery, pstGrp->ppcItems[uK]))
    {
      bHit = DM_TRUE;
      break;
    }
  }
  if (DM_FALSE == bHit)
  {
    return;
  }
  for (uK = 0u; uK < pstGrp->uLen; uK++)
  {
    if (DM_TRUE == dao__contains_ci(pcQuery, pstGrp->ppcItems[uK]))
    {
      continue;
    }
    if (pstExtra->uLen > 0u)
    {
      (void)dao_sb_append_ch(pstExtra, ' ');
    }
    (void)dao_sb_append(pstExtra, pstGrp->ppcItems[uK]);
  }
  return;
}

static void dao__collect_synonyms(dm_in const char *pcQuery, dm_in const dao_config_st *pstCfg,
                                  dm_out dao_sb_st *pstExtra)
{
  size_t uG = 0u;

  dao_sb_clear(pstExtra);
  if ((NULL == pstCfg) || (0u == pstCfg->stSearch.uSynonymGroups))
  {
    return;
  }
  for (uG = 0u; uG < pstCfg->stSearch.uSynonymGroups; uG++)
  {
    dao__append_syn_group(pcQuery, &pstCfg->stSearch.pstSynonyms[uG], pstExtra);
  }
  return;
}

static bool_t dao__is_favorite_card(dm_in const dao_search_filter_st *pstFilter,
                                    dm_in const char *pcCardId)
{
  const dao_config_st *pstCfg = (NULL != pstFilter) ? pstFilter->pstCfg : NULL;
  size_t uIdx = 0u;

  if ((NULL == pstCfg) || (0u == pstCfg->stSearch.uFavLen))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstCfg->stSearch.uFavLen; uIdx++)
  {
    const dao_cfg_fav_st *pstFav = &pstCfg->stSearch.pstFavs[uIdx];
    bool_t bPostOk =
        ((0 == strcmp(pstFav->pcPost, "*")) ||
         ((NULL != pstFilter->pcPost) && (0 == strcmp(pstFav->pcPost, pstFilter->pcPost))))
            ? DM_TRUE
            : DM_FALSE;
    bool_t bSubOk =
        ((0 == strcmp(pstFav->pcSubtask, "*")) ||
         ((NULL != pstFilter->pcSubtask) && (0 == strcmp(pstFav->pcSubtask, pstFilter->pcSubtask))))
            ? DM_TRUE
            : DM_FALSE;
    if ((DM_TRUE == bPostOk) && (DM_TRUE == bSubOk) &&
        (DM_TRUE == dao_sv_contains(&pstFav->stCards, pcCardId)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

/* ==========================================================================
 * TF-IDF 字段匹配检索
 * ========================================================================== */

typedef struct dao__card_fields
{
  dao_sv_st stTitle;
  dao_sv_st stProblems;
  dao_sv_st stUseWhen;
  dao_sv_st stId;
  dao_sv_st stNotWhen;
} dao__card_fields_st;

typedef struct dao__qtok
{
  char *pcTok;
  double dIdf;
} dao__qtok_st;

static void dao__build_fields(dm_in const dao_card_st *pstC, dm_out dao__card_fields_st *pstF)
{
  dao_sb_st stTmp;
  size_t uIdx = 0u;
  const char *pcCur = NULL;

  dao__tokenize(pstC->pcTitle, &pstF->stTitle);
  dao_sb_init(&stTmp);
  for (uIdx = 0u; uIdx < pstC->stProblemTypes.uLen; uIdx++)
  {
    if (uIdx > 0u)
    {
      (void)dao_sb_append_ch(&stTmp, ' ');
    }
    (void)dao_sb_append(&stTmp, pstC->stProblemTypes.ppcItems[uIdx]);
  }
  dao__tokenize(stTmp.pcData, &pstF->stProblems);
  dao__tokenize(pstC->pcUseWhen, &pstF->stUseWhen);
  dao_sb_clear(&stTmp);
  for (pcCur = pstC->pcId; '\0' != *pcCur; pcCur++)
  {
    (void)dao_sb_append_ch(&stTmp, ('-' == *pcCur) ? ' ' : *pcCur);
  }
  dao__tokenize(stTmp.pcData, &pstF->stId);
  dao__tokenize(pstC->pcNotWhen, &pstF->stNotWhen);
  dao_sb_free(&stTmp);
  return;
}

static void dao__free_fields(dm_io dao__card_fields_st *pstF)
{
  dao_sv_free(&pstF->stTitle);
  dao_sv_free(&pstF->stProblems);
  dao_sv_free(&pstF->stUseWhen);
  dao_sv_free(&pstF->stId);
  dao_sv_free(&pstF->stNotWhen);
  return;
}

void dao_search_result_free(dm_io dao_search_result_st *pstRes)
{
  size_t uIdx = 0u;

  if (NULL == pstRes)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstRes->uLen; uIdx++)
  {
    dao_mem_free(pstRes->pstItems[uIdx].pcPinnedBy);
    dao_sv_free(&pstRes->pstItems[uIdx].stMatched);
  }
  dao_mem_free(pstRes->pstItems);
  memset(pstRes, 0, sizeof(*pstRes));
  return;
}

static int dao__cmp_hit(dm_in const void *pvA, dm_in const void *pvB)
{
  const dao_search_hit_st *pstA = (const dao_search_hit_st *)pvA;
  const dao_search_hit_st *pstB = (const dao_search_hit_st *)pvB;

  if (pstB->dScore > pstA->dScore)
  {
    return 1;
  }
  if (pstB->dScore < pstA->dScore)
  {
    return -1;
  }
  if (pstB->dMatching > pstA->dMatching)
  {
    return 1;
  }
  if (pstB->dMatching < pstA->dMatching)
  {
    return -1;
  }
  return strcmp(pstA->pstCard->pcId, pstB->pstCard->pcId);
}

typedef struct dao__qtok_req
{
  const dao_lib_st *pstLib;
  const dao__card_fields_st *pstAll;
  const dao_sv_st *pstOwn;
  const dao_sv_st *pstSyn;
  double dSynW;
} dao__qtok_req_st;

static size_t dao__build_qtoks(dm_in const dao__qtok_req_st *pstReq, dm_out dao__qtok_st *pstQtoks)
{
  size_t uQlen = 0u;
  double dNdocs = (double)pstReq->pstLib->uLen;
  int iPass = 0;

  for (iPass = 0; iPass < 2; iPass++)
  {
    const dao_sv_st *pstSrc = (0 == iPass) ? pstReq->pstOwn : pstReq->pstSyn;
    double dFactor = (0 == iPass) ? 1.0 : pstReq->dSynW;
    size_t uIdx = 0u;
    for (uIdx = 0u; uIdx < pstSrc->uLen; uIdx++)
    {
      const char *pcTok = pstSrc->ppcItems[uIdx];
      size_t uDf = 0u;
      size_t uD = 0u;
      if ((1 == iPass) && (DM_TRUE == dao_sv_contains(pstReq->pstOwn, pcTok)))
      {
        continue;
      }
      for (uD = 0u; uD < pstReq->pstLib->uLen; uD++)
      {
        if ((DM_TRUE == dao_sv_contains(&pstReq->pstAll[uD].stTitle, pcTok)) ||
            (DM_TRUE == dao_sv_contains(&pstReq->pstAll[uD].stProblems, pcTok)) ||
            (DM_TRUE == dao_sv_contains(&pstReq->pstAll[uD].stUseWhen, pcTok)) ||
            (DM_TRUE == dao_sv_contains(&pstReq->pstAll[uD].stId, pcTok)))
        {
          uDf++;
        }
      }
      if (uDf > 0u)
      {
        pstQtoks[uQlen].pcTok = dao_strdup_tag(pcTok, DAO_MEM_TAG_SEARCH);
        pstQtoks[uQlen].dIdf = dFactor * log(1.0 + (dNdocs / (double)uDf));
        uQlen++;
      }
    }
  }
  return uQlen;
}

static double dao__score_card_doc(dm_in const dao__card_fields_st *pstF,
                                  dm_in const dao__qtok_st *pstQtoks, dm_in size_t uQlen,
                                  dm_in const dao_cfg_search_st *pstScfg,
                                  dm_io dao_sv_st *pstMatched)
{
  double dWtTitle = (NULL != pstScfg) ? pstScfg->dWeightTitle : 3.0;
  double dWtProb = (NULL != pstScfg) ? pstScfg->dWeightProblems : 3.0;
  double dWtUse = (NULL != pstScfg) ? pstScfg->dWeightUseWhen : 2.0;
  double dWtId = (NULL != pstScfg) ? pstScfg->dWeightId : 1.0;
  double dWtNot = (NULL != pstScfg) ? pstScfg->dWeightNotWhen : 2.0;
  double dMaxW = (dWtTitle > dWtProb) ? dWtTitle : dWtProb;
  double dScore = 0.0;
  size_t uQ = 0u;

  if (dMaxW <= 0.0)
  {
    dMaxW = 3.0;
  }
  for (uQ = 0u; uQ < uQlen; uQ++)
  {
    const char *pcTok = pstQtoks[uQ].pcTok;
    double dBest = 0.0;
    if ((DM_TRUE == dao_sv_contains(&pstF->stTitle, pcTok)) && (dWtTitle > dBest))
    {
      dBest = dWtTitle;
    }
    if ((DM_TRUE == dao_sv_contains(&pstF->stProblems, pcTok)) && (dWtProb > dBest))
    {
      dBest = dWtProb;
    }
    if ((DM_TRUE == dao_sv_contains(&pstF->stUseWhen, pcTok)) && (dWtUse > dBest))
    {
      dBest = dWtUse;
    }
    if ((DM_TRUE == dao_sv_contains(&pstF->stId, pcTok)) && (dWtId > dBest))
    {
      dBest = dWtId;
    }
    if (dBest > 0.0)
    {
      dScore += (pstQtoks[uQ].dIdf * dBest) / dMaxW;
      (void)dao_sv_push(pstMatched, pcTok);
    }
    if (DM_TRUE == dao_sv_contains(&pstF->stNotWhen, pcTok))
    {
      dScore -= (pstQtoks[uQ].dIdf * dWtNot) / dMaxW;
    }
  }
  return dScore;
}

static bool_t dao__search_role_matches(dm_in const dao_card_st *pstC,
                                       dm_in const dao_search_filter_st *pstFilter)
{
  dao_sb_st stPost;
  size_t uIdx = 0u;
  bool_t bHit = DM_FALSE;

  if ((0u == pstC->stRoles.uLen) || (NULL == pstFilter) || (DM_TRUE == pstFilter->bAllRoles) ||
      (NULL == pstFilter->pcPost) || ('\0' == pstFilter->pcPost[0]))
  {
    return DM_TRUE;
  }
  dao_sb_init(&stPost);
  (void)dao_actor_post(pstFilter->pcPost, &stPost);
  for (uIdx = 0u; uIdx < pstC->stRoles.uLen; uIdx++)
  {
    const char *pcR = pstC->stRoles.ppcItems[uIdx];
    if ((0 == strcmp(pcR, "*")) || (0 == strcmp(pcR, pstFilter->pcPost)) ||
        ((stPost.uLen > 0u) && (0 == strcmp(pcR, stPost.pcData))))
    {
      bHit = DM_TRUE;
      break;
    }
  }
  dao_sb_free(&stPost);
  return bHit;
}

typedef struct dao__pack_pin
{
  char *pcCardId;
  char *pcPackId;
  double dBoost;
} dao__pack_pin_st;

typedef struct dao__pack_pins
{
  dao__pack_pin_st *pstItems;
  size_t uLen;
  size_t uCap;
} dao__pack_pins_st;

static void dao__pack_pins_free(dm_io dao__pack_pins_st *pstPins)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstPins->uLen; uIdx++)
  {
    dao_mem_free(pstPins->pstItems[uIdx].pcCardId);
    dao_mem_free(pstPins->pstItems[uIdx].pcPackId);
  }
  dao_mem_free(pstPins->pstItems);
  memset(pstPins, 0, sizeof(*pstPins));
  return;
}

static bool_t dao__search_is_pack_card(dm_in const dao_card_st *pstC)
{
  if ((NULL == pstC) || (DAO_LAYER_SHI != pstC->eDirLayer) || (NULL == pstC->pcRelPath))
  {
    return DM_FALSE;
  }
  return ((NULL != strstr(pstC->pcRelPath, "/pack/")) ||
          (NULL != strstr(pstC->pcRelPath, "\\pack\\")))
             ? DM_TRUE
             : DM_FALSE;
}

static void dao__pack_pin_upsert(dm_io dao__pack_pins_st *pstPins, dm_in const char *pcCardId,
                                 dm_in const char *pcPackId, dm_in double dBoost)
{
  size_t uIdx = 0u;

  if ((NULL == pcCardId) || ('\0' == pcCardId[0]) || (NULL == pcPackId))
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstPins->uLen; uIdx++)
  {
    if (0 == strcmp(pstPins->pstItems[uIdx].pcCardId, pcCardId))
    {
      if (dBoost > pstPins->pstItems[uIdx].dBoost)
      {
        dao_mem_free(pstPins->pstItems[uIdx].pcPackId);
        pstPins->pstItems[uIdx].pcPackId = dao_strdup_tag(pcPackId, DAO_MEM_TAG_SEARCH);
        pstPins->pstItems[uIdx].dBoost = dBoost;
      }
      return;
    }
  }
  if (pstPins->uLen == pstPins->uCap)
  {
    size_t uNewCap = (0u != pstPins->uCap) ? (pstPins->uCap * 2u) : 16u;
    dao__pack_pin_st *pstNew = (dao__pack_pin_st *)dao_mem_realloc(
        pstPins->pstItems, uNewCap * sizeof(dao__pack_pin_st), DAO_MEM_TAG_SEARCH);
    if (NULL == pstNew)
    {
      return;
    }
    pstPins->pstItems = pstNew;
    pstPins->uCap = uNewCap;
  }
  pstPins->pstItems[pstPins->uLen].pcCardId = dao_strdup_tag(pcCardId, DAO_MEM_TAG_SEARCH);
  pstPins->pstItems[pstPins->uLen].pcPackId = dao_strdup_tag(pcPackId, DAO_MEM_TAG_SEARCH);
  pstPins->pstItems[pstPins->uLen].dBoost = dBoost;
  pstPins->uLen++;
  return;
}

static void dao__pack_add_card_pins(dm_in const dao_lib_st *pstLib, dm_in const dao_card_st *pstP,
                                    dm_in double dLevelBoost, dm_io dao__pack_pins_st *pstPins)
{
  double dVisBoost = (2u == pstP->u8Visibility) ? 0.06 : ((1u == pstP->u8Visibility) ? 0.03 : 0.0);
  double dTotal = dLevelBoost + dVisBoost;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstP->stPinCards.uLen; uIdx++)
  {
    dao__pack_pin_upsert(pstPins, pstP->stPinCards.ppcItems[uIdx], pstP->pcId, dTotal);
  }
  for (uIdx = 0u; uIdx < pstP->stUses.uLen; uIdx++)
  {
    const dao_card_st *pstU = dao_lib_get(pstLib, pstP->stUses.ppcItems[uIdx]);
    if ((NULL != pstU) && (DM_FALSE == dao__search_is_pack_card(pstU)))
    {
      dao__pack_pin_upsert(pstPins, pstU->pcId, pstP->pcId, dTotal);
    }
  }
  return;
}

static void dao__pack_collect_pins(dm_in const dao_lib_st *pstLib, dm_in const char *pcPackId,
                                   dm_out dao__pack_pins_st *pstPins)
{
  const dao_card_st *apstChain[4];
  size_t uChainLen = 0u;
  const dao_card_st *pstCur = NULL;
  size_t uIdx = 0u;

  memset(pstPins, 0, sizeof(*pstPins));
  if ((NULL == pstLib) || (NULL == pcPackId) || ('\0' == pcPackId[0]))
  {
    return;
  }
  pstCur = dao_lib_get(pstLib, pcPackId);
  while ((NULL != pstCur) && (uChainLen < 3u))
  {
    bool_t bDup = DM_FALSE;
    const dao_card_st *pstNext = NULL;
    size_t uJ = 0u;
    for (uJ = 0u; uJ < uChainLen; uJ++)
    {
      if (apstChain[uJ] == pstCur)
      {
        bDup = DM_TRUE;
        break;
      }
    }
    if (DM_TRUE == bDup)
    {
      break;
    }
    apstChain[uChainLen++] = pstCur;
    for (uJ = 0u; uJ < pstCur->stParents.uLen; uJ++)
    {
      const dao_card_st *pstPar = dao_lib_get(pstLib, pstCur->stParents.ppcItems[uJ]);
      if ((NULL != pstPar) && (DM_TRUE == dao__search_is_pack_card(pstPar)))
      {
        pstNext = pstPar;
        break;
      }
    }
    pstCur = pstNext;
  }
  /* apstChain[0] 是最具体层，apstChain[uChainLen-1] 是最上层（L0） */
  for (uIdx = 0u; uIdx < uChainLen; uIdx++)
  {
    size_t uLevelFromRoot = (uChainLen - 1u) - uIdx;
    double dLvlBoost = (uLevelFromRoot >= 2u) ? 0.50 : ((1u == uLevelFromRoot) ? 0.35 : 0.20);
    const dao_card_st *pstP = apstChain[uIdx];
    size_t uU = 0u;

    dao__pack_add_card_pins(pstLib, pstP, dLvlBoost, pstPins);
    for (uU = 0u; uU < pstP->stUses.uLen; uU++)
    {
      const dao_card_st *pstSib = dao_lib_get(pstLib, pstP->stUses.ppcItems[uU]);
      if ((NULL != pstSib) && (DM_TRUE == dao__search_is_pack_card(pstSib)))
      {
        dao__pack_add_card_pins(pstLib, pstSib, dLvlBoost, pstPins);
      }
    }
  }
  return;
}

static const dao__pack_pin_st *dao__pack_pins_find(dm_in const dao__pack_pins_st *pstPins,
                                                   dm_in const char *pcCardId)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstPins->uLen; uIdx++)
  {
    if (0 == strcmp(pstPins->pstItems[uIdx].pcCardId, pcCardId))
    {
      return &pstPins->pstItems[uIdx];
    }
  }
  return NULL;
}

static void dao__collect_anchor_tree(dm_in const dao_lib_st *pstLib, dm_in const char *pcAnchor,
                                     dm_out dao_sv_st *pstOut)
{
  size_t uHead = 0u;

  dao_sv_init(pstOut);
  if ((NULL == pstLib) || (NULL == pcAnchor) || ('\0' == pcAnchor[0]))
  {
    return;
  }
  (void)dao_sv_push(pstOut, pcAnchor);
  while (uHead < pstOut->uLen)
  {
    const char *pcPar = pstOut->ppcItems[uHead++];
    size_t uIdx = 0u;
    for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
    {
      const dao_card_st *pstC = &pstLib->pstCards[uIdx];
      if ((DM_TRUE == dao_sv_contains(&pstC->stParents, pcPar)) &&
          (DM_FALSE == dao_sv_contains(pstOut, pstC->pcId)))
      {
        (void)dao_sv_push(pstOut, pstC->pcId);
      }
    }
  }
  return;
}

static bool_t dao__search_passes_filter(dm_in const dao_card_st *pstC,
                                        dm_in const dao_search_filter_st *pstFilter,
                                        dm_in const dao_sv_st *pstAnchorTree)
{
  if ((DAO_LIFE_RETIRED == pstC->u32Lifecycle) || (DAO_LIFE_CANDIDATE == pstC->u32Lifecycle))
  {
    return DM_FALSE;
  }
  if (NULL == pstFilter)
  {
    return DM_TRUE;
  }
  if ((DAO_LAYER_NONE != pstFilter->eLayer) && (pstC->eLayer != pstFilter->eLayer))
  {
    return DM_FALSE;
  }
  if ((DM_TRUE == pstFilter->bFilterDomain) && (pstC->u8Domain != pstFilter->u8Domain))
  {
    return DM_FALSE;
  }
  if ((DM_TRUE == pstFilter->bFilterMode) && (pstC->eMode != pstFilter->eMode))
  {
    return DM_FALSE;
  }
  if (DM_FALSE == dao__search_role_matches(pstC, pstFilter))
  {
    return DM_FALSE;
  }
  if ((NULL != pstAnchorTree) && (pstAnchorTree->uLen > 0u) &&
      (DM_FALSE == dao_sv_contains(pstAnchorTree, pstC->pcId)))
  {
    return DM_FALSE;
  }
  return DM_TRUE;
}

static bool_t dao__search_push_hit(dm_io dao_search_result_st *pstOut,
                                   dm_in const dao_card_st *pstC, dm_in double dM, dm_in double dSc,
                                   dm_io dao_sv_st *pstMatched)
{
  if (pstOut->uLen == pstOut->uCap)
  {
    size_t uNewCap = (0u != pstOut->uCap) ? (pstOut->uCap * 2u) : 16u;
    dao_search_hit_st *pstNew = (dao_search_hit_st *)dao_mem_realloc(
        pstOut->pstItems, uNewCap * sizeof(dao_search_hit_st), DAO_MEM_TAG_SEARCH);
    if (NULL == pstNew)
    {
      return DM_FALSE;
    }
    pstOut->pstItems = pstNew;
    pstOut->uCap = uNewCap;
  }
  pstOut->pstItems[pstOut->uLen].pstCard = pstC;
  pstOut->pstItems[pstOut->uLen].dMatching = floor((dM * 1000.0) + 0.5) / 1000.0;
  pstOut->pstItems[pstOut->uLen].dScore = floor((dSc * 1000.0) + 0.5) / 1000.0;
  pstOut->pstItems[pstOut->uLen].pcPinnedBy = NULL;
  pstOut->pstItems[pstOut->uLen].stMatched = *pstMatched;
  pstOut->uLen++;
  return DM_TRUE;
}

static bool_t dao__search_card_quality(dm_in const dao_search_filter_st *pstFilter,
                                       dm_in const dao_cfg_search_st *pstScfg,
                                       dm_in const char *pcCardId, dm_out double *pdQual)
{
  bool_t bHideWeak = (NULL != pstScfg) ? pstScfg->bHideWeak : DM_TRUE;

  *pdQual = (NULL != pstScfg) ? pstScfg->dDefaultQuality : 60.0;
  if ((NULL != pstFilter) && (NULL != pstFilter->pstScores))
  {
    const dao_card_score_st *pstCs = dao_scores_find(pstFilter->pstScores, pcCardId);
    if ((NULL != pstCs) && (DM_TRUE == pstCs->bRated))
    {
      if ((DM_TRUE == bHideWeak) && (DAO_GRADE_WEAK == pstCs->eState))
      {
        return DM_FALSE;
      }
      *pdQual = pstCs->dScore;
    }
  }
  return DM_TRUE;
}

dao_err_code_et dao_search_run(dm_in const dao_lib_st *pstLib, dm_in const char *pcQuery,
                               dm_in const dao_search_filter_st *pstFilter,
                               dm_out dao_search_result_st *pstOut)
{
  dao__card_fields_st *pstAll = NULL;
  dao_sv_st stOwn;
  dao_sv_st stSyn;
  dao_sb_st stSynText;
  dao__qtok_st *pstQtoks = NULL;
  dao__qtok_req_st stQreq;
  size_t uQlen = 0u;
  double dTotIdf = 0.0;
  const dao_config_st *pstCfg = (NULL != pstFilter) ? pstFilter->pstCfg : NULL;
  const dao_cfg_search_st *pstScfg = (NULL != pstCfg) ? &pstCfg->stSearch : NULL;
  double dFavBoost = (NULL != pstScfg) ? pstScfg->dFavoriteBoost : 0.2;
  size_t uLimit = 10u;
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  if ((NULL == pstLib) || (0u == pstLib->uLen) || (NULL == pcQuery) || ('\0' == pcQuery[0]))
  {
    return DAO_ERR_OK;
  }
  pstAll = (dao__card_fields_st *)dao_mem_calloc(pstLib->uLen, sizeof(dao__card_fields_st),
                                                 DAO_MEM_TAG_SEARCH);
  if (NULL == pstAll)
  {
    return DAO_ERR_IO;
  }
  for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
  {
    dao__build_fields(&pstLib->pstCards[uIdx], &pstAll[uIdx]);
  }
  dao__tokenize(pcQuery, &stOwn);
  dao_sb_init(&stSynText);
  dao__collect_synonyms(pcQuery, pstCfg, &stSynText);
  dao__tokenize(stSynText.pcData, &stSyn);
  dao_sb_free(&stSynText);

  pstQtoks = (dao__qtok_st *)dao_mem_calloc(
      (stOwn.uLen + stSyn.uLen > 0u) ? (stOwn.uLen + stSyn.uLen) : 1u, sizeof(dao__qtok_st),
      DAO_MEM_TAG_SEARCH);
  if (NULL == pstQtoks)
  {
    dao_sv_free(&stOwn);
    dao_sv_free(&stSyn);
    for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
    {
      dao__free_fields(&pstAll[uIdx]);
    }
    dao_mem_free(pstAll);
    return DAO_ERR_IO;
  }
  stQreq.pstLib = pstLib;
  stQreq.pstAll = pstAll;
  stQreq.pstOwn = &stOwn;
  stQreq.pstSyn = &stSyn;
  stQreq.dSynW = (NULL != pstScfg) ? pstScfg->dWeightSynonym : 0.5;
  uQlen = dao__build_qtoks(&stQreq, pstQtoks);
  for (uIdx = 0u; uIdx < uQlen; uIdx++)
  {
    dTotIdf += pstQtoks[uIdx].dIdf;
  }

  if (dTotIdf > 0.0)
  {
    dao__pack_pins_st stPins;
    dao_sv_st stAnchorTree;
    dao__pack_collect_pins(pstLib, (NULL != pstFilter) ? pstFilter->pcPackId : NULL, &stPins);
    dao__collect_anchor_tree(pstLib, (NULL != pstFilter) ? pstFilter->pcAnchorDao : NULL,
                             &stAnchorTree);
    for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
    {
      const dao_card_st *pstC = &pstLib->pstCards[uIdx];
      const dao__pack_pin_st *pstPin = NULL;
      dao_sv_st stMatched;
      double dM = 0.0;
      double dSc = 0.0;

      if (DM_FALSE == dao__search_passes_filter(pstC, pstFilter, &stAnchorTree))
      {
        continue;
      }
      dao_sv_init(&stMatched);
      dM = dao__score_card_doc(&pstAll[uIdx], pstQtoks, uQlen, pstScfg, &stMatched) / dTotIdf;
      pstPin = dao__pack_pins_find(&stPins, pstC->pcId);
      if ((dM <= 0.0) && (NULL == pstPin))
      {
        dao_sv_free(&stMatched);
        continue;
      }
      if (dM < 0.0)
      {
        dM = 0.0;
      }
      double dQual = 60.0;
      if (DM_FALSE == dao__search_card_quality(pstFilter, pstScfg, pstC->pcId, &dQual))
      {
        dao_sv_free(&stMatched);
        continue;
      }
      dM = (dM > 1.0) ? 1.0 : dM;
      dSc = dM * (dQual / 100.0);
      if (DM_TRUE == dao__is_favorite_card(pstFilter, pstC->pcId))
      {
        dSc *= (1.0 + dFavBoost);
      }
      if (NULL != pstPin)
      {
        dSc += pstPin->dBoost;
      }
      dao_sv_sort(&stMatched);
      if (DM_FALSE == dao__search_push_hit(pstOut, pstC, dM, dSc, &stMatched))
      {
        dao_sv_free(&stMatched);
        break;
      }
      if (NULL != pstPin)
      {
        pstOut->pstItems[pstOut->uLen - 1u].pcPinnedBy =
            dao_strdup_tag(pstPin->pcPackId, DAO_MEM_TAG_SEARCH);
      }
    }
    dao_sv_free(&stAnchorTree);
    dao__pack_pins_free(&stPins);
    if (pstOut->uLen > 1u)
    {
      qsort(pstOut->pstItems, pstOut->uLen, sizeof(dao_search_hit_st), dao__cmp_hit);
    }
    if ((NULL != pstFilter) && (pstFilter->uLimit > 0u))
    {
      uLimit = pstFilter->uLimit;
    }
    else if ((NULL != pstScfg) && (pstScfg->uLimit > 0u))
    {
      uLimit = pstScfg->uLimit;
    }
    for (uIdx = uLimit; uIdx < pstOut->uLen; uIdx++)
    {
      dao_mem_free(pstOut->pstItems[uIdx].pcPinnedBy);
      dao_sv_free(&pstOut->pstItems[uIdx].stMatched);
    }
    if (pstOut->uLen > uLimit)
    {
      pstOut->uLen = uLimit;
    }
  }

  for (uIdx = 0u; uIdx < uQlen; uIdx++)
  {
    dao_mem_free(pstQtoks[uIdx].pcTok);
  }
  dao_mem_free(pstQtoks);
  dao_sv_free(&stOwn);
  dao_sv_free(&stSyn);
  for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
  {
    dao__free_fields(&pstAll[uIdx]);
  }
  dao_mem_free(pstAll);
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 岗位任务表挑卡（dao pick）
 * ========================================================================== */

void dao_pick_result_free(dm_io dao_pick_result_st *pstRes)
{
  size_t uIdx = 0u;

  if (NULL == pstRes)
  {
    return;
  }
  dao_kv_free(&pstRes->stEnvVars);
  for (uIdx = 0u; uIdx < pstRes->uRowsLen; uIdx++)
  {
    dao_mem_free(pstRes->pstRows[uIdx].pcStage);
    dao_mem_free(pstRes->pstRows[uIdx].pcSubtask);
    dao_mem_free(pstRes->pstRows[uIdx].pcDeliverable);
    dao_mem_free(pstRes->pstRows[uIdx].pcAcceptance);
    dao_sv_free(&pstRes->pstRows[uIdx].stCardIds);
  }
  dao_mem_free(pstRes->pstRows);
  dao_mem_free(pstRes->ppstRecs);
  memset(pstRes, 0, sizeof(*pstRes));
  return;
}

static bool_t dao__is_team_post_card(dm_in const dao_card_st *pstC)
{
  size_t uLen = 0u;

  if (DAO_LAYER_SHI != pstC->eLayer)
  {
    return DM_FALSE;
  }
  uLen = strlen(pstC->pcId);
  if (((uLen >= 5u) && (0 == strcmp(pstC->pcId + uLen - 5u, "-team"))) ||
      (NULL != strstr(pstC->pcId, "-common")))
  {
    return DM_FALSE;
  }
  return ((0 == strncmp(pstC->pcId, "shi-team-", 9u)) || (NULL != strstr(pstC->pcId, "-team-")))
             ? DM_TRUE
             : DM_FALSE;
}

static const dao_card_st *dao__find_post_card(dm_in const dao_lib_st *pstLib,
                                              dm_in const char *pcPost)
{
  const dao_card_st *pstBest = NULL;
  int iBest = 0;
  size_t uIdx = 0u;

  if ((NULL == pcPost) || ('\0' == pcPost[0]))
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstC = &pstLib->pstCards[uIdx];
    int iSc = 0;
    if ((DM_FALSE == dao__is_team_post_card(pstC)) || (DAO_LIFE_RETIRED == pstC->u32Lifecycle))
    {
      continue;
    }
    if (0 == dao_strcasecmp(pstC->pcId, pcPost))
    {
      iSc = 100;
    }
    else if ((NULL != pstC->pcTitle) && (DM_TRUE == dao__contains_ci(pstC->pcTitle, pcPost)))
    {
      iSc = 80;
    }
    else if (DM_TRUE == dao__contains_ci(pstC->pcId, pcPost))
    {
      iSc = 70;
    }
    else if ((NULL != pstC->pcUseWhen) && (DM_TRUE == dao__contains_ci(pstC->pcUseWhen, pcPost)))
    {
      iSc = 60;
    }
    if (iSc > iBest)
    {
      iBest = iSc;
      pstBest = pstC;
    }
  }
  return pstBest;
}

static void dao__add_rec(dm_io dao_pick_result_st *pstOut, dm_in const dao_card_st *pstC)
{
  size_t uIdx = 0u;

  if (NULL == pstC)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstOut->uRecLen; uIdx++)
  {
    if (0 == strcmp(pstOut->ppstRecs[uIdx]->pcId, pstC->pcId))
    {
      return;
    }
  }
  if (pstOut->uRecLen == pstOut->uRecCap)
  {
    size_t uNewCap = (0u != pstOut->uRecCap) ? (pstOut->uRecCap * 2u) : 8u;
    const dao_card_st **ppstNew = (const dao_card_st **)dao_mem_realloc(
        pstOut->ppstRecs, uNewCap * sizeof(const dao_card_st *), DAO_MEM_TAG_SEARCH);
    if (NULL == ppstNew)
    {
      return;
    }
    pstOut->ppstRecs = ppstNew;
    pstOut->uRecCap = uNewCap;
  }
  pstOut->ppstRecs[pstOut->uRecLen++] = pstC;
  return;
}

dao_err_code_et dao_pick_run(dm_in const dao_lib_st *pstLib, dm_in const dao_pick_req_st *pstReq,
                             dm_out dao_pick_result_st *pstOut, dm_out dao_error_st *pstErr)
{
  dao_vars_opts_st stVopts;
  dao_error_st stVerr;
  size_t uMax = 5u;

  memset(pstOut, 0, sizeof(*pstOut));
  dao_kv_init(&pstOut->stEnvVars);
  memset(&stVopts, 0, sizeof(stVopts));
  stVopts.pcRepoRoot = (NULL != pstReq->pcRepoRoot) ? pstReq->pcRepoRoot : pstLib->pcRoot;
  stVopts.pcMachine = pstReq->pcMachine;
  dao_err_clear(&stVerr);
  if (DAO_ERR_OK != dao_vars_load(&stVopts, &pstOut->stEnvVars, &stVerr))
  {
    dao_kv_free(&pstOut->stEnvVars);
    dao_kv_init(&pstOut->stEnvVars);
  }
  pstOut->pstPostCard = dao__find_post_card(pstLib, pstReq->pcPost);
  if (NULL == pstOut->pstPostCard)
  {
    dao_pick_result_free(pstOut);
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "no post task-table card matched --post '%s'",
                       (NULL != pstReq->pcPost) ? pstReq->pcPost : "");
  }
  uMax = (pstReq->uLimit > 0u) ? pstReq->uLimit : 5u;
  if ((NULL != pstReq->pcGoal) && ('\0' != pstReq->pcGoal[0]))
  {
    dao_search_filter_st stSf;
    dao_search_result_st stSr;
    size_t uIdx = 0u;
    memset(&stSf, 0, sizeof(stSf));
    stSf.eLayer = DAO_LAYER_NONE;
    stSf.pcPost = pstReq->pcPost;
    stSf.uLimit = uMax;
    stSf.pstCfg = pstReq->pstCfg;
    if (DAO_ERR_OK == dao_search_run(pstLib, pstReq->pcGoal, &stSf, &stSr))
    {
      for (uIdx = 0u; (uIdx < stSr.uLen) && (pstOut->uRecLen < uMax); uIdx++)
      {
        if (stSr.pstItems[uIdx].pstCard != pstOut->pstPostCard)
        {
          dao__add_rec(pstOut, stSr.pstItems[uIdx].pstCard);
        }
      }
      dao_search_result_free(&stSr);
    }
  }
  return DAO_ERR_OK;
}
