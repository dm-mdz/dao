/**
 ******************************************************************************
 * @file    dao_state_fold.c
 * @author  dao
 * @version 0.2.0
 * @brief   30 种事件两遍折叠核心逻辑（严格对齐 state.rs，由 dao_state.c 拆分）。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtol */
#include <string.h> /* memset / strcmp / strlen / strncpy / memmove */

/* ==========================================================================
 * Task 挂起 / 恢复 / 选卡步管理
 * ========================================================================== */

static void dao__task_push_hold(dm_io dao_task_st *pstT, dm_in int64 i64From)
{
  if ((pstT->uHoldsLen == pstT->uHoldsCap) &&
      (DM_FALSE ==
       dao_st_grow_array((void **)&pstT->pstHolds, &pstT->uHoldsCap, sizeof(dao_hold_st))))
  {
    return;
  }
  pstT->pstHolds[pstT->uHoldsLen].i64From = i64From;
  pstT->pstHolds[pstT->uHoldsLen].i64To = 0;
  pstT->pstHolds[pstT->uHoldsLen].bClosed = DM_FALSE;
  pstT->uHoldsLen++;
  return;
}

static void dao__task_close_open_hold(dm_io dao_task_st *pstT, dm_in int64 i64Ts)
{
  size_t uIdx = pstT->uHoldsLen;

  while (uIdx > 0u)
  {
    uIdx--;
    if (DM_FALSE == pstT->pstHolds[uIdx].bClosed)
    {
      pstT->pstHolds[uIdx].i64To =
          (i64Ts > pstT->pstHolds[uIdx].i64From) ? i64Ts : pstT->pstHolds[uIdx].i64From;
      pstT->pstHolds[uIdx].bClosed = DM_TRUE;
      break;
    }
  }
  return;
}

static void dao__task_set_pending(dm_io dao_task_st *pstT, dm_in dao_pending_kind_et eKind,
                                  dm_in const char *pcRefId, dm_in const char *pcLayer,
                                  dm_in int64 i64Ts)
{
  bool_t bWas = (DAO_PEND_NONE != pstT->stPending.eKind) ? DM_TRUE : DM_FALSE;
  bool_t bNow = (DAO_PEND_NONE != eKind) ? DM_TRUE : DM_FALSE;

  if ((DM_FALSE == bWas) && (DM_TRUE == bNow))
  {
    dao__task_push_hold(pstT, i64Ts);
  }
  else if ((DM_TRUE == bWas) && (DM_FALSE == bNow))
  {
    dao__task_close_open_hold(pstT, i64Ts);
  }
  dao_st_pending_clear(&pstT->stPending);
  if (DM_TRUE == bNow)
  {
    pstT->stPending.eKind = eKind;
    pstT->stPending.pcRefId = (NULL != pcRefId) ? dao_strdup_tag(pcRefId, DAO_MEM_TAG_STATE) : NULL;
    pstT->stPending.pcLayer = (NULL != pcLayer) ? dao_strdup_tag(pcLayer, DAO_MEM_TAG_STATE) : NULL;
  }
  return;
}

static void dao__task_resume_waiting(dm_io dao_task_st *pstT, dm_in int64 i64Ts)
{
  if (NULL != pstT->pcWaiting)
  {
    dao_mem_free(pstT->pcWaiting);
    pstT->pcWaiting = NULL;
    if (DAO_PEND_NONE == pstT->stPending.eKind)
    {
      dao__task_close_open_hold(pstT, i64Ts);
    }
  }
  return;
}

static void dao__steps_push(dm_io dao_step_st **ppstArr, dm_io size_t *puLen, dm_io size_t *puCap,
                            dm_in const dao_step_st *pstStep)
{
  if ((*puLen == *puCap) &&
      (DM_FALSE == dao_st_grow_array((void **)ppstArr, puCap, sizeof(dao_step_st))))
  {
    dao_step_st stTmp = *pstStep;
    dao_st_step_free(&stTmp);
    return;
  }
  (*ppstArr)[(*puLen)++] = *pstStep;
  return;
}

static void dao__task_put_step(dm_io dao_task_st *pstT, dm_in const dao_step_st *pstStep,
                               dm_in bool_t bSide)
{
  size_t uIdx = 0u;
  size_t uInsert = 0u;

  if (DM_TRUE == bSide)
  {
    dao__steps_push(&pstT->pstSide, &pstT->uSideLen, &pstT->uSideCap, pstStep);
    return;
  }
  if (DAO_FLOW_BOTTOM_UP != pstT->eFlow)
  {
    dao__steps_push(&pstT->pstSteps, &pstT->uStepsLen, &pstT->uStepsCap, pstStep);
    return;
  }
  if ((DAO_STEP_SELECTED == pstStep->eHow) && (NULL != pstStep->pcCard))
  {
    for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
    {
      dao_step_st *pstOld = &pstT->pstSteps[uIdx];
      if ((DAO_STEP_SELECTED == pstOld->eHow) && (NULL != pstOld->pcCard) &&
          (0 == strcmp(pstOld->pcCard, pstStep->pcCard)))
      {
        if ((NULL != pstOld->pcAutoBy) && (NULL == pstStep->pcAutoBy))
        {
          dao_st_step_free(pstOld);
          *pstOld = *pstStep;
        }
        else
        {
          dao_step_st stDrop = *pstStep;
          dao_st_step_free(&stDrop);
        }
        return;
      }
    }
  }
  uInsert = pstT->uStepsLen;
  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    if (pstT->pstSteps[uIdx].eLayer > pstStep->eLayer)
    {
      uInsert = uIdx;
      break;
    }
  }
  if ((pstT->uStepsLen == pstT->uStepsCap) &&
      (DM_FALSE ==
       dao_st_grow_array((void **)&pstT->pstSteps, &pstT->uStepsCap, sizeof(dao_step_st))))
  {
    dao_step_st stDrop = *pstStep;
    dao_st_step_free(&stDrop);
    return;
  }
  if (uInsert < pstT->uStepsLen)
  {
    memmove(&pstT->pstSteps[uInsert + 1u], &pstT->pstSteps[uInsert],
            (pstT->uStepsLen - uInsert) * sizeof(dao_step_st));
  }
  pstT->pstSteps[uInsert] = *pstStep;
  pstT->uStepsLen++;
  return;
}

/* ==========================================================================
 * JSON 负载解析器（Step / Problem / Backfill / Finish）
 * ========================================================================== */

static bool_t dao__parse_step(dm_in const dao_json_st *pstD, dm_in int64 i64Ts,
                              dm_out dao_step_st *pstOut)
{
  const char *pcLayer = dao_st_jstr(pstD, "layer");
  const char *pcHow = dao_st_jstr(pstD, "how");
  uint64 u64Tmp = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  if ((NULL == pcLayer) || (NULL == pcHow))
  {
    return DM_FALSE;
  }
  pstOut->eLayer = dao_layer_parse(pcLayer);
  if (DAO_LAYER_NONE == pstOut->eLayer)
  {
    return DM_FALSE;
  }
  pstOut->i64At = i64Ts;
  dao_sv_init(&pstOut->stPreconds);
  dao_sv_init(&pstOut->stUps);

  if (0 == strcmp(pcHow, "\xe9\x80\x89\xe5\xae\x9a"))
  {
    pstOut->eHow = DAO_STEP_SELECTED;
    pstOut->pcCard = dao_st_jdup_opt(pstD, "card");
    if (NULL == pstOut->pcCard)
    {
      dao_st_step_free(pstOut);
      return DM_FALSE;
    }
    if (DM_TRUE == dao_st_ju64(pstD, "version", &u64Tmp))
    {
      pstOut->u32Version = (uint32)u64Tmp;
      pstOut->bHasVersion = DM_TRUE;
    }
    if (DM_TRUE == dao_st_ju64(pstD, "items", &u64Tmp))
    {
      pstOut->uItems = (size_t)u64Tmp;
      pstOut->bHasItems = DM_TRUE;
    }
    pstOut->pcReason = dao_st_jdup_def(pstD, "reason");
    pstOut->pcExpected = dao_st_jdup_def(pstD, "expected");
    pstOut->pcReusedFrom = dao_st_jdup_opt(pstD, "reused_from");
    pstOut->pcAutoBy = dao_st_jdup_opt(pstD, "auto");
    dao_st_sv_from_jarr(dao_json_obj_get(pstD, "preconditions"), &pstOut->stPreconds);
    dao_st_sv_from_jarr(dao_json_obj_get(pstD, "ups"), &pstOut->stUps);
    return DM_TRUE;
  }
  if (0 == strcmp(pcHow, "\xe8\xb7\xb3\xe8\xbf\x87"))
  {
    pstOut->eHow = DAO_STEP_SKIPPED;
    pstOut->pcReason = dao_st_jdup_def(pstD, "reason");
    pstOut->pcApproval = dao_st_jdup_opt(pstD, "approval");
    pstOut->bAutoSkip = dao_st_jbool(pstD, "auto", DM_FALSE);
    return DM_TRUE;
  }
  if (0 == strcmp(pcHow, "\xe6\x97\xa0\xe5\x8d\xa1\xe6\x89\xa7\xe8\xa1\x8c"))
  {
    pstOut->eHow = DAO_STEP_NOCARD;
    pstOut->pcApproval = dao_st_jdup_opt(pstD, "approval");
    return DM_TRUE;
  }
  dao_st_step_free(pstOut);
  return DM_FALSE;
}

static bool_t dao__parse_problem(dm_in const dao_json_st *pstP,
                                 dm_out dao_problem_report_st *pstOut)
{
  const dao_json_st *pstAns = NULL;
  double dConf = 0.0;

  memset(pstOut, 0, sizeof(*pstOut));
  if ((NULL == pstP) || (DAO_JSON_OBJ != pstP->eType))
  {
    return DM_FALSE;
  }
  pstOut->pcPhenomenon = dao_st_jdup_def(pstP, "phenomenon");
  pstOut->pcReason = dao_st_jdup_opt(pstP, "reason");
  pstOut->pcCard = dao_st_jdup_opt(pstP, "card");
  pstOut->pcStep = dao_st_jdup_opt(pstP, "step");
  pstOut->pcProblemType = dao_st_jdup_opt(pstP, "problem_type");
  pstOut->pcLevel = dao_st_jdup_opt(pstP, "level");
  pstOut->pcRootCauseKey = dao_st_jdup_opt(pstP, "root_cause_key");
  if (DM_TRUE == dao_st_jnum(pstP, "confidence", &dConf))
  {
    pstOut->dConfidence = dConf;
    pstOut->bHasConfidence = DM_TRUE;
  }
  pstAns = dao_json_obj_get(pstP, "answers");
  if ((NULL != pstAns) && (DAO_JSON_OBJ == pstAns->eType))
  {
    pstOut->bHasAnswers = DM_TRUE;
    pstOut->stAns.pcVisible = dao_st_jdup_def(pstAns, "visible");
    pstOut->stAns.pcScope = dao_st_jdup_def(pstAns, "scope");
    pstOut->stAns.pcBottomLine = dao_st_jdup_def(pstAns, "bottom_line");
    pstOut->stAns.bCardItself = dao_st_jbool(pstAns, "card_itself", DM_FALSE);
  }
  return DM_TRUE;
}

static bool_t dao__parse_pos_idx(dm_in const char *pcKey, dm_out size_t *puOut)
{
  const char *pcP = pcKey;
  size_t uVal = 0u;

  if ((NULL == pcP) || ('\0' == *pcP))
  {
    return DM_FALSE;
  }
  while ('\0' != *pcP)
  {
    if ((*pcP < '0') || (*pcP > '9'))
    {
      return DM_FALSE;
    }
    if (uVal > 1000000u)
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

static void dao__parse_marks_entry(dm_in const dao_json_st *pstVal,
                                   dm_out dao_card_marks_st *pstItem)
{
  size_t uK = 0u;

  if (NULL == pstVal)
  {
    return;
  }
  if ((DAO_JSON_ARR == pstVal->eType) && (pstVal->u.stArr.uLen > 0u))
  {
    pstItem->puItems =
        (size_t *)dao_mem_calloc(pstVal->u.stArr.uLen, sizeof(size_t), DAO_MEM_TAG_STATE);
    if (NULL == pstItem->puItems)
    {
      return;
    }
    for (uK = 0u; uK < pstVal->u.stArr.uLen; uK++)
    {
      const dao_json_st *pstN = pstVal->u.stArr.ppstItems[uK];
      if ((NULL != pstN) && (DAO_JSON_INT == pstN->eType) && (pstN->u.i64Val > 0))
      {
        pstItem->puItems[pstItem->uLen++] = (size_t)pstN->u.i64Val;
      }
    }
    return;
  }
  if ((DAO_JSON_OBJ == pstVal->eType) && (pstVal->u.stObj.uLen > 0u))
  {
    pstItem->puItems =
        (size_t *)dao_mem_calloc(pstVal->u.stObj.uLen, sizeof(size_t), DAO_MEM_TAG_STATE);
    if (NULL == pstItem->puItems)
    {
      return;
    }
    for (uK = 0u; uK < pstVal->u.stObj.uLen; uK++)
    {
      const dao_json_st *pstV = pstVal->u.stObj.pstItems[uK].pstVal;
      size_t uIdxVal = 0u;
      if ((NULL != pstV) && (DAO_JSON_BOOL == pstV->eType) && (DM_TRUE == pstV->u.bVal) &&
          (DM_TRUE == dao__parse_pos_idx(pstVal->u.stObj.pstItems[uK].pcKey, &uIdxVal)))
      {
        pstItem->puItems[pstItem->uLen++] = uIdxVal;
      }
    }
    if (0u == pstItem->uLen)
    {
      dao_mem_free(pstItem->puItems);
      pstItem->puItems = NULL;
    }
    return;
  }
  if (DAO_JSON_STR == pstVal->eType)
  {
    bool_t abBits[64];
    dao_error_st stIgn;
    size_t uCnt = 0u;
    dao_err_clear(&stIgn);
    if (DAO_ERR_OK == dao_gate_parse_marks_bits(pstVal, "checklist", "", 64u, abBits, &stIgn))
    {
      for (uK = 0u; uK < 64u; uK++)
      {
        if (DM_TRUE == abBits[uK])
        {
          uCnt++;
        }
      }
      if (uCnt > 0u)
      {
        pstItem->puItems = (size_t *)dao_mem_calloc(uCnt, sizeof(size_t), DAO_MEM_TAG_STATE);
        if (NULL != pstItem->puItems)
        {
          for (uK = 0u; uK < 64u; uK++)
          {
            if (DM_TRUE == abBits[uK])
            {
              pstItem->puItems[pstItem->uLen++] = uK + 1u;
            }
          }
        }
      }
    }
  }
  return;
}

static void dao__parse_marks_map(dm_in const dao_json_st *pstObj,
                                 dm_out dao_card_marks_st **ppstOut, dm_out size_t *puOutLen)
{
  size_t uIdx = 0u;
  dao_card_marks_st *pstArr = NULL;

  *ppstOut = NULL;
  *puOutLen = 0u;
  if ((NULL == pstObj) || (DAO_JSON_OBJ != pstObj->eType) || (0u == pstObj->u.stObj.uLen))
  {
    return;
  }
  pstArr = (dao_card_marks_st *)dao_mem_calloc(pstObj->u.stObj.uLen, sizeof(dao_card_marks_st),
                                               DAO_MEM_TAG_STATE);
  if (NULL == pstArr)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstObj->u.stObj.uLen; uIdx++)
  {
    pstArr[uIdx].pcCardId = dao_strdup_tag(pstObj->u.stObj.pstItems[uIdx].pcKey, DAO_MEM_TAG_STATE);
    dao__parse_marks_entry(pstObj->u.stObj.pstItems[uIdx].pstVal, &pstArr[uIdx]);
  }
  *ppstOut = pstArr;
  *puOutLen = pstObj->u.stObj.uLen;
  return;
}

static void dao__parse_file_refs(dm_in const dao_json_st *pstArr, dm_out dao_file_ref_st **ppstOut,
                                 dm_out size_t *puOutLen)
{
  size_t uIdx = 0u;
  dao_file_ref_st *pstOut = NULL;

  *ppstOut = NULL;
  *puOutLen = 0u;
  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType) || (0u == pstArr->u.stArr.uLen))
  {
    return;
  }
  pstOut = (dao_file_ref_st *)dao_mem_calloc(pstArr->u.stArr.uLen, sizeof(dao_file_ref_st),
                                             DAO_MEM_TAG_STATE);
  if (NULL == pstOut)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uIdx];
    if ((NULL != pstIt) && (DAO_JSON_OBJ == pstIt->eType))
    {
      pstOut[uIdx].pcPath = dao_st_jdup_def(pstIt, "path");
      pstOut[uIdx].pcSha = dao_st_jdup_def(pstIt, "sha");
    }
  }
  *ppstOut = pstOut;
  *puOutLen = pstArr->u.stArr.uLen;
  return;
}

/* ==========================================================================
 * 30 种事件分派折叠（严格对齐 state.rs:819-1193）
 * ========================================================================== */

static void dao__apply_task_started(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const dao_json_st *pstD = pstEv->pstData;
  const char *pcId = (NULL != pstEv->pcTask) ? pstEv->pcTask : "";
  dao_task_st *pstT = dao_st_find_task_mut(pstSt, pcId);
  const char *pcStage = dao_st_jstr(pstD, "stage");
  const char *pcKind = dao_st_jstr(pstD, "kind");
  const char *pcFlow = dao_st_jstr(pstD, "flow");
  bool_t bTryNew = dao_st_jbool(pstD, "try_new", DM_FALSE);
  bool_t bAllowTry =
      ((DAO_ROLE_DIRECTOR == pstEv->stActor.eRole) || (DAO_ROLE_USER == pstEv->stActor.eRole))
          ? DM_TRUE
          : DM_FALSE;

  if (NULL != pstT)
  {
    dao_st_task_free(pstT);
    pstT->pcId = dao_strdup_tag(pcId, DAO_MEM_TAG_STATE);
  }
  else
  {
    uint32 u32NewIdx = (uint32)pstSt->uTasksLen;
    if ((pstSt->uTasksLen == pstSt->uTasksCap) &&
        (DM_FALSE ==
         dao_st_grow_array((void **)&pstSt->pstTasks, &pstSt->uTasksCap, sizeof(dao_task_st))))
    {
      return;
    }
    pstT = &pstSt->pstTasks[pstSt->uTasksLen++];
    memset(pstT, 0, sizeof(*pstT));
    pstT->pcId = dao_strdup_tag(pcId, DAO_MEM_TAG_STATE);
    dao_st_idx_insert_task(pstSt, u32NewIdx);
  }
  pstT->pcEpisode = dao_st_jdup_def(pstD, "episode");
  pstT->pcSubtask = dao_st_jdup_def(pstD, "subtask");
  pstT->pcGoal = dao_st_jdup_def(pstD, "goal");
  if ((NULL != pcStage) && ('\0' != pcStage[0]))
  {
    pstT->pcStage = dao_strdup_tag(pcStage, DAO_MEM_TAG_STATE);
  }
  else
  {
    pstT->pcStage = dao_st_extract_stage(pstT->pcSubtask);
    if (NULL == pstT->pcStage)
    {
      pstT->pcStage = dao_st_extract_stage(pstT->pcGoal);
    }
  }
  pstT->eKind =
      ((NULL != pcKind) &&
       ((0 == strcmp(pcKind, "\xe5\x88\x9b\xe6\x96\xb0")) ||
        (0 == strcmp(pcKind, "\xe5\x88\x9b\xe6\x96\xb0\xe7\xb1\xbb")) ||
        (0 == strcmp(pcKind, "\xe5\x88\x9b\xe6\x84\x8f")) ||
        (0 == dao_strcasecmp(pcKind, "innovative")) || (0 == dao_strcasecmp(pcKind, "explore"))))
          ? DAO_TASK_INNOVATIVE
          : DAO_TASK_FIXED;
  pstT->eFlow = ((NULL != pcFlow) && (0 == strcmp(pcFlow, "\xe5\xbe\x80\xe4\xb8\x8a\xe5\xb8\xa6")))
                    ? DAO_FLOW_BOTTOM_UP
                    : DAO_FLOW_TOP_DOWN;
  pstT->pcDomain = dao_st_jdup_def(pstD, "domain");
  pstT->pcPost = dao_strdup_tag((NULL != pstEv->stActor.pcName) ? pstEv->stActor.pcName : "",
                                DAO_MEM_TAG_STATE);
  (void)dao_actor_copy(&pstEv->stActor, &pstT->stActor);
  pstT->pcPlatformTask = dao_st_jdup_opt(pstD, "platform_task");
  if ((DM_TRUE == bTryNew) && (DM_TRUE == bAllowTry))
  {
    pstT->bTryNew = DM_TRUE;
    pstT->pcTryNewBy = dao_strdup_tag(dao_role_zh(pstEv->stActor.eRole), DAO_MEM_TAG_STATE);
  }
  pstT->i64Started = pstEv->i64Ts;
  pstT->u64StartSeq = (uint64)pstSt->uEvents;
  pstT->pcReworkOf = dao_st_jdup_opt(pstD, "rework_of");
  pstT->pcEscalationRef = dao_st_jdup_opt(pstD, "escalation_ref");
  pstT->pcScale = dao_st_jdup_opt(pstD, "scale");
  pstT->pcWorkClass = dao_st_jdup_opt(pstD, "work_class");
  pstT->pcActorTier = dao_st_jdup_opt(pstD, "actor_tier");
  pstT->pcParentTask = dao_st_jdup_opt(pstD, "parent_task");
  pstT->pcExpectedScale = dao_st_jdup_opt(pstD, "expected_scale");
  pstT->pcScaleOverrideRef = dao_st_jdup_opt(pstD, "scale_override_ref");
  pstT->bScaleDowngrade = dao_st_jbool(pstD, "scale_downgrade", DM_FALSE);
  pstT->pcScaleDowngradeFrom = dao_st_jdup_opt(pstD, "scale_downgrade_from");
  pstT->pcScaleDowngradeSource = dao_st_jdup_opt(pstD, "scale_downgrade_source");
  pstT->pcLane = dao_st_jdup_opt(pstD, "lane");
  pstT->pcDesignReviewRef = dao_st_jdup_opt(pstD, "design_review_ref");
  pstT->pcBriefDesign = dao_st_jdup_opt(pstD, "brief_design");
  dao_sv_init(&pstT->stDesignArtifacts);
  dao_st_sv_from_jarr(dao_json_obj_get(pstD, "design_artifacts"), &pstT->stDesignArtifacts);
  pstT->bHandover = dao_st_jbool(pstD, "handover", DM_FALSE);
  pstT->pcModel = dao_st_jdup_opt(pstD, "model");
  if ((NULL != pstT->pcModel) && ('\0' != pstT->pcModel[0]))
  {
    (void)snprintf(pstT->stUsage.acModel, sizeof(pstT->stUsage.acModel), "%s", pstT->pcModel);
  }
  pstT->bStartGitProbeAttempted = dao_st_jbool(pstD, "git_start_probe_attempted", DM_FALSE);
  pstT->bStartGitProbed = dao_st_jbool(pstD, "git_start_probed", DM_FALSE);
  pstT->bStartGitExplicitCwd = dao_st_jbool(pstD, "git_start_explicit_cwd", DM_FALSE);
  pstT->pcStartGitTop = dao_st_jdup_opt(pstD, "git_start_toplevel");
  pstT->pcStartGitHead = dao_st_jdup_opt(pstD, "git_start_head");
  pstT->pcStartGitProbeError = dao_st_jdup_opt(pstD, "git_start_probe_error");
  pstT->pcStartGitProbePath = dao_st_jdup_opt(pstD, "git_start_probe_path");
  dao_kv_init(&pstT->stStartGitDirtyHashes);
  dao_st_kv_from_jobj(dao_json_obj_get(pstD, "git_start_dirty_hashes"),
                      &pstT->stStartGitDirtyHashes);
  dao_sv_init(&pstT->stNotices);
  return;
}

static void dao__apply_step_event(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const dao_json_st *pstD = pstEv->pstData;
  bool_t bSide = dao_st_jbool(pstD, "side", DM_FALSE);
  dao_step_st stStep;
  dao_task_st *pstT = NULL;
  int iDecided = -1; /* -1=none, 0=false, 1=true */

  if (DM_FALSE == dao__parse_step(pstD, pstEv->i64Ts, &stStep))
  {
    return;
  }
  if ((NULL != stStep.pcApproval) &&
      ((DAO_STEP_NOCARD == stStep.eHow) || (DAO_STEP_SKIPPED == stStep.eHow)))
  {
    const dao_judgment_st *pstJ = dao_state_find_judgment(pstSt, stStep.pcApproval);
    if ((NULL != pstJ) && (pstJ->uResLen > 0u))
    {
      const dao_json_st *pstAns = dao_judgment_answer(pstJ);
      iDecided = (DM_TRUE == dao_st_jbool(pstAns, "agree", DM_FALSE)) ? 1 : 0;
    }
  }
  pstT = dao_st_task_of_ev(pstSt, pstEv);
  if (NULL == pstT)
  {
    dao_st_step_free(&stStep);
    return;
  }
  if (0 == iDecided)
  {
    dao__steps_push(&pstT->pstVoided, &pstT->uVoidedLen, &pstT->uVoidedCap, &stStep);
    return;
  }
  if ((-1 == iDecided) && (NULL != stStep.pcApproval))
  {
    if (DAO_STEP_NOCARD == stStep.eHow)
    {
      dao__task_set_pending(pstT, DAO_PEND_NOCARD, stStep.pcApproval, dao_layer_zh(stStep.eLayer),
                            pstEv->i64Ts);
    }
    else if (DAO_STEP_SKIPPED == stStep.eHow)
    {
      dao__task_set_pending(pstT, DAO_PEND_SKIP, stStep.pcApproval, dao_layer_zh(stStep.eLayer),
                            pstEv->i64Ts);
    }
  }
  dao__task_put_step(pstT, &stStep, bSide);
  return;
}

static void dao__apply_backed_remove(dm_io dao_task_st *pstT, dm_in const dao_json_st *pstD,
                                     dm_in int64 i64Ts)
{
  dao_sv_st stIds;
  dao_sv_st stLayers;
  size_t uIdx = 0u;
  size_t uKeep = 0u;
  bool_t bReleased = DM_FALSE;
  const dao_json_st *pstAuto = dao_json_obj_get(pstD, "auto");

  dao_sv_init(&stIds);
  dao_sv_init(&stLayers);
  dao_st_sv_from_jarr(dao_json_obj_get(pstD, "remove"), &stIds);
  dao_st_sv_from_jarr(dao_json_obj_get(pstD, "remove_nocard"), &stLayers);

  for (uIdx = 0u; uIdx < pstT->uSideLen; uIdx++)
  {
    dao_step_st *pstS = &pstT->pstSide[uIdx];
    if ((NULL != pstS->pcCard) && (DM_TRUE == dao_sv_contains(&stIds, pstS->pcCard)))
    {
      dao__steps_push(&pstT->pstVoided, &pstT->uVoidedLen, &pstT->uVoidedCap, pstS);
    }
    else
    {
      pstT->pstSide[uKeep++] = *pstS;
    }
  }
  pstT->uSideLen = uKeep;

  uKeep = 0u;
  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    dao_step_st *pstS = &pstT->pstSteps[uIdx];
    bool_t bGone = (NULL != pstS->pcCard) ? dao_sv_contains(&stIds, pstS->pcCard)
                                          : dao_sv_contains(&stLayers, dao_layer_zh(pstS->eLayer));
    if (DM_TRUE == bGone)
    {
      if ((DAO_PEND_NONE != pstT->stPending.eKind) && (NULL != pstT->stPending.pcLayer) &&
          (NULL == pstS->pcCard) &&
          (0 == strcmp(dao_layer_zh(pstS->eLayer), pstT->stPending.pcLayer)))
      {
        bReleased = DM_TRUE;
      }
      dao__steps_push(&pstT->pstVoided, &pstT->uVoidedLen, &pstT->uVoidedCap, pstS);
    }
    else
    {
      pstT->pstSteps[uKeep++] = *pstS;
    }
  }
  pstT->uStepsLen = uKeep;

  if ((DAO_PEND_NONE != pstT->stPending.eKind) && (NULL != pstT->stPending.pcLayer) &&
      (DM_TRUE == dao_sv_contains(&stLayers, pstT->stPending.pcLayer)))
  {
    bReleased = DM_TRUE;
  }
  if ((NULL != pstAuto) && (DAO_JSON_OBJ == pstAuto->eType))
  {
    for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
    {
      dao_step_st *pstS = &pstT->pstSteps[uIdx];
      const char *pcBy = (NULL != pstS->pcCard) ? dao_st_jstr(pstAuto, pstS->pcCard) : NULL;
      if ((NULL != pcBy) && (DAO_STEP_SELECTED == pstS->eHow))
      {
        dao_mem_free(pstS->pcAutoBy);
        pstS->pcAutoBy = dao_strdup_tag(pcBy, DAO_MEM_TAG_STATE);
        dao_sv_free(&pstS->stUps);
        dao_sv_init(&pstS->stUps);
        dao_sv_free(&pstS->stPreconds);
        dao_sv_init(&pstS->stPreconds);
      }
    }
  }
  if (DM_TRUE == bReleased)
  {
    dao__task_set_pending(pstT, DAO_PEND_NONE, NULL, NULL, i64Ts);
  }
  dao_sv_free(&stLayers);
  dao_sv_free(&stIds);
  return;
}

static void dao__apply_backed(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  dao_task_st *pstT = dao_st_task_of_ev(pstSt, pstEv);
  const dao_json_st *pstD = pstEv->pstData;
  const char *pcLayer = dao_st_jstr(pstD, "layer");
  size_t uIdx = 0u;

  if (NULL == pstT)
  {
    return;
  }
  if (NULL != dao_json_obj_get(pstD, "remove"))
  {
    dao__apply_backed_remove(pstT, pstD, pstEv->i64Ts);
    return;
  }
  if (NULL != pcLayer)
  {
    for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
    {
      if (0 == strcmp(dao_layer_zh(pstT->pstSteps[uIdx].eLayer), pcLayer))
      {
        size_t uK = uIdx;
        for (; uK < pstT->uStepsLen; uK++)
        {
          dao__steps_push(&pstT->pstVoided, &pstT->uVoidedLen, &pstT->uVoidedCap,
                          &pstT->pstSteps[uK]);
        }
        pstT->uStepsLen = uIdx;
        dao__task_set_pending(pstT, DAO_PEND_NONE, NULL, NULL, pstEv->i64Ts);
        return;
      }
    }
    for (uIdx = 0u; uIdx < pstT->uSideLen; uIdx++)
    {
      if (0 == strcmp(dao_layer_zh(pstT->pstSide[uIdx].eLayer), pcLayer))
      {
        dao__steps_push(&pstT->pstVoided, &pstT->uVoidedLen, &pstT->uVoidedCap,
                        &pstT->pstSide[uIdx]);
        if (uIdx + 1u < pstT->uSideLen)
        {
          memmove(&pstT->pstSide[uIdx], &pstT->pstSide[uIdx + 1u],
                  (pstT->uSideLen - uIdx - 1u) * sizeof(dao_step_st));
        }
        pstT->uSideLen--;
        break;
      }
    }
  }
  dao__task_set_pending(pstT, DAO_PEND_NONE, NULL, NULL, pstEv->i64Ts);
  return;
}

static void dao__apply_backfilled(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  dao_task_st *pstT = dao_st_task_of_ev(pstSt, pstEv);
  const dao_json_st *pstD = pstEv->pstData;
  const dao_json_st *pstItems = NULL;
  uint64 u64Eff = 0u;

  if (NULL == pstT)
  {
    return;
  }
  dao_st_backfill_free(&pstT->stBackfill);
  pstT->bHasBackfill = DM_TRUE;
  pstT->stBackfill.i64At = pstEv->i64Ts;
  pstT->stBackfill.pcAchieved = dao_st_jdup_def(pstD, "achieved");
  pstT->stBackfill.pcResult = dao_st_jdup_def(pstD, "result");
  if (DM_TRUE == dao_st_ju64(pstD, "effect", &u64Eff))
  {
    pstT->stBackfill.u8Effect = (uint8)u64Eff;
  }
  dao__parse_file_refs(dao_json_obj_get(pstD, "evidence"), &pstT->stBackfill.pstEvidence,
                       &pstT->stBackfill.uEvidenceLen);
  dao__parse_marks_map(dao_json_obj_get(pstD, "checklist"), &pstT->stBackfill.pstChecklist,
                       &pstT->stBackfill.uChecklistLen);
  dao__parse_marks_map(dao_json_obj_get(pstD, "not_applicable"), &pstT->stBackfill.pstNotApp,
                       &pstT->stBackfill.uNotAppLen);
  dao_kv_init(&pstT->stBackfill.stItemsCount);
  pstItems = dao_json_obj_get(pstD, "items");
  if ((NULL != pstItems) && (DAO_JSON_OBJ == pstItems->eType))
  {
    size_t uIdx = 0u;
    for (uIdx = 0u; uIdx < pstItems->u.stObj.uLen; uIdx++)
    {
      const dao_json_st *pstN = pstItems->u.stObj.pstItems[uIdx].pstVal;
      if ((NULL != pstN) && (DAO_JSON_INT == pstN->eType) && (pstN->u.i64Val > 0))
      {
        char acNum[32];
        (void)snprintf(acNum, sizeof(acNum), "%lld", (long long)pstN->u.i64Val);
        (void)dao_kv_set(&pstT->stBackfill.stItemsCount, pstItems->u.stObj.pstItems[uIdx].pcKey,
                         acNum);
      }
    }
  }
  dao_kv_init(&pstT->stBackfill.stUpper);
  dao_st_kv_from_jobj(dao_json_obj_get(pstD, "upper"), &pstT->stBackfill.stUpper);
  dao_kv_init(&pstT->stBackfill.stMethods);
  dao_st_kv_from_jobj(dao_json_obj_get(pstD, "methods"), &pstT->stBackfill.stMethods);
  dao_kv_init(&pstT->stBackfill.stGateEvidence);
  dao_st_kv_from_jobj(dao_json_obj_get(pstD, "gate_evidence"), &pstT->stBackfill.stGateEvidence);
  dao_kv_init(&pstT->stBackfill.stGateWaive);
  dao_st_kv_from_jobj(dao_json_obj_get(pstD, "gate_waive"), &pstT->stBackfill.stGateWaive);
  if (DM_TRUE == dao__parse_problem(dao_json_obj_get(pstD, "problem"), &pstT->stBackfill.stProblem))
  {
    pstT->stBackfill.bHasProblem = DM_TRUE;
  }
  {
    const dao_json_st *pstProbs = dao_json_obj_get(pstD, "problems");
    size_t uStart = 0u;
    size_t uK = 0u;
    if ((NULL == pstProbs) || (DAO_JSON_ARR != pstProbs->eType) || (0u == pstProbs->u.stArr.uLen))
    {
      return;
    }
    if (DM_FALSE == pstT->stBackfill.bHasProblem)
    {
      if (DM_TRUE ==
          dao__parse_problem(pstProbs->u.stArr.ppstItems[0], &pstT->stBackfill.stProblem))
      {
        pstT->stBackfill.bHasProblem = DM_TRUE;
        uStart = 1u;
      }
    }
    else
    {
      const dao_json_st *pstP0 = pstProbs->u.stArr.ppstItems[0];
      const char *pcPh0 = ((NULL != pstP0) && (DAO_JSON_OBJ == pstP0->eType))
                              ? dao_st_jstr(pstP0, "phenomenon")
                              : NULL;
      if ((NULL != pcPh0) && (NULL != pstT->stBackfill.stProblem.pcPhenomenon) &&
          (0 == strcmp(pcPh0, pstT->stBackfill.stProblem.pcPhenomenon)))
      {
        uStart = 1u;
      }
    }
    if (pstProbs->u.stArr.uLen <= uStart)
    {
      return;
    }
    pstT->stBackfill.pstExtraProbs = (dao_problem_report_st *)dao_mem_calloc(
        pstProbs->u.stArr.uLen - uStart, sizeof(dao_problem_report_st), DAO_MEM_TAG_STATE);
    if (NULL == pstT->stBackfill.pstExtraProbs)
    {
      return;
    }
    for (uK = uStart; uK < pstProbs->u.stArr.uLen; uK++)
    {
      if (DM_TRUE ==
          dao__parse_problem(pstProbs->u.stArr.ppstItems[uK],
                             &pstT->stBackfill.pstExtraProbs[pstT->stBackfill.uExtraProbsLen]))
      {
        pstT->stBackfill.uExtraProbsLen++;
      }
    }
    if (0u == pstT->stBackfill.uExtraProbsLen)
    {
      dao_mem_free(pstT->stBackfill.pstExtraProbs);
      pstT->stBackfill.pstExtraProbs = NULL;
    }
  }
  return;
}

static void dao__apply_usage(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  dao_task_st *pstT = dao_st_task_of_ev(pstSt, pstEv);
  const dao_json_st *pstD = pstEv->pstData;
  bool_t bAdd = dao_st_jbool(pstD, "add", DM_FALSE);
  double dV = 0.0;
  uint64 u64V = 0u;
  const char *pcSid = NULL;

  if (NULL == pstT)
  {
    return;
  }
  if (DM_TRUE == dao_st_jnum(pstD, "tokens", &dV))
  {
    pstT->stUsage.dTokens = (DM_TRUE == bAdd) ? (pstT->stUsage.dTokens + dV) : dV;
    pstT->stUsage.bHasTokens = DM_TRUE;
  }
  if (DM_TRUE == dao_st_jnum(pstD, "seconds", &dV))
  {
    pstT->stUsage.dSeconds = (DM_TRUE == bAdd) ? (pstT->stUsage.dSeconds + dV) : dV;
    pstT->stUsage.bHasSeconds = DM_TRUE;
  }
  if (DM_TRUE == dao_st_jnum(pstD, "cost_usd", &dV))
  {
    pstT->stUsage.dCostUsd = (DM_TRUE == bAdd) ? (pstT->stUsage.dCostUsd + dV) : dV;
    pstT->stUsage.bHasCostUsd = DM_TRUE;
  }
  /* 两块表（DAO-046）：current_context 实时覆盖，peak_context 取 max，compact_count/turns 累加 */
  if (DM_TRUE == dao_st_ju64(pstD, "current_context", &u64V))
  {
    pstT->stUsage.u64CurrentContext = u64V;
  }
  if (DM_TRUE == dao_st_ju64(pstD, "peak_context", &u64V))
  {
    if ((DM_FALSE == bAdd) || (u64V > pstT->stUsage.u64PeakContext))
    {
      pstT->stUsage.u64PeakContext = u64V;
    }
  }
  if (DM_TRUE == dao_st_ju64(pstD, "compact_count", &u64V))
  {
    pstT->stUsage.u32CompactCount =
        (DM_TRUE == bAdd) ? (pstT->stUsage.u32CompactCount + (uint32)u64V) : (uint32)u64V;
  }
  if (DM_TRUE == dao_st_ju64(pstD, "turns", &u64V))
  {
    pstT->stUsage.u32Turns =
        (DM_TRUE == bAdd) ? (pstT->stUsage.u32Turns + (uint32)u64V) : (uint32)u64V;
  }
  pcSid = dao_st_jstr(pstD, "session_id");
  if ((NULL != pcSid) && ('\0' != pcSid[0]))
  {
    (void)snprintf(pstT->stUsage.acSessionId, sizeof(pstT->stUsage.acSessionId), "%s", pcSid);
  }
  {
    const char *pcMod = dao_st_jstr(pstD, "model");
    const char *pcZone = dao_st_jstr(pstD, "zone");
    uint64 u64Seen = 0u;
    if ((NULL != pcMod) && ('\0' != pcMod[0]))
    {
      (void)snprintf(pstT->stUsage.acModel, sizeof(pstT->stUsage.acModel), "%s", pcMod);
      if (NULL == pstT->pcModel)
      {
        pstT->pcModel = dao_strdup_tag(pcMod, DAO_MEM_TAG_STATE);
      }
    }
    if ((NULL != pcZone) && ('\0' != pcZone[0]))
    {
      (void)snprintf(pstT->stUsage.acZone, sizeof(pstT->stUsage.acZone), "%s", pcZone);
    }
    if (DM_TRUE == dao_st_ju64(pstD, "capsule_compacts_seen", &u64Seen))
    {
      pstT->stUsage.u32LastSeenComp = (uint32)u64Seen;
    }
  }
  return;
}

static void dao__apply_review_and_judg(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const dao_json_st *pstD = pstEv->pstData;

  if (0 == strcmp(pstEv->pcKind, "reviewed"))
  {
    dao_review_st *pstR = NULL;
    double dTime = 0.0;
    uint64 u64Rat = 0u;
    if ((DAO_RW_OOM_FOLD_REVIEW_GROW == dao_rework_test_get_oom_point()) ||
        ((pstSt->uReviewsLen == pstSt->uReviewsCap) &&
         (DM_FALSE == dao_st_grow_array((void **)&pstSt->pstReviews, &pstSt->uReviewsCap,
                                        sizeof(dao_review_st)))))
    {
      pstSt->bReviewFoldTruncated = DM_TRUE;
      return;
    }
    pstR = &pstSt->pstReviews[pstSt->uReviewsLen++];
    memset(pstR, 0, sizeof(*pstR));
    pstR->pcId = dao_st_jdup_def(pstD, "id");
    pstR->i64At = pstEv->i64Ts;
    pstR->u64ReviewSeq = (uint64)pstSt->uEvents;
    (void)dao_actor_copy(&pstEv->stActor, &pstR->stActor);
    pstR->bHasActor = DM_TRUE;
    pstR->pcSrc = dao_st_jdup_def(pstD, "src");
    pstR->pcTask = dao_st_jdup_def(pstD, "task");
    pstR->pcOutput = dao_st_jdup_opt(pstD, "output");
    if (DM_TRUE == dao_st_jnum(pstD, "time", &dTime))
    {
      pstR->dTime = dTime;
      pstR->bHasTime = DM_TRUE;
    }
    pstR->pcEpisode = dao_st_jdup_opt(pstD, "episode");
    pstR->bPass = dao_st_jbool(pstD, "pass", DM_FALSE);
    if (DM_TRUE == dao_st_ju64(pstD, "rating", &u64Rat))
    {
      pstR->u8Rating = (uint8)u64Rat;
      pstR->bHasRating = DM_TRUE;
    }
    pstR->bSevere = dao_st_jbool(pstD, "severe", DM_FALSE);
    pstR->bPriorP0Closed = dao_st_jbool(pstD, "prior_p0_closed", DM_FALSE);
    pstR->bTolerated = dao_st_jbool(pstD, "tolerated", DM_FALSE);
    pstR->pcToleranceRef = dao_st_jdup_opt(pstD, "tolerance_ref");
    pstR->pcToleratedOrigReview = dao_st_jdup_opt(pstD, "tolerated_orig_review");
    if (DM_TRUE == dao__parse_problem(dao_json_obj_get(pstD, "problem"), &pstR->stProblem))
    {
      pstR->bHasProblem = DM_TRUE;
    }
    {
      const dao_json_st *pstProbs = dao_json_obj_get(pstD, "problems");
      if ((NULL != pstProbs) && (DAO_JSON_ARR == pstProbs->eType) && (pstProbs->u.stArr.uLen > 0u))
      {
        size_t uStart = 0u;
        if (DM_FALSE == pstR->bHasProblem)
        {
          if (DM_TRUE == dao__parse_problem(pstProbs->u.stArr.ppstItems[0], &pstR->stProblem))
          {
            pstR->bHasProblem = DM_TRUE;
          }
          uStart = 1u;
        }
        else
        {
          /* problem 已保存首项，若 problems[] 与其同源则从下标 1 起收集额外项 */
          uStart = 1u;
        }
        if (pstProbs->u.stArr.uLen > uStart)
        {
          size_t uRem = pstProbs->u.stArr.uLen - uStart;
          if (DAO_RW_OOM_FOLD_EXTRA_PROBS == dao_rework_test_get_oom_point())
          {
            pstR->pstExtraProblems = NULL;
          }
          else
          {
            pstR->pstExtraProblems = (dao_problem_report_st *)dao_mem_calloc(
                uRem, sizeof(dao_problem_report_st), DAO_MEM_TAG_STATE);
          }
          if (NULL == pstR->pstExtraProblems)
          {
            pstR->bExtraProblemsTruncated = DM_TRUE;
            pstSt->bReviewFoldTruncated = DM_TRUE;
          }
          else
          {
            size_t uK = 0u;
            for (uK = uStart; uK < pstProbs->u.stArr.uLen; uK++)
            {
              if (DM_TRUE == dao__parse_problem(pstProbs->u.stArr.ppstItems[uK],
                                                &pstR->pstExtraProblems[pstR->uExtraProblemsLen]))
              {
                pstR->uExtraProblemsLen++;
              }
            }
          }
        }
      }
    }
    pstR->pcNote = dao_st_jdup_def(pstD, "note");
    return;
  }

  if (0 == strcmp(pstEv->pcKind, "judgment_opened"))
  {
    const char *pcId = dao_st_jstr(pstD, "id");
    dao_judgment_st *pstJ = NULL;
    double dConf = 0.0;
    if (NULL == pcId)
    {
      return;
    }
    pstJ = dao_st_find_judg_mut(pstSt, pcId);
    if (NULL == pstJ)
    {
      uint32 u32NewIdx = (uint32)pstSt->uJudgsLen;
      if ((pstSt->uJudgsLen == pstSt->uJudgsCap) &&
          (DM_FALSE == dao_st_grow_array((void **)&pstSt->pstJudgs, &pstSt->uJudgsCap,
                                         sizeof(dao_judgment_st))))
      {
        return;
      }
      pstJ = &pstSt->pstJudgs[pstSt->uJudgsLen++];
      memset(pstJ, 0, sizeof(*pstJ));
      pstJ->pcId = dao_strdup_tag(pcId, DAO_MEM_TAG_STATE);
      dao_st_idx_insert_judg(pstSt, u32NewIdx);
    }
    else
    {
      size_t uK = 0u;
      dao_mem_free(pstJ->pcId);
      dao_mem_free(pstJ->pcKind);
      dao_mem_free(pstJ->pcTask);
      dao_json_free(pstJ->pstSubject);
      dao_json_free(pstJ->pstDefault);
      dao_mem_free(pstJ->pcNote);
      dao_mem_free(pstJ->pcNotBy);
      for (uK = 0u; uK < pstJ->uResLen; uK++)
      {
        dao_actor_free(&pstJ->pstResList[uK].stActor);
        dao_json_free(pstJ->pstResList[uK].pstAnswer);
        dao_mem_free(pstJ->pstResList[uK].pcNote);
      }
      dao_mem_free(pstJ->pstResList);
      memset(pstJ, 0, sizeof(*pstJ));
      pstJ->pcId = dao_strdup_tag(pcId, DAO_MEM_TAG_STATE);
    }
    pstJ->i64At = pstEv->i64Ts;
    pstJ->pcKind = dao_st_jdup_def(pstD, "kind");
    pstJ->pcTask = dao_st_jdup_opt(pstD, "task");
    pstJ->pstSubject = dao_st_jclone_opt(dao_json_obj_get(pstD, "subject"));
    pstJ->pstDefault = dao_st_jclone_opt(dao_json_obj_get(pstD, "default"));
    if (DM_TRUE == dao_st_jnum(pstD, "confidence", &dConf))
    {
      pstJ->dConfidence = dConf;
    }
    pstJ->pcNote = dao_st_jdup_def(pstD, "note");
    pstJ->pcNotBy = dao_st_jdup_opt(pstD, "not_by");
    return;
  }
  return;
}

static void dao__void_judged_step(dm_io dao_task_st *pstT, dm_in const char *pcJudgId)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    if ((NULL == pstT->pstSteps[uIdx].pcApproval) ||
        (0 != strcmp(pstT->pstSteps[uIdx].pcApproval, pcJudgId)))
    {
      continue;
    }
    if (DAO_FLOW_BOTTOM_UP == pstT->eFlow)
    {
      dao__steps_push(&pstT->pstVoided, &pstT->uVoidedLen, &pstT->uVoidedCap,
                      &pstT->pstSteps[uIdx]);
      if (uIdx + 1u < pstT->uStepsLen)
      {
        memmove(&pstT->pstSteps[uIdx], &pstT->pstSteps[uIdx + 1u],
                (pstT->uStepsLen - uIdx - 1u) * sizeof(dao_step_st));
      }
      pstT->uStepsLen--;
    }
    else
    {
      size_t uK = uIdx;
      for (; uK < pstT->uStepsLen; uK++)
      {
        dao__steps_push(&pstT->pstVoided, &pstT->uVoidedLen, &pstT->uVoidedCap,
                        &pstT->pstSteps[uK]);
      }
      pstT->uStepsLen = uIdx;
    }
    break;
  }
  return;
}

static void dao__apply_judged(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const dao_json_st *pstD = pstEv->pstData;
  const char *pcId = dao_st_jstr(pstD, "judgment");
  dao_judgment_st *pstJ = dao_st_find_judg_mut(pstSt, pcId);
  dao_resolution_st *pstRes = NULL;

  if (NULL == pstJ)
  {
    return;
  }
  if ((pstJ->uResLen == pstJ->uResCap) &&
      (DM_FALSE ==
       dao_st_grow_array((void **)&pstJ->pstResList, &pstJ->uResCap, sizeof(dao_resolution_st))))
  {
    return;
  }
  pstRes = &pstJ->pstResList[pstJ->uResLen++];
  memset(pstRes, 0, sizeof(*pstRes));
  pstRes->i64At = pstEv->i64Ts;
  (void)dao_actor_copy(&pstEv->stActor, &pstRes->stActor);
  pstRes->bHasActor = DM_TRUE;
  pstRes->pstAnswer = dao_st_jclone_opt(dao_json_obj_get(pstD, "answer"));
  pstRes->pcNote = dao_st_jdup_def(pstD, "note");

  if ((0 == strcmp(pstJ->pcKind,
                   "\xe6\x97\xa0\xe5\x8d\xa1\xe6\x89\xa7\xe8\xa1\x8c\xe5\x90\x8c\xe6\x84\x8f")) ||
      (0 == strcmp(pstJ->pcKind, "\xe8\xb7\xb3\xe5\xb1\x82\xe5\x90\x8c\xe6\x84\x8f")))
  {
    dao_task_st *pstT = dao_st_find_task_mut(pstSt, pstJ->pcTask);
    bool_t bAgree = dao_st_jbool(pstRes->pstAnswer, "agree", DM_FALSE);
    if ((NULL != pstT) &&
        ((DAO_PEND_NOCARD == pstT->stPending.eKind) || (DAO_PEND_SKIP == pstT->stPending.eKind)) &&
        (NULL != pstT->stPending.pcRefId) && (0 == strcmp(pstT->stPending.pcRefId, pcId)))
    {
      dao__task_set_pending(pstT, DAO_PEND_NONE, NULL, NULL, pstEv->i64Ts);
      if (DM_FALSE == bAgree)
      {
        dao__void_judged_step(pstT, pcId);
      }
    }
  }
  return;
}

static void dao__apply_gap_events(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const dao_json_st *pstD = pstEv->pstData;

  if (0 == strcmp(pstEv->pcKind, "gap_reported"))
  {
    const char *pcId = dao_st_jstr(pstD, "id");
    dao_gap_st *pstG = NULL;
    if (NULL == pcId)
    {
      return;
    }
    pstG = dao_st_find_gap_mut(pstSt, pcId);
    if (NULL == pstG)
    {
      uint32 u32NewIdx = (uint32)pstSt->uGapsLen;
      if ((pstSt->uGapsLen == pstSt->uGapsCap) &&
          (DM_FALSE ==
           dao_st_grow_array((void **)&pstSt->pstGaps, &pstSt->uGapsCap, sizeof(dao_gap_st))))
      {
        return;
      }
      pstG = &pstSt->pstGaps[pstSt->uGapsLen++];
      memset(pstG, 0, sizeof(*pstG));
      pstG->pcId = dao_strdup_tag(pcId, DAO_MEM_TAG_STATE);
      dao_st_idx_insert_gap(pstSt, u32NewIdx);
    }
    else
    {
      dao_mem_free(pstG->pcId);
      dao_mem_free(pstG->pcTask);
      dao_mem_free(pstG->pcLayer);
      dao_mem_free(pstG->pcKind);
      dao_mem_free(pstG->pcGoal);
      dao_mem_free(pstG->pcCard);
      dao_mem_free(pstG->pcStep);
      dao_mem_free(pstG->pcNote);
      dao_mem_free(pstG->pcPost);
      dao_mem_free(pstG->pcSourceChat);
      dao_mem_free(pstG->pcEvidence);
      dao_mem_free(pstG->pcBoundary);
      dao_mem_free(pstG->pcUserQuotes);
      dao_mem_free(pstG->pcOriginDevice);
      dao_mem_free(pstG->pcResolved);
      memset(pstG, 0, sizeof(*pstG));
      pstG->pcId = dao_strdup_tag(pcId, DAO_MEM_TAG_STATE);
    }
    pstG->i64At = pstEv->i64Ts;
    pstG->pcTask = dao_st_jdup_opt(pstD, "task");
    if ((NULL == pstG->pcTask) && (NULL != pstEv->pcTask))
    {
      pstG->pcTask = dao_strdup_tag(pstEv->pcTask, DAO_MEM_TAG_STATE);
    }
    pstG->pcLayer = dao_st_jdup_def(pstD, "layer");
    pstG->pcKind = dao_st_jdup_def(pstD, "kind");
    pstG->pcGoal = dao_st_jdup_def(pstD, "goal");
    pstG->pcCard = dao_st_jdup_opt(pstD, "card");
    pstG->pcStep = dao_st_jdup_opt(pstD, "step");
    pstG->pcNote = dao_st_jdup_def(pstD, "note");
    pstG->pcPost = dao_strdup_tag((NULL != pstEv->stActor.pcName) ? pstEv->stActor.pcName : "",
                                  DAO_MEM_TAG_STATE);
    pstG->pcSourceChat = dao_st_jdup_opt(pstD, "source_chat");
    pstG->pcEvidence = dao_st_jdup_opt(pstD, "evidence");
    pstG->pcBoundary = dao_st_jdup_opt(pstD, "boundary");
    pstG->pcUserQuotes = dao_st_jdup_opt(pstD, "user_quotes");
    pstG->pcOriginDevice = dao_st_jdup_opt(pstD, "origin_device");
    if ((0 == strcmp(pstG->pcKind, "\xe7\xbc\xba\xe5\x8d\xa1")) &&
        (DM_TRUE == dao_st_jbool(pstD, "hold", DM_FALSE)))
    {
      dao_task_st *pstT = dao_st_task_of_ev(pstSt, pstEv);
      if (NULL != pstT)
      {
        dao__task_set_pending(pstT, DAO_PEND_GAP, pstG->pcId, pstG->pcLayer, pstEv->i64Ts);
      }
    }
    return;
  }

  if (0 == strcmp(pstEv->pcKind, "gap_resolved"))
  {
    dao_gap_st *pstG = dao_st_find_gap_mut(pstSt, dao_st_jstr(pstD, "gap"));
    if (NULL != pstG)
    {
      dao_mem_free(pstG->pcResolved);
      pstG->pcResolved = dao_st_jdup_def(pstD, "how");
      pstG->i64ResolvedAt = pstEv->i64Ts;
      pstG->bHasResolvedAt = DM_TRUE;
      if (NULL != pstG->pcTask)
      {
        dao_task_st *pstT = dao_st_find_task_mut(pstSt, pstG->pcTask);
        if ((NULL != pstT) && (DAO_PEND_GAP == pstT->stPending.eKind) &&
            (NULL != pstT->stPending.pcRefId) && (0 == strcmp(pstT->stPending.pcRefId, pstG->pcId)))
        {
          dao__task_set_pending(pstT, DAO_PEND_NONE, NULL, NULL, pstEv->i64Ts);
        }
      }
    }
  }
  return;
}

static void dao__apply_written(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const dao_json_st *pstD = pstEv->pstData;
  dao_written_st *pstW = NULL;
  dao_draft_st *pstDr = NULL;
  uint64 u64V = 0u;
  size_t uIdx = 0u;

  if ((pstSt->uWritesLen == pstSt->uWritesCap) &&
      (DM_FALSE ==
       dao_st_grow_array((void **)&pstSt->pstWrites, &pstSt->uWritesCap, sizeof(dao_written_st))))
  {
    return;
  }
  pstW = &pstSt->pstWrites[pstSt->uWritesLen++];
  memset(pstW, 0, sizeof(*pstW));
  pstW->i64At = pstEv->i64Ts;
  (void)dao_actor_copy(&pstEv->stActor, &pstW->stActor);
  pstW->bHasActor = DM_TRUE;
  pstW->pcDraft = dao_st_jdup_def(pstD, "draft");
  pstW->pcCard = dao_st_jdup_def(pstD, "card");
  pstW->pcPath = dao_st_jdup_def(pstD, "path");
  if (DM_TRUE == dao_st_ju64(pstD, "from_version", &u64V))
  {
    pstW->u32FromVer = (uint32)u64V;
    pstW->bHasFromVer = DM_TRUE;
  }
  if (DM_TRUE == dao_st_ju64(pstD, "to_version", &u64V))
  {
    pstW->u32ToVer = (uint32)u64V;
  }
  pstW->pcChange = dao_st_jdup_def(pstD, "change");
  pstW->pcCommit = dao_st_jdup_opt(pstD, "commit");
  pstW->pcWrittenBy = dao_st_jdup_opt(pstD, "written_by");
  pstW->pcApprovedBy = dao_st_jdup_opt(pstD, "approved_by");
  pstW->bSevere = dao_st_jbool(pstD, "severe", DM_FALSE);
  dao_sv_init(&pstW->stNotify);
  dao_st_sv_from_jarr(dao_json_obj_get(pstD, "notify"), &pstW->stNotify);
  dao_sv_init(&pstW->stDownstream);
  dao_st_sv_from_jarr(dao_json_obj_get(pstD, "downstream"), &pstW->stDownstream);
  dao_sv_init(&pstW->stRetired);
  dao_st_sv_from_jarr(dao_json_obj_get(pstD, "retired"), &pstW->stRetired);
  pstDr = dao_st_find_draft_mut(pstSt, pstW->pcDraft);
  if (NULL != pstDr)
  {
    pstDr->bWritten = DM_TRUE;
    pstDr->u32WrittenVer = pstW->u32ToVer;
    pstDr->i64WrittenAt = pstEv->i64Ts;
    dao_mem_free(pstDr->pcWrittenCommit);
    pstDr->pcWrittenCommit =
        (NULL != pstW->pcCommit) ? dao_strdup_tag(pstW->pcCommit, DAO_MEM_TAG_STATE) : NULL;
  }
  for (uIdx = 0u; uIdx < pstW->stNotify.uLen; uIdx++)
  {
    dao_task_st *pstT = dao_st_find_task_mut(pstSt, pstW->stNotify.ppcItems[uIdx]);
    if (NULL != pstT)
    {
      dao_sb_st stMsg;
      dao_sb_init(&stMsg);
      (void)dao_sb_appendf(&stMsg, "%s updated to v%u (%s)", pstW->pcCard, (unsigned)pstW->u32ToVer,
                           pstW->pcChange);
      (void)dao_sv_push(&pstT->stNotices, stMsg.pcData);
      dao_sb_free(&stMsg);
    }
  }
  return;
}

static void dao__apply_drafted(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const dao_json_st *pstD = pstEv->pstData;
  const char *pcId = dao_st_jstr(pstD, "id");
  dao_draft_st *pstDr = NULL;
  uint64 u64Bv = 0u;

  if (NULL == pcId)
  {
    return;
  }
  pstDr = dao_st_find_draft_mut(pstSt, pcId);
  if (NULL == pstDr)
  {
    uint32 u32NewIdx = (uint32)pstSt->uDraftsLen;
    if ((pstSt->uDraftsLen == pstSt->uDraftsCap) &&
        (DM_FALSE ==
         dao_st_grow_array((void **)&pstSt->pstDrafts, &pstSt->uDraftsCap, sizeof(dao_draft_st))))
    {
      return;
    }
    pstDr = &pstSt->pstDrafts[pstSt->uDraftsLen++];
    memset(pstDr, 0, sizeof(*pstDr));
    pstDr->pcId = dao_strdup_tag(pcId, DAO_MEM_TAG_STATE);
    dao_st_idx_insert_draft(pstSt, u32NewIdx);
  }
  else
  {
    size_t uK = 0u;
    dao_mem_free(pstDr->pcId);
    dao_actor_free(&pstDr->stActor);
    dao_mem_free(pstDr->pcKind);
    dao_mem_free(pstDr->pcCard);
    dao_sv_free(&pstDr->stCards);
    dao_mem_free(pstDr->pcLayer);
    dao_mem_free(pstDr->pcDomain);
    dao_mem_free(pstDr->pcChange);
    dao_mem_free(pstDr->pcContent);
    dao_mem_free(pstDr->pcConfig);
    dao_mem_free(pstDr->pcVisibility);
    dao_mem_free(pstDr->pcGap);
    dao_mem_free(pstDr->pcFromTask);
    dao_sv_free(&pstDr->stProblems);
    dao_kv_free(&pstDr->stFields);
    dao_kv_free(&pstDr->stRestatement);
    dao_mem_free(pstDr->pcVoided);
    dao_mem_free(pstDr->pcVoidedWas);
    dao_actor_free(&pstDr->stVoidedBy);
    dao_mem_free(pstDr->pcPresentedVia);
    dao_mem_free(pstDr->pcLevel);
    dao_mem_free(pstDr->pcWrittenCommit);
    for (uK = 0u; uK < pstDr->uAppsLen; uK++)
    {
      dao_actor_free(&pstDr->pstApps[uK].stActor);
      dao_mem_free(pstDr->pstApps[uK].pcDecision);
      dao_mem_free(pstDr->pstApps[uK].pcNote);
      dao_mem_free(pstDr->pstApps[uK].pcReviewRef);
      dao_mem_free(pstDr->pstApps[uK].pcLevel);
    }
    dao_mem_free(pstDr->pstApps);
    dao_sv_free(&pstDr->stBatchFiles);
    memset(pstDr, 0, sizeof(*pstDr));
    pstDr->pcId = dao_strdup_tag(pcId, DAO_MEM_TAG_STATE);
  }
  pstDr->i64At = pstEv->i64Ts;
  (void)dao_actor_copy(&pstEv->stActor, &pstDr->stActor);
  pstDr->bHasActor = DM_TRUE;
  pstDr->pcKind = dao_st_jdup_def(pstD, "kind");
  pstDr->pcCard = dao_st_jdup_opt(pstD, "card");
  dao_sv_init(&pstDr->stCards);
  dao_st_sv_from_jarr(dao_json_obj_get(pstD, "cards"), &pstDr->stCards);
  pstDr->pcLayer = dao_st_jdup_def(pstD, "layer");
  pstDr->pcDomain = dao_st_jdup_def(pstD, "domain");
  pstDr->pcChange = dao_st_jdup_opt(pstD, "change");
  pstDr->pcContent = dao_st_jdup_opt(pstD, "content");
  pstDr->pcConfig = dao_st_jdup_opt(pstD, "config");
  pstDr->pcVisibility = dao_st_jdup_opt(pstD, "visibility");
  pstDr->pcGap = dao_st_jdup_opt(pstD, "gap");
  pstDr->pcFromTask = dao_st_jdup_opt(pstD, "from_task");
  dao_sv_init(&pstDr->stProblems);
  dao_st_sv_from_jarr(dao_json_obj_get(pstD, "problems"), &pstDr->stProblems);
  if (DM_TRUE == dao_st_ju64(pstD, "base_version", &u64Bv))
  {
    pstDr->u32BaseVer = (uint32)u64Bv;
    pstDr->bHasBaseVer = DM_TRUE;
  }
  dao_kv_init(&pstDr->stFields);
  dao_st_kv_from_jobj(dao_json_obj_get(pstD, "fields"), &pstDr->stFields);
  pstDr->bFromUserWords = dao_st_jbool(pstD, "from_user_words", DM_FALSE);
  dao_kv_init(&pstDr->stRestatement);
  dao_st_kv_from_jobj(dao_json_obj_get(pstD, "restatement"), &pstDr->stRestatement);
  pstDr->bSevere = dao_st_jbool(pstD, "severe", DM_FALSE);
  pstDr->pcLevel = dao_st_jdup_opt(pstD, "level");
  pstDr->bIsBatch = (0 == strcmp(pstEv->pcKind, "batch_drafted")) ? DM_TRUE : DM_FALSE;
  dao_sv_init(&pstDr->stBatchFiles);
  dao_st_sv_from_jarr(dao_json_obj_get(pstD, "files"), &pstDr->stBatchFiles);
  return;
}

static void dao__apply_draft_events(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const dao_json_st *pstD = pstEv->pstData;

  if ((0 == strcmp(pstEv->pcKind, "drafted")) || (0 == strcmp(pstEv->pcKind, "batch_drafted")))
  {
    dao__apply_drafted(pstSt, pstEv);
    return;
  }

  if (0 == strcmp(pstEv->pcKind, "draft_voided"))
  {
    dao_draft_st *pstDr = dao_st_find_draft_mut(pstSt, dao_st_jstr(pstD, "draft"));
    if (NULL != pstDr)
    {
      dao_mem_free(pstDr->pcVoided);
      dao_mem_free(pstDr->pcVoidedWas);
      dao_actor_free(&pstDr->stVoidedBy);
      pstDr->pcVoided = dao_st_jdup_def(pstD, "reason");
      pstDr->pcVoidedWas = dao_st_jdup_opt(pstD, "was");
      (void)dao_actor_copy(&pstEv->stActor, &pstDr->stVoidedBy);
      pstDr->bHasVoidedBy = DM_TRUE;
      pstDr->i64VoidedAt = pstEv->i64Ts;
      pstDr->bHasVoidedAt = DM_TRUE;
    }
    return;
  }

  if (0 == strcmp(pstEv->pcKind, "presented"))
  {
    dao_draft_st *pstDr = dao_st_find_draft_mut(pstSt, dao_st_jstr(pstD, "draft"));
    if ((NULL != pstDr) && (DM_FALSE == pstDr->bHasPresentedAt))
    {
      pstDr->i64PresentedAt = pstEv->i64Ts;
      pstDr->bHasPresentedAt = DM_TRUE;
      pstDr->pcPresentedVia = dao_st_jdup_def(pstD, "via");
    }
    return;
  }

  if (0 == strcmp(pstEv->pcKind, "approved"))
  {
    dao_draft_st *pstDr = dao_st_find_draft_mut(pstSt, dao_st_jstr(pstD, "draft"));
    dao_approval_rec_st *pstA = NULL;
    if (NULL == pstDr)
    {
      return;
    }
    if ((pstDr->uAppsLen == pstDr->uAppsCap) &&
        (DM_FALSE == dao_st_grow_array((void **)&pstDr->pstApps, &pstDr->uAppsCap,
                                       sizeof(dao_approval_rec_st))))
    {
      return;
    }
    pstA = &pstDr->pstApps[pstDr->uAppsLen++];
    memset(pstA, 0, sizeof(*pstA));
    pstA->i64At = pstEv->i64Ts;
    (void)dao_actor_copy(&pstEv->stActor, &pstA->stActor);
    pstA->bHasActor = DM_TRUE;
    pstA->pcDecision = dao_st_jdup_def(pstD, "decision");
    pstA->pcNote = dao_st_jdup_def(pstD, "note");
    pstA->pcReviewRef = dao_st_jdup_opt(pstD, "review_ref");
    pstA->pcLevel = dao_st_jdup_opt(pstD, "level");
    pstA->bOnBehalf = dao_st_jbool(pstD, "on_behalf", DM_FALSE);
    return;
  }

  if (0 == strcmp(pstEv->pcKind, "written"))
  {
    dao__apply_written(pstSt, pstEv);
  }
  return;
}

static void dao__apply_settled_applied(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const dao_json_st *pstD = pstEv->pstData;
  dao_settled_st *pstS = dao_st_find_settled_mut(pstSt, dao_st_jstr(pstD, "settled"));
  dao_settled_apply_st *pstA = NULL;
  dao_sb_st stBy;

  if (NULL == pstS)
  {
    return;
  }
  if ((pstS->uAppliedLen == pstS->uAppliedCap) &&
      (DM_FALSE == dao_st_grow_array((void **)&pstS->pstApplied, &pstS->uAppliedCap,
                                     sizeof(dao_settled_apply_st))))
  {
    return;
  }
  pstA = &pstS->pstApplied[pstS->uAppliedLen++];
  memset(pstA, 0, sizeof(*pstA));
  pstA->i64At = pstEv->i64Ts;
  pstA->pcWhat = dao_st_jdup_def(pstD, "what");
  pstA->pcEpisode = dao_st_jdup_def(pstD, "episode");
  pstA->pcTime = dao_st_jdup_opt(pstD, "time");
  pstA->pcTask = dao_st_jdup_opt(pstD, "task");
  dao_sb_init(&stBy);
  (void)dao_actor_label(&pstEv->stActor, &stBy);
  pstA->pcBy = dao_strdup_tag(stBy.pcData, DAO_MEM_TAG_STATE);
  dao_sb_free(&stBy);
  return;
}

static void dao__apply_settled_and_misc(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const dao_json_st *pstD = pstEv->pstData;

  if (0 == strcmp(pstEv->pcKind, "trigger_closed"))
  {
    const char *pcKey = dao_st_jstr(pstD, "key");
    const char *pcNote = dao_st_jstr(pstD, "note");
    if (NULL != pcKey)
    {
      char acTs[32];
      (void)dao_kv_set(&pstSt->stClosedTrigs, pcKey, (NULL != pcNote) ? pcNote : "");
      (void)snprintf(acTs, sizeof(acTs), "%lld", (long long)pstEv->i64Ts);
      (void)dao_kv_set(&pstSt->stClosedTrigTs, pcKey, acTs);
    }
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "settled_recorded"))
  {
    const char *pcId = dao_st_jstr(pstD, "id");
    dao_settled_st *pstS = NULL;
    if (NULL == pcId)
    {
      return;
    }
    pstS = dao_st_find_settled_mut(pstSt, pcId);
    if (NULL == pstS)
    {
      uint32 u32NewIdx = (uint32)pstSt->uSettledLen;
      if ((pstSt->uSettledLen == pstSt->uSettledCap) &&
          (DM_FALSE == dao_st_grow_array((void **)&pstSt->pstSettled, &pstSt->uSettledCap,
                                         sizeof(dao_settled_st))))
      {
        return;
      }
      pstS = &pstSt->pstSettled[pstSt->uSettledLen++];
      memset(pstS, 0, sizeof(*pstS));
      pstS->pcId = dao_strdup_tag(pcId, DAO_MEM_TAG_STATE);
      dao_st_idx_insert_settled(pstSt, u32NewIdx);
    }
    else
    {
      dao_st_settled_clear(pstS);
      pstS->pcId = dao_strdup_tag(pcId, DAO_MEM_TAG_STATE);
    }
    pstS->i64At = pstEv->i64Ts;
    pstS->u64RecordedSeq = (uint64)pstSt->uEvents;
    (void)dao_actor_copy(&pstEv->stActor, &pstS->stActor);
    pstS->bHasActor = DM_TRUE;
    pstS->pcContent = dao_st_jdup_def(pstD, "content");
    pstS->pcQuote = dao_st_jdup_def(pstD, "quote");
    pstS->pcScope = dao_st_jdup_def(pstD, "scope");
    pstS->pcScopeValue = dao_st_jdup_def(pstD, "scope_value");
    pstS->pcDate = dao_st_jdup_def(pstD, "date");
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "settled_changed"))
  {
    dao_settled_st *pstS = dao_st_find_settled_mut(pstSt, dao_st_jstr(pstD, "settled"));
    const char *pcAct = dao_st_jstr(pstD, "action");
    if (NULL != pstS)
    {
      dao_sb_st stHist;
      dao_sb_init(&stHist);
      if ((NULL != pcAct) && (0 == strcmp(pcAct, "\xe6\x92\xa4\xe5\x9b\x9e")))
      {
        dao_mem_free(pstS->pcRevoked);
        pstS->pcRevoked = dao_st_jdup_def(pstD, "note");
        (void)dao_sb_appendf(&stHist, "%s: %s", pcAct,
                             (NULL != pstS->pcRevoked) ? pstS->pcRevoked : "");
      }
      else if ((NULL != pcAct) && (0 == strcmp(pcAct, "\xe6\x94\xb6\xe7\xaa\x84")))
      {
        dao_mem_free(pstS->pcScope);
        dao_mem_free(pstS->pcScopeValue);
        pstS->pcScope = dao_st_jdup_def(pstD, "scope");
        pstS->pcScopeValue = dao_st_jdup_def(pstD, "scope_value");
        (void)dao_sb_appendf(&stHist, "%s -> %s:%s", pcAct, pstS->pcScope, pstS->pcScopeValue);
      }
      if (stHist.uLen > 0u)
      {
        (void)dao_sv_push(&pstS->stHistory, stHist.pcData);
      }
      dao_sb_free(&stHist);
      pstS->uHistoryLen++;
    }
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "settled_applied"))
  {
    dao__apply_settled_applied(pstSt, pstEv);
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "imported"))
  {
    pstSt->uImportsLen++;
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "refused"))
  {
    dao_refusal_st *pstRef = NULL;
    if ((pstSt->uRefusalsLen == pstSt->uRefusalsCap) &&
        (DM_FALSE == dao_st_grow_array((void **)&pstSt->pstRefusals, &pstSt->uRefusalsCap,
                                       sizeof(dao_refusal_st))))
    {
      return;
    }
    pstRef = &pstSt->pstRefusals[pstSt->uRefusalsLen++];
    memset(pstRef, 0, sizeof(*pstRef));
    pstRef->i64At = pstEv->i64Ts;
    (void)dao_actor_copy(&pstEv->stActor, &pstRef->stActor);
    pstRef->pcTool = dao_st_jdup_def(pstD, "tool");
    pstRef->pcCode = dao_st_jdup_def(pstD, "code");
    pstRef->pcMessage = dao_st_jdup_def(pstD, "message");
  }
  return;
}

static bool_t dao__should_auto_resume(dm_in const char *pcKind)
{
  return ((0 == strcmp(pcKind, "selected")) || (0 == strcmp(pcKind, "skipped")) ||
          (0 == strcmp(pcKind, "nocard")) || (0 == strcmp(pcKind, "reused")) ||
          (0 == strcmp(pcKind, "backed")) || (0 == strcmp(pcKind, "backfilled")) ||
          (0 == strcmp(pcKind, "finished")) || (0 == strcmp(pcKind, "abandoned")))
             ? DM_TRUE
             : DM_FALSE;
}

static void dao__apply_task_lifecycle(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const dao_json_st *pstD = pstEv->pstData;
  dao_task_st *pstT = dao_st_task_of_ev(pstSt, pstEv);

  if (0 == strcmp(pstEv->pcKind, "waiting"))
  {
    if ((NULL != pstT) && (DM_TRUE == dao_state_task_is_open(pstT)) && (NULL == pstT->pcWaiting))
    {
      if (DAO_PEND_NONE == pstT->stPending.eKind)
      {
        dao__task_push_hold(pstT, pstEv->i64Ts);
      }
      pstT->pcWaiting = dao_st_jdup_def(pstD, "upstream");
    }
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "searched"))
  {
    pstSt->uSearchesLen++;
    if (NULL != pstT)
    {
      const char *pcL = dao_st_jstr(pstD, "layer");
      const char *pcQ = dao_st_jstr(pstD, "query");
      pstT->uSearchCount++;
      if ((NULL != pcL) && ('\0' != pcL[0]))
      {
        (void)dao_sv_push(&pstT->stSearchedLayers, pcL);
      }
      if ((NULL != pcQ) && ('\0' != pcQ[0]))
      {
        const char *pcKey = ((NULL != pcL) && ('\0' != pcL[0])) ? pcL : "*";
        (void)dao_kv_set(&pstT->stSearchedQueries, pcKey, pcQ);
      }
    }
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "viewed"))
  {
    if (NULL != pstT)
    {
      const char *pcC = dao_st_jstr(pstD, "card");
      bool_t bViewerOk =
          ((DAO_ROLE_DIRECTOR == pstEv->stActor.eRole) || (DAO_ROLE_USER == pstEv->stActor.eRole) ||
           ((NULL != pstEv->stActor.pcName) && (NULL != pstT->pcPost) &&
            (0 == strcmp(pstEv->stActor.pcName, pstT->pcPost))))
              ? DM_TRUE
              : DM_FALSE;
      pstT->uViewCount++;
      if ((NULL != pcC) && ('\0' != pcC[0]) && (DM_TRUE == bViewerOk))
      {
        (void)dao_sv_push(&pstT->stViewedCards, pcC);
      }
    }
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "try_new_marked"))
  {
    if ((NULL != pstT) &&
        ((DAO_ROLE_DIRECTOR == pstEv->stActor.eRole) || (DAO_ROLE_USER == pstEv->stActor.eRole)))
    {
      pstT->bTryNew = dao_st_jbool(pstD, "try_new", DM_TRUE);
      dao_mem_free(pstT->pcTryNewBy);
      pstT->pcTryNewBy = (DM_TRUE == pstT->bTryNew)
                             ? dao_strdup_tag(dao_role_zh(pstEv->stActor.eRole), DAO_MEM_TAG_STATE)
                             : NULL;
    }
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "reused"))
  {
    const dao_json_st *pstSteps = dao_json_obj_get(pstD, "steps");
    if ((NULL != pstT) && (NULL != pstSteps) && (DAO_JSON_ARR == pstSteps->eType))
    {
      size_t uIdx = 0u;
      for (uIdx = 0u; uIdx < pstSteps->u.stArr.uLen; uIdx++)
      {
        dao_step_st stS;
        if (DM_TRUE == dao__parse_step(pstSteps->u.stArr.ppstItems[uIdx], pstEv->i64Ts, &stS))
        {
          dao__task_put_step(pstT, &stS, DM_FALSE);
        }
      }
    }
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "finished"))
  {
    if (NULL != pstT)
    {
      dao_st_finish_free(&pstT->stFinish);
      pstT->bHasFinish = DM_TRUE;
      pstT->stFinish.i64At = pstEv->i64Ts;
      dao__parse_file_refs(dao_json_obj_get(pstD, "outputs"), &pstT->stFinish.pstOutputs,
                           &pstT->stFinish.uOutputsLen);
      pstT->stFinish.pcNoOutputReason = dao_st_jdup_opt(pstD, "no_output_reason");
      dao_kv_init(&pstT->stFinish.stGateEvidence);
      dao_st_kv_from_jobj(dao_json_obj_get(pstD, "gate_evidence"), &pstT->stFinish.stGateEvidence);
      dao_kv_init(&pstT->stFinish.stGateWaive);
      dao_st_kv_from_jobj(dao_json_obj_get(pstD, "gate_waive"), &pstT->stFinish.stGateWaive);
      pstT->stFinish.pcCoverage = dao_st_jdup_opt(pstD, "coverage");
      pstT->stFinish.pcTier = dao_st_jdup_opt(pstD, "tier");
      pstT->stFinish.pcDoubles = dao_st_jdup_opt(pstD, "doubles");
      if (NULL == pstT->pcEscalationRef)
      {
        pstT->pcEscalationRef = dao_st_jdup_opt(pstD, "escalation_ref");
      }
      pstT->i64Ended = pstEv->i64Ts;
      pstT->bHasEnded = DM_TRUE;
    }
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "abandoned"))
  {
    if (NULL != pstT)
    {
      dao_sb_st stLbl;
      dao_sb_init(&stLbl);
      (void)dao_actor_label(&pstEv->stActor, &stLbl);
      dao_mem_free(pstT->pcAbandoned);
      dao_mem_free(pstT->pcAbandonedBy);
      pstT->pcAbandoned = dao_st_jdup_def(pstD, "reason");
      pstT->pcAbandonedBy = dao_strdup_tag(stLbl.pcData, DAO_MEM_TAG_STATE);
      dao_sb_free(&stLbl);
      pstT->i64Ended = pstEv->i64Ts;
      pstT->bHasEnded = DM_TRUE;
      dao__task_set_pending(pstT, DAO_PEND_NONE, NULL, NULL, pstEv->i64Ts);
    }
  }
  return;
}

static void dao__apply_auto_skip_cleared(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  dao_task_st *pstT = dao_st_task_of_ev(pstSt, pstEv);
  const char *pcAfter = dao_st_jstr(pstEv->pstData, "after_layer");
  dao_layer_et eAfter = (NULL != pcAfter) ? dao_layer_parse(pcAfter) : DAO_LAYER_NONE;
  size_t uIdx = 0u;
  size_t uKeep = 0u;

  if ((NULL == pstT) || (DAO_LAYER_NONE == eAfter))
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    dao_step_st *pstS = &pstT->pstSteps[uIdx];
    if ((DAO_STEP_SKIPPED == pstS->eHow) && (DM_TRUE == pstS->bAutoSkip) &&
        ((int)pstS->eLayer > (int)eAfter))
    {
      dao_st_step_free(pstS);
      continue;
    }
    if (uKeep != uIdx)
    {
      pstT->pstSteps[uKeep] = *pstS;
    }
    uKeep++;
  }
  pstT->uStepsLen = uKeep;
  return;
}

static void dao__apply_trace_snapshot(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const dao_json_st *pstD = pstEv->pstData;
  dao_trace_snapshot_st *pstTr = NULL;
  uint64 u64V = 0u;
  const char *pcZone = NULL;

  if ((pstSt->uTracesLen == pstSt->uTracesCap) &&
      (DM_FALSE == dao_st_grow_array((void **)&pstSt->pstTraces, &pstSt->uTracesCap,
                                     sizeof(dao_trace_snapshot_st))))
  {
    return;
  }
  pstTr = &pstSt->pstTraces[pstSt->uTracesLen++];
  memset(pstTr, 0, sizeof(*pstTr));
  pstTr->i64At = pstEv->i64Ts;
  pstTr->pcTask = (NULL != pstEv->pcTask) ? dao_strdup_tag(pstEv->pcTask, DAO_MEM_TAG_STATE)
                                          : dao_st_jdup_def(pstD, "task");
  pstTr->pcModel = dao_st_jdup_opt(pstD, "model");
  pstTr->pcRole = dao_st_jdup_opt(pstD, "role");
  pstTr->pcClaimVsActual = dao_st_jdup_def(pstD, "claim_vs_actual");
  pstTr->bMismatch = ((NULL != pstTr->pcClaimVsActual) &&
                      (0 == strcmp(pstTr->pcClaimVsActual, "MISMATCH")))
                         ? DM_TRUE
                         : DM_FALSE;
  dao_sv_init(&pstTr->stDiscrepancies);
  dao_st_sv_from_jarr(dao_json_obj_get(pstD, "discrepancies"), &pstTr->stDiscrepancies);
  {
    const dao_json_st *pstGitArr = dao_json_obj_get(pstD, "git_diff_files");
    dao_sv_init(&pstTr->stGitDiffFiles);
    if ((NULL != pstGitArr) && (DAO_JSON_ARR == pstGitArr->eType))
    {
      pstTr->bHasGitDiffFiles = DM_TRUE;
      dao_st_sv_from_jarr(pstGitArr, &pstTr->stGitDiffFiles);
    }
    pstTr->bGitDiffProbed = dao_st_jbool(pstD, "git_diff_probed", DM_FALSE);
    pstTr->bGitDirtyHashesProbed = dao_st_jbool(pstD, "git_dirty_hashes_probed", DM_FALSE);
    pstTr->bGitExplicitCwd = dao_st_jbool(pstD, "git_explicit_cwd", DM_FALSE);
    pstTr->pcGitTop = dao_st_jdup_opt(pstD, "git_toplevel");
    pstTr->pcGitHead = dao_st_jdup_opt(pstD, "git_head");
    pstTr->pcGitDirtyProbeError = dao_st_jdup_opt(pstD, "git_dirty_probe_error");
    pstTr->pcGitDirtyProbePath = dao_st_jdup_opt(pstD, "git_dirty_probe_path");
    dao_kv_init(&pstTr->stGitDirtyHashes);
    dao_st_kv_from_jobj(dao_json_obj_get(pstD, "git_dirty_hashes"), &pstTr->stGitDirtyHashes);
  }
  if (DM_TRUE == dao_st_ju64(pstD, "compact_count", &u64V))
  {
    pstTr->u32CompactCount = (uint32)u64V;
  }
  if (DM_TRUE == dao_st_ju64(pstD, "current_context", &u64V))
  {
    pstTr->u64CurrentContext = u64V;
  }
  if (DM_TRUE == dao_st_ju64(pstD, "peak_context", &u64V))
  {
    pstTr->u64PeakContext = u64V;
  }
  pcZone = dao_st_jstr(pstD, "zone");
  if ((NULL != pcZone) && ('\0' != pcZone[0]))
  {
    (void)snprintf(pstTr->acZone, sizeof(pstTr->acZone), "%s", pcZone);
  }
  {
    const char *pcCov = dao_st_jstr(pstD, "coverage");
    const char *pcTier = dao_st_jstr(pstD, "tier");
    const char *pcDoubles = dao_st_jstr(pstD, "doubles");
    const char *pcScale = dao_st_jstr(pstD, "scale");
    const char *pcDownFrom = dao_st_jstr(pstD, "scale_downgrade_from");
    const char *pcOvRef = dao_st_jstr(pstD, "scale_override_ref");
    if ((NULL != pcCov) && ('\0' != pcCov[0]))
    {
      (void)snprintf(pstTr->acCoverage, sizeof(pstTr->acCoverage), "%s", pcCov);
    }
    if ((NULL != pcTier) && ('\0' != pcTier[0]))
    {
      (void)snprintf(pstTr->acTier, sizeof(pstTr->acTier), "%s", pcTier);
    }
    if ((NULL != pcDoubles) && ('\0' != pcDoubles[0]))
    {
      (void)snprintf(pstTr->acDoubles, sizeof(pstTr->acDoubles), "%s", pcDoubles);
    }
    if ((NULL != pcScale) && ('\0' != pcScale[0]))
    {
      (void)snprintf(pstTr->acScale, sizeof(pstTr->acScale), "%s", pcScale);
    }
    pstTr->bScaleDowngrade = dao_st_jbool(pstD, "scale_downgrade", DM_FALSE);
    if ((NULL != pcDownFrom) && ('\0' != pcDownFrom[0]))
    {
      (void)snprintf(pstTr->acScaleDowngradeFrom, sizeof(pstTr->acScaleDowngradeFrom), "%s",
                     pcDownFrom);
    }
    if ((NULL != pcOvRef) && ('\0' != pcOvRef[0]))
    {
      (void)snprintf(pstTr->acScaleOverrideRef, sizeof(pstTr->acScaleOverrideRef), "%s", pcOvRef);
    }
  }
  return;
}

static bool_t dao__target_missing(dm_in const dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const char *pcK = pstEv->pcKind;

  if (0 == strcmp(pcK, "judged"))
  {
    return (NULL == dao_state_find_judgment(pstSt, dao_st_jstr(pstEv->pstData, "judgment")))
               ? DM_TRUE
               : DM_FALSE;
  }
  if ((0 == strcmp(pcK, "approved")) || (0 == strcmp(pcK, "draft_voided")) ||
      (0 == strcmp(pcK, "presented")))
  {
    return (NULL == dao_state_find_draft(pstSt, dao_st_jstr(pstEv->pstData, "draft"))) ? DM_TRUE
                                                                                       : DM_FALSE;
  }
  if ((0 == strcmp(pcK, "settled_changed")) || (0 == strcmp(pcK, "settled_applied")))
  {
    return (NULL == dao_state_find_settled(pstSt, dao_st_jstr(pstEv->pstData, "settled")))
               ? DM_TRUE
               : DM_FALSE;
  }
  if ((0 == strcmp(pcK, "selected")) || (0 == strcmp(pcK, "skipped")) ||
      (0 == strcmp(pcK, "nocard")) || (0 == strcmp(pcK, "reused")) ||
      (0 == strcmp(pcK, "backed")) || (0 == strcmp(pcK, "backfilled")) ||
      (0 == strcmp(pcK, "finished")) || (0 == strcmp(pcK, "abandoned")) ||
      (0 == strcmp(pcK, "usage")) || (0 == strcmp(pcK, "viewed")) ||
      (0 == strcmp(pcK, "try_new_marked")) || (0 == strcmp(pcK, "waiting")) ||
      (0 == strcmp(pcK, "auto_skip_cleared")) || (0 == strcmp(pcK, "trace_snapshot")))
  {
    if ((NULL != pstEv->pcTask) && ('\0' != pstEv->pcTask[0]))
    {
      return (NULL == dao_state_find_task(pstSt, pstEv->pcTask)) ? DM_TRUE : DM_FALSE;
    }
  }
  return DM_FALSE;
}

static void dao__apply_event(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const char *pcK = pstEv->pcKind;

  pstSt->uEvents++;
  if (DM_FALSE == pstSt->bHasFirstTs)
  {
    pstSt->i64FirstTs = pstEv->i64Ts;
    pstSt->bHasFirstTs = DM_TRUE;
  }
  pstSt->i64LastTs = pstEv->i64Ts;
  pstSt->bHasLastTs = DM_TRUE;

  if (DM_TRUE == dao__should_auto_resume(pcK))
  {
    dao_task_st *pstT = dao_st_task_of_ev(pstSt, pstEv);
    if (NULL != pstT)
    {
      dao__task_resume_waiting(pstT, pstEv->i64Ts);
    }
  }

  if (0 == strcmp(pcK, "task_started"))
  {
    dao__apply_task_started(pstSt, pstEv);
    {
      dao_task_st *pstNewT = dao_st_task_of_ev(pstSt, pstEv);
      if (NULL != pstNewT)
      {
        pstNewT->i64LastActivity = pstEv->i64Ts;
      }
    }
    return;
  }
  {
    dao_task_st *pstT = dao_st_task_of_ev(pstSt, pstEv);
    if ((NULL != pstT) && (pstEv->i64Ts > pstT->i64LastActivity))
    {
      pstT->i64LastActivity = pstEv->i64Ts;
    }
  }
  if ((0 == strcmp(pcK, "selected")) || (0 == strcmp(pcK, "skipped")) ||
      (0 == strcmp(pcK, "nocard")))
  {
    dao__apply_step_event(pstSt, pstEv);
  }
  else if (0 == strcmp(pcK, "backed"))
  {
    dao__apply_backed(pstSt, pstEv);
  }
  else if (0 == strcmp(pcK, "backfilled"))
  {
    dao__apply_backfilled(pstSt, pstEv);
  }
  else if (0 == strcmp(pcK, "usage"))
  {
    dao__apply_usage(pstSt, pstEv);
  }
  else if ((0 == strcmp(pcK, "reviewed")) || (0 == strcmp(pcK, "judgment_opened")))
  {
    dao__apply_review_and_judg(pstSt, pstEv);
  }
  else if (0 == strcmp(pcK, "judged"))
  {
    dao__apply_judged(pstSt, pstEv);
  }
  else if ((0 == strcmp(pcK, "gap_reported")) || (0 == strcmp(pcK, "gap_resolved")))
  {
    dao__apply_gap_events(pstSt, pstEv);
  }
  else if (0 == strcmp(pcK, "auto_skip_cleared"))
  {
    dao__apply_auto_skip_cleared(pstSt, pstEv);
  }
  else if (0 == strcmp(pcK, "trace_snapshot"))
  {
    dao__apply_trace_snapshot(pstSt, pstEv);
  }
  else if ((0 == strcmp(pcK, "drafted")) || (0 == strcmp(pcK, "batch_drafted")) ||
           (0 == strcmp(pcK, "draft_voided")) || (0 == strcmp(pcK, "presented")) ||
           (0 == strcmp(pcK, "approved")) || (0 == strcmp(pcK, "written")))
  {
    dao__apply_draft_events(pstSt, pstEv);
  }
  else if ((0 == strcmp(pcK, "waiting")) || (0 == strcmp(pcK, "searched")) ||
           (0 == strcmp(pcK, "viewed")) || (0 == strcmp(pcK, "try_new_marked")) ||
           (0 == strcmp(pcK, "reused")) || (0 == strcmp(pcK, "finished")) ||
           (0 == strcmp(pcK, "abandoned")))
  {
    dao__apply_task_lifecycle(pstSt, pstEv);
  }
  else
  {
    dao__apply_settled_and_misc(pstSt, pstEv);
  }
  return;
}

/* ==========================================================================
 * 公开入口：两遍折叠、缓存加载、只读查询与释放
 * ========================================================================== */

static void dao__drain_deferred(dm_io dao_state_st *pstSt, dm_io const dao_event_st **ppstDef,
                                dm_io size_t *puDefLen)
{
  bool_t bProgress = DM_TRUE;

  while ((DM_TRUE == bProgress) && (*puDefLen > 0u))
  {
    size_t uD = 0u;
    bProgress = DM_FALSE;
    for (uD = 0u; uD < *puDefLen; uD++)
    {
      if (DM_FALSE == dao__target_missing(pstSt, ppstDef[uD]))
      {
        const dao_event_st *pstReady = ppstDef[uD];
        if (uD + 1u < *puDefLen)
        {
          memmove(&ppstDef[uD], &ppstDef[uD + 1u],
                  (*puDefLen - uD - 1u) * sizeof(const dao_event_st *));
        }
        (*puDefLen)--;
        dao__apply_event(pstSt, pstReady);
        bProgress = DM_TRUE;
        break;
      }
    }
  }
  return;
}

dao_err_code_et dao_state_fold(dm_in const dao_event_list_st *pstEvents,
                               dm_out dao_state_st *pstOut)
{
  const dao_event_st **ppstDef = NULL;
  size_t uDefLen = 0u;
  size_t uDefCap = 0u;
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  dao_kv_init(&pstOut->stClosedTrigs);
  dao_sv_init(&pstOut->stBadLines);
  if ((NULL == pstEvents) || (0u == pstEvents->uLen))
  {
    return DAO_ERR_OK;
  }

  for (uIdx = 0u; uIdx < pstEvents->uLen; uIdx++)
  {
    const dao_event_st *pstEv = &pstEvents->pstItems[uIdx];

    if (DM_TRUE == dao__target_missing(pstOut, pstEv))
    {
      if ((uDefLen == uDefCap) && (DM_FALSE == dao_st_grow_array((void **)&ppstDef, &uDefCap,
                                                                 sizeof(const dao_event_st *))))
      {
        dao_mem_free(ppstDef);
        dao_state_free(pstOut);
        return DAO_ERR_IO;
      }
      ppstDef[uDefLen++] = pstEv;
      continue;
    }
    dao__apply_event(pstOut, pstEv);
    dao__drain_deferred(pstOut, ppstDef, &uDefLen);
  }
  for (uIdx = 0u; uIdx < uDefLen; uIdx++)
  {
    dao__apply_event(pstOut, ppstDef[uIdx]);
  }
  dao_mem_free(ppstDef);
  return DAO_ERR_OK;
}
