/**
 ******************************************************************************
 * @file    dao_hub_client.c
 * @author  dao
 * @version 0.2.1
 * @brief   CLI / MCP 远端 LAN Hub 提案闭环转发器（DAO-107）。
 *
 * 契约：
 * - 零新增工具、零 OS socket 头文件：100% 复用 dao_core 的 dao_http_client；
 * - 仅转发提案闭环 3 工具（dao_report_gap / dao_queue / dao_resolve_gap）；
 * - 未设置 DAO_HUB_URL 或传 --no-hub 时 0 网络 I/O，保持 100% 纯净本机模式；
 * - 配置 DAO_HUB_URL 后不可达或鉴权失败严格 Fail-Fast 报错，严禁静默降级落本地；
 * - 目标流透传守 R-4 契约：args.target_flow > args.flow > 上下文流，report-gap 缺流直拒；
 * - 敏感口令与 Authorization 缓冲全路径 dm_mem_zeroize 擦零。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm/fs_util.h>
#include <dm/mem.h>

#include <ctype.h>  /* isspace */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* strtoul */
#include <string.h> /* memcpy / memset / strcmp / strlen */

#define DAO__HUB_DEF_TIMEOUT_MS 5000u
#define DAO__HUB_MIN_TIMEOUT_MS 500u
#define DAO__HUB_MAX_TIMEOUT_MS 60000u
#define DAO__HUB_MAX_ORPHAN_IDS 10u

static const char *dao__hub_canon_tool(dm_in const char *pcTool)
{
  if ((NULL == pcTool) || ('\0' == pcTool[0]))
  {
    return NULL;
  }
  if ((0 == strcmp(pcTool, "dao_report_gap")) || (0 == strcmp(pcTool, "report-gap")))
  {
    return "dao_report_gap";
  }
  if ((0 == strcmp(pcTool, "dao_queue")) || (0 == strcmp(pcTool, "queue")))
  {
    return "dao_queue";
  }
  if ((0 == strcmp(pcTool, "dao_resolve_gap")) || (0 == strcmp(pcTool, "resolve-gap")))
  {
    return "dao_resolve_gap";
  }
  return NULL;
}

static uint32 dao__hub_resolve_timeout_ms(dm_in uint32 u32CfgTimeoutMs)
{
  char acEnv[64];
  char *pcEnd = NULL;
  unsigned long ulVal = 0ul;

  if ((DM_OK == dao_plat_getenv("DAO_HUB_TIMEOUT_MS", acEnv, sizeof(acEnv))) && ('\0' != acEnv[0]))
  {
    ulVal = strtoul(acEnv, &pcEnd, 10);
    if ((pcEnd != acEnv) && (0ul != ulVal))
    {
      if (ulVal < (unsigned long)DAO__HUB_MIN_TIMEOUT_MS)
      {
        return DAO__HUB_MIN_TIMEOUT_MS;
      }
      if (ulVal > (unsigned long)DAO__HUB_MAX_TIMEOUT_MS)
      {
        return DAO__HUB_MAX_TIMEOUT_MS;
      }
      return (uint32)ulVal;
    }
  }
  if (u32CfgTimeoutMs > 0u)
  {
    if (u32CfgTimeoutMs < DAO__HUB_MIN_TIMEOUT_MS)
    {
      return DAO__HUB_MIN_TIMEOUT_MS;
    }
    if (u32CfgTimeoutMs > DAO__HUB_MAX_TIMEOUT_MS)
    {
      return DAO__HUB_MAX_TIMEOUT_MS;
    }
    return u32CfgTimeoutMs;
  }
  return DAO__HUB_DEF_TIMEOUT_MS;
}

static const char *dao__hub_role_ascii(dm_in dao_role_et eRole)
{
  switch (eRole)
  {
  case DAO_ROLE_POST:
    return "post";
  case DAO_ROLE_QC:
    return "qc";
  case DAO_ROLE_DIRECTOR:
    return "director";
  case DAO_ROLE_USER:
    return "user";
  case DAO_ROLE_MEASURE:
    return "measure";
  default:
    return "post";
  }
}

static dao_err_code_et dao__hub_prepare_body(dm_in const char *pcCanonTool,
                                             dm_in const char *pcCtxFlow,
                                             dm_in const char *pcArgsJson,
                                             dm_out dao_sb_st *pstOutBody,
                                             dm_out dao_error_st *pstErr)
{
  dao_json_st *pstObj = NULL;
  const dao_json_st *pstTf = NULL;
  const dao_json_st *pstFl = NULL;
  const char *pcArgTf = NULL;
  const char *pcArgFl = NULL;
  const char *pcEffFlow = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_clear(pstOutBody);
  eRc = dao_json_parse(((NULL != pcArgsJson) && ('\0' != pcArgsJson[0])) ? pcArgsJson : "{}",
                       &pstObj, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((NULL == pstObj) || (DAO_JSON_OBJ != pstObj->eType))
  {
    dao_json_free(pstObj);
    return dao_err_set(pstErr, DAO_ERR_ARGS, "tool arguments must be a JSON object");
  }

  pstTf = dao_json_obj_get(pstObj, "target_flow");
  if ((NULL != pstTf) && (DAO_JSON_STR == pstTf->eType) && ('\0' != pstTf->u.pcStr[0]))
  {
    pcArgTf = pstTf->u.pcStr;
  }
  pstFl = dao_json_obj_get(pstObj, "flow");
  if ((NULL != pstFl) && (DAO_JSON_STR == pstFl->eType) && ('\0' != pstFl->u.pcStr[0]))
  {
    pcArgFl = pstFl->u.pcStr;
  }

  if (NULL != pcArgTf)
  {
    pcEffFlow = pcArgTf;
  }
  else if (NULL != pcArgFl)
  {
    pcEffFlow = pcArgFl;
  }
  else if ((NULL != pcCtxFlow) && ('\0' != pcCtxFlow[0]))
  {
    pcEffFlow = pcCtxFlow;
  }

  if (0 == strcmp(pcCanonTool, "dao_report_gap"))
  {
    if ((NULL == pcEffFlow) || ('\0' == pcEffFlow[0]))
    {
      dao_json_free(pstObj);
      return dao_err_set(
          pstErr, DAO_ERR_ARGS,
          "dao_report_gap requires an explicit --flow or target_flow when forwarding to hub");
    }
    (void)dao_json_obj_set(pstObj, "target_flow", dao_json_new_str(pcEffFlow));
  }
  else if (0 == strcmp(pcCanonTool, "dao_queue"))
  {
    const dao_json_st *pstAll = dao_json_obj_get(pstObj, "all_flows");
    bool_t bAllFlows =
        ((NULL != pstAll) && (DAO_JSON_BOOL == pstAll->eType) && (DM_TRUE == pstAll->u.bVal))
            ? DM_TRUE
            : DM_FALSE;
    if ((DM_TRUE == bAllFlows) && ((NULL == pcEffFlow) || ('\0' == pcEffFlow[0])))
    {
      (void)dao_json_obj_set(pstObj, "target_flow", dao_json_new_str("ti"));
    }
    else if ((NULL != pcEffFlow) && ('\0' != pcEffFlow[0]))
    {
      (void)dao_json_obj_set(pstObj, "target_flow", dao_json_new_str(pcEffFlow));
    }
  }
  else if (0 == strcmp(pcCanonTool, "dao_resolve_gap"))
  {
    if ((NULL != pcEffFlow) && ('\0' != pcEffFlow[0]))
    {
      (void)dao_json_obj_set(pstObj, "target_flow", dao_json_new_str(pcEffFlow));
    }
  }

  eRc = dao_json_serialize(pstObj, DM_FALSE, pstOutBody);
  dao_json_free(pstObj);
  return eRc;
}

static dao_err_code_et dao__hub_map_err_code(dm_in const char *pcCode, dm_in int iHttpStatus)
{
  if (NULL != pcCode)
  {
    if (0 == strcmp(pcCode, "args"))
    {
      return DAO_ERR_ARGS;
    }
    if (0 == strcmp(pcCode, "gate"))
    {
      return DAO_ERR_GATE;
    }
    if ((0 == strcmp(pcCode, "permission")) || (0 == strcmp(pcCode, "forbidden")) ||
        (0 == strcmp(pcCode, "unauthorized")))
    {
      return DAO_ERR_PERMISSION;
    }
    if (0 == strcmp(pcCode, "not_found"))
    {
      return DAO_ERR_NOT_FOUND;
    }
    if (0 == strcmp(pcCode, "conflict"))
    {
      return DAO_ERR_CONFLICT;
    }
    if (0 == strcmp(pcCode, "io"))
    {
      return DAO_ERR_IO;
    }
  }
  if ((401 == iHttpStatus) || (403 == iHttpStatus))
  {
    return DAO_ERR_PERMISSION;
  }
  if (404 == iHttpStatus)
  {
    return DAO_ERR_NOT_FOUND;
  }
  if (400 == iHttpStatus)
  {
    return DAO_ERR_ARGS;
  }
  return DAO_ERR_IO;
}

static dao_json_st *dao__hub_obj_get_mut(dm_io dao_json_st *pstObj, dm_in const char *pcKey)
{
  size_t uI = 0u;

  if ((NULL == pstObj) || (DAO_JSON_OBJ != pstObj->eType) || (NULL == pcKey))
  {
    return NULL;
  }
  for (uI = 0u; uI < pstObj->u.stObj.uLen; uI++)
  {
    if ((NULL != pstObj->u.stObj.pstItems[uI].pcKey) &&
        (0 == strcmp(pstObj->u.stObj.pstItems[uI].pcKey, pcKey)))
    {
      return pstObj->u.stObj.pstItems[uI].pstVal;
    }
  }
  return NULL;
}

static void dao__hub_maybe_inject_local_orphans(dm_in const char *pcRoot,
                                                dm_io dao_json_st *pstResObj)
{
  const dao_json_st *pstAllFlows = NULL;
  const dao_json_st *pstSec = NULL;
  const dao_json_st *pstItems = NULL;
  dao_sv_st stLocalIds;
  dao_sv_st stRemoteIds;
  dao_sv_st stOrphans;
  size_t uLocalTot = 0u;
  size_t uI = 0u;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]) || (NULL == pstResObj) ||
      (DAO_JSON_OBJ != pstResObj->eType))
  {
    return;
  }
  /* R-1 精确门禁：仅当 all_flows==true 且 section 属于 {"all","gaps"} 时执行本地孤儿差集 */
  pstAllFlows = dao_json_obj_get(pstResObj, "all_flows");
  pstSec = dao_json_obj_get(pstResObj, "section");
  if ((NULL == pstAllFlows) || (DAO_JSON_BOOL != pstAllFlows->eType) ||
      (DM_TRUE != pstAllFlows->u.bVal) || (NULL == pstSec) || (DAO_JSON_STR != pstSec->eType))
  {
    return;
  }
  if ((0 != strcmp(pstSec->u.pcStr, "all")) && (0 != strcmp(pstSec->u.pcStr, "gaps")))
  {
    return;
  }

  dao_sv_init(&stLocalIds);
  if ((DAO_ERR_OK != dao_state_scan_local_open_gaps(pcRoot, &uLocalTot, &stLocalIds, 0u)) ||
      (0u == uLocalTot))
  {
    dao_sv_free(&stLocalIds);
    return;
  }

  dao_sv_init(&stRemoteIds);
  pstItems = dao_json_obj_get(pstResObj, "items");
  if ((NULL != pstItems) && (DAO_JSON_ARR == pstItems->eType))
  {
    for (uI = 0u; uI < pstItems->u.stArr.uLen; uI++)
    {
      const dao_json_st *pstRow = pstItems->u.stArr.ppstItems[uI];
      if ((NULL != pstRow) && (DAO_JSON_OBJ == pstRow->eType))
      {
        const dao_json_st *pstGid = dao_json_obj_get(pstRow, "gap");
        if ((NULL != pstGid) && (DAO_JSON_STR == pstGid->eType) && ('\0' != pstGid->u.pcStr[0]))
        {
          (void)dao_sv_push(&stRemoteIds, pstGid->u.pcStr);
        }
      }
    }
  }

  dao_sv_init(&stOrphans);
  for (uI = 0u; uI < stLocalIds.uLen; uI++)
  {
    const char *pcId = stLocalIds.ppcItems[uI];
    if ((DM_FALSE == dao_sv_contains(&stRemoteIds, pcId)) &&
        (DM_FALSE == dao_sv_contains(&stOrphans, pcId)))
    {
      (void)dao_sv_push(&stOrphans, pcId);
    }
  }

  if (stOrphans.uLen > 0u)
  {
    dao_json_st *pstArr = dao_json_new_arr();
    size_t uLim = (stOrphans.uLen < DAO__HUB_MAX_ORPHAN_IDS) ? stOrphans.uLen
                                                             : DAO__HUB_MAX_ORPHAN_IDS;
    char acWarn[256];

    for (uI = 0u; uI < uLim; uI++)
    {
      (void)dao_json_arr_push(pstArr, dao_json_new_str(stOrphans.ppcItems[uI]));
    }
    (void)snprintf(
        acWarn, sizeof(acWarn),
        "detected %zu local open gap(s) not on hub; run 'dao --no-hub queue --all-flows' to "
        "inspect/migrate",
        stOrphans.uLen);
    (void)dao_json_obj_set(pstResObj, "local_unpushed_gaps",
                           dao_json_new_int((int64)stOrphans.uLen));
    (void)dao_json_obj_set(pstResObj, "local_unpushed_gap_ids", pstArr);
    (void)dao_json_obj_set(pstResObj, "local_unpushed_warning", dao_json_new_str(acWarn));
  }

  dao_sv_free(&stOrphans);
  dao_sv_free(&stRemoteIds);
  dao_sv_free(&stLocalIds);
  return;
}

bool_t dao_hub_is_forward_tool(dm_in const char *pcTool)
{
  return (NULL != dao__hub_canon_tool(pcTool)) ? DM_TRUE : DM_FALSE;
}

bool_t dao_hub_should_forward(dm_in const char *pcTool, dm_in bool_t bNoHub)
{
  if (DM_TRUE == bNoHub)
  {
    return DM_FALSE;
  }
  if (DM_FALSE == dao_hub_is_forward_tool(pcTool))
  {
    return DM_FALSE;
  }
  return dao_hub_config_present(bNoHub);
}

dao_err_code_et dao_hub_forward_call(dm_in const dao_hub_fwd_req_st *pstReq,
                                     dm_out dao_sb_st *pstOutJson, dm_out dao_error_st *pstErr)
{
  const char *pcCanon = NULL;
  dao_hub_cfg_st stCfg;
  char acHost[256];
  uint16 u16Port = 0u;
  char acTok[256];
  char acAuth[320];
  char acTarget[96];
  dao_sb_st stBody;
  dao_sb_st stEncName;
  dao_sb_st stDev;
  dao_http_hdr_st astHdrs[8];
  size_t uHdrCnt = 0u;
  dao_http_cli_req_st stHttpReq;
  dao_http_cli_resp_st stHttpResp;
  dao_json_st *pstRespDoc = NULL;
  dao_error_st stParseErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  if ((NULL == pstReq) || (NULL == pstOutJson))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid hub forward request");
  }
  dao_sb_clear(pstOutJson);
  pcCanon = dao__hub_canon_tool(pstReq->pcTool);
  if (NULL == pcCanon)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "tool %s is not eligible for hub forwarding",
                       (NULL != pstReq->pcTool) ? pstReq->pcTool : "(null)");
  }
  eRc = dao_hub_config_resolve(DM_FALSE, &stCfg, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if (DAO_HUB_SRC_NONE == stCfg.eSource)
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "DAO_HUB_URL / hub.json is not configured");
  }
  eRc = dao_http_parse_url(stCfg.acUrl, acHost, sizeof(acHost), &u16Port, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }

  memset(acTok, 0, sizeof(acTok));
  memset(acAuth, 0, sizeof(acAuth));
  dao_sb_init(&stBody);
  dao_sb_init(&stEncName);
  dao_sb_init(&stDev);
  memset(&stHttpResp, 0, sizeof(stHttpResp));
  dao_sb_init(&stHttpResp.stBody);

  eRc = dao_hub_load_token_ex(&stCfg, acTok, sizeof(acTok), pstErr);
  if (DAO_ERR_OK != eRc)
  {
    goto cleanup;
  }
  eRc = dao__hub_prepare_body(pcCanon, pstReq->pcFlow, pstReq->pcArgsJson, &stBody, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    goto cleanup;
  }

  (void)snprintf(acAuth, sizeof(acAuth), "Bearer %s", acTok);
  (void)snprintf(acTarget, sizeof(acTarget), "/api/%s", pcCanon);

  astHdrs[uHdrCnt].pcName = "Content-Type";
  astHdrs[uHdrCnt].pcValue = "application/json; charset=utf-8";
  uHdrCnt++;
  astHdrs[uHdrCnt].pcName = "Authorization";
  astHdrs[uHdrCnt].pcValue = acAuth;
  uHdrCnt++;

  if (NULL != pstReq->pstActor)
  {
    const char *pcPlat =
        ((NULL != pstReq->pstActor->pcPlatform) && ('\0' != pstReq->pstActor->pcPlatform[0]))
            ? pstReq->pstActor->pcPlatform
            : "cli";
    astHdrs[uHdrCnt].pcName = "X-Dao-Caller-Role";
    astHdrs[uHdrCnt].pcValue = dao__hub_role_ascii(pstReq->pstActor->eRole);
    uHdrCnt++;
    if ((NULL != pstReq->pstActor->pcName) && ('\0' != pstReq->pstActor->pcName[0]))
    {
      dao_serve_percent_encode(pstReq->pstActor->pcName, &stEncName);
      if ((NULL != stEncName.pcData) && (stEncName.uLen > 0u))
      {
        astHdrs[uHdrCnt].pcName = "X-Dao-Caller-Name";
        astHdrs[uHdrCnt].pcValue = stEncName.pcData;
        uHdrCnt++;
      }
    }
    astHdrs[uHdrCnt].pcName = "X-Dao-Caller-Platform";
    astHdrs[uHdrCnt].pcValue = pcPlat;
    uHdrCnt++;
  }
  if ((DAO_ERR_OK == dao_records_device_name(&stDev)) && (NULL != stDev.pcData) &&
      (stDev.uLen > 0u))
  {
    astHdrs[uHdrCnt].pcName = "X-Dao-Caller-Device";
    astHdrs[uHdrCnt].pcValue = stDev.pcData;
    uHdrCnt++;
  }

  memset(&stHttpReq, 0, sizeof(stHttpReq));
  stHttpReq.pcHost = acHost;
  stHttpReq.u16Port = u16Port;
  stHttpReq.pcMethod = "POST";
  stHttpReq.pcTarget = acTarget;
  stHttpReq.pstHdrs = astHdrs;
  stHttpReq.uHdrLen = uHdrCnt;
  stHttpReq.pcBody = (NULL != stBody.pcData) ? stBody.pcData : "{}";
  stHttpReq.uBodyLen = stBody.uLen;
  stHttpReq.u32TimeoutMs = dao__hub_resolve_timeout_ms(stCfg.u32TimeoutMs);

  dao_http_client_call(&stHttpReq, &stHttpResp);
  dm_mem_zeroize(acTok, sizeof(acTok));
  dm_mem_zeroize(acAuth, sizeof(acAuth));

  if ((DM_FALSE == stHttpResp.bConnected) || (DM_TRUE == stHttpResp.bTimedOut) ||
      (DM_TRUE == stHttpResp.bTooLarge) || (DM_TRUE == stHttpResp.bBadGateway) ||
      (stHttpResp.iStatus <= 0))
  {
    if (DM_TRUE == stHttpResp.bTimedOut)
    {
      eRc = dao_err_set(pstErr, DAO_ERR_IO, "hub request timed out (%s:%u)", acHost,
                        (unsigned)u16Port);
    }
    else if (DM_TRUE == stHttpResp.bTooLarge)
    {
      eRc = dao_err_set(pstErr, DAO_ERR_IO, "hub response exceeded size limit");
    }
    else
    {
      eRc = dao_err_set(pstErr, DAO_ERR_IO, "failed to reach DAO_HUB_URL (%s:%u)", acHost,
                        (unsigned)u16Port);
    }
    dao_err_set_hint(pstErr, "hub unreachable; pass --no-hub or unset DAO_HUB_URL for local mode");
    goto cleanup;
  }

  dao_err_clear(&stParseErr);
  if ((NULL != stHttpResp.stBody.pcData) && (stHttpResp.stBody.uLen > 0u) &&
      (DAO_ERR_OK == dao_json_parse(stHttpResp.stBody.pcData, &pstRespDoc, &stParseErr)) &&
      (NULL != pstRespDoc) && (DAO_JSON_OBJ == pstRespDoc->eType))
  {
    const dao_json_st *pstOk = dao_json_obj_get(pstRespDoc, "ok");
    if ((200 == stHttpResp.iStatus) && (NULL != pstOk) && (DAO_JSON_BOOL == pstOk->eType) &&
        (DM_TRUE == pstOk->u.bVal))
    {
      dao_json_st *pstRes = dao__hub_obj_get_mut(pstRespDoc, "result");
      if (NULL != pstRes)
      {
        if (0 == strcmp(pcCanon, "dao_queue"))
        {
          dao__hub_maybe_inject_local_orphans(pstReq->pcRoot, pstRes);
        }
        eRc = dao_json_serialize(pstRes, DM_FALSE, pstOutJson);
      }
      else
      {
        eRc = dao_sb_append(pstOutJson, "{}");
      }
      goto cleanup;
    }
    {
      const dao_json_st *pstErrObj = dao_json_obj_get(pstRespDoc, "error");
      const char *pcCode = NULL;
      const char *pcMsg = NULL;
      const char *pcHint = NULL;
      if ((NULL != pstErrObj) && (DAO_JSON_OBJ == pstErrObj->eType))
      {
        const dao_json_st *pstF = dao_json_obj_get(pstErrObj, "code");
        if ((NULL != pstF) && (DAO_JSON_STR == pstF->eType))
        {
          pcCode = pstF->u.pcStr;
        }
        pstF = dao_json_obj_get(pstErrObj, "message");
        if ((NULL != pstF) && (DAO_JSON_STR == pstF->eType))
        {
          pcMsg = pstF->u.pcStr;
        }
        pstF = dao_json_obj_get(pstErrObj, "hint");
        if ((NULL != pstF) && (DAO_JSON_STR == pstF->eType))
        {
          pcHint = pstF->u.pcStr;
        }
      }
      eRc = dao__hub_map_err_code(pcCode, stHttpResp.iStatus);
      (void)dao_err_set(pstErr, eRc, "%s",
                        ((NULL != pcMsg) && ('\0' != pcMsg[0])) ? pcMsg : "hub request failed");
      if ((NULL != pcHint) && ('\0' != pcHint[0]))
      {
        dao_err_set_hint(pstErr, pcHint);
      }
      goto cleanup;
    }
  }

  eRc = dao__hub_map_err_code(NULL, stHttpResp.iStatus);
  (void)dao_err_set(pstErr, eRc, "hub returned unexpected HTTP %d", stHttpResp.iStatus);
  if (stHttpResp.iStatus >= 500)
  {
    dao_err_set_hint(pstErr, "hub unreachable; pass --no-hub or unset DAO_HUB_URL for local mode");
  }

cleanup:
  dm_mem_zeroize(acTok, sizeof(acTok));
  dm_mem_zeroize(acAuth, sizeof(acAuth));
  dao_json_free(pstRespDoc);
  dao_sb_free(&stHttpResp.stBody);
  dao_sb_free(&stDev);
  dao_sb_free(&stEncName);
  dao_sb_free(&stBody);
  return eRc;
}
