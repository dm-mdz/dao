/**
 ******************************************************************************
 * @file    dao_mcp.c
 * @author  dao
 * @version 0.2.0
 * @brief   dao MCP stdio JSON-RPC 2.0 薄壳（对齐 mcp.rs，严格零 stdout 日志污染）。
 *
 * 契约：
 * - 启动首行强制初始化 dm_log 仅输出至 stderr，严禁任何诊断字节进入 stdout；
 * - 支持单请求、JSON-RPC 2.0 批处理、通知（无 id 不回）、超长行防护；
 * - initialize 协商 2025-06-18 / 2025-03-26 / 2024-11-05；
 * - tools/list 按角色过滤、隐藏冻结工具 dao_present 与参数 on_behalf、
 *   按角色注入 as_user/quote、按 !mutating 标 annotations.readOnlyHint；
 * - tools/call 统一透传 dao_call()，错误码 -32700 / -32601 / -32602 规范返回，
 *   畸形报文后进程保持存活继续服务后续请求。
 ******************************************************************************
 */

#include "dao_internal.h"

#define DM_LOG_MOD "dao-mcp"
#include <dm/log.h>

#include <ctype.h>  /* isspace */
#include <errno.h>  /* errno / EINTR */
#include <stdio.h>  /* clearerr / ferror / fgetc / fputs / fflush / stdin / stdout / stderr / EOF / snprintf */
#include <stdlib.h> /* strtoul */
#include <string.h> /* memset / strcmp / strncmp / strlen */
#ifndef _WIN32
#include <signal.h> /* signal / SIGPIPE / SIG_IGN */
#endif

#define DAO__MCP_DEFAULT_MAX_LINE ((size_t)1024u * 1024u)
#define DAO__MCP_MAX_SLOTS 8u

static const char *const s_apcSupportedVers[] = {"2025-06-18", "2025-03-26", "2024-11-05"};

static const char *s_pcMcpInstructions =
    "dao 卡片工具（0.2.1）。阴类固定链用 dao_select_chain 一次选齐，阳类带目的用 "
    "dao_search -> dao_view -> dao_select，交账用一步 dao_finish（自动采集水位与轨迹对账）；"
    "常驻 MCP 仅用于薄主控单身份，并发子体走 CLI --name。"
    "重复固定任务用 dao_reuse 沿用已验证整链，等上游用 dao_wait，断点用 dao_status。";

static const char *const s_apcCoreMcpTools[] = {
    "dao_start_task", "dao_search",        "dao_view",        "dao_select",
    "dao_select_chain", "dao_skip",        "dao_back",        "dao_reuse",
    "dao_report_gap", "dao_resolve_gap",   "dao_finish",      "dao_status",
    "dao_trace",      "dao_review",        "dao_problems",    "dao_draft",
    "dao_queue",      "dao_approve",       "dao_write",       "dao_settled_query",
    "dao_settled",    "dao_usage",         "dao_model_stats", "dao_lock_status"};

typedef struct dao__mcp_slot
{
  char acFlow[64];
  dao_ctx_st *pstCtx;
} dao__mcp_slot_st;

typedef struct dao__mcp_srv
{
  const char *pcRoot;
  char acDefaultFlow[64];
  dao__mcp_slot_st astSlots[DAO__MCP_MAX_SLOTS];
  size_t uSlotLen;
  size_t uEvictNext;
  const dao_actor_st *pstActor;
  bool_t bAllTools;
} dao__mcp_srv_st;

static dao_ctx_st *dao__mcp_resolve_ctx(dm_io dao__mcp_srv_st *pstSrv, dm_in const char *pcFlow,
                                        dm_out dao_error_st *pstErr)
{
  const char *pcKey = ((NULL != pcFlow) && ('\0' != pcFlow[0])) ? pcFlow : pstSrv->acDefaultFlow;
  dao_ctx_st *pstNew = NULL;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstSrv->uSlotLen; uIdx++)
  {
    if (0 == strcmp(pstSrv->astSlots[uIdx].acFlow, pcKey))
    {
      return pstSrv->astSlots[uIdx].pstCtx;
    }
  }
  if (DAO_ERR_OK !=
      dao_ctx_open(pstSrv->pcRoot, ('\0' != pcKey[0]) ? pcKey : NULL, &pstNew, pstErr))
  {
    return NULL;
  }
  if (pstSrv->uSlotLen < DAO__MCP_MAX_SLOTS)
  {
    uIdx = pstSrv->uSlotLen++;
  }
  else
  {
    uIdx = (pstSrv->uEvictNext % (DAO__MCP_MAX_SLOTS - 1u)) + 1u;
    pstSrv->uEvictNext++;
    dao_ctx_free(pstSrv->astSlots[uIdx].pstCtx);
  }
  (void)snprintf(pstSrv->astSlots[uIdx].acFlow, sizeof(pstSrv->astSlots[uIdx].acFlow), "%s", pcKey);
  pstSrv->astSlots[uIdx].pstCtx = pstNew;
  return pstNew;
}

static bool_t dao__is_core_mcp_tool(dm_in const char *pcName)
{
  size_t uIdx = 0u;

  if (NULL == pcName)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < (sizeof(s_apcCoreMcpTools) / sizeof(s_apcCoreMcpTools[0])); uIdx++)
  {
    if (0 == strcmp(pcName, s_apcCoreMcpTools[uIdx]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static dao_json_st *dao__json_clone(dm_in const dao_json_st *pstNode)
{
  dao_sb_st stRaw;
  dao_json_st *pstCopy = NULL;
  dao_error_st stErr;

  if (NULL == pstNode)
  {
    return dao_json_new_null();
  }
  dao_sb_init(&stRaw);
  if (DAO_ERR_OK != dao_json_serialize(pstNode, DM_FALSE, &stRaw))
  {
    dao_sb_free(&stRaw);
    return dao_json_new_null();
  }
  dao_err_clear(&stErr);
  if (DAO_ERR_OK !=
      dao_json_parse((NULL != stRaw.pcData) ? stRaw.pcData : "null", &pstCopy, &stErr))
  {
    pstCopy = dao_json_new_null();
  }
  dao_sb_free(&stRaw);
  return pstCopy;
}

static dao_json_st *dao__rpc_ok(dm_in const dao_json_st *pstId, dm_in dao_json_st *pstResult)
{
  dao_json_st *pstResp = dao_json_new_obj();

  (void)dao_json_obj_set(pstResp, "jsonrpc", dao_json_new_str("2.0"));
  (void)dao_json_obj_set(pstResp, "id", dao__json_clone(pstId));
  (void)dao_json_obj_set(pstResp, "result", (NULL != pstResult) ? pstResult : dao_json_new_obj());
  return pstResp;
}

static dao_json_st *dao__rpc_err(dm_in const dao_json_st *pstId, dm_in int iCode,
                                 dm_in const char *pcMsg)
{
  dao_json_st *pstResp = dao_json_new_obj();
  dao_json_st *pstErr = dao_json_new_obj();

  (void)dao_json_obj_set(pstErr, "code", dao_json_new_int((int64)iCode));
  (void)dao_json_obj_set(pstErr, "message",
                         dao_json_new_str((NULL != pcMsg) ? pcMsg : "internal error"));
  (void)dao_json_obj_set(pstResp, "jsonrpc", dao_json_new_str("2.0"));
  (void)dao_json_obj_set(pstResp, "id", dao__json_clone(pstId));
  (void)dao_json_obj_set(pstResp, "error", pstErr);
  return pstResp;
}

static dao_json_st *dao__schema_param_obj(dm_in const char *pcTool, dm_in const char *pcName,
                                          dm_in const char *pcType, dm_in const char *pcDesc)
{
  dao_json_st *pstP = dao_json_new_obj();

  (void)dao_json_obj_set(pstP, "type", dao_json_new_str((NULL != pcType) ? pcType : "string"));
  (void)dao_json_obj_set(pstP, "description", dao_json_new_str((NULL != pcDesc) ? pcDesc : ""));
  if ((NULL != pcType) && (0 == strcmp(pcType, "array")))
  {
    dao_json_st *pstItems = dao_json_new_obj();
    if ((NULL != pcName) && (0 == strcmp(pcName, "preconditions")))
    {
      dao_json_st *pstAnyOf = dao_json_new_arr();
      dao_json_st *pstInt = dao_json_new_obj();
      dao_json_st *pstStr = dao_json_new_obj();
      (void)dao_json_obj_set(pstInt, "type", dao_json_new_str("integer"));
      (void)dao_json_obj_set(pstStr, "type", dao_json_new_str("string"));
      (void)dao_json_arr_push(pstAnyOf, pstInt);
      (void)dao_json_arr_push(pstAnyOf, pstStr);
      (void)dao_json_obj_set(pstItems, "anyOf", pstAnyOf);
    }
    else if ((NULL != pcName) && (0 == strcmp(pcName, "outputs")))
    {
      dao_json_st *pstAnyOf = dao_json_new_arr();
      dao_json_st *pstStr = dao_json_new_obj();
      dao_json_st *pstObj = dao_json_new_obj();
      dao_json_st *pstObjProps = dao_json_new_obj();
      dao_json_st *pstPathProp = dao_json_new_obj();
      dao_json_st *pstObjReq = dao_json_new_arr();
      (void)dao_json_obj_set(pstStr, "type", dao_json_new_str("string"));
      (void)dao_json_obj_set(pstPathProp, "type", dao_json_new_str("string"));
      (void)dao_json_obj_set(pstObjProps, "path", pstPathProp);
      (void)dao_json_arr_push(pstObjReq, dao_json_new_str("path"));
      (void)dao_json_obj_set(pstObj, "type", dao_json_new_str("object"));
      (void)dao_json_obj_set(pstObj, "properties", pstObjProps);
      (void)dao_json_obj_set(pstObj, "required", pstObjReq);
      (void)dao_json_arr_push(pstAnyOf, pstStr);
      (void)dao_json_arr_push(pstAnyOf, pstObj);
      (void)dao_json_obj_set(pstItems, "anyOf", pstAnyOf);
    }
    else if ((NULL != pcName) && (0 == strcmp(pcName, "problems")) && (NULL != pcTool) &&
             ((0 == strcmp(pcTool, "dao_review")) || (0 == strcmp(pcTool, "dao_backfill")) ||
              (0 == strcmp(pcTool, "dao_finish"))))
    {
      (void)dao_json_obj_set(pstItems, "type", dao_json_new_str("object"));
    }
    else
    {
      (void)dao_json_obj_set(pstItems, "type", dao_json_new_str("string"));
    }
    (void)dao_json_obj_set(pstP, "items", pstItems);
  }
  else if ((NULL != pcType) && (0 == strcmp(pcType, "string")) && (NULL != pcName))
  {
    if (0 == strcmp(pcName, "tier"))
    {
      dao_json_st *pstEnum = dao_json_new_arr();
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("L1"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("L2"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("L3"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("L3-script"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("L3-live"));
      (void)dao_json_obj_set(pstP, "enum", pstEnum);
    }
    else if (0 == strcmp(pcName, "doubles"))
    {
      dao_json_st *pstEnum = dao_json_new_arr();
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("none"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("loopback"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("mock"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("partial"));
      (void)dao_json_obj_set(pstP, "enum", pstEnum);
    }
    else if ((0 == strcmp(pcName, "scale")) || (0 == strcmp(pcName, "expected_scale")))
    {
      dao_json_st *pstEnum = dao_json_new_arr();
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("small"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("medium"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("large"));
      (void)dao_json_obj_set(pstP, "enum", pstEnum);
    }
    else if (0 == strcmp(pcName, "lane"))
    {
      dao_json_st *pstEnum = dao_json_new_arr();
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("standard"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("light"));
      (void)dao_json_obj_set(pstP, "enum", pstEnum);
    }
    else if (0 == strcmp(pcName, "resolution"))
    {
      dao_json_st *pstEnum = dao_json_new_arr();
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("\xe5\xb7\xb2\xe8\x90\xbd\xe5\x9c\xb0"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("\xe5\xb7\xb2\xe5\x90\x88\xe5\xb9\xb6"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("\xe4\xb8\x8d\xe9\x87\x87\xe7\xba\xb3"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("\xe9\x87\x8d\xe5\xa4\x8d"));
      (void)dao_json_obj_set(pstP, "enum", pstEnum);
    }
    else if (0 == strcmp(pcName, "u4b"))
    {
      dao_json_st *pstEnum = dao_json_new_arr();
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("PASS"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("SKIP_CLOSED"));
      (void)dao_json_arr_push(pstEnum, dao_json_new_str("SKIP_USER"));
      (void)dao_json_obj_set(pstP, "enum", pstEnum);
    }
  }
  return pstP;
}

static dao_json_st *dao__build_tool_schema(dm_in const dao_tool_spec_st *pstSp,
                                           dm_in dao_role_et eRole)
{
  dao_json_st *pstSchema = dao_json_new_obj();
  dao_json_st *pstProps = dao_json_new_obj();
  dao_json_st *pstReq = dao_json_new_arr();
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < pstSp->uParamLen; uIdx++)
  {
    const dao_tool_param_st *pstP = &pstSp->pstParams[uIdx];
    /* 冻结参数 on_behalf 永不暴露给 MCP 工具表 */
    if ((0 == strcmp(pstSp->pcName, "dao_approve")) && (0 == strcmp(pstP->pcName, "on_behalf")))
    {
      continue;
    }
    (void)dao_json_obj_set(
        pstProps, pstP->pcName,
        dao__schema_param_obj(pstSp->pcName, pstP->pcName, pstP->pcType, pstP->pcDesc));
    if (DM_TRUE == pstP->bRequired)
    {
      (void)dao_json_arr_push(pstReq, dao_json_new_str(pstP->pcName));
    }
  }
  if (DM_TRUE == pstSp->bRelayCapable)
  {
    if ((DAO_ROLE_DIRECTOR == eRole) && (NULL == dao_json_obj_get(pstProps, "as_user")))
    {
      (void)dao_json_obj_set(
          pstProps, "as_user",
          dao__schema_param_obj(pstSp->pcName, "as_user", "boolean",
                                "director relay as unverified user (requires quote)"));
    }
    if (((DAO_ROLE_DIRECTOR == eRole) || (DAO_ROLE_USER == eRole)) &&
        (NULL == dao_json_obj_get(pstProps, "quote")))
    {
      (void)dao_json_obj_set(pstProps, "quote",
                             dao__schema_param_obj(pstSp->pcName, "quote", "string",
                                                   "original user quote (>= 2 chars)"));
    }
  }
  if (NULL == dao_json_obj_get(pstProps, "target_flow"))
  {
    (void)dao_json_obj_set(
        pstProps, "target_flow",
        dao__schema_param_obj(
            pstSp->pcName, "target_flow", "string",
            "optional target flow to switch dynamically (e.g. "
            "code-flow/video-flow/novel-flow/theme-flow/ops-flow/ti)"));
  }
  (void)dao_json_obj_set(pstSchema, "type", dao_json_new_str("object"));
  (void)dao_json_obj_set(pstSchema, "properties", pstProps);
  (void)dao_json_obj_set(pstSchema, "required", pstReq);
  return pstSchema;
}

static dao_json_st *dao__handle_initialize(dm_in const dao_actor_st *pstActor,
                                           dm_in const dao_json_st *pstParams)
{
  const char *pcAsked = NULL;
  const char *pcVer = s_apcSupportedVers[0];
  size_t uIdx = 0u;
  dao_json_st *pstRes = dao_json_new_obj();
  dao_json_st *pstCaps = dao_json_new_obj();
  dao_json_st *pstToolsCap = dao_json_new_obj();
  dao_json_st *pstSrv = dao_json_new_obj();
  dao_sb_st stLabel;
  dao_sb_st stPost;
  dao_sb_st stInst;

  if ((NULL != pstParams) && (DAO_JSON_OBJ == pstParams->eType))
  {
    const dao_json_st *pstV = dao_json_obj_get(pstParams, "protocolVersion");
    if ((NULL != pstV) && (DAO_JSON_STR == pstV->eType))
    {
      pcAsked = pstV->u.pcStr;
    }
  }
  if (NULL != pcAsked)
  {
    for (uIdx = 0u; uIdx < (sizeof(s_apcSupportedVers) / sizeof(s_apcSupportedVers[0])); uIdx++)
    {
      if (0 == strcmp(pcAsked, s_apcSupportedVers[uIdx]))
      {
        pcVer = s_apcSupportedVers[uIdx];
        break;
      }
    }
  }
  dao_sb_init(&stLabel);
  dao_sb_init(&stPost);
  dao_sb_init(&stInst);
  (void)dao_actor_label(pstActor, &stLabel);
  (void)dao_actor_post(pstActor->pcName, &stPost);
  (void)dao_sb_appendf(&stInst, "%s\nactor=%s post=%s platform=%s", s_pcMcpInstructions,
                       (NULL != stLabel.pcData) ? stLabel.pcData : "",
                       (NULL != stPost.pcData) ? stPost.pcData : "",
                       (NULL != pstActor->pcPlatform) ? pstActor->pcPlatform : "mcp");

  (void)dao_json_obj_set(pstToolsCap, "listChanged", dao_json_new_bool(DM_FALSE));
  (void)dao_json_obj_set(pstCaps, "tools", pstToolsCap);
  (void)dao_json_obj_set(pstSrv, "name", dao_json_new_str("dao"));
  (void)dao_json_obj_set(pstSrv, "version", dao_json_new_str(DAO_VERSION_STR));
  (void)dao_json_obj_set(pstRes, "protocolVersion", dao_json_new_str(pcVer));
  (void)dao_json_obj_set(pstRes, "capabilities", pstCaps);
  (void)dao_json_obj_set(pstRes, "serverInfo", pstSrv);
  (void)dao_json_obj_set(pstRes, "instructions",
                         dao_json_new_str((NULL != stInst.pcData) ? stInst.pcData : ""));

  dao_sb_free(&stLabel);
  dao_sb_free(&stPost);
  dao_sb_free(&stInst);
  return pstRes;
}

static dao_json_st *dao__handle_tools_list(dm_in const dao_actor_st *pstActor,
                                           dm_in bool_t bAllTools)
{
  dao_json_st *pstRes = dao_json_new_obj();
  dao_json_st *pstArr = dao_json_new_arr();
  size_t uTotal = dao_tools_count(DM_TRUE);
  uint32 u32Bit = (1u << (unsigned)pstActor->eRole);
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uTotal; uIdx++)
  {
    const dao_tool_spec_st *pstSp = dao_tools_at(uIdx);
    dao_json_st *pstItem = NULL;
    if ((NULL == pstSp) || (DM_TRUE == pstSp->bFrozen) ||
        (0 == strcmp(pstSp->pcName, "dao_tools")) || (0u == (pstSp->u32RoleMask & u32Bit)))
    {
      continue;
    }
    if ((DM_FALSE == bAllTools) && (DM_FALSE == dao__is_core_mcp_tool(pstSp->pcName)))
    {
      continue;
    }
    pstItem = dao_json_new_obj();
    (void)dao_json_obj_set(pstItem, "name", dao_json_new_str(pstSp->pcName));
    (void)dao_json_obj_set(pstItem, "description", dao_json_new_str(pstSp->pcSummary));
    (void)dao_json_obj_set(pstItem, "inputSchema", dao__build_tool_schema(pstSp, pstActor->eRole));
    if (DM_FALSE == pstSp->bMutating)
    {
      dao_json_st *pstAnn = dao_json_new_obj();
      (void)dao_json_obj_set(pstAnn, "readOnlyHint", dao_json_new_bool(DM_TRUE));
      (void)dao_json_obj_set(pstItem, "annotations", pstAnn);
    }
    (void)dao_json_arr_push(pstArr, pstItem);
  }
  (void)dao_json_obj_set(pstRes, "tools", pstArr);
  return pstRes;
}

static dao_json_st *dao__make_tool_content(dm_in const char *pcText, dm_in bool_t bIsError)
{
  dao_json_st *pstRes = dao_json_new_obj();
  dao_json_st *pstArr = dao_json_new_arr();
  dao_json_st *pstItem = dao_json_new_obj();

  (void)dao_json_obj_set(pstItem, "type", dao_json_new_str("text"));
  (void)dao_json_obj_set(pstItem, "text", dao_json_new_str((NULL != pcText) ? pcText : ""));
  (void)dao_json_arr_push(pstArr, pstItem);
  (void)dao_json_obj_set(pstRes, "content", pstArr);
  (void)dao_json_obj_set(pstRes, "isError", dao_json_new_bool(bIsError));
  return pstRes;
}

static dao_json_st *dao__handle_tools_call(dm_io dao__mcp_srv_st *pstSrv,
                                           dm_in const dao_json_st *pstId,
                                           dm_in const dao_json_st *pstParams)
{
  const dao_json_st *pstName = NULL;
  const dao_json_st *pstArgs = NULL;
  const char *pcTargetFlow = NULL;
  dao_ctx_st *pstCtx = NULL;
  dao_sb_st stArgsJson;
  dao_sb_st stOutJson;
  dao_call_req_st stReq;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  dao_json_st *pstReply = NULL;

  if ((NULL == pstParams) || (DAO_JSON_OBJ != pstParams->eType))
  {
    return dao__rpc_err(pstId, -32602, "invalid params: params must be an object");
  }
  pstName = dao_json_obj_get(pstParams, "name");
  if ((NULL == pstName) || (DAO_JSON_STR != pstName->eType) || ('\0' == pstName->u.pcStr[0]))
  {
    return dao__rpc_err(pstId, -32602, "invalid params: missing tool name");
  }
  pstArgs = dao_json_obj_get(pstParams, "arguments");
  if ((NULL != pstArgs) && (DAO_JSON_NULL != pstArgs->eType) && (DAO_JSON_OBJ != pstArgs->eType))
  {
    return dao__rpc_err(pstId, -32602, "invalid params: arguments must be an object");
  }
  if ((NULL != pstArgs) && (DAO_JSON_OBJ == pstArgs->eType))
  {
    const dao_json_st *pstTf = dao_json_obj_get(pstArgs, "target_flow");
    if ((NULL != pstTf) && (DAO_JSON_STR == pstTf->eType) && ('\0' != pstTf->u.pcStr[0]))
    {
      pcTargetFlow = pstTf->u.pcStr;
    }
    else if (0 != strcmp(pstName->u.pcStr, "dao_start_task"))
    {
      const dao_json_st *pstFl = dao_json_obj_get(pstArgs, "flow");
      if ((NULL != pstFl) && (DAO_JSON_STR == pstFl->eType) && ('\0' != pstFl->u.pcStr[0]))
      {
        pcTargetFlow = pstFl->u.pcStr;
      }
    }
  }
  dao_sb_init(&stArgsJson);
  dao_sb_init(&stOutJson);
  if ((NULL != pstArgs) && (DAO_JSON_OBJ == pstArgs->eType))
  {
    (void)dao_json_serialize(pstArgs, DM_FALSE, &stArgsJson);
  }
  else
  {
    (void)dao_sb_append(&stArgsJson, "{}");
  }

  dao_err_clear(&stErr);
  if (DM_TRUE == dao_hub_should_forward(pstName->u.pcStr, DM_FALSE))
  {
    dao_hub_fwd_req_st stFwd;
    memset(&stFwd, 0, sizeof(stFwd));
    stFwd.pcRoot = pstSrv->pcRoot;
    stFwd.pcTool = pstName->u.pcStr;
    if (0 == strcmp(pstName->u.pcStr, "dao_resolve_gap"))
    {
      stFwd.pcFlow = pcTargetFlow;
    }
    else
    {
      stFwd.pcFlow = ((NULL != pcTargetFlow) && ('\0' != pcTargetFlow[0])) ? pcTargetFlow
                                                                           : pstSrv->acDefaultFlow;
    }
    stFwd.pstActor = pstSrv->pstActor;
    stFwd.pcArgsJson = (NULL != stArgsJson.pcData) ? stArgsJson.pcData : "{}";
    DM_LOG_DEBUG("tools/call hub-forward name=%s", pstName->u.pcStr);
    eRc = dao_hub_forward_call(&stFwd, &stOutJson, &stErr);
  }
  else
  {
    pstCtx = dao__mcp_resolve_ctx(pstSrv, pcTargetFlow, &stErr);
    if (NULL == pstCtx)
    {
      dao_sb_free(&stArgsJson);
      dao_sb_free(&stOutJson);
      return dao__rpc_ok(pstId, dao__make_tool_content(stErr.acMessage, DM_TRUE));
    }

    memset(&stReq, 0, sizeof(stReq));
    stReq.pstCtx = pstCtx;
    stReq.pstActor = pstSrv->pstActor;
    stReq.pcTool = pstName->u.pcStr;
    stReq.pcArgsJson = (NULL != stArgsJson.pcData) ? stArgsJson.pcData : "{}";
    dao_err_clear(&stErr);

    DM_LOG_DEBUG("tools/call name=%s", pstName->u.pcStr);
    eRc = dao_call(&stReq, &stOutJson, &stErr);
  }
  if (DAO_ERR_OK == eRc)
  {
    pstReply = dao__rpc_ok(
        pstId,
        dao__make_tool_content((NULL != stOutJson.pcData) ? stOutJson.pcData : "{}", DM_FALSE));
  }
  else if (DAO_ERR_ARGS == eRc)
  {
    pstReply = dao__rpc_err(pstId, -32602, stErr.acMessage);
  }
  else
  {
    dao_sb_st stErrTxt;
    dao_sb_init(&stErrTxt);
    (void)dao_sb_append(&stErrTxt, stErr.acMessage);
    if ('\0' != stErr.acHint[0])
    {
      (void)dao_sb_appendf(&stErrTxt, "\n%s", stErr.acHint);
    }
    pstReply = dao__rpc_ok(
        pstId, dao__make_tool_content((NULL != stErrTxt.pcData) ? stErrTxt.pcData : "", DM_TRUE));
    dao_sb_free(&stErrTxt);
  }
  dao_sb_free(&stArgsJson);
  dao_sb_free(&stOutJson);
  return pstReply;
}

static dao_json_st *dao__handle_one(dm_io dao__mcp_srv_st *pstSrv, dm_in const dao_json_st *pstMsg)
{
  const dao_json_st *pstId = NULL;
  const dao_json_st *pstMethodNode = NULL;
  const dao_json_st *pstParams = NULL;
  const char *pcMethod = NULL;

  if ((NULL == pstMsg) || (DAO_JSON_OBJ != pstMsg->eType))
  {
    return dao__rpc_err(NULL, -32600, "invalid request: expected JSON object");
  }
  pstId = dao_json_obj_get(pstMsg, "id");
  if (NULL == pstId)
  {
    /* 无 id 属于 JSON-RPC 2.0 通知（如 notifications/initialized），不回响应 */
    return NULL;
  }
  pstMethodNode = dao_json_obj_get(pstMsg, "method");
  if ((NULL == pstMethodNode) || (DAO_JSON_STR != pstMethodNode->eType))
  {
    return dao__rpc_err(pstId, -32600, "invalid request: missing method");
  }
  pcMethod = pstMethodNode->u.pcStr;
  pstParams = dao_json_obj_get(pstMsg, "params");
  DM_LOG_DEBUG("mcp method=%s", pcMethod);

  if (0 == strcmp(pcMethod, "initialize"))
  {
    return dao__rpc_ok(pstId, dao__handle_initialize(pstSrv->pstActor, pstParams));
  }
  if (0 == strcmp(pcMethod, "ping"))
  {
    return dao__rpc_ok(pstId, dao_json_new_obj());
  }
  if (0 == strcmp(pcMethod, "tools/list"))
  {
    return dao__rpc_ok(pstId, dao__handle_tools_list(pstSrv->pstActor, pstSrv->bAllTools));
  }
  if (0 == strcmp(pcMethod, "tools/call"))
  {
    return dao__handle_tools_call(pstSrv, pstId, pstParams);
  }
  if (0 == strcmp(pcMethod, "resources/list"))
  {
    dao_json_st *pstR = dao_json_new_obj();
    (void)dao_json_obj_set(pstR, "resources", dao_json_new_arr());
    return dao__rpc_ok(pstId, pstR);
  }
  if (0 == strcmp(pcMethod, "prompts/list"))
  {
    dao_json_st *pstR = dao_json_new_obj();
    (void)dao_json_obj_set(pstR, "prompts", dao_json_new_arr());
    return dao__rpc_ok(pstId, pstR);
  }
  {
    char acMsg[160];
    (void)snprintf(acMsg, sizeof(acMsg), "method not found: %s", pcMethod);
    return dao__rpc_err(pstId, -32601, acMsg);
  }
}

static void dao__emit_json_line(dm_in const dao_json_st *pstReply)
{
  dao_sb_st stOut;

  if (NULL == pstReply)
  {
    return;
  }
  dao_sb_init(&stOut);
  if ((DAO_ERR_OK == dao_json_serialize(pstReply, DM_FALSE, &stOut)) && (NULL != stOut.pcData))
  {
    (void)fputs(stOut.pcData, stdout);
    (void)fputc('\n', stdout);
    (void)fflush(stdout);
  }
  dao_sb_free(&stOut);
  return;
}

static void dao__process_line(dm_io dao__mcp_srv_st *pstSrv, dm_in const char *pcLine)
{
  const char *pcCur = pcLine;
  dao_json_st *pstDoc = NULL;
  dao_json_st *pstReply = NULL;
  dao_error_st stErr;

  if (NULL == pcCur)
  {
    return;
  }
  /* 剥离 Windows 管道首行 UTF-8 BOM */
  if (('\xef' == pcCur[0]) && ('\xbb' == pcCur[1]) && ('\xbf' == pcCur[2]))
  {
    pcCur += 3;
  }
  while (('\0' != *pcCur) && (0 != isspace((unsigned char)*pcCur)))
  {
    pcCur++;
  }
  if ('\0' == *pcCur)
  {
    return;
  }
  dao_err_clear(&stErr);
  if (DAO_ERR_OK != dao_json_parse(pcCur, &pstDoc, &stErr))
  {
    pstReply = dao__rpc_err(NULL, -32700, stErr.acMessage);
    dao__emit_json_line(pstReply);
    dao_json_free(pstReply);
    return;
  }
  if (DAO_JSON_ARR == pstDoc->eType)
  {
    if (0u == pstDoc->u.stArr.uLen)
    {
      pstReply = dao__rpc_err(NULL, -32600, "invalid request: empty batch");
    }
    else
    {
      dao_json_st *pstBatch = dao_json_new_arr();
      size_t uIdx = 0u;
      for (uIdx = 0u; uIdx < pstDoc->u.stArr.uLen; uIdx++)
      {
        dao_json_st *pstOne = dao__handle_one(pstSrv, pstDoc->u.stArr.ppstItems[uIdx]);
        if (NULL != pstOne)
        {
          (void)dao_json_arr_push(pstBatch, pstOne);
        }
      }
      if (pstBatch->u.stArr.uLen > 0u)
      {
        pstReply = pstBatch;
      }
      else
      {
        dao_json_free(pstBatch);
      }
    }
  }
  else
  {
    pstReply = dao__handle_one(pstSrv, pstDoc);
  }
  dao_json_free(pstDoc);
  if (NULL != pstReply)
  {
    dao__emit_json_line(pstReply);
    dao_json_free(pstReply);
  }
  return;
}

/* 读取一行：返回 1=成功，0=EOF，-1=超长已排空本行剩余字节（EINTR 自动重试） */
static int dao__read_bounded_line(dm_io dao_sb_st *pstLine, dm_in size_t uMaxBytes)
{
  int iCh = 0;

  dao_sb_clear(pstLine);
  for (;;)
  {
    errno = 0;
    iCh = fgetc(stdin);
    if (EOF == iCh)
    {
      if ((0 != ferror(stdin)) && (EINTR == errno))
      {
        clearerr(stdin);
        continue;
      }
      break;
    }
    if ('\n' == iCh)
    {
      if ((pstLine->uLen > 0u) && ('\r' == pstLine->pcData[pstLine->uLen - 1u]))
      {
        pstLine->pcData[--pstLine->uLen] = '\0';
      }
      return 1;
    }
    if (pstLine->uLen >= uMaxBytes)
    {
      for (;;)
      {
        errno = 0;
        iCh = fgetc(stdin);
        if (EOF == iCh)
        {
          if ((0 != ferror(stdin)) && (EINTR == errno))
          {
            clearerr(stdin);
            continue;
          }
          break;
        }
        if ('\n' == iCh)
        {
          break;
        }
      }
      return -1;
    }
    (void)dao_sb_append_ch(pstLine, (char)iCh);
  }
  return (pstLine->uLen > 0u) ? 1 : 0;
}

static size_t dao__resolve_max_line(void)
{
  char acEnv[64];

  if (DM_OK == dao_plat_getenv("DAO_MCP_MAX_LINE", acEnv, sizeof(acEnv)))
  {
    unsigned long ulV = strtoul(acEnv, NULL, 10);
    if (ulV >= 128ul)
    {
      return (size_t)ulV;
    }
  }
  return DAO__MCP_DEFAULT_MAX_LINE;
}

static bool_t dao__should_debug_log(dm_in bool_t bFlag)
{
  char acEnv[32];

  if (DM_TRUE == bFlag)
  {
    return DM_TRUE;
  }
  if ((DM_OK == dao_plat_getenv("DM_LOG_DEBUG", acEnv, sizeof(acEnv))) && ('\0' != acEnv[0]) &&
      (0 != strcmp(acEnv, "0")))
  {
    return DM_TRUE;
  }
  if ((DM_OK == dao_plat_getenv("DAO_LOG_LEVEL", acEnv, sizeof(acEnv))) &&
      (0 == dao_strcasecmp(acEnv, "debug")))
  {
    return DM_TRUE;
  }
  return DM_FALSE;
}

int dao_mcp_serve(dm_in const char *pcRoot, dm_in const char *pcFlow,
                  dm_in const dao_actor_st *pstActor, dm_in bool_t bDebugLog,
                  dm_in bool_t bAllTools)
{
  dm_log_level_et eLvl =
      (DM_TRUE == dao__should_debug_log(bDebugLog)) ? DM_LOG_LEVEL_DEBUG : DM_LOG_LEVEL_WARN;
  dao_ctx_st *pstCtx = NULL;
  dao_actor_st stNorm;
  dao__mcp_srv_st stSrv;
  dao_error_st stErr;
  dao_sb_st stLine;
  size_t uMaxLine = 0u;
  int iRead = 0;

  /* 启动首行：忽略 SIGPIPE + 强制将 dm_log 仅指向 stderr，杜绝任何日志污染 stdout */
#ifndef _WIN32
  (void)signal(SIGPIPE, SIG_IGN);
#endif
  (void)dm_log_init(NULL, "dao-mcp", eLvl, 0, 0);
  dm_log_set_console(1);
  DM_LOG_DEBUG("dao mcp starting (root=%s flow=%s all_tools=%d)", (NULL != pcRoot) ? pcRoot : "",
               (NULL != pcFlow) ? pcFlow : "", (int)bAllTools);

  dao_err_clear(&stErr);
  if (DAO_ERR_OK != dao_actor_normalize(pstActor, &stNorm, &stErr))
  {
    DM_LOG_ERROR("actor invalid: %s", stErr.acMessage);
    dm_log_close();
    return 1;
  }
  if (DAO_ERR_OK != dao_ctx_open(pcRoot, pcFlow, &pstCtx, &stErr))
  {
    DM_LOG_ERROR("ctx open failed: %s", stErr.acMessage);
    dao_actor_free(&stNorm);
    dm_log_close();
    return dao_err_exit_code(stErr.eCode);
  }

  memset(&stSrv, 0, sizeof(stSrv));
  stSrv.pcRoot = pcRoot;
  (void)snprintf(stSrv.acDefaultFlow, sizeof(stSrv.acDefaultFlow), "%s",
                 (NULL != pcFlow) ? pcFlow : "");
  (void)snprintf(stSrv.astSlots[0].acFlow, sizeof(stSrv.astSlots[0].acFlow), "%s",
                 stSrv.acDefaultFlow);
  stSrv.astSlots[0].pstCtx = pstCtx;
  stSrv.uSlotLen = 1u;
  stSrv.pstActor = &stNorm;
  stSrv.bAllTools = bAllTools;
  uMaxLine = dao__resolve_max_line();
  dao_sb_init(&stLine);
  while (0 != (iRead = dao__read_bounded_line(&stLine, uMaxLine)))
  {
    if (iRead < 0)
    {
      dao_json_st *pstErrResp = dao__rpc_err(NULL, -32700, "parse error: request line too long");
      DM_LOG_WARN("rejected overlong MCP line (> %llu bytes)", (unsigned long long)uMaxLine);
      dao__emit_json_line(pstErrResp);
      dao_json_free(pstErrResp);
      continue;
    }
    dao__process_line(&stSrv, stLine.pcData);
  }

  dao_sb_free(&stLine);
  {
    size_t uS = 0u;
    for (uS = 0u; uS < stSrv.uSlotLen; uS++)
    {
      dao_ctx_free(stSrv.astSlots[uS].pstCtx);
    }
  }
  dao_actor_free(&stNorm);
  DM_LOG_DEBUG("dao mcp exiting cleanly");
  dm_log_close();
  return 0;
}
