/**
 ******************************************************************************
 * @file    code_http.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   本地 127.0.0.1 HTTP API 壳（DM v3.5.3 dm_ext_http + dm_default_loop + dm_queue_work）。
 ******************************************************************************
 */

#include "code_http_priv.h"

#include <dm.h>
#include <dm/crypto.h>
#include <dm/fs_util.h>
#include <dm/http.h>
#include <dm/json.h>
#include <dm/mem.h>

#include <ctype.h>  /* tolower */
#include <signal.h> /* SIGINT / SIGTERM */
#include <stdio.h>  /* printf / fflush / snprintf */
#include <string.h> /* strcmp / strncmp / strlen / memcpy / memset / strchr / memchr */

#define DC__HTTP_MAX_HEADER_BYTES 16384u
#define DC__HTTP_MAX_BODY_BYTES (4u * 1024u * 1024u)
#define DC__HTTP_HEADER_TIMEOUT_MS 10000u
#define DC__HTTP_MAX_HOST_LEN 160u
#define DC__HTTP_MAX_ORIGIN_LEN 256u

/* ==========================================================================
 * 1. 口令文件管理（DAO_LOCAL_DIR -> LOCALAPPDATA/dao -> HOME/.dao-local）
 * ========================================================================== */

dc_err_code_et dc_http_token_path(dm_in uint16 u16Port, dm_out dc_sb_st *pstOut)
{
  dc_sb_st stDir;
  char acName[64];
  dc_err_code_et eRc = DC_ERR_OK;

  if ((0u == u16Port) || (NULL == pstOut))
  {
    return DC_ERR_ARGS;
  }
  dc_sb_init(&stDir);
  eRc = dc_plat_local_dir(&stDir);
  if (DC_ERR_OK == eRc)
  {
    (void)dm_fs_mkdir_p(stDir.pcData, 0700);
    (void)snprintf(acName, sizeof(acName), "serve-code-%u.json", (unsigned int)u16Port);
    eRc = dc_plat_path_join(pstOut, stDir.pcData, acName);
  }
  dc_sb_free(&stDir);
  return eRc;
}

dc_err_code_et dc_http_token_read(dm_in uint16 u16Port, dm_out dc_sb_st *pstTokOut,
                                  dm_out dc_error_st *pstErr)
{
  dc_sb_st stPath;
  char *pcBuf = NULL;
  size_t uLen = 0u;
  dm_json_doc_t *pstDoc = NULL;
  const char *pcTok = NULL;
  dc_err_code_et eRc = DC_ERR_OK;
  int iDmErr = DM_OK;

  dc_err_clear(pstErr);
  if (NULL == pstTokOut)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "output token buffer is NULL");
  }
  dc_sb_clear(pstTokOut);
  dc_sb_init(&stPath);
  eRc = dc_http_token_path(u16Port, &stPath);
  if (DC_ERR_OK != eRc)
  {
    dc_sb_free(&stPath);
    return dc_err_set(pstErr, DC_ERR_IO, "failed to resolve token path");
  }
  if (DM_OK != dm_fs_read_file(stPath.pcData, 65536u, &pcBuf, &uLen))
  {
    dc_sb_free(&stPath);
    return dc_err_set(pstErr, DC_ERR_NOT_FOUND, "token file not found for port %u",
                      (unsigned int)u16Port);
  }
  dc_sb_free(&stPath);
  pstDoc = dm_json_read_sensitive(pcBuf, uLen, 65536u, &iDmErr);
  dm_crypto_zero(pcBuf, uLen);
  dm_free(pcBuf);
  if (NULL == pstDoc)
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "invalid token file JSON (%d)", iDmErr);
  }
  pcTok = dm_json_str(dm_json_doc_root(pstDoc), "/token", NULL);
  if ((NULL == pcTok) || ('\0' == pcTok[0]))
  {
    dm_json_doc_free(pstDoc);
    return dc_err_set(pstErr, DC_ERR_IO, "token file missing token field");
  }
  eRc = dc_sb_append(pstTokOut, pcTok);
  dm_json_doc_free(pstDoc);
  return eRc;
}

static dc_err_code_et dc__http_gen_token(dm_out char acHex[65])
{
  static const char s_acHex[17] = "0123456789abcdef";
  uint8 au8Raw[32];
  size_t uIdx = 0u;

  if (DC_ERR_OK != dc_plat_random_bytes(au8Raw, sizeof(au8Raw)))
  {
    return DC_ERR_IO;
  }
  for (uIdx = 0u; uIdx < sizeof(au8Raw); uIdx++)
  {
    acHex[uIdx * 2u] = s_acHex[(au8Raw[uIdx] >> 4u) & 0x0Fu];
    acHex[(uIdx * 2u) + 1u] = s_acHex[au8Raw[uIdx] & 0x0Fu];
  }
  acHex[64] = '\0';
  dm_crypto_zero(au8Raw, sizeof(au8Raw));
  return DC_ERR_OK;
}

static bool_t dc__ct_eq(dm_in const char *pcA, dm_in const char *pcB)
{
  size_t uLa = 0u;
  size_t uLb = 0u;

  if ((NULL == pcA) || (NULL == pcB))
  {
    return DM_FALSE;
  }
  uLa = strlen(pcA);
  uLb = strlen(pcB);
  if ((0u == uLa) || (uLa != uLb))
  {
    return DM_FALSE;
  }
  return dm_crypto_const_eq(pcA, pcB, uLa);
}

/* ==========================================================================
 * 2. 安全校验（Host 防 DNS 重绑定、CORS 白名单、HTTP 畸形头拦截）
 * ========================================================================== */

static bool_t dc__ascii_ieq_n(dm_in const char *pcA, dm_in const char *pcB, dm_in size_t uLen)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    if (tolower((unsigned char)pcA[uIdx]) != tolower((unsigned char)pcB[uIdx]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dc__http_port_valid(dm_in const char *pcPort)
{
  size_t uLen = 0u;
  size_t uIdx = 0u;
  unsigned int uVal = 0u;

  if ((NULL == pcPort) || ('\0' == pcPort[0]))
  {
    return DM_FALSE;
  }
  uLen = strlen(pcPort);
  if ((0u == uLen) || (uLen > 5u))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    if ((pcPort[uIdx] < '0') || (pcPort[uIdx] > '9'))
    {
      return DM_FALSE;
    }
    uVal = (uVal * 10u) + (unsigned int)(pcPort[uIdx] - '0');
  }
  return ((uVal >= 1u) && (uVal <= 65535u)) ? DM_TRUE : DM_FALSE;
}

static bool_t dc__http_host_allowed(dm_in const char *pcHost)
{
  const char *pcColon = NULL;
  size_t uNameLen = 0u;
  bool_t bNameOk = DM_FALSE;

  if ((NULL == pcHost) || ('\0' == pcHost[0]))
  {
    return DM_FALSE;
  }
  if ('[' == pcHost[0])
  {
    const char *pcEnd = strchr(pcHost, ']');
    if ((NULL == pcEnd) || (4 != (pcEnd - pcHost)) || (0 != strncmp(pcHost, "[::1]", 5u)))
    {
      return DM_FALSE;
    }
    if ('\0' == pcEnd[1])
    {
      return DM_TRUE;
    }
    return (':' == pcEnd[1]) ? dc__http_port_valid(pcEnd + 2) : DM_FALSE;
  }
  pcColon = strchr(pcHost, ':');
  uNameLen = (NULL != pcColon) ? (size_t)(pcColon - pcHost) : strlen(pcHost);
  if ((9u == uNameLen) && ((0 == strncmp(pcHost, "127.0.0.1", 9u)) ||
                           (DM_TRUE == dc__ascii_ieq_n(pcHost, "localhost", 9u))))
  {
    bNameOk = DM_TRUE;
  }
  if (DM_FALSE == bNameOk)
  {
    return DM_FALSE;
  }
  return (NULL != pcColon) ? dc__http_port_valid(pcColon + 1) : DM_TRUE;
}

static bool_t dc__http_origin_allowed(dm_in const char *pcOrigin)
{
  const char *pcRest = NULL;

  if ((NULL == pcOrigin) || ('\0' == pcOrigin[0]))
  {
    return DM_FALSE;
  }
  if (0 == strcmp(pcOrigin, "null"))
  {
    return DM_TRUE;
  }
  if (0 == strncmp(pcOrigin, "http://", 7u))
  {
    pcRest = pcOrigin + 7u;
  }
  else
  {
    return DM_FALSE;
  }
  if ((NULL != strchr(pcRest, '/')) || (NULL != strchr(pcRest, ' ')))
  {
    return DM_FALSE;
  }
  return dc__http_host_allowed(pcRest);
}

static int dc__err_to_http(dm_in dc_err_code_et eCode)
{
  switch (eCode)
  {
  case DC_ERR_OK:
    return 200;
  case DC_ERR_ARGS:
    return 400;
  case DC_ERR_AUTH:
    return 401;
  case DC_ERR_FORBIDDEN:
    return 403;
  case DC_ERR_NOT_FOUND:
    return 404;
  case DC_ERR_CONFLICT:
    return 409;
  default:
    return 500;
  }
}

/* ==========================================================================
 * 3. URL 解码与 REST 路由映射（覆盖 LLD §5 全部 26 条路由）
 * ========================================================================== */

static int dc__hex_digit(dm_in char cCh)
{
  if ((cCh >= '0') && (cCh <= '9'))
  {
    return (int)(cCh - '0');
  }
  if ((cCh >= 'a') && (cCh <= 'f'))
  {
    return (int)(cCh - 'a' + 10);
  }
  if ((cCh >= 'A') && (cCh <= 'F'))
  {
    return (int)(cCh - 'A' + 10);
  }
  return -1;
}

static bool_t dc__url_decode(dm_in const char *pcIn, dm_in size_t uLen, dm_in bool_t bPlusAsSpace,
                             dm_out dc_sb_st *pstOut)
{
  size_t uIdx = 0u;

  dc_sb_clear(pstOut);
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    if ('%' == pcIn[uIdx])
    {
      int iHi = -1;
      int iLo = -1;
      int iByte = 0;
      if ((uIdx + 2u) >= uLen)
      {
        return DM_FALSE;
      }
      iHi = dc__hex_digit(pcIn[uIdx + 1u]);
      iLo = dc__hex_digit(pcIn[uIdx + 2u]);
      if ((iHi < 0) || (iLo < 0))
      {
        return DM_FALSE;
      }
      iByte = (iHi << 4) | iLo;
      if ((0 == iByte) || (DC_ERR_OK != dc_sb_append_ch(pstOut, (char)iByte)))
      {
        return DM_FALSE;
      }
      uIdx += 2u;
      continue;
    }
    if (DC_ERR_OK !=
        dc_sb_append_ch(pstOut,
                        ((DM_TRUE == bPlusAsSpace) && ('+' == pcIn[uIdx])) ? ' ' : pcIn[uIdx]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dc__query_merge_json(dm_in const char *pcQuery, dm_io dc_json_st *pstObj)
{
  const char *pcCur = pcQuery;
  dc_sb_st stKey;
  dc_sb_st stVal;
  bool_t bOk = DM_TRUE;

  if ((NULL == pcCur) || ('\0' == pcCur[0]) || (NULL == pstObj))
  {
    return DM_TRUE;
  }
  dc_sb_init(&stKey);
  dc_sb_init(&stVal);
  while (('\0' != *pcCur) && (DM_TRUE == bOk))
  {
    const char *pcAmp = strchr(pcCur, '&');
    size_t uPartLen = (NULL != pcAmp) ? (size_t)(pcAmp - pcCur) : strlen(pcCur);
    const char *pcEq = (const char *)memchr(pcCur, '=', uPartLen);
    if (NULL != pcEq)
    {
      size_t uKLen = (size_t)(pcEq - pcCur);
      size_t uVLen = uPartLen - uKLen - 1u;
      if ((DM_FALSE == dc__url_decode(pcCur, uKLen, DM_TRUE, &stKey)) ||
          (DM_FALSE == dc__url_decode(pcEq + 1, uVLen, DM_TRUE, &stVal)))
      {
        bOk = DM_FALSE;
        break;
      }
      if ((stKey.uLen > 0u) && (NULL == dc_json_obj_get(pstObj, stKey.pcData)))
      {
        dc_jset_str(pstObj, stKey.pcData, (NULL != stVal.pcData) ? stVal.pcData : "");
      }
    }
    pcCur = (NULL != pcAmp) ? (pcAmp + 1) : (pcCur + uPartLen);
  }
  dc_sb_free(&stVal);
  dc_sb_free(&stKey);
  return bOk;
}

static bool_t dc__split_path(dm_in const char *pcPath, dm_out dc_sb_st astSegs[6],
                             dm_out size_t *puCountOut)
{
  const char *pcCur = pcPath;
  size_t uCount = 0u;

  *puCountOut = 0u;
  while ('/' == *pcCur)
  {
    pcCur++;
  }
  while ('\0' != *pcCur)
  {
    const char *pcSlash = strchr(pcCur, '/');
    size_t uLen = (NULL != pcSlash) ? (size_t)(pcSlash - pcCur) : strlen(pcCur);
    if (uLen > 0u)
    {
      if (uCount >= 6u)
      {
        *puCountOut = 7u;
        return DM_TRUE;
      }
      if (DM_FALSE == dc__url_decode(pcCur, uLen, DM_FALSE, &astSegs[uCount]))
      {
        return DM_FALSE;
      }
      uCount++;
    }
    pcCur = (NULL != pcSlash) ? (pcSlash + 1) : (pcCur + uLen);
  }
  *puCountOut = uCount;
  return DM_TRUE;
}

static bool_t dc__route_scope_or_doc(dm_in const char *pcMethod, dm_in const dc_sb_st astS[6],
                                     dm_in size_t uN, dm_io dc_json_st *pstArgs,
                                     dm_out const char **ppcAction)
{
  bool_t bGet = (0 == strcmp(pcMethod, "GET"));
  bool_t bPost = (0 == strcmp(pcMethod, "POST"));
  bool_t bPatch = (0 == strcmp(pcMethod, "PATCH"));

  if ((2u == uN) && bGet && (0 == strcmp(astS[1].pcData, "bootstrap")))
  {
    *ppcAction = "scope.bootstrap";
    return DM_TRUE;
  }
  if (0 == strcmp(astS[1].pcData, "projects"))
  {
    if (2u == uN)
    {
      *ppcAction = bGet ? "scope.project_list" : (bPost ? "scope.project_create" : NULL);
      return (NULL != *ppcAction);
    }
    if ((4u == uN) && (0 == strcmp(astS[3].pcData, "stages")))
    {
      dc_jset_str(pstArgs, "project_code", astS[2].pcData);
      *ppcAction = bGet ? "scope.stage_list" : (bPost ? "scope.stage_create" : NULL);
      return (NULL != *ppcAction);
    }
    if ((5u == uN) && (0 == strcmp(astS[3].pcData, "stages")) && bPatch)
    {
      dc_jset_str(pstArgs, "project_code", astS[2].pcData);
      dc_jset_str(pstArgs, "stage_id", astS[4].pcData);
      *ppcAction = "scope.stage_rename";
      return DM_TRUE;
    }
    if ((6u == uN) && (0 == strcmp(astS[3].pcData, "stages")) &&
        (0 == strcmp(astS[5].pcData, "status")) && bPost)
    {
      dc_jset_str(pstArgs, "project_code", astS[2].pcData);
      dc_jset_str(pstArgs, "stage_id", astS[4].pcData);
      *ppcAction = "scope.stage_status";
      return DM_TRUE;
    }
  }
  if (0 == strcmp(astS[1].pcData, "docs"))
  {
    if (2u == uN)
    {
      *ppcAction = bGet ? "doc.list" : (bPost ? "doc.register" : NULL);
      return (NULL != *ppcAction);
    }
    if ((3u == uN) && bGet && (0 == strcmp(astS[2].pcData, "archives")))
    {
      *ppcAction = "doc.archives";
      return DM_TRUE;
    }
    if ((3u == uN) && bGet)
    {
      dc_jset_str(pstArgs, "doc_id", astS[2].pcData);
      *ppcAction = "doc.get";
      return DM_TRUE;
    }
    if ((4u == uN) && bGet && (0 == strcmp(astS[3].pcData, "content")))
    {
      dc_jset_str(pstArgs, "doc_id", astS[2].pcData);
      *ppcAction = "doc.read";
      return DM_TRUE;
    }
    if ((3u == uN) && bPost)
    {
      if (0 == strcmp(astS[2].pcData, "scan"))
      {
        *ppcAction = "doc.scan";
      }
      else if (0 == strcmp(astS[2].pcData, "classify"))
      {
        *ppcAction = "doc.classify";
      }
      else if (0 == strcmp(astS[2].pcData, "lifecycle"))
      {
        *ppcAction = "doc.lifecycle";
      }
      else if (0 == strcmp(astS[2].pcData, "revise"))
      {
        *ppcAction = "doc.revise";
      }
      else if (0 == strcmp(astS[2].pcData, "archive"))
      {
        *ppcAction = "doc.archive";
      }
      return (NULL != *ppcAction);
    }
  }
  if (0 == strcmp(astS[1].pcData, "threads"))
  {
    if (2u == uN)
    {
      *ppcAction = bGet ? "doc.thread_list" : (bPost ? "doc.thread_open" : NULL);
      return (NULL != *ppcAction);
    }
    if ((4u == uN) && bPost && (0 == strcmp(astS[3].pcData, "replies")))
    {
      dc_jset_str(pstArgs, "thread_id", astS[2].pcData);
      *ppcAction = "doc.thread_reply";
      return DM_TRUE;
    }
    if ((4u == uN) && bPost && (0 == strcmp(astS[3].pcData, "status")))
    {
      dc_jset_str(pstArgs, "thread_id", astS[2].pcData);
      *ppcAction = "doc.thread_status";
      return DM_TRUE;
    }
  }
  if ((4u == uN) && bPost && (0 == strcmp(astS[1].pcData, "anchors")) &&
      (0 == strcmp(astS[3].pcData, "rebind")))
  {
    dc_jset_str(pstArgs, "thread_id", astS[2].pcData);
    *ppcAction = "doc.anchor_rebind";
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dc__route_tc_tracker_gate(dm_in const char *pcMethod, dm_in const dc_sb_st astS[6],
                                        dm_in size_t uN, dm_io dc_json_st *pstArgs,
                                        dm_out const char **ppcAction)
{
  bool_t bGet = (0 == strcmp(pcMethod, "GET"));
  bool_t bPost = (0 == strcmp(pcMethod, "POST"));
  bool_t bPatch = (0 == strcmp(pcMethod, "PATCH"));

  if (0 == strcmp(astS[1].pcData, "cases"))
  {
    if (2u == uN)
    {
      *ppcAction = bGet ? "tc.list" : (bPost ? "tc.create" : NULL);
      return (NULL != *ppcAction);
    }
    if ((3u == uN) && bGet)
    {
      dc_jset_str(pstArgs, "tc_key", astS[2].pcData);
      *ppcAction = "tc.get";
      return DM_TRUE;
    }
    if ((4u == uN) && bPost && (0 == strcmp(astS[3].pcData, "review")))
    {
      dc_jset_str(pstArgs, "tc_key", astS[2].pcData);
      *ppcAction = "tc.review";
      return DM_TRUE;
    }
  }
  if (0 == strcmp(astS[1].pcData, "runs"))
  {
    if (2u == uN)
    {
      *ppcAction = bGet ? "tc.run_list" : (bPost ? "tc.run_create" : NULL);
      return (NULL != *ppcAction);
    }
    if ((3u == uN) && bGet)
    {
      dc_jset_str(pstArgs, "run_id", astS[2].pcData);
      *ppcAction = "tc.run_get";
      return DM_TRUE;
    }
    if ((5u == uN) && (bPost || bPatch) && (0 == strcmp(astS[3].pcData, "results")))
    {
      dc_jset_str(pstArgs, "run_id", astS[2].pcData);
      dc_jset_str(pstArgs, "tc_key", astS[4].pcData);
      *ppcAction = "tc.result_record";
      return DM_TRUE;
    }
  }
  if (0 == strcmp(astS[1].pcData, "issues"))
  {
    if (2u == uN)
    {
      *ppcAction = bGet ? "tracker.list" : (bPost ? "tracker.create" : NULL);
      return (NULL != *ppcAction);
    }
    if (3u == uN)
    {
      dc_jset_str(pstArgs, "issue_key", astS[2].pcData);
      *ppcAction = bGet ? "tracker.get" : (bPatch ? "tracker.patch" : NULL);
      return (NULL != *ppcAction);
    }
    if ((4u == uN) && bPost && (0 == strcmp(astS[3].pcData, "transition")))
    {
      dc_jset_str(pstArgs, "issue_key", astS[2].pcData);
      *ppcAction = "tracker.transition";
      return DM_TRUE;
    }
  }
  if ((2u == uN) && bPost && (0 == strcmp(astS[1].pcData, "verify")))
  {
    *ppcAction = "verify";
    return DM_TRUE;
  }
  return DM_FALSE;
}

static dc_err_code_et dc__http_route(dm_in const char *pcMethod, dm_in const char *pcPath,
                                     dm_io dc_json_st *pstArgs, dm_out const char **ppcAction)
{
  dc_sb_st astS[6];
  size_t uIdx = 0u;
  size_t uN = 0u;
  dc_err_code_et eRc = DC_ERR_NOT_FOUND;

  *ppcAction = NULL;
  for (uIdx = 0u; uIdx < 6u; uIdx++)
  {
    dc_sb_init(&astS[uIdx]);
  }
  if (DM_FALSE == dc__split_path(pcPath, astS, &uN))
  {
    eRc = DC_ERR_ARGS;
  }
  else if ((uN >= 2u) && (uN <= 6u) && (0 == strcmp(astS[0].pcData, "api")))
  {
    bool_t bMatched = dc__route_scope_or_doc(pcMethod, astS, uN, pstArgs, ppcAction);
    if (DM_FALSE == bMatched)
    {
      bMatched = dc__route_tc_tracker_gate(pcMethod, astS, uN, pstArgs, ppcAction);
    }
    if (DM_TRUE == bMatched)
    {
      eRc = DC_ERR_OK;
    }
  }
  for (uIdx = 0u; uIdx < 6u; uIdx++)
  {
    dc_sb_free(&astS[uIdx]);
  }
  return eRc;
}

/* ==========================================================================
 * 4. HTTP 服务器循环与线程池卸载（DM v3.5.3 dm_ext_http + dm_queue_work）
 * ========================================================================== */

typedef struct
{
  dm_signal_st stSigInt;
  dm_signal_st stSigTerm;
  dm_pipe_st stStdin;
  const char *pcDataDir;
  uint16 u16Port;
  char acToken[65];
  dc_sb_st stTokPath;
  bool_t bWatchStdin;
  bool_t bClosing;
} dc__http_srv_st;

typedef struct
{
  dm_work_st stWork;
  dc__http_srv_st *pstSrv;
  dm_conn_id_t u64ConnID;
  bool_t bKeepAlive;
  char acMethod[16];
  char acPath[256];
  char acQuery[2048];
  char acOrigin[256];
  char acActor[128];
  char acRespType[64];
  dc_sb_st stReqBody;
  dc_sb_st stRespBody;
  int iStatus;
} dc__http_job_st;

typedef struct
{
  dm_conn_id_t u64ConnID;
  const char *pcOrigin;
  int iStatus;
  const char *pcContentType;
  bool_t bForceClose;
  const void *pvBody;
  size_t uBodyLen;
} dc__http_reply_opt_st;

static void dc__http_reply_send(dm_in const dc__http_reply_opt_st *pstOpt)
{
  dm_http_hdr_kv_st astExtra[6];
  uint32 u32HdrCount = 0u;
  dm_http_resp_st stResp;

  astExtra[u32HdrCount].pcName = "X-Content-Type-Options";
  astExtra[u32HdrCount].pcValue = "nosniff";
  u32HdrCount++;
  astExtra[u32HdrCount].pcName = "Cache-Control";
  astExtra[u32HdrCount].pcValue = "no-store";
  u32HdrCount++;

  if (DM_TRUE == dc__http_origin_allowed(pstOpt->pcOrigin))
  {
    astExtra[u32HdrCount].pcName = "Access-Control-Allow-Origin";
    astExtra[u32HdrCount].pcValue = pstOpt->pcOrigin;
    u32HdrCount++;
    astExtra[u32HdrCount].pcName = "Vary";
    astExtra[u32HdrCount].pcValue = "Origin";
    u32HdrCount++;
    astExtra[u32HdrCount].pcName = "Access-Control-Allow-Headers";
    astExtra[u32HdrCount].pcValue = "Content-Type, X-Dao-Token, X-Dao-Actor";
    u32HdrCount++;
    astExtra[u32HdrCount].pcName = "Access-Control-Allow-Methods";
    astExtra[u32HdrCount].pcValue = "GET, POST, PATCH, OPTIONS";
    u32HdrCount++;
  }

  memset(&stResp, 0, sizeof(stResp));
  stResp.iStatus = pstOpt->iStatus;
  stResp.pcContentType =
      ((NULL != pstOpt->pcContentType) && ('\0' != pstOpt->pcContentType[0]))
          ? pstOpt->pcContentType
          : "application/json; charset=utf-8";
  stResp.pastExtraHdrs = astExtra;
  stResp.u32ExtraHdrCount = u32HdrCount;
  stResp.pvBody = (pstOpt->uBodyLen > 0u) ? pstOpt->pvBody : NULL;
  stResp.u32BodyLen = (uint32)pstOpt->uBodyLen;
  stResp.bForceClose = pstOpt->bForceClose;
  (void)dm_http_reply_ex(pstOpt->u64ConnID, &stResp);
  return;
}

static void dc__http_reply_err(dm_in dm_conn_id_t u64ConnID, dm_in const char *pcOrigin,
                               dm_in int iStatus, dm_in const char *pcCode,
                               dm_in const char *pcMsg)
{
  dc_json_st *pstObj = dc_json_new_obj();
  dc_sb_st stBody;
  dc__http_reply_opt_st stOpt;
  const char *pcPayload = "{\"ok\":false}";

  dc_sb_init(&stBody);
  if (NULL != pstObj)
  {
    dc_jset_bool(pstObj, "ok", DM_FALSE);
    dc_jset_str(pstObj, "code", pcCode);
    dc_jset_str(pstObj, "message", pcMsg);
    if ((DC_ERR_OK == dc_json_serialize(pstObj, DM_FALSE, &stBody)) && (NULL != stBody.pcData))
    {
      pcPayload = stBody.pcData;
    }
    dc_json_free(pstObj);
  }
  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.u64ConnID = u64ConnID;
  stOpt.pcOrigin = pcOrigin;
  stOpt.iStatus = iStatus;
  stOpt.pcContentType = "application/json; charset=utf-8";
  stOpt.bForceClose = DM_TRUE;
  stOpt.pvBody = pcPayload;
  stOpt.uBodyLen = strlen(pcPayload);
  dc__http_reply_send(&stOpt);
  dc_sb_free(&stBody);
  return;
}

static void dc__http_job_free(dm_io dc__http_job_st *pstJob)
{
  if (NULL == pstJob)
  {
    return;
  }
  dc_sb_free(&pstJob->stReqBody);
  dc_sb_free(&pstJob->stRespBody);
  dc_mem_free(pstJob);
  return;
}

static dc__http_job_st *dc__http_job_create(dm_io dc__http_srv_st *pstSrv,
                                            dm_in const dm_http_req_st *pstReq,
                                            dm_in const char *pcOrigin)
{
  dc__http_job_st *pstJob =
      (dc__http_job_st *)dc_mem_calloc(1u, sizeof(dc__http_job_st), DC_MEM_TAG_HTTP);
  const char *pcActor = NULL;

  if (NULL == pstJob)
  {
    return NULL;
  }
  dc_sb_init(&pstJob->stReqBody);
  dc_sb_init(&pstJob->stRespBody);
  pstJob->pstSrv = pstSrv;
  pstJob->u64ConnID = pstReq->u64ConnID;
  pstJob->bKeepAlive = pstReq->bKeepAlive;
  (void)snprintf(pstJob->acMethod, sizeof(pstJob->acMethod), "%s", pstReq->pcMethod);
  (void)snprintf(pstJob->acPath, sizeof(pstJob->acPath), "%s", pstReq->pcPath);
  if (NULL != pstReq->pcQuery)
  {
    (void)snprintf(pstJob->acQuery, sizeof(pstJob->acQuery), "%s", pstReq->pcQuery);
  }
  if ((NULL != pcOrigin) && ('\0' != pcOrigin[0]))
  {
    (void)snprintf(pstJob->acOrigin, sizeof(pstJob->acOrigin), "%s", pcOrigin);
  }
  pcActor = dm_http_req_header_get(pstReq, "X-Dao-Actor");
  if ((NULL != pcActor) && ('\0' != pcActor[0]))
  {
    (void)snprintf(pstJob->acActor, sizeof(pstJob->acActor), "%s", pcActor);
  }
  pstJob->stWork.data = pstJob;
  return pstJob;
}

/* 返回值：0=通过校验继续派发，1=已在主线程完成响应，-1=拒绝并已以 bForceClose=DM_TRUE 回复 */
static int dc__http_validate_head(dm_in const dc__http_srv_st *pstSrv,
                                  dm_in const dm_http_req_st *pstReq, dm_in bool_t bIsStreamHead,
                                  dm_out char acOriginOut[DC__HTTP_MAX_ORIGIN_LEN])
{
  const char *pcHost = dm_http_req_header_get(pstReq, "Host");
  const char *pcOrigin = pstReq->pcOrigin;
  const char *pcTok = NULL;

  acOriginOut[0] = '\0';
  if ((NULL != pcHost) && (strlen(pcHost) >= DC__HTTP_MAX_HOST_LEN))
  {
    dc__http_reply_err(pstReq->u64ConnID, NULL, 431, "args", "Host header too long");
    return -1;
  }
  if ((NULL != pcOrigin) && (strlen(pcOrigin) >= DC__HTTP_MAX_ORIGIN_LEN))
  {
    dc__http_reply_err(pstReq->u64ConnID, NULL, 431, "args", "Origin header too long");
    return -1;
  }
  if (NULL != pcOrigin)
  {
    (void)snprintf(acOriginOut, DC__HTTP_MAX_ORIGIN_LEN, "%s", pcOrigin);
  }
  if ((NULL == pstReq->pcMethod) || (strlen(pstReq->pcMethod) >= 16u) || (NULL == pstReq->pcPath) ||
      (strlen(pstReq->pcPath) >= 256u) ||
      ((NULL != pstReq->pcQuery) && (strlen(pstReq->pcQuery) >= 2048u)))
  {
    dc__http_reply_err(pstReq->u64ConnID, acOriginOut, 400, "args",
                       "malformed or oversized HTTP request target");
    return -1;
  }
  if (DM_FALSE == dc__http_host_allowed(pcHost))
  {
    dc__http_reply_err(pstReq->u64ConnID, acOriginOut, 403, "forbidden",
                       "Host header rejected (loopback only)");
    return -1;
  }
  if (0 == strcmp(pstReq->pcMethod, "OPTIONS"))
  {
    if (DM_FALSE == dc__http_origin_allowed(acOriginOut))
    {
      dc__http_reply_err(pstReq->u64ConnID, acOriginOut, 403, "forbidden", "CORS Origin rejected");
      return -1;
    }
    if (DM_TRUE == bIsStreamHead)
    {
      return 0;
    }
    {
      dc__http_reply_opt_st stOpt;
      memset(&stOpt, 0, sizeof(stOpt));
      stOpt.u64ConnID = pstReq->u64ConnID;
      stOpt.pcOrigin = acOriginOut;
      stOpt.iStatus = 204;
      stOpt.pcContentType = "application/json; charset=utf-8";
      stOpt.bForceClose = (DM_FALSE == pstReq->bKeepAlive) ? DM_TRUE : DM_FALSE;
      dc__http_reply_send(&stOpt);
    }
    return 1;
  }
  if ((0 == strcmp(pstReq->pcMethod, "GET")) && (0 == strcmp(pstReq->pcPath, "/api/health")))
  {
    char acHealth[256];
    dc__http_reply_opt_st stOpt;
    (void)snprintf(acHealth, sizeof(acHealth),
                   "{\"ok\":true,\"service\":\"dao-code\",\"version\":\"%s\",\"port\":%u}",
                   DC_VERSION_STR, (unsigned int)pstSrv->u16Port);
    memset(&stOpt, 0, sizeof(stOpt));
    stOpt.u64ConnID = pstReq->u64ConnID;
    stOpt.pcOrigin = acOriginOut;
    stOpt.iStatus = 200;
    stOpt.pcContentType = "application/json; charset=utf-8";
    stOpt.bForceClose = (DM_FALSE == pstReq->bKeepAlive) ? DM_TRUE : DM_FALSE;
    stOpt.pvBody = acHealth;
    stOpt.uBodyLen = strlen(acHealth);
    dc__http_reply_send(&stOpt);
    return 1;
  }
  pcTok = dm_http_req_header_get(pstReq, "X-Dao-Token");
  if (DM_FALSE == dc__ct_eq(pcTok, pstSrv->acToken))
  {
    dc__http_reply_err(pstReq->u64ConnID, acOriginOut, 401, "auth",
                       "invalid or missing X-Dao-Token");
    return -1;
  }
  return 0;
}

static void dc__http_work_cb(dm_io dm_work_st *pstReq)
{
  dc__http_job_st *pstJob = (dc__http_job_st *)pstReq->data;
  dc_json_st *pstArgs = NULL;
  const char *pcAction = NULL;
  dc_ctx_st *pstCtx = NULL;
  dc_sb_st stArgsJson;
  dc_sb_st stOutJson;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;

  (void)snprintf(pstJob->acRespType, sizeof(pstJob->acRespType),
                 "application/json; charset=utf-8");

  {
    dc_http_resp_st stUpResp;
    dc_http_resp_init(&stUpResp);
    if (DM_TRUE == dc_http_handle_upload_route(pstJob->pstSrv->pcDataDir, pstJob->acMethod,
                                               pstJob->acPath, &pstJob->stReqBody, &stUpResp))
    {
      pstJob->iStatus = stUpResp.iStatus;
      (void)snprintf(pstJob->acRespType, sizeof(pstJob->acRespType), "%s", stUpResp.acContentType);
      dc_sb_free(&pstJob->stRespBody);
      pstJob->stRespBody = stUpResp.stBody;
      dc_sb_init(&stUpResp.stBody);
      dc_http_resp_free(&stUpResp);
      return;
    }
    dc_http_resp_free(&stUpResp);
  }

  dc_sb_init(&stArgsJson);
  dc_sb_init(&stOutJson);
  dc_err_clear(&stErr);
  if ((NULL != pstJob->stReqBody.pcData) && (pstJob->stReqBody.uLen > 0u))
  {
    eRc = dc_json_parse(pstJob->stReqBody.pcData, pstJob->stReqBody.uLen, &pstArgs, &stErr);
    if ((DC_ERR_OK == eRc) && ((NULL == pstArgs) || (DC_JSON_OBJ != pstArgs->eType)))
    {
      eRc = dc_err_set(&stErr, DC_ERR_ARGS, "request body must be a JSON object");
    }
  }
  else
  {
    pstArgs = dc_json_new_obj();
    if (NULL == pstArgs)
    {
      eRc = dc_err_set(&stErr, DC_ERR_IO, "out of memory allocating args");
    }
  }
  if (DC_ERR_OK == eRc)
  {
    if (DM_FALSE == dc__query_merge_json(pstJob->acQuery, pstArgs))
    {
      eRc = dc_err_set(&stErr, DC_ERR_ARGS, "malformed percent-encoding in query string");
    }
    else
    {
      dc_err_code_et eRoute = dc__http_route(pstJob->acMethod, pstJob->acPath, pstArgs, &pcAction);
      if (DC_ERR_ARGS == eRoute)
      {
        eRc = dc_err_set(&stErr, DC_ERR_ARGS, "malformed percent-encoding in request path");
      }
      else if (DC_ERR_OK != eRoute)
      {
        eRc = dc_err_set(&stErr, DC_ERR_NOT_FOUND, "route not found: %s %s", pstJob->acMethod,
                         pstJob->acPath);
      }
    }
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_json_serialize(pstArgs, DM_FALSE, &stArgsJson);
  }
  if (DC_ERR_OK == eRc)
  {
    eRc = dc_ctx_open(pstJob->pstSrv->pcDataDir, &pstCtx, &stErr);
  }
  if (DC_ERR_OK == eRc)
  {
    dc_call_req_st stCall;
    memset(&stCall, 0, sizeof(stCall));
    stCall.pstCtx = pstCtx;
    stCall.pcActorId = ('\0' != pstJob->acActor[0]) ? pstJob->acActor : "user";
    stCall.pcAction = pcAction;
    stCall.pcArgsJson = stArgsJson.pcData;
    eRc = dc_call(&stCall, &stOutJson, &stErr);
    dc_ctx_free(pstCtx);
  }
  dc_json_free(pstArgs);
  dc_sb_free(&stArgsJson);

  pstJob->iStatus = dc__err_to_http(eRc);
  dc_sb_clear(&pstJob->stRespBody);
  if (DC_ERR_OK == eRc)
  {
    (void)dc_sb_append(&pstJob->stRespBody, "{\"ok\":true,\"result\":");
    (void)dc_sb_append(&pstJob->stRespBody, (stOutJson.uLen > 0u) ? stOutJson.pcData : "{}");
    (void)dc_sb_append_ch(&pstJob->stRespBody, '}');
  }
  else
  {
    dc_json_st *pstErrObj = dc_json_new_obj();
    if (NULL != pstErrObj)
    {
      dc_jset_bool(pstErrObj, "ok", DM_FALSE);
      dc_jset_str(pstErrObj, "code", stErr.acCode);
      dc_jset_str(pstErrObj, "message", stErr.acMessage);
      (void)dc_json_serialize(pstErrObj, DM_FALSE, &pstJob->stRespBody);
      dc_json_free(pstErrObj);
    }
  }
  dc_sb_free(&stOutJson);
  return;
}

static void dc__http_after_work_cb(dm_io dm_work_st *pstReq, dm_in int iStatus)
{
  dc__http_job_st *pstJob = (dc__http_job_st *)pstReq->data;

  if (NULL == pstJob)
  {
    return;
  }
  if (0 != iStatus)
  {
    dc__http_reply_err(pstJob->u64ConnID, pstJob->acOrigin, 500, "io", "worker execution failed");
  }
  else
  {
    dc__http_reply_opt_st stOpt;
    memset(&stOpt, 0, sizeof(stOpt));
    stOpt.u64ConnID = pstJob->u64ConnID;
    stOpt.pcOrigin = pstJob->acOrigin;
    stOpt.iStatus = pstJob->iStatus;
    stOpt.pcContentType = pstJob->acRespType;
    stOpt.bForceClose = (DM_FALSE == pstJob->bKeepAlive) ? DM_TRUE : DM_FALSE;
    stOpt.pvBody = pstJob->stRespBody.pcData;
    stOpt.uBodyLen = pstJob->stRespBody.uLen;
    dc__http_reply_send(&stOpt);
  }
  dc__http_job_free(pstJob);
  return;
}

static void dc__http_on_req(dm_in const dm_http_req_st *pstReq, dm_io void *pvUser)
{
  dc__http_srv_st *pstSrv = (dc__http_srv_st *)pvUser;
  char acOrigin[DC__HTTP_MAX_ORIGIN_LEN];
  dc__http_job_st *pstJob = NULL;

  if ((NULL == pstSrv) || (DM_TRUE == pstSrv->bClosing))
  {
    dc__http_reply_err(pstReq->u64ConnID, NULL, 503, "io", "server shutting down");
    return;
  }
  if (0 != dc__http_validate_head(pstSrv, pstReq, DM_FALSE, acOrigin))
  {
    return;
  }
  pstJob = dc__http_job_create(pstSrv, pstReq, acOrigin);
  if (NULL == pstJob)
  {
    dc__http_reply_err(pstReq->u64ConnID, acOrigin, 500, "io", "out of memory allocating job");
    return;
  }
  if ((NULL != pstReq->pu8Body) && (pstReq->u32BodyLen > 0u))
  {
    if (DC_ERR_OK !=
        dc_sb_append_n(&pstJob->stReqBody, (const char *)pstReq->pu8Body, (size_t)pstReq->u32BodyLen))
    {
      dc__http_job_free(pstJob);
      dc__http_reply_err(pstReq->u64ConnID, acOrigin, 500, "io",
                         "out of memory buffering request body");
      return;
    }
  }
  if (0 != dm_queue_work(dm_default_loop(), &pstJob->stWork, dc__http_work_cb,
                         dc__http_after_work_cb))
  {
    dc__http_job_free(pstJob);
    dc__http_reply_err(pstReq->u64ConnID, acOrigin, 500, "io", "failed to schedule worker");
  }
  return;
}

static int dc__http_upload_head(dm_in const dm_http_req_st *pstReq, dm_io void *pvUser,
                                dm_out void **ppvStreamCtx)
{
  dc__http_srv_st *pstSrv = (dc__http_srv_st *)pvUser;
  char acOrigin[DC__HTTP_MAX_ORIGIN_LEN];
  dc__http_job_st *pstJob = NULL;

  *ppvStreamCtx = NULL;
  if ((NULL == pstSrv) || (DM_TRUE == pstSrv->bClosing))
  {
    dc__http_reply_err(pstReq->u64ConnID, NULL, 503, "io", "server shutting down");
    return DM_PERM;
  }
  if (0 != dc__http_validate_head(pstSrv, pstReq, DM_TRUE, acOrigin))
  {
    return DM_PERM;
  }
  pstJob = dc__http_job_create(pstSrv, pstReq, acOrigin);
  if (NULL == pstJob)
  {
    dc__http_reply_err(pstReq->u64ConnID, acOrigin, 500, "io", "out of memory allocating upload");
    return DM_ALLOC;
  }
  *ppvStreamCtx = pstJob;
  return DM_OK;
}

static int dc__http_upload_chunk(dm_io void *pvStreamCtx, dm_in const uint8 *pu8Data,
                                 dm_in uint32 u32Len)
{
  dc__http_job_st *pstJob = (dc__http_job_st *)pvStreamCtx;

  if (NULL == pstJob)
  {
    return DM_INVALID;
  }
  if ((pstJob->stReqBody.uLen + (size_t)u32Len) > DC_HTTP_MAX_UPLOAD_BODY)
  {
    return DM_OVERFLOW;
  }
  if ((u32Len > 0u) && (NULL != pu8Data))
  {
    if (DC_ERR_OK != dc_sb_append_n(&pstJob->stReqBody, (const char *)pu8Data, (size_t)u32Len))
    {
      return DM_ALLOC;
    }
  }
  return DM_OK;
}

static void dc__http_upload_end(dm_io void *pvStreamCtx, dm_in int iRc)
{
  dc__http_job_st *pstJob = (dc__http_job_st *)pvStreamCtx;

  if (NULL == pstJob)
  {
    return;
  }
  if ((DM_OK != iRc) || (DM_TRUE == pstJob->pstSrv->bClosing))
  {
    dc__http_job_free(pstJob);
    return;
  }
  if (0 == strcmp(pstJob->acMethod, "OPTIONS"))
  {
    dc__http_reply_opt_st stOpt;
    memset(&stOpt, 0, sizeof(stOpt));
    stOpt.u64ConnID = pstJob->u64ConnID;
    stOpt.pcOrigin = pstJob->acOrigin;
    stOpt.iStatus = 204;
    stOpt.pcContentType = "application/json; charset=utf-8";
    stOpt.bForceClose = (DM_FALSE == pstJob->bKeepAlive) ? DM_TRUE : DM_FALSE;
    dc__http_reply_send(&stOpt);
    dc__http_job_free(pstJob);
    return;
  }
  if (0 != dm_queue_work(dm_default_loop(), &pstJob->stWork, dc__http_work_cb,
                         dc__http_after_work_cb))
  {
    dc__http_reply_err(pstJob->u64ConnID, pstJob->acOrigin, 500, "io", "failed to schedule worker");
    dc__http_job_free(pstJob);
  }
  return;
}

static void dc__http_stdin_alloc_cb(dm_io dm_handle_st *pstH, dm_in size_t uSug,
                                    dm_out dm_buf_st *pstBuf)
{
  size_t uSz = (uSug > 1024u) ? 1024u : ((0u == uSug) ? 256u : uSug);
  char *pcP = (char *)dc_mem_alloc(uSz, DC_MEM_TAG_HTTP);

  (void)pstH;
  *pstBuf = dm_buf_init(pcP, (NULL != pcP) ? (unsigned int)uSz : 0u);
  return;
}

static void dc__http_srv_stop(dm_io dc__http_srv_st *pstSrv)
{
  if ((NULL == pstSrv) || (DM_TRUE == pstSrv->bClosing))
  {
    return;
  }
  pstSrv->bClosing = DM_TRUE;
  if (0 == dm_is_closing((dm_handle_st *)&pstSrv->stSigInt))
  {
    (void)dm_signal_stop(&pstSrv->stSigInt);
    dm_close((dm_handle_st *)&pstSrv->stSigInt, NULL);
  }
  if (0 == dm_is_closing((dm_handle_st *)&pstSrv->stSigTerm))
  {
    (void)dm_signal_stop(&pstSrv->stSigTerm);
    dm_close((dm_handle_st *)&pstSrv->stSigTerm, NULL);
  }
  if ((DM_TRUE == pstSrv->bWatchStdin) && (0 == dm_is_closing((dm_handle_st *)&pstSrv->stStdin)))
  {
    (void)dm_read_stop((dm_stream_st *)&pstSrv->stStdin);
    dm_close((dm_handle_st *)&pstSrv->stStdin, NULL);
  }
  dm_link_fini();
  return;
}

static void dc__http_sig_cb(dm_io dm_signal_st *pstSig, dm_in int iSigNum)
{
  (void)iSigNum;
  dc__http_srv_stop((dc__http_srv_st *)pstSig->data);
  return;
}

static void dc__http_stdin_read(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                                dm_in const dm_buf_st *pstBuf)
{
  dc_mem_free(pstBuf->base);
  if (iNread < 0)
  {
    dc__http_srv_stop((dc__http_srv_st *)pstS->data);
  }
  return;
}

static dc_err_code_et dc__http_write_token_file(dm_in const dc__http_srv_st *pstSrv)
{
  dm_json_mut_doc_t *pstDoc = dm_json_mut_new(DM_TRUE);
  dm_json_mut_val_t *pstRoot = NULL;
  char *pcText = NULL;
  size_t uLen = 0u;
  int iWr = DM_IO;

  if (NULL == pstDoc)
  {
    return DC_ERR_IO;
  }
  pstRoot = dm_json_mut_obj(pstDoc);
  if ((NULL == pstRoot) ||
      (DM_FALSE == dm_json_mut_obj_add_str(pstDoc, pstRoot, "token", pstSrv->acToken)) ||
      (DM_FALSE == dm_json_mut_obj_add_int(pstDoc, pstRoot, "port", (int64)pstSrv->u16Port)) ||
      (DM_FALSE == dm_json_mut_obj_add_str(pstDoc, pstRoot, "data_dir", pstSrv->pcDataDir)))
  {
    dm_json_mut_free(pstDoc);
    return DC_ERR_IO;
  }
  dm_json_mut_set_root(pstDoc, pstRoot);
  pcText = dm_json_write_sensitive(pstDoc, &uLen);
  if (NULL != pcText)
  {
    iWr = dm_fs_write_atomic(pstSrv->stTokPath.pcData, pcText, uLen, 0600);
    dm_json_free_sensitive(pcText);
  }
  dm_json_mut_free(pstDoc);
  return (DM_OK == iWr) ? DC_ERR_OK : DC_ERR_IO;
}

dc_err_code_et dc_http_serve_run(dm_in const dc_http_opt_st *pstOpt, dm_out dc_error_st *pstErr)
{
  dc__http_srv_st stSrv;
  dm_http_opt_st stHttpOpt;
  dm_http_stream_opt_st stUpOpt;
  dm_loop_st *pstLoop = dm_default_loop();
  char acEnvDir[512];
  const char *pcDataDir = NULL;
  dc_err_code_et eRc = DC_ERR_OK;
  int iRc = DM_OK;

  dc_err_clear(pstErr);
  if ((NULL == pstOpt) || (0u == pstOpt->u16Port))
  {
    return dc_err_set(pstErr, DC_ERR_ARGS, "serve requires --port and --data-dir");
  }
  pcDataDir = pstOpt->pcDataDir;
  if ((NULL == pcDataDir) || ('\0' == pcDataDir[0]))
  {
    if ((DM_OK == dc_plat_getenv("DAO_CODE_DATA_DIR", acEnvDir, sizeof(acEnvDir))) &&
        ('\0' != acEnvDir[0]))
    {
      pcDataDir = acEnvDir;
    }
    else
    {
      return dc_err_set(pstErr, DC_ERR_ARGS, "serve requires --data-dir (or DAO_CODE_DATA_DIR)");
    }
  }
  if (DM_OK != dm_fs_mkdir_p(pcDataDir, 0755))
  {
    return dc_err_set(pstErr, DC_ERR_IO, "failed to create data_dir: %s", pcDataDir);
  }
  memset(&stSrv, 0, sizeof(stSrv));
  stSrv.pcDataDir = pcDataDir;
  stSrv.u16Port = pstOpt->u16Port;
  dc_sb_init(&stSrv.stTokPath);
  if (DC_ERR_OK != dc__http_gen_token(stSrv.acToken))
  {
    dc_sb_free(&stSrv.stTokPath);
    return dc_err_set(pstErr, DC_ERR_IO, "failed to generate random serve token");
  }
  eRc = dc_http_token_path(pstOpt->u16Port, &stSrv.stTokPath);
  if (DC_ERR_OK != eRc)
  {
    dm_crypto_zero(stSrv.acToken, sizeof(stSrv.acToken));
    dc_sb_free(&stSrv.stTokPath);
    return dc_err_set(pstErr, DC_ERR_IO, "failed to resolve token path");
  }

  memset(&stHttpOpt, 0, sizeof(stHttpOpt));
  stHttpOpt.u32MaxHeaderBytes = DC__HTTP_MAX_HEADER_BYTES;
  stHttpOpt.u32MaxBodyBytes = DC__HTTP_MAX_BODY_BYTES;
  stHttpOpt.u32HeaderTimeoutMs = DC__HTTP_HEADER_TIMEOUT_MS;
  stHttpOpt.bLocalhostOnly = DM_FALSE;

  iRc = dm_link_init();
  if (DM_OK == iRc)
  {
    iRc = dm_http_config_set(&stHttpOpt);
  }
  if (DM_OK == iRc)
  {
    iRc = dm_ext_http_register();
  }
  if (DM_OK == iRc)
  {
    iRc = dm_http_route("/", dc__http_on_req, &stSrv);
  }
  if (DM_OK == iRc)
  {
    memset(&stUpOpt, 0, sizeof(stUpOpt));
    stUpOpt.u64MaxBodyBytes = (uint64)DC_HTTP_MAX_UPLOAD_BODY;
    stUpOpt.pfOnHead = dc__http_upload_head;
    stUpOpt.pfOnChunk = dc__http_upload_chunk;
    stUpOpt.pfOnEnd = dc__http_upload_end;
    stUpOpt.pvUser = &stSrv;
    iRc = dm_http_stream_route("/api/uploads", &stUpOpt);
  }
  if (DM_OK == iRc)
  {
    iRc = dm_link_listen(DM_LINK_PROTO_HTTP, "127.0.0.1", pstOpt->u16Port);
  }
  if (DM_OK != iRc)
  {
    dm_link_fini();
    (void)dm_run(pstLoop, DM_RUN_DEFAULT);
    (void)dm_ext_http_reset();
    dm_crypto_zero(stSrv.acToken, sizeof(stSrv.acToken));
    dc_sb_free(&stSrv.stTokPath);
    return dc_err_set(pstErr, DC_ERR_IO, "failed to bind 127.0.0.1:%u (%d)",
                      (unsigned int)pstOpt->u16Port, iRc);
  }
  if (0u == stSrv.u16Port)
  {
    stSrv.u16Port = dm_http_last_bound_port();
  }

  if (DC_ERR_OK != dc__http_write_token_file(&stSrv))
  {
    dm_link_fini();
    (void)dm_run(pstLoop, DM_RUN_DEFAULT);
    (void)dm_ext_http_reset();
    dm_crypto_zero(stSrv.acToken, sizeof(stSrv.acToken));
    dc_sb_free(&stSrv.stTokPath);
    return dc_err_set(pstErr, DC_ERR_IO, "failed to write token file: %s", stSrv.stTokPath.pcData);
  }

  (void)dm_signal_init(pstLoop, &stSrv.stSigInt);
  stSrv.stSigInt.data = &stSrv;
  (void)dm_signal_start(&stSrv.stSigInt, dc__http_sig_cb, SIGINT);
  (void)dm_signal_init(pstLoop, &stSrv.stSigTerm);
  stSrv.stSigTerm.data = &stSrv;
  (void)dm_signal_start(&stSrv.stSigTerm, dc__http_sig_cb, SIGTERM);
  if (DM_TRUE == pstOpt->bExitOnStdinEof)
  {
    if ((0 == dm_pipe_init(pstLoop, &stSrv.stStdin, 0)) && (0 == dm_pipe_open(&stSrv.stStdin, 0)))
    {
      stSrv.bWatchStdin = DM_TRUE;
      stSrv.stStdin.data = &stSrv;
      (void)dm_read_start((dm_stream_st *)&stSrv.stStdin, dc__http_stdin_alloc_cb,
                          dc__http_stdin_read);
    }
  }

  (void)printf("dao-code serve listening on http://127.0.0.1:%u\n", (unsigned int)stSrv.u16Port);
  (void)fflush(stdout);
  (void)dm_run(pstLoop, DM_RUN_DEFAULT);
  if (DM_FALSE == stSrv.bClosing)
  {
    dc__http_srv_stop(&stSrv);
    (void)dm_run(pstLoop, DM_RUN_DEFAULT);
  }
  (void)dm_ext_http_reset();
  {
    dm_fs_st stUnl;
    memset(&stUnl, 0, sizeof(stUnl));
    (void)dm_fs_unlink(NULL, &stUnl, stSrv.stTokPath.pcData, NULL);
    dm_fs_req_cleanup(&stUnl);
  }
  dm_crypto_zero(stSrv.acToken, sizeof(stSrv.acToken));
  dc_sb_free(&stSrv.stTokPath);
  return DC_ERR_OK;
}
