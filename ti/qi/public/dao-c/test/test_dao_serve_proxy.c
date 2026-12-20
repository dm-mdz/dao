/**
 ******************************************************************************
 * @file    test_dao_serve_proxy.c
 * @author  dao
 * @version 0.2.0
 * @brief   W6 阶段一专项验收测试：dao serve 侧车自动发现、/api/flow-panels 探活与
 *          /api/ext/{code,video}/... 鉴权反向代理 + 安全门禁 + 二进制透传 + 0 泄漏。
 *
 * 契约：
 * - 纯 DM v3.4.1 原语（dm_loop_st / dm_tcp_st / dm_spawn / dm_thread_t），零 OS 套接字头文件；
 * - 独立隔离 DAO_LOCAL_DIR，绝不污染宿主 ~/.dao-local。
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/adapter.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <ctype.h>  /* isdigit */
#include <signal.h> /* SIGTERM */
#include <stdio.h>  /* fprintf / printf / snprintf */
#include <stdlib.h> /* getenv / setenv / strtol / unsetenv */
#include <string.h> /* memcmp / memcpy / memset / strchr / strcmp / strlen / strncmp / strstr */

static int s_iPass = 0;
static int s_iFail = 0;

#define CHECK(cond, msg)                                                                           \
  do                                                                                               \
  {                                                                                                \
    if (cond)                                                                                      \
    {                                                                                              \
      s_iPass++;                                                                                   \
    }                                                                                              \
    else                                                                                           \
    {                                                                                              \
      s_iFail++;                                                                                   \
      (void)fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg));                      \
    }                                                                                              \
  } while (0)

static const unsigned char s_auSamplePng[24] = {
    0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au, 0x00u, 0x00u, 0x00u, 0x0Du,
    'I',   'H', 'D', 'R', 0x00u, 0x00u, 0x00u, 0x01u, 0x00u, 0xFFu, 0x55u, 0xAAu};

/* ==========================================================================
 * 路径与环境变量辅助
 * ========================================================================== */

static bool_t dao__make_tmp_dir(dm_in const char *pcTag, dm_out char *pcOut, dm_in size_t uOutSz)
{
  char acTmp[512];
  size_t uSz = sizeof(acTmp);
  uint64 u64Now = dm_hrtime();

  int iWr = 0;

  if (0 != dm_os_tmpdir(acTmp, &uSz))
  {
    return DM_FALSE;
  }
  iWr = snprintf(pcOut, uOutSz, "%s/%s_%llu", acTmp, pcTag, (unsigned long long)u64Now);
  if ((iWr < 0) || ((size_t)iWr >= uOutSz))
  {
    return DM_FALSE;
  }
  return (DM_OK == dm_fs_mkdir_p(pcOut, 0755)) ? DM_TRUE : DM_FALSE;
}

static void dao__write_text(dm_in const char *pcBase, dm_in const char *pcRel,
                            dm_in const char *pcText)
{
  dao_sb_st stPath;
  const char *pcSep = NULL;

  dao_sb_init(&stPath);
  (void)dao_plat_path_join(&stPath, pcBase, pcRel);
  pcSep = dao_path_last_sep(stPath.pcData);
  if (NULL != pcSep)
  {
    dao_sb_st stDir;
    dao_sb_init(&stDir);
    (void)dao_sb_append_n(&stDir, stPath.pcData, (size_t)(pcSep - stPath.pcData));
    (void)dm_fs_mkdir_p(stDir.pcData, 0755);
    dao_sb_free(&stDir);
  }
  (void)dm_fs_write_atomic(stPath.pcData, pcText, strlen(pcText), 0644);
  dao_sb_free(&stPath);
  return;
}

static void dao__set_env(dm_in const char *pcKey, dm_in const char *pcVal)
{
#ifdef _WIN32
  (void)_putenv_s(pcKey, (NULL != pcVal) ? pcVal : "");
#else
  if (NULL != pcVal)
  {
    (void)setenv(pcKey, pcVal, 1);
  }
  else
  {
    (void)unsetenv(pcKey);
  }
#endif
  return;
}

static void dao__alloc_cb(dm_io dm_handle_st *pstH, dm_in size_t uSug, dm_out dm_buf_st *pstBuf)
{
  size_t uLen = (uSug > 8192u) ? 8192u : uSug;

  (void)pstH;
  if (0u == uLen)
  {
    uLen = 8192u;
  }
  pstBuf->base = (char *)dao_mem_alloc(uLen, DAO_MEM_TAG_UTIL);
  pstBuf->len = (NULL != pstBuf->base) ? (unsigned int)uLen : 0u;
  return;
}

/* ==========================================================================
 * 纯 DM 进程内模拟侧车服务器（mock dao-code / dao-video）
 * ========================================================================== */

typedef struct dao__mock_srv dao__mock_srv_st;

typedef struct dao__mock_conn
{
  dm_tcp_st stTcp;
  dao__mock_srv_st *pstSrv;
  dao_sb_st stRx;
  bool_t bClosing;
} dao__mock_conn_st;

typedef struct dao__mock_write
{
  dm_write_st stReq;
  dao__mock_conn_st *pstConn;
  char *pcBuf;
} dao__mock_write_st;

struct dao__mock_srv
{
  const char *pcService;
  const char *pcToken;
  uint16 u16Port;
  dm_thread_t tThread;
  dm_mutex_t tMu;
  dm_cond_t tCond;
  bool_t bReady;
  bool_t bFailed;
  bool_t bStopReq;
  dm_loop_st stLoop;
  dm_tcp_st stListener;
  dm_async_st stStopAsync;
};

static void dao__mock_conn_closed(dm_io dm_handle_st *pstH)
{
  dao__mock_conn_st *pstC = (dao__mock_conn_st *)dm_handle_get_data(pstH);

  if (NULL != pstC)
  {
    dao_sb_free(&pstC->stRx);
    dao_mem_free(pstC);
  }
  return;
}

static void dao__mock_conn_close(dm_io dao__mock_conn_st *pstC)
{
  if ((NULL != pstC) && (DM_FALSE == pstC->bClosing))
  {
    pstC->bClosing = DM_TRUE;
    (void)dm_read_stop((dm_stream_st *)&pstC->stTcp);
    dm_close((dm_handle_st *)&pstC->stTcp, dao__mock_conn_closed);
  }
  return;
}

static void dao__mock_write_done(dm_io dm_write_st *pstReq, dm_in int iStatus)
{
  dao__mock_write_st *pstW = (dao__mock_write_st *)dm_req_get_data((dm_req_st *)pstReq);
  dao__mock_conn_st *pstC = (NULL != pstW) ? pstW->pstConn : NULL;

  (void)iStatus;
  if (NULL != pstW)
  {
    dao_mem_free(pstW->pcBuf);
    dao_mem_free(pstW);
  }
  dao__mock_conn_close(pstC);
  return;
}

static void dao__mock_send(dm_io dao__mock_conn_st *pstC, dm_in int iStatus, dm_in const char *pcCt,
                           dm_in const char *pcBody, dm_in size_t uBodyLen)
{
  dao_sb_st stWire;
  dao__mock_write_st *pstW = NULL;
  dm_buf_st stBuf;
  char acHead[256];

  dao_sb_init(&stWire);
  (void)snprintf(acHead, sizeof(acHead),
                 "HTTP/1.1 %d OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                 "Connection: close\r\n\r\n",
                 iStatus, pcCt, uBodyLen);
  (void)dao_sb_append(&stWire, acHead);
  if ((uBodyLen > 0u) && (NULL != pcBody))
  {
    (void)dao_sb_append_n(&stWire, pcBody, uBodyLen);
  }
  pstW = (dao__mock_write_st *)dao_mem_calloc(1u, sizeof(*pstW), DAO_MEM_TAG_UTIL);
  pstW->pstConn = pstC;
  pstW->pcBuf = stWire.pcData;
  dm_req_set_data((dm_req_st *)&pstW->stReq, pstW);
  stBuf = dm_buf_init(pstW->pcBuf, (unsigned int)stWire.uLen);
  (void)dm_read_stop((dm_stream_st *)&pstC->stTcp);
  if (0 != dm_write(&pstW->stReq, (dm_stream_st *)&pstC->stTcp, &stBuf, 1u, dao__mock_write_done))
  {
    dao_mem_free(pstW->pcBuf);
    dao_mem_free(pstW);
    dao__mock_conn_close(pstC);
  }
  return;
}

static void dao__mock_find_hdr(dm_in const char *pcHdrs, dm_in size_t uHdrLen,
                               dm_in const char *pcName, dm_out char *pcOut, dm_in size_t uOutSz)
{
  size_t uNLen = strlen(pcName);
  size_t uPos = 0u;

  pcOut[0] = '\0';
  while (uPos < uHdrLen)
  {
    const char *pcCr = (const char *)memchr(pcHdrs + uPos, '\r', uHdrLen - uPos);
    size_t uLLen = (NULL != pcCr) ? (size_t)(pcCr - (pcHdrs + uPos)) : (uHdrLen - uPos);
    if ((uLLen > uNLen + 1u) && (0 == dao_strncasecmp(pcHdrs + uPos, pcName, uNLen)) &&
        (':' == pcHdrs[uPos + uNLen]))
    {
      const char *pcV = pcHdrs + uPos + uNLen + 1u;
      const char *pcEnd = pcHdrs + uPos + uLLen;
      size_t uVLen = 0u;
      while ((pcV < pcEnd) && ((' ' == *pcV) || ('\t' == *pcV)))
      {
        pcV++;
      }
      uVLen = (size_t)(pcEnd - pcV);
      if (uVLen >= uOutSz)
      {
        uVLen = uOutSz - 1u;
      }
      memcpy(pcOut, pcV, uVLen);
      pcOut[uVLen] = '\0';
      return;
    }
    if (NULL == pcCr)
    {
      break;
    }
    uPos = (size_t)(pcCr - pcHdrs) + 2u;
  }
  return;
}

static void dao__mock_send_raw(dm_io dao__mock_conn_st *pstC, dm_in const char *pcRaw,
                               dm_in size_t uRawLen)
{
  dao__mock_write_st *pstW = NULL;
  dm_buf_st stBuf;

  pstW = (dao__mock_write_st *)dao_mem_calloc(1u, sizeof(*pstW), DAO_MEM_TAG_UTIL);
  pstW->pstConn = pstC;
  pstW->pcBuf = dao_strndup_tag(pcRaw, uRawLen, DAO_MEM_TAG_UTIL);
  dm_req_set_data((dm_req_st *)&pstW->stReq, pstW);
  stBuf = dm_buf_init(pstW->pcBuf, (unsigned int)uRawLen);
  (void)dm_read_stop((dm_stream_st *)&pstC->stTcp);
  if (0 != dm_write(&pstW->stReq, (dm_stream_st *)&pstC->stTcp, &stBuf, 1u, dao__mock_write_done))
  {
    dao_mem_free(pstW->pcBuf);
    dao_mem_free(pstW);
    dao__mock_conn_close(pstC);
  }
  return;
}

static void dao__mock_handle_req(dm_io dao__mock_conn_st *pstC, dm_in size_t uHdrEnd,
                                 dm_in size_t uContentLen)
{
  const char *pcData = pstC->stRx.pcData;
  const char *pcSp1 = (const char *)memchr(pcData, ' ', uHdrEnd);
  const char *pcSp2 = (NULL != pcSp1) ? (const char *)memchr(pcSp1 + 1, ' ', uHdrEnd) : NULL;
  char acMeth[16];
  char acTarget[256];
  char acTok[128];
  char acActor[128];
  char acCt[128];
  char acBody[512];
  const char *pcQ = NULL;

  if ((NULL == pcSp1) || (NULL == pcSp2))
  {
    dao__mock_send(pstC, 400, "application/json", "{\"ok\":false}", 12u);
    return;
  }
  (void)snprintf(acMeth, sizeof(acMeth), "%.*s", (int)(pcSp1 - pcData), pcData);
  (void)snprintf(acTarget, sizeof(acTarget), "%.*s", (int)(pcSp2 - (pcSp1 + 1)), pcSp1 + 1);
  dao__mock_find_hdr(pcData, uHdrEnd, "X-Dao-Token", acTok, sizeof(acTok));
  dao__mock_find_hdr(pcData, uHdrEnd, "X-Dao-Actor", acActor, sizeof(acActor));
  dao__mock_find_hdr(pcData, uHdrEnd, "Content-Type", acCt, sizeof(acCt));

  if ((0 == strcmp(acMeth, "GET")) && (0 == strcmp(acTarget, "/api/health")))
  {
    int iLen = snprintf(acBody, sizeof(acBody),
                        "{\"ok\":true,\"service\":\"%s\",\"version\":\"0.2.0\",\"port\":%u}",
                        pstC->pstSrv->pcService, (unsigned int)pstC->pstSrv->u16Port);
    dao__mock_send(pstC, 200, "application/json; charset=utf-8", acBody, (size_t)iLen);
    return;
  }
  if (0 != strcmp(acTok, pstC->pstSrv->pcToken))
  {
    dao__mock_send(pstC, 401, "application/json", "{\"ok\":false,\"code\":\"auth\"}", 26u);
    return;
  }
  if ((0 == strcmp(acMeth, "GET")) && (0 == strcmp(acTarget, "/api/uploads/sample.png")))
  {
    dao__mock_send(pstC, 200, "image/png", (const char *)s_auSamplePng, sizeof(s_auSamplePng));
    return;
  }
  if ((0 == strcmp(acMeth, "GET")) && (0 == strcmp(acTarget, "/api/cases/missing")))
  {
    dao__mock_send(pstC, 404, "application/json", "{\"ok\":false,\"error\":\"not_found\"}", 32u);
    return;
  }
  if ((0 == strcmp(acMeth, "GET")) && (0 == strcmp(acTarget, "/api/runs/unprocessable")))
  {
    dao__mock_send(pstC, 422, "application/json", "{\"ok\":false}", 12u);
    return;
  }
  if ((0 == strcmp(acMeth, "GET")) && (0 == strcmp(acTarget, "/api/runs/bad-chunk-overflow")))
  {
    static const char s_acRaw[] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                                  "ffffffffffffffffffff\r\nabc\r\n0\r\n\r\n";
    dao__mock_send_raw(pstC, s_acRaw, sizeof(s_acRaw) - 1u);
    return;
  }
  if ((0 == strcmp(acMeth, "GET")) && (0 == strcmp(acTarget, "/api/runs/bad-chunk-malformed")))
  {
    static const char s_acRaw[] =
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nZZZ\r\nabc\r\n";
    dao__mock_send_raw(pstC, s_acRaw, sizeof(s_acRaw) - 1u);
    return;
  }
  if ((0 == strcmp(acMeth, "GET")) && (0 == strcmp(acTarget, "/api/runs/bad-trunc-body")))
  {
    static const char s_acRaw[] =
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 100\r\n\r\nshort";
    dao__mock_send_raw(pstC, s_acRaw, sizeof(s_acRaw) - 1u);
    return;
  }
  if ((0 == strcmp(acMeth, "GET")) && (0 == strcmp(acTarget, "/api/runs/bad-dup-cl")))
  {
    static const char s_acRaw[] =
        "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nContent-Length: 10\r\n\r\nhello";
    dao__mock_send_raw(pstC, s_acRaw, sizeof(s_acRaw) - 1u);
    return;
  }
  if ((0 == strcmp(acMeth, "GET")) && (0 == strcmp(acTarget, "/api/runs/bad-huge-hdr")))
  {
    dao_sb_st stHuge;
    char acPad[1024];
    size_t uI = 0u;
    memset(acPad, 'X', sizeof(acPad));
    dao_sb_init(&stHuge);
    (void)dao_sb_append(&stHuge, "HTTP/1.1 200 OK\r\nX-Pad: ");
    for (uI = 0u; uI < 18u; uI++)
    {
      (void)dao_sb_append_n(&stHuge, acPad, sizeof(acPad));
    }
    (void)dao_sb_append(&stHuge, "\r\n\r\n{}");
    dao__mock_send_raw(pstC, stHuge.pcData, stHuge.uLen);
    dao_sb_free(&stHuge);
    return;
  }
  if ((0 == strcmp(acMeth, "POST")) && (0 == strcmp(acTarget, "/api/uploads")))
  {
    int iLen = snprintf(acBody, sizeof(acBody),
                        "{\"ok\":true,\"uploaded\":%zu,\"ct\":\"%s\",\"actor\":\"%s\"}",
                        uContentLen, acCt, acActor);
    dao__mock_send(pstC, 200, "application/json; charset=utf-8", acBody, (size_t)iLen);
    return;
  }
  pcQ = strchr(acTarget, '?');
  {
    int iLen = snprintf(acBody, sizeof(acBody),
                        "{\"ok\":true,\"method\":\"%s\",\"target\":\"%s\",\"query\":\"%s\","
                        "\"actor\":\"%s\",\"body_len\":%zu,\"token_ok\":true}",
                        acMeth, acTarget, (NULL != pcQ) ? (pcQ + 1) : "", acActor, uContentLen);
    dao__mock_send(pstC, 200, "application/json; charset=utf-8", acBody, (size_t)iLen);
  }
  return;
}

static void dao__mock_on_read(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                              dm_in const dm_buf_st *pstBuf)
{
  dao__mock_conn_st *pstC = (dao__mock_conn_st *)dm_handle_get_data((dm_handle_st *)pstS);

  if (iNread > 0)
  {
    size_t uPos = 0u;
    (void)dao_sb_append_n(&pstC->stRx, pstBuf->base, (size_t)iNread);
    dao_mem_free(pstBuf->base);
    for (uPos = 0u; uPos + 3u < pstC->stRx.uLen; uPos++)
    {
      if (0 == memcmp(pstC->stRx.pcData + uPos, "\r\n\r\n", 4u))
      {
        size_t uHdrEnd = uPos + 4u;
        char acCl[32];
        size_t uCl = 0u;
        dao__mock_find_hdr(pstC->stRx.pcData, uHdrEnd, "Content-Length", acCl, sizeof(acCl));
        if ('\0' != acCl[0])
        {
          uCl = (size_t)strtol(acCl, NULL, 10);
        }
        if (pstC->stRx.uLen >= uHdrEnd + uCl)
        {
          dao__mock_handle_req(pstC, uHdrEnd, uCl);
        }
        return;
      }
    }
    return;
  }
  if (NULL != pstBuf->base)
  {
    dao_mem_free(pstBuf->base);
  }
  if (iNread < 0)
  {
    dao__mock_conn_close(pstC);
  }
  return;
}

static void dao__mock_on_conn(dm_io dm_stream_st *pstSrvStream, dm_in int iStatus)
{
  dao__mock_srv_st *pstSrv = (dao__mock_srv_st *)dm_handle_get_data((dm_handle_st *)pstSrvStream);
  dao__mock_conn_st *pstC = NULL;

  if ((iStatus < 0) || (DM_TRUE == pstSrv->bStopReq))
  {
    return;
  }
  pstC = (dao__mock_conn_st *)dao_mem_calloc(1u, sizeof(*pstC), DAO_MEM_TAG_UTIL);
  pstC->pstSrv = pstSrv;
  dao_sb_init(&pstC->stRx);
  (void)dm_tcp_init(&pstSrv->stLoop, &pstC->stTcp);
  dm_handle_set_data((dm_handle_st *)&pstC->stTcp, pstC);
  if (0 != dm_accept(pstSrvStream, (dm_stream_st *)&pstC->stTcp))
  {
    dao__mock_conn_close(pstC);
    return;
  }
  (void)dm_read_start((dm_stream_st *)&pstC->stTcp, dao__alloc_cb, dao__mock_on_read);
  return;
}

static void dao__mock_stop_cb(dm_io dm_async_st *pstAsync)
{
  dao__mock_srv_st *pstSrv = (dao__mock_srv_st *)dm_handle_get_data((dm_handle_st *)pstAsync);

  pstSrv->bStopReq = DM_TRUE;
  dm_close((dm_handle_st *)&pstSrv->stListener, NULL);
  dm_close((dm_handle_st *)&pstSrv->stStopAsync, NULL);
  return;
}

static void dao__mock_thread(dm_io void *pvArg)
{
  dao__mock_srv_st *pstSrv = (dao__mock_srv_st *)pvArg;
  struct sockaddr_in stAddr;
  struct sockaddr_in stBound;
  int iLen = (int)sizeof(stBound);

  (void)dm_loop_init(&pstSrv->stLoop);
  (void)dm_async_init(&pstSrv->stLoop, &pstSrv->stStopAsync, dao__mock_stop_cb);
  dm_handle_set_data((dm_handle_st *)&pstSrv->stStopAsync, pstSrv);
  (void)dm_tcp_init(&pstSrv->stLoop, &pstSrv->stListener);
  dm_handle_set_data((dm_handle_st *)&pstSrv->stListener, pstSrv);
  (void)dm_ip4_addr("127.0.0.1", 0, &stAddr);
  if ((0 != dm_tcp_bind(&pstSrv->stListener, (const struct sockaddr *)&stAddr, 0u)) ||
      (0 != dm_tcp_getsockname(&pstSrv->stListener, (struct sockaddr *)&stBound, &iLen)) ||
      (0 != dm_listen((dm_stream_st *)&pstSrv->stListener, 32, dao__mock_on_conn)))
  {
    dm_mutex_lock(&pstSrv->tMu);
    pstSrv->bFailed = DM_TRUE;
    dm_cond_broadcast(&pstSrv->tCond);
    dm_mutex_unlock(&pstSrv->tMu);
    dm_close((dm_handle_st *)&pstSrv->stListener, NULL);
    dm_close((dm_handle_st *)&pstSrv->stStopAsync, NULL);
    (void)dm_run(&pstSrv->stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&pstSrv->stLoop);
    return;
  }
  dm_mutex_lock(&pstSrv->tMu);
  pstSrv->u16Port = (uint16)ntohs(stBound.sin_port);
  pstSrv->bReady = DM_TRUE;
  dm_cond_broadcast(&pstSrv->tCond);
  dm_mutex_unlock(&pstSrv->tMu);

  (void)dm_run(&pstSrv->stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&pstSrv->stLoop);
  return;
}

static bool_t dao__mock_start(dm_out dao__mock_srv_st *pstSrv, dm_in const char *pcService,
                              dm_in const char *pcToken)
{
  memset(pstSrv, 0, sizeof(*pstSrv));
  pstSrv->pcService = pcService;
  pstSrv->pcToken = pcToken;
  (void)dm_mutex_init(&pstSrv->tMu);
  (void)dm_cond_init(&pstSrv->tCond);
  (void)dm_thread_create(&pstSrv->tThread, dao__mock_thread, pstSrv);
  dm_mutex_lock(&pstSrv->tMu);
  while ((DM_FALSE == pstSrv->bReady) && (DM_FALSE == pstSrv->bFailed))
  {
    dm_cond_wait(&pstSrv->tCond, &pstSrv->tMu);
  }
  dm_mutex_unlock(&pstSrv->tMu);
  return pstSrv->bReady;
}

static void dao__mock_stop(dm_io dao__mock_srv_st *pstSrv)
{
  if (DM_TRUE == pstSrv->bReady)
  {
    (void)dm_async_send(&pstSrv->stStopAsync);
  }
  (void)dm_thread_join(&pstSrv->tThread);
  dm_cond_destroy(&pstSrv->tCond);
  dm_mutex_destroy(&pstSrv->tMu);
  return;
}

/* ==========================================================================
 * 后台 dao serve 子进程辅助 + 纯 DM HTTP 客户端辅助
 * ========================================================================== */

typedef struct dao__child_srv
{
  const char *pcBin;
  const char *pcRoot;
  const char *pcFlow;
  uint16 u16CodePort;
  bool_t bNoAutoSidecar;
  dm_thread_t tThread;
  dm_mutex_t tMu;
  dm_cond_t tCond;
  bool_t bReady;
  bool_t bExited;
  bool_t bFailed;
  uint16 u16Port;
  char acTokenPath[512];
  dao_sb_st stOut;
  dm_process_st stProc;
  dm_pipe_st stStdin;
  dm_pipe_st stStdout;
  dm_async_st stStopAsync;
} dao__child_srv_st;

static void dao__child_read_cb(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                               dm_in const dm_buf_st *pstBuf)
{
  dao__child_srv_st *pstC = (dao__child_srv_st *)dm_handle_get_data((dm_handle_st *)pstS);

  if (iNread > 0)
  {
    (void)dao_sb_append_n(&pstC->stOut, pstBuf->base, (size_t)iNread);
    dao_mem_free(pstBuf->base);
    if ((DM_FALSE == pstC->bReady) && (NULL != pstC->stOut.pcData))
    {
      const char *pcUrl = strstr(pstC->stOut.pcData, "http://127.0.0.1:");
      const char *pcTok = strstr(pstC->stOut.pcData, "token file: ");
      if ((NULL != pcUrl) && (NULL != pcTok))
      {
        const char *pcNl = strchr(pcTok, '\n');
        if (NULL != pcNl)
        {
          size_t uLen = (size_t)(pcNl - (pcTok + 12));
          if ((uLen > 0u) && ('\r' == pcTok[12 + uLen - 1u]))
          {
            uLen--;
          }
          if (uLen >= sizeof(pstC->acTokenPath))
          {
            uLen = sizeof(pstC->acTokenPath) - 1u;
          }
          dm_mutex_lock(&pstC->tMu);
          pstC->u16Port = (uint16)strtol(pcUrl + 17, NULL, 10);
          memcpy(pstC->acTokenPath, pcTok + 12, uLen);
          pstC->acTokenPath[uLen] = '\0';
          pstC->bReady = DM_TRUE;
          dm_cond_broadcast(&pstC->tCond);
          dm_mutex_unlock(&pstC->tMu);
        }
      }
    }
    return;
  }
  if (NULL != pstBuf->base)
  {
    dao_mem_free(pstBuf->base);
  }
  if (iNread < 0)
  {
    dm_close((dm_handle_st *)pstS, NULL);
  }
  return;
}

static void dao__child_exit_cb(dm_io dm_process_st *pstP, dm_in int64 i64Stat, dm_in int iSig)
{
  dao__child_srv_st *pstC = (dao__child_srv_st *)dm_handle_get_data((dm_handle_st *)pstP);

  (void)i64Stat;
  (void)iSig;
  dm_mutex_lock(&pstC->tMu);
  pstC->bExited = DM_TRUE;
  dm_cond_broadcast(&pstC->tCond);
  dm_mutex_unlock(&pstC->tMu);
  dm_close((dm_handle_st *)pstP, NULL);
  dm_close((dm_handle_st *)&pstC->stStopAsync, NULL);
  return;
}

static void dao__child_stop_cb(dm_io dm_async_st *pstAsync)
{
  dao__child_srv_st *pstC = (dao__child_srv_st *)dm_handle_get_data((dm_handle_st *)pstAsync);

  dm_close((dm_handle_st *)&pstC->stStdin, NULL);
  return;
}

static void dao__child_thread(dm_io void *pvArg)
{
  dao__child_srv_st *pstC = (dao__child_srv_st *)pvArg;
  dm_loop_st stLoop;
  dm_process_options_st stOpt;
  dm_stdio_container_st astStdio[3];
  char acCodePort[16];
  char *apcArgs[14];
  size_t uArg = 0u;

  (void)dm_loop_init(&stLoop);
  (void)dm_pipe_init(&stLoop, &pstC->stStdin, 0);
  (void)dm_pipe_init(&stLoop, &pstC->stStdout, 0);
  (void)dm_async_init(&stLoop, &pstC->stStopAsync, dao__child_stop_cb);
  dm_handle_set_data((dm_handle_st *)&pstC->stStdout, pstC);
  dm_handle_set_data((dm_handle_st *)&pstC->stStopAsync, pstC);

  apcArgs[uArg++] = (char *)pstC->pcBin;
  apcArgs[uArg++] = (char *)"--root";
  apcArgs[uArg++] = (char *)pstC->pcRoot;
  apcArgs[uArg++] = (char *)"--flow";
  apcArgs[uArg++] = (char *)pstC->pcFlow;
  apcArgs[uArg++] = (char *)"serve";
  apcArgs[uArg++] = (char *)"--port";
  apcArgs[uArg++] = (char *)"0";
  apcArgs[uArg++] = (char *)"--exit-on-stdin-eof";
  if (DM_TRUE == pstC->bNoAutoSidecar)
  {
    apcArgs[uArg++] = (char *)"--no-auto-sidecar";
  }
  if (pstC->u16CodePort > 0u)
  {
    (void)snprintf(acCodePort, sizeof(acCodePort), "%u", (unsigned int)pstC->u16CodePort);
    apcArgs[uArg++] = (char *)"--code-port";
    apcArgs[uArg++] = acCodePort;
  }
  apcArgs[uArg] = NULL;

  memset(&stOpt, 0, sizeof(stOpt));
  memset(astStdio, 0, sizeof(astStdio));
  astStdio[0].flags = DM_CREATE_PIPE | DM_READABLE_PIPE;
  astStdio[0].data.stream = (dm_stream_st *)&pstC->stStdin;
  astStdio[1].flags = DM_CREATE_PIPE | DM_WRITABLE_PIPE;
  astStdio[1].data.stream = (dm_stream_st *)&pstC->stStdout;
  astStdio[2].flags = DM_IGNORE;
  stOpt.file = pstC->pcBin;
  stOpt.args = apcArgs;
  stOpt.stdio_count = 3;
  stOpt.stdio = astStdio;
  stOpt.exit_cb = dao__child_exit_cb;

  dm_handle_set_data((dm_handle_st *)&pstC->stProc, pstC);
  if (0 != dm_spawn(&stLoop, &pstC->stProc, &stOpt))
  {
    dm_mutex_lock(&pstC->tMu);
    pstC->bFailed = DM_TRUE;
    dm_cond_broadcast(&pstC->tCond);
    dm_mutex_unlock(&pstC->tMu);
    dm_close((dm_handle_st *)&pstC->stStdin, NULL);
    dm_close((dm_handle_st *)&pstC->stStdout, NULL);
    dm_close((dm_handle_st *)&pstC->stStopAsync, NULL);
    (void)dm_run(&stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&stLoop);
    return;
  }
  (void)dm_read_start((dm_stream_st *)&pstC->stStdout, dao__alloc_cb, dao__child_read_cb);
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);
  return;
}

static bool_t dao__child_start_ex(dm_out dao__child_srv_st *pstC, dm_in const char *pcBin,
                                  dm_in const char *pcRoot, dm_in const char *pcFlow,
                                  dm_in uint16 u16CodePort, dm_in bool_t bNoAutoSidecar)
{
  memset(pstC, 0, sizeof(*pstC));
  pstC->pcBin = pcBin;
  pstC->pcRoot = pcRoot;
  pstC->pcFlow = pcFlow;
  pstC->u16CodePort = u16CodePort;
  pstC->bNoAutoSidecar = bNoAutoSidecar;
  dao_sb_init(&pstC->stOut);
  (void)dm_mutex_init(&pstC->tMu);
  (void)dm_cond_init(&pstC->tCond);
  (void)dm_thread_create(&pstC->tThread, dao__child_thread, pstC);
  dm_mutex_lock(&pstC->tMu);
  while ((DM_FALSE == pstC->bReady) && (DM_FALSE == pstC->bFailed) && (DM_FALSE == pstC->bExited))
  {
    dm_cond_wait(&pstC->tCond, &pstC->tMu);
  }
  dm_mutex_unlock(&pstC->tMu);
  return pstC->bReady;
}

static void dao__child_stop(dm_io dao__child_srv_st *pstC)
{
  if ((DM_TRUE == pstC->bReady) && (DM_FALSE == pstC->bExited))
  {
    (void)dm_async_send(&pstC->stStopAsync);
  }
  (void)dm_thread_join(&pstC->tThread);
  dm_cond_destroy(&pstC->tCond);
  dm_mutex_destroy(&pstC->tMu);
  dao_sb_free(&pstC->stOut);
  return;
}

/* 纯 DM HTTP 原始客户端（测试发请求用） */
typedef struct dao__tcli
{
  dm_tcp_st stTcp;
  dm_connect_st stConn;
  dm_write_st stWrite;
  const char *pcReq;
  size_t uReqLen;
  dao_sb_st stResp;
} dao__tcli_st;

static void dao__tcli_read_cb(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                              dm_in const dm_buf_st *pstBuf)
{
  dao__tcli_st *pstC = (dao__tcli_st *)dm_handle_get_data((dm_handle_st *)pstS);

  if (iNread > 0)
  {
    (void)dao_sb_append_n(&pstC->stResp, pstBuf->base, (size_t)iNread);
    dao_mem_free(pstBuf->base);
    return;
  }
  if (NULL != pstBuf->base)
  {
    dao_mem_free(pstBuf->base);
  }
  if (iNread < 0)
  {
    dm_close((dm_handle_st *)pstS, NULL);
  }
  return;
}

static void dao__tcli_write_cb(dm_io dm_write_st *pstW, dm_in int iStatus)
{
  (void)pstW;
  (void)iStatus;
  /* 服务端提前回 413 并关连接时 write 可能 EPIPE，留给 read_cb 读尽 413 响应至 EOF */
  return;
}

static void dao__tcli_conn_cb(dm_io dm_connect_st *pstConn, dm_in int iStatus)
{
  dao__tcli_st *pstC = (dao__tcli_st *)dm_req_get_data((dm_req_st *)pstConn);
  dm_buf_st stBuf;

  if (0 != iStatus)
  {
    dm_close((dm_handle_st *)&pstC->stTcp, NULL);
    return;
  }
  (void)dm_read_start((dm_stream_st *)&pstC->stTcp, dao__alloc_cb, dao__tcli_read_cb);
  stBuf = dm_buf_init((char *)pstC->pcReq, (unsigned int)pstC->uReqLen);
  dm_req_set_data((dm_req_st *)&pstC->stWrite, pstC);
  if (0 != dm_write(&pstC->stWrite, (dm_stream_st *)&pstC->stTcp, &stBuf, 1u, dao__tcli_write_cb))
  {
    dm_close((dm_handle_st *)&pstC->stTcp, NULL);
  }
  return;
}

static int dao__http_send(dm_in uint16 u16Port, dm_in const char *pcMeth,
                          dm_in const char *pcTarget, dm_in const char *pcToken,
                          dm_in const char *pcBody, dm_in size_t uBodyLen,
                          dm_out dao_sb_st *pstResp)
{
  dm_loop_st stLoop;
  dao__tcli_st stCli;
  dao_sb_st stReq;
  struct sockaddr_in stAddr;
  char acLine[512];
  int iCode = 0;

  dao_sb_clear(pstResp);
  dao_sb_init(&stReq);
  (void)snprintf(acLine, sizeof(acLine),
                 "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%u\r\nConnection: close\r\n"
                 "Content-Type: application/json\r\nContent-Length: %zu\r\n",
                 pcMeth, pcTarget, (unsigned int)u16Port, uBodyLen);
  (void)dao_sb_append(&stReq, acLine);
  if ((NULL != pcToken) && ('\0' != pcToken[0]))
  {
    (void)dao_sb_append(&stReq, "X-Dao-Token: ");
    (void)dao_sb_append(&stReq, pcToken);
    (void)dao_sb_append(&stReq, "\r\n");
  }
  (void)dao_sb_append(&stReq, "\r\n");
  if ((uBodyLen > 0u) && (NULL != pcBody))
  {
    (void)dao_sb_append_n(&stReq, pcBody, uBodyLen);
  }

  memset(&stCli, 0, sizeof(stCli));
  stCli.pcReq = stReq.pcData;
  stCli.uReqLen = stReq.uLen;
  dao_sb_init(&stCli.stResp);
  (void)dm_loop_init(&stLoop);
  (void)dm_tcp_init(&stLoop, &stCli.stTcp);
  dm_handle_set_data((dm_handle_st *)&stCli.stTcp, &stCli);
  dm_req_set_data((dm_req_st *)&stCli.stConn, &stCli);
  (void)dm_ip4_addr("127.0.0.1", (int)u16Port, &stAddr);
  (void)dm_tcp_connect(&stCli.stConn, &stCli.stTcp, (const struct sockaddr *)&stAddr,
                       dao__tcli_conn_cb);
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);

  if ((NULL != stCli.stResp.pcData) && (0 == strncmp(stCli.stResp.pcData, "HTTP/1.", 7u)))
  {
    iCode = (int)strtol(stCli.stResp.pcData + 9, NULL, 10);
  }
  if (stCli.stResp.uLen > 0u)
  {
    (void)dao_sb_append_n(pstResp, stCli.stResp.pcData, stCli.stResp.uLen);
  }
  dao_sb_free(&stCli.stResp);
  dao_sb_free(&stReq);
  return iCode;
}

static const char *dao__resp_body(dm_in const dao_sb_st *pstResp, dm_out size_t *puBodyLen)
{
  size_t uPos = 0u;

  if (NULL != puBodyLen)
  {
    *puBodyLen = 0u;
  }
  if ((NULL == pstResp->pcData) || (pstResp->uLen < 4u))
  {
    return "";
  }
  for (uPos = 0u; uPos + 3u < pstResp->uLen; uPos++)
  {
    if (0 == memcmp(pstResp->pcData + uPos, "\r\n\r\n", 4u))
    {
      if (NULL != puBodyLen)
      {
        *puBodyLen = pstResp->uLen - (uPos + 4u);
      }
      return pstResp->pcData + uPos + 4u;
    }
  }
  return "";
}

/* ==========================================================================
 * 测试用例组
 * ========================================================================== */

static void test_path_validation_unit(void)
{
  CHECK(DM_TRUE == dao_serve_proxy_validate_path("/api/health", ""),
        "proxy path allows /api/health");
  CHECK(DM_TRUE == dao_serve_proxy_validate_path("/api/docs/item-1", "a=1&b=2"),
        "proxy path allows valid /api/ path and query");
  CHECK(DM_FALSE == dao_serve_proxy_validate_path("/secret", ""),
        "proxy path blocks non-/api/ path");
  CHECK(DM_FALSE == dao_serve_proxy_validate_path("/api/", ""), "proxy path blocks bare /api/");
  CHECK(DM_FALSE == dao_serve_proxy_validate_path("/api/../etc/passwd", ""),
        "proxy path blocks .. traversal");
  CHECK(DM_FALSE == dao_serve_proxy_validate_path("/api/%2e%2e/secret", ""),
        "proxy path blocks %2e encoded traversal");
  CHECK(DM_FALSE == dao_serve_proxy_validate_path("/api/foo\\bar", ""),
        "proxy path blocks backslash");
  CHECK(DM_FALSE == dao_serve_proxy_validate_path("/api/foo\r\nX-Inject: 1", ""),
        "proxy path blocks CRLF injection");
  CHECK(DM_FALSE == dao_serve_proxy_validate_path("/api/foo", "a=1\r\nX-Evil: 1"),
        "proxy path blocks CRLF in query");
  CHECK(DM_FALSE == dao_serve_proxy_validate_path("/api/foo%0d%0a", ""),
        "proxy path blocks percent-encoded CRLF");
  return;
}

static void test_autodiscover_video_sidecar(dm_in const char *pcLocalDir)
{
  dao__mock_srv_st stVideo;
  dao__mock_srv_st stShijing;
  dao_sidecar_info_st stInfo;
  dao_serve_opt_st stOpt;
  dao_sb_st stPanels;
  dao_sb_st stHost;
  dao_sb_st stCfgRel;
  dao_json_st *pstDoc = NULL;
  dao_error_st stErr;
  char acFile[64];
  char acJson[512];

  /* 写入一个死端口口令文件，验证自动发现能跳过死端口命中存活侧车 */
  dao__write_text(pcLocalDir, "serve-video-19991.json",
                  "{\"port\":19991,\"token\":\"deadtoken123456\"}\n");
  CHECK(DM_TRUE == dao__mock_start(&stVideo, "dao-video", "vid_secret_token_9988776655"),
        "start mock dao-video sidecar");
  (void)snprintf(acFile, sizeof(acFile), "serve-video-%u.json", (unsigned int)stVideo.u16Port);
  (void)snprintf(acJson, sizeof(acJson), "{\"port\":%u,\"token\":\"%s\"}\n",
                 (unsigned int)stVideo.u16Port, stVideo.pcToken);
  dao__write_text(pcLocalDir, acFile, acJson);

  CHECK(DM_TRUE == dao_serve_discover_sidecar(DAO_SIDECAR_VIDEO, 0u, &stInfo),
        "auto-discover finds live dao-video sidecar skipping dead token file");
  CHECK((DM_TRUE == stInfo.bOnline) && (stInfo.u16Port == stVideo.u16Port) &&
            (0 == strcmp(stInfo.acToken, stVideo.pcToken)),
        "discovered dao-video port and token match live mock");

  /* 启动一个本地 TCP 监听模拟拾镜在线，同时配置非法协议与占位符验证安全白名单过滤 */
  CHECK(DM_TRUE == dao__mock_start(&stShijing, "shijing", "unused"),
        "start mock local TCP listener for shijing");
  dao_sb_init(&stHost);
  dao_sb_init(&stCfgRel);
  (void)dao_plat_hostname_upper(&stHost);
  (void)dao_sb_appendf(&stCfgRel, "yong/video-flow/qi/private/config/%s.json",
                       (stHost.uLen > 0u) ? stHost.pcData : "LOCAL");
  (void)snprintf(acJson, sizeof(acJson),
                 "{\"services\":{"
                 "\"broll_api\":{\"本机\":\"http://127.0.0.1:%u\"},"
                 "\"cutbuddy_review\":{\"本机\":\"javascript:alert(1)\",\"地址\":\"<待填>\","
                 "\"局域网\":\"http://127.0.0.1:19992\"},"
                 "\"tts\":{\"本机\":\"file:///etc/passwd\"}}}\n",
                 (unsigned int)stShijing.u16Port);
  dao__write_text(pcLocalDir, stCfgRel.pcData, acJson);
  dao_sb_free(&stCfgRel);
  dao_sb_free(&stHost);

  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.pcRoot = pcLocalDir;
  stOpt.pcFlow = "video-flow";
  dao_sb_init(&stPanels);
  dao_serve_build_flow_panels(&stOpt, &stPanels);
  CHECK((NULL != strstr(stPanels.pcData, "\"degraded\":false")) &&
            (NULL != strstr(stPanels.pcData,
                            "dao-video serve --port 8767 --projects-root <projects_root>")) &&
            (NULL != strstr(stPanels.pcData, "\"proxy_prefix\":\"/api/ext/video\"")) &&
            (NULL == strstr(stPanels.pcData, "javascript:")) &&
            (NULL == strstr(stPanels.pcData, "file://")),
        "video-flow panels report degraded=false, fixed start_cmd, and block bad URL schemes");

  dao_err_clear(&stErr);
  if (DAO_ERR_OK == dao_json_parse(stPanels.pcData, &pstDoc, &stErr))
  {
    const dao_json_st *pstRes = dao_json_obj_get(pstDoc, "result");
    const dao_json_st *pstArr = (NULL != pstRes) ? dao_json_obj_get(pstRes, "panels") : NULL;
    size_t uBuiltin = 0u;
    size_t uExt = 0u;
    bool_t bShijingUp = DM_FALSE;
    bool_t bCutbuddyFiltered = DM_FALSE;
    bool_t bTtsFallback = DM_FALSE;
    size_t uIdx = 0u;

    CHECK((NULL != pstArr) && (DAO_JSON_ARR == pstArr->eType) && (6u == pstArr->u.stArr.uLen),
          "video-flow returns 3 builtin + 3 external panels (total 6)");
    for (uIdx = 0u; (NULL != pstArr) && (uIdx < pstArr->u.stArr.uLen); uIdx++)
    {
      const dao_json_st *pstP = pstArr->u.stArr.ppstItems[uIdx];
      const dao_json_st *pstId = dao_json_obj_get(pstP, "id");
      const dao_json_st *pstGrp = dao_json_obj_get(pstP, "group");
      const dao_json_st *pstKind = dao_json_obj_get(pstP, "kind");
      const dao_json_st *pstUrl = dao_json_obj_get(pstP, "url");
      const dao_json_st *pstOn = dao_json_obj_get(pstP, "online");
      if ((NULL != pstGrp) && (DAO_JSON_STR == pstGrp->eType) &&
          (0 == strcmp(pstGrp->u.pcStr, "builtin")) && (NULL != pstKind) &&
          (0 == strcmp(pstKind->u.pcStr, "proxy")))
      {
        uBuiltin++;
      }
      else if ((NULL != pstGrp) && (DAO_JSON_STR == pstGrp->eType) &&
               (0 == strcmp(pstGrp->u.pcStr, "external")) && (NULL != pstKind) &&
               (0 == strcmp(pstKind->u.pcStr, "iframe")))
      {
        uExt++;
        if ((NULL != pstId) && (0 == strcmp(pstId->u.pcStr, "shijing")) && (NULL != pstOn) &&
            (DM_TRUE == pstOn->u.bVal))
        {
          bShijingUp = DM_TRUE;
        }
        if ((NULL != pstId) && (0 == strcmp(pstId->u.pcStr, "cutbuddy")) && (NULL != pstUrl) &&
            (0 == strcmp(pstUrl->u.pcStr, "http://127.0.0.1:19992")) && (NULL != pstOn) &&
            (DM_FALSE == pstOn->u.bVal))
        {
          bCutbuddyFiltered = DM_TRUE;
        }
        if ((NULL != pstId) && (0 == strcmp(pstId->u.pcStr, "tts")) && (NULL != pstUrl) &&
            (0 == strcmp(pstUrl->u.pcStr, "http://127.0.0.1:7862")) && (NULL != pstOn) &&
            (DM_FALSE == pstOn->u.bVal))
        {
          const dao_json_st *pstDesc = dao_json_obj_get(pstP, "desc");
          if ((NULL != pstDesc) && (DAO_JSON_STR == pstDesc->eType) &&
              (NULL != strstr(pstDesc->u.pcStr, "VoxCPM 2")))
          {
            bTtsFallback = DM_TRUE;
          }
        }
      }
    }
    CHECK((3u == uBuiltin) && (3u == uExt),
          "video-flow has 3 builtin proxy panels + 3 external iframe panels");
    CHECK(DM_TRUE == bShijingUp, "shijing local TCP listener probed online=true");
    CHECK(DM_TRUE == bCutbuddyFiltered,
          "cutbuddy skips javascript:/<placeholder> and falls through to valid LAN URL");
    CHECK(DM_TRUE == bTtsFallback,
          "tts rejects file:// URL and falls back to VoxCPM 2 default port 7862");
    dao_json_free(pstDoc);
  }
  dao_sb_free(&stPanels);

  /* 验证 services.voxcpm2 优先于 services.tts */
  dao_sb_init(&stHost);
  dao_sb_init(&stCfgRel);
  (void)dao_plat_hostname_upper(&stHost);
  (void)dao_sb_appendf(&stCfgRel, "yong/video-flow/qi/private/config/%s.json",
                       (stHost.uLen > 0u) ? stHost.pcData : "LOCAL");
  dao__write_text(pcLocalDir, stCfgRel.pcData,
                  "{\"services\":{"
                  "\"voxcpm2\":{\"本机\":\"http://127.0.0.1:17862\"},"
                  "\"tts\":{\"本机\":\"http://127.0.0.1:17860\"}}}\n");
  dao_sb_free(&stCfgRel);
  dao_sb_free(&stHost);
  dao_sb_init(&stPanels);
  dao_serve_build_flow_panels(&stOpt, &stPanels);
  CHECK((NULL != strstr(stPanels.pcData, "\"url\":\"http://127.0.0.1:17862\"")) &&
            (NULL == strstr(stPanels.pcData, "17860")),
        "services.voxcpm2 takes priority over legacy services.tts");
  dao_sb_free(&stPanels);

  /* P2-4: 显式指定离线端口时不漂移到同目录其他存活端口 */
  CHECK(DM_FALSE == dao_serve_discover_sidecar(DAO_SIDECAR_VIDEO, 19991u, &stInfo),
        "P2-4 explicit offline port returns false without drifting to another live port");

  dao__mock_stop(&stShijing);
  dao__mock_stop(&stVideo);
  return;
}

static void test_e2e_code_proxy(dm_in const char *pcBin, dm_in const char *pcRoot,
                                dm_in const char *pcLocalDir)
{
  dao__child_srv_st stDao;
  dao__mock_srv_st stCode;
  dao_sb_st stDirTok;
  dao_sb_st stQcTok;
  dao_sb_st stMeasTok;
  dao_sb_st stResp;
  dao_error_st stErr;
  char acFile[64];
  char acJson[256];
  size_t uBodyLen = 0u;
  const char *pcBody = NULL;
  int iCode = 0;

  dao_sb_init(&stDirTok);
  dao_sb_init(&stQcTok);
  dao_sb_init(&stMeasTok);
  dao_sb_init(&stResp);
  dao_err_clear(&stErr);

  CHECK(DM_TRUE == dao__child_start_ex(&stDao, pcBin, pcRoot, "code-flow", 0u, DM_TRUE),
        "spawn real dao serve for code-flow with --no-auto-sidecar");
  CHECK(DAO_ERR_OK ==
            dao_serve_token_read_for(stDao.u16Port, DAO_ROLE_DIRECTOR, NULL, &stDirTok, &stErr),
        "read dao serve director token");
  CHECK(DAO_ERR_OK == dao_serve_token_read_for(stDao.u16Port, DAO_ROLE_QC, NULL, &stQcTok, &stErr),
        "read dao serve qc token");
  CHECK(DAO_ERR_OK ==
            dao_serve_token_read_for(stDao.u16Port, DAO_ROLE_MEASURE, NULL, &stMeasTok, &stErr),
        "read dao serve measure token");

  /* 1. 侧车离线：/api/flow-panels 优雅降级 + /api/ext/code/... 返回 503 */
  iCode =
      dao__http_send(stDao.u16Port, "GET", "/api/flow-panels", stDirTok.pcData, NULL, 0u, &stResp);
  pcBody = dao__resp_body(&stResp, &uBodyLen);
  CHECK(200 == iCode, "offline /api/flow-panels returns 200");
  CHECK((NULL != strstr(pcBody, "\"degraded\":true")) &&
            (NULL != strstr(pcBody, "\"online\":false")) &&
            (NULL != strstr(pcBody, "\"kind\":\"proxy\"")) &&
            (NULL != strstr(pcBody, "\"group\":\"builtin\"")) &&
            (NULL != strstr(pcBody, "\"start_cmd\"")) && (NULL != strstr(pcBody, "\"doc\"")) &&
            (NULL != strstr(pcBody, "\"tc\"")) && (NULL != strstr(pcBody, "\"tracker\"")) &&
            (NULL != strstr(pcBody, "\"verify\"")),
        "offline code-flow panels report degraded=true, online=false, kind/group, start_cmd and 4 "
        "sub-panels");

  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/docs", stDirTok.pcData, NULL, 0u,
                         &stResp);
  pcBody = dao__resp_body(&stResp, &uBodyLen);
  CHECK((503 == iCode) && (NULL != strstr(pcBody, "\"sidecar_offline\"")),
        "offline proxy returns 503 sidecar_offline JSON");

  /* 2. 启动 mock dao-code 并写 serve-code-<p>.json -> 自动探活上线 */
  CHECK(DM_TRUE == dao__mock_start(&stCode, "dao-code", "code_secret_token_aabbccddeeff"),
        "start mock dao-code sidecar");
  (void)snprintf(acFile, sizeof(acFile), "serve-code-%u.json", (unsigned int)stCode.u16Port);
  (void)snprintf(acJson, sizeof(acJson), "{\"port\":%u,\"token\":\"%s\"}\n",
                 (unsigned int)stCode.u16Port, stCode.pcToken);
  dao__write_text(pcLocalDir, acFile, acJson);

  iCode =
      dao__http_send(stDao.u16Port, "GET", "/api/flow-panels", stDirTok.pcData, NULL, 0u, &stResp);
  pcBody = dao__resp_body(&stResp, &uBodyLen);
  CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"degraded\":false")) &&
            (NULL != strstr(pcBody, "\"online\":true")) &&
            (NULL != strstr(pcBody, "\"proxy_prefix\":\"/api/ext/code\"")),
        "online /api/flow-panels detects live dao-code sidecar");

  /* 3. 鉴权 + 路径安全 + 显式白名单 + 角色强鉴权 + 方法白名单 */
  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/docs", NULL, NULL, 0u, &stResp);
  CHECK(401 == iCode, "proxy rejects unauthenticated request with 401");

  iCode = dao__http_send(stDao.u16Port, "DELETE", "/api/ext/code/api/docs", stDirTok.pcData, NULL,
                         0u, &stResp);
  CHECK(405 == iCode, "proxy rejects DELETE with 405");

  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/secret", stDirTok.pcData, NULL, 0u,
                         &stResp);
  CHECK(400 == iCode, "proxy blocks non-/api/ upstream path with 400");

  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/../secret", stDirTok.pcData, NULL,
                         0u, &stResp);
  CHECK(400 == iCode, "proxy blocks .. path traversal with 400");

  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/%2e%2e/secret", stDirTok.pcData,
                         NULL, 0u, &stResp);
  CHECK(400 == iCode, "proxy blocks %2e%2e encoded traversal with 400");

  /* P0-1: 显式路径白名单 + 角色鉴权 */
  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/video/api/external", stDirTok.pcData, NULL,
                         0u, &stResp);
  CHECK(403 == iCode, "P0-1 video proxy blocks /api/external with 403");

  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/unknown-route", stDirTok.pcData,
                         NULL, 0u, &stResp);
  CHECK(403 == iCode, "P0-1 code proxy blocks non-whitelisted route with 403");

  iCode = dao__http_send(stDao.u16Port, "POST", "/api/ext/code/api/verify", stQcTok.pcData, "{}",
                         2u, &stResp);
  CHECK(403 == iCode, "P0-1 QC role blocked from POST /api/verify with 403");

  iCode = dao__http_send(stDao.u16Port, "POST", "/api/ext/code/api/verify", stMeasTok.pcData, "{}",
                         2u, &stResp);
  CHECK(403 == iCode, "P0-1 measure role blocked from POST /api/verify with 403");

  iCode = dao__http_send(stDao.u16Port, "POST", "/api/ext/code/api/docs", stMeasTok.pcData, "{}",
                         2u, &stResp);
  CHECK(403 == iCode, "P0-1 read-only measure role blocked from POST write with 403");

  iCode = dao__http_send(stDao.u16Port, "POST", "/api/ext/code/api/verify", stDirTok.pcData, "{}",
                         2u, &stResp);
  CHECK(200 == iCode, "P0-1 director role allowed on POST /api/verify");

  /* 4. 真实 GET / PATCH 转发 + query 透传 + token/actor 服务端注入 + nosniff */
  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/docs?k=1&v=ok", stDirTok.pcData,
                         NULL, 0u, &stResp);
  pcBody = dao__resp_body(&stResp, &uBodyLen);
  CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"token_ok\":true")) &&
            (NULL != strstr(pcBody, "\"query\":\"k=1&v=ok\"")) &&
            (NULL != strstr(stResp.pcData, "X-Content-Type-Options: nosniff")) &&
            (NULL == strstr(stResp.pcData, stCode.pcToken)),
        "GET proxy injects sidecar token + actor, forwards query, adds nosniff, never leaks token");

  iCode = dao__http_send(stDao.u16Port, "PATCH", "/api/ext/code/api/issues/42", stDirTok.pcData,
                         "{\"done\":true}", 13u, &stResp);
  pcBody = dao__resp_body(&stResp, &uBodyLen);
  CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"method\":\"PATCH\"")) &&
            (NULL != strstr(pcBody, "\"body_len\":13")),
        "PATCH proxy forwards method and body");

  /* 5. 上游状态码透传（404 / 422 Unprocessable Entity）+ 二进制 PNG 透传 */
  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/cases/missing", stDirTok.pcData,
                         NULL, 0u, &stResp);
  CHECK(404 == iCode, "proxy preserves upstream 404 status code");

  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/runs/unprocessable",
                         stDirTok.pcData, NULL, 0u, &stResp);
  CHECK((422 == iCode) && (NULL != strstr(stResp.pcData, "HTTP/1.1 422 Unprocessable Entity")),
        "P2-5 proxy preserves 422 with Unprocessable Entity reason phrase");

  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/uploads/sample.png",
                         stDirTok.pcData, NULL, 0u, &stResp);
  pcBody = dao__resp_body(&stResp, &uBodyLen);
  CHECK((200 == iCode) && (NULL != strstr(stResp.pcData, "Content-Type: image/png")) &&
            (NULL != strstr(stResp.pcData, "X-Content-Type-Options: nosniff")) &&
            (sizeof(s_auSamplePng) == uBodyLen) &&
            (0 == memcmp(pcBody, s_auSamplePng, sizeof(s_auSamplePng))),
        "proxy passes binary image/png byte-for-byte with nosniff");

  /* 6. P0-2 & P1-2: 上游畸形/溢出/截断响应必须返回 502 Bad Gateway */
  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/runs/bad-chunk-overflow",
                         stDirTok.pcData, NULL, 0u, &stResp);
  CHECK(502 == iCode, "P0-2 huge hex chunked overflow returns 502");

  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/runs/bad-chunk-malformed",
                         stDirTok.pcData, NULL, 0u, &stResp);
  CHECK(502 == iCode, "P0-2 malformed chunked stream returns 502");

  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/runs/bad-trunc-body",
                         stDirTok.pcData, NULL, 0u, &stResp);
  CHECK(502 == iCode, "P1-2 truncated upstream body (body < Content-Length) returns 502");

  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/runs/bad-dup-cl", stDirTok.pcData,
                         NULL, 0u, &stResp);
  CHECK(502 == iCode, "P1-2 duplicate Content-Length header returns 502");

  iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/runs/bad-huge-hdr",
                         stDirTok.pcData, NULL, 0u, &stResp);
  CHECK(502 == iCode, "P1-2 upstream header > 16 KiB returns 502");

  /* 7. 请求体上限差异化：5 MiB 上传放行，5 MiB 普通代理 413 拒绝 */
  {
    size_t uBigLen = (size_t)5u * 1024u * 1024u;
    char *pcBig = (char *)dao_mem_alloc(uBigLen, DAO_MEM_TAG_UTIL);
    if (NULL != pcBig)
    {
      memset(pcBig, 'A', uBigLen);
      iCode = dao__http_send(stDao.u16Port, "POST", "/api/ext/code/api/uploads", stDirTok.pcData,
                             pcBig, uBigLen, &stResp);
      pcBody = dao__resp_body(&stResp, &uBodyLen);
      CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"uploaded\":5242880")),
            "POST /api/ext/code/api/uploads allows 5 MiB body (<= 15 MiB cap)");

      iCode = dao__http_send(stDao.u16Port, "POST", "/api/ext/code/api/docs", stDirTok.pcData,
                             pcBig, uBigLen, &stResp);
      CHECK(413 == iCode, "non-upload proxy route still rejects 5 MiB body with 413");
      dao_mem_free(pcBig);
    }
  }

  dao__mock_stop(&stCode);
  dao__child_stop(&stDao);
  dao_sb_free(&stResp);
  dao_sb_free(&stMeasTok);
  dao_sb_free(&stQcTok);
  dao_sb_free(&stDirTok);
  return;
}

/* ==========================================================================
 * DAO-075: 自启动 mock 侧车模式（纯 C11 + DM 跨平台，零外部脚本依赖）
 * + 8 并发单飞 + 撞口重试 + 0 孤儿 + 外部侧车不误杀 + 停服在途 0 UAF
 * ========================================================================== */

typedef struct dao__auto_mock_conn
{
  dm_tcp_st stTcp;
  dm_write_st stWrite;
  dao_sb_st stReq;
  dao_sb_st stResp;
  bool_t bResponded;
} dao__auto_mock_conn_st;

typedef struct dao__auto_mock_srv
{
  dm_loop_st stLoop;
  dm_tcp_st stListen;
  dm_pipe_st stStdin;
  bool_t bClosing;
  uint16 u16Port;
  char acTokenPath[512];
} dao__auto_mock_srv_st;

static void dao__am_conn_close_cb(dm_io dm_handle_st *pstH)
{
  dao__auto_mock_conn_st *pstC = (dao__auto_mock_conn_st *)dm_handle_get_data(pstH);

  if (NULL != pstC)
  {
    dao_sb_free(&pstC->stReq);
    dao_sb_free(&pstC->stResp);
    dao_mem_free(pstC);
  }
  return;
}

static void dao__am_write_cb(dm_io dm_write_st *pstW, dm_in int iStatus)
{
  dao__auto_mock_conn_st *pstC = (dao__auto_mock_conn_st *)dm_req_get_data((dm_req_st *)pstW);

  (void)iStatus;
  if (NULL != pstC)
  {
    dm_close((dm_handle_st *)&pstC->stTcp, dao__am_conn_close_cb);
  }
  return;
}

static void dao__am_read_cb(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                            dm_in const dm_buf_st *pstBuf)
{
  dao__auto_mock_conn_st *pstC = (dao__auto_mock_conn_st *)dm_handle_get_data((dm_handle_st *)pstS);

  if (iNread > 0)
  {
    (void)dao_sb_append_n(&pstC->stReq, pstBuf->base, (size_t)iNread);
    dao_mem_free(pstBuf->base);
    if ((DM_FALSE == pstC->bResponded) && (NULL != pstC->stReq.pcData) &&
        (NULL != strstr(pstC->stReq.pcData, "\r\n\r\n")))
    {
      const char *pcBody = "{\"ok\":true,\"auto_mock\":true}";
      char acHdr[256];
      dm_buf_st stW;

      pstC->bResponded = DM_TRUE;
      if (NULL != strstr(pstC->stReq.pcData, "GET /api/health"))
      {
        pcBody = "{\"ok\":true,\"service\":\"dao-code\",\"version\":\"auto-mock\"}";
      }
      (void)snprintf(acHdr, sizeof(acHdr),
                     "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                     "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                     strlen(pcBody));
      (void)dao_sb_append(&pstC->stResp, acHdr);
      (void)dao_sb_append(&pstC->stResp, pcBody);
      stW = dm_buf_init(pstC->stResp.pcData, (unsigned int)pstC->stResp.uLen);
      dm_req_set_data((dm_req_st *)&pstC->stWrite, pstC);
      if (0 != dm_write(&pstC->stWrite, pstS, &stW, 1u, dao__am_write_cb))
      {
        dm_close((dm_handle_st *)pstS, dao__am_conn_close_cb);
      }
    }
    return;
  }
  if (NULL != pstBuf->base)
  {
    dao_mem_free(pstBuf->base);
  }
  if ((iNread < 0) && (DM_FALSE == pstC->bResponded))
  {
    pstC->bResponded = DM_TRUE;
    dm_close((dm_handle_st *)pstS, dao__am_conn_close_cb);
  }
  return;
}

static void dao__am_conn_cb(dm_io dm_stream_st *pstSrvStream, dm_in int iStatus)
{
  dao__auto_mock_srv_st *pstS =
      (dao__auto_mock_srv_st *)dm_handle_get_data((dm_handle_st *)pstSrvStream);
  dao__auto_mock_conn_st *pstC = NULL;

  if ((0 != iStatus) || (NULL == pstS) || (DM_TRUE == pstS->bClosing))
  {
    return;
  }
  pstC = (dao__auto_mock_conn_st *)dao_mem_calloc(1u, sizeof(*pstC), DAO_MEM_TAG_UTIL);
  if (NULL == pstC)
  {
    return;
  }
  dao_sb_init(&pstC->stReq);
  dao_sb_init(&pstC->stResp);
  (void)dm_tcp_init(&pstS->stLoop, &pstC->stTcp);
  dm_handle_set_data((dm_handle_st *)&pstC->stTcp, pstC);
  if (0 != dm_accept(pstSrvStream, (dm_stream_st *)&pstC->stTcp))
  {
    dm_close((dm_handle_st *)&pstC->stTcp, dao__am_conn_close_cb);
    return;
  }
  (void)dm_read_start((dm_stream_st *)&pstC->stTcp, dao__alloc_cb, dao__am_read_cb);
  return;
}

static void dao__am_stdin_cb(dm_io dm_stream_st *pstPipe, dm_in ssize_t iNread,
                             dm_in const dm_buf_st *pstBuf)
{
  dao__auto_mock_srv_st *pstS = (dao__auto_mock_srv_st *)dm_handle_get_data((dm_handle_st *)pstPipe);

  if (NULL != pstBuf->base)
  {
    dao_mem_free(pstBuf->base);
  }
  if ((iNread < 0) && (NULL != pstS) && (DM_FALSE == pstS->bClosing))
  {
    pstS->bClosing = DM_TRUE;
    dm_close((dm_handle_st *)&pstS->stStdin, NULL);
    dm_close((dm_handle_st *)&pstS->stListen, NULL);
  }
  return;
}

static void dao__unlink_file(dm_in const char *pcPath)
{
  dm_fs_st stReq;

  if ((NULL == pcPath) || ('\0' == pcPath[0]))
  {
    return;
  }
  memset(&stReq, 0, sizeof(stReq));
  (void)dm_fs_unlink(NULL, &stReq, pcPath, NULL);
  dm_fs_req_cleanup(&stReq);
  return;
}

static int dao__run_auto_mock_sidecar(dm_in int iArgc, dm_in char **ppcArgv)
{
  dao__auto_mock_srv_st stSrv;
  struct sockaddr_in stAddr;
  const char *pcFailOnce = getenv("DAO_PROXY_MOCK_FAIL_ONCE_FILE");
  const char *pcLogFile = getenv("DAO_PROXY_MOCK_LOG");
  const char *pcLocalDir = getenv("DAO_LOCAL_DIR");
  uint16 u16Port = 0u;
  int iIdx = 1;
  char acJson[256];

  dao_mem_init();
  for (iIdx = 1; iIdx < iArgc; iIdx++)
  {
    if ((0 == strcmp(ppcArgv[iIdx], "--port")) && (iIdx + 1 < iArgc))
    {
      u16Port = (uint16)strtol(ppcArgv[++iIdx], NULL, 10);
    }
  }
  if (0u == u16Port)
  {
    return 1;
  }
  /* 模拟首次启动撞口早退（< 500ms 触发父进程 3 次撞口重试） */
  if ((NULL != pcFailOnce) && ('\0' != pcFailOnce[0]) && (DM_TRUE == dao_plat_path_is_file(pcFailOnce)))
  {
    dao__unlink_file(pcFailOnce);
    return 2;
  }

  memset(&stSrv, 0, sizeof(stSrv));
  stSrv.u16Port = u16Port;
  if (0 != dm_loop_init(&stSrv.stLoop))
  {
    return 1;
  }
  (void)dm_tcp_init(&stSrv.stLoop, &stSrv.stListen);
  dm_handle_set_data((dm_handle_st *)&stSrv.stListen, &stSrv);
  (void)dm_ip4_addr("127.0.0.1", (int)u16Port, &stAddr);
  if ((0 != dm_tcp_bind(&stSrv.stListen, (const struct sockaddr *)&stAddr, 0)) ||
      (0 != dm_listen((dm_stream_st *)&stSrv.stListen, 32, dao__am_conn_cb)))
  {
    dm_close((dm_handle_st *)&stSrv.stListen, NULL);
    (void)dm_run(&stSrv.stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&stSrv.stLoop);
    return 3;
  }

  /* 记一次成功启动日志（供 8 并发单飞断言校验唯一 spawn） */
  if ((NULL != pcLogFile) && ('\0' != pcLogFile[0]))
  {
    FILE *pFp = fopen(pcLogFile, "a");
    if (NULL != pFp)
    {
      (void)fprintf(pFp, "spawn port=%u\n", (unsigned int)u16Port);
      (void)fclose(pFp);
    }
  }

  /* 写 serve-code-<port>.json 口令文件 */
  if ((NULL != pcLocalDir) && ('\0' != pcLocalDir[0]))
  {
    (void)snprintf(stSrv.acTokenPath, sizeof(stSrv.acTokenPath), "%s/serve-code-%u.json",
                   pcLocalDir, (unsigned int)u16Port);
    (void)snprintf(acJson, sizeof(acJson),
                   "{\"port\":%u,\"token\":\"auto_mock_tok_123456\"}\n", (unsigned int)u16Port);
    (void)dm_fs_write_atomic(stSrv.acTokenPath, acJson, strlen(acJson), 0600);
  }

  /* 监听 stdin EOF（随父退出自动收尾并清理口令文件） */
  (void)dm_pipe_init(&stSrv.stLoop, &stSrv.stStdin, 0);
  dm_handle_set_data((dm_handle_st *)&stSrv.stStdin, &stSrv);
  if (0 == dm_pipe_open(&stSrv.stStdin, 0))
  {
    (void)dm_read_start((dm_stream_st *)&stSrv.stStdin, dao__alloc_cb, dao__am_stdin_cb);
  }

  (void)dm_run(&stSrv.stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stSrv.stLoop);
  if ('\0' != stSrv.acTokenPath[0])
  {
    dao__unlink_file(stSrv.acTokenPath);
  }
  return 0;
}

typedef struct dao__conc_req
{
  uint16 u16Port;
  const char *pcToken;
  int iCode;
  bool_t bBodyOk;
} dao__conc_req_st;

static void dao__conc_req_thread(dm_io void *pvArg)
{
  dao__conc_req_st *pstReq = (dao__conc_req_st *)pvArg;
  dao_sb_st stResp;
  const char *pcBody = NULL;
  size_t uBodyLen = 0u;

  dao_sb_init(&stResp);
  pstReq->iCode = dao__http_send(pstReq->u16Port, "GET", "/api/ext/code/api/docs", pstReq->pcToken,
                                 NULL, 0u, &stResp);
  pcBody = dao__resp_body(&stResp, &uBodyLen);
  pstReq->bBodyOk = (NULL != strstr(pcBody, "\"auto_mock\":true")) ? DM_TRUE : DM_FALSE;
  dao_sb_free(&stResp);
  return;
}

static size_t dao__count_file_lines(dm_in const char *pcPath)
{
  char *pcBuf = NULL;
  size_t uLen = 0u;
  size_t uIdx = 0u;
  size_t uLines = 0u;

  if ((NULL == pcPath) || (DM_OK != dm_fs_read_file(pcPath, (size_t)65536u, &pcBuf, &uLen)))
  {
    return 0u;
  }
  for (uIdx = 0u; uIdx < uLen; uIdx++)
  {
    if ('\n' == pcBuf[uIdx])
    {
      uLines++;
    }
  }
  dm_free_tag(pcBuf);
  return uLines;
}

static void test_auto_sidecar_lifecycle(dm_in const char *pcBin, dm_in const char *pcRoot,
                                        dm_in const char *pcLocalDir)
{
  dao_sb_st stSelfExe;
  dao_sb_st stLogPath;
  dao_sb_st stFailOncePath;
  dao_sb_st stDirTok;
  dao_sb_st stResp;
  dao_sb_st stTokFile;
  dao__child_srv_st stDao;
  dao_sidecar_info_st stAutoInfo;
  dao_error_st stErr;
  dm_thread_t atThreads[8];
  dao__conc_req_st astReqs[8];
  size_t uIdx = 0u;
  size_t uOkCnt = 0u;
  size_t uSpawnLines = 0u;
  int iCode = 0;
  const char *pcBody = NULL;
  size_t uBodyLen = 0u;

  dao_sb_init(&stSelfExe);
  dao_sb_init(&stLogPath);
  dao_sb_init(&stFailOncePath);
  dao_sb_init(&stDirTok);
  dao_sb_init(&stResp);
  dao_sb_init(&stTokFile);
  dao_err_clear(&stErr);

  CHECK(DM_TRUE == dao_plat_self_exe_path(&stSelfExe), "resolve test binary self path");
  (void)dao_plat_path_join(&stLogPath, pcRoot, "mock_spawns.log");
  (void)dao_plat_path_join(&stFailOncePath, pcRoot, "mock_fail_once.flag");
  (void)dm_fs_write_atomic(stFailOncePath.pcData, "1", 1u, 0644);

  dao__set_env("DAO_CODE_BIN", stSelfExe.pcData);
  dao__set_env("DAO_PROXY_MOCK_SIDECAR", "1");
  dao__set_env("DAO_PROXY_MOCK_LOG", stLogPath.pcData);
  dao__set_env("DAO_PROXY_MOCK_FAIL_ONCE_FILE", stFailOncePath.pcData);

  /* 1. 离线状态下 8 并发请求 + 撞口重试 -> 仅 1 个唯一侧车被拉起，8 路全 200 */
  CHECK(DM_TRUE == dao__child_start_ex(&stDao, pcBin, pcRoot, "code-flow", 0u, DM_FALSE),
        "auto-sidecar: spawn dao serve with auto-sidecar enabled");
  CHECK(DAO_ERR_OK ==
            dao_serve_token_read_for(stDao.u16Port, DAO_ROLE_DIRECTOR, NULL, &stDirTok, &stErr),
        "auto-sidecar: read director token");

  for (uIdx = 0u; uIdx < 8u; uIdx++)
  {
    memset(&astReqs[uIdx], 0, sizeof(astReqs[uIdx]));
    astReqs[uIdx].u16Port = stDao.u16Port;
    astReqs[uIdx].pcToken = stDirTok.pcData;
    (void)dm_thread_create(&atThreads[uIdx], dao__conc_req_thread, &astReqs[uIdx]);
  }
  for (uIdx = 0u; uIdx < 8u; uIdx++)
  {
    (void)dm_thread_join(&atThreads[uIdx]);
    if ((200 == astReqs[uIdx].iCode) && (DM_TRUE == astReqs[uIdx].bBodyOk))
    {
      uOkCnt++;
    }
  }
  CHECK(8u == uOkCnt, "auto-sidecar: all 8 concurrent /api/ext/code/api/docs requests return 200");
  CHECK(DM_FALSE == dao_plat_path_exists(stFailOncePath.pcData),
        "auto-sidecar: port-collision early-exit retry consumed fail-once marker");
  uSpawnLines = dao__count_file_lines(stLogPath.pcData);
  CHECK(1u == uSpawnLines, "auto-sidecar: single-flight spawns exactly 1 live sidecar across 8 threads");

  iCode = dao__http_send(stDao.u16Port, "GET", "/api/flow-panels", stDirTok.pcData, NULL, 0u,
                         &stResp);
  pcBody = dao__resp_body(&stResp, &uBodyLen);
  CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"online\":true")) &&
            (NULL != strstr(pcBody, "\"auto_started\":true")),
        "auto-sidecar: /api/flow-panels reports online=true and auto_started=true");

  /* 2. 父进程退出 -> 自起侧车 <= 2s 优雅退出并删 serve-code-<P>.json（0 孤儿） */
  memset(&stAutoInfo, 0, sizeof(stAutoInfo));
  CHECK(DM_TRUE == dao_serve_discover_sidecar(DAO_SIDECAR_CODE, 0u, &stAutoInfo),
        "auto-sidecar: discover self-launched sidecar before parent stop");
  (void)dao_sb_appendf(&stTokFile, "%s/serve-code-%u.json", pcLocalDir,
                       (unsigned int)stAutoInfo.u16Port);
  dao__child_stop(&stDao);
  {
    bool_t bReaped = DM_FALSE;
    int iWait = 0;
    for (iWait = 0; iWait < 40; iWait++)
    {
      dao_sidecar_info_st stProbe;
      if ((DM_FALSE == dao_plat_path_exists(stTokFile.pcData)) &&
          (DM_FALSE == dao_serve_discover_sidecar(DAO_SIDECAR_CODE, stAutoInfo.u16Port, &stProbe)))
      {
        bReaped = DM_TRUE;
        break;
      }
      dm_sleep(50);
    }
    CHECK(DM_TRUE == bReaped,
          "auto-sidecar: self-launched sidecar exited & removed token file <= 2s on parent stop");
  }

  /* 3. 外部已运行侧车（bOwned=false）：直接复用不重起，父退后外部侧车仍存活 */
  {
    dao__mock_srv_st stExt;
    char acFile[64];
    char acJson[256];

    dao__unlink_file(stLogPath.pcData);
    CHECK(DM_TRUE == dao__mock_start(&stExt, "dao-code", "ext_owned_tok_778899"),
          "auto-sidecar: start external pre-existing mock sidecar");
    (void)snprintf(acFile, sizeof(acFile), "serve-code-%u.json", (unsigned int)stExt.u16Port);
    (void)snprintf(acJson, sizeof(acJson), "{\"port\":%u,\"token\":\"%s\"}\n",
                   (unsigned int)stExt.u16Port, stExt.pcToken);
    dao__write_text(pcLocalDir, acFile, acJson);

    CHECK(DM_TRUE == dao__child_start_ex(&stDao, pcBin, pcRoot, "code-flow", 0u, DM_FALSE),
          "auto-sidecar: spawn dao serve with external sidecar present");
    dao_sb_clear(&stDirTok);
    dao_err_clear(&stErr);
    (void)dao_serve_token_read_for(stDao.u16Port, DAO_ROLE_DIRECTOR, NULL, &stDirTok, &stErr);
    iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/docs", stDirTok.pcData, NULL,
                           0u, &stResp);
    CHECK(200 == iCode, "auto-sidecar: reuses pre-existing external sidecar (200)");
    CHECK(0u == dao__count_file_lines(stLogPath.pcData),
          "auto-sidecar: does NOT spawn new sidecar when external sidecar is alive");
    dao__child_stop(&stDao);

    /* 验证父进程退出后外部侧车依然存活 */
    iCode = dao__http_send(stExt.u16Port, "GET", "/api/health", NULL, NULL, 0u, &stResp);
    CHECK(200 == iCode, "auto-sidecar: external sidecar remains alive after dao serve stops");
    dao__mock_stop(&stExt);
    dao_sb_clear(&stTokFile);
    (void)dao_sb_appendf(&stTokFile, "%s/%s", pcLocalDir, acFile);
    dao__unlink_file(stTokFile.pcData);
  }

  /* 4. 不可执行/失效二进制快速失败 + 停服在途唤醒 0 UAF */
  {
    dao_sb_st stBadBin;
    dao_sb_init(&stBadBin);
    (void)dao_plat_path_join(&stBadBin, pcRoot, "broken_dao_code.bin");
    (void)dm_fs_write_atomic(stBadBin.pcData, "not-an-exe", 10u, 0644);
    dao__set_env("DAO_CODE_BIN", stBadBin.pcData);
    CHECK(DM_TRUE == dao__child_start_ex(&stDao, pcBin, pcRoot, "code-flow", 0u, DM_FALSE),
          "auto-sidecar: spawn dao serve with non-executable sidecar binary");
    dao_sb_clear(&stDirTok);
    dao_err_clear(&stErr);
    (void)dao_serve_token_read_for(stDao.u16Port, DAO_ROLE_DIRECTOR, NULL, &stDirTok, &stErr);
    iCode = dao__http_send(stDao.u16Port, "GET", "/api/ext/code/api/docs", stDirTok.pcData, NULL,
                           0u, &stResp);
    CHECK(503 == iCode, "auto-sidecar: invalid binary gracefully returns 503");
    dao__child_stop(&stDao);
    dao_sb_free(&stBadBin);
  }

  dao__set_env("DAO_CODE_BIN", NULL);
  dao__set_env("DAO_PROXY_MOCK_SIDECAR", NULL);
  dao__set_env("DAO_PROXY_MOCK_LOG", NULL);
  dao__set_env("DAO_PROXY_MOCK_FAIL_ONCE_FILE", NULL);
  dao_sb_free(&stTokFile);
  dao_sb_free(&stResp);
  dao_sb_free(&stDirTok);
  dao_sb_free(&stFailOncePath);
  dao_sb_free(&stLogPath);
  dao_sb_free(&stSelfExe);
  return;
}

static void dao__check_slub_zero_leak(void)
{
  int iCount = dm_mem_tag_count();
  int iMax = (iCount > DM_MEM_TAG_COUNT) ? iCount : DM_MEM_TAG_COUNT;
  int iIdx = 0;
  uint64 u64LiveBlocks = 0u;
  uint64 u64LiveBytes = 0u;
  uint64 u64BadFree = dm_mem_bad_free_count();

  for (iIdx = 0; iIdx < iMax; iIdx++)
  {
    dm_mem_tag_stat_st stStat;
    memset(&stStat, 0, sizeof(stStat));
    dm_mem_tag_stat(iIdx, &stStat);
    u64LiveBlocks += stStat.u64LiveBlocks;
    u64LiveBytes += stStat.u64LiveBytes;
  }
  CHECK(0u == u64BadFree, "DM SLUB bad_free_count == 0");
  CHECK((0u == u64LiveBlocks) && (0u == u64LiveBytes), "DM SLUB all-tag zero leak");
  return;
}

int main(int iArgc, char **ppcArgv)
{
  const char *pcMockMode = getenv("DAO_PROXY_MOCK_SIDECAR");
  const char *pcBin = getenv("DAO_TEST_BIN_PATH");
  char acRoot[512];
  char acLocalDir[512];

  if ((NULL != pcMockMode) && (0 == strcmp(pcMockMode, "1")))
  {
    return dao__run_auto_mock_sidecar(iArgc, ppcArgv);
  }

  dao_mem_init();
  test_path_validation_unit();

  if ((NULL == pcBin) || ('\0' == pcBin[0]))
  {
    (void)fprintf(stderr, "DAO_TEST_BIN_PATH not set\n");
    return 1;
  }
  CHECK(DM_TRUE == dao__make_tmp_dir("dao_proxy_root", acRoot, sizeof(acRoot)),
        "create temp repo root");
  CHECK(DM_TRUE == dao__make_tmp_dir("dao_proxy_local", acLocalDir, sizeof(acLocalDir)),
        "create isolated DAO_LOCAL_DIR");
  dao__write_text(acRoot, "ti/config.toml", "schema = 1\n");
  dao__write_text(acRoot, "yong/code-flow/qi/public/flow.toml", "flow = \"code-flow\"\n");

  dao__set_env("DAO_LOCAL_DIR", acLocalDir);
  dao__set_env("DAO_CODE_PORT", NULL);
  dao__set_env("DAO_VIDEO_PORT", NULL);

  test_autodiscover_video_sidecar(acLocalDir);
  test_e2e_code_proxy(pcBin, acRoot, acLocalDir);
  test_auto_sidecar_lifecycle(pcBin, acRoot, acLocalDir);

  (void)dm_fs_rm_rf(acRoot);
  (void)dm_fs_rm_rf(acLocalDir);
  dao__check_slub_zero_leak();

  (void)printf("test_dao_serve_proxy: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
