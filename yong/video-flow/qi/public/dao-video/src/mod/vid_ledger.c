/**
 ******************************************************************************
 * @file    vid_ledger.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   模块 5：spend-ledger/1 防溢出整数微单位三核对 + S8 发布包 6 件套检查
 *          （闭环 TC-VID-09 与 W5D-04）。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <string.h> /* strcmp / strlen */

typedef struct
{
  const char *pcId;
  const dv_json_st *pstServices;
  const dv_json_st *pstUses;
  bool_t bHasMaxReq;
  int64 i64MaxReq;
  bool_t bHasLimit;
  int64 i64LimitMicro;
  const char *pcLimitUnit;
  const char *pcSeenUnit;
  int64 i64ReqUsed;
  int64 i64ActualMicro;
  int64 i64PendingMicro;
} dv__auth_st;

static void dv__ledger_issue(dm_io dv_json_st *pstArr, dm_in const char *pcCode,
                             dm_in const char *pcLevel, dm_in const char *pcRef,
                             dm_in const char *pcMsg)
{
  dv_json_st *pstIt = dv_json_new_obj();

  dv_jset_str(pstIt, "code", pcCode);
  dv_jset_str(pstIt, "level", pcLevel);
  dv_jset_str(pstIt, "ref", (NULL != pcRef) ? pcRef : "");
  dv_jset_str(pstIt, "message", (NULL != pcMsg) ? pcMsg : "");
  (void)dv_json_arr_push(pstArr, pstIt);
  return;
}

static bool_t dv__jarr_has_str(dm_in const dv_json_st *pstArr, dm_in const char *pcVal)
{
  size_t uI = 0u;

  if ((NULL == pstArr) || (DV_JSON_ARR != pstArr->eType) || (NULL == pcVal))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
  {
    const dv_json_st *pstIt = pstArr->u.stArr.ppstItems[uI];
    if ((NULL != pstIt) && (DV_JSON_STR == pstIt->eType) && (0 == strcmp(pstIt->u.pcStr, pcVal)))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dv__parse_money_obj(dm_in const dv_json_st *pstObj, dm_out int64 *pi64Micro,
                                  dm_out const char **ppcUnit)
{
  const dv_json_st *pstAmt = NULL;
  const char *pcUnit = NULL;

  *pi64Micro = 0;
  *ppcUnit = NULL;
  if ((NULL == pstObj) || (DV_JSON_OBJ != pstObj->eType))
  {
    return DM_FALSE;
  }
  pstAmt = dv_json_obj_get(pstObj, "amount");
  pcUnit = dv_jget_str(pstObj, "unit");
  if ((NULL == pstAmt) || ((DV_JSON_INT != pstAmt->eType) && (DV_JSON_FLOAT != pstAmt->eType)) ||
      (NULL == pcUnit) || ('\0' == pcUnit[0]))
  {
    return DM_FALSE;
  }
  if (DM_FALSE == dv_parse_micro_amount(pstAmt->u.stNum.acRaw, pi64Micro))
  {
    return DM_FALSE;
  }
  *ppcUnit = pcUnit;
  return DM_TRUE;
}

static bool_t dv__valid_status(dm_in const char *pcStatus, dm_out bool_t *pbCounted)
{
  *pbCounted = DM_FALSE;
  if (NULL == pcStatus)
  {
    return DM_FALSE;
  }
  if ((0 == strcmp(pcStatus, "submitted")) || (0 == strcmp(pcStatus, "done")) ||
      (0 == strcmp(pcStatus, "failed")) || (0 == strcmp(pcStatus, "unknown")))
  {
    *pbCounted = DM_TRUE;
    return DM_TRUE;
  }
  if ((0 == strcmp(pcStatus, "planned")) || (0 == strcmp(pcStatus, "cancelled")))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

static dv__auth_st *dv__find_auth(dm_io dv__auth_st *pstAuths, dm_in size_t uLen,
                                  dm_in const char *pcId)
{
  size_t uI = 0u;

  if (NULL == pcId)
  {
    return NULL;
  }
  for (uI = 0u; uI < uLen; uI++)
  {
    if (0 == strcmp(pstAuths[uI].pcId, pcId))
    {
      return &pstAuths[uI];
    }
  }
  return NULL;
}

static void dv__load_auths(dm_in const dv_json_st *pstArr, dm_out dv__auth_st **ppstOut,
                           dm_out size_t *puLenOut, dm_io dv_json_st *pstIssues)
{
  dv__auth_st *pstAuths = NULL;
  size_t uCnt = 0u;
  size_t uI = 0u;

  *ppstOut = NULL;
  *puLenOut = 0u;
  if ((NULL == pstArr) || (DV_JSON_ARR != pstArr->eType) || (0u == pstArr->u.stArr.uLen))
  {
    return;
  }
  pstAuths =
      (dv__auth_st *)dv_mem_calloc(pstArr->u.stArr.uLen, sizeof(dv__auth_st), DV_MEM_TAG_LEDGER);
  if (NULL == pstAuths)
  {
    return;
  }
  for (uI = 0u; uI < pstArr->u.stArr.uLen; uI++)
  {
    const dv_json_st *pstA = pstArr->u.stArr.ppstItems[uI];
    const char *pcId = dv_jget_str(pstA, "id");
    const dv_json_st *pstSrv = dv_json_obj_get(pstA, "services");
    const dv_json_st *pstEv = dv_json_obj_get(pstA, "evidence");
    const dv_json_st *pstLim = dv_json_obj_get(pstA, "credit_limit");
    bool_t bEvOk = (NULL != pstEv) && (DV_JSON_NULL != pstEv->eType) &&
                   !((DV_JSON_STR == pstEv->eType) && ('\0' == pstEv->u.pcStr[0]));

    if ((NULL == pcId) || ('\0' == pcId[0]) || (NULL != dv__find_auth(pstAuths, uCnt, pcId)) ||
        (NULL == pstSrv) || (DV_JSON_ARR != pstSrv->eType) || (0u == pstSrv->u.stArr.uLen) ||
        (DM_FALSE == bEvOk))
    {
      dv__ledger_issue(pstIssues, "LEDGER_AUTH_INVALID", "block", (NULL != pcId) ? pcId : "",
                       "authorization missing unique id, non-empty services[], or evidence");
      continue;
    }
    pstAuths[uCnt].pcId = pcId;
    pstAuths[uCnt].pstServices = pstSrv;
    pstAuths[uCnt].pstUses = dv_json_obj_get(pstA, "uses");
    pstAuths[uCnt].bHasMaxReq = dv_jget_i64(pstA, "max_requests", &pstAuths[uCnt].i64MaxReq);
    if ((NULL != pstLim) && (DV_JSON_NULL != pstLim->eType))
    {
      if (DM_FALSE ==
          dv__parse_money_obj(pstLim, &pstAuths[uCnt].i64LimitMicro, &pstAuths[uCnt].pcLimitUnit))
      {
        dv__ledger_issue(pstIssues, "LEDGER_AMOUNT_INVALID", "block", pcId,
                         "invalid authorization credit_limit amount/unit");
      }
      else
      {
        pstAuths[uCnt].bHasLimit = DM_TRUE;
        pstAuths[uCnt].pcSeenUnit = pstAuths[uCnt].pcLimitUnit;
      }
    }
    uCnt++;
  }
  *ppstOut = pstAuths;
  *puLenOut = uCnt;
  return;
}

static void dv__check_one_request(dm_in const dv_json_st *pstR, dm_io dv__auth_st *pstAuths,
                                  dm_in size_t uAuthLen, dm_io dv_sv_st *pstSeenIds,
                                  dm_io dv_json_st *pstIssues)
{
  const char *pcId = dv_jget_str(pstR, "id");
  const char *pcStatus = dv_jget_str(pstR, "status");
  const dv_json_st *pstQNode = dv_json_obj_get(pstR, "quote");
  const dv_json_st *pstANode = dv_json_obj_get(pstR, "actual");
  bool_t bCounted = DM_FALSE;
  bool_t bHasQuote = DM_FALSE;
  bool_t bHasActual = DM_FALSE;
  int64 i64Quote = 0;
  int64 i64Actual = 0;
  const char *pcQUnit = NULL;
  const char *pcAUnit = NULL;
  dv__auth_st *pstAuth = NULL;

  if ((NULL == pcId) || ('\0' == pcId[0]) || (DM_TRUE == dv_sv_contains(pstSeenIds, pcId)))
  {
    dv__ledger_issue(pstIssues, "LEDGER_DUP_REQUEST_ID", "block", (NULL != pcId) ? pcId : "",
                     "request id missing or duplicated");
    return;
  }
  (void)dv_sv_push(pstSeenIds, pcId);
  if (DM_FALSE == dv__valid_status(pcStatus, &bCounted))
  {
    dv__ledger_issue(pstIssues, "LEDGER_INVALID_STATUS", "block", pcId, "invalid request status");
    return;
  }
  if (0 == strcmp(pcStatus, "unknown"))
  {
    dv__ledger_issue(pstIssues, "LEDGER_UNKNOWN_STATUS", "block", pcId,
                     "request status is unknown; resolve billing result before proceeding");
  }
  if ((0 == strcmp(pcStatus, "done")) && ((NULL == pstANode) || (DV_JSON_NULL == pstANode->eType)))
  {
    dv__ledger_issue(pstIssues, "LEDGER_DONE_MISSING_ACTUAL", "warn", pcId,
                     "request is done without actual charge recorded");
  }
  if (0 == strcmp(pcStatus, "cancelled"))
  {
    return;
  }
  pstAuth = dv__find_auth(pstAuths, uAuthLen, dv_jget_str(pstR, "authorization"));
  if (NULL == pstAuth)
  {
    dv__ledger_issue(pstIssues, "LEDGER_NO_AUTH", "block", pcId, "missing valid authorization");
    return;
  }
  if (DM_FALSE == dv__jarr_has_str(pstAuth->pstServices, dv_jget_str(pstR, "service")))
  {
    dv__ledger_issue(pstIssues, "LEDGER_OUT_OF_SCOPE", "block", pcId,
                     "service not in authorization services[]");
  }
  if ((NULL != pstAuth->pstUses) && (DV_JSON_ARR == pstAuth->pstUses->eType) &&
      (pstAuth->pstUses->u.stArr.uLen > 0u) &&
      (DM_FALSE == dv__jarr_has_str(pstAuth->pstUses, dv_jget_str(pstR, "use"))))
  {
    dv__ledger_issue(pstIssues, "LEDGER_OUT_OF_SCOPE", "block", pcId,
                     "use not in authorization uses[]");
  }
  if ((NULL == pstQNode) || (DV_JSON_NULL == pstQNode->eType))
  {
    dv__ledger_issue(pstIssues, "LEDGER_MISSING_QUOTE", "block", pcId, "missing pre-submit quote");
  }
  else if (DM_FALSE == dv__parse_money_obj(pstQNode, &i64Quote, &pcQUnit))
  {
    dv__ledger_issue(pstIssues, "LEDGER_AMOUNT_INVALID", "block", pcId, "invalid quote amount");
  }
  else
  {
    bHasQuote = DM_TRUE;
  }
  if ((NULL != pstANode) && (DV_JSON_NULL != pstANode->eType))
  {
    if (DM_FALSE == dv__parse_money_obj(pstANode, &i64Actual, &pcAUnit))
    {
      dv__ledger_issue(pstIssues, "LEDGER_AMOUNT_INVALID", "block", pcId, "invalid actual amount");
    }
    else
    {
      bHasActual = DM_TRUE;
    }
  }
  if ((DM_TRUE == bHasQuote) && (DM_TRUE == bHasActual) && (0 != strcmp(pcQUnit, pcAUnit)))
  {
    dv__ledger_issue(pstIssues, "LEDGER_UNIT_MISMATCH", "block", pcId,
                     "actual.unit differs from quote.unit");
  }
  if (DM_TRUE == bHasQuote)
  {
    if (NULL == pstAuth->pcSeenUnit)
    {
      pstAuth->pcSeenUnit = pcQUnit;
    }
    else if (0 != strcmp(pstAuth->pcSeenUnit, pcQUnit))
    {
      dv__ledger_issue(pstIssues, "LEDGER_UNIT_MISMATCH", "block", pcId,
                       "quote.unit differs from authorization currency unit");
    }
  }
  if ((DM_TRUE == bHasActual) && (NULL != pstAuth->pcSeenUnit) &&
      (0 != strcmp(pstAuth->pcSeenUnit, pcAUnit)))
  {
    dv__ledger_issue(pstIssues, "LEDGER_UNIT_MISMATCH", "block", pcId,
                     "actual.unit differs from authorization currency unit");
  }
  if ((DM_TRUE == bHasQuote) && (DM_TRUE == bHasActual) &&
      (DM_TRUE == dv_overrun_gt_130pct(i64Actual, i64Quote)))
  {
    const char *pcAppr = dv_jget_str(pstR, "overrun_approved_quote");
    if ((NULL == pcAppr) || (dv_utf8_trimmed_char_count(pcAppr) < 2u))
    {
      dv__ledger_issue(pstIssues, "LEDGER_OVERRUN_UNAPPROVED", "block", pcId,
                       "actual exceeds quote > 130% without overrun_approved_quote (>= 2 chars)");
    }
  }
  if (DM_TRUE == bCounted)
  {
    pstAuth->i64ReqUsed++;
    if (DM_TRUE == bHasActual)
    {
      if (DM_FALSE ==
          dv_checked_add_i64(pstAuth->i64ActualMicro, i64Actual, &pstAuth->i64ActualMicro))
      {
        dv__ledger_issue(pstIssues, "LEDGER_AMOUNT_OVERFLOW", "block", pcId,
                         "actual total int64 overflow");
      }
    }
    else if (DM_TRUE == bHasQuote)
    {
      if (DM_FALSE ==
          dv_checked_add_i64(pstAuth->i64PendingMicro, i64Quote, &pstAuth->i64PendingMicro))
      {
        dv__ledger_issue(pstIssues, "LEDGER_AMOUNT_OVERFLOW", "block", pcId,
                         "pending quote total int64 overflow");
      }
    }
  }
  return;
}

dv_err_code_et dv_ledger_check_file(dm_in const char *pcPath, dm_out dv_json_st **ppstOut,
                                    dm_out dv_error_st *pstErr)
{
  dv_json_st *pstDoc = NULL;
  const char *pcSchema = NULL;
  dv__auth_st *pstAuths = NULL;
  size_t uAuthLen = 0u;
  const dv_json_st *pstReqs = NULL;
  dv_sv_st stSeenIds;
  dv_json_st *pstIssues = NULL;
  dv_json_st *pstSummary = NULL;
  dv_json_st *pstOut = NULL;
  bool_t bBlocked = DM_FALSE;
  size_t uI = 0u;
  dv_err_code_et eRc = dv_json_parse_file(pcPath, DV_MAX_LEDGER_BYTES, &pstDoc, pstErr);

  if (DV_ERR_OK != eRc)
  {
    return eRc;
  }
  pcSchema = dv_jget_str(pstDoc, "schema");
  if ((NULL == pcSchema) || (0 != strcmp(pcSchema, "spend-ledger/1")))
  {
    dv_json_free(pstDoc);
    return dv_err_set(pstErr, DV_ERR_ARGS, "spend ledger schema must be 'spend-ledger/1'");
  }
  pstIssues = dv_json_new_arr();
  dv__load_auths(dv_json_obj_get(pstDoc, "authorizations"), &pstAuths, &uAuthLen, pstIssues);
  dv_sv_init(&stSeenIds);
  pstReqs = dv_json_obj_get(pstDoc, "requests");
  if ((NULL != pstReqs) && (DV_JSON_ARR == pstReqs->eType))
  {
    for (uI = 0u; uI < pstReqs->u.stArr.uLen; uI++)
    {
      dv__check_one_request(pstReqs->u.stArr.ppstItems[uI], pstAuths, uAuthLen, &stSeenIds,
                            pstIssues);
    }
  }
  dv_sv_free(&stSeenIds);

  pstSummary = dv_json_new_arr();
  for (uI = 0u; uI < uAuthLen; uI++)
  {
    dv_json_st *pstRow = dv_json_new_obj();
    int64 i64Tot = 0;
    char acAct[40];
    char acPend[40];

    dv_format_micro(pstAuths[uI].i64ActualMicro, acAct);
    dv_format_micro(pstAuths[uI].i64PendingMicro, acPend);
    dv_jset_str(pstRow, "authorization", pstAuths[uI].pcId);
    dv_jset_int(pstRow, "requests_used", pstAuths[uI].i64ReqUsed);
    dv_jset_str(pstRow, "spend_actual", acAct);
    dv_jset_str(pstRow, "spend_pending_quote", acPend);
    if (DM_TRUE == pstAuths[uI].bHasMaxReq)
    {
      dv_jset_int(pstRow, "max_requests", pstAuths[uI].i64MaxReq);
      if (pstAuths[uI].i64ReqUsed > pstAuths[uI].i64MaxReq)
      {
        dv__ledger_issue(pstIssues, "LEDGER_LIMIT_EXCEEDED", "block", pstAuths[uI].pcId,
                         "requests_used exceeds max_requests");
      }
    }
    if (DM_FALSE ==
        dv_checked_add_i64(pstAuths[uI].i64ActualMicro, pstAuths[uI].i64PendingMicro, &i64Tot))
    {
      dv__ledger_issue(pstIssues, "LEDGER_AMOUNT_OVERFLOW", "block", pstAuths[uI].pcId,
                       "authorization spend total overflow");
    }
    else if ((DM_TRUE == pstAuths[uI].bHasLimit) && (i64Tot > pstAuths[uI].i64LimitMicro))
    {
      dv__ledger_issue(pstIssues, "LEDGER_LIMIT_EXCEEDED", "block", pstAuths[uI].pcId,
                       "total spend + pending quote exceeds credit_limit");
    }
    (void)dv_json_arr_push(pstSummary, pstRow);
  }
  for (uI = 0u; uI < pstIssues->u.stArr.uLen; uI++)
  {
    const char *pcLvl = dv_jget_str(pstIssues->u.stArr.ppstItems[uI], "level");
    if ((NULL != pcLvl) && (0 == strcmp(pcLvl, "block")))
    {
      bBlocked = DM_TRUE;
      break;
    }
  }
  dv_mem_free(pstAuths);
  dv_json_free(pstDoc);

  pstOut = dv_json_new_obj();
  dv_jset_str(pstOut, "schema", "spend-check/1");
  dv_jset_bool(pstOut, "pass", (DM_FALSE == bBlocked) ? DM_TRUE : DM_FALSE);
  dv_jset_bool(pstOut, "blocked", bBlocked);
  (void)dv_json_obj_set(pstOut, "authorizations", pstSummary);
  (void)dv_json_obj_set(pstOut, "findings", pstIssues);
  *ppstOut = pstOut;
  return (DM_FALSE == bBlocked) ? DV_ERR_OK : DV_ERR_GATE_FAIL;
}

/* ==========================================================================
 * 2. S8 发布包 6 件套完整性检查（video/subtitle/cover/copy/qa_report/manifest）
 * ========================================================================== */

static bool_t dv__slot_ext_ok(dm_in size_t uSlot, dm_in const char *pcPath)
{
  switch (uSlot)
  {
  case 0u:
    return (dv_str_ends_with_ci(pcPath, ".mp4") || dv_str_ends_with_ci(pcPath, ".mov")) ? DM_TRUE
                                                                                        : DM_FALSE;
  case 1u:
    return (dv_str_ends_with_ci(pcPath, ".srt") || dv_str_ends_with_ci(pcPath, ".ass")) ? DM_TRUE
                                                                                        : DM_FALSE;
  case 2u:
    return (dv_str_ends_with_ci(pcPath, ".png") || dv_str_ends_with_ci(pcPath, ".jpg") ||
            dv_str_ends_with_ci(pcPath, ".jpeg") || dv_str_ends_with_ci(pcPath, ".webp"))
               ? DM_TRUE
               : DM_FALSE;
  case 3u:
    return (dv_str_ends_with_ci(pcPath, ".md") || dv_str_ends_with_ci(pcPath, ".txt")) ? DM_TRUE
                                                                                       : DM_FALSE;
  case 4u:
    return (dv_str_ends_with_ci(pcPath, ".json") || dv_str_ends_with_ci(pcPath, ".md")) ? DM_TRUE
                                                                                        : DM_FALSE;
  case 5u:
    return dv_str_ends_with_ci(pcPath, "manifest.json");
  default:
    return DM_FALSE;
  }
}

typedef struct
{
  const char *pcDir;
  dv_sb_st astPaths[6];
} dv__pack_scan_st;

static int dv__pack_scan_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dv__pack_scan_st *pstS = (dv__pack_scan_st *)pvUser;

  if (DV_DIRENT_DIR == iType)
  {
    return 0;
  }
  if ((0u == pstS->astPaths[5].uLen) && (0 == dv_strcasecmp(pcName, "manifest.json")))
  {
    (void)dv_plat_path_join(&pstS->astPaths[5], pstS->pcDir, pcName);
  }
  else if ((0u == pstS->astPaths[0].uLen) && (DM_TRUE == dv__slot_ext_ok(0u, pcName)))
  {
    (void)dv_plat_path_join(&pstS->astPaths[0], pstS->pcDir, pcName);
  }
  else if ((0u == pstS->astPaths[1].uLen) && (DM_TRUE == dv__slot_ext_ok(1u, pcName)))
  {
    (void)dv_plat_path_join(&pstS->astPaths[1], pstS->pcDir, pcName);
  }
  else if ((0u == pstS->astPaths[2].uLen) && (DM_TRUE == dv__slot_ext_ok(2u, pcName)))
  {
    (void)dv_plat_path_join(&pstS->astPaths[2], pstS->pcDir, pcName);
  }
  else if ((0u == pstS->astPaths[4].uLen) &&
           ((NULL != strstr(pcName, "qa")) || (NULL != strstr(pcName, "QA")) ||
            (NULL != strstr(pcName, "\xe5\x85\xb3\xe5\x8f\xa3"))) &&
           (DM_TRUE == dv__slot_ext_ok(4u, pcName)))
  {
    (void)dv_plat_path_join(&pstS->astPaths[4], pstS->pcDir, pcName);
  }
  else if ((0u == pstS->astPaths[3].uLen) && (DM_TRUE == dv__slot_ext_ok(3u, pcName)))
  {
    (void)dv_plat_path_join(&pstS->astPaths[3], pstS->pcDir, pcName);
  }
  return 0;
}

static bool_t dv__pack_has_dotdot(dm_in const char *pcPath)
{
  const char *pcP = pcPath;

  while ((NULL != pcP) && ('\0' != *pcP))
  {
    const char *pcStart = pcP;
    size_t uSeg = 0u;
    while (('\0' != *pcP) && ('/' != *pcP) && ('\\' != *pcP))
    {
      pcP++;
    }
    uSeg = (size_t)(pcP - pcStart);
    if ((2u == uSeg) && ('.' == pcStart[0]) && ('.' == pcStart[1]))
    {
      return DM_TRUE;
    }
    if ('\0' != *pcP)
    {
      pcP++;
    }
  }
  return DM_FALSE;
}

static bool_t dv__pack_slot_in_base(dm_in const char *pcBaseCanon, dm_in const char *pcSlotPath)
{
  dv_sb_st stCanon;
  bool_t bOk = DM_FALSE;

  if ((NULL == pcBaseCanon) || ('\0' == pcBaseCanon[0]) || (NULL == pcSlotPath) ||
      ('\0' == pcSlotPath[0]))
  {
    return DM_FALSE;
  }
  dv_sb_init(&stCanon);
  if (DV_ERR_OK == dv_plat_realpath(pcSlotPath, &stCanon))
  {
    bOk = dv_plat_path_inside_dir(pcBaseCanon, stCanon.pcData);
  }
  dv_sb_free(&stCanon);
  return bOk;
}

dv_err_code_et dv_release_pack_check(dm_in const char *pcPath, dm_out dv_json_st **ppstOut,
                                     dm_out dv_error_st *pstErr)
{
  static const char *const s_apcSlots[6] = {"video", "subtitle",  "cover",
                                            "copy",  "qa_report", "manifest"};
  dv__pack_scan_st stScan;
  dv_sb_st stBaseCanon;
  dv_json_st *pstFindings = dv_json_new_arr();
  dv_json_st *pstFiles = dv_json_new_arr();
  dv_json_st *pstOut = NULL;
  bool_t bPathEscaped = DM_FALSE;
  size_t uI = 0u;

  memset(&stScan, 0, sizeof(stScan));
  stScan.pcDir = pcPath;
  dv_sb_init(&stBaseCanon);
  for (uI = 0u; uI < 6u; uI++)
  {
    dv_sb_init(&stScan.astPaths[uI]);
  }
  if (DM_TRUE == dv_plat_path_is_dir(pcPath))
  {
    (void)dv_plat_realpath(pcPath, &stBaseCanon);
    (void)dv_plat_scandir(pcPath, dv__pack_scan_cb, &stScan);
  }
  else if (DM_TRUE == dv_plat_path_is_file(pcPath))
  {
    dv_json_st *pstDoc = NULL;
    dv_sb_st stDir;
    const dv_json_st *pstMap = NULL;
    dv_err_code_et eRc = dv_json_parse_file(pcPath, DV_MAX_SMALL_BYTES, &pstDoc, pstErr);
    if (DV_ERR_OK != eRc)
    {
      for (uI = 0u; uI < 6u; uI++)
      {
        dv_sb_free(&stScan.astPaths[uI]);
      }
      dv_sb_free(&stBaseCanon);
      dv_json_free(pstFindings);
      dv_json_free(pstFiles);
      return eRc;
    }
    dv_sb_init(&stDir);
    (void)dv_plat_path_parent(pcPath, &stDir);
    (void)dv_plat_realpath(stDir.pcData, &stBaseCanon);
    pstMap = dv_json_obj_get(pstDoc, "files");
    if ((NULL == pstMap) || (DV_JSON_OBJ != pstMap->eType))
    {
      pstMap = pstDoc;
    }
    for (uI = 0u; uI < 6u; uI++)
    {
      const char *pcRel = dv_jget_str(pstMap, s_apcSlots[uI]);
      if ((NULL != pcRel) && ('\0' != pcRel[0]))
      {
        if (DM_TRUE == dv__pack_has_dotdot(pcRel))
        {
          dv__ledger_issue(pstFindings, "RELEASE_PACK_PATH_ESCAPE", "block", s_apcSlots[uI],
                           "manifest slot path contains '..'");
          bPathEscaped = DM_TRUE;
        }
        else if (DM_TRUE == dv_plat_path_is_abs(pcRel))
        {
          (void)dv_sb_append(&stScan.astPaths[uI], pcRel);
        }
        else
        {
          (void)dv_plat_path_join(&stScan.astPaths[uI], stDir.pcData, pcRel);
        }
      }
    }
    if ((0u == stScan.astPaths[5].uLen) &&
        (DM_TRUE == dv_str_ends_with_ci(pcPath, "manifest.json")))
    {
      (void)dv_sb_append(&stScan.astPaths[5], pcPath);
    }
    dv_sb_free(&stDir);
    dv_json_free(pstDoc);
  }
  else
  {
    for (uI = 0u; uI < 6u; uI++)
    {
      dv_sb_free(&stScan.astPaths[uI]);
    }
    dv_sb_free(&stBaseCanon);
    dv_json_free(pstFindings);
    dv_json_free(pstFiles);
    return dv_err_set(pstErr, DV_ERR_NOT_FOUND, "release pack path not found: %s", pcPath);
  }
  for (uI = 0u; uI < 6u; uI++)
  {
    const char *pcP = (stScan.astPaths[uI].uLen > 0u) ? stScan.astPaths[uI].pcData : NULL;
    uint64 u64Sz = 0u;
    char acSha[65];

    if ((NULL == pcP) || (DM_FALSE == dv_plat_path_is_file(pcP)) ||
        (DV_ERR_OK != dv_plat_file_size(pcP, &u64Sz)) || (0u == u64Sz) ||
        (DM_FALSE == dv__slot_ext_ok(uI, pcP)))
    {
      dv__ledger_issue(pstFindings, "RELEASE_PACK_INCOMPLETE", "block", s_apcSlots[uI],
                       "missing, empty, or invalid file for release slot");
      continue;
    }
    if ((stBaseCanon.uLen > 0u) && (DM_FALSE == dv__pack_slot_in_base(stBaseCanon.pcData, pcP)))
    {
      dv__ledger_issue(pstFindings, "RELEASE_PACK_PATH_ESCAPE", "block", s_apcSlots[uI],
                       "release slot escapes pack base directory");
      bPathEscaped = DM_TRUE;
      continue;
    }
    if (DV_ERR_OK != dv_plat_sha256_file_hex(pcP, acSha))
    {
      dv__ledger_issue(pstFindings, "RELEASE_PACK_INCOMPLETE", "block", s_apcSlots[uI],
                       "failed to compute sha256 for release slot");
      continue;
    }
    {
      dv_json_st *pstItem = dv_json_new_obj();
      dv_jset_str(pstItem, "slot", s_apcSlots[uI]);
      dv_jset_str(pstItem, "path", pcP);
      dv_jset_int(pstItem, "size", (int64)u64Sz);
      dv_jset_str(pstItem, "sha256", acSha);
      (void)dv_json_arr_push(pstFiles, pstItem);
    }
  }
  for (uI = 0u; uI < 6u; uI++)
  {
    dv_sb_free(&stScan.astPaths[uI]);
  }
  dv_sb_free(&stBaseCanon);
  pstOut = dv_json_new_obj();
  dv_jset_bool(pstOut, "pass", (0u == pstFindings->u.stArr.uLen) ? DM_TRUE : DM_FALSE);
  dv_jset_int(pstOut, "verified_slots", (int64)pstFiles->u.stArr.uLen);
  (void)dv_json_obj_set(pstOut, "files", pstFiles);
  (void)dv_json_obj_set(pstOut, "findings", pstFindings);
  *ppstOut = pstOut;
  if (DM_TRUE == bPathEscaped)
  {
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "release pack manifest path escape rejected");
  }
  return (0u == pstFindings->u.stArr.uLen) ? DV_ERR_OK : DV_ERR_GATE_FAIL;
}

dv_err_code_et dv_mod_ledger(dm_in const dv_json_st *pstArgs, dm_out dv_json_st **ppstOut,
                             dm_out dv_error_st *pstErr)
{
  const char *pcLedger = dv_jget_str(pstArgs, "ledger");
  const char *pcPack = dv_jget_str(pstArgs, "release_pack");
  dv_json_st *pstLRes = NULL;
  dv_json_st *pstPRes = NULL;
  dv_err_code_et eRcL = DV_ERR_OK;
  dv_err_code_et eRcP = DV_ERR_OK;

  if ((NULL == pcLedger) && (NULL == pcPack))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "ledger requires 'ledger' and/or 'release_pack'");
  }
  if ((NULL != pcLedger) && (NULL == pcPack))
  {
    return dv_ledger_check_file(pcLedger, ppstOut, pstErr);
  }
  if ((NULL == pcLedger) && (NULL != pcPack))
  {
    return dv_release_pack_check(pcPack, ppstOut, pstErr);
  }
  eRcL = dv_ledger_check_file(pcLedger, &pstLRes, pstErr);
  if ((DV_ERR_OK != eRcL) && (DV_ERR_GATE_FAIL != eRcL))
  {
    dv_json_free(pstLRes);
    return eRcL;
  }
  eRcP = dv_release_pack_check(pcPack, &pstPRes, pstErr);
  if ((DV_ERR_OK != eRcP) && (DV_ERR_GATE_FAIL != eRcP))
  {
    dv_json_free(pstLRes);
    dv_json_free(pstPRes);
    return eRcP;
  }
  {
    dv_json_st *pstOut = dv_json_new_obj();
    bool_t bOk = ((DV_ERR_OK == eRcL) && (DV_ERR_OK == eRcP)) ? DM_TRUE : DM_FALSE;
    dv_jset_bool(pstOut, "pass", bOk);
    (void)dv_json_obj_set(pstOut, "ledger", pstLRes);
    (void)dv_json_obj_set(pstOut, "release_pack", pstPRes);
    *ppstOut = pstOut;
    return (DM_TRUE == bOk) ? DV_ERR_OK : DV_ERR_GATE_FAIL;
  }
}
