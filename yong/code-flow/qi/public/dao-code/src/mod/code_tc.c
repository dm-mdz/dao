/**
 ******************************************************************************
 * @file    code_tc.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 3：分期测试用例评审（DRAFT->IN_REVIEW->APPROVED|REJECTED）、
 *          回归轮次门禁、实证 SHA-256（锁外 400）与 FAIL 同锁挂单联动。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <stdio.h>  /* snprintf */
#include <string.h> /* strcmp / memset */

typedef enum
{
  DC_TC_DRAFT = 0,
  DC_TC_IN_REVIEW = 1,
  DC_TC_APPROVED = 2,
  DC_TC_REJECTED = 3,
  DC_TC_DEPRECATED = 4
} dc__tc_status_et;

typedef struct
{
  char *pcDecision;
  char *pcStatus;
  char *pcNote;
  char *pcActor;
  int64 i64Ts;
} dc__tc_rev_st;

typedef struct
{
  char *pcKey;
  char *pcTitle;
  char *pcSuite;
  char *pcTargetDevice;
  char *pcPriority;
  char *pcAuthorName;
  char *pcReviewerName;
  char *pcLinkedDocId;
  char *pcPreconditions;
  char *pcSteps;
  char *pcExpected;
  char *pcTestKind;
  char *pcReqId;
  dc__tc_status_et eStatus;
  char *pcReviewNote;
  dc__tc_rev_st *pstReviews;
  size_t uRevLen;
  size_t uRevCap;
} dc__tc_case_st;

typedef struct
{
  char *pcRunId;
  char *pcTitle;
  char *pcEnvLabel;
  dc_sv_st stTcKeys;
} dc__tc_run_st;

typedef struct
{
  char *pcRunId;
  char *pcTcKey;
  char *pcStatus;
  char *pcEvidenceSummary;
  dc_json_st *pstEvidenceFiles;
  char *pcActualDevice;
  char *pcLinkedIssueKey;
  char *pcActor;
  int64 i64Ts;
} dc__tc_result_st;

typedef struct
{
  dc__tc_case_st *pstCases;
  size_t uCaseLen;
  size_t uCaseCap;
  dc_idx_st stCaseIdx;
  dc__tc_run_st *pstRuns;
  size_t uRunLen;
  size_t uRunCap;
  dc_idx_st stRunIdx;
  dc__tc_result_st *pstResults;
  size_t uResLen;
  size_t uResCap;
  dc_idx_st stResIdx;
  uint64 u64LastSeq;
} dc__tc_state_st;

static const char *dc__tc_status_str(dm_in dc__tc_status_et eSt)
{
  if (DC_TC_IN_REVIEW == eSt)
  {
    return "IN_REVIEW";
  }
  if (DC_TC_APPROVED == eSt)
  {
    return "APPROVED";
  }
  if (DC_TC_REJECTED == eSt)
  {
    return "REJECTED";
  }
  if (DC_TC_DEPRECATED == eSt)
  {
    return "DEPRECATED";
  }
  return "DRAFT";
}

static bool_t dc__tc_status_parse(dm_in const char *pcStr, dm_out dc__tc_status_et *peOut)
{
  if (NULL == pcStr)
  {
    return DM_FALSE;
  }
  if (0 == strcmp(pcStr, "DRAFT"))
  {
    *peOut = DC_TC_DRAFT;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "IN_REVIEW"))
  {
    *peOut = DC_TC_IN_REVIEW;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "APPROVED"))
  {
    *peOut = DC_TC_APPROVED;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "REJECTED"))
  {
    *peOut = DC_TC_REJECTED;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "DEPRECATED"))
  {
    *peOut = DC_TC_DEPRECATED;
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dc__tc_priority_valid(dm_in const char *pcPrio)
{
  if (NULL == pcPrio)
  {
    return DM_FALSE;
  }
  return ((0 == strcmp(pcPrio, "P0")) || (0 == strcmp(pcPrio, "P1")) ||
          (0 == strcmp(pcPrio, "P2")) || (0 == strcmp(pcPrio, "P3")))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dc__tc_test_kind_valid(dm_in const char *pcKind)
{
  if (NULL == pcKind)
  {
    return DM_FALSE;
  }
  return ((0 == strcmp(pcKind, "positive")) || (0 == strcmp(pcKind, "negative")) ||
          (0 == strcmp(pcKind, "boundary")) || (0 == strcmp(pcKind, "fault")) ||
          (0 == strcmp(pcKind, "scenario")))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dc__tc_res_status_valid(dm_in const char *pcSt)
{
  if (NULL == pcSt)
  {
    return DM_FALSE;
  }
  return ((0 == strcmp(pcSt, "PENDING")) || (0 == strcmp(pcSt, "PASS")) ||
          (0 == strcmp(pcSt, "FAIL")) || (0 == strcmp(pcSt, "BLOCKED")) ||
          (0 == strcmp(pcSt, "SKIP")))
             ? DM_TRUE
             : DM_FALSE;
}

static void dc__tc_state_init(dm_out dc__tc_state_st *pstS)
{
  memset(pstS, 0, sizeof(*pstS));
  dc_idx_init(&pstS->stCaseIdx);
  dc_idx_init(&pstS->stRunIdx);
  dc_idx_init(&pstS->stResIdx);
  return;
}

static void dc__tc_state_free(dm_io dc__tc_state_st *pstS)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstS->uCaseLen; uIdx++)
  {
    dc__tc_case_st *pstC = &pstS->pstCases[uIdx];
    size_t uR = 0u;
    dc_mem_free(pstC->pcKey);
    dc_mem_free(pstC->pcTitle);
    dc_mem_free(pstC->pcSuite);
    dc_mem_free(pstC->pcTargetDevice);
    dc_mem_free(pstC->pcPriority);
    dc_mem_free(pstC->pcAuthorName);
    dc_mem_free(pstC->pcReviewerName);
    dc_mem_free(pstC->pcLinkedDocId);
    dc_mem_free(pstC->pcPreconditions);
    dc_mem_free(pstC->pcSteps);
    dc_mem_free(pstC->pcExpected);
    dc_mem_free(pstC->pcTestKind);
    dc_mem_free(pstC->pcReqId);
    dc_mem_free(pstC->pcReviewNote);
    for (uR = 0u; uR < pstC->uRevLen; uR++)
    {
      dc_mem_free(pstC->pstReviews[uR].pcDecision);
      dc_mem_free(pstC->pstReviews[uR].pcStatus);
      dc_mem_free(pstC->pstReviews[uR].pcNote);
      dc_mem_free(pstC->pstReviews[uR].pcActor);
    }
    dc_mem_free(pstC->pstReviews);
  }
  dc_mem_free(pstS->pstCases);
  dc_idx_free(&pstS->stCaseIdx);
  for (uIdx = 0u; uIdx < pstS->uRunLen; uIdx++)
  {
    dc_mem_free(pstS->pstRuns[uIdx].pcRunId);
    dc_mem_free(pstS->pstRuns[uIdx].pcTitle);
    dc_mem_free(pstS->pstRuns[uIdx].pcEnvLabel);
    dc_sv_free(&pstS->pstRuns[uIdx].stTcKeys);
  }
  dc_mem_free(pstS->pstRuns);
  dc_idx_free(&pstS->stRunIdx);
  for (uIdx = 0u; uIdx < pstS->uResLen; uIdx++)
  {
    dc__tc_result_st *pstR = &pstS->pstResults[uIdx];
    dc_mem_free(pstR->pcRunId);
    dc_mem_free(pstR->pcTcKey);
    dc_mem_free(pstR->pcStatus);
    dc_mem_free(pstR->pcEvidenceSummary);
    dc_json_free(pstR->pstEvidenceFiles);
    dc_mem_free(pstR->pcActualDevice);
    dc_mem_free(pstR->pcLinkedIssueKey);
    dc_mem_free(pstR->pcActor);
  }
  dc_mem_free(pstS->pstResults);
  dc_idx_free(&pstS->stResIdx);
  memset(pstS, 0, sizeof(*pstS));
  return;
}

static void dc__tc_push_review(dm_io dc__tc_case_st *pstC, dm_in const char *pcDec,
                               dm_in const char *pcSt, dm_in const char *pcNote,
                               dm_in const dc_event_st *pstEv)
{
  if (pstC->uRevLen >= pstC->uRevCap)
  {
    size_t uCap = (0u == pstC->uRevCap) ? 4u : (pstC->uRevCap * 2u);
    dc__tc_rev_st *pstNew = (dc__tc_rev_st *)dc_mem_realloc(
        pstC->pstReviews, uCap * sizeof(dc__tc_rev_st), DC_MEM_TAG_TC);
    if (NULL == pstNew)
    {
      return;
    }
    pstC->pstReviews = pstNew;
    pstC->uRevCap = uCap;
  }
  {
    dc__tc_rev_st *pstRv = &pstC->pstReviews[pstC->uRevLen++];
    pstRv->pcDecision = dc_strdup(pcDec, DC_MEM_TAG_TC);
    pstRv->pcStatus = dc_strdup(pcSt, DC_MEM_TAG_TC);
    pstRv->pcNote = dc_strdup(pcNote, DC_MEM_TAG_TC);
    pstRv->pcActor = dc_strdup(pstEv->pcActor, DC_MEM_TAG_TC);
    pstRv->i64Ts = pstEv->i64Ts;
  }
  return;
}

static void dc__tc_fold_case(dm_io dc__tc_state_st *pstS, dm_in const dc_event_st *pstEv)
{
  const dc_json_st *pstD = pstEv->pstData;
  const char *pcKey = dc_jget_str(pstD, "tc_key");
  uint32 u32Idx = 0u;

  if (NULL == pcKey)
  {
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "tc_created"))
  {
    if (DM_TRUE == dc_idx_find(&pstS->stCaseIdx, pcKey, &u32Idx))
    {
      return;
    }
    if (pstS->uCaseLen >= pstS->uCaseCap)
    {
      size_t uCap = (0u == pstS->uCaseCap) ? 8u : (pstS->uCaseCap * 2u);
      dc__tc_case_st *pstNew = (dc__tc_case_st *)dc_mem_realloc(
          pstS->pstCases, uCap * sizeof(dc__tc_case_st), DC_MEM_TAG_TC);
      if (NULL == pstNew)
      {
        return;
      }
      pstS->pstCases = pstNew;
      pstS->uCaseCap = uCap;
    }
    u32Idx = (uint32)pstS->uCaseLen++;
    {
      dc__tc_case_st *pstC = &pstS->pstCases[u32Idx];
      const char *pcSuite = dc_jget_str(pstD, "suite");
      const char *pcDev = dc_jget_str(pstD, "target_device");
      const char *pcPrio = dc_jget_str(pstD, "priority");
      const char *pcAuthor = dc_jget_str(pstD, "author_name");
      const char *pcRev = dc_jget_str(pstD, "reviewer_name");
      const char *pcKind = dc_jget_str(pstD, "test_kind");
      const char *pcReqId = dc_jget_str(pstD, "req_id");
      memset(pstC, 0, sizeof(*pstC));
      pstC->pcKey = dc_strdup(pcKey, DC_MEM_TAG_TC);
      pstC->pcTitle = dc_strdup(dc_jget_str(pstD, "title"), DC_MEM_TAG_TC);
      pstC->pcSuite = dc_strdup(((NULL != pcSuite) && ('\0' != pcSuite[0])) ? pcSuite : "general",
                                DC_MEM_TAG_TC);
      pstC->pcTargetDevice = dc_strdup(
          ((NULL != pcDev) && ('\0' != pcDev[0])) ? pcDev : "cross-device", DC_MEM_TAG_TC);
      pstC->pcPriority =
          dc_strdup((DM_TRUE == dc__tc_priority_valid(pcPrio)) ? pcPrio : "P1", DC_MEM_TAG_TC);
      pstC->pcAuthorName = dc_strdup(
          ((NULL != pcAuthor) && ('\0' != pcAuthor[0])) ? pcAuthor : pstEv->pcActor, DC_MEM_TAG_TC);
      pstC->pcReviewerName = dc_strdup((NULL != pcRev) ? pcRev : "", DC_MEM_TAG_TC);
      pstC->pcLinkedDocId = dc_strdup(dc_jget_str(pstD, "linked_doc_id"), DC_MEM_TAG_TC);
      pstC->pcPreconditions = dc_strdup(dc_jget_str(pstD, "preconditions"), DC_MEM_TAG_TC);
      pstC->pcSteps = dc_strdup(dc_jget_str(pstD, "steps"), DC_MEM_TAG_TC);
      pstC->pcExpected = dc_strdup(dc_jget_str(pstD, "expected"), DC_MEM_TAG_TC);
      pstC->pcTestKind = dc_strdup(
          (DM_TRUE == dc__tc_test_kind_valid(pcKind)) ? pcKind : "positive", DC_MEM_TAG_TC);
      pstC->pcReqId = dc_strdup((NULL != pcReqId) ? pcReqId : "", DC_MEM_TAG_TC);
      pstC->eStatus = DC_TC_DRAFT;
      pstC->pcReviewNote = dc_strdup("", DC_MEM_TAG_TC);
      (void)dc_idx_upsert(&pstS->stCaseIdx, pcKey, u32Idx);
    }
  }
  else if (0 == strcmp(pstEv->pcKind, "tc_reviewed"))
  {
    const char *pcDec = dc_jget_str(pstD, "decision");
    const char *pcSt = dc_jget_str(pstD, "status");
    const char *pcNote = dc_jget_str(pstD, "review_note");
    const char *pcRevName = dc_jget_str(pstD, "reviewer_name");
    dc__tc_status_et eSt = DC_TC_DRAFT;
    if (DM_FALSE == dc_idx_find(&pstS->stCaseIdx, pcKey, &u32Idx))
    {
      return;
    }
    if ((NULL != pcDec) && (0 == strcmp(pcDec, "COMMENT")))
    {
      dc__tc_push_review(&pstS->pstCases[u32Idx], "COMMENT",
                         dc__tc_status_str(pstS->pstCases[u32Idx].eStatus),
                         (NULL != pcNote) ? pcNote : "", pstEv);
      return;
    }
    if (DM_TRUE == dc__tc_status_parse(pcSt, &eSt))
    {
      dc__tc_case_st *pstC = &pstS->pstCases[u32Idx];
      pstC->eStatus = eSt;
      dc_mem_free(pstC->pcReviewNote);
      pstC->pcReviewNote = dc_strdup((NULL != pcNote) ? pcNote : "", DC_MEM_TAG_TC);
      dc_mem_free(pstC->pcReviewerName);
      pstC->pcReviewerName =
          dc_strdup(((NULL != pcRevName) && ('\0' != pcRevName[0])) ? pcRevName : pstEv->pcActor,
                    DC_MEM_TAG_TC);
      dc__tc_push_review(pstC, ((NULL != pcDec) && ('\0' != pcDec[0])) ? pcDec : pcSt,
                         dc__tc_status_str(eSt), (NULL != pcNote) ? pcNote : "", pstEv);
    }
  }
  return;
}

static void dc__tc_upsert_pending_res(dm_io dc__tc_state_st *pstS, dm_in const char *pcRunId,
                                      dm_in const char *pcTcKey, dm_in int64 i64Ts)
{
  dc_sb_st stResKey;
  uint32 u32Idx = 0u;
  dc__tc_result_st *pstRes = NULL;

  dc_sb_init(&stResKey);
  (void)dc_sb_appendf(&stResKey, "%s/%s", pcRunId, pcTcKey);
  if (DM_FALSE == dc_idx_find(&pstS->stResIdx, stResKey.pcData, &u32Idx))
  {
    if (pstS->uResLen >= pstS->uResCap)
    {
      size_t uCap = (0u == pstS->uResCap) ? 8u : (pstS->uResCap * 2u);
      dc__tc_result_st *pstNew = (dc__tc_result_st *)dc_mem_realloc(
          pstS->pstResults, uCap * sizeof(dc__tc_result_st), DC_MEM_TAG_TC);
      if (NULL == pstNew)
      {
        dc_sb_free(&stResKey);
        return;
      }
      pstS->pstResults = pstNew;
      pstS->uResCap = uCap;
    }
    u32Idx = (uint32)pstS->uResLen++;
    pstRes = &pstS->pstResults[u32Idx];
    memset(pstRes, 0, sizeof(*pstRes));
    pstRes->pcRunId = dc_strdup(pcRunId, DC_MEM_TAG_TC);
    pstRes->pcTcKey = dc_strdup(pcTcKey, DC_MEM_TAG_TC);
    pstRes->pcStatus = dc_strdup("PENDING", DC_MEM_TAG_TC);
    pstRes->pcEvidenceSummary = dc_strdup("", DC_MEM_TAG_TC);
    pstRes->pstEvidenceFiles = dc_json_new_arr();
    pstRes->pcActualDevice = dc_strdup("", DC_MEM_TAG_TC);
    pstRes->pcLinkedIssueKey = dc_strdup("", DC_MEM_TAG_TC);
    pstRes->pcActor = dc_strdup("", DC_MEM_TAG_TC);
    pstRes->i64Ts = i64Ts;
    (void)dc_idx_upsert(&pstS->stResIdx, stResKey.pcData, u32Idx);
  }
  dc_sb_free(&stResKey);
  return;
}

static void dc__tc_fold_run(dm_io dc__tc_state_st *pstS, dm_in const dc_event_st *pstEv,
                            dm_in const char *pcRunId)
{
  const dc_json_st *pstD = pstEv->pstData;
  const dc_json_st *pstKeys = dc_json_obj_get(pstD, "tc_keys");
  dc__tc_run_st *pstR = NULL;
  uint32 u32Idx = 0u;
  size_t uK = 0u;

  if (DM_TRUE == dc_idx_find(&pstS->stRunIdx, pcRunId, &u32Idx))
  {
    return;
  }
  if (pstS->uRunLen >= pstS->uRunCap)
  {
    size_t uCap = (0u == pstS->uRunCap) ? 8u : (pstS->uRunCap * 2u);
    dc__tc_run_st *pstNew =
        (dc__tc_run_st *)dc_mem_realloc(pstS->pstRuns, uCap * sizeof(dc__tc_run_st), DC_MEM_TAG_TC);
    if (NULL == pstNew)
    {
      return;
    }
    pstS->pstRuns = pstNew;
    pstS->uRunCap = uCap;
  }
  u32Idx = (uint32)pstS->uRunLen++;
  pstR = &pstS->pstRuns[u32Idx];
  memset(pstR, 0, sizeof(*pstR));
  pstR->pcRunId = dc_strdup(pcRunId, DC_MEM_TAG_TC);
  pstR->pcTitle = dc_strdup(dc_jget_str(pstD, "title"), DC_MEM_TAG_TC);
  pstR->pcEnvLabel = dc_strdup(dc_jget_str(pstD, "env_label"), DC_MEM_TAG_TC);
  dc_sv_init(&pstR->stTcKeys);
  if ((NULL != pstKeys) && (DC_JSON_ARR == pstKeys->eType))
  {
    for (uK = 0u; uK < pstKeys->u.stArr.uLen; uK++)
    {
      const dc_json_st *pstItem = pstKeys->u.stArr.ppstItems[uK];
      if ((NULL != pstItem) && (DC_JSON_STR == pstItem->eType))
      {
        (void)dc_sv_push(&pstR->stTcKeys, pstItem->u.stStr.pcData);
        dc__tc_upsert_pending_res(pstS, pcRunId, pstItem->u.stStr.pcData, pstEv->i64Ts);
      }
    }
  }
  (void)dc_idx_upsert(&pstS->stRunIdx, pcRunId, u32Idx);
  return;
}

static void dc__tc_fold_run_or_res(dm_io dc__tc_state_st *pstS, dm_in const dc_event_st *pstEv)
{
  const dc_json_st *pstD = pstEv->pstData;
  const char *pcRunId = dc_jget_str(pstD, "run_id");
  const char *pcTcKey = NULL;
  dc_sb_st stResKey;
  dc__tc_result_st *pstRes = NULL;
  uint32 u32Idx = 0u;

  if (NULL == pcRunId)
  {
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "run_created"))
  {
    dc__tc_fold_run(pstS, pstEv, pcRunId);
    return;
  }
  if (0 != strcmp(pstEv->pcKind, "result_recorded"))
  {
    return;
  }
  pcTcKey = dc_jget_str(pstD, "tc_key");
  if (NULL == pcTcKey)
  {
    return;
  }
  dc_sb_init(&stResKey);
  (void)dc_sb_appendf(&stResKey, "%s/%s", pcRunId, pcTcKey);
  if (DM_TRUE == dc_idx_find(&pstS->stResIdx, stResKey.pcData, &u32Idx))
  {
    pstRes = &pstS->pstResults[u32Idx];
    dc_mem_free(pstRes->pcStatus);
    dc_mem_free(pstRes->pcEvidenceSummary);
    dc_json_free(pstRes->pstEvidenceFiles);
    dc_mem_free(pstRes->pcActualDevice);
    dc_mem_free(pstRes->pcLinkedIssueKey);
    dc_mem_free(pstRes->pcActor);
  }
  else
  {
    if (pstS->uResLen >= pstS->uResCap)
    {
      size_t uCap = (0u == pstS->uResCap) ? 8u : (pstS->uResCap * 2u);
      dc__tc_result_st *pstNew = (dc__tc_result_st *)dc_mem_realloc(
          pstS->pstResults, uCap * sizeof(dc__tc_result_st), DC_MEM_TAG_TC);
      if (NULL == pstNew)
      {
        dc_sb_free(&stResKey);
        return;
      }
      pstS->pstResults = pstNew;
      pstS->uResCap = uCap;
    }
    u32Idx = (uint32)pstS->uResLen++;
    pstRes = &pstS->pstResults[u32Idx];
    memset(pstRes, 0, sizeof(*pstRes));
    pstRes->pcRunId = dc_strdup(pcRunId, DC_MEM_TAG_TC);
    pstRes->pcTcKey = dc_strdup(pcTcKey, DC_MEM_TAG_TC);
    (void)dc_idx_upsert(&pstS->stResIdx, stResKey.pcData, u32Idx);
  }
  pstRes->pcStatus = dc_strdup(dc_jget_str(pstD, "status"), DC_MEM_TAG_TC);
  pstRes->pcEvidenceSummary = dc_strdup(dc_jget_str(pstD, "evidence_summary"), DC_MEM_TAG_TC);
  {
    const dc_json_st *pstEvF = dc_json_obj_get(pstD, "evidence_files");
    pstRes->pstEvidenceFiles = (NULL != pstEvF) ? dc_json_clone(pstEvF) : dc_json_new_arr();
  }
  pstRes->pcActualDevice = dc_strdup(dc_jget_str(pstD, "actual_device"), DC_MEM_TAG_TC);
  pstRes->pcLinkedIssueKey = dc_strdup(dc_jget_str(pstD, "linked_issue_key"), DC_MEM_TAG_TC);
  pstRes->pcActor = dc_strdup(pstEv->pcActor, DC_MEM_TAG_TC);
  pstRes->i64Ts = pstEv->i64Ts;
  dc_sb_free(&stResKey);
  return;
}

static dc_err_code_et dc__tc_load(dm_in const char *pcStageDir, dm_out dc__tc_state_st *pstOut,
                                  dm_out dc_error_st *pstErr)
{
  dc_sb_st stPath;
  dc_ledger_st stLedger;
  dc_err_code_et eRc = DC_ERR_OK;
  size_t uIdx = 0u;

  dc__tc_state_init(pstOut);
  dc_sb_init(&stPath);
  (void)dc_path_stage_file(pcStageDir, "tc.jsonl", &stPath);
  eRc = dc_store_load(stPath.pcData, &stLedger, pstErr);
  dc_sb_free(&stPath);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut->u64LastSeq = stLedger.u64LastSeq;
  for (uIdx = 0u; uIdx < stLedger.uLen; uIdx++)
  {
    const dc_event_st *pstEv = &stLedger.pstEvents[uIdx];
    if ((0 == strcmp(pstEv->pcKind, "tc_created")) || (0 == strcmp(pstEv->pcKind, "tc_reviewed")))
    {
      dc__tc_fold_case(pstOut, pstEv);
    }
    else
    {
      dc__tc_fold_run_or_res(pstOut, pstEv);
    }
  }
  dc_ledger_free(&stLedger);
  return DC_ERR_OK;
}

bool_t dc_tc_exists_in_stage_locked(dm_in const char *pcStageDir, dm_in const char *pcTcKey,
                                    dm_out dc_error_st *pstErr)
{
  dc__tc_state_st stS;
  uint32 u32Dummy = 0u;
  bool_t bFound = DM_FALSE;

  if ((NULL == pcStageDir) || (NULL == pcTcKey) || ('\0' == pcTcKey[0]))
  {
    return DM_FALSE;
  }
  if (DC_ERR_OK != dc__tc_load(pcStageDir, &stS, pstErr))
  {
    return DM_FALSE;
  }
  bFound = dc_idx_find(&stS.stCaseIdx, pcTcKey, &u32Dummy);
  dc__tc_state_free(&stS);
  return bFound;
}

dc_err_code_et dc_tc_stage_stats(dm_in const char *pcStageDir, dm_out uint32 *pu32CasesTotal,
                                 dm_out uint32 *pu32CasesApproved)
{
  dc__tc_state_st stS;
  dc_error_st stIgn;
  size_t uIdx = 0u;
  uint32 u32App = 0u;

  *pu32CasesTotal = 0u;
  *pu32CasesApproved = 0u;
  dc_err_clear(&stIgn);
  if (DC_ERR_OK != dc__tc_load(pcStageDir, &stS, &stIgn))
  {
    return DC_ERR_OK;
  }
  *pu32CasesTotal = (uint32)stS.uCaseLen;
  for (uIdx = 0u; uIdx < stS.uCaseLen; uIdx++)
  {
    if (DC_TC_APPROVED == stS.pstCases[uIdx].eStatus)
    {
      u32App++;
    }
  }
  *pu32CasesApproved = u32App;
  dc__tc_state_free(&stS);
  return DC_ERR_OK;
}

static dc_json_st *dc__tc_case_json(dm_in const dc__tc_case_st *pstC, dm_in bool_t bWithReviews)
{
  dc_json_st *pstObj = dc_json_new_obj();
  const dc_jpack_field_st astF[] = {
      DC_JP_S("tc_key", pstC->pcKey),
      DC_JP_S("title", pstC->pcTitle),
      DC_JP_S("suite", (NULL != pstC->pcSuite) ? pstC->pcSuite : "general"),
      DC_JP_S("target_device",
              (NULL != pstC->pcTargetDevice) ? pstC->pcTargetDevice : "cross-device"),
      DC_JP_S("priority", (NULL != pstC->pcPriority) ? pstC->pcPriority : "P1"),
      DC_JP_S("author_name", (NULL != pstC->pcAuthorName) ? pstC->pcAuthorName : ""),
      DC_JP_S("reviewer_name", (NULL != pstC->pcReviewerName) ? pstC->pcReviewerName : ""),
      DC_JP_OS("linked_doc_id", pstC->pcLinkedDocId),
      DC_JP_S("preconditions", pstC->pcPreconditions),
      DC_JP_S("steps", pstC->pcSteps),
      DC_JP_S("expected", pstC->pcExpected),
      DC_JP_S("test_kind", (NULL != pstC->pcTestKind) ? pstC->pcTestKind : "positive"),
      DC_JP_OS("req_id", pstC->pcReqId),
      DC_JP_S("status", dc__tc_status_str(pstC->eStatus)),
      DC_JP_OS("review_note", pstC->pcReviewNote),
  };

  (void)dc_jpack(pstObj, astF, sizeof(astF) / sizeof(astF[0]));
  if (DM_TRUE == bWithReviews)
  {
    dc_json_st *pstArr = dc_json_new_arr();
    size_t uR = 0u;
    for (uR = 0u; uR < pstC->uRevLen; uR++)
    {
      const dc__tc_rev_st *pstRv = &pstC->pstReviews[uR];
      dc_json_st *pstRow = dc_json_new_obj();
      const dc_jpack_field_st astRf[] = {
          DC_JP_S("decision", pstRv->pcDecision),
          DC_JP_S("status", pstRv->pcStatus),
          DC_JP_S("review_note", pstRv->pcNote),
          DC_JP_S("actor", pstRv->pcActor),
          DC_JP_I("ts", pstRv->i64Ts),
      };
      (void)dc_jpack(pstRow, astRf, sizeof(astRf) / sizeof(astRf[0]));
      (void)dc_json_arr_push(pstArr, pstRow);
    }
    (void)dc_json_obj_set(pstObj, "reviews", pstArr);
  }
  return pstObj;
}

static dc_json_st *dc__tc_res_json(dm_in const dc__tc_result_st *pstR)
{
  dc_json_st *pstObj = dc_json_new_obj();
  const dc_jpack_field_st astF[] = {
      DC_JP_S("run_id", pstR->pcRunId),
      DC_JP_S("tc_key", pstR->pcTcKey),
      DC_JP_S("status", pstR->pcStatus),
      DC_JP_S("evidence_summary", pstR->pcEvidenceSummary),
      DC_JP_J("evidence_files", dc_json_clone(pstR->pstEvidenceFiles)),
      DC_JP_OS("actual_device", pstR->pcActualDevice),
      DC_JP_OS("linked_issue_key", pstR->pcLinkedIssueKey),
      DC_JP_S("actor", pstR->pcActor),
      DC_JP_I("ts", pstR->i64Ts),
  };

  (void)dc_jpack(pstObj, astF, sizeof(astF) / sizeof(astF[0]));
  return pstObj;
}

static bool_t dc__tc_match_filter(dm_in const dc__tc_case_st *pstC, dm_in const dc_json_st *pstArgs);

static void dc__tc_count_kind(dm_in const dc__tc_case_st *pstC, dm_io int64 *pi64Pos,
                              dm_io int64 *pi64Neg, dm_io int64 *pi64Bnd, dm_io int64 *pi64Flt,
                              dm_io int64 *pi64Scn)
{
  const char *pcK = (NULL != pstC->pcTestKind) ? pstC->pcTestKind : "positive";

  if (0 == strcmp(pcK, "negative"))
  {
    (*pi64Neg)++;
  }
  else if (0 == strcmp(pcK, "boundary"))
  {
    (*pi64Bnd)++;
  }
  else if (0 == strcmp(pcK, "fault"))
  {
    (*pi64Flt)++;
  }
  else if (0 == strcmp(pcK, "scenario"))
  {
    (*pi64Scn)++;
  }
  else
  {
    (*pi64Pos)++;
  }
  return;
}

static dc_json_st *dc__tc_build_kind_summary(dm_in const dc__tc_state_st *pstS,
                                             dm_in const dc_sv_st *pstKeysFilter,
                                             dm_in const dc_json_st *pstListFilter)
{
  int64 i64Pos = 0;
  int64 i64Neg = 0;
  int64 i64Bnd = 0;
  int64 i64Flt = 0;
  int64 i64Scn = 0;
  int64 i64Total = 0;
  int64 i64NegFam = 0;
  int64 i64RatioPct = 0;
  bool_t bMeetsFloor = DM_FALSE;
  size_t uIdx = 0u;
  dc_json_st *pstObj = dc_json_new_obj();

  if (NULL != pstKeysFilter)
  {
    for (uIdx = 0u; uIdx < pstKeysFilter->uLen; uIdx++)
    {
      uint32 u32CIdx = 0u;
      if (DM_TRUE == dc_idx_find(&pstS->stCaseIdx, pstKeysFilter->ppcItems[uIdx], &u32CIdx))
      {
        dc__tc_count_kind(&pstS->pstCases[u32CIdx], &i64Pos, &i64Neg, &i64Bnd, &i64Flt, &i64Scn);
        i64Total++;
      }
    }
  }
  else
  {
    for (uIdx = 0u; uIdx < pstS->uCaseLen; uIdx++)
    {
      if ((NULL != pstListFilter) &&
          (DM_FALSE == dc__tc_match_filter(&pstS->pstCases[uIdx], pstListFilter)))
      {
        continue;
      }
      dc__tc_count_kind(&pstS->pstCases[uIdx], &i64Pos, &i64Neg, &i64Bnd, &i64Flt, &i64Scn);
      i64Total++;
    }
  }
  i64NegFam = i64Neg + i64Bnd + i64Flt;
  i64RatioPct = (i64Total > 0) ? ((i64NegFam * 100) / i64Total) : 0;
  bMeetsFloor = ((i64Total > 0) && ((i64NegFam * 100) >= (40 * i64Total))) ? DM_TRUE : DM_FALSE;
  {
    const dc_jpack_field_st astF[] = {
        DC_JP_I("total", i64Total),
        DC_JP_I("positive", i64Pos),
        DC_JP_I("negative", i64Neg),
        DC_JP_I("boundary", i64Bnd),
        DC_JP_I("fault", i64Flt),
        DC_JP_I("scenario", i64Scn),
        DC_JP_I("negative_family", i64NegFam),
        DC_JP_I("negative_ratio_pct", i64RatioPct),
        DC_JP_I("floor_pct", 40),
        DC_JP_B("meets_floor", bMeetsFloor),
    };
    (void)dc_jpack(pstObj, astF, sizeof(astF) / sizeof(astF[0]));
  }
  return pstObj;
}

static void dc__tc_attach_run_counts(dm_in const dc__tc_state_st *pstS,
                                     dm_in const dc__tc_run_st *pstRun, dm_io dc_json_st *pstObj)
{
  const char *pcRunId = pstRun->pcRunId;
  int64 i64Total = 0;
  int64 i64Pass = 0;
  int64 i64Fail = 0;
  int64 i64Blocked = 0;
  int64 i64Skip = 0;
  int64 i64Pending = 0;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstS->uResLen; uIdx++)
  {
    const dc__tc_result_st *pstR = &pstS->pstResults[uIdx];
    if (0 != strcmp(pstR->pcRunId, pcRunId))
    {
      continue;
    }
    i64Total++;
    if (0 == strcmp(pstR->pcStatus, "PASS"))
    {
      i64Pass++;
    }
    else if (0 == strcmp(pstR->pcStatus, "FAIL"))
    {
      i64Fail++;
    }
    else if (0 == strcmp(pstR->pcStatus, "BLOCKED"))
    {
      i64Blocked++;
    }
    else if (0 == strcmp(pstR->pcStatus, "SKIP"))
    {
      i64Skip++;
    }
    else
    {
      i64Pending++;
    }
  }
  dc_jset_int(pstObj, "total", i64Total);
  dc_jset_int(pstObj, "pass", i64Pass);
  dc_jset_int(pstObj, "fail", i64Fail);
  dc_jset_int(pstObj, "blocked", i64Blocked);
  dc_jset_int(pstObj, "skip", i64Skip);
  dc_jset_int(pstObj, "pending", i64Pending);
  (void)dc_json_obj_set(pstObj, "test_kind_summary",
                        dc__tc_build_kind_summary(pstS, &pstRun->stTcKeys, NULL));
  return;
}

/* ==========================================================================
 * 7 个 tc.* 业务动作实现
 * ========================================================================== */

static dc_err_code_et dc__tc_create(dm_in const dc_exec_ctx_st *pstExec,
                                    dm_in const dc_json_st *pstArgs,
                                    dm_in const dc_stage_info_st *pstStInfo,
                                    dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstArgs);
  const char *pcSid = dc_jget_str(pstArgs, "stage_id");
  const char *pcKeyOpt = NULL;
  const char *pcTitle = NULL;
  const char *pcLinkedDoc = NULL;
  const char *pcPre = NULL;
  const char *pcSteps = NULL;
  const char *pcExp = NULL;
  const char *pcSuite = NULL;
  const char *pcDev = NULL;
  const char *pcPrio = NULL;
  const char *pcAuthor = NULL;
  const char *pcReviewer = NULL;
  const char *pcTestKind = "positive";
  const char *pcReqId = NULL;
  const dc_json_st *pstKindVal = dc_json_obj_get(pstArgs, "test_kind");
  const dc_jfield_spec_st astSp[] = {
      {"tc_key", DC_JF_OPT_STR, &pcKeyOpt, 0u},
      {"title", DC_JF_STR, &pcTitle, 1u},
      {"suite", DC_JF_OPT_STR, &pcSuite, 0u},
      {"target_device", DC_JF_OPT_STR, &pcDev, 0u},
      {"priority", DC_JF_STR, &pcPrio, 1u},
      {"author_name", DC_JF_OPT_STR, &pcAuthor, 0u},
      {"reviewer_name", DC_JF_OPT_STR, &pcReviewer, 0u},
      {"linked_doc_id", DC_JF_OPT_STR, &pcLinkedDoc, 0u},
      {"preconditions", DC_JF_STR, &pcPre, 1u},
      {"steps", DC_JF_STR, &pcSteps, 1u},
      {"expected", DC_JF_STR, &pcExp, 1u},
      {"req_id", DC_JF_OPT_STR, &pcReqId, 0u},
  };
  dc_sb_st stKey;
  dc_sb_st stLockPath;
  dc_sb_st stLogPath;
  dc_lock_guard_st stGuard;
  dc__tc_state_st stS;
  uint32 u32Dummy = 0u;
  dc_err_code_et eRc = dc_jextract(pstArgs, astSp, sizeof(astSp) / sizeof(astSp[0]), pstErr);

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_FALSE == dc__tc_priority_valid(pcPrio))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "priority must be P0, P1, P2 or P3");
  }
  if ((NULL != pstKindVal) && (DC_JSON_NULL != pstKindVal->eType))
  {
    if ((DC_JSON_STR != pstKindVal->eType) ||
        (DM_FALSE == dc__tc_test_kind_valid(pstKindVal->u.stStr.pcData)))
    {
      (void)dc_err_set(pstErr, DC_ERR_ARGS,
                       "invalid test_kind (must be positive|negative|boundary|fault|scenario)");
      dc_err_hint(pstErr, "test_kind must be one of: positive|negative|boundary|fault|scenario");
      return DC_ERR_ARGS;
    }
    pcTestKind = pstKindVal->u.stStr.pcData;
  }
  if ((NULL != pcReqId) && ('\0' != pcReqId[0]) &&
      ((strlen(pcReqId) > 64u) || (DM_FALSE == dc_id_valid_entity(pcReqId))))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid req_id (must be valid entity ID <=64B)");
  }
  dc_sb_init(&stKey);
  if ((NULL != pcKeyOpt) && ('\0' != pcKeyOpt[0]))
  {
    if (DM_FALSE == dc_id_valid_entity(pcKeyOpt))
    {
      dc_sb_free(&stKey);
      return dc_err_set(pstErr, DC_ERR_ARGS, "invalid tc_key");
    }
    (void)dc_sb_append(&stKey, pcKeyOpt);
  }
  else
  {
    (void)dc_gen_id("TC", pstExec->pstCtx->acDevice, &stKey);
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stLogPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, ".lock", &stLockPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, "tc.jsonl", &stLogPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__tc_load(pstStInfo->stStageDir.pcData, &stS, pstErr);
    if (DC_ERR_OK == eRc)
    {
      if (DM_TRUE == dc_idx_find(&stS.stCaseIdx, stKey.pcData, &u32Dummy))
      {
        eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "tc already exists: %s", stKey.pcData);
      }
      else
      {
        dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pcProj, pcSid,
                                "tc_created"};
        dc_json_st *pstData = dc_json_new_obj();
        const dc_jpack_field_st astD[] = {
            DC_JP_S("tc_key", stKey.pcData),
            DC_JP_S("title", pcTitle),
            DC_JP_S("suite", ((NULL != pcSuite) && ('\0' != pcSuite[0])) ? pcSuite : "general"),
            DC_JP_S("target_device",
                    ((NULL != pcDev) && ('\0' != pcDev[0])) ? pcDev : "cross-device"),
            DC_JP_S("priority", ((NULL != pcPrio) && ('\0' != pcPrio[0])) ? pcPrio : "P1"),
            DC_JP_S("author_name",
                    ((NULL != pcAuthor) && ('\0' != pcAuthor[0])) ? pcAuthor : pstExec->pcActor),
            DC_JP_S("reviewer_name", (NULL != pcReviewer) ? pcReviewer : ""),
            DC_JP_S("linked_doc_id", (NULL != pcLinkedDoc) ? pcLinkedDoc : ""),
            DC_JP_S("preconditions", pcPre),
            DC_JP_S("steps", pcSteps),
            DC_JP_S("expected", pcExp),
            DC_JP_S("test_kind", pcTestKind),
            DC_JP_S("req_id", (NULL != pcReqId) ? pcReqId : ""),
            DC_JP_S("status", "DRAFT"),
        };
        (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
        eRc = dc_store_append(stLogPath.pcData, &stMeta, pstData, &stS.u64LastSeq, pstErr);
        if (DC_ERR_OK == eRc)
        {
          *ppstOut = pstData;
        }
        else
        {
          dc_json_free(pstData);
        }
      }
      dc__tc_state_free(&stS);
    }
    dc_lock_release(&stGuard);
  }
  dc_sb_free(&stKey);
  dc_sb_free(&stLockPath);
  dc_sb_free(&stLogPath);
  return eRc;
}

static dc_err_code_et dc__tc_review(dm_in const dc_exec_ctx_st *pstExec,
                                    dm_in const dc_json_st *pstArgs,
                                    dm_in const dc_stage_info_st *pstStInfo,
                                    dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstArgs);
  const char *pcSid = dc_jget_str(pstArgs, "stage_id");
  const char *pcKey = NULL;
  const char *pcStatus = NULL;
  const char *pcNote = NULL;
  const char *pcComment = NULL;
  dc__tc_status_et eNext = DC_TC_DRAFT;
  bool_t bIsComment = DM_FALSE;
  const dc_jfield_spec_st astSp[] = {
      {"tc_key", DC_JF_STR, &pcKey, 1u},
      {"status", DC_JF_STR, &pcStatus, 1u},
      {"review_note", DC_JF_OPT_STR, &pcNote, 0u},
      {"comment", DC_JF_OPT_STR, &pcComment, 0u},
  };
  dc_sb_st stLockPath;
  dc_sb_st stLogPath;
  dc_lock_guard_st stGuard;
  dc__tc_state_st stS;
  uint32 u32Idx = 0u;
  dc_err_code_et eRc = dc_jextract(pstArgs, astSp, sizeof(astSp) / sizeof(astSp[0]), pstErr);

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((NULL == pcNote) || ('\0' == pcNote[0]))
  {
    pcNote = pcComment;
  }
  bIsComment = (0 == strcmp(pcStatus, "COMMENT")) ? DM_TRUE : DM_FALSE;
  if ((DM_FALSE == bIsComment) &&
      ((DM_FALSE == dc__tc_status_parse(pcStatus, &eNext)) || (DC_TC_DRAFT == eNext)))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS,
                      "review status must be IN_REVIEW/APPROVED/REJECTED/DEPRECATED/COMMENT");
  }
  if (((DM_TRUE == bIsComment) || (DC_TC_REJECTED == eNext)) &&
      ((NULL == pcNote) || (0u == dc_utf8_trimmed_count(pcNote))))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "REJECTED/COMMENT requires non-empty review_note");
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stLogPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, ".lock", &stLockPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, "tc.jsonl", &stLogPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK != eRc)
  {
    goto done;
  }
  eRc = dc__tc_load(pstStInfo->stStageDir.pcData, &stS, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_lock_release(&stGuard);
    goto done;
  }
  if (DM_FALSE == dc_idx_find(&stS.stCaseIdx, pcKey, &u32Idx))
  {
    eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "tc not found: %s", pcKey);
  }
  else
  {
    dc__tc_status_et eCur = stS.pstCases[u32Idx].eStatus;
    bool_t bOk = DM_FALSE;
    if (DM_TRUE == bIsComment)
    {
      bOk = DM_TRUE;
      eNext = eCur;
    }
    else if (DC_TC_DEPRECATED == eNext)
    {
      bOk = (DC_TC_DEPRECATED != eCur) ? DM_TRUE : DM_FALSE;
    }
    else
    {
      bOk = ((DC_TC_DRAFT == eCur) && (DC_TC_IN_REVIEW == eNext)) ||
            ((DC_TC_REJECTED == eCur) && (DC_TC_IN_REVIEW == eNext)) ||
            ((DC_TC_IN_REVIEW == eCur) && ((DC_TC_APPROVED == eNext) || (DC_TC_REJECTED == eNext)));
    }
    if (DM_FALSE == bOk)
    {
      eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "illegal tc review transition: %s -> %s",
                       dc__tc_status_str(eCur), pcStatus);
    }
    else
    {
      dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pcProj, pcSid,
                              "tc_reviewed"};
      dc_json_st *pstData = dc_json_new_obj();
      const char *pcRevArg = dc_jget_str(pstArgs, "reviewer_name");
      const dc_jpack_field_st astD[] = {
          DC_JP_S("tc_key", pcKey),
          DC_JP_S("decision", pcStatus),
          DC_JP_S("status", dc__tc_status_str(eNext)),
          DC_JP_S("review_note", (NULL != pcNote) ? pcNote : ""),
          DC_JP_S("reviewer_name",
                  ((NULL != pcRevArg) && ('\0' != pcRevArg[0])) ? pcRevArg : pstExec->pcActor),
      };
      (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
      eRc = dc_store_append(stLogPath.pcData, &stMeta, pstData, &stS.u64LastSeq, pstErr);
      if (DC_ERR_OK == eRc)
      {
        *ppstOut = pstData;
      }
      else
      {
        dc_json_free(pstData);
      }
    }
  }
  dc__tc_state_free(&stS);
  dc_lock_release(&stGuard);
done:
  dc_sb_free(&stLockPath);
  dc_sb_free(&stLogPath);
  return eRc;
}

static dc_err_code_et dc__tc_collect_run_keys(dm_in const dc__tc_state_st *pstS,
                                              dm_in const dc_json_st *pstReqKeys,
                                              dm_out dc_json_st **ppstResolvedKeys,
                                              dm_out dc_error_st *pstErr)
{
  dc_json_st *pstOutKeys = dc_json_new_arr();
  size_t uK = 0u;

  *ppstResolvedKeys = NULL;
  if ((NULL == pstReqKeys) || (0u == pstReqKeys->u.stArr.uLen))
  {
    for (uK = 0u; uK < pstS->uCaseLen; uK++)
    {
      if (DC_TC_APPROVED == pstS->pstCases[uK].eStatus)
      {
        (void)dc_json_arr_push(pstOutKeys, dc_json_new_str(pstS->pstCases[uK].pcKey));
      }
    }
    if (0u == pstOutKeys->u.stArr.uLen)
    {
      dc_json_free(pstOutKeys);
      return dc_err_set(pstErr, DC_ERR_CONFLICT, "no APPROVED cases available in stage");
    }
    *ppstResolvedKeys = pstOutKeys;
    return DC_ERR_OK;
  }
  for (uK = 0u; uK < pstReqKeys->u.stArr.uLen; uK++)
  {
    const dc_json_st *pstIt = pstReqKeys->u.stArr.ppstItems[uK];
    uint32 u32CIdx = 0u;
    if ((NULL == pstIt) || (DC_JSON_STR != pstIt->eType) || ('\0' == pstIt->u.stStr.pcData[0]))
    {
      dc_json_free(pstOutKeys);
      return dc_err_set(pstErr, DC_ERR_ARGS, "tc_keys entries must be non-empty strings");
    }
    if (DM_FALSE == dc_idx_find(&pstS->stCaseIdx, pstIt->u.stStr.pcData, &u32CIdx))
    {
      dc_json_free(pstOutKeys);
      return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "tc not found in stage: %s",
                        pstIt->u.stStr.pcData);
    }
    if (DC_TC_APPROVED != pstS->pstCases[u32CIdx].eStatus)
    {
      dc_json_free(pstOutKeys);
      return dc_err_set(pstErr, DC_ERR_CONFLICT,
                        "tc '%s' is %s (only APPROVED cases allowed in run)", pstIt->u.stStr.pcData,
                        dc__tc_status_str(pstS->pstCases[u32CIdx].eStatus));
    }
    (void)dc_json_arr_push(pstOutKeys, dc_json_new_str(pstIt->u.stStr.pcData));
  }
  *ppstResolvedKeys = pstOutKeys;
  return DC_ERR_OK;
}

static dc_err_code_et dc__tc_run_create(dm_in const dc_exec_ctx_st *pstExec,
                                        dm_in const dc_json_st *pstArgs,
                                        dm_in const dc_stage_info_st *pstStInfo,
                                        dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstArgs);
  const char *pcSid = dc_jget_str(pstArgs, "stage_id");
  const char *pcRunOpt = NULL;
  const char *pcTitle = NULL;
  const char *pcEnv = NULL;
  const dc_json_st *pstKeys = NULL;
  const dc_jfield_spec_st astSp[] = {
      {"run_id", DC_JF_OPT_STR, &pcRunOpt, 0u},
      {"title", DC_JF_STR, &pcTitle, 1u},
      {"env_label", DC_JF_OPT_STR, &pcEnv, 0u},
      {"tc_keys", DC_JF_OPT_ARR, &pstKeys, 0u},
  };
  dc_sb_st stRunId;
  dc_sb_st stLockPath;
  dc_sb_st stLogPath;
  dc_lock_guard_st stGuard;
  dc__tc_state_st stS;
  uint32 u32Dummy = 0u;
  dc_err_code_et eRc = dc_jextract(pstArgs, astSp, sizeof(astSp) / sizeof(astSp[0]), pstErr);

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  dc_sb_init(&stRunId);
  if ((NULL != pcRunOpt) && ('\0' != pcRunOpt[0]))
  {
    if (DM_FALSE == dc_id_valid_entity(pcRunOpt))
    {
      dc_sb_free(&stRunId);
      return dc_err_set(pstErr, DC_ERR_ARGS, "invalid run_id");
    }
    (void)dc_sb_append(&stRunId, pcRunOpt);
  }
  else
  {
    (void)dc_gen_id("RUN", pstExec->pstCtx->acDevice, &stRunId);
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stLogPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, ".lock", &stLockPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, "tc.jsonl", &stLogPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__tc_load(pstStInfo->stStageDir.pcData, &stS, pstErr);
    if (DC_ERR_OK == eRc)
    {
      dc_json_st *pstResolvedKeys = NULL;
      if (DM_TRUE == dc_idx_find(&stS.stRunIdx, stRunId.pcData, &u32Dummy))
      {
        eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "run already exists: %s", stRunId.pcData);
      }
      else
      {
        eRc = dc__tc_collect_run_keys(&stS, pstKeys, &pstResolvedKeys, pstErr);
      }
      if (DC_ERR_OK == eRc)
      {
        int64 i64Total = (int64)pstResolvedKeys->u.stArr.uLen;
        dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pcProj, pcSid,
                                "run_created"};
        dc_json_st *pstData = dc_json_new_obj();
        const dc_jpack_field_st astD[] = {
            DC_JP_S("run_id", stRunId.pcData),
            DC_JP_S("title", pcTitle),
            DC_JP_S("env_label", (NULL != pcEnv) ? pcEnv : ""),
            DC_JP_J("tc_keys", pstResolvedKeys),
        };
        pstResolvedKeys = NULL;
        (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
        eRc = dc_store_append(stLogPath.pcData, &stMeta, pstData, &stS.u64LastSeq, pstErr);
        if (DC_ERR_OK == eRc)
        {
          dc_sv_st stRunKeys;
          const dc_json_st *pstArrKeys = dc_json_obj_get(pstData, "tc_keys");
          size_t uKi = 0u;
          dc_sv_init(&stRunKeys);
          if ((NULL != pstArrKeys) && (DC_JSON_ARR == pstArrKeys->eType))
          {
            for (uKi = 0u; uKi < pstArrKeys->u.stArr.uLen; uKi++)
            {
              const dc_json_st *pstIt = pstArrKeys->u.stArr.ppstItems[uKi];
              if ((NULL != pstIt) && (DC_JSON_STR == pstIt->eType))
              {
                (void)dc_sv_push(&stRunKeys, pstIt->u.stStr.pcData);
              }
            }
          }
          dc_jset_int(pstData, "total", i64Total);
          dc_jset_int(pstData, "pass", 0);
          dc_jset_int(pstData, "fail", 0);
          dc_jset_int(pstData, "blocked", 0);
          dc_jset_int(pstData, "skip", 0);
          dc_jset_int(pstData, "pending", i64Total);
          (void)dc_json_obj_set(pstData, "test_kind_summary",
                                dc__tc_build_kind_summary(&stS, &stRunKeys, NULL));
          dc_sv_free(&stRunKeys);
          *ppstOut = pstData;
        }
        else
        {
          dc_json_free(pstData);
        }
      }
      dc_json_free(pstResolvedKeys);
      dc__tc_state_free(&stS);
    }
    dc_lock_release(&stGuard);
  }
  dc_sb_free(&stRunId);
  dc_sb_free(&stLockPath);
  dc_sb_free(&stLogPath);
  return eRc;
}

/* 锁外计算全部证据文件的 SHA-256（取前 12 位 hex），缺文件或不可读直接 400 */
static dc_err_code_et dc__tc_hash_evidence(dm_in const dc_json_st *pstPaths,
                                           dm_out dc_json_st **ppstEvFiles,
                                           dm_out dc_error_st *pstErr)
{
  dc_json_st *pstArr = NULL;
  size_t uIdx = 0u;

  if ((NULL == pstPaths) || (DC_JSON_ARR != pstPaths->eType) || (0u == pstPaths->u.stArr.uLen))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "evidence_paths must contain at least 1 file path");
  }
  pstArr = dc_json_new_arr();
  for (uIdx = 0u; uIdx < pstPaths->u.stArr.uLen; uIdx++)
  {
    const dc_json_st *pstIt = pstPaths->u.stArr.ppstItems[uIdx];
    char acHex65[65];
    char acSha12[13];
    dc_json_st *pstEntry = NULL;

    if ((NULL == pstIt) || (DC_JSON_STR != pstIt->eType) || ('\0' == pstIt->u.stStr.pcData[0]))
    {
      dc_json_free(pstArr);
      return dc_err_set(pstErr, DC_ERR_ARGS, "evidence_paths contains empty/invalid path");
    }
    if ((DM_FALSE == dc_plat_path_is_file(pstIt->u.stStr.pcData)) ||
        (DC_ERR_OK != dc_plat_sha256_file_hex(pstIt->u.stStr.pcData, acHex65)))
    {
      dc_json_free(pstArr);
      return dc_err_set(pstErr, DC_ERR_ARGS, "evidence file does not exist or is unreadable: %s",
                        pstIt->u.stStr.pcData);
    }
    memcpy(acSha12, acHex65, DC_SHA12_LEN);
    acSha12[DC_SHA12_LEN] = '\0';
    pstEntry = dc_json_new_obj();
    dc_jset_str(pstEntry, "path", pstIt->u.stStr.pcData);
    dc_jset_str(pstEntry, "sha12", acSha12);
    (void)dc_json_arr_push(pstArr, pstEntry);
  }
  *ppstEvFiles = pstArr;
  return DC_ERR_OK;
}

typedef struct
{
  const dc_exec_ctx_st *pstExec;
  const dc_json_st *pstArgs;
  const dc_stage_info_st *pstStInfo;
  const dc__tc_state_st *pstS;
  const char *pcTcKey;
  const char *pcSummary;
  const char *pcLinkedIssue;
  bool_t bAutoFile;
} dc__tc_fail_bind_st;

static dc_err_code_et dc__tc_bind_fail_issue(dm_in const dc__tc_fail_bind_st *pstB,
                                             dm_out dc_sb_st *pstIssueKey,
                                             dm_out bool_t *pbCreatedOut,
                                             dm_out dc_error_st *pstErr)
{
  if ((NULL != pstB->pcLinkedIssue) && ('\0' != pstB->pcLinkedIssue[0]))
  {
    if (DM_FALSE == dc_tracker_exists_in_stage_locked(pstB->pstStInfo->stStageDir.pcData,
                                                      pstB->pcLinkedIssue, pstErr))
    {
      return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "linked_issue_key not found in stage: %s",
                        pstB->pcLinkedIssue);
    }
    return DC_ERR_OK;
  }
  if (DM_TRUE == pstB->bAutoFile)
  {
    dc_auto_issue_req_st stAuto;
    char acDefTitle[256];
    const char *pcTitleArg = dc_jget_str(pstB->pstArgs, "issue_title");
    const char *pcDoc = "";
    uint32 u32CIdx = 0u;

    if (DM_TRUE == dc_idx_find(&pstB->pstS->stCaseIdx, pstB->pcTcKey, &u32CIdx))
    {
      pcDoc = pstB->pstS->pstCases[u32CIdx].pcLinkedDocId;
    }
    (void)snprintf(acDefTitle, sizeof(acDefTitle), "TC FAIL: %s", pstB->pcTcKey);
    memset(&stAuto, 0, sizeof(stAuto));
    stAuto.pcProject = dc_jget_project(pstB->pstArgs);
    stAuto.pcStageId = dc_jget_str(pstB->pstArgs, "stage_id");
    stAuto.pcStageDir = pstB->pstStInfo->stStageDir.pcData;
    stAuto.pcTcKey = pstB->pcTcKey;
    stAuto.pcLinkedDocId = pcDoc;
    stAuto.pcTitle = ((NULL != pcTitleArg) && ('\0' != pcTitleArg[0])) ? pcTitleArg : acDefTitle;
    stAuto.pcSeverity = dc_jget_str(pstB->pstArgs, "issue_severity");
    stAuto.pcArea = dc_jget_str(pstB->pstArgs, "issue_area");
    stAuto.pcDescription = pstB->pcSummary;
    return dc_tracker_auto_file_locked(pstB->pstExec, &stAuto, pstIssueKey, pbCreatedOut, pstErr);
  }
  return DC_ERR_OK;
}

static dc_err_code_et dc__tc_result_record(dm_in const dc_exec_ctx_st *pstExec,
                                           dm_in const dc_json_st *pstArgs,
                                           dm_in const dc_stage_info_st *pstStInfo,
                                           dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstArgs);
  const char *pcSid = dc_jget_str(pstArgs, "stage_id");
  const char *pcRunId = NULL;
  const char *pcTcKey = NULL;
  const char *pcStatus = NULL;
  const char *pcSummary = NULL;
  const dc_json_st *pstPaths = NULL;
  const char *pcActualDev = NULL;
  const char *pcLinkedIssue = NULL;
  bool_t bAutoFile = DM_FALSE;
  const dc_jfield_spec_st astSp[] = {
      {"run_id", DC_JF_STR, &pcRunId, 1u},
      {"tc_key", DC_JF_STR, &pcTcKey, 1u},
      {"status", DC_JF_STR, &pcStatus, 1u},
      {"evidence_summary", DC_JF_OPT_STR, &pcSummary, 0u},
      {"evidence_paths", DC_JF_OPT_ARR, &pstPaths, 0u},
      {"actual_device", DC_JF_OPT_STR, &pcActualDev, 0u},
      {"linked_issue_key", DC_JF_OPT_STR, &pcLinkedIssue, 0u},
      {"auto_file_issue", DC_JF_OPT_BOOL, &bAutoFile, 0u},
  };
  dc_json_st *pstEvFiles = NULL;
  dc_sb_st stLockPath;
  dc_sb_st stLogPath;
  dc_sb_st stIssueKey;
  dc_lock_guard_st stGuard;
  dc__tc_state_st stS;
  bool_t bIsPass = DM_FALSE;
  bool_t bIsFail = DM_FALSE;
  bool_t bIssueCreated = DM_FALSE;
  uint32 u32RIdx = 0u;
  dc_err_code_et eRc = dc_jextract(pstArgs, astSp, sizeof(astSp) / sizeof(astSp[0]), pstErr);

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_FALSE == dc__tc_res_status_valid(pcStatus))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "result status must be PENDING/PASS/FAIL/BLOCKED/SKIP");
  }
  bIsPass = (0 == strcmp(pcStatus, "PASS")) ? DM_TRUE : DM_FALSE;
  bIsFail = (0 == strcmp(pcStatus, "FAIL")) ? DM_TRUE : DM_FALSE;
  if ((DM_TRUE == bIsPass) || (DM_TRUE == bIsFail))
  {
    if ((NULL == pcSummary) || (0u == dc_utf8_trimmed_count(pcSummary)))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "PASS/FAIL requires non-empty evidence_summary");
    }
    if ((DM_TRUE == bIsFail) && ((NULL == pcLinkedIssue) || ('\0' == pcLinkedIssue[0])) &&
        (DM_FALSE == bAutoFile))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS,
                        "FAIL result requires linked_issue_key or auto_file_issue=true");
    }
    /* 锁外计算全部证据 SHA-256 */
    eRc = dc__tc_hash_evidence(pstPaths, &pstEvFiles, pstErr);
    if (DC_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  else if ((NULL != pstPaths) && (pstPaths->u.stArr.uLen > 0u))
  {
    eRc = dc__tc_hash_evidence(pstPaths, &pstEvFiles, pstErr);
    if (DC_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  else
  {
    pstEvFiles = dc_json_new_arr();
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stLogPath);
  dc_sb_init(&stIssueKey);
  if (NULL != pcLinkedIssue)
  {
    (void)dc_sb_append(&stIssueKey, pcLinkedIssue);
  }
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, ".lock", &stLockPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, "tc.jsonl", &stLogPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK != eRc)
  {
    goto cleanup;
  }
  eRc = dc__tc_load(pstStInfo->stStageDir.pcData, &stS, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_lock_release(&stGuard);
    goto cleanup;
  }
  if (DM_FALSE == dc_idx_find(&stS.stRunIdx, pcRunId, &u32RIdx))
  {
    eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "run not found: %s", pcRunId);
  }
  else if (DM_FALSE == dc_sv_contains(&stS.pstRuns[u32RIdx].stTcKeys, pcTcKey))
  {
    eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "tc '%s' is not in run '%s'", pcTcKey, pcRunId);
  }
  else if (DM_TRUE == bIsFail)
  {
    dc__tc_fail_bind_st stBind = {pstExec, pstArgs,   pstStInfo,     &stS,
                                  pcTcKey, pcSummary, pcLinkedIssue, bAutoFile};
    eRc = dc__tc_bind_fail_issue(&stBind, &stIssueKey, &bIssueCreated, pstErr);
  }
  if (DC_ERR_OK == eRc)
  {
    dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pcProj, pcSid,
                            "result_recorded"};
    dc_json_st *pstData = dc_json_new_obj();
    const dc_jpack_field_st astD[] = {
        DC_JP_S("run_id", pcRunId),
        DC_JP_S("tc_key", pcTcKey),
        DC_JP_S("status", pcStatus),
        DC_JP_S("evidence_summary", (NULL != pcSummary) ? pcSummary : ""),
        DC_JP_J("evidence_files", pstEvFiles),
        DC_JP_S("actual_device", (NULL != pcActualDev) ? pcActualDev : ""),
        DC_JP_S("linked_issue_key", (NULL != stIssueKey.pcData) ? stIssueKey.pcData : ""),
    };
    pstEvFiles = NULL;
    (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
    eRc = dc_store_append(stLogPath.pcData, &stMeta, pstData, &stS.u64LastSeq, pstErr);
    if (DC_ERR_OK == eRc)
    {
      dc_jset_bool(pstData, "issue_auto_created", bIssueCreated);
      *ppstOut = pstData;
    }
    else
    {
      dc_json_free(pstData);
    }
  }
  dc__tc_state_free(&stS);
  dc_lock_release(&stGuard);
cleanup:
  dc_json_free(pstEvFiles);
  dc_sb_free(&stLockPath);
  dc_sb_free(&stLogPath);
  dc_sb_free(&stIssueKey);
  return eRc;
}

static bool_t dc__tc_match_filter(dm_in const dc__tc_case_st *pstC, dm_in const dc_json_st *pstArgs)
{
  const char *pcSt = dc_jget_str(pstArgs, "status");
  const char *pcSuite = dc_jget_str(pstArgs, "suite");
  const char *pcDev = dc_jget_str(pstArgs, "target_device");
  const char *pcPrio = dc_jget_str(pstArgs, "priority");
  const char *pcKind = dc_jget_str(pstArgs, "test_kind");
  const char *pcReqId = dc_jget_str(pstArgs, "req_id");

  if ((NULL != pcSt) && ('\0' != pcSt[0]) && (0 != strcmp(dc__tc_status_str(pstC->eStatus), pcSt)))
  {
    return DM_FALSE;
  }
  if ((NULL != pcSuite) && ('\0' != pcSuite[0]) &&
      ((NULL == pstC->pcSuite) || (0 != strcmp(pstC->pcSuite, pcSuite))))
  {
    return DM_FALSE;
  }
  if ((NULL != pcDev) && ('\0' != pcDev[0]) &&
      ((NULL == pstC->pcTargetDevice) || (0 != strcmp(pstC->pcTargetDevice, pcDev))))
  {
    return DM_FALSE;
  }
  if ((NULL != pcPrio) && ('\0' != pcPrio[0]) &&
      ((NULL == pstC->pcPriority) || (0 != strcmp(pstC->pcPriority, pcPrio))))
  {
    return DM_FALSE;
  }
  if ((NULL != pcKind) && ('\0' != pcKind[0]) &&
      ((NULL == pstC->pcTestKind) || (0 != strcmp(pstC->pcTestKind, pcKind))))
  {
    return DM_FALSE;
  }
  if ((NULL != pcReqId) && ('\0' != pcReqId[0]) &&
      ((NULL == pstC->pcReqId) || (0 != strcmp(pstC->pcReqId, pcReqId))))
  {
    return DM_FALSE;
  }
  return DM_TRUE;
}

static dc_err_code_et dc__tc_query(dm_in const char *pcAction, dm_in const dc_json_st *pstArgs,
                                   dm_in const dc_stage_info_st *pstStInfo,
                                   dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  dc__tc_state_st stS;
  dc_err_code_et eRc = dc__tc_load(pstStInfo->stStageDir.pcData, &stS, pstErr);
  size_t uIdx = 0u;

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (0 == strcmp(pcAction, "tc.list"))
  {
    dc_json_st *pstOut = dc_json_new_obj();
    dc_json_st *pstArr = dc_json_new_arr();
    for (uIdx = 0u; uIdx < stS.uCaseLen; uIdx++)
    {
      if (DM_FALSE == dc__tc_match_filter(&stS.pstCases[uIdx], pstArgs))
      {
        continue;
      }
      (void)dc_json_arr_push(pstArr, dc__tc_case_json(&stS.pstCases[uIdx], DM_FALSE));
    }
    (void)dc_json_obj_set(pstOut, "cases", pstArr);
    (void)dc_json_obj_set(pstOut, "test_kind_summary",
                          dc__tc_build_kind_summary(&stS, NULL, pstArgs));
    *ppstOut = pstOut;
  }
  else if (0 == strcmp(pcAction, "tc.get"))
  {
    const char *pcKey = dc_jget_str(pstArgs, "tc_key");
    uint32 u32Idx = 0u;
    if ((NULL == pcKey) || (DM_FALSE == dc_idx_find(&stS.stCaseIdx, pcKey, &u32Idx)))
    {
      eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "tc not found: %s", (NULL != pcKey) ? pcKey : "");
    }
    else
    {
      *ppstOut = dc__tc_case_json(&stS.pstCases[u32Idx], DM_TRUE);
    }
  }
  else if (0 == strcmp(pcAction, "tc.run_list"))
  {
    dc_json_st *pstOut = dc_json_new_obj();
    dc_json_st *pstArr = dc_json_new_arr();
    for (uIdx = 0u; uIdx < stS.uRunLen; uIdx++)
    {
      dc_json_st *pstR = dc_json_new_obj();
      dc_jset_str(pstR, "run_id", stS.pstRuns[uIdx].pcRunId);
      dc_jset_str(pstR, "title", stS.pstRuns[uIdx].pcTitle);
      dc_jset_str(pstR, "env_label",
                  (NULL != stS.pstRuns[uIdx].pcEnvLabel) ? stS.pstRuns[uIdx].pcEnvLabel : "");
      dc_jset_sv(pstR, "tc_keys", &stS.pstRuns[uIdx].stTcKeys);
      dc__tc_attach_run_counts(&stS, &stS.pstRuns[uIdx], pstR);
      (void)dc_json_arr_push(pstArr, pstR);
    }
    (void)dc_json_obj_set(pstOut, "runs", pstArr);
    *ppstOut = pstOut;
  }
  else if (0 == strcmp(pcAction, "tc.run_get"))
  {
    const char *pcRunId = dc_jget_str(pstArgs, "run_id");
    uint32 u32Idx = 0u;
    if ((NULL == pcRunId) || (DM_FALSE == dc_idx_find(&stS.stRunIdx, pcRunId, &u32Idx)))
    {
      eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "run not found: %s",
                       (NULL != pcRunId) ? pcRunId : "");
    }
    else
    {
      dc_json_st *pstOut = dc_json_new_obj();
      dc_json_st *pstResArr = dc_json_new_arr();
      dc_jset_str(pstOut, "run_id", stS.pstRuns[u32Idx].pcRunId);
      dc_jset_str(pstOut, "title", stS.pstRuns[u32Idx].pcTitle);
      dc_jset_str(pstOut, "env_label",
                  (NULL != stS.pstRuns[u32Idx].pcEnvLabel) ? stS.pstRuns[u32Idx].pcEnvLabel : "");
      dc_jset_sv(pstOut, "tc_keys", &stS.pstRuns[u32Idx].stTcKeys);
      dc__tc_attach_run_counts(&stS, &stS.pstRuns[u32Idx], pstOut);
      for (uIdx = 0u; uIdx < stS.uResLen; uIdx++)
      {
        if (0 == strcmp(stS.pstResults[uIdx].pcRunId, pcRunId))
        {
          (void)dc_json_arr_push(pstResArr, dc__tc_res_json(&stS.pstResults[uIdx]));
        }
      }
      (void)dc_json_obj_set(pstOut, "results", pstResArr);
      *ppstOut = pstOut;
    }
  }
  dc__tc_state_free(&stS);
  return eRc;
}

dc_err_code_et dc_mod_tc_dispatch(dm_in const dc_exec_ctx_st *pstExec, dm_in const char *pcAction,
                                  dm_in const dc_json_st *pstArgs, dm_out dc_json_st **ppstOut,
                                  dm_out dc_error_st *pstErr)
{
  bool_t bReadOnly = (0 == strcmp(pcAction, "tc.list")) || (0 == strcmp(pcAction, "tc.get")) ||
                     (0 == strcmp(pcAction, "tc.run_list")) ||
                     (0 == strcmp(pcAction, "tc.run_get"));
  dc_stage_ref_st stRef = {dc_jget_project(pstArgs), dc_jget_str(pstArgs, "stage_id"),
                           bReadOnly ? DM_FALSE : DM_TRUE};
  dc_stage_info_st stInfo;
  dc_err_code_et eRc = dc_scope_check_stage(pstExec->pstCtx, &stRef, &stInfo, pstErr);

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_TRUE == bReadOnly)
  {
    eRc = dc__tc_query(pcAction, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else if (0 == strcmp(pcAction, "tc.create"))
  {
    eRc = dc__tc_create(pstExec, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else if (0 == strcmp(pcAction, "tc.review"))
  {
    eRc = dc__tc_review(pstExec, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else if (0 == strcmp(pcAction, "tc.run_create"))
  {
    eRc = dc__tc_run_create(pstExec, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else if ((0 == strcmp(pcAction, "tc.result_record")) || (0 == strcmp(pcAction, "tc.result_set")))
  {
    eRc = dc__tc_result_record(pstExec, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else
  {
    eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "unknown tc action: %s", pcAction);
  }
  dc_stage_info_free(&stInfo);
  return eRc;
}
