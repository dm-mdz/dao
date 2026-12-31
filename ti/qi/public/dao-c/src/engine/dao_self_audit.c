/**
 ******************************************************************************
 * @file    dao_self_audit.c
 * @author  dao
 * @version 0.2.1
 * @brief   DAO-191: 8-tripwire dual radar (R1..R6 + L7..L8), top-3 principal
 *          contradictions (thinking_router_ptr="shu-ti-thinking-router" +
 *          observable_outcome_target + sparrow_samples), advisory-first anti-overfit.
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DAO__SA_MAX_TW 8u
#define DAO__SA_MAX_SP 3u
#define DAO__SA_MAX_GATES 64u

typedef struct dao__sa_sparrow
{
  char acFlow[48];
  char acTask[64];
  char acEp[48];
  char acRole[32];
  char acName[64];
  char acDevice[48];
  char acCode[96];
  int64 i64Ts;
} dao__sa_sparrow_st;

typedef struct dao__sa_tw
{
  bool_t bFired;
  bool_t bIsLeft;
  bool_t bIsP0;
  uint32 u32Weight;
  double dBase;
  char acId[48];
  char acMetric[64];
  char acTarget[64];
  char acDetail[192];
  char acRouter[48];
  char acFlow[48];
  dao__sa_sparrow_st astSp[DAO__SA_MAX_SP];
  size_t uSp;
} dao__sa_tw_st;

typedef struct dao__sa_acc
{
  dao__sa_tw_st astTw[DAO__SA_MAX_TW];
  int64 i64Now;
  int64 i64WinStart;
  uint32 u32WinH;
  size_t uDeadClausesTotal;
  size_t uDeadClausesWinFlow;
  size_t uFalseUnusedTotal;
} dao__sa_acc_st;

typedef struct dao__sa_dead_cand
{
  char acCard[80];
  size_t uClause;
  size_t uNa;
  size_t uUses;
  char acTask[64];
  char acEp[48];
  char acPost[64];
  int64 i64Ts;
} dao__sa_dead_cand_st;

typedef struct dao__sa_r2_cand
{
  const dao_task_st *pTask;
  size_t uDepth;
  int64 i64Ts;
  size_t uIdx;
} dao__sa_r2_cand_st;

typedef struct dao__sa_gate_stat
{
  dao_sv_st stUsedTasks;
  dao_sv_st stExemptTasks;
  dao_sv_st stWaiveTasks;
  dao__sa_sparrow_st astSp[DAO__SA_MAX_SP];
  size_t uSp;
} dao__sa_gate_stat_st;

static void dao__sa_dev_from_id(dm_in const char *pcId, dm_out char *pcOut, dm_in size_t uCap)
{
  const char *pcD1 = NULL;
  const char *pcD2 = NULL;
  size_t uLen = 0u;

  if ((NULL == pcOut) || (0u == uCap))
  {
    return;
  }
  pcOut[0] = '\0';
  if ((NULL == pcId) || ('\0' == pcId[0]))
  {
    return;
  }
  pcD1 = strchr(pcId, '-');
  if (NULL == pcD1)
  {
    return;
  }
  pcD2 = strchr(pcD1 + 1, '-');
  if ((NULL == pcD2) || ('\0' == pcD2[1]))
  {
    return;
  }
  (void)snprintf(pcOut, uCap, "%s", pcD2 + 1);
  uLen = strlen(pcOut);
  if ((uLen > 2u) && ('-' == pcOut[uLen - 2u]) && (0 != isdigit((unsigned char)pcOut[uLen - 1u])))
  {
    pcOut[uLen - 2u] = '\0';
  }
}

static void dao__sa_extract_task_from_msg(dm_in const char *pcMsg, dm_out char *pcOut,
                                          dm_in size_t uCap)
{
  const char *pcCur = pcMsg;

  if ((NULL == pcOut) || (0u == uCap))
  {
    return;
  }
  pcOut[0] = '\0';
  if (NULL == pcCur)
  {
    return;
  }
  while ('\0' != *pcCur)
  {
    if (('T' == pcCur[0]) && (0 != isdigit((unsigned char)pcCur[1])) &&
        (0 != isdigit((unsigned char)pcCur[2])) && (0 != isdigit((unsigned char)pcCur[3])) &&
        (0 != isdigit((unsigned char)pcCur[4])) && ('-' == pcCur[5]))
    {
      size_t uN = 0u;
      while (('\0' != pcCur[uN]) && (uN + 1u < uCap) &&
             ((0 != isalnum((unsigned char)pcCur[uN])) || ('-' == pcCur[uN]) ||
              ('_' == pcCur[uN]) || ('.' == pcCur[uN])))
      {
        pcOut[uN] = pcCur[uN];
        uN++;
      }
      pcOut[uN] = '\0';
      return;
    }
    pcCur++;
  }
}

static void dao__sa_sp(dm_io dao__sa_tw_st *pT, dm_in const char *pF, dm_in const char *pTk,
                       dm_in const char *pEp, dm_in const char *pR, dm_in const char *pNm,
                       dm_in const char *pDev, dm_in const char *pCd, dm_in int64 iTs)
{
  dao__sa_sparrow_st *pS = NULL;
  char acDerivedDev[48];

  if ((NULL == pT) || (pT->uSp >= DAO__SA_MAX_SP))
  {
    return;
  }
  pS = &pT->astSp[pT->uSp++];
  memset(pS, 0, sizeof(*pS));
  (void)snprintf(pS->acFlow, sizeof(pS->acFlow), "%s", (NULL != pF) ? pF : "ti");
  (void)snprintf(pS->acTask, sizeof(pS->acTask), "%s", (NULL != pTk) ? pTk : "");
  (void)snprintf(pS->acEp, sizeof(pS->acEp), "%s", (NULL != pEp) ? pEp : "");
  (void)snprintf(pS->acRole, sizeof(pS->acRole), "%s", (NULL != pR) ? pR : "");
  (void)snprintf(pS->acName, sizeof(pS->acName), "%s", (NULL != pNm) ? pNm : "");
  if ((NULL != pDev) && ('\0' != pDev[0]))
  {
    (void)snprintf(pS->acDevice, sizeof(pS->acDevice), "%s", pDev);
  }
  else
  {
    dao__sa_dev_from_id(pTk, acDerivedDev, sizeof(acDerivedDev));
    (void)snprintf(pS->acDevice, sizeof(pS->acDevice), "%s", acDerivedDev);
  }
  (void)snprintf(pS->acCode, sizeof(pS->acCode), "%s", (NULL != pCd) ? pCd : "");
  pS->i64Ts = iTs;
}

static bool_t dao__sa_fire(dm_io dao__sa_tw_st *pT, dm_in bool_t bP0, dm_in double dB,
                           dm_in const char *pM, dm_in const char *pTg, dm_in const char *pF,
                           dm_in const char *pD)
{
  uint32 uW = (DM_TRUE == bP0) ? 100u : 50u;

  if ((DM_FALSE == pT->bFired) || (uW > pT->u32Weight) ||
      ((uW == pT->u32Weight) && (dB > pT->dBase)))
  {
    pT->bFired = DM_TRUE;
    pT->bIsP0 = bP0;
    pT->u32Weight = uW;
    pT->dBase = dB;
    pT->uSp = 0u;
    (void)snprintf(pT->acMetric, sizeof(pT->acMetric), "%s", pM);
    (void)snprintf(pT->acTarget, sizeof(pT->acTarget), "%s", pTg);
    (void)snprintf(pT->acFlow, sizeof(pT->acFlow), "%s", (NULL != pF) ? pF : "ti");
    (void)snprintf(pT->acDetail, sizeof(pT->acDetail), "%s", pD);
    return DM_TRUE;
  }
  return DM_FALSE;
}

static const char *dao__sa_ref_bucket_raw(dm_in const char *pM, dm_in const char *pC)
{
  const char *pcMsg = (NULL != pM) ? pM : "";
  const char *pcCode = (NULL != pC) ? pC : "";

  if ((NULL != strstr(pcMsg, "GATE_EVIDENCE_MISSING")) || (NULL != strstr(pcCode, "GATE_EVIDENCE")))
  {
    return "GATE_EVIDENCE_MISSING";
  }
  if ((NULL != strstr(pcMsg, "FINISH_TIER_MISMATCH")) || (NULL != strstr(pcCode, "TIER_MISMATCH")))
  {
    return "FINISH_TIER_MISMATCH";
  }
  if ((NULL != strstr(pcMsg, "checklist")) || (NULL != strstr(pcMsg, "CHECKLIST")))
  {
    return "CHECKLIST_MISSING";
  }
  if ((NULL != strstr(pcMsg, "output")) || (NULL != strstr(pcMsg, "OUTPUT_MISSING")))
  {
    return "OUTPUT_MISSING";
  }
  if ((NULL != strstr(pcMsg, "parent")) || (NULL != strstr(pcMsg, "SELECT_CHAIN")))
  {
    return "SELECT_CHAIN_PARENT";
  }
  if ((NULL != strstr(pcMsg, "A5")) || (NULL != strstr(pcMsg, "SELF_REVIEW")))
  {
    return "A5_SELF_REVIEW";
  }
  return "OTHER";
}

static const char *dao__sa_ref_bucket(dm_in const dao_refusal_st *pR)
{
  return dao__sa_ref_bucket_raw(pR->pcMessage, pR->pcCode);
}

static size_t dao__sa_rework_depth(dm_in const dao_state_st *pSt, dm_in const dao_task_st *pT)
{
  size_t uD = 1u;
  const dao_task_st *pC = pT;

  while ((NULL != pC) && (NULL != pC->pcReworkOf) && ('\0' != pC->pcReworkOf[0]) && (uD < 16u))
  {
    const dao_task_st *pP = dao_state_find_task(pSt, pC->pcReworkOf);
    uD++;
    if ((NULL == pP) || (pP == pC))
    {
      break;
    }
    pC = pP;
  }
  return uD;
}

static void dao__sa_fill_r1_sparrows_evs(dm_in const char *pF, dm_in const dao_event_list_st *pEvs,
                                         dm_in const char *pBucket, dm_io dao__sa_acc_st *pA)
{
  for (int iPass = 0; (iPass < 2) && (pA->astTw[0].uSp < DAO__SA_MAX_SP); iPass++)
  {
    for (size_t i = pEvs->uLen; (i > 0u) && (pA->astTw[0].uSp < DAO__SA_MAX_SP); i--)
    {
      const dao_event_st *pE = &pEvs->pstItems[i - 1u];
      const char *pMsg = NULL;
      const char *pCode = NULL;
      const char *pTk = NULL;
      char acTk[64];
      bool_t bHasTk = DM_FALSE;

      if ((NULL == pE->pcKind) || (0 != strcmp(pE->pcKind, "refused")))
      {
        continue;
      }
      if ((pE->i64Ts < pA->i64WinStart) || (pE->i64Ts > pA->i64Now))
      {
        continue;
      }
      pMsg = (NULL != pE->pstData) ? dao_st_jstr(pE->pstData, "message") : NULL;
      pCode = (NULL != pE->pstData) ? dao_st_jstr(pE->pstData, "code") : NULL;
      if (0 != strcmp(dao__sa_ref_bucket_raw(pMsg, pCode), pBucket))
      {
        continue;
      }
      acTk[0] = '\0';
      if ((NULL != pE->pcTask) && ('\0' != pE->pcTask[0]))
      {
        pTk = pE->pcTask;
      }
      else
      {
        dao__sa_extract_task_from_msg(pMsg, acTk, sizeof(acTk));
        pTk = acTk;
      }
      bHasTk = ((NULL != pTk) && ('\0' != pTk[0])) ? DM_TRUE : DM_FALSE;
      if (((0 == iPass) && (DM_FALSE == bHasTk)) || ((1 == iPass) && (DM_TRUE == bHasTk)))
      {
        continue;
      }
      dao__sa_sp(&pA->astTw[0], pF, pTk, "", dao_role_zh(pE->stActor.eRole), pE->stActor.pcName,
                 pE->pcDevice, pBucket, pE->i64Ts);
    }
  }
}

static void dao__sa_fill_r1_sparrows_st(dm_in const char *pF, dm_in const dao_state_st *pSt,
                                        dm_in const char *pBucket, dm_io dao__sa_acc_st *pA)
{
  for (int iPass = 0; (iPass < 2) && (pA->astTw[0].uSp < DAO__SA_MAX_SP); iPass++)
  {
    for (size_t i = pSt->uRefusalsLen; (i > 0u) && (pA->astTw[0].uSp < DAO__SA_MAX_SP); i--)
    {
      const dao_refusal_st *pR = &pSt->pstRefusals[i - 1u];
      char acTk[64];
      bool_t bHasTk = DM_FALSE;

      if ((pR->i64At < pA->i64WinStart) || (pR->i64At > pA->i64Now))
      {
        continue;
      }
      if (0 != strcmp(dao__sa_ref_bucket(pR), pBucket))
      {
        continue;
      }
      dao__sa_extract_task_from_msg(pR->pcMessage, acTk, sizeof(acTk));
      bHasTk = ('\0' != acTk[0]) ? DM_TRUE : DM_FALSE;
      if (((0 == iPass) && (DM_FALSE == bHasTk)) || ((1 == iPass) && (DM_TRUE == bHasTk)))
      {
        continue;
      }
      dao__sa_sp(&pA->astTw[0], pF, acTk, "", dao_role_zh(pR->stActor.eRole), pR->stActor.pcName,
                 NULL, pBucket, pR->i64At);
    }
  }
}

static void dao__sa_eval_r1(dm_in const char *pF, dm_in const dao_state_st *pSt,
                            dm_in const dao_event_list_st *pEvs, dm_io dao__sa_acc_st *pA)
{
  static const char *const s_apB[6] = {"GATE_EVIDENCE_MISSING", "FINISH_TIER_MISMATCH",
                                       "CHECKLIST_MISSING",     "OUTPUT_MISSING",
                                       "SELECT_CHAIN_PARENT",   "A5_SELF_REVIEW"};
  size_t aC[6] = {0u, 0u, 0u, 0u, 0u, 0u};
  size_t uMB = 0u;
  size_t uMI = 0u;
  char aD[192];

  for (size_t i = 0u; i < pSt->uRefusalsLen; i++)
  {
    const char *pB = NULL;
    if ((pSt->pstRefusals[i].i64At < pA->i64WinStart) ||
        (pSt->pstRefusals[i].i64At > pA->i64Now))
    {
      continue;
    }
    pB = dao__sa_ref_bucket(&pSt->pstRefusals[i]);
    for (size_t k = 0u; k < 6u; k++)
    {
      if (0 == strcmp(pB, s_apB[k]))
      {
        aC[k]++;
        break;
      }
    }
  }
  for (size_t k = 0u; k < 6u; k++)
  {
    if (aC[k] > uMB)
    {
      uMB = aC[k];
      uMI = k;
    }
  }
  if (uMB >= 10u)
  {
    (void)snprintf(
        aD, sizeof(aD),
        "UPSTREAM_CONVERGENCE_ALERT: %s=%zu (>=10; policy=NEVER_loosen_sound_gate)", s_apB[uMI],
        uMB);
    if (DM_TRUE == dao__sa_fire(&pA->astTw[0], DM_TRUE, (double)uMB, "R1.max_refusal_bucket",
                                "< 10", pF, aD))
    {
      if ((NULL != pEvs) && (pEvs->uLen > 0u))
      {
        dao__sa_fill_r1_sparrows_evs(pF, pEvs, s_apB[uMI], pA);
      }
      if (0u == pA->astTw[0].uSp)
      {
        dao__sa_fill_r1_sparrows_st(pF, pSt, s_apB[uMI], pA);
      }
    }
  }
}

static size_t dao__sa_cluster_win_count(dm_in const dao_problem_cluster_st *pCl,
                                        dm_in int64 i64WinStart, dm_in int64 i64Now)
{
  dao_sv_st stSeen;
  size_t uCnt = 0u;

  dao_sv_init(&stSeen);
  for (size_t o = 0u; o < pCl->uOccLen; o++)
  {
    const dao_problem_occ_st *pO = &pCl->pstOccs[o];
    char acKey[96];
    const char *pcHash = NULL;

    if ((pO->i64At < i64WinStart) || (pO->i64At > i64Now))
    {
      continue;
    }
    if ((NULL != pO->pcSource) && ('\0' != pO->pcSource[0]))
    {
      pcHash = strchr(pO->pcSource, '#');
      if (NULL != pcHash)
      {
        size_t uBase = (size_t)(pcHash - pO->pcSource);
        if (uBase >= sizeof(acKey))
        {
          uBase = sizeof(acKey) - 1u;
        }
        memcpy(acKey, pO->pcSource, uBase);
        acKey[uBase] = '\0';
      }
      else
      {
        (void)snprintf(acKey, sizeof(acKey), "%s", pO->pcSource);
      }
    }
    else if ((NULL != pO->pcTask) && ('\0' != pO->pcTask[0]))
    {
      (void)snprintf(acKey, sizeof(acKey), "task:%s", pO->pcTask);
    }
    else
    {
      (void)snprintf(acKey, sizeof(acKey), "occ:%zu", o);
    }
    if (DM_FALSE == dao_sv_contains(&stSeen, acKey))
    {
      (void)dao_sv_push(&stSeen, acKey);
      uCnt++;
    }
  }
  dao_sv_free(&stSeen);
  return uCnt;
}

static void dao__sa_r2_keep_top(dm_io dao__sa_r2_cand_st astTop[DAO__SA_MAX_SP],
                                dm_io size_t *puTop, dm_in const dao_task_st *pT,
                                dm_in size_t uDp, dm_in size_t uIdx)
{
  dao__sa_r2_cand_st stC;
  size_t uPos = *puTop;

  stC.pTask = pT;
  stC.uDepth = uDp;
  stC.i64Ts = pT->stFinish.i64At;
  stC.uIdx = uIdx;
  while (uPos > 0u)
  {
    const dao__sa_r2_cand_st *pPrev = &astTop[uPos - 1u];
    bool_t bBetter = (stC.uDepth > pPrev->uDepth) ||
                     ((stC.uDepth == pPrev->uDepth) && (stC.i64Ts > pPrev->i64Ts)) ||
                     ((stC.uDepth == pPrev->uDepth) && (stC.i64Ts == pPrev->i64Ts) &&
                      (stC.uIdx > pPrev->uIdx));
    if (DM_FALSE == bBetter)
    {
      break;
    }
    if (uPos < DAO__SA_MAX_SP)
    {
      astTop[uPos] = *pPrev;
    }
    uPos--;
  }
  if (uPos < DAO__SA_MAX_SP)
  {
    astTop[uPos] = stC;
    if (*puTop < DAO__SA_MAX_SP)
    {
      (*puTop)++;
    }
  }
}

static void dao__sa_eval_r2(dm_in const char *pF, dm_in const dao_state_st *pSt,
                            dm_io dao__sa_acc_st *pA)
{
  dao__sa_r2_cand_st astTop[DAO__SA_MAX_SP];
  size_t uTop = 0u;
  size_t uFn = 0u;
  size_t uRw = 0u;
  size_t uMD = 1u;
  char aD[192];

  memset(astTop, 0, sizeof(astTop));
  for (size_t i = 0u; i < pSt->uTasksLen; i++)
  {
    const dao_task_st *pT = &pSt->pstTasks[i];
    if ((DM_FALSE == pT->bHasFinish) || (pT->stFinish.i64At < pA->i64WinStart) ||
        (pT->stFinish.i64At > pA->i64Now))
    {
      continue;
    }
    uFn++;
    if ((NULL != pT->pcReworkOf) && ('\0' != pT->pcReworkOf[0]))
    {
      size_t uDp = dao__sa_rework_depth(pSt, pT);
      uRw++;
      if (uDp > uMD)
      {
        uMD = uDp;
      }
      dao__sa_r2_keep_top(astTop, &uTop, pT, uDp, i);
    }
  }
  if ((uMD >= 3u) || ((uFn >= 5u) && ((uRw * 100u) > (uFn * 30u))))
  {
    double dR = (uFn > 0u) ? ((double)uRw / (double)uFn) : 0.0;
    (void)snprintf(aD, sizeof(aD), "rework=%zu/%zu (%.2f), max_depth=%zu", uRw, uFn, dR, uMD);
    if (DM_TRUE == dao__sa_fire(&pA->astTw[1], (uMD >= 3u) ? DM_TRUE : DM_FALSE,
                                (uMD >= 3u) ? (double)uMD : dR, "R2.rework_ratio_or_depth",
                                "<= 0.30 and depth < 3", pF, aD))
    {
      for (size_t k = 0u; (k < uTop) && (pA->astTw[1].uSp < DAO__SA_MAX_SP); k++)
      {
        const dao_task_st *pT = astTop[k].pTask;
        dao__sa_sp(&pA->astTw[1], pF, pT->pcId, pT->pcEpisode, "", pT->pcPost, NULL,
                   pT->pcReworkOf, pT->stFinish.i64At);
      }
    }
  }
}

static void dao__sa_eval_r3(dm_in const char *pF, dm_in const dao_state_st *pSt,
                            dm_in const dao_lib_st *pLib, dm_in const dao_config_st *pCfg,
                            dm_io dao__sa_acc_st *pA)
{
  size_t uRT = 0u;
  size_t uRJ = 0u;
  size_t uMO = 0u;
  dao_problem_list_st stPr;
  char aD[192];

  for (size_t i = 0u; i < pSt->uReviewsLen; i++)
  {
    const dao_review_st *pRv = &pSt->pstReviews[i];
    if ((pRv->i64At < pA->i64WinStart) || (pRv->i64At > pA->i64Now))
    {
      continue;
    }
    uRT++;
    if (DM_FALSE == pRv->bPass)
    {
      uRJ++;
    }
  }
  memset(&stPr, 0, sizeof(stPr));
  dao_prob_compute(pLib, pSt, pCfg, &stPr);
  for (size_t p = 0u; p < stPr.uLen; p++)
  {
    size_t uWinOcc = dao__sa_cluster_win_count(&stPr.pstItems[p], pA->i64WinStart, pA->i64Now);
    if (uWinOcc > uMO)
    {
      uMO = uWinOcc;
    }
  }
  if ((uMO >= 2u) || ((uRT >= 4u) && ((uRJ * 100u) > (uRT * 25u))))
  {
    double dRj = (uRT > 0u) ? ((double)uRJ / (double)uRT) : 0.0;
    (void)snprintf(aD, sizeof(aD), "qa_reject=%zu/%zu (%.2f), max_repeat_root=%zu", uRJ, uRT, dRj,
                   uMO);
    if (DM_TRUE == dao__sa_fire(&pA->astTw[2], (uMO >= 2u) ? DM_TRUE : DM_FALSE,
                                (uMO >= 2u) ? (double)uMO : dRj, "R3.qa_reject_or_repeat_root",
                                "<= 0.25 and repeat_root < 2", pF, aD))
    {
      for (size_t i = pSt->uReviewsLen; (i > 0u) && (pA->astTw[2].uSp < DAO__SA_MAX_SP); i--)
      {
        const dao_review_st *pRv = &pSt->pstReviews[i - 1u];
        if ((pRv->i64At >= pA->i64WinStart) && (pRv->i64At <= pA->i64Now) &&
            (DM_FALSE == pRv->bPass))
        {
          dao__sa_sp(&pA->astTw[2], pF, pRv->pcTask, pRv->pcEpisode,
                     (DM_TRUE == pRv->bHasActor) ? dao_role_zh(pRv->stActor.eRole) : "",
                     pRv->stActor.pcName, NULL, pRv->pcId, pRv->i64At);
        }
      }
    }
  }
  dao_prob_list_free(&stPr);
}

static void dao__sa_eval_r4_r5(dm_in const char *pF, dm_in const dao_state_st *pSt,
                               dm_io dao__sa_acc_st *pA)
{
  size_t uTr = 0u;
  size_t uOw = 0u;
  size_t uRd = 0u;
  size_t uMs = 0u;
  size_t uNR = 0u;
  size_t uUn = 0u;
  uint64 uCS = 0u;
  char aD[192];

  for (size_t i = 0u; i < pSt->uTracesLen; i++)
  {
    const dao_trace_snapshot_st *pT = &pSt->pstTraces[i];
    if ((pT->i64At < pA->i64WinStart) || (pT->i64At > pA->i64Now))
    {
      continue;
    }
    uTr++;
    uCS += pT->u32CompactCount;
    if ((pT->u32CompactCount >= 1u) || (0 != strcmp(pT->acZone, "GREEN")))
    {
      uOw++;
    }
    if (0 == strcmp(pT->acZone, "RED"))
    {
      uRd++;
    }
    if ((DM_TRUE == pT->bMismatch) ||
        ((NULL != pT->pcClaimVsActual) && (0 == strcmp(pT->pcClaimVsActual, "MISMATCH"))))
    {
      uMs++;
    }
  }
  if ((uRd >= 1u) || ((uTr >= 4u) && ((uOw * 4u) > uTr)) ||
      ((uTr > 0u) && ((uCS * 10u) >= (uTr * 12u))))
  {
    double dAv = (uTr > 0u) ? ((double)uCS / (double)uTr) : 0.0;
    (void)snprintf(aD, sizeof(aD), "overweight=%zu/%zu, avg_compacts=%.2f, red=%zu", uOw, uTr, dAv,
                   uRd);
    if (DM_TRUE == dao__sa_fire(&pA->astTw[3], DM_FALSE, (uRd > 0u) ? (double)uRd : dAv,
                                "R4.context_overweight_or_compacts",
                                "overweight<=25%, avg_compacts<1.2, red=0", pF, aD))
    {
      for (size_t i = pSt->uTracesLen; (i > 0u) && (pA->astTw[3].uSp < DAO__SA_MAX_SP); i--)
      {
        const dao_trace_snapshot_st *pT = &pSt->pstTraces[i - 1u];
        if ((pT->i64At >= pA->i64WinStart) && (pT->i64At <= pA->i64Now) &&
            ((pT->u32CompactCount >= 1u) || (0 != strcmp(pT->acZone, "GREEN"))))
        {
          dao__sa_sp(&pA->astTw[3], pF, pT->pcTask, "", pT->pcRole, pT->pcModel, NULL, pT->acZone,
                     pT->i64At);
        }
      }
    }
  }
  for (size_t i = 0u; i < pSt->uTasksLen; i++)
  {
    const dao_task_st *pT = &pSt->pstTasks[i];
    if ((DM_TRUE == pT->bHasFinish) && (pT->stFinish.i64At >= pA->i64WinStart) &&
        (pT->stFinish.i64At <= pA->i64Now) &&
        !((NULL != pT->pcWorkClass) && (0 == strcmp(pT->pcWorkClass, "readonly"))))
    {
      const char *pTr = pT->stFinish.pcTier;
      uNR++;
      if ((NULL == pTr) || ('\0' == pTr[0]) || (0 == strcmp(pTr, "unspecified")))
      {
        uUn++;
      }
    }
  }
  if ((uMs > 0u) || ((uNR >= 5u) && ((uUn * 100u) > (uNR * 5u))))
  {
    double dBase = (uMs > 0u) ? (double)uMs : ((double)uUn / (double)uNR);
    (void)snprintf(aD, sizeof(aD), "claim_mismatch=%zu, unspecified_tier=%zu/%zu", uMs, uUn, uNR);
    if (DM_TRUE == dao__sa_fire(&pA->astTw[4], (uMs > 0u) ? DM_TRUE : DM_FALSE, dBase,
                                "R5.claim_mismatch_or_unspec_tier", "mismatch=0 and unspec<=5%",
                                pF, aD))
    {
      for (size_t i = pSt->uTracesLen; (i > 0u) && (pA->astTw[4].uSp < DAO__SA_MAX_SP); i--)
      {
        const dao_trace_snapshot_st *pT = &pSt->pstTraces[i - 1u];
        if ((pT->i64At >= pA->i64WinStart) && (pT->i64At <= pA->i64Now) &&
            ((DM_TRUE == pT->bMismatch) ||
             ((NULL != pT->pcClaimVsActual) && (0 == strcmp(pT->pcClaimVsActual, "MISMATCH")))))
        {
          dao__sa_sp(&pA->astTw[4], pF, pT->pcTask, "", pT->pcRole, pT->pcModel, NULL,
                     "CLAIM_MISMATCH", pT->i64At);
        }
      }
      for (size_t i = pSt->uTasksLen; (i > 0u) && (pA->astTw[4].uSp < DAO__SA_MAX_SP); i--)
      {
        const dao_task_st *pT = &pSt->pstTasks[i - 1u];
        const char *pTr = pT->stFinish.pcTier;
        if ((DM_TRUE == pT->bHasFinish) && (pT->stFinish.i64At >= pA->i64WinStart) &&
            (pT->stFinish.i64At <= pA->i64Now) &&
            !((NULL != pT->pcWorkClass) && (0 == strcmp(pT->pcWorkClass, "readonly"))) &&
            ((NULL == pTr) || ('\0' == pTr[0]) || (0 == strcmp(pTr, "unspecified"))))
        {
          dao__sa_sp(&pA->astTw[4], pF, pT->pcId, pT->pcEpisode, "", pT->pcPost, NULL,
                     "TIER_UNSPECIFIED", pT->stFinish.i64At);
        }
      }
    }
  }
}

static void dao__sa_eval_r6(dm_in const char *pF, dm_in const dao_state_st *pSt,
                            dm_in const dao_config_st *pCfg, dm_io dao__sa_acc_st *pA)
{
  size_t uOd = 0u;
  uint64 uOdH = (pCfg->stSession.u64OverdueHours > 0u) ? pCfg->stSession.u64OverdueHours : 24u;
  int64 iOdMs = (int64)uOdH * 3600000LL;
  char aD[192];

  for (size_t i = 0u; i < pSt->uTasksLen; i++)
  {
    const dao_task_st *pT = &pSt->pstTasks[i];
    if ((DM_FALSE == pT->bHasFinish) &&
        ((NULL == pT->pcAbandoned) || ('\0' == pT->pcAbandoned[0])) && (pT->i64Started > 0) &&
        ((pA->i64Now - pT->i64Started) > iOdMs))
    {
      uOd++;
    }
  }
  if (uOd >= 2u)
  {
    (void)snprintf(aD, sizeof(aD), "overdue_open_tasks=%zu (>%lluh)", uOd,
                   (unsigned long long)uOdH);
    if (DM_TRUE ==
        dao__sa_fire(&pA->astTw[5], DM_FALSE, (double)uOd, "R6.overdue_open_tasks", "< 2", pF, aD))
    {
      for (size_t i = pSt->uTasksLen; (i > 0u) && (pA->astTw[5].uSp < DAO__SA_MAX_SP); i--)
      {
        const dao_task_st *pT = &pSt->pstTasks[i - 1u];
        if ((DM_FALSE == pT->bHasFinish) &&
            ((NULL == pT->pcAbandoned) || ('\0' == pT->pcAbandoned[0])) && (pT->i64Started > 0) &&
            ((pA->i64Now - pT->i64Started) > iOdMs))
        {
          dao__sa_sp(&pA->astTw[5], pF, pT->pcId, pT->pcEpisode, "", pT->pcPost, NULL,
                     "OVERDUE_OPEN", pT->i64Started);
        }
      }
    }
  }
}

static bool_t dao__sa_task_has_card_marks(dm_in const dao_task_st *pTk, dm_in const char *pCardId)
{
  dao_sv_st stCh;
  bool_t bFound = DM_FALSE;

  dao_sv_init(&stCh);
  (void)dao_state_task_chosen_cards(pTk, &stCh);
  bFound = dao_sv_contains(&stCh, pCardId);
  dao_sv_free(&stCh);
  if (DM_TRUE == bFound)
  {
    return DM_TRUE;
  }
  for (size_t m = 0u; m < pTk->stBackfill.uNotAppLen; m++)
  {
    if (0 == strcmp(pTk->stBackfill.pstNotApp[m].pcCardId, pCardId))
    {
      return DM_TRUE;
    }
  }
  for (size_t m = 0u; m < pTk->stBackfill.uChecklistLen; m++)
  {
    if (0 == strcmp(pTk->stBackfill.pstChecklist[m].pcCardId, pCardId))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static size_t dao__sa_l7_card_dead(dm_in const dao_card_st *pC, dm_in const dao_state_st *pSt,
                                   dm_in size_t uNaWin, dm_in size_t uNaMin,
                                   dm_io dao__sa_dead_cand_st *pstCands, dm_io size_t *puCands)
{
  size_t auNa[32];
  size_t auTk[32];
  const dao_task_st *apLast[32];
  size_t uUses = 0u;
  size_t uDead = 0u;

  memset(auNa, 0, sizeof(auNa));
  memset(auTk, 0, sizeof(auTk));
  memset(apLast, 0, sizeof(apLast));
  for (size_t t = pSt->uTasksLen; (t > 0u) && (uUses < uNaWin); t--)
  {
    const dao_task_st *pTk = &pSt->pstTasks[t - 1u];
    if ((DM_FALSE == pTk->bHasBackfill) || (DM_FALSE == dao__sa_task_has_card_marks(pTk, pC->pcId)))
    {
      continue;
    }
    uUses++;
    for (size_t m = 0u; m < pTk->stBackfill.uNotAppLen; m++)
    {
      if (0 != strcmp(pTk->stBackfill.pstNotApp[m].pcCardId, pC->pcId))
      {
        continue;
      }
      for (size_t k = 0u; k < pTk->stBackfill.pstNotApp[m].uLen; k++)
      {
        size_t uNo = pTk->stBackfill.pstNotApp[m].puItems[k];
        if ((uNo >= 1u) && (uNo < 32u))
        {
          auNa[uNo]++;
          if (NULL == apLast[uNo])
          {
            apLast[uNo] = pTk;
          }
        }
      }
    }
    for (size_t m = 0u; m < pTk->stBackfill.uChecklistLen; m++)
    {
      if (0 != strcmp(pTk->stBackfill.pstChecklist[m].pcCardId, pC->pcId))
      {
        continue;
      }
      for (size_t k = 0u; k < pTk->stBackfill.pstChecklist[m].uLen; k++)
      {
        size_t uNo = pTk->stBackfill.pstChecklist[m].puItems[k];
        if ((uNo >= 1u) && (uNo < 32u))
        {
          auTk[uNo]++;
        }
      }
    }
  }
  if (uUses < uNaMin)
  {
    return 0u;
  }
  for (size_t uNo = 1u; uNo < 32u; uNo++)
  {
    if ((auNa[uNo] == uUses) && (0u == auTk[uNo]))
    {
      uDead++;
      if ((NULL != pstCands) && (NULL != puCands) && (*puCands < DAO__SA_MAX_SP))
      {
        dao__sa_dead_cand_st *pD = &pstCands[(*puCands)++];
        memset(pD, 0, sizeof(*pD));
        (void)snprintf(pD->acCard, sizeof(pD->acCard), "%s", pC->pcId);
        pD->uClause = uNo;
        pD->uNa = auNa[uNo];
        pD->uUses = uUses;
        if (NULL != apLast[uNo])
        {
          (void)snprintf(pD->acTask, sizeof(pD->acTask), "%s",
                         (NULL != apLast[uNo]->pcId) ? apLast[uNo]->pcId : "");
          (void)snprintf(pD->acEp, sizeof(pD->acEp), "%s",
                         (NULL != apLast[uNo]->pcEpisode) ? apLast[uNo]->pcEpisode : "");
          (void)snprintf(pD->acPost, sizeof(pD->acPost), "%s",
                         (NULL != apLast[uNo]->pcPost) ? apLast[uNo]->pcPost : "");
          pD->i64Ts = apLast[uNo]->stBackfill.i64At;
        }
      }
    }
  }
  return uDead;
}

static void dao__sa_eval_l7(dm_in const char *pF, dm_in const dao_lib_st *pLib,
                            dm_in const dao_state_st *pSt, dm_in const dao_config_st *pCfg,
                            dm_in const dao_scores_st *pSc, dm_io dao__sa_acc_st *pA)
{
  size_t uNaWin = ((NULL != pCfg) && (pCfg->stEvolve.uNaWindow > 0u)) ? pCfg->stEvolve.uNaWindow : 5u;
  size_t uNaMin = ((NULL != pCfg) && (pCfg->stEvolve.uNaMinUses > 0u)) ? pCfg->stEvolve.uNaMinUses : 2u;
  uint8 u8WantDom = ((NULL != pF) && (0 == strcmp(pF, "ti"))) ? DAO_DOMAIN_TI : DAO_DOMAIN_YONG;
  dao__sa_dead_cand_st astCands[DAO__SA_MAX_SP];
  size_t uCands = 0u;
  size_t uDd = 0u;
  size_t uFU = 0u;
  char aD[192];

  for (size_t i = 0u; i < pLib->uLen; i++)
  {
    const dao_card_st *pC = &pLib->pstCards[i];
    if ((DAO_LIFE_ACTIVE != pC->u32Lifecycle) || (pC->u8Domain != u8WantDom))
    {
      continue;
    }
    uDd += dao__sa_l7_card_dead(pC, pSt, uNaWin, uNaMin, astCands, &uCands);
  }
  for (size_t i = 0u; (NULL != pSc) && (i < pSc->uLen); i++)
  {
    if ((DM_TRUE == pSc->pstItems[i].bLongUnused) && (DM_TRUE == pSc->pstItems[i].bHasLastUsed) &&
        ((pA->i64Now - pSc->pstItems[i].i64LastUsed) < (7LL * 86400000LL)))
    {
      uFU++;
    }
  }
  pA->uDeadClausesTotal += uDd;
  pA->uFalseUnusedTotal += uFU;
  if ((uDd > 0u) || (uFU > 0u))
  {
    (void)snprintf(aD, sizeof(aD), "dead_100pct_na=%zu, uncalibrated_unused_lt7d=%zu", uDd, uFU);
    if (DM_TRUE == dao__sa_fire(&pA->astTw[6], DM_FALSE, (double)(uDd + uFU),
                                "L7.dead_na_or_false_unused",
                                "0 dead N/A and 0 false <7d unused", pF, aD))
    {
      pA->uDeadClausesWinFlow = uDd;
      for (size_t k = 0u; (k < uCands) && (pA->astTw[6].uSp < DAO__SA_MAX_SP); k++)
      {
        char acClause[112];
        char acCode[96];
        (void)snprintf(acClause, sizeof(acClause), "%.79s#%zu", astCands[k].acCard,
                       astCands[k].uClause);
        (void)snprintf(acCode, sizeof(acCode), "DEAD_100PCT_NA(%zu/%zu)", astCands[k].uNa,
                       astCands[k].uUses);
        dao__sa_sp(&pA->astTw[6], pF, astCands[k].acTask, astCands[k].acEp, "", acClause, NULL,
                   acCode, (astCands[k].i64Ts > 0) ? astCands[k].i64Ts : pA->i64Now);
      }
      for (size_t i = 0u; (NULL != pSc) && (i < pSc->uLen) && (pA->astTw[6].uSp < DAO__SA_MAX_SP);
           i++)
      {
        if ((DM_TRUE == pSc->pstItems[i].bLongUnused) &&
            (DM_TRUE == pSc->pstItems[i].bHasLastUsed) &&
            ((pA->i64Now - pSc->pstItems[i].i64LastUsed) < (7LL * 86400000LL)))
        {
          dao__sa_sp(&pA->astTw[6], pF, "", "", "", pSc->pstItems[i].pcId, NULL,
                     "UNCALIBRATED_UNUSED_ALARM", pSc->pstItems[i].i64LastUsed);
        }
      }
    }
  }
}

static size_t dao__sa_gate_slot(dm_io dao_sv_st *pN, dm_in const char *pK)
{
  for (size_t j = 0u; j < pN->uLen; j++)
  {
    if (0 == strcmp(pN->ppcItems[j], pK))
    {
      return j;
    }
  }
  if (pN->uLen < DAO__SA_MAX_GATES)
  {
    (void)dao_sv_push(pN, pK);
    return pN->uLen - 1u;
  }
  return DAO__SA_MAX_GATES;
}

static bool_t dao__sa_is_tok_char(dm_in char cCh)
{
  return ((0 != isalnum((unsigned char)cCh)) || ('_' == cCh) || ('-' == cCh)) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__sa_str_has_gate_tok(dm_in const char *pcText, dm_in const char *pcGate)
{
  const char *pcCur = pcText;
  size_t uGLen = 0u;

  if ((NULL == pcText) || (NULL == pcGate) || ('\0' == pcGate[0]))
  {
    return DM_FALSE;
  }
  uGLen = strlen(pcGate);
  while (NULL != (pcCur = strstr(pcCur, pcGate)))
  {
    bool_t bLeftOk = ((pcCur == pcText) || (DM_FALSE == dao__sa_is_tok_char(pcCur[-1]))) ? DM_TRUE
                                                                                         : DM_FALSE;
    bool_t bRightOk =
        (('\0' == pcCur[uGLen]) || (DM_FALSE == dao__sa_is_tok_char(pcCur[uGLen]))) ? DM_TRUE
                                                                                    : DM_FALSE;
    if ((DM_TRUE == bLeftOk) && (DM_TRUE == bRightOk))
    {
      return DM_TRUE;
    }
    pcCur += uGLen;
  }
  return DM_FALSE;
}

static bool_t dao__sa_sv_add_uniq(dm_io dao_sv_st *pSv, dm_in const char *pcVal)
{
  if ((NULL == pSv) || (NULL == pcVal) || ('\0' == pcVal[0]))
  {
    return DM_FALSE;
  }
  if (DM_TRUE == dao_sv_contains(pSv, pcVal))
  {
    return DM_FALSE;
  }
  (void)dao_sv_push(pSv, pcVal);
  return DM_TRUE;
}

static void dao__sa_l8_push_sparrow(dm_io dao__sa_gate_stat_st *pGs, dm_in const char *pF,
                                    dm_in const char *pTk, dm_in const char *pEp,
                                    dm_in const char *pRole, dm_in const char *pName,
                                    dm_in const char *pPrefix, dm_in const char *pGate,
                                    dm_in int64 iTs)
{
  dao__sa_sparrow_st *pS = NULL;
  char acDev[48];

  if ((NULL == pGs) || (pGs->uSp >= DAO__SA_MAX_SP))
  {
    return;
  }
  pS = &pGs->astSp[pGs->uSp++];
  memset(pS, 0, sizeof(*pS));
  (void)snprintf(pS->acFlow, sizeof(pS->acFlow), "%s", (NULL != pF) ? pF : "ti");
  (void)snprintf(pS->acTask, sizeof(pS->acTask), "%s", (NULL != pTk) ? pTk : "");
  (void)snprintf(pS->acEp, sizeof(pS->acEp), "%s", (NULL != pEp) ? pEp : "");
  (void)snprintf(pS->acRole, sizeof(pS->acRole), "%s", (NULL != pRole) ? pRole : "");
  (void)snprintf(pS->acName, sizeof(pS->acName), "%s", (NULL != pName) ? pName : "");
  dao__sa_dev_from_id(pTk, acDev, sizeof(acDev));
  (void)snprintf(pS->acDevice, sizeof(pS->acDevice), "%s", acDev);
  (void)snprintf(pS->acCode, sizeof(pS->acCode), "%s:%.72s", pPrefix,
                 (NULL != pGate) ? pGate : "");
  pS->i64Ts = iTs;
}

static void dao__sa_l8_collect_tasks(dm_in const char *pF, dm_in const dao_state_st *pSt,
                                     dm_in int64 i64WinStart, dm_in int64 i64Now,
                                     dm_io dao_sv_st *pstGN, dm_io dao__sa_gate_stat_st *pstStats)
{
  for (size_t t = 0u; t < pSt->uTasksLen; t++)
  {
    const dao_task_st *pT = &pSt->pstTasks[t];
    int64 iTs = (DM_TRUE == pT->bHasFinish) ? pT->stFinish.i64At
                                            : ((DM_TRUE == pT->bHasBackfill) ? pT->stBackfill.i64At
                                                                             : 0);
    const dao_kvlist_st *apE[2] = {&pT->stBackfill.stGateEvidence, &pT->stFinish.stGateEvidence};
    const dao_kvlist_st *apW[2] = {&pT->stBackfill.stGateWaive, &pT->stFinish.stGateWaive};
    char acFbTk[32];
    const char *pcTkId = NULL;

    if ((iTs < i64WinStart) || (iTs > i64Now))
    {
      continue;
    }
    if ((NULL != pT->pcId) && ('\0' != pT->pcId[0]))
    {
      pcTkId = pT->pcId;
    }
    else
    {
      (void)snprintf(acFbTk, sizeof(acFbTk), "task#%zu", t);
      pcTkId = acFbTk;
    }
    for (size_t s = 0u; s < 2u; s++)
    {
      for (size_t k = 0u; k < apE[s]->uLen; k++)
      {
        const char *pG = apE[s]->pstItems[k].pcKey;
        if ((NULL != pG) && ('\0' != pG[0]))
        {
          size_t uP = dao__sa_gate_slot(pstGN, pG);
          if (uP < DAO__SA_MAX_GATES)
          {
            (void)dao__sa_sv_add_uniq(&pstStats[uP].stUsedTasks, pcTkId);
          }
        }
      }
      for (size_t k = 0u; k < apW[s]->uLen; k++)
      {
        const char *pG = apW[s]->pstItems[k].pcKey;
        if ((NULL != pG) && ('\0' != pG[0]))
        {
          size_t uP = dao__sa_gate_slot(pstGN, pG);
          if (uP < DAO__SA_MAX_GATES)
          {
            (void)dao__sa_sv_add_uniq(&pstStats[uP].stUsedTasks, pcTkId);
            (void)dao__sa_sv_add_uniq(&pstStats[uP].stExemptTasks, pcTkId);
            if (DM_TRUE == dao__sa_sv_add_uniq(&pstStats[uP].stWaiveTasks, pcTkId))
            {
              dao__sa_l8_push_sparrow(&pstStats[uP], pF, pT->pcId, pT->pcEpisode, "",
                                      (NULL != pT->pcPost) ? pT->pcPost : pG, "GATE_WAIVE", pG,
                                      iTs);
            }
          }
        }
      }
    }
  }
}

static void dao__sa_l8_collect_tol(dm_in const char *pF, dm_in const dao_state_st *pSt,
                                   dm_in int64 i64WinStart, dm_in int64 i64Now,
                                   dm_in const dao_sv_st *pstGN,
                                   dm_io dao__sa_gate_stat_st *pstStats)
{
  for (size_t r = 0u; r < pSt->uReviewsLen; r++)
  {
    const dao_review_st *pRv = &pSt->pstReviews[r];
    char acFbRv[32];
    const char *pcTkId = NULL;

    if ((DM_FALSE == pRv->bTolerated) || (pRv->i64At < i64WinStart) || (pRv->i64At > i64Now))
    {
      continue;
    }
    if ((NULL != pRv->pcTask) && ('\0' != pRv->pcTask[0]))
    {
      pcTkId = pRv->pcTask;
    }
    else if ((NULL != pRv->pcId) && ('\0' != pRv->pcId[0]))
    {
      pcTkId = pRv->pcId;
    }
    else
    {
      (void)snprintf(acFbRv, sizeof(acFbRv), "rev#%zu", r);
      pcTkId = acFbRv;
    }
    for (size_t j = 0u; j < pstGN->uLen; j++)
    {
      const char *pGate = pstGN->ppcItems[j];
      bool_t bRef = (DM_TRUE == dao__sa_str_has_gate_tok(pRv->pcNote, pGate)) ||
                    ((DM_TRUE == pRv->bHasProblem) &&
                     (DM_TRUE == dao__sa_str_has_gate_tok(pRv->stProblem.pcPhenomenon, pGate)));
      if (DM_TRUE == bRef)
      {
        (void)dao__sa_sv_add_uniq(&pstStats[j].stUsedTasks, pcTkId);
        if (DM_TRUE == dao__sa_sv_add_uniq(&pstStats[j].stExemptTasks, pcTkId))
        {
          const char *pRole =
              (DM_TRUE == pRv->bHasActor) ? dao_role_zh(pRv->stActor.eRole) : "";
          const char *pName =
              ((NULL != pRv->stActor.pcName) && ('\0' != pRv->stActor.pcName[0]))
                  ? pRv->stActor.pcName
                  : pGate;
          dao__sa_l8_push_sparrow(&pstStats[j], pF, pRv->pcTask, pRv->pcEpisode, pRole, pName,
                                  "GATE_TOLERATE", pGate, pRv->i64At);
        }
      }
    }
  }
}

static void dao__sa_eval_l8(dm_in const char *pRoot, dm_in const char *pF,
                            dm_in const dao_state_st *pSt, dm_io dao__sa_acc_st *pA)
{
  dao_sv_st stGN;
  dao_sv_st stSl;
  dao_check_report_st stChk;
  dao__sa_gate_stat_st astStats[DAO__SA_MAX_GATES];
  size_t uRaw = 0u;
  char aD[192];

  dao_sv_init(&stGN);
  memset(astStats, 0, sizeof(astStats));
  for (size_t j = 0u; j < DAO__SA_MAX_GATES; j++)
  {
    dao_sv_init(&astStats[j].stUsedTasks);
    dao_sv_init(&astStats[j].stExemptTasks);
    dao_sv_init(&astStats[j].stWaiveTasks);
  }
  dao__sa_l8_collect_tasks(pF, pSt, pA->i64WinStart, pA->i64Now, &stGN, astStats);
  dao__sa_l8_collect_tol(pF, pSt, pA->i64WinStart, pA->i64Now, &stGN, astStats);
  dao_sv_init(&stSl);
  memset(&stChk, 0, sizeof(stChk));
  (void)dao_lib_load_modality_slots(pRoot, pF, &stSl, &uRaw, &stChk);
  if (stChk.uErrors > 0u)
  {
    (void)snprintf(aD, sizeof(aD), "modality_slots errors=%zu", stChk.uErrors);
    if (DM_TRUE == dao__sa_fire(&pA->astTw[7], DM_TRUE, (double)stChk.uErrors,
                                "L8.modality_slots_errors", "0", pF, aD))
    {
      dao__sa_sp(&pA->astTw[7], pF, "", "", "", "modality_slots", NULL, "MODALITY_SLOTS_ERROR",
                 pA->i64Now);
    }
  }
  dao_check_report_free(&stChk);
  dao_sv_free(&stSl);
  for (size_t j = 0u; j < stGN.uLen; j++)
  {
    size_t uWaives = astStats[j].stWaiveTasks.uLen;
    size_t uWT = astStats[j].stExemptTasks.uLen;
    size_t uUse = astStats[j].stUsedTasks.uLen;
    if ((uWaives >= 3u) || ((uUse >= 5u) && ((uWT * 10u) >= (uUse * 3u))))
    {
      double dR = (uUse > 0u) ? ((double)uWT / (double)uUse) : 1.0;
      (void)snprintf(aD, sizeof(aD), "gate %s waive+tolerate=%zu/%zu (%.2f)", stGN.ppcItems[j], uWT,
                     uUse, dR);
      if (DM_TRUE == dao__sa_fire(&pA->astTw[7], DM_FALSE, dR, "L8.gate_waive_ratio",
                                  "< 0.30 and waivers < 3", pF, aD))
      {
        for (size_t s = 0u; (s < astStats[j].uSp) && (pA->astTw[7].uSp < DAO__SA_MAX_SP); s++)
        {
          pA->astTw[7].astSp[pA->astTw[7].uSp++] = astStats[j].astSp[s];
        }
        if (0u == pA->astTw[7].uSp)
        {
          dao__sa_sp(&pA->astTw[7], pF, "", "", "", stGN.ppcItems[j], NULL, "GATE_OVERFIT_SUSPECT",
                     pA->i64Now);
        }
      }
    }
  }
  for (size_t j = 0u; j < DAO__SA_MAX_GATES; j++)
  {
    dao_sv_free(&astStats[j].stUsedTasks);
    dao_sv_free(&astStats[j].stExemptTasks);
    dao_sv_free(&astStats[j].stWaiveTasks);
  }
  dao_sv_free(&stGN);
}

static void dao__sa_init(dm_out dao__sa_acc_st *pA, dm_in int64 iNow, dm_in uint32 uWh)
{
  static const char *const s_apI[DAO__SA_MAX_TW] = {
      "R1_GATE_COLLISION_SPIKE",            "R2_REWORK_AND_MULTI_ROUND",
      "R3_QA_REJECT_AND_REPEAT_ROOT",       "R4_CONTEXT_OVERWEIGHT_AND_COMPACT",
      "R5_CLAIM_MISMATCH_AND_UNSPEC_PROOF", "R6_OVERDUE_OPEN_TASKS",
      "L7_DEAD_NA_AND_FALSE_UNUSED",        "L8_GATE_OVERFIT_SUSPECT"};

  memset(pA, 0, sizeof(*pA));
  pA->i64Now = iNow;
  pA->u32WinH = (uWh > 0u) ? uWh : 168u;
  pA->i64WinStart = iNow - ((int64)pA->u32WinH * 3600000LL);
  for (size_t i = 0u; i < DAO__SA_MAX_TW; i++)
  {
    (void)snprintf(pA->astTw[i].acId, sizeof(pA->astTw[i].acId), "%s", s_apI[i]);
    pA->astTw[i].bIsLeft = (i >= 6u) ? DM_TRUE : DM_FALSE;
    (void)snprintf(pA->astTw[i].acRouter, sizeof(pA->astTw[i].acRouter), "%s",
                   (i >= 6u) ? "shu-ti-thinking-router#row3" : "shu-ti-thinking-router#row1");
  }
}

static dao_json_st *dao__sa_principal_item(dm_in const dao__sa_acc_st *pA,
                                           dm_in const dao__sa_tw_st *pT, dm_in size_t uRank,
                                           dm_in const char *pDg)
{
  dao_json_st *pP = dao_json_new_obj();
  dao_json_st *pOot = dao_json_new_obj();
  dao_json_st *pSp = dao_json_new_arr();
  char aCmd[160];

  (void)snprintf(aCmd, sizeof(aCmd), "dao self-audit --flow %s --window-hours %u --json",
                 pT->acFlow, (unsigned)pA->u32WinH);
  dao_jset_str(pP, "id", pT->acId);
  dao_jset_str(pP, "direction", (DM_TRUE == pT->bIsLeft) ? "anti_left" : "anti_right");
  dao_jset_str(pP, "severity", (DM_TRUE == pT->bIsP0) ? "P0" : "P1");
  dao_jset_str(pP, "detail", pT->acDetail);
  dao_jset_str(pP, "thinking_router_ptr",
               ((0u == uRank) && (0 == strcmp(pDg, "DUAL_TENSION")))
                   ? "shu-ti-thinking-router#row5"
                   : pT->acRouter);
  dao_jset_str(pOot, "metric", pT->acMetric);
  (void)dao_json_obj_set(pOot, "baseline", dao_json_new_num(pT->dBase));
  dao_jset_str(pOot, "target", pT->acTarget);
  dao_jset_str(pOot, "verify_cmd", aCmd);
  (void)dao_json_obj_set(pP, "observable_outcome_target", pOot);
  for (size_t s = 0u; s < pT->uSp; s++)
  {
    const dao__sa_sparrow_st *pS = &pT->astSp[s];
    dao_json_st *pSo = dao_json_new_obj();
    dao_jset_str(pSo, "tripwire", pT->acId);
    dao_jset_str(pSo, "direction", (DM_TRUE == pT->bIsLeft) ? "anti_left" : "anti_right");
    dao_jset_str(pSo, "flow", pS->acFlow);
    dao_jset_str(pSo, "task_id", pS->acTask);
    dao_jset_str(pSo, "episode", pS->acEp);
    dao_jset_str(pSo, "actor_role", pS->acRole);
    dao_jset_str(pSo, "actor_name", pS->acName);
    dao_jset_str(pSo, "device", pS->acDevice);
    dao_jset_str(pSo, "code_or_reason", pS->acCode);
    dao_jset_int(pSo, "ts", pS->i64Ts);
    dao_jset_str(pSo, "lookup_hint",
                 "Inspect raw session via botflow_chat_history_read before changing gates");
    (void)dao_json_arr_push(pSp, pSo);
  }
  (void)dao_json_obj_set(pP, "sparrow_samples", pSp);
  return pP;
}

static dao_json_st *dao__sa_to_json(dm_io dao__sa_acc_st *pA, dm_in const char *pF,
                                    dm_in bool_t bAll)
{
  dao_json_st *pO = dao_json_new_obj();
  dao_json_st *pTw = dao_json_new_arr();
  dao_json_st *pPr = dao_json_new_arr();
  dao_json_st *pB = dao_json_new_obj();
  uint32 uR = 0u;
  uint32 uL = 0u;
  size_t aOrd[DAO__SA_MAX_TW];
  size_t uF = 0u;
  const char *pDg = "BALANCED";

  if ((DM_TRUE == pA->astTw[6].bFired) && (DM_TRUE == bAll) &&
      (pA->uDeadClausesTotal > pA->uDeadClausesWinFlow))
  {
    pA->astTw[6].dBase = (double)(pA->uDeadClausesTotal + pA->uFalseUnusedTotal);
    (void)snprintf(pA->astTw[6].acDetail, sizeof(pA->astTw[6].acDetail),
                   "dead_100pct_na=%zu (top_flow=%s:%zu), uncalibrated_unused_lt7d=%zu",
                   pA->uDeadClausesTotal, pA->astTw[6].acFlow, pA->uDeadClausesWinFlow,
                   pA->uFalseUnusedTotal);
  }
  for (size_t i = 0u; i < DAO__SA_MAX_TW; i++)
  {
    const dao__sa_tw_st *pT = &pA->astTw[i];
    dao_json_st *pIt = dao_json_new_obj();
    dao_jset_str(pIt, "id", pT->acId);
    dao_jset_str(pIt, "direction", (DM_TRUE == pT->bIsLeft) ? "anti_left" : "anti_right");
    dao_jset_bool(pIt, "fired", pT->bFired);
    dao_jset_str(pIt, "severity",
                 (DM_TRUE == pT->bIsP0) ? "P0" : ((DM_TRUE == pT->bFired) ? "P1" : "OK"));
    dao_jset_str(pIt, "detail", pT->acDetail);
    (void)dao_json_arr_push(pTw, pIt);
    if (DM_TRUE == pT->bFired)
    {
      if (DM_TRUE == pT->bIsLeft)
      {
        uL += pT->u32Weight;
      }
      else
      {
        uR += pT->u32Weight;
      }
      aOrd[uF++] = i;
    }
  }
  if ((uR > 0u) && (uL > 0u))
  {
    pDg = "DUAL_TENSION";
  }
  else if (uR > 0u)
  {
    pDg = "RIGHT_DRIFT_DOMINANT";
  }
  else if (uL > 0u)
  {
    pDg = "LEFT_OVERFIT_DOMINANT";
  }
  for (size_t i = 0u; i < uF; i++)
  {
    for (size_t j = i + 1u; j < uF; j++)
    {
      const dao__sa_tw_st *pX = &pA->astTw[aOrd[i]];
      const dao__sa_tw_st *pY = &pA->astTw[aOrd[j]];
      if ((pY->u32Weight > pX->u32Weight) ||
          ((pY->u32Weight == pX->u32Weight) && (pY->dBase > pX->dBase)))
      {
        size_t uTmp = aOrd[i];
        aOrd[i] = aOrd[j];
        aOrd[j] = uTmp;
      }
    }
  }
  for (size_t k = 0u; (k < uF) && (k < 3u); k++)
  {
    (void)dao_json_arr_push(pPr, dao__sa_principal_item(pA, &pA->astTw[aOrd[k]], k, pDg));
  }
  dao_jset_int(pB, "right_score", (int64)uR);
  dao_jset_int(pB, "left_score", (int64)uL);
  dao_jset_str(pB, "diagnosis", pDg);
  dao_jset_str(pO, "kind", "self_audit");
  dao_jset_str(pO, "flow", (DM_TRUE == bAll) ? "all" : ((NULL != pF) ? pF : "ti"));
  dao_jset_int(pO, "window_hours", (int64)pA->u32WinH);
  dao_jset_int(pO, "fired_count", (int64)uF);
  (void)dao_json_obj_set(pO, "bias_balance", pB);
  (void)dao_json_obj_set(pO, "tripwires", pTw);
  (void)dao_json_obj_set(pO, "principal_contradictions", pPr);
  return pO;
}

static int dao__sa_yong_cb(dm_in const char *pN, dm_in int iT, dm_io void *pvU)
{
  if ((NULL != pvU) && (NULL != pN) && ('.' != pN[0]) && (DAO_DIRENT_DIR == (dao_dirent_type_et)iT))
  {
    (void)dao_sv_push((dao_sv_st *)pvU, pN);
  }
  return 0;
}

static void dao__sa_eval_dir(dm_in const char *pRoot, dm_in const char *pF,
                             dm_io dao__sa_acc_st *pA)
{
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_record_store_st stSto;
  dao_event_list_st stEv;
  dao_load_report_st stRp;
  dao_state_st stSt;
  dao_scores_st stSc;
  dao_error_st stEr;
  dao_sb_st stRec;

  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stLib, 0, sizeof(stLib));
  memset(&stSto, 0, sizeof(stSto));
  memset(&stEv, 0, sizeof(stEv));
  memset(&stRp, 0, sizeof(stRp));
  memset(&stSt, 0, sizeof(stSt));
  memset(&stSc, 0, sizeof(stSc));
  dao_err_clear(&stEr);
  dao_sb_init(&stRec);
  if (0 == strcmp(pF, "ti"))
  {
    (void)dao_plat_path_join(&stRec, pRoot, "ti/data/records");
  }
  else
  {
    dao_sb_st stR;
    dao_sb_init(&stR);
    (void)dao_sb_appendf(&stR, "yong/%s/data/records", pF);
    (void)dao_plat_path_join(&stRec, pRoot, stR.pcData);
    dao_sb_free(&stR);
  }
  if ((DAO_ERR_OK == dao_config_load(pRoot, pF, &stCfg, &stEr)) &&
      (DAO_ERR_OK == dao_lib_load(pRoot, pF, &stLib, &stEr)))
  {
    if ((DM_TRUE == dao_plat_path_is_dir(stRec.pcData)) &&
        (DAO_ERR_OK == dao_records_store_init(stRec.pcData, NULL, &stSto)) &&
        (DAO_ERR_OK == dao_records_load(&stSto, &stEv, &stRp, &stEr)) &&
        (DAO_ERR_OK == dao_state_fold(&stEv, &stSt)))
    {
      (void)dao_score_compute(&stLib, &stSt, &stCfg, &stSc);
    }
    dao__sa_eval_r1(pF, &stSt, &stEv, pA);
    dao__sa_eval_r2(pF, &stSt, pA);
    dao__sa_eval_r3(pF, &stSt, &stLib, &stCfg, pA);
    dao__sa_eval_r4_r5(pF, &stSt, pA);
    dao__sa_eval_r6(pF, &stSt, &stCfg, pA);
    dao__sa_eval_l7(pF, &stLib, &stSt, &stCfg, &stSc, pA);
    dao__sa_eval_l8(pRoot, pF, &stSt, pA);
  }
  dao_scores_free(&stSc);
  dao_state_free(&stSt);
  dao_load_report_free(&stRp);
  dao_event_list_free(&stEv);
  dao_records_store_free(&stSto);
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);
  dao_sb_free(&stRec);
}

static void dao__sa_eval_all(dm_in const char *pRoot, dm_io dao__sa_acc_st *pA)
{
  dao_sv_st stFl;
  dao_sb_st stY;

  dao_sv_init(&stFl);
  dao_sb_init(&stY);
  (void)dao_sv_push(&stFl, "ti");
  (void)dao_plat_path_join(&stY, pRoot, "yong");
  if (DM_TRUE == dao_plat_path_is_dir(stY.pcData))
  {
    (void)dao_plat_scandir(stY.pcData, dao__sa_yong_cb, &stFl);
  }
  for (size_t i = 0u; i < stFl.uLen; i++)
  {
    dao__sa_eval_dir(pRoot, stFl.ppcItems[i], pA);
  }
  dao_sb_free(&stY);
  dao_sv_free(&stFl);
}

dao_err_code_et dao_self_audit_report(dm_io dao_call_ctx_st *pstC, dm_in const char *pcEp,
                                      dm_in const dao_json_st *pstArgs,
                                      dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  dao__sa_acc_st stA;
  double dWh = 168.0;
  bool_t bAll = (NULL != pstArgs) ? dao_arg_bool(pstArgs, "all_flows") : DM_FALSE;

  (void)pcEp;
  if ((NULL == pstC) || (NULL == ppstOut))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid self_audit args");
  }
  if (!((NULL != pstArgs) && (DM_TRUE == dao_arg_f64(pstArgs, "window_hours", &dWh)) &&
        (dWh >= 1.0)))
  {
    dWh = 168.0;
  }
  dao__sa_init(&stA, dao_cctx_now(pstC), (uint32)dWh);
  if (DM_TRUE == bAll)
  {
    dao__sa_eval_all(pstC->pcRoot, &stA);
  }
  else
  {
    const char *pF = (NULL != pstC->pcFlow) ? pstC->pcFlow : "ti";
    dao__sa_eval_r1(pF, pstC->pstState, NULL, &stA);
    dao__sa_eval_r2(pF, pstC->pstState, &stA);
    dao__sa_eval_r3(pF, pstC->pstState, pstC->pstLib, pstC->pstCfg, &stA);
    dao__sa_eval_r4_r5(pF, pstC->pstState, &stA);
    dao__sa_eval_r6(pF, pstC->pstState, pstC->pstCfg, &stA);
    dao__sa_eval_l7(pF, pstC->pstLib, pstC->pstState, pstC->pstCfg, dao_cctx_scores(pstC), &stA);
    dao__sa_eval_l8(pstC->pcRoot, pF, pstC->pstState, &stA);
  }
  *ppstOut = dao__sa_to_json(&stA, pstC->pcFlow, bAll);
  return DAO_ERR_OK;
}

int dao_self_audit_cli(dm_in const char *pcRoot, dm_in const char *pcFlow,
                       dm_in uint32 u32WindowHours, dm_in bool_t bAllFlows,
                       dm_in bool_t bFailOnP0, dm_in bool_t bJson)
{
  dao__sa_acc_st stA;
  dao_json_st *pO = NULL;
  dao_sb_st stS;
  bool_t bP0 = DM_FALSE;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    return 2;
  }
  dao__sa_init(&stA, dao_plat_now_ms(), u32WindowHours);
  if ((DM_TRUE == bAllFlows) || (NULL == pcFlow) || ('\0' == pcFlow[0]))
  {
    dao__sa_eval_all(pcRoot, &stA);
  }
  else
  {
    dao__sa_eval_dir(pcRoot, pcFlow, &stA);
  }
  for (size_t i = 0u; i < DAO__SA_MAX_TW; i++)
  {
    if ((DM_TRUE == stA.astTw[i].bFired) && (DM_TRUE == stA.astTw[i].bIsP0))
    {
      bP0 = DM_TRUE;
    }
  }
  pO = dao__sa_to_json(&stA, pcFlow, bAllFlows);
  dao_sb_init(&stS);
  if (DM_TRUE == bJson)
  {
    (void)dao_json_serialize(pO, DM_FALSE, &stS);
    printf("%s\n", stS.pcData);
  }
  else
  {
    const dao_json_st *pB = dao_json_obj_get(pO, "bias_balance");
    printf("[dao self-audit] flow=%s window=%uh diagnosis=%s fired=%lld\n", dao_st_jstr(pO, "flow"),
           (unsigned)stA.u32WinH, (NULL != pB) ? dao_st_jstr(pB, "diagnosis") : "BALANCED",
           (long long)(dao_json_obj_get(pO, "fired_count")->u.i64Val));
  }
  dao_sb_free(&stS);
  dao_json_free(pO);
  return ((DM_TRUE == bFailOnP0) && (DM_TRUE == bP0)) ? 1 : 0;
}

static bool_t dao__ao_cfg_strict(dm_in const char *pRoot, dm_in const char *pFlow)
{
  const char *apF[2] = {"ti/config.toml", NULL};
  dao_sb_st stRel;
  dao_sb_st stAbs;
  bool_t bSt = DM_FALSE;

  dao_sb_init(&stRel);
  dao_sb_init(&stAbs);
  if ((NULL != pFlow) && ('\0' != pFlow[0]) && (0 != strcmp(pFlow, "ti")))
  {
    (void)dao_sb_appendf(&stRel, "yong/%s/config.toml", pFlow);
    apF[1] = stRel.pcData;
  }
  for (size_t f = 0u; f < 2u; f++)
  {
    char *pRaw = NULL;
    size_t uL = 0u;
    bool_t bG = DM_FALSE;
    if (NULL == apF[f])
    {
      continue;
    }
    dao_sb_clear(&stAbs);
    (void)dao_plat_path_join(&stAbs, pRoot, apF[f]);
    if ((DM_FALSE == dao_plat_path_is_file(stAbs.pcData)) ||
        (DM_OK != dm_fs_read_file(stAbs.pcData, 262144u, &pRaw, &uL)) || (NULL == pRaw))
    {
      continue;
    }
    for (const char *pC = pRaw; '\0' != *pC;)
    {
      const char *pNl = strchr(pC, '\n');
      const char *pS = pC;
      size_t uLL = (NULL != pNl) ? (size_t)(pNl - pC) : strlen(pC);
      while ((uLL > 0u) && ((' ' == *pS) || ('\t' == *pS)))
      {
        pS++;
        uLL--;
      }
      if ((uLL > 0u) && ('[' == pS[0]))
      {
        bG = ((uLL >= 6u) && (0 == strncmp(pS, "[gate]", 6u))) ? DM_TRUE : DM_FALSE;
      }
      else if ((DM_TRUE == bG) && (uLL >= 26u) &&
               (0 == strncmp(pS, "strict_gate_proposal_check", 26u)))
      {
        const char *pEq = (const char *)memchr(pS, '=', uLL);
        if (NULL != pEq)
        {
          const char *pV = pEq + 1;
          while ((' ' == *pV) || ('\t' == *pV))
          {
            pV++;
          }
          bSt = (0 == strncmp(pV, "true", 4u)) ? DM_TRUE : DM_FALSE;
        }
      }
      pC = (NULL != pNl) ? (pNl + 1) : (pC + strlen(pC));
    }
    dm_free(pRaw);
  }
  dao_sb_free(&stAbs);
  dao_sb_free(&stRel);
  return bSt;
}

static dao_err_code_et dao__ao_eval(dm_in const dao_call_ctx_st *pC,
                                    dm_in const dao_json_st *pArgs, dm_out dao_json_st **ppAdv,
                                    dm_out dao_error_st *pErr)
{
  static const char *const s_apR[4] = {"problem_class", "applicable_slots",
                                       "invariant_vs_adaptation",
                                       "false_positive_and_evasion_pair"};
  const dao_json_st *pAo = (NULL != pArgs) ? dao_json_obj_get(pArgs, "anti_overfit") : NULL;
  bool_t bSt = ((NULL != pArgs) && (DM_TRUE == dao_arg_bool(pArgs, "strict_gate_proposal"))) ||
               dao__ao_cfg_strict(pC->pcRoot, pC->pcFlow);
  dao_sv_st stMs;
  dao_sv_st stBd;
  dao_sv_st stDc;
  size_t uRaw = 0u;

  if (NULL != ppAdv)
  {
    *ppAdv = NULL;
  }
  dao_sv_init(&stMs);
  dao_sv_init(&stBd);
  dao_sv_init(&stDc);
  (void)dao_lib_load_modality_slots(pC->pcRoot, pC->pcFlow, &stDc, &uRaw, NULL);
  for (size_t i = 0u; i < 4u; i++)
  {
    const dao_json_st *pV =
        ((NULL != pAo) && (DAO_JSON_OBJ == pAo->eType)) ? dao_json_obj_get(pAo, s_apR[i]) : NULL;
    bool_t bOk =
        ((NULL != pV) &&
         (((DAO_JSON_STR == pV->eType) && (NULL != pV->u.pcStr) && ('\0' != pV->u.pcStr[0])) ||
          ((DAO_JSON_ARR == pV->eType) && (pV->u.stArr.uLen > 0u)) ||
          ((DAO_JSON_OBJ == pV->eType) && (pV->u.stObj.uLen > 0u))))
            ? DM_TRUE
            : DM_FALSE;
    if (DM_FALSE == bOk)
    {
      (void)dao_sv_push(&stMs, s_apR[i]);
    }
  }
  if ((NULL != pAo) && (DAO_JSON_OBJ == pAo->eType))
  {
    const dao_json_st *pSl = dao_json_obj_get(pAo, "applicable_slots");
    if ((NULL != pSl) && (DAO_JSON_STR == pSl->eType) && (NULL != pSl->u.pcStr) &&
        (0 != strcmp(pSl->u.pcStr, "all")) && (DM_FALSE == dao_sv_contains(&stDc, pSl->u.pcStr)))
    {
      (void)dao_sv_push(&stBd, pSl->u.pcStr);
    }
    else if ((NULL != pSl) && (DAO_JSON_ARR == pSl->eType))
    {
      for (size_t k = 0u; k < pSl->u.stArr.uLen; k++)
      {
        const dao_json_st *pE = pSl->u.stArr.ppstItems[k];
        if ((NULL != pE) && (DAO_JSON_STR == pE->eType) && (NULL != pE->u.pcStr) &&
            (0 != strcmp(pE->u.pcStr, "all")) &&
            (DM_FALSE == dao_sv_contains(&stDc, pE->u.pcStr)))
        {
          (void)dao_sv_push(&stBd, pE->u.pcStr);
        }
      }
    }
  }
  if ((0u == stMs.uLen) && (0u == stBd.uLen))
  {
    dao_sv_free(&stDc);
    dao_sv_free(&stBd);
    dao_sv_free(&stMs);
    return DAO_ERR_OK;
  }
  if (DM_TRUE == bSt)
  {
    dao_sv_free(&stDc);
    dao_sv_free(&stBd);
    dao_sv_free(&stMs);
    (void)dao_err_set(pErr, DAO_ERR_GATE,
                      "ERR_GATE_PROPOSAL_ANTI_OVERFIT_REQUIRED: missing or invalid anti_overfit "
                      "fields");
    dao_err_set_hint(pErr,
                     "Provide anti_overfit{problem_class,applicable_slots,invariant_vs_adaptation,"
                     "false_positive_and_evasion_pair} (see shu-ti-thinking-router#row3)");
    return DAO_ERR_GATE;
  }
  if (NULL != ppAdv)
  {
    dao_json_st *pA = dao_json_new_obj();
    dao_jset_sv(pA, "missing_fields", &stMs);
    dao_jset_sv(pA, "invalid_slots", &stBd);
    dao_jset_str(pA, "thinking_router_ptr", "shu-ti-thinking-router#row3");
    dao_jset_str(pA, "fix_hint",
                 "Provide anti_overfit{problem_class,applicable_slots,invariant_vs_adaptation,"
                 "false_positive_and_evasion_pair} against declared modality_slots (<=5)");
    *ppAdv = pA;
  }
  dao_sv_free(&stDc);
  dao_sv_free(&stBd);
  dao_sv_free(&stMs);
  return DAO_ERR_OK;
}

dao_err_code_et dao_anti_overfit_check_gap(dm_in const dao_call_ctx_st *pstC,
                                           dm_in const dao_json_st *pstArgs,
                                           dm_in const char *pcKind,
                                           dm_out dao_json_st **ppstAdvisory,
                                           dm_out dao_error_st *pstErr)
{
  if (NULL != ppstAdvisory)
  {
    *ppstAdvisory = NULL;
  }
  if ((NULL == pstC) || (NULL == pcKind))
  {
    return DAO_ERR_OK;
  }
  if ((0 != strcmp(pcKind, "\xe7\xbc\xba\xe9\x97\xa8\xe7\xa6\x81")) &&
      (0 != strcmp(pcKind, "\xe6\x96\xb0\xe9\x97\xa8\xe7\xa6\x81")) &&
      (0 != strcmp(pcKind, "gate_proposal")))
  {
    return DAO_ERR_OK;
  }
  return dao__ao_eval(pstC, pstArgs, ppstAdvisory, pstErr);
}

dao_err_code_et dao_anti_overfit_check_draft(dm_in const dao_call_ctx_st *pstC,
                                             dm_in const dao_json_st *pstArgs,
                                             dm_in const char *pcKind, dm_in const char *pcCard,
                                             dm_in const char *pcLayer, dm_in const char *pcVis,
                                             dm_out dao_json_st **ppstAdvisory,
                                             dm_out dao_error_st *pstErr)
{
  const char *pCh = (NULL != pstArgs) ? dao_arg_opt_str(pstArgs, "change") : NULL;
  const char *pCt = (NULL != pstArgs) ? dao_arg_opt_str(pstArgs, "content") : NULL;
  bool_t bDF = DM_FALSE;
  bool_t bGt = DM_FALSE;

  if (NULL != ppstAdvisory)
  {
    *ppstAdvisory = NULL;
  }
  if ((NULL == pstC) || (NULL == pcKind))
  {
    return DAO_ERR_OK;
  }
  if ((NULL != pcVis) && (0 == strcmp(pcVis, "private")))
  {
    return DAO_ERR_OK;
  }
  if ((0 != strcmp(pcKind, "\xe6\x96\xb0\xe5\x8d\xa1")) &&
      (0 != strcmp(pcKind, "\xe6\x94\xb9\xe5\x8d\xa1")) &&
      (0 != strcmp(pcKind, "\xe6\x96\xb0\xe5\xbb\xba")) &&
      (0 != strcmp(pcKind, "\xe4\xbf\xae\xe6\x94\xb9")))
  {
    return DAO_ERR_OK;
  }
  if ((NULL != pCh) && (0 == strcmp(pCh, "\xe6\x8e\xaa\xe8\xbe\x9e")))
  {
    return DAO_ERR_OK;
  }
  if ((NULL != pcLayer) &&
      ((0 == strcmp(pcLayer, "\xe9\x81\x93")) || (0 == strcmp(pcLayer, "\xe6\xb3\x95"))))
  {
    bDF = DM_TRUE;
  }
  if ((DM_FALSE == bDF) && (NULL != pcCard) && (NULL != pstC->pstLib))
  {
    const dao_card_st *pOld = dao_lib_get(pstC->pstLib, pcCard);
    if ((NULL != pOld) && ((DAO_LAYER_DAO == pOld->eLayer) || (DAO_LAYER_FA == pOld->eLayer)))
    {
      bDF = DM_TRUE;
    }
  }
  if ((NULL != pCt) && (NULL != strstr(pCt, "gates:")))
  {
    bGt = DM_TRUE;
  }
  if ((DM_FALSE == bDF) && (DM_FALSE == bGt))
  {
    return DAO_ERR_OK;
  }
  return dao__ao_eval(pstC, pstArgs, ppstAdvisory, pstErr);
}
