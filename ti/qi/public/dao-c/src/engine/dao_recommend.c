/**
 ******************************************************************************
 * @file    dao_recommend.c
 * @author  dao
 * @version 0.2.0
 * @brief   选卡推荐与周边卡提示引擎：task_layer M2 防漏检索、dao_select
 *          直属下级 below / 周边关联 related、dao_start_task 顶层道卡全览
 *          candidates / 三级线索 recommended / 体用跨层 ti_hints。
 *
 * 管什么：严格遵守自上而下逐层选卡原则，在开任务、搜卡与选卡三节点补齐候选与周边提示。
 * 不管什么：不恢复 flow=往上带，不修改既有门禁判定或写事件格式。
 * 线程约束：纯只读借用 dao_call_ctx_st，无共享可变全局状态，所有临时堆块配对释放。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <ctype.h>  /* isalnum / isdigit / islower / isspace / tolower */
#include <math.h>   /* isfinite */
#include <stdlib.h> /* qsort */
#include <string.h> /* memcmp / memset / strchr / strcmp / strlen / strncmp / strstr */

#define DAO__SEARCH_POOL_FULL_MAX 10u
#define DAO__SELECT_RELATED_MAX 6u
#define DAO__START_REC_MAX 8u
#define DAO__TI_HINTS_MAX 6u
#define DAO__ANC_VISIT_MAX 32u
#define DAO__PARENT_CHAIN_MAX 8u
#define DAO__TI_HINT_MATCH_MIN 0.25

/* ==========================================================================
 * 基础只读辅助：停工卡过滤、可直选判定、前提统计与父链追溯
 * ========================================================================== */

static bool_t dao__sv_has(dm_in const dao_sv_st *pstSv, dm_in const char *pcVal)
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

static void dao__sv_push_uniq(dm_io dao_sv_st *pstSv, dm_in const char *pcVal)
{
  if ((NULL == pstSv) || (NULL == pcVal) || ('\0' == pcVal[0]))
  {
    return;
  }
  if (DM_FALSE == dao__sv_has(pstSv, pcVal))
  {
    (void)dao_sv_push(pstSv, pcVal);
  }
  return;
}

static void dao__collect_stopped_cards(dm_in const dao_call_ctx_st *pstC,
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
    dao__sv_push_uniq(pstStopped, pstD->pcCard);
    for (uK = 0u; uK < pstD->stCards.uLen; uK++)
    {
      dao__sv_push_uniq(pstStopped, pstD->stCards.ppcItems[uK]);
    }
  }
  return;
}

static bool_t dao__card_or_anc_stopped(dm_in const dao_lib_st *pstLib,
                                       dm_in const dao_card_st *pstCard,
                                       dm_in const dao_sv_st *pstStopped)
{
  const dao_card_st *apstQueue[DAO__ANC_VISIT_MAX];
  size_t uHead = 0u;
  size_t uTail = 0u;

  if ((NULL == pstCard) || (NULL == pstStopped) || (0u == pstStopped->uLen))
  {
    return DM_FALSE;
  }
  if (DM_TRUE == dao__sv_has(pstStopped, pstCard->pcId))
  {
    return DM_TRUE;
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
      if (DM_TRUE == dao__sv_has(pstStopped, pcUp))
      {
        return DM_TRUE;
      }
      pstUp = dao_lib_get(pstLib, pcUp);
      if ((NULL != pstUp) && (uTail < DAO__ANC_VISIT_MAX))
      {
        apstQueue[uTail++] = pstUp;
      }
    }
  }
  return DM_FALSE;
}

static uint8 dao__domain_from_str(dm_in const char *pcDomain)
{
  if ((NULL != pcDomain) && (0 == strcmp(pcDomain, "\xe4\xbd\x93")))
  {
    return DAO_DOMAIN_TI;
  }
  return DAO_DOMAIN_YONG;
}

static bool_t dao__card_domain_matches(dm_in uint8 u8WantDomain, dm_in const dao_card_st *pstCard)
{
  if (NULL == pstCard)
  {
    return DM_FALSE;
  }
  if (DAO_DOMAIN_TI == u8WantDomain)
  {
    return (DAO_DOMAIN_TI == pstCard->u8Domain) ? DM_TRUE : DM_FALSE;
  }
  return (DAO_DOMAIN_TI != pstCard->u8Domain) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__card_eligible(dm_in const dao_lib_st *pstLib, dm_in const dao_card_st *pstCard,
                                 dm_in uint8 u8WantDomain, dm_in const dao_sv_st *pstStopped)
{
  if ((NULL == pstCard) || (DM_FALSE == dao_card_selectable(pstCard)))
  {
    return DM_FALSE;
  }
  if (DM_FALSE == dao__card_domain_matches(u8WantDomain, pstCard))
  {
    return DM_FALSE;
  }
  return (DM_FALSE == dao__card_or_anc_stopped(pstLib, pstCard, pstStopped)) ? DM_TRUE : DM_FALSE;
}

static size_t dao__real_precond_count(dm_in const dao_card_st *pstCard)
{
  size_t uCnt = 0u;
  size_t uIdx = 0u;

  if (NULL == pstCard)
  {
    return 0u;
  }
  for (uIdx = 0u; uIdx < pstCard->stPreconditions.uLen; uIdx++)
  {
    if (DM_FALSE == dao_card_is_placeholder(pstCard->stPreconditions.ppcItems[uIdx]))
    {
      uCnt++;
    }
  }
  return uCnt;
}

static void dao__collect_parent_chain(dm_in const dao_lib_st *pstLib,
                                      dm_in const dao_card_st *pstCard, dm_out dao_sv_st *pstChain)
{
  const dao_card_st *pstCur = pstCard;
  size_t uDepth = 0u;

  dao_sv_init(pstChain);
  while ((NULL != pstCur) && (pstCur->stParents.uLen > 0u) && (uDepth < DAO__PARENT_CHAIN_MAX))
  {
    const char *pcUp = pstCur->stParents.ppcItems[0];
    if (DM_TRUE == dao__sv_has(pstChain, pcUp))
    {
      break;
    }
    (void)dao_sv_push(pstChain, pcUp);
    pstCur = dao_lib_get(pstLib, pcUp);
    uDepth++;
  }
  return;
}

static int dao__cmp_card_ptr(dm_in const void *pvA, dm_in const void *pvB)
{
  const dao_card_st *pstA = *(const dao_card_st *const *)pvA;
  const dao_card_st *pstB = *(const dao_card_st *const *)pvB;

  return strcmp(pstA->pcId, pstB->pcId);
}

static bool_t dao__push_card_ptr(dm_io const dao_card_st ***pppstArr, dm_io size_t *puLen,
                                 dm_io size_t *puCap, dm_in const dao_card_st *pstCard)
{
  if (*puLen == *puCap)
  {
    size_t uNewCap = (0u != *puCap) ? (*puCap * 2u) : 16u;
    const dao_card_st **ppstNew = (const dao_card_st **)dao_mem_realloc(
        (void *)*pppstArr, uNewCap * sizeof(const dao_card_st *), DAO_MEM_TAG_SEARCH);
    if (NULL == ppstNew)
    {
      return DM_FALSE;
    }
    *pppstArr = ppstNew;
    *puCap = uNewCap;
  }
  (*pppstArr)[(*puLen)++] = pstCard;
  return DM_TRUE;
}

static bool_t dao__is_work_layer(dm_in dao_layer_et eLayer)
{
  return ((DAO_LAYER_FA == eLayer) || (DAO_LAYER_SHU == eLayer) || (DAO_LAYER_QI == eLayer))
             ? DM_TRUE
             : DM_FALSE;
}

/* ==========================================================================
 * 机制 1：dao_search 带 task 时的当前层候选池检索（M2 <= 10 全列防漏）
 * ========================================================================== */

typedef struct dao__pool_hit
{
  const dao_card_st *pstCard;
  double dMatching;
  double dRankScore;
  double dHistScore;
  const char *pcPinnedBy;
} dao__pool_hit_st;

static int dao__cmp_pool_hit(dm_in const void *pvA, dm_in const void *pvB)
{
  const dao__pool_hit_st *pstA = (const dao__pool_hit_st *)pvA;
  const dao__pool_hit_st *pstB = (const dao__pool_hit_st *)pvB;
  bool_t bHitA = ((pstA->dMatching > 0.0) || (NULL != pstA->pcPinnedBy)) ? DM_TRUE : DM_FALSE;
  bool_t bHitB = ((pstB->dMatching > 0.0) || (NULL != pstB->pcPinnedBy)) ? DM_TRUE : DM_FALSE;

  if (bHitA != bHitB)
  {
    return (DM_TRUE == bHitB) ? 1 : -1;
  }
  if (DM_TRUE == bHitA)
  {
    if (pstB->dRankScore > pstA->dRankScore)
    {
      return 1;
    }
    if (pstB->dRankScore < pstA->dRankScore)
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
  }
  if (pstB->dHistScore > pstA->dHistScore)
  {
    return 1;
  }
  if (pstB->dHistScore < pstA->dHistScore)
  {
    return -1;
  }
  return strcmp(pstA->pstCard->pcId, pstB->pstCard->pcId);
}

static size_t dao__collect_layer_pool(dm_in const dao_call_ctx_st *pstC,
                                      dm_in const dao_task_st *pstTask, dm_in dao_layer_et eLayer,
                                      dm_in const dao_sv_st *pstStopped,
                                      dm_out const dao_card_st ***pppstOut)
{
  uint8 u8Dom = dao__domain_from_str(pstTask->pcDomain);
  dao_sv_st stParents;
  dao_layer_et ePrevLayer = DAO_LAYER_NONE;
  bool_t bHasPrev = DM_FALSE;
  const dao_card_st **ppstPool = NULL;
  size_t uLen = 0u;
  size_t uCap = 0u;
  size_t uIdx = 0u;

  *pppstOut = NULL;
  dao_sv_init(&stParents);
  if (DAO_LAYER_DAO != eLayer)
  {
    bHasPrev = dao_sess_prev_selected_parents(pstTask, eLayer, &stParents, &ePrevLayer);
  }
  for (uIdx = 0u; uIdx < pstC->pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstCard = &pstC->pstLib->pstCards[uIdx];
    if ((pstCard->eLayer != eLayer) ||
        (DM_FALSE == dao__card_eligible(pstC->pstLib, pstCard, u8Dom, pstStopped)))
    {
      continue;
    }
    if ((DAO_LAYER_DAO != eLayer) && (DM_TRUE == bHasPrev) &&
        (DM_FALSE == dao_sess_card_under_parents(pstC->pstLib, pstCard, &stParents, ePrevLayer)))
    {
      continue;
    }
    if (DM_FALSE == dao__push_card_ptr(&ppstPool, &uLen, &uCap, pstCard))
    {
      break;
    }
  }
  dao_sv_free(&stParents);
  *pppstOut = ppstPool;
  return uLen;
}

static void dao__find_search_hit(dm_in const dao_search_result_st *pstRes,
                                 dm_in const char *pcCardId, dm_out double *pdMatch,
                                 dm_out double *pdRank, dm_out const char **ppcPinnedBy)
{
  size_t uIdx = 0u;

  *pdMatch = 0.0;
  *pdRank = 0.0;
  if (NULL != ppcPinnedBy)
  {
    *ppcPinnedBy = NULL;
  }
  for (uIdx = 0u; uIdx < pstRes->uLen; uIdx++)
  {
    if ((NULL != pstRes->pstItems[uIdx].pstCard) &&
        (0 == strcmp(pstRes->pstItems[uIdx].pstCard->pcId, pcCardId)))
    {
      *pdMatch = pstRes->pstItems[uIdx].dMatching;
      *pdRank = pstRes->pstItems[uIdx].dScore;
      if (NULL != ppcPinnedBy)
      {
        *ppcPinnedBy = pstRes->pstItems[uIdx].pcPinnedBy;
      }
      return;
    }
  }
  return;
}

static double dao__card_hist_score(dm_in const dao_scores_st *pstScores,
                                   dm_in const dao_config_st *pstCfg, dm_in const char *pcCardId)
{
  double dDef = (NULL != pstCfg) ? pstCfg->stSearch.dDefaultQuality : 60.0;
  const dao_card_score_st *pstSc =
      (NULL != pstScores) ? dao_scores_find(pstScores, pcCardId) : NULL;

  if ((NULL != pstSc) && (DM_TRUE == pstSc->bRated))
  {
    return pstSc->dScore;
  }
  return dDef;
}

dao_err_code_et dao_rec_search_task(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstTask,
                                    dm_in const dao_json_st *pstArgs, dm_out dao_json_st **ppstOut,
                                    dm_out dao_error_st *pstErr)
{
  const char *pcQuery = dao_arg_opt_str(pstArgs, "query");
  dao_layer_et eCur = dao_sess_current_layer(pstTask);
  double dLim = 0.0;
  size_t uLimit = DAO__SEARCH_POOL_FULL_MAX;
  dao_sv_st stStopped;
  const dao_card_st **ppstPool = NULL;
  size_t uPoolLen = 0u;
  dao_search_filter_st stF;
  dao_search_result_st stRes;
  dao__pool_hit_st *pstItems = NULL;
  const dao_scores_st *pstScores = NULL;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstHits = NULL;
  size_t uTake = 0u;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((DM_TRUE == dao_arg_f64(pstArgs, "limit", &dLim)) && (0 != isfinite(dLim)))
  {
    if (dLim < 1.0)
    {
      uLimit = DAO__SEARCH_POOL_FULL_MAX;
    }
    else if (dLim > 10000.0)
    {
      uLimit = 10000u;
    }
    else
    {
      uLimit = (size_t)dLim;
    }
  }
  dao__collect_stopped_cards(pstC, &stStopped);
  uPoolLen = dao__collect_layer_pool(pstC, pstTask, eCur, &stStopped, &ppstPool);
  pstScores = dao_cctx_scores(pstC);

  {
    dao_sb_st stPostPrefix;
    dao_sb_init(&stPostPrefix);
    (void)dao_actor_post(pstC->pstActor->pcName, &stPostPrefix);
    memset(&stF, 0, sizeof(stF));
    stF.eLayer = eCur;
    stF.bFilterDomain = DM_TRUE;
    stF.u8Domain = dao__domain_from_str(pstTask->pcDomain);
    stF.pcPost = (stPostPrefix.uLen > 0u) ? stPostPrefix.pcData : pstC->pstActor->pcName;
    stF.pcSubtask = pstTask->pcSubtask;
    stF.bAllRoles = dao_arg_bool(pstArgs, "all_roles");
    stF.pcPackId = dao_arg_opt_str(pstArgs, "pack");
    stF.pcAnchorDao = dao_arg_opt_str(pstArgs, "anchor");
    stF.uLimit = (pstC->pstLib->uLen > 0u) ? pstC->pstLib->uLen : DAO__SEARCH_POOL_FULL_MAX;
    stF.pstCfg = pstC->pstCfg;
    stF.pstScores = pstScores;
    memset(&stRes, 0, sizeof(stRes));
    eRc = dao_search_run(pstC->pstLib, pcQuery, &stF, &stRes);
    dao_sb_free(&stPostPrefix);
  }
  if (DAO_ERR_OK != eRc)
  {
    goto cleanup;
  }

  if (uPoolLen > 0u)
  {
    bool_t bAllRoles = dao_arg_bool(pstArgs, "all_roles");
    dao_sb_st stPostPfx;
    size_t uKept = 0u;
    dao_sb_init(&stPostPfx);
    (void)dao_actor_post(pstC->pstActor->pcName, &stPostPfx);
    pstItems =
        (dao__pool_hit_st *)dao_mem_calloc(uPoolLen, sizeof(dao__pool_hit_st), DAO_MEM_TAG_SEARCH);
    if (NULL == pstItems)
    {
      dao_sb_free(&stPostPfx);
      eRc = dao_err_set(pstErr, DAO_ERR_IO, "out of memory for search pool");
      goto cleanup;
    }
    for (uIdx = 0u; uIdx < uPoolLen; uIdx++)
    {
      const dao_card_st *pstCard = ppstPool[uIdx];
      if ((DM_FALSE == bAllRoles) && (pstCard->stRoles.uLen > 0u) && (stPostPfx.uLen > 0u) &&
          (DM_FALSE == dao_sv_contains(&pstCard->stRoles, "*")) &&
          (DM_FALSE == dao_sv_contains(&pstCard->stRoles, stPostPfx.pcData)) &&
          (DM_FALSE == dao_sv_contains(&pstCard->stRoles, pstC->pstActor->pcName)))
      {
        continue;
      }
      pstItems[uKept].pstCard = pstCard;
      dao__find_search_hit(&stRes, pstCard->pcId, &pstItems[uKept].dMatching,
                           &pstItems[uKept].dRankScore, &pstItems[uKept].pcPinnedBy);
      pstItems[uKept].dHistScore = dao__card_hist_score(pstScores, pstC->pstCfg, pstCard->pcId);
      uKept++;
    }
    dao_sb_free(&stPostPfx);
    uPoolLen = uKept;
    if (uPoolLen > 1u)
    {
      qsort(pstItems, uPoolLen, sizeof(dao__pool_hit_st), dao__cmp_pool_hit);
    }
  }

  uTake = (uPoolLen <= DAO__SEARCH_POOL_FULL_MAX) ? uPoolLen
                                                  : ((uLimit < uPoolLen) ? uLimit : uPoolLen);
  pstOut = dao_json_new_obj();
  pstHits = dao_json_new_arr();
  for (uIdx = 0u; uIdx < uTake; uIdx++)
  {
    dao_json_st *pstRow = dao_session_card_summary(pstC, pstItems[uIdx].pstCard);
    dao_jset_sv(pstRow, "parent", &pstItems[uIdx].pstCard->stParents);
    dao_jset_num(pstRow, "matching", pstItems[uIdx].dMatching);
    dao_jset_num(pstRow, "rank_score", pstItems[uIdx].dRankScore);
    dao_jset_opt_str(pstRow, "pinned_by", pstItems[uIdx].pcPinnedBy);
    (void)dao_json_arr_push(pstHits, pstRow);
  }
  if (DM_FALSE == pstC->bReadOnly)
  {
    dao_json_st *pstEv = dao_json_new_obj();
    dao_jset_str(pstEv, "query", (NULL != pcQuery) ? pcQuery : "");
    dao_jset_str(pstEv, "layer", dao_layer_zh(eCur));
    (void)dao_cctx_emit(pstC, "searched", pstTask->pcId, pstEv, pstErr);
    dao_json_free(pstEv);
  }
  dao_jset_str(pstOut, "scope", "task_layer");
  dao_jset_str(pstOut, "task", pstTask->pcId);
  dao_jset_str(pstOut, "current_layer", dao_layer_zh(eCur));
  dao_jset_int(pstOut, "pool_size", (int64)uPoolLen);
  dao_jset_int(pstOut, "count", (int64)uTake);
  (void)dao_json_obj_set(pstOut, "hits", pstHits);
  *ppstOut = pstOut;

cleanup:
  dao_mem_free(pstItems);
  dao_search_result_free(&stRes);
  dao_mem_free((void *)ppstPool);
  dao_sv_free(&stStopped);
  return eRc;
}

/* ==========================================================================
 * 机制 2：dao_select 选定后附带 below（下一层子卡）与 related（周边关联卡）
 * ========================================================================== */

static dao_json_st *dao__build_below_json(dm_in const dao_call_ctx_st *pstC,
                                          dm_in const dao_rec_select_hint_st *pstHint,
                                          dm_in const dao_sv_st *pstStopped,
                                          dm_out dao_sv_st *pstBelowIds)
{
  uint8 u8Dom = dao__domain_from_str(pstHint->pstTask->pcDomain);
  dao_sv_st stPrev;
  const dao_sv_st *pstAnc = NULL;
  dao_layer_et eAncLayer = DAO_LAYER_NONE;
  const dao_card_st **ppstCards = NULL;
  size_t uLen = 0u;
  size_t uCap = 0u;
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  dao_sv_init(pstBelowIds);
  dao_sv_init(&stPrev);
  if ((DAO_LAYER_SHI != pstHint->ePickedLayer) && (DAO_LAYER_NONE != pstHint->ePickedLayer))
  {
    pstAnc = pstHint->pstSelected;
    eAncLayer = pstHint->ePickedLayer;
  }
  else if (DAO_LAYER_DAO != pstHint->eNextLayer)
  {
    if (DM_TRUE ==
        dao_sess_prev_selected_parents(pstHint->pstTask, pstHint->eNextLayer, &stPrev, &eAncLayer))
    {
      pstAnc = &stPrev;
    }
  }
  for (uIdx = 0u; uIdx < pstC->pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstCard = &pstC->pstLib->pstCards[uIdx];
    if ((pstCard->eLayer != pstHint->eNextLayer) ||
        (DM_FALSE == dao__card_eligible(pstC->pstLib, pstCard, u8Dom, pstStopped)))
    {
      continue;
    }
    if ((DAO_LAYER_DAO != pstHint->eNextLayer) && (NULL != pstAnc) && (pstAnc->uLen > 0u) &&
        (DM_FALSE == dao_sess_card_under_parents(pstC->pstLib, pstCard, pstAnc, eAncLayer)))
    {
      continue;
    }
    (void)dao__push_card_ptr(&ppstCards, &uLen, &uCap, pstCard);
  }
  if (uLen > 1u)
  {
    qsort((void *)ppstCards, uLen, sizeof(const dao_card_st *), dao__cmp_card_ptr);
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    const dao_card_st *pstCard = ppstCards[uIdx];
    dao_json_st *pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "id", pstCard->pcId);
    dao_jset_str(pstRow, "layer", dao_layer_zh(pstCard->eLayer));
    dao_jset_str(pstRow, "title", pstCard->pcTitle);
    dao_jset_str(pstRow, "use_when", pstCard->pcUseWhen);
    dao_jset_str(pstRow, "not_when", pstCard->pcNotWhen);
    dao_jset_int(pstRow, "preconditions_count", (int64)dao__real_precond_count(pstCard));
    (void)dao_json_arr_push(pstArr, pstRow);
    dao__sv_push_uniq(pstBelowIds, pstCard->pcId);
  }
  dao_mem_free((void *)ppstCards);
  dao_sv_free(&stPrev);
  return pstArr;
}

static bool_t dao__cards_share_parent(dm_in const dao_card_st *pstA, dm_in const dao_card_st *pstB)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstA->stParents.uLen; uIdx++)
  {
    if (DM_TRUE == dao__sv_has(&pstB->stParents, pstA->stParents.ppcItems[uIdx]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

typedef struct dao__rel_ctx
{
  const dao_call_ctx_st *pstC;
  uint8 u8Dom;
  const dao_sv_st *pstStopped;
  dao_sv_st *pstExcluded;
  dao_json_st *pstRelArr;
} dao__rel_ctx_st;

static void dao__push_related_item(dm_in const dao_card_st *pstCard, dm_in const char *pcRel,
                                   dm_io dao_sv_st *pstExcluded, dm_io dao_json_st *pstArr)
{
  dao_json_st *pstRow = NULL;

  if ((NULL == pstCard) || (pstArr->u.stArr.uLen >= DAO__SELECT_RELATED_MAX) ||
      (DM_TRUE == dao__sv_has(pstExcluded, pstCard->pcId)))
  {
    return;
  }
  pstRow = dao_json_new_obj();
  dao_jset_str(pstRow, "id", pstCard->pcId);
  dao_jset_str(pstRow, "layer", dao_layer_zh(pstCard->eLayer));
  dao_jset_str(pstRow, "title", pstCard->pcTitle);
  dao_jset_str(pstRow, "use_when", pstCard->pcUseWhen);
  dao_jset_str(pstRow, "relation", pcRel);
  (void)dao_json_arr_push(pstArr, pstRow);
  dao__sv_push_uniq(pstExcluded, pstCard->pcId);
  return;
}

static void dao__collect_siblings(dm_io dao__rel_ctx_st *pstR, dm_in const dao_card_st *pstSel)
{
  const dao_card_st **ppstSibs = NULL;
  size_t uLen = 0u;
  size_t uCap = 0u;
  size_t uIdx = 0u;

  if ((NULL == pstSel) || (DAO_LAYER_SHI == pstSel->eLayer))
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstR->pstC->pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstCand = &pstR->pstC->pstLib->pstCards[uIdx];
    bool_t bIsSib = DM_FALSE;

    if ((pstCand->eLayer != pstSel->eLayer) ||
        (DM_TRUE == dao__sv_has(pstR->pstExcluded, pstCand->pcId)) ||
        (DM_FALSE ==
         dao__card_eligible(pstR->pstC->pstLib, pstCand, pstR->u8Dom, pstR->pstStopped)))
    {
      continue;
    }
    bIsSib = (DAO_LAYER_DAO == pstSel->eLayer) ? DM_TRUE : dao__cards_share_parent(pstSel, pstCand);
    if (DM_TRUE == bIsSib)
    {
      (void)dao__push_card_ptr(&ppstSibs, &uLen, &uCap, pstCand);
    }
  }
  if (uLen > 1u)
  {
    qsort((void *)ppstSibs, uLen, sizeof(const dao_card_st *), dao__cmp_card_ptr);
  }
  for (uIdx = 0u; (uIdx < uLen) && (pstR->pstRelArr->u.stArr.uLen < DAO__SELECT_RELATED_MAX);
       uIdx++)
  {
    dao__push_related_item(ppstSibs[uIdx], "sibling", pstR->pstExcluded, pstR->pstRelArr);
  }
  dao_mem_free((void *)ppstSibs);
  return;
}

static dao_json_st *dao__build_related_json(dm_in const dao_call_ctx_st *pstC,
                                            dm_in const dao_rec_select_hint_st *pstHint,
                                            dm_in const dao_sv_st *pstStopped,
                                            dm_in const dao_sv_st *pstBelowIds)
{
  dao_sv_st stExcluded;
  dao_json_st *pstRelArr = dao_json_new_arr();
  dao__rel_ctx_st stRctx;
  size_t uIdx = 0u;
  size_t uK = 0u;

  dao_sv_init(&stExcluded);
  (void)dao_state_task_chosen_cards(pstHint->pstTask, &stExcluded);
  for (uIdx = 0u; uIdx < pstHint->pstSelected->uLen; uIdx++)
  {
    dao__sv_push_uniq(&stExcluded, pstHint->pstSelected->ppcItems[uIdx]);
  }
  for (uIdx = 0u; uIdx < pstBelowIds->uLen; uIdx++)
  {
    dao__sv_push_uniq(&stExcluded, pstBelowIds->ppcItems[uIdx]);
  }
  for (uIdx = 0u; uIdx < pstHint->pstSelected->uLen; uIdx++)
  {
    const dao_card_st *pstSel = dao_lib_get(pstC->pstLib, pstHint->pstSelected->ppcItems[uIdx]);
    if (NULL == pstSel)
    {
      continue;
    }
    for (uK = 0u; uK < pstSel->stUses.uLen; uK++)
    {
      const dao_card_st *pstRef = dao_lib_get(pstC->pstLib, pstSel->stUses.ppcItems[uK]);
      if ((NULL != pstRef) && (DM_TRUE == dao_card_selectable(pstRef)) &&
          (DM_FALSE == dao__card_or_anc_stopped(pstC->pstLib, pstRef, pstStopped)))
      {
        dao__push_related_item(pstRef, "uses", &stExcluded, pstRelArr);
      }
    }
  }
  stRctx.pstC = pstC;
  stRctx.u8Dom = dao__domain_from_str(pstHint->pstTask->pcDomain);
  stRctx.pstStopped = pstStopped;
  stRctx.pstExcluded = &stExcluded;
  stRctx.pstRelArr = pstRelArr;
  for (uIdx = 0u;
       (uIdx < pstHint->pstSelected->uLen) && (pstRelArr->u.stArr.uLen < DAO__SELECT_RELATED_MAX);
       uIdx++)
  {
    const dao_card_st *pstSel = dao_lib_get(pstC->pstLib, pstHint->pstSelected->ppcItems[uIdx]);
    dao__collect_siblings(&stRctx, pstSel);
  }
  dao_sv_free(&stExcluded);
  return pstRelArr;
}

void dao_rec_attach_select_hints(dm_io dao_call_ctx_st *pstC,
                                 dm_in const dao_rec_select_hint_st *pstHint,
                                 dm_io dao_json_st *pstOut)
{
  dao_sv_st stStopped;
  dao_sv_st stBelowIds;
  dao_json_st *pstRel = NULL;

  if ((NULL == pstC) || (NULL == pstHint) || (NULL == pstHint->pstTask) ||
      (NULL == pstHint->pstSelected) || (NULL == pstOut))
  {
    return;
  }
  dao__collect_stopped_cards(pstC, &stStopped);
  dao_sv_init(&stBelowIds);
  if (DAO_LAYER_NONE != pstHint->eNextLayer)
  {
    dao_json_st *pstBelow = dao__build_below_json(pstC, pstHint, &stStopped, &stBelowIds);
    (void)dao_json_obj_set(pstOut, "below", pstBelow);
  }
  pstRel = dao__build_related_json(pstC, pstHint, &stStopped, &stBelowIds);
  if (pstRel->u.stArr.uLen > 0u)
  {
    (void)dao_json_obj_set(pstOut, "related", pstRel);
  }
  else
  {
    dao_json_free(pstRel);
  }
  dao_sv_free(&stBelowIds);
  dao_sv_free(&stStopped);
  return;
}

/* ==========================================================================
 * 机制 3：dao_start_task 顶层道卡 candidates + recommended + ti_hints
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

static bool_t dao__is_team_card(dm_in const dao_card_st *pstCard)
{
  size_t uLen = 0u;

  if ((NULL == pstCard) || (DAO_LAYER_SHI != pstCard->eLayer) ||
      (DAO_LIFE_RETIRED == pstCard->u32Lifecycle))
  {
    return DM_FALSE;
  }
  uLen = strlen(pstCard->pcId);
  if (((uLen >= 5u) && (0 == strcmp(pstCard->pcId + uLen - 5u, "-team"))) ||
      (NULL != strstr(pstCard->pcId, "-common")))
  {
    return DM_FALSE;
  }
  return ((0 == strncmp(pstCard->pcId, "shi-team-", 9u)) ||
          (NULL != strstr(pstCard->pcId, "-team-")))
             ? DM_TRUE
             : DM_FALSE;
}

static const dao_card_st *dao__find_team_card(dm_in const dao_lib_st *pstLib,
                                              dm_in const char *pcPostRole, dm_in uint8 u8Dom)
{
  const dao_card_st *pstBest = NULL;
  int iBest = 0;
  dao_sb_st stPrefix;
  size_t uIdx = 0u;

  if ((NULL == pcPostRole) || ('\0' == pcPostRole[0]))
  {
    return NULL;
  }
  dao_sb_init(&stPrefix);
  (void)dao_sb_appendf(&stPrefix, "%s\xe4\xbb\xbb\xe5\x8a\xa1\xe8\xa1\xa8", pcPostRole);
  for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstC = &pstLib->pstCards[uIdx];
    int iSc = 0;

    if ((DM_FALSE == dao__is_team_card(pstC)) ||
        (DM_FALSE == dao__card_domain_matches(u8Dom, pstC)))
    {
      continue;
    }
    if ((NULL != pstC->pcTitle) && (0 == strncmp(pstC->pcTitle, stPrefix.pcData, stPrefix.uLen)))
    {
      iSc = 100;
    }
    else if ((NULL != pstC->pcTitle) && (DM_TRUE == dao__contains_ci(pstC->pcTitle, pcPostRole)))
    {
      iSc = 80;
    }
    else if (DM_TRUE == dao__contains_ci(pstC->pcId, pcPostRole))
    {
      iSc = 70;
    }
    else if ((NULL != pstC->pcUseWhen) &&
             (DM_TRUE == dao__contains_ci(pstC->pcUseWhen, pcPostRole)))
    {
      iSc = 60;
    }
    if (iSc > iBest)
    {
      iBest = iSc;
      pstBest = pstC;
    }
  }
  dao_sb_free(&stPrefix);
  return pstBest;
}

/* 规整任务表小任务名：去开头序号（如 1.x / 2 ）、去括号内批次说明、去空白、ASCII 小写 */
static void dao__norm_table_subtask(dm_in const char *pcText, dm_out dao_sb_st *pstOut)
{
  const char *pcP = pcText;
  bool_t bInParen = DM_FALSE;

  dao_sb_init(pstOut);
  if (NULL == pcP)
  {
    return;
  }
  while (('\0' != *pcP) && (0 != isspace((unsigned char)*pcP)))
  {
    pcP++;
  }
  if (0 != isdigit((unsigned char)*pcP))
  {
    const char *pcQ = pcP;
    while (('\0' != *pcQ) && ((0 != isdigit((unsigned char)*pcQ)) || ('.' == *pcQ) ||
                              ('x' == *pcQ) || ('X' == *pcQ) || ('y' == *pcQ) || ('Y' == *pcQ)))
    {
      pcQ++;
    }
    if (0 != isspace((unsigned char)*pcQ))
    {
      pcP = pcQ;
    }
    else if ((0xE3u == (unsigned char)pcQ[0]) && (0x80u == (unsigned char)pcQ[1]) &&
             (0x81u == (unsigned char)pcQ[2]))
    {
      pcP = pcQ + 3;
    }
  }
  while ('\0' != *pcP)
  {
    unsigned char u0 = (unsigned char)pcP[0];
    unsigned char u1 = (unsigned char)pcP[1];
    unsigned char u2 = ('\0' != pcP[1]) ? (unsigned char)pcP[2] : 0u;

    if ('(' == u0)
    {
      bInParen = DM_TRUE;
      pcP++;
      continue;
    }
    if ((0xEFu == u0) && (0xBCu == u1) && (0x88u == u2))
    {
      bInParen = DM_TRUE;
      pcP += 3;
      continue;
    }
    if ((DM_TRUE == bInParen) && (')' == u0))
    {
      bInParen = DM_FALSE;
      pcP++;
      continue;
    }
    if ((DM_TRUE == bInParen) && (0xEFu == u0) && (0xBCu == u1) && (0x89u == u2))
    {
      bInParen = DM_FALSE;
      pcP += 3;
      continue;
    }
    if (DM_TRUE == bInParen)
    {
      pcP++;
      continue;
    }
    if ((0xE3u == u0) && (0x80u == u1) && (0x80u == u2))
    {
      pcP += 3;
      continue;
    }
    if (0 != isspace(u0))
    {
      pcP++;
      continue;
    }
    if ((u0 >= 'A') && (u0 <= 'Z'))
    {
      (void)dao_sb_append_ch(pstOut, (char)(u0 + ('a' - 'A')));
    }
    else
    {
      (void)dao_sb_append_ch(pstOut, (char)u0);
    }
    pcP++;
  }
  return;
}

static void dao__split_md_row(dm_in const char *pcLine, dm_in size_t uLen,
                              dm_out dao_sv_st *pstCols)
{
  size_t uPos = 0u;

  dao_sv_init(pstCols);
  if ((0u == uLen) || ('|' != pcLine[0]))
  {
    return;
  }
  uPos = 1u;
  while (uPos < uLen)
  {
    const char *pcBar = (const char *)memchr(pcLine + uPos, '|', uLen - uPos);
    size_t uEnd = (NULL != pcBar) ? (size_t)(pcBar - pcLine) : uLen;
    size_t uS = uPos;
    size_t uE = uEnd;

    while ((uS < uE) && (0 != isspace((unsigned char)pcLine[uS])))
    {
      uS++;
    }
    while ((uE > uS) && (0 != isspace((unsigned char)pcLine[uE - 1u])))
    {
      uE--;
    }
    (void)dao_sv_push_n(pstCols, pcLine + uS, uE - uS);
    if (NULL == pcBar)
    {
      break;
    }
    uPos = uEnd + 1u;
  }
  return;
}

static bool_t dao__is_md_sep_row(dm_in const dao_sv_st *pstCols)
{
  size_t uIdx = 0u;

  if (0u == pstCols->uLen)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstCols->uLen; uIdx++)
  {
    const char *pcC = pstCols->ppcItems[uIdx];
    if ((NULL != strstr(pcC, "---")) || (0 == strcmp(pcC, "--")))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dao__extract_card_ids_from_cell(dm_in const dao_lib_st *pstLib,
                                            dm_in const char *pcCell, dm_io dao_sv_st *pstOutIds)
{
  size_t uLen = (NULL != pcCell) ? strlen(pcCell) : 0u;
  size_t uPos = 0u;

  while (uPos < uLen)
  {
    size_t uStart = uPos;
    while ((uPos < uLen) && ((0 != islower((unsigned char)pcCell[uPos])) ||
                             (0 != isdigit((unsigned char)pcCell[uPos])) || ('-' == pcCell[uPos])))
    {
      uPos++;
    }
    if ((uPos - uStart >= 4u) && (NULL != memchr(pcCell + uStart, '-', uPos - uStart)))
    {
      char *pcTok = dao_strndup_tag(pcCell + uStart, uPos - uStart, DAO_MEM_TAG_SEARCH);
      if (NULL != pcTok)
      {
        if (NULL != dao_lib_get(pstLib, pcTok))
        {
          dao__sv_push_uniq(pstOutIds, pcTok);
        }
        dao_mem_free(pcTok);
      }
    }
    if (uPos == uStart)
    {
      uPos++;
    }
  }
  return;
}

typedef struct dao__tbl_match
{
  dao_sv_st stStageCards;
  dao_sv_st stAnyCards;
  size_t uStageHits;
  size_t uAnyHits;
} dao__tbl_match_st;

typedef struct dao__tbl_cols
{
  size_t uSubCol;
  size_t uStageCol;
  size_t uCardCol;
} dao__tbl_cols_st;

static void dao__detect_tbl_cols(dm_in const dao_sv_st *pstCols, dm_out dao__tbl_cols_st *pstOut)
{
  size_t uC = 0u;

  pstOut->uSubCol = 2u;
  pstOut->uStageCol = 1u;
  pstOut->uCardCol = (pstCols->uLen > 0u) ? (pstCols->uLen - 1u) : 0u;
  for (uC = 0u; uC < pstCols->uLen; uC++)
  {
    if (NULL != strstr(pstCols->ppcItems[uC], "\xe5\xb0\x8f\xe4\xbb\xbb\xe5\x8a\xa1"))
    {
      pstOut->uSubCol = uC;
    }
    else if ((NULL != strstr(pstCols->ppcItems[uC], "\xe9\x98\xb6\xe6\xae\xb5")) ||
             (NULL != strstr(pstCols->ppcItems[uC], "\xe5\xa4\xa7\xe4\xbb\xbb\xe5\x8a\xa1")))
    {
      pstOut->uStageCol = uC;
    }
    else if (NULL != strstr(pstCols->ppcItems[uC], "\xe5\x8d\xa1"))
    {
      pstOut->uCardCol = uC;
    }
  }
  return;
}

typedef struct dao__tbl_scan_ctx
{
  const dao_lib_st *pstLib;
  const char *pcWantNorm;
  const char *pcStage;
  const dao__tbl_cols_st *pstCols;
} dao__tbl_scan_ctx_st;

static void dao__match_team_row(dm_in const dao__tbl_scan_ctx_st *pstCtx,
                                dm_in const dao_sv_st *pstCells, dm_io dao__tbl_match_st *pstMatch)
{
  dao_sb_st stRowSub;
  bool_t bRowMatch = DM_FALSE;

  if ((DM_TRUE == dao__is_md_sep_row(pstCells)) || (pstCtx->pstCols->uSubCol >= pstCells->uLen) ||
      (pstCtx->pstCols->uCardCol >= pstCells->uLen))
  {
    return;
  }
  dao__norm_table_subtask(pstCells->ppcItems[pstCtx->pstCols->uSubCol], &stRowSub);
  if ((stRowSub.uLen > 0u) && ((NULL != strstr(stRowSub.pcData, pstCtx->pcWantNorm)) ||
                               (NULL != strstr(pstCtx->pcWantNorm, stRowSub.pcData))))
  {
    bRowMatch = DM_TRUE;
  }
  dao_sb_free(&stRowSub);
  if (DM_FALSE == bRowMatch)
  {
    return;
  }
  pstMatch->uAnyHits++;
  dao__extract_card_ids_from_cell(pstCtx->pstLib, pstCells->ppcItems[pstCtx->pstCols->uCardCol],
                                  &pstMatch->stAnyCards);
  if ((NULL != pstCtx->pcStage) && ('\0' != pstCtx->pcStage[0]) &&
      (pstCtx->pstCols->uStageCol < pstCells->uLen) &&
      (DM_TRUE ==
       dao__contains_ci(pstCells->ppcItems[pstCtx->pstCols->uStageCol], pstCtx->pcStage)))
  {
    pstMatch->uStageHits++;
    dao__extract_card_ids_from_cell(pstCtx->pstLib, pstCells->ppcItems[pstCtx->pstCols->uCardCol],
                                    &pstMatch->stStageCards);
  }
  return;
}

static void dao__scan_team_table(dm_in const dao_lib_st *pstLib, dm_in const dao_card_st *pstTeam,
                                 dm_in const char *pcSubtask, dm_in const char *pcStage,
                                 dm_out dao__tbl_match_st *pstMatch)
{
  dao_sb_st stWant;
  const char *pcCur = (NULL != pstTeam) ? pstTeam->pcBody : NULL;
  dao__tbl_cols_st stColsIdx;
  dao__tbl_scan_ctx_st stScanCtx;
  bool_t bInTable = DM_FALSE;

  dao_sv_init(&pstMatch->stStageCards);
  dao_sv_init(&pstMatch->stAnyCards);
  pstMatch->uStageHits = 0u;
  pstMatch->uAnyHits = 0u;
  memset(&stColsIdx, 0, sizeof(stColsIdx));
  if ((NULL == pcCur) || (NULL == pcSubtask) || ('\0' == pcSubtask[0]))
  {
    return;
  }
  dao__norm_table_subtask(pcSubtask, &stWant);
  if (0u == stWant.uLen)
  {
    dao_sb_free(&stWant);
    return;
  }
  stScanCtx.pstLib = pstLib;
  stScanCtx.pcWantNorm = stWant.pcData;
  stScanCtx.pcStage = pcStage;
  stScanCtx.pstCols = &stColsIdx;
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLen = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);

    if ((uLen > 0u) && ('\r' == pcCur[uLen - 1u]))
    {
      uLen--;
    }
    if ((uLen > 0u) && ('|' == pcCur[0]))
    {
      dao_sv_st stCells;
      dao__split_md_row(pcCur, uLen, &stCells);
      if (DM_FALSE == bInTable)
      {
        dao__detect_tbl_cols(&stCells, &stColsIdx);
        bInTable = DM_TRUE;
      }
      else
      {
        dao__match_team_row(&stScanCtx, &stCells, pstMatch);
      }
      dao_sv_free(&stCells);
    }
    else
    {
      bInTable = DM_FALSE;
    }
    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1;
  }
  dao_sb_free(&stWant);
  return;
}

typedef struct dao__rec_sink
{
  const dao_lib_st *pstLib;
  const dao_sv_st *pstStopped;
  uint8 u8Dom;
  dao_sv_st *pstSeen;
  dao_json_st *pstArr;
} dao__rec_sink_st;

static bool_t dao__push_start_rec(dm_io dao__rec_sink_st *pstSink, dm_in const char *pcCardId,
                                  dm_in const char *pcSource)
{
  const dao_card_st *pstCard = NULL;
  dao_sv_st stChain;
  dao_json_st *pstRow = NULL;

  if ((NULL == pcCardId) || (pstSink->pstArr->u.stArr.uLen >= DAO__START_REC_MAX) ||
      (DM_TRUE == dao__sv_has(pstSink->pstSeen, pcCardId)))
  {
    return DM_FALSE;
  }
  pstCard = dao_lib_get(pstSink->pstLib, pcCardId);
  if ((NULL == pstCard) || (DM_FALSE == dao__is_work_layer(pstCard->eLayer)) ||
      (DM_FALSE ==
       dao__card_eligible(pstSink->pstLib, pstCard, pstSink->u8Dom, pstSink->pstStopped)))
  {
    return DM_FALSE;
  }
  dao__collect_parent_chain(pstSink->pstLib, pstCard, &stChain);
  pstRow = dao_json_new_obj();
  dao_jset_str(pstRow, "id", pstCard->pcId);
  dao_jset_str(pstRow, "layer", dao_layer_zh(pstCard->eLayer));
  dao_jset_str(pstRow, "title", pstCard->pcTitle);
  dao_jset_str(pstRow, "source", pcSource);
  dao_jset_sv(pstRow, "parent", &stChain);
  (void)dao_json_arr_push(pstSink->pstArr, pstRow);
  dao__sv_push_uniq(pstSink->pstSeen, pstCard->pcId);
  dao_sv_free(&stChain);
  return DM_TRUE;
}

static void dao__add_team_recs(dm_in const dao_call_ctx_st *pstC,
                               dm_in const dao_rec_start_hint_st *pstHint,
                               dm_io dao__rec_sink_st *pstSink)
{
  dao_sb_st stRole;
  const dao_card_st *pstTeam = NULL;
  dao__tbl_match_st stTm;
  const dao_sv_st *pstPicked = NULL;
  size_t uAdded = 0u;
  size_t uIdx = 0u;

  dao_sb_init(&stRole);
  (void)dao_actor_post(pstC->pstActor->pcName, &stRole);
  pstTeam = dao__find_team_card(pstC->pstLib, stRole.pcData, pstSink->u8Dom);
  dao_sb_free(&stRole);
  if (NULL == pstTeam)
  {
    return;
  }
  dao__scan_team_table(pstC->pstLib, pstTeam, pstHint->pcSubtask, pstHint->pcStage, &stTm);
  if (1u == stTm.uAnyHits)
  {
    pstPicked = &stTm.stAnyCards;
  }
  else if ((stTm.uStageHits > 0u) && (stTm.stStageCards.uLen > 0u))
  {
    pstPicked = &stTm.stStageCards;
  }
  if (NULL != pstPicked)
  {
    for (uIdx = 0u; uIdx < pstPicked->uLen; uIdx++)
    {
      if (DM_TRUE == dao__push_start_rec(pstSink, pstPicked->ppcItems[uIdx], "team_card"))
      {
        uAdded++;
      }
    }
  }
  if (0u == uAdded)
  {
    for (uIdx = 0u; uIdx < pstTeam->stUses.uLen; uIdx++)
    {
      (void)dao__push_start_rec(pstSink, pstTeam->stUses.ppcItems[uIdx], "team_card");
    }
  }
  dao_sv_free(&stTm.stStageCards);
  dao_sv_free(&stTm.stAnyCards);
  return;
}

static void dao__add_history_recs(dm_in const dao_call_ctx_st *pstC,
                                  dm_in const dao_rec_start_hint_st *pstHint,
                                  dm_io dao__rec_sink_st *pstSink)
{
  const dao_task_st *pstPrev =
      dao_sess_last_chain(pstC->pstState, pstHint->pcSubtask, pstC->pstActor->pcName);
  size_t uIdx = 0u;

  if (NULL == pstPrev)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstPrev->uStepsLen; uIdx++)
  {
    const dao_step_st *pstS = &pstPrev->pstSteps[uIdx];
    if ((DAO_STEP_SELECTED == pstS->eHow) && (NULL != pstS->pcCard))
    {
      (void)dao__push_start_rec(pstSink, pstS->pcCard, "history");
    }
  }
  return;
}

static void dao__add_goal_recs(dm_io dao_call_ctx_st *pstC,
                               dm_in const dao_rec_start_hint_st *pstHint,
                               dm_io dao__rec_sink_st *pstSink)
{
  dao_sb_st stQ;
  dao_sb_st stPostPrefix;
  dao_search_filter_st stF;
  dao_search_result_st stRes;
  size_t uIdx = 0u;

  if (pstSink->pstArr->u.stArr.uLen >= DAO__START_REC_MAX)
  {
    return;
  }
  dao_sb_init(&stQ);
  if ((NULL != pstHint->pcSubtask) && ('\0' != pstHint->pcSubtask[0]))
  {
    (void)dao_sb_append(&stQ, pstHint->pcSubtask);
  }
  if ((NULL != pstHint->pcGoal) && ('\0' != pstHint->pcGoal[0]))
  {
    if (stQ.uLen > 0u)
    {
      (void)dao_sb_append_ch(&stQ, ' ');
    }
    (void)dao_sb_append(&stQ, pstHint->pcGoal);
  }
  if (0u == stQ.uLen)
  {
    dao_sb_free(&stQ);
    return;
  }
  dao_sb_init(&stPostPrefix);
  (void)dao_actor_post(pstC->pstActor->pcName, &stPostPrefix);
  memset(&stF, 0, sizeof(stF));
  stF.eLayer = DAO_LAYER_NONE;
  stF.bFilterDomain = DM_TRUE;
  stF.u8Domain = pstSink->u8Dom;
  stF.pcPost = (stPostPrefix.uLen > 0u) ? stPostPrefix.pcData : pstC->pstActor->pcName;
  stF.pcSubtask = pstHint->pcSubtask;
  stF.uLimit = (pstC->pstLib->uLen > 0u) ? pstC->pstLib->uLen : DAO__START_REC_MAX;
  stF.pstCfg = pstC->pstCfg;
  stF.pstScores = dao_cctx_scores(pstC);
  memset(&stRes, 0, sizeof(stRes));
  if (DAO_ERR_OK == dao_search_run(pstC->pstLib, stQ.pcData, &stF, &stRes))
  {
    for (uIdx = 0u; (uIdx < stRes.uLen) && (pstSink->pstArr->u.stArr.uLen < DAO__START_REC_MAX);
         uIdx++)
    {
      if (NULL != stRes.pstItems[uIdx].pstCard)
      {
        (void)dao__push_start_rec(pstSink, stRes.pstItems[uIdx].pstCard->pcId, "goal_match");
      }
    }
    dao_search_result_free(&stRes);
  }
  dao_sb_free(&stPostPrefix);
  dao_sb_free(&stQ);
  return;
}

static dao_json_st *dao__build_start_candidates(dm_in const dao_lib_st *pstLib, dm_in uint8 u8Dom,
                                                dm_in const dao_sv_st *pstStopped)
{
  const dao_card_st **ppstDaos = NULL;
  size_t uLen = 0u;
  size_t uCap = 0u;
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstCard = &pstLib->pstCards[uIdx];
    if ((DAO_LAYER_DAO == pstCard->eLayer) &&
        (DM_TRUE == dao__card_eligible(pstLib, pstCard, u8Dom, pstStopped)))
    {
      (void)dao__push_card_ptr(&ppstDaos, &uLen, &uCap, pstCard);
    }
  }
  if (uLen > 1u)
  {
    qsort((void *)ppstDaos, uLen, sizeof(const dao_card_st *), dao__cmp_card_ptr);
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    const dao_card_st *pstCard = ppstDaos[uIdx];
    dao_json_st *pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "id", pstCard->pcId);
    dao_jset_str(pstRow, "layer", dao_layer_zh(pstCard->eLayer));
    dao_jset_str(pstRow, "title", pstCard->pcTitle);
    dao_jset_str(pstRow, "use_when", pstCard->pcUseWhen);
    dao_jset_str(pstRow, "not_when", pstCard->pcNotWhen);
    (void)dao_json_arr_push(pstArr, pstRow);
  }
  dao_mem_free((void *)ppstDaos);
  return pstArr;
}

static void dao__push_ti_hint(dm_in const dao_card_st *pstCard, dm_io dao_sv_st *pstSeen,
                              dm_io dao_json_st *pstArr)
{
  dao_json_st *pstRow = NULL;

  if ((NULL == pstCard) || (pstArr->u.stArr.uLen >= DAO__TI_HINTS_MAX) ||
      (DM_TRUE == dao__sv_has(pstSeen, pstCard->pcId)))
  {
    return;
  }
  pstRow = dao_json_new_obj();
  dao_jset_str(pstRow, "id", pstCard->pcId);
  dao_jset_str(pstRow, "layer", dao_layer_zh(pstCard->eLayer));
  dao_jset_str(pstRow, "title", pstCard->pcTitle);
  dao_jset_str(pstRow, "use_when", pstCard->pcUseWhen);
  (void)dao_json_arr_push(pstArr, pstRow);
  dao__sv_push_uniq(pstSeen, pstCard->pcId);
  return;
}

static void dao__append_ti_search_hints(dm_io dao_call_ctx_st *pstC,
                                        dm_in const dao_rec_start_hint_st *pstHint,
                                        dm_in const dao_sv_st *pstStopped, dm_io dao_sv_st *pstSeen,
                                        dm_io dao_json_st *pstArr)
{
  dao_sb_st stQ;
  dao_search_filter_st stF;
  dao_search_result_st stRes;
  size_t uIdx = 0u;

  if (pstArr->u.stArr.uLen >= DAO__TI_HINTS_MAX)
  {
    return;
  }
  dao_sb_init(&stQ);
  if ((NULL != pstHint->pcSubtask) && ('\0' != pstHint->pcSubtask[0]))
  {
    (void)dao_sb_append(&stQ, pstHint->pcSubtask);
  }
  if ((NULL != pstHint->pcGoal) && ('\0' != pstHint->pcGoal[0]))
  {
    if (stQ.uLen > 0u)
    {
      (void)dao_sb_append_ch(&stQ, ' ');
    }
    (void)dao_sb_append(&stQ, pstHint->pcGoal);
  }
  if (0u == stQ.uLen)
  {
    dao_sb_free(&stQ);
    return;
  }
  memset(&stF, 0, sizeof(stF));
  stF.eLayer = DAO_LAYER_NONE;
  stF.bFilterDomain = DM_TRUE;
  stF.u8Domain = DAO_DOMAIN_TI;
  stF.uLimit = DAO__TI_HINTS_MAX;
  stF.pstCfg = pstC->pstCfg;
  stF.pstScores = dao_cctx_scores(pstC);
  memset(&stRes, 0, sizeof(stRes));
  if (DAO_ERR_OK == dao_search_run(pstC->pstLib, stQ.pcData, &stF, &stRes))
  {
    for (uIdx = 0u; (uIdx < stRes.uLen) && (pstArr->u.stArr.uLen < DAO__TI_HINTS_MAX); uIdx++)
    {
      const dao_card_st *pstCard = stRes.pstItems[uIdx].pstCard;
      if ((stRes.pstItems[uIdx].dMatching >= DAO__TI_HINT_MATCH_MIN) &&
          (DM_TRUE == dao__card_eligible(pstC->pstLib, pstCard, DAO_DOMAIN_TI, pstStopped)))
      {
        dao__push_ti_hint(pstCard, pstSeen, pstArr);
      }
    }
    dao_search_result_free(&stRes);
  }
  dao_sb_free(&stQ);
  return;
}

static dao_json_st *dao__build_ti_hints(dm_io dao_call_ctx_st *pstC,
                                        dm_in const dao_rec_start_hint_st *pstHint,
                                        dm_in const dao_sv_st *pstStopped)
{
  static const char *const apcQcAnchors[6] = {"shu-ti-blind-review", "shu-ti-handoff",
                                              "fa-ti-judge",         "fa-ti-revise",
                                              "fa-ti-build",         "fa-ti-oss-export"};
  static const char *const apcDirAnchors[6] = {"fa-ti-judge",         "shu-ti-handoff",
                                               "shu-ti-blind-review", "fa-ti-revise",
                                               "fa-ti-build",         "fa-ti-oss-export"};
  const char *const *ppcAnchors =
      (DAO_ROLE_QC == pstC->pstActor->eRole) ? apcQcAnchors : apcDirAnchors;
  dao_json_st *pstArr = dao_json_new_arr();
  dao_sv_st stSeen;
  size_t uIdx = 0u;

  dao_sv_init(&stSeen);
  for (uIdx = 0u; uIdx < 6u; uIdx++)
  {
    const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, ppcAnchors[uIdx]);
    if ((NULL != pstCard) &&
        (DM_TRUE == dao__card_eligible(pstC->pstLib, pstCard, DAO_DOMAIN_TI, pstStopped)))
    {
      dao__push_ti_hint(pstCard, &stSeen, pstArr);
    }
  }
  dao__append_ti_search_hints(pstC, pstHint, pstStopped, &stSeen, pstArr);
  dao_sv_free(&stSeen);
  return pstArr;
}

void dao_rec_attach_start_hints(dm_io dao_call_ctx_st *pstC,
                                dm_in const dao_rec_start_hint_st *pstHint,
                                dm_io dao_json_st *pstOut)
{
  uint8 u8Dom = DAO_DOMAIN_YONG;
  dao_sv_st stStopped;
  dao_sv_st stSeen;
  dao_json_st *pstCands = NULL;
  dao_json_st *pstRecs = NULL;
  dao__rec_sink_st stSink;

  if ((NULL == pstC) || (NULL == pstHint) || (NULL == pstOut))
  {
    return;
  }
  u8Dom = dao__domain_from_str(pstHint->pcDomain);
  dao__collect_stopped_cards(pstC, &stStopped);
  dao_jset_str(pstOut, "next_layer", dao_layer_zh(DAO_LAYER_DAO));

  pstCands = dao__build_start_candidates(pstC->pstLib, u8Dom, &stStopped);
  (void)dao_json_obj_set(pstOut, "candidates", pstCands);

  dao_sv_init(&stSeen);
  pstRecs = dao_json_new_arr();
  stSink.pstLib = pstC->pstLib;
  stSink.pstStopped = &stStopped;
  stSink.u8Dom = u8Dom;
  stSink.pstSeen = &stSeen;
  stSink.pstArr = pstRecs;
  dao__add_team_recs(pstC, pstHint, &stSink);
  dao__add_history_recs(pstC, pstHint, &stSink);
  dao__add_goal_recs(pstC, pstHint, &stSink);
  (void)dao_json_obj_set(pstOut, "recommended", pstRecs);
  dao_sv_free(&stSeen);

  if ((DAO_DOMAIN_YONG == u8Dom) &&
      ((DAO_ROLE_DIRECTOR == pstC->pstActor->eRole) || (DAO_ROLE_QC == pstC->pstActor->eRole)))
  {
    dao_json_st *pstTi = dao__build_ti_hints(pstC, pstHint, &stStopped);
    if (pstTi->u.stArr.uLen > 0u)
    {
      (void)dao_json_obj_set(pstOut, "ti_hints", pstTi);
    }
    else
    {
      dao_json_free(pstTi);
    }
  }
  dao_sv_free(&stStopped);
  return;
}
