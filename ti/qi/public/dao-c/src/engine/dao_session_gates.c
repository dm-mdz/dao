/**
 ******************************************************************************
 * @file    dao_session_gates.c
 * @author  dao
 * @version 0.2.0
 * @brief   会话核心门禁：停工卡(stop_work)拦截、无卡执行第一/二/四关与跳层
 *          历史用卡检查、回填清单/互斥/X11/methods/四问/附带用量校验。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <ctype.h>  /* isspace */
#include <math.h>   /* isfinite */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* qsort */
#include <string.h> /* memcmp / memset / strcmp / strlen / strstr */

#define DAO__GATE_ANC_MAX 32u
#define DAO__GATE_POOL_FULL_MAX 10u
#define DAO__GATE_RESEARCH_MAX_BYTES ((size_t)16u * 1024u * 1024u)
#define DAO__GATE_FLOW_SLUG_MAX 64u

/* ==========================================================================
 * 1. P1-7 stop_work 停工卡及其祖先停工拦截
 * ========================================================================== */

static void dao__gate_collect_stopped(dm_in const dao_call_ctx_st *pstC,
                                      dm_out dao_sv_st *pstStopped)
{
  size_t uIdx = 0u;

  dao_sv_init(pstStopped);
  if ((NULL == pstC) || (NULL == pstC->pstState))
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uDraftsLen; uIdx++)
  {
    const dao_draft_st *pstD = &pstC->pstState->pstDrafts[uIdx];
    dao_draft_status_st stSt;
    size_t uK = 0u;

    dao_evolve_draft_status(pstC, pstD, &stSt);
    if ((DAO_DST_AWAIT_USER != stSt.eKind) || (DM_FALSE == stSt.bStop))
    {
      continue;
    }
    if ((NULL != pstD->pcCard) && ('\0' != pstD->pcCard[0]) &&
        (DM_FALSE == dao_sv_contains(pstStopped, pstD->pcCard)))
    {
      (void)dao_sv_push(pstStopped, pstD->pcCard);
    }
    for (uK = 0u; uK < pstD->stCards.uLen; uK++)
    {
      if (DM_FALSE == dao_sv_contains(pstStopped, pstD->stCards.ppcItems[uK]))
      {
        (void)dao_sv_push(pstStopped, pstD->stCards.ppcItems[uK]);
      }
    }
  }
  return;
}

static const char *dao__gate_find_stopped_anc(dm_in const dao_lib_st *pstLib,
                                              dm_in const dao_card_st *pstCard,
                                              dm_in const dao_sv_st *pstStopped)
{
  const dao_card_st *apstQueue[DAO__GATE_ANC_MAX];
  size_t uHead = 0u;
  size_t uTail = 0u;

  if ((NULL == pstCard) || (NULL == pstStopped) || (0u == pstStopped->uLen))
  {
    return NULL;
  }
  if (DM_TRUE == dao_sv_contains(pstStopped, pstCard->pcId))
  {
    return pstCard->pcId;
  }
  apstQueue[uTail++] = pstCard;
  while (uHead < uTail)
  {
    const dao_card_st *pstCur = apstQueue[uHead++];
    size_t uP = 0u;
    for (uP = 0u; uP < pstCur->stParents.uLen; uP++)
    {
      const char *pcUp = pstCur->stParents.ppcItems[uP];
      const dao_card_st *pstUp = NULL;
      if (DM_TRUE == dao_sv_contains(pstStopped, pcUp))
      {
        return pcUp;
      }
      pstUp = dao_lib_get(pstLib, pcUp);
      if ((NULL != pstUp) && (uTail < DAO__GATE_ANC_MAX))
      {
        apstQueue[uTail++] = pstUp;
      }
    }
  }
  return NULL;
}

dao_err_code_et dao_gate_check_stop_work(dm_in const dao_call_ctx_st *pstC,
                                         dm_in const dao_card_st *pstCard,
                                         dm_out dao_error_st *pstErr)
{
  dao_sv_st stStopped;
  const char *pcHit = NULL;

  dao__gate_collect_stopped(pstC, &stStopped);
  pcHit = dao__gate_find_stopped_anc(pstC->pstLib, pstCard, &stStopped);
  if (NULL != pcHit)
  {
    if (0 == strcmp(pcHit, pstCard->pcId))
    {
      (void)dao_err_set(pstErr, DAO_ERR_GATE,
                        "card %s is stopped (awaiting user approval on stop-work draft)",
                        pstCard->pcId);
    }
    else
    {
      (void)dao_err_set(pstErr, DAO_ERR_GATE,
                        "card %s cannot be selected because ancestor card %s is stopped",
                        pstCard->pcId, pcHit);
    }
    dao_sv_free(&stStopped);
    return DAO_ERR_GATE;
  }
  dao_sv_free(&stStopped);
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 2. P0-3 无卡执行第一/二/四关与跳层历史用卡检查
 * ========================================================================== */

static void dao__gate_layer_pool(dm_in const dao_call_ctx_st *pstC, dm_in const dao_task_st *pstT,
                                 dm_in dao_layer_et eLayer, dm_out dao_sv_st *pstPoolIds)
{
  dao_sv_st stStopped;
  dao_sv_st stPrev;
  dao_layer_et ePrevLayer = DAO_LAYER_NONE;
  bool_t bHasPrev = DM_FALSE;
  size_t uIdx = 0u;

  dao_sv_init(pstPoolIds);
  dao__gate_collect_stopped(pstC, &stStopped);
  dao_sv_init(&stPrev);
  if (DAO_FLOW_TOP_DOWN == pstT->eFlow)
  {
    bHasPrev = dao_sess_prev_selected_parents(pstT, eLayer, &stPrev, &ePrevLayer);
  }
  for (uIdx = 0u; uIdx < pstC->pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstCard = &pstC->pstLib->pstCards[uIdx];
    if ((pstCard->eLayer != eLayer) || (DM_FALSE == dao_card_selectable(pstCard)) ||
        (DM_FALSE == dao_sess_domain_ok(pstT, pstCard)) ||
        (NULL != dao__gate_find_stopped_anc(pstC->pstLib, pstCard, &stStopped)))
    {
      continue;
    }
    if ((DM_TRUE == bHasPrev) &&
        (DM_FALSE == dao_sess_card_under_parents(pstC->pstLib, pstCard, &stPrev, ePrevLayer)))
    {
      continue;
    }
    (void)dao_sv_push(pstPoolIds, pstCard->pcId);
  }
  dao_sv_sort(pstPoolIds);
  dao_sv_free(&stPrev);
  dao_sv_free(&stStopped);
  return;
}

typedef struct dao__rank_req
{
  const dao_task_st *pstT;
  dao_layer_et eLayer;
  const char *pcQuery;
  const dao_sv_st *pstPoolIds;
  size_t uTopN;
} dao__rank_req_st;

typedef struct dao__rank_acc
{
  dao_sv_st *pstTopIds;
  double *pdBestMatch;
  dao_sb_st *pstBestCard;
} dao__rank_acc_st;

static void dao__gate_rank_query(dm_io dao_call_ctx_st *pstC, dm_in const dao__rank_req_st *pstReq,
                                 dm_io dao__rank_acc_st *pstAcc)
{
  dao_search_filter_st stF;
  dao_search_result_st stRes;
  dao_sb_st stPost;
  size_t uIdx = 0u;

  if ((NULL == pstReq->pcQuery) || ('\0' == pstReq->pcQuery[0]) || (0u == pstReq->pstPoolIds->uLen))
  {
    return;
  }
  dao_sb_init(&stPost);
  (void)dao_actor_post(pstC->pstActor->pcName, &stPost);
  memset(&stF, 0, sizeof(stF));
  stF.eLayer = pstReq->eLayer;
  stF.bFilterDomain = DM_TRUE;
  stF.u8Domain =
      ((NULL != pstReq->pstT->pcDomain) && (0 == strcmp(pstReq->pstT->pcDomain, "\xe4\xbd\x93")))
          ? DAO_DOMAIN_TI
          : DAO_DOMAIN_YONG;
  stF.pcPost = (stPost.uLen > 0u) ? stPost.pcData : pstC->pstActor->pcName;
  stF.pcSubtask = pstReq->pstT->pcSubtask;
  stF.uLimit = (pstC->pstLib->uLen > 0u) ? pstC->pstLib->uLen : 10u;
  stF.pstCfg = pstC->pstCfg;
  stF.pstScores = dao_cctx_scores(pstC);
  if (DAO_ERR_OK != dao_search_run(pstC->pstLib, pstReq->pcQuery, &stF, &stRes))
  {
    dao_sb_free(&stPost);
    return;
  }
  for (uIdx = 0u; uIdx < stRes.uLen; uIdx++)
  {
    const dao_search_hit_st *pstH = &stRes.pstItems[uIdx];
    if ((NULL == pstH->pstCard) ||
        (DM_FALSE == dao_sv_contains(pstReq->pstPoolIds, pstH->pstCard->pcId)))
    {
      continue;
    }
    if ((NULL != pstAcc->pdBestMatch) && (pstH->dMatching > *pstAcc->pdBestMatch))
    {
      *pstAcc->pdBestMatch = pstH->dMatching;
      if (NULL != pstAcc->pstBestCard)
      {
        dao_sb_clear(pstAcc->pstBestCard);
        (void)dao_sb_append(pstAcc->pstBestCard, pstH->pstCard->pcId);
      }
    }
    if ((NULL != pstAcc->pstTopIds) && (pstH->dMatching > 0.0) &&
        (pstAcc->pstTopIds->uLen < pstReq->uTopN) &&
        (DM_FALSE == dao_sv_contains(pstAcc->pstTopIds, pstH->pstCard->pcId)))
    {
      (void)dao_sv_push(pstAcc->pstTopIds, pstH->pstCard->pcId);
    }
  }
  dao_search_result_free(&stRes);
  dao_sb_free(&stPost);
  return;
}

static bool_t dao__gate_has_upper_selected(dm_in const dao_task_st *pstT, dm_in dao_layer_et eLayer)
{
  size_t uIdx = 0u;

  if (DAO_FLOW_BOTTOM_UP == pstT->eFlow)
  {
    for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
    {
      const dao_step_st *pstS = &pstT->pstSteps[uIdx];
      if ((DAO_STEP_SELECTED == pstS->eHow) && (NULL == pstS->pcAutoBy) &&
          ((DAO_LAYER_FA == pstS->eLayer) || (DAO_LAYER_SHU == pstS->eLayer)) &&
          ((int)pstS->eLayer < (int)eLayer))
      {
        return DM_TRUE;
      }
    }
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    const dao_step_st *pstS = &pstT->pstSteps[uIdx];
    if ((DAO_STEP_SELECTED == pstS->eHow) && ((int)pstS->eLayer == ((int)eLayer - 1)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__gate_str_blank(dm_in const char *pcStr)
{
  const char *pcP = pcStr;

  if (NULL == pcP)
  {
    return DM_TRUE;
  }
  while ('\0' != *pcP)
  {
    if (0 == isspace((unsigned char)*pcP))
    {
      return DM_FALSE;
    }
    pcP++;
  }
  return DM_TRUE;
}

dao_err_code_et dao_gate_check_nocard_gate1(dm_io dao_call_ctx_st *pstC,
                                            dm_in const dao_task_st *pstT,
                                            dm_in dao_layer_et eLayer,
                                            dm_in const dao_kvlist_st *pstRej,
                                            dm_out dao_error_st *pstErr)
{
  dao_sv_st stPool;
  dao_sv_st stTop;
  size_t uTopN =
      (pstC->pstCfg->stSession.uNocardTopN > 0u) ? pstC->pstCfg->stSession.uNocardTopN : 3u;
  const char *pcQuery = NULL;
  size_t uIdx = 0u;

  if (DM_FALSE == dao__gate_has_upper_selected(pstT, eLayer))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "gate 1: nocard at %s requires selected card on upper layer",
                       dao_layer_zh(eLayer));
  }
  if (DM_FALSE == dao_sv_contains(&pstT->stSearchedLayers, dao_layer_zh(eLayer)))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "gate 1: must dao_search layer %s with task first",
                       dao_layer_zh(eLayer));
  }
  dao__gate_layer_pool(pstC, pstT, eLayer, &stPool);
  if (0u == stPool.uLen)
  {
    dao_sv_free(&stPool);
    return DAO_ERR_OK;
  }
  dao_sv_init(&stTop);
  pcQuery = dao_kv_get(&pstT->stSearchedQueries, dao_layer_zh(eLayer));
  if (NULL == pcQuery)
  {
    pcQuery = dao_kv_get(&pstT->stSearchedQueries, "*");
  }
  {
    dao__rank_req_st stRq;
    dao__rank_acc_st stAcc;
    memset(&stRq, 0, sizeof(stRq));
    memset(&stAcc, 0, sizeof(stAcc));
    stRq.pstT = pstT;
    stRq.eLayer = eLayer;
    stRq.pstPoolIds = &stPool;
    stRq.uTopN = uTopN;
    stAcc.pstTopIds = &stTop;
    stRq.pcQuery = pcQuery;
    dao__gate_rank_query(pstC, &stRq, &stAcc);
    if (stTop.uLen < uTopN)
    {
      stRq.pcQuery = pstT->pcGoal;
      dao__gate_rank_query(pstC, &stRq, &stAcc);
    }
    if (stTop.uLen < uTopN)
    {
      stRq.pcQuery = pstT->pcSubtask;
      dao__gate_rank_query(pstC, &stRq, &stAcc);
    }
  }
  if ((stTop.uLen < uTopN) && (stPool.uLen <= DAO__GATE_POOL_FULL_MAX))
  {
    for (uIdx = 0u; (uIdx < stPool.uLen) && (stTop.uLen < uTopN); uIdx++)
    {
      if (DM_FALSE == dao_sv_contains(&stTop, stPool.ppcItems[uIdx]))
      {
        (void)dao_sv_push(&stTop, stPool.ppcItems[uIdx]);
      }
    }
  }
  for (uIdx = 0u; uIdx < stTop.uLen; uIdx++)
  {
    const char *pcCid = stTop.ppcItems[uIdx];
    const char *pcWhy = NULL;
    if (DM_FALSE == dao_sv_contains(&pstT->stViewedCards, pcCid))
    {
      dao_err_code_et eErr = dao_err_set(
          pstErr, DAO_ERR_GATE, "gate 1: must dao_view top card %s with task before nocard", pcCid);
      dao_sv_free(&stTop);
      dao_sv_free(&stPool);
      return eErr;
    }
    pcWhy = dao_kv_get(pstRej, pcCid);
    if (DM_TRUE == dao__gate_str_blank(pcWhy))
    {
      dao_err_code_et eErr = dao_err_set(
          pstErr, DAO_ERR_GATE, "gate 1: rejected map missing reason for top card %s", pcCid);
      dao_sv_free(&stTop);
      dao_sv_free(&stPool);
      return eErr;
    }
  }
  dao_sv_free(&stTop);
  dao_sv_free(&stPool);
  return DAO_ERR_OK;
}

static bool_t dao__gate_prev_used_layer(dm_in const dao_state_st *pstState,
                                        dm_in const dao_task_st *pstT, dm_in dao_layer_et eLayer)
{
  const dao_task_st *pstLast = dao_sess_last_chain(pstState, pstT->pcSubtask, pstT->pcPost);
  size_t uIdx = 0u;

  if (NULL == pstLast)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstLast->uStepsLen; uIdx++)
  {
    if ((pstLast->pstSteps[uIdx].eLayer == eLayer) &&
        (DAO_STEP_SELECTED == pstLast->pstSteps[uIdx].eHow))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

void dao_gate_eval_layer_approval(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstT,
                                  dm_in dao_layer_et eLayer, dm_in bool_t bIsNocard,
                                  dm_out dao_layer_gate_res_st *pstOut)
{
  dao_sv_st stPool;
  double dThr = 0.6;

  memset(pstOut, 0, sizeof(*pstOut));
  dao_sb_init(&pstOut->stTopCard);
  if ((NULL == pstC) || (NULL == pstT))
  {
    return;
  }
  if (pstC->pstCfg->stSession.dNocardApproveMatch > 0.0)
  {
    dThr = pstC->pstCfg->stSession.dNocardApproveMatch;
  }
  dao__gate_layer_pool(pstC, pstT, eLayer, &stPool);
  {
    dao__rank_req_st stRq;
    dao__rank_acc_st stAcc;
    memset(&stRq, 0, sizeof(stRq));
    memset(&stAcc, 0, sizeof(stAcc));
    stRq.pstT = pstT;
    stRq.eLayer = eLayer;
    stRq.pstPoolIds = &stPool;
    stAcc.pdBestMatch = &pstOut->dTopMatch;
    stAcc.pstBestCard = &pstOut->stTopCard;
    if (DM_TRUE == bIsNocard)
    {
      const char *pcQ = dao_kv_get(&pstT->stSearchedQueries, dao_layer_zh(eLayer));
      if (NULL == pcQ)
      {
        pcQ = dao_kv_get(&pstT->stSearchedQueries, "*");
      }
      stRq.pcQuery = pcQ;
      dao__gate_rank_query(pstC, &stRq, &stAcc);
    }
    stRq.pcQuery = pstT->pcGoal;
    dao__gate_rank_query(pstC, &stRq, &stAcc);
    stRq.pcQuery = pstT->pcSubtask;
    dao__gate_rank_query(pstC, &stRq, &stAcc);
  }
  dao_sv_free(&stPool);

  pstOut->bHighMatch = (pstOut->dTopMatch >= dThr) ? DM_TRUE : DM_FALSE;
  pstOut->bPrevUsed = dao__gate_prev_used_layer(pstC->pstState, pstT, eLayer);
  if (DM_TRUE == bIsNocard)
  {
    size_t uMis = dao_session_misuse_count(pstC, pstT->pcPost);
    if (uMis >= pstC->pstCfg->stSession.uNocardRevokeAfter)
    {
      pstOut->bMisuseLimit = DM_TRUE;
    }
  }
  return;
}

void dao_layer_gate_res_free(dm_io dao_layer_gate_res_st *pstRes)
{
  if (NULL == pstRes)
  {
    return;
  }
  dao_sb_free(&pstRes->stTopCard);
  memset(pstRes, 0, sizeof(*pstRes));
  return;
}

/* ==========================================================================
 * 3. P1-8 dao_backfill 完整门禁（全跳过拦截 / 清单未勾允许+互斥+X11 /
 *    无卡 methods / effect<=3 四问与 step / 附带 usage 累加）
 * ========================================================================== */

static bool_t dao__gate_parse_pos_key(dm_in const char *pcKey, dm_out size_t *puOut)
{
  const char *pcP = pcKey;
  size_t uVal = 0u;

  if ((NULL == pcP) || ('\0' == *pcP))
  {
    return DM_FALSE;
  }
  while ('\0' != *pcP)
  {
    if ((*pcP < '0') || (*pcP > '9') || (uVal > 1000000u))
    {
      return DM_FALSE;
    }
    uVal = uVal * 10u + (size_t)(*pcP - '0');
    pcP++;
  }
  if (0u == uVal)
  {
    return DM_FALSE;
  }
  *puOut = uVal;
  return DM_TRUE;
}

static bool_t dao__gate_parse_uint_span(dm_in const char *pcStart, dm_in const char *pcEnd,
                                        dm_out size_t *puOut)
{
  size_t uVal = 0u;
  const char *pcP = pcStart;

  while ((pcP < pcEnd) && ((' ' == *pcP) || ('\t' == *pcP)))
  {
    pcP++;
  }
  while ((pcEnd > pcP) && ((' ' == pcEnd[-1]) || ('\t' == pcEnd[-1])))
  {
    pcEnd--;
  }
  if (pcP >= pcEnd)
  {
    return DM_FALSE;
  }
  while (pcP < pcEnd)
  {
    if ((*pcP < '0') || (*pcP > '9'))
    {
      return DM_FALSE;
    }
    uVal = (uVal * 10u) + (size_t)(*pcP - '0');
    if (uVal > 1000u)
    {
      return DM_FALSE;
    }
    pcP++;
  }
  if (0u == uVal)
  {
    return DM_FALSE;
  }
  *puOut = uVal;
  return DM_TRUE;
}

dao_err_code_et dao_gate_parse_marks_bits(dm_in const dao_json_st *pstVal,
                                          dm_in const char *pcField, dm_in const char *pcCardId,
                                          dm_in size_t uMaxItems, dm_out bool_t abBits[64],
                                          dm_out dao_error_st *pstErr)
{
  const char *pcFld = (NULL != pcField) ? pcField : "checklist/not_applicable";
  const char *pcCid = (NULL != pcCardId) ? pcCardId : "";
  size_t uIdx = 0u;

  memset(abBits, 0, 64u * sizeof(bool_t));
  if (NULL == pstVal)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "%s entry for card %s must be array, object or range",
                       pcFld, pcCid);
  }
  if (DAO_JSON_ARR == pstVal->eType)
  {
    for (uIdx = 0u; uIdx < pstVal->u.stArr.uLen; uIdx++)
    {
      const dao_json_st *pstN = pstVal->u.stArr.ppstItems[uIdx];
      if ((NULL == pstN) || (DAO_JSON_INT != pstN->eType) || (pstN->u.i64Val < 1) ||
          ((size_t)pstN->u.i64Val > uMaxItems))
      {
        return dao_err_set(pstErr, DAO_ERR_GATE,
                           "%s item out of range 1..%zu for card %s", pcFld, uMaxItems, pcCid);
      }
      if ((size_t)pstN->u.i64Val <= 64u)
      {
        abBits[(size_t)pstN->u.i64Val - 1u] = DM_TRUE;
      }
    }
    return DAO_ERR_OK;
  }
  if (DAO_JSON_OBJ == pstVal->eType)
  {
    for (uIdx = 0u; uIdx < pstVal->u.stObj.uLen; uIdx++)
    {
      const char *pcKey = pstVal->u.stObj.pstItems[uIdx].pcKey;
      const dao_json_st *pstV = pstVal->u.stObj.pstItems[uIdx].pstVal;
      size_t uOne = 0u;
      if ((DM_FALSE == dao__gate_parse_pos_key(pcKey, &uOne)) || (uOne > uMaxItems))
      {
        return dao_err_set(pstErr, DAO_ERR_GATE,
                           "invalid %s key '%s' for card %s (valid 1..%zu)", pcFld, pcKey, pcCid,
                           uMaxItems);
      }
      if ((NULL != pstV) && (DAO_JSON_BOOL == pstV->eType) && (DM_TRUE == pstV->u.bVal) &&
          (uOne <= 64u))
      {
        abBits[uOne - 1u] = DM_TRUE;
      }
    }
    return DAO_ERR_OK;
  }
  if (DAO_JSON_STR == pstVal->eType)
  {
    const char *pcCur = (NULL != pstVal->u.pcStr) ? pstVal->u.pcStr : "";
    bool_t bSawAny = DM_FALSE;
    while ('\0' != *pcCur)
    {
      const char *pcComma = strchr(pcCur, ',');
      const char *pcTokEnd = (NULL != pcComma) ? pcComma : (pcCur + strlen(pcCur));
      const char *pcDash = NULL;
      const char *pcScan = NULL;
      size_t uLo = 0u;
      size_t uHi = 0u;
      size_t uK = 0u;

      for (pcScan = pcCur; pcScan < pcTokEnd; pcScan++)
      {
        if ('-' == *pcScan)
        {
          if (NULL != pcDash)
          {
            return dao_err_set(pstErr, DAO_ERR_GATE,
                               "invalid %s range '%s' for card %s (valid 1..%zu)", pcFld,
                               pstVal->u.pcStr, pcCid, uMaxItems);
          }
          pcDash = pcScan;
        }
      }
      if (NULL != pcDash)
      {
        if ((DM_FALSE == dao__gate_parse_uint_span(pcCur, pcDash, &uLo)) ||
            (DM_FALSE == dao__gate_parse_uint_span(pcDash + 1, pcTokEnd, &uHi)) || (uLo > uHi) ||
            (uHi > uMaxItems))
        {
          return dao_err_set(pstErr, DAO_ERR_GATE,
                             "invalid %s range '%s' for card %s (valid 1..%zu)", pcFld,
                             pstVal->u.pcStr, pcCid, uMaxItems);
        }
      }
      else
      {
        if ((DM_FALSE == dao__gate_parse_uint_span(pcCur, pcTokEnd, &uLo)) || (uLo > uMaxItems))
        {
          return dao_err_set(pstErr, DAO_ERR_GATE,
                             "invalid %s range '%s' for card %s (valid 1..%zu)", pcFld,
                             pstVal->u.pcStr, pcCid, uMaxItems);
        }
        uHi = uLo;
      }
      for (uK = uLo; uK <= uHi; uK++)
      {
        if (uK <= 64u)
        {
          abBits[uK - 1u] = DM_TRUE;
        }
      }
      bSawAny = DM_TRUE;
      if (NULL == pcComma)
      {
        break;
      }
      pcCur = pcComma + 1;
      if ('\0' == *pcCur)
      {
        return dao_err_set(pstErr, DAO_ERR_GATE,
                           "invalid %s range '%s' for card %s (valid 1..%zu)", pcFld,
                           pstVal->u.pcStr, pcCid, uMaxItems);
      }
    }
    if (DM_FALSE == bSawAny)
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "empty %s range string for card %s (valid 1..%zu)",
                         pcFld, pcCid, uMaxItems);
    }
    return DAO_ERR_OK;
  }
  return dao_err_set(pstErr, DAO_ERR_GATE,
                     "%s entry for card %s must be array, object or range string (valid 1..%zu)",
                     pcFld, pcCid, uMaxItems);
}

dao_json_st *dao_gate_normalize_marks_obj(dm_in const dao_json_st *pstMarksObj,
                                          dm_in const dao_lib_st *pstLib)
{
  dao_json_st *pstOut = NULL;
  size_t uIdx = 0u;

  if ((NULL == pstMarksObj) || (DAO_JSON_OBJ != pstMarksObj->eType))
  {
    return dao_st_jclone_opt(pstMarksObj);
  }
  pstOut = dao_json_new_obj();
  for (uIdx = 0u; uIdx < pstMarksObj->u.stObj.uLen; uIdx++)
  {
    const char *pcKey = pstMarksObj->u.stObj.pstItems[uIdx].pcKey;
    const dao_json_st *pstVal = pstMarksObj->u.stObj.pstItems[uIdx].pstVal;
    const dao_card_st *pstCard = (NULL != pstLib) ? dao_lib_get(pstLib, pcKey) : NULL;
    size_t uMax = (NULL != pstCard) ? dao_sess_card_real_items(pstCard) : 0u;
    bool_t abBits[64];
    dao_error_st stIgn;

    if (0u == uMax)
    {
      uMax = 64u;
    }
    dao_err_clear(&stIgn);
    if (DAO_ERR_OK == dao_gate_parse_marks_bits(pstVal, "checklist", pcKey, uMax, abBits, &stIgn))
    {
      dao_json_st *pstArr = dao_json_new_arr();
      size_t uK = 0u;
      for (uK = 0u; (uK < uMax) && (uK < 64u); uK++)
      {
        if (DM_TRUE == abBits[uK])
        {
          (void)dao_json_arr_push(pstArr, dao_json_new_int((int64)(uK + 1u)));
        }
      }
      (void)dao_json_obj_set(pstOut, pcKey, pstArr);
    }
    else
    {
      (void)dao_json_obj_set(pstOut, pcKey, dao_st_jclone_opt(pstVal));
    }
  }
  return pstOut;
}

static void dao__gate_build_checklist_hint(dm_in const dao_call_ctx_st *pstC,
                                           dm_in const dao_task_st *pstT,
                                           dm_io dao_sb_st *pstHint)
{
  size_t uIdx = 0u;
  bool_t bFirst = DM_TRUE;

  dao_sb_init(pstHint);
  (void)dao_sb_append(pstHint, "checklist='{");
  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    const dao_step_st *pstS = &pstT->pstSteps[uIdx];
    const dao_card_st *pstCard = NULL;
    size_t uReal = 0u;
    if ((DAO_STEP_SELECTED != pstS->eHow) || (NULL != pstS->pcAutoBy) || (NULL == pstS->pcCard))
    {
      continue;
    }
    pstCard = dao_lib_get(pstC->pstLib, pstS->pcCard);
    uReal = (DM_TRUE == pstS->bHasItems) ? pstS->uItems : dao_sess_card_real_items(pstCard);
    if (0u == uReal)
    {
      continue;
    }
    if (DM_FALSE == bFirst)
    {
      (void)dao_sb_append(pstHint, ",");
    }
    (void)dao_sb_appendf(pstHint, "\"%s\":\"1-%zu\"", pstS->pcCard, uReal);
    bFirst = DM_FALSE;
  }
  (void)dao_sb_append(pstHint, "}' (or explicit arrays like [1,2,...])");
  return;
}

static dao_err_code_et dao__gate_check_checklist(dm_in const dao_call_ctx_st *pstC,
                                                 dm_in const dao_task_st *pstT,
                                                 dm_in const dao_json_st *pstArgs,
                                                 dm_out dao_error_st *pstErr)
{
  const dao_json_st *pstChk = dao_json_obj_get(pstArgs, "checklist");
  const dao_json_st *pstNa = dao_json_obj_get(pstArgs, "not_applicable");
  size_t uIdx = 0u;

  if (NULL == pstChk)
  {
    pstChk = dao_json_obj_get(pstArgs, "marks");
  }
  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    const dao_step_st *pstS = &pstT->pstSteps[uIdx];
    const dao_card_st *pstCard = NULL;
    size_t uReal = 0u;
    const dao_json_st *pstCardChk = NULL;
    const dao_json_st *pstCardNa = NULL;
    bool_t abTick[64];
    bool_t abNa[64];
    size_t uK = 0u;
    dao_err_code_et eRc = DAO_ERR_OK;

    if ((DAO_STEP_SELECTED != pstS->eHow) || (NULL != pstS->pcAutoBy) || (NULL == pstS->pcCard))
    {
      continue;
    }
    pstCard = dao_lib_get(pstC->pstLib, pstS->pcCard);
    uReal = (DM_TRUE == pstS->bHasItems) ? pstS->uItems : dao_sess_card_real_items(pstCard);
    if (0u == uReal)
    {
      continue;
    }
    if ((NULL == pstChk) || (DAO_JSON_OBJ != pstChk->eType))
    {
      dao_sb_st stHint;
      dao__gate_build_checklist_hint(pstC, pstT, &stHint);
      (void)dao_err_set(pstErr, DAO_ERR_GATE, "backfill requires checklist object for card %s",
                        pstS->pcCard);
      dao_err_set_hint(pstErr, stHint.pcData);
      dao_sb_free(&stHint);
      return DAO_ERR_GATE;
    }
    pstCardChk = dao_json_obj_get(pstChk, pstS->pcCard);
    if (NULL == pstCardChk)
    {
      dao_sb_st stHint;
      dao__gate_build_checklist_hint(pstC, pstT, &stHint);
      (void)dao_err_set(pstErr, DAO_ERR_GATE,
                        "backfill checklist missing key for selected card %s (empty [] allowed)",
                        pstS->pcCard);
      dao_err_set_hint(pstErr, stHint.pcData);
      dao_sb_free(&stHint);
      return DAO_ERR_GATE;
    }
    eRc = dao_gate_parse_marks_bits(pstCardChk, "checklist", pstS->pcCard, uReal, abTick, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    memset(abNa, 0, sizeof(abNa));
    if ((NULL != pstNa) && (DAO_JSON_OBJ == pstNa->eType))
    {
      pstCardNa = dao_json_obj_get(pstNa, pstS->pcCard);
      if (NULL != pstCardNa)
      {
        eRc = dao_gate_parse_marks_bits(pstCardNa, "not_applicable", pstS->pcCard, uReal, abNa,
                                        pstErr);
        if (DAO_ERR_OK != eRc)
        {
          return eRc;
        }
      }
    }
    for (uK = 0u; (uK < uReal) && (uK < 64u); uK++)
    {
      if ((DM_TRUE == abTick[uK]) && (DM_TRUE == abNa[uK]))
      {
        return dao_err_set(pstErr, DAO_ERR_GATE,
                           "checklist and not_applicable overlap on card %s item %zu", pstS->pcCard,
                           uK + 1u);
      }
    }
  }
  return DAO_ERR_OK;
}

static dao_err_code_et dao__gate_check_methods(dm_in const dao_call_ctx_st *pstC,
                                               dm_in const dao_task_st *pstT,
                                               dm_in const dao_json_st *pstArgs,
                                               dm_out dao_error_st *pstErr)
{
  const dao_json_st *pstMethods = dao_json_obj_get(pstArgs, "methods");
  size_t uMin = (pstC->pstCfg->stSession.uNocardMethodMin > 0u)
                    ? pstC->pstCfg->stSession.uNocardMethodMin
                    : 10u;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    const dao_step_st *pstS = &pstT->pstSteps[uIdx];
    const char *pcL = NULL;
    const char *pcVal = NULL;
    if (DAO_STEP_NOCARD != pstS->eHow)
    {
      continue;
    }
    pcL = dao_layer_zh(pstS->eLayer);
    if ((NULL == pstMethods) || (DAO_JSON_OBJ != pstMethods->eType))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "backfill requires methods.%s (>= %zu chars) for nocard layer", pcL, uMin);
    }
    pcVal = dao_st_jstr(pstMethods, pcL);
    if ((NULL == pcVal) || (dao_utf8_char_count(pcVal) < uMin))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "methods.%s is too short (min %zu chars)", pcL,
                         uMin);
    }
  }
  return DAO_ERR_OK;
}

static dao_err_code_et dao__gate_validate_one_problem(dm_in const dao_call_ctx_st *pstC,
                                                      dm_in const dao_json_st *pstObj,
                                                      dm_out dao_error_st *pstErr)
{
  const char *pcPhen = NULL;
  const char *pcReason = NULL;
  const char *pcCard = NULL;
  const dao_json_st *pstAnsObj = NULL;
  dao_reason_et eR = DAO_REASON_NONE;
  dao_answers_st stAns;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pstObj) || (DAO_JSON_OBJ != pstObj->eType))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "problem must be a JSON object");
  }
  pcPhen = dao_st_jstr(pstObj, "phenomenon");
  if (DM_TRUE == dao__gate_str_blank(pcPhen))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "problem requires non-empty phenomenon");
  }
  pcReason = dao_st_jstr(pstObj, "reason");
  eR = (NULL != pcReason) ? dao_reason_parse(pcReason) : DAO_REASON_NONE;
  if (DAO_REASON_NONE == eR)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "problem requires valid reason");
  }
  if (DAO_REASON_AI_CANNOT == eR)
  {
    const char *pcStep = dao_st_jstr(pstObj, "step");
    if (DM_TRUE == dao__gate_str_blank(pcStep))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "problem with reason AI做不到 requires step");
    }
  }
  pcCard = dao_st_jstr(pstObj, "card");
  if ((NULL != pcCard) && ('\0' != pcCard[0]) && (NULL == dao_lib_get(pstC->pstLib, pcCard)))
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "problem.card not found in library: %s", pcCard);
  }
  pstAnsObj = dao_json_obj_get(pstObj, "answers");
  if ((NULL == pstAnsObj) || (DAO_JSON_OBJ != pstAnsObj->eType))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "problem requires answers object (4 level questions)");
  }
  memset(&stAns, 0, sizeof(stAns));
  stAns.pcVisible = (char *)dao_st_jstr(pstAnsObj, "visible");
  stAns.pcScope = (char *)dao_st_jstr(pstAnsObj, "scope");
  stAns.pcBottomLine = (char *)dao_st_jstr(pstAnsObj, "bottom_line");
  stAns.bCardItself = dao_st_jbool(pstAnsObj, "card_itself", DM_TRUE);
  eRc = dao_prob_check_answers(&stAns, pstC->pstCfg, pstErr);
  return eRc;
}

static dao_err_code_et dao__gate_check_problems(dm_in const dao_call_ctx_st *pstC,
                                                dm_in const dao_json_st *pstArgs,
                                                dm_out dao_error_st *pstErr)
{
  const dao_json_st *pstProb = dao_json_obj_get(pstArgs, "problem");
  const dao_json_st *pstProbs = dao_json_obj_get(pstArgs, "problems");
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pstProb) && (NULL == pstProbs))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "effect <= %u requires problem object or problems[] with phenomenon, "
                       "reason, and answers",
                       (unsigned)pstC->pstCfg->stSession.u8EffectProblemMax);
  }
  if (NULL != pstProb)
  {
    eRc = dao__gate_validate_one_problem(pstC, pstProb, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  if (NULL != pstProbs)
  {
    if ((DAO_JSON_ARR != pstProbs->eType) || (0u == pstProbs->u.stArr.uLen))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "problems must be a non-empty array of objects");
    }
    for (uIdx = 0u; uIdx < pstProbs->u.stArr.uLen; uIdx++)
    {
      eRc = dao__gate_validate_one_problem(pstC, pstProbs->u.stArr.ppstItems[uIdx], pstErr);
      if (DAO_ERR_OK != eRc)
      {
        return eRc;
      }
    }
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_gate_validate_backfill(dm_in const dao_call_ctx_st *pstC,
                                           dm_in const dao_task_st *pstT,
                                           dm_in const dao_json_st *pstArgs,
                                           dm_in bool_t bFixedFast, dm_out dao_error_st *pstErr)
{
  size_t uSelected = 0u;
  size_t uIdx = 0u;
  double dEff = 5.0;
  dao_err_code_et eRc = DAO_ERR_OK;

  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    if (DAO_STEP_SELECTED == pstT->pstSteps[uIdx].eHow)
    {
      uSelected++;
    }
  }
  for (uIdx = 0u; uIdx < pstT->uSideLen; uIdx++)
  {
    if (DAO_STEP_SELECTED == pstT->pstSide[uIdx].eHow)
    {
      uSelected++;
    }
  }
  if (0u == uSelected)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "backfill requires at least one selected card (cannot skip all layers)");
  }
  eRc = dao__gate_check_methods(pstC, pstT, pstArgs, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_TRUE == bFixedFast)
  {
    return DAO_ERR_OK;
  }
  eRc = dao__gate_check_checklist(pstC, pstT, pstArgs, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((DM_TRUE == dao_arg_f64(pstArgs, "effect", &dEff)) &&
      (dEff <= (double)pstC->pstCfg->stSession.u8EffectProblemMax))
  {
    eRc = dao__gate_check_problems(pstC, pstArgs, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_gate_emit_backfill_usage(dm_io dao_call_ctx_st *pstC,
                                             dm_in const dao_task_st *pstT,
                                             dm_in const dao_json_st *pstUsage,
                                             dm_out dao_error_st *pstErr)
{
  double dTok = 0.0;
  double dSec = 0.0;
  double dCost = 0.0;
  double dPeak = 0.0;
  double dCompact = 0.0;
  double dTurns = 0.0;
  bool_t bHasTok = DM_FALSE;
  bool_t bHasSec = DM_FALSE;
  bool_t bHasCost = DM_FALSE;
  bool_t bHasPeak = DM_FALSE;
  bool_t bHasCompact = DM_FALSE;
  bool_t bHasTurns = DM_FALSE;
  const char *pcSid = NULL;
  dao_json_st *pstEv = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pstUsage) || (DAO_JSON_OBJ != pstUsage->eType))
  {
    return DAO_ERR_OK;
  }
  bHasTok = dao_arg_f64(pstUsage, "tokens", &dTok);
  bHasSec = dao_arg_f64(pstUsage, "seconds", &dSec);
  bHasCost = dao_arg_f64(pstUsage, "cost_usd", &dCost);
  bHasPeak = dao_arg_f64(pstUsage, "peak_context", &dPeak);
  bHasCompact = dao_arg_f64(pstUsage, "compact_count", &dCompact);
  bHasTurns = dao_arg_f64(pstUsage, "turns", &dTurns);
  pcSid = dao_arg_opt_str(pstUsage, "session_id");
  if ((DM_FALSE == bHasTok) && (DM_FALSE == bHasSec) && (DM_FALSE == bHasCost) &&
      (DM_FALSE == bHasPeak) && (DM_FALSE == bHasCompact) && (DM_FALSE == bHasTurns) &&
      (NULL == pcSid))
  {
    return DAO_ERR_OK;
  }
  if (((DM_TRUE == bHasTok) && ((dTok < 0.0) || (0 == isfinite(dTok)))) ||
      ((DM_TRUE == bHasSec) && ((dSec < 0.0) || (0 == isfinite(dSec)))) ||
      ((DM_TRUE == bHasCost) && ((dCost < 0.0) || (0 == isfinite(dCost)))) ||
      ((DM_TRUE == bHasPeak) && ((dPeak < 0.0) || (0 == isfinite(dPeak)))) ||
      ((DM_TRUE == bHasCompact) && ((dCompact < 0.0) || (0 == isfinite(dCompact)))) ||
      ((DM_TRUE == bHasTurns) && ((dTurns < 0.0) || (0 == isfinite(dTurns)))))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "backfill usage numbers must be non-negative finite");
  }
  pstEv = dao_json_new_obj();
  if (DM_TRUE == bHasTok)
  {
    dao_jset_num(pstEv, "tokens", dTok);
  }
  if (DM_TRUE == bHasSec)
  {
    dao_jset_num(pstEv, "seconds", dSec);
  }
  if (DM_TRUE == bHasCost)
  {
    dao_jset_num(pstEv, "cost_usd", dCost);
  }
  if (DM_TRUE == bHasPeak)
  {
    dao_jset_int(pstEv, "peak_context", (int64)dPeak);
  }
  if (DM_TRUE == bHasCompact)
  {
    dao_jset_int(pstEv, "compact_count", (int64)dCompact);
  }
  if (DM_TRUE == bHasTurns)
  {
    dao_jset_int(pstEv, "turns", (int64)dTurns);
  }
  dao_jset_opt_str(pstEv, "session_id", pcSid);
  dao_jset_bool(pstEv, "add", DM_TRUE);
  eRc = dao_cctx_emit(pstC, "usage", pstT->pcId, pstEv, pstErr);
  dao_json_free(pstEv);
  return eRc;
}

static void dao__gate_kv_set_trimmed(dm_io dao_kvlist_st *pstKv, dm_in const char *pcKey,
                                     dm_in const char *pcVal)
{
  const char *pcStart = NULL;
  size_t uLen = 0u;
  char *pcTrim = NULL;

  if ((NULL == pstKv) || (NULL == pcKey) || ('\0' == pcKey[0]) || (NULL == pcVal))
  {
    return;
  }
  pcStart = pcVal;
  uLen = strlen(pcStart);
  while ((uLen > 0u) && ((' ' == *pcStart) || ('\t' == *pcStart) || ('\r' == *pcStart) ||
                         ('\n' == *pcStart)))
  {
    pcStart++;
    uLen--;
  }
  while ((uLen > 0u) && ((' ' == pcStart[uLen - 1u]) || ('\t' == pcStart[uLen - 1u]) ||
                         ('\r' == pcStart[uLen - 1u]) || ('\n' == pcStart[uLen - 1u])))
  {
    uLen--;
  }
  pcTrim = dao_strndup(pcStart, uLen);
  if (NULL != pcTrim)
  {
    (void)dao_kv_set(pstKv, pcKey, pcTrim);
    dao_mem_free(pcTrim);
  }
  return;
}

static void dao__gate_merge_jobj(dm_in const dao_json_st *pstObj, dm_io dao_kvlist_st *pstOut)
{
  size_t uIdx = 0u;

  if ((NULL == pstObj) || (DAO_JSON_OBJ != pstObj->eType) || (NULL == pstOut))
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstObj->u.stObj.uLen; uIdx++)
  {
    const dao_json_member_st *pstM = &pstObj->u.stObj.pstItems[uIdx];
    if ((NULL != pstM->pcKey) && (NULL != pstM->pstVal) && (DAO_JSON_STR == pstM->pstVal->eType))
    {
      dao__gate_kv_set_trimmed(pstOut, pstM->pcKey, pstM->pstVal->u.pcStr);
    }
  }
  return;
}

void dao_gate_extract_kv(dm_in const dao_json_st *pstArgs, dm_io dao_kvlist_st *pstGateEv,
                         dm_io dao_kvlist_st *pstGateWaive)
{
  size_t uIdx = 0u;

  if ((NULL == pstArgs) || (DAO_JSON_OBJ != pstArgs->eType))
  {
    return;
  }
  dao__gate_merge_jobj(dao_json_obj_get(pstArgs, "evidence"), pstGateEv);
  dao__gate_merge_jobj(dao_json_obj_get(pstArgs, "gate_evidence"), pstGateEv);
  dao__gate_merge_jobj(dao_json_obj_get(pstArgs, "waive"), pstGateWaive);
  for (uIdx = 0u; uIdx < pstArgs->u.stObj.uLen; uIdx++)
  {
    const dao_json_member_st *pstM = &pstArgs->u.stObj.pstItems[uIdx];
    if ((NULL == pstM->pcKey) || (NULL == pstM->pstVal) || (DAO_JSON_STR != pstM->pstVal->eType))
    {
      continue;
    }
    if ((0 == strncmp(pstM->pcKey, "evidence.", 9u)) && ('\0' != pstM->pcKey[9]))
    {
      dao__gate_kv_set_trimmed(pstGateEv, pstM->pcKey + 9, pstM->pstVal->u.pcStr);
    }
    else if ((0 == strncmp(pstM->pcKey, "gate_evidence.", 14u)) && ('\0' != pstM->pcKey[14]))
    {
      dao__gate_kv_set_trimmed(pstGateEv, pstM->pcKey + 14, pstM->pstVal->u.pcStr);
    }
    else if ((0 == strncmp(pstM->pcKey, "waive.", 6u)) && ('\0' != pstM->pcKey[6]))
    {
      dao__gate_kv_set_trimmed(pstGateWaive, pstM->pcKey + 6, pstM->pstVal->u.pcStr);
    }
  }
  return;
}

static bool_t dao__str_contains_ci(dm_in const char *pcHay, dm_in const char *pcNeedle);

static bool_t dao__gate_text_ok(dm_in const char *pcVal)
{
  return ((NULL != pcVal) && (dao_utf8_char_count(pcVal) >= 2u)) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__gate_evidence_substantive(dm_in const char *pcVal)
{
  if ((NULL == pcVal) || (dao_utf8_char_count(pcVal) < 6u))
  {
    return DM_FALSE;
  }
  if ((0 == dao_strcasecmp(pcVal, "ok")) || (0 == dao_strcasecmp(pcVal, "pass")) ||
      (0 == dao_strcasecmp(pcVal, "passed")) || (0 == dao_strcasecmp(pcVal, "done")) ||
      (0 == dao_strcasecmp(pcVal, "lgtm")) ||
      (0 == strcmp(pcVal, "\xe5\xb7\xb2\xe9\x80\x9a\xe8\xbf\x87")) ||
      (0 == strcmp(pcVal, "\xe9\x80\x9a\xe8\xbf\x87")))
  {
    return DM_FALSE;
  }
  return DM_TRUE;
}

static bool_t dao__gate_evidence_strict_ok(dm_in const char *pcVal)
{
  size_t uIdx = 0u;
  size_t uLen = 0u;
  bool_t bHasDigit = DM_FALSE;
  bool_t bHasAsciiAlpha = DM_FALSE;
  bool_t bHasPathSep = DM_FALSE;
  bool_t bHasPercent = DM_FALSE;
  static const char *const s_apcExts[] = {".c",    ".h",   ".py",  ".md",   ".json", ".jsonl",
                                          ".log",  ".txt", ".sh",  ".ps1",  ".exe",  ".toml",
                                          ".html", ".mp4", ".wav", ".csv"};

  if (DM_FALSE == dao__gate_evidence_substantive(pcVal))
  {
    return DM_FALSE;
  }
  uLen = strlen(pcVal);
  if ((DM_TRUE == dao__str_contains_ci(pcVal, "exit=")) ||
      (DM_TRUE == dao__str_contains_ci(pcVal, "exit:")) ||
      (DM_TRUE == dao__str_contains_ci(pcVal, "rc=")))
  {
    return DM_TRUE;
  }
  for (uIdx = 0u; uIdx < (sizeof(s_apcExts) / sizeof(s_apcExts[0])); uIdx++)
  {
    const char *pcHit = strstr(pcVal, s_apcExts[uIdx]);
    if ((NULL != pcHit) && (pcHit > pcVal))
    {
      unsigned char ucPrev = (unsigned char)pcHit[-1];
      if (((ucPrev >= 'A') && (ucPrev <= 'Z')) || ((ucPrev >= 'a') && (ucPrev <= 'z')) ||
          ((ucPrev >= '0') && (ucPrev <= '9')) || ('_' == ucPrev) || ('-' == ucPrev))
      {
        return DM_TRUE;
      }
    }
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char uc = (unsigned char)pcVal[uIdx];
    if ((uc >= '0') && (uc <= '9'))
    {
      bHasDigit = DM_TRUE;
    }
    else if (((uc >= 'A') && (uc <= 'Z')) || ((uc >= 'a') && (uc <= 'z')))
    {
      bHasAsciiAlpha = DM_TRUE;
    }
    else if ('%' == uc)
    {
      bHasPercent = DM_TRUE;
    }
    else if ((('/' == uc) || ('\\' == uc)) && (uIdx > 0u) && ((uIdx + 1u) < uLen) &&
             (' ' != pcVal[uIdx - 1u]) && (' ' != pcVal[uIdx + 1u]))
    {
      bHasPathSep = DM_TRUE;
    }
  }
  if (DM_TRUE == bHasPathSep)
  {
    return DM_TRUE;
  }
  if ((DM_TRUE == bHasDigit) && ((DM_TRUE == bHasAsciiAlpha) || (DM_TRUE == bHasPercent)))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dao__gate_waive_approved(dm_in const dao_call_ctx_st *pstC,
                                       dm_in const dao_json_st *pstArgs, dm_in const char *pcGate)
{
  const dao_json_st *pstWa = NULL;
  const char *pcJId = NULL;
  const dao_judgment_st *pstJ = NULL;
  const dao_resolution_st *pstLast = NULL;
  const dao_json_st *pstAns = NULL;
  dao_sb_st stFlatKey;

  if ((NULL == pstC) || (NULL == pstArgs) || (NULL == pcGate))
  {
    return DM_FALSE;
  }
  pstWa = dao_json_obj_get(pstArgs, "waive_approval");
  if ((NULL != pstWa) && (DAO_JSON_OBJ == pstWa->eType))
  {
    pcJId = dao_st_jstr(pstWa, pcGate);
  }
  if (NULL == pcJId)
  {
    dao_sb_init(&stFlatKey);
    (void)dao_sb_appendf(&stFlatKey, "waive_approval.%s", pcGate);
    pcJId = dao_arg_opt_str(pstArgs, stFlatKey.pcData);
    dao_sb_free(&stFlatKey);
  }
  if ((NULL == pcJId) || ('\0' == pcJId[0]))
  {
    return DM_FALSE;
  }
  pstJ = dao_state_find_judgment(pstC->pstState, pcJId);
  if ((NULL == pstJ) || (0u == pstJ->uResLen) || (NULL == pstJ->pstResList))
  {
    return DM_FALSE;
  }
  /* R-2：强制存在实际裁决记录，且末条裁决者必须是 DIRECTOR 或 USER（堵死默认值与低权伪造绕过） */
  pstLast = &pstJ->pstResList[pstJ->uResLen - 1u];
  if ((DM_FALSE == pstLast->bHasActor) ||
      ((DAO_ROLE_DIRECTOR != pstLast->stActor.eRole) &&
       (DAO_ROLE_USER != pstLast->stActor.eRole)))
  {
    return DM_FALSE;
  }
  pstAns = pstLast->pstAnswer;
  if (NULL == pstAns)
  {
    return DM_FALSE;
  }
  if (DAO_JSON_BOOL == pstAns->eType)
  {
    return pstAns->u.bVal;
  }
  if (DAO_JSON_STR == pstAns->eType)
  {
    return ((0 == strcmp(pstAns->u.pcStr, "\xe5\x90\x8c\xe6\x84\x8f")) ||
            (0 == strcmp(pstAns->u.pcStr, "\xe6\x89\xb9\xe5\x87\x86")) ||
            (0 == dao_strcasecmp(pstAns->u.pcStr, "approve")) ||
            (0 == dao_strcasecmp(pstAns->u.pcStr, "approved")))
               ? DM_TRUE
               : DM_FALSE;
  }
  if (DAO_JSON_OBJ == pstAns->eType)
  {
    const dao_json_st *pstApp = dao_json_obj_get(pstAns, "approved");
    if ((NULL != pstApp) && (DAO_JSON_BOOL == pstApp->eType))
    {
      return pstApp->u.bVal;
    }
    const char *pcDec = dao_st_jstr(pstAns, "decision");
    if ((NULL != pcDec) && ((0 == strcmp(pcDec, "\xe5\x90\x8c\xe6\x84\x8f")) ||
                            (0 == strcmp(pcDec, "\xe6\x89\xb9\xe5\x87\x86"))))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

bool_t dao_gate_task_has_valid_gate_proof(dm_in const dao_call_ctx_st *pstC,
                                          dm_in const dao_task_st *pstT,
                                          dm_in const dao_kvlist_st *pstGateEv,
                                          dm_in const dao_kvlist_st *pstGateWaive)
{
  size_t uTotalSteps = 0u;
  size_t uIdx = 0u;

  if ((NULL == pstC) || (NULL == pstT) || (NULL == pstC->pstLib))
  {
    return DM_FALSE;
  }
  uTotalSteps = pstT->uStepsLen + pstT->uSideLen;
  for (uIdx = 0u; uIdx < uTotalSteps; uIdx++)
  {
    const dao_step_st *pstS = (uIdx < pstT->uStepsLen) ? &pstT->pstSteps[uIdx]
                                                       : &pstT->pstSide[uIdx - pstT->uStepsLen];
    const dao_card_st *pstCard = NULL;
    size_t uG = 0u;
    if ((DAO_STEP_SELECTED != pstS->eHow) || (NULL == pstS->pcCard))
    {
      continue;
    }
    pstCard = dao_lib_get(pstC->pstLib, pstS->pcCard);
    if (NULL == pstCard)
    {
      continue;
    }
    for (uG = 0u; uG < pstCard->stGates.uLen; uG++)
    {
      const char *pcG = pstCard->stGates.ppcItems[uG];
      if ((NULL != pcG) && ('\0' != pcG[0]) &&
          ((DM_TRUE == dao__gate_text_ok(dao_kv_get(pstGateEv, pcG))) ||
           (DM_TRUE == dao__gate_text_ok(dao_kv_get(pstGateWaive, pcG)))))
      {
        return DM_TRUE;
      }
    }
  }
  return DM_FALSE;
}

static bool_t dao__gate_valid_flow_slug(dm_in const char *pcSlug, dm_in size_t uLen)
{
  size_t uI = 0u;

  if ((NULL == pcSlug) || (0u == uLen) || (uLen > DAO__GATE_FLOW_SLUG_MAX))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < uLen; uI++)
  {
    unsigned char u8Ch = (unsigned char)pcSlug[uI];
    bool_t bOk = (((u8Ch >= 'A') && (u8Ch <= 'Z')) || ((u8Ch >= 'a') && (u8Ch <= 'z')) ||
                  ((u8Ch >= '0') && (u8Ch <= '9')) || ('_' == u8Ch) || ('-' == u8Ch))
                     ? DM_TRUE
                     : DM_FALSE;
    if (DM_FALSE == bOk)
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dao__gate_is_ascii_path_ch(dm_in unsigned char u8Ch)
{
  if (((u8Ch >= 'A') && (u8Ch <= 'Z')) || ((u8Ch >= 'a') && (u8Ch <= 'z')) ||
      ((u8Ch >= '0') && (u8Ch <= '9')) || ('.' == u8Ch) || ('_' == u8Ch) || ('/' == u8Ch) ||
      ('-' == u8Ch) || ('\\' == u8Ch))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dao__gate_extract_research_flow(dm_in const char *pcEv, dm_out dao_sb_st *pstSlug)
{
  static const char s_acSufFwd[] = "/lib/bootstrap-research.md";
  static const char s_acSufBack[] = "\\lib\\bootstrap-research.md";
  const size_t uSufLen = sizeof(s_acSufFwd) - 1u;
  const char *pcP = pcEv;
  const char *pcEnd = NULL;

  dao_sb_clear(pstSlug);
  if ((NULL == pcEv) || ('\0' == pcEv[0]))
  {
    return DM_FALSE;
  }
  pcEnd = pcEv + strlen(pcEv);
  while (NULL != (pcP = strstr(pcP, "yong")))
  {
    const char *pcSlugStart = NULL;
    const char *pcSlugEnd = NULL;
    size_t uSlugLen = 0u;
    size_t uRem = 0u;

    /* 左侧边界：非串首时禁止 ASCII 路径字符，拦截 ../yong/、foo/yong/、myong/ */
    if ((pcP > pcEv) && (DM_TRUE == dao__gate_is_ascii_path_ch((unsigned char)pcP[-1])))
    {
      pcP += 4u;
      continue;
    }
    if (('/' != pcP[4]) && ('\\' != pcP[4]))
    {
      pcP += 4u;
      continue;
    }
    pcSlugStart = pcP + 5u;
    pcSlugEnd = pcSlugStart;
    while (('\0' != *pcSlugEnd) && ('/' != *pcSlugEnd) && ('\\' != *pcSlugEnd))
    {
      pcSlugEnd++;
    }
    uSlugLen = (size_t)(pcSlugEnd - pcSlugStart);
    uRem = (size_t)(pcEnd - pcSlugEnd);
    if ((DM_TRUE == dao__gate_valid_flow_slug(pcSlugStart, uSlugLen)) &&
        !((2u == uSlugLen) && (('t' == pcSlugStart[0]) || ('T' == pcSlugStart[0])) &&
          (('i' == pcSlugStart[1]) || ('I' == pcSlugStart[1]))) &&
        (uRem >= uSufLen) &&
        ((0 == memcmp(pcSlugEnd, s_acSufFwd, uSufLen)) ||
         (0 == memcmp(pcSlugEnd, s_acSufBack, uSufLen))))
    {
      const char *pcAfter = pcSlugEnd + uSufLen;
      /* 右侧边界：非串尾时禁止 ASCII 路径字符，放行全角标点/空白/反引号，拦截 .md.bak/.md/x */
      if (('\0' == *pcAfter) || (DM_FALSE == dao__gate_is_ascii_path_ch((unsigned char)*pcAfter)))
      {
        if (DAO_ERR_OK == dao_sb_append_n(pstSlug, pcSlugStart, uSlugLen))
        {
          return DM_TRUE;
        }
        return DM_FALSE;
      }
    }
    pcP += 4u;
  }
  return DM_FALSE;
}

static bool_t dao__gate_buf_has_non_ws(dm_in const char *pcBuf, dm_in size_t uLen)
{
  size_t uI = 0u;

  if ((NULL == pcBuf) || (0u == uLen))
  {
    return DM_FALSE;
  }
  /* 跳过可选 UTF-8 BOM (\xEF\xBB\xBF) */
  if ((uLen >= 3u) && (0xEFu == (unsigned char)pcBuf[0]) && (0xBBu == (unsigned char)pcBuf[1]) &&
      (0xBFu == (unsigned char)pcBuf[2]))
  {
    uI = 3u;
  }
  while (uI < uLen)
  {
    unsigned char u8Ch = (unsigned char)pcBuf[uI];
    if (0 != isspace((unsigned char)pcBuf[uI]))
    {
      uI++;
      continue;
    }
    /* 跳过 UTF-8 全角空格 U+3000 (\xE3\x80\x80) */
    if ((uI + 2u < uLen) && (0xE3u == u8Ch) && (0x80u == (unsigned char)pcBuf[uI + 1u]) &&
        (0x80u == (unsigned char)pcBuf[uI + 2u]))
    {
      uI += 3u;
      continue;
    }
    return DM_TRUE;
  }
  return DM_FALSE;
}

static dao_err_code_et dao__gate_check_research_digest(dm_in const dao_call_ctx_st *pstC,
                                                       dm_in const char *pcEv,
                                                       dm_out dao_error_st *pstErr)
{
  dao_sb_st stSlug;
  dao_sb_st stSeg;
  dao_sb_st stFull;
  dao_sb_st stRealRoot;
  dao_sb_st stRealTarget;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  size_t uRootCmpLen = 0u;
  bool_t bInside = DM_FALSE;
  bool_t bHasContent = DM_FALSE;

  if ((NULL == pstC) || (NULL == pstC->pcRoot) || ('\0' == pstC->pcRoot[0]))
  {
    return dao_err_set(
        pstErr, DAO_ERR_GATE,
        "GATE_RESEARCH_DIGEST_MISSING: missing repository root for G-research-digest");
  }

  dao_sb_init(&stSlug);
  dao_sb_init(&stSeg);
  dao_sb_init(&stFull);
  dao_sb_init(&stRealRoot);
  dao_sb_init(&stRealTarget);

  /* 分支 1：具体业务流上下文定死 yong/<flow>/lib/bootstrap-research.md */
  if ((NULL != pstC->pcFlow) && ('\0' != pstC->pcFlow[0]) && (0 != strcmp(pstC->pcFlow, "ti")))
  {
    if (DM_FALSE == dao__gate_valid_flow_slug(pstC->pcFlow, strlen(pstC->pcFlow)))
    {
      (void)dao_err_set(pstErr, DAO_ERR_GATE,
                        "GATE_RESEARCH_DIGEST_MISSING: invalid flow slug '%s' for "
                        "G-research-digest",
                        pstC->pcFlow);
      dao_sb_free(&stRealTarget);
      dao_sb_free(&stRealRoot);
      dao_sb_free(&stFull);
      dao_sb_free(&stSeg);
      dao_sb_free(&stSlug);
      return DAO_ERR_GATE;
    }
    (void)dao_sb_append(&stSlug, pstC->pcFlow);
  }
  else
  {
    /* 分支 2：体层/无流上下文从 gate_evidence 严格抽取合法相对路径 */
    if (DM_FALSE == dao__gate_extract_research_flow(pcEv, &stSlug))
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "GATE_RESEARCH_DIGEST_MISSING: G-research-digest requires "
          "yong/<flow>/lib/bootstrap-research.md (run under --flow <flow> or cite exact "
          "relative path in gate_evidence.G-research-digest)");
      dao_err_set_hint(pstErr,
                       "write authoritative research ledger to "
                       "yong/<flow>/lib/bootstrap-research.md and cite it in "
                       "gate_evidence.G-research-digest");
      dao_sb_free(&stRealTarget);
      dao_sb_free(&stRealRoot);
      dao_sb_free(&stFull);
      dao_sb_free(&stSeg);
      dao_sb_free(&stSlug);
      return DAO_ERR_GATE;
    }
  }

  /* 四级逐段防符号链接：<root>/yong -> <root>/yong/<slug> -> .../lib -> .../bootstrap-research.md */
  (void)dao_plat_path_join(&stSeg, pstC->pcRoot, "yong");
  if (DM_TRUE == dao_plat_path_is_symlink(stSeg.pcData))
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "GATE_RESEARCH_DIGEST_SYMLINK: refusing symlink component on "
                      "yong/%s/lib/bootstrap-research.md",
                      stSlug.pcData);
    dao_sb_free(&stRealTarget);
    dao_sb_free(&stRealRoot);
    dao_sb_free(&stFull);
    dao_sb_free(&stSeg);
    dao_sb_free(&stSlug);
    return DAO_ERR_GATE;
  }
  (void)dao_plat_path_join(&stFull, stSeg.pcData, stSlug.pcData);
  if (DM_TRUE == dao_plat_path_is_symlink(stFull.pcData))
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "GATE_RESEARCH_DIGEST_SYMLINK: refusing symlink component on "
                      "yong/%s/lib/bootstrap-research.md",
                      stSlug.pcData);
    dao_sb_free(&stRealTarget);
    dao_sb_free(&stRealRoot);
    dao_sb_free(&stFull);
    dao_sb_free(&stSeg);
    dao_sb_free(&stSlug);
    return DAO_ERR_GATE;
  }
  (void)dao_plat_path_join(&stSeg, stFull.pcData, "lib");
  if (DM_TRUE == dao_plat_path_is_symlink(stSeg.pcData))
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "GATE_RESEARCH_DIGEST_SYMLINK: refusing symlink component on "
                      "yong/%s/lib/bootstrap-research.md",
                      stSlug.pcData);
    dao_sb_free(&stRealTarget);
    dao_sb_free(&stRealRoot);
    dao_sb_free(&stFull);
    dao_sb_free(&stSeg);
    dao_sb_free(&stSlug);
    return DAO_ERR_GATE;
  }
  (void)dao_plat_path_join(&stFull, stSeg.pcData, "bootstrap-research.md");
  if (DM_TRUE == dao_plat_path_is_symlink(stFull.pcData))
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "GATE_RESEARCH_DIGEST_SYMLINK: refusing symlink component on "
                      "yong/%s/lib/bootstrap-research.md",
                      stSlug.pcData);
    dao_sb_free(&stRealTarget);
    dao_sb_free(&stRealRoot);
    dao_sb_free(&stFull);
    dao_sb_free(&stSeg);
    dao_sb_free(&stSlug);
    return DAO_ERR_GATE;
  }

  /* 存在性与普通文件检查 */
  if (DM_FALSE == dao_plat_path_is_file(stFull.pcData))
  {
    dao_sb_st stHint;
    dao_sb_init(&stHint);
    (void)dao_sb_appendf(&stHint,
                         "write authoritative research ledger to "
                         "yong/%s/lib/bootstrap-research.md before finishing G-research-digest",
                         stSlug.pcData);
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "GATE_RESEARCH_DIGEST_MISSING: required research ledger missing on disk: "
                      "yong/%s/lib/bootstrap-research.md",
                      stSlug.pcData);
    dao_err_set_hint(pstErr, (NULL != stHint.pcData) ? stHint.pcData : "");
    dao_sb_free(&stHint);
    dao_sb_free(&stRealTarget);
    dao_sb_free(&stRealRoot);
    dao_sb_free(&stFull);
    dao_sb_free(&stSeg);
    dao_sb_free(&stSlug);
    return DAO_ERR_GATE;
  }

  /* 规范路径包含校验（防挂载/跨根逃逸） */
  if ((DAO_ERR_OK != dao_plat_path_realpath(pstC->pcRoot, &stRealRoot)) ||
      (DAO_ERR_OK != dao_plat_path_realpath(stFull.pcData, &stRealTarget)) ||
      (0u == stRealRoot.uLen) || (0u == stRealTarget.uLen))
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "GATE_RESEARCH_DIGEST_OUTSIDE_ROOT: unable to resolve canonical path for "
                      "yong/%s/lib/bootstrap-research.md",
                      stSlug.pcData);
    dao_sb_free(&stRealTarget);
    dao_sb_free(&stRealRoot);
    dao_sb_free(&stFull);
    dao_sb_free(&stSeg);
    dao_sb_free(&stSlug);
    return DAO_ERR_GATE;
  }
  uRootCmpLen = stRealRoot.uLen;
  while ((uRootCmpLen > 1u) && (('/' == stRealRoot.pcData[uRootCmpLen - 1u]) ||
                                ('\\' == stRealRoot.pcData[uRootCmpLen - 1u])))
  {
    uRootCmpLen--;
  }
  if (('/' == stRealRoot.pcData[uRootCmpLen - 1u]) || ('\\' == stRealRoot.pcData[uRootCmpLen - 1u]))
  {
    bInside = ((stRealTarget.uLen > uRootCmpLen) &&
               (0 == dao_plat_path_ncmp(stRealTarget.pcData, stRealRoot.pcData, uRootCmpLen)))
                  ? DM_TRUE
                  : DM_FALSE;
  }
  else
  {
    bInside = ((stRealTarget.uLen > uRootCmpLen) &&
               (0 == dao_plat_path_ncmp(stRealTarget.pcData, stRealRoot.pcData, uRootCmpLen)) &&
               (('/' == stRealTarget.pcData[uRootCmpLen]) ||
                ('\\' == stRealTarget.pcData[uRootCmpLen])))
                  ? DM_TRUE
                  : DM_FALSE;
  }
  if (DM_FALSE == bInside)
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "GATE_RESEARCH_DIGEST_OUTSIDE_ROOT: resolved path escapes repository root "
                      "for yong/%s/lib/bootstrap-research.md",
                      stSlug.pcData);
    dao_sb_free(&stRealTarget);
    dao_sb_free(&stRealRoot);
    dao_sb_free(&stFull);
    dao_sb_free(&stSeg);
    dao_sb_free(&stSlug);
    return DAO_ERR_GATE;
  }

  /* 非空与非纯空白内容校验（跳 UTF-8 BOM 与全角空格） */
  if (DM_OK != dm_fs_read_file(stRealTarget.pcData, DAO__GATE_RESEARCH_MAX_BYTES, &pcRaw, &uRawLen))
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "GATE_RESEARCH_DIGEST_UNREADABLE: failed to read "
                      "yong/%s/lib/bootstrap-research.md",
                      stSlug.pcData);
    dao_sb_free(&stRealTarget);
    dao_sb_free(&stRealRoot);
    dao_sb_free(&stFull);
    dao_sb_free(&stSeg);
    dao_sb_free(&stSlug);
    return DAO_ERR_GATE;
  }
  bHasContent = dao__gate_buf_has_non_ws(pcRaw, uRawLen);
  if (NULL != pcRaw)
  {
    dm_free(pcRaw);
  }
  if (DM_FALSE == bHasContent)
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "GATE_RESEARCH_DIGEST_EMPTY: research ledger "
                      "yong/%s/lib/bootstrap-research.md is empty (0 substantive bytes)",
                      stSlug.pcData);
    dao_sb_free(&stRealTarget);
    dao_sb_free(&stRealRoot);
    dao_sb_free(&stFull);
    dao_sb_free(&stSeg);
    dao_sb_free(&stSlug);
    return DAO_ERR_GATE;
  }

  dao_sb_free(&stRealTarget);
  dao_sb_free(&stRealRoot);
  dao_sb_free(&stFull);
  dao_sb_free(&stSeg);
  dao_sb_free(&stSlug);
  return DAO_ERR_OK;
}

dao_err_code_et dao_gate_check_finish_gates(dm_in const dao_call_ctx_st *pstC,
                                            dm_in const dao_task_st *pstT,
                                            dm_in const dao_json_st *pstArgs,
                                            dm_io dao_finish_gates_st *pstOut,
                                            dm_out dao_error_st *pstErr)
{
  dao_sv_st stReqGates;
  dao_sv_st stMissing;
  size_t uTotalSteps = pstT->uStepsLen + pstT->uSideLen;
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  dao_kv_init(&pstOut->stEvidence);
  dao_kv_init(&pstOut->stWaive);
  dao_sv_init(&stReqGates);
  dao_sv_init(&stMissing);

  for (uIdx = 0u; uIdx < uTotalSteps; uIdx++)
  {
    const dao_step_st *pstS = (uIdx < pstT->uStepsLen) ? &pstT->pstSteps[uIdx]
                                                       : &pstT->pstSide[uIdx - pstT->uStepsLen];
    const dao_card_st *pstCard = NULL;
    size_t uG = 0u;
    if ((DAO_STEP_SELECTED != pstS->eHow) || (NULL == pstS->pcCard))
    {
      continue;
    }
    pstCard = dao_lib_get(pstC->pstLib, pstS->pcCard);
    if (NULL == pstCard)
    {
      continue;
    }
    for (uG = 0u; uG < pstCard->stGates.uLen; uG++)
    {
      const char *pcG = pstCard->stGates.ppcItems[uG];
      if ((NULL != pcG) && ('\0' != pcG[0]) && (DM_FALSE == dao_sv_contains(&stReqGates, pcG)))
      {
        (void)dao_sv_push(&stReqGates, pcG);
      }
    }
  }

  for (uIdx = 0u; uIdx < pstT->stBackfill.stGateEvidence.uLen; uIdx++)
  {
    dao__gate_kv_set_trimmed(&pstOut->stEvidence,
                             pstT->stBackfill.stGateEvidence.pstItems[uIdx].pcKey,
                             pstT->stBackfill.stGateEvidence.pstItems[uIdx].pcVal);
  }
  for (uIdx = 0u; uIdx < pstT->stBackfill.stGateWaive.uLen; uIdx++)
  {
    dao__gate_kv_set_trimmed(&pstOut->stWaive, pstT->stBackfill.stGateWaive.pstItems[uIdx].pcKey,
                             pstT->stBackfill.stGateWaive.pstItems[uIdx].pcVal);
  }
  dao_gate_extract_kv(pstArgs, &pstOut->stEvidence, &pstOut->stWaive);

  if (0u == stReqGates.uLen)
  {
    dao_sv_free(&stMissing);
    dao_sv_free(&stReqGates);
    return DAO_ERR_OK;
  }

  for (uIdx = 0u; uIdx < stReqGates.uLen; uIdx++)
  {
    const char *pcG = stReqGates.ppcItems[uIdx];
    const char *pcEv = dao_kv_get(&pstOut->stEvidence, pcG);
    const char *pcWv = dao_kv_get(&pstOut->stWaive, pcG);
    bool_t bHasEv = dao__gate_text_ok(pcEv);
    bool_t bHasWv = dao__gate_text_ok(pcWv);
    bool_t bIsStrict =
        ((NULL != pstC->pstCfg) &&
         (DM_TRUE == dao_sv_contains(&pstC->pstCfg->stGate.stStrictNoWaive, pcG)))
            ? DM_TRUE
            : DM_FALSE;

    if (DM_TRUE == bHasEv)
    {
      bool_t bEvOk = (DM_TRUE == bIsStrict) ? dao__gate_evidence_strict_ok(pcEv)
                                            : dao__gate_evidence_substantive(pcEv);
      if (DM_FALSE == bEvOk)
      {
        (void)dao_err_set(
            pstErr, DAO_ERR_GATE,
            "GATE_EVIDENCE_TOO_WEAK: gate %s evidence '%s' is perfunctory (require >= "
            "6 chars with concrete command/path/metric)",
            pcG, pcEv);
        dao_sv_free(&stMissing);
        dao_sv_free(&stReqGates);
        return DAO_ERR_GATE;
      }
      if (0 == strcmp(pcG, "G-research-digest"))
      {
        dao_err_code_et eRdRc = dao__gate_check_research_digest(pstC, pcEv, pstErr);
        if (DAO_ERR_OK != eRdRc)
        {
          dao_sv_free(&stMissing);
          dao_sv_free(&stReqGates);
          return eRdRc;
        }
      }
    }
    if ((DM_FALSE == bHasEv) && (DM_TRUE == bHasWv))
    {
      dao_role_et eRole = pstC->pstActor->eRole;
      if ((DM_TRUE == bIsStrict) &&
          ((DAO_ROLE_POST == eRole) || (DAO_ROLE_QC == eRole)) &&
          (DM_FALSE == dao__gate_waive_approved(pstC, pstArgs, pcG)))
      {
        (void)dao_err_set(
            pstErr, DAO_ERR_GATE,
            "STRICT_GATE_WAIVE_FORBIDDEN: post/qc role cannot unilaterally waive strict gate %s "
            "(provide real gate_evidence.%s or director/user waive_approval.%s)",
            pcG, pcG, pcG);
        dao_err_set_hint(pstErr,
                         "run real verification and pass gate_evidence, or request director/user "
                         "judgment approval");
        dao_sv_free(&stMissing);
        dao_sv_free(&stReqGates);
        return DAO_ERR_GATE;
      }
    }
    if ((DM_FALSE == bHasEv) && (DM_FALSE == bHasWv))
    {
      (void)dao_sv_push(&stMissing, pcG);
    }
  }
  if (stMissing.uLen > 0u)
  {
    dao_sb_st stList;
    dao_sb_init(&stList);
    for (uIdx = 0u; uIdx < stMissing.uLen; uIdx++)
    {
      if (uIdx > 0u)
      {
        (void)dao_sb_append(&stList, ", ");
      }
      (void)dao_sb_append(&stList, stMissing.ppcItems[uIdx]);
    }
    (void)dao_err_set(pstErr, DAO_ERR_GATE,
                      "GATE_EVIDENCE_MISSING: missing evidence.<gate> or waive.<gate> for: %s",
                      (NULL != stList.pcData) ? stList.pcData : "");
    dao_sb_free(&stList);
    dao_sv_free(&stMissing);
    dao_sv_free(&stReqGates);
    return DAO_ERR_GATE;
  }

  dao_sv_free(&stMissing);
  dao_sv_free(&stReqGates);
  return DAO_ERR_OK;
}

static bool_t dao__card_has_strict_gate(dm_in const dao_config_st *pstCfg,
                                        dm_in const dao_card_st *pstCard)
{
  size_t uG = 0u;

  if ((NULL == pstCfg) || (NULL == pstCard) || (0u == pstCfg->stGate.stStrictNoWaive.uLen))
  {
    return DM_FALSE;
  }
  for (uG = 0u; uG < pstCard->stGates.uLen; uG++)
  {
    if (DM_TRUE == dao_sv_contains(&pstCfg->stGate.stStrictNoWaive, pstCard->stGates.ppcItems[uG]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__gate_card_checklist_all_ticked(dm_in const dao_task_st *pstT,
                                                  dm_in const dao_json_st *pstArgs,
                                                  dm_in const dao_card_st *pstCard)
{
  size_t uReal = dao_sess_card_real_items(pstCard);
  size_t uIdx = 0u;

  if ((0u == uReal) || (NULL == pstT) || (NULL == pstCard))
  {
    return DM_FALSE;
  }
  if (DM_TRUE == pstT->bHasBackfill)
  {
    for (uIdx = 0u; uIdx < pstT->stBackfill.uChecklistLen; uIdx++)
    {
      const dao_card_marks_st *pstM = &pstT->stBackfill.pstChecklist[uIdx];
      if ((NULL != pstM->pcCardId) && (0 == strcmp(pstM->pcCardId, pstCard->pcId)))
      {
        return (pstM->uLen >= uReal) ? DM_TRUE : DM_FALSE;
      }
    }
    return DM_FALSE;
  }
  {
    const dao_json_st *pstChk = dao_json_obj_get(pstArgs, "checklist");
    const dao_json_st *pstCardVal = NULL;
    bool_t abBits[64];
    dao_error_st stIgn;
    size_t uTicked = 0u;
    if (NULL == pstChk)
    {
      pstChk = dao_json_obj_get(pstArgs, "marks");
    }
    if ((NULL == pstChk) || (DAO_JSON_OBJ != pstChk->eType))
    {
      return DM_FALSE;
    }
    pstCardVal = dao_json_obj_get(pstChk, pstCard->pcId);
    if (NULL == pstCardVal)
    {
      return DM_FALSE;
    }
    dao_err_clear(&stIgn);
    if (DAO_ERR_OK !=
        dao_gate_parse_marks_bits(pstCardVal, "checklist", pstCard->pcId, uReal, abBits, &stIgn))
    {
      return DM_FALSE;
    }
    for (uIdx = 0u; (uIdx < uReal) && (uIdx < 64u); uIdx++)
    {
      if (DM_TRUE == abBits[uIdx])
      {
        uTicked++;
      }
    }
    return (uTicked >= uReal) ? DM_TRUE : DM_FALSE;
  }
}

static bool_t dao__str_contains_ci(dm_in const char *pcHay, dm_in const char *pcNeedle);

static bool_t dao__is_ascii_alpha(dm_in unsigned char ucC)
{
  return (((ucC >= 'A') && (ucC <= 'Z')) || ((ucC >= 'a') && (ucC <= 'z'))) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__is_ascii_digit(dm_in unsigned char ucC)
{
  return ((ucC >= '0') && (ucC <= '9')) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__is_ascii_space(dm_in unsigned char ucC)
{
  return ((' ' == ucC) || ('\t' == ucC) || ('\r' == ucC) || ('\n' == ucC)) ? DM_TRUE : DM_FALSE;
}

static unsigned char dao__to_lower_ascii(dm_in unsigned char ucC)
{
  if ((ucC >= 'A') && (ucC <= 'Z'))
  {
    return (unsigned char)(ucC - 'A' + 'a');
  }
  return ucC;
}

/* R-2：前向否定窗口内所有 ASCII 否定词强制左边界校验 */
static bool_t dao__is_neg_left_blocked(dm_in unsigned char ucC)
{
  return ((DM_TRUE == dao__is_ascii_alpha(ucC)) || (DM_TRUE == dao__is_ascii_digit(ucC)) ||
          ('.' == ucC) || (':' == ucC) || ('=' == ucC) || ('_' == ucC) || ('-' == ucC))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__mem_eq_ci(dm_in const char *pcA, dm_in const char *pcB, dm_in size_t uLen)
{
  size_t uI = 0u;

  for (uI = 0u; uI < uLen; uI++)
  {
    if (dao__to_lower_ascii((unsigned char)pcA[uI]) != dao__to_lower_ascii((unsigned char)pcB[uI]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dao__gate_parse_coverage(dm_in const char *pcRaw, dm_out uint64 *pu64Done,
                                       dm_out uint64 *pu64Total)
{
  const char *pcP = pcRaw;
  uint64 u64Done = 0u;
  uint64 u64Total = 0u;
  const uint64 u64Max = (uint64)0xFFFFFFFFFFFFFFFFULL;
  bool_t bHasDone = DM_FALSE;
  bool_t bHasTotal = DM_FALSE;

  if ((NULL == pcRaw) || (NULL == pu64Done) || (NULL == pu64Total))
  {
    return DM_FALSE;
  }
  while (DM_TRUE == dao__is_ascii_space((unsigned char)*pcP))
  {
    pcP++;
  }
  while (DM_TRUE == dao__is_ascii_digit((unsigned char)*pcP))
  {
    uint64 u64D = (uint64)((unsigned char)*pcP - (unsigned char)'0');
    if (u64Done > ((u64Max - u64D) / 10u))
    {
      return DM_FALSE;
    }
    u64Done = u64Done * 10u + u64D;
    bHasDone = DM_TRUE;
    pcP++;
  }
  if ((DM_FALSE == bHasDone) || ('/' != *pcP))
  {
    return DM_FALSE;
  }
  pcP++;
  while (DM_TRUE == dao__is_ascii_digit((unsigned char)*pcP))
  {
    uint64 u64D = (uint64)((unsigned char)*pcP - (unsigned char)'0');
    if (u64Total > ((u64Max - u64D) / 10u))
    {
      return DM_FALSE;
    }
    u64Total = u64Total * 10u + u64D;
    bHasTotal = DM_TRUE;
    pcP++;
  }
  if (DM_FALSE == bHasTotal)
  {
    return DM_FALSE;
  }
  while (DM_TRUE == dao__is_ascii_space((unsigned char)*pcP))
  {
    pcP++;
  }
  if (('\0' != *pcP) || (0u == u64Total) || (u64Done > u64Total))
  {
    return DM_FALSE;
  }
  *pu64Done = u64Done;
  *pu64Total = u64Total;
  return DM_TRUE;
}

static bool_t dao__gate_parse_tier(dm_in const char *pcRaw, dm_out char *pcOut, dm_in size_t uOutSz)
{
  static const char *const s_apcAllowed[] = {"L1", "L2", "L3", "L3-script", "L3-live"};
  const char *pcStart = pcRaw;
  const char *pcEnd = NULL;
  size_t uLen = 0u;
  size_t uI = 0u;

  if ((NULL == pcRaw) || (NULL == pcOut) || (uOutSz < 10u))
  {
    return DM_FALSE;
  }
  while (DM_TRUE == dao__is_ascii_space((unsigned char)*pcStart))
  {
    pcStart++;
  }
  pcEnd = pcStart + strlen(pcStart);
  while ((pcEnd > pcStart) && (DM_TRUE == dao__is_ascii_space((unsigned char)pcEnd[-1])))
  {
    pcEnd--;
  }
  uLen = (size_t)(pcEnd - pcStart);
  for (uI = 0u; uI < (sizeof(s_apcAllowed) / sizeof(s_apcAllowed[0])); uI++)
  {
    size_t uALen = strlen(s_apcAllowed[uI]);
    if ((uLen == uALen) && ((uALen + 1u) <= uOutSz) &&
        (DM_TRUE == dao__mem_eq_ci(pcStart, s_apcAllowed[uI], uALen)))
    {
      (void)snprintf(pcOut, uOutSz, "%s", s_apcAllowed[uI]);
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__ev_has_l3_live_tag(dm_in const char *pcEv)
{
  static const char *const s_apcBracketTags[] = {
      "[L3]",
      "[L3:",
      "[L3-live]",
      "[L3-live:",
      "[L3-\xe5\xae\x9e\xe6\x99\xaf]",
      "[L3-\xe5\xae\x9e\xe6\x99\xaf:"};
  size_t uI = 0u;

  if (NULL == pcEv)
  {
    return DM_FALSE;
  }
  if (DM_TRUE == dao__str_contains_ci(pcEv, "real_device"))
  {
    return DM_TRUE;
  }
  for (uI = 0u; uI < (sizeof(s_apcBracketTags) / sizeof(s_apcBracketTags[0])); uI++)
  {
    if (DM_TRUE == dao__str_contains_ci(pcEv, s_apcBracketTags[uI]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__gate_parse_doubles(dm_in const char *pcRaw, dm_out char *pcOut,
                                      dm_in size_t uOutSz)
{
  static const char *const s_apcAllowed[] = {"none", "loopback", "mock", "partial"};
  const char *pcStart = pcRaw;
  const char *pcEnd = NULL;
  size_t uLen = 0u;
  size_t uI = 0u;

  if ((NULL == pcRaw) || (NULL == pcOut) || (uOutSz < 10u))
  {
    return DM_FALSE;
  }
  while (DM_TRUE == dao__is_ascii_space((unsigned char)*pcStart))
  {
    pcStart++;
  }
  pcEnd = pcStart + strlen(pcStart);
  while ((pcEnd > pcStart) && (DM_TRUE == dao__is_ascii_space((unsigned char)pcEnd[-1])))
  {
    pcEnd--;
  }
  uLen = (size_t)(pcEnd - pcStart);
  for (uI = 0u; uI < (sizeof(s_apcAllowed) / sizeof(s_apcAllowed[0])); uI++)
  {
    size_t uALen = strlen(s_apcAllowed[uI]);
    if ((uLen == uALen) && (DM_TRUE == dao__mem_eq_ci(pcStart, s_apcAllowed[uI], uALen)))
    {
      (void)snprintf(pcOut, uOutSz, "%s", s_apcAllowed[uI]);
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__gate_ev_tok_is_negated(dm_in const char *pcEv, dm_in size_t uLen,
                                          dm_in size_t uPos, dm_in size_t uEnd)
{
  static const char *const s_apcPreAscii[] = {"no ", "no-", "non-", "non ", "without ", "not "};
  static const char *const s_apcPreZh[] = {
      "\xe6\x97\xa0",         /* 无 */
      "\xe9\x9b\xb6",         /* 零 */
      "\xe9\x9d\x9e",         /* 非 */
      "\xe4\xb8\x8d\xe5\x90\xab", /* 不含 */
      "\xe6\x9c\xaa\xe7\x94\xa8", /* 未用 */
      "\xe7\xa6\x81\xe7\x94\xa8", /* 禁用 */
      "\xe6\x8e\x92\xe9\x99\xa4"  /* 排除 */
  };
  static const char *const s_apcPostZeroAscii[] = {"0 hits", "0 hit", "0 matches", "0 match",
                                                   "0 found", "0 occurrences"};
  static const char *const s_apcPostZeroZh[] = {
      "0 \xe5\x91\xbd\xe4\xb8\xad", /* 0 命中 */
      "0\xe5\x91\xbd\xe4\xb8\xad"   /* 0命中 */
  };
  static const char *const s_apcPostPureZh[] = {
      "\xe9\x9b\xb6\xe5\x91\xbd\xe4\xb8\xad", /* 零命中 */
      "\xe6\x97\xa0\xe5\x91\xbd\xe4\xb8\xad", /* 无命中 */
      "\xe6\x9c\xaa\xe5\x91\xbd\xe4\xb8\xad", /* 未命中 */
      "\xe5\xb7\xb2\xe6\xb8\x85\xe9\x9b\xb6"  /* 已清零 */
  };
  size_t uWinStart = (uPos > 16u) ? (uPos - 16u) : 0u;
  size_t uClauseStart = uWinStart;
  size_t uK = 0u;
  size_t uI = 0u;
  size_t uAfter = uEnd;
  size_t uAfterEnd = uEnd;

  /* 1. 前向否定窗口：至多回看 16 字节，遇 ';'/','/'\n'/'\r' 截断 */
  for (uK = uPos; uK > uWinStart; uK--)
  {
    unsigned char ucPrev = (unsigned char)pcEv[uK - 1u];
    if ((';' == ucPrev) || (',' == ucPrev) || ('\n' == ucPrev) || ('\r' == ucPrev))
    {
      uClauseStart = uK;
      break;
    }
  }

  /* 1a. R-2："0 " / "zero " 必须紧邻命中词左侧（中间仅允许空白/引号且至少含 1 空白），并过左边界 */
  {
    size_t uAdjEnd = uPos;
    bool_t bSawSpace = DM_FALSE;
    while (uAdjEnd > uClauseStart)
    {
      unsigned char ucC = (unsigned char)pcEv[uAdjEnd - 1u];
      if ((' ' == ucC) || ('\t' == ucC))
      {
        bSawSpace = DM_TRUE;
        uAdjEnd--;
      }
      else if (('\'' == ucC) || ('"' == ucC) || ('`' == ucC))
      {
        uAdjEnd--;
      }
      else
      {
        break;
      }
    }
    if (DM_TRUE == bSawSpace)
    {
      if ((uAdjEnd >= (uClauseStart + 1u)) && ('0' == pcEv[uAdjEnd - 1u]) &&
          ((1u == uAdjEnd) ||
           (DM_FALSE == dao__is_neg_left_blocked((unsigned char)pcEv[uAdjEnd - 2u]))))
      {
        return DM_TRUE;
      }
      if ((uAdjEnd >= (uClauseStart + 4u)) &&
          (DM_TRUE == dao__mem_eq_ci(&pcEv[uAdjEnd - 4u], "zero", 4u)) &&
          ((4u == uAdjEnd) ||
           (DM_FALSE == dao__is_neg_left_blocked((unsigned char)pcEv[uAdjEnd - 5u]))))
      {
        return DM_TRUE;
      }
    }
  }

  /* 1b. R-2：前向窗口内其余 ASCII 否定词强制左边界校验 */
  for (uK = uClauseStart; uK < uPos; uK++)
  {
    if ((uK > 0u) && (DM_TRUE == dao__is_neg_left_blocked((unsigned char)pcEv[uK - 1u])))
    {
      continue;
    }
    for (uI = 0u; uI < (sizeof(s_apcPreAscii) / sizeof(s_apcPreAscii[0])); uI++)
    {
      size_t uNLen = strlen(s_apcPreAscii[uI]);
      if (((uK + uNLen) <= uPos) && (DM_TRUE == dao__mem_eq_ci(&pcEv[uK], s_apcPreAscii[uI], uNLen)))
      {
        return DM_TRUE;
      }
    }
  }

  /* 1c. 前向窗口内中文否定词 */
  for (uK = uClauseStart; uK < uPos; uK++)
  {
    for (uI = 0u; uI < (sizeof(s_apcPreZh) / sizeof(s_apcPreZh[0])); uI++)
    {
      size_t uNLen = strlen(s_apcPreZh[uI]);
      if (((uK + uNLen) <= uPos) && (0 == memcmp(&pcEv[uK], s_apcPreZh[uI], uNLen)))
      {
        return DM_TRUE;
      }
    }
  }

  /* 2. 后向紧邻赋值零：跳过至多 1 个空格，精确匹配 =0 / :0 / =none / =false */
  if ((uAfter < uLen) && (' ' == pcEv[uAfter]))
  {
    uAfter++;
  }
  if (((uAfter + 2u) <= uLen) && (('=' == pcEv[uAfter]) || (':' == pcEv[uAfter])) &&
      ('0' == pcEv[uAfter + 1u]))
  {
    if (((uAfter + 2u) == uLen) ||
        ((DM_FALSE == dao__is_ascii_digit((unsigned char)pcEv[uAfter + 2u])) &&
         ('.' != pcEv[uAfter + 2u])))
    {
      return DM_TRUE;
    }
  }
  if (((uAfter + 5u) <= uLen) && (DM_TRUE == dao__mem_eq_ci(&pcEv[uAfter], "=none", 5u)) &&
      (((uAfter + 5u) == uLen) ||
       (DM_FALSE == dao__is_ascii_alpha((unsigned char)pcEv[uAfter + 5u]))))
  {
    return DM_TRUE;
  }
  if (((uAfter + 6u) <= uLen) && (DM_TRUE == dao__mem_eq_ci(&pcEv[uAfter], "=false", 6u)) &&
      (((uAfter + 6u) == uLen) ||
       (DM_FALSE == dao__is_ascii_alpha((unsigned char)pcEv[uAfter + 6u]))))
  {
    return DM_TRUE;
  }

  /* 3. 同子句零命中扫描结果：uEnd 往后至多 32 字节且遇 ';'/换行截断 */
  while ((uAfterEnd < uLen) && ((uAfterEnd - uEnd) < 32u))
  {
    unsigned char ucNext = (unsigned char)pcEv[uAfterEnd];
    if ((';' == ucNext) || ('\n' == ucNext) || ('\r' == ucNext))
    {
      break;
    }
    uAfterEnd++;
  }
  for (uK = uEnd; uK < uAfterEnd; uK++)
  {
    bool_t bLeftOk =
        ((0u == uK) || (DM_FALSE == dao__is_neg_left_blocked((unsigned char)pcEv[uK - 1u])))
            ? DM_TRUE
            : DM_FALSE;
    if (DM_TRUE == bLeftOk)
    {
      for (uI = 0u; uI < (sizeof(s_apcPostZeroAscii) / sizeof(s_apcPostZeroAscii[0])); uI++)
      {
        size_t uNLen = strlen(s_apcPostZeroAscii[uI]);
        if (((uK + uNLen) <= uAfterEnd) &&
            (DM_TRUE == dao__mem_eq_ci(&pcEv[uK], s_apcPostZeroAscii[uI], uNLen)) &&
            (((uK + uNLen) == uLen) ||
             (DM_FALSE == dao__is_ascii_alpha((unsigned char)pcEv[uK + uNLen]))))
        {
          return DM_TRUE;
        }
      }
      for (uI = 0u; uI < (sizeof(s_apcPostZeroZh) / sizeof(s_apcPostZeroZh[0])); uI++)
      {
        size_t uNLen = strlen(s_apcPostZeroZh[uI]);
        if (((uK + uNLen) <= uAfterEnd) && (0 == memcmp(&pcEv[uK], s_apcPostZeroZh[uI], uNLen)))
        {
          return DM_TRUE;
        }
      }
    }
    for (uI = 0u; uI < (sizeof(s_apcPostPureZh) / sizeof(s_apcPostPureZh[0])); uI++)
    {
      size_t uNLen = strlen(s_apcPostPureZh[uI]);
      if (((uK + uNLen) <= uAfterEnd) && (0 == memcmp(&pcEv[uK], s_apcPostPureZh[uI], uNLen)))
      {
        return DM_TRUE;
      }
    }
  }
  return DM_FALSE;
}

static bool_t dao__gate_ev_find_loopback_tok(dm_in const char *pcEv,
                                             dm_out const char **ppcHitTok)
{
  static const char *const s_apcAsciiToks[] = {"localhost", "loopback", "mock", "stub", "fake"};
  static const char *const s_apcZhToks[] = {
      "\xe5\x9b\x9e\xe7\x8e\xaf", /* 回环 */
      "\xe6\xa8\xa1\xe6\x8b\x9f"  /* 模拟 */
  };
  size_t uLen = 0u;
  size_t uPos = 0u;

  if ((NULL == pcEv) || ('\0' == pcEv[0]))
  {
    return DM_FALSE;
  }
  uLen = strlen(pcEv);
  for (uPos = 0u; uPos < uLen; uPos++)
  {
    const char *pcHit = NULL;
    size_t uHitLen = 0u;
    size_t uI = 0u;

    /* IP 字面量 127.0.0.1（两侧非数字且非 '.'） */
    if (((uPos + 9u) <= uLen) && (0 == memcmp(&pcEv[uPos], "127.0.0.1", 9u)))
    {
      bool_t bLeftOk =
          ((0u == uPos) || ((DM_FALSE == dao__is_ascii_digit((unsigned char)pcEv[uPos - 1u])) &&
                            ('.' != pcEv[uPos - 1u])))
              ? DM_TRUE
              : DM_FALSE;
      bool_t bRightOk =
          (((uPos + 9u) == uLen) ||
           ((DM_FALSE == dao__is_ascii_digit((unsigned char)pcEv[uPos + 9u])) &&
            ('.' != pcEv[uPos + 9u])))
              ? DM_TRUE
              : DM_FALSE;
      if ((DM_TRUE == bLeftOk) && (DM_TRUE == bRightOk))
      {
        pcHit = "127.0.0.1";
        uHitLen = 9u;
      }
    }

    /* ASCII 词（不区分大小写，两侧非 ASCII 字母） */
    if (NULL == pcHit)
    {
      bool_t bLeftOk =
          ((0u == uPos) || (DM_FALSE == dao__is_ascii_alpha((unsigned char)pcEv[uPos - 1u])))
              ? DM_TRUE
              : DM_FALSE;
      if (DM_TRUE == bLeftOk)
      {
        for (uI = 0u; uI < (sizeof(s_apcAsciiToks) / sizeof(s_apcAsciiToks[0])); uI++)
        {
          size_t uTLen = strlen(s_apcAsciiToks[uI]);
          if (((uPos + uTLen) <= uLen) &&
              (DM_TRUE == dao__mem_eq_ci(&pcEv[uPos], s_apcAsciiToks[uI], uTLen)) &&
              (((uPos + uTLen) == uLen) ||
               (DM_FALSE == dao__is_ascii_alpha((unsigned char)pcEv[uPos + uTLen]))))
          {
            pcHit = s_apcAsciiToks[uI];
            uHitLen = uTLen;
            break;
          }
        }
      }
    }

    /* 中文 UTF-8 词 */
    if (NULL == pcHit)
    {
      for (uI = 0u; uI < (sizeof(s_apcZhToks) / sizeof(s_apcZhToks[0])); uI++)
      {
        size_t uTLen = strlen(s_apcZhToks[uI]);
        if (((uPos + uTLen) <= uLen) && (0 == memcmp(&pcEv[uPos], s_apcZhToks[uI], uTLen)))
        {
          pcHit = s_apcZhToks[uI];
          uHitLen = uTLen;
          break;
        }
      }
    }

    if (NULL != pcHit)
    {
      if (DM_FALSE == dao__gate_ev_tok_is_negated(pcEv, uLen, uPos, uPos + uHitLen))
      {
        if (NULL != ppcHitTok)
        {
          *ppcHitTok = pcHit;
        }
        return DM_TRUE;
      }
      uPos += (uHitLen - 1u);
    }
  }
  return DM_FALSE;
}

dao_err_code_et dao_gate_check_finish_hard_consistency(dm_in const dao_call_ctx_st *pstC,
                                                       dm_in const dao_task_st *pstT,
                                                       dm_in const dao_json_st *pstArgs,
                                                       dm_io dao_finish_gates_st *pstGates,
                                                       dm_in const dao_sv_st *pstOutPaths,
                                                       dm_out dao_error_st *pstErr)
{
  const char *pcAch = NULL;
  int iEff = 0;
  double dExit = 0.0;
  size_t uTotalSteps = 0u;
  size_t uIdx = 0u;
  bool_t bClaimsFull = DM_FALSE;
  bool_t bTaskHasStrict = DM_FALSE;

  if ((NULL == pstC) || (NULL == pstT) || (NULL == pstArgs) || (NULL == pstGates))
  {
    return DAO_ERR_OK;
  }

  /* 统一解析 achieved/effect/bClaimsFull（涵盖 backfill、单步、--quick 与固定流 exit_code） */
  if (DM_TRUE == pstT->bHasBackfill)
  {
    pcAch = pstT->stBackfill.pcAchieved;
    iEff = (int)pstT->stBackfill.u8Effect;
  }
  else
  {
    double dEff = 0.0;
    bool_t bHasEff = dao_arg_f64(pstArgs, "effect", &dEff);
    bool_t bQuick =
        ((DAO_TASK_FIXED == pstT->eKind) && (DM_TRUE == dao_arg_bool(pstArgs, "quick")) &&
         (NULL == dao_json_obj_get(pstArgs, "problem")) &&
         (NULL == dao_json_obj_get(pstArgs, "problems")))
            ? DM_TRUE
            : DM_FALSE;
    pcAch = dao_arg_opt_str(pstArgs, "achieved");
    if (DM_TRUE == bHasEff)
    {
      iEff = (int)dEff;
    }
    if (DM_TRUE == bQuick)
    {
      if (NULL == pcAch)
      {
        pcAch = "\xe8\xbe\xbe\xe5\x88\xb0";
      }
      if (DM_FALSE == bHasEff)
      {
        iEff = 5;
      }
    }
    else if ((DAO_TASK_FIXED == pstT->eKind) && (NULL == pcAch) &&
             (DM_TRUE == dao_arg_f64(pstArgs, "exit_code", &dExit)))
    {
      pcAch = (0.0 == dExit) ? "\xe8\xbe\xbe\xe5\x88\xb0" : "\xe6\xb2\xa1\xe8\xbe\xbe\xe5\x88\xb0";
      iEff = (0.0 == dExit) ? 5 : 2;
    }
  }
  bClaimsFull = (((NULL != pcAch) && (0 == strcmp(pcAch, "\xe8\xbe\xbe\xe5\x88\xb0"))) ||
                 (iEff >= 5))
                    ? DM_TRUE
                    : DM_FALSE;

  /* 1. FINISH_CONTRADICTORY_EXIT：自报达到+满分5 但 exit_code != 0 -> 硬拦 */
  if ((NULL != pcAch) && (0 == strcmp(pcAch, "\xe8\xbe\xbe\xe5\x88\xb0")) && (5 == iEff) &&
      (DM_TRUE == dao_arg_f64(pstArgs, "exit_code", &dExit)) && (0 != (int)dExit))
  {
    return dao_err_set(
        pstErr, DAO_ERR_GATE,
        "FINISH_CONTRADICTORY_EXIT: claimed achieved=\xe8\xbe\xbe\xe5\x88\xb0 & effect=5 "
        "but exit_code=%d",
        (int)dExit);
  }

  /* DAO-054 全流前置校验（早于 strict_no_waive 早退）：coverage / tier / doubles 格式与分母硬拦 */
  {
    const dao_json_st *pstCovNode = dao_json_obj_get(pstArgs, "coverage");
    const dao_json_st *pstTierNode = dao_json_obj_get(pstArgs, "tier");
    const dao_json_st *pstDblNode = dao_json_obj_get(pstArgs, "doubles");

    if ((NULL != pstCovNode) && (DAO_JSON_NULL != pstCovNode->eType))
    {
      uint64 u64Done = 0u;
      uint64 u64Total = 0u;
      if ((DAO_JSON_STR != pstCovNode->eType) || (NULL == pstCovNode->u.pcStr))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS,
                           "coverage must be a string in '<done>/<total>' format");
      }
      if (DM_FALSE == dao__gate_parse_coverage(pstCovNode->u.pcStr, &u64Done, &u64Total))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS,
                           "invalid coverage '%s' (expected '<done>/<total>' with total>0 and "
                           "done<=total)",
                           pstCovNode->u.pcStr);
      }
      (void)snprintf(pstGates->acCoverage, sizeof(pstGates->acCoverage), "%llu/%llu",
                     (unsigned long long)u64Done, (unsigned long long)u64Total);
      if ((u64Done < u64Total) && (DM_TRUE == bClaimsFull))
      {
        uint64 u64Rem = u64Total - u64Done;
        char acHint[256];
        (void)dao_err_set(
            pstErr, DAO_ERR_GATE,
            "FINISH_COVERAGE_INCOMPLETE: coverage %llu/%llu (%llu remaining) cannot claim "
            "achieved=\xe8\xbe\xbe\xe5\x88\xb0 or effect>=5; downgrade "
            "achieved=\xe9\x83\xa8\xe5\x88\x86 (effect<=4) and list remaining items",
            (unsigned long long)u64Done, (unsigned long long)u64Total,
            (unsigned long long)u64Rem);
        (void)snprintf(acHint, sizeof(acHint),
                       "set achieved=\xe9\x83\xa8\xe5\x88\x86, effect<=4 and list remaining items, "
                       "or complete all %llu/%llu items before claiming full completion",
                       (unsigned long long)u64Total, (unsigned long long)u64Total);
        dao_err_set_hint(pstErr, acHint);
        return DAO_ERR_GATE;
      }
    }

    if ((NULL != pstTierNode) && (DAO_JSON_NULL != pstTierNode->eType))
    {
      if ((DAO_JSON_STR != pstTierNode->eType) || (NULL == pstTierNode->u.pcStr))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS,
                           "tier must be a string (expected L1|L2|L3|L3-script|L3-live)");
      }
      if (DM_FALSE ==
          dao__gate_parse_tier(pstTierNode->u.pcStr, pstGates->acTier, sizeof(pstGates->acTier)))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS,
                           "invalid tier '%s' (expected L1|L2|L3|L3-script|L3-live)",
                           pstTierNode->u.pcStr);
      }
    }

    if ((NULL != pstDblNode) && (DAO_JSON_NULL != pstDblNode->eType))
    {
      if ((DAO_JSON_STR != pstDblNode->eType) || (NULL == pstDblNode->u.pcStr))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS,
                           "doubles must be a string (expected none|loopback|mock|partial)");
      }
      if (DM_FALSE == dao__gate_parse_doubles(pstDblNode->u.pcStr, pstGates->acDoubles,
                                              sizeof(pstGates->acDoubles)))
      {
        return dao_err_set(pstErr, DAO_ERR_ARGS,
                           "invalid doubles '%s' (expected none|loopback|mock|partial)",
                           pstDblNode->u.pcStr);
      }
    }
  }

  if ((NULL == pstC->pstCfg) || (0u == pstC->pstCfg->stGate.stStrictNoWaive.uLen))
  {
    return DAO_ERR_OK;
  }

  /* 2 & 3. 命中 strict_no_waive 的选中卡：checklist 冲突 + 未看先选硬拦 */
  uTotalSteps = pstT->uStepsLen + pstT->uSideLen;
  {
    dao_kvlist_st stChainFixedMap;
    bool_t bLoadedChainFixed = DM_FALSE;

    dao_kv_init(&stChainFixedMap);
    for (uIdx = 0u; uIdx < uTotalSteps; uIdx++)
    {
      const dao_step_st *pstS = (uIdx < pstT->uStepsLen) ? &pstT->pstSteps[uIdx]
                                                         : &pstT->pstSide[uIdx - pstT->uStepsLen];
      const dao_card_st *pstCard = NULL;
      size_t uG = 0u;
      if ((DAO_STEP_SELECTED != pstS->eHow) || (NULL == pstS->pcCard))
      {
        continue;
      }
      pstCard = dao_lib_get(pstC->pstLib, pstS->pcCard);
      if ((NULL == pstCard) || (DM_FALSE == dao__card_has_strict_gate(pstC->pstCfg, pstCard)))
      {
        continue;
      }
      bTaskHasStrict = DM_TRUE;

      /* 2. FINISH_STRICT_CHECKLIST_CONFLICT */
      if (DM_TRUE == dao__gate_card_checklist_all_ticked(pstT, pstArgs, pstCard))
      {
        for (uG = 0u; uG < pstCard->stGates.uLen; uG++)
        {
          const char *pcGate = pstCard->stGates.ppcItems[uG];
          if (DM_FALSE == dao_sv_contains(&pstC->pstCfg->stGate.stStrictNoWaive, pcGate))
          {
            continue;
          }
          if ((DM_TRUE == dao__gate_text_ok(dao_kv_get(&pstGates->stWaive, pcGate))) ||
              (DM_FALSE == dao__gate_text_ok(dao_kv_get(&pstGates->stEvidence, pcGate))))
          {
            dao_kv_free(&stChainFixedMap);
            return dao_err_set(
                pstErr, DAO_ERR_GATE,
                "FINISH_STRICT_CHECKLIST_CONFLICT: card %s checklist 100%% ticked "
                "but strict gate %s was waived or lacks evidence",
                pstCard->pcId, pcGate);
          }
        }
      }

      /* 3. FINISH_STRICT_UNVIEWED_CARD（排除 auto / reused_from / via_chain_fixed） */
      if ((NULL == pstS->pcAutoBy) && (NULL == pstS->pcReusedFrom) &&
          (DM_FALSE == dao_sv_contains(&pstT->stViewedCards, pstS->pcCard)))
      {
        bool_t bExemptFixedChain = DM_FALSE;
        if (DAO_MODE_FIXED == pstCard->eMode)
        {
          const char *pcFlag = NULL;
          if ((DM_FALSE == bLoadedChainFixed) && (NULL != pstC->pstStore))
          {
            dao_probe_load_chain_fixed_map(pstC->pstStore, pstT->pcId, &stChainFixedMap);
            bLoadedChainFixed = DM_TRUE;
          }
          pcFlag = dao_kv_get(&stChainFixedMap, pstS->pcCard);
          if ((NULL != pcFlag) && (0 == strcmp(pcFlag, "1")))
          {
            bExemptFixedChain = DM_TRUE;
          }
        }
        if (DM_FALSE == bExemptFixedChain)
        {
          dao_kv_free(&stChainFixedMap);
          return dao_err_set(
              pstErr, DAO_ERR_GATE,
              "FINISH_STRICT_UNVIEWED_CARD: card %s with strict gate was selected "
              "without dao_view (run: dao view id=%s task=%s)",
              pstS->pcCard, pstS->pcCard, pstT->pcId);
        }
      }
    }
    dao_kv_free(&stChainFixedMap);
  }

  /* 4. FINISH_STRICT_OUTPUT_MISSING：严门禁任务显式声明 outputs 在有效 cwd 下须真实存在 */
  if ((DM_TRUE == bTaskHasStrict) && (NULL != pstOutPaths) && (pstOutPaths->uLen > 0u))
  {
    const char *pcWorkCwd = dao_arg_opt_str(pstArgs, "work_cwd");
    bool_t bHasValidCwd = DM_FALSE;
    dao_sb_st stCwd;
    dao_sb_init(&stCwd);
    if ((NULL != pcWorkCwd) && (DM_TRUE == dao_plat_path_is_dir(pcWorkCwd)))
    {
      bHasValidCwd = DM_TRUE;
    }
    else if ((DAO_ERR_OK == dao_plat_path_getcwd(&stCwd)) && (stCwd.uLen > 0u) &&
             (DM_TRUE == dao_plat_path_is_dir(stCwd.pcData)))
    {
      bHasValidCwd = DM_TRUE;
    }
    dao_sb_free(&stCwd);
    if (DM_TRUE == bHasValidCwd)
    {
      for (uIdx = 0u; uIdx < pstOutPaths->uLen; uIdx++)
      {
        const char *pcOut = pstOutPaths->ppcItems[uIdx];
        dao_sb_st stAbs;
        bool_t bEx = DM_FALSE;
        dao_sb_init(&stAbs);
        (void)dao_cctx_resolve(pstC, pcOut, &stAbs);
        bEx = (stAbs.uLen > 0u) ? dao_plat_path_is_file(stAbs.pcData) : DM_FALSE;
        if ((DM_FALSE == bEx) && (NULL != pcWorkCwd) && (DM_TRUE == dao_plat_path_is_dir(pcWorkCwd)))
        {
          dao_sb_clear(&stAbs);
          (void)dao_plat_path_join(&stAbs, pcWorkCwd, pcOut);
          bEx = (stAbs.uLen > 0u) ? dao_plat_path_is_file(stAbs.pcData) : DM_FALSE;
        }
        dao_sb_free(&stAbs);
        if (DM_FALSE == bEx)
        {
          return dao_err_set(
              pstErr, DAO_ERR_GATE,
              "FINISH_STRICT_OUTPUT_MISSING: strict gate task output file does not exist: %s",
              pcOut);
        }
      }
    }
  }

  /* 5. DAO-054/058 硬拦 2：FINISH_TIER_MISMATCH（严门禁任务报达到/满分5 但声明 L1/L2/L3-script 或非 none 替身） */
  if ((DM_TRUE == bTaskHasStrict) && (DM_TRUE == bClaimsFull))
  {
    bool_t bBadTier = ((0 == strcmp(pstGates->acTier, "L1")) ||
                       (0 == strcmp(pstGates->acTier, "L2")) ||
                       (0 == strcmp(pstGates->acTier, "L3-script")))
                          ? DM_TRUE
                          : DM_FALSE;
    bool_t bBadDoubles =
        (('\0' != pstGates->acDoubles[0]) && (0 != strcmp(pstGates->acDoubles, "none")))
            ? DM_TRUE
            : DM_FALSE;
    if ((DM_TRUE == bBadTier) || (DM_TRUE == bBadDoubles))
    {
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "FINISH_TIER_MISMATCH: strict gate task with tier=%s doubles=%s cannot claim "
          "achieved=\xe8\xbe\xbe\xe5\x88\xb0 or effect>=5 (require L3/L3-live + doubles=none, "
          "or downgrade achieved=\xe9\x83\xa8\xe5\x88\x86 (effect<=4) for pending real-device "
          "acceptance / BLOCKED_HW)",
          ('\0' != pstGates->acTier[0]) ? pstGates->acTier : "<unspecified>",
          ('\0' != pstGates->acDoubles[0]) ? pstGates->acDoubles : "<unspecified>");
      dao_err_set_hint(
          pstErr,
          "run real-device verification with tier=L3 or tier=L3-live and doubles=none, or "
          "downgrade achieved=\xe9\x83\xa8\xe5\x88\x86 (effect<=4) to mark pending real-device "
          "acceptance / BLOCKED_HW");
      return DAO_ERR_GATE;
    }
  }

  /* 6. DAO-054 硬拦 3：FINISH_LOOPBACK_IN_REAL_GATE（R-1 仅经审批放行 + R-2 左边界与紧邻消歧） */
  if ((DM_TRUE == bTaskHasStrict) && (DM_TRUE == bClaimsFull))
  {
    for (uIdx = 0u; uIdx < uTotalSteps; uIdx++)
    {
      const dao_step_st *pstS = (uIdx < pstT->uStepsLen) ? &pstT->pstSteps[uIdx]
                                                         : &pstT->pstSide[uIdx - pstT->uStepsLen];
      const dao_card_st *pstCard = NULL;
      size_t uG = 0u;
      if ((DAO_STEP_SELECTED != pstS->eHow) || (NULL == pstS->pcCard))
      {
        continue;
      }
      pstCard = dao_lib_get(pstC->pstLib, pstS->pcCard);
      if (NULL == pstCard)
      {
        continue;
      }
      for (uG = 0u; uG < pstCard->stGates.uLen; uG++)
      {
        const char *pcGate = pstCard->stGates.ppcItems[uG];
        const char *pcEv = NULL;
        const char *pcHitTok = NULL;
        if (DM_FALSE == dao_sv_contains(&pstC->pstCfg->stGate.stStrictNoWaive, pcGate))
        {
          continue;
        }
        /* R-1：仅当存在总监/用户正式审批的 waive_approval 才允许跳过回环检查 */
        if (DM_TRUE == dao__gate_waive_approved(pstC, pstArgs, pcGate))
        {
          continue;
        }
        pcEv = dao_kv_get(&pstGates->stEvidence, pcGate);
        if (DM_FALSE == dao__gate_text_ok(pcEv))
        {
          continue;
        }
        if (DM_TRUE == dao__ev_has_l3_live_tag(pcEv))
        {
          continue;
        }
        if (DM_TRUE == dao__gate_ev_find_loopback_tok(pcEv, &pcHitTok))
        {
          (void)dao_err_set(
              pstErr, DAO_ERR_GATE,
              "FINISH_LOOPBACK_IN_REAL_GATE: strict gate %s evidence mentions loopback/double "
              "token '%s' without [L3]/[L3-live]/real_device declaration while claiming "
              "achieved=\xe8\xbe\xbe\xe5\x88\xb0",
              pcGate, (NULL != pcHitTok) ? pcHitTok : "loopback");
          dao_err_set_hint(
              pstErr,
              "run real-device verification (mark [L3] / [L3-live] / real_device), request "
              "waive_approval, or downgrade achieved=\xe9\x83\xa8\xe5\x88\x86 (effect<=4)");
          return DAO_ERR_GATE;
        }
      }
    }
  }
  return DAO_ERR_OK;
}

static bool_t dao__str_contains_ci(dm_in const char *pcHay, dm_in const char *pcNeedle)
{
  size_t uHayLen = 0u;
  size_t uNLen = 0u;
  size_t uI = 0u;
  size_t uJ = 0u;

  if ((NULL == pcHay) || (NULL == pcNeedle) || ('\0' == pcNeedle[0]))
  {
    return DM_FALSE;
  }
  uHayLen = strlen(pcHay);
  uNLen = strlen(pcNeedle);
  if (uHayLen < uNLen)
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI <= (uHayLen - uNLen); uI++)
  {
    bool_t bMatch = DM_TRUE;
    for (uJ = 0u; uJ < uNLen; uJ++)
    {
      unsigned char ucA = (unsigned char)pcHay[uI + uJ];
      unsigned char ucB = (unsigned char)pcNeedle[uJ];
      if ((ucA >= 'A') && (ucA <= 'Z'))
      {
        ucA = (unsigned char)(ucA - 'A' + 'a');
      }
      if ((ucB >= 'A') && (ucB <= 'Z'))
      {
        ucB = (unsigned char)(ucB - 'A' + 'a');
      }
      if (ucA != ucB)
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

static bool_t dao__is_main_actor_name(dm_in const char *pcName)
{
  if ((NULL == pcName) || ('\0' == pcName[0]))
  {
    return DM_FALSE;
  }
  /* M-1: 在检 主控/总监/coordinator/main 之前，先豁免中英文纵向领域架构师/主创/工头
   * （同时根治英文 "domain" 含子串 "main" 触发 ROLE_DRIFT 的误报） */
  if ((NULL != strstr(pcName, "\xe5\xb7\xa5\xe5\xa4\xb4")) ||
      (NULL != strstr(pcName, "\xe6\x9e\xb6\xe6\x9e\x84")) ||
      (NULL != strstr(pcName, "\xe4\xb8\xbb\xe5\x88\x9b")) ||
      (NULL != strstr(pcName, "\xe9\xa2\x86\xe5\x9f\x9f")) ||
      (DM_TRUE == dao__str_contains_ci(pcName, "foreman")) ||
      (DM_TRUE == dao__str_contains_ci(pcName, "architect")) ||
      (DM_TRUE == dao__str_contains_ci(pcName, "domain")))
  {
    return DM_FALSE;
  }
  /* 含“主控”或“总监”或 coordinator / main（不区分大小写） */
  if ((NULL != strstr(pcName, "\xe4\xb8\xbb\xe6\x8e\xa7")) ||
      (NULL != strstr(pcName, "\xe6\x80\xbb\xe7\x9b\x91")) ||
      (DM_TRUE == dao__str_contains_ci(pcName, "coordinator")) ||
      (DM_TRUE == dao__str_contains_ci(pcName, "main")))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static size_t dao__count_actor_open_tasks(dm_in const dao_state_st *pstSt,
                                          dm_in const char *pcActorName)
{
  size_t uI = 0u;
  size_t uOpen = 0u;

  if ((NULL == pstSt) || (NULL == pcActorName) || ('\0' == pcActorName[0]))
  {
    return 0u;
  }
  for (uI = 0u; uI < pstSt->uTasksLen; uI++)
  {
    const dao_task_st *pstT = &pstSt->pstTasks[uI];
    bool_t bOwn = DM_FALSE;
    if ((DM_TRUE == pstT->bHasFinish) || (NULL != pstT->pcAbandoned))
    {
      continue;
    }
    if ((NULL != pstT->pcPost) && (0 == strcmp(pstT->pcPost, pcActorName)))
    {
      bOwn = DM_TRUE;
    }
    else if ((NULL != pstT->stActor.pcName) && (0 == strcmp(pstT->stActor.pcName, pcActorName)))
    {
      bOwn = DM_TRUE;
    }
    if (DM_TRUE == bOwn)
    {
      uOpen++;
    }
  }
  return uOpen;
}

static void dao__append_role_drift_warn(dm_io dao_json_st *pstOut, dm_in const char *pcReason)
{
  static const char s_acPrefix[] =
      "[ROLE_DRIFT: MAIN_ACTING_AS_FOREMAN] "
      "\xe6\xa3\x80\xe6\xb5\x8b\xe5\x88\xb0\xe4\xb8\xbb\xe6\x8e\xa7\xe5\x85\xbc\xe4\xbb\xbb"
      "\xe5\xa4\xa7\xe5\xb7\xa5\xe5\xa4\xb4/\xe4\xb8\x80\xe7\xba\xbf\xe6\x96\xbd\xe5\xb7\xa5"
      "\xef\xbc\x8c\xe8\xaf\xb7\xe6\xb4\xbe\xe7\x8b\xac\xe7\xab\x8b\xe7\xba\xb5\xe5\x90\x91"
      "\xe9\xa2\x86\xe5\x9f\x9f\xe6\x9e\xb6\xe6\x9e\x84\xe5\xb8\x88/\xe4\xb8\xbb\xe5\x88\x9b"
      "\xef\xbc\x88\xe5\xa6\x82 --name \xe6\x9e\xb6\xe6\x9e\x84\xc2\xb7<\xe9\xa2\x86\xe5\x9f\x9f> "
      "\xe6\x88\x96 --name \xe9\xa2\x86\xe5\x9f\x9f\xc2\xb7<\xe9\xa2\x86\xe5\x9f\x9f>\xef\xbc\x89"
      "\xe7\x9b\xb4\xe7\xae\xa1\xe6\x9c\xac\xe5\x9f\x9f\xe6\x83\xb3+\xe5\x81\x9a\xe5\xb9\xb6"
      "\xe6\x8e\xa5\xe7\xae\xa1\xe6\x96\xbd\xe5\xb7\xa5";
  dao_sb_st stMsg;
  dao_json_st *pstWarnArr = NULL;

  if (NULL == pstOut)
  {
    return;
  }
  dao_sb_init(&stMsg);
  if ((NULL != pcReason) && ('\0' != pcReason[0]))
  {
    (void)dao_sb_appendf(&stMsg, "%s (%s)", s_acPrefix, pcReason);
  }
  else
  {
    (void)dao_sb_append(&stMsg, s_acPrefix);
  }
  dao_jset_str(pstOut, "role_drift_warning", stMsg.pcData);
  pstWarnArr = (dao_json_st *)dao_json_obj_get(pstOut, "warnings");
  if ((NULL == pstWarnArr) || (DAO_JSON_ARR != pstWarnArr->eType))
  {
    pstWarnArr = dao_json_new_arr();
    (void)dao_json_obj_set(pstOut, "warnings", pstWarnArr);
  }
  if (NULL != pstWarnArr)
  {
    (void)dao_json_arr_push(pstWarnArr, dao_json_new_str(stMsg.pcData));
  }
  dao_sb_free(&stMsg);
  return;
}

#define DAO_ACTIVE_REDLINE_MAX 10u

/* M-2: 在 start-task 时向全岗位自动倒序注入最新 10 条未撤回全局红线（单条 quote 永不截断；0 条不输出） */
static void dao__attach_active_global_redlines(dm_in const dao_call_ctx_st *pstC,
                                               dm_io dao_json_st *pstOut)
{
  size_t uIdx = 0u;
  size_t uTotal = 0u;
  size_t uEmitted = 0u;
  dao_json_st *pstArr = NULL;

  if ((NULL == pstC) || (NULL == pstOut) || (NULL == pstC->pstState) ||
      (NULL == pstC->pstState->pstSettled) || (0u == pstC->pstState->uSettledLen))
  {
    return;
  }
  for (uIdx = pstC->pstState->uSettledLen; uIdx > 0u; uIdx--)
  {
    const dao_settled_st *pstS = &pstC->pstState->pstSettled[uIdx - 1u];
    if (NULL != pstS->pcRevoked)
    {
      continue;
    }
    if ((NULL == pstS->pcScope) || (0 != strcmp(pstS->pcScope, "\xe5\x85\xa8\xe5\xb1\x80")))
    {
      continue;
    }
    uTotal++;
    if (uEmitted < DAO_ACTIVE_REDLINE_MAX)
    {
      dao_json_st *pstRow = dao_json_new_obj();
      if (NULL == pstArr)
      {
        pstArr = dao_json_new_arr();
      }
      if ((NULL != pstRow) && (NULL != pstArr))
      {
        dao_jset_str(pstRow, "id", (NULL != pstS->pcId) ? pstS->pcId : "");
        dao_jset_str(pstRow, "date", (NULL != pstS->pcDate) ? pstS->pcDate : "");
        dao_jset_str(pstRow, "scope", pstS->pcScope);
        dao_jset_str(pstRow, "quote", (NULL != pstS->pcQuote) ? pstS->pcQuote : "");
        dao_jset_str(pstRow, "content", (NULL != pstS->pcContent) ? pstS->pcContent : "");
        (void)dao_json_arr_push(pstArr, pstRow);
        uEmitted++;
      }
      else if (NULL != pstRow)
      {
        dao_json_free(pstRow);
      }
    }
  }
  if ((uTotal > 0u) && (NULL != pstArr))
  {
    (void)dao_json_obj_set(pstOut, "active_redlines", pstArr);
    dao_jset_int(pstOut, "redline_total", (int64)uTotal);
    dao_jset_bool(pstOut, "redline_truncated",
                  (uTotal > DAO_ACTIVE_REDLINE_MAX) ? DM_TRUE : DM_FALSE);
  }
  else if (NULL != pstArr)
  {
    dao_json_free(pstArr);
  }
  return;
}

void dao_gate_attach_role_drift_start(dm_in const dao_call_ctx_st *pstC,
                                      dm_io dao_json_st *pstOut)
{
  size_t uOpenBefore = 0u;

  if ((NULL == pstC) || (NULL == pstOut))
  {
    return;
  }
  /* M-2: 必早于 dao__is_main_actor_name 早退，确保非主控/领域架构师等全岗位均可收到 active_redlines */
  dao__attach_active_global_redlines(pstC, pstOut);
  if (NULL == pstC->pstActor)
  {
    return;
  }
  if (DM_FALSE == dao__is_main_actor_name(pstC->pstActor->pcName))
  {
    return;
  }
  /* pstState 为本次 task_started 发射前快照，故 +1 代表含本次新任务后的活跃任务数 */
  uOpenBefore = dao__count_actor_open_tasks(pstC->pstState, pstC->pstActor->pcName);
  if ((uOpenBefore + 1u) >= 2u)
  {
    dao__append_role_drift_warn(pstOut, "active_open_tasks>=2");
  }
  return;
}

static bool_t dao__is_impl_card(dm_in const dao_card_st *pstCard)
{
  if ((NULL == pstCard) || (NULL == pstCard->pcId))
  {
    return DM_FALSE;
  }
  if ((0 == strncmp(pstCard->pcId, "shu-code-", 9u)) ||
      (0 == strncmp(pstCard->pcId, "shi-code-", 9u)))
  {
    return DM_TRUE;
  }
  if ((DAO_LAYER_SHU == pstCard->eLayer) && (0 != strncmp(pstCard->pcId, "shu-ti-", 7u)))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

void dao_gate_attach_role_drift_select(dm_in const dao_call_ctx_st *pstC,
                                       dm_in const dao_task_st *pstT,
                                       dm_in const dao_sv_st *pstSelected,
                                       dm_io dao_json_st *pstOut)
{
  size_t uI = 0u;
  size_t uShuTotal = 0u;
  bool_t bImplCard = DM_FALSE;
  size_t uOpen = 0u;

  if ((NULL == pstC) || (NULL == pstC->pstActor) || (NULL == pstT) || (NULL == pstSelected) ||
      (NULL == pstOut))
  {
    return;
  }
  if (DM_FALSE == dao__is_main_actor_name(pstC->pstActor->pcName))
  {
    return;
  }
  for (uI = 0u; uI < pstT->uStepsLen; uI++)
  {
    if (DAO_LAYER_SHU == pstT->pstSteps[uI].eLayer)
    {
      uShuTotal++;
    }
  }
  for (uI = 0u; uI < pstSelected->uLen; uI++)
  {
    const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, pstSelected->ppcItems[uI]);
    if (NULL != pstCard)
    {
      if (DAO_LAYER_SHU == pstCard->eLayer)
      {
        uShuTotal++;
      }
      if (DM_TRUE == dao__is_impl_card(pstCard))
      {
        bImplCard = DM_TRUE;
      }
    }
  }
  uOpen = dao__count_actor_open_tasks(pstC->pstState, pstC->pstActor->pcName);

  if (DM_TRUE == bImplCard)
  {
    dao__append_role_drift_warn(pstOut, "main_selected_impl_card");
  }
  else if (uShuTotal >= 2u)
  {
    dao__append_role_drift_warn(pstOut, "main_selected_multi_shu_cards");
  }
  else if (uOpen >= 2u)
  {
    dao__append_role_drift_warn(pstOut, "active_open_tasks>=2");
  }
  return;
}
