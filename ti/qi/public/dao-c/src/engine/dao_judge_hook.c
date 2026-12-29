/**
 ******************************************************************************
 * @file    dao_judge_hook.c
 * @author  dao
 * @version 0.2.1
 * @brief   纯通用 AI 语义评估钩子客户端（DAO-144 / BF-868 POST /api/v1/ai/eval）。
 *
 * 契约：
 * - 当处于 BotFlow 运行时（env BOTFLOW_EVAL_URL 与 BOTFLOW_EVAL_TOKEN 同时非空）或
 *   [judge_hook].enabled = true 时自动启用；均未配置/关闭时 0 网络、100% 离线零依赖；
 * - 纯公共协议：请求体仅含 4 个通用顶层字段 {prompt, input, schema, timeout_ms}，
 *   响应体仅读通用字段 {ok, output, error, audit_id, elapsed_ms}（error 兼容字符串或 {code,message} 对象），
 *   零 dao 私有 HTTP 字段；
 * - 鉴权与脱敏：优先读取 env BOTFLOW_EVAL_URL / BOTFLOW_EVAL_TOKEN（次选 DAO_JUDGE_HOOK_URL
 *   与 [judge_hook].endpoint），Bearer Token 使用后立即 dm_mem_zeroize 擦零；
 * - 优雅降级：默认 fail_closed = false 时，不可达/超时/ok=false/ABSTAIN 降级确定性校验并
 *   追加 JUDGE_HOOK_FALLBACK notice；fail_closed = true 时返回 DAO_ERR_GATE。
 ******************************************************************************
 */

#include "engine/dao_engine_internal.h"

#include <dm/mem.h>

#include <ctype.h>  /* isspace */
#include <stdio.h>  /* snprintf */
#include <string.h> /* memchr / memcpy / memset / strcmp / strlen */

#define DAO__JH_DEFAULT_TARGET "/api/v1/ai/eval"
#define DAO__JH_DEFAULT_TIMEOUT_MS 5000u
#define DAO__JH_MIN_TIMEOUT_MS 500u
#define DAO__JH_MAX_TIMEOUT_MS 15000u

static bool_t dao__jh_parse_endpoint(dm_in const char *pcUrl, dm_out char *pcHostOut,
                                     dm_in size_t uHostCap, dm_out uint16 *pu16PortOut,
                                     dm_out char *pcTargetOut, dm_in size_t uTargetCap,
                                     dm_out dao_error_st *pstErr)
{
  const char *pcSlash = NULL;
  dao_sb_st stBase;
  dao_err_code_et eRc = DAO_ERR_OK;

  pcHostOut[0] = '\0';
  *pu16PortOut = 0u;
  pcTargetOut[0] = '\0';
  if ((NULL == pcUrl) || ('\0' == pcUrl[0]))
  {
    (void)dao_err_set(pstErr, DAO_ERR_ARGS, "judge_hook endpoint is empty");
    return DM_FALSE;
  }
  if (0 != dao_strncasecmp(pcUrl, "http://", 7u))
  {
    (void)dao_err_set(pstErr, DAO_ERR_ARGS, "judge_hook endpoint must use plain http://");
    return DM_FALSE;
  }

  dao_sb_init(&stBase);
  pcSlash = strchr(pcUrl + 7u, '/');
  if (NULL == pcSlash)
  {
    (void)dao_sb_append(&stBase, pcUrl);
    (void)snprintf(pcTargetOut, uTargetCap, "%s", DAO__JH_DEFAULT_TARGET);
  }
  else
  {
    size_t uPathLen = strlen(pcSlash);
    size_t uI = 0u;
    (void)dao_sb_append_n(&stBase, pcUrl, (size_t)(pcSlash - pcUrl));
    if ((1u == uPathLen) && ('/' == pcSlash[0]))
    {
      (void)snprintf(pcTargetOut, uTargetCap, "%s", DAO__JH_DEFAULT_TARGET);
    }
    else
    {
      for (uI = 0u; uI < uPathLen; uI++)
      {
        unsigned char ucC = (unsigned char)pcSlash[uI];
        if ((ucC <= 0x20u) || (ucC >= 0x7Fu) || ('?' == ucC) || ('#' == ucC) || ('\\' == ucC))
        {
          dao_sb_free(&stBase);
          (void)dao_err_set(pstErr, DAO_ERR_ARGS, "judge_hook endpoint path has invalid chars");
          return DM_FALSE;
        }
      }
      if (uPathLen + 1u > uTargetCap)
      {
        dao_sb_free(&stBase);
        (void)dao_err_set(pstErr, DAO_ERR_ARGS, "judge_hook endpoint path too long");
        return DM_FALSE;
      }
      memcpy(pcTargetOut, pcSlash, uPathLen + 1u);
    }
  }

  eRc = dao_http_parse_url(stBase.pcData, pcHostOut, uHostCap, pu16PortOut, pstErr);
  dao_sb_free(&stBase);
  return (DAO_ERR_OK == eRc) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__jh_resolve_url(dm_in const dao_cfg_judge_hook_st *pstJh, dm_out char *pcOut,
                                  dm_in size_t uCap)
{
  char acBuf[512];
  size_t uLen = 0u;

  pcOut[0] = '\0';
  if ((DM_OK == dao_plat_getenv("BOTFLOW_EVAL_URL", acBuf, sizeof(acBuf))) && ('\0' != acBuf[0]))
  {
    (void)snprintf(pcOut, uCap, "%s", acBuf);
  }
  else if ((DM_OK == dao_plat_getenv("DAO_JUDGE_HOOK_URL", acBuf, sizeof(acBuf))) &&
           ('\0' != acBuf[0]))
  {
    (void)snprintf(pcOut, uCap, "%s", acBuf);
  }
  else if ((NULL != pstJh->pcEndpoint) && ('\0' != pstJh->pcEndpoint[0]))
  {
    (void)snprintf(pcOut, uCap, "%s", pstJh->pcEndpoint);
  }
  else
  {
    return DM_FALSE;
  }

  uLen = strlen(pcOut);
  while ((uLen > 0u) && (0 != isspace((unsigned char)pcOut[uLen - 1u])))
  {
    pcOut[--uLen] = '\0';
  }
  return (uLen > 0u) ? DM_TRUE : DM_FALSE;
}

static dao_json_st *dao__jh_build_default_schema(void)
{
  dao_json_st *pstSchema = dao_json_new_obj();
  dao_json_st *pstReq = dao_json_new_arr();
  dao_json_st *pstProps = dao_json_new_obj();
  dao_json_st *pstVerdict = dao_json_new_obj();
  dao_json_st *pstEnum = dao_json_new_arr();
  dao_json_st *pstReason = dao_json_new_obj();
  dao_json_st *pstExpl = dao_json_new_obj();

  if ((NULL == pstSchema) || (NULL == pstReq) || (NULL == pstProps) || (NULL == pstVerdict) ||
      (NULL == pstEnum) || (NULL == pstReason) || (NULL == pstExpl))
  {
    dao_json_free(pstSchema);
    dao_json_free(pstReq);
    dao_json_free(pstProps);
    dao_json_free(pstVerdict);
    dao_json_free(pstEnum);
    dao_json_free(pstReason);
    dao_json_free(pstExpl);
    return NULL;
  }

  dao_jset_str(pstSchema, "type", "object");
  (void)dao_json_arr_push(pstReq, dao_json_new_str("verdict"));
  (void)dao_json_arr_push(pstReq, dao_json_new_str("reason_code"));
  (void)dao_json_arr_push(pstReq, dao_json_new_str("explanation"));
  (void)dao_json_obj_set(pstSchema, "required", pstReq);

  dao_jset_str(pstVerdict, "type", "string");
  (void)dao_json_arr_push(pstEnum, dao_json_new_str("PASS"));
  (void)dao_json_arr_push(pstEnum, dao_json_new_str("FAIL"));
  (void)dao_json_arr_push(pstEnum, dao_json_new_str("ABSTAIN"));
  (void)dao_json_obj_set(pstVerdict, "enum", pstEnum);
  (void)dao_json_obj_set(pstProps, "verdict", pstVerdict);

  dao_jset_str(pstReason, "type", "string");
  (void)dao_json_obj_set(pstProps, "reason_code", pstReason);

  dao_jset_str(pstExpl, "type", "string");
  (void)dao_json_obj_set(pstProps, "explanation", pstExpl);

  (void)dao_json_obj_set(pstSchema, "properties", pstProps);
  return pstSchema;
}

static dao_err_code_et dao__jh_handle_fallback(dm_in const dao_cfg_judge_hook_st *pstJh,
                                               dm_in const char *pcReason,
                                               dm_io dao_judge_eval_res_st *pstRes,
                                               dm_io dao_sv_st *pstNotices,
                                               dm_out dao_error_st *pstErr)
{
  if (NULL != pstRes)
  {
    pstRes->eVerdict = DAO_JUDGE_FALLBACK;
    if ('\0' == pstRes->acReasonCode[0])
    {
      (void)snprintf(pstRes->acReasonCode, sizeof(pstRes->acReasonCode), "JUDGE_HOOK_FALLBACK");
    }
    (void)snprintf(pstRes->acExplanation, sizeof(pstRes->acExplanation), "%.255s",
                   (NULL != pcReason) ? pcReason : "unavailable");
  }
  if (DM_TRUE == pstJh->bFailClosed)
  {
    return dao_err_set(pstErr, DAO_ERR_GATE, "JUDGE_HOOK_FAILED (fail_closed=true): %s",
                       (NULL != pcReason) ? pcReason : "eval service unavailable");
  }
  if (NULL != pstNotices)
  {
    char acNotice[384];
    (void)snprintf(acNotice, sizeof(acNotice),
                   "JUDGE_HOOK_FALLBACK: %.240s (fell back to deterministic validation)",
                   (NULL != pcReason) ? pcReason : "eval service unavailable");
    (void)dao_sv_push(pstNotices, acNotice);
  }
  return DAO_ERR_OK;
}

static bool_t dao__jh_has_botflow_env(void)
{
  char acEnvUrl[512];
  char acEnvTok[256];
  bool_t bHas = DM_FALSE;

  memset(acEnvUrl, 0, sizeof(acEnvUrl));
  memset(acEnvTok, 0, sizeof(acEnvTok));
  if ((DM_OK == dao_plat_getenv("BOTFLOW_EVAL_URL", acEnvUrl, sizeof(acEnvUrl))) &&
      ('\0' != acEnvUrl[0]) &&
      (DM_OK == dao_plat_getenv("BOTFLOW_EVAL_TOKEN", acEnvTok, sizeof(acEnvTok))) &&
      ('\0' != acEnvTok[0]))
  {
    bHas = DM_TRUE;
  }
  dm_mem_zeroize(acEnvTok, sizeof(acEnvTok));
  return bHas;
}

static void dao__jh_format_error(dm_in const dao_json_st *pstErrVal, dm_out char *pcOut,
                                 dm_in size_t uCap)
{
  if ((NULL == pcOut) || (0u == uCap))
  {
    return;
  }
  if ((NULL != pstErrVal) && (DAO_JSON_STR == pstErrVal->eType) &&
      (NULL != pstErrVal->u.pcStr) && ('\0' != pstErrVal->u.pcStr[0]))
  {
    (void)snprintf(pcOut, uCap, "%.200s", pstErrVal->u.pcStr);
    return;
  }
  if ((NULL != pstErrVal) && (DAO_JSON_OBJ == pstErrVal->eType))
  {
    const char *pcCode = dao_st_jstr(pstErrVal, "code");
    const char *pcMsg = dao_st_jstr(pstErrVal, "message");
    bool_t bHasCode = (NULL != pcCode) && ('\0' != pcCode[0]);
    bool_t bHasMsg = (NULL != pcMsg) && ('\0' != pcMsg[0]);
    if ((DM_TRUE == bHasCode) && (DM_TRUE == bHasMsg))
    {
      (void)snprintf(pcOut, uCap, "%.63s: %.150s", pcCode, pcMsg);
      return;
    }
    if (DM_TRUE == bHasCode)
    {
      (void)snprintf(pcOut, uCap, "%.200s", pcCode);
      return;
    }
    if (DM_TRUE == bHasMsg)
    {
      (void)snprintf(pcOut, uCap, "%.200s", pcMsg);
      return;
    }
  }
  (void)snprintf(pcOut, uCap, "unknown error");
}

bool_t dao_judge_hook_is_active(dm_in const dao_config_st *pstCfg)
{
  if (NULL == pstCfg)
  {
    return DM_FALSE;
  }
  return ((DM_TRUE == pstCfg->stJudgeHook.bEnabled) || (DM_TRUE == dao__jh_has_botflow_env()))
             ? DM_TRUE
             : DM_FALSE;
}

dao_err_code_et dao_judge_hook_eval(dm_in const dao_config_st *pstCfg,
                                    dm_in const dao_judge_eval_req_st *pstReq,
                                    dm_out dao_judge_eval_res_st *pstRes,
                                    dm_io dao_sv_st *pstNotices,
                                    dm_out dao_error_st *pstErr)
{
  const dao_cfg_judge_hook_st *pstJh = NULL;
  char acUrl[512];
  char acHost[128];
  char acTarget[256];
  char acTok[256];
  char acAuthHdr[320];
  uint16 u16Port = 0u;
  uint32 u32TimeoutMs = DAO__JH_DEFAULT_TIMEOUT_MS;
  dao_json_st *pstBodyObj = NULL;
  dao_json_st *pstInputClone = NULL;
  dao_json_st *pstSchemaObj = NULL;
  dao_sb_st stWireBody;
  dao_http_hdr_st astHdrs[3];
  size_t uHdrLen = 0u;
  dao_http_cli_req_st stHttpReq;
  dao_http_cli_resp_st stHttpResp;
  dao_json_st *pstRespJson = NULL;
  dao_error_st stTmpErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  if (NULL != pstRes)
  {
    memset(pstRes, 0, sizeof(*pstRes));
    pstRes->eVerdict = DAO_JUDGE_DISABLED;
  }
  if (DM_FALSE == dao_judge_hook_is_active(pstCfg))
  {
    return DAO_ERR_OK;
  }
  if ((NULL == pstReq) || (NULL == pstReq->pcPrompt) || ('\0' == pstReq->pcPrompt[0]))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "judge_hook requires non-empty prompt");
  }

  pstJh = &pstCfg->stJudgeHook;
  u32TimeoutMs = pstJh->u32TimeoutMs;
  if (u32TimeoutMs < DAO__JH_MIN_TIMEOUT_MS)
  {
    u32TimeoutMs = DAO__JH_MIN_TIMEOUT_MS;
  }
  if (u32TimeoutMs > DAO__JH_MAX_TIMEOUT_MS)
  {
    u32TimeoutMs = DAO__JH_MAX_TIMEOUT_MS;
  }

  if (DM_FALSE == dao__jh_resolve_url(pstJh, acUrl, sizeof(acUrl)))
  {
    return dao__jh_handle_fallback(pstJh, "no eval endpoint configured", pstRes, pstNotices,
                                   pstErr);
  }
  dao_err_clear(&stTmpErr);
  if (DM_FALSE == dao__jh_parse_endpoint(acUrl, acHost, sizeof(acHost), &u16Port, acTarget,
                                         sizeof(acTarget), &stTmpErr))
  {
    return dao__jh_handle_fallback(pstJh, stTmpErr.acMessage, pstRes, pstNotices, pstErr);
  }

  /* 严格纯通用 4 字段请求体：{prompt, input, schema, timeout_ms}（零 dao 私有 HTTP 字段） */
  pstBodyObj = dao_json_new_obj();
  pstInputClone =
      (NULL != pstReq->pstInput) ? dao_st_jclone_opt(pstReq->pstInput) : dao_json_new_obj();
  pstSchemaObj = (NULL != pstReq->pstSchema) ? dao_st_jclone_opt(pstReq->pstSchema)
                                             : dao__jh_build_default_schema();
  if ((NULL == pstBodyObj) || (NULL == pstInputClone) || (NULL == pstSchemaObj))
  {
    dao_json_free(pstBodyObj);
    dao_json_free(pstInputClone);
    dao_json_free(pstSchemaObj);
    return dao__jh_handle_fallback(pstJh, "out of memory building eval request", pstRes,
                                   pstNotices, pstErr);
  }
  dao_jset_str(pstBodyObj, "prompt", pstReq->pcPrompt);
  (void)dao_json_obj_set(pstBodyObj, "input", pstInputClone);
  (void)dao_json_obj_set(pstBodyObj, "schema", pstSchemaObj);
  dao_jset_int(pstBodyObj, "timeout_ms", (int64)u32TimeoutMs);

  dao_sb_init(&stWireBody);
  eRc = dao_json_serialize(pstBodyObj, DM_FALSE, &stWireBody);
  dao_json_free(pstBodyObj);
  if ((DAO_ERR_OK != eRc) || (NULL == stWireBody.pcData))
  {
    dao_sb_free(&stWireBody);
    return dao__jh_handle_fallback(pstJh, "failed to serialize eval request", pstRes, pstNotices,
                                   pstErr);
  }

  astHdrs[uHdrLen].pcName = "Content-Type";
  astHdrs[uHdrLen].pcValue = "application/json";
  uHdrLen++;
  astHdrs[uHdrLen].pcName = "Accept";
  astHdrs[uHdrLen].pcValue = "application/json";
  uHdrLen++;

  memset(acTok, 0, sizeof(acTok));
  memset(acAuthHdr, 0, sizeof(acAuthHdr));
  if ((DM_OK == dao_plat_getenv("BOTFLOW_EVAL_TOKEN", acTok, sizeof(acTok))) && ('\0' != acTok[0]))
  {
    (void)snprintf(acAuthHdr, sizeof(acAuthHdr), "Bearer %s", acTok);
    astHdrs[uHdrLen].pcName = "Authorization";
    astHdrs[uHdrLen].pcValue = acAuthHdr;
    uHdrLen++;
  }

  memset(&stHttpReq, 0, sizeof(stHttpReq));
  stHttpReq.pcHost = acHost;
  stHttpReq.u16Port = u16Port;
  stHttpReq.pcMethod = "POST";
  stHttpReq.pcTarget = acTarget;
  stHttpReq.pstHdrs = astHdrs;
  stHttpReq.uHdrLen = uHdrLen;
  stHttpReq.pcBody = stWireBody.pcData;
  stHttpReq.uBodyLen = stWireBody.uLen;
  stHttpReq.u32TimeoutMs = u32TimeoutMs;

  dao_http_client_call(&stHttpReq, &stHttpResp);
  dm_mem_zeroize(acTok, sizeof(acTok));
  dm_mem_zeroize(acAuthHdr, sizeof(acAuthHdr));
  dao_sb_free(&stWireBody);

  if ((DM_FALSE == stHttpResp.bConnected) || (DM_TRUE == stHttpResp.bTimedOut) ||
      (DM_TRUE == stHttpResp.bBadGateway) || (DM_TRUE == stHttpResp.bTooLarge))
  {
    const char *pcWhy = (DM_TRUE == stHttpResp.bTimedOut) ? "eval endpoint timed out"
                                                          : "eval endpoint unreachable";
    dao_sb_free(&stHttpResp.stBody);
    return dao__jh_handle_fallback(pstJh, pcWhy, pstRes, pstNotices, pstErr);
  }

  if (200 != stHttpResp.iStatus)
  {
    char acMsg[96];
    (void)snprintf(acMsg, sizeof(acMsg), "eval endpoint returned HTTP %d", stHttpResp.iStatus);
    dao_sb_free(&stHttpResp.stBody);
    return dao__jh_handle_fallback(pstJh, acMsg, pstRes, pstNotices, pstErr);
  }

  dao_err_clear(&stTmpErr);
  if ((NULL == stHttpResp.stBody.pcData) ||
      (DAO_ERR_OK != dao_json_parse(stHttpResp.stBody.pcData, &pstRespJson, &stTmpErr)) ||
      (NULL == pstRespJson) || (DAO_JSON_OBJ != pstRespJson->eType))
  {
    dao_json_free(pstRespJson);
    dao_sb_free(&stHttpResp.stBody);
    return dao__jh_handle_fallback(pstJh, "invalid JSON response from eval endpoint", pstRes,
                                   pstNotices, pstErr);
  }
  dao_sb_free(&stHttpResp.stBody);

  /* 严格纯通用响应字段：{ok, output, error, audit_id, elapsed_ms} */
  {
    const dao_json_st *pstOk = dao_json_obj_get(pstRespJson, "ok");
    const dao_json_st *pstOutput = dao_json_obj_get(pstRespJson, "output");
    const dao_json_st *pstErrVal = dao_json_obj_get(pstRespJson, "error");
    const char *pcAuditId = dao_st_jstr(pstRespJson, "audit_id");
    double dElapsed = 0.0;
    const char *pcVerdict = NULL;
    const char *pcReasonCode = NULL;
    const char *pcExpl = NULL;

    if ((NULL != pstRes) && (NULL != pcAuditId))
    {
      (void)snprintf(pstRes->acAuditId, sizeof(pstRes->acAuditId), "%s", pcAuditId);
    }
    if ((NULL != pstRes) && (DM_TRUE == dao_st_jnum(pstRespJson, "elapsed_ms", &dElapsed)) &&
        (dElapsed >= 0.0))
    {
      pstRes->i64ElapsedMs = (int64)dElapsed;
    }

    if ((NULL == pstOk) || (DAO_JSON_BOOL != pstOk->eType) || (DM_FALSE == pstOk->u.bVal))
    {
      char acErrDetail[240];
      char acMsg[288];
      dao__jh_format_error(pstErrVal, acErrDetail, sizeof(acErrDetail));
      (void)snprintf(acMsg, sizeof(acMsg), "eval returned ok=false (%.220s)", acErrDetail);
      dao_json_free(pstRespJson);
      return dao__jh_handle_fallback(pstJh, acMsg, pstRes, pstNotices, pstErr);
    }

    if ((NULL == pstOutput) || (DAO_JSON_OBJ != pstOutput->eType))
    {
      dao_json_free(pstRespJson);
      return dao__jh_handle_fallback(pstJh, "eval response missing output object", pstRes,
                                     pstNotices, pstErr);
    }

    pcVerdict = dao_st_jstr(pstOutput, "verdict");
    pcReasonCode = dao_st_jstr(pstOutput, "reason_code");
    pcExpl = dao_st_jstr(pstOutput, "explanation");

    if (NULL != pstRes)
    {
      if (NULL != pcReasonCode)
      {
        (void)snprintf(pstRes->acReasonCode, sizeof(pstRes->acReasonCode), "%s", pcReasonCode);
      }
      if (NULL != pcExpl)
      {
        (void)snprintf(pstRes->acExplanation, sizeof(pstRes->acExplanation), "%s", pcExpl);
      }
    }

    if ((NULL != pcVerdict) && (0 == strcmp(pcVerdict, "PASS")))
    {
      if (NULL != pstRes)
      {
        pstRes->eVerdict = DAO_JUDGE_PASS;
      }
      dao_json_free(pstRespJson);
      return DAO_ERR_OK;
    }

    if ((NULL != pcVerdict) && (0 == strcmp(pcVerdict, "FAIL")))
    {
      char acRcBuf[64];
      char acExBuf[256];
      char acAudBuf[96];
      if (NULL != pstRes)
      {
        pstRes->eVerdict = DAO_JUDGE_FAIL;
      }
      (void)snprintf(acRcBuf, sizeof(acRcBuf), "%s",
                     ((NULL != pcReasonCode) && ('\0' != pcReasonCode[0])) ? pcReasonCode
                                                                           : "EVAL_REJECTED");
      (void)snprintf(acExBuf, sizeof(acExBuf), "%s",
                     ((NULL != pcExpl) && ('\0' != pcExpl[0])) ? pcExpl : "semantic gate failed");
      (void)snprintf(acAudBuf, sizeof(acAudBuf), "%s",
                     ((NULL != pcAuditId) && ('\0' != pcAuditId[0])) ? pcAuditId : "none");
      dao_json_free(pstRespJson);
      return dao_err_set(pstErr, DAO_ERR_GATE, "JUDGE_HOOK_REJECTED [%s]: %s (audit_id=%s)",
                         acRcBuf, acExBuf, acAudBuf);
    }

    if ((NULL != pcVerdict) && (0 == strcmp(pcVerdict, "ABSTAIN")))
    {
      char acMsg[256];
      (void)snprintf(acMsg, sizeof(acMsg), "eval returned ABSTAIN (%s)",
                     ((NULL != pcExpl) && ('\0' != pcExpl[0])) ? pcExpl : "inconclusive");
      dao_json_free(pstRespJson);
      return dao__jh_handle_fallback(pstJh, acMsg, pstRes, pstNotices, pstErr);
    }

    dao_json_free(pstRespJson);
    return dao__jh_handle_fallback(pstJh, "eval response had unrecognized verdict", pstRes,
                                   pstNotices, pstErr);
  }
}
