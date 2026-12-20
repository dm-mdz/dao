/**
 ******************************************************************************
 * @file    vid_http.c
 * @author  dao-video
 * @version 0.1.0
 * @brief   本地 127.0.0.1 HTTP API 壳（DM v3.5.3 dm_ext_http + dm_queue_work，
 *          0 停服 UAF、严格 Host/CORS/Token、严格 %XX 解码与 --projects-root 路径沙箱）。
 ******************************************************************************
 */

#include "dv_internal.h"

#include <dm.h>
#include <dm/http.h>
#include <dm/json.h>
#include <dm/mem.h>

#include <ctype.h>  /* tolower */
#include <signal.h> /* SIGINT / SIGTERM */
#include <stdio.h>  /* printf / fflush / snprintf */
#include <string.h> /* strcmp / strncmp / strlen / memcpy / memset / strchr / memchr */

#define DV__HTTP_MAX_HEADER_BYTES 16384u
#define DV__HTTP_MAX_BODY_BYTES (4u * 1024u * 1024u)
#define DV__HTTP_HEADER_TIMEOUT_MS 10000u
#define DV__HTTP_MAX_HOST_LEN 160u
#define DV__HTTP_MAX_ORIGIN_LEN 256u

/* ==========================================================================
 * 1. 口令文件管理（DAO_LOCAL_DIR -> LOCALAPPDATA/dao -> HOME/.dao-local）
 * ========================================================================== */

dv_err_code_et dv_http_token_path(dm_in uint16 u16Port, dm_out dv_sb_st *pstOut)
{
  dv_sb_st stDir;
  char acName[64];
  dv_err_code_et eRc = DV_ERR_OK;

  if ((0u == u16Port) || (NULL == pstOut))
  {
    return DV_ERR_ARGS;
  }
  dv_sb_init(&stDir);
  eRc = dv_plat_local_dir(&stDir);
  if (DV_ERR_OK == eRc)
  {
    (void)snprintf(acName, sizeof(acName), "serve-video-%u.json", (unsigned int)u16Port);
    eRc = dv_plat_path_join(pstOut, stDir.pcData, acName);
  }
  dv_sb_free(&stDir);
  return eRc;
}

dv_err_code_et dv_http_token_read(dm_in uint16 u16Port, dm_out dv_sb_st *pstTokOut,
                                  dm_out dv_error_st *pstErr)
{
  dv_sb_st stPath;
  char *pcRaw = NULL;
  size_t uRawLen = 0u;
  const char *pcSrc = NULL;
  size_t uSrcLen = 0u;
  dm_json_doc_t *pstDoc = NULL;
  const char *pcTok = NULL;
  int iErr = DM_OK;
  dv_err_code_et eRc = DV_ERR_OK;

  dv_err_clear(pstErr);
  if (NULL == pstTokOut)
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "output token buffer is NULL");
  }
  dv_sb_clear(pstTokOut);
  dv_sb_init(&stPath);
  eRc = dv_http_token_path(u16Port, &stPath);
  if (DV_ERR_OK != eRc)
  {
    dv_sb_free(&stPath);
    return dv_err_set(pstErr, DV_ERR_IO, "failed to resolve token path");
  }
  eRc = dv_plat_read_file(stPath.pcData, 65536u, &pcRaw, &uRawLen, pstErr);
  dv_sb_free(&stPath);
  if (DV_ERR_OK != eRc)
  {
    return eRc;
  }
  pcSrc = pcRaw;
  uSrcLen = uRawLen;
  if ((uSrcLen >= 3u) && (0xEFu == (unsigned char)pcSrc[0]) && (0xBBu == (unsigned char)pcSrc[1]) &&
      (0xBFu == (unsigned char)pcSrc[2]))
  {
    pcSrc += 3u;
    uSrcLen -= 3u;
  }
  pstDoc = dm_json_read_sensitive(pcSrc, uSrcLen, 65536u, &iErr);
  dm_mem_zeroize(pcRaw, uRawLen);
  dv_plat_free_file_buf(pcRaw);
  if (NULL == pstDoc)
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "failed to parse token file");
  }
  pcTok = dm_json_str(dm_json_doc_root(pstDoc), "/token", NULL);
  if ((NULL == pcTok) || ('\0' == pcTok[0]))
  {
    dm_json_doc_free(pstDoc);
    return dv_err_set(pstErr, DV_ERR_IO, "token file missing token field");
  }
  eRc = dv_sb_append(pstTokOut, pcTok);
  dm_json_doc_free(pstDoc);
  return eRc;
}

static dv_err_code_et dv__http_gen_token(dm_out char acHex[65])
{
  static const char s_acHex[17] = "0123456789abcdef";
  uint8 au8Raw[32];
  size_t uI = 0u;

  if (DV_ERR_OK != dv_plat_random_bytes(au8Raw, sizeof(au8Raw)))
  {
    dm_mem_zeroize(au8Raw, sizeof(au8Raw));
    return DV_ERR_IO;
  }
  for (uI = 0u; uI < sizeof(au8Raw); uI++)
  {
    acHex[uI * 2u] = s_acHex[(au8Raw[uI] >> 4u) & 0x0Fu];
    acHex[(uI * 2u) + 1u] = s_acHex[au8Raw[uI] & 0x0Fu];
  }
  acHex[64] = '\0';
  dm_mem_zeroize(au8Raw, sizeof(au8Raw));
  return DV_ERR_OK;
}

static bool_t dv__ct_eq(dm_in const char *pcA, dm_in const char *pcB)
{
  size_t uLa = 0u;
  size_t uLb = 0u;
  size_t uI = 0u;
  unsigned char ucDiff = 0u;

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
  for (uI = 0u; uI < uLa; uI++)
  {
    ucDiff |= (unsigned char)((unsigned char)pcA[uI] ^ (unsigned char)pcB[uI]);
  }
  return (0u == ucDiff) ? DM_TRUE : DM_FALSE;
}

/* ==========================================================================
 * 2. 安全校验（Host/CORS/严格 %XX 解码/--projects-root 沙箱）
 * ========================================================================== */

static bool_t dv__ascii_ieq_n(dm_in const char *pcA, dm_in const char *pcB, dm_in size_t uLen)
{
  size_t uI = 0u;

  for (uI = 0u; uI < uLen; uI++)
  {
    if (tolower((unsigned char)pcA[uI]) != tolower((unsigned char)pcB[uI]))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dv__http_port_valid(dm_in const char *pcPort)
{
  size_t uLen = 0u;
  size_t uI = 0u;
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
  for (uI = 0u; uI < uLen; uI++)
  {
    if ((pcPort[uI] < '0') || (pcPort[uI] > '9'))
    {
      return DM_FALSE;
    }
    uVal = (uVal * 10u) + (unsigned int)(pcPort[uI] - '0');
  }
  return ((uVal >= 1u) && (uVal <= 65535u)) ? DM_TRUE : DM_FALSE;
}

static bool_t dv__http_host_allowed(dm_in const char *pcHost)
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
    return (':' == pcEnd[1]) ? dv__http_port_valid(pcEnd + 2) : DM_FALSE;
  }
  pcColon = strchr(pcHost, ':');
  uNameLen = (NULL != pcColon) ? (size_t)(pcColon - pcHost) : strlen(pcHost);
  if ((9u == uNameLen) && ((0 == strncmp(pcHost, "127.0.0.1", 9u)) ||
                           (DM_TRUE == dv__ascii_ieq_n(pcHost, "localhost", 9u))))
  {
    bNameOk = DM_TRUE;
  }
  if (DM_FALSE == bNameOk)
  {
    return DM_FALSE;
  }
  return (NULL != pcColon) ? dv__http_port_valid(pcColon + 1) : DM_TRUE;
}

static bool_t dv__http_origin_allowed(dm_in const char *pcOrigin)
{
  const char *pcRest = NULL;

  if ((NULL == pcOrigin) || ('\0' == pcOrigin[0]))
  {
    return DM_FALSE;
  }
  if ((0 == strcmp(pcOrigin, "null")) || (0 == strcmp(pcOrigin, "tauri://localhost")) ||
      (0 == strcmp(pcOrigin, "https://tauri.localhost")) ||
      (0 == strcmp(pcOrigin, "http://tauri.localhost")))
  {
    return DM_TRUE;
  }
  if (0 != strncmp(pcOrigin, "http://", 7u))
  {
    return DM_FALSE;
  }
  pcRest = pcOrigin + 7u;
  if ((NULL != strchr(pcRest, '/')) || (NULL != strchr(pcRest, ' ')))
  {
    return DM_FALSE;
  }
  return dv__http_host_allowed(pcRest);
}

static int dv__hex_digit(dm_in char cCh)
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

static bool_t dv__url_decode_strict(dm_in const char *pcIn, dm_in size_t uLen,
                                    dm_out dv_sb_st *pstOut)
{
  size_t uI = 0u;

  dv_sb_clear(pstOut);
  while (uI < uLen)
  {
    if ('%' == pcIn[uI])
    {
      int iHi = 0;
      int iLo = 0;
      unsigned char ucB = 0u;
      if ((uI + 2u) >= uLen)
      {
        return DM_FALSE;
      }
      iHi = dv__hex_digit(pcIn[uI + 1u]);
      iLo = dv__hex_digit(pcIn[uI + 2u]);
      if ((iHi < 0) || (iLo < 0))
      {
        return DM_FALSE;
      }
      ucB = (unsigned char)((iHi << 4) | iLo);
      if (0u == ucB)
      {
        return DM_FALSE; /* 强拒 %00 空字节注入 */
      }
      (void)dv_sb_append_ch(pstOut, (char)ucB);
      uI += 3u;
    }
    else if ('+' == pcIn[uI])
    {
      (void)dv_sb_append_ch(pstOut, ' ');
      uI++;
    }
    else
    {
      if ('\0' == pcIn[uI])
      {
        return DM_FALSE;
      }
      (void)dv_sb_append_ch(pstOut, pcIn[uI]);
      uI++;
    }
  }
  return DM_TRUE;
}

static bool_t dv__http_has_dotdot(dm_in const char *pcPath)
{
  const char *pcP = pcPath;

  if (NULL == pcPath)
  {
    return DM_TRUE;
  }
  while ('\0' != *pcP)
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

static dv_err_code_et dv__http_check_sandbox_one(dm_in const char *pcPath,
                                                 dm_in const char *pcRootCanon,
                                                 dm_out dv_sb_st *pstRewriteOut,
                                                 dm_out dv_error_st *pstErr)
{
  dv_sb_st stCanon;
  dv_sb_st stProbe;
  dv_sb_st stResolved;
  bool_t bOk = DM_FALSE;
  size_t uDepth = 0u;

  if (NULL != pstRewriteOut)
  {
    dv_sb_clear(pstRewriteOut);
  }
  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return DV_ERR_OK;
  }
  if (DM_TRUE == dv__http_has_dotdot(pcPath))
  {
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "path traversal '..' rejected: %s", pcPath);
  }
  if ((NULL == pcRootCanon) || ('\0' == pcRootCanon[0]))
  {
    return DV_ERR_OK;
  }
  dv_sb_init(&stCanon);
  dv_sb_init(&stProbe);
  dv_sb_init(&stResolved);
  if (DM_TRUE == dv_plat_path_is_abs(pcPath))
  {
    (void)dv_sb_append(&stProbe, pcPath);
  }
  else
  {
    (void)dv_plat_path_join(&stProbe, pcRootCanon, pcPath);
    /* W5C-02(c)：记录相对路径基于 pcRootCanon 的绑定路径，回写 pstArgs 消除与 CWD 分裂 */
    (void)dv_sb_append(&stResolved, stProbe.pcData);
  }
  /* 若目标尚不存在，向上追溯最近真实存在的祖先目录再 realpath 校验，防 404 越界探测 */
  for (uDepth = 0u; (uDepth < 16u) && (stProbe.uLen > 0u); uDepth++)
  {
    if (DV_ERR_OK == dv_plat_realpath(stProbe.pcData, &stCanon))
    {
      bOk = dv_plat_path_inside_dir(pcRootCanon, stCanon.pcData);
      if ((DM_TRUE == bOk) && (0u == uDepth))
      {
        dv_sb_clear(&stResolved);
        (void)dv_sb_append(&stResolved, stCanon.pcData);
      }
      break;
    }
    {
      dv_sb_st stPar;
      dv_sb_init(&stPar);
      if ((DV_ERR_OK != dv_plat_path_parent(stProbe.pcData, &stPar)) ||
          (0 == strcmp(stPar.pcData, stProbe.pcData)))
      {
        dv_sb_free(&stPar);
        break;
      }
      dv_sb_clear(&stProbe);
      (void)dv_sb_append(&stProbe, stPar.pcData);
      dv_sb_free(&stPar);
    }
  }
  if ((DM_TRUE == bOk) && (NULL != pstRewriteOut) && (stResolved.uLen > 0u))
  {
    (void)dv_sb_append(pstRewriteOut, stResolved.pcData);
  }
  dv_sb_free(&stCanon);
  dv_sb_free(&stProbe);
  dv_sb_free(&stResolved);
  if (DM_FALSE == bOk)
  {
    return dv_err_set(pstErr, DV_ERR_FORBIDDEN, "path escapes --projects-root sandbox: %s", pcPath);
  }
  return DV_ERR_OK;
}

static dv_err_code_et dv__http_enforce_args_sandbox(dm_in const char *pcAction,
                                                    dm_in const char *pcRootCanon,
                                                    dm_io dv_json_st *pstArgs,
                                                    dm_out dv_error_st *pstErr)
{
  /* W5C-02(a)：覆盖全部路径键及别名键（含 handoff/ledger 别名 "path"） */
  static const char *const s_apcPathKeys[17] = {
      "project", "edl",  "target",   "tts_lines",  "subtitle",     "images_dir",
      "handoff", "path", "base_dir", "ledger",     "release_pack", "blacklist",
      "media",   "cwd",  "board",    "report_out", "action_index"};
  const char *pcScript = dv_jget_str(pstArgs, "script");
  dv_json_st *pstOutFiles = dv_json_obj_get_mut(pstArgs, "output_files");
  dv_sb_st stRewrite;
  size_t uI = 0u;
  dv_err_code_et eRc = DV_ERR_OK;

  dv_sb_init(&stRewrite);
  for (uI = 0u; uI < 17u; uI++)
  {
    const char *pcVal = dv_jget_str(pstArgs, s_apcPathKeys[uI]);
    if (NULL != pcVal)
    {
      eRc = dv__http_check_sandbox_one(pcVal, pcRootCanon, &stRewrite, pstErr);
      if (DV_ERR_OK != eRc)
      {
        dv_sb_free(&stRewrite);
        return eRc;
      }
      if (stRewrite.uLen > 0u)
      {
        dv_jset_str(pstArgs, s_apcPathKeys[uI], stRewrite.pcData);
      }
    }
  }
  /* external 的 script 由 vid_spawn 的 scripts_roots 沙箱校验；非 external 动作的 script
   * 按项目沙箱校验 */
  if ((NULL != pcScript) && (0 != strcmp(pcAction, "external")))
  {
    eRc = dv__http_check_sandbox_one(pcScript, pcRootCanon, &stRewrite, pstErr);
    if (DV_ERR_OK != eRc)
    {
      dv_sb_free(&stRewrite);
      return eRc;
    }
    if (stRewrite.uLen > 0u)
    {
      dv_jset_str(pstArgs, "script", stRewrite.pcData);
    }
  }
  if ((NULL != pstOutFiles) && (DV_JSON_ARR == pstOutFiles->eType))
  {
    for (uI = 0u; uI < pstOutFiles->u.stArr.uLen; uI++)
    {
      dv_json_st *pstIt = pstOutFiles->u.stArr.ppstItems[uI];
      if ((NULL != pstIt) && (DV_JSON_STR == pstIt->eType))
      {
        eRc = dv__http_check_sandbox_one(pstIt->u.pcStr, pcRootCanon, &stRewrite, pstErr);
        if (DV_ERR_OK != eRc)
        {
          dv_sb_free(&stRewrite);
          return eRc;
        }
        if (stRewrite.uLen > 0u)
        {
          dv_mem_free(pstIt->u.pcStr);
          pstIt->u.pcStr = dv_strndup(stRewrite.pcData, stRewrite.uLen, DV_MEM_TAG_JSON);
          pstIt->uStrLen = stRewrite.uLen;
        }
      }
    }
  }
  dv_sb_free(&stRewrite);
  return DV_ERR_OK;
}

static int dv__err_to_http(dm_in dv_err_code_et eCode)
{
  switch (eCode)
  {
  case DV_ERR_OK:
    return 200;
  case DV_ERR_ARGS:
    return 400;
  case DV_ERR_AUTH:
    return 401;
  case DV_ERR_FORBIDDEN:
    return 403;
  case DV_ERR_NOT_FOUND:
    return 404;
  case DV_ERR_GATE_FAIL:
    return 422;
  default:
    return 500;
  }
}

/* ==========================================================================
 * 3. HTTP 服务器（DM v3.5.3 dm_ext_http + dm_queue_work）
 * ========================================================================== */

typedef struct dv__http_srv
{
  dm_signal_st stSigInt;
  dm_signal_st stSigTerm;
  dm_pipe_st stStdin;
  dv_sb_st stProjRootCanon;
  const dv_sv_st *pstScriptsRoots;
  uint16 u16Port;
  char acToken[65];
  dv_sb_st stTokPath;
  bool_t bHasSig;
  bool_t bWatchStdin;
  bool_t bStopping;
} dv__http_srv_st;

typedef struct dv__http_job
{
  dm_work_st stWork;
  const dv__http_srv_st *pstSrv;
  dm_conn_id_t u64ConnID;
  char acMethod[16];
  char *pcPath;
  char *pcQuery;
  char acOrigin[256];
  char acActor[128];
  char *pcBody;
  size_t uBodyLen;
  int iStatus;
  dv_sb_st stRespBody;
} dv__http_job_st;

static void dv__http_job_free(dm_io dv__http_job_st *pstJob)
{
  if (NULL == pstJob)
  {
    return;
  }
  dv_mem_free(pstJob->pcPath);
  dv_mem_free(pstJob->pcQuery);
  dv_mem_free(pstJob->pcBody);
  dv_sb_free(&pstJob->stRespBody);
  dv_mem_free(pstJob);
  return;
}

static void dv__http_send_reply(dm_in dm_conn_id_t u64ConnID, dm_in const char *pcOrigin,
                                dm_in int iStatus, dm_in const char *pcBody, dm_in size_t uBodyLen)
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
  if ((NULL != pcOrigin) && (DM_TRUE == dv__http_origin_allowed(pcOrigin)))
  {
    astHdrs[u32HdrCnt].pcName = "Access-Control-Allow-Origin";
    astHdrs[u32HdrCnt].pcValue = pcOrigin;
    u32HdrCnt++;
    astHdrs[u32HdrCnt].pcName = "Vary";
    astHdrs[u32HdrCnt].pcValue = "Origin";
    u32HdrCnt++;
    astHdrs[u32HdrCnt].pcName = "Access-Control-Allow-Headers";
    astHdrs[u32HdrCnt].pcValue = "Content-Type, X-Dao-Token, X-Dao-Actor";
    u32HdrCnt++;
    astHdrs[u32HdrCnt].pcName = "Access-Control-Allow-Methods";
    astHdrs[u32HdrCnt].pcValue = "GET, POST, OPTIONS";
    u32HdrCnt++;
  }
  memset(&stResp, 0, sizeof(stResp));
  stResp.iStatus = iStatus;
  stResp.pcContentType = "application/json; charset=utf-8";
  stResp.pastExtraHdrs = astHdrs;
  stResp.u32ExtraHdrCount = u32HdrCnt;
  stResp.pvBody = ((NULL != pcBody) && (uBodyLen > 0u)) ? pcBody : NULL;
  stResp.u32BodyLen = (uint32)uBodyLen;
  stResp.bForceClose = DM_TRUE;
  (void)dm_http_reply_ex(u64ConnID, &stResp);
  return;
}

static void dv__http_send_err(dm_in dm_conn_id_t u64ConnID, dm_in const char *pcOrigin,
                              dm_in int iStatus, dm_in const char *pcCode, dm_in const char *pcMsg)
{
  dv_json_st *pstObj = dv_json_new_obj();
  dv_sb_st stBody;
  const char *pcOut = "{\"ok\":false}";
  size_t uOutLen = 12u;

  dv_sb_init(&stBody);
  if (NULL != pstObj)
  {
    dv_jset_bool(pstObj, "ok", DM_FALSE);
    dv_jset_str(pstObj, "code", pcCode);
    dv_jset_str(pstObj, "message", pcMsg);
    if ((DV_ERR_OK == dv_json_serialize(pstObj, &stBody)) && (NULL != stBody.pcData))
    {
      pcOut = stBody.pcData;
      uOutLen = stBody.uLen;
    }
    dv_json_free(pstObj);
  }
  dv__http_send_reply(u64ConnID, pcOrigin, iStatus, pcOut, uOutLen);
  dv_sb_free(&stBody);
  return;
}

static bool_t dv__http_parse_query_into(dm_in const char *pcQuery, dm_io dv_json_st *pstArgs)
{
  const char *pcCur = pcQuery;
  dv_sb_st stKey;
  dv_sb_st stVal;

  dv_sb_init(&stKey);
  dv_sb_init(&stVal);
  while ((NULL != pcCur) && ('\0' != *pcCur))
  {
    const char *pcAmp = strchr(pcCur, '&');
    size_t uSegLen = (NULL != pcAmp) ? (size_t)(pcAmp - pcCur) : strlen(pcCur);
    const char *pcEq = (const char *)memchr(pcCur, '=', uSegLen);
    if (uSegLen > 0u)
    {
      size_t uKLen = (NULL != pcEq) ? (size_t)(pcEq - pcCur) : uSegLen;
      size_t uVLen = (NULL != pcEq) ? (uSegLen - uKLen - 1u) : 0u;
      if ((DM_FALSE == dv__url_decode_strict(pcCur, uKLen, &stKey)) ||
          ((NULL != pcEq) && (DM_FALSE == dv__url_decode_strict(pcEq + 1, uVLen, &stVal))))
      {
        dv_sb_free(&stKey);
        dv_sb_free(&stVal);
        return DM_FALSE;
      }
      if (stKey.uLen > 0u)
      {
        dv_jset_str(pstArgs, stKey.pcData,
                    (NULL != pcEq && NULL != stVal.pcData) ? stVal.pcData : "");
      }
    }
    pcCur = (NULL != pcAmp) ? (pcAmp + 1) : NULL;
  }
  dv_sb_free(&stKey);
  dv_sb_free(&stVal);
  return DM_TRUE;
}

static const char *dv__http_match_route(dm_in const char *pcMethod, dm_in const char *pcPath)
{
  if (0 == strcmp(pcMethod, "GET"))
  {
    return (0 == strcmp(pcPath, "/api/reports")) ? "reports" : NULL;
  }
  if (0 != strcmp(pcMethod, "POST"))
  {
    return NULL;
  }
  if (0 == strcmp(pcPath, "/api/gate"))
  {
    return "gate";
  }
  if (0 == strcmp(pcPath, "/api/aroll"))
  {
    return "aroll";
  }
  if (0 == strcmp(pcPath, "/api/blacklist"))
  {
    return "blacklist";
  }
  if ((0 == strcmp(pcPath, "/api/sub-diff")) || (0 == strcmp(pcPath, "/api/sub_diff")))
  {
    return "sub_diff";
  }
  if (0 == strcmp(pcPath, "/api/handoff"))
  {
    return "handoff";
  }
  if (0 == strcmp(pcPath, "/api/ledger"))
  {
    return "ledger";
  }
  if (0 == strcmp(pcPath, "/api/external"))
  {
    return "external";
  }
  return NULL;
}

static void dv__http_inject_srv_policy(dm_in const dv__http_srv_st *pstSrv,
                                       dm_io dv_json_st *pstArgs)
{
  size_t uI = 0u;

  /* W5C-01：无条件先剥离客户端传入的 scripts_roots/scripts_root/projects_root，彻底阻断远程注入 */
  (void)dv_json_obj_del(pstArgs, "scripts_roots");
  (void)dv_json_obj_del(pstArgs, "scripts_root");
  (void)dv_json_obj_del(pstArgs, "projects_root");
  if ((NULL != pstSrv->stProjRootCanon.pcData) && (pstSrv->stProjRootCanon.uLen > 0u))
  {
    dv_jset_str(pstArgs, "projects_root", pstSrv->stProjRootCanon.pcData);
  }
  if ((NULL != pstSrv->pstScriptsRoots) && (pstSrv->pstScriptsRoots->uLen > 0u))
  {
    dv_json_st *pstArr = dv_json_new_arr();
    for (uI = 0u; uI < pstSrv->pstScriptsRoots->uLen; uI++)
    {
      (void)dv_json_arr_push(pstArr, dv_json_new_str(pstSrv->pstScriptsRoots->ppcItems[uI]));
    }
    (void)dv_json_obj_set(pstArgs, "scripts_roots", pstArr);
  }
  return;
}

static void dv__http_work_cb(dm_io dm_work_st *pstReq)
{
  dv__http_job_st *pstJob = (dv__http_job_st *)pstReq->data;
  const char *pcPath = (NULL != pstJob->pcPath) ? pstJob->pcPath : "";
  const char *pcAction = dv__http_match_route(pstJob->acMethod, pcPath);
  dv_json_st *pstArgs = NULL;
  dv_sb_st stArgsJson;
  dv_sb_st stOutJson;
  dv_error_st stErr;
  dv_err_code_et eRc = DV_ERR_OK;

  dv_sb_init(&stArgsJson);
  dv_sb_init(&stOutJson);
  dv_err_clear(&stErr);
  if (NULL == pcAction)
  {
    eRc = dv_err_set(&stErr, DV_ERR_NOT_FOUND, "route not found: %s %s", pstJob->acMethod, pcPath);
  }
  else if ((NULL != pstJob->pcBody) && (pstJob->uBodyLen > 0u))
  {
    eRc = dv_json_parse(pstJob->pcBody, &pstArgs, &stErr);
    if ((DV_ERR_OK == eRc) && ((NULL == pstArgs) || (DV_JSON_OBJ != pstArgs->eType)))
    {
      eRc = dv_err_set(&stErr, DV_ERR_ARGS, "request body must be a JSON object");
    }
  }
  else
  {
    pstArgs = dv_json_new_obj();
  }
  if ((DV_ERR_OK == eRc) && (NULL != pstJob->pcQuery) && ('\0' != pstJob->pcQuery[0]) &&
      (DM_FALSE == dv__http_parse_query_into(pstJob->pcQuery, pstArgs)))
  {
    eRc = dv_err_set(&stErr, DV_ERR_ARGS, "malformed percent-encoding or NUL in query");
  }
  if (DV_ERR_OK == eRc)
  {
    eRc = dv__http_enforce_args_sandbox(pcAction, pstJob->pstSrv->stProjRootCanon.pcData, pstArgs,
                                        &stErr);
  }
  if (DV_ERR_OK == eRc)
  {
    dv_call_req_st stCall;
    dv__http_inject_srv_policy(pstJob->pstSrv, pstArgs);
    (void)dv_json_serialize(pstArgs, &stArgsJson);
    memset(&stCall, 0, sizeof(stCall));
    stCall.pcAction = pcAction;
    stCall.pcActorId = ('\0' != pstJob->acActor[0]) ? pstJob->acActor : "http-client";
    stCall.pcArgsJson = stArgsJson.pcData;
    eRc = dv_call(&stCall, &stOutJson, &stErr);
  }
  dv_json_free(pstArgs);
  dv_sb_free(&stArgsJson);

  pstJob->iStatus = dv__err_to_http(eRc);
  dv_sb_clear(&pstJob->stRespBody);
  if (DV_ERR_OK == eRc)
  {
    (void)dv_sb_append(&pstJob->stRespBody, "{\"ok\":true,\"result\":");
    (void)dv_sb_append(&pstJob->stRespBody, (stOutJson.uLen > 0u) ? stOutJson.pcData : "{}");
    (void)dv_sb_append_ch(&pstJob->stRespBody, '}');
  }
  else if ((DV_ERR_GATE_FAIL == eRc) && (stOutJson.uLen > 0u))
  {
    (void)dv_sb_append(&pstJob->stRespBody, "{\"ok\":false,\"code\":\"gate_fail\",\"result\":");
    (void)dv_sb_append(&pstJob->stRespBody, stOutJson.pcData);
    (void)dv_sb_append_ch(&pstJob->stRespBody, '}');
  }
  else
  {
    dv_json_st *pstErrObj = dv_json_new_obj();
    if (NULL != pstErrObj)
    {
      dv_jset_bool(pstErrObj, "ok", DM_FALSE);
      dv_jset_str(pstErrObj, "code", stErr.acCode);
      dv_jset_str(pstErrObj, "message", stErr.acMessage);
      (void)dv_json_serialize(pstErrObj, &pstJob->stRespBody);
      dv_json_free(pstErrObj);
    }
  }
  dv_sb_free(&stOutJson);
  return;
}

static void dv__http_after_work_cb(dm_io dm_work_st *pstReq, dm_in int iStatus)
{
  dv__http_job_st *pstJob = (dv__http_job_st *)pstReq->data;

  if (NULL == pstJob)
  {
    return;
  }
  if (0 != iStatus)
  {
    dv__http_send_err(pstJob->u64ConnID, pstJob->acOrigin, 500, "io", "worker execution failed");
  }
  else
  {
    dv__http_send_reply(pstJob->u64ConnID, pstJob->acOrigin, pstJob->iStatus,
                        pstJob->stRespBody.pcData, pstJob->stRespBody.uLen);
  }
  dv__http_job_free(pstJob);
  return;
}

static void dv__on_http_req(dm_in const dm_http_req_st *pstReq, dm_io void *pvUser)
{
  dv__http_srv_st *pstSrv = (dv__http_srv_st *)pvUser;
  const char *pcMethod = ((NULL != pstReq) && (NULL != pstReq->pcMethod)) ? pstReq->pcMethod : "";
  const char *pcPath = ((NULL != pstReq) && (NULL != pstReq->pcPath)) ? pstReq->pcPath : "";
  const char *pcHost = NULL;
  const char *pcOrigin = NULL;
  const char *pcTok = NULL;
  const char *pcActor = NULL;
  dv__http_job_st *pstJob = NULL;

  if ((NULL == pstReq) || (NULL == pstSrv) || (DM_TRUE == pstSrv->bStopping))
  {
    return;
  }
  pcHost = dm_http_req_header_get(pstReq, "Host");
  pcOrigin = pstReq->pcOrigin;
  if ((NULL != pcHost) && (strlen(pcHost) >= DV__HTTP_MAX_HOST_LEN))
  {
    dv__http_send_err(pstReq->u64ConnID, NULL, 431, "args", "Host header too large");
    return;
  }
  if ((NULL != pcOrigin) && (strlen(pcOrigin) >= DV__HTTP_MAX_ORIGIN_LEN))
  {
    dv__http_send_err(pstReq->u64ConnID, NULL, 431, "args", "Origin header too large");
    return;
  }
  if (DM_FALSE == dv__http_host_allowed(pcHost))
  {
    dv__http_send_err(pstReq->u64ConnID, pcOrigin, 403, "forbidden",
                      "Host header rejected (loopback only)");
    return;
  }
  if (0 == strcmp(pcMethod, "OPTIONS"))
  {
    if (DM_FALSE == dv__http_origin_allowed(pcOrigin))
    {
      dv__http_send_err(pstReq->u64ConnID, NULL, 403, "forbidden", "CORS Origin rejected");
      return;
    }
    dv__http_send_reply(pstReq->u64ConnID, pcOrigin, 204, NULL, 0u);
    return;
  }
  if ((0 == strcmp(pcMethod, "GET")) && (0 == strcmp(pcPath, "/api/health")))
  {
    char acHealth[256];
    int iN = snprintf(acHealth, sizeof(acHealth),
                      "{\"ok\":true,\"service\":\"dao-video\",\"version\":\"%s\",\"port\":%u}",
                      DV_VERSION_STR, (unsigned int)pstSrv->u16Port);
    dv__http_send_reply(pstReq->u64ConnID, pcOrigin, 200, acHealth,
                        (iN > 0) ? (size_t)iN : 0u);
    return;
  }
  pcTok = dm_http_req_header_get(pstReq, "X-Dao-Token");
  if (DM_FALSE == dv__ct_eq(pcTok, pstSrv->acToken))
  {
    dv__http_send_err(pstReq->u64ConnID, pcOrigin, 401, "auth", "invalid or missing X-Dao-Token");
    return;
  }

  pstJob = (dv__http_job_st *)dv_mem_calloc(1u, sizeof(dv__http_job_st), DV_MEM_TAG_HTTP);
  if (NULL == pstJob)
  {
    dv__http_send_err(pstReq->u64ConnID, pcOrigin, 500, "io", "out of memory");
    return;
  }
  dv_sb_init(&pstJob->stRespBody);
  pstJob->pstSrv = pstSrv;
  pstJob->u64ConnID = pstReq->u64ConnID;
  (void)snprintf(pstJob->acMethod, sizeof(pstJob->acMethod), "%s", pcMethod);
  pstJob->pcPath = dv_strdup(pcPath, DV_MEM_TAG_HTTP);
  if (NULL == pstJob->pcPath)
  {
    dv__http_job_free(pstJob);
    dv__http_send_err(pstReq->u64ConnID, pcOrigin, 500, "io", "out of memory");
    return;
  }
  if ((NULL != pstReq->pcQuery) && ('\0' != pstReq->pcQuery[0]))
  {
    pstJob->pcQuery = dv_strdup(pstReq->pcQuery, DV_MEM_TAG_HTTP);
    if (NULL == pstJob->pcQuery)
    {
      dv__http_job_free(pstJob);
      dv__http_send_err(pstReq->u64ConnID, pcOrigin, 500, "io", "out of memory");
      return;
    }
  }
  if (NULL != pcOrigin)
  {
    (void)snprintf(pstJob->acOrigin, sizeof(pstJob->acOrigin), "%s", pcOrigin);
  }
  pcActor = dm_http_req_header_get(pstReq, "X-Dao-Actor");
  if (NULL != pcActor)
  {
    (void)snprintf(pstJob->acActor, sizeof(pstJob->acActor), "%s", pcActor);
  }
  if ((NULL != pstReq->pu8Body) && (pstReq->u32BodyLen > 0u))
  {
    pstJob->pcBody =
        dv_strndup((const char *)pstReq->pu8Body, (size_t)pstReq->u32BodyLen, DV_MEM_TAG_HTTP);
    if (NULL == pstJob->pcBody)
    {
      dv__http_job_free(pstJob);
      dv__http_send_err(pstReq->u64ConnID, pcOrigin, 500, "io", "out of memory");
      return;
    }
    pstJob->uBodyLen = (size_t)pstReq->u32BodyLen;
  }

  pstJob->stWork.data = pstJob;
  if (0 !=
      dm_queue_work(dm_default_loop(), &pstJob->stWork, dv__http_work_cb, dv__http_after_work_cb))
  {
    dv__http_job_free(pstJob);
    dv__http_send_err(pstReq->u64ConnID, pcOrigin, 500, "io", "failed to schedule worker");
  }
  return;
}

static void dv__http_stdin_alloc_cb(dm_io dm_handle_st *pstH, dm_in size_t uSug,
                                    dm_out dm_buf_st *pstBuf)
{
  size_t uSz = (uSug > 4096u) ? 4096u : ((0u == uSug) ? 256u : uSug);
  char *pcP = (char *)dv_mem_alloc(uSz, DV_MEM_TAG_HTTP);

  (void)pstH;
  *pstBuf = dm_buf_init(pcP, (NULL != pcP) ? (unsigned int)uSz : 0u);
  return;
}

static void dv__http_srv_stop(dm_io dv__http_srv_st *pstSrv)
{
  if ((NULL == pstSrv) || (DM_TRUE == pstSrv->bStopping))
  {
    return;
  }
  pstSrv->bStopping = DM_TRUE;
  if (DM_TRUE == pstSrv->bHasSig)
  {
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
  }
  if ((DM_TRUE == pstSrv->bWatchStdin) && (0 == dm_is_closing((dm_handle_st *)&pstSrv->stStdin)))
  {
    (void)dm_read_stop((dm_stream_st *)&pstSrv->stStdin);
    dm_close((dm_handle_st *)&pstSrv->stStdin, NULL);
  }
  dm_link_fini();
  return;
}

static void dv__http_sig_cb(dm_io dm_signal_st *pstSig, dm_in int iSigNum)
{
  (void)iSigNum;
  dv__http_srv_stop((dv__http_srv_st *)pstSig->data);
  return;
}

static void dv__http_stdin_read(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                                dm_in const dm_buf_st *pstBuf)
{
  dv_mem_free(pstBuf->base);
  if (iNread < 0)
  {
    dv__http_srv_stop((dv__http_srv_st *)pstS->data);
  }
  return;
}

static dv_err_code_et dv__http_write_tok_file(dm_in const dv__http_srv_st *pstSrv,
                                              dm_out dv_error_st *pstErr)
{
  dm_json_mut_doc_t *pstMut = dm_json_mut_new(DM_TRUE);
  dm_json_mut_val_t *pstRoot = NULL;
  char *pcJson = NULL;
  size_t uJsonLen = 0u;
  dv_err_code_et eRc = DV_ERR_OK;

  if (NULL == pstMut)
  {
    return dv_err_set(pstErr, DV_ERR_IO, "out of memory serializing token file");
  }
  pstRoot = dm_json_mut_obj(pstMut);
  if ((NULL == pstRoot) ||
      (DM_FALSE == dm_json_mut_obj_add_str(pstMut, pstRoot, "token", pstSrv->acToken)) ||
      (DM_FALSE == dm_json_mut_obj_add_int(pstMut, pstRoot, "port", (int64)pstSrv->u16Port)) ||
      ((pstSrv->stProjRootCanon.uLen > 0u) &&
       (DM_FALSE == dm_json_mut_obj_add_str(pstMut, pstRoot, "projects_root",
                                            pstSrv->stProjRootCanon.pcData))))
  {
    dm_json_mut_free(pstMut);
    return dv_err_set(pstErr, DV_ERR_IO, "failed to construct token json");
  }
  dm_json_mut_set_root(pstMut, pstRoot);
  pcJson = dm_json_write_sensitive(pstMut, &uJsonLen);
  dm_json_mut_free(pstMut);
  if (NULL == pcJson)
  {
    return dv_err_set(pstErr, DV_ERR_IO, "failed to serialize sensitive token json");
  }
  eRc = dv_plat_write_secret_0600(pstSrv->stTokPath.pcData, pcJson, uJsonLen, pstErr);
  dm_json_free_sensitive(pcJson);
  return eRc;
}

static void dv__http_srv_cleanup_fail(dm_io dv__http_srv_st *pstSrv, dm_in bool_t bDrainHttp)
{
  if (DM_TRUE == bDrainHttp)
  {
    dm_link_fini();
    (void)dm_run(dm_default_loop(), DM_RUN_DEFAULT);
    (void)dm_ext_http_reset();
  }
  dm_mem_zeroize(pstSrv->acToken, sizeof(pstSrv->acToken));
  dv_sb_free(&pstSrv->stTokPath);
  dv_sb_free(&pstSrv->stProjRootCanon);
  return;
}

dv_err_code_et dv_http_serve_run(dm_in const dv_http_opt_st *pstOpt, dm_out dv_error_st *pstErr)
{
  dv__http_srv_st stSrv;
  dm_http_opt_st stHttpOpt;
  char acEnvRoot[512];
  const char *pcProjRoot = NULL;
  dv_err_code_et eRc = DV_ERR_OK;

  dv_mem_init();
  dv_err_clear(pstErr);
  if ((NULL == pstOpt) || (0u == pstOpt->u16Port))
  {
    return dv_err_set(pstErr, DV_ERR_ARGS, "serve requires --port (1..65535)");
  }
  memset(&stSrv, 0, sizeof(stSrv));
  stSrv.u16Port = pstOpt->u16Port;
  stSrv.pstScriptsRoots = pstOpt->pstScriptsRoots;
  dv_sb_init(&stSrv.stTokPath);
  dv_sb_init(&stSrv.stProjRootCanon);

  pcProjRoot = pstOpt->pcProjectsRoot;
  if (((NULL == pcProjRoot) || ('\0' == pcProjRoot[0])) &&
      (DM_OK == dv_plat_getenv("DAO_VIDEO_PROJECTS_ROOT", acEnvRoot, sizeof(acEnvRoot))))
  {
    pcProjRoot = acEnvRoot;
  }
  if ((NULL != pcProjRoot) && ('\0' != pcProjRoot[0]))
  {
    if ((DM_FALSE == dv_plat_path_is_dir(pcProjRoot)) ||
        (DV_ERR_OK != dv_plat_realpath(pcProjRoot, &stSrv.stProjRootCanon)))
    {
      dv__http_srv_cleanup_fail(&stSrv, DM_FALSE);
      return dv_err_set(pstErr, DV_ERR_ARGS, "invalid --projects-root directory: %s", pcProjRoot);
    }
  }
  if ((DV_ERR_OK != dv__http_gen_token(stSrv.acToken)) ||
      (DV_ERR_OK != dv_http_token_path(pstOpt->u16Port, &stSrv.stTokPath)))
  {
    dv__http_srv_cleanup_fail(&stSrv, DM_FALSE);
    return dv_err_set(pstErr, DV_ERR_IO, "failed to initialize serve token");
  }

  memset(&stHttpOpt, 0, sizeof(stHttpOpt));
  stHttpOpt.u32MaxHeaderBytes = DV__HTTP_MAX_HEADER_BYTES;
  stHttpOpt.u32MaxBodyBytes = DV__HTTP_MAX_BODY_BYTES;
  stHttpOpt.u32HeaderTimeoutMs = DV__HTTP_HEADER_TIMEOUT_MS;
  stHttpOpt.bLocalhostOnly = DM_FALSE;

  if ((DM_OK != dm_link_init()) || (DM_OK != dm_http_config_set(&stHttpOpt)) ||
      (DM_OK != dm_ext_http_register()) ||
      (DM_OK != dm_http_route("/", dv__on_http_req, &stSrv)))
  {
    dv__http_srv_cleanup_fail(&stSrv, DM_TRUE);
    return dv_err_set(pstErr, DV_ERR_IO, "failed to initialize DM HTTP server");
  }
  if (DM_OK != dm_link_listen(DM_LINK_PROTO_HTTP, "127.0.0.1", pstOpt->u16Port))
  {
    dv__http_srv_cleanup_fail(&stSrv, DM_TRUE);
    return dv_err_set(pstErr, DV_ERR_IO, "failed to bind 127.0.0.1:%u",
                      (unsigned int)pstOpt->u16Port);
  }
  eRc = dv__http_write_tok_file(&stSrv, pstErr);
  if (DV_ERR_OK != eRc)
  {
    dv__http_srv_cleanup_fail(&stSrv, DM_TRUE);
    return eRc;
  }

  (void)dm_signal_init(dm_default_loop(), &stSrv.stSigInt);
  stSrv.stSigInt.data = &stSrv;
  (void)dm_signal_start(&stSrv.stSigInt, dv__http_sig_cb, SIGINT);
  (void)dm_signal_init(dm_default_loop(), &stSrv.stSigTerm);
  stSrv.stSigTerm.data = &stSrv;
  (void)dm_signal_start(&stSrv.stSigTerm, dv__http_sig_cb, SIGTERM);
  stSrv.bHasSig = DM_TRUE;

  if ((DM_TRUE == pstOpt->bExitOnStdinEof) &&
      (0 == dm_pipe_init(dm_default_loop(), &stSrv.stStdin, 0)) &&
      (0 == dm_pipe_open(&stSrv.stStdin, 0)))
  {
    stSrv.bWatchStdin = DM_TRUE;
    stSrv.stStdin.data = &stSrv;
    (void)dm_read_start((dm_stream_st *)&stSrv.stStdin, dv__http_stdin_alloc_cb,
                        dv__http_stdin_read);
  }

  (void)printf("dao-video serve listening on http://127.0.0.1:%u\n", (unsigned int)pstOpt->u16Port);
  (void)fflush(stdout);
  (void)dm_run(dm_default_loop(), DM_RUN_DEFAULT);
  if (DM_FALSE == stSrv.bStopping)
  {
    dv__http_srv_stop(&stSrv);
    (void)dm_run(dm_default_loop(), DM_RUN_DEFAULT);
  }
  (void)dm_ext_http_reset();
  dv_plat_unlink(stSrv.stTokPath.pcData);
  dm_mem_zeroize(stSrv.acToken, sizeof(stSrv.acToken));
  dv_sb_free(&stSrv.stTokPath);
  dv_sb_free(&stSrv.stProjRootCanon);
  return DV_ERR_OK;
}
