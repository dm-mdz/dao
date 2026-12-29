/**
 ******************************************************************************
 * @file    dao_state.c
 * @author  dao
 * @version 0.2.0
 * @brief   30 种事件两遍折叠状态引擎与目录 mtime 缓存（严格对齐 state.rs）。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <dm/rbtree.h>

#include <ctype.h>  /* isalnum / isdigit */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtol */
#include <string.h> /* memset / strcmp / strlen / strncpy / strstr */

/* ==========================================================================
 * JSON 读取与基础释放辅助
 * ========================================================================== */

const char *dao_st_jstr(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  const dao_json_st *pstV = dao_json_obj_get(pstObj, pcKey);
  return ((NULL != pstV) && (DAO_JSON_STR == pstV->eType)) ? pstV->u.pcStr : NULL;
}

bool_t dao_st_jbool(dm_in const dao_json_st *pstObj, dm_in const char *pcKey, dm_in bool_t bDef)
{
  const dao_json_st *pstV = dao_json_obj_get(pstObj, pcKey);
  return ((NULL != pstV) && (DAO_JSON_BOOL == pstV->eType)) ? pstV->u.bVal : bDef;
}

bool_t dao_st_jnum(dm_in const dao_json_st *pstObj, dm_in const char *pcKey, dm_out double *pdOut)
{
  const dao_json_st *pstV = dao_json_obj_get(pstObj, pcKey);
  if (NULL == pstV)
  {
    return DM_FALSE;
  }
  if (DAO_JSON_INT == pstV->eType)
  {
    *pdOut = (double)pstV->u.i64Val;
    return DM_TRUE;
  }
  if (DAO_JSON_NUM == pstV->eType)
  {
    *pdOut = pstV->u.dVal;
    return DM_TRUE;
  }
  return DM_FALSE;
}

bool_t dao_st_ju64(dm_in const dao_json_st *pstObj, dm_in const char *pcKey, dm_out uint64 *pu64Out)
{
  const dao_json_st *pstV = dao_json_obj_get(pstObj, pcKey);
  if (NULL == pstV)
  {
    return DM_FALSE;
  }
  if ((DAO_JSON_INT == pstV->eType) && (pstV->u.i64Val >= 0))
  {
    *pu64Out = (uint64)pstV->u.i64Val;
    return DM_TRUE;
  }
  if ((DAO_JSON_NUM == pstV->eType) && (pstV->u.dVal >= 0.0))
  {
    *pu64Out = (uint64)pstV->u.dVal;
    return DM_TRUE;
  }
  return DM_FALSE;
}

char *dao_st_jdup_opt(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  const char *pcS = dao_st_jstr(pstObj, pcKey);
  return (NULL != pcS) ? dao_strdup_tag(pcS, DAO_MEM_TAG_STATE) : NULL;
}

char *dao_st_jdup_def(dm_in const dao_json_st *pstObj, dm_in const char *pcKey)
{
  const char *pcS = dao_st_jstr(pstObj, pcKey);
  return dao_strdup_tag((NULL != pcS) ? pcS : "", DAO_MEM_TAG_STATE);
}

dao_json_st *dao_st_jclone_opt(dm_in const dao_json_st *pstSrc)
{
  dao_sb_st stBuf;
  dao_json_st *pstCopy = NULL;
  dao_error_st stErr;

  if (NULL == pstSrc)
  {
    return dao_json_new_null();
  }
  if ((DAO_JSON_ARR == pstSrc->eType) &&
      (DAO_RW_OOM_REVIEW_CLONE == dao_rework_test_get_oom_point()))
  {
    return NULL;
  }
  dao_sb_init(&stBuf);
  dao_err_clear(&stErr);
  if (DAO_ERR_OK == dao_json_serialize(pstSrc, DM_FALSE, &stBuf))
  {
    (void)dao_json_parse(stBuf.pcData, &pstCopy, &stErr);
  }
  dao_sb_free(&stBuf);
  return pstCopy;
}

void dao_st_sv_from_jarr(dm_in const dao_json_st *pstArr, dm_io dao_sv_st *pstOut)
{
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (DAO_JSON_ARR != pstArr->eType))
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dao_json_st *pstIt = pstArr->u.stArr.ppstItems[uIdx];
    if ((NULL != pstIt) && (DAO_JSON_STR == pstIt->eType))
    {
      (void)dao_sv_push(pstOut, pstIt->u.pcStr);
    }
  }
  return;
}

void dao_st_kv_from_jobj(dm_in const dao_json_st *pstObj, dm_io dao_kvlist_st *pstOut)
{
  size_t uIdx = 0u;

  if ((NULL == pstObj) || (DAO_JSON_OBJ != pstObj->eType))
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstObj->u.stObj.uLen; uIdx++)
  {
    const dao_json_st *pstVal = pstObj->u.stObj.pstItems[uIdx].pstVal;
    if ((NULL != pstVal) && (DAO_JSON_STR == pstVal->eType))
    {
      (void)dao_kv_set(pstOut, pstObj->u.stObj.pstItems[uIdx].pcKey, pstVal->u.pcStr);
    }
  }
  return;
}

char *dao_st_extract_stage(dm_in const char *pcText)
{
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if ((NULL == pcText) || ('\0' == pcText[0]))
  {
    return NULL;
  }
  uLen = strlen(pcText);
  for (uIdx = 0u; uIdx + 1u < uLen; uIdx++)
  {
    char cCh = pcText[uIdx];
    size_t uD = 0u;
    if (('S' != cCh) && ('s' != cCh))
    {
      continue;
    }
    if ((uIdx > 0u) && (0 != isalnum((unsigned char)pcText[uIdx - 1u])))
    {
      continue;
    }
    if (0 == isdigit((unsigned char)pcText[uIdx + 1u]))
    {
      continue;
    }
    uD = 1u;
    if ((uIdx + 2u < uLen) && (0 != isdigit((unsigned char)pcText[uIdx + 2u])))
    {
      uD = 2u;
    }
    if ((uIdx + 1u + uD < uLen) && (0 != isdigit((unsigned char)pcText[uIdx + 1u + uD])))
    {
      continue;
    }
    {
      char acBuf[8];
      acBuf[0] = 'S';
      memcpy(acBuf + 1, pcText + uIdx + 1u, uD);
      acBuf[1u + uD] = '\0';
      return dao_strdup_tag(acBuf, DAO_MEM_TAG_STATE);
    }
  }
  return NULL;
}

void dao_st_step_free(dm_io dao_step_st *pstS)
{
  dao_mem_free(pstS->pcCard);
  dao_mem_free(pstS->pcReason);
  dao_mem_free(pstS->pcExpected);
  dao_mem_free(pstS->pcReusedFrom);
  dao_mem_free(pstS->pcAutoBy);
  dao_mem_free(pstS->pcApproval);
  dao_sv_free(&pstS->stPreconds);
  dao_sv_free(&pstS->stUps);
  memset(pstS, 0, sizeof(*pstS));
  return;
}

static void dao__problem_free(dm_io dao_problem_report_st *pstP)
{
  dao_mem_free(pstP->pcPhenomenon);
  dao_mem_free(pstP->pcReason);
  dao_mem_free(pstP->pcCard);
  dao_mem_free(pstP->pcStep);
  dao_mem_free(pstP->pcProblemType);
  dao_mem_free(pstP->pcLevel);
  dao_mem_free(pstP->pcRootCauseKey);
  dao_mem_free(pstP->stAns.pcVisible);
  dao_mem_free(pstP->stAns.pcScope);
  dao_mem_free(pstP->stAns.pcBottomLine);
  memset(pstP, 0, sizeof(*pstP));
  return;
}

static void dao__marks_free(dm_io dao_card_marks_st *pstArr, dm_in size_t uLen)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    dao_mem_free(pstArr[uIdx].pcCardId);
    dao_mem_free(pstArr[uIdx].puItems);
  }
  dao_mem_free(pstArr);
  return;
}

static void dao__file_refs_free(dm_io dao_file_ref_st *pstArr, dm_in size_t uLen)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    dao_mem_free(pstArr[uIdx].pcPath);
    dao_mem_free(pstArr[uIdx].pcSha);
  }
  dao_mem_free(pstArr);
  return;
}

void dao_st_backfill_free(dm_io dao_backfill_st *pstB)
{
  size_t uIdx = 0u;

  dao_mem_free(pstB->pcAchieved);
  dao_mem_free(pstB->pcResult);
  dao__file_refs_free(pstB->pstEvidence, pstB->uEvidenceLen);
  dao__marks_free(pstB->pstChecklist, pstB->uChecklistLen);
  dao__marks_free(pstB->pstNotApp, pstB->uNotAppLen);
  dao_kv_free(&pstB->stItemsCount);
  dao_kv_free(&pstB->stUpper);
  dao_kv_free(&pstB->stMethods);
  dao_kv_free(&pstB->stGateEvidence);
  dao_kv_free(&pstB->stGateWaive);
  dao__problem_free(&pstB->stProblem);
  for (uIdx = 0u; uIdx < pstB->uExtraProbsLen; uIdx++)
  {
    dao__problem_free(&pstB->pstExtraProbs[uIdx]);
  }
  dao_mem_free(pstB->pstExtraProbs);
  memset(pstB, 0, sizeof(*pstB));
  return;
}

void dao_st_finish_free(dm_io dao_finish_st *pstF)
{
  dao__file_refs_free(pstF->pstOutputs, pstF->uOutputsLen);
  dao_mem_free(pstF->pcNoOutputReason);
  dao_kv_free(&pstF->stGateEvidence);
  dao_kv_free(&pstF->stGateWaive);
  dao_mem_free(pstF->pcCoverage);
  dao_mem_free(pstF->pcTier);
  dao_mem_free(pstF->pcDoubles);
  memset(pstF, 0, sizeof(*pstF));
  return;
}

void dao_st_pending_clear(dm_io dao_pending_st *pstP)
{
  dao_mem_free(pstP->pcRefId);
  dao_mem_free(pstP->pcLayer);
  memset(pstP, 0, sizeof(*pstP));
  return;
}

void dao_st_task_free(dm_io dao_task_st *pstT)
{
  size_t uIdx = 0u;

  dao_mem_free(pstT->pcId);
  dao_mem_free(pstT->pcEpisode);
  dao_mem_free(pstT->pcSubtask);
  dao_mem_free(pstT->pcGoal);
  dao_mem_free(pstT->pcStage);
  dao_mem_free(pstT->pcWorkClass);
  dao_mem_free(pstT->pcActorTier);
  dao_mem_free(pstT->pcDomain);
  dao_mem_free(pstT->pcPost);
  dao_actor_free(&pstT->stActor);
  dao_mem_free(pstT->pcPlatformTask);
  dao_mem_free(pstT->pcTryNewBy);
  for (uIdx = 0u; uIdx < pstT->uStepsLen; uIdx++)
  {
    dao_st_step_free(&pstT->pstSteps[uIdx]);
  }
  dao_mem_free(pstT->pstSteps);
  for (uIdx = 0u; uIdx < pstT->uSideLen; uIdx++)
  {
    dao_st_step_free(&pstT->pstSide[uIdx]);
  }
  dao_mem_free(pstT->pstSide);
  for (uIdx = 0u; uIdx < pstT->uVoidedLen; uIdx++)
  {
    dao_st_step_free(&pstT->pstVoided[uIdx]);
  }
  dao_mem_free(pstT->pstVoided);
  dao_mem_free(pstT->pstHolds);
  dao_st_pending_clear(&pstT->stPending);
  dao_st_backfill_free(&pstT->stBackfill);
  dao_st_finish_free(&pstT->stFinish);
  dao_mem_free(pstT->pcAbandoned);
  dao_mem_free(pstT->pcAbandonedBy);
  dao_mem_free(pstT->pcWaiting);
  dao_mem_free(pstT->pcReworkOf);
  dao_mem_free(pstT->pcEscalationRef);
  dao_mem_free(pstT->pcScale);
  dao_mem_free(pstT->pcParentTask);
  dao_mem_free(pstT->pcExpectedScale);
  dao_mem_free(pstT->pcScaleOverrideRef);
  dao_mem_free(pstT->pcScaleDowngradeFrom);
  dao_mem_free(pstT->pcScaleDowngradeSource);
  dao_mem_free(pstT->pcLane);
  dao_mem_free(pstT->pcDesignReviewRef);
  dao_mem_free(pstT->pcBriefDesign);
  dao_sv_free(&pstT->stDesignArtifacts);
  dao_mem_free(pstT->pcModel);
  dao_sv_free(&pstT->stNotices);
  dao_sv_free(&pstT->stViewedCards);
  dao_sv_free(&pstT->stSearchedLayers);
  dao_kv_free(&pstT->stSearchedQueries);
  dao_mem_free(pstT->pcStartGitTop);
  dao_mem_free(pstT->pcStartGitHead);
  dao_mem_free(pstT->pcStartGitProbeError);
  dao_mem_free(pstT->pcStartGitProbePath);
  dao_kv_free(&pstT->stStartGitDirtyHashes);
  memset(pstT, 0, sizeof(*pstT));
  return;
}

/* ==========================================================================
 * DM 侵入式红黑树状态索引（256 槽稳定分块池 + uint32 下标，零搬移零碎片）
 * ========================================================================== */

#define DAO__ST_RB_BLK_SLOTS 256u

typedef struct dao__st_rb_node
{
  dm_rb_node_st stRb; /* 24 B (64-bit) */
  uint32 u32Idx;      /* 4 B (+ 4 B align = 32 B/node) */
} dao__st_rb_node_st;

typedef struct dao__st_rb_blk
{
  struct dao__st_rb_blk *pstNext;
  size_t uUsed;
  dao__st_rb_node_st astNodes[DAO__ST_RB_BLK_SLOTS];
} dao__st_rb_blk_st;

typedef struct dao_state_idx
{
  dm_rb_root_st stTasks;
  dm_rb_root_st stJudgs;
  dm_rb_root_st stGaps;
  dm_rb_root_st stDrafts;
  dm_rb_root_st stSettled;
  dao__st_rb_blk_st *pstPoolHead;
  bool_t bDegraded;
} dao_state_idx_st;

typedef const char *(*dao__st_key_fn)(dm_in const dao_state_st *pstSt, dm_in uint32 u32Idx);

static const char *dao__key_task(dm_in const dao_state_st *pstSt, dm_in uint32 u32Idx)
{
  return pstSt->pstTasks[u32Idx].pcId;
}

static const char *dao__key_judg(dm_in const dao_state_st *pstSt, dm_in uint32 u32Idx)
{
  return pstSt->pstJudgs[u32Idx].pcId;
}

static const char *dao__key_gap(dm_in const dao_state_st *pstSt, dm_in uint32 u32Idx)
{
  return pstSt->pstGaps[u32Idx].pcId;
}

static const char *dao__key_draft(dm_in const dao_state_st *pstSt, dm_in uint32 u32Idx)
{
  return pstSt->pstDrafts[u32Idx].pcId;
}

static const char *dao__key_settled(dm_in const dao_state_st *pstSt, dm_in uint32 u32Idx)
{
  return pstSt->pstSettled[u32Idx].pcId;
}

static dao_state_idx_st *dao__st_idx_ensure(dm_io dao_state_st *pstSt)
{
  if (NULL == pstSt->pstIdx)
  {
    size_t uTotal = pstSt->uTasksLen + pstSt->uJudgsLen + pstSt->uGapsLen + pstSt->uDraftsLen +
                    pstSt->uSettledLen;
    /* 首次分配若已失败（已有 >1 个实体未入树），永久降级线性扫描，绝不构建残缺红黑树 */
    if (uTotal > 1u)
    {
      return NULL;
    }
    pstSt->pstIdx =
        (dao_state_idx_st *)dao_mem_calloc(1u, sizeof(dao_state_idx_st), DAO_MEM_TAG_STATE);
  }
  return pstSt->pstIdx;
}

static dao__st_rb_node_st *dao__st_rb_alloc(dm_io dao_state_idx_st *pstIdx)
{
  dao__st_rb_blk_st *pstBlk = pstIdx->pstPoolHead;

  if ((NULL == pstBlk) || (pstBlk->uUsed >= DAO__ST_RB_BLK_SLOTS))
  {
    pstBlk = (dao__st_rb_blk_st *)dao_mem_calloc(1u, sizeof(*pstBlk), DAO_MEM_TAG_STATE);
    if (NULL == pstBlk)
    {
      pstIdx->bDegraded = DM_TRUE;
      return NULL;
    }
    pstBlk->pstNext = pstIdx->pstPoolHead;
    pstIdx->pstPoolHead = pstBlk;
  }
  return &pstBlk->astNodes[pstBlk->uUsed++];
}

static bool_t dao__st_rb_find(dm_in const dao_state_st *pstSt, dm_in const dm_rb_root_st *pstRoot,
                              dm_in dao__st_key_fn pfKey, dm_in const char *pcId,
                              dm_out uint32 *pu32OutIdx)
{
  dm_rb_node_st *pstCur = pstRoot->pstNode;

  while (NULL != pstCur)
  {
    const dao__st_rb_node_st *pstN = DM_RB_ENTRY(pstCur, dao__st_rb_node_st, stRb);
    const char *pcNodeKey = pfKey(pstSt, pstN->u32Idx);
    int iCmp = strcmp(pcId, (NULL != pcNodeKey) ? pcNodeKey : "");
    if (0 == iCmp)
    {
      *pu32OutIdx = pstN->u32Idx;
      return DM_TRUE;
    }
    pstCur = (iCmp < 0) ? pstCur->pstLeft : pstCur->pstRight;
  }
  return DM_FALSE;
}

static void dao__st_rb_insert(dm_io dao_state_st *pstSt, dm_io dm_rb_root_st *pstRoot,
                              dm_in dao__st_key_fn pfKey, dm_in uint32 u32Idx)
{
  dao_state_idx_st *pstIdx = pstSt->pstIdx;
  dm_rb_node_st **ppstLink = &pstRoot->pstNode;
  dm_rb_node_st *pstParent = NULL;
  const char *pcKey = pfKey(pstSt, u32Idx);
  dao__st_rb_node_st *pstNew = NULL;

  if ((NULL == pstIdx) || (NULL == pcKey) || ('\0' == pcKey[0]))
  {
    return;
  }
  while (NULL != *ppstLink)
  {
    const dao__st_rb_node_st *pstCur = DM_RB_ENTRY(*ppstLink, dao__st_rb_node_st, stRb);
    const char *pcCurKey = pfKey(pstSt, pstCur->u32Idx);
    int iCmp = strcmp(pcKey, (NULL != pcCurKey) ? pcCurKey : "");
    pstParent = *ppstLink;
    if (0 == iCmp)
    {
      return;
    }
    ppstLink = (iCmp < 0) ? &pstParent->pstLeft : &pstParent->pstRight;
  }
  pstNew = dao__st_rb_alloc(pstIdx);
  if (NULL == pstNew)
  {
    return;
  }
  pstNew->u32Idx = u32Idx;
  dm_rb_link_node(&pstNew->stRb, pstParent, ppstLink);
  dm_rb_insert_color(&pstNew->stRb, pstRoot);
  return;
}

void dao_st_idx_insert_task(dm_io dao_state_st *pstSt, dm_in uint32 u32Idx)
{
  dao_state_idx_st *pstIdx = dao__st_idx_ensure(pstSt);
  if (NULL != pstIdx)
  {
    dao__st_rb_insert(pstSt, &pstIdx->stTasks, dao__key_task, u32Idx);
  }
  return;
}

void dao_st_idx_insert_judg(dm_io dao_state_st *pstSt, dm_in uint32 u32Idx)
{
  dao_state_idx_st *pstIdx = dao__st_idx_ensure(pstSt);
  if (NULL != pstIdx)
  {
    dao__st_rb_insert(pstSt, &pstIdx->stJudgs, dao__key_judg, u32Idx);
  }
  return;
}

void dao_st_idx_insert_gap(dm_io dao_state_st *pstSt, dm_in uint32 u32Idx)
{
  dao_state_idx_st *pstIdx = dao__st_idx_ensure(pstSt);
  if (NULL != pstIdx)
  {
    dao__st_rb_insert(pstSt, &pstIdx->stGaps, dao__key_gap, u32Idx);
  }
  return;
}

void dao_st_idx_insert_draft(dm_io dao_state_st *pstSt, dm_in uint32 u32Idx)
{
  dao_state_idx_st *pstIdx = dao__st_idx_ensure(pstSt);
  if (NULL != pstIdx)
  {
    dao__st_rb_insert(pstSt, &pstIdx->stDrafts, dao__key_draft, u32Idx);
  }
  return;
}

void dao_st_idx_insert_settled(dm_io dao_state_st *pstSt, dm_in uint32 u32Idx)
{
  dao_state_idx_st *pstIdx = dao__st_idx_ensure(pstSt);
  if (NULL != pstIdx)
  {
    dao__st_rb_insert(pstSt, &pstIdx->stSettled, dao__key_settled, u32Idx);
  }
  return;
}

void dao_st_idx_free(dm_io dao_state_st *pstSt)
{
  dao__st_rb_blk_st *pstCur = NULL;

  if ((NULL == pstSt) || (NULL == pstSt->pstIdx))
  {
    return;
  }
  pstCur = pstSt->pstIdx->pstPoolHead;
  while (NULL != pstCur)
  {
    dao__st_rb_blk_st *pstNext = pstCur->pstNext;
    dao_mem_free(pstCur);
    pstCur = pstNext;
  }
  dao_mem_free(pstSt->pstIdx);
  pstSt->pstIdx = NULL;
  return;
}

/* ==========================================================================
 * 查找与向量扩容辅助
 * ========================================================================== */

dao_task_st *dao_st_find_task_mut(dm_io dao_state_st *pstSt, dm_in const char *pcId)
{
  size_t uIdx = 0u;
  uint32 u32Hit = 0u;

  if ((NULL == pstSt) || (NULL == pcId) || ('\0' == pcId[0]))
  {
    return NULL;
  }
  if ((NULL != pstSt->pstIdx) && (DM_FALSE == pstSt->pstIdx->bDegraded))
  {
    if (DM_TRUE == dao__st_rb_find(pstSt, &pstSt->pstIdx->stTasks, dao__key_task, pcId, &u32Hit))
    {
      return &pstSt->pstTasks[u32Hit];
    }
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstSt->uTasksLen; uIdx++)
  {
    if (0 == strcmp(pstSt->pstTasks[uIdx].pcId, pcId))
    {
      return &pstSt->pstTasks[uIdx];
    }
  }
  return NULL;
}

dao_task_st *dao_st_task_of_ev(dm_io dao_state_st *pstSt, dm_in const dao_event_st *pstEv)
{
  const char *pcId = pstEv->pcTask;
  if ((NULL == pcId) || ('\0' == pcId[0]))
  {
    pcId = dao_st_jstr(pstEv->pstData, "task");
  }
  return dao_st_find_task_mut(pstSt, pcId);
}

dao_judgment_st *dao_st_find_judg_mut(dm_io dao_state_st *pstSt, dm_in const char *pcId)
{
  size_t uIdx = 0u;
  uint32 u32Hit = 0u;

  if ((NULL == pstSt) || (NULL == pcId) || ('\0' == pcId[0]))
  {
    return NULL;
  }
  if ((NULL != pstSt->pstIdx) && (DM_FALSE == pstSt->pstIdx->bDegraded))
  {
    if (DM_TRUE == dao__st_rb_find(pstSt, &pstSt->pstIdx->stJudgs, dao__key_judg, pcId, &u32Hit))
    {
      return &pstSt->pstJudgs[u32Hit];
    }
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstSt->uJudgsLen; uIdx++)
  {
    if (0 == strcmp(pstSt->pstJudgs[uIdx].pcId, pcId))
    {
      return &pstSt->pstJudgs[uIdx];
    }
  }
  return NULL;
}

dao_draft_st *dao_st_find_draft_mut(dm_io dao_state_st *pstSt, dm_in const char *pcId)
{
  size_t uIdx = 0u;
  uint32 u32Hit = 0u;

  if ((NULL == pstSt) || (NULL == pcId) || ('\0' == pcId[0]))
  {
    return NULL;
  }
  if ((NULL != pstSt->pstIdx) && (DM_FALSE == pstSt->pstIdx->bDegraded))
  {
    if (DM_TRUE == dao__st_rb_find(pstSt, &pstSt->pstIdx->stDrafts, dao__key_draft, pcId, &u32Hit))
    {
      return &pstSt->pstDrafts[u32Hit];
    }
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstSt->uDraftsLen; uIdx++)
  {
    if (0 == strcmp(pstSt->pstDrafts[uIdx].pcId, pcId))
    {
      return &pstSt->pstDrafts[uIdx];
    }
  }
  return NULL;
}

dao_gap_st *dao_st_find_gap_mut(dm_io dao_state_st *pstSt, dm_in const char *pcId)
{
  size_t uIdx = 0u;
  uint32 u32Hit = 0u;

  if ((NULL == pstSt) || (NULL == pcId) || ('\0' == pcId[0]))
  {
    return NULL;
  }
  if ((NULL != pstSt->pstIdx) && (DM_FALSE == pstSt->pstIdx->bDegraded))
  {
    if (DM_TRUE == dao__st_rb_find(pstSt, &pstSt->pstIdx->stGaps, dao__key_gap, pcId, &u32Hit))
    {
      return &pstSt->pstGaps[u32Hit];
    }
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstSt->uGapsLen; uIdx++)
  {
    if (0 == strcmp(pstSt->pstGaps[uIdx].pcId, pcId))
    {
      return &pstSt->pstGaps[uIdx];
    }
  }
  return NULL;
}

dao_settled_st *dao_st_find_settled_mut(dm_io dao_state_st *pstSt, dm_in const char *pcId)
{
  size_t uIdx = 0u;
  uint32 u32Hit = 0u;

  if ((NULL == pstSt) || (NULL == pcId) || ('\0' == pcId[0]))
  {
    return NULL;
  }
  if ((NULL != pstSt->pstIdx) && (DM_FALSE == pstSt->pstIdx->bDegraded))
  {
    if (DM_TRUE ==
        dao__st_rb_find(pstSt, &pstSt->pstIdx->stSettled, dao__key_settled, pcId, &u32Hit))
    {
      return &pstSt->pstSettled[u32Hit];
    }
    return NULL;
  }
  for (uIdx = 0u; uIdx < pstSt->uSettledLen; uIdx++)
  {
    if (0 == strcmp(pstSt->pstSettled[uIdx].pcId, pcId))
    {
      return &pstSt->pstSettled[uIdx];
    }
  }
  return NULL;
}

bool_t dao_st_grow_array(dm_io void **ppvItems, dm_io size_t *puCap, dm_in size_t uElemSz)
{
  size_t uNewCap = 0u;
  void *pvNew = NULL;

  if (*puCap > (SIZE_MAX / 2u / uElemSz))
  {
    return DM_FALSE;
  }
  uNewCap = (0u != *puCap) ? (*puCap * 2u) : 8u;
  pvNew = dao_mem_realloc(*ppvItems, uNewCap * uElemSz, DAO_MEM_TAG_STATE);
  if (NULL == pvNew)
  {
    return DM_FALSE;
  }
  *ppvItems = pvNew;
  *puCap = uNewCap;
  return DM_TRUE;
}

dao_err_code_et dao_state_load_cached(dm_in const dao_record_store_st *pstStore,
                                      dm_io dao_state_cache_st *pstCache,
                                      dm_out const dao_state_st **ppstOutState,
                                      dm_out dao_error_st *pstErr)
{
  uint64 u64Sig = 0u;
  dao_event_list_st stEvs;
  dao_load_report_st stRep;
  dao_state_st stNew;
  dao_err_code_et eRc = DAO_ERR_OK;
  size_t uIdx = 0u;

  if ((NULL == pstStore) || (NULL == pstCache) || (NULL == ppstOutState))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid state cache arguments");
  }
  *ppstOutState = NULL;
  (void)dao_records_dir_sig(pstStore->pcDir, &u64Sig);
  if ((DM_TRUE == pstCache->bValid) && (pstCache->u64DirSig == u64Sig))
  {
    *ppstOutState = &pstCache->stState;
    return DAO_ERR_OK;
  }
  eRc = dao_records_load(pstStore, &stEvs, &stRep, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dao_state_fold(&stEvs, &stNew);
  dao_event_list_free(&stEvs);
  if (DAO_ERR_OK != eRc)
  {
    dao_load_report_free(&stRep);
    return dao_err_set(pstErr, eRc, "failed to fold state");
  }
  for (uIdx = 0u; uIdx < stRep.stBadLines.uLen; uIdx++)
  {
    (void)dao_sv_push(&stNew.stBadLines, stRep.stBadLines.ppcItems[uIdx]);
  }
  dao_load_report_free(&stRep);
  dao_state_free(&pstCache->stState);
  pstCache->stState = stNew;
  pstCache->u64DirSig = u64Sig;
  pstCache->bValid = DM_TRUE;
  *ppstOutState = &pstCache->stState;
  return DAO_ERR_OK;
}

const dao_task_st *dao_state_find_task(dm_in const dao_state_st *pstState, dm_in const char *pcId)
{
  return dao_st_find_task_mut((dao_state_st *)pstState, pcId);
}

bool_t dao_state_task_is_open(dm_in const dao_task_st *pstTask)
{
  if (NULL == pstTask)
  {
    return DM_FALSE;
  }
  return ((DM_FALSE == pstTask->bHasFinish) && (NULL == pstTask->pcAbandoned)) ? DM_TRUE : DM_FALSE;
}

int64 dao_state_task_suspended_ms(dm_in const dao_task_st *pstTask, dm_in int64 i64Until)
{
  int64 i64Sum = 0;
  size_t uIdx = 0u;

  if (NULL == pstTask)
  {
    return 0;
  }
  for (uIdx = 0u; uIdx < pstTask->uHoldsLen; uIdx++)
  {
    int64 i64End =
        (DM_TRUE == pstTask->pstHolds[uIdx].bClosed) ? pstTask->pstHolds[uIdx].i64To : i64Until;
    if (i64End > i64Until)
    {
      i64End = i64Until;
    }
    if (i64End > pstTask->pstHolds[uIdx].i64From)
    {
      i64Sum += (i64End - pstTask->pstHolds[uIdx].i64From);
    }
  }
  return i64Sum;
}

dao_err_code_et dao_state_task_chosen_cards(dm_in const dao_task_st *pstTask,
                                            dm_out dao_sv_st *pstOut)
{
  size_t uIdx = 0u;

  dao_sv_init(pstOut);
  if (NULL == pstTask)
  {
    return DAO_ERR_OK;
  }
  for (uIdx = 0u; uIdx < pstTask->uStepsLen; uIdx++)
  {
    if ((DAO_STEP_SELECTED == pstTask->pstSteps[uIdx].eHow) &&
        (NULL != pstTask->pstSteps[uIdx].pcCard))
    {
      (void)dao_sv_push(pstOut, pstTask->pstSteps[uIdx].pcCard);
    }
  }
  for (uIdx = 0u; uIdx < pstTask->uSideLen; uIdx++)
  {
    if ((DAO_STEP_SELECTED == pstTask->pstSide[uIdx].eHow) &&
        (NULL != pstTask->pstSide[uIdx].pcCard))
    {
      (void)dao_sv_push(pstOut, pstTask->pstSide[uIdx].pcCard);
    }
  }
  return DAO_ERR_OK;
}

const dao_judgment_st *dao_state_find_judgment(dm_in const dao_state_st *pstState,
                                               dm_in const char *pcId)
{
  return dao_st_find_judg_mut((dao_state_st *)pstState, pcId);
}

const dao_json_st *dao_judgment_answer(dm_in const dao_judgment_st *pstJudg)
{
  if (NULL == pstJudg)
  {
    return NULL;
  }
  if (pstJudg->uResLen > 0u)
  {
    return pstJudg->pstResList[pstJudg->uResLen - 1u].pstAnswer;
  }
  return pstJudg->pstDefault;
}

const dao_draft_st *dao_state_find_draft(dm_in const dao_state_st *pstState, dm_in const char *pcId)
{
  return dao_st_find_draft_mut((dao_state_st *)pstState, pcId);
}

const dao_gap_st *dao_state_find_gap(dm_in const dao_state_st *pstState, dm_in const char *pcId)
{
  return dao_st_find_gap_mut((dao_state_st *)pstState, pcId);
}

const dao_settled_st *dao_state_find_settled(dm_in const dao_state_st *pstState,
                                             dm_in const char *pcId)
{
  return dao_st_find_settled_mut((dao_state_st *)pstState, pcId);
}

size_t dao_state_open_task_count(dm_in const dao_state_st *pstState)
{
  size_t uCnt = 0u;
  size_t uIdx = 0u;

  if (NULL == pstState)
  {
    return 0u;
  }
  for (uIdx = 0u; uIdx < pstState->uTasksLen; uIdx++)
  {
    if (DM_TRUE == dao_state_task_is_open(&pstState->pstTasks[uIdx]))
    {
      uCnt++;
    }
  }
  return uCnt;
}

static void dao__draft_clear(dm_io dao_draft_st *pstDr)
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
  return;
}

void dao_st_settled_clear(dm_io dao_settled_st *pstS)
{
  size_t uK = 0u;

  dao_mem_free(pstS->pcId);
  dao_actor_free(&pstS->stActor);
  dao_mem_free(pstS->pcContent);
  dao_mem_free(pstS->pcQuote);
  dao_mem_free(pstS->pcScope);
  dao_mem_free(pstS->pcScopeValue);
  dao_mem_free(pstS->pcDate);
  dao_mem_free(pstS->pcRevoked);
  dao_sv_free(&pstS->stHistory);
  for (uK = 0u; uK < pstS->uAppliedLen; uK++)
  {
    dao_mem_free(pstS->pstApplied[uK].pcWhat);
    dao_mem_free(pstS->pstApplied[uK].pcEpisode);
    dao_mem_free(pstS->pstApplied[uK].pcTime);
    dao_mem_free(pstS->pstApplied[uK].pcBy);
    dao_mem_free(pstS->pstApplied[uK].pcTask);
  }
  dao_mem_free(pstS->pstApplied);
  memset(pstS, 0, sizeof(*pstS));
  return;
}

static void dao__state_free_tail(dm_io dao_state_st *pstState)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstState->uDraftsLen; uIdx++)
  {
    dao__draft_clear(&pstState->pstDrafts[uIdx]);
  }
  dao_mem_free(pstState->pstDrafts);
  for (uIdx = 0u; uIdx < pstState->uWritesLen; uIdx++)
  {
    dao_written_st *pstW = &pstState->pstWrites[uIdx];
    dao_actor_free(&pstW->stActor);
    dao_mem_free(pstW->pcDraft);
    dao_mem_free(pstW->pcCard);
    dao_mem_free(pstW->pcPath);
    dao_mem_free(pstW->pcChange);
    dao_mem_free(pstW->pcCommit);
    dao_mem_free(pstW->pcWrittenBy);
    dao_mem_free(pstW->pcApprovedBy);
    dao_sv_free(&pstW->stNotify);
    dao_sv_free(&pstW->stDownstream);
    dao_sv_free(&pstW->stRetired);
  }
  dao_mem_free(pstState->pstWrites);
  for (uIdx = 0u; uIdx < pstState->uSettledLen; uIdx++)
  {
    dao_st_settled_clear(&pstState->pstSettled[uIdx]);
  }
  dao_mem_free(pstState->pstSettled);
  dao_kv_free(&pstState->stClosedTrigs);
  dao_kv_free(&pstState->stClosedTrigTs);
  for (uIdx = 0u; uIdx < pstState->uRefusalsLen; uIdx++)
  {
    dao_actor_free(&pstState->pstRefusals[uIdx].stActor);
    dao_mem_free(pstState->pstRefusals[uIdx].pcTool);
    dao_mem_free(pstState->pstRefusals[uIdx].pcCode);
    dao_mem_free(pstState->pstRefusals[uIdx].pcMessage);
  }
  dao_mem_free(pstState->pstRefusals);
  for (uIdx = 0u; uIdx < pstState->uTracesLen; uIdx++)
  {
    dao_trace_snapshot_st *pstTr = &pstState->pstTraces[uIdx];
    dao_mem_free(pstTr->pcTask);
    dao_mem_free(pstTr->pcModel);
    dao_mem_free(pstTr->pcRole);
    dao_mem_free(pstTr->pcClaimVsActual);
    dao_sv_free(&pstTr->stDiscrepancies);
    dao_sv_free(&pstTr->stGitDiffFiles);
    dao_mem_free(pstTr->pcGitTop);
    dao_mem_free(pstTr->pcGitHead);
    dao_mem_free(pstTr->pcGitDirtyProbeError);
    dao_mem_free(pstTr->pcGitDirtyProbePath);
    dao_kv_free(&pstTr->stGitDirtyHashes);
  }
  dao_mem_free(pstState->pstTraces);
  dao_sv_free(&pstState->stBadLines);
  return;
}

void dao_state_free(dm_io dao_state_st *pstState)
{
  size_t uIdx = 0u;

  if (NULL == pstState)
  {
    return;
  }
  for (uIdx = 0u; uIdx < pstState->uTasksLen; uIdx++)
  {
    dao_st_task_free(&pstState->pstTasks[uIdx]);
  }
  dao_mem_free(pstState->pstTasks);

  for (uIdx = 0u; uIdx < pstState->uReviewsLen; uIdx++)
  {
    dao_review_st *pstR = &pstState->pstReviews[uIdx];
    dao_mem_free(pstR->pcId);
    dao_actor_free(&pstR->stActor);
    dao_mem_free(pstR->pcSrc);
    dao_mem_free(pstR->pcTask);
    dao_mem_free(pstR->pcOutput);
    dao_mem_free(pstR->pcEpisode);
    dao__problem_free(&pstR->stProblem);
    if (NULL != pstR->pstExtraProblems)
    {
      size_t uE = 0u;
      for (uE = 0u; uE < pstR->uExtraProblemsLen; uE++)
      {
        dao__problem_free(&pstR->pstExtraProblems[uE]);
      }
      dao_mem_free(pstR->pstExtraProblems);
    }
    dao_mem_free(pstR->pcNote);
    dao_mem_free(pstR->pcToleranceRef);
    dao_mem_free(pstR->pcToleratedOrigReview);
  }
  dao_mem_free(pstState->pstReviews);

  for (uIdx = 0u; uIdx < pstState->uJudgsLen; uIdx++)
  {
    dao_judgment_st *pstJ = &pstState->pstJudgs[uIdx];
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
  }
  dao_mem_free(pstState->pstJudgs);

  for (uIdx = 0u; uIdx < pstState->uGapsLen; uIdx++)
  {
    dao_gap_st *pstG = &pstState->pstGaps[uIdx];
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
  }
  dao_mem_free(pstState->pstGaps);

  dao__state_free_tail(pstState);
  dao_st_idx_free(pstState);
  memset(pstState, 0, sizeof(*pstState));
  return;
}

void dao_state_cache_free(dm_io dao_state_cache_st *pstCache)
{
  if (NULL == pstCache)
  {
    return;
  }
  dao_state_free(&pstCache->stState);
  memset(pstCache, 0, sizeof(*pstCache));
  return;
}
