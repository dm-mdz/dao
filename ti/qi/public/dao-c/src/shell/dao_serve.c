/**
 ******************************************************************************
 * @file    dao_serve.c
 * @author  dao
 * @version 0.2.0
 * @brief   dao 本地 HTTP/1.1 服务（仅 127.0.0.1、线程池卸载、离线内嵌静态资源、优雅退出）。
 *
 * 契约：
 * - 100% 走 DM v3.5.3 dm_ext_http（dm_link_listen(DM_LINK_PROTO_HTTP) + dm_queue_work + dm_signal_*）；
 * - 所有 /api/<path> 业务执行均经 dm_queue_work() 卸载至工作线程，防 dm_flock 阻塞事件循环；
 * - 严格防护：仅监听 127.0.0.1、Host 校验防 DNS 重绑定、CORS 白名单、0600 口令鉴权、
 *   禁 _as 伪造、Header <= 16 KiB (431)、Body <= 4 MiB (413) / 上传流式 <= 15 MiB、
 *   重复 Host 与非法 Content-Length (400)；
 * - 收到 SIGINT/SIGTERM 立即 dm_link_fini() 停监听并断开全部活跃 keep-alive 连接，
 *   排空在途任务后 dm_ext_http_reset()、擦零口令、删除 serve-<port>.json 并 0 退出。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm/adapter.h>
#include <dm/fs_util.h>
#include <dm/http.h>
#include <dm/mem.h>

#include <ctype.h>  /* isalnum / isalpha / isspace / tolower */
#include <signal.h> /* SIGINT / SIGTERM */
#include <stdio.h>  /* fprintf / printf / fflush / snprintf */
#include <string.h> /* memcmp / memcpy / memset / strchr / strcmp / strlen / strncmp / strstr */

#define DAO__HTTP_MAX_HDR ((size_t)16384u)
#define DAO__HTTP_MAX_BODY ((size_t)4u * 1024u * 1024u)
#define DAO__HTTP_MAX_UPLOAD_BODY ((size_t)15u * 1024u * 1024u)
#define DAO__HTTP_HEADER_TIMEOUT_MS 10000u
#define DAO__HTTP_READ_CHUNK 8192u
#define DAO__HTTP_MAX_INFLIGHT 64u
#define DAO__HUB_TOKEN_MIN_LEN 24u

typedef struct dao__srv dao__srv_st;

typedef struct dao__http_req
{
  char acMethod[16];
  char acPath[256];
  char acQuery[1024];
  char acHost[160];
  char acOrigin[256];
  char acToken[128];
  char acPostRaw[256];
  char acContentType[128];
  char acCallerRole[64];
  char acCallerNameRaw[256];
  char acCallerPlatform[64];
  char acCallerDeviceRaw[128];
  bool_t bKeepAlive;
  char *pcBody;
  size_t uBodyLen;
} dao__http_req_st;

typedef struct dao__auth_ctx
{
  dao_auth_tier_et eAuthTier;
  dao_role_et eRole;
  char acActorName[256];
  char acActorPlatform[32];
  bool_t bActorVerified;
  char acOriginDevice[40];
} dao__auth_ctx_st;

typedef struct dao__work_job
{
  dm_work_st stWork;
  dao__srv_st *pstSrv;
  dm_conn_id_t u64ConnID;
  dao__http_req_st stReq;
  dao_auth_tier_et eAuthTier;
  dao_role_et eRole;
  char acActorName[256];
  char acActorPlatform[32];
  bool_t bActorVerified;
  char acOriginDevice[40];
  int iStatus;
  char acRespContentType[128];
  dao_sb_st stRespBody;
  bool_t bCloseAfter;
} dao__work_job_st;

typedef struct dao__stream_ctx
{
  dao__srv_st *pstSrv;
  dm_conn_id_t u64ConnID;
  dao__http_req_st stReq;
  dao__auth_ctx_st stAuth;
  dao_sb_st stBody;
  size_t uMaxBody;
  bool_t bIsOptions;
} dao__stream_ctx_st;

struct dao__srv
{
  dm_signal_st stSigInt;
  dm_signal_st stSigTerm;
  dm_pipe_st stStdin;
  const char *pcRoot;
  const char *pcFlow;
  char acBindIp[64];
  bool_t bLanMode;
  dao_host_policy_st stHostPolicy;
  char acHubToken[128];
  char acHubProposeToken[128];
  bool_t bHasHubToken;
  bool_t bHasHubProposeToken;
  uint16 u16Port;
  uint16 u16CodePort;
  uint16 u16VideoPort;
  bool_t bNoAutoSidecar;
  dao_sidecar_mgr_st *pstSidecarMgr;
  dm_mutex_t stHealthLock;
  bool_t bHealthLockInit;
  int64 i64HealthCachedMs;
  dao_sb_st stHealthCache;
  dao_serve_keys_st stKeys;
  dao_sb_st stTokenPath;
  dao_sb_st stPageHtml;
  size_t uInFlightWork;
  bool_t bClosing;
  bool_t bLinkInited;
  bool_t bLinkFiniCalled;
  bool_t bSigIntOpen;
  bool_t bSigTermOpen;
  bool_t bStdinOpen;
};

static void dao__alloc_cb(dm_io dm_handle_st *pstHandle, dm_in size_t uSuggested,
                          dm_out dm_buf_st *pstBuf)
{
  size_t uLen = (uSuggested > DAO__HTTP_READ_CHUNK) ? DAO__HTTP_READ_CHUNK : uSuggested;

  (void)pstHandle;
  if (0u == uLen)
  {
    uLen = DAO__HTTP_READ_CHUNK;
  }
  pstBuf->base = (char *)dao_mem_alloc(uLen, DAO_MEM_TAG_HTTP);
  pstBuf->len = (NULL != pstBuf->base) ? (unsigned int)uLen : 0u;
  return;
}

static const char *dao__err_code_str(dm_in dao_err_code_et eCode)
{
  switch (eCode)
  {
  case DAO_ERR_ARGS:
    return "args";
  case DAO_ERR_NOT_FOUND:
    return "not_found";
  case DAO_ERR_PERMISSION:
    return "permission";
  case DAO_ERR_GATE:
    return "gate";
  case DAO_ERR_CONFLICT:
    return "conflict";
  case DAO_ERR_IO:
    return "io";
  default:
    return "error";
  }
}

static int dao__err_http_status(dm_in dao_err_code_et eCode)
{
  switch (eCode)
  {
  case DAO_ERR_PERMISSION:
    return 403;
  case DAO_ERR_NOT_FOUND:
    return 404;
  case DAO_ERR_ARGS:
  case DAO_ERR_GATE:
  case DAO_ERR_CONFLICT:
    return 400;
  default:
    return 500;
  }
}

static void dao__build_err_json(dm_in const char *pcCode, dm_in const char *pcMsg,
                                dm_in const char *pcHint, dm_out dao_sb_st *pstOut)
{
  dao_json_st *pstRoot = dao_json_new_obj();
  dao_json_st *pstErr = dao_json_new_obj();

  dao_sb_clear(pstOut);
  (void)dao_json_obj_set(pstErr, "code", dao_json_new_str((NULL != pcCode) ? pcCode : "error"));
  (void)dao_json_obj_set(pstErr, "message",
                         dao_json_new_str((NULL != pcMsg) ? pcMsg : "request failed"));
  if ((NULL != pcHint) && ('\0' != pcHint[0]))
  {
    (void)dao_json_obj_set(pstErr, "hint", dao_json_new_str(pcHint));
  }
  (void)dao_json_obj_set(pstRoot, "ok", dao_json_new_bool(DM_FALSE));
  (void)dao_json_obj_set(pstRoot, "error", pstErr);
  (void)dao_json_serialize(pstRoot, DM_FALSE, pstOut);
  dao_json_free(pstRoot);
  return;
}

static void dao__wrap_ok_raw(dm_in const char *pcRawJson, dm_out dao_sb_st *pstOut)
{
  dao_sb_clear(pstOut);
  (void)dao_sb_append(pstOut, "{\"ok\":true,\"result\":");
  (void)dao_sb_append(pstOut, ((NULL != pcRawJson) && ('\0' != pcRawJson[0])) ? pcRawJson : "{}");
  (void)dao_sb_append_ch(pstOut, '}');
  return;
}

static bool_t dao__copy_exact(dm_in const char *pcSrc, dm_in size_t uLen, dm_out char *pcDst,
                              dm_in size_t uDstSz)
{
  if ((0u == uDstSz) || (uLen >= uDstSz))
  {
    return DM_FALSE;
  }
  if (uLen > 0u)
  {
    memcpy(pcDst, pcSrc, uLen);
  }
  pcDst[uLen] = '\0';
  return DM_TRUE;
}

typedef struct dao__reply_opt
{
  int iStatus;
  const char *pcContentType;
  const char *pcOrigin;
  const dao_sb_st *pstBody;
  bool_t bForceClose;
} dao__reply_opt_st;

static void dao__http_reply(dm_in dm_conn_id_t u64ConnID, dm_in const dao__reply_opt_st *pstOpt)
{
  dm_http_hdr_kv_st astHdrs[6];
  uint32 u32HdrCnt = 0u;
  dm_http_resp_st stResp;

  astHdrs[u32HdrCnt].pcName = "Cache-Control";
  astHdrs[u32HdrCnt].pcValue = "no-store";
  u32HdrCnt++;
  astHdrs[u32HdrCnt].pcName = "X-Content-Type-Options";
  astHdrs[u32HdrCnt].pcValue = "nosniff";
  u32HdrCnt++;
  if ((NULL != pstOpt->pcOrigin) && ('\0' != pstOpt->pcOrigin[0]) &&
      (DM_TRUE == dao_serve_allowed_origin(pstOpt->pcOrigin)))
  {
    astHdrs[u32HdrCnt].pcName = "Access-Control-Allow-Origin";
    astHdrs[u32HdrCnt].pcValue = pstOpt->pcOrigin;
    u32HdrCnt++;
    astHdrs[u32HdrCnt].pcName = "Vary";
    astHdrs[u32HdrCnt].pcValue = "Origin";
    u32HdrCnt++;
    astHdrs[u32HdrCnt].pcName = "Access-Control-Allow-Headers";
    astHdrs[u32HdrCnt].pcValue = "Content-Type, X-Dao-Token, X-Dao-Post";
    u32HdrCnt++;
    astHdrs[u32HdrCnt].pcName = "Access-Control-Allow-Methods";
    astHdrs[u32HdrCnt].pcValue = "GET, POST, PATCH, OPTIONS";
    u32HdrCnt++;
  }
  memset(&stResp, 0, sizeof(stResp));
  stResp.iStatus = pstOpt->iStatus;
  stResp.pcContentType = ((NULL != pstOpt->pcContentType) && ('\0' != pstOpt->pcContentType[0]))
                             ? pstOpt->pcContentType
                             : "application/json; charset=utf-8";
  stResp.pastExtraHdrs = astHdrs;
  stResp.u32ExtraHdrCount = u32HdrCnt;
  if ((NULL != pstOpt->pstBody) && (pstOpt->pstBody->uLen > 0u) && (NULL != pstOpt->pstBody->pcData))
  {
    stResp.pvBody = pstOpt->pstBody->pcData;
    stResp.u32BodyLen = (uint32)pstOpt->pstBody->uLen;
  }
  stResp.bForceClose = pstOpt->bForceClose;
  (void)dm_http_reply_ex(u64ConnID, &stResp);
  return;
}

static void dao__http_send_err(dm_in dm_conn_id_t u64ConnID, dm_in int iStatus,
                               dm_in const char *pcCode, dm_in const char *pcMsg,
                               dm_in const char *pcOrigin, dm_in bool_t bForceClose)
{
  dao_sb_st stBody;
  dao__reply_opt_st stOpt;

  dao_sb_init(&stBody);
  dao__build_err_json(pcCode, pcMsg, NULL, &stBody);
  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.iStatus = iStatus;
  stOpt.pcContentType = "application/json; charset=utf-8";
  stOpt.pcOrigin = pcOrigin;
  stOpt.pstBody = &stBody;
  stOpt.bForceClose = bForceClose;
  dao__http_reply(u64ConnID, &stOpt);
  dao_sb_free(&stBody);
  return;
}

static bool_t dao__serve_ct_eq(dm_in const char *pcA, dm_in const char *pcB)
{
  size_t uLa = 0u;
  size_t uLb = 0u;
  size_t uIdx = 0u;
  unsigned char uDiff = 0u;

  if ((NULL == pcA) || (NULL == pcB))
  {
    return DM_FALSE;
  }
  uLa = strlen(pcA);
  uLb = strlen(pcB);
  if (uLa != uLb)
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLa; uIdx++)
  {
    uDiff |= (unsigned char)((unsigned char)pcA[uIdx] ^ (unsigned char)pcB[uIdx]);
  }
  return (0u == uDiff) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__has_ctrl_char(dm_in const char *pcStr, dm_in size_t uLen)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcStr[uIdx];
    if ((uCh < 0x20u) || (0x7Fu == uCh))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__extract_bearer_token(dm_in const char *pcAuth, dm_out char *pcDst,
                                        dm_in size_t uDstSz, dm_out int *piErrStatus)
{
  const char *pcTok = NULL;
  size_t uLen = 0u;
  size_t uIdx = 0u;

  if ((NULL == pcAuth) || ('\0' == pcAuth[0]))
  {
    return DM_TRUE;
  }
  if (0 != dao_strncasecmp(pcAuth, "Bearer ", 7u))
  {
    return DM_TRUE;
  }
  pcTok = pcAuth + 7u;
  uLen = strlen(pcTok);
  if (uLen >= uDstSz)
  {
    *piErrStatus = 431;
    return DM_FALSE;
  }
  if (0u == uLen)
  {
    return DM_TRUE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcTok[uIdx];
    if ((uCh <= 0x20u) || (uCh >= 0x7Fu))
    {
      return DM_TRUE;
    }
  }
  memcpy(pcDst, pcTok, uLen);
  pcDst[uLen] = '\0';
  return DM_TRUE;
}

static bool_t dao__copy_http_req(dm_in const dm_http_req_st *pstIn, dm_out dao__http_req_st *pstOut,
                                 dm_out int *piErrStatus)
{
  const char *pcMethod = (NULL != pstIn->pcMethod) ? pstIn->pcMethod : "";
  const char *pcPath = (NULL != pstIn->pcPath) ? pstIn->pcPath : "";
  const char *pcQuery = (NULL != pstIn->pcQuery) ? pstIn->pcQuery : "";
  const char *pcHost = dm_http_req_header_get(pstIn, "Host");
  const char *pcOrigin = pstIn->pcOrigin;
  const char *pcToken = dm_http_req_header_get(pstIn, "X-Dao-Token");
  const char *pcPost = dm_http_req_header_get(pstIn, "X-Dao-Post");
  const char *pcCt = pstIn->pcContentType;
  const char *pcCallerRole = dm_http_req_header_get(pstIn, "X-Dao-Caller-Role");
  const char *pcCallerName = dm_http_req_header_get(pstIn, "X-Dao-Caller-Name");
  const char *pcCallerPlat = dm_http_req_header_get(pstIn, "X-Dao-Caller-Platform");
  const char *pcCallerDev = dm_http_req_header_get(pstIn, "X-Dao-Caller-Device");

  memset(pstOut, 0, sizeof(*pstOut));
  pstOut->bKeepAlive = pstIn->bKeepAlive;
  if ((DM_FALSE == dao__copy_exact(pcMethod, strlen(pcMethod), pstOut->acMethod,
                                   sizeof(pstOut->acMethod))) ||
      (DM_FALSE == dao__copy_exact(pcPath, strlen(pcPath), pstOut->acPath, sizeof(pstOut->acPath))) ||
      (DM_FALSE ==
       dao__copy_exact(pcQuery, strlen(pcQuery), pstOut->acQuery, sizeof(pstOut->acQuery))))
  {
    *piErrStatus = 400;
    return DM_FALSE;
  }
  /* W3-02: reject oversized Host (>=160) or Origin (>=256) to prevent truncation bypass */
  if ((NULL != pcHost) &&
      (DM_FALSE == dao__copy_exact(pcHost, strlen(pcHost), pstOut->acHost, sizeof(pstOut->acHost))))
  {
    *piErrStatus = 400;
    return DM_FALSE;
  }
  if ((NULL != pcOrigin) &&
      (DM_FALSE ==
       dao__copy_exact(pcOrigin, strlen(pcOrigin), pstOut->acOrigin, sizeof(pstOut->acOrigin))))
  {
    *piErrStatus = 431;
    return DM_FALSE;
  }
  if ((NULL != pcToken) && ('\0' != pcToken[0]))
  {
    if (DM_FALSE ==
        dao__copy_exact(pcToken, strlen(pcToken), pstOut->acToken, sizeof(pstOut->acToken)))
    {
      *piErrStatus = 431;
      return DM_FALSE;
    }
  }
  else if (DM_FALSE == dao__extract_bearer_token(pstIn->pcAuthHeader, pstOut->acToken,
                                                 sizeof(pstOut->acToken), piErrStatus))
  {
    return DM_FALSE;
  }
  if ((NULL != pcPost) &&
      (DM_FALSE ==
       dao__copy_exact(pcPost, strlen(pcPost), pstOut->acPostRaw, sizeof(pstOut->acPostRaw))))
  {
    *piErrStatus = 431;
    return DM_FALSE;
  }
  if ((NULL != pcCt) &&
      (DM_FALSE ==
       dao__copy_exact(pcCt, strlen(pcCt), pstOut->acContentType, sizeof(pstOut->acContentType))))
  {
    *piErrStatus = 431;
    return DM_FALSE;
  }
  if ((NULL != pcCallerRole) &&
      (DM_FALSE == dao__copy_exact(pcCallerRole, strlen(pcCallerRole), pstOut->acCallerRole,
                                   sizeof(pstOut->acCallerRole))))
  {
    *piErrStatus = 431;
    return DM_FALSE;
  }
  if ((NULL != pcCallerName) &&
      (DM_FALSE == dao__copy_exact(pcCallerName, strlen(pcCallerName), pstOut->acCallerNameRaw,
                                   sizeof(pstOut->acCallerNameRaw))))
  {
    *piErrStatus = 431;
    return DM_FALSE;
  }
  if ((NULL != pcCallerPlat) &&
      (DM_FALSE == dao__copy_exact(pcCallerPlat, strlen(pcCallerPlat), pstOut->acCallerPlatform,
                                   sizeof(pstOut->acCallerPlatform))))
  {
    *piErrStatus = 431;
    return DM_FALSE;
  }
  if ((NULL != pcCallerDev) &&
      (DM_FALSE == dao__copy_exact(pcCallerDev, strlen(pcCallerDev), pstOut->acCallerDeviceRaw,
                                   sizeof(pstOut->acCallerDeviceRaw))))
  {
    *piErrStatus = 431;
    return DM_FALSE;
  }
  return DM_TRUE;
}

static bool_t dao__hub_tool_allowed(dm_in dao_auth_tier_et eTier, dm_in const char *pcTool)
{
  static const char *const s_apcFullTools[] = {
      "dao_report_gap",    "dao_queue",    "dao_resolve_gap", "dao_lock_status",
      "dao_cards",         "dao_status",   "dao_trace",       "dao_drafts",
      "dao_problems",      "dao_judgments","dao_settled_query","dao_search",
      "dao_view",          "dao_compare",  "dao_preview",
  };
  size_t uIdx = 0u;

  if (NULL == pcTool)
  {
    return DM_FALSE;
  }
  if (DAO_AUTH_HUB_PROPOSE == eTier)
  {
    return ((0 == strcmp(pcTool, "dao_report_gap")) || (0 == strcmp(pcTool, "dao_lock_status")))
               ? DM_TRUE
               : DM_FALSE;
  }
  if (DAO_AUTH_HUB_FULL == eTier)
  {
    for (uIdx = 0u; uIdx < sizeof(s_apcFullTools) / sizeof(s_apcFullTools[0]); uIdx++)
    {
      if (0 == strcmp(pcTool, s_apcFullTools[uIdx]))
      {
        return DM_TRUE;
      }
    }
  }
  return DM_FALSE;
}

static bool_t dao__hub_route_allowed(dm_in dao_auth_tier_et eTier, dm_in const char *pcMethod,
                                     dm_in const char *pcPath)
{
  static const char *const s_apcFullGets[] = {
      "/api/whoami",      "/api/tools",        "/api/wall",         "/api/sheet",
      "/api/ti-overview", "/api/lock-status",  "/api/model-stats",  "/api/health-check",
      "/api/queue-all",
  };
  size_t uIdx = 0u;

  if (DAO_AUTH_LOCAL == eTier)
  {
    return DM_TRUE;
  }
  if ((NULL == pcMethod) || (NULL == pcPath))
  {
    return DM_FALSE;
  }
  if (0 == strcmp(pcMethod, "GET"))
  {
    if (DAO_AUTH_HUB_PROPOSE == eTier)
    {
      return ((0 == strcmp(pcPath, "/api/whoami")) || (0 == strcmp(pcPath, "/api/lock-status")))
                 ? DM_TRUE
                 : DM_FALSE;
    }
    if (DAO_AUTH_HUB_FULL == eTier)
    {
      for (uIdx = 0u; uIdx < sizeof(s_apcFullGets) / sizeof(s_apcFullGets[0]); uIdx++)
      {
        if (0 == strcmp(pcPath, s_apcFullGets[uIdx]))
        {
          return DM_TRUE;
        }
      }
    }
    return DM_FALSE;
  }
  if ((0 == strcmp(pcMethod, "POST")) && (0 == strncmp(pcPath, "/api/", 5u)) &&
      ('\0' != pcPath[5]))
  {
    return dao__hub_tool_allowed(eTier, pcPath + 5);
  }
  return DM_FALSE;
}

static bool_t dao__hub_is_browse_tool(dm_in const char *pcTool)
{
  return ((0 == strcmp(pcTool, "dao_search")) || (0 == strcmp(pcTool, "dao_view")) ||
          (0 == strcmp(pcTool, "dao_compare")) || (0 == strcmp(pcTool, "dao_preview")))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__auth_hub_caller(dm_in const dao__http_req_st *pstReq,
                                   dm_in dao_auth_tier_et eTier, dm_out dao__auth_ctx_st *pstAuth,
                                   dm_out int *piErrStatus)
{
  dao_role_et eRole = (DAO_AUTH_HUB_FULL == eTier) ? DAO_ROLE_DIRECTOR : DAO_ROLE_POST;
  dao_sb_st stDec;
  dao_sb_st stDev;
  const char *pcPlat = "hub-client";

  memset(pstAuth, 0, sizeof(*pstAuth));
  pstAuth->eAuthTier = eTier;
  if ('\0' != pstReq->acCallerRole[0])
  {
    if ((DM_TRUE == dao__has_ctrl_char(pstReq->acCallerRole, strlen(pstReq->acCallerRole))) ||
        (DM_FALSE == dao_role_parse(pstReq->acCallerRole, &eRole)))
    {
      *piErrStatus = 400;
      return DM_FALSE;
    }
  }
  pstAuth->eRole = eRole;
  /* DAO_ROLE_USER 经 Hub 转发强制未验身份，继续受 dao_service quote 校验约束 */
  pstAuth->bActorVerified = (DAO_ROLE_USER == eRole) ? DM_FALSE : DM_TRUE;

  dao_sb_init(&stDec);
  if ('\0' != pstReq->acCallerNameRaw[0])
  {
    size_t uBeg = 0u;
    size_t uEnd = 0u;
    dao_serve_percent_decode(pstReq->acCallerNameRaw, &stDec);
    uEnd = stDec.uLen;
    while ((uBeg < uEnd) && (0 != isspace((unsigned char)stDec.pcData[uBeg])))
    {
      uBeg++;
    }
    while ((uEnd > uBeg) && (0 != isspace((unsigned char)stDec.pcData[uEnd - 1u])))
    {
      uEnd--;
    }
    if ((uEnd <= uBeg) || ((uEnd - uBeg) > 128u) ||
        (DM_TRUE == dao__has_ctrl_char(stDec.pcData + uBeg, uEnd - uBeg)))
    {
      dao_sb_free(&stDec);
      *piErrStatus = 400;
      return DM_FALSE;
    }
    memcpy(pstAuth->acActorName, stDec.pcData + uBeg, uEnd - uBeg);
    pstAuth->acActorName[uEnd - uBeg] = '\0';
  }
  else
  {
    (void)snprintf(pstAuth->acActorName, sizeof(pstAuth->acActorName), "%s", dao_role_zh(eRole));
  }
  dao_sb_free(&stDec);

  if (0 == strcmp(pstReq->acCallerPlatform, "cli"))
  {
    pcPlat = "cli";
  }
  else if (0 == strcmp(pstReq->acCallerPlatform, "mcp"))
  {
    pcPlat = "mcp";
  }
  else if (0 == strcmp(pstReq->acCallerPlatform, "web"))
  {
    pcPlat = "web";
  }
  (void)snprintf(pstAuth->acActorPlatform, sizeof(pstAuth->acActorPlatform), "%s", pcPlat);

  if ('\0' != pstReq->acCallerDeviceRaw[0])
  {
    size_t uDevLen = strlen(pstReq->acCallerDeviceRaw);
    if ((uDevLen > 128u) || (DM_TRUE == dao__has_ctrl_char(pstReq->acCallerDeviceRaw, uDevLen)))
    {
      *piErrStatus = 400;
      return DM_FALSE;
    }
    dao_sb_init(&stDev);
    if ((DAO_ERR_OK == dao_records_sanitize_device_name(pstReq->acCallerDeviceRaw, uDevLen, &stDev)) &&
        (stDev.uLen > 0u) && (stDev.uLen < sizeof(pstAuth->acOriginDevice)))
    {
      memcpy(pstAuth->acOriginDevice, stDev.pcData, stDev.uLen);
      pstAuth->acOriginDevice[stDev.uLen] = '\0';
    }
    dao_sb_free(&stDev);
  }
  return DM_TRUE;
}

static bool_t dao__auth_request(dm_in const dao__srv_st *pstSrv,
                                dm_in const dao__http_req_st *pstReq,
                                dm_out dao__auth_ctx_st *pstAuth, dm_out int *piErrStatus)
{
  dao_sb_st stPostDec;
  dao_sb_st stActorName;
  dao_role_et eRole = DAO_ROLE_POST;

  memset(pstAuth, 0, sizeof(*pstAuth));
  *piErrStatus = 401;
  if ('\0' == pstReq->acToken[0])
  {
    return DM_FALSE;
  }
  dao_sb_init(&stPostDec);
  dao_sb_init(&stActorName);
  dao_serve_percent_decode(pstReq->acPostRaw, &stPostDec);
  if (DM_TRUE == dao_serve_keys_auth(&pstSrv->stKeys, pstReq->acToken,
                                     (NULL != stPostDec.pcData) ? stPostDec.pcData : "", &eRole,
                                     &stActorName))
  {
    pstAuth->eAuthTier = DAO_AUTH_LOCAL;
    pstAuth->eRole = eRole;
    (void)snprintf(pstAuth->acActorName, sizeof(pstAuth->acActorName), "%s",
                   (NULL != stActorName.pcData) ? stActorName.pcData : "");
    (void)snprintf(pstAuth->acActorPlatform, sizeof(pstAuth->acActorPlatform), "%s", "web");
    pstAuth->bActorVerified = DM_TRUE;
    dao_sb_free(&stPostDec);
    dao_sb_free(&stActorName);
    return DM_TRUE;
  }
  dao_sb_free(&stPostDec);
  dao_sb_free(&stActorName);

  if ((DM_TRUE == pstSrv->bHasHubToken) &&
      (DM_TRUE == dao__serve_ct_eq(pstReq->acToken, pstSrv->acHubToken)))
  {
    return dao__auth_hub_caller(pstReq, DAO_AUTH_HUB_FULL, pstAuth, piErrStatus);
  }
  if ((DM_TRUE == pstSrv->bHasHubProposeToken) &&
      (DM_TRUE == dao__serve_ct_eq(pstReq->acToken, pstSrv->acHubProposeToken)))
  {
    return dao__auth_hub_caller(pstReq, DAO_AUTH_HUB_PROPOSE, pstAuth, piErrStatus);
  }
  return DM_FALSE;
}

static void dao__handle_whoami(dm_io dao__work_job_st *pstJob)
{
  dao_actor_st stAct;
  dao_sb_st stLabel;
  dao_json_st *pstRoot = dao_json_new_obj();
  dao_json_st *pstRes = dao_json_new_obj();

  memset(&stAct, 0, sizeof(stAct));
  stAct.eRole = pstJob->eRole;
  stAct.pcName = pstJob->acActorName;
  dao_sb_init(&stLabel);
  (void)dao_actor_label(&stAct, &stLabel);

  (void)dao_json_obj_set(pstRes, "role", dao_json_new_str(dao_role_zh(pstJob->eRole)));
  (void)dao_json_obj_set(pstRes, "name", dao_json_new_str(pstJob->acActorName));
  (void)dao_json_obj_set(pstRes, "label",
                         dao_json_new_str((NULL != stLabel.pcData) ? stLabel.pcData : ""));
  (void)dao_json_obj_set(pstRoot, "ok", dao_json_new_bool(DM_TRUE));
  (void)dao_json_obj_set(pstRoot, "result", pstRes);
  (void)dao_json_serialize(pstRoot, DM_FALSE, &pstJob->stRespBody);
  dao_json_free(pstRoot);
  dao_sb_free(&stLabel);
  pstJob->iStatus = 200;
  return;
}

/* GET /api/config：按旧 serve.rs 契约返回 ti/config.toml（或遗留根 config.toml）原文 */
static void dao__handle_config_text(dm_io dao__work_job_st *pstJob)
{
  static const char *const s_apcPaths[] = {"ti/config.toml", "config.toml",
                                           "ti/qi/public/config.toml"};
  dao_sb_st stPath;
  char *pcRaw = NULL;
  size_t uLen = 0u;
  int iRc = DM_NOT_FOUND;
  size_t uIdx = 0u;

  dao_sb_init(&stPath);
  for (uIdx = 0u; (DM_OK != iRc) && (uIdx < sizeof(s_apcPaths) / sizeof(s_apcPaths[0])); uIdx++)
  {
    (void)dao_plat_path_join(&stPath, pstJob->pstSrv->pcRoot, s_apcPaths[uIdx]);
    if (DM_TRUE == dao_plat_path_is_file(stPath.pcData))
    {
      iRc = dm_fs_read_file(stPath.pcData, (size_t)2u * 1024u * 1024u, &pcRaw, &uLen);
    }
  }
  dao_sb_free(&stPath);

  (void)snprintf(pstJob->acRespContentType, sizeof(pstJob->acRespContentType),
                 "text/plain; charset=utf-8");
  pstJob->iStatus = 200;
  if ((DM_OK == iRc) && (NULL != pcRaw))
  {
    (void)dao_sb_append_n(&pstJob->stRespBody, pcRaw, uLen);
    dm_free(pcRaw);
    return;
  }
  (void)dao_sb_append(&pstJob->stRespBody, "");
  return;
}

static void dao__fill_serve_opt(dm_in const dao__srv_st *pstSrv, dm_out dao_serve_opt_st *pstOpt)
{
  memset(pstOpt, 0, sizeof(*pstOpt));
  pstOpt->pcRoot = pstSrv->pcRoot;
  pstOpt->pcFlow = pstSrv->pcFlow;
  pstOpt->u16Port = pstSrv->u16Port;
  pstOpt->u16CodePort = pstSrv->u16CodePort;
  pstOpt->u16VideoPort = pstSrv->u16VideoPort;
  pstOpt->bNoAutoSidecar = pstSrv->bNoAutoSidecar;
  pstOpt->pstSidecarMgr = pstSrv->pstSidecarMgr;
  return;
}

static void dao__handle_flow_panels(dm_io dao__work_job_st *pstJob)
{
  dao_serve_opt_st stOpt;

  dao__fill_serve_opt(pstJob->pstSrv, &stOpt);
  dao_serve_build_flow_panels(&stOpt, &pstJob->stRespBody);
  pstJob->iStatus = 200;
  return;
}

static void dao__handle_ext_proxy(dm_io dao__work_job_st *pstJob)
{
  dao_serve_opt_st stOpt;
  dao_proxy_req_st stReq;
  dao_proxy_resp_st stResp;

  dao__fill_serve_opt(pstJob->pstSrv, &stOpt);
  memset(&stReq, 0, sizeof(stReq));
  stReq.pcMethod = pstJob->stReq.acMethod;
  stReq.pcPath = pstJob->stReq.acPath;
  stReq.pcQuery = pstJob->stReq.acQuery;
  stReq.pcContentType = pstJob->stReq.acContentType;
  stReq.eRole = pstJob->eRole;
  stReq.pcActor = pstJob->acActorName;
  stReq.pcBody = pstJob->stReq.pcBody;
  stReq.uBodyLen = pstJob->stReq.uBodyLen;

  memset(&stResp, 0, sizeof(stResp));
  dao_sb_init(&stResp.stBody);
  dao_serve_proxy_forward(&stOpt, &stReq, &stResp);
  pstJob->iStatus = stResp.iStatus;
  if ('\0' != stResp.acContentType[0])
  {
    (void)snprintf(pstJob->acRespContentType, sizeof(pstJob->acRespContentType), "%s",
                   stResp.acContentType);
  }
  if (stResp.stBody.uLen > 0u)
  {
    (void)dao_sb_append_n(&pstJob->stRespBody, stResp.stBody.pcData, stResp.stBody.uLen);
  }
  dao_sb_free(&stResp.stBody);
  return;
}

static void dao__trim_ws(dm_in const char *pcSrc, dm_in size_t uLen, dm_out const char **ppcBeg,
                         dm_out size_t *puOutLen)
{
  size_t uBeg = 0u;
  size_t uEnd = uLen;

  while ((uBeg < uEnd) && (0 != isspace((unsigned char)pcSrc[uBeg])))
  {
    uBeg++;
  }
  while ((uEnd > uBeg) && (0 != isspace((unsigned char)pcSrc[uEnd - 1u])))
  {
    uEnd--;
  }
  *ppcBeg = pcSrc + uBeg;
  *puOutLen = uEnd - uBeg;
  return;
}

static dao_err_code_et dao__serialize_without_key(dm_in const dao_json_st *pstObj,
                                                  dm_in const char *pcSkip,
                                                  dm_out dao_sb_st *pstOut)
{
  dao_sb_st stVal;
  size_t uIdx = 0u;
  bool_t bFirst = DM_TRUE;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_clear(pstOut);
  dao_sb_init(&stVal);
  eRc = dao_sb_append_ch(pstOut, '{');
  for (uIdx = 0u; (DAO_ERR_OK == eRc) && (uIdx < pstObj->u.stObj.uLen); uIdx++)
  {
    const char *pcK = pstObj->u.stObj.pstItems[uIdx].pcKey;
    if ((NULL != pcSkip) && (0 == strcmp(pcK, pcSkip)))
    {
      continue;
    }
    if (DM_FALSE == bFirst)
    {
      eRc = dao_sb_append_ch(pstOut, ',');
    }
    bFirst = DM_FALSE;
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_json_append_str(pstOut, pcK);
    }
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_sb_append_ch(pstOut, ':');
    }
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_json_serialize(pstObj->u.stObj.pstItems[uIdx].pstVal, DM_FALSE, &stVal);
    }
    if (DAO_ERR_OK == eRc)
    {
      eRc = dao_sb_append_n(pstOut, (NULL != stVal.pcData) ? stVal.pcData : "null",
                            (NULL != stVal.pcData) ? stVal.uLen : 4u);
    }
  }
  dao_sb_free(&stVal);
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_sb_append_ch(pstOut, '}');
  }
  return eRc;
}

static bool_t dao__validate_as_obj(dm_in const dao__work_job_st *pstJob,
                                   dm_in const dao_json_st *pstAs, dm_out dao_sb_st *pstErrBody)
{
  const dao_json_st *pstRole = NULL;
  const dao_json_st *pstName = NULL;

  if (DAO_JSON_OBJ != pstAs->eType)
  {
    dao__build_err_json("forbidden", "_as must be a JSON object", NULL, pstErrBody);
    return DM_FALSE;
  }
  pstRole = dao_json_obj_get(pstAs, "role");
  if ((NULL != pstRole) && (DAO_JSON_NULL != pstRole->eType))
  {
    const char *pcBeg = NULL;
    size_t uTrimLen = 0u;
    dao_role_et eAsRole = pstJob->eRole;
    if (DAO_JSON_STR != pstRole->eType)
    {
      dao__build_err_json("forbidden", "_as.role must be a string", NULL, pstErrBody);
      return DM_FALSE;
    }
    dao__trim_ws(pstRole->u.pcStr, pstRole->uStrLen, &pcBeg, &uTrimLen);
    if (uTrimLen > 0u)
    {
      char acRole[64];
      if ((DM_FALSE == dao__copy_exact(pcBeg, uTrimLen, acRole, sizeof(acRole))) ||
          (DM_FALSE == dao_role_parse(acRole, &eAsRole)) || (eAsRole != pstJob->eRole))
      {
        dao__build_err_json("forbidden", "_as.role conflicts with token identity", NULL,
                            pstErrBody);
        return DM_FALSE;
      }
    }
  }
  pstName = dao_json_obj_get(pstAs, "name");
  if ((NULL != pstName) && (DAO_JSON_NULL != pstName->eType))
  {
    const char *pcBeg = NULL;
    size_t uTrimLen = 0u;
    if (DAO_JSON_STR != pstName->eType)
    {
      dao__build_err_json("forbidden", "_as.name must be a string", NULL, pstErrBody);
      return DM_FALSE;
    }
    dao__trim_ws(pstName->u.pcStr, pstName->uStrLen, &pcBeg, &uTrimLen);
    if ((uTrimLen > 0u) && ((uTrimLen != strlen(pstJob->acActorName)) ||
                            (0 != memcmp(pcBeg, pstJob->acActorName, uTrimLen))))
    {
      dao__build_err_json("forbidden", "_as.name conflicts with token identity", NULL, pstErrBody);
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dao__check_and_strip_as(dm_in const dao__work_job_st *pstJob,
                                      dm_in const char *pcRawBody, dm_out dao_sb_st *pstCleanJson,
                                      dm_out int *piErrStatus, dm_out dao_sb_st *pstErrBody)
{
  dao_json_st *pstObj = NULL;
  const dao_json_st *pstAs = NULL;
  dao_error_st stErr;
  const char *pcSrc = ((NULL != pcRawBody) && ('\0' != pcRawBody[0])) ? pcRawBody : "{}";

  dao_sb_clear(pstCleanJson);
  dao_err_clear(&stErr);
  if (DAO_ERR_OK != dao_json_parse(pcSrc, &pstObj, &stErr))
  {
    *piErrStatus = 400;
    dao__build_err_json("args", "request body must be valid JSON", NULL, pstErrBody);
    return DM_FALSE;
  }
  if (DAO_JSON_OBJ != pstObj->eType)
  {
    dao_json_free(pstObj);
    *piErrStatus = 400;
    dao__build_err_json("args", "request body must be a JSON object", NULL, pstErrBody);
    return DM_FALSE;
  }
  pstAs = dao_json_obj_get(pstObj, "_as");
  if (NULL != pstAs)
  {
    if ((DAO_JSON_NULL != pstAs->eType) &&
        (DM_FALSE == dao__validate_as_obj(pstJob, pstAs, pstErrBody)))
    {
      dao_json_free(pstObj);
      *piErrStatus = 403;
      return DM_FALSE;
    }
    if (DAO_ERR_OK != dao__serialize_without_key(pstObj, "_as", pstCleanJson))
    {
      dao_json_free(pstObj);
      *piErrStatus = 500;
      dao__build_err_json("nomem", "out of memory", NULL, pstErrBody);
      return DM_FALSE;
    }
    dao_json_free(pstObj);
    return DM_TRUE;
  }
  (void)dao_json_serialize(pstObj, DM_FALSE, pstCleanJson);
  dao_json_free(pstObj);
  return DM_TRUE;
}

static bool_t dao__flow_name_safe(dm_in const char *pcFlow);

static bool_t dao__flow_exists_on_disk(dm_in const char *pcRoot, dm_in const char *pcFlow)
{
  dao_sb_st stRel;
  dao_sb_st stPath;
  bool_t bOk = DM_FALSE;

  if ((NULL == pcRoot) || (NULL == pcFlow) || (DM_FALSE == dao__flow_name_safe(pcFlow)))
  {
    return DM_FALSE;
  }
  if (0 == strcmp(pcFlow, "ti"))
  {
    return DM_TRUE;
  }
  dao_sb_init(&stRel);
  dao_sb_init(&stPath);
  (void)dao_sb_append(&stRel, "yong/");
  (void)dao_sb_append(&stRel, pcFlow);
  (void)dao_sb_append(&stRel, "/config.toml");
  (void)dao_plat_path_join(&stPath, pcRoot, stRel.pcData);
  bOk = dao_plat_path_is_file(stPath.pcData);
  dao_sb_free(&stPath);
  dao_sb_free(&stRel);
  return bOk;
}

static void dao__handle_post_tool(dm_io dao__work_job_st *pstJob, dm_in const dao_actor_st *pstAct)
{
  const char *pcTool = pstJob->stReq.acPath + 5;
  dao_sb_st stArgs;
  dao_sb_st stCleanArgs;
  dao_sb_st stTargetFlow;
  dao_sb_st stOut;
  dao_json_st *pstArgsObj = NULL;
  dao_ctx_st *pstCtx = NULL;
  dao_call_req_st stCall;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  int iErrStatus = 400;
  const char *pcEffFlow = pstJob->pstSrv->pcFlow;
  bool_t bCrossFlow = DM_FALSE;
  bool_t bGovMode = DM_FALSE;

  if (NULL == dao_tools_find(pcTool))
  {
    pstJob->iStatus = 404;
    dao__build_err_json("not_found", "unknown dao tool", NULL, &pstJob->stRespBody);
    return;
  }
  dao_sb_init(&stArgs);
  dao_sb_init(&stCleanArgs);
  dao_sb_init(&stTargetFlow);
  if (DM_FALSE == dao__check_and_strip_as(pstJob, pstJob->stReq.pcBody, &stArgs, &iErrStatus,
                                          &pstJob->stRespBody))
  {
    pstJob->iStatus = iErrStatus;
    dao_sb_free(&stTargetFlow);
    dao_sb_free(&stCleanArgs);
    dao_sb_free(&stArgs);
    return;
  }

  /* 对齐 dao_mcp.c:464-469：解析 target_flow（非 dao_start_task 时兼容 ?flow=），校验流存在性 */
  dao_err_clear(&stErr);
  if ((NULL != stArgs.pcData) && (DAO_ERR_OK == dao_json_parse(stArgs.pcData, &pstArgsObj, &stErr)) &&
      (NULL != pstArgsObj) && (DAO_JSON_OBJ == pstArgsObj->eType))
  {
    const dao_json_st *pstTf = dao_json_obj_get(pstArgsObj, "target_flow");
    bool_t bStripTask = ((DAO_AUTH_LOCAL != pstJob->eAuthTier) &&
                         (DM_TRUE == dao__hub_is_browse_tool(pcTool)) &&
                         (NULL != dao_json_obj_get(pstArgsObj, "task")))
                            ? DM_TRUE
                            : DM_FALSE;
    if ((NULL != pstTf) && (DAO_JSON_NULL != pstTf->eType))
    {
      if ((DAO_JSON_STR != pstTf->eType) || ('\0' == pstTf->u.pcStr[0]))
      {
        dao_json_free(pstArgsObj);
        pstJob->iStatus = 400;
        dao__build_err_json("args", "target_flow must be a non-empty string", NULL,
                            &pstJob->stRespBody);
        dao_sb_free(&stTargetFlow);
        dao_sb_free(&stCleanArgs);
        dao_sb_free(&stArgs);
        return;
      }
      (void)dao_sb_append(&stTargetFlow, pstTf->u.pcStr);
      (void)dao__serialize_without_key(pstArgsObj, "target_flow", &stCleanArgs);
    }
    dao_json_free(pstArgsObj);
    pstArgsObj = NULL;
    /* Hub 只读看板调用 browse 工具时强制剥离 task 字段，保 0 账本写入 */
    if (DM_TRUE == bStripTask)
    {
      const char *pcBase = (stCleanArgs.uLen > 0u) ? stCleanArgs.pcData : stArgs.pcData;
      dao_json_st *pstTmp = NULL;
      dao_sb_st stNoTask;
      dao_sb_init(&stNoTask);
      if ((NULL != pcBase) && (DAO_ERR_OK == dao_json_parse(pcBase, &pstTmp, &stErr)) &&
          (NULL != pstTmp) && (DAO_JSON_OBJ == pstTmp->eType))
      {
        (void)dao__serialize_without_key(pstTmp, "task", &stNoTask);
        dao_sb_clear(&stCleanArgs);
        (void)dao_sb_append(&stCleanArgs, (NULL != stNoTask.pcData) ? stNoTask.pcData : "{}");
      }
      dao_json_free(pstTmp);
      dao_sb_free(&stNoTask);
    }
  }
  if ((0u == stTargetFlow.uLen) && (0 != strcmp(pcTool, "dao_start_task")))
  {
    (void)dao_serve_query_value(pstJob->stReq.acQuery, "flow", &stTargetFlow);
  }
  if (stTargetFlow.uLen > 0u)
  {
    if (DM_FALSE == dao__flow_exists_on_disk(pstJob->pstSrv->pcRoot, stTargetFlow.pcData))
    {
      pstJob->iStatus = 400;
      dao__build_err_json("args", "unknown or invalid target_flow", NULL, &pstJob->stRespBody);
      dao_sb_free(&stTargetFlow);
      dao_sb_free(&stCleanArgs);
      dao_sb_free(&stArgs);
      return;
    }
    pcEffFlow = stTargetFlow.pcData;
    if ((NULL == pstJob->pstSrv->pcFlow) || (0 != strcmp(pcEffFlow, pstJob->pstSrv->pcFlow)))
    {
      bCrossFlow = DM_TRUE;
    }
  }

  /* D1-R2 服务端纵深防御：跨流或治理态（flow==NULL 或 "ti"）硬拦 dao_write / dao_user_edit */
  bGovMode = ((NULL == pstJob->pstSrv->pcFlow) || ('\0' == pstJob->pstSrv->pcFlow[0]) ||
              (0 == strcmp(pstJob->pstSrv->pcFlow, "ti")))
                 ? DM_TRUE
                 : DM_FALSE;
  if (((DM_TRUE == bCrossFlow) || (DM_TRUE == bGovMode)) &&
      ((0 == strcmp(pcTool, "dao_write")) || (0 == strcmp(pcTool, "dao_user_edit"))))
  {
    pstJob->iStatus = 403;
    dao__build_err_json("forbidden",
                        "dao_write and dao_user_edit are forbidden in governance or cross-flow HTTP mode",
                        NULL, &pstJob->stRespBody);
    dao_sb_free(&stTargetFlow);
    dao_sb_free(&stCleanArgs);
    dao_sb_free(&stArgs);
    return;
  }

  dao_sb_init(&stOut);
  dao_err_clear(&stErr);
  eRc = dao_ctx_open(pstJob->pstSrv->pcRoot, pcEffFlow, &pstCtx, &stErr);
  if (DAO_ERR_OK == eRc)
  {
    const char *pcFinalArgs = (stCleanArgs.uLen > 0u) ? stCleanArgs.pcData : stArgs.pcData;
    memset(&stCall, 0, sizeof(stCall));
    stCall.pstCtx = pstCtx;
    stCall.pstActor = pstAct;
    stCall.pcTool = pcTool;
    stCall.pcArgsJson = (NULL != pcFinalArgs) ? pcFinalArgs : "{}";
    stCall.pcOriginDevice =
        ('\0' != pstJob->acOriginDevice[0]) ? pstJob->acOriginDevice : NULL;
    eRc = dao_call(&stCall, &stOut, &stErr);
    dao_ctx_free(pstCtx);
  }
  if (DAO_ERR_OK == eRc)
  {
    pstJob->iStatus = 200;
    dao__wrap_ok_raw(stOut.pcData, &pstJob->stRespBody);
  }
  else
  {
    pstJob->iStatus = dao__err_http_status(eRc);
    dao__build_err_json(dao__err_code_str(eRc), stErr.acMessage, stErr.acHint, &pstJob->stRespBody);
  }
  dao_sb_free(&stOut);
  dao_sb_free(&stTargetFlow);
  dao_sb_free(&stCleanArgs);
  dao_sb_free(&stArgs);
  return;
}

static bool_t dao__flow_name_safe(dm_in const char *pcFlow)
{
  size_t uIdx = 0u;

  if ((NULL == pcFlow) || ('\0' == pcFlow[0]) || (strlen(pcFlow) > 64u))
  {
    return DM_FALSE;
  }
  if (NULL != strstr(pcFlow, ".."))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; '\0' != pcFlow[uIdx]; uIdx++)
  {
    unsigned char u8C = (unsigned char)pcFlow[uIdx];
    bool_t bOk = ((u8C >= 'a') && (u8C <= 'z')) || ((u8C >= 'A') && (u8C <= 'Z')) ||
                 ((u8C >= '0') && (u8C <= '9')) || ('-' == u8C) || ('_' == u8C) || ('.' == u8C);
    if (DM_FALSE == bOk)
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static void dao__handle_model_stats(dm_io dao__work_job_st *pstJob,
                                    dm_in const dao_actor_st *pstAct)
{
  dao_ctx_st *pstCtx = NULL;
  dao_call_req_st stCall;
  dao_sb_st stFlow;
  dao_sb_st stRole;
  dao_sb_st stModel;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  const char *pcFlow = pstJob->pstSrv->pcFlow;
  bool_t bFirst = DM_TRUE;

  dao_sb_init(&stFlow);
  dao_sb_init(&stRole);
  dao_sb_init(&stModel);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  dao_err_clear(&stErr);

  if ((DM_TRUE == dao_serve_query_value(pstJob->stReq.acQuery, "flow", &stFlow)) &&
      (stFlow.uLen > 0u))
  {
    if (DM_FALSE == dao__flow_name_safe(stFlow.pcData))
    {
      pstJob->iStatus = 400;
      dao__build_err_json("args", "invalid flow query parameter", NULL, &pstJob->stRespBody);
      dao_sb_free(&stFlow);
      dao_sb_free(&stRole);
      dao_sb_free(&stModel);
      dao_sb_free(&stArgs);
      dao_sb_free(&stOut);
      return;
    }
    pcFlow = stFlow.pcData;
  }
  (void)dao_sb_append_ch(&stArgs, '{');
  if ((DM_TRUE == dao_serve_query_value(pstJob->stReq.acQuery, "role", &stRole)) &&
      (stRole.uLen > 0u))
  {
    (void)dao_sb_append(&stArgs, "\"role\":");
    (void)dao_json_append_str(&stArgs, stRole.pcData);
    bFirst = DM_FALSE;
  }
  if ((DM_TRUE == dao_serve_query_value(pstJob->stReq.acQuery, "model", &stModel)) &&
      (stModel.uLen > 0u))
  {
    if (DM_FALSE == bFirst)
    {
      (void)dao_sb_append_ch(&stArgs, ',');
    }
    (void)dao_sb_append(&stArgs, "\"model\":");
    (void)dao_json_append_str(&stArgs, stModel.pcData);
  }
  (void)dao_sb_append_ch(&stArgs, '}');

  eRc = dao_ctx_open(pstJob->pstSrv->pcRoot, pcFlow, &pstCtx, &stErr);
  if (DAO_ERR_OK == eRc)
  {
    memset(&stCall, 0, sizeof(stCall));
    stCall.pstCtx = pstCtx;
    stCall.pstActor = pstAct;
    stCall.pcTool = "dao_model_stats";
    stCall.pcArgsJson = (NULL != stArgs.pcData) ? stArgs.pcData : "{}";
    eRc = dao_call(&stCall, &stOut, &stErr);
    dao_ctx_free(pstCtx);
  }
  if (DAO_ERR_OK == eRc)
  {
    pstJob->iStatus = 200;
    dao__wrap_ok_raw(stOut.pcData, &pstJob->stRespBody);
  }
  else
  {
    pstJob->iStatus = dao__err_http_status(eRc);
    dao__build_err_json(dao__err_code_str(eRc), stErr.acMessage, stErr.acHint, &pstJob->stRespBody);
  }
  dao_sb_free(&stFlow);
  dao_sb_free(&stRole);
  dao_sb_free(&stModel);
  dao_sb_free(&stArgs);
  dao_sb_free(&stOut);
  return;
}

static void dao__handle_lock_status(dm_io dao__work_job_st *pstJob,
                                    dm_in const dao_actor_st *pstAct)
{
  dao_ctx_st *pstCtx = NULL;
  dao_call_req_st stCall;
  dao_sb_st stOut;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_init(&stOut);
  dao_err_clear(&stErr);
  eRc = dao_ctx_open(pstJob->pstSrv->pcRoot, pstJob->pstSrv->pcFlow, &pstCtx, &stErr);
  if (DAO_ERR_OK == eRc)
  {
    memset(&stCall, 0, sizeof(stCall));
    stCall.pstCtx = pstCtx;
    stCall.pstActor = pstAct;
    stCall.pcTool = "dao_lock_status";
    stCall.pcArgsJson = "{}";
    eRc = dao_call(&stCall, &stOut, &stErr);
    dao_ctx_free(pstCtx);
  }
  if (DAO_ERR_OK == eRc)
  {
    pstJob->iStatus = 200;
    dao__wrap_ok_raw(stOut.pcData, &pstJob->stRespBody);
  }
  else
  {
    pstJob->iStatus = dao__err_http_status(eRc);
    dao__build_err_json(dao__err_code_str(eRc), stErr.acMessage, stErr.acHint, &pstJob->stRespBody);
  }
  dao_sb_free(&stOut);
  return;
}

static void dao__enrich_sheet_trace(dm_io dao_ctx_st *pstCtx, dm_in const dao_actor_st *pstAct,
                                    dm_io dao_sb_st *pstSheetOut)
{
  dao_json_st *pstSheetObj = NULL;
  const dao_json_st *pstRows = NULL;
  dao_error_st stIgn;
  dao_sb_st stArgs;
  dao_sb_st stTrOut;
  size_t uIdx = 0u;
  size_t uCap = 0u;

  if ((NULL == pstCtx) || (NULL == pstAct) || (NULL == pstSheetOut) ||
      (NULL == pstSheetOut->pcData) || (0u == pstSheetOut->uLen))
  {
    return;
  }
  dao_err_clear(&stIgn);
  if ((DAO_ERR_OK != dao_json_parse(pstSheetOut->pcData, &pstSheetObj, &stIgn)) ||
      (NULL == pstSheetObj) || (DAO_JSON_OBJ != pstSheetObj->eType))
  {
    dao_json_free(pstSheetObj);
    return;
  }
  pstRows = dao_json_obj_get(pstSheetObj, "rows");
  if ((NULL == pstRows) || (DAO_JSON_ARR != pstRows->eType))
  {
    dao_json_free(pstSheetObj);
    return;
  }
  dao_sb_init(&stArgs);
  dao_sb_init(&stTrOut);
  uCap = (pstRows->u.stArr.uLen > 64u) ? 64u : pstRows->u.stArr.uLen;
  for (uIdx = 0u; uIdx < uCap; uIdx++)
  {
    dao_json_st *pstRow = pstRows->u.stArr.ppstItems[uIdx];
    const dao_json_st *pstTask = NULL;
    const dao_json_st *pstCtxZone = NULL;
    dao_call_req_st stCall;
    dao_json_st *pstTrDoc = NULL;

    if ((NULL == pstRow) || (DAO_JSON_OBJ != pstRow->eType))
    {
      continue;
    }
    pstTask = dao_json_obj_get(pstRow, "task");
    if ((NULL != pstTask) && (DAO_JSON_STR == pstTask->eType) && (pstTask->uStrLen > 0u))
    {
      dao_sb_clear(&stArgs);
      dao_sb_clear(&stTrOut);
      dao_err_clear(&stIgn);
      (void)dao_sb_append(&stArgs, "{\"task\":");
      (void)dao_json_append_str(&stArgs, pstTask->u.pcStr);
      (void)dao_sb_append_ch(&stArgs, '}');
      memset(&stCall, 0, sizeof(stCall));
      stCall.pstCtx = pstCtx;
      stCall.pstActor = pstAct;
      stCall.pcTool = "dao_trace";
      stCall.pcArgsJson = stArgs.pcData;
      if ((DAO_ERR_OK == dao_call(&stCall, &stTrOut, &stIgn)) && (NULL != stTrOut.pcData) &&
          (DAO_ERR_OK == dao_json_parse(stTrOut.pcData, &pstTrDoc, &stIgn)) &&
          (NULL != pstTrDoc) && (DAO_JSON_OBJ == pstTrDoc->eType))
      {
        const dao_json_st *pstSnap = dao_json_obj_get(pstTrDoc, "trace_snapshot");
        if ((NULL != pstSnap) && (DAO_JSON_OBJ == pstSnap->eType))
        {
          const dao_json_st *pstCva = dao_json_obj_get(pstSnap, "claim_vs_actual");
          const dao_json_st *pstZone = dao_json_obj_get(pstSnap, "zone");
          if ((NULL != pstCva) && (DAO_JSON_STR == pstCva->eType))
          {
            (void)dao_json_obj_set(pstRow, "claim_vs_actual", dao_json_new_str(pstCva->u.pcStr));
          }
          if ((NULL != pstZone) && (DAO_JSON_STR == pstZone->eType))
          {
            (void)dao_json_obj_set(pstRow, "zone", dao_json_new_str(pstZone->u.pcStr));
          }
        }
      }
      dao_json_free(pstTrDoc);
      pstTrDoc = NULL;
    }
    if (NULL == dao_json_obj_get(pstRow, "zone"))
    {
      pstCtxZone = dao_json_obj_get(pstRow, "context_zone");
      if ((NULL != pstCtxZone) && (DAO_JSON_STR == pstCtxZone->eType))
      {
        (void)dao_json_obj_set(pstRow, "zone", dao_json_new_str(pstCtxZone->u.pcStr));
      }
    }
  }
  dao_sb_free(&stTrOut);
  dao_sb_free(&stArgs);
  dao_sb_clear(pstSheetOut);
  (void)dao_json_serialize(pstSheetObj, DM_FALSE, pstSheetOut);
  dao_json_free(pstSheetObj);
  return;
}

static void dao__handle_wall_or_sheet(dm_io dao__work_job_st *pstJob,
                                      dm_in const dao_actor_st *pstAct, dm_in bool_t bSheet)
{
  dao_ctx_st *pstCtx = NULL;
  dao_sb_st stOut;
  dao_sb_st stEp;
  dao_sb_st stFlow;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  const char *pcFlow = pstJob->pstSrv->pcFlow;

  dao_sb_init(&stOut);
  dao_sb_init(&stEp);
  dao_sb_init(&stFlow);
  dao_err_clear(&stErr);
  if ((DM_TRUE == dao_serve_query_value(pstJob->stReq.acQuery, "flow", &stFlow)) &&
      (stFlow.uLen > 0u))
  {
    if (DM_FALSE == dao__flow_exists_on_disk(pstJob->pstSrv->pcRoot, stFlow.pcData))
    {
      pstJob->iStatus = 400;
      dao__build_err_json("args", "unknown or invalid flow query parameter", NULL,
                          &pstJob->stRespBody);
      dao_sb_free(&stFlow);
      dao_sb_free(&stEp);
      dao_sb_free(&stOut);
      return;
    }
    pcFlow = stFlow.pcData;
  }
  eRc = dao_ctx_open(pstJob->pstSrv->pcRoot, pcFlow, &pstCtx, &stErr);
  if (DAO_ERR_OK == eRc)
  {
    if (DM_TRUE == bSheet)
    {
      const char *pcEp = NULL;
      if ((DM_TRUE == dao_serve_query_value(pstJob->stReq.acQuery, "episode", &stEp)) &&
          (stEp.uLen > 0u))
      {
        pcEp = stEp.pcData;
      }
      eRc = dao_sheet_read(pstCtx, pstAct, pcEp, &stOut, &stErr);
      if (DAO_ERR_OK == eRc)
      {
        dao__enrich_sheet_trace(pstCtx, pstAct, &stOut);
      }
    }
    else
    {
      eRc = dao_wall_read(pstCtx, pstAct, &stOut, &stErr);
    }
    dao_ctx_free(pstCtx);
  }
  if (DAO_ERR_OK == eRc)
  {
    pstJob->iStatus = 200;
    dao__wrap_ok_raw(stOut.pcData, &pstJob->stRespBody);
  }
  else
  {
    pstJob->iStatus = dao__err_http_status(eRc);
    dao__build_err_json(dao__err_code_str(eRc), stErr.acMessage, stErr.acHint, &pstJob->stRespBody);
  }
  dao_sb_free(&stFlow);
  dao_sb_free(&stEp);
  dao_sb_free(&stOut);
  return;
}

/* ==========================================================================
 * BotFlow 治理主视图只读 API：/api/ti-overview、/api/queue-all、
 * /api/health-check、POST /api/project-audit（模块 1/2/4/5）
 * ========================================================================== */

static void dao__extract_md_h2_section(dm_in const char *pcText, dm_in const char *pcHeading,
                                       dm_out dao_sb_st *pstOut)
{
  dao_sb_st stNeedle;
  const char *pcPos = NULL;
  const char *pcNext = NULL;

  dao_sb_clear(pstOut);
  if ((NULL == pcText) || (NULL == pcHeading))
  {
    return;
  }
  dao_sb_init(&stNeedle);
  (void)dao_sb_append(&stNeedle, "\n## ");
  (void)dao_sb_append(&stNeedle, pcHeading);
  pcPos = strstr(pcText, stNeedle.pcData);
  if (NULL != pcPos)
  {
    pcPos++; /* skip leading '\n' */
    pcNext = strstr(pcPos + 4u, "\n## ");
    if (NULL != pcNext)
    {
      (void)dao_sb_append_n(pstOut, pcPos, (size_t)(pcNext - pcPos));
    }
    else
    {
      (void)dao_sb_append(pstOut, pcPos);
    }
  }
  dao_sb_free(&stNeedle);
  return;
}

static void dao__handle_ti_overview(dm_io dao__work_job_st *pstJob)
{
  const char *pcRoot = pstJob->pstSrv->pcRoot;
  dao_config_st stCfg;
  dao_lib_st stLib;
  dao_error_st stErr;
  dao_json_st *pstRoot = dao_json_new_obj();
  dao_json_st *pstRes = dao_json_new_obj();
  dao_json_st *pstCards = dao_json_new_arr();
  dao_json_st *pstAlwaysOn = dao_json_new_obj();
  dao_json_st *pstSlices = dao_json_new_obj();
  dao_json_st *pstTplObj = dao_json_new_obj();
  dao_sb_st stSkillPath;
  dao_sb_st stTplPath;
  char *pcSkillBuf = NULL;
  size_t uSkillLen = 0u;
  char *pcTplBuf = NULL;
  size_t uTplLen = 0u;
  size_t uLeadBytes = 0u;
  size_t uIdx = 0u;

  memset(&stCfg, 0, sizeof(stCfg));
  memset(&stLib, 0, sizeof(stLib));
  dao_err_clear(&stErr);
  (void)dao_config_load(pcRoot, "ti", &stCfg, &stErr);
  dao_err_clear(&stErr);
  if (DAO_ERR_OK != dao_lib_load(pcRoot, "ti", &stLib, &stErr))
  {
    dao_config_free(&stCfg);
    dao_json_free(pstCards);
    dao_json_free(pstAlwaysOn);
    dao_json_free(pstSlices);
    dao_json_free(pstTplObj);
    dao_json_free(pstRes);
    dao_json_free(pstRoot);
    pstJob->iStatus = dao__err_http_status(DAO_ERR_IO);
    dao__build_err_json("io", stErr.acMessage, stErr.acHint, &pstJob->stRespBody);
    return;
  }

  for (uIdx = 0u; uIdx < stLib.uLen; uIdx++)
  {
    const dao_card_st *pstC = &stLib.pstCards[uIdx];
    dao_card_size_limits_st stLim;
    dao_json_st *pstItem = NULL;
    size_t uWarn = 10240u;
    size_t uCap85 = 8704u;
    size_t uProse = 0u;
    bool_t bOver85 = DM_FALSE;
    double dPct = 0.0;

    if (DAO_DOMAIN_TI != pstC->u8Domain)
    {
      continue;
    }
    if ((NULL != pstC->pcId) && (0 == strcmp(pstC->pcId, "shi-ti-lead")))
    {
      uLeadBytes = pstC->uFileBytes;
    }
    dao_check_card_size_limits(pstC, &stCfg.stCards, &stLim);
    uWarn = (stLim.uWarnBytes > 0u) ? stLim.uWarnBytes : 10240u;
    uCap85 = (uWarn * 85u) / 100u;
    dPct = ((double)pstC->uFileBytes * 100.0) / (double)uWarn;
    bOver85 = (pstC->uFileBytes > uCap85) ? DM_TRUE : DM_FALSE;

    pstItem = dao_json_new_obj();
    (void)dao_json_obj_set(pstItem, "id", dao_json_new_str((NULL != pstC->pcId) ? pstC->pcId : ""));
    (void)dao_json_obj_set(pstItem, "layer", dao_json_new_str(dao_layer_zh(pstC->eLayer)));
    (void)dao_json_obj_set(pstItem, "title",
                           dao_json_new_str((NULL != pstC->pcTitle) ? pstC->pcTitle : ""));
    (void)dao_json_obj_set(pstItem, "version", dao_json_new_int((int64)pstC->u32Version));
    (void)dao_json_obj_set(pstItem, "bytes", dao_json_new_int((int64)pstC->uFileBytes));
    (void)dao_json_obj_set(pstItem, "warn_bytes", dao_json_new_int((int64)uWarn));
    (void)dao_json_obj_set(pstItem, "cap85_bytes", dao_json_new_int((int64)uCap85));
    (void)dao_json_obj_set(pstItem, "pct_85", dao_json_new_num(dPct));
    if (stLim.uProseWarnBytes > 0u)
    {
      size_t uProseCap85 = (stLim.uProseWarnBytes * 85u) / 100u;
      uProse = dao_check_prose_bytes_excl_mermaid(pstC);
      (void)dao_json_obj_set(pstItem, "prose_bytes", dao_json_new_int((int64)uProse));
      (void)dao_json_obj_set(pstItem, "prose_warn_bytes",
                             dao_json_new_int((int64)stLim.uProseWarnBytes));
      if (uProse > uProseCap85)
      {
        bOver85 = DM_TRUE;
      }
    }
    (void)dao_json_obj_set(pstItem, "over_85", dao_json_new_bool(bOver85));
    (void)dao_json_obj_set(pstItem, "size_exempt",
                           (NULL != pstC->pcSizeExempt) ? dao_json_new_str(pstC->pcSizeExempt)
                                                        : dao_json_new_null());
    (void)dao_json_obj_set(pstItem, "path",
                           dao_json_new_str((NULL != pstC->pcRelPath) ? pstC->pcRelPath : ""));
    (void)dao_json_arr_push(pstCards, pstItem);
  }

  dao_sb_init(&stSkillPath);
  dao_sb_init(&stTplPath);
  (void)dao_plat_path_join(&stSkillPath, pcRoot, "ti/skill/dao/SKILL.md");
  (void)dao_plat_path_join(&stTplPath, pcRoot, "ti/skill/dao/agents_inject_template.md");
  (void)dm_fs_read_file(stSkillPath.pcData, (size_t)262144u, &pcSkillBuf, &uSkillLen);
  (void)dm_fs_read_file(stTplPath.pcData, (size_t)65536u, &pcTplBuf, &uTplLen);
  dao_sb_free(&stTplPath);
  dao_sb_free(&stSkillPath);

  {
    size_t uTotal = uSkillLen + uLeadBytes;
    (void)dao_json_obj_set(pstAlwaysOn, "skill_bytes", dao_json_new_int((int64)uSkillLen));
    (void)dao_json_obj_set(pstAlwaysOn, "lead_bytes", dao_json_new_int((int64)uLeadBytes));
    (void)dao_json_obj_set(pstAlwaysOn, "total_bytes", dao_json_new_int((int64)uTotal));
    (void)dao_json_obj_set(pstAlwaysOn, "budget_bytes", dao_json_new_int(32768));
    (void)dao_json_obj_set(pstAlwaysOn, "cap85_bytes", dao_json_new_int(27852));
    (void)dao_json_obj_set(pstAlwaysOn, "over_85",
                           dao_json_new_bool((uTotal > 27852u) ? DM_TRUE : DM_FALSE));
  }

  {
    dao_sb_st stSecAll;
    dao_sb_st stSecPost;
    dao_sb_st stSecQc;
    dao_sb_st stSecFore;
    dao_sb_st stSecDir;
    dao_sb_st stJoin;

    dao_sb_init(&stSecAll);
    dao_sb_init(&stSecPost);
    dao_sb_init(&stSecQc);
    dao_sb_init(&stSecFore);
    dao_sb_init(&stSecDir);
    dao_sb_init(&stJoin);
    if (NULL != pcSkillBuf)
    {
      dao__extract_md_h2_section(pcSkillBuf, "\xe5\x85\xa8\xe5\x91\x98", &stSecAll);
      dao__extract_md_h2_section(pcSkillBuf, "\xe5\xb2\x97\xe4\xbd\x8d", &stSecPost);
      dao__extract_md_h2_section(pcSkillBuf, "\xe8\xb4\xa8\xe6\xa3\x80", &stSecQc);
      dao__extract_md_h2_section(pcSkillBuf, "\xe5\xb7\xa5\xe5\xa4\xb4", &stSecFore);
      dao__extract_md_h2_section(pcSkillBuf, "\xe6\x80\xbb\xe7\x9b\x91", &stSecDir);
    }
    (void)dao_json_obj_set(pstSlices, "all",
                           dao_json_new_str((NULL != stSecAll.pcData) ? stSecAll.pcData : ""));

    dao_sb_clear(&stJoin);
    (void)dao_sb_append(&stJoin, (NULL != stSecAll.pcData) ? stSecAll.pcData : "");
    (void)dao_sb_append(&stJoin, "\n\n");
    (void)dao_sb_append(&stJoin, (NULL != stSecPost.pcData) ? stSecPost.pcData : "");
    (void)dao_json_obj_set(pstSlices, "post",
                           dao_json_new_str((NULL != stJoin.pcData) ? stJoin.pcData : ""));

    dao_sb_clear(&stJoin);
    (void)dao_sb_append(&stJoin, (NULL != stSecAll.pcData) ? stSecAll.pcData : "");
    (void)dao_sb_append(&stJoin, "\n\n");
    (void)dao_sb_append(&stJoin, (NULL != stSecPost.pcData) ? stSecPost.pcData : "");
    (void)dao_sb_append(&stJoin, "\n\n");
    (void)dao_sb_append(&stJoin, (NULL != stSecQc.pcData) ? stSecQc.pcData : "");
    (void)dao_json_obj_set(pstSlices, "qc",
                           dao_json_new_str((NULL != stJoin.pcData) ? stJoin.pcData : ""));

    dao_sb_clear(&stJoin);
    (void)dao_sb_append(&stJoin, (NULL != stSecAll.pcData) ? stSecAll.pcData : "");
    (void)dao_sb_append(&stJoin, "\n\n");
    (void)dao_sb_append(&stJoin, (NULL != stSecPost.pcData) ? stSecPost.pcData : "");
    (void)dao_sb_append(&stJoin, "\n\n");
    (void)dao_sb_append(&stJoin, (NULL != stSecFore.pcData) ? stSecFore.pcData : "");
    (void)dao_json_obj_set(pstSlices, "foreman",
                           dao_json_new_str((NULL != stJoin.pcData) ? stJoin.pcData : ""));

    dao_sb_clear(&stJoin);
    (void)dao_sb_append(&stJoin, (NULL != stSecAll.pcData) ? stSecAll.pcData : "");
    (void)dao_sb_append(&stJoin, "\n\n");
    (void)dao_sb_append(&stJoin, (NULL != stSecDir.pcData) ? stSecDir.pcData : "");
    (void)dao_json_obj_set(pstSlices, "director",
                           dao_json_new_str((NULL != stJoin.pcData) ? stJoin.pcData : ""));

    dao_sb_free(&stJoin);
    dao_sb_free(&stSecDir);
    dao_sb_free(&stSecFore);
    dao_sb_free(&stSecQc);
    dao_sb_free(&stSecPost);
    dao_sb_free(&stSecAll);
  }

  (void)dao_json_obj_set(pstTplObj, "bytes", dao_json_new_int((int64)uTplLen));
  (void)dao_json_obj_set(pstTplObj, "content",
                         dao_json_new_str((NULL != pcTplBuf) ? pcTplBuf : ""));

  if (NULL != pcSkillBuf)
  {
    dm_free(pcSkillBuf);
  }
  if (NULL != pcTplBuf)
  {
    dm_free(pcTplBuf);
  }
  dao_lib_free(&stLib);
  dao_config_free(&stCfg);

  (void)dao_json_obj_set(pstRes, "cards", pstCards);
  (void)dao_json_obj_set(pstRes, "always_on", pstAlwaysOn);
  (void)dao_json_obj_set(pstRes, "slices", pstSlices);
  (void)dao_json_obj_set(pstRes, "agents_template", pstTplObj);
  (void)dao_json_obj_set(pstRoot, "ok", dao_json_new_bool(DM_TRUE));
  (void)dao_json_obj_set(pstRoot, "result", pstRes);
  (void)dao_json_serialize(pstRoot, DM_FALSE, &pstJob->stRespBody);
  dao_json_free(pstRoot);
  pstJob->iStatus = 200;
  return;
}

static void dao__handle_queue_all(dm_io dao__work_job_st *pstJob, dm_in const dao_actor_st *pstAct)
{
  dao_ctx_st *pstCtx = NULL;
  dao_call_req_st stCall;
  dao_sb_st stSection;
  dao_sb_st stQuiet;
  dao_sb_st stArgs;
  dao_sb_st stOut;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;

  /* D1-R2: 严格对齐 dao_service.c:467 dao_queue 权限 R_D | R_U，POST/QC/MEASURE 均返 403 */
  if ((DAO_ROLE_USER != pstJob->eRole) && (DAO_ROLE_DIRECTOR != pstJob->eRole))
  {
    pstJob->iStatus = 403;
    dao__build_err_json("forbidden", "/api/queue-all requires director or user role", NULL,
                        &pstJob->stRespBody);
    return;
  }

  dao_sb_init(&stSection);
  dao_sb_init(&stQuiet);
  dao_sb_init(&stArgs);
  dao_sb_init(&stOut);
  dao_err_clear(&stErr);

  (void)dao_sb_append(&stArgs, "{\"all_flows\":true");
  if ((DM_TRUE == dao_serve_query_value(pstJob->stReq.acQuery, "section", &stSection)) &&
      (stSection.uLen > 0u) && (0 != dao_strcasecmp(stSection.pcData, "all")))
  {
    (void)dao_sb_append(&stArgs, ",\"section\":");
    (void)dao_json_append_str(&stArgs, stSection.pcData);
  }
  if ((DM_TRUE == dao_serve_query_value(pstJob->stReq.acQuery, "include_quiet", &stQuiet)) &&
      ((0 == strcmp(stQuiet.pcData, "1")) || (0 == dao_strcasecmp(stQuiet.pcData, "true"))))
  {
    (void)dao_sb_append(&stArgs, ",\"include_quiet\":true");
  }
  (void)dao_sb_append_ch(&stArgs, '}');

  eRc = dao_ctx_open(pstJob->pstSrv->pcRoot, "ti", &pstCtx, &stErr);
  if (DAO_ERR_OK == eRc)
  {
    memset(&stCall, 0, sizeof(stCall));
    stCall.pstCtx = pstCtx;
    stCall.pstActor = pstAct;
    stCall.pcTool = "dao_queue";
    stCall.pcArgsJson = (NULL != stArgs.pcData) ? stArgs.pcData : "{\"all_flows\":true}";
    eRc = dao_call(&stCall, &stOut, &stErr);
    dao_ctx_free(pstCtx);
  }
  if (DAO_ERR_OK == eRc)
  {
    pstJob->iStatus = 200;
    dao__wrap_ok_raw(stOut.pcData, &pstJob->stRespBody);
  }
  else
  {
    pstJob->iStatus = dao__err_http_status(eRc);
    dao__build_err_json(dao__err_code_str(eRc), stErr.acMessage, stErr.acHint, &pstJob->stRespBody);
  }
  dao_sb_free(&stOut);
  dao_sb_free(&stArgs);
  dao_sb_free(&stQuiet);
  dao_sb_free(&stSection);
  return;
}

typedef struct dao__hc_flow_scan
{
  const char *pcRoot;
  dao_sv_st *pstFlows;
} dao__hc_flow_scan_st;

static int dao__hc_scan_yong_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dao__hc_flow_scan_st *pstCtx = (dao__hc_flow_scan_st *)pvUser;
  dao_sb_st stRel;
  dao_sb_st stCfgPath;

  if ((DAO_DIRENT_DIR != iType) || (NULL == pcName) || ('.' == pcName[0]) ||
      (DM_FALSE == dao__flow_name_safe(pcName)))
  {
    return 0;
  }
  dao_sb_init(&stRel);
  dao_sb_init(&stCfgPath);
  (void)dao_sb_append(&stRel, "yong/");
  (void)dao_sb_append(&stRel, pcName);
  (void)dao_sb_append(&stRel, "/config.toml");
  (void)dao_plat_path_join(&stCfgPath, pstCtx->pcRoot, stRel.pcData);
  if (DM_TRUE == dao_plat_path_is_file(stCfgPath.pcData))
  {
    (void)dao_sv_push(pstCtx->pstFlows, pcName);
  }
  dao_sb_free(&stCfgPath);
  dao_sb_free(&stRel);
  return 0;
}

static void dao__handle_health_check(dm_io dao__work_job_st *pstJob)
{
  dao__srv_st *pstSrv = pstJob->pstSrv;
  const char *pcRoot = pstSrv->pcRoot;
  dao_sb_st stForce;
  bool_t bForce = DM_FALSE;
  int64 i64NowMs = dao_plat_now_ms();
  dao_sv_st stFlows;
  dao_sb_st stYongDir;
  dao__hc_flow_scan_st stScan;
  dao_json_st *pstRoot = NULL;
  dao_json_st *pstRes = NULL;
  dao_json_st *pstFlowsArr = NULL;
  dao_json_st *pstOssObj = NULL;
  dao_json_st *pstDocObj = NULL;
  bool_t bOverallOk = DM_TRUE;
  size_t uIdx = 0u;

  dao_sb_init(&stForce);
  if ((DM_TRUE == dao_serve_query_value(pstJob->stReq.acQuery, "force", &stForce)) &&
      ((0 == strcmp(stForce.pcData, "1")) || (0 == dao_strcasecmp(stForce.pcData, "true"))))
  {
    bForce = DM_TRUE;
  }
  dao_sb_free(&stForce);

  if (DM_TRUE == pstSrv->bHealthLockInit)
  {
    dm_mutex_lock(&pstSrv->stHealthLock);
    if ((DM_FALSE == bForce) && (pstSrv->stHealthCache.uLen > 0u) &&
        ((i64NowMs - pstSrv->i64HealthCachedMs) < 5000))
    {
      (void)dao_sb_append_n(&pstJob->stRespBody, pstSrv->stHealthCache.pcData,
                            pstSrv->stHealthCache.uLen);
      dm_mutex_unlock(&pstSrv->stHealthLock);
      pstJob->iStatus = 200;
      return;
    }
  }

  dao_sv_init(&stFlows);
  (void)dao_sv_push(&stFlows, "ti");
  dao_sb_init(&stYongDir);
  (void)dao_plat_path_join(&stYongDir, pcRoot, "yong");
  if (DM_TRUE == dao_plat_path_is_dir(stYongDir.pcData))
  {
    stScan.pcRoot = pcRoot;
    stScan.pstFlows = &stFlows;
    (void)dao_plat_scandir(stYongDir.pcData, dao__hc_scan_yong_cb, &stScan);
  }
  dao_sb_free(&stYongDir);

  pstRoot = dao_json_new_obj();
  pstRes = dao_json_new_obj();
  pstFlowsArr = dao_json_new_arr();

  for (uIdx = 0u; uIdx < stFlows.uLen; uIdx++)
  {
    const char *pcFl = stFlows.ppcItems[uIdx];
    dao_config_st stCfg;
    dao_lib_st stLib;
    dao_check_report_st stRep;
    dao_error_st stErr;
    dao_json_st *pstFlObj = dao_json_new_obj();
    dao_json_st *pstItems = dao_json_new_arr();
    size_t uJ = 0u;

    memset(&stCfg, 0, sizeof(stCfg));
    memset(&stLib, 0, sizeof(stLib));
    memset(&stRep, 0, sizeof(stRep));
    dao_err_clear(&stErr);
    (void)dao_config_load(pcRoot, pcFl, &stCfg, &stErr);
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_lib_load(pcRoot, pcFl, &stLib, &stErr))
    {
      (void)dao_check_library(&stLib, &stCfg, &stRep);
      if ((stRep.uErrors > 0u) || (stRep.uWarns > 0u))
      {
        bOverallOk = DM_FALSE;
      }
      for (uJ = 0u; (uJ < stRep.uLen) && (uJ < 64u); uJ++)
      {
        const dao_issue_st *pstIss = &stRep.pstItems[uJ];
        dao_json_st *pstI = dao_json_new_obj();
        const char *pcLvl = (DAO_LVL_ERROR == pstIss->eLevel)
                                ? "error"
                                : ((DAO_LVL_WARN == pstIss->eLevel) ? "warn" : "info");
        (void)dao_json_obj_set(pstI, "level", dao_json_new_str(pcLvl));
        (void)dao_json_obj_set(pstI, "card",
                               dao_json_new_str((NULL != pstIss->pcCardId) ? pstIss->pcCardId : ""));
        (void)dao_json_obj_set(pstI, "message",
                               dao_json_new_str((NULL != pstIss->pcMessage) ? pstIss->pcMessage : ""));
        (void)dao_json_arr_push(pstItems, pstI);
      }
      (void)dao_json_obj_set(pstFlObj, "flow", dao_json_new_str(pcFl));
      (void)dao_json_obj_set(pstFlObj, "cards", dao_json_new_int((int64)stRep.uCards));
      (void)dao_json_obj_set(pstFlObj, "errors", dao_json_new_int((int64)stRep.uErrors));
      (void)dao_json_obj_set(pstFlObj, "warnings", dao_json_new_int((int64)stRep.uWarns));
      dao_check_report_free(&stRep);
      dao_lib_free(&stLib);
    }
    else
    {
      bOverallOk = DM_FALSE;
      (void)dao_json_obj_set(pstFlObj, "flow", dao_json_new_str(pcFl));
      (void)dao_json_obj_set(pstFlObj, "cards", dao_json_new_int(0));
      (void)dao_json_obj_set(pstFlObj, "errors", dao_json_new_int(1));
      (void)dao_json_obj_set(pstFlObj, "warnings", dao_json_new_int(0));
    }
    dao_config_free(&stCfg);
    (void)dao_json_obj_set(pstFlObj, "items", pstItems);
    (void)dao_json_arr_push(pstFlowsArr, pstFlObj);
  }
  dao_sv_free(&stFlows);

  /* oss-check */
  pstOssObj = dao_json_new_obj();
  {
    dao_oss_report_st stOss;
    dao_error_st stErr;
    dao_json_st *pstFArr = dao_json_new_arr();

    memset(&stOss, 0, sizeof(stOss));
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_oss_check(pcRoot, DM_TRUE, &stOss, &stErr))
    {
      size_t uF = 0u;
      if (stOss.uFindingsLen > 0u)
      {
        bOverallOk = DM_FALSE;
      }
      for (uF = 0u; (uF < stOss.uFindingsLen) && (uF < 64u); uF++)
      {
        dao_json_st *pstF = dao_json_new_obj();
        (void)dao_json_obj_set(
            pstF, "file",
            dao_json_new_str((NULL != stOss.pstFindings[uF].pcFile) ? stOss.pstFindings[uF].pcFile : ""));
        (void)dao_json_obj_set(pstF, "line", dao_json_new_int((int64)stOss.pstFindings[uF].uLine));
        (void)dao_json_obj_set(
            pstF, "rule",
            dao_json_new_str((NULL != stOss.pstFindings[uF].pcRule) ? stOss.pstFindings[uF].pcRule : ""));
        (void)dao_json_arr_push(pstFArr, pstF);
      }
      (void)dao_json_obj_set(pstOssObj, "whitelisted", dao_json_new_int((int64)stOss.uFilesScanned));
      (void)dao_json_obj_set(pstOssObj, "findings_count",
                             dao_json_new_int((int64)stOss.uFindingsLen));
      dao_oss_report_free(&stOss);
    }
    else
    {
      bOverallOk = DM_FALSE;
      (void)dao_json_obj_set(pstOssObj, "whitelisted", dao_json_new_int(0));
      (void)dao_json_obj_set(pstOssObj, "findings_count", dao_json_new_int(1));
    }
    (void)dao_json_obj_set(pstOssObj, "findings", pstFArr);
  }

  /* doctor（强制 bSkipHubProbe=DM_TRUE 防 Hub 环境自调工作池死锁） */
  {
    dao_sb_st stDocJson;
    dao_error_st stIgn;
    dao_doctor_opt_st stDocOpt;
    bool_t bDocOk = DM_FALSE;

    dao_sb_init(&stDocJson);
    dao_err_clear(&stIgn);
    memset(&stDocOpt, 0, sizeof(stDocOpt));
    stDocOpt.pcRoot = pcRoot;
    stDocOpt.pcFlow = "code-flow";
    stDocOpt.pcBinPath = NULL;
    stDocOpt.bSkipHubProbe = DM_TRUE;
    (void)dao_doctor_run_ex(&stDocOpt, &stDocJson, &bDocOk);
    if (DM_FALSE == bDocOk)
    {
      bOverallOk = DM_FALSE;
    }
    if ((NULL == stDocJson.pcData) ||
        (DAO_ERR_OK != dao_json_parse(stDocJson.pcData, &pstDocObj, &stIgn)) ||
        (NULL == pstDocObj) || (DAO_JSON_OBJ != pstDocObj->eType))
    {
      dao_json_free(pstDocObj);
      pstDocObj = dao_json_new_obj();
      (void)dao_json_obj_set(pstDocObj, "checks", dao_json_new_arr());
    }
    (void)dao_json_obj_set(pstDocObj, "healthy", dao_json_new_bool(bDocOk));
    dao_sb_free(&stDocJson);
  }

  (void)dao_json_obj_set(pstRes, "overall_ok", dao_json_new_bool(bOverallOk));
  (void)dao_json_obj_set(pstRes, "checked_at_ms", dao_json_new_int(dao_plat_now_ms()));
  (void)dao_json_obj_set(pstRes, "flows", pstFlowsArr);
  (void)dao_json_obj_set(pstRes, "oss", pstOssObj);
  (void)dao_json_obj_set(pstRes, "doctor", pstDocObj);
  (void)dao_json_obj_set(pstRoot, "ok", dao_json_new_bool(DM_TRUE));
  (void)dao_json_obj_set(pstRoot, "result", pstRes);
  (void)dao_json_serialize(pstRoot, DM_FALSE, &pstJob->stRespBody);
  dao_json_free(pstRoot);

  if (DM_TRUE == pstSrv->bHealthLockInit)
  {
    dao_sb_clear(&pstSrv->stHealthCache);
    if (pstJob->stRespBody.uLen > 0u)
    {
      (void)dao_sb_append_n(&pstSrv->stHealthCache, pstJob->stRespBody.pcData,
                            pstJob->stRespBody.uLen);
    }
    pstSrv->i64HealthCachedMs = dao_plat_now_ms();
    dm_mutex_unlock(&pstSrv->stHealthLock);
  }
  pstJob->iStatus = 200;
  return;
}

static bool_t dao__project_path_valid(dm_in const char *pcPath, dm_in size_t uLen)
{
  size_t uIdx = 0u;
  bool_t bAbsPosix = DM_FALSE;
  bool_t bAbsWin = DM_FALSE;

  if ((NULL == pcPath) || (0u == uLen) || (uLen > 1024u))
  {
    return DM_FALSE;
  }
  /* 1. 零控制字符（含 \r / \n / NUL） */
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcPath[uIdx];
    if ((uCh <= 0x1Fu) || (0x7Fu == uCh))
    {
      return DM_FALSE;
    }
  }
  /* 2. 强制绝对路径（POSIX '/' 或 Windows <A-Z>:\ 或 <A-Z>:/），拒相对路径与 UNC '\\' */
  if (('\\' == pcPath[0]) && ('\\' == pcPath[1]))
  {
    return DM_FALSE;
  }
  bAbsPosix = ('/' == pcPath[0]) ? DM_TRUE : DM_FALSE;
  bAbsWin = ((uLen >= 3u) && (0 != isalpha((unsigned char)pcPath[0])) && (':' == pcPath[1]) &&
             (('/' == pcPath[2]) || ('\\' == pcPath[2])))
                ? DM_TRUE
                : DM_FALSE;
  if ((DM_FALSE == bAbsPosix) && (DM_FALSE == bAbsWin))
  {
    return DM_FALSE;
  }
  /* 3. 拒绝任何 ".." 路径段 */
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    if (('.' == pcPath[uIdx]) && (uIdx + 1u < uLen) && ('.' == pcPath[uIdx + 1u]))
    {
      bool_t bPrevSep =
          (0u == uIdx) || ('/' == pcPath[uIdx - 1u]) || ('\\' == pcPath[uIdx - 1u]);
      bool_t bNextSep = ((uIdx + 2u) == uLen) || ('/' == pcPath[uIdx + 2u]) ||
                        ('\\' == pcPath[uIdx + 2u]);
      if ((DM_TRUE == bPrevSep) && (DM_TRUE == bNextSep))
      {
        return DM_FALSE;
      }
    }
  }
  return DM_TRUE;
}

static void dao__handle_project_audit(dm_io dao__work_job_st *pstJob)
{
  dao_json_st *pstBody = NULL;
  const dao_json_st *pstPathVal = NULL;
  dao_error_st stErr;
  dao_sb_st stCanon;
  dao_sb_st stAgentsPath;
  dao_sb_st stDotDao;
  dao_json_st *pstRoot = NULL;
  dao_json_st *pstRes = NULL;
  const char *pcSrc = ((NULL != pstJob->stReq.pcBody) && ('\0' != pstJob->stReq.pcBody[0]))
                          ? pstJob->stReq.pcBody
                          : "{}";

  if ((DAO_ROLE_USER != pstJob->eRole) && (DAO_ROLE_DIRECTOR != pstJob->eRole))
  {
    pstJob->iStatus = 403;
    dao__build_err_json("forbidden", "/api/project-audit requires director or user role", NULL,
                        &pstJob->stRespBody);
    return;
  }

  dao_err_clear(&stErr);
  if ((DAO_ERR_OK != dao_json_parse(pcSrc, &pstBody, &stErr)) || (NULL == pstBody) ||
      (DAO_JSON_OBJ != pstBody->eType))
  {
    dao_json_free(pstBody);
    pstJob->iStatus = 400;
    dao__build_err_json("args", "request body must be a valid JSON object", NULL,
                        &pstJob->stRespBody);
    return;
  }
  pstPathVal = dao_json_obj_get(pstBody, "proj_path");
  if ((NULL == pstPathVal) || (DAO_JSON_STR != pstPathVal->eType) ||
      (DM_FALSE == dao__project_path_valid(pstPathVal->u.pcStr, pstPathVal->uStrLen)))
  {
    dao_json_free(pstBody);
    pstJob->iStatus = 400;
    dao__build_err_json("args", "proj_path must be a safe absolute path (<= 1024 B, no .. or ctrl)",
                        NULL, &pstJob->stRespBody);
    return;
  }

  dao_sb_init(&stCanon);
  dao_sb_init(&stAgentsPath);
  dao_sb_init(&stDotDao);

  if ((DAO_ERR_OK != dao_plat_path_realpath(pstPathVal->u.pcStr, &stCanon)) ||
      (0u == stCanon.uLen) || (DM_FALSE == dao_plat_path_is_dir(stCanon.pcData)))
  {
    dao_json_free(pstBody);
    pstRoot = dao_json_new_obj();
    pstRes = dao_json_new_obj();
    (void)dao_json_obj_set(pstRes, "exists", dao_json_new_bool(DM_FALSE));
    (void)dao_json_obj_set(pstRes, "agents_md_status", dao_json_new_str("missing"));
    (void)dao_json_obj_set(pstRes, "has_dao_state", dao_json_new_bool(DM_FALSE));
    (void)dao_json_obj_set(pstRoot, "ok", dao_json_new_bool(DM_TRUE));
    (void)dao_json_obj_set(pstRoot, "result", pstRes);
    (void)dao_json_serialize(pstRoot, DM_FALSE, &pstJob->stRespBody);
    dao_json_free(pstRoot);
    dao_sb_free(&stDotDao);
    dao_sb_free(&stAgentsPath);
    dao_sb_free(&stCanon);
    pstJob->iStatus = 200;
    return;
  }
  dao_json_free(pstBody);

  (void)dao_plat_path_join(&stAgentsPath, stCanon.pcData, "AGENTS.md");
  (void)dao_plat_path_join(&stDotDao, stCanon.pcData, ".dao");

  /* D1-R3 第 4 道安全护栏：显式拒绝 AGENTS.md 或 .dao 符号链接 */
  if ((DM_TRUE == dao_plat_path_is_symlink(stAgentsPath.pcData)) ||
      (DM_TRUE == dao_plat_path_is_symlink(stDotDao.pcData)))
  {
    dao_sb_free(&stDotDao);
    dao_sb_free(&stAgentsPath);
    dao_sb_free(&stCanon);
    pstJob->iStatus = 403;
    dao__build_err_json("forbidden", "symlink AGENTS.md or .dao is not permitted in project-audit",
                        NULL, &pstJob->stRespBody);
    return;
  }

  {
    dao_inject_res_st stInjRes;
    dao_error_st stInjErr;
    dao_err_code_et eInjRc = DAO_ERR_OK;
    const char *pcStatus = "missing";
    bool_t bHasDao = dao_plat_path_is_dir(stDotDao.pcData);

    memset(&stInjRes, 0, sizeof(stInjRes));
    dao_err_clear(&stInjErr);
    eInjRc = dao_inject_agents(stAgentsPath.pcData, DM_TRUE, &stInjRes, &stInjErr);
    if ((DAO_ERR_OK == eInjRc) && (DM_TRUE == stInjRes.bUpToDate))
    {
      pcStatus = "up_to_date";
    }
    else if (DAO_ERR_NOT_FOUND == eInjRc)
    {
      pcStatus = "missing";
    }
    else if (DAO_ERR_ARGS == eInjRc)
    {
      pcStatus = "malformed";
    }
    else
    {
      pcStatus = "outdated";
    }

    pstRoot = dao_json_new_obj();
    pstRes = dao_json_new_obj();
    (void)dao_json_obj_set(pstRes, "exists", dao_json_new_bool(DM_TRUE));
    (void)dao_json_obj_set(pstRes, "proj_path", dao_json_new_str(stCanon.pcData));
    (void)dao_json_obj_set(pstRes, "agents_md_status", dao_json_new_str(pcStatus));
    (void)dao_json_obj_set(pstRes, "has_dao_state", dao_json_new_bool(bHasDao));
    (void)dao_json_obj_set(pstRoot, "ok", dao_json_new_bool(DM_TRUE));
    (void)dao_json_obj_set(pstRoot, "result", pstRes);
    (void)dao_json_serialize(pstRoot, DM_FALSE, &pstJob->stRespBody);
    dao_json_free(pstRoot);
  }

  dao_sb_free(&stDotDao);
  dao_sb_free(&stAgentsPath);
  dao_sb_free(&stCanon);
  pstJob->iStatus = 200;
  return;
}

static void dao__handle_tools_list(dm_io dao__work_job_st *pstJob)
{
  dao_sb_st stAll;
  dao_json_st *pstDoc = NULL;
  const dao_json_st *pstTools = NULL;
  dao_json_st *pstOut = NULL;
  dao_json_st *pstFilt = NULL;
  dao_error_st stIgn;
  size_t uIdx = 0u;

  if (DAO_AUTH_LOCAL == pstJob->eAuthTier)
  {
    (void)dao_tools_list_json(DM_TRUE, pstJob->eRole, &pstJob->stRespBody);
    pstJob->iStatus = 200;
    return;
  }
  dao_sb_init(&stAll);
  dao_err_clear(&stIgn);
  (void)dao_tools_list_json(DM_TRUE, pstJob->eRole, &stAll);
  if ((NULL != stAll.pcData) && (DAO_ERR_OK == dao_json_parse(stAll.pcData, &pstDoc, &stIgn)) &&
      (NULL != pstDoc) && (DAO_JSON_OBJ == pstDoc->eType))
  {
    pstTools = dao_json_obj_get(pstDoc, "tools");
    pstOut = dao_json_new_obj();
    pstFilt = dao_json_new_arr();
    if ((NULL != pstTools) && (DAO_JSON_ARR == pstTools->eType))
    {
      for (uIdx = 0u; uIdx < pstTools->u.stArr.uLen; uIdx++)
      {
        const dao_json_st *pstRow = pstTools->u.stArr.ppstItems[uIdx];
        const dao_json_st *pstName =
            (DAO_JSON_OBJ == pstRow->eType) ? dao_json_obj_get(pstRow, "name") : NULL;
        if ((NULL != pstName) && (DAO_JSON_STR == pstName->eType) &&
            (DM_TRUE == dao__hub_tool_allowed(pstJob->eAuthTier, pstName->u.pcStr)))
        {
          dao_json_st *pstCopy = dao_json_new_obj();
          const dao_json_st *pstSum = dao_json_obj_get(pstRow, "summary");
          const dao_json_st *pstRo = dao_json_obj_get(pstRow, "read_only");
          (void)dao_json_obj_set(pstCopy, "name", dao_json_new_str(pstName->u.pcStr));
          (void)dao_json_obj_set(
              pstCopy, "summary",
              dao_json_new_str(((NULL != pstSum) && (DAO_JSON_STR == pstSum->eType))
                                   ? pstSum->u.pcStr
                                   : ""));
          (void)dao_json_obj_set(
              pstCopy, "read_only",
              dao_json_new_bool(((NULL != pstRo) && (DAO_JSON_BOOL == pstRo->eType))
                                    ? pstRo->u.bVal
                                    : DM_TRUE));
          (void)dao_json_arr_push(pstFilt, pstCopy);
        }
      }
    }
    (void)dao_json_obj_set(pstOut, "count", dao_json_new_int((int64)pstFilt->u.stArr.uLen));
    (void)dao_json_obj_set(pstOut, "tools", pstFilt);
    (void)dao_json_serialize(pstOut, DM_FALSE, &pstJob->stRespBody);
    dao_json_free(pstOut);
    dao_json_free(pstDoc);
  }
  else
  {
    dao_json_free(pstDoc);
    (void)dao_sb_append(&pstJob->stRespBody, "{\"count\":0,\"tools\":[]}");
  }
  dao_sb_free(&stAll);
  pstJob->iStatus = 200;
  return;
}

static void dao__worker_cb(dm_io dm_work_st *pstReq)
{
  dao__work_job_st *pstJob = (dao__work_job_st *)dm_req_get_data((dm_req_st *)pstReq);
  const char *pcPath = pstJob->stReq.acPath;
  const char *pcMeth = pstJob->stReq.acMethod;
  dao_actor_st stAct;

  memset(&stAct, 0, sizeof(stAct));
  stAct.eRole = pstJob->eRole;
  stAct.pcName = pstJob->acActorName;
  if (DAO_AUTH_LOCAL == pstJob->eAuthTier)
  {
    stAct.pcPlatform = "web";
    stAct.bVerified = DM_TRUE;
  }
  else
  {
    stAct.pcPlatform = pstJob->acActorPlatform;
    stAct.bVerified = pstJob->bActorVerified;
  }
  (void)snprintf(pstJob->acRespContentType, sizeof(pstJob->acRespContentType),
                 "application/json; charset=utf-8");

  if ((0 == strncmp(pcPath, "/api/ext/", 9u)) || (0 == strcmp(pcPath, "/api/ext")))
  {
    dao__handle_ext_proxy(pstJob);
  }
  else if ((0 == strcmp(pcMeth, "GET")) && (0 == strcmp(pcPath, "/api/whoami")))
  {
    dao__handle_whoami(pstJob);
  }
  else if ((0 == strcmp(pcMeth, "GET")) && (0 == strcmp(pcPath, "/api/tools")))
  {
    dao__handle_tools_list(pstJob);
  }
  else if ((0 == strcmp(pcMeth, "GET")) && (0 == strcmp(pcPath, "/api/wall")))
  {
    dao__handle_wall_or_sheet(pstJob, &stAct, DM_FALSE);
  }
  else if ((0 == strcmp(pcMeth, "GET")) && (0 == strcmp(pcPath, "/api/sheet")))
  {
    dao__handle_wall_or_sheet(pstJob, &stAct, DM_TRUE);
  }
  else if ((0 == strcmp(pcMeth, "GET")) && (0 == strcmp(pcPath, "/api/config")))
  {
    dao__handle_config_text(pstJob);
  }
  else if ((0 == strcmp(pcMeth, "GET")) && (0 == strcmp(pcPath, "/api/flow-panels")))
  {
    dao__handle_flow_panels(pstJob);
  }
  else if ((0 == strcmp(pcMeth, "GET")) && (0 == strcmp(pcPath, "/api/model-stats")))
  {
    dao__handle_model_stats(pstJob, &stAct);
  }
  else if ((0 == strcmp(pcMeth, "GET")) && (0 == strcmp(pcPath, "/api/lock-status")))
  {
    dao__handle_lock_status(pstJob, &stAct);
  }
  else if ((0 == strcmp(pcMeth, "GET")) && (0 == strcmp(pcPath, "/api/ti-overview")))
  {
    dao__handle_ti_overview(pstJob);
  }
  else if ((0 == strcmp(pcMeth, "GET")) && (0 == strcmp(pcPath, "/api/queue-all")))
  {
    dao__handle_queue_all(pstJob, &stAct);
  }
  else if ((0 == strcmp(pcMeth, "GET")) && (0 == strcmp(pcPath, "/api/health-check")))
  {
    dao__handle_health_check(pstJob);
  }
  else if ((0 == strcmp(pcMeth, "POST")) && (0 == strcmp(pcPath, "/api/project-audit")))
  {
    dao__handle_project_audit(pstJob);
  }
  else if ((0 == strcmp(pcMeth, "POST")) && (0 == strncmp(pcPath, "/api/", 5u)) &&
           ('\0' != pcPath[5]))
  {
    dao__handle_post_tool(pstJob, &stAct);
  }
  else
  {
    pstJob->iStatus = 404;
    dao__build_err_json("not_found", "unknown API endpoint", NULL, &pstJob->stRespBody);
  }
  return;
}

static void dao__after_work_cb(dm_io dm_work_st *pstReq, dm_in int iStatus)
{
  dao__work_job_st *pstJob = (dao__work_job_st *)dm_req_get_data((dm_req_st *)pstReq);
  dao__srv_st *pstSrv = pstJob->pstSrv;

  (void)iStatus;
  if (pstSrv->uInFlightWork > 0u)
  {
    pstSrv->uInFlightWork--;
  }
  if (DM_FALSE == pstSrv->bClosing)
  {
    dao__reply_opt_st stOpt;
    memset(&stOpt, 0, sizeof(stOpt));
    stOpt.iStatus = pstJob->iStatus;
    stOpt.pcContentType = pstJob->acRespContentType;
    stOpt.pcOrigin = pstJob->stReq.acOrigin;
    stOpt.pstBody = &pstJob->stRespBody;
    stOpt.bForceClose = pstJob->bCloseAfter;
    dao__http_reply(pstJob->u64ConnID, &stOpt);
  }
  /* D1-R1: 仅当停服且所有在途工作线程均归零后才关闭侧车托管器的 stAsync */
  if ((DM_TRUE == pstSrv->bClosing) && (0u == pstSrv->uInFlightWork) &&
      (NULL != pstSrv->pstSidecarMgr))
  {
    dao_serve_sidecar_close_async(pstSrv->pstSidecarMgr);
  }
  dm_mem_zeroize(pstJob->stReq.acToken, sizeof(pstJob->stReq.acToken));
  dao_mem_free(pstJob->stReq.pcBody);
  dao_sb_free(&pstJob->stRespBody);
  dao_mem_free(pstJob);
  return;
}

static void dao__reply_options(dm_in dm_conn_id_t u64ConnID, dm_in const char *pcOrigin,
                               dm_in bool_t bForceClose)
{
  if ((NULL != pcOrigin) && ('\0' != pcOrigin[0]) &&
      (DM_FALSE == dao_serve_allowed_origin(pcOrigin)))
  {
    dao__http_send_err(u64ConnID, 403, "forbidden", "origin not allowed", NULL, bForceClose);
  }
  else
  {
    dao__reply_opt_st stOpt;
    memset(&stOpt, 0, sizeof(stOpt));
    stOpt.iStatus = 204;
    stOpt.pcContentType = "text/plain; charset=utf-8";
    stOpt.pcOrigin = pcOrigin;
    stOpt.pstBody = NULL;
    stOpt.bForceClose = bForceClose;
    dao__http_reply(u64ConnID, &stOpt);
  }
  return;
}

/* 接管 pstReq->pcBody（若非 NULL，须为 dao_mem_alloc/dao_sb_st 堆分配指针；失败时内部释放） */
static void dao__submit_work_job(dm_io dao__srv_st *pstSrv, dm_in dm_conn_id_t u64ConnID,
                                 dm_in const dao__http_req_st *pstReq,
                                 dm_in const dao__auth_ctx_st *pstAuth)
{
  dao__work_job_st *pstJob = NULL;

  if (pstSrv->uInFlightWork >= DAO__HTTP_MAX_INFLIGHT)
  {
    dao_mem_free(pstReq->pcBody);
    dao__http_send_err(u64ConnID, 503, "io", "server busy", pstReq->acOrigin, DM_TRUE);
    return;
  }
  pstJob = (dao__work_job_st *)dao_mem_calloc(1u, sizeof(*pstJob), DAO_MEM_TAG_HTTP);
  if (NULL == pstJob)
  {
    dao_mem_free(pstReq->pcBody);
    dao__http_send_err(u64ConnID, 500, "nomem", "out of memory", pstReq->acOrigin, DM_TRUE);
    return;
  }
  pstJob->pstSrv = pstSrv;
  pstJob->u64ConnID = u64ConnID;
  pstJob->stReq = *pstReq;
  pstJob->eAuthTier = pstAuth->eAuthTier;
  pstJob->eRole = pstAuth->eRole;
  (void)snprintf(pstJob->acActorName, sizeof(pstJob->acActorName), "%s", pstAuth->acActorName);
  (void)snprintf(pstJob->acActorPlatform, sizeof(pstJob->acActorPlatform), "%s",
                 pstAuth->acActorPlatform);
  pstJob->bActorVerified = pstAuth->bActorVerified;
  (void)snprintf(pstJob->acOriginDevice, sizeof(pstJob->acOriginDevice), "%s",
                 pstAuth->acOriginDevice);
  pstJob->bCloseAfter = (DM_FALSE == pstReq->bKeepAlive) ? DM_TRUE : DM_FALSE;
  dao_sb_init(&pstJob->stRespBody);

  dm_req_set_data((dm_req_st *)&pstJob->stWork, pstJob);
  pstSrv->uInFlightWork++;
  if (0 != dm_queue_work(dm_default_loop(), &pstJob->stWork, dao__worker_cb, dao__after_work_cb))
  {
    pstSrv->uInFlightWork--;
    dm_mem_zeroize(pstJob->stReq.acToken, sizeof(pstJob->stReq.acToken));
    dao_mem_free(pstJob->stReq.pcBody);
    dao_sb_free(&pstJob->stRespBody);
    dao_mem_free(pstJob);
    dao__http_send_err(u64ConnID, 500, "io", "failed to schedule worker", pstReq->acOrigin,
                       DM_TRUE);
  }
  return;
}

static void dao__on_http_req(dm_in const dm_http_req_st *pstIn, dm_io void *pvUser)
{
  dao__srv_st *pstSrv = (dao__srv_st *)pvUser;
  dao__http_req_st stReq;
  dao__auth_ctx_st stAuth;
  int iErrStatus = 400;
  bool_t bForceClose = DM_FALSE;
  char *pcBodyCopy = NULL;

  if ((NULL == pstSrv) || (DM_TRUE == pstSrv->bClosing))
  {
    return;
  }
  if (DM_FALSE == dao__copy_http_req(pstIn, &stReq, &iErrStatus))
  {
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    dao__http_send_err(pstIn->u64ConnID, iErrStatus, "bad_request",
                       "invalid or oversized request header", NULL, DM_TRUE);
    return;
  }
  bForceClose = (DM_FALSE == stReq.bKeepAlive) ? DM_TRUE : DM_FALSE;

  if (DM_FALSE == dao_serve_host_ok_ex(stReq.acHost, pstSrv->u16Port, &pstSrv->stHostPolicy))
  {
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    dao__http_send_err(pstIn->u64ConnID, 403, "forbidden", "invalid Host header", stReq.acOrigin,
                       DM_TRUE);
    return;
  }
  if (0 == strcmp(stReq.acMethod, "OPTIONS"))
  {
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    dao__reply_options(pstIn->u64ConnID, stReq.acOrigin, bForceClose);
    return;
  }
  if ((0 == strcmp(stReq.acMethod, "GET")) &&
      ((0 == strcmp(stReq.acPath, "/")) || (0 == strcmp(stReq.acPath, "/index.html"))))
  {
    dao__reply_opt_st stOpt;
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    memset(&stOpt, 0, sizeof(stOpt));
    stOpt.iStatus = 200;
    stOpt.pcContentType = "text/html; charset=utf-8";
    stOpt.pcOrigin = stReq.acOrigin;
    stOpt.pstBody = &pstSrv->stPageHtml;
    stOpt.bForceClose = bForceClose;
    dao__http_reply(pstIn->u64ConnID, &stOpt);
    return;
  }
  if (0 != strncmp(stReq.acPath, "/api/", 5u))
  {
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    dao__http_send_err(pstIn->u64ConnID, 404, "not_found", "not found", stReq.acOrigin,
                       bForceClose);
    return;
  }
  if (DM_FALSE == dao__auth_request(pstSrv, &stReq, &stAuth, &iErrStatus))
  {
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    if (400 == iErrStatus)
    {
      dao__http_send_err(pstIn->u64ConnID, 400, "args", "invalid X-Dao-Caller header",
                         stReq.acOrigin, bForceClose);
    }
    else
    {
      dao__http_send_err(pstIn->u64ConnID, 401, "unauthorized",
                         "invalid or missing X-Dao-Token / Authorization", stReq.acOrigin,
                         bForceClose);
    }
    return;
  }
  if ((DAO_AUTH_LOCAL != stAuth.eAuthTier) &&
      (DM_FALSE == dao__hub_route_allowed(stAuth.eAuthTier, stReq.acMethod, stReq.acPath)))
  {
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    dao__http_send_err(pstIn->u64ConnID, 403, "forbidden",
                       "endpoint is not allowed for LAN Hub token tier", stReq.acOrigin,
                       bForceClose);
    return;
  }
  if ((pstIn->u32BodyLen > 0u) && (NULL != pstIn->pu8Body))
  {
    pcBodyCopy =
        dao_strndup_tag((const char *)pstIn->pu8Body, (size_t)pstIn->u32BodyLen, DAO_MEM_TAG_HTTP);
    if (NULL == pcBodyCopy)
    {
      dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
      dao__http_send_err(pstIn->u64ConnID, 500, "nomem", "out of memory", stReq.acOrigin, DM_TRUE);
      return;
    }
  }
  stReq.pcBody = pcBodyCopy;
  stReq.uBodyLen = (size_t)pstIn->u32BodyLen;
  dao__submit_work_job(pstSrv, pstIn->u64ConnID, &stReq, &stAuth);
  dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
  return;
}

static int dao__on_upload_head(dm_in const dm_http_req_st *pstIn, dm_io void *pvUser,
                               dm_out void **ppvStreamCtx)
{
  dao__srv_st *pstSrv = (dao__srv_st *)pvUser;
  dao__http_req_st stReq;
  dao__auth_ctx_st stAuth;
  dao__stream_ctx_st *pstCtx = NULL;
  int iErrStatus = 400;
  size_t uMaxBody = DAO__HTTP_MAX_BODY;

  *ppvStreamCtx = NULL;
  if ((NULL == pstSrv) || (DM_TRUE == pstSrv->bClosing))
  {
    return DM_INVALID;
  }
  if (DM_FALSE == dao__copy_http_req(pstIn, &stReq, &iErrStatus))
  {
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    dao__http_send_err(pstIn->u64ConnID, iErrStatus, "bad_request",
                       "invalid or oversized request header", NULL, DM_TRUE);
    return DM_INVALID;
  }
  if (DM_FALSE == dao_serve_host_ok_ex(stReq.acHost, pstSrv->u16Port, &pstSrv->stHostPolicy))
  {
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    dao__http_send_err(pstIn->u64ConnID, 403, "forbidden", "invalid Host header", stReq.acOrigin,
                       DM_TRUE);
    return DM_PERM;
  }
  if (0 == strcmp(stReq.acMethod, "OPTIONS"))
  {
    pstCtx = (dao__stream_ctx_st *)dao_mem_calloc(1u, sizeof(*pstCtx), DAO_MEM_TAG_HTTP);
    if (NULL == pstCtx)
    {
      dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
      return DM_ALLOC;
    }
    pstCtx->pstSrv = pstSrv;
    pstCtx->u64ConnID = pstIn->u64ConnID;
    pstCtx->stReq = stReq;
    pstCtx->uMaxBody = DAO__HTTP_MAX_BODY;
    pstCtx->bIsOptions = DM_TRUE;
    dao_sb_init(&pstCtx->stBody);
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    *ppvStreamCtx = pstCtx;
    return DM_OK;
  }
  if (0 == strcmp(stReq.acMethod, "POST"))
  {
    uMaxBody = DAO__HTTP_MAX_UPLOAD_BODY;
  }
  if ((DM_TRUE == pstIn->bHasContentLength) && (pstIn->u64ContentLength > (uint64)uMaxBody))
  {
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    dao__http_send_err(pstIn->u64ConnID, 413, "too_large", "request exceeds size limit", NULL,
                       DM_TRUE);
    return DM_OVERFLOW;
  }

  if (DM_FALSE == dao__auth_request(pstSrv, &stReq, &stAuth, &iErrStatus))
  {
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    dao__http_send_err(pstIn->u64ConnID, (400 == iErrStatus) ? 400 : 401,
                       (400 == iErrStatus) ? "args" : "unauthorized",
                       "invalid or missing X-Dao-Token", stReq.acOrigin, DM_TRUE);
    return DM_PERM;
  }
  /* Hub 口令一律硬拦 15 MiB 侧车流式上传 */
  if (DAO_AUTH_LOCAL != stAuth.eAuthTier)
  {
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    dao__http_send_err(pstIn->u64ConnID, 403, "forbidden",
                       "sidecar upload stream is forbidden for LAN Hub tokens", stReq.acOrigin,
                       DM_TRUE);
    return DM_PERM;
  }
  pstCtx = (dao__stream_ctx_st *)dao_mem_calloc(1u, sizeof(*pstCtx), DAO_MEM_TAG_HTTP);
  if (NULL == pstCtx)
  {
    dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
    dao__http_send_err(pstIn->u64ConnID, 500, "nomem", "out of memory", stReq.acOrigin, DM_TRUE);
    return DM_ALLOC;
  }
  pstCtx->pstSrv = pstSrv;
  pstCtx->u64ConnID = pstIn->u64ConnID;
  pstCtx->stReq = stReq;
  pstCtx->stAuth = stAuth;
  pstCtx->uMaxBody = uMaxBody;
  dao_sb_init(&pstCtx->stBody);
  if ((DM_TRUE == pstIn->bHasContentLength) && (pstIn->u64ContentLength > 0u) &&
      (pstIn->u64ContentLength <= (uint64)uMaxBody))
  {
    (void)dao_sb_reserve(&pstCtx->stBody, (size_t)pstIn->u64ContentLength);
  }
  dm_mem_zeroize(stReq.acToken, sizeof(stReq.acToken));
  *ppvStreamCtx = pstCtx;
  return DM_OK;
}

static int dao__on_upload_chunk(dm_io void *pvStreamCtx, dm_in const uint8 *pu8Data,
                                dm_in uint32 u32Len)
{
  dao__stream_ctx_st *pstCtx = (dao__stream_ctx_st *)pvStreamCtx;

  if ((NULL == pstCtx) || (0u == u32Len))
  {
    return DM_OK;
  }
  if (((size_t)u32Len > pstCtx->uMaxBody) ||
      (pstCtx->stBody.uLen > (pstCtx->uMaxBody - (size_t)u32Len)))
  {
    return DM_OVERFLOW;
  }
  if (DAO_ERR_OK != dao_sb_append_n(&pstCtx->stBody, (const char *)pu8Data, (size_t)u32Len))
  {
    return DM_ALLOC;
  }
  return DM_OK;
}

static void dao__on_upload_end(dm_io void *pvStreamCtx, dm_in int iRc)
{
  dao__stream_ctx_st *pstCtx = (dao__stream_ctx_st *)pvStreamCtx;

  if (NULL == pstCtx)
  {
    return;
  }
  if ((DM_OK == iRc) && (DM_FALSE == pstCtx->pstSrv->bClosing))
  {
    if (DM_TRUE == pstCtx->bIsOptions)
    {
      bool_t bForceClose = (DM_FALSE == pstCtx->stReq.bKeepAlive) ? DM_TRUE : DM_FALSE;
      dao__reply_options(pstCtx->u64ConnID, pstCtx->stReq.acOrigin, bForceClose);
    }
    else
    {
      char *pcBody = NULL;
      size_t uBodyLen = pstCtx->stBody.uLen;
      if (uBodyLen > 0u)
      {
        pcBody = pstCtx->stBody.pcData;
        pstCtx->stBody.pcData = NULL;
        pstCtx->stBody.uLen = 0u;
        pstCtx->stBody.uCap = 0u;
      }
      pstCtx->stReq.pcBody = pcBody;
      pstCtx->stReq.uBodyLen = uBodyLen;
      dao__submit_work_job(pstCtx->pstSrv, pstCtx->u64ConnID, &pstCtx->stReq, &pstCtx->stAuth);
    }
  }
  dm_mem_zeroize(pstCtx->stReq.acToken, sizeof(pstCtx->stReq.acToken));
  dao_sb_free(&pstCtx->stBody);
  dao_mem_free(pstCtx);
  return;
}

static void dao__srv_begin_shutdown(dm_io dao__srv_st *pstSrv)
{
  if ((NULL == pstSrv) || (DM_TRUE == pstSrv->bClosing))
  {
    return;
  }
  pstSrv->bClosing = DM_TRUE;
  if (NULL != pstSrv->pstSidecarMgr)
  {
    dao_serve_sidecar_shutdown_begin(pstSrv->pstSidecarMgr);
    if (0u == pstSrv->uInFlightWork)
    {
      dao_serve_sidecar_close_async(pstSrv->pstSidecarMgr);
    }
  }
  if (DM_TRUE == pstSrv->bSigIntOpen)
  {
    pstSrv->bSigIntOpen = DM_FALSE;
    (void)dm_signal_stop(&pstSrv->stSigInt);
    dm_close((dm_handle_st *)&pstSrv->stSigInt, NULL);
  }
  if (DM_TRUE == pstSrv->bSigTermOpen)
  {
    pstSrv->bSigTermOpen = DM_FALSE;
    (void)dm_signal_stop(&pstSrv->stSigTerm);
    dm_close((dm_handle_st *)&pstSrv->stSigTerm, NULL);
  }
  if (DM_TRUE == pstSrv->bStdinOpen)
  {
    pstSrv->bStdinOpen = DM_FALSE;
    (void)dm_read_stop((dm_stream_st *)&pstSrv->stStdin);
    dm_close((dm_handle_st *)&pstSrv->stStdin, NULL);
  }
  if ((DM_TRUE == pstSrv->bLinkInited) && (DM_FALSE == pstSrv->bLinkFiniCalled))
  {
    pstSrv->bLinkFiniCalled = DM_TRUE;
    dm_link_fini();
  }
  return;
}

static void dao__on_signal(dm_io dm_signal_st *pstSig, dm_in int iSignum)
{
  dao__srv_st *pstSrv = (dao__srv_st *)dm_handle_get_data((dm_handle_st *)pstSig);

  (void)iSignum;
  dao__srv_begin_shutdown(pstSrv);
  return;
}

static void dao__on_stdin_read(dm_io dm_stream_st *pstStream, dm_in ssize_t iNread,
                               dm_in const dm_buf_st *pstBuf)
{
  dao__srv_st *pstSrv = (dao__srv_st *)dm_handle_get_data((dm_handle_st *)pstStream);

  if (NULL != pstBuf->base)
  {
    dao_mem_free(pstBuf->base);
  }
  if (iNread < 0)
  {
    dao__srv_begin_shutdown(pstSrv);
  }
  return;
}

static bool_t dao__hub_token_strong(dm_in const char *pcTok)
{
  size_t uLen = 0u;
  size_t uIdx = 0u;
  bool_t bAllSame = DM_TRUE;

  if (NULL == pcTok)
  {
    return DM_FALSE;
  }
  uLen = strlen(pcTok);
  if ((uLen < DAO__HUB_TOKEN_MIN_LEN) || (uLen >= 128u))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcTok[uIdx];
    if ((uCh < 0x21u) || (uCh > 0x7Eu))
    {
      return DM_FALSE;
    }
    if (pcTok[uIdx] != pcTok[0])
    {
      bAllSame = DM_FALSE;
    }
  }
  if (DM_TRUE == bAllSame)
  {
    return DM_FALSE;
  }
  if ((0 == dao_strcasecmp(pcTok, "changeme_changeme_changeme")) ||
      (0 == dao_strcasecmp(pcTok, "password_password_password")) ||
      (0 == dao_strcasecmp(pcTok, "your_hub_token_placeholder")))
  {
    return DM_FALSE;
  }
  return DM_TRUE;
}

static dao_err_code_et dao__load_hub_secret(dm_in const char *pcFile, dm_in const char *pcEnvName,
                                            dm_out char acOut[128], dm_out bool_t *pbLoaded,
                                            dm_out dao_error_st *pstErr)
{
  acOut[0] = '\0';
  *pbLoaded = DM_FALSE;
  if ((NULL != pcFile) && ('\0' != pcFile[0]))
  {
    char *pcRaw = NULL;
    size_t uRawLen = 0u;
    size_t uBeg = 0u;
    size_t uEnd = 0u;
    if (DM_OK != dm_fs_read_file(pcFile, 4096u, &pcRaw, &uRawLen))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS, "failed to read hub token file: %s", pcFile);
    }
    uEnd = uRawLen;
    while ((uBeg < uEnd) && (0 != isspace((unsigned char)pcRaw[uBeg])))
    {
      uBeg++;
    }
    while ((uEnd > uBeg) && (0 != isspace((unsigned char)pcRaw[uEnd - 1u])))
    {
      uEnd--;
    }
    if ((uEnd <= uBeg) || ((uEnd - uBeg) >= 128u))
    {
      dm_mem_zeroize(pcRaw, uRawLen);
      dm_free(pcRaw);
      return dao_err_set(pstErr, DAO_ERR_ARGS, "hub token file is empty or oversized: %s", pcFile);
    }
    memcpy(acOut, pcRaw + uBeg, uEnd - uBeg);
    acOut[uEnd - uBeg] = '\0';
    dm_mem_zeroize(pcRaw, uRawLen);
    dm_free(pcRaw);
    *pbLoaded = DM_TRUE;
    return DAO_ERR_OK;
  }
  if ((NULL != pcEnvName) &&
      (DM_OK == dao_plat_getenv(pcEnvName, acOut, 128u)) && ('\0' != acOut[0]))
  {
    size_t uEnd = strlen(acOut);
    while ((uEnd > 0u) && (0 != isspace((unsigned char)acOut[uEnd - 1u])))
    {
      acOut[--uEnd] = '\0';
    }
    if (uEnd > 0u)
    {
      *pbLoaded = DM_TRUE;
    }
  }
  return DAO_ERR_OK;
}

static bool_t dao__allow_host_valid(dm_in const char *pcItem, dm_in size_t uLen)
{
  size_t uIdx = 0u;

  if ((0u == uLen) || (uLen >= 128u))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcItem[uIdx];
    bool_t bOk = ((0 != isalnum(uCh)) || ('-' == uCh) || ('.' == uCh) || (':' == uCh))
                     ? DM_TRUE
                     : DM_FALSE;
    if (DM_FALSE == bOk)
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static dao_err_code_et dao__srv_init_bind_and_hub(dm_io dao__srv_st *pstSrv,
                                                  dm_in const dao_serve_opt_st *pstOpt,
                                                  dm_out dao_error_st *pstErr)
{
  const char *pcBind = ((NULL != pstOpt->pcBind) && ('\0' != pstOpt->pcBind[0]))
                           ? pstOpt->pcBind
                           : "127.0.0.1";
  struct sockaddr_in stA4;
  struct sockaddr_in6 stA6;
  bool_t bIsLoopback = DM_FALSE;
  dao_err_code_et eRc = DAO_ERR_OK;
  char acEnvHosts[1024];
  const char *pcAllowCsv = pstOpt->pcAllowHosts;

  if (strlen(pcBind) >= sizeof(pstSrv->acBindIp))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS, "invalid --bind IP literal (too long)");
  }
  if (0 == dm_ip4_addr(pcBind, 0, &stA4))
  {
    const uint8 *pu4 = (const uint8 *)&stA4.sin_addr;
    bIsLoopback = (127u == pu4[0]) ? DM_TRUE : DM_FALSE;
  }
  else if (0 == dm_ip6_addr(pcBind, 0, &stA6))
  {
    const uint8 *pu6 = (const uint8 *)&stA6.sin6_addr;
    size_t uI = 0u;
    bIsLoopback = DM_TRUE;
    for (uI = 0u; uI < 15u; uI++)
    {
      if (0u != pu6[uI])
      {
        bIsLoopback = DM_FALSE;
        break;
      }
    }
    if (1u != pu6[15])
    {
      bIsLoopback = DM_FALSE;
    }
  }
  else
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "--bind must be a valid IPv4/IPv6 literal (got '%s')", pcBind);
  }
  (void)snprintf(pstSrv->acBindIp, sizeof(pstSrv->acBindIp), "%s", pcBind);
  pstSrv->bLanMode = (DM_FALSE == bIsLoopback) ? DM_TRUE : DM_FALSE;
  pstSrv->stHostPolicy.bLanMode = pstSrv->bLanMode;
  (void)snprintf(pstSrv->stHostPolicy.acBindIp, sizeof(pstSrv->stHostPolicy.acBindIp), "%s",
                 pstSrv->acBindIp);

  if (((NULL == pcAllowCsv) || ('\0' == pcAllowCsv[0])) &&
      (DM_OK == dao_plat_getenv("DAO_SERVE_ALLOW_HOSTS", acEnvHosts, sizeof(acEnvHosts))) &&
      ('\0' != acEnvHosts[0]))
  {
    pcAllowCsv = acEnvHosts;
  }
  if ((NULL != pcAllowCsv) && ('\0' != pcAllowCsv[0]))
  {
    const char *pcCur = pcAllowCsv;
    while ('\0' != *pcCur)
    {
      const char *pcComma = strchr(pcCur, ',');
      size_t uSegLen = (NULL != pcComma) ? (size_t)(pcComma - pcCur) : strlen(pcCur);
      size_t uBeg = 0u;
      size_t uEnd = uSegLen;
      size_t uTrimLen = 0u;
      size_t uK = 0u;
      while ((uBeg < uEnd) && (0 != isspace((unsigned char)pcCur[uBeg])))
      {
        uBeg++;
      }
      while ((uEnd > uBeg) && (0 != isspace((unsigned char)pcCur[uEnd - 1u])))
      {
        uEnd--;
      }
      uTrimLen = uEnd - uBeg;
      if (uTrimLen > 0u)
      {
        if (DM_FALSE == dao__allow_host_valid(pcCur + uBeg, uTrimLen))
        {
          return dao_err_set(pstErr, DAO_ERR_ARGS,
                             "invalid --allow-host entry (wildcards '*' and non-RFC1123 chars forbidden)");
        }
        if (pstSrv->stHostPolicy.uAllowHostLen >= 16u)
        {
          return dao_err_set(pstErr, DAO_ERR_ARGS, "too many --allow-host entries (max 16)");
        }
        for (uK = 0u; uK < uTrimLen; uK++)
        {
          pstSrv->stHostPolicy.aacAllowHosts[pstSrv->stHostPolicy.uAllowHostLen][uK] =
              (char)tolower((unsigned char)pcCur[uBeg + uK]);
        }
        pstSrv->stHostPolicy.aacAllowHosts[pstSrv->stHostPolicy.uAllowHostLen][uTrimLen] = '\0';
        pstSrv->stHostPolicy.uAllowHostLen++;
      }
      pcCur = (NULL != pcComma) ? (pcComma + 1) : (pcCur + uSegLen);
    }
  }

  eRc = dao__load_hub_secret(pstOpt->pcHubTokenFile, "DAO_HUB_TOKEN", pstSrv->acHubToken,
                             &pstSrv->bHasHubToken, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((DM_TRUE == pstSrv->bHasHubToken) && (DM_FALSE == dao__hub_token_strong(pstSrv->acHubToken)))
  {
    dm_mem_zeroize(pstSrv->acHubToken, sizeof(pstSrv->acHubToken));
    pstSrv->bHasHubToken = DM_FALSE;
    if ((DM_TRUE == pstSrv->bLanMode) ||
        ((NULL != pstOpt->pcHubTokenFile) && ('\0' != pstOpt->pcHubTokenFile[0])))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS,
                         "LAN Hub token must be >= 24 visible non-space ASCII chars");
    }
  }
  if ((DM_TRUE == pstSrv->bLanMode) && (DM_FALSE == pstSrv->bHasHubToken))
  {
    return dao_err_set(pstErr, DAO_ERR_ARGS,
                       "non-loopback --bind requires Hub token (>= 24 chars) via "
                       "--hub-token-file or DAO_HUB_TOKEN");
  }

  eRc = dao__load_hub_secret(pstOpt->pcHubProposeFile, "DAO_HUB_PROPOSE_TOKEN",
                             pstSrv->acHubProposeToken, &pstSrv->bHasHubProposeToken, pstErr);
  if (DAO_ERR_OK != eRc)
  {
    return eRc;
  }
  if ((DM_TRUE == pstSrv->bHasHubProposeToken) &&
      (DM_FALSE == dao__hub_token_strong(pstSrv->acHubProposeToken)))
  {
    dm_mem_zeroize(pstSrv->acHubProposeToken, sizeof(pstSrv->acHubProposeToken));
    pstSrv->bHasHubProposeToken = DM_FALSE;
    if ((NULL != pstOpt->pcHubProposeFile) && ('\0' != pstOpt->pcHubProposeFile[0]))
    {
      return dao_err_set(pstErr, DAO_ERR_ARGS,
                         "Hub propose token must be >= 24 visible non-space ASCII chars");
    }
  }
  return DAO_ERR_OK;
}

static dao_err_code_et dao__srv_listen_http(dm_io dao__srv_st *pstSrv, dm_in uint16 u16Port,
                                            dm_out dao_error_st *pstErr)
{
  dm_http_opt_st stHttpOpt;
  dm_http_stream_opt_st stStreamOpt;
  int iRc = DM_OK;

  if (DM_OK != dm_link_init())
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to initialize DM link subsystem");
  }
  pstSrv->bLinkInited = DM_TRUE;

  memset(&stHttpOpt, 0, sizeof(stHttpOpt));
  stHttpOpt.u32MaxHeaderBytes = (uint32)DAO__HTTP_MAX_HDR;
  stHttpOpt.u32MaxBodyBytes = (uint32)DAO__HTTP_MAX_BODY;
  stHttpOpt.u32HeaderTimeoutMs = DAO__HTTP_HEADER_TIMEOUT_MS;
  stHttpOpt.bLocalhostOnly = DM_FALSE;
  (void)dm_http_config_set(&stHttpOpt);

  iRc = dm_ext_http_register();
  if ((DM_OK != iRc) && (DM_EXISTS != iRc))
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to register DM HTTP extension");
  }
  if (DM_OK != dm_http_route("/", dao__on_http_req, pstSrv))
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to register HTTP catch-all route");
  }
  memset(&stStreamOpt, 0, sizeof(stStreamOpt));
  stStreamOpt.u64MaxBodyBytes = (uint64)DAO__HTTP_MAX_UPLOAD_BODY;
  stStreamOpt.pfOnHead = dao__on_upload_head;
  stStreamOpt.pfOnChunk = dao__on_upload_chunk;
  stStreamOpt.pfOnEnd = dao__on_upload_end;
  stStreamOpt.pvUser = pstSrv;
  if (DM_OK != dm_http_stream_route("/api/ext/code/api/uploads", &stStreamOpt))
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to register HTTP upload stream route");
  }
  if (DM_OK != dm_link_listen(DM_LINK_PROTO_HTTP, pstSrv->acBindIp, u16Port))
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to listen on %s:%u", pstSrv->acBindIp,
                       (unsigned int)u16Port);
  }
  pstSrv->u16Port = (0u != u16Port) ? u16Port : dm_http_last_bound_port();
  if (0u == pstSrv->u16Port)
  {
    return dao_err_set(pstErr, DAO_ERR_IO, "failed to query bound HTTP port");
  }
  return DAO_ERR_OK;
}

static void dao__srv_cleanup(dm_io dao__srv_st *pstSrv)
{
  if ((NULL != pstSrv->stTokenPath.pcData) && ('\0' != pstSrv->stTokenPath.pcData[0]))
  {
    (void)dao_plat_remove_file(pstSrv->stTokenPath.pcData);
  }
  if (DM_TRUE == pstSrv->bSigIntOpen)
  {
    pstSrv->bSigIntOpen = DM_FALSE;
    (void)dm_signal_stop(&pstSrv->stSigInt);
    dm_close((dm_handle_st *)&pstSrv->stSigInt, NULL);
  }
  if (DM_TRUE == pstSrv->bSigTermOpen)
  {
    pstSrv->bSigTermOpen = DM_FALSE;
    (void)dm_signal_stop(&pstSrv->stSigTerm);
    dm_close((dm_handle_st *)&pstSrv->stSigTerm, NULL);
  }
  if (DM_TRUE == pstSrv->bStdinOpen)
  {
    pstSrv->bStdinOpen = DM_FALSE;
    (void)dm_read_stop((dm_stream_st *)&pstSrv->stStdin);
    dm_close((dm_handle_st *)&pstSrv->stStdin, NULL);
  }
  if (NULL != pstSrv->pstSidecarMgr)
  {
    dao_serve_sidecar_shutdown_begin(pstSrv->pstSidecarMgr);
    dao_serve_sidecar_close_async(pstSrv->pstSidecarMgr);
  }
  if ((DM_TRUE == pstSrv->bLinkInited) && (DM_FALSE == pstSrv->bLinkFiniCalled))
  {
    pstSrv->bLinkFiniCalled = DM_TRUE;
    dm_link_fini();
  }
  /* P1-4: 必须按 dm_link_fini() -> dm_run(dm_default_loop()) 排空 -> dm_ext_http_reset() 顺序 */
  (void)dm_run(dm_default_loop(), DM_RUN_DEFAULT);
  if (DM_TRUE == pstSrv->bLinkInited)
  {
    (void)dm_ext_http_reset();
    pstSrv->bLinkInited = DM_FALSE;
  }
  if (NULL != pstSrv->pstSidecarMgr)
  {
    dao_serve_sidecar_mgr_destroy(pstSrv->pstSidecarMgr);
    pstSrv->pstSidecarMgr = NULL;
  }
  if (DM_TRUE == pstSrv->bHealthLockInit)
  {
    dm_mutex_destroy(&pstSrv->stHealthLock);
    pstSrv->bHealthLockInit = DM_FALSE;
  }
  dm_mem_zeroize(&pstSrv->stKeys, sizeof(pstSrv->stKeys));
  dm_mem_zeroize(pstSrv->acHubToken, sizeof(pstSrv->acHubToken));
  dm_mem_zeroize(pstSrv->acHubProposeToken, sizeof(pstSrv->acHubProposeToken));
  dao_sb_free(&pstSrv->stHealthCache);
  dao_sb_free(&pstSrv->stTokenPath);
  dao_sb_free(&pstSrv->stPageHtml);
  return;
}

int dao_serve_run_opt(dm_in const dao_serve_opt_st *pstOpt)
{
  dao__srv_st stSrv;
  dao_error_st stErr;
  dao_err_code_et eRc = DAO_ERR_OK;
  dm_loop_st *pstLoop = dm_default_loop();

  if (NULL == pstOpt)
  {
    return 1;
  }
  memset(&stSrv, 0, sizeof(stSrv));
  stSrv.pcRoot = pstOpt->pcRoot;
  stSrv.pcFlow = pstOpt->pcFlow;
  stSrv.u16CodePort = pstOpt->u16CodePort;
  stSrv.u16VideoPort = pstOpt->u16VideoPort;
  stSrv.bNoAutoSidecar = pstOpt->bNoAutoSidecar;
  dao_sb_init(&stSrv.stTokenPath);
  dao_sb_init(&stSrv.stPageHtml);
  dao_sb_init(&stSrv.stHealthCache);
  dao_err_clear(&stErr);

  if (0 == dm_mutex_init(&stSrv.stHealthLock))
  {
    stSrv.bHealthLockInit = DM_TRUE;
  }
  eRc = dao__srv_init_bind_and_hub(&stSrv, pstOpt, &stErr);
  if (DAO_ERR_OK == eRc)
  {
    stSrv.pstSidecarMgr =
        dao_serve_sidecar_mgr_init(pstLoop, stSrv.pcRoot, stSrv.bNoAutoSidecar);
    eRc = dao_serve_build_page(&stSrv.stPageHtml);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_serve_keys_init(&stSrv.stKeys);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao__srv_listen_http(&stSrv, pstOpt->u16Port, &stErr);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_serve_token_file(stSrv.u16Port, &stSrv.stTokenPath);
  }
  if (DAO_ERR_OK == eRc)
  {
    eRc = dao_serve_keys_write_file(&stSrv.stKeys, stSrv.u16Port, stSrv.stTokenPath.pcData, &stErr);
  }
  if (DAO_ERR_OK != eRc)
  {
    fprintf(stderr, "error: %s\n",
            ('\0' != stErr.acMessage[0]) ? stErr.acMessage : "failed to start dao serve");
    dao__srv_cleanup(&stSrv);
    return dao_err_exit_code(eRc);
  }
  if (0 == dm_signal_init(pstLoop, &stSrv.stSigInt))
  {
    dm_handle_set_data((dm_handle_st *)&stSrv.stSigInt, &stSrv);
    stSrv.bSigIntOpen = DM_TRUE;
    (void)dm_signal_start(&stSrv.stSigInt, dao__on_signal, SIGINT);
  }
  if (0 == dm_signal_init(pstLoop, &stSrv.stSigTerm))
  {
    dm_handle_set_data((dm_handle_st *)&stSrv.stSigTerm, &stSrv);
    stSrv.bSigTermOpen = DM_TRUE;
    (void)dm_signal_start(&stSrv.stSigTerm, dao__on_signal, SIGTERM);
  }
  if ((DM_TRUE == pstOpt->bExitOnStdinEof) && (0 == dm_pipe_init(pstLoop, &stSrv.stStdin, 0)))
  {
    dm_handle_set_data((dm_handle_st *)&stSrv.stStdin, &stSrv);
    if (0 == dm_pipe_open(&stSrv.stStdin, 0))
    {
      stSrv.bStdinOpen = DM_TRUE;
      (void)dm_read_start((dm_stream_st *)&stSrv.stStdin, dao__alloc_cb, dao__on_stdin_read);
    }
    else
    {
      dm_close((dm_handle_st *)&stSrv.stStdin, NULL);
    }
  }
  if (NULL != strchr(stSrv.acBindIp, ':'))
  {
    printf("dao serve: http://[%s]:%u/ (lan_hub=%s)\n", stSrv.acBindIp, (unsigned int)stSrv.u16Port,
           (DM_TRUE == stSrv.bHasHubToken) ? "enabled" : "disabled");
  }
  else
  {
    printf("dao serve: http://%s:%u/ (lan_hub=%s)\n", stSrv.acBindIp, (unsigned int)stSrv.u16Port,
           (DM_TRUE == stSrv.bHasHubToken) ? "enabled" : "disabled");
  }
  printf("token file: %s\n", stSrv.stTokenPath.pcData);
  fflush(stdout);

  (void)dm_run(pstLoop, DM_RUN_DEFAULT);
  dao__srv_cleanup(&stSrv);
  return 0;
}

int dao_serve_run(dm_in const char *pcRoot, dm_in const char *pcFlow, dm_in uint16 u16Port,
                  dm_in bool_t bExitOnStdinEof)
{
  dao_serve_opt_st stOpt;

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.pcRoot = pcRoot;
  stOpt.pcFlow = pcFlow;
  stOpt.u16Port = u16Port;
  stOpt.bExitOnStdinEof = bExitOnStdinEof;
  return dao_serve_run_opt(&stOpt);
}
