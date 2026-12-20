/**
 ******************************************************************************
 * @file    code_audit_check.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   模块 7：纯 C11 审计覆盖账本（8 态）与三态发现清单确定性校验器。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <ctype.h>  /* isspace */
#include <stdio.h>  /* snprintf */
#include <string.h> /* strcmp / strlen / memset */

#define DC__AU_MAX_JSON_BYTES ((size_t)32u * 1024u * 1024u)

typedef struct
{
  dc_json_st *pstViolations;
  dc_sb_st *pstTextOut;
  int64 i64Errors;
  dc_err_code_et eFatal;
} dc__au_ctx_st;

/* ==========================================================================
 * 1. JSON 字段判定与违规记录辅助
 * ========================================================================== */

static bool_t dc__au_str_nonempty(dm_in const char *pcStr)
{
  if (NULL == pcStr)
  {
    return DM_FALSE;
  }
  while ('\0' != *pcStr)
  {
    if (0 == isspace((unsigned char)*pcStr))
    {
      return DM_TRUE;
    }
    pcStr++;
  }
  return DM_FALSE;
}

static bool_t dc__au_has_key(dm_in const dc_json_st *pstObj, dm_in const char *pcKey)
{
  return (NULL != dc_json_obj_get(pstObj, pcKey)) ? DM_TRUE : DM_FALSE;
}

static const char *dc__au_get_nonempty_str(dm_in const dc_json_st *pstObj, dm_in const char *pcKey)
{
  const dc_json_st *pstV = dc_json_obj_get(pstObj, pcKey);

  if ((NULL != pstV) && (DC_JSON_STR == pstV->eType) &&
      (DM_TRUE == dc__au_str_nonempty(pstV->u.stStr.pcData)))
  {
    return pstV->u.stStr.pcData;
  }
  return NULL;
}

static bool_t dc__au_has_nonempty_str_arr(dm_in const dc_json_st *pstObj, dm_in const char *pcKey)
{
  const dc_json_st *pstV = dc_json_obj_get(pstObj, pcKey);
  size_t uI = 0u;
  size_t uValid = 0u;

  if ((NULL == pstV) || (DC_JSON_ARR != pstV->eType) || (0u == pstV->u.stArr.uLen))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstV->u.stArr.uLen; uI++)
  {
    const dc_json_st *pstEl = pstV->u.stArr.ppstItems[uI];
    if ((NULL != pstEl) && (DC_JSON_STR == pstEl->eType) &&
        (DM_TRUE == dc__au_str_nonempty(pstEl->u.stStr.pcData)))
    {
      uValid++;
    }
  }
  return (uValid > 0u) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__au_has_nonempty_any(dm_in const dc_json_st *pstObj, dm_in const char *pcKey)
{
  const dc_json_st *pstV = dc_json_obj_get(pstObj, pcKey);

  if (NULL == pstV)
  {
    return DM_FALSE;
  }
  if (DC_JSON_STR == pstV->eType)
  {
    return dc__au_str_nonempty(pstV->u.stStr.pcData);
  }
  if (DC_JSON_ARR == pstV->eType)
  {
    return (pstV->u.stArr.uLen > 0u) ? DM_TRUE : DM_FALSE;
  }
  if (DC_JSON_OBJ == pstV->eType)
  {
    return (pstV->u.stObj.uLen > 0u) ? DM_TRUE : DM_FALSE;
  }
  return DM_FALSE;
}

static int dc__au_severity_rank(dm_in const char *pcScore)
{
  static const char *const s_apcLevels[5] = {"informational", "low", "medium", "high", "critical"};
  int iIdx = 0;

  if (NULL == pcScore)
  {
    return -1;
  }
  for (iIdx = 0; iIdx < 5; iIdx++)
  {
    if (0 == strcmp(pcScore, s_apcLevels[iIdx]))
    {
      return iIdx;
    }
  }
  return -1;
}

static void dc__au_emit(dm_io dc__au_ctx_st *pstCtx, dm_in const char *pcRule,
                        dm_in const char *pcSource, dm_in const char *pcId,
                        dm_in const char *pcDetail)
{
  dc_json_st *pstItem = NULL;
  const char *pcSafeId = (NULL != pcId) ? pcId : "";
  const char *pcSafeDetail = (NULL != pcDetail) ? pcDetail : "";

  if (DC_ERR_OK != pstCtx->eFatal)
  {
    return;
  }
  pstItem = dc_json_new_obj();
  if (NULL == pstItem)
  {
    pstCtx->eFatal = DC_ERR_IO;
    return;
  }
  {
    const dc_jpack_field_st astF[] = {
        DC_JP_S("rule", pcRule),
        DC_JP_S("source", pcSource),
        DC_JP_S("id", pcSafeId),
        DC_JP_S("detail", pcSafeDetail),
    };
    if ((DC_ERR_OK != dc_jpack(pstItem, astF, sizeof(astF) / sizeof(astF[0]))) ||
        (DC_ERR_OK != dc_json_arr_push(pstCtx->pstViolations, pstItem)))
    {
      dc_json_free(pstItem);
      pstCtx->eFatal = DC_ERR_IO;
      return;
    }
  }
  pstCtx->i64Errors++;
  (void)dc_sb_appendf(pstCtx->pstTextOut, "  [%s] (%s:%s) - %s\n", pcRule, pcSource, pcSafeId,
                      pcSafeDetail);
  return;
}

static dc_err_code_et dc__au_load_json_array(dm_in const char *pcPath, dm_in const char *pcWrapKey,
                                             dm_out dc_json_st **ppstRootOut,
                                             dm_out const dc_json_st **ppstArrOut,
                                             dm_out dc_error_st *pstErr)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dc_err_code_et eRc = DC_ERR_OK;
  const dc_json_st *pstArr = NULL;

  *ppstRootOut = NULL;
  *ppstArrOut = NULL;
  if (DM_OK != dm_fs_read_file(pcPath, DC__AU_MAX_JSON_BYTES, &pcRaw, &uLen))
  {
    return dc_err_set(pstErr, DC_ERR_IO, "failed to read json file: %s", pcPath);
  }
  eRc = dc_json_parse(pcRaw, uLen, ppstRootOut, pstErr);
  dm_free(pcRaw);
  if (DC_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DC_JSON_ARR == (*ppstRootOut)->eType)
  {
    pstArr = *ppstRootOut;
  }
  else if (DC_JSON_OBJ == (*ppstRootOut)->eType)
  {
    const dc_json_st *pstSub = dc_json_obj_get(*ppstRootOut, pcWrapKey);
    if ((NULL != pstSub) && (DC_JSON_ARR == pstSub->eType))
    {
      pstArr = pstSub;
    }
  }
  if (NULL == pstArr)
  {
    dc_json_free(*ppstRootOut);
    *ppstRootOut = NULL;
    return dc_err_set(pstErr, DC_ERR_ARGS,
                      "expected JSON array (or object containing '%s' array): %s", pcWrapKey,
                      pcPath);
  }
  *ppstArrOut = pstArr;
  return DC_ERR_OK;
}

/* ==========================================================================
 * 2. 覆盖账本校验（8 态枚举 + 状态表字段约束）
 * ========================================================================== */

static bool_t dc__au_is_valid_status(dm_in const char *pcStatus)
{
  static const char *const s_apcStates[8] = {"planned",        "not_applicable", "out_of_scope",
                                             "deferred",       "in_progress",    "blocked",
                                             "covered",        "candidate"};
  size_t uI = 0u;

  if (NULL == pcStatus)
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < (sizeof(s_apcStates) / sizeof(s_apcStates[0])); uI++)
  {
    if (0 == strcmp(pcStatus, s_apcStates[uI]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static void dc__au_check_ledger(dm_in const dc_json_st *pstUnits, dm_in bool_t bStrict,
                                dm_io dc__au_ctx_st *pstCtx, dm_io dc_sv_st *pstCandFps,
                                dm_io dc_sv_st *pstCandOwners)
{
  dc_sv_st stSeenIds;
  size_t uI = 0u;

  dc_sv_init(&stSeenIds);
  for (uI = 0u; uI < pstUnits->u.stArr.uLen; uI++)
  {
    const dc_json_st *pstUnit = pstUnits->u.stArr.ppstItems[uI];
    char acFallbackId[32];
    const char *pcCovId = NULL;
    const char *pcStatus = NULL;

    (void)snprintf(acFallbackId, sizeof(acFallbackId), "#%zu", uI);
    if ((NULL == pstUnit) || (DC_JSON_OBJ != pstUnit->eType))
    {
      dc__au_emit(pstCtx, "invalid-ledger-unit", "ledger", acFallbackId,
                  "ledger unit entry must be a JSON object");
      continue;
    }
    pcCovId = dc__au_get_nonempty_str(pstUnit, "coverage_id");
    if (NULL == pcCovId)
    {
      dc__au_emit(pstCtx, "missing-coverage-id", "ledger", acFallbackId,
                  "ledger unit missing non-empty coverage_id");
      pcCovId = acFallbackId;
    }
    else if (DM_TRUE == dc_sv_contains(&stSeenIds, pcCovId))
    {
      dc__au_emit(pstCtx, "duplicate-coverage-id", "ledger", pcCovId,
                  "duplicate coverage_id in coverage ledger");
    }
    else if (DC_ERR_OK != dc_sv_push(&stSeenIds, pcCovId))
    {
      pstCtx->eFatal = DC_ERR_IO;
      break;
    }

    pcStatus = dc__au_get_nonempty_str(pstUnit, "status");
    if ((NULL == pcStatus) || (DM_FALSE == dc__au_is_valid_status(pcStatus)))
    {
      dc__au_emit(pstCtx, "invalid-ledger-status", "ledger", pcCovId,
                  "status must be one of the 8 valid coverage ledger states");
      continue;
    }

    if ((0 == strcmp(pcStatus, "planned")) || (0 == strcmp(pcStatus, "in_progress")))
    {
      dc__au_emit(pstCtx, "uncovered-unit", "ledger", pcCovId,
                  "unit remains in unfinished status (planned/in_progress)");
    }
    else if ((0 == strcmp(pcStatus, "not_applicable")) ||
             (0 == strcmp(pcStatus, "out_of_scope")) || (0 == strcmp(pcStatus, "deferred")))
    {
      if ((DM_FALSE == dc__au_has_nonempty_any(pstUnit, "unresolved")) &&
          (NULL == dc__au_get_nonempty_str(pstUnit, "reason")))
      {
        dc__au_emit(pstCtx, "missing-unresolved-reason", "ledger", pcCovId,
                    "skipped/deferred unit must record non-empty unresolved[] or reason");
      }
      if ((DM_TRUE == bStrict) && (0 == strcmp(pcStatus, "deferred")))
      {
        dc__au_emit(pstCtx, "strict-unfinished-unit", "ledger", pcCovId,
                    "deferred unit is not allowed under --strict");
      }
    }
    else if (0 == strcmp(pcStatus, "blocked"))
    {
      if (NULL == dc__au_get_nonempty_str(pstUnit, "agent_id"))
      {
        dc__au_emit(pstCtx, "missing-agent-id", "ledger", pcCovId,
                    "blocked unit must specify non-empty agent_id");
      }
      if (DM_FALSE == dc__au_has_nonempty_any(pstUnit, "unresolved"))
      {
        dc__au_emit(pstCtx, "missing-unresolved-reason", "ledger", pcCovId,
                    "blocked unit must record non-empty unresolved[]");
      }
      if (DM_TRUE == bStrict)
      {
        dc__au_emit(pstCtx, "strict-unfinished-unit", "ledger", pcCovId,
                    "blocked unit is not allowed under --strict");
      }
    }
    else if (0 == strcmp(pcStatus, "covered"))
    {
      if (NULL == dc__au_get_nonempty_str(pstUnit, "agent_id"))
      {
        dc__au_emit(pstCtx, "missing-agent-id", "ledger", pcCovId,
                    "covered unit must specify non-empty agent_id");
      }
      if (DM_FALSE == dc__au_has_nonempty_str_arr(pstUnit, "reviewed_paths"))
      {
        dc__au_emit(pstCtx, "covered-without-evidence", "ledger", pcCovId,
                    "covered unit must list non-empty reviewed_paths[]");
      }
    }
    else if (0 == strcmp(pcStatus, "candidate"))
    {
      const dc_json_st *pstFps = dc_json_obj_get(pstUnit, "result_fingerprints");
      if (NULL == dc__au_get_nonempty_str(pstUnit, "agent_id"))
      {
        dc__au_emit(pstCtx, "missing-agent-id", "ledger", pcCovId,
                    "candidate unit must specify non-empty agent_id");
      }
      if (DM_FALSE == dc__au_has_nonempty_str_arr(pstUnit, "reviewed_paths"))
      {
        dc__au_emit(pstCtx, "covered-without-evidence", "ledger", pcCovId,
                    "candidate unit must list non-empty reviewed_paths[]");
      }
      if (DM_FALSE == dc__au_has_nonempty_str_arr(pstUnit, "result_fingerprints"))
      {
        dc__au_emit(pstCtx, "candidate-without-fingerprint", "ledger", pcCovId,
                    "candidate unit must list non-empty result_fingerprints[]");
      }
      else if ((NULL != pstFps) && (DC_JSON_ARR == pstFps->eType))
      {
        size_t uK = 0u;
        for (uK = 0u; uK < pstFps->u.stArr.uLen; uK++)
        {
          const dc_json_st *pstEl = pstFps->u.stArr.ppstItems[uK];
          if ((NULL != pstEl) && (DC_JSON_STR == pstEl->eType) &&
              (DM_TRUE == dc__au_str_nonempty(pstEl->u.stStr.pcData)))
          {
            if ((DC_ERR_OK != dc_sv_push(pstCandFps, pstEl->u.stStr.pcData)) ||
                (DC_ERR_OK != dc_sv_push(pstCandOwners, pcCovId)))
            {
              pstCtx->eFatal = DC_ERR_IO;
              break;
            }
          }
        }
      }
    }
  }
  dc_sv_free(&stSeenIds);
  return;
}

/* ==========================================================================
 * 3. 三态发现清单校验（confirmed / needs_validation / rejected）
 * ========================================================================== */

static bool_t dc__au_trace_valid(dm_in const dc_json_st *pstObj)
{
  const dc_json_st *pstTrace = dc_json_obj_get(pstObj, "trace");
  size_t uI = 0u;

  if ((NULL == pstTrace) || (DC_JSON_ARR != pstTrace->eType) || (0u == pstTrace->u.stArr.uLen))
  {
    return DM_FALSE;
  }
  for (uI = 0u; uI < pstTrace->u.stArr.uLen; uI++)
  {
    const dc_json_st *pstStep = pstTrace->u.stArr.ppstItems[uI];
    const dc_json_st *pstLine = NULL;
    if ((NULL == pstStep) || (DC_JSON_OBJ != pstStep->eType))
    {
      return DM_FALSE;
    }
    if (NULL == dc__au_get_nonempty_str(pstStep, "file"))
    {
      return DM_FALSE;
    }
    pstLine = dc_json_obj_get(pstStep, "line");
    if ((NULL == pstLine) || (DC_JSON_INT != pstLine->eType) || (pstLine->u.i64Val < 1))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static void dc__au_check_forbidden_keys(dm_in const dc_json_st *pstItem, dm_in const char *pcFp,
                                        dm_in const char *const *ppcKeys, dm_in size_t uCount,
                                        dm_io dc__au_ctx_st *pstCtx)
{
  size_t uI = 0u;

  for (uI = 0u; uI < uCount; uI++)
  {
    if (DM_TRUE == dc__au_has_key(pstItem, ppcKeys[uI]))
    {
      char acMsg[128];
      (void)snprintf(acMsg, sizeof(acMsg), "field '%s' is forbidden for this verdict", ppcKeys[uI]);
      dc__au_emit(pstCtx, "forbidden-field-for-verdict", "findings", pcFp, acMsg);
    }
  }
  return;
}

static void dc__au_check_confirmed(dm_in const dc_json_st *pstItem, dm_in const char *pcFp,
                                   dm_io dc__au_ctx_st *pstCtx)
{
  static const char *const s_apcForbid[3] = {"blockers", "validation_plan", "reason"};
  const dc_json_st *pstExec = dc_json_obj_get(pstItem, "execution");
  const dc_json_st *pstSev = dc_json_obj_get(pstItem, "severity");

  if (NULL == dc__au_get_nonempty_str(pstItem, "root_cause"))
  {
    dc__au_emit(pstCtx, "confirmed-missing-field", "findings", pcFp,
                "confirmed finding requires non-empty root_cause");
  }
  if ((NULL == pstExec) || (DC_JSON_OBJ != pstExec->eType) ||
      (DM_FALSE == dc__au_has_nonempty_any(pstExec, "observed_result")))
  {
    dc__au_emit(pstCtx, "confirmed-missing-field", "findings", pcFp,
                "confirmed finding requires execution.observed_result");
  }
  if (DM_FALSE == dc__au_has_nonempty_any(pstItem, "remediation"))
  {
    dc__au_emit(pstCtx, "confirmed-missing-field", "findings", pcFp,
                "confirmed finding requires non-empty remediation");
  }
  if ((NULL == pstSev) || (DC_JSON_OBJ != pstSev->eType))
  {
    dc__au_emit(pstCtx, "invalid-severity", "findings", pcFp,
                "confirmed finding requires severity object");
  }
  else
  {
    const dc_json_st *pstLike = dc_json_obj_get(pstSev, "likelihood");
    const dc_json_st *pstImp = dc_json_obj_get(pstSev, "impact");
    const char *pcLikeScore = ((NULL != pstLike) && (DC_JSON_OBJ == pstLike->eType))
                                  ? dc__au_get_nonempty_str(pstLike, "score")
                                  : NULL;
    const char *pcImpScore = ((NULL != pstImp) && (DC_JSON_OBJ == pstImp->eType))
                                 ? dc__au_get_nonempty_str(pstImp, "score")
                                 : NULL;
    const char *pcOverall = dc__au_get_nonempty_str(pstSev, "overall_severity");
    int iLike = dc__au_severity_rank(pcLikeScore);
    int iImp = dc__au_severity_rank(pcImpScore);
    int iOver = dc__au_severity_rank(pcOverall);

    if ((iLike < 0) || (iImp < 0) || (iOver < 0))
    {
      dc__au_emit(pstCtx, "invalid-severity", "findings", pcFp,
                  "severity requires valid likelihood.score, impact.score, and overall_severity");
    }
    else if (iOver > iImp)
    {
      dc__au_emit(pstCtx, "overall-exceeds-impact", "findings", pcFp,
                  "overall_severity must not exceed impact.score");
    }
  }
  dc__au_check_forbidden_keys(pstItem, pcFp, s_apcForbid,
                              sizeof(s_apcForbid) / sizeof(s_apcForbid[0]), pstCtx);
  return;
}

static void dc__au_check_needs_validation(dm_in const dc_json_st *pstItem, dm_in const char *pcFp,
                                          dm_io dc__au_ctx_st *pstCtx)
{
  static const char *const s_apcForbid[3] = {"execution", "remediation", "root_cause"};
  const dc_json_st *pstPlan = dc_json_obj_get(pstItem, "validation_plan");

  if (DM_TRUE == dc__au_has_key(pstItem, "severity"))
  {
    dc__au_emit(pstCtx, "needs-validation-has-severity", "findings", pcFp,
                "needs_validation finding must not carry severity");
  }
  if (NULL == dc__au_get_nonempty_str(pstItem, "claimed_root_cause"))
  {
    dc__au_emit(pstCtx, "needs-validation-missing-field", "findings", pcFp,
                "needs_validation finding requires non-empty claimed_root_cause");
  }
  if (DM_FALSE == dc__au_has_nonempty_str_arr(pstItem, "blockers"))
  {
    dc__au_emit(pstCtx, "needs-validation-missing-field", "findings", pcFp,
                "needs_validation finding requires non-empty blockers[]");
  }
  if ((NULL == pstPlan) || (DC_JSON_OBJ != pstPlan->eType) ||
      ((NULL == dc__au_get_nonempty_str(pstPlan, "local")) &&
       (NULL == dc__au_get_nonempty_str(pstPlan, "deployment"))))
  {
    dc__au_emit(pstCtx, "needs-validation-missing-field", "findings", pcFp,
                "needs_validation finding requires validation_plan with local or deployment");
  }
  dc__au_check_forbidden_keys(pstItem, pcFp, s_apcForbid,
                              sizeof(s_apcForbid) / sizeof(s_apcForbid[0]), pstCtx);
  return;
}

static void dc__au_check_rejected(dm_in const dc_json_st *pstItem, dm_in const char *pcFp,
                                  dm_io dc__au_ctx_st *pstCtx)
{
  static const char *const s_apcForbid[4] = {"execution", "remediation", "blockers",
                                             "validation_plan"};

  if (DM_TRUE == dc__au_has_key(pstItem, "severity"))
  {
    dc__au_emit(pstCtx, "rejected-has-severity", "findings", pcFp,
                "rejected finding must not carry severity");
  }
  if (NULL == dc__au_get_nonempty_str(pstItem, "claimed_root_cause"))
  {
    dc__au_emit(pstCtx, "rejected-missing-field", "findings", pcFp,
                "rejected finding requires non-empty claimed_root_cause");
  }
  if (NULL == dc__au_get_nonempty_str(pstItem, "reason"))
  {
    dc__au_emit(pstCtx, "rejected-missing-reason", "findings", pcFp,
                "rejected finding requires non-empty reason");
  }
  dc__au_check_forbidden_keys(pstItem, pcFp, s_apcForbid,
                              sizeof(s_apcForbid) / sizeof(s_apcForbid[0]), pstCtx);
  return;
}

static void dc__au_check_findings(dm_in const dc_json_st *pstFindings, dm_io dc__au_ctx_st *pstCtx,
                                  dm_io dc_sv_st *pstSeenFps)
{
  size_t uI = 0u;

  for (uI = 0u; uI < pstFindings->u.stArr.uLen; uI++)
  {
    const dc_json_st *pstItem = pstFindings->u.stArr.ppstItems[uI];
    char acFallbackId[32];
    const char *pcFp = NULL;
    const char *pcVerdict = NULL;

    (void)snprintf(acFallbackId, sizeof(acFallbackId), "#%zu", uI);
    if ((NULL == pstItem) || (DC_JSON_OBJ != pstItem->eType))
    {
      dc__au_emit(pstCtx, "invalid-finding-item", "findings", acFallbackId,
                  "finding entry must be a JSON object");
      continue;
    }
    pcFp = dc__au_get_nonempty_str(pstItem, "fingerprint");
    if (NULL == pcFp)
    {
      dc__au_emit(pstCtx, "missing-fingerprint", "findings", acFallbackId,
                  "finding missing non-empty fingerprint");
      pcFp = acFallbackId;
    }
    else if (DM_TRUE == dc_sv_contains(pstSeenFps, pcFp))
    {
      dc__au_emit(pstCtx, "duplicate-fingerprint", "findings", pcFp,
                  "duplicate fingerprint in findings list");
    }
    else if (DC_ERR_OK != dc_sv_push(pstSeenFps, pcFp))
    {
      pstCtx->eFatal = DC_ERR_IO;
      break;
    }

    if (NULL == dc__au_get_nonempty_str(pstItem, "title"))
    {
      dc__au_emit(pstCtx, "missing-title", "findings", pcFp, "finding missing non-empty title");
    }
    if ((DM_FALSE == dc__au_trace_valid(pstItem)) ||
        (DM_FALSE == dc__au_has_nonempty_any(pstItem, "evidence")))
    {
      dc__au_emit(pstCtx, "missing-trace-or-evidence", "findings", pcFp,
                  "finding requires valid trace[{file,line>=1}] and non-empty evidence");
    }

    pcVerdict = dc__au_get_nonempty_str(pstItem, "verdict");
    if (NULL == pcVerdict)
    {
      dc__au_emit(pstCtx, "invalid-verdict", "findings", pcFp,
                  "verdict must be confirmed, needs_validation, or rejected");
    }
    else if (0 == strcmp(pcVerdict, "confirmed"))
    {
      dc__au_check_confirmed(pstItem, pcFp, pstCtx);
    }
    else if (0 == strcmp(pcVerdict, "needs_validation"))
    {
      dc__au_check_needs_validation(pstItem, pcFp, pstCtx);
    }
    else if (0 == strcmp(pcVerdict, "rejected"))
    {
      dc__au_check_rejected(pstItem, pcFp, pstCtx);
    }
    else
    {
      dc__au_emit(pstCtx, "invalid-verdict", "findings", pcFp,
                  "verdict must be confirmed, needs_validation, or rejected");
    }
  }
  return;
}

/* ==========================================================================
 * 4. 公开入口
 * ========================================================================== */

void dc_audit_res_init(dm_out dc_audit_res_st *pstRes)
{
  if (NULL == pstRes)
  {
    return;
  }
  memset(pstRes, 0, sizeof(*pstRes));
  dc_sb_init(&pstRes->stTextOut);
  return;
}

void dc_audit_res_free(dm_io dc_audit_res_st *pstRes)
{
  if (NULL == pstRes)
  {
    return;
  }
  dc_json_free(pstRes->pstReport);
  dc_sb_free(&pstRes->stTextOut);
  memset(pstRes, 0, sizeof(*pstRes));
  return;
}

dc_err_code_et dc_audit_check_run(dm_in const dc_audit_opt_st *pstOpt,
                                  dm_out dc_audit_res_st *pstRes, dm_out dc_error_st *pstErr)
{
  dc_json_st *pstLedgerRoot = NULL;
  dc_json_st *pstFindingsRoot = NULL;
  const dc_json_st *pstLedgerArr = NULL;
  const dc_json_st *pstFindingsArr = NULL;
  dc_json_st *pstViolations = NULL;
  dc_json_st *pstReport = NULL;
  dc_sv_st stCandFps;
  dc_sv_st stCandOwners;
  dc_sv_st stSeenFps;
  dc_sb_st stDetails;
  dc__au_ctx_st stCtx;
  bool_t bHasLedger = DM_FALSE;
  bool_t bHasFindings = DM_FALSE;
  dc_err_code_et eRc = DC_ERR_OK;

  if ((NULL == pstOpt) || (NULL == pstRes))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "audit-check options or result is NULL");
  }
  dc_audit_res_init(pstRes);
  bHasLedger = dc__au_str_nonempty(pstOpt->pcLedgerPath);
  bHasFindings = dc__au_str_nonempty(pstOpt->pcFindingsPath);
  if ((DM_FALSE == bHasLedger) && (DM_FALSE == bHasFindings))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "audit-check requires --ledger and/or --findings");
  }

  dc_sv_init(&stCandFps);
  dc_sv_init(&stCandOwners);
  dc_sv_init(&stSeenFps);
  dc_sb_init(&stDetails);
  memset(&stCtx, 0, sizeof(stCtx));

  if (DM_TRUE == bHasLedger)
  {
    eRc = dc__au_load_json_array(pstOpt->pcLedgerPath, "units", &pstLedgerRoot, &pstLedgerArr,
                                 pstErr);
  }
  if ((DC_ERR_OK == eRc) && (DM_TRUE == bHasFindings))
  {
    eRc = dc__au_load_json_array(pstOpt->pcFindingsPath, "findings", &pstFindingsRoot,
                                 &pstFindingsArr, pstErr);
  }
  if (DC_ERR_OK == eRc)
  {
    pstViolations = dc_json_new_arr();
    pstReport = dc_json_new_obj();
    if ((NULL == pstViolations) || (NULL == pstReport))
    {
      eRc = dc_err_set(pstErr, DC_ERR_IO, "out of memory allocating audit-check report");
    }
  }
  if (DC_ERR_OK == eRc)
  {
    stCtx.pstViolations = pstViolations;
    stCtx.pstTextOut = &stDetails;
    stCtx.eFatal = DC_ERR_OK;

    if (NULL != pstLedgerArr)
    {
      pstRes->i64LedgerUnits = (int64)pstLedgerArr->u.stArr.uLen;
      dc__au_check_ledger(pstLedgerArr, pstOpt->bStrict, &stCtx, &stCandFps, &stCandOwners);
    }
    if (NULL != pstFindingsArr)
    {
      pstRes->i64FindingsChecked = (int64)pstFindingsArr->u.stArr.uLen;
      dc__au_check_findings(pstFindingsArr, &stCtx, &stSeenFps);
    }
    if ((NULL != pstLedgerArr) && (NULL != pstFindingsArr))
    {
      size_t uI = 0u;
      for (uI = 0u; uI < stCandFps.uLen; uI++)
      {
        if (DM_FALSE == dc_sv_contains(&stSeenFps, stCandFps.ppcItems[uI]))
        {
          char acMsg[192];
          (void)snprintf(acMsg, sizeof(acMsg),
                         "candidate result_fingerprint '%s' not found in findings",
                         stCandFps.ppcItems[uI]);
          dc__au_emit(&stCtx, "dangling-candidate-fingerprint", "ledger",
                      stCandOwners.ppcItems[uI], acMsg);
        }
      }
    }
    if (DC_ERR_OK != stCtx.eFatal)
    {
      eRc = dc_err_set(pstErr, stCtx.eFatal, "out of memory recording audit-check violations");
    }
  }
  if (DC_ERR_OK == eRc)
  {
    bool_t bPass = (0 == stCtx.i64Errors) ? DM_TRUE : DM_FALSE;
    const dc_jpack_field_st astRoot[] = {
        DC_JP_B("ok", DM_TRUE),
        DC_JP_B("pass", bPass),
        DC_JP_I("error_count", stCtx.i64Errors),
        DC_JP_I("ledger_units", pstRes->i64LedgerUnits),
        DC_JP_I("findings_checked", pstRes->i64FindingsChecked),
        DC_JP_J("violations", pstViolations),
    };
    pstViolations = NULL;
    eRc = dc_jpack(pstReport, astRoot, sizeof(astRoot) / sizeof(astRoot[0]));
    if (DC_ERR_OK == eRc)
    {
      pstRes->bPass = bPass;
      pstRes->i64ErrorCount = stCtx.i64Errors;
      pstRes->pstReport = pstReport;
      pstReport = NULL;
      (void)dc_sb_appendf(&pstRes->stTextOut,
                          "audit-check: %s (errors=%lld, ledger_units=%lld, findings_checked=%lld)\n",
                          (DM_TRUE == bPass) ? "PASS" : "FAIL", (long long)stCtx.i64Errors,
                          (long long)pstRes->i64LedgerUnits,
                          (long long)pstRes->i64FindingsChecked);
      if (stDetails.uLen > 0u)
      {
        (void)dc_sb_append_n(&pstRes->stTextOut, stDetails.pcData, stDetails.uLen);
      }
    }
  }

  dc_json_free(pstViolations);
  dc_json_free(pstReport);
  dc_json_free(pstFindingsRoot);
  dc_json_free(pstLedgerRoot);
  dc_sb_free(&stDetails);
  dc_sv_free(&stSeenFps);
  dc_sv_free(&stCandOwners);
  dc_sv_free(&stCandFps);
  if (DC_ERR_OK != eRc)
  {
    dc_audit_res_free(pstRes);
  }
  return eRc;
}
