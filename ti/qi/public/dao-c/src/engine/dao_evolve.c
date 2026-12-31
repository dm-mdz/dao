/**
 ******************************************************************************
 * @file    dao_evolve.c
 * @author  dao
 * @version 0.2.0
 * @brief   进化触发、草稿起草/作废/查询、待处理队列与分级审批（对齐 evolve.rs）。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <ctype.h>  /* isspace */
#include <math.h>   /* fabs */
#include <stdarg.h> /* va_list / va_start / va_end */
#include <stdio.h>  /* snprintf / vsnprintf */
#include <stdlib.h> /* strtol */
#include <string.h> /* strcmp / strncmp / strlen / strstr / memset */

#define DAO_Z_APPROVE "\xe6\x89\xb9\xe5\x87\x86"
#define DAO_Z_REJECT "\xe9\xa9\xb3\xe5\x9b\x9e"
#define DAO_Z_SETLV "\xe5\xae\x9a\xe7\xad\x89\xe7\xba\xa7"
#define DAO_Z_SUBST "\xe5\xae\x9e\xe8\xb4\xa8"
#define DAO_Z_NEW "\xe6\x96\xb0\xe5\x8d\xa1"
#define DAO_Z_EDIT "\xe6\x94\xb9\xe5\x8d\xa1"
#define DAO_Z_RETIRE "\xe9\x80\x80\xe5\xbd\xb9"
#define DAO_Z_MERGE "\xe5\x90\x88\xe5\xb9\xb6"
#define DAO_Z_REPLACE "\xe6\x9b\xbf\xe6\x8d\xa2"
#define DAO_Z_CFG "\xe6\x94\xb9\xe9\x85\x8d\xe7\xbd\xae"
#define DAO_Z_PENDING "\xe5\xbe\x85\xe5\xa4\x84\xe7\x90\x86"
#define DAO_Z_SWAY "\xe6\x91\x87\xe6\x91\x86"
#define DAO_Z_HDR "\xe5\x8d\xa1\xe5\xa4\xb4\xe4\xb8\x8d\xe5\x87\x86"

/* ==========================================================================
 * 审批路由、草稿状态机与卡头字段修改
 * ========================================================================== */

const char *dao_draft_status_zh(dm_in dao_draft_status_kind_et eKind)
{
  static const char *const apcZh[7] = {
      "\xe4\xbd\x9c\xe5\xba\x9f",
      "\xe9\xa9\xb3\xe5\x9b\x9e",
      "\xe7\xad\x89\xe6\x80\xbb\xe7\x9b\x91\xe5\xae\x9a\xe7\xad\x89\xe7\xba\xa7",
      "\xe7\xad\x89\xe6\x80\xbb\xe7\x9b\x91\xe6\x89\xb9",
      "\xe7\xad\x89\xe7\x94\xa8\xe6\x88\xb7\xe6\x89\xb9",
      "\xe5\xb7\xb2\xe6\x89\xb9\xe5\xbe\x85\xe5\x86\x99\xe5\x85\xa5",
      "\xe5\xb7\xb2\xe5\x86\x99\xe5\x85\xa5"};

  return ((int)eKind >= 0 && (int)eKind < 7) ? apcZh[(int)eKind] : "";
}

static bool_t dao__pat_eq(dm_in const char *pcPat, dm_in const char *pcVal)
{
  if ((NULL == pcPat) || (0 == strcmp(pcPat, "*")))
  {
    return DM_TRUE;
  }
  return ((NULL != pcVal) && (0 == strcmp(pcPat, pcVal))) ? DM_TRUE : DM_FALSE;
}

const dao_cfg_approval_st *dao_evolve_route(dm_in const dao_config_st *pstCfg,
                                            dm_in const dao_draft_st *pstDraft)
{
  static const dao_cfg_approval_st s_stUserRule = {"*", "*", "*", "\xe7\x94\xa8\xe6\x88\xb7", 0u};
  static const dao_cfg_approval_st s_stLevelRule = {"*", "*", "*",
                                                    "\xe6\x8c\x89\xe7\xad\x89\xe7\xba\xa7", 0u};
  static const dao_cfg_approval_st s_stDirRule = {"*", "*", "*", "\xe6\x80\xbb\xe7\x9b\x91", 0u};
  const char *pcLayer = NULL;
  const char *pcDomain = NULL;
  const char *pcKind = NULL;
  size_t uIdx = 0u;

  if ((NULL == pstCfg) || (NULL == pstDraft))
  {
    return &s_stDirRule;
  }
  pcKind = (NULL != pstDraft->pcKind) ? pstDraft->pcKind : "";
  pcLayer = (0 == strcmp(pcKind, "\xe6\x94\xb9\xe9\x85\x8d\xe7\xbd\xae"))
                ? "\xe9\x85\x8d\xe7\xbd\xae"
                : ((NULL != pstDraft->pcLayer) ? pstDraft->pcLayer : "");
  pcDomain = (NULL != pstDraft->pcDomain) ? pstDraft->pcDomain : "\xe7\x94\xa8";

  if ((0 == strcmp(pcKind, "\xe6\x96\xb0\xe5\x8d\xa1")) && (NULL != pstDraft->pcGap) &&
      (DM_TRUE == dao_userops_is_request(pstDraft->pcGap)))
  {
    return &s_stUserRule;
  }
  for (uIdx = 0u; uIdx < pstCfg->uApprovalLen; uIdx++)
  {
    const dao_cfg_approval_st *pstR = &pstCfg->pstApprovals[uIdx];
    if ((DM_TRUE == dao__pat_eq(pstR->pcLayer, pcLayer)) &&
        (DM_TRUE == dao__pat_eq(pstR->pcDomain, pcDomain)) &&
        (DM_TRUE == dao__pat_eq(pstR->pcAction, pcKind)))
    {
      return pstR;
    }
  }
  if ((0 == strcmp(pcLayer, "\xe9\x81\x93")) || (0 == strcmp(pcLayer, "\xe6\xb3\x95")))
  {
    return &s_stLevelRule;
  }
  if (0 == strcmp(pcLayer, "\xe9\x85\x8d\xe7\xbd\xae"))
  {
    return &s_stUserRule;
  }
  return &s_stDirRule;
}

static const dao_approval_rec_st *dao__last_app(dm_in const dao_draft_st *pstD,
                                                dm_in bool_t bUserOnly, dm_in bool_t bLevelOnly)
{
  size_t uIdx = 0u;

  for (uIdx = pstD->uAppsLen; uIdx > 0u; uIdx--)
  {
    const dao_approval_rec_st *pstA = &pstD->pstApps[uIdx - 1u];
    if (NULL == pstA->pcDecision)
    {
      continue;
    }
    if (DM_TRUE == bLevelOnly)
    {
      if ((0 == strcmp(pstA->pcDecision, DAO_Z_SETLV)) && (NULL != pstA->pcLevel))
      {
        return pstA;
      }
      continue;
    }
    if ((0 != strcmp(pstA->pcDecision, DAO_Z_APPROVE)) &&
        (0 != strcmp(pstA->pcDecision, DAO_Z_REJECT)))
    {
      continue;
    }
    if ((DM_FALSE == bUserOnly) ||
        ((DM_TRUE == pstA->bHasActor) && (DAO_ROLE_USER == pstA->stActor.eRole)))
    {
      return pstA;
    }
  }
  return NULL;
}

void dao_evolve_draft_status(dm_in const dao_call_ctx_st *pstC, dm_in const dao_draft_st *pstD,
                             dm_out dao_draft_status_st *pstOut)
{
  const dao_cfg_approval_st *pstRule = NULL;
  const dao_approval_rec_st *pstDec = NULL;
  bool_t bUserOnly = DM_FALSE;

  memset(pstOut, 0, sizeof(*pstOut));
  if (DM_TRUE == pstD->bWritten)
  {
    pstOut->eKind = DAO_DST_WRITTEN;
    return;
  }
  if (NULL != pstD->pcVoided)
  {
    pstOut->eKind = DAO_DST_VOIDED;
    (void)snprintf(pstOut->acDetail, sizeof(pstOut->acDetail), "%s", pstD->pcVoided);
    return;
  }
  pstRule = dao_evolve_route(pstC->pstCfg, pstD);
  if ((NULL != pstRule->pcApprover) &&
      (0 == strcmp(pstRule->pcApprover, "\xe7\x94\xa8\xe6\x88\xb7")))
  {
    bUserOnly = DM_TRUE;
  }
  else if ((NULL != pstRule->pcApprover) &&
           (0 == strcmp(pstRule->pcApprover, "\xe6\x8c\x89\xe7\xad\x89\xe7\xba\xa7")))
  {
    const dao_approval_rec_st *pstLv = dao__last_app(pstD, DM_FALSE, DM_TRUE);
    if (NULL == pstLv)
    {
      pstOut->eKind = DAO_DST_AWAIT_LEVEL;
      return;
    }
    (void)snprintf(pstOut->acLevel, sizeof(pstOut->acLevel), "%s", pstLv->pcLevel);
    if (dao_prob_level_parse(pstLv->pcLevel) >=
        dao_prob_level_parse(pstC->pstCfg->stEvolve.pcUserFromLevel))
    {
      bUserOnly = DM_TRUE;
      pstOut->bStop = DM_TRUE;
    }
  }
  pstDec = dao__last_app(pstD, bUserOnly, DM_FALSE);
  if (NULL == pstDec)
  {
    pstOut->eKind = (DM_TRUE == bUserOnly) ? DAO_DST_AWAIT_USER : DAO_DST_AWAIT_DIRECTOR;
    return;
  }
  pstOut->bStop = DM_FALSE;
  if (0 == strcmp(pstDec->pcDecision, DAO_Z_APPROVE))
  {
    pstOut->eKind = DAO_DST_APPROVED;
    pstOut->bOnBehalf = pstDec->bOnBehalf;
  }
  else
  {
    pstOut->eKind = DAO_DST_REJECTED;
    (void)snprintf(pstOut->acDetail, sizeof(pstOut->acDetail), "%s",
                   (NULL != pstDec->pcNote) ? pstDec->pcNote : "");
  }
  return;
}

static bool_t dao__sv_intersects(dm_in const dao_sv_st *pstA, dm_in const dao_sv_st *pstB)
{
  size_t uK = 0u;

  for (uK = 0u; uK < pstA->uLen; uK++)
  {
    if (DM_TRUE == dao_sv_contains(pstB, pstA->ppcItems[uK]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

bool_t dao_evolve_cards_in_use(dm_in const dao_call_ctx_st *pstC, dm_in const dao_sv_st *pstIds,
                               dm_io dao_sv_st *pstTaskIds)
{
  int64 i64Now = dao_cctx_now(pstC);
  int64 i64Stale = (int64)pstC->pstCfg->stSession.u64OverdueHours * 3600000LL;
  size_t uIdx = 0u;
  bool_t bFound = DM_FALSE;

  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    dao_sv_st stChosen;
    if ((DM_FALSE == dao_state_task_is_open(pstT)) ||
        ((NULL != pstT->pcDomain) && (0 == strcmp(pstT->pcDomain, "\xe4\xbd\x93"))) ||
        (DAO_PEND_NONE != pstT->stPending.eKind) || (NULL != pstT->pcWaiting) ||
        ((i64Now - pstT->i64LastActivity) > i64Stale))
    {
      continue;
    }
    dao_sv_init(&stChosen);
    (void)dao_state_task_chosen_cards(pstT, &stChosen);
    if (DM_TRUE == dao__sv_intersects(pstIds, &stChosen))
    {
      if (NULL != pstTaskIds)
      {
        (void)dao_sv_push(pstTaskIds, pstT->pcId);
      }
      bFound = DM_TRUE;
    }
    dao_sv_free(&stChosen);
  }
  return bFound;
}

static dao_prob_level_et dao__max_lv(dm_in dao_prob_level_et eCur, dm_in const char *pcLv)
{
  dao_prob_level_et eNext = (NULL != pcLv) ? dao_prob_level_parse(pcLv) : DAO_PROB_NONE;

  if ((eNext >= DAO_PROB_NONE) && (eNext <= DAO_PROB_SEVERE) && (eNext > eCur))
  {
    return eNext;
  }
  return eCur;
}

static dao_prob_level_et dao__draft_effective_level(dm_in const dao_call_ctx_st *pstC,
                                                    dm_in const dao_draft_st *pstDraft)
{
  dao_prob_level_et eMax = DAO_PROB_NONE;
  size_t uIdx = 0u;

  if (DM_TRUE == pstDraft->bSevere)
  {
    return DAO_PROB_SEVERE;
  }
  eMax = dao__max_lv(eMax, pstDraft->pcLevel);
  {
    const dao_approval_rec_st *pstLv = dao__last_app(pstDraft, DM_FALSE, DM_TRUE);
    eMax = dao__max_lv(eMax, (NULL != pstLv) ? pstLv->pcLevel : NULL);
  }
  if (pstDraft->stProblems.uLen > 0u)
  {
    dao_problem_list_st stProbs;
    dao_prob_compute(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stProbs);
    for (uIdx = 0u; uIdx < stProbs.uLen; uIdx++)
    {
      if ((DM_TRUE == dao_sv_contains(&pstDraft->stProblems, stProbs.pstItems[uIdx].pcId)) &&
          (stProbs.pstItems[uIdx].eLevel > eMax))
      {
        eMax = stProbs.pstItems[uIdx].eLevel;
      }
    }
    dao_prob_list_free(&stProbs);
  }
  return eMax;
}

bool_t dao_evolve_hold_until_wrapup(dm_in const dao_call_ctx_st *pstC,
                                    dm_in const dao_draft_st *pstDraft,
                                    dm_out dao_sb_st *pstOutReason)
{
  dao_sv_st stIds;
  dao_sv_st stUsers;
  bool_t bHold = DM_FALSE;
  size_t uIdx = 0u;

  if (NULL != pstOutReason)
  {
    dao_sb_init(pstOutReason);
  }
  if ((NULL == pstDraft->pcKind) || (0 == strcmp(pstDraft->pcKind, DAO_Z_NEW)) ||
      (0 == strcmp(pstDraft->pcKind, DAO_Z_CFG)) ||
      (dao__draft_effective_level(pstC, pstDraft) >= DAO_PROB_MEDIUM))
  {
    return DM_FALSE;
  }
  dao_sv_init(&stIds);
  dao_sv_init(&stUsers);
  if (NULL != pstDraft->pcCard)
  {
    (void)dao_sv_push(&stIds, pstDraft->pcCard);
  }
  for (uIdx = 0u; uIdx < pstDraft->stCards.uLen; uIdx++)
  {
    (void)dao_sv_push(&stIds, pstDraft->stCards.ppcItems[uIdx]);
  }
  bHold = dao_evolve_cards_in_use(pstC, &stIds, &stUsers);
  if ((DM_TRUE == bHold) && (NULL != pstOutReason))
  {
    (void)dao_sb_appendf(
        pstOutReason,
        "card is currently in use by %zu open task(s); director may dao_abandon stale tasks",
        stUsers.uLen);
  }
  dao_sv_free(&stIds);
  dao_sv_free(&stUsers);
  return bHold;
}

/* ==========================================================================
 * 14 类进化触发器、漏填与停工清单
 * ========================================================================== */

static size_t dao__kv_inc(dm_io dao_kvlist_st *pstKv, dm_in const char *pcKey)
{
  const char *pcOld = dao_kv_get(pstKv, pcKey);
  size_t uN = (NULL != pcOld) ? ((size_t)strtol(pcOld, NULL, 10) + 1u) : 1u;
  char acN[24];

  (void)snprintf(acN, sizeof(acN), "%zu", uN);
  (void)dao_kv_set(pstKv, pcKey, acN);
  return uN;
}

typedef struct dao__trig_sink
{
  dao_call_ctx_st *pstC;
  dao_json_st *pstLoud;
  dao_kvlist_st *pstQuietCnt;
  dao_json_st *pstQuietItems;
} dao__trig_sink_st;

static void dao__trigf(dm_io dao__trig_sink_st *pstSink, dm_in const char *pcKind,
                       dm_in const char *pcSubKey, dm_in const char *pcFmt, ...)
{
  char acKey[224];
  char acTxt[224];
  dao_json_st *pstT = NULL;
  bool_t bQuiet = DM_FALSE;
  va_list stAp;

  (void)snprintf(acKey, sizeof(acKey), "trg:%s:%s", pcKind, pcSubKey);
  dao_utf8_trim_tail(acKey);
  if (NULL != dao_kv_get(&pstSink->pstC->pstState->stClosedTrigs, acKey))
  {
    return;
  }
  bQuiet = dao_sv_contains(&pstSink->pstC->pstCfg->stEvolve.stQuietTriggers, pcKind);
  if (DM_TRUE == bQuiet)
  {
    (void)dao__kv_inc(pstSink->pstQuietCnt, pcKind);
    if (NULL == pstSink->pstQuietItems)
    {
      return;
    }
  }
  va_start(stAp, pcFmt);
  (void)vsnprintf(acTxt, sizeof(acTxt), pcFmt, stAp);
  va_end(stAp);
  dao_utf8_trim_tail(acTxt);
  pstT = dao_json_new_obj();
  dao_jset_str(pstT, "key", acKey);
  dao_jset_str(pstT, "kind", pcKind);
  dao_jset_str(pstT, "text", acTxt);
  (void)dao_json_arr_push((DM_TRUE == bQuiet) ? pstSink->pstQuietItems : pstSink->pstLoud, pstT);
  return;
}

static size_t dao__card_sway_rejects(dm_in const dao_state_st *pstSt, dm_in const char *pcCid)
{
  size_t uRej = 0u;
  size_t uD = 0u;

  for (uD = 0u; uD < pstSt->uDraftsLen; uD++)
  {
    const dao_draft_st *pstD = &pstSt->pstDrafts[uD];
    size_t uA = 0u;
    if ((NULL == pstD->pcCard) || (0 != strcmp(pstD->pcCard, pcCid)))
    {
      continue;
    }
    for (uA = 0u; uA < pstD->uAppsLen; uA++)
    {
      if ((NULL != pstD->pstApps[uA].pcDecision) &&
          (0 == strcmp(pstD->pstApps[uA].pcDecision, DAO_Z_REJECT)))
      {
        uRej++;
      }
    }
  }
  return uRej;
}

static void dao__trig_check_worse_rev(dm_in const dao_card_score_st *pstS,
                                      dm_in const dao_attr_list_st *pstAtts,
                                      dm_io dao__trig_sink_st *pstSink)
{
  const dao_call_ctx_st *pstC = pstSink->pstC;
  int64 i64Rev = 0;
  uint32 u32Ver = 0u;
  bool_t bWorse = DM_FALSE;
  size_t uW = 0u;

  for (uW = 0u; uW < pstC->pstState->uWritesLen; uW++)
  {
    const dao_written_st *pstW = &pstC->pstState->pstWrites[uW];
    if ((NULL != pstW->pcCard) && (0 == strcmp(pstW->pcCard, pstS->pcId)) &&
        (NULL != pstW->pcChange) && (0 == strcmp(pstW->pcChange, DAO_Z_SUBST)) &&
        (pstW->i64At >= i64Rev))
    {
      i64Rev = pstW->i64At;
      u32Ver = pstW->u32ToVer;
    }
  }
  if (i64Rev <= 0)
  {
    return;
  }
  bWorse = ((pstS->dScore + 5.0) < pstC->pstCfg->stScore.dPrior) ? DM_TRUE : DM_FALSE;
  for (uW = 0u; (DM_FALSE == bWorse) && (uW < pstAtts->uLen); uW++)
  {
    const dao_attribution_st *pstA = &pstAtts->pstItems[uW];
    if ((NULL != pstA->pcCard) && (0 == strcmp(pstA->pcCard, pstS->pcId)) &&
        (pstA->i64At >= i64Rev) && (pstA->eLevel >= DAO_PROB_MEDIUM) &&
        (DM_TRUE == dao_reason_deducts(pstA->eReason)))
    {
      bWorse = DM_TRUE;
    }
  }
  if (DM_TRUE == bWorse)
  {
    char acSub[128];
    (void)snprintf(acSub, sizeof(acSub), "%s:v%u", pstS->pcId, (unsigned)u32Ver);
    dao__trigf(pstSink, "\xe6\x96\xb0\xe7\x89\x88\xe6\xaf\x94\xe6\x97\xa7\xe7\x89\x88\xe5\xb7\xae",
               acSub, "%s v%u degraded (%.1f)", pstS->pcId, (unsigned)u32Ver, pstS->dScore);
  }
  return;
}

static void dao__trig_score_and_revise(dm_in const dao_scores_st *pstScores,
                                       dm_in const dao_attr_list_st *pstAtts,
                                       dm_io dao__trig_sink_st *pstSink)
{
  const dao_call_ctx_st *pstC = pstSink->pstC;
  int64 i64Now = dao_cctx_now(pstC);
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstScores->uLen; uIdx++)
  {
    const dao_card_score_st *pstS = &pstScores->pstItems[uIdx];
    const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, pstS->pcId);
    double dMinU =
        ((int)pstS->eLayer < 5) ? pstC->pstCfg->stScore.adMinUses[(int)pstS->eLayer] : 3.0;
    if ((NULL != pstCard) && (DAO_LIFE_RETIRED == pstCard->u32Lifecycle))
    {
      continue;
    }
    if (DM_TRUE == pstS->bSevere)
    {
      dao__trigf(pstSink, "\xe4\xb8\xa5\xe9\x87\x8d", pstS->pcId, "%s severe problem", pstS->pcId);
    }
    if (DAO_GRADE_WEAK == pstS->eState)
    {
      dao__trigf(pstSink, "\xe5\xbe\x85\xe6\xb7\x98\xe6\xb1\xb0", pstS->pcId,
                 "%s score %.1f below doubt", pstS->pcId, pstS->dScore);
    }
    if ((DAO_GRADE_TRIAL == pstS->eState) && (pstS->u32Uses > 0u) && ((double)pstS->u32Uses >= dMinU))
    {
      dao__trigf(pstSink,
                 "\xe8\xaf\x95\xe8\xa1\x8c\xe7\x94\xa8\xe5\xa4\x9f\xe6\xac\xa1\xe6\x95\xb0",
                 pstS->pcId, "%s trial reached %u uses", pstS->pcId, (unsigned)pstS->u32Uses);
    }
    if (DM_TRUE == pstS->bLongUnused)
    {
      uint64 uThreshDays = pstC->pstCfg->stScore.u64LongUnusedDays;
      if (DM_FALSE == pstS->bHasLastUsed)
      {
        uint64 uSpanDays =
            ((DM_TRUE == pstC->pstState->bHasFirstTs) && (i64Now > pstC->pstState->i64FirstTs))
                ? (uint64)((i64Now - pstC->pstState->i64FirstTs) / 86400000LL)
                : uThreshDays;
        dao__trigf(pstSink, "\xe5\xbe\x88\xe4\xb9\x85\xe6\xb2\xa1\xe7\x94\xa8", pstS->pcId,
                   "%s never used across %llu days", pstS->pcId, (unsigned long long)uSpanDays);
      }
      else
      {
        uint64 uElapsedDays = (i64Now > pstS->i64LastUsed)
                                  ? (uint64)((i64Now - pstS->i64LastUsed) / 86400000LL)
                                  : 0u;
        if (uElapsedDays >= uThreshDays)
        {
          dao__trigf(pstSink, "\xe5\xbe\x88\xe4\xb9\x85\xe6\xb2\xa1\xe7\x94\xa8", pstS->pcId,
                     "%s unused for %llu days (threshold=%llu days)", pstS->pcId,
                     (unsigned long long)uElapsedDays, (unsigned long long)uThreshDays);
        }
        else
        {
          dao__trigf(pstSink, "\xe5\xbe\x88\xe4\xb9\x85\xe6\xb2\xa1\xe7\x94\xa8", pstS->pcId,
                     "%s unused for %llu days across >=%u flow tasks", pstS->pcId,
                     (unsigned long long)uElapsedDays,
                     (unsigned)pstC->pstCfg->stScore.u32LongUnusedTaskWindow);
        }
      }
    }
    if (pstS->u32Revisions > 0u)
    {
      dao__trig_check_worse_rev(pstS, pstAtts, pstSink);
    }
  }
  return;
}

static void dao__trig_card_tier(dm_in const dao_card_st *pstCard,
                                dm_in const dao_problem_list_st *pstProbs,
                                dm_io dao__trig_sink_st *pstSink)
{
  const dao_call_ctx_st *pstC = pstSink->pstC;
  dao_sv_st stDesc;
  dao_sv_st stEps;
  size_t uMed = 0u;
  size_t uNotW = 0u;
  size_t uNeedMed = 2u;
  size_t uNeedGap = 2u;
  size_t uNeedEp = 1u;
  size_t uK = 0u;

  dao_sv_init(&stDesc);
  dao_sv_init(&stEps);
  dao_session_descendants(pstC->pstLib, pstCard->pcId, &stDesc);
  for (uK = 0u; uK < pstC->pstCfg->uTierLen; uK++)
  {
    if (stDesc.uLen <= pstC->pstCfg->pstTiers[uK].uMaxDependents)
    {
      uNeedMed = pstC->pstCfg->pstTiers[uK].uMedium;
      uNeedGap = pstC->pstCfg->pstTiers[uK].uGap;
      uNeedEp = pstC->pstCfg->pstTiers[uK].uEpisodes;
      break;
    }
  }
  for (uK = 0u; uK < pstProbs->uLen; uK++)
  {
    const dao_problem_cluster_st *pstP = &pstProbs->pstItems[uK];
    size_t uE = 0u;
    if ((NULL == pstP->pcCard) || (0 != strcmp(pstP->pcCard, pstCard->pcId)) ||
        (0 != strcmp(pstP->pcStatus, DAO_Z_PENDING)) || (pstP->eLevel < DAO_PROB_MEDIUM) ||
        (DM_FALSE == dao_reason_deducts(pstP->eReason)))
    {
      continue;
    }
    uMed += pstP->uOccLen;
    for (uE = 0u; uE < pstP->stEpisodes.uLen; uE++)
    {
      if (DM_FALSE == dao_sv_contains(&stEps, pstP->stEpisodes.ppcItems[uE]))
      {
        (void)dao_sv_push(&stEps, pstP->stEpisodes.ppcItems[uE]);
      }
    }
  }
  for (uK = 0u; uK < pstC->pstState->uGapsLen; uK++)
  {
    const dao_gap_st *pstG = &pstC->pstState->pstGaps[uK];
    if ((NULL == pstG->pcResolved) && (NULL != pstG->pcCard) &&
        (0 == strcmp(pstG->pcCard, pstCard->pcId)) && (NULL != pstG->pcKind) &&
        (0 == strcmp(pstG->pcKind, "\xe5\x8d\xa1\xe9\x87\x8c\xe6\xb2\xa1\xe5\x86\x99")))
    {
      uNotW++;
    }
  }
  if (((uMed >= uNeedMed) && (stEps.uLen >= uNeedEp)) || (uNotW >= uNeedGap))
  {
    char acSub[128];
    (void)snprintf(acSub, sizeof(acSub), "%s:%zu", pstCard->pcId, uMed + uNotW);
    dao__trigf(pstSink, "\xe9\x97\xae\xe9\xa2\x98\xe5\x88\xb0\xe9\x97\xa8\xe6\xa7\x9b", acSub,
               "%s hit tier (med=%zu eps=%zu gaps=%zu)", pstCard->pcId, uMed, stEps.uLen, uNotW);
  }
  dao_sv_free(&stDesc);
  dao_sv_free(&stEps);
  return;
}

static void dao__trig_probs_and_tiers(dm_in const dao_problem_list_st *pstProbs,
                                      dm_in const dao_attr_list_st *pstAtts,
                                      dm_io dao__trig_sink_st *pstSink)
{
  const dao_call_ctx_st *pstC = pstSink->pstC;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstProbs->uLen; uIdx++)
  {
    const dao_problem_cluster_st *pstP = &pstProbs->pstItems[uIdx];
    if ((0 == strcmp(pstP->pcStatus, DAO_Z_PENDING)) &&
        (pstP->uOccLen >= pstC->pstCfg->stEvolve.uSameProbEscalate))
    {
      char acSub[128];
      (void)snprintf(acSub, sizeof(acSub), "%s:%zu", pstP->pcId, pstP->uOccLen);
      dao__trigf(pstSink,
                 "\xe5\x90\x8c\xe4\xb8\x80\xe9\x97\xae\xe9\xa2\x98\xe9\x87\x8d\xe5\xa4\x8d", acSub,
                 "%s repeated %zu times (%s)", pstP->pcId, pstP->uOccLen,
                 dao_prob_ladder(pstP->uOccLen));
    }
  }
  for (uIdx = 0u; uIdx < pstC->pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstCard = &pstC->pstLib->pstCards[uIdx];
    size_t uRej = dao__card_sway_rejects(pstC->pstState, pstCard->pcId);
    if (uRej >= pstC->pstCfg->stEvolve.uSwayRejects)
    {
      char acSub[128];
      (void)snprintf(acSub, sizeof(acSub), "%s:%zu", pstCard->pcId, uRej);
      dao__trigf(pstSink, DAO_Z_SWAY, acSub, "%s drafts rejected %zu times", pstCard->pcId, uRej);
    }
    if (DAO_LIFE_RETIRED != pstCard->u32Lifecycle)
    {
      dao__trig_card_tier(pstCard, pstProbs, pstSink);
    }
  }
  for (uIdx = 0u; uIdx < pstAtts->uLen; uIdx++)
  {
    const dao_attribution_st *pstA = &pstAtts->pstItems[uIdx];
    if ((DAO_REASON_HEADER_MISLED == pstA->eReason) && (NULL != pstA->pcCard) &&
        ('\0' != pstA->pcCard[0]))
    {
      char acSub[128];
      (void)snprintf(acSub, sizeof(acSub), "%s:misled", pstA->pcCard);
      dao__trigf(pstSink, DAO_Z_HDR, acSub, "%s attributed as header_misled", pstA->pcCard);
    }
  }
  return;
}

static void dao__trig_header_task(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstT,
                                  dm_io size_t *puListed, dm_io size_t *puChosen)
{
  dao_sv_st stChosen;
  dao_sv_st stSeen;
  const dao_scores_st *pstScores = dao_cctx_scores(pstC);
  uint8 u8Dom = ((NULL != pstT->pcDomain) && (0 == strcmp(pstT->pcDomain, "\xe4\xbd\x93")))
                    ? DAO_DOMAIN_TI
                    : DAO_DOMAIN_YONG;
  size_t uQ = 0u;

  dao_sv_init(&stChosen);
  dao_sv_init(&stSeen);
  (void)dao_state_task_chosen_cards(pstT, &stChosen);
  for (uQ = 0u; uQ < pstT->stSearchedQueries.uLen; uQ++)
  {
    dao_search_filter_st stF;
    dao_search_result_st stRes;
    size_t uH = 0u;
    memset(&stF, 0, sizeof(stF));
    stF.eLayer = dao_layer_parse(pstT->stSearchedQueries.pstItems[uQ].pcKey);
    stF.bFilterDomain = DM_TRUE;
    stF.u8Domain = u8Dom;
    stF.uLimit = (pstC->pstCfg->stEvolve.uHeaderTop > 0u) ? pstC->pstCfg->stEvolve.uHeaderTop : 3u;
    stF.pstCfg = pstC->pstCfg;
    stF.pstScores = pstScores;
    if (DAO_ERR_OK !=
        dao_search_run(pstC->pstLib, pstT->stSearchedQueries.pstItems[uQ].pcVal, &stF, &stRes))
    {
      continue;
    }
    for (uH = 0u; uH < stRes.uLen; uH++)
    {
      const dao_card_st *pstHit = stRes.pstItems[uH].pstCard;
      size_t uPos = 0u;
      if ((NULL == pstHit) || (pstHit < pstC->pstLib->pstCards))
      {
        continue;
      }
      uPos = (size_t)(pstHit - pstC->pstLib->pstCards);
      if ((uPos >= pstC->pstLib->uLen) || (DM_TRUE == dao_sv_contains(&stSeen, pstHit->pcId)))
      {
        continue;
      }
      (void)dao_sv_push(&stSeen, pstHit->pcId);
      puListed[uPos]++;
      if (DM_TRUE == dao_sv_contains(&stChosen, pstHit->pcId))
      {
        puChosen[uPos]++;
      }
    }
    dao_search_result_free(&stRes);
  }
  dao_sv_free(&stSeen);
  dao_sv_free(&stChosen);
  return;
}

static void dao__trig_header_and_cap(dm_io dao__trig_sink_st *pstSink)
{
  dao_call_ctx_st *pstC = pstSink->pstC;
  size_t *puListed = NULL;
  size_t *puChosen = NULL;
  dao_kvlist_st stCapCnt;
  size_t uIdx = 0u;

  if (pstC->pstLib->uLen > 0u)
  {
    puListed = (size_t *)dao_mem_calloc(pstC->pstLib->uLen, sizeof(size_t), DAO_MEM_TAG_SERVICE);
    puChosen = (size_t *)dao_mem_calloc(pstC->pstLib->uLen, sizeof(size_t), DAO_MEM_TAG_SERVICE);
  }
  for (uIdx = 0u; (NULL != puListed) && (NULL != puChosen) && (uIdx < pstC->pstState->uTasksLen);
       uIdx++)
  {
    if (pstC->pstState->pstTasks[uIdx].stSearchedQueries.uLen > 0u)
    {
      dao__trig_header_task(pstC, &pstC->pstState->pstTasks[uIdx], puListed, puChosen);
    }
  }
  for (uIdx = 0u; (NULL != puListed) && (NULL != puChosen) && (uIdx < pstC->pstLib->uLen); uIdx++)
  {
    if ((puListed[uIdx] >= pstC->pstCfg->stEvolve.uHeaderListedMin) &&
        (((double)puChosen[uIdx] / (double)puListed[uIdx]) <
         pstC->pstCfg->stEvolve.dHeaderSelectRate))
    {
      char acSub[128];
      (void)snprintf(acSub, sizeof(acSub), "%s:%zu", pstC->pstLib->pstCards[uIdx].pcId,
                     puListed[uIdx]);
      dao__trigf(pstSink, DAO_Z_HDR, acSub, "%s listed %zu times, chosen %zu",
                 pstC->pstLib->pstCards[uIdx].pcId, puListed[uIdx], puChosen[uIdx]);
    }
  }
  dao_mem_free(puListed);
  dao_mem_free(puChosen);

  dao_kv_init(&stCapCnt);
  for (uIdx = 0u; uIdx < pstC->pstState->uGapsLen; uIdx++)
  {
    const dao_gap_st *pstG = &pstC->pstState->pstGaps[uIdx];
    char acCk[160];
    if ((NULL != pstG->pcResolved) || (NULL == pstG->pcKind) ||
        (0 != strcmp(pstG->pcKind, "\xe8\x83\xbd\xe5\x8a\x9b\xe7\xbc\xba\xe5\x8f\xa3")))
    {
      continue;
    }
    (void)snprintf(acCk, sizeof(acCk), "%s|%s", (NULL != pstG->pcCard) ? pstG->pcCard : "",
                   ((NULL != pstG->pcStep) && ('\0' != pstG->pcStep[0]))
                       ? pstG->pcStep
                       : ((NULL != pstG->pcGoal) ? pstG->pcGoal : ""));
    (void)dao__kv_inc(&stCapCnt, acCk);
  }
  for (uIdx = 0u; uIdx < stCapCnt.uLen; uIdx++)
  {
    size_t uN = (size_t)strtol(stCapCnt.pstItems[uIdx].pcVal, NULL, 10);
    if (uN >= pstC->pstCfg->stEvolve.uCapRepeat)
    {
      char acSub[160];
      (void)snprintf(acSub, sizeof(acSub), "%s:%zu", stCapCnt.pstItems[uIdx].pcKey, uN);
      dao__trigf(pstSink,
                 "\xe8\x83\xbd\xe5\x8a\x9b\xe7\xbc\xba\xe5\x8f\xa3\xe5\x8f\x8d\xe5\xa4\x8d", acSub,
                 "capability gap [%s] repeated %zu times", stCapCnt.pstItems[uIdx].pcKey, uN);
    }
  }
  dao_kv_free(&stCapCnt);
  return;
}

static void dao__check_retired_shi(dm_in const char *pcCid, dm_in const dao_sv_st *pstRefs,
                                   dm_io dao__trig_sink_st *pstSink)
{
  size_t uK = 0u;

  for (uK = 0u; uK < pstRefs->uLen; uK++)
  {
    const dao_card_st *pstR = dao_lib_get(pstSink->pstC->pstLib, pstRefs->ppcItems[uK]);
    if ((NULL != pstR) && (DAO_LAYER_SHI == pstR->eLayer) &&
        (DAO_LIFE_RETIRED == pstR->u32Lifecycle))
    {
      char acSub[128];
      (void)snprintf(acSub, sizeof(acSub), "%s:%s", pcCid, pstR->pcId);
      dao__trigf(pstSink,
                 "\xe9\xa3\x8e\xe6\xa0\xbc\xe7\x89\x88\xe6\x9c\xac\xe9\x80\x80\xe5\xbd\xb9", acSub,
                 "%s depends on retired style %s", pcCid, pstR->pcId);
    }
  }
  return;
}

static void dao__trig_upper_and_style(dm_io dao__trig_sink_st *pstSink)
{
  const dao_call_ctx_st *pstC = pstSink->pstC;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstC->pstState->uWritesLen; uIdx++)
  {
    const dao_written_st *pstW = &pstC->pstState->pstWrites[uIdx];
    dao_sv_st stDesc;
    size_t uD = 0u;
    if ((NULL == pstW->pcCard) || (NULL == pstW->pcChange) ||
        (0 != strcmp(pstW->pcChange, DAO_Z_SUBST)))
    {
      continue;
    }
    /* Bug B: 仅保留每张上层卡最新 1 次实质改版，避免历史旧实质写卡持续生成僵尸「上层改了」 */
    {
      bool_t bSuperseded = DM_FALSE;
      size_t uNext = 0u;
      for (uNext = uIdx + 1u; uNext < pstC->pstState->uWritesLen; uNext++)
      {
        const dao_written_st *pstWN = &pstC->pstState->pstWrites[uNext];
        if ((NULL != pstWN->pcCard) && (0 == strcmp(pstWN->pcCard, pstW->pcCard)) &&
            (NULL != pstWN->pcChange) && (0 == strcmp(pstWN->pcChange, DAO_Z_SUBST)))
        {
          bSuperseded = DM_TRUE;
          break;
        }
      }
      if (DM_TRUE == bSuperseded)
      {
        continue;
      }
    }
    dao_sv_init(&stDesc);
    dao_session_descendants(pstC->pstLib, pstW->pcCard, &stDesc);
    for (uD = 0u; uD < stDesc.uLen; uD++)
    {
      const dao_card_st *pstCh = dao_lib_get(pstC->pstLib, stDesc.ppcItems[uD]);
      bool_t bUpd = DM_FALSE;
      size_t uW2 = 0u;
      if ((NULL == pstCh) || (DAO_LIFE_RETIRED == pstCh->u32Lifecycle))
      {
        continue;
      }
      for (uW2 = uIdx + 1u; uW2 < pstC->pstState->uWritesLen; uW2++)
      {
        if ((NULL != pstC->pstState->pstWrites[uW2].pcCard) &&
            (0 == strcmp(pstC->pstState->pstWrites[uW2].pcCard, pstCh->pcId)))
        {
          bUpd = DM_TRUE;
          break;
        }
      }
      if (DM_FALSE == bUpd)
      {
        char acSub[128];
        (void)snprintf(acSub, sizeof(acSub), "%s:%s:v%u", pstCh->pcId, pstW->pcCard,
                       (unsigned)pstW->u32ToVer);
        dao__trigf(pstSink, "\xe4\xb8\x8a\xe5\xb1\x82\xe6\x94\xb9\xe4\xba\x86", acSub,
                   "%s review after upper %s v%u revised", pstCh->pcId, pstW->pcCard,
                   (unsigned)pstW->u32ToVer);
      }
    }
    dao_sv_free(&stDesc);
  }
  for (uIdx = 0u; uIdx < pstC->pstLib->uLen; uIdx++)
  {
    const dao_card_st *pstCard = &pstC->pstLib->pstCards[uIdx];
    if (DAO_LIFE_RETIRED != pstCard->u32Lifecycle)
    {
      dao__check_retired_shi(pstCard->pcId, &pstCard->stParents, pstSink);
      dao__check_retired_shi(pstCard->pcId, &pstCard->stUses, pstSink);
    }
  }
  return;
}

static bool_t dao__is_material_qi(dm_in const dao_card_st *pstCard,
                                  dm_in const dao_sv_st *pstMarkers)
{
  size_t uM = 0u;

  if ((NULL == pstCard) || (DAO_LAYER_QI != pstCard->eLayer) ||
      (DAO_LIFE_RETIRED == pstCard->u32Lifecycle))
  {
    return DM_FALSE;
  }
  for (uM = 0u; uM < pstMarkers->uLen; uM++)
  {
    const char *pcMk = pstMarkers->ppcItems[uM];
    size_t uP = 0u;
    if ((NULL != strstr(pstCard->pcId, pcMk)) ||
        ((NULL != pstCard->pcTitle) && (NULL != strstr(pstCard->pcTitle, pcMk))))
    {
      return DM_TRUE;
    }
    for (uP = 0u; uP < pstCard->stProblemTypes.uLen; uP++)
    {
      if (NULL != strstr(pstCard->stProblemTypes.ppcItems[uP], pcMk))
      {
        return DM_TRUE;
      }
    }
  }
  return DM_FALSE;
}

static void dao__accum_na_marks(dm_in const dao_backfill_st *pstBf, dm_in const char *pcCid,
                                dm_io size_t auNaCnt[32])
{
  size_t uM = 0u;
  size_t uIt = 0u;

  for (uM = 0u; uM < pstBf->uNotAppLen; uM++)
  {
    for (uIt = 0u;
         (0 == strcmp(pstBf->pstNotApp[uM].pcCardId, pcCid)) && (uIt < pstBf->pstNotApp[uM].uLen);
         uIt++)
    {
      size_t uNo = pstBf->pstNotApp[uM].puItems[uIt];
      if ((uNo >= 1u) && (uNo < 32u))
      {
        auNaCnt[uNo]++;
      }
    }
  }
  return;
}

typedef struct dao__dense_cfg
{
  const dao_sv_st *pstMarkers;
  const dao_sv_st *pstRecentEps;
  size_t uDenseMin;
} dao__dense_cfg_st;

static void dao__eval_card_split_dense_na(dm_in const dao_card_st *pstCard,
                                          dm_in const dao_attr_list_st *pstAtts,
                                          dm_in const dao__dense_cfg_st *pstDc,
                                          dm_io dao__trig_sink_st *pstSink)
{
  const dao_call_ctx_st *pstC = pstSink->pstC;
  size_t uGood = 0u;
  size_t uBad = 0u;
  size_t uNaUses = 0u;
  size_t auNaCnt[32];
  dao_sv_st stHitEps;
  size_t uT = 0u;

  memset(auNaCnt, 0, sizeof(auNaCnt));
  dao_sv_init(&stHitEps);
  for (uT = 0u; uT < pstAtts->uLen; uT++)
  {
    if ((NULL != pstAtts->pstItems[uT].pcCard) &&
        (0 == strcmp(pstAtts->pstItems[uT].pcCard, pstCard->pcId)) &&
        (DM_TRUE == dao_reason_deducts(pstAtts->pstItems[uT].eReason)))
    {
      uBad++;
    }
  }
  for (uT = pstC->pstState->uTasksLen; uT > 0u; uT--)
  {
    const dao_task_st *pstTk = &pstC->pstState->pstTasks[uT - 1u];
    dao_sv_st stCh;
    bool_t bUsed = DM_FALSE;
    dao_sv_init(&stCh);
    (void)dao_state_task_chosen_cards(pstTk, &stCh);
    bUsed = dao_sv_contains(&stCh, pstCard->pcId);
    dao_sv_free(&stCh);
    if (DM_FALSE == bUsed)
    {
      continue;
    }
    if ((DM_TRUE == pstTk->bHasFinish) && (NULL != pstTk->pcEpisode) &&
        (DM_TRUE == dao_sv_contains(pstDc->pstRecentEps, pstTk->pcEpisode)) &&
        (DM_FALSE == dao_sv_contains(&stHitEps, pstTk->pcEpisode)))
    {
      (void)dao_sv_push(&stHitEps, pstTk->pcEpisode);
    }
    if (DM_FALSE == pstTk->bHasBackfill)
    {
      continue;
    }
    if ((NULL != pstTk->stBackfill.pcAchieved) &&
        (0 == strcmp(pstTk->stBackfill.pcAchieved, "\xe8\xbe\xbe\xe5\x88\xb0")) &&
        (pstTk->stBackfill.u8Effect >= pstC->pstCfg->stScore.u8GoodEffect))
    {
      uGood++;
    }
    if (uNaUses < pstC->pstCfg->stEvolve.uNaWindow)
    {
      uNaUses++;
      dao__accum_na_marks(&pstTk->stBackfill, pstCard->pcId, auNaCnt);
    }
  }
  if ((uGood >= pstC->pstCfg->stEvolve.uSplitMin) && (uBad >= pstC->pstCfg->stEvolve.uSplitMin))
  {
    char acSub[128];
    (void)snprintf(acSub, sizeof(acSub), "%s:%zu:%zu", pstCard->pcId, uGood, uBad);
    dao__trigf(pstSink, "\xe5\x88\x86\xe8\xa3\x82", acSub, "%s split (good=%zu bad=%zu)",
               pstCard->pcId, uGood, uBad);
  }
  if ((DM_TRUE == dao__is_material_qi(pstCard, pstDc->pstMarkers)) &&
      (stHitEps.uLen >= pstDc->uDenseMin))
  {
    char acSub[128];
    (void)snprintf(acSub, sizeof(acSub), "%s:%zu", pstCard->pcId, stHitEps.uLen);
    dao__trigf(pstSink, "\xe7\x94\xa8\xe5\xbe\x97\xe5\xa4\xaa\xe5\xaf\x86", acSub,
               "%s used in %zu/%zu recent episodes", pstCard->pcId, stHitEps.uLen,
               pstDc->pstRecentEps->uLen);
  }
  for (uT = 1u; (uNaUses >= pstC->pstCfg->stEvolve.uNaMinUses) && (uT < 32u); uT++)
  {
    if ((auNaCnt[uT] * 2u) > uNaUses)
    {
      char acSub[128];
      (void)snprintf(acSub, sizeof(acSub), "%s:%zu:%zu", pstCard->pcId, uT, auNaCnt[uT]);
      dao__trigf(pstSink,
                 "\xe6\x9d\xa1\xe7\x9b\xae\xe5\xb8\xb8\xe4\xb8\x8d\xe9\x80\x82\xe7\x94\xa8", acSub,
                 "%s checklist #%zu N/A in %zu/%zu uses", pstCard->pcId, uT, auNaCnt[uT], uNaUses);
    }
  }
  dao_sv_free(&stHitEps);
  return;
}

static void dao__trig_split_dense_na(dm_in const dao_attr_list_st *pstAtts,
                                     dm_io dao__trig_sink_st *pstSink)
{
  const dao_call_ctx_st *pstC = pstSink->pstC;
  const dao_json_st *pstEvTree = (NULL != pstC->pstCfg->pstMergedTree)
                                     ? dao_json_obj_get(pstC->pstCfg->pstMergedTree, "evolve")
                                     : NULL;
  size_t uDenseEps = 5u;
  dao__dense_cfg_st stDc;
  dao_sv_st stMarkers;
  dao_sv_st stRecentEps;
  size_t uIdx = 0u;

  dao_sv_init(&stMarkers);
  dao_sv_init(&stRecentEps);
  stDc.uDenseMin = 3u;
  if (NULL != pstEvTree)
  {
    uint64 u64V = 0u;
    if ((DM_TRUE == dao_st_ju64(pstEvTree, "dense_episodes", &u64V)) && (u64V > 0u))
    {
      uDenseEps = (size_t)u64V;
    }
    if ((DM_TRUE == dao_st_ju64(pstEvTree, "dense_min", &u64V)) && (u64V > 0u))
    {
      stDc.uDenseMin = (size_t)u64V;
    }
    dao_st_sv_from_jarr(dao_json_obj_get(pstEvTree, "material_markers"), &stMarkers);
  }
  if (0u == stMarkers.uLen)
  {
    static const char *const apcDef[6] = {"\xe7\xb4\xa0\xe6\x9d\x90",
                                          "\xe9\x85\x8d\xe4\xb9\x90",
                                          "\xe9\x9f\xb3\xe6\x95\x88",
                                          "\xe6\xa8\xa1\xe6\x9d\xbf",
                                          "material",
                                          "asset"};
    for (uIdx = 0u; uIdx < 6u; uIdx++)
    {
      (void)dao_sv_push(&stMarkers, apcDef[uIdx]);
    }
  }
  for (uIdx = pstC->pstState->uTasksLen; (uIdx > 0u) && (stRecentEps.uLen < uDenseEps); uIdx--)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx - 1u];
    if ((DM_TRUE == pstT->bHasFinish) && (NULL != pstT->pcEpisode) &&
        ('\0' != pstT->pcEpisode[0]) &&
        (DM_FALSE == dao_sv_contains(&stRecentEps, pstT->pcEpisode)))
    {
      (void)dao_sv_push(&stRecentEps, pstT->pcEpisode);
    }
  }
  stDc.pstMarkers = &stMarkers;
  stDc.pstRecentEps = &stRecentEps;
  for (uIdx = 0u; uIdx < pstC->pstLib->uLen; uIdx++)
  {
    if (DAO_LIFE_RETIRED != pstC->pstLib->pstCards[uIdx].u32Lifecycle)
    {
      dao__eval_card_split_dense_na(&pstC->pstLib->pstCards[uIdx], pstAtts, &stDc, pstSink);
    }
  }
  dao_sv_free(&stRecentEps);
  dao_sv_free(&stMarkers);
  return;
}

static void dao__triggers_split_impl(dm_io dao_call_ctx_st *pstC, dm_out dao_json_st **ppstLoudArr,
                                     dm_out dao_json_st **ppstQuietObj,
                                     dm_io dao_json_st *pstQuietItems)
{
  const dao_scores_st *pstScores = dao_cctx_scores(pstC);
  dao_problem_list_st stProbs;
  dao_attr_list_st stAtts;
  dao_json_st *pstLoud = dao_json_new_arr();
  dao_json_st *pstQuiet = dao_json_new_obj();
  dao_kvlist_st stQCnt;
  dao__trig_sink_st stSink;
  size_t uIdx = 0u;

  dao_kv_init(&stQCnt);
  stSink.pstC = pstC;
  stSink.pstLoud = pstLoud;
  stSink.pstQuietCnt = &stQCnt;
  stSink.pstQuietItems = pstQuietItems;
  dao_prob_compute(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stProbs);
  dao_prob_all_attributions(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stAtts);

  dao__trig_score_and_revise(pstScores, &stAtts, &stSink);
  dao__trig_probs_and_tiers(&stProbs, &stAtts, &stSink);
  dao_prob_collect_repeat_offscript_triggers(&stProbs, pstC->pstState, pstLoud);
  dao__trig_header_and_cap(&stSink);
  dao__trig_upper_and_style(&stSink);
  dao__trig_split_dense_na(&stAtts, &stSink);

  for (uIdx = 0u; uIdx < stQCnt.uLen; uIdx++)
  {
    dao_jset_int(pstQuiet, stQCnt.pstItems[uIdx].pcKey,
                 (int64)strtol(stQCnt.pstItems[uIdx].pcVal, NULL, 10));
  }
  dao_kv_free(&stQCnt);
  dao_prob_attr_list_free(&stAtts);
  dao_prob_list_free(&stProbs);
  *ppstLoudArr = pstLoud;
  *ppstQuietObj = pstQuiet;
  return;
}

void dao_evolve_triggers_split(dm_io dao_call_ctx_st *pstC, dm_out dao_json_st **ppstLoudArr,
                               dm_out dao_json_st **ppstQuietObj)
{
  dao__triggers_split_impl(pstC, ppstLoudArr, ppstQuietObj, NULL);
}

static char dao__next_norm_ch(dm_io const char **ppcCur, dm_io bool_t *pbBol)
{
  const char *pcP = *ppcCur;

  while ('\0' != *pcP)
  {
    if ((DM_TRUE == *pbBol) && (0 == strncmp(pcP, "version:", 8u)))
    {
      const char *pcNl = strchr(pcP, '\n');
      pcP = (NULL != pcNl) ? (pcNl + 1) : (pcP + strlen(pcP));
      continue;
    }
    if ('\n' == *pcP)
    {
      *pbBol = DM_TRUE;
      pcP++;
      continue;
    }
    *pbBol = DM_FALSE;
    if (0 != isspace((unsigned char)*pcP))
    {
      pcP++;
      continue;
    }
    *ppcCur = pcP + 1;
    return *pcP;
  }
  *ppcCur = pcP;
  return '\0';
}

static bool_t dao__strip_ver_and_ws_eq(dm_in const char *pcA, dm_in const char *pcB)
{
  const char *pcPa = (NULL != pcA) ? pcA : "";
  const char *pcPb = (NULL != pcB) ? pcB : "";
  bool_t bBolA = DM_TRUE;
  bool_t bBolB = DM_TRUE;

  for (;;)
  {
    char cA = dao__next_norm_ch(&pcPa, &bBolA);
    char cB = dao__next_norm_ch(&pcPb, &bBolB);
    if (cA != cB)
    {
      return DM_FALSE;
    }
    if ('\0' == cA)
    {
      return DM_TRUE;
    }
  }
}

static const char *dao__opt_str2(dm_in const dao_json_st *pstArgs, dm_in const char *pcK1,
                                 dm_in const char *pcK2)
{
  const char *pcV = dao_arg_opt_str(pstArgs, pcK1);

  return (NULL != pcV) ? pcV : dao_arg_opt_str(pstArgs, pcK2);
}

static bool_t dao__is_big_draft(dm_in const char *pcKind, dm_in const char *pcChg)
{
  if ((NULL != pcKind) &&
      ((0 == strcmp(pcKind, DAO_Z_MERGE)) || (0 == strcmp(pcKind, DAO_Z_REPLACE)) ||
       ((0 == strcmp(pcKind, DAO_Z_EDIT)) && (NULL != pcChg) && (0 == strcmp(pcChg, DAO_Z_SUBST)))))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static dao_err_code_et dao__draft_check_edit_card(dm_in const dao_call_ctx_st *pstC,
                                                  dm_in const dao_card_st *pstOld,
                                                  dm_in const char *pcContent,
                                                  dm_out dao_error_st *pstErr)
{
  dao_card_st stProbe;
  dao_sv_st stWarn;
  dao_sb_st stOldFull;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pcContent)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing content for edit draft");
  }
  eRc = dao_card_parse(pstC->pcRoot, pstOld->pcPath, pcContent, &stProbe, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (0 != strcmp(stProbe.pcId, pstOld->pcId))
  {
    dao_card_free(&stProbe);
    return dao_err_set(pstErr, DAO_ERR_GATE, "edit draft cannot change card id (%s -> %s)",
                       pstOld->pcId, stProbe.pcId);
  }
  if (stProbe.u32Lifecycle != pstOld->u32Lifecycle)
  {
    dao_card_free(&stProbe);
    return dao_err_set(pstErr, DAO_ERR_GATE, "edit draft cannot change lifecycle of %s",
                       pstOld->pcId);
  }
  dao_sb_init(&stOldFull);
  if (NULL != pstOld->pcRawFrontmatter)
  {
    (void)dao_sb_appendf(&stOldFull, "---\n%s\n---\n", pstOld->pcRawFrontmatter);
  }
  if (NULL != pstOld->pcBody)
  {
    (void)dao_sb_append(&stOldFull, pstOld->pcBody);
  }
  if (DM_TRUE == dao__strip_ver_and_ws_eq(stOldFull.pcData, pcContent))
  {
    dao_sb_free(&stOldFull);
    dao_card_free(&stProbe);
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "edit draft has no substantive change (version/whitespace only)");
  }
  dao_sb_free(&stOldFull);
  dao_sv_init(&stWarn);
  eRc = dao_evolve_validate_card(pstC, pstC->pstLib, &stProbe, &stWarn, pstErr);
  dao_sv_free(&stWarn);
  dao_card_free(&stProbe);
  return eRc;
}

static dao_err_code_et dao__draft_check_edit_and_cap(dm_in const dao_call_ctx_st *pstC,
                                                     dm_in const dao_json_st *pstArgs,
                                                     dm_in const char *pcKind,
                                                     dm_in const char *pcEp,
                                                     dm_out dao_error_st *pstErr)
{
  const char *pcCard = dao_arg_opt_str(pstArgs, "card");
  const char *pcLevel = dao_arg_opt_str(pstArgs, "level");
  bool_t bSevere = dao_arg_bool(pstArgs, "severe");
  bool_t bIsBig = dao__is_big_draft(pcKind, dao_arg_opt_str(pstArgs, "change"));
  bool_t bEditOld = ((0 == strcmp(pcKind, DAO_Z_EDIT)) || (0 == strcmp(pcKind, DAO_Z_RETIRE)) ||
                     (0 == strcmp(pcKind, DAO_Z_MERGE)) || (0 == strcmp(pcKind, DAO_Z_REPLACE)))
                        ? DM_TRUE
                        : DM_FALSE;

  if (DM_TRUE == bEditOld)
  {
    dao_sv_st stIds;
    size_t uI = 0u;
    dao_err_code_et eRc = DAO_ERR_OK;
    dao_sv_init(&stIds);
    if (NULL != pcCard)
    {
      (void)dao_sv_push(&stIds, pcCard);
    }
    dao_arg_list(pstArgs, "cards", &stIds);
    for (uI = 0u; (DAO_ERR_OK == eRc) && (uI < stIds.uLen); uI++)
    {
      size_t uRej = dao__card_sway_rejects(pstC->pstState, stIds.ppcItems[uI]);
      char acKey[128];
      (void)snprintf(acKey, sizeof(acKey), "trg:%s:%s:%zu", DAO_Z_SWAY, stIds.ppcItems[uI], uRej);
      if ((uRej >= pstC->pstCfg->stEvolve.uSwayRejects) &&
          (NULL == dao_kv_get(&pstC->pstState->stClosedTrigs, acKey)))
      {
        eRc = dao_err_set(pstErr, DAO_ERR_GATE, "card %s frozen by sway (%zu rejects)",
                          stIds.ppcItems[uI], uRej);
      }
    }
    if ((DAO_ERR_OK == eRc) && (DM_TRUE == dao_evolve_cards_in_use(pstC, &stIds, NULL)) &&
        (DM_FALSE == bSevere) &&
        ((NULL == pcLevel) || (DAO_PROB_NONE == dao_prob_level_parse(pcLevel))))
    {
      eRc = dao_err_set(pstErr, DAO_ERR_GATE, "card in use: editing existing card requires level");
    }
    dao_sv_free(&stIds);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  if ((DM_TRUE == bIsBig) && (NULL != pcEp) && ('\0' != pcEp[0]) && (DM_FALSE == bSevere) &&
      ((NULL == pcLevel) || (dao_prob_level_parse(pcLevel) < DAO_PROB_MEDIUM)))
  {
    size_t uBig = 0u;
    size_t uD = 0u;
    for (uD = 0u; uD < pstC->pstState->uDraftsLen; uD++)
    {
      const dao_draft_st *pstD = &pstC->pstState->pstDrafts[uD];
      const char *pcDep = dao_kv_get(&pstD->stFields, "episode");
      dao_draft_status_st stSt;
      if ((DM_FALSE == dao__is_big_draft(pstD->pcKind, pstD->pcChange)) || (NULL == pcDep) ||
          (0 != strcmp(pcDep, pcEp)))
      {
        continue;
      }
      dao_evolve_draft_status(pstC, pstD, &stSt);
      if ((DAO_DST_VOIDED != stSt.eKind) && (DAO_DST_REJECTED != stSt.eKind) &&
          (dao__draft_effective_level(pstC, pstD) < DAO_PROB_MEDIUM))
      {
        uBig++;
      }
    }
    if (uBig >= pstC->pstCfg->stEvolve.uBigChangesPerEp)
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "episode %s reached big_changes_per_episode (%zu)",
                         pcEp, pstC->pstCfg->stEvolve.uBigChangesPerEp);
    }
  }
  return DAO_ERR_OK;
}

static dao_prob_level_et dao__gap_required_level(dm_in const dao_state_st *pstState,
                                                 dm_in const char *pcGap)
{
  const dao_gap_st *pstG = NULL;
  dao_layer_et eLayer = DAO_LAYER_NONE;
  dao_prob_level_et eLatest = DAO_PROB_MEDIUM;
  bool_t bJudged = DM_FALSE;
  size_t uJ = 0u;

  if ((NULL == pstState) || (NULL == pcGap) || ('\0' == pcGap[0]))
  {
    return DAO_PROB_NONE;
  }
  pstG = dao_state_find_gap(pstState, pcGap);
  if ((NULL == pstG) || (NULL == pstG->pcKind) ||
      (0 != strcmp(pstG->pcKind, "\xe7\xbc\xba\xe5\x8d\xa1")))
  {
    return DAO_PROB_NONE;
  }
  eLayer = (NULL != pstG->pcLayer) ? dao_layer_parse(pstG->pcLayer) : DAO_LAYER_NONE;
  if ((DAO_LAYER_DAO != eLayer) && (DAO_LAYER_FA != eLayer))
  {
    return DAO_PROB_NONE;
  }
  for (uJ = 0u; uJ < pstState->uJudgsLen; uJ++)
  {
    const dao_judgment_st *pstJ = &pstState->pstJudgs[uJ];
    const char *pcGid = dao_st_jstr(pstJ->pstSubject, "gap");
    const char *pcAnsLv = NULL;
    dao_prob_level_et eAns = DAO_PROB_NONE;

    if ((NULL == pstJ->pcKind) ||
        (0 != strcmp(pstJ->pcKind, "\xe7\xbc\xba\xe5\x8d\xa1\xe7\xad\x89\xe7\xba\xa7")) ||
        (NULL == pcGid) || (0 != strcmp(pcGid, pcGap)))
    {
      continue;
    }
    pcAnsLv = dao_st_jstr(dao_judgment_answer(pstJ), "level");
    eAns = (NULL != pcAnsLv) ? dao_prob_level_parse(pcAnsLv) : DAO_PROB_NONE;
    if (DAO_PROB_NONE != eAns)
    {
      eLatest = eAns;
      bJudged = DM_TRUE;
    }
  }
  return (DM_TRUE == bJudged) ? eLatest : DAO_PROB_MEDIUM;
}

static dao_err_code_et dao__draft_check_rules(dm_in const dao_call_ctx_st *pstC,
                                              dm_in const dao_json_st *pstArgs,
                                              dm_in const char *pcKind, dm_in const char *pcEp,
                                              dm_out dao_error_st *pstErr)
{
  const char *pcGap = dao_arg_opt_str(pstArgs, "gap");
  const char *pcLevel = dao_arg_opt_str(pstArgs, "level");
  bool_t bIsNew = (0 == strcmp(pcKind, DAO_Z_NEW)) ? DM_TRUE : DM_FALSE;
  bool_t bIsBig = dao__is_big_draft(pcKind, dao_arg_opt_str(pstArgs, "change"));

  if (((DM_TRUE == bIsNew) || (DM_TRUE == bIsBig)) &&
      ((NULL == dao_arg_opt_str(pstArgs, "root_cause")) ||
       (NULL == dao_arg_opt_str(pstArgs, "observe"))))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "draft %s requires root_cause and observe", pcKind);
  }
  if ((DM_TRUE == bIsBig) && ((NULL == dao__opt_str2(pstArgs, "positive", "impact_pos")) ||
                              (NULL == dao__opt_str2(pstArgs, "negative", "impact_neg")) ||
                              (NULL == dao__opt_str2(pstArgs, "guardrail", "guard"))))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "substantive/merge/replace requires positive, negative, guardrail");
  }
  if ((DM_TRUE == bIsBig) && ((NULL == pcEp) || ('\0' == pcEp[0])))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "substantive/merge/replace requires episode (or episode=维护)");
  }
  if (DM_TRUE == dao_arg_bool(pstArgs, "from_user_words"))
  {
    const dao_json_st *pstRs = dao_json_obj_get(pstArgs, "restatement");
    const dao_json_st *pstSrc =
        ((NULL != pstRs) && (DAO_JSON_OBJ == pstRs->eType)) ? pstRs : pstArgs;
    if ((NULL == dao_arg_opt_str(pstSrc, "bounds")) ||
        (NULL == dao_arg_opt_str(pstSrc, "context")) ||
        (NULL == dao_arg_opt_str(pstSrc, "judge")) ||
        (NULL == dao_arg_opt_str(pstSrc, "number_kind")))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "from_user_words requires bounds, context, judge, number_kind");
    }
  }
  if ((NULL != pcGap) && (NULL != pcLevel) && (DAO_PROB_NONE != dao_prob_level_parse(pcLevel)))
  {
    dao_prob_level_et eGapLv = dao__gap_required_level(pstC->pstState, pcGap);
    if ((DAO_PROB_NONE != eGapLv) && (dao_prob_level_parse(pcLevel) < eGapLv))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "gap draft level (%s) < gap (%s)", pcLevel,
                         dao_prob_level_zh(eGapLv));
    }
  }
  return dao__draft_check_edit_and_cap(pstC, pstArgs, pcKind, pcEp, pstErr);
}

static dao_json_st *dao__draft_cfg_replay_summary(dm_io dao_call_ctx_st *pstC,
                                                  dm_in const char *pcCfgText)
{
  dao_config_st stProp;
  dao_scores_st stAfter;
  dao_error_st stIgn;
  const dao_scores_st *pstBefore = dao_cctx_scores(pstC);
  dao_json_st *pstSum = dao_json_new_obj();
  dao_json_st *pstSample = dao_json_new_arr();
  size_t uChanged = 0u;
  size_t uStChg = 0u;
  size_t uIdx = 0u;

  dao_err_clear(&stIgn);
  if (DAO_ERR_OK == dao_config_parse_text(pcCfgText, &stProp, &stIgn))
  {
    if (DAO_ERR_OK == dao_score_compute(pstC->pstLib, pstC->pstState, &stProp, &stAfter))
    {
      for (uIdx = 0u; uIdx < stAfter.uLen; uIdx++)
      {
        const dao_card_score_st *pstA = &stAfter.pstItems[uIdx];
        const dao_card_score_st *pstB = dao_scores_find(pstBefore, pstA->pcId);
        if ((NULL == pstB) ||
            ((fabs(pstA->dScore - pstB->dScore) < 0.1) && (pstA->eState == pstB->eState)))
        {
          continue;
        }
        uChanged++;
        if (pstA->eState != pstB->eState)
        {
          uStChg++;
        }
        if (pstSample->u.stArr.uLen < 5u)
        {
          dao_json_st *pstR = dao_json_new_obj();
          dao_jset_str(pstR, "card", pstA->pcId);
          dao_jset_num(pstR, "before", pstB->dScore);
          dao_jset_num(pstR, "after", pstA->dScore);
          (void)dao_json_arr_push(pstSample, pstR);
        }
      }
      dao_scores_free(&stAfter);
    }
    dao_config_free(&stProp);
  }
  dao_jset_int(pstSum, "changed", (int64)uChanged);
  dao_jset_int(pstSum, "state_changes", (int64)uStChg);
  (void)dao_json_obj_set(pstSum, "sample", pstSample);
  return pstSum;
}

static dao_json_st *dao__draft_to_json(dm_in const dao_call_ctx_st *pstC,
                                       dm_in const dao_draft_st *pstD, dm_in bool_t bFull)
{
  dao_json_st *pstObj = dao_json_new_obj();
  dao_draft_status_st stSt;
  const dao_cfg_approval_st *pstRule = dao_evolve_route(pstC->pstCfg, pstD);
  char acTime[32];

  dao_evolve_draft_status(pstC, pstD, &stSt);
  dao_plat_format_local_time(pstD->i64At, acTime, sizeof(acTime));
  dao_jset_str(pstObj, "id", pstD->pcId);
  dao_jset_str(pstObj, "kind", pstD->pcKind);
  dao_jset_opt_str(pstObj, "card", pstD->pcCard);
  dao_jset_sv(pstObj, "cards", &pstD->stCards);
  dao_jset_str(pstObj, "layer", pstD->pcLayer);
  dao_jset_str(pstObj, "domain", pstD->pcDomain);
  dao_jset_opt_str(pstObj, "change", pstD->pcChange);
  dao_jset_kv(pstObj, "fields", &pstD->stFields);
  dao_jset_str(pstObj, "time", acTime);
  dao_jset_str(pstObj, "status", dao_draft_status_zh(stSt.eKind));
  dao_jset_opt_str(pstObj, "approver", (NULL != pstRule) ? pstRule->pcApprover : NULL);
  dao_jset_opt_str(pstObj, "gap", pstD->pcGap);
  dao_jset_sv(pstObj, "problems", &pstD->stProblems);
  dao_jset_opt_str(pstObj, "level", pstD->pcLevel);
  {
    const char *pcEvMom = dao_kv_get(&pstD->stFields, "evidence_moment");
    const char *pcAttrCl = dao_kv_get(&pstD->stFields, "attribution_clarity");
    if (NULL != pcEvMom)
    {
      dao_jset_str(pstObj, "evidence_moment", pcEvMom);
    }
    if (NULL != pcAttrCl)
    {
      dao_jset_str(pstObj, "attribution_clarity", pcAttrCl);
    }
  }
  if (DM_TRUE == bFull)
  {
    dao_jset_opt_str(pstObj, "content", pstD->pcContent);
    dao_jset_opt_str(pstObj, "config", pstD->pcConfig);
  }
  return pstObj;
}

static dao_err_code_et dao__draft_check_payload(dm_in const dao_call_ctx_st *pstC,
                                                dm_in const dao_json_st *pstArgs,
                                                dm_in const char *pcKind,
                                                dm_out dao_sb_st *pstLayer,
                                                dm_out dao_error_st *pstErr)
{
  const char *pcCard = dao_arg_opt_str(pstArgs, "card");
  const char *pcContent = dao_arg_opt_str(pstArgs, "content");
  const char *pcDom = dao_arg_opt_str(pstArgs, "domain");
  const char *pcVis = dao_arg_opt_str(pstArgs, "visibility");

  dao_sb_init(pstLayer);
  if (0 == strcmp(pcKind, DAO_Z_CFG))
  {
    const char *pcCfgText = NULL;
    dao_config_st stProbe;
    dao_err_code_et eRc = dao_arg_req_str(pstArgs, "config", "config TOML", &pcCfgText, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    eRc = dao_config_parse_text(pcCfgText, &stProbe, pstErr);
    dao_config_free(&stProbe);
    if (DAO_ERR_OK == eRc)
    {
      (void)dao_sb_append(pstLayer, "\xe9\x85\x8d\xe7\xbd\xae");
    }
    return eRc;
  }
  if ((0 == strcmp(pcKind, DAO_Z_EDIT)) || (0 == strcmp(pcKind, DAO_Z_RETIRE)))
  {
    const dao_card_st *pstOld = (NULL != pcCard) ? dao_lib_get(pstC->pstLib, pcCard) : NULL;
    if (NULL == pstOld)
    {
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "card not found: %s",
                         (NULL != pcCard) ? pcCard : "");
    }
    (void)dao_sb_append(pstLayer, dao_layer_zh(pstOld->eLayer));
    return (0 == strcmp(pcKind, DAO_Z_EDIT))
               ? dao__draft_check_edit_card(pstC, pstOld, pcContent, pstErr)
               : DAO_ERR_OK;
  }
  if (NULL == pcContent)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing content for card draft");
  }
  {
    dao_card_st stProbe;
    dao_card_path_req_st stPr;
    dao_sb_st stPath;
    dao_card_st stFull;
    dao_sv_st stWarn;
    dao_err_code_et eRc = dao_card_parse(pstC->pcRoot, "draft.md", pcContent, &stProbe, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    stPr.eLayer = stProbe.eLayer;
    stPr.pcDomain = dao_default_domain_for_flow(pstC->pcFlow, pcDom);
    stPr.pcVis = (NULL != pcVis) ? pcVis : "public";
    stPr.pcId = stProbe.pcId;
    eRc = dao_evolve_card_path(pstC, &stPr, &stPath, pstErr);
    dao_card_free(&stProbe);
    if (DAO_ERR_OK != eRc)
    {
      dao_sb_free(&stPath);
      return eRc;
    }
    eRc = dao_card_parse(pstC->pcRoot, stPath.pcData, pcContent, &stFull, pstErr);
    dao_sb_free(&stPath);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    dao_sv_init(&stWarn);
    eRc = dao_evolve_validate_card(pstC, pstC->pstLib, &stFull, &stWarn, pstErr);
    dao_sv_free(&stWarn);
    (void)dao_sb_append(pstLayer, dao_layer_zh(stFull.eLayer));
    dao_card_free(&stFull);
    return eRc;
  }
}

static bool_t dao__is_dao_or_fa_layer(dm_in const char *pcLayer)
{
  dao_layer_et eLayer = (NULL != pcLayer) ? dao_layer_parse(pcLayer) : DAO_LAYER_NONE;

  return ((DAO_LAYER_DAO == eLayer) || (DAO_LAYER_FA == eLayer)) ? DM_TRUE : DM_FALSE;
}

static dao_err_code_et dao__draft_check_attribution(dm_in const dao_json_st *pstArgs,
                                                    dm_out const char **ppcEvidenceMoment,
                                                    dm_out const char **ppcAttrClarity,
                                                    dm_out dao_error_st *pstErr)
{
  const dao_json_st *pstClNode = dao_json_obj_get(pstArgs, "attribution_clarity");
  const char *pcClarity = NULL;

  *ppcEvidenceMoment = dao_arg_opt_str(pstArgs, "evidence_moment");
  *ppcAttrClarity = NULL;
  if ((NULL != pstClNode) && (DAO_JSON_NULL != pstClNode->eType))
  {
    if (DAO_JSON_STR != pstClNode->eType)
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS,
                         "attribution_clarity must be a string ('isolated' or 'confounded')");
    }
    if ('\0' != pstClNode->u.pcStr[0])
    {
      pcClarity = pstClNode->u.pcStr;
      if ((0 != strcmp(pcClarity, "isolated")) && (0 != strcmp(pcClarity, "confounded")))
      {
        return dao_err_set(
            pstErr, DAO_ERR_ARGS,
            "invalid attribution_clarity '%s': must be 'isolated' or 'confounded'", pcClarity);
      }
      *ppcAttrClarity = pcClarity;
    }
  }
  return DAO_ERR_OK;
}

static dao_err_code_et dao__draft_block_confounded_dao_fa(dm_in const char *pcLayer,
                                                          dm_out dao_error_st *pstErr)
{
  (void)dao_err_set(
      pstErr, DAO_ERR_CONFLICT,
      "CONFOUNDED_ATTRIBUTION: 多变量混杂样本（confounded）禁止直接改通用道/法卡（目标层：%s），"
      "请先记为观察项或补单变量对照验证",
      (NULL != pcLayer) ? pcLayer : "道/法");
  dao_err_set_hint(
      pstErr,
      "请先记为观察项或补单变量对照验证，确认归因清晰（attribution_clarity=isolated）后再提通用道/法改卡");
  return DAO_ERR_CONFLICT;
}

static dao_err_code_et dao__draft_check_prereq_view(dm_in const dao_call_ctx_st *pstC,
                                                    dm_in const char *pcFromTask,
                                                    dm_in const char *pcCard,
                                                    dm_in const dao_sv_st *pstCards,
                                                    dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = NULL;
  bool_t bHasRevise = DM_FALSE;
  bool_t bTargetInLib = DM_FALSE;
  const char *pcHintCard = NULL;
  size_t uIdx = 0u;

  if ((NULL == pstC) || (NULL == pstC->pstActor) || (NULL == pstC->pstState) ||
      (NULL == pstC->pstLib))
  {
    return DAO_ERR_OK;
  }
  if (DAO_ROLE_USER == pstC->pstActor->eRole)
  {
    return DAO_ERR_OK;
  }
  if ((NULL != pcFromTask) && ('\0' != pcFromTask[0]))
  {
    pstT = dao_state_find_task(pstC->pstState, pcFromTask);
    if (NULL == pstT)
    {
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "from_task not found: %s", pcFromTask);
    }
  }
  else
  {
    size_t uTi = pstC->pstState->uTasksLen;
    while (uTi > 0u)
    {
      const dao_task_st *pstCand = &pstC->pstState->pstTasks[uTi - 1u];
      uTi--;
      if ((DM_TRUE == dao_state_task_is_open(pstCand)) &&
          (pstCand->stActor.eRole == pstC->pstActor->eRole) && (NULL != pstCand->stActor.pcName) &&
          (NULL != pstC->pstActor->pcName) &&
          (0 == strcmp(pstCand->stActor.pcName, pstC->pstActor->pcName)))
      {
        pstT = pstCand;
        break;
      }
    }
  }
  if (NULL == pstT)
  {
    return DAO_ERR_OK;
  }

  bHasRevise = (NULL != dao_lib_get(pstC->pstLib, "fa-ti-revise")) ? DM_TRUE : DM_FALSE;
  if ((NULL != pcCard) && ('\0' != pcCard[0]) && (NULL != dao_lib_get(pstC->pstLib, pcCard)))
  {
    bTargetInLib = DM_TRUE;
    pcHintCard = pcCard;
  }
  if (NULL != pstCards)
  {
    for (uIdx = 0u; uIdx < pstCards->uLen; uIdx++)
    {
      const char *pcId = pstCards->ppcItems[uIdx];
      if ((NULL != pcId) && ('\0' != pcId[0]) && (NULL != dao_lib_get(pstC->pstLib, pcId)))
      {
        bTargetInLib = DM_TRUE;
        if (NULL == pcHintCard)
        {
          pcHintCard = pcId;
        }
      }
    }
  }
  if ((DM_FALSE == bHasRevise) && (DM_FALSE == bTargetInLib))
  {
    return DAO_ERR_OK;
  }

  if (DM_TRUE == dao_sv_contains(&pstT->stViewedCards, "fa-ti-revise"))
  {
    return DAO_ERR_OK;
  }
  if ((NULL != pcCard) && ('\0' != pcCard[0]) && (NULL != dao_lib_get(pstC->pstLib, pcCard)) &&
      (DM_TRUE == dao_sv_contains(&pstT->stViewedCards, pcCard)))
  {
    return DAO_ERR_OK;
  }
  if (NULL != pstCards)
  {
    for (uIdx = 0u; uIdx < pstCards->uLen; uIdx++)
    {
      const char *pcId = pstCards->ppcItems[uIdx];
      if ((NULL != pcId) && ('\0' != pcId[0]) && (NULL != dao_lib_get(pstC->pstLib, pcId)) &&
          (DM_TRUE == dao_sv_contains(&pstT->stViewedCards, pcId)))
      {
        return DAO_ERR_OK;
      }
    }
  }

  if (NULL != pcHintCard)
  {
    (void)dao_err_set(
        pstErr, DAO_ERR_GATE,
        "DRAFT_PREREQ_VIEW_REQUIRED: \xe8\xaf\xb7\xe5\x85\x88\xe5\x9c\xa8\xe4\xbb\xbb\xe5\x8a\xa1 "
        "%s \xe4\xb8\x8b\xe6\x89\xa7\xe8\xa1\x8c dao view id=fa-ti-revise task=%s"
        "\xef\xbc\x88\xe6\x88\x96\xe6\x9f\xa5\xe7\x9c\x8b\xe7\x9b\xae\xe6\xa0\x87\xe5\x8d\xa1 "
        "%s\xef\xbc\x89\xe5\x90\x8e\xe5\x86\x8d\xe6\x8f\x90\xe4\xba\xa4\xe8\x8d\x89\xe7\xa8\xbf",
        pstT->pcId, pstT->pcId, pcHintCard);
    dao_err_set_hint(pstErr, "dao view id=fa-ti-revise task=<T> or dao view id=<card> task=<T>");
  }
  else
  {
    (void)dao_err_set(
        pstErr, DAO_ERR_GATE,
        "DRAFT_PREREQ_VIEW_REQUIRED: \xe8\xaf\xb7\xe5\x85\x88\xe5\x9c\xa8\xe4\xbb\xbb\xe5\x8a\xa1 "
        "%s \xe4\xb8\x8b\xe6\x89\xa7\xe8\xa1\x8c dao view id=fa-ti-revise task=%s "
        "\xe5\x90\x8e\xe5\x86\x8d\xe6\x8f\x90\xe4\xba\xa4\xe8\x8d\x89\xe7\xa8\xbf",
        pstT->pcId, pstT->pcId);
    dao_err_set_hint(pstErr, "dao view id=fa-ti-revise task=<T>");
  }
  return DAO_ERR_GATE;
}

static bool_t dao__draft_allowed_when_locked(dm_in const dao_call_ctx_st *pstC,
                                             dm_in const char *pcKind, dm_in const char *pcCard,
                                             dm_in const dao_sv_st *pstCards,
                                             dm_in const char *pcDom, dm_in const char *pcVis)
{
  bool_t bNeedsExplicitPrivate = DM_FALSE;
  bool_t bNeedsExistingCard = DM_FALSE;
  bool_t bIsMerge = DM_FALSE;

  if ((NULL == pstC) || (NULL == pstC->pcFlow) || ('\0' == pstC->pcFlow[0]) ||
      (0 == strcmp(pstC->pcFlow, "ti")))
  {
    return DM_FALSE;
  }
  if ((NULL != pcDom) && (0 == strcmp(pcDom, "\xe4\xbd\x93")))
  {
    return DM_FALSE;
  }
  if ((NULL == pcKind) || (0 == strcmp(pcKind, DAO_Z_CFG)))
  {
    return DM_FALSE;
  }
  if ((NULL != pcVis) && (0 != strcmp(pcVis, "private")))
  {
    return DM_FALSE;
  }
  if ((0 != strcmp(pcKind, DAO_Z_NEW)) && (0 != strcmp(pcKind, DAO_Z_EDIT)) &&
      (0 != strcmp(pcKind, DAO_Z_RETIRE)) && (0 != strcmp(pcKind, DAO_Z_MERGE)) &&
      (0 != strcmp(pcKind, DAO_Z_REPLACE)))
  {
    return DM_FALSE;
  }
  bNeedsExplicitPrivate = ((0 == strcmp(pcKind, DAO_Z_NEW)) ||
                           (0 == strcmp(pcKind, DAO_Z_MERGE)) ||
                           (0 == strcmp(pcKind, DAO_Z_REPLACE)))
                              ? DM_TRUE
                              : DM_FALSE;
  if ((DM_TRUE == bNeedsExplicitPrivate) &&
      ((NULL == pcVis) || (0 != strcmp(pcVis, "private"))))
  {
    return DM_FALSE;
  }
  bNeedsExistingCard = ((0 == strcmp(pcKind, DAO_Z_EDIT)) ||
                        (0 == strcmp(pcKind, DAO_Z_RETIRE)) ||
                        (0 == strcmp(pcKind, DAO_Z_REPLACE)))
                           ? DM_TRUE
                           : DM_FALSE;
  if (DM_TRUE == bNeedsExistingCard)
  {
    const dao_card_st *pstOld =
        ((NULL != pcCard) && ('\0' != pcCard[0])) ? dao_lib_get(pstC->pstLib, pcCard) : NULL;
    if ((NULL == pstOld) || (DAO_DOMAIN_YONG != pstOld->u8Domain) || (2u != pstOld->u8Visibility))
    {
      return DM_FALSE;
    }
  }
  bIsMerge = (0 == strcmp(pcKind, DAO_Z_MERGE)) ? DM_TRUE : DM_FALSE;
  if (DM_TRUE == bIsMerge)
  {
    size_t uI = 0u;
    if ((NULL == pstCards) || (0u == pstCards->uLen))
    {
      return DM_FALSE;
    }
    for (uI = 0u; uI < pstCards->uLen; uI++)
    {
      const dao_card_st *pstIt = dao_lib_get(pstC->pstLib, pstCards->ppcItems[uI]);
      if ((NULL == pstIt) || (DAO_DOMAIN_YONG != pstIt->u8Domain) || (2u != pstIt->u8Visibility))
      {
        return DM_FALSE;
      }
    }
  }
  return DM_TRUE;
}

dao_err_code_et dao_eng_draft(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcKind = NULL;
  const char *pcCard = dao_arg_opt_str(pstArgs, "card");
  const char *pcWhat = dao_arg_opt_str(pstArgs, "what");
  const char *pcDom = dao_arg_opt_str(pstArgs, "domain");
  const char *pcVis = dao_arg_opt_str(pstArgs, "visibility");
  const char *pcFromTask = dao_arg_opt_str(pstArgs, "from_task");
  const char *pcEp = dao_arg_opt_str(pstArgs, "episode");
  const char *pcEvidenceMoment = NULL;
  const char *pcAttrClarity = NULL;
  bool_t bLocked = DM_FALSE;
  dao_sb_st stLayer;
  dao_sb_st stDraftId;
  dao_sv_st stCards;
  dao_sv_st stProbs;
  dao_json_st *pstFields = NULL;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstAntiAdv = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pcFromTask) || ('\0' == pcFromTask[0]))
  {
    pcFromTask = dao_arg_opt_str(pstArgs, "task");
  }
  eRc = dao_arg_req_str(pstArgs, "kind", "draft kind", &pcKind, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao__draft_check_attribution(pstArgs, &pcEvidenceMoment, &pcAttrClarity, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  /* G1 防混杂早拦截：已知目标卡或显式声明层属道/法且 attribution_clarity=confounded 直接拒收 */
  if ((NULL != pcAttrClarity) && (0 == strcmp(pcAttrClarity, "confounded")))
  {
    const char *pcArgLayer = dao_arg_opt_str(pstArgs, "layer");
    const dao_card_st *pstOld = (NULL != pcCard) ? dao_lib_get(pstC->pstLib, pcCard) : NULL;
    if ((NULL != pstOld) && ((DAO_LAYER_DAO == pstOld->eLayer) || (DAO_LAYER_FA == pstOld->eLayer)))
    {
      return dao__draft_block_confounded_dao_fa(dao_layer_zh(pstOld->eLayer), pstErr);
    }
    if (DM_TRUE == dao__is_dao_or_fa_layer(pcArgLayer))
    {
      return dao__draft_block_confounded_dao_fa(pcArgLayer, pstErr);
    }
  }
  if ((NULL == pcWhat) || (dao_utf8_trimmed_char_count(pcWhat) < 2u))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "draft requires what (>= 2 chars)");
  }
  dao_sv_init(&stCards);
  dao_arg_list(pstArgs, "cards", &stCards);
  {
    dao_lock_info_st stLock;
    (void)dao_lock_check(pstC->pcRoot, pstC->pstCfg, &stLock);
    bLocked = stLock.bLocked;
    dao_lock_info_free(&stLock);
  }
  if ((DM_TRUE == bLocked) &&
      (DM_FALSE == dao__draft_allowed_when_locked(pstC, pcKind, pcCard, &stCards, pcDom, pcVis)))
  {
    dao_sv_free(&stCards);
    (void)dao_err_set(
        pstErr, DAO_ERR_GATE,
        "FRAMEWORK_LOCKED: \xe5\x8a\xa0\xe9\x94\x81\xe6\x9c\x9f dao_draft "
        "\xe4\xbb\x85\xe6\x94\xbe\xe8\xa1\x8c\xe9\xa1\xb9\xe7\x9b\xae\xe7\xa7\x81\xe6\x9c\x89"
        "\xe5\x8c\x85\xef\xbc\x88yong/<flow> visibility=private\xef\xbc\x89\xef\xbc\x8c"
        "\xe7\xa6\x81\xe6\xad\xa2\xe8\xb5\xb7\xe8\x8d\x89\xe4\xbd\x93\xe5\xb1\x82/"
        "\xe5\x85\xac\xe6\x9c\x89/\xe5\x8f\x97\xe4\xbf\x9d\xe6\x8a\xa4\xe8\xa7\x84\xe5\x88\x99"
        "\xe6\x88\x96\xe9\x85\x8d\xe7\xbd\xae\xef\xbc\x88kind=%s\xef\xbc\x89",
        pcKind);
    dao_err_set_hint(
        pstErr,
        "\xe6\xa1\x86\xe6\x9e\xb6\xe4\xb8\x8e\xe5\x85\xac\xe6\x9c\x89\xe8\xa7\x84\xe5\x88\x99"
        "\xe7\xbc\xba\xe5\x8f\xa3\xe8\xaf\xb7\xe6\x94\xb9\xe8\xb5\xb0 dao report-gap\xef\xbc\x88"
        "\xe9\x99\x84 source_chat/evidence/boundary\xef\xbc\x89\xef\xbc\x9b"
        "\xe7\xa1\xae\xe9\x9c\x80\xe5\x8d\x87\xe7\xba\xa7\xe6\xa1\x86\xe6\x9e\xb6\xe8\xaf\xb7"
        "\xe5\x85\x88\xe7\x94\xb1\xe7\x94\xa8\xe6\x88\xb7\xe5\x9c\xa8\xe7\xbb\x88\xe7\xab\xaf"
        "\xe6\x89\xa7\xe8\xa1\x8c dao unlock");
    return DAO_ERR_GATE;
  }
  eRc = dao__draft_check_prereq_view(pstC, pcFromTask, pcCard, &stCards, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stCards);
    return eRc;
  }
  if ((NULL == pcEp) && (NULL != pcFromTask))
  {
    const dao_task_st *pstFt = dao_state_find_task(pstC->pstState, pcFromTask);
    if (NULL != pstFt)
    {
      pcEp = pstFt->pcEpisode;
    }
  }
  eRc = dao__draft_check_rules(pstC, pstArgs, pcKind, pcEp, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stCards);
    return eRc;
  }
  eRc = dao__draft_check_payload(pstC, pstArgs, pcKind, &stLayer, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stCards);
    dao_sb_free(&stLayer);
    return eRc;
  }
  /* G1 防混杂兜底门禁：解析完新建/修改卡层后再次确认道/法层不可由 confounded 样本直接改动 */
  if ((NULL != pcAttrClarity) && (0 == strcmp(pcAttrClarity, "confounded")) &&
      (DM_TRUE == dao__is_dao_or_fa_layer(stLayer.pcData)))
  {
    char acLayerCopy[32];
    (void)snprintf(acLayerCopy, sizeof(acLayerCopy), "%s",
                   (NULL != stLayer.pcData) ? stLayer.pcData : "");
    dao_sv_free(&stCards);
    dao_sb_free(&stLayer);
    return dao__draft_block_confounded_dao_fa(acLayerCopy, pstErr);
  }
  /* DAO-191: advisory-first anti-overfit check (SA-L1 change=措辞 exempt; opt-in strict blocks before emit) */
  {
    const char *pcEffVisChk = (NULL != pcVis) ? pcVis : ((DM_TRUE == bLocked) ? "private" : "public");
    eRc = dao_anti_overfit_check_draft(pstC, pstArgs, pcKind, pcCard, stLayer.pcData, pcEffVisChk,
                                       &pstAntiAdv, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      dao_json_free(pstAntiAdv);
      dao_sv_free(&stCards);
      dao_sb_free(&stLayer);
      return eRc;
    }
  }
  dao_sb_init(&stDraftId);
  (void)dao_cctx_new_id(pstC, "D", &stDraftId);
  dao_sv_init(&stProbs);
  dao_arg_list(pstArgs, "problems", &stProbs);

  pstFields = dao_json_new_obj();
  dao_jset_opt_str(pstFields, "what", pcWhat);
  dao_jset_opt_str(pstFields, "root_cause", dao_arg_opt_str(pstArgs, "root_cause"));
  dao_jset_opt_str(pstFields, "impact_pos", dao__opt_str2(pstArgs, "positive", "impact_pos"));
  dao_jset_opt_str(pstFields, "impact_neg", dao__opt_str2(pstArgs, "negative", "impact_neg"));
  dao_jset_opt_str(pstFields, "guard", dao__opt_str2(pstArgs, "guardrail", "guard"));
  dao_jset_opt_str(pstFields, "observe", dao_arg_opt_str(pstArgs, "observe"));
  dao_jset_opt_str(pstFields, "episode", pcEp);
  if (NULL != pcEvidenceMoment)
  {
    dao_jset_str(pstFields, "evidence_moment", pcEvidenceMoment);
  }
  if (NULL != pcAttrClarity)
  {
    dao_jset_str(pstFields, "attribution_clarity", pcAttrClarity);
  }

  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "id", stDraftId.pcData);
  dao_jset_str(pstEv, "kind", pcKind);
  dao_jset_opt_str(pstEv, "card", pcCard);
  dao_jset_sv(pstEv, "cards", &stCards);
  dao_jset_str(pstEv, "layer", stLayer.pcData);
  dao_jset_str(pstEv, "domain", dao_default_domain_for_flow(pstC->pcFlow, pcDom));
  dao_jset_opt_str(pstEv, "content", dao_arg_opt_str(pstArgs, "content"));
  dao_jset_opt_str(pstEv, "config", dao_arg_opt_str(pstArgs, "config"));
  dao_jset_opt_str(pstEv, "change", dao_arg_opt_str(pstArgs, "change"));
  (void)dao_json_obj_set(pstEv, "fields", pstFields);
  if (NULL != pcEvidenceMoment)
  {
    dao_jset_str(pstEv, "evidence_moment", pcEvidenceMoment);
  }
  if (NULL != pcAttrClarity)
  {
    dao_jset_str(pstEv, "attribution_clarity", pcAttrClarity);
  }
  dao_jset_bool(pstEv, "from_user_words", dao_arg_bool(pstArgs, "from_user_words"));
  if (DM_TRUE == dao_arg_bool(pstArgs, "from_user_words"))
  {
    const dao_json_st *pstRs = dao_json_obj_get(pstArgs, "restatement");
    const dao_json_st *pstSrc =
        ((NULL != pstRs) && (DAO_JSON_OBJ == pstRs->eType)) ? pstRs : pstArgs;
    dao_json_st *pstR = dao_json_new_obj();
    static const char *const apcRk[4] = {"bounds", "context", "judge", "number_kind"};
    size_t uRk = 0u;
    for (uRk = 0u; uRk < 4u; uRk++)
    {
      dao_jset_opt_str(pstR, apcRk[uRk], dao_arg_opt_str(pstSrc, apcRk[uRk]));
    }
    (void)dao_json_obj_set(pstEv, "restatement", pstR);
  }
  dao_jset_opt_str(pstEv, "gap", dao_arg_opt_str(pstArgs, "gap"));
  dao_jset_sv(pstEv, "problems", &stProbs);
  {
    const dao_card_st *pstCrd = (NULL != pcCard) ? dao_lib_get(pstC->pstLib, pcCard) : NULL;
    if ((NULL != pstCrd) && (DM_TRUE == pstCrd->bHasVersion))
    {
      dao_jset_int(pstEv, "base_version", (int64)pstCrd->u32Version);
    }
  }
  {
    const char *pcEffVis = (NULL != pcVis) ? pcVis : ((DM_TRUE == bLocked) ? "private" : "public");
    dao_jset_str(pstEv, "visibility", pcEffVis);
  }
  dao_jset_opt_str(pstEv, "from_task", pcFromTask);
  dao_jset_bool(pstEv, "severe", dao_arg_bool(pstArgs, "severe"));
  dao_jset_opt_str(pstEv, "level", dao_arg_opt_str(pstArgs, "level"));
  eRc = dao_cctx_emit(pstC, "drafted", NULL, pstEv, pstErr);
  dao_json_free(pstEv);
  dao_sv_free(&stCards);
  dao_sv_free(&stProbs);
  dao_sb_free(&stLayer);
  if (DAO_ERR_OK != eRc)
  {
    dao_json_free(pstAntiAdv);
    dao_sb_free(&stDraftId);
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "draft", stDraftId.pcData);
  if (NULL != pstAntiAdv)
  {
    (void)dao_json_obj_set(pstOut, "anti_overfit_advisory", pstAntiAdv);
  }
  if (NULL != pcEvidenceMoment)
  {
    dao_jset_str(pstOut, "evidence_moment", pcEvidenceMoment);
  }
  if (NULL != pcAttrClarity)
  {
    dao_jset_str(pstOut, "attribution_clarity", pcAttrClarity);
  }
  if ((0 == strcmp(pcKind, DAO_Z_CFG)) && (NULL != dao_arg_opt_str(pstArgs, "config")))
  {
    (void)dao_json_obj_set(pstOut, "replay_summary",
                           dao__draft_cfg_replay_summary(pstC, dao_arg_opt_str(pstArgs, "config")));
  }
  dao_sb_free(&stDraftId);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_void_draft(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                   dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcId = NULL;
  const dao_draft_st *pstD = NULL;
  dao_draft_status_st stSt;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  bool_t bMine = DM_FALSE;
  dao_err_code_et eRc = DAO_ERR_OK;

  eRc = dao_arg_req_str(pstArgs, "draft", "draft id", &pcId, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstD = dao_state_find_draft(pstC->pstState, pcId);
  if (NULL == pstD)
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "draft not found: %s", pcId);
  }
  eRc = dao_arg_text(pstArgs, "reason", "void reason", 2u, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((DM_TRUE == pstD->bHasActor) && (pstD->stActor.eRole == pstC->pstActor->eRole) &&
      (NULL != pstD->stActor.pcName) && (NULL != pstC->pstActor->pcName) &&
      (0 == strcmp(pstD->stActor.pcName, pstC->pstActor->pcName)))
  {
    bMine = DM_TRUE;
  }
  if ((DM_FALSE == bMine) && (DAO_ROLE_DIRECTOR != pstC->pstActor->eRole) &&
      (DAO_ROLE_USER != pstC->pstActor->eRole))
  {
    return dao_err_set(pstErr, DAO_ERR_PERMISSION, "only author or director/user can void draft");
  }
  dao_evolve_draft_status(pstC, pstD, &stSt);
  if ((DAO_DST_WRITTEN == stSt.eKind) || (DAO_DST_VOIDED == stSt.eKind) ||
      (DAO_DST_REJECTED == stSt.eKind))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "draft %s in status %s cannot be voided", pcId,
                       dao_draft_status_zh(stSt.eKind));
  }
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "draft", pcId);
  dao_jset_str(pstEv, "reason", dao_arg_opt_str(pstArgs, "reason"));
  dao_jset_str(pstEv, "was", dao_draft_status_zh(stSt.eKind));
  eRc = dao_cctx_emit(pstC, "draft_voided", NULL, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "draft", pcId);
  dao_jset_str(pstOut, "status", "\xe4\xbd\x9c\xe5\xba\x9f");
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_drafts(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcId = dao_arg_opt_str(pstArgs, "draft");
  bool_t bAll = dao_arg_bool(pstArgs, "all");
  dao_json_st *pstOut = NULL;
  dao_json_st *pstArr = NULL;
  size_t uIdx = 0u;

  if (NULL != pcId)
  {
    const dao_draft_st *pstD = dao_state_find_draft(pstC->pstState, pcId);
    if (NULL == pstD)
    {
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "draft not found: %s", pcId);
    }
    *ppstOut = dao__draft_to_json(pstC, pstD, DM_TRUE);
    return DAO_ERR_OK;
  }
  pstOut = dao_json_new_obj();
  pstArr = dao_json_new_arr();
  for (uIdx = 0u; uIdx < pstC->pstState->uDraftsLen; uIdx++)
  {
    const dao_draft_st *pstD = &pstC->pstState->pstDrafts[uIdx];
    dao_draft_status_st stSt;
    dao_evolve_draft_status(pstC, pstD, &stSt);
    if ((DM_FALSE == bAll) && ((DAO_DST_WRITTEN == stSt.eKind) || (DAO_DST_VOIDED == stSt.eKind) ||
                               (DAO_DST_REJECTED == stSt.eKind)))
    {
      continue;
    }
    (void)dao_json_arr_push(pstArr, dao__draft_to_json(pstC, pstD, DM_FALSE));
  }
  (void)dao_json_obj_set(pstOut, "drafts", pstArr);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static const char *dao__first_jstr(dm_in const dao_json_st *pstObj,
                                   dm_in const char *const *ppcKeys, dm_in size_t uCnt)
{
  size_t uK = 0u;

  for (uK = 0u; uK < uCnt; uK++)
  {
    const char *pcV = dao_st_jstr(pstObj, ppcKeys[uK]);
    if ((NULL != pcV) && ('\0' != pcV[0]))
    {
      return pcV;
    }
  }
  return NULL;
}

static dao_json_st *dao__queue_preview3(dm_in const dao_json_st *pstArr, dm_in bool_t bIsGap)
{
  static const char *const apcIdK[4] = {"id", "gap", "task", "key"};
  static const char *const apcTxtK[5] = {"text", "note", "goal", "what", "why"};
  static const char *const apcGapTxtK[5] = {"goal", "note", "text", "what", "why"};
  dao_json_st *pstOut = dao_json_new_arr();
  size_t uLim = ((NULL != pstArr) && (pstArr->u.stArr.uLen < 3u)) ? pstArr->u.stArr.uLen : 3u;
  size_t uI = 0u;

  for (uI = 0u; (NULL != pstArr) && (uI < uLim); uI++)
  {
    const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uI];
    const char *pcA = dao__first_jstr(pstIt, apcIdK, 4u);
    const char *pcB = dao_st_jstr(pstIt, "kind");
    const char *pcC = dao__first_jstr(pstIt, (DM_TRUE == bIsGap) ? apcGapTxtK : apcTxtK, 5u);
    const char *pcCard = (DM_TRUE == bIsGap) ? dao_st_jstr(pstIt, "card") : NULL;
    char acLine[256];
    if (NULL == pcC)
    {
      pcC = dao_st_jstr(dao_json_obj_get(pstIt, "fields"), "what");
    }
    if ((DM_TRUE == bIsGap) && (NULL != pcCard) && ('\0' != pcCard[0]))
    {
      (void)snprintf(acLine, sizeof(acLine), "%s [%s|%s] %s", (NULL != pcA) ? pcA : "-",
                     (NULL != pcB) ? pcB : "-", pcCard, (NULL != pcC) ? pcC : "");
    }
    else
    {
      (void)snprintf(acLine, sizeof(acLine), "%s [%s] %s", (NULL != pcA) ? pcA : "-",
                     (NULL != pcB) ? pcB : "-", (NULL != pcC) ? pcC : "");
    }
    dao_utf8_trim_tail(acLine);
    (void)dao_json_arr_push(pstOut, dao_json_new_str(acLine));
  }
  return pstOut;
}

static const char *dao__queue_sec_canon(dm_in const char *pcSec)
{
  static const char *const apcEn[10] = {"for_user",  "to_approve", "to_write", "drafts",
                                        "judgments", "triggers",   "quiet_triggers",
                                        "gaps",      "missing",    "stop_work"};
  static const char *const apcZh[13][2] = {
      {"\xe5\xbe\x85\xe4\xbd\xa0\xe5\x86\xb3\xe5\xae\x9a", "for_user"},
      {"\xe7\xad\x89\xe7\x94\xa8\xe6\x88\xb7\xe6\x89\xb9", "for_user"},
      {"\xe5\xbe\x85\xe6\x89\xb9\xe8\x8d\x89\xe7\xa8\xbf", "to_approve"},
      {"\xe5\xbe\x85\xe6\x89\xb9", "to_approve"},
      {"\xe5\xbe\x85\xe5\x86\x99\xe5\x85\xa5", "to_write"},
      {"\xe8\x8d\x89\xe7\xa8\xbf", "drafts"},
      {"\xe5\xbe\x85\xe5\x88\xa4\xe6\x96\xad", "judgments"},
      {"\xe8\xa7\xa6\xe5\x8f\x91", "triggers"},
      {"\xe9\x9d\x99\xe9\xbb\x98\xe8\xa7\xa6\xe5\x8f\x91", "quiet_triggers"},
      {"\xe9\x9d\x99\xe9\xbb\x98\xe4\xbf\xa1\xe5\x8f\xb7", "quiet_triggers"},
      {"\xe7\xbc\xba\xe5\x8f\xa3", "gaps"},
      {"\xe6\xbc\x8f\xe5\xa1\xab", "missing"},
      {"\xe5\x81\x9c\xe5\xb7\xa5", "stop_work"}};
  size_t uI = 0u;

  for (uI = 0u; uI < 10u; uI++)
  {
    if (0 == strcmp(pcSec, apcEn[uI]))
    {
      return apcEn[uI];
    }
  }
  for (uI = 0u; uI < 13u; uI++)
  {
    if (0 == strcmp(pcSec, apcZh[uI][0]))
    {
      return apcZh[uI][1];
    }
  }
  return NULL;
}

static void dao__jset_nonempty_str(dm_io dao_json_st *pstObj, dm_in const char *pcKey,
                                   dm_in const char *pcVal)
{
  if ((NULL != pcVal) && ('\0' != pcVal[0]))
  {
    dao_jset_str(pstObj, pcKey, pcVal);
  }
  return;
}

static dao_json_st *dao__queue_collect(dm_io dao_call_ctx_st *pstC, dm_in bool_t bIncludeQuiet)
{
  dao_json_st *pstAll = dao_json_new_obj();
  dao_json_st *pstForUser = dao_json_new_arr();
  dao_json_st *pstToApprove = dao_json_new_arr();
  dao_json_st *pstToWrite = dao_json_new_arr();
  dao_json_st *pstJudgs = dao_json_new_arr();
  dao_json_st *pstGaps = dao_json_new_arr();
  dao_json_st *pstLoud = NULL;
  dao_json_st *pstQuiet = NULL;
  dao_json_st *pstQuietItems = (DM_TRUE == bIncludeQuiet) ? dao_json_new_arr() : NULL;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstC->pstState->uDraftsLen; uIdx++)
  {
    const dao_draft_st *pstD = &pstC->pstState->pstDrafts[uIdx];
    dao_draft_status_st stSt;
    dao_evolve_draft_status(pstC, pstD, &stSt);
    if (DAO_DST_AWAIT_USER == stSt.eKind)
    {
      (void)dao_json_arr_push(pstForUser, dao__draft_to_json(pstC, pstD, DM_FALSE));
    }
    else if ((DAO_DST_AWAIT_DIRECTOR == stSt.eKind) || (DAO_DST_AWAIT_LEVEL == stSt.eKind))
    {
      (void)dao_json_arr_push(pstToApprove, dao__draft_to_json(pstC, pstD, DM_FALSE));
    }
    else if (DAO_DST_APPROVED == stSt.eKind)
    {
      (void)dao_json_arr_push(pstToWrite, dao__draft_to_json(pstC, pstD, DM_FALSE));
    }
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uJudgsLen; uIdx++)
  {
    const dao_judgment_st *pstJ = &pstC->pstState->pstJudgs[uIdx];
    if ((0u == pstJ->uResLen) && (DM_FALSE == dao_review_judg_moot(pstC->pstState, pstJ)))
    {
      (void)dao_json_arr_push(pstJudgs, dao_review_judgment_json(pstJ));
    }
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uGapsLen; uIdx++)
  {
    const dao_gap_st *pstG = &pstC->pstState->pstGaps[uIdx];
    if (NULL == pstG->pcResolved)
    {
      dao_json_st *pstRow = dao_json_new_obj();
      dao_jset_str(pstRow, "gap", pstG->pcId);
      dao_jset_str(pstRow, "kind", pstG->pcKind);
      dao_jset_str(pstRow, "layer", pstG->pcLayer);
      dao_jset_str(pstRow, "goal", pstG->pcGoal);
      dao__jset_nonempty_str(pstRow, "note", pstG->pcNote);
      dao__jset_nonempty_str(pstRow, "post", pstG->pcPost);
      dao__jset_nonempty_str(pstRow, "card", pstG->pcCard);
      dao__jset_nonempty_str(pstRow, "step", pstG->pcStep);
      dao__jset_nonempty_str(pstRow, "source_chat", pstG->pcSourceChat);
      dao__jset_nonempty_str(pstRow, "evidence", pstG->pcEvidence);
      dao__jset_nonempty_str(pstRow, "boundary", pstG->pcBoundary);
      dao__jset_nonempty_str(pstRow, "user_quotes", pstG->pcUserQuotes);
      if ((NULL != pstG->pcSourceChat) && ('\0' != pstG->pcSourceChat[0]) &&
          ((NULL == pstG->pcUserQuotes) || ('\0' == pstG->pcUserQuotes[0])))
      {
        dao_jset_bool(pstRow, "missing_user_quotes", DM_TRUE);
      }
      dao__jset_nonempty_str(pstRow, "origin_device", pstG->pcOriginDevice);
      (void)dao_json_arr_push(pstGaps, pstRow);
    }
  }
  dao__triggers_split_impl(pstC, &pstLoud, &pstQuiet, pstQuietItems);
  (void)dao_json_obj_set(pstAll, "for_user", pstForUser);
  (void)dao_json_obj_set(pstAll, "to_approve", pstToApprove);
  (void)dao_json_obj_set(pstAll, "to_write", pstToWrite);
  (void)dao_json_obj_set(pstAll, "judgments", pstJudgs);
  (void)dao_json_obj_set(pstAll, "triggers", pstLoud);
  (void)dao_json_obj_set(pstAll, "quiet_triggers", pstQuiet);
  if (NULL != pstQuietItems)
  {
    (void)dao_json_obj_set(pstAll, "quiet_items", pstQuietItems);
  }
  (void)dao_json_obj_set(pstAll, "gaps", pstGaps);
  (void)dao_json_obj_set(pstAll, "missing", dao_evolve_missing_json(pstC));
  (void)dao_json_obj_set(pstAll, "stop_work", dao_evolve_stop_items_json(pstC));
  /* DAO-147 (#120 P2-2): 零重复磁盘 I/O，直接用已加载状态计算 card_health 摘要（质检角色跳过） */
  if ((NULL == pstC->pstActor) || (DAO_ROLE_QC != pstC->pstActor->eRole))
  {
    dao_card_health_summary_st stHealth;
    dao_json_st *pstHealthObj = dao_json_new_obj();
    dao_json_st *pstHCounts = dao_json_new_obj();
    dao_card_health_summary_from_state(pstC->pstLib, pstC->pstState, pstC->pstCfg,
                                       dao_cctx_scores(pstC), pstC->pcFlow, &stHealth);
    if ((NULL != pstHealthObj) && (NULL != pstHCounts))
    {
      dao_jset_str(pstHealthObj, "status", stHealth.acVerdict);
      dao_jset_int(pstHealthObj, "actionable_count", (int64)stHealth.uActionableTotal);
      dao_jset_bool(pstHealthObj, "early_exit_recommended", stHealth.bEarlyExit);
      dao_jset_str(pstHealthObj, "summary", stHealth.acOneLiner);
      dao_jset_int(pstHCounts, "weak_or_declining", (int64)stHealth.uWeakOrDeclining);
      dao_jset_int(pstHCounts, "high_na_clauses", (int64)stHealth.uHighNaClauses);
      dao_jset_int(pstHCounts, "unused_active", (int64)stHealth.uUnusedActive);
      dao_jset_int(pstHCounts, "trial_ready", (int64)stHealth.uTrialReady);
      dao_jset_int(pstHCounts, "stale_judgments", (int64)stHealth.uStaleJudgments);
      (void)dao_json_obj_set(pstHealthObj, "counts", pstHCounts);
      (void)dao_json_obj_set(pstAll, "card_health", pstHealthObj);
    }
    else
    {
      dao_json_free(pstHealthObj);
      dao_json_free(pstHCounts);
    }
  }
  return pstAll;
}

static void dao__queue_slice_arr(dm_in const dao_json_st *pstSrc, dm_in size_t uStart,
                                 dm_in size_t uEnd, dm_io size_t *puPos,
                                 dm_io dao_json_st *pstItems)
{
  size_t uI = 0u;

  for (uI = 0u; (NULL != pstSrc) && (uI < pstSrc->u.stArr.uLen); uI++)
  {
    if ((*puPos >= uStart) && (*puPos < uEnd))
    {
      (void)dao_json_arr_push(pstItems, dao_st_jclone_opt(pstSrc->u.stArr.ppstItems[uI]));
    }
    (*puPos)++;
  }
  return;
}

static void dao__queue_slice_tagged(dm_in const dao_json_st *pstSrc, dm_in bool_t bQuietTag,
                                    dm_in size_t uStart, dm_in size_t uEnd, dm_io size_t *puPos,
                                    dm_io dao_json_st *pstItems)
{
  size_t uI = 0u;

  for (uI = 0u; (NULL != pstSrc) && (uI < pstSrc->u.stArr.uLen); uI++)
  {
    if ((*puPos >= uStart) && (*puPos < uEnd))
    {
      dao_json_st *pstClone = dao_st_jclone_opt(pstSrc->u.stArr.ppstItems[uI]);
      if ((NULL != pstClone) && (DAO_JSON_OBJ == pstClone->eType))
      {
        dao_jset_bool(pstClone, "quiet", bQuietTag);
      }
      (void)dao_json_arr_push(pstItems, pstClone);
    }
    (*puPos)++;
  }
  return;
}

static dao_err_code_et dao__queue_page(dm_in const dao_json_st *pstAll,
                                       dm_in const dao_json_st *pstArgs, dm_in const char *pcSec,
                                       dm_in bool_t bGapsOnly, dm_out dao_json_st **ppstOut,
                                       dm_out dao_error_st *pstErr)
{
  const char *pcCanon = dao__queue_sec_canon(pcSec);
  double dV = 0.0;
  size_t uPage = 1u;
  size_t uPsize = 20u;
  size_t uStart = 0u;
  size_t uEnd = 0u;
  size_t uTotal = 0u;
  dao_json_st *pstItems = NULL;
  dao_json_st *pstOut = NULL;

  if (NULL == pcCanon)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "unknown queue section: %s", pcSec);
  }
  if ((DM_TRUE == dao_arg_f64(pstArgs, "page", &dV)) && (0 != isfinite(dV)) && (dV >= 1.0))
  {
    uPage = (dV > 1000000.0) ? 1000000u : (size_t)dV;
  }
  if ((DM_TRUE == dao_arg_f64(pstArgs, "page_size", &dV)) && (0 != isfinite(dV)) && (dV >= 1.0))
  {
    uPsize = (dV > 200.0) ? 200u : (size_t)dV;
  }
  uStart = (uPage - 1u) * uPsize;
  uEnd = uStart + uPsize;
  pstItems = dao_json_new_arr();
  if (0 == strcmp(pcCanon, "drafts"))
  {
    dao__queue_slice_arr(dao_json_obj_get(pstAll, "for_user"), uStart, uEnd, &uTotal, pstItems);
    dao__queue_slice_arr(dao_json_obj_get(pstAll, "to_approve"), uStart, uEnd, &uTotal, pstItems);
    dao__queue_slice_arr(dao_json_obj_get(pstAll, "to_write"), uStart, uEnd, &uTotal, pstItems);
  }
  else if (0 == strcmp(pcCanon, "quiet_triggers"))
  {
    dao__queue_slice_tagged(dao_json_obj_get(pstAll, "quiet_items"), DM_TRUE, uStart, uEnd,
                            &uTotal, pstItems);
  }
  else if ((0 == strcmp(pcCanon, "triggers")) && (DM_TRUE == dao_arg_bool(pstArgs, "include_quiet")))
  {
    dao__queue_slice_tagged(dao_json_obj_get(pstAll, "triggers"), DM_FALSE, uStart, uEnd, &uTotal,
                            pstItems);
    dao__queue_slice_tagged(dao_json_obj_get(pstAll, "quiet_items"), DM_TRUE, uStart, uEnd,
                            &uTotal, pstItems);
  }
  else
  {
    dao__queue_slice_arr(dao_json_obj_get(pstAll, pcCanon), uStart, uEnd, &uTotal, pstItems);
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "section", pcCanon);
  dao_jset_int(pstOut, "total", (int64)uTotal);
  dao_jset_int(pstOut, "page", (int64)uPage);
  dao_jset_int(pstOut, "page_size", (int64)uPsize);
  (void)dao_json_obj_set(pstOut, "items", pstItems);
  if (DM_FALSE == bGapsOnly)
  {
    (void)dao_json_obj_set(pstOut, "quiet_counts",
                           dao_st_jclone_opt(dao_json_obj_get(pstAll, "quiet_triggers")));
  }
  if ((DM_FALSE == bGapsOnly) &&
      ((0 == strcmp(pcCanon, "triggers")) || (0 == strcmp(pcCanon, "quiet_triggers"))) &&
      (NULL != dao_json_obj_get(pstAll, "quiet_items")))
  {
    (void)dao_json_obj_set(pstOut, "quiet_items",
                           dao_st_jclone_opt(dao_json_obj_get(pstAll, "quiet_items")));
  }
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static int dao__queue_flow_dir_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  if ((NULL != pcName) && ('.' != pcName[0]) &&
      ((DAO_DIRENT_DIR == iType) || (DAO_DIRENT_LINK == iType) || (DAO_DIRENT_UNKNOWN == iType)))
  {
    (void)dao_sv_push((dao_sv_st *)pvUser, pcName);
  }
  return 0;
}

static bool_t dao__queue_flow_dir_valid(dm_in const char *pcFlowDir)
{
  dao_sb_st stCfgPath;
  dao_sb_st stRecPath;
  bool_t bOk = DM_FALSE;

  if ((NULL == pcFlowDir) || (DM_FALSE == dao_plat_path_is_dir(pcFlowDir)))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stCfgPath);
  dao_sb_init(&stRecPath);
  (void)dao_sb_appendf(&stCfgPath, "%s/config.toml", pcFlowDir);
  (void)dao_sb_appendf(&stRecPath, "%s/data/records", pcFlowDir);
  bOk = ((DM_TRUE == dao_plat_path_is_file(stCfgPath.pcData)) ||
         (DM_TRUE == dao_plat_path_is_dir(stRecPath.pcData)))
            ? DM_TRUE
            : DM_FALSE;
  dao_sb_free(&stCfgPath);
  dao_sb_free(&stRecPath);
  return bOk;
}

static void dao__queue_discover_flows(dm_in const char *pcRoot, dm_io dao_sv_st *pstOutFlows)
{
  dao_sb_st stPath;
  dao_sv_st stYongCand;
  size_t uIdx = 0u;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]) || (NULL == pstOutFlows))
  {
    return;
  }
  dao_sb_init(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/ti", pcRoot);
  if (DM_TRUE == dao__queue_flow_dir_valid(stPath.pcData))
  {
    (void)dao_sv_push(pstOutFlows, "ti");
  }
  dao_sb_clear(&stPath);
  (void)dao_sb_appendf(&stPath, "%s/yong", pcRoot);
  if (DM_TRUE == dao_plat_path_is_dir(stPath.pcData))
  {
    dao_sv_init(&stYongCand);
    (void)dao_plat_scandir(stPath.pcData, dao__queue_flow_dir_cb, &stYongCand);
    dao_sv_sort(&stYongCand);
    for (uIdx = 0u; uIdx < stYongCand.uLen; uIdx++)
    {
      dao_sb_clear(&stPath);
      (void)dao_sb_appendf(&stPath, "%s/yong/%s", pcRoot, stYongCand.ppcItems[uIdx]);
      if (DM_TRUE == dao__queue_flow_dir_valid(stPath.pcData))
      {
        (void)dao_sv_push(pstOutFlows, stYongCand.ppcItems[uIdx]);
      }
    }
    dao_sv_free(&stYongCand);
  }
  dao_sb_free(&stPath);
  return;
}

static dao_err_code_et dao__queue_collect_one_flow(dm_in const dao_call_ctx_st *pstParentC,
                                                   dm_in const char *pcFlow,
                                                   dm_in bool_t bIncludeQuiet,
                                                   dm_out dao_json_st **ppstOut)
{
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_record_store_st stStore;
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_state_st stState;
  dao_call_ctx_st stSubC;
  dao_sb_st stRecDir;
  dao_error_st stIgn;
  dao_err_code_et eRc = DAO_ERR_OK;
  bool_t bCfgOk = DM_FALSE;
  bool_t bLibOk = DM_FALSE;
  bool_t bStoreOk = DM_FALSE;
  bool_t bEvsOk = DM_FALSE;
  bool_t bStateOk = DM_FALSE;
  const char *pcDevice = NULL;

  *ppstOut = NULL;
  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stLib, 0, sizeof(stLib));
  memset(&stStore, 0, sizeof(stStore));
  memset(&stEvs, 0, sizeof(stEvs));
  memset(&stRep, 0, sizeof(stRep));
  memset(&stState, 0, sizeof(stState));
  memset(&stSubC, 0, sizeof(stSubC));
  dao_sb_init(&stRecDir);
  dao_err_clear(&stIgn);
  dao_sv_init(&stSubC.stIssuedIds);
  dao_kv_init(&stSubC.stFingerprints);

  eRc = dao_config_load(pstParentC->pcRoot, pcFlow, &stCfg, &stIgn);
  if (DAO_ERR_OK == eRc)
  {
    bCfgOk = DM_TRUE;
    dao_resolve_records_dir(pstParentC->pcRoot, &stCfg, pcFlow, &stRecDir);
    eRc = dao_lib_load(pstParentC->pcRoot, pcFlow, &stLib, &stIgn);
  }
  if (DAO_ERR_OK == eRc)
  {
    bLibOk = DM_TRUE;
    pcDevice = ((NULL != pstParentC->pstStore) && (NULL != pstParentC->pstStore->pcDevice))
                   ? pstParentC->pstStore->pcDevice
                   : "local";
    eRc = dao_records_store_init(stRecDir.pcData, pcDevice, &stStore);
  }
  if (DAO_ERR_OK == eRc)
  {
    bStoreOk = DM_TRUE;
    eRc = dao_records_load(&stStore, &stEvs, &stRep, &stIgn);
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
    stSubC.pcRoot = pstParentC->pcRoot;
    stSubC.pcFlow = pcFlow;
    stSubC.pstCfg = &stCfg;
    stSubC.pstLib = &stLib;
    stSubC.pstStore = &stStore;
    stSubC.pstState = &stState;
    stSubC.pstActor = pstParentC->pstActor;
    stSubC.bReadOnly = DM_TRUE;
    *ppstOut = dao__queue_collect(&stSubC, bIncludeQuiet);
  }

  if (DM_TRUE == stSubC.bScoresReady)
  {
    dao_scores_free(&stSubC.stScores);
  }
  dao_sv_free(&stSubC.stIssuedIds);
  dao_kv_free(&stSubC.stFingerprints);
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

typedef struct dao__queue_item_tag
{
  const char *pcFlow;
  const char *pcItemType;
  const char *pcQueueTag;
  bool_t bHasQuiet;
  bool_t bQuietVal;
} dao__queue_item_tag_st;

static void dao__queue_push_flow_arr(dm_in const dao_json_st *pstArr,
                                     dm_in const dao__queue_item_tag_st *pstTag,
                                     dm_io dao_json_st *pstDst)
{
  size_t uI = 0u;

  for (uI = 0u; (NULL != pstArr) && (uI < pstArr->u.stArr.uLen); uI++)
  {
    dao_json_st *pstClone = dao_st_jclone_opt(pstArr->u.stArr.ppstItems[uI]);
    if ((NULL != pstClone) && (DAO_JSON_OBJ == pstClone->eType))
    {
      dao_jset_str(pstClone, "flow", pstTag->pcFlow);
      dao__jset_nonempty_str(pstClone, "item_type", pstTag->pcItemType);
      dao__jset_nonempty_str(pstClone, "queue", pstTag->pcQueueTag);
      if (DM_TRUE == pstTag->bHasQuiet)
      {
        dao_jset_bool(pstClone, "quiet", pstTag->bQuietVal);
      }
    }
    (void)dao_json_arr_push(pstDst, pstClone);
  }
  return;
}

static void dao__queue_append_flow_items(dm_in const dao_json_st *pstFlowAll,
                                         dm_in const char *pcFlow, dm_in const char *pcCanon,
                                         dm_in bool_t bIncludeQuiet, dm_io dao_json_st *pstItems)
{
  dao__queue_item_tag_st stTag;

  memset(&stTag, 0, sizeof(stTag));
  stTag.pcFlow = pcFlow;
  if ((NULL == pcCanon) || (0 == strcmp(pcCanon, "drafts")))
  {
    stTag.pcItemType = "draft";
    stTag.pcQueueTag = "for_user";
    dao__queue_push_flow_arr(dao_json_obj_get(pstFlowAll, "for_user"), &stTag, pstItems);
    stTag.pcQueueTag = "to_approve";
    dao__queue_push_flow_arr(dao_json_obj_get(pstFlowAll, "to_approve"), &stTag, pstItems);
    stTag.pcQueueTag = "to_write";
    dao__queue_push_flow_arr(dao_json_obj_get(pstFlowAll, "to_write"), &stTag, pstItems);
    if (NULL == pcCanon)
    {
      stTag.pcItemType = "gap";
      stTag.pcQueueTag = NULL;
      dao__queue_push_flow_arr(dao_json_obj_get(pstFlowAll, "gaps"), &stTag, pstItems);
    }
    return;
  }
  if ((0 == strcmp(pcCanon, "for_user")) || (0 == strcmp(pcCanon, "to_approve")) ||
      (0 == strcmp(pcCanon, "to_write")))
  {
    stTag.pcItemType = "draft";
    stTag.pcQueueTag = pcCanon;
    dao__queue_push_flow_arr(dao_json_obj_get(pstFlowAll, pcCanon), &stTag, pstItems);
    return;
  }
  if (0 == strcmp(pcCanon, "gaps"))
  {
    stTag.pcItemType = "gap";
    dao__queue_push_flow_arr(dao_json_obj_get(pstFlowAll, "gaps"), &stTag, pstItems);
    return;
  }
  if (0 == strcmp(pcCanon, "quiet_triggers"))
  {
    stTag.bHasQuiet = DM_TRUE;
    stTag.bQuietVal = DM_TRUE;
    dao__queue_push_flow_arr(dao_json_obj_get(pstFlowAll, "quiet_items"), &stTag, pstItems);
    return;
  }
  if ((0 == strcmp(pcCanon, "triggers")) && (DM_TRUE == bIncludeQuiet))
  {
    stTag.bHasQuiet = DM_TRUE;
    stTag.bQuietVal = DM_FALSE;
    dao__queue_push_flow_arr(dao_json_obj_get(pstFlowAll, "triggers"), &stTag, pstItems);
    stTag.bQuietVal = DM_TRUE;
    dao__queue_push_flow_arr(dao_json_obj_get(pstFlowAll, "quiet_items"), &stTag, pstItems);
    return;
  }
  dao__queue_push_flow_arr(dao_json_obj_get(pstFlowAll, pcCanon), &stTag, pstItems);
  return;
}

static void dao__queue_merge_one_flow(dm_in const char *pcFlow, dm_in const dao_json_st *pstFlowAll,
                                      dm_in const char *pcCanon, dm_in bool_t bIncludeQuiet,
                                      dm_in bool_t bGapsOnly, dm_io dao_json_st *pstByFlow,
                                      dm_io dao_json_st *pstItems, dm_io size_t *puTotalDrafts,
                                      dm_io size_t *puTotalGaps)
{
  static const char *const apcSecs[8] = {"for_user", "to_approve", "to_write", "judgments",
                                         "triggers", "gaps",       "missing",  "stop_work"};
  dao_json_st *pstEntry = dao_json_new_obj();
  dao_json_st *pstCounts = dao_json_new_obj();
  dao_json_st *pstPrev = dao_json_new_obj();
  size_t uDraftSum = 0u;
  size_t uGapCnt = 0u;
  size_t uIdx = 0u;

  if (DM_TRUE == bGapsOnly)
  {
    const dao_json_st *pstGaps = dao_json_obj_get(pstFlowAll, "gaps");
    uGapCnt = (NULL != pstGaps) ? pstGaps->u.stArr.uLen : 0u;
    dao_jset_int(pstCounts, "gaps", (int64)uGapCnt);
    (void)dao_json_obj_set(pstPrev, "gaps", dao__queue_preview3(pstGaps, DM_TRUE));
  }
  else
  {
    for (uIdx = 0u; uIdx < 8u; uIdx++)
    {
      const dao_json_st *pstArr = dao_json_obj_get(pstFlowAll, apcSecs[uIdx]);
      size_t uLen = (NULL != pstArr) ? pstArr->u.stArr.uLen : 0u;
      dao_jset_int(pstCounts, apcSecs[uIdx], (int64)uLen);
      (void)dao_json_obj_set(
          pstPrev, apcSecs[uIdx],
          dao__queue_preview3(pstArr, (0 == strcmp(apcSecs[uIdx], "gaps")) ? DM_TRUE : DM_FALSE));
      if (uIdx < 3u)
      {
        uDraftSum += uLen;
      }
      if (5u == uIdx)
      {
        uGapCnt = uLen;
      }
    }
    if (DM_TRUE == bIncludeQuiet)
    {
      const dao_json_st *pstQi = dao_json_obj_get(pstFlowAll, "quiet_items");
      dao_jset_int(pstCounts, "quiet_items", (NULL != pstQi) ? (int64)pstQi->u.stArr.uLen : 0);
      (void)dao_json_obj_set(pstPrev, "quiet_items", dao__queue_preview3(pstQi, DM_FALSE));
    }
    dao_jset_int(pstCounts, "drafts", (int64)uDraftSum);
  }
  (void)dao_json_obj_set(pstEntry, "counts", pstCounts);
  (void)dao_json_obj_set(pstEntry, "preview", pstPrev);
  if (DM_FALSE == bGapsOnly)
  {
    const dao_json_st *pstCh = dao_json_obj_get(pstFlowAll, "card_health");
    if (NULL != pstCh)
    {
      (void)dao_json_obj_set(pstEntry, "card_health", dao_st_jclone_opt(pstCh));
    }
  }
  (void)dao_json_obj_set(pstByFlow, pcFlow, pstEntry);
  *puTotalDrafts += uDraftSum;
  *puTotalGaps += uGapCnt;
  dao__queue_append_flow_items(pstFlowAll, pcFlow, pcCanon, bIncludeQuiet, pstItems);
  return;
}

static dao_err_code_et dao__queue_all_flows(dm_io dao_call_ctx_st *pstC, dm_in const char *pcSec,
                                            dm_in const char *pcCanon, dm_in bool_t bIncludeQuiet,
                                            dm_in bool_t bGapsOnly, dm_out dao_json_st **ppstOut,
                                            dm_out dao_error_st *pstErr)
{
  dao_sv_st stFlows;
  dao_sv_st stScanned;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstByFlow = NULL;
  dao_json_st *pstItems = NULL;
  size_t uTotalDrafts = 0u;
  size_t uTotalGaps = 0u;
  size_t uIdx = 0u;

  if ((NULL != pcSec) && (NULL == pcCanon))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "unknown queue section: %s", pcSec);
  }
  dao_sv_init(&stFlows);
  dao_sv_init(&stScanned);
  dao__queue_discover_flows(pstC->pcRoot, &stFlows);
  pstOut = dao_json_new_obj();
  pstByFlow = dao_json_new_obj();
  pstItems = dao_json_new_arr();

  if (0u == stFlows.uLen)
  {
    const char *pcCurFlow =
        ((NULL != pstC->pcFlow) && ('\0' != pstC->pcFlow[0])) ? pstC->pcFlow : "default";
    dao_json_st *pstFlowAll = dao__queue_collect(pstC, bIncludeQuiet);
    (void)dao_sv_push(&stScanned, pcCurFlow);
    dao__queue_merge_one_flow(pcCurFlow, pstFlowAll, pcCanon, bIncludeQuiet, bGapsOnly, pstByFlow,
                              pstItems, &uTotalDrafts, &uTotalGaps);
    dao_json_free(pstFlowAll);
  }
  else
  {
    for (uIdx = 0u; uIdx < stFlows.uLen; uIdx++)
    {
      const char *pcFlow = stFlows.ppcItems[uIdx];
      dao_json_st *pstFlowAll = NULL;
      if ((DAO_ERR_OK == dao__queue_collect_one_flow(pstC, pcFlow, bIncludeQuiet, &pstFlowAll)) &&
          (NULL != pstFlowAll))
      {
        (void)dao_sv_push(&stScanned, pcFlow);
        dao__queue_merge_one_flow(pcFlow, pstFlowAll, pcCanon, bIncludeQuiet, bGapsOnly, pstByFlow,
                                  pstItems, &uTotalDrafts, &uTotalGaps);
        dao_json_free(pstFlowAll);
      }
    }
  }

  dao_jset_bool(pstOut, "all_flows", DM_TRUE);
  dao_jset_str(pstOut, "section", (NULL != pcCanon) ? pcCanon : "all");
  dao_jset_sv(pstOut, "flows_scanned", &stScanned);
  if (DM_FALSE == bGapsOnly)
  {
    dao_sb_st stChSum;
    const char *pcFirstWarnFlow = NULL;
    size_t uWarnFlows = 0u;
    dao_jset_int(pstOut, "total_drafts", (int64)uTotalDrafts);
    dao_sb_init(&stChSum);
    for (uIdx = 0u; uIdx < stScanned.uLen; uIdx++)
    {
      const char *pcF = stScanned.ppcItems[uIdx];
      const dao_json_st *pstFEnt = dao_json_obj_get(pstByFlow, pcF);
      const dao_json_st *pstCh = (NULL != pstFEnt) ? dao_json_obj_get(pstFEnt, "card_health") : NULL;
      double dAct = 0.0;
      if ((NULL != pstCh) && (DM_TRUE == dao_st_jnum(pstCh, "actionable_count", &dAct)) &&
          (dAct >= 3.0))
      {
        if (uWarnFlows > 0u)
        {
          (void)dao_sb_append(&stChSum, ", ");
        }
        else
        {
          pcFirstWarnFlow = pcF;
        }
        (void)dao_sb_appendf(&stChSum, "%s=%u", pcF, (unsigned)dAct);
        uWarnFlows++;
      }
    }
    if (0u == uWarnFlows)
    {
      dao_jset_str(pstOut, "card_health_summary", "CLEAN_SKIP (all flows < 3 actionable)");
    }
    else
    {
      (void)dao_sb_appendf(&stChSum,
                           "; run: dao --flow %s --role \xe6\x80\xbb\xe7\x9b\x91 report "
                           "kind=\xe5\x8d\xa1\xe5\xba\x93\xe4\xbd\x93\xe6\xa3\x80",
                           (NULL != pcFirstWarnFlow) ? pcFirstWarnFlow : "ti");
      dao_jset_str(pstOut, "card_health_summary", stChSum.pcData);
    }
    dao_sb_free(&stChSum);
  }
  dao_jset_int(pstOut, "total_gaps", (int64)uTotalGaps);
  (void)dao_json_obj_set(pstOut, "by_flow", pstByFlow);
  (void)dao_json_obj_set(pstOut, "items", pstItems);

  dao_sv_free(&stScanned);
  dao_sv_free(&stFlows);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static dao_err_code_et dao__queue_check_qc_scope(dm_in const dao_call_ctx_st *pstC,
                                                 dm_in const dao_json_st *pstArgs,
                                                 dm_in const char *pcSec,
                                                 dm_in const char *pcCanon,
                                                 dm_out dao_error_st *pstErr)
{
  const dao_json_st *pstSecArg = NULL;

  if ((NULL == pstC) || (NULL == pstC->pstActor) || (DAO_ROLE_QC != pstC->pstActor->eRole))
  {
    return DAO_ERR_OK;
  }
  if (DM_TRUE == dao_arg_bool(pstArgs, "all"))
  {
    return dao_err_set(
        pstErr, DAO_ERR_PERMISSION,
        "role \xe8\xb4\xa8\xe6\xa3\x80 may only read dao_queue with section=gaps (all=true is forbidden)");
  }
  if (DM_TRUE == dao_arg_bool(pstArgs, "include_quiet"))
  {
    return dao_err_set(
        pstErr, DAO_ERR_PERMISSION,
        "role \xe8\xb4\xa8\xe6\xa3\x80 may only read dao_queue with section=gaps (include_quiet=true is forbidden)");
  }
  pstSecArg = (NULL != pstArgs) ? dao_json_obj_get(pstArgs, "section") : NULL;
  if (NULL == pstSecArg)
  {
    return dao_err_set(
        pstErr, DAO_ERR_PERMISSION,
        "role \xe8\xb4\xa8\xe6\xa3\x80 requires explicit section=gaps when calling dao_queue");
  }
  if ((DAO_JSON_STR != pstSecArg->eType) || (NULL == pcSec) || ('\0' == pcSec[0]))
  {
    return dao_err_set(
        pstErr, DAO_ERR_PERMISSION,
        "role \xe8\xb4\xa8\xe6\xa3\x80 requires string section=gaps when calling dao_queue");
  }
  if (NULL == pcCanon)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "unknown queue section: %s", pcSec);
  }
  if (0 != strcmp(pcCanon, "gaps"))
  {
    return dao_err_set(
        pstErr, DAO_ERR_PERMISSION,
        "role \xe8\xb4\xa8\xe6\xa3\x80 may only read dao_queue section=gaps (got section=%s)",
        pcCanon);
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_queue(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  static const char *const apcSecs[8] = {"for_user", "to_approve", "to_write", "judgments",
                                         "triggers", "gaps",       "missing",  "stop_work"};
  const char *pcSec = dao_arg_opt_str(pstArgs, "section");
  const char *pcCanon = (NULL != pcSec) ? dao__queue_sec_canon(pcSec) : NULL;
  bool_t bIncQuiet = (DM_TRUE == dao_arg_bool(pstArgs, "include_quiet")) ||
                     ((NULL != pcCanon) && (0 == strcmp(pcCanon, "quiet_triggers")));
  bool_t bGapsOnly =
      ((NULL != pstC) && (NULL != pstC->pstActor) && (DAO_ROLE_QC == pstC->pstActor->eRole))
          ? DM_TRUE
          : DM_FALSE;
  dao_err_code_et eScopeRc = DAO_ERR_OK;
  dao_json_st *pstAll = NULL;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstCounts = NULL;
  dao_json_st *pstPrev = NULL;
  size_t uDraftSum = 0u;
  size_t uIdx = 0u;

  eScopeRc = dao__queue_check_qc_scope(pstC, pstArgs, pcSec, pcCanon, pstErr);
  if (DAO_ERR_OK != eScopeRc)
  {
    return eScopeRc;
  }
  if (DM_TRUE == dao_arg_bool(pstArgs, "all_flows"))
  {
    return dao__queue_all_flows(pstC, pcSec, pcCanon, bIncQuiet, bGapsOnly, ppstOut, pstErr);
  }
  pstAll = dao__queue_collect(pstC, bIncQuiet);

  if (DM_TRUE == dao_arg_bool(pstArgs, "all"))
  {
    *ppstOut = pstAll;
    return DAO_ERR_OK;
  }
  if (NULL != pcSec)
  {
    dao_err_code_et eRc = dao__queue_page(pstAll, pstArgs, pcSec, bGapsOnly, ppstOut, pstErr);
    dao_json_free(pstAll);
    return eRc;
  }
  pstOut = dao_json_new_obj();
  pstCounts = dao_json_new_obj();
  pstPrev = dao_json_new_obj();
  for (uIdx = 0u; uIdx < 8u; uIdx++)
  {
    const dao_json_st *pstArr = dao_json_obj_get(pstAll, apcSecs[uIdx]);
    size_t uLen = (NULL != pstArr) ? pstArr->u.stArr.uLen : 0u;
    dao_jset_int(pstCounts, apcSecs[uIdx], (int64)uLen);
    (void)dao_json_obj_set(
        pstPrev, apcSecs[uIdx],
        dao__queue_preview3(pstArr, (0 == strcmp(apcSecs[uIdx], "gaps")) ? DM_TRUE : DM_FALSE));
    uDraftSum += (uIdx < 3u) ? uLen : 0u;
  }
  if (DM_TRUE == bIncQuiet)
  {
    const dao_json_st *pstQi = dao_json_obj_get(pstAll, "quiet_items");
    dao_jset_int(pstCounts, "quiet_items", (NULL != pstQi) ? (int64)pstQi->u.stArr.uLen : 0);
    (void)dao_json_obj_set(pstPrev, "quiet_items", dao__queue_preview3(pstQi, DM_FALSE));
    if (NULL != pstQi)
    {
      (void)dao_json_obj_set(pstOut, "quiet_items", dao_st_jclone_opt(pstQi));
    }
  }
  dao_jset_int(pstCounts, "drafts", (int64)uDraftSum);
  /* DAO-023: 未闭环问题总计数 + 前 5 条 ID */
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
  /* DAO-127: 活跃显式容忍债计数 + 前 5 条摘要（不改动既有 8 栏） */
  {
    dao_json_st *pstTolDebts =
        dao_rework_collect_tolerated_debts_json(pstC->pstState, NULL, NULL);
    size_t uTolCnt = (NULL != pstTolDebts) ? pstTolDebts->u.stArr.uLen : 0u;
    dao_sv_st stTolTop;
    size_t uD = 0u;
    dao_sv_init(&stTolTop);
    for (uD = 0u; (uD < uTolCnt) && (stTolTop.uLen < 5u); uD++)
    {
      const dao_json_st *pstRow = pstTolDebts->u.stArr.ppstItems[uD];
      const char *pcRef = dao_st_jstr(pstRow, "tolerance_ref");
      const char *pcTask = dao_st_jstr(pstRow, "task");
      dao_sb_st stItem;
      dao_sb_init(&stItem);
      (void)dao_sb_appendf(&stItem, "%s/%s", (NULL != pcRef) ? pcRef : "",
                           (NULL != pcTask) ? pcTask : "");
      (void)dao_sv_push(&stTolTop, stItem.pcData);
      dao_sb_free(&stItem);
    }
    dao_jset_int(pstOut, "tolerated_debts_count", (int64)uTolCnt);
    dao_jset_sv(pstOut, "tolerated_debts_top", &stTolTop);
    dao_sv_free(&stTolTop);
    dao_json_free(pstTolDebts);
  }
  dao_jset_str(pstOut, "mode", "summary");
  (void)dao_json_obj_set(pstOut, "counts", pstCounts);
  (void)dao_json_obj_set(pstOut, "preview", pstPrev);
  if (DM_FALSE == bGapsOnly)
  {
    const dao_json_st *pstCh = dao_json_obj_get(pstAll, "card_health");
    if (NULL != pstCh)
    {
      (void)dao_json_obj_set(pstOut, "card_health", dao_st_jclone_opt(pstCh));
    }
  }
  (void)dao_json_obj_set(pstOut, "quiet_counts",
                         dao_st_jclone_opt(dao_json_obj_get(pstAll, "quiet_triggers")));
  (void)dao_json_obj_set(pstOut, "quiet_triggers",
                         dao_st_jclone_opt(dao_json_obj_get(pstAll, "quiet_triggers")));
  dao_json_free(pstAll);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static dao_err_code_et dao__emit_approved(dm_io dao_call_ctx_st *pstC,
                                          dm_in const dao_json_st *pstArgs, dm_in const char *pcDec,
                                          dm_in const char *pcLevel, dm_out dao_error_st *pstErr)
{
  dao_json_st *pstEv = dao_json_new_obj();
  const char *pcNote = dao_arg_opt_str(pstArgs, "note");
  const char *pcRevRef = dao_arg_opt_str(pstArgs, "review_ref");
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_jset_str(pstEv, "draft", dao_arg_opt_str(pstArgs, "draft"));
  dao_jset_str(pstEv, "decision", pcDec);
  dao_jset_opt_str(pstEv, "level", pcLevel);
  dao_jset_str(pstEv, "note", (NULL != pcNote) ? pcNote : "");
  dao_jset_opt_str(pstEv, "review_ref", pcRevRef);
  dao_jset_bool(pstEv, "on_behalf", DM_FALSE);
  eRc = dao_cctx_emit(pstC, "approved", NULL, pstEv, pstErr);
  dao_json_free(pstEv);
  return eRc;
}

static bool_t dao__draft_needs_strict_review_ref(dm_in const dao_draft_st *pstD)
{
  if (NULL == pstD)
  {
    return DM_FALSE;
  }
  if ((DM_TRUE == pstD->bIsBatch) ||
      ((NULL != pstD->pcDomain) && (0 == strcmp(pstD->pcDomain, "\xe4\xbd\x93"))) ||
      ((NULL != pstD->pcChange) && (0 == strcmp(pstD->pcChange, DAO_Z_SUBST))))
  {
    return DM_TRUE;
  }
  if ((NULL != pstD->pcKind) &&
      ((0 == strcmp(pstD->pcKind, DAO_Z_CFG)) || (0 == strcmp(pstD->pcKind, DAO_Z_MERGE)) ||
       (0 == strcmp(pstD->pcKind, "\xe6\x9b\xbf\xe6\x8d\xa2")) ||
       (0 == strcmp(pstD->pcKind, DAO_Z_RETIRE))))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

dao_err_code_et dao_eng_approve(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcId = NULL;
  const char *pcDec = NULL;
  const char *pcLevel = dao_arg_opt_str(pstArgs, "level");
  const char *pcNote = dao_arg_opt_str(pstArgs, "note");
  const char *pcRevRef = dao_arg_opt_str(pstArgs, "review_ref");
  const dao_draft_st *pstD = NULL;
  dao_draft_status_st stSt;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = dao_arg_req_str(pstArgs, "draft", "draft id", &pcId, pstErr);

  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_arg_req_str(pstArgs, "decision", "批准/驳回/定等级", &pcDec, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((0 != strcmp(pcDec, DAO_Z_APPROVE)) && (0 != strcmp(pcDec, DAO_Z_REJECT)) &&
      (0 != strcmp(pcDec, DAO_Z_SETLV)))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "decision must be 批准/驳回/定等级");
  }
  if ((0 == strcmp(pcDec, DAO_Z_REJECT)) &&
      ((NULL == pcNote) || (dao_utf8_char_count(pcNote) < 2u)))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "rejecting draft requires note");
  }
  pstD = dao_state_find_draft(pstC->pstState, pcId);
  if (NULL == pstD)
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "draft not found: %s", pcId);
  }
  dao_evolve_draft_status(pstC, pstD, &stSt);
  if ((DAO_DST_APPROVED == stSt.eKind) && (0 == strcmp(pcDec, DAO_Z_REJECT)))
  {
    eRc = dao_review_try_void_approved_draft(pstC, pstD, pcNote, ppstOut, pstErr);
    if (DAO_ERR_NOT_FOUND != eRc)
    {
      return eRc;
    }
  }
  if ((DAO_DST_WRITTEN == stSt.eKind) || (DAO_DST_VOIDED == stSt.eKind) ||
      (DAO_DST_REJECTED == stSt.eKind) || (DAO_DST_APPROVED == stSt.eKind))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "draft %s already %s", pcId,
                       dao_draft_status_zh(stSt.eKind));
  }
  /* 共识 #7 先审后批强门禁：批准前必须给出审核依据（review_ref 或小改 note>=4） */
  if (0 == strcmp(pcDec, DAO_Z_APPROVE))
  {
    bool_t bHasRef =
        ((NULL != pcRevRef) && (dao_utf8_char_count(pcRevRef) >= 2u)) ? DM_TRUE : DM_FALSE;
    bool_t bHasNote =
        ((NULL != pcNote) && (dao_utf8_char_count(pcNote) >= 4u)) ? DM_TRUE : DM_FALSE;
    if (DM_TRUE == dao__draft_needs_strict_review_ref(pstD))
    {
      if (DM_FALSE == bHasRef)
      {
        (void)dao_err_set(pstErr, DAO_ERR_GATE,
                          "REVIEW_REF_REQUIRED: approving substantive/ti/config/batch draft %s "
                          "requires review_ref (QC report or review id)",
                          pcId);
        dao_err_set_hint(pstErr, "pass review_ref='<QC-review-id or audit note>'");
        return DAO_ERR_GATE;
      }
    }
    else if ((DM_FALSE == bHasRef) && (DM_FALSE == bHasNote))
    {
      (void)dao_err_set(pstErr, DAO_ERR_GATE,
                        "REVIEW_REF_REQUIRED: approving draft %s requires review_ref or note (>= 4 "
                        "chars)",
                        pcId);
      dao_err_set_hint(pstErr, "pass review_ref='...' or note='...'");
      return DAO_ERR_GATE;
    }
  }
  if (DAO_DST_AWAIT_LEVEL == stSt.eKind)
  {
    dao_prob_level_et eLv = (NULL != pcLevel) ? dao_prob_level_parse(pcLevel) : DAO_PROB_NONE;
    dao_prob_level_et eGapLv = dao__gap_required_level(pstC->pstState, pstD->pcGap);
    bool_t bNeedUser =
        (eLv >= dao_prob_level_parse(pstC->pstCfg->stEvolve.pcUserFromLevel)) ? DM_TRUE : DM_FALSE;
    if (DAO_PROB_NONE == eLv)
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "道/法 draft requires level (小/中/严重)");
    }
    if ((DAO_PROB_NONE != eGapLv) && (eLv < eGapLv))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE, "gap draft level (%s) < gap (%s)",
                         dao_prob_level_zh(eLv), dao_prob_level_zh(eGapLv));
    }
    eRc = dao__emit_approved(pstC, pstArgs, DAO_Z_SETLV, dao_prob_level_zh(eLv), pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    if ((0 == strcmp(pcDec, DAO_Z_SETLV)) ||
        ((DM_TRUE == bNeedUser) && (DAO_ROLE_USER != pstC->pstActor->eRole)))
    {
      pstOut = dao_json_new_obj();
      dao_jset_str(pstOut, "draft", pcId);
      dao_jset_str(pstOut, "level", dao_prob_level_zh(eLv));
      dao_jset_str(pstOut, "status",
                   (DM_TRUE == bNeedUser) ? "\xe7\xad\x89\xe7\x94\xa8\xe6\x88\xb7\xe6\x89\xb9"
                                          : "\xe7\xad\x89\xe6\x80\xbb\xe7\x9b\x91\xe6\x89\xb9");
      *ppstOut = pstOut;
      return DAO_ERR_OK;
    }
  }
  else if (0 == strcmp(pcDec, DAO_Z_SETLV))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "draft %s does not await level (cannot use decision=定等级)", pcId);
  }
  else if ((DAO_DST_AWAIT_USER == stSt.eKind) && (DAO_ROLE_USER != pstC->pstActor->eRole))
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE, "draft %s requires user approval (on_behalf is frozen)",
                      pcId);
    dao_err_set_hint(pstErr, "director must relay user's decision with as_user=true and quote");
    return DAO_ERR_GATE;
  }
  eRc = dao__emit_approved(pstC, pstArgs, pcDec, pcLevel, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "draft", pcId);
  dao_jset_str(pstOut, "decision", pcDec);
  dao_jset_opt_str(pstOut, "review_ref", pcRevRef);
  dao_jset_bool(pstOut, "on_behalf", DM_FALSE);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static bool_t dao__git_ref_safe(dm_in const char *pcRef)
{
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if (NULL == pcRef)
  {
    return DM_FALSE;
  }
  uLen = strlen(pcRef);
  if ((0u == uLen) || (uLen > 128u) || ('-' == pcRef[0]) || (NULL != strstr(pcRef, "..")))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char u8C = (unsigned char)pcRef[uIdx];
    bool_t bOk = ((u8C >= 'a') && (u8C <= 'z')) || ((u8C >= 'A') && (u8C <= 'Z')) ||
                 ((u8C >= '0') && (u8C <= '9')) || ('.' == u8C) || ('_' == u8C) || ('/' == u8C) ||
                 ('~' == u8C) || ('^' == u8C) || ('@' == u8C) || (':' == u8C) || ('-' == u8C);
    if (DM_FALSE == bOk)
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dao__batch_draft_allowed_when_locked(dm_in const dao_call_ctx_st *pstC,
                                                   dm_in bool_t bTouchesTi,
                                                   dm_in const char *pcDom,
                                                   dm_in const dao_sv_st *pstFiles,
                                                   dm_in const dao_sv_st *pstCards)
{
  dao_sb_st stPrefix;
  size_t uI = 0u;
  bool_t bOk = DM_TRUE;

  if ((NULL == pstC) || (NULL == pstC->pcFlow) || ('\0' == pstC->pcFlow[0]) ||
      (0 == strcmp(pstC->pcFlow, "ti")))
  {
    return DM_FALSE;
  }
  if ((DM_TRUE == bTouchesTi) || ((NULL != pcDom) && (0 == strcmp(pcDom, "\xe4\xbd\x93"))))
  {
    return DM_FALSE;
  }
  if ((NULL == pstFiles) || (NULL == pstCards) ||
      ((0u == pstFiles->uLen) && (0u == pstCards->uLen)))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stPrefix);
  (void)dao_sb_appendf(&stPrefix, "yong/%s/", pstC->pcFlow);
  for (uI = 0u; uI < pstFiles->uLen; uI++)
  {
    const char *pcRel = pstFiles->ppcItems[uI];
    if ((NULL == pcRel) || (0 != strncmp(pcRel, stPrefix.pcData, stPrefix.uLen)) ||
        (NULL == strstr(pcRel, "/private/")) || (NULL != strstr(pcRel, "..")) ||
        (NULL != strchr(pcRel, '\\')))
    {
      bOk = DM_FALSE;
      break;
    }
  }
  dao_sb_free(&stPrefix);
  if (DM_FALSE == bOk)
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstCards->uLen; uI++)
  {
    const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, pstCards->ppcItems[uI]);
    if ((NULL == pstCard) || (DAO_DOMAIN_YONG != pstCard->u8Domain) ||
        (2u != pstCard->u8Visibility))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

dao_err_code_et dao_eng_batch_draft(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                    dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcFromGit = dao_arg_opt_str(pstArgs, "from_git");
  const char *pcFromTask = dao_arg_opt_str(pstArgs, "from_task");
  const char *pcWhat = dao_arg_opt_str(pstArgs, "what");
  const char *pcChange = dao_arg_opt_str(pstArgs, "change");
  const char *pcLevel = dao_arg_opt_str(pstArgs, "level");
  const char *pcDom = dao_arg_opt_str(pstArgs, "domain");
  dao_sv_st stFiles;
  dao_sv_st stCards;
  dao_check_report_st stChk;
  dao_sb_st stId;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstFields = NULL;
  dao_json_st *pstOut = NULL;
  bool_t bTouchesTi = DM_FALSE;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pcFromTask) || ('\0' == pcFromTask[0]))
  {
    pcFromTask = dao_arg_opt_str(pstArgs, "task");
  }
  if ((NULL == pcWhat) || (dao_utf8_trimmed_char_count(pcWhat) < 2u))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "batch_draft requires what (>= 2 chars)");
  }
  dao_sv_init(&stFiles);
  dao_sv_init(&stCards);
  dao_arg_list(pstArgs, "files", &stFiles);
  dao_arg_list(pstArgs, "cards", &stCards);

  if ((NULL != pcFromGit) && ('\0' != pcFromGit[0]))
  {
    dao_sb_st stRange;
    const char *apcArgv[8];
    dao_spawn_cfg_st stCfg;
    dao_spawn_res_st stRes;
    if (DM_FALSE == dao__git_ref_safe(pcFromGit))
    {
      dao_sv_free(&stCards);
      dao_sv_free(&stFiles);
      return dao_err_set(pstErr, DAO_ERR_ARGS,
                         "invalid from_git ref: must be 1..128 chars in [A-Za-z0-9._/~^@:-], "
                         "without leading '-' or '..'");
    }
    dao_sb_init(&stRange);
    (void)dao_sb_appendf(&stRange, "%s..HEAD", pcFromGit);
    apcArgv[0] = "git";
    apcArgv[1] = "diff";
    apcArgv[2] = "--name-only";
    apcArgv[3] = "--diff-filter=ACMR";
    apcArgv[4] = "--no-ext-diff";
    apcArgv[5] = stRange.pcData;
    apcArgv[6] = "--";
    apcArgv[7] = NULL;
    memset(&stCfg, 0, sizeof(stCfg));
    stCfg.pcFile = "git";
    stCfg.ppcArgv = apcArgv;
    stCfg.pcCwd = pstC->pcRoot;
    stCfg.u32TimeoutMs = 5000u;
    stCfg.uMaxOutBytes = 65536u;
    memset(&stRes, 0, sizeof(stRes));
    if ((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode) &&
        (NULL != stRes.stStdout.pcData))
    {
      const char *pcCur = stRes.stStdout.pcData;
      while ('\0' != *pcCur)
      {
        const char *pcNl = strchr(pcCur, '\n');
        size_t uLl = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : strlen(pcCur);
        while ((uLl > 0u) && (('\r' == pcCur[uLl - 1u]) || (' ' == pcCur[uLl - 1u])))
        {
          uLl--;
        }
        if ((uLl > 3u) && (0 == dao_strncasecmp(pcCur + uLl - 3u, ".md", 3u)))
        {
          char *pcRel = dao_strndup(pcCur, uLl);
          if (NULL != pcRel)
          {
            if (DM_FALSE == dao_sv_contains(&stFiles, pcRel))
            {
              (void)dao_sv_push(&stFiles, pcRel);
            }
            dao_mem_free(pcRel);
          }
        }
        if (NULL == pcNl)
        {
          break;
        }
        pcCur = pcNl + 1u;
      }
      dao_spawn_res_free(&stRes);
    }
    else
    {
      dao_spawn_res_free(&stRes);
      dao_sb_free(&stRange);
      dao_sv_free(&stCards);
      dao_sv_free(&stFiles);
      return dao_err_set(pstErr, DAO_ERR_ARGS, "git diff failed for ref: %s", pcFromGit);
    }
    dao_sb_free(&stRange);
  }
  /* 关联卡库中的卡片 ID */
  if ((NULL != pcDom) && (0 == strcmp(pcDom, "\xe4\xbd\x93")))
  {
    bTouchesTi = DM_TRUE;
  }
  for (uIdx = 0u; uIdx < stFiles.uLen; uIdx++)
  {
    const char *pcRel = stFiles.ppcItems[uIdx];
    size_t uC = 0u;
    if (0 == strncmp(pcRel, "ti/", 3u))
    {
      bTouchesTi = DM_TRUE;
    }
    for (uC = 0u; uC < pstC->pstLib->uLen; uC++)
    {
      if ((NULL != pstC->pstLib->pstCards[uC].pcRelPath) &&
          (0 == strcmp(pstC->pstLib->pstCards[uC].pcRelPath, pcRel)) &&
          (DM_FALSE == dao_sv_contains(&stCards, pstC->pstLib->pstCards[uC].pcId)))
      {
        (void)dao_sv_push(&stCards, pstC->pstLib->pstCards[uC].pcId);
      }
    }
  }
  for (uIdx = 0u; (DM_FALSE == bTouchesTi) && (uIdx < stCards.uLen); uIdx++)
  {
    const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, stCards.ppcItems[uIdx]);
    if ((NULL != pstCard) && (DAO_DOMAIN_TI == pstCard->u8Domain))
    {
      bTouchesTi = DM_TRUE;
    }
  }
  {
    dao_lock_info_st stLock;
    bool_t bLocked = DM_FALSE;
    (void)dao_lock_check(pstC->pcRoot, pstC->pstCfg, &stLock);
    bLocked = stLock.bLocked;
    dao_lock_info_free(&stLock);
    if ((DM_TRUE == bLocked) &&
        (DM_FALSE ==
         dao__batch_draft_allowed_when_locked(pstC, bTouchesTi, pcDom, &stFiles, &stCards)))
    {
      dao_sv_free(&stCards);
      dao_sv_free(&stFiles);
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "FRAMEWORK_LOCKED: \xe5\x8a\xa0\xe9\x94\x81\xe6\x9c\x9f dao_batch_draft "
          "\xe4\xbb\x85\xe6\x94\xbe\xe8\xa1\x8c\xe5\xbd\x93\xe5\x89\x8d\xe4\xb8\x9a\xe5\x8a\xa1"
          "\xe6\xb5\x81\xe9\xa1\xb9\xe7\x9b\xae\xe7\xa7\x81\xe6\x9c\x89\xe5\x8c\x85"
          "\xef\xbc\x88yong/<flow>/.../private/ \xe4\xb8\x94\xe5\x85\xa8\xe9\x83\xa8\xe5\x8d\xa1"
          "\xe4\xb8\xba\xe7\x94\xa8\xe5\x9f\x9f private\xef\xbc\x89");
      dao_err_set_hint(
          pstErr,
          "\xe6\xa1\x86\xe6\x9e\xb6\xe4\xb8\x8e\xe5\x85\xac\xe6\x9c\x89\xe8\xa7\x84\xe5\x88\x99"
          "\xe7\xbc\xba\xe5\x8f\xa3\xe8\xaf\xb7\xe6\x94\xb9\xe8\xb5\xb0 dao report-gap"
          "\xef\xbc\x88\xe9\x99\x84 source_chat/evidence/boundary\xef\xbc\x89\xef\xbc\x9b"
          "\xe7\xa1\xae\xe9\x9c\x80\xe5\x8d\x87\xe7\xba\xa7\xe6\xa1\x86\xe6\x9e\xb6\xe8\xaf\xb7"
          "\xe5\x85\x88\xe7\x94\xb1\xe7\x94\xa8\xe6\x88\xb7\xe5\x9c\xa8\xe7\xbb\x88\xe7\xab\xaf"
          "\xe6\x89\xa7\xe8\xa1\x8c dao unlock");
      return DAO_ERR_GATE;
    }
  }
  if ((0u == stFiles.uLen) && (0u == stCards.uLen))
  {
    dao_sv_free(&stCards);
    dao_sv_free(&stFiles);
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "batch_draft found 0 markdown files/cards (pass from_git or files/cards)");
  }
  /* 锁 1：前置读卡硬断言（有活跃任务或显式 from_task 且命中卡库时必先 dao view） */
  eRc = dao__draft_check_prereq_view(pstC, pcFromTask, NULL, &stCards, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stCards);
    dao_sv_free(&stFiles);
    return eRc;
  }
  /* 预检全库无阻断错误 */
  (void)dao_check_library(pstC->pstLib, pstC->pstCfg, &stChk);
  if (stChk.uErrors > 0u)
  {
    size_t uErrs = stChk.uErrors;
    dao_check_report_free(&stChk);
    dao_sv_free(&stCards);
    dao_sv_free(&stFiles);
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "batch_draft blocked: library has %zu check error(s); fix before drafting",
                       uErrs);
  }
  dao_check_report_free(&stChk);

  dao_sb_init(&stId);
  eRc = dao_cctx_new_id(pstC, "B", &stId);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stId);
    dao_sv_free(&stCards);
    dao_sv_free(&stFiles);
    return eRc;
  }
  pstEv = dao_json_new_obj();
  pstFields = dao_json_new_obj();
  dao_jset_str(pstFields, "what", pcWhat);
  if (NULL != pcFromGit)
  {
    dao_jset_str(pstFields, "from_git", pcFromGit);
  }
  if (NULL != dao_arg_opt_str(pstArgs, "root_cause"))
  {
    dao_jset_str(pstFields, "root_cause", dao_arg_opt_str(pstArgs, "root_cause"));
  }
  if (NULL != dao_arg_opt_str(pstArgs, "episode"))
  {
    dao_jset_str(pstFields, "episode", dao_arg_opt_str(pstArgs, "episode"));
  }
  dao_jset_str(pstEv, "id", stId.pcData);
  dao_jset_str(pstEv, "kind", DAO_Z_EDIT);
  dao_jset_opt_str(pstEv, "card", (stCards.uLen > 0u) ? stCards.ppcItems[0] : NULL);
  dao_jset_sv(pstEv, "cards", &stCards);
  dao_jset_sv(pstEv, "files", &stFiles);
  dao_jset_str(pstEv, "layer", "\xe5\x8a\xbf");
  dao_jset_str(pstEv, "domain",
               (NULL != pcDom) ? pcDom : ((DM_TRUE == bTouchesTi) ? "\xe4\xbd\x93" : "\xe7\x94\xa8"));
  dao_jset_str(pstEv, "change", (NULL != pcChange) ? pcChange : DAO_Z_SUBST);
  dao_jset_opt_str(pstEv, "level", pcLevel);
  dao_jset_opt_str(pstEv, "from_task", pcFromTask);
  (void)dao_json_obj_set(pstEv, "fields", pstFields);

  eRc = dao_cctx_emit(pstC, "batch_drafted", NULL, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    dao_sb_free(&stId);
    dao_sv_free(&stCards);
    dao_sv_free(&stFiles);
    return eRc;
  }
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "draft", stId.pcData);
  dao_jset_bool(pstOut, "batch", DM_TRUE);
  dao_jset_sv(pstOut, "files", &stFiles);
  dao_jset_sv(pstOut, "cards", &stCards);
  dao_jset_str(pstOut, "domain",
               (NULL != pcDom) ? pcDom : ((DM_TRUE == bTouchesTi) ? "\xe4\xbd\x93" : "\xe7\x94\xa8"));
  dao_jset_str(pstOut, "status",
               (DM_TRUE == bTouchesTi) ? "\xe7\xad\x89\xe7\x94\xa8\xe6\x88\xb7\xe6\x89\xb9"
                                       : "\xe7\xad\x89\xe6\x80\xbb\xe7\x9b\x91\xe6\x89\xb9");
  dao_sb_free(&stId);
  dao_sv_free(&stCards);
  dao_sv_free(&stFiles);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

typedef struct dao__resolve_gap_req
{
  const char *pcGapId;
  const char *pcResolution;
  const char *pcReason;
  const char *pcCommit;
  const char *pcIssue;
  const char *pcU4b;
  const char *pcU4bNote;
} dao__resolve_gap_req_st;

static bool_t dao__resolve_gap_valid_u4b(dm_in const char *pcU4b)
{
  if (NULL == pcU4b)
  {
    return DM_FALSE;
  }
  if ((0 == strcmp(pcU4b, "PASS")) || (0 == strcmp(pcU4b, "SKIP_CLOSED")) ||
      (0 == strcmp(pcU4b, "SKIP_USER")))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dao__resolve_gap_valid_res(dm_in const char *pcRes)
{
  if (NULL == pcRes)
  {
    return DM_FALSE;
  }
  if ((0 == strcmp(pcRes, "\xe5\xb7\xb2\xe8\x90\xbd\xe5\x9c\xb0")) ||
      (0 == strcmp(pcRes, "\xe5\xb7\xb2\xe5\x90\x88\xe5\xb9\xb6")) ||
      (0 == strcmp(pcRes, "\xe4\xb8\x8d\xe9\x87\x87\xe7\xba\xb3")) ||
      (0 == strcmp(pcRes, "\xe9\x87\x8d\xe5\xa4\x8d")))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static dao_err_code_et dao__resolve_gap_emit_on_ctx(dm_io dao_call_ctx_st *pstTargetC,
                                                    dm_in const dao_gap_st *pstGap,
                                                    dm_in const char *pcFlowLabel,
                                                    dm_in const dao__resolve_gap_req_st *pstReq,
                                                    dm_out dao_json_st **ppstOut,
                                                    dm_out dao_error_st *pstErr)
{
  dao_sb_st stLbl;
  dao_sb_st stHow;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL != pstGap->pcResolved)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "gap %s already resolved (%s); refusing to overwrite", pstReq->pcGapId,
                       pstGap->pcResolved);
  }
  if ((NULL != pstGap->pcSourceChat) && ('\0' != pstGap->pcSourceChat[0]) &&
      (0 == strcmp(pstReq->pcResolution, "\xe5\xb7\xb2\xe8\x90\xbd\xe5\x9c\xb0")))
  {
    if ((DM_FALSE == dao__resolve_gap_valid_u4b(pstReq->pcU4b)) || (NULL == pstReq->pcU4bNote) ||
        (dao_utf8_trimmed_char_count(pstReq->pcU4bNote) < 2u))
    {
      return dao_err_set(
          pstErr, DAO_ERR_GATE,
          "gap %s (source_chat=%s) requires U4b review evidence to close as "
          "\xe5\xb7\xb2\xe8\x90\xbd\xe5\x9c\xb0: pass --u4b PASS|SKIP_CLOSED|SKIP_USER "
          "--u4b-note \"<\xe8\xaf\xb4\xe6\x98\x8e>\" (>= 2 UTF-8 chars)",
          pstReq->pcGapId, pstGap->pcSourceChat);
    }
  }
  dao_sb_init(&stLbl);
  dao_sb_init(&stHow);
  (void)dao_actor_label(pstTargetC->pstActor, &stLbl);
  (void)dao_sb_appendf(&stHow, "%s: [%s] %s", (NULL != stLbl.pcData) ? stLbl.pcData : "",
                       pstReq->pcResolution, pstReq->pcReason);
  if ((NULL != pstReq->pcCommit) && (NULL != pstReq->pcIssue))
  {
    (void)dao_sb_appendf(&stHow, " (commit=%s, issue=%s)", pstReq->pcCommit, pstReq->pcIssue);
  }
  else if (NULL != pstReq->pcCommit)
  {
    (void)dao_sb_appendf(&stHow, " (commit=%s)", pstReq->pcCommit);
  }
  else if (NULL != pstReq->pcIssue)
  {
    (void)dao_sb_appendf(&stHow, " (issue=%s)", pstReq->pcIssue);
  }
  if ((NULL != pstReq->pcU4b) && (NULL != pstReq->pcU4bNote))
  {
    (void)dao_sb_appendf(&stHow, " [u4b=%s: %s]", pstReq->pcU4b, pstReq->pcU4bNote);
  }
  else if (NULL != pstReq->pcU4b)
  {
    (void)dao_sb_appendf(&stHow, " [u4b=%s]", pstReq->pcU4b);
  }

  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "gap", pstReq->pcGapId);
  dao_jset_str(pstEv, "how", (NULL != stHow.pcData) ? stHow.pcData : "");
  dao_jset_str(pstEv, "resolution", pstReq->pcResolution);
  dao_jset_str(pstEv, "reason", pstReq->pcReason);
  if (NULL != pstReq->pcCommit)
  {
    dao_jset_str(pstEv, "commit", pstReq->pcCommit);
  }
  if (NULL != pstReq->pcIssue)
  {
    dao_jset_str(pstEv, "issue", pstReq->pcIssue);
  }
  if (NULL != pstReq->pcU4b)
  {
    dao_jset_str(pstEv, "u4b", pstReq->pcU4b);
  }
  if (NULL != pstReq->pcU4bNote)
  {
    dao_jset_str(pstEv, "u4b_note", pstReq->pcU4bNote);
  }

  eRc = dao_cctx_emit(pstTargetC, "gap_resolved", pstGap->pcTask, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK == eRc)
  {
    pstOut = dao_json_new_obj();
    dao_jset_str(pstOut, "gap", pstReq->pcGapId);
    dao_jset_str(pstOut, "flow", pcFlowLabel);
    dao_jset_bool(pstOut, "closed", DM_TRUE);
    dao_jset_str(pstOut, "resolution", pstReq->pcResolution);
    dao_jset_str(pstOut, "reason", pstReq->pcReason);
    dao_jset_str(pstOut, "how", (NULL != stHow.pcData) ? stHow.pcData : "");
    if (NULL != pstReq->pcCommit)
    {
      dao_jset_str(pstOut, "commit", pstReq->pcCommit);
    }
    if (NULL != pstReq->pcIssue)
    {
      dao_jset_str(pstOut, "issue", pstReq->pcIssue);
    }
    if (NULL != pstReq->pcU4b)
    {
      dao_jset_str(pstOut, "u4b", pstReq->pcU4b);
    }
    if (NULL != pstReq->pcU4bNote)
    {
      dao_jset_str(pstOut, "u4b_note", pstReq->pcU4bNote);
    }
    *ppstOut = pstOut;
  }
  dao_sb_free(&stHow);
  dao_sb_free(&stLbl);
  return eRc;
}

static dao_err_code_et dao__resolve_gap_try_flow(dm_io dao_call_ctx_st *pstParentC,
                                                 dm_in const char *pcFlow,
                                                 dm_in const dao__resolve_gap_req_st *pstReq,
                                                 dm_out bool_t *pbFound,
                                                 dm_out dao_json_st **ppstOut,
                                                 dm_out dao_error_st *pstErr)
{
  dao_config_st stCfg;
  dao_record_store_st stStore;
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_state_st stState;
  dao_sb_st stRecDir;
  dao_error_st stIgn;
  dao_lock_t *pstLock = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;
  bool_t bCfgOk = DM_FALSE;
  bool_t bStoreOk = DM_FALSE;
  bool_t bEvsOk = DM_FALSE;
  bool_t bStateOk = DM_FALSE;
  bool_t bProbeHit = DM_FALSE;
  const char *pcDevice = NULL;
  const char *pcFlowLbl = ((NULL != pcFlow) && ('\0' != pcFlow[0])) ? pcFlow : "default";

  *pbFound = DM_FALSE;
  *ppstOut = NULL;
  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stStore, 0, sizeof(stStore));
  memset(&stEvs, 0, sizeof(stEvs));
  memset(&stRep, 0, sizeof(stRep));
  memset(&stState, 0, sizeof(stState));
  dao_sb_init(&stRecDir);
  dao_err_clear(&stIgn);

  eRc = dao_config_load(pstParentC->pcRoot, pcFlow, &stCfg, &stIgn);
  if (DAO_ERR_OK == eRc)
  {
    bCfgOk = DM_TRUE;
    dao_resolve_records_dir(pstParentC->pcRoot, &stCfg, pcFlow, &stRecDir);
    pcDevice = ((NULL != pstParentC->pstStore) && (NULL != pstParentC->pstStore->pcDevice))
                   ? pstParentC->pstStore->pcDevice
                   : "local";
    eRc = dao_records_store_init(stRecDir.pcData, pcDevice, &stStore);
  }
  if (DAO_ERR_OK == eRc)
  {
    bStoreOk = DM_TRUE;
    eRc = dao_records_load(&stStore, &stEvs, &stRep, &stIgn);
    bEvsOk = DM_TRUE;
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_state_fold(&stEvs, &stState);
    if (DAO_ERR_OK == eRc)
    {
      bStateOk = DM_TRUE;
      if (NULL != dao_state_find_gap(&stState, pstReq->pcGapId))
      {
        bProbeHit = DM_TRUE;
      }
    }
  }
  if (DM_TRUE == bStateOk)
  {
    dao_state_free(&stState);
    bStateOk = DM_FALSE;
  }
  if (DM_TRUE == bEvsOk)
  {
    dao_event_list_free(&stEvs);
    dao_load_report_free(&stRep);
    bEvsOk = DM_FALSE;
  }
  if (DM_FALSE == bProbeHit)
  {
    if (DM_TRUE == bStoreOk)
    {
      dao_records_store_free(&stStore);
    }
    if (DM_TRUE == bCfgOk)
    {
      dao_config_free(&stCfg);
    }
    dao_sb_free(&stRecDir);
    return DAO_ERR_OK;
  }

  *pbFound = DM_TRUE;
  eRc = dao_records_lock_acquire(pstParentC->pcRoot, pcFlow, stCfg.u32LockStaleSecs, &pstLock,
                                 pstErr);
  if (DAO_ERR_OK == eRc)
  {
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
    else if ('\0' == pstErr->acMessage[0])
    {
      (void)dao_err_set(pstErr, eRc, "failed to fold records for flow %s", pcFlowLbl);
    }
  }
  if (DAO_ERR_OK == eRc)
  {
    const dao_gap_st *pstG = dao_state_find_gap(&stState, pstReq->pcGapId);
    if (NULL == pstG)
    {
      eRc = dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "gap not found in flow %s: %s", pcFlowLbl,
                        pstReq->pcGapId);
    }
    else
    {
      dao_call_ctx_st stTargetC;
      memset(&stTargetC, 0, sizeof(stTargetC));
      dao_sv_init(&stTargetC.stIssuedIds);
      dao_kv_init(&stTargetC.stFingerprints);
      stTargetC.pcRoot = pstParentC->pcRoot;
      stTargetC.pcFlow = pcFlow;
      stTargetC.pstCfg = &stCfg;
      stTargetC.pstLib = pstParentC->pstLib;
      stTargetC.pstStore = &stStore;
      stTargetC.pstState = &stState;
      stTargetC.pstActor = pstParentC->pstActor;
      stTargetC.bReadOnly = DM_FALSE;
      eRc = dao__resolve_gap_emit_on_ctx(&stTargetC, pstG, pcFlowLbl, pstReq, ppstOut, pstErr);
      dao_sv_free(&stTargetC.stIssuedIds);
      dao_kv_free(&stTargetC.stFingerprints);
    }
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
  dao_records_lock_release(pstLock);
  if (DM_TRUE == bStoreOk)
  {
    dao_records_store_free(&stStore);
  }
  if (DM_TRUE == bCfgOk)
  {
    dao_config_free(&stCfg);
  }
  dao_sb_free(&stRecDir);
  return eRc;
}

dao_err_code_et dao_eng_resolve_gap(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                    dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  dao__resolve_gap_req_st stReq;
  const char *pcArgFlow = NULL;
  dao_sv_st stFlows;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  memset(&stReq, 0, sizeof(stReq));
  eRc = dao_arg_req_str(pstArgs, "gap", "gap id", &stReq.pcGapId, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_arg_req_str(pstArgs, "resolution", "resolution", &stReq.pcResolution, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_FALSE == dao__resolve_gap_valid_res(stReq.pcResolution))
  {
    return dao_err_set(
        pstErr, DAO_ERR_ARGS,
        "invalid resolution '%s': expected \xe5\xb7\xb2\xe8\x90\xbd\xe5\x9c\xb0 | "
        "\xe5\xb7\xb2\xe5\x90\x88\xe5\xb9\xb6 | \xe4\xb8\x8d\xe9\x87\x87\xe7\xba\xb3 | "
        "\xe9\x87\x8d\xe5\xa4\x8d",
        stReq.pcResolution);
  }
  eRc = dao_arg_text(pstArgs, "reason", "reason", 2u, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  stReq.pcReason = dao_arg_opt_str(pstArgs, "reason");
  stReq.pcCommit = dao_arg_opt_str(pstArgs, "commit");
  stReq.pcIssue = dao_arg_opt_str(pstArgs, "issue");
  stReq.pcU4b = dao_arg_opt_str(pstArgs, "u4b");
  stReq.pcU4bNote = dao_arg_opt_str(pstArgs, "u4b_note");
  if ((NULL != stReq.pcU4b) && (DM_FALSE == dao__resolve_gap_valid_u4b(stReq.pcU4b)))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "invalid u4b '%s': expected PASS | SKIP_CLOSED | SKIP_USER", stReq.pcU4b);
  }
  pcArgFlow = dao_arg_opt_str(pstArgs, "flow");
  if (NULL == pcArgFlow)
  {
    pcArgFlow = dao_arg_opt_str(pstArgs, "target_flow");
  }

  if (NULL != pcArgFlow)
  {
    bool_t bFound = DM_FALSE;
    eRc = dao__resolve_gap_try_flow(pstC, pcArgFlow, &stReq, &bFound, ppstOut, pstErr);
    if (DM_TRUE == bFound)
    {
      return eRc;
    }
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "gap not found in flow %s: %s", pcArgFlow,
                       stReq.pcGapId);
  }

  {
    bool_t bFound = DM_FALSE;
    eRc = dao__resolve_gap_try_flow(pstC, pstC->pcFlow, &stReq, &bFound, ppstOut, pstErr);
    if (DM_TRUE == bFound)
    {
      return eRc;
    }
  }

  dao_sv_init(&stFlows);
  dao__queue_discover_flows(pstC->pcRoot, &stFlows);
  for (uIdx = 0u; uIdx < stFlows.uLen; uIdx++)
  {
    const char *pcCandFlow = stFlows.ppcItems[uIdx];
    bool_t bFound = DM_FALSE;
    if ((NULL != pstC->pcFlow) && (0 == strcmp(pstC->pcFlow, pcCandFlow)))
    {
      continue;
    }
    eRc = dao__resolve_gap_try_flow(pstC, pcCandFlow, &stReq, &bFound, ppstOut, pstErr);
    if (DM_TRUE == bFound)
    {
      dao_sv_free(&stFlows);
      return eRc;
    }
  }
  dao_sv_free(&stFlows);
  return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "gap not found across flows: %s", stReq.pcGapId);
}

dao_err_code_et dao_state_scan_local_open_gaps(dm_in const char *pcRoot,
                                               dm_out size_t *puTotal,
                                               dm_io dao_sv_st *pstSampleIds,
                                               dm_in size_t uMaxSamples)
{
  dao_sv_st stFlows;
  size_t uTotal = 0u;
  size_t uF = 0u;

  if (NULL != puTotal)
  {
    *puTotal = 0u;
  }
  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    return DAO_ERR_ARGS;
  }

  dao_sv_init(&stFlows);
  dao__queue_discover_flows(pcRoot, &stFlows);
  for (uF = 0u; uF < stFlows.uLen; uF++)
  {
    const char *pcFlow = stFlows.ppcItems[uF];
    dao_config_st stCfg;
    dao_record_store_st stStore;
    dao_event_list_st stEvs;
    dao_load_report_st stRep;
    dao_state_st stState;
    dao_sb_st stRecDir;
    dao_error_st stIgn;
    dao_err_code_et eRc = DAO_ERR_OK;
    bool_t bCfgOk = DM_FALSE;
    bool_t bStoreOk = DM_FALSE;
    bool_t bEvsOk = DM_FALSE;
    bool_t bStateOk = DM_FALSE;

    memset(&stCfg, 0, sizeof(stCfg));
    memset(&stStore, 0, sizeof(stStore));
    memset(&stEvs, 0, sizeof(stEvs));
    memset(&stRep, 0, sizeof(stRep));
    memset(&stState, 0, sizeof(stState));
    dao_sb_init(&stRecDir);
    dao_err_clear(&stIgn);

    eRc = dao_config_load(pcRoot, pcFlow, &stCfg, &stIgn);
    if (DAO_ERR_OK == eRc)
    {
      bCfgOk = DM_TRUE;
      dao_resolve_records_dir(pcRoot, &stCfg, pcFlow, &stRecDir);
      if (DM_TRUE == dao_plat_path_is_dir(stRecDir.pcData))
      {
        eRc = dao_records_store_init(stRecDir.pcData, "local", &stStore);
        if (DAO_ERR_OK == eRc)
        {
          bStoreOk = DM_TRUE;
          eRc = dao_records_load(&stStore, &stEvs, &stRep, &stIgn);
          bEvsOk = DM_TRUE;
        }
        if (DAO_ERR_OK == eRc)
        {
          eRc = dao_state_fold(&stEvs, &stState);
          if (DAO_ERR_OK == eRc)
          {
            size_t uG = 0u;
            bStateOk = DM_TRUE;
            for (uG = 0u; uG < stState.uGapsLen; uG++)
            {
              const dao_gap_st *pstG = &stState.pstGaps[uG];
              if (NULL == pstG->pcResolved)
              {
                uTotal++;
                if ((NULL != pstSampleIds) && (NULL != pstG->pcId) && ('\0' != pstG->pcId[0]) &&
                    ((0u == uMaxSamples) || (pstSampleIds->uLen < uMaxSamples)))
                {
                  (void)dao_sv_push(pstSampleIds, pstG->pcId);
                }
              }
            }
          }
        }
      }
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
    if (DM_TRUE == bCfgOk)
    {
      dao_config_free(&stCfg);
    }
    dao_sb_free(&stRecDir);
  }
  dao_sv_free(&stFlows);
  if (NULL != puTotal)
  {
    *puTotal = uTotal;
  }
  return DAO_ERR_OK;
}
