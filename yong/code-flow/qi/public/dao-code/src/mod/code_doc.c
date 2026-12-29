/**
 ******************************************************************************
 * @file    code_doc.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 2：文档归类、划词批注、锚点重绑、OPEN 清零 409 门禁、不可变归档与新修订。
 ******************************************************************************
 */

#include "code_doc_priv.h"

#include <dm.h>
#include <dm/fs_util.h>

#include <string.h> /* strcmp / memset */

const char *dc__doc_life_str(dm_in dc__doc_life_et eL)
{
  if (DC_DL_IN_REVIEW == eL)
  {
    return "IN_REVIEW";
  }
  if (DC_DL_APPROVED == eL)
  {
    return "APPROVED";
  }
  if (DC_DL_ARCHIVED == eL)
  {
    return "ARCHIVED";
  }
  return "DRAFT";
}

const char *dc__thr_status_str(dm_in dc__thr_status_et eSt)
{
  if (DC_THR_RESOLVED == eSt)
  {
    return "RESOLVED";
  }
  if (DC_THR_VERIFIED == eSt)
  {
    return "VERIFIED";
  }
  return "OPEN";
}

static bool_t dc__thr_status_parse(dm_in const char *pcStr, dm_out dc__thr_status_et *peOut)
{
  if (NULL == pcStr)
  {
    return DM_FALSE;
  }
  if (0 == strcmp(pcStr, "OPEN"))
  {
    *peOut = DC_THR_OPEN;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "RESOLVED"))
  {
    *peOut = DC_THR_RESOLVED;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "VERIFIED"))
  {
    *peOut = DC_THR_VERIFIED;
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dc__life_parse(dm_in const char *pcStr, dm_out dc__doc_life_et *peOut)
{
  if (NULL == pcStr)
  {
    return DM_FALSE;
  }
  if (0 == strcmp(pcStr, "DRAFT"))
  {
    *peOut = DC_DL_DRAFT;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "IN_REVIEW"))
  {
    *peOut = DC_DL_IN_REVIEW;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "APPROVED"))
  {
    *peOut = DC_DL_APPROVED;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "ARCHIVED"))
  {
    *peOut = DC_DL_ARCHIVED;
    return DM_TRUE;
  }
  return DM_FALSE;
}

bool_t dc_doc_type_valid(dm_in const char *pcType)
{
  if (NULL == pcType)
  {
    return DM_FALSE;
  }
  return ((0 == strcmp(pcType, "SOW")) || (0 == strcmp(pcType, "PRD")) ||
          (0 == strcmp(pcType, "HLD")) || (0 == strcmp(pcType, "LLD")) ||
          (0 == strcmp(pcType, "ICD")) || (0 == strcmp(pcType, "STP")) ||
          (0 == strcmp(pcType, "STR")) || (0 == strcmp(pcType, "RN")) ||
          (0 == strcmp(pcType, "OTHER")))
             ? DM_TRUE
             : DM_FALSE;
}

static void dc__doc_copy_req_ids(dm_io dc_sv_st *pstDst, dm_in const dc_json_st *pstArr)
{
  size_t uIdx = 0u;

  if ((NULL == pstArr) || (DC_JSON_ARR != pstArr->eType))
  {
    return;
  }
  dc_sv_free(pstDst);
  dc_sv_init(pstDst);
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dc_json_st *pstIt = pstArr->u.stArr.ppstItems[uIdx];
    if ((NULL != pstIt) && (DC_JSON_STR == pstIt->eType) && ('\0' != pstIt->u.stStr.pcData[0]))
    {
      (void)dc_sv_push(pstDst, pstIt->u.stStr.pcData);
    }
  }
  return;
}

static dc_err_code_et dc__doc_validate_req_ids(dm_in const dc_json_st *pstArgs,
                                               dm_out const dc_json_st **ppstArrOut,
                                               dm_out dc_error_st *pstErr)
{
  const dc_json_st *pstArr = dc_json_obj_get(pstArgs, "req_ids");
  size_t uIdx = 0u;

  *ppstArrOut = NULL;
  if ((NULL == pstArr) || (DC_JSON_NULL == pstArr->eType))
  {
    return DC_ERR_OK;
  }
  if (DC_JSON_ARR != pstArr->eType)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "req_ids must be an array of requirement IDs");
  }
  if (pstArr->u.stArr.uLen > 256u)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "req_ids exceeds max 256 items");
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dc_json_st *pstIt = pstArr->u.stArr.ppstItems[uIdx];
    if ((NULL == pstIt) || (DC_JSON_STR != pstIt->eType) || (0u == pstIt->u.stStr.uLen) ||
        (pstIt->u.stStr.uLen > 64u) || (DM_FALSE == dc_id_valid_entity(pstIt->u.stStr.pcData)))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS,
                        "req_ids[%zu] must be a valid entity ID (1..64B, e.g. SR-01)", uIdx);
    }
  }
  *ppstArrOut = pstArr;
  return DC_ERR_OK;
}

static dc_err_code_et dc__doc_validate_change_impact(dm_in const dc_json_st *pstArgs,
                                                     dm_out const dc_json_st **ppstObjOut,
                                                     dm_out dc_error_st *pstErr)
{
  static const char *const s_apcKeys[4] = {"modules", "code", "tcs", "compat"};
  const dc_json_st *pstObj = dc_json_obj_get(pstArgs, "change_impact");
  size_t uIdx = 0u;

  *ppstObjOut = NULL;
  if ((NULL == pstObj) || (DC_JSON_OBJ != pstObj->eType))
  {
    (void)dc_err_set(pstErr, DC_ERR_ARGS,
                     "doc.revise requires structured change_impact object");
    dc_err_hint(pstErr,
                "doc.revise after ARCHIVED requires "
                "change_impact={\"modules\":\"...\",\"code\":\"...\",\"tcs\":\"...\","
                "\"compat\":\"...|N/A\"}");
    return DC_ERR_ARGS;
  }
  for (uIdx = 0u; uIdx < 4u; uIdx++)
  {
    const dc_json_st *pstVal = dc_json_obj_get(pstObj, s_apcKeys[uIdx]);
    if ((NULL == pstVal) || (DC_JSON_STR != pstVal->eType) ||
        (0u == dc_utf8_trimmed_count(pstVal->u.stStr.pcData)) || (pstVal->u.stStr.uLen > 500u))
    {
      (void)dc_err_set(pstErr, DC_ERR_ARGS,
                       "change_impact.%s must be a non-empty string (<=500B)", s_apcKeys[uIdx]);
      dc_err_hint(pstErr,
                  "doc.revise after ARCHIVED requires "
                  "change_impact={\"modules\":\"...\",\"code\":\"...\",\"tcs\":\"...\","
                  "\"compat\":\"...|N/A\"}");
      return DC_ERR_ARGS;
    }
  }
  *ppstObjOut = pstObj;
  return DC_ERR_OK;
}

void dc__doc_state_init(dm_out dc__doc_state_st *pstS)
{
  memset(pstS, 0, sizeof(*pstS));
  dc_idx_init(&pstS->stDocIdx);
  dc_idx_init(&pstS->stThrIdx);
  dc_idx_init(&pstS->stArcIdx);
  return;
}

void dc__doc_state_free(dm_io dc__doc_state_st *pstS)
{
  size_t uIdx = 0u;
  size_t uR = 0u;

  for (uIdx = 0u; uIdx < pstS->uDocLen; uIdx++)
  {
    dc_mem_free(pstS->pstDocs[uIdx].pcDocId);
    dc_mem_free(pstS->pstDocs[uIdx].pcDocType);
    dc_mem_free(pstS->pstDocs[uIdx].pcRelPath);
    dc_mem_free(pstS->pstDocs[uIdx].pcTitle);
    dc_sv_free(&pstS->pstDocs[uIdx].stReqIds);
    dc_json_free(pstS->pstDocs[uIdx].pstLastChangeImpact);
  }
  dc_mem_free(pstS->pstDocs);
  dc_idx_free(&pstS->stDocIdx);
  for (uIdx = 0u; uIdx < pstS->uThrLen; uIdx++)
  {
    dc__thread_st *pstT = &pstS->pstThreads[uIdx];
    dc_mem_free(pstT->pcThreadId);
    dc_mem_free(pstT->pcDocId);
    dc_mem_free(pstT->pcQuote);
    dc_mem_free(pstT->pcPrefix);
    dc_mem_free(pstT->pcSuffix);
    dc_mem_free(pstT->pcDocHash);
    dc_mem_free(pstT->pcAnchorState);
    dc_mem_free(pstT->pcComment);
    dc_mem_free(pstT->pcAuthor);
    for (uR = 0u; uR < pstT->uReplyLen; uR++)
    {
      dc_mem_free(pstT->pstReplies[uR].pcAuthor);
      dc_mem_free(pstT->pstReplies[uR].pcComment);
    }
    dc_mem_free(pstT->pstReplies);
  }
  dc_mem_free(pstS->pstThreads);
  dc_idx_free(&pstS->stThrIdx);
  for (uIdx = 0u; uIdx < pstS->uArcLen; uIdx++)
  {
    dc_mem_free(pstS->pstArchives[uIdx].pcArchiveId);
    dc_mem_free(pstS->pstArchives[uIdx].pcDocId);
    dc_mem_free(pstS->pstArchives[uIdx].pcSha256);
    dc_mem_free(pstS->pstArchives[uIdx].pcSnapName);
    dc_mem_free(pstS->pstArchives[uIdx].pcNote);
    dc_mem_free(pstS->pstArchives[uIdx].pcActor);
  }
  dc_mem_free(pstS->pstArchives);
  dc_idx_free(&pstS->stArcIdx);
  memset(pstS, 0, sizeof(*pstS));
  return;
}

static void dc__fold_doc_meta(dm_io dc__doc_state_st *pstS, dm_in const dc_event_st *pstEv)
{
  const dc_json_st *pstD = pstEv->pstData;
  const char *pcId = dc_jget_str(pstD, "doc_id");
  uint32 u32Idx = 0u;

  if (NULL == pcId)
  {
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "doc_registered"))
  {
    if (DM_TRUE == dc_idx_find(&pstS->stDocIdx, pcId, &u32Idx))
    {
      return;
    }
    if (pstS->uDocLen >= pstS->uDocCap)
    {
      size_t uCap = (0u == pstS->uDocCap) ? 8u : (pstS->uDocCap * 2u);
      dc__doc_st *pstNew =
          (dc__doc_st *)dc_mem_realloc(pstS->pstDocs, uCap * sizeof(dc__doc_st), DC_MEM_TAG_DOC);
      if (NULL == pstNew)
      {
        return;
      }
      pstS->pstDocs = pstNew;
      pstS->uDocCap = uCap;
    }
    u32Idx = (uint32)pstS->uDocLen++;
    {
      dc__doc_st *pstDoc = &pstS->pstDocs[u32Idx];
      memset(pstDoc, 0, sizeof(*pstDoc));
      pstDoc->pcDocId = dc_strdup(pcId, DC_MEM_TAG_DOC);
      pstDoc->pcDocType = dc_strdup(dc_jget_str(pstD, "doc_type"), DC_MEM_TAG_DOC);
      pstDoc->pcRelPath = dc_strdup(dc_jget_str(pstD, "rel_path"), DC_MEM_TAG_DOC);
      pstDoc->pcTitle = dc_strdup(dc_jget_str(pstD, "title"), DC_MEM_TAG_DOC);
      pstDoc->i64Version = dc_jget_int(pstD, "version", 1);
      pstDoc->eLife = DC_DL_DRAFT;
      dc_sv_init(&pstDoc->stReqIds);
      dc__doc_copy_req_ids(&pstDoc->stReqIds, dc_json_obj_get(pstD, "req_ids"));
      pstDoc->pstLastChangeImpact = NULL;
      (void)dc_idx_upsert(&pstS->stDocIdx, pcId, u32Idx);
    }
  }
  else if (0 == strcmp(pstEv->pcKind, "doc_classified"))
  {
    if (DM_TRUE == dc_idx_find(&pstS->stDocIdx, pcId, &u32Idx))
    {
      dc_mem_free(pstS->pstDocs[u32Idx].pcDocType);
      pstS->pstDocs[u32Idx].pcDocType = dc_strdup(dc_jget_str(pstD, "doc_type"), DC_MEM_TAG_DOC);
    }
  }
  else if (0 == strcmp(pstEv->pcKind, "doc_lifecycle"))
  {
    dc__doc_life_et eL = DC_DL_DRAFT;
    if ((DM_TRUE == dc_idx_find(&pstS->stDocIdx, pcId, &u32Idx)) &&
        (DM_TRUE == dc__life_parse(dc_jget_str(pstD, "lifecycle"), &eL)))
    {
      pstS->pstDocs[u32Idx].eLife = eL;
    }
  }
  else if (0 == strcmp(pstEv->pcKind, "doc_revised"))
  {
    if (DM_TRUE == dc_idx_find(&pstS->stDocIdx, pcId, &u32Idx))
    {
      const dc_json_st *pstImp = dc_json_obj_get(pstD, "change_impact");
      const dc_json_st *pstReqs = dc_json_obj_get(pstD, "req_ids");
      pstS->pstDocs[u32Idx].i64Version =
          dc_jget_int(pstD, "version", pstS->pstDocs[u32Idx].i64Version + 1);
      pstS->pstDocs[u32Idx].eLife = DC_DL_DRAFT;
      if ((NULL != pstImp) && (DC_JSON_OBJ == pstImp->eType))
      {
        dc_json_free(pstS->pstDocs[u32Idx].pstLastChangeImpact);
        pstS->pstDocs[u32Idx].pstLastChangeImpact = dc_json_clone(pstImp);
      }
      if ((NULL != pstReqs) && (DC_JSON_ARR == pstReqs->eType))
      {
        dc__doc_copy_req_ids(&pstS->pstDocs[u32Idx].stReqIds, pstReqs);
      }
    }
  }
  return;
}

static void dc__fold_thread_status(dm_io dc__doc_state_st *pstS, dm_in const char *pcTid,
                                   dm_in const dc_event_st *pstEv)
{
  const dc_json_st *pstD = pstEv->pstData;
  const char *pcSt = dc_jget_str(pstD, "status");
  uint32 u32Idx = 0u;
  uint32 u32DocIdx = 0u;
  dc__thread_st *pstT = NULL;
  dc__thr_status_et eNew = DC_THR_OPEN;
  bool_t bWasOpen = DM_FALSE;
  bool_t bNowOpen = DM_FALSE;

  if ((DM_FALSE == dc__thr_status_parse(pcSt, &eNew)) ||
      (DM_FALSE == dc_idx_find(&pstS->stThrIdx, pcTid, &u32Idx)))
  {
    return;
  }
  pstT = &pstS->pstThreads[u32Idx];
  bWasOpen = (DC_THR_OPEN == pstT->eStatus) ? DM_TRUE : DM_FALSE;
  bNowOpen = (DC_THR_OPEN == eNew) ? DM_TRUE : DM_FALSE;
  pstT->eStatus = eNew;
  if (DC_THR_OPEN == eNew)
  {
    pstT->i64ResolvedAt = 0;
    pstT->i64VerifiedAt = 0;
  }
  else if (DC_THR_RESOLVED == eNew)
  {
    pstT->i64ResolvedAt = dc_jget_int(pstD, "resolved_at", pstEv->i64Ts);
    pstT->i64VerifiedAt = 0;
  }
  else if (DC_THR_VERIFIED == eNew)
  {
    pstT->i64VerifiedAt = dc_jget_int(pstD, "verified_at", pstEv->i64Ts);
  }
  if (bWasOpen == bNowOpen)
  {
    return;
  }
  if (DM_FALSE == dc_idx_find(&pstS->stDocIdx, pstT->pcDocId, &u32DocIdx))
  {
    return;
  }
  if ((DM_FALSE == bNowOpen) && (pstS->pstDocs[u32DocIdx].u32OpenThreads > 0u))
  {
    pstS->pstDocs[u32DocIdx].u32OpenThreads--;
  }
  else if (DM_TRUE == bNowOpen)
  {
    pstS->pstDocs[u32DocIdx].u32OpenThreads++;
  }
  return;
}

static void dc__fold_doc_thread(dm_io dc__doc_state_st *pstS, dm_in const dc_event_st *pstEv)
{
  const dc_json_st *pstD = pstEv->pstData;
  const char *pcTid = dc_jget_str(pstD, "thread_id");
  uint32 u32Idx = 0u;
  uint32 u32DocIdx = 0u;

  if (NULL == pcTid)
  {
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "thread_opened"))
  {
    const char *pcDocId = dc_jget_str(pstD, "doc_id");
    dc__thread_st *pstT = NULL;
    if ((NULL == pcDocId) || (DM_TRUE == dc_idx_find(&pstS->stThrIdx, pcTid, &u32Idx)))
    {
      return;
    }
    if (pstS->uThrLen >= pstS->uThrCap)
    {
      size_t uCap = (0u == pstS->uThrCap) ? 8u : (pstS->uThrCap * 2u);
      dc__thread_st *pstNew = (dc__thread_st *)dc_mem_realloc(
          pstS->pstThreads, uCap * sizeof(dc__thread_st), DC_MEM_TAG_DOC);
      if (NULL == pstNew)
      {
        return;
      }
      pstS->pstThreads = pstNew;
      pstS->uThrCap = uCap;
    }
    u32Idx = (uint32)pstS->uThrLen++;
    pstT = &pstS->pstThreads[u32Idx];
    memset(pstT, 0, sizeof(*pstT));
    pstT->pcThreadId = dc_strdup(pcTid, DC_MEM_TAG_DOC);
    pstT->pcDocId = dc_strdup(pcDocId, DC_MEM_TAG_DOC);
    pstT->pcQuote = dc_strdup(dc_jget_str(pstD, "quote"), DC_MEM_TAG_DOC);
    pstT->pcPrefix = dc_strdup_utf8_tail_trunc(dc_jget_str(pstD, "prefix"), DC_DOC_MAX_CTX_BYTES,
                                               DC_MEM_TAG_DOC);
    pstT->pcSuffix =
        dc_strdup_utf8_trunc(dc_jget_str(pstD, "suffix"), DC_DOC_MAX_CTX_BYTES, DC_MEM_TAG_DOC);
    pstT->i64OccIndex = dc_jget_int(pstD, "occurrence_index", 0);
    pstT->pcDocHash = dc_strdup(dc_jget_str(pstD, "doc_hash"), DC_MEM_TAG_DOC);
    {
      const char *pcASt = dc_jget_str(pstD, "anchor_state");
      pstT->pcAnchorState =
          dc_strdup(((NULL != pcASt) && ('\0' != pcASt[0])) ? pcASt : "ATTACHED", DC_MEM_TAG_DOC);
    }
    pstT->i64LineStart = dc_jget_int(pstD, "line_start", 1);
    pstT->i64LineEnd = dc_jget_int(pstD, "line_end", 1);
    pstT->pcComment = dc_strdup(dc_jget_str(pstD, "comment"), DC_MEM_TAG_DOC);
    pstT->pcAuthor = dc_strdup(pstEv->pcActor, DC_MEM_TAG_DOC);
    pstT->eStatus = DC_THR_OPEN;
    (void)dc_idx_upsert(&pstS->stThrIdx, pcTid, u32Idx);
    if (DM_TRUE == dc_idx_find(&pstS->stDocIdx, pcDocId, &u32DocIdx))
    {
      pstS->pstDocs[u32DocIdx].u32OpenThreads++;
    }
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "thread_replied"))
  {
    dc__thread_st *pstT = NULL;
    if (DM_FALSE == dc_idx_find(&pstS->stThrIdx, pcTid, &u32Idx))
    {
      return;
    }
    pstT = &pstS->pstThreads[u32Idx];
    if (pstT->uReplyLen >= pstT->uReplyCap)
    {
      size_t uCap = (0u == pstT->uReplyCap) ? 4u : (pstT->uReplyCap * 2u);
      dc__reply_st *pstNew = (dc__reply_st *)dc_mem_realloc(
          pstT->pstReplies, uCap * sizeof(dc__reply_st), DC_MEM_TAG_DOC);
      if (NULL == pstNew)
      {
        return;
      }
      pstT->pstReplies = pstNew;
      pstT->uReplyCap = uCap;
    }
    pstT->pstReplies[pstT->uReplyLen].pcAuthor = dc_strdup(pstEv->pcActor, DC_MEM_TAG_DOC);
    pstT->pstReplies[pstT->uReplyLen].pcComment =
        dc_strdup(dc_jget_str(pstD, "comment"), DC_MEM_TAG_DOC);
    pstT->pstReplies[pstT->uReplyLen].i64Ts = pstEv->i64Ts;
    pstT->uReplyLen++;
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "thread_status"))
  {
    dc__fold_thread_status(pstS, pcTid, pstEv);
    return;
  }
  if ((0 == strcmp(pstEv->pcKind, "anchor_rebound")) &&
      (DM_TRUE == dc_idx_find(&pstS->stThrIdx, pcTid, &u32Idx)))
  {
    dc__thread_st *pstT = &pstS->pstThreads[u32Idx];
    const char *pcPre = dc_jget_str(pstD, "prefix");
    const char *pcSuf = dc_jget_str(pstD, "suffix");
    const char *pcDh = dc_jget_str(pstD, "doc_hash");
    dc_mem_free(pstT->pcQuote);
    pstT->pcQuote = dc_strdup(dc_jget_str(pstD, "quote"), DC_MEM_TAG_DOC);
    pstT->i64LineStart = dc_jget_int(pstD, "line_start", pstT->i64LineStart);
    pstT->i64LineEnd = dc_jget_int(pstD, "line_end", pstT->i64LineEnd);
    if (NULL != pcPre)
    {
      dc_mem_free(pstT->pcPrefix);
      pstT->pcPrefix = dc_strdup_utf8_tail_trunc(pcPre, DC_DOC_MAX_CTX_BYTES, DC_MEM_TAG_DOC);
    }
    if (NULL != pcSuf)
    {
      dc_mem_free(pstT->pcSuffix);
      pstT->pcSuffix = dc_strdup_utf8_trunc(pcSuf, DC_DOC_MAX_CTX_BYTES, DC_MEM_TAG_DOC);
    }
    if (NULL != dc_json_obj_get(pstD, "occurrence_index"))
    {
      pstT->i64OccIndex = dc_jget_int(pstD, "occurrence_index", pstT->i64OccIndex);
    }
    if (NULL != pcDh)
    {
      dc_mem_free(pstT->pcDocHash);
      pstT->pcDocHash = dc_strdup(pcDh, DC_MEM_TAG_DOC);
    }
    dc_mem_free(pstT->pcAnchorState);
    pstT->pcAnchorState = dc_strdup("ATTACHED", DC_MEM_TAG_DOC);
  }
  return;
}

static void dc__fold_doc_archive(dm_io dc__doc_state_st *pstS, dm_in const dc_event_st *pstEv)
{
  const dc_json_st *pstD = pstEv->pstData;
  const char *pcAid = dc_jget_str(pstD, "archive_id");
  const char *pcDocId = dc_jget_str(pstD, "doc_id");
  uint32 u32Idx = 0u;

  if ((NULL == pcAid) || (NULL == pcDocId) ||
      (DM_TRUE == dc_idx_find(&pstS->stArcIdx, pcAid, &u32Idx)))
  {
    return;
  }
  if (pstS->uArcLen >= pstS->uArcCap)
  {
    size_t uCap = (0u == pstS->uArcCap) ? 8u : (pstS->uArcCap * 2u);
    dc__archive_st *pstNew = (dc__archive_st *)dc_mem_realloc(
        pstS->pstArchives, uCap * sizeof(dc__archive_st), DC_MEM_TAG_DOC);
    if (NULL == pstNew)
    {
      return;
    }
    pstS->pstArchives = pstNew;
    pstS->uArcCap = uCap;
  }
  u32Idx = (uint32)pstS->uArcLen++;
  {
    dc__archive_st *pstA = &pstS->pstArchives[u32Idx];
    memset(pstA, 0, sizeof(*pstA));
    pstA->pcArchiveId = dc_strdup(pcAid, DC_MEM_TAG_DOC);
    pstA->pcDocId = dc_strdup(pcDocId, DC_MEM_TAG_DOC);
    pstA->i64Version = dc_jget_int(pstD, "version", 1);
    pstA->pcSha256 = dc_strdup(dc_jget_str(pstD, "sha256"), DC_MEM_TAG_DOC);
    pstA->pcSnapName = dc_strdup(dc_jget_str(pstD, "snap_name"), DC_MEM_TAG_DOC);
    pstA->pcNote =
        dc_strdup_utf8_trunc(dc_jget_str(pstD, "note"), DC_DOC_MAX_NOTE_BYTES, DC_MEM_TAG_DOC);
    pstA->pcActor = dc_strdup(pstEv->pcActor, DC_MEM_TAG_DOC);
    pstA->i64Ts = pstEv->i64Ts;
    (void)dc_idx_upsert(&pstS->stArcIdx, pcAid, u32Idx);
  }
  if (DM_TRUE == dc_idx_find(&pstS->stDocIdx, pcDocId, &u32Idx))
  {
    pstS->pstDocs[u32Idx].eLife = DC_DL_ARCHIVED;
    pstS->pstDocs[u32Idx].u32ArchiveCount++;
  }
  return;
}

dc_err_code_et dc__doc_load(dm_in const char *pcStageDir, dm_out dc__doc_state_st *pstOut,
                            dm_out dc_error_st *pstErr)
{
  dc_sb_st stPath;
  dc_ledger_st stLedger;
  dc_err_code_et eRc = DC_ERR_OK;
  size_t uIdx = 0u;

  dc__doc_state_init(pstOut);
  dc_sb_init(&stPath);
  (void)dc_path_stage_file(pcStageDir, "doc.jsonl", &stPath);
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
    if (0 == strcmp(pstEv->pcKind, "doc_archived"))
    {
      dc__fold_doc_archive(pstOut, pstEv);
    }
    else if ((0 == strcmp(pstEv->pcKind, "thread_opened")) ||
             (0 == strcmp(pstEv->pcKind, "thread_replied")) ||
             (0 == strcmp(pstEv->pcKind, "thread_status")) ||
             (0 == strcmp(pstEv->pcKind, "anchor_rebound")))
    {
      dc__fold_doc_thread(pstOut, pstEv);
    }
    else
    {
      dc__fold_doc_meta(pstOut, pstEv);
    }
  }
  dc_ledger_free(&stLedger);
  return DC_ERR_OK;
}

dc_err_code_et dc_doc_stage_stats(dm_in const char *pcStageDir, dm_out uint32 *pu32DocsTotal,
                                  dm_out uint32 *pu32OpenThreads)
{
  dc__doc_state_st stS;
  dc_error_st stIgn;
  size_t uIdx = 0u;
  uint32 u32Open = 0u;

  *pu32DocsTotal = 0u;
  *pu32OpenThreads = 0u;
  dc_err_clear(&stIgn);
  if (DC_ERR_OK != dc__doc_load(pcStageDir, &stS, &stIgn))
  {
    return DC_ERR_OK;
  }
  *pu32DocsTotal = (uint32)stS.uDocLen;
  for (uIdx = 0u; uIdx < stS.uDocLen; uIdx++)
  {
    u32Open += stS.pstDocs[uIdx].u32OpenThreads;
  }
  *pu32OpenThreads = u32Open;
  dc__doc_state_free(&stS);
  return DC_ERR_OK;
}

dc_json_st *dc__doc_to_json(dm_in const dc__doc_st *pstD)
{
  dc_json_st *pstObj = dc_json_new_obj();
  const dc_jpack_field_st astF[] = {
      DC_JP_S("doc_id", pstD->pcDocId),
      DC_JP_S("doc_type", pstD->pcDocType),
      DC_JP_S("rel_path", pstD->pcRelPath),
      DC_JP_S("title", pstD->pcTitle),
      DC_JP_I("version", pstD->i64Version),
      DC_JP_S("lifecycle", dc__doc_life_str(pstD->eLife)),
      DC_JP_I("open_threads", (int64)pstD->u32OpenThreads),
      DC_JP_I("archives_count", (int64)pstD->u32ArchiveCount),
  };

  (void)dc_jpack(pstObj, astF, sizeof(astF) / sizeof(astF[0]));
  dc_jset_sv(pstObj, "req_ids", &pstD->stReqIds);
  if (NULL != pstD->pstLastChangeImpact)
  {
    (void)dc_json_obj_set(pstObj, "change_impact", dc_json_clone(pstD->pstLastChangeImpact));
  }
  return pstObj;
}

dc_json_st *dc__thread_to_json(dm_in const dc__thread_st *pstT)
{
  dc_json_st *pstObj = dc_json_new_obj();
  dc_json_st *pstReps = dc_json_new_arr();
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstT->uReplyLen; uIdx++)
  {
    dc_json_st *pstR = dc_json_new_obj();
    const dc_jpack_field_st astRf[] = {
        DC_JP_S("author", pstT->pstReplies[uIdx].pcAuthor),
        DC_JP_S("comment", pstT->pstReplies[uIdx].pcComment),
        DC_JP_I("ts", pstT->pstReplies[uIdx].i64Ts),
    };
    (void)dc_jpack(pstR, astRf, sizeof(astRf) / sizeof(astRf[0]));
    (void)dc_json_arr_push(pstReps, pstR);
  }
  {
    const dc_jpack_field_st astF[] = {
        DC_JP_S("thread_id", pstT->pcThreadId),
        DC_JP_S("doc_id", pstT->pcDocId),
        DC_JP_S("quote", pstT->pcQuote),
        DC_JP_S("prefix", (NULL != pstT->pcPrefix) ? pstT->pcPrefix : ""),
        DC_JP_S("suffix", (NULL != pstT->pcSuffix) ? pstT->pcSuffix : ""),
        DC_JP_I("occurrence_index", pstT->i64OccIndex),
        DC_JP_S("doc_hash", (NULL != pstT->pcDocHash) ? pstT->pcDocHash : ""),
        DC_JP_S("anchor_state", (NULL != pstT->pcAnchorState) ? pstT->pcAnchorState : "ATTACHED"),
        DC_JP_I("line_start", pstT->i64LineStart),
        DC_JP_I("line_end", pstT->i64LineEnd),
        DC_JP_S("comment", pstT->pcComment),
        DC_JP_S("author", pstT->pcAuthor),
        DC_JP_S("status", dc__thr_status_str(pstT->eStatus)),
        DC_JP_I("resolved_at", pstT->i64ResolvedAt),
        DC_JP_I("verified_at", pstT->i64VerifiedAt),
        DC_JP_J("replies", pstReps),
    };
    (void)dc_jpack(pstObj, astF, sizeof(astF) / sizeof(astF[0]));
  }
  return pstObj;
}

static dc_json_st *dc__archive_to_json(dm_in const dc__archive_st *pstA)
{
  dc_json_st *pstObj = dc_json_new_obj();
  const dc_jpack_field_st astF[] = {
      DC_JP_S("archive_id", pstA->pcArchiveId),
      DC_JP_S("doc_id", pstA->pcDocId),
      DC_JP_I("version", pstA->i64Version),
      DC_JP_S("sha256", pstA->pcSha256),
      DC_JP_S("snap_name", pstA->pcSnapName),
      DC_JP_S("note", (NULL != pstA->pcNote) ? pstA->pcNote : ""),
      DC_JP_S("actor", pstA->pcActor),
      DC_JP_I("ts", pstA->i64Ts),
  };

  (void)dc_jpack(pstObj, astF, sizeof(astF) / sizeof(astF[0]));
  return pstObj;
}

static dc_err_code_et dc__doc_reject_open_threads(dm_in const dc__doc_state_st *pstS,
                                                  dm_in const char *pcDocId,
                                                  dm_out dc_error_st *pstErr)
{
  dc_sb_st stIds;
  size_t uIdx = 0u;
  size_t uOpen = 0u;

  dc_sb_init(&stIds);
  for (uIdx = 0u; uIdx < pstS->uThrLen; uIdx++)
  {
    const dc__thread_st *pstT = &pstS->pstThreads[uIdx];
    if ((0 == strcmp(pstT->pcDocId, pcDocId)) && (DC_THR_OPEN == pstT->eStatus))
    {
      if (uOpen > 0u)
      {
        (void)dc_sb_append(&stIds, ", ");
      }
      (void)dc_sb_append(&stIds, pstT->pcThreadId);
      uOpen++;
    }
  }
  (void)dc_err_set(pstErr, DC_ERR_CONFLICT, "cannot archive doc '%s': %zu OPEN thread(s): [%s]",
                   pcDocId, uOpen, (NULL != stIds.pcData) ? stIds.pcData : "");
  dc_err_hint(pstErr, "resolve all OPEN threads before archiving: %s",
              (NULL != stIds.pcData) ? stIds.pcData : "");
  dc_sb_free(&stIds);
  return DC_ERR_CONFLICT;
}

/* ==========================================================================
 * 文档动作（共 13 项）
 * ========================================================================== */

static dc_err_code_et dc__doc_register(dm_in const dc_exec_ctx_st *pstExec,
                                       dm_in const dc_json_st *pstArgs,
                                       dm_in const dc_stage_info_st *pstStInfo,
                                       dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstArgs);
  const char *pcSid = dc_jget_str(pstArgs, "stage_id");
  const char *pcDocIdOpt = NULL;
  const char *pcType = NULL;
  const char *pcRel = NULL;
  const char *pcTitle = NULL;
  const dc_json_st *pstReqIds = NULL;
  const dc_jfield_spec_st astSp[] = {
      {"doc_id", DC_JF_OPT_STR, &pcDocIdOpt, 0u},
      {"doc_type", DC_JF_STR, &pcType, 1u},
      {"rel_path", DC_JF_STR, &pcRel, 1u},
      {"title", DC_JF_STR, &pcTitle, 1u},
  };
  dc_sb_st stLockPath;
  dc_sb_st stLogPath;
  dc_sb_st stDocId;
  dc_lock_guard_st stGuard;
  dc__doc_state_st stS;
  uint32 u32Dummy = 0u;
  dc_err_code_et eRc = dc_jextract(pstArgs, astSp, sizeof(astSp) / sizeof(astSp[0]), pstErr);

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_FALSE == dc_doc_type_valid(pcType))
  {
    (void)dc_err_set(pstErr, DC_ERR_ARGS, "invalid doc_type: %s", pcType);
    dc_err_hint(pstErr, "doc_type must be one of: SOW|PRD|HLD|LLD|ICD|STP|STR|RN|OTHER");
    return DC_ERR_ARGS;
  }
  eRc = dc__doc_validate_req_ids(pstArgs, &pstReqIds, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_FALSE == dc_id_valid_relpath(pcRel))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid rel_path (no absolute paths or '..')");
  }
  dc_sb_init(&stDocId);
  if ((NULL != pcDocIdOpt) && ('\0' != pcDocIdOpt[0]))
  {
    if (DM_FALSE == dc_id_valid_entity(pcDocIdOpt))
    {
      dc_sb_free(&stDocId);
      return dc_err_set(pstErr, DC_ERR_ARGS, "invalid doc_id");
    }
    (void)dc_sb_append(&stDocId, pcDocIdOpt);
  }
  else
  {
    (void)dc_gen_id("DOC", pstExec->pstCtx->acDevice, &stDocId);
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stLogPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, ".lock", &stLockPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, "doc.jsonl", &stLogPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__doc_load(pstStInfo->stStageDir.pcData, &stS, pstErr);
    if (DC_ERR_OK == eRc)
    {
      if (DM_TRUE == dc_idx_find(&stS.stDocIdx, stDocId.pcData, &u32Dummy))
      {
        eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "doc already exists: %s", stDocId.pcData);
      }
      else
      {
        dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pcProj, pcSid,
                                "doc_registered"};
        dc_json_st *pstData = dc_json_new_obj();
        const dc_jpack_field_st astD[] = {
            DC_JP_S("doc_id", stDocId.pcData),
            DC_JP_S("doc_type", pcType),
            DC_JP_S("rel_path", pcRel),
            DC_JP_S("title", pcTitle),
            DC_JP_I("version", 1),
            DC_JP_S("lifecycle", "DRAFT"),
            DC_JP_J("req_ids",
                    (NULL != pstReqIds) ? dc_json_clone(pstReqIds) : dc_json_new_arr()),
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
      dc__doc_state_free(&stS);
    }
    dc_lock_release(&stGuard);
  }
  dc_sb_free(&stLockPath);
  dc_sb_free(&stLogPath);
  dc_sb_free(&stDocId);
  return eRc;
}

typedef struct
{
  const dc_exec_ctx_st *pstExec;
  const char *pcAction;
  const dc_json_st *pstArgs;
  const dc_stage_info_st *pstStInfo;
} dc__doc_call_st;

static dc_err_code_et dc__doc_build_meta_ev(dm_in const dc__doc_call_st *pstC,
                                            dm_in const dc__doc_st *pstDoc,
                                            dm_out const char **ppcKind, dm_io dc_json_st *pstData,
                                            dm_out dc_error_st *pstErr)
{
  const char *pcDocId = pstDoc->pcDocId;

  if (0 == strcmp(pstC->pcAction, "doc.classify"))
  {
    const char *pcType = dc_jget_str(pstC->pstArgs, "doc_type");
    if ((NULL == pcType) || (0u == dc_utf8_trimmed_count(pcType)))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "missing doc_type");
    }
    if (DM_FALSE == dc_doc_type_valid(pcType))
    {
      (void)dc_err_set(pstErr, DC_ERR_ARGS, "invalid doc_type: %s", pcType);
      dc_err_hint(pstErr, "doc_type must be one of: SOW|PRD|HLD|LLD|ICD|STP|STR|RN|OTHER");
      return DC_ERR_ARGS;
    }
    if (DC_DL_ARCHIVED == pstDoc->eLife)
    {
      return dc_err_set(pstErr, DC_ERR_CONFLICT, "archived doc is read-only: %s", pcDocId);
    }
    *ppcKind = "doc_classified";
    dc_jset_str(pstData, "doc_id", pcDocId);
    dc_jset_str(pstData, "doc_type", pcType);
    return DC_ERR_OK;
  }
  if (0 == strcmp(pstC->pcAction, "doc.lifecycle"))
  {
    const char *pcLife = dc_jget_str(pstC->pstArgs, "lifecycle");
    dc__doc_life_et eNext = DC_DL_DRAFT;
    if (DM_FALSE == dc__life_parse(pcLife, &eNext))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "invalid lifecycle: %s",
                        (NULL != pcLife) ? pcLife : "");
    }
    if (DC_DL_ARCHIVED == eNext)
    {
      return dc_err_set(pstErr, DC_ERR_CONFLICT, "use doc.archive to enter ARCHIVED");
    }
    if (DC_DL_ARCHIVED == pstDoc->eLife)
    {
      return dc_err_set(pstErr, DC_ERR_CONFLICT, "archived doc requires doc.revise");
    }
    if ((DC_DL_DRAFT == pstDoc->eLife) && (DC_DL_IN_REVIEW != eNext))
    {
      return dc_err_set(pstErr, DC_ERR_CONFLICT, "DRAFT can only transition to IN_REVIEW");
    }
    if ((DC_DL_IN_REVIEW == pstDoc->eLife) && (DC_DL_APPROVED != eNext) && (DC_DL_DRAFT != eNext))
    {
      return dc_err_set(pstErr, DC_ERR_CONFLICT,
                        "IN_REVIEW can only transition to APPROVED or DRAFT");
    }
    if ((DC_DL_APPROVED == pstDoc->eLife) && (DC_DL_IN_REVIEW != eNext))
    {
      return dc_err_set(pstErr, DC_ERR_CONFLICT,
                        "APPROVED can only return to IN_REVIEW or call doc.archive");
    }
    *ppcKind = "doc_lifecycle";
    dc_jset_str(pstData, "doc_id", pcDocId);
    dc_jset_str(pstData, "lifecycle", dc__doc_life_str(eNext));
    return DC_ERR_OK;
  }
  if (DC_DL_ARCHIVED != pstDoc->eLife)
  {
    return dc_err_set(pstErr, DC_ERR_CONFLICT, "only ARCHIVED doc can be revised: %s", pcDocId);
  }
  {
    const dc_json_st *pstImpact = NULL;
    const dc_json_st *pstReqIds = NULL;
    dc_err_code_et eImpRc = dc__doc_validate_change_impact(pstC->pstArgs, &pstImpact, pstErr);
    if (DC_ERR_OK != eImpRc)
    {
      return eImpRc;
    }
    eImpRc = dc__doc_validate_req_ids(pstC->pstArgs, &pstReqIds, pstErr);
    if (DC_ERR_OK != eImpRc)
    {
      return eImpRc;
    }
    *ppcKind = "doc_revised";
    dc_jset_str(pstData, "doc_id", pcDocId);
    dc_jset_int(pstData, "version", pstDoc->i64Version + 1);
    dc_jset_str(pstData, "lifecycle", "DRAFT");
    (void)dc_json_obj_set(pstData, "change_impact", dc_json_clone(pstImpact));
    if (NULL != pstReqIds)
    {
      (void)dc_json_obj_set(pstData, "req_ids", dc_json_clone(pstReqIds));
    }
  }
  return DC_ERR_OK;
}

static dc_err_code_et dc__doc_mutate_meta(dm_in const dc__doc_call_st *pstC,
                                          dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstC->pstArgs);
  const char *pcSid = dc_jget_str(pstC->pstArgs, "stage_id");
  const char *pcDocId = dc_jget_str(pstC->pstArgs, "doc_id");
  dc_sb_st stLockPath;
  dc_sb_st stLogPath;
  dc_lock_guard_st stGuard;
  dc__doc_state_st stS;
  dc_json_st *pstData = NULL;
  const char *pcKind = NULL;
  uint32 u32Idx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pcDocId) || ('\0' == pcDocId[0]))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "missing doc_id");
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stLogPath);
  (void)dc_path_stage_file(pstC->pstStInfo->stStageDir.pcData, ".lock", &stLockPath);
  (void)dc_path_stage_file(pstC->pstStInfo->stStageDir.pcData, "doc.jsonl", &stLogPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stLockPath);
    dc_sb_free(&stLogPath);
    return eRc;
  }
  eRc = dc__doc_load(pstC->pstStInfo->stStageDir.pcData, &stS, pstErr);
  if (DC_ERR_OK == eRc)
  {
    if (DM_FALSE == dc_idx_find(&stS.stDocIdx, pcDocId, &u32Idx))
    {
      eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "doc not found: %s", pcDocId);
    }
    else
    {
      pstData = dc_json_new_obj();
      eRc = dc__doc_build_meta_ev(pstC, &stS.pstDocs[u32Idx], &pcKind, pstData, pstErr);
      if (DC_ERR_OK == eRc)
      {
        dc_ev_meta_st stMeta = {pstC->pstExec->pstCtx->acDevice, pstC->pstExec->pcActor, pcProj,
                                pcSid, pcKind};
        eRc = dc_store_append(stLogPath.pcData, &stMeta, pstData, &stS.u64LastSeq, pstErr);
      }
      if (DC_ERR_OK == eRc)
      {
        *ppstOut = pstData;
      }
      else
      {
        dc_json_free(pstData);
      }
    }
    dc__doc_state_free(&stS);
  }
  dc_lock_release(&stGuard);
  dc_sb_free(&stLockPath);
  dc_sb_free(&stLogPath);
  return eRc;
}

static dc_err_code_et dc__doc_thread_open(dm_in const dc_exec_ctx_st *pstExec,
                                          dm_in const dc_json_st *pstArgs,
                                          dm_in const dc_stage_info_st *pstStInfo,
                                          dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstArgs);
  const char *pcSid = dc_jget_str(pstArgs, "stage_id");
  const char *pcDocId = NULL;
  const char *pcTidOpt = NULL;
  const char *pcQuote = NULL;
  const char *pcComment = NULL;
  int64 i64Start = 0;
  int64 i64End = 0;
  const dc_jfield_spec_st astSp[] = {
      {"doc_id", DC_JF_STR, &pcDocId, 1u},  {"thread_id", DC_JF_OPT_STR, &pcTidOpt, 0u},
      {"quote", DC_JF_STR, &pcQuote, 1u},   {"line_start", DC_JF_INT, &i64Start, 0u},
      {"line_end", DC_JF_INT, &i64End, 0u}, {"comment", DC_JF_STR, &pcComment, 1u},
  };
  dc_sb_st stLockPath;
  dc_sb_st stLogPath;
  dc_sb_st stTid;
  dc_lock_guard_st stGuard;
  dc__doc_state_st stS;
  uint32 u32DocIdx = 0u;
  uint32 u32Dummy = 0u;
  dc_err_code_et eRc = dc_jextract(pstArgs, astSp, sizeof(astSp) / sizeof(astSp[0]), pstErr);

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((i64Start < 1) || (i64End < i64Start))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid line_start/line_end range");
  }
  dc_sb_init(&stTid);
  if ((NULL != pcTidOpt) && ('\0' != pcTidOpt[0]))
  {
    if (DM_FALSE == dc_id_valid_entity(pcTidOpt))
    {
      dc_sb_free(&stTid);
      return dc_err_set(pstErr, DC_ERR_ARGS, "invalid thread_id");
    }
    (void)dc_sb_append(&stTid, pcTidOpt);
  }
  else
  {
    (void)dc_gen_id("THR", pstExec->pstCtx->acDevice, &stTid);
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stLogPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, ".lock", &stLockPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, "doc.jsonl", &stLogPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__doc_load(pstStInfo->stStageDir.pcData, &stS, pstErr);
    if (DC_ERR_OK == eRc)
    {
      if (DM_FALSE == dc_idx_find(&stS.stDocIdx, pcDocId, &u32DocIdx))
      {
        eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "doc not found: %s", pcDocId);
      }
      else if (DC_DL_ARCHIVED == stS.pstDocs[u32DocIdx].eLife)
      {
        eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "archived doc is read-only: %s", pcDocId);
      }
      else if (DM_TRUE == dc_idx_find(&stS.stThrIdx, stTid.pcData, &u32Dummy))
      {
        eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "thread already exists: %s", stTid.pcData);
      }
      else
      {
        dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pcProj, pcSid,
                                "thread_opened"};
        dc_json_st *pstData = dc_json_new_obj();
        char *pcPre = dc_strdup_utf8_tail_trunc(dc_jget_str(pstArgs, "prefix"),
                                                DC_DOC_MAX_CTX_BYTES, DC_MEM_TAG_DOC);
        char *pcSuf = dc_strdup_utf8_trunc(dc_jget_str(pstArgs, "suffix"), DC_DOC_MAX_CTX_BYTES,
                                           DC_MEM_TAG_DOC);
        const char *pcDh = dc_jget_str(pstArgs, "doc_hash");
        int64 i64Occ = dc_jget_int(pstArgs, "occurrence_index", 0);
        const dc_jpack_field_st astD[] = {
            DC_JP_S("thread_id", stTid.pcData),
            DC_JP_S("doc_id", pcDocId),
            DC_JP_S("quote", pcQuote),
            DC_JP_S("prefix", (NULL != pcPre) ? pcPre : ""),
            DC_JP_S("suffix", (NULL != pcSuf) ? pcSuf : ""),
            DC_JP_I("occurrence_index", (i64Occ >= 0) ? i64Occ : 0),
            DC_JP_S("doc_hash", (NULL != pcDh) ? pcDh : ""),
            DC_JP_S("anchor_state", "ATTACHED"),
            DC_JP_I("line_start", i64Start),
            DC_JP_I("line_end", i64End),
            DC_JP_S("comment", pcComment),
            DC_JP_S("status", "OPEN"),
        };
        (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
        dc_mem_free(pcPre);
        dc_mem_free(pcSuf);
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
      dc__doc_state_free(&stS);
    }
    dc_lock_release(&stGuard);
  }
  dc_sb_free(&stLockPath);
  dc_sb_free(&stLogPath);
  dc_sb_free(&stTid);
  return eRc;
}

static dc_err_code_et dc__doc_build_thr_ev(dm_in const dc__doc_call_st *pstC,
                                           dm_in const char *pcTid, dm_out const char **ppcKind,
                                           dm_io dc_json_st *pstData, dm_out dc_error_st *pstErr)
{
  if (0 == strcmp(pstC->pcAction, "doc.thread_reply"))
  {
    const char *pcComment = dc_jget_str(pstC->pstArgs, "comment");
    if ((NULL == pcComment) || (0u == dc_utf8_trimmed_count(pcComment)))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "missing reply comment");
    }
    *ppcKind = "thread_replied";
    dc_jset_str(pstData, "thread_id", pcTid);
    dc_jset_str(pstData, "comment", pcComment);
    return DC_ERR_OK;
  }
  if (0 == strcmp(pstC->pcAction, "doc.thread_status"))
  {
    const char *pcSt = dc_jget_str(pstC->pstArgs, "status");
    dc__thr_status_et eNew = DC_THR_OPEN;
    int64 i64Now = dc_plat_now_ms();
    if (DM_FALSE == dc__thr_status_parse(pcSt, &eNew))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "thread status must be OPEN, RESOLVED or VERIFIED");
    }
    *ppcKind = "thread_status";
    dc_jset_str(pstData, "thread_id", pcTid);
    dc_jset_str(pstData, "status", dc__thr_status_str(eNew));
    if (DC_THR_RESOLVED == eNew)
    {
      dc_jset_int(pstData, "resolved_at", i64Now);
    }
    else if (DC_THR_VERIFIED == eNew)
    {
      dc_jset_int(pstData, "verified_at", i64Now);
    }
    return DC_ERR_OK;
  }
  {
    const char *pcQuote = NULL;
    const char *pcPreArg = dc_jget_str(pstC->pstArgs, "prefix");
    const char *pcSufArg = dc_jget_str(pstC->pstArgs, "suffix");
    const char *pcDhArg = dc_jget_str(pstC->pstArgs, "doc_hash");
    int64 i64Start = 0;
    int64 i64End = 0;
    const dc_jfield_spec_st astSp[] = {
        {"quote", DC_JF_STR, &pcQuote, 1u},
        {"line_start", DC_JF_INT, &i64Start, 0u},
        {"line_end", DC_JF_INT, &i64End, 0u},
    };
    dc_err_code_et eRc =
        dc_jextract(pstC->pstArgs, astSp, sizeof(astSp) / sizeof(astSp[0]), pstErr);
    if (DC_ERR_OK != eRc)
    {
      return eRc;
    }
    if ((i64Start < 1) || (i64End < i64Start))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "invalid line_start/line_end range");
    }
    *ppcKind = "anchor_rebound";
    dc_jset_str(pstData, "thread_id", pcTid);
    dc_jset_str(pstData, "quote", pcQuote);
    dc_jset_int(pstData, "line_start", i64Start);
    dc_jset_int(pstData, "line_end", i64End);
    dc_jset_str(pstData, "anchor_state", "ATTACHED");
    if (NULL != pcPreArg)
    {
      char *pcPre = dc_strdup_utf8_tail_trunc(pcPreArg, DC_DOC_MAX_CTX_BYTES, DC_MEM_TAG_DOC);
      dc_jset_str(pstData, "prefix", (NULL != pcPre) ? pcPre : "");
      dc_mem_free(pcPre);
    }
    if (NULL != pcSufArg)
    {
      char *pcSuf = dc_strdup_utf8_trunc(pcSufArg, DC_DOC_MAX_CTX_BYTES, DC_MEM_TAG_DOC);
      dc_jset_str(pstData, "suffix", (NULL != pcSuf) ? pcSuf : "");
      dc_mem_free(pcSuf);
    }
    if (NULL != dc_json_obj_get(pstC->pstArgs, "occurrence_index"))
    {
      dc_jset_int(pstData, "occurrence_index", dc_jget_int(pstC->pstArgs, "occurrence_index", 0));
    }
    if (NULL != pcDhArg)
    {
      dc_jset_str(pstData, "doc_hash", pcDhArg);
    }
    return DC_ERR_OK;
  }
}

static dc_err_code_et dc__doc_thread_mutate(dm_in const dc__doc_call_st *pstC,
                                            dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstC->pstArgs);
  const char *pcSid = dc_jget_str(pstC->pstArgs, "stage_id");
  const char *pcTid = dc_jget_str(pstC->pstArgs, "thread_id");
  dc_sb_st stLockPath;
  dc_sb_st stLogPath;
  dc_lock_guard_st stGuard;
  dc__doc_state_st stS;
  uint32 u32TIdx = 0u;
  uint32 u32DIdx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pcTid) || ('\0' == pcTid[0]))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "missing thread_id");
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stLogPath);
  (void)dc_path_stage_file(pstC->pstStInfo->stStageDir.pcData, ".lock", &stLockPath);
  (void)dc_path_stage_file(pstC->pstStInfo->stStageDir.pcData, "doc.jsonl", &stLogPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stLockPath);
    dc_sb_free(&stLogPath);
    return eRc;
  }
  eRc = dc__doc_load(pstC->pstStInfo->stStageDir.pcData, &stS, pstErr);
  if (DC_ERR_OK == eRc)
  {
    if (DM_FALSE == dc_idx_find(&stS.stThrIdx, pcTid, &u32TIdx))
    {
      eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "thread not found: %s", pcTid);
    }
    else if ((DM_TRUE == dc_idx_find(&stS.stDocIdx, stS.pstThreads[u32TIdx].pcDocId, &u32DIdx)) &&
             (DC_DL_ARCHIVED == stS.pstDocs[u32DIdx].eLife))
    {
      eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "archived doc threads are read-only");
    }
    else
    {
      dc_json_st *pstData = dc_json_new_obj();
      const char *pcKind = NULL;
      eRc = dc__doc_build_thr_ev(pstC, pcTid, &pcKind, pstData, pstErr);
      if (DC_ERR_OK == eRc)
      {
        dc_ev_meta_st stMeta = {pstC->pstExec->pstCtx->acDevice, pstC->pstExec->pcActor, pcProj,
                                pcSid, pcKind};
        eRc = dc_store_append(stLogPath.pcData, &stMeta, pstData, &stS.u64LastSeq, pstErr);
      }
      if (DC_ERR_OK == eRc)
      {
        *ppstOut = pstData;
      }
      else
      {
        dc_json_free(pstData);
      }
    }
    dc__doc_state_free(&stS);
  }
  dc_lock_release(&stGuard);
  dc_sb_free(&stLockPath);
  dc_sb_free(&stLogPath);
  return eRc;
}

static dc_err_code_et dc__doc_resolve_src(dm_in const dc_json_st *pstArgs,
                                          dm_in const dc_stage_info_st *pstStInfo,
                                          dm_in const char *pcRelPath, dm_out dc_sb_st *pstOutPath,
                                          dm_out dc_error_st *pstErr)
{
  const char *pcSrcOpt = dc_jget_str(pstArgs, "source_path");

  dc_sb_clear(pstOutPath);
  if ((NULL != pcSrcOpt) && ('\0' != pcSrcOpt[0]))
  {
    return dc_sb_append(pstOutPath, pcSrcOpt);
  }
  if ((NULL != pstStInfo->stRepoRoot.pcData) && ('\0' != pstStInfo->stRepoRoot.pcData[0]))
  {
    return dc_plat_path_join(pstOutPath, pstStInfo->stRepoRoot.pcData, pcRelPath);
  }
  return dc_err_set(pstErr, DC_ERR_ARGS, "source_path or project repo_root required for archive");
}

typedef struct
{
  const dc_exec_ctx_st *pstExec;
  const dc_json_st *pstArgs;
  const dc_stage_info_st *pstStInfo;
  const char *pcDocId;
  const char *pcSha65;
  const char *pcFileBuf;
  size_t uFileLen;
} dc__arc_commit_st;

static dc_err_code_et dc__doc_write_archive_locked(dm_in const dc__arc_commit_st *pstA,
                                                   dm_io dc__doc_state_st *pstS, dm_in int64 i64Ver,
                                                   dm_out dc_json_st **ppstOut,
                                                   dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstA->pstArgs);
  const char *pcSid = dc_jget_str(pstA->pstArgs, "stage_id");
  dc_sb_st stLogPath;
  dc_sb_st stArcDir;
  dc_sb_st stSnapName;
  dc_sb_st stSnapPath;
  dc_sb_st stArcId;
  dc_json_st *pstData = NULL;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_init(&stLogPath);
  dc_sb_init(&stArcDir);
  dc_sb_init(&stSnapName);
  dc_sb_init(&stSnapPath);
  dc_sb_init(&stArcId);
  (void)dc_path_stage_file(pstA->pstStInfo->stStageDir.pcData, "doc.jsonl", &stLogPath);
  (void)dc_path_stage_file(pstA->pstStInfo->stStageDir.pcData, "archives", &stArcDir);
  (void)dc_sb_appendf(&stSnapName, "%s-v%lld-%.12s.md", pstA->pcDocId, (long long)i64Ver,
                      pstA->pcSha65);
  (void)dc_plat_path_join(&stSnapPath, stArcDir.pcData, stSnapName.pcData);
  if (DM_TRUE == dc_plat_path_exists(stSnapPath.pcData))
  {
    eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "archive snapshot already exists: %s",
                     stSnapName.pcData);
    goto done;
  }
  (void)dm_fs_mkdir_p(stArcDir.pcData, 0755);
  if (DM_OK != dm_fs_write_atomic(stSnapPath.pcData, pstA->pcFileBuf, pstA->uFileLen, 0644))
  {
    eRc = dc_err_set(pstErr, DC_ERR_IO, "failed to write archive snapshot");
    goto done;
  }
  (void)dc_gen_id("ARC", pstA->pstExec->pstCtx->acDevice, &stArcId);
  pstData = dc_json_new_obj();
  {
    char *pcNote = dc_strdup_utf8_trunc(dc_jget_str(pstA->pstArgs, "note"), DC_DOC_MAX_NOTE_BYTES,
                                        DC_MEM_TAG_DOC);
    const dc_jpack_field_st astD[] = {
        DC_JP_S("archive_id", stArcId.pcData),
        DC_JP_S("doc_id", pstA->pcDocId),
        DC_JP_I("version", i64Ver),
        DC_JP_S("sha256", pstA->pcSha65),
        DC_JP_S("snap_name", stSnapName.pcData),
        DC_JP_S("note", (NULL != pcNote) ? pcNote : ""),
    };
    dc_ev_meta_st stMeta = {pstA->pstExec->pstCtx->acDevice, pstA->pstExec->pcActor, pcProj, pcSid,
                            "doc_archived"};
    (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
    dc_mem_free(pcNote);
    eRc = dc_store_append(stLogPath.pcData, &stMeta, pstData, &pstS->u64LastSeq, pstErr);
  }
  if (DC_ERR_OK == eRc)
  {
    *ppstOut = pstData;
  }
  else
  {
    dc_json_free(pstData);
  }
done:
  dc_sb_free(&stLogPath);
  dc_sb_free(&stArcDir);
  dc_sb_free(&stSnapName);
  dc_sb_free(&stSnapPath);
  dc_sb_free(&stArcId);
  return eRc;
}

static dc_err_code_et dc__doc_archive_commit(dm_in const dc__arc_commit_st *pstA,
                                             dm_out dc_json_st **ppstOut,
                                             dm_out dc_error_st *pstErr)
{
  dc_sb_st stLockPath;
  dc_lock_guard_st stGuard;
  dc__doc_state_st stS;
  uint32 u32Idx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_init(&stLockPath);
  (void)dc_path_stage_file(pstA->pstStInfo->stStageDir.pcData, ".lock", &stLockPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  dc_sb_free(&stLockPath);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dc__doc_load(pstA->pstStInfo->stStageDir.pcData, &stS, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_lock_release(&stGuard);
    return eRc;
  }
  if (DM_FALSE == dc_idx_find(&stS.stDocIdx, pstA->pcDocId, &u32Idx))
  {
    eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "doc not found: %s", pstA->pcDocId);
  }
  else if (stS.pstDocs[u32Idx].u32OpenThreads > 0u)
  {
    eRc = dc__doc_reject_open_threads(&stS, pstA->pcDocId, pstErr);
  }
  else if (DC_DL_APPROVED != stS.pstDocs[u32Idx].eLife)
  {
    eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "doc '%s' is not APPROVED", pstA->pcDocId);
  }
  else
  {
    eRc = dc__doc_write_archive_locked(pstA, &stS, stS.pstDocs[u32Idx].i64Version, ppstOut, pstErr);
  }
  dc__doc_state_free(&stS);
  dc_lock_release(&stGuard);
  return eRc;
}

static dc_err_code_et dc__doc_archive(dm_in const dc_exec_ctx_st *pstExec,
                                      dm_in const dc_json_st *pstArgs,
                                      dm_in const dc_stage_info_st *pstStInfo,
                                      dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcDocId = dc_jget_str(pstArgs, "doc_id");
  dc__doc_state_st stPre;
  dc_sb_st stSrcPath;
  char acSha65[65];
  char *pcFileBuf = NULL;
  size_t uFileLen = 0u;
  uint32 u32Idx = 0u;
  dc__arc_commit_st stCommit;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pcDocId) || ('\0' == pcDocId[0]))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "missing doc_id");
  }
  /* 锁外预检 + 文件读取与 dm_sha256_file 计算 */
  eRc = dc__doc_load(pstStInfo->stStageDir.pcData, &stPre, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_FALSE == dc_idx_find(&stPre.stDocIdx, pcDocId, &u32Idx))
  {
    dc__doc_state_free(&stPre);
    return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "doc not found: %s", pcDocId);
  }
  if (stPre.pstDocs[u32Idx].u32OpenThreads > 0u)
  {
    eRc = dc__doc_reject_open_threads(&stPre, pcDocId, pstErr);
    dc__doc_state_free(&stPre);
    return eRc;
  }
  if (DC_DL_APPROVED != stPre.pstDocs[u32Idx].eLife)
  {
    eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "doc '%s' must be APPROVED before archive (now %s)",
                     pcDocId, dc__doc_life_str(stPre.pstDocs[u32Idx].eLife));
    dc__doc_state_free(&stPre);
    return eRc;
  }
  dc_sb_init(&stSrcPath);
  eRc =
      dc__doc_resolve_src(pstArgs, pstStInfo, stPre.pstDocs[u32Idx].pcRelPath, &stSrcPath, pstErr);
  dc__doc_state_free(&stPre);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stSrcPath);
    return eRc;
  }
  if ((DM_FALSE == dc_plat_path_is_file(stSrcPath.pcData)) ||
      (DM_OK !=
       dm_fs_read_file(stSrcPath.pcData, (size_t)16u * 1024u * 1024u, &pcFileBuf, &uFileLen)))
  {
    dc_sb_free(&stSrcPath);
    return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "archive source file not readable (<= 16 MiB): %s",
                      (NULL != stSrcPath.pcData) ? stSrcPath.pcData : "");
  }
  if (DC_ERR_OK != dc_plat_sha256_buf_hex(pcFileBuf, uFileLen, acSha65))
  {
    dm_free(pcFileBuf);
    dc_sb_free(&stSrcPath);
    return dc_err_set(pstErr, DC_ERR_IO, "failed to compute archive sha256");
  }
  dc_sb_free(&stSrcPath);
  stCommit.pstExec = pstExec;
  stCommit.pstArgs = pstArgs;
  stCommit.pstStInfo = pstStInfo;
  stCommit.pcDocId = pcDocId;
  stCommit.pcSha65 = acSha65;
  stCommit.pcFileBuf = pcFileBuf;
  stCommit.uFileLen = uFileLen;
  eRc = dc__doc_archive_commit(&stCommit, ppstOut, pstErr);
  dm_free(pcFileBuf);
  return eRc;
}

static dc_err_code_et dc__doc_query(dm_in const char *pcAction, dm_in const dc_json_st *pstArgs,
                                    dm_in const dc_stage_info_st *pstStInfo,
                                    dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  dc__doc_state_st stS;
  dc_err_code_et eRc = dc__doc_load(pstStInfo->stStageDir.pcData, &stS, pstErr);
  size_t uIdx = 0u;

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (0 == strcmp(pcAction, "doc.list"))
  {
    dc_json_st *pstOut = dc_json_new_obj();
    dc_json_st *pstArr = dc_json_new_arr();
    for (uIdx = 0u; uIdx < stS.uDocLen; uIdx++)
    {
      (void)dc_json_arr_push(pstArr, dc__doc_to_json(&stS.pstDocs[uIdx]));
    }
    (void)dc_json_obj_set(pstOut, "docs", pstArr);
    *ppstOut = pstOut;
  }
  else if (0 == strcmp(pcAction, "doc.get"))
  {
    const char *pcDocId = dc_jget_str(pstArgs, "doc_id");
    uint32 u32Idx = 0u;
    if ((NULL == pcDocId) || (DM_FALSE == dc_idx_find(&stS.stDocIdx, pcDocId, &u32Idx)))
    {
      eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "doc not found: %s",
                       (NULL != pcDocId) ? pcDocId : "");
    }
    else
    {
      dc_json_st *pstOut = dc__doc_to_json(&stS.pstDocs[u32Idx]);
      dc_json_st *pstThrs = dc_json_new_arr();
      dc_json_st *pstArcs = dc_json_new_arr();
      for (uIdx = 0u; uIdx < stS.uThrLen; uIdx++)
      {
        if (0 == strcmp(stS.pstThreads[uIdx].pcDocId, pcDocId))
        {
          (void)dc_json_arr_push(pstThrs, dc__thread_to_json(&stS.pstThreads[uIdx]));
        }
      }
      for (uIdx = 0u; uIdx < stS.uArcLen; uIdx++)
      {
        if (0 == strcmp(stS.pstArchives[uIdx].pcDocId, pcDocId))
        {
          (void)dc_json_arr_push(pstArcs, dc__archive_to_json(&stS.pstArchives[uIdx]));
        }
      }
      (void)dc_json_obj_set(pstOut, "threads", pstThrs);
      (void)dc_json_obj_set(pstOut, "archives", pstArcs);
      *ppstOut = pstOut;
    }
  }
  else if (0 == strcmp(pcAction, "doc.thread_list"))
  {
    const char *pcDocId = dc_jget_str(pstArgs, "doc_id");
    const char *pcSt = dc_jget_str(pstArgs, "status");
    dc_json_st *pstOut = dc_json_new_obj();
    dc_json_st *pstArr = dc_json_new_arr();
    for (uIdx = 0u; uIdx < stS.uThrLen; uIdx++)
    {
      const dc__thread_st *pstT = &stS.pstThreads[uIdx];
      const char *pcCur = dc__thr_status_str(pstT->eStatus);
      if ((NULL != pcDocId) && ('\0' != pcDocId[0]) && (0 != strcmp(pstT->pcDocId, pcDocId)))
      {
        continue;
      }
      if ((NULL != pcSt) && ('\0' != pcSt[0]) && (0 != strcmp(pcCur, pcSt)))
      {
        continue;
      }
      (void)dc_json_arr_push(pstArr, dc__thread_to_json(pstT));
    }
    (void)dc_json_obj_set(pstOut, "threads", pstArr);
    *ppstOut = pstOut;
  }
  else if (0 == strcmp(pcAction, "doc.archives"))
  {
    const char *pcDocId = dc_jget_str(pstArgs, "doc_id");
    dc_json_st *pstOut = dc_json_new_obj();
    dc_json_st *pstArr = dc_json_new_arr();
    for (uIdx = 0u; uIdx < stS.uArcLen; uIdx++)
    {
      const dc__archive_st *pstA = &stS.pstArchives[uIdx];
      if ((NULL != pcDocId) && ('\0' != pcDocId[0]) && (0 != strcmp(pstA->pcDocId, pcDocId)))
      {
        continue;
      }
      (void)dc_json_arr_push(pstArr, dc__archive_to_json(pstA));
    }
    (void)dc_json_obj_set(pstOut, "archives", pstArr);
    *ppstOut = pstOut;
  }
  dc__doc_state_free(&stS);
  return eRc;
}

dc_err_code_et dc_mod_doc_dispatch(dm_in const dc_exec_ctx_st *pstExec, dm_in const char *pcAction,
                                   dm_in const dc_json_st *pstArgs, dm_out dc_json_st **ppstOut,
                                   dm_out dc_error_st *pstErr)
{
  bool_t bReadOnly = (0 == strcmp(pcAction, "doc.list")) || (0 == strcmp(pcAction, "doc.get")) ||
                     (0 == strcmp(pcAction, "doc.read")) ||
                     (0 == strcmp(pcAction, "doc.thread_list")) ||
                     (0 == strcmp(pcAction, "doc.archives"));
  dc_stage_ref_st stRef = {dc_jget_project(pstArgs), dc_jget_str(pstArgs, "stage_id"),
                           bReadOnly ? DM_FALSE : DM_TRUE};
  dc_stage_info_st stInfo;
  dc_err_code_et eRc = dc_scope_check_stage(pstExec->pstCtx, &stRef, &stInfo, pstErr);

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (0 == strcmp(pcAction, "doc.read"))
  {
    eRc = dc__doc_read(pstArgs, &stInfo, ppstOut, pstErr);
  }
  else if (DM_TRUE == bReadOnly)
  {
    eRc = dc__doc_query(pcAction, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else if (0 == strcmp(pcAction, "doc.scan"))
  {
    eRc = dc__doc_scan(pstExec, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else if (0 == strcmp(pcAction, "doc.register"))
  {
    eRc = dc__doc_register(pstExec, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else if ((0 == strcmp(pcAction, "doc.classify")) || (0 == strcmp(pcAction, "doc.lifecycle")) ||
           (0 == strcmp(pcAction, "doc.revise")))
  {
    dc__doc_call_st stCall = {pstExec, pcAction, pstArgs, &stInfo};
    eRc = dc__doc_mutate_meta(&stCall, ppstOut, pstErr);
  }
  else if (0 == strcmp(pcAction, "doc.thread_open"))
  {
    eRc = dc__doc_thread_open(pstExec, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else if ((0 == strcmp(pcAction, "doc.thread_reply")) ||
           (0 == strcmp(pcAction, "doc.thread_status")) ||
           (0 == strcmp(pcAction, "doc.anchor_rebind")))
  {
    dc__doc_call_st stCall = {pstExec, pcAction, pstArgs, &stInfo};
    eRc = dc__doc_thread_mutate(&stCall, ppstOut, pstErr);
  }
  else if (0 == strcmp(pcAction, "doc.archive"))
  {
    eRc = dc__doc_archive(pstExec, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else
  {
    eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "unknown doc action: %s", pcAction);
  }
  dc_stage_info_free(&stInfo);
  return eRc;
}
