/**
 ******************************************************************************
 * @file    dao_serve_proxy.c
 * @author  dao
 * @version 0.2.0
 * @brief   dao serve 侧车自动发现（dao-code/dao-video）、/api/flow-panels 探活与
 *          127.0.0.1 本地回环反向代理（/api/ext/code/... 与 /api/ext/video/...）。
 *
 * 契约：
 * - 零 OS 头文件泄露：100% 使用 DM v3.4.1 原语（dm_loop_st / dm_tcp_st / dm_timer_st /
 *   dm_fs_read_file / dao_plat_scandir），在工作线程局部事件循环中完成同步回环请求；
 * - 强路径安全：剥离 /api/ext/{code,video} 后必须以 /api/ 开头，拦截 ..、%2e、\、CRLF 与控制字符；
 * - 侧车口令严格隔离：仅服务端从本地 0600 口令文件读取并注入 X-Dao-Token 与 X-Dao-Actor，
 *   绝不向浏览器暴露侧车口令。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm/adapter.h>
#include <dm/fs_util.h>
#include <dm/mem.h>
#include <dm/proc_ext.h>

#include <ctype.h>  /* isdigit / isspace / tolower / toupper */
#include <stdio.h>  /* snprintf */
#include <stdlib.h> /* qsort / strtol */
#include <string.h> /* memcmp / memcpy / memset / strchr / strcmp / strlen / strncmp */

#define DAO__PROXY_HEALTH_TIMEOUT_MS 300u
#define DAO__PROXY_NORMAL_TIMEOUT_MS 5000u
#define DAO__PROXY_LONG_TIMEOUT_MS 60000u
#define DAO__PROXY_MAX_CANDS 64u
#define DAO__PROXY_MAX_PROBES 8u

typedef struct dao__cand_file
{
  uint16 u16Port;
  int64 i64MtimeMs;
  char acToken[128];
} dao__cand_file_st;

typedef struct dao__cand_list
{
  const char *pcDir;
  const char *pcPrefix;
  size_t uPrefixLen;
  dao__cand_file_st astItems[DAO__PROXY_MAX_CANDS];
  size_t uLen;
} dao__cand_list_st;

/* ==========================================================================
 * 辅助工具：JSON 错误封装、字符串清洗与路径安全强拦截
 * ========================================================================== */

static void dao__proxy_set_err(dm_out dao_proxy_resp_st *pstResp, dm_in int iStatus,
                               dm_in const char *pcCode, dm_in const char *pcMsg)
{
  dao_json_st *pstRoot = dao_json_new_obj();

  pstResp->iStatus = iStatus;
  (void)snprintf(pstResp->acContentType, sizeof(pstResp->acContentType),
                 "application/json; charset=utf-8");
  pstResp->bNoSniff = DM_TRUE;
  dao_sb_clear(&pstResp->stBody);
  (void)dao_json_obj_set(pstRoot, "ok", dao_json_new_bool(DM_FALSE));
  (void)dao_json_obj_set(pstRoot, "code", dao_json_new_str((NULL != pcCode) ? pcCode : "error"));
  (void)dao_json_obj_set(pstRoot, "message",
                         dao_json_new_str((NULL != pcMsg) ? pcMsg : "proxy error"));
  (void)dao_json_serialize(pstRoot, DM_FALSE, &pstResp->stBody);
  dao_json_free(pstRoot);
  return;
}

static bool_t dao__has_pct_token(dm_in const char *pcStr, dm_in char cHi, dm_in char cLo)
{
  size_t uIdx = 0u;

  for (uIdx = 0u; '\0' != pcStr[uIdx]; uIdx++)
  {
    if (('%' == pcStr[uIdx]) && ('\0' != pcStr[uIdx + 1u]) && ('\0' != pcStr[uIdx + 2u]))
    {
      int iA = tolower((unsigned char)pcStr[uIdx + 1u]);
      int iB = tolower((unsigned char)pcStr[uIdx + 2u]);
      if ((iA == tolower((unsigned char)cHi)) && (iB == tolower((unsigned char)cLo)))
      {
        return DM_TRUE;
      }
    }
  }
  return DM_FALSE;
}

bool_t dao_serve_proxy_validate_path(dm_in const char *pcUpPath, dm_in const char *pcQuery)
{
  size_t uIdx = 0u;

  if ((NULL == pcUpPath) || (0 != strncmp(pcUpPath, "/api/", 5u)) || ('\0' == pcUpPath[5]))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; '\0' != pcUpPath[uIdx]; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcUpPath[uIdx];
    if ((uCh <= 0x20u) || (uCh >= 0x7Fu) || ('\\' == uCh))
    {
      return DM_FALSE;
    }
    if (('.' == uCh) && ('.' == pcUpPath[uIdx + 1u]))
    {
      return DM_FALSE;
    }
  }
  if ((DM_TRUE == dao__has_pct_token(pcUpPath, '2', 'e')) ||
      (DM_TRUE == dao__has_pct_token(pcUpPath, '5', 'c')) ||
      (DM_TRUE == dao__has_pct_token(pcUpPath, '0', '0')) ||
      (DM_TRUE == dao__has_pct_token(pcUpPath, '0', 'd')) ||
      (DM_TRUE == dao__has_pct_token(pcUpPath, '0', 'a')))
  {
    return DM_FALSE;
  }
  if (NULL != pcQuery)
  {
    for (uIdx = 0u; '\0' != pcQuery[uIdx]; uIdx++)
    {
      unsigned char uCh = (unsigned char)pcQuery[uIdx];
      if ((uCh <= 0x20u) || (uCh >= 0x7Fu))
      {
        return DM_FALSE;
      }
    }
  }
  return DM_TRUE;
}

/* ==========================================================================
 * 侧车自动发现（serve-code-*.json / serve-video-*.json + /api/health 探活）
 * HTTP/1.1 传输统一复用 dao_core 的 dao_http_client_call()（src/core/dao_http_client.c）
 * ========================================================================== */

static dao_err_code_et dao__proxy_local_dir(dm_out dao_sb_st *pstDir)
{
  dao_sb_st stTmp;
  const char *pcSep = NULL;
  dao_err_code_et eRc = DAO_ERR_OK;

  dao_sb_clear(pstDir);
  dao_sb_init(&stTmp);
  eRc = dao_serve_token_file(0u, &stTmp);
  if ((DAO_ERR_OK == eRc) && (NULL != stTmp.pcData))
  {
    pcSep = dao_path_last_sep(stTmp.pcData);
    if ((NULL != pcSep) && (pcSep > stTmp.pcData))
    {
      eRc = dao_sb_append_n(pstDir, stTmp.pcData, (size_t)(pcSep - stTmp.pcData));
    }
    else
    {
      eRc = DAO_ERR_IO;
    }
  }
  dao_sb_free(&stTmp);
  return eRc;
}

static bool_t dao__parse_port_u16(dm_in const char *pcStr, dm_out uint16 *pu16Out)
{
  long lVal = 0;
  size_t uIdx = 0u;

  if ((NULL == pcStr) || ('\0' == pcStr[0]))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; '\0' != pcStr[uIdx]; uIdx++)
  {
    if (0 == isdigit((unsigned char)pcStr[uIdx]))
    {
      return DM_FALSE;
    }
  }
  lVal = strtol(pcStr, NULL, 10);
  if ((lVal <= 0) || (lVal > 65535))
  {
    return DM_FALSE;
  }
  *pu16Out = (uint16)lVal;
  return DM_TRUE;
}

static bool_t dao__read_sidecar_token_file(dm_in const char *pcPath, dm_in uint16 u16HintPort,
                                           dm_out dao__cand_file_st *pstOut)
{
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dao_json_st *pstDoc = NULL;
  const dao_json_st *pstTok = NULL;
  const dao_json_st *pstPort = NULL;
  dao_error_st stIgn;
  uint64 u64Sz = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  if (DM_OK != dm_fs_read_file(pcPath, 65536u, &pcRaw, &uLen))
  {
    return DM_FALSE;
  }
  dao_err_clear(&stIgn);
  if (DAO_ERR_OK != dao_json_parse(pcRaw, &pstDoc, &stIgn))
  {
    dm_free(pcRaw);
    return DM_FALSE;
  }
  dm_free(pcRaw);
  pstTok = dao_json_obj_get(pstDoc, "token");
  if ((NULL == pstTok) || (DAO_JSON_STR != pstTok->eType) || (0u == pstTok->uStrLen) ||
      (pstTok->uStrLen >= sizeof(pstOut->acToken)))
  {
    dao_json_free(pstDoc);
    return DM_FALSE;
  }
  memcpy(pstOut->acToken, pstTok->u.pcStr, pstTok->uStrLen + 1u);
  pstOut->u16Port = u16HintPort;
  pstPort = dao_json_obj_get(pstDoc, "port");
  if ((NULL != pstPort) && (DAO_JSON_INT == pstPort->eType) && (pstPort->u.i64Val >= 1) &&
      (pstPort->u.i64Val <= 65535))
  {
    pstOut->u16Port = (uint16)pstPort->u.i64Val;
  }
  else if ((NULL != pstPort) && (DAO_JSON_NUM == pstPort->eType) && (pstPort->u.dVal >= 1.0) &&
           (pstPort->u.dVal <= 65535.0))
  {
    pstOut->u16Port = (uint16)pstPort->u.dVal;
  }
  dao_json_free(pstDoc);
  (void)dao_plat_file_mtime_size(pcPath, &pstOut->i64MtimeMs, &u64Sz);
  return (pstOut->u16Port > 0u) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__probe_sidecar_health(dm_in uint16 u16Port, dm_in const char *pcWantSvc,
                                        dm_out char acVerOut[64])
{
  dao_http_cli_req_st stReq;
  dao_http_cli_resp_st stResp;
  dao_json_st *pstDoc = NULL;
  const dao_json_st *pstOk = NULL;
  const dao_json_st *pstSvc = NULL;
  const dao_json_st *pstVer = NULL;
  dao_error_st stIgn;
  bool_t bHealthy = DM_FALSE;

  acVerOut[0] = '\0';
  memset(&stReq, 0, sizeof(stReq));
  stReq.pcHost = "127.0.0.1";
  stReq.u16Port = u16Port;
  stReq.pcMethod = "GET";
  stReq.pcTarget = "/api/health";
  stReq.u32TimeoutMs = DAO__PROXY_HEALTH_TIMEOUT_MS;
  dao_http_client_call(&stReq, &stResp);
  if ((200 == stResp.iStatus) && (NULL != stResp.stBody.pcData))
  {
    dao_err_clear(&stIgn);
    if (DAO_ERR_OK == dao_json_parse(stResp.stBody.pcData, &pstDoc, &stIgn))
    {
      pstOk = dao_json_obj_get(pstDoc, "ok");
      pstSvc = dao_json_obj_get(pstDoc, "service");
      pstVer = dao_json_obj_get(pstDoc, "version");
      if ((NULL != pstOk) && (DAO_JSON_BOOL == pstOk->eType) && (DM_TRUE == pstOk->u.bVal) &&
          (NULL != pstSvc) && (DAO_JSON_STR == pstSvc->eType) &&
          (0 == strcmp(pstSvc->u.pcStr, pcWantSvc)))
      {
        bHealthy = DM_TRUE;
        if ((NULL != pstVer) && (DAO_JSON_STR == pstVer->eType))
        {
          (void)snprintf(acVerOut, 64u, "%s", pstVer->u.pcStr);
        }
      }
      dao_json_free(pstDoc);
    }
  }
  dao_sb_free(&stResp.stBody);
  return bHealthy;
}

static int dao__cand_scandir_cb(dm_in const char *pcName, dm_in int iType, dm_io void *pvUser)
{
  dao__cand_list_st *pstList = (dao__cand_list_st *)pvUser;
  size_t uNLen = 0u;
  char acPortStr[16];
  uint16 u16Port = 0u;
  dao_sb_st stPath;
  dao__cand_file_st stCand;

  if ((DAO_DIRENT_DIR == iType) || (pstList->uLen >= DAO__PROXY_MAX_CANDS))
  {
    return 0;
  }
  uNLen = strlen(pcName);
  if ((uNLen <= pstList->uPrefixLen + 5u) ||
      (0 != strncmp(pcName, pstList->pcPrefix, pstList->uPrefixLen)) ||
      (0 != strcmp(pcName + uNLen - 5u, ".json")))
  {
    return 0;
  }
  if (uNLen - pstList->uPrefixLen - 5u >= sizeof(acPortStr))
  {
    return 0;
  }
  memcpy(acPortStr, pcName + pstList->uPrefixLen, uNLen - pstList->uPrefixLen - 5u);
  acPortStr[uNLen - pstList->uPrefixLen - 5u] = '\0';
  if (DM_FALSE == dao__parse_port_u16(acPortStr, &u16Port))
  {
    return 0;
  }
  dao_sb_init(&stPath);
  if ((DAO_ERR_OK == dao_plat_path_join(&stPath, pstList->pcDir, pcName)) &&
      (DM_TRUE == dao__read_sidecar_token_file(stPath.pcData, u16Port, &stCand)))
  {
    pstList->astItems[pstList->uLen++] = stCand;
  }
  dao_sb_free(&stPath);
  return 0;
}

static int dao__cand_cmp_desc(dm_in const void *pvA, dm_in const void *pvB)
{
  const dao__cand_file_st *pstA = (const dao__cand_file_st *)pvA;
  const dao__cand_file_st *pstB = (const dao__cand_file_st *)pvB;

  if (pstA->i64MtimeMs > pstB->i64MtimeMs)
  {
    return -1;
  }
  if (pstA->i64MtimeMs < pstB->i64MtimeMs)
  {
    return 1;
  }
  return (pstB->u16Port > pstA->u16Port) ? 1 : ((pstB->u16Port < pstA->u16Port) ? -1 : 0);
}

bool_t dao_serve_discover_sidecar(dm_in dao_sidecar_kind_et eKind, dm_in uint16 u16ExplicitPort,
                                  dm_out dao_sidecar_info_st *pstOut)
{
  const char *pcSvc = (DAO_SIDECAR_CODE == eKind) ? "dao-code" : "dao-video";
  const char *pcPrefix = (DAO_SIDECAR_CODE == eKind) ? "serve-code-" : "serve-video-";
  const char *pcEnvKey = (DAO_SIDECAR_CODE == eKind) ? "DAO_CODE_PORT" : "DAO_VIDEO_PORT";
  uint16 u16TargetPort = u16ExplicitPort;
  dao_sb_st stDir;
  dao__cand_list_st stCands;
  size_t uIdx = 0u;

  memset(pstOut, 0, sizeof(*pstOut));
  if (0u == u16TargetPort)
  {
    char acEnv[32];
    if (DM_OK == dao_plat_getenv(pcEnvKey, acEnv, sizeof(acEnv)))
    {
      (void)dao__parse_port_u16(acEnv, &u16TargetPort);
    }
  }
  dao_sb_init(&stDir);
  if (DAO_ERR_OK != dao__proxy_local_dir(&stDir))
  {
    dao_sb_free(&stDir);
    return DM_FALSE;
  }
  if (u16TargetPort > 0u)
  {
    char acFile[48];
    dao_sb_st stPath;
    dao__cand_file_st stExp;
    bool_t bOk = DM_FALSE;

    (void)snprintf(acFile, sizeof(acFile), "%s%u.json", pcPrefix, (unsigned int)u16TargetPort);
    dao_sb_init(&stPath);
    if ((DAO_ERR_OK == dao_plat_path_join(&stPath, stDir.pcData, acFile)) &&
        (DM_TRUE == dao__read_sidecar_token_file(stPath.pcData, u16TargetPort, &stExp)) &&
        (DM_TRUE == dao__probe_sidecar_health(stExp.u16Port, pcSvc, pstOut->acVersion)))
    {
      pstOut->bOnline = DM_TRUE;
      pstOut->u16Port = stExp.u16Port;
      (void)snprintf(pstOut->acToken, sizeof(pstOut->acToken), "%s", stExp.acToken);
      bOk = DM_TRUE;
    }
    dao_sb_free(&stPath);
    dao_sb_free(&stDir);
    return bOk;
  }

  memset(&stCands, 0, sizeof(stCands));
  stCands.pcDir = stDir.pcData;
  stCands.pcPrefix = pcPrefix;
  stCands.uPrefixLen = strlen(pcPrefix);
  (void)dao_plat_scandir(stDir.pcData, dao__cand_scandir_cb, &stCands);
  if (stCands.uLen > 1u)
  {
    qsort(stCands.astItems, stCands.uLen, sizeof(stCands.astItems[0]), dao__cand_cmp_desc);
  }
  for (uIdx = 0u; (uIdx < stCands.uLen) && (uIdx < DAO__PROXY_MAX_PROBES); uIdx++)
  {
    if (DM_TRUE ==
        dao__probe_sidecar_health(stCands.astItems[uIdx].u16Port, pcSvc, pstOut->acVersion))
    {
      pstOut->bOnline = DM_TRUE;
      pstOut->u16Port = stCands.astItems[uIdx].u16Port;
      (void)snprintf(pstOut->acToken, sizeof(pstOut->acToken), "%s",
                     stCands.astItems[uIdx].acToken);
      dao_sb_free(&stDir);
      return DM_TRUE;
    }
  }
  dao_sb_free(&stDir);
  return DM_FALSE;
}

/* ==========================================================================
 * 升级 GET /api/flow-panels（保留旧字段兼容 + 侧车探活元数据）
 * ========================================================================== */

static bool_t dao__probe_manifest_panels(dm_in const char *pcRoot, dm_in const char *pcFlow,
                                         dm_out dao_json_st **ppstPanels)
{
  dao_sb_st stRel;
  dao_sb_st stPath;
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dao_json_st *pstDoc = NULL;
  dao_error_st stIgn;

  *ppstPanels = NULL;
  if ((NULL == pcRoot) || (NULL == pcFlow) || ('\0' == pcFlow[0]))
  {
    return DM_FALSE;
  }
  dao_sb_init(&stRel);
  dao_sb_init(&stPath);
  (void)dao_sb_append(&stRel, "yong/");
  (void)dao_sb_append(&stRel, pcFlow);
  (void)dao_sb_append(&stRel, "/qi/public/flow_panels.json");
  (void)dao_plat_path_join(&stPath, pcRoot, stRel.pcData);
  dao_sb_free(&stRel);

  if ((DM_TRUE == dao_plat_path_is_file(stPath.pcData)) &&
      (DM_OK == dm_fs_read_file(stPath.pcData, (size_t)262144u, &pcRaw, &uLen)))
  {
    dao_err_clear(&stIgn);
    if (DAO_ERR_OK == dao_json_parse(pcRaw, &pstDoc, &stIgn))
    {
      if (DAO_JSON_ARR == pstDoc->eType)
      {
        *ppstPanels = pstDoc;
        pstDoc = NULL;
      }
      else if (DAO_JSON_OBJ == pstDoc->eType)
      {
        const dao_json_st *pstArr = dao_json_obj_get(pstDoc, "panels");
        if ((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType))
        {
          dao_sb_st stTmp;
          dao_sb_init(&stTmp);
          (void)dao_json_serialize(pstArr, DM_FALSE, &stTmp);
          (void)dao_json_parse((NULL != stTmp.pcData) ? stTmp.pcData : "[]", ppstPanels, &stIgn);
          dao_sb_free(&stTmp);
        }
      }
      dao_json_free(pstDoc);
    }
    dm_free(pcRaw);
  }
  dao_sb_free(&stPath);
  return (NULL != *ppstPanels) ? DM_TRUE : DM_FALSE;
}

typedef struct dao__panel_desc
{
  const char *pcId;
  const char *pcTitle;
} dao__panel_desc_st;

typedef struct dao__ext_panel_desc
{
  const char *pcId;
  const char *pcTitle;
  const char *pcDesc;
  const char *pcTool;
  const char *pcSvcKey;
  const char *pcFallbackSvcKey;
  const char *pcDefaultUrl;
} dao__ext_panel_desc_st;

typedef struct dao__tcp_probe
{
  dm_tcp_st stTcp;
  dm_connect_st stConn;
  dm_timer_st stTimer;
  bool_t bTcpOpen;
  bool_t bTcpClosing;
  bool_t bTimerOpen;
  bool_t bTimerClosing;
  bool_t bOnline;
} dao__tcp_probe_st;

static void dao__probe_close_all(dm_io dao__tcp_probe_st *pstP)
{
  if ((DM_TRUE == pstP->bTimerOpen) && (DM_FALSE == pstP->bTimerClosing))
  {
    pstP->bTimerClosing = DM_TRUE;
    (void)dm_timer_stop(&pstP->stTimer);
    dm_close((dm_handle_st *)&pstP->stTimer, NULL);
  }
  if ((DM_TRUE == pstP->bTcpOpen) && (DM_FALSE == pstP->bTcpClosing))
  {
    pstP->bTcpClosing = DM_TRUE;
    dm_close((dm_handle_st *)&pstP->stTcp, NULL);
  }
  return;
}

static void dao__probe_conn_cb(dm_io dm_connect_st *pstConn, dm_in int iStatus)
{
  dao__tcp_probe_st *pstP = (dao__tcp_probe_st *)dm_req_get_data((dm_req_st *)pstConn);

  if (0 == iStatus)
  {
    pstP->bOnline = DM_TRUE;
  }
  dao__probe_close_all(pstP);
  return;
}

static void dao__probe_timer_cb(dm_io dm_timer_st *pstTimer)
{
  dao__tcp_probe_st *pstP = (dao__tcp_probe_st *)dm_handle_get_data((dm_handle_st *)pstTimer);

  dao__probe_close_all(pstP);
  return;
}

static bool_t dao__is_ipv4_literal(dm_in const char *pcHost)
{
  const char *pcP = pcHost;
  size_t uDots = 0u;
  size_t uOctet = 0u;

  if ((NULL == pcP) || ('\0' == *pcP))
  {
    return DM_FALSE;
  }
  for (uOctet = 0u; uOctet < 4u; uOctet++)
  {
    unsigned int uVal = 0u;
    size_t uDigits = 0u;
    while (('\0' != *pcP) && (0 != isdigit((unsigned char)*pcP)))
    {
      uVal = uVal * 10u + (unsigned int)(*pcP - '0');
      uDigits++;
      if ((uDigits > 3u) || (uVal > 255u))
      {
        return DM_FALSE;
      }
      pcP++;
    }
    if (0u == uDigits)
    {
      return DM_FALSE;
    }
    if (uOctet < 3u)
    {
      if ('.' != *pcP)
      {
        return DM_FALSE;
      }
      uDots++;
      pcP++;
    }
  }
  return (('\0' == *pcP) && (3u == uDots)) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__ext_url_safe(dm_in const char *pcUrl)
{
  const char *pcRest = NULL;
  size_t uIdx = 0u;

  if (NULL == pcUrl)
  {
    return DM_FALSE;
  }
  if (0 == dao_strncasecmp(pcUrl, "http://", 7u))
  {
    pcRest = pcUrl + 7u;
  }
  else if (0 == dao_strncasecmp(pcUrl, "https://", 8u))
  {
    pcRest = pcUrl + 8u;
  }
  else
  {
    return DM_FALSE;
  }
  if (('\0' == *pcRest) || ('/' == *pcRest) || (':' == *pcRest))
  {
    return DM_FALSE;
  }
  for (uIdx = 0u; '\0' != pcUrl[uIdx]; uIdx++)
  {
    unsigned char uCh = (unsigned char)pcUrl[uIdx];
    if ((uCh <= 0x20u) || (uCh >= 0x7Fu) || ('<' == uCh) || ('>' == uCh) || ('"' == uCh) ||
        ('\'' == uCh))
    {
      return DM_FALSE;
    }
  }
  return DM_TRUE;
}

static bool_t dao__parse_url_ipv4_port(dm_in const char *pcUrl, dm_out char acIp[32],
                                       dm_out uint16 *pu16Port)
{
  const char *pcRest = NULL;
  const char *pcEnd = NULL;
  const char *pcColon = NULL;
  char acHost[128];
  size_t uHostLen = 0u;
  uint16 u16DefPort = 80u;

  acIp[0] = '\0';
  *pu16Port = 0u;
  if (0 == dao_strncasecmp(pcUrl, "http://", 7u))
  {
    pcRest = pcUrl + 7u;
    u16DefPort = 80u;
  }
  else if (0 == dao_strncasecmp(pcUrl, "https://", 8u))
  {
    pcRest = pcUrl + 8u;
    u16DefPort = 443u;
  }
  else
  {
    return DM_FALSE;
  }
  pcEnd = pcRest;
  while (('\0' != *pcEnd) && ('/' != *pcEnd) && ('?' != *pcEnd) && ('#' != *pcEnd))
  {
    if ((':' == *pcEnd) && (NULL == pcColon))
    {
      pcColon = pcEnd;
    }
    pcEnd++;
  }
  uHostLen = (NULL != pcColon) ? (size_t)(pcColon - pcRest) : (size_t)(pcEnd - pcRest);
  if ((0u == uHostLen) || (uHostLen >= sizeof(acHost)))
  {
    return DM_FALSE;
  }
  memcpy(acHost, pcRest, uHostLen);
  acHost[uHostLen] = '\0';
  if (NULL != pcColon)
  {
    char acPort[16];
    size_t uPLen = (size_t)(pcEnd - (pcColon + 1));
    if ((0u == uPLen) || (uPLen >= sizeof(acPort)))
    {
      return DM_FALSE;
    }
    memcpy(acPort, pcColon + 1, uPLen);
    acPort[uPLen] = '\0';
    if (DM_FALSE == dao__parse_port_u16(acPort, pu16Port))
    {
      return DM_FALSE;
    }
  }
  else
  {
    *pu16Port = u16DefPort;
  }
  if (0 == dao_strcasecmp(acHost, "localhost"))
  {
    (void)snprintf(acIp, 32u, "127.0.0.1");
    return DM_TRUE;
  }
  if (DM_TRUE == dao__is_ipv4_literal(acHost))
  {
    (void)snprintf(acIp, 32u, "%.31s", acHost);
    return DM_TRUE;
  }
  return DM_FALSE;
}

static bool_t dao__probe_tcp_url(dm_in const char *pcUrl)
{
  char acIp[32];
  uint16 u16Port = 0u;
  dm_loop_st stLoop;
  dao__tcp_probe_st stProbe;
  struct sockaddr_in stAddr;

  if (DM_FALSE == dao__parse_url_ipv4_port(pcUrl, acIp, &u16Port))
  {
    return DM_FALSE;
  }
  memset(&stProbe, 0, sizeof(stProbe));
  if (0 != dm_loop_init(&stLoop))
  {
    return DM_FALSE;
  }
  if (0 == dm_timer_init(&stLoop, &stProbe.stTimer))
  {
    stProbe.bTimerOpen = DM_TRUE;
    dm_handle_set_data((dm_handle_st *)&stProbe.stTimer, &stProbe);
    (void)dm_timer_start(&stProbe.stTimer, dao__probe_timer_cb,
                         (uint64)DAO__PROXY_HEALTH_TIMEOUT_MS, 0u);
  }
  if (0 == dm_tcp_init(&stLoop, &stProbe.stTcp))
  {
    stProbe.bTcpOpen = DM_TRUE;
    dm_handle_set_data((dm_handle_st *)&stProbe.stTcp, &stProbe);
    dm_req_set_data((dm_req_st *)&stProbe.stConn, &stProbe);
    (void)dm_ip4_addr(acIp, (int)u16Port, &stAddr);
    if (0 != dm_tcp_connect(&stProbe.stConn, &stProbe.stTcp, (const struct sockaddr *)&stAddr,
                            dao__probe_conn_cb))
    {
      dao__probe_close_all(&stProbe);
    }
  }
  else
  {
    dao__probe_close_all(&stProbe);
  }
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);
  return stProbe.bOnline;
}

static const char *dao__pick_ext_url(dm_in const dao_json_st *pstServices,
                                     dm_in const char *pcSvcKey)
{
  static const char *const s_apcUrlKeys[3] = {"\xe6\x9c\xac\xe6\x9c\xba",
                                              "\xe5\x9c\xb0\xe5\x9d\x80",
                                              "\xe5\xb1\x80\xe5\x9f\x9f\xe7\xbd\x91"};
  const dao_json_st *pstSvc = NULL;
  size_t uIdx = 0u;

  if ((NULL == pstServices) || (DAO_JSON_OBJ != pstServices->eType) || (NULL == pcSvcKey))
  {
    return NULL;
  }
  pstSvc = dao_json_obj_get(pstServices, pcSvcKey);
  if (NULL == pstSvc)
  {
    return NULL;
  }
  if ((DAO_JSON_STR == pstSvc->eType) && (DM_TRUE == dao__ext_url_safe(pstSvc->u.pcStr)))
  {
    return pstSvc->u.pcStr;
  }
  if (DAO_JSON_OBJ != pstSvc->eType)
  {
    return NULL;
  }
  for (uIdx = 0u; uIdx < 3u; uIdx++)
  {
    const dao_json_st *pstV = dao_json_obj_get(pstSvc, s_apcUrlKeys[uIdx]);
    if ((NULL != pstV) && (DAO_JSON_STR == pstV->eType) &&
        (DM_TRUE == dao__ext_url_safe(pstV->u.pcStr)))
    {
      return pstV->u.pcStr;
    }
  }
  return NULL;
}

static dao_json_st *dao__load_video_host_cfg(dm_in const char *pcRoot)
{
  dao_sb_st stHost;
  dao_sb_st stRel;
  dao_sb_st stPath;
  char *pcRaw = NULL;
  size_t uLen = 0u;
  dao_json_st *pstDoc = NULL;
  dao_error_st stIgn;

  if ((NULL == pcRoot) || ('\0' == pcRoot[0]))
  {
    return NULL;
  }
  dao_sb_init(&stHost);
  if ((DAO_ERR_OK != dao_plat_hostname_upper(&stHost)) || (0u == stHost.uLen))
  {
    char acEnv[256];
    size_t uI = 0u;
    if (DM_OK == dao_plat_getenv("HOSTNAME", acEnv, sizeof(acEnv)))
    {
      for (uI = 0u; '\0' != acEnv[uI]; uI++)
      {
        (void)dao_sb_append_ch(&stHost, (char)toupper((unsigned char)acEnv[uI]));
      }
    }
  }
  if (0u == stHost.uLen)
  {
    dao_sb_free(&stHost);
    return NULL;
  }
  dao_sb_init(&stRel);
  dao_sb_init(&stPath);
  (void)dao_sb_append(&stRel, "yong/video-flow/qi/private/config/");
  (void)dao_sb_append(&stRel, stHost.pcData);
  (void)dao_sb_append(&stRel, ".json");
  (void)dao_plat_path_join(&stPath, pcRoot, stRel.pcData);
  if ((DM_TRUE == dao_plat_path_is_file(stPath.pcData)) &&
      (DM_OK == dm_fs_read_file(stPath.pcData, (size_t)262144u, &pcRaw, &uLen)))
  {
    dao_err_clear(&stIgn);
    if (DAO_ERR_OK != dao_json_parse(pcRaw, &pstDoc, &stIgn))
    {
      pstDoc = NULL;
    }
    dm_free(pcRaw);
  }
  dao_sb_free(&stPath);
  dao_sb_free(&stRel);
  dao_sb_free(&stHost);
  return pstDoc;
}

static void dao__append_video_external_panels(dm_io dao_json_st *pstPanels,
                                              dm_in const char *pcRoot)
{
  static const dao__ext_panel_desc_st s_astExt[3] = {
      {"shijing", "\xe6\x8b\xbe\xe9\x95\x9c",
       "B-roll \xe8\xaf\xad\xe4\xb9\x89\xe6\xa3\x80\xe7\xb4\xa2\xe4\xb8\x8e\xe9\x95\x9c\xe5\xa4\xb4"
       "\xe5\xba\x93\xef\xbc\x88\xe6\x8c\x89\xe9\x9c\x80\xe5\x90\xaf\xe5\x8a\xa8\xe7\x9c\x81\xe6"
       "\x98"
       "\xbe\xe5\xad\x98\xef\xbc\x89",
       "shijing", "broll_api", NULL, "http://127.0.0.1:43209"},
      {"cutbuddy", "CutBuddy",
       "\xe5\xae\xa1\xe7\x89\x87\xe4\xb8\x8e\xe6\x97\xb6\xe9\x97\xb4\xe8\xbd\xb4\xe7\xb2\xbe\xe4"
       "\xbf\xae\xe5\xb7\xa5\xe4\xbd\x9c\xe5\x8f\xb0",
       "cutbuddy", "cutbuddy_review", NULL, "http://127.0.0.1:43190"},
      {"tts", "\xe9\x85\x8d\xe9\x9f\xb3",
       "VoxCPM 2 \xe6\x9c\xac\xe5\x9c\xb0\xe8\xaf\xad\xe9\x9f\xb3\xe5\x90\x88\xe6\x88\x90\xef\xbc"
       "\x88\xe6\x8c\x89\xe9\x9c\x80\xe5\x90\xaf\xe5\x8a\xa8\xe7\x9c\x81\xe6\x98\xbe\xe5\xad\x98"
       "\xef\xbc\x89",
       "tts", "voxcpm2", "tts", "http://127.0.0.1:7862"}};
  dao_json_st *pstCfg = dao__load_video_host_cfg(pcRoot);
  const dao_json_st *pstSvcs = (NULL != pstCfg) ? dao_json_obj_get(pstCfg, "services") : NULL;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < 3u; uIdx++)
  {
    const char *pcUrl = dao__pick_ext_url(pstSvcs, s_astExt[uIdx].pcSvcKey);
    bool_t bOnline = DM_FALSE;
    dao_json_st *pstP = NULL;

    if ((NULL == pcUrl) && (NULL != s_astExt[uIdx].pcFallbackSvcKey))
    {
      pcUrl = dao__pick_ext_url(pstSvcs, s_astExt[uIdx].pcFallbackSvcKey);
    }
    if (NULL == pcUrl)
    {
      pcUrl = s_astExt[uIdx].pcDefaultUrl;
    }
    bOnline = dao__probe_tcp_url(pcUrl);
    pstP = dao_json_new_obj();

    (void)dao_json_obj_set(pstP, "id", dao_json_new_str(s_astExt[uIdx].pcId));
    (void)dao_json_obj_set(pstP, "title", dao_json_new_str(s_astExt[uIdx].pcTitle));
    (void)dao_json_obj_set(pstP, "desc", dao_json_new_str(s_astExt[uIdx].pcDesc));
    (void)dao_json_obj_set(pstP, "tool", dao_json_new_str(s_astExt[uIdx].pcTool));
    (void)dao_json_obj_set(pstP, "kind", dao_json_new_str("iframe"));
    (void)dao_json_obj_set(pstP, "group", dao_json_new_str("external"));
    (void)dao_json_obj_set(pstP, "url", dao_json_new_str(pcUrl));
    (void)dao_json_obj_set(pstP, "ready", dao_json_new_bool(bOnline));
    (void)dao_json_obj_set(pstP, "online", dao_json_new_bool(bOnline));
    (void)dao_json_arr_push(pstPanels, pstP);
  }
  dao_json_free(pstCfg);
  return;
}

static void dao__append_sidecar_panels(dm_io dao_json_st *pstPanels,
                                       dm_in dao_sidecar_kind_et eKind,
                                       dm_in const dao_sidecar_info_st *pstInfo)
{
  static const dao__panel_desc_st s_astCode[4] = {
      {"doc", "\xe6\x96\x87\xe6\xa1\xa3\xe9\x97\xa8\xe7\xa6\x81"},
      {"tc", "\xe6\xb5\x8b\xe8\xaf\x95\xe7\x94\xa8\xe4\xbe\x8b"},
      {"tracker", "\xe7\xbc\xba\xe9\x99\xb7\xe8\xbf\xbd\xe8\xb8\xaa"},
      {"verify", "\xe9\xaa\x8c\xe8\xaf\x81\xe6\x94\xb6\xe5\x8f\xa3"}};
  static const dao__panel_desc_st s_astVideo[3] = {
      {"gate", "\xe9\x98\xb6\xe6\xae\xb5\xe9\x97\xa8\xe7\xa6\x81"},
      {"checks", "\xe8\xb4\xa8\xe6\xa3\x80\xe6\xa3\x80\xe6\x9f\xa5"},
      {"handoff", "\xe4\xba\xa4\xe6\x8e\xa5\xe5\xae\xa1\xe8\xae\xa1"}};
  const dao__panel_desc_st *pstDescs = (DAO_SIDECAR_CODE == eKind) ? s_astCode : s_astVideo;
  size_t uCount = (DAO_SIDECAR_CODE == eKind) ? 4u : 3u;
  const char *pcTool = (DAO_SIDECAR_CODE == eKind) ? "dao-code" : "dao-video";
  const char *pcPrefix = (DAO_SIDECAR_CODE == eKind) ? "/api/ext/code" : "/api/ext/video";
  const char *pcStartCmd = (DAO_SIDECAR_CODE == eKind)
                               ? "dao-code --data-dir yong/code-flow/data serve --port 8766"
                               : "dao-video serve --port 8767 --projects-root <projects_root>";
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uCount; uIdx++)
  {
    dao_json_st *pstP = dao_json_new_obj();
    (void)dao_json_obj_set(pstP, "id", dao_json_new_str(pstDescs[uIdx].pcId));
    (void)dao_json_obj_set(pstP, "title", dao_json_new_str(pstDescs[uIdx].pcTitle));
    (void)dao_json_obj_set(pstP, "tool", dao_json_new_str(pcTool));
    (void)dao_json_obj_set(pstP, "kind", dao_json_new_str("proxy"));
    (void)dao_json_obj_set(pstP, "group", dao_json_new_str("builtin"));
    (void)dao_json_obj_set(pstP, "ready", dao_json_new_bool(pstInfo->bOnline));
    (void)dao_json_obj_set(pstP, "online", dao_json_new_bool(pstInfo->bOnline));
    if (DM_TRUE == pstInfo->bAutoStarted)
    {
      (void)dao_json_obj_set(pstP, "auto_started", dao_json_new_bool(DM_TRUE));
    }
    if ((DM_FALSE == pstInfo->bOnline) && ('\0' != pstInfo->acLaunchErr[0]))
    {
      (void)dao_json_obj_set(pstP, "launch_error", dao_json_new_str(pstInfo->acLaunchErr));
    }
    (void)dao_json_obj_set(pstP, "port", dao_json_new_int((int64)pstInfo->u16Port));
    (void)dao_json_obj_set(pstP, "proxy_prefix", dao_json_new_str(pcPrefix));
    (void)dao_json_obj_set(pstP, "start_cmd", dao_json_new_str(pcStartCmd));
    (void)dao_json_arr_push(pstPanels, pstP);
  }
  return;
}

void dao_serve_build_flow_panels(dm_in const dao_serve_opt_st *pstOpt, dm_out dao_sb_st *pstOut)
{
  const char *pcFlow = (NULL != pstOpt) ? pstOpt->pcFlow : NULL;
  dao_json_st *pstRoot = dao_json_new_obj();
  dao_json_st *pstRes = dao_json_new_obj();
  dao_json_st *pstPanels = NULL;
  bool_t bReady = DM_FALSE;

  dao_sb_clear(pstOut);
  if ((NULL != pstOpt) &&
      (DM_TRUE == dao__probe_manifest_panels(pstOpt->pcRoot, pcFlow, &pstPanels)))
  {
    bReady = (pstPanels->u.stArr.uLen > 0u) ? DM_TRUE : DM_FALSE;
  }
  else
  {
    pstPanels = dao_json_new_arr();
    if ((NULL != pcFlow) && (0 == strcmp(pcFlow, "code-flow")))
    {
      dao_sidecar_info_st stInfo;
      bReady = dao_serve_ensure_sidecar(pstOpt, DAO_SIDECAR_CODE, pstOpt->u16CodePort, &stInfo);
      dao__append_sidecar_panels(pstPanels, DAO_SIDECAR_CODE, &stInfo);
    }
    else if ((NULL != pcFlow) && (0 == strcmp(pcFlow, "video-flow")))
    {
      dao_sidecar_info_st stInfo;
      bReady = dao_serve_ensure_sidecar(pstOpt, DAO_SIDECAR_VIDEO, pstOpt->u16VideoPort, &stInfo);
      dao__append_sidecar_panels(pstPanels, DAO_SIDECAR_VIDEO, &stInfo);
      dao__append_video_external_panels(pstPanels, pstOpt->pcRoot);
    }
  }
  (void)dao_json_obj_set(pstRes, "flow",
                         (NULL != pcFlow) ? dao_json_new_str(pcFlow) : dao_json_new_null());
  (void)dao_json_obj_set(pstRes, "degraded", dao_json_new_bool(!bReady));
  (void)dao_json_obj_set(pstRes, "panels", pstPanels);
  (void)dao_json_obj_set(pstRoot, "ok", dao_json_new_bool(DM_TRUE));
  (void)dao_json_obj_set(pstRoot, "result", pstRes);
  (void)dao_json_serialize(pstRoot, DM_FALSE, pstOut);
  dao_json_free(pstRoot);
  return;
}

/* ==========================================================================
 * 已鉴权反向代理转发（/api/ext/code/... 与 /api/ext/video/...）
 * ========================================================================== */

static bool_t dao__path_matches_prefix(dm_in const char *pcPath, dm_in const char *pcPrefix)
{
  size_t uLen = strlen(pcPrefix);

  return ((0 == strncmp(pcPath, pcPrefix, uLen)) &&
          (('\0' == pcPath[uLen]) || ('/' == pcPath[uLen])))
             ? DM_TRUE
             : DM_FALSE;
}

static bool_t dao__proxy_path_allowed(dm_in dao_sidecar_kind_et eKind, dm_in const char *pcUpPath)
{
  static const char *const s_apcCode[12] = {"/api/bootstrap", "/api/projects", "/api/stages",
                                            "/api/docs",      "/api/threads",  "/api/anchors",
                                            "/api/cases",     "/api/runs",     "/api/issues",
                                            "/api/uploads",   "/api/verify",   "/api/health"};
  static const char *const s_apcVideo[9] = {"/api/gate",     "/api/aroll",    "/api/blacklist",
                                            "/api/sub-diff", "/api/sub_diff", "/api/handoff",
                                            "/api/ledger",   "/api/reports",  "/api/health"};
  const char *const *ppcList = (DAO_SIDECAR_CODE == eKind) ? s_apcCode : s_apcVideo;
  size_t uCount = (DAO_SIDECAR_CODE == eKind) ? 12u : 9u;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < uCount; uIdx++)
  {
    if (DM_TRUE == dao__path_matches_prefix(pcUpPath, ppcList[uIdx]))
    {
      return DM_TRUE;
    }
  }
  return DM_FALSE;
}

static bool_t dao__proxy_role_allowed(dm_in dao_sidecar_kind_et eKind, dm_in const char *pcMethod,
                                      dm_in const char *pcUpPath, dm_in dao_role_et eRole)
{
  if ((DAO_SIDECAR_CODE == eKind) && (0 == strcmp(pcMethod, "POST")) &&
      (DM_TRUE == dao__path_matches_prefix(pcUpPath, "/api/verify")))
  {
    return ((DAO_ROLE_USER == eRole) || (DAO_ROLE_DIRECTOR == eRole)) ? DM_TRUE : DM_FALSE;
  }
  if ((0 == strcmp(pcMethod, "POST")) || (0 == strcmp(pcMethod, "PATCH")))
  {
    return ((DAO_ROLE_USER == eRole) || (DAO_ROLE_DIRECTOR == eRole) || (DAO_ROLE_QC == eRole) ||
            (DAO_ROLE_POST == eRole))
               ? DM_TRUE
               : DM_FALSE;
  }
  return DM_TRUE;
}

void dao_serve_proxy_forward(dm_in const dao_serve_opt_st *pstOpt,
                             dm_in const dao_proxy_req_st *pstReq,
                             dm_out dao_proxy_resp_st *pstResp)
{
  dao_sidecar_kind_et eKind = DAO_SIDECAR_CODE;
  uint16 u16ExpPort = 0u;
  const char *pcUpPath = NULL;
  const char *pcSvcName = NULL;
  dao_sidecar_info_st stInfo;
  dao_sb_st stTarget;
  dao_http_cli_req_st stUpReq;
  dao_http_cli_resp_st stUpResp;
  dao_http_hdr_st astHdrs[3];
  size_t uHdrCnt = 0u;

  pstResp->iStatus = 500;
  pstResp->acContentType[0] = '\0';
  pstResp->bNoSniff = DM_TRUE;
  dao_sb_clear(&pstResp->stBody);

  if ((0 == strncmp(pstReq->pcPath, "/api/ext/code/", 14u)) ||
      (0 == strcmp(pstReq->pcPath, "/api/ext/code")))
  {
    eKind = DAO_SIDECAR_CODE;
    u16ExpPort = pstOpt->u16CodePort;
    pcUpPath = pstReq->pcPath + 13u;
    pcSvcName = "dao-code";
  }
  else if ((0 == strncmp(pstReq->pcPath, "/api/ext/video/", 15u)) ||
           (0 == strcmp(pstReq->pcPath, "/api/ext/video")))
  {
    eKind = DAO_SIDECAR_VIDEO;
    u16ExpPort = pstOpt->u16VideoPort;
    pcUpPath = pstReq->pcPath + 14u;
    pcSvcName = "dao-video";
  }
  else
  {
    dao__proxy_set_err(pstResp, 404, "not_found", "unknown sidecar proxy prefix");
    return;
  }

  if ((0 != strcmp(pstReq->pcMethod, "GET")) && (0 != strcmp(pstReq->pcMethod, "POST")) &&
      (0 != strcmp(pstReq->pcMethod, "PATCH")))
  {
    dao__proxy_set_err(pstResp, 405, "method_not_allowed",
                       "only GET, POST, PATCH are allowed for sidecar proxy");
    return;
  }
  if (DM_FALSE == dao_serve_proxy_validate_path(pcUpPath, pstReq->pcQuery))
  {
    dao__proxy_set_err(pstResp, 400, "bad_request", "invalid upstream proxy path or query");
    return;
  }
  if (DM_FALSE == dao__proxy_path_allowed(eKind, pcUpPath))
  {
    dao__proxy_set_err(pstResp, 403, "forbidden", "upstream proxy path is not in whitelist");
    return;
  }
  if (DM_FALSE == dao__proxy_role_allowed(eKind, pstReq->pcMethod, pcUpPath, pstReq->eRole))
  {
    dao__proxy_set_err(pstResp, 403, "forbidden", "role not permitted for this proxy operation");
    return;
  }
  if (DM_FALSE == dao_serve_ensure_sidecar(pstOpt, eKind, u16ExpPort, &stInfo))
  {
    char acMsg[256];
    if ('\0' != stInfo.acLaunchErr[0])
    {
      (void)snprintf(acMsg, sizeof(acMsg), "%s sidecar is offline (%s)", pcSvcName,
                     stInfo.acLaunchErr);
    }
    else
    {
      (void)snprintf(acMsg, sizeof(acMsg), "%s sidecar is offline", pcSvcName);
    }
    dao__proxy_set_err(pstResp, 503, "sidecar_offline", acMsg);
    return;
  }

  dao_sb_init(&stTarget);
  (void)dao_sb_append(&stTarget, pcUpPath);
  if ((NULL != pstReq->pcQuery) && ('\0' != pstReq->pcQuery[0]))
  {
    (void)dao_sb_append_ch(&stTarget, '?');
    (void)dao_sb_append(&stTarget, pstReq->pcQuery);
  }
  memset(&stUpReq, 0, sizeof(stUpReq));
  stUpReq.pcHost = "127.0.0.1";
  stUpReq.u16Port = stInfo.u16Port;
  stUpReq.pcMethod = pstReq->pcMethod;
  stUpReq.pcTarget = stTarget.pcData;
  if ('\0' != stInfo.acToken[0])
  {
    astHdrs[uHdrCnt].pcName = "X-Dao-Token";
    astHdrs[uHdrCnt].pcValue = stInfo.acToken;
    uHdrCnt++;
  }
  if ((NULL != pstReq->pcActor) && ('\0' != pstReq->pcActor[0]))
  {
    astHdrs[uHdrCnt].pcName = "X-Dao-Actor";
    astHdrs[uHdrCnt].pcValue = pstReq->pcActor;
    uHdrCnt++;
  }
  if ((NULL != pstReq->pcContentType) && ('\0' != pstReq->pcContentType[0]))
  {
    astHdrs[uHdrCnt].pcName = "Content-Type";
    astHdrs[uHdrCnt].pcValue = pstReq->pcContentType;
    uHdrCnt++;
  }
  stUpReq.pstHdrs = astHdrs;
  stUpReq.uHdrLen = uHdrCnt;
  stUpReq.pcBody = pstReq->pcBody;
  stUpReq.uBodyLen = pstReq->uBodyLen;
  if ((DM_TRUE == dao__path_matches_prefix(pcUpPath, "/api/verify")) ||
      (DM_TRUE == dao__path_matches_prefix(pcUpPath, "/api/gate")))
  {
    stUpReq.u32TimeoutMs = DAO__PROXY_LONG_TIMEOUT_MS;
  }
  else
  {
    stUpReq.u32TimeoutMs = DAO__PROXY_NORMAL_TIMEOUT_MS;
  }
  dao_http_client_call(&stUpReq, &stUpResp);
  dao_sb_free(&stTarget);

  if (DM_TRUE == stUpResp.bTooLarge)
  {
    dao_sb_free(&stUpResp.stBody);
    dao__proxy_set_err(pstResp, 502, "sidecar_too_large", "sidecar response exceeded 16 MiB limit");
    return;
  }
  if (DM_TRUE == stUpResp.bTimedOut)
  {
    dao_sb_free(&stUpResp.stBody);
    dao__proxy_set_err(pstResp, 504, "sidecar_timeout", "sidecar request timed out");
    return;
  }
  if (DM_TRUE == stUpResp.bBadGateway)
  {
    dao_sb_free(&stUpResp.stBody);
    dao__proxy_set_err(pstResp, 502, "bad_gateway", "malformed upstream sidecar response");
    return;
  }
  if ((DM_FALSE == stUpResp.bConnected) || (stUpResp.iStatus <= 0))
  {
    dao_sb_free(&stUpResp.stBody);
    dao__proxy_set_err(pstResp, 503, "sidecar_offline", "failed to reach sidecar");
    return;
  }

  pstResp->iStatus = stUpResp.iStatus;
  pstResp->bNoSniff = DM_TRUE;
  if ('\0' != stUpResp.acContentType[0])
  {
    (void)snprintf(pstResp->acContentType, sizeof(pstResp->acContentType), "%s",
                   stUpResp.acContentType);
  }
  else
  {
    (void)snprintf(pstResp->acContentType, sizeof(pstResp->acContentType),
                   "application/octet-stream");
  }
  if (stUpResp.stBody.uLen > 0u)
  {
    (void)dao_sb_append_n(&pstResp->stBody, stUpResp.stBody.pcData, stUpResp.stBody.uLen);
  }
  dao_sb_free(&stUpResp.stBody);
  return;
}

/* ==========================================================================
 * 侧车按需自动拉起与随父进程优雅回收托管器（纯 DM v3.4.1，零平台宏）
 * ========================================================================== */

#define DAO__SC_READY_TIMEOUT_MS 5000u
#define DAO__SC_POLL_INTERVAL_MS 100u
#define DAO__SC_COOLDOWN_MS 3000
#define DAO__SC_REAP_GRACE_MS 1500u
#define DAO__SC_MAX_ATTEMPTS 3u
#define DAO__SC_EARLY_EXIT_MS 500

typedef struct dao__sidecar_slot
{
  dao_sidecar_mgr_st *pstMgr;
  dao_sidecar_kind_et eKind;
  bool_t bOwned;
  bool_t bLaunching;
  bool_t bSpawnPending;
  bool_t bSpawnDone;
  bool_t bSpawnOk;
  bool_t bProcOpen;
  bool_t bProcClosing;
  bool_t bPipeOpen;
  bool_t bPipeClosing;
  bool_t bExited;
  uint16 u16Port;
  int64 i64ExitCode;
  int64 i64CooldownUntilMs;
  char acBin[512];
  char acDataDir[512];
  char acProjectsRoot[512];
  char acLastErr[128];
  dm_process_st stProc;
  dm_pipe_st stStdinPipe;
} dao__sidecar_slot_st;

struct dao_sidecar_mgr
{
  dm_loop_st *pstLoop;
  char acRoot[512];
  bool_t bNoAuto;
  bool_t bShuttingDown;
  bool_t bAsyncOpen;
  bool_t bReapTimerOpen;
  bool_t bReapTimerClosing;
  dm_mutex_t stLock;
  dm_cond_t stCond;
  dm_async_st stAsync;
  dm_timer_st stReapTimer;
  dao__sidecar_slot_st astSlots[2];
};

static bool_t dao__sc_env_disabled(void)
{
  char acEnv[32];

  if (DM_OK != dao_plat_getenv("DAO_SERVE_NO_AUTO_SIDECAR", acEnv, sizeof(acEnv)))
  {
    return DM_FALSE;
  }
  return ((0 == strcmp(acEnv, "1")) || (0 == dao_strcasecmp(acEnv, "true"))) ? DM_TRUE : DM_FALSE;
}

static uint16 dao__sc_pick_free_port(void)
{
  dm_loop_st stLoop;
  dm_tcp_st stTcp;
  struct sockaddr_in stAddr;
  struct sockaddr_in stBound;
  int iBoundLen = (int)sizeof(stBound);
  uint16 u16Port = 0u;

  if (0 != dm_loop_init(&stLoop))
  {
    return 0u;
  }
  if (0 == dm_tcp_init(&stLoop, &stTcp))
  {
    (void)dm_ip4_addr("127.0.0.1", 0, &stAddr);
    if (0 == dm_tcp_bind(&stTcp, (const struct sockaddr *)&stAddr, 0u))
    {
      memset(&stBound, 0, sizeof(stBound));
      if (0 == dm_tcp_getsockname(&stTcp, (struct sockaddr *)&stBound, &iBoundLen))
      {
        u16Port = (uint16)ntohs(stBound.sin_port);
      }
    }
    dm_close((dm_handle_st *)&stTcp, NULL);
    (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  }
  (void)dm_loop_close(&stLoop);
  return u16Port;
}

static void dao__sc_resolve_bin(dm_in dao_sidecar_kind_et eKind, dm_out char *pcOut,
                                dm_in size_t uOutSz)
{
  const char *pcEnvKey = (DAO_SIDECAR_CODE == eKind) ? "DAO_CODE_BIN" : "DAO_VIDEO_BIN";
  const char *pcBaseName = (DAO_SIDECAR_CODE == eKind) ? "dao-code" : "dao-video";
  char acEnv[512];
  dao_sb_st stSelf;
  dao_sb_st stDir;
  dao_sb_st stCand;
  const char *pcSep = NULL;

  pcOut[0] = '\0';
  if ((DM_OK == dao_plat_getenv(pcEnvKey, acEnv, sizeof(acEnv))) && ('\0' != acEnv[0]) &&
      (DM_TRUE == dao_plat_path_is_file(acEnv)))
  {
    (void)snprintf(pcOut, uOutSz, "%s", acEnv);
    return;
  }

  dao_sb_init(&stSelf);
  dao_sb_init(&stDir);
  dao_sb_init(&stCand);
  if ((DM_TRUE == dao_plat_self_exe_path(&stSelf)) && (stSelf.uLen > 0u))
  {
    pcSep = dao_path_last_sep(stSelf.pcData);
    if ((NULL != pcSep) && (pcSep > stSelf.pcData))
    {
      (void)dao_sb_append_n(&stDir, stSelf.pcData, (size_t)(pcSep - stSelf.pcData));
      (void)dao_plat_path_join(&stCand, stDir.pcData, pcBaseName);
      if (DM_TRUE == dao_plat_path_is_file(stCand.pcData))
      {
        (void)snprintf(pcOut, uOutSz, "%s", stCand.pcData);
      }
      else
      {
        (void)dao_sb_append(&stCand, ".exe");
        if (DM_TRUE == dao_plat_path_is_file(stCand.pcData))
        {
          (void)snprintf(pcOut, uOutSz, "%s", stCand.pcData);
        }
      }
    }
  }
  dao_sb_free(&stCand);
  dao_sb_free(&stDir);
  dao_sb_free(&stSelf);

  if ('\0' == pcOut[0])
  {
    (void)snprintf(pcOut, uOutSz, "%s", pcBaseName);
  }
  return;
}

static void dao__sc_resolve_video_projects_root(dm_in const char *pcRoot, dm_out char *pcOut,
                                                dm_in size_t uOutSz)
{
  char acEnv[512];
  dao_json_st *pstCfg = NULL;

  pcOut[0] = '\0';
  if ((DM_OK == dao_plat_getenv("DAO_VIDEO_PROJECTS_ROOT", acEnv, sizeof(acEnv))) &&
      ('\0' != acEnv[0]) && (DM_TRUE == dao_plat_path_is_dir(acEnv)))
  {
    (void)snprintf(pcOut, uOutSz, "%s", acEnv);
    return;
  }
  pstCfg = dao__load_video_host_cfg(pcRoot);
  if (NULL != pstCfg)
  {
    static const char *const s_apcKeys[3] = {"projects_root", "video_root", "work_root"};
    size_t uIdx = 0u;
    for (uIdx = 0u; uIdx < 3u; uIdx++)
    {
      const dao_json_st *pstVal = dao_json_obj_get(pstCfg, s_apcKeys[uIdx]);
      if ((NULL != pstVal) && (DAO_JSON_STR == pstVal->eType) && ('\0' != pstVal->u.pcStr[0]) &&
          (DM_TRUE == dao_plat_path_is_dir(pstVal->u.pcStr)))
      {
        (void)snprintf(pcOut, uOutSz, "%s", pstVal->u.pcStr);
        break;
      }
    }
    dao_json_free(pstCfg);
  }
  return;
}

static void dao__sc_reap_timer_closed_cb(dm_io dm_handle_st *pstHandle)
{
  dao_sidecar_mgr_st *pstMgr = (dao_sidecar_mgr_st *)dm_handle_get_data(pstHandle);

  if (NULL != pstMgr)
  {
    pstMgr->bReapTimerOpen = DM_FALSE;
    pstMgr->bReapTimerClosing = DM_FALSE;
  }
  return;
}

static void dao__sc_maybe_stop_reap_timer(dm_io dao_sidecar_mgr_st *pstMgr)
{
  if ((NULL == pstMgr) || (DM_FALSE == pstMgr->bReapTimerOpen) ||
      (DM_TRUE == pstMgr->bReapTimerClosing))
  {
    return;
  }
  if ((DM_FALSE == pstMgr->astSlots[0].bProcOpen) && (DM_FALSE == pstMgr->astSlots[1].bProcOpen))
  {
    pstMgr->bReapTimerClosing = DM_TRUE;
    (void)dm_timer_stop(&pstMgr->stReapTimer);
    dm_close((dm_handle_st *)&pstMgr->stReapTimer, dao__sc_reap_timer_closed_cb);
  }
  return;
}

static void dao__sc_proc_closed_cb(dm_io dm_handle_st *pstHandle)
{
  dao__sidecar_slot_st *pstSlot = (dao__sidecar_slot_st *)dm_handle_get_data(pstHandle);

  if (NULL != pstSlot)
  {
    dao_sidecar_mgr_st *pstMgr = pstSlot->pstMgr;
    dm_mutex_lock(&pstMgr->stLock);
    pstSlot->bProcOpen = DM_FALSE;
    pstSlot->bProcClosing = DM_FALSE;
    dm_cond_broadcast(&pstMgr->stCond);
    dm_mutex_unlock(&pstMgr->stLock);
    dao__sc_maybe_stop_reap_timer(pstMgr);
  }
  return;
}

static void dao__sc_pipe_closed_cb(dm_io dm_handle_st *pstHandle)
{
  dao__sidecar_slot_st *pstSlot = (dao__sidecar_slot_st *)dm_handle_get_data(pstHandle);

  if (NULL != pstSlot)
  {
    dao_sidecar_mgr_st *pstMgr = pstSlot->pstMgr;
    dm_mutex_lock(&pstMgr->stLock);
    pstSlot->bPipeOpen = DM_FALSE;
    pstSlot->bPipeClosing = DM_FALSE;
    dm_cond_broadcast(&pstMgr->stCond);
    dm_mutex_unlock(&pstMgr->stLock);
  }
  return;
}

static void dao__sc_exit_cb(dm_io dm_process_st *pstProc, dm_in int64_t i64ExitStatus,
                            dm_in int iTermSig)
{
  dao__sidecar_slot_st *pstSlot = (dao__sidecar_slot_st *)dm_handle_get_data((dm_handle_st *)pstProc);

  (void)iTermSig;
  if (NULL == pstSlot)
  {
    return;
  }
  dm_mutex_lock(&pstSlot->pstMgr->stLock);
  pstSlot->bExited = DM_TRUE;
  pstSlot->bOwned = DM_FALSE;
  pstSlot->i64ExitCode = (int64)i64ExitStatus;
  dm_cond_broadcast(&pstSlot->pstMgr->stCond);
  dm_mutex_unlock(&pstSlot->pstMgr->stLock);

  if ((DM_TRUE == pstSlot->bPipeOpen) && (DM_FALSE == pstSlot->bPipeClosing))
  {
    pstSlot->bPipeClosing = DM_TRUE;
    dm_close((dm_handle_st *)&pstSlot->stStdinPipe, dao__sc_pipe_closed_cb);
  }
  if ((DM_TRUE == pstSlot->bProcOpen) && (DM_FALSE == pstSlot->bProcClosing))
  {
    pstSlot->bProcClosing = DM_TRUE;
    dm_close((dm_handle_st *)&pstSlot->stProc, dao__sc_proc_closed_cb);
  }
  return;
}

static void dao__sc_reap_timer_cb(dm_io dm_timer_st *pstTimer)
{
  dao_sidecar_mgr_st *pstMgr = (dao_sidecar_mgr_st *)dm_handle_get_data((dm_handle_st *)pstTimer);
  size_t uIdx = 0u;

  if (NULL == pstMgr)
  {
    return;
  }
  for (uIdx = 0u; uIdx < 2u; uIdx++)
  {
    dao__sidecar_slot_st *pstSlot = &pstMgr->astSlots[uIdx];
    if ((DM_TRUE == pstSlot->bProcOpen) && (DM_FALSE == pstSlot->bProcClosing) &&
        (DM_FALSE == pstSlot->bExited))
    {
      int iPid = (int)pstSlot->stProc.pid;
      if (iPid > 1)
      {
        (void)dm_proc_kill_tree(iPid);
      }
    }
  }
  if ((DM_TRUE == pstMgr->bReapTimerOpen) && (DM_FALSE == pstMgr->bReapTimerClosing))
  {
    pstMgr->bReapTimerClosing = DM_TRUE;
    (void)dm_timer_stop(&pstMgr->stReapTimer);
    dm_close((dm_handle_st *)&pstMgr->stReapTimer, dao__sc_reap_timer_closed_cb);
  }
  return;
}

static void dao__sc_spawn_one(dm_io dao__sidecar_slot_st *pstSlot)
{
  dao_sidecar_mgr_st *pstMgr = pstSlot->pstMgr;
  uint16 u16Port = 0u;
  char acPort[16];
  char *apcArgv[10];
  size_t uArg = 0u;
  dm_process_options_st stOpt;
  dm_stdio_container_st astStdio[3];
  int iRc = -1;

  u16Port = dao__sc_pick_free_port();
  if (0u == u16Port)
  {
    dm_mutex_lock(&pstMgr->stLock);
    pstSlot->bSpawnOk = DM_FALSE;
    pstSlot->bSpawnDone = DM_TRUE;
    (void)snprintf(pstSlot->acLastErr, sizeof(pstSlot->acLastErr), "sidecar_port_alloc_failed");
    dm_cond_broadcast(&pstMgr->stCond);
    dm_mutex_unlock(&pstMgr->stLock);
    return;
  }
  (void)snprintf(acPort, sizeof(acPort), "%u", (unsigned int)u16Port);

  memset(apcArgv, 0, sizeof(apcArgv));
  apcArgv[uArg++] = pstSlot->acBin;
  if (DAO_SIDECAR_CODE == pstSlot->eKind)
  {
    if ('\0' != pstSlot->acDataDir[0])
    {
      (void)dm_fs_mkdir_p(pstSlot->acDataDir, 0755);
      apcArgv[uArg++] = "--data-dir";
      apcArgv[uArg++] = pstSlot->acDataDir;
    }
    apcArgv[uArg++] = "serve";
    apcArgv[uArg++] = "--port";
    apcArgv[uArg++] = acPort;
    apcArgv[uArg++] = "--exit-on-stdin-eof";
  }
  else
  {
    apcArgv[uArg++] = "serve";
    apcArgv[uArg++] = "--port";
    apcArgv[uArg++] = acPort;
    if ('\0' != pstSlot->acProjectsRoot[0])
    {
      apcArgv[uArg++] = "--projects-root";
      apcArgv[uArg++] = pstSlot->acProjectsRoot;
    }
    apcArgv[uArg++] = "--exit-on-stdin-eof";
  }
  apcArgv[uArg] = NULL;

  if (0 != dm_pipe_init(pstMgr->pstLoop, &pstSlot->stStdinPipe, 0))
  {
    dm_mutex_lock(&pstMgr->stLock);
    pstSlot->bSpawnOk = DM_FALSE;
    pstSlot->bSpawnDone = DM_TRUE;
    (void)snprintf(pstSlot->acLastErr, sizeof(pstSlot->acLastErr), "sidecar_pipe_init_failed");
    dm_cond_broadcast(&pstMgr->stCond);
    dm_mutex_unlock(&pstMgr->stLock);
    return;
  }
  dm_handle_set_data((dm_handle_st *)&pstSlot->stStdinPipe, pstSlot);
  pstSlot->bPipeOpen = DM_TRUE;
  pstSlot->bPipeClosing = DM_FALSE;

  /* D1-R1: stdio[0]=PIPE(readable) 保活/EOF；stdio[1..2]=DM_IGNORE 防 64 KB 反压死锁 */
  memset(astStdio, 0, sizeof(astStdio));
  astStdio[0].flags = DM_CREATE_PIPE | DM_READABLE_PIPE;
  astStdio[0].data.stream = (dm_stream_st *)&pstSlot->stStdinPipe;
  astStdio[1].flags = DM_IGNORE;
  astStdio[2].flags = DM_IGNORE;

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.file = pstSlot->acBin;
  stOpt.args = apcArgv;
  stOpt.stdio_count = 3;
  stOpt.stdio = astStdio;
  stOpt.exit_cb = dao__sc_exit_cb;

  dm_handle_set_data((dm_handle_st *)&pstSlot->stProc, pstSlot);
  iRc = dm_spawn(pstMgr->pstLoop, &pstSlot->stProc, &stOpt);
  if (0 != iRc)
  {
    pstSlot->bPipeClosing = DM_TRUE;
    dm_close((dm_handle_st *)&pstSlot->stStdinPipe, dao__sc_pipe_closed_cb);
    dm_mutex_lock(&pstMgr->stLock);
    pstSlot->bSpawnOk = DM_FALSE;
    pstSlot->bSpawnDone = DM_TRUE;
    (void)snprintf(pstSlot->acLastErr, sizeof(pstSlot->acLastErr), "sidecar_binary_missing");
    dm_cond_broadcast(&pstMgr->stCond);
    dm_mutex_unlock(&pstMgr->stLock);
    return;
  }

  dm_mutex_lock(&pstMgr->stLock);
  pstSlot->bOwned = DM_TRUE;
  pstSlot->bProcOpen = DM_TRUE;
  pstSlot->bProcClosing = DM_FALSE;
  pstSlot->bExited = DM_FALSE;
  pstSlot->u16Port = u16Port;
  pstSlot->bSpawnOk = DM_TRUE;
  pstSlot->bSpawnDone = DM_TRUE;
  dm_cond_broadcast(&pstMgr->stCond);
  dm_mutex_unlock(&pstMgr->stLock);
  return;
}

static void dao__sc_async_cb(dm_io dm_async_st *pstAsync)
{
  dao_sidecar_mgr_st *pstMgr = (dao_sidecar_mgr_st *)dm_handle_get_data((dm_handle_st *)pstAsync);
  size_t uIdx = 0u;

  if (NULL == pstMgr)
  {
    return;
  }
  for (uIdx = 0u; uIdx < 2u; uIdx++)
  {
    dao__sidecar_slot_st *pstSlot = &pstMgr->astSlots[uIdx];
    bool_t bPending = DM_FALSE;
    bool_t bShut = DM_FALSE;

    dm_mutex_lock(&pstMgr->stLock);
    bShut = pstMgr->bShuttingDown;
    if (DM_TRUE == pstSlot->bSpawnPending)
    {
      pstSlot->bSpawnPending = DM_FALSE;
      if ((DM_TRUE == bShut) || (DM_TRUE == pstSlot->bProcOpen) || (DM_TRUE == pstSlot->bPipeOpen))
      {
        pstSlot->bSpawnOk = DM_FALSE;
        pstSlot->bSpawnDone = DM_TRUE;
        (void)snprintf(pstSlot->acLastErr, sizeof(pstSlot->acLastErr),
                       (DM_TRUE == bShut) ? "server_shutting_down" : "sidecar_slot_busy");
        dm_cond_broadcast(&pstMgr->stCond);
      }
      else
      {
        bPending = DM_TRUE;
      }
    }
    dm_mutex_unlock(&pstMgr->stLock);

    if (DM_TRUE == bPending)
    {
      dao__sc_spawn_one(pstSlot);
    }
  }
  return;
}

dao_sidecar_mgr_st *dao_serve_sidecar_mgr_init(dm_io void *pvLoop, dm_in const char *pcRoot,
                                               dm_in bool_t bNoAutoSidecar)
{
  dm_loop_st *pstLoop = (dm_loop_st *)pvLoop;
  dao_sidecar_mgr_st *pstMgr = NULL;

  if (NULL == pstLoop)
  {
    return NULL;
  }
  pstMgr = (dao_sidecar_mgr_st *)dao_mem_calloc(1u, sizeof(*pstMgr), DAO_MEM_TAG_HTTP);
  if (NULL == pstMgr)
  {
    return NULL;
  }
  pstMgr->pstLoop = pstLoop;
  pstMgr->bNoAuto = (DM_TRUE == bNoAutoSidecar) ? DM_TRUE : dao__sc_env_disabled();
  if (NULL != pcRoot)
  {
    (void)snprintf(pstMgr->acRoot, sizeof(pstMgr->acRoot), "%s", pcRoot);
  }
  if (0 != dm_mutex_init(&pstMgr->stLock))
  {
    dao_mem_free(pstMgr);
    return NULL;
  }
  if (0 != dm_cond_init(&pstMgr->stCond))
  {
    dm_mutex_destroy(&pstMgr->stLock);
    dao_mem_free(pstMgr);
    return NULL;
  }
  if (0 != dm_async_init(pstLoop, &pstMgr->stAsync, dao__sc_async_cb))
  {
    dm_cond_destroy(&pstMgr->stCond);
    dm_mutex_destroy(&pstMgr->stLock);
    dao_mem_free(pstMgr);
    return NULL;
  }
  dm_handle_set_data((dm_handle_st *)&pstMgr->stAsync, pstMgr);
  pstMgr->bAsyncOpen = DM_TRUE;
  pstMgr->astSlots[0].pstMgr = pstMgr;
  pstMgr->astSlots[0].eKind = DAO_SIDECAR_CODE;
  pstMgr->astSlots[1].pstMgr = pstMgr;
  pstMgr->astSlots[1].eKind = DAO_SIDECAR_VIDEO;
  return pstMgr;
}

void dao_serve_sidecar_shutdown_begin(dm_io dao_sidecar_mgr_st *pstMgr)
{
  bool_t bHasLiveProc = DM_FALSE;
  size_t uIdx = 0u;

  if (NULL == pstMgr)
  {
    return;
  }
  dm_mutex_lock(&pstMgr->stLock);
  pstMgr->bShuttingDown = DM_TRUE;
  for (uIdx = 0u; uIdx < 2u; uIdx++)
  {
    if (DM_TRUE == pstMgr->astSlots[uIdx].bSpawnPending)
    {
      pstMgr->astSlots[uIdx].bSpawnPending = DM_FALSE;
      pstMgr->astSlots[uIdx].bSpawnOk = DM_FALSE;
      pstMgr->astSlots[uIdx].bSpawnDone = DM_TRUE;
    }
  }
  dm_cond_broadcast(&pstMgr->stCond);
  dm_mutex_unlock(&pstMgr->stLock);

  for (uIdx = 0u; uIdx < 2u; uIdx++)
  {
    dao__sidecar_slot_st *pstSlot = &pstMgr->astSlots[uIdx];
    if ((DM_TRUE == pstSlot->bPipeOpen) && (DM_FALSE == pstSlot->bPipeClosing))
    {
      pstSlot->bPipeClosing = DM_TRUE;
      dm_close((dm_handle_st *)&pstSlot->stStdinPipe, dao__sc_pipe_closed_cb);
    }
    if ((DM_TRUE == pstSlot->bProcOpen) && (DM_FALSE == pstSlot->bExited))
    {
      bHasLiveProc = DM_TRUE;
    }
  }
  if ((DM_TRUE == bHasLiveProc) && (DM_FALSE == pstMgr->bReapTimerOpen) &&
      (0 == dm_timer_init(pstMgr->pstLoop, &pstMgr->stReapTimer)))
  {
    dm_handle_set_data((dm_handle_st *)&pstMgr->stReapTimer, pstMgr);
    pstMgr->bReapTimerOpen = DM_TRUE;
    pstMgr->bReapTimerClosing = DM_FALSE;
    (void)dm_timer_start(&pstMgr->stReapTimer, dao__sc_reap_timer_cb, DAO__SC_REAP_GRACE_MS, 0u);
  }
  return;
}

void dao_serve_sidecar_close_async(dm_io dao_sidecar_mgr_st *pstMgr)
{
  bool_t bNeedClose = DM_FALSE;

  if (NULL == pstMgr)
  {
    return;
  }
  dm_mutex_lock(&pstMgr->stLock);
  if (DM_TRUE == pstMgr->bAsyncOpen)
  {
    pstMgr->bAsyncOpen = DM_FALSE;
    bNeedClose = DM_TRUE;
  }
  dm_mutex_unlock(&pstMgr->stLock);
  if (DM_TRUE == bNeedClose)
  {
    dm_close((dm_handle_st *)&pstMgr->stAsync, NULL);
  }
  return;
}

void dao_serve_sidecar_mgr_destroy(dm_io dao_sidecar_mgr_st *pstMgr)
{
  if (NULL == pstMgr)
  {
    return;
  }
  dm_cond_destroy(&pstMgr->stCond);
  dm_mutex_destroy(&pstMgr->stLock);
  dao_mem_free(pstMgr);
  return;
}

bool_t dao_serve_ensure_sidecar(dm_in const dao_serve_opt_st *pstOpt,
                                dm_in dao_sidecar_kind_et eKind, dm_in uint16 u16ExplicitPort,
                                dm_out dao_sidecar_info_st *pstOut)
{
  dao_sidecar_mgr_st *pstMgr = (NULL != pstOpt) ? pstOpt->pstSidecarMgr : NULL;
  dao__sidecar_slot_st *pstSlot = NULL;
  const char *pcEnvPortKey = (DAO_SIDECAR_CODE == eKind) ? "DAO_CODE_PORT" : "DAO_VIDEO_PORT";
  char acEnvPort[32];
  uint16 u16EnvPort = 0u;
  char acBin[512];
  char acDataDir[512];
  char acProjRoot[512];
  uint32 uAttempt = 0u;
  bool_t bReady = DM_FALSE;

  /* 1. 优先复用已在线外部或自起侧车（外部进程绝不接管、绝不误杀） */
  if (DM_TRUE == dao_serve_discover_sidecar(eKind, u16ExplicitPort, pstOut))
  {
    if (NULL != pstMgr)
    {
      dao__sidecar_slot_st *pstOwn = &pstMgr->astSlots[(DAO_SIDECAR_CODE == eKind) ? 0u : 1u];
      dm_mutex_lock(&pstMgr->stLock);
      if ((DM_TRUE == pstOwn->bOwned) && (pstOwn->u16Port == pstOut->u16Port))
      {
        pstOut->bAutoStarted = DM_TRUE;
      }
      dm_mutex_unlock(&pstMgr->stLock);
    }
    return DM_TRUE;
  }
  if ((NULL == pstOpt) || (NULL == pstMgr) || (DM_TRUE == pstOpt->bNoAutoSidecar) ||
      (DM_TRUE == pstMgr->bNoAuto) || (u16ExplicitPort > 0u))
  {
    return DM_FALSE;
  }
  if ((DM_OK == dao_plat_getenv(pcEnvPortKey, acEnvPort, sizeof(acEnvPort))) &&
      (DM_TRUE == dao__parse_port_u16(acEnvPort, &u16EnvPort)) && (u16EnvPort > 0u))
  {
    return DM_FALSE;
  }

  pstSlot = &pstMgr->astSlots[(DAO_SIDECAR_CODE == eKind) ? 0u : 1u];

  /* 2. 单飞防重入 + 纳秒期限 while 循环防虚假唤醒 + 3 秒冷却 */
  dm_mutex_lock(&pstMgr->stLock);
  if (DM_TRUE == pstMgr->bShuttingDown)
  {
    (void)snprintf(pstOut->acLaunchErr, sizeof(pstOut->acLaunchErr), "server_shutting_down");
    dm_mutex_unlock(&pstMgr->stLock);
    return DM_FALSE;
  }
  if (DM_TRUE == pstSlot->bLaunching)
  {
    uint64 u64DeadlineNs = dm_hrtime() + 5500ULL * 1000000ULL;
    while ((DM_TRUE == pstSlot->bLaunching) && (DM_FALSE == pstMgr->bShuttingDown))
    {
      uint64 u64NowNs = dm_hrtime();
      if (u64NowNs >= u64DeadlineNs)
      {
        break;
      }
      (void)dm_cond_timedwait(&pstMgr->stCond, &pstMgr->stLock, u64DeadlineNs - u64NowNs);
    }
    if ('\0' != pstSlot->acLastErr[0])
    {
      (void)snprintf(pstOut->acLaunchErr, sizeof(pstOut->acLaunchErr), "%s", pstSlot->acLastErr);
    }
    dm_mutex_unlock(&pstMgr->stLock);
    if (DM_TRUE == dao_serve_discover_sidecar(eKind, 0u, pstOut))
    {
      pstOut->bAutoStarted = DM_TRUE;
      pstOut->acLaunchErr[0] = '\0';
      return DM_TRUE;
    }
    return DM_FALSE;
  }
  if (dao_plat_now_ms() < pstSlot->i64CooldownUntilMs)
  {
    (void)snprintf(pstOut->acLaunchErr, sizeof(pstOut->acLaunchErr), "%s",
                   ('\0' != pstSlot->acLastErr[0]) ? pstSlot->acLastErr : "sidecar_cooldown");
    dm_mutex_unlock(&pstMgr->stLock);
    return DM_FALSE;
  }
  pstSlot->bLaunching = DM_TRUE;
  pstSlot->acLastErr[0] = '\0';
  dm_mutex_unlock(&pstMgr->stLock);

  /* 双重探测防并发间隙已有外部侧车上线 */
  if (DM_TRUE == dao_serve_discover_sidecar(eKind, 0u, pstOut))
  {
    dm_mutex_lock(&pstMgr->stLock);
    pstSlot->bLaunching = DM_FALSE;
    dm_cond_broadcast(&pstMgr->stCond);
    dm_mutex_unlock(&pstMgr->stLock);
    return DM_TRUE;
  }

  /* 3. 解析二进制与启动参数 */
  acBin[0] = '\0';
  acDataDir[0] = '\0';
  acProjRoot[0] = '\0';
  dao__sc_resolve_bin(eKind, acBin, sizeof(acBin));
  if (DAO_SIDECAR_CODE == eKind)
  {
    char acDataEnv[512];
    if ((DM_OK == dao_plat_getenv("DAO_CODE_DATA_DIR", acDataEnv, sizeof(acDataEnv))) &&
        ('\0' != acDataEnv[0]))
    {
      (void)snprintf(acDataDir, sizeof(acDataDir), "%s", acDataEnv);
    }
    else if ('\0' != pstMgr->acRoot[0])
    {
      dao_sb_st stData;
      dao_sb_init(&stData);
      (void)dao_plat_path_join(&stData, pstMgr->acRoot, "yong/code-flow/data");
      (void)snprintf(acDataDir, sizeof(acDataDir), "%s", stData.pcData);
      dao_sb_free(&stData);
    }
  }
  else
  {
    dao__sc_resolve_video_projects_root(pstMgr->acRoot, acProjRoot, sizeof(acProjRoot));
  }

  /* 4. 最多 3 次撞口重试，每次在主循环拉起后以 100ms 间隔探测至多 5000ms */
  for (uAttempt = 0u; uAttempt < DAO__SC_MAX_ATTEMPTS; uAttempt++)
  {
    bool_t bSpawnOk = DM_FALSE;
    bool_t bShut = DM_FALSE;
    uint16 u16SpawnPort = 0u;
    int64 i64StartMs = 0;

    dm_mutex_lock(&pstMgr->stLock);
    /* 等上一轮退出的句柄 close 回调完成，避免 libuv 复写未关句柄 */
    {
      uint64 u64CleanDl = dm_hrtime() + 1000ULL * 1000000ULL;
      while (((DM_TRUE == pstSlot->bProcOpen) || (DM_TRUE == pstSlot->bPipeOpen)) &&
             (DM_FALSE == pstMgr->bShuttingDown))
      {
        uint64 u64NowNs = dm_hrtime();
        if (u64NowNs >= u64CleanDl)
        {
          break;
        }
        (void)dm_cond_timedwait(&pstMgr->stCond, &pstMgr->stLock, u64CleanDl - u64NowNs);
      }
    }
    if ((DM_TRUE == pstMgr->bShuttingDown) || (DM_FALSE == pstMgr->bAsyncOpen))
    {
      (void)snprintf(pstSlot->acLastErr, sizeof(pstSlot->acLastErr), "server_shutting_down");
      dm_mutex_unlock(&pstMgr->stLock);
      break;
    }
    (void)snprintf(pstSlot->acBin, sizeof(pstSlot->acBin), "%s", acBin);
    (void)snprintf(pstSlot->acDataDir, sizeof(pstSlot->acDataDir), "%s", acDataDir);
    (void)snprintf(pstSlot->acProjectsRoot, sizeof(pstSlot->acProjectsRoot), "%s", acProjRoot);
    pstSlot->bSpawnPending = DM_TRUE;
    pstSlot->bSpawnDone = DM_FALSE;
    pstSlot->bSpawnOk = DM_FALSE;
    pstSlot->bExited = DM_FALSE;
    pstSlot->u16Port = 0u;
    (void)dm_async_send(&pstMgr->stAsync);

    {
      uint64 u64SpawnDl = dm_hrtime() + 2000ULL * 1000000ULL;
      while ((DM_FALSE == pstSlot->bSpawnDone) && (DM_FALSE == pstMgr->bShuttingDown))
      {
        uint64 u64NowNs = dm_hrtime();
        if (u64NowNs >= u64SpawnDl)
        {
          break;
        }
        (void)dm_cond_timedwait(&pstMgr->stCond, &pstMgr->stLock, u64SpawnDl - u64NowNs);
      }
    }
    bSpawnOk = pstSlot->bSpawnOk;
    u16SpawnPort = pstSlot->u16Port;
    bShut = pstMgr->bShuttingDown;
    dm_mutex_unlock(&pstMgr->stLock);

    if ((DM_TRUE == bShut) || (DM_FALSE == bSpawnOk) || (0u == u16SpawnPort))
    {
      break;
    }

    i64StartMs = dao_plat_now_ms();
    for (;;)
    {
      bool_t bExited = DM_FALSE;
      int64 i64Elapsed = dao_plat_now_ms() - i64StartMs;

      dm_mutex_lock(&pstMgr->stLock);
      bShut = pstMgr->bShuttingDown;
      bExited = pstSlot->bExited;
      dm_mutex_unlock(&pstMgr->stLock);

      if (DM_TRUE == bShut)
      {
        dm_mutex_lock(&pstMgr->stLock);
        (void)snprintf(pstSlot->acLastErr, sizeof(pstSlot->acLastErr), "server_shutting_down");
        dm_mutex_unlock(&pstMgr->stLock);
        break;
      }
      if (DM_TRUE == dao_serve_discover_sidecar(eKind, u16SpawnPort, pstOut))
      {
        pstOut->bAutoStarted = DM_TRUE;
        pstOut->acLaunchErr[0] = '\0';
        bReady = DM_TRUE;
        break;
      }
      if (DM_TRUE == bExited)
      {
        if ((i64Elapsed < DAO__SC_EARLY_EXIT_MS) && (uAttempt + 1u < DAO__SC_MAX_ATTEMPTS))
        {
          break; /* 撞口早退，自动换空闲端口重试 */
        }
        dm_mutex_lock(&pstMgr->stLock);
        (void)snprintf(pstSlot->acLastErr, sizeof(pstSlot->acLastErr), "sidecar_exited_early");
        dm_mutex_unlock(&pstMgr->stLock);
        uAttempt = DAO__SC_MAX_ATTEMPTS;
        break;
      }
      if (i64Elapsed >= (int64)DAO__SC_READY_TIMEOUT_MS)
      {
        dm_mutex_lock(&pstMgr->stLock);
        (void)snprintf(pstSlot->acLastErr, sizeof(pstSlot->acLastErr), "sidecar_start_timeout");
        dm_mutex_unlock(&pstMgr->stLock);
        uAttempt = DAO__SC_MAX_ATTEMPTS;
        break;
      }
      dm_sleep(DAO__SC_POLL_INTERVAL_MS);
    }
    if (DM_TRUE == bReady)
    {
      break;
    }
  }

  dm_mutex_lock(&pstMgr->stLock);
  if (DM_FALSE == bReady)
  {
    pstSlot->i64CooldownUntilMs = dao_plat_now_ms() + DAO__SC_COOLDOWN_MS;
    if ('\0' == pstSlot->acLastErr[0])
    {
      (void)snprintf(pstSlot->acLastErr, sizeof(pstSlot->acLastErr), "sidecar_launch_failed");
    }
    (void)snprintf(pstOut->acLaunchErr, sizeof(pstOut->acLaunchErr), "%s", pstSlot->acLastErr);
  }
  pstSlot->bLaunching = DM_FALSE;
  dm_cond_broadcast(&pstMgr->stCond);
  dm_mutex_unlock(&pstMgr->stLock);
  return bReady;
}
