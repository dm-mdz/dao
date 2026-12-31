/**
 ******************************************************************************
 * @file    dao_session.c
 * @author  dao
 * @version 0.2.0
 * @brief   用卡会话核心：开单门禁(A-1/A-4/A-9)、搜卡/看卡/对比/预览、
 *          用量双传感器(A-3 OVERWEIGHT)与状态查询（对齐 session.rs）。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <ctype.h>  /* isdigit / isalnum */
#include <math.h>   /* isfinite */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtol */
#include <string.h> /* strcmp / strlen / memset / strstr */

/* ==========================================================================
 * 通用会话辅助与 Bucket A-1 确定性正则子集校验
 * ========================================================================== */

static bool_t dao__sv_has_str(dm_in const dao_sv_st *pstSv, dm_in const char *pcVal)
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

static bool_t dao__stage_in_list(dm_in const dao_sv_st *pstList, dm_in const char *pcStage)
{
  size_t uIdx = 0u;

  if ((NULL == pstList) || (NULL == pcStage) || ('\0' == pcStage[0]))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstList->uLen; uIdx++)
  {
    if ((NULL != pstList->ppcItems[uIdx]) &&
        (0 == dao_strcasecmp(pstList->ppcItems[uIdx], pcStage)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

bool_t dao_sess_domain_ok(dm_in const dao_task_st *pstT, dm_in const dao_card_st *pstCard)
{
  if ((NULL == pstT) || (NULL == pstCard))
  {
    return DM_FALSE;
  }
  if ((NULL != pstT->pcDomain) && (0 == strcmp(pstT->pcDomain, "\xe4\xbd\x93")))
  {
    return (DAO_DOMAIN_TI == pstCard->u8Domain) ? DM_TRUE : DM_FALSE;
  }
  return (DAO_DOMAIN_TI != pstCard->u8Domain) ? DM_TRUE : DM_FALSE;
}

size_t dao_sess_card_real_items(dm_in const dao_card_st *pstCard)
{
  size_t uCnt = 0u;
  size_t uIdx = 0u;

  if (NULL == pstCard)
  {
    return 0u;
  }
  for (uIdx = 0u; uIdx < pstCard->stChecklist.uLen; uIdx++)
  {
    if (DM_FALSE == dao_card_is_placeholder(pstCard->stChecklist.ppcItems[uIdx]))
    {
      uCnt++;
    }
  }
  return uCnt;
}

void dao_session_descendants(dm_in const dao_lib_st *pstLib, dm_in const char *pcCardId,
                             dm_io dao_sv_st *pstOut)
{
  dao_sv_st stQueue;
  size_t uHead = 0u;

  dao_sv_init(&stQueue);
  if ((NULL == pstLib) || (NULL == pcCardId) || ('\0' == pcCardId[0]))
  {
    return;
  }
  (void)dao_sv_push(&stQueue, pcCardId);
  while (uHead < stQueue.uLen)
  {
    const char *pcCur = stQueue.ppcItems[uHead++];
    size_t uIdx = 0u;
    for (uIdx = 0u; uIdx < pstLib->uLen; uIdx++)
    {
      const dao_card_st *pstC = &pstLib->pstCards[uIdx];
      if ((DM_TRUE == dao__sv_has_str(&pstC->stParents, pcCur)) &&
          (DM_FALSE == dao__sv_has_str(pstOut, pstC->pcId)))
      {
        (void)dao_sv_push(pstOut, pstC->pcId);
        (void)dao_sv_push(&stQueue, pstC->pcId);
      }
    }
  }
  dao_sv_free(&stQueue);
  return;
}

dao_layer_et dao_sess_current_layer(dm_in const dao_task_st *pstT)
{
  static const dao_layer_et aeOrder[4] = {DAO_LAYER_DAO, DAO_LAYER_FA, DAO_LAYER_SHU, DAO_LAYER_QI};
  size_t uL = 0u;

  if ((NULL == pstT) || (DAO_FLOW_BOTTOM_UP == pstT->eFlow))
  {
    return DAO_LAYER_NONE;
  }
  for (uL = 0u; uL < 4u; uL++)
  {
    bool_t bCovered = DM_FALSE;
    size_t uS = 0u;
    for (uS = 0u; uS < pstT->uStepsLen; uS++)
    {
      if (pstT->pstSteps[uS].eLayer == aeOrder[uL])
      {
        bCovered = DM_TRUE;
        break;
      }
    }
    if (DM_FALSE == bCovered)
    {
      return aeOrder[uL];
    }
  }
  return DAO_LAYER_NONE;
}

static bool_t dao__has_selectable_desc(dm_in const dao_call_ctx_st *pstC,
                                       dm_in const dao_task_st *pstT, dm_in const char *pcCardId)
{
  dao_sv_st stDesc;
  bool_t bHasChild = DM_FALSE;
  size_t uD = 0u;

  dao_sv_init(&stDesc);
  dao_session_descendants(pstC->pstLib, pcCardId, &stDesc);
  for (uD = 0u; uD < stDesc.uLen; uD++)
  {
    const dao_card_st *pstChild = dao_lib_get(pstC->pstLib, stDesc.ppcItems[uD]);
    if ((NULL != pstChild) && (DM_TRUE == dao_card_selectable(pstChild)) &&
        (DM_TRUE == dao_sess_domain_ok(pstT, pstChild)))
    {
      bHasChild = DM_TRUE;
      break;
    }
  }
  dao_sv_free(&stDesc);
  return bHasChild;
}

bool_t dao_sess_picked(dm_in const dao_call_ctx_st *pstC, dm_in const dao_task_st *pstT)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    const dao_step_st *pstS = &pstT->pstSteps[uIdx];
    if (DAO_STEP_NOCARD == pstS->eHow)
    {
      return DM_TRUE;
    }
    if ((DAO_STEP_SELECTED == pstS->eHow) && (NULL == pstS->pcAutoBy))
    {
      if ((DAO_LAYER_DAO != pstS->eLayer) ||
          ((NULL != pstS->pcCard) &&
           (DM_FALSE == dao__has_selectable_desc(pstC, pstT, pstS->pcCard))))
      {
        return DM_TRUE;
      }
    }
  }
  return DM_FALSE;
}

const char *dao_session_phase_zh(dm_in const dao_call_ctx_st *pstC,
                                 dm_in const dao_task_st *pstTask)
{
  dao_layer_et eCur = DAO_LAYER_NONE;

  if (NULL == pstTask)
  {
    return "";
  }
  if (NULL != pstTask->pcAbandoned)
  {
    return "\xe5\xb7\xb2\xe6\x94\xbe\xe5\xbc\x83";
  }
  if (DM_TRUE == pstTask->bHasFinish)
  {
    return "\xe5\xb7\xb2\xe5\xae\x8c\xe6\x88\x90";
  }
  if (DM_TRUE == pstTask->bHasBackfill)
  {
    return "\xe5\xbe\x85\xe4\xba\xa4\xe5\x9b\x9e";
  }
  if (DAO_PEND_NONE != pstTask->stPending.eKind)
  {
    return "\xe6\x8c\x82\xe8\xb5\xb7";
  }
  if (NULL != pstTask->pcWaiting)
  {
    return "\xe7\xad\x89\xe4\xb8\x8a\xe6\xb8\xb8";
  }
  if (DAO_FLOW_BOTTOM_UP == pstTask->eFlow)
  {
    return (DM_TRUE == dao_sess_picked(pstC, pstTask)) ? "\xe5\xbe\x85\xe5\x9b\x9e\xe5\xa1\xab"
                                                       : "\xe9\x80\x89\xe5\x8d\xa1\xe4\xb8\xad";
  }
  eCur = dao_sess_current_layer(pstTask);
  return (DAO_LAYER_NONE == eCur) ? "\xe5\xbe\x85\xe5\x9b\x9e\xe5\xa1\xab"
                                  : "\xe9\x80\x89\xe5\x8d\xa1\xe4\xb8\xad";
}

const dao_task_st *dao_sess_task_of(dm_in const dao_call_ctx_st *pstC,
                                    dm_in const dao_json_st *pstArgs, dm_out dao_error_st *pstErr)
{
  const char *pcId = dao_arg_opt_str(pstArgs, "task");
  const dao_task_st *pstMatch = NULL;
  size_t uCnt = 0u;
  size_t uIdx = 0u;

  if (NULL != pcId)
  {
    pstMatch = dao_state_find_task(pstC->pstState, pcId);
    if (NULL == pstMatch)
    {
      (void)dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "task not found: %s", pcId);
    }
    return pstMatch;
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    if ((DM_TRUE == dao_state_task_is_open(pstT)) && (NULL != pstT->pcPost) &&
        (NULL != pstC->pstActor->pcName) && (0 == strcmp(pstT->pcPost, pstC->pstActor->pcName)))
    {
      pstMatch = pstT;
      uCnt++;
    }
  }
  if (1u == uCnt)
  {
    return pstMatch;
  }
  if (0u == uCnt)
  {
    (void)dao_err_set(pstErr, DAO_ERR_ARGS, "missing task id and no open task for current actor");
  }
  else
  {
    (void)dao_err_set(pstErr, DAO_ERR_ARGS, "missing task id: actor has %zu open tasks", uCnt);
  }
  return NULL;
}

dao_err_code_et dao_sess_check_own_open(dm_in const dao_call_ctx_st *pstC,
                                        dm_in const dao_task_st *pstT, dm_in bool_t bCheckPending,
                                        dm_out dao_error_st *pstErr)
{
  bool_t bCanEdit = DM_FALSE;

  if ((DAO_ROLE_DIRECTOR == pstC->pstActor->eRole) || (DAO_ROLE_USER == pstC->pstActor->eRole))
  {
    bCanEdit = DM_TRUE;
  }
  else if (((DAO_ROLE_POST == pstC->pstActor->eRole) || (DAO_ROLE_QC == pstC->pstActor->eRole)) &&
           (NULL != pstT->pcPost) && (NULL != pstC->pstActor->pcName) &&
           (0 == strcmp(pstT->pcPost, pstC->pstActor->pcName)))
  {
    bCanEdit = DM_TRUE;
  }
  if (DM_FALSE == bCanEdit)
  {
    return dao_err_set(pstErr, DAO_ERR_PERMISSION, "task %s belongs to %s, cannot be modified",
                       pstT->pcId, (NULL != pstT->pcPost) ? pstT->pcPost : "");
  }
  if (DM_TRUE == pstT->bHasFinish)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "task %s is already finished", pstT->pcId);
  }
  if (NULL != pstT->pcAbandoned)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "task %s is already abandoned", pstT->pcId);
  }
  if ((DM_TRUE == bCheckPending) && (DAO_PEND_NONE != pstT->stPending.eKind))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "task %s is pending on %s (%s)", pstT->pcId,
                       (NULL != pstT->stPending.pcLayer) ? pstT->stPending.pcLayer : "",
                       (NULL != pstT->stPending.pcRefId) ? pstT->stPending.pcRefId : "");
  }
  return DAO_ERR_OK;
}

const dao_task_st *dao_sess_last_chain(dm_in const dao_state_st *pstState,
                                       dm_in const char *pcSubtask, dm_in const char *pcPost)
{
  dao_sb_st stWant;
  dao_sb_st stWantRole;
  const dao_task_st *pstBestExact = NULL;
  const dao_task_st *pstBestRole = NULL;
  const dao_task_st *pstBestAny = NULL;
  size_t uIdx = 0u;

  dao_sb_init(&stWant);
  dao_sb_init(&stWantRole);
  dao_norm_subtask_name(pcSubtask, &stWant);
  (void)dao_actor_post(pcPost, &stWantRole);

  for (uIdx = 0u; uIdx < pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstState->pstTasks[uIdx];
    dao_sb_st stCur;
    dao_sb_st stCurRole;
    if (DM_FALSE == pstT->bHasFinish)
    {
      continue;
    }
    dao_sb_init(&stCur);
    dao_norm_subtask_name(pstT->pcSubtask, &stCur);
    if (0 != strcmp(stCur.pcData, stWant.pcData))
    {
      dao_sb_free(&stCur);
      continue;
    }
    dao_sb_free(&stCur);
    if ((NULL == pstBestAny) || (pstT->stFinish.i64At > pstBestAny->stFinish.i64At))
    {
      pstBestAny = pstT;
    }
    if ((NULL != pstT->pcPost) && (NULL != pcPost) && (0 == strcmp(pstT->pcPost, pcPost)))
    {
      if ((NULL == pstBestExact) || (pstT->stFinish.i64At > pstBestExact->stFinish.i64At))
      {
        pstBestExact = pstT;
      }
    }
    dao_sb_init(&stCurRole);
    (void)dao_actor_post(pstT->pcPost, &stCurRole);
    if ((stWantRole.uLen > 0u) && (0 == strcmp(stCurRole.pcData, stWantRole.pcData)))
    {
      if ((NULL == pstBestRole) || (pstT->stFinish.i64At > pstBestRole->stFinish.i64At))
      {
        pstBestRole = pstT;
      }
    }
    dao_sb_free(&stCurRole);
  }
  dao_sb_free(&stWant);
  dao_sb_free(&stWantRole);
  if (NULL != pstBestExact)
  {
    return pstBestExact;
  }
  return (NULL != pstBestRole) ? pstBestRole : pstBestAny;
}

size_t dao_session_misuse_count(dm_in const dao_call_ctx_st *pstC, dm_in const char *pcPost)
{
  int64 i64Now = dao_cctx_now(pstC);
  int64 i64Win = (int64)pstC->pstCfg->stSession.u64NocardWindowDays * 86400000LL;
  size_t uCnt = 0u;
  size_t uIdx = 0u;

  if ((DM_TRUE == pstC->pstState->bHasLastTs) && (pstC->pstState->i64LastTs > i64Now))
  {
    i64Now = pstC->pstState->i64LastTs;
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uJudgsLen; uIdx++)
  {
    const dao_judgment_st *pstJ = &pstC->pstState->pstJudgs[uIdx];
    const char *pcP = NULL;
    if ((NULL == pstJ->pcKind) ||
        (0 != strcmp(pstJ->pcKind, "\xe6\x9c\x89\xe5\x8d\xa1\xe4\xb8\x8d\xe7\x94\xa8")))
    {
      continue;
    }
    pcP = dao_st_jstr(pstJ->pstSubject, "post");
    if ((NULL != pcP) && (NULL != pcPost) && (0 == strcmp(pcP, pcPost)) &&
        (DM_TRUE == dao_st_jbool(dao_judgment_answer(pstJ), "misused", DM_FALSE)) &&
        ((i64Now - pstJ->i64At) <= i64Win))
    {
      uCnt++;
    }
  }
  return uCnt;
}

/* 确定性正则子集匹配（支持 ^ $ . [...] {n} {n,m} + * ?，供 Bucket A-1 episode_pattern） */
static bool_t dao__pat_atom_match(dm_in const char *pcPat, dm_in size_t uPatLen, dm_in char cCh,
                                  dm_out size_t *puAtomLen)
{
  if ((0u == uPatLen) || ('\0' == cCh))
  {
    return DM_FALSE;
  }
  if ('.' == pcPat[0])
  {
    *puAtomLen = 1u;
    return DM_TRUE;
  }
  if ('[' == pcPat[0])
  {
    size_t uI = 1u;
    bool_t bNeg = DM_FALSE;
    bool_t bHit = DM_FALSE;
    if ((uI < uPatLen) && ('^' == pcPat[uI]))
    {
      bNeg = DM_TRUE;
      uI++;
    }
    while ((uI < uPatLen) && (']' != pcPat[uI]))
    {
      if ((uI + 2u < uPatLen) && ('-' == pcPat[uI + 1u]) && (']' != pcPat[uI + 2u]))
      {
        if (((unsigned char)cCh >= (unsigned char)pcPat[uI]) &&
            ((unsigned char)cCh <= (unsigned char)pcPat[uI + 2u]))
        {
          bHit = DM_TRUE;
        }
        uI += 3u;
      }
      else
      {
        if (cCh == pcPat[uI])
        {
          bHit = DM_TRUE;
        }
        uI++;
      }
    }
    if ((uI < uPatLen) && (']' == pcPat[uI]))
    {
      *puAtomLen = uI + 1u;
      return (DM_TRUE == bNeg) ? ((DM_FALSE == bHit) ? DM_TRUE : DM_FALSE) : bHit;
    }
  }
  *puAtomLen = 1u;
  return (pcPat[0] == cCh) ? DM_TRUE : DM_FALSE;
}

static size_t dao__pat_atom_span(dm_in const char *pcPat, dm_in size_t uLen)
{
  size_t uI = 1u;

  if (0u == uLen)
  {
    return 0u;
  }
  if ('[' == pcPat[0])
  {
    while ((uI < uLen) && (']' != pcPat[uI]))
    {
      uI++;
    }
    return (uI < uLen) ? (uI + 1u) : 1u;
  }
  return 1u;
}

static void dao__pat_quant(dm_in const char *pcQ, dm_in size_t uLen, dm_out size_t *puMin,
                           dm_out size_t *puMax, dm_out size_t *puConsumed)
{
  *puMin = 1u;
  *puMax = 1u;
  *puConsumed = 0u;
  if (0u == uLen)
  {
    return;
  }
  if ('+' == pcQ[0])
  {
    *puMin = 1u;
    *puMax = 1024u;
    *puConsumed = 1u;
    return;
  }
  if ('*' == pcQ[0])
  {
    *puMin = 0u;
    *puMax = 1024u;
    *puConsumed = 1u;
    return;
  }
  if ('?' == pcQ[0])
  {
    *puMin = 0u;
    *puMax = 1u;
    *puConsumed = 1u;
    return;
  }
  if ('{' == pcQ[0])
  {
    const char *pcClose = (const char *)memchr(pcQ, '}', uLen);
    if (NULL != pcClose)
    {
      char *pcEnd = NULL;
      long lLo = strtol(pcQ + 1, &pcEnd, 10);
      long lHi = lLo;
      if ((NULL != pcEnd) && (',' == *pcEnd))
      {
        lHi = ('}' == pcEnd[1]) ? 1024L : strtol(pcEnd + 1, NULL, 10);
      }
      if (lLo >= 0L)
      {
        *puMin = (size_t)lLo;
        *puMax = (lHi >= lLo) ? (size_t)lHi : (size_t)lLo;
        *puConsumed = (size_t)(pcClose - pcQ) + 1u;
      }
    }
  }
  return;
}

static bool_t dao__pat_match_here(dm_in const char *pcPat, dm_in size_t uPatLen,
                                  dm_in const char *pcStr, dm_in size_t uStrLen)
{
  size_t uAtom = 0u;
  size_t uMin = 1u;
  size_t uMax = 1u;
  size_t uQ = 0u;
  size_t uCnt = 0u;
  size_t uTry = 0u;

  if (0u == uPatLen)
  {
    return (0u == uStrLen) ? DM_TRUE : DM_FALSE;
  }
  uAtom = dao__pat_atom_span(pcPat, uPatLen);
  dao__pat_quant(pcPat + uAtom, uPatLen - uAtom, &uMin, &uMax, &uQ);
  while ((uCnt < uMax) && (uCnt < uStrLen))
  {
    size_t uDummy = 0u;
    if (DM_FALSE == dao__pat_atom_match(pcPat, uAtom, pcStr[uCnt], &uDummy))
    {
      break;
    }
    uCnt++;
  }
  if (uCnt < uMin)
  {
    return DM_FALSE;
  }
  for (uTry = uCnt; uTry >= uMin; uTry--)
  {
    if (DM_TRUE ==
        dao__pat_match_here(pcPat + uAtom + uQ, uPatLen - uAtom - uQ, pcStr + uTry, uStrLen - uTry))
    {
      return DM_TRUE;
    }
    if (0u == uTry)
    {
      break;
    }
  }
  return DM_FALSE;
}

static bool_t dao__episode_pattern_ok(dm_in const char *pcPat, dm_in const char *pcEpisode)
{
  size_t uLen = 0u;

  if ((NULL == pcPat) || ('\0' == pcPat[0]))
  {
    return DM_TRUE;
  }
  if ((NULL == pcEpisode) || ('\0' == pcEpisode[0]))
  {
    return DM_FALSE;
  }
  uLen = strlen(pcPat);
  if ((uLen > 0u) && ('^' == pcPat[0]))
  {
    pcPat++;
    uLen--;
  }
  if ((uLen > 0u) && ('$' == pcPat[uLen - 1u]))
  {
    uLen--;
  }
  return dao__pat_match_here(pcPat, uLen, pcEpisode, strlen(pcEpisode));
}

/* Bucket A-4: 返工防绕过双关口逻辑已迁至 dao_rework_gate.c（DAO-097） */

/* Bucket A-9: 锁点回改强检 unlock_reason + impact_scope */
static dao_err_code_et dao__check_lock_points(dm_in const dao_call_ctx_st *pstC,
                                              dm_in const char *pcEpisode,
                                              dm_in const char *pcStage,
                                              dm_in const dao_json_st *pstArgs,
                                              dm_out dao_error_st *pstErr)
{
  int iReqRank = 99;
  int iMaxLocked = -1;
  const char *pcLockedStage = NULL;
  size_t uIdx = 0u;

  if ((0u == pstC->pstCfg->stGate.stLockPoints.uLen) || (NULL == pcStage) || ('\0' == pcStage[0]))
  {
    return DAO_ERR_OK;
  }
  iReqRank = dao_stage_rank(pcStage);
  if (iReqRank >= 99)
  {
    return DAO_ERR_OK;
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    int iR = 99;
    if ((DM_FALSE == pstT->bHasFinish) || (NULL == pstT->pcEpisode) ||
        (0 != strcmp(pstT->pcEpisode, pcEpisode)) || (NULL == pstT->pcStage))
    {
      continue;
    }
    if (DM_FALSE == dao__sv_has_str(&pstC->pstCfg->stGate.stLockPoints, pstT->pcStage))
    {
      continue;
    }
    iR = dao_stage_rank(pstT->pcStage);
    if ((iR < 99) && (iR > iMaxLocked))
    {
      iMaxLocked = iR;
      pcLockedStage = pstT->pcStage;
    }
  }
  if ((iMaxLocked >= 0) && (iReqRank < iMaxLocked))
  {
    const char *pcUnlock = dao_arg_opt_str(pstArgs, "unlock_reason");
    const char *pcImpact = dao_arg_opt_str(pstArgs, "impact_scope");
    if ((NULL == pcUnlock) || (dao_utf8_char_count(pcUnlock) < 2u) || (NULL == pcImpact) ||
        (dao_utf8_char_count(pcImpact) < 2u))
    {
      (void)dao_err_set(pstErr, DAO_ERR_GATE,
                        "stage %s is earlier than locked stage %s: unlock_reason and impact_scope "
                        "are required",
                        pcStage, pcLockedStage);
      return DAO_ERR_GATE;
    }
  }
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 卡片/任务摘要序列化
 * ========================================================================== */

dao_json_st *dao_session_card_summary(dm_io dao_call_ctx_st *pstC, dm_in const dao_card_st *pstCard)
{
  const dao_scores_st *pstScores = dao_cctx_scores(pstC);
  const dao_card_score_st *pstSc = dao_scores_find(pstScores, pstCard->pcId);
  dao_json_st *pstObj = dao_json_new_obj();

  dao_jset_str(pstObj, "id", pstCard->pcId);
  dao_jset_str(pstObj, "layer", dao_layer_zh(pstCard->eLayer));
  dao_jset_str(pstObj, "mode", dao_mode_zh(pstCard->eMode));
  dao_jset_str(pstObj, "title", pstCard->pcTitle);
  dao_jset_str(pstObj, "use_when", pstCard->pcUseWhen);
  dao_jset_str(pstObj, "not_when", pstCard->pcNotWhen);
  dao_jset_sv(pstObj, "problem_types", &pstCard->stProblemTypes);
  dao_jset_sv(pstObj, "preconditions", &pstCard->stPreconditions);
  if (pstCard->stGates.uLen > 0u)
  {
    dao_jset_sv(pstObj, "gates", &pstCard->stGates);
  }
  if (DM_TRUE == pstCard->bHasVersion)
  {
    dao_jset_int(pstObj, "version", (int64)pstCard->u32Version);
  }
  dao_jset_str(pstObj, "lifecycle", dao_lifecycle_zh(pstCard->u32Lifecycle));
  dao_jset_str(pstObj, "domain", dao_domain_zh(pstCard->u8Domain));
  if (NULL != pstSc)
  {
    dao_jset_num(pstObj, "score", pstSc->dScore);
    dao_jset_str(pstObj, "state", dao_card_grade_zh(pstSc->eState));
    dao_jset_int(pstObj, "uses", (int64)pstSc->u32Uses);
  }
  return pstObj;
}

static dao_json_st *dao__step_to_json(dm_in const dao_call_ctx_st *pstC,
                                      dm_in const dao_step_st *pstS)
{
  dao_json_st *pstObj = dao_json_new_obj();
  char acTime[32];

  dao_plat_format_local_time(pstS->i64At, acTime, sizeof(acTime));
  dao_jset_str(pstObj, "layer", dao_layer_zh(pstS->eLayer));
  dao_jset_str(pstObj, "time", acTime);
  if (DAO_STEP_SELECTED == pstS->eHow)
  {
    const dao_card_st *pstCard =
        (NULL != pstS->pcCard) ? dao_lib_get(pstC->pstLib, pstS->pcCard) : NULL;
    dao_jset_str(pstObj, "how", "\xe9\x80\x89\xe5\xae\x9a");
    dao_jset_opt_str(pstObj, "card", pstS->pcCard);
    if (DM_TRUE == pstS->bHasVersion)
    {
      dao_jset_int(pstObj, "version", (int64)pstS->u32Version);
    }
    dao_jset_opt_str(pstObj, "reason", pstS->pcReason);
    dao_jset_opt_str(pstObj, "expected", pstS->pcExpected);
    dao_jset_opt_str(pstObj, "auto", pstS->pcAutoBy);
    if (NULL != pstCard)
    {
      dao_jset_str(pstObj, "title", pstCard->pcTitle);
    }
  }
  else if (DAO_STEP_SKIPPED == pstS->eHow)
  {
    dao_jset_str(pstObj, "how", "\xe8\xb7\xb3\xe8\xbf\x87");
    dao_jset_opt_str(pstObj, "reason", pstS->pcReason);
    dao_jset_bool(pstObj, "auto", pstS->bAutoSkip);
  }
  else
  {
    dao_jset_str(pstObj, "how", "\xe6\x97\xa0\xe5\x8d\xa1\xe6\x89\xa7\xe8\xa1\x8c");
    dao_jset_opt_str(pstObj, "approval", pstS->pcApproval);
  }
  return pstObj;
}

void dao_session_attach_delivery(dm_in const dao_call_ctx_st *pstC,
                                 dm_in const dao_state_st *pstState,
                                 dm_in const dao_task_st *pstTask,
                                 dm_in const dao_finish_gates_st *pstGates,
                                 dm_io dao_json_st *pstOutObj)
{
  const dao_review_st *pstLatestRev = NULL;
  dao_sv_st stBlockers;
  dao_sb_st stReceipt;
  dao_sb_st stRevTok;
  const char *pcStatus = NULL;
  const char *pcAch = NULL;
  const char *pcTier = NULL;
  bool_t bPendingJudg = DM_FALSE;
  size_t uIdx = 0u;

  if ((NULL == pstC) || (NULL == pstTask) || (NULL == pstOutObj))
  {
    return;
  }
  if (NULL == pstState)
  {
    pstState = pstC->pstState;
  }
  dao_sv_init(&stBlockers);
  dao_sb_init(&stReceipt);
  dao_sb_init(&stRevTok);

  if (NULL != pstState)
  {
    for (uIdx = 0u; uIdx < pstState->uReviewsLen; uIdx++)
    {
      const dao_review_st *pstR = &pstState->pstReviews[uIdx];
      if ((NULL != pstR->pcTask) && (0 == strcmp(pstR->pcTask, pstTask->pcId)))
      {
        if ((NULL == pstLatestRev) || (pstR->i64At >= pstLatestRev->i64At))
        {
          pstLatestRev = pstR;
        }
      }
    }
  }

  pcStatus = dao_session_phase_zh(pstC, pstTask);
  if ((DM_TRUE == pstTask->bHasBackfill) && (NULL != pstTask->stBackfill.pcAchieved) &&
      ('\0' != pstTask->stBackfill.pcAchieved[0]))
  {
    pcAch = pstTask->stBackfill.pcAchieved;
  }
  if ((DM_TRUE == pstTask->bHasFinish) && (NULL != pstTask->stFinish.pcTier) &&
      ('\0' != pstTask->stFinish.pcTier[0]))
  {
    pcTier = pstTask->stFinish.pcTier;
  }
  else if ((NULL != pstGates) && ('\0' != pstGates->acTier[0]))
  {
    pcTier = pstGates->acTier;
  }

  if (NULL == pstLatestRev)
  {
    (void)dao_sb_append(&stRevTok, "none");
  }
  else if (DM_TRUE == pstLatestRev->bPass)
  {
    (void)dao_sb_append(&stRevTok, (NULL != pstLatestRev->pcId) ? pstLatestRev->pcId : "PASS");
  }
  else
  {
    (void)dao_sb_appendf(&stRevTok, "REJECTED:%s",
                         (NULL != pstLatestRev->pcId) ? pstLatestRev->pcId : "unknown");
  }

  (void)dao_sb_appendf(&stReceipt, "task=%s | status=%s | achieved=%s | tier=%s | review=%s",
                       (NULL != pstTask->pcId) ? pstTask->pcId : "",
                       (NULL != pcStatus) ? pcStatus : "", (NULL != pcAch) ? pcAch : "none",
                       (NULL != pcTier) ? pcTier : "none",
                       (NULL != stRevTok.pcData) ? stRevTok.pcData : "none");

  if (DM_FALSE == pstTask->bHasFinish)
  {
    (void)dao_sv_push(&stBlockers, "not_finished");
  }
  if (NULL != pstTask->pcAbandoned)
  {
    (void)dao_sv_push(&stBlockers, "abandoned");
  }
  if ((NULL != pcTier) && (0 == dao_strcasecmp(pcTier, "L3-script")))
  {
    (void)dao_sv_push(&stBlockers, "l3_script_only");
  }
  if ((NULL != pcAch) &&
      ((0 == strcmp(pcAch, "\xe9\x83\xa8\xe5\x88\x86")) ||
       (0 == strcmp(pcAch, "\xe6\xb2\xa1\xe8\xbe\xbe\xe5\x88\xb0"))))
  {
    (void)dao_sv_push(&stBlockers, "incomplete_achieved");
  }
  if (DAO_PEND_NONE != pstTask->stPending.eKind)
  {
    bPendingJudg = DM_TRUE;
  }
  else if (NULL != pstState)
  {
    for (uIdx = 0u; uIdx < pstState->uJudgsLen; uIdx++)
    {
      const dao_judgment_st *pstJ = &pstState->pstJudgs[uIdx];
      if ((NULL != pstJ->pcTask) && (0 == strcmp(pstJ->pcTask, pstTask->pcId)) &&
          (0u == pstJ->uResLen) && (DM_FALSE == dao_review_judg_moot(pstState, pstJ)))
      {
        bPendingJudg = DM_TRUE;
        break;
      }
    }
  }
  if (DM_TRUE == bPendingJudg)
  {
    (void)dao_sv_push(&stBlockers, "pending_judgment");
  }
  if (NULL != pstLatestRev)
  {
    if (DM_FALSE == pstLatestRev->bPass)
    {
      (void)dao_sv_push(&stBlockers, "review_rejected");
    }
  }
  else if ((NULL != pstTask->pcStage) &&
           (DM_TRUE == dao__stage_in_list(&pstC->pstCfg->stGate.stRequireReviewStages,
                                          pstTask->pcStage)))
  {
    (void)dao_sv_push(&stBlockers, "missing_review");
  }

  dao_jset_str(pstOutObj, "delivery_receipt", (NULL != stReceipt.pcData) ? stReceipt.pcData : "");
  dao_jset_bool(pstOutObj, "deliverable", (0u == stBlockers.uLen) ? DM_TRUE : DM_FALSE);
  dao_jset_sv(pstOutObj, "delivery_blockers", &stBlockers);

  dao_sb_free(&stRevTok);
  dao_sb_free(&stReceipt);
  dao_sv_free(&stBlockers);
  return;
}

dao_json_st *dao_session_marks_to_json(dm_in const dao_card_marks_st *pstMarks, dm_in size_t uLen)
{
  dao_json_st *pstObj = dao_json_new_obj();
  size_t uIdx = 0u;

  if (NULL == pstMarks)
  {
    return pstObj;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    dao_json_st *pstArr = NULL;
    size_t uJ = 0u;
    if ((NULL == pstMarks[uIdx].pcCardId) || ('\0' == pstMarks[uIdx].pcCardId[0]))
    {
      continue;
    }
    pstArr = dao_json_new_arr();
    for (uJ = 0u; uJ < pstMarks[uIdx].uLen; uJ++)
    {
      (void)dao_json_arr_push(pstArr, dao_json_new_int((int64)pstMarks[uIdx].puItems[uJ]));
    }
    (void)dao_json_obj_set(pstObj, pstMarks[uIdx].pcCardId, pstArr);
  }
  return pstObj;
}

dao_json_st *dao_session_task_json(dm_io dao_call_ctx_st *pstC, dm_in const dao_task_st *pstTask)
{
  dao_json_st *pstObj = dao_json_new_obj();
  dao_json_st *pstChain = dao_json_new_arr();
  dao_json_st *pstSide = dao_json_new_arr();
  char acStarted[32];
  size_t uIdx = 0u;

  dao_plat_format_local_time(pstTask->i64Started, acStarted, sizeof(acStarted));
  dao_jset_str(pstObj, "task", pstTask->pcId);
  dao_jset_str(pstObj, "status", dao_session_phase_zh(pstC, pstTask));
  dao_jset_str(pstObj, "episode", pstTask->pcEpisode);
  dao_jset_str(pstObj, "subtask", pstTask->pcSubtask);
  dao_jset_str(pstObj, "goal", pstTask->pcGoal);
  dao_jset_opt_str(pstObj, "stage", pstTask->pcStage);
  dao_jset_str(pstObj, "kind",
               (DAO_TASK_INNOVATIVE == pstTask->eKind) ? "\xe5\x88\x9b\xe6\x96\xb0"
                                                       : "\xe5\x9b\xba\xe5\xae\x9a");
  dao_jset_str(pstObj, "flow",
               (DAO_FLOW_BOTTOM_UP == pstTask->eFlow) ? "\xe5\xbe\x80\xe4\xb8\x8a\xe5\xb8\xa6"
                                                      : "\xe9\x80\x90\xe5\xb1\x82");
  dao_jset_str(pstObj, "domain", pstTask->pcDomain);
  dao_jset_str(pstObj, "post", pstTask->pcPost);
  dao_jset_bool(pstObj, "try_new", pstTask->bTryNew);
  dao_jset_str(pstObj, "started", acStarted);
  dao_jset_int(pstObj, "voided", (int64)pstTask->uVoidedLen);
  dao_jset_opt_str(pstObj, "waiting", pstTask->pcWaiting);
  dao_jset_opt_str(pstObj, "rework_of", pstTask->pcReworkOf);
  if ((NULL != pstTask->pcEscalationRef) && ('\0' != pstTask->pcEscalationRef[0]))
  {
    dao_jset_str(pstObj, "escalation_ref", pstTask->pcEscalationRef);
  }
  dao_jset_opt_str(pstObj, "abandoned", pstTask->pcAbandoned);
  if ((NULL != pstTask->pcScale) && ('\0' != pstTask->pcScale[0]))
  {
    dao_jset_str(pstObj, "scale", pstTask->pcScale);
  }
  if ((NULL != pstTask->pcParentTask) && ('\0' != pstTask->pcParentTask[0]))
  {
    dao_jset_str(pstObj, "parent_task", pstTask->pcParentTask);
  }
  if ((NULL != pstTask->pcExpectedScale) && ('\0' != pstTask->pcExpectedScale[0]))
  {
    dao_jset_str(pstObj, "expected_scale", pstTask->pcExpectedScale);
  }
  if ((NULL != pstTask->pcScaleOverrideRef) && ('\0' != pstTask->pcScaleOverrideRef[0]))
  {
    dao_jset_str(pstObj, "scale_override_ref", pstTask->pcScaleOverrideRef);
  }
  if (DM_TRUE == pstTask->bScaleDowngrade)
  {
    char acAlert[256];
    const char *pcFrom = (NULL != pstTask->pcScaleDowngradeFrom) ? pstTask->pcScaleDowngradeFrom
                                                                 : "unknown";
    const char *pcTo = ((NULL != pstTask->pcScale) && ('\0' != pstTask->pcScale[0]))
                           ? pstTask->pcScale
                           : "medium";
    const char *pcRef = (NULL != pstTask->pcScaleOverrideRef) ? pstTask->pcScaleOverrideRef
                                                              : "none";
    const char *pcSrc = (NULL != pstTask->pcScaleDowngradeSource) ? pstTask->pcScaleDowngradeSource
                                                                  : "unknown";
    dao_jset_bool(pstObj, "scale_downgrade", DM_TRUE);
    dao_jset_str(pstObj, "scale_downgrade_from", pcFrom);
    dao_jset_str(pstObj, "scale_downgrade_source", pcSrc);
    (void)snprintf(acAlert, sizeof(acAlert), "[SCALE_DOWNGRADE] %s->%s via %s (source=%s)", pcFrom,
                   pcTo, pcRef, pcSrc);
    dao_jset_str(pstObj, "scale_downgrade_alert", acAlert);
  }
  if ((NULL != pstTask->pcBriefDesign) && ('\0' != pstTask->pcBriefDesign[0]))
  {
    dao_jset_str(pstObj, "brief_design", pstTask->pcBriefDesign);
  }
  if (pstTask->stDesignArtifacts.uLen > 0u)
  {
    dao_jset_sv(pstObj, "design_artifacts", &pstTask->stDesignArtifacts);
  }
  if (DM_TRUE == pstTask->bHandover)
  {
    dao_jset_bool(pstObj, "handover", DM_TRUE);
  }
  dao_jset_sv(pstObj, "notices", &pstTask->stNotices);

  if (pstTask->stUsage.u32CompactCount >= 1u)
  {
    dao_jset_bool(pstObj, "overweight", DM_TRUE);
    dao_jset_str(pstObj, "context_warning", "OVERWEIGHT");
  }
  else
  {
    dao_jset_bool(pstObj, "overweight", DM_FALSE);
  }
  dao_jset_int(pstObj, "current_context", (int64)pstTask->stUsage.u64CurrentContext);
  dao_jset_int(pstObj, "peak_context", (int64)pstTask->stUsage.u64PeakContext);
  dao_jset_int(pstObj, "compact_count", (int64)pstTask->stUsage.u32CompactCount);
  dao_jset_int(pstObj, "turns", (int64)pstTask->stUsage.u32Turns);
  dao_jset_str(pstObj, "context_zone",
               dao_probe_zone_str(dao_probe_eval_zone(pstTask->stUsage.u32CompactCount,
                                                      pstTask->stUsage.u64PeakContext,
                                                      &pstC->pstCfg->stCtxHealth)));
  {
    const char *pcTMod = ((NULL != pstTask->pcModel) && ('\0' != pstTask->pcModel[0]))
                             ? pstTask->pcModel
                             : pstTask->stUsage.acModel;
    if (DM_TRUE == dao_probe_pre_compact_warn_for(pstTask->stUsage.u64CurrentContext, pcTMod,
                                                  &pstC->pstCfg->stCtxHealth))
    {
      dao_jset_str(pstObj, "pre_compact_alert", "PRE_COMPACT_SYNC_ADVISED");
    }
  }
  if ('\0' != pstTask->stUsage.acSessionId[0])
  {
    dao_jset_str(pstObj, "session_id", pstTask->stUsage.acSessionId);
  }
  for (uIdx = 0u; uIdx < pstTask->uStepsLen; uIdx++)
  {
    (void)dao_json_arr_push(pstChain, dao__step_to_json(pstC, &pstTask->pstSteps[uIdx]));
  }
  for (uIdx = 0u; uIdx < pstTask->uSideLen; uIdx++)
  {
    (void)dao_json_arr_push(pstSide, dao__step_to_json(pstC, &pstTask->pstSide[uIdx]));
  }
  (void)dao_json_obj_set(pstObj, "chain", pstChain);
  (void)dao_json_obj_set(pstObj, "side", pstSide);
  if ((DM_TRUE == pstTask->bHasBackfill) && (pstTask->stBackfill.uNotAppLen > 0u))
  {
    (void)dao_json_obj_set(pstObj, "not_applicable",
                           dao_session_marks_to_json(pstTask->stBackfill.pstNotApp,
                                                     pstTask->stBackfill.uNotAppLen));
  }
  if (DM_TRUE == pstTask->bHasFinish)
  {
    char acFin[32];
    dao_plat_format_local_time(pstTask->stFinish.i64At, acFin, sizeof(acFin));
    dao_jset_str(pstObj, "finished", acFin);
    dao_jset_opt_str(pstObj, "coverage", pstTask->stFinish.pcCoverage);
    dao_jset_opt_str(pstObj, "tier", pstTask->stFinish.pcTier);
    dao_jset_opt_str(pstObj, "doubles", pstTask->stFinish.pcDoubles);
  }
  dao_session_attach_delivery(pstC, pstC->pstState, pstTask, NULL, pstObj);
  return pstObj;
}

/* ==========================================================================
 * 沿用/返工链复制落账
 * ========================================================================== */

dao_err_code_et dao_sess_validate_copy_chain(dm_in const dao_call_ctx_st *pstC,
                                             dm_in const dao_copy_chain_req_st *pstReq,
                                             dm_out dao_error_st *pstErr)
{
  size_t uIdx = 0u;
  size_t uSelectable = 0u;

  if ((NULL == pstReq) || (NULL == pstReq->pstFrom))
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "missing source task to reuse");
  }
  for (uIdx = 0u; uIdx < pstReq->pstFrom->uStepsLen; uIdx++)
  {
    const dao_step_st *pstS = &pstReq->pstFrom->pstSteps[uIdx];
    if (DAO_STEP_NOCARD == pstS->eHow)
    {
      if (DM_TRUE == pstReq->bRework)
      {
        continue;
      }
      return dao_err_set(pstErr, DAO_ERR_GATE, "cannot reuse task with nocard step");
    }
    if (DAO_STEP_SELECTED == pstS->eHow)
    {
      const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, pstS->pcCard);
      dao_err_code_et eStopRc = DAO_ERR_OK;
      if ((NULL == pstCard) || (DM_FALSE == dao_card_selectable(pstCard)))
      {
        return dao_err_set(pstErr, DAO_ERR_GATE, "card %s is no longer selectable",
                           (NULL != pstS->pcCard) ? pstS->pcCard : "");
      }
      eStopRc = dao_gate_check_stop_work(pstC, pstCard, pstErr);
      if (DAO_ERR_OK != eStopRc)
      {
        return eStopRc;
      }
      uSelectable++;
    }
  }
  for (uIdx = 0u; uIdx < pstReq->pstFrom->uSideLen; uIdx++)
  {
    const dao_step_st *pstS = &pstReq->pstFrom->pstSide[uIdx];
    const dao_card_st *pstCard =
        (NULL != pstS->pcCard) ? dao_lib_get(pstC->pstLib, pstS->pcCard) : NULL;
    if ((NULL != pstCard) && (DM_TRUE == dao_card_selectable(pstCard)))
    {
      dao_err_code_et eStopRc = dao_gate_check_stop_work(pstC, pstCard, pstErr);
      if (DAO_ERR_OK != eStopRc)
      {
        return eStopRc;
      }
    }
  }
  if (0u == uSelectable)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "reused chain contains no selectable cards");
  }
  return DAO_ERR_OK;
}

dao_err_code_et dao_sess_emit_copied_chain(dm_io dao_call_ctx_st *pstC,
                                           dm_in const dao_copy_chain_req_st *pstReq,
                                           dm_out dao_sv_st *pstOutCards,
                                           dm_out dao_error_st *pstErr)
{
  dao_json_st *pstSteps = NULL;
  dao_json_st *pstReused = NULL;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sv_init(pstOutCards);
  eRc = dao_sess_validate_copy_chain(pstC, pstReq, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstSteps = dao_json_new_arr();
  pstReused = dao_json_new_obj();
  for (uIdx = 0u; uIdx < pstReq->pstFrom->uStepsLen; uIdx++)
  {
    const dao_step_st *pstS = &pstReq->pstFrom->pstSteps[uIdx];
    dao_json_st *pstItem = NULL;
    if (DAO_STEP_NOCARD == pstS->eHow)
    {
      continue;
    }
    if (DAO_STEP_SKIPPED == pstS->eHow)
    {
      pstItem = dao_json_new_obj();
      dao_jset_str(pstItem, "layer", dao_layer_zh(pstS->eLayer));
      dao_jset_str(pstItem, "how", "\xe8\xb7\xb3\xe8\xbf\x87");
      dao_jset_str(pstItem, "reason", (NULL != pstS->pcReason) ? pstS->pcReason : pstReq->pcReason);
      dao_jset_bool(pstItem, "auto", pstS->bAutoSkip);
      dao_jset_str(pstItem, "reused_from", pstReq->pstFrom->pcId);
      (void)dao_json_arr_push(pstSteps, pstItem);
      continue;
    }
    if (DAO_STEP_SELECTED == pstS->eHow)
    {
      const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, pstS->pcCard);
      pstItem = dao_json_new_obj();
      dao_jset_str(pstItem, "layer", dao_layer_zh(pstS->eLayer));
      dao_jset_str(pstItem, "how", "\xe9\x80\x89\xe5\xae\x9a");
      dao_jset_str(pstItem, "card", pstCard->pcId);
      if (DM_TRUE == pstCard->bHasVersion)
      {
        dao_jset_int(pstItem, "version", (int64)pstCard->u32Version);
      }
      dao_jset_str(pstItem, "reason", pstReq->pcReason);
      dao_jset_opt_str(pstItem, "expected", pstS->pcExpected);
      dao_jset_opt_str(pstItem, "auto", pstS->pcAutoBy);
      dao_jset_str(pstItem, "reused_from", pstReq->pstFrom->pcId);
      dao_jset_int(pstItem, "items", (int64)dao_sess_card_real_items(pstCard));
      (void)dao_json_arr_push(pstSteps, pstItem);
      (void)dao_sv_push(pstOutCards, pstCard->pcId);
    }
  }
  dao_jset_str(pstReused, "from_task", pstReq->pstFrom->pcId);
  dao_jset_str(pstReused, "reason", pstReq->pcReason);
  dao_jset_bool(pstReused, "rework", pstReq->bRework);
  (void)dao_json_obj_set(pstReused, "steps", pstSteps);
  eRc = dao_cctx_emit(pstC, "reused", pstReq->pcTaskId, pstReused, pstErr);
  dao_json_free(pstReused);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  for (uIdx = 0u; uIdx < pstReq->pstFrom->uSideLen; uIdx++)
  {
    const dao_step_st *pstS = &pstReq->pstFrom->pstSide[uIdx];
    const dao_card_st *pstCard =
        (NULL != pstS->pcCard) ? dao_lib_get(pstC->pstLib, pstS->pcCard) : NULL;
    dao_json_st *pstSideEv = NULL;
    if ((NULL == pstCard) || (DM_FALSE == dao_card_selectable(pstCard)))
    {
      continue;
    }
    eRc = dao_gate_check_stop_work(pstC, pstCard, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    pstSideEv = dao_json_new_obj();
    dao_jset_str(pstSideEv, "layer", dao_layer_zh(pstS->eLayer));
    dao_jset_str(pstSideEv, "how", "\xe9\x80\x89\xe5\xae\x9a");
    dao_jset_str(pstSideEv, "card", pstCard->pcId);
    dao_jset_str(pstSideEv, "reason", pstReq->pcReason);
    dao_jset_bool(pstSideEv, "side", DM_TRUE);
    eRc = dao_cctx_emit(pstC, "selected", pstReq->pcTaskId, pstSideEv, pstErr);
    dao_json_free(pstSideEv);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    (void)dao_sv_push(pstOutCards, pstCard->pcId);
  }
  return DAO_ERR_OK;
}

/* ==========================================================================
 * 公开工具：start_task / mark_try_new / search / view / compare / preview / usage / status
 * ========================================================================== */

static dao_err_code_et dao__parse_task_kind(dm_in const char *pcStr, dm_out dao_task_kind_et *peOut,
                                            dm_out dao_error_st *pstErr)
{
  if ((0 == strcmp(pcStr, "\xe5\x9b\xba\xe5\xae\x9a")) || (0 == dao_strcasecmp(pcStr, "fixed")))
  {
    *peOut = DAO_TASK_FIXED;
    return DAO_ERR_OK;
  }
  if ((0 == strcmp(pcStr, "\xe5\x88\x9b\xe6\x96\xb0")) ||
      (0 == strcmp(pcStr, "\xe5\x88\x9b\xe6\x84\x8f")) ||
      (0 == dao_strcasecmp(pcStr, "innovative")))
  {
    *peOut = DAO_TASK_INNOVATIVE;
    return DAO_ERR_OK;
  }
  return dao_err_set(pstErr, DAO_ERR_ARGS, "kind must be 固定 or 创新 (got: %s)", pcStr);
}

static dao_err_code_et dao__check_prev_open_task(dm_in const dao_call_ctx_st *pstC,
                                                 dm_in const char *pcEpisode,
                                                 dm_out dao_error_st *pstErr)
{
  size_t uIdx = 0u;

  if ((DAO_ROLE_POST != pstC->pstActor->eRole) && (DAO_ROLE_QC != pstC->pstActor->eRole))
  {
    return DAO_ERR_OK;
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    if ((DM_TRUE == dao_state_task_is_open(pstT)) && (DM_FALSE == pstT->bHasBackfill) &&
        (DAO_PEND_NONE == pstT->stPending.eKind) && (NULL == pstT->pcWaiting) &&
        (NULL != pstT->pcPost) && (NULL != pstC->pstActor->pcName) &&
        (0 == strcmp(pstT->pcPost, pstC->pstActor->pcName)) && (NULL != pstT->pcEpisode) &&
        (0 == strcmp(pstT->pcEpisode, pcEpisode)))
    {
      return dao_err_set(pstErr, DAO_ERR_GATE,
                         "previous task %s (%s) in episode %s is not backfilled yet", pstT->pcId,
                         pstT->pcSubtask, pcEpisode);
    }
  }
  return DAO_ERR_OK;
}

typedef struct dao__start_meta
{
  dao_task_kind_et eKind;
  dao_flow_mode_et eFlow;
  const char *pcScale;
  bool_t bHasScaleArg;
  const char *pcWorkClass;
  const char *pcActorTier;
  const char *pcParentTask;
  const char *pcExpectedScale;
  const char *pcScaleOverrideRef;
  bool_t bScaleDowngrade;
  const char *pcScaleDowngradeFrom;
  const char *pcScaleDowngradeSource;
  const char *pcLane;
  bool_t bHasLaneArg;
  const char *pcDesignReviewRef;
  const char *pcBriefDesign;
  dao_sv_st stDesignArtifacts;
  dao_sv_st stGateNotices;
  const char *pcEscalationRef;
  dao_rework_eval_st stReworkEval;
  bool_t bHandover;
  bool_t bHasPreProbe;
  dao_probe_res_st stPreProbe;
} dao__start_meta_st;

static dao_err_code_et dao__parse_lane(dm_in const dao_json_st *pstArgs,
                                       dm_out const char **ppcOutNorm, dm_out bool_t *pbHasArg,
                                       dm_out dao_error_st *pstErr)
{
  const dao_json_st *pstNode = dao_json_obj_get(pstArgs, "lane");

  *ppcOutNorm = "standard";
  *pbHasArg = DM_FALSE;
  if ((NULL == pstNode) || (DAO_JSON_NULL == pstNode->eType))
  {
    return DAO_ERR_OK;
  }
  *pbHasArg = DM_TRUE;
  if (DAO_JSON_STR != pstNode->eType)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "lane must be a string (standard|light)");
  }
  if (0 == dao_strcasecmp(pstNode->u.pcStr, "standard"))
  {
    *ppcOutNorm = "standard";
    return DAO_ERR_OK;
  }
  if (0 == dao_strcasecmp(pstNode->u.pcStr, "light"))
  {
    *ppcOutNorm = "light";
    return DAO_ERR_OK;
  }
  return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid lane '%s' (must be standard or light)",
                     pstNode->u.pcStr);
}

static dao_err_code_et dao__parse_scale_key(dm_in const dao_json_st *pstArgs,
                                            dm_in const char *pcKey, dm_in const char *pcDefault,
                                            dm_out const char **ppcOutNorm,
                                            dm_out bool_t *pbHasArg, dm_out dao_error_st *pstErr)
{
  const dao_json_st *pstNode = dao_json_obj_get(pstArgs, pcKey);

  *ppcOutNorm = pcDefault;
  *pbHasArg = DM_FALSE;
  if ((NULL == pstNode) || (DAO_JSON_NULL == pstNode->eType))
  {
    return DAO_ERR_OK;
  }
  *pbHasArg = DM_TRUE;
  if (DAO_JSON_STR != pstNode->eType)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "%s must be a string (small|medium|large)", pcKey);
  }
  if (0 == dao_strcasecmp(pstNode->u.pcStr, "small"))
  {
    *ppcOutNorm = "small";
    return DAO_ERR_OK;
  }
  if (0 == dao_strcasecmp(pstNode->u.pcStr, "medium"))
  {
    *ppcOutNorm = "medium";
    return DAO_ERR_OK;
  }
  if (0 == dao_strcasecmp(pstNode->u.pcStr, "large"))
  {
    *ppcOutNorm = "large";
    return DAO_ERR_OK;
  }
  return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid %s '%s' (must be small, medium, or large)",
                     pcKey, pstNode->u.pcStr);
}

static dao_err_code_et dao__parse_scale(dm_in const dao_json_st *pstArgs,
                                        dm_out const char **ppcOutNorm,
                                        dm_out bool_t *pbHasArg, dm_out dao_error_st *pstErr)
{
  return dao__parse_scale_key(pstArgs, "scale", "medium", ppcOutNorm, pbHasArg, pstErr);
}

static int dao__scale_rank(dm_in const char *pcScale)
{
  if ((NULL == pcScale) || ('\0' == pcScale[0]))
  {
    return 2; /* 历史缺省即 medium */
  }
  if (0 == dao_strcasecmp(pcScale, "small"))
  {
    return 1;
  }
  if (0 == dao_strcasecmp(pcScale, "large"))
  {
    return 3;
  }
  return 2; /* medium */
}

static const char *dao__scale_name(dm_in int iRank)
{
  if (iRank <= 1)
  {
    return "small";
  }
  if (iRank >= 3)
  {
    return "large";
  }
  return "medium";
}

static dao_err_code_et dao__parse_work_class_arg(dm_in const dao_json_st *pstArgs,
                                                 dm_out const char **ppcOutNorm,
                                                 dm_out dao_error_st *pstErr)
{
  const dao_json_st *pstNode = dao_json_obj_get(pstArgs, "work_class");

  *ppcOutNorm = NULL;
  if ((NULL == pstNode) || (DAO_JSON_NULL == pstNode->eType))
  {
    return DAO_ERR_OK;
  }
  if (DAO_JSON_STR != pstNode->eType)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "work_class must be a string (coding|readonly|closure|rc_cut|p0_hotfix)");
  }
  if (0 == dao_strcasecmp(pstNode->u.pcStr, "coding"))
  {
    *ppcOutNorm = "coding";
    return DAO_ERR_OK;
  }
  if (0 == dao_strcasecmp(pstNode->u.pcStr, "readonly"))
  {
    *ppcOutNorm = "readonly";
    return DAO_ERR_OK;
  }
  if (0 == dao_strcasecmp(pstNode->u.pcStr, "closure"))
  {
    *ppcOutNorm = "closure";
    return DAO_ERR_OK;
  }
  if (0 == dao_strcasecmp(pstNode->u.pcStr, "rc_cut"))
  {
    *ppcOutNorm = "rc_cut";
    return DAO_ERR_OK;
  }
  if (0 == dao_strcasecmp(pstNode->u.pcStr, "p0_hotfix"))
  {
    *ppcOutNorm = "p0_hotfix";
    return DAO_ERR_OK;
  }
  return dao_err_set(
      pstErr, DAO_ERR_ARGS,
      "invalid work_class '%s' (must be coding, readonly, closure, rc_cut, or p0_hotfix)",
      pstNode->u.pcStr);
}

static dao_err_code_et dao__parse_actor_tier_arg(dm_in const dao_json_st *pstArgs,
                                                 dm_out const char **ppcOutNorm,
                                                 dm_out dao_error_st *pstErr)
{
  const dao_json_st *pstNode = dao_json_obj_get(pstArgs, "actor_tier");

  *ppcOutNorm = NULL;
  if ((NULL == pstNode) || (DAO_JSON_NULL == pstNode->eType))
  {
    return DAO_ERR_OK;
  }
  if (DAO_JSON_STR != pstNode->eType)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "actor_tier must be a string (director|foreman|worker)");
  }
  if (0 == dao_strcasecmp(pstNode->u.pcStr, "director"))
  {
    *ppcOutNorm = "director";
    return DAO_ERR_OK;
  }
  if (0 == dao_strcasecmp(pstNode->u.pcStr, "foreman"))
  {
    *ppcOutNorm = "foreman";
    return DAO_ERR_OK;
  }
  if (0 == dao_strcasecmp(pstNode->u.pcStr, "worker"))
  {
    *ppcOutNorm = "worker";
    return DAO_ERR_OK;
  }
  return dao_err_set(pstErr, DAO_ERR_ARGS,
                     "invalid actor_tier '%s' (must be director, foreman, or worker)",
                     pstNode->u.pcStr);
}

static bool_t dao__is_id_token_ch(dm_in unsigned char u8Ch)
{
  return (((u8Ch >= 'a') && (u8Ch <= 'z')) || ((u8Ch >= 'A') && (u8Ch <= 'Z')) ||
          ((u8Ch >= '0') && (u8Ch <= '9')) || ('_' == u8Ch) || ('-' == u8Ch) || ('.' == u8Ch))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__contains_exact_id_token(dm_in const char *pcHaystack,
                                           dm_in const char *pcToken)
{
  size_t uTokLen = 0u;
  const char *pcCur = NULL;

  if ((NULL == pcHaystack) || (NULL == pcToken) || ('\0' == pcToken[0]))
  {
    return DM_FALSE;
  }
  uTokLen = strlen(pcToken);
  pcCur = pcHaystack;
  for (;;)
  {
    const char *pcHit = strstr(pcCur, pcToken);
    bool_t bLeftOk = DM_FALSE;
    bool_t bRightOk = DM_FALSE;

    if (NULL == pcHit)
    {
      return DM_FALSE;
    }
    bLeftOk = ((pcHit == pcHaystack) ||
               (DM_FALSE == dao__is_id_token_ch((unsigned char)pcHit[-1])))
                  ? DM_TRUE
                  : DM_FALSE;
    bRightOk = (('\0' == pcHit[uTokLen]) ||
                (DM_FALSE == dao__is_id_token_ch((unsigned char)pcHit[uTokLen])))
                   ? DM_TRUE
                   : DM_FALSE;
    if ((DM_TRUE == bLeftOk) && (DM_TRUE == bRightOk))
    {
      return DM_TRUE;
    }
    pcCur = pcHit + 1;
  }
}

static dao_err_code_et dao__validate_scale_override_ref(dm_in const dao_call_ctx_st *pstC,
                                                        dm_in const char *pcRef,
                                                        dm_in const char *pcEp,
                                                        dm_in const char *pcRefSource,
                                                        dm_in const char *pcRefTarget,
                                                        dm_out dao_error_st *pstErr)
{
  const dao_settled_st *pstS = NULL;
  bool_t bHasMarker = DM_FALSE;
  bool_t bHasTarget = DM_FALSE;

  (void)pcRefSource;
  pstS = dao_state_find_settled(pstC->pstState, pcRef);
  if (NULL == pstS)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "SCALE_OVERRIDE_REF_INVALID: settled decision '%s' not found", pcRef);
  }
  if ((NULL != pstS->pcRevoked) && ('\0' != pstS->pcRevoked[0]))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "SCALE_OVERRIDE_REF_INVALID: settled decision '%s' has been revoked", pcRef);
  }
  if ((NULL == pstS->pcScope) || (0 != strcmp(pstS->pcScope, "\xe6\x9c\xac\xe6\x9c\x9f")) ||
      (DM_FALSE == dao_settled_covers(pstS, pcEp)))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "SCALE_OVERRIDE_REF_INVALID: settled decision '%s' must have "
                       "scope=\xe6\x9c\xac\xe6\x9c\x9f covering episode '%s'",
                       pcRef, (NULL != pcEp) ? pcEp : "");
  }
  if ((DM_FALSE == pstS->bHasActor) ||
      ((DAO_ROLE_DIRECTOR != pstS->stActor.eRole) && (DAO_ROLE_USER != pstS->stActor.eRole)))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "SCALE_OVERRIDE_REF_FORBIDDEN: settled '%s' must be issued by director or "
                       "user, not %s",
                       pcRef,
                       (DM_TRUE == pstS->bHasActor) ? dao_role_zh(pstS->stActor.eRole) : "unknown");
  }
  if (NULL != pstS->pcContent)
  {
    if (NULL != strstr(pstS->pcContent, "[SCALE_OVERRIDE=GRANTED]"))
    {
      bHasMarker = DM_TRUE;
    }
    if ((NULL != pcRefTarget) && ('\0' != pcRefTarget[0]) &&
        (DM_TRUE == dao__contains_exact_id_token(pstS->pcContent, pcRefTarget)))
    {
      bHasTarget = DM_TRUE;
    }
  }
  if ((DM_FALSE == bHasMarker) || (DM_FALSE == bHasTarget))
  {
    (void)dao_err_set(
        pstErr, DAO_ERR_GATE,
        "SCALE_OVERRIDE_REF_UNBOUND: settled '%s' content must contain exact marker "
        "[SCALE_OVERRIDE=GRANTED] and exact target '%s' (quote is never scanned)",
        pcRef, (NULL != pcRefTarget) ? pcRefTarget : "");
    dao_err_set_hint(
        pstErr,
        "judge whether director/user explicitly authorized scale downgrade for this target; if "
        "YES, record dao settled (scope=\xe6\x9c\xac\xe6\x9c\x9f) with exact tag "
        "[SCALE_OVERRIDE=GRANTED] and target ID in content (never tag denied/policy-only text)");
    return DAO_ERR_GATE;
  }
  return DAO_ERR_OK;
}

static dao_err_code_et dao__check_scale_downgrade_gate(dm_in const dao_call_ctx_st *pstC,
                                                       dm_in const dao_json_st *pstArgs,
                                                       dm_in const char *pcEp,
                                                       dm_in const char *pcStage,
                                                       dm_in const char *pcSub,
                                                       dm_in const dao_task_st *pstReworkFrom,
                                                       dm_io dao__start_meta_st *pstMeta,
                                                       dm_out dao_error_st *pstErr)
{
  const char *pcExpected = NULL;
  bool_t bHasExpected = DM_FALSE;
  const char *pcParentId = dao_arg_opt_str(pstArgs, "parent_task");
  const char *pcOverrideRef = dao_arg_opt_str(pstArgs, "scale_override_ref");
  const dao_task_st *pstParentTask = NULL;
  char *pcExtractedStage = NULL;
  const char *pcEffStage = pcStage;
  bool_t bStageGated = DM_FALSE;
  int iRefRank = 0;
  const char *pcRefSource = NULL;
  const char *pcRefTarget = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  eRc = dao__parse_scale_key(pstArgs, "expected_scale", NULL, &pcExpected, &bHasExpected, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstMeta->pcExpectedScale = pcExpected;
  if ((NULL != pcParentId) && ('\0' != pcParentId[0]))
  {
    pstParentTask = dao_state_find_task(pstC->pstState, pcParentId);
    if (NULL == pstParentTask)
    {
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "parent_task not found: %s", pcParentId);
    }
    pstMeta->pcParentTask = pcParentId;
  }

  if ((NULL == pcEffStage) || ('\0' == pcEffStage[0]))
  {
    const char *pcGoalStr = dao_arg_opt_str(pstArgs, "goal");
    pcExtractedStage = dao_st_extract_stage(pcSub);
    if (NULL == pcExtractedStage)
    {
      pcExtractedStage = dao_st_extract_stage(pcGoalStr);
    }
    pcEffStage = pcExtractedStage;
  }
  bStageGated = dao__stage_in_list(&pstC->pstCfg->stGate.stRequireArtifactsStages, pcEffStage);
  dao_mem_free(pcExtractedStage);

  /* 按优先级计算基准最高体量（高 rank 覆盖低 rank，同 rank 保留更高优先来源） */
  if (DM_TRUE == bHasExpected)
  {
    int iR = dao__scale_rank(pcExpected);
    if (iR > iRefRank)
    {
      iRefRank = iR;
      pcRefSource = "expected_scale";
      pcRefTarget = pcEp;
    }
  }
  if (NULL != pstParentTask)
  {
    int iR = dao__scale_rank(pstParentTask->pcScale);
    if (iR > iRefRank)
    {
      iRefRank = iR;
      pcRefSource = "parent_task";
      pcRefTarget = pstParentTask->pcId;
    }
  }
  if (NULL != pstReworkFrom)
  {
    int iR = dao__scale_rank(pstReworkFrom->pcScale);
    if (iR > iRefRank)
    {
      iRefRank = iR;
      pcRefSource = "rework_of";
      pcRefTarget = pstReworkFrom->pcId;
    }
  }
  if (DM_TRUE == bStageGated)
  {
    size_t uIdx = 0u;
    for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
    {
      const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
      if ((NULL != pstT->pcEpisode) && (0 == strcmp(pstT->pcEpisode, pcEp)) &&
          (NULL == pstT->pcAbandoned))
      {
        int iR = dao__scale_rank(pstT->pcScale);
        if ((iR >= 2) && (iR > iRefRank))
        {
          iRefRank = iR;
          pcRefSource = "episode_history";
          pcRefTarget = pcEp;
        }
      }
    }
  }

  /* 省略 scale 时安全向上继承最高基准体量（防 large 默降为 medium） */
  if ((DM_FALSE == pstMeta->bHasScaleArg) && (iRefRank > dao__scale_rank(pstMeta->pcScale)))
  {
    pstMeta->pcScale = dao__scale_name(iRefRank);
    pstMeta->bHasScaleArg = DM_TRUE;
  }

  /* 降档判定与 5 重防伪凭证核验 */
  if ((iRefRank > 0) && (dao__scale_rank(pstMeta->pcScale) < iRefRank))
  {
    const char *pcFrom = dao__scale_name(iRefRank);
    if ((NULL == pcOverrideRef) || ('\0' == pcOverrideRef[0]))
    {
      char acHint[512];
      (void)dao_err_set(pstErr, DAO_ERR_GATE,
                        "SCALE_DOWNGRADE_BLOCKED: cannot downgrade scale from '%s' to '%s' "
                        "(source=%s, episode=%s); slices inherit parent/batch scale",
                        pcFrom, pstMeta->pcScale, pcRefSource, pcEp);
      (void)snprintf(acHint, sizeof(acHint),
                     "keep scale=%s with design_artifacts, or record director/user settled "
                     "scope=\xe6\x9c\xac\xe6\x9c\x9f content='[SCALE_OVERRIDE=GRANTED] %s -> %s (<reason>)' "
                     "and pass scale_override_ref=<S-id>",
                     pcFrom, (NULL != pcRefTarget) ? pcRefTarget : pcEp, pstMeta->pcScale);
      dao_err_set_hint(pstErr, acHint);
      return DAO_ERR_GATE;
    }
    eRc = dao__validate_scale_override_ref(pstC, pcOverrideRef, pcEp, pcRefSource, pcRefTarget,
                                           pstErr);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    pstMeta->pcScaleOverrideRef = pcOverrideRef;
    pstMeta->bScaleDowngrade = DM_TRUE;
    pstMeta->pcScaleDowngradeFrom = pcFrom;
    pstMeta->pcScaleDowngradeSource = pcRefSource;
  }
  return DAO_ERR_OK;
}

static dao_err_code_et dao__resolve_artifact_path(dm_in const dao_call_ctx_st *pstC,
                                                  dm_in const char *pcWorkCwd,
                                                  dm_in const char *pcRaw,
                                                  dm_out dao_sb_st *pstOutAbs)
{
  dao_sb_clear(pstOutAbs);
  if ((NULL == pcRaw) || ('\0' == pcRaw[0]))
  {
    return DAO_ERR_ARGS;
  }
  if (('/' == pcRaw[0]) || ('\\' == pcRaw[0]) || (('\0' != pcRaw[1]) && (':' == pcRaw[1])))
  {
    return dao_sb_append(pstOutAbs, pcRaw);
  }
  if ((NULL != pcWorkCwd) && ('\0' != pcWorkCwd[0]))
  {
    dao_sb_st stCand;
    dao_sb_init(&stCand);
    if ((DAO_ERR_OK == dao_plat_path_join(&stCand, pcWorkCwd, pcRaw)) &&
        (DM_TRUE == dao_plat_path_exists(stCand.pcData)))
    {
      (void)dao_sb_append(pstOutAbs, stCand.pcData);
      dao_sb_free(&stCand);
      return DAO_ERR_OK;
    }
    dao_sb_free(&stCand);
  }
  return dao_cctx_resolve(pstC, pcRaw, pstOutAbs);
}

static dao_err_code_et dao__validate_design_artifact_file(dm_in const dao_call_ctx_st *pstC,
                                                          dm_in const char *pcWorkCwd,
                                                          dm_in const char *pcRaw,
                                                          dm_out dao_error_st *pstErr)
{
  dao_sb_st stAbs;
  uint64 u64Sz = 0u;

  if ((NULL == pcRaw) || (0u == dao_utf8_trimmed_char_count(pcRaw)))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "design_artifacts contains an empty path entry");
  }
  dao_sb_init(&stAbs);
  (void)dao__resolve_artifact_path(pstC, pcWorkCwd, pcRaw, &stAbs);
  if ((0u == stAbs.uLen) || (DM_FALSE == dao_plat_path_is_file(stAbs.pcData)) ||
      (DM_FALSE == dao_plat_file_mtime_size(stAbs.pcData, NULL, &u64Sz)) || (0u == u64Sz))
  {
    dao_sb_free(&stAbs);
    return dao_err_set(pstErr, DAO_ERR_GATE,
                       "design_artifacts entry must be an existing non-empty regular file: %s",
                       pcRaw);
  }
  dao_sb_free(&stAbs);
  return DAO_ERR_OK;
}

static bool_t dao__extract_design_artifacts(dm_in const dao_json_st *pstArgs,
                                            dm_io dao_sv_st *pstOutArts,
                                            dm_out bool_t *pbInvalid)
{
  const dao_json_st *pstNode = dao_json_obj_get(pstArgs, "design_artifacts");
  size_t uIdx = 0u;

  *pbInvalid = DM_FALSE;
  if ((NULL == pstNode) || (DAO_JSON_NULL == pstNode->eType))
  {
    return DM_FALSE;
  }
  if (DAO_JSON_ARR == pstNode->eType)
  {
    if (0u == pstNode->u.stArr.uLen)
    {
      *pbInvalid = DM_TRUE;
      return DM_TRUE;
    }
    for (uIdx = 0u; uIdx < pstNode->u.stArr.uLen; uIdx++)
    {
      const dao_json_st *pstIt = pstNode->u.stArr.ppstItems[uIdx];
      if ((NULL == pstIt) || (DAO_JSON_STR != pstIt->eType) ||
          (0u == dao_utf8_trimmed_char_count(pstIt->u.pcStr)))
      {
        *pbInvalid = DM_TRUE;
      }
      else
      {
        (void)dao_sv_push(pstOutArts, pstIt->u.pcStr);
      }
    }
    return DM_TRUE;
  }
  if (DAO_JSON_STR == pstNode->eType)
  {
    const char *pcCur = pstNode->u.pcStr;
    if ((NULL == pcCur) || (0u == dao_utf8_trimmed_char_count(pcCur)))
    {
      *pbInvalid = DM_TRUE;
      return DM_TRUE;
    }
    for (;;)
    {
      const char *pcComma = strchr(pcCur, ',');
      size_t uSegLen = (NULL != pcComma) ? (size_t)(pcComma - pcCur) : strlen(pcCur);
      char *pcSeg = dao_strndup_tag(pcCur, uSegLen, DAO_MEM_TAG_UTIL);
      if ((NULL == pcSeg) || (0u == dao_utf8_trimmed_char_count(pcSeg)))
      {
        *pbInvalid = DM_TRUE;
      }
      else
      {
        (void)dao_sv_push(pstOutArts, pcSeg);
      }
      dao_mem_free(pcSeg);
      if (NULL == pcComma)
      {
        break;
      }
      pcCur = pcComma + 1;
    }
    return DM_TRUE;
  }
  *pbInvalid = DM_TRUE;
  return DM_TRUE;
}

static dao_err_code_et dao__check_design_artifacts_gate(dm_in const dao_call_ctx_st *pstC,
                                                        dm_in const dao_json_st *pstArgs,
                                                        dm_in const dao_task_st *pstReworkFrom,
                                                        dm_io dao__start_meta_st *pstMeta,
                                                        dm_out dao_error_st *pstErr)
{
  const char *pcStageArg = dao_arg_opt_str(pstArgs, "stage");
  const char *pcSub = dao_arg_opt_str(pstArgs, "subtask");
  const char *pcGoal = dao_arg_opt_str(pstArgs, "goal");
  const char *pcWorkCwd = dao_arg_opt_str(pstArgs, "work_cwd");
  const char *pcBrief = dao_arg_opt_str(pstArgs, "brief_design");
  char *pcExtractedStage = NULL;
  const char *pcEffStage = pcStageArg;
  bool_t bHasArtArg = DM_FALSE;
  bool_t bArtInvalid = DM_FALSE;
  bool_t bStageGated = DM_FALSE;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  pstMeta->pcBriefDesign = pcBrief;
  bHasArtArg = dao__extract_design_artifacts(pstArgs, &pstMeta->stDesignArtifacts, &bArtInvalid);

  if ((NULL == pcEffStage) || ('\0' == pcEffStage[0]))
  {
    pcExtractedStage = dao_st_extract_stage(pcSub);
    if (NULL == pcExtractedStage)
    {
      pcExtractedStage = dao_st_extract_stage(pcGoal);
    }
    pcEffStage = pcExtractedStage;
  }
  bStageGated =
      dao__stage_in_list(&pstC->pstCfg->stGate.stRequireArtifactsStages, pcEffStage);

  if (DM_FALSE == bStageGated)
  {
    dao_mem_free(pcExtractedStage);
    return DAO_ERR_OK;
  }

  /* 命中需设计依据的阶段：若显式传了 design_artifacts，必须全部非空且为存在非空常规文件 */
  if (DM_TRUE == bHasArtArg)
  {
    if ((DM_TRUE == bArtInvalid) || (0u == pstMeta->stDesignArtifacts.uLen))
    {
      dao_mem_free(pcExtractedStage);
      (void)dao_err_set(
          pstErr, DAO_ERR_GATE,
          "stage '%s' requires non-empty design_artifacts with valid file paths (empty array or "
          "blank entry rejected)",
          pcEffStage);
      dao_err_set_hint(pstErr,
                       "pass --design-artifact <path> pointing to a non-empty design file");
      return DAO_ERR_GATE;
    }
    for (uIdx = 0u; uIdx < pstMeta->stDesignArtifacts.uLen; uIdx++)
    {
      eRc = dao__validate_design_artifact_file(pstC, pcWorkCwd,
                                               pstMeta->stDesignArtifacts.ppcItems[uIdx], pstErr);
      if (DAO_ERR_OK != eRc)
      {
        dao_mem_free(pcExtractedStage);
        return eRc;
      }
    }
    dao_mem_free(pcExtractedStage);
    return DAO_ERR_OK;
  }

  /* 未传 design_artifacts：合法 rework_of 若源任务已折叠存有设计依据，允许继承免重传 */
  if (NULL != pstReworkFrom)
  {
    bool_t bParentHasArt = (pstReworkFrom->stDesignArtifacts.uLen > 0u) ? DM_TRUE : DM_FALSE;
    bool_t bParentHasBrief =
        ((NULL != pstReworkFrom->pcBriefDesign) &&
         (dao_utf8_trimmed_char_count(pstReworkFrom->pcBriefDesign) >= 12u))
            ? DM_TRUE
            : DM_FALSE;
    if ((DM_TRUE == bParentHasArt) || (DM_TRUE == bParentHasBrief))
    {
      for (uIdx = 0u; uIdx < pstReworkFrom->stDesignArtifacts.uLen; uIdx++)
      {
        (void)dao_sv_push(&pstMeta->stDesignArtifacts,
                          pstReworkFrom->stDesignArtifacts.ppcItems[uIdx]);
      }
      if ((NULL == pstMeta->pcBriefDesign) && (DM_TRUE == bParentHasBrief))
      {
        pstMeta->pcBriefDesign = pstReworkFrom->pcBriefDesign;
      }
      dao_mem_free(pcExtractedStage);
      return DAO_ERR_OK;
    }
  }

  /* scale="small" 允许用去空白后 >= 12 UTF-8 字符的 brief_design 代替文件 */
  if (0 == strcmp(pstMeta->pcScale, "small"))
  {
    if ((NULL != pcBrief) && (dao_utf8_trimmed_char_count(pcBrief) >= 12u))
    {
      dao_mem_free(pcExtractedStage);
      return DAO_ERR_OK;
    }
    (void)dao_err_set(
        pstErr, DAO_ERR_GATE,
        "stage '%s' with scale=small requires valid design_artifacts or brief_design "
        "(>= 12 non-whitespace UTF-8 chars)",
        pcEffStage);
    dao_err_set_hint(pstErr,
                     "provide --design-artifact <file> or --brief-design '<>=12 chars design>'");
    dao_mem_free(pcExtractedStage);
    return DAO_ERR_GATE;
  }

  (void)dao_err_set(
      pstErr, DAO_ERR_GATE,
      "stage '%s' requires design_artifacts before starting work (scale=%s)",
      pcEffStage, pstMeta->pcScale);
  dao_err_set_hint(
      pstErr,
      "pass --design-artifact <file>, or for small tasks pass --scale small --brief-design '...'");
  dao_mem_free(pcExtractedStage);
  return DAO_ERR_GATE;
}

static bool_t dao__review_ref_is_passing_id(dm_in const dao_state_st *pstState,
                                            dm_in const char *pcRef)
{
  size_t uIdx = 0u;

  if ((NULL == pstState) || (NULL == pcRef) || ('\0' == pcRef[0]))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < pstState->uReviewsLen; uIdx++)
  {
    const dao_review_st *pstR = &pstState->pstReviews[uIdx];
    if ((NULL != pstR->pcId) && (0 == strcmp(pstR->pcId, pcRef)) && (DM_TRUE == pstR->bPass))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static dao_err_code_et dao__check_design_review_gate(dm_in const dao_call_ctx_st *pstC,
                                                     dm_in const dao_json_st *pstArgs,
                                                     dm_in const dao_task_st *pstReworkFrom,
                                                     dm_io dao__start_meta_st *pstMeta,
                                                     dm_out dao_error_st *pstErr)
{
  const char *pcStageArg = dao_arg_opt_str(pstArgs, "stage");
  const char *pcSub = dao_arg_opt_str(pstArgs, "subtask");
  const char *pcGoal = dao_arg_opt_str(pstArgs, "goal");
  const char *pcWorkCwd = dao_arg_opt_str(pstArgs, "work_cwd");
  const char *pcRef = dao_arg_opt_str(pstArgs, "design_review_ref");
  char *pcExtractedStage = NULL;
  const char *pcEffStage = pcStageArg;
  bool_t bStageGated = DM_FALSE;

  pstMeta->pcDesignReviewRef = pcRef;
  if ((NULL == pcEffStage) || ('\0' == pcEffStage[0]))
  {
    pcExtractedStage = dao_st_extract_stage(pcSub);
    if (NULL == pcExtractedStage)
    {
      pcExtractedStage = dao_st_extract_stage(pcGoal);
    }
    pcEffStage = pcExtractedStage;
  }
  bStageGated =
      dao__stage_in_list(&pstC->pstCfg->stGate.stRequireDesignReviewStages, pcEffStage);
  if (DM_FALSE == bStageGated)
  {
    dao_mem_free(pcExtractedStage);
    return DAO_ERR_OK;
  }
  if ((0 == strcmp(pstMeta->pcScale, "small")) || (0 == strcmp(pstMeta->pcLane, "light")))
  {
    dao_mem_free(pcExtractedStage);
    return DAO_ERR_OK;
  }
  if (((NULL == pcRef) || (0u == dao_utf8_trimmed_char_count(pcRef))) && (NULL != pstReworkFrom) &&
      (NULL != pstReworkFrom->pcDesignReviewRef) &&
      (dao_utf8_trimmed_char_count(pstReworkFrom->pcDesignReviewRef) > 0u))
  {
    pstMeta->pcDesignReviewRef = pstReworkFrom->pcDesignReviewRef;
    dao_mem_free(pcExtractedStage);
    return DAO_ERR_OK;
  }
  if ((NULL == pcRef) || (0u == dao_utf8_trimmed_char_count(pcRef)))
  {
    (void)dao_err_set(
        pstErr, DAO_ERR_GATE,
        "DESIGN_REVIEW_REF_REQUIRED: stage '%s' (scale=%s, lane=%s) requires design_review_ref "
        "(passing review R-* or non-empty review report file)",
        pcEffStage, pstMeta->pcScale, pstMeta->pcLane);
    dao_err_set_hint(
        pstErr,
        "pass design_review_ref=<R-id|report.md>, or lane=light for 2-8 file non-engine tasks");
    dao_mem_free(pcExtractedStage);
    return DAO_ERR_GATE;
  }
  if (DM_TRUE == dao__review_ref_is_passing_id(pstC->pstState, pcRef))
  {
    dao_mem_free(pcExtractedStage);
    return DAO_ERR_OK;
  }
  {
    dao_sb_st stAbs;
    uint64 u64Sz = 0u;
    bool_t bFileOk = DM_FALSE;
    dao_sb_init(&stAbs);
    (void)dao__resolve_artifact_path(pstC, pcWorkCwd, pcRef, &stAbs);
    if ((stAbs.uLen > 0u) && (DM_TRUE == dao_plat_path_is_file(stAbs.pcData)) &&
        (DM_TRUE == dao_plat_file_mtime_size(stAbs.pcData, NULL, &u64Sz)) && (u64Sz > 0u))
    {
      bFileOk = DM_TRUE;
    }
    dao_sb_free(&stAbs);
    if (DM_TRUE == bFileOk)
    {
      dao_mem_free(pcExtractedStage);
      return DAO_ERR_OK;
    }
  }
  (void)dao_err_set(
      pstErr, DAO_ERR_GATE,
      "DESIGN_REVIEW_REF_REQUIRED: design_review_ref '%s' must match a passing review ID (R-* "
      "with pass=true) or an existing non-empty regular report file",
      pcRef);
  dao_err_set_hint(pstErr, "complete gate-1 QA review first or pass an existing non-empty report");
  dao_mem_free(pcExtractedStage);
  return DAO_ERR_GATE;
}

static dao_err_code_et dao__check_red_zone_start_gate(dm_in const dao_call_ctx_st *pstC,
                                                      dm_in const dao_json_st *pstArgs,
                                                      dm_in const char *pcRework,
                                                      dm_io dao__start_meta_st *pstMeta,
                                                      dm_out dao_error_st *pstErr)
{
  const dao_json_st *pstCompNode = dao_json_obj_get(pstArgs, "compact_count");
  bool_t bHasExplicitComp = DM_FALSE;
  uint32 u32ExplicitComp = 0u;
  uint32 u32ProbedComp = 0u;
  uint32 u32EffComp = 0u;

  pstMeta->bHandover = dao_arg_bool(pstArgs, "handover");
  if ((NULL != pstCompNode) && (DAO_JSON_NULL != pstCompNode->eType))
  {
    double dComp = 0.0;
    if ((DM_FALSE == dao_arg_f64(pstArgs, "compact_count", &dComp)) || (0 == isfinite(dComp)) ||
        (dComp < 0.0))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "compact_count must be a non-negative number");
    }
    bHasExplicitComp = DM_TRUE;
    u32ExplicitComp = (uint32)dComp;
  }

  if ((DM_FALSE == pstC->pstCfg->stCtxHealth.bBlockRedStart) || (NULL != pcRework) ||
      (DM_TRUE == pstMeta->bHandover))
  {
    return DAO_ERR_OK;
  }

  {
    dao_probe_locate_req_st stLocReq;
    bool_t bFound = DM_FALSE;
    memset(&stLocReq, 0, sizeof(stLocReq));
    stLocReq.pcExplicit = dao_arg_opt_str(pstArgs, "transcript");
    stLocReq.pcConversationId = dao_arg_opt_str(pstArgs, "conversation_id");
    stLocReq.pcHost = dao_arg_opt_str(pstArgs, "host");
    stLocReq.pcCwd = dao_arg_opt_str(pstArgs, "work_cwd");
    stLocReq.pcOrchestrator = dao_arg_opt_str(pstArgs, "orchestrator");
    bFound = dao_probe_run_ex(&stLocReq, &pstC->pstCfg->stCtxHealth, pstC->pcRoot,
                              &pstMeta->stPreProbe, NULL);
    pstMeta->stPreProbe.bFound = bFound;
    pstMeta->bHasPreProbe = DM_TRUE;
    u32ProbedComp = (DM_TRUE == bFound) ? pstMeta->stPreProbe.u32Compacts : 0u;
  }

  u32EffComp = ((DM_TRUE == bHasExplicitComp) && (u32ExplicitComp > u32ProbedComp))
                   ? u32ExplicitComp
                   : u32ProbedComp;

  if (DAO_ZONE_RED == dao_probe_eval_zone(u32EffComp, 0u, &pstC->pstCfg->stCtxHealth))
  {
    uint32 u32RedThr = (pstC->pstCfg->stCtxHealth.u32RedCompacts > 0u)
                           ? pstC->pstCfg->stCtxHealth.u32RedCompacts
                           : 5u;
    (void)dao_err_set(
        pstErr, DAO_ERR_GATE,
        "RED_ZONE_HANDOFF_REQUIRED: cumulative compactions=%u reached red threshold (%u); "
        "cannot start a new wave in red zone",
        (unsigned)u32EffComp, (unsigned)u32RedThr);
    dao_err_set_hint(
        pstErr,
        "finish handover in a fresh 0-compaction session, or pass handover=true / rework_of=<T>");
    return DAO_ERR_GATE;
  }
  return DAO_ERR_OK;
}

static dao_err_code_et dao__start_task_validate(dm_in const dao_call_ctx_st *pstC,
                                                dm_in const dao_json_st *pstArgs,
                                                dm_io dao__start_meta_st *pstMeta,
                                                dm_out dao_error_st *pstErr)
{
  const char *pcEp = NULL;
  const char *pcSub = NULL;
  const char *pcKind = NULL;
  const char *pcDom = dao_arg_opt_str(pstArgs, "domain");
  const char *pcFlow = dao_arg_opt_str(pstArgs, "flow");
  const char *pcStage = dao_arg_opt_str(pstArgs, "stage");
  const char *pcRework = dao_arg_opt_str(pstArgs, "rework_of");
  const dao_task_st *pstReworkFrom = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  eRc = dao_arg_req_str(pstArgs, "episode", "episode", &pcEp, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_FALSE == dao__episode_pattern_ok(pstC->pstCfg->stGate.pcEpisodePattern, pcEp))
  {
    (void)dao_err_set(pstErr, DAO_ERR_GATE, "episode '%s' does not match gate.episode_pattern '%s'",
                      pcEp, pstC->pstCfg->stGate.pcEpisodePattern);
    dao_err_set_hint(pstErr, "use a valid episode name matching gate.episode_pattern");
    return DAO_ERR_GATE;
  }
  eRc = dao_arg_req_str(pstArgs, "subtask", "subtask", &pcSub, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_arg_text(pstArgs, "goal", "goal", pstC->pstCfg->stSession.uMinTextChars, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_arg_req_str(pstArgs, "kind", "kind", &pcKind, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao__parse_task_kind(pcKind, &pstMeta->eKind, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((NULL != pcDom) && (0 != strcmp(pcDom, "\xe7\x94\xa8")) &&
      (0 != strcmp(pcDom, "\xe4\xbd\x93")))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "domain must be 用 or 体");
  }
  if ((DM_TRUE == dao_arg_bool(pstArgs, "try_new")) &&
      (DAO_ROLE_DIRECTOR != pstC->pstActor->eRole) && (DAO_ROLE_USER != pstC->pstActor->eRole))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "only director or user can set try_new");
  }
  eRc = dao__check_prev_open_task(pstC, pcEp, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (NULL != pcRework)
  {
    pstReworkFrom = dao_state_find_task(pstC->pstState, pcRework);
    if (NULL == pstReworkFrom)
    {
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "rework_of task not found: %s", pcRework);
    }
  }
  eRc = dao__check_lock_points(pstC, pcEp, pcStage, pstArgs, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((NULL != pcFlow) &&
      ((0 == strcmp(pcFlow, "\xe5\xbe\x80\xe4\xb8\x8a\xe5\xb8\xa6")) ||
       (0 == dao_strcasecmp(pcFlow, "bottom-up")) || (0 == dao_strcasecmp(pcFlow, "bottom_up"))))
  {
    (void)dao_err_set(
        pstErr, DAO_ERR_GATE,
        "\xe6\x96\xb0\xe4\xbb\xbb\xe5\x8a\xa1\xe7\xbb\x9f\xe4\xb8\x80\xe4\xbb\x8e\xe4\xb8\x8a"
        "\xe5\xbe\x80\xe4\xb8\x8b\xe9\x80\x90\xe5\xb1\x82\xe9\x80\x89\xe5\x8d\xa1\xef\xbc\x8c"
        "\xe9\x87\x8d\xe5\xa4\x8d\xe5\x9b\xba\xe5\xae\x9a\xe4\xbb\xbb\xe5\x8a\xa1\xe8\xaf\xb7"
        "\xe7\x94\xa8 dao_reuse / auto_reuse=true \xe5\xa4\x8d\xe7\x94\xa8\xe5\xb7\xb2\xe9\xaa"
        "\x8c\xe8\xaf\x81\xe6\x95\xb4\xe9\x93\xbe");
    dao_err_set_hint(pstErr, "remove flow=往上带; use top-down selection or dao_reuse/auto_reuse");
    return DAO_ERR_GATE;
  }
  eRc = dao__parse_scale(pstArgs, &pstMeta->pcScale, &pstMeta->bHasScaleArg, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao__parse_work_class_arg(pstArgs, &pstMeta->pcWorkClass, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao__parse_actor_tier_arg(pstArgs, &pstMeta->pcActorTier, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao__parse_lane(pstArgs, &pstMeta->pcLane, &pstMeta->bHasLaneArg, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  /* DAO-119 锁 4：纵横正交防降档门禁（置于 large+lane=light 校验之前，确保省参继承 large 生效） */
  eRc = dao__check_scale_downgrade_gate(pstC, pstArgs, pcEp, pcStage, pcSub, pstReworkFrom, pstMeta,
                                        pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((0 == strcmp(pstMeta->pcScale, "large")) && (0 == strcmp(pstMeta->pcLane, "light")))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "scale=large cannot be combined with lane=light (large tasks require "
                       "standard lane and gate-1 design review)");
  }
  /* DAO-059 锁 1：进指定阶段设计依据硬核验 */
  eRc = dao__check_design_artifacts_gate(pstC, pstArgs, pstReworkFrom, pstMeta, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  /* DAO-097 关口 1：显隐返工防绕过与升级凭证核验（紧随 design_artifacts 就绪后执行） */
  {
    const char *pcGoalStr = dao_arg_opt_str(pstArgs, "goal");
    char *pcExtStage = NULL;
    const char *pcEffStage = pcStage;
    dao_rework_start_req_st stRwReq;

    pstMeta->pcEscalationRef = dao_arg_opt_str(pstArgs, "escalation_ref");
    if ((NULL == pcEffStage) || ('\0' == pcEffStage[0]))
    {
      pcExtStage = dao_st_extract_stage(pcSub);
      if (NULL == pcExtStage)
      {
        pcExtStage = dao_st_extract_stage(pcGoalStr);
      }
      pcEffStage = pcExtStage;
    }
    memset(&stRwReq, 0, sizeof(stRwReq));
    stRwReq.pcEpisode = pcEp;
    stRwReq.pcEffStage = pcEffStage;
    stRwReq.pcWorkCwd = dao_arg_opt_str(pstArgs, "work_cwd");
    stRwReq.pstReworkFrom = pstReworkFrom;
    stRwReq.pstDesignArtifacts = &pstMeta->stDesignArtifacts;
    stRwReq.pcEscalationRef = pstMeta->pcEscalationRef;
    eRc = dao_rework_check_start(pstC, &stRwReq, &pstMeta->stReworkEval, pstErr);
    dao_mem_free(pcExtStage);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  /* DAO-080 M3.3：进指定阶段设计锁稿过审硬核验（默认空，small/light/rework 豁免） */
  eRc = dao__check_design_review_gate(pstC, pstArgs, pstReworkFrom, pstMeta, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  /* DAO-059 锁 3：红区满压缩硬拦新开波次（位于 rework_of 合法性校验之后、写账之前） */
  eRc = dao__check_red_zone_start_gate(pstC, pstArgs, pcRework, pstMeta, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  /* DAO-142：4 项机械硬拦截门禁（工作区/车厢/集成分支、3/5 车次 RC 水位、实时 Tracker、S5a 积压） */
  eRc = dao_code_gates_check_start(pstC, pstArgs, pstReworkFrom, &pstMeta->stGateNotices, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstMeta->eFlow = DAO_FLOW_TOP_DOWN;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_start_task(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                   dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  dao__start_meta_st stMeta;
  const char *pcEp = dao_arg_opt_str(pstArgs, "episode");
  const char *pcSub = dao_arg_opt_str(pstArgs, "subtask");
  const char *pcGoal = dao_arg_opt_str(pstArgs, "goal");
  const char *pcDom = dao_arg_opt_str(pstArgs, "domain");
  const char *pcRework = dao_arg_opt_str(pstArgs, "rework_of");
  const dao_task_st *pstReuseFrom = NULL;
  dao_sb_st stTaskId;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  memset(&stMeta, 0, sizeof(stMeta));
  stMeta.eKind = DAO_TASK_FIXED;
  stMeta.eFlow = DAO_FLOW_TOP_DOWN;
  stMeta.pcScale = "medium";
  stMeta.pcLane = "standard";
  dao_sv_init(&stMeta.stDesignArtifacts);
  dao_sv_init(&stMeta.stGateNotices);

  eRc = dao__start_task_validate(pstC, pstArgs, &stMeta, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stMeta.stDesignArtifacts);
    dao_sv_free(&stMeta.stGateNotices);
    dao_rework_eval_free(&stMeta.stReworkEval);
    return eRc;
  }
  if (NULL != pcRework)
  {
    pstReuseFrom = dao_state_find_task(pstC->pstState, pcRework);
  }
  else if ((DAO_TASK_FIXED == stMeta.eKind) && (DM_TRUE == dao_arg_bool(pstArgs, "auto_reuse")))
  {
    pstReuseFrom = dao_sess_last_chain(pstC->pstState, pcSub, pstC->pstActor->pcName);
  }
  if (NULL != pstReuseFrom)
  {
    dao_copy_chain_req_st stPreCp;
    memset(&stPreCp, 0, sizeof(stPreCp));
    stPreCp.pstFrom = pstReuseFrom;
    stPreCp.bRework = (NULL != pcRework) ? DM_TRUE : DM_FALSE;
    eRc = dao_sess_validate_copy_chain(pstC, &stPreCp, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      dao_sv_free(&stMeta.stDesignArtifacts);
      dao_sv_free(&stMeta.stGateNotices);
      dao_rework_eval_free(&stMeta.stReworkEval);
      return eRc;
    }
  }
  dao_sb_init(&stTaskId);
  (void)dao_cctx_new_id(pstC, "T", &stTaskId);
  pstEv = dao_json_new_obj();
  dao_jset_str(pstEv, "episode", pcEp);
  dao_jset_str(pstEv, "subtask", pcSub);
  dao_jset_str(pstEv, "goal", pcGoal);
  dao_jset_str(pstEv, "kind",
               (DAO_TASK_INNOVATIVE == stMeta.eKind) ? "\xe5\x88\x9b\xe6\x96\xb0"
                                                     : "\xe5\x9b\xba\xe5\xae\x9a");
  dao_jset_str(pstEv, "domain", dao_default_domain_for_flow(pstC->pcFlow, pcDom));
  dao_jset_opt_str(pstEv, "platform_task", dao_arg_opt_str(pstArgs, "platform_task"));
  dao_jset_bool(pstEv, "try_new", dao_arg_bool(pstArgs, "try_new"));
  dao_jset_opt_str(pstEv, "stage", dao_arg_opt_str(pstArgs, "stage"));
  dao_jset_str(pstEv, "flow",
               (DAO_FLOW_BOTTOM_UP == stMeta.eFlow) ? "\xe5\xbe\x80\xe4\xb8\x8a\xe5\xb8\xa6"
                                                    : "\xe9\x80\x90\xe5\xb1\x82");
  dao_jset_opt_str(pstEv, "rework_of", pcRework);
  if ((NULL != stMeta.pcEscalationRef) && ('\0' != stMeta.pcEscalationRef[0]))
  {
    dao_jset_str(pstEv, "escalation_ref", stMeta.pcEscalationRef);
  }
  dao_jset_opt_str(pstEv, "unlock_reason", dao_arg_opt_str(pstArgs, "unlock_reason"));
  dao_jset_opt_str(pstEv, "impact_scope", dao_arg_opt_str(pstArgs, "impact_scope"));
  if (DM_TRUE == stMeta.bHasScaleArg)
  {
    dao_jset_str(pstEv, "scale", stMeta.pcScale);
  }
  if ((NULL != stMeta.pcWorkClass) && ('\0' != stMeta.pcWorkClass[0]))
  {
    dao_jset_str(pstEv, "work_class", stMeta.pcWorkClass);
  }
  if ((NULL != stMeta.pcActorTier) && ('\0' != stMeta.pcActorTier[0]))
  {
    dao_jset_str(pstEv, "actor_tier", stMeta.pcActorTier);
  }
  if ((NULL != stMeta.pcParentTask) && ('\0' != stMeta.pcParentTask[0]))
  {
    dao_jset_str(pstEv, "parent_task", stMeta.pcParentTask);
  }
  if ((NULL != stMeta.pcExpectedScale) && ('\0' != stMeta.pcExpectedScale[0]))
  {
    dao_jset_str(pstEv, "expected_scale", stMeta.pcExpectedScale);
  }
  if ((NULL != stMeta.pcScaleOverrideRef) && ('\0' != stMeta.pcScaleOverrideRef[0]))
  {
    dao_jset_str(pstEv, "scale_override_ref", stMeta.pcScaleOverrideRef);
  }
  if (DM_TRUE == stMeta.bScaleDowngrade)
  {
    dao_jset_bool(pstEv, "scale_downgrade", DM_TRUE);
    dao_jset_opt_str(pstEv, "scale_downgrade_from", stMeta.pcScaleDowngradeFrom);
    dao_jset_opt_str(pstEv, "scale_downgrade_source", stMeta.pcScaleDowngradeSource);
  }
  if (DM_TRUE == stMeta.bHasLaneArg)
  {
    dao_jset_str(pstEv, "lane", stMeta.pcLane);
  }
  if ((NULL != stMeta.pcDesignReviewRef) && ('\0' != stMeta.pcDesignReviewRef[0]))
  {
    dao_jset_str(pstEv, "design_review_ref", stMeta.pcDesignReviewRef);
  }
  if ((NULL != stMeta.pcBriefDesign) && ('\0' != stMeta.pcBriefDesign[0]))
  {
    dao_jset_str(pstEv, "brief_design", stMeta.pcBriefDesign);
  }
  if (stMeta.stDesignArtifacts.uLen > 0u)
  {
    dao_jset_sv(pstEv, "design_artifacts", &stMeta.stDesignArtifacts);
  }
  if (DM_TRUE == stMeta.bHandover)
  {
    dao_jset_bool(pstEv, "handover", DM_TRUE);
  }
  {
    char acMod[64];
    dao_probe_resolve_model(
        pstArgs, NULL,
        ((DM_TRUE == stMeta.bHasPreProbe) && (DM_TRUE == stMeta.stPreProbe.bFound))
            ? &stMeta.stPreProbe
            : NULL,
        acMod);
    if ('\0' != acMod[0])
    {
      dao_jset_str(pstEv, "model", acMod);
    }
  }
  if (DAO_ROLE_QC == pstC->pstActor->eRole)
  {
    const char *pcStartWorkCwd = dao_arg_opt_str(pstArgs, "work_cwd");
    bool_t bExplicitCwd =
        ((NULL != pcStartWorkCwd) && ('\0' != pcStartWorkCwd[0])) ? DM_TRUE : DM_FALSE;
    dao_git_dirty_snap_st stStartGit;

    dao_git_dirty_snap_init(&stStartGit);
    (void)dao_probe_collect_git_dirty_hashes(pcStartWorkCwd, &stStartGit);
    dao_jset_bool(pstEv, "git_start_probe_attempted", DM_TRUE);
    dao_jset_bool(pstEv, "git_start_explicit_cwd", bExplicitCwd);
    dao_jset_bool(pstEv, "git_start_probed", stStartGit.bProbed);
    if (DM_TRUE == stStartGit.bProbed)
    {
      dao_jset_str(pstEv, "git_start_toplevel",
                   (NULL != stStartGit.stTopLevel.pcData) ? stStartGit.stTopLevel.pcData : "");
      dao_jset_str(pstEv, "git_start_head",
                   (NULL != stStartGit.stHead.pcData) ? stStartGit.stHead.pcData : "");
      dao_jset_kv(pstEv, "git_start_dirty_hashes", &stStartGit.stHashes);
    }
    else if ('\0' != stStartGit.acFailReason[0])
    {
      dao_jset_str(pstEv, "git_start_probe_error", stStartGit.acFailReason);
      if ('\0' != stStartGit.acFailPath[0])
      {
        dao_jset_str(pstEv, "git_start_probe_path", stStartGit.acFailPath);
      }
      if (0 != strcmp(stStartGit.acFailReason, "NOT_GIT_REPO"))
      {
        char acNotice[640];
        (void)snprintf(
            acNotice, sizeof(acNotice),
            "A5_START_PROBE_UNVERIFIED: reason=%s path=%s; read-only dao review in same "
            "episode/stage will be rejected by A-5 — clean the offending path or isolate via a "
            "clean read-only worktree (--work-cwd <clean_wt>)",
            stStartGit.acFailReason,
            ('\0' != stStartGit.acFailPath[0]) ? stStartGit.acFailPath : ".");
        (void)dao_sv_push(&stMeta.stGateNotices, acNotice);
      }
    }
    dao_git_dirty_snap_free(&stStartGit);
  }
  eRc = dao_cctx_emit(pstC, "task_started", stTaskId.pcData, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    dao_sv_free(&stMeta.stDesignArtifacts);
    dao_sv_free(&stMeta.stGateNotices);
    dao_rework_eval_free(&stMeta.stReworkEval);
    dao_sb_free(&stTaskId);
    return eRc;
  }

  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "task", stTaskId.pcData);
  if ((NULL != stMeta.pcEscalationRef) && ('\0' != stMeta.pcEscalationRef[0]))
  {
    dao_jset_str(pstOut, "escalation_ref", stMeta.pcEscalationRef);
  }
  dao_jset_str(pstOut, "kind",
               (DAO_TASK_INNOVATIVE == stMeta.eKind) ? "\xe5\x88\x9b\xe6\x96\xb0"
                                                     : "\xe5\x9b\xba\xe5\xae\x9a");
  dao_jset_str(pstOut, "flow",
               (DAO_FLOW_BOTTOM_UP == stMeta.eFlow) ? "\xe5\xbe\x80\xe4\xb8\x8a\xe5\xb8\xa6"
                                                    : "\xe9\x80\x90\xe5\xb1\x82");
  if (DM_TRUE == stMeta.bHasScaleArg)
  {
    dao_jset_str(pstOut, "scale", stMeta.pcScale);
  }
  if ((NULL != stMeta.pcWorkClass) && ('\0' != stMeta.pcWorkClass[0]))
  {
    dao_jset_str(pstOut, "work_class", stMeta.pcWorkClass);
  }
  if ((NULL != stMeta.pcActorTier) && ('\0' != stMeta.pcActorTier[0]))
  {
    dao_jset_str(pstOut, "actor_tier", stMeta.pcActorTier);
  }
  if ((NULL != stMeta.pcParentTask) && ('\0' != stMeta.pcParentTask[0]))
  {
    dao_jset_str(pstOut, "parent_task", stMeta.pcParentTask);
  }
  if ((NULL != stMeta.pcExpectedScale) && ('\0' != stMeta.pcExpectedScale[0]))
  {
    dao_jset_str(pstOut, "expected_scale", stMeta.pcExpectedScale);
  }
  if ((NULL != stMeta.pcScaleOverrideRef) && ('\0' != stMeta.pcScaleOverrideRef[0]))
  {
    dao_jset_str(pstOut, "scale_override_ref", stMeta.pcScaleOverrideRef);
  }
  dao_jset_bool(pstOut, "scale_downgrade", stMeta.bScaleDowngrade);
  if (DM_TRUE == stMeta.bScaleDowngrade)
  {
    char acWarn[256];
    const char *pcFrom = (NULL != stMeta.pcScaleDowngradeFrom) ? stMeta.pcScaleDowngradeFrom
                                                               : "unknown";
    const char *pcRef = (NULL != stMeta.pcScaleOverrideRef) ? stMeta.pcScaleOverrideRef : "none";
    const char *pcSrc = (NULL != stMeta.pcScaleDowngradeSource) ? stMeta.pcScaleDowngradeSource
                                                                : "unknown";
    dao_jset_str(pstOut, "scale_downgrade_from", pcFrom);
    dao_jset_str(pstOut, "scale_downgrade_source", pcSrc);
    (void)snprintf(acWarn, sizeof(acWarn), "[SCALE_DOWNGRADE] %s->%s via %s (source=%s)", pcFrom,
                   stMeta.pcScale, pcRef, pcSrc);
    dao_jset_str(pstOut, "scale_downgrade_warning", acWarn);
  }
  if (DM_TRUE == stMeta.bHasLaneArg)
  {
    dao_jset_str(pstOut, "lane", stMeta.pcLane);
  }
  if ((NULL != stMeta.pcDesignReviewRef) && ('\0' != stMeta.pcDesignReviewRef[0]))
  {
    dao_jset_str(pstOut, "design_review_ref", stMeta.pcDesignReviewRef);
  }
  if (stMeta.stDesignArtifacts.uLen > 0u)
  {
    dao_jset_sv(pstOut, "design_artifacts", &stMeta.stDesignArtifacts);
  }
  if (DM_TRUE == stMeta.bHandover)
  {
    dao_jset_bool(pstOut, "handover", DM_TRUE);
  }
  if (NULL != pstReuseFrom)
  {
    dao_copy_chain_req_st stCp;
    dao_sv_st stCards;
    stCp.pcTaskId = stTaskId.pcData;
    stCp.pstFrom = pstReuseFrom;
    stCp.pcReason = (NULL != pcRework) ? "rework_of" : "auto_reuse";
    stCp.bRework = (NULL != pcRework) ? DM_TRUE : DM_FALSE;
    eRc = dao_sess_emit_copied_chain(pstC, &stCp, &stCards, pstErr);
    if (DAO_ERR_OK != eRc)
    {
      dao_sv_free(&stCards);
      dao_sv_free(&stMeta.stDesignArtifacts);
      dao_sv_free(&stMeta.stGateNotices);
      dao_rework_eval_free(&stMeta.stReworkEval);
      dao_json_free(pstOut);
      dao_sb_free(&stTaskId);
      return eRc;
    }
    dao_jset_str(pstOut, "status", "\xe5\xbe\x85\xe5\x9b\x9e\xe5\xa1\xab");
    dao_jset_str(pstOut, (NULL != pcRework) ? "rework_of" : "reused_from", pstReuseFrom->pcId);
    dao_jset_sv(pstOut, "chain", &stCards);
    dao_sv_free(&stCards);
  }
  else
  {
    dao_rec_start_hint_st stHint;
    dao_jset_str(pstOut, "status", "\xe9\x80\x89\xe5\x8d\xa1\xe4\xb8\xad");
    stHint.pcDomain = dao_default_domain_for_flow(pstC->pcFlow, pcDom);
    stHint.pcSubtask = pcSub;
    stHint.pcGoal = pcGoal;
    stHint.pcStage = dao_arg_opt_str(pstArgs, "stage");
    dao_rec_attach_start_hints(pstC, &stHint, pstOut);
  }
  dao_gate_attach_role_drift_start_ex(pstC, stMeta.pcActorTier, pcEp, pstOut);
  dao_upfront_attach_start_hint(pstC, stMeta.eKind, pstReuseFrom, dao_arg_opt_str(pstArgs, "stage"),
                                stMeta.pcWorkClass, pstOut);
  dao_rework_attach_start_warning(&stMeta.stReworkEval, pstOut);
  {
    dao_task_st stNewT;
    memset(&stNewT, 0, sizeof(stNewT));
    stNewT.pcId = stTaskId.pcData;
    stNewT.pcPost = pstC->pstActor->pcName;
    stNewT.pcGoal = (char *)pcGoal;
    dao_probe_auto_hook_ex(pstC, &stNewT, pstArgs,
                           (DM_TRUE == stMeta.bHasPreProbe) ? &stMeta.stPreProbe : NULL, pstOut);
  }
  dao_code_gates_append_notices(&stMeta.stGateNotices, pstOut);
  dao_sv_free(&stMeta.stDesignArtifacts);
  dao_sv_free(&stMeta.stGateNotices);
  dao_rework_eval_free(&stMeta.stReworkEval);
  dao_sb_free(&stTaskId);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_mark_try_new(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                     dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = dao_sess_task_of(pstC, pstArgs, pstErr);
  bool_t bOn = DM_TRUE;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  dao_sb_st stLbl;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL == pstT)
  {
    return pstErr->eCode;
  }
  if (DM_FALSE == dao_state_task_is_open(pstT))
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "task %s is closed", pstT->pcId);
  }
  if (DM_TRUE == dao_arg_has(pstArgs, "try_new"))
  {
    bOn = dao_arg_bool(pstArgs, "try_new");
  }
  pstEv = dao_json_new_obj();
  dao_jset_bool(pstEv, "try_new", bOn);
  dao_jset_opt_str(pstEv, "note", dao_arg_opt_str(pstArgs, "note"));
  eRc = dao_cctx_emit(pstC, "try_new_marked", pstT->pcId, pstEv, pstErr);
  dao_json_free(pstEv);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  dao_sb_init(&stLbl);
  (void)dao_actor_label(pstC->pstActor, &stLbl);
  pstOut = dao_json_new_obj();
  dao_jset_str(pstOut, "task", pstT->pcId);
  dao_jset_bool(pstOut, "try_new", bOn);
  dao_jset_str(pstOut, "by", stLbl.pcData);
  dao_sb_free(&stLbl);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_search(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcQuery = NULL;
  const char *pcLayer = dao_arg_opt_str(pstArgs, "layer");
  const char *pcDom = dao_arg_opt_str(pstArgs, "domain");
  const char *pcTask = dao_arg_opt_str(pstArgs, "task");
  double dLim = 0.0;
  dao_search_filter_st stF;
  dao_search_result_st stRes;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstHits = NULL;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  eRc = dao_arg_req_str(pstArgs, "query", "query", &pcQuery, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  memset(&stF, 0, sizeof(stF));
  stF.eLayer = (NULL != pcLayer) ? dao_layer_parse(pcLayer) : DAO_LAYER_NONE;
  if ((NULL != pcLayer) && (DAO_LAYER_NONE == stF.eLayer))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "unknown layer: %s", pcLayer);
  }
  if (NULL != pcTask)
  {
    const dao_task_st *pstTask = dao_state_find_task(pstC->pstState, pcTask);
    if (NULL == pstTask)
    {
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "task not found: %s", pcTask);
    }
    if ((DAO_LAYER_NONE != dao_sess_current_layer(pstTask)) && (DAO_LAYER_SHI != stF.eLayer))
    {
      return dao_rec_search_task(pstC, pstTask, pstArgs, ppstOut, pstErr);
    }
  }
  if (NULL != pcDom)
  {
    stF.bFilterDomain = DM_TRUE;
    stF.u8Domain = (0 == strcmp(pcDom, "\xe4\xbd\x93")) ? DAO_DOMAIN_TI : DAO_DOMAIN_YONG;
  }
  {
    dao_sb_st stPostPrefix;
    dao_sb_init(&stPostPrefix);
    (void)dao_actor_post(pstC->pstActor->pcName, &stPostPrefix);
    stF.pcPost = (stPostPrefix.uLen > 0u) ? stPostPrefix.pcData : pstC->pstActor->pcName;
    stF.pcSubtask = dao_arg_opt_str(pstArgs, "subtask");
    stF.bAllRoles =
        (DM_TRUE == dao_arg_has(pstArgs, "all_roles"))
            ? dao_arg_bool(pstArgs, "all_roles")
            : (((DAO_ROLE_DIRECTOR == pstC->pstActor->eRole) ||
                (DAO_ROLE_USER == pstC->pstActor->eRole))
                   ? DM_TRUE
                   : DM_FALSE);
    stF.pcPackId = dao_arg_opt_str(pstArgs, "pack");
    stF.pcAnchorDao = dao_arg_opt_str(pstArgs, "anchor");
    stF.uLimit = (DM_TRUE == dao_arg_f64(pstArgs, "limit", &dLim)) ? (size_t)dLim : 10u;
    stF.pstCfg = pstC->pstCfg;
    stF.pstScores = dao_cctx_scores(pstC);

    eRc = dao_search_run(pstC->pstLib, pcQuery, &stF, &stRes);
    dao_sb_free(&stPostPrefix);
  }
  if (DAO_ERR_OK != eRc)
  {
    return dao_err_set(pstErr, eRc, "search failed");
  }
  pstOut = dao_json_new_obj();
  pstHits = dao_json_new_arr();
  for (uIdx = 0u; uIdx < stRes.uLen; uIdx++)
  {
    dao_json_st *pstRow = dao_session_card_summary(pstC, stRes.pstItems[uIdx].pstCard);
    dao_jset_sv(pstRow, "parent", &stRes.pstItems[uIdx].pstCard->stParents);
    dao_jset_num(pstRow, "matching", stRes.pstItems[uIdx].dMatching);
    dao_jset_num(pstRow, "rank_score", stRes.pstItems[uIdx].dScore);
    dao_jset_opt_str(pstRow, "pinned_by", stRes.pstItems[uIdx].pcPinnedBy);
    (void)dao_json_arr_push(pstHits, pstRow);
  }
  if ((NULL != pcTask) && (DM_FALSE == pstC->bReadOnly))
  {
    dao_json_st *pstEv = dao_json_new_obj();
    dao_jset_str(pstEv, "query", pcQuery);
    dao_jset_opt_str(pstEv, "layer", pcLayer);
    (void)dao_cctx_emit(pstC, "searched", pcTask, pstEv, pstErr);
    dao_json_free(pstEv);
  }
  dao_jset_int(pstOut, "count", (int64)stRes.uLen);
  (void)dao_json_obj_set(pstOut, "hits", pstHits);
  dao_search_result_free(&stRes);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static bool_t dao__view_is_closing_fence(dm_in const char *pcTrim, dm_in size_t uTl, dm_in char cCh)
{
  size_t uCnt = 0u;
  size_t uIdx = 0u;

  while ((uCnt < uTl) && (pcTrim[uCnt] == cCh))
  {
    uCnt++;
  }
  if (uCnt < 3u)
  {
    return DM_FALSE;
  }
  for (uIdx = uCnt; uIdx < uTl; uIdx++)
  {
    if ((' ' != pcTrim[uIdx]) && ('\t' != pcTrim[uIdx]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static void dao__view_strip_mermaid(dm_in const char *pcIn, dm_out dao_sb_st *pstOut,
                                    dm_out bool_t *pbOmitted)
{
  static const char s_acStub[] =
      "<!-- [mermaid omitted; pass full=true / --full to view] -->\n";
  const char *pcCur = (NULL != pcIn) ? pcIn : "";
  bool_t bInMermaid = DM_FALSE;
  char cOtherFence = '\0';
  bool_t bOmitted = DM_FALSE;

  dao_sb_clear(pstOut);
  if (NULL != pbOmitted)
  {
    *pbOmitted = DM_FALSE;
  }
  while ('\0' != *pcCur)
  {
    const char *pcNl = strchr(pcCur, '\n');
    size_t uLineWithNl = (NULL != pcNl) ? (size_t)((pcNl - pcCur) + 1) : strlen(pcCur);
    size_t uLl = (NULL != pcNl) ? (size_t)(pcNl - pcCur) : uLineWithNl;
    const char *pcTrim = pcCur;
    size_t uTl = 0u;

    while ((uLl > 0u) && ('\r' == pcCur[uLl - 1u]))
    {
      uLl--;
    }
    uTl = uLl;
    while ((uTl > 0u) && ((' ' == *pcTrim) || ('\t' == *pcTrim)))
    {
      pcTrim++;
      uTl--;
    }

    if (DM_TRUE == bInMermaid)
    {
      if (DM_TRUE == dao__view_is_closing_fence(pcTrim, uTl, '`'))
      {
        bInMermaid = DM_FALSE;
      }
    }
    else if ('\0' != cOtherFence)
    {
      (void)dao_sb_append_n(pstOut, pcCur, uLineWithNl);
      if (DM_TRUE == dao__view_is_closing_fence(pcTrim, uTl, cOtherFence))
      {
        cOtherFence = '\0';
      }
    }
    else if ((uTl >= 10u) && (0 == dao_strncasecmp(pcTrim, "```mermaid", 10u)) &&
             ((10u == uTl) || (0 != isspace((unsigned char)pcTrim[10]))))
    {
      bInMermaid = DM_TRUE;
      bOmitted = DM_TRUE;
      (void)dao_sb_append(pstOut, s_acStub);
    }
    else
    {
      if ((uTl >= 3u) && ((('`' == pcTrim[0]) && ('`' == pcTrim[1]) && ('`' == pcTrim[2])) ||
                          (('~' == pcTrim[0]) && ('~' == pcTrim[1]) && ('~' == pcTrim[2]))))
      {
        cOtherFence = pcTrim[0];
      }
      (void)dao_sb_append_n(pstOut, pcCur, uLineWithNl);
    }

    if (NULL == pcNl)
    {
      break;
    }
    pcCur = pcNl + 1u;
  }
  if (NULL != pbOmitted)
  {
    *pbOmitted = bOmitted;
  }
  return;
}

dao_err_code_et dao_eng_view(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                             dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcId = NULL;
  const char *pcTask = dao_arg_opt_str(pstArgs, "task");
  bool_t bFull = dao_arg_bool(pstArgs, "full");
  bool_t bMermaidOmitted = DM_FALSE;
  const dao_card_st *pstCard = NULL;
  dao_json_st *pstOut = NULL;
  dao_sb_st stBody;
  dao_sv_st stWantSecs;
  dao_sv_st stOtherSecs;
  dao_err_code_et eRc = DAO_ERR_OK;

  eRc = dao_arg_req_str(pstArgs, "id", "card id", &pcId, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstCard = dao_lib_get(pstC->pstLib, pcId);
  if (NULL == pstCard)
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "card not found: %s", pcId);
  }
  if ((NULL != pcTask) && (DM_FALSE == pstC->bReadOnly))
  {
    dao_json_st *pstEv = dao_json_new_obj();
    dao_jset_str(pstEv, "card", pcId);
    (void)dao_cctx_emit(pstC, "viewed", pcTask, pstEv, pstErr);
    dao_json_free(pstEv);
  }
  dao_sb_init(&stBody);
  dao_sv_init(&stWantSecs);
  dao_sv_init(&stOtherSecs);
  dao_arg_list(pstArgs, "sections", &stWantSecs);
  if (DM_TRUE == bFull)
  {
    (void)dao_card_format(pstCard, NULL, DM_FALSE, DM_TRUE, &stBody);
  }
  else
  {
    dao_sb_st stFiltered;
    (void)dao_card_format_sections(pstCard, (stWantSecs.uLen > 0u) ? &stWantSecs : NULL, &stBody,
                                   &stOtherSecs);
    dao_sb_init(&stFiltered);
    dao__view_strip_mermaid(stBody.pcData, &stFiltered, &bMermaidOmitted);
    if (DM_TRUE == bMermaidOmitted)
    {
      dao_sb_free(&stBody);
      stBody = stFiltered;
    }
    else
    {
      dao_sb_free(&stFiltered);
    }
  }
  pstOut = dao_session_card_summary(pstC, pstCard);
  dao_jset_bool(pstOut, "full", bFull);
  dao_jset_bool(pstOut, "mermaid_omitted", bMermaidOmitted);
  dao_jset_str(pstOut, "path", pstCard->pcRelPath);
  dao_jset_sv(pstOut, "parent", &pstCard->stParents);
  dao_jset_sv(pstOut, "uses_cards", &pstCard->stUses);
  dao_jset_sv(pstOut, "checklist", &pstCard->stChecklist);
  dao_jset_sv(pstOut, "other_sections", &stOtherSecs);
  dao_jset_str(pstOut, "body", (NULL != stBody.pcData) ? stBody.pcData : "");
  if (pstCard->stMustRead.uLen > 0u)
  {
    dao_jset_sv(pstOut, "must_read", &pstCard->stMustRead);
  }
  if ((DM_TRUE == dao_arg_bool(pstArgs, "expand_must")) && (pstCard->stMustRead.uLen > 0u))
  {
    dao_json_st *pstExp = dao_json_new_arr();
    size_t uUsed = 0u;
    size_t uMaxBytes = 12288u;
    bool_t bTrunc = DM_FALSE;
    size_t uM = 0u;
    dao_sb_st stSubBody;
    dao_sv_st stSubOther;

    dao_sb_init(&stSubBody);
    dao_sv_init(&stSubOther);
    for (uM = 0u; uM < pstCard->stMustRead.uLen; uM++)
    {
      const dao_card_st *pstMc = dao_lib_get(pstC->pstLib, pstCard->stMustRead.ppcItems[uM]);
      dao_json_st *pstRow = NULL;
      if (NULL == pstMc)
      {
        continue;
      }
      dao_sb_clear(&stSubBody);
      dao_sv_free(&stSubOther);
      dao_sv_init(&stSubOther);
      (void)dao_card_format_sections(pstMc, NULL, &stSubBody, &stSubOther);
      if (DM_FALSE == bFull)
      {
        dao_sb_st stSubFilt;
        bool_t bSubOm = DM_FALSE;
        dao_sb_init(&stSubFilt);
        dao__view_strip_mermaid(stSubBody.pcData, &stSubFilt, &bSubOm);
        if (DM_TRUE == bSubOm)
        {
          dao_sb_free(&stSubBody);
          stSubBody = stSubFilt;
        }
        else
        {
          dao_sb_free(&stSubFilt);
        }
      }
      if (uUsed + stSubBody.uLen > uMaxBytes)
      {
        bTrunc = DM_TRUE;
        break;
      }
      uUsed += stSubBody.uLen;
      pstRow = dao_json_new_obj();
      dao_jset_str(pstRow, "id", pstMc->pcId);
      dao_jset_str(pstRow, "title", pstMc->pcTitle);
      dao_jset_str(pstRow, "body", (NULL != stSubBody.pcData) ? stSubBody.pcData : "");
      (void)dao_json_arr_push(pstExp, pstRow);
      if ((NULL != pcTask) && (DM_FALSE == pstC->bReadOnly))
      {
        dao_json_st *pstEv = dao_json_new_obj();
        dao_jset_str(pstEv, "card", pstMc->pcId);
        (void)dao_cctx_emit(pstC, "viewed", pcTask, pstEv, pstErr);
        dao_json_free(pstEv);
      }
    }
    dao_sv_free(&stSubOther);
    dao_sb_free(&stSubBody);
    (void)dao_json_obj_set(pstOut, "must_read_expanded", pstExp);
    if (DM_TRUE == bTrunc)
    {
      dao_jset_bool(pstOut, "must_read_truncated", DM_TRUE);
    }
  }
  dao_sv_free(&stWantSecs);
  dao_sv_free(&stOtherSecs);
  dao_sb_free(&stBody);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_compare(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcTask = dao_arg_opt_str(pstArgs, "task");
  dao_sv_st stIds;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstArr = NULL;
  size_t uIdx = 0u;

  dao_sv_init(&stIds);
  dao_arg_list(pstArgs, "ids", &stIds);
  if (0u == stIds.uLen)
  {
    dao_sv_free(&stIds);
    return dao_err_set(pstErr, DAO_ERR_ARGS, "missing ids");
  }
  pstOut = dao_json_new_obj();
  pstArr = dao_json_new_arr();
  for (uIdx = 0u; uIdx < stIds.uLen; uIdx++)
  {
    const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, stIds.ppcItems[uIdx]);
    if (NULL == pstCard)
    {
      dao_sv_free(&stIds);
      dao_json_free(pstArr);
      dao_json_free(pstOut);
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "card not found: %s", stIds.ppcItems[uIdx]);
    }
    if ((NULL != pcTask) && (DM_FALSE == pstC->bReadOnly))
    {
      dao_json_st *pstEv = dao_json_new_obj();
      dao_jset_str(pstEv, "card", pstCard->pcId);
      (void)dao_cctx_emit(pstC, "viewed", pcTask, pstEv, pstErr);
      dao_json_free(pstEv);
    }
    (void)dao_json_arr_push(pstArr, dao_session_card_summary(pstC, pstCard));
  }
  dao_sv_free(&stIds);
  dao_jset_int(pstOut, "count", (int64)pstArr->u.stArr.uLen);
  (void)dao_json_obj_set(pstOut, "cards", pstArr);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

dao_err_code_et dao_eng_preview(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                                dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcId = NULL;
  const char *pcTask = dao_arg_opt_str(pstArgs, "task");
  const dao_card_st *pstCard = NULL;
  dao_sv_st stDesc;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstKids = NULL;
  size_t uIdx = 0u;
  dao_err_code_et eRc = DAO_ERR_OK;

  eRc = dao_arg_req_str(pstArgs, "id", "card id", &pcId, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  pstCard = dao_lib_get(pstC->pstLib, pcId);
  if (NULL == pstCard)
  {
    return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "card not found: %s", pcId);
  }
  if ((NULL != pcTask) && (DM_FALSE == pstC->bReadOnly))
  {
    dao_json_st *pstEv = dao_json_new_obj();
    dao_jset_str(pstEv, "card", pcId);
    (void)dao_cctx_emit(pstC, "viewed", pcTask, pstEv, pstErr);
    dao_json_free(pstEv);
  }
  dao_sv_init(&stDesc);
  dao_session_descendants(pstC->pstLib, pcId, &stDesc);
  pstOut = dao_json_new_obj();
  pstKids = dao_json_new_arr();
  for (uIdx = 0u; uIdx < stDesc.uLen; uIdx++)
  {
    const dao_card_st *pstK = dao_lib_get(pstC->pstLib, stDesc.ppcItems[uIdx]);
    if (NULL != pstK)
    {
      (void)dao_json_arr_push(pstKids, dao_session_card_summary(pstC, pstK));
    }
  }
  dao_sv_free(&stDesc);
  (void)dao_json_obj_set(pstOut, "card", dao_session_card_summary(pstC, pstCard));
  dao_jset_int(pstOut, "count", (int64)pstKids->u.stArr.uLen);
  (void)dao_json_obj_set(pstOut, "descendants", pstKids);
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static bool_t dao__usage_task_owned(dm_in const dao_call_ctx_st *pstC,
                                    dm_in const dao_task_st *pstT)
{
  const char *pcMe = pstC->pstActor->pcName;

  if ((NULL == pstT) || (DM_FALSE == dao_state_task_is_open(pstT)))
  {
    return DM_FALSE;
  }
  if (DAO_ROLE_DIRECTOR == pstC->pstActor->eRole)
  {
    if ((NULL == pstT->pcDomain) || (0 != strcmp(pstT->pcDomain, "\xe4\xbd\x93")))
    {
      return DM_FALSE;
    }
  }
  if ((NULL != pcMe) && ('\0' != pcMe[0]))
  {
    return ((NULL != pstT->pcPost) && (0 == strcmp(pstT->pcPost, pcMe))) ? DM_TRUE : DM_FALSE;
  }
  return (pstT->stActor.eRole == pstC->pstActor->eRole) ? DM_TRUE : DM_FALSE;
}

static const dao_task_st *dao__usage_resolve_target(dm_in const dao_call_ctx_st *pstC,
                                                    dm_in const dao_json_st *pstArgs,
                                                    dm_out const char **ppcReasonCode,
                                                    dm_out const char **ppcReason,
                                                    dm_out const char **ppcReqTask)
{
  const char *pcId = dao_arg_opt_str(pstArgs, "task");
  const dao_task_st *pstBest = NULL;
  size_t uIdx = 0u;

  *ppcReasonCode = NULL;
  *ppcReason = NULL;
  *ppcReqTask = pcId;
  if (NULL != pcId)
  {
    const dao_task_st *pstGiven = dao_state_find_task(pstC->pstState, pcId);
    if (NULL == pstGiven)
    {
      *ppcReasonCode = "EXPLICIT_TASK_NOT_FOUND";
      *ppcReason = "explicit task not found; refusing to fall back to another open task";
      return NULL;
    }
    if (NULL != pstGiven->pcAbandoned)
    {
      *ppcReasonCode = "EXPLICIT_TASK_ABANDONED";
      *ppcReason = "explicit task is abandoned; refusing to fall back to another open task";
      return NULL;
    }
    if (DM_TRUE == pstGiven->bHasFinish)
    {
      *ppcReasonCode = "EXPLICIT_TASK_CLOSED";
      *ppcReason = "explicit task is already finished/closed; refusing to fall back to another open task";
      return NULL;
    }
    if (DAO_ROLE_DIRECTOR == pstC->pstActor->eRole)
    {
      if ((NULL == pstGiven->pcDomain) || (0 != strcmp(pstGiven->pcDomain, "\xe4\xbd\x93")))
      {
        *ppcReasonCode = "EXPLICIT_TASK_NOT_WRITABLE";
        *ppcReason =
            "explicit task is not a writable ti maintenance task for director; refusing to fall back";
        return NULL;
      }
    }
    if (DM_FALSE == dao__usage_task_owned(pstC, pstGiven))
    {
      *ppcReasonCode = "EXPLICIT_TASK_NOT_OWNED";
      *ppcReason =
          "explicit task is not owned by current actor; refusing to fall back to another open task";
      return NULL;
    }
    return pstGiven;
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    if ((DM_TRUE == dao__usage_task_owned(pstC, pstT)) &&
        ((NULL == pstBest) || (pstT->i64Started >= pstBest->i64Started)))
    {
      pstBest = pstT;
    }
  }
  if (NULL == pstBest)
  {
    *ppcReasonCode = "NO_OPEN_TASK";
    *ppcReason = (DAO_ROLE_DIRECTOR == pstC->pstActor->eRole)
                     ? "no open ti maintenance task for director"
                     : "no open task for current actor";
  }
  return pstBest;
}

dao_err_code_et dao_eng_usage(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                              dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const dao_task_st *pstT = NULL;
  double dTok = 0.0;
  double dSec = 0.0;
  double dCost = 0.0;
  double dCur = 0.0;
  double dPeak = 0.0;
  double dCompact = 0.0;
  double dTurns = 0.0;
  bool_t bHasTok = dao_arg_f64(pstArgs, "tokens", &dTok);
  bool_t bHasSec = dao_arg_f64(pstArgs, "seconds", &dSec);
  bool_t bHasCost = dao_arg_f64(pstArgs, "cost_usd", &dCost);
  bool_t bHasCur = dao_arg_f64(pstArgs, "current_context", &dCur);
  bool_t bHasPeak = dao_arg_f64(pstArgs, "peak_context", &dPeak);
  bool_t bHasCompact = dao_arg_f64(pstArgs, "compact_count", &dCompact);
  bool_t bHasTurns = dao_arg_f64(pstArgs, "turns", &dTurns);
  const char *pcSid = dao_arg_opt_str(pstArgs, "session_id");
  const char *pcTranscript = dao_arg_opt_str(pstArgs, "transcript");
  const char *pcConvId = dao_arg_opt_str(pstArgs, "conversation_id");
  const char *pcHost = dao_arg_opt_str(pstArgs, "host");
  bool_t bAdd = dao_arg_bool(pstArgs, "add");
  bool_t bProbed = DM_FALSE;
  dao_probe_res_st stProbe;
  dao_json_st *pstEv = NULL;
  dao_json_st *pstOut = NULL;
  uint64 u64NewCur = 0u;
  uint64 u64NewPeak = 0u;
  uint32 u32NewCompact = 0u;
  dao_ctx_zone_et eZone = DAO_ZONE_GREEN;
  dao_err_code_et eRc = DAO_ERR_OK;

  memset(&stProbe, 0, sizeof(stProbe));
  if ((NULL != pcTranscript) || (NULL != pcConvId) || (NULL != pcHost))
  {
    dao_probe_locate_req_st stLocReq;
    memset(&stLocReq, 0, sizeof(stLocReq));
    stLocReq.pcExplicit = pcTranscript;
    stLocReq.pcConversationId = pcConvId;
    stLocReq.pcHost = pcHost;
    stLocReq.pcCwd = dao_arg_opt_str(pstArgs, "work_cwd");
    stLocReq.pcOrchestrator = dao_arg_opt_str(pstArgs, "orchestrator");
    bProbed = dao_probe_run_ex(&stLocReq, &pstC->pstCfg->stCtxHealth, pstC->pcRoot, &stProbe, NULL);
    if (DM_TRUE == bProbed)
    {
      if (DM_FALSE == bHasCur)
      {
        bHasCur = DM_TRUE;
        dCur = (double)stProbe.u64CurrentContext;
      }
      if (DM_FALSE == bHasPeak)
      {
        bHasPeak = DM_TRUE;
        dPeak = (double)stProbe.u64PeakContext;
      }
      if (DM_FALSE == bHasCompact)
      {
        bHasCompact = DM_TRUE;
        dCompact = (double)stProbe.u32Compacts;
      }
      if (DM_FALSE == bHasTurns)
      {
        bHasTurns = DM_TRUE;
        dTurns = (double)stProbe.u32Turns;
      }
      if ((NULL == pcSid) && ('\0' != stProbe.acSessionId[0]))
      {
        pcSid = stProbe.acSessionId;
      }
    }
  }

  if ((DM_FALSE == bHasTok) && (DM_FALSE == bHasSec) && (DM_FALSE == bHasCost) &&
      (DM_FALSE == bHasCur) && (DM_FALSE == bHasPeak) && (DM_FALSE == bHasCompact) &&
      (DM_FALSE == bHasTurns) && (NULL == pcSid))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "usage requires at least one metric field");
  }
  if (((DM_TRUE == bHasTok) && ((dTok < 0.0) || (0 == isfinite(dTok)))) ||
      ((DM_TRUE == bHasSec) && ((dSec < 0.0) || (0 == isfinite(dSec)))) ||
      ((DM_TRUE == bHasCost) && ((dCost < 0.0) || (0 == isfinite(dCost)))) ||
      ((DM_TRUE == bHasCur) && ((dCur < 0.0) || (0 == isfinite(dCur)))) ||
      ((DM_TRUE == bHasPeak) && ((dPeak < 0.0) || (0 == isfinite(dPeak)))) ||
      ((DM_TRUE == bHasCompact) && ((dCompact < 0.0) || (0 == isfinite(dCompact)))) ||
      ((DM_TRUE == bHasTurns) && ((dTurns < 0.0) || (0 == isfinite(dTurns)))))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "usage numbers must be non-negative finite");
  }
  {
    const dao_json_st *pstTaskArg = dao_json_obj_get(pstArgs, "task");
    if ((NULL != pstTaskArg) && (DAO_JSON_STR != pstTaskArg->eType))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "usage task must be a non-null string");
    }
  }
  {
    const char *pcReasonCode = NULL;
    const char *pcReason = NULL;
    const char *pcReqTask = NULL;
    pstT = dao__usage_resolve_target(pstC, pstArgs, &pcReasonCode, &pcReason, &pcReqTask);
    if (NULL == pstT)
    {
      pstOut = dao_json_new_obj();
      dao_jset_bool(pstOut, "recorded", DM_FALSE);
      if (NULL != pcReasonCode)
      {
        dao_jset_str(pstOut, "reason_code", pcReasonCode);
      }
      dao_jset_str(pstOut, "reason",
                   (NULL != pcReason) ? pcReason : "no open task for current actor");
      if (NULL != pcReqTask)
      {
        dao_jset_str(pstOut, "requested_task", pcReqTask);
      }
      *ppstOut = pstOut;
      return DAO_ERR_OK;
    }
  }
  u64NewCur = (DM_TRUE == bHasCur) ? (uint64)dCur : pstT->stUsage.u64CurrentContext;
  u64NewPeak = pstT->stUsage.u64PeakContext;
  if ((DM_TRUE == bHasPeak) && ((DM_FALSE == bAdd) || ((uint64)dPeak > u64NewPeak)))
  {
    u64NewPeak = (uint64)dPeak;
  }
  if (DM_TRUE == bHasCompact)
  {
    u32NewCompact =
        (DM_TRUE == bAdd) ? (pstT->stUsage.u32CompactCount + (uint32)dCompact) : (uint32)dCompact;
  }
  else
  {
    u32NewCompact = pstT->stUsage.u32CompactCount;
  }
  eZone = dao_probe_eval_zone(u32NewCompact, u64NewPeak, &pstC->pstCfg->stCtxHealth);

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
  if (DM_TRUE == bHasCur)
  {
    dao_jset_int(pstEv, "current_context", (int64)dCur);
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
  {
    char acUsageMod[64];
    const char *pcEffHost =
        ((DM_TRUE == bProbed) && ('\0' != stProbe.acHost[0])) ? stProbe.acHost : pcHost;
    uint64 u64RepWin = (DM_TRUE == bProbed) ? stProbe.u64ContextWindow : 0u;
    uint64 u64EffWin = 0u;
    uint64 u64WarnThr = 0u;
    dao_probe_resolve_model(pstArgs, pstT, (DM_TRUE == bProbed) ? &stProbe : NULL, acUsageMod);
    if ('\0' != acUsageMod[0])
    {
      dao_jset_str(pstEv, "model", acUsageMod);
    }
    dao_jset_str(pstEv, "zone", dao_probe_zone_str(eZone));
    dao_jset_opt_str(pstEv, "session_id", pcSid);
    dao_jset_bool(pstEv, "add", bAdd);
    eRc = dao_cctx_emit(pstC, "usage", pstT->pcId, pstEv, pstErr);
    dao_json_free(pstEv);
    if (DAO_ERR_OK != eRc)
    {
      return eRc;
    }
    u64EffWin = dao_probe_effective_window_ex(pcEffHost, acUsageMod, u64RepWin,
                                              &pstC->pstCfg->stCtxHealth);
    u64WarnThr = dao_probe_pre_compact_threshold_ex(pcEffHost, acUsageMod, u64RepWin,
                                                    &pstC->pstCfg->stCtxHealth);
    pstOut = dao_json_new_obj();
    dao_jset_bool(pstOut, "recorded", DM_TRUE);
    dao_jset_str(pstOut, "task", pstT->pcId);
    dao_jset_int(pstOut, "current_context", (int64)u64NewCur);
    dao_jset_int(pstOut, "peak_context", (int64)u64NewPeak);
    dao_jset_int(pstOut, "compact_count", (int64)u32NewCompact);
    dao_jset_str(pstOut, "context_zone", dao_probe_zone_str(eZone));
    dao_jset_bool(pstOut, "overweight", (u32NewCompact >= 1u) ? DM_TRUE : DM_FALSE);
    if (u64EffWin > 0u)
    {
      dao_jset_int(pstOut, "context_window", (int64)u64EffWin);
    }
    if (u64WarnThr > 0u)
    {
      dao_jset_int(pstOut, "warn_threshold", (int64)u64WarnThr);
    }
    if ((NULL != pcEffHost) && ('\0' != pcEffHost[0]))
    {
      dao_jset_str(pstOut, "host", pcEffHost);
    }
    {
      char acOrch[32];
      char acRuntime[32];
      if ((DM_TRUE == bProbed) && ('\0' != stProbe.acOrchestrator[0]))
      {
        (void)snprintf(acOrch, sizeof(acOrch), "%s", stProbe.acOrchestrator);
      }
      else
      {
        dao_probe_detect_orchestrator(dao_arg_opt_str(pstArgs, "orchestrator"), acOrch,
                                      sizeof(acOrch));
      }
      if ((NULL != pcEffHost) && ('\0' != pcEffHost[0]))
      {
        (void)snprintf(acRuntime, sizeof(acRuntime), "%s", pcEffHost);
      }
      else if ((DM_TRUE == bProbed) && ('\0' != stProbe.acRuntime[0]))
      {
        (void)snprintf(acRuntime, sizeof(acRuntime), "%s", stProbe.acRuntime);
      }
      else
      {
        dao_probe_detect_runtime(pcHost, NULL, NULL, DM_FALSE, acRuntime, sizeof(acRuntime));
      }
      dao_jset_str(pstOut, "orchestrator", acOrch);
      dao_jset_str(pstOut, "runtime", acRuntime);
      dao_probe_build_active_harness(pstC->pstCfg, acOrch, acRuntime, pstOut);
    }
    if (u64NewCur >= u64WarnThr)
    {
      dao_jset_str(pstOut, "pre_compact_alert", "PRE_COMPACT_SYNC_ADVISED");
    }
  }
  if (DAO_ZONE_RED == eZone)
  {
    dao_jset_str(pstOut, "handoff_alert", "RED_ZONE_HANDOFF_REQUIRED");
  }
  if ((DM_TRUE == bProbed) && ('\0' != stProbe.acProbeSource[0]))
  {
    dao_jset_str(pstOut, "probe_source", stProbe.acProbeSource);
  }
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}

static void dao__sb_cap_utf8(dm_io dao_sb_st *pstSb, dm_in size_t uMaxBytes)
{
  size_t uCut = 0u;
  const char *pcTail = "\n...(truncated)";
  size_t uTailLen = strlen(pcTail);

  if ((NULL == pstSb) || (NULL == pstSb->pcData))
  {
    return;
  }
  if (pstSb->uLen <= uMaxBytes)
  {
    dao_utf8_trim_tail(pstSb->pcData);
    pstSb->uLen = strlen(pstSb->pcData);
    return;
  }
  uCut = (uMaxBytes > uTailLen) ? (uMaxBytes - uTailLen) : 0u;
  while ((uCut > 0u) && (0x80u == (((unsigned char)pstSb->pcData[uCut]) & 0xC0u)))
  {
    uCut--;
  }
  pstSb->pcData[uCut] = '\0';
  dao_utf8_trim_tail(pstSb->pcData);
  pstSb->uLen = strlen(pstSb->pcData);
  if (uMaxBytes >= uTailLen)
  {
    (void)dao_sb_append_n(pstSb, pcTail, uTailLen);
  }
  return;
}

static void dao__append_state_file_brief(dm_in const dao_call_ctx_st *pstC,
                                         dm_in const char *pcStateFile, dm_io dao_sb_st *pstMd)
{
  dao_sb_st stAbs;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  size_t uCopy = 0u;
  const void *pvNul = NULL;
  dao_sb_st stEx;

  if ((NULL == pcStateFile) || ('\0' == pcStateFile[0]))
  {
    return;
  }
  dao_sb_init(&stAbs);
  (void)dao_cctx_resolve(pstC, pcStateFile, &stAbs);
  if ((NULL == stAbs.pcData) || (DM_FALSE == dao_plat_path_exists(stAbs.pcData)))
  {
    (void)dao_sb_appendf(pstMd, "- 状态文件: %s (missing)\n", pcStateFile);
    dao_sb_free(&stAbs);
    return;
  }
  if ((DM_FALSE == dao_plat_path_is_file(stAbs.pcData)) ||
      (DM_OK != dm_fs_read_file(stAbs.pcData, (size_t)1024u * 1024u, &pcRaw, &uRawLen)))
  {
    (void)dao_sb_appendf(pstMd, "- 状态文件: %s (unreadable)\n", pcStateFile);
    dao_sb_free(&stAbs);
    return;
  }
  dao_sb_free(&stAbs);
  if ((NULL == pcRaw) || (0u == uRawLen))
  {
    (void)dao_sb_appendf(pstMd, "- 状态文件: %s (empty)\n", pcStateFile);
    if (NULL != pcRaw)
    {
      dm_free(pcRaw);
    }
    return;
  }
  uCopy = (uRawLen > 960u) ? 960u : uRawLen;
  pvNul = memchr(pcRaw, '\0', uCopy);
  if (NULL != pvNul)
  {
    uCopy = (size_t)((const char *)pvNul - pcRaw);
  }
  dao_sb_init(&stEx);
  (void)dao_sb_append_n(&stEx, pcRaw, uCopy);
  dm_free(pcRaw);
  dao__sb_cap_utf8(&stEx, 900u);
  if ((NULL != stEx.pcData) && (DM_FALSE == dao_utf8_valid(stEx.pcData, stEx.uLen)))
  {
    (void)dao_sb_appendf(pstMd, "- 状态文件: %s (unreadable)\n", pcStateFile);
    dao_sb_free(&stEx);
    return;
  }
  while ((stEx.uLen > 0u) && (('\n' == stEx.pcData[stEx.uLen - 1u]) ||
                              ('\r' == stEx.pcData[stEx.uLen - 1u])))
  {
    stEx.pcData[--stEx.uLen] = '\0';
  }
  (void)dao_sb_appendf(pstMd, "- 状态文件: %s\n%s\n", pcStateFile,
                       (NULL != stEx.pcData) ? stEx.pcData : "");
  dao_sb_free(&stEx);
  return;
}

static dao_json_st *dao__status_brief_json(dm_io dao_call_ctx_st *pstC, dm_in bool_t bAll,
                                           dm_in int64 i64Now, dm_in const char *pcStateFile,
                                           dm_in const char *pcRosterFile)
{
  dao_json_st *pstOut = dao_json_new_obj();
  dao_json_st *pstOpen = dao_json_new_arr();
  dao_json_st *pstSettled = dao_json_new_arr();
  dao_json_st *pstAlerts = dao_json_new_obj();
  dao_problem_list_st stProbs;
  dao_sb_st stLbl;
  dao_sb_st stMd;
  dao_sb_st stTasksMd;
  dao_sb_st stSettledMd;
  size_t uIdx = 0u;
  size_t uOpenProbs = 0u;
  size_t uForUser = 0u;
  size_t uOverweight = 0u;
  size_t uRedZone = 0u;
  size_t uPreCompactWarn = 0u;
  bool_t bHasState = ((NULL != pcStateFile) && ('\0' != pcStateFile[0])) ? DM_TRUE : DM_FALSE;
  bool_t bHasRoster = ((NULL != pcRosterFile) && ('\0' != pcRosterFile[0])) ? DM_TRUE : DM_FALSE;

  dao_sb_init(&stLbl);
  dao_sb_init(&stMd);
  dao_sb_init(&stTasksMd);
  dao_sb_init(&stSettledMd);
  (void)dao_actor_label(pstC->pstActor, &stLbl);
  (void)dao_sb_appendf(&stMd, "# dao 断点恢复包（%s）\n", stLbl.pcData);

  for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
  {
    const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
    dao_json_st *pstItem = NULL;
    dao_json_st *pstCards = NULL;
    dao_sv_st stChosen;
    int64 i64Idle = 0;
    size_t uK = 0u;
    const char *pcPhase = NULL;
    bool_t bOverweight = DM_FALSE;
    dao_ctx_zone_et eTaskZone = DAO_ZONE_GREEN;
    bool_t bPreWarn = DM_FALSE;

    if (DM_FALSE == dao_state_task_is_open(pstT))
    {
      continue;
    }
    if ((DM_FALSE == bAll) && ((NULL == pstT->pcPost) || (NULL == pstC->pstActor->pcName) ||
                               (0 != strcmp(pstT->pcPost, pstC->pstActor->pcName))))
    {
      continue;
    }
    bOverweight = (pstT->stUsage.u32CompactCount >= 1u) ? DM_TRUE : DM_FALSE;
    if (DM_TRUE == bOverweight)
    {
      uOverweight++;
    }
    eTaskZone = dao_probe_eval_zone(pstT->stUsage.u32CompactCount, pstT->stUsage.u64PeakContext,
                                    &pstC->pstCfg->stCtxHealth);
    {
      const char *pcTMod = ((NULL != pstT->pcModel) && ('\0' != pstT->pcModel[0]))
                               ? pstT->pcModel
                               : pstT->stUsage.acModel;
      bPreWarn = dao_probe_pre_compact_warn_for(pstT->stUsage.u64CurrentContext, pcTMod,
                                                &pstC->pstCfg->stCtxHealth);
    }
    if (DAO_ZONE_RED == eTaskZone)
    {
      uRedZone++;
    }
    if (DM_TRUE == bPreWarn)
    {
      uPreCompactWarn++;
    }
    i64Idle = (i64Now > pstT->i64LastActivity) ? ((i64Now - pstT->i64LastActivity) / 60000) : 0;
    pcPhase = dao_session_phase_zh(pstC, pstT);
    pstItem = dao_json_new_obj();
    pstCards = dao_json_new_arr();
    dao_jset_str(pstItem, "id", pstT->pcId);
    dao_jset_str(pstItem, "episode", pstT->pcEpisode);
    dao_jset_str(pstItem, "subtask", pstT->pcSubtask);
    dao_jset_str(pstItem, "phase", pcPhase);
    dao_jset_str(pstItem, "goal", pstT->pcGoal);
    dao_jset_int(pstItem, "idle_minutes", i64Idle);
    dao_jset_bool(pstItem, "overweight", bOverweight);
    dao_jset_str(pstItem, "context_zone", dao_probe_zone_str(eTaskZone));
    dao_jset_int(pstItem, "current_context", (int64)pstT->stUsage.u64CurrentContext);
    if (DM_TRUE == bPreWarn)
    {
      dao_jset_str(pstItem, "pre_compact_alert", "PRE_COMPACT_SYNC_ADVISED");
    }
    (void)dao_sb_appendf(&stTasksMd, "- [%s] %s/%s (%s, idle %lldm%s): %s\n", pstT->pcId,
                         pstT->pcEpisode, pstT->pcSubtask, pcPhase, (long long)i64Idle,
                         (DM_TRUE == bOverweight) ? ", OVERWEIGHT" : "", pstT->pcGoal);
    dao_sv_init(&stChosen);
    (void)dao_state_task_chosen_cards(pstT, &stChosen);
    for (uK = 0u; uK < stChosen.uLen; uK++)
    {
      const dao_card_st *pstCard = dao_lib_get(pstC->pstLib, stChosen.ppcItems[uK]);
      dao_json_st *pstCobj = dao_json_new_obj();
      dao_jset_str(pstCobj, "id", stChosen.ppcItems[uK]);
      if (NULL != pstCard)
      {
        size_t uC = 0u;
        dao_jset_str(pstCobj, "title", pstCard->pcTitle);
        dao_jset_sv(pstCobj, "checklist", &pstCard->stChecklist);
        (void)dao_sb_appendf(&stTasksMd, "  * %s (%s):", pstCard->pcId, pstCard->pcTitle);
        for (uC = 0u; (uC < pstCard->stChecklist.uLen) && (uC < 4u); uC++)
        {
          (void)dao_sb_appendf(&stTasksMd, " [%zu]%s", uC + 1u, pstCard->stChecklist.ppcItems[uC]);
        }
        (void)dao_sb_append_ch(&stTasksMd, '\n');
      }
      (void)dao_json_arr_push(pstCards, pstCobj);
    }
    dao_sv_free(&stChosen);
    (void)dao_json_obj_set(pstItem, "cards", pstCards);
    (void)dao_json_arr_push(pstOpen, pstItem);
  }
  for (uIdx = 0u; uIdx < pstC->pstState->uSettledLen; uIdx++)
  {
    const dao_settled_st *pstS = &pstC->pstState->pstSettled[uIdx];
    dao_json_st *pstRow = NULL;
    if (NULL != pstS->pcRevoked)
    {
      continue;
    }
    pstRow = dao_json_new_obj();
    dao_jset_str(pstRow, "id", pstS->pcId);
    dao_jset_str(pstRow, "scope", pstS->pcScope);
    dao_jset_str(pstRow, "scope_value", pstS->pcScopeValue);
    dao_jset_str(pstRow, "content", pstS->pcContent);
    (void)dao_json_arr_push(pstSettled, pstRow);
    if (pstSettled->u.stArr.uLen <= 6u)
    {
      (void)dao_sb_appendf(&stSettledMd, "- 既定[%s/%s]: %s\n", pstS->pcScope, pstS->pcScopeValue,
                           pstS->pcContent);
    }
  }
  dao_prob_compute(pstC->pstLib, pstC->pstState, pstC->pstCfg, &stProbs);
  for (uIdx = 0u; uIdx < stProbs.uLen; uIdx++)
  {
    if ((NULL != stProbs.pstItems[uIdx].pcStatus) &&
        (0 == strcmp(stProbs.pstItems[uIdx].pcStatus, "\xe5\xbe\x85\xe5\xa4\x84\xe7\x90\x86")))
    {
      uOpenProbs++;
    }
  }
  dao_prob_list_free(&stProbs);
  for (uIdx = 0u; uIdx < pstC->pstState->uDraftsLen; uIdx++)
  {
    dao_draft_status_st stSt;
    dao_evolve_draft_status(pstC, &pstC->pstState->pstDrafts[uIdx], &stSt);
    if (DAO_DST_AWAIT_USER == stSt.eKind)
    {
      uForUser++;
    }
  }
  if (uRedZone > 0u)
  {
    uint32 u32RComp = (pstC->pstCfg->stCtxHealth.u32RedCompacts > 0u)
                          ? pstC->pstCfg->stCtxHealth.u32RedCompacts
                          : 5u;
    (void)dao_sb_appendf(
        &stMd,
        "HANDOVER_RECOMMENDED: 当前作用域有 %zu 个任务触发红区水位(压缩>=%u次)，"
        "请眼前最小活收口后写独立岗位交接单，由管理者自主调度同模型 0 压缩新会话接班\n",
        uRedZone, (unsigned)u32RComp);
  }
  if (uPreCompactWarn > 0u)
  {
    (void)dao_sb_appendf(
        &stMd,
        "PRE_COMPACT_SYNC_ADVISED: 当前作用域有 %zu 个任务未压缩对话量已达压前提醒线，"
        "请把重要共识与进度整理落盘进白板/STATE.md，为自动压缩打底；不需换人\n",
        uPreCompactWarn);
  }
  {
    dao_json_st *pstTolDebts =
        dao_rework_collect_tolerated_debts_json(pstC->pstState, NULL, NULL);
    size_t uTolDebts = (NULL != pstTolDebts) ? pstTolDebts->u.stArr.uLen : 0u;
    (void)dao_sb_appendf(
        &stMd, "提醒: open_problems=%zu, for_user=%zu, overweight=%zu, tolerated_debts=%zu\n",
        uOpenProbs, uForUser, uOverweight, uTolDebts);
    if (DM_TRUE == bHasRoster)
    {
      (void)dao_sb_appendf(&stMd, "- 花名册: %s\n", pcRosterFile);
    }
    if (DM_TRUE == bHasState)
    {
      dao__append_state_file_brief(pstC, pcStateFile, &stMd);
    }
    if (stTasksMd.uLen > 0u)
    {
      (void)dao_sb_append_n(&stMd, stTasksMd.pcData, stTasksMd.uLen);
    }
    if (stSettledMd.uLen > 0u)
    {
      (void)dao_sb_append_n(&stMd, stSettledMd.pcData, stSettledMd.uLen);
    }
    dao__sb_cap_utf8(&stMd, 3072u);

    dao_jset_int(pstAlerts, "open_problems", (int64)uOpenProbs);
    dao_jset_int(pstAlerts, "for_user", (int64)uForUser);
    dao_jset_int(pstAlerts, "overweight", (int64)uOverweight);
    dao_jset_int(pstAlerts, "red_zone", (int64)uRedZone);
    dao_jset_int(pstAlerts, "pre_compact_warn", (int64)uPreCompactWarn);
    dao_jset_int(pstAlerts, "tolerated_debts", (int64)uTolDebts);
    dao_jset_bool(pstOut, "brief", DM_TRUE);
    dao_jset_str(pstOut, "who", stLbl.pcData);
    (void)dao_json_obj_set(pstOut, "open_tasks", pstOpen);
    (void)dao_json_obj_set(pstOut, "settled", pstSettled);
    (void)dao_json_obj_set(pstOut, "alerts", pstAlerts);
    (void)dao_json_obj_set(pstOut, "tolerated_debts", pstTolDebts);
  }
  if (DM_TRUE == bHasState)
  {
    dao_jset_str(pstOut, "state_file", pcStateFile);
  }
  if (DM_TRUE == bHasRoster)
  {
    dao_jset_str(pstOut, "roster_file", pcRosterFile);
  }
  dao_jset_str(pstOut, "brief_md", (NULL != stMd.pcData) ? stMd.pcData : "");
  dao_sb_free(&stLbl);
  dao_sb_free(&stMd);
  dao_sb_free(&stTasksMd);
  dao_sb_free(&stSettledMd);
  return pstOut;
}

dao_err_code_et dao_eng_status(dm_io dao_call_ctx_st *pstC, dm_in const dao_json_st *pstArgs,
                               dm_out dao_json_st **ppstOut, dm_out dao_error_st *pstErr)
{
  const char *pcTask = dao_arg_opt_str(pstArgs, "task");
  const char *pcStateFile = dao_arg_opt_str(pstArgs, "state_file");
  const char *pcRosterFile = dao_arg_opt_str(pstArgs, "roster_file");
  bool_t bBrief = dao_arg_bool(pstArgs, "brief");
  bool_t bAll = DM_FALSE;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstOpen = NULL;
  dao_sb_st stLbl;
  size_t uIdx = 0u;
  int64 i64Now = dao_cctx_now(pstC);

  bAll = ((DAO_ROLE_DIRECTOR == pstC->pstActor->eRole) ||
          (DAO_ROLE_USER == pstC->pstActor->eRole) || (DAO_ROLE_QC == pstC->pstActor->eRole))
             ? DM_TRUE
             : DM_FALSE;
  if ((NULL == pcTask) && (DM_TRUE == bBrief))
  {
    char acOrch[32];
    char acRuntime[32];
    pstOut = dao__status_brief_json(pstC, bAll, i64Now, pcStateFile, pcRosterFile);
    dao_probe_detect_orchestrator(dao_arg_opt_str(pstArgs, "orchestrator"), acOrch, sizeof(acOrch));
    dao_probe_detect_runtime(dao_arg_opt_str(pstArgs, "host"), NULL, NULL, DM_FALSE, acRuntime,
                             sizeof(acRuntime));
    dao_jset_str(pstOut, "orchestrator", acOrch);
    dao_jset_str(pstOut, "runtime", acRuntime);
    dao_probe_build_active_harness(pstC->pstCfg, acOrch, acRuntime, pstOut);
    *ppstOut = pstOut;
    return DAO_ERR_OK;
  }
  if (NULL != pcTask)
  {
    const dao_task_st *pstT = dao_state_find_task(pstC->pstState, pcTask);
    if (NULL == pstT)
    {
      return dao_err_set(pstErr, DAO_ERR_NOT_FOUND, "task not found: %s", pcTask);
    }
    pstOut = dao_session_task_json(pstC, pstT);
    {
      bool_t bPrevRo = pstC->bReadOnly;
      pstC->bReadOnly = DM_TRUE;
      dao_probe_auto_hook(pstC, pstT, pstArgs, pstOut);
      pstC->bReadOnly = bPrevRo;
    }
    *ppstOut = pstOut;
    return DAO_ERR_OK;
  }
  pstOut = dao_json_new_obj();
  pstOpen = dao_json_new_arr();
  {
    const dao_task_st *pstProbeTarget = NULL;
    for (uIdx = 0u; uIdx < pstC->pstState->uTasksLen; uIdx++)
    {
      const dao_task_st *pstT = &pstC->pstState->pstTasks[uIdx];
      dao_json_st *pstItem = NULL;
      if (DM_FALSE == dao_state_task_is_open(pstT))
      {
        continue;
      }
      if ((DM_FALSE == bAll) && ((NULL == pstT->pcPost) || (NULL == pstC->pstActor->pcName) ||
                                 (0 != strcmp(pstT->pcPost, pstC->pstActor->pcName))))
      {
        continue;
      }
      if (NULL == pstProbeTarget)
      {
        pstProbeTarget = pstT;
      }
      pstItem = dao_session_task_json(pstC, pstT);
      if (DM_TRUE == bAll)
      {
        int64 i64Idle =
            (i64Now > pstT->i64LastActivity) ? ((i64Now - pstT->i64LastActivity) / 60000) : 0;
        dao_jset_int(pstItem, "idle_minutes", i64Idle);
      }
      (void)dao_json_arr_push(pstOpen, pstItem);
    }
    dao_sb_init(&stLbl);
    (void)dao_actor_label(pstC->pstActor, &stLbl);
    (void)dao_json_obj_set(pstOut, "open_tasks", pstOpen);
    dao_jset_str(pstOut, "who", stLbl.pcData);
    dao_jset_sv(pstOut, "records_bad_lines", &pstC->pstState->stBadLines);
    (void)dao_json_obj_set(pstOut, "tolerated_debts",
                           dao_rework_collect_tolerated_debts_json(pstC->pstState, NULL, NULL));
    dao_sb_free(&stLbl);
    if (NULL != pstProbeTarget)
    {
      bool_t bPrevRo = pstC->bReadOnly;
      pstC->bReadOnly = DM_TRUE;
      dao_probe_auto_hook(pstC, pstProbeTarget, pstArgs, pstOut);
      pstC->bReadOnly = bPrevRo;
    }
    else
    {
      char acOrch[32];
      char acRuntime[32];
      dao_probe_detect_orchestrator(dao_arg_opt_str(pstArgs, "orchestrator"), acOrch,
                                    sizeof(acOrch));
      dao_probe_detect_runtime(dao_arg_opt_str(pstArgs, "host"), NULL, NULL, DM_FALSE, acRuntime,
                               sizeof(acRuntime));
      dao_jset_str(pstOut, "orchestrator", acOrch);
      dao_jset_str(pstOut, "runtime", acRuntime);
      if (0 != strcmp(acRuntime, "unknown"))
      {
        dao_jset_str(pstOut, "host", acRuntime);
      }
      dao_probe_build_active_harness(pstC->pstCfg, acOrch, acRuntime, pstOut);
    }
  }
  *ppstOut = pstOut;
  return DAO_ERR_OK;
}
