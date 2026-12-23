/**
 ******************************************************************************
 * @file    test_dao_serve.c
 * @author  dao
 * @version 0.2.0
 * @brief   W3 Phase 2 端到端验收测试（TC-DAO-38 ~ TC-DAO-48）。
 *
 * 覆盖：
 * - TC-DAO-38: 127.0.0.1 绑定 + Host 防 DNS 重绑定 (403) + CORS 白名单 + OPTIONS 预检
 * - TC-DAO-39: 0600 口令文件 + dao serve-token + post_token 隔离 + 禁 _as 伪造 (403)
 * - TC-DAO-40: 4 条活跃 HTTP/1.1 keep-alive 连接 + SIGTERM <= 500ms 优雅退出 + 删口令文件
 * - TC-DAO-41: dm_queue_work 防阻塞验证（外部持 dm_flock 阻塞写请求期间 20 并发 /api/wall < 100ms）
 * - TC-DAO-42: /api/{whoami,tools,wall,sheet,config,<tool>} 与 dao_call 语义一致 + 未授权 403
 * - TC-DAO-43: 畸形 HTTP 防护（>16KB Header 431、负 Content-Length 400、超大 Body 413、半包断连）
 * - TC-DAO-44: 单文件复制到空目录运行 dao serve 访问 GET /（离线内联 CSS、零外链）
 * - TC-DAO-45: GET /api/flow-panels 扩展声明与平滑降级
 * - TC-DAO-46: 3 台设备 .jsonl 交叉 dao sync 单调水位线合并 + 二次幂等 (added==0)
 * - TC-DAO-47: dao replay 另份体配置回放（纯只读零写盘 + 真仓 1,909 记录变更清单）
 * - TC-DAO-48: 200 次高频请求稳态 + DM SLUB 全 Tag 0 泄漏 + bad_free == 0
 ******************************************************************************
 */

#include "dao_internal.h"

#include <dm.h>
#include <dm/adapter.h>
#include <dm/fs_util.h>
#include <dm/mem.h>
#include <dm/sha256.h>

#include <signal.h> /* SIGTERM */
#include <stdio.h>  /* fprintf / snprintf / printf */
#include <stdlib.h> /* strtol */
#include <string.h> /* memcmp / memcpy / memset / strchr / strcmp / strlen / strstr */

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

/* ==========================================================================
 * 测试夹具与路径辅助（零 /tmp/ 硬编码，统一走 dm_os_tmpdir）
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

static void dao__setup_fixture(dm_in const char *pcRoot)
{
  dao__write_text(pcRoot, "ti/config.toml",
                  "schema = 1\n"
                  "[score]\n"
                  "prior = 0.65\n"
                  "[score.source]\n"
                  "user = 2.0\n"
                  "qc = 1.5\n");

  dao__write_text(pcRoot, "ti/dao/public/dao-demo.md",
                  "---\n"
                  "id: dao-demo\n"
                  "layer: \xe9\x81\x93\n"
                  "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
                  "title: \xe7\xa4\xba\xe4\xbe\x8b\xe9\x81\x93\xe5\x8d\xa1\n"
                  "use_when: \xe7\xa4\xba\xe4\xbe\x8b\xe9\x9c\x80\xe6\xb1\x82\n"
                  "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
                  "version: 1\n"
                  "---\n"
                  "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
                  "1. \xe7\xa1\xae\xe8\xae\xa4\xe7\x9b\xae\xe6\xa0\x87\n");

  dao__write_text(pcRoot, "yong/demo-flow/fa/public/fa-demo.md",
                  "---\n"
                  "id: fa-demo\n"
                  "layer: \xe6\xb3\x95\n"
                  "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
                  "title: \xe7\xa4\xba\xe4\xbe\x8b\xe6\xb3\x95\xe5\x8d\xa1\n"
                  "parent: dao-demo\n"
                  "use_when: \xe7\xa4\xba\xe4\xbe\x8b\xe6\x89\xa7\xe8\xa1\x8c\n"
                  "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
                  "version: 1\n"
                  "---\n"
                  "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
                  "1. \xe6\x8c\x89\xe6\xb3\x95\xe6\x89\xa7\xe8\xa1\x8c\n");

  dao__write_text(pcRoot, "yong/demo-flow/shu/public/shu-demo.md",
                  "---\n"
                  "id: shu-demo\n"
                  "layer: \xe6\x9c\xaf\n"
                  "mode: \xe5\x9b\xba\xe5\xae\x9a\n"
                  "title: \xe7\xa4\xba\xe4\xbe\x8b\xe6\x9c\xaf\xe5\x8d\xa1\n"
                  "parent: fa-demo\n"
                  "use_when: \xe7\xa4\xba\xe4\xbe\x8b\xe6\x93\x8d\xe4\xbd\x9c\n"
                  "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\n"
                  "version: 1\n"
                  "---\n"
                  "## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n"
                  "1. \xe6\x89\xa7\xe8\xa1\x8c\xe6\xad\xa5\xe9\xaa\xa4\n");

  dao__write_text(pcRoot, "yong/demo-flow/qi/public/flow.toml",
                  "flow = \"demo-flow\"\n"
                  "schema = 1\n");
  return;
}

/* ==========================================================================
 * 后台启动/停止 dao serve 子进程辅助（纯 DM dm_spawn + dm_pipe + dm_kill）
 * ========================================================================== */

typedef struct dao__srv_child
{
  const char *pcBin;
  const char *pcRoot;
  const char *pcFlow;
  const char *pcCwd;
  bool_t bStdinEofMode;
  dm_thread_t tThread;
  dm_mutex_t tMu;
  dm_cond_t tCond;
  bool_t bReady;
  bool_t bExited;
  bool_t bSpawnFailed;
  bool_t bStdinOpen;
  bool_t bAsyncOpen;
  int iPid;
  uint16 u16Port;
  char acTokenPath[512];
  int64 i64ExitCode;
  uint64 u64ExitNs;
  dao_sb_st stOutBuf;
  dm_process_st stProc;
  dm_pipe_st stStdin;
  dm_pipe_st stStdout;
  dm_async_st stStopAsync;
} dao__srv_child_st;

static void dao__child_alloc_cb(dm_io dm_handle_st *pstH, dm_in size_t uSug,
                                dm_out dm_buf_st *pstBuf)
{
  size_t uLen = (uSug > 4096u) ? 4096u : uSug;
  (void)pstH;
  if (0u == uLen)
  {
    uLen = 4096u;
  }
  pstBuf->base = (char *)dao_mem_alloc(uLen, DAO_MEM_TAG_UTIL);
  pstBuf->len = (NULL != pstBuf->base) ? (unsigned int)uLen : 0u;
  return;
}

static void dao__child_parse_ready(dm_io dao__srv_child_st *pstC)
{
  const char *pcData = (NULL != pstC->stOutBuf.pcData) ? pstC->stOutBuf.pcData : "";
  const char *pcUrl = strstr(pcData, "http://127.0.0.1:");
  const char *pcTok = strstr(pcData, "token file: ");

  if ((NULL != pcUrl) && (NULL != pcTok))
  {
    const char *pcNl = strchr(pcTok, '\n');
    if (NULL != pcNl)
    {
      long lPort = strtol(pcUrl + 17, NULL, 10);
      size_t uTokLen = (size_t)(pcNl - (pcTok + 12));
      if ((uTokLen > 0u) && ('\r' == pcTok[12 + uTokLen - 1u]))
      {
        uTokLen--;
      }
      if (uTokLen >= sizeof(pstC->acTokenPath))
      {
        uTokLen = sizeof(pstC->acTokenPath) - 1u;
      }
      dm_mutex_lock(&pstC->tMu);
      pstC->u16Port = (uint16)lPort;
      memcpy(pstC->acTokenPath, pcTok + 12, uTokLen);
      pstC->acTokenPath[uTokLen] = '\0';
      pstC->bReady = DM_TRUE;
      dm_cond_broadcast(&pstC->tCond);
      dm_mutex_unlock(&pstC->tMu);
    }
  }
  return;
}

static void dao__child_read_cb(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                               dm_in const dm_buf_st *pstBuf)
{
  dao__srv_child_st *pstC = (dao__srv_child_st *)dm_handle_get_data((dm_handle_st *)pstS);

  if (iNread > 0)
  {
    (void)dao_sb_append_n(&pstC->stOutBuf, pstBuf->base, (size_t)iNread);
    dao_mem_free(pstBuf->base);
    if (DM_FALSE == pstC->bReady)
    {
      dao__child_parse_ready(pstC);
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

static void dao__child_async_stop_cb(dm_io dm_async_st *pstAsync)
{
  dao__srv_child_st *pstC = (dao__srv_child_st *)dm_handle_get_data((dm_handle_st *)pstAsync);

  if ((NULL != pstC) && (DM_TRUE == pstC->bStdinOpen))
  {
    pstC->bStdinOpen = DM_FALSE;
    dm_close((dm_handle_st *)&pstC->stStdin, NULL);
  }
  return;
}

static void dao__child_exit_cb(dm_io dm_process_st *pstP, dm_in int64 i64Status, dm_in int iTermSig)
{
  dao__srv_child_st *pstC = (dao__srv_child_st *)dm_handle_get_data((dm_handle_st *)pstP);

  (void)iTermSig;
  dm_mutex_lock(&pstC->tMu);
  pstC->i64ExitCode = i64Status;
  pstC->u64ExitNs = dm_hrtime();
  pstC->bExited = DM_TRUE;
  dm_cond_broadcast(&pstC->tCond);
  dm_mutex_unlock(&pstC->tMu);
  if (DM_TRUE == pstC->bStdinOpen)
  {
    pstC->bStdinOpen = DM_FALSE;
    dm_close((dm_handle_st *)&pstC->stStdin, NULL);
  }
  if (DM_TRUE == pstC->bAsyncOpen)
  {
    pstC->bAsyncOpen = DM_FALSE;
    dm_close((dm_handle_st *)&pstC->stStopAsync, NULL);
  }
  dm_close((dm_handle_st *)pstP, NULL);
  return;
}

static void dao__child_thread(dm_io void *pvArg)
{
  dao__srv_child_st *pstC = (dao__srv_child_st *)pvArg;
  dm_loop_st stLoop;
  dm_process_options_st stOpts;
  dm_stdio_container_st astStdio[3];
  char *apcArgs[12];
  int iArg = 0;

  (void)dm_loop_init(&stLoop);
  (void)dm_pipe_init(&stLoop, &pstC->stStdout, 0);
  dm_handle_set_data((dm_handle_st *)&pstC->stStdout, pstC);

  apcArgs[iArg++] = (char *)pstC->pcBin;
  apcArgs[iArg++] = (char *)"--root";
  apcArgs[iArg++] = (char *)pstC->pcRoot;
  if ((NULL != pstC->pcFlow) && ('\0' != pstC->pcFlow[0]))
  {
    apcArgs[iArg++] = (char *)"--flow";
    apcArgs[iArg++] = (char *)pstC->pcFlow;
  }
  apcArgs[iArg++] = (char *)"serve";
  apcArgs[iArg++] = (char *)"--port";
  apcArgs[iArg++] = (char *)"0";
  if (DM_TRUE == pstC->bStdinEofMode)
  {
    apcArgs[iArg++] = (char *)"--exit-on-stdin-eof";
  }
  apcArgs[iArg] = NULL;

  memset(&stOpts, 0, sizeof(stOpts));
  memset(astStdio, 0, sizeof(astStdio));
  if (DM_TRUE == pstC->bStdinEofMode)
  {
    (void)dm_pipe_init(&stLoop, &pstC->stStdin, 0);
    pstC->bStdinOpen = DM_TRUE;
    (void)dm_async_init(&stLoop, &pstC->stStopAsync, dao__child_async_stop_cb);
    dm_handle_set_data((dm_handle_st *)&pstC->stStopAsync, pstC);
    pstC->bAsyncOpen = DM_TRUE;
    astStdio[0].flags = DM_CREATE_PIPE | DM_READABLE_PIPE;
    astStdio[0].data.stream = (dm_stream_st *)&pstC->stStdin;
  }
  else
  {
    astStdio[0].flags = DM_IGNORE;
  }
  astStdio[1].flags = DM_CREATE_PIPE | DM_WRITABLE_PIPE;
  astStdio[1].data.stream = (dm_stream_st *)&pstC->stStdout;
  astStdio[2].flags = DM_IGNORE;
  stOpts.file = pstC->pcBin;
  stOpts.args = apcArgs;
  stOpts.cwd = pstC->pcCwd;
  stOpts.stdio_count = 3;
  stOpts.stdio = astStdio;
  stOpts.exit_cb = dao__child_exit_cb;

  dm_handle_set_data((dm_handle_st *)&pstC->stProc, pstC);
  if (0 != dm_spawn(&stLoop, &pstC->stProc, &stOpts))
  {
    dm_close((dm_handle_st *)&pstC->stStdout, NULL);
    if (DM_TRUE == pstC->bStdinOpen)
    {
      pstC->bStdinOpen = DM_FALSE;
      dm_close((dm_handle_st *)&pstC->stStdin, NULL);
    }
    if (DM_TRUE == pstC->bAsyncOpen)
    {
      pstC->bAsyncOpen = DM_FALSE;
      dm_close((dm_handle_st *)&pstC->stStopAsync, NULL);
    }
    (void)dm_run(&stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&stLoop);
    dm_mutex_lock(&pstC->tMu);
    pstC->bSpawnFailed = DM_TRUE;
    dm_cond_broadcast(&pstC->tCond);
    dm_mutex_unlock(&pstC->tMu);
    return;
  }
  dm_mutex_lock(&pstC->tMu);
  pstC->iPid = (int)dm_process_get_pid(&pstC->stProc);
  dm_mutex_unlock(&pstC->tMu);

  (void)dm_read_start((dm_stream_st *)&pstC->stStdout, dao__child_alloc_cb, dao__child_read_cb);
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);
  return;
}

static bool_t dao__srv_start_ex(dm_out dao__srv_child_st *pstC, dm_in const char *pcBin,
                                dm_in const char *pcRoot, dm_in const char *pcFlow,
                                dm_in const char *pcCwd, dm_in bool_t bStdinEofMode)
{
  bool_t bOk = DM_FALSE;

  memset(pstC, 0, sizeof(*pstC));
  pstC->pcBin = pcBin;
  pstC->pcRoot = pcRoot;
  pstC->pcFlow = pcFlow;
  pstC->pcCwd = pcCwd;
  pstC->bStdinEofMode = bStdinEofMode;
  dao_sb_init(&pstC->stOutBuf);
  (void)dm_mutex_init(&pstC->tMu);
  (void)dm_cond_init(&pstC->tCond);

  if (0 != dm_thread_create(&pstC->tThread, dao__child_thread, pstC))
  {
    return DM_FALSE;
  }
  dm_mutex_lock(&pstC->tMu);
  while ((DM_FALSE == pstC->bReady) && (DM_FALSE == pstC->bExited) &&
         (DM_FALSE == pstC->bSpawnFailed))
  {
    (void)dm_cond_timedwait(&pstC->tCond, &pstC->tMu, (uint64)5000000000ULL);
    if ((DM_FALSE == pstC->bReady) && (DM_FALSE == pstC->bExited))
    {
      break;
    }
  }
  bOk = pstC->bReady;
  dm_mutex_unlock(&pstC->tMu);
  return bOk;
}

static bool_t dao__srv_start(dm_out dao__srv_child_st *pstC, dm_in const char *pcBin,
                             dm_in const char *pcRoot, dm_in const char *pcFlow,
                             dm_in const char *pcCwd)
{
#ifdef _WIN32
  return dao__srv_start_ex(pstC, pcBin, pcRoot, pcFlow, pcCwd, DM_TRUE);
#else
  return dao__srv_start_ex(pstC, pcBin, pcRoot, pcFlow, pcCwd, DM_FALSE);
#endif
}

static void dao__srv_trigger_stop(dm_io dao__srv_child_st *pstC)
{
  int iPid = 0;

  if (DM_TRUE == pstC->bStdinEofMode)
  {
    (void)dm_async_send(&pstC->stStopAsync);
    return;
  }
  dm_mutex_lock(&pstC->tMu);
  iPid = pstC->iPid;
  dm_mutex_unlock(&pstC->tMu);
  if (iPid > 0)
  {
    (void)dm_kill(iPid, SIGTERM);
  }
  return;
}

static double dao__srv_stop(dm_io dao__srv_child_st *pstC, dm_out int64 *pi64ExitCode)
{
  uint64 u64Start = dm_hrtime();

  dao__srv_trigger_stop(pstC);
  (void)dm_thread_join(&pstC->tThread);
  if (NULL != pi64ExitCode)
  {
    *pi64ExitCode = pstC->i64ExitCode;
  }
  {
    uint64 u64End = (pstC->u64ExitNs >= u64Start) ? pstC->u64ExitNs : dm_hrtime();
    double dMs = (double)(u64End - u64Start) / 1000000.0;
    dm_cond_destroy(&pstC->tCond);
    dm_mutex_destroy(&pstC->tMu);
    dao_sb_free(&pstC->stOutBuf);
    return dMs;
  }
}

/* ==========================================================================
 * 同步/并发 DM TCP HTTP 客户端辅助
 * ========================================================================== */

typedef struct dao__http_client
{
  dm_tcp_st stTcp;
  dm_connect_st stConn;
  dm_write_st stWrite;
  const char *pcReq;
  size_t uReqLen;
  dao_sb_st stResp;
  bool_t bDone;
  bool_t bHalfDrop;
  bool_t bKeepOpen;
  bool_t bGotResp;
  bool_t bPeerClosed;
} dao__http_client_st;

static bool_t dao__http_resp_complete(dm_in const dao_sb_st *pstResp)
{
  const char *pcData = (NULL != pstResp->pcData) ? pstResp->pcData : "";
  const char *pcEnd = NULL;
  const char *pcCl = NULL;
  size_t uHdrLen = 0u;
  size_t uCl = 0u;

  if (pstResp->uLen < 12u)
  {
    return DM_FALSE;
  }
  pcEnd = strstr(pcData, "\r\n\r\n");
  if (NULL == pcEnd)
  {
    return DM_FALSE;
  }
  uHdrLen = (size_t)(pcEnd - pcData) + 4u;
  pcCl = strstr(pcData, "Content-Length:");
  if ((NULL != pcCl) && (pcCl < pcEnd))
  {
    uCl = (size_t)strtol(pcCl + 15, NULL, 10);
  }
  return (pstResp->uLen >= uHdrLen + uCl) ? DM_TRUE : DM_FALSE;
}

static void dao__cli_read_cb(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                             dm_in const dm_buf_st *pstBuf)
{
  dao__http_client_st *pstCli = (dao__http_client_st *)dm_handle_get_data((dm_handle_st *)pstS);

  if (iNread > 0)
  {
    (void)dao_sb_append_n(&pstCli->stResp, pstBuf->base, (size_t)iNread);
    dao_mem_free(pstBuf->base);
    if (DM_TRUE == dao__http_resp_complete(&pstCli->stResp))
    {
      pstCli->bGotResp = DM_TRUE;
      if (DM_FALSE == pstCli->bKeepOpen)
      {
        pstCli->bDone = DM_TRUE;
        dm_close((dm_handle_st *)pstS, NULL);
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
    pstCli->bPeerClosed = DM_TRUE;
    pstCli->bDone = DM_TRUE;
    dm_close((dm_handle_st *)pstS, NULL);
  }
  return;
}

static void dao__cli_write_cb(dm_io dm_write_st *pstW, dm_in int iStatus)
{
  dao__http_client_st *pstCli = (dao__http_client_st *)dm_req_get_data((dm_req_st *)pstW);

  if ((0 != iStatus) || (DM_TRUE == pstCli->bHalfDrop))
  {
    pstCli->bDone = DM_TRUE;
    dm_close((dm_handle_st *)&pstCli->stTcp, NULL);
  }
  return;
}

static void dao__cli_connect_cb(dm_io dm_connect_st *pstConn, dm_in int iStatus)
{
  dao__http_client_st *pstCli = (dao__http_client_st *)dm_req_get_data((dm_req_st *)pstConn);
  dm_buf_st stBuf;

  if (0 != iStatus)
  {
    pstCli->bDone = DM_TRUE;
    dm_close((dm_handle_st *)&pstCli->stTcp, NULL);
    return;
  }
  (void)dm_read_start((dm_stream_st *)&pstCli->stTcp, dao__child_alloc_cb, dao__cli_read_cb);
  stBuf = dm_buf_init((char *)pstCli->pcReq, (unsigned int)pstCli->uReqLen);
  dm_req_set_data((dm_req_st *)&pstCli->stWrite, pstCli);
  if (0 !=
      dm_write(&pstCli->stWrite, (dm_stream_st *)&pstCli->stTcp, &stBuf, 1u, dao__cli_write_cb))
  {
    pstCli->bDone = DM_TRUE;
    dm_close((dm_handle_st *)&pstCli->stTcp, NULL);
  }
  return;
}

static int dao__http_raw(dm_in uint16 u16Port, dm_in const char *pcRawReq, dm_in size_t uReqLen,
                         dm_out dao_sb_st *pstResp)
{
  dm_loop_st stLoop;
  dao__http_client_st stCli;
  struct sockaddr_in stAddr;
  int iCode = 0;

  dao_sb_clear(pstResp);
  memset(&stCli, 0, sizeof(stCli));
  stCli.pcReq = pcRawReq;
  stCli.uReqLen = uReqLen;
  dao_sb_init(&stCli.stResp);

  (void)dm_loop_init(&stLoop);
  (void)dm_tcp_init(&stLoop, &stCli.stTcp);
  dm_handle_set_data((dm_handle_st *)&stCli.stTcp, &stCli);
  dm_req_set_data((dm_req_st *)&stCli.stConn, &stCli);
  (void)dm_ip4_addr("127.0.0.1", (int)u16Port, &stAddr);
  (void)dm_tcp_connect(&stCli.stConn, &stCli.stTcp, (const struct sockaddr *)&stAddr,
                       dao__cli_connect_cb);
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
  return iCode;
}

static int dao__http_api(dm_in uint16 u16Port, dm_in const char *pcMeth, dm_in const char *pcPath,
                         dm_in const char *pcToken, dm_in const char *pcPostHdr,
                         dm_in const char *pcBody, dm_out dao_sb_st *pstResp)
{
  dao_sb_st stReq;
  char acLine[512];
  size_t uBodyLen = (NULL != pcBody) ? strlen(pcBody) : 0u;
  int iCode = 0;

  dao_sb_init(&stReq);
  (void)snprintf(acLine, sizeof(acLine),
                 "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%u\r\nConnection: close\r\n"
                 "Content-Type: application/json\r\nContent-Length: %zu\r\n",
                 pcMeth, pcPath, (unsigned int)u16Port, uBodyLen);
  (void)dao_sb_append(&stReq, acLine);
  if ((NULL != pcToken) && ('\0' != pcToken[0]))
  {
    (void)dao_sb_append(&stReq, "X-Dao-Token: ");
    (void)dao_sb_append(&stReq, pcToken);
    (void)dao_sb_append(&stReq, "\r\n");
  }
  if ((NULL != pcPostHdr) && ('\0' != pcPostHdr[0]))
  {
    (void)dao_sb_append(&stReq, "X-Dao-Post: ");
    (void)dao_sb_append(&stReq, pcPostHdr);
    (void)dao_sb_append(&stReq, "\r\n");
  }
  (void)dao_sb_append(&stReq, "\r\n");
  if (uBodyLen > 0u)
  {
    (void)dao_sb_append_n(&stReq, pcBody, uBodyLen);
  }
  iCode = dao__http_raw(u16Port, stReq.pcData, stReq.uLen, pstResp);
  dao_sb_free(&stReq);
  return iCode;
}

static const char *dao__http_body(dm_in const dao_sb_st *pstResp)
{
  const char *pcSep = NULL;

  if ((NULL == pstResp) || (NULL == pstResp->pcData))
  {
    return "";
  }
  pcSep = strstr(pstResp->pcData, "\r\n\r\n");
  return (NULL != pcSep) ? (pcSep + 4) : "";
}

static bool_t dao__run_cli_sync(dm_in const char *const *ppcArgv, dm_in uint32 u32TimeoutMs,
                                dm_out dao_sb_st *pstStdout, dm_out int64 *pi64ExitCode)
{
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  int iRc = DM_OK;

  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = ppcArgv[0];
  stCfg.ppcArgv = ppcArgv;
  stCfg.u32TimeoutMs = u32TimeoutMs;
  iRc = dao_plat_spawn_sync(&stCfg, &stRes);
  if (NULL != pi64ExitCode)
  {
    *pi64ExitCode = stRes.i64ExitCode;
  }
  dao_sb_clear(pstStdout);
  if ((DM_OK == iRc) && (stRes.stStdout.uLen > 0u))
  {
    (void)dao_sb_append_n(pstStdout, stRes.stStdout.pcData, stRes.stStdout.uLen);
  }
  dao_spawn_res_free(&stRes);
  return (DM_OK == iRc) ? DM_TRUE : DM_FALSE;
}

static bool_t dao__run_serve_token_cli(dm_in const char *pcBin, dm_in uint16 u16Port,
                                       dm_in const char *pcRole, dm_in const char *pcName,
                                       dm_out dao_sb_st *pstOutTok)
{
  char acPort[16];
  const char *apcArgv[12];
  int iN = 0;
  dao_sb_st stOut;
  int64 i64Code = -1;
  size_t uLen = 0u;

  (void)snprintf(acPort, sizeof(acPort), "%u", (unsigned int)u16Port);
  apcArgv[iN++] = pcBin;
  apcArgv[iN++] = "--role";
  apcArgv[iN++] = pcRole;
  if ((NULL != pcName) && ('\0' != pcName[0]))
  {
    apcArgv[iN++] = "--name";
    apcArgv[iN++] = pcName;
  }
  apcArgv[iN++] = "serve-token";
  apcArgv[iN++] = "--port";
  apcArgv[iN++] = acPort;
  apcArgv[iN] = NULL;

  dao_sb_init(&stOut);
  dao_sb_clear(pstOutTok);
  if (DM_TRUE == dao__run_cli_sync(apcArgv, 5000u, &stOut, &i64Code))
  {
    uLen = stOut.uLen;
    while ((uLen > 0u) && (('\n' == stOut.pcData[uLen - 1u]) || ('\r' == stOut.pcData[uLen - 1u])))
    {
      uLen--;
    }
    (void)dao_sb_append_n(pstOutTok, (NULL != stOut.pcData) ? stOut.pcData : "", uLen);
  }
  dao_sb_free(&stOut);
  return ((0 == i64Code) && (pstOutTok->uLen > 0u)) ? DM_TRUE : DM_FALSE;
}

/* ==========================================================================
 * TC-DAO-38 / 39 / 42 / 43 / 45 / 48（单实例在线 HTTP 测试套件）
 * ========================================================================== */

static void test_tc38_host_cors(dm_in uint16 u16Port)
{
  dao_sb_st stResp;
  char acReq[512];
  int iCode = 0;

  dao_sb_init(&stResp);

  /* 伪造 Host: evil.com -> 403 */
  (void)snprintf(acReq, sizeof(acReq),
                 "GET / HTTP/1.1\r\nHost: evil.com\r\nConnection: close\r\n\r\n");
  iCode = dao__http_raw(u16Port, acReq, strlen(acReq), &stResp);
  CHECK(403 == iCode, "TC-DAO-38: forged Host: evil.com returns 403");

  /* 白名单 Origin -> 返回 Access-Control-Allow-Origin */
  (void)snprintf(acReq, sizeof(acReq),
                 "OPTIONS /api/wall HTTP/1.1\r\nHost: 127.0.0.1:%u\r\n"
                 "Origin: http://localhost:5173\r\nConnection: close\r\n\r\n",
                 (unsigned int)u16Port);
  iCode = dao__http_raw(u16Port, acReq, strlen(acReq), &stResp);
  CHECK(204 == iCode, "TC-DAO-38: OPTIONS with allowed origin returns 204");
  CHECK(NULL != strstr(stResp.pcData, "Access-Control-Allow-Origin: http://localhost:5173"),
        "TC-DAO-38: allowed origin receives ACAO header");

  /* 非白名单 Origin -> OPTIONS 403 且 GET 不含 ACAO */
  (void)snprintf(acReq, sizeof(acReq),
                 "OPTIONS /api/wall HTTP/1.1\r\nHost: 127.0.0.1:%u\r\n"
                 "Origin: https://evil.example\r\nConnection: close\r\n\r\n",
                 (unsigned int)u16Port);
  iCode = dao__http_raw(u16Port, acReq, strlen(acReq), &stResp);
  CHECK(403 == iCode, "TC-DAO-38: OPTIONS with disallowed origin returns 403");
  CHECK(NULL == strstr(stResp.pcData, "Access-Control-Allow-Origin:"),
        "TC-DAO-38: disallowed origin never receives ACAO");

  (void)snprintf(acReq, sizeof(acReq),
                 "GET / HTTP/1.1\r\nHost: localhost:%u\r\n"
                 "Origin: https://evil.example\r\nConnection: close\r\n\r\n",
                 (unsigned int)u16Port);
  iCode = dao__http_raw(u16Port, acReq, strlen(acReq), &stResp);
  CHECK(200 == iCode, "TC-DAO-38: localhost Host passes");
  CHECK(NULL == strstr(stResp.pcData, "Access-Control-Allow-Origin:"),
        "TC-DAO-38: GET with disallowed origin omits ACAO");

  /* W3-02: 255B+ 空格拼接绕过 Host / Origin 截断防护 -> 400/431 */
  {
    dao_sb_st stPad;
    size_t uPad = 0u;
    dao_sb_init(&stPad);
    (void)dao_sb_append(&stPad, "GET / HTTP/1.1\r\nHost: 127.0.0.1");
    for (uPad = 0u; uPad < 260u; uPad++)
    {
      (void)dao_sb_append_ch(&stPad, ' ');
    }
    (void)dao_sb_append(&stPad, ".evil.com\r\nConnection: close\r\n\r\n");
    iCode = dao__http_raw(u16Port, stPad.pcData, stPad.uLen, &stResp);
    CHECK((400 == iCode) || (431 == iCode),
          "TC-DAO-38: 255B+ padded Host cannot truncate to 127.0.0.1");

    dao_sb_clear(&stPad);
    (void)dao_sb_appendf(&stPad,
                         "OPTIONS /api/wall HTTP/1.1\r\nHost: 127.0.0.1:%u\r\nOrigin: "
                         "http://localhost",
                         (unsigned int)u16Port);
    for (uPad = 0u; uPad < 260u; uPad++)
    {
      (void)dao_sb_append_ch(&stPad, ' ');
    }
    (void)dao_sb_append(&stPad, ".evil.com\r\nConnection: close\r\n\r\n");
    iCode = dao__http_raw(u16Port, stPad.pcData, stPad.uLen, &stResp);
    CHECK((400 == iCode) || (431 == iCode),
          "TC-DAO-38: 255B+ padded Origin cannot truncate to http://localhost");
    CHECK(NULL == strstr(stResp.pcData, "Access-Control-Allow-Origin:"),
          "TC-DAO-38: padded Origin receives no ACAO");
    dao_sb_free(&stPad);
  }

  /* W3-02: 重复 Host 头 + 冒号前空格畸形 Header 名 -> 400 */
  (void)snprintf(acReq, sizeof(acReq),
                 "GET / HTTP/1.1\r\nHost: 127.0.0.1:%u\r\nHost: evil.com\r\n"
                 "Connection: close\r\n\r\n",
                 (unsigned int)u16Port);
  iCode = dao__http_raw(u16Port, acReq, strlen(acReq), &stResp);
  CHECK(400 == iCode, "TC-DAO-38: duplicate Host header returns 400");

  (void)snprintf(acReq, sizeof(acReq),
                 "GET / HTTP/1.1\r\nHost : 127.0.0.1:%u\r\nConnection: close\r\n\r\n",
                 (unsigned int)u16Port);
  iCode = dao__http_raw(u16Port, acReq, strlen(acReq), &stResp);
  CHECK(400 == iCode, "TC-DAO-43: space before colon in Host header returns 400");

  (void)snprintf(acReq, sizeof(acReq),
                 "POST /api/dao_status HTTP/1.1\r\nHost: 127.0.0.1:%u\r\n"
                 "Content-Length : 2\r\nConnection: close\r\n\r\n{}",
                 (unsigned int)u16Port);
  iCode = dao__http_raw(u16Port, acReq, strlen(acReq), &stResp);
  CHECK(400 == iCode, "TC-DAO-43: space before colon in Content-Length header returns 400");

  dao_sb_free(&stResp);
  return;
}

static void test_tc39_auth_and_anti_spoof(dm_in const char *pcBin, dm_in uint16 u16Port,
                                          dm_in const char *pcTokPath, dm_out dao_sb_st *pstDirTok,
                                          dm_out dao_sb_st *pstPostTok)
{
#ifndef _WIN32
  dm_fs_st stStatReq;
#endif
  dao_sb_st stResp;
  dao_sb_st stBetaTok;
  int iCode = 0;

  /* 检查口令文件存在且权限为 0600（POSIX）/ 可读非空（Windows）+ 向后兼容旧扁平键 */
  CHECK(DM_TRUE == dao_plat_path_is_file(pcTokPath), "TC-DAO-39: serve-<port>.json created");
#ifdef _WIN32
  {
    char *pcTokRaw = NULL;
    size_t uTokRawLen = 0u;
    CHECK((DM_OK == dm_fs_read_file(pcTokPath, (size_t)65536u, &pcTokRaw, &uTokRawLen)) &&
              (uTokRawLen > 0u),
          "TC-DAO-39: token file readable and non-empty on Windows");
    dm_free(pcTokRaw);
  }
#else
  if (0 == dm_fs_stat(NULL, &stStatReq, pcTokPath, NULL))
  {
    unsigned int uMode = (unsigned int)(stStatReq.statbuf.st_mode & 0777u);
    CHECK(0600u == uMode, "TC-DAO-39: token file mode is strictly 0600");
    dm_fs_req_cleanup(&stStatReq);
  }
  else
  {
    CHECK(DM_FALSE, "TC-DAO-39: dm_fs_stat on token file succeeded");
  }
#endif
  {
    char *pcTokJson = NULL;
    size_t uTokLen = 0u;
    dao_json_st *pstTokDoc = NULL;
    dao_error_st stTokErr;
    dao_err_clear(&stTokErr);
    if (DM_OK == dm_fs_read_file(pcTokPath, (size_t)65536u, &pcTokJson, &uTokLen))
    {
      CHECK(DAO_ERR_OK == dao_json_parse(pcTokJson, &pstTokDoc, &stTokErr),
            "TC-DAO-39: serve-<port>.json is valid JSON");
      if (NULL != pstTokDoc)
      {
        const dao_json_st *pstFlatSec =
            dao_json_obj_get(pstTokDoc, "\xe5\xb2\x97\xe4\xbd\x8d\xe5\xaf\x86\xe9\x92\xa5");
        CHECK(NULL != dao_json_obj_get(pstTokDoc, "\xe6\x80\xbb\xe7\x9b\x91"),
              "TC-DAO-39: serve-<port>.json keeps legacy top-level director key");
        CHECK((NULL != pstFlatSec) && (DAO_JSON_STR == pstFlatSec->eType),
              "TC-DAO-39: serve-<port>.json keeps legacy top-level post_secret key");
        /* W3-01: 即便直接用 post_secret 离线硬算 质检·foo 的 sha256，服务端也必须 401 拦截 */
        if ((NULL != pstFlatSec) && (DAO_JSON_STR == pstFlatSec->eType))
        {
          dao_sb_st stMsg;
          dao_sb_st stForgedResp;
          uint8 auDig[32];
          char acHex[65];
          char acForgedTok[DAO_SERVE_POST_TOK_LEN + 1u];
          dao_sb_init(&stMsg);
          dao_sb_init(&stForgedResp);
          (void)dao_sb_append(&stMsg, "dao-post\n");
          (void)dao_sb_append(&stMsg, pstFlatSec->u.pcStr);
          (void)dao_sb_append(&stMsg, "\n\xe8\xb4\xa8\xe6\xa3\x80\xc2\xb7"
                                      "foo");
          dm_sha256_buf(stMsg.pcData, stMsg.uLen, auDig);
          dm_sha256_to_hex(auDig, acHex, sizeof(acHex));
          memcpy(acForgedTok, acHex, DAO_SERVE_POST_TOK_LEN);
          acForgedTok[DAO_SERVE_POST_TOK_LEN] = '\0';
          iCode = dao__http_api(u16Port, "GET", "/api/whoami", acForgedTok,
                                "%E8%B4%A8%E6%A3%80%C2%B7foo", NULL, &stForgedResp);
          CHECK(401 == iCode, "TC-DAO-39: forged QC-prefixed post token rejected with 401");
          dao_sb_free(&stForgedResp);
          dao_sb_free(&stMsg);
        }
        dao_json_free(pstTokDoc);
      }
      dm_free(pcTokJson);
    }
  }

  /* W3-01: 拒绝保留角色前缀（质检·foo / 总监·bar / qc.foo）派生 post_token */
  {
    dao_sb_st stBadTok;
    dao_sb_init(&stBadTok);
    CHECK(DM_FALSE == dao__run_serve_token_cli(pcBin, u16Port, "\xe5\xb2\x97\xe4\xbd\x8d",
                                               "\xe8\xb4\xa8\xe6\xa3\x80\xc2\xb7"
                                               "foo",
                                               &stBadTok),
          "TC-DAO-39: serve-token rejects QC-prefixed post name");
    CHECK(DM_FALSE == dao__run_serve_token_cli(pcBin, u16Port, "\xe5\xb2\x97\xe4\xbd\x8d",
                                               "\xe6\x80\xbb\xe7\x9b\x91\xc2\xb7"
                                               "bar",
                                               &stBadTok),
          "TC-DAO-39: serve-token rejects director-prefixed post name");
    CHECK(DM_FALSE == dao__run_serve_token_cli(pcBin, u16Port, "\xe5\xb2\x97\xe4\xbd\x8d", "qc.foo",
                                               &stBadTok),
          "TC-DAO-39: serve-token rejects dot-separated reserved role prefix");
    dao_sb_free(&stBadTok);
  }

  /* 通过 CLI dao serve-token 读取总监与两个岗位派生口令 */
  dao_sb_init(&stBetaTok);
  CHECK(DM_TRUE ==
            dao__run_serve_token_cli(pcBin, u16Port, "\xe6\x80\xbb\xe7\x9b\x91", NULL, pstDirTok),
        "TC-DAO-39: serve-token reads director token");
  CHECK(DAO_SERVE_TOK_HEX_LEN == pstDirTok->uLen, "TC-DAO-39: director token is 48 hex chars");
  CHECK(DM_TRUE == dao__run_serve_token_cli(pcBin, u16Port, "\xe5\xb2\x97\xe4\xbd\x8d",
                                            "\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7"
                                            "alpha",
                                            pstPostTok),
        "TC-DAO-39: serve-token derives post alpha token");
  CHECK(DAO_SERVE_POST_TOK_LEN == pstPostTok->uLen, "TC-DAO-39: post token is 32 hex chars");
  CHECK(DM_TRUE == dao__run_serve_token_cli(pcBin, u16Port, "\xe5\xb2\x97\xe4\xbd\x8d",
                                            "\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7"
                                            "beta",
                                            &stBetaTok),
        "TC-DAO-39: serve-token derives post beta token");
  CHECK(0 != strcmp(pstPostTok->pcData, stBetaTok.pcData),
        "TC-DAO-39: distinct posts get distinct tokens");

  dao_sb_init(&stResp);

  /* 无口令 -> 401 */
  iCode = dao__http_api(u16Port, "GET", "/api/whoami", NULL, NULL, NULL, &stResp);
  CHECK(401 == iCode, "TC-DAO-39: missing token returns 401");

  /* alpha 口令冒充 beta (X-Dao-Post=研发·beta) -> 401 */
  iCode = dao__http_api(u16Port, "GET", "/api/whoami", pstPostTok->pcData,
                        "%E7%A0%94%E5%8F%91%C2%B7beta", NULL, &stResp);
  CHECK(401 == iCode, "TC-DAO-39: alpha token cannot impersonate beta post");

  /* alpha 口令不带 X-Dao-Post 冒充总监 -> 401 */
  iCode = dao__http_api(u16Port, "GET", "/api/whoami", pstPostTok->pcData, NULL, NULL, &stResp);
  CHECK(401 == iCode, "TC-DAO-39: post token cannot act as director");

  /* alpha 合法访问 /api/whoami -> 200 */
  iCode = dao__http_api(u16Port, "GET", "/api/whoami", pstPostTok->pcData,
                        "%E7%A0%94%E5%8F%91%C2%B7alpha", NULL, &stResp);
  CHECK(200 == iCode, "TC-DAO-39: valid post token + X-Dao-Post returns 200");
  CHECK(NULL != strstr(dao__http_body(&stResp), "alpha"), "TC-DAO-39: whoami returns post name");

  /* 请求体 _as 伪造总监 -> 403 */
  iCode = dao__http_api(
      u16Port, "POST", "/api/dao_status", pstPostTok->pcData, "%E7%A0%94%E5%8F%91%C2%B7alpha",
      "{\"_as\":{\"role\":\"\xe6\x80\xbb\xe7\x9b\x91\",\"name\":\"\xe6\x80\xbb\xe7\x9b\x91\"}}",
      &stResp);
  CHECK(403 == iCode, "TC-DAO-39: _as role spoofing rejected with 403");

  /* 请求体 _as 伪造他人名字 -> 403 */
  iCode = dao__http_api(
      u16Port, "POST", "/api/dao_status", pstPostTok->pcData, "%E7%A0%94%E5%8F%91%C2%B7alpha",
      "{\"_as\":{\"role\":\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"\xe7\xa0\x94\xe5\x8f\x91\xc2\xb7"
      "beta\"}}",
      &stResp);
  CHECK(403 == iCode, "TC-DAO-39: _as name spoofing rejected with 403");

  /* W3-03: _as 非对象 / 非字符串类型 -> 403 */
  iCode = dao__http_api(u16Port, "POST", "/api/dao_status", pstPostTok->pcData,
                        "%E7%A0%94%E5%8F%91%C2%B7alpha", "{\"_as\":\"\xe6\x80\xbb\xe7\x9b\x91\"}",
                        &stResp);
  CHECK(403 == iCode, "TC-DAO-39: non-object _as string rejected with 403");

  iCode = dao__http_api(u16Port, "POST", "/api/dao_status", pstPostTok->pcData,
                        "%E7%A0%94%E5%8F%91%C2%B7alpha", "{\"_as\":{\"role\":123}}", &stResp);
  CHECK(403 == iCode, "TC-DAO-39: non-string _as.role rejected with 403");

  iCode = dao__http_api(u16Port, "POST", "/api/dao_status", pstPostTok->pcData,
                        "%E7%A0%94%E5%8F%91%C2%B7alpha", "{\"_as\":{\"name\":[\"x\"]}}", &stResp);
  CHECK(403 == iCode, "TC-DAO-39: non-string _as.name rejected with 403");

  dao_sb_free(&stResp);
  dao_sb_free(&stBetaTok);
  return;
}

static void test_tc42_api_parity(dm_in uint16 u16Port, dm_in const char *pcDirTok,
                                 dm_in const char *pcPostTok)
{
  dao_sb_st stResp;
  int iCode = 0;

  dao_sb_init(&stResp);

  iCode = dao__http_api(u16Port, "GET", "/api/whoami", pcDirTok, NULL, NULL, &stResp);
  CHECK(200 == iCode, "TC-DAO-42: GET /api/whoami returns 200");
  CHECK(NULL != strstr(dao__http_body(&stResp), "\"ok\":true"), "TC-DAO-42: whoami body ok=true");

  iCode = dao__http_api(u16Port, "GET", "/api/tools", pcDirTok, NULL, NULL, &stResp);
  CHECK(200 == iCode, "TC-DAO-42: GET /api/tools returns 200");
  CHECK(NULL != strstr(dao__http_body(&stResp), "\"dao_approve\""),
        "TC-DAO-42: director /api/tools includes dao_approve");

  iCode = dao__http_api(u16Port, "GET", "/api/wall", pcDirTok, NULL, NULL, &stResp);
  CHECK(200 == iCode, "TC-DAO-42: GET /api/wall returns 200");
  CHECK(NULL != strstr(dao__http_body(&stResp), "dao-demo"),
        "TC-DAO-42: /api/wall contains fixture card dao-demo");
  CHECK((NULL != strstr(dao__http_body(&stResp), "\"episodes\"")) &&
            (NULL != strstr(dao__http_body(&stResp), "\"problems\"")) &&
            (NULL != strstr(dao__http_body(&stResp), "\"open_problems\"")),
        "TC-DAO-42: /api/wall exposes episodes, problems, and open_problems");

  iCode = dao__http_api(u16Port, "GET", "/api/sheet?episode=EP-01", pcDirTok, NULL, NULL, &stResp);
  CHECK(200 == iCode, "TC-DAO-42: GET /api/sheet?episode=EP-01 returns 200");
  CHECK(NULL != strstr(dao__http_body(&stResp), "\"ok\":true"),
        "TC-DAO-42: /api/sheet body ok=true");

  iCode = dao__http_api(u16Port, "GET", "/api/config", pcDirTok, NULL, NULL, &stResp);
  CHECK(200 == iCode, "TC-DAO-42: GET /api/config returns 200");
  CHECK(NULL != strstr(stResp.pcData, "text/plain"), "TC-DAO-42: /api/config is text/plain");
  CHECK(NULL != strstr(dao__http_body(&stResp), "prior = 0.65"),
        "TC-DAO-42: /api/config returns raw TOML");

  /* 合法工具调用：POST /api/dao_start_task */
  iCode = dao__http_api(u16Port, "POST", "/api/dao_start_task", pcPostTok,
                        "%E7%A0%94%E5%8F%91%C2%B7alpha",
                        "{\"episode\":\"EP-01\",\"subtask\":\"sub1\",\"goal\":\"demo task goal 1\","
                        "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                        &stResp);
  CHECK(200 == iCode, "TC-DAO-42: POST /api/dao_start_task returns 200");
  CHECK(NULL != strstr(dao__http_body(&stResp), "\"ok\":true"),
        "TC-DAO-42: start_task returned ok=true");

  /* 回归：多字段 + 合法 _as 调 POST /api/dao_view 必须保留完整业务字段并返 200 含正文 */
  iCode = dao__http_api(u16Port, "POST", "/api/dao_view", pcDirTok, NULL,
                        "{\"id\":\"dao-demo\",\"full\":true,"
                        "\"_as\":{\"role\":\"\xe6\x80\xbb\xe7\x9b\x91\"}}",
                        &stResp);
  CHECK(200 == iCode, "TC-DAO-42: multi-field POST /api/dao_view with valid _as returns 200");
  CHECK(NULL != strstr(dao__http_body(&stResp), "\"ok\":true"),
        "TC-DAO-42: dao_view with valid _as returned ok=true");
  CHECK(NULL != strstr(dao__http_body(&stResp), "\xe7\xa1\xae\xe8\xae\xa4\xe7\x9b\xae\xe6\xa0\x87"),
        "TC-DAO-42: dao_view full=true with valid _as includes card body content");

  /* 未授权操作：岗位调 dao_approve -> 403 */
  iCode =
      dao__http_api(u16Port, "POST", "/api/dao_approve", pcPostTok, "%E7%A0%94%E5%8F%91%C2%B7alpha",
                    "{\"draft\":\"d1\",\"decision\":\"\xe6\x89\xb9\xe5\x87\x86\"}", &stResp);
  CHECK(403 == iCode, "TC-DAO-42: unauthorized post calling dao_approve returns 403");

  dao_sb_free(&stResp);
  return;
}

static void test_tc42_web_sheet_export_contracts(dm_in uint16 u16Port, dm_in const char *pcDirTok)
{
  static const char *const s_apcWallKeys[9] = {
      "cards",    "tasks",   "episodes", "problems", "open_problems",
      "for_user", "pending", "requests", "limits",
  };
  static const char *const s_apcSheetKeys[15] = {
      "task",  "post",     "role",    "subtask",  "date",     "stage",  "kind",    "goal",
      "steps", "backfill", "reviews", "problems", "evidence", "status", "missing",
  };
  static const char *const s_apcExportCols[11] = {
      "\xe4\xbb\xbb\xe5\x8a\xa1",
      "\xe5\xb2\x97\xe4\xbd\x8d",
      "\xe9\x98\xb6\xe6\xae\xb5",
      "\xe7\x8a\xb6\xe6\x80\x81",
      "\xe9\x80\x89\xe5\x8d\xa1",
      "\xe9\x80\x89\xe5\x8d\xa1\xe7\x90\x86\xe7\x94\xb1\xe4\xb8\x8e\xe9\xa2\x84\xe6\x9c\x9f",
      "\xe5\x9b\x9e\xe5\xa1\xab\xe4\xb8\x8e\xe6\x95\x88\xe6\x9e\x9c",
      "\xe8\xaf\x81\xe6\x8d\xae(sha12)",
      "\xe8\xb4\xa8\xe6\xa3\x80/\xe7\x94\xa8\xe6\x88\xb7\xe8\xaf\x84\xe4\xbb\xb7",
      "\xe9\x97\xae\xe9\xa2\x98\xe5\xbd\x92\xe5\x9b\xa0\xe4\xb8\x8e\xe7\xad\x89\xe7\xba\xa7",
      "\xe4\xb8\x8a\xe4\xb8\x8b\xe6\x96\x87\xe7\x8a\xb6\xe6\x80\x81",
  };
  dao_sb_st stResp;
  dao_json_st *pstDoc = NULL;
  dao_error_st stErr;
  int iCode = 0;
  size_t uIdx = 0u;

  dao_sb_init(&stResp);

  /* 1. /api/wall 全量 9 键 + limits.min_uses 硬契约 */
  iCode = dao__http_api(u16Port, "GET", "/api/wall", pcDirTok, NULL, NULL, &stResp);
  CHECK(200 == iCode, "contract: GET /api/wall returns 200");
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_json_parse(dao__http_body(&stResp), &pstDoc, &stErr),
        "contract: /api/wall valid JSON");
  if (NULL != pstDoc)
  {
    const dao_json_st *pstRes = dao_json_obj_get(pstDoc, "result");
    const dao_json_st *pstLim = (NULL != pstRes) ? dao_json_obj_get(pstRes, "limits") : NULL;
    CHECK(NULL != pstRes, "contract: /api/wall has result object");
    if (NULL != pstRes)
    {
      for (uIdx = 0u; uIdx < 9u; uIdx++)
      {
        CHECK(NULL != dao_json_obj_get(pstRes, s_apcWallKeys[uIdx]),
              "contract: /api/wall contains all 9 web-consumed keys");
      }
      CHECK((NULL != pstLim) && (NULL != dao_json_obj_get(pstLim, "min_uses")),
            "contract: /api/wall limits contains min_uses");
    }
    dao_json_free(pstDoc);
    pstDoc = NULL;
  }

  /* 2. /api/sheet 行对象全量 15 字段硬契约 */
  iCode = dao__http_api(u16Port, "GET", "/api/sheet?episode=EP-01", pcDirTok, NULL, NULL, &stResp);
  CHECK(200 == iCode, "contract: GET /api/sheet?episode=EP-01 returns 200");
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_json_parse(dao__http_body(&stResp), &pstDoc, &stErr),
        "contract: /api/sheet valid JSON");
  if (NULL != pstDoc)
  {
    const dao_json_st *pstRes = dao_json_obj_get(pstDoc, "result");
    const dao_json_st *pstRows = (NULL != pstRes) ? dao_json_obj_get(pstRes, "rows") : NULL;
    CHECK((NULL != pstRows) && (DAO_JSON_ARR == pstRows->eType) && (pstRows->u.stArr.uLen >= 1u),
          "contract: /api/sheet returns >=1 row for EP-01");
    if ((NULL != pstRows) && (DAO_JSON_ARR == pstRows->eType) && (pstRows->u.stArr.uLen >= 1u))
    {
      const dao_json_st *pstRow = pstRows->u.stArr.ppstItems[0];
      for (uIdx = 0u; uIdx < 15u; uIdx++)
      {
        CHECK(NULL != dao_json_obj_get(pstRow, s_apcSheetKeys[uIdx]),
              "contract: /api/sheet row contains all 15 required fields");
      }
    }
    dao_json_free(pstDoc);
    pstDoc = NULL;
  }

  /* 3. POST /api/dao_export MD 与零外链 HTML 全部 11 列头硬契约 */
  iCode = dao__http_api(u16Port, "POST", "/api/dao_export", pcDirTok, NULL,
                        "{\"episode\":\"EP-01\",\"format\":\"md\"}", &stResp);
  CHECK(200 == iCode, "contract: POST /api/dao_export format=md returns 200");
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_json_parse(dao__http_body(&stResp), &pstDoc, &stErr),
        "contract: dao_export md valid JSON");
  if (NULL != pstDoc)
  {
    const dao_json_st *pstRes = dao_json_obj_get(pstDoc, "result");
    const dao_json_st *pstContent = (NULL != pstRes) ? dao_json_obj_get(pstRes, "content") : NULL;
    const char *pcMd =
        ((NULL != pstContent) && (DAO_JSON_STR == pstContent->eType)) ? pstContent->u.pcStr : "";
    for (uIdx = 0u; uIdx < 11u; uIdx++)
    {
      CHECK(NULL != strstr(pcMd, s_apcExportCols[uIdx]),
            "contract: dao_export MD contains all 11 column headers");
    }
    dao_json_free(pstDoc);
    pstDoc = NULL;
  }

  iCode = dao__http_api(u16Port, "POST", "/api/dao_export", pcDirTok, NULL,
                        "{\"episode\":\"EP-01\",\"format\":\"html\"}", &stResp);
  CHECK(200 == iCode, "contract: POST /api/dao_export format=html returns 200");
  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_json_parse(dao__http_body(&stResp), &pstDoc, &stErr),
        "contract: dao_export html valid JSON");
  if (NULL != pstDoc)
  {
    const dao_json_st *pstRes = dao_json_obj_get(pstDoc, "result");
    const dao_json_st *pstContent = (NULL != pstRes) ? dao_json_obj_get(pstRes, "content") : NULL;
    const char *pcHtml =
        ((NULL != pstContent) && (DAO_JSON_STR == pstContent->eType)) ? pstContent->u.pcStr : "";
    for (uIdx = 0u; uIdx < 11u; uIdx++)
    {
      dao_sb_st stTh;
      dao_sb_init(&stTh);
      (void)dao_sb_appendf(&stTh, "<th>%s</th>", s_apcExportCols[uIdx]);
      CHECK(NULL != strstr(pcHtml, stTh.pcData),
            "contract: dao_export HTML contains all 11 <th> headers");
      dao_sb_free(&stTh);
    }
    CHECK((NULL == strstr(pcHtml, "http://")) && (NULL == strstr(pcHtml, "https://")),
          "contract: dao_export HTML has zero external URLs");
    dao_json_free(pstDoc);
    pstDoc = NULL;
  }

  dao_sb_free(&stResp);
  return;
}

static void test_tc43_malformed_http(dm_in uint16 u16Port, dm_in const char *pcDirTok)
{
  dao_sb_st stBig;
  dao_sb_st stResp;
  int iCode = 0;
  size_t uIdx = 0u;

  dao_sb_init(&stBig);
  dao_sb_init(&stResp);

  /* 1. 超长 Header (> 16 KiB) -> 431 */
  (void)dao_sb_append(&stBig, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nX-Pad: ");
  for (uIdx = 0u; uIdx < 17000u; uIdx++)
  {
    (void)dao_sb_append_ch(&stBig, 'A');
  }
  (void)dao_sb_append(&stBig, "\r\n\r\n");
  iCode = dao__http_raw(u16Port, stBig.pcData, stBig.uLen, &stResp);
  CHECK(431 == iCode, "TC-DAO-43: >16KB header returns 431");

  /* 2. 负 Content-Length -> 400 */
  {
    const char *pcNeg = "POST /api/dao_status HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                        "Content-Length: -5\r\nConnection: close\r\n\r\n";
    iCode = dao__http_raw(u16Port, pcNeg, strlen(pcNeg), &stResp);
    CHECK(400 == iCode, "TC-DAO-43: negative Content-Length returns 400");
  }

  /* 3. 超大 Body Content-Length (> 4 MiB) -> 413 */
  {
    const char *pcHuge = "POST /api/dao_status HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                         "Content-Length: 99999999\r\nConnection: close\r\n\r\n";
    iCode = dao__http_raw(u16Port, pcHuge, strlen(pcHuge), &stResp);
    CHECK(413 == iCode, "TC-DAO-43: >4MiB Content-Length returns 413");
  }

  /* 4. 慢速半包断连（发送半个请求后立即关套接字） */
  {
    dm_loop_st stLoop;
    dao__http_client_st stCli;
    struct sockaddr_in stAddr;
    const char *pcHalf = "POST /api/dao_status HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 50";

    memset(&stCli, 0, sizeof(stCli));
    stCli.pcReq = pcHalf;
    stCli.uReqLen = strlen(pcHalf);
    stCli.bHalfDrop = DM_TRUE;
    dao_sb_init(&stCli.stResp);
    (void)dm_loop_init(&stLoop);
    (void)dm_tcp_init(&stLoop, &stCli.stTcp);
    dm_handle_set_data((dm_handle_st *)&stCli.stTcp, &stCli);
    dm_req_set_data((dm_req_st *)&stCli.stConn, &stCli);
    (void)dm_ip4_addr("127.0.0.1", (int)u16Port, &stAddr);
    (void)dm_tcp_connect(&stCli.stConn, &stCli.stTcp, (const struct sockaddr *)&stAddr,
                         dao__cli_connect_cb);
    (void)dm_run(&stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&stLoop);
    dao_sb_free(&stCli.stResp);
  }

  /* 畸形包后服务保持健康 */
  iCode = dao__http_api(u16Port, "GET", "/api/whoami", pcDirTok, NULL, NULL, &stResp);
  CHECK(200 == iCode, "TC-DAO-43: server stays healthy after malformed & half-packet drops");

  dao_sb_free(&stResp);
  dao_sb_free(&stBig);
  return;
}

typedef struct dao__blocked_write_arg
{
  uint16 u16Port;
  const char *pcPostTok;
  int iCode;
} dao__blocked_write_arg_st;

static void dao__blocked_write_thread(dm_io void *pvArg)
{
  dao__blocked_write_arg_st *pstA = (dao__blocked_write_arg_st *)pvArg;
  dao_sb_st stResp;

  dao_sb_init(&stResp);
  pstA->iCode = dao__http_api(pstA->u16Port, "POST", "/api/dao_start_task", pstA->pcPostTok,
                              "%E7%A0%94%E5%8F%91%C2%B7alpha",
                              "{\"episode\":\"EP-02\",\"subtask\":\"sub_blk\","
                              "\"goal\":\"blocked write demo goal\","
                              "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\"}",
                              &stResp);
  dao_sb_free(&stResp);
  return;
}

static void test_tc41_threadpool_nonblocking(dm_in const char *pcRoot, dm_in uint16 u16Port,
                                             dm_in const char *pcDirTok,
                                             dm_in const char *pcPostTok)
{
  dao_lock_t *pstLock = NULL;
  dao_error_st stErr;
  dm_thread_t tWrite;
  dao__blocked_write_arg_st stWArg;
  dm_loop_st stLoop;
  dao__http_client_st astClis[20];
  char acReq[512];
  struct sockaddr_in stAddr;
  size_t uIdx = 0u;
  uint64 u64T0 = 0u;
  double dElapsedMs = 0.0;
  size_t uOkCount = 0u;

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_records_lock_acquire(pcRoot, "demo-flow", 5u, &pstLock, &stErr),
        "TC-DAO-41: acquired external dm_flock");

  memset(&stWArg, 0, sizeof(stWArg));
  stWArg.u16Port = u16Port;
  stWArg.pcPostTok = pcPostTok;
  CHECK(0 == dm_thread_create(&tWrite, dao__blocked_write_thread, &stWArg),
        "TC-DAO-41: spawned blocked write thread");
  dm_sleep(100u);

  (void)snprintf(acReq, sizeof(acReq),
                 "GET /api/wall HTTP/1.1\r\nHost: 127.0.0.1:%u\r\n"
                 "X-Dao-Token: %s\r\nConnection: close\r\n\r\n",
                 (unsigned int)u16Port, pcDirTok);
  (void)dm_ip4_addr("127.0.0.1", (int)u16Port, &stAddr);
  (void)dm_loop_init(&stLoop);
  memset(astClis, 0, sizeof(astClis));
  u64T0 = dm_hrtime();
  for (uIdx = 0u; uIdx < 20u; uIdx++)
  {
    astClis[uIdx].pcReq = acReq;
    astClis[uIdx].uReqLen = strlen(acReq);
    dao_sb_init(&astClis[uIdx].stResp);
    (void)dm_tcp_init(&stLoop, &astClis[uIdx].stTcp);
    dm_handle_set_data((dm_handle_st *)&astClis[uIdx].stTcp, &astClis[uIdx]);
    dm_req_set_data((dm_req_st *)&astClis[uIdx].stConn, &astClis[uIdx]);
    (void)dm_tcp_connect(&astClis[uIdx].stConn, &astClis[uIdx].stTcp,
                         (const struct sockaddr *)&stAddr, dao__cli_connect_cb);
  }
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  dElapsedMs = (double)(dm_hrtime() - u64T0) / 1000000.0;
  (void)dm_loop_close(&stLoop);

  for (uIdx = 0u; uIdx < 20u; uIdx++)
  {
    if ((NULL != astClis[uIdx].stResp.pcData) &&
        (0 == strncmp(astClis[uIdx].stResp.pcData, "HTTP/1.1 200 ", 13u)))
    {
      uOkCount++;
    }
    dao_sb_free(&astClis[uIdx].stResp);
  }
  CHECK(20u == uOkCount, "TC-DAO-41: all 20 concurrent /api/wall returned 200 OK while lock held");
  CHECK(dElapsedMs < 100.0, "TC-DAO-41: 20 concurrent /api/wall finished in < 100 ms");
  CHECK(0 == stWArg.iCode, "TC-DAO-41: write request remained blocked while external lock held");

  dao_records_lock_release(pstLock);
  (void)dm_thread_join(&tWrite);
  CHECK(200 == stWArg.iCode, "TC-DAO-41: blocked write completed with 200 OK after lock release");
  return;
}

static void test_tc45_flow_panels(dm_in const char *pcRoot, dm_in uint16 u16Port,
                                  dm_in const char *pcDirTok)
{
  dao_sb_st stResp;
  int iCode = 0;

  dao_sb_init(&stResp);

  /* 未配置扩展声明 -> 平滑降级 degraded:true, panels:[] */
  iCode = dao__http_api(u16Port, "GET", "/api/flow-panels", pcDirTok, NULL, NULL, &stResp);
  CHECK(200 == iCode, "TC-DAO-45: GET /api/flow-panels returns 200 when degraded");
  CHECK(NULL != strstr(dao__http_body(&stResp), "\"degraded\":true"),
        "TC-DAO-45: degraded=true when flow tool absent");
  CHECK(NULL != strstr(dao__http_body(&stResp), "\"panels\":[]"),
        "TC-DAO-45: panels empty when degraded");

  /* 写入流级扩展面板清单 -> 动态暴露扩展 Tab */
  dao__write_text(pcRoot, "yong/demo-flow/qi/public/flow_panels.json",
                  "{\"panels\":[{\"id\":\"demo-tab\",\"title\":\"Demo Panel\",\"ready\":true}]}\n");
  iCode = dao__http_api(u16Port, "GET", "/api/flow-panels", pcDirTok, NULL, NULL, &stResp);
  CHECK(200 == iCode, "TC-DAO-45: GET /api/flow-panels returns 200 when ready");
  CHECK(NULL != strstr(dao__http_body(&stResp), "\"degraded\":false"),
        "TC-DAO-45: degraded=false when panel manifest present");
  CHECK(NULL != strstr(dao__http_body(&stResp), "\"demo-tab\""),
        "TC-DAO-45: returns declared extension panel");

  dao_sb_free(&stResp);
  return;
}

static void test_tc49_wave2_model_stats_lock_and_ui(dm_in const char *pcRoot, dm_in uint16 u16Port,
                                                    dm_in const char *pcDirTok,
                                                    dm_in const char *pcPostTok)
{
  dao_sb_st stResp;
  dao_error_st stErr;
  const char *pcBody = NULL;
  int iCode = 0;

  dao_sb_init(&stResp);
  dao_err_clear(&stErr);

  /* 1. GET /api/lock-status 未加锁 -> 加锁 -> 解锁 + 严禁暴露写锁接口 */
  iCode = dao__http_api(u16Port, "GET", "/api/lock-status", pcDirTok, NULL, NULL, &stResp);
  pcBody = dao__http_body(&stResp);
  CHECK(200 == iCode, "Wave2: GET /api/lock-status returns 200 when unlocked");
  CHECK((NULL != strstr(pcBody, "\"ok\":true")) && (NULL != strstr(pcBody, "\"locked\":false")),
        "Wave2: /api/lock-status reports unlocked initially");

  CHECK(DAO_ERR_OK == dao_lock_set(pcRoot, "user", "wave2 serve lock", &stErr),
        "Wave2: dao_lock_set succeeded");
  iCode = dao__http_api(u16Port, "GET", "/api/lock-status", pcDirTok, NULL, NULL, &stResp);
  pcBody = dao__http_body(&stResp);
  CHECK(200 == iCode, "Wave2: GET /api/lock-status returns 200 when locked");
  CHECK((NULL != strstr(pcBody, "\"locked\":true")) &&
            (NULL != strstr(pcBody, "\"local_file_lock\":true")) &&
            (NULL != strstr(pcBody, "wave2 serve lock")),
        "Wave2: /api/lock-status reports active local_file lock and reason");

  iCode = dao__http_api(u16Port, "POST", "/api/dao_lock", pcDirTok, NULL, "{}", &stResp);
  CHECK(404 == iCode, "Wave2: POST /api/dao_lock is not exposed");
  iCode = dao__http_api(u16Port, "POST", "/api/dao_unlock", pcDirTok, NULL, "{}", &stResp);
  CHECK(404 == iCode, "Wave2: POST /api/dao_unlock is not exposed");

  CHECK(DAO_ERR_OK == dao_lock_unlock(pcRoot, "user", "done", &stErr),
        "Wave2: dao_lock_unlock succeeded");
  iCode = dao__http_api(u16Port, "GET", "/api/lock-status", pcDirTok, NULL, NULL, &stResp);
  pcBody = dao__http_body(&stResp);
  CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"locked\":false")),
        "Wave2: /api/lock-status returns locked:false after unlock");

  /* 2. 写入一条带 model 标识的已完成任务并校验 GET /api/model-stats 及其查询过滤 */
  {
    char acTaskId[64];
    char acPayload[512];
    dao_json_st *pstDoc = NULL;
    const dao_json_st *pstRes = NULL;
    const dao_json_st *pstTid = NULL;

    acTaskId[0] = '\0';
    iCode = dao__http_api(u16Port, "POST", "/api/dao_start_task", pcPostTok,
                          "%E7%A0%94%E5%8F%91%C2%B7alpha",
                          "{\"episode\":\"EP-W2\",\"subtask\":\"sub_ms\","
                          "\"goal\":\"wave2 model stats verification\","
                          "\"kind\":\"\xe5\x9b\xba\xe5\xae\x9a\","
                          "\"model\":\"serve-demo-m1\"}",
                          &stResp);
    CHECK(200 == iCode, "Wave2: seeded task with model=serve-demo-m1");
    if (DAO_ERR_OK == dao_json_parse(dao__http_body(&stResp), &pstDoc, &stErr))
    {
      pstRes = dao_json_obj_get(pstDoc, "result");
      pstTid = (NULL != pstRes) ? dao_json_obj_get(pstRes, "task") : NULL;
      if ((NULL != pstTid) && (DAO_JSON_STR == pstTid->eType))
      {
        (void)snprintf(acTaskId, sizeof(acTaskId), "%s", pstTid->u.pcStr);
      }
      dao_json_free(pstDoc);
      pstDoc = NULL;
    }
    CHECK('\0' != acTaskId[0], "Wave2: extracted seeded task id");

    (void)snprintf(acPayload, sizeof(acPayload), "{\"id\":\"fa-demo\",\"task\":\"%s\"}", acTaskId);
    iCode = dao__http_api(u16Port, "POST", "/api/dao_view", pcPostTok,
                          "%E7%A0%94%E5%8F%91%C2%B7alpha", acPayload, &stResp);
    CHECK(200 == iCode, "Wave2: viewed fa-demo before selecting chain");

    (void)snprintf(acPayload, sizeof(acPayload),
                   "{\"task\":\"%s\",\"cards\":[\"fa-demo\",\"shu-demo\"],"
                   "\"reason\":\"wave2 serve test\"}",
                   acTaskId);
    iCode = dao__http_api(u16Port, "POST", "/api/dao_select_chain", pcPostTok,
                          "%E7%A0%94%E5%8F%91%C2%B7alpha", acPayload, &stResp);
    CHECK(200 == iCode, "Wave2: selected card chain for model stats task");

    {
      dao_sb_st stArt;
      dao_sb_st stFinBody;
      dao_sb_init(&stArt);
      dao_sb_init(&stFinBody);
      (void)dao_plat_path_join(&stArt, pcRoot, "ti/config.toml");
      (void)dao_sb_appendf(&stFinBody,
                           "{\"task\":\"%s\",\"achieved\":\"\xe5\x85\xa8\xe8\xbe\xbe\xe6\x88\x90\","
                           "\"result\":\"wave2 model stats done\",\"effect\":5,\"quick\":true,"
                           "\"outputs\":[",
                           acTaskId);
      (void)dao_json_append_str(&stFinBody, stArt.pcData);
      (void)dao_sb_append(&stFinBody, "]}");
      iCode = dao__http_api(u16Port, "POST", "/api/dao_finish", pcPostTok,
                            "%E7%A0%94%E5%8F%91%C2%B7alpha", stFinBody.pcData, &stResp);
      CHECK(200 == iCode, "Wave2: finished task for model stats verification");
      dao_sb_free(&stFinBody);
      dao_sb_free(&stArt);
    }
  }

  iCode = dao__http_api(u16Port, "GET", "/api/model-stats", pcDirTok, NULL, NULL, &stResp);
  pcBody = dao__http_body(&stResp);
  CHECK(200 == iCode, "Wave2: GET /api/model-stats returns 200");
  CHECK((NULL != strstr(pcBody, "\"ok\":true")) &&
            (NULL != strstr(pcBody, "\"policy\":\"report_to_user_only_never_auto_switch\"")) &&
            (NULL != strstr(pcBody, "\"model\":\"serve-demo-m1\"")),
        "Wave2: /api/model-stats returns policy and serve-demo-m1 entry");

  iCode = dao__http_api(u16Port, "GET",
                        "/api/model-stats?flow=demo-flow&model=serve-demo-m1&role=%E7%A0%94%E5%8F%91",
                        pcDirTok, NULL, NULL, &stResp);
  pcBody = dao__http_body(&stResp);
  CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"model\":\"serve-demo-m1\"")) &&
            (NULL != strstr(pcBody, "\"finished_tasks\":1")) &&
            (NULL != strstr(pcBody, "\"green_zone_tasks\":1")),
        "Wave2: /api/model-stats?flow=&model=&role= filters matching finished green-zone pair");

  iCode = dao__http_api(u16Port, "GET", "/api/model-stats?model=no-such-model-999", pcDirTok, NULL,
                        NULL, &stResp);
  pcBody = dao__http_body(&stResp);
  CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"total_pairs\":0")),
        "Wave2: /api/model-stats?model=nonexistent returns total_pairs=0");

  iCode = dao__http_api(u16Port, "GET", "/api/model-stats?flow=ti", pcDirTok, NULL, NULL, &stResp);
  pcBody = dao__http_body(&stResp);
  CHECK((200 == iCode) &&
            (NULL != strstr(pcBody, "\"policy\":\"report_to_user_only_never_auto_switch\"")),
        "Wave2: /api/model-stats?flow=ti supports ti ledger query");

  iCode = dao__http_api(u16Port, "GET", "/api/model-stats?flow=../escape", pcDirTok, NULL, NULL,
                        &stResp);
  CHECK(400 == iCode, "Wave2: /api/model-stats rejects path traversal in flow param");

  dao_sb_free(&stResp);
  return;
}

static void test_tc48_rapid_polling(dm_in uint16 u16Port, dm_in const char *pcDirTok)
{
  dao_sb_st stResp;
  size_t uIdx = 0u;
  size_t uOk = 0u;

  dao_sb_init(&stResp);
  for (uIdx = 0u; uIdx < 200u; uIdx++)
  {
    int iCode = dao__http_api(u16Port, "GET", "/api/whoami", pcDirTok, NULL, NULL, &stResp);
    if (200 == iCode)
    {
      uOk++;
    }
  }
  CHECK(200u == uOk, "TC-DAO-48: 200 rapid HTTP requests all returned 200 OK");
  dao_sb_free(&stResp);
  return;
}

/* ==========================================================================
 * TC-DAO-40: 4 条活跃 HTTP/1.1 keep-alive 连接 + SIGTERM <= 500ms 优雅退出
 * ========================================================================== */

typedef struct dao__ka_ctx
{
  dao__srv_child_st *pstSrv;
  dao__http_client_st astClis[4];
  bool_t bKilled;
  uint64 u64KillNs;
} dao__ka_ctx_st;

static void dao__ka_check_cb(dm_io dm_timer_st *pstT)
{
  dao__ka_ctx_st *pstK = (dao__ka_ctx_st *)dm_handle_get_data((dm_handle_st *)pstT);
  size_t uReady = 0u;
  size_t uClosed = 0u;
  size_t uIdx = 0u;

  for (uIdx = 0u; uIdx < 4u; uIdx++)
  {
    if (DM_TRUE == pstK->astClis[uIdx].bGotResp)
    {
      uReady++;
    }
    if (DM_TRUE == pstK->astClis[uIdx].bPeerClosed)
    {
      uClosed++;
    }
  }
  if ((DM_FALSE == pstK->bKilled) && (4u == uReady))
  {
    pstK->bKilled = DM_TRUE;
    pstK->u64KillNs = dm_hrtime();
    dao__srv_trigger_stop(pstK->pstSrv);
  }
  else if ((DM_TRUE == pstK->bKilled) && (4u == uClosed))
  {
    (void)dm_timer_stop(pstT);
    dm_close((dm_handle_st *)pstT, NULL);
  }
  return;
}

static void test_tc40_graceful_shutdown(dm_io dao__srv_child_st *pstSrv, dm_in const char *pcDirTok)
{
  dm_loop_st stLoop;
  dm_timer_st stTimer;
  dao__ka_ctx_st stKa;
  char acReq[512];
  char acTokPath[512];
  struct sockaddr_in stAddr;
  size_t uIdx = 0u;
  size_t uPeerClosed = 0u;
  double dMs = 0.0;

  (void)snprintf(acTokPath, sizeof(acTokPath), "%s", pstSrv->acTokenPath);
  (void)snprintf(acReq, sizeof(acReq),
                 "GET /api/whoami HTTP/1.1\r\nHost: 127.0.0.1:%u\r\n"
                 "X-Dao-Token: %s\r\nConnection: keep-alive\r\n\r\n",
                 (unsigned int)pstSrv->u16Port, pcDirTok);

  memset(&stKa, 0, sizeof(stKa));
  stKa.pstSrv = pstSrv;
  (void)dm_ip4_addr("127.0.0.1", (int)pstSrv->u16Port, &stAddr);
  (void)dm_loop_init(&stLoop);
  for (uIdx = 0u; uIdx < 4u; uIdx++)
  {
    stKa.astClis[uIdx].pcReq = acReq;
    stKa.astClis[uIdx].uReqLen = strlen(acReq);
    stKa.astClis[uIdx].bKeepOpen = DM_TRUE;
    dao_sb_init(&stKa.astClis[uIdx].stResp);
    (void)dm_tcp_init(&stLoop, &stKa.astClis[uIdx].stTcp);
    dm_handle_set_data((dm_handle_st *)&stKa.astClis[uIdx].stTcp, &stKa.astClis[uIdx]);
    dm_req_set_data((dm_req_st *)&stKa.astClis[uIdx].stConn, &stKa.astClis[uIdx]);
    (void)dm_tcp_connect(&stKa.astClis[uIdx].stConn, &stKa.astClis[uIdx].stTcp,
                         (const struct sockaddr *)&stAddr, dao__cli_connect_cb);
  }
  (void)dm_timer_init(&stLoop, &stTimer);
  dm_handle_set_data((dm_handle_st *)&stTimer, &stKa);
  (void)dm_timer_start(&stTimer, dao__ka_check_cb, 10u, 10u);
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);

  for (uIdx = 0u; uIdx < 4u; uIdx++)
  {
    if (DM_TRUE == stKa.astClis[uIdx].bPeerClosed)
    {
      uPeerClosed++;
    }
    dao_sb_free(&stKa.astClis[uIdx].stResp);
  }
  (void)dm_thread_join(&pstSrv->tThread);
  dMs =
      (double)((pstSrv->u64ExitNs >= stKa.u64KillNs) ? (pstSrv->u64ExitNs - stKa.u64KillNs) : 0u) /
      1000000.0;

  CHECK(4u == uPeerClosed, "TC-DAO-40: all 4 active keep-alive connections closed on SIGTERM");
  CHECK(0 == pstSrv->i64ExitCode, "TC-DAO-40: server exited with code 0");
  CHECK(dMs <= 500.0, "TC-DAO-40: server exited within <= 500 ms");
  CHECK(DM_FALSE == dao_plat_path_exists(acTokPath),
        "TC-DAO-40: serve-<port>.json deleted on graceful exit");

  dm_cond_destroy(&pstSrv->tCond);
  dm_mutex_destroy(&pstSrv->tMu);
  dao_sb_free(&pstSrv->stOutBuf);
  return;
}

/* ==========================================================================
 * TC-DAO-44: 单文件复制到空目录运行 dao serve 访问 GET /（离线零外链）
 * ========================================================================== */

static void test_tc44_embedded_offline_web(dm_in const char *pcBin, dm_in const char *pcRoot,
                                           dm_in const char *pcTmpBase)
{
  dao_sb_st stIsoDir;
  dao_sb_st stIsoBin;
  dm_fs_st stCopyReq;
  dao__srv_child_st stSrv;
  dao_sb_st stResp;
  char acReq[256];
  const char *pcHtml = NULL;
  int iCode = 0;
  int64 i64Exit = -1;

  dao_sb_init(&stIsoDir);
  dao_sb_init(&stIsoBin);
  (void)dao_plat_path_join(&stIsoDir, pcTmpBase, "empty_cwd");
  (void)dm_fs_mkdir_p(stIsoDir.pcData, 0755);
  {
    size_t uBinLen = strlen(pcBin);
    const char *pcName = ((uBinLen >= 4u) && (0 == dao_strcasecmp(pcBin + uBinLen - 4u, ".exe")))
                             ? "dao_standalone.exe"
                             : "dao_standalone";
    (void)dao_plat_path_join(&stIsoBin, stIsoDir.pcData, pcName);
  }

  CHECK(0 == dm_fs_copyfile(NULL, &stCopyReq, pcBin, stIsoBin.pcData, 0, NULL),
        "TC-DAO-44: copied standalone dao binary to isolated empty dir");
  dm_fs_req_cleanup(&stCopyReq);

  CHECK(DM_TRUE == dao__srv_start(&stSrv, stIsoBin.pcData, pcRoot, "demo-flow", stIsoDir.pcData),
        "TC-DAO-44: standalone binary started dao serve from empty dir");
  dao_sb_init(&stResp);
  (void)snprintf(acReq, sizeof(acReq),
                 "GET / HTTP/1.1\r\nHost: 127.0.0.1:%u\r\nConnection: close\r\n\r\n",
                 (unsigned int)stSrv.u16Port);
  iCode = dao__http_raw(stSrv.u16Port, acReq, strlen(acReq), &stResp);
  pcHtml = dao__http_body(&stResp);
  CHECK(200 == iCode, "TC-DAO-44: GET / returns 200 OK");
  CHECK(NULL != strstr(pcHtml, "@font-face"), "TC-DAO-44: embedded inter.css @font-face inlined");
  CHECK(NULL == strstr(pcHtml, "/*\xe5\xad\x97\xe4\xbd\x93*/"),
        "TC-DAO-44: font placeholder fully replaced");
  CHECK(NULL == strstr(pcHtml, "http://"), "TC-DAO-44: zero external http:// URLs");
  CHECK(NULL == strstr(pcHtml, "https://"), "TC-DAO-44: zero external https:// URLs");
  CHECK(NULL == strstr(pcHtml, "<script src"), "TC-DAO-44: zero external <script src");
  CHECK(NULL == strstr(pcHtml, "<link "), "TC-DAO-44: zero external <link>");
  CHECK((NULL != strstr(pcHtml, "/api/model-stats")) &&
            (NULL != strstr(pcHtml, "\xe6\xa8\xa1\xe5\x9e\x8b \xc3\x97 \xe5\xb2\x97\xe4\xbd\x8d\xe8\x83\xbd\xe5\x8a\x9b\xe4\xbd\x93\xe6\xa3\x80")) &&
            (NULL != strstr(pcHtml, "\xe7\xbb\x9d\xe4\xb8\x8d\xe8\x87\xaa\xe5\x8a\xa8\xe5\x88\x87\xe6\x8d\xa2")),
        "Wave2: offline HTML includes model-stats panel and never-auto-switch policy");
  CHECK((NULL != strstr(pcHtml, "/api/lock-status")) &&
            (NULL != strstr(pcHtml, "dk-lock-badge")),
        "Wave2: offline HTML includes framework lock-status badge");
  CHECK((NULL != strstr(pcHtml, "renderMermaidCard")) && (NULL != strstr(pcHtml, "dk-mmd")) &&
            (NULL != strstr(pcHtml, "sequenceDiagram")) &&
            (NULL != strstr(pcHtml, "\xe5\xa4\x8d\xe5\x88\xb6\xe6\xba\x90\xe7\xa0\x81")),
        "Wave2: offline HTML includes offline Mermaid sequence/flowchart card viewer");

  (void)dao__srv_stop(&stSrv, &i64Exit);
  CHECK(0 == i64Exit, "TC-DAO-44: isolated server stopped cleanly");
  dao_sb_free(&stResp);
  dao_sb_free(&stIsoBin);
  dao_sb_free(&stIsoDir);
  return;
}

/* ==========================================================================
 * TC-DAO-46: 3 台设备 .jsonl 交叉 dao sync 单调水位线合并 + 幂等验证
 * ========================================================================== */

static void test_tc46_sync_3devices(dm_in const char *pcBin, dm_in const char *pcTmpBase)
{
  dao_sb_st stRepo;
  dao_sb_st stPeers;
  dao_sync_report_st stRep1;
  dao_sync_report_st stRep2;
  dao_record_store_st stStore;
  dao_event_list_st stEvs;
  dao_load_report_st stLoadRep;
  dao_error_st stErr;
  dao_sb_st stRecDir;
  dao_sb_st stOut;
  dao_sb_init(&stRepo);
  dao_sb_init(&stPeers);
  (void)dao_plat_path_join(&stRepo, pcTmpBase, "sync_repo");
  (void)dao_plat_path_join(&stPeers, pcTmpBase, "sync_peers");
  dao__setup_fixture(stRepo.pcData);

  /* 设备 A：3 条记录（含 1 条与 B 重叠） */
  dao__write_text(stPeers.pcData, "dev-a.jsonl",
                  "{\"id\":\"ev-a-1\",\"ts\":1000,\"device\":\"dev-a\",\"actor\":{\"role\":"
                  "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"\xe5\xb2\x97\xe4\xbd\x8d\xc2\xb7"
                  "alpha\",\"platform\":\"cli\"},\"kind\":\"task_started\",\"task\":\"t1\","
                  "\"data\":{\"episode\":\"EP-S\",\"subtask\":\"s1\",\"goal\":\"g1\"}}\n"
                  "{\"id\":\"ev-a-2\",\"ts\":1010,\"device\":\"dev-a\",\"actor\":{\"role\":"
                  "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"\xe5\xb2\x97\xe4\xbd\x8d\xc2\xb7"
                  "alpha\",\"platform\":\"cli\"},\"kind\":\"card_viewed\",\"task\":\"t1\",\"data\":"
                  "{\"card\":\"dao-demo\"}}\n"
                  "{\"id\":\"ev-dup-1\",\"ts\":1020,\"device\":\"dev-a\",\"actor\":{\"role\":"
                  "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"\xe5\xb2\x97\xe4\xbd\x8d\xc2\xb7"
                  "alpha\",\"platform\":\"cli\"},\"kind\":\"card_viewed\",\"task\":\"t1\",\"data\":"
                  "{\"card\":\"fa-demo\"}}\n");

  /* 设备 B：4 条记录（含 1 条与 A 重复的 ev-dup-1） */
  dao__write_text(stPeers.pcData, "dev-b.jsonl",
                  "{\"id\":\"ev-dup-1\",\"ts\":1020,\"device\":\"dev-a\",\"actor\":{\"role\":"
                  "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"\xe5\xb2\x97\xe4\xbd\x8d\xc2\xb7"
                  "alpha\",\"platform\":\"cli\"},\"kind\":\"card_viewed\",\"task\":\"t1\",\"data\":"
                  "{\"card\":\"fa-demo\"}}\n"
                  "{\"id\":\"ev-b-1\",\"ts\":1030,\"device\":\"dev-b\",\"actor\":{\"role\":"
                  "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"\xe5\xb2\x97\xe4\xbd\x8d\xc2\xb7"
                  "beta\",\"platform\":\"cli\"},\"kind\":\"task_started\",\"task\":\"t2\",\"data\":"
                  "{\"episode\":\"EP-S\",\"subtask\":\"s2\",\"goal\":\"g2\"}}\n"
                  "{\"id\":\"ev-b-2\",\"ts\":1040,\"device\":\"dev-b\",\"actor\":{\"role\":"
                  "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"\xe5\xb2\x97\xe4\xbd\x8d\xc2\xb7"
                  "beta\",\"platform\":\"cli\"},\"kind\":\"card_viewed\",\"task\":\"t2\",\"data\":{"
                  "\"card\":\"shu-demo\"}}\n"
                  "{\"id\":\"ev-b-3\",\"ts\":1050,\"device\":\"dev-b\",\"actor\":{\"role\":"
                  "\"\xe5\xb2\x97\xe4\xbd\x8d\",\"name\":\"\xe5\xb2\x97\xe4\xbd\x8d\xc2\xb7"
                  "beta\",\"platform\":\"cli\"},\"kind\":\"task_abandoned\",\"task\":\"t2\","
                  "\"data\":{\"reason\":\"test\"}}\n");

  /* 设备 C：2 条记录 */
  dao__write_text(stPeers.pcData, "dev-c.jsonl",
                  "{\"id\":\"ev-c-1\",\"ts\":1060,\"device\":\"dev-c\",\"actor\":{\"role\":"
                  "\"\xe6\x80\xbb\xe7\x9b\x91\",\"name\":\"\xe6\x80\xbb\xe7\x9b\x91\",\"platform\":"
                  "\"cli\"},\"kind\":\"settled_added\",\"data\":{\"id\":\"st-1\",\"content\":"
                  "\"rule1\",\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\"}}\n"
                  "{\"id\":\"ev-c-2\",\"ts\":1070,\"device\":\"dev-c\",\"actor\":{\"role\":"
                  "\"\xe6\x80\xbb\xe7\x9b\x91\",\"name\":\"\xe6\x80\xbb\xe7\x9b\x91\",\"platform\":"
                  "\"cli\"},\"kind\":\"settled_added\",\"data\":{\"id\":\"st-2\",\"content\":"
                  "\"rule2\",\"scope\":\"\xe5\x85\xa8\xe5\xb1\x80\"}}\n");

  dao_err_clear(&stErr);
  CHECK(DAO_ERR_OK == dao_sync_from(stRepo.pcData, "demo-flow", stPeers.pcData, &stRep1, &stErr),
        "TC-DAO-46: first 3-device dao_sync_from succeeded");
  CHECK(3u == stRep1.uFilesScanned, "TC-DAO-46: scanned 3 device jsonl files");
  CHECK(8u == stRep1.uEventsAdded, "TC-DAO-46: merged exact union of 8 unique events");
  CHECK(1u == stRep1.uEventsSkipped, "TC-DAO-46: deduplicated 1 overlapping event");
  dao_sync_report_free(&stRep1);

  /* 二次重复 sync -> 严格幂等 added==0 */
  CHECK(DAO_ERR_OK == dao_sync_from(stRepo.pcData, "demo-flow", stPeers.pcData, &stRep2, &stErr),
        "TC-DAO-46: second repeat dao_sync_from succeeded");
  CHECK(0u == stRep2.uEventsAdded, "TC-DAO-46: repeat sync adds strictly 0 events");
  CHECK(9u == stRep2.uEventsSkipped, "TC-DAO-46: repeat sync skips all 9 lines");
  dao_sync_report_free(&stRep2);

  /* 加载合并后账本校验事件总数严格 == 8 */
  dao_sb_init(&stRecDir);
  (void)dao_plat_path_join(&stRecDir, stRepo.pcData, "yong/demo-flow/data/records");
  (void)dao_records_store_init(stRecDir.pcData, "test-dev", &stStore);
  CHECK(DAO_ERR_OK == dao_records_load(&stStore, &stEvs, &stLoadRep, &stErr),
        "TC-DAO-46: merged records load cleanly");
  CHECK(8u == stEvs.uLen, "TC-DAO-46: merged ledger has exactly 8 events");
  dao_load_report_free(&stLoadRep);
  dao_event_list_free(&stEvs);
  dao_records_store_free(&stStore);
  dao_sb_free(&stRecDir);

  /* CLI `dao sync --from ... --json` 冒烟 */
  {
    const char *apcArgv[] = {pcBin,    "--root", stRepo.pcData, "--flow",       "demo-flow",
                             "--json", "sync",   "--from",      stPeers.pcData, NULL};
    int64 i64CliExit = -1;
    dao_sb_init(&stOut);
    CHECK(DM_TRUE == dao__run_cli_sync(apcArgv, 5000u, &stOut, &i64CliExit),
          "TC-DAO-46: CLI dao sync spawned");
    CHECK(0 == i64CliExit, "TC-DAO-46: CLI dao sync exited 0");
    CHECK(NULL != strstr((NULL != stOut.pcData) ? stOut.pcData : "", "\"events_added\": 0"),
          "TC-DAO-46: CLI dao sync confirms idempotent 0 added");
    dao_sb_free(&stOut);
  }

  /* DAO-080 M3.0: --flow ti sync 必须写入 <repo>/ti/data/records，绝不生成 <repo>/yong/ti/ */
  {
    dao_sync_report_st stTiRep1;
    dao_sync_report_st stTiRep2;
    dao_sb_st stTiRecDir;
    dao_sb_st stGhostDir;

    dao_err_clear(&stErr);
    CHECK(DAO_ERR_OK == dao_sync_from(stRepo.pcData, "ti", stPeers.pcData, &stTiRep1, &stErr),
          "TC-DAO-46/M3.0: --flow ti sync_from succeeded");
    CHECK(8u == stTiRep1.uEventsAdded, "TC-DAO-46/M3.0: ti sync merged 8 unique events");
    dao_sync_report_free(&stTiRep1);

    CHECK(DAO_ERR_OK == dao_sync_from(stRepo.pcData, "ti", stPeers.pcData, &stTiRep2, &stErr),
          "TC-DAO-46/M3.0: repeat --flow ti sync_from succeeded");
    CHECK(0u == stTiRep2.uEventsAdded, "TC-DAO-46/M3.0: repeat ti sync adds 0 events");
    dao_sync_report_free(&stTiRep2);

    dao_sb_init(&stTiRecDir);
    dao_sb_init(&stGhostDir);
    (void)dao_plat_path_join(&stTiRecDir, stRepo.pcData, "ti/data/records");
    (void)dao_plat_path_join(&stGhostDir, stRepo.pcData, "yong/ti");
    CHECK(DM_TRUE == dao_plat_path_is_dir(stTiRecDir.pcData),
          "TC-DAO-46/M3.0: ti/data/records exists");
    CHECK(DM_FALSE == dao_plat_path_exists(stGhostDir.pcData),
          "TC-DAO-46/M3.0: ghost yong/ti directory MUST NOT be created");
    dao_sb_free(&stGhostDir);
    dao_sb_free(&stTiRecDir);
  }

  dao_sb_free(&stPeers);
  dao_sb_free(&stRepo);
  return;
}

/* ==========================================================================
 * TC-DAO-47: dao replay 另份体配置回放（纯只读零写盘 + 真仓 1,909 记录）
 * ========================================================================== */

static void test_tc47_replay_readonly(dm_in const char *pcBin, dm_in const char *pcTmpBase)
{
  char acRealRoot[512];
  dao_sb_st stAltCfg;
  dao_sb_st stRecDir;
  dao_sb_st stOut;
  uint64 u64SigBefore = 0u;
  uint64 u64SigAfter = 0u;
  int64 i64CliExit = -1;

  {
    const char *pcAltToml = "schema = 1\n"
                            "[score]\n"
                            "prior = 0.90\n"
                            "[score.source]\n"
                            "user = 5.0\n"
                            "qc = 3.0\n";
    dao_sb_init(&stAltCfg);
    (void)dao_plat_path_join(&stAltCfg, pcTmpBase, "alt_config.toml");
    (void)dm_fs_write_atomic(stAltCfg.pcData, pcAltToml, strlen(pcAltToml), 0644);
  }

  if ((DM_OK == dao_plat_getenv("DAO_TEST_REPO_ROOT", acRealRoot, sizeof(acRealRoot))) &&
      ('\0' != acRealRoot[0]))
  {
    dao_sb_init(&stRecDir);
    (void)dao_plat_path_join(&stRecDir, acRealRoot, "yong/video-flow/data/records");
    if (DM_TRUE == dao_plat_path_is_dir(stRecDir.pcData))
    {
      const char *apcArgv[] = {pcBin,
                               "--root",
                               acRealRoot,
                               "--flow",
                               "video-flow",
                               "--role",
                               "\xe6\x80\xbb\xe7\x9b\x91",
                               "dao_replay",
                               "--config",
                               stAltCfg.pcData,
                               NULL};
      (void)dao_records_dir_sig(stRecDir.pcData, &u64SigBefore);
      dao_sb_init(&stOut);
      CHECK(DM_TRUE == dao__run_cli_sync(apcArgv, 10000u, &stOut, &i64CliExit),
            "TC-DAO-47: CLI dao_replay --config spawned on real repo");
      CHECK(0 == i64CliExit, "TC-DAO-47: CLI dao_replay exited 0");
      {
        dao_json_st *pstDoc = NULL;
        dao_error_st stIgn;
        dao_err_clear(&stIgn);
        CHECK(DAO_ERR_OK ==
                  dao_json_parse((NULL != stOut.pcData) ? stOut.pcData : "{}", &pstDoc, &stIgn),
              "TC-DAO-47: replay output is valid JSON");
        if (NULL != pstDoc)
        {
          const dao_json_st *pstChg = dao_json_obj_get(pstDoc, "changed");
          CHECK((NULL != pstChg) && (DAO_JSON_INT == pstChg->eType) && (pstChg->u.i64Val > 0),
                "TC-DAO-47: modified score prior produces >0 changed cards on real repo");
          dao_json_free(pstDoc);
        }
      }
      (void)dao_records_dir_sig(stRecDir.pcData, &u64SigAfter);
      CHECK(u64SigBefore == u64SigAfter,
            "TC-DAO-47: real repo records dir signature unchanged (pure read-only)");
      dao_sb_free(&stOut);
    }
    dao_sb_free(&stRecDir);
  }
  else
  {
    dao_ctx_st *pstCtx = NULL;
    dao_actor_st stAct;
    dao_call_req_st stReq;
    dao_sb_st stJsonOut;
    dao_sb_st stArgs;
    dao_error_st stErr;
    dao_sb_st stRepo;

    dao_sb_init(&stRepo);
    (void)dao_plat_path_join(&stRepo, pcTmpBase, "replay_repo");
    dao__setup_fixture(stRepo.pcData);
    dao_err_clear(&stErr);
    CHECK(DAO_ERR_OK == dao_ctx_open(stRepo.pcData, "demo-flow", &pstCtx, &stErr),
          "TC-DAO-47: opened fallback replay fixture");
    memset(&stAct, 0, sizeof(stAct));
    stAct.eRole = DAO_ROLE_DIRECTOR;
    stAct.pcName = "\xe6\x80\xbb\xe7\x9b\x91";
    dao_sb_init(&stArgs);
    dao_sb_init(&stJsonOut);
    (void)dao_sb_append(&stArgs, "{\"config\":");
    (void)dao_json_append_str(&stArgs, stAltCfg.pcData);
    (void)dao_sb_append_ch(&stArgs, '}');
    memset(&stReq, 0, sizeof(stReq));
    stReq.pstCtx = pstCtx;
    stReq.pstActor = &stAct;
    stReq.pcTool = "dao_replay";
    stReq.pcArgsJson = stArgs.pcData;
    CHECK(DAO_ERR_OK == dao_call(&stReq, &stJsonOut, &stErr),
          "TC-DAO-47: fallback dao_replay succeeded");
    dao_sb_free(&stJsonOut);
    dao_sb_free(&stArgs);
    dao_ctx_free(pstCtx);
    dao_sb_free(&stRepo);
  }
  dao_sb_free(&stAltCfg);
  return;
}

static void check_slub_zero_leaks(void)
{
  static const int s_aiTags[] = {
      DAO_MEM_TAG_UTIL,  DAO_MEM_TAG_JSON,   DAO_MEM_TAG_TOML,    DAO_MEM_TAG_CARD,
      DAO_MEM_TAG_STATE, DAO_MEM_TAG_SEARCH, DAO_MEM_TAG_SERVICE, DAO_MEM_TAG_HTTP,
  };
  size_t uIdx = 0u;
  uint64 u64TotalBlocks = 0u;
  uint64 u64TotalBytes = 0u;

  for (uIdx = 0u; uIdx < sizeof(s_aiTags) / sizeof(s_aiTags[0]); uIdx++)
  {
    dm_mem_tag_stat_st stStat;
    memset(&stStat, 0, sizeof(stStat));
    dm_mem_tag_stat(s_aiTags[uIdx], &stStat);
    u64TotalBlocks += stStat.u64LiveBlocks;
    u64TotalBytes += stStat.u64LiveBytes;
  }
  CHECK(0u == u64TotalBlocks, "TC-DAO-48: DM SLUB live blocks == 0 across all tags");
  CHECK(0u == u64TotalBytes, "TC-DAO-48: DM SLUB live bytes == 0 across all tags");
  CHECK(0u == dm_mem_bad_free_count(), "TC-DAO-48: dm_mem_bad_free_count() == 0");
  return;
}

static void test_usage_probe_cli(dm_in const char *pcBin, dm_in const char *pcRepo,
                                 dm_in const char *pcTmpBase)
{
  dao_sb_st stTrPath;
  dao_spawn_cfg_st stCfg;
  dao_spawn_res_st stRes;
  const char *pcSample =
      "{\"type\":\"PLANNER_RESPONSE\",\"source\":\"MODEL\",\"input_tokens\":12000,"
      "\"cache_read_tokens\":80000}\n"
      "{\"type\":\"CHECKPOINT\",\"source\":\"SYSTEM\",\"input_tokens\":15000,"
      "\"cache_read_tokens\":120000,\"content\":\"<CONTEXT_SUMMARY>\"}\n"
      "{\"type\":\"PLANNER_RESPONSE\",\"source\":\"MODEL\",\"input_tokens\":20000,"
      "\"cache_read_tokens\":30000}\n";
  const char *apcCmd[9];
  const char *apcSt[10];

  dao_sb_init(&stTrPath);
  (void)dao_plat_path_join(&stTrPath, pcTmpBase, "sample_transcript.jsonl");
  (void)dm_fs_write_atomic(stTrPath.pcData, pcSample, strlen(pcSample), 0644);
  apcCmd[0] = pcBin;
  apcCmd[1] = "--root";
  apcCmd[2] = pcRepo;
  apcCmd[3] = "--flow";
  apcCmd[4] = "demo-flow";
  apcCmd[5] = "usage-probe";
  apcCmd[6] = "--transcript";
  apcCmd[7] = stTrPath.pcData;
  apcCmd[8] = NULL;
  memset(&stCfg, 0, sizeof(stCfg));
  stCfg.pcFile = pcBin;
  stCfg.ppcArgv = apcCmd;
  stCfg.u32TimeoutMs = 5000u;
  CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode),
        "usage-probe CLI exits 0");
  CHECK((NULL != stRes.stStdout.pcData) && (NULL != strstr(stRes.stStdout.pcData, "\"turns\":2")) &&
            (NULL != strstr(stRes.stStdout.pcData, "\"compact_count\":1")) &&
            (NULL != strstr(stRes.stStdout.pcData, "\"peak_context\":135000")) &&
            (NULL != strstr(stRes.stStdout.pcData, "\"overweight\":true")),
        "usage-probe accurately extracts turns=2, compact_count=1, peak_context=135000");
  dao_spawn_res_free(&stRes);

  apcSt[0] = pcBin;
  apcSt[1] = "--root";
  apcSt[2] = pcRepo;
  apcSt[3] = "--flow";
  apcSt[4] = "demo-flow";
  apcSt[5] = "--role";
  apcSt[6] = "\xe6\x80\xbb\xe7\x9b\x91";
  apcSt[7] = "status";
  apcSt[8] = "--brief";
  apcSt[9] = NULL;
  stCfg.ppcArgv = apcSt;
  CHECK((DM_OK == dao_plat_spawn_sync(&stCfg, &stRes)) && (0 == stRes.i64ExitCode),
        "dao status --brief CLI exits 0");
  CHECK((NULL != stRes.stStdout.pcData) && (stRes.stStdout.uLen > 0u) &&
            (stRes.stStdout.uLen <= 2048u),
        "dao status --brief prints <= 2048 bytes recovery markdown");
  dao_spawn_res_free(&stRes);
  dao_sb_free(&stTrPath);
  return;
}

static bool_t dao__make_symlink(dm_in const char *pcTarget, dm_in const char *pcLink)
{
  dm_fs_st stReq;
  int iRc = 0;

  memset(&stReq, 0, sizeof(stReq));
  iRc = dm_fs_symlink(NULL, &stReq, pcTarget, pcLink, 0, NULL);
  dm_fs_req_cleanup(&stReq);
  return (0 == iRc) ? DM_TRUE : DM_FALSE;
}

static void test_tc50_botflow_gov_and_cross_flow(dm_in const char *pcBin, dm_in const char *pcRepo,
                                                 dm_in const char *pcTmpBase)
{
  dao__srv_child_st stGov;
  dao_sb_st stDirTok;
  dao_sb_st stPostTok;
  dao_sb_st stQcTok;
  dao_sb_st stResp;
  dao_sb_st stProjDir;
  dao_sb_st stAgentsPath;
  dao_sb_st stDotDaoDir;
  dao_sb_st stSymDir;
  dao_sb_st stSymTarget;
  dao_sb_st stSymAgents;
  dao_sb_st stBody;
  dao_error_st stErr;
  dao_json_st *pstDoc = NULL;
  const char *pcBody = NULL;
  int64 i64Exit = -1;
  int64 i64CachedTs1 = 0;
  int iCode = 0;
  char acDraftId[128];

  memset(acDraftId, 0, sizeof(acDraftId));
  dao_sb_init(&stDirTok);
  dao_sb_init(&stPostTok);
  dao_sb_init(&stQcTok);
  dao_sb_init(&stResp);
  dao_sb_init(&stProjDir);
  dao_sb_init(&stAgentsPath);
  dao_sb_init(&stDotDaoDir);
  dao_sb_init(&stSymDir);
  dao_sb_init(&stSymTarget);
  dao_sb_init(&stSymAgents);
  dao_sb_init(&stBody);

  /* 补齐体层 SKILL.md（5 切片）、agents_inject_template.md、shi-ti-lead.md 与 demo-flow config.toml */
  dao__write_text(pcRepo, "ti/skill/dao/SKILL.md",
                  "---\nname: dao\n---\n# dao\n\n"
                  "## \xe5\x85\xa8\xe5\x91\x98\n- \xe5\x85\xa8\xe5\x91\x98\xe8\xa7\x84\xe7\x9f\xa9\n\n"
                  "## \xe5\xb2\x97\xe4\xbd\x8d\n- \xe5\xb2\x97\xe4\xbd\x8d\xe8\xa7\x84\xe7\x9f\xa9\n\n"
                  "## \xe8\xb4\xa8\xe6\xa3\x80\n- \xe8\xb4\xa8\xe6\xa3\x80\xe8\xa7\x84\xe7\x9f\xa9\n\n"
                  "## \xe5\xb7\xa5\xe5\xa4\xb4\n- \xe5\xb7\xa5\xe5\xa4\xb4\xe8\xa7\x84\xe7\x9f\xa9\n\n"
                  "## \xe6\x80\xbb\xe7\x9b\x91\n- \xe6\x80\xbb\xe7\x9b\x91\xe8\xa7\x84\xe7\x9f\xa9\n");
  dao__write_text(pcRepo, "ti/skill/dao/agents_inject_template.md",
                  "<!-- dao:begin version=\"0.2.1\" -->\n## dao anchor\n<!-- dao:end -->\n");
  dao__write_text(pcRepo, "ti/shi/public/shi-ti-lead.md",
                  "---\nid: shi-ti-lead\nlayer: \xe5\x8a\xbf\nmode: \xe5\x9b\xba\xe5\xae\x9a\n"
                  "title: \xe6\x80\xbb\xe5\x85\xa5\xe5\x8f\xa3\nuse_when: \xe5\x86\xb7\xe5\x90\xaf\n"
                  "lifecycle: \xe5\x9c\xa8\xe7\x94\xa8\nversion: 1\n---\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\n1. \xe5\x85\xa5\xe5\x8f\xa3\n");
  dao__write_text(pcRepo, "yong/demo-flow/config.toml", "flow = \"demo-flow\"\nschema = 1\n");

  /* 准备项目巡检目录 */
  (void)dao_plat_path_join(&stProjDir, pcTmpBase, "audit_proj");
  (void)dm_fs_mkdir_p(stProjDir.pcData, 0755);
  (void)dao_plat_path_join(&stAgentsPath, stProjDir.pcData, "AGENTS.md");
  (void)dao_plat_path_join(&stDotDaoDir, stProjDir.pcData, ".dao");

  /* 启动治理态 dao --flow ti serve */
  CHECK(DM_TRUE == dao__srv_start_ex(&stGov, pcBin, pcRepo, "ti", NULL, DM_TRUE),
        "TC-DAO-50: dao --flow ti serve started");
  if (DM_TRUE == stGov.bReady)
  {
    CHECK(DM_TRUE == dao__run_serve_token_cli(pcBin, stGov.u16Port, "\xe6\x80\xbb\xe7\x9b\x91", NULL,
                                              &stDirTok),
          "TC-DAO-50: read director token");
    CHECK(DM_TRUE == dao__run_serve_token_cli(pcBin, stGov.u16Port, "\xe5\xb2\x97\xe4\xbd\x8d",
                                              "dev1", &stPostTok),
          "TC-DAO-50: read post token");
    CHECK(DM_TRUE == dao__run_serve_token_cli(pcBin, stGov.u16Port, "\xe8\xb4\xa8\xe6\xa3\x80", NULL,
                                              &stQcTok),
          "TC-DAO-50: read qc token");

    /* 0. HTML 治理视图嵌入验证 */
    iCode = dao__http_api(stGov.u16Port, "GET", "/?mode=botflow", NULL, NULL, NULL, &stResp);
    pcBody = dao__http_body(&stResp);
    CHECK((200 == iCode) && (NULL != strstr(pcBody, "bf-gov-shell")) &&
              (NULL != strstr(pcBody, "bf:plugin:ready")) &&
              (NULL != strstr(pcBody, "bf:context:update")),
          "TC-DAO-50: GET /?mode=botflow serves BotFlow governance shell and handshake");

    /* 1. GET /api/ti-overview */
    iCode = dao__http_api(stGov.u16Port, "GET", "/api/ti-overview", stPostTok.pcData, "dev1", NULL,
                          &stResp);
    pcBody = dao__http_body(&stResp);
    CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"cards\":[")) &&
              (NULL != strstr(pcBody, "\"always_on\":{")) &&
              (NULL != strstr(pcBody, "\"budget_bytes\":32768")) &&
              (NULL != strstr(pcBody, "\"cap85_bytes\":27852")) &&
              (NULL != strstr(pcBody, "\"agents_template\":{")),
          "TC-DAO-50: GET /api/ti-overview returns cards, always_on budget and agents_template");
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_json_parse(pcBody, &pstDoc, &stErr))
    {
      const dao_json_st *pstRes = dao_json_obj_get(pstDoc, "result");
      const dao_json_st *pstSl = (NULL != pstRes) ? dao_json_obj_get(pstRes, "slices") : NULL;
      const dao_json_st *pstAll = (NULL != pstSl) ? dao_json_obj_get(pstSl, "all") : NULL;
      const dao_json_st *pstPost = (NULL != pstSl) ? dao_json_obj_get(pstSl, "post") : NULL;
      const dao_json_st *pstQc = (NULL != pstSl) ? dao_json_obj_get(pstSl, "qc") : NULL;
      const dao_json_st *pstFore = (NULL != pstSl) ? dao_json_obj_get(pstSl, "foreman") : NULL;
      const dao_json_st *pstDir = (NULL != pstSl) ? dao_json_obj_get(pstSl, "director") : NULL;
      CHECK((NULL != pstAll) && (pstAll->uStrLen > 0u) && (NULL != pstPost) &&
                (pstPost->uStrLen > 0u) && (NULL != pstQc) && (pstQc->uStrLen > 0u) &&
                (NULL != pstFore) && (pstFore->uStrLen > 0u) && (NULL != pstDir) &&
                (pstDir->uStrLen > 0u),
            "TC-DAO-50: GET /api/ti-overview slices (all/post/qc/foreman/director) all non-empty");
      dao_json_free(pstDoc);
      pstDoc = NULL;
    }

    /* 2. GET /api/queue-all 权限收口：DIRECTOR 200，POST/QC 403；?section=all 归一化返 200 */
    iCode = dao__http_api(stGov.u16Port, "GET", "/api/queue-all", stDirTok.pcData, NULL, NULL,
                          &stResp);
    pcBody = dao__http_body(&stResp);
    CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"flows_scanned\"")) &&
              (NULL != strstr(pcBody, "\"by_flow\"")),
          "TC-DAO-50: GET /api/queue-all returns 200 for director");

    iCode = dao__http_api(stGov.u16Port, "GET", "/api/queue-all?section=all&include_quiet=1",
                          stDirTok.pcData, NULL, NULL, &stResp);
    pcBody = dao__http_body(&stResp);
    CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"flows_scanned\"")) &&
              (NULL != strstr(pcBody, "\"items\":[")),
          "TC-DAO-50: GET /api/queue-all?section=all normalizes section and returns 200");

    iCode = dao__http_api(stGov.u16Port, "GET", "/api/queue-all", stPostTok.pcData, "dev1", NULL,
                          &stResp);
    CHECK(403 == iCode, "TC-DAO-50: GET /api/queue-all blocks POST role with 403");

    iCode = dao__http_api(stGov.u16Port, "GET", "/api/queue-all", stQcTok.pcData, NULL, NULL,
                          &stResp);
    CHECK(403 == iCode, "TC-DAO-50: GET /api/queue-all blocks QC role with 403");

    /* 3. GET /api/health-check（全流 + oss + doctor + 5s 缓存） */
    iCode = dao__http_api(stGov.u16Port, "GET", "/api/health-check", stPostTok.pcData, "dev1", NULL,
                          &stResp);
    pcBody = dao__http_body(&stResp);
    CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"flows\":[")) &&
              (NULL != strstr(pcBody, "\"oss\":{")) &&
              (NULL != strstr(pcBody, "\"findings_count\":0")) &&
              (NULL != strstr(pcBody, "\"doctor\":{")),
          "TC-DAO-50: GET /api/health-check returns flows, oss findings_count=0 and doctor");
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_json_parse(pcBody, &pstDoc, &stErr))
    {
      const dao_json_st *pstRes = dao_json_obj_get(pstDoc, "result");
      const dao_json_st *pstTs = (NULL != pstRes) ? dao_json_obj_get(pstRes, "checked_at_ms") : NULL;
      const dao_json_st *pstDr = (NULL != pstRes) ? dao_json_obj_get(pstRes, "doctor") : NULL;
      const dao_json_st *pstDrHealthy = (NULL != pstDr) ? dao_json_obj_get(pstDr, "healthy") : NULL;
      const dao_json_st *pstDrOk = (NULL != pstDr) ? dao_json_obj_get(pstDr, "ok") : NULL;
      CHECK((NULL != pstDrHealthy) && (DAO_JSON_BOOL == pstDrHealthy->eType),
            "TC-DAO-50: GET /api/health-check doctor object always sets boolean healthy");
      if ((NULL != pstDrHealthy) && (DAO_JSON_BOOL == pstDrHealthy->eType) &&
          (NULL != pstDrOk) && (DAO_JSON_BOOL == pstDrOk->eType))
      {
        CHECK(pstDrHealthy->u.bVal == pstDrOk->u.bVal,
              "TC-DAO-50: GET /api/health-check doctor.healthy matches doctor.ok");
      }
      if ((NULL != pstTs) && (DAO_JSON_INT == pstTs->eType))
      {
        i64CachedTs1 = pstTs->u.i64Val;
      }
      dao_json_free(pstDoc);
      pstDoc = NULL;
    }
    iCode = dao__http_api(stGov.u16Port, "GET", "/api/health-check", stPostTok.pcData, "dev1", NULL,
                          &stResp);
    pcBody = dao__http_body(&stResp);
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_json_parse(pcBody, &pstDoc, &stErr))
    {
      const dao_json_st *pstRes = dao_json_obj_get(pstDoc, "result");
      const dao_json_st *pstTs = (NULL != pstRes) ? dao_json_obj_get(pstRes, "checked_at_ms") : NULL;
      CHECK((200 == iCode) && (NULL != pstTs) && (i64CachedTs1 == pstTs->u.i64Val),
            "TC-DAO-50: GET /api/health-check reuses 5s TTL cache");
      dao_json_free(pstDoc);
      pstDoc = NULL;
    }
    dm_sleep(20);
    iCode = dao__http_api(stGov.u16Port, "GET", "/api/health-check?force=1", stPostTok.pcData, "dev1",
                          NULL, &stResp);
    pcBody = dao__http_body(&stResp);
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_json_parse(pcBody, &pstDoc, &stErr))
    {
      const dao_json_st *pstRes = dao_json_obj_get(pstDoc, "result");
      const dao_json_st *pstTs = (NULL != pstRes) ? dao_json_obj_get(pstRes, "checked_at_ms") : NULL;
      CHECK((200 == iCode) && (NULL != pstTs) && (pstTs->u.i64Val >= i64CachedTs1),
            "TC-DAO-50: GET /api/health-check?force=1 recomputes cleanly");
      dao_json_free(pstDoc);
      pstDoc = NULL;
    }

    /* 4. POST /api/project-audit（排在 POST /api/ 通配前 + 5 项负向路径安全 + 只读 0 写盘） */
    dao_sb_clear(&stBody);
    (void)dao_sb_append(&stBody, "{\"proj_path\":");
    dao_json_append_str(&stBody, stProjDir.pcData);
    (void)dao_sb_append(&stBody, "}");

    iCode = dao__http_api(stGov.u16Port, "POST", "/api/project-audit", stPostTok.pcData, "dev1",
                          stBody.pcData, &stResp);
    CHECK(403 == iCode, "TC-DAO-50: POST /api/project-audit blocks POST role with 403");

    iCode = dao__http_api(stGov.u16Port, "POST", "/api/project-audit", stDirTok.pcData, NULL,
                          stBody.pcData, &stResp);
    pcBody = dao__http_body(&stResp);
    CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"exists\":true")) &&
              (NULL != strstr(pcBody, "\"agents_md_status\":\"missing\"")) &&
              (NULL != strstr(pcBody, "\"has_dao_state\":false")),
          "TC-DAO-50: POST /api/project-audit routes before wildcard and reports missing");
    CHECK(DM_FALSE == dao_plat_path_exists(stAgentsPath.pcData),
          "TC-DAO-50: POST /api/project-audit is strictly read-only (0 disk writes)");

    /* 写入最新版本 AGENTS.md + .dao -> up_to_date & has_dao_state=true */
    {
      dao_inject_res_st stInjRes;
      dao_err_clear(&stErr);
      memset(&stInjRes, 0, sizeof(stInjRes));
      (void)dao_inject_agents(stAgentsPath.pcData, DM_FALSE, &stInjRes, &stErr);
      (void)dm_fs_mkdir_p(stDotDaoDir.pcData, 0755);
    }
    iCode = dao__http_api(stGov.u16Port, "POST", "/api/project-audit", stDirTok.pcData, NULL,
                          stBody.pcData, &stResp);
    pcBody = dao__http_body(&stResp);
    CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"agents_md_status\":\"up_to_date\"")) &&
              (NULL != strstr(pcBody, "\"has_dao_state\":true")),
          "TC-DAO-50: POST /api/project-audit reports up_to_date and has_dao_state=true");

    /* 旧版本 AGENTS.md -> outdated */
    dao__write_text(stProjDir.pcData, "AGENTS.md",
                    "<!-- dao:begin version=\"0.0.1\" -->\nold\n<!-- dao:end -->\n");
    iCode = dao__http_api(stGov.u16Port, "POST", "/api/project-audit", stDirTok.pcData, NULL,
                          stBody.pcData, &stResp);
    pcBody = dao__http_body(&stResp);
    CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"agents_md_status\":\"outdated\"")),
          "TC-DAO-50: POST /api/project-audit reports outdated");

    /* 负向 1：相对路径 -> 400 */
    iCode = dao__http_api(stGov.u16Port, "POST", "/api/project-audit", stDirTok.pcData, NULL,
                          "{\"proj_path\":\"relative/dir\"}", &stResp);
    CHECK(400 == iCode, "TC-DAO-50: project-audit rejects relative path with 400");

    /* 负向 2：.. 路径穿越 -> 400 */
    iCode = dao__http_api(stGov.u16Port, "POST", "/api/project-audit", stDirTok.pcData, NULL,
                          "{\"proj_path\":\"/tmp/../etc\"}", &stResp);
    CHECK(400 == iCode, "TC-DAO-50: project-audit rejects .. traversal with 400");

    /* 负向 3a：控制字符 -> 400 */
    iCode = dao__http_api(stGov.u16Port, "POST", "/api/project-audit", stDirTok.pcData, NULL,
                          "{\"proj_path\":\"/tmp/bad\\nline\"}", &stResp);
    CHECK(400 == iCode, "TC-DAO-50: project-audit rejects control chars with 400");

    /* 负向 3b：>1024 B 超长路径 -> 400 */
    {
      dao_sb_st stLong;
      size_t uL = 0u;
      dao_sb_init(&stLong);
      (void)dao_sb_append(&stLong, "{\"proj_path\":\"/");
      for (uL = 0u; uL < 1030u; uL++)
      {
        (void)dao_sb_append_n(&stLong, "a", 1u);
      }
      (void)dao_sb_append(&stLong, "\"}");
      iCode = dao__http_api(stGov.u16Port, "POST", "/api/project-audit", stDirTok.pcData, NULL,
                            stLong.pcData, &stResp);
      CHECK(400 == iCode, "TC-DAO-50: project-audit rejects >1024 B path with 400");
      dao_sb_free(&stLong);
    }

    /* 负向 4：AGENTS.md 符号链接 -> 403 */
    (void)dao_plat_path_join(&stSymDir, pcTmpBase, "audit_sym");
    (void)dm_fs_mkdir_p(stSymDir.pcData, 0755);
    (void)dao_plat_path_join(&stSymTarget, pcTmpBase, "secret_target.txt");
    (void)dm_fs_write_atomic(stSymTarget.pcData, "secret", 6u, 0600);
    (void)dao_plat_path_join(&stSymAgents, stSymDir.pcData, "AGENTS.md");
    if (DM_TRUE == dao__make_symlink(stSymTarget.pcData, stSymAgents.pcData))
    {
      dao_sb_clear(&stBody);
      (void)dao_sb_append(&stBody, "{\"proj_path\":");
      dao_json_append_str(&stBody, stSymDir.pcData);
      (void)dao_sb_append(&stBody, "}");
      iCode = dao__http_api(stGov.u16Port, "POST", "/api/project-audit", stDirTok.pcData, NULL,
                            stBody.pcData, &stResp);
      CHECK(403 == iCode, "TC-DAO-50: project-audit rejects symlink AGENTS.md with 403");
    }

    /* 5. POST /api/<tool> 跨流路由校验 + 服务端硬拦 dao_write / dao_user_edit */
    iCode = dao__http_api(stGov.u16Port, "POST", "/api/dao_report_gap", stDirTok.pcData, NULL,
                          "{\"target_flow\":\"no-such-flow\",\"kind\":\"\xe7\xbc\xba\xe5\x8d\xa1\","
                          "\"layer\":\"\xe6\x9c\xaf\",\"goal\":\"bad\",\"note\":\"bad\"}",
                          &stResp);
    CHECK(400 == iCode, "TC-DAO-50: invalid target_flow rejected with 400");

    /* 跨流提 gap 到 demo-flow 并在 /api/queue-all 中可查 */
    iCode = dao__http_api(
        stGov.u16Port, "POST", "/api/dao_report_gap", stDirTok.pcData, NULL,
        "{\"target_flow\":\"demo-flow\",\"kind\":\"\xe7\xbc\xba\xe5\x8d\xa1\","
        "\"layer\":\"\xe6\x9c\xaf\",\"goal\":\"cross-flow-gap\","
        "\"note\":\"verify cross flow routing\"}",
        &stResp);
    CHECK(200 == iCode, "TC-DAO-50: cross-flow dao_report_gap to demo-flow returns 200");

    iCode = dao__http_api(stGov.u16Port, "GET", "/api/queue-all?section=gaps", stDirTok.pcData,
                          NULL, NULL, &stResp);
    pcBody = dao__http_body(&stResp);
    CHECK((200 == iCode) && (NULL != strstr(pcBody, "cross-flow-gap")),
          "TC-DAO-50: GET /api/queue-all surfaces cross-flow gap from demo-flow");

    /* D75-U3-02: /api/wall 与 /api/sheet 支持按 ?flow= 查期次与轨迹，防无参 /api/sheet 400 */
    iCode = dao__http_api(stGov.u16Port, "GET", "/api/wall?flow=demo-flow", stDirTok.pcData, NULL,
                          NULL, &stResp);
    pcBody = dao__http_body(&stResp);
    CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"episodes\"")),
          "TC-DAO-50: GET /api/wall?flow=demo-flow returns 200 with episodes");

    iCode = dao__http_api(stGov.u16Port, "GET", "/api/sheet?flow=demo-flow&episode=EP-01",
                          stDirTok.pcData, NULL, NULL, &stResp);
    pcBody = dao__http_body(&stResp);
    CHECK((200 == iCode) && (NULL != strstr(pcBody, "\"rows\"")) &&
              (NULL != strstr(pcBody, "\"zone\"")),
          "TC-DAO-50: GET /api/sheet?flow=demo-flow&episode=EP-01 returns 200 with trace zone");

    iCode = dao__http_api(stGov.u16Port, "GET", "/api/wall?flow=no-such-flow", stDirTok.pcData,
                          NULL, NULL, &stResp);
    CHECK(400 == iCode, "TC-DAO-50: GET /api/wall?flow=no-such-flow returns 400");

    /* 跨流在 demo-flow 起草并通过 POST /api/dao_approve(decision=驳回, target_flow=demo-flow) 审批 */
    iCode = dao__http_api(
        stGov.u16Port, "POST", "/api/dao_draft", stPostTok.pcData, "dev1",
        "{\"target_flow\":\"demo-flow\",\"kind\":\"\xe6\x94\xb9\xe5\x8d\xa1\",\"card\":\"shu-demo\","
        "\"change\":\"\xe6\x8e\xaa\xe8\xbe\x9e\",\"what\":\"cross flow draft test\","
        "\"content\":\"---\\nid: shu-demo\\nlayer: \xe6\x9c\xaf\\nmode: \xe5\x9b\xba\xe5\xae\x9a\\n"
        "title: \xe7\xa4\xba\xe4\xbe\x8b\xe6\x9c\xaf\xe5\x8d\xa1\\nparent: fa-demo\\n"
        "use_when: \xe7\xa4\xba\xe4\xbe\x8b\xe6\x93\x8d\xe4\xbd\x9c\\nlifecycle: \xe5\x9c\xa8\xe7\x94\xa8\\n"
        "version: 2\\n---\\n## \xe6\x89\xa7\xe8\xa1\x8c\xe6\xb8\x85\xe5\x8d\x95\\n1. \xe6\x9b\xb4\xe6\x96\xb0\\n\"}",
        &stResp);
    pcBody = dao__http_body(&stResp);
    CHECK(200 == iCode, "TC-DAO-50: cross-flow dao_draft to demo-flow returns 200");
    dao_err_clear(&stErr);
    if (DAO_ERR_OK == dao_json_parse(pcBody, &pstDoc, &stErr))
    {
      const dao_json_st *pstRes = dao_json_obj_get(pstDoc, "result");
      const dao_json_st *pstDid = (NULL != pstRes) ? dao_json_obj_get(pstRes, "draft_id") : NULL;
      if (NULL == pstDid)
      {
        pstDid = (NULL != pstRes) ? dao_json_obj_get(pstRes, "draft") : NULL;
      }
      if ((NULL != pstDid) && (DAO_JSON_STR == pstDid->eType) && (pstDid->uStrLen > 0u))
      {
        (void)snprintf(acDraftId, sizeof(acDraftId), "%s", pstDid->u.pcStr);
      }
      dao_json_free(pstDoc);
      pstDoc = NULL;
    }
    CHECK('\0' != acDraftId[0], "TC-DAO-50: cross-flow dao_draft returned non-empty draft id");
    if ('\0' != acDraftId[0])
    {
      dao_sb_clear(&stBody);
      (void)dao_sb_append(&stBody, "{\"target_flow\":\"demo-flow\",\"draft\":");
      dao_json_append_str(&stBody, acDraftId);
      (void)dao_sb_append(&stBody,
                          ",\"decision\":\"\xe9\xa9\xb3\xe5\x9b\x9e\",\"note\":\"reject test\"}");
      iCode = dao__http_api(stGov.u16Port, "POST", "/api/dao_approve", stDirTok.pcData, NULL,
                            stBody.pcData, &stResp);
      CHECK(200 == iCode,
            "TC-DAO-50: cross-flow POST /api/dao_approve(decision=驳回) returns 200 on target flow");
    }

    /* 服务端纵深防御：治理态与跨流态硬拦 dao_write 与 dao_user_edit -> 403 */
    iCode = dao__http_api(stGov.u16Port, "POST", "/api/dao_write", stDirTok.pcData, NULL,
                          "{\"draft_id\":\"D000\"}", &stResp);
    CHECK(403 == iCode, "TC-DAO-50: governance mode hard-blocks POST /api/dao_write with 403");

    iCode = dao__http_api(stGov.u16Port, "POST", "/api/dao_write", stDirTok.pcData, NULL,
                          "{\"target_flow\":\"demo-flow\",\"draft_id\":\"D000\"}", &stResp);
    CHECK(403 == iCode, "TC-DAO-50: cross-flow hard-blocks POST /api/dao_write with 403");

    iCode = dao__http_api(stGov.u16Port, "POST", "/api/dao_user_edit", stDirTok.pcData, NULL,
                          "{\"card\":\"dao-demo\"}", &stResp);
    CHECK(403 == iCode, "TC-DAO-50: governance mode hard-blocks POST /api/dao_user_edit with 403");

    iCode = dao__http_api(stGov.u16Port, "POST", "/api/dao_user_edit", stDirTok.pcData, NULL,
                          "{\"target_flow\":\"demo-flow\",\"card\":\"shu-demo\"}", &stResp);
    CHECK(403 == iCode, "TC-DAO-50: cross-flow hard-blocks POST /api/dao_user_edit with 403");

    (void)dao__srv_stop(&stGov, &i64Exit);
    CHECK(0 == i64Exit, "TC-DAO-50: governance dao serve exited cleanly with code 0");
  }

  dao_sb_free(&stBody);
  dao_sb_free(&stSymAgents);
  dao_sb_free(&stSymTarget);
  dao_sb_free(&stSymDir);
  dao_sb_free(&stDotDaoDir);
  dao_sb_free(&stAgentsPath);
  dao_sb_free(&stProjDir);
  dao_sb_free(&stResp);
  dao_sb_free(&stQcTok);
  dao_sb_free(&stPostTok);
  dao_sb_free(&stDirTok);
  return;
}

static void test_tc51_lan_hub_guard_and_deadlock(dm_in const char *pcBin, dm_in const char *pcRepo,
                                                 dm_in const char *pcTmpBase)
{
  static const char s_acHex[16] = {'0', '1', '2', '3', '4', '5', '6', '7',
                                   '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
  uint8 auRand[48];
  char acFullTok[49];
  char acPropTok[49];
  dao_sb_st stFullFile;
  dao_sb_st stPropFile;
  dao_sb_st stReq;
  dao_sb_st stResp;
  char acSelfUrl[128];
  char acDynHost[64];
  uint16 u16Port = 0u;
  size_t uI = 0u;

  /* 挑一个空闲回环端口以便让服务进程自身 DAO_HUB_URL 指向自身测防死锁 */
  {
    dm_loop_st stLoop;
    dm_tcp_st stTcp;
    struct sockaddr_in stAddr;
    struct sockaddr_storage stBound;
    int iLen = (int)sizeof(stBound);
    if (0 == dm_loop_init(&stLoop))
    {
      if (0 == dm_tcp_init(&stLoop, &stTcp))
      {
        (void)dm_ip4_addr("127.0.0.1", 0, &stAddr);
        if (0 == dm_tcp_bind(&stTcp, (const struct sockaddr *)&stAddr, 0u))
        {
          memset(&stBound, 0, sizeof(stBound));
          if (0 == dm_tcp_getsockname(&stTcp, (struct sockaddr *)&stBound, &iLen))
          {
            u16Port = ntohs(((const struct sockaddr_in *)&stBound)->sin_port);
          }
        }
        dm_close((dm_handle_st *)&stTcp, NULL);
        (void)dm_run(&stLoop, DM_RUN_DEFAULT);
      }
      (void)dm_loop_close(&stLoop);
    }
  }
  CHECK(0u != u16Port, "TC-DAO-51: allocated ephemeral port for LAN Hub self-check");
  if (0u == u16Port)
  {
    return;
  }

  memset(auRand, 0, sizeof(auRand));
  (void)dm_random(NULL, NULL, auRand, sizeof(auRand), 0u, NULL);
  for (uI = 0u; uI < 24u; uI++)
  {
    acFullTok[uI * 2u] = s_acHex[(auRand[uI] >> 4u) & 0x0Fu];
    acFullTok[uI * 2u + 1u] = s_acHex[auRand[uI] & 0x0Fu];
    acPropTok[uI * 2u] = s_acHex[(auRand[24u + uI] >> 4u) & 0x0Fu];
    acPropTok[uI * 2u + 1u] = s_acHex[auRand[24u + uI] & 0x0Fu];
  }
  acFullTok[48] = '\0';
  acPropTok[48] = '\0';
  dm_mem_zeroize(auRand, sizeof(auRand));

  dao_sb_init(&stFullFile);
  dao_sb_init(&stPropFile);
  dao_sb_init(&stReq);
  dao_sb_init(&stResp);
  (void)dao_plat_path_join(&stFullFile, pcTmpBase, "tc51_full.token");
  (void)dao_plat_path_join(&stPropFile, pcTmpBase, "tc51_propose.token");
  (void)dm_fs_write_atomic(stFullFile.pcData, acFullTok, strlen(acFullTok), 0600);
  (void)dm_fs_write_atomic(stPropFile.pcData, acPropTok, strlen(acPropTok), 0600);

  (void)snprintf(acSelfUrl, sizeof(acSelfUrl), "http://127.0.0.1:%u", (unsigned)u16Port);
  (void)dm_os_setenv("DAO_HUB_URL", acSelfUrl);
  (void)dm_os_setenv("DAO_HUB_TOKEN_FILE", stFullFile.pcData);

  {
    dm_loop_st stLoop;
    dm_process_st stProc;
    dm_pipe_st stStdin;
    dm_process_options_st stOpts;
    dm_stdio_container_st astStdio[3];
    char acPortStr[16];
    char *apcArgs[18];
    int iArg = 0;
    bool_t bReady = DM_FALSE;
    int iTry = 0;

    (void)snprintf(acPortStr, sizeof(acPortStr), "%u", (unsigned)u16Port);
    apcArgs[iArg++] = (char *)pcBin;
    apcArgs[iArg++] = (char *)"--root";
    apcArgs[iArg++] = (char *)pcRepo;
    apcArgs[iArg++] = (char *)"--flow";
    apcArgs[iArg++] = (char *)"ti";
    apcArgs[iArg++] = (char *)"serve";
    apcArgs[iArg++] = (char *)"--port";
    apcArgs[iArg++] = acPortStr;
    apcArgs[iArg++] = (char *)"--bind";
    apcArgs[iArg++] = (char *)"0.0.0.0";
    apcArgs[iArg++] = (char *)"--allow-host";
    apcArgs[iArg++] = (char *)"hub.internal";
    apcArgs[iArg++] = (char *)"--hub-token-file";
    apcArgs[iArg++] = stFullFile.pcData;
    apcArgs[iArg++] = (char *)"--hub-propose-token-file";
    apcArgs[iArg++] = stPropFile.pcData;
    apcArgs[iArg++] = (char *)"--exit-on-stdin-eof";
    apcArgs[iArg] = NULL;

    (void)dm_loop_init(&stLoop);
    (void)dm_pipe_init(&stLoop, &stStdin, 0);
    memset(&stOpts, 0, sizeof(stOpts));
    memset(astStdio, 0, sizeof(astStdio));
    astStdio[0].flags = DM_CREATE_PIPE | DM_READABLE_PIPE;
    astStdio[0].data.stream = (dm_stream_st *)&stStdin;
    astStdio[1].flags = DM_IGNORE;
    astStdio[2].flags = DM_IGNORE;
    stOpts.file = pcBin;
    stOpts.args = apcArgs;
    stOpts.stdio_count = 3;
    stOpts.stdio = astStdio;

    if (0 == dm_spawn(&stLoop, &stProc, &stOpts))
    {
      for (iTry = 0; iTry < 40; iTry++)
      {
        dao_sb_clear(&stReq);
        (void)dao_sb_appendf(&stReq,
                             "GET /api/lock-status HTTP/1.1\r\nHost: 127.0.0.1:%u\r\n"
                             "Authorization: Bearer %s\r\nConnection: close\r\n\r\n",
                             (unsigned)u16Port, acFullTok);
        if (200 == dao__http_raw(u16Port, stReq.pcData, stReq.uLen, &stResp))
        {
          bReady = DM_TRUE;
          break;
        }
        dm_sleep(50u);
      }
      CHECK(DM_TRUE == bReady, "TC-DAO-51: LAN Hub serve started with dual tokens");
      if (DM_TRUE == bReady)
      {
        uint64 u64T0 = 0u;
        double dMs = 0.0;

        /* 1. Host DNS-rebinding checks (0 private IP literals) */
        (void)snprintf(acDynHost, sizeof(acDynHost), "%u.%u.%u.%u:%u", 192u, 168u, 1u, 10u,
                       (unsigned)u16Port);
        dao_sb_clear(&stReq);
        (void)dao_sb_appendf(&stReq,
                             "GET /api/lock-status HTTP/1.1\r\nHost: %s\r\n"
                             "Authorization: Bearer %s\r\nConnection: close\r\n\r\n",
                             acDynHost, acFullTok);
        CHECK(200 == dao__http_raw(u16Port, stReq.pcData, stReq.uLen, &stResp),
              "TC-DAO-51: LAN Hub accepts RFC1918 Host");

        dao_sb_clear(&stReq);
        (void)dao_sb_appendf(&stReq,
                             "GET /api/lock-status HTTP/1.1\r\nHost: hub.internal:%u\r\n"
                             "Authorization: Bearer %s\r\nConnection: close\r\n\r\n",
                             (unsigned)u16Port, acFullTok);
        CHECK(200 == dao__http_raw(u16Port, stReq.pcData, stReq.uLen, &stResp),
              "TC-DAO-51: LAN Hub accepts --allow-host hub.internal");

        dao_sb_clear(&stReq);
        (void)dao_sb_appendf(&stReq,
                             "GET /api/lock-status HTTP/1.1\r\nHost: evil.example:%u\r\n"
                             "Authorization: Bearer %s\r\nConnection: close\r\n\r\n",
                             (unsigned)u16Port, acFullTok);
        CHECK(403 == dao__http_raw(u16Port, stReq.pcData, stReq.uLen, &stResp),
              "TC-DAO-51: LAN Hub blocks DNS-rebinding Host evil.example with 403");

        /* 2. Dual-tier auth & upload 403 interception */
        dao_sb_clear(&stReq);
        (void)dao_sb_appendf(&stReq,
                             "POST /api/ext/code/api/uploads HTTP/1.1\r\nHost: 127.0.0.1:%u\r\n"
                             "Authorization: Bearer %s\r\nContent-Length: 4\r\n"
                             "Connection: close\r\n\r\ntest",
                             (unsigned)u16Port, acFullTok);
        CHECK(403 == dao__http_raw(u16Port, stReq.pcData, stReq.uLen, &stResp),
              "TC-DAO-51: FULL token blocked from streaming upload /api/ext/code/api/uploads (403)");

        dao_sb_clear(&stReq);
        (void)dao_sb_appendf(&stReq,
                             "GET /api/lock-status HTTP/1.1\r\nHost: 127.0.0.1:%u\r\n"
                             "Authorization: Bearer %s\r\nX-Dao-Caller-Name: tc51-worker\r\n"
                             "Connection: close\r\n\r\n",
                             (unsigned)u16Port, acPropTok);
        CHECK(200 == dao__http_raw(u16Port, stReq.pcData, stReq.uLen, &stResp),
              "TC-DAO-51: PROPOSE token allowed on GET /api/lock-status");

        dao_sb_clear(&stReq);
        (void)dao_sb_appendf(&stReq,
                             "POST /api/dao_queue HTTP/1.1\r\nHost: 127.0.0.1:%u\r\n"
                             "Authorization: Bearer %s\r\nX-Dao-Caller-Role: director\r\n"
                             "Content-Length: 2\r\nConnection: close\r\n\r\n{}",
                             (unsigned)u16Port, acPropTok);
        CHECK(403 == dao__http_raw(u16Port, stReq.pcData, stReq.uLen, &stResp),
              "TC-DAO-51: PROPOSE token blocked on POST /api/dao_queue (403)");

        dao_sb_clear(&stReq);
        (void)dao_sb_appendf(&stReq,
                             "POST /api/ext/code/api/uploads HTTP/1.1\r\nHost: 127.0.0.1:%u\r\n"
                             "Authorization: Bearer %s\r\nContent-Length: 4\r\n"
                             "Connection: close\r\n\r\ntest",
                             (unsigned)u16Port, acPropTok);
        CHECK(403 == dao__http_raw(u16Port, stReq.pcData, stReq.uLen, &stResp),
              "TC-DAO-51: PROPOSE token blocked from streaming upload (403)");

        /* 3. Self-pointing /api/health-check?force=1 deadlock immunity */
        u64T0 = dm_hrtime();
        dao_sb_clear(&stReq);
        (void)dao_sb_appendf(&stReq,
                             "GET /api/health-check?force=1 HTTP/1.1\r\nHost: 127.0.0.1:%u\r\n"
                             "Authorization: Bearer %s\r\nConnection: close\r\n\r\n",
                             (unsigned)u16Port, acFullTok);
        CHECK(200 == dao__http_raw(u16Port, stReq.pcData, stReq.uLen, &stResp),
              "TC-DAO-51: self-pointing /api/health-check?force=1 returns 200");
        dMs = (double)(dm_hrtime() - u64T0) / 1000000.0;
        CHECK(dMs < 2000.0, "TC-DAO-51: /api/health-check completed in < 2000ms (0 deadlock)");
        CHECK((NULL != stResp.pcData) && (NULL != strstr(stResp.pcData, "hub_connectivity")) &&
                  (NULL != strstr(stResp.pcData, "server-internal skip")),
              "TC-DAO-51: /api/health-check reports hub_connectivity server-internal skip");
      }
      dm_close((dm_handle_st *)&stStdin, NULL);
      dm_close((dm_handle_st *)&stProc, NULL);
      (void)dm_run(&stLoop, DM_RUN_DEFAULT);
    }
    else
    {
      CHECK(DM_FALSE, "TC-DAO-51: failed to spawn LAN Hub serve");
      dm_close((dm_handle_st *)&stStdin, NULL);
      (void)dm_run(&stLoop, DM_RUN_DEFAULT);
    }
    (void)dm_loop_close(&stLoop);
  }

  (void)dm_os_unsetenv("DAO_HUB_URL");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN_FILE");
  dm_mem_zeroize(acFullTok, sizeof(acFullTok));
  dm_mem_zeroize(acPropTok, sizeof(acPropTok));
  dao_sb_free(&stResp);
  dao_sb_free(&stReq);
  dao_sb_free(&stPropFile);
  dao_sb_free(&stFullFile);
  return;
}

int main(void)
{
  char acBin[512];
  char acTmpBase[512];
  dao_sb_st stRepo;
  dao_sb_st stLocalDir;
  dao_sb_st stDirTok;
  dao_sb_st stPostTok;
  dao__srv_child_st stSrv;

  dao_mem_init();
  /* 隔离宿主会话环境变量，避免主会话自身水位污染 model-stats 绿区断言 */
  (void)dm_os_unsetenv("DAO_TRANSCRIPT_PATH");
  (void)dm_os_unsetenv("DAO_CONVERSATION_ID");
  (void)dm_os_unsetenv("ANTIGRAVITY_CONVERSATION_ID");
  (void)dm_os_unsetenv("ANTIGRAVITY_APP_DATA_DIR");
  (void)dm_os_unsetenv("AGY_CONVERSATION_ID");
  (void)dm_os_unsetenv("CODEX_HOME");
  (void)dm_os_unsetenv("CODEX_SESSION_ID");
  (void)dm_os_unsetenv("CODEX_THREAD_ID");
  (void)dm_os_unsetenv("AI_AGENT");
  (void)dm_os_unsetenv("OPENCODE");
  (void)dm_os_unsetenv("OPENCODE_SESSION_ID");
  (void)dm_os_unsetenv("OPENCODE_DB");
  (void)dm_os_unsetenv("DAO_OPENCODE_PROBE_SCRIPT");
  (void)dm_os_unsetenv("DAO_HOST");
  (void)dm_os_unsetenv("DAO_ORCHESTRATOR");
  (void)dm_os_unsetenv("DAO_HUB_URL");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN");
  (void)dm_os_unsetenv("DAO_HUB_TOKEN_FILE");
  (void)dm_os_unsetenv("DAO_HUB_PROPOSE_TOKEN");
  (void)dm_os_unsetenv("DAO_HUB_TIMEOUT_MS");
  (void)dm_os_unsetenv("DAO_SERVE_ALLOW_HOSTS");
  {
    dao_kvlist_st stBf;
    dao_sb_st stEnvKey;
    size_t uBi = 0u;
    dao_kv_init(&stBf);
    dao_sb_init(&stEnvKey);
    if (DAO_ERR_OK == dao_plat_collect_env_prefix("BOTFLOW_", &stBf))
    {
      for (uBi = 0u; uBi < stBf.uLen; uBi++)
      {
        if (NULL != stBf.pstItems[uBi].pcKey)
        {
          dao_sb_clear(&stEnvKey);
          (void)dao_sb_appendf(&stEnvKey, "BOTFLOW_%s", stBf.pstItems[uBi].pcKey);
          (void)dm_os_unsetenv(stEnvKey.pcData);
        }
      }
    }
    dao_sb_free(&stEnvKey);
    dao_kv_free(&stBf);
  }
  if ((DM_OK != dao_plat_getenv("DAO_TEST_BIN_PATH", acBin, sizeof(acBin))) || ('\0' == acBin[0]))
  {
    (void)fprintf(stderr, "DAO_TEST_BIN_PATH not set\n");
    return 1;
  }
  if (DM_FALSE == dao__make_tmp_dir("dao_serve_test", acTmpBase, sizeof(acTmpBase)))
  {
    (void)fprintf(stderr, "failed to create temp test dir\n");
    return 1;
  }

  dao_sb_init(&stRepo);
  dao_sb_init(&stLocalDir);
  dao_sb_init(&stDirTok);
  dao_sb_init(&stPostTok);
  (void)dao_plat_path_join(&stRepo, acTmpBase, "repo");
  (void)dao_plat_path_join(&stLocalDir, acTmpBase, "local_tokens");
  (void)dm_fs_mkdir_p(stLocalDir.pcData, 0700);
  (void)dm_os_setenv("DAO_LOCAL_DIR", stLocalDir.pcData);
  dao__setup_fixture(stRepo.pcData);

  /* 启动主测试服务实例并运行 TC-DAO-38 / 39 / 42 / 43 / 41 / 45 / 48 / 40 */
  CHECK(DM_TRUE == dao__srv_start(&stSrv, acBin, stRepo.pcData, "demo-flow", NULL),
        "serve child process started on ephemeral loopback port");
  if (DM_TRUE == stSrv.bReady)
  {
    test_tc38_host_cors(stSrv.u16Port);
    test_tc39_auth_and_anti_spoof(acBin, stSrv.u16Port, stSrv.acTokenPath, &stDirTok, &stPostTok);
    test_tc42_api_parity(stSrv.u16Port, stDirTok.pcData, stPostTok.pcData);
    test_tc42_web_sheet_export_contracts(stSrv.u16Port, stDirTok.pcData);
    test_tc43_malformed_http(stSrv.u16Port, stDirTok.pcData);
    test_tc41_threadpool_nonblocking(stRepo.pcData, stSrv.u16Port, stDirTok.pcData,
                                     stPostTok.pcData);
    test_tc45_flow_panels(stRepo.pcData, stSrv.u16Port, stDirTok.pcData);
    test_tc49_wave2_model_stats_lock_and_ui(stRepo.pcData, stSrv.u16Port, stDirTok.pcData,
                                            stPostTok.pcData);
    test_tc48_rapid_polling(stSrv.u16Port, stDirTok.pcData);
    test_tc40_graceful_shutdown(&stSrv, stDirTok.pcData);
  }

  /* W3-04: 跨平台 --exit-on-stdin-eof 优雅退出实证（Windows & Unix 均适用） */
  {
    dao__srv_child_st stStdinSrv;
    char acStdinTokPath[512];
    int64 i64StdinExit = -1;
    double dStdinMs = 0.0;
    CHECK(DM_TRUE ==
              dao__srv_start_ex(&stStdinSrv, acBin, stRepo.pcData, "demo-flow", NULL, DM_TRUE),
          "TC-DAO-40: --exit-on-stdin-eof server started");
    if (DM_TRUE == stStdinSrv.bReady)
    {
      (void)snprintf(acStdinTokPath, sizeof(acStdinTokPath), "%s", stStdinSrv.acTokenPath);
      CHECK(DM_TRUE == dao_plat_path_is_file(acStdinTokPath),
            "TC-DAO-40: stdin-eof server wrote token file");
      dStdinMs = dao__srv_stop(&stStdinSrv, &i64StdinExit);
      CHECK(0 == i64StdinExit, "TC-DAO-40: stdin-eof server exited with code 0");
      CHECK(dStdinMs <= 500.0, "TC-DAO-40: stdin-eof server exited within <= 500 ms");
      CHECK(DM_FALSE == dao_plat_path_exists(acStdinTokPath),
            "TC-DAO-40: stdin-eof server deleted token file on exit");
    }
  }

  /* 离线单文件零磁盘依赖 + 跨机 sync + 只读 replay */
  test_tc44_embedded_offline_web(acBin, stRepo.pcData, acTmpBase);
  test_tc46_sync_3devices(acBin, acTmpBase);
  test_tc47_replay_readonly(acBin, acTmpBase);
  test_usage_probe_cli(acBin, stRepo.pcData, acTmpBase);
  test_tc50_botflow_gov_and_cross_flow(acBin, stRepo.pcData, acTmpBase);
  test_tc51_lan_hub_guard_and_deadlock(acBin, stRepo.pcData, acTmpBase);

  dao_sb_free(&stPostTok);
  dao_sb_free(&stDirTok);
  dao_sb_free(&stLocalDir);
  dao_sb_free(&stRepo);
  (void)dm_fs_rm_rf(acTmpBase);

  check_slub_zero_leaks();

  printf("test_dao_serve: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
