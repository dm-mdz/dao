/**
 ******************************************************************************
 * @file    code_tracker.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 4：按 stage_id 查重建单、四态状态机禁跳级与复发绝不吞单四要素强检。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <string.h> /* strcmp / memset */

#define DC__TRK_BRANCH_MAX 128u
#define DC__TRK_BRANCH_DEFAULT "legacy"
#define DC__TRK_SHORT_MAX 128u
#define DC__TRK_ENV_MAX 512u
#define DC__TRK_TEXT_MAX 2048u
#define DC__TRK_AC_MAX 4096u

typedef enum
{
  DC_IS_OPEN = 0,
  DC_IS_IN_REVIEW_QA = 1,
  DC_IS_VERIFIED = 2,
  DC_IS_CLOSED = 3,
  DC_IS_WONTFIX = 4
} dc__issue_status_et;

typedef struct
{
  char *pcAction;
  char *pcFrom;
  char *pcTo;
  char *pcCommit;
  char *pcNote;
  char *pcActor;
  int64 i64Ts;
} dc__trans_st;

typedef struct
{
  char *pcKey;
  char *pcTitle;
  char *pcSeverity;
  char *pcArea;
  char *pcDescription;
  char *pcReporterId;
  char *pcAssigneeId;
  char *pcLinkedTcKey;
  char *pcLinkedDocId;
  char *pcBranch;
  char *pcParentIssueKey;
  char *pcKind;
  char *pcVersionRef;
  char *pcReproFreq;
  char *pcEnv;
  char *pcActual;
  char *pcExpected;
  char *pcCapabilityScope;
  char *pcCompatImpact;
  char *pcAcceptanceCriteria;
  char *pcInjectedStage;
  dc__issue_status_et eStatus;
  dc_sv_st stAttachments;
  dc_json_st *pstRecurrence;
  dc__trans_st *pstTrans;
  size_t uTransLen;
  size_t uTransCap;
} dc__issue_st;

typedef struct
{
  dc__issue_st *pstIssues;
  size_t uLen;
  size_t uCap;
  dc_idx_st stIdx;
  uint64 u64LastSeq;
} dc__trk_state_st;

static const char *dc__issue_status_str(dm_in dc__issue_status_et eSt)
{
  if (DC_IS_IN_REVIEW_QA == eSt)
  {
    return "IN_REVIEW_QA";
  }
  if (DC_IS_VERIFIED == eSt)
  {
    return "VERIFIED";
  }
  if (DC_IS_CLOSED == eSt)
  {
    return "CLOSED";
  }
  if (DC_IS_WONTFIX == eSt)
  {
    return "WONTFIX";
  }
  return "OPEN";
}

static bool_t dc__issue_is_terminal(dm_in dc__issue_status_et eSt)
{
  return ((DC_IS_CLOSED == eSt) || (DC_IS_WONTFIX == eSt)) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__issue_status_parse(dm_in const char *pcStr, dm_out dc__issue_status_et *peOut)
{
  if (NULL == pcStr)
  {
    return DM_FALSE;
  }
  if (0 == strcmp(pcStr, "OPEN"))
  {
    *peOut = DC_IS_OPEN;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "IN_REVIEW_QA"))
  {
    *peOut = DC_IS_IN_REVIEW_QA;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "VERIFIED"))
  {
    *peOut = DC_IS_VERIFIED;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "CLOSED"))
  {
    *peOut = DC_IS_CLOSED;
    return DM_TRUE;
  }
  if (0 == strcmp(pcStr, "WONTFIX"))
  {
    *peOut = DC_IS_WONTFIX;
    return DM_TRUE;
  }
  return DM_FALSE;
}

static void dc__trk_state_init(dm_out dc__trk_state_st *pstS)
{
  memset(pstS, 0, sizeof(*pstS));
  dc_idx_init(&pstS->stIdx);
  return;
}

static void dc__trk_state_free(dm_io dc__trk_state_st *pstS)
{
  size_t uIdx = 0u;
  size_t uT = 0u;

  for (uIdx = 0u; uIdx < pstS->uLen; uIdx++)
  {
    dc__issue_st *pstI = &pstS->pstIssues[uIdx];
    dc_mem_free(pstI->pcKey);
    dc_mem_free(pstI->pcTitle);
    dc_mem_free(pstI->pcSeverity);
    dc_mem_free(pstI->pcArea);
    dc_mem_free(pstI->pcDescription);
    dc_mem_free(pstI->pcReporterId);
    dc_mem_free(pstI->pcAssigneeId);
    dc_mem_free(pstI->pcLinkedTcKey);
    dc_mem_free(pstI->pcLinkedDocId);
    dc_mem_free(pstI->pcBranch);
    dc_mem_free(pstI->pcParentIssueKey);
    dc_mem_free(pstI->pcKind);
    dc_mem_free(pstI->pcVersionRef);
    dc_mem_free(pstI->pcReproFreq);
    dc_mem_free(pstI->pcEnv);
    dc_mem_free(pstI->pcActual);
    dc_mem_free(pstI->pcExpected);
    dc_mem_free(pstI->pcCapabilityScope);
    dc_mem_free(pstI->pcCompatImpact);
    dc_mem_free(pstI->pcAcceptanceCriteria);
    dc_mem_free(pstI->pcInjectedStage);
    dc_sv_free(&pstI->stAttachments);
    dc_json_free(pstI->pstRecurrence);
    for (uT = 0u; uT < pstI->uTransLen; uT++)
    {
      dc_mem_free(pstI->pstTrans[uT].pcAction);
      dc_mem_free(pstI->pstTrans[uT].pcFrom);
      dc_mem_free(pstI->pstTrans[uT].pcTo);
      dc_mem_free(pstI->pstTrans[uT].pcCommit);
      dc_mem_free(pstI->pstTrans[uT].pcNote);
      dc_mem_free(pstI->pstTrans[uT].pcActor);
    }
    dc_mem_free(pstI->pstTrans);
  }
  dc_mem_free(pstS->pstIssues);
  dc_idx_free(&pstS->stIdx);
  memset(pstS, 0, sizeof(*pstS));
  return;
}

static bool_t dc__trk_kind_valid(dm_in const char *pcKind)
{
  if (NULL == pcKind)
  {
    return DM_FALSE;
  }
  return ((0 == strcmp(pcKind, "bug")) || (0 == strcmp(pcKind, "cr")) ||
          (0 == strcmp(pcKind, "feature")) || (0 == strcmp(pcKind, "task")))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dc__trk_injected_stage_valid(dm_in const char *pcStg)
{
  if (NULL == pcStg)
  {
    return DM_FALSE;
  }
  return ((0 == strcmp(pcStg, "S1")) || (0 == strcmp(pcStg, "S2")) ||
          (0 == strcmp(pcStg, "S4")) || (0 == strcmp(pcStg, "S5a")) || (0 == strcmp(pcStg, "ENV")))
             ? DM_TRUE
             : DM_FALSE;
}

static dc_err_code_et dc__trk_check_opt_str(dm_in const dc_json_st *pstArgs,
                                            dm_in const char *pcKey, dm_in size_t uMaxBytes,
                                            dm_out const char **ppcValOut,
                                            dm_out dc_error_st *pstErr)
{
  const dc_json_st *pstVal = dc_json_obj_get(pstArgs, pcKey);

  if (NULL != ppcValOut)
  {
    *ppcValOut = NULL;
  }
  if ((NULL == pstVal) || (DC_JSON_NULL == pstVal->eType))
  {
    return DC_ERR_OK;
  }
  if (DC_JSON_STR != pstVal->eType)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "%s must be a string", pcKey);
  }
  if (pstVal->u.stStr.uLen > uMaxBytes)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "%s exceeds max length (%u bytes)", pcKey,
                      (unsigned int)uMaxBytes);
  }
  if (NULL != ppcValOut)
  {
    *ppcValOut = pstVal->u.stStr.pcData;
  }
  return DC_ERR_OK;
}

static dc_err_code_et dc__trk_validate_ext_fields(dm_in const dc_json_st *pstArgs,
                                                  dm_out dc_error_st *pstErr)
{
  static const struct
  {
    const char *pcKey;
    size_t uMax;
  } s_astExt[8] = {
      {"version_ref", DC__TRK_SHORT_MAX},        {"repro_freq", DC__TRK_SHORT_MAX},
      {"env", DC__TRK_ENV_MAX},                  {"actual", DC__TRK_TEXT_MAX},
      {"expected", DC__TRK_TEXT_MAX},            {"capability_scope", DC__TRK_TEXT_MAX},
      {"compat_impact", DC__TRK_TEXT_MAX},       {"acceptance_criteria", DC__TRK_AC_MAX},
  };
  const char *pcInj = NULL;
  size_t uIdx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  for (uIdx = 0u; uIdx < 8u; uIdx++)
  {
    eRc = dc__trk_check_opt_str(pstArgs, s_astExt[uIdx].pcKey, s_astExt[uIdx].uMax, NULL, pstErr);
    if (DC_ERR_OK != eRc)
    {
      return eRc;
    }
  }
  eRc = dc__trk_check_opt_str(pstArgs, "injected_stage", 32u, &pcInj, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((NULL != pcInj) && ('\0' != pcInj[0]) && (DM_FALSE == dc__trk_injected_stage_valid(pcInj)))
  {
    (void)dc_err_set(pstErr, DC_ERR_ARGS, "invalid injected_stage: %s", pcInj);
    dc_err_hint(pstErr, "injected_stage must be one of: S1|S2|S4|S5a|ENV");
    return DC_ERR_ARGS;
  }
  return DC_ERR_OK;
}

static dc_err_code_et dc__trk_validate_create_fields(dm_in const dc_json_st *pstArgs,
                                                     dm_out const char **ppcKindOut,
                                                     dm_out dc_error_st *pstErr)
{
  const dc_json_st *pstKindVal = dc_json_obj_get(pstArgs, "kind");
  const char *pcKind = "bug";
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL != pstKindVal) && (DC_JSON_NULL != pstKindVal->eType))
  {
    if ((DC_JSON_STR != pstKindVal->eType) ||
        (DM_FALSE == dc__trk_kind_valid(pstKindVal->u.stStr.pcData)))
    {
      (void)dc_err_set(pstErr, DC_ERR_ARGS, "invalid kind (must be bug|cr|feature|task)");
      dc_err_hint(pstErr, "kind must be one of: bug|cr|feature|task");
      return DC_ERR_ARGS;
    }
    pcKind = pstKindVal->u.stStr.pcData;
  }
  eRc = dc__trk_validate_ext_fields(pstArgs, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (0 == strcmp(pcKind, "cr"))
  {
    const char *pcCap = dc_jget_str(pstArgs, "capability_scope");
    const char *pcCompat = dc_jget_str(pstArgs, "compat_impact");
    if ((NULL == pcCap) || (0u == dc_utf8_trimmed_count(pcCap)))
    {
      (void)dc_err_set(pstErr, DC_ERR_ARGS, "kind=cr requires non-empty capability_scope");
      dc_err_hint(pstErr, "provide capability_scope and compat_impact ('N/A' allowed)");
      return DC_ERR_ARGS;
    }
    if ((NULL == pcCompat) || (0u == dc_utf8_trimmed_count(pcCompat)))
    {
      (void)dc_err_set(pstErr, DC_ERR_ARGS, "kind=cr requires non-empty compat_impact");
      dc_err_hint(pstErr,
                  "provide compat_impact (use 'N/A' for greenfield/unreleased projects)");
      return DC_ERR_ARGS;
    }
  }
  else if ((0 == strcmp(pcKind, "bug")) &&
           (DM_TRUE == dc_jget_bool(pstArgs, "strict_bug_fields", DM_FALSE)))
  {
    static const char *const s_apcReq[6] = {"version_ref", "repro_freq", "env",
                                            "description", "actual",     "expected"};
    size_t uI = 0u;
    for (uI = 0u; uI < 6u; uI++)
    {
      const char *pcV = dc_jget_str(pstArgs, s_apcReq[uI]);
      if ((NULL == pcV) || (0u == dc_utf8_trimmed_count(pcV)))
      {
        return dc_err_set(pstErr, DC_ERR_ARGS,
                          "strict_bug_fields=true requires non-empty '%s'", s_apcReq[uI]);
      }
    }
  }
  *ppcKindOut = pcKind;
  return DC_ERR_OK;
}

static void dc__trk_replace_str(dm_io char **ppcField, dm_in const dc_json_st *pstD,
                                dm_in const char *pcKey)
{
  const char *pcVal = dc_jget_str(pstD, pcKey);

  if (NULL != pcVal)
  {
    dc_mem_free(*ppcField);
    *ppcField = dc_strdup(pcVal, DC_MEM_TAG_TRACKER);
  }
  return;
}

static void dc__trk_copy_attachments(dm_io dc_sv_st *pstDst, dm_in const dc_json_st *pstArr)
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

static dc_err_code_et dc__trk_validate_attachments(dm_in const dc_json_st *pstArgs,
                                                   dm_out const dc_json_st **ppstArrOut,
                                                   dm_out dc_error_st *pstErr)
{
  const dc_json_st *pstArr = dc_json_obj_get(pstArgs, "attachments");
  size_t uIdx = 0u;

  *ppstArrOut = NULL;
  if ((NULL == pstArr) || (DC_JSON_NULL == pstArr->eType))
  {
    return DC_ERR_OK;
  }
  if (DC_JSON_ARR != pstArr->eType)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "attachments must be an array of strings");
  }
  for (uIdx = 0u; uIdx < pstArr->u.stArr.uLen; uIdx++)
  {
    const dc_json_st *pstIt = pstArr->u.stArr.ppstItems[uIdx];
    if ((NULL == pstIt) || (DC_JSON_STR != pstIt->eType) || (0u == pstIt->u.stStr.uLen) ||
        (pstIt->u.stStr.uLen > 256u))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "each attachment must be a non-empty string (<=256B)");
    }
  }
  *ppstArrOut = pstArr;
  return DC_ERR_OK;
}

static dc_err_code_et dc__trk_parse_branch(dm_in const dc_json_st *pstArgs,
                                           dm_in bool_t bAllowDefault,
                                           dm_out dc_sb_st *pstBranchOut,
                                           dm_out bool_t *pbPresentOut,
                                           dm_out bool_t *pbDefaultedOut,
                                           dm_out dc_error_st *pstErr)
{
  const dc_json_st *pstVal = dc_json_obj_get(pstArgs, "branch");
  const char *pcRaw = NULL;
  size_t uStart = 0u;
  size_t uEnd = 0u;
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if (NULL != pbPresentOut)
  {
    *pbPresentOut = DM_FALSE;
  }
  if (NULL != pbDefaultedOut)
  {
    *pbDefaultedOut = DM_FALSE;
  }
  dc_sb_clear(pstBranchOut);
  if ((NULL == pstVal) || (DC_JSON_NULL == pstVal->eType))
  {
    if (DM_TRUE == bAllowDefault)
    {
      if (NULL != pbPresentOut)
      {
        *pbPresentOut = DM_TRUE;
      }
      if (NULL != pbDefaultedOut)
      {
        *pbDefaultedOut = DM_TRUE;
      }
      if (DC_ERR_OK != dc_sb_append(pstBranchOut, DC__TRK_BRANCH_DEFAULT))
      {
        return dc_err_set(pstErr, DC_ERR_IO, "out of memory setting default branch");
      }
    }
    return DC_ERR_OK;
  }
  if (DC_JSON_STR != pstVal->eType)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "branch must be a string");
  }
  pcRaw = pstVal->u.stStr.pcData;
  uEnd = pstVal->u.stStr.uLen;
  while ((uStart < uEnd) && ((' ' == pcRaw[uStart]) || ('\t' == pcRaw[uStart])))
  {
    uStart++;
  }
  while ((uEnd > uStart) && ((' ' == pcRaw[uEnd - 1u]) || ('\t' == pcRaw[uEnd - 1u])))
  {
    uEnd--;
  }
  uLen = uEnd - uStart;
  if (0u == uLen)
  {
    if (DM_TRUE == bAllowDefault)
    {
      if (NULL != pbPresentOut)
      {
        *pbPresentOut = DM_TRUE;
      }
      if (NULL != pbDefaultedOut)
      {
        *pbDefaultedOut = DM_TRUE;
      }
      if (DC_ERR_OK != dc_sb_append(pstBranchOut, DC__TRK_BRANCH_DEFAULT))
      {
        return dc_err_set(pstErr, DC_ERR_IO, "out of memory setting default branch");
      }
      return DC_ERR_OK;
    }
    return dc_err_set(pstErr, DC_ERR_ARGS, "branch cannot be empty");
  }
  if (uLen > DC__TRK_BRANCH_MAX)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "branch exceeds max length (%u bytes)",
                      (unsigned int)DC__TRK_BRANCH_MAX);
  }
  for (uIdx = uStart; uIdx < uEnd; uIdx++)
  {
    unsigned char uc = (unsigned char)pcRaw[uIdx];
    if ((uc <= 0x20u) || (0x7Fu == uc))
    {
      return dc_err_set(pstErr, DC_ERR_ARGS,
                        "branch cannot contain spaces or control characters");
    }
  }
  if (DC_ERR_OK != dc_sb_append_n(pstBranchOut, pcRaw + uStart, uLen))
  {
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory copying branch");
  }
  if (NULL != pbPresentOut)
  {
    *pbPresentOut = DM_TRUE;
  }
  return DC_ERR_OK;
}

static dc_err_code_et dc__trk_parse_parent_key(dm_in const dc_json_st *pstArgs,
                                               dm_in const char *pcSelfKey,
                                               dm_out dc_sb_st *pstParentOut,
                                               dm_out bool_t *pbPresentOut,
                                               dm_out dc_error_st *pstErr)
{
  const dc_json_st *pstVal = dc_json_obj_get(pstArgs, "parent_issue_key");
  const char *pcRaw = NULL;
  size_t uStart = 0u;
  size_t uEnd = 0u;
  size_t uLen = 0u;

  if (NULL != pbPresentOut)
  {
    *pbPresentOut = DM_FALSE;
  }
  dc_sb_clear(pstParentOut);
  if ((NULL == pstVal) || (DC_JSON_NULL == pstVal->eType))
  {
    return DC_ERR_OK;
  }
  if (DC_JSON_STR != pstVal->eType)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "parent_issue_key must be a string");
  }
  if (NULL != pbPresentOut)
  {
    *pbPresentOut = DM_TRUE;
  }
  pcRaw = pstVal->u.stStr.pcData;
  uEnd = pstVal->u.stStr.uLen;
  while ((uStart < uEnd) && ((' ' == pcRaw[uStart]) || ('\t' == pcRaw[uStart])))
  {
    uStart++;
  }
  while ((uEnd > uStart) && ((' ' == pcRaw[uEnd - 1u]) || ('\t' == pcRaw[uEnd - 1u])))
  {
    uEnd--;
  }
  uLen = uEnd - uStart;
  if (0u == uLen)
  {
    if (DC_ERR_OK != dc_sb_append(pstParentOut, ""))
    {
      return dc_err_set(pstErr, DC_ERR_IO, "out of memory clearing parent_issue_key");
    }
    return DC_ERR_OK;
  }
  if (DC_ERR_OK != dc_sb_append_n(pstParentOut, pcRaw + uStart, uLen))
  {
    return dc_err_set(pstErr, DC_ERR_IO, "out of memory copying parent_issue_key");
  }
  if (DM_FALSE == dc_id_valid_entity(pstParentOut->pcData))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid parent_issue_key: %s", pstParentOut->pcData);
  }
  if ((NULL != pcSelfKey) && ('\0' != pcSelfKey[0]) &&
      (0 == strcmp(pcSelfKey, pstParentOut->pcData)))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "parent_issue_key cannot reference itself: %s",
                      pstParentOut->pcData);
  }
  return DC_ERR_OK;
}

static void dc__trk_attach_branch_warning(dm_io dc_json_st *pstObj)
{
  dc_json_st *pstWarn = NULL;

  if (NULL == pstObj)
  {
    return;
  }
  pstWarn = dc_json_new_arr();
  if (NULL != pstWarn)
  {
    (void)dc_json_arr_push(pstWarn, dc_json_new_str("branch omitted, defaulted to 'legacy'"));
    (void)dc_json_obj_set(pstObj, "warnings", pstWarn);
  }
  return;
}

static void dc__trk_fold_event(dm_io dc__trk_state_st *pstS, dm_in const dc_event_st *pstEv)
{
  const dc_json_st *pstD = pstEv->pstData;
  const char *pcKey = dc_jget_str(pstD, "issue_key");
  uint32 u32Idx = 0u;

  if (NULL == pcKey)
  {
    return;
  }
  if (0 == strcmp(pstEv->pcKind, "issue_created"))
  {
    if (DM_TRUE == dc_idx_find(&pstS->stIdx, pcKey, &u32Idx))
    {
      return;
    }
    if (pstS->uLen >= pstS->uCap)
    {
      size_t uCap = (0u == pstS->uCap) ? 8u : (pstS->uCap * 2u);
      dc__issue_st *pstNew = (dc__issue_st *)dc_mem_realloc(
          pstS->pstIssues, uCap * sizeof(dc__issue_st), DC_MEM_TAG_TRACKER);
      if (NULL == pstNew)
      {
        return;
      }
      pstS->pstIssues = pstNew;
      pstS->uCap = uCap;
    }
    u32Idx = (uint32)pstS->uLen++;
    {
      dc__issue_st *pstI = &pstS->pstIssues[u32Idx];
      const dc_json_st *pstRec = dc_json_obj_get(pstD, "recurrence");
      const char *pcBranch = dc_jget_str(pstD, "branch");
      const char *pcParent = dc_jget_str(pstD, "parent_issue_key");
      const char *pcKind = dc_jget_str(pstD, "kind");
      const char *pcInj = dc_jget_str(pstD, "injected_stage");
      memset(pstI, 0, sizeof(*pstI));
      pstI->pcKey = dc_strdup(pcKey, DC_MEM_TAG_TRACKER);
      pstI->pcTitle = dc_strdup(dc_jget_str(pstD, "title"), DC_MEM_TAG_TRACKER);
      pstI->pcSeverity = dc_strdup(dc_jget_str(pstD, "severity"), DC_MEM_TAG_TRACKER);
      pstI->pcArea = dc_strdup(dc_jget_str(pstD, "area"), DC_MEM_TAG_TRACKER);
      pstI->pcDescription = dc_strdup(dc_jget_str(pstD, "description"), DC_MEM_TAG_TRACKER);
      pstI->pcReporterId = dc_strdup(dc_jget_str(pstD, "reporter_id"), DC_MEM_TAG_TRACKER);
      pstI->pcAssigneeId = dc_strdup(dc_jget_str(pstD, "assignee_id"), DC_MEM_TAG_TRACKER);
      pstI->pcLinkedTcKey = dc_strdup(dc_jget_str(pstD, "linked_tc_key"), DC_MEM_TAG_TRACKER);
      pstI->pcLinkedDocId = dc_strdup(dc_jget_str(pstD, "linked_doc_id"), DC_MEM_TAG_TRACKER);
      pstI->pcBranch = dc_strdup(
          ((NULL != pcBranch) && ('\0' != pcBranch[0])) ? pcBranch : DC__TRK_BRANCH_DEFAULT,
          DC_MEM_TAG_TRACKER);
      pstI->pcParentIssueKey = dc_strdup((NULL != pcParent) ? pcParent : "", DC_MEM_TAG_TRACKER);
      pstI->pcKind =
          dc_strdup((DM_TRUE == dc__trk_kind_valid(pcKind)) ? pcKind : "bug", DC_MEM_TAG_TRACKER);
      pstI->pcVersionRef = dc_strdup(dc_jget_str(pstD, "version_ref"), DC_MEM_TAG_TRACKER);
      pstI->pcReproFreq = dc_strdup(dc_jget_str(pstD, "repro_freq"), DC_MEM_TAG_TRACKER);
      pstI->pcEnv = dc_strdup(dc_jget_str(pstD, "env"), DC_MEM_TAG_TRACKER);
      pstI->pcActual = dc_strdup(dc_jget_str(pstD, "actual"), DC_MEM_TAG_TRACKER);
      pstI->pcExpected = dc_strdup(dc_jget_str(pstD, "expected"), DC_MEM_TAG_TRACKER);
      pstI->pcCapabilityScope =
          dc_strdup(dc_jget_str(pstD, "capability_scope"), DC_MEM_TAG_TRACKER);
      pstI->pcCompatImpact = dc_strdup(dc_jget_str(pstD, "compat_impact"), DC_MEM_TAG_TRACKER);
      pstI->pcAcceptanceCriteria =
          dc_strdup(dc_jget_str(pstD, "acceptance_criteria"), DC_MEM_TAG_TRACKER);
      pstI->pcInjectedStage = dc_strdup(
          (DM_TRUE == dc__trk_injected_stage_valid(pcInj)) ? pcInj : "", DC_MEM_TAG_TRACKER);
      pstI->eStatus = DC_IS_OPEN;
      dc_sv_init(&pstI->stAttachments);
      dc__trk_copy_attachments(&pstI->stAttachments, dc_json_obj_get(pstD, "attachments"));
      if ((NULL != pstRec) && (DC_JSON_OBJ == pstRec->eType))
      {
        pstI->pstRecurrence = dc_json_clone(pstRec);
      }
      (void)dc_idx_upsert(&pstS->stIdx, pcKey, u32Idx);
    }
  }
  else if (0 == strcmp(pstEv->pcKind, "issue_patched"))
  {
    if (DM_TRUE == dc_idx_find(&pstS->stIdx, pcKey, &u32Idx))
    {
      dc__issue_st *pstI = &pstS->pstIssues[u32Idx];
      const char *pcBranch = dc_jget_str(pstD, "branch");
      dc__trk_replace_str(&pstI->pcAssigneeId, pstD, "assignee_id");
      dc__trk_replace_str(&pstI->pcSeverity, pstD, "severity");
      dc__trk_replace_str(&pstI->pcLinkedTcKey, pstD, "linked_tc_key");
      dc__trk_replace_str(&pstI->pcLinkedDocId, pstD, "linked_doc_id");
      if ((NULL != pcBranch) && ('\0' != pcBranch[0]))
      {
        dc_mem_free(pstI->pcBranch);
        pstI->pcBranch = dc_strdup(pcBranch, DC_MEM_TAG_TRACKER);
      }
      dc__trk_replace_str(&pstI->pcParentIssueKey, pstD, "parent_issue_key");
      dc__trk_replace_str(&pstI->pcVersionRef, pstD, "version_ref");
      dc__trk_replace_str(&pstI->pcReproFreq, pstD, "repro_freq");
      dc__trk_replace_str(&pstI->pcEnv, pstD, "env");
      dc__trk_replace_str(&pstI->pcActual, pstD, "actual");
      dc__trk_replace_str(&pstI->pcExpected, pstD, "expected");
      dc__trk_replace_str(&pstI->pcCapabilityScope, pstD, "capability_scope");
      dc__trk_replace_str(&pstI->pcCompatImpact, pstD, "compat_impact");
      dc__trk_replace_str(&pstI->pcAcceptanceCriteria, pstD, "acceptance_criteria");
      {
        const char *pcInj = dc_jget_str(pstD, "injected_stage");
        if ((NULL != pcInj) && (('\0' == pcInj[0]) || (DM_TRUE == dc__trk_injected_stage_valid(pcInj))))
        {
          dc_mem_free(pstI->pcInjectedStage);
          pstI->pcInjectedStage = dc_strdup(pcInj, DC_MEM_TAG_TRACKER);
        }
      }
      dc__trk_copy_attachments(&pstI->stAttachments, dc_json_obj_get(pstD, "attachments"));
    }
  }
  else if (0 == strcmp(pstEv->pcKind, "issue_transitioned"))
  {
    dc__issue_status_et eTo = DC_IS_OPEN;
    if ((DM_TRUE == dc_idx_find(&pstS->stIdx, pcKey, &u32Idx)) &&
        (DM_TRUE == dc__issue_status_parse(dc_jget_str(pstD, "to_status"), &eTo)))
    {
      dc__issue_st *pstI = &pstS->pstIssues[u32Idx];
      const char *pcInj = dc_jget_str(pstD, "injected_stage");
      pstI->eStatus = eTo;
      if ((NULL != pcInj) && ('\0' != pcInj[0]) && (DM_TRUE == dc__trk_injected_stage_valid(pcInj)))
      {
        dc_mem_free(pstI->pcInjectedStage);
        pstI->pcInjectedStage = dc_strdup(pcInj, DC_MEM_TAG_TRACKER);
      }
      if (pstI->uTransLen >= pstI->uTransCap)
      {
        size_t uCap = (0u == pstI->uTransCap) ? 4u : (pstI->uTransCap * 2u);
        dc__trans_st *pstNew = (dc__trans_st *)dc_mem_realloc(
            pstI->pstTrans, uCap * sizeof(dc__trans_st), DC_MEM_TAG_TRACKER);
        if (NULL == pstNew)
        {
          return;
        }
        pstI->pstTrans = pstNew;
        pstI->uTransCap = uCap;
      }
      {
        dc__trans_st *pstT = &pstI->pstTrans[pstI->uTransLen++];
        pstT->pcAction = dc_strdup(dc_jget_str(pstD, "action"), DC_MEM_TAG_TRACKER);
        pstT->pcFrom = dc_strdup(dc_jget_str(pstD, "from_status"), DC_MEM_TAG_TRACKER);
        pstT->pcTo = dc_strdup(dc_jget_str(pstD, "to_status"), DC_MEM_TAG_TRACKER);
        pstT->pcCommit = dc_strdup(dc_jget_str(pstD, "commit"), DC_MEM_TAG_TRACKER);
        pstT->pcNote = dc_strdup(dc_jget_str(pstD, "note"), DC_MEM_TAG_TRACKER);
        pstT->pcActor = dc_strdup(pstEv->pcActor, DC_MEM_TAG_TRACKER);
        pstT->i64Ts = pstEv->i64Ts;
      }
    }
  }
  return;
}

static dc_err_code_et dc__trk_load(dm_in const char *pcStageDir, dm_out dc__trk_state_st *pstOut,
                                   dm_out dc_error_st *pstErr)
{
  dc_sb_st stPath;
  dc_ledger_st stLedger;
  dc_err_code_et eRc = DC_ERR_OK;
  size_t uIdx = 0u;

  dc__trk_state_init(pstOut);
  dc_sb_init(&stPath);
  (void)dc_path_stage_file(pcStageDir, "tracker.jsonl", &stPath);
  eRc = dc_store_load(stPath.pcData, &stLedger, pstErr);
  dc_sb_free(&stPath);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  pstOut->u64LastSeq = stLedger.u64LastSeq;
  for (uIdx = 0u; uIdx < stLedger.uLen; uIdx++)
  {
    dc__trk_fold_event(pstOut, &stLedger.pstEvents[uIdx]);
  }
  dc_ledger_free(&stLedger);
  return DC_ERR_OK;
}

bool_t dc_tracker_exists_in_stage_locked(dm_in const char *pcStageDir, dm_in const char *pcIssueKey,
                                         dm_out dc_error_st *pstErr)
{
  dc__trk_state_st stS;
  uint32 u32Dummy = 0u;
  bool_t bFound = DM_FALSE;

  if ((NULL == pcStageDir) || (NULL == pcIssueKey) || ('\0' == pcIssueKey[0]))
  {
    return DM_FALSE;
  }
  if (DC_ERR_OK != dc__trk_load(pcStageDir, &stS, pstErr))
  {
    return DM_FALSE;
  }
  bFound = dc_idx_find(&stS.stIdx, pcIssueKey, &u32Dummy);
  dc__trk_state_free(&stS);
  return bFound;
}

dc_err_code_et dc_tracker_stage_stats(dm_in const char *pcStageDir, dm_out uint32 *pu32IssuesOpen,
                                      dm_out uint32 *pu32IssuesTotal)
{
  dc__trk_state_st stS;
  dc_error_st stIgn;
  size_t uIdx = 0u;
  uint32 u32Open = 0u;

  *pu32IssuesOpen = 0u;
  *pu32IssuesTotal = 0u;
  dc_err_clear(&stIgn);
  if (DC_ERR_OK != dc__trk_load(pcStageDir, &stS, &stIgn))
  {
    return DC_ERR_OK;
  }
  *pu32IssuesTotal = (uint32)stS.uLen;
  for (uIdx = 0u; uIdx < stS.uLen; uIdx++)
  {
    if (DM_FALSE == dc__issue_is_terminal(stS.pstIssues[uIdx].eStatus))
    {
      u32Open++;
    }
  }
  *pu32IssuesOpen = u32Open;
  dc__trk_state_free(&stS);
  return DC_ERR_OK;
}

static dc_json_st *dc__issue_to_json(dm_in const dc__issue_st *pstI, dm_in bool_t bWithHistory)
{
  dc_json_st *pstObj = dc_json_new_obj();
  const dc_jpack_field_st astF[] = {
      DC_JP_S("issue_key", pstI->pcKey),
      DC_JP_S("kind", ((NULL != pstI->pcKind) && ('\0' != pstI->pcKind[0])) ? pstI->pcKind : "bug"),
      DC_JP_S("title", pstI->pcTitle),
      DC_JP_S("severity", pstI->pcSeverity),
      DC_JP_S("area", pstI->pcArea),
      DC_JP_S("description", pstI->pcDescription),
      DC_JP_S("reporter_id", pstI->pcReporterId),
      DC_JP_OS("assignee_id", pstI->pcAssigneeId),
      DC_JP_OS("linked_tc_key", pstI->pcLinkedTcKey),
      DC_JP_OS("linked_doc_id", pstI->pcLinkedDocId),
      DC_JP_S("branch", ((NULL != pstI->pcBranch) && ('\0' != pstI->pcBranch[0]))
                            ? pstI->pcBranch
                            : DC__TRK_BRANCH_DEFAULT),
      DC_JP_S("parent_issue_key", (NULL != pstI->pcParentIssueKey) ? pstI->pcParentIssueKey : ""),
      DC_JP_OS("version_ref", pstI->pcVersionRef),
      DC_JP_OS("repro_freq", pstI->pcReproFreq),
      DC_JP_OS("env", pstI->pcEnv),
      DC_JP_OS("actual", pstI->pcActual),
      DC_JP_OS("expected", pstI->pcExpected),
      DC_JP_OS("capability_scope", pstI->pcCapabilityScope),
      DC_JP_OS("compat_impact", pstI->pcCompatImpact),
      DC_JP_OS("acceptance_criteria", pstI->pcAcceptanceCriteria),
      DC_JP_OS("injected_stage", pstI->pcInjectedStage),
      DC_JP_S("status", dc__issue_status_str(pstI->eStatus)),
      DC_JP_J("recurrence", dc_json_clone(pstI->pstRecurrence)),
  };

  (void)dc_jpack(pstObj, astF, sizeof(astF) / sizeof(astF[0]));
  dc_jset_sv(pstObj, "attachments", &pstI->stAttachments);
  if (DM_TRUE == bWithHistory)
  {
    dc_json_st *pstArr = dc_json_new_arr();
    size_t uT = 0u;
    for (uT = 0u; uT < pstI->uTransLen; uT++)
    {
      const dc__trans_st *pstT = &pstI->pstTrans[uT];
      dc_json_st *pstRow = dc_json_new_obj();
      const dc_jpack_field_st astTf[] = {
          DC_JP_S("action", pstT->pcAction), DC_JP_S("from_status", pstT->pcFrom),
          DC_JP_S("to_status", pstT->pcTo),  DC_JP_OS("commit", pstT->pcCommit),
          DC_JP_OS("note", pstT->pcNote),    DC_JP_S("actor", pstT->pcActor),
          DC_JP_I("ts", pstT->i64Ts),
      };
      (void)dc_jpack(pstRow, astTf, sizeof(astTf) / sizeof(astTf[0]));
      (void)dc_json_arr_push(pstArr, pstRow);
    }
    (void)dc_json_obj_set(pstObj, "transitions", pstArr);
  }
  return pstObj;
}

/* ==========================================================================
 * 供 code_tc 同分期锁内调用的 FAIL 一键查重建单
 * ========================================================================== */

dc_err_code_et dc_tracker_auto_file_locked(dm_in const dc_exec_ctx_st *pstExec,
                                           dm_in const dc_auto_issue_req_st *pstReq,
                                           dm_out dc_sb_st *pstOutIssueKey,
                                           dm_out bool_t *pbCreatedOut, dm_out dc_error_st *pstErr)
{
  dc__trk_state_st stS;
  dc_sb_st stLogPath;
  dc_sb_st stKey;
  dc_err_code_et eRc = DC_ERR_OK;
  size_t uIdx = 0u;

  *pbCreatedOut = DM_FALSE;
  dc_sb_clear(pstOutIssueKey);
  eRc = dc__trk_load(pstReq->pcStageDir, &stS, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  /* 同 stage_id 查重：若已存在关联同 tc_key 的未关单，直接复用防重开 */
  for (uIdx = 0u; uIdx < stS.uLen; uIdx++)
  {
    const dc__issue_st *pstI = &stS.pstIssues[uIdx];
    if ((DM_FALSE == dc__issue_is_terminal(pstI->eStatus)) && (NULL != pstReq->pcTcKey) &&
        ('\0' != pstReq->pcTcKey[0]) && (0 == strcmp(pstI->pcLinkedTcKey, pstReq->pcTcKey)))
    {
      (void)dc_sb_append(pstOutIssueKey, pstI->pcKey);
      dc__trk_state_free(&stS);
      return DC_ERR_OK;
    }
  }
  dc_sb_init(&stLogPath);
  dc_sb_init(&stKey);
  (void)dc_path_stage_file(pstReq->pcStageDir, "tracker.jsonl", &stLogPath);
  (void)dc_gen_id("ISS", pstExec->pstCtx->acDevice, &stKey);
  {
    dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pstReq->pcProject,
                            pstReq->pcStageId, "issue_created"};
    dc_json_st *pstData = dc_json_new_obj();
    const dc_jpack_field_st astD[] = {
        DC_JP_S("issue_key", stKey.pcData),
        DC_JP_S("kind", "bug"),
        DC_JP_S("title", pstReq->pcTitle),
        DC_JP_S("severity", (NULL != pstReq->pcSeverity) ? pstReq->pcSeverity : "P1"),
        DC_JP_S("area", (NULL != pstReq->pcArea) ? pstReq->pcArea : "regression"),
        DC_JP_S("description", (NULL != pstReq->pcDescription) ? pstReq->pcDescription : ""),
        DC_JP_S("reporter_id", pstExec->pcActor),
        DC_JP_S("assignee_id", ""),
        DC_JP_S("linked_tc_key", (NULL != pstReq->pcTcKey) ? pstReq->pcTcKey : ""),
        DC_JP_S("linked_doc_id", (NULL != pstReq->pcLinkedDocId) ? pstReq->pcLinkedDocId : ""),
        DC_JP_S("branch", DC__TRK_BRANCH_DEFAULT),
        DC_JP_S("parent_issue_key", ""),
    };
    (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
    eRc = dc_store_append(stLogPath.pcData, &stMeta, pstData, &stS.u64LastSeq, pstErr);
    dc_json_free(pstData);
  }
  if (DC_ERR_OK == eRc)
  {
    (void)dc_sb_append(pstOutIssueKey, stKey.pcData);
    *pbCreatedOut = DM_TRUE;
  }
  dc_sb_free(&stLogPath);
  dc_sb_free(&stKey);
  dc__trk_state_free(&stS);
  return eRc;
}

/* ==========================================================================
 * 复发绝不吞单四要素校验（跨同项目历史分期查 origin CLOSED 在持分期锁前完成）
 * ========================================================================== */

typedef struct
{
  bool_t bIsRecurrence;
  const char *pcOriginKey;
  const char *pcWhy;
  const char *pcRootFix;
  const char *pcRegTcKey;
} dc__rec_input_st;

static dc_err_code_et dc__trk_check_recurrence_pre(dm_in const dc_ctx_st *pstCtx,
                                                   dm_in const char *pcProject,
                                                   dm_in const dc_json_st *pstArgs,
                                                   dm_out dc__rec_input_st *pstRecOut,
                                                   dm_out dc_error_st *pstErr)
{
  const dc_json_st *pstRecObj = dc_json_obj_get(pstArgs, "recurrence");
  const dc_json_st *pstSrc =
      ((NULL != pstRecObj) && (DC_JSON_OBJ == pstRecObj->eType)) ? pstRecObj : pstArgs;
  bool_t bFlag = dc_jget_bool(pstArgs, "is_recurrence", DM_FALSE);
  const char *pcRecOf = dc_jget_str(pstArgs, "recurrence_of");
  const char *pcOrigin = dc_jget_str(pstSrc, "origin_issue_key");
  dc_sv_st stStageIds;
  bool_t bOriginFound = DM_FALSE;
  bool_t bOriginClosed = DM_FALSE;
  size_t uIdx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  memset(pstRecOut, 0, sizeof(*pstRecOut));
  if ((NULL == pcOrigin) || ('\0' == pcOrigin[0]))
  {
    pcOrigin = pcRecOf;
  }
  if ((DM_FALSE == bFlag) && (NULL == pstRecObj) && ((NULL == pcOrigin) || ('\0' == pcOrigin[0])))
  {
    return DC_ERR_OK;
  }
  pstRecOut->bIsRecurrence = DM_TRUE;
  pstRecOut->pcOriginKey = pcOrigin;
  pstRecOut->pcWhy = dc_jget_str(pstSrc, "why_recurred");
  pstRecOut->pcRootFix = dc_jget_str(pstSrc, "root_cause_fix");
  pstRecOut->pcRegTcKey = dc_jget_str(pstSrc, "regression_tc_key");

  if ((NULL == pstRecOut->pcOriginKey) || ('\0' == pstRecOut->pcOriginKey[0]))
  {
    return dc_err_set(pstErr, DC_ERR_CONFLICT,
                      "recurrence missing required element 1/4: origin_issue_key");
  }
  if (dc_utf8_trimmed_count(pstRecOut->pcWhy) < 8u)
  {
    return dc_err_set(pstErr, DC_ERR_CONFLICT,
                      "recurrence element 2/4 'why_recurred' requires >= 8 UTF-8 chars");
  }
  if (dc_utf8_trimmed_count(pstRecOut->pcRootFix) < 8u)
  {
    return dc_err_set(pstErr, DC_ERR_CONFLICT,
                      "recurrence element 3/4 'root_cause_fix' requires >= 8 UTF-8 chars");
  }
  if ((NULL == pstRecOut->pcRegTcKey) || ('\0' == pstRecOut->pcRegTcKey[0]))
  {
    return dc_err_set(pstErr, DC_ERR_CONFLICT,
                      "recurrence missing required element 4/4: regression_tc_key");
  }
  /* 扫同项目全部分期，核验 origin_issue_key 真实存在且已 CLOSED */
  eRc = dc_scope_list_project_stages(pstCtx, pcProject, &stStageIds, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  for (uIdx = 0u; uIdx < stStageIds.uLen; uIdx++)
  {
    dc_sb_st stDir;
    dc__trk_state_st stTmp;
    uint32 u32OIdx = 0u;

    dc_sb_init(&stDir);
    (void)dc_path_stage_dir(pstCtx->pcDataDir, pcProject, stStageIds.ppcItems[uIdx], &stDir);
    if (DC_ERR_OK == dc__trk_load(stDir.pcData, &stTmp, pstErr))
    {
      if (DM_TRUE == dc_idx_find(&stTmp.stIdx, pstRecOut->pcOriginKey, &u32OIdx))
      {
        bOriginFound = DM_TRUE;
        if (DC_IS_CLOSED == stTmp.pstIssues[u32OIdx].eStatus)
        {
          bOriginClosed = DM_TRUE;
        }
      }
      dc__trk_state_free(&stTmp);
    }
    dc_sb_free(&stDir);
    if (DM_TRUE == bOriginClosed)
    {
      break;
    }
  }
  dc_sv_free(&stStageIds);
  if (DM_FALSE == bOriginFound)
  {
    return dc_err_set(pstErr, DC_ERR_CONFLICT,
                      "recurrence origin_issue_key '%s' not found in project '%s'",
                      pstRecOut->pcOriginKey, pcProject);
  }
  if (DM_FALSE == bOriginClosed)
  {
    return dc_err_set(pstErr, DC_ERR_CONFLICT, "recurrence origin_issue_key '%s' is not CLOSED",
                      pstRecOut->pcOriginKey);
  }
  return DC_ERR_OK;
}

static dc_err_code_et dc__trk_check_parent_exists_pre(dm_in const dc_ctx_st *pstCtx,
                                                      dm_in const char *pcProject,
                                                      dm_in const char *pcParentKey,
                                                      dm_out dc_error_st *pstErr)
{
  dc_sv_st stStageIds;
  bool_t bFound = DM_FALSE;
  size_t uIdx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pcParentKey) || ('\0' == pcParentKey[0]))
  {
    return DC_ERR_OK;
  }
  eRc = dc_scope_list_project_stages(pstCtx, pcProject, &stStageIds, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  for (uIdx = 0u; uIdx < stStageIds.uLen; uIdx++)
  {
    dc_sb_st stDir;
    dc__trk_state_st stTmp;
    dc_error_st stIgn;
    uint32 u32PIdx = 0u;

    dc_sb_init(&stDir);
    dc_err_clear(&stIgn);
    (void)dc_path_stage_dir(pstCtx->pcDataDir, pcProject, stStageIds.ppcItems[uIdx], &stDir);
    if (DC_ERR_OK == dc__trk_load(stDir.pcData, &stTmp, &stIgn))
    {
      if (DM_TRUE == dc_idx_find(&stTmp.stIdx, pcParentKey, &u32PIdx))
      {
        bFound = DM_TRUE;
      }
      dc__trk_state_free(&stTmp);
    }
    dc_sb_free(&stDir);
    if (DM_TRUE == bFound)
    {
      break;
    }
  }
  dc_sv_free(&stStageIds);
  if (DM_FALSE == bFound)
  {
    return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "parent_issue_key '%s' not found in project '%s'",
                      pcParentKey, pcProject);
  }
  return DC_ERR_OK;
}

/* ==========================================================================
 * 5 个 tracker.* 业务动作实现
 * ========================================================================== */

typedef struct
{
  const dc_exec_ctx_st *pstExec;
  const dc_json_st *pstArgs;
  const dc_stage_info_st *pstStInfo;
  const dc__rec_input_st *pstRec;
  const char *pcBranch;
  const char *pcParentIssueKey;
  const char *pcKind;
  bool_t bBranchDefaulted;
} dc__trk_create_req_st;

static size_t dc__trk_find_open_dup(dm_in const dc__trk_state_st *pstS, dm_in const char *pcTitle,
                                    dm_in const char *pcTcKey)
{
  size_t uI = 0u;

  for (uI = 0u; uI < pstS->uLen; uI++)
  {
    const dc__issue_st *pstI = &pstS->pstIssues[uI];
    bool_t bSameTitle = (0 == strcmp(pstI->pcTitle, pcTitle));
    bool_t bSameTc =
        (NULL != pcTcKey) && ('\0' != pcTcKey[0]) && (0 == strcmp(pstI->pcLinkedTcKey, pcTcKey));
    if ((DM_FALSE == dc__issue_is_terminal(pstI->eStatus)) &&
        ((DM_TRUE == bSameTitle) || (DM_TRUE == bSameTc)))
    {
      return uI;
    }
  }
  return pstS->uLen;
}

static dc_json_st *dc__trk_build_issue_data(dm_in const dc__trk_create_req_st *pstR,
                                            dm_in const char *pcKey)
{
  const dc_json_st *pstArgs = pstR->pstArgs;
  const char *pcSev = dc_jget_str(pstArgs, "severity");
  const char *pcArea = dc_jget_str(pstArgs, "area");
  const char *pcDesc = dc_jget_str(pstArgs, "description");
  const char *pcAssign = dc_jget_str(pstArgs, "assignee_id");
  const char *pcTcKey = dc_jget_str(pstArgs, "linked_tc_key");
  const char *pcDocId = dc_jget_str(pstArgs, "linked_doc_id");
  const dc_json_st *pstAtt = dc_json_obj_get(pstArgs, "attachments");
  dc_json_st *pstRecJson = NULL;
  dc_json_st *pstAttOut = NULL;
  dc_json_st *pstData = dc_json_new_obj();

  if (DM_TRUE == pstR->pstRec->bIsRecurrence)
  {
    pstRecJson = dc_json_new_obj();
    dc_jset_str(pstRecJson, "origin_issue_key", pstR->pstRec->pcOriginKey);
    dc_jset_str(pstRecJson, "why_recurred", pstR->pstRec->pcWhy);
    dc_jset_str(pstRecJson, "root_cause_fix", pstR->pstRec->pcRootFix);
    dc_jset_str(pstRecJson, "regression_tc_key", pstR->pstRec->pcRegTcKey);
  }
  pstAttOut = ((NULL != pstAtt) && (DC_JSON_ARR == pstAtt->eType)) ? dc_json_clone(pstAtt)
                                                                   : dc_json_new_arr();
  {
    const dc_jpack_field_st astD[] = {
        DC_JP_S("issue_key", pcKey),
        DC_JP_S("kind", (NULL != pstR->pcKind) ? pstR->pcKind : "bug"),
        DC_JP_S("title", dc_jget_str(pstArgs, "title")),
        DC_JP_S("severity", ((NULL != pcSev) && ('\0' != pcSev[0])) ? pcSev : "P1"),
        DC_JP_S("area", ((NULL != pcArea) && ('\0' != pcArea[0])) ? pcArea : "general"),
        DC_JP_S("description", (NULL != pcDesc) ? pcDesc : ""),
        DC_JP_S("reporter_id", pstR->pstExec->pcActor),
        DC_JP_S("assignee_id", (NULL != pcAssign) ? pcAssign : ""),
        DC_JP_S("linked_tc_key", (NULL != pcTcKey) ? pcTcKey : ""),
        DC_JP_S("linked_doc_id", (NULL != pcDocId) ? pcDocId : ""),
        DC_JP_S("branch", (NULL != pstR->pcBranch) ? pstR->pcBranch : DC__TRK_BRANCH_DEFAULT),
        DC_JP_S("parent_issue_key", (NULL != pstR->pcParentIssueKey) ? pstR->pcParentIssueKey : ""),
        DC_JP_OS("version_ref", dc_jget_str(pstArgs, "version_ref")),
        DC_JP_OS("repro_freq", dc_jget_str(pstArgs, "repro_freq")),
        DC_JP_OS("env", dc_jget_str(pstArgs, "env")),
        DC_JP_OS("actual", dc_jget_str(pstArgs, "actual")),
        DC_JP_OS("expected", dc_jget_str(pstArgs, "expected")),
        DC_JP_OS("capability_scope", dc_jget_str(pstArgs, "capability_scope")),
        DC_JP_OS("compat_impact", dc_jget_str(pstArgs, "compat_impact")),
        DC_JP_OS("acceptance_criteria", dc_jget_str(pstArgs, "acceptance_criteria")),
        DC_JP_OS("injected_stage", dc_jget_str(pstArgs, "injected_stage")),
        DC_JP_J("attachments", pstAttOut),
        DC_JP_J("recurrence", pstRecJson),
    };
    (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
  }
  return pstData;
}

static dc_err_code_et dc__trk_create_commit(dm_in const dc__trk_create_req_st *pstR,
                                            dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstR->pstArgs);
  const char *pcSid = dc_jget_str(pstR->pstArgs, "stage_id");
  const char *pcKeyOpt = dc_jget_str(pstR->pstArgs, "issue_key");
  const char *pcTitle = dc_jget_str(pstR->pstArgs, "title");
  const char *pcTcKey = dc_jget_str(pstR->pstArgs, "linked_tc_key");
  bool_t bDedupe = dc_jget_bool(pstR->pstArgs, "dedupe", DM_FALSE);
  dc_sb_st stKey;
  dc_sb_st stLockPath;
  dc_sb_st stLogPath;
  dc_lock_guard_st stGuard;
  dc__trk_state_st stS;
  uint32 u32Dummy = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_sb_init(&stKey);
  if ((NULL != pcKeyOpt) && ('\0' != pcKeyOpt[0]))
  {
    if (DM_FALSE == dc_id_valid_entity(pcKeyOpt))
    {
      dc_sb_free(&stKey);
      return dc_err_set(pstErr, DC_ERR_ARGS, "invalid issue_key");
    }
    (void)dc_sb_append(&stKey, pcKeyOpt);
  }
  else
  {
    (void)dc_gen_id("ISS", pstR->pstExec->pstCtx->acDevice, &stKey);
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stLogPath);
  (void)dc_path_stage_file(pstR->pstStInfo->stStageDir.pcData, ".lock", &stLockPath);
  (void)dc_path_stage_file(pstR->pstStInfo->stStageDir.pcData, "tracker.jsonl", &stLogPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK != eRc)
  {
    goto cleanup;
  }
  if ((DM_TRUE == pstR->pstRec->bIsRecurrence) &&
      (DM_FALSE == dc_tc_exists_in_stage_locked(pstR->pstStInfo->stStageDir.pcData,
                                                pstR->pstRec->pcRegTcKey, pstErr)))
  {
    eRc = dc_err_set(pstErr, DC_ERR_CONFLICT,
                     "recurrence element 4/4 regression_tc_key '%s' does not exist in stage '%s'",
                     pstR->pstRec->pcRegTcKey, pcSid);
    dc_lock_release(&stGuard);
    goto cleanup;
  }
  eRc = dc__trk_load(pstR->pstStInfo->stStageDir.pcData, &stS, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_lock_release(&stGuard);
    goto cleanup;
  }
  if (DM_TRUE == dc_idx_find(&stS.stIdx, stKey.pcData, &u32Dummy))
  {
    eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "issue_key already exists: %s", stKey.pcData);
  }
  else
  {
    size_t uDupIdx = (DM_TRUE == pstR->pstRec->bIsRecurrence)
                         ? stS.uLen
                         : dc__trk_find_open_dup(&stS, pcTitle, pcTcKey);
    if (uDupIdx < stS.uLen)
    {
      if (DM_TRUE == bDedupe)
      {
        dc_json_st *pstEx = dc__issue_to_json(&stS.pstIssues[uDupIdx], DM_FALSE);
        dc_jset_bool(pstEx, "deduplicated", DM_TRUE);
        if (DM_TRUE == pstR->bBranchDefaulted)
        {
          dc__trk_attach_branch_warning(pstEx);
        }
        *ppstOut = pstEx;
      }
      else
      {
        eRc =
            dc_err_set(pstErr, DC_ERR_CONFLICT, "duplicate open issue in stage '%s': existing '%s'",
                       pcSid, stS.pstIssues[uDupIdx].pcKey);
      }
    }
    else
    {
      dc_ev_meta_st stMeta = {pstR->pstExec->pstCtx->acDevice, pstR->pstExec->pcActor, pcProj,
                              pcSid, "issue_created"};
      dc_json_st *pstData = dc__trk_build_issue_data(pstR, stKey.pcData);
      eRc = dc_store_append(stLogPath.pcData, &stMeta, pstData, &stS.u64LastSeq, pstErr);
      if (DC_ERR_OK == eRc)
      {
        dc_jset_str(pstData, "status", "OPEN");
        if (DM_TRUE == pstR->bBranchDefaulted)
        {
          dc__trk_attach_branch_warning(pstData);
        }
        *ppstOut = pstData;
      }
      else
      {
        dc_json_free(pstData);
      }
    }
  }
  dc__trk_state_free(&stS);
  dc_lock_release(&stGuard);
cleanup:
  dc_sb_free(&stKey);
  dc_sb_free(&stLockPath);
  dc_sb_free(&stLogPath);
  return eRc;
}

static dc_err_code_et dc__trk_create(dm_in const dc_exec_ctx_st *pstExec,
                                     dm_in const dc_json_st *pstArgs,
                                     dm_in const dc_stage_info_st *pstStInfo,
                                     dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcTitle = NULL;
  const char *pcKind = "bug";
  const char *pcKeyOpt = dc_jget_str(pstArgs, "issue_key");
  const dc_json_st *pstAtt = NULL;
  const dc_jfield_spec_st astSp[] = {{"title", DC_JF_STR, &pcTitle, 1u}};
  dc__rec_input_st stRec;
  dc__trk_create_req_st stReq;
  dc_sb_st stBranch;
  dc_sb_st stParent;
  bool_t bBranchDefaulted = DM_FALSE;
  dc_err_code_et eRc = dc_jextract(pstArgs, astSp, sizeof(astSp) / sizeof(astSp[0]), pstErr);

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dc__trk_validate_create_fields(pstArgs, &pcKind, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dc__trk_validate_attachments(pstArgs, &pstAtt, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  dc_sb_init(&stBranch);
  dc_sb_init(&stParent);
  eRc = dc__trk_parse_branch(pstArgs, DM_TRUE, &stBranch, NULL, &bBranchDefaulted, pstErr);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__trk_parse_parent_key(pstArgs, pcKeyOpt, &stParent, NULL, pstErr);
  }
  if ((DC_ERR_OK == eRc) && (stParent.uLen > 0u))
  {
    eRc = dc__trk_check_parent_exists_pre(pstExec->pstCtx, dc_jget_project(pstArgs),
                                          stParent.pcData, pstErr);
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__trk_check_recurrence_pre(pstExec->pstCtx, dc_jget_project(pstArgs), pstArgs, &stRec,
                                       pstErr);
  }
  if (DC_ERR_OK == eRc)
  {
    stReq.pstExec = pstExec;
    stReq.pstArgs = pstArgs;
    stReq.pstStInfo = pstStInfo;
    stReq.pstRec = &stRec;
    stReq.pcBranch = (NULL != stBranch.pcData) ? stBranch.pcData : DC__TRK_BRANCH_DEFAULT;
    stReq.pcParentIssueKey = (NULL != stParent.pcData) ? stParent.pcData : "";
    stReq.pcKind = pcKind;
    stReq.bBranchDefaulted = bBranchDefaulted;
    eRc = dc__trk_create_commit(&stReq, ppstOut, pstErr);
  }
  dc_sb_free(&stParent);
  dc_sb_free(&stBranch);
  return eRc;
}

static dc_err_code_et dc__trk_patch(dm_in const dc_exec_ctx_st *pstExec,
                                    dm_in const dc_json_st *pstArgs,
                                    dm_in const dc_stage_info_st *pstStInfo,
                                    dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstArgs);
  const char *pcSid = dc_jget_str(pstArgs, "stage_id");
  const char *pcKey = dc_jget_str(pstArgs, "issue_key");
  const dc_json_st *pstAtt = NULL;
  dc_sb_st stBranch;
  dc_sb_st stParent;
  bool_t bHasBranch = DM_FALSE;
  bool_t bHasParent = DM_FALSE;
  dc_sb_st stLockPath;
  dc_sb_st stLogPath;
  dc_lock_guard_st stGuard;
  dc__trk_state_st stS;
  uint32 u32Idx = 0u;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pcKey) || ('\0' == pcKey[0]))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "missing issue_key");
  }
  eRc = dc__trk_validate_attachments(pstArgs, &pstAtt, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  eRc = dc__trk_validate_ext_fields(pstArgs, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  dc_sb_init(&stBranch);
  dc_sb_init(&stParent);
  eRc = dc__trk_parse_branch(pstArgs, DM_FALSE, &stBranch, &bHasBranch, NULL, pstErr);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__trk_parse_parent_key(pstArgs, pcKey, &stParent, &bHasParent, pstErr);
  }
  if ((DC_ERR_OK == eRc) && (DM_TRUE == bHasParent) && (stParent.uLen > 0u))
  {
    eRc = dc__trk_check_parent_exists_pre(pstExec->pstCtx, pcProj, stParent.pcData, pstErr);
  }
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stParent);
    dc_sb_free(&stBranch);
    return eRc;
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stLogPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, ".lock", &stLockPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, "tracker.jsonl", &stLogPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK == eRc)
  {
    eRc = dc__trk_load(pstStInfo->stStageDir.pcData, &stS, pstErr);
    if (DC_ERR_OK == eRc)
    {
      if (DM_FALSE == dc_idx_find(&stS.stIdx, pcKey, &u32Idx))
      {
        eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "issue not found: %s", pcKey);
      }
      else if (DM_TRUE == dc__issue_is_terminal(stS.pstIssues[u32Idx].eStatus))
      {
        eRc = dc_err_set(pstErr, DC_ERR_CONFLICT, "cannot patch %s issue: %s",
                         dc__issue_status_str(stS.pstIssues[u32Idx].eStatus), pcKey);
      }
      else
      {
        const dc__issue_st *pstCur = &stS.pstIssues[u32Idx];
        const dc_json_st *pstCapJ = dc_json_obj_get(pstArgs, "capability_scope");
        const dc_json_st *pstCmpJ = dc_json_obj_get(pstArgs, "compat_impact");
        bool_t bCrBlank = DM_FALSE;
        if ((NULL != pstCur->pcKind) && (0 == strcmp(pstCur->pcKind, "cr")))
        {
          if ((NULL != pstCapJ) && (DC_JSON_NULL != pstCapJ->eType) &&
              (0u == dc_utf8_trimmed_count(pstCapJ->u.stStr.pcData)))
          {
            eRc = dc_err_set(pstErr, DC_ERR_ARGS,
                             "cannot clear capability_scope on kind=cr issue: %s", pcKey);
            bCrBlank = DM_TRUE;
          }
          else if ((NULL != pstCmpJ) && (DC_JSON_NULL != pstCmpJ->eType) &&
                   (0u == dc_utf8_trimmed_count(pstCmpJ->u.stStr.pcData)))
          {
            eRc = dc_err_set(pstErr, DC_ERR_ARGS,
                             "cannot clear compat_impact on kind=cr issue: %s", pcKey);
            bCrBlank = DM_TRUE;
          }
        }
        if (DM_FALSE == bCrBlank)
        {
          dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pcProj, pcSid,
                                  "issue_patched"};
          dc_json_st *pstData = dc_json_new_obj();
          const dc_jpack_field_st astD[] = {
              DC_JP_S("issue_key", pcKey),
              DC_JP_OS("assignee_id", dc_jget_str(pstArgs, "assignee_id")),
              DC_JP_OS("severity", dc_jget_str(pstArgs, "severity")),
              DC_JP_OS("linked_tc_key", dc_jget_str(pstArgs, "linked_tc_key")),
              DC_JP_OS("linked_doc_id", dc_jget_str(pstArgs, "linked_doc_id")),
              DC_JP_OS("version_ref", dc_jget_str(pstArgs, "version_ref")),
              DC_JP_OS("repro_freq", dc_jget_str(pstArgs, "repro_freq")),
              DC_JP_OS("env", dc_jget_str(pstArgs, "env")),
              DC_JP_OS("actual", dc_jget_str(pstArgs, "actual")),
              DC_JP_OS("expected", dc_jget_str(pstArgs, "expected")),
              DC_JP_OS("capability_scope", dc_jget_str(pstArgs, "capability_scope")),
              DC_JP_OS("compat_impact", dc_jget_str(pstArgs, "compat_impact")),
              DC_JP_OS("acceptance_criteria", dc_jget_str(pstArgs, "acceptance_criteria")),
              DC_JP_OS("injected_stage", dc_jget_str(pstArgs, "injected_stage")),
              DC_JP_J("attachments", (NULL != pstAtt) ? dc_json_clone(pstAtt) : NULL),
          };
          (void)dc_jpack(pstData, astD, sizeof(astD) / sizeof(astD[0]));
          if (DM_TRUE == bHasBranch)
          {
            dc_jset_str(pstData, "branch", stBranch.pcData);
          }
          if (DM_TRUE == bHasParent)
          {
            dc_jset_str(pstData, "parent_issue_key",
                        (NULL != stParent.pcData) ? stParent.pcData : "");
          }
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
      dc__trk_state_free(&stS);
    }
    dc_lock_release(&stGuard);
  }
  dc_sb_free(&stLockPath);
  dc_sb_free(&stLogPath);
  dc_sb_free(&stParent);
  dc_sb_free(&stBranch);
  return eRc;
}

static dc_err_code_et dc__trk_next_status(dm_in dc__issue_status_et eCur, dm_in const char *pcAct,
                                          dm_in const char *pcCommit, dm_in const char *pcNote,
                                          dm_out dc__issue_status_et *peNext)
{
  if (0 == strcmp(pcAct, "submit_dev"))
  {
    if (DC_IS_OPEN != eCur)
    {
      return DC_ERR_CONFLICT;
    }
    if ((DM_FALSE == dc_id_valid_commit_sha(pcCommit)) || (0u == dc_utf8_trimmed_count(pcNote)))
    {
      return DC_ERR_ARGS;
    }
    *peNext = DC_IS_IN_REVIEW_QA;
    return DC_ERR_OK;
  }
  if (0 == strcmp(pcAct, "reporter_pass"))
  {
    if (DC_IS_IN_REVIEW_QA != eCur)
    {
      return DC_ERR_CONFLICT;
    }
    *peNext = DC_IS_VERIFIED;
    return DC_ERR_OK;
  }
  if (0 == strcmp(pcAct, "mark_committed"))
  {
    if (DC_IS_VERIFIED != eCur)
    {
      return DC_ERR_CONFLICT;
    }
    *peNext = DC_IS_CLOSED;
    return DC_ERR_OK;
  }
  if (0 == strcmp(pcAct, "reject"))
  {
    if ((DC_IS_IN_REVIEW_QA != eCur) && (DC_IS_VERIFIED != eCur))
    {
      return DC_ERR_CONFLICT;
    }
    if (0u == dc_utf8_trimmed_count(pcNote))
    {
      return DC_ERR_ARGS;
    }
    *peNext = DC_IS_OPEN;
    return DC_ERR_OK;
  }
  if (0 == strcmp(pcAct, "wontfix"))
  {
    if (DC_IS_OPEN != eCur)
    {
      return DC_ERR_CONFLICT;
    }
    if (0u == dc_utf8_trimmed_count(pcNote))
    {
      return DC_ERR_ARGS;
    }
    *peNext = DC_IS_WONTFIX;
    return DC_ERR_OK;
  }
  return DC_ERR_ARGS;
}

static dc_err_code_et dc__trk_transition(dm_in const dc_exec_ctx_st *pstExec,
                                         dm_in const dc_json_st *pstArgs,
                                         dm_in const dc_stage_info_st *pstStInfo,
                                         dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstArgs);
  const char *pcSid = dc_jget_str(pstArgs, "stage_id");
  const char *pcKey = NULL;
  const char *pcAct = NULL;
  const char *pcCommit = NULL;
  const char *pcNote = NULL;
  const char *pcInjStage = NULL;
  const dc_jfield_spec_st astSp[] = {
      {"issue_key", DC_JF_STR, &pcKey, 1u},
      {"action", DC_JF_STR, &pcAct, 1u},
      {"commit", DC_JF_OPT_STR, &pcCommit, 0u},
      {"note", DC_JF_OPT_STR, &pcNote, 0u},
      {"injected_stage", DC_JF_OPT_STR, &pcInjStage, 0u},
  };
  dc_sb_st stLockPath;
  dc_sb_st stLogPath;
  dc_lock_guard_st stGuard;
  dc__trk_state_st stS;
  uint32 u32Idx = 0u;
  dc_err_code_et eRc = dc_jextract(pstArgs, astSp, sizeof(astSp) / sizeof(astSp[0]), pstErr);

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((NULL != pcInjStage) && ('\0' != pcInjStage[0]) &&
      (DM_FALSE == dc__trk_injected_stage_valid(pcInjStage)))
  {
    (void)dc_err_set(pstErr, DC_ERR_ARGS, "invalid injected_stage: %s", pcInjStage);
    dc_err_hint(pstErr, "injected_stage must be one of: S1|S2|S4|S5a|ENV");
    return DC_ERR_ARGS;
  }
  dc_sb_init(&stLockPath);
  dc_sb_init(&stLogPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, ".lock", &stLockPath);
  (void)dc_path_stage_file(pstStInfo->stStageDir.pcData, "tracker.jsonl", &stLogPath);
  eRc = dc_lock_acquire(stLockPath.pcData, &stGuard, pstErr);
  if (DC_ERR_OK != eRc)
  {
    goto done;
  }
  eRc = dc__trk_load(pstStInfo->stStageDir.pcData, &stS, pstErr);
  if (DC_ERR_OK != eRc)
  {
    dc_lock_release(&stGuard);
    goto done;
  }
  if (DM_FALSE == dc_idx_find(&stS.stIdx, pcKey, &u32Idx))
  {
    eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "issue not found: %s", pcKey);
  }
  else
  {
    dc__issue_status_et eCur = stS.pstIssues[u32Idx].eStatus;
    dc__issue_status_et eNext = eCur;
    eRc = dc__trk_next_status(eCur, pcAct, pcCommit, pcNote, &eNext);
    if (DC_ERR_CONFLICT == eRc)
    {
      eRc = dc_err_set(pstErr, DC_ERR_CONFLICT,
                       "illegal tracker transition: status '%s' cannot perform '%s'",
                       dc__issue_status_str(eCur), pcAct);
    }
    else if (DC_ERR_ARGS == eRc)
    {
      eRc = dc_err_set(
          pstErr, DC_ERR_ARGS,
          "invalid transition action, commit (must be 7-40 hex), or missing required note");
    }
    else
    {
      dc_ev_meta_st stMeta = {pstExec->pstCtx->acDevice, pstExec->pcActor, pcProj, pcSid,
                              "issue_transitioned"};
      dc_json_st *pstData = dc_json_new_obj();
      const dc_jpack_field_st astD[] = {
          DC_JP_S("issue_key", pcKey),
          DC_JP_S("action", pcAct),
          DC_JP_S("from_status", dc__issue_status_str(eCur)),
          DC_JP_S("to_status", dc__issue_status_str(eNext)),
          DC_JP_S("commit", (NULL != pcCommit) ? pcCommit : ""),
          DC_JP_S("note", (NULL != pcNote) ? pcNote : ""),
          DC_JP_OS("injected_stage", pcInjStage),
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
  dc__trk_state_free(&stS);
  dc_lock_release(&stGuard);
done:
  dc_sb_free(&stLockPath);
  dc_sb_free(&stLogPath);
  return eRc;
}

static bool_t dc__trk_match_filter(dm_in const dc__issue_st *pstI, dm_in const dc_json_st *pstArgs)
{
  const char *pcSt = dc_jget_str(pstArgs, "status");
  const char *pcSev = dc_jget_str(pstArgs, "severity");
  const char *pcAssign = dc_jget_str(pstArgs, "assignee_id");
  const char *pcRep = dc_jget_str(pstArgs, "reporter_id");
  const char *pcArea = dc_jget_str(pstArgs, "area");
  const char *pcBranch = dc_jget_str(pstArgs, "branch");
  const char *pcParent = dc_jget_str(pstArgs, "parent_issue_key");
  const char *pcKind = dc_jget_str(pstArgs, "kind");
  const char *pcInj = dc_jget_str(pstArgs, "injected_stage");

  if ((NULL == pcAssign) || ('\0' == pcAssign[0]))
  {
    pcAssign = dc_jget_str(pstArgs, "assignee");
  }
  if ((NULL == pcRep) || ('\0' == pcRep[0]))
  {
    pcRep = dc_jget_str(pstArgs, "reporter");
  }
  if ((NULL != pcSt) && ('\0' != pcSt[0]) &&
      (0 != strcmp(dc__issue_status_str(pstI->eStatus), pcSt)))
  {
    return DM_FALSE;
  }
  if ((NULL != pcSev) && ('\0' != pcSev[0]) &&
      ((NULL == pstI->pcSeverity) || (0 != strcmp(pstI->pcSeverity, pcSev))))
  {
    return DM_FALSE;
  }
  if ((NULL != pcAssign) && ('\0' != pcAssign[0]) &&
      ((NULL == pstI->pcAssigneeId) || (0 != strcmp(pstI->pcAssigneeId, pcAssign))))
  {
    return DM_FALSE;
  }
  if ((NULL != pcRep) && ('\0' != pcRep[0]) &&
      ((NULL == pstI->pcReporterId) || (0 != strcmp(pstI->pcReporterId, pcRep))))
  {
    return DM_FALSE;
  }
  if ((NULL != pcArea) && ('\0' != pcArea[0]) &&
      ((NULL == pstI->pcArea) || (0 != strcmp(pstI->pcArea, pcArea))))
  {
    return DM_FALSE;
  }
  if ((NULL != pcBranch) && ('\0' != pcBranch[0]) &&
      ((NULL == pstI->pcBranch) || (0 != strcmp(pstI->pcBranch, pcBranch))))
  {
    return DM_FALSE;
  }
  if ((NULL != pcParent) && ('\0' != pcParent[0]) &&
      ((NULL == pstI->pcParentIssueKey) || (0 != strcmp(pstI->pcParentIssueKey, pcParent))))
  {
    return DM_FALSE;
  }
  if ((NULL != pcKind) && ('\0' != pcKind[0]))
  {
    const char *pcCurKind = ((NULL != pstI->pcKind) && ('\0' != pstI->pcKind[0])) ? pstI->pcKind
                                                                                  : "bug";
    if (0 != strcmp(pcCurKind, pcKind))
    {
      return DM_FALSE;
    }
  }
  if ((NULL != pcInj) && ('\0' != pcInj[0]) &&
      ((NULL == pstI->pcInjectedStage) || (0 != strcmp(pstI->pcInjectedStage, pcInj))))
  {
    return DM_FALSE;
  }
  return DM_TRUE;
}

typedef struct
{
  int64 i64ClosedP0P1;
  int64 i64S1;
  int64 i64S2;
  int64 i64S4;
  int64 i64S5a;
  int64 i64Env;
  int64 i64Unattr;
} dc__trk_pce_acc_st;

static void dc__trk_pce_count(dm_io dc__trk_pce_acc_st *pstAcc, dm_in const dc__issue_st *pstI)
{
  const char *pcKind = ((NULL != pstI->pcKind) && ('\0' != pstI->pcKind[0])) ? pstI->pcKind : "bug";
  const char *pcSev = (NULL != pstI->pcSeverity) ? pstI->pcSeverity : "";
  const char *pcInj = (NULL != pstI->pcInjectedStage) ? pstI->pcInjectedStage : "";

  if ((DC_IS_CLOSED != pstI->eStatus) || (0 != strcmp(pcKind, "bug")))
  {
    return;
  }
  if ((0 != strcmp(pcSev, "P0")) && (0 != strcmp(pcSev, "P1")))
  {
    return;
  }
  pstAcc->i64ClosedP0P1++;
  if (0 == strcmp(pcInj, "S1"))
  {
    pstAcc->i64S1++;
  }
  else if (0 == strcmp(pcInj, "S2"))
  {
    pstAcc->i64S2++;
  }
  else if (0 == strcmp(pcInj, "S4"))
  {
    pstAcc->i64S4++;
  }
  else if (0 == strcmp(pcInj, "S5a"))
  {
    pstAcc->i64S5a++;
  }
  else if (0 == strcmp(pcInj, "ENV"))
  {
    pstAcc->i64Env++;
  }
  else
  {
    pstAcc->i64Unattr++;
  }
  return;
}

static dc_json_st *dc__trk_pce_to_json(dm_in const dc__trk_pce_acc_st *pstAcc)
{
  dc_json_st *pstObj = dc_json_new_obj();
  const dc_jpack_field_st astF[] = {
      DC_JP_I("closed_p0_p1_bugs", pstAcc->i64ClosedP0P1),
      DC_JP_I("S1", pstAcc->i64S1),
      DC_JP_I("S2", pstAcc->i64S2),
      DC_JP_I("S4", pstAcc->i64S4),
      DC_JP_I("S5a", pstAcc->i64S5a),
      DC_JP_I("ENV", pstAcc->i64Env),
      DC_JP_I("unattributed", pstAcc->i64Unattr),
  };

  (void)dc_jpack(pstObj, astF, sizeof(astF) / sizeof(astF[0]));
  return pstObj;
}

static void dc__trk_append_stage_issues(dm_in const char *pcStageDir, dm_in const char *pcStageId,
                                        dm_in const dc_json_st *pstArgs, dm_io dc_json_st *pstArr,
                                        dm_io dc__trk_pce_acc_st *pstPce)
{
  dc__trk_state_st stS;
  dc_error_st stIgn;
  size_t uIdx = 0u;

  dc_err_clear(&stIgn);
  if (DC_ERR_OK != dc__trk_load(pcStageDir, &stS, &stIgn))
  {
    return;
  }
  for (uIdx = 0u; uIdx < stS.uLen; uIdx++)
  {
    if (DM_TRUE == dc__trk_match_filter(&stS.pstIssues[uIdx], pstArgs))
    {
      dc_json_st *pstRow = dc__issue_to_json(&stS.pstIssues[uIdx], DM_FALSE);
      dc_jset_str(pstRow, "stage_id", pcStageId);
      (void)dc_json_arr_push(pstArr, pstRow);
      if (NULL != pstPce)
      {
        dc__trk_pce_count(pstPce, &stS.pstIssues[uIdx]);
      }
    }
  }
  dc__trk_state_free(&stS);
  return;
}

static dc_err_code_et dc__trk_list_cross_stage(dm_in const dc_exec_ctx_st *pstExec,
                                               dm_in const dc_json_st *pstArgs,
                                               dm_out dc_json_st **ppstOut,
                                               dm_out dc_error_st *pstErr)
{
  const char *pcProj = dc_jget_project(pstArgs);
  dc_sv_st stStageIds;
  dc_json_st *pstOut = NULL;
  dc_json_st *pstArr = NULL;
  dc__trk_pce_acc_st stPce;
  size_t uIdx = 0u;
  dc_err_code_et eRc = dc_scope_list_project_stages(pstExec->pstCtx, pcProj, &stStageIds, pstErr);

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  memset(&stPce, 0, sizeof(stPce));
  pstOut = dc_json_new_obj();
  pstArr = dc_json_new_arr();
  for (uIdx = 0u; uIdx < stStageIds.uLen; uIdx++)
  {
    dc_sb_st stDir;
    dc_sb_init(&stDir);
    (void)dc_path_stage_dir(pstExec->pstCtx->pcDataDir, pcProj, stStageIds.ppcItems[uIdx], &stDir);
    dc__trk_append_stage_issues(stDir.pcData, stStageIds.ppcItems[uIdx], pstArgs, pstArr, &stPce);
    dc_sb_free(&stDir);
  }
  dc_sv_free(&stStageIds);
  (void)dc_json_obj_set(pstOut, "issues", pstArr);
  (void)dc_json_obj_set(pstOut, "pce_summary", dc__trk_pce_to_json(&stPce));
  *ppstOut = pstOut;
  return DC_ERR_OK;
}

static dc_err_code_et dc__trk_query(dm_in const char *pcAction, dm_in const dc_json_st *pstArgs,
                                    dm_in const dc_stage_info_st *pstStInfo,
                                    dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  dc__trk_state_st stS;
  dc_err_code_et eRc = dc__trk_load(pstStInfo->stStageDir.pcData, &stS, pstErr);
  size_t uIdx = 0u;

  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (0 == strcmp(pcAction, "tracker.list"))
  {
    const char *pcSid = dc_jget_str(pstArgs, "stage_id");
    dc_json_st *pstOut = dc_json_new_obj();
    dc_json_st *pstArr = dc_json_new_arr();
    dc__trk_pce_acc_st stPce;
    memset(&stPce, 0, sizeof(stPce));
    for (uIdx = 0u; uIdx < stS.uLen; uIdx++)
    {
      if (DM_FALSE == dc__trk_match_filter(&stS.pstIssues[uIdx], pstArgs))
      {
        continue;
      }
      {
        dc_json_st *pstRow = dc__issue_to_json(&stS.pstIssues[uIdx], DM_FALSE);
        if (NULL != pcSid)
        {
          dc_jset_str(pstRow, "stage_id", pcSid);
        }
        (void)dc_json_arr_push(pstArr, pstRow);
        dc__trk_pce_count(&stPce, &stS.pstIssues[uIdx]);
      }
    }
    (void)dc_json_obj_set(pstOut, "issues", pstArr);
    (void)dc_json_obj_set(pstOut, "pce_summary", dc__trk_pce_to_json(&stPce));
    *ppstOut = pstOut;
  }
  else if (0 == strcmp(pcAction, "tracker.get"))
  {
    const char *pcKey = dc_jget_str(pstArgs, "issue_key");
    uint32 u32Idx = 0u;
    if ((NULL == pcKey) || (DM_FALSE == dc_idx_find(&stS.stIdx, pcKey, &u32Idx)))
    {
      eRc =
          dc_err_set(pstErr, DC_ERR_NOT_FOUND, "issue not found: %s", (NULL != pcKey) ? pcKey : "");
    }
    else
    {
      *ppstOut = dc__issue_to_json(&stS.pstIssues[u32Idx], DM_TRUE);
    }
  }
  dc__trk_state_free(&stS);
  return eRc;
}

dc_err_code_et dc_mod_tracker_dispatch(dm_in const dc_exec_ctx_st *pstExec,
                                       dm_in const char *pcAction, dm_in const dc_json_st *pstArgs,
                                       dm_out dc_json_st **ppstOut, dm_out dc_error_st *pstErr)
{
  const char *pcSid = dc_jget_str(pstArgs, "stage_id");
  bool_t bReadOnly =
      (0 == strcmp(pcAction, "tracker.list")) || (0 == strcmp(pcAction, "tracker.get"));
  dc_stage_ref_st stRef = {dc_jget_project(pstArgs), pcSid, bReadOnly ? DM_FALSE : DM_TRUE};
  dc_stage_info_st stInfo;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((0 == strcmp(pcAction, "tracker.list")) && ((NULL == pcSid) || ('\0' == pcSid[0])))
  {
    return dc__trk_list_cross_stage(pstExec, pstArgs, ppstOut, pstErr);
  }
  eRc = dc_scope_check_stage(pstExec->pstCtx, &stRef, &stInfo, pstErr);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DM_TRUE == bReadOnly)
  {
    eRc = dc__trk_query(pcAction, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else if (0 == strcmp(pcAction, "tracker.create"))
  {
    eRc = dc__trk_create(pstExec, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else if (0 == strcmp(pcAction, "tracker.patch"))
  {
    eRc = dc__trk_patch(pstExec, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else if (0 == strcmp(pcAction, "tracker.transition"))
  {
    eRc = dc__trk_transition(pstExec, pstArgs, &stInfo, ppstOut, pstErr);
  }
  else
  {
    eRc = dc_err_set(pstErr, DC_ERR_NOT_FOUND, "unknown tracker action: %s", pcAction);
  }
  dc_stage_info_free(&stInfo);
  return eRc;
}
